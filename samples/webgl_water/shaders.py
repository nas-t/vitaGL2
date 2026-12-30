#!/usr/bin/env python3
"""Compiles the shaders of the demo: python shaders.py OUTPUT_FOLDER (VITA_SHADERC names the compiler).

The shaders are GLSL ES 1.00, as in the original. common.glsl goes in front of those that need it.
"""
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent / "shaders"
PROGRAMS = {  # name: vertex shader, fragment shader, macros, needs common.glsl
    "drop": ("quad", "drop", "", False),
    "update": ("quad", "update", "", False),
    "normal": ("quad", "normal", "", False),
    "displace": ("quad", "displace", "", False),
    "caustics": ("caustics", "caustics", "", True),
    "pool": ("pool", "pool", "", True),
    "ball": ("ball", "ball", "", True),
    "above": ("surface", "surface", "", True),
    "below": ("surface", "surface", "#define UNDERWATER\n", True),
}


def compile_program(compiler, out, name):
    vertex, fragment, macros, needs = PROGRAMS[name]
    common = (HERE / "common.glsl").read_text()
    files = []
    for stage, source in (("vert", vertex), ("frag", fragment)):
        text = "#extension GL_OES_standard_derivatives : enable\n" * (name == "caustics" and stage == "frag")
        text += "precision highp float;\nprecision highp sampler2D;\n" + macros + common * (needs and (stage == "frag" or source != "surface")) + (HERE / f"{source}.{stage}").read_text()
        files.append(out / f"{name}.{stage}")
        files[-1].write_text(text, newline="\n")
    both = [subprocess.Popen([compiler, "--es100", "--pair", str(other), str(this), "-o", str(this) + ".gxp"]) for this, other in (files, files[::-1])]
    if any([p.wait() for p in both]):
        raise RuntimeError(f"{name} cannot be compiled")
    subprocess.run([compiler, "--check", str(files[0]) + ".gxp", str(files[1]) + ".gxp"], check=True)
    return name, *(os.path.getsize(str(f) + ".gxp") for f in files)


def compile_all(out):
    compiler = os.environ.get("VITA_SHADERC") or sys.exit("VITA_SHADERC is not set")
    out.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor() as pool:
        for line in pool.map(lambda name: compile_program(compiler, out, name), PROGRAMS):
            print(*line)


if __name__ == "__main__":
    compile_all(Path(sys.argv[1]))
