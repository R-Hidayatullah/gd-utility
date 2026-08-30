# `.arz` — record database

Version 3. Six shipped files, 144 MB, 72,869 records: every item, skill,
monster, loot table and UI element in the game.

Recovered from `Engine.dll` — `LoadTableBinary::Deserialize` is the record
parser, reached from `Engine::GetDatabaseArchive` — and checked against all six.
See `../../gd_re/ASSETS.md` for the surrounding subsystem.

Implementation: [`../src/arz.hpp`](../src/arz.hpp),
[`../src/arz.cpp`](../src/arz.cpp).
Census: [`../tools/arztest.cpp`](../tools/arztest.cpp).

Related: [DBR.md](DBR.md) for what a record *is*, [TPL.md](TPL.md) for the
schema that gives its fields meaning.

## Layout

```
0x00                header, 24 bytes
0x18                record payloads, back to back, each a bare LZ4 block
recordTableStart    recordCount x variable-length entries
stringTableStart    u32 count, then u32 len + chars
EOF - 16            footer
```

### Header, 24 bytes

| offset | type | field | notes |
|---|---|---|---|
| `+0x00` | u16 | unknown | 2 on every shipped file |
| `+0x02` | u16 | version | 3 |
| `+0x04` | u32 | recordTableStart | absolute |
| `+0x08` | u32 | recordTableSize | |
| `+0x0C` | u32 | recordCount | |
| `+0x10` | u32 | stringTableStart | absolute |
| `+0x14` | u32 | stringTableSize | |

**There is no magic.** Nothing identifies an `.arz` by its first bytes, so the
reader validates it structurally instead: `recordTableStart + recordTableSize`
must equal `stringTableStart`, and `stringTableStart + stringTableSize + 16`
must equal the file size. Both hold on all six shipped databases, and a file
that satisfies both by accident is not a realistic concern.

### Record table

Variable length, because the class name is stored inline:

| type | field |
|---|---|
| u32 | nameIndex — into the string table, the record's `.dbr` path |
| u32 | classLength |
| char | className[classLength] |
| u32 | offset — from the **end of the header**, so add 24 |
| u32 | compressedSize |
| u32 | decompressedSize |
| u64 | fileTime — Windows `FILETIME` |

The class name repeats the record's own `Class` field and is empty on 5,814 of
the base database's records. 316 distinct class names across all six files.

### String table

```
u32 count
repeat count: u32 length, char text[length]
```

220,478 strings across the six databases. Record paths, every field name, and
every string value are indices into this table, which is why a 57 MB database
holds 9.4 million fields.

### Record payload

A bare LZ4 block — the same decoder the archives use, no frame header. The EXE
carries the string `Error decompressing database record: %d` at `0x1402C23D8`
for the failure path.

Decompressed, a record is a flat list of fields and nothing else:

```
u16 type
u16 count
u32 nameIndex        into the string table
u32 value[count]
```

| type | meaning |
|---|---|
| 0 | int |
| 1 | real — the u32 is a `float` bit pattern |
| 2 | string — the u32 is a string table index |
| 3 | bool |

No other type code appears in 23.6 million fields. There is no nesting and no
terminator: the fields tile the payload exactly, which is the check the parser
makes. A field framing that is off by a few bytes does not crash — it produces
plausible-looking nonsense — so the tiling check is what catches it.

`count` is 1 for 23,620,291 of 23,650,907 fields; the rest are arrays, which is
how a template's `class = "array"` variables are stored.

### Footer

The last 16 bytes, after the string table. **Meaning unknown.** They are not
covered by any table and are neither a plausible `FILETIME` nor an obvious
checksum of the preceding bytes. The reader exposes them so the hex view can
show them rather than pretending the file ends at the string table.

## Measured

Across all six shipped databases:

| check | result |
|---|---|
| databases | 6, all version 3 |
| records | 72,869, **0 failures** |
| fields | 23,650,907, all tiling their payload exactly |
| strings | 220,478 |
| classes | 316 distinct |
| unknown type codes | none |
| table arithmetic vs file size | exact on all 6 |

| file | records | fields | strings |
|---|---|---|---|
| `database/database.arz` | 33,204 | 9,456,748 | 80,147 |
| `gdx1/database/GDX1.arz` | 18,409 | 7,069,905 | 56,746 |
| `gdx2/database/GDX2.arz` | 16,264 | 5,242,476 | 55,904 |
| `mods/survivalmode/database/SurvivalMode.arz` | 3,177 | 1,165,133 | 13,893 |
| `survivalmode1/database/SurvivalMode1.arz` | 1,007 | 363,989 | 7,294 |
| `survivalmode2/database/SurvivalMode2.arz` | 808 | 352,656 | 6,494 |

Field types across all of them:

| type | fields |
|---|---|
| real | 18,208,872 |
| bool | 3,006,810 |
| string | 1,244,399 |
| int | 1,190,826 |

> The install ships `DBREditor.exe` and `AssetManager.exe` at the game root,
> which write and pack these officially. Worth checking against when changing
> this reader.
