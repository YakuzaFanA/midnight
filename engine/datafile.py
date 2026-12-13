"""Reading and safely writing the small JSON and text files in the data folder."""
import contextlib
import json
import os
import tempfile
import time

LOCK_STALE_SECONDS = 60.0


def data_dir():
    return os.environ.get('MIDNIGHT_DIR') or os.path.join(os.environ['APPDATA'], 'Midnight')


def online(folder=None):
    """False when "Online lookups" is off in Midnight's settings: then nothing may be asked on the web."""
    return not os.path.exists(os.path.join(folder or data_dir(), 'no_online'))


def moved(path, folder):
    """A saved file path whose file is gone, found again by its name in folder (the data folder was moved or renamed).
    Otherwise path as it is."""
    if not path or os.path.exists(path):
        return path
    # only a file that sat in a folder of that name (art, lyrics): an unrelated cover.jpg elsewhere is not ours
    if os.path.basename(os.path.dirname(path)).lower() != os.path.basename(os.path.normpath(folder)).lower():
        return path
    again = os.path.join(folder, os.path.basename(path))
    return again if os.path.isfile(again) else path


def read_json(path):
    """The JSON object in path, or {} when the file is missing, broken or not an object."""
    try:
        with open(path, encoding='utf-8') as f:
            data = json.load(f)
    except (OSError, ValueError, UnicodeDecodeError):
        return {}
    return data if isinstance(data, dict) else {}


def _keep_damaged(path):
    """Moves a damaged file aside as path.damaged; an older .damaged copy is kept under a numbered name."""
    target, n = os.fspath(path) + '.damaged', 1
    while os.path.exists(target):
        n += 1
        target = f'{os.fspath(path)}.damaged{n}'
    os.replace(path, target)


def read_json_kept(path):
    """The JSON object in path, or {} when missing or damaged (moving a damaged file to .damaged); raises other read errors."""
    try:
        with open(path, encoding='utf-8') as f:
            data = json.load(f)
    except FileNotFoundError:
        return {}
    except (ValueError, UnicodeDecodeError):
        _keep_damaged(path)
        return {}
    if not isinstance(data, dict):
        _keep_damaged(path)
        return {}
    return data


def replace_with_retry(src, dst, retries=20, delay=0.05):
    """Replaces dst with src, retrying PermissionError briefly while a Windows reader holds dst open."""
    for attempt in range(retries):
        try:
            os.replace(src, dst)
            return
        except PermissionError:
            if attempt + 1 >= retries:
                raise
            time.sleep(delay)


def write_text(path, text):
    """Writes through a temporary file and a rename, so a reader never sees a half-written file."""
    folder = os.path.dirname(path) or '.'
    os.makedirs(folder, exist_ok=True)
    temp_path = None
    try:
        with tempfile.NamedTemporaryFile('w', dir=folder, prefix=os.path.basename(path) + '.', suffix='.tmp',
                                         delete=False, encoding='utf-8', newline='') as f:
            temp_path = f.name
            f.write(text)
            f.flush()
            os.fsync(f.fileno())
        replace_with_retry(temp_path, path)
    except BaseException:
        if temp_path:
            try:
                os.unlink(temp_path)
            except OSError:
                pass
        raise


def write_json(path, data):
    write_text(path, json.dumps(data, ensure_ascii=False))


@contextlib.contextmanager
def file_lock(path, wait=2.0, stale=LOCK_STALE_SECONDS):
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
            except FileNotFoundError:
                continue
            except OSError:
                pass
            if time.monotonic() >= deadline:
                break
            time.sleep(0.01)
        except PermissionError:
            # On Windows, opening a lock file while an unlink is still pending raises PermissionError.
            if time.monotonic() >= deadline:
                if os.path.exists(path):
                    break
                raise
            time.sleep(0.01)
    try:
        yield acquired
    finally:
        if acquired:
            for _ in range(10):
                try:
                    os.unlink(path)
                    break
                except FileNotFoundError:
                    break
                except PermissionError:
                    time.sleep(0.01)
                except OSError:
                    break
