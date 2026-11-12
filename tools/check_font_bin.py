#!/usr/bin/env python3
"""Check a Pebby-Player SD 12x12 font file (PEBBY_SYSTEM/FONT/FONT12.BIN).

The file format is:
    <8sHHI> header (magic "PEBBMP12", width, height, slot count)
    then slot_count * 24-byte glyphs, indexed by Unicode codepoint.

The generator fills every slot that has no glyph with a box placeholder, so a
valid file can still contain boxes.  This tool distinguishes "file is valid"
from "file actually covers these characters".

Examples:
    python tools/check_font_bin.py
    python tools/check_font_bin.py E:/PEBBY_SYSTEM/FONT/FONT12.BIN
    python tools/check_font_bin.py --text "周杰倫 學 團"
    python tools/check_font_bin.py --text-file names.txt
    python tools/check_font_bin.py --compare tools/PEBBY_SYSTEM/FONT/FONT12.BIN
"""

import argparse
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_FONT = ROOT / "tools/PEBBY_SYSTEM/FONT/FONT12.BIN"
MAGIC = b"PEBBMP12"
BITMAP_BYTES = 24
HEADER = struct.Struct("<8sHHI")


def load(path):
    data = path.read_bytes()
    if len(data) < HEADER.size:
        raise ValueError(f"{path}: too short ({len(data)} bytes)")
    magic, width, height, slots = HEADER.unpack_from(data, 0)
    expected = HEADER.size + slots * BITMAP_BYTES
    if magic != MAGIC:
        raise ValueError(f"{path}: bad magic {magic!r}, expected {MAGIC!r}")
    if width != 12 or height != 12:
        raise ValueError(f"{path}: unexpected size {width}x{height}, expected 12x12")
    if slots != 0x10000:
        raise ValueError(f"{path}: unexpected slot count {slots}, expected 65536")
    if len(data) != expected:
        raise ValueError(f"{path}: size {len(data)} != expected {expected}")
    return data, slots


def glyph(data, cp):
    at = HEADER.size + cp * BITMAP_BYTES
    return data[at:at + BITMAP_BYTES]


def sample_placeholder(data, slots):
    # U+FFFD is always written as the placeholder by the generator.
    if slots > 0xFFFD:
        return glyph(data, 0xFFFD)
    return bytes(BITMAP_BYTES)


def is_blank(g):
    return not any(g)


def describe(data, slots, cp):
    if cp < 0 or cp >= slots:
        return "placeholder"
    g = glyph(data, cp)
    if g == sample_placeholder(data, slots):
        return "placeholder"
    if is_blank(g):
        return "blank"
    return "glyph"


def check_text(data, slots, text):
    missing, blank, shown = [], [], []
    for ch in text:
        cp = ord(ch)
        if cp < 0x80 or ch in "\r\n\t":
            continue
        state = describe(data, slots, cp)
        if state == "placeholder":
            missing.append(ch)
        elif state == "blank":
            blank.append(ch)
        else:
            shown.append(ch)
    return missing, blank, shown


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("font", nargs="?", type=Path, default=DEFAULT_FONT,
                        help="font file to inspect (default: tools/PEBBY_SYSTEM/FONT/FONT12.BIN)")
    parser.add_argument("--text", default="", help="text whose characters should be checked")
    parser.add_argument("--text-file", type=Path,
                        help="UTF-8 file whose non-ASCII characters should be checked")
    parser.add_argument("--compare", type=Path,
                        help="another FONT12.BIN to compare coverage against")
    parser.add_argument("--slot", help="dump one codepoint slot, e.g. U+5468 or 周")
    args = parser.parse_args()

    try:
        data, slots = load(args.font)
    except (OSError, ValueError) as exc:
        print(f"ERROR: {exc}")
        return 2

    placeholder = sample_placeholder(data, slots)
    counts = {"glyph": 0, "blank": 0, "placeholder": 0}
    for cp in range(0x80, slots):
        counts[describe(data, slots, cp)] += 1

    print(f"file:        {args.font}")
    print(f"size:        {len(data)} bytes (valid)")
    print(f"header:      {MAGIC.decode()} {HEADER.unpack_from(data, 0)[1]}x"
          f"{HEADER.unpack_from(data, 0)[2]}, {slots} slots")
    print(f"glyphs:      {counts['glyph']} real, {counts['blank']} blank, "
          f"{counts['placeholder']} placeholder boxes")
    print(f"placeholder: {placeholder.hex()}")

    if args.slot:
        value = args.slot.strip()
        cp = int(value[2:], 16) if value.lower().startswith("u+") else ord(value)
        print(f"slot U+{cp:04X}: {describe(data, slots, cp)} {glyph(data, cp).hex()}")

    text = args.text
    if args.text_file:
        text += args.text_file.read_text(encoding="utf-8-sig")
    if text:
        missing, blank, shown = check_text(data, slots, text)
        print(f"text:        {len(shown)} covered, {len(blank)} blank, "
              f"{len(missing)} missing")
        if missing:
            print("missing:     " + "".join(dict.fromkeys(missing)))
        if blank:
            print("blank:       " + "".join(dict.fromkeys(blank)))

    if args.compare:
        try:
            other, other_slots = load(args.compare)
        except (OSError, ValueError) as exc:
            print(f"ERROR: compare: {exc}")
            return 2
        limit = min(slots, other_slots)
        only_here, only_other = [], []
        for cp in range(0x80, limit):
            here = describe(data, slots, cp) != "placeholder"
            there = describe(other, other_slots, cp) != "placeholder"
            if here and not there:
                only_here.append(chr(cp))
            elif there and not here:
                only_other.append(chr(cp))
        print(f"compare:     {args.compare}")
        print(f"  only in first:  {len(only_here)}")
        print(f"  only in second: {len(only_other)}")
        if len(only_here) <= 40 and only_here:
            print("  first-only:  " + "".join(only_here))
        if len(only_other) <= 40 and only_other:
            print("  second-only: " + "".join(only_other))

    return 0


if __name__ == "__main__":
    sys.exit(main())
