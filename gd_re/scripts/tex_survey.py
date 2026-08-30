"""Survey the DDS pixel formats hiding inside Grim Dawn .tex files.

TEX v2 is a 12 byte wrapper:  "TEX" ver | u32 mipBias | u32 payloadSize | DDS...

    python gd_re/scripts/tex_survey.py "C:/GOG Games/Grim Dawn/resources"
"""

import collections
import glob
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from arc_extract_test import lz4_block_decompress  # noqa: E402

DDPF_ALPHAPIXELS = 0x1
DDPF_FOURCC = 0x4
DDPF_RGB = 0x40
DDPF_LUMINANCE = 0x20000


def entries(d):
    _, _, nfiles, nchunks, chunksz, namesz, toc = struct.unpack_from("<4sIIIIII", d, 0)
    name_off = toc + chunksz
    entry_off = name_off + namesz
    names = d[name_off:name_off + namesz]
    for i in range(nfiles):
        e = struct.unpack_from("<11I", d, entry_off + i * 44)
        if e[0] & 1:
            yield e, names[e[10]:e[10] + e[9]].decode("latin-1"), toc


def extract(d, e, chunk_off):
    (_, foff, _, dsize, _, _, _, nchunk, cidx, _, _) = e
    if nchunk == 0:
        return d[foff:foff + dsize]
    parts = []
    for c in range(nchunk):
        co, ccs, cds = struct.unpack_from("<3I", d, chunk_off + (cidx + c) * 12)
        blob = d[co:co + ccs]
        parts.append(blob if ccs == cds else lz4_block_decompress(blob, cds))
    return b"".join(parts)


def describe(tex):
    if len(tex) < 12 or tex[:3] != b"TEX":
        return "not TEX", None
    ver = tex[3]
    mipbias, paysize = struct.unpack_from("<II", tex, 4)
    dds = tex[12:]
    # Crate writes "DDSR" where a normal DDS has "DDS "; everything after the
    # magic is a standard 124 byte DDS header.
    if dds[:3] != b"DDS":
        return f"TEXv{ver} payload={dds[:4]!r}", None

    (size, flags, height, width, pitch, depth, mips) = struct.unpack_from("<7I", dds, 4)
    pf_off = 4 + 72
    pf_size, pf_flags, fourcc, rgbbits, rmask, gmask, bmask, amask = \
        struct.unpack_from("<3I5I", dds, pf_off)
    cc = struct.pack("<I", fourcc).decode("latin-1") if pf_flags & DDPF_FOURCC else ""

    if pf_flags & DDPF_FOURCC:
        kind = cc.strip()
    elif pf_flags & DDPF_RGB:
        kind = f"RGB{rgbbits}" + ("A" if pf_flags & DDPF_ALPHAPIXELS else "")
    elif pf_flags & DDPF_LUMINANCE:
        kind = f"L{rgbbits}"
    else:
        kind = f"pfflags=0x{pf_flags:X} bits={rgbbits}"
    return kind, (width, height, mips, rmask, gmask, bmask, amask, pf_flags, rgbbits)


def main():
    root = sys.argv[1]
    kinds = collections.Counter()
    masks = collections.Counter()
    dims = collections.Counter()
    vers = collections.Counter()
    examples = {}

    for path in sorted(glob.glob(os.path.join(root, "*.arc"))):
        d = open(path, "rb").read()
        for e, name, chunk_off in entries(d):
            if not name.lower().endswith(".tex"):
                continue
            tex = extract(d, e, chunk_off)
            if len(tex) >= 4:
                vers[tex[3] if tex[:3] == b"TEX" else -1] += 1
            kind, info = describe(tex)
            kinds[kind] += 1
            if info:
                w, h, m, rm, gm, bm, am, pf, bits = info
                masks[(kind, f"R{rm:08X} G{gm:08X} B{bm:08X} A{am:08X}", bits)] += 1
                dims[(w, h)] += 1
                examples.setdefault(kind, (name, w, h, m))

    print("TEX versions:", dict(vers))
    print("\n%-12s %8s  example" % ("format", "count"))
    for k, n in kinds.most_common():
        ex = examples.get(k)
        print("%-12s %8d  %s" % (k, n, f"{ex[0]} {ex[1]}x{ex[2]} mips={ex[3]}" if ex else ""))

    print("\nchannel masks:")
    for (k, m, bits), n in masks.most_common(10):
        print("  %-8s bits=%-3d %s  x%d" % (k, bits, m, n))

    print("\ntop dimensions:", dims.most_common(8))


main()
