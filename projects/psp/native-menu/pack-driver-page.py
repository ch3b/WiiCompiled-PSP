"""Cook the supplied single-player character-select panes for PSP GU."""
import argparse
import math
from pathlib import Path
import runpy
import struct

_q = runpy.run_path(str(Path(__file__).with_name("pack-mode-pages.py")))
extract, messages, compose, controls, raster = (
    _q[name] for name in ("extract", "messages", "compose", "controls", "raster"))
Page = _q["Page"]
WIDTH = 512
VIEW_HEIGHT = 256
ART_HEIGHT = 512
HEADER = 1024
STYLES = ("common_w026_chara_large", "common_w025_chara_middle", "common_w006_chara")
NAME_VARIANTS = (b"CharacterSelectName", b"CharacterSelectName1P2", b"CharacterSelectName2P2",
                 b"CharacterSelectName1P4", b"CharacterSelectName2P4",
                 b"CharacterSelectName3P4", b"CharacterSelectName4P4")


def write_rect(art, source, width, height, x, y):
    if not 0 <= x <= WIDTH - width or not 0 <= y <= ART_HEIGHT - height:
        raise ValueError("character art exceeds the GU texture")
    for row in range(height):
        offset = (y + row) * WIDTH + x
        art[offset:offset + width] = source[row * width:(row + 1) * width]


def paint_frame(page, single, path, transform, focused):
    inner, = page.layout(single, path, transform, (b"black_base",))
    bounds, uv, _, _, texture, wrap, _ = inner
    # ResetButtonColours / SetButtonColours, player one. The live color is
    # the average of the first two GetHudSlotIdColor vectors.
    tev = (200, 200, 200, 240) * 2 if focused else (255,) * 8
    vertex = (232, 212, 0, 96) if focused else (20, 20, 20, 255)
    layers = [(bounds, uv, tev, vertex * 4, texture, wrap, 128 / 255)]
    for layer in page.layout(single, path, transform, (b"shadow", b"fuchi_black", b"fuchi_pattern")):
        layers.extend(_q["rim"](layer, bounds))
    return layers


def frames(page, single, art, geometry):
    scale = page.control_scale[0]
    for col, style in enumerate(STYLES):
        path = f"button/blyt/{style}.brlyt"
        for focused in (False, True):
            transform = _q["button_visual"](single, path, style, (0, 0, scale, 1), focused)[0]
            layers = paint_frame(page, single, path, transform, focused)
            left = min(layer[0][0] for layer in layers)
            top = max(layer[0][1] for layer in layers)
            right = max(layer[0][0] + layer[0][2] for layer in layers)
            bottom = min(layer[0][1] - layer[0][3] for layer in layers)
            _, _, w, h = page.pixels((0, 0, right - left, top - bottom), 480, 272)
            width, height = math.ceil(w), math.ceil(h)
            if width > 160 or height > 48:
                raise ValueError("character frame exceeds its atlas tile")
            picture = raster(layers, (left, top, right - left, top - bottom), width, height)
            write_rect(art, picture, width, height, col * 160, 256 + 48 * focused)
            x, y, _, _ = page.pixels((left, top, 0, 0), 480, 272)
            geometry.extend((x - 240, y - 136, width, height))
            head, = page.layout(single, path, transform, (b"chara",))
            x, y, width, height = page.pixels(head[0], 480, 272)
            geometry.extend((x - 240, y - 136, width, height))


def centers(page, single, geometry):
    path = "control/ctrl/CharacterSelectNULL.brctr"
    base = page.on_canvas(next(controls(single[path], (b"CharacterSelectNULL", b"CharacterSelectNULLCenter"))))
    base = (*base[:2], base[2] * page.control_scale[0], base[3])
    order = ((0, 1, 2, 3), (0, 1, 4, 2, 3, 5), (0, 1, 4, 6, 2, 3, 5, 7))
    for count, positions in enumerate(order, 2):
        points = []
        for group in range(3):
            path = f"button/ctrl/CharacterSelect{count}_{group}.brctr"
            variant_count = 6 if count == 3 else 9
            variants = tuple(f"Button{index}".encode() for index in range(variant_count))
            transforms = list(controls(single[path], variants))
            for index in positions:
                x, y, _, _ = page.pixels((*compose(base, transforms[index])[:2], 0, 0), 480, 272)
                points.extend((x, y))
        geometry.extend(points)
        geometry.extend((0, 0) * (24 - len(points) // 2))


def portraits(page, single, art):
    layout = "button/blyt/character_64x64_common.brlyt"
    names = _q["_cup"]["DRIVERS"]
    for index, name in enumerate(names):
        width, height, pixel = _q["_cup"]["texture"](single[f"button/timg/tt_{name}_64x64.tpl"])
        if (width, height) != (64, 64):
            raise ValueError(f"unexpected portrait dimensions for {name}")
        write_rect(art, [pixel(x, y) for y in range(64) for x in range(64)], 64, 64,
                   (index % 8) * 64, (index // 8) * 64)
    question, = page.layout(single, layout, _q["IDENTITY"], (b"cha_26_hatena",))
    pixels = raster((question,), question[0], 64, 64)
    write_rect(art, pixels, 64, 64, 0, 192)


def names(page, single, labels, art, geometry):
    path = "control/blyt/common_w027_chara_name.brlyt"
    position = page.on_canvas(next(controls(single["control/ctrl/CharacterSelectName.brctr"], NAME_VARIANTS)))
    slate = page.layout(single, path, position, (b"black_parts_t", b"line_t"))
    x, y, _, _ = page.pixels((*position[:2], 0, 0), 480, 272)
    left = round(x) - 60
    top = round(y) - 10
    geometry.extend((left, top))
    for index in range(24):
        page.layers = slate
        page.labels = []
        for name in (b"shadow", b"mii_name"):
            page.text(single, path, position, name, labels[9000 + index])
        overlay = raster(page.layers, page.bounds, WIDTH, VIEW_HEIGHT)
        for label in page.labels:
            page.draw_text(overlay, *label)
        tile = [overlay[min(VIEW_HEIGHT - 1, int((top + row + .5) * VIEW_HEIGHT / 272)) * WIDTH +
                        min(WIDTH - 1, int((left + col + .5) * WIDTH / 480))]
                for row in range(20) for col in range(128)]
        write_rect(art, tile, 128, 20, (index % 4) * 128, 392 + (index // 4) * 20)
    page.labels = []


def pack(ui, output, *, read_archive=extract):
    title, title_en, single, single_en, fonts = (
        read_archive(ui / (name + ".szs")) for name in ("Title", "Title_E", "MenuSingle", "MenuSingle_E", "Font"))
    labels = dict(messages(single_en["message/Common.bmg"], keep_scales=True))
    labels.update(messages(single_en["message/Menu.bmg"], keep_scales=True))
    w, h, image, _ = _q["_licence"]["backdrop"](title_en, title)
    page = Page(w, h, image, fonts)
    geometry = []
    art = [0] * (WIDTH * ART_HEIGHT)
    frames(page, single, art, geometry)
    centers(page, single, geometry)
    portraits(page, single, art)
    names(page, single, labels, art, geometry)
    backdrop = page.layout(single, "bg/blyt/bg.brlyt", _q["IDENTITY"], (b"black_parts", b"line0"))
    backdrop.extend(_q["_licence"]["chrome"](title, w, image))
    pixels = raster(backdrop, page.bounds, WIDTH, VIEW_HEIGHT, opaque=True)
    title_pane = _q["first_control"](title, "bg/ctrl/MenuObiTitleText.brctr", b"MenuObiTitleText", page)
    page.text(title, "bg/blyt/obi_top_text.brlyt", title_pane, b"text", labels[3402])
    page.draw_text(pixels, *page.labels[0])
    header = b"WCDRVV01" + struct.pack(f"<{len(geometry)}f", *geometry)
    if len(header) > HEADER:
        raise ValueError("character geometry exceeds its view header")
    with output.open("wb") as stream:
        stream.write(header.ljust(HEADER, b"\0"))
        stream.write(struct.pack(f"<{len(pixels)}H", *pixels))
        stream.write(struct.pack(f"<{len(art)}H", *art))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ui", type=Path, help="supplied Scene/UI directory")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    pack(args.ui, args.output)
