"""Cook the supplied single-player Mii picker panes."""

from pathlib import Path
import runpy
import struct

menu = runpy.run_path(str(Path(__file__).with_name("pack-mode-pages.py")))


def pack(ui, output, *, read_archive):
    title, title_en, other, other_en, fonts = (
        read_archive(ui / f"{name}.szs")
        for name in ("Title", "Title_E", "MenuOther", "MenuOther_E", "Font"))
    labels = dict(menu["messages"](other_en["message/Common.bmg"], keep_scales=True))
    labels.update(menu["messages"](other_en["message/Menu.bmg"], keep_scales=True))
    width, height, image, _ = menu["_licence"]["backdrop"](title_en, title)
    page = menu["Page"](width, height, image, fonts)
    back = page.layout(other, "bg/blyt/bg.brlyt", menu["IDENTITY"], (b"color", b"line0"))
    back.extend(menu["_licence"]["chrome"](title, width, image))
    background = menu["raster"](back, page.bounds, menu["WIDTH"], menu["HEIGHT"], opaque=True)
    guests = list(menu["controls"](other["button/ctrl/MiiSelectMii.brctr"],
                  tuple(f"ButtonMii{i}".encode() for i in range(10))))[:6]
    tabs = list(menu["controls"](other["control/ctrl/TabControlMiiSelect.brctr"],
                (b"TabWii", b"TabGuest", b"TabRemote")))[:2]

    def anchor(position):
        x, y, sx, sy = position
        ratio = page.control_scale[0]
        return x * ratio, y, sx * ratio, sy

    with output.open("wb") as stream:
        stream.write(struct.pack("<8sI", b"WCMIIV01", len(guests)).ljust(menu["HEADER"], b"\0"))
        stream.write(page.background(background))
        for focus in range(len(guests)):
            page = menu["Page"](width, height, image, fonts)
            title_pane = menu["first_control"](title, "bg/ctrl/MenuObiTitleText.brctr",
                                             b"MenuObiTitleText", page)
            page.text(title, "bg/blyt/obi_top_text.brlyt", title_pane, b"text", labels[2201])
            path = "control/blyt/common_w014_mii_select_long_btn.brlyt"
            for tab, pos in enumerate(tabs):
                transform = anchor(pos)
                mark = page.mark()
                inner, = page.layout(other, path, transform, (b"black_base",))
                page.layers.append(inner)
                page.frame(other, path, transform, inner[0])
                if tab:
                    page.layers.extend(page.layout(other, path, transform, (b"active_base",)))
                    page.text(other, path, transform, b"active_text", labels[2203])
                else:
                    page.text(other, path, transform, b"text_shadow", labels[2202])
                    page.text(other, path, transform, b"text", labels[2202])
                    page.dim_since(mark)
            path = "control/blyt/common_w018_mii_name.brlyt"
            position = menu["first_control"](other, "control/ctrl/MiiSelectName.brctr", b"MiiSelectName", page)
            page.layers.extend(page.layout(other, path, position, (b"black_parts_t", b"line_t")))
            for pane in (b"shadow", b"mii_name"):
                page.text(other, path, position, pane, labels[9500])
            style = "common_w019_mii"
            path = f"button/blyt/{style}.brlyt"
            portraits = []
            for index, pos in enumerate(guests):
                visual, _ = menu["button_visual"](other, path, style, anchor(pos), index == focus)
                inner, = page.layout(other, path, visual, (b"color_base",))
                page.layers.append(inner)
                page.frame(other, path, visual, inner[0])
                portrait, = page.layout(other, path, visual, (b"chara",))
                portraits.append(page.pixels(portrait[0], 480, 272))
            state = bytearray(page.state())
            for index, bounds in enumerate(portraits):
                struct.pack_into("<4f", state, 4 + index * 16, *bounds)
            stream.write(state)
