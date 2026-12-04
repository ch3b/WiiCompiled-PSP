"""Cook English Cup UI art and text from the game's own extracted archives."""

import argparse
import math
import runpy
import struct
import subprocess
from pathlib import Path
from itertools import islice

ARCHIVE_TOOL = Path(__file__).resolve().parents[1] / "optimize-menu-archives.py"
WIDTH, HEIGHT = 512, 128
TRACKS = (
    (8, 1, 2, 4), (0, 5, 6, 7), (9, 15, 11, 3), (14, 10, 12, 13),
    (16, 20, 25, 26), (31, 21, 29, 18), (27, 30, 23, 19), (24, 22, 17, 28),
)


def extract(path):
    data = path.read_bytes()
    if data[:4] == b"Yaz0":
        data = runpy.run_path(str(ARCHIVE_TOOL))["decode_yaz0"](data)
    magic, root, header, _ = struct.unpack_from(">IIII", data)
    count = struct.unpack_from(">I", data, root + 8)[0]
    names = root + 12 * count
    if magic != 0x55AA382D or not root + 12 <= names < root + header <= len(data):
        raise ValueError(f"invalid U8 archive in {path}")
    folders = [(count, "")]
    files = {}
    for i in range(1, count):
        while i >= folders[-1][0]:
            folders.pop()
        tag, start, end_or_size = struct.unpack_from(">III", data, root + 12 * i)
        at = names + (tag & 0xffffff)
        name = data[at:data.index(0, at, root + header)].decode("ascii")
        full = (folders[-1][1] + "/" + name).strip("/")
        if tag >> 24:
            if not i < end_or_size <= folders[-1][0]:
                raise ValueError(f"invalid directory in {path}")
            folders.append((end_or_size, full))
        else:
            if start + end_or_size > len(data):
                raise ValueError(f"invalid file in {path}")
            files[full.removeprefix("./")] = memoryview(data)[start:start + end_or_size]
    return files


def sections(data, start, count):
    for _ in range(count):
        tag, size = struct.unpack_from(">4sI", data, start)
        if size < 8 or start + size > len(data):
            raise ValueError("invalid resource section")
        yield tag, data[start + 8:start + size]
        start += size


def messages(data, *, keep_scales=False, keep_cup_status=False):
    if bytes(data[:8]) != b"MESGbmg1" or data[16] != 2:
        raise ValueError("expected UTF-16 BMG")
    chunks = dict(sections(data, 32, struct.unpack_from(">I", data, 12)[0]))
    inf, dat, mid = (chunks[name] for name in (b"INF1", b"DAT1", b"MID1"))
    count, stride = struct.unpack_from(">HH", inf)
    for i in range(count):
        ident = struct.unpack_from(">I", mid, 8 + 4 * i)[0]
        at = struct.unpack_from(">I", inf, 8 + stride * i)[0]
        text = []
        while (code := struct.unpack_from(">H", dat, at)[0]):
            if code == 0x1a:
                size = dat[at + 2]
                if size < 4 or size % 2:
                    raise ValueError("invalid BMG control")
                if keep_scales and size == 8 and bytes(dat[at + 3:at + 6]) == b"\0\0\0":
                    text.append(struct.unpack_from(">H", dat, at + 6)[0] / 100)
                elif keep_cup_status and size == 8:
                    kind = bytes(dat[at + 3:at + 6])
                    operand = struct.unpack_from(">H", dat, at + 6)[0]
                    if kind == b"\x01\x00\x00":
                        text.append(chr(operand))
                    elif kind == b"\x02\x00\x11":
                        text.append(("message", operand))
                at += size
            else:
                text.append(chr(code))
                at += 2
        if keep_scales or keep_cup_status:
            yield ident, text
        else:
            yield ident, "".join(text)


def texel(data, offset, width, x, y, block_width, block_height, bytes_per_pixel):
    tiles = (width + block_width - 1) // block_width
    tile = y // block_height * tiles + x // block_width
    pixel = (tile * block_width * block_height + y % block_height * block_width + x % block_width)
    return offset + pixel * bytes_per_pixel


def rgb5a3_to_4444(pixel):
    if pixel & 0x8000:
        return 0xf000 | (pixel >> 11 & 15) | (pixel >> 6 & 15) << 4 | (pixel >> 1 & 15) << 8
    alpha = ((pixel >> 12) * 15 + 3) // 7
    return (alpha << 12) | (pixel >> 8 & 15) | (pixel & 0xf0) | (pixel & 15) << 8


def texture(data):
    header = struct.unpack_from(">I", data, 12)[0]
    h, w, fmt, at = struct.unpack_from(">HHII", data, header)
    if fmt not in (0, 2, 3, 4, 5):
        raise ValueError("expected I4, IA4, IA8, RGB565 or RGB5A3 menu texture")

    def read(x, y):
        if fmt == 0:
            pixel = texel(data, 0, w, x, y, 8, 8, 1)
            value = data[at + pixel // 2] >> (0 if pixel & 1 else 4)
            return (value & 15) * 0x1111
        if fmt == 2:
            v = data[texel(data, at, w, x, y, 8, 4, 1)]
            return ((v & 0xf0) << 8) | (v & 15) * 0x111
        j = texel(data, at, w, x, y, 4, 4, 2)
        v = struct.unpack_from(">H", data, j)[0]
        if fmt == 3:
            return (v >> 12) << 12 | ((v & 255) * 15 + 127) // 255 * 0x111
        if fmt == 4:
            return 0xf000 | (v >> 12) | ((v >> 7 & 15) << 4) | ((v >> 1 & 15) << 8)
        return rgb5a3_to_4444(v)

    return w, h, read


def confirmation_art(menu):
    """Flatten the authored OK button's stationary image panes into one GE sprite."""
    layout = menu["button/blyt/common_w109_go_button.brlyt"]
    chunks = list(sections(layout, *struct.unpack_from(">HH", layout, 12)))
    materials = dict(chunks)[b"mat1"]
    textures = dict(chunks)[b"txl1"]
    required = {"fuchi_pattern", "waku", "check", "check_00"}
    layers = []
    for kind, pane in chunks:
        if kind != b"pic1":
            continue
        name = bytes(pane[4:20]).split(b"\0", 1)[0].decode("ascii")
        if name not in required:
            continue
        required.remove(name)
        if pane[1] != 4 or pane[86] != 1:
            raise ValueError(f"unexpected confirmation pane origin or UV sets: {name}")
        x, y, _, rx, ry, rz, sx, sy, width, height = struct.unpack_from(">10f", pane, 28)
        if rx or ry or rz or sx <= 0 or sy <= 0 or width <= 0 or height <= 0:
            raise ValueError(f"unexpected confirmation pane transform: {name}")
        material = struct.unpack_from(">H", pane, 84)[0]
        at = struct.unpack_from(">I", materials, 4 + 4 * material)[0] - 8
        image, wrap_x, wrap_y = struct.unpack_from(">HBB", materials, at + 64)
        if materials[at + 63] & 15 != 1:
            raise ValueError(f"expected single-texture confirmation material: {name}")
        at = struct.unpack_from(">I", textures, 4 + 8 * image)[0] + 4
        filename = bytes(textures[at:]).split(b"\0", 1)[0].decode("ascii")
        tex = texture(menu[f"button/timg/{filename}"])
        rgba = tuple(tuple(pane[68 + 4 * corner:72 + 4 * corner]) for corner in range(4))
        uv = struct.unpack_from(">8f", pane, 88)
        layers.append((pane[2] / 255, x, y, sx * width, sy * height,
                       tex, wrap_x, wrap_y, rgba, uv))
        if name == "waku":
            frame_width, frame_height = sx * width, sy * height
    if required:
        raise ValueError(f"missing confirmation panes: {sorted(required)}")

    def coord(value, size, wrap):
        value = math.floor(value * size)
        if wrap == 1:
            return value % size
        if wrap == 2:
            mirrored = value % (2 * size)
            return min(mirrored, 2 * size - 1 - mirrored)
        return max(0, min(size - 1, value))

    result = []
    for row in range(24):
        for col in range(128):
            px = (col + 0.5) * frame_width / 128 - frame_width / 2
            py = frame_height / 2 - (row + 0.5) * frame_height / 24
            rgb, alpha = (0, 0, 0), 0
            for opacity, x, y, w, h, (tw, th, read), wx, wy, rgba, uv in layers:
                u, v = (px - x) / w + 0.5, (y - py) / h + 0.5
                if not (0 <= u <= 1 and 0 <= v <= 1):
                    continue
                weights = ((1 - u) * (1 - v), u * (1 - v), (1 - u) * v, u * v)
                tx = sum(weights[i] * uv[2 * i] for i in range(4))
                ty = sum(weights[i] * uv[2 * i + 1] for i in range(4))
                texel = read(coord(tx, tw, wx), coord(ty, th, wy))
                color = tuple(sum(weights[i] * rgba[i][c] for i in range(4)) / 255
                              for c in range(4))
                a = (texel >> 12) / 15 * color[3] * opacity
                rgb = tuple(rgb[c] * (1 - a) + ((texel >> (4 * c)) & 15) * color[c] * a
                            for c in range(3))
                alpha = alpha * (1 - a) + a
            result.append((round(15 * alpha) << 12) |
                          (sum(round(rgb[c] / alpha) << (4 * c) for c in range(3)) if alpha else 0))
    return result


def add_font(font, pixels):
    if bytes(font[:4]) != b"RFNT":
        raise ValueError("expected BRFNT")
    start, count = struct.unpack_from(">HH", font, 12)
    chunks = list(sections(font, start, count))
    lookup = dict(chunks)
    tglp = lookup[b"TGLP"]
    cell_w, cell_h, _, _, _, _, fmt, cols, rows, sheet_w, sheet_h, sheet = struct.unpack_from(
        ">4BI6HI", tglp
    )
    if fmt != 2 or not (cols and rows and sheet_w and sheet_h):
        raise ValueError("unexpected Cup font sheet")
    first_ascii = None
    for kind, chunk in chunks:
        if kind == b"CMAP" and struct.unpack_from(">HHH", chunk) == (32, 126, 0):
            first_ascii = struct.unpack_from(">H", chunk, 12)[0]
            break
    if first_ascii is None or first_ascii + 94 >= cols * rows:
        raise ValueError("expected ASCII in the first font sheet")
    cwdh = lookup[b"CWDH"]
    first, last = struct.unpack_from(">HH", cwdh)
    if not first <= first_ascii <= first_ascii + 94 <= last:
        raise ValueError("missing ASCII font widths")
    widths = bytearray()
    for i in range(95):
        g = first_ascii + i
        left, inner, advance = struct.unpack_from(">bBB", cwdh, 8 + 3 * (g - first))
        widths.append(max(1, round(advance * 16 / cell_w)))
        tile_x, tile_y = i % 32 * 16, i // 32 * 16
        x0, y0 = (cell_w + 1) * (g % cols) + 1, (cell_h + 1) * (g // cols) + 1
        for y in range(16):
            for x in range(16):
                source_x = round((x + 0.5) * cell_w / 16 - 0.5) - left
                source_y = round((y + 0.5) * cell_h / 16 - 0.5)
                if 0 <= source_x < inner and i != 0:
                    at = texel(font, sheet, sheet_w, x0 + source_x, y0 + source_y, 8, 4, 1)
                    sample = font[at]
                    alpha = ((sample >> 4) * (sample & 15) + 7) // 15
                    pixels[(tile_y + y) * WIDTH + tile_x + x] = alpha << 12 | 0xfff
    return widths


def art(pixels, source, dst_x, dst_y, dst_w, dst_h, crop=None):
    w, h, read = texture(source)
    sx, sy, sw, sh = crop or (0, 0, w, h)
    if sx + sw > w or sy + sh > h or dst_x + dst_w > WIDTH or dst_y + dst_h > HEIGHT:
        raise ValueError("invalid art rectangle")
    for y in range(dst_h):
        for x in range(dst_w):
            pixels[(dst_y + y) * WIDTH + dst_x + x] = read(sx + x * sw // dst_w, sy + y * sh // dst_h)


def add_cup_icons(pixels, source):
    raw = source.read_bytes()
    expected = b"WCCA\x01\x00\x10\x00\x00\x02\x80\x00\x00\x00\x00\x00"
    if len(raw) != 16 + 512 * 128 * 4 or raw[:16] != expected:
        raise ValueError("invalid Cup icon atlas")

    def pixel(x, y):
        bx = 4 * x
        offset = 16 + (y // 8) * 512 * 32 + (bx // 16) * 128 + (y % 8) * 16 + bx % 16
        return raw[offset:offset+4]

    for i in range(9):
        sx, sy = i % 8 * 64, i // 8 * 64
        dx, dy = (256 + i * 32, 96) if i < 8 else (448, 48)
        for y in range(32):
            for x in range(32):
                samples = [pixel(sx+x*2+u, sy+y*2+v) for v in range(2) for u in range(2)]
                alpha = sum(sample[3] for sample in samples)
                if alpha:
                    rgba = [(sum(sample[c]*sample[3] for sample in samples)*15 + alpha*127)
                            // (alpha*255) for c in range(3)]
                    rgba.append((alpha*15 + 510) // 1020)
                    pixels[(dy+y)*WIDTH+dx+x] = sum(part << (4*c) for c, part in enumerate(rgba))


def silent_thp(path):
    data = path.read_bytes()
    if data[:4] != b"THP\0" or struct.unpack_from(">I", data, 12)[0] != 0:
        raise ValueError("expected a silent THP")
    fps, count, size = struct.unpack_from(">fII", data, 16)
    first = struct.unpack_from(">I", data, 40)[0]
    if not math.isfinite(fps) or fps <= 0 or not count or first < 48:
        raise ValueError("invalid THP metadata")

    def frames():
        start, length = first, size
        for _ in range(count):
            if length < 12 or start + length > len(data):
                raise ValueError("invalid THP frame offset")
            next_size, _, video_size = struct.unpack_from(">3I", data, start)
            if not 0 < video_size <= length - 12:
                raise ValueError("invalid THP frame size")
            yield data[start + 12:start + 12 + video_size]
            start, length = start + length, next_size

    return fps, count, frames()


def thp_rgb(jpeg):
    if jpeg[:2] != b"\xff\xd8":
        raise ValueError("expected a THP JPEG frame")
    at = 2
    while jpeg[at:at + 2] != b"\xff\xda":
        if at + 4 > len(jpeg):
            raise ValueError("missing THP scan")
        length = struct.unpack_from(">H", jpeg, at + 2)[0]
        if length < 2:
            raise ValueError("invalid THP marker")
        at += 2 + length
    scan = at + 2 + struct.unpack_from(">H", jpeg, at + 2)[0]
    end = jpeg.rindex(b"\xff\xd9")
    # Restore byte stuffing in the entropy scan for the host JPEG decoder.
    jpg = jpeg[:scan] + jpeg[scan:end].replace(b"\xff", b"\xff\x00") + b"\xff\xd9"
    ppm = subprocess.run(["djpeg", "-pnm"], input=jpg, check=True, capture_output=True).stdout
    magic, dimensions, level, rgb = ppm.split(b"\n", 3)
    width, height = (int(n) for n in dimensions.split())
    if magic != b"P6" or level != b"255" or len(rgb) != 3 * width * height:
        raise ValueError("unexpected THP frame decoded by djpeg")
    return width, height, rgb


def drift_stills(path):
    # The original movie puts the manual example above the automatic example.
    _, count, frames = silent_thp(path)
    if count <= 60:
        raise ValueError("missing the Drift demonstration frame")
    width, height, rgb = thp_rgb(next(islice(frames, 60, None)))
    pixels = []
    for y in range(32):
        for view in range(2):
            sy = (1 - view) * (height // 2) + (y * (height // 2)) // 32
            for x in range(64):
                at = (sy * width + x * width // 64) * 3
                r, g, b = (channel >> 4 for channel in rgb[at:at + 3])
                pixels.append(0xf000 | b << 8 | g << 4 | r)
    return struct.pack("<" + "H" * len(pixels), *pixels)


# Driver ID to original portrait name.
DRIVERS = (
    "mario", "baby_peach", "waluigi", "koopa", "baby_daisy", "karon",
    "baby_mario", "luigi", "kinopio", "donky", "yoshi", "wario",
    "baby_luigi", "kinopico", "noko", "daisy", "peach", "catherine",
    "didy", "teresa", "koopa_jr", "hone_koopa", "funky", "roseta",
)


def pack(source, icons, output, driver_output, kart_output, licence_output, mii_output, start_output,
         *, read_archive=extract):
    menu, english, font = (read_archive(source / f"{name}.szs") for name in ("MenuSingle", "MenuSingle_E", "Font"))
    labels = dict(messages(english["message/Common.bmg"]))
    labels.update(messages(english["message/Menu.bmg"]))
    strings = [labels[3404], labels[2001].removeprefix("←")]
    for cup, tracks in enumerate(TRACKS):
        strings.extend((labels[9200 + cup], *(labels[9300 + track] for track in tracks)))
    strings.extend(labels[i] for i in (3305, 3306, 3307, 3308, 3350, 3351, 3310))
    strings.append(labels[3401])
    for i in range(4):
        strings.extend(labels[3006 + i].splitlines())
        strings.append(labels[3060 + i])
    strings.extend(labels[i] for i in (3064, 3065))
    strings.append(labels[3402])
    strings.extend(labels[9000 + ident] for ident in (6, 1, 8, 14, 0, 7, 10, 16, 11, 2, 9, 3))
    strings.extend(labels[i] for i in (6604, 2000))
    strings = [text.encode("ascii") for text in strings]
    if any(not text or len(text) >= 64 for text in strings):
        raise ValueError("unexpected Cup label length")
    pixels = [0] * (WIDTH * HEIGHT)
    widths = add_font(font["kart_kanji_font.brfnt"], pixels)
    image = lambda name: menu[f"bg/timg/tt_obi_{name}_000.tpl"]
    art(pixels, image("top_left"), 0, 48, 8, 40, (0, 29, 8, 100))
    art(pixels, image("top_curve"), 8, 48, 116, 40, (0, 29, 233, 100))
    art(pixels, image("top_right"), 124, 48, 8, 40, (0, 29, 8, 100))
    art(pixels, image("bottom_left"), 132, 48, 8, 40, (0, 48, 8, 100))
    art(pixels, image("bottom_curve"), 140, 48, 116, 40, (0, 48, 233, 100))
    art(pixels, image("bottom_right"), 256, 48, 8, 40, (0, 48, 8, 100))
    art(pixels, image("check"), 264, 48, 128, 30)
    checker = menu["button/timg/tt_pattern_chek_alpha_nasi_32x32.tpl"]
    for y in range(24):
        for x in range(48):
            sx, sy = (x * 6) % 32, (y * 6) % 32
            sample = checker[texel(checker, 64, 32, sx, sy, 8, 4, 1)]
            shade = (sample & 15) * 2 // 3
            on_edge = x in (0, 47) or y in (0, 23)
            if on_edge:
                color = 0xf000 | (0x19b if shade else 0x467)
            else:
                color = 0xf000 | shade * 0x111
            pixels[(48 + y) * WIDTH + 400 + x] = color

    art(pixels, menu["button/timg/tt_glass_waku_180.tpl"], 0, 91, 104, 25)
    # Draw the PSP Circle at 2x display resolution for the Back prompt.
    for y in range(32):
        for x in range(32):
            dx, dy = x - 15.5, y - 15.5
            radius2 = dx * dx + dy * dy
            if radius2 <= 15 * 15:
                color = 0xf222 if radius2 > 12.5 * 12.5 else 0xf444
                if 4.5 * 4.5 <= radius2 <= 8 * 8:
                    color = 0xf68e
                pixels[(91 + y) * WIDTH + 112 + x] = color

    # A short neutral-to-indigo strip under the original bottom banner.
    for x in range(96):
        t = x / 95
        mid = round(8 - 3 * t)
        pixels[91 * WIDTH + 152 + x] = 0xf000 | (round(8 + 3*t) << 8) | (mid << 4) | mid
    # Directional glint fades out on all edges so it can move as one sprite.
    for y in range(8):
        for x in range(96):
            center = 47.5 + (y - 3.5) * 2
            side = max(0, 1 - abs(x - center) / 47)
            alpha = round(10 * side * (1 - y / 8))
            pixels[(120 + y) * WIDTH + x] = alpha << 12 | 0xfff
    add_cup_icons(pixels, icons)
    for i, name in enumerate(("1", "2", "3", "m")):
        art(pixels, menu[f"button/timg/tt_class_kinoko_{name}.tpl"], 144 + 28*i, 96, 28, 28)
    metrics = bytes(widths).ljust(96, b"\0")
    text = b"".join(label.ljust(64, b"\0") for label in strings)
    header = b"WCCUPUI9" + bytes(8)
    stills = drift_stills(source.parent.parent / "thp" / "button" / "drift_select.thp")
    pixels[95 * WIDTH + 511] = 0xffff
    metadata = header + metrics + text
    encode = lambda: struct.pack("<" + "H" * len(pixels), *pixels)
    output.write_bytes(metadata + encode() + stills)
    rail_w, rail_h, rail = texture(menu["bg/timg/tt_go_obi_top_waku.tpl"])
    ok_texture = confirmation_art(menu)
    ok_texture.extend(rail(x*rail_w//128, y*rail_h//8) for y in range(8) for x in range(128))
    art(pixels, menu["button/timg/tt_pattern_chek_bokashi_32x32.tpl"], 386, 80, 64, 14)
    start_output.write_bytes(b"WCOKGU10" + metadata[8:] + encode() +
                             struct.pack("<" + "H" * len(ok_texture), *ok_texture))
    for ident, name in enumerate(DRIVERS):
        art(pixels, menu[f"button/timg/tt_{name}_64x64.tpl"],
            144 + ident % 12 * 30, 96 + ident // 12 * 16, 24, 16)
    driver_text = [labels[3402], labels[2001].removeprefix("←")]
    driver_text.extend(labels[9000 + ident] for ident in range(len(DRIVERS)))
    driver_text = b"".join(label.encode("ascii").ljust(64, b"\0") for label in driver_text)
    driver_output.write_bytes(b"WCDRVU10" + bytes(8) + metrics +
                              driver_text.ljust(len(text), b"\0") + encode() + stills)
    kart_labels = [labels[3403], labels[2001].removeprefix("←")]
    kart_labels.extend(labels[i] for i in range(3311, 3318))
    kart_labels.extend(labels[9100 + i if i < 18 else 9132 + i] for i in range(36))
    if any(len(label.encode("ascii")) >= 64 for label in kart_labels):
        raise ValueError("unexpected Kart label length")
    art(pixels, menu["control/timg/tt_ability_graph_00.tpl"], 266, 80, 96, 8)
    art(pixels, menu["control/timg/tt_window_vol1.tpl"], 368, 80, 8, 8)
    # Kart and bike IDs advance by weight within each row in KartSelect.
    for kind, vehicle in enumerate(("kart", "bike")):
        for row, suffix in enumerate(("df", "a", "b", "c", "d", "e")):
            for weight, prefix in enumerate("sml"):
                ident = kind * 18 + row * 3 + weight
                name = f"control/timg/st_{prefix}{suffix}_{vehicle}.tpl"
                art(pixels, menu[name], 144 + ident % 18 * 20, 96 + ident // 18 * 16, 20, 16)
    kart_text = b"".join(label.encode("ascii").ljust(64, b"\0") for label in kart_labels)
    graph = bytes(menu["parameter/machine_para.bin"])
    if len(graph) != (27 + 36) * 7 * 2:
        raise ValueError("unexpected Kart stat table size")
    kart_data = (b"WCSTAT01" + graph).ljust(len(stills), b"\0")
    kart_output.write_bytes(b"WCKRTU10" + bytes(8) + metrics +
                            kart_text.ljust(len(text), b"\0") + encode() + kart_data)
    title = read_archive(source / "Title.szs")
    art(pixels, title["button/timg/tt_license_icon_004.tpl"], 266, 80, 184, 48)
    art(pixels, title["button/timg/tt_open_icon_option_000.tpl"], 452, 48, 44, 40)
    cup_names = ("kinoko", "flower", "star", "oukan", "koura", "banana", "hatena", "thunder")
    for i, name in enumerate(cup_names):
        art(pixels, title[f"button/timg/tt_cup_icon_lisense_{name}.tpl"], 144 + i*14, 98, 14, 14)
    licence_labels = [labels[i].removeprefix("←") for i in (2104, 2001, 6017, 7000, 3414)]
    licence_text = b"".join(label.encode("ascii").ljust(64, b"\0") for label in licence_labels)
    licence_output.write_bytes(b"WCLICUI9" + bytes(8) + metrics +
                               licence_text.ljust(len(text), b"\0") + encode() + stills)
    art(pixels, title["button/timg/tt_mii_matuoka_64x64.tpl"], 452, 48, 44, 40)
    mii_labels = [labels[i].removeprefix("←") for i in (2201, 2001, 2202, 2203)]
    mii_text = b"".join(label.encode("ascii").ljust(64, b"\0") for label in mii_labels)
    mii_output.write_bytes(b"WCMIIUI9" + bytes(8) + metrics +
                           mii_text.ljust(len(text), b"\0") + encode() + stills)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ui_directory", type=Path)
    parser.add_argument("icons", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("driver_output", type=Path)
    parser.add_argument("kart_output", type=Path)
    parser.add_argument("licence_output", type=Path)
    parser.add_argument("mii_output", type=Path)
    parser.add_argument("start_output", type=Path)
    args = parser.parse_args()
    pack(args.ui_directory, args.icons, args.output, args.driver_output, args.kart_output, args.licence_output, args.mii_output, args.start_output)
