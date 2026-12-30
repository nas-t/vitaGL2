# OpenGL ES 2.0: what is missing or different

State after the first step of vitaGL2. Everything here was found by reading the code or with the tests on the PC
(`tests/run.py`). On a real Vita (firmware 3.60) `tests/vita` and `samples/webgl_water` have run.

## Missing functions

None. What works differently from the specification is listed below.

## Added compared with vitaGL `0346b5f`

`glBlendColor` with `GL_CONSTANT_COLOR`, `GL_CONSTANT_ALPHA` and the "one minus" factors,
`glCompressedTexSubImage2D` (and `glCompressedTextureSubImage2D`), `glDetachShader`, `glSampleCoverage`, `glGetRenderbufferParameteriv`, `glGetShaderPrecisionFormat`, `glGetTexParameterfv`,
`glGetTexParameteriv`, `glGetUniformfv`, `glGetUniformiv`, `glIsBuffer`, `glTexParameterfv`, `glValidateProgram`

## Changed behaviour

* `glGetIntegerv` knows `GL_SAMPLES` and `GL_SAMPLE_BUFFERS`.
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
* `glMapBuffer` and `glMapBufferRange` keep the contents of the buffer. vitaGL gave new memory with undefined contents after a
  draw. With `GL_READ_ONLY` nothing is copied; writing without `GL_MAP_INVALIDATE_BUFFER_BIT` or `GL_MAP_UNSYNCHRONIZED_BIT`
  **now costs a copy of the buffer** if the GPU may still read it.
* A deleted buffer stays alive in vertex array objects that are not bound. vitaGL drew with freed memory.
* `glGenerateMipmap` and `glReadPixels` wait until the texture or framebuffer they read is finished. **That can cost time in
  ports that do it every frame**; `READBACKS_SPEEDHACK` switches it off for `glReadPixels`.
* `glDeleteProgram`, `glLinkProgram` and `glProgramBinary` no longer wait for the GPU while a scene is open. The shaders are
  freed 4 frames later.
* `glEndQuery` without a query gives `GL_INVALID_OPERATION` instead of a crash, and a loop that waits for
  `GL_QUERY_RESULT_AVAILABLE` ends.
* DXT3, DXT5 and RGTC2 textures whose sides are powers of two arrive in the GPU's memory. In vitaGL the transfer refused most of
  them without an error, because the data was not aligned to 16 bytes, and the texture showed old memory. The same happened to
  levels smaller than a block, and sometimes to the level before the last one of any compressed texture.
* A new equation of `glClipPlane` counts for the next draw. vitaGL marked the wrong uniform as changed and could clip with the
  old plane until something else changed.
* `vglSetDisplayBufferCount` ignores numbers the library has no room for.

## Known differences from the specification

* Renderbuffers can only be depth and stencil buffers. `GL_RGBA4`, `GL_RGB565` and `GL_RGB5_A1` are rejected.
* Only one shader per type can be attached; a second one replaces the first.
* `glCompileShader` and `vglShaderGxpBinary` on a shader that a linked program uses change that program.
* `glGetActiveUniform` and `glGetUniformfv` describe matrices as arrays of vectors if the program came from
  `vglShaderGxpBinary`: a GXP does not say what was a matrix.
* If a vertex shader reads a texture that was just rendered, vitaGL2 does not wait for the rendering. Call `glFinish`
  in between.
* `glTexImage2D` with level 0 discards the other levels, so level 0 must come first. Cube maps have no mipmaps.
* `glCompressedTexSubImage2D` cannot change cube maps in ETC1, ETC2 or ATC (`GL_INVALID_OPERATION`), because they are stored
  decompressed. PVRTC (version 1) only takes whole levels, as its extension says. ETC1 is allowed, more than its extension asks for.
* `GL_PACK_ALIGNMENT` does not exist: `glReadPixels` always writes rows without padding.
* `glSampleCoverage` changes the mask in the depth buffer with an invisible draw over the whole width, after every change of
  value, scissor region or framebuffer and after every `glClear`. It counts only with multisampling, as OpenGL says.
* Every new color of `glBlendColor` costs about 0.14 ms of CPU time for each shader that is drawn with it, because sceGxm does not
  know such a factor and the color becomes part of the program (`source/constant_blend.c`). The last 32 combinations of color and
  blending stay ready. Many hundred new colors in every frame are too many: when 2 MB of programs are in use, the
  factor counts as one.
* `GL_SAMPLE_ALPHA_TO_COVERAGE` does not exist (`GL_INVALID_ENUM`).
* `glValidateProgram` only repeats the result of the link.
* Fixed function drawing makes its shaders at run time. The first draw with a new state waits for the compiler, see
  [vita-shaderc.md](vita-shaderc.md).
* Fog takes (z + w) / 2 in clip coordinates for the distance to the eye, not the distance itself, like vitaGL.
* Shader sources in Cg are refused. GLSL has to be version 1.00 of OpenGL ES or 4.50; what the compiler cannot do is listed in
  [vita-shaderc.md](vita-shaderc.md).
* `glCompileShader` only takes the source. Errors in it appear at `glLinkProgram`, because both shaders are needed for the
  places of the varyings. Until then `GL_COMPILE_STATUS` is true.
* `glGetString(GL_VERSION)` says OpenGL ES 2.0 although the points above are open.

## To be measured on the Vita

* The distance between the elements of scalar uniform arrays in GXPs of other compilers. vitaGL assumes 8 bytes for
  `float`; that is kept for parameters with fewer than four components.
