"""The DJ voice with Chatterbox-Turbo (fallback when VoxCPM2 is not installed): about 2 seconds a line, about 2 GB.

Run with tts-local/.venv-cb. Also holds the listen-and-retry loop (Whisper) that VoxCPM2 reuses."""
import os
import sys
import tempfile

import voice_base as base

MAX_TAKES = 5  # most takes tried for one part before the best is used
LISTENER_MODEL = 'openai/whisper-base.en'
MATCHER_MODEL = 'microsoft/wavlm-base-plus-sv'  # speaker check, run on the processor to keep graphics memory free
SAME_VOICE = 0.86   # Midnight's takes score 0.87-0.96 against his clip, other speakers 0.68-0.78
# His pitch stays within this share of the clip's (takes measured 0.83-1.30, the calm opening as low as 0.72); a take
# far outside it sounds like another person even when the speaker check passes (a First Luck intro at 1.45 did)
PITCH_RANGE = (0.65, 1.4)


class TurboVoice(base.BaseVoice):
    listener = None   # the Whisper pipeline once loaded; False when it could not be loaded
    matcher = None    # (feature extractor, speaker model, clip embedding) once loaded; False when it failed to load
    clip_pitch = None  # median pitch of the voice clip in Hz once measured; False when it could not be
    reference = None  # the voice clip the takes are compared with
    device = 'cuda'

    def __init__(self):
        import torch
        from chatterbox.tts_turbo import ChatterboxTurboTTS
        self.torch = torch
        self.fast = False
        self.model = ChatterboxTurboTTS.from_pretrained('cuda')
        self.reference = reference_clip()
        self.model.prepare_conditionals(self.reference)
        self.generate(base.WARMUP_TEXT, cfg=base.DEFAULTS)

    def say(self, text, cfg, seed):
        self.torch.manual_seed(seed)
        with self.torch.inference_mode():
            wav = self.model.generate(text, temperature=cfg['turbo_temperature'])
        return wav.squeeze().to(self.torch.float32).cpu().numpy()

    def hear(self, audio):
        """What a listener (Whisper) hears in a take, or None when the listener is not available."""
        try:
            if self.listener is None:
                from transformers import pipeline
                self.listener = pipeline('automatic-speech-recognition', model=LISTENER_MODEL,
                                         device=0 if self.device == 'cuda' else -1)
            import librosa
            audio16 = librosa.resample(audio, orig_sr=base.RATE, target_sr=16000)
            return self.listener({'raw': audio16, 'sampling_rate': 16000})['text']
        except Exception:
            self.listener = False  # do not try again; takes are then used without the check
            return None

    def similarity(self, audio, rate=base.RATE):
        """How much a take sounds like the voice clip (cosine of speaker embeddings, about 0.9 for Midnight), or None
        when the check is not available."""
        if self.matcher is False:
            return None
        try:
            if self.matcher is None:
                import soundfile as sf
                from transformers import AutoFeatureExtractor, WavLMForXVector
                self.matcher = (AutoFeatureExtractor.from_pretrained(MATCHER_MODEL),
                                WavLMForXVector.from_pretrained(MATCHER_MODEL).eval(), None)
                clip, clip_rate = sf.read(self.reference, dtype='float32')
                self.matcher = self.matcher[:2] + (self.embed(clip if clip.ndim == 1 else clip.mean(1), clip_rate),)
            return float(self.matcher[2] @ self.embed(audio, rate))
        except Exception:
            self.matcher = False  # do not try again; takes are then used without the check
            return None

    def pitch_ratio(self, audio, rate=base.RATE):
        """A take's median pitch as a share of the clip's (about 0.8-1.4 for Midnight), or None when unknown."""
        try:
            import soundfile as sf
            if self.clip_pitch is None:
                clip, clip_rate = sf.read(self.reference, dtype='float32')
                self.clip_pitch = median_pitch(clip if clip.ndim == 1 else clip.mean(1), clip_rate) or False
            take = median_pitch(audio, rate)
            return take / self.clip_pitch if take and self.clip_pitch else None
        except Exception:
            self.clip_pitch = False
            return None

    def embed(self, audio, rate):
        import librosa
        import torch
        features, model, _clip = self.matcher
        audio16 = librosa.resample(audio.astype('float32'), orig_sr=rate, target_sr=16000)
        with torch.no_grad():
            vector = model(**features(audio16, sampling_rate=16000, return_tensors='pt')).embeddings[0]
        return torch.nn.functional.normalize(vector, dim=-1)

    def generate(self, text, previous=None, cfg=None, warmup=False):
        """The raw recording of one part.
        - end_trick: the voice says one more sentence ("Enjoy.") which is cut off again, so the artist's name ends
          like a statement instead of rising like a question.
        - clear_takes: Whisper listens to each take; a misheard word means another take (up to MAX_TAKES), and the
          clearest take wins. A take that drifted into another speaker's voice counts as unclear.
        The seed counts up per take, so the same line always gives the same result."""
        cfg = cfg or base.DEFAULTS
        if warmup or (cfg['end_trick'] < 0.5 and cfg['clear_takes'] < 0.5):
            return self.say(text, cfg, cfg['seed'])
        best = None
        for attempt in range(MAX_TAKES):
            seed = cfg['seed'] + attempt
            if cfg['end_trick'] >= 0.5:
                audio = base.trim_extra_sentence(self.say(text.rstrip() + ' ' + base.TRICK_WORD, cfg, seed))
                if audio is None:
                    continue                       # the extra sentence could not be cut off cleanly: another take
            else:
                audio = self.say(text, cfg, seed)
            if cfg['clear_takes'] < 0.5 or self.listener is False:
                return audio
            heard = self.hear(audio)
            if heard is None:
                return audio
            similarity, pitch = self.similarity(audio), self.pitch_ratio(audio)
            score = take_score(base.clarity(text, heard), similarity, pitch)
            if best is None or score > best[0]:
                best = (score, audio, heard, similarity, pitch)
            if score[:2] >= (1, base.CLEAR_ENOUGH):
                break
        if best:
            log_heard(text, best[2], best[0], best[3], best[4])
            return best[1]
        return self.say(text, cfg, cfg['seed'])


HEARD_LOG = 'voice_heard.tsv'   # what Whisper heard in each line used, to find words the voice says wrong
HEARD_KEPT = 500


def log_heard(text, heard, score, similarity=None, pitch=None):
    """Adds "clarity, his voice, voice score, pitch share, meant, heard" for the take used to the log in the data
    folder (newest last)."""
    path = os.path.join(os.path.dirname(base.settings_path()), HEARD_LOG)
    try:
        with open(path, encoding='utf-8') as f:
            lines = f.readlines()[-(HEARD_KEPT - 1):]
    except OSError:
        lines = []
    clean = lambda t: ' '.join(str(t).split())  # noqa: E731
    number = lambda v: '' if v is None else f'{v:.2f}'  # noqa: E731
    lines.append('\t'.join([f'{score[1]:.2f}', str(score[0]), number(similarity), number(pitch), clean(text),
                            clean(heard)]) + '\n')
    try:
        with open(path, 'w', encoding='utf-8') as f:
            f.writelines(lines)
    except OSError:
        pass


def median_pitch(audio, rate):
    """The median pitch of the voiced parts in Hz, or None when there is no clear voice."""
    import librosa
    import numpy as np
    audio16 = librosa.resample(np.asarray(audio, dtype=np.float32), orig_sr=rate, target_sr=16000)
    f0, _voiced, _prob = librosa.pyin(audio16, fmin=60, fmax=400, sr=16000)
    f0 = f0[~np.isnan(f0)]
    return float(np.median(f0)) if len(f0) else None


def his_voice(similarity, pitch):
    """True when a take sounds like Midnight: close to his clip and at his usual pitch (unknown counts as his)."""
    return ((similarity is None or similarity >= SAME_VOICE)
            and (pitch is None or PITCH_RANGE[0] <= pitch <= PITCH_RANGE[1]))


def take_score(clarity, similarity, pitch=None):
    """Ranks takes: Midnight's own voice first, then the clearest words, then the closest to his clip."""
    return (1 if his_voice(similarity, pitch) else 0, clarity, similarity or 0.0)


MIN_REFERENCE_SECONDS = 5.5


def chosen_clip():
    """voice_ref.wav in the data folder, when present and long enough."""
    path = os.path.join(os.path.dirname(base.settings_path()), 'voice_ref.wav')
    try:
        import soundfile as sf
        return path if sf.info(path).duration >= MIN_REFERENCE_SECONDS else None
    except Exception:
        return None


def reference_clip():
    """voice_ref.wav, else the two bundled clips joined with a short gap (Turbo needs over five seconds of voice)."""
    picked = chosen_clip()
    if picked:
        return picked
    import numpy as np
    import soundfile as sf
    import librosa
    clips = [librosa.load(path, sr=base.RATE)[0] for path, _text in base.REFS]
    joined = np.concatenate([clips[0], np.zeros(int(base.RATE * 0.3), np.float32), clips[1]])
    out = os.path.join(tempfile.gettempdir(), 'aimp_midnight_voice_ref.wav')
    sf.write(out, joined, base.RATE)
    return out


def main():
    return base.serve(TurboVoice)


if __name__ == '__main__':
    sys.exit(main())
