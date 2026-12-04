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
        stream.write(pack_mii_lights(page, other, [anchor(guest) for guest in guests]))


def pack_mii_lights(page, archive, anchors):
    style = "common_w019_mii"
    layout = archive[f"button/blyt/{style}.brlyt"]
    names = (b"chara", b"chara_light_01", b"chara_light_02")
    source = menu["_source"]
    selected = (*names, b"pause_w_null", b"pause_w_fade_n")
    prefix = f"button/anim/{style}_chara_light"
    tracks = source["pane_hermite_tracks"](archive[f"{prefix}_01_ok.brlan"], selected, 31)
    focus = source["pane_hermite_tracks"](archive[f"{prefix}_02_select.brlan"], selected, 31)
    if len(tracks) != 10 or focus != tracks:
        raise ValueError("unexpected Mii portrait light animation")
    panes = {name: menu["pane"](layout, name) for name in names}
    base = menu["pane_transforms"](layout)
    materials = {name: menu["picture"](layout, archive, "button/timg/", name, base[name])[2]
                 for name in names[1:]}
    sample = source["sample_hermite"]

    def channel(name, kind, axis, frame, default):
        keys = tracks.get((name, kind, axis))
        return sample(keys, frame) if keys is not None else default

    header = bytearray(b"WCMIIL01" + bytes(8))
    for frame in range(31):
        scales = {name: tuple(sample(tracks[name, b"RLPA", axis], frame) for axis in (6, 7))
                  for name in (b"pause_w_null", b"pause_w_fade_n", b"chara_light_01")}
        pose = menu["pane_transforms"](layout, scales=scales)
        for anchor in anchors:
            for name in names:
                record, (_, _, _, _, width, height) = panes[name]
                x, y, sx, sy = menu["compose"](anchor, pose[name])
                width = channel(name, b"RLPA", 8, frame, width) * sx
                height = channel(name, b"RLPA", 9, frame, height) * sy
                origin_y, origin_x = divmod(record[1], 3)
                bounds = page.pixels((x - width * origin_x / 2, y + height * origin_y / 2, width, height),
                                     480, 272)
                if name == b"chara":
                    rgb, env, alpha = (255, 255, 255), (255, 255, 255), 255
                else:
                    tev = materials[name]
                    if tev[3] != 0 or tev[7] != 255:
                        raise ValueError(f"unexpected portrait light alpha mapping: {name!r}")
                    rgb, env = tev[:3], tev[4:7]
                    alpha = int(channel(name, b"RLVC", 16, frame, 0))
                header.extend(struct.pack("<4f8B", *bounds, *rgb, alpha, *env, 255))
    return header.ljust(13440, b"\0")
