#!/usr/bin/env python3
"""检查或生成 Pebby 的 12×12 SD 点阵字库。

不加参数时检查脚本旁边的 FONT12.BIN，不修改文件。
check    可指定字库、检查一段文字的缺字，或比较两份字库。
generate 从 TTF/OTF/TTC 或 WeGui C 字库生成 FONT12.NEW.BIN。
生成时可用 --output 指定输出文件，避免误覆盖正在使用的字库。
--base-output 导出的片内字模每字 18 字节，SD 字库仍为每字 24 字节。

从字体文件生成时需要 Pillow、fonttools 和原字体许可。
用 --source 读取 WeGui C 字库时只需要 Python 标准库。
"""

import argparse
import hashlib
import re
import struct
import sys
import unicodedata
from collections import Counter
from pathlib import Path

FONT_DIR = Path(__file__).resolve().parent
DEFAULT_FONT = FONT_DIR / "FONT12.BIN"
NEW_FONT = FONT_DIR / "FONT12.NEW.BIN"
MAGIC = b"PEBBMP12"
WIDTH = HEIGHT = 12
BITMAP_BYTES = 24
BASE_BYTES = 18
SLOT_COUNT = 0x10000
HEADER = struct.Struct("<8sHHI")
TOKEN = re.compile(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*[\s\S]*?\*/')


def load_font(path):
    data = path.read_bytes()
    if len(data) < HEADER.size:
        raise ValueError(f"{path}: too short ({len(data)} bytes)")
    magic, width, height, slots = HEADER.unpack_from(data, 0)
    expected = HEADER.size + slots * BITMAP_BYTES
    if magic != MAGIC:
        raise ValueError(f"{path}: bad magic {magic!r}, expected {MAGIC!r}")
    if width != WIDTH or height != HEIGHT:
        raise ValueError(f"{path}: unexpected size {width}x{height}, expected 12x12")
    if slots != SLOT_COUNT:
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


def add_check_arguments(parser):
    parser.add_argument("font", nargs="?", type=Path, default=DEFAULT_FONT,
                        help=f"font file to inspect (default: {DEFAULT_FONT.name})")
    parser.add_argument("--text", default="", help="text whose characters should be checked")
    parser.add_argument("--text-file", type=Path,
                        help="UTF-8 file whose non-ASCII characters should be checked")
    parser.add_argument("--compare", type=Path,
                        help="another FONT12.BIN to compare coverage against")
    parser.add_argument("--slot", help="dump one codepoint slot, e.g. U+5468 or 周")


def check_font(args):
    data, slots = load_font(args.font)

    placeholder = sample_placeholder(data, slots)
    counts = Counter(describe(data, slots, cp) for cp in range(0x80, slots))

    print(f"file:        {args.font}")
    print(f"size:        {len(data)} bytes (valid)")
    print(f"header:      {MAGIC.decode()} {WIDTH}x{HEIGHT}, {slots} slots")
    print(f"glyphs:      {counts['glyph']} real, {counts['blank']} blank, "
          f"{counts['placeholder']} placeholder boxes")
    print(f"placeholder: {placeholder.hex()}")

    if args.slot:
        value = args.slot.strip()
        if value.lower().startswith("u+"):
            cp = int(value[2:], 16)
        elif len(value) == 1:
            cp = ord(value)
        else:
            raise ValueError("--slot expects one character or a codepoint like U+5468")
        if not 0 <= cp <= 0x10FFFF:
            raise ValueError("--slot is outside the Unicode range")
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
        other, other_slots = load_font(args.compare)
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


def fixed_characters():
    """Collect literals, excluding comments, logs outside UI, and font arrays."""
    root = next((p for p in FONT_DIR.parents if (p / "application/app_config.h").is_file()), None)
    if root is None:
        raise ValueError("--base-output requires a copy of the script inside the Pebby-Player repository")
    sources = list((root / "application/app_ui").glob("*.[ch]"))
    sources += list((root / "application/app_settings").glob("*.[ch]"))
    sources += list((root / "framework/middleware/WeGui_RGB/Lcd_WeGui").glob("*.[ch]"))
    chars = set()
    for source in sorted(sources):
        for match in TOKEN.finditer(source.read_text(encoding="utf-8-sig")):
            literal = match.group()
            if literal.startswith('"'):
                chars.update(ord(c) for c in literal[1:-1] if ord(c) >= 0x80)
    return sorted(chars)


def bitmap(font, codepoint, threshold):
    from PIL import Image, ImageDraw

    text = chr(codepoint)
    left, top, right, bottom = font.getbbox(text)
    width, height = max(1, right - left), max(1, bottom - top)
    image = Image.new("L", (width, height))
    draw = ImageDraw.Draw(image)
    draw.fontmode = "1"  # FreeType monochrome hinting preserves small CJK strokes.
    draw.text((-left, -top), text, font=font, fill=255)
    if width > WIDTH or height > HEIGHT:
        image.thumbnail((WIDTH, HEIGHT), Image.Resampling.LANCZOS)
    canvas = Image.new("L", (WIDTH, HEIGHT))
    canvas.paste(image, ((WIDTH - image.width) // 2, (HEIGHT - image.height) // 2))
    pixels = canvas.load()
    packed = bytearray(BITMAP_BYTES)
    for y in range(HEIGHT):
        for x in range(WIDTH):
            if pixels[x, y] >= threshold:
                packed[(y // 8) * WIDTH + x] |= 1 << (y % 8)
    return bytes(packed)


def pack_base_glyph(pixels):
    """Keep rows 0..7 and pack adjacent columns of rows 8..11, low nibble first."""
    if len(pixels) != BITMAP_BYTES or any(b > 15 for b in pixels[WIDTH:]):
        raise ValueError("Invalid 12x12 bitmap or nonzero padding")
    return pixels[:WIDTH] + bytes(pixels[i] | (pixels[i+1] << 4)
                                  for i in range(WIDTH, BITMAP_BYTES, 2))


def unpack_base_glyph(pixels):
    return pixels[:WIDTH] + bytes(n for b in pixels[WIDTH:] for n in (b & 15, b >> 4))


def write_base(destination, codes, glyphs, family, copyright_text):
    # The existing MCU font index uses nonzero high bytes and a string sentinel.
    if any(c < 0x100 or c > 0xFFFF for c in codes):
        raise ValueError("Fixed UI text lies outside the MCU two-byte index range")
    index = b"".join(struct.pack(">H", c) for c in codes)
    data = b"".join(pack_base_glyph(glyphs[c]) for c in codes)

    def field(name, content, row_size):
        # Keep the WeGui format readable by source_glyphs(), one bitmap per line.
        rows = ["".join(f"\\x{x:02X}" for x in content[i:i+row_size])
                for i in range(0, len(content), row_size)]
        prefix = f'    .store_par.IN_MCU_INDEX_par.{name} = (unsigned char*)"'
        return "\\\n".join([prefix, *rows]) + '",'

    output = ["/* Generated by SD字库工具.py; do not edit glyph data by hand.",
              f" * Source: {family}; {copyright_text.replace('*/', '')}", " */", "",
              "fonts_utf8_t mcu_fonts_utf8_songti_12X12 = {",
              "    .width = 12,", "    .high = 12,", "    .scape = 1,",
              "    .store_type = UTF8_IN_MCU_INDEX,",
              f"    .store_par.IN_MCU_INDEX_par.byte_size = {BASE_BYTES},",
              "    .store_par.IN_MCU_INDEX_par.index_size = 2,",
              field("unicode_index", index, 24),
              field("font", data, BASE_BYTES), "};", ""]
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_text("\n".join(output), encoding="utf-8")


def source_glyphs(source):
    """Read the largest 12x12 indexed Songti resource from WeGui Tool C output."""
    resources = []
    content = source.read_text(encoding="utf-8-sig")
    for match in re.finditer(r"fonts_utf8_t\s+mcu_fonts_utf8_songti_12X12\s*=[\s\S]*?};", content):
        block = match.group()
        size = re.search(r"\.byte_size\s*=\s*(\d+)\b", block)
        if not size or int(size[1]) not in (BASE_BYTES, BITMAP_BYTES) or not all(
                re.search(pattern, block) for pattern in (r"\.width\s*=\s*12\b", r"\.high\s*=\s*12\b")):
            continue
        stride = int(size[1])
        def field(name):
            value = re.search(r"IN_MCU_INDEX_par\." + name +
                              r'\s*=\s*\(unsigned char\*\)"([\s\S]*?)"', block)
            if value is None:
                raise ValueError("Cannot read indexed font field: " + name)
            return bytes.fromhex("".join(re.findall(r"\\x([0-9a-fA-F]{2})", value[1])))
        index, pixels = field("unicode_index"), field("font")
        if len(index) % 2 or len(pixels) != len(index) // 2 * stride:
            raise ValueError("Font index and bitmap lengths do not match")
        codes = [int.from_bytes(index[i:i+2], "big") for i in range(0, len(index), 2)]
        if len(set(codes)) != len(codes):
            raise ValueError("Duplicate font index")
        # WeGui Tool may include CR/LF when a copied list has a trailing newline.
        glyphs = {}
        for i, code in enumerate(codes):
            if code >= 0x100:
                raw = pixels[i*stride:(i+1)*stride]
                glyphs[code] = unpack_base_glyph(raw) if stride == BASE_BYTES else raw
        resources.append(glyphs)
    if not resources:
        raise ValueError("No indexed 12x12 Songti resource in " + str(source))
    return max(resources, key=len)


def add_generate_arguments(parser):
    inputs = parser.add_mutually_exclusive_group(required=True)
    inputs.add_argument("--font", type=Path, help="Input TTF/OTF/TTC")
    inputs.add_argument("--source", type=Path, help="WeGui Tool indexed 12x12 C resource")
    parser.add_argument("--font-index", type=int, default=0)
    parser.add_argument("--license", type=Path, help="Original font license text; required for --font binary output")
    parser.add_argument("--weight", type=float, default=400, help="Variable-font weight")
    parser.add_argument("--threshold", type=int, default=128)
    parser.add_argument("--output", type=Path, help=f"Binary output (default: {NEW_FONT.name})")
    parser.add_argument("--base-output", type=Path, help="Optional standalone subset C source for manual import into lcd_res.c")
    parser.add_argument("--merge-from", type=Path, help="Preserve real glyphs from an existing compatible FONT12.BIN")


def generate_font(args):
    if not 1 <= args.threshold <= 255:
        raise ValueError("threshold must be 1..255")
    output = args.output or (NEW_FONT if args.font or not args.base_output else None)
    if output and args.font and not args.license:
        raise ValueError("--font binary output requires --license")
    license_text = args.license.read_text(encoding="utf-8-sig") if args.license else ""
    if args.source:
        glyphs = source_glyphs(args.source)
        family, copyright_text = str(args.source), "original WeGui Tool dot matrices"
    else:
        from PIL import ImageFont
        from fontTools.ttLib import TTFont

        tt = TTFont(args.font, fontNumber=args.font_index)
        cmap = tt.getBestCmap()
        codes = sorted(c for c in cmap if 0x80 <= c < SLOT_COUNT
                       and unicodedata.category(chr(c)) not in ("Cc", "Cf", "Cs"))
        family = tt["name"].getDebugName(1) or args.font.name
        copyright_text = (tt["name"].getDebugName(0) or "").replace("\n", " ")
        font = ImageFont.truetype(str(args.font), 12, index=args.font_index)
        if "fvar" in tt:
            axes = [max(a.minValue, min(a.maxValue, args.weight)) if a.axisTag == "wght"
                    else a.defaultValue for a in tt["fvar"].axes]
            font.set_variation_by_axes(axes)
        glyphs = {c: bitmap(font, c, args.threshold) for c in codes}
    if args.merge_from:
        old, slots = load_font(args.merge_from)
        replacement = sample_placeholder(old, slots)
        preserved = 0
        for code in range(0x80, SLOT_COUNT):
            pixels = glyph(old, code)
            if pixels != replacement and any(pixels):
                glyphs[code] = pixels
                preserved += 1
        print(f"Preserved: {preserved} existing dot-matrix glyphs")
    fixed = fixed_characters() if args.base_output else []
    missing = [c for c in fixed if c not in glyphs]
    if missing:
        raise ValueError("Font misses fixed UI characters: " + "".join(map(chr, missing)))
    source_path = args.source or args.font
    source_hash = hashlib.sha256(source_path.read_bytes()).hexdigest()
    print(f"Font: {family}; input SHA256={source_hash}")
    if args.base_output:
        write_base(args.base_output, fixed, glyphs, family, copyright_text)
        print(f"Flash: {len(fixed)} glyphs, {len(fixed)*(BASE_BYTES+2)+2} data bytes")
    if not output:
        return
    placeholder = bytearray(BITMAP_BYTES)
    for x in range(1, 11):
        placeholder[x], placeholder[12 + x] = 0x02, 0x04
    placeholder[1] = placeholder[10] = 0xFE
    placeholder[13] = placeholder[22] = 0x07
    # Each missing slot contains a box; valid blank glyphs remain blank.
    glyphs[0xFFFD] = bytes(placeholder)
    payload = bytearray(placeholder * SLOT_COUNT)
    for codepoint, pixels in glyphs.items():
        at = codepoint * BITMAP_BYTES
        payload[at:at + BITMAP_BYTES] = pixels
    header = HEADER.pack(MAGIC, WIDTH, HEIGHT, SLOT_COUNT)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(header + payload)
    if args.font:
        if copyright_text not in license_text:
            license_text = copyright_text + "\n\n" + license_text
        output.with_suffix(".LICENSE.txt").write_text(license_text, encoding="utf-8")
    print(f"File: {len(glyphs)} BMP glyphs, {SLOT_COUNT} fixed slots, {len(header)+len(payload)} bytes")
    print(f"Output: {output}")
    for sample in ("陶喆", "张靓颖", "陈绮贞", "陳奕迅", "周杰倫", "𠮷", "龘靐齉"):
        absent = [f"U+{ord(c):X}" for c in sample if ord(c) not in glyphs]
        print(f"  {ascii(sample)}: {'missing '+','.join(absent) if absent else 'OK'}")

def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    modes = parser.add_subparsers(dest="mode", required=True)

    check = modes.add_parser("check", help="检查字库格式和字符覆盖")
    add_check_arguments(check)
    check.set_defaults(run=check_font)

    generate = modes.add_parser("generate", help="生成 SD 点阵字库")
    add_generate_arguments(generate)
    generate.set_defaults(run=generate_font)

    args = parser.parse_args(sys.argv[1:] or ["check"])
    try:
        return args.run(args)
    except (OSError, ValueError, ImportError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
