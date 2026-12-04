"""Read the supplied Vehicle Select button layouts and bound animation clips."""

from pathlib import Path
import math
import runpy
import struct

menu = runpy.run_path(str(Path(__file__).with_name("pack-mode-pages.py")))
animations = {"Free", "FreeToSelect", "Select", "SelectToFree"}


def button_controller(archive, raw):
    control, variants, strings = struct.unpack_from(">HHH", raw, 12)

    def label(offset):
        return bytes(raw[strings + offset:]).split(b"\0", 1)[0].decode("ascii")

    group_size, groups, bank_offset, records = struct.unpack_from(">4H", raw, control)
    if group_size != 8 or control + bank_offset + 12 * records != variants:
        raise ValueError("unexpected Vehicle Select animation bank")
    layout = label(struct.unpack_from(">H", raw, control + group_size + 6)[0])
    clips = {}
    for i in range(records):
        name, filename, next_state = (
            label(offset)
            for offset in struct.unpack_from(">3H", raw, control + bank_offset + 12 * i)
        )
        clip = archive[f"button/anim/{filename}"]
        frames, loop = struct.unpack_from(">HB", dict(menu["chunks"](clip))[b"pai1"])
        clips[name] = (filename, frames, bool(loop), next_state)
    if not animations <= clips.keys() or groups != 4:
        raise ValueError("missing Vehicle Select animation groups")
    count = struct.unpack_from(">H", raw, variants + 2)[0]
    names = tuple(f"Button{i}".encode() for i in range(count))
    return layout, clips, list(menu["controls"](raw, names))



def button_layout(archive, columns, rows):
    if columns not in (1, 2) or rows not in range(3, 7):
        raise ValueError("unsupported Vehicle Select layout")
    variants = (b"MachineSelectNULL",) + tuple(
        f"MachineSelectNULL{i}".encode("ascii") for i in range(7))
    root, *positions = menu["controls"](
        archive[f"control/ctrl/MachineSelectNULL{rows}.brctr"], variants)
    layout, clips, buttons = button_controller(
        archive, archive[f"button/ctrl/MachineSelect{columns}_{rows}.brctr"])
    compose = menu["compose"]
    positions = tuple(
        compose(compose(root, position), button)
        for position in positions[:rows] for button in buttons[:columns]
    )
    if len({point[:2] for point in positions}) != columns * rows:
        raise ValueError("Vehicle Select button positions are incomplete or overlap")
    return f"button/blyt/{layout}.brlyt", clips, positions


def nameplate_tiles(page, single, messages):
    name = b"MachineSelectName"
    control = "control/ctrl/MachineSelectName.brctr"
    path = "control/blyt/common_w028_machine_name.brlyt"
    source = single[path]
    anchor = menu["first_control"](single, control, name, page)
    panes = tuple(bytes(data[4:20]).split(b"\0", 1)[0]
                  for kind, data in menu["chunks"](source) if kind == b"pic1" and data[0] & 1)
    layers = page.layout(single, path, anchor, panes)
    left = min(layer[0][0] for layer in layers)
    top = max(layer[0][1] for layer in layers)
    right = max(layer[0][0] + layer[0][2] for layer in layers)
    bottom = min(layer[0][1] - layer[0][3] for layer in layers)
    x, y, w, h = page.pixels((left, top, right - left, top - bottom))
    x0, y0, x1, y1 = math.floor(x), math.floor(y), math.ceil(x + w), math.ceil(y + h)
    left, top, canvas_w, canvas_h = page.bounds
    width, height = menu["WIDTH"], menu["HEIGHT"]
    panel = (left + x0 * canvas_w / width, top - y0 * canvas_h / height,
             (x1 - x0) * canvas_w / width, (y1 - y0) * canvas_h / height)
    w, h = x1 - x0, y1 - y0
    base = menu["raster"](layers, panel, w, h)
    transforms = menu["pane_transforms"](source)
    labels = []
    for vehicle in range(36):
        label = messages[(9100 if vehicle < 18 else 9132) + vehicle]
        output = [0] * (width * height)
        for pane in (b"shadow", b"mii_name"):
            location = menu["compose"](anchor, transforms[pane])
            page.draw_text(output, source, pane, location, label, None, 1)
        labels.append(output)
    present = [index for index in range(width * height)
               if any(label[index] >> 12 for label in labels)]
    label_x0 = min(index % width for index in present)
    label_y0 = min(index // width for index in present)
    label_x1 = max(index % width for index in present) + 1
    label_y1 = max(index // width for index in present) + 1
    text = (left + label_x0 * canvas_w / width, top - label_y0 * canvas_h / height,
            (label_x1 - label_x0) * canvas_w / width, (label_y1 - label_y0) * canvas_h / height)
    tiles = [[pixel for row in range(label_y0, label_y1)
              for pixel in label[row * width + label_x0:row * width + label_x1]]
             for label in labels]
    return ((*page.pixels(panel, 480, 272), w, h), [base]), (
        (*page.pixels(text, 480, 272), label_x1 - label_x0, label_y1 - label_y0), tiles)



def pack_frames(ui, output, *, read_archive):
    """Cook the original vehicle card frames and their placement into one GU atlas."""
    title, english, single, single_en, fonts = (
        read_archive(ui / f"{name}.szs")
        for name in ("Title", "Title_E", "MenuSingle", "MenuSingle_E", "Font"))
    width, height, image, _ = menu["_licence"]["backdrop"](english, title)
    page = menu["Page"](width, height, image, fonts)
    size = 512
    pixels = [0] * (size * size)
    header = bytearray(b"WCKRTF02")
    tiles = []
    for rows in range(3, 7):
        for columns in (1, 2):
            path, clips, positions = button_layout(single, columns, rows)
            header.extend(struct.pack("<4B", columns, rows, clips["FreeToSelect"][1],
                                      clips["SelectToFree"][1]))
            for x, y, _, _ in positions:
                cx, cy, _, _ = page.pixels((x * page.control_scale[0], y, 0, 0), 480, 272)
                header.extend(struct.pack("<2f", cx, cy))
            for state in ("Free", "Select"):
                clip = single[f"button/anim/{clips[state][0]}"]
                scale = menu["_licence"]["authored_scale"](clip, target=b"pause_w_null")
                _, (_, _, sx, sy, _, _) = menu["pane"](single[path], b"pause_w_null")
                transform = (0, 0, scale * page.control_scale[0] / sx, scale / sy)
                inner, = page.layout(single, path, transform, (b"color_base",))
                layers = [inner]
                for layer in page.layout(single, path, transform, (b"shadow", b"fuchi_black", b"fuchi_pattern")):
                    layers.extend(menu["rim"](layer, inner[0]))
                left = min(layer[0][0] for layer in layers)
                right = max(layer[0][0] + layer[0][2] for layer in layers)
                top = max(layer[0][1] for layer in layers)
                bottom = min(layer[0][1] - layer[0][3] for layer in layers)
                rect = (left, top, right - left, top - bottom)
                x, y, w, h = page.pixels(rect, 480, 272)
                w, h = math.ceil(w), math.ceil(h)
                at = len(header)
                header.extend(bytes(16))
                tiles.append((h, w, at, x - 240, y - 136, rect, layers))
    x = y = shelf = 0
    for h, w, at, left, top, rect, layers in sorted(tiles, key=lambda tile: -tile[0]):
        if x + w > size:
            x, y, shelf = 0, y + shelf, 0
        if w > size or y + h > size:
            raise ValueError("Vehicle Select frames exceed the GU atlas")
        struct.pack_into("<2f4H", header, at, left, top, x, y, w, h)
        art = menu["raster"](layers, rect, w, h)
        for row in range(h):
            offset = (y + row) * size + x
            pixels[offset:offset + w] = art[row * w:(row + 1) * w]
        x += w
        shelf = max(shelf, h)
    header.extend(bytes(768 - len(header)))
    messages = dict(menu["messages"](single_en["message/Common.bmg"]))
    messages.update(menu["messages"](single_en["message/Menu.bmg"]))
    names = [0] * (size * 256)
    x = y = shelf = 0
    for bounds, images in nameplate_tiles(page, single, messages):
        *draw_bounds, w, h = bounds
        header.extend(struct.pack("<4f2H", *draw_bounds, w, h))
        for image in images:
            if x + w > size:
                x, y, shelf = 0, y + shelf, 0
            if w > size or y + h > 256:
                raise ValueError("Vehicle Select names exceed the GU atlas")
            header.extend(struct.pack("<2H", x, y))
            for row in range(h):
                offset = (y + row) * size + x
                names[offset:offset + w] = image[row * w:(row + 1) * w]
            x += w
            shelf = max(shelf, h)
    output.write_bytes(header.ljust(1024, b"\0") + struct.pack(f"<{len(pixels)}H", *pixels)
                       + struct.pack(f"<{len(names)}H", *names))
