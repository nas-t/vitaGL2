#!/usr/bin/env python3
"""Builds build/water/webgl_water.vpk: python samples/webgl_water/build.py

VITASDK names the SDK, VITA_SHADERC the shader compiler (commit 05d1e7f or newer).
"""
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
OUT = ROOT / "build" / "water"
sys.path[:0] = [str(ROOT / "tools"), str(HERE)]
import build  # noqa: E402
import shaders  # noqa: E402

LIBS = """vitaGL stdc++ c SceCommonDialog_stub m SceGxm_stub SceDisplay_stub SceAppMgr_stub mathneon vitashark SceCtrl_stub SceTouch_stub
ScePower_stub SceShaccCgExt taihen_stub SceShaccCg_stub SceKernelDmacMgr_stub""".split()

_, failed, _ = build.build(["LOG_ERRORS=1"], out=OUT / "lib")
if failed:
    sys.exit(1)
shaders.compile_all(OUT / "shaders")
env = build.environment(OUT)


def run(*line):
    r = subprocess.run([str(x) for x in line], env=env, capture_output=True, text=True, errors="replace")
    if r.returncode:
        sys.exit(r.stdout + r.stderr)


vita = Path(build.tool("gcc")).parent
run(build.tool("gcc"), "-O2", "-std=gnu11", "-mfp16-format=ieee", "-Wl,-q", "-I" + str(ROOT / "source"), HERE / "main.c", "-L" + str(OUT / "lib"),
    *("-l" + x for x in LIBS), "-o", OUT / "water.elf")
run(vita / "vita-elf-create", OUT / "water.elf", OUT / "water.velf")
run(vita / "vita-make-fself", OUT / "water.velf", OUT / "eboot.bin")
run(vita / "vita-mksfoex", "-s", "TITLE_ID=VGL2WATER", "vitaGL2 Water", OUT / "param.sfo")
files = [(f, f"shaders/{f.name}") for f in sorted((OUT / "shaders").glob("*.gxp"))]
files.append((HERE / "LICENSES.txt", "LICENSES.txt"))
files += [(f, f"textures/{f.name}") for f in sorted((HERE / "textures").glob("*.jpg"))]
run(vita / "vita-pack-vpk", "-s", OUT / "param.sfo", "-b", OUT / "eboot.bin", *(x for f, to in files for x in ("-a", f"{f}={to}")), OUT / "webgl_water.vpk")
print(OUT / "webgl_water.vpk", (OUT / "webgl_water.vpk").stat().st_size)
