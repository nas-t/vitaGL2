#!/usr/bin/env python3
"""Compiles a vertex and a fragment shader into one package for vitaGL2.

  python tools/vglpack.py a.vert a.frag -o a.vglp [-D NAME[=VALUE]] [--force]
  python tools/vglpack.py --show a.vglp

vita-shaderc does the compiling (VITA_SHADERC names the program). Sources that start with #version 450 are compiled
with --relaxed, all others are GLSL ES 1.00. On the Vita, glProgramBinary loads the package:

  glProgramBinary(program, GL_PROGRAM_PACKAGE_VGL, data, size);

The package is only made again if the sources, the options, the compiler or this file have changed. The same input always
gives the same bytes. docs/shader-package.md describes the format. Standard library only.
"""
import argparse
import hashlib
import os
import re
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

VERSION = (1, 0)
MAGIC = b"VGLP"
HEADER, STAGE, SYMBOL = struct.Struct("<4sHHIIIIII32s"), struct.Struct("<5I"), struct.Struct("<IHHIII")
VERTEX, FRAGMENT = 0x8B31, 0x8B30
ATTRIBUTE, UNIFORM, VARYING, BLOCK = 1, 2, 3, 4
KINDS = {ATTRIBUTE: "attribute", UNIFORM: "uniform", VARYING: "varying", BLOCK: "block"}
NO_PARAMETER = 0xFFFF
TYPES = {  # (kind of number, rows, columns): GL type
    ("float", 1, 1): 0x1406, ("float", 2, 1): 0x8B50, ("float", 3, 1): 0x8B51, ("float", 4, 1): 0x8B52,
    ("int", 1, 1): 0x1404, ("int", 2, 1): 0x8B53, ("int", 3, 1): 0x8B54, ("int", 4, 1): 0x8B55,
    ("uint", 1, 1): 0x1405, ("uint", 2, 1): 0x8DC6, ("uint", 3, 1): 0x8DC7, ("uint", 4, 1): 0x8DC8,
    ("bool", 1, 1): 0x8B56, ("bool", 2, 1): 0x8B57, ("bool", 3, 1): 0x8B58, ("bool", 4, 1): 0x8B59,
    ("float", 2, 2): 0x8B5A, ("float", 3, 3): 0x8B5B, ("float", 4, 4): 0x8B5C, ("float", 3, 2): 0x8B65, ("float", 4, 2): 0x8B66,
    ("float", 2, 3): 0x8B67, ("float", 4, 3): 0x8B68, ("float", 2, 4): 0x8B69, ("float", 3, 4): 0x8B6A,
    ("sampler", 1, 1): 0x8B5E, ("samplerCube", 1, 1): 0x8B60}
RENAMED = "vsc_es_"  # vita-shaderc puts this in front of names that are keywords of GLSL 4.50


def fail(text):
    sys.exit("error: " + text)


# ---- source ----

def prepare(text, stage, es100):
    """In OpenGL gl_FragCoord.y counts from the bottom, in GXPs from the top. vitaGL2 sets vgl_FragCoordFlip."""
    if not es100 or stage != FRAGMENT or not re.search(r"\bgl_FragCoord\b", text):
        return text
    lines = text.split("\n")
    at = depth = 0
    open_at = None  # an #extension line may be inside of an #ifdef
    for n, line in enumerate(lines):
        m = re.match(r"\s*#\s*(\w+)", line)
        word = m.group(1) if m else ""
        if word.startswith("if"):
            depth += 1
        elif word == "endif":
            depth -= 1
            if open_at is not None and depth == 0:
                at, open_at = n + 1, None
        elif word in ("extension", "version"):
            if depth:
                open_at = n
            else:
                at = n + 1
    added = ["uniform highp vec2 vgl_FragCoordFlip;",
             "#define gl_FragCoord vec4(gl_FragCoord.x, gl_FragCoord.y * vgl_FragCoordFlip.x + vgl_FragCoordFlip.y, gl_FragCoord.zw)",
             f"#line {at + 1}"]
    return "\n".join(lines[:at] + added + lines[at:])


# ---- SPIR-V: the exact types, which a GXP does not have ----

class Module:
    def __init__(self, data, es100):
        words = struct.unpack(f"<{len(data) // 4}I", data)
        if words[0] != 0x07230203:
            fail("vita-shaderc wrote no SPIR-V")
        self.es100, self.types, self.constants, self.variables = es100, {}, {}, []
        self.names, self.members, self.decorations = {}, {}, {}
        i = 5
        while i < len(words):
            n, op = words[i] >> 16, words[i] & 0xFFFF
            a = words[i + 1:i + n]
            i += n
            if op == 5:
                self.names[a[0]] = self.string(a[1:])
            elif op == 6:
                self.members[a[0], a[1]] = self.string(a[2:])
            elif op == 71:
                self.decorations[a[0], a[1]] = a[2] if len(a) > 2 else True
            elif 19 <= op <= 32:
                self.types[a[0]] = (op, a[1:])
            elif op == 43:
                self.constants[a[1]] = a[2]
            elif op == 59:
                self.variables.append((a[1], a[0], a[2]))

    @staticmethod
    def string(words):
        return struct.pack(f"<{len(words)}I", *words).split(b"\0")[0].decode()

    def flat(self, name, type_):
        """[(name, GL type, elements)]: structures are taken apart as in OpenGL."""
        op, a = self.types[type_]
        if op == 28 and self.types[a[0]][0] == 30:
            return [x for k in range(self.constants[a[1]]) for x in self.flat(f"{name}[{k}]", a[0])]
        if op == 30:
            return [x for k, t in enumerate(a) for x in self.flat(f"{name}.{self.members[type_, k]}", t)]
        size = 1
        if op == 28:
            size = self.constants[a[1]]
            op, a = self.types[a[0]]
        columns = 1
        if op == 24:
            columns, (op, a) = a[1], self.types[a[0]]
        rows = 1
        if op == 23:
            rows, (op, a) = a[1], self.types[a[0]]
        if op == 27:
            image = self.types[a[0]][1]
            number = "samplerCube" if image[1] == 3 else "sampler"
        else:
            number = {20: "bool", 21: "int" if a[-1] else "uint", 22: "float"}.get(op)
        if number == "uint" and self.es100:
            number = "bool"  # GLSL ES 1.00 has no uint, vita-shaderc stores bool that way
        if (number, rows, columns) not in TYPES:
            fail(f"{name} has a type that packages do not know")
        return [(name, TYPES[number, rows, columns], size)]

    def symbols(self, stage):
        """[(kind, name, type, size, place)]"""
        out = []
        for variable, pointer, storage in self.variables:
            type_ = self.types[pointer][1][1]
            name = self.names.get(variable, "")
            if storage in (1, 3):
                if (variable, 11) in self.decorations or self.types[type_][0] == 30 or storage == 3 and stage == FRAGMENT:
                    continue  # built-in variables and the color
                kind = ATTRIBUTE if storage == 1 and stage == VERTEX else VARYING
                out += [(kind, n, t, s, self.decorations.get((variable, 30), 0)) for n, t, s in self.flat(name, type_)]
            elif storage == 0:
                out += [(UNIFORM, n, t, s, self.decorations.get((variable, 33), 0)) for n, t, s in self.flat(name, type_)]
            elif storage == 2:
                block = self.names[type_]
                if block != "defaultUniforms":
                    out.append((BLOCK, block, 0, 1, self.decorations.get((variable, 33), 0)))
                for k, t in enumerate(self.types[type_][1]):
                    out += [(UNIFORM, n, x, s, 0) for n, x, s in self.flat(self.members[type_, k], t)]
        return out


# ---- GXP ----

def parameters(gxp):
    """[(name, position of the name)] in the order of the file."""
    count, = struct.unpack_from("<I", gxp, 0x24)
    base = 0x28 + struct.unpack_from("<I", gxp, 0x28)[0]
    out = []
    for i in range(count):
        at = base + 16 * i + struct.unpack_from("<i", gxp, base + 16 * i)[0]
        out.append((gxp[at:gxp.index(b"\0", at)].decode(), at))
    return out


def original_names(gxp):
    """Gives parameters the names of the source again. They become shorter, so there is room for them."""
    data = bytearray(gxp)
    for name, at in parameters(gxp):
        if name.startswith(RENAMED):
            short = name[len(RENAMED):].encode()
            data[at:at + len(name)] = short + b"\0" * (len(name) - len(short))
    return bytes(data)


# ---- package ----

class Strings:
    def __init__(self):
        self.data, self.places = b"", {}

    def add(self, text):
        if text not in self.places:
            self.places[text] = len(self.data)
            self.data += text.encode() + b"\0"
        return self.places[text]


def assemble(stages, compiler, options, name, key):
    """stages: [(type, gxp, symbols)]"""
    strings = Strings()
    texts = [strings.add(x) for x in (compiler, options, name)]
    tables = []
    for type_, gxp, symbols in stages:
        order = {n: i for i, (n, _) in enumerate(parameters(gxp))}
        rows = []
        for kind, n, t, size, place in symbols:
            n = n[len(RENAMED):] if n.startswith(RENAMED) else n
            if kind != VARYING and n not in order:
                continue  # not in the program, for example attributes that are not used
            rows.append((strings.add(n), kind, NO_PARAMETER if kind == VARYING else order.pop(n), t, size, place))
        if order:
            fail("the GXP has parameters that are not in the SPIR-V: " + ", ".join(order))
        tables.append(rows)
    at = HEADER.size + 2 * STAGE.size
    symbols_at = []
    for rows in tables:
        symbols_at.append(at)
        at += SYMBOL.size * len(rows)
    strings_at = at
    at += len(strings.data)
    gxps_at = []
    for _, gxp, _ in stages:
        at = (at + 15) & ~15
        gxps_at.append(at)
        at += len(gxp)
    size = at + 4  # ends with zeros, so every text has an end
    out = bytearray(size)
    for k, (type_, gxp, _) in enumerate(stages):
        STAGE.pack_into(out, HEADER.size + k * STAGE.size, type_, gxps_at[k], len(gxp), symbols_at[k], len(tables[k]))
        out[gxps_at[k]:gxps_at[k] + len(gxp)] = gxp
        for i, row in enumerate(tables[k]):
            SYMBOL.pack_into(out, symbols_at[k] + i * SYMBOL.size, row[0] + strings_at, *row[1:])
    out[strings_at:strings_at + len(strings.data)] = strings.data
    target = struct.unpack_from("<H", stages[0][1], 4)[0]
    fields = [target, *(t + strings_at for t in texts), key]
    HEADER.pack_into(out, 0, MAGIC, *VERSION, size, 0, *fields)
    HEADER.pack_into(out, 0, MAGIC, *VERSION, size, zlib.crc32(out[16:]), *fields)
    return bytes(out)


def make(vertex, fragment, out, defines=(), force=False):
    """Returns False if the package was up to date."""
    compiler = os.environ.get("VITA_SHADERC") or fail("VITA_SHADERC is not set")
    vertex, fragment, out = Path(vertex), Path(fragment), Path(out)
    texts = [f.read_text(encoding="utf-8").replace("\r\n", "\n") for f in (vertex, fragment)]
    new = [bool(re.search(r"^\s*#\s*version\s+4\d\d", t, re.M)) for t in texts]
    if new[0] != new[1]:
        fail("both shaders must have the same version of GLSL")
    es100 = not new[0]
    texts = [prepare(t, s, es100) for t, s in zip(texts, (VERTEX, FRAGMENT))]
    options = (["--es100"] if es100 else ["--relaxed"]) + [x for d in defines for x in ("-D", d)]
    identity = hashlib.sha256(Path(compiler).read_bytes()).hexdigest()
    key = hashlib.sha256()
    for part in (Path(__file__).read_text(encoding="utf-8").encode(), identity.encode(), " ".join(options).encode(), vertex.name.encode(), fragment.name.encode(), *(t.encode() for t in texts)):
        key.update(struct.pack("<I", len(part)) + part)
    key = key.digest()
    if not force and out.exists():
        old = out.read_bytes()
        if len(old) > HEADER.size and old[32:64] == key and problem(old) is None:
            return False
    stages = []
    with tempfile.TemporaryDirectory() as folder:
        files = [Path(folder) / ("v" if k == 0 else "f") / f.name for k, f in enumerate((vertex, fragment))]
        for f, t in zip(files, texts):
            f.parent.mkdir()
            f.write_text(t, encoding="utf-8", newline="\n")

        def run(*args):
            r = subprocess.run([compiler, *args], capture_output=True, text=True, errors="replace")
            return r.returncode, [x for x in (r.stdout + r.stderr).splitlines() if x]

        for k, f in enumerate(files):
            line = [*options, "-S", "frag" if k else "vert", *(["--pair", str(files[1 - k])] if es100 else []), str(f)]
            code, messages = run(*line, "-o", str(f) + ".gxp")
            flips = "vgl_FragCoordFlip" in texts[k]
            other = (vertex, fragment)[1 - k]
            messages = [m.replace("the other shader", other.name).replace(str(f), f.name) for m in messages]
            for m in messages:  # the names are given back and gl_FragCoord is corrected, so these two do not matter
                if code or not (f"'{RENAMED}" in m or flips and "gl_FragCoord.y counts" in m):
                    print(m, file=sys.stderr)
            if code:
                fail(f"{vertex} and {fragment} do not make a program" if es100 else f"{f.name} does not compile")
            if run(*line, "--emit-spirv", "-o", str(f) + ".spv")[0]:
                fail(f"no SPIR-V for {f.name}")
            gxp = original_names(Path(str(f) + ".gxp").read_bytes())
            type_ = FRAGMENT if k else VERTEX
            stages.append((type_, gxp, Module(Path(str(f) + ".spv").read_bytes(), es100).symbols(type_)))
        code, messages = run("--check", str(files[0]) + ".gxp", str(files[1]) + ".gxp")
        if code:
            fail("the two shaders do not fit together:\n" + "\n".join(messages))
    data = assemble(stages, "vita-shaderc sha256:" + identity[:16], " ".join(options), f"{vertex.name} {fragment.name}", key)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)
    return True


# ---- inspection ----

def problem(data):
    if len(data) < HEADER.size + 2 * STAGE.size or data[:4] != MAGIC:
        return "this is no shader package"
    major, _, size, crc = struct.unpack_from("<HHII", data, 4)
    if major != VERSION[0]:
        return f"the package has format {major}, this program reads {VERSION[0]}"
    if size != len(data):
        return f"the package says {size} bytes, the file has {len(data)}"
    return None if zlib.crc32(data[16:]) == crc else "the content does not fit the checksum"


def show(path):
    data = Path(path).read_bytes()
    if problem(data):
        fail(problem(data))
    _, major, minor, size, crc, target, compiler, options, name, key = HEADER.unpack_from(data)

    def text(at):
        return data[at:data.index(b"\0", at)].decode()
    names = {v: ("float" if k[0] == "float" and k[1:] == (1, 1) else f"{k[0]} {k[1]}x{k[2]}") for k, v in TYPES.items()}
    print(f"format {major}.{minor}, {size} bytes, crc32 {crc:08x}\ntarget GXP {target & 255}.{target >> 8}\ncompiler {text(compiler)}\noptions  {text(options)}\nsources  {text(name)}\nkey      {key.hex()}")
    for k in range(2):
        type_, gxp, length, symbols, count = STAGE.unpack_from(data, HEADER.size + k * STAGE.size)
        print(f"{'vertex' if type_ == VERTEX else 'fragment'} shader: {length} bytes")
        for i in range(count):
            n, kind, parameter, t, elements, place = SYMBOL.unpack_from(data, symbols + i * SYMBOL.size)
            print(f"  {KINDS.get(kind, kind):9} {text(n):24} {names.get(t, '') if t else '':12} x{elements}  place {place}" + ("" if parameter == NO_PARAMETER else f"  parameter {parameter}"))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("files", nargs="*")
    p.add_argument("-o", dest="out")
    p.add_argument("-D", dest="defines", action="append", default=[])
    p.add_argument("--force", action="store_true")
    p.add_argument("--show")
    a = p.parse_args()
    if a.show:
        return show(a.show)
    if len(a.files) != 2 or not a.out:
        p.error("two shaders and -o are needed")
    print(a.out, "made" if make(*a.files, a.out, a.defines, a.force) else "is up to date")


if __name__ == "__main__":
    main()
