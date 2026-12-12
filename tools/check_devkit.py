"""Compare direct plugin native argument counts with the PC script corpus.

Run from any directory with Python 3.10+ and a local rdr1_mp_devkit path.
Only read SDK declarations and extracted script listings. No game required.
"""
import argparse
from collections import Counter, defaultdict
from pathlib import Path
import re

SOURCE = Path(__file__).resolve().parents[1] / "src" / "rdr_coop.cpp"
CALL = re.compile(rb"argc=(\d+) ret=\d+[^\n]*?hash=0x([0-9a-fA-F]+)")


def direct_calls(source):
    # This deliberately handles the direct native<T>(N::Name, ...) and
    # readVector patterns used here. Track nested calls and vector literals.
    source = re.sub(r'//[^\n]*|"(?:\\.|[^"\\])*"', ' ', source)
    for match in re.finditer(r'\b(native<[^>]+>|readVector)\(N::(\w+)', source):
        depth = count = 0
        for char in source[match.end():]:
            if char in '([{':
                depth += 1
            elif char in ')]}':
                if not depth:
                    break
                depth -= 1
            elif char == ',' and not depth:
                count += 1
        yield match[2], count + int(match[1] == 'readVector')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('kit', type=Path)
    kit = parser.parse_args().kit
    sdk = (kit / 'sdk/natives.h').read_text(encoding='utf-8')
    names = {int(h, 16): name for name, h in re.findall(
        r'uint32_t n_(\w+) = 0x([a-fA-F0-9]+);', sdk)}
    source = SOURCE.read_text(encoding='utf-8')
    constants = source.split('namespace N {', 1)[1].split('}', 1)[0]
    hashes = {name: int(h, 16) for name, h in re.findall(
        r'(\w+) = 0x([A-Fa-f0-9]{8})', constants)}
    scripts = sorted((kit / 'extracted_asm').glob('*.asm'))
    if not scripts or not names or not hashes:
        parser.error('missing script listings, SDK table or plugin constants')
    counts = defaultdict(Counter)
    for path in scripts:
        for argc, h in CALL.findall(path.read_bytes()):
            counts[int(h, 16)][int(argc)] += 1
    total = sum(sum(c.values()) for c in counts.values())
    if not total:
        parser.error('no native calls recognized')
    calls = set(direct_calls(source))
    print(f'{len(scripts)} scripts, {total} calls, {len(names)} SDK hashes, {len(calls)} plugin call shapes')
    errors = 0
    for name, argc in sorted(calls):
        h = hashes[name]
        if h not in names:
            print(f'Missing SDK hash for {name}')
            errors += 1
        elif not counts[h]:
            print(f'No script evidence for {names[h]}')
        elif argc != counts[h].most_common(1)[0][0]:
            print(f'{names[h]} uses {argc} slots, script histogram {dict(counts[h])}')
            errors += 1
    return int(errors > 0)


if __name__ == '__main__':
    raise SystemExit(main())
