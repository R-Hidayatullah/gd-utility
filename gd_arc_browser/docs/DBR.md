# `.dbr` — database records

**A `.dbr` is a record. An `.arz` is a bag of them.** They are the same data in
two forms, and the game ships only the packed one.

- The editor (`DBREditor.exe`) reads and writes `.dbr` as text.
- `AssetManager.exe` compiles them into the `.arz` the game loads.
- **Zero `.dbr` files exist anywhere in the install** — the whole install was
  checked. Every record lives inside one of the six `.arz` databases.

So there is no separate `.dbr` format to decode: [ARZ.md](ARZ.md) describes the
container and the packed field encoding, [TPL.md](TPL.md) describes the schema,
and this page describes the text form the two ends convert to and from.

Implementation: `Database::to_dbr` and `Database::dump` in
[`../src/arz.cpp`](../src/arz.cpp).

## The text form

One field per line, comma-terminated, values separated by semicolons:

```
templateName,database/templates/weapon_sword.tpl,
Class,WeaponMelee_Sword,
FileDescription,Cave Troll Bone Sword,
actorHeight,0.5,
augmentSkillName1,records/skills/playerclass03/pox1.dbr,
offensivePhysicalMin,12;18;24,
```

That is the whole syntax. There is no quoting, no escaping and no nesting — a
value containing a comma or semicolon simply cannot occur, and none does.

The trailing comma on every line is not a separator, it is a terminator; the
editor writes it and the compiler expects it.

## Fields every record carries

| field | notes |
|---|---|
| `templateName` | the `.tpl` that declares this record's fields |
| `Class` | repeated in the record table entry of the `.arz` |
| `FileDescription` | the human-readable name |

`templateName` is what makes a record interpretable: on its own a record is
just names and numbers, and the template supplies each field's declared type,
its group and its documentation.

## Reading a record

The browser resolves the template automatically when a record is selected and
annotates each field with what the schema says about it:

```
// Skill Augment
augmentSkillLevel1,2,                                   // int[]
augmentSkillName1,records/skills/playerclass03/pox1.dbr,// file_dbr
```

The `// Group` headings and the type comments come from the template, not the
record. **File > Extract selected** on a record writes the plain `.dbr` text
without them, which is the form the editor and every modding tool expect.

## Cross-references

Records reference each other, and the rest of the game's assets, by path:

| template type | points at |
|---|---|
| `file_dbr` | another record — skills, loot tables, item sets |
| `file_tex` | a texture inside `Textures.arc` or a sibling |
| `file_msh` | a mesh |
| `file_anm` | an animation |
| `file_snd`, `file_wav,ogg` | sound |
| `file_qst`, `file_cnv` | quests and conversations |
| `file_pfx`, `file_ssh`, `file_fnt`, `file_lua`, `file_txt` | the rest |

5,524 of the 28,224 template variables are `file_dbr`, so the database is
mostly a graph of records pointing at other records.

## Measured

| check | result |
|---|---|
| `.dbr` files on disk | 0 — the format exists only inside `.arz` |
| records round-tripped to text | 72,869, **0 failures** |
| records whose `templateName` resolves | 72,869 of 72,869 |
| fields their template declares | 23,435,952 of 23,650,907 (**99.09%**) |

The 0.91% a template does not declare are fields a record still carries after
the variable was dropped from the schema. They decode fine; there is simply no
declaration to annotate them with.
