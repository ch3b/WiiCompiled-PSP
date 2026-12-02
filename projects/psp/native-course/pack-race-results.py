"""Cook the authored Grand Prix rows beside the pause atlas."""

import runpy
import struct
from pathlib import Path


WIDTH, HEIGHT = 512, 256
PORTRAIT_SIZE = 24


def cook(common, localized, support, text_image, read_positions):
    layout = common["result/blyt/position_12players.brlyt"]
    chunks = list(support["sections"](layout, *struct.unpack_from(">HH", layout, 12)))
    panes = {bytes(pane[4:20]).split(b"\0", 1)[0]: pane for tag, pane in chunks
             if tag in (b"txt1", b"pan1", b"pic1")}
    ranking = read_positions(common["result/ctrl/ResultGP.brctr"])
    rows = [136 - ranking[f"rank{n}"][2] * 272 / 480 for n in range(1, 13)]

    # Pane origins place captions at the left edge, center, or right edge.
    def caption(name):
        pane = panes[name]
        x, y = struct.unpack_from(">2f", pane, 28)
        w, h = struct.unpack_from(">2f", pane, 92)
        align = (pane[1] % 3) * .5
        return (240 + x * 480 / 640, -y * 272 / 480,
                w * 480 / (640 * 16), h * 272 / (480 * 16), align)

    icon = panes[b"chara_icon"]
    x, y = struct.unpack_from(">2f", panes[b"chara_icon_null"], 28)
    dx, dy = struct.unpack_from(">2f", icon, 28)
    sx, sy, w, h = struct.unpack_from(">4f", icon, 52)
    portrait = (240 + (x + dx) * 480 / 640, -(y + dy) * 272 / 480,
                sx * w * 480 / 640, sy * h * 272 / 480)
    columns = [caption(name) for name in
               (b"position", b"player_name", b"get_point", b"total_score", b"total_point")]

    messages = dict(support["messages"](localized["message/Race.bmg"]))
    drivers = dict(support["messages"](localized["message/Common.bmg"]))
    source = runpy.run_path(str(Path(__file__).with_name("pack-race-hud.py")))
    names = source["DRIVER_PORTRAITS"]
    regions = []
    atlas = bytearray(WIDTH * HEIGHT * 2)
    x = y = 1
    row_height = 0

    def stamp(w, h, texel):
        nonlocal x, y, row_height
        if x + w >= WIDTH:
            x, y, row_height = 1, y + row_height + 1, 0
        if y + h >= HEIGHT:
            raise ValueError("Grand Prix results atlas overflow")
        regions.append(struct.pack("<4H", x, y, w, h))
        for v in range(h):
            for u in range(w):
                struct.pack_into("<H", atlas, 2 * ((y + v) * WIDTH + x + u), texel(u, v))
        x += w + 1
        row_height = max(row_height, h)

    for name in names:
        result_name = "funky" if name == "fuky" else name
        w, h, read = support["texture"](common[f"result/timg/tt_{result_name}_64x64.tpl"])
        stamp(PORTRAIT_SIZE, PORTRAIT_SIZE,
              lambda u, v: read(u * w // PORTRAIT_SIZE, v * h // PORTRAIT_SIZE))

    titles = [drivers[9000 + i] for i in range(len(names))]
    titles += [messages[1301 + i] for i in range(12)]
    titles += [str(i) for i in range(10)] + ["+", messages[1325], messages[1326]]
    for title in titles:
        image = text_image(title)
        stamp(*image.size, lambda u, v: (image.getpixel((u, v)) >> 4) << 12 | 0xfff)

    return (b"WCGPRSL1" + struct.pack("<12f", *rows) + struct.pack("<4f", *portrait) +
            b"".join(struct.pack("<5f", *column) for column in columns) + b"".join(regions) + atlas)
