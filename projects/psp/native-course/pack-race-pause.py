"""Cook the Grand Prix pause and results messages into a PSP atlas."""

import argparse
from array import array
from pathlib import Path
import runpy
import struct

from PIL import Image

SIZE = 256
BUTTON_WIDTH, BUTTON_HEIGHT = 250, 40
CHOICES = ("ButtonContinue", "ButtonQuit")
PSP_LABELS = (
    "Paused",
    "Quit race and return to Licence?",
    "Race Results",
    "Cross selects   Circle resumes",
    "Cross selects   Circle cancels",
    "Cross or Circle",
)


def read_buttons(ctrl):
    table, strings = struct.unpack_from(">HH", ctrl, 14)
    length, count, messages, message_count, _ = struct.unpack_from(">5H", ctrl, table)
    if ctrl[:4] != b"bctr" or count != message_count:
        raise ValueError("unexpected Grand Prix pause button table")
    records = {}
    for i in range(count):
        at = table + length + i * 60
        name_at = strings + struct.unpack_from(">H", ctrl, at)[0]
        name = bytes(ctrl[name_at:]).split(b"\0", 1)[0].decode("ascii")
        _, x, y = struct.unpack_from(">3f", ctrl, at + 8)
        mid = struct.unpack_from(">I", ctrl, table + messages + i * 8 + 4)[0]
        records[name] = (mid, 240 + x * 480 / 608, 136 - y * 272 / 456)
    buttons = [records[name] for name in CHOICES]
    if [b[2] for b in buttons] != sorted(b[2] for b in buttons):
        raise ValueError("unexpected Grand Prix pause order")
    return buttons


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("common", type=Path)
    parser.add_argument("localized", type=Path)
    parser.add_argument("font", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    support = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                                  "native-menu" / "pack-cup-page.py"))
    extract = support["extract"]
    common, localized = extract(args.common), extract(args.localized)
    buttons = read_buttons(common["button/ctrl/PauseMenuGrandPrix.brctr"])
    messages = dict(support["messages"](localized["message/Race.bmg"]))
    font = extract(args.font)["kart_kanji_font.brfnt"]
    font_pixels = array("H", [0]) * (512 * 128)
    widths = support["add_font"](font, font_pixels)

    def text_image(text):
        image = Image.new("L", (sum(widths[ord(c) - 32] for c in text) + 4, 16))
        pen = 1
        for c in text:
            i = ord(c) - 32
            u, v = (i % 32) * 16, (i // 32) * 16
            for y in range(16):
                for x in range(min(16, image.width - pen)):
                    alpha = (font_pixels[(v + y) * 512 + u + x] >> 12) * 17
                    if alpha > image.getpixel((pen + x, y)):
                        image.putpixel((pen + x, y), alpha)
            pen += widths[i]
        return image

    atlas = bytearray(SIZE * SIZE * 2)
    struct.pack_into("<H", atlas, 0, 0xffff)
    regions = bytearray()
    tile_w, tile_h, tile = support["texture"](
        common["button/timg/tt_pattern_chek_bokashi_32x32.tpl"]
    )
    layout = common["button/blyt/common_w004_menu.brlyt"]
    start, count = struct.unpack_from(">HH", layout, 12)
    panes = {bytes(b[4:20]).split(b"\0", 1)[0]: b for kind, b in
             support["sections"](layout, start, count) if kind == b"pic1"}
    width, height = struct.unpack_from(">2f", panes[b"fuchi_black"], 60)
    dimensions = (width * 480 / 608, height * 272 / 456)

    def stamp(x, y, w, h, read):
        if x + w > SIZE or y + h > SIZE:
            raise ValueError("pause art does not fit the atlas")
        regions.extend(struct.pack("<4H", x, y, w, h))
        for v in range(h):
            for u in range(w):
                struct.pack_into("<H", atlas, 2 * ((y + v) * SIZE + x + u), read(u, v))

    for focused in (False, True):
        def panel(u, v):
            if u < 2 or u >= BUTTON_WIDTH - 2 or v < 2 or v >= BUTTON_HEIGHT - 4:
                return 0xd000 if v < BUTTON_HEIGHT - 1 else 0x7000
            pattern = tile((u * 2) % tile_w, (v * 2) % tile_h)
            brightness = min(15, 11 + 4 * focused + ((pattern >> 12) & 15) // 6)
            return 0xf000 | brightness * 0x111
        stamp(2, 2 + int(focused) * (BUTTON_HEIGHT + 2), BUTTON_WIDTH, BUTTON_HEIGHT, panel)

    labels = [messages[mid] for mid, _, _ in buttons]
    labels += messages[1114].splitlines() + [messages[1001], messages[1002]]
    if len(labels) != 7:
        raise ValueError("unexpected quit confirmation layout")
    labels.extend(PSP_LABELS)
    x, y = 1, BUTTON_HEIGHT * 2 + 6
    for message in labels:
        art = text_image(message)
        if x + art.width >= SIZE:
            x, y = 1, y + art.height + 2
        stamp(x, y, art.width, art.height,
              lambda u, v: (art.getpixel((u, v)) >> 4) << 12 | 0xfff)
        x += art.width + 2
    positions = b"".join(struct.pack("<2f", x, y) for _, x, y in buttons)
    args.output.write_bytes(b"WCPAUSE2" + struct.pack("<2f", *dimensions) + positions + regions + atlas)


if __name__ == "__main__":
    main()
