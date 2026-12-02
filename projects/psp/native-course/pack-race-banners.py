"""Cook start and finish banners from the race layout, localized text and font."""

import struct

from PIL import Image

WIDTH, HEIGHT, FRAMES = 256, 256, 70


def render_message(text, font, support):
    start, count = struct.unpack_from(">HH", font, 12)
    sections = dict(support["sections"](font, start, count))
    cw, ch, _, _, sheet_bytes, sheet_count, fmt, cols, rows, sw, _, at = struct.unpack_from(
        ">4BI6HI", sections[b"TGLP"])
    cmap, cwdh = sections[b"CMAP"], sections[b"CWDH"]
    first, last = struct.unpack_from(">HH", cwdh)
    method, = struct.unpack_from(">H", cmap, 4)
    if fmt != 2 or method != 2:
        raise ValueError("unexpected race font format")
    count, = struct.unpack_from(">H", cmap, 12)
    glyphs = dict(struct.iter_unpack(">HH", cmap[14:14 + count * 4]))
    glyphs = [glyphs[ord(char)] for char in text]
    if any(g < first or g > last or g >= sheet_count * cols * rows for g in glyphs):
        raise ValueError("race glyph outside font")
    metrics = [struct.unpack_from(">bBB", cwdh, 8 + (g - first) * 3) for g in glyphs]
    # IA4 retains both the black outline and the antialiasing from the font.
    glyph_image = Image.new("LA", (sum(m[2] for m in metrics) + 12, ch + 6))
    pen = 6
    for glyph, (left, inner, advance) in zip(glyphs, metrics):
        sheet, cell = divmod(glyph, cols * rows)
        x0, y0 = (cw + 1) * (cell % cols) + 1, (ch + 1) * (cell // cols) + 1
        for y in range(ch):
            for x in range(inner):
                off = support["texel"](font, at + sheet * sheet_bytes, sw, x0 + x, y0 + y, 8, 4, 1)
                value = font[off]
                glyph_image.putpixel((pen + left + x, 3 + y), ((value & 15) * 17, (value >> 4) * 17))
        pen += advance
    bounds = glyph_image.getchannel("A").getbbox()
    if not bounds:
        raise ValueError("empty race banner")
    return glyph_image.crop(tuple(value + pad for value, pad in zip(bounds, (-1, -1, 1, 1))))


def track_frames(animation, support):
    start, count = struct.unpack_from(">HH", animation, 12)
    block = dict(support["sections"](animation, start, count))[b"pai1"]
    # Offsets in pai1 are relative to its section header.
    frames, _, targets, targets_at = struct.unpack_from(">H2xHHI", block)
    if frames != FRAMES:
        raise ValueError("unexpected race banner animation length")

    def offset(data, base, field):
        return base + struct.unpack_from(">I", data, field)[0]

    curves = {}
    for i in range(targets):
        target = offset(block, -8, targets_at - 8 + i * 4)
        name, channels = struct.unpack_from(">20sB", block, target)
        if name.rstrip(b"\0") != b"text_00":
            continue
        for j in range(channels):
            info = offset(block, target, target + 24 + j * 4)
            tag, tracks = struct.unpack_from(">4sB", block, info)
            for k in range(tracks):
                track = offset(block, info, info + 8 + k * 4)
                _, ident, mode, size, at = struct.unpack_from(">BBBxH2xI", block, track)
                if (tag, ident) in ((b"RLPA", 6), (b"RLVC", 16)) and mode == 2:
                    curves[tag] = [struct.unpack_from(">3f", block, track + at + 12 * n)
                                   for n in range(size)]
    return b"".join(
        struct.pack("<fB3x", sample(curves[b"RLPA"], tick),
                    round(max(0, min(255, sample(curves[b"RLVC"], tick)))))
        for tick in range(FRAMES))


def sample(keys, frame):
    for (left, a, slope_a), (right, b, slope_b) in zip(keys, keys[1:]):
        if frame < right:
            span = right - left
            t = (frame - left) / span
            return (a + (b - a) * t * t * (3 - 2 * t)
                    + span * t * (1 - t) * ((1 - t) * slope_a - t * slope_b))
    return keys[-1][1]



# PAL GetItemIconPaneName (0x80860AF0). The final entry is the two-charge
# mushroom pane used by the same lookup.
ITEM_PANES = (
    "kame_green", "kame_red", "banana", "dummybox", "kinoko", "kinoko_3",
    "bomb_hei", "kame_wing", "thunder", "star", "GoldenKinoko", "kinoko_big",
    "gesso", "pow", "thunder_c", "killer", "kame_green_3", "kame_red_3",
    "banana_3", "kinoko_2",
)


def item_textures(common, support):
    layout = common["game_image/blyt/item.brlyt"]
    chunks = list(support["sections"](layout, *struct.unpack_from(">HH", layout, 12)))
    blocks = dict(chunks)
    materials, textures = blocks[b"mat1"], blocks[b"txl1"]
    images = {}
    for kind, pane in chunks:
        if kind != b"pic1":
            continue
        name = bytes(pane[4:20]).split(b"\0", 1)[0].decode("ascii")
        if name not in ITEM_PANES:
            continue
        material, = struct.unpack_from(">H", pane, 84)
        at = struct.unpack_from(">I", materials, 4 + 4 * material)[0] - 8
        if materials[at + 63] & 15 != 1:
            raise ValueError(f"expected single-texture item material: {name}")
        image, = struct.unpack_from(">H", materials, at + 64)
        at = struct.unpack_from(">I", textures, 4 + 8 * image)[0] + 4
        filename = bytes(textures[at:]).split(b"\0", 1)[0].decode("ascii")
        images[name] = common[f"game_image/timg/{filename}"]
    return tuple(images[name] for name in ITEM_PANES)

def cook(font, common, localized, support, rival_widgets=False):
    messages = dict(support["messages"](localized["message/Race.bmg"]))
    layout = common["game_image/blyt/go.brlyt"]
    start, count = struct.unpack_from(">HH", layout, 12)
    pane = next(data for tag, data in support["sections"](layout, start, count)
                if tag == b"txt1" and bytes(data[4:20]).split(b"\0", 1)[0] == b"text_01")
    upper, lower = pane[84:87], pane[88:91]
    atlas = bytearray(WIDTH * HEIGHT * 2)
    regions = bytearray()
    x = y = 1
    row = 0
    for mid in range(1201, 1206):
        mask = render_message(messages[mid], font, support)
        w, h = mask.size
        if x + w >= WIDTH:
            x, y, row = 1, y + row + 2, 0
        if y + h >= HEIGHT:
            raise ValueError("race banners overflow atlas")
        regions.extend(struct.pack("<4H", x, y, w, h))
        for v in range(h):
            colors = [a + (b - a) * (v / (h - 1)) for a, b in zip(upper, lower)]
            for u in range(w):
                intensity, alpha = mask.getpixel((u, v))
                if alpha:
                    r, g, b = (round(c * intensity * 15 / (255 * 255)) for c in colors)
                    struct.pack_into("<H", atlas, 2 * ((y + v) * WIDTH + x + u),
                                     r | (g << 4) | (b << 8) | ((alpha >> 4) << 12))
        x += w + 2
        row = max(row, h)
    # The GP-only widgets share unused rows of the banner atlas.
    item_names = ("tt_item_kame_green", "tt_item_kame_red", "tt_item_banana",
                  "tt_item_dummybox", "item_banana_3")
    widgets = (
        (localized["game_image/timg/tt_position_no_st_64x64_01.tpl"], 1, 81, 56, 40),
        (common["game_image/timg/tt_item_box_glass_type_02.tpl"], 65, 81, 48, 44),
    )
    if y + row >= widgets[0][2]:
        raise ValueError("race banners overlap Grand Prix widgets")
    icons = tuple((common[f"game_image/timg/{name}.tpl"], 134 + (i % 3) * 36,
                   40 + (i // 3) * 36, 32, 32)
                  for i, name in enumerate(item_names))
    if rival_widgets:
        extras = (
            (localized["game_image/timg/tt_position_no_st_64x64_02.tpl"], 147, 1, 56, 38),
            (common["game_image/timg/tt_item_kinoko.tpl"], 206, 76, 32, 32),
        )
        for _, x0, y0, w0, h0 in extras:
            for x1, y1, w1, h1 in struct.iter_unpack("<4H", regions):
                if x0 < x1 + w1 and x1 < x0 + w0 and y0 < y1 + h1 and y1 < y0 + h0:
                    raise ValueError("Grand Prix widget overlaps a race banner")
        icons += extras
    full_items = tuple((image, 1 + (i % 7) * 34, 129 + (i // 7) * 34, 32, 32)
                       for i, image in enumerate(item_textures(common, support)))
    for texture, x, y, w, h in widgets + icons + full_items:
        sw, sh, read = support["texture"](texture)
        regions.extend(struct.pack("<4H", x, y, w, h))
        for v in range(h):
            for u in range(w):
                struct.pack_into("<H", atlas, 2 * ((y + v) * WIDTH + x + u),
                                 read(u * sw // w, v * sh // h))
    return regions + track_frames(common["game_image/anim/go_fade_in.brlan"], support) + atlas
