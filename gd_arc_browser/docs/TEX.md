# `.tex` — textures

Version 2. All 16,385 shipped textures are version 2.

Implementation: [`../src/texture.hpp`](../src/texture.hpp),
[`../src/texture.cpp`](../src/texture.cpp).

## Layout

A 12 byte wrapper around an otherwise stock DDS:

| offset | type | field |
|---|---|---|
| `+0x00` | char[3] | `"TEX"` |
| `+0x03` | u8 | version, 2 |
| `+0x04` | u32 | mip bias / reduction level |
| `+0x08` | u32 | payload size |
| `+0x0C` | — | the DDS |

The DDS magic is **`DDSR`, not `DDS `**. Everything after those four bytes is a
stock 124 byte `DDS_HEADER` followed by the surface data, so once the magic is
recognised the rest is ordinary DDS parsing.

The mip bias is the engine's texture-detail reduction level: it selects which
mip to treat as the top when memory is tight. The viewer always decodes mip 0.

## Formats

The DDS channel masks are **all written as zero**, so the uncompressed formats
cannot be identified the usual way. They are distinguished by bit count alone
and read in D3D's BGRA / BGR byte order, which is what makes the colours come
out right.

| format | textures | notes |
|---|---|---|
| RGB32 | 6,606 | 32 bpp, BGRA |
| DXT1 | 4,290 | BC1 |
| DXT5 | 3,669 | BC3 |
| DXT3 | 1,294 | BC2 |
| RGB24 | 526 | 24 bpp, BGR |

11,569 carry alpha. 96,241 mip levels in total.

## Block compression

BC1/BC2/BC3 are decoded from scratch — 4x4 blocks, two RGB565 endpoints and a
2-bit selector per texel, with BC2's 4-bit explicit alpha and BC3's interpolated
alpha block. The DXT1 one-bit-alpha rule applies when the first endpoint is not
greater than the second.

## Measured

| check | result |
|---|---|
| textures decoded | 16,385, **0 failures** |
| versions seen | 2 only |
| unknown pixel formats | none |
