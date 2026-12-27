#!/usr/bin/env python3
"""Lists what the library offers, from the code itself.

  python tools/inventory.py > docs/api-inventory.md

OpenGL ES 2.0 has 142 functions; each is declared, declared but without an
effect ("stub"), or missing. The other lists are the remaining public functions.
"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ES2 = """ActiveTexture AttachShader BindAttribLocation BindBuffer BindFramebuffer BindRenderbuffer BindTexture BlendColor
BlendEquation BlendEquationSeparate BlendFunc BlendFuncSeparate BufferData BufferSubData CheckFramebufferStatus Clear
ClearColor ClearDepthf ClearStencil ColorMask CompileShader CompressedTexImage2D CompressedTexSubImage2D CopyTexImage2D
CopyTexSubImage2D CreateProgram CreateShader CullFace DeleteBuffers DeleteFramebuffers DeleteProgram DeleteRenderbuffers
DeleteShader DeleteTextures DepthFunc DepthMask DepthRangef DetachShader Disable DisableVertexAttribArray DrawArrays
DrawElements Enable EnableVertexAttribArray Finish Flush FramebufferRenderbuffer FramebufferTexture2D FrontFace GenBuffers
GenerateMipmap GenFramebuffers GenRenderbuffers GenTextures GetActiveAttrib GetActiveUniform GetAttachedShaders
GetAttribLocation GetBooleanv GetBufferParameteriv GetError GetFloatv GetFramebufferAttachmentParameteriv GetIntegerv
GetProgramiv GetProgramInfoLog GetRenderbufferParameteriv GetShaderiv GetShaderInfoLog GetShaderPrecisionFormat
GetShaderSource GetString GetTexParameterfv GetTexParameteriv GetUniformfv GetUniformiv GetUniformLocation
GetVertexAttribfv GetVertexAttribiv GetVertexAttribPointerv Hint IsBuffer IsEnabled IsFramebuffer IsProgram
IsRenderbuffer IsShader IsTexture LineWidth LinkProgram PixelStorei PolygonOffset ReadPixels ReleaseShaderCompiler
RenderbufferStorage SampleCoverage Scissor ShaderBinary ShaderSource StencilFunc StencilFuncSeparate StencilMask
StencilMaskSeparate StencilOp StencilOpSeparate TexImage2D TexParameterf TexParameterfv TexParameteri TexParameteriv
TexSubImage2D Uniform1f Uniform1fv Uniform1i Uniform1iv Uniform2f Uniform2fv Uniform2i Uniform2iv Uniform3f Uniform3fv
Uniform3i Uniform3iv Uniform4f Uniform4fv Uniform4i Uniform4iv UniformMatrix2fv UniformMatrix3fv UniformMatrix4fv
UseProgram ValidateProgram VertexAttrib1f VertexAttrib1fv VertexAttrib2f VertexAttrib2fv VertexAttrib3f VertexAttrib3fv
VertexAttrib4f VertexAttrib4fv VertexAttribPointer Viewport""".split()

header = (ROOT / "source/vitaGL.h").read_text(encoding="utf-8")
code = {f.name: f.read_text(encoding="utf-8").replace("inline __attribute__((always_inline)) ", "") for f in sorted((ROOT / "source").glob("*.c"))}


def where(name):
    """(file, line, body is empty) of the definition, or None."""
    for f, text in code.items():
        m = re.search(r"^(?:[\w ]+?[ *])" + name + r"\([^;{]*\)\s*\{(.*?)^\}|^[^\n;]*\b" + name + r"\([^;{\n]*\)\s*\{([^\n]*)\}", text, re.M | re.S)
        if m:
            body = m.group(1) if m.group(1) is not None else m.group(2)
            body = re.sub(r"//[^\n]*|/\*.*?\*/|THREAD_SAFE\(\)", "", body, flags=re.S)
            return f, text.count("\n", 0, m.start()) + 1, not body.strip()
    return None


macros = dict(re.findall(r"#define (gl\w+)(?:\([^)]*\))?[ \t]*(.*)", header))
declared = set(re.findall(r"\b(e?gl[A-Z]\w*|vgl[A-Z]\w*)\s*\(", re.sub(r"#define.*", "", header)))


def state(name):
    if name in declared:
        w = where(name)
        if not w:
            return "declared, definition not found", ""
        return ("stub" if w[2] else "yes"), f"{w[0]}:{w[1]}"
    if name in macros:
        return "macro " + (macros[name].strip() or "without an effect"), "vitaGL.h"
    return "**missing**", ""


assert len(ES2) == len(set(ES2)) == 142, len(ES2)
rows = [("gl" + n, *state("gl" + n)) for n in sorted(ES2)]
print("# API inventory\n\nWritten by `tools/inventory.py`. \"yes\" means that code exists, not that it follows the specification;\n"
      "what is known about that is in `gles2-gaps.md`.\n")
print(f"## OpenGL ES 2.0\n\n{sum(r[1] == 'yes' for r in rows)} of 142 functions have code. The others:\n")
print("| Function | State | Place |\n|---|---|---|")
for r in rows:
    if r[1] != "yes":
        print("| `%s` | %s | %s |" % r)
es2 = {"gl" + n for n in ES2}
for title, prefix in (("Other GL functions", "gl"), ("vitaGL functions", "vgl"), ("EGL functions", "egl")):
    names = sorted(n for n in (declared | {m for m in macros if prefix == "gl"}) if n.startswith(prefix) and n not in es2)
    print(f"\n## {title} ({len(names)})\n\n" + ", ".join(f"`{n}`" + (" (stub)" if state(n)[0] == "stub" else "") for n in names))
print("\n## Extensions reported by glGetString\n")
info = code["get_info.c"]
block = info[info.index("*extensions[]"):]
print(", ".join(f"`{e}`" for e in re.findall(r'"(GL_\w+)"', block[:block.index("};")])))
