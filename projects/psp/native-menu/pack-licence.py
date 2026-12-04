"""Convert the English WiiCompiled TitleBack and Licence resources for PSP GU."""
import argparse
import math
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile

_cup = runpy.run_path(str(Path(__file__).with_name("pack-cup-page.py")))
extract, sections, texture = (_cup[name] for name in ("extract", "sections", "texture"))
_source = runpy.run_path(str(Path(__file__).with_name("wii-ui-source.py")))
chunks, pane, controls, pane_transforms, picture, text_material, raster = (
    _source[name] for name in ("chunks", "pane", "controls", "pane_transforms", "picture", "text_material", "raster")
)
WIDTH, HEIGHT = 512, 256
HEADER = 512


def atlas_picture(art, layer, x, y, width, height):
    if x + width > WIDTH or y + height > HEIGHT:
        raise ValueError("Licence picture exceeds its atlas")
    pixels = raster((layer,), layer[0], width, height)
    for row in range(height):
        at = (y + row) * WIDTH + x
        art[at:at + width] = pixels[row * width:(row + 1) * width]


def controller_glyph(font, code):
    """Return the colored source glyph in trimmed, linear PSP ABGR4444."""
    resource = dict(chunks(font))
    cw, ch, _, _, sheet_bytes, sheets, fmt, cols, rows, sheet_w, _, sheet = struct.unpack_from(
        ">4BI6HI", resource[b"TGLP"])
    cmap = resource[b"CMAP"]
    count = struct.unpack_from(">H", cmap, 12)[0]
    glyph = dict(struct.iter_unpack(">HH", cmap[14:14 + 4 * count]))[code]
    sheet_index, cell = divmod(glyph, cols * rows)
    if fmt != 5 or sheet_index >= sheets:
        raise ValueError("invalid source controller glyph")
    x = (cw + 1) * (cell % cols) + 1
    y = (ch + 1) * (cell // cols) + 1
    pixels = []
    convert = _cup["rgb5a3_to_4444"]
    for row in range(ch):
        for col in range(cw):
            at = _cup["texel"](font, sheet + sheet_index * sheet_bytes, sheet_w, x + col, y + row, 4, 4, 2)
            pixels.append(convert(struct.unpack_from(">H", font, at)[0]))
    used = [(i % cw, i // cw) for i, color in enumerate(pixels) if color >> 12]
    left, top = (min(axis) for axis in zip(*used))
    right, bottom = (max(axis) + 1 for axis in zip(*used))
    width, height = right - left, bottom - top
    cropped = [pixels[y * cw + x] for y in range(top, bottom) for x in range(left, right)]
    return width, height, cw, ch, cropped


def licence_medals(title, layouts, art):
    columns = tuple(f"{index:02}".encode() for index in range(8))
    rows = (b"cc50", b"cc100", b"cc150", b"cc_mirror")
    top, bottom = layouts

    def grid(layout):
        transforms = pane_transforms(layout)
        frame_x, frame_y, frame_sx, frame_sy = transforms[b"waku"]
        result = []
        for row in rows:
            positions = []
            for column in columns:
                stamp = row + b"_" + column
                layer = picture(layout, title, "button/timg/", stamp, transforms[stamp])
                x, y, w, h = layer[0]
                positions.append(((x - frame_x) / frame_sx, (y - frame_y) / frame_sy,
                                  w / frame_sx, h / frame_sy))
            result.append(positions)
        return result

    bounds = grid(top)
    w, h = bounds[0][0][2:]
    xs = [cell[0] for cell in bounds[0]]
    ys = [row[0][1] for row in bounds]
    for layout in (bounds, grid(bottom)):
        for row, y in zip(layout, ys, strict=True):
            for cell, x in zip(row, xs, strict=True):
                if any(not math.isclose(a, b, abs_tol=0.001) for a, b in zip(cell, (x, y, w, h))):
                    raise ValueError("unexpected Licence medal pane grid")
    transform = pane_transforms(top)
    stamp = picture(top, title, "button/timg/", b"cc50_00", transform[b"cc50_00"])
    for index, name in enumerate((b"gold_color", b"silver_color", b"bronze_color")):
        palette = picture(top, title, "button/timg/", name, transform[name])[2]
        layer = (*stamp[:2], palette, *stamp[3:])
        atlas_picture(art, layer, 144 + 16 * index, 192, 10, 10)
    return struct.pack("<8s14f", b"WCLMED01", w, h, *xs, *ys)


def chrome(title, canvas_width, image_width):
    layers = []
    padding = (image_width - canvas_width) / 2
    for name in ("Top", "Bottom"):
        layout = title[f"bg/blyt/obi_{name.lower()}.brlyt"]
        control_name = f"MenuObi{name}"
        x, y, sx, sy = next(controls(title[f"bg/ctrl/{control_name}.brctr"],
                                      (control_name.encode("ascii"),)))
        x *= image_width / canvas_width
        transforms = pane_transforms(layout)
        for pane_name in (b"obi_base_l", b"obi_base_r", b"obi_base_c", b"check"):
            px, py, psx, psy = transforms[pane_name]
            if pane_name == b"check":
                px += padding
            else:
                px -= padding * (1 - psx)
            transform = (x + sx * px, y + sy * py, sx * psx, sy * psy)
            layer = picture(layout, title, "bg/timg/", pane_name, transform)
            layers.append(layer)
            (left, top, width, height), uv, *style = layer
            # The solid ends continue to the display edges on the widescreen canvas.
            half = image_width / 2
            if pane_name == b"obi_base_l" and left > -half:
                edge = (*uv[:2], *uv[:2], *uv[4:6], *uv[4:6])
                layers.append(((-half, top, left + half, height), edge, *style))
            if pane_name == b"obi_base_r" and left + width < half:
                edge = (*uv[2:4], *uv[2:4], *uv[6:8], *uv[6:8])
                layers.append(((left + width, top, half - left - width, height), edge, *style))
    return layers


def backdrop(english, title):
    layout = english["title/blyt/title_boke.brlyt"]
    canvas = pane(layout, b"RootPane")[1]
    transforms = pane_transforms(layout)
    layers = [picture(layout, english, "title/timg/", name, transforms[name])
              for name in (b"title", b"chara", b"line")]
    # Use the original widescreen image extent and vertical canvas coordinates.
    image_width, canvas_height = layers[0][0][2], canvas[5]
    layers.extend(chrome(title, canvas[4], image_width))
    pixels = raster(layers, (-image_width / 2, canvas_height / 2, image_width, canvas_height),
                    WIDTH, HEIGHT, opaque=True)
    return canvas[4], canvas_height, image_width, pixels


def authored_scale(data, target=b"null_all"):
    clip = dict(chunks(data))[b"pai1"]
    _, _, count, offsets = struct.unpack_from(">H2xHHI", clip)
    for i in range(count):
        entry = struct.unpack_from(">I", clip, offsets - 8 + 4 * i)[0] - 8
        if bytes(clip[entry:entry + 20]).split(b"\0", 1)[0] != target:
            continue
        info = entry + struct.unpack_from(">I", clip, entry + 24)[0]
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


def decode_portrait(path, decoder, encoded, decoded):
    extent = 96
    raw = path.read_bytes()
    if raw[:6] != struct.pack("<3H", extent, extent, 5) or len(raw) != 6 + extent * extent * 2:
        raise ValueError(f"expected a captured 96x96 RGB5A3 portrait: {path}")
    encoded.write_bytes(raw[6:])
    subprocess.run([decoder, "5", str(extent), str(extent), encoded, decoded], check=True)
    rgba = decoded.read_bytes()
    if len(rgba) != extent * extent * 4:
        raise ValueError("unexpected RGBA8888 portrait size")
    return rgba


def guest_atlas(directory, decoder, licence=False):
    extent, pitch, width, height = 96, 128, 512, 256
    pixels = bytearray(width * height * 4)
    with tempfile.TemporaryDirectory() as tmp:
        encoded = Path(tmp) / "portrait.gx"
        decoded = Path(tmp) / "portrait.rgba"
        for index in range(6):
            rgba = decode_portrait(directory / f"guest-{index}.gx", decoder, encoded, decoded)
            x, y = (index % 4) * pitch, (index // 4) * pitch
            for row in range(extent):
                at = ((y + row) * width + x) * 4
                pixels[at:at + extent * 4] = rgba[row * extent * 4:(row + 1) * extent * 4]
    # RFL::SearchDefaultData compares the six CreateIDs in order.
    ids = b"".join(bytes((0x80, 0, 0, index, 0xEC, 0xFF, 0x82, 0xD2))
                   for index in range(6))
    magic = b"WCLICG01" if licence else b"WCMIIG01"
    return (magic + ids).ljust(64, b"\0") + pixels


def guest_portrait_pack(picker, decoder, licence=None):
    guest = guest_atlas(picker, decoder)
    if licence is not None:
        guest += guest_atlas(licence, decoder, licence=True)
    return guest


def profile_atlas(save, portraits, decoder):
    """Convert captured EGG::CapTexture RGB5A3 portraits using the existing host decoder."""
    data = save.read_bytes()
    if not data.startswith(b"RKSD0006"):
        raise ValueError("expected a supplied Licence save")
    header = bytearray(b"WCLPR001".ljust(64, b"\0"))
    extent, pitch = 96, 128
    pixels = bytearray(4 * pitch * pitch * 4)
    slots = set()
    with tempfile.TemporaryDirectory() as tmp:
        encoded = Path(tmp) / "portrait.gx"
        decoded = Path(tmp) / "portrait.rgba"
        for slot_arg, path in portraits:
            slot = int(slot_arg)
            if not 0 <= slot < 4 or slot in slots:
                raise ValueError(f"invalid or repeated Licence portrait slot {slot}")
            slots.add(slot)
            # LicenseMgr::ReadRFLCreateID reads eight bytes at slot * 36032 + 48.
            start = slot * 36032
            ident = data[start + 48:start + 56]
            if data[start + 8:start + 12] != b"RKPD" or len(ident) != 8 or not any(ident):
                raise ValueError(f"missing Mii ID for Licence slot {slot}")
            rgba = decode_portrait(Path(path), decoder, encoded, decoded)
            header[8 + slot * 8:16 + slot * 8] = ident
            for row in range(extent):
                at = (slot * pitch + row) * pitch * 4
                pixels[at:at + extent * 4] = rgba[row * extent * 4:(row + 1) * extent * 4]
    return header + pixels


def pack(ui, out, profiles=b""):
    title, english = (extract(ui / f"{name}.szs") for name in ("Title", "Title_E"))
    fonts = extract(ui / "Font.szs")
    width, height, image_width, background = backdrop(english, title)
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
    image_x, image_y = 480 / image_width, 272 / height
    for path, name, label, x, y, (sx, sy) in (
        ("bg/blyt/obi_top_text.brlyt", b"text", messages[2104], 256, 160, (1.0, 1.0)),
        ("button/blyt/open_icon_option.brlyt", b"text", messages[7000], 256, 192,
         option_transforms[b"text"][2:]),
        ("button/blyt/common_w008_back.brlyt", b"text", messages[2001].removeprefix("←"), 256, 224,
         (1.0, 1.0)),
        ("button/blyt/open_icon_option.brlyt", b"text_shadow", messages[7000], 384, 192,
         option_transforms[b"text_shadow"][2:]),
    ):
        layout = title[path]
        record, _ = pane(layout, name)
        fw, fh = struct.unpack_from(">2f", record, 92)
        geometry.extend(bake_label(fallback, label, (fw * image_x * sx, fh * image_y * sy),
                                   text_material(layout, record), art, x, y))
    geometry.append(option_transforms[b"text_shadow"][1])
    geometry.extend(next(controls(title["bg/ctrl/MenuObiTitleText.brctr"], (b"MenuObiTitleText",)))[:2])
    for index, name in enumerate((b"class_50", b"class_100", b"class_150", b"mirror")):
        record, coords = pane(top, name)
        fw, fh = struct.unpack_from(">2f", record, 92)
        bounds = bake_label(fallback, messages[3411 + index], (fw * image_x, fh * image_y),
                            text_material(top, record), art, 0, 192 + index * 16)
        geometry.extend((coords[0] - frame[0], coords[1] - frame[1], *bounds))
    card_transforms = pane_transforms(top)
    frame_x, frame_y, frame_sx, frame_sy = card_transforms[b"waku"]
    for index, name in enumerate((b"n_0_kinoko", b"n_1_flower", b"n_2_star", b"n_3_special",
                                  b"r_0_koura", b"r_1_banana", b"r_2_konoha", b"r_3_thunder",
                                  b"n_2_hatena")):
        transform = card_transforms[name]
        layer = picture(top, title, "button/timg/", name, transform)
        atlas_picture(art, layer, 16 * index, 168, 14, 14)
        if index < 8:
            geometry.extend(((transform[0] - frame_x) / frame_sx, (transform[1] - frame_y) / frame_sy))

    back = title["button/blyt/common_w008_back.brlyt"]
    transforms = pane_transforms(back)
    plate = picture(back, title, "button/timg/", b"window_00", transforms[b"window_00"])
    left, upper, plate_w, plate_h = plate[0]
    bx, by, bsx, bsy = next(controls(title["button/ctrl/Back.brctr"], (b"ButtonBack",)))
    dst_w, dst_h = math.ceil(plate_w * bsx * image_x), math.ceil(plate_h * bsy * image_y)
    atlas_picture(art, plate, 144, 224, dst_w, dst_h)
    geometry.extend((240 + bx * 480 / width + left * bsx * image_x,
                     136 - (by + upper * bsy) * image_y, dst_w, dst_h))
    record, _ = pane(back, b"text")
    fw, fh = struct.unpack_from(">2f", record, 92)
    geometry.extend(bake_label(fallback, messages[2001][0], (fw * image_x, fh * image_y),
                               text_material(back, record), art, 384, 224))

    portrait = picture(top, title, "button/timg/", b"mii", card_transforms[b"mii"])
    left, upper, portrait_w, portrait_h = portrait[0]
    atlas_picture(art, portrait, 448, 128, 64, 64)
    geometry.extend(((left - frame_x) / frame_sx, (upper - frame_y) / frame_sy,
                     portrait_w / frame_sx, portrait_h / frame_sy))
    geometry.extend((0, 0))  # Reserved fields keep existing Licence views readable.
    geometry.append(pane(top, b"player")[1][4])
    medals = licence_medals(title, (top, bottom), art)
    header = b"WCLCV002" + struct.pack("<" + "f" * len(geometry), *geometry)
    if len(header) > HEADER:
        raise ValueError("Licence geometry exceeds its view header")
    header = header.ljust(HEADER, b"\0")
    with out.open("wb") as file:
        file.write(header)
        for pixels in (background, art):
            file.write(struct.pack("<" + "H" * len(pixels), *pixels))
        file.write(profiles)
        file.write(medals)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ui_directory", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--profile-save", type=Path)
    parser.add_argument("--profile-portrait", nargs=2, metavar=("SLOT", "GX_CAPTURE"),
                        action="append", default=[])
    parser.add_argument("--guest-portraits", type=Path, help="directory of six supplied guest captures")
    parser.add_argument("--licence-guest-portraits", type=Path, help="directory of six supplied Licence screen guest captures")
    parser.add_argument("--guest-output", type=Path, help="optional native guest portrait atlas")
    parser.add_argument("--decode-texture", type=Path, help="host decoder from the native PSP build")
    args = parser.parse_args()
    if args.profile_portrait and not (args.profile_save and args.decode_texture):
        parser.error("--profile-portrait requires --profile-save and --decode-texture")
    if any((args.guest_portraits, args.guest_output)) and not all(
            (args.guest_portraits, args.guest_output, args.decode_texture)):
        parser.error("guest portraits require --guest-portraits, --guest-output and --decode-texture")
    if args.licence_guest_portraits and not args.guest_portraits:
        parser.error("Licence guest portraits require the Guest picker portrait input")
    if args.guest_portraits:
        args.guest_output.write_bytes(guest_portrait_pack(
            args.guest_portraits, args.decode_texture, args.licence_guest_portraits))
    profiles = (profile_atlas(args.profile_save, args.profile_portrait, args.decode_texture)
                if args.profile_portrait else b"")
    pack(args.ui_directory, args.output, profiles)
