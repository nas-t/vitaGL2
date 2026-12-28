# Shaders from vita-shaderc

vita-shaderc is the only place where GLSL is meant to be compiled (see the plan). vitaGL2 gets finished GXP files.

For new programs, use a package: one file with both shaders, types and names, see [shader-package.md](shader-package.md).

## Plain GXP files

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
| GLSL ES 1.00 names that are keywords of GLSL 4.50, for example `sample` | found in packages; a plain GXP says `vsc_es_sample` |
| `gl_FragCoord` in GLSL ES 1.00 | right in packages, tested on the Vita; in a plain GXP it counts from the top (warning of the compiler) |
| Drawing | works on the Vita in `samples/webgl_water`: 9 programs in GLSL ES 1.00, also textures in the vertex shader, cube maps, derivatives and half float targets. Shaders with jumps that differ between pixels hung the GPU there, see its README |

## What vita-shaderc needs next

1. A way to ask for its version, so that packages can name it. Today they name the SHA-256 of the program.
2. Reflection next to the GXP. `tools/vglpack.py` reads it from the SPIR-V until then.

vitaGL2 gets no second GLSL compiler. The GLSL to Cg translator of vitaGL stays as it is for existing applications.
