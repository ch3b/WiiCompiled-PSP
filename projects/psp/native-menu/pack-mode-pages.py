"""Cook the supplied Main Menu and Single Player 2D panes for the PSP GU."""
import argparse
from functools import cache
import math
from pathlib import Path
import runpy
import struct
import subprocess
from tempfile import TemporaryDirectory

_here = Path(__file__).parent
_cup = runpy.run_path(str(_here / "pack-cup-page.py"))
_licence = runpy.run_path(str(_here / "pack-licence.py"))
_source = runpy.run_path(str(_here / "wii-ui-source.py"))
extract, messages = (_cup[name] for name in ("extract", "messages"))
bake_label, chunks, controls, pane, pane_transforms, picture, raster, text_material = (
    _source[name] for name in ("bake_label", "chunks", "controls", "pane", "pane_transforms",
                               "picture", "raster", "text_material")
)

WIDTH, HEIGHT = 512, 256
HEADER = 192
STATE_HEADER = 640
IDENTITY = (0, 0, 1, 1)
DISABLED_OPACITY = .42
MAIN_BUTTONS = (
    ("Single", "w072_title_large_1parts", (b"ButtonSingle",), ((0, 0, .5, .5),), (2301,)),
    ("Multi", "w067_title_large_3parts", (b"ButtonMulti2P", b"ButtonMulti3P", b"ButtonMulti4P"),
     ((.5, 0, 2 / 3, .5), (2 / 3, 0, 5 / 6, .5), (5 / 6, 0, 1, .5)), (2302, 2303, 2304)),
    ("Wifi", "w071_title_large_2parts", (b"ButtonWifi1P", b"ButtonWifi2P"),
     ((0, .5, .25, 1), (.25, .5, .5, 1)), (2301, 2302)),
    ("Channel", "w072_title_large_1parts", (b"ButtonChannel",), ((.5, .5, 1, 1),), (2300,)),
)
CLASS_CONTROLS = (b"Button50cc", b"Button100cc", b"Button150cc", b"ButtonMirror")
CLASS_ICONS = (b"kinoko_1", b"kinoko_2", b"kinoko_3", b"kinoko_m")
CLASS_VARIANTS = (0, 0, 1, 2, 3)


def compose(parent, local):
    x, y, sx, sy = parent
    u, v, su, sv = local
    return x + sx * u, y + sy * v, sx * su, sy * sv


def over(dst, src):
    alpha = src >> 12
    if alpha == 0:
        return dst
    if alpha == 15:
        return src
    base = (dst >> 12) * (15 - alpha) / 15
    total = alpha + base
    return (round(total) << 12) | sum(
        round(((src >> shift & 15) * alpha + (dst >> shift & 15) * base) / total) << shift
        for shift in (0, 4, 8)
    )


def rim(layer, inside):
    """Keep the part of a frame pane outside the nearer movie panes."""
    (x, y, w, h), uv, tev, colors, image, wrap, opacity = layer
    left, top, width, height = inside
    u = min(1, max(0, (left - x) / w))
    v = min(1, max(0, (y - top) / h))
    right = min(1, max(0, (left + width - x) / w))
    bottom = min(1, max(0, (y - top + height) / h))

    def corners(values, stride, bounds):
        u0, v0, u1, v1 = bounds
        for a, b in ((u0, v0), (u1, v0), (u0, v1), (u1, v1)):
            for c in range(stride):
                yield (1 - b) * ((1 - a) * values[c] + a * values[stride + c]) + (
                    b * ((1 - a) * values[2 * stride + c] + a * values[3 * stride + c]))

    for bounds in ((0, 0, 1, v), (0, bottom, 1, 1), (0, v, u, bottom), (right, v, 1, bottom)):
        u0, v0, u1, v1 = bounds
        if u0 < u1 and v0 < v1:
            yield ((x + u0 * w, y - v0 * h, (u1 - u0) * w, (v1 - v0) * h),
                   tuple(corners(uv, 2, bounds)), tev, tuple(corners(colors, 4, bounds)),
                   image, wrap, opacity)


class Page:
    def __init__(self, canvas_w, canvas_h, image_w, fonts):
        self.bounds = (-image_w / 2, canvas_h / 2, image_w, canvas_h)
        self.control_scale = (image_w / canvas_w, 1)
        self.fonts = fonts
        self.films = []
        self.underlay = []
        self.layers = []
        self.labels = []
        self.centers = []

    def mark(self):
        return len(self.underlay), len(self.layers), len(self.labels), len(self.films)

    def dim_since(self, mark):
        for layers, start in zip((self.underlay, self.layers), mark[:2], strict=True):
            layers[start:] = [(*layer[:-1], layer[-1] * DISABLED_OPACITY) for layer in layers[start:]]
        self.labels[mark[2]:] = [(*label[:-1], label[-1] * DISABLED_OPACITY)
                                 for label in self.labels[mark[2]:]]
        self.films[mark[3]:] = [(*film[:8], *(round(alpha * DISABLED_OPACITY) for alpha in film[8:]))
                                for film in self.films[mark[3]:]]

    def on_canvas(self, transform):
        x, y, sx, sy = transform
        return x * self.control_scale[0], y, sx, sy

    def pixels(self, bounds, width=WIDTH, height=HEIGHT):
        x, y, w, h = bounds
        left, top, region_w, region_h = self.bounds
        return ((x - left) * width / region_w, (top - y) * height / region_h,
                w * width / region_w, h * height / region_h)

    def layout(self, archive, path, transform, names):
        layout = archive[path]
        transforms = pane_transforms(layout)
        prefix = path.split("/", 1)[0] + "/timg/"
        return [picture(layout, archive, prefix, name, compose(transform, transforms[name]))
                for name in names]

    def movie(self, archive, path, transform, name, crop):
        layer, = self.layout(archive, path, transform, (name,))
        self.films.append((*self.pixels(layer[0], 480, 272), *crop,
                           *(round(alpha * layer[6]) for alpha in layer[3][3::4])))
        return layer[0]

    def frame(self, archive, path, transform, inside):
        for layer in self.layout(archive, path, transform, (b"shadow", b"fuchi_black", b"fuchi_pattern")):
            self.layers.extend(rim(layer, inside))

    def text(self, archive, path, transform, name, label, style=None):
        if label:
            layout = archive[path]
            location = compose(transform, pane_transforms(layout)[name])
            self.labels.append((layout, name, location, label, style, 1))

    def draw_text(self, output, layout, name, location, label, style, opacity, *, font_override=None, extension_font=None, allow_rotation=False, alpha_override=None):
        record, (_, _, _, _, pane_w, pane_h) = pane(layout, name, allow_rotation=allow_rotation)
        alpha = record[2] if alpha_override is None else alpha_override
        x, y, sx, sy = location
        x, y, _, _ = self.pixels((x, y, 0, 0))
        fw, fh, _, spacing = struct.unpack_from(">4f", record, 92)
        _, _, fw_px, fh_px = self.pixels((0, 0, fw * sx, fh * sy))
        _, _, pw_px, ph_px = self.pixels((0, 0, pane_w * sx, pane_h * sy))
        _, _, _, spacing_px = self.pixels((0, 0, 0, spacing * sy))
        fonts = dict(chunks(layout))[b"fnl1"]
        idx = struct.unpack_from(">H", record, 74)[0]
        at = 4 + struct.unpack_from(">I", fonts, 4 + 8 * idx)[0]
        font = self.fonts[bytes(fonts[at:]).split(b"\0", 1)[0].decode("ascii")]
        if font_override is not None:
            font = font_override
        material = list(text_material(layout, record))
        if style:
            for channel, value in style.items():
                material[channel] = value
        horizontal, vertical = divmod(record[76], 3)
        origin_y, origin_x = divmod(record[1], 3)
        lines = []
        lead = []
        scale = 1
        for ch in label:
            if isinstance(ch, float):
                if lead:
                    raise ValueError("expected a line-leading BMG font scale")
                scale = ch
            elif ch == "\n":
                lines.append(("".join(lead), scale))
                lead = []
            else:
                lead.append(ch)
        lines.append(("".join(lead), scale))
        full_height = sum(fh_px * scale for _, scale in lines) + spacing_px * (len(lines) - 1)
        y += (vertical - origin_y) * ph_px / 2 - vertical * full_height / 2
        for line, scale in lines:
            size = (fw_px * scale, fh_px * scale)
            target = [0] * (WIDTH * math.ceil(size[1]))
            try:
                line_w, line_h = bake_label(font, line, size, material, target,
                                            0, 0, WIDTH, len(target) // WIDTH,
                                            extension_font=extension_font)
            except KeyError:
                # The supplied English UI has the common font for the extended alphabet.
                target = [0] * len(target)
                line_w, line_h = bake_label(self.fonts["kart_kanji_font.brfnt"], line,
                                            size, material, target, 0, 0, WIDTH,
                                            len(target) // WIDTH)
            left = round(x + (horizontal - origin_x) * pw_px / 2 - horizontal * line_w / 2)
            top = round(y)
            for row in range(max(0, -top), min(line_h, HEIGHT - top)):
                for col in range(max(0, -left), min(line_w, WIDTH - left)):
                    src = target[row * WIDTH + col]
                    src = (src & 0xfff) | round((src >> 12) * alpha * opacity / 255) << 12
                    dst = (top + row) * WIDTH + left + col
                    output[dst] = over(output[dst], src)
            y += size[1] + spacing_px

    def state(self):
        header = bytearray(STATE_HEADER)
        struct.pack_into("<I", header, 0, len(self.films))
        for index, film in enumerate(self.films):
            struct.pack_into("<8f4B", header, 64 + 36 * index, *film)
        top = raster(self.layers, self.bounds, WIDTH, HEIGHT)
        for label in self.labels:
            self.draw_text(top, *label)
        return header + struct.pack(f"<{len(top)}H", *top)

    def background(self, background):
        if self.underlay:
            bottom = raster(self.underlay, self.bounds, WIDTH, HEIGHT)
            background = [over(base, layer) for base, layer in zip(background, bottom, strict=True)]
        return struct.pack(f"<{len(background)}H", *background)

    def control(self, archive, path, position):
        layout = archive[path]
        touch = b"touch"
        _, (_, _, _, _, width, height) = pane(layout, touch)
        x, y, sx, sy = compose(position, pane_transforms(layout)[touch])
        self.centers.append((x, y, width * sx / 2, height * sy / 2))


def material_keyframe(animation, name):
    clip = dict(chunks(animation))[b"pai1"]
    _, _, count, offsets = struct.unpack_from(">H2xHHI", clip)
    color = {}
    for index in range(count):
        entry = struct.unpack_from(">I", clip, offsets - 8 + 4 * index)[0] - 8
        if bytes(clip[entry:entry + 20]).split(b"\0", 1)[0] != name:
            continue
        for target in range(clip[entry + 20]):
            info = entry + struct.unpack_from(">I", clip, entry + 24 + 4 * target)[0]
            kind, tracks = struct.unpack_from(">4sB", clip, info)
            if kind != b"RLMC":
                continue
            for index in range(tracks):
                track = info + struct.unpack_from(">I", clip, info + 8 + 4 * index)[0]
                material, channel, mode, keys, values = struct.unpack_from(">BBBxH2xI", clip, track)
                if material == 0 and 4 <= channel < 12 and mode == 2 and keys == 1:
                    color[channel - 4] = struct.unpack_from(">f", clip, track + values + 4)[0]
    return color


def first_control(archive, path, name, page):
    return page.on_canvas(next(controls(archive[path], (name,))))


def obi_text(page, title, menu, title_id, help_id):
    control = first_control(title, "bg/ctrl/MenuObiTitleText.brctr", b"MenuObiTitleText", page)
    page.text(title, "bg/blyt/obi_top_text.brlyt", control, b"text", menu[title_id])
    path = "bg/blyt/obi_bottom_message.brlyt"
    page.layers.extend(page.layout(title, path, IDENTITY,
                                   (b"text_base", b"text_base_00", b"text_fuchi", b"text_fuchi_00")))
    page.text(title, path, IDENTITY, b"text", menu[help_id])


def button_visual(archive, layout, style, position, selected):
    path = f"button/anim/{style}_{'select' if selected else 'free'}.brlan"
    anim = archive[path]
    scale = _licence["authored_scale"](anim, target=b"pause_w_null")
    _, (_, _, base_x, base_y, _, _) = pane(archive[layout], b"pause_w_null")
    return compose(position, (0, 0, scale / base_x, scale / base_y)), material_keyframe(anim, b"text")


def main_page(resources, focus):
    title, _, fonts, menu, geometry = resources
    canvas_w, canvas_h, image_w, _ = geometry
    page = Page(canvas_w, canvas_h, image_w, fonts)
    waku = "button/blyt/common_w069_title_large_waku.brlyt"
    focus_id = 0
    for index, (key, style, variants, crops, text_ids) in enumerate(MAIN_BUTTONS):
        mark = page.mark()
        parent = first_control(title, f"button/ctrl/TopMenu{key}Waku.brctr",
                               f"TopMenu{key}Waku".encode("ascii"), page)
        page.underlay.extend(page.layout(title, waku, parent, (b"waku_sha", b"waku_co", b"Picture_00")))
        active_group = focus_id <= focus < focus_id + len(variants)
        state = "select" if active_group else "free"
        anim = title[f"button/anim/common_w069_title_large_waku_{state}.brlan"]
        page.text(title, waku, parent, b"text_sha", menu[2011 + index])
        page.text(title, waku, parent, b"text", menu[2011 + index], material_keyframe(anim, b"text"))
        child = f"button/blyt/common_{style}.brlyt"
        for transform, crop, text_id in zip(controls(title[f"button/ctrl/TopMenu{key}.brctr"], variants),
                                             crops, text_ids, strict=True):
            position = compose(parent, transform)
            page.control(title, child, position)
            position, material = button_visual(title, child, f"common_{style}", position,
                                               focus == focus_id)
            inside = page.movie(title, child, position, b"black_base", crop)
            page.frame(title, child, position, inside)
            page.text(title, child, position, b"text_shadow", menu[text_id])
            page.text(title, child, position, b"text", menu[text_id], material)
            focus_id += 1
        if index:
            page.dim_since(mark)
    mark = page.mark()
    settings = first_control(title, "button/ctrl/FileAdmin.brctr", b"ButtonFileAdmin", page)
    path = "button/blyt/open_icon_lisence.brlyt"
    page.control(title, path, settings)
    page.layers.extend(page.layout(title, path, settings, (b"icon_shadow_00", b"icon", b"mii", b"capsule")))
    for label in (b"text_shadow", b"text"):
        page.text(title, path, settings, label, menu[2015])
    page.dim_since(mark)
    obi_text(page, title, menu, 2018, 2020 + focus)
    return page


def single_page(resources, focus):
    title, single, fonts, menu, geometry = resources
    canvas_w, canvas_h, image_w, _ = geometry
    page = Page(canvas_w, canvas_h, image_w, fonts)

    path = "button/blyt/common_w129_movie_button_single_top.brlyt"
    style = "common_w129_movie_button_single_top"
    variants = (b"ButtonGP", b"ButtonTA", b"ButtonVS", b"ButtonBT", b"ButtonMR")
    positions = list(controls(single["button/ctrl/SingleTop.brctr"], variants))
    # OnExternalButtonSelect crops a selected half-width, half-height part of single_top.thp.
    u, v = (focus % 2) * .5, (focus // 2) * .5
    film_panes = (b"black_base", b"black_base_00", b"black_base_01", b"black_base_02")
    for row, position in enumerate(positions[:4]):
        mark = page.mark()
        page.control(single, path, position)
        visual, material = button_visual(single, path, style, position, focus == row)
        inner = []
        for column, name in enumerate(film_panes):
            crop = (u + column / 8, v + row / 8, u + (column + 1) / 8, v + (row + 1) / 8)
            inner.append(page.movie(single, path, visual, name, crop))
        rear, = page.layout(single, path, visual, (b"black_base_03",))
        left, top, _, height = inner[0]
        x, _, width, _ = rear[0]
        page.frame(single, path, visual, (left, top, x + width - left, height))
        page.layers.append(rear)
        if row != focus:
            page.layers.extend(page.layout(single, path, visual, (b"color_down",)))
        page.text(single, path, visual, b"text_shadow", menu[3000 + row])
        page.text(single, path, visual, b"text", menu[3000 + row], material)
        if row:
            page.dim_since(mark)
    obi_text(page, title, menu, 2011, (3050, 3051, 3052, 3054)[focus])
    return page


def class_switch(page, single, menu):
    position = first_control(single, "control/ctrl/ClassChange.brctr", b"ClassChange", page)
    path = "control/blyt/common_w105_close_text.brlyt"
    layout = single[path]
    record, _ = pane(layout, b"close")
    fw, fh = struct.unpack_from(">2f", record, 92)
    font = page.fonts["kart_kanji_font.brfnt"]
    caption = "".join(menu[3012])
    _, _, fw_px, fh_px = page.pixels((0, 0, fw * position[2], fh * position[3]))
    material = text_material(layout, record)
    text_width, _ = bake_label(font, caption, (fw_px, fh_px), material,
                               [0] * (WIDTH * math.ceil(fh_px)), 0, 0, WIDTH, math.ceil(fh_px))
    # BMG 3012 begins with the Start-control icon for the supplied desktop controller.
    w, h, cw, ch, pixels = _licence["controller_glyph"](page.fonts["tt_kart_extension_font.brfnt"], 0xf05e)
    x, y, sx, sy = position
    _, row_y, _, _ = pane_transforms(layout)[b"close"]
    width, height = fw * sx * w / cw, fh * sy * h / ch
    caption_world = text_width * page.bounds[2] / WIDTH
    place = (x - (caption_world + width) / 2, y + row_y * sy + height / 2, width, height)
    page.layers.append((place, (0, 0, 1, 0, 0, 1, 1, 1), (0, 0, 0, 0, 255, 255, 255, 255),
                        (255,) * 16, (w, h, lambda col, row: pixels[row * w + col]), (0, 0), 1))
    position = (x + width / 2, y, sx, sy)
    for name in (b"close_sha", b"close"):
        page.text(single, path, position, name, caption)


def class_page(resources, focus, count, variant):
    title, single, fonts, menu, geometry = resources
    canvas_w, canvas_h, image_w, _ = geometry
    page = Page(canvas_w, canvas_h, image_w, fonts)
    style = "common_w012_class"
    path = f"button/blyt/{style}.brlyt"
    control = "ClassSelect2" if count == 4 else "ClassSelect"
    positions = list(controls(single[f"button/ctrl/{control}.brctr"], CLASS_CONTROLS))
    mixed = CLASS_VARIANTS[variant]
    for row, position in enumerate(positions[:count]):
        page.control(single, path, position)
        visual, material = button_visual(single, path, style, position, focus == row)
        track = row + (4 if row < 2 and mixed & (1 << row) else 0)
        inside = page.movie(single, path, visual, b"black_base", (0, track / 6, 1, (track + 1) / 6))
        page.frame(single, path, visual, inside)
        icon_pane, = page.layout(single, path, visual, (b"kinoko_set_p",))
        icon_source, = page.layout(single, "button/blyt/class_select_menu_ikinoko4_common.brlyt",
                                   IDENTITY, (CLASS_ICONS[row],))
        if row != focus:
            page.layers.extend(page.layout(single, path, visual, (b"color_down",)))
        page.layers.append((*icon_pane[:4], icon_source[4], *icon_pane[5:]))
        page.text(single, path, visual, b"text_shadow", menu[3006 + track])
        page.text(single, path, visual, b"text", menu[3006 + track], material)
    if variant:
        class_switch(page, single, menu)
    instruction = focus + (4 if focus < 2 and mixed & (1 << focus) else 0)
    obi_text(page, title, menu, 3401, 3060 + instruction)
    return page


def pack(ui, output, single_player, class_rows, *, read_archive=extract):
    title, english_title, fonts = (read_archive(ui / f"{name}.szs") for name in ("Title", "Title_E", "Font"))
    geometry = _licence["backdrop"](english_title, title)
    canvas_w, canvas_h, image_w, background = geometry
    single_mode = single_player or class_rows
    single = read_archive(ui / "MenuSingle.szs") if single_mode else None
    english = read_archive(ui / "MenuSingle_E.szs") if single_mode else english_title
    menu = dict(messages(english["message/Menu.bmg"], keep_scales=True))
    resources = (title, single, fonts, menu, geometry)
    make_page = single_page if single_player else main_page
    count = class_rows or (4 if single_player else 8)
    variants = len(CLASS_VARIANTS) if class_rows else 1
    if class_rows:
        pages = (class_page(resources, focus, count, variant)
                 for variant in range(variants) for focus in range(count))
    else:
        pages = (make_page(resources, focus) for focus in range(count))
    first = next(pages)
    if single_mode:
        layers = first.layout(single, "bg/blyt/bg.brlyt", IDENTITY, (b"black_parts", b"line0"))
        layers.extend(_licence["chrome"](title, canvas_w, image_w))
        background = raster(layers, first.bounds, WIDTH, HEIGHT, opaque=True)
    assert len(first.centers) == count
    header = bytearray(HEADER)
    struct.pack_into("<8sI", header, 0, b"WCCLAS01" if class_rows else b"WCMODE02", count)
    for index, center in enumerate(first.centers):
        struct.pack_into("<4f", header, 16 + 16 * index, *center)
    with output.open("wb") as stream:
        stream.write(header)
        stream.write(first.background(background))
        stream.write(first.state())
        for page in pages:
            stream.write(page.state())


def drift_light_tracks(raw, frames):
    tracks = _source["pane_hermite_tracks"](raw, (b"text_light_01", b"text_light_02"), frames)
    if len(tracks) != 6:
        raise ValueError("unexpected Drift text-light animation")
    return tracks


def pack_drift_light(page, single, labels, positions, path, style):
    prefix = f"button/anim/{style}_text_light"
    tracks = drift_light_tracks(single[f"{prefix}_01_ok.brlan"], 31)
    focused = drift_light_tracks(single[f"{prefix}_02_select.brlan"], 31)
    stopped = drift_light_tracks(single[f"{prefix}_02_stop.brlan"], 10)
    if focused != tracks or any(value for (_, kind, _), keys in stopped.items()
                                if kind == b"RLVC" for _, value, _ in keys):
        raise ValueError("Drift focus animation differs from the shared text-light track")
    atlas_width, atlas_height = 512, 64
    pixels = [0] * (atlas_width * atlas_height)
    header = bytearray()
    u = 0
    lights = (b"text_light_01", b"text_light_02")
    transforms = pane_transforms(single[path])
    for index, (x, y, sx, sy) in enumerate(positions[:2]):
        scale = page.control_scale[0]
        anchor = x * scale, y, sx * scale, sy
        visual, _ = button_visual(single, path, style, anchor, True)
        for name in lights:
            loc = compose(visual, transforms[name])
            flat = [0] * (WIDTH * HEIGHT)
            page.draw_text(flat, single[path], name, loc, labels[3306 + index], None, 1, alpha_override=255)
            used = [at for at, pixel in enumerate(flat) if pixel >> 12]
            xs, ys = zip(*((at % WIDTH, at // WIDTH) for at in used))
            left, top = min(xs), min(ys)
            width, height = max(xs) - left + 1, max(ys) - top + 1
            if u + width > atlas_width or height > atlas_height:
                raise ValueError("Drift confirmation text exceeds the GU atlas")
            cx, cy, _, _ = page.pixels((*loc[:2], 0, 0), 480, 272)
            header.extend(struct.pack("<6f4H", left * 480 / WIDTH, top * 272 / HEIGHT,
                                      width * 480 / WIDTH, height * 272 / HEIGHT, cx, cy,
                                      u, 0, width, height))
            for row in range(height):
                src = (top + row) * WIDTH + left
                dst = row * atlas_width + u
                pixels[dst:dst + width] = flat[src:src + width]
            u += width + 1
    for frame in range(31):
        for name in lights:
            samples = [_source["sample_hermite"](tracks[name, kind, axis], frame)
                       for kind, axis in ((b"RLPA", 6), (b"RLPA", 7), (b"RLVC", 16))]
            header.extend(struct.pack("<3f", *samples))
    return header.ljust(896, b"\0") + struct.pack(f"<{len(pixels)}H", *pixels)


def pack_drift(ui, output, *, read_archive):
    title, title_en, single, single_en, fonts = (
        read_archive(ui / f"{name}.szs")
        for name in ("Title", "Title_E", "MenuSingle", "MenuSingle_E", "Font"))
    labels = dict(messages(single_en["message/Common.bmg"], keep_scales=True))
    labels.update(messages(single_en["message/Menu.bmg"], keep_scales=True))
    width, height, image, _ = _licence["backdrop"](title_en, title)
    positions = list(controls(single["button/ctrl/PadEasy.brctr"],
                              (b"ButtonEasy", b"ButtonNormal", b"ButtonPadMR")))
    style = "common_w110_drift_menu"
    path = f"button/blyt/{style}.brlyt"
    with output.open("wb") as stream:
        stream.write(struct.pack("<8sI", b"WCDRFT02", 2).ljust(HEADER, b"\0"))
        for focus in range(2):
            page = Page(width, height, image, fonts)
            if focus == 0:
                back = page.layout(single, "bg/blyt/bg.brlyt", IDENTITY, (b"black_parts", b"line0"))
                back.extend(_licence["chrome"](title, width, image))
                stream.write(page.background(raster(back, page.bounds, WIDTH, HEIGHT, opaque=True)))
            obi_text(page, title, labels, 3305, 3350 + focus)
            for option, position in enumerate(positions[:2]):
                scale = page.control_scale[0]
                x, y, sx, sy = position
                anchor = x * scale, y, sx * scale, sy
                visual, material = button_visual(single, path, style, anchor, option == focus)
                v = (1 - option) / 2
                inside = page.movie(single, path, visual, b"black_base", (0, v, 1, v + .5))
                page.frame(single, path, visual, inside)
                page.layers.extend(page.layout(single, path, visual, (b"color_down",)) if option != focus else ())
                page.text(single, path, visual, b"text_shadow", labels[3306 + option])
                page.text(single, path, visual, b"text", labels[3306 + option], material)
            stream.write(page.state())
        stream.write(pack_drift_light(page, single, labels, positions, path, style))


def pack_grand_prix_views(ui, output, guest_portraits=None, decoder=None, course_movies=False,
                         *, licence_guest_portraits=None):
    read_archive = cache(extract)
    pack_driver = runpy.run_path(str(_here / "pack-driver-page.py"))["pack"]
    pages = (
        ("main-menu.view", False, None),
        ("single-player.view", True, None),
        ("class-3.view", False, 3),
        ("class-4.view", False, 4),
    )
    output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output) as scratch:
        stage = Path(scratch)
        for filename, single_player, class_rows in pages:
            pack(ui, stage / filename, single_player, class_rows, read_archive=read_archive)
        pack_driver(ui, stage / "driver.view", read_archive=read_archive)
        pack_kart = runpy.run_path(str(_here / "kart-ui-source.py"))["pack_frames"]
        pack_kart(ui, stage / "kart-frames.view", read_archive=read_archive)
        course_page = runpy.run_path(str(_here / "pack-course-page.py"))
        course_page["pack"](ui, stage / "cup.view", read_archive=read_archive)
        course_page["pack_status"](ui, stage / "cup-status.view", read_archive=read_archive)
        if course_movies:
            pack_cup_movie = runpy.run_path(str(_here / "pack-cup-movie.py"))["pack"]
            pack_cup_movie(ui.parent.parent / "thp/course/cup_select.thp", stage)
        with TemporaryDirectory() as intermediate:
            icons = Path(intermediate) / "cup.atlas"
            subprocess.run(["sh", _here / "build-cup-atlas.sh", ui / "MenuSingle.szs", icons],
                           check=True)
            names = ("cup", "driver", "kart", "licence", "mii", "start")
            _cup["pack"](ui, icons, *(stage / f"{name}.ui" for name in names),
                         read_archive=read_archive)
        pack_mii = runpy.run_path(str(_here / "pack-mii-page.py"))["pack"]
        pack_mii(ui, stage / "mii.view", read_archive=read_archive)
        pack_drift(ui, stage / "drift.view", read_archive=read_archive)
        pack_movie = runpy.run_path(str(_here / "pack-menu-movie.py"))["pack"]
        pack_movie(ui.parent.parent / "thp/button/drift_select.thp", stage / "drift.movie")
        if guest_portraits is not None:
            (stage / "guest.view").write_bytes(_licence["guest_portrait_pack"](
                guest_portraits, decoder, licence_guest_portraits))
        for view in stage.iterdir():
            view.replace(output / view.name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ui", type=Path, help="supplied Assets/DATA/files/Scene/UI directory")
    parser.add_argument("output", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--single-player", action="store_true")
    mode.add_argument("--class-rows", type=int, choices=(3, 4))
    mode.add_argument("--batch", action="store_true", help="cook Grand Prix views into an output directory")
    parser.add_argument("--guest-portraits", type=Path, help="WiiCompiled guest capture directory")
    parser.add_argument("--licence-guest-portraits", type=Path, help="WiiCompiled Licence-screen guest captures")
    parser.add_argument("--decode-texture", type=Path, help="native host texture decoder")
    parser.add_argument("--course-movies", action="store_true", help="include all eight course preview videos")
    args = parser.parse_args()
    if args.course_movies and not args.batch:
        parser.error("--course-movies requires --batch")
    if (args.guest_portraits or args.licence_guest_portraits or args.decode_texture) and not (
            args.batch and args.guest_portraits and args.decode_texture):
        parser.error("guest portraits require --batch, --guest-portraits and --decode-texture")
    if args.batch:
        pack_grand_prix_views(args.ui, args.output, args.guest_portraits, args.decode_texture,
                             args.course_movies, licence_guest_portraits=args.licence_guest_portraits)
    else:
        pack(args.ui, args.output, args.single_player, args.class_rows)
