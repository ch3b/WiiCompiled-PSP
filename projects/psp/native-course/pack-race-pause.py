"""Cook the Grand Prix pause layout and messages into a PSP atlas."""

import argparse
import math
from pathlib import Path
import runpy
import struct

WIDTH, HEIGHT = 512, 256
BUTTON_WIDTH, BUTTON_HEIGHT = 250, 40
CHECKER_SIZE = 32
# PushButton::Update freezes the free button's fuchi group at this PAL value.
CHECKER_REST_FRAME = 30
PAUSE_CHOICES = ("ButtonContinue", "ButtonQuit")
QUIT_CHOICES = ("ButtonConfirmContinue", "ButtonConfirmQuit")
BUTTON_PANES = (b"color_base", b"shadow", b"fuchi_black", b"fuchi_pattern",
                b"shadow_top_l", b"shadow_top_r", b"shadow_bottom_l", b"shadow_bottom_r",
                b"color_down", b"hi_light_left", b"hi_light_right")

# PushButton::Update sets these material registers each frame using the
# ControlManipulator palette at PAL 0x80895cc0. Slots 0 and 1 match.
HUD_BORDER_LOW = (255, 255, 0, 255)
HUD_BORDER_HIGH = (210, 170, 0, 255)
HUD_BASE = (210, 170, 0, 70)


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


def button_images(common, support, source, result_support):
    """Cook the layers on either side of the moving W004 checker."""
    prefix = "button/"
    layout = common[prefix + "blyt/common_w004_menu.brlyt"]
    chunks = list(support["sections"](layout, *struct.unpack_from(">HH", layout, 12)))
    caption = named_pane(chunks, b"text")
    caption_tint = source["text_material"](layout, caption)
    active_caption = list(caption_tint)
    _, caption_keys = result_support["tracks"](
        common[prefix + "anim/common_w004_menu_text_light_02_stop.brlan"], support)
    for i in range(8):
        keys = caption_keys.get((b"text", b"RLMC", 0, 4 + i))
        if keys:
            active_caption[i] = keys[0][1]
    layers = []
    for kind, pane in chunks:
        if kind != b"pic1":
            continue
        name = bytes(pane[4:20]).split(b"\0", 1)[0]
        if name not in BUTTON_PANES:
            continue
        _, (x, y, sx, sy, _, _) = source["pane"](layout, name)
        layer = source["picture"](layout, common, prefix + "timg/", name, (x, y, sx, sy))
        bounds, uv, tev, colors, tex, wrap, opacity = layer
        if name == b"fuchi_pattern":
            tev = HUD_BORDER_LOW + HUD_BORDER_HIGH
        elif name == b"color_base":
            tev = HUD_BASE * 2
        layers.append((name, (bounds, uv, tev, colors, tex, wrap, opacity)))
    if tuple(name for name, _ in layers) != BUTTON_PANES:
        raise ValueError("unexpected pause button pane order")
    bounds = [layer[0] for _, layer in layers]
    width = 2 * max(max(abs(x), abs(x + w)) for x, _, w, _ in bounds)
    height = 2 * max(max(abs(y), abs(y - h)) for _, y, _, h in bounds)

    checker_index = BUTTON_PANES.index(b"fuchi_pattern")
    checker = layers[checker_index][1]
    rectangle = -width / 2, height / 2, width, height
    back = source["raster"]([layer for _, layer in layers[:checker_index]], rectangle,
                            BUTTON_WIDTH, BUTTON_HEIGHT)

    def raster(focused):
        state = "select" if focused else "free"
        down = selection_opacity(common[prefix + f"anim/common_w004_menu_{state}.brlan"], support)
        pictures = [layer[:-1] + (down,) if name == b"color_down" else layer
                    for name, layer in layers[checker_index + 1:]]
        return source["raster"](pictures, rectangle, BUTTON_WIDTH, BUTTON_HEIGHT)

    dimensions = width * 480 / 608, height * 272 / 456
    return dimensions, font_scale(caption), caption_tint, active_caption, (back, raster(False), raster(True)), checker


def checker_motion(common, support, source, result_support, checker):
    animation = common["button/anim/common_w004_menu_fuchi_check_loop.brlan"]
    frames, curves = result_support["tracks"](animation, support)
    keys = curves[(b"fuchi_pattern", b"RLTS", 0, 0)]
    sample = runpy.run_path(str(Path(__file__).with_name("pack-race-banners.py")))["sample"]
    (x, y, w, h), uv, tev, colors, (width, height, texture), wrap, opacity = checker
    if (width, height, *wrap) != (CHECKER_SIZE, CHECKER_SIZE, 1, 1) or colors != (255,) * 16:
        raise ValueError("unexpected Grand Prix button checker material")
    if uv != (uv[0], uv[1], uv[6], uv[1], uv[0], uv[7], uv[6], uv[7]):
        raise ValueError("expected a rectangular checker UV projection")
    data = bytearray(struct.pack("<8fII", x * 480 / 608, -y * 272 / 456,
                                  w * 480 / 608, h * 272 / 456,
                                  uv[0] * width, uv[1] * height, uv[6] * width, uv[7] * height,
                                  frames, CHECKER_REST_FRAME))
    # The layout's NW4R texture-matrix path adds TexSRT translation to U.
    data.extend(struct.pack(f"<{frames}f", *(sample(keys, frame) * width for frame in range(frames))))
    swatch = ((0, 0, width, height), (0, 0, 1, 0, 0, 1, 1, 1), tev,
              colors, (width, height, texture), wrap, opacity)
    pixels = source["raster"]([swatch], swatch[0], width, height)
    data.extend(struct.pack(f"<{len(pixels)}H", *pixels))
    return data


def question_layout(common, support, source):
    _, x, y = read_positions(common["game_image/ctrl/RaceMessageWindow.brctr"])["MessageWindow"]
    layout = common["game_image/blyt/race_message_half.brlyt"]
    chunks = list(support["sections"](layout, *struct.unpack_from(">HH", layout, 12)))
    text = named_pane(chunks, b"text")
    for pane in (named_pane(chunks, b"pause_w_fade_n"), named_pane(chunks, b"fukidashi_null"), text):
        tx, ty = struct.unpack_from(">2f", pane, 28)
        x += tx
        y += ty
    return screen_point(x, y), font_scale(text), source["text_material"](layout, text)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("common", type=Path)
    parser.add_argument("localized", type=Path)
    parser.add_argument("font", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    support = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                                  "native-menu" / "pack-cup-page.py"))
    source = runpy.run_path(str(Path(__file__).resolve().parents[1] / "native-menu" / "wii-ui-source.py"))
    extract = support["extract"]
    common, localized = extract(args.common), extract(args.localized)
    pause = read_positions(common["button/ctrl/PauseMenuGrandPrix.brctr"])
    # Pages::QuitConfirmation::GetButtonsBRCTRName and its constructor select
    # AfterMenuEndConfirm and Race.bmg message 1101.
    quit = read_positions(common["button/ctrl/AfterMenuEndConfirm.brctr"])
    buttons = [pause[name] for name in PAUSE_CHOICES] + [quit[name] for name in QUIT_CHOICES]
    if buttons[0][2] <= buttons[1][2] or buttons[2][2] >= buttons[3][2]:
        raise ValueError("unexpected Grand Prix pause or quit order")
    question, question_scale, question_tint = question_layout(common, support, source)
    messages = dict(support["messages"](localized["message/Race.bmg"]))
    end_names = ("ButtonNext", "ButtonReplay", "ButtonQuit")
    regular = read_positions(common["button/ctrl/AfterMenuGrandPrix3.brctr"])
    final = read_positions(common["button/ctrl/AfterMenuGrandPrix2.brctr"])
    end_buttons = [regular[name] for name in end_names] + [final[name] for name in end_names[:2]]
    if [mid for mid, _, _ in end_buttons] != [1009, 1012, 1004, 1010, 1012]:
        raise ValueError("unexpected Grand Prix end menu variants")
    end_positions = b"".join(struct.pack("<2f", *screen_point(x, y)) for _, x, y in end_buttons)
    font = extract(args.font)["kart_kanji_font.brfnt"]
    result_support = runpy.run_path(str(Path(__file__).with_name("pack-race-results.py")))
    dimensions, caption_scale, caption_tint, active_caption, panels, checker = button_images(
        common, support, source, result_support)
    # W004 names the compact Rodin resource, which lacks the lowercase
    # English caption glyphs. The supplied complete English fallback is used.
    text_raster = result_support["text_raster"]
    caption = text_raster(font, tuple(16 * factor for factor in caption_scale))
    message_text = text_raster(font, tuple(16 * factor for factor in question_scale))

    atlas = bytearray(WIDTH * HEIGHT * 2)
    struct.pack_into("<H", atlas, 0, 0xffff)
    regions = bytearray()

    def stamp(x, y, w, h, read):
        if x + w > WIDTH or y + h > HEIGHT:
            raise ValueError("pause art does not fit the atlas")
        regions.extend(struct.pack("<4H", x, y, w, h))
        for v in range(h):
            for u in range(w):
                struct.pack_into("<H", atlas, 2 * ((y + v) * WIDTH + x + u), read(u, v))

    for state, panel in enumerate(panels[:2]):
        stamp(2 + state * (BUTTON_WIDTH + 2), 2, BUTTON_WIDTH, BUTTON_HEIGHT,
              lambda u, v: panel[v * BUTTON_WIDTH + u])

    labels = [messages[buttons[0][0]], messages[buttons[1][0]], messages[1101],
              messages[buttons[2][0]], messages[buttons[3][0]],
              messages[1009], messages[1012], messages[1010]]
    art = [message_text(message, question_tint) if i == 2 else caption(message, caption_tint)
           for i, message in enumerate(labels)]
    art += [caption(message, active_caption) for i, message in enumerate(labels) if i != 2]
    x, y, row_height = 1, BUTTON_HEIGHT + 6, 0
    placed = [None] * len(art)
    for index in sorted(range(len(art)), key=lambda i: art[i][1], reverse=True):
        w, h, read = art[index]
        if x + w >= WIDTH:
            x, y, row_height = 1, y + row_height + 2, 0
        placed[index] = x, y, w, h, read
        x += w + 2
        row_height = max(row_height, h)
    for label in placed:
        stamp(*label)
    front = panels[2]
    stamp(2, y + row_height + 2, BUTTON_WIDTH, BUTTON_HEIGHT,
          lambda u, v: front[v * BUTTON_WIDTH + u])
    positions = b"".join(struct.pack("<2f", *screen_point(x, y)) for _, x, y in buttons)
    cook_results = result_support["cook"]
    results = cook_results(common, localized, support, font, read_positions)
    args.output.write_bytes(b"WCPAUSE6" + struct.pack("<2f", *dimensions) + positions +
                            struct.pack("<6f", *question, 1, 1, 1, 1) +
                            bytes([255] * 4) + end_positions + regions + atlas +
                            checker_motion(common, support, source, result_support, checker) + results)


if __name__ == "__main__":
    main()
