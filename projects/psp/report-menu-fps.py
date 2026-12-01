#!/usr/bin/env python3
"""Report PPSSPP display timing for an explicitly selected frame window."""

import argparse
from pathlib import Path
import re
import statistics

TIMING = re.compile(
    r"^\s*(\d+):(\d{2}):(\d{3})\s+.*\[display timing\] shown=(\d+)\b"
)
PHASES = {
    "scene_draw": 1,
    "gpu": 1,
    "ge_scanout": 1,
    "atlas_check": 1,
    "vblank_wait": 1,
    "vi_sleep": 1,
    "model_pass": 1,
    "guest_interval": 0,
    "guest_busy": 0,
    "gx_list": 1,
    "gx_end": 1,
    "native_draw": 1,
    "code_bank": 1,
    "read": 1,
    "reloc": 1,
    "decode": 1,
    "timing_polls": 1,
    "section_update": 1,
    "lyt_quad": 1,
    "copy": 0,
    "scanout": 0,
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--start", type=int, required=True, help="first frame counter")
    parser.add_argument("--end", type=int, required=True, help="last frame counter")
    parser.add_argument("--phases", action="store_true", help="report inclusive phase costs")
    args = parser.parse_args()
    if args.start >= args.end or (args.end - args.start) % 15:
        parser.error("the window must contain one or more 15-frame intervals")

    samples = {}
    phase_samples = {}
    previous_minute = None
    hour_offset = 0
    with args.log.open(errors="replace") as log:
        for line in log:
            match = TIMING.match(line)
            if not match:
                continue
            minute, second, millis, frame = map(int, match.groups())
            # PPSSPP timestamps cycle from 59:59 to 00:00.
            if previous_minute is not None and minute < previous_minute:
                hour_offset += 60 * 60 * 1000
            previous_minute = minute
            if args.start <= frame <= args.end:
                if frame in samples:
                    parser.error(f"duplicate frame counter {frame}; use a single-run log")
                samples[frame] = hour_offset + (minute * 60 + second) * 1000 + millis
                if args.phases:
                    phase_samples[frame] = dict(
                        re.findall(r"\b(\w+)=(\d+(?::\d+)*)\b", line[match.end():])
                    )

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
    if args.phases:
        end_samples = [phase_samples[frame] for frame in range(args.start + 15, args.end + 1, 15)]
        costs = {}
        for phase, field in PHASES.items():
            fields = [sample.get(phase, "").split(":") for sample in end_samples]
            if all(len(values) > field and values[field] for values in fields):
                costs[phase] = sum(int(values[field]) for values in fields)
        print("Inclusive phase time per presented frame (overlapping phases):")
        for phase, micros in sorted(costs.items(), key=lambda item: -item[1]):
            print(f"{phase:>16} {micros / ((args.end - args.start) * 1000):9.3f} ms")


if __name__ == "__main__":
    main()
