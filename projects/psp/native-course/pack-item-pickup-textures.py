"""Decode all source maps referenced by the Wii item-box pickup emitters."""

from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
import runpy
from struct import Struct
from tempfile import TemporaryDirectory


MAPS = (("rk_firechip", 8, 16), ("colorNoisekira", 32, 32), ("itemBox1", 64, 64))
EMITTER_MAPS = {
    "rk_itemBox_chip": ("rk_firechip", "colorNoisekira"),
    "rk_itemBox_hahen": ("colorNoisekira", "itemBox1"),
}
HEADER = Struct("<8s2I")
MAP = Struct("<3I")
HERE = Path(__file__).resolve().parent


def cook(common, decoder):
    fx = runpy.run_path(str(HERE / "pack-race-fx.py"))
    extract = runpy.run_path(str(HERE.parent / "native-menu" / "pack-cup-page.py"))["extract"]
    files = extract(common)
    emitters = fx["read_effect_entries"](files["Effect/RKRace.breff"], b"REFF", 0)
    textures = fx["read_effect_entries"](files["Effect/RKRace.breft"], b"REFT", 32)

    for name, maps in EMITTER_MAPS.items():
        _, _, particle = fx["read_curve_tables"](emitters[name])
        end = 0
        for texture in maps:
            end = bytes(particle).index(texture.encode("ascii") + b"\0", end) + len(texture) + 1

    output = bytearray(HEADER.size + MAP.size * len(MAPS))
    with TemporaryDirectory() as directory:
        for i, (name, w, h) in enumerate(MAPS):
            rgba = fx["decode_texture"](textures[name], decoder, Path(directory), w, h)
            output.extend(bytes(-len(output) % 16))
            MAP.pack_into(output, HEADER.size + MAP.size * i, w, h, len(output))
            output.extend(rgba)
    HEADER.pack_into(output, 0, b"WCPICKTX", len(output), len(MAPS))
    return output


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("common", type=Path)
    parser.add_argument("decoder", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    payload = cook(args.common, args.decoder.resolve())
    args.output.write_bytes(payload)
    print(f"Pickup textures bytes={len(payload)} sha256={sha256(payload).hexdigest()}")


if __name__ == "__main__":
    main()
