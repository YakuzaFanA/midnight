"""The DJ voice with VoxCPM2 (the default): the voice clip read in the style of a warm, charismatic radio DJ.

Run with tts-local/.venv-voxcpm. Uses Turbo's listen-and-retry. By default (MIDNIGHT_TTS_DEVICE=park) the model waits in
RAM and moves to the graphics card only to record (about a second each way): a line takes about 8 s there instead of
30-50 s on the processor, and the card is free again PARK_AFTER seconds after the last line. If the card is busy or
missing it records from RAM. MIDNIGHT_TTS_DEVICE=cpu never touches the card; MIDNIGHT_TTS_DEVICE=cuda keeps the model on it
(about 5-6.5 GB) and exits soon after recording."""
import os
import sys

import voice_base as base
import turbo_server

MODEL = 'openbmb/VoxCPM2'
# A calm, relaxed style note and the calmest clip sounded flat; this note with the livelier clip has more personality
STYLE = ('(A charismatic, warm radio DJ with a smile in his voice, expressive and playful, rich deep tone, '
         'natural rise and fall, talking to one friend)')
# The session opening is always calm and unhurried, never excited
OPENING_STYLE = ('(A calm, warm late-night radio DJ, relaxed and unhurried, low easy voice with a soft smile, '
                 'talking to one friend)')
CLIP_NAME = 'voice_ref_voxcpm.wav'   # its own clip in the data folder; Turbo keeps voice_ref.wav
DEVICE = os.environ.get('MIDNIGHT_TTS_DEVICE', 'park').lower()
PARK_AFTER = 20   # seconds after the last line before the model goes back to RAM (a batch of intros stays on the card)
# seconds without a line before the voice exits: RAM is plentiful, the graphics card is not
IDLE_EXIT = 90 if DEVICE == 'cuda' else 1800
IDLE_EXIT_DJ_OFF = 20
CPU_THREADS = 8   # of 20 cores, so Midnight and the rest of the computer stay quick while lines are recorded


def vox_clip():
    """voice_ref_voxcpm.wav in the data folder when present, else Turbo's clip."""
    path = os.path.join(os.path.dirname(base.settings_path()), CLIP_NAME)
    return path if os.path.exists(path) else turbo_server.reference_clip()


class VoxVoice(turbo_server.TurboVoice):
    style, cfg_value, steps = STYLE, 2.0, 10
    device = 'cuda' if DEVICE == 'cuda' else 'cpu'   # where the model rests (and the listener and checks run)
    on_card = False

    def __init__(self):
        import torch
        from voxcpm import VoxCPM
        self.torch = torch
        if self.device == 'cpu':
            torch.set_num_threads(CPU_THREADS)
        self.fast = False
        self.reference = vox_clip()
        self.model = VoxCPM.from_pretrained(MODEL, load_denoiser=False, device=self.device)
        self.on_card = self.device == 'cuda'
        self.rate = self.model.tts_model.sample_rate
        self.generate(base.WARMUP_TEXT, cfg=base.DEFAULTS, warmup=True)

    def move(self, device):
        """Moves the model (half precision both ways) and its caches to device ('cuda' or 'cpu')."""
        from voxcpm.model.utils import get_dtype
        tts = self.model.tts_model
        tts.to(device)
        tts.device = tts.config.device = device
        dtype = get_dtype(tts.config.dtype)
        tts.base_lm.setup_cache(1, tts.config.max_length, device, dtype)
        tts.residual_lm.setup_cache(1, tts.config.max_length, device, dtype)
        self.on_card = device == 'cuda'
        if not self.on_card and self.torch.cuda.is_available():
            self.torch.cuda.empty_cache()

    def wake(self):
        """Borrows the graphics card for recording (park mode); stays in RAM when it is busy or missing."""
        if DEVICE != 'park' or self.on_card or not self.torch.cuda.is_available():
            return
        try:
            self.move('cuda')
        except RuntimeError:   # out of graphics memory (a game, say): record from RAM this time
            self.move('cpu')

    def rest(self, idle_seconds):
        """Gives the graphics card back once no line has been asked for in PARK_AFTER seconds."""
        if DEVICE == 'park' and self.on_card and idle_seconds >= PARK_AFTER:
            self.move('cpu')

    def say(self, text, cfg, seed):
        import librosa
        import numpy as np
        self.wake()
        self.torch.manual_seed(seed)
        # The clip gives his timbre and the style note his delivery (calm for the session opening). Continuing from the
        # clip's own words matched the speaker a little closer but copied its noise and flat reading: the user heard
        # it as scratchy and monotone. Drift into another voice is caught by the speaker check instead.
        style = OPENING_STYLE if base.AI_LINE in text else self.style
        wav = self.model.generate(text=style + text, reference_wav_path=self.reference,
                                  cfg_value=self.cfg_value, inference_timesteps=self.steps)
        wav = np.asarray(wav, dtype=np.float32)
        return librosa.resample(wav, orig_sr=self.rate, target_sr=base.RATE) if self.rate != base.RATE else wav

    def generate(self, text, previous=None, cfg=None, warmup=False):
        """As Turbo, without the ending trick: VoxCPM2 already ends the artist's name like a statement."""
        return super().generate(text, previous, dict(cfg or base.DEFAULTS, end_trick=0), warmup)


def main():
    base.IDLE_EXIT, base.IDLE_EXIT_DJ_OFF = IDLE_EXIT, IDLE_EXIT_DJ_OFF
    return base.serve(VoxVoice)


if __name__ == '__main__':
    sys.exit(main())
