# `.qst` — quests

391 files, all `"QST2"` version 9. **Decoded.** Every record in every shipped
quest is accounted for, and the browser reads them out.

| check | result |
|---|---|
| files parsed | 391 of 391 |
| records tiling the file exactly | **391 of 391** |
| task records landing on the declared localisation offset | **391 of 391** |
| tasks / objectives / conditions+actions recovered | 729 / 902 / 9,110 |
| condition and action classes named from the game's own symbols | 12 of 26, 17 of 27 |

Nothing here is inferred from the shape of the data. The layout is read out of
`Game.dll`'s own loader, and the two independent checks above are what confirm
the reading: the records have to consume each file exactly, and they have to
stop on an offset written in the header that **the loader itself never reads**.

`tools/qsttest.cpp` is the census that produces the table:

```bash
g++ -std=c++20 -municode -O2 -Isrc tools/qsttest.cpp src/qst.cpp src/arc.cpp \
    -o build/qsttest.exe -static -static-libgcc -static-libstdc++ -lshell32 -lole32

build/qsttest.exe "C:/GOG Games/Grim Dawn"
build/qsttest.exe "C:/GOG Games/Grim Dawn" --dump sq_roverrescue
```

## Where it came from

Quests are game logic, so the classes live in `Game.dll` under `GAME::`, not in
`Engine.dll`. Addresses are RVAs into the shipped 64-bit `x64/Game.dll`
(image base `0x180000000`), and match
`../../gd_re/dump/Game/functions/quest.json`.

| RVA | Symbol |
|---|---|
| `00367D90` | `Quest2::Load(BinaryReader&, Language)` — the entry point |
| `0036CD60` | `Quest2Task::Read(BinaryReader&, int&, int version)` |
| `00369760` | `Quest2Objective::Read(BinaryReader&, int&)` |
| `003692E0` | `Quest2Event::Read(BinaryReader&, int&)` |
| `003A5440` | `ScriptableConditionCollection::Read(count, BinaryReader&)` |
| `003A0250` | `ScriptableActionCollection::Read(count, BinaryReader&)` |
| `003A0BE0` | `ScriptableCondition::Create` — 26 case jump table |
| `0039A6B0` | `ScriptableAction::Create` — 27 live cases |
| `0039B260` | the string reader; also lower-cases what it reads |

The language block is read by `Engine.dll`'s
`PortableLocalization::Read(BinaryReader&, Language)` at Engine RVA `001877D0`.

## Conventions

`BinaryReader` is `{ const u8* begin; const u8* cursor; ...; u32 size @+0x10 }`.
Every read is `*(T*)cursor` followed by `cursor += sizeof(T)`, so the stream is
**packed and unaligned** — only the six header fields land on four-byte
boundaries.

A string is `u32 length; char text[length]`, no terminator. Lengths above
`0x100000` are rejected by the reader, which is also this parser's desync check.

## Header

```
+0x00  char[4]  "QST2"                          rejected if it does not match
+0x04  u32      version                         rejected if < 7; every file is 9
+0x08  u32      offset of the localisation block
+0x0C  u32      quest id
+0x10  u32      unknown, 0..4
+0x14  u32      task count
+0x18           first task record
```

`+0x08` is the useful one. **`Quest2::Load` steps over it without reading it** —
the loader parses sequentially and does not need it — so it is written by the
toolchain and consumed by nobody. That makes it an independent witness: walk
the task records and the cursor must land on exactly that offset. It does, on
all 391 files. The earlier census guessed "size or node count"; it is neither.

`Load` also runs an inlined **MD5** over the whole buffer before parsing (the
constants `0x67452301 / 0xEFCDAB89 / 0x98BADCFE / 0x10325476` are written into
the frame at the top of the function) and keeps the digest at `Quest2+0x68`.
That is a content hash for the multiplayer check, not part of the layout.
`Quest2Task::Read` does the same over each task's own byte range.

## Task

```
u32   unknown        -> Quest2Task+0xA8
u32   unknown        -> Quest2Task+0xAC
i32 n ; n x Event        "incentives" -- Quest2Task::GetIncentives()
i32 n ; n x Objective                 -- Quest2Task::GetObjectives()
i32 n ; n x Event
u8    if version >= 8    -> Quest2Task+0xC0
u8    if version >= 9    -> Quest2Task+0xC2
```

The two trailing bytes are the reason `Read` takes the version at all, and
missing them is what desynchronises every quest with more than one task — two
bytes per task, silently, so the first task still looks right.

Uids are **not stored**. `Load` seeds a counter at 1 and threads it through the
whole parse; a task takes two, and every objective and event takes one, in
document order. That is why `Quest2Objective::GetUid` exists with nothing in
the file behind it, and it means uids are stable only as long as the record
order is.

The objective list is read once and then **cloned into three per-difficulty
slots** at `Quest2Task+0x08 + 24*(difficulty+1)`. The file holds one list.

## Objective and Event

```
Objective                          Event
  u32   unknown  -> +0x10            u32   unknown  -> +0x2C
  u32   unknown  -> +0x34
  i32 n ; ConditionCollection(n)     i32 n ; ConditionCollection(n)
  i32 m ; ActionCollection(m)        i32 m ; ActionCollection(m)
```

## Condition and action collections

```
ConditionCollection(n)              ActionCollection(n)
  u32  logic                          repeat n:
  repeat n:                             u32 type
    u32 type                            u8  subType
    u8  subType                         <body>
    u32 uid
    <body>
```

Two asymmetries that matter, and both are easy to get wrong:

- **actions carry no uid and no leading field.** Conditions carry both.
- **the condition collection's leading `u32` lives inside its own `Read`**,
  which `Quest2Event::Read` and `Quest2Objective::Read` call only when the
  count is non-zero. An empty list therefore occupies its count and nothing
  else — not its count plus a logic word.

## Bodies

Each type reads its own fields through a virtual `Read`. `S` is a string, `I` a
`u32`, `B` a `u8`; a lower-case letter is present only when `subType == 1`.

**Conditions** — 26 types, from the jump table in `ScriptableCondition::Create`:

| type | body | class |
|---|---|---|
| 0 | `S B` | `ScriptableCondition_OnQuest` |
| 1 | `S I B` | `ScriptableCondition_QuestTaskComplete` |
| 2, 3, 4, 8, 22, 23, 24 | `I` | not named |
| 5, 13 | `B` | not named |
| 6 | `S I` | `ScriptableCondition_HasFaction` |
| 7, 18, 20 | `S B` | not named |
| 9 | `S I b` | `ScriptableCondition_HasItem` |
| 10, 16 | `u32 n, n x S, I` | `ScriptableCondition_HasKilled` |
| 11 | `S I i B` | `ScriptableCondition_HasQuestObjective` |
| 12 | Lua form | a Lua condition |
| 14 | `S I B` | `ScriptableCondition_OnQuestTask` |
| 15, 21 | `S I` | 21 is `ScriptableCondition_CheckRandomValue` |
| 17 | *(empty)* | not named |
| 19 | `S B` | `ScriptableCondition_QuestBlocked` |
| 25 | `I B` | not named |

**Actions** — 27 live types (there is no 0 and no 16; the factory returns null
for both and no shipped file uses them):

| type | body | class |
|---|---|---|
| 1 | `S I` | `ScriptableAction_BeginQuestTask` |
| 2, 9, 10, 12, 13, 17, 19, 23 | `S` | 13 preloads a `SoundPak` |
| 3, 5, 24 | `S I` | not named |
| 4 | `I` | `ScriptableAction_GiveMoney` |
| 6 | `S I` | `ScriptableAction_GiveItem` |
| 7 | `I` | `ScriptableAction_GiveLevel` |
| 8 | `I` | `ScriptableAction_GiveExperience` |
| 11 | Lua form | a Lua action |
| 14 | `I` | not named |
| 15 | `I` | `ScriptableAction_GiveSkillPoint` |
| 18 | `I` | `ScriptableAction_GiveAttribPoint` |
| 20 | `S I` | `ScriptableAction_GiveRandomItem` |
| 21 | `S I I` | `ScriptableAction_GenerateRandomValue` |
| 22 | `S` | `ScriptableAction_CastSkill` |
| 25 | `I` | `ScriptableAction_GiveDevotion` |
| 26 | `I` | `ScriptableAction_GiveTribute` |
| 27 | `I` | `ScriptableAction_UnlockTutorial` |
| 28 | `S B` | `ScriptableAction_PlayVideo` |

The **Lua form** is `string call; u32 n; n x { u32, u8, u32, string }`, and a
condition adds a fixed tail of `u32, u32, u8, u32, string`. The string is a Lua
function name with its argument list in parentheses, resolved through
`LuaManager::GetState`; the engine logs *"Lua function '%s' does not exist!"*
when it cannot be found, which is what identifies these two types.

## Naming

The DLLs are built **without RTTI**, so vtables carry no class names. The names
above come from two places that are evidence rather than inference: the export
table, which carries decorated names for some methods, and the engine's own
diagnostic strings, which name the class that emits them —

```
"ScriptableCondition_OnQuest evaluates unknown quest '%s'!"
"ScriptableCondition_HasQuestObjective evaluates invalid task '%s' (%08X)"
"ScriptableCondition_CheckRandomValue::Evaluate (undefined: %s)"
```

The 14 conditions and 10 actions with no such evidence are reported by their
type id and marked *class not named*. Their **bodies are known** — that is what
makes the file parse — but what they mean is not, and the viewer says so.

## Localisation

`PortableLocalization::Read`, at the offset the header declares:

```
u32 languageCount
repeat languageCount:
    string  tag                "enUS", "deDE", ...
    i32     stringCount
    stringCount x string       skipped unless the tag is the wanted language
```

The strings are the UI text, in a flat list. In `sq_roverrescue.qst`:

```
[0] "Wightmire"                              quest group -- Quest2::GetGroup()
[1] "A Rover Rescue"                         quest name  -- Quest2::GetName()
[2] "Rescue Rovers"                          task name
[3] "You have freed several Rovers from ..." task description
[5] "Speak to Rover"                         objective text
```

Positions 0 and 1 are fixed. Beyond those the list is positional and the
mapping onto tasks and objectives has not been pinned down, so the browser
labels them `text` rather than asserting a role.

## What is still unknown

Marked as such in the viewer rather than guessed:

- `+0x10` in the header, `+0xA8` and `+0xAC` in a task, the two version-gated
  task flags, the objective's two `u32` and the event's one.
- the condition collection's `logic` word — almost certainly the boolean
  operator joining the list, but nothing in the data settles it.
- what 14 condition types and 10 action types mean.
- how the flat localisation list maps onto tasks and objectives past the first
  two entries.
