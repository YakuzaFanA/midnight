"""Phone-friendly live tuner for the DJ voice.

Run:  python tools/voice_tuner_web.py
It prints a link. Open it on any device on your Tailscale network. The page has the same sliders as the desktop tuner;
Speak makes the line on the PC and plays it on the device you are holding.

Only the Tailscale address and this PC are listened on (never your Wi-Fi), and every request needs the secret token in the link."""
import json
import os
import secrets
import subprocess
import sys
import threading
from http.server import BaseHTTPRequestHandler
from socketserver import ThreadingMixIn
from urllib.parse import parse_qs, urlparse

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'engine'))
import voice_base  # noqa: E402
import tts  # noqa: E402


class TunerServer(ThreadingMixIn, voice_base.ExclusiveServer):
    """One tuner per port, like the voice server (Windows would otherwise let a second copy bind the same port)."""
    daemon_threads = True

PORT = int(os.environ.get('MIDNIGHT_TUNER_PORT', '8766'))
MAX_BODY = 4000
MAX_TEXT = 400
SAMPLES = (
    "That was a burst of sunshine in the middle of the night. Coming up next, Euratcha, by CSR. Sometimes the quietest moments are the loudest.",
    "Sometimes a fresh beginning needs a little pushing. Up next, Come On, Let's Go, by Tyler, The Creator. Let's see where that takes us.",
    "That one left the room feeling a little warmer. Playing next, Brand New Start, by Alter Bridge.",
)
LABELS = {
    'turbo_temperature': 'Energy and variety', 'temperature': 'Energy and variety', 'depth_temperature': 'Vocal detail variety', 'top_k': 'Freedom (top k)',
    'seed': 'Take (seed)', 'pace': 'Pace (below 1 = more time for the words)', 'max_pause': 'Longest pause inside a line (s)', 'tease_pause': 'Pause after the opening (s)', 'closing_pause': 'Pause before the closing line (s)',
    'loudness': 'Loudness', 'warmth': 'Radio warmth (dB at 200 Hz)', 'compression': 'Radio compression (1 = off)',
}
STEPS = {'pace': 0.01, 'turbo_temperature': 0.05, 'temperature': 0.05, 'depth_temperature': 0.05, 'top_k': 1, 'seed': 1, 'max_pause': 0.05, 'tease_pause': 0.1,
         'closing_pause': 0.1, 'loudness': 0.005, 'warmth': 0.5, 'compression': 0.1}
PAGE = """<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Midnight voice tuner</title><style>
:root{--bg:#080D1F;--panel:#0F1730;--raised:#18224A;--text:#E8E4DA;--mist:#9AA3B5;--accent:#E8765C;--soot:#1A0E0B}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--text);font:16px system-ui,sans-serif;padding:16px;max-width:560px;margin-inline:auto}
h1{font-size:20px;margin:0 0 12px}.row{background:var(--panel);border-radius:10px;padding:10px 14px;margin:8px 0}
.row label{display:flex;justify-content:space-between;color:var(--mist);font-size:14px}.row output{color:var(--text)}
input[type=range]{width:100%;accent-color:var(--accent);margin:8px 0 2px}textarea{width:100%;min-height:110px;border-radius:10px;border:0;background:var(--raised);color:var(--text);padding:10px;font:inherit}
.bar{display:flex;gap:8px;flex-wrap:wrap;margin:10px 0}button{border:0;border-radius:8px;padding:12px 16px;font:inherit;background:var(--raised);color:var(--text)}
button.go{background:var(--accent);color:var(--soot);font-weight:700}#st{color:var(--mist);min-height:1.4em}audio{width:100%;margin-top:8px}
</style></head><body><h1>Midnight voice tuner</h1><div id="dials"></div>
<textarea id="text"></textarea><div class="bar"><button class="go" id="speak">Speak</button><button id="next">Next sample</button><button id="reset">Reset</button>
<label style="color:var(--mist);align-self:center"><input type="checkbox" id="auto"> Auto-speak</label></div><div id="st">Ready.</div><audio id="audio" controls></audio>
<script>
const token=new URLSearchParams(location.search).get('t')||'';const dials=%DIALS%;const samples=%SAMPLES%;let values={},busy=false,again=false,s=0;
const q=p=>p+'?t='+encodeURIComponent(token);const st=m=>document.getElementById('st').textContent=m;
function fmt(k,v){return (k==='top_k'||k==='seed')?String(Math.round(v)):String(Math.round(v*1000)/1000)}
async function load(){const r=await fetch(q('/settings'));values=await r.json();const box=document.getElementById('dials');box.innerHTML='';
 for(const d of dials){const row=document.createElement('div');row.className='row';row.innerHTML=`<label>${d.label}<output></output></label><input type="range" min="${d.low}" max="${d.high}" step="${d.step}">`;box.appendChild(row);
  const r=row.querySelector('input'),o=row.querySelector('output');r.value=values[d.key];o.textContent=fmt(d.key,values[d.key]);
  r.oninput=()=>{values[d.key]=Number(r.value);o.textContent=fmt(d.key,values[d.key])};r.onchange=()=>{if(document.getElementById('auto').checked)speak()}}}
async function speak(){if(busy){again=true;return}busy=true;st('Making the line... (15 to 30 seconds)');
 try{const r=await fetch(q('/speak'),{method:'POST',body:JSON.stringify({text:document.getElementById('text').value,settings:values})});
  if(!r.ok){st(r.status===503?'The voice is still loading. Try again in a minute.':'Could not make the line ('+r.status+').');}
  else{const b=await r.blob();const a=document.getElementById('audio');a.src=URL.createObjectURL(b);a.play().catch(()=>{});st('Done. Adjust a slider and speak again.')}}
 catch(e){st('Could not reach the PC.')}busy=false;if(again){again=false;speak()}}
document.getElementById('speak').onclick=speak;document.getElementById('next').onclick=()=>{s=(s+1)%samples.length;document.getElementById('text').value=samples[s]};
document.getElementById('reset').onclick=async()=>{await fetch(q('/reset'),{method:'POST'});await load();st('Defaults restored.')};
document.getElementById('text').value=samples[0];load();
</script></body></html>"""


def tailscale_ip():
    for exe in ('tailscale', r'C:\Program Files\Tailscale\tailscale.exe'):
        try:
            out = subprocess.run([exe, 'ip', '-4'], capture_output=True, text=True, timeout=5).stdout.split()
            if out:
                return out[0]
        except (OSError, subprocess.SubprocessError):
            continue
    return None


def hidden_dials():
    """Dials the running voice ignores: Sesame's sampling dials under Turbo, Turbo's under Sesame."""
    found = tts.local_voice()
    if found and found[0] == 'turbo':
        return set(voice_base.VOICE_DIALS) - set(voice_base.TURBO_DIALS)
    return {'turbo_temperature'}


def page():
    dials = [{'key': k, 'label': LABELS[k], 'low': voice_base.LIMITS[k][0], 'high': voice_base.LIMITS[k][1], 'step': STEPS[k]}
             for k in LABELS if k not in hidden_dials()]
    return PAGE.replace('%DIALS%', json.dumps(dials)).replace('%SAMPLES%', json.dumps(SAMPLES))


def clean_settings(data):
    """Only the known dials, as numbers, clamped to their limits."""
    values = dict(voice_base.DEFAULTS)
    if isinstance(data, dict):
        for key, (low, high) in voice_base.LIMITS.items():
            value = data.get(key)
            if isinstance(value, (int, float)) and not isinstance(value, bool):
                values[key] = type(voice_base.DEFAULTS[key])(min(max(value, low), high))
    return values


save_settings = voice_base.save_settings


def make_handler(token, speak=None):
    speak = speak or tts.synthesize_local

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def allowed(self):
            given = parse_qs(urlparse(self.path).query).get('t', [''])[0]
            return secrets.compare_digest(given.encode(), token.encode())

        def reply(self, code, body=b'', kind='text/plain'):
            self.send_response(code)
            self.send_header('content-type', kind)
            self.send_header('content-length', str(len(body)))
            self.send_header('cache-control', 'no-store')
            self.end_headers()
            self.wfile.write(body)

        def route(self):
            return urlparse(self.path).path

        def do_GET(self):
            if not self.allowed():
                return self.reply(403)
            if self.route() == '/':
                return self.reply(200, page().encode(), 'text/html; charset=utf-8')
            if self.route() == '/settings':
                return self.reply(200, json.dumps(voice_base.load_settings()).encode(), 'application/json')
            self.reply(404)

        def drain(self, size):
            # Windows resets the connection if a reply goes out before the request body was read.
            left = min(size, 1_000_000)
            while left > 0:
                chunk = self.rfile.read(min(left, 65536))
                if not chunk:
                    break
                left -= len(chunk)

        def do_POST(self):
            size = max(0, int(self.headers.get('content-length') or 0))
            if not self.allowed():
                self.drain(size)
                return self.reply(403)
            if size > MAX_BODY:
                self.drain(size)
                return self.reply(413)
            if self.route() == '/reset':
                save_settings(dict(voice_base.DEFAULTS))
                return self.reply(200)
            if self.route() != '/speak':
                return self.reply(404)
            try:
                data = json.loads(self.rfile.read(size))
                text = str(data['text']).strip()[:MAX_TEXT]
                if not text:
                    raise ValueError
            except (ValueError, KeyError, TypeError):
                return self.reply(400)
            save_settings(clean_settings(data.get('settings')))
            out = os.path.join(os.path.dirname(voice_base.settings_path()), 'voice_lab_web.wav')
            try:
                done = speak(text, out)
            except Exception:
                return self.reply(500)
            if not done:
                return self.reply(503)
            with open(done, 'rb') as f:
                self.reply(200, f.read(), 'audio/wav')
    return Handler


def main():
    token = secrets.token_urlsafe(16)
    ip = tailscale_ip()
    servers = []
    for host in ['127.0.0.1'] + ([ip] if ip else []):
        try:
            servers.append(TunerServer((host, PORT), make_handler(token)))
        except OSError as error:
            print(f'Could not listen on {host}:{PORT}: {error}')
    if not servers:
        return 1
    for server in servers[1:]:
        threading.Thread(target=server.serve_forever, daemon=True).start()
    link = f'http://{ip or "127.0.0.1"}:{PORT}/?t={token}'
    try:
        path = os.path.join(os.path.dirname(voice_base.settings_path()), 'tuner_link.txt')
        with open(path, 'w', encoding='utf-8') as f:
            f.write(link + '\n')
    except OSError:
        pass
    print('Open this on your phone (Tailscale must be on):')
    print('  ' + link)
    print('Press Ctrl+C to stop.')
    try:
        servers[0].serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
