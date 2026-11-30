"""Map linked bank relocation targets to offsets in the resident PSP module."""
import argparse
from collections import defaultdict
from pathlib import Path
import re
import struct
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("reference", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--resident", type=Path)
parser.add_argument("--bin", type=Path, default=Path("build-psp/pspdev/bin"))
args = parser.parse_args()

def run(tool, *options):
    return subprocess.check_output([str(args.bin / f"psp-{tool}"), *options], text=True)

def symbols(elf):
    by_name, by_address = defaultdict(set), defaultdict(set)
    for line in run("nm", "--defined-only", str(elf)).splitlines():
        address, kind, name = line.split(maxsplit=2)
        address = int(address, 16)
        by_name[name].add(address)
        if kind.lower() == "t":
            by_address[address].add(name)
    return by_name, by_address

def function_bytes(elf):
    section_text = subprocess.check_output([str(args.bin / "psp-readelf"), "-SW", str(elf)], text=True)
    sections = {}
    section_re = re.compile(r"\[\s*(\d+)\]\s+\S+\s+\S+\s+(\w+)\s+(\w+)\s+(\w+)")
    for line in section_text.splitlines():
        match = section_re.search(line)
        if match:
            sections[int(match[1])] = tuple(int(value, 16) for value in match.groups()[1:])
    contents = elf.read_bytes()
    table = subprocess.check_output([str(args.bin / "psp-readelf"), "-sW", str(elf)], text=True)
    functions = {}
    for line in table.splitlines():
        fields = line.split(None, 7)
        if len(fields) < 8 or not fields[0].endswith(":") or fields[3] != "FUNC":
            continue
        try:
            value, size, section_index = int(fields[1], 16), int(fields[2]), int(fields[6])
        except ValueError:
            continue
        if size and section_index in sections:
            section_address, section_offset, _ = sections[section_index]
            start = section_offset + value - section_address
            functions[(fields[7], value)] = contents[start:start + size]
    return functions

def section_addresses(elf):
    section_text = subprocess.check_output([str(args.bin / "psp-readelf"), "-SW", str(elf)], text=True)
    sections = {}
    section_re = re.compile(r"\[\s*\d+\]\s+(\S+)\s+\S+\s+(\w+)\s+\w+\s+\w+")
    for line in section_text.splitlines():
        match = section_re.search(line)
        if match:
            sections[match[1]] = int(match[2], 16)
    return sections

def equivalent_code(left, right):
    if len(left) != len(right) or len(left) % 4:
        return False
    for (a,), (b,) in zip(struct.iter_unpack("<I", left), struct.iter_unpack("<I", right)):
        if (a >> 26) in (2, 3) and (b >> 26) in (2, 3):
            if (a & 0xFC000000) != (b & 0xFC000000):
                return False
        elif a != b:
            return False
    return True

reference = args.reference.read_bytes()
old, text_symbols = symbols(args.reference)
old_gp, = old["_gp"]
sections = run("readelf", "-SW", str(args.reference))
bank_pattern = r"\.mkw_bank_(\d+)\s+PROGBITS\s+(\w+)\s+(\w+)\s+(\w+)"
banks = {int(i): tuple(int(v, 16) for v in (base, offset, size))
         for i, base, offset, size in re.findall(bank_pattern, sections)}
sdata = re.search(r"\s\.sdata\s+PROGBITS\s+(\w+)\s+(\w+)\s+(\w+)", sections)
sdata_base, sdata_offset, sdata_size = (int(value, 16) for value in sdata.groups())
targets = {}
local_functions = set()
literal_words = {}
sdata_relocations = set()

with subprocess.Popen([str(args.bin / "psp-readelf"), "-rW", str(args.reference)],
                      stdout=subprocess.PIPE, text=True) as process:
    bank = None
    in_sdata = False
    pending_hi = {}
    for line in process.stdout:
        if line.startswith("Relocation section"):
            match = re.match(r"Relocation section '\.rel\.mkw_bank_(\d+)'", line)
            bank = banks[int(match[1])] if match else None
            in_sdata = line.startswith("Relocation section '.rel.sdata'")
            pending_hi = {}
        elif (bank or in_sdata) and "R_MIPS_" in line:
            fields = line.split()
            position = int(fields[0], 16)
            if in_sdata:
                sdata_relocations.add(position)
            if not bank:
                continue
            _, _, kind, value, name, *_ = fields
            base, offset, size = bank
            word, = struct.unpack_from("<I", reference, offset + position - base)
            linked = int(value, 16)
            if kind in ("R_MIPS_HI16", "R_MIPS_LO16"):
                key = (linked, name)
                if kind == "R_MIPS_HI16":
                    pending_hi.setdefault(key, []).append((position, word))
                    continue
                lo = word & 0xFFFF
                signed_lo = lo - 0x10000 if lo & 0x8000 else lo
                highs = pending_hi.pop(key, [])
                effective = []
                for hi_position, hi_word in highs:
                    address = (((hi_word & 0xFFFF) << 16) + signed_lo) & 0xFFFFFFFF
                    target_name = name
                    target_base = linked
                    if target_name == ".text":
                        options = text_symbols[address]
                        if len(options) != 1:
                            parser.error(f"cannot resolve local text target 0x{address:08x}")
                        target_name, = options
                        target_base = address
                        local_functions.add(target_name)
                    targets.setdefault(address, set()).add((target_name, address - target_base, target_base))
                    effective.append(address)
                linked = effective[-1] if effective else (linked + signed_lo) & 0xFFFFFFFF
                target_name = name
                target_base = int(value, 16)
                if target_name == ".text":
                    options = text_symbols[linked]
                    if len(options) != 1:
                        parser.error(f"cannot resolve local text target 0x{linked:08x}")
                    target_name, = options
                    target_base = linked
                    local_functions.add(target_name)
                targets.setdefault(linked, set()).add((target_name, linked - target_base, target_base))
                continue
            if kind == "R_MIPS_26":
                linked = ((position + 4) & 0xF0000000) | ((word & 0x03FFFFFF) << 2)
                if base <= linked < base + size:
                    continue
                target_base = int(value, 16)
                if name == ".text":
                    options = text_symbols[linked]
                    if len(options) != 1:
                        parser.error(f"cannot resolve local text target 0x{linked:08x}")
                    name, = options
                    local_functions.add(name)
                    target_base = linked
                elif linked != int(value, 16):
                    parser.error(f"unexpected addend for jump to {name}")
            elif kind == "R_MIPS_GPREL16":
                displacement = (word & 0xFFFF) - (0x10000 if word & 0x8000 else 0)
                linked = old_gp + displacement
                if name == ".sdata":
                    if not sdata_base <= linked <= sdata_base + sdata_size - 4 or linked % 4:
                        parser.error(f"invalid small-data literal 0x{linked:08x}")
                    name = f"mkw_bank_literal_{linked:08x}"
                    literal_words[linked] = struct.unpack_from(
                        "<I", reference, sdata_offset + linked - sdata_base)[0]
                    target_base = linked
                elif linked != int(value, 16):
                    parser.error(f"unexpected small-data addend for {name}")
                else:
                    target_base = int(value, 16)
            else:
                target_base = int(value, 16)
            targets.setdefault(linked, set()).add((name, linked - target_base, target_base))
    if process.wait():
        parser.error("cannot read code bank relocations")

if literal_words.keys() & sdata_relocations:
    parser.error("relocated small-data words cannot be copied as literals")
args.output.mkdir(parents=True, exist_ok=True)
# A local helper can be emitted into several translated shards with the same
# compiler-generated name. Promoting every copy would turn those harmless
# locals into duplicate global definitions; the runtime map resolves an
# equivalent resident copy for these instead.
globalizable = {name for name in local_functions if len(old.get(name, ())) == 1}
(args.output / "globalize.txt").write_text("".join(f"{name}\n" for name in sorted(globalizable)))
literals = ['.section .sdata.mkw_bank_literals,"aw",@progbits', ".align 2"]
for address, value in sorted(literal_words.items()):
    name = f"mkw_bank_literal_{address:08x}"
    literals.extend((f".globl {name}", f"{name}:", f".word 0x{value:08x}"))
(args.output / "literals.S").write_text("\n".join(literals) + "\n")

if args.resident:
    resident, _ = symbols(args.resident)
    resident_functions = function_bytes(args.resident)
    reference_functions = function_bytes(args.reference)
    resident_sections = section_addresses(args.resident)
    reference_sections = section_addresses(args.reference)
    new_gp, = resident["_gp"]
    text_start, = resident["_ftext"]
    entries = []
    for linked, targets_for_address in sorted(targets.items()):
        names = {name for name, _, _ in targets_for_address}
        addresses = set()
        for name, addend, source_base in targets_for_address:
            if name.startswith(".") and name in reference_sections and name in resident_sections:
                candidates = {resident_sections[name] + source_base - reference_sections[name]}
            else:
                candidates = resident[name]
            if len(candidates) > 1:
                original = reference_functions.get((name, source_base))
                if original:
                    candidates = {candidate for candidate in candidates
                                  if equivalent_code(original, resident_functions.get((name, candidate), b""))}
                    if candidates:
                        # Several translation shards can emit identical local
                        # compiler helpers. Any byte-equivalent resident copy
                        # is a valid target; select one stable address.
                        candidates = {min(candidates)}
            addresses.update(address + addend for address in candidates)
        if len(addresses) > 1:
            # A small-data word can also be referenced through a named symbol
            # plus an addend (for example a writable static local). In that
            # case the synthetic copied literal is only a fallback location;
            # use the named storage so writes remain visible to all callers.
            literal_addresses = {
                address for name, addend, source_base in targets_for_address
                if name.startswith("mkw_bank_literal_")
                for address in (next(iter(resident[name])) + addend,)
            }
            named_addresses = addresses - literal_addresses
            if len(named_addresses) == 1:
                addresses = named_addresses
        if len(addresses) != 1:
            parser.error(f"unmapped or ambiguous target at 0x{linked:08x}: {', '.join(sorted(names))}; "
                         f"targets={sorted(targets_for_address)}")
        entries.append((linked, next(iter(addresses))))
    with (args.output / "StaticR.map").open("wb") as file:
        file.write(struct.pack("<4sIIII", b"MKWM", 2, len(entries),
                               (new_gp - old_gp) & 0xFFFFFFFF, text_start))
        file.write(b"".join(struct.pack("<II", *entry) for entry in entries))
    print(f"Mapped {len(entries):,} external bank addresses")
else:
    print(f"Prepared {len(globalizable)} unique local functions and {len(literal_words)} small-data literals")
