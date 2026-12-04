"""Read supplied NW4R pane, material and font data for native PSP menu cooking."""
import math
from pathlib import Path
import runpy
import struct

_cup = runpy.run_path(str(Path(__file__).with_name("pack-cup-page.py")))
sections, texture, texel = (_cup[name] for name in ("sections", "texture", "texel"))


def chunks(data):
    return list(sections(data, *struct.unpack_from(">HH", data, 12)))


def pane_hermite_tracks(animation, panes, expected_frames):
    """Read the selected pane channels from an NW4R pane animation."""
    clip = dict(chunks(animation))[b"pai1"]
    frames = struct.unpack_from(">H", clip)[0]
    count, offsets = struct.unpack_from(">HI", clip, 6)
    if frames != expected_frames:
        raise ValueError(f"expected {expected_frames} animation frames, got {frames}")
    tracks = {}
    for index in range(count):
        entry = struct.unpack_from(">I", clip, offsets - 8 + 4 * index)[0] - 8
        name = bytes(clip[entry:entry + 20]).split(b"\0", 1)[0]
        if name not in panes:
            continue
        for target in range(clip[entry + 20]):
            info = entry + struct.unpack_from(">I", clip, entry + 24 + 4 * target)[0]
            kind, channels = struct.unpack_from(">4sB", clip, info)
            for channel in range(channels):
                track = info + struct.unpack_from(">I", clip, info + 8 + 4 * channel)[0]
                material, axis, mode, count_keys, values = struct.unpack_from(">BBBxH2xI", clip, track)
                if material or mode != 2 or not count_keys:
                    raise ValueError(f"unexpected Hermite channel in pane {name!r}")
                tracks[name, kind, axis] = tuple(struct.unpack_from(">3f", clip, track + values + 12 * i)
                                                for i in range(count_keys))
    return tracks


def sample_hermite(keys, frame):
    if frame <= keys[0][0]:
        return keys[0][1]
    if frame >= keys[-1][0]:
        return keys[-1][1]
    left = max(index for index, key in enumerate(keys) if key[0] <= frame)
    x0, y0, slope0 = keys[left]
    x1, y1, slope1 = keys[left + 1]
    delta = x1 - x0
    t = (frame - x0) / delta
    inv = 1 - t
    return ((1 + 2*t) * inv*inv * y0 + t * inv*inv * delta * slope0
            + t*t * (3 - 2*t) * y1 + t*t * (t - 1) * delta * slope1)


def pane(data, name, *, allow_rotation=False):
    record = next(p for kind, p in chunks(data)
                  if kind in (b"pan1", b"pic1", b"txt1", b"bnd1") and bytes(p[4:20]).split(b"\0", 1)[0] == name)
    x, y, _, rx, ry, rz, sx, sy, width, height = struct.unpack_from(">10f", record, 28)
    if (rx or ry or rz) and not allow_rotation:
        raise ValueError(f"rotated menu pane {name!r}")
    return record, (x, y, sx, sy, width, height)


def controls(data, expected):
    """Read the first display transform in each named BRCTR variant."""
    offset, strings = struct.unpack_from(">HH", data, 14)
    header, count, size = struct.unpack_from(">HHH", data, offset)
    if count != len(expected) or size < header + 60 * count:
        raise ValueError("unexpected menu BRCTR variant table")
    for index, name in enumerate(expected):
        record = offset + header + 60 * index
        label = bytes(data[strings + struct.unpack_from(">H", data, record)[0]:]).split(b"\0", 1)[0]
        if label != name:
            raise ValueError(f"expected menu variant {name!r}, got {label!r}")
        x, y, _, sx, sy = struct.unpack_from(">5f", data, record + 12)
        yield x, y, sx, sy


def pane_transforms(layout, *, scales=None):
    transforms = {}
    parents = [(0.0, 0.0, 1.0, 1.0)]
    for kind, p in chunks(layout):
        if kind in (b"pan1", b"pic1", b"txt1", b"bnd1"):
            name = bytes(p[4:20]).split(b"\0", 1)[0]
            px, py, psx, psy = parents[-1]
            x, y, _, rx, ry, rz, sx, sy = struct.unpack_from(">8f", p, 28)
            if rx or ry or rz:
                raise ValueError(f"rotated menu pane {name!r}")
            if scales is not None and name in scales:
                sx, sy = scales[name]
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


def bake_label(font, label, font_size, material, art, x, y, atlas_width, atlas_height, *, extension_font=None):
    """Evaluate the source BRFNT glyphs and pane material at PSP pixel size."""
    if not 0 <= x < atlas_width or not 0 <= y < atlas_height or len(art) != atlas_width * atlas_height:
        raise ValueError("invalid target for the menu label")
    resource = dict(chunks(font))
    if extension_font is not None:
        extension = dict(chunks(extension_font))
        ecw, ech, _, _, sheet_bytes_ext, sheets_ext, efmt, ecols, erows, ewidth, _, ebase = struct.unpack_from(
            ">4BI6HI", extension[b"TGLP"])
        if efmt != 5 or ech != struct.unpack_from(">B", resource[b"TGLP"], 1)[0]:
            raise ValueError("unexpected menu extension font sheet")
        ecmap = extension[b"CMAP"]
        entries = struct.unpack_from(">H", ecmap, 12)[0]
        extension_indices = dict(struct.iter_unpack(">HH", ecmap[14:14 + 4 * entries]))
        extension_metrics = extension[b"CWDH"]
        extension_first, extension_last = struct.unpack_from(">HH", extension_metrics)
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
        elif method == 1:
            entries = struct.unpack_from(f">{last - first + 1}H", cmap, 12)
            indices.update((first + i, glyph) for i, glyph in enumerate(entries) if glyph != 0xffff)
        elif method == 2:
            n = struct.unpack_from(">H", cmap, 12)[0]
            indices.update(struct.iter_unpack(">HH", cmap[14:14 + 4 * n]))
    cwdh = resource[b"CWDH"]
    first, last = struct.unpack_from(">HH", cwdh)
    sx, sy = font_size[0] / cw, font_size[1] / ch
    height = math.ceil(font_size[1])
    if not 0 < height <= atlas_height - y:
        raise ValueError("label exceeds its atlas height")
    cursor = 0.0
    width = 0
    for letter in label:
        code = ord(letter)
        if extension_font is not None and code in extension_indices:
            glyph = extension_indices[code]
            if not extension_first <= glyph <= extension_last:
                raise ValueError("no extension glyph metrics")
            left, inner, advance = struct.unpack_from(">bBB", extension_metrics, 8 + 3 * (glyph - extension_first))
            ext_scale = font_size[0] / ecw
            sheet_index, cell = divmod(glyph, ecols * erows)
            if sheet_index >= sheets_ext:
                raise ValueError("missing extension glyph sheet")
            source_x = (ecw + 1) * (cell % ecols) + 1
            source_y = (ech + 1) * (cell // ecols) + 1
            start = max(0, math.ceil(cursor + left * ext_scale - 0.5))
            end = math.ceil(cursor + (left + inner) * ext_scale - 0.5)
            if x + end > atlas_width:
                raise ValueError("menu extension glyph exceeds its atlas")
            for iy in range(height):
                py = min(ech - 1, int((iy + 0.5) / sy))
                for ix in range(start, end):
                    px = min(inner - 1, max(0, int((ix + 0.5 - cursor) / ext_scale) - left))
                    at = texel(extension_font, ebase + sheet_index * sheet_bytes_ext, ewidth,
                               source_x + px, source_y + py, 4, 4, 2)
                    color = _cup["rgb5a3_to_4444"](struct.unpack_from(">H", extension_font, at)[0])
                    art[(y + iy) * atlas_width + x + ix] = color
            width = max(width, end)
            cursor += advance * ext_scale
            continue
        glyph = indices[code]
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
            if x + end > atlas_width:
                raise ValueError("menu label exceeds its atlas")
            for iy in range(height):
                py = min(ch - 1, int((iy + 0.5) / sy))
                for ix in range(start, end):
                    px = min(inner - 1, max(0, int((ix + 0.5 - cursor) / sx) - left))
                    at = texel(font, sheet + sheet_index * sheet_bytes, sheet_w,
                               start_x + px, start_y + py, 8, 4, 1)
                    value = font[at]
                    samples = (value & 15,) * 3 + (value >> 4,)
                    mapped = [material[i] + (material[i + 4] - material[i]) * channel / 15
                              for i, channel in enumerate(samples)]
                    color = sum(round(min(255, max(0, c)) / 17) << (4 * i)
                                for i, c in enumerate(mapped))
                    art[(y + iy) * atlas_width + x + ix] = color
            width = max(width, end)
        cursor += advance * sx
    width = max(width, math.ceil(cursor))
    if x + width > atlas_width:
        raise ValueError("label exceeds its atlas width")
    return width, height
