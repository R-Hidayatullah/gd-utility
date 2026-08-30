"""gd_symdb - portable symbol dump/restore for the Grim Dawn IDBs.

Dumps every piece of analysis work that is *not* recoverable by re-running
auto-analysis -- function names, decompiler local names, stack frame member
names, global/data names, local types and comments -- into plain JSON/C text
under a per-module folder, categorized by engine subsystem.

Everything is keyed by RVA (ea - imagebase) so a dump survives a rebase and can
be re-applied to a freshly created IDB of the same binary.

Usage inside IDA:
    import gd_symdb; gd_symdb.dump()      # write  gd_re/dump/<MODULE>/
    import gd_symdb; gd_symdb.restore()   # read it back into the current IDB
    import gd_symdb; gd_symdb.stats()     # inspect a dump without touching IDB
"""

import json
import os
import re

import ida_bytes
import ida_frame
import ida_funcs
import ida_hexrays
import ida_ida
import ida_nalt  # noqa: F401  (also the IDA 9 home of get_imagebase)
import ida_name
import ida_typeinf
import idautils
import idc

# --------------------------------------------------------------------------
# Subsystem categories.  First match wins, so order matters: the specific
# resource systems are tested before the generic graphics/world buckets.
# --------------------------------------------------------------------------

CATEGORIES = [
    ("archive",   r"Archive|ArcFile|FileSystem|IOStream|ResourceLoader|ResourceManager|"
                  r"LZ4|Compress|Decompress|PakFile|Bundle|MountPoint|VirtualFile"),
    ("database",  r"Database|LoadTable|Dbr|DBR|Record(Set|Reader)|LoadFromDatabase|"
                  r"AttributePak|TemplateFile"),
    ("model3d",   r"Mesh|VertexBuilder|Vertex|IndexBuffer|VertexBuffer|Submesh|"
                  r"BoundingBox|ABBox|Geometry|Skinning"),
    ("animation", r"Anim|AnimChannel|Skeleton|Bone|Joint|Pose|Keyframe|BlendTree|MotionClip"),
    ("texture",   r"Texture|Bitmap|Image|Surface|Sampler|MipMap|DDS|Atlas"),
    ("shader",    r"Shader|EffectFile|EffectParam|Material|RenderState|Technique"),
    ("sound",     r"Sound|Audio|Music|Jukebox|Ambiance|Voice|SoundPak|SoundDescriptor|"
                  r"DS8|Ogg|Vorbis|Mixer|Listener"),
    ("video",     r"Video|Theora|Movie|Cinematic|Bink"),
    ("font",      r"Font|Glyph|TextLayout|FontStyle|Typeface"),
    ("particle",  r"Particle|Emitter|EffectEntity|ColorPulse|PieOmatic"),
    ("render",    r"Graphics|Render|Canvas|Viewport|Camera|Frustum|Light|Scene|Draw|"
                  r"D3D|Direct3D|Present|SwapChain|RenderDevice|Cursor"),
    ("world",     r"World|Region|Level|Sector|Zone|Terrain|Portal|Grid|Nav|"
                  r"FogOfWar|FOW|Weather|InstanceGroup"),
    ("physics",   r"Physics|Collision|Intersect|Rigid|Contact|BoundingSphere"),
    ("network",   r"Network|Packet|Connection|Socket|Server|Client|Router|Lobby|"
                  r"Multiplayer|Heartbeat|Fragment|MTU|CDKey"),
    ("script",    r"^Lua_|Lua|Script|luabind|luaL_|lua_"),
    ("entity",    r"Entity|Actor|ObjectManager|ObjectContainer|SmartObject|Spawn|"
                  r"Character|Creature"),
    ("item",      r"Item|Inventory|Loot|Equip|Artifact|Affix|Relic"),
    ("skill",     r"Skill|Buff|Debuff|Aura|Modifier|Attribute|Damage|Resist"),
    ("quest",     r"Quest|Objective|Dialog|Conversation|Journal|Tutorial"),
    ("ui",        r"^UI|Widget|Window|Menu|Button|HUD|Hud|Screen|Panel|Tooltip|"
                  r"Rollover|InterfaceSkin|StyleManager"),
    ("save",      r"Save|LoadGame|LoadingScreen|Profile|Checkpoint|Serializ|Persist"),
    ("input",     r"Input|Mouse|Keyboard|Joystick|Gamepad|ButtonEvent|Binding"),
    ("platform",  r"Galaxy|Gog|Steam|Achievement|CrashReport|StatReport|WinWindow|CPUCore|"
                  r"Thread|CriticalSection|Timer|Mutex"),
    ("localize",  r"Localization|Language|Translat|TextResource"),
    ("math",      r"^(Vec[234]|Mat[34]|Quat|Color|Rect|Point|Angle|Random|Noise)|"
                  r"Matrix|Quaternion"),
    ("runtime",   r"^(std|_|operator|__)|^j_|MSVCP|VCRUNTIME|api_ms_win|CRT"),
]

_COMPILED = [(name, re.compile(pat)) for name, pat in CATEGORIES]
FALLBACK = "misc"

_DEFAULT_NAME_RX = re.compile(
    r"^(sub|loc|locret|unk|byte|word|dword|qword|xmmword|ymmword|"
    r"flt|dbl|tbyte|stru|asc|algn|off|seg|nullsub|j_nullsub)_[0-9A-Fa-f]+$")

# Frame members IDA names by itself.  Anything matching these carries no
# analyst intent, so it is excluded from the dump.
_AUTO_STKVAR_RX = re.compile(
    r"^(var|arg)_[0-9A-Fa-f]+[a-z]?$|"
    r"^(var|arg)_s[0-9A-Fa-f]+$|"
    r"^__(return_address|saved_registers)$|"
    r"^[sr]$")


def categorize(name):
    """Map a symbol name to one of CATEGORIES, else FALLBACK."""
    if not name:
        return FALLBACK
    plain = ida_name.demangle_name(name, ida_name.MNG_SHORT_FORM) or name
    for cat, rx in _COMPILED:
        if rx.search(plain):
            return cat
    return FALLBACK


def _is_default_name(name):
    """True when IDA generated the name itself (sub_, loc_, unk_, byte_, ...)."""
    if not name:
        return True
    return bool(_DEFAULT_NAME_RX.match(name))


# --------------------------------------------------------------------------
# paths
# --------------------------------------------------------------------------

def _module():
    root = ida_nalt.get_root_filename() or "unknown"
    return os.path.splitext(os.path.basename(root))[0].replace(" ", "_")


def _root(base=None):
    """Resolve <project>/gd_re/dump/<MODULE>.

    IDBs live in bin/ while the dump tree lives at the project root, so walk up
    from the IDB looking for an existing gd_re directory.  GD_DUMP_ROOT
    overrides the search when the layout differs.
    """
    if base is None:
        base = os.environ.get("GD_DUMP_ROOT")
    if base is None:
        cur = os.path.dirname(idc.get_idb_path())
        for _ in range(5):
            cand = os.path.join(cur, "gd_re")
            if os.path.isdir(cand):
                base = os.path.join(cand, "dump")
                break
            parent = os.path.dirname(cur)
            if parent == cur:
                break
            cur = parent
    if base is None:
        base = os.path.join(os.path.dirname(idc.get_idb_path()), "gd_re", "dump")
    return os.path.join(base, _module())


def _imagebase():
    # IDA 9 moved get_imagebase off idc; ida_nalt is the stable home.
    for mod in (ida_nalt, idc, ida_ida):
        fn = getattr(mod, "get_imagebase", None)
        if fn is not None:
            return fn()
    return ida_ida.inf_get_min_ea()


def _write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(text)


def _write_json(path, obj):
    _write(path, json.dumps(obj, indent=1, sort_keys=True))


def _read_json(path):
    if not os.path.exists(path):
        return None
    with open(path, "r", encoding="utf-8") as fh:
        return json.load(fh)


# --------------------------------------------------------------------------
# decompiler local variables
# --------------------------------------------------------------------------

def _lvars_of(func_ea):
    """Serialize the user-applied lvar settings of one function.

    Uses the Hex-Rays persistence layer (lvar_uservec_t), so only names the
    analyst actually set are captured; auto-generated v1/a1 names are skipped.
    """
    uv = ida_hexrays.lvar_uservec_t()
    if not ida_hexrays.restore_user_lvar_settings(uv, func_ea):
        return []
    out = []
    for lsi in uv.lvvec:
        loc = lsi.ll.location
        rec = {"defea": lsi.ll.defea - _imagebase()}
        atype = loc.atype()
        if atype == ida_typeinf.ALOC_STACK:
            rec["kind"] = "stk"
            rec["off"] = loc.stkoff()
        elif atype == ida_typeinf.ALOC_REG1:
            rec["kind"] = "reg"
            rec["reg"] = loc.reg1()
        else:
            continue                      # exotic locations are not portable
        if lsi.name:
            rec["name"] = lsi.name
        tif = lsi.type
        if tif is not None and not tif.empty():
            rec["type"] = tif.dstr()
        if lsi.cmt:
            rec["cmt"] = lsi.cmt
        if "name" in rec or "type" in rec or "cmt" in rec:
            out.append(rec)
    return out


def _apply_lvars(func_ea, records):
    if not records:
        return 0
    uv = ida_hexrays.lvar_uservec_t()
    ida_hexrays.restore_user_lvar_settings(uv, func_ea)
    n = 0
    for rec in records:
        lsi = ida_hexrays.lvar_saved_info_t()
        lsi.ll.defea = rec["defea"] + _imagebase()
        if rec["kind"] == "stk":
            lsi.ll.location.set_stkoff(rec["off"])
        else:
            lsi.ll.location.set_reg1(rec["reg"])
        if rec.get("name"):
            lsi.name = rec["name"]
        if rec.get("cmt"):
            lsi.cmt = rec["cmt"]
        if rec.get("type"):
            tif = ida_typeinf.tinfo_t()
            if ida_typeinf.parse_decl(tif, None, rec["type"] + " x;", ida_typeinf.PT_SIL):
                lsi.type = tif
        uv.lvvec.push_back(lsi)
        n += 1
    ida_hexrays.save_user_lvar_settings(func_ea, uv)
    return n


# --------------------------------------------------------------------------
# stack frame members (works without the decompiler)
# --------------------------------------------------------------------------

def _stkvars_of(func_ea):
    f = ida_funcs.get_func(func_ea)
    if not f:
        return []
    tif = ida_typeinf.tinfo_t()
    if not ida_frame.get_func_frame(tif, f):
        return []
    udt = ida_typeinf.udt_type_data_t()
    if not tif.get_udt_details(udt):
        return []
    out = []
    for m in udt:
        if not m.name or _is_default_name(m.name):
            continue
        if _AUTO_STKVAR_RX.match(m.name.strip()):
            continue
        out.append({"off": m.offset // 8, "name": m.name})
    return out


def _apply_stkvars(func_ea, records):
    f = ida_funcs.get_func(func_ea)
    if not f or not records:
        return 0
    n = 0
    for rec in records:
        try:
            if ida_frame.define_stkvar(f, rec["name"], rec["off"], ida_typeinf.tinfo_t()):
                n += 1
        except Exception:
            pass
    return n


# --------------------------------------------------------------------------
# DUMP
# --------------------------------------------------------------------------

def dump(base=None, verbose=True):
    root = _root(base)
    imgbase = _imagebase()

    funcs_by_cat = {}
    locals_by_cat = {}
    n_funcs = n_lv = n_sv = 0

    for ea in idautils.Functions():
        name = ida_funcs.get_func_name(ea)
        named = not _is_default_name(name)

        lv = _lvars_of(ea)
        sv = _stkvars_of(ea)
        cmt = ida_funcs.get_func_cmt(ea, True) or ida_funcs.get_func_cmt(ea, False)

        if not named and not lv and not sv and not cmt:
            continue                          # nothing worth persisting

        cat = categorize(name if named else "")
        rva = ea - imgbase
        rec = {"rva": rva, "name": name}

        tif = ida_typeinf.tinfo_t()
        if ida_nalt.get_tinfo(tif, ea):
            rec["proto"] = tif.dstr()
        dem = ida_name.demangle_name(name, ida_name.MNG_LONG_FORM)
        if dem:
            rec["demangled"] = dem
        if cmt:
            rec["cmt"] = cmt

        if named:
            funcs_by_cat.setdefault(cat, []).append(rec)
            n_funcs += 1

        if lv or sv:
            locals_by_cat.setdefault(cat, []).append(
                {"rva": rva, "name": name, "lvars": lv, "stkvars": sv})
            n_lv += len(lv)
            n_sv += len(sv)

    for cat, rows in funcs_by_cat.items():
        rows.sort(key=lambda r: r["rva"])
        _write_json(os.path.join(root, "functions", cat + ".json"), rows)
    for cat, rows in locals_by_cat.items():
        rows.sort(key=lambda r: r["rva"])
        _write_json(os.path.join(root, "locals", cat + ".json"), rows)

    # ---- globals / data ----
    globals_by_cat = {}
    n_glob = 0
    for ea, name in idautils.Names():
        if ida_funcs.get_func(ea):
            continue
        if _is_default_name(name):
            continue
        cat = categorize(name)
        rec = {"rva": ea - imgbase, "name": name}
        tif = ida_typeinf.tinfo_t()
        if ida_nalt.get_tinfo(tif, ea):
            rec["type"] = tif.dstr()
        globals_by_cat.setdefault(cat, []).append(rec)
        n_glob += 1
    for cat, rows in globals_by_cat.items():
        rows.sort(key=lambda r: r["rva"])
        _write_json(os.path.join(root, "globals", cat + ".json"), rows)

    n_types = _dump_types(root)
    n_cmt = _dump_comments(root, imgbase)

    manifest = {
        "module": _module(),
        "input_file": ida_nalt.get_input_file_path(),
        "md5": ida_nalt.retrieve_input_file_md5().hex(),
        "imagebase": imgbase,
        "counts": {"functions": n_funcs, "lvars": n_lv, "stkvars": n_sv,
                   "globals": n_glob, "types": n_types, "comments": n_cmt},
        "categories": sorted(set(list(funcs_by_cat) + list(globals_by_cat))),
        "format": 1,
    }
    _write_json(os.path.join(root, "manifest.json"), manifest)

    if verbose:
        print("[gd_symdb] dumped %s -> %s" % (_module(), root))
        print("[gd_symdb] " + json.dumps(manifest["counts"]))
    return manifest


def _dump_types(root):
    """Export local types, one header per category plus a combined _all.h."""
    til = ida_typeinf.get_idati()
    qty = ida_typeinf.get_ordinal_count(til)
    per_cat = {}
    combined = []
    n = 0
    for ordinal in range(1, qty + 1):
        tif = ida_typeinf.tinfo_t()
        if not tif.get_numbered_type(til, ordinal):
            continue
        tname = tif.get_type_name()
        if not tname:
            continue
        try:
            decl = tif._print(tname,
                              ida_typeinf.PRTYPE_MULTI | ida_typeinf.PRTYPE_TYPE |
                              ida_typeinf.PRTYPE_SEMI | ida_typeinf.PRTYPE_DEF)
        except Exception:
            decl = None
        if not decl:
            continue
        per_cat.setdefault(categorize(tname), []).append(decl)
        combined.append(decl)
        n += 1
    hdr = "/* auto-generated by gd_symdb.dump() -- do not edit by hand */\n\n"
    for cat, decls in per_cat.items():
        _write(os.path.join(root, "types", cat + ".h"), hdr + "\n\n".join(decls) + "\n")
    _write(os.path.join(root, "types", "_all.h"), hdr + "\n\n".join(combined) + "\n")
    return n


def _all_comments(imgbase):
    for ea in idautils.Heads():
        for rep in (False, True):
            c = ida_bytes.get_cmt(ea, rep)
            if c:
                yield {"rva": ea - imgbase, "rep": rep, "cmt": c}


def _baseline_path(root):
    return os.path.join(root, "comments", "_baseline.json")


def snapshot_baseline(base=None, verbose=True):
    """Record the comments auto-analysis produced on its own.

    IDA writes tens of thousands of type-propagation comments (argument names,
    callee prototypes) that no analyst authored.  Capturing them once on a
    freshly analysed IDB lets dump() store only the real annotations.  Run this
    immediately after creating an IDB, before doing any work in it.
    """
    root = _root(base)
    imgbase = _imagebase()
    keys = sorted("%x|%d|%s" % (r["rva"], r["rep"], r["cmt"])
                  for r in _all_comments(imgbase))
    _write_json(_baseline_path(root), keys)
    if verbose:
        print("[gd_symdb] comment baseline: %d entries -> %s"
              % (len(keys), _baseline_path(root)))
    return len(keys)


def _dump_comments(root, imgbase):
    baseline = set(_read_json(_baseline_path(root)) or [])
    rows = []
    for rec in _all_comments(imgbase):
        key = "%x|%d|%s" % (rec["rva"], rec["rep"], rec["cmt"])
        if key in baseline:
            continue                      # IDA generated this, not the analyst
        rows.append(rec)
    _write_json(os.path.join(root, "comments", "comments.json"), rows)
    return len(rows)


# --------------------------------------------------------------------------
# RESTORE
# --------------------------------------------------------------------------

def restore(base=None, categories=None, do_types=True, do_comments=True, verbose=True):
    """Re-apply a dump to the current IDB.

    categories -- optional iterable of category names to limit the restore to,
                  e.g. restore(categories=["archive", "texture"]).
    """
    root = _root(base)
    man = _read_json(os.path.join(root, "manifest.json"))
    if man is None:
        print("[gd_symdb] no dump found at %s" % root)
        return None

    imgbase = _imagebase()
    got = {"functions": 0, "lvars": 0, "stkvars": 0, "globals": 0,
           "types": 0, "comments": 0, "skipped": 0}

    if do_types:
        got["types"] = _restore_types(root)

    def _cats(sub):
        d = os.path.join(root, sub)
        if not os.path.isdir(d):
            return []
        out = []
        for fn in sorted(os.listdir(d)):
            if not fn.endswith(".json"):
                continue
            cat = fn[:-5]
            if categories and cat not in categories:
                continue
            out.append((cat, os.path.join(d, fn)))
        return out

    for cat, path in _cats("functions"):
        for rec in _read_json(path) or []:
            ea = rec["rva"] + imgbase
            if not ida_funcs.get_func(ea):
                ida_funcs.add_func(ea)
            if ida_name.set_name(ea, rec["name"], ida_name.SN_NOWARN | ida_name.SN_FORCE):
                got["functions"] += 1
            else:
                got["skipped"] += 1
            if rec.get("proto"):
                tif = ida_typeinf.tinfo_t()
                if ida_typeinf.parse_decl(tif, None, rec["proto"] + ";", ida_typeinf.PT_SIL):
                    ida_nalt.set_tinfo(ea, tif)
            if rec.get("cmt"):
                f = ida_funcs.get_func(ea)
                if f:
                    ida_funcs.set_func_cmt(f, rec["cmt"], True)

    for cat, path in _cats("locals"):
        for rec in _read_json(path) or []:
            ea = rec["rva"] + imgbase
            if not ida_funcs.get_func(ea):
                continue
            got["stkvars"] += _apply_stkvars(ea, rec.get("stkvars") or [])
            got["lvars"] += _apply_lvars(ea, rec.get("lvars") or [])

    for cat, path in _cats("globals"):
        for rec in _read_json(path) or []:
            ea = rec["rva"] + imgbase
            if ida_name.set_name(ea, rec["name"], ida_name.SN_NOWARN | ida_name.SN_FORCE):
                got["globals"] += 1
            if rec.get("type"):
                tif = ida_typeinf.tinfo_t()
                if ida_typeinf.parse_decl(tif, None, rec["type"] + " x;", ida_typeinf.PT_SIL):
                    ida_nalt.set_tinfo(ea, tif)

    if do_comments:
        for rec in _read_json(os.path.join(root, "comments", "comments.json")) or []:
            if ida_bytes.set_cmt(rec["rva"] + imgbase, rec["cmt"], rec["rep"]):
                got["comments"] += 1

    if verbose:
        print("[gd_symdb] restored from %s" % root)
        print("[gd_symdb] " + json.dumps(got))
    return got


def _restore_types(root):
    path = os.path.join(root, "types", "_all.h")
    if not os.path.exists(path):
        return 0
    with open(path, "r", encoding="utf-8") as fh:
        src = fh.read()
    til = ida_typeinf.get_idati()
    before = ida_typeinf.get_ordinal_count(til)
    ida_typeinf.parse_decls(til, src, None, ida_typeinf.HTI_DCL | ida_typeinf.HTI_PAKDEF)
    return max(0, ida_typeinf.get_ordinal_count(til) - before)


# --------------------------------------------------------------------------

def stats(base=None):
    """Print what a dump on disk contains, without touching the IDB."""
    root = _root(base)
    man = _read_json(os.path.join(root, "manifest.json"))
    if not man:
        print("no dump at %s" % root)
        return
    print(json.dumps(man, indent=2))
    for sub in ("functions", "globals", "locals"):
        d = os.path.join(root, sub)
        if not os.path.isdir(d):
            continue
        for fn in sorted(os.listdir(d)):
            rows = _read_json(os.path.join(d, fn)) or []
            print("  %-10s %-14s %5d" % (sub, fn[:-5], len(rows)))
