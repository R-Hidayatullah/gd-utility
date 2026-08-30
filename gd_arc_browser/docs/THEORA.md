# Theora — video

Written from the Theora I specification (Xiph.Org). Windows has no Theora codec
and the game does not install one — `Engine.dll` carries its own — so the only
way to show the intro in-window is to decode it.

Implementation: [`../src/theora.cpp`](../src/theora.cpp), tied together by
[`../src/video.cpp`](../src/video.cpp). Section numbers below refer to the
specification.

Only 4:2:0 chroma is handled. That is the only format VP3 produced and the only
one the game uses; 4:2:2 and 4:4:4 are detected and refused with a clear
message rather than mis-decoded.

## The file

`video/Intro.ogg` — the only video the game ships:

```
codec        Theora 3.2.1, encoded by theora-0.27
picture      1920 x 1080
coded frame  1920 x 1088, picture at offset (0, 4)
frame rate   48/2 = 24 fps
chroma       4:2:0
frames       3,956, of which 109 are keyframes
soundtrack   Ogg Vorbis, 48 kHz stereo, 164.89 s
```

The coded frame is padded up to whole macroblocks, which is where the extra
8 rows come from; the picture is cropped out at the end.

## Two conventions kept literally

Departing from either makes every formula in the specification need a mental
translation, so the implementation follows both exactly.

**Planes are stored bottom-up.** Row 0 is the bottom row of the picture, and a
block's `BX`/`BY` name its *lower-left* corner. The flip to top-down happens
once, at the very end, when the visible picture is cropped out.

**Blocks are numbered in coded order**, not raster order. Coded order runs
plane by plane (Y, then Cb, then Cr, numbered continuously across planes), super
block by super block in raster order, and then along a Hilbert curve inside each
super block. A super block is 4x4 blocks; blocks outside the plane are simply
omitted.

The Hilbert order inside a super block, as `(column, row)` with row 0 at the
bottom:

```
(0,0) (1,0) (1,1) (0,1) (0,2) (0,3) (1,3) (1,2)
(2,2) (2,3) (3,3) (3,2) (3,1) (2,1) (2,0) (3,0)
```

**Macro blocks have their own coded order**, a smaller Hilbert curve over the
four macro blocks in a luma super block: `(0,0) (0,1) (1,1) (1,0)`.

> This last one is the subtle trap. Walking macro blocks in raster order still
> reads the *right number of bits* for the modes, so a frame or two looks fine;
> then the LAST/LAST2 motion vector chain diverges, the vector count changes,
> and the whole stream desynchronises. It is worth getting right first.

## Header packets

Three, all beginning with a type byte and `"theora"`. Header packets have the
high bit of the first byte set, which is also how they are told apart from
frames.

### `0x80` identification

Frame geometry, frame rate, aspect, colour space, and the pixel format. The
declared version must be 3.2.x.

### `0x81` comment

Vendor string and user comments. Not needed; skipped.

### `0x82` setup

The tables the frame decoder runs on:

1. **Loop filter limits** — `u3 nbits`, then 64 values of `nbits` bits, indexed
   by qi.
2. **Quantisation parameters** — AC scale table (`u4 nbits+1`, then 64 values),
   DC scale table likewise, then `u9 count+1` base matrices of 64 bytes each,
   then a set of *quant ranges* per (quantisation type, colour plane). Ranges
   can be copied from a previously defined set with one or two flag bits, which
   is how the format expresses "same in both chroma planes" compactly.
3. **80 Huffman tables** for the DCT tokens, each written as a binary tree:
   a leaf bit, then a 5-bit token value, or two sub-trees. Reading these to the
   exact end of the packet is a strong check that everything before them parsed
   correctly.

Quantisation matrices are derived once for every `(qti, pli, qi)` rather than
rebuilt per block:

```
BM[ci]   = (2*(qiEnd-qi)*BMS[bmA][ci] + 2*(qi-qiStart)*BMS[bmB][ci] + size) / (2*size)
QMAT[ci] = max(QMIN, min((QSCALE * BM[ci] / 100) * 4, 4096))
```

with `QMIN` 16/8 for intra DC/AC and 32/16 for inter.

## Frame decode

In order: frame header, coded block flags, macro block modes, motion vectors,
block-level qi, DCT tokens, undo DC prediction, reconstruct, loop filter.

A **zero-length packet** is an inter frame with nothing coded — the previous
picture stands. The shipped intro uses runs of these for static holds; frames
12 through 60 are one such run over the opening black.

### Coded block flags

Intra frames mark every block coded. Inter frames use two run-length coded bit
strings over the super blocks (partially coded, then fully coded), and a third
over the blocks inside partially coded super blocks.

Long runs (super block flags):

| code | start | extra bits | run |
|---|---|---|---|
| `0` | 1 | 0 | 1 |
| `10` | 2 | 1 | 2–3 |
| `110` | 4 | 1 | 4–5 |
| `1110` | 6 | 2 | 6–9 |
| `11110` | 10 | 3 | 10–17 |
| `111110` | 18 | 4 | 18–33 |
| `111111` | 34 | 12 | 34–4129 |

Short runs (blocks within a super block):

| code | start | extra bits | run |
|---|---|---|---|
| `0` | 1 | 1 | 1–2 |
| `10` | 3 | 1 | 3–4 |
| `110` | 5 | 1 | 5–6 |
| `1110` | 7 | 2 | 7–10 |
| `11110` | 11 | 2 | 11–14 |
| `11111` | 15 | 4 | 15–30 |

The value flips after each run, **except** after a maximal long run of 4129,
where a fresh value bit is read instead.

### Macro block modes

Eight modes: `INTER_NOMV`, `INTRA`, `INTER_MV`, `INTER_MV_LAST`,
`INTER_MV_LAST2`, `INTER_GOLDEN_NOMV`, `INTER_GOLDEN_MV`, `INTER_MV_FOUR`.

A mode is stored **only if the macro block has at least one coded luma block**;
otherwise it is `INTER_NOMV` by definition and nothing is read.

Codes are unary — `0`, `10`, `110`, … `1111110`, `1111111` — indexing an
alphabet. A 3-bit scheme number selects the alphabet: 0 means the alphabet
itself follows in the bitstream, 1–6 are fixed permutations, and 7 codes each
mode directly in 3 bits.

### Motion vectors

One bit per frame chooses the coding. Raw is 5 bits of magnitude then a sign
bit — note that this gives two representations of zero, and the sign bit is
read even when the magnitude is zero. The variable-length code:

| prefix | then | value |
|---|---|---|
| `000` | — | 0 |
| `001` | — | +1 |
| `010` | — | −1 |
| `011` | sign | ±2 |
| `100` | sign | ±3 |
| `101` | 2 bits, sign | ±(4 + n) |
| `110` | 3 bits, sign | ±(8 + n) |
| `111` | 4 bits, sign | ±(16 + n) |

Components run −31…31 at half-pixel resolution in luma. `INTER_MV_FOUR` codes
one vector per *coded* luma block in raster order — lower-left, lower-right,
upper-left, upper-right — with uncoded blocks taking `(0,0)`; the chroma block's
vector is the average of the four, rounded away from zero.

`INTER_MV_LAST` and `INTER_MV_LAST2` reuse the previous and second-previous
vectors that pointed at the previous frame. Intra and golden modes do not
participate in that chain.

### DCT coefficients

64 passes over the coded blocks, one per zig-zag index. At index 0 and 1 a pair
of 4-bit table selectors is read, one for luma and one for chroma; the table
group is chosen from the index:

| index | group |
|---|---|
| 0 | 0 |
| 1–5 | 1 |
| 6–14 | 2 |
| 15–27 | 3 |
| 28–63 | 4 |

giving `table = 16 * group + selector`.

Tokens 0–6 are end-of-block runs; a zero-length run from token 6 means "every
remaining block". Tokens 7–31 are coefficients, zero runs, or a run followed by
a coefficient. Their extra-bit counts and read order are exact and easy to get
subtly wrong — token 22 reads sign then **9** bits of magnitude, tokens 28 and
29 read the **sign first** and then 2 and 3 bits of run, and token 31 reads
sign, magnitude, then run in that order.

### DC prediction

DC coefficients are coded as differences from a weighted sum of neighbours —
left, lower-left, lower, lower-right — restricted to coded blocks whose macro
block uses the **same reference frame**. Blocks are visited in raster order
within each plane.

The weights are chosen by which neighbours are available:

| available | weights (L, DL, D, DR) | divisor |
|---|---|---|
| L | 1, 0, 0, 0 | 1 |
| DL | 0, 1, 0, 0 | 1 |
| L+DL | 1, 0, 0, 0 | 1 |
| D | 0, 0, 1, 0 | 1 |
| L+D | 1, 0, 1, 0 | 2 |
| DL+D | 0, 0, 1, 0 | 1 |
| L+DL+D | 29, −26, 29, 0 | 32 |
| DR | 0, 0, 0, 1 | 1 |
| L+DR | 75, 0, 0, 53 | 128 |
| DL+DR | 0, 1, 0, 1 | 2 |
| L+DL+DR | 75, 0, 0, 53 | 128 |
| D+DR | 0, 0, 1, 0 | 1 |
| L+D+DR | 75, 0, 0, 53 | 128 |
| DL+D+DR | 0, 3, 10, 3 | 16 |
| all four | 29, −26, 29, 0 | 32 |

With left, lower-left and lower all present, a predictor more than 128 away
from any one of them is replaced by that neighbour outright. With no usable
neighbour, the last DC seen for that reference frame is used.

Results are truncated to signed 16 bits, wrapping — that is specified, not an
overflow bug.

### Reconstruction

Predictor, plus residual, clamped to 0–255.

- **Intra** — the predictor is a flat 128, which exists only to centre the DC
  range around zero.
- **Inter** — the block is copied from the previous or golden reference frame at
  the motion vector, clamping reads to the frame edge. If either component has
  a fractional part, two whole-pixel vectors are formed by truncating toward and
  away from zero and the two samples are averaged. On a subsampled chroma axis
  the component is quarter-pixel, so the shift is 2 rather than 1.
- **Uncoded** — the co-located block from the previous frame, residual zero.

The inverse DCT is the specified 16-bit integer approximation of the Chen
factorisation, applied to each row and then each column, with the intermediate
truncations included. Those truncations are normative: skipping them makes the
decoder drift away from the encoder inside the prediction loop.

A block with fewer than two coefficients skips the transform entirely and takes
a constant `(DC * QMAT[0] + 15) >> 5`. That shortcut is **not** exactly
equivalent to the full transform, and the specification requires using it, so
this does.

### Loop filter

A four-tap deblocking filter along coded block edges, with a response curve
peaking at ±L where L is the loop filter limit for the frame's first qi. Each
filter writes back into the plane, so the edge order matters and follows VP3's:
for each coded block in raster order, the left edge, then the bottom edge, then
the right and top edges — but the far edges only when the neighbour is *not*
coded, since otherwise that block filters the shared edge itself.

## Seeking

Theora frames are differential, so a time can only be reached by decoding
forward. Seeking backwards rewinds to the keyframe at or before the target and
replays from there. The shipped video has 109 keyframes over 165 seconds, so a
worst-case backward seek replays about a second and a half.

## The desync check

A correct decode lands within a byte of the end of the packet: the encoder pads
to a byte boundary and nothing follows. `decode()` therefore fails a packet that
leaves **8 or more bits unread**.

This is worth having because the failure mode it catches is otherwise silent —
a table read one bit wide still produces a picture, just the wrong one. All
3,956 frames of the shipped intro pass it.

## Measured

| check | result |
|---|---|
| frames decoded | 3,956 of 3,956, **0 failures** |
| desync check | passes on every frame |
| Ogg page CRCs | all pass |
| soundtrack length vs frame count | 164.89 s both ways |
