#!/usr/bin/env python3
"""Compare ideal and LRU eviction on one complete race bank access trace."""

import argparse
from collections import OrderedDict
from pathlib import Path
import struct


def bank_payload_sizes(path):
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
    sizes = {}
    for index, (_, size, offset, records, record_offset) in enumerate(
            struct.iter_unpack("<IIIII", directory)):
        if offset != previous_end or size == 0 or size % 4 or record_offset != offset + size:
            raise ValueError(f"invalid bank extent for bank {index}")
        jumps, other = (records >> 16, records & 0xffff) if version == 2 else (0, records)
        previous_end = record_offset + jumps * 4 + other * 12
        sizes[index] = previous_end - offset
    if previous_end != path.stat().st_size:
        raise ValueError("bank payload size does not match the directory")
    return sizes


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
    args = parser.parse_args()
    sequence = args.trace.read_bytes()
    if not sequence or len(sequence) != args.transitions:
        parser.error("capture is empty or incomplete")
    if any(slots <= 0 for slots in args.slots):
        parser.error("slot counts must be positive")
    print(f"{len(sequence)} transitions, {len(set(sequence))} banks")
    try:
        sizes = bank_payload_sizes(args.banks) if args.banks else {}
        if args.banks and not set(sequence).issubset(sizes):
            raise ValueError("bank ID outside the supplied bank directory")
    except (OSError, ValueError) as error:
        parser.error(str(error))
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
