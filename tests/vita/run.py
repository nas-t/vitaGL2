#!/usr/bin/env python3
"""Runs the tests on a real Vita and compares the original vitaGL with vitaGL2.

  run.py original|vitagl2 ...   installs and runs these versions, results in build/vita/<version>
  run.py vitagl2-2x vitagl2-4x  the same with multisampling, only the checks count
  run.py --only NAME,NAME original|vitagl2 ...   only these scenes, no comparison
  run.py --bench original|vitagl2 ...   only the speed; name both several times, single starts differ
  run.py --compare              only compares the last results
  run.py --accept               makes the last pictures of vitaGL2 the expected ones

The app runs under VitaDbg, which restarts the GPU if a test hangs it. Needed: VitaDbg's agent and vitacompanion running
on the Vita and these variables: VITA_HOST (address), VITADBG (folder of VitaDbg, branch gpu-debugging), VITASDK (an SDK
with GDB) and VITA_SHADERC_SOURCE (folder of vita-shaderc, its hardware-tests/run.py talks to the Vita). The comparison
needs Pillow. Build with build.py first.
"""
import os
import re
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE.parent.parent / "build" / "vita"
EXPECTED = HERE / "expected"
APP, FOLDER, SIZE = "VGL2TESTS", "ux0:/data/vgl2test", (480, 272)
TIME = 300  # seconds without the end of the tests


def measure(name, bench, only=""):
    """Returns True if all tests came to their end."""
    sys.path[:0] = [str(Path(os.environ["VITA_SHADERC_SOURCE"]) / "hardware-tests"), str(Path(os.environ["VITADBG"]) / "tools")]
    import run as vita
    import vdb_app
    import vdb_client
    from vpk import Vpk
    vita.APP = APP
    if os.path.exists(vita.LOCK):
        sys.exit("Not started, an earlier run stopped: " + open(vita.LOCK).read())
    if not vdb_app.is_open(vita.HOST, vdb_client.PORT):
        sys.exit("The agent of VitaDbg is not running")
    known = vita.crashes()
    vita.command("screen on")
    vita.command("quit " + APP)
    time.sleep(1)
    version, _, multisample = name.partition("-")
    with Vpk(str(OUT / f"{version}.vpk")) as v, vdb_client.Client(vita.HOST, vdb_app.pairing_code(vita.HOST, None)) as c:
        c.install(v, True)
    time.sleep(2)
    with vita.connect() as f:
        if "vgl2test" not in vita.names(f, "ux0:/data"):
            f.mkd("/" + FOLDER)
        for n in vita.names(f, FOLDER):
            f.delete(f"/{FOLDER}/{n}")
    vita.write(FOLDER + "/wait", b"")
    if multisample:
        vita.write(FOLDER + "/msaa" + multisample[0], b"")
    if only:
        vita.write(FOLDER + "/only", f" {only.replace(',', ' ')} ".encode())
    folder = OUT / name
    folder.mkdir(exist_ok=True)
    if bench:
        vita.write(FOLDER + "/bench", b"")
    elif not only:
        for old in folder.glob("*.raw"):
            old.unlink()

    def log():
        return (vita.read(FOLDER + "/log.txt") or b"").decode("ascii", "backslashreplace")

    vita.command("launch " + APP)
    guard, text = None, ""
    try:
        for _ in range(30):
            time.sleep(0.5)
            if "ready" in log():
                break
        else:
            sys.exit("The app does not start")
        guard = vita.Guard()
        vita.delete(FOLDER + "/wait")
        start = time.time()
        while time.time() - start < TIME and "\ndone:" not in text:
            time.sleep(1.5)
            if "CRASH:" in guard.text() or not guard.alive():
                time.sleep(8)
                print("CRASH\n" + guard.text()[-4000:])
                break
            text = log()
        text = log()
        with vita.connect() as f:
            for n in vita.names(f, FOLDER):
                if n.endswith(".raw"):
                    with open(folder / n, "wb") as out:
                        f.retrbinary(f"RETR /{FOLDER}/{n}", out.write)
        vita.command("quit " + APP)
    except OSError as e:
        sys.exit(vita.stop(f"no connection ({e})"))
    finally:
        if guard:
            guard.end()
    if bench:
        return text
    (folder / "log.txt").write_text(text)
    if vita.crashes() - known:
        print("new crash files:", vita.crashes() - known)
    print(f"--- {name}\n{text}")
    return "\ndone:" in text


def picture(path):
    from PIL import Image
    im = Image.frombytes("RGBA", SIZE, path.read_bytes()) if path.suffix == ".raw" else Image.open(path)
    im = im.convert("RGB")
    return im.transpose(Image.FLIP_TOP_BOTTOM) if path.suffix == ".raw" else im


def difference(a, b):
    """Pixels that differ by more than 2 in a channel."""
    from PIL import ImageChops
    return sum(max(p) > 2 for p in ImageChops.difference(a, b).getdata())


def compare():
    """Returns the number of pictures of vitaGL2 that are not as expected."""
    from PIL import Image
    bad = 0
    for new in sorted((OUT / "vitagl2").glob("*.raw")):
        n, line = picture(new), []
        n.save(new.with_suffix(".png"))
        for what, path in (("original", OUT / "original" / new.name), ("expected", EXPECTED / (new.stem + ".png"))):
            if not path.exists():
                line.append(f"no {what} picture")
                continue
            o = picture(path)
            d = difference(n, o)
            line.append(f"{what}: " + (f"{d} pixels differ" if d else "same"))
            bad += bool(d) and what == "expected"
            if d:
                both = Image.new("RGB", (SIZE[0], SIZE[1] * 2 + 4), "white")
                both.paste(o, (0, 0))
                both.paste(n, (0, SIZE[1] + 4))
                both.save(OUT / f"{new.stem}-{what}-above-vitagl2.png")
        print(f"{new.stem:12}", ", ".join(line))
    logs = {n: (OUT / n / "log.txt").read_text() for n in ("original", "vitagl2") if (OUT / n / "log.txt").exists()}
    times = {n: dict(re.findall(r"^bench (\w+): (.*)$", t, re.M)) for n, t in logs.items()}
    for b in times.get("vitagl2", {}):
        print(f"{b:16}", " | ".join(f"{n}: {t.get(b)}" for n, t in times.items()))
    return bad


def speed(names):
    """Runs the measurements and shows the middle value of every start, in microseconds."""
    found = {}
    for name in names:
        text = measure(name, True)
        if "\ndone:" not in text:
            return 1
        for test, cpu, all_ in re.findall(r"^bench (\w+): cpu (\d+) all (\d+)", text, re.M):
            found.setdefault(test, {}).setdefault(name, []).append((int(cpu), int(all_)))
    for test, values in found.items():
        print(f"{test:16}", " | ".join(f"{n}: cpu {' '.join(str(c) for c, _ in v)}, all {' '.join(str(a) for _, a in v)}" for n, v in values.items()))
    return 0


def main(args):
    if args[:1] == ["--bench"] and args[1:] and not set(args[1:]) - {"original", "vitagl2"}:
        return speed(args[1:])
    if args[:1] == ["--only"] and args[2:] and not set(args[2:]) - {"original", "vitagl2"}:
        return 0 if all([measure(name, False, args[1]) for name in args[2:]]) else 1
    if args == ["--accept"]:
        EXPECTED.mkdir(exist_ok=True)
        for f in (OUT / "vitagl2").glob("*.raw"):
            picture(f).save(EXPECTED / (f.stem + ".png"), optimize=True)
        return 0
    if args != ["--compare"]:
        if not args or set(args) - {"original", "vitagl2", "vitagl2-2x", "vitagl2-4x"}:
            sys.exit(__doc__)
        for name in args:
            if not measure(name, False):
                return 1
    return 1 if compare() else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
