"""FT4 gap: the board's own FT4 decodes vs jt9 -5 on the same slot audio.

    python tools/wsjtx_port/ft4_gap.py scratchpad/slots_ft4_20261122
    python tools/wsjtx_port/ft4_gap.py <dir> --host <ft4_base.exe>

--host scores the host build of the board's own FT4 decoder instead of the
board's .txt (test/ft8_osd_proto_harness.c, -DPROTO=FTX_PROTOCOL_FT4
-DNPASS=1 -DOSD_OFF -DMAXC=140). The .txt is rebuilt from /api/decodes, a
per-STATION list with a 1 s age, so it can lose late or same-station decodes;
the host decode of the same WAV cannot. Both are printed with their agreement.

Input is a directory written by tools/js8_corpus.py with the board on FT4:
<slot>.wav (the decoder's own 12 kHz slot buffer) and <slot>.txt (what the
board decoded for that slot). jt9 (WS 3.2.1, -5 -d 3) is the referee; its
output is cached beside each WAV as <wav>.ws321ft4d3.txt.

WHY: the FT8 piece pass gained because the base decoder found 55 % of jt9 on
busy 20 m. Nobody had measured that ratio for FT4. This gap is the ceiling on
what an FT4 port of the WSJT-X decoder could add - measure it before porting.

Matching folds hashed calls (<...> vs <CALL>) to one token, as gap_analysis.py
does. Plain jt9 decodes only; AP decodes (aN) are counted apart.
"""

import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
JT9 = os.path.join(ROOT, "scratchpad", "ws-3.2.1-win", "bin_x", "bin", "jt9.exe")
WD = os.path.join(ROOT, "scratchpad", "jt9wd4")
LINE = re.compile(r"^\s*\d{6}\s+(-?\d+)\s+-?[\d.]+\s+\d+\s+[~+]\s+(.*?)\s*$")


def fold(t):
    return re.sub(r"<[^>]*>", "<H>", " ".join(t.upper().split()))


def jt9(wav):
    cache = wav + ".ws321ft4d3.txt"
    if os.path.exists(cache):
        out = open(cache, encoding="utf-8").read()
    else:
        os.makedirs(WD, exist_ok=True)
        out = subprocess.run([JT9, "-5", "-d", "3", os.path.abspath(wav)], cwd=WD,
                             capture_output=True, text=True).stdout
        if "<DecodeFinished>" not in out:
            return None
        open(cache, "w", encoding="utf-8").write(out)
    plain, ap = {}, set()
    for l in out.splitlines():
        m = LINE.match(l)
        if not m:
            continue
        txt = m[2]
        a = re.search(r"(\s+\?)?\s+a\d\s*$", txt)
        if a:
            ap.add(fold(txt[:a.start()]))
        else:
            plain[fold(txt)] = int(m[1])
    return plain, ap


def board(txt):
    s = set()
    for l in open(txt, encoding="utf-8", errors="replace"):
        if l.startswith("#"):
            continue
        m = LINE.match(l)
        if m:
            s.add(fold(m[2]))
    return s


def host(exe, wav):
    out = subprocess.run([exe, wav, os.devnull], capture_output=True, text=True).stdout
    return {fold(l.split("	", 2)[2]) for l in out.splitlines() if l.startswith("MSG	")}


def main():
    d = sys.argv[1]
    exe = os.path.abspath(sys.argv[sys.argv.index("--host") + 1]) if "--host" in sys.argv else None
    agree = only_b = only_h = 0
    wavs = sorted(f for f in os.listdir(d) if f.endswith(".wav"))
    n = nj = nb = conf = unconf = ap = 0
    miss_snr = []
    for w in wavs:
        t = os.path.join(d, w[:-4] + ".txt")
        if not os.path.exists(t):
            continue
        r = jt9(os.path.join(d, w))
        if r is None:
            continue
        plain, aps = r
        b = board(t)
        if exe:
            h = host(exe, os.path.join(d, w))
            agree += len(b & h); only_b += len(b - h); only_h += len(h - b)
            b = h
        n += 1
        nj += len(plain)
        nb += len(b)
        conf += len(b & plain.keys())
        unconf += len(b - plain.keys() - aps)
        ap += len(aps)
        miss_snr += [plain[k] for k in plain.keys() - b]
    if not n:
        print("no slots scored"); return
    print(f"slots {n}; jt9 plain {nj} ({nj/n:.2f}/slot), jt9 AP {ap}")
    if exe:
        print(f"board .txt vs host: both {agree}, board only {only_b}, host only {only_h}")
    print(f"{'host' if exe else 'board'} {nb}: confirmed {conf}, not found by jt9 {unconf}")
    if nj:
        print(f"board finds {100*conf/nj:.1f} % of jt9 plain; jt9 has {nj-conf} the board missed"
              f" (+{100*(nj-conf)/max(conf,1):.1f} % over the board's confirmed)")
    if miss_snr:
        miss_snr.sort()
        print(f"missed SNR p10/p50/p90: {miss_snr[len(miss_snr)//10]}/"
              f"{miss_snr[len(miss_snr)//2]}/{miss_snr[9*len(miss_snr)//10]} dB")


if __name__ == "__main__":
    main()
