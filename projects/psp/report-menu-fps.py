#!/usr/bin/env python3
"""Report PPSSPP display timing for an explicitly selected menu window."""

import argparse
from pathlib import Path
import re
import statistics

TIMING = re.compile(
    r"^\s*(\d+):(\d{2}):(\d{3})\s+.*\[display timing\] shown=(\d+)\b"
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--start", type=int, required=True, help="first frame counter")
    parser.add_argument("--end", type=int, required=True, help="last frame counter")
    args = parser.parse_args()
    if args.start >= args.end or (args.end - args.start) % 15:
        parser.error("the window must contain one or more 15-frame intervals")

    samples = {}
    with args.log.open(errors="replace") as log:
        for line in log:
            match = TIMING.match(line)
            if not match:
                continue
            minute, second, millis, frame = map(int, match.groups())
            if args.start <= frame <= args.end:
                if frame in samples:
                    parser.error(f"duplicate frame counter {frame}; use a single-run log")
                samples[frame] = (minute * 60 + second) * 1000 + millis

    intervals = []
    for end in range(args.start + 15, args.end + 1, 15):
        start = end - 15
        if start not in samples or end not in samples:
            parser.error(f"missing display timing for {start}–{end}")
        elapsed = samples[end] - samples[start]
        if elapsed <= 0:
            parser.error(f"non-increasing timestamps for {start}–{end}")
        intervals.append(elapsed)

    for index, elapsed in enumerate(intervals):
        start = args.start + index * 15
        print(f"{start:5}–{start + 15:<5} {elapsed / 1000:8.3f} s {15000 / elapsed:7.3f} FPS")
    print(f"Aggregate {15000 * len(intervals) / sum(intervals):.3f} FPS")
    print(f"Median {15000 / statistics.median(intervals):.3f} FPS; "
          f"slowest 15-frame interval {max(intervals) / 1000:.3f} s")


if __name__ == "__main__":
    main()
