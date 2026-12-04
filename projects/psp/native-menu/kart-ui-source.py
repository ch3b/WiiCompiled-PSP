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



STAT_LAYOUT = "control/blyt/common_w099_machine_ability.brlyt"


def stat_rows(page, single):
    root, _ = menu["controls"](single["control/ctrl/MachineAbilityNULL.brctr"],
                               (b"MachineAbilityNULL", b"MachineAbilityNULL2"))
    rows = menu["controls"](single["control/ctrl/MachineAbility.brctr"],
                            (b"Speed", b"Weight", b"Accel", b"Handling", b"Drift", b"Dirt", b"Miniturbo"))
    layout = single[STAT_LAYOUT]
    compose = menu["compose"]
    parent = (0, 0, 1, 1)
    for name in (b"RootPane", b"ability_null"):
        _, transform = menu["pane"](layout, name)
        parent = compose(parent, transform[:4])
    return [compose(compose(page.on_canvas(root), row), parent) for row in rows]


def stat_graph_tiles(page, single):
    """Cook the graph quad at full scale and return the seven authored placements."""
    layout = single[STAT_LAYOUT]
    pane = b"ability_graph"
    _, graph = menu["pane"](layout, pane)
    layers = []
    for row in stat_rows(page, single):
        transform = menu["compose"](row, graph[:4])
        rect, uv, tev, _, texture, wrap, opacity = menu["picture"](
            layout, single, "control/timg/", pane, transform)
        # MachineAbility::InitSelf modulates vertices 1–3 by the HUD slot 0
        # average; vertex 0 is explicitly white.
        colors = (255, 255, 255, 255) + (232, 212, 0, 255) * 3
        layers.append((rect, uv, tev, colors, texture, wrap, opacity))
    rect = layers[0][0]
    draws = [page.pixels(layer[0], 480, 272) for layer in layers]
    width, height = (math.ceil(draws[0][i]) for i in (2, 3))
    return draws, width, height, menu["raster"](layers[:1], rect, width, height)


def stat_label_pixels(page, single, messages):
    """Raster the authored ability text, then project its local XY rotation."""
    layout = single[STAT_LAYOUT]
    name = b"ability_text"
    record, transform = menu["pane"](layout, name, allow_rotation=True)
    rx, ry, rz = map(math.radians, struct.unpack_from(">3f", record, 40))
    if rz or not (abs(rx) < math.pi / 2 and abs(ry) < math.pi / 2):
        raise ValueError("unsupported Vehicle Select stat text rotation")
    xx, yy = math.cos(ry), math.cos(rx)
    width, height = menu["WIDTH"], menu["HEIGHT"]
    output = [0] * (width * height)
    for index, row in enumerate(stat_rows(page, single)):
        location = menu["compose"](row, transform[:4])
        flat = [0] * len(output)
        page.draw_text(flat, layout, name, location, messages[3311 + index], None, 1,
                       allow_rotation=True)
        x, y, _, _ = page.pixels((*location[:2], 0, 0))
        _, _, px, py = page.pixels((0, 0, row[2], row[3]))
        xy = -math.sin(rx) * math.sin(ry) * px / py
        used = [at for at, pixel in enumerate(flat) if pixel >> 12]
        if not used:
            raise ValueError("empty Vehicle Select stat label")
        xs, ys = zip(*((at % width, at // width) for at in used))
        left, right = min(xs), max(xs) + 1
        top, bottom = min(ys), max(ys) + 1
        for dest_y in range(max(0, math.floor(y + yy * (top - y))),
                            min(height, math.ceil(y + yy * (bottom - y)))):
            local_y = (dest_y + .5 - y) / yy
            source_y = math.floor(y + local_y)
            shift = xy * local_y
            for dest_x in range(max(0, math.floor(x + xx * (left - x) + shift)),
                                min(width, math.ceil(x + xx * (right - x) + shift))):
                source_x = math.floor(x + (dest_x + .5 - x - shift) / xx)
                if left <= source_x < right and top <= source_y < bottom:
                    pixel = flat[source_y * width + source_x]
                    at = dest_y * width + dest_x
                    output[at] = menu["over"](output[at], pixel)
    return output


def stat_window(layout, single, name, row):
    window = next(data for kind, data in menu["chunks"](layout)
                  if kind == b"wnd1" and bytes(data[4:20]).split(b"\0", 1)[0] == name)
    x, y, _, rx, ry, rz, sx, sy, w, h = struct.unpack_from(">10f", window, 28)
    if rx or ry or rz or window[84] != 1:
        raise ValueError("expected an unrotated one-material Vehicle Select window")
    x, y, sx, sy = menu["compose"](row, (x, y, sx, sy))
    ox, oy = window[1] % 3, window[1] // 3
    x, y = x - ox * w * sx / 2, y + oy * h * sy / 2
    content, frames = struct.unpack_from(">2I", window, 88)
    colors = struct.unpack_from(">16B", window, content - 8)
    content_material, uv_sets = struct.unpack_from(">HB", window, content + 8)
    frame = struct.unpack_from(">I", window, frames - 8)[0] - 8
    frame_material, flip = struct.unpack_from(">HB", window, frame)
    if uv_sets or flip:
        raise ValueError("unsupported Vehicle Select window content")
    resources = dict(menu["chunks"](layout))
    materials = resources[b"mat1"]

    def material(index):
        offset = struct.unpack_from(">I", materials, 4 + index * 4)[0] - 8
        return materials[offset:]

    texmat = material(frame_material)
    texture_index, wrap_x, wrap_y = struct.unpack_from(">HBB", texmat, 64)
    textures = resources[b"txl1"]
    at = struct.unpack_from(">I", textures, 4 + 8 * texture_index)[0] + 4
    texture_name = bytes(textures[at:]).split(b"\0", 1)[0].decode("ascii")
    tw, th, sample = menu["_cup"]["texture"](single["control/timg/" + texture_name])
    tex = (tw, th, sample)
    tev = struct.unpack_from(">8h", texmat, 20)
    color_tev = struct.unpack_from(">8h", material(content_material), 20)
    white = (255,) * 16
    unity = (0, 0, 1, 0, 0, 1, 1, 1)

    def bounds(left, top, width, height):
        return (x + left * sx, y - top * sy, width * sx, height * sy)

    opacity = window[2] / 255
    layers = [(bounds(tw, th, w - 2 * tw, h - 2 * th), unity, color_tev, colors,
               (1, 1, lambda _x, _y: 0xffff), (0, 0), opacity)]
    # Window::DrawFrame uses one corner texture for clockwise edge quads.
    # Each strip extends from its corner to the next corner's inner edge.
    horizontal, vertical = (w - tw) / tw, (h - th) / th
    edges = (
        (bounds(0, 0, w - tw, th), (0, 0, horizontal, 0, 0, 1, horizontal, 1)),
        (bounds(w - tw, 0, tw, h - th), (0, 1, 0, 0, vertical, 1, vertical, 0)),
        (bounds(tw, h - th, w - tw, th), (horizontal, 1, 0, 1, horizontal, 0, 0, 0)),
        (bounds(0, th, tw, h - th), (vertical, 0, vertical, 1, 0, 0, 0, 1)),
    )
    layers.extend((rect, uv, tev, white, tex, (wrap_x, wrap_y), opacity) for rect, uv in edges)
    return layers


def stat_panel_tiles(page, single, messages):
    layout = single[STAT_LAYOUT]
    layers = [layer for row in stat_rows(page, single)
              for name in (b"ability_base_s", b"ability_base")
              for layer in stat_window(layout, single, name, row)]
    text = stat_label_pixels(page, single, messages)
    width, height = menu["WIDTH"], menu["HEIGHT"]
    used = [at for at, pixel in enumerate(text) if pixel >> 12]
    xs, ys = zip(*((at % width, at // width) for at in used))
    rects = [page.pixels(layer[0]) for layer in layers]
    x0 = min(min(xs), math.floor(min(x for x, y, w, h in rects)))
    y0 = min(min(ys), math.floor(min(y for x, y, w, h in rects)))
    x1 = max(max(xs) + 1, math.ceil(max(x + w for x, y, w, h in rects)))
    y1 = max(max(ys) + 1, math.ceil(max(y + h for x, y, w, h in rects)))
    left, top, canvas_w, canvas_h = page.bounds
    panel = (left + x0 * canvas_w / width, top - y0 * canvas_h / height,
             (x1 - x0) * canvas_w / width, (y1 - y0) * canvas_h / height)
    w, h = x1 - x0, y1 - y0
    base = menu["raster"](layers, panel, w, h)
    labels = [pixel for row in range(y0, y1) for pixel in text[row * width + x0:row * width + x1]]
    return page.pixels(panel, 480, 272), w, h, [menu["over"](*pair) for pair in zip(base, labels, strict=True)]


def stock_vehicle_portraits(single):
    """Decode the supplied card textures at their native sample dimensions."""
    atlas_size, columns = 512, 5
    width, height = 96, 50
    # Add a one-pixel transparent gutter before and after each tile for filtering.
    pitch_x, pitch_y = width + 2, height + 2
    pixels = [0] * (atlas_size * atlas_size)
    for kind_index, kind in enumerate(("kart", "bike")):
        for tier_index, tier in enumerate(("df", "a", "b", "c", "d", "e")):
            for weight_index, weight in enumerate("sml"):
                name = f"control/timg/st_{weight}{tier}_{kind}.tpl"
                tw, th, texel = menu["_cup"]["texture"](single[name])
                if (tw, th) != (width, height):
                    raise ValueError(f"unexpected Vehicle Select card texture size for {name}")
                index = kind_index * 18 + tier_index * 3 + weight_index
                u, v = 1 + pitch_x * (index % columns), 1 + pitch_y * (index // columns)
                for row in range(height):
                    start = (v + row) * atlas_size + u
                    pixels[start:start + width] = [texel(x, row) for x in range(width)]
    return pixels


def vehicle_card_matrices(ui, single, aspect):
    static = (ui.parents[4] / "generated/data_sections_init_blobs/StaticR.bin").read_bytes()
    base = 0x805102e0
    radians, = struct.unpack_from(">f", static, 0x808ac9f8 + 108 - base)
    nominal, *heights = struct.unpack_from(">5f", static, 0x808ad678 + 36 * 4 - base)
    width = int(nominal * aspect) & ~3
    result = bytearray(struct.pack("<5H", width, *map(int, heights)).ljust(64, b"\0"))
    for height in map(int, heights):
        tables = [list(struct.iter_unpack(">7f", single[f"parameter/IconParam_{width}_{height}_{weight}.bin"]))
                  for weight in "SML"]
        if any(len(table) != 12 for table in tables):
            raise ValueError("unexpected Vehicle Select model profile length")
        for vehicle in range(36):
            scale, x, y, z, tx, ty, tz = tables[vehicle % 3][vehicle // 3]
            sx, sy, sz = (math.sin(axis * radians) for axis in (x, y, z))
            cx, cy, cz = (math.cos(axis * radians) for axis in (x, y, z))
            # MenuKartModel::Init uses EGG::Matrix34f::MakeRT and a uniform
            # director scale. Compose Rz Ry Rx and leave translation unscaled.
            result.extend(struct.pack("<12f",
                scale * cy * cz, scale * (sx * sy * cz - cx * sz), scale * (cx * sy * cz + sx * sz), tx,
                scale * cy * sz, scale * (sx * sy * sz + cx * cz), scale * (cx * sy * sz - sx * cz), ty,
                -scale * sy, scale * sx * cy, scale * cx * cy, tz))
    return result


def pack_frames(ui, output, *, read_archive):
    """Cook the supplied Vehicle Select chrome and panes for the PSP GU."""
    title, english, single, single_en, fonts = (
        read_archive(ui / f"{name}.szs")
        for name in ("Title", "Title_E", "MenuSingle", "MenuSingle_E", "Font"))
    canvas_w, canvas_h, image_w, _ = menu["_licence"]["backdrop"](english, title)
    page = menu["Page"](canvas_w, canvas_h, image_w, fonts)
    size = 512
    pixels = [0] * (size * size)
    header = bytearray(b"WCKRTF06")
    portraits = bytearray()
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
                if state == "Select":
                    portrait, = page.layout(single, path, transform, (b"chara",))
                    px, py, pw, ph = portrait[0]
                    if not (math.isclose(px, -pw / 2) and math.isclose(py, ph / 2)):
                        raise ValueError("unexpected Vehicle Select portrait anchor")
                    _, _, width, height = page.pixels(portrait[0], 480, 272)
                    portraits.extend(struct.pack("<2H", round(width * 256), round(height * 256)))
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
    header.extend(bytes(736 - len(header)))
    header.extend(portraits)
    if len(header) != 768:
        raise ValueError("unexpected Vehicle Select portrait layout count")
    messages = dict(menu["messages"](single_en["message/Common.bmg"]))
    messages.update(menu["messages"](single_en["message/Menu.bmg"]))
    names = [0] * (size * 256)
    x = y = shelf = 0
    for bounds, images in nameplate_tiles(page, single, messages):
        *draw_bounds, w, h = bounds
        header.extend(struct.pack("<4f2H", *draw_bounds, w, h))
        for image in images:
            if x + w > 416:
                x, y, shelf = 0, y + shelf, 0
            if w > size or y + h > 256:
                raise ValueError("Vehicle Select names exceed the GU atlas")
            header.extend(struct.pack("<2H", x, y))
            for row in range(h):
                offset = (y + row) * size + x
                names[offset:offset + w] = image[row * w:(row + 1) * w]
            x += w
            shelf = max(shelf, h)
    draws, gw, gh, graph = stat_graph_tiles(page, single)
    graph_x, graph_y, graph_w, graph_h = draws[0]
    spacing = draws[1][1] - graph_y
    panel, pw, ph, plate = stat_panel_tiles(page, single, messages)
    for u, v, w, h, pixels_to_copy in ((416, 0, gw, gh, graph), (416, 4, pw, ph, plate)):
        if u + w > size or v + h > 256:
            raise ValueError("Vehicle Select stat panel exceeds the GU atlas")
        for row in range(h):
            offset = (v + row) * size + u
            names[offset:offset + w] = pixels_to_copy[row * w:(row + 1) * w]
        bounds = (graph_x, graph_y, graph_w, graph_h) if v == 0 else panel
        header.extend(struct.pack("<4f4H", *bounds, w, h, u, v))
    header.extend(struct.pack("<f", spacing))
    backdrop = page.layout(single, "bg/blyt/bg.brlyt", menu["IDENTITY"], (b"black_parts", b"line0"))
    backdrop.extend(menu["_licence"]["chrome"](title, canvas_w, image_w))
    chrome = menu["raster"](backdrop, page.bounds, menu["WIDTH"], menu["HEIGHT"], opaque=True)
    title_pane = menu["first_control"](title, "bg/ctrl/MenuObiTitleText.brctr", b"MenuObiTitleText", page)
    page.text(title, "bg/blyt/obi_top_text.brlyt", title_pane, b"text", messages[3403])
    page.draw_text(chrome, *page.labels[0])
    stock = stock_vehicle_portraits(single)
    output.write_bytes(header.ljust(1024, b"\0") + b"".join(
        struct.pack(f"<{len(layer)}H", *layer) for layer in (pixels, names, chrome, stock))
                       + vehicle_card_matrices(ui, single, page.control_scale[0]))
