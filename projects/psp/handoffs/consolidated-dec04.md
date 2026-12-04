# PSP consolidated checkpoint, 4 December 2026

Use `myfork/codex/psp-consolidated` as the common PSP base. The package
was built from `cd834afb` with PSP SDK v20261202, Kinoko `f9585995` and
the integrated engine patches. Build the native drive with Kinoko,
the kart bank, ordered GP, Farm and Gorge actors, the normal menus,
and the item packages. Use the full manifest when copying the package.
The launch uses the normal menu and race entry points with benchmark
and direct-course QA disabled. Supply the existing local source and
asset tree to the packers. Keep supplied assets, generated data and
the executable in the local package.

| Area | Integrated source and its scope |
| --- | --- |
| CPU and field | `5edd8301` full-field base, including kart bank selection, HOME exit and the ordered opening race |
| Items | `21c4a249`, merged in `bcd1ce3d`, including Banana and shell coverage and Bullet Bill render placement |
| GP UI | `5574b86c` rescue shutter via `e1114b8c`, together with the existing native race HUD |
| Menus | `1d79a031` integrated by `ab7e69c2`, including the original menu previews, Licence persistence, and direct Cup confirmation |
| Courses | `ffb62bc6` via `3e89bad9`, which adds the independently tested Gorge actors and keeps the Farm actors |
| Race entry memory | Exact compiled kart/course reservation plus a 6 MiB ordered physics arena. The course loader retains its original maximum payload size. |

The exact combined package passed an occupied normal-input run in PPSSPP
with a 333 MHz guest clock. It went through the authored pre-race menus,
Circle backtracking and the Automatic drift handoff. Luigi Circuit reached
green with all 12 slots drawn, the chosen Baby Mario/Standard Kart S model,
and item audio initialized. Normal throttle input reached 37.78 m/s.
The save was byte-identical. Measured pre-race
windows were 59.940 FPS except Vehicle Select at 57.389 FPS.

Package EBOOT SHA-256
`6465e682d5bebc284cee291ce8e30522fa874a72a7141ceb887c47dc159908d2`.
The 442-entry manifest SHA-256 is
`d98e30843f287f1c7dd55946baae42a4251099bc1701c661f50c114a95a84363`.

The exact combined package still needs a physical PSP run and a full-cup
run. The base enables the ordered 12-racer field on the opening race.
The host-verified save endpoint `9b53e9b1` still needs a final round
caller with authored merit and rank results. The standalone exhaust
checkpoint `7232208b` still needs a full-field adapter. Item effect and
audio experiments are preserved on the Items recovery branch. Fake Item
Box material completion and audible Mushroom dash are pending.
