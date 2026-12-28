# Tests on a real Vita

The same program is built with the original vitaGL (`0346b5f`) and with vitaGL2. It draws 17 scenes and checks 127
results against what OpenGL ES 2.0 defines, runs four stress tests and measures the speed. `run.py` then compares the
pictures of both versions, and those of vitaGL2 with the ones in `expected`. All shaders are compiled on the PC.

43 more checks exist only in vitaGL2: the scenes `package` (6, [shader packages](../../docs/shader-package.md)) and `lifetime` (10,
nothing is freed or read too early, see [architecture.md](../../docs/architecture.md)) and `direct` (8, `vglDrawProgramDirect`
between ordinary draws), a framebuffer in the display buffer after a change of the resolution (1), and in `compressed` 18 for
`glCompressedTexSubImage2D`. All are right.

    python tests/vita/build.py
    python tests/vita/run.py original vitagl2
    python tests/vita/run.py --bench original vitagl2 vitagl2 original original vitagl2

`run.py` says at its top what it needs. The app has the title id VGL2TESTS and runs under VitaDbg, which restarts the GPU
if a test hangs it. After an intended change of a picture, look at `build/vita/vitagl2/*.png`, then use `--accept`.

`expected` shows what vitaGL2 draws, to notice changes.

## Results of 2026-12-28 (firmware 3.60, default configuration)

| | original vitaGL | vitaGL2 |
|---|---|---|
| Wrong results of 127 | 14 | 0 |
| Pictures | | 12 of 17 equal to the original; `compressed`, `formats`, `half_float`, `sampling` and `uniforms` are right only in vitaGL2 |
| Stress: wrong pictures, errors, lost memory | none | none |

What vitaGL2 does differently, and which of it can change the picture of existing ports: [gles2-gaps.md](../../docs/gles2-gaps.md).

Speed in microseconds per frame at 480 x 272, CPU 444 MHz, GPU 222 MHz, median of 60 frames, middle one of
three starts of vitaGL2, mean of two starts of the original.
"CPU" is the time until all calls have returned, "all" until the GPU has finished.

| Test | original CPU | vitaGL2 CPU | original all | vitaGL2 all |
|---|---|---|---|---|
| 1000 small draws | 2991 | 2953 | 4549 | 4515 |
| 1000 draws with a new matrix | 3277 | 3259 | 5276 | 5232 |
| 1000 texture, blend and viewport changes | 5220 | 5083 | 7918 | 7793 |
| One draw with 40000 triangles | 66 | 49 | 3044 | 3042 |
| 30 blended layers | 145 | 134 | 5968 | 5966 |
| Long pixel shader, 4 layers | 66 | 57 | 2262 | 2258 |
| 20 framebuffer changes | 7811 | 7787 | 10974 | 10962 |
| 200 buffer updates | 18021 | 17973 | 19045 | 18998 |
| 8 texture uploads of 256 KB | 7356 | 7381 | 8191 | 8216 |

Differences below about 10 percent of CPU time say nothing: where the linker puts the code changes the result that much. 2200
or 4400 bytes that never run, added to the same library, moved "small draws" from 2955 to 2750 or 2940 and "a new matrix" from
3280 to 3070 or 3390. Even eight calls of `sceClibMemcpy` (`copy`), which use no code of the library, took 6.7 to 8.5 ms.

Texture uploads are nearly only copying. Their time differed between starts by up to 70 percent (4.3 to 7.3 ms CPU) with the
same library, so compare them only over several starts. Next candidates for faster code: buffer updates (90 microseconds for
each `glBufferSubData` with draw) and framebuffer changes.

Not covered: fixed function drawing (needs `libshacccg.suprx`), multisampling, large scenes, long running times.
