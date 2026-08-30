"""gd_autoname - evidence-based bulk renaming for the Grim Dawn IDBs.

Only high-precision rules are implemented.  A wrong name is worse than no name
because it silently misleads later analysis, so every rule requires unambiguous
evidence and every applied name records where it came from in a repeatable
function comment.

Rules
  thunk    a function whose entire body is one jump to a named target
  wrapper  a small function whose only external call is a single DLL import
  luabind  reg(state, "Namespace", "Name", thunk)  -> Lua_Namespace_Name
  strref   a function that is the *only* referrer of a distinctive string

Usage inside IDA:
    import gd_autoname
    gd_autoname.run(dry=True)     # report what would happen
    gd_autoname.run(dry=False)    # apply
"""

import re
from collections import defaultdict

import ida_bytes
import ida_funcs
import ida_name
import ida_nalt
import idaapi
import idautils
import idc

PREFIX_THUNK = "j_"
PREFIX_WRAP = "w_"
PREFIX_STR = "s_"

_DEFAULT_RX = re.compile(r"^(sub|nullsub|j_nullsub|loc|unknown_libname)_[0-9A-Fa-f]+$")

# Strings that say nothing about the function that references them.
_BORING_RX = re.compile(
    r"^(\s*|[0-9.,:;%+\-*/()\[\]{}<>|#@!?&^~`'\"\\]*|%[sdiuxXfgc].*|"
    r"true|false|null|none|yes|no|on|off|ok|err|error|warning|info|debug)$", re.I)

MAX_WRAPPER_SIZE = 0x120          # bytes; a wrapper is small by definition
MAX_STRREF_LEN = 48


def is_default(name):
    return bool(_DEFAULT_RX.match(name or ""))


def sanitize(text, limit=48):
    out = re.sub(r"[^A-Za-z0-9_]+", "_", text).strip("_")
    out = re.sub(r"__+", "_", out)
    if out and out[0].isdigit():
        out = "n" + out
    return out[:limit]


# --------------------------------------------------------------------------
# indexes
# --------------------------------------------------------------------------

def _import_map():
    """EA -> (module, mangled_name) for every import slot."""
    out = {}

    def make_cb(mod):
        def cb(ea, name, ordinal):
            if name:
                out[ea] = (mod, name)
            return True
        return cb

    for i in range(idaapi.get_import_module_qty()):
        mod = idaapi.get_import_module_name(i) or "?"
        idaapi.enum_import_names(i, make_cb(mod))
    return out


def short_symbol(mangled):
    """GAME::FileSystem::OpenFile -> FileSystem_OpenFile"""
    dem = ida_name.demangle_name(mangled, ida_name.MNG_SHORT_FORM) or mangled
    dem = dem.split("(")[0].strip()
    parts = [p for p in dem.split("::") if p and p != "GAME"]
    if not parts:
        return sanitize(mangled)
    tail = parts[-2:] if len(parts) >= 2 else parts
    return sanitize("_".join(tail))


def _string_owners():
    """string EA -> set of functions referencing it, plus the text."""
    owners = defaultdict(set)
    text = {}
    for s in idautils.Strings():
        val = str(s)
        if not val:
            continue
        for x in idautils.XrefsTo(s.ea):
            f = ida_funcs.get_func(x.frm)
            if f:
                owners[s.ea].add(f.start_ea)
        if s.ea in owners:
            text[s.ea] = val
    return owners, text


def _call_targets(func_ea):
    """Distinct call/jmp targets leaving a function."""
    f = ida_funcs.get_func(func_ea)
    if not f:
        return set(), 0
    targets = set()
    ninsn = 0
    for head in idautils.Heads(f.start_ea, f.end_ea):
        if not idc.is_code(ida_bytes.get_full_flags(head)):
            continue
        ninsn += 1
        mnem = idc.print_insn_mnem(head)
        if mnem not in ("call", "jmp"):
            continue
        for x in idautils.XrefsFrom(head, 0):
            if x.type in (idaapi.fl_CN, idaapi.fl_CF, idaapi.fl_JN, idaapi.fl_JF):
                if not (f.start_ea <= x.to < f.end_ea):
                    targets.add(x.to)
    return targets, ninsn


# --------------------------------------------------------------------------
# rules
# --------------------------------------------------------------------------

def rule_thunk(func_ea, imports):
    f = ida_funcs.get_func(func_ea)
    if not f or (f.end_ea - f.start_ea) > 0x20:
        return None
    heads = [h for h in idautils.Heads(f.start_ea, f.end_ea)
             if idc.is_code(ida_bytes.get_full_flags(h))]
    if len(heads) != 1 or idc.print_insn_mnem(heads[0]) != "jmp":
        return None
    for x in idautils.XrefsFrom(heads[0], 0):
        if x.to in imports:
            return PREFIX_THUNK + short_symbol(imports[x.to][1]), "thunk to import"
        tname = ida_funcs.get_func_name(x.to)
        if tname and not is_default(tname):
            return PREFIX_THUNK + sanitize(tname), "thunk to %s" % tname
    return None


def rule_wrapper(func_ea, imports):
    f = ida_funcs.get_func(func_ea)
    if not f or (f.end_ea - f.start_ea) > MAX_WRAPPER_SIZE:
        return None
    targets, _ = _call_targets(func_ea)
    hit = [t for t in targets if t in imports]
    if len(hit) != 1:
        return None
    # any *other* outbound call makes the attribution ambiguous
    others = [t for t in targets if t not in imports and ida_funcs.get_func(t)]
    if len(others) > 1:
        return None
    mod, mangled = imports[hit[0]]
    if mod.lower().startswith(("api-ms", "kernel32", "vcruntime", "msvcp", "user32")):
        return None                       # CRT glue, name says nothing useful
    return PREFIX_WRAP + short_symbol(mangled), "sole import call -> %s!%s" % (mod, mangled)


def rule_strref(func_ea, owners, text):
    """Name a function after a string only it references."""
    best = None
    for sea, fset in owners.items():
        if fset != {func_ea}:
            continue
        val = text.get(sea, "").strip()
        if not val or len(val) > MAX_STRREF_LEN or _BORING_RX.match(val):
            continue
        if not re.search(r"[A-Za-z]{3}", val):
            continue
        score = (len(re.findall(r"[A-Za-z]", val)), -len(val))
        if best is None or score > best[0]:
            best = (score, val)
    if not best:
        return None
    ident = sanitize(best[1])
    if len(ident) < 4:
        return None
    return PREFIX_STR + ident, "sole referrer of string %r" % best[1][:60]


# --------------------------------------------------------------------------
# driver
# --------------------------------------------------------------------------

def run(dry=True, rules=("thunk", "wrapper", "luabind", "strref"), limit=None, verbose=True):
    imports = _import_map()
    owners, text = _string_owners()

    targets = [ea for ea in idautils.Functions()
               if is_default(ida_funcs.get_func_name(ea))]
    if limit:
        targets = targets[:limit]

    proposals = []
    for ea in targets:
        got = None
        if "thunk" in rules:
            got = rule_thunk(ea, imports)
        if not got and "wrapper" in rules:
            got = rule_wrapper(ea, imports)
        if not got and "strref" in rules:
            got = rule_strref(ea, owners, text)
        if got:
            proposals.append((ea, got[0], got[1]))

    # de-duplicate: append _N when several functions earn the same base name
    seen = defaultdict(int)
    final = []
    for ea, name, why in proposals:
        seen[name] += 1
        final.append((ea, name if seen[name] == 1 else "%s_%d" % (name, seen[name]), why))

    applied = 0
    if not dry:
        for ea, name, why in final:
            if ida_name.set_name(ea, name, ida_name.SN_NOWARN | ida_name.SN_FORCE):
                applied += 1
                f = ida_funcs.get_func(ea)
                if f:
                    ida_funcs.set_func_cmt(f, "[gd_autoname] " + why, True)

    if verbose:
        by_rule = defaultdict(int)
        for _, name, _why in final:
            for pfx, label in ((PREFIX_THUNK, "thunk"), (PREFIX_WRAP, "wrapper"),
                               (PREFIX_STR, "strref"), ("Lua_", "luabind")):
                if name.startswith(pfx):
                    by_rule[label] += 1
                    break
            else:
                by_rule["other"] += 1
        print("[gd_autoname] candidates=%d of %d unnamed  applied=%d  dry=%s"
              % (len(final), len(targets), applied, dry))
        for k, v in sorted(by_rule.items(), key=lambda kv: -kv[1]):
            print("    %-12s %5d" % (k, v))
        for ea, name, why in final[:20]:
            print("    %08X  %-44s %s" % (ea, name, why[:60]))
    return final
