"""Map the internal structure of one .ssh shader collection.

    python gd_re/scripts/ssh_probe.py <file.ssh>
"""

import re
import struct
import sys


def dxbc_blobs(d):
    """Locate DXBC containers and read their self-declared length."""
    out = []
    for m in re.finditer(b"DXBC", d):
        off = m.start()
        if off + 32 > len(d):
            continue
        # DXBC: magic, md5[16], u32 version(1), u32 totalSize, u32 chunkCount
        ver, total, chunks = struct.unpack_from("<3I", d, off + 20)
        if ver == 1 and 32 <= total <= len(d) - off and 1 <= chunks <= 32:
            out.append((off, total, chunks))
    return out


def d3d9_blobs(d):
    out = []
    for m in re.finditer(rb"(?s)(.)(.)\xfe\xff", d):
        minor, major = d[m.start()], d[m.start() + 1]
        if major in (1, 2, 3) and minor <= 4:
            out.append((m.start(), "vs_%d_%d" % (major, minor)))
    for m in re.finditer(rb"(?s)(.)(.)\xff\xff", d):
        minor, major = d[m.start()], d[m.start() + 1]
        if major in (1, 2, 3) and minor <= 4:
            out.append((m.start(), "ps_%d_%d" % (major, minor)))
    return sorted(out)


def main():
    d = open(sys.argv[1], "rb").read()
    print("%s  %d bytes" % (sys.argv[1], len(d)))
    assert d[:3] == b"SSH"
    print("version byte: %d" % d[3])

    # leading length-prefixed strings
    off = 4
    print("\nleading strings:")
    for _ in range(4):
        if off + 4 > len(d):
            break
        n = struct.unpack_from("<I", d, off)[0]
        if not (0 < n < 64) or off + 4 + n > len(d):
            break
        s = d[off + 4:off + 4 + n].decode("latin-1")
        if not s.isprintable():
            break
        print("   @0x%-6X len=%-3d %r" % (off, n, s))
        off += 4 + n

    # every printable profile-looking string in the file
    profs = sorted(set(m.group(0).decode("latin-1")
                       for m in re.finditer(rb"(GeForce\d|R\d00|DirectX\d+|NV\d+|ATI\w*)", d)))
    print("\nprofile strings present: %s" % profs)

    dx = dxbc_blobs(d)
    print("\nDXBC containers: %d" % len(dx))
    for off, total, chunks in dx[:12]:
        print("   @0x%-8X size=%-8d chunks=%d" % (off, total, chunks))

    d9 = d3d9_blobs(d)
    print("\nD3D9 token streams: %d" % len(d9))
    for off, kind in d9[:12]:
        print("   @0x%-8X %s" % (off, kind))

    # where does the DirectX11 marker sit relative to the DXBC blobs?
    for m in re.finditer(b"DirectX11", d):
        nxt = [o for o, _, _ in dx if o > m.start()]
        print("\n'DirectX11' @0x%X -> next DXBC at %s"
              % (m.start(), ("0x%X" % nxt[0]) if nxt else "none"))
        print("   following 64 bytes: %s" % d[m.start():m.start() + 64].hex(" "))


main()
