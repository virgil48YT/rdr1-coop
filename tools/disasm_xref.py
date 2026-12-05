#!/usr/bin/env python3
"""
Function-aware disassembly of RDR.exe interest points.

Uses the PE .pdata exception directory (RUNTIME_FUNCTION) to recover exact
function boundaries (73k+ entries survive in this build), maps each string
xref to its owning function, disassembles the window around it, and lists
direct callers.

Usage:
  python tools/disasm_xref.py <exe> --at 0x42fb75 0x49f510 --before 48 --after 80
  python tools/disasm_xref.py <exe> --fn 0x49f340        # whole function head
  python tools/disasm_xref.py <exe> --find "snuSocket"   # string -> xref -> function
"""
from __future__ import annotations

import argparse
import bisect
import struct
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from pe_recon import PE, build_xrefs, scan_strings  # noqa: E402

try:
    import capstone
except ImportError:
    capstone = None


def load_pdata(pe: PE) -> list[tuple[int, int]]:
    rva, size = pe.directory(3)  # IMAGE_DIRECTORY_ENTRY_EXCEPTION
    if not rva or not size:
        return []
    off = pe.rva_to_off(rva)
    if off is None:
        return []
    out = []
    for i in range(size // 12):
        begin, end, _unwind = struct.unpack_from("<III", pe.data, off + i * 12)
        if begin and end and end > begin:
            out.append((begin, end))
    out.sort()
    return out


class FuncMap:
    def __init__(self, funcs: list[tuple[int, int]]):
        self.funcs = funcs
        self.starts = [f[0] for f in funcs]

    def owner(self, rva: int) -> tuple[int, int] | None:
        i = bisect.bisect_right(self.starts, rva) - 1
        if i < 0:
            return None
        b, e = self.funcs[i]
        if b <= rva < e:
            return (b, e)
        return None

    def size(self) -> int:
        return len(self.funcs)


def disasm(pe: PE, start: int, count: int, label: str):
    if capstone is None:
        print("  (capstone not installed)")
        return
    code = pe.read(start, count * 8)
    if not code:
        print(f"  cannot read 0x{start:x}")
        return
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    md.detail = True
    print(f"  --- {label} @ {start:#x} ---")
    n = 0
    for ins in md.disasm(code, start):
        text = f"  {ins.address:#010x}  {ins.mnemonic:<7} {ins.op_str}"
        # annotate rip-relative and call/jmp targets
        if ins.operands:
            for op in ins.operands:
                if op.type == capstone.x86.X86_OP_MEM and op.mem.base == capstone.x86.X86_REG_RIP:
                    tgt = ins.address + ins.size + op.mem.disp
                    s = pe.cstr(tgt, 96) if 0 < tgt < pe.size_of_image else None
                    if s:
                        s = "".join(c if 32 <= ord(c) < 127 else "?" for c in s)
                    text += f"   ; -> {tgt:#x}" + (f" '{s}'" if s else "")
                if op.type == capstone.x86.X86_OP_IMM and ins.mnemonic in ("call", "jmp"):
                    text += f"   ; -> {op.imm:#x}"
        # disambiguate overlapping lines
        text = text.replace("  ; -> ", "  ;-> ")
        print(text)
        n += 1
        if n >= count:
            break


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("exe")
    ap.add_argument("--at", nargs="*", default=[], help="addresses (hex ok) to disassemble around")
    ap.add_argument("--fn", nargs="*", default=[], help="function RVAs to dump from entry")
    ap.add_argument("--find", nargs="*", action="extend", default=[],
                    help="strings to resolve to xref -> function")
    ap.add_argument("--vtable", nargs="*", action="extend", default=[],
                    help="vtable RVAs to enumerate")
    ap.add_argument("--before", type=int, default=40)
    ap.add_argument("--after", type=int, default=90)
    ap.add_argument("--callers", type=int, default=12)
    args = ap.parse_args()

    with open(args.exe, "rb") as fh:
        data = fh.read()
    pe = PE(data)
    funcs = load_pdata(pe)
    fm = FuncMap(funcs)
    xr = build_xrefs(pe)
    print(f"functions in .pdata: {fm.size()}")

    def report(addr: int, why: str):
        owner = fm.owner(addr)
        print(f"\n=== {why}: 0x{addr:x}")
        if owner:
            print(f"  function: 0x{owner[0]:x}..0x{owner[1]:x}  (size {owner[1]-owner[0]})")
            callers = sorted(set(xr.call_refs.get(owner[0], [])))
            print(f"  callers : {[hex(c) for c in callers[:args.callers]]} ({len(callers)} total)")
            for c in callers[:3]:
                co = fm.owner(c)
                if co:
                    print(f"    caller 0x{c:x} in fn 0x{co[0]:x}")
        else:
            print("  (not inside a .pdata function)")
        start = owner[0] if owner and addr - owner[0] < 0x200 else max(0, addr - args.before)
        disasm(pe, start, args.after, "window")

    for v in args.vtable:
        vrva = int(v, 16)
        print(f"\n=== vtable 0x{vrva:x}")
        for i in range(64):
            p = pe.u64(vrva + i * 8)
            if p is None:
                break
            if p == 0:
                print(f"  [{i:2d}] 0x0  (null / terminator)")
                break
            off = p - pe.image_base
            owner = fm.owner(off) if 0 < off < pe.size_of_image else None
            fn = f"fn 0x{owner[0]:x}..0x{owner[1]:x}" if owner else ("data" if 0 < off < pe.size_of_image else "OUTSIDE")
            print(f"  [{i:2d}] 0x{p:x} -> rva 0x{off:x}  {fn}")

    for a in args.at:
        report(int(a, 16), "address")
    for f in args.fn:
        open_addr = int(f, 16)
        report(open_addr, "function")


    for needle in args.find:
        hits = scan_strings(pe, needle)
        print(f"\n##### string '{needle}': {len(hits['ascii'])} ascii / {len(hits['utf16'])} utf16")
        for h in hits["ascii"]:
            print(f"  ascii 0x{h['rva']:08x} {h['context'][:100]!r}")
            sites = sorted(set(xr.code_refs.get(h["rva"], [])))
            for site in sites[:8]:
                report(site, f"xref to '{needle}'")
            dsite = sorted(set(xr.data_refs.get(h["rva"], [])))
            if dsite:
                print(f"  data refs: {[hex(d) for d in dsite[:8]]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
