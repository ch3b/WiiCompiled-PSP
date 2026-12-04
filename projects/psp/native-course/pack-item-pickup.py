"""Extract the supplied Wii pickup emitters without rewriting their parameters."""

import argparse
from pathlib import Path
import runpy
import struct


EMITTERS = ("rk_itemBox", "rk_itemBox_chip", "rk_itemBox_hahen")
SINE_TABLE_ADDRESS = 0x80248010
SINE_TABLE_BYTES = 256 * 4 * 4


def read_sine_table(dol):
    source = dol.read_bytes()
    # nw4r::ef::PSSinCosRad (80036ff0) reads 256 rows of sin, cos,
    # and their respective first differences from this address.
    offsets = struct.unpack_from(">18I", source)
    addresses = struct.unpack_from(">18I", source, 0x48)
    sizes = struct.unpack_from(">18I", source, 0x90)
    for offset, address, size in zip(offsets, addresses, sizes):
        relative = SINE_TABLE_ADDRESS - address
        if relative >= 0 and relative + SINE_TABLE_BYTES <= size:
            start = offset + relative
            table = source[start:start + SINE_TABLE_BYTES]
            if len(table) == SINE_TABLE_BYTES:
                return table
    raise ValueError("missing pickup sin/cos table in the supplied DOL sections")


def cook(common, dol):
    here = Path(__file__).resolve().parent
    extract = runpy.run_path(str(here.parent / "native-menu" / "pack-cup-page.py"))["extract"]
    effects = runpy.run_path(str(here / "pack-race-fx.py"))
    common_files = extract(common)
    entries = effects["read_effect_entries"](common_files["Effect/RKRace.breff"], b"REFF", 0)
    records = []
    for suffix in ("", "S"):
        names = tuple(name + suffix for name in EMITTERS)
        root, chips, shards = (entries[name] for name in names)
        curves, _, _ = effects["read_curve_tables"](root)
        children = tuple(child for curve in curves for child in curve.get("child_names", ()))
        if children != names[1:]:
            raise ValueError(f"unexpected pickup child emitters: {children}")
        if b"rk_firechip\0" not in bytes(chips) or b"itemBox1\0" not in bytes(shards):
            raise ValueError("pickup child textures differ from the supplied race FX atlas")
        for record in (root, chips, shards):
            effects["read_curve_tables"](record)
            records.append(bytes(record))

    directory = [b"WCPICK02"]
    offset = 8 + len(records) * 8
    for record in records:
        directory.append(struct.pack("<II", offset, len(record)))
        offset += len(record)
    return b"".join(directory + records) + read_sine_table(dol)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("common", type=Path, help="supplied Race/Common.szs")
    parser.add_argument("dol", type=Path, help="supplied main.dol for particle sine table extraction")
    parser.add_argument("output", type=Path, help="destination item pickup emitter bank")
    args = parser.parse_args()
    try:
        args.output.write_bytes(cook(args.common, args.dol))
    except (KeyError, OSError, ValueError, struct.error) as error:
        parser.exit(1, f"pack-item-pickup: {error}\n")


if __name__ == "__main__":
    main()
