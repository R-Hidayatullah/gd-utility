"""Survey extensions and file magics across every archive.

    python gd_re/scripts/arc_survey.py "C:/GOG Games/Grim Dawn/resources"
"""

import collections
import glob
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from arc_extract_test import lz4_block_decompress  # noqa: E402


def entries(d):
    _, _, nfiles, nchunks, chunksz, namesz, toc = struct.unpack_from("<4sIIIIII", d, 0)
    chunk_off, name_off = toc, toc + chunksz
    entry_off = name_off + namesz
    names = d[name_off:name_off + namesz]
    for i in range(nfiles):
        e = struct.unpack_from("<11I", d, entry_off + i * 44)
        if not (e[0] & 1):
            continue
        yield e, names[e[10]:e[10] + e[9]].decode("latin-1"), chunk_off


def head_of(d, e, chunk_off, want=32):
    (etype, foff, csize, dsize, crc, ftl, fth, nchunk, cidx, nlen, noff) = e
    if nchunk == 0:
        return d[foff:foff + want]
    co, ccs, cds = struct.unpack_from("<3I", d, chunk_off + cidx * 12)
    blob = d[co:co + ccs]
    out = blob if ccs == cds else lz4_block_decompress(blob, cds)
    return out[:want]


def main():
    root = sys.argv[1]
    ext_count = collections.Counter()
    ext_magic = collections.defaultdict(collections.Counter)

    for path in sorted(glob.glob(os.path.join(root, "*.arc"))):
        d = open(path, "rb").read()
        for e, name, chunk_off in entries(d):
            ext = os.path.splitext(name)[1].lower().lstrip(".") or "(none)"
            ext_count[ext] += 1
            if ext_magic[ext].total() < 3:
                try:
                    h = head_of(d, e, chunk_off, 24)
                except Exception:
                    h = b""
                printable = "".join(chr(c) if 32 <= c < 127 else "." for c in h[:12])
                ext_magic[ext][f"{h[:8].hex(' ')}  |{printable}|"] += 1

    print("%-10s %8s  %s" % ("ext", "count", "leading bytes"))
    for ext, n in ext_count.most_common():
        magics = ", ".join(m for m, _ in ext_magic[ext].most_common(2))
        print("%-10s %8d  %s" % (ext, n, magics))


main()
