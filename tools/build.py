#!/usr/bin/env python3
"""Builds vitaGL2 without make, each configuration in its own folder.

  python tools/build.py                          default configuration
  python tools/build.py LOG_ERRORS=1 NO_DEBUG=1  with build flags
  python tools/build.py --matrix                 every flag alone: does it still compile?

The flags and compiler options are read from the Makefile, which stays the only
place that defines them. VITASDK names the SDK. The headers of vita-shaderc are taken
from the folder VITA_SHADERC_DIR, or from the one around the program VITA_SHADERC,
or from the SDK.
Result: build/<configuration>/libvitaGL.a and compile.log
"""
import concurrent.futures as cf
import hashlib
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def flags():
    """{(name, value): [compiler options]} from the ifeq blocks of the Makefile."""
    out, key = {}, None
    for line in (ROOT / "Makefile").read_text().splitlines():
        m = re.match(r"ifeq \(\$\((\w+)\),(\w+)\)", line)
        if m:
            key = m.groups()
        elif line.startswith("endif"):
            key = None
        elif key and line.startswith("CFLAGS +="):
            out.setdefault(key, []).extend(line.split("+=")[1].split())
    return out


def base_options():
    text = (ROOT / "Makefile").read_text().replace("\\\n", " ")
    line = re.search(r"^CFLAGS\s+= (.*)$", text, re.M).group(1)
    line = re.sub(r"-DVGL_GIT_HASH=\S*\"\$\(shell[^)]*\)\"'", "", line)
    return [o for o in line.split() if o != "-Isource"]


def git_hash():
    r = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=ROOT, capture_output=True, text=True)
    return r.stdout.strip() or "unknown"


def tool(name):
    sdk = os.environ.get("VITASDK")
    if not sdk:
        sys.exit("VITASDK is not set")
    path = Path(sdk) / "bin" / ("arm-vita-eabi-" + name + (".exe" if os.name == "nt" else ""))
    if not path.exists():
        sys.exit(f"{path} is missing")
    return str(path)


def sources():
    out = []  # The last folder exists only in the original vitaGL
    for d in ("source", "source/utils", "source/utils/preprocessor"):
        out += sorted((ROOT / d).glob("*.c")) + sorted((ROOT / d).glob("*.cpp"))
    return out


def shaderc_folder():
    """The folder of vita-shaderc, or None"""
    if os.environ.get("VITA_SHADERC_DIR"):
        return Path(os.environ["VITA_SHADERC_DIR"])
    for folder in Path(os.environ.get("VITA_SHADERC", "")).resolve().parents if os.environ.get("VITA_SHADERC") else ():
        if (folder / "include/vita_shaderc/compiler.hpp").exists():
            return folder
    return None


def cpp_options():
    folder = shaderc_folder()
    return ["-fexceptions", "-std=gnu++17", "-Wno-write-strings", *([f"-I{folder / 'include'}"] if folder else [])]


def environment(tmp):
    env = dict(os.environ, TMP=str(tmp), TEMP=str(tmp), TMPDIR=str(tmp))
    return env


def build(chosen, out=None, extra=()):
    """Compiles all files. Returns (folder, failed files, warnings)."""
    known = flags()
    options = base_options()
    for f in chosen:
        name, _, value = f.partition("=")
        if (name, value) not in known:
            sys.exit(f"unknown flag {f}; the Makefile knows: " + " ".join(sorted("=".join(k) for k in known)))
        options += known[(name, value)]
    options += list(extra)
    label = "default" if not chosen else "+".join(sorted(c.replace("=1", "").replace("=", "") for c in chosen))
    if len(label) > 60:
        label = label[:50] + "-" + hashlib.sha1(label.encode()).hexdigest()[:8]
    out = Path(out) if out else ROOT / "build" / label
    out.mkdir(parents=True, exist_ok=True)
    options += [f'-DVGL_GIT_HASH="{git_hash()}"', "-I" + str(ROOT / "source")]
    gcc, gxx, ar = tool("gcc"), tool("g++"), tool("gcc-ar")

    def one(src):
        obj = out / (str(src.relative_to(ROOT / "source")).replace(os.sep, "_") + ".o")
        cmd = [gxx, *options, *cpp_options()] if src.suffix == ".cpp" else [gcc, *options]
        r = subprocess.run([*cmd, "-c", str(src), "-o", str(obj)], capture_output=True, text=True,
                           errors="replace", env=environment(out))
        return src, obj, r.returncode, r.stderr

    with cf.ThreadPoolExecutor(os.cpu_count()) as pool:
        results = list(pool.map(one, sources()))
    (out / "compile.log").write_text("".join(r[3] for r in results), encoding="utf-8")
    failed = [str(r[0].relative_to(ROOT)) for r in results if r[2]]
    warnings = sum(r[3].count("warning:") for r in results)
    if not failed:
        lib = out / "libvitaGL.a"
        lib.unlink(missing_ok=True)
        subprocess.run([ar, "-rc", str(lib), *[str(r[1]) for r in results]], check=True, env=environment(out))
    for src, _, code, err in results:
        if code:
            print(err)
    print(f"{label}: " + (f"{len(failed)} files failed" if failed else "ok") + f", {warnings} warnings, {out}")
    return out, failed, warnings


def affected(options):
    """The files that a flag can change: all of them if a header names one of its macros."""
    macros = [o[2:].partition("=")[0] for o in options if o.startswith("-D")]
    if len(macros) != len(options):
        return sources()
    names = re.compile(r"\b(" + "|".join(macros) + r")\b")
    headers = [h for h in (ROOT / "source").rglob("*.h")]
    if any(names.search(h.read_text(encoding="utf-8", errors="replace")) for h in headers):
        return sources()
    return [f for f in sources() if names.search(f.read_text(encoding="utf-8", errors="replace"))]


def matrix():
    """Compiles with every flag alone, without optimization, and only the files that the flag can change."""
    (ROOT / "build").mkdir(exist_ok=True)
    bad = 0
    # Half of the processors, so that the PC stays usable
    with cf.ThreadPoolExecutor(max(2, (os.cpu_count() or 4) // 2)) as pool, tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        jobs = {}
        for key, options in sorted(flags().items()):
            jobs[key] = [pool.submit(check, f, options, Path(tmp) / f"{'_'.join(key)}_{n}.o") for n, f in enumerate(affected(options))]
        for (name, value), results in jobs.items():
            errors = [r.result() for r in results if r.result()]
            bad += bool(errors)
            print(f"{name}={value}: {'FAILED ' + errors[0] if errors else 'ok'} ({len(results)} files)", flush=True)
    print(f"{bad} configurations fail")
    return bad


def check(src, options, obj):
    """The first error, or an empty text."""
    cpp = src.suffix == ".cpp"
    cmd = [tool("g++" if cpp else "gcc"), *base_options(), *options, "-O0", "-w", '-DVGL_GIT_HASH="matrix"', "-I" + str(ROOT / "source")]
    r = subprocess.run([*cmd, *(cpp_options() if cpp else []), "-c", str(src), "-o", str(obj)],
                       capture_output=True, text=True, errors="replace", env=environment(obj.parent))
    obj.unlink(missing_ok=True)
    m = re.search(r"^.*error:.*$", r.stderr, re.M)
    return "" if not r.returncode else m.group(0) if m else r.stderr[-300:] or "unknown error"


if __name__ == "__main__":
    args = sys.argv[1:]
    if args == ["--matrix"]:
        sys.exit(1 if matrix() else 0)
    if any(a.startswith("-") for a in args):
        sys.exit(__doc__)
    sys.exit(1 if build(args)[1] else 0)
