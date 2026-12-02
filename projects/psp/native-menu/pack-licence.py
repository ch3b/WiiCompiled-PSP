"""Convert the English WiiCompiled TitleBack and Licence resources for PSP GU."""
import argparse
from pathlib import Path
import runpy
import struct

_cup = runpy.run_path(str(Path(__file__).with_name("pack-cup-page.py")))
extract, sections, texture = (_cup[name] for name in ("extract", "sections", "texture"))
_source = runpy.run_path(str(Path(__file__).with_name("wii-ui-source.py")))
chunks, pane, controls, pane_transforms, picture, text_material, raster = (
    _source[name] for name in ("chunks", "pane", "controls", "pane_transforms", "picture", "text_material", "raster")
)
WIDTH, HEIGHT = 512, 256
HEADER = 512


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
    width, height = _source["bake_label"](font, label, font_size, material, art, x, y, WIDTH, HEIGHT)
    if height > 32:
        raise ValueError("Licence label exceeds its atlas row")
    return width, height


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
