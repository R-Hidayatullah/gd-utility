# gd_arc_browser

Win32 / C++20 browser and asset viewer for Grim Dawn. A tree of the parsed
archive or database structure on the left, and a tabbed pane on the right:

| Tab | Shows |
|---|---|
| **Preview** | the asset itself, in a viewer chosen by what the payload turns out to be |
| **Structure** | what was parsed — entry metadata, header fields, the annotated record, the map's recognised sections |
| **References** | every asset this thing names, each one openable in place |
| **Hex** | the raw bytes, always |

`Ctrl+1`..`Ctrl+4` switch tabs; the divider drags.

Open a single archive, or **`Ctrl+Shift+O` to open a folder** and browse the
whole install as one tree — see [Mounting a whole install](#mounting-a-whole-install).

| Asset | Viewer |
|---|---|
| `.tex` textures | decoded and drawn over a checkerboard, wheel zoom, drag pan |
| `.msh` meshes | D3D11 viewer, free rotation with no pole and no limit, one submesh per face set with its own textures and blend mode |
| `.ssh` shaders | the collection read out: profiles, parameter table, style names, and every program with its constant bindings |
| `.map` levels | placements plotted top-down and coloured by kind, region minimaps, pan and zoom |
| `.wav` sound | decoded to PCM and played in the window, with a waveform and transport |
| `.ogg` sound | Ogg Vorbis, same player |
| Theora video | decoded in the window, picture and soundtrack together |
| `.qst` quests | the task / objective / event tree, every condition and action with its fields and file offsets, and the localised text |
| `.cnv` conversations | the dialogue tree with each step's text inlined, jumps resolved, and the conditions and actions on every step |
| `.fnt` fonts | the glyph atlas decoded and drawn in the texture viewer, with the style, metric and kerning tables beside it |
| `.pfx` particle effects | every emitter, its property bag, and a sparkline for each of its 26 animation curves |
| `.anm` animations | the skeleton, every track's keyframes, and the trailing event script |
| `.arz` database | record tree, the `.dbr` text, and the annotated form beside it |
| text, everything else | rendered text plus full hex |

The LZ4, DDS/DXT, MSH, SSH, DXBC-reflection, RIFF/WAVE, Ogg and Theora decoders
are all written from scratch, so the only libraries are Win32 ones. The single
vendored file is `src/third_party/stb_vorbis.c` (public domain), which decodes
Vorbis; writing a second entropy-coded audio codec by hand would not have taught
anything the Theora work did not.

**Every format is documented in full under [`docs/`](docs/)** — layout, how each
field was established, and what is still unknown. The summaries below are the
short version.

| | |
|---|---|
| [docs/ARC.md](docs/ARC.md) | archive container and its LZ4 block |
| [docs/ARZ.md](docs/ARZ.md) | record database |
| [docs/DBR.md](docs/DBR.md) | records -- the text form of an .arz record |
| [docs/TPL.md](docs/TPL.md) | templates -- the schema behind every record |
| [docs/TEX.md](docs/TEX.md) | textures |
| [docs/MSH.md](docs/MSH.md) | meshes, versions 2 and 3 |
| [docs/MAP.md](docs/MAP.md) | level maps — head, minimaps and placements |
| [docs/SSH.md](docs/SSH.md) | shader collections |
| [docs/AUDIO.md](docs/AUDIO.md) | `.wav` and `.ogg` sound |
| [docs/OGG.md](docs/OGG.md) | the Ogg container |
| [docs/THEORA.md](docs/THEORA.md) | Theora video |
| [docs/ANM.md](docs/ANM.md) | animations — header only, not decoded |
| [docs/QST.md](docs/QST.md) | quests — decoded from `Game.dll`'s loader |
| [docs/CNV.md](docs/CNV.md) | conversations — the dialogue tree |
| [docs/FNT.md](docs/FNT.md) | fonts — atlas metrics, kerning, and the TrueType wrapper |
| [docs/PFX.md](docs/PFX.md) | particle effects — emitters, property bags and curves |
| [docs/ANM.md](docs/ANM.md) | animations — tracks, keyframes and events |
| [docs/UNDECODED.md](docs/UNDECODED.md) | how each format was recovered, and what is still unknown |
| [docs/CENSUS.md](docs/CENSUS.md) | what the game ships, measured |

## Build

CMake, with MinGW-w64 (what this was developed and tested with) or MSVC. The
build is two configurations and one convenience target:

```bash
cmake -B build-release -S . -DCMAKE_BUILD_TYPE=Release && cmake --build build-release
```

```bash
cmake -B build-debug -S . -DCMAKE_BUILD_TYPE=Debug && cmake --build build-debug
```

On a multi-config generator (Visual Studio, Ninja Multi-Config) name the
configuration at build time instead:

```bash
cmake -B build -S . && cmake --build build --config Release
```

Targets:

| Target | What it builds |
| --- | --- |
| `gd_arc_browser` | the GUI browser |
| `gd_core` | the format layer, static -- every parser, no window code |
| `tools` | all 17 console harnesses at once |
| `arctest`, `sshtest`, ... | one harness on its own |

`gd_core` is what keeps the harnesses honest: the tool that verifies a format
links the same parser the browser uses, so there is no second copy to drift.

## Run

```bash
build-release/gd_arc_browser.exe "C:/GOG Games/Grim Dawn/resources/Items.arc"
build-release/gd_arc_browser.exe "C:/GOG Games/Grim Dawn/database/database.arz"
build-release/gd_arc_browser.exe "C:/GOG Games/Grim Dawn/video/Intro.ogg"
build-release/gd_arc_browser.exe "C:/GOG Games/Grim Dawn"          # the whole install
```

Without an argument it opens empty; **File > Open** or Ctrl+O loads an archive,
a record database, or any loose asset — a map, texture, mesh, sound or video
extracted earlier opens in the same viewer it would from inside an archive.
What it is gets sniffed, not taken from the extension — an `.arz` has no magic
at all, so it is recognised by its tables having to account for the file exactly.

Opening a database gives a tree of its records. Selecting one shows the `.dbr`
text in **Preview** and, in **Structure**, the same record annotated with each
field's declared type and description from the template it names.

**File > Extract selected** writes the highlighted file — or, for a database
record, the plain `.dbr` text it was compiled from. **Extract all** writes the
whole archive to a folder you pick, recreating the directory structure.

## References

A record is mostly pointers: `bitmapName` names a `.tex`, `meshName` a `.msh`,
`sound` a `.wav`, and half the rest name other records. The **References** tab
lists every one of them, marks the ones that resolve, and opens whichever is
double-clicked — a record by selecting it in the tree, an asset by decoding it
into the Preview tab then and there.

Art does not live in the database, so the first reference followed mounts every
archive in the install — `resources/`, both expansions, both survival modes and
each mod's own `resources/` — into one namespace, the way
`FileSystem::AddSourceArchive` does in the engine. That is 73 archives and six
databases, 114,976 paths, mounted in under two seconds; they are memory mapped,
so it costs an index rather than the bytes. **File > Mount alongside the open
archive** does it up front and reports what it found.

The part worth getting right is the mount point. An archive stores its entries
*relative* to one rather than as full paths: `Creatures.arc` holds
`enemies/prawn/prawna01.msh` and a record asks for
`creatures/enemies/prawn/prawna01.msh`. `FileSourceArchive::Attach` takes the
archive and that mount point as two separate arguments, and the mount point is
the archive's own name under whatever namespace it sits in — `resources/`
archives mount at the root, so `Creatures.arc` is `creatures/`, while
`database/templates.arc` is `database/templates/`. Which is also why the
expansions overlay the base game rather than sitting beside it: same archive
name, same mount point.

`tools/reftest.cpp` is the census that checks this, over every record in the
base database:

| check | result |
|---|---|
| records naming at least one asset | 33,204 of 33,204 |
| references found | 276,193 |
| resolved to a record | 177,287 |
| resolved to a file in a mounted archive | 96,863 |
| unresolved | 2,043 (**0.74%**) |

The 0.74% are real dead ends, not lookup failures: paths into a `diablotextures/`
and a `sandbox/` folder that the game does not ship, and expansion records the
base database does not contain. Every extension resolves above 96%, and `.tpl`,
`.ssh`, `.cnv` and `.ogg` at 100%.

Meshes get the same treatment (their shader and every texture their materials
name), as do maps (every record they place) and plain text assets (`.tpl`
includes, `.lua` requires, and the paths inside `.txt` tag files).

## Mounting a whole install

**File > Open folder or game install** (`Ctrl+Shift+O`), or just pass a folder
on the command line, and everything below it is mounted into one namespace and
browsed as a single tree — no picking through 73 archives to find where an
asset lives.

```
C:/GOG Games/Grim Dawn
├── Textures  (24,113, 4.2 GB)
│   └── creatures/
│       └── defenses/
│           └── banner01a_dif.tex        source: Creatures.arc
├── Meshes ...
└── Database records ...
```

Three kinds of source are mounted:

| source | appears as |
|---|---|
| every `.arc` | its entries, at the archive's mount point |
| every `.arz` | its records, at their own `.dbr` paths, still shown with their fields and their template |
| loose files | their path relative to the folder |

Selecting anything says which source it came from. Point it at a mod, or at a
folder of previously extracted files, and it takes whatever is there — an
install just happens to be the case with the most in it.

| check | result |
|---|---|
| archives mounted | 73 |
| databases mounted | 6 |
| paths | 114,976 |
| total assets | 11.7 GB |
| mount and tree build | 1.9 s, 117,112 tree nodes |

The expansions overlay the base game rather than sitting beside it, because the
same archive name means the same mount point — and the walk up to the install
root deliberately keeps going past `gdx2/`, which is itself shaped like an
install. Stopping at the first match mounts only the expansion, and a mesh in
`gdx2/resources/Creatures.arc` naming a base game texture then resolves against
nothing.

## The tree

```
Items.arc
├── Header  (0x000 - 0x800)      each field, its offset, and what it means
│   ├── magic          = "ARC"        @0x00
│   ├── version        = 3            @0x04
│   └── ...
├── Tables                       the three TOC tables
│   ├── Chunk table   N x 12 B
│   ├── Name table    N B
│   └── Entry table   N x 44 B
└── Files (6691)
    └── Textures (3120, 402.1 MB)
        └── items/
            └── ...
```

Selecting a **structural** node points the Hex tab at the archive itself and
highlights that byte range, with the field/table layout in Structure. Selecting
a **file** decompresses it: Preview opens it in whichever viewer fits, Structure
holds the entry metadata and what the parser made of the payload, and Hex shows
the decompressed bytes.

An `.arz` gets the same treatment. Its tree is the header, the record table, the
string table and the footer, then every record grouped by the directory of the
`.dbr` path it was compiled from.

Categories follow the engine subsystems that load each format — see
`../gd_re/ASSETS.md`.

## Format

ARC version 3, recovered from `Engine.dll` (`GAME::Archive::OpenRead` and the
TOC reader it calls). See `src/arc.hpp` for the annotated layout.

```
0x000   header, 2048 bytes
        +0x00 u32 magic "ARC\0"      +0x10 u32 chunkTableSize
        +0x04 u32 version (3)        +0x14 u32 nameTableSize
        +0x08 u32 fileCount          +0x18 u32 tocOffset
        +0x0C u32 chunkCount
0x800   payload: LZ4 blocks
tocOffset
        chunkCount x 12   chunk records  {offset, compressedSize, decompressedSize}
        nameTableSize     path blob, indexed by nameOffset/nameLength
        fileCount  x 44   file entries
```

File entry, 44 bytes on disk (64 in memory — the engine indexes with `<<6` and
keeps runtime pointers in the tail):

```
+0x00 u32 type              1 = stored, 3 = LZ4; bit 0 marks a live entry
+0x04 u32 offset            +0x1C u32 chunkCount
+0x08 u32 compressedSize    +0x20 u32 chunkIndex
+0x0C u32 decompressedSize  +0x24 u32 nameLength
+0x10 u32 crc               +0x28 u32 nameOffset
+0x14 u64 fileTime          (Windows FILETIME)
```

A chunk whose compressed and decompressed sizes are equal is stored raw;
otherwise it is a bare LZ4 block (no frame header, no checksum).

## Verification

`tools/arctest.cpp` is a console harness over the same parser:

```bash
cmake --build build-release --target arctest
build-release/arctest.exe "C:/GOG Games/Grim Dawn/resources/Items.arc" --verify
```

`--assets` additionally parses every mesh, shader and texture in an archive.

`tools/scanall.cpp` is the wider sweep: it walks **every** archive under a game
root, not just `resources/`, which is how the expansions and the bundled mods
get covered. `tools/mediatest.cpp` does the same for sound and decodes a video,
`tools/maptest.cpp` parses every `.map` in an archive, `tools/reftest.cpp`
checks that the references a database names actually resolve, and
`tools/mattest.cpp` does the same for every mesh material:

```bash
cmake --build build-release --target tools
```

```bash
build-release/scanall.exe   "C:/GOG Games/Grim Dawn"
build-release/arztest.exe   "C:/GOG Games/Grim Dawn"
build-release/mediatest.exe "C:/GOG Games/Grim Dawn"
build-release/mediatest.exe --frames "C:/GOG Games/Grim Dawn/video/Intro.ogg" 12 out/
build-release/maptest.exe   "C:/GOG Games/Grim Dawn/resources/Levels.arc" --all
build-release/reftest.exe   "C:/GOG Games/Grim Dawn"
build-release/mattest.exe   "C:/GOG Games/Grim Dawn"
```

Run across all 73 shipped archives (base game, both expansions, the bundled
mods and the survival modes):

| check | result |
|---|---|
| entries decompressed | 51,877, **0 failures** |
| meshes parsed | 8,286, **0 failures** (14 declare no geometry on purpose) |
| shaders parsed | 271, **all with a DirectX11 profile** |
| textures decoded | 16,385, **0 failures** |
| sound decoded | 6,867, **0 failures**, 932.6 minutes |
| `video/Intro.ogg` | 3,956 frames of 1920x1080 Theora, **0 failures** |
| maps parsed | 22, **0 failures**, 5.9 GB scanned |
| map heads landing on the constant that confirms them | 22 of 22 |
| region minimaps decoded | 38 |
| object placements recovered | 102,023 in 837 groups |
| record references resolved | 274,150 of 276,193 (**99.26%**) |
| mesh face sets with a valid material | 11,689 of 11,689 |
| mesh `baseTexture` references resolved | 98.88% |
| shader blocks tiling into three records | 271 of 271 |

And across the six `.arz` databases, which sit outside the archives:

| check | result |
|---|---|
| records decoded | 72,869, **0 failures**, 23,650,907 fields |
| records resolving a template | 72,869 of 72,869 |
| fields the template declares | 23,435,952 (**99.09%**) |

The map figures are new: `.map` was one of the five formats this project had
only a header for. What it has now is the head, the region minimaps and every
object placement — see [docs/MAP.md](docs/MAP.md), including what it still does
not have and why.

## Asset formats

All recovered from `Engine.dll` and validated against every shipped archive.

**`.tex`** — a 12 byte wrapper around a DDS whose magic is `DDSR`, not `DDS `:

```
+0  "TEX" u8 version(2)   +4 u32 mip bias   +8 u32 payload size   +12 DDS
```

Across the 16,385 shipped textures: RGB32 6606, DXT1 4290, DXT5 3669, DXT3 1294,
RGB24 526. The DDS channel masks are all written as zero, so the uncompressed
formats are identified by bit count and read in D3D's BGRA order.

**`.msh`** — a TLV stream, `"MSH" ver | { u32 id, u32 size, u8 body[size] }*`:

| id | contents |
|---|---|
| 0 | source asset: `u32 len, char path[len]`, the `.mif` it was compiled from |
| 2 | LOD / material remap table, not decoded |
| 3 | attach point script, a plain-text `AttachPoint { name = "..." }` block |
| 4 | `u32 elemCount, stride, vertexCount`, `u32 semantic[elemCount]`, vertex data |
| 5 | `u32 triangleCount, faceSetCount`, `u16 index[3*tri]`, face set records |
| 6 | named nodes: `u32 count`, then `char name[32]` and 56 bytes each |
| 7 | materials: shader path, then named params (7=string, 8=float2, 9=float3, 10=float) |
| 8 | bones: `u32 count`, then `char name[32]` and a 4x4 float matrix each |
| 10 | bounding box, `float3 min, float3 max` |
| 13 | header flags, always `{1, 0}` |

A face set is `u32 materialIndex, startTriangle, triangleCount`, six floats of
per-set bounds, then `u32 boneCount` and its bone list.

**Versions 2 and 3 are the same format.** v2 accounts for 2,719 of the 8,286
shipped meshes, mostly expansion art, and differs only in the stamp: every one
of them walks its TLV chain to the exact end of file and produces the same four
vertex declarations v3 does. `tools/mshscan.cpp` is the census that shows it.

Section 4 stores a semantic id per element and no size, so the byte widths had
to be recovered. Four declarations appear across the shipped meshes, which
over-determines the three unknowns; exactly one table makes all 8,286 strides
add up:

| semantic | | width |
|---|---|---|
| 0 | POSITION | 12, `float3` |
| 1 | NORMAL | 12, `float3` |
| 2 | TANGENT | 12, `float3` |
| 3 | BINORMAL | 12, `float3` |
| 4 | TEXCOORD | 8, `float2` |
| 5 | BLENDWEIGHT | 16, `float4` |
| 6 | BLENDINDICES | 4, `ubyte4` |
| 14 | COLOR | 4, packed BGRA |

| declaration | stride | count |
|---|---|---|
| `0,4,1,2,3` | 56 | 5,429 |
| `0,4,1,6,5,2,3` | 76 | 2,491 |
| `0,4,1,14,2,3` | 60 | 314 |
| `0,4,1,14,6,5,2,3` | 80 | 52 |

The content confirms what the widths mean: semantic 5 holds four floats summing
to 1 on 99.2% of 9.8M vertices, semantic 6 holds four bytes that never take a
value between `0x1B` and the `0xFF` filler, and semantic 14 is always
`0xFFrrggbb`. `tools/semscan.cpp` reruns those checks.

This also fixes the meshes that *did* parse: the previous table treated
semantics 5 and 6 as four floats each, which put TANGENT and BINORMAL at the
wrong offsets on every stride-76 mesh, and pushed BINORMAL off the end of the
vertex entirely.

**`.ssh`** — a multi-profile shader collection:

```
"SSH" ver(4)
repeat: u32 nameLen, char name[nameLen], u32 blockSize, u8 block[blockSize]
```

Shipped profiles are GeForce3/4/5/6, R200, Radeon9000, **DirectX11** and
XBoxOne. The legacy profiles hold D3D9 token streams; the DirectX11 block holds
real DXBC compiled as `vs_5_0` / `ps_5_0`, which D3D11 consumes directly. All
271 shaders carry a DirectX11 profile, 4,807 DXBC blobs in total.

## Level maps

`.map` was one of the five formats this project had only a header for. Three
things in it are decoded now — the head, the region minimaps, and every object
placement — and the Preview tab draws the last two.

```
head        "MAP" u8 9, u32 unk, u32 27, u32 unk, u32 questCount,
            questCount x length-prefixed quest paths, then the constant 17
minimap     u16 w, u16 h, u16 32, then w*h BGRA
placements  u32 nameCount, nameCount x record path, u32 instanceCount,
            instanceCount x { u32 nameIndex, float rot[9], float pos[3], u32 }
```

The quest list is what confirms the head: reading exactly `questCount` strings
lands on the constant 17 in all 22 shipped maps, from the main menu (0 quests)
to the gdx2 world (399). The other two are found by signature, and both
signatures are strict enough that nothing false gets through — every alpha byte
of a minimap is 0 or 255, and every row of every placement's orientation matrix
is unit length. Loosening the second one to a sample of eight records instead of
all of them put 386 false groups and world bounds of `±1e38` into `world001.map`.

The viewer plots placements top-down in world XZ, coloured by what kind of
record each one places — terrain, flora, buildings, props, creatures, lights,
effects. Hovering names the record under the cursor, the number keys toggle a
kind, `Tab` switches to the region minimaps, `[` and `]` step through groups,
`A` overlays every group and `F` fits.

Placement coordinates are region-local: every group's positions fall in roughly
`0..150` on each axis whether the file is the 1 MB main menu or the 2 GB gdx2
world, so one group is one region and the transform that places a region in the
world is in a part of the format that is still undecoded. That is why the viewer
shows one group at a time and says which.

**What is not decoded:** terrain lattices, sector layers, navigation. On
`world001.map` the recognised structures are 0.2% of the file. The viewer says
so on screen rather than presenting the placements as if they were the level.
[docs/MAP.md](docs/MAP.md) has the whole of it, including where to look next.

## Sound and video

Everything playable is decoded in-process and played through `waveOut`, so
playback no longer depends on what codecs the system happens to have.

**Sound.** The 6,733 `.wav` files are all RIFF/WAVE PCM: 6,544 at 16 bits, 187
at 24 and 2 at 8. The 24-bit ones are why this converts to 16-bit PCM itself
rather than handing the buffer to `PlaySound`, which the default wave mapper
often refuses at that depth. The 134 `.ogg` files are Vorbis.

**Video.** `video/Intro.ogg` is 1920x1080 Theora and 48 kHz stereo Vorbis
multiplexed in an Ogg container, behind an Ogg Skeleton stream, written by
libtheora 0.27. Windows has no Theora codec and the game does not install one --
the engine carries its own -- so the decoder here is written from the Theora I
specification:

```
ogg.cpp      pages -> per-stream packets, with the CRC checked on every page
theora.cpp   VP3.2: coded block flags, macro block modes, motion vectors,
             block-level qi, DCT token unpacking, DC prediction, dequantisation,
             the integer IDCT, reconstruction and the loop filter
video.cpp    seeking by keyframe, and Y'CbCr 4:2:0 -> BGRA
```

Two conventions from the specification are kept literally, because departing
from either makes every formula need a mental translation: planes are stored
bottom-up, and blocks are numbered in *coded order* -- plane by plane, super
block by super block, then along a Hilbert curve inside each super block. Macro
blocks are traversed in their own coded order, which is a smaller Hilbert curve;
walking them in raster order instead still reads the right *number* of bits and
so looks fine for a frame or two, then desynchronises the whole stream.

The soundtrack is a second logical stream inside the same file, which a plain
Vorbis decoder will not read out of a multiplexed Ogg. `ogg_remux` rebuilds it
as its own bitstream first, which is also why the Ogg layer writes pages as well
as reads them.

A decode that has gone wrong is worth catching loudly, so `decode()` fails a
packet that leaves 8 or more bits unread: the encoder pads to a byte boundary
and nothing follows, so anything more means the two sides disagreed earlier and
the picture would be quietly wrong rather than obviously so. All 3,956 frames
of the shipped intro pass that check.

## Meshes, submeshes and materials

A `.msh` is one vertex buffer and one index buffer split into **face sets** —
submeshes — each naming a material. That has always been read correctly; what
was wrong was everything downstream of it. `tools/mattest.cpp` is the census
that settled it, over all 8,253 shipped meshes:

| check | result |
|---|---|
| face sets | 11,689 |
| whose material index is out of range | **0** |
| meshes whose face sets overlap | **0** |
| meshes with more than one material | 1,812 (up to 13 face sets) |
| `baseTexture` references | 10,933, **98.88% resolve** |

So the submesh structure is sound: the face sets tile the triangle list exactly
and every material index lands. Three things were wrong above it, and all three
are fixed:

**Textures were looked up in the wrong place.** The old resolver tried the open
archive, then guessed that the first path component named a sibling archive —
which works inside `resources/` and fails everywhere else. A mesh in
`gdx2/resources/Creatures.arc` naming a base game texture went looking for
`gdx2/resources/items.arc`, which does not exist, and came back with nothing.
Lookups now go through the mounted namespace, so an expansion mesh that used to
show untextured comes up complete.

**Only one texture slot was bound.** Materials name four, and the census says
how often: `baseTexture` 10,933, `bumpTexture` 10,404, `glowTexture` 1,251,
`specTexture` 161. The built-in shader now takes all four — tangent-space
normal mapping off the bump map, a specular term, and glow added on top — so a
bumped surface stops reading flat and an emissive one stops reading dark.

**Every surface was drawn opaque.** Nothing in the `.msh` says otherwise
outright, but the material names its shader, and the 82 distinct shader names
are systematic: `effects/foliage` is a cutout, `standardblendedstatic` is alpha
blended, `distortadditivestatic` is additive. Those now pick the blend mode,
alpha test and depth-write behaviour, and the translucent face sets draw after
the opaque ones — which is the difference between a tree and a set of opaque
cards.

The viewer says what it did: *"3 submeshes, 7 of 8 textures"*, in the status bar
and in the Structure tab. A model that comes out untextured says so rather than
leaving you guessing.

## Game shaders (partial)

`View > Use game shaders` (F8) switches the mesh viewer from its built-in shader
to the one the material names. It is off by default, and still does not
rasterise — but the reason has narrowed considerably.

The `DirectX11` block of a `.ssh` turned out not to be an opaque header followed
by a pile of DXBC. It is three length-prefixed records that **tile the block
exactly in all 271 shipped shaders**:

| tag | contents |
|---|---|
| 1 | the shader programs and their DXBC |
| 0 | the parameter table |
| 2 | the style table |

`GraphicsShader2::Initialize` reads exactly that — it walks `{tag, size}` pairs
and dispatches three handlers — which is what confirmed the framing.

What that gives:

- **the parameter table**, parsing to the exact end of its record in 271 of 271
  files: each parameter's name, type and default. The type codes are the same
  enum `.msh` materials use, which is what ties a material's parameters to the
  shader's.
- **the programs**, 4,734 of them with their stage (2,321 vertex, 2,402 pixel)
  and their **constant bindings** — *write parameter `n` at byte `offset`,
  `size` bytes wide*. Constants can now be filled from the file rather than by
  matching reflected names against a hard-coded list.
- **the style names**: `ambientLightStyle` (in 149 files), `emissiveStyle`,
  `normal`, `postRenderStyle`, `depthMapStyle`. These are what
  `FindStyleByName` looks up.

What is still missing is a style's **body** — which programs a named style
actually runs. Unlike the framing above there is no tiling constraint to check a
reading against, so it is left undecoded rather than guessed. The viewer can
name every style but not yet select one, so it takes the first vertex/pixel
*pair* — one pass — instead of the first vertex and the first pixel program
independently, which could pair shaders that were never meant to run together.
Better, not finished.

Selecting a `.ssh` in the browser shows all of this: profiles, styles,
parameters, and every program with its bindings. [docs/SSH.md](docs/SSH.md) has
the layout and what closing the gap would take.

## Notes

- Archives are memory-mapped read-only, so opening a 1 GB archive costs a few
  MB of working set; only the selected entry is ever decompressed.
- The LZ4 decoder bounds-checks every read and write. Archives are untrusted
  input and a corrupt length field must not run off either buffer.
- Text preview is capped at 256 KB; the hex view always shows the full payload.
- The mesh viewer has no rotation limit. It carries the camera's whole basis
  instead of a yaw/pitch pair and turns that basis about its own axes, so every
  orientation is reachable, a drag moves the model the way the cursor moves
  whichever way the camera already points, and there is no pole to clamp short
  of. Right-drag (or shift-drag) rolls, the middle button pans, `R` restores the
  default view. The basis is re-orthonormalised after each turn, which is what
  keeps a long drag from drifting off the rotation group.
- The player pane takes space to toggle, arrows to seek five seconds, up and
  down for volume; the seek bar and the volume slider both take a drag. F5 and
  F6 do the same from the menu. Audio streams from a worker thread, so seeking
  and pausing take effect within one 32 ms block.
- Video decodes on demand: the picture is pulled at whatever time the soundtrack
  has reached, and seeking backwards replays from the preceding keyframe, since
  Theora frames are differential.
- **File > Open in external player** (F7) is still there for payloads no in-app
  decoder handles.
