"""Dump the RDEF (resource definition) and ISGN (input signature) chunks of a
DXBC blob, so we know what constant buffers and vertex inputs a game shader
expects before feeding it to D3D11.

    python gd_re/scripts/dxbc_rdef.py <file.dxbc>
"""

import struct
import sys


def chunks(b):
    n = struct.unpack_from("<I", b, 28)[0]
    offs = struct.unpack_from("<%dI" % n, b, 32)
    out = {}
    for o in offs:
        tag = b[o:o + 4].decode("latin-1")
        size = struct.unpack_from("<I", b, o + 4)[0]
        out[tag] = (o + 8, size)
    return out


def cstr(b, off):
    e = b.index(b"\0", off)
    return b[off:e].decode("latin-1")


def dump_rdef(b, off):
    # version and program type share one word, so the header is 7 dwords
    cbCount, cbOff, resCount, resOff, verType, flags, creatorOff = \
        struct.unpack_from("<7I", b, off)
    kind = {0xFFFE: "vs", 0xFFFF: "ps", 0x4753: "gs",
            0x4853: "hs", 0x4453: "ds", 0x4353: "cs"}.get(verType >> 16, "?")
    print("  RDEF: %s_%d_%d  %d cbuffers, %d bound resources, creator=%r"
          % (kind, (verType >> 8) & 0xFF, verType & 0xFF,
             cbCount, resCount, cstr(b, off + creatorOff)))

    for i in range(cbCount):
        nameOff, varCount, varOff, size, cbFlags, cbType = \
            struct.unpack_from("<6I", b, off + cbOff + i * 24)
        print("   cbuffer %r  size=%d bytes  %d variables"
              % (cstr(b, off + nameOff), size, varCount))
        for v in range(varCount):
            vNameOff, vStart, vSize, vFlags, vTypeOff, vDefOff = \
                struct.unpack_from("<6I", b, off + varOff + v * 40)
            print("      +%-4d %-5d %s" % (vStart, vSize, cstr(b, off + vNameOff)))

    for i in range(resCount):
        rNameOff, rType, rRetType, rDim, rSamples, rBind, rBindCount, rFlags = \
            struct.unpack_from("<8I", b, off + resOff + i * 32)
        kind = {0: "cbuffer", 1: "tbuffer", 2: "texture", 3: "sampler",
                4: "uav", 5: "structured"}.get(rType, "type%d" % rType)
        print("   bound %-8s slot=%-2d %s" % (kind, rBind, cstr(b, off + rNameOff)))


def dump_sig(b, off, label):
    count, _ = struct.unpack_from("<2I", b, off)
    print("  %s: %d elements" % (label, count))
    for i in range(count):
        nameOff, semIndex, sysValue, compType, reg, mask, rwMask, _pad = \
            struct.unpack_from("<7IB", b, off + 8 + i * 24)[:8]
        ct = {1: "uint", 2: "int", 3: "float"}.get(compType, str(compType))
        print("     reg%-2d %-14s idx=%d mask=0x%X %s"
              % (reg, cstr(b, off + nameOff), semIndex, mask, ct))


def main():
    b = open(sys.argv[1], "rb").read()
    print("%s  %d bytes" % (sys.argv[1], len(b)))
    ch = chunks(b)
    print("chunks:", list(ch))
    if "RDEF" in ch:
        dump_rdef(b, ch["RDEF"][0])
    if "ISGN" in ch:
        dump_sig(b, ch["ISGN"][0], "ISGN (inputs)")
    if "OSGN" in ch:
        dump_sig(b, ch["OSGN"][0], "OSGN (outputs)")


main()
