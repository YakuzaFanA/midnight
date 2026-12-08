"""The Sesame CSM voice (the oldest, slowest local voice, kept as the last fallback). Answers POST /speak
{"text": ...} with a WAV through voice_base. Run with tts-local/.venv-csm. Listens on 127.0.0.1 only."""
import os
import sys

import voice_base as base

MODEL = 'unsloth/csm-1b'
CACHE_LEN = 640


def frame_budget(text, cfg, prompt_len, warmup=False):
    """How many audio frames a part may use. The warm-up fills the whole fixed-size cache once, so every later part
    (prompt plus frames, normally well under CACHE_LEN) reuses it without recompiling."""
    if warmup:
        return max(16, CACHE_LEN - prompt_len)
    return 12 + cfg['frames_per_word'] * len(text.split())


class Voice(base.BaseVoice):
    def __init__(self):
        import torch
        from transformers import AutoProcessor, CsmForConditionalGeneration
        self.torch = torch
        self.proc = AutoProcessor.from_pretrained(MODEL)
        self.model = CsmForConditionalGeneration.from_pretrained(MODEL, device_map='cuda', torch_dtype=torch.bfloat16)
        self.fast = os.environ.get('MIDNIGHT_TTS_COMPILE', '0') == '1' and self.enable_fast()

    def enable_fast(self):
        """Compiled decoding with fixed-size caches (opt-in, MIDNIGHT_TTS_COMPILE=1): the many tiny decoding steps run as
        captured graphs, about 2.4 times faster after a warm-up. Falls back to plain decoding if compiling fails."""
        from transformers.generation.configuration_utils import CompileConfig
        model = self.model
        saved = (model.generation_config.cache_implementation, model.depth_decoder.generation_config.cache_implementation)
        try:
            model.generation_config.cache_implementation = 'static'
            model.depth_decoder.generation_config.cache_implementation = 'static'
            model.generation_config.compile_config = CompileConfig(fullgraph=False, dynamic=False)
            model.depth_decoder.generation_config.compile_config = CompileConfig(fullgraph=False, dynamic=False)
            self.fast = True
            self.part(base.WARMUP_TEXT, cfg=base.DEFAULTS, warmup=True)
            return True
        except Exception:
            model.generation_config.cache_implementation = saved[0]
            model.depth_decoder.generation_config.cache_implementation = saved[1]
            self.fast = False
            return False

    def generate(self, text, previous=None, cfg=None, warmup=False):
        """The raw recording of one part. Every part starts from the same fixed seed and cooler sampling, and hears the
        reference voice plus the part before it, so the tone, pace and loudness stay the same across the whole line."""
        cfg = cfg or base.DEFAULTS
        import tempfile
        import soundfile as sf
        torch = self.torch
        conversation = [{'role': '0', 'content': [{'type': 'text', 'text': text_}, {'type': 'audio', 'path': path_}]} for path_, text_ in base.REFS]
        temp = None
        if previous is not None:
            handle, temp = tempfile.mkstemp(suffix='.wav')
            os.close(handle)
            sf.write(temp, previous[1], base.RATE)
            conversation.append({'role': '0', 'content': [{'type': 'text', 'text': previous[0]}, {'type': 'audio', 'path': temp}]})
        conversation.append({'role': '0', 'content': [{'type': 'text', 'text': text}]})
        try:
            inputs = self.proc.apply_chat_template(conversation, tokenize=True, return_dict=True).to('cuda', dtype=torch.bfloat16)
        finally:
            if temp:
                os.unlink(temp)
        torch.manual_seed(cfg['seed'])
        audio = self.model.generate(**inputs, output_audio=True,
                                    max_new_tokens=frame_budget(text, cfg, inputs['input_ids'].shape[1], warmup),
                                    do_sample=True,
                                    temperature=cfg['temperature'], depth_decoder_temperature=cfg['depth_temperature'],
                                    top_k=cfg['top_k'], depth_decoder_top_k=cfg['top_k'])
        return audio[0].to(torch.float32).cpu().numpy()


def main():
    return base.serve(Voice)


if __name__ == '__main__':
    sys.exit(main())
