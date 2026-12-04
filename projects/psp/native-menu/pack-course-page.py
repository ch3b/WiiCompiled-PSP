"""Cook the supplied Grand Prix cup controls and course names for PSP GU."""

from pathlib import Path
import runpy
import struct

menu = runpy.run_path(str(Path(__file__).with_name("pack-mode-pages.py")))
CUPS = ("kinoko", "flower", "star", "oukan", "koura", "banana", "konoha", "thunder")


def pack(ui, output, *, read_archive):
    title, title_en, single, single_en, fonts = (
        read_archive(ui / f"{name}.szs")
        for name in ("Title", "Title_E", "MenuSingle", "MenuSingle_E", "Font"))
    labels = dict(menu["messages"](single_en["message/Common.bmg"], keep_scales=True))
    labels.update(menu["messages"](single_en["message/Menu.bmg"], keep_scales=True))
    canvas, height, image, _ = menu["_licence"]["backdrop"](title_en, title)
    new_page = lambda: menu["Page"](canvas, height, image, fonts)
    path = "control/ctrl/CupSelectNULL.brctr"
    course_root, cup_root, *_ = menu["controls"](
        single[path], (b"CupSelectCourseNULL", b"CupSelectCupNULL",
                       b"CupSelectCourseNULL_4", b"CupSelectCupNULL_4"))
    cup_buttons = list(menu["controls"](single["button/ctrl/CupSelectCup.brctr"],
                                       tuple(f"Button{i}".encode() for i in range(8))))
    courses = list(menu["controls"](single["control/ctrl/CupSelectCourse.brctr"],
                                    tuple(f"Course{i}".encode() for i in range(4))))
    movie_anchor, _ = menu["controls"](single["control/ctrl/CourseSelectMovie.brctr"],
                                       (b"RaceCupMovie", b"BattleCupMovie"))
    page = new_page()
    back = page.layout(single, "bg/blyt/bg.brlyt", menu["IDENTITY"], (b"black_parts", b"line0"))
    chrome = menu["_licence"]["chrome"](title, canvas, image)
    background = menu["raster"](back, page.bounds, menu["WIDTH"], menu["HEIGHT"], opaque=True)
    header = struct.pack("<8sI", b"WCCUPV04", len(CUPS)).ljust(menu["HEADER"], b"\0")

    def on_canvas(anchor, local):
        x, y, sx, sy = menu["compose"](anchor, local)
        ratio = page.control_scale[0]
        return x * ratio, y, sx * ratio, sy

    selected = []
    with output.open("wb") as stream:
        stream.write(header)
        stream.write(page.background(background))
        for focus, tracks in enumerate(menu["_cup"]["TRACKS"]):
            page = new_page()
            page.layers.extend(chrome)
            title_pane = menu["first_control"](title, "bg/ctrl/MenuObiTitleText.brctr",
                                             b"MenuObiTitleText", page)
            page.text(title, "bg/blyt/obi_top_text.brlyt", title_pane, b"text", labels[3404])
            film = menu["compose"](cup_root, movie_anchor)
            page.movie(single, "control/blyt/common_w089_course_big_movie.brlyt",
                       page.on_canvas(film), b"black_base", (0, 0, 1, 1))
            icons = []
            for index, position in enumerate(cup_buttons):
                style = "common_w010_cup"
                path = f"button/blyt/{style}.brlyt"
                transform, _ = menu["button_visual"](single, path, style,
                                                     on_canvas(cup_root, position), index == focus)
                inner, = page.layout(single, path, transform, (b"color_base",))
                page.layers.append(inner)
                page.frame(single, path, transform, inner[0])
                icon, = page.layout(single, path, transform, (b"icon",))
                icons.append(page.pixels(icon[0], 480, 272))
                if index == focus:
                    selected.append((on_canvas(cup_root, position), transform))
                    for pane in (b"text_shadow", b"text"):
                        page.text(single, path, transform, pane, labels[9200 + index])
            path = "control/blyt/common_w137_course_movie_text_only.brlyt"
            for track, position in zip(tracks, courses, strict=True):
                transform = on_canvas(course_root, position)
                for pane in (b"text_shadow", b"text"):
                    page.text(single, path, transform, pane, labels[9300 + track])
            state = bytearray(page.state())
            for index, icon in enumerate(icons):
                struct.pack_into("<4f", state, 128 + 16 * index, *icon)
            stream.write(state)
        stream.write(pack_cup_lights(new_page(), single, labels, selected))


def pack_cup_lights(page, single, labels, selected):
    style = "common_w010_cup"
    layout = single[f"button/blyt/{style}.brlyt"]
    names = (b"text_light_02", b"text_light_01", b"icon_light_01", b"icon_light_02")
    transforms = menu["pane_transforms"](layout)
    compose = menu["compose"]
    source = menu["_source"]
    tracks = source["pane_hermite_tracks"](
        single[f"button/anim/{style}_text_light_01_ok.brlan"],
        (*names, b"pause_w_null", b"text_null"), 31)
    if len(tracks) != 16:
        raise ValueError("unexpected Cup OK light track count")
    canvas_width, canvas_height = menu["WIDTH"], menu["HEIGHT"]
    atlas_width, atlas_height = 512, 128
    texels = [0] * (atlas_width * atlas_height)
    header = bytearray(b"WCCUPL03" + bytes(8))
    crops, images = [], []
    for cup, (_, anchor) in enumerate(selected):
        for name in names:
            loc = compose(anchor, transforms[name])
            if name.startswith(b"text"):
                flat = [0] * (canvas_width * canvas_height)
                page.draw_text(flat, layout, name, loc, labels[9200 + cup], None, 1, alpha_override=255)
            else:
                layer = menu["picture"](layout, single, "button/timg/", name, loc)
                icon = menu["_cup"]["texture"](single[f"button/timg/tt_cup_icon_{CUPS[cup]}_00.tpl"])
                flat = menu["raster"]([(*layer[:4], icon, layer[5], 1)], page.bounds,
                                      canvas_width, canvas_height)
            used = [at for at, pixel in enumerate(flat) if pixel >> 12]
            xs, ys = zip(*((at % canvas_width, at // canvas_width) for at in used))
            left, top = min(xs), min(ys)
            width, height = max(xs) - left + 1, max(ys) - top + 1
            cx, cy, _, _ = page.pixels((*loc[:2], 0, 0), 480, 272)
            crops.append((left * 480 / canvas_width - cx, top * 272 / canvas_height - cy,
                          width * 480 / canvas_width, height * 272 / canvas_height, loc[2], loc[3]))
            rows = []
            for row in range(height):
                start = (top + row) * canvas_width + left
                rows.append(tuple(flat[start:start + width]))
            images.append((width, height, tuple(rows)))

    # Identical light art can share a crop while keeping independent transforms.
    atlas_positions = {}
    u, v, row_height = 1, 1, 0
    for image in sorted(dict.fromkeys(images), key=lambda image: (image[1], image[0]), reverse=True):
        width, height, rows = image
        if u + width >= atlas_width:
            u, v, row_height = 1, v + row_height + 2, 0
        if width + 2 > atlas_width or v + height >= atlas_height:
            raise ValueError("Cup light pane exceeds the GU atlas")
        atlas_positions[image] = (u, v, width, height)
        for row, pixels in enumerate(rows):
            dest = (v + row) * atlas_width + u
            texels[dest:dest + width] = pixels
        u += width + 2
        row_height = max(row_height, height)
    for image in images:
        header.extend(struct.pack("<4H", *atlas_positions[image]))
    sample = source["sample_hermite"]
    for frame in range(31):
        scales = {name: tuple(sample(tracks[name, b"RLPA", axis], frame) for axis in (6, 7))
                  for name in (*names, b"pause_w_null", b"text_null")}
        pose = menu["pane_transforms"](layout, scales=scales)
        for cup, (anchor, _) in enumerate(selected):
            for index, name in enumerate(names):
                x, y, sx, sy = compose(anchor, pose[name])
                cx, cy, _, _ = page.pixels((x, y, 0, 0), 480, 272)
                left, top, width, height, ref_x, ref_y = crops[cup * len(names) + index]
                sx, sy = sx / ref_x, sy / ref_y
                alpha = sample(tracks[name, b"RLVC", 16], frame)
                header.extend(struct.pack("<5f", cx + left * sx, cy + top * sy,
                                          width * sx, height * sy, alpha))
    if len(header) > 20160:
        raise ValueError("Cup light poses exceed their header")
    return header.ljust(20160, b"\0") + struct.pack(f"<{len(texels)}H", *texels)


def pack_status(ui, output, *, read_archive):
    title, title_en, single, single_en, fonts = (
        read_archive(ui / f"{name}.szs")
        for name in ("Title", "Title_E", "MenuSingle", "MenuSingle_E", "Font"))
    geometry = menu["_licence"]["backdrop"](title_en, title)
    page = menu["Page"](*geometry[:3], fonts)
    path = "bg/blyt/obi_bottom_message.brlyt"
    layout = single[path]
    anchor = menu["first_control"](single, "bg/ctrl/MenuObiInstructionText.brctr",
                                  b"MenuObiInstructionText", page)
    position = menu["compose"](anchor, menu["pane_transforms"](layout)[b"text"])
    messages = dict(menu["messages"](single_en["message/Menu.bmg"], keep_cup_status=True))
    kanji = fonts["kart_kanji_font.brfnt"]
    extension = fonts["tt_kart_extension_font.brfnt"]
    width, height = menu["WIDTH"], menu["HEIGHT"]
    # CupSelect::UpdateText uses 3382 for unplayed entries and for trophy value 3.
    # Each engine stores an unplayed row followed by the 4 trophy x 9 rank rows.
    crops = []
    for engine in range(4):
        states = [(3382, 3382), *((trophy, rank) for trophy in (3370, 3371, 3372, 3382)
                                 for rank in range(3373, 3382))]
        for trophy, rank in states:
            args = (3411 + engine, trophy, rank)
            line = []
            for token in messages[3360]:
                if isinstance(token, tuple):
                    line.extend(messages[args[token[1]]])
                else:
                    line.append(token)
            art = [0] * (width * height)
            page.draw_text(art, layout, b"text", position, line, None, 1,
                           font_override=kanji, extension_font=extension)
            used = [(i % width, i // width) for i, texel in enumerate(art) if texel >> 12]
            xs, ys = zip(*used)
            x0, x1, y0, y1 = min(xs), max(xs) + 1, min(ys), max(ys) + 1
            crops.append((x0, y0, x1 - x0, y1 - y0,
                          [art[y * width + x0:y * width + x1] for y in range(y0, y1)]))

    with output.open("wb") as stream:
        stream.write(struct.pack("<8sI", b"WCCSTS01", len(crops)).ljust(64, b"\0"))
        # One 256x16 GE texture per state. Each entry starts on a cache line.
        for x, y, w, h, rows in crops:
            if w > 256 or h > 16:
                raise ValueError(f"Course status {w}x{h} exceeds texture")
            stream.write(struct.pack("<4H", x, y, w, h).ljust(64, b"\0"))
            for row in rows:
                stream.write(struct.pack(f"<{len(row)}H", *row).ljust(512, b"\0"))
            stream.write(bytes((16 - h) * 512))
