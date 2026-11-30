# WiiCompiled PSP port

This directory contains the experimental PSP port work for WiiCompiled. It is an engineering build, not a playable release. The project aims to run the original Mario Kart Wii code on a PSP through static recompilation and PSP-native system/rendering services; it does not run a Wii emulator on the PSP.

## Current state

Last verified on November 30, 2026:

- PPSSPP reaches the original menu flow and the 50cc, character, vehicle, drift, and cup selection screens. The 15 FPS menu target is not met: settled windows are usually about 1.5–3 FPS in PPSSPP.
- Automated QA reaches the Luigi Circuit race transition and loads `Race/Course/beginner_course.szs`. The last race trace remains in course setup around presented frame 588, sampling animation evaluation, instance setup, and `MultiArcResourceAccessor::GetResource`. It has not verified the starting grid, controls, AI, or driving.
- Physical PSP startup is unverified. Earlier tests reported `80020001` (“Game could not be started”) and one device power-off. PPSSPP success does not establish PSP compatibility; the hardware error has no confirmed root cause.
- Audio is deferred. Visual/menu cuts are limited to nonessential effects and previews; original selection and race logic must remain intact.

See [`PORTING_STATUS.md`](PORTING_STATUS.md) for the detailed, dated execution history, build identities, logs, known regressions, and next diagnostic steps. Treat older entries as historical unless a later entry confirms them.

## Architecture

| Part | Role | Main location |
|---|---|---|
| Static game translation | Converts the original PPC game code into code compiled for the PSP’s MIPS Allegrex CPU; translated routines remain responsible for game behavior. | `generated/build_shards/`, `projects/psp/build-translated-shards.sh` |
| PSP runtime services | Supplies PSP-specific boot, memory, file, thread, input, and low-level compatibility paths used by the translated game. | `runtime/src/platform/psp/`, `runtime/include/isa/` |
| GX-to-PSP renderer | Translates the game’s GX drawing work into PSP GU/GPU commands, texture handling, and framebuffer output. | `runtime/src/platform/psp/psp_gx_*`, `runtime/src/platform/psp/hle/gx_*` |
| Banked code loader | Keeps translated code in bounded PSP memory, loading and relocating banks as needed; resident entry points reduce repeated bank loads. | `runtime/src/platform/psp/psp_code_banks.cpp`, `projects/psp/layout-code-banks.py`, `projects/psp/link-resident-game.sh` |
| Boot and race diagnostics | Adds opt-in startup checkpoints, frame timing, allocation and resource traces, and QA route automation. | `runtime/src/platform/psp/psp_game_boot.cpp`, `runtime/src/platform/psp/psp_runtime_diagnostics.cpp` |

The executable, resident map, and bank image are a matched set: `EBOOT.PBP`, `StaticR.map`, and `StaticR.banks` must come from the same link. Mixing them can fail relocation or dispatch at startup. Build products and personal game files are not source-controlled.

## Performance findings

The current default-clock PPSSPP measurements show that menu frame time is mostly software scene/layout work, not display copy or code-bank reads on settled pages:

- Scene drawing commonly takes about 5–6.3 seconds per 15 presented frames, with some slower windows.
- Native GX submission is roughly 0.4–0.5 seconds in the same steady windows. Copy/scanout are much smaller.
- `Pane::CalculateMtx` (`0x80078EF0`) takes about 1.15 seconds per 512 calls in one measured window. Its matrix concatenations take about 33 ms total per 512 calls, so further matrix-cache/FMA tuning is not a promising FPS fix.
- A matrix cache hit about 10% of calls but changed matched menu timings by only about 1–2%; it remains an opt-in QA experiment, not an accepted optimization.
- Bank work can slow transitions and some menu windows, but settled windows with zero bank loads are still slow. Reducing the bank cache further worsens menu reloads and is not the current priority.

The shortest evidence-based next step is to profile the indirect layout draw call (`0x8007918C`) and the exclusive time inside the layout calculation. Optimize only the measured dominant part, behind a QA switch, while preserving the original routine as fallback. Compare identical menu windows and manually verify selection, highlight, accept, and Back before keeping a change. For course startup, measure resource lookup time and accessor-list traversal before attempting a cache; any index must respect archive attach/detach lifetime and must not retain pointers into unloaded archives.

The target of 15 newly presented menu frames per second means no more than 1 second per 15 frames. Current PPSSPP windows are several times slower than that. Physical PSP frame rate has not been measured.

## Local assets and build outputs

The repository intentionally excludes game data. A local build expects the user’s own PAL game files at `Assets/main.dol` and `Assets/StaticR.rel`; `Assets` is ignored by Git. Do not add a disc image, extracted game archives, NAND saves, generated banks, or an EBOOT to a commit.

The PSP scripts use PSPDEV/PSPSDK (`psp-g++`, `psp-config`, `psp-ld`, and related tools) and generated translation shards. Generated shards and build outputs are local prerequisites and are not committed. The available build entry points are:

1. `node projects/psp/prepare-game-files.mjs` validates the local DOL/REL and prepares the linked REL in ignored `build-psp/`.
2. `projects/psp/build-translated-shards.sh` compiles generated translation shards for the PSP.
3. `projects/psp/build-code-banks.sh` lays out and packages translated code banks, then links the resident EBOOT.

Environment variables in the scripts select optimization mode, layout, output, memory budget, trace flags, and resident-symbol lists. Use separate output directories for experiments. QA macros and marker files such as `qa-auto-confirm`, `qa-race-trace`, `qa-profile-layout`, `qa-profile-matrix`, and `qa-profile-resources` are for PPSSPP diagnostics only; never copy a QA automation build to the physical PSP as a release candidate.

## Regression and sharing rules

- Preserve the original translated behavior and a callable original fallback for native fast paths.
- Compare candidates at the default PSP clock with the same save, assets, markers, and matched EBOOT/map/banks. Use one PPSSPP instance at a time.
- Separate stable-menu FPS from page-transition and synchronous course-load time. Record presented-frame counts, worst stalls, bank work, heap availability, and rendered output.
- A boot or course archive load is not a playable-race milestone. Verify grid, input, AI, and actual driving before calling Luigi Circuit playable.
- Never publish proprietary game assets, personal NAND data, Memory Stick logs, or local absolute paths. Ask an expert to reproduce with their own legally obtained game files.
- GitHub Actions are intentionally not part of this debugging loop. The PSP branch is shared without opening a pull request or dispatching a workflow.
