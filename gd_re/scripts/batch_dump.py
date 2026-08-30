"""Batch-mode driver: snapshot the auto-analysis comment baseline (once) and
write a full categorized gd_symdb dump for whatever IDB IDA was handed.

Run as:
    idat64 -A -Sgd_re/scripts/batch_dump.py bin/Engine.i64
"""

import os
import sys

import ida_auto
import ida_pro

_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)

import gd_symdb  # noqa: E402


def main():
    ida_auto.auto_wait()

    root = gd_symdb._root()
    if not os.path.exists(gd_symdb._baseline_path(root)):
        gd_symdb.snapshot_baseline()
    else:
        print("[batch_dump] reusing existing comment baseline")

    gd_symdb.dump()
    ida_pro.qexit(0)


main()
