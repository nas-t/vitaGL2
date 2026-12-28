# Tests on a real Vita

The same program is built with the original vitaGL (`0346b5f`) and with vitaGL2. It draws 16 scenes and checks 122
results against what OpenGL ES 2.0 defines, runs four stress tests and measures the speed. `run.py` then compares the
pictures of both versions, and those of vitaGL2 with the ones in `expected`. All shaders are compiled on the PC.

One more scene, `package`, exists only in vitaGL2: 6 checks of [shader packages](../../docs/shader-package.md). All 6 are right.

    python tests/vita/build.py
    python tests/vita/run.py original vitagl2
    python tests/vita/run.py --bench original vitagl2 vitagl2 original original vitagl2

`run.py` says at its top what it needs. The app has the title id VGL2TESTS and runs under VitaDbg, which restarts the GPU
if a test hangs it. After an intended change of a picture, look at `build/vita/vitagl2/*.png`, then use `--accept`.

`expected` shows what vitaGL2 draws, to notice changes.

## Results of 2026-12-28 (firmware 3.60, default configuration)

| | original vitaGL | vitaGL2 |
|---|---|---|
| Wrong results of 122 | 11 | 0 |
| Pictures | | 12 of 16 equal to the original; `formats`, `half_float`, `sampling` and `uniforms` are right only in vitaGL2 |
| Stress: wrong pictures, errors, lost memory | none | none |

What vitaGL2 does differently, and which of it can change the picture of existing ports: [gles2-gaps.md](../../docs/gles2-gaps.md).

Speed in microseconds per frame at 480 x 272, CPU 444 MHz, GPU 222 MHz, median of 60 frames, middle one of three starts.
"CPU" is the time until all calls have returned, "all" until the GPU has finished.

| Test | original CPU | vitaGL2 CPU | original all | vitaGL2 all |
|---|---|---|---|---|
| 1000 small draws | 2973 | 2819 | 4536 | 4389 |
| 1000 draws with a new matrix | 3277 | 3275 | 5263 | 5232 |
| 1000 texture, blend and viewport changes | 5269 | 5136 | 7977 | 7845 |
| One draw with 40000 triangles | 49 | 49 | 3036 | 3032 |
| 30 blended layers | 136 | 131 | 5963 | 5957 |
| Long pixel shader, 4 layers | 58 | 58 | 2255 | 2263 |
| 20 framebuffer changes | 7770 | 7770 | 10984 | 10948 |
| 200 buffer updates | 18057 | 17986 | 19078 | 19005 |
| 8 texture uploads of 256 KB | 7351 | 7326 | 8177 | 8147 |

Texture uploads are nearly only copying. Their time differed between starts by up to 70 percent (4.3 to 7.3 ms CPU) with the
same library, so compare them only over several starts. Next candidates for faster code: buffer updates (90 microseconds for
each `glBufferSubData` with draw) and framebuffer changes.

Not covered: fixed function drawing (needs `libshacccg.suprx`), multisampling, large scenes, long running times.
