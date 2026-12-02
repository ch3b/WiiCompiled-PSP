"""List compatible named-character models from the supplied PAL kart archives."""

import argparse
from pathlib import Path

# ArchiveMgr::GetKartArchivePostfix (805419C8), named driver IDs.
DRIVER_POSTFIXES = "mr bpc wl kp bds ka bmr lg ko dk ys wr blg kk nk ds pc ca dd kt jr bk fk rs".split()
WEIGHTS = (1, 0, 2, 2, 0, 0, 0, 1, 0, 2, 1, 2, 0, 0, 0, 1, 1, 1, 1, 2, 1, 2, 2, 2)
# ArchiveMgr::GetKartArchivePrefix (805419EC), vehicle IDs.
VEHICLE_PREFIXES = (
    "sdf_kart", "mdf_kart", "ldf_kart", "sa_kart", "ma_kart", "la_kart",
    "sb_kart", "mb_kart", "lb_kart", "sc_kart", "mc_kart", "lc_kart",
    "sd_kart", "md_kart", "ld_kart", "se_kart", "me_kart", "le_kart",
    "sdf_bike", "mdf_bike", "ldf_bike", "sa_bike", "ma_bike", "la_bike",
    "sb_bike", "mb_bike", "lb_bike", "sc_bike", "mc_bike", "lc_bike",
    "sd_bike", "md_bike", "ld_bike", "se_bike", "me_bike", "le_bike",
)
# CharacterIdToKartIdByIdx (8081CEF4) indexes these tables in StaticR.
VEHICLES_BY_WEIGHT = (
    (0, 3, 6, 9, 12, 15, 18, 21, 24, 27, 30, 33),
    (1, 4, 7, 10, 13, 16, 19, 22, 25, 28, 31, 34),
    (2, 5, 8, 11, 14, 17, 20, 23, 26, 29, 32, 35),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kart_dir", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    kart_dir = args.kart_dir.resolve()
    rows = []
    for driver, (suffix, weight) in enumerate(zip(DRIVER_POSTFIXES, WEIGHTS, strict=True)):
        for vehicle in VEHICLES_BY_WEIGHT[weight]:
            if (driver, vehicle) == (7, 1):
                continue  # Always supplied as the base archive to build-drive.
            path = kart_dir / f"{VEHICLE_PREFIXES[vehicle]}-{suffix}.szs"
            if not path.is_file():
                parser.error(f"missing stock pair {driver}/{vehicle}: {path}")
            rows.append(f"{driver} {vehicle} {path}\n")
    args.output.write_text("".join(rows), encoding="utf-8")


if __name__ == "__main__":
    main()
