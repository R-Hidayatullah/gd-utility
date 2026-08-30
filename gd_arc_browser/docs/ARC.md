# `.arc` — archive container

Version 3. All 73 shipped archives are version 3; no other version has been
seen. Recovered from `Engine.dll`: `GAME::Archive::OpenRead` reads the 2048 byte
header and checks the magic and version, the TOC reader it calls seeks to
`tocOffset` and reads three tables, and `GAME::Archive::GetFileEntry` indexes
entries by `<< 6`, which is what shows the on-disk entry is padded to 64 bytes
in memory.

Implementation: [`../src/arc.hpp`](../src/arc.hpp),
[`../src/arc.cpp`](../src/arc.cpp).

## Layout

```
0x000   header, 2048 bytes (the rest of the page is zero)
0x800   payload: the LZ4 chunks, back to back
tocOffset
        chunkCount    x 12 bytes   chunk records
        nameTableSize bytes        NUL-joined path blob
        fileCount     x 44 bytes   file entries
EOF
```

### Header, offset 0

| offset | type | field | notes |
|---|---|---|---|
| `+0x00` | u32 | magic | `"ARC\0"`, `0x00435241` little endian |
| `+0x04` | u32 | version | 3 |
| `+0x08` | u32 | fileCount | includes dead entries |
| `+0x0C` | u32 | chunkCount | |
| `+0x10` | u32 | chunkTableSize | always `chunkCount * 12` |
| `+0x14` | u32 | nameTableSize | bytes of path blob |
| `+0x18` | u32 | tocOffset | absolute, where the three tables start |

Everything from `+0x1C` to `0x800` is zero.

### Chunk record, 12 bytes

| offset | type | field |
|---|---|---|
| `+0x00` | u32 | offset, absolute in the file |
| `+0x04` | u32 | compressedSize |
| `+0x08` | u32 | decompressedSize |

A chunk whose compressed and decompressed sizes are **equal** is stored raw.
Otherwise it is a bare LZ4 block.

### File entry, 44 bytes on disk

| offset | type | field | notes |
|---|---|---|---|
| `+0x00` | u32 | type | 1 = stored, 3 = LZ4 chunked |
| `+0x04` | u32 | offset | for stored entries |
| `+0x08` | u32 | compressedSize | |
| `+0x0C` | u32 | decompressedSize | |
| `+0x10` | u32 | crc | not checked by this reader |
| `+0x14` | u64 | fileTime | Windows `FILETIME` |
| `+0x1C` | u32 | chunkCount | |
| `+0x20` | u32 | chunkIndex | first chunk in the chunk table |
| `+0x24` | u32 | nameLength | |
| `+0x28` | u32 | nameOffset | byte offset into the name table |

The engine indexes entries with `<< 6`, so it keeps 64 bytes per entry in
memory; the extra 20 bytes are runtime pointers and are not on disk.

**Bit 0 of `type` marks a live entry.** Records with bit 0 clear are on the
engine's free list — deleted files whose slots were never reclaimed — and are
not exposed as files. Every live entry in every shipped archive has `type == 3`.

### Name table

One blob of path text. An entry's path is `nameLength` bytes starting at
`nameOffset`. Paths use forward slashes and are relative to the archive root.

## What pins the layout down

The header's `tocOffset` plus the three table sizes lands **exactly on EOF for
all 73 archives**. Any error in the field order or a table's stride would leave
the computed end short or long on at least one file. `arctest --verify` reports
this per archive; `scanall` runs it over everything.

## LZ4 block

Chunks are bare LZ4 blocks: no frame header, no magic, no checksum, no block
size prefix. The whole format:

```
token       high nibble = literal length, low nibble = match length - 4
[ext lit]   if the literal nibble is 15, add 255-terminated bytes
literals    copied verbatim
offset      u16 little endian, distance back into the output
[ext match] if the match nibble is 15, add 255-terminated bytes
```

Matches may overlap the write cursor (`offset < length`) — that is how LZ4
encodes runs — so the copy must be byte at a time, not `memcpy`.

The last sequence in a block ends after its literals, with no match. LZ4's
usual end-of-block restrictions apply and are not relied on here: the decoder
in [`../src/lz4_block.hpp`](../src/lz4_block.hpp) bounds-checks every read and
write instead, because an archive is untrusted input and a corrupt length field
must not run off either buffer.

## Measured

| check | result |
|---|---|
| archives | 73, all version 3 |
| entries | 51,877, all `type == 3` (LZ4) |
| decompressed | **0 failures** |
| TOC span vs EOF | exact on all 73 |

> The install ships `ArchiveTool.exe` at the game root, which packs and unpacks
> `.arc` officially. It is worth checking against when changing this reader.
