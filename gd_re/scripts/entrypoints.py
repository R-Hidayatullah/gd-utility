"""Print the methods of specific classes from a gd_symdb dump.

    python gd_re/scripts/entrypoints.py Engine GraphicsMesh GraphicsAnim
"""

import json
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "dump")


def all_records(module):
    fdir = os.path.join(ROOT, module, "functions")
    for fn in sorted(os.listdir(fdir)):
        if fn.endswith(".json"):
            with open(os.path.join(fdir, fn), encoding="utf-8") as fh:
                for r in json.load(fh):
                    yield fn[:-5], r


def clean(d):
    d = re.sub(r"class std::basic_string<char,struct std::char_traits<char>,"
               r"class std::allocator<char> >", "std::string", d)
    d = re.sub(r"\bclass |\bstruct |\benum |\bpublic: |\bprivate: |\bprotected: ", "", d)
    d = re.sub(r"__cdecl |__ptr64|\bvirtual\b|\bstatic\b", "", d)
    return re.sub(r"\s+", " ", d).strip()


def main():
    module = sys.argv[1]
    wanted = sys.argv[2:]
    hits = {w: [] for w in wanted}
    for cat, r in all_records(module):
        d = clean(r.get("demangled") or r["name"])
        for w in wanted:
            if re.search(r"\b%s::" % re.escape(w), d):
                hits[w].append((r["rva"], d, cat))
                break
    for w in wanted:
        rows = sorted(set(hits[w]))
        print("\n## %s::  (%d methods)" % (w, len(rows)))
        for rva, d, cat in rows:
            print("  %08X  [%s]  %s" % (rva, cat, d[:160]))


main()
