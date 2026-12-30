# Rules for changes to vitaGL2

For people and coding agents. How the source is divided is in [docs/architecture.md](docs/architecture.md), how to build and test in
[README.md](README.md).

## What belongs here

vitaGL2 is an OpenGL driver for every application. A change belongs here only if an application nobody has thought of yet could use it.

| Change | Place |
|---|---|
| OpenGL functions, speed or memory for all applications, ways to measure and debug | here |
| Wrong or slow machine code, a shader that is refused | [vita-shaderc](https://github.com/nas-t/vita-shaderc). Fix it there, do not work around it here |
| Rules, numbers, names, file paths or log formats of one application | in that application |

- No names of applications in the source, and no numbers that were tuned for one. If an application needs another value, give it
  a function or a parameter and keep the default.
- An application must never need a patch for vitaGL2. If it does, something general is missing here: find out what.

## OpenGL first

1. If OpenGL (ES 2.0, then ES 3.0, then an extension) has a function for it, implement that one, with the meaning the
   specification gives it, including its errors.
2. If the Vita cannot do that, say so in `docs/gles2-gaps.md` and in the table of `source/diagnostics.c`. Do not add a
   function that has the right name and does something else.
3. Only what OpenGL cannot express becomes a `vgl` function. It is an addition: an application that does not call it notices
   nothing.
4. vitaGL2 stays compatible with vitaGL: existing functions, flags and defaults keep their names and meaning.

## Code

- Only the backend calls sceGxm. `python tests/layers.py` checks this and the other layers.
- Memory the GPU may still read is never changed or freed at once. The rules are in `docs/architecture.md`.
- Public `void` functions that use the state of the library begin with `THREAD_SAFE()`. Wrong parameters set an OpenGL error, inside
  `#ifndef SKIP_ERROR_HANDLING`.
- What costs time or memory and is not needed by everyone gets a flag in the `Makefile`, off by default. Without the flag its
  functions still exist and do nothing, so that applications link either way. Describe the flag in `README.md`.
- No global variable of the library is an interface. Applications get functions, declared and explained in `source/vitaGL.h`.
- One way to do a thing. Before adding a function, look whether an existing one, for example `glFlush`, already does it.
- Shaders of the library are GLSL for vita-shaderc. Nothing of Sony's compiler or SDK comes into the repository.
- Tabs, and the style of the code around it (`.clang-format`). Do not reformat lines you do not change. A comment says why, in simple English.
- Remove what is no longer used, also debugging code. No commented-out code.

## Before a commit

1. `python tests/run.py`: all right. A new function or a fixed bug brings a test that fails without the change. If a flag
   matters, run them with it too, for example `python tests/run.py STORE_DEPTH_STENCIL=1`.
2. `python tests/layers.py` and `python tools/build.py --matrix`: no problems, no failing configuration.
3. `python tools/inventory.py > docs/api-inventory.md` after new functions.
4. If drawing changes: `tests/vita` on a console, all checks right. Look at every picture that differs before `--accept`.
5. If speed is the reason: measure before and after, with the same scene, and write down the numbers. Differences of the CPU time
   below 10 percent can come from the placement of the code alone.
6. State in the commit message or the answer what was not tested.

On a console: only with the consent of its owner, and new drawing code only under VitaDbg, which survives a hanging GPU. After a crash
stop and tell the owner; never repeat it to see it again. Its address and pairing code stay out of the repository.

## Commits

- One subject for each commit. A bug fix is separate from a new function, and moving code is separate from changing it.
- The first line says what the library does now, for example "Add glBlendColor and the blend factors with a constant".
- Commit, push and tag only when the owner asks for it. Never rewrite what has been pushed.
