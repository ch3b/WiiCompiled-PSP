# PSP-native Grand Prix menu

The native boot build runs Licence, Records, the guest Mii picker, Class,
Driver, Kart, Drift, Cup and Start using PSP input, video memory and GE
sprites. It displays the first licence slot and leaves the other save slots
untouched. The Wii runtime stays dormant until the player confirms Start.
The menu reads the original PAL save for the first licence, completion bits
and unlocks. The asset cooker uses the local English PAL game extraction.

From the repository root, with `djpeg` from libjpeg available on the host:

```sh
ui_dir=/path/to/local/game/files/Scene/UI
name=native-menu-handoff
work=build-psp/physical-hardware/$name
mkdir -p "$work"
projects/psp/native-menu/build-cup-atlas.sh "$ui_dir/MenuSingle.szs" "$work/cup.atlas"
python3 projects/psp/native-menu/pack-cup-page.py "$ui_dir" "$work/cup.atlas" \
    "$work/cup.ui" "$work/driver.ui" "$work/kart.ui" "$work/licence.ui" \
    "$work/mii.ui" "$work/start.ui"
MKW_PSP_NATIVE_BOOT=1 projects/psp/native-menu/build-live-cup.sh "$name"
```

Keep the six `.ui` files beside the matching `EBOOT.PBP`, `StaticR.map` and
`StaticR.banks`. The build relinks the existing
`shared-menu-transition-release` archived objects. Each page pack is 144,432
bytes and uses the same region after the color and depth surfaces. Driver
uses stock portraits, Kart uses the original static vehicle art and graph
tables, and Start uses the original OK border and artwork. The Back badge
shows Circle. Circle goes back and Cross confirms.

The native menu passes a typed race request after Start. The existing race
runtime can currently accept that request by applying it through the original
PAL page handlers while the PSP draws a loading screen. Those old handlers,
plus race boot, are still linked. Console Mii portraits and settings beyond
Records are pending. A new guest profile is committed by the existing save
path during race startup. Returning to the native menu after race and
hardware FPS have not been verified.

The first native boot replay reached interactive Licence in 82 ms in PPSSPP.
The existing-save and fresh-save replays exercised directional input, Confirm
and Back. The measured native pages ran at 59.94 FPS over 90-frame windows.
The fresh-save replay revisited Mii, selected the second guest, and reached the
race handoff with matching vehicle, drift and cup choices. At this point the
cursor and page were fully native. The handoff did not benchmark a course.

## Direct Grand Prix entry

To build the Luigi Circuit test with the race memory budget:

```sh
MKW_PSP_NATIVE_BOOT=1 MKW_PSP_DIRECT_RACE=1 MKW_PSP_RACE_MEM2_12M=1 \
    projects/psp/native-menu/build-live-cup.sh "$name"
```

The direct entry checks that the PAL save, section manager, pad and race
scenario are ready. It selects licence 1, writes the local player and 11 CPU
slots, applies the chosen driver, vehicle, engine class, drift mode and first
course in the cup, and queues Grand Prix section `0x19`. The stock race scene
takes over resource loading and simulation. The existing bootstrap reaches
a safe transition point in the first Wii section. For an existing licence,
the direct test skips the Class, Driver, Kart, Drift, Cup and Start handlers.
Fresh licences still use the existing Mii creation path and need a separate
direct-race replay.

With `qa-direct-race-trace` beside EBOOT, the direct build records the queued
race settings. The corresponding compatibility build records the same
fields at its original Start handler for comparison. In the Mushroom Cup
comparison, the direct route queued from section `0x3f` 15.6 s after final
Confirm. The original handlers took 27.6 s to reach the equivalent point.
The race loader opened `Race/Course/beginner_course.szs`.

Both routes on the default 10.5 MiB MEM2 budget hit the same animation
indirect dispatch failure at LR `8055ae5c`, target `0cd7177f`. The 12 MiB
comparison passed that failure, reached active race page `0x07` and
advanced from GX copy 164 to 192 over 88.559 s (0.316/s in PPSSPP).
The starting grid and driving remain unverified. Physical RAM headroom
for the larger guest budget still needs a cold PSP-2000 run.

## Earlier integrated PPSSPP tests

The static-preview comparison package is `native-menu-class-drift-final`. Its file hashes and route log are under `build-psp/physical-hardware`. At the 333 MHz emulated setting, the game reached the native screens from Licence through Driver and Kart. Each number is based on a settled window of 90 displayed frames. The `native-menu-glint` package ran the same route with the glint enabled.

| Screen | Previous game package | Native with static previews | Native with glint |
| --- | ---: | ---: | ---: |
| Class | 22.95 FPS | 59.94 FPS | 59.96 FPS |
| Drift | 19.23 FPS | 59.34 FPS | 59.94 FPS |
| Cup | 11.23 FPS | 59.64 FPS | 59.49 FPS |

Down and Up moved between Class rows and Confirm opened Driver. Drift accepted Manual and advanced to Cup, and Cup Confirm from Flower opened the original start prompt. The tested route stops at that prompt. Hardware validation, the remaining menu pages, and the original 3D previews are pending.

A repeat of the glint package returned to Drift with Circle and measured 59.46 FPS for Class and 59.94 FPS for Drift and Cup. The subsequent Driver trial used the original 12 portraits and measured 59.94 FPS. Right moved from Mario to Luigi, Left returned to Mario, and Confirm opened Kart. Other Driver rosters fall back to the existing renderer until their layouts are verified.

The `native-menu-start` package measured 59.48 FPS for Class, 59.94 for Driver and Drift, 59.82 for Cup and 59.94 for Start on the repeat 333 MHz run. The replay chose Luigi, reached Kart, chose Manual and verified original Drift button ID 0, chose Flower Cup and opened the native Start prompt. Circle returned to Cup with Flower still highlighted. A separate run verified Automatic used original button ID 1. The renderer is independent of Wii GX during these active screens. Licence, Kart, save and unlock handling, the race launch and transitions still depend on the original runtime. No build was deployed to the PSP-2000 during these tests.

The Wii reference shows the paired Drift demonstration panels beside a driver and kart preview. The PSP draws the panels from the original movie and leaves the driver preview out. [Wii Drift screenshot](https://www.lordoftherigors.com/single-post/150-cc-mario-kart-wii) · [Wii Cup reference](https://mario.wiki.gallery/images/1/16/CupSelect-MKWii.png)

## Earlier PPSSPP tests

At a 333 MHz emulated PSP clock, the original Cup page averaged 11.226 FPS and the native Cup page averaged 59.940 FPS. Both measurements cover 90 consecutive displayed frames after the page settled. The native window triggered zero code-bank loads. The component test also rendered the page and exercised the input state with only the two generated asset packs.

These packages were page-level prototypes. The integrated WiiCompiled package still starts through the existing boot path and uses the legacy game for entry, launch confirmation, Back and the surrounding pages. PSP-2000 performance and memory headroom still need a hardware run.

The first tested integration package is `build-psp/physical-hardware/cup-native-live-v2`. Its two runs verified that the highlight follows D-pad input, Back returns to Drift, and X on Flower Cup opens the game's start confirmation. The outgoing animation briefly shows the previous Mushroom Cup highlight and course list. The follow-up build to synchronize the outgoing visual state and improve footer contrast failed to pass the pre-Cup code-bank allocation error in two emulator attempts. The tested package is retained as the comparison build. The follow-up patch and logs are in the ignored `cup-native-live-v4` experiment directory and its associated run directories.

The Wii-style pass is packaged in `build-psp/physical-hardware/cup-native-wii-style` with a matching `WCCUPUI2` asset pack. At the same emulated clock, the renderer check averaged 59.74 FPS over 180 vblank-paced frames and exercised focus, Confirm and Back. The full-game run stalled at Class → Driver with invalid code-bank allocations. A retry reached Cup, but the 394,736-byte allocation for its assets failed. It displayed the legacy page at 11.212 FPS. The fallback and surrounding allocation failures are logged separately from the native renderer measurement.
