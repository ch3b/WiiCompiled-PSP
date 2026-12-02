"""Compare continuous exhaust effect updates against the supplied Wii routines."""

import argparse
import os
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    args = parser.parse_args()
    fixtures = Path(__file__).resolve().parent
    root = fixtures.parents[3]
    native = root / "projects/psp/native-course"
    cooker = runpy.run_path(str(native / "pack-race-fx.py"))
    extract = runpy.run_path(str(native.parent / "native-menu/pack-cup-page.py"))["extract"]
    common = extract(args.reference / "Assets/DATA/files/Race/Common.szs")
    records = cooker["read_effect_entries"](common["Effect/RKRace.breff"], b"REFF", 0)
    for name, _ in cooker["EXHAUST_EFFECTS"]:
        _, emitter, _ = cooker["read_curve_tables"](records[name])
        form_and_flags, = struct.unpack_from(">I", emitter, 4)
        delay, = struct.unpack_from(">H", emitter, 20)
        interval, = struct.unpack_from(">H", emitter, 24)
        count_randomness = 50 if name == "rk_gasSmokeOneTS" else 0
        if (form_and_flags, delay, interval, *emitter[14:16]) != (9, 0, 0, 0, count_randomness):
            raise ValueError(f"{name} no longer matches the supported exhaust emitter settings")
    generated = args.reference / "generated"
    routines = {
        "0d27a5f17ee8b7bf855c13b1": ("806B11B0",),
        "41d9f07bc04ea56898b3e60b": ("806A3D48",),
        "f818dc72cb0c0a8f7565b37f": ("80028D90", "80028E90"),
    }
    drop = {"abi_bridge.h", "memory.h", "ppc_runtime.h", "recomp_mod_loader.h"}
    drop = {f'#include "{name}"' for name in drop}
    drop.add("#undef MKW_STATIC_TRANSLATED_CALL")
    with tempfile.TemporaryDirectory(prefix="psp-exhaust-emission-") as scratch:
        out = Path(scratch)
        converted = []
        for shard, addresses in routines.items():
            source = (generated / f"build_shards/base_common/shard_{shard}.cpp").read_text()
            for address in addresses:
                marker = f'#line 1 "func_{address}.cpp"\n'
                _, found, tail = source.partition(marker)
                if not found:
                    raise ValueError(f"missing reference routine {address}")
                body = tail.partition('#line 1 "func_')[0]
                converted.append(marker + "\n".join(line for line in body.splitlines() if line not in drop))
        (out / "oracle.h").write_text("\n".join(converted))

        executable = out / "compare"
        subprocess.run([
            os.environ.get("CXX", "c++"), "-std=c++20", "-O2", "-ffp-contract=off",
            "-I", str(out), "-I", str(fixtures.parent / "race-exhaust-sockets"),
            "-I", str(root / "runtime/include"), "-I", str(native),
            str(fixtures / "compare.cpp"), "-o", str(executable),
        ], check=True)
        subprocess.run([executable, generated / "data_sections_init_blobs"], check=True)


if __name__ == "__main__":
    main()
