# Ogg — the container

Read and written from scratch. The game links `libogg.dll`, but this project
does not use it.

Implementation: [`../src/ogg.cpp`](../src/ogg.cpp), interface in
[`../src/video.hpp`](../src/video.hpp).

## Page

| offset | size | field |
|---|---|---|
| `+0x00` | 4 | capture pattern, `"OggS"` |
| `+0x04` | 1 | version, 0 |
| `+0x05` | 1 | flags — bit 0 continued, bit 1 first page, bit 2 last page |
| `+0x06` | 8 | granule position |
| `+0x0E` | 4 | stream serial number |
| `+0x12` | 4 | page sequence number |
| `+0x16` | 4 | CRC |
| `+0x1A` | 1 | segment count, 0–255 |
| `+0x1B` | n | segment table, one length byte per segment |

The body follows: the segments, back to back.

## Packets

A packet is the concatenation of consecutive segments up to and including the
first one shorter than 255. A packet whose length is a multiple of 255 is
therefore terminated by a **zero-length segment**, and a zero-length packet is
legal and meaningful — Theora uses one to mean "repeat the previous frame".

A packet may run across a page boundary; the next page sets the continued flag.

Only the last packet *completed* on a page takes that page's granule position.
Packets that end mid-page get `-1`, matching libogg.

## CRC

A plain CRC-32, polynomial `0x04C11DB7`, **no reflection and no final
inversion** — not the common zlib variant. It covers the whole page with the
checksum field itself zeroed.

Every page of the shipped video passes.

## Error recovery

A page whose capture pattern or version is wrong, or whose CRC fails, is
skipped and the reader resynchronises on the next `OggS` rather than aborting.
One damaged page costs one page, not the rest of the file.

## Remuxing

`ogg_remux` writes a single logical stream back out as a standalone Ogg
bitstream. This exists because the game's video multiplexes Theora, Vorbis and
an Ogg Skeleton stream into one file, and a general-purpose Vorbis decoder will
not read one track out of that — it expects a file containing only Vorbis.

The writer puts one packet per page, which costs 28 bytes a packet and which no
decoder minds; the point is only to make the stream self-contained. A packet
longer than `255 * 255` is split across pages with the continued flag set, and
the terminating segment rules above are respected so a packet whose length is a
multiple of 255 still ends correctly.

## Streams in the shipped video

`video/Intro.ogg`, 137,609,954 bytes:

| serial | codec | packets |
|---|---|---|
| `0x000067BF` | skeleton | 6 |
| `0x00007BBD` | theora | 3,959 |
| `0x00006829` | vorbis | 17,894 |

The Skeleton stream (`fishead` / `fisbone` packets) carries presentation
metadata and is ignored. The Theora stream is 3 setup packets plus 3,956
frames.

## Codec identification

A stream's codec is read from the first bytes of its first packet:

| bytes | codec |
|---|---|
| `\x80theora` | theora |
| `\x01vorbis` | vorbis |
| `fishead` | skeleton |
| `\x7fFLAC` | flac |
| `Speex   ` | speex |
| `OpusHead` | opus |
