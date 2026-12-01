#!/usr/bin/env python3
"""Stage a matched PPSSPP package without copying the game data."""

import argparse
import shutil
from pathlib import Path


def stage(template, build, destination, fast_menu, race_hud, menu_single):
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
    if menu_single and not menu_single.is_file():
        raise ValueError(f"missing replacement MenuSingle.szs {menu_single}")

    destination.mkdir(parents=True)
    for name in assets:
        (destination / name).symlink_to((template / name).resolve(strict=True))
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
    replacements = {}
    if race_hud:
        race_path = Path("files/Scene/UI/Race.szs")
        if (source_data / race_path).is_dir():
            race_path /= "Race.szs"
        replacements[race_path] = race_hud
    if menu_single:
        replacements[Path("files/Scene/UI/MenuSingle.szs")] = menu_single
    if not replacements:
        target_data.symlink_to(source_data.resolve(strict=True))
        return

    def overlay_dir(source, target, entries):
        target.mkdir()
        children = {}
        direct = set()
        for relative, replacement in entries.items():
            head = relative.parts[0]
            if len(relative.parts) == 1:
                direct.add(head)
                shutil.copy2(replacement, target / head)
            else:
                children.setdefault(head, {})[Path(*relative.parts[1:])] = replacement
        for sibling in source.iterdir() if source.is_dir() else ():
            if sibling.name not in children and sibling.name not in direct:
                (target / sibling.name).symlink_to(sibling.resolve(strict=True))
        for name, nested in children.items():
            overlay_dir(source / name, target / name, nested)

    overlay_dir(source_data, target_data, replacements)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("template", type=Path, help="existing QA data and save")
    parser.add_argument("build", type=Path, help="directory containing EBOOT.PBP, map and banks")
    parser.add_argument("destination", type=Path, help="new package directory")
    parser.add_argument("--fast-menu", action="store_true", help="skip menu draws in a race diagnostic")
    parser.add_argument("--race-hud", type=Path, help="replacement expanded Race.szs")
    parser.add_argument("--menu-single", type=Path, help="replacement Grand Prix menu archive")
    args = parser.parse_args()
    stage(args.template.resolve(), args.build.resolve(), args.destination.resolve(),
          args.fast_menu, args.race_hud, args.menu_single)


if __name__ == "__main__":
    main()
