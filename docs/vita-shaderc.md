# Shaders from vita-shaderc

vita-shaderc compiles all shaders of vitaGL2: on the PC, or on the console as a library. There is no other compiler.

| Shader | Compiled |
|---|---|
| `glShaderSource` | on the console in `glLinkProgram`, or on the PC with one of the ways below |
| Fixed function pipeline | on the console, at the first draw with a new state |
| Clearing, copying, splash screen | on the PC, `tools/builtin_shaders.py` writes them into `source/shaders` |

## GLSL on the console

`source/shader_compiler.cpp` is the only file that knows vita-shaderc. It compiles in a thread of its own with a stack of 1 MB,
one shader after the other. `glLinkProgram` waits for it.

- A source without `#version`, or with one below 300, is GLSL ES 1.00. `#version 400` and higher is GLSL 4.50 with locations.
- Both shaders are compiled together, so that the varyings get the same places. A shader that several programs use is only compiled
  again if the varyings of its partner are different.
- `highp sampler2D` reads the texture with 32 bits, everything else with 16 bits.
- `gl_FragCoord` counts from the bottom.
- Errors are in the info log of the shader and of the program, with the line of the source.
- `HAVE_SHADER_CACHE=1` keeps the finished shaders in files. `glGetProgramBinary` and `vglGetShaderBinary` give them to the application.
- A shader for which the compiler warns that it may hang the GPU is refused.

`glClipPlane` needs vita-shaderc `a25ccd1` or newer: earlier versions wrote `gl_ClipDistance` in a way the hardware ignores.

Costs on the console: linking a small program takes 0.24 to 0.38 seconds, and a new state of the fixed function pipeline 0.1
to 0.4 seconds (with lighting 0.8 to 2.1). The very first shader takes about 2 seconds more. The compiler takes up to 31 MB of the heap of the application while it works and keeps about
14 MB, and the application grows by about 3 MB. An application that has all shaders ready can do without it: `NO_RUNTIME_COMPILER=1`.

Not possible, and refused with a message:

- Cg; GLSL ES 3.00; desktop GLSL from 1.10 to 3.30 where it differs from GLSL ES 1.00 (`gl_Color`, `1` instead of `1.0`)
- more than one color output, arrays of samplers, reading the color of the picture
- uniform blocks in GLSL ES 1.00 (they work in GLSL 4.50)

`vglSetupRuntimeShaderCompiler`, `vglUseLowPrecision`, `vglSetSemanticBindingMode`, `vglAddSemanticBinding` and
`vglSetShaderAssociationPath` still exist, but have no effect. Shaders stored by the original vitaGL are read as long as they
contain no list of matrices.

## Compiled on the PC

For new programs, use a package: one file with both shaders, types and names, see [shader-package.md](shader-package.md).

## Plain GXP files

```
vita-shaderc --relaxed ... shader.vert -> shader.gxp   (on the PC)
vglShaderGxpBinary(1, &shader, data, size)     (on the Vita)
glAttachShader, glLinkProgram, glUseProgram    (as always)
```

`glShaderBinary` takes the same file, and also what `vglGetShaderBinary` writes.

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
