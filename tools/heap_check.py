#!/usr/bin/env python3
"""Internal-RAM health check: static use from the map, runtime heap on bench1.

  python tools/heap_check.py static            # compare the map with the baseline
  python tools/heap_check.py static --save     # accept the current map as baseline
  python tools/heap_check.py run --host IP [--capture FILE]

"run" holds each receive-only feature alone and reads the internal heap. It never
keys the radio. With firmware that has {"action":"heap"} the low-water mark is per
feature. Without it, only the capture's 60 s HEAP lines are used (--capture).
"""
import argparse, collections, json, pathlib, re, sys, time, urllib.request

ROOT = pathlib.Path(__file__).resolve().parents[1]
MAP = ROOT / "build" / "qmx_panadapter.map"
BASE = ROOT / "tools" / "heap_baseline.json"
RISK_KB = 16  # main/util/status.c prints "crash risk" below this


def static_use():
    text = MAP.read_text(errors="replace")
    text = text[text.find("Linker script and memory map"):]
    pat = re.compile(r"^ (\.\S+|COMMON)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)$", re.M)
    total, objs = collections.Counter(), collections.Counter()
    for m in pat.finditer(text):
        sec, addr, size, obj = m[1], int(m[2], 16), int(m[3], 16), m[4]
        if not (0x4FF00000 <= addr < 0x4FFC0000) or not size:
            continue
        kind = "bss" if re.search("bss|COMMON", sec) else "data" if "data" in sec else None
        if kind is None:
            continue
        total[kind] += size
        member = re.search(r"\((.*?)\)", obj)
        if "libmain.a" in obj and member:
            objs[member[1]] += size
    return {"bss": total["bss"], "data": total["data"], "objects": dict(objs)}


def cmd_static(save):
    now = static_use()
    if save:
        BASE.write_text(json.dumps(now, indent=1, sort_keys=True) + "\n")
        print("baseline saved:", BASE)
        return 0
    old = json.loads(BASE.read_text())
    for k in ("bss", "data"):
        print(f"{k:5} {now[k]:7d} B  ({now[k] - old[k]:+d})")
    names = set(now["objects"]) | set(old["objects"])
    diff = sorted(((now["objects"].get(n, 0) - old["objects"].get(n, 0), n) for n in names), reverse=True)
    for d, n in diff:
        if abs(d) >= 256:
            print(f"  {d:+6d}  {n}")
    return 0


def post(host, body):
    req = urllib.request.Request(f"http://{host}/api/cmd", json.dumps(body).encode(),
                                 {"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=15) as r:
        return r.read().decode(errors="replace")


def status(host):
    with urllib.request.urlopen(f"http://{host}/api/status", timeout=15) as r:
        return json.loads(r.read().decode(errors="replace"))


def heap(host, mark=False):
    try:
        j = json.loads(post(host, {"action": "heap", "mark": mark}))
        return j if "min" in j else None
    except (ValueError, OSError):
        return None


def capture_lines(path, offset):
    with open(path, "rb") as f:
        f.seek(offset)
        t = f.read().decode("latin1")
    return [(int(a), int(b)) for a, b in re.findall(r"HEAP: int free=(\d+)KB \(min=(\d+)KB", t)]


def screen(name):
    return [{"action": "set_screen", "screen": name}]


STEPS = [  # name, start actions, stop actions
    ("panadapter", screen("pan"), []),
    ("ft8", screen("ft8"), []),
    ("wspr", screen("wspr"), []),
    ("cw", screen("cw"), []),
    ("rtty", screen("rtty"), []),
    ("psk31", screen("psk31"), []),
    ("olivia", screen("olivia"), []),
    ("sstv", screen("sstv"), []),
    ("wefax", screen("wefax"), []),
    ("navtex", screen("navtex"), []),
    ("recorder", screen("pan") + [{"action": "rx_rec", "on": True}], [{"action": "rx_rec", "on": False}]),
    ("places", screen("pan") + [{"action": "places_preload", "grid": "JO65"}], []),
    ("panadapter-end", screen("pan"), []),
]


def cmd_run(host, capture, hold, only):
    st = status(host)
    print("firmware", st["update"]["running"], "screen", st.get("screen"), "freq", st.get("freq_hz"))
    exact = heap(host) is not None
    if not exact and not capture:
        sys.exit("this firmware has no heap action: give --capture")
    print("per-feature low-water" if exact else f"60 s samples from the capture, {hold} s per feature")
    print(f"{'feature':16}{'free min':>9}{'median':>8}{'low-water':>11}  (KB)")
    worst = 999
    try:
        for name, start, stop in STEPS:
            if only and name not in only:
                continue
            if name == "wspr":
                with urllib.request.urlopen(f"http://{host}/api/wspr", timeout=15) as r:
                    if json.loads(r.read().decode(errors="replace")).get("wspr_tx_en"):
                        print("wspr            skipped: WSPR TX is on")
                        continue
            offset = pathlib.Path(capture).stat().st_size if capture else 0
            if exact:
                heap(host, mark=True)
            replies = [post(host, a) for a in start]
            free, t0 = [], time.time()
            while time.time() - t0 < hold:
                time.sleep(5)
                h = heap(host) if exact else None
                if h:
                    free.append(h["free"] // 1024)
            low = heap(host)["min"] // 1024 if exact else None
            lines = capture_lines(capture, offset) if capture else []
            if not exact:
                free = [f for f, _ in lines]
                low = min((m for _, m in lines), default=None)
            for a in stop:
                post(host, a)
            if not free:
                print(f"{name:16}  no reading", replies)
                continue
            free.sort()
            worst = min(worst, low)
            print(f"{name:16}{free[0]:9d}{free[len(free) // 2]:8d}{low:11d}"
                  + ("  <-- below the risk line" if low < RISK_KB else ""), flush=True)
    finally:
        for _, _, stop in STEPS:
            for a in stop:
                post(host, a)
        was = st.get("screen")
        if was:
            # "rtty" is one page with variants: ask for the variant that was up.
            was = (st.get("rtty_var") or was) if was == "rtty" else was
            post(host, screen("pan" if was == "panadapter" else was)[0])
        if st.get("freq_hz"):
            # Some mode pages retune on entry; the run of 12-15 left 60 m behind.
            time.sleep(3)
            post(host, {"action": "set_freq", "hz": st["freq_hz"]})
    return 1 if worst < RISK_KB else 0


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("mode", choices=["static", "run"])
    p.add_argument("--save", action="store_true")
    p.add_argument("--host")
    p.add_argument("--capture")
    p.add_argument("--hold", type=int, default=150)
    p.add_argument("--only", nargs="*")
    a = p.parse_args()
    if a.mode == "static":
        sys.exit(cmd_static(a.save))
    if not a.host:
        p.error("run needs --host")
    sys.exit(cmd_run(a.host, a.capture, a.hold, a.only))
