#!/usr/bin/env python3
"""Compare ideal and LRU eviction on one complete race bank access trace."""

import argparse
from bisect import bisect_right
from collections import Counter, OrderedDict
from pathlib import Path
import struct
import subprocess


def bank_directory(path):
    with path.open("rb") as bank_file:
        header = bank_file.read(16)
        if len(header) != 16:
            raise ValueError("truncated bank header")
        magic, version, count, directory_size = struct.unpack("<4sIII", header)
        if magic != b"MKWB" or version not in (1, 2) or not 1 <= count <= 256:
            raise ValueError("unsupported bank header")
        if directory_size != count * 20:
            raise ValueError("invalid bank directory size")
        directory = bank_file.read(directory_size)
        if len(directory) != directory_size:
            raise ValueError("truncated bank directory")
    previous_end = 16 + directory_size
    banks = []
    for index, (address, size, offset, records, record_offset) in enumerate(
            struct.iter_unpack("<IIIII", directory)):
        if offset != previous_end or size == 0 or size % 4 or record_offset != offset + size:
            raise ValueError(f"invalid bank extent for bank {index}")
        jumps, other = (records >> 16, records & 0xffff) if version == 2 else (0, records)
        previous_end = record_offset + jumps * 4 + other * 12
        banks.append((address, size, previous_end - offset))
    if previous_end != path.stat().st_size:
        raise ValueError("bank payload size does not match the directory")
    return banks


def entry_banks(entries, banks):
    starts = [address for address, _, _ in banks]
    if any(a + size > b for (a, size, _), b in zip(banks, starts[1:])):
        raise ValueError("bank addresses overlap or are unsorted")
    sequence = []
    for entry in entries:
        index = bisect_right(starts, entry) - 1
        if entry % 4 or index < 0 or entry >= starts[index] + banks[index][1]:
            raise ValueError(f"entry 0x{entry:08x} is outside the supplied bank ranges")
        sequence.append(index)
    return sequence


def report_hot_entries(entries, elf, nm):
    symbols = {}
    output = subprocess.check_output([nm, "-n", elf], text=True)
    for line in output.splitlines():
        fields = line.split()
        if len(fields) == 3 and fields[1] in ("t", "T", "w", "W") and fields[2].startswith("func_"):
            symbols[int(fields[0], 16)] = fields[2]
    print("Most frequent bank entry targets:")
    for entry, count in Counter(entries).most_common(12):
        print(f"  {count:5}   0x{entry:08x} {symbols.get(entry, '')}")


def measure(sequence, slots, sizes):
    never = len(sequence)
    next_access = [never] * len(sequence)
    future = {}
    for i in range(len(sequence) - 1, -1, -1):
        bank = sequence[i]
        next_access[i] = future.get(bank, never)
        future[bank] = i

    lru = OrderedDict()
    optimal = {}
    lru_misses = optimal_misses = lru_bytes = optimal_bytes = 0
    for i, bank in enumerate(sequence):
        if bank in lru:
            lru.move_to_end(bank)
        else:
            lru_misses += 1
            lru_bytes += sizes.get(bank, 0)
            if len(lru) == slots:
                lru.popitem(last=False)
            lru[bank] = None

        if bank not in optimal:
            optimal_misses += 1
            optimal_bytes += sizes.get(bank, 0)
            if len(optimal) == slots:
                del optimal[max(optimal, key=optimal.__getitem__)]
        optimal[bank] = next_access[i]
    return lru_misses, optimal_misses, lru_bytes, optimal_bytes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path, help="race-bank-access-FRAME.bin")
    parser.add_argument("--transitions", type=int, required=True,
                        help="expected transition count from the corresponding runtime log")
    parser.add_argument("--slots", type=int, nargs="+", default=[12, 24, 32])
    parser.add_argument("--banks", type=Path,
                        help="matching StaticR.banks to estimate bytes loaded")
    parser.add_argument("--entry-records", action="store_true",
                        help="decode 32-bit linked addresses instead of 8-bit bank IDs")
    parser.add_argument("--elf", type=Path, help="matching bank layout ELF for symbol names")
    parser.add_argument("--nm", default="psp-nm")
    args = parser.parse_args()
    raw = args.trace.read_bytes()
    record_size = 4 if args.entry_records else 1
    if not raw or len(raw) != args.transitions * record_size:
        parser.error("capture is empty or incomplete")
    if any(slots <= 0 for slots in args.slots):
        parser.error("slot counts must be positive")
    if args.entry_records and not args.banks:
        parser.error("--entry-records requires the matching --banks")
    try:
        banks = bank_directory(args.banks) if args.banks else []
        sizes = {index: bank[2] for index, bank in enumerate(banks)}
        entries = [entry for (entry,) in struct.iter_unpack("<I", raw)] if args.entry_records else []
        sequence = entry_banks(entries, banks) if args.entry_records else raw
        if args.banks and not set(sequence).issubset(sizes):
            raise ValueError("bank ID outside the supplied bank directory")
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(f"{len(sequence)} transitions, {len(set(sequence))} banks")
    if args.elf and entries:
        report_hot_entries(entries, args.elf, args.nm)
    columns = "slots    LRU misses    optimal misses"
    if args.banks:
        columns += "      LRU MiB    optimal-policy MiB"
    print(columns)
    for slots in args.slots:
        lru, optimal, lru_bytes, optimal_bytes = measure(sequence, slots, sizes)
        row = f"{slots:5} {lru:13} {optimal:17}"
        if args.banks:
            row += f" {lru_bytes / 2**20:12.2f} {optimal_bytes / 2**20:21.2f}"
        print(row)


if __name__ == "__main__":
    main()
