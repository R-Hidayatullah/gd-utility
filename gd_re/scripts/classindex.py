"""Build a per-category class index (class -> method count) from a gd_symdb dump.

    python gd_re/scripts/classindex.py Engine
    python gd_re/scripts/classindex.py Engine archive texture model3d
"""

import json
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "dump")

# Names that are namespaces or noise rather than real classes.
SKIP = {"GAME", "std", "mem", "operator", "type_info"}


def classes_in(module, cat):
    path = os.path.join(ROOT, module, "functions", cat + ".json")
    if not os.path.exists(path):
        return {}
    with open(path, encoding="utf-8") as fh:
        recs = json.load(fh)
    hits = {}
    for r in recs:
        d = r.get("demangled") or r["name"]
        # GAME::Class::Method  ->  Class
        m = re.search(r"\bGAME::(\w+)::", d)
        if not m:
            m = re.search(r"\b(\w+)::(?:~?\w+)\s*\(", d)
        if not m:
            continue
        cls = m.group(1)
        if cls in SKIP or cls.startswith("_"):
            continue
        hits.setdefault(cls, []).append(r["rva"])
    return hits


def main():
    module = sys.argv[1] if len(sys.argv) > 1 else "Engine"
    fdir = os.path.join(ROOT, module, "functions")
    cats = sys.argv[2:] or sorted(f[:-5] for f in os.listdir(fdir) if f.endswith(".json"))
    for cat in cats:
        hits = classes_in(module, cat)
        if not hits:
            continue
        total = sum(len(v) for v in hits.values())
        print("\n### %s  (%d classes, %d functions)" % (cat, len(hits), total))
        ordered = sorted(hits.items(), key=lambda kv: (-len(kv[1]), kv[0]))
        for cls, rvas in ordered:
            if len(rvas) < 2 and len(ordered) > 25:
                continue
            print("    %-34s %3d   @%08X" % (cls, len(rvas), min(rvas)))


main()
