# `.fnt` — compiled fonts

420 files. **Decoded.** The census was right that `FNTX` and `FNTD` are two
different formats; what the header alone could not say is that they are two
different *kinds of font*.

| | files | what it is |
|---|---|---|
| `FNTX` v2 | 285 | a prebaked atlas font: per-style glyph metrics and kerning, then a DXT5 texture atlas |
| `FNTD` v1 | 135 | a 28 byte wrapper around a whole **embedded TrueType file** |

| check | result |
|---|---|
| files parsed | 420 of 420 |
| FNTX whose records leave exactly the declared surface | **285 of 285** |
| atlases decoded | 285 |
| styles / glyph metrics / kerning pairs | 2,994 / 348,956 / 811,783 |
| FNTD payloads identified | 75 `sfnt`, 60 `ttcf` |

Read out of `Engine.dll`, not inferred.

| RVA (Engine.dll, base `0x180000000`) | Symbol |
|---|---|
| `000B16B0` | `GraphicsFont2::Initialize` — the parser |
| `000B24A0` | `GraphicsFont2::GetMetric(Style*, u16)` |
| `000B25E0` | `GraphicsFont2::GetKerningAmount(Style*, u16, u16)` |
| `000B28A0` | `GraphicsFont2::GetLineHeight(u32, FontStyleFlag)` |
| `000B2220` | `GraphicsFont2::GetStyle(u32 size, FontStyleFlag)` |
| `000B06D0` | the runtime glyph builder — GDI, and the source of the metric field roles |

## FNTX — the atlas font

```
+0x00  char[4]  "FNTX"
+0x04  u32      version            2
+0x08  u32      atlas width
+0x0C  u32      atlas height
+0x10  u32      texture format     the engine's own code; 5 on every shipped font
+0x14  u32      texel count        equals width * height on all 285 files
+0x18  u32      style count
+0x1C  u32      unknown            zero on every shipped file
+0x20           the first style
```

Then, per style, 28 bytes:

```
+0x00  u32  size          the point size. GetLineHeight divides by this, so it
                          is the size the metrics were baked at
+0x04  u32  flags         FontStyleFlag. GetStyle keys on (size << 16) | flags,
                          and 0, 1 and 2 appear across the shipped fonts
+0x08  u32  unknown       13..26, and it tracks the point size -- consistent
                          with an ascent or a baseline, but nothing confirms it
+0x0C  u32  lineHeight    GetLineHeight scales this by the requested size
+0x10  u32  glyphCount
+0x14  u32  kerningCount
+0x18  u32  unknown       read as a u32, only the low half kept; zero on every
                          shipped style
```

then `glyphCount` metrics of 28 bytes, then `kerningCount` pairs of 8.

**That `+0x18` field is a u32, not a u16.** The engine reads four bytes and
stores two. Reading two leaves the cursor short and desynchronises every font
with more than one style — which is all of them.

### Glyph metrics

The field roles are not guessed: the runtime glyph builder constructs the same
record from GDI's `GetCharABCWidthsW` and the rasterised bitmap's bounding box,
so each field can be read off directly.

```
+0x00  u16    code          UTF-16 code unit; the metric map's key
+0x02  i16    bearingX      ABC.abcA -- left side bearing
+0x04  i16    advanceRest   ABC.abcB + ABC.abcC -- the rest of the advance
+0x06  u16    width         the glyph box in the atlas, pixels
+0x08  u16    height
+0x0A  i16    offsetY       top of the glyph within the line
+0x0C  float  u0, v0, u1, v1   atlas texture coordinates
```

The census noticed "floats visible after the header cluster in 0..1, consistent
with texture coordinates". They are texture coordinates; the builder computes
them as `x / atlasSize` and `(x + width) / atlasSize`.

### Kerning

```
+0x00  u32  key      (first << 16) | second
+0x04  i32  amount
```

`GetKerningAmount(style, a, b)` builds exactly that key and returns the amount,
or zero when the pair is absent.

### The atlas

Everything after the last style record is a block compressed surface of the
declared dimensions, with no header of its own. The format code selects it:

| code | what Initialize does |
|---|---|
| 1 | CreateTexture with internal format 2, no size passed |
| 2, 3 | compressed, kind 0 — the same branch serves both |
| 4 | compressed, kind 1 |
| 5 | compressed, kind 2 — **DXT5**, and the only code any shipped font uses |
| 6 | CreateTexture with internal format 3, no size passed |

That is the tiling check, and it is a strict one: `(w/4)*(h/4)*16` has to equal
the bytes left over, exactly, and it does on all 285 files. The browser decodes
the surface with the same BC3 decoder `.tex` uses and shows it in the texture
viewer, so zoom, the alpha modes and the pixel readout all apply to a glyph
atlas.

Atlases are always square: 332x332, 400x400, 532x532, 548x548, 572x572,
600x600 and so on.

## FNTD — the TrueType wrapper

```
+0x00  char[4]  "FNTD"
+0x04  u32      version   1
+0x08  u32 x5   small values, mostly zero -- meaning unknown
+0x1C           a complete font file
```

The payload magic is `00 01 00 00` (a bare `sfnt`) on 75 files and `ttcf` (a
TrueType collection) on 60. `Initialize` hands everything past `+0x1C` to the
same loader it uses for a font on disk, and glyphs are then rasterised through
GDI on demand — `TextOutW`, `GetCharABCWidthsW`, `GetDIBits` — rather than read
from an atlas. That is why an FNTD has no metrics in it: there is nothing to
bake.

Extracting the `.fnt` and stripping the first 28 bytes gives a font file any
font tool will open.

## What is still unknown

- the style field at `+0x08`, and the one at `+0x18`.
- the header field at `+0x1C`.
- the five FNTD header fields.
- what texture format codes 1 and 6 encode. No shipped font uses them, so
  there is nothing to measure a guess against.
