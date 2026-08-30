"""Decompress one entry out of a .arc to prove the LZ4 block layout is right.

    python gd_re/scripts/arc_extract_test.py "<path.arc>" [entry_index]
"""

import struct
import sys


def lz4_block_decompress(src, out_size):
    dst = bytearray(out_size)
    s = 0
    d = 0
    n = len(src)
    while s < n:
        token = src[s]
        s += 1
        lit = token >> 4
        if lit == 15:
            while True:
                b = src[s]
                s += 1
                lit += b
                if b != 255:
                    break
        dst[d:d + lit] = src[s:s + lit]
        s += lit
        d += lit
        if s >= n:
            break
        offset = src[s] | (src[s + 1] << 8)
        s += 2
        mlen = token & 0x0F
        if mlen == 15:
            while True:
                b = src[s]
                s += 1
                mlen += b
                if b != 255:
                    break
        mlen += 4
        p = d - offset
        for _ in range(mlen):            # byte-wise: matches may overlap
            dst[d] = dst[p]
            d += 1
            p += 1
    return bytes(dst[:d])


def main():
    path = sys.argv[1]
    want = int(sys.argv[2]) if len(sys.argv) > 2 else 0
    d = open(path, "rb").read()
    _, _, nfiles, nchunks, chunksz, namesz, toc = struct.unpack_from("<4sIIIIII", d, 0)
    chunk_off, name_off = toc, toc + chunksz
    entry_off = name_off + namesz
    names = d[name_off:name_off + namesz]

    e = struct.unpack_from("<11I", d, entry_off + want * 44)
    (etype, foff, csize, dsize, crc, ftl, fth, nchunk, cidx, nlen, noff) = e
    name = names[noff:noff + nlen].decode("latin-1")
    print("entry %d: %s  type=%d csize=%d dsize=%d chunks=%d" % (want, name, etype, csize, dsize, nchunk))

    if nchunk == 0:
        out = d[foff:foff + dsize]
    else:
        parts = []
        for c in range(nchunk):
            co, ccs, cds = struct.unpack_from("<3I", d, chunk_off + (cidx + c) * 12)
            blob = d[co:co + ccs]
            parts.append(blob if ccs == cds else lz4_block_decompress(blob, cds))
        out = b"".join(parts)

    print("decompressed %d bytes (expected %d) -> %s"
          % (len(out), dsize, "OK" if len(out) == dsize else "MISMATCH"))
    print("---- first 300 bytes ----")
    sys.stdout.write(out[:300].decode("latin-1").replace("\r", ""))
    print("\n----")



if __name__ == "__main__":
    main()
