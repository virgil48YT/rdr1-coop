#!/usr/bin/env python3
"""
Recover RDR.exe's named-module registry protocol.

Linear-disassembles .text, tracks the last RIP-relative `lea` into each
register, and reports every indirect `call qword ptr [reg+disp]` together with
the string argument that was loaded just before it. This is how the engine
looks modules up by name (the site that requests "snuSocket").

Usage: python tools/registry.py <exe> [--disp 0x80] [--out recon/registry.md]
"""
from __future__ import annotations

import argparse
import collections
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from pe_recon import PE  # noqa: E402

try:
    import capstone
    from capstone import x86
except ImportError:
    raise SystemExit("capstone is required")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("exe")
    ap.add_argument("--disp", default=None, help="only this vtable displacement (hex)")
    ap.add_argument("--out", default=None)
    args = ap.parse_args()

    with open(args.exe, "rb") as fh:
        pe = PE(fh.read())
    text = next(s for s in pe.sections if s.name == ".text")
    blob = pe.data[text.raw_ptr:text.raw_ptr + text.raw_size]

    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    md.detail = True
    md.skipdata = True

    only = int(args.disp, 16) if args.disp else None

    # register name -> ("str", rva) | ("imm", value) | None
    last = collections.defaultdict(lambda: None)
    calls = []

    for ins in md.disasm(blob, text.va):
        if ins.id == 0:  # SKIPDATA filler
            continue
        m = ins.mnemonic
        try:
            ops = ins.operands
        except capstone.CsError:
            continue

        if m == "lea" and len(ops) == 2 and ops[0].type == x86.X86_OP_REG:
            dst = ins.reg_name(ops[0].reg)
            src = ops[1]
            if src.type == x86.X86_OP_MEM and src.mem.base == x86.X86_REG_RIP:
                target = ins.address + ins.size + src.mem.disp
                s = pe.cstr(target, 96) if 0 < target < pe.size_of_image else None
                if s and all(32 <= ord(c) < 127 for c in s) and len(s) >= 3:
                    last[dst] = ("str", target, s)
                else:
                    last[dst] = None
            elif src.type == x86.X86_OP_MEM and src.mem.base == 0 and src.mem.index == 0:
                last[dst] = ("data", src.mem.disp)
            else:
                last[dst] = None
            continue

        if m == "mov" and len(ops) == 2 and ops[0].type == x86.X86_OP_REG:
            dst = ins.reg_name(ops[0].reg)
            src = ops[1]
            if src.type == x86.X86_OP_IMM:
                last[dst] = ("imm", src.imm)
            elif src.type == x86.X86_OP_MEM and src.mem.base == x86.X86_REG_RIP:
                target = ins.address + ins.size + src.mem.disp
                s = pe.cstr(target, 64) if 0 < target < pe.size_of_image else None
                last[dst] = ("str", target, s) if s and all(32 <= ord(c) < 127 for c in s) else None
            else:
                last[dst] = None
            continue

        if m in ("call", "jmp") and len(ops) == 1:
            op = ops[0]
            if op.type == x86.X86_OP_MEM:
                base = op.mem.base
                base_name = ins.reg_name(base) if base else None
                key = base_name
                # unwind a one-step register chain (mov rax,[rcx] -> rax->rcx)
                if only is None or op.mem.disp == only:
                    arg = last.get("rdx") or last.get("r8") or None
                    calls.append((ins.address, key, op.mem.disp, arg))
            continue

        # any other instruction that writes a register invalidates the cache
        if ops and ops[0].type == x86.X86_OP_REG:
            try:
                last[ins.reg_name(ops[0].reg)] = None
            except Exception:
                pass

    # group interesting ones: calls whose arg register held a string
    rows = [c for c in calls if c[3] and c[3][0] == "str"]
    print(f"indirect call/jmp with a string argument: {len(rows)}")
    grouped = collections.defaultdict(list)
    for site, reg, disp, arg in rows:
        grouped[(disp, arg[2])].append(site)

    for (disp, s), sites in sorted(grouped.items(), key=lambda kv: (-len(kv[1]), kv[0][1])):
        print(f"  [vtbl+0x{disp:x}] \"{s[:60]}\"  x{len(sites)}  e.g. {[hex(x) for x in sites[:3]]}")

    if args.out:
        with open(args.out, "w", encoding="utf-8") as fh:
            fh.write("| vtable disp | string | sites | example site |\n|---|---|---|---|\n")
            for (disp, s), sites in sorted(grouped.items(), key=lambda kv: (kv[0][0], kv[0][1])):
                fh.write(f"| `+0x{disp:x}` | `{s}` | {len(sites)} | `0x{sites[0]:x}` |\n")
        print(f"wrote {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
