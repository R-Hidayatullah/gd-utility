# Grim Dawn asset formats

Complete descriptions of every container this project reads, recovered from
`Engine.dll` and validated against every file the game ships. Each page states
what is proven, what is inferred, and what is still unknown.

| Page | Format | Status |
|---|---|---|
| [ARC.md](ARC.md) | `.arc` archive container, and the LZ4 block inside it | complete |
| [ARZ.md](ARZ.md) | `.arz` record database | complete |
| [DBR.md](DBR.md) | `.dbr` records — the text form of an `.arz` record | complete |
| [TPL.md](TPL.md) | `.tpl` templates — the schema behind every record | complete |
| [TEX.md](TEX.md) | `.tex` textures | complete |
| [MSH.md](MSH.md) | `.msh` meshes, versions 2 and 3 | geometry and materials complete; 2 sections undecoded |
| [SSH.md](SSH.md) | `.ssh` shader collections | container complete; technique table undecoded |
| [AUDIO.md](AUDIO.md) | `.wav` and `.ogg` sound | complete |
| [OGG.md](OGG.md) | the Ogg container | complete |
| [THEORA.md](THEORA.md) | Theora video | complete |
| [MAP.md](MAP.md) | `.map` level maps | head, minimaps and placements; terrain undecoded |
| [ANM.md](ANM.md) | `.anm` animations | header only, **not decoded** |
| [UNDECODED.md](UNDECODED.md) | `.pfx`, `.cnv`, `.fnt`, `.qst` | headers only, **not decoded** |
| [CENSUS.md](CENSUS.md) | what the game actually ships, measured | — |

The database is three formats describing one thing, so read them together:
[ARZ.md](ARZ.md) is the container, [DBR.md](DBR.md) is what a record is, and
[TPL.md](TPL.md) is what gives its fields meaning.

## How these were established

Two kinds of evidence, and the pages say which is which:

**Recovered from the binary.** Field order and semantics read out of
`Engine.dll` in IDA. `../../gd_re/ASSETS.md` maps the subsystems and gives the
entry points worth breakpointing.

**Established by census.** Where the binary is unclear or a field's meaning is
ambiguous, the claim is turned into a prediction and checked against all 51,877
shipped entries. A layout that is wrong almost never survives that: a mistaken
field width makes some file's structure fail to add up. The tools under
`../tools/` are those censuses, and each page names the one that backs it.

The strongest form of this argument appears in [MSH.md](MSH.md), where the
vertex element widths are not stored in the file at all and had to be solved
from the strides.

## Reproducing every check

```bash
cd ..
build/scanall.exe   "C:/GOG Games/Grim Dawn"     # archives, meshes, textures, shaders
build/mshscan.exe   "C:/GOG Games/Grim Dawn"     # mesh TLV census, by version
build/semscan.exe   "C:/GOG Games/Grim Dawn"     # vertex element widths and contents
build/arztest.exe   "C:/GOG Games/Grim Dawn"     # every database record, and its template
build/mediatest.exe "C:/GOG Games/Grim Dawn"     # every .wav and .ogg
build/mediatest.exe --frames "C:/GOG Games/Grim Dawn/video/Intro.ogg" 12 out/
```

`arztest --find <file.arz> <substring>` prints one record as annotated text,
which is the quickest way to see the database, template and record formats
working together.

All figures quoted across these pages come from those runs against Grim Dawn
with both expansions, the bundled mods and the survival modes installed: 73
archives and 51,877 entries, plus 6 databases and 72,869 records.
