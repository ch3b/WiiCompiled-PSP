"""Cook the supplied Main Menu and Single Player 2D panes for the PSP GU."""
import argparse
import math
from pathlib import Path
import runpy
import struct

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
MAIN_BUTTONS = (
    ("Single", "w072_title_large_1parts", (b"ButtonSingle",), ((0, 0, .5, .5),), (2301,)),
    ("Multi", "w067_title_large_3parts", (b"ButtonMulti2P", b"ButtonMulti3P", b"ButtonMulti4P"),
     ((.5, 0, 2 / 3, .5), (2 / 3, 0, 5 / 6, .5), (5 / 6, 0, 1, .5)), (2302, 2303, 2304)),
    ("Wifi", "w071_title_large_2parts", (b"ButtonWifi1P", b"ButtonWifi2P"),
     ((0, .5, .25, 1), (.25, .5, .5, 1)), (2301, 2302)),
    ("Channel", "w072_title_large_1parts", (b"ButtonChannel",), ((.5, .5, 1, 1),), (2300,)),
)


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
            self.labels.append((layout, name, location, label, style))

    def draw_text(self, output, layout, name, location, label, style):
        record, (_, _, _, _, pane_w, pane_h) = pane(layout, name)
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
                                            0, 0, WIDTH, len(target) // WIDTH)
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
                    src = (src & 0xfff) | round((src >> 12) * record[2] / 255) << 12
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
    settings = first_control(title, "button/ctrl/FileAdmin.brctr", b"ButtonFileAdmin", page)
    path = "button/blyt/open_icon_lisence.brlyt"
    page.control(title, path, settings)
    page.layers.extend(page.layout(title, path, settings, (b"icon_shadow_00", b"icon", b"mii", b"capsule")))
    for label in (b"text_shadow", b"text"):
        page.text(title, path, settings, label, menu[2015])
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
    obi_text(page, title, menu, 2011, (3050, 3051, 3052, 3054)[focus])
    return page


def pack(ui, output, single_player):
    title, english_title, fonts = (extract(ui / f"{name}.szs") for name in ("Title", "Title_E", "Font"))
    geometry = _licence["backdrop"](english_title, title)
    canvas_w, canvas_h, image_w, background = geometry
    single = extract(ui / "MenuSingle.szs") if single_player else None
    english = extract(ui / "MenuSingle_E.szs") if single_player else english_title
    menu = dict(messages(english["message/Menu.bmg"], keep_scales=True))
    resources = (title, single, fonts, menu, geometry)
    make_page = single_page if single_player else main_page
    count = 4 if single_player else 8
    first = make_page(resources, 0)
    if single_player:
        layers = first.layout(single, "bg/blyt/bg.brlyt", IDENTITY, (b"black_parts", b"line0"))
        layers.extend(_licence["chrome"](title, canvas_w, image_w))
        background = raster(layers, first.bounds, WIDTH, HEIGHT, opaque=True)
    assert len(first.centers) == count
    header = bytearray(HEADER)
    struct.pack_into("<8sI", header, 0, b"WCMODE02", count)
    for index, center in enumerate(first.centers):
        struct.pack_into("<4f", header, 16 + 16 * index, *center)
    with output.open("wb") as stream:
        stream.write(header)
        stream.write(first.background(background))
        stream.write(first.state())
        for focus in range(1, count):
            stream.write(make_page(resources, focus).state())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ui", type=Path, help="supplied Assets/DATA/files/Scene/UI directory")
    parser.add_argument("output", type=Path)
    parser.add_argument("--single-player", action="store_true")
    args = parser.parse_args()
    pack(args.ui, args.output, args.single_player)
