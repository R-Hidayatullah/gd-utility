"""gd_vtable - recover virtual method names by correlating sibling vtables.

Grim Dawn.exe subclasses engine classes that live in Engine.dll / Game.dll.
Inherited slots point at import thunks that carry a full mangled name, while
overridden slots point at anonymous local functions.  Two vtables of the same
base family agree on the slot index of every virtual method, so a slot that is
named in one vtable names the same slot in its siblings.

That gives an *exact* method name for thousands of otherwise anonymous
functions.  It does not give the derived class name (RTTI is stripped from this
build), so recovered names are tagged with the vtable RVA instead of a class.

Usage inside IDA:
    import gd_vtable
    gd_vtable.run(dry=True)
    gd_vtable.run(dry=False)
"""

import re
from collections import Counter, defaultdict

import ida_bytes
import ida_funcs
import ida_name
import ida_segment
import idautils
import idc

MIN_SLOTS = 2                 # a vtable with one entry is indistinguishable
MIN_SHARED = 4                # (index, method) pairs needed to call two vtables siblings
MIN_VOTES = 2                 # sibling agreement needed before naming a slot
MIN_AGREEMENT = 0.8           # fraction of voting siblings that must concur

_DEFAULT_RX = re.compile(r"^(sub|nullsub|j_nullsub|loc)_[0-9A-Fa-f]+$")


def _is_default(name):
    return bool(_DEFAULT_RX.match(name or ""))


def _text_range():
    seg = ida_segment.get_segm_by_name(".text")
    return seg.start_ea, seg.end_ea


# Compiler/CRT stubs that appear in many unrelated vtables and carry no
# class semantics -- treating them as evidence merges unrelated families.
_NOISE = {
    "guard_check_icall_nop", "guard_dispatch_icall_nop", "UserMathErrorFunction",
    "purecall", "scanset", "terminate", "unexpected", "type_info", "dtor_type_info",
    "what", "AdjustPointer", "Doraise", "Rethrow",
}


def method_of(name):
    """Extract the bare method name from an *authoritative* C++ symbol.

    Only real mangled MSVC symbols count.  Plain names -- CRT helpers, and in
    particular the names gd_autoname invents -- must never be used as evidence,
    or the correlation feeds on its own guesses.
    """
    if not name or _is_default(name):
        return None
    if not name.startswith("?"):
        return None
    dem = ida_name.demangle_name(name, ida_name.MNG_SHORT_FORM) or name
    if "::" not in dem:
        return None
    dem = dem.split("(")[0].strip()
    dem = re.sub(r"^.*\b(public|private|protected|virtual|static):\s*", "", dem)
    parts = [p for p in dem.split("::") if p]
    if not parts:
        return None
    m = parts[-1]
    m = m.replace("~", "dtor_").replace("`", "").replace("'", "")
    m = re.sub(r"[^A-Za-z0-9_]+", "_", m).strip("_")
    if not m or m in _NOISE:
        return None
    return m


def find_vtables():
    """Return {start_ea: [slot function eas]}.

    A vtable starts at a data address that code takes the address of, and runs
    for as long as consecutive qwords are function starts and no *other* code
    reference lands mid-array (that would be the next vtable).
    """
    tlo, thi = _text_range()
    starts = set()
    referenced = set()

    for seg_name in (".rdata", ".data"):
        seg = ida_segment.get_segm_by_name(seg_name)
        if not seg:
            continue
        ea = seg.start_ea
        while ea < seg.end_ea:
            nxt = ida_bytes.next_head(ea, seg.end_ea)
            for x in idautils.XrefsTo(ea, 0):
                if idc.is_code(ida_bytes.get_full_flags(x.frm)):
                    referenced.add(ea)
                    q = ida_bytes.get_qword(ea)
                    f = ida_funcs.get_func(q)
                    if tlo <= q < thi and f and f.start_ea == q:
                        starts.add(ea)
                    break
            if nxt == idc.BADADDR or nxt <= ea:
                ea += 8
            else:
                ea = nxt

    vts = {}
    for start in sorted(starts):
        slots = []
        cur = start
        while True:
            if cur != start and cur in referenced:
                break                      # next vtable begins here
            q = ida_bytes.get_qword(cur)
            f = ida_funcs.get_func(q)
            if not (tlo <= q < thi and f and f.start_ea == q):
                break
            slots.append(q)
            cur += 8
        if len(slots) >= MIN_SLOTS:
            vts[start] = slots
    return vts


def run(dry=True, verbose=True):
    vts = find_vtables()

    # index -> method name, per vtable, for slots that already carry a name
    known = {}
    for va, slots in vts.items():
        k = {}
        for i, f in enumerate(slots):
            m = method_of(ida_funcs.get_func_name(f))
            if m:
                k[i] = m
        known[va] = k

    # pair vtables that agree on enough (index, method) pairs
    by_pair = defaultdict(set)
    for va, k in known.items():
        for i, m in k.items():
            by_pair[(i, m)].add(va)

    siblings = defaultdict(Counter)
    for pair, vas in by_pair.items():
        if len(vas) < 2:
            continue
        for a in vas:
            for b in vas:
                if a != b:
                    siblings[a][b] += 1

    proposals = []
    for va, slots in vts.items():
        fam = [b for b, c in siblings[va].items() if c >= MIN_SHARED]
        if not fam:
            continue
        for i, f in enumerate(slots):
            if not _is_default(ida_funcs.get_func_name(f)):
                continue
            votes = Counter()
            for b in fam:
                m = known[b].get(i)
                if m:
                    votes[m] += 1
            if not votes:
                continue
            best, n = votes.most_common(1)[0]
            if n < MIN_VOTES:
                continue
            # the siblings that have *any* name at this index must overwhelmingly
            # agree; a split vote means the families were merged wrongly
            total = sum(votes.values())
            if n / float(total) < MIN_AGREEMENT:
                continue
            proposals.append((f, "vf_%s_%06X" % (best, va & 0xFFFFFF),
                              "vtable %X slot %d, %d/%d siblings agree"
                              % (va, i, n, len(fam))))

    # one function can sit in several vtables; keep the first proposal only
    seen_fn = set()
    uniq = []
    for f, name, why in proposals:
        if f in seen_fn:
            continue
        seen_fn.add(f)
        uniq.append((f, name, why))

    used = Counter()
    final = []
    for f, name, why in uniq:
        used[name] += 1
        final.append((f, name if used[name] == 1 else "%s_%d" % (name, used[name]), why))

    applied = 0
    if not dry:
        for f, name, why in final:
            if ida_name.set_name(f, name, ida_name.SN_NOWARN | ida_name.SN_FORCE):
                applied += 1
                fn = ida_funcs.get_func(f)
                if fn:
                    ida_funcs.set_func_cmt(fn, "[gd_vtable] " + why, True)

    if verbose:
        print("[gd_vtable] vtables=%d  proposals=%d  applied=%d  dry=%s"
              % (len(vts), len(final), applied, dry))
        for f, name, why in final[:20]:
            print("    %08X  %-40s %s" % (f, name, why))
    return final
