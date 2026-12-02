"""Cook the authored Grand Prix rows beside the pause atlas."""

import math
import runpy
import struct
from pathlib import Path


WIDTH, HEIGHT = 512, 256
PORTRAIT_SIZE = 24
ROW_HALF_WIDTH, ROW_HALF_HEIGHT = 304, 20
ROW_TEXTURE_WIDTH, ROW_TEXTURE_HEIGHT = 345, 23
SCREEN_SCALE = 272 / 480
FIELDS = (b"chara_icon_null", b"position", b"player_name", b"get_point", b"total_score", b"total_point", b"time")


def tracks(animation, support):
    block = dict(support["sections"](animation, *struct.unpack_from(">HH", animation, 12)))[b"pai1"]
    frames, _, count, at = struct.unpack_from(">H2xHHI", block)
    curves = {}
    for i in range(count):
        target = struct.unpack_from(">I", block, at - 8 + i * 4)[0] - 8
        name, channels = struct.unpack_from(">20sB", block, target)
        for j in range(channels):
            info = target + struct.unpack_from(">I", block, target + 24 + 4 * j)[0]
            tag, entries = struct.unpack_from(">4sB", block, info)
            for k in range(entries):
                track = info + struct.unpack_from(">I", block, info + 8 + 4 * k)[0]
                index, channel, mode, length, offset = struct.unpack_from(">BBBxH2xI", block, track)
                if mode == 2:
                    curves[name.rstrip(b"\0"), tag, index, channel] = [
                        struct.unpack_from(">3f", block, track + offset + 12 * n) for n in range(length)
                    ]
    return frames, curves


def texture_coord(value, size, wrap):
    i = math.floor(value * size)
    if wrap == 1:
        return i % size
    if wrap == 2:
        i %= 2 * size
        return min(i, 2 * size - 1 - i)
    return min(size - 1, max(0, i))


def row_art(common, chunks, support):
    blocks = dict(chunks)
    materials, textures = blocks[b"mat1"], blocks[b"txl1"]
    color_path = "result/anim/position_12players_1p_color.brlan"
    _, colors = tracks(common[color_path], support)
    shared = {b"line", b"hight_light", b"grade"}
    selected = {b"select_gold_01", b"select_gold_02", b"select_base"}
    layers = []
    for tag, p in chunks:
        name = bytes(p[4:20]).rstrip(b"\0")
        if tag != b"pic1" or name not in shared | selected:
            continue
        x, y, _, rx, ry, rz, sx, sy, w, h = struct.unpack_from(">10f", p, 28)
        if rx or ry or rz or p[86] != 1:
            raise ValueError(f"unexpected results pane transform: {name!r}")
        w *= sx
        h *= sy
        x += (1 - p[1] % 3) * w * .5
        y -= (1 - p[1] // 3) * h * .5
        material, = struct.unpack_from(">H", p, 84)
        at = struct.unpack_from(">I", materials, 4 + material * 4)[0] - 8
        if struct.unpack_from(">I", materials, at + 60)[0] != 0x111:
            raise ValueError(f"unexpected results material: {name!r}")
        tint = list(struct.unpack_from(">8h", materials, at + 20))
        if name in selected:
            for c in range(8):
                keys = colors.get((name, b"RLMC", 0, 4 + c))
                if keys:
                    tint[c] = keys[0][1]
        tex, wrap_x, wrap_y = struct.unpack_from(">HBB", materials, at + 64)
        tx, ty, r, xs, ys = struct.unpack_from(">5f", materials, at + 68)
        sine, cosine = math.sin(math.radians(r)), math.cos(math.radians(r))
        uv = struct.unpack_from(">8f", p, 88)
        vertex = struct.unpack_from(">16B", p, 68)
        name_at = struct.unpack_from(">I", textures, 4 + 8 * tex)[0] + 4
        tex_name = bytes(textures[name_at:]).split(b"\0", 1)[0].decode("ascii")
        pixels = support["texture"](common["result/timg/" + tex_name])
        layers.append((name in selected, x, y, w, h, p[2] / 255, tint, vertex, uv,
                       tx, ty, sine, cosine, xs, ys, wrap_x, wrap_y, pixels))

    def raster(local, col, row):
        px = (2 * (col + .5) / ROW_TEXTURE_WIDTH - 1) * ROW_HALF_WIDTH
        py = (1 - 2 * (row + .5) / ROW_TEXTURE_HEIGHT) * ROW_HALF_HEIGHT
        rgb, alpha = (0, 0, 0), 0
        for highlight, x, y, w, h, opacity, tint, vertex, uv, tx, ty, sine, cosine, xs, ys, wx, wy, tex in layers:
            if highlight and not local:
                continue
            u, v = (px - x) / w + .5, (y - py) / h + .5
            if not (0 <= u <= 1 and 0 <= v <= 1):
                continue
            weights = ((1-u)*(1-v), u*(1-v), (1-u)*v, u*v)
            s = xs * (sum(weights[i] * uv[2*i] for i in range(4)) - .5)
            t = ys * (sum(weights[i] * uv[2*i+1] for i in range(4)) - .5)
            # NW4R layout texture transforms rotate around the texel-space center.
            tw, th, read = tex
            raw = read(texture_coord(tx + .5 + s*cosine - t*sine, tw, wx),
                       texture_coord(ty + .5 + s*sine + t*cosine, th, wy))
            values = [max(0, min(255, tint[c] + (tint[4+c] - tint[c]) * ((raw >> (4*c)) & 15) / 15)) *
                      sum(weights[i] * vertex[4*i+c] for i in range(4)) / 255 for c in range(4)]
            a = values[3] * opacity / 255
            rgb = tuple(l * (1 - a) + r * a for l, r in zip(rgb, values))
            alpha = alpha * (1 - a) + a
        return (sum(round(15 * v / (255 * alpha)) << (4*c) for c, v in enumerate(rgb)) if alpha else 0) | (
            round(15 * alpha) << 12)

    return raster


def row_animation(common, support):
    path = "result/anim/position_12players_icon_slid_in_text_fade_in_anim.brlan"
    count, curves = tracks(common[path], support)
    if count != 71:
        raise ValueError("unexpected Grand Prix results entrance length")
    sample = runpy.run_path(str(Path(__file__).with_name("pack-race-banners.py")))["sample"]
    x = curves[b"ranking_null", b"RLPA", 0, 0]
    alpha = [curves[field, b"RLVC", 0, 16] for field in FIELDS]
    intro = b"".join(struct.pack("<f7Bx", sample(x, i) * SCREEN_SCALE,
                                *(round(max(0, min(255, sample(keys, i)))) for keys in alpha))
                    for i in range(count))
    count, curves = tracks(common["result/anim/position_12players_icon_slide_out_anim.brlan"], support)
    if count != 11:
        raise ValueError("unexpected Grand Prix results exit length")
    x = curves[b"ranking_null", b"RLPA", 0, 0]
    return intro + struct.pack("<11f", *(sample(x, i) * SCREEN_SCALE for i in range(count)))


def text_raster(font, support):
    """Keep the result font's separate intensity and alpha channels."""
    chunks = list(support["sections"](font, *struct.unpack_from(">HH", font, 12)))
    tables = dict(chunks)
    cw, ch, _, _, _, _, fmt, cols, rows, sheet_w, _, sheet = struct.unpack_from(
        ">4BI6HI", tables[b"TGLP"])
    ascii_map = next(p for tag, p in chunks if tag == b"CMAP" and
                     struct.unpack_from(">HHH", p) == (32, 126, 0))
    first_glyph, = struct.unpack_from(">H", ascii_map, 12)
    widths = tables[b"CWDH"]
    first, last = struct.unpack_from(">HH", widths)
    if fmt != 2 or first_glyph < first or first_glyph + 94 > min(last, cols * rows - 1):
        raise ValueError("unexpected stock Grand Prix font")

    glyphs = {}
    for char in range(32, 127):
        g = first_glyph + char - 32
        left, inner, advance = struct.unpack_from(">bBB", widths, 8 + 3 * (g - first))
        start_x, start_y = (cw + 1) * (g % cols) + 1, (ch + 1) * (g // cols) + 1
        pixels = bytearray(16 * 16)
        for y in range(16):
            for x in range(16):
                u = round((x + .5) * cw / 16 - .5) - left
                v = round((y + .5) * ch / 16 - .5)
                if char != 32 and 0 <= u < inner:
                    pixels[y * 16 + x] = font[support["texel"](
                        font, sheet, sheet_w, start_x + u, start_y + v, 8, 4, 1)]
        glyphs[chr(char)] = (max(1, round(advance * 16 / cw)), pixels)

    def render(text, tint):
        w = 4 + sum(glyphs[c][0] for c in text)
        surface = bytearray(w * 16)
        x = 1
        for char in text:
            advance, pixels = glyphs[char]
            for v in range(16):
                for u in range(min(16, w - x)):
                    at = v * w + x + u
                    p = pixels[v * 16 + u]
                    if (p >> 4) > (surface[at] >> 4):
                        surface[at] = p
            x += advance
        palette = []
        for p in range(256):
            channels = (p & 15, p & 15, p & 15, p >> 4)
            palette.append(sum(round((tint[c] + (tint[c+4] - tint[c]) * channels[c] / 15) * 15 / 255)
                               << (4*c) for c in range(4)))
        return w, 16, lambda u, v: palette[surface[v * w + u]]

    return render


def cook(common, localized, support, font, read_positions):
    layout = common["result/blyt/position_12players.brlyt"]
    chunks = list(support["sections"](layout, *struct.unpack_from(">HH", layout, 12)))
    panes = {bytes(pane[4:20]).split(b"\0", 1)[0]: pane for tag, pane in chunks
             if tag in (b"txt1", b"pan1", b"pic1")}
    source_ctrl = common["result/ctrl/ResultGP.brctr"]
    ranking = read_positions(source_ctrl)
    rows = [136 - ranking[f"rank{n}"][2] * SCREEN_SCALE for n in range(1, 13)]
    table, = struct.unpack_from(">H", source_ctrl, 14)
    variants, count = struct.unpack_from(">HH", source_ctrl, table)
    if count != len(rows):
        raise ValueError("unexpected Grand Prix rank table")
    delay = [round(struct.unpack_from(">f", source_ctrl, table + variants + 60 * i + 8)[0])
             for i in range(count)]

    # Pane origins place captions at the left edge, center, or right edge.
    def caption(name):
        pane = panes[name]
        x, y = struct.unpack_from(">2f", pane, 28)
        w, h = struct.unpack_from(">2f", pane, 92)
        align = (pane[1] % 3) * .5
        return (240 + x * SCREEN_SCALE, -y * SCREEN_SCALE,
                w * SCREEN_SCALE / 16, h * SCREEN_SCALE / 16, align)

    icon = panes[b"chara_icon"]
    x, y = struct.unpack_from(">2f", panes[b"chara_icon_null"], 28)
    dx, dy = struct.unpack_from(">2f", icon, 28)
    sx, sy, w, h = struct.unpack_from(">4f", icon, 52)
    portrait = (240 + (x + dx) * SCREEN_SCALE, -(y + dy) * SCREEN_SCALE,
                sx * w * SCREEN_SCALE, sy * h * SCREEN_SCALE)
    columns = [caption(name) for name in
               (b"position", b"player_name", b"get_point", b"total_score", b"total_point", b"time")]
    materials = dict(chunks)[b"mat1"]
    _, player_colors = tracks(common["result/anim/position_12players_1p_color.brlan"], support)

    def text_tint(name, local=False):
        material, = struct.unpack_from(">H", panes[name], 72)
        at = struct.unpack_from(">I", materials, 4 + 4 * material)[0] - 8
        rgb = list(struct.unpack_from(">8h", materials, at + 20))
        if local:
            for i in range(8):
                keys = player_colors.get((name, b"RLMC", 0, 4 + i))
                if keys:
                    rgb[i] = keys[0][1]
        return rgb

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

    render = text_raster(font, support)
    titles = [drivers[9000 + i] for i in range(len(names))]
    for title in titles:
        stamp(*render(title, text_tint(b"player_name")))
    for rank in range(1, 13):
        stamp(*render(messages[1300 + rank], text_tint(b"position")))
    for number in "0123456789+":
        stamp(*render(number, text_tint(b"get_point")))
    for mid in (1325, 1326):
        stamp(*render(messages[mid], text_tint(b"total_point")))

    raster = row_art(common, chunks, support)
    for local in (False, True):
        stamp(ROW_TEXTURE_WIDTH, ROW_TEXTURE_HEIGHT, lambda u, v: raster(local, u, v))
    for title in titles:
        stamp(*render(title, text_tint(b"player_name", local=True)))
    if messages[1400] != ":.":
        raise ValueError("unexpected stock finish time punctuation")
    for char in "0123456789" + messages[1400]:
        stamp(*render(char, text_tint(b"time")))
    row_shape = (ROW_HALF_WIDTH * 2 * SCREEN_SCALE, ROW_HALF_HEIGHT * 2 * SCREEN_SCALE)
    return (b"WCGPRSL3" + struct.pack("<12f12B", *rows, *delay) + struct.pack("<4f", *portrait) +
            struct.pack("<2f", *row_shape) +
            b"".join(struct.pack("<5f", *column) for column in columns) + row_animation(common, support) +
            b"".join(regions) + atlas)
