# Luigi Circuit static renderer preview

This diagnostic uses WiiCompiled's existing Luigi Circuit assets. The host
cooker reads the course BRRES and KMP, preserves the surface textures and
vertex colours, samples the baked terrain lightmap into vertex colours and
places the original statue at its course coordinates. It builds indexed
PSP vertex batches grouped by material and spatial sector. The PSP preview
culls sectors against the camera and sends the remaining batches straight
to the Graphics Engine. It uses the original sky model and texture.

The preview is a separate test build. Race integration will need to share the
original camera and depth buffer with the existing kart and effect rendering.
The preview approximates the lightmap at vertices and plays the boost boards’
authored arrow gradient from the course model’s SRT0 animation. The PSP
uses one texture layer for this material. The preview omits animated props,
reflective overlays, the race HUD, karts and the race simulation.

## Build and run

Use a PSPSDK toolchain, Python with NumPy and Pillow, and ABMatt on the
Python path. The cooker was tested with ABMatt revision
`1b21a6ae71c54d23fb625abfceda6fae0f49747b`. From the repository root:

```sh
export PYTHONPATH=/path/to/abmatt
export PYTHON=/path/to/python
projects/psp/native-course/build-preview.sh \
    /path/to/local/DATA/files/Race/Course/beginner_course.szs \
    build-psp/physical-hardware/luigi-native-render
```

Keep the cooked `course.psp` next to `EBOOT.PBP`. Left and Right change
view, Cross toggles sector culling and Circle exits. The preview records
120-frame timing windows in `course-preview.log`. A
`qa-preview-capture` marker requests a raw 480 × 272 framebuffer capture
after the first measured window in each view and culling state. Use the
culling toggle at the same camera for a visual and batch-count comparison.

## Native menu and driving package

`build-drive.sh` combines the existing native frontend with the course
renderer and a 60 Hz driving simulation. The course collision grid is cooked
from the original KCL floor and driver-wall triangles. It supplies ground
height, wall contact, off-road slowdown and boost-pad detection. The player
can accelerate, brake, reverse, steer, and use a manual drift for a mini-turbo.
The follow camera, speed bar and PSP HOME exit callback are part of this
package.

```sh
projects/psp/native-course/build-drive.sh \
    /path/to/local/DATA/files/Race/Course/beginner_course.szs \
    /path/to/local/DATA/files/Race/Kart/mdf_kart-lg.szs \
    /path/to/local/DATA/files/Race/Common.szs \
    /path/to/current/native-menu-packs \
    build-psp/physical-hardware/luigi-native-drive-v2
```

Install the nine files in `package.sha256` together. The menu starts at
Licence and the Mushroom Cup confirmation loads Luigi Circuit in the same
executable. On a fresh install, choose a guest Mii to proceed. Cross
accelerates, the analog nub or D-pad steers, Square brakes and reverses, and
R plus steering starts a drift when Manual was chosen. Release R after a
sustained drift to boost. Circle returns to Licence. The class and drift
choices affect driving. The kart and driver model are fixed to Luigi in
the standard kart for this test. The package is a solo drive with no lap
scoring, rivals, items or save writes.

`native-boot.log` records menu load and presentation timing.
`luigi-drive.log` records first-frame latency, 60-frame presentation samples
and a final partial sample on return. The PPSSPP fresh-Licence replay
measured 59.94 FPS on each menu page and about 60 FPS while driving. It
verified steering, throttle, reverse, off-road and wall contact, one
mini-turbo and return to Licence. It did not measure a complete lap.

### Driving v2

The build uses the Standard Kart M plus Luigi stats from the local
`Common.szs`. The cooker combines their speed, acceleration, handling,
surface modifiers and mini-turbo duration, and reads the medium kart's
widescreen chase camera. The native simulation applies those inputs and
includes a hop before a manual drift. The logged 50cc top speed is 38.54
metres per second. In the driving loop, a rendered frame that overruns
100 ms no longer caps simulation catch-up at 100 ms.

The PSP's GE guard band dropped road triangles near the camera. The
renderer keeps ordinary geometry indexed. It clips crossing triangles
against the near plane and the GE limits, interpolating UV and colour.
A fixed camera in PPSSPP reproduced the missing road with clipping off.
The final build kept the road visible in the same frame. The track keeps
its geometry and uses smaller spatial batches. Swizzled textures with
mipmaps fit in 1,253,888 bytes of video memory alongside 16-bit dithered
colour and depth surfaces. The frame scene is submitted as one GE call
list. Its logs include GE wait, clipped vertices and simulation steps.

The course replay exercised the opening straight, steering, manual drift
and mini-turbo, wall contact, reverse, and the return to native Licence.
The v2 hardware frame rate, the full lap and parity with Wii driving
remain open. This package still uses the native driving implementation.


### Solo Luigi Circuit Grand Prix

Set `KINOKO_SOURCE` and `KINOKO_PSP_LIB` when invoking `build-drive.sh`
to use Kinoko's Wii-derived kart, collision, drift, course and timer logic
compiled natively for PSP. This candidate keeps the native menu and renderer.
The cooker makes compact, uncompressed U8 archives from the supplied
`Race/Common.szs` and `Race/Course/beginner_course.szs`. It retains the original
collision, checkpoint and kart data byte for byte. The PSP mounts the compact
archives in an 8 MiB physics arena retained across races. Scenery already
cooked for the PSP display is excluded from the physics archives. All game
data stays in the ignored package directory.

```sh
out="$PWD/build-psp/physical-hardware"
git clone https://github.com/vabold/Kinoko.git "$out/Kinoko"
git -C "$out/Kinoko" checkout f9585995f86a79eef40ec50f749ae265396544af
projects/psp/native-course/build-kinoko.sh "$out/Kinoko" "$out/kinoko-psp"
export KINOKO_SOURCE="$out/Kinoko"
export KINOKO_PSP_LIB="$out/kinoko-psp/liblibkinoko.a"
```

Run the earlier `build-drive.sh` command with a fresh output directory and
the correct `mdf_kart-lg.szs`. The cooker expects the English `Race_E.szs`
common `Race.szs` and `Font.szs` in the local `Scene/UI` directory.
Set `RACE_UI_DIR` to supply a different directory. Keep all files from the
new `package.sha256` together.

The default race uses Luigi and Standard Kart M. Set
`PSP_MARIO_KART_ARCHIVE` to the local `mdf_kart-mr.szs` archive when
building to also enable Mario in Standard Kart M. Matching selections use
the selected driver's physics, model and minimap portrait. The course
geometry is shared and only textures for active karts are uploaded.
Selections outside the packaged pairs use the default pairing.

`PSP_KART_ROSTER` adds driver and vehicle pairs from a roster file. Each
line gives the driver ID, vehicle ID and kart archive path. The race UI
cooker selects the original driver portrait using the WiiCompiled ID-to-pane
mapping. It packs the portraits into the course map's existing PSP texture.

Include the Mario Standard Kart M archive to race one waypoint rival
on Luigi Circuit. The build cooks and lists `rival.route` in the
package manifest. The rival starts from a separate grid position, uses
the native kart physics, and follows the cooked route. Both karts
appear on the minimap and use the same checkpoint and lap logic.
The HUD and finish screen display first or second as applicable.
Older installs can use the legacy `qa-gp-rival` file. Benchmark builds
can use that file to override the packaged route.

For gameplay comparisons, run the WiiCompiled host with
`--race=8 --race-cpu-trace`. It writes
`wii-cpu-input.csv` at the real CPU controller handoff in the deterministic
150cc VS boot scenario. The controller column identifies a stream by first
appearance. Match engine class and race mode before using the trace to
judge Grand Prix AI. The PSP waypoint driver is a temporary comparison.
The same run records the original blended kart and driver stats as raw
32-bit values in `wii-kart-stats.csv`. In a separate PSP benchmark directory,
add `qa-kart-stat-trace` to log the native stats at course load. Re-emit the
host dispatch shards after changes to native trace hooks, using the desktop
registration sources. The PSP-specific overrides belong to the PSP build.

Driver and kart bonuses, camera parameters, track collision and item-table
weights come from the supplied Wii data. For a package built with
`PSP_KART_ROSTER`, the native menus offer packaged pairs that also match the
licence, weight and class. The race uses the selected pair for physics, the
model slot and the minimap portrait. Legacy single-model packages use the
default pair. Grand Prix takes its item odds from the current
position at pickup. Award and roulette preview draws advance the race's
primary RNG. The local Grand Prix seed rotates the low PSP system-counter
word by 24 bits, following the original seed rule. The roulette selects
from the authored item icon order and advances on fixed simulation ticks.
An eligible new Triangle press can stop the roulette from tick 60.
The award picker also applies the original opening timers for Blooper,
POW Block, Lightning, and Blue Shell.
Triangle also uses each held mushroom charge through native boost logic. The
HUD shows the remaining charges. Projectile, tether and item-use effects
are pending.

Wheel roll uses the stock kart display limits in `Race/Common.szs`, live
wheel radii, and signed wheel phase at each physics tick. The player and
the rival each have independent wheel phases. Countdown revs and burnout
also drive those phases.
For ordinary local karts, front-wheel yaw uses the stock visual drift
side, offset, and per-tick rate limit.

The 50, 100 and 150cc class choices use the corresponding stock speed ratios.
The live course uses Grand Prix mode and starts with an empty inventory.
The HUD shows the entrant's position and item frame. Item boxes use the
course's placements and the Grand Prix item table. The HUD shows
the roulette and the awarded item. Cross accelerates and
Square brakes. R makes a standing or coasting hop in Manual drift mode. Hold L
for the rear view. Start opens the Grand Prix Continue and Quit buttons.
Pause freezes kart physics, the race clock and the camera. Quit asks for
confirmation before returning to Licence. Circle cancels the Quit prompt
or resumes from pause. Menu, pause and Results use the controller latch
to catch taps between frames. Driving reads the held buttons and analogue stick.
The race has a timer, laps, a course map and the original look-at height. The center-screen countdown,
start and finish cues use the localized race messages, font glyphs and
scale and alpha curves from the Wii files. The PSP evaluates these
presentation cues from the native physics race clock. It renders the original road as three overlapping PSP
textures, preserving all 1,024 horizontal texels. `PSP_FULL_ROAD=0` selects
the 512-texel reference cooker for frame and image comparisons.

Grand Prix ends when the local player crosses the finish line. If the rival
crosses first, the local player keeps racing. Final placement uses the native
race order and is held through the finish cue. Race results show the recorded
finish times, earned points and totals. Cup standings list the same entrants
in cup-points order. Both tables use the supplied Grand Prix layout, portraits,
messages and row animations. A fresh Cross, Circle or Start edge can advance a
settled table. Each table also has the source's timed progression.

The end menu uses the supplied Grand Prix button variants. Select Next Race
with Cross to load Moo Moo Meadows while keeping the kart selection and cup
points. Select Quit and confirm Yes to return to Licence. The default package
includes the Mushroom Cup opener and Moo Moo Meadows. Set
`PSP_GP_SUCCESSORS="farm kinoko factory"` to cook all four races. The
Mushroom Gorge scenery uses the supplied crystal texture, mesh normals and
scene light to project the crystal highlights for the active camera. The
runner enables Next Race only when the next package is present. Replay
also requires a native playback binding. Set `PSP_GRAND_PRIX_CUP=0` when
building an opener-only package into an empty output directory.

The opt-in `qa-kinoko-ghost.rkg` plays Luigi Circuit ghost input with its
recorded vehicle physics and Time Trial inventory rules for replay comparison. The preview still draws the fixed Standard Kart M
model during this stress test. The marker takes stock track ID 8 and four-wheel
karts. `qa-preview-capture` saves the opening and first moving framebuffer.
`qa-race-banners` captures one framebuffer for each of the five race cues.
The `trial` log line measures the full race presentation interval, including
timing and frame logging overhead.

Set `PSP_RACE_BENCH=1` when building into a separate QA directory for a
hands-free physical benchmark. Load its PRX through PSPLINK from the directory
with the matching course and UI files. It confirms the default menu choices,
waits through the countdown, drives the first straight, and exits after logging
the run. Add `qa-gp-steer` to reproduce the steering load and
`qa-gp-full-boxes` to compare with full-detail box geometry at all distances.
The optional `qa-gp-selection` file contains two bytes, the driver ID and
vehicle ID, to exercise an enabled menu pair. The optional `qa-gp-launch`
text file contains the number of countdown ticks remaining when the test
should start holding Cross. The launch trace records charge, boost, burnout,
speed and pitch from the physics state, along with the visual wheel speed
and phase. To reproduce a Grand Prix RNG stream, write the initial seed to
`qa-gp-rng-seed` as a four-byte little-endian value. For item fixtures,
`qa-gp-item-rank` accepts one rank byte from 1 to 12 and `qa-gp-item-use`
automatically presses Triangle while a mushroom charge is held. The optional
`qa-gp-roulette-input` text file takes the press tick and hold length in
simulation ticks. It sends a single Triangle press during the first roulette.
Providing the separate `qa-kinoko-ghost.rkg` replay runs the full course and
exits at the finish instead.
For a full run under Grand Prix rules, provide `qa-gp-route.bin` in the
benchmark directory. This route takes the normal controller path with a
conservative throttle. Generate it from the course archive with the same
Python environment used by the course cooker.

```sh
python3 projects/psp/native-course/pack-bench-route.py \
    /path/to/beginner_course.szs /path/to/qa-gp-route.bin 0 4 3 1
```

Write `manual` to `qa-gp-finish-flow` to keep the benchmark on the Grand Prix
post-race path. The opener uses the steering fixture, the post-race pages
read real controller edges, and the second course uses live driving input.

In PSPLINK, use Start and confirm Quit to end an active Grand Prix
test early. Circle exits the ghost stress test. After the module exits
and its logs have been copied, the shell's `reset` command restores the
PSPLINK bootstrap screen for the next test.

The launcher build uses the ordinary controls.

The Grand Prix flow supports Luigi Circuit and the transition to Moo Moo Meadows.
Later Mushroom Cup courses, the cup award ceremony, Mirror geometry, the opening
flyover, full CPU behaviour and sound remain open.

#### Starter roster for 50cc

The following optional roster adds a standard kart for every starter driver
and keeps Luigi's Wild Wing. The cooker adds Luigi's Standard Kart M from
the base archive argument. Set `race_dir` to the absolute path of the local
`DATA/files/Race` directory and `roster_file` to the desired local manifest
path. Pass `PSP_KART_ROSTER="$roster_file"` to `build-drive.sh`.

```sh
while read -r driver vehicle archive; do
    printf '%s %s %s/Kart/%s.szs\n' "$driver" "$vehicle" "$race_dir" "$archive"
done > "$roster_file" <<'ROSTER'
0 1 mdf_kart-mr
7 7 mb_kart-lg
16 1 mdf_kart-pc
10 1 mdf_kart-ys
8 0 sdf_kart-ko
3 2 ldf_kart-kp
6 0 sdf_kart-bmr
1 0 sdf_kart-bpc
14 0 sdf_kart-nk
11 2 ldf_kart-wr
2 2 ldf_kart-wl
9 2 ldf_kart-dk
ROSTER
```

The full-road course package for these 13 pairs uses 8,445,655 bytes and 84
texture entries. The 256 × 256 race HUD atlas stores the ten extra minimap
portraits at 24 × 24 for their 14-pixel display size. The smaller seven-pair
package fits its extra portraits at the original 32 × 32. The complete set of
36 starter driver and unlocked kart combinations requires 186 course texture
entries, above the current cooker limit of 128.

#### Full named-character roster

Set `PSP_KART_BANK=1` when running the same Kinoko `build-drive.sh` command.
The cooker finds all 288 weight-compatible named-character pairs in the
directory containing the supplied base kart archive. The existing licence
unlocks and class rules control which combinations appear in the menus.
Pass `PSP_KART_ROSTER` as well to cook a subset. A subset includes the
base Luigi Standard Kart M and needs an explicit Mario Standard Kart M
entry for the existing rival grid.

Install the package listed in `package.sha256`. This build stores the
scenery in `course.psp` and the baked pair models in `karts.psp`. At race
load the PSP reads the selected model and the rival's model into the
reusable aligned course buffer. The running renderer continues to use its
existing `WCTRACK6` geometry, texture and batch layout and 128-texture
limit. The bank changes storage and the race-load path. The same source
stats, licence rules and grid continue to drive the race.

Blue Falcon uses the three wheel meshes supplied with its models. Bikes
use the supplied bike wheel limits and authored handle and swingarm
mounting positions. This build covers the 24 named characters. Personal
Mii racers need the native avatar-head binding and the associated
selection work. Dynamic bike suspension and accessory animation remain
part of the race presentation work.

#### Private direct course QA

Build the native Kinoko package with `PSP_QA_DIRECT_COURSE=1`. To start one
race at 50cc with Manual drift, put `qa-direct-course.txt` beside
`EBOOT.PBP` in that private package. Write three decimal IDs, in order:
course, named driver and vehicle. For example, `1 0 7` selects Moo Moo
Meadows and the Mario/Mach Bike pair. The pair must be present in the
package and have matching weight classes.

Mushroom Cup course IDs are `8` (Luigi Circuit), `1` (Moo Moo Meadows),
`2` (Mushroom Gorge) and `4` (Toad’s Factory). Build the desired successor
with `PSP_GP_SUCCESSORS` (`farm`, `kinoko` or `factory`).
Set `PSP_QA_EXTRA_COURSES` to a space-separated list of archive stems
to include extra courses for direct launches.

| Archive stem | Course | ID |
| --- | --- | --- |
| `truck_course` | Wario’s Gold Mine | `7` |
| `old_peach_gc` | GCN Peach Beach | `16` |
| `old_falls_ds` | DS Yoshi Falls | `20` |
| `old_sherbet_64` | N64 Sherbet Land | `27` |
| `old_koopa_64` | N64 Bowser’s Castle | `28` |

Each direct launch ends after the selected race. Request
and package errors are written to `luigi-physics.log`. Remove the request
file to start at the usual menu. The release build omits the request
reader and selector.

Build with `PSP_FARM_ACTORS=1` and a patched Kinoko checkout to include the
optional Moo Moo Meadows actor pass. When the Farm course is present,
the build cooks its original cow, mole and hole meshes and CHR0 clips
into `courses/farm/actors.psp`. The pass draws from native actor state
and collision visibility. It can be tested through a direct request or
through the usual Next Race transition.

`PSP_GORGE_ACTORS=1` adds the supplied Mushroom Gorge mushrooms and
Goombas when the Gorge course is present. The PSP draws the caps and
stems from the native drivable transforms and samples the authored
Goomba and tall-mushroom animations. The course's existing KCL files
continue to provide the drivable mushroom collision.
