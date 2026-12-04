"""Extract the source Blooper ink emitter banks and RGBA textures."""

from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
import runpy
from struct import Struct
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent
HEADER = Struct("<8s3I")
RECORD = Struct("<2I")
TEXTURE = Struct("<3I")
FAMILIES = ("A", "B", "A0", "B0", "C0")
MAPS = ("gessoSumi2I4", "gessoInd2_3", "gessoInd7_3_", "gessoSumi1", "gessoSumi0")


def cook(common, decoder):
    tools = runpy.run_path(str(HERE / "pack-race-fx.py"))
    extract = runpy.run_path(str(HERE.parent / "native-menu" / "pack-cup-page.py"))["extract"]
    files = extract(common)
    emitters = tools["read_effect_entries"](files["Effect/RKRace.breff"], b"REFF", 0)
    textures = tools["read_effect_entries"](files["Effect/RKRace.breft"], b"REFT", 32)
    names = tuple(f"rk_gesso{family}_{slot}P" for slot in range(1, 13) for family in FAMILIES)
    texture_table = HEADER.size + len(names) * RECORD.size
    bank = bytearray(texture_table + len(MAPS) * TEXTURE.size)
    for index, name in enumerate(names):
        record = emitters[name]
        curves, params, _ = tools["read_curve_tables"](record)
        duration, life = Struct(">HH").unpack_from(params, 8)
        if duration != 1 or life != 450:
            raise ValueError(f"Unexpected source Blooper ink duration in {name}")
        # A/B use the ordinary ink texture. The three deep splat
        # emitters carry both texture names in their initial texture curve.
        texture_curves = [
            curve for curve in curves
            if curve["target"] == "particle" and curve["in_initial_prefix"]
            and curve["command"] == 4 and bytes.fromhex(curve["header_hex"])[1] == 104
        ]
        if len(texture_curves) != 1:
            raise ValueError(f"{name}: missing initial ink texture curve")
        names_block = bytes.fromhex(texture_curves[0]["blocks_hex"][3])
        expected = (MAPS[0],) if index % len(FAMILIES) < 2 else (MAPS[4], MAPS[3])
        if int.from_bytes(names_block[:2], "big") != len(expected):
            raise ValueError(f"{name}: unexpected number of ink textures")
        cursor = 4 + 4 * len(expected)
        for texture_name in expected:
            token = texture_name.encode("ascii") + b"\0"
            framed = len(token).to_bytes(2, "big") + token
            if not names_block[cursor:].startswith(framed):
                raise ValueError(f"{name}: unexpected ink texture selection")
            cursor += len(framed)
        bank.extend(bytes(-len(bank) % 16))
        RECORD.pack_into(bank, HEADER.size + index * RECORD.size, len(bank), len(record))
        bank.extend(record)
    with TemporaryDirectory() as directory:
        for index, name in enumerate(MAPS):
            texture = textures[name]
            width, height = Struct(">2H").unpack_from(texture, 4)
            rgba = tools["decode_texture"](texture, decoder, Path(directory), width, height)
            bank.extend(bytes(-len(bank) % 16))
            TEXTURE.pack_into(bank, texture_table + index * TEXTURE.size, width, height, len(bank))
            bank.extend(rgba)
    HEADER.pack_into(bank, 0, b"WCGESSO1", len(bank), len(names), len(MAPS))
    return bank


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("common", type=Path)
    parser.add_argument("decoder", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    payload = cook(args.common, args.decoder.resolve())
    args.output.write_bytes(payload)
    print(f"Blooper ink bytes={len(payload)} sha256={sha256(payload).hexdigest()}")


if __name__ == "__main__":
    main()
