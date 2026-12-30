#!/usr/bin/env python3
"""Compiles the shaders that are part of the library again: source/shaders/precompiled_*.h

  python tools/builtin_shaders.py [--check]

Each header holds the GLSL source in its comment, from #version to the end of the comment. This program puts the GXP of
vita-shaderc behind it. --check only tells which headers are not up to date. VITA_SHADERC names the compiler.
"""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def compiled(source, stage, name):
    compiler = os.environ.get("VITA_SHADERC") or sys.exit("error: VITA_SHADERC is not set")
    with tempfile.TemporaryDirectory() as folder:
        file = Path(folder) / f"{name}.{stage}"
        file.write_text(source, encoding="utf-8", newline="\n")
        r = subprocess.run([compiler, "--relaxed", str(file), "-o", str(file) + ".gxp"], capture_output=True, text=True, errors="replace")
        if r.returncode or r.stdout or r.stderr:
            print(r.stdout + r.stderr)
        return Path(str(file) + ".gxp").read_bytes() if not r.returncode else sys.exit(f"error: {name} does not compile")


def main():
    old = 0
    for file in sorted((ROOT / "source/shaders").glob("precompiled_*.h")):
        name = file.stem.removeprefix("precompiled_")
        text = file.read_bytes().decode("utf-8")
        new = text.replace("\r\n", "\n")
        source = "\n".join(line.removeprefix("\t") for line in re.search(r"#version.*?(?=\*/)", new, re.S).group(0).split("\n"))
        data = compiled(source, "vert" if name.endswith("_v") else "frag", name)
        rows = "".join("\t" + ", ".join(f"0x{b:02x}" for b in data[i:i + 16]) + ",\n" for i in range(0, len(data), 16))
        new = re.sub(r"(\[\][^\n]*= \{\n).*?(?=\};)", lambda m: m.group(1) + rows, new, flags=re.S)
        if "\r\n" in text:
            new = new.replace("\n", "\r\n")
        if new != text:
            old += 1
            print(f"{name}: " + ("not up to date" if "--check" in sys.argv else f"{len(data)} bytes"))
            if "--check" not in sys.argv:
                file.write_bytes(new.encode("utf-8"))
    return old if "--check" in sys.argv else 0


if __name__ == "__main__":
    sys.exit(main())
