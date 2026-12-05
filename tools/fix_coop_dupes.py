#!/usr/bin/env python3
"""
Repair the duplicated blocks left by the non-idempotent patch run:
  * the `if (now >= nextDiag_)` block appears twice
  * `respawnAt_ = 0; nextDiag_ = now + 5000;` appears twice
  * the `nextSnapLog_` member was never declared

Operates on raw bytes and preserves the file's existing line endings exactly.
Usage: python tools/fix_coop_dupes.py [--check]
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

TARGET = Path(__file__).resolve().parents[3] / "outputs" / "rdr_coop.cpp"

DIAG_LINES = [
    "        if (now >= nextDiag_) {",
    "            nextDiag_ = now + 5000;",
    "            const auto here = position(actor_);",
    '            log(path, "replica handle %d current %u valid %d model %d outfit %d distance %.1f",',
    "                actor_, static_cast<unsigned>(current_), valid(actor_) ? 1 : 0,",
    "                native<int>(N::ActorEnum, actor_), native<int>(N::ActorVariation, actor_),",
    "                finite(here) ? std::sqrt(distanceSquared(here, localPos)) : -1.f);",
    "        }",
]
PAIR_LINES = [
    "        respawnAt_ = 0;",
    "        nextDiag_ = now + 5000;",
]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args()

    raw = TARGET.read_bytes()
    eol = b"\r\n" if b"\r\n" in raw else b"\n"
    text = raw.decode("utf-8", "surrogateescape")
    eol_s = eol.decode()
    changed = []

    diag = eol_s.join(DIAG_LINES)
    if text.count(diag) == 2:
        text = text.replace(diag + eol_s + diag, diag, 1)
        # fall back to a direct double-replace if they were not adjacent
        text = text.replace(diag + eol_s + diag, diag)
        changed.append("dedupe diagnostics block")
    elif text.count(diag) != 1:
        print(f"FAIL diagnostics block occurs {text.count(diag)} times")
        return 1

    pair = eol_s.join(PAIR_LINES)
    while text.count(pair + eol_s + pair) >= 1:
        text = text.replace(pair + eol_s + pair, pair, 1)
        changed.append("dedupe respawn/diag prefix")

    field_old = "    u64 respawnAt_{}, nextDiag_{};"
    field_new = "    u64 respawnAt_{}, nextDiag_{}, nextSnapLog_{};"
    if text.count(field_old) == 1:
        text = text.replace(field_old, field_new, 1)
        changed.append("declare nextSnapLog_")
    elif text.count(field_new) != 1:
        print(f"FAIL member declaration state: old={text.count(field_old)} new={text.count(field_new)}")
        return 1

    if not changed:
        print("nothing to repair")
        return 0
    for item in changed:
        print(f"FIX    {item}")
    if args.check:
        print("(--check: not written)")
        return 0
    TARGET.write_bytes(text.encode("utf-8", "surrogateescape"))
    print(f"wrote {TARGET}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
