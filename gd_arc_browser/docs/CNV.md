# `.cnv` — conversations

480 files, `"CNV "` magic, versions 5 (8 files) and 6 (472). **Decoded.**

| check | result |
|---|---|
| files parsed | 480 of 480 |
| records tiling the file exactly | **480 of 480** |
| step trees landing on the declared localisation offset | **480 of 480** |
| dialogue steps recovered | 21,290 |
| conditions and actions on those steps | 11,326 |

Read out of `Game.dll`'s loader, not inferred. The same two independent checks
[QST.md](QST.md) uses apply: the records must consume each file exactly, and
they must stop on an offset the header declares that **the loader never reads**.

`.cnv` cost far less than `.qst` did, because a conversation is a tree of steps
hanging the *same* condition and action records a quest does. Those live in
`src/scriptable.hpp` and are shared by both parsers; `.cnv` needed only the step
tree on top. Between them the two formats exercise 22 of the 26 condition types
and 23 of the 27 action types, which is a much stronger check on that shared
table than either format gives alone.

| RVA (Game.dll, base `0x180000000`) | Symbol |
|---|---|
| `0013E090` | `Conversation::Build(BinaryReader&)` — the entry point |
| `0013F770` | `ConversationStep::Read(BinaryReader&, int version, int&)` |
| `0013E5D0` | `Conversation::EstablishLinks()` |
| `0013F510` | `ConversationStep::GetLocalizationIndex()` |
| `0013E390` | `Conversation::GetText(step, gender, out)` |
| `0013FAF0` | `ConversationStep::GetTypeTag()` — the step kind names |
| `0013FC30` | `ConversationStep::GetLinkId()` |

## Header

```
+0x00  char[4]  "CNV "
+0x04  u32      version                 the loader refuses below 5
+0x08  u32      offset of the localisation block   -- skipped by the loader
+0x0C  u32      conversation id
+0x10           the root step
```

As in `.qst`, `+0x08` is written by the toolchain and read by nobody: `Build`
steps over it. Walking the step tree has to land on exactly that offset, and it
does on all 480 files.

`Build` also runs an MD5 over the buffer and keeps it for the multiplayer
content check, which is what `Conversation::GetHash` returns.

## Step

Depth first, recursive, one root:

```
i32     childCount
u32     type
u32     unknown            -> ConversationStep+0x50
u32     linkId             only when type == 7
string  voPath             only when version >= 6; SoundManager::Load takes it
i32 n ; ConditionCollection(n)
i32 m ; ActionCollection(m)
childCount x step
```

There is nothing after the children — a step's extent is exactly its own fields
plus its subtree.

## The index that joins the graph to the text

`ConversationStep::Read` assigns each step `++counter` as it is read, so a
step's **position in the depth first walk is its identity**. Two things hang off
that, and both are what make the format readable at all:

- `Conversation::GetText(step)` is
  `PortableLocalization::GetText(loc, step->GetLocalizationIndex())`, and
  `GetLocalizationIndex` returns that counter. So **the localisation block is a
  flat array indexed by traversal order** — string *n* is the text of step *n*.
  Nothing in the file states the association; it is the walk order.
- `EstablishLinks` resolves every step's `linkId` as an index into the same
  flattened list: `steps[i]->link = steps[ steps[i]->linkId ]`.

A type 7 step with no text of its own falls back to its link target's text,
which `GetText` does explicitly.

Index 0 is the root, and its string is the conversation's own name — the
speaker, in practice: `npc_alicia.cnv` has `"Alicia"` at index 0.

## Step kinds

From `GetTypeTag` and `GetSortOrder`. The tags are the game's own UI strings.

| type | tag | count | reading |
|---|---|---|---|
| 0 | | 480 | the root — exactly one per file |
| 1 | | 6,169 | an NPC speech line; the availability check hangs off this |
| 2 | `tagContinue` | 3,783 | a player choice |
| 3 | `tagAccept` | 990 | a player choice |
| 4 | `tagDecline` | 848 | a player choice |
| 6 | `tagEndConversation` | 5,897 | ends the conversation |
| 7 | *(follows its link)* | 3,119 | a jump; carries the `linkId` |
| 8 | | 4 | resolves its text through an available type 1 child |

Type 5 exists in the enum but no shipped file uses it.

`Read` also remaps a stored type 2 with no children to type 6 at load time —
a "continue" with nowhere to go *is* an end. That remap is runtime only; the
parser here reports what the file holds.

## Conditions and actions

Exactly the records `.qst` uses, and the same collection framing:

```
ConditionCollection(n)              ActionCollection(n)
  u32  logic                          repeat n:
  repeat n:                             u32 type
    u32 type                            u8  subType
    u8  subType                         <body>
    u32 uid
    <body>
```

and the same two traps: actions carry no uid and no leading field, and the
condition collection's leading `u32` lives inside its own `Read`, which is only
called when the count is non-zero. Bodies and class names are tabulated in
[QST.md](QST.md).

On the conversation side these are what gate dialogue: a `speech` step guarded
by `ScriptableCondition_QuestBlocked` on `quests/gdareab/sq_payingtribute.qst`,
a choice guarded by a quest token like `SILAS_FLED`, an action that begins a
quest task when the player picks a line.

## Localisation

The same block `.qst` uses, read by `PortableLocalization::Read`:

```
u32 languageCount
repeat languageCount:
    string  tag                "enUS", "deDE", ...
    i32     stringCount
    stringCount x string       skipped unless the tag is the wanted language
```

## What is still unknown

Marked as such in the viewer rather than guessed:

- the `u32` at `ConversationStep+0x50`, present on every step.
- the condition collection's `logic` word — shared with `.qst`.
- what 14 condition types and 10 action types mean. Their **bodies** are known,
  which is what makes the file parse; their semantics are not.
- whether type 5 has a meaning, given nothing ships with it.
