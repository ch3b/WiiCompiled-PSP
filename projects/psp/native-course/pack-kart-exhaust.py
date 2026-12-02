"""Cook the original Common.szs kart exhaust socket records for the PSP."""

import argparse
from pathlib import Path
import runpy
import struct


extract = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                             "native-menu" / "pack-cup-page.py"))["extract"]

# LoadKartPartsDisp/GetKartPartsDispEntry (805924cc/80592558) skip the
# four-byte count and index display records by their 336-byte stride.
KART_DISPLAY_BYTES = 336
# GetExhaustParticleSet (80590958) selects 24-byte groups starting at +248.
# The exhaust transform loop (806a0b4c) consumes exactly two groups.
EXHAUST_OFFSET = 248


def cook(common):
    display = extract(common)["kartPartsDispParam.bin"]
    if len(display) < 4:
        raise ValueError("truncated kartPartsDispParam.bin header")
    count, = struct.unpack_from(">I", display)
    if not 0 < count <= 0xFFFF or len(display) != 4 + count * KART_DISPLAY_BYTES:
        raise ValueError("invalid kartPartsDispParam.bin record count or length")

    output = bytearray(struct.pack("<4sHH", b"KEXH", 1, count))
    for kart in range(count):
        offset = 4 + kart * KART_DISPLAY_BYTES + EXHAUST_OFFSET
        # Copy the selector, position and two rotation fields as raw words.
        # This preserves float bits and leaves selector handling to the caller.
        groups = struct.unpack_from(">12I", display, offset)
        output.extend(struct.pack("<12I", *groups))
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("common", type=Path, help="original Race/Common.szs")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_bytes(cook(args.common))


if __name__ == "__main__":
    main()
