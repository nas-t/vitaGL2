# Shaders from vita-shaderc

vita-shaderc is the only place where GLSL is meant to be compiled (see the plan). vitaGL2 gets finished GXP files.

## How it works today

```
vita-shaderc --relaxed ... shader.vert -> shader.gxp   (on the PC)
vglShaderGxpBinary(1, &shader, data, size)     (on the Vita, no libshacccg.suprx needed)
glAttachShader, glLinkProgram, glUseProgram    (as always)
```

`glShaderBinary` is something else: it reads the format that `vglGetShaderBinary` writes.

Shaders of OpenGL ES 2.0 applications (GLSL ES 1.00) need vita-shaderc from commit `05d1e7f` on:

```
vita-shaderc --es100 --pair shader.frag shader.vert -o shader_v.gxp
vita-shaderc --es100 --pair shader.vert shader.frag -o shader_f.gxp
```

`--pair` names the other stage, so that the varyings get the same places.

`tests/shaders` has examples; `python tests/run.py --shaders` compiles them again (`VITA_SHADERC` names the program).

| Feature | State in the tests on the PC |
|---|---|
| Attributes, `glBindAttribLocation`, `glGetAttribLocation` | works |
| Plain uniforms (`--relaxed`): float, vec, mat4, sampler | works |
| Arrays of `float` and `vec2`, `mat2` | works; vita-shaderc places them 16 bytes apart, vitaGL wrote them to the wrong places |
| Uniform blocks, `glGetUniformBlockIndex` | works; vitaGL crashed. The name of the GXP parameter is used for block and instance |
| `glGetUniform*` | works, matrices count as arrays of vectors |
| Program binaries | works |
| GLSL ES 1.00 (`attribute`, `varying`, `gl_FragColor`, `texture2D`) | works with `--es100`: attributes, uniforms, arrays, two samplers |
| GLSL ES 1.00 names that are keywords of GLSL 4.50, for example `sample` | the GXP says `vsc_es_sample`; vitaGL2 does not find it under the old name yet |
| `gl_FragCoord` in GLSL ES 1.00 | counts from the top (warning of the compiler); vitaGL2 does not correct that for GXPs, not tested |
| Drawing | works on the Vita in `samples/webgl_water`: 9 programs in GLSL ES 1.00, also textures in the vertex shader, cube maps, derivatives and half float targets. Shaders with jumps that differ between pixels hung the GPU there, see its README |

## What vita-shaderc needs next

1. Reflection next to the GXP: which parameters are matrices, names of blocks and their members.
2. A package with a version that holds both stages, the reflection and the version of the compiler, so that vitaGL2
   can refuse files it does not understand.

These belong in vita-shaderc, not here: vitaGL2 gets no second GLSL compiler. The GLSL to Cg translator of vitaGL
stays as it is for existing applications.
