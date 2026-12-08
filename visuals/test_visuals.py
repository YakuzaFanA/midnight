"""Draws with the built midnight_visuals.dll and real presets: python test_visuals.py <preset folder>"""
import ctypes
import math
import os
import sys
import time

here = os.path.dirname(os.path.abspath(__file__))
dll = ctypes.CDLL(os.path.join(here, 'build', 'midnight_visuals.dll'))
dll.mv_create.restype = ctypes.c_void_p
dll.mv_create.argtypes = [ctypes.c_wchar_p]
dll.mv_frame.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_void_p]
dll.mv_destroy.argtypes = [ctypes.c_void_p]

dll.mv_destroy(None)
assert not dll.mv_frame(None, None, 0, 64, 64, None), 'no handle draws nothing'
folder = sys.argv[1] if len(sys.argv) > 1 else None
for attempt in range(2):   # made, thrown away and made again
    visuals = dll.mv_create(folder)
    assert visuals, 'no OpenGL 3.3 here'
    width, height = 960, 540
    pixels = (ctypes.c_uint32 * (width * height))()
    sound = (ctypes.c_float * 2048)(*[0.8 * math.sin(i // 2 * 0.07) for i in range(2048)])
    assert not dll.mv_frame(visuals, sound, 1024, 0, 0, pixels)
    times, seen = [], set()
    for frame in range(90):
        start = time.perf_counter()
        assert dll.mv_frame(visuals, sound, 1024, width, height, pixels)
        times.append((time.perf_counter() - start) * 1000)
        time.sleep(0.033)
        if frame % 15 == 14:
            seen.add(hash(bytes(pixels)))
    lit = sum(1 for p in pixels[::97] if p & 0xFFFFFF)
    assert lit > 50, f'the picture is black ({lit} lit)'
    assert len(seen) > 2, 'the picture does not move'
    assert dll.mv_frame(visuals, sound, 1024, 640, 360, pixels), 'another size'
    times.sort()
    print(f'run {attempt + 1}: lit {lit}, frame median {times[45]:.1f} ms, worst {times[-1]:.0f} ms')
    dll.mv_destroy(visuals)
print('visuals_ok')
