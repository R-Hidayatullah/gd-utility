"""Batch-mode driver: decompile a list of functions (by name substring) and
write the pseudocode to gd_re/reports/decomp_<MODULE>.c

    set GD_DECOMP=Archive::OpenRead,Archive::GetFileEntry
    idat64 -A -Sgd_re/scripts/batch_decompile.py bin/Engine.i64
"""

import os
import sys

import ida_auto
import ida_hexrays
import ida_funcs
import ida_name
import ida_pro
import idautils

_HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(_HERE, "..", "reports")


def wanted_patterns():
    raw = os.environ.get("GD_DECOMP", "")
    return [p.strip() for p in raw.split(",") if p.strip()]


def main():
    ida_auto.auto_wait()
    if not ida_hexrays.init_hexrays_plugin():
        print("[decomp] hexrays unavailable")
        ida_pro.qexit(1)

    pats = wanted_patterns()
    if not pats:
        print("[decomp] set GD_DECOMP to a comma separated list of name patterns")
        ida_pro.qexit(1)

    import ida_nalt
    mod = os.path.splitext(os.path.basename(ida_nalt.get_root_filename() or "x"))[0]
    mod = mod.replace(" ", "_")
    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, "decomp_%s.c" % mod)

    hits = []
    for ea in idautils.Functions():
        name = ida_funcs.get_func_name(ea)
        dem = ida_name.demangle_name(name, ida_name.MNG_SHORT_FORM) or name
        for p in pats:
            if p in dem or p in name:
                hits.append((ea, dem))
                break

    with open(path, "w", encoding="utf-8") as fh:
        fh.write("/* decompiled from %s for patterns: %s */\n\n" % (mod, pats))
        for ea, dem in hits:
            fh.write("\n/* ==== %08X  %s ==== */\n" % (ea, dem))
            try:
                cf = ida_hexrays.decompile(ea)
                fh.write(str(cf) if cf else "/* decompile failed */\n")
            except Exception as exc:
                fh.write("/* decompile error: %s */\n" % exc)
            fh.write("\n")

    print("[decomp] %d functions -> %s" % (len(hits), path))
    ida_pro.qexit(0)


main()
