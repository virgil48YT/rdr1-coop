#!/usr/bin/env python3
"""
PE32+ reconnaissance for RDR.exe (RAGE remnant networking salvage).

Produces, for a list of keywords:
  * exact string RVAs / file offsets / section (ASCII + UTF-16LE)
  * MSVC RTTI type descriptor (".?AV<Name>@<ns>@@") RVAs
  * Complete Object Locator + vtable RVAs found via base relocations
  * data xrefs (64-bit absolute pointers fixed up by .reloc)
  * code xrefs (RIP-relative LEA/MOV and rel32 CALL/JMP) with caller RVAs

Usage: python tools/pe_recon.py <exe> [--json out.json] [--md out.md]
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
from dataclasses import dataclass, field

# ---------------------------------------------------------------- PE parsing


@dataclass
class Section:
    name: str
    va: int
    vsize: int
    raw_ptr: int
    raw_size: int
    characteristics: int

    @property
    def readable(self) -> bool:
        return bool(self.characteristics & 0x40000000)

    @property
    def executable(self) -> bool:
        return bool(self.characteristics & 0x20000000)


class PE:
    def __init__(self, data: bytes):
        self.data = data
        if data[:2] != b"MZ":
            raise SystemExit("not a PE (no MZ)")
        e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
        if data[e_lfanew:e_lfanew + 4] != b"PE\0\0":
            raise SystemExit("not a PE (no PE signature)")
        coff = e_lfanew + 4
        (self.machine, self.nsections, self.timestamp, _symptr, _nsym,
         self.opt_size, self.characteristics) = struct.unpack_from("<HHIIIHH", data, coff)
        opt = coff + 20
        self.magic = struct.unpack_from("<H", data, opt)[0]
        if self.magic != 0x20B:
            raise SystemExit(f"expected PE32+ (0x20b), got 0x{self.magic:x}")
        self.image_base = struct.unpack_from("<Q", data, opt + 24)[0]
        self.entry_rva = struct.unpack_from("<I", data, opt + 16)[0]
        self.size_of_image = struct.unpack_from("<I", data, opt + 56)[0]
        self.section_align = struct.unpack_from("<I", data, opt + 32)[0]
        ndirs = struct.unpack_from("<I", data, opt + 108)[0]
        self.dirs = []
        for i in range(min(ndirs, 16)):
            self.dirs.append(struct.unpack_from("<II", data, opt + 112 + i * 8))
        self.sections: list[Section] = []
        sec = opt + self.opt_size
        for i in range(self.nsections):
            name = data[sec + i * 40: sec + i * 40 + 8].rstrip(b"\0").decode("latin-1")
            vsize, va, raw_size, raw_ptr = struct.unpack_from("<IIII", data, sec + i * 40 + 8)
            chars = struct.unpack_from("<I", data, sec + i * 40 + 36)[0]
            self.sections.append(Section(name, va, vsize, raw_ptr, raw_size, chars))

    # -- mapping helpers ---------------------------------------------------
    def sec_of(self, rva: int) -> Section | None:
        for s in self.sections:
            span = max(s.vsize, s.raw_size)
            if s.va <= rva < s.va + span:
                return s
        return None

    def rva_to_off(self, rva: int) -> int | None:
        s = self.sec_of(rva)
        if s is None:
            return None
        delta = rva - s.va
        if delta >= s.raw_size:
            return None
        return s.raw_ptr + delta

    def read(self, rva: int, n: int) -> bytes | None:
        off = self.rva_to_off(rva)
        if off is None or off + n > len(self.data):
            return None
        return self.data[off:off + n]

    def u32(self, rva: int) -> int | None:
        b = self.read(rva, 4)
        return struct.unpack("<I", b)[0] if b else None

    def u64(self, rva: int) -> int | None:
        b = self.read(rva, 8)
        return struct.unpack("<Q", b)[0] if b else None

    def cstr(self, rva: int, limit: int = 512) -> str | None:
        off = self.rva_to_off(rva)
        if off is None:
            return None
        end = self.data.find(b"\0", off, off + limit)
        if end < 0:
            return None
        return self.data[off:end].decode("latin-1")

    # -- directories -------------------------------------------------------
    def directory(self, idx: int):
        return self.dirs[idx] if idx < len(self.dirs) else (0, 0)

    def relocations(self) -> list[int]:
        """RVAs of 64-bit absolute addresses that the loader fixes up."""
        rva, size = self.directory(5)
        out: list[int] = []
        if not rva or not size:
            return out
        off = self.rva_to_off(rva)
        if off is None:
            return out
        end = off + size
        while off + 8 <= end:
            page_rva, block_size = struct.unpack_from("<II", self.data, off)
            if block_size < 8:
                break
            n = (block_size - 8) // 2
            for i in range(n):
                entry = struct.unpack_from("<H", self.data, off + 8 + i * 2)[0]
                if entry >> 12 == 10:  # IMAGE_REL_BASED_DIR64
                    out.append(page_rva + (entry & 0xFFF))
            off += block_size
        return out

    def imports(self) -> dict[str, list[str]]:
        rva, _size = self.directory(1)
        out: dict[str, list[str]] = {}
        if not rva:
            return out
        off = self.rva_to_off(rva)
        if off is None:
            return out
        while True:
            ilt, _ts, _fwd, name_rva, iat = struct.unpack_from("<IIIII", self.data, off)
            if name_rva == 0:
                break
            dll = (self.cstr(name_rva) or "?").lower()
            funcs: list[str] = []
            thunk = ilt or iat
            toff = self.rva_to_off(thunk)
            if toff is not None:
                while toff + 8 <= len(self.data):
                    v = struct.unpack_from("<Q", self.data, toff)[0]
                    if v == 0:
                        break
                    if v & 0x8000000000000000:
                        funcs.append(f"ord#{v & 0xFFFF}")
                    else:
                        funcs.append(self.cstr((v & 0x7FFFFFFF) + 2) or "?")
                    toff += 8
            out.setdefault(dll, []).extend(funcs)
            off += 20
        return out


# ---------------------------------------------------------------- scanning


def scan_strings(pe: PE, needle: str) -> dict[str, list[dict]]:
    hits: dict[str, list[dict]] = {"ascii": [], "utf16": []}
    data = pe.data
    for s in pe.sections:
        if s.raw_size == 0:
            continue
        base = s.raw_ptr
        blob = data[base:base + s.raw_size]
        # ASCII
        i = blob.find(needle.encode("latin-1"))
        while i >= 0:
            rva = s.va + i
            hits["ascii"].append({
                "rva": rva, "file_off": base + i, "section": s.name,
                "context": pe.cstr(rva, 256),
            })
            i = blob.find(needle.encode("latin-1"), i + 1)
        # UTF-16LE
        u = needle.encode("utf-16-le")
        i = blob.find(u)
        while i >= 0:
            rva = s.va + i
            off = base + i
            end = data.find(b"\0\0", off)
            text = data[off:end].decode("utf-16-le", "replace") if end > 0 else ""
            hits["utf16"].append({"rva": rva, "file_off": off, "section": s.name, "context": text[:200]})
            i = blob.find(u, i + 1)
    return hits


@dataclass
class XrefIndex:
    data_refs: dict[int, list[int]] = field(default_factory=dict)   # target rva -> sites
    code_refs: dict[int, list[int]] = field(default_factory=dict)
    call_refs: dict[int, list[int]] = field(default_factory=dict)


def build_xrefs(pe: PE) -> XrefIndex:
    idx = XrefIndex()
    # data refs: absolute pointers that the loader relocates
    for site in pe.relocations():
        v = pe.u64(site)
        if v is None:
            continue
        target = v - pe.image_base
        if 0 < target < pe.size_of_image:
            idx.data_refs.setdefault(target, []).append(site)

    # absolute pointers stored in readable data (this image is /FIXED: almost no
    # .reloc entries, so vtable/table pointers exist as raw VA qwords)
    lo, hi = pe.image_base, pe.image_base + pe.size_of_image
    for s in pe.sections:
        if not s.readable or not s.raw_size:
            continue
        blob = pe.data[s.raw_ptr:s.raw_ptr + s.raw_size]
        n = len(blob) // 8
        for i, (v,) in enumerate(struct.iter_unpack("<Q", blob[:n * 8])):
            if lo <= v < hi:
                target = v - lo
                if 0 < target < pe.size_of_image:
                    idx.data_refs.setdefault(target, []).append(s.va + i * 8)

    # code refs: RIP-relative operands and rel32 branches inside executable sections
    REXW_PREFIX = {0x48, 0x49, 0x4C, 0x4D}
    for s in pe.sections:
        if not s.executable or s.raw_size == 0:
            continue
        blob = pe.data[s.raw_ptr:s.raw_ptr + s.raw_size]
        for i in range(len(blob) - 8):
            b = blob[i]
            if b in REXW_PREFIX:
                op = blob[i + 1]
                # 8B /r, 8D /r, 89 /r, 3B /r, 39 /r with mod=00 rm=101 -> rip+disp32
                if op in (0x8B, 0x8D, 0x89, 0x3B, 0x39):
                    modrm = blob[i + 2]
                    if (modrm & 0xC7) == 0x05:
                        disp = struct.unpack_from("<i", blob, i + 3)[0]
                        instr_rva = s.va + i
                        target = instr_rva + 7 + disp
                        if 0 < target < pe.size_of_image:
                            idx.code_refs.setdefault(target, []).append(instr_rva)
            elif b in (0xE8, 0xE9):
                disp = struct.unpack_from("<i", blob, i + 1)[0]
                instr_rva = s.va + i
                target = instr_rva + 5 + disp
                if 0 < target < pe.size_of_image:
                    idx.call_refs.setdefault(target, []).append(instr_rva)
    return idx


def rtti_class_names(pe: PE) -> list[dict]:
    """Find MSVC type descriptor name strings: '.?AVName@@' / '.?AUName@@' etc."""
    out = []
    for s in pe.sections:
        if s.raw_size == 0:
            continue
        base = s.raw_ptr
        blob = pe.data[base:base + s.raw_size]
        i = blob.find(b".?A")
        while i >= 0:
            end = blob.find(b"@@", i)
            if end > 0:
                raw = blob[i:end + 2]
                if all(32 <= c < 127 for c in raw) and len(raw) < 220:
                    out.append({
                        "rva": s.va + i,
                        "name": raw.decode("latin-1"),
                        "section": s.name,
                    })
            i = blob.find(b".?A", i + 1)
    return out


def find_vtables(pe: PE, tdesc_rva: int) -> dict:
    """Locate COL(s) pointing at the type descriptor, then vtables pointing at the COL."""
    cols = []
    for site in pe.relocations():
        v = pe.u64(site)
        if v is None:
            continue
        if v - pe.image_base == tdesc_rva:
            col_rva = site - 12  # pTypeDescriptor is the 4th DWORD of the COL
            sig = pe.u32(col_rva)
            if sig in (0, 1):
                cols.append(col_rva)
    vtables = []
    for col in cols:
        for site in pe.relocations():
            v = pe.u64(site)
            if v is not None and v - pe.image_base == col:
                vtables.append(site + 8)  # vtable[0] follows the COL pointer
    return {"cols": sorted(set(cols)), "vtables": sorted(set(vtables))}


def describe_function(pe: PE, idx: XrefIndex, rva: int) -> dict:
    return {
        "rva": rva,
        "callers": sorted(set(idx.call_refs.get(rva, []))),
        "jumpers": sorted({s for s in idx.call_refs.get(rva, []) if s != rva}),
        "data_refs": sorted(set(idx.data_refs.get(rva, []))),
        "code_refs": sorted(set(idx.code_refs.get(rva, [])))[:32],
    }


KEYWORDS = [
    "snuSocket", "NetSession", "RdR2NetClient", "NetObject", "NetClient",
    "GameSpy", "gamespy", "gpsz", "gpcm", "gcdmaster", "peerchat", "qr2",
    "rage::net", "netSocket", "NetConnection", "NetReplicator", "Replication",
    "ObjectOwnership", "NetPlayer", "rline", "RosNet", "NetworkManager",
    "Matchmaking", "SessionHost", "LanSession", "netsession", "netsocket",
    "MultipLayer", "multiplayer", "coop", "Coop",
    "NETWORK_SESSION", "NETWORK_IS_SESSION", "pc_gamer",
    "steam_api", "SteamNetworking",
]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("exe")
    ap.add_argument("--json", default=None)
    ap.add_argument("--md", default=None)
    ap.add_argument("--keywords", default=None, help="comma separated extra keywords")
    args = ap.parse_args()

    with open(args.exe, "rb") as fh:
        data = fh.read()
    pe = PE(data)
    print(f"file            : {args.exe} ({len(data)} bytes)")
    print(f"machine         : 0x{pe.machine:04x}  imagebase 0x{pe.image_base:016x}  entry 0x{pe.entry_rva:x}")
    print(f"sections        : {len(pe.sections)}")
    for s in pe.sections:
        print(f"  {s.name:<9} va=0x{s.va:08x} vsz=0x{s.vsize:08x} raw=0x{s.raw_size:08x} "
              f"({'R' if s.readable else '-'}{'X' if s.executable else '-'})")

    imports = pe.imports()
    print(f"imports         : {len(imports)} DLLs")
    for dll in sorted(imports):
        names = imports[dll]
        net = [n for n in names if any(k in n.lower() for k in
               ("socket", "wsastart", "sendto", "recvfrom", "connect", "bind",
                "internet", "winhttp", "http", "steam", "select", "gethostby"))]
        print(f"  {dll:<28} {len(names):3d} fns" + (f"  [net: {', '.join(net[:10])}]" if net else ""))

    keywords = list(KEYWORDS)
    if args.keywords:
        keywords += [k.strip() for k in args.keywords.split(",") if k.strip()]

    idx = build_xrefs(pe)
    print(f"xref index      : {len(idx.data_refs)} data targets, "
          f"{len(idx.code_refs)} code targets, {len(idx.call_refs)} call targets")

    rtti = rtti_class_names(pe)
    print(f"rtti descriptors: {len(rtti)}")

    report = {
        "file": args.exe,
        "image_base": pe.image_base,
        "entry_rva": pe.entry_rva,
        "sections": [s.__dict__ for s in pe.sections],
        "imports": {k: sorted(v) for k, v in imports.items()},
        "keywords": {},
        "rtti": rtti,
    }

    for kw in keywords:
        hits = scan_strings(pe, kw)
        entry = {"strings": hits, "rtti": [], "vtables": [], "code_refs": [], "data_refs": []}
        for r in rtti:
            if kw.lower() in r["name"].lower():
                vt = find_vtables(pe, r["rva"])
                entry["rtti"].append({**r, **vt})
                entry["vtables"].extend(vt["vtables"])
        for kind in ("ascii", "utf16"):
            for h in hits[kind]:
                entry["data_refs"].extend(idx.data_refs.get(h["rva"], []))
                entry["code_refs"].extend(idx.code_refs.get(h["rva"], []))
        entry["vtables"] = sorted(set(entry["vtables"]))
        entry["code_refs"] = sorted(set(entry["code_refs"]))
        entry["data_refs"] = sorted(set(entry["data_refs"]))
        total = sum(len(v) for v in hits.values()) + len(entry["rtti"])
        report["keywords"][kw] = entry
        if total or entry["code_refs"]:
            print(f"\n[{kw}] strings={len(hits['ascii'])}a/{len(hits['utf16'])}w "
                  f"rtti={len(entry['rtti'])} code_xrefs={len(entry['code_refs'])} vts={len(entry['vtables'])}")
            for h in hits["ascii"][:8]:
                print(f"    str  0x{h['rva']:08x} {h['section']:<8} {h['context'][:90]!r}")
            for h in hits["utf16"][:4]:
                print(f"    wstr 0x{h['rva']:08x} {h['section']:<8} {h['context'][:70]!r}")
            for r in entry["rtti"][:6]:
                print(f"    rtti 0x{r['rva']:08x} {r['name']}  col={[hex(c) for c in r['cols']]} "
                      f"vt={[hex(v) for v in r['vtables']]}")
            if entry["code_refs"]:
                print(f"    code xrefs: {[hex(x) for x in entry['code_refs'][:12]]}")

    if args.json:
        with open(args.json, "w", encoding="utf-8") as fh:
            json.dump(report, fh, indent=1)
        print(f"\nwrote {args.json}")
    if args.md:
        with open(args.md, "w", encoding="utf-8") as fh:
            fh.write("# PE recon\n\n")
            for kw, e in report["keywords"].items():
                n = len(e["strings"]["ascii"]) + len(e["strings"]["utf16"]) + len(e["rtti"])
                if not n and not e["code_refs"]:
                    continue
                fh.write(f"## {kw}\n\n")
                for h in e["strings"]["ascii"]:
                    fh.write(f"- ascii `0x{h['rva']:08x}` `{h['context'][:120]}`\n")
                for h in e["strings"]["utf16"]:
                    fh.write(f"- utf16 `0x{h['rva']:08x}` `{h['context'][:120]}`\n")
                for r in e["rtti"]:
                    fh.write(f"- rtti `0x{r['rva']:08x}` `{r['name']}` vtables={[hex(v) for v in r['vtables']]}\n")
                if e["code_refs"]:
                    fh.write(f"- code xrefs: {[hex(x) for x in e['code_refs'][:24]]}\n")
                fh.write("\n")
        print(f"wrote {args.md}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
