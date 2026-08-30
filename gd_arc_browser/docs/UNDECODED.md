# Format recovery -- the method, and what is still unknown

**Every binary format Grim Dawn ships now has a parser.** Each was recovered
the same way -- from the loader in `Engine.dll` or `Game.dll` rather than by
inference, then checked by requiring the records to account for every shipped
file exactly.

This page is kept for the method and for what is still unknown *inside* the
formats; the per-format pages carry the layouts.

| format | files | magic | version | status |
|---|---|---|---|---|
| `.pfx` | 3,668 | none | 101 | **decoded** -- see [PFX.md](PFX.md) |
| `.anm` | 3,139 | `ANM` | 2 | **decoded** -- see [ANM.md](ANM.md) |
| `.cnv` | 480 | `CNV ` | 5 and 6 | **decoded** -- see [CNV.md](CNV.md) |
| `.fnt` | 420 | `FNTD` / `FNTX` | 1 and 2 | **decoded** -- see [FNT.md](FNT.md) |
| `.qst` | 391 | `QST2` | 9 | **decoded** -- see [QST.md](QST.md) |
| `.map` | 22 | `MAP` + 0x09 | 9 | partly -- see [MAP.md](MAP.md) |

Everything else in an archive is already readable: `.txt` (10,878), `.tpl`
(781), `.lua` (274) and `.def` (12) are plain text and show in the preview pane
as they are.

## The check that settled each of them

Three of the four formats decoded above carry a field the loader **writes but
never reads** -- a localisation offset in `.qst` and `.cnv`, a payload size in
`.pfx`. Walking the records has to land on exactly that value. Because the
loader ignores it, agreeing with it is evidence the walk is right rather than a
restatement of the walk itself.

`.fnt` has no such field, and uses a different one: the records must leave
behind exactly enough bytes for a block compressed surface of the dimensions
the header declares. `.anm` uses a third kind of witness -- the header's track
and frame counts have to predict the key data exactly, whatever is left has to
be the text event script, and the two quaternion slots the layout claims have
to actually be unit length. All three hold.

| format | records tile the file | independent witness |
|---|---|---|
| `.qst` | 391 / 391 | 391 / 391 localisation offsets |
| `.cnv` | 480 / 480 | 480 / 480 localisation offsets |
| `.fnt` | 420 / 420 | 285 / 285 atlas sizes |
| `.pfx` | 3,668 / 3,668 | 15,801 / 15,801 payload sizes |
| `.anm` | 3,139 / 3,139 | 8,724,095 / 8,724,095 unit quaternions |

---

## `.anm` — animations

**Decoded** -- see [ANM.md](ANM.md). Tracks, keyframes and the trailing
event script are all read out of `GraphicsAnim::LoadANMData`. What is still
unknown is version 1, which nothing ships.
