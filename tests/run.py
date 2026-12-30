#!/usr/bin/env python3
"""Runs tests of the library on the PC.

  python tests/run.py             builds and runs all tests
  python tests/run.py NAME...     only these, with the log of the library
  python tests/run.py --shaders   compiles tests/shaders again (VITA_SHADERC names the compiler)

The library is compiled with the real compiler for the Vita, and the ARM code
runs in the Unicorn emulator. tests/mock.c takes the place of the system: there
is no GPU, so the tests see calls and memory, not pictures. Each test starts in
a fresh machine. Unicorn is a Python package; if Windows does not have it, WSL
is used (WSL_DISTRO, default Ubuntu-24.04).
"""
import concurrent.futures
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build" / "tests"
FLAGS = ["LOG_ERRORS=1", "NO_SPLASHSCREEN=1", "HAVE_CUSTOM_HEAP=1", "SINGLE_THREADED_GC=1", "NO_DMAC=1", "NO_CLIB=1", "NO_RUNTIME_COMPILER=1", "HAVE_TIMING=1"]


def compile_shaders():
    compiler = os.environ.get("VITA_SHADERC") or sys.exit("VITA_SHADERC is not set")
    for f in sorted((ROOT / "tests/shaders").glob("*.*")):
        if f.suffix in (".vert", ".frag"):
            subprocess.run([compiler, "--relaxed", str(f), "-o", str(f) + ".gxp"], check=True)
            print(f.name)
    # GLSL ES 1.00: both stages must be known, so that the varyings get the same places
    for v in sorted((ROOT / "tests/shaders/es100").glob("*.vert")):
        if v.stem == "names":  # is a package, see below
            continue
        f = v.with_suffix(".frag")
        for this, other in ((v, f), (f, v)):
            subprocess.run([compiler, "--es100", "--pair", str(other), str(this), "-o", str(this) + ".gxp"], check=True)
        subprocess.run([compiler, "--check", str(v) + ".gxp", str(f) + ".gxp"], check=True)
        print(v.stem, "(GLSL ES 1.00)")
    sys.path.insert(0, str(ROOT / "tools"))
    import vglpack
    v = ROOT / "tests/shaders/es100/names.vert"
    vglpack.make(v, v.with_suffix(".frag"), v.with_suffix(".vglp"))


def link():
    sys.path.insert(0, str(ROOT / "tools"))
    import build
    _, failed, _ = build.build(FLAGS, out=OUT / "lib")
    if failed:
        sys.exit(1)
    header = ["/* made by run.py */"]
    for f in sorted([*(ROOT / "tests/shaders").rglob("*.gxp"), *(ROOT / "tests/shaders").rglob("*.vglp")]):
        data = f.read_bytes()
        name = f.name.replace(".gxp", "").replace(".vglp", "_package").replace(".", "_")
        header.append(f"static const unsigned char {name}[] __attribute__((aligned(16))) = {{{','.join(map(str, data))}}};")
    (OUT / "test_shaders.h").write_text("\n".join(header) + "\n")
    env = build.environment(OUT)
    gcc = build.tool("gcc")
    options = [o for o in build.base_options() if o not in ("-Wl,-q", "-O3", "-ffast-math")]
    options += ["-O1", "-fno-builtin-malloc", "-w", "-DHAVE_SINGLE_THREADED_GC", "-I" + str(ROOT / "source"), "-I" + str(OUT)]
    objects = []
    for f in [ROOT / "tests/mock.c", *sorted((ROOT / "tests").glob("test_*.c"))]:
        objects.append(str(OUT / (f.stem + ".o")))
        subprocess.run([gcc, *options, "-c", str(f), "-o", objects[-1]], check=True, env=env)

    def run_link(extra):
        return subprocess.run([gcc, "-nostdlib", "-Wl,-e,test_start", "-Wl,--no-warn-mismatch", *objects, *extra, str(OUT / "lib/libvitaGL.a"),
                               "-Wl,--start-group", "-lstdc++", "-lsupc++", "-lm", "-lc", "-lgcc", "-Wl,--end-group",
                               "-o", str(OUT / "tests.elf")], capture_output=True, text=True, errors="replace", env=env)
    # What nobody defines becomes a stub that tells its name and returns 0
    names = sorted(set(re.findall(r"undefined reference to `(\w+)'", run_link([]).stderr)))
    text = [".syntax unified", ".arm", ".text"]
    for n in names:
        text += [f".global {n}", f".type {n}, %function", f"{n}:", "push {r7, lr}", "ldr r0, =1f", "mov r7, #3", "svc #0", "mov r0, #0",
                 "mov r1, #0", "pop {r7, pc}", ".ltorg", f'1: .asciz "{n}"', ".align 2"]
    (OUT / "stubs.s").write_text("\n".join(text) + "\n")
    subprocess.run([gcc, "-c", str(OUT / "stubs.s"), "-o", str(OUT / "stubs.o")], check=True, env=env)
    r = run_link([str(OUT / "stubs.o")])
    if r.returncode:
        sys.exit(r.stderr[-3000:])
    nm = subprocess.run([build.tool("nm"), "-n", str(OUT / "tests.elf")], capture_output=True, text=True)
    (OUT / "tests.sym").write_text(nm.stdout)


def emulate(name, elf, symbols):
    """Runs one test: (exit code, output)."""
    import struct
    import unicorn
    from unicorn import arm_const as a
    uc = unicorn.Uc(unicorn.UC_ARCH_ARM, unicorn.UC_MODE_ARM)
    offset, = struct.unpack_from("<I", elf, 28)
    count, = struct.unpack_from("<H", elf, 44)
    entry, = struct.unpack_from("<I", elf, 24)
    pages = set()
    for k in range(count):
        kind, at, address, _, size, memory, _, _ = struct.unpack_from("<8I", elf, offset + 32 * k)
        if kind == 1:
            low, high = address & ~0xFFF, (address + memory + 0xFFF) & ~0xFFF
            while low < high and low in pages:
                low += 0x1000
            if low < high:
                uc.mem_map(low, high - low)
                pages.update((low, high - 0x1000))
            uc.mem_write(address, elf[at:at + size])
    uc.mem_map(0x70000000, 0x200000)
    uc.mem_write(0x70100000, (name or "").encode() + b"\0")
    uc.reg_write(a.UC_ARM_REG_C1_C0_2, uc.reg_read(a.UC_ARM_REG_C1_C0_2) | 0xF << 20)
    uc.reg_write(a.UC_ARM_REG_FPEXC, 0x40000000)
    uc.reg_write(a.UC_ARM_REG_SP, 0x700FFF00)
    uc.reg_write(a.UC_ARM_REG_R0, 0x70100000 if name else 0)
    out, stubs, state = [], {}, {"code": None}

    def string(p):
        data = b""
        while b"\0" not in data:
            data += bytes(uc.mem_read(p + len(data), 1))
        return data[:-1].decode("utf-8", "replace")

    def svc(uc, number, _):
        what, r0 = uc.reg_read(a.UC_ARM_REG_R7), uc.reg_read(a.UC_ARM_REG_R0)
        if number != 2:
            state["code"] = 4
            out.append(f"FAILED processor exception {number} in {place(uc.reg_read(a.UC_ARM_REG_PC))}\n")
            uc.emu_stop()
        elif what == 1:
            out.append(string(r0))
        elif what == 2:
            state["code"] = r0
            uc.emu_stop()
        else:
            n = string(r0)
            stubs[n] = stubs.get(n, 0) + 1

    def place(pc):
        best = "?"
        for address, n in symbols:
            if address > pc:
                break
            best = f"{n}+0x{pc - address:x}"
        return best

    uc.hook_add(unicorn.UC_HOOK_INTR, svc)
    try:
        uc.emu_start(entry & ~1 | entry & 1, 0, timeout=20 * unicorn.UC_SECOND_SCALE)
    except unicorn.UcError as e:
        out.append(f"FAILED crash: {e} in {place(uc.reg_read(a.UC_ARM_REG_PC))}, called from {place(uc.reg_read(a.UC_ARM_REG_LR))}\n")
        state["code"] = 5
    if state["code"] is None:
        out.append("FAILED no end after 20 seconds\n")
    return state["code"], "".join(out), stubs


def run(names):
    elf = (OUT / "tests.elf").read_bytes()
    symbols = []
    for line in (OUT / "tests.sym").read_text().splitlines():
        p = line.split()
        if len(p) == 3 and p[1] in "tT" and not p[2].startswith("$"):
            symbols.append((int(p[0], 16), p[2]))
    known = emulate(None, elf, symbols)[1].split()
    bad = 0

    def one(n):
        return emulate(n, elf, symbols) if n in known else (3, "FAILED there is no such test\n", {})
    pool = concurrent.futures.ThreadPoolExecutor(4)  # each test has a machine of its own
    for n, (code, out, stubs) in zip(names or known, pool.map(one, names or known)):
        bad += code != 0
        reason = next((x for x in out.splitlines() if x.startswith("FAILED")), "")
        print(f"{'ok  ' if code == 0 else 'FAIL'} {n} {reason[7:]}", flush=True)
        if names:
            print(out, end="")
            print("  stubs called: " + ", ".join(f"{k} x{v}" for k, v in sorted(stubs.items())))
    print(f"{len(names or known) - bad} of {len(names or known)} tests pass")
    return bad


def main():
    args = [a for a in sys.argv[1:] if "=" not in a]
    FLAGS.extend(a for a in sys.argv[1:] if "=" in a)  # more flags for the library, such as SAFE_UNIFORMS=1
    if args == ["--shaders"]:
        return compile_shaders()
    if args[:1] == ["--run"]:  # the second half, inside WSL
        sys.exit(1 if run(args[1:]) else 0)
    link()
    try:
        import unicorn  # noqa: F401
    except ImportError:
        path = "/mnt/" + ROOT.drive[0].lower() + ROOT.as_posix()[2:] + "/tests/run.py"
        distro = os.environ.get("WSL_DISTRO", "Ubuntu-24.04")
        sys.exit(subprocess.run(["wsl", "-d", distro, "--", "python3", path, "--run", *args]).returncode)
    sys.exit(1 if run(args) else 0)


if __name__ == "__main__":
    main()
