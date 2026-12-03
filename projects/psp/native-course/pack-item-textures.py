"""Convert all staged authored item TEX0 levels with the offline texture decoder."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import tempfile

from abmatt.brres.brres import Brres

TILES = {1: (8, 4), 3: (4, 4), 4: (4, 4), 5: (4, 4), 14: (8, 8)}


def cook(archives, decoder, temporary, bank):
    records = []
    for archive in archives:
        resource = Brres(str(archive), read_file=True)
        for tex in resource.textures:
            tile_x, tile_y = TILES[tex.format]
            data_offset = 0
            levels = []
            for level in range(tex.num_images):
                width, height = max(1, tex.width >> level), max(1, tex.height >> level)
                blocks_x = (width + tile_x - 1) // tile_x
                blocks_y = (height + tile_y - 1) // tile_y
                encoded_size = blocks_x * blocks_y * 32
                encoded = tex.data[data_offset:data_offset + encoded_size]
                if len(encoded) != encoded_size:
                    raise ValueError(f"Truncated {archive.name}:{tex.name} level {level}")
                source, target = temporary / "tex.gx", temporary / "tex.rgba"
                source.write_bytes(encoded)
                subprocess.run([decoder, str(tex.format), str(width), str(height), source, target], check=True)
                decoded = target.read_bytes()
                if len(decoded) != width * height * 4:
                    raise ValueError(f"Invalid decoded extent for {archive.name}:{tex.name} level {level}")
                bank.write(bytes(-bank.tell() % 16))
                levels.append(dict(offset=bank.tell(), width=width, height=height, size=len(decoded),
                                   original_sha256=sha256(encoded).hexdigest()))
                bank.write(decoded)
                data_offset += encoded_size
            if data_offset != len(tex.data):
                raise ValueError(f"Unconsumed texture data for {archive.name}:{tex.name}")
            records.append(dict(archive=archive.name, texture=tex.name, gx_format=tex.format,
                                levels=levels))
    return records


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("resources", type=Path)
    parser.add_argument("decoder", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    args.destination.mkdir(parents=True, exist_ok=True)
    archives = sorted(args.resources.glob("*.brres"))
    if not archives:
        raise ValueError("No staged item model archives")
    with tempfile.TemporaryDirectory(dir=args.destination) as tempdir:
        temporary = Path(tempdir)
        binary, manifest = temporary / "item-textures.rgba", temporary / "item-textures.json"
        with binary.open("wb") as bank:
            records = cook(archives, args.decoder.resolve(), temporary, bank)
        manifest.write_text(json.dumps(records, indent=2) + "\n")
        binary.replace(args.destination / binary.name)
        manifest.replace(args.destination / manifest.name)
    print(f"Converted {len(records)} textures and {sum(len(r['levels']) for r in records)} mip levels "
          f"from {len(archives)} supplied item archives")


if __name__ == "__main__":
    main()
