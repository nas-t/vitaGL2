#!/usr/bin/env python3
"""Checks that the layers of the library stay apart, see docs/architecture.md.

    python tests/layers.py            fails if a file does something that belongs to another layer
    python tests/layers.py --update   takes over lower numbers of direct sceGxm calls
"""
import re
import sys
from pathlib import Path

SOURCE = Path(__file__).resolve().parent.parent / "source"
LIMITS = Path(__file__).with_name("layers.txt")

# What only some files may touch: the pattern, these files, and what the others use instead
RULES = [
    (r"\bsceGxm(Finish|TransferFinish|DisplayQueueFinish)\b", {"gxm.c", "splashscreen.c"}, "wait_for_gpu, wait_for_transfers or finish_rendering_to"),
    (r"\bsceGxm(BeginScene|EndScene|(Create|Destroy)RenderTarget)\b", {"gxm.c", "lifetime.c", "splashscreen.c"}, "scene_reset and mark_rt_as_dirty"),
    (r"\b(frame_\w*purge_\w+|purge_overflow|gc_mutex)\b", {"lifetime.c", "lifetime.h"}, "mark_as_dirty and mark_rt_as_dirty"),
    (r"\bsceGxmShaderPatcher(Force)?UnregisterProgram\b", {"gxm_utils.c", "splashscreen.c"}, "retire_program"),
    (r"\bvgl_framecount\s*-", {"lifetime.c", "lifetime.h", "gxm.c", "gpu_utils.c"}, "gpu_may_use"),
]


def without_comments(text):
    return re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"', lambda m: "\n" * m[0].count("\n"), text, flags=re.S)


def main():
    limits = dict(line.split() for line in LIMITS.read_text().splitlines()) if LIMITS.exists() else {}
    counts, bad = {}, 0
    for path in sorted(SOURCE.rglob("*.[ch]")):
        text = without_comments(path.read_text(encoding="utf-8", errors="replace"))
        name = path.relative_to(SOURCE).as_posix()
        for pattern, allowed, instead in RULES:
            for m in re.finditer(pattern, text):
                if path.name not in allowed:
                    bad += 1
                    print("%s:%d: %s does not belong here, use %s" % (name, text.count("\n", 0, m.start()) + 1, m[0], instead))
        n = len(re.findall(r"\bsceGxm\w+\s*\(", text))
        if n:
            counts[name] = n
        if n > int(limits.get(name, 0)) and limits:
            bad += 1
            print("%s: %d direct sceGxm calls, only %s are allowed" % (name, n, limits.get(name, 0)))
    if "--update" in sys.argv and not bad:
        LIMITS.write_text("".join("%s %d\n" % x for x in sorted(counts.items())), newline="\n")
    elif not bad and any(counts.get(k, 0) < int(v) for k, v in limits.items()):
        print("fewer sceGxm calls than before, please run with --update")
    print("%d direct sceGxm calls in %d files, %d problems" % (sum(counts.values()), len(counts), bad))
    return bad > 0


if __name__ == "__main__":
    sys.exit(main())
