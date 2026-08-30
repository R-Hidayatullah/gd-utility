"""Parse the profile list of a .ssh and dump the DirectX11 block.

Structure recovered from GraphicsShader2::Initialize:

    "SSH" ver(4)
    repeat:
        u32 nameLen ; char name[nameLen]      e.g. "GeForce3", "DirectX11"
        u32 blockSize ; u8 block[blockSize]

The loader compares `name` against the current render device profile and parses
the first block that matches, skipping the rest.

    python gd_re/scripts/ssh_parse.py <file.ssh> [--dump outdir]
"""

import os
import re
import struct
import sys


def profiles(d):
    assert d[:3] == b"SSH", "not a SSH"
    off = 4
    out = []
    while off + 4 <= len(d):
        nlen = struct.unpack_from("<I", d, off)[0]
        if nlen == 0 or nlen > 0x100000 or off + 4 + nlen > len(d):
            break
        name = d[off + 4:off + 4 + nlen].decode("latin-1")
        off += 4 + nlen
        if off + 4 > len(d):
            break
        blen = struct.unpack_from("<I", d, off)[0]
        off += 4
        if off + blen > len(d):
            out.append((name, blen, off, d[off:]))
            break
        out.append((name, blen, off, d[off:off + blen]))
        off += blen
    return out


def dxbc_blobs(b):
    out = []
    for m in re.finditer(b"DXBC", b):
        o = m.start()
        if o + 32 > len(b):
            continue
        ver, total, chunks = struct.unpack_from("<3I", b, o + 20)
        if ver == 1 and 32 <= total <= len(b) - o and 1 <= chunks <= 32:
            out.append((o, total, chunks, b[o:o + total]))
    return out


def dxbc_chunks(blob):
    n = struct.unpack_from("<I", blob, 28)[0]
    offs = struct.unpack_from("<%dI" % n, blob, 32)
    return [(blob[o:o + 4].decode("latin-1"),
             struct.unpack_from("<I", blob, o + 4)[0]) for o in offs]


def shader_kind(blob):
    """DXBC stores the program type in the high 16 bits of the SHEX/SHDR token."""
    for name, size in dxbc_chunks(blob):
        pass
    n = struct.unpack_from("<I", blob, 28)[0]
    offs = struct.unpack_from("<%dI" % n, blob, 32)
    for o in offs:
        tag = blob[o:o + 4]
        if tag in (b"SHEX", b"SHDR"):
            ver = struct.unpack_from("<I", blob, o + 8)[0]
            t = ver >> 16
            return {0: "ps", 1: "vs", 2: "gs", 3: "hs", 4: "ds", 5: "cs"}.get(t, "t%d" % t), \
                   "%d_%d" % ((ver >> 4) & 0xF, ver & 0xF)
    return "?", "?"


def main():
    path = sys.argv[1]
    d = open(path, "rb").read()
    print("%s  %d bytes  SSH v%d" % (os.path.basename(path), len(d), d[3]))

    outdir = None
    if "--dump" in sys.argv:
        outdir = sys.argv[sys.argv.index("--dump") + 1]
        os.makedirs(outdir, exist_ok=True)

    for name, blen, off, block in profiles(d):
        blobs = dxbc_blobs(block)
        print("\nprofile %-12r  block %7d bytes @0x%-8X  DXBC=%d"
              % (name, blen, off, len(blobs)))
        if name != "DirectX11":
            continue
        print("   block header (first 48 bytes): %s" % block[:48].hex(" "))
        for i, (o, total, nch, blob) in enumerate(blobs):
            kind, sm = shader_kind(blob)
            chunks = ", ".join("%s(%d)" % c for c in dxbc_chunks(blob))
            print("   [%d] @0x%-6X %-6d bytes  %s_%s  chunks: %s"
                  % (i, o, total, kind, sm, chunks))
            if outdir:
                fn = os.path.join(outdir, "%s_%02d_%s_%s.dxbc"
                                  % (os.path.splitext(os.path.basename(path))[0], i, kind, sm))
                open(fn, "wb").write(blob)
        if outdir:
            print("   wrote %d blobs to %s" % (len(blobs), outdir))


main()
