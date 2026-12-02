"""Cook the Grand Prix pause layout and messages into a PSP atlas."""

import argparse
from array import array
import math
from pathlib import Path
import runpy
import struct

from PIL import Image

SIZE = 256
BUTTON_WIDTH, BUTTON_HEIGHT = 250, 40
PAUSE_CHOICES = ("ButtonContinue", "ButtonQuit")
QUIT_CHOICES = ("ButtonConfirmContinue", "ButtonConfirmQuit")
BUTTON_PANES = (b"color_base", b"shadow", b"fuchi_black", b"fuchi_pattern", b"color_down")


def read_positions(ctrl):
    if ctrl[:4] != b"bctr":
        raise ValueError("expected a race control table")
    table, strings = struct.unpack_from(">HH", ctrl, 14)
    length, count, messages, message_count, _ = struct.unpack_from(">5H", ctrl, table)
    records = {}
    for i in range(count):
        at = table + length + i * 60
        name_at = strings + struct.unpack_from(">H", ctrl, at)[0]
        name = bytes(ctrl[name_at:]).split(b"\0", 1)[0].decode("ascii")
        _, x, y = struct.unpack_from(">3f", ctrl, at + 8)
        mid = struct.unpack_from(">I", ctrl, table + messages + i * 8 + 4)[0] if i < message_count else 0
        records[name] = (mid, x, y)
    return records


def screen_point(x, y):
    return 240 + x * 480 / 608, 136 - y * 272 / 456


def font_scale(text_pane):
    w, h = struct.unpack_from(">2f", text_pane, 92)
    return w * 480 / (608 * 16), h * 272 / (456 * 16)


def named_pane(chunks, name):
    return next(pane for tag, pane in chunks
                if tag in (b"pan1", b"txt1") and bytes(pane[4:20]).split(b"\0", 1)[0] == name)


def selection_opacity(animation, support):
    """Read the stationary color_down alpha for one authored button state."""
    block = dict(support["sections"](animation, *struct.unpack_from(">HH", animation, 12)))[b"pai1"]
    targets, at = struct.unpack_from(">HI", block, 6)
    for i in range(targets):
        target = struct.unpack_from(">I", block, at - 8 + i * 4)[0] - 8
        name, channels = struct.unpack_from(">20sB", block, target)
        if name.rstrip(b"\0") != b"color_down":
            continue
        for j in range(channels):
            info = target + struct.unpack_from(">I", block, target + 24 + j * 4)[0]
            tag, tracks = struct.unpack_from(">4sB", block, info)
            for k in range(tracks):
                track = info + struct.unpack_from(">I", block, info + 8 + k * 4)[0]
                _, ident, mode, count, offset = struct.unpack_from(">BBBxH2xI", block, track)
                if tag == b"RLVC" and ident == 16 and mode == 2 and count == 1:
                    return struct.unpack_from(">3f", block, track + offset)[1] / 255
    raise ValueError("missing stationary pause-button opacity")


def button_images(common, support):
    """Flatten the authored panel's supported stationary material layers for GE sprites."""
    prefix = "button/"
    layout = common[prefix + "blyt/common_w004_menu.brlyt"]
    chunks = list(support["sections"](layout, *struct.unpack_from(">HH", layout, 12)))
    blocks = dict(chunks)
    materials, textures = blocks[b"mat1"], blocks[b"txl1"]
    caption = named_pane(chunks, b"text")
    caption_color = bytes(caption[84:88])
    if caption_color != bytes(caption[88:92]):
        raise ValueError("expected a solid pause caption color")
    layers = []
    for kind, pane in chunks:
        if kind != b"pic1":
            continue
        name = bytes(pane[4:20]).split(b"\0", 1)[0]
        if name not in BUTTON_PANES:
            continue
        x, y, _, rx, ry, rz, sx, sy, w, h = struct.unpack_from(">10f", pane, 28)
        if rx or ry or rz or sx != 1 or sy != 1 or pane[1] not in (4, 7) or pane[86] != 1:
            raise ValueError(f"unsupported pause pane transform: {name!r}")
        if pane[1] == 7:  # Bottom-center origin.
            y += h / 2
        material = struct.unpack_from(">H", pane, 84)[0]
        at = struct.unpack_from(">I", materials, 4 + 4 * material)[0] - 8
        if materials[at + 63] & 15 != 1:
            raise ValueError(f"expected a single pause texture: {name!r}")
        low = struct.unpack_from(">4h", materials, at + 20)
        high = struct.unpack_from(">4h", materials, at + 28)
        image, wrap_x, wrap_y = struct.unpack_from(">HBB", materials, at + 64)
        if wrap_x != 1 or wrap_y != 1:
            raise ValueError(f"expected a repeated pause texture: {name!r}")
        at = struct.unpack_from(">I", textures, 4 + 8 * image)[0] + 4
        filename = bytes(textures[at:]).split(b"\0", 1)[0].decode("ascii")
        tex = support["texture"](common[prefix + "timg/" + filename])
        uv = struct.unpack_from(">8f", pane, 88)
        if uv[0] != uv[4] or uv[2] != uv[6] or uv[1] != uv[3] or uv[5] != uv[7]:
            raise ValueError(f"expected axis-aligned pause UVs: {name!r}")
        layers.append((name, x, y, w, h, pane[2] / 255, tex, low, high, uv))
        if name == b"fuchi_black":
            width, height = w, h
    if tuple(layer[0] for layer in layers) != BUTTON_PANES:
        raise ValueError("unexpected pause button pane order")

    def raster(focused):
        state = "select" if focused else "free"
        down = selection_opacity(common[prefix + f"anim/common_w004_menu_{state}.brlan"], support)
        result = []
        for row in range(BUTTON_HEIGHT):
            py = height * (.5 - (row + .5) / BUTTON_HEIGHT)
            for col in range(BUTTON_WIDTH):
                px = width * ((col + .5) / BUTTON_WIDTH - .5)
                rgb, alpha = (0, 0, 0), 0
                for name, x, y, w, h, opacity, (tw, th, read), low, high, uv in layers:
                    u, v = (px - x) / w + .5, (y - py) / h + .5
                    if not (0 <= u <= 1 and 0 <= v <= 1):
                        continue
                    texel = read(math.floor((uv[0] + u * (uv[2] - uv[0])) * tw) % tw,
                                 math.floor((uv[1] + v * (uv[5] - uv[1])) * th) % th)
                    # The named border and shade layers use the material's TEV color range.
                    channel = tuple((low[c] + (high[c] - low[c]) * ((texel >> (4 * c)) & 15) / 15)
                                    for c in range(4))
                    a = (down if name == b"color_down" else opacity) * channel[3] / 255
                    rgb = tuple(rgb[c] * (1 - a) + channel[c] * a for c in range(3))
                    alpha = alpha * (1 - a) + a
                colors = sum(round(15 * rgb[c] / (255 * alpha)) << (4 * c)
                             for c in range(3)) if alpha else 0
                result.append(colors | round(15 * alpha) << 12)
        return result

    dimensions = width * 480 / 608, height * 272 / 456
    return dimensions, caption_color, font_scale(caption), (raster(False), raster(True))


def question_layout(common, support):
    _, x, y = read_positions(common["game_image/ctrl/RaceMessageWindow.brctr"])["MessageWindow"]
    layout = common["game_image/blyt/race_message_half.brlyt"]
    chunks = list(support["sections"](layout, *struct.unpack_from(">HH", layout, 12)))
    text = named_pane(chunks, b"text")
    for pane in (named_pane(chunks, b"pause_w_fade_n"), named_pane(chunks, b"fukidashi_null"), text):
        tx, ty = struct.unpack_from(">2f", pane, 28)
        x += tx
        y += ty
    return screen_point(x, y), font_scale(text)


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
    pause = read_positions(common["button/ctrl/PauseMenuGrandPrix.brctr"])
    # Pages::QuitConfirmation::GetButtonsBRCTRName and its constructor select
    # AfterMenuEndConfirm and Race.bmg message 1101.
    quit = read_positions(common["button/ctrl/AfterMenuEndConfirm.brctr"])
    buttons = [pause[name] for name in PAUSE_CHOICES] + [quit[name] for name in QUIT_CHOICES]
    if buttons[0][2] <= buttons[1][2] or buttons[2][2] >= buttons[3][2]:
        raise ValueError("unexpected Grand Prix pause or quit order")
    question, question_scale = question_layout(common, support)
    messages = dict(support["messages"](localized["message/Race.bmg"]))
    end_names = ("ButtonNext", "ButtonReplay", "ButtonQuit")
    regular = read_positions(common["button/ctrl/AfterMenuGrandPrix3.brctr"])
    final = read_positions(common["button/ctrl/AfterMenuGrandPrix2.brctr"])
    end_buttons = [regular[name] for name in end_names] + [final[name] for name in end_names[:2]]
    if [mid for mid, _, _ in end_buttons] != [1009, 1012, 1004, 1010, 1012]:
        raise ValueError("unexpected Grand Prix end menu variants")
    end_positions = b"".join(struct.pack("<2f", *screen_point(x, y)) for _, x, y in end_buttons)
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
    dimensions, caption_color, caption_scale, panels = button_images(common, support)

    def stamp(x, y, w, h, read):
        if x + w > SIZE or y + h > SIZE:
            raise ValueError("pause art does not fit the atlas")
        regions.extend(struct.pack("<4H", x, y, w, h))
        for v in range(h):
            for u in range(w):
                struct.pack_into("<H", atlas, 2 * ((y + v) * SIZE + x + u), read(u, v))

    for state, panel in enumerate(panels):
        stamp(2, 2 + state * (BUTTON_HEIGHT + 2), BUTTON_WIDTH, BUTTON_HEIGHT,
              lambda u, v: panel[v * BUTTON_WIDTH + u])

    labels = [messages[buttons[0][0]], messages[buttons[1][0]], messages[1101],
              messages[buttons[2][0]], messages[buttons[3][0]],
              messages[1009], messages[1012], messages[1010]]
    x, y = 1, BUTTON_HEIGHT * 2 + 6
    for message in labels:
        art = text_image(message)
        if x + art.width >= SIZE:
            x, y = 1, y + art.height + 2
        stamp(x, y, art.width, art.height,
              lambda u, v: (art.getpixel((u, v)) >> 4) << 12 | 0xfff)
        x += art.width + 2
    positions = b"".join(struct.pack("<2f", *screen_point(x, y)) for _, x, y in buttons)
    cook_results = runpy.run_path(str(Path(__file__).with_name("pack-race-results.py")))["cook"]
    results = cook_results(common, localized, support, font, read_positions)
    args.output.write_bytes(b"WCPAUSE4" + struct.pack("<2f", *dimensions) + positions +
                            struct.pack("<6f", *question, *caption_scale, *question_scale) +
                            caption_color + end_positions + regions + atlas + results)


if __name__ == "__main__":
    main()
