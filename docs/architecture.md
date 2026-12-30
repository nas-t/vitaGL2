# Layers of the library, and when memory may be freed

vitaGL called sceGxm from nearly every file. In vitaGL2 only the backend does. `python tests/layers.py` fails if a file does something
that belongs to another one.

| Layer | Files |
|---|---|
| OpenGL functions, checks and state | `buffers.c`, `textures.c`, `framebuffers.c`, `misc.c`, `draw.c`, `get_info.c`, `ffp.c` |
| Shader programs: compile, load, link, uniforms, attributes | `custom_shaders.c`, `shader_package.c`, the compiler: `shader_compiler.cpp`, what drawing knows of a program: `programs.h` |
| Draws with shader programs | `shader_draw.c` |
| Life cycle of GPU memory, render targets and shaders | `lifetime.c`, `lifetime.h` |
| Memory pools | `utils/mem_utils.c`, `utils/gpu_utils.c` |
| Capabilities, state and call log | `diagnostics.c`, see [diagnostics.md](diagnostics.md) |
| Backend: every request to the GPU | `backend.h`; what needs several calls: `gxm.c` (context, scenes, waiting, display), `utils/gxm_utils.*`; `splashscreen.c` has a context of its own; `constant_blend.c` has a shader patcher of its own, whose programs it changes |

## The backend interface

`backend.h` has one function for each request, sorted by topic: pipeline state, resources for the next draw, draws, creating and
reading programs, textures and surfaces, transfers, memory, synchronisation, diagnostics. sceGxm is the only backend and is chosen
when the library is compiled. The functions are inlined, there are no function pointers.

What it does not do yet: types and constants are still those of sceGxm, also in the state of the OpenGL functions, and the functions
follow sceGxm closely. A second backend would have to translate them, or the state would have to be changed to types of its own first.

Not separated yet: `ffp.c` contains state, shader generation and drawing, `utils/gpu_utils.c` memory and texture uploads.

## Rules for memory

The GPU works on a frame after the CPU has moved on. What the CPU may do with something therefore depends on the last
frame it was used in (`last_frame`).

1. Whoever gives memory to the GPU sets `last_frame = vgl_framecount`.
2. Before overwriting or freeing it, ask `gpu_may_use(last_frame)`. If the answer is yes, write into new memory and give the
   old one to `mark_as_dirty`. It is freed after `FRAME_PURGE_FREQ` frames, or later with many display buffers.
3. Render targets go to `mark_rt_as_dirty`, shaders to `retire_program`.
4. `wait_for_gpu` waits only for scenes that have **ended**. The open scene has not reached the GPU.
5. Before the CPU reads or changes what was rendered into a texture, call `finish_rendering_to`. It ends the scene if it is
   still open.
6. Transfers (`backend_transfer_copy`, `backend_transfer_downscale`) are not part of a scene: `wait_for_transfers`.
7. An object that others point to (a buffer in a vertex array) counts these references. Deleting it takes the name away from
   the application, the memory goes with the last reference.

`tests/test_memory.c` checks these rules on the PC, the scene `lifetime` in `tests/vita` on the console.

## Known gaps

* If memory runs out in the middle of a draw, the garbage collector is emptied and the scene ends. State that was already set for
  that draw may be lost.
* The circular pool for uniforms wraps around without waiting. More uniform data than `UNIFORM_CIRCULAR_POOL_SIZE` in the
  frames the GPU is still working on overwrites itself.
* `glBeginQuery` on a query whose result has not been read yet overwrites a result the GPU may still write.
* Transfers are not ordered against scenes: an upload into a texture that was never drawn is waited for only when it is freed.
* Frames that never draw to the display are not counted by the display queue, so rule 2 rests on the number of frames alone.
* Deleting the program in use takes effect at once instead of when another program is used.
* `vglReadPixels` does not wait for the GPU.
