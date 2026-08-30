# gd-utility

A research and reverse engineering project focused on Grim Dawn internals — file
formats, assets, data structures, and development tooling.

Two halves, and they feed each other: the reverse engineering recovers how the
engine reads a format, and the browser is where that understanding gets tested
against all 11.7 GB the game actually ships.

## Layout

| Path | What it is |
| --- | --- |
| [gd_arc_browser/](gd_arc_browser/) | the tooling — a GUI asset browser, a static format library, and 17 console harnesses |
| [gd_arc_browser/docs/](gd_arc_browser/docs/) | one document per file format, plus how each was recovered and what is still unknown |
| [gd_re/](gd_re/) | the reverse engineering — recovered symbols, types, subsystem maps and the IDA scripts that produce them |
| [gd_re/dump/](gd_re/dump/) | per-binary function, global, local and type dumps for `Engine.dll`, `Game.dll` and `Grim Dawn.exe` |
| [gd_re/scripts/](gd_re/scripts/) | the IDA and analysis scripts — naming, vtable recovery, batch decompilation, format probes |
| [gd_re/reports/](gd_re/reports/) | subsystem write-ups and decompiler output kept as evidence |

## Formats

Documented in [gd_arc_browser/docs/](gd_arc_browser/docs/): `.arc` archives,
`.arz` databases, `.tex` textures, `.msh` meshes, `.ssh` shader packs, `.map`
levels, `.qst` quests, `.cnv` conversations, `.fnt` fonts, `.pfx` particle
effects, `.anm` animations, and the `.wav`/`.ogg`/Theora media path.

[docs/UNDECODED.md](gd_arc_browser/docs/UNDECODED.md) is the honest ledger — how
each format was recovered, and what is still not understood.

## Build

```bash
cd gd_arc_browser
cmake -B build-release -S . -DCMAKE_BUILD_TYPE=Release && cmake --build build-release
cmake -B build-debug   -S . -DCMAKE_BUILD_TYPE=Debug   && cmake --build build-debug
```

Requires a C++20 compiler (MinGW-w64 or MSVC) and CMake 3.20+. See
[gd_arc_browser/README.md](gd_arc_browser/README.md) for targets and usage.

Prebuilt Debug and Release binaries are attached to each
[release](https://github.com/R-Hidayatullah/gd-utility/releases).

## What is not in this repository

Deliberately, and it is not an oversight:

- **IDA databases** (`.i64`, `.id0`, `.id1`, …). Hundreds of megabytes of
  working state that carries the disassembled game code. The scripts in
  `gd_re/scripts/` regenerate the analysis from your own copy of the binaries.
- **The game's binaries** (`Engine.dll`, `Game.dll`, `Grim Dawn.exe`) and
  **any extracted asset**. Grim Dawn is Crate Entertainment's. Format notes and
  parser source are research; shipping their data would be redistribution.
- **Build output.** Reproduce it with the commands above.

Everything else — every note, dump, script and report — is tracked on purpose.
The research *is* the repository.

## Licence

[MIT](LICENSE) for the code and notes in this repository. It covers none of
Grim Dawn's own content, which remains Crate Entertainment's.
