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
