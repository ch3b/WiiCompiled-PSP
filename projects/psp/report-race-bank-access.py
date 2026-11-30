#!/usr/bin/env python3
"""Compare ideal and LRU eviction on one complete race bank access trace."""

import argparse
from collections import OrderedDict
from pathlib import Path


def count_misses(sequence, slots):
    never = len(sequence)
    next_access = [never] * len(sequence)
    future = {}
    for i in range(len(sequence) - 1, -1, -1):
        bank = sequence[i]
        next_access[i] = future.get(bank, never)
        future[bank] = i

    lru = OrderedDict()
    optimal = {}
    lru_misses = optimal_misses = 0
    for i, bank in enumerate(sequence):
        if bank in lru:
            lru.move_to_end(bank)
        else:
            lru_misses += 1
            if len(lru) == slots:
                lru.popitem(last=False)
            lru[bank] = None

        if bank not in optimal:
            optimal_misses += 1
            if len(optimal) == slots:
                del optimal[max(optimal, key=optimal.__getitem__)]
        optimal[bank] = next_access[i]
    return lru_misses, optimal_misses


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path, help="race-bank-access-FRAME.bin")
    parser.add_argument("--transitions", type=int, required=True,
                        help="expected transition count from the corresponding runtime log")
    parser.add_argument("--slots", type=int, nargs="+", default=[12, 24, 32])
    args = parser.parse_args()
    sequence = args.trace.read_bytes()
    if not sequence or len(sequence) != args.transitions:
        parser.error("capture is empty or incomplete")
    if any(slots <= 0 for slots in args.slots):
        parser.error("slot counts must be positive")
    print(f"{len(sequence)} transitions, {len(set(sequence))} banks")
    print("slots    LRU misses    optimal misses")
    for slots in args.slots:
        lru, optimal = count_misses(sequence, slots)
        print(f"{slots:5} {lru:13} {optimal:17}")


if __name__ == "__main__":
    main()
