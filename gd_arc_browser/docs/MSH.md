# `.msh` — meshes

Versions 2 and 3. Both are the same format; see [below](#versions-2-and-3-are-the-same-format).

Implementation: [`../src/mesh.hpp`](../src/mesh.hpp),
[`../src/mesh.cpp`](../src/mesh.cpp).
Censuses: [`../tools/mshscan.cpp`](../tools/mshscan.cpp),
[`../tools/semscan.cpp`](../tools/semscan.cpp).

## Container

A flat TLV stream. No section table, no count, no index — sections simply run
until the end of the file:

```
"MSH" u8 version
repeat: u32 sectionId, u32 size, u8 body[size]
```

Sections appear in no fixed order, and not every mesh carries every section.
The walk ends exactly on EOF for **all 8,286** shipped meshes of both versions,
which is what establishes the framing.

## Sections

| id | present in | contents |
|---|---|---|
| 0 | 2,423 | source asset: `u32 len, char path[len]` — the `.mif` it was compiled from |
| 2 | 758 | LOD / material remap table — **not decoded** |
| 3 | 2,426 | attach point script, plain text |
| 4 | 8,286 | vertex data |
| 5 | 8,286 | index data and face sets |
| 6 | 8,286 | named nodes |
| 7 | 8,286 | materials |
| 8 | 8,286 | bones |
| 9 | 2 | **not decoded** |
| 10 | 8,286 | bounding box: `float3 min, float3 max` |
| 11 | 1 | **not decoded** |
| 12 | 9 | **not decoded** |
| 13 | 8,286 | header flags: `u32 x2`, always `{1, 0}` |

Sections 9, 11 and 12 occur on twelve files in total and are skipped; the
container framing means an unknown section costs nothing.

### Section 0 — source asset

```
u32 len
char path[len]        e.g. "Creatures\Anomalies\AetherCrystal_Floating_Pet01A.mif"
```

Not NUL terminated. Backslash-separated, unlike the forward slashes used inside
archives. This is the authoring path, not a runtime lookup key.

### Section 3 — attach point script

The body is raw text to `size`, with no length prefix and no terminator. It is
a small DSL naming the points other things get attached to:

```
AttachPoint
{
    name   = "SpecialHit04"
    ...
}
```

Surfaced verbatim in the viewer's preview pane; not otherwise interpreted.

### Section 4 — vertex data

```
u32 elemCount
u32 stride            bytes per vertex
u32 vertexCount
u32 semantic[elemCount]
u8  vertices[vertexCount * stride]
```

Elements are laid out in the order given, packed with no padding. **The width
of each element is not stored** — see [Vertex element widths](#vertex-element-widths).

`12 + elemCount * 4 + vertexCount * stride == size` holds exactly for every
shipped mesh.

### Section 5 — index data and face sets

```
u32 triangleCount
u32 faceSetCount
u16 index[3 * triangleCount]
repeat faceSetCount times:
    u32   materialIndex
    u32   startTriangle
    u32   triangleCount
    float bounds[6]          per-set min/max
    u32   boneCount
    u32   bone[boneCount]    the set's bone palette
```

Indices are 16-bit, so a single mesh is capped at 65,536 vertices. The per-set
bone list is a **palette**: the `BLENDINDICES` bytes in the vertex address this
list, not the mesh-wide bone array in section 8.

**A face set is a submesh**, and the census says the structure is exact: across
the 11,689 face sets in the 8,253 shipped meshes, **not one** `materialIndex`
lands outside the material list, and **no mesh's face sets overlap** — they tile
the triangle list. 1,812 meshes carry more than one material, up to 13 face
sets. So a renderer can draw them one at a time with each material's own
textures and state, and nothing needs the undecoded section 2 to do it.
`tools/mattest.cpp` is that census.

### Section 6 — named nodes

```
u32 count
repeat count times:
    char name[32]        NUL padded
    u8   data[56]        not decoded
```

`4 + 88 * count == size`. Only the names are read. The 56 byte payload is a
transform whose layout is not pinned down, and nothing in the viewer needs it.
Names seen include `MoveAXIS`.

### Section 7 — materials

```
u32 count
repeat count times:
    u32  pathLen, char shaderPath[pathLen]      e.g. "Shaders/standardstatic.ssh"
    u32  paramCount
    repeat paramCount times:
        u32 nameLen, char name[nameLen]
        u32 type
        value, per type below
```

| type | value |
|---|---|
| 7 | `u32 len, char text[len]` — a string, usually a texture path |
| 8 | `float[2]` |
| 9 | `float[3]` |
| 10 | `float` |

No other type code appears in any shipped mesh of either version. An unknown
code means the stream position is no longer trustworthy, so the parser stops
there rather than emitting garbage.

Parameter names that hold a texture path, counted over all 10,977 shipped
materials:

| name | count |
|---|---|
| `baseTexture` | 10,933 |
| `bumpTexture` | 10,404 |
| `glowTexture` | 1,251 |
| `specTexture` | 161 |
| `ashTexture`, `lavaTexture`, `heatTexture`, `ashNormal`, `lavaNormal` | 33 each |
| `envmapTexture` | 7 |

Only 44 materials of 10,977 name no `baseTexture` at all.

A texture path is relative to a **mount point**, not to the archive holding the
mesh: `Textures/foo.tex` resolves through the mounted namespace, where
`Textures.arc` is mounted at `textures/`. Guessing that the first component
names a sibling file next to the current archive works inside `resources/` and
fails for anything in an expansion — see the README's mounting section. Resolved
that way, 98.88% of `baseTexture` references are found; the rest point at
`Sandbox/` and `diablotextures/` paths the game does not ship.

The material also names its **shader**, and the name is the game's own statement
of what the surface is — 82 distinct shaders, systematically named:
`standardstatic` (5,518 materials), `standardskinned` (1,787),
`standardglowskinned` (569), `effects/foliage` (242, a cutout),
`standardblendedstatic` (227, alpha blended), `distortadditivestatic` (131,
additive). That is enough to pick a blend mode without decoding the shader's own
state block.

### Section 8 — bones

```
u32 count
repeat count times:
    char  name[32]        NUL padded
    float matrix[16]      4x4
```

`4 + 96 * count == size`. The matrix is an inverse bind pose; the viewer does
not skin, so it is read and displayed but not applied.

### Section 10 — bounding box

```
float3 min
float3 max
```

24 bytes. Object space, and it does match the vertex data.

### Section 13 — header flags

Two u32s, `{1, 0}` on every shipped mesh of both versions. Meaning unknown; the
constant value across 8,286 files means there is nothing to infer from the data
alone.

## Versions 2 and 3 are the same format

2,719 of the 8,286 shipped meshes stamp version 2, mostly expansion art. They
are not a different format:

- every v2 file walks its TLV chain to the **exact end of file**, with the same
  section ids;
- both versions produce the **same four vertex declarations**, with the same
  strides;
- every section body parses under the same rules, including the material type
  codes, which are the part most likely to have changed between revisions.

`mshscan` prints the per-version census that shows this. The parser accepts 2
and 3 and rejects anything else rather than guessing.

## Vertex element widths

Section 4 stores a semantic id per element and **no size**, so the byte width of
each semantic has to be recovered. This is the one place in the format where
the file does not tell you the answer.

Four distinct declarations appear across the shipped meshes. That is four
equations in three unknowns, which over-determines them; exactly one table makes
every declared stride add up:

| semantic | name | width |
|---|---|---|
| 0 | `POSITION` | 12 — `float3` |
| 1 | `NORMAL` | 12 — `float3` |
| 2 | `TANGENT` | 12 — `float3` |
| 3 | `BINORMAL` | 12 — `float3` |
| 4 | `TEXCOORD` | 8 — `float2` |
| 5 | `BLENDWEIGHT` | 16 — `float4` |
| 6 | `BLENDINDICES` | 4 — `ubyte4` |
| 14 | `COLOR` | 4 — packed BGRA |

| declaration | stride | meshes |
|---|---|---|
| `0,4,1,2,3` | 56 | 5,429 |
| `0,4,1,6,5,2,3` | 76 | 2,491 |
| `0,4,1,14,2,3` | 60 | 314 |
| `0,4,1,14,6,5,2,3` | 80 | 52 |

Check: `12+8+12+12+12 = 56`, `56+4+16 = 76`, `56+4 = 60`, `56+4+4+16 = 80`.
**8,286 of 8,286 solve exactly, none mismatched.**

The widths are then confirmed by what the bytes contain, which is a separate
argument from the arithmetic:

- **semantic 5** — the four floats sum to 1 on 99.24% of 9,842,516 vertices, and
  only 258 vertices have any component outside `[0,1]`. That is a blend weight
  set.
- **semantic 6** — across 39,370,064 bytes, no value between `0x1B` and `0xFE`
  ever appears: values run `0x00`–`0x1A` and then jump to `0xFF`. That is a
  small index plus a filler byte, against a maximum bone count of 33.
- **semantic 14** — every value observed is `0xFFrrggbb`, mostly neutral greys.
  That is a packed colour with an opaque alpha.

`semscan` reruns all of this.

A stride that does not add up now fails the parse with a message naming both
totals, rather than silently sampling the wrong bytes.

### Layout of a stride-76 vertex

```
+0   POSITION      float3
+12  TEXCOORD      float2
+20  NORMAL        float3
+32  BLENDINDICES  ubyte4     e.g. 00 FF FF FF
+36  BLENDWEIGHT   float4     e.g. 1.0 0.0 0.0 0.0
+52  TANGENT       float3
+64  BINORMAL      float3
= 76
```

> This corrected an existing bug as well as enabling v2. The previous table
> treated semantics 5 and 6 as four floats each, which put `TANGENT` at +64
> instead of +52 on every stride-76 mesh and pushed `BINORMAL` past the end of
> the vertex entirely, where it was silently dropped. 2,491 meshes were
> affected.

## Deliberately empty meshes

14 files carry a well-formed header that declares zero vertices — `*_break`,
`*_blocker` and some support beams. They are placeholders and bone-only
collision proxies, not corrupt files, and the parser reports them separately
from failures.

## Measured

| check | result |
|---|---|
| meshes parsed | 8,286, **0 failures** (14 declare no geometry on purpose) |
| version 2 | 2,719 |
| version 3 | 5,567 |
| triangles | 14,475,118 |
| TLV walks ending exactly on EOF | 8,286 of 8,286 |
| strides solved exactly | 8,286 of 8,286 |
| unknown material type codes | none |
| face sets | 11,689 |
| face sets whose material index is out of range | **0** |
| meshes whose face sets overlap | **0** |
| `baseTexture` references resolved through the mount | **98.88%** |
