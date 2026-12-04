"""Split the supplied Grand Prix THP atlas into native PSP cup previews."""

import argparse
from array import array
from contextlib import ExitStack
from pathlib import Path
import runpy
import struct
import sys

here = Path(__file__).parent
movie = runpy.run_path(str(here / "pack-menu-movie.py"))
source_ui = runpy.run_path(str(here / "pack-cup-page.py"))
WIDTH, HEIGHT = movie["WIDTH"], movie["HEIGHT"]
CUP_WIDTH, CUP_HEIGHT = 336, 180


def pack(source, output):
    fps, count, frames = source_ui["silent_thp"](source)
    rate = round(fps * 1000)
    if not 0 < rate <= 60000 or not 0 < count <= 3600:
        raise ValueError("unsupported cup preview timing")
    header = struct.pack("<8s4I", b"WCMOV001", WIDTH, HEIGHT, rate, count)
    columns = [((2 * x + 1) * CUP_WIDTH // (2 * WIDTH)) * 3 for x in range(WIDTH)]
    rows = [(2 * y + 1) * CUP_HEIGHT // (2 * HEIGHT) for y in range(HEIGHT)]
    output.mkdir(parents=True, exist_ok=True)
    with ExitStack() as stack:
        streams = [stack.enter_context((output / f"cup-{index}.movie").open("wb"))
                   for index in range(8)]
        for stream in streams:
            stream.write(header.ljust(movie["HEADER_BYTES"], b"\0"))
        for frame in frames:
            width, height, rgb = source_ui["thp_rgb"](frame)
            # Wii clips occupy the first 720 of 736 source lines.
            if (width, height) != (672, 736):
                raise ValueError("unexpected cup preview source atlas")
            for index, stream in enumerate(streams):
                base_x = (index % 2) * CUP_WIDTH * 3
                base_y = (index // 2) * CUP_HEIGHT
                pixels = array("H")
                for y in rows:
                    row = (base_y + y) * width * 3 + base_x
                    for x in columns:
                        r, g, b = rgb[row + x:row + x + 3]
                        pixels.append((r >> 3) | ((g >> 2) << 5) | ((b >> 3) << 11))
                if sys.byteorder != "little":
                    pixels.byteswap()
                pixels.tofile(stream)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("movie", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    pack(args.movie, args.output)
