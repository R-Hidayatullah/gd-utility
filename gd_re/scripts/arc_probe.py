"""Validate the recovered .arc layout against a real archive.

    python gd_re/scripts/arc_probe.py "C:/GOG Games/Grim Dawn/resources/Quests.arc"
"""

import struct
import sys

HDR = "<4sIIIIII"          # magic, version, numFiles, numChunks, chunkTableSize,
                           # nameTableSize, tocOffset
ENTRY = "<11I"             # 44 bytes


def main():
    path = sys.argv[1]
    d = open(path, "rb").read()
    magic, ver, nfiles, nchunks, chunksz, namesz, toc = struct.unpack_from(HDR, d, 0)
    print("%s  %d bytes" % (path, len(d)))
    print("  magic=%r version=%d files=%d chunks=%d chunkTable=%d nameTable=%d toc=0x%X"
          % (magic, ver, nfiles, nchunks, chunksz, namesz, toc))
    assert magic == b"ARC\0" and ver == 3
    assert chunksz == nchunks * 12, "chunk table size mismatch"
    end = toc + chunksz + namesz + nfiles * 44
    print("  toc span ends at 0x%X (file is 0x%X) -> %s"
          % (end, len(d), "EXACT" if end == len(d) else "MISMATCH"))

    chunk_off = toc
    name_off = toc + chunksz
    entry_off = name_off + namesz

    names = d[name_off:name_off + namesz]
    types = {}
    total_raw = total_packed = 0

    for i in range(nfiles):
        (etype, foff, csize, dsize, crc, ft_lo, ft_hi,
         nchunk, chunk_idx, nlen, noff) = struct.unpack_from(ENTRY, d, entry_off + i * 44)
        types[etype] = types.get(etype, 0) + 1
        name = names[noff:noff + nlen].decode("latin-1")
        total_raw += dsize
        total_packed += csize
        if i < 6:
            print("  [%3d] type=%d off=0x%-8X csize=%-8d dsize=%-8d chunks=%d@%d  %s"
                  % (i, etype, foff, csize, dsize, nchunk, chunk_idx, name))
    print("  entry types seen: %r" % types)
    print("  totals: packed=%d raw=%d  ratio=%.2f"
          % (total_packed, total_raw, total_raw / max(1, total_packed)))

    # first compressed entry: verify the chunk table lines up
    for i in range(nfiles):
        (etype, foff, csize, dsize, crc, ft_lo, ft_hi,
         nchunk, chunk_idx, nlen, noff) = struct.unpack_from(ENTRY, d, entry_off + i * 44)
        if nchunk:
            name = names[noff:noff + nlen].decode("latin-1")
            print("  chunked entry %r: %d chunks from index %d" % (name, nchunk, chunk_idx))
            acc = 0
            for c in range(nchunk):
                co, ccs, cds = struct.unpack_from("<3I", d, chunk_off + (chunk_idx + c) * 12)
                acc += cds
                if c < 4:
                    print("     chunk %d: off=0x%-8X csize=%-7d dsize=%d" % (c, co, ccs, cds))
            print("     sum(dsize)=%d vs entry dsize=%d -> %s"
                  % (acc, dsize, "OK" if acc == dsize else "MISMATCH"))
            break


main()
