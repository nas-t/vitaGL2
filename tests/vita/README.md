# Tests on a real Vita

The same program is built with the original vitaGL (`0346b5f`) and with vitaGL2. It draws 20 scenes and checks 169
results against what OpenGL ES 2.0 defines, runs its stress tests and measures the speed. `run.py` then compares the
pictures of both versions, and those of vitaGL2 with the ones in `expected`. The shaders of most scenes are
compiled on the PC. `fixed` and `lights` (fixed function drawing) and `sources` (GLSL) use the compiler on the console: vita-shaderc
in vitaGL2, `libshacccg.suprx` in the original.

The other checks exist only in vitaGL2, 546 are right in all: `sources2` (errors, refused languages, program binaries), the scenes `package` (6, [shader packages](../../docs/shader-package.md)) and `lifetime` (10,
nothing is freed or read too early, see [architecture.md](../../docs/architecture.md)) and `direct` (9, `vglDrawProgramDirect`
between ordinary draws, and copies), `depths` (2, which scenes of a framebuffer keep the depths), a framebuffer in the display buffer after a change of the resolution (1), in `compressed` 18 for
`glCompressedTexSubImage2D`, `multisample` (30, edges, depth and stencil of each sample, depths as a texture, `glSampleCoverage`) and `constant` (287,
`glBlendColor` with random factors, equations and masks against the formulas of OpenGL, and a stress test with 4000 colors).

    python tests/vita/build.py
    python tests/vita/run.py original vitagl2
    python tests/vita/run.py vitagl2-2x vitagl2-4x
    python tests/vita/run.py --bench original vitagl2 vitagl2 original original vitagl2

`vitagl2-2x` and `vitagl2-4x` are vitaGL2 with multisampling of the display; all checks are right there too. After
`build.py vitagl2 HAVE_ACCURATE_MSAA=1` framebuffers have their own number of samples as well (18 more checks).

`run.py` says at its top what it needs. The app has the title id VGL2TESTS and runs under VitaDbg, which restarts the GPU
if a test hangs it. After an intended change of a picture, look at `build/vita/vitagl2/*.png`, then use `--accept`.

`expected` shows what vitaGL2 draws, to notice changes.

## Results of 2026-12-28 (firmware 3.60, default configuration)

| | original vitaGL | vitaGL2 |
|---|---|---|
| Wrong results of 127 | 14 | 0 |
| Pictures | | 12 of 17 equal to the original; `compressed`, `formats`, `half_float`, `sampling` and `uniforms` are right only in vitaGL2 |
| Stress: wrong pictures, errors, lost memory | none | none |

On 2026-12-30, with vita-shaderc as the only compiler: 15 of 169 are wrong in the original (the new one is `glClipPlane`), none in
vitaGL2. `lights` and `sources` are equal to the original, `fixed` is except for the clip planes. A program with structures, arrays and loops
hangs the GPU with the original, so it is only in `sources2`.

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

Measured again on 2026-12-29, CPU time, four different places of the code with two or four starts each:

| Test | original | mean | vitaGL2 | mean |
|---|---|---|---|---|
| 1000 small draws | 2725 to 2961 | 2870 | 2714 to 2977 | 2824 |
| 1000 draws with a new matrix | 3306 to 3383 | 3335 | 3044 to 3396 | 3212 |
| 1000 texture, blend and viewport changes | 5044 to 5504 | 5219 | 5067 to 5615 | 5237 |

So there is no difference that could be measured. 100 draws that each have a new `glBlendColor` take 13.7 ms, 30 layers with the
same one 0.13 ms CPU and 14.4 ms in all (ordinary blending: 6.0 ms).

Texture uploads are nearly only copying. Their time differed between starts by up to 70 percent (4.3 to 7.3 ms CPU) with the
same library, so compare them only over several starts. Next candidates for faster code: buffer updates (90 microseconds for
each `glBufferSubData` with draw) and framebuffer changes.

Not covered: large scenes, long running times.
