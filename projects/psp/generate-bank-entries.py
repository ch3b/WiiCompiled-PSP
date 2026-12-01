"""Generate typed resident entry points for the functions in a banked PSP ELF."""
import argparse
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("elf", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--sources", type=Path, default=Path("generated/build_shards/base_common"))
parser.add_argument("--bin", type=Path, default=Path("build-psp/pspdev/bin"))
args = parser.parse_args()

sections = subprocess.check_output([str(args.bin / "psp-readelf"), "-SW", str(args.elf)], text=True)
banks = [(int(start, 16), int(size, 16)) for start, size in re.findall(
    r"\.mkw_bank_\d+\s+PROGBITS\s+(\w+)\s+\w+\s+(\w+)", sections)]
if not banks:
    parser.error("the ELF has no PSP code banks")

symbols = subprocess.check_output([str(args.bin / "psp-nm"), "--defined-only", str(args.elf)], text=True)
entries = {}
for start, name in re.findall(r"^(\w+) [TW] (func_\w+)$", symbols, re.MULTILINE):
    address = int(start, 16)
    if any(base <= address < base + size for base, size in banks):
        entries[name] = address

definition = re.compile(
    r'^extern "C" (?:MKW_PPC_\w+ )*(\w+) (func_\w+)\(([^\n()]*)\)\s*\{', re.MULTILINE)
signatures = {}
for source in sorted(args.sources.glob("*.cpp")):
    for result, name, parameters in definition.findall(source.read_text()):
        if name in entries:
            signatures[name] = result, parameters

missing = entries.keys() - signatures.keys()
if missing:
    parser.error(f"missing generated signatures for {len(missing)} bank entries: {', '.join(sorted(missing)[:8])}")

args.output.mkdir(parents=True, exist_ok=True)
groups = [[] for _ in range(16)]
for i, (name, address) in enumerate(sorted(entries.items())):
    result, parameters = signatures[name]
    names = [parameter.strip().split()[-1] for parameter in parameters.split(",")] if parameters.strip() else []
    if any(not name.isidentifier() for name in names):
        parser.error(f"cannot forward parameters for {name}")
    arguments = "".join(f", {arg}" for arg in names)
    groups[i % len(groups)].append(
        f'extern "C" {result} {name}({parameters})\n'
        f'{{\n#if defined(MKW_PSP_QA_BANK_CANARY)\n'
        f'    return PspCode::InvokeCheckedBankEntry<decltype(&{name})>('
        f'__builtin_extract_return_addr(__builtin_return_address(0)), 0x{address:08x}u{arguments});\n'
        f'#else\n    return PspCode::InvokeBankEntry<decltype(&{name})>(0x{address:08x}u{arguments});\n'
        f'#endif\n}}\n'
    )

for i, group in enumerate(groups):
    (args.output / f"bank_entries_{i:02d}.cpp").write_text(
        '#include "abi_bridge.h"\n#include "psp_code_banks.h"\n\n' + "\n".join(group))
print(f"Generated {len(entries):,} typed PSP bank entries")
