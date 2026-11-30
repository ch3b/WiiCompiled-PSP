#!/usr/bin/env python3
"""Stage a matched PPSSPP package without copying the game data."""

import argparse
import shutil
from pathlib import Path


def stage(template, build, destination, fast_menu, race_hud):
    assets = ("DATA", "StaticR.linked.rel", "main.dol", "dsp_coef.bin", "wii_bootstrap")
    required = ("EBOOT.PBP", "StaticR.map", "StaticR.banks")
    for name in required:
        if not (build / name).is_file():
            raise ValueError(f"missing build artifact {build / name}")
    for name in assets + ("DATA-PSP", "WiiCompiled"):
        if not (template / name).exists():
            raise ValueError(f"missing template entry {template / name}")
    if race_hud and not race_hud.is_file():
        raise ValueError(f"missing replacement Race.szs {race_hud}")

    destination.mkdir(parents=True)
    for name in assets:
        (destination / name).symlink_to(template / name)
    for name in required:
        shutil.copy2(build / name, destination / name)
    shutil.copytree(template / "WiiCompiled", destination / "WiiCompiled", symlinks=True)
    for marker in template.glob("qa-*"):
        if marker.is_file() and marker.name != "qa-fast-menu":
            shutil.copy2(marker, destination / marker.name)
    if fast_menu:
        (destination / "qa-fast-menu").touch()

    source_data = template / "DATA-PSP"
    target_data = destination / "DATA-PSP"
    if not race_hud:
        target_data.symlink_to(source_data)
        return

    # Only the directories leading to Race.szs need real directory entries.
    # Every sibling is linked directly to the input package.
    for branch in ("files", "Scene", "UI", "Race.szs"):
        target_data.mkdir()
        for sibling in source_data.iterdir():
            if sibling.name != branch:
                (target_data / sibling.name).symlink_to(sibling)
        source_data /= branch
        target_data /= branch
    shutil.copy2(race_hud, target_data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("template", type=Path, help="existing QA data and save")
    parser.add_argument("build", type=Path, help="directory containing EBOOT.PBP, map and banks")
    parser.add_argument("destination", type=Path, help="new package directory")
    parser.add_argument("--fast-menu", action="store_true", help="skip menu draws in a race diagnostic")
    parser.add_argument("--race-hud", type=Path, help="replacement expanded Race.szs")
    args = parser.parse_args()
    stage(args.template.resolve(), args.build.resolve(), args.destination.resolve(),
          args.fast_menu, args.race_hud)


if __name__ == "__main__":
    main()
