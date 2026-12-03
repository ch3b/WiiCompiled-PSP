"""Pack the twelve localized Wii race rank textures into a PSP 4444 atlas."""
import argparse
from pathlib import Path
import runpy
import struct

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("localized", type=Path)
parser.add_argument("output", type=Path)
args = parser.parse_args()
support = runpy.run_path(str(Path(__file__).resolve().parents[1] / "native-menu" / "pack-cup-page.py"))
source = support["extract"](args.localized)
atlas = bytearray(128 * 128 * 2)
for slot in range(12):
    name = f"game_image/timg/tt_position_no_st_64x64_{slot + 1:02}.tpl"
    width, height, read = support["texture"](source[name])
    left, top = (slot % 4) * 32, (slot // 4) * 32
    for y in range(32):
        for x in range(32):
            texel = read((2*x+1)*width//64, (2*y+1)*height//64)
            struct.pack_into("<H", atlas, ((top + y) * 128 + left + x) * 2, texel)
args.output.write_bytes(atlas)
