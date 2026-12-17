#!/usr/bin/env python3
"""Generate main/util/geo_coords.c from tools/geo_coords_source.csv.

The CSV is Uwe DL8UG's own raw dataset (prefix,lat,lon,dxcc,iso3,name). He sent
it 2026-09-18 to replace the earlier ~4,100-prefix table:

    "There are regional peculiarities. In some cases, callsigns are distributed
     by region within a country. For example, China isn't just China... you can
     now resolve it even more finely by region based on the callsign, even
     though the DXCC is the same."

⛔ THE SOURCE CSV IS COMMITTED ALONGSIDE THIS SCRIPT, DELIBERATELY. The previous
table's own header pointed at a `tools/gen_geo_coords.py` that was never
committed and a source file that lived on one machine - so 4,100 hand-verified
rows were, in practice, unreproducible. A generated file whose generator is
missing is a hand-maintained file that nobody dares hand-maintain.

Encoding notes, all measured rather than assumed:

  * 18,356 of the 18,365 prefixes carry a coordinate that differs from what
    their parent prefix would give, so there is nothing to prune. The size IS
    the resolution; it cannot be had cheaper.
  * lat/lon are stored as int16 hundredths of a degree. Range fits (+-9000 /
    +-18000) and 0.01 deg is ~1.1 km - far finer than a country centroid and
    finer than the 70-150 km a Maidenhead square gives.
  * name/iso3/dxcc are deduplicated into a 340-entry entity table and indexed
    by uint16, because 18,365 copies of "European Russia" would cost more than
    the coordinates do.
  * The array is sorted by prefix and a first-character index is emitted, so a
    lookup scans one bucket (~500 rows) instead of all 18,365. The old table
    was a linear scan of 4,169; keeping that shape at 4x the size would have
    put the cost on every spot drawn.
"""
import csv, io, os, re, sys, collections

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC  = os.path.join(ROOT, "tools", "geo_coords_source.csv")
# Tables only. The lookup code is hand-written in geo_coords.c, which includes
# this file. Until 2026-12-06 the script wrote geo_coords.c itself while the
# lookup had been appended by hand, so a re-run would have deleted the lookup.
OUT  = os.path.join(ROOT, "main", "util", "geo_coords_data.inc")

# ---- corrections to the CSV, kept here so the CSV stays Uwe's raw data -----
#
# Issue #36 (Dan AD8LV) made this table win over dxcc.c whenever it matches a
# longer prefix. That exposed two kinds of bad rows, found by resolving every
# CSV prefix through both tables (tools/dxcc_host/compare_tables.c).
#
# 1. NAMES ROTATED. The dxcc numbers and coordinates are right; the names are
#    shifted one entity along. T32 (Kiritimati, 1.8 N 157 W) said "Somalia",
#    6O/T5 (Mogadishu) said "Banaba I.", T33 (Banaba) said "E. Kiribati".
NAME_FIX = {
    "6O":  ("Somalia", "SOM", "232"),
    "T5":  ("Somalia", "SOM", "232"),
    "T32": ("E. Kiribati (Line Is.)", "KIR", "48"),
    "T33": ("Banaba I. (Ocean I.)", "KIR", "490"),
}

# 2. SINGLE STATIONS STORED AS PREFIXES. cty.dat lists some stations by full
#    call ("=KO4V" - a 2x1 call in Hawaii). As a prefix, "KO4V" sent every
#    KO4V* station in Tennessee to Hawaii, "G4X" put G4X* in Scotland and
#    "IW0U" put IW0U* (Lazio) in Sardinia. These rows match the WHOLE call only.
#    In the US blocks (K, N, W, AA-AL) a prefix is 1-2 letters and an optional
#    digit, so anything longer there is a station - except Kure I. (xH7K).
#    Outside the US the rows are listed by hand: there, letters after the digit
#    are often real regions (RA9X Komi, LU1Z Antarctica, BV9P Pratas).
US_BLOCK = re.compile(r"^([KNW]|A[A-L])")
US_PREFIX = re.compile(r"^[A-Z]{1,2}[0-9]?$")
US_KURE = re.compile(r"^[AKNW]H7K$")
EXACT_CALLS = {"G1R", "G4X", "M3I", "MM8A", "II0D", "IP0A", "IR0A", "IW0U",
               "JR6R", "XR9N"}

def is_exact(p):
    if "/" in p:
        return True     # a portable call; lookup() never sees a '/' anyway
    if p in EXACT_CALLS:
        return True
    return bool(US_BLOCK.match(p)) and not US_PREFIX.match(p) and not US_KURE.match(p)

def main():
    rows = list(csv.DictReader(io.open(SRC, encoding="utf-8")))
    if not rows:
        sys.exit("gen_geo_coords: %s is empty" % SRC)
    for r in rows:
        fix = NAME_FIX.get(r["prefix"].upper())
        if fix:
            r["name"], r["iso3"], r["dxcc"] = fix

    ents, ent_idx = [], {}
    for r in rows:
        key = (r["name"], r["iso3"], r["dxcc"])
        if key not in ent_idx:
            ent_idx[key] = len(ents)
            ents.append(key)

    recs = []
    for r in rows:
        la = int(round(float(r["lat"]) * 100.0))
        lo = int(round(float(r["lon"]) * 100.0))
        assert -9000 <= la <= 9000 and -18000 <= lo <= 18000, r
        p = r["prefix"].upper()
        recs.append((p, la, lo, ent_idx[(r["name"], r["iso3"], r["dxcc"])], 1 if is_exact(p) else 0))
    recs.sort(key=lambda x: x[0])

    # first-character buckets, so a lookup never scans the whole table
    firsts = sorted({r[0][0] for r in recs})
    bucket = collections.OrderedDict()
    short_recs = [r for r in recs if len(r[0]) <= 4]
    for i, r in enumerate(short_recs):
        bucket.setdefault(r[0][0], [i, i])[1] = i
    firsts = sorted(bucket)

    w = io.open(OUT, "w", encoding="utf-8", newline="\n")
    W = w.write
    W("// GENERATED BY tools/gen_geo_coords.py - DO NOT HAND-EDIT.\n")
    W("// Source: tools/geo_coords_source.csv (Uwe DL8UG, 2026-09-18),\n")
    W("// plus the corrections listed in the script. Included by geo_coords.c.\n")
    W("// Re-run the script after replacing the CSV; both are committed so the\n")
    W("// table is reproducible, which the previous one was not.\n")
    W("//\n")
    W("// %d prefixes (%d whole-call rows), %d entities. Coordinates are hundredths\n"
      "// of a degree.\n" % (len(recs), sum(r[4] for r in recs), len(ents)))
    W("\ntypedef struct { const char *name; const char *iso3; uint16_t dxcc; } geo_entity_t;\n")
    W("static const geo_entity_t ENTITIES[] = {\n")
    for nm, iso, dx in ents:
        W('    {"%s", %s, %s},\n' % (nm.replace('"', '\\"'),
                                     ('"%s"' % iso) if iso else "NULL",
                                     dx if dx else "0"))
    W("};\n\n")
    # Layout (T244, 2026-12-17): a row of <= 4 characters keeps its prefix INLINE
    # (char p[4], zero padded, no NUL): 10 bytes a row instead of a 12-byte row
    # plus a pointed-to string, -175 KB of flash for the same data. The few rows
    # with a longer string (5+ characters: whole-call rows and odd prefixes) sit
    # in PREFIX_LONG, which keeps the pointer. Both tables stay sorted by prefix.
    short = [r for r in recs if len(r[0]) <= 4]
    longr = [r for r in recs if len(r[0]) > 4]
    assert len({r[0] for r in recs}) == len(recs), "duplicate prefix string"
    assert all(e < 0x8000 for _, _, _, e, _ in recs)
    W("// ent_x: bit 15 = exact (a single station, matches the whole call only, see\n")
    W("// the script), bits 0-14 = index into ENTITIES.\n")
    W("typedef struct { int16_t lat_c; int16_t lon_c; uint16_t ent_x; char p[4]; } prefix_coord_t;\n")
    W("static const prefix_coord_t PREFIX_COORDS[] = {\n")
    for p, la, lo, e, x in short:
        W('    {%d,%d,%d,"%s"},\n' % (la, lo, e | (0x8000 if x else 0), p))
    W("};\n")
    W("#define N_PREFIX_COORDS ((int)(sizeof(PREFIX_COORDS)/sizeof(PREFIX_COORDS[0])))\n\n")
    W("typedef struct { const char *prefix; int16_t lat_c; int16_t lon_c; uint16_t ent_x; } prefix_long_t;\n")
    W("static const prefix_long_t PREFIX_LONG[] = {\n")
    for p, la, lo, e, x in longr:
        W('    {"%s",%d,%d,%d},\n' % (p, la, lo, e | (0x8000 if x else 0)))
    W("};\n")
    W("#define N_PREFIX_LONG ((int)(sizeof(PREFIX_LONG)/sizeof(PREFIX_LONG[0])))\n\n")
    W("// First character -> [lo,hi] slice of PREFIX_COORDS, so a lookup scans one\n")
    W("// bucket instead of all %d rows.\n" % len(recs))
    W("typedef struct { char c; uint16_t lo, hi; } bucket_t;\n")
    W("static const bucket_t BUCKETS[] = {\n")
    for c in firsts:
        lo, hi = bucket[c]
        W("    {'%s',%d,%d},\n" % (c if c != "'" else "\'", lo, hi))
    W("};\n")
    W("#define N_BUCKETS ((int)(sizeof(BUCKETS)/sizeof(BUCKETS[0])))\n")
    w.close()
    print("gen_geo_coords: %d prefixes, %d entities -> %s" % (len(recs), len(ents), OUT))

if __name__ == "__main__":
    main()
