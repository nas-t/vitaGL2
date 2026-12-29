#!/usr/bin/env python3
"""Checks that the layers of the library stay apart, see docs/architecture.md.

    python tests/layers.py    fails if a file does something that belongs to another layer
"""
import re
import sys
from pathlib import Path

SOURCE = Path(__file__).resolve().parent.parent / "source"

# The backend: only these files may call sceGxm
BACKEND = {"backend.h", "gxm.c", "gxm_utils.c", "gxm_utils.h", "splashscreen.c", "constant_blend.c"}

# What only some files may touch: the pattern, these files, and what the others use instead
RULES = [
    (r"\bsceGxm\w+\s*\(", BACKEND, "a function of backend.h"),
    (r"\bbackend_destroy_render_target\b", {"backend.h", "lifetime.c"}, "mark_rt_as_dirty"),
    (r"\bvglVertexProgramCacheInvalidate\b", {"gxm_utils.c", "gxm_utils.h", "lifetime.c", "splashscreen.c"}, "retire_program"),
    (r"\b(frame_\w*purge_\w+|purge_overflow|gc_mutex)\b", {"lifetime.c", "lifetime.h"}, "mark_as_dirty and mark_rt_as_dirty"),
    (r"\bvgl_framecount\s*-", {"lifetime.c", "lifetime.h", "gxm.c", "gpu_utils.c"}, "gpu_may_use"),
]


def without_comments(text):
    return re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"', lambda m: "\n" * m[0].count("\n"), text, flags=re.S)


def main():
    bad = files = 0
    for path in sorted(SOURCE.rglob("*.[ch]")):
        files += 1
        text = without_comments(path.read_text(encoding="utf-8", errors="replace"))
        for pattern, allowed, instead in RULES:
            for m in re.finditer(pattern, text):
                if path.name not in allowed:
                    bad += 1
                    print("%s:%d: %s does not belong here, use %s" % (path.relative_to(SOURCE).as_posix(), text.count("\n", 0, m.start()) + 1, m[0], instead))
    print("%d files, %d problems" % (files, bad))
    return bad > 0


if __name__ == "__main__":
    sys.exit(main())
