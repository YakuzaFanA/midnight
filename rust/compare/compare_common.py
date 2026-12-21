"""The DLL and Midnight's Python engine, for the comparisons."""
import ctypes
import json
import pathlib
import sys

here = pathlib.Path(__file__).resolve().parent
engine = here.parent.parent / 'Midnight-preAlpha' / 'aimp-spotify-wt-audio' / 'engine'
sys.path.insert(0, str(engine))
dll = ctypes.CDLL(str(here.parent / 'target' / 'release' / 'midnight_taste.dll'))
dll.mt_call.argtypes, dll.mt_call.restype = [ctypes.c_char_p], ctypes.c_void_p
dll.mt_free.argtypes = [ctypes.c_void_p]


def call(request):
    pointer = dll.mt_call(json.dumps(request).encode())
    answer = json.loads(ctypes.string_at(pointer))
    dll.mt_free(pointer)
    return answer
