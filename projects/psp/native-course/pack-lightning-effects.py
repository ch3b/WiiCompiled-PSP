"""Convert the original Lightning and Thunder Cloud effect resources for PSP."""

from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
import runpy
from struct import Struct
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent
PREFIXES = ("rk_thunder", "rk_kaminariGumo")
HEADER = Struct("<8s3I")
EMITTER = Struct("<32sII")
TEXTURE = Struct("<32sIII")


def cook(common, decoder):
    fx = runpy.run_path(str(HERE / "pack-race-fx.py"))
    extract = runpy.run_path(str(HERE.parent / "native-menu" / "pack-cup-page.py"))["extract"]
    files = extract(common)
    records = fx["read_effect_entries"](files["Effect/RKRace.breff"], b"REFF", 0)
    textures = fx["read_effect_entries"](files["Effect/RKRace.breft"], b"REFT", 32)
    lightning = {name: data for name, data in records.items() if name.startswith(PREFIXES)}
    required = {"rk_thunder", "rk_thunderS", "rk_thunderBiri", "rk_kaminariGumoPre",
                "rk_kaminariGumo", "rk_kaminariGumoS", "rk_kaminariGumoVan", "rk_kaminariGumoVanS"}
    if not required <= lightning.keys():
        raise ValueError("Missing original Lightning root emitters")

    texture_names = set()
    for emitter in lightning.values():
        curves, _, particle = fx["read_curve_tables"](emitter)
        sections = [bytes(particle)]
        for curve in curves:
            if not set(curve.get("child_names", ())) <= lightning.keys():
                raise ValueError("Missing child emitter from Lightning resource bank")
            if curve["command"] == 4:
                sections.extend(bytes.fromhex(block) for block in curve["blocks_hex"])
        for name in textures:
            if any(name.encode("ascii") + b"\0" in section for section in sections):
                texture_names.add(name)

    texture_table = HEADER.size + EMITTER.size * len(lightning)
    bank = bytearray(texture_table + TEXTURE.size * len(texture_names))

    def append(payload):
        bank.extend(bytes(-len(bank) % 16))
        offset = len(bank)
        bank.extend(payload)
        return offset

    def name_bytes(name):
        encoded = name.encode("ascii")
        if len(encoded) >= 32:
            raise ValueError(f"Lightning resource name is too long: {name}")
        return encoded

    for i, (name, emitter) in enumerate(sorted(lightning.items())):
        offset = append(emitter)
        EMITTER.pack_into(bank, HEADER.size + i * EMITTER.size, name_bytes(name), offset, len(emitter))
    size = Struct(">HH")
    with TemporaryDirectory() as directory:
        for i, name in enumerate(sorted(texture_names)):
            source = textures[name]
            width, height = size.unpack_from(source, 4)
            pixels = fx["decode_texture"](source, decoder, Path(directory), width, height)
            offset = append(pixels)
            TEXTURE.pack_into(bank, texture_table + i * TEXTURE.size, name_bytes(name), width, height, offset)

    HEADER.pack_into(bank, 0, b"WCLTFX01", len(bank), len(lightning), len(texture_names))
    return bank


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("common", type=Path)
    parser.add_argument("decoder", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    bank = cook(args.common, args.decoder.resolve())
    args.output.write_bytes(bank)
    print(f"Lightning effects bytes={len(bank)} sha256={sha256(bank).hexdigest()}")


if __name__ == "__main__":
    main()
