"""Convert the supplied shared IA4 BRFNT to read-only PSP glyph data."""
import argparse
from pathlib import Path
import runpy
import struct

_here = Path(__file__).parent
extract = runpy.run_path(str(_here / "pack-cup-page.py"))["extract"]
_source = runpy.run_path(str(_here / "wii-ui-source.py"))
chunks, texel = (_source[name] for name in ("chunks", "texel"))
HEADER = struct.Struct("<8sHHIII40x")
METRIC = struct.Struct("<bBBxI")
ENTRY = struct.Struct("<HH")


def lookup_table(blocks):
    lookup = {}
    for tag, block in blocks:
        if tag != b"CMAP":
            continue
        first, last, method = struct.unpack_from(">3H", block)
        count = last - first + 1
        if method == 0:
            start, = struct.unpack_from(">H", block, 12)
            entries = ((first + i, start + i) for i in range(count))
        elif method == 1:
            entries = enumerate(struct.unpack_from(f">{count}H", block, 12), first)
        elif method == 2:
            count, = struct.unpack_from(">H", block, 12)
            entries = struct.iter_unpack(">HH", block[14:14 + count * 4])
        else:
            raise ValueError(f"unsupported BRFNT CMAP method {method}")
        for code, glyph in entries:
            if glyph != 0xffff:
                lookup[code] = glyph
    return lookup


def pack(font, output):
    blocks = chunks(font)
    resources = dict(blocks)
    width, height, _, _, sheet_size, sheets, fmt, cols, rows, sheet_w, _, start = struct.unpack_from(
        ">4BI6HI", resources[b"TGLP"])
    fallback, = struct.unpack_from(">H", resources[b"FINF"], 2)
    metrics = resources[b"CWDH"]
    first, last, next_range = struct.unpack_from(">HHI", metrics)
    lookup = lookup_table(blocks)
    if (fmt != 2 or first or next_range or fallback > last or
            any(glyph > last for glyph in lookup.values())):
        raise ValueError("expected the shared single-range IA4 BRFNT")
    table = bytearray()
    pixels = bytearray()
    data_at = HEADER.size + (last + 1) * METRIC.size + len(lookup) * ENTRY.size
    for index in range(last + 1):
        left, span, advance = struct.unpack_from(">bBB", metrics, 8 + index * 3)
        sheet, cell = divmod(index, cols * rows)
        if span > width or sheet >= sheets:
            raise ValueError(f"invalid BRFNT glyph {index}")
        table.extend(METRIC.pack(left, span, advance, data_at + len(pixels)))
        x, y = (width + 1) * (cell % cols) + 1, (height + 1) * (cell // cols) + 1
        base = start + sheet * sheet_size
        for row in range(height):
            for col in range(span):
                pixels.append(font[texel(font, base, sheet_w, x + col, y + row, 8, 4, 1)])
    with output.open("wb") as stream:
        stream.write(HEADER.pack(b"WCUIFT01", width, height, last + 1, len(lookup), fallback))
        stream.write(table)
        for code, glyph in sorted(lookup.items()):
            stream.write(ENTRY.pack(code, glyph))
        stream.write(pixels)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("font_archive", type=Path, help="supplied Scene/UI/Font.szs")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    pack(extract(args.font_archive)["kart_kanji_font.brfnt"], args.output)
