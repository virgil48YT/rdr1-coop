#!/usr/bin/env python3
"""
For each name string: string RVA -> data pointer slot(s) -> code refs to those
slots -> owning functions. Reveals the registration/deserialisation code that
consumes engine name tables (e.g. the snu message factory).

Usage: python tools/msg_factory.py <exe> --names snuMsg NetObjectManager:: --out recon/msg_factory.md
"""
from __future__ import annotations

import argparse
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from pe_recon import PE, build_xrefs  # noqa: E402
from disasm_xref import FuncMap, load_pdata  # noqa: E402


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("exe")
    ap.add_argument("--names", nargs="+", action="extend", required=True)
    ap.add_argument("--out", default=None)
    args = ap.parse_args()

    with open(args.exe, "rb") as fh:
        pe = PE(fh.read())
    fm = FuncMap(load_pdata(pe))
    xr = build_xrefs(pe)

    lines = []
    for needle in args.names:
        b = needle.encode("latin-1")
        print(f"\n### {needle}")
        for s in pe.sections:
            if not s.raw_size:
                continue
            blob = pe.data[s.raw_ptr:s.raw_ptr + s.raw_size]
            i = blob.find(b)
            while i >= 0:
                rva = s.va + i
                text = pe.cstr(rva, 120) or ""
                ptrs = sorted(set(xr.data_refs.get(rva, [])))
                if not ptrs:
                    print(f"  0x{rva:08x} {text[:60]!r}  (no pointer tables)")
                for p in ptrs[:3]:
                    users = sorted(set(xr.code_refs.get(p, [])))
                    owners = []
                    for u in users[:6]:
                        o = fm.owner(u)
                        owners.append(hex(o[0]) if o else "leaf")
                    print(f"  0x{rva:08x} {text[:44]!r} <- ptr@0x{p:x} code_users={[hex(u) for u in users[:4]]} fns={owners}")
                    lines.append(f"| `{text}` | `0x{rva:08x}` | `0x{p:x}` | "
                                 f"{', '.join('`0x%x`' % u for u in users[:4])} | "
                                 f"{', '.join(owners)} |")
                i = blob.find(b, i + 1)

    if args.out:
        with open(args.out, "w", encoding="utf-8") as fh:
            fh.write("| string | string RVA | pointer slot | code users of slot | owning fns |\n")
            fh.write("|---|---|---|---|---|\n")
            fh.write("\n".join(lines) + "\n")
        print(f"\nwrote {args.out} ({len(lines)} rows)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
