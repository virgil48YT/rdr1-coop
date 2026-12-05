#!/usr/bin/env python3
"""
Walk the direct-caller graph upward from one or more function RVAs.

Usage:
  python tools/callers.py <exe> --from 0x49f520 --depth 3
  python tools/callers.py <exe> --from-str snuSocket --depth 2
"""
from __future__ import annotations

import argparse
import sys
from collections import deque

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from pe_recon import PE, build_xrefs, scan_strings  # noqa: E402
from disasm_xref import FuncMap, load_pdata  # noqa: E402


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("exe")
    ap.add_argument("--from", dest="roots", nargs="+", action="extend", default=[])
    ap.add_argument("--from-str", dest="strings", nargs="+", action="extend", default=[])
    ap.add_argument("--depth", type=int, default=2)
    ap.add_argument("--max", type=int, default=200)
    args = ap.parse_args()

    with open(args.exe, "rb") as fh:
        pe = PE(fh.read())
    fm = FuncMap(load_pdata(pe))
    xr = build_xrefs(pe)

    roots: set[int] = {int(r, 16) for r in args.roots}
    for needle in args.strings:
        for h in scan_strings(pe, needle)["ascii"]:
            for site in xr.code_refs.get(h["rva"], []):
                owner = fm.owner(site)
                if owner:
                    print(f"[str] {needle!r} @0x{h['rva']:x} xref 0x{site:x} -> fn 0x{owner[0]:x}")
                    roots.add(owner[0])
            for site in xr.data_refs.get(h["rva"], []):
                print(f"[str] {needle!r} @0x{h['rva']:x} data xref 0x{site:x}")

    seen = set()
    q = deque((r, 0) for r in sorted(roots))
    printed = 0
    while q and printed < args.max:
        fn, depth = q.popleft()
        if fn in seen:
            continue
        seen.add(fn)
        own = fm.owner(fn)
        size = f"0x{own[1]-own[0]:x}" if own else "?"
        callers = sorted(set(xr.call_refs.get(fn, [])))
        print(f"{'  ' * depth}fn 0x{fn:x} (size {size}) callers={len(callers)}"
              + (f" {' '.join(hex(c) for c in callers[:6])}" if callers else ""))
        printed += 1
        if depth < args.depth:
            for c in callers[:8]:
                co = fm.owner(c)
                if co and co[0] not in seen:
                    q.append((co[0], depth + 1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
