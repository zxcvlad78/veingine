#!/usr/bin/env python3
"""Regenerate the Unicode 15.1 grapheme property table and test fixture.
Usage: python3 generate_grapheme_data.py /path/to/ucd
"""
import hashlib
from pathlib import Path
import shutil
import sys

INPUTS = {
    "auxiliary/GraphemeBreakProperty.txt": "a7e52eee647e52dc210b8719b4d7037276f4b353810293d69377fc46374cec3f",
    "auxiliary/GraphemeBreakTest.txt": "ed9c5e92fd0911ccbeeb63c97cb19c519ea272ff1112ce843abd991582dd848f",
    "emoji/emoji-data.txt": "d7aef489c8fe4c14f09ea5695200277c6b93ac82ac60845cdd2161b0d6835cc1",
    "DerivedCoreProperties.txt": "f55d0db69123431a7317868725b1fcbf1eab6b265d756d1bd7f0f6d9f9ee108b",
}
GCB = ("Other", "CR", "LF", "Control", "Extend", "ZWJ", "Regional_Indicator",
       "Prepend", "SpacingMark", "L", "V", "T", "LV", "LVT")
INCB = ("None", "Consonant", "Extend", "Linker")


def records(path):
    for line in path.read_text(encoding="utf-8").splitlines():
        content = line.partition("#")[0].strip()
        if not content:
            continue
        span, *props = [x.strip() for x in content.split(";")]
        lo, _, hi = span.partition("..")
        yield int(lo, 16), int(hi or lo, 16), props


def main():
    source = Path(sys.argv[1])
    module = Path(__file__).resolve().parents[1]
    for name, digest in INPUTS.items():
        if hashlib.sha256((source / name).read_bytes()).hexdigest() != digest:
            raise ValueError(f"Unexpected Unicode 15.1 input: {name}")
    table = bytearray(0x110000)
    for lo, hi, props in records(source / "auxiliary/GraphemeBreakProperty.txt"):
        value = GCB.index(props[0])
        table[lo:hi + 1] = bytes([value]) * (hi - lo + 1)
    for lo, hi, props in records(source / "DerivedCoreProperties.txt"):
        if props[0] == "InCB":
            for cp in range(lo, hi + 1):
                table[cp] |= INCB.index(props[1]) << 4
    for lo, hi, props in records(source / "emoji/emoji-data.txt"):
        if props[0] == "Extended_Pictographic":
            for cp in range(lo, hi + 1):
                table[cp] |= 0x40
    out = module / "include/veingine/algorithm/detail/grapheme_data.hpp"
    with out.open("w", encoding="utf-8", newline="\n") as f:
        f.write("#pragma once\n#include <stdint.h>\n")
        f.write("// Generated, modified representation of Unicode 15.1 UCD.\n")
        f.write("// Copyright © 2023 Unicode, Inc. All rights reserved.\n")
        f.write("// See grapheme_unicode_license.txt (distributed with this header).\n")
        f.write("// Regenerate with scripts/generate_grapheme_data.py.\n")
        f.write("namespace veingine::algorithm::detail {\n")
        f.write("enum class GraphemeBreak : uint8_t { " + ", ".join(GCB) + " };\n")
        f.write("enum class IndicBreak : uint8_t { " + ", ".join(INCB) + " };\n")
        f.write("struct GraphemeRange { uint32_t first, last; uint8_t properties; };\n")
        f.write("inline constexpr GraphemeRange grapheme_ranges[] = {\n")
        start = 0
        for cp in range(1, len(table) + 1):
            if cp == len(table) or table[cp] != table[start]:
                if table[start]:
                    f.write(f"    {{0x{start:06x}, 0x{cp-1:06x}, 0x{table[start]:02x}}},\n")
                start = cp
        f.write("};\n}\n")
    shutil.copyfile(source / "auxiliary/GraphemeBreakTest.txt",
                    module / "tests/data/GraphemeBreakTest-15.1.0.txt")


if __name__ == "__main__":
    main()
