#!/usr/bin/env python3
"""Dump filtered C strings from a PE image (RDR.exe), grouped by section.

Usage: python tools/dump_strings.py <exe> --filter net --min 4 --max 80 [--limit 400]
Filters are case-insensitive substrings, matched against the whole string.
"""
from __future__ import annotations

import argparse
import re
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from pe_recon import PE  # noqa: E402


def iter_strings(pe: PE, minlen: int, maxlen: int, sections: set[str] | None = None):
    for s in pe.sections:
        if sections and s.name not in sections:
            continue
        if s.raw_size == 0:
            continue
        blob = pe.data[s.raw_ptr:s.raw_ptr + s.raw_size]
        for m in re.finditer(rb"[\x20-\x7e]{%d,%d}" % (minlen, maxlen), blob):
            yield s.name, s.va + m.start(), m.group().decode("ascii")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("exe")
    ap.add_argument("--filter", nargs="*", action="extend", default=[])
    ap.add_argument("--exclude", nargs="*", action="extend", default=[])
    ap.add_argument("--section", nargs="*", action="extend", default=None)
    ap.add_argument("--min", type=int, default=4)
    ap.add_argument("--max", type=int, default=96)
    ap.add_argument("--limit", type=int, default=500)
    ap.add_argument("--out", default=None)
    args = ap.parse_args()

    with open(args.exe, "rb") as fh:
        data = fh.read()
    pe = PE(data)
    secs = set(args.section) if args.section else None
    filters = [f.lower() for f in args.filter]
    excludes = [e.lower() for e in args.exclude]

    rows = []
    for sec, rva, text in iter_strings(pe, args.min, args.max, secs):
        low = text.lower()
        if filters and not any(f in low for f in filters):
            continue
        if any(e in low for e in excludes):
            continue
        rows.append((rva, sec, text))

    rows.sort()
    seen = set()
    out_lines = []
    for rva, sec, text in rows:
        key = text.lower()
        if key in seen:
            continue
        seen.add(key)
        out_lines.append(f"0x{rva:08x} {sec:<7} {text}")
    for line in out_lines[:args.limit]:
        print(line)
    print(f"\n-- {len(out_lines)} unique matching strings --", file=sys.stderr)
    if args.out:
        with open(args.out, "w", encoding="utf-8") as fh:
            fh.write("\n".join(out_lines) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
