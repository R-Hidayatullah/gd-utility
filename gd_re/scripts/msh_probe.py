"""Walk the section list of a .msh and try to pin down the vertex layout.

MSH v3 is a TLV stream:  "MSH" ver | { u32 sectionId, u32 size, u8 payload[size] }*

Section ids seen in GraphicsMesh::Initialize:
   2 shader/material name   3 blob -> this+392    4 vertex data     5 index data
   6,7,8,9 further handlers 0xA bounding box (6 floats: min xyz, max xyz)

    python gd_re/scripts/msh_probe.py <file.msh>
"""

import struct
import sys


def sections(d):
    assert d[:3] == b"MSH", "not a MSH"
    ver = d[3]
    off = 4
    out = []
    while off + 8 <= len(d):
        sid, size = struct.unpack_from("<II", d, off)
        off += 8
        if off + size > len(d):
            out.append((sid, size, off, b"", True))
            break
        out.append((sid, size, off, d[off:off + size], False))
        off += size
    return ver, out


def main():
    d = open(sys.argv[1], "rb").read()
    ver, secs = sections(d)
    print("MSH v%d  %d bytes  %d sections" % (ver, len(d), len(secs)))

    bbox = None
    for sid, size, off, payload, trunc in secs:
        note = ""
        if sid == 0xA and size >= 24:
            f = struct.unpack_from("<6f", payload, 0)
            bbox = (f[:3], f[3:])
            note = "bbox min=(%.3f %.3f %.3f) max=(%.3f %.3f %.3f)" % f
        elif sid in (4, 5) and size >= 32:
            head = struct.unpack_from("<8I", payload, 0)
            note = "head=%s" % (head,)
        elif sid == 2:
            note = "name=%r" % payload[:64]
        print("  id=%-3d size=%-9d @0x%-8X %s%s" % (sid, size, off, note,
                                                    "  <TRUNCATED>" if trunc else ""))

    # ---- vertex layout ----
    vsec = next((s for s in secs if s[0] == 4), None)
    if not vsec or not bbox:
        return
    _, size, _, payload, _ = vsec
    head = struct.unpack_from("<8I", payload, 0)
    stride, count = head[1], head[2]
    print("\nsection 4: stride=%d count=%d  head=%s" % (stride, count, head))

    for hdrlen in (32, 36, 40, 28, 24):
        if hdrlen + count * stride == size:
            print("  vertex data starts at +%d  (%d + %d*%d == %d)"
                  % (hdrlen, hdrlen, count, stride, size))
            break
    else:
        print("  no header length fits; size-count*stride = %d" % (size - count * stride))
        hdrlen = size - count * stride

    (mn, mx) = bbox
    print("\n  probing which float triple inside the vertex is the position")
    for poff in range(0, stride - 11, 4):
        ok = 0
        for i in range(min(count, 400)):
            base = hdrlen + i * stride + poff
            x, y, z = struct.unpack_from("<3f", payload, base)
            if (mn[0] - 1e-3 <= x <= mx[0] + 1e-3 and
                    mn[1] - 1e-3 <= y <= mx[1] + 1e-3 and
                    mn[2] - 1e-3 <= z <= mx[2] + 1e-3):
                ok += 1
        n = min(count, 400)
        if ok > n * 0.9:
            print("    +%-3d  %d/%d inside bbox   <-- position" % (poff, ok, n))
        elif ok > n * 0.3:
            print("    +%-3d  %d/%d inside bbox" % (poff, ok, n))

    print("\n  first 3 vertices as floats:")
    for i in range(min(3, count)):
        base = hdrlen + i * stride
        vals = struct.unpack_from("<%df" % (stride // 4), payload, base)
        print("    " + " ".join("%8.3f" % v for v in vals))

    isec = next((s for s in secs if s[0] == 5), None)
    if isec:
        _, isize, _, ipayload, _ = isec
        ihead = struct.unpack_from("<8I", ipayload, 0)
        print("\nsection 5 (indices): size=%d head=%s" % (isize, ihead))
        for hl in (8, 12, 16, 20, 24, 28, 32):
            rem = isize - hl
            if rem % 2 == 0:
                idx = struct.unpack_from("<12H", ipayload, hl)
                print("    if header=%d -> %d u16 indices, first: %s" % (hl, rem // 2, idx))
                break


main()
