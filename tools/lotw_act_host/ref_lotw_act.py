"""Independent reference for tools/lotw_act_host - same question, plain Python.

    python tools/lotw_act_host/ref_lotw_act.py FILE.csv YYYYMMDD [CALL ...]

Prints the count of unique calls dated >= YYYYMMDD with at most 12 chars of
A-Z 0-9 /, and YES/NO per CALL with the same base-call rule as lotw_act.c.
"""
import re
import sys

path, cutoff = sys.argv[1], int(sys.argv[2])
ok = re.compile(r"^[A-Z0-9/]{1,12}$")
keep, too_long = set(), 0
for line in open(path, encoding="latin1"):
    parts = line.strip().split(",")
    if len(parts) < 2 or len(parts[1]) < 10:
        continue
    try:
        date = int(parts[1][:4] + parts[1][5:7] + parts[1][8:10])
    except ValueError:
        continue
    if date < cutoff:
        continue
    call = parts[0].upper()
    if not ok.match(call):
        too_long += 1
        continue
    keep.add(call)
print(f"unique={len(keep)} too_long={too_long}")


def contains(call):
    if call in keep:
        return True
    parts = [p for p in call.split("/") if any(c.isdigit() for c in p)]
    if not parts:
        return False
    base = max(parts, key=len)
    return base != call and base in keep


for c in sys.argv[3:]:
    print(c, "YES" if contains(c.upper()) else "NO")
