#!/usr/bin/env python3
"""Check the terminal result of one native PSP two-kart Grand Prix replay."""

import argparse
from pathlib import Path
from statistics import median


def read_events(path):
    events = []
    for line in path.read_text().splitlines():
        if line:
            name, *fields = line.split()
            events.append((name, dict(field.split("=", 1) for field in fields if "=" in field)))
    return events


def require(condition, message):
    if not condition:
        raise ValueError(message)


def one(events, name):
    matches = [(index, fields) for index, (event, fields) in enumerate(events) if event == name]
    require(len(matches) == 1, f"Expected one {name} event, found {len(matches)}")
    return matches[0]


def check(run, expected_place):
    menu = read_events(run / "native-boot.log")
    events = read_events(run / "luigi-drive.log")
    require(sum(name.startswith("first-interactive-frame-us=") for name, _ in menu) >= 2,
            "Missing interactive menu return")
    require(sum(name == "race-class=0" for name, _ in menu) == 1, "Expected one 50cc race")
    rival_loaded, _ = one(events, "rival-loaded")
    trial_index, trial = one(events, "trial")
    opened_index, opened = one(events, "results-open")
    continued_index, continued = one(events, "results-continue")
    returned_index, returned = one(events, "return")
    require(rival_loaded < trial_index < opened_index < continued_index < returned_index,
            "Unexpected order of race and Results events")

    finish_ms = int(trial["finish_ms"])
    require(finish_ms > 0 and trial["stage"] in {"3", "4"}, "Missing local race finish")
    for result in (opened, continued):
        require((int(result["race_ms"]), int(result["place"])) == (finish_ms, expected_place),
                "Results time or place differs from the race finish")
    place_updates = [int(fields["place"]) for name, fields in events[:trial_index]
                     if name == "race-place"]
    require((place_updates[-1] if place_updates else 1) == expected_place,
            "Final race place differs from Results")
    require(all(name != "race-place" for name, _ in events[trial_index:returned_index]),
            "Race place changed after the local finish")

    rival_finishes = [(index, int(fields["race_ms"]))
                      for index, (name, fields) in enumerate(events) if name == "rival-finish"]
    require(len(rival_finishes) <= 1, "Rival finished more than once")
    rival_ms = rival_finishes[0][1] if rival_finishes else None
    if expected_place == 2:
        require(rival_ms is not None and 0 < rival_ms <= finish_ms and rival_finishes[0][0] < trial_index,
                "Second place requires the rival to finish by the local finish")
    else:
        require(rival_ms is None or rival_ms > finish_ms,
                "First place requires the local finish to precede the rival")

    terminal = [fields for name, fields in events[trial_index + 1:returned_index + 1]
                if name in {"sample", "return"}]
    require(all(int(fields["finish_ms"]) == finish_ms and fields["stage"] in {"3", "4"}
                and fields["checkpoint"] == trial["checkpoint"] for fields in terminal),
            "A terminal frame sample changed finish time, stage, or checkpoint")
    results_windows = [fields for name, fields in events[opened_index + 1:continued_index]
                       if name == "sample"]
    require(results_windows, "Missing frame sample while Results was visible")
    # The first window can include the final physics ticks of the finish cue.
    require(all(int(fields["sim_steps"]) == 0 for fields in [*results_windows[1:], returned]),
            "Simulation stepped during a Results-only window")
    pose_fields = ("x", "y", "z", "heading", "speed")
    require(all(sample[field] == returned[field] for sample in results_windows for field in pose_fields),
            "The local kart moved while Results was visible")

    def fps(fields):
        return int(fields["frames"]) * 1_000_000 / int(fields["us"])

    racing = [fields for name, fields in events[:trial_index] if name == "sample" and fields["stage"] == "2"]
    checkpoints = [int(fields["checkpoint"]) for fields in racing]
    # The grid can yield an initial sample before the first start-line crossing.
    first_lap = next((index for index, checkpoint in enumerate(checkpoints) if checkpoint < 3), len(checkpoints))
    checkpoints = checkpoints[first_lap:]
    wraps = sum(previous > current + 10 for previous, current in zip(checkpoints, checkpoints[1:]))
    require(wraps == 2, "Expected two checkpoint wraps before the final lap ended")
    samples = [fps(fields) for fields in racing]
    rival_result = f"{rival_ms} ms" if rival_ms is not None else "unfinished"
    print(f"Finish {finish_ms} ms, place {expected_place}, rival {rival_result}")
    print(f"Race {fps(trial):.3f} FPS across {trial['frames']} frames. {len(samples)} racing samples "
          f"with median {median(samples):.3f}, min {min(samples):.3f}, max {max(samples):.3f} FPS.")
    print(f"Terminal time checked in {len(terminal)} samples through Results and return.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("--expected-place", type=int, choices=(1, 2), required=True)
    args = parser.parse_args()
    try:
        check(args.run, args.expected_place)
    except (KeyError, OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
