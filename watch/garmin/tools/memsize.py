#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Static memory of a Connect IQ app (.prg): the sections a watch loads into
app memory (code, data, class table, exceptions), against a budget.

The watch keeps these for as long as the app runs, and the heap (menus, the
match state, Bluetooth) shares the rest of the app's memory: about 91 KB on
the Instinct 2, the tightest model. Measure a release build (-r, as the store
package is), since debug builds carry kilobytes of extra data:

    monkeyc -d instinct2 -r -f monkey.jungle -o bin/size.prg -y <developer_key> -l 2
    python3 tools/memsize.py bin/size.prg            # budget: BUDGET below
    python3 tools/memsize.py bin/size.prg --budget 0 # print only

Exit code 1 when over the budget. No simulator needed.
"""
import argparse
import struct
import sys

BUDGET = 63_000  # bytes, Instinct 2 release build (1.8.1: 58,655; 1.10.0 with the sea screen: 62,446; 1.10.1: 61,421; 1.10.2: 61,763)

LOADED = {
    0xC0DEBABE: "code",
    0xDA7ABABE: "data",
    0xC1A557B1: "class table",
    0x0ECE7105: "exceptions",
}


def sections(data: bytes) -> dict:
    """Section magic -> length; a .prg is a list of (magic, length, body)."""
    found, at = {}, 0
    while at + 8 <= len(data):
        magic, length = struct.unpack(">II", data[at:at + 8])
        found[magic] = length
        at += 8 + length
        if magic == 0:  # end marker
            break
    return found


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("prg")
    ap.add_argument("--budget", type=int, default=BUDGET, help="bytes; 0 = no check")
    args = ap.parse_args()
    with open(args.prg, "rb") as f:
        found = sections(f.read())
    if 0xC0DEBABE not in found:
        print(f"{args.prg}: no code section, not a .prg?", file=sys.stderr)
        return 2
    total = 0
    for magic, name in LOADED.items():
        size = found.get(magic, 0)
        total += size
        print(f"{name:12} {size:7,d} B")
    print(f"{'total':12} {total:7,d} B")
    if 0xD0000D1E in found or any(m not in LOADED and n > 20_000 for m, n in found.items()):
        print("note: debug information present; measure a release build (-r)")
    if args.budget and total > args.budget:
        print(f"OVER BUDGET by {total - args.budget:,d} B (budget {args.budget:,d} B)", file=sys.stderr)
        return 1
    if args.budget:
        print(f"within budget ({args.budget - total:,d} B to spare of {args.budget:,d} B)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
