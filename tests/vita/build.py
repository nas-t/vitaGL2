#!/usr/bin/env python3
"""Builds the tests for the Vita twice: build/vita/original.vpk and build/vita/vitagl2.vpk

Arguments: original, vitagl2 (default: both) and flags for vitaGL2 such as HAVE_ACCURATE_MSAA=1
VITASDK names the SDK, VITA_SHADERC the shader compiler (commit 05d1e7f or newer). The original vitaGL comes from the
history of this repository.
"""
import io
import os
import struct
import subprocess
import sys
import tarfile
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
OUT = ROOT / "build" / "vita"
ORIGINAL = "0346b5f"  # the revision of vitaGL that vitaGL2 started from
sys.path.insert(0, str(ROOT / "tools"))
import build  # noqa: E402
import vglpack  # noqa: E402

SYSTEM = "SceCommonDialog_stub SceGxm_stub SceDisplay_stub SceAppMgr_stub ScePower_stub SceKernelDmacMgr_stub".split()
LIBS = {
    "vitagl2": ["vitaGL", "vita_shaderc", "stdc++", "m", "mathneon", "c", *SYSTEM],
    # The old vitaGL has its own compiler for shaders, and vitaGL2 nothing to do with it
    "original": ["vitaGL", "vitashark", "SceShaccCgExt", "taihen_stub", "SceShaccCg_stub", "stdc++", "m", "mathneon", "c", *SYSTEM],
}


def run(*line):
    r = subprocess.run([str(x) for x in line], env=build.environment(OUT), capture_output=True, text=True, errors="replace")
    if r.returncode:
        sys.exit("%s%s%s failed (%#x)" % (r.stdout, r.stderr, Path(line[0]).name, r.returncode))


def shaders(out):
    compiler = os.environ.get("VITA_SHADERC") or sys.exit("VITA_SHADERC is not set")
    out.mkdir(parents=True, exist_ok=True)
    for f in sorted((HERE / "shaders").iterdir()):
        other = f.with_suffix(".frag" if f.suffix == ".vert" else ".vert")
        run(compiler, "--es100", *(["--no-half"] if f.stem == "depth" else []), "--pair", other, f, "-o", out / (f.name + ".gxp"))
    good, broken = out / "names.vglp", out / "broken.vglp"
    vglpack.make(HERE / "packages/names.vert", HERE / "packages/names.frag", good)
    data = bytearray(good.read_bytes())
    gxp, = struct.unpack_from("<I", data, 64 + 4)
    data[gxp + 4] = 9  # version of the GXP format
    struct.pack_into("<I", data, 12, zlib.crc32(data[16:]))
    broken.write_bytes(data)
    return [*sorted(out.glob("*.gxp")), good, broken]


def app(name, root, files, flags=()):
    out = OUT / name
    (OUT / f"{name}.vpk").unlink(missing_ok=True)  # so that nobody tests an old one
    build.ROOT = root
    if build.build(flags, out=out / "lib")[1]:
        sys.exit(1)
    bin = Path(build.tool("gcc")).parent
    shaderc = (build.shaderc_folder() or Path(".")) / "build-vita"
    for padding in (0, 8192):
        run(build.tool("gcc"), "-O2", "-std=gnu11", "-Wall", "-Wl,-q", "-DPADDING=%d" % padding, "-I" + str(root / "source"), HERE / "main.c",
            "-Wl,--gc-sections", "-L" + str(out / "lib"), *([f"-L{shaderc}"] if name == "vitagl2" else []), *("-l" + x for x in LIBS[name]), "-o", out / "test.elf")
        # vita-elf-create crashes if the code ends less than about 4 KB before a multiple of 64 KB
        if not padding and subprocess.run([str(bin / "vita-elf-create"), str(out / "test.elf"), str(out / "test.velf")], env=build.environment(OUT),
                                          capture_output=True).returncode == 0:
            break
    else:
        run(bin / "vita-elf-create", out / "test.elf", out / "test.velf")
    run(bin / "vita-make-fself", out / "test.velf", out / "eboot.bin")
    run(bin / "vita-mksfoex", "-s", "TITLE_ID=VGL2TESTS", "vitaGL2 Tests", out / "param.sfo")
    run(bin / "vita-pack-vpk", "-s", out / "param.sfo", "-b", out / "eboot.bin", *(x for f in files for x in ("-a", f"{f}=shaders/{f.name}")), OUT / f"{name}.vpk")
    print(OUT / f"{name}.vpk")


def main(args):
    flags = [a for a in args if "=" in a]
    names = [a for a in args if "=" not in a] or ("original", "vitagl2")
    files = shaders(OUT / "shaders")
    if "original" in names:
        old = OUT / "original-source"
        if not old.exists():
            data = subprocess.run(["git", "archive", ORIGINAL, "source", "Makefile"], cwd=ROOT, check=True, capture_output=True).stdout
            tarfile.open(fileobj=io.BytesIO(data)).extractall(old, filter="data")
        app("original", old, files)
    if "vitagl2" in names:
        app("vitagl2", ROOT, files, flags)


if __name__ == "__main__":
    main(sys.argv[1:])
