"""Extract one file out of an archive by name substring.

    python gd_re/scripts/arc_get.py "<archive.arc>" <substring> <out_path>
"""

import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from arc_extract_test import lz4_block_decompress  # noqa: E402


def main():
    path, needle, out = sys.argv[1], sys.argv[2].lower(), sys.argv[3]
    d = open(path, "rb").read()
    _, _, nfiles, _, chunksz, namesz, toc = struct.unpack_from("<4sIIIIII", d, 0)
    name_off = toc + chunksz
    entry_off = name_off + namesz
    names = d[name_off:name_off + namesz]

    for i in range(nfiles):
        e = struct.unpack_from("<11I", d, entry_off + i * 44)
        if not (e[0] & 1):
            continue
        name = names[e[10]:e[10] + e[9]].decode("latin-1")
        if needle not in name.lower():
            continue
        (_, foff, _, dsize, _, _, _, nchunk, cidx, _, _) = e
        if nchunk == 0:
            blob = d[foff:foff + dsize]
        else:
            parts = []
            for c in range(nchunk):
                co, ccs, cds = struct.unpack_from("<3I", d, toc + (cidx + c) * 12)
                raw = d[co:co + ccs]
                parts.append(raw if ccs == cds else lz4_block_decompress(raw, cds))
            blob = b"".join(parts)
        open(out, "wb").write(blob)
        print("%s -> %s (%d bytes)" % (name, out, len(blob)))
        return
    print("no entry matching %r" % needle)


main()
