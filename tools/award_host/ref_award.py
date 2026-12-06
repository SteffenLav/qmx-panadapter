#!/usr/bin/env python3
"""Independent reference for award_idx.c - issue 25 (roster), slice 1.

    python tools/award_host/ref_award.py LOG.adi [build_award.exe]

Parses the ADIF with its own reader (not the C one) and counts entities from
records that carry a DXCC field. Then runs the C harness on the same file and
compares:
  * confirmed entities (Mixed, and per band) - both from the DXCC field, so
    they must agree EXACTLY; a difference is a parser defect.
  * prefix vs DXCC field: for every record with a DXCC field, which entity the
    callsign prefix gives. The disagreements are the cost of having no
    exact-call exceptions (cty.dat '=' entries) on the Tab5.
Unconfirmed LoTW records carry no DXCC field, so their entity is the prefix's
in both counts and they are not an independent check.
"""
import collections, json, re, subprocess, sys

SUB_GROUP = {291: "US", 6: "US", 110: "US", 1: "CA", 150: "AU", 339: "JA",
             54: "RU", 15: "RU", 318: "CN", 50: "MX", 230: "DE"}

TAG = re.compile(rb"<([A-Za-z0-9_]+)(?::(\d+)(?::[^>]*)?)?>")


def records(data):
    rec, pos = {}, 0
    while True:
        m = TAG.search(data, pos)
        if not m:
            return
        name = m.group(1).decode().upper()
        n = int(m.group(2) or 0)
        val = data[m.end():m.end() + n].decode("utf-8", "replace")
        pos = m.end() + n
        if name == "EOH":
            rec = {}
        elif name == "EOR":
            yield rec
            rec = {}
        elif m.group(2) is not None:
            rec[name] = val


def main():
    path = sys.argv[1]
    exe = sys.argv[2] if len(sys.argv) > 2 else "build_award.exe"
    data = open(path, "rb").read()
    cfm = collections.defaultdict(set)       # band -> dxcc set (confirmed, DXCC field)
    # Confirmed State/province per group: only a confirmed record's own STATE
    # counts (subdiv.h). Russia's two merged regions read as their new codes.
    sub_cfm = collections.defaultdict(set)
    with_dxcc, n = [], 0
    for r in records(data):
        n += 1
        dx = int(r.get("DXCC", "0") or 0)
        if not dx:
            continue
        with_dxcc.append((r.get("CALL", ""), dx))
        y = lambda k: r.get(k, "")[:1].upper() in ("Y", "V")
        if y("QSL_RCVD") or y("LOTW_QSL_RCVD"):
            b = r.get("BAND", "").lower()
            cfm[b].add(dx)
            cfm["*"].add(dx)
            g = SUB_GROUP.get(dx)
            st = r.get("STATE", "").strip().upper()
            if g and st:
                if g == "JA" and len(st) == 1:
                    st = "0" + st
                if g == "RU":
                    st = {"OB": "IR", "TM": "KK"}.get(st, st)
                sub_cfm[g].add(st)

    out = json.loads(subprocess.run([exe, path], capture_output=True, text=True, check=True).stdout)
    print("records: ref %d, C %d" % (n, out["records"]))
    print("confirmed entities Mixed: ref %d, C %d" % (len(cfm["*"]), out["mixed"]["confirmed"]))
    bad = 0
    for b, (w, c) in out["bands"].items():
        r = len(cfm.get(b.lower(), ()))
        flag = "" if r == c else "   <-- DIFFERS"
        bad += bool(flag)
        print("  %-6s confirmed ref %4d  C %4d%s" % (b, r, c, flag))
    if len(cfm["*"]) != out["mixed"]["confirmed"]:
        bad += 1
    for g, v in out["subdiv"].items():
        if not isinstance(v, list):
            continue
        r = len(sub_cfm.get(g, ()))
        flag = "" if r == v[1] else "   <-- DIFFERS"
        bad += bool(flag)
        print("  %-3s states confirmed ref %3d  C %3d of %d%s" % (g, r, v[1], v[2], flag))
    print("records with DXCC field: %d; prefix disagrees on %d (C harness count)"
          % (out["dxcc_field"], out["dxcc_disagree"]))
    print("RESULT:", "AGREE" if not bad and n == out["records"] else "DIFFER")
    # The disagreeing calls, for the record - which entities the prefix misses.
    calls = "\n".join(c for c, _ in with_dxcc)
    p = subprocess.run([exe, "--prefix"], input=calls, capture_output=True, text=True)
    if p.returncode == 0:
        got = p.stdout.split("\n")
        mis = collections.Counter()
        ex = {}
        for (call, dx), line in zip(with_dxcc, got):
            g = int(line or 0)
            if g != dx:
                mis[(dx, g)] += 1
                ex.setdefault((dx, g), call)
        print("prefix vs DXCC field, by (field, prefix):")
        for (dx, g), k in mis.most_common(40):
            print("  %4d -> %4d  x%-4d e.g. %s" % (dx, g, k, ex[(dx, g)]))


if __name__ == "__main__":
    main()
