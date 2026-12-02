"""Compare native particle curves against the supplied Wii exhaust evaluators."""

import argparse
import os
from pathlib import Path
import runpy
import subprocess
import tempfile


def reference_routines(reference):
    shard_dir = reference / "generated/build_shards/base_common"
    shards = {
        "shard_f818dc72cb0c0a8f7565b37f.cpp": ("80029E20", "80021478"),
        "shard_7db093e5dc9c15b6720d9a3f.cpp": ("8002B100", "8002E9B0"),
    }
    runtime_headers = {"abi_bridge.h", "memory.h", "ppc_runtime.h", "recomp_mod_loader.h"}
    drop = {f'#include "{header}"' for header in runtime_headers}
    drop.add("#undef MKW_STATIC_TRANSLATED_CALL")
    for shard, addresses in shards.items():
        source = (shard_dir / shard).read_text()
        for address in addresses:
            marker = f'#line 1 "func_{address}.cpp"\n'
            _, found, remainder = source.partition(marker)
            if not found:
                raise ValueError(f"missing reference routine {address}")
            routine = remainder.partition('#line 1 "func_')[0]
            yield marker + "\n".join(line for line in routine.splitlines() if line not in drop)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="local PAL WiiCompiled source checkout")
    args = parser.parse_args()
    fixtures = Path(__file__).resolve().parent
    root = fixtures.parents[3]
    native = root / "projects/psp/native-course"
    cooker = runpy.run_path(str(native / "pack-race-fx.py"))
    extract = runpy.run_path(str(native.parent / "native-menu/pack-cup-page.py"))["extract"]
    common = extract(args.reference / "Assets/DATA/files/Race/Common.szs")
    emitters = cooker["read_effect_entries"](common["Effect/RKRace.breff"], b"REFF", 0)

    with tempfile.TemporaryDirectory(prefix="psp-smoke-curves-") as scratch:
        out = Path(scratch)
        (out / "oracle.h").write_text("\n".join(reference_routines(args.reference)))
        blobs = args.reference / "generated/data_sections_init_blobs"
        for name in ("_rodata.bin", "_data.bin", "_sdata2.bin"):
            (out / name).write_bytes((blobs / name).read_bytes())
        for name, _ in cooker["EXHAUST_EFFECTS"]:
            (out / (name + ".reff")).write_bytes(emitters[name])
            curves, _, _ = cooker["read_curve_tables"](emitters[name])
            for curve in curves:
                offset = curve.get("parameter_byte_offset")
                if curve["target"] == "particle" and offset in (3, 16, 24):
                    (out / f"{name}.{offset}.curve").write_bytes(
                        bytes.fromhex(curve["header_hex"] + "".join(curve["blocks_hex"])))

        executable = out / "compare"
        subprocess.run([
            os.environ.get("CXX", "c++"), "-std=c++23", "-O2", "-ffp-contract=off",
            "-I", str(out), "-I", str(fixtures.parent / "race-exhaust-sockets"),
            "-I", str(root / "runtime/include"), "-I", str(native),
            str(fixtures / "compare.cpp"), "-o", str(executable),
        ], check=True)
        subprocess.run([executable, out], check=True)


if __name__ == "__main__":
    main()
