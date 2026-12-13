"""Opt-in scrobbling to ListenBrainz.

Off by default: nothing is queued or sent unless the user enabled scrobbling, saved credentials
in scrobble.json, and online lookups are on (no no_online file). Only artist, track title, album
(if known), duration and the listened-at timestamp leave the device; secrets are never logged,
printed, placed in an API URL or written to the queue file.

    python scrobble.py --playing-now "C:\\Music\\song.flac"
    python scrobble.py --listen "C:\\Music\\song.flac" --played 180 --at 1700000000
    python scrobble.py --flush
    python scrobble.py --check-token
    python scrobble.py --status
"""
import argparse
import contextlib
import http.client
import json
import logging
import math
import os
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

from datafile import data_dir as default_data_dir, online, read_json, write_json

SERVICE_LISTENBRAINZ = 'listenbrainz'

API_BASE = 'https://api.listenbrainz.org'
SUBMIT_PATH = '/1/submit-listens'
VALIDATE_PATH = '/1/validate-token'

USER_AGENT = 'MidnightDJ/0.1 (local music player)'

SETTINGS_FILE = 'scrobble.json'
QUEUE_FILE = 'scrobble_queue.json'
QUEUE_LOCK = 'scrobble_queue.lock'
FLUSH_LOCK = 'scrobble_flush.lock'

TIMEOUT = 10
MAX_PLAYED_THRESHOLD = 240.0
RATE_GAP = 1.0
MAX_RATE_WAIT = 5.0
MAX_QUEUE = 500
MAX_RECENT = 200
MAX_ERROR_LEN = 200
LOCK_STALE_SECONDS = 60.0
LAST_DAY = 32503680000
LOCAL_HOSTS = frozenset({'127.0.0.1', 'localhost', '::1'})

_UNSET = object()

DEFAULT_SETTINGS = {
    'service': SERVICE_LISTENBRAINZ,
    'enabled': False,
    'token': '',
    'user': '',
    'playing_now': True,
    'auth_error': False,
    'last_error': None,
}

log = logging.getLogger(__name__)


def _is_number(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)


def _clean_text(value):
    return value.strip() if isinstance(value, str) else ''


def _normalize_service(value, *, default=SERVICE_LISTENBRAINZ):
    cleaned = _clean_text(value).lower()
    if cleaned == SERVICE_LISTENBRAINZ:
        return cleaned
    return default


def _sanitize_error(message, secrets=None):
    text = str(message) if message is not None else ''
    if isinstance(secrets, str):
        items = [secrets] if secrets else []
    elif secrets:
        items = [s for s in secrets if isinstance(s, str) and s]
        items.sort(key=len, reverse=True)
    else:
        items = []
    for secret in items:
        text = text.replace(secret, '[redacted]')
    return text


def _clean_last_error(message, settings):
    if message is None:
        return None
    text = _sanitize_error(message, settings['token'])
    text = ' '.join(text.split())
    if not text:
        return None
    if len(text) > MAX_ERROR_LEN:
        text = text[:MAX_ERROR_LEN - 3] + '...'
    return text


def _validate_api_base(api_base):
    if not isinstance(api_base, str) or not api_base.strip():
        raise ValueError('invalid API base URL')
    parsed = urllib.parse.urlsplit(api_base.strip())
    if parsed.scheme == 'https' and parsed.netloc:
        return api_base.strip().rstrip('/')
    if parsed.scheme == 'http' and parsed.hostname in LOCAL_HOSTS and parsed.netloc:
        return api_base.strip().rstrip('/')
    raise ValueError('HTTPS is required for scrobble API')


def _write_private_json(path, data):
    """Writes JSON atomically with owner-only permissions where the OS supports it."""
    folder = os.path.dirname(path) or '.'
    os.makedirs(folder, exist_ok=True)
    text = json.dumps(data, ensure_ascii=False)
    fd = None
    temp_path = None
    try:
        fd, temp_path = tempfile.mkstemp(dir=folder, prefix=os.path.basename(path) + '.', suffix='.tmp')
        if os.name != 'nt':
            os.chmod(temp_path, 0o600)
        with os.fdopen(fd, 'w', encoding='utf-8', newline='') as f:
            fd = None
            f.write(text)
            f.flush()
            os.fsync(f.fileno())
        os.replace(temp_path, path)
        if os.name != 'nt':
            os.chmod(path, 0o600)
    except BaseException:
        if fd is not None:
            try:
                os.close(fd)
            except OSError:
                pass
        if temp_path:
            try:
                os.unlink(temp_path)
            except OSError:
                pass
        raise


@contextlib.contextmanager
def _file_lock(path, wait=2.0, stale=LOCK_STALE_SECONDS):
    folder = os.path.dirname(path) or '.'
    os.makedirs(folder, exist_ok=True)
    deadline = time.monotonic() + max(0.0, wait)
    acquired = False
    while True:
        try:
            fd = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
            try:
                os.write(fd, str(os.getpid()).encode('ascii'))
            finally:
                os.close(fd)
            acquired = True
            break
        except FileExistsError:
            try:
                if time.time() - os.path.getmtime(path) > stale:
                    os.unlink(path)
                    continue
            except OSError:
                continue
            if time.monotonic() >= deadline:
                break
            time.sleep(0.02)
    try:
        yield acquired
    finally:
        if acquired:
            try:
                os.unlink(path)
            except OSError:
                pass


def load_settings(data_dir):
    raw = read_json(os.path.join(data_dir, SETTINGS_FILE))
    if raw.get('service') is not None and _normalize_service(raw['service'], default=None) is None:
        # Account details and errors can belong to a retired service.
        raw = {key: raw.get(key) for key in ('enabled', 'playing_now')}
    on = raw.get('enabled') if isinstance(raw.get('enabled'), bool) else DEFAULT_SETTINGS['enabled']
    token = _clean_text(raw.get('token'))
    user = _clean_text(raw.get('user'))
    playing_now = raw.get('playing_now') if isinstance(raw.get('playing_now'), bool) else DEFAULT_SETTINGS['playing_now']
    auth_error = raw.get('auth_error') if isinstance(raw.get('auth_error'), bool) else DEFAULT_SETTINGS['auth_error']
    settings = {
        'service': SERVICE_LISTENBRAINZ,
        'enabled': on,
        'token': token,
        'user': user,
        'playing_now': playing_now,
        'auth_error': auth_error,
        'last_error': None,
    }
    settings['last_error'] = _clean_last_error(raw.get('last_error'), settings)
    return settings


def save_settings(
    data_dir,
    *,
    service=None,
    enabled=None,
    token=None,
    user=None,
    playing_now=None,
    auth_error=None,
    last_error=_UNSET,
):
    current = load_settings(data_dir)
    reset_error = False
    if service is not None and _normalize_service(service, default=None) is None:
        raise ValueError(f'unsupported scrobble service: {service}')
    if enabled is not None:
        current['enabled'] = bool(enabled)
    if token is not None:
        current['token'] = _clean_text(token)
        reset_error = True
    if user is not None:  # a name to show, not a secret
        current['user'] = _clean_text(user)
    if playing_now is not None:
        current['playing_now'] = bool(playing_now)
    if reset_error:
        if auth_error is None:
            current['auth_error'] = False
        if last_error is _UNSET:
            current['last_error'] = None
    if auth_error is not None:
        current['auth_error'] = bool(auth_error)
    if last_error is not _UNSET:
        current['last_error'] = _clean_last_error(last_error, current)
    else:
        current['last_error'] = _clean_last_error(current.get('last_error'), current)
    _write_private_json(os.path.join(data_dir, SETTINGS_FILE), current)
    return current


def _is_connected(settings):
    return bool(settings['token'])


def _auth_error_message(settings):
    if settings.get('last_error'):
        return settings['last_error']
    return 'HTTP 401: invalid ListenBrainz token'


def _mark_auth_error(data_dir, error_message=None):
    try:
        kwargs = {'auth_error': True}
        if error_message is not None:
            kwargs['last_error'] = error_message
        save_settings(data_dir, **kwargs)
    except OSError:
        pass


def _record_last_error(data_dir, error_message):
    try:
        current = load_settings(data_dir)
        cleaned = _clean_last_error(error_message, current)
        if current.get('last_error') != cleaned:
            save_settings(data_dir, last_error=cleaned)
    except OSError:
        pass


def enabled(data_dir):
    """True only when online lookups are allowed, scrobbling is turned on, and active credentials exist."""
    if not online(data_dir):
        return False
    settings = load_settings(data_dir)
    return bool(settings['enabled'] and _is_connected(settings))


def get_status(data_dir):
    """Returns UI status for the active scrobble service without making any network call."""
    settings = load_settings(data_dir)
    service = settings['service']
    last_err = settings['last_error']
    if settings['auth_error'] and not last_err:
        last_err = _auth_error_message(settings)
    return {
        'service': service,
        'enabled': bool(settings['enabled']),
        'connected': _is_connected(settings),
        'user': settings['user'],
        'queued': len(load_queue(data_dir, service=service)),
        'last_error': _clean_last_error(last_err, settings),
    }


def counts_as_listen(played, duration, skipped=False):
    """Counts after half the track's length or 4 minutes; skips never count."""
    if skipped:
        return False
    if not _is_number(played) or played <= 0:
        return False
    if _is_number(duration) and duration > 0:
        threshold = min(duration / 2.0, MAX_PLAYED_THRESHOLD)
    else:
        threshold = MAX_PLAYED_THRESHOLD
    return played >= threshold


def _build_track_metadata(track):
    """Extracts only artist, title, optional album and optional duration_ms; never paths or library data."""
    if not isinstance(track, dict):
        return None
    artist = _clean_text(track.get('artist'))
    title = _clean_text(track.get('title'))
    if not artist or not title:
        return None
    meta = {
        'artist_name': artist,
        'track_name': title,
    }
    album = _clean_text(track.get('album'))
    if album:
        meta['release_name'] = album
    duration = track.get('duration')
    if _is_number(duration) and duration > 0:
        duration_ms = int(round(duration * 1000))
        if duration_ms > 0:
            meta['additional_info'] = {'duration_ms': duration_ms}
    return meta


def _normalize_timestamp(listened_at):
    if listened_at is None:
        return int(time.time())
    if not _is_number(listened_at):
        return None
    stamp = int(listened_at)
    if stamp <= 0 or stamp >= LAST_DAY:
        return None
    return stamp


def _normalize_item(raw):
    if not isinstance(raw, dict):
        return None
    raw_service = raw.get('service')
    if raw_service is None:
        service = SERVICE_LISTENBRAINZ
    else:
        service = _normalize_service(raw_service, default=None)
        if service is None:
            return None
    stamp = _normalize_timestamp(raw.get('listened_at'))
    if stamp is None:
        return None
    meta = raw.get('track_metadata')
    if not isinstance(meta, dict):
        return None
    artist = _clean_text(meta.get('artist_name'))
    title = _clean_text(meta.get('track_name'))
    if not artist or not title:
        return None
    clean_meta = {'artist_name': artist, 'track_name': title}
    album = _clean_text(meta.get('release_name'))
    if album:
        clean_meta['release_name'] = album
    info = meta.get('additional_info')
    if isinstance(info, dict):
        duration_ms = info.get('duration_ms')
        if isinstance(duration_ms, int) and not isinstance(duration_ms, bool) and duration_ms > 0:
            clean_meta['additional_info'] = {'duration_ms': duration_ms}
    return {'service': service, 'listened_at': stamp, 'track_metadata': clean_meta}


def _item_key(item):
    meta = item['track_metadata']
    service = _normalize_service(item.get('service'))
    return [service, item['listened_at'], meta['artist_name'].casefold(), meta['track_name'].casefold()]


def _trim_per_service(entries, limit, service_of):
    counts = {}
    kept = []
    for entry in reversed(entries):
        svc = service_of(entry)
        used = counts.get(svc, 0)
        if used < limit:
            counts[svc] = used + 1
            kept.append(entry)
    kept.reverse()
    return kept


def _read_queue_doc(data_dir):
    raw = read_json(os.path.join(data_dir, QUEUE_FILE))
    items = []
    seen = set()
    for entry in raw.get('items') if isinstance(raw.get('items'), list) else []:
        clean = _normalize_item(entry)
        if not clean:
            continue
        key = tuple(_item_key(clean))
        if key not in seen:
            seen.add(key)
            items.append(clean)
    recent = []
    seen_recent = set()
    for entry in raw.get('recent') if isinstance(raw.get('recent'), list) else []:
        norm = None
        if (isinstance(entry, list) and len(entry) == 3
                and isinstance(entry[0], int) and not isinstance(entry[0], bool)
                and isinstance(entry[1], str) and isinstance(entry[2], str)):
            norm = [SERVICE_LISTENBRAINZ, entry[0], entry[1], entry[2]]
        elif (isinstance(entry, list) and len(entry) == 4
              and entry[0] == SERVICE_LISTENBRAINZ
              and isinstance(entry[1], int) and not isinstance(entry[1], bool)
              and isinstance(entry[2], str) and isinstance(entry[3], str)):
            norm = entry
        if norm is None:
            continue
        tup = tuple(norm)
        if tup not in seen_recent:
            seen_recent.add(tup)
            recent.append(norm)
    return {
        'version': 1,
        'items': _trim_per_service(items, MAX_QUEUE, lambda x: x['service']),
        'recent': _trim_per_service(recent, MAX_RECENT, lambda x: x[0]),
    }


def _write_queue_doc(data_dir, doc):
    write_json(os.path.join(data_dir, QUEUE_FILE), {
        'version': 1,
        'items': _trim_per_service(doc['items'], MAX_QUEUE, lambda x: x['service']),
        'recent': _trim_per_service(doc['recent'], MAX_RECENT, lambda x: x[0]),
    })


def load_queue(data_dir, service=None):
    items = _read_queue_doc(data_dir)['items']
    if service is None:
        return items
    target = _normalize_service(service, default=None)
    return [entry for entry in items if entry['service'] == target]


def _enqueue_item(data_dir, item):
    """Persists item before network send. Returns ('queued' | 'already_queued' | 'duplicate', service_queue_len)."""
    clean = _normalize_item(item)
    if clean is None:
        raise ValueError('invalid scrobble queue item')
    svc = clean['service']
    lock_path = os.path.join(data_dir, QUEUE_LOCK)
    with _file_lock(lock_path) as acquired:
        if not acquired:
            raise TimeoutError('scrobble queue lock timed out')
        doc = _read_queue_doc(data_dir)
        key = tuple(_item_key(clean))
        service_count = sum(1 for entry in doc['items'] if entry['service'] == svc)
        if any(tuple(r) == key for r in doc['recent']):
            return 'duplicate', service_count
        if any(tuple(_item_key(existing)) == key for existing in doc['items']):
            return 'already_queued', service_count
        doc['items'].append(clean)
        doc['items'] = _trim_per_service(doc['items'], MAX_QUEUE, lambda x: x['service'])
        _write_queue_doc(data_dir, doc)
        new_count = sum(1 for entry in doc['items'] if entry['service'] == svc)
        return 'queued', new_count


def _pop_items(data_dir, item_keys, *, service=None, record_recent):
    """Re-reads the queue so concurrent appends during an HTTP call are never lost."""
    keys_list = [tuple(k) for k in item_keys]
    key_set = set(keys_list)
    lock_path = os.path.join(data_dir, QUEUE_LOCK)
    with _file_lock(lock_path) as acquired:
        if not acquired:
            raise TimeoutError('scrobble queue lock timed out')
        doc = _read_queue_doc(data_dir)
        doc['items'] = [entry for entry in doc['items'] if tuple(_item_key(entry)) not in key_set]
        if record_recent:
            existing_recent = {tuple(r) for r in doc['recent']}
            for k in keys_list:
                if k not in existing_recent:
                    doc['recent'].append(list(k))
                    existing_recent.add(k)
            doc['recent'] = _trim_per_service(doc['recent'], MAX_RECENT, lambda x: x[0])
        _write_queue_doc(data_dir, doc)
        if service is None:
            return len(doc['items'])
        target = _normalize_service(service)
        return sum(1 for entry in doc['items'] if entry['service'] == target)


def disconnect(data_dir):
    """Forgets the ListenBrainz account and drops its queued plays."""
    save_settings(data_dir, enabled=False, token='', user='', auth_error=False, last_error=None)
    with _file_lock(os.path.join(data_dir, QUEUE_LOCK)) as acquired:
        if not acquired:
            raise TimeoutError('scrobble queue lock timed out')
        doc = _read_queue_doc(data_dir)
        doc['items'] = []
        _write_queue_doc(data_dir, doc)
    return get_status(data_dir)


def _pop_item(data_dir, item_key, *, service=None, record_recent):
    return _pop_items(data_dir, [item_key], service=service, record_recent=record_recent)


def _parse_int_header(headers, name):
    if not headers:
        return None
    raw = headers.get(name)
    if raw is None:
        return None
    try:
        return int(str(raw).strip())
    except ValueError:
        return None


def _rate_limit_info(headers):
    return {
        'remaining': _parse_int_header(headers, 'X-RateLimit-Remaining'),
        'reset_in': _parse_int_header(headers, 'X-RateLimit-Reset-In'),
    }


class _SafeRedirectHandler(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        old = urllib.parse.urlsplit(req.full_url)
        new = urllib.parse.urlsplit(newurl)
        if new.scheme != old.scheme or new.netloc != old.netloc:
            raise urllib.error.HTTPError(req.full_url, code, 'refused cross-origin redirect', headers, fp)
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def _build_opener(url):
    host = urllib.parse.urlsplit(url).hostname
    handlers = [_SafeRedirectHandler()]
    if host in LOCAL_HOSTS:
        handlers.append(urllib.request.ProxyHandler({}))
    return urllib.request.build_opener(*handlers)


def _request_json(method, url, token, body=None, timeout=TIMEOUT):
    headers = {
        'Authorization': f'Token {token}',
        'User-Agent': USER_AGENT,
        'Accept': 'application/json',
    }
    data = None
    if body is not None:
        data = json.dumps(body, ensure_ascii=False).encode('utf-8')
        headers['Content-Type'] = 'application/json'
    request = urllib.request.Request(url, data=data, headers=headers, method=method)
    opener = _build_opener(url)
    try:
        with opener.open(request, timeout=timeout) as response:
            raw = response.read(65536)
            rate = _rate_limit_info(response.headers)
            parsed = json.loads(raw.decode('utf-8')) if raw else {}
            return response.status, parsed if isinstance(parsed, dict) else {}, rate, None
    except urllib.error.HTTPError as error:
        code = error.code
        rate = _rate_limit_info(error.headers)
        try:
            raw = error.read(8192)
        except OSError:
            raw = b''
        finally:
            error.close()
        detail = ''
        if raw:
            try:
                parsed = json.loads(raw.decode('utf-8', 'replace'))
                if isinstance(parsed, dict) and isinstance(parsed.get('error'), str):
                    detail = parsed['error']
            except ValueError:
                pass
        msg = f'HTTP {code}' + (f': {detail}' if detail else '')
        return code, None, rate, _sanitize_error(msg, token)
    except (urllib.error.URLError, TimeoutError, OSError, ValueError, http.client.HTTPException) as error:
        return None, None, {'remaining': None, 'reset_in': None}, _sanitize_error(error, token)


def check_token(token, *, data_dir=None, api_base=API_BASE, timeout=TIMEOUT):
    """Validates a ListenBrainz token via GET /1/validate-token using the Authorization header."""
    if data_dir is not None and not online(data_dir):
        return {'ok': False, 'valid': None, 'user_name': None, 'error': 'online lookups are off'}
    clean = _clean_text(token)
    if not clean:
        return {'ok': True, 'valid': False, 'user_name': None, 'error': 'empty token'}
    base = _validate_api_base(api_base)
    status, data, _rate, err = _request_json('GET', base + VALIDATE_PATH, clean, timeout=timeout)
    if status == 200 and isinstance(data, dict):
        valid = data.get('valid')
        if valid is True:
            user = _clean_text(data.get('user_name'))
            return {'ok': True, 'valid': True, 'user_name': user, 'error': None}
        if valid is False:
            return {'ok': True, 'valid': False, 'user_name': None, 'error': 'invalid token'}
        return {'ok': False, 'valid': None, 'user_name': None, 'error': 'unexpected response'}
    if status == 401:
        return {'ok': True, 'valid': False, 'user_name': None, 'error': 'invalid token'}
    if status == 400:
        return {'ok': False, 'valid': False, 'user_name': None, 'error': err or 'HTTP 400'}
    return {'ok': False, 'valid': None, 'user_name': None, 'error': err or 'request failed'}


def listenbrainz_login(data_dir, token, *, api_base=API_BASE, timeout=TIMEOUT):
    """Saves a ListenBrainz token and turns scrobbling on, but only if ListenBrainz says the token is good."""
    checked = check_token(token, data_dir=data_dir, api_base=api_base, timeout=timeout)
    if not checked['ok'] or checked['valid'] is not True:
        return {'ok': False, 'user_name': None, 'error': checked['error'] or 'invalid token'}
    save_settings(data_dir, service=SERVICE_LISTENBRAINZ, enabled=True, token=_clean_text(token),
                  user=checked['user_name'], auth_error=False, last_error=None)
    return {'ok': True, 'user_name': checked['user_name'], 'error': None}


def submit_playing_now(data_dir, track, *, api_base=None, timeout=TIMEOUT):
    """Sends a playing_now notification (never queued on failure)."""
    if not online(data_dir):
        return {'ok': False, 'status': 'offline', 'auth_error': False, 'error': 'online lookups are off'}
    settings = load_settings(data_dir)
    if not (settings['enabled'] and _is_connected(settings) and settings['playing_now']):
        return {'ok': False, 'status': 'disabled', 'auth_error': False, 'error': None}
    if settings['auth_error']:
        return {'ok': False, 'status': 'auth_error', 'auth_error': True, 'error': _auth_error_message(settings)}
    meta = _build_track_metadata(track)
    if not meta:
        return {'ok': False, 'status': 'invalid_track', 'auth_error': False, 'error': 'missing artist or title'}
    base = _validate_api_base(API_BASE if api_base is None else api_base)
    payload = {'listen_type': 'playing_now', 'payload': [{'track_metadata': meta}]}
    status, _data, _rate, err = _request_json('POST', base + SUBMIT_PATH, settings['token'], body=payload, timeout=timeout)
    if status == 200:
        if settings.get('last_error'):
            _record_last_error(data_dir, None)
        return {'ok': True, 'status': 'sent', 'auth_error': False, 'error': None}
    if status == 401:
        msg = err or 'HTTP 401'
        _mark_auth_error(data_dir, msg)
        log.warning('ListenBrainz rejected token (HTTP 401)')
        return {'ok': False, 'status': 'auth_error', 'auth_error': True, 'error': msg}
    if status == 429:
        msg = err or 'HTTP 429'
        _record_last_error(data_dir, msg)
        return {'ok': False, 'status': 'rate_limited', 'auth_error': False, 'error': msg}
    msg = err or 'request failed'
    _record_last_error(data_dir, msg)
    return {'ok': False, 'status': 'error', 'auth_error': False, 'error': msg}


def _flush_listenbrainz(data_dir, settings, base, timeout, gap):
    token = settings['token']
    sent = 0
    dropped = 0
    last_error = None
    while True:
        if not online(data_dir):
            return {
                'ok': False, 'status': 'offline', 'sent': sent,
                'queued': len(load_queue(data_dir, service=SERVICE_LISTENBRAINZ)),
                'auth_error': False, 'error': 'online lookups are off',
            }
        items = load_queue(data_dir, service=SERVICE_LISTENBRAINZ)
        if not items:
            if sent and dropped == 0 and settings.get('last_error'):
                _record_last_error(data_dir, None)
            status_label = 'sent' if sent else ('dropped' if dropped else 'empty')
            return {
                'ok': dropped == 0, 'status': status_label, 'sent': sent,
                'queued': 0, 'auth_error': False, 'error': last_error,
            }
        item = items[0]
        item_key = tuple(_item_key(item))
        wire_item = {'listened_at': item['listened_at'], 'track_metadata': item['track_metadata']}
        body = {'listen_type': 'single', 'payload': [wire_item]}
        code, _data, rate, err = _request_json('POST', base + SUBMIT_PATH, token, body=body, timeout=timeout)
        if code == 200:
            remaining_count = _pop_item(data_dir, item_key, service=SERVICE_LISTENBRAINZ, record_recent=True)
            sent += 1
            if remaining_count == 0:
                continue
            wait_for = gap if _is_number(gap) and gap > 0 else 0.0
            if rate['remaining'] == 0 and rate['reset_in'] is not None:
                if rate['reset_in'] > MAX_RATE_WAIT:
                    _record_last_error(data_dir, 'rate limit reached')
                    return {
                        'ok': False, 'status': 'rate_limited', 'sent': sent,
                        'queued': remaining_count, 'auth_error': False, 'error': 'rate limit reached',
                    }
                wait_for = max(wait_for, float(max(0, rate['reset_in'])))
            if wait_for > 0:
                time.sleep(wait_for)
            continue
        if code == 401:
            msg = err or 'HTTP 401'
            _mark_auth_error(data_dir, msg)
            log.warning('ListenBrainz rejected token (HTTP 401); pausing scrobble retries')
            return {
                'ok': False, 'status': 'auth_error', 'sent': sent,
                'queued': len(load_queue(data_dir, service=SERVICE_LISTENBRAINZ)),
                'auth_error': True, 'error': msg,
            }
        if code == 400:
            _pop_item(data_dir, item_key, service=SERVICE_LISTENBRAINZ, record_recent=False)
            dropped += 1
            last_error = err or 'HTTP 400'
            _record_last_error(data_dir, last_error)
            log.warning('ListenBrainz rejected malformed listen (%s); dropped from queue', last_error)
            continue
        if code == 429:
            msg = err or 'HTTP 429'
            _record_last_error(data_dir, msg)
            log.warning('ListenBrainz rate limited request (HTTP 429); keeping queue for retry')
            return {
                'ok': False, 'status': 'rate_limited', 'sent': sent,
                'queued': len(load_queue(data_dir, service=SERVICE_LISTENBRAINZ)),
                'auth_error': False, 'error': msg,
            }
        msg = err or 'request failed'
        _record_last_error(data_dir, msg)
        log.warning('ListenBrainz submit failed (%s); keeping queue for retry', err or 'network error')
        return {
            'ok': False, 'status': 'queued', 'sent': sent,
            'queued': len(load_queue(data_dir, service=SERVICE_LISTENBRAINZ)),
            'auth_error': False, 'error': msg,
        }


def flush_queue(data_dir, *, api_base=None, timeout=TIMEOUT, gap=RATE_GAP):
    """Submits queued listens for the active service in FIFO order, stopping on auth, rate-limit or network errors."""
    settings = load_settings(data_dir)
    service = settings['service']
    if not online(data_dir):
        return {
            'ok': False, 'status': 'offline', 'sent': 0,
            'queued': len(load_queue(data_dir, service=service)),
            'auth_error': False, 'error': 'online lookups are off',
        }
    if not (settings['enabled'] and _is_connected(settings)):
        return {
            'ok': False, 'status': 'disabled', 'sent': 0,
            'queued': len(load_queue(data_dir, service=service)),
            'auth_error': False, 'error': None,
        }
    if settings['auth_error']:
        return {
            'ok': False, 'status': 'auth_error', 'sent': 0,
            'queued': len(load_queue(data_dir, service=service)),
            'auth_error': True, 'error': _auth_error_message(settings),
        }
    base = _validate_api_base(API_BASE if api_base is None else api_base)
    flush_lock = os.path.join(data_dir, FLUSH_LOCK)
    with _file_lock(flush_lock, wait=0.0) as acquired:
        if not acquired:
            return {
                'ok': True, 'status': 'busy', 'sent': 0,
                'queued': len(load_queue(data_dir, service=service)),
                'auth_error': False, 'error': None,
            }
        return _flush_listenbrainz(data_dir, settings, base, timeout, gap)


def submit_listen(data_dir, track, listened_at=None, *, played=None, skipped=False,
                  api_base=None, timeout=TIMEOUT, gap=RATE_GAP):
    """Queues and submits a single listen when scrobbling is enabled and the play qualifies."""
    settings = load_settings(data_dir)
    service = settings['service']
    if not online(data_dir):
        return {
            'ok': False, 'status': 'offline', 'sent': 0,
            'queued': len(load_queue(data_dir, service=service)),
            'auth_error': False, 'error': 'online lookups are off',
        }
    if not (settings['enabled'] and _is_connected(settings)):
        return {
            'ok': False, 'status': 'disabled', 'sent': 0,
            'queued': len(load_queue(data_dir, service=service)),
            'auth_error': False, 'error': None,
        }
    is_skipped = bool(skipped) or (isinstance(track, dict) and bool(track.get('skipped')))
    effective_played = played
    if effective_played is None and isinstance(track, dict):
        if 'played' in track and track['played'] is not None:
            effective_played = track['played']
        elif 'listened' in track and track['listened'] is not None:
            effective_played = track['listened']
    if is_skipped:
        return {
            'ok': True, 'status': 'ignored', 'sent': 0,
            'queued': len(load_queue(data_dir, service=service)),
            'auth_error': False, 'error': None,
        }
    if effective_played is not None:
        duration = track.get('duration') if isinstance(track, dict) else None
        if not counts_as_listen(effective_played, duration):
            return {
                'ok': True, 'status': 'ignored', 'sent': 0,
                'queued': len(load_queue(data_dir, service=service)),
                'auth_error': False, 'error': None,
            }
    meta = _build_track_metadata(track)
    if not meta:
        return {
            'ok': False, 'status': 'invalid_track', 'sent': 0,
            'queued': len(load_queue(data_dir, service=service)),
            'auth_error': False, 'error': 'missing artist or title',
        }
    stamp = _normalize_timestamp(listened_at)
    if stamp is None:
        return {
            'ok': False, 'status': 'invalid_timestamp', 'sent': 0,
            'queued': len(load_queue(data_dir, service=service)),
            'auth_error': False, 'error': 'invalid listened_at timestamp',
        }
    _validate_api_base(API_BASE if api_base is None else api_base)
    item = {'service': service, 'listened_at': stamp, 'track_metadata': meta}
    state, queued_len = _enqueue_item(data_dir, item)
    if state == 'duplicate':
        return {
            'ok': True, 'status': 'duplicate', 'sent': 0,
            'queued': queued_len, 'auth_error': False, 'error': None,
        }
    if settings['auth_error']:
        return {
            'ok': False, 'status': 'auth_error', 'sent': 0,
            'queued': queued_len, 'auth_error': True, 'error': _auth_error_message(settings),
        }
    return flush_queue(data_dir, api_base=api_base, timeout=timeout, gap=gap)


def _resolve_track(data_dir, song_path, artist, title, album, duration):
    if artist or title:
        return {'artist': artist or '', 'title': title or '', 'album': album or '', 'duration': duration}
    if not song_path:
        return None
    from lyrics import track_for
    from store import Store
    store = Store(os.path.join(data_dir, 'taste.db'))
    try:
        return track_for(store, song_path)
    finally:
        store.close()


def _parse_cli(argv):
    parser = argparse.ArgumentParser(prog='scrobble.py', add_help=True)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument('--playing-now', dest='playing_now', nargs='?', const='', metavar='SONG_PATH')
    group.add_argument('--listen', dest='listen', nargs='?', const='', metavar='SONG_PATH')
    group.add_argument('--flush', action='store_true')
    group.add_argument('--check-token', dest='check_token', action='store_true')
    group.add_argument('--status', action='store_true')
    group.add_argument('--set-enabled', dest='set_enabled', choices=('on', 'off'))
    group.add_argument('--disconnect', action='store_true')
    group.add_argument('--listenbrainz-login', dest='listenbrainz_login', action='store_true')
    parser.add_argument('--data-dir', dest='data_dir', default=None)
    parser.add_argument('--artist', default=None)
    parser.add_argument('--title', default=None)
    parser.add_argument('--album', default=None)
    parser.add_argument('--duration', type=float, default=None)
    parser.add_argument('--played', type=float, default=None)
    parser.add_argument('--at', type=float, default=None)
    parser.add_argument('--skipped', action='store_true')
    parser.add_argument('--stdin', action='store_true')
    return parser.parse_args(argv)


def main(argv=None, *, api_base=None, timeout=TIMEOUT, gap=RATE_GAP):
    argv = sys.argv[1:] if argv is None else argv
    if not argv:
        print(__doc__)
        return 2
    try:
        args = _parse_cli(argv)
    except SystemExit as exc:
        return exc.code if isinstance(exc.code, int) else 2

    folder = args.data_dir or default_data_dir()
    if args.status:
        result = get_status(folder)
        print(json.dumps(result, ensure_ascii=False))
        return 0

    if args.set_enabled is not None:
        save_settings(folder, enabled=args.set_enabled == 'on')
        print(json.dumps(get_status(folder), ensure_ascii=False))
        return 0

    if args.disconnect:
        print(json.dumps(disconnect(folder), ensure_ascii=False))
        return 0

    if args.listenbrainz_login:
        token = sys.stdin.readline().strip() if args.stdin else ''
        result = listenbrainz_login(
            folder, token, api_base=API_BASE if api_base is None else api_base, timeout=timeout,
        )
        print(json.dumps(result, ensure_ascii=False))
        return 0 if result['ok'] else 1

    if args.check_token:
        token = sys.stdin.readline().strip() if args.stdin else load_settings(folder)['token']
        result = check_token(
            token, data_dir=folder, api_base=API_BASE if api_base is None else api_base, timeout=timeout,
        )
        print(json.dumps(result, ensure_ascii=False))
        return 0 if result['ok'] and result['valid'] is True else 1

    if args.flush:
        result = flush_queue(folder, api_base=api_base, timeout=timeout, gap=gap)
        print(json.dumps(result, ensure_ascii=False))
        return 0 if result['ok'] or result['status'] in ('disabled', 'offline', 'empty', 'busy') else 1

    if args.playing_now is not None:
        if not enabled(folder):
            status_label = 'offline' if not online(folder) else 'disabled'
            result = {'ok': False, 'status': status_label, 'auth_error': False,
                      'error': 'online lookups are off' if status_label == 'offline' else None}
        else:
            track = _resolve_track(folder, args.playing_now, args.artist, args.title, args.album, args.duration)
            result = submit_playing_now(folder, track, api_base=api_base, timeout=timeout)
        print(json.dumps(result, ensure_ascii=False))
        return 0 if result['ok'] or result['status'] in ('disabled', 'offline') else 1

    if args.listen is not None:
        if not enabled(folder):
            status_label = 'offline' if not online(folder) else 'disabled'
            svc = load_settings(folder)['service']
            result = {'ok': False, 'status': status_label, 'sent': 0,
                      'queued': len(load_queue(folder, service=svc)),
                      'auth_error': False, 'error': 'online lookups are off' if status_label == 'offline' else None}
        else:
            track = _resolve_track(folder, args.listen, args.artist, args.title, args.album, args.duration)
            result = submit_listen(
                folder, track, args.at, played=args.played, skipped=args.skipped,
                api_base=api_base, timeout=timeout, gap=gap,
            )
        print(json.dumps(result, ensure_ascii=False))
        return 0 if result['ok'] or result['status'] in ('disabled', 'offline') else 1

    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
