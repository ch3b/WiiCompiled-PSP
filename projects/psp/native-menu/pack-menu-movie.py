"""Convert a supplied silent menu THP into sequential PSP GU RGB565 frames."""
import argparse
from array import array
from pathlib import Path
import runpy
import struct
import sys


WIDTH, HEIGHT = 256, 128
HEADER_BYTES = 64


def pack(source, output):
    support = runpy.run_path(str(Path(__file__).with_name("pack-cup-page.py")))
    fps, count, frames = support["silent_thp"](source)
    rate = round(fps * 1000)
    if not 0 < rate <= 60000 or not 0 < count <= 3600:
        raise ValueError("unsupported menu movie timing")
    header = struct.pack("<8s4I", b"WCMOV001", WIDTH, HEIGHT, rate, count)
    with output.open("wb") as file:
        file.write(header.ljust(HEADER_BYTES, b"\0"))
        for jpeg in frames:
            width, height, rgb = support["thp_rgb"](jpeg)
            columns = [((2 * x + 1) * width // (2 * WIDTH)) * 3 for x in range(WIDTH)]
            pixels = array("H")
            for y in range(HEIGHT):
                row = ((2 * y + 1) * height // (2 * HEIGHT)) * width * 3
                for col in columns:
                    r, g, b = rgb[row + col:row + col + 3]
                    pixels.append((r >> 3) | ((g >> 2) << 5) | ((b >> 3) << 11))
            if sys.byteorder != "little":
                pixels.byteswap()
            pixels.tofile(file)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("movie", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    pack(args.movie, args.output)
