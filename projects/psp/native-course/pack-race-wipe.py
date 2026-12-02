"""Cook the single-player out-of-bounds shutter from the supplied Race.szs."""

import argparse
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile


def sample(keys, frame):
    for (a, start, outgoing), (b, end, incoming) in zip(keys, keys[1:]):
        if frame <= b:
            t = (frame - a) / (b - a)
            return ((2*t**3 - 3*t**2 + 1) * start + (t**3 - 2*t**2 + t) * (b-a) * outgoing
                    + (-2*t**3 + 3*t**2) * end + (t**3 - t**2) * (b-a) * incoming)
    return keys[-1][1]


def cook(archive, decoder):
    tool = Path(__file__).resolve().parents[1] / "native-menu"
    menu = runpy.run_path(str(tool / "pack-cup-page.py"))
    ui = runpy.run_path(str(tool / "wii-ui-source.py"))
    files = menu["extract"](archive)
    layout = files["game_image/blyt/wipe.brlyt"]
    pane, (x, y, sx, sy, width, height) = ui["pane"](layout, b"Normal")
    sections = dict(ui["chunks"](layout))
    _, view_width, view_height = struct.unpack_from(">I2f", sections[b"lyt1"])
    controls = files["game_image/ctrl/Wipe.brctr"]
    variants = (b"Wipe1P1Div", b"Wipe1P2Div", b"Wipe2P2Div", b"Wipe1P4Div", b"Wipe2P4Div",
                b"Wipe3P4Div", b"Wipe4P4Div")
    root_x, root_y, root_sx, root_sy = next(ui["controls"](controls, variants))
    if (root_x, root_y, root_sx, root_sy) != (0, 0, 1, 1) or (view_width, view_height) != (640, 480):
        raise ValueError("unexpected single-player shutter framing")
    material = sections[b"mat1"]
    offset = struct.unpack_from(">I", material, 4)[0] - 8
    layer, wrap_u, wrap_v = struct.unpack_from(">HBB", material, offset + 64)
    tex_s, tex_t, rotation, scale_s, scale_t = struct.unpack_from(">5f", material, offset + 68)
    if ((pane[1], x, y, sx, sy) != (4, 0, 0, 1, 1)
            or (layer, wrap_u & 3, wrap_v & 3, tex_s, tex_t, rotation, scale_s) != (0, 0, 0, 0, -1, 0, 1)):
        raise ValueError("unexpected shutter pane or texture transform")

    animation = dict(ui["chunks"](files["game_image/anim/wipe_Normal.brlan"]))[b"pai1"]
    count, = struct.unpack_from(">H", animation)
    track = bytes(animation).index(b"RLTS")
    if count != 221 or bytes(animation[track+12:track+18]) != bytes.fromhex("000102000004"):
        raise ValueError("unexpected shutter texture animation")
    keys = list(struct.iter_unpack(">3f", animation[-48:]))
    if [key[0] for key in keys] != [0, 90, 130, 220]:
        raise ValueError("unexpected shutter animation keys")

    tpl = files["game_image/timg/ij_wipe_a.tpl"]
    image, = struct.unpack_from(">I", tpl, 12)
    rows, cols, fmt, pixels = struct.unpack_from(">HHII", tpl, image)
    if (rows, cols, fmt) != (256, 8, 0):
        raise ValueError("expected the original I4 shutter mask")
    with tempfile.TemporaryDirectory() as tmp:
        raw, rgba = Path(tmp) / "wipe.gx", Path(tmp) / "wipe.rgba"
        raw.write_bytes(tpl[pixels:])
        subprocess.run([decoder, str(fmt), str(cols), str(rows), raw, rgba], check=True)
        data = rgba.read_bytes()
    mask = []
    for row in range(rows):
        pixels = data[row*cols*4:(row+1)*cols*4]
        if len(pixels) != cols*4 or pixels != pixels[:4] * cols:
            raise ValueError("shutter mask varies across a row")
        mask.extend([pixels[3] >> 4 << 12] * cols)
    offsets = [sample(keys, tick * (count - 1) / 180) for tick in range(181)]
    # EGG::Screen's widescreen canvas (gx_dynamic_aspect.h) is 832 by 456.
    # The native draw scales these normalized dimensions for the target aspect.
    return (struct.pack("<8s3f181f", b"WCWIPE02", width/832, height/456, scale_t, *offsets)
            + struct.pack(f"<{len(mask)}H", *mask))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("decoder", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_bytes(cook(args.archive, args.decoder))
