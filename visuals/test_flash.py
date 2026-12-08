"""No preset may flash: python test_flash.py   (a preset that strobes the whole screen goes through the built DLL)"""
import ctypes
import os
import tempfile
import time

here = os.path.dirname(os.path.abspath(__file__))
dll = ctypes.CDLL(os.path.join(here, 'build', 'midnight_visuals.dll'))
dll.mv_create.restype = ctypes.c_void_p
dll.mv_create.argtypes = [ctypes.c_wchar_p]
dll.mv_frame.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_void_p]
dll.mv_destroy.argtypes = [ctypes.c_void_p]

# Both borders cover the screen and swap between red-white and black about 4 times a second
STROBE = '[preset00]\nfDecay=0\nob_size=0.5\nib_size=0.5\nob_a=1\nib_a=1\n' + ''.join(
    f'per_frame_{n}={name}=above(sin(time*25),0);\n'
    for n, name in enumerate(('ob_r', 'ob_g', 'ob_b', 'ib_r', 'ib_g', 'ib_b'), 1))

width, height = 320, 180
with tempfile.TemporaryDirectory() as folder:
    with open(os.path.join(folder, 'strobe.milk'), 'w') as f:
        f.write(STROBE)
    visuals = dll.mv_create(folder)
    assert visuals, 'no OpenGL 3.3 here'
    pixels = (ctypes.c_ubyte * (width * height * 4))()
    shown = []   # (time, mean of blue, green, red)
    for _ in range(90):
        assert dll.mv_frame(visuals, None, 0, width, height, pixels)
        raw = bytes(pixels)
        shown.append((time.perf_counter(), [sum(raw[c::4 * 7]) / len(raw[c::4 * 7]) for c in range(3)]))
        time.sleep(0.033)
    dll.mv_destroy(visuals)

step = max(abs(a - b) for (_, x), (_, y) in zip(shown, shown[1:]) for a, b in zip(x, y))
swing = 0   # the most any colour moved within any fifth of a second, which is as fast as a flash
for i, (at, x) in enumerate(shown):
    for later, y in shown[i + 1:]:
        if later - at > 0.2:
            break
        swing = max(swing, *(abs(a - b) for a, b in zip(x, y)))
print(f'largest step {step:.0f}, largest swing in 0.2 s {swing:.0f} (of 255)')
assert max(max(x) for _, x in shown) > 5, 'nothing was drawn, so nothing was tested'
assert swing <= 30, 'it flashes'
print('flash_ok')
