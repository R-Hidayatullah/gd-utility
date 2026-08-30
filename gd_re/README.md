# Grim Dawn RE workspace

Reverse-engineering workspace for the Grim Dawn x64 build shipped with the
GOG install at `C:\GOG Games\Grim Dawn`.

## Layout

```
bin/                     working copies of the target binaries + their IDBs
gd_re/scripts/           tooling (IDA-side and host-side)
gd_re/dump/<MODULE>/     the portable symbol database  <- the thing to back up
gd_re/reports/           generated subsystem maps and IDA batch logs
```

## The three modules

`Grim Dawn.exe` is a thin shell. Almost all engine and gameplay code lives in
two DLLs, and both **export their symbols with full MSVC mangled names**, so
IDA names them on load without any guessing.

| Module | IDB | MCP port | Named functions | Globals | Types |
|---|---|---|---|---|---|
| `Grim Dawn.exe` | `Grim Dawn.exe.i64` | 13337 | 2,931 | 10,610 | 438 |
| `Engine.dll` | `bin/Engine.i64` | 13338 | 6,052 | 17,755 | 487 |
| `Game.dll` | `bin/Game.i64` | 13339 | 17,577 | 49,429 | 1,441 |

`Widget.dll`, `Direct3D11.dll` and `DS8Sound.dll` are also exported-symbol rich
(244 / 208 / 81 symbols) and can be added the same way if needed.

## Connecting a new module to MCP

The `ida_mcp` plugin reads its listen port from a netnode inside each IDB, so
every module gets its own port and its own MCP server entry.

1. Create the IDB and pin its port (headless, no GUI needed):

   ```bash
   GD_MCP_PORT=13340 "/c/Program Files/IDA Professional 9.0/idat64.exe" \
       -c -A -S"gd_re/scripts/idb_prep.py" -o"bin/Widget.i64" "bin/Widget.dll"
   ```

2. Add the server to `.mcp.json`:

   ```json
   "ida-widget": { "type": "http", "url": "http://127.0.0.1:13340/mcp" }
   ```

3. Open `bin/Widget.i64` in the IDA GUI. The plugin autostarts on the pinned
   port. Restart Claude Code so it picks up the new server.

Only IDBs open in an IDA GUI serve MCP. Batch mode loads the plugin in
`idalib` mode and does **not** start a server, which is why steps 1 and 2 can
run while another IDA instance holds port 13337.

## Symbol dump / restore

`gd_symdb` persists everything auto-analysis cannot regenerate: function names,
prototypes, decompiler local names, stack frame member names, global names,
local types and comments. Records are keyed by **RVA**, so a dump survives a
rebase and re-applies cleanly to a freshly built IDB of the same binary.

Inside IDA:

```python
import sys; sys.path.insert(0, r"C:\Users\Ridwan Hidayatullah\Documents\GDDev\gd_re\scripts")
import gd_symdb
gd_symdb.dump()                              # write gd_re/dump/<MODULE>/
gd_symdb.restore()                           # re-apply everything
gd_symdb.restore(categories=["archive"])     # or just one subsystem
gd_symdb.stats()                             # inspect a dump, IDB untouched
```

Headless, for any IDB:

```bash
"/c/Program Files/IDA Professional 9.0/idat64.exe" -A \
    -S"gd_re/scripts/batch_dump.py" "bin/Engine.i64"
```

### The comment baseline

IDA writes tens of thousands of type-propagation comments on its own (argument
names, callee prototypes) — 45k on the EXE, 97k on `Game.dll`. `dump()`
subtracts a baseline captured by `snapshot_baseline()` on the pristine IDB so
the dump holds only real annotations. `batch_dump.py` takes that snapshot
automatically the first time it runs on a module. **Run it before doing work in
a new IDB**, otherwise your early annotations get absorbed into the baseline.

Stack variables are filtered by pattern instead — anything matching `var_*`,
`arg_*`, `__return_address`, `__saved_registers` is IDA's own naming.

### Folder layout of a dump

```
gd_re/dump/Engine/
  manifest.json              module, md5, imagebase, counts
  functions/<category>.json  name, prototype, demangled form, comment
  locals/<category>.json     per-function lvar + stack frame names
  globals/<category>.json    data symbol names and types
  types/<category>.h         local types as C declarations
  types/_all.h               all of them, for one-shot re-import
  comments/comments.json     analyst comments (baseline subtracted)
  comments/_baseline.json    auto-analysis comments to ignore
```

Categories come from `gd_symdb.CATEGORIES` (first match wins). Edit that list
and re-run `dump()` to reshape the folders.

## Bulk renaming

`gd_autoname` renames anonymous functions from unambiguous evidence only, and
records the reason in a repeatable function comment. Applied to the EXE:

| Rule | Names | Basis |
|---|---|---|
| `s_*` strref | 527 | function is the **sole** referrer of a distinctive string |
| `w_*` wrapper | 439 | small function whose only import call is one DLL export |
| `Lua_*` luabind | 53 | `reg(state, "Namespace", "Name", thunk)` registration tables |
| `vf_*` vtable | 4 | sibling vtables agree on the method at that slot index |

```python
import gd_autoname
gd_autoname.run(dry=True)     # report first
gd_autoname.run(dry=False)    # apply
```

`gd_vtable` correlates sibling vtables to recover virtual method names. It only
counts real mangled MSVC symbols as evidence — never plain CRT names and never
`gd_autoname` output, or the correlation feeds on its own guesses. On this EXE
it yields just 4 confident names because the vtables are small and tend to be
either fully named or fully anonymous; it is kept for the other modules.

## Subsystem maps

`gd_re/reports/subsystems_<MODULE>.md`, regenerate with:

```bash
python gd_re/scripts/classindex.py Engine
python gd_re/scripts/report.py Engine archive model3d animation
```
