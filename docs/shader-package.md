# Shader packages

A package holds the vertex and the fragment shader of one program, both compiled by vita-shaderc on the PC, together with
what a GXP file does not say: the types of OpenGL, the names of the source and what the package was made from.

    python tools/vglpack.py water.vert water.frag -o water.vglp      (VITA_SHADERC names the compiler)
    python tools/vglpack.py --show water.vglp

```c
GLuint p = glCreateProgram();
glBindAttribLocation(p, 0, "position");                 // optional, as before glLinkProgram
glProgramBinary(p, GL_PROGRAM_PACKAGE_VGL, data, size); // nothing is compiled on the console
glGetProgramiv(p, GL_LINK_STATUS, &ok);
if (!ok) glGetProgramInfoLog(p, sizeof(text), NULL, text);
```

`vglShaderGxpBinary` and the data of `glGetProgramBinary` work as before.

## Who does what

| vita-shaderc | `tools/vglpack.py` | vitaGL2 |
|---|---|---|
| Reads GLSL, reports errors, writes GXP and SPIR-V, compares the interfaces of both stages (`--check`) | Calls vita-shaderc for both stages, reads the types from the SPIR-V, writes the package | Checks the package, gives the GXPs to sceGxm, answers questions about names and types |

vita-shaderc has no such format itself. If it gets one, the tool can become a thin layer or go away. vitaGL2 contains no
GLSL compiler for packages. Errors in the GLSL appear on the PC when the package is made, with file and line. Errors when
loading appear in the info log of the program. `NO_RUNTIME_COMPILER=1` leaves the compiler out of the library.

## What packages add to plain GXP files

- `glGetActiveUniform` and `glGetActiveAttrib` give the types and sizes of the source: `mat2`, `mat3`, `mat4`, `bool`,
  `float[3]`. A GXP only knows vectors, and `float[3]` looks like `vec4[3]` there.
- `glGetUniform*` gives as many values as the type has.
- Names that are keywords of GLSL 4.50, such as `sample`, are found under their own name.
- `gl_FragCoord` counts from the bottom, in the window and in framebuffers. The tool adds the uniform `vgl_FragCoordFlip`,
  which vitaGL2 sets. It is visible as an active uniform.
- Both stages are always compiled together and checked against each other.

## Format 1.0

Little endian, positions count from the start of the file. `source/shader_package.h` has the same as C.

| Position | Content |
|---|---|
| 0 | `VGLP` |
| 4 | version: 16 bits main number, 16 bits minor number |
| 8 | size of the package |
| 12 | CRC-32 of everything from position 16 on |
| 16 | version of the GXP format, as in the GXP files |
| 20, 24, 28 | positions of texts: compiler, options, names of the sources |
| 32 | 32 bytes: SHA-256 of everything the package was made from |
| 64 | vertex stage, then fragment stage, 20 bytes each: GL type, position and size of the GXP, position and number of symbols |

A symbol has 20 bytes: position of the name, kind (16 bits: 1 attribute, 2 uniform, 3 varying, 4 block), number of the
parameter in the GXP (16 bits, 0xFFFF for varyings), GL type, number of elements, place (location of attributes and
varyings, binding of samplers and blocks). GXPs start at multiples of 16.

- **Versions:** vitaGL2 refuses another main number and says so. The minor number grows when something is added that old
  programs can ignore.
- **Compiler:** vita-shaderc cannot tell its version, so the package names the SHA-256 of the program.
- **Same input, same bytes:** no times or paths are stored. The key covers sources, options, compiler and the tool. If
  it is unchanged, the tool leaves the file alone; `--force` makes it again.
- **The checksum** finds damaged files. It does not protect against files made to do harm.

## What loading reports

"This is no shader package", "is cut off", "has format 2.0, this vitaGL2 reads format 1", "should have N bytes", "is
damaged", "has no valid vertex shader", "sceGxm refuses the vertex shader" with the error number, "no free shader object
left". After such an error the link status is false, and the program keeps the shaders it had, as after a failed
`glLinkProgram`.

## Limits

- No `#include` and no array of samplers (vita-shaderc refuses the latter).
- `glGetProgramBinary` of a program from a package gives the old format, without the types.
- The names of block members and varyings are in the package, but vitaGL2 does not use them yet.
- There is no debug information in the package.
