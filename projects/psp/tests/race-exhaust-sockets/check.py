"""Compare native exhaust outlet projections to the supplied WiiCompiled code."""

import argparse
import os
from pathlib import Path
import runpy
import subprocess
import tempfile


ROUTINES = {
    "39b257e1414c9e7195078381": ("806A0B4C",),
    "11dd5b3c996150438475ceef": ("8022FF98", "802303F8", "80230410", "8022F860", "8022F86C"),
    "5d10de901570baa5e8d8c9f4": ("80085110", "80085180"),
    "fc526a9ad1caba23ee4ef96f": ("8019A91C", "80199D64"),
}


def extract_routines(shards):
    for name, addresses in ROUTINES.items():
        text = (shards / f"shard_{name}.cpp").read_text()
        for address in addresses:
            marker = f'#line 1 "func_{address}.cpp"\n'
            _, found, remainder = text.partition(marker)
            if not found:
                raise ValueError(f"missing reference routine {address}")
            yield marker + remainder.partition('#line 1 "func_')[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="local PAL WiiCompiled checkout")
    parser.add_argument("translated_shards", type=Path, help="reference translated/shards/base_common")
    parser.add_argument("kinoko", type=Path, help="native port's Kinoko source checkout")
    args = parser.parse_args()

    fixtures = Path(__file__).resolve().parent
    root = fixtures.parents[3]
    native = root / "projects/psp/native-course"
    cooker = runpy.run_path(str(native / "pack-kart-exhaust.py"))
    blobs = args.reference / "generated/data_sections_init_blobs"

    with tempfile.TemporaryDirectory(prefix="psp-exhaust-sockets-") as scratch:
        out = Path(scratch)
        original = out / "original.cpp"
        original.write_text("\n".join(extract_routines(args.translated_shards)))
        stock = cooker["cook"](args.reference / "Assets/DATA/files/Race/Common.szs")
        (out / "stock.kexh").write_bytes(stock)

        constants = 0x808A0000 - 10592 - 0x805102E0
        static_r = (blobs / "StaticR.bin").read_bytes()
        (out / "socket-constants.bin").write_bytes(static_r[constants:constants + 88])
        trig_table = 0x80248010 - 0x80244EC0
        rodata = (blobs / "_rodata.bin").read_bytes()
        (out / "trig-table.bin").write_bytes(rodata[trig_table:trig_table + 4096])
        for section in ("sdata", "sdata2"):
            (out / f"{section}.bin").write_bytes((blobs / f"_{section}.bin").read_bytes())

        executable = out / "compare"
        subprocess.run([
            os.environ.get("CXX", "c++"), "-std=c++23", "-O2", "-ffp-contract=off",
            "-I", str(fixtures), "-I", str(root / "runtime/include"), "-I", str(native),
            "-isystem", str(args.kinoko / "include"), "-isystem", str(args.kinoko / "source"),
            str(fixtures / "compare.cpp"), str(original), "-o", str(executable),
        ], check=True)
        subprocess.run([executable, out], check=True)


if __name__ == "__main__":
    main()
