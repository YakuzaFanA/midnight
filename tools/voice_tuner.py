"""Live tuner for the DJ voice. Move a slider, press Speak (or turn on Auto), and hear the result.

Run:  python tools/voice_tuner.py   (or double-click Voice tuner.bat)
Sliders are saved to voice.json in the data folder, so the DJ uses them straight away."""
import os
import sys
import threading
import tkinter as tk
import winsound
from tkinter import ttk

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'engine'))
import voice_base  # noqa: E402
import tts  # noqa: E402

SAMPLES = (
    "That was a burst of sunshine in the middle of the night. Coming up next, Euratcha, by CSR. Sometimes the quietest moments are the loudest.",
    "Sometimes a fresh beginning needs a little pushing. Up next, Come On, Let's Go, by Tyler, The Creator. Let's see where that takes us.",
    "That one left the room feeling a little warmer. Playing next, Brand New Start, by Alter Bridge.",
)
DIALS = (
    ('turbo_temperature', 'Energy and variety *', 0.3, 1.3, 0.05),
    ('temperature', 'Energy and variety *', 0.2, 1.2, 0.05),
    ('depth_temperature', 'Vocal detail variety *', 0.2, 1.2, 0.05),
    ('top_k', 'Freedom (top k) *', 5, 100, 1),
    ('seed', 'Take (seed) *', 0, 9999, 1),
    ('pace', 'Pace (below 1 = more time for the words)', 0.8, 1.1, 0.01),
    ('max_pause', 'Longest pause inside a line (s)', 0.1, 1.5, 0.05),
    ('tease_pause', 'Pause after the opening (s)', 0.3, 4.0, 0.1),
    ('closing_pause', 'Pause before the closing line (s)', 0.2, 3.0, 0.1),
    ('loudness', 'Loudness', 0.03, 0.2, 0.005),
    ('warmth', 'Radio warmth (dB at 200 Hz)', 0.0, 6.0, 0.5),
    ('compression', 'Radio compression (1 = off)', 1.0, 4.0, 0.1),
)


def shown_dials(voice=None):
    """The sliders the running voice listens to: Turbo has no Sesame sampling dials, Sesame ignores Turbo's."""
    if voice is None:
        found = tts.local_voice()
        voice = found[0] if found else 'sesame'
    turbo_only = {'turbo_temperature'}
    sesame_only = set(voice_base.VOICE_DIALS) - set(voice_base.TURBO_DIALS)
    hidden = sesame_only if voice == 'turbo' else turbo_only
    return [d for d in DIALS if d[0] not in hidden]


save = voice_base.save_settings


class Tuner(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title('Midnight voice tuner')
        self.geometry('640x640')
        self.values = voice_base.load_settings()
        self.vars = {}
        self.busy = False
        self.pending = False
        pad = {'padx': 14, 'pady': 4}
        for key, label, low, high, step in shown_dials():
            row = ttk.Frame(self)
            row.pack(fill='x', **pad)
            ttk.Label(row, text=label, width=32).pack(side='left')
            var = tk.DoubleVar(value=self.values[key])
            self.vars[key] = var
            shown = ttk.Label(row, width=7, text=self.fmt(key, var.get()))
            shown.pack(side='right')
            scale = ttk.Scale(row, from_=low, to=high, variable=var, command=lambda _v, k=key, s=step, w=shown: self.moved(k, s, w))
            scale.pack(side='left', fill='x', expand=True, padx=8)
        ttk.Label(self, text='* records the line again (about 15 seconds). Every other slider replays at once.',
                  foreground='#666').pack(anchor='w', **pad)
        ttk.Label(self, text='Line to speak').pack(anchor='w', **pad)
        self.text = tk.Text(self, height=5, wrap='word')
        self.text.pack(fill='x', **pad)
        self.text.insert('1.0', SAMPLES[0])
        bar = ttk.Frame(self)
        bar.pack(fill='x', **pad)
        ttk.Button(bar, text='Speak', command=self.speak).pack(side='left')
        ttk.Button(bar, text='Next sample line', command=self.next_sample).pack(side='left', padx=8)
        ttk.Button(bar, text='Reset to defaults', command=self.reset).pack(side='left')
        self.auto = tk.BooleanVar(value=False)
        ttk.Checkbutton(bar, text='Auto-speak when I let go of a slider', variable=self.auto).pack(side='right')
        self.status = ttk.Label(self, text='Loading the voice...', wraplength=600)
        self.status.pack(fill='x', **pad)
        self.sample = 0
        self.bind_all('<ButtonRelease-1>', self.released)
        threading.Thread(target=self.warm, daemon=True).start()

    def warm(self):
        """Loads the voice as soon as the tuner opens and keeps it awake while the tuner is open."""
        ready = False
        while True:
            up = tts.keep_local_alive()
            if not up:
                tts.start_local_server()
            if up != ready:
                ready = up
                text = 'Voice ready. Changes are saved as you move the sliders.' if up else 'Loading the voice...'
                self.after(0, lambda t=text: self.busy or self.status.config(text=t))
            threading.Event().wait(60 if up else 5)

    @staticmethod
    def fmt(key, value):
        return str(int(round(value))) if key in ('top_k', 'seed') else f'{value:.3f}'.rstrip('0').rstrip('.')

    def moved(self, key, step, label):
        value = round(self.vars[key].get() / step) * step
        self.values[key] = int(value) if key in ('top_k', 'seed') else round(value, 4)
        label.config(text=self.fmt(key, self.values[key]))
        save(self.values)

    def released(self, _event):
        if self.auto.get():
            self.after(50, self.speak)

    def next_sample(self):
        self.sample = (self.sample + 1) % len(SAMPLES)
        self.text.delete('1.0', 'end')
        self.text.insert('1.0', SAMPLES[self.sample])

    def reset(self):
        self.values = dict(voice_base.DEFAULTS)
        for key, var in self.vars.items():
            var.set(self.values[key])
        save(self.values)
        self.status.config(text='Defaults restored and saved.')

    def speak(self):
        if self.busy:
            self.pending = True
            return
        text = self.text.get('1.0', 'end').strip()
        if not text:
            return
        self.busy = True
        self.status.config(text='Making the line...')
        threading.Thread(target=self.work, args=(text,), daemon=True).start()

    def work(self, text):
        out = os.path.join(os.path.dirname(voice_base.settings_path()), 'voice_lab.wav')
        try:
            done = tts.synthesize_local(text, out)
            message = 'Playing it now.' if done else 'The voice is still loading (it needs a minute or two after a start). Press Speak again soon.'
            self.after(0, lambda: self.status.config(text=message))
            if done:
                winsound.PlaySound(out, winsound.SND_FILENAME)
                self.after(0, lambda: self.status.config(text='Done. Adjust a slider and speak again.'))
        except Exception as error:
            failed = f'Could not make the line: {type(error).__name__}'   # error is cleared when this block ends
            self.after(0, lambda: self.status.config(text=failed))
        finally:
            self.busy = False
            if self.pending:
                self.pending = False
                self.after(0, self.speak)


if __name__ == '__main__':
    Tuner().mainloop()
