#!/usr/bin/env python3
"""
Cluster map: for each engine name pattern, locate the containing C string,
its code xrefs, the owning .pdata function and that function's direct callers.

Usage: python tools/cluster.py <exe> --names snu NetSession --out recon/cluster_snu.md
"""
from __future__ import annotations

import argparse
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from pe_recon import PE, build_xrefs  # noqa: E402
from disasm_xref import FuncMap, load_pdata  # noqa: E402


def string_start(pe: PE, rva: int) -> int:
    off = pe.rva_to_off(rva)
    while off is not None and off > 0 and 0x20 <= pe.data[off - 1] < 0x7F:
        off -= 1
        rva -= 1
    return rva


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("exe")
    ap.add_argument("--names", nargs="+", action="extend", required=True)
    ap.add_argument("--out", default=None)
    ap.add_argument("--limit", type=int, default=400)
    args = ap.parse_args()

    with open(args.exe, "rb") as fh:
        pe = PE(fh.read())
    fm = FuncMap(load_pdata(pe))
    xr = build_xrefs(pe)

    found: dict[int, str] = {}
    for pat in args.names:
        needle = pat.encode("latin-1")
        for s in pe.sections:
            if s.raw_size == 0:
                continue
            blob = pe.data[s.raw_ptr:s.raw_ptr + s.raw_size]
            i = blob.find(needle)
            while i >= 0:
                rva = s.va + i
                start = string_start(pe, rva)
                text = pe.cstr(start, 160) or ""
                found[start] = text
                i = blob.find(needle, i + 1)

    lines = ["| string | str RVA | xref site | owning function | size | direct callers |",
             "|---|---|---|---|---|---|"]
    print(f"{'string':<48} {'str RVA':<11} {'xref':<10} {'function':<22} callers")
    for rva in sorted(found):
        text = found[rva]
        if len(text) > 100:
            continue
        sites = sorted(set(xr.code_refs.get(rva, [])))
        if not sites:
            print(f"{text[:46]:<48} 0x{rva:08x}  (no rip-relative code xref)")
            lines.append(f"| `{text}` | `0x{rva:08x}` | — | — | — | — |")
            continue
        for site in sites[:3]:
            owner = fm.owner(site)
            if not owner:
                print(f"{text[:46]:<48} 0x{rva:08x}  0x{site:08x}  (leaf, no .pdata)")
                lines.append(f"| `{text}` | `0x{rva:08x}` | `0x{site:08x}` | leaf | — | — |")
                continue
            fb, fe = owner
            callers = sorted(set(xr.call_refs.get(fb, [])))
            cfn = [c for c in callers[:6]]
            print(f"{text[:46]:<48} 0x{rva:08x}  0x{site:08x}  "
                  f"0x{fb:x}..0x{fe:x}  {[hex(c) for c in cfn]}")
            lines.append(f"| `{text}` | `0x{rva:08x}` | `0x{site:08x}` | `0x{fb:x}` "
                         f"| `0x{fe-fb:x}` | {', '.join('`0x%x`' % c for c in cfn)} |")

    if args.out:
        with open(args.out, "w", encoding="utf-8") as fh:
            fh.write("\n".join(lines) + "\n")
        print(f"\nwrote {args.out} ({len(lines)-2} rows)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
