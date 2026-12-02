"""Pack the race HUD and projected course map into one PSP 4444 atlas."""

import argparse
from pathlib import Path
import runpy
import struct
from tempfile import TemporaryDirectory

import numpy as np
from PIL import Image, ImageDraw

SIZE = 256
MAP_X = 192
MAP_WIDTH, MAP_HEIGHT = 63, 82
# PAL GetCharacterIconPaneName (0x80860acc) and the corresponding
# pane/material bindings in Race.szs character_map_icon_common.brlyt.
DRIVER_PORTRAITS = (
    "mario", "baby_peach", "waluigi", "koopa", "baby_daisy", "karon",
    "baby_mario", "luigi", "kinopio", "donky", "yoshi", "wario",
    "baby_luigi", "kinopico", "noko", "daisy", "peach", "catherine",
    "didy", "teresa", "koopa_jr", "hone_koopa", "fuky", "roseta",
)


def portrait_positions(count, side, occupied):
    placed = list(occupied)
    positions = []
    for _ in range(count):
        position = next(((x, y) for y in range(1, SIZE - side) for x in range(1, SIZE - side)
                         if all(x + side < ax or y + side < ay or x > ax + aw or y > ay + ah
                                for ax, ay, aw, ah in placed)), None)
        if position is None:
            return None
        positions.append(position)
        placed.append((*position, side, side))
    return positions


def course_map(archive, extract):
    # ABMatt still uses these NumPy aliases while decoding geometry.
    if "float" not in vars(np):
        np.float = float
    if "int" not in vars(np):
        np.int = int
    from abmatt.brres.brres import Brres

    with TemporaryDirectory() as directory:
        source = Path(directory) / "map_model.brres"
        source.write_bytes(extract(archive)[source.name])
        model, = Brres(str(source)).models
        polygon, = model.objects
        geo = polygon.get_decoded()
    points = geo.vertices.points[:, (0, 2)] * 0.01
    corners = {bone.name: bone.translation for bone in model.bones}
    left, _, bottom = (v * 0.01 for v in corners["posLD"])
    right, _, top = (v * 0.01 for v in corners["posRU"])
    if left >= right or top >= bottom:
        raise ValueError("minimap needs left-down and right-up anchors")
    scale_x, scale_z = MAP_WIDTH / (right - left), MAP_HEIGHT / (bottom - top)
    x, y = -left * scale_x, -top * scale_z
    # Stock corners use positive Z towards the bottom of the screen.
    mask = Image.new("L", (4 * MAP_WIDTH, 4 * MAP_HEIGHT))
    draw = ImageDraw.Draw(mask)
    for face in geo.vertices.face_indices:
        draw.polygon([(4 * (x + points[i][0] * scale_x), 4 * (y + points[i][1] * scale_z))
                      for i in face], fill=232)
    mask = mask.resize((MAP_WIDTH, MAP_HEIGHT), Image.Resampling.LANCZOS)
    return (x, y, scale_x, scale_z), lambda u, v: 0x0DDD | ((mask.getpixel((u, v)) >> 4) << 12)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("localized", type=Path)
    parser.add_argument("common", type=Path)
    parser.add_argument("font", type=Path)
    parser.add_argument("course", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--mario-icon", action="store_true")
    parser.add_argument("--kart-roster", type=Path)
    args = parser.parse_args()
    support = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                                  "native-menu" / "pack-cup-page.py"))
    extract = support["extract"]
    files, common = extract(args.localized), extract(args.common)
    drivers = []
    if args.kart_roster:
        parse_roster = runpy.run_path(str(Path(__file__).with_name("pack-course.py")))["roster_file"]
        drivers = sorted({driver for driver, _, _ in parse_roster(args.kart_roster)} - {0, 7})
        if any(driver < 0 or driver >= len(DRIVER_PORTRAITS) for driver in drivers):
            raise ValueError("invalid driver portrait ID")
    mario_icon = args.mario_icon or bool(args.kart_roster)
    names = [f"tt_d_number_3d_{n:02}" for n in range(10)]
    names += ["tt_d_number_3d_coron", "tt_d_number_3d_coron_00", "tt_d_number_3d_slash",
              "tt_time_E", "tt_lap_E"]
    shared_names = ["st_luigi_32x32", "tt_item_kinoko", "tt_item_kinoko_2", "tt_item_kinoko_3"]
    if mario_icon:
        shared_names.append("st_mario_32x32")
    atlas = bytearray(SIZE * SIZE * 2)
    regions = bytearray()
    placed = []

    def place(x, y, width, height, read):
        if x + width >= SIZE or y + height >= SIZE:
            raise ValueError("race HUD atlas overflow")
        placed.append((x, y, width, height))
        regions.extend(struct.pack("<4H", x, y, width, height))
        for v in range(height):
            for u in range(width):
                struct.pack_into("<H", atlas, 2 * ((y + v) * SIZE + x + u), read(u, v))

    x = y = 1
    row = 0
    for name in names:
        w, h, pixel = support["texture"](files[f"game_image/timg/{name}.tpl"])
        opaque = [(u, v) for v in range(h) for u in range(w) if pixel(u, v) >> 12]
        left, right = min(u for u, _ in opaque), max(u for u, _ in opaque) + 1
        top, bottom = min(v for _, v in opaque), max(v for _, v in opaque) + 1
        width, height = right - left, bottom - top
        limit = SIZE if y + height < 116 else MAP_X
        if x + width >= limit:
            x = 1
            y += row + 2
            row = 0
        place(x, y, width, height, lambda u, v: pixel(left + u, top + v))
        x += width + 2
        row = max(row, height)

    map_transform, read_map = course_map(args.course, extract)
    place(MAP_X, 116, MAP_WIDTH, MAP_HEIGHT, read_map)
    for index, name in enumerate(shared_names):
        w, h, read = support["texture"](common[f"game_image/timg/{name}.tpl"])
        place(1 + 42 * index, 214, 40, 40,
              lambda u, v: read(int((u + .5) * w / 40), int((v + .5) * h / 40)))
    # The race draws each marker at 14 pixels. Retain the source resolution
    # when it fits and keep larger rosters in the same 256x256 atlas.
    for side in (32, 24, 16):
        positions = portrait_positions(len(drivers), side, placed)
        if positions is not None:
            break
    else:
        raise ValueError("race HUD atlas has no room for the driver portraits")
    for driver, (x, y) in zip(drivers, positions):
        name = DRIVER_PORTRAITS[driver]
        w, h, read = support["texture"](common[f"game_image/timg/st_{name}_32x32.tpl"])
        if (w, h) != (32, 32):
            raise ValueError(f"unexpected minimap portrait size for {name}")
        if side == w:
            place(x, y, w, h, read)
            continue
        # Resize in RGBA before packing so the small marker keeps smooth edges.
        image = Image.new("RGBA", (w, h))
        words = (read(u, v) for v in range(h) for u in range(w))
        image.putdata([tuple(((word >> shift) & 15) * 17 for shift in (0, 4, 8, 12))
                       for word in words])
        resized = image.resize((side, side), Image.Resampling.LANCZOS)
        pixels = resized.load()

        def read_resized(u, v):
            r, g, b, a = pixels[u, v]
            return (r >> 4) | ((g >> 4) << 4) | ((b >> 4) << 8) | ((a >> 4) << 12)

        place(x, y, side, side, read_resized)

    cook_banners = runpy.run_path(str(Path(__file__).with_name("pack-race-banners.py")))["cook"]
    fonts = extract(args.font)
    banners = cook_banners(fonts["tt_kart_font_rodan_ntlg_pro_b.brfnt"], common, files, support,
                           rival_widgets=mario_icon)
    cook_details = runpy.run_path(str(Path(__file__).with_name("pack-race-hud-details.py")))["cook"]
    details = cook_details(common, files, fonts["kart_kanji_font.brfnt"],
                           extract(args.course)["course.kmp"], map_transform, support)
    roster = bytes([int(mario_icon), len(drivers), *drivers])
    args.output.write_bytes(b"WCRACE10" + struct.pack("<4f", *map_transform) +
                            roster + regions + atlas + banners + details)


if __name__ == "__main__":
    main()
