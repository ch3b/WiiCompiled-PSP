"""Compare the native driver curves against the original PAL WiiCompiled routines."""

import argparse
import os
from pathlib import Path
import re
import runpy
import struct
import subprocess
import tempfile


SPARSE32, SPARSE48, SPARSE96, SAMPLED8 = range(1, 5)
CLIPS = {b"drive", b"drift_l", b"drift_r"}
ROUTINES = ("80053FB0", "800540F0", "80054270", "80054460")
RUNTIME_INCLUDES = {
    '#include "ppc_runtime.h"',
    '#include "abi_bridge.h"',
    '#include "memory.h"',
    '#include "recomp_mod_loader.h"',
}


def u32(data, offset):
    return struct.unpack_from(">I", data, offset)[0]


def extract_routines(shard):
    text = shard.read_text(encoding="utf-8")
    for address in ROUTINES:
        marker = f'#line 1 "func_{address}.cpp"\n'
        _, present, body = text.partition(marker)
        if not present:
            raise ValueError(f"missing WiiCompiled routine {address}")
        routine = body.partition('#line 1 "func_')[0]
        # The checked-in shards use the full runtime includes. Replace those
        # includes with the small host shim used by the isolated comparison.
        lines = [line for line in routine.splitlines() if line not in RUNTIME_INCLUDES]
        yield marker + "\n".join(lines)


def read_clips(data):
    for match in re.finditer(b"CHR0", data):
        start = match.start()
        if start + 44 > len(data):
            continue
        size, version, _, group_offset, _, name_delta = struct.unpack_from(">IIiIii", data, start + 4)
        if version != 5 or not 44 <= size <= len(data) - start:
            continue
        name_at = start + name_delta
        if not 0 <= name_at < len(data):
            continue
        end_of_name = data.find(b"\0", name_at)
        name = data[name_at:end_of_name]
        if name in CLIPS:
            yield name, start, size, start + group_offset


def extract_channels(data, clip_start, clip_size, group):
    final_frame, = struct.unpack_from(">H", data, clip_start + 32)
    for index in range(u32(data, group + 4)):
        node = group + u32(data, group + 36 + 16 * index)
        flags = u32(data, node + 4)
        cursor = node + 8
        component_fields = ((4, 13, 25, 3), (5, 16, 27, 7), (6, 19, 30, 3))
        for component, (isotropic, fixed, shift, mask) in enumerate(component_fields):
            if not flags & (1 << (22 + component)):
                continue
            for axis in range(1 if flags & (1 << isotropic) else 3):
                entry = u32(data, cursor)
                cursor += 4
                if flags & (1 << (fixed + axis)):
                    continue
                form = (flags >> shift) & mask
                begin = node + entry
                if form == SAMPLED8:
                    end = begin + 8 + final_frame + 1
                elif form in (SPARSE32, SPARSE48, SPARSE96):
                    count, = struct.unpack_from(">H", data, begin)
                    if not count:
                        raise ValueError("empty keyframe table")
                    header, stride = {SPARSE32: (16, 4), SPARSE48: (16, 6), SPARSE96: (8, 12)}[form]
                    end = begin + header + count * stride
                else:
                    raise ValueError(f"unexpected source CHR0 format {form}")
                if not clip_start < begin < end <= clip_start + clip_size:
                    raise ValueError("channel is outside the CHR0 section")
                yield form, final_frame, data[begin:end]


def collect_fixture(reference, native_cooker, roster):
    extract = runpy.run_path(str(native_cooker))["extract"]
    asset_dir = reference / "Assets/DATA/files/Race/Kart"
    fixture = bytearray()
    counts = dict.fromkeys((SPARSE32, SPARSE48, SPARSE96, SAMPLED8), 0)
    archives = [asset_dir / f"mdf_kart-{suffix}.szs" for suffix in ("lg", "mr")]
    if roster is not None:
        for line in roster.read_text().splitlines():
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            _, _, name = line.split(maxsplit=2)
            archive = (roster.parent / name).resolve()
            if not archive.is_relative_to(asset_dir.resolve()):
                raise ValueError(f"{archive} is outside the supplied Kart paths")
            archives.append(archive)
    resources = set()
    for archive in dict.fromkeys(archives):
        data = bytes(extract(archive)["driver_model.brres"])
        if data in resources:
            continue
        resources.add(data)
        seen = set()
        for name, start, size, group in read_clips(data):
            seen.add(name)
            for form, final_frame, channel in extract_channels(data, start, size, group):
                counts[form] += 1
                fixture.extend(struct.pack(">BHH", form, len(channel), final_frame))
                fixture.extend(channel)
        if seen != CLIPS:
            raise ValueError(f"missing driver clips in {archive}")
    expected = {SPARSE32: 150, SPARSE48: 4, SPARSE96: 0, SAMPLED8: 18}
    if roster is None and counts != expected:
        raise ValueError(f"unexpected source channel coverage {counts}")
    if roster is not None and not all(counts.values()):
        raise ValueError(f"missing encoding in supplied roster fixture {counts}")
    return fixture


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="local PAL WiiCompiled checkout")
    parser.add_argument("chr0_shard", type=Path, help="translated shard containing func_80054270")
    parser.add_argument("kinoko", type=Path, help="native port's Kinoko source checkout")
    parser.add_argument("--roster", type=Path, help="audit all supplied driver_model.brres in this bank roster")
    args = parser.parse_args()

    tests = Path(__file__).resolve().parent
    root = tests.parents[3]
    native = root / "projects/psp/native-course"
    blobs = args.reference / "generated/data_sections_init_blobs"
    sdata2 = (blobs / "_sdata2.bin").read_bytes()
    arithmetic = 0x8000 - 29792

    with tempfile.TemporaryDirectory(prefix="psp-driver-curve-") as scratch:
        out = Path(scratch)
        original = out / "original.cpp"
        routines = "\n".join(extract_routines(args.chr0_shard))
        original.write_text('#include "guest_abi/guest_abi.h"\n' + routines, encoding="utf-8")
        (out / "constants").write_bytes(sdata2[arithmetic:arithmetic + 32])
        (out / "source-curves").write_bytes(
            collect_fixture(args.reference, native.parent / "native-menu/pack-cup-page.py", args.roster)
        )
        executable = out / "compare"
        subprocess.run([
            os.environ.get("CXX", "c++"), "-std=c++23", "-O2", "-ffp-contract=off",
            "-I", str(tests), "-I", str(root / "runtime/include"), "-I", str(native),
            "-isystem", str(args.kinoko / "include"), "-isystem", str(args.kinoko / "source"),
            str(tests / "compare.cpp"), str(original), "-o", str(executable),
        ], check=True)
        subprocess.run([executable, out], check=True)


if __name__ == "__main__":
    main()
