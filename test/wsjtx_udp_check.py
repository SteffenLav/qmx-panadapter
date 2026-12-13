"""Parse the harness output as a WSJT-X server would, field by field."""
import struct, sys

data = sys.stdin.buffer.read()
pos = 0
SPEC = {0: "I s s", 1: "Q s s s s ? ? ? I I s s s ? s ? B I I s s",
        2: "? I i d I s s ? ?", 12: "s"}
seen = []
while pos < len(data):
    n = struct.unpack_from(">H", data, pos)[0]
    d = data[pos + 2:pos + 2 + n]
    pos += 2 + n
    p = 0

    def get(f):
        global p
        if f == "s":
            ln = get("I")
            v = d[p:p + ln].decode()
            p += ln
            return v
        v = struct.unpack_from(">" + f, d, p)[0]
        p += struct.calcsize(">" + f)
        return v

    assert get("I") == 0xadbccbda and get("I") == 2
    kind = get("I")
    assert get("s") == "QMX-Panadapter"
    fields = [get(f) for f in SPEC[kind].split()]
    assert p == len(d), (kind, p, len(d))
    seen.append(kind)
    print(kind, fields)
assert seen == [0, 1, 2, 12], seen
print("OK")
