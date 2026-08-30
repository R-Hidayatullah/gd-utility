"""Survey the shader blobs inside Grim Dawn .ssh files.

Looking for what bytecode dialect they actually hold: D3D9 token streams
(version token 0xFFFE.... vertex / 0xFFFF.... pixel, usually followed by a
"CTAB" constant table) or D3D10+ DXBC containers.

    python gd_re/scripts/ssh_survey.py "C:/GOG Games/Grim Dawn/resources"
"""

import collections
import glob
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from arc_extract_test import lz4_block_decompress  # noqa: E402


def entries(d):
    _, _, nfiles, _, chunksz, namesz, toc = struct.unpack_from("<4sIIIIII", d, 0)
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
        raw = d[co:co + ccs]
        parts.append(raw if ccs == cds else lz4_block_decompress(raw, cds))
    return b"".join(parts)


def main():
    root = sys.argv[1]
    profiles = collections.Counter()
    dialects = collections.Counter()
    sm_versions = collections.Counter()
    names = []

    for path in sorted(glob.glob(os.path.join(root, "*.arc"))):
        d = open(path, "rb").read()
        for e, name, chunk_off in entries(d):
            if not name.lower().endswith(".ssh"):
                continue
            blob = extract(d, e, chunk_off)
            names.append(name)
            if blob[:3] != b"SSH":
                dialects["not SSH"] += 1
                continue
            slen = struct.unpack_from("<I", blob, 4)[0]
            profiles[blob[8:8 + slen].decode("latin-1", "replace")] += 1

            dialects["DXBC"] += blob.count(b"DXBC")
            dialects["CTAB"] += blob.count(b"CTAB")

            # D3D9 version tokens: 0xFFFE0101 (vs_1_1), 0xFFFF0200 (ps_2_0), ...
            for m in re.finditer(rb"[\x00-\xff]{2}\xfe\xff", blob):
                minor, major = blob[m.start()], blob[m.start() + 1]
                if major in (1, 2, 3):
                    sm_versions["vs_%d_%d" % (major, minor)] += 1
            for m in re.finditer(rb"[\x00-\xff]{2}\xff\xff", blob):
                minor, major = blob[m.start()], blob[m.start() + 1]
                if major in (1, 2, 3):
                    sm_versions["ps_%d_%d" % (major, minor)] += 1

    print("%d .ssh files" % len(names))
    print("\nprofile strings:", dict(profiles))
    print("\nbytecode markers:", dict(dialects))
    print("\nshader model tokens (top):")
    for k, v in sm_versions.most_common(12):
        print("   %-8s %d" % (k, v))
    print("\nexamples:", names[:6])


main()
