# Census

What Grim Dawn actually ships, measured rather than assumed. Every figure on
the other pages comes from this run.

Installation: Grim Dawn (GOG) with Ashes of Malmouth (`gdx1`), Forgotten Gods
(`gdx2`), the bundled Crucible mods and both survival modes.

```bash
build/scanall.exe   "C:/GOG Games/Grim Dawn"
build/mediatest.exe "C:/GOG Games/Grim Dawn"
```

## Archives

**73 archives, 51,877 entries, all ARC version 3, all entries LZ4-chunked.**

| location | archives |
|---|---|
| `resources/` | 28 |
| `gdx1/resources/` | 12 |
| `gdx2/resources/` | 13 |
| `mods/survivalmode/resources/` | 10 |
| `survivalmode1/resources/` | 5 |
| `survivalmode2/resources/` | 4 |
| `database/` | 1 |

> Only the 28 under `resources/` are the base game. Scanning just that
> directory is what previously hid every MSH version 2 file — they are almost
> all expansion art.

## Entries by extension

| extension | count |
|---|---|
| `.tex` | 16,385 |
| `.txt` | 10,878 |
| `.msh` | 8,286 |
| `.wav` | 6,733 |
| `.pfx` | 3,668 |
| `.anm` | 3,139 |
| `.tpl` | 781 |
| `.cnv` | 480 |
| `.fnt` | 420 |
| `.qst` | 391 |
| `.lua` | 274 |
| `.ssh` | 271 |
| `.ogg` | 134 |
| `.map` | 22 |
| `.def` | 12 |
| (none) | 3 |

## Container versions

| magic | version | count |
|---|---|---|
| `TEX` | 2 | 16,385 |
| `MSH` | 3 | 5,567 |
| `MSH` | 2 | 2,719 |
| `ANM` | 2 | 3,139 |
| `SSH` | 4 | 271 |

No other magic or version appears on any entry.

## Decode results

| asset | count | failures | notes |
|---|---|---|---|
| archive entries | 51,877 | **0** | |
| meshes | 8,286 | **0** | 14 declare no geometry on purpose |
| textures | 16,385 | **0** | |
| shaders | 271 | **0** | all carry a DirectX11 profile |
| sound | 6,867 | **0** | 932.6 minutes |
| video frames | 3,956 | **0** | `video/Intro.ogg` |

## Detail

**Meshes** — 14,475,118 triangles. Vertex declarations:

| declaration | stride | meshes |
|---|---|---|
| `0,4,1,2,3` | 56 | 5,429 |
| `0,4,1,6,5,2,3` | 76 | 2,491 |
| `0,4,1,14,2,3` | 60 | 314 |
| `0,4,1,14,6,5,2,3` | 80 | 52 |

**Textures** — 96,241 mip levels, 11,569 with alpha:

| format | count |
|---|---|
| RGB32 | 6,606 |
| DXT1 | 4,290 |
| DXT5 | 3,669 |
| DXT3 | 1,294 |
| RGB24 | 526 |

**Sound**:

| codec | count |
|---|---|
| PCM 16-bit | 6,544 |
| PCM 24-bit | 187 |
| PCM 8-bit | 2 |
| Ogg Vorbis | 134 |

**Shaders** — 4,807 DXBC blobs across 271 files, ~30 per file.

## Databases

The `.arz` files sit outside the archives, one per content pack.

| file | records | fields | strings |
|---|---|---|---|
| `database/database.arz` | 33,204 | 9,456,748 | 80,147 |
| `gdx1/database/GDX1.arz` | 18,409 | 7,069,905 | 56,746 |
| `gdx2/database/GDX2.arz` | 16,264 | 5,242,476 | 55,904 |
| `mods/survivalmode/database/SurvivalMode.arz` | 3,177 | 1,165,133 | 13,893 |
| `survivalmode1/database/SurvivalMode1.arz` | 1,007 | 363,989 | 7,294 |
| `survivalmode2/database/SurvivalMode2.arz` | 808 | 352,656 | 6,494 |

**72,869 records, 23,650,907 fields, 220,478 strings, 316 classes — 0
failures.** Field types: real 18,208,872, bool 3,006,810, string 1,244,399, int
1,190,826.

Their schema is `database/templates.arc`: 781 templates, 2,969 groups, 28,224
variables. Every record resolves a template, and those templates declare
23,435,952 of the 23,650,907 fields (99.09%).

## Textual entries

These need no decoder — they show in the preview pane as they are.

| extension | count | leading bytes |
|---|---|---|
| `.txt` | 10,878 | varies |
| `.tpl` | 781 | `Grou` |
| `.lua` | 274 | `/*` |
| `.def` | 12 | `Lang` / `lang` |
| (none) | 3 | `<h1>` — HTML |

## Not yet decoded

All binary. See [UNDECODED.md](UNDECODED.md), and [ANM.md](ANM.md) for the one
with the most established.

| extension | count | magic | version |
|---|---|---|---|
| `.pfx` | 3,668 | none (`PFX1` after the name) | 101 |
| `.anm` | 3,139 | `ANM` | 2 |
| `.cnv` | 480 | `CNV ` | 5, 6 |
| `.fnt` | 420 | `FNTD`, `FNTX` | 1, 2 |
| `.qst` | 391 | `QST2` | 9 |

`.map` used to be on this list. Its head, region minimaps and object placements
are decoded now — 22 files, 38 minimaps, 102,023 placements — with the terrain
and sector data still undecoded. See [MAP.md](MAP.md).
