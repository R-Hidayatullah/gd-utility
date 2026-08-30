"""Print the API surface of one or more subsystem categories from a gd_symdb dump.

    python gd_re/scripts/report.py Engine archive model3d animation
    python gd_re/scripts/report.py Engine --list
"""

import json
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "dump")


def load(module, cat):
    path = os.path.join(ROOT, module, "functions", cat + ".json")
    if not os.path.exists(path):
        return []
    with open(path, encoding="utf-8") as fh:
        return json.load(fh)


def pretty(rec):
    """Prefer the demangled signature, trimmed to something readable."""
    d = rec.get("demangled") or rec["name"]
    d = re.sub(r"class std::basic_string<char,struct std::char_traits<char>,"
               r"class std::allocator<char> >", "std::string", d)
    d = re.sub(r"\bclass |\bstruct |\benum |\bpublic: |\bprivate: |\bprotected: ", "", d)
    d = re.sub(r"__cdecl |__ptr64|\bvirtual\b|\bstatic\b", "", d)
    d = re.sub(r"\s+", " ", d).strip()
    return d


def group_by_class(recs):
    out = {}
    for r in recs:
        d = pretty(r)
        m = re.search(r"(\w+)::(~?\w+)", d)
        key = m.group(1) if m else "(free functions)"
        out.setdefault(key, []).append((r["rva"], d))
    return out


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return
    module = sys.argv[1]
    cats = sys.argv[2:]
    fdir = os.path.join(ROOT, module, "functions")
    if not cats or cats == ["--list"]:
        for fn in sorted(os.listdir(fdir)):
            print(fn[:-5], len(load(module, fn[:-5])))
        return
    for cat in cats:
        recs = load(module, cat)
        print("\n" + "=" * 72)
        print("%s / %s   (%d functions)" % (module, cat, len(recs)))
        print("=" * 72)
        groups = group_by_class(recs)
        for cls in sorted(groups, key=lambda c: -len(groups[c])):
            rows = groups[cls]
            print("\n-- %s  [%d]" % (cls, len(rows)))
            for rva, d in sorted(rows):
                print("   %08X  %s" % (rva, d[:150]))


main()
