#!/usr/bin/env python3
"""Extract fifteen-presentation PPSSPP samples for a reviewable A/B CSV."""

import argparse
import csv
from pathlib import Path
import re
import sys

DISPLAY = "[display timing]"
RUNTIME = "[psp menu runtime]"
DISPATCH = "[psp menu dispatch]"
PRINTF = re.compile(r"^\s*(\d+):(\d{2}):(\d{3}).*?stderr: (.*)$")
FIELDS = (
    "scene_draw", "section_update", "native_draw", "gpu", "decode", "cache", "copy", "scanout", "vblank_wait",
    "vi_sleep", "ge_scanout", "atlas_check", "atlas_hits", "atlas_bytes", "raster_reuse", "model_pass", "model_draws", "model_skips", "guest_interval", "guest_busy",
    "code_bank", "slots", "emutls", "fast", "cpu", "execution", "ni",
    "threshold", "double", "widen", "narrow", "pthread_get", "direct", "indirect_call",
    "indirect_jump", "direct_native",
)


def samples(log):
    previous_minute = None
    hours = 0
    pending = None
    display, runtime = {}, {}
    for line in log.read_text(errors="replace").splitlines():
        match = PRINTF.match(line)
        if not match:
            continue
        minute, second, millis = (int(value) for value in match.groups()[:3])
        if previous_minute is not None and minute < previous_minute:
            hours += 1
        previous_minute = minute
        timestamp = ((hours * 60 + minute) * 60 + second) * 1000 + millis
        payload = match[4]
        # PPSSPP logs each stdio buffer write separately. Older probe builds
        # used fprintf and therefore split one summary across several lines.
        if payload.startswith(RUNTIME) and payload.endswith("shown="):
            pending = (timestamp, payload)
            continue
        if pending:
            if pending[0] == timestamp and not payload.startswith("["):
                payload = pending[1] + payload
                if not re.search(r" narrow=\d+$", payload):
                    pending = (timestamp, payload)
                    continue
            pending = None
        if not payload.startswith((DISPLAY, RUNTIME, DISPATCH)):
            continue
        values = dict(re.findall(r"\b(\w+)=(\d+(?::\d+)*)", payload))
        shown = int(values.pop("shown"))
        if payload.startswith(DISPLAY):
            if shown in display:
                raise ValueError(f"{log}: duplicate presentation {shown}")
            display[shown] = (timestamp, values)
        else:
            runtime.setdefault(shown, {}).update(values)

    for shown, (stamp, data) in sorted(display.items()):
        previous = display.get(shown - 15)
        if shown <= 105 or not previous:
            continue
        if shown <= 150:
            phase = "idle"
        elif shown <= 345:
            phase = "navigation"
        elif "route" in log.stem.split("-"):
            phase = "route"
        else:
            phase = "back-transition" if shown <= 375 else "licence"
        yield {
            "run": log.stem, "phase": phase, "start_shown": shown - 15,
            "end_shown": shown, "wall_ms": stamp - previous[0],
            **{name: value for name, value in (data | runtime.get(shown, {})).items()
               if name in FIELDS},
        }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    args = parser.parse_args()
    writer = csv.DictWriter(sys.stdout, ("run", "phase", "start_shown", "end_shown", "wall_ms", *FIELDS),
                            lineterminator="\n")
    writer.writeheader()
    for log in args.logs:
        writer.writerows(samples(log))


if __name__ == "__main__":
    main()
