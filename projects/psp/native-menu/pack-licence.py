"""Convert the English WiiCompiled TitleBack and Licence resources for PSP GU."""
import argparse
import math
from pathlib import Path
import runpy
import struct

_cup = runpy.run_path(str(Path(__file__).with_name("pack-cup-page.py")))
extract, sections, texture = (_cup[name] for name in ("extract", "sections", "texture"))
WIDTH, HEIGHT = 512, 256
HEADER = 512


def chunks(data):
    return list(sections(data, *struct.unpack_from(">HH", data, 12)))


def pane(data, name):
    record = next(p for kind, p in chunks(data)
                  if kind in (b"pan1", b"pic1", b"txt1") and bytes(p[4:20]).split(b"\0", 1)[0] == name)
    x, y, _, rx, ry, rz, sx, sy, width, height = struct.unpack_from(">10f", record, 28)
    if rx or ry or rz:
        raise ValueError(f"rotated Licence pane {name!r}")
    return record, (x, y, sx, sy, width, height)


def controls(data, expected):
    """Read the first display transform in each named BRCTR variant."""
    offset, strings = struct.unpack_from(">HH", data, 14)
    header, count, size = struct.unpack_from(">HHH", data, offset)
    if count != len(expected) or size < header + 60 * count:
        raise ValueError("unexpected Licence BRCTR variant table")
    for index, name in enumerate(expected):
        record = offset + header + 60 * index
        label = bytes(data[strings + struct.unpack_from(">H", data, record)[0]:]).split(b"\0", 1)[0]
        if label != name:
            raise ValueError(f"expected Licence variant {name!r}, got {label!r}")
        x, y, angle, sx, sy = struct.unpack_from(">5f", data, record + 12)
        if angle:
            raise ValueError("rotated Licence control")
        yield x, y, sx, sy


def pane_transforms(layout):
    transforms = {}
    parents = [(0.0, 0.0, 1.0, 1.0)]
    for kind, p in chunks(layout):
        if kind in (b"pan1", b"pic1", b"txt1"):
            name = bytes(p[4:20]).split(b"\0", 1)[0]
            px, py, psx, psy = parents[-1]
            x, y, _, rx, ry, rz, sx, sy = struct.unpack_from(">8f", p, 28)
            if rx or ry or rz:
                raise ValueError(f"rotated Licence pane {name!r}")
            last = (px + x * psx, py + y * psy, psx * sx, psy * sy)
            transforms[name] = last
        elif kind == b"pas1":
            parents.append(last)
        elif kind == b"pae1":
            parents.pop()
    return transforms


def picture(layout, textures, prefix, name, transform):
    p, (_, _, _, _, w, h) = pane(layout, name)
    x, y, sx, sy = transform
    w, h = w * sx, h * sy
    origin = p[1]
    bounds = (x - w * (origin % 3) / 2, y + h * (origin // 3) / 2, w, h)
    resource = dict(chunks(layout))
    materials = resource[b"mat1"]
    mat = struct.unpack_from(">H", p, 84)[0]
    at = struct.unpack_from(">I", materials, 4 + 4 * mat)[0] - 8
    if p[86] != 1 or (materials[at + 63] & 15) != 1:
        raise ValueError(f"unsupported texture layer {name!r}")
    image, wrap_x, wrap_y = struct.unpack_from(">HBB", materials, at + 64)
    names = resource[b"txl1"]
    index = struct.unpack_from(">I", names, 4 + 8 * image)[0] + 4
    filename = bytes(names[index:]).split(b"\0", 1)[0].decode("ascii")
    uv = struct.unpack_from(">8f", p, 88)
    tev = struct.unpack_from(">8h", materials, at + 20)
    colors = struct.unpack_from(">16B", p, 68)
    return bounds, uv, tev, colors, texture(textures[prefix + filename]), (wrap_x, wrap_y), p[2] / 255


def text_material(layout, record):
    materials = dict(chunks(layout))[b"mat1"]
    mat = struct.unpack_from(">H", record, 72)[0]
    offset = struct.unpack_from(">I", materials, 4 + 4 * mat)[0] - 8
    return struct.unpack_from(">8h", materials, offset + 20)


def raster(layers, rect, width, height, opaque=False):
    def coord(value, size, mode):
        value = int(value * size // 1)
        if mode == 1:
            return value % size
        if mode == 2:
            tile = value % (2 * size)
            return min(tile, 2 * size - tile - 1)
        return min(size - 1, max(0, value))

    result = []
    left, top, area_w, area_h = rect
    for iy in range(height):
        y = top - (iy + 0.5) / height * area_h
        for ix in range(width):
            x = left + (ix + 0.5) / width * area_w
            alpha = float(opaque)
            rgb = [15.0 * alpha] * 3
            for (x0, y0, w, h), uv, tev, colors, (tw, th, sample), (wx, wy), opacity in layers:
                u, v = (x - x0) / w, (y0 - y) / h
                if not (0 <= u < 1 and 0 <= v < 1):
                    continue
                weights = ((1 - u) * (1 - v), u * (1 - v), (1 - u) * v, u * v)
                tx = sum(weights[i] * uv[2 * i] for i in range(4))
                ty = sum(weights[i] * uv[2 * i + 1] for i in range(4))
                p = sample(coord(tx, tw, wx), coord(ty, th, wy))
                mapped = [min(255, max(0, tev[c] + (tev[c + 4] - tev[c]) *
                                       ((p >> (4 * c)) & 15) / 15)) for c in range(4)]
                modulate = [sum(weights[i] * colors[4 * i + c] for i in range(4)) / 255 for c in range(4)]
                a = opacity * mapped[3] * modulate[3] / 255
                for c in range(3):
                    rgb[c] = rgb[c] * (1 - a) + mapped[c] / 17 * modulate[c] * a
                alpha = alpha * (1 - a) + a
            result.append((round(15 * alpha) << 12) |
                          (sum(round(value / alpha) << (c * 4) for c, value in enumerate(rgb)) if alpha else 0))
    return result


def backdrop(english):
    layout = english["title/blyt/title_boke.brlyt"]
    canvas = pane(layout, b"RootPane")[1]
    transforms = pane_transforms(layout)
    layers = [picture(layout, english, "title/timg/", name, transforms[name])
              for name in (b"title", b"chara", b"line")]
    # Use the original widescreen image extent and vertical canvas coordinates.
    image_width, canvas_height = layers[0][0][2], canvas[5]
    pixels = raster(layers, (-image_width / 2, canvas_height / 2, image_width, canvas_height),
                    WIDTH, HEIGHT, opaque=True)
    return canvas[4], canvas_height, image_width, pixels


def authored_scale(data):
    clip = dict(chunks(data))[b"pai1"]
    _, _, count, offsets = struct.unpack_from(">H2xHHI", clip)
    for i in range(count):
        target = struct.unpack_from(">I", clip, offsets - 8 + 4 * i)[0] - 8
        if bytes(clip[target:target + 20]).split(b"\0", 1)[0] != b"null_all":
            continue
        info = target + struct.unpack_from(">I", clip, target + 24)[0]
        if bytes(clip[info:info + 4]) == b"RLPA":
            track = info + struct.unpack_from(">I", clip, info + 8)[0]
            _, kind, mode, keys, key = struct.unpack_from(">BBBxH2xI", clip, track)
            if (kind, mode, keys) == (6, 2, 1):
                return struct.unpack_from(">f", clip, track + key + 4)[0]
    raise ValueError("missing authored Licence focus scale")


def new_glyphs(font, art, label, material):
    resource = dict(chunks(font))
    cell_w, cell_h, _, _, sheet_bytes, sheets, fmt, cols, rows, sheet_w, _, sheet = struct.unpack_from(
        ">4BI6HI", resource[b"TGLP"])
    cmap = resource[b"CMAP"]
    if fmt != 2 or struct.unpack_from(">H", cmap, 4)[0] != 2:
        raise ValueError("unexpected source font for the Licence NEW pane")
    count = struct.unpack_from(">H", cmap, 12)[0]
    indices = dict(struct.iter_unpack(">HH", cmap[14:14 + 4 * count]))
    cwdh = resource[b"CWDH"]
    first, last = struct.unpack_from(">HH", cwdh)
    advances = []
    for i, letter in enumerate(label):
        glyph = indices[ord(letter)]
        if not first <= glyph <= last:
            raise ValueError("missing Licence glyph advance")
        left, inner, advance = struct.unpack_from(">bBB", cwdh, 8 + 3 * (glyph - first))
        advances.append(advance / cell_w)
        sheet_index, cell = divmod(glyph, cols * rows)
        if sheet_index >= sheets:
            raise ValueError("missing source Licence font sheet")
        x0 = (cell_w + 1) * (cell % cols) + 1
        y0 = (cell_h + 1) * (cell // cols) + 1
        for y in range(16):
            sy = min(cell_h - 1, int((y + .5) * cell_h / 16))
            for x in range(16):
                sx = int((x + .5) * cell_w / 16) - left
                if 0 <= sx < inner:
                    at = _cup["texel"](font, sheet + sheet_index * sheet_bytes, sheet_w,
                                       x0 + sx, y0 + sy, 8, 4, 1)
                    sample = font[at]
                    channels = (sample & 15,) * 3 + (sample >> 4,)
                    pixel = 0
                    for c, channel in enumerate(channels):
                        value = material[c] + (material[c + 4] - material[c]) * channel / 15
                        pixel |= round(min(255, max(0, value)) / 17) << (4 * c)
                    art[(128 + y) * WIDTH + 256 + i * 16 + x] = pixel
    return advances


def bake_label(font, label, font_size, material, art, x, y):
    """Evaluate the source BRFNT glyphs and pane material at PSP pixel size."""
    resource = dict(chunks(font))
    cw, ch, _, _, sheet_bytes, sheets, fmt, cols, rows, sheet_w, _, sheet = struct.unpack_from(
        ">4BI6HI", resource[b"TGLP"])
    if fmt != 2:
        raise ValueError("expected an IA4 English bitmap font")
    indices = {}
    for kind, cmap in chunks(font):
        if kind != b"CMAP":
            continue
        first, last, method = struct.unpack_from(">HHH", cmap)
        if method == 0:
            start = struct.unpack_from(">H", cmap, 12)[0]
            indices.update((c, start + c - first) for c in range(first, last + 1))
        elif method == 2:
            n = struct.unpack_from(">H", cmap, 12)[0]
            indices.update(struct.iter_unpack(">HH", cmap[14:14 + 4 * n]))
    cwdh = resource[b"CWDH"]
    first, last = struct.unpack_from(">HH", cwdh)
    sx, sy = font_size[0] / cw, font_size[1] / ch
    height = math.ceil(font_size[1])
    if not 0 < height <= 32:
        raise ValueError("Licence label exceeds its atlas row")
    cursor = 0.0
    width = 0
    for letter in label:
        glyph = indices[ord(letter)]
        if not first <= glyph <= last:
            raise ValueError(f"no BRFNT metrics for {letter!r}")
        left, inner, advance = struct.unpack_from(">bBB", cwdh, 8 + 3 * (glyph - first))
        sheet_index, cell = divmod(glyph, cols * rows)
        if sheet_index >= sheets:
            raise ValueError("missing BRFNT sheet")
        start_x = (cw + 1) * (cell % cols) + 1
        start_y = (ch + 1) * (cell // cols) + 1
        if letter != " ":
            start = max(0, math.ceil(cursor + left * sx - 0.5))
            end = math.ceil(cursor + (left + inner) * sx - 0.5)
            if x + end > WIDTH or y + height > HEIGHT:
                raise ValueError("Licence label exceeds its atlas")
            for iy in range(height):
                py = min(ch - 1, int((iy + 0.5) / sy))
                for ix in range(start, end):
                    px = min(inner - 1, max(0, int((ix + 0.5 - cursor) / sx) - left))
                    at = _cup["texel"](font, sheet + sheet_index * sheet_bytes, sheet_w,
                                       start_x + px, start_y + py, 8, 4, 1)
                    value = font[at]
                    samples = (value & 15,) * 3 + (value >> 4,)
                    mapped = [material[i] + (material[i + 4] - material[i]) * channel / 15
                              for i, channel in enumerate(samples)]
                    color = sum(round(min(255, max(0, c)) / 17) << (4 * i)
                                for i, c in enumerate(mapped))
                    art[(y + iy) * WIDTH + x + ix] = color
            width = max(width, end)
        cursor += advance * sx
    return max(width, math.ceil(cursor)), height


def pack(ui, out):
    title, english = (extract(ui / f"{name}.szs") for name in ("Title", "Title_E"))
    fonts = extract(ui / "Font.szs")
    width, height, image_width, background = backdrop(english)
    top, bottom = [title[f"button/blyt/common_w076_license_icon_tex_{p}.brlyt"] for p in ("top", "bottom")]
    _, frame = pane(top, b"waku")
    active, inactive = [authored_scale(title[f"button/anim/common_w076_license_icon_tex_top_{key}.brlan"])
                        for key in ("select", "free")]
    geometry = [width, height, image_width, frame[4], frame[5], active, inactive]
    for layout, control, ids in ((top, "T", (b"License0", b"License1")),
                                 (bottom, "B", (b"License2", b"License3"))):
        _, parent = pane(layout, b"null_all")
        _, face = pane(layout, b"waku")
        for point in controls(title[f"button/ctrl/LicenseSelect{control}.brctr"], ids):
            geometry.extend((*point, *parent[:2], *face[:2]))
    for name in (b"new", b"player", b"class_50"):
        record, coords = pane(top, name)
        font_width, font_height = struct.unpack_from(">2f", record, 92)
        geometry.extend((coords[0] - frame[0], coords[1] - frame[1],
                         font_width * coords[2], font_height * coords[3]))
    geometry.extend(next(controls(title["button/ctrl/LicenseSelectS.brctr"], (b"Option",))))
    option = title["button/blyt/open_icon_option.brlyt"]
    option_transforms = pane_transforms(option)
    for name in (b"icon", b"capsule", b"text"):
        record, coords = pane(option, name)
        x, y, sx, sy = option_transforms[name]
        w, h = struct.unpack_from(">2f", record, 92) if name == b"text" else coords[4:6]
        geometry.extend((x, y, w * sx, h * sy))

    art = [0] * (WIDTH * HEIGHT)
    face_w, face_h = int(frame[4]), int(frame[5])
    panes = [picture(top, title, "button/timg/", name, pane(top, name)[1][:4])
             for name in (b"fuchi_pattern2", b"waku", b"player_base", b"number_base", b"mii_base")]
    face = raster(panes, (frame[0] - face_w / 2, frame[1] + face_h / 2, face_w, face_h), face_w, face_h)
    for row in range(face_h):
        art[row * WIDTH:row * WIDTH + face_w] = face[row * face_w:(row + 1) * face_w]
    for name, x in (("tt_open_icon_option_000", 256), ("tt_glass_sphere_sono3", 384)):
        w, h, sample = texture(title[f"button/timg/{name}.tpl"])
        for row in range(h):
            art[row * WIDTH + x:row * WIDTH + x + w] = [sample(col, row) for col in range(w)]
    new = dict(_cup["messages"](english["message/Menu.bmg"]))[6017]
    if len(new) != 3:
        raise ValueError("unexpected English Licence NEW text")
    material = text_material(top, pane(top, b"new")[0])
    geometry.extend(new_glyphs(fonts["tt_kart_font_rodan_ntlg_pro_b.brfnt"], art, new, material))
    messages = dict(_cup["messages"](english["message/Common.bmg"]))
    messages.update(_cup["messages"](english["message/Menu.bmg"]))
    fallback = fonts["kart_kanji_font.brfnt"]
    for path, label, x, y, scale in (
        ("bg/blyt/obi_top_text.brlyt", messages[2104], 256, 160, 1.0),
        ("button/blyt/open_icon_option.brlyt", messages[7000], 256, 192, 0.8 * 1.2),
        ("button/blyt/common_w008_back.brlyt", messages[2001].removeprefix("←"), 256, 224, 1.0),
    ):
        layout = title[path]
        record, _ = pane(layout, b"text")
        fw, fh = struct.unpack_from(">2f", record, 92)
        geometry.extend(bake_label(fallback, label, (fw * 480 / image_width * scale,
                                                   fh * 272 / height * scale),
                                   text_material(layout, record), art, x, y))
    header = (b"WCLCV001" + struct.pack("<" + "f" * len(geometry), *geometry)).ljust(HEADER, b"\0")
    with out.open("wb") as file:
        file.write(header)
        for pixels in (background, art):
            file.write(struct.pack("<" + "H" * len(pixels), *pixels))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ui_directory", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    pack(args.ui_directory, args.output)
