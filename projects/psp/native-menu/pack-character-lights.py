"""Convert WiiCompiled's GPU readbacks of Character Select lm_0 and lm_1 for the PSP."""
import argparse
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

SIDE = 32
GX_RGBA8 = 6
TEXTURE_BYTES = SIDE * SIDE * 4


def cook(decoder, diffuse, highlight, output):
    with TemporaryDirectory() as scratch:
        target = Path(scratch) / "reflection.rgba"
        maps = []
        for source in diffuse, highlight:
            if source.stat().st_size != TEXTURE_BYTES:
                raise ValueError(f"{source}: expected one 32×32 GX RGBA8 copy")
            subprocess.run(
                [decoder, str(GX_RGBA8), str(SIDE), str(SIDE), source, target],
                check=True,
            )
            rgba = target.read_bytes()
            if len(rgba) != TEXTURE_BYTES:
                raise ValueError(f"{source}: unexpected decoded texture size")
            maps.append(rgba)
    output.write_bytes(b"WCMLITE1" + b"".join(maps))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("decoder", type=Path)
    parser.add_argument("diffuse", type=Path)
    parser.add_argument("highlight", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    cook(args.decoder, args.diffuse, args.highlight, args.output)
