"""Compare continuous exhaust effect updates against the supplied Wii routines."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    args = parser.parse_args()
    fixtures = Path(__file__).resolve().parent
    root = fixtures.parents[3]
    generated = args.reference / "generated"
    routines = {
        "806B11B0": "0d27a5f17ee8b7bf855c13b1",
        "806A3D48": "41d9f07bc04ea56898b3e60b",
    }
    drop = {"abi_bridge.h", "memory.h", "ppc_runtime.h", "recomp_mod_loader.h"}
    drop = {f'#include "{name}"' for name in drop}
    with tempfile.TemporaryDirectory(prefix="psp-exhaust-emission-") as scratch:
        out = Path(scratch)
        converted = []
        for address, shard in routines.items():
            source = (generated / f"build_shards/base_common/shard_{shard}.cpp").read_text()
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
            "-I", str(root / "runtime/include"), "-I", str(root / "projects/psp/native-course"),
            str(fixtures / "compare.cpp"), "-o", str(executable),
        ], check=True)
        subprocess.run([executable, generated / "data_sections_init_blobs"], check=True)


if __name__ == "__main__":
    main()
