# OpenGL ES 2.0: what is missing or different

State after the first step of vitaGL2. Everything here was found by reading the code or with the tests on the PC
(`tests/run.py`). On a real Vita (firmware 3.60) `tests/vita` and `samples/webgl_water` have run.

## Missing functions

| Function | Why |
|---|---|
| `glBlendColor` | sceGxm has no constant blend factor. It would have to become part of the fragment shader. |
| `glCompressedTexSubImage2D` | Not written yet. |
| `glSampleCoverage` | Not written yet, no known counterpart in sceGxm. |

## Added compared with vitaGL `0346b5f`

`glDetachShader`, `glGetRenderbufferParameteriv`, `glGetShaderPrecisionFormat`, `glGetTexParameterfv`,
`glGetTexParameteriv`, `glGetUniformfv`, `glGetUniformiv`, `glIsBuffer`, `glTexParameterfv`, `glValidateProgram`

## Changed behaviour

* `glGetError` returns the first error since the last call, not the latest.
* `glLinkProgram` can be called again. With the same shaders all locations stay valid and the uniforms become 0; with
  other shaders everything is built anew. If a link fails because a shader is missing or not compiled, the program
  keeps its old state. The reason is in the info log.
* Requests of `glBindAttribLocation` also count for shaders attached later (up to 32 names per program).
* `glAttachShader` on a linked program is allowed and takes effect with the next `glLinkProgram`.
* `glUseProgram` refuses programs that are not linked with `GL_INVALID_OPERATION`.
* Unknown shader and program names give `GL_INVALID_VALUE` instead of a crash (not with `SKIP_ERROR_HANDLING`).
* Deleting a buffer without storage also unbinds it.
* Memory of replaced shader sources and of shader logs is freed.
* `glTexImage2D` with `GL_RGBA` as internal format and `GL_HALF_FLOAT_OES` makes a half float texture, as
  OES_texture_half_float says. vitaGL made one with 8 bits per channel and copied the wrong data into it.
* `vglMemFree` and `vglMemTotal` accept `VGL_MEM_ALL`. vitaGL always answered 0.
* Matrices and arrays with several elements arrive in the shader correctly if the program came from vita-shaderc, seen
  in the scene `uniforms` of `tests/vita`.
* `glTexImage2D` with a level above 0 uses the data for uncompressed formats. vitaGL ignored it and made the smaller levels
  itself from level 0. **Applications whose own levels differ from that look different now.**
* `GL_UNPACK_ALIGNMENT` works and starts with 4, as the specification says. vitaGL always read rows without padding.
  **This can change the picture of ports that rely on the old behaviour:** if they pass rows without padding whose length
  is no multiple of 4 bytes (for example fonts with one byte per texel and an odd width), the texture is slanted and
  vitaGL2 reads behind the end of the data. They need `glPixelStorei(GL_UNPACK_ALIGNMENT, 1)`.
* `GL_UNPACK_ROW_LENGTH` also counts for `glTexImage2D`, not only for `glTexSubImage2D`.
* `GL_ALPHA` textures give (0, 0, 0, a) in shaders. vitaGL gave (1, 1, 1, a), which only fixed function drawing still does.
  **This can change the picture of ports that rely on the old behaviour:** a shader that multiplies a color with the whole
  texel instead of with its alpha draws black instead of colored text.
* The library compiles with `HAVE_PTHREAD=1` again.

## Known differences from the specification

* Renderbuffers can only be depth and stencil buffers. `GL_RGBA4`, `GL_RGB565` and `GL_RGB5_A1` are rejected.
* Vertex attributes keep pointing to a buffer after it has been deleted.
* Only one shader per type can be attached; a second one replaces the first.
* `glCompileShader` and `vglShaderGxpBinary` on a shader that a linked program uses change that program.
* `glGetActiveUniform` and `glGetUniformfv` describe matrices as arrays of vectors if the program came from
  `vglShaderGxpBinary`: a GXP does not say what was a matrix.
* If a vertex shader reads a texture that was just rendered, vitaGL2 does not wait for the rendering. Call `glFinish`
  in between.
* `glTexImage2D` with level 0 discards the other levels, so level 0 must come first. Cube maps have no mipmaps.
* `GL_PACK_ALIGNMENT` does not exist: `glReadPixels` always writes rows without padding.
* `glValidateProgram` only repeats the result of the link.
* Fixed function drawing makes its Cg shaders at run time and therefore needs `libshacccg.suprx`.
* `glGetString(GL_VERSION)` says OpenGL ES 2.0 although the points above are open.

## To be measured on the Vita

* The distance between the elements of scalar uniform arrays in GXPs of Sony's compiler. vitaGL assumes 8 bytes for
  `float`; that is kept for parameters with fewer than four components.
