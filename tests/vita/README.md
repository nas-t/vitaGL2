# Tests on a real Vita

The same program is built with the original vitaGL (`0346b5f`) and with vitaGL2. It draws 16 scenes and checks 117
results against what OpenGL ES 2.0 defines, runs four stress tests and measures the speed. `run.py` then compares the
pictures of both versions, and those of vitaGL2 with the ones in `expected`. All shaders are compiled on the PC.

    python tests/vita/build.py
    python tests/vita/run.py original vitagl2
    python tests/vita/run.py --bench original vitagl2 vitagl2 original original vitagl2

`run.py` says at its top what it needs. The app has the title id VGL2TESTS and runs under VitaDbg, which restarts the GPU
if a test hangs it. After an intended change of a picture, look at `build/vita/vitagl2/*.png`, then use `--accept`.

`expected` shows what vitaGL2 draws, including the three known errors below. It is there to notice changes.

## Results of 2026-12-28 (firmware 3.60, default configuration)

| | original vitaGL | vitaGL2 |
|---|---|---|
| Wrong results of 117 | 8 | 3 |
| Pictures | | 14 of 16 equal to the original; `half_float` and `uniforms` are right only in vitaGL2 |
| Stress: wrong pictures, errors, lost memory | none | none |

Wrong in both: alpha textures, own mipmap levels, unpack alignment, see [gles2-gaps.md](../../docs/gles2-gaps.md).

Speed in microseconds per frame at 480 x 272, CPU 444 MHz, GPU 222 MHz, median of 60 frames, middle one of three starts.
"CPU" is the time until all calls have returned, "all" until the GPU has finished.

| Test | original CPU | vitaGL2 CPU | original all | vitaGL2 all |
|---|---|---|---|---|
| 1000 small draws | 3147 | 2876 | 4708 | 4439 |
| 1000 draws with a new matrix | 3348 | 3355 | 5333 | 5322 |
| 1000 texture, blend and viewport changes | 5127 | 5102 | 7833 | 7812 |
| One draw with 40000 triangles | 51 | 65 | 3038 | 3054 |
| 30 blended layers | 157 | 149 | 5974 | 5965 |
| Long pixel shader, 4 layers | 75 | 75 | 2267 | 2269 |
| 20 framebuffer changes | 7753 | 7802 | 10974 | 10966 |
| 200 buffer updates | 18039 | 18003 | 19057 | 19021 |
| 8 texture uploads of 256 KB | 7294 | 7317 | 8121 | 8144 |

Texture uploads are nearly only copying. Their time differed between starts by up to 70 percent (4.3 to 7.3 ms CPU) with the
same library, so compare them only over several starts. Next candidates for faster code: buffer updates (90 microseconds for
each `glBufferSubData` with draw) and framebuffer changes.

Not covered: fixed function drawing (needs `libshacccg.suprx`), multisampling, large scenes, long running times.
