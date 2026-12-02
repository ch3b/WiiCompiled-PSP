"""Cook the supplied start-line marker and CPU name balloon for the native race HUD."""

import math
from pathlib import Path
import runpy
import struct

WIDTH, HEIGHT = 256, 128
SCALE = 272 / 480


def cook(common, localized, font, kmp, map_transform, support):
    here = Path(__file__).resolve().parent
    source = runpy.run_path(str(here.parent / "native-menu" / "wii-ui-source.py"))
    results = runpy.run_path(str(here / "pack-race-results.py"))
    kmp_section = runpy.run_path(str(here / "pack-course.py"))["kmp_section"]

    # CtrlRace2DMap::Load requests the first KTPT transform for the start line.
    count, at = kmp_section(kmp, b"KTPT")
    if not count:
        raise ValueError("missing minimap start position")
    start_x, _, start_z, _, yaw = struct.unpack_from(">5f", kmp, at)
    map_x, map_y, scale_x, scale_z = map_transform
    heading = math.radians(yaw)
    angle = math.atan2(-math.sin(heading) * scale_z, math.cos(heading) * scale_x)

    def picture(layout, name):
        _, (x, y, sx, sy, _, _) = source["pane"](layout, name)
        art = source["picture"](layout, common, "game_image/timg/", name, (x, y, sx, sy))
        bounds = art[0]
        w, h = math.ceil(bounds[2] * SCALE), math.ceil(bounds[3] * SCALE)
        pixels = source["raster"]([art], bounds, w, h)
        return bounds, (w, h, lambda u, v: pixels[v * w + u])

    marker_bounds, marker = picture(common["game_image/blyt/start_line.brlyt"], b"race_null")
    layout = common["game_image/blyt/chara_name_only.brlyt"]
    line_bounds, line = picture(layout, b"line")
    caption, (text_x, text_y, sx, sy, _, _) = source["pane"](layout, b"chara_name")
    fw, fh = struct.unpack_from(">2f", caption, 92)
    font_raster = results["text_raster"](font, (fw * sx * SCALE, fh * sy * SCALE))
    tint = list(source["text_material"](layout, caption))
    _, colors = results["tracks"](common["game_image/anim/chara_name_only_text_color_white.brlan"], support)
    for channel in range(8):
        if keys := colors.get((b"chara_name", b"RLMC", 0, 4 + channel)):
            tint[channel] = keys[0][1]
    names = dict(support["messages"](localized["message/Common.bmg"]))
    art = [marker, line] + [font_raster(names[9000 + i], tint) for i in range(24)]
    pixels = bytearray(WIDTH * HEIGHT * 2)
    regions = bytearray()
    u = v = 1
    row = 0
    for width, height, texel in art:
        if u + width >= WIDTH:
            u, v, row = 1, v + row + 1, 0
        if v + height >= HEIGHT:
            raise ValueError("race name atlas overflow")
        regions.extend(struct.pack("<4H", u, v, width, height))
        for y in range(height):
            for x in range(width):
                struct.pack_into("<H", pixels, 2 * ((v + y) * WIDTH + u + x), texel(x, y))
        u += width + 1
        row = max(row, height)

    frames, curves = results["tracks"](common["game_image/anim/chara_name_only_fade_in_out.brlan"], support)
    if frames != 31:
        raise ValueError("unexpected name balloon fade")
    sample = runpy.run_path(str(here / "pack-race-banners.py"))["sample"]
    keys = curves[(b"chara_name_null", b"RLVC", 0, 16)]
    alpha = bytes(round(max(0, min(255, sample(keys, i)))) for i in range(frames))
    metadata = (map_x + start_x * .01 * scale_x, map_y + start_z * .01 * scale_z,
                math.cos(angle), math.sin(angle), marker_bounds[2] * SCALE, marker_bounds[3] * SCALE,
                text_x * SCALE, -text_y * SCALE, *(p * SCALE for p in line_bounds))
    return b"WCRHUDX1" + struct.pack("<12f", *metadata) + regions + alpha + pixels
