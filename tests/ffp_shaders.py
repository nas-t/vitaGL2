#!/usr/bin/env python3
"""Compiles the shaders of the fixed function pipeline in many configurations with vita-shaderc on the PC.

  python tests/ffp_shaders.py [--all] [--keep FOLDER]

Every vertex shader is also checked against the fragment shaders of the same state. The order of the values follows
the calls of snprintf in source/ffp.c. VITA_SHADERC names the compiler. --all takes far more configurations.
"""
import argparse
import itertools
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MODULATE, DECAL, BLEND, ADD, REPLACE, COMBINE = range(6)
FUNCTIONS = 7


def texts(name):
    source = (ROOT / "source/shaders" / name).read_text(encoding="utf-8")
    return dict(re.findall(r'const char \*(\w+) =\s*R"\((.*?)\)";', source, re.S)), source


VERTEX, FRAGMENT = texts("ffp_v.h")[0]["ffp_vert_src"], texts("ffp_f.h")[0]["ffp_frag_src"]
LIGHTS = texts("ffp_common.h")[0]["ffp_lights_src"]
ENV, ENV_SOURCE = texts("tex_env.h")


def table(name):
    return re.findall(r'^\t"(.*?)"', ENV_SOURCE.split(f"*{name}[]")[1].split("};")[0], re.M)


CALC, OPERANDS, MODES = table("calc_funcs"), table("operands"), table("op_modes")


def combiner(unit, rgb, alpha, shift):
    """rgb, alpha: number of the function; shift chooses other operands."""
    def arg(n, only_alpha):
        mode = (n + shift) % 4
        return MODES[mode | 2 if only_alpha else mode] % OPERANDS[(n + shift) % 4]

    def call(f, only_alpha):
        a = [arg(n, only_alpha) for n in range(3)]
        order = {2: (0, 2, 1, 2), 4: (0,)}.get(f, (0, 1))
        return CALC[f] % tuple(a[n] for n in order)
    letter = "OPQ"[unit]
    if rgb == 7:
        return ENV["combine_dot3_rgba_src"] % (unit, call(6, False), letter, unit, letter, unit)
    return ENV["combine_src"] % (unit, call(rgb, False), letter, unit, call(alpha, True), letter, unit)


def fragment(alpha=7, textures=0, colors=0, fog=3, env=(), lights=0, lighting=0, shading=0, sprite=0, interp=0, srgb=0, combine=()):
    names = {MODULATE: "modulate_src", DECAL: "decal_src", BLEND: "blend_src", ADD: "add_src", REPLACE: "replace_src"}
    env = tuple(env) + (0,) * (textures - len(env))
    functions = "".join(ENV[names[e]] for e in sorted(set(env[:textures])) if e != COMBINE)
    functions += "".join(combiner(i, *combine[i]) for i in range(textures) if env[i] == COMBINE)
    passes = [(50 + i if env[i] == COMBINE else env[i]) if i < textures else 0 for i in range(3)]
    return FRAGMENT % (alpha, textures, colors, fog, *passes, lights, lighting, shading, sprite, interp, srgb,
                       LIGHTS if lighting and shading == 1 else "", functions)


def vertex(clip=0, textures=0, colors=0, lights=0, lighting=0, shading=0, normalize=0, fixed=0, fixed_pos=0, wvp=0, interp=0):
    return VERTEX % (clip, textures, colors, lights, lighting, shading, normalize, fixed, fixed_pos, wvp, interp,
                     LIGHTS if lighting and shading == 0 else "")


def configurations(everything):
    """[(name, vertex shader, [fragment shaders])]"""
    out = []
    for t, c, (lighting, lights, shading) in itertools.product(range(4), (0, 1), ((0, 0, 0), (1, 0, 0), (1, 1, 0), (1, 8, 0), (1, 0, 1), (1, 1, 1), (1, 8, 1))):
        for interp in (0, 1):
            same = dict(textures=t, colors=c, lights=lights, lighting=lighting, shading=shading, interp=interp)
            frags = [fragment(**same), fragment(**same, alpha=1, fog=0)]
            out.append((f"t{t} c{c} l{lighting}{lights}{shading} i{interp}", vertex(**same), frags))
    for wvp, clip, pos in itertools.product((0, 1), (0, 1, 3, 7), range(4)):
        out.append((f"wvp{wvp} clip{clip} pos{pos}", vertex(clip=clip, textures=1, colors=1, fixed_pos=pos, wvp=wvp), [fragment(textures=1, colors=1)]))
    for fixed, normalize in itertools.product(range(16), (0, 1)):
        same = dict(textures=3, lights=1, lighting=1)
        out.append((f"fixed{fixed} n{normalize}", vertex(**same, fixed=fixed, normalize=normalize), [fragment(**same)]))
    frags = []
    for alpha, fog, srgb, sprite in itertools.product(range(8), range(4), (0, 1), (0, 1)):
        for t, c in ((0, 0), (0, 1), (1, 0), (1, 1)):
            if everything or (alpha == 7) + (fog == 3) + (srgb == 0) + (sprite == 0) >= 2:
                frags.append((t, c, fragment(alpha=alpha, textures=t, colors=c, fog=fog, srgb=srgb, sprite=sprite)))
    for t, c in ((0, 0), (0, 1), (1, 0), (1, 1)):
        out.append((f"alpha fog srgb sprite t{t} c{c}", vertex(textures=t, colors=c), [f for a, b, f in frags if (a, b) == (t, c)]))
    out.append(("environments", vertex(textures=3, colors=1), [fragment(textures=n, colors=1, env=e) for n in (1, 2, 3) for e in itertools.product(range(5), repeat=n) if n < 3 or everything or len(set(e)) == 3]))
    frags = []
    for rgb, alpha, shift in itertools.product(range(8), range(6), range(4)):
        if everything or shift == (rgb + alpha) % 4:
            frags.append(fragment(textures=1, colors=1, env=(COMBINE,), combine=((rgb, alpha, shift),)))
            other = ((rgb + 3) % 8, (alpha + 1) % 6, (shift + 1) % 4)
            frags.append(fragment(textures=3, colors=0, env=(COMBINE, COMBINE, MODULATE), combine=((rgb, alpha, shift), other), alpha=0))
    out.append(("combiners", vertex(textures=3, colors=1), frags))
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--all", action="store_true")
    p.add_argument("--keep")
    a = p.parse_args()
    compiler = os.environ.get("VITA_SHADERC") or sys.exit("error: VITA_SHADERC is not set")
    with tempfile.TemporaryDirectory() as temporary:
        folder = Path(a.keep or temporary)
        folder.mkdir(parents=True, exist_ok=True)
        files, pairs = {}, set()

        def file(text, end):
            if text not in files:
                files[text] = folder / f"{len(files):05}.{end}"
                files[text].write_text(text, encoding="utf-8", newline="\n")
            return files[text]
        where = {}
        for name, v, frags in configurations(a.all):
            v = file(v, "vert")
            where.setdefault(v, name)
            for f in frags:
                f = file(f, "frag")
                where.setdefault(f, name)
                pairs.add((v, f))

        def run(*args):
            r = subprocess.run([compiler, *map(str, args)], capture_output=True, text=True, errors="replace")
            return r.returncode, (r.stdout + r.stderr).strip()
        bad = 0
        with ThreadPoolExecutor(os.cpu_count()) as pool:
            for f, (code, text) in zip(files.values(), pool.map(lambda f: run("--relaxed", "--quick", f, "-o", f"{f}.gxp"), files.values())):
                if code or text:
                    bad += 1
                    print(f"{f.name} ({where[f]}): {text[:600]}")
            pairs = [p for p in sorted(pairs) if all(Path(f"{x}.gxp").exists() for x in p)]
            for (v, f), (code, text) in zip(pairs, pool.map(lambda p: run("--check", *(f"{x}.gxp" for x in p)), pairs)):
                if code:
                    bad += 1
                    print(f"{v.name} + {f.name} ({where[v]}): {text[:300]}")
        sizes = [Path(f"{f}.gxp").stat().st_size for f in files.values() if Path(f"{f}.gxp").exists()]
    print(f"{len(files)} shaders, {len(pairs)} pairs, {bad} problems, largest GXP {max(sizes, default=0)} bytes")
    sys.exit(bool(bad))


if __name__ == "__main__":
    main()
