# WiiCompiled PSP port

This directory contains the experimental PSP port work for WiiCompiled. It is an engineering build, not a playable release. The project aims to run the original Mario Kart Wii code on a PSP through static recompilation and PSP-native system/rendering services; it does not run a Wii emulator on the PSP.

## Current state

Last verified on November 30, 2026:

- PPSSPP reaches the original 50cc, character, vehicle, drift, and cup selection screens. Recent matched QA windows spent about 3.54 seconds drawing 15 presentations (roughly 3.3 wall FPS); the target is 15 newly presented frames per second and the short-term goal is 5.
- Automated QA loads Luigi Circuit, enters the race scene and runs kart physics, collision, and AI controller updates through game counter 652. A dark course and broken intro text still prevent visual confirmation of the grid and manual driving.
- The packager reclassifies an orphan all-zero PRX relocation section and preserves real relocation records. The revised EBOOT boots in PPSSPP. The physical PSP previously reported `80020001` and later powered off during startup. The current hardware build awaits verification.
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

## Expert handoff — PPSSPP menu FPS (November 30, 2026)

The most recent matched menu run replaced 25 translated GX dispatch sites in
`Material::SetupGX` with direct PSP calls. The profiled scope dropped from
18.82 s to 4.01 s. Wall FPS rose from 3.685 to 4.124 at presentations 30–45,
2.414 to 2.854 at 90–120, and 1.295 to 1.758 at 150–195. These are
PPSSPP results. The 15 FPS target and physical PSP timing remain unverified.
Use `report-menu-fps.py --phases` for inclusive per-frame timings from
matched logs. Compare phases individually because the timers overlap.

`MKW_PSP_NATIVE_MENU_GX=1` enables the picture and material transforms in the
regular PSP shard build. Both shards compile. The combined build still needs
the same menu route and visual comparison. Luigi Circuit now renders the
opening flyover in PPSSPP, with visible texture and text defects. Starting
grid, driving input, AI and physical boot remain open. See
[`PORTING_STATUS.md`](PORTING_STATUS.md) for the latest logs and candidate paths.

After the matrix changes, the 150–195 window still spent about 425 ms per
presentation inside scene drawing, including 33 ms in native draw submission.
The next large target is the layout draw dispatch at `0x805E9268`. It took
24.72 s over 2,176 calls, while preparation took 10.81 s over the same
call count. Profile individual virtual draw targets in the same menu window
before assigning time to picture and text routines, since their timers overlap.

**Primary objective: reach 15 newly presented frames per second in PPSSPP on the stable menu pages.** This is a feedback-loop target; preserve normal selection/input and do not count auto-confirm or course-loading time as stable-menu FPS. A 15-frame window must take at most 1.00 s. The broader port goal remains Luigi Circuit with visible grid and controllable driving.

15 FPS is the intermediate menu target. The final target is at least 30 FPS
on a physical PSP, with a sustained frame budget of 33.3 ms. Move the
license-to-Grand-Prix menu presentation to native PSP code. Keep the existing
game selection and race-start interfaces. The CPU handles controls and menu
state, while the Graphics Engine draws batched 2D quads. Share unchanged
artwork within the menu and release menu-only allocations at the confirmed
transition to race resources. Verify the new path against the original menu
route before enabling it by default.

| Evidence | Result | How to interpret it |
|---|---:|---|
| Earlier matched menu windows, control | ~3.68 FPS (30–45), 2.40 FPS (90–120), 1.25 FPS (150–195), 2.16 FPS (240–270), 2.70 FPS (315–345) | These are the comparable settled-menu reference samples already recorded in the status history; variation by page/window is substantial. |
| Latest `--optimize-draw-o2` diagnostic run | ~1.54, 1.17, 0.98, 0.74, 1.05, 0.86, 0.70 and 0.79 FPS across sampled 15-frame intervals | Not a valid A/B regression claim: page transitions/course-load work contaminate several windows, and they were not aligned to baseline page/frame windows. The result does not establish an O2 gain. |
| Latest profile at shown=300 | `scene_draw` 12.277 s / 15 frames; `section_update` 1.988 s; `native_draw` 0.572 s; code-bank work 6.149 s (1,281 loads); bank cache ~5.5 MiB | Inclusive scopes overlap. The high total reflects mixed route/load work, so profile stable pages separately before choosing a fix. |
| Progression | Reached Mushroom Cup selection with Luigi Circuit first; automated route entered the dark course-loading/race transition | No verified visible starting grid or manual driving. This is not yet a playable-course milestone. |

The prior full-render profile identifies translated `RendererMenu::Draw` (`0x8059F508`) as a major hot path: 11.85 s over calls 64–96, compared with 0.19 s for lights, 0.005 s for completion, and 0.031 s for root switch. In a separate 15-presentation window, scene draw took 10.19 s, including 0.49 s native submission (timers overlap). The measured `Pane::CalculateMtx` direct-recursion, float, and animation-flattening experiments did not materially improve matched menu timing. Depth sorting was only ~7 ms over 704 calls. See the dated details in [`PORTING_STATUS.md`](PORTING_STATUS.md).

The new `projects/psp/specialize-menu-float.py --optimize-draw-o2` option applies GCC O2 only to translated `RendererMenu::DrawModels` (`0x8059ED68`) and `RendererMenu::Draw` (`0x8059F508`), leaving other translated code at Os. This was built as `build-psp/psp-menu-draw-o2-qa` and run in PPSSPP, but is an **unproven diagnostic**, not a default optimization. Compare it against the Os control on the same settled page, frame windows, emulator settings, save/assets and cache configuration before retaining or extending it.

A separate attempt to bypass menu character/vehicle models was rolled back after linking failed with `psp-objcopy: --redefine-sym: Multiple redefinition of symbol "func_8059ED68"`. No model-skip change is in the source. Revisit only with a clean native override/dispatch design and checks for visual and menu-selection parity; do not mask translated behavior or conflate this failed build with an FPS result.

Latest detailed local (ignored) run artifacts: `build/psp-upstream/draw-o2-repro.log`; failed experiment logs: `build/psp-upstream/menu-no-models-services.log` and `build/psp-upstream/menu-no-models-link.log`. Candidate folder: `build-psp/psp-menu-draw-o2-qa/`. These files are intentionally not committed because logs/builds can contain local paths and generated assets. The candidate EBOOT SHA-256 recorded for reproducibility is `59d4fcceb71ecf09871a2a3812e6bf63b91fd4d313ad30ba884e8fe5176550b2`.

**Recommended expert pass:** first make a fair, same-page Os-vs-O2 comparison with logs recording page identity, newly presented frame intervals, wall time, scene exclusive time, native GX time, bank loads/bytes, and emulator settings. Then optimize the largest exclusive PSP CPU cost in the menu hot path, keeping an opt-in QA marker and translated fallback. Verify screenshots plus manual select/Back behavior and confirm no bank/cache or course-load regression. Aim for 15 FPS; report intermediate values honestly. Do not spend the next pass on already-negative float, generic dispatch, depth-sort, or broad animation-flattening experiments unless the new profile changes their measured cost.

## Response to expert review

| Review area | Result and remaining work |
|---|---|
| Single precision, memory reads, compiler | Five float sites in `Pane::CalculateMtx` passed arithmetic checks and the automated cup route. Matched timing changed by less than 1% for those five sites. Program-wide single precision code generation remains untested. Grouped field reads and targeted `-O2` also gave no meaningful gain. Broader type inference and faster guest-memory access are candidates once profiling identifies a larger exclusive cost. |
| Scene and GPU | Opt-in `qa-batch-gx` cut waits from 4,800 to 240 per 15 frames at the same 4,785 native submissions. The matched window improved from 2.398 to 2.474 FPS. Recent profiling ruled out menu depth sorting (7 ms over 704 calls) and generic recursive dispatch (<1% change). The pane matrix routine recursively calls itself for all sampled child panes; the next PSP-native target is this traversal/calculation, while preserving translated fallback. Flattening menu animations did not improve the measured window. |
| Code banks and memory | Compact relocation records reduce the bank image from 42.3 to 34.1 MB with unchanged cache limits. All 189 banks produced identical relocated instructions at two test addresses. Race relocation time fell from 34.8 to 19.1 seconds over a matched 15-presentation transition, with about 12,500 bank loads in each run. Instruction reads still took about 32 seconds. Reduce repeated loads within the current memory budget and measure heap and stack headroom before adopting fixed overlays. |
| Race and hardware | Fixed a failed allocation that zeroed archive links and restored shared HUD resources required by Grand Prix. A PSP stream guard lets the race pass the old frame-611 stall. The source-level AX candidate normalizes a physical byte address before computing its DSP sample index. The GX copy fix restricts clears to the source rectangle. Early race frames retain more depth with that fix and still show a dark course. Manual controls and physical PSP startup remain unverified. |

The next FPS comparison should use default clock, full rendering, and one PPSSPP instance. Compare the same presented-frame windows and manually verify selection, highlight, accept, and Back. The fast-menu marker is for reaching the race sooner during diagnosis. Use the race color and depth trace to determine whether geometry disappears before framebuffer copy or at scanout. `projects/psp/PORTING_STATUS.md` records the latest pane timings and the evidence for the native matrix traversal target.

## Local assets and build outputs

The repository intentionally excludes game data. A local build expects the user’s own PAL game files at `Assets/main.dol` and `Assets/StaticR.rel`; `Assets` is ignored by Git. Do not add a disc image, extracted game archives, NAND saves, generated banks, or an EBOOT to a commit.

The PSP scripts use PSPDEV/PSPSDK (`psp-g++`, `psp-config`, `psp-ld`, and related tools) and generated translation shards. Generated shards and build outputs are local prerequisites and are not committed. The available build entry points are:

1. `node projects/psp/prepare-game-files.mjs` validates the local DOL/REL and prepares the linked REL in ignored `build-psp/`.
2. `projects/psp/build-translated-shards.sh` compiles generated translation shards for the PSP.
3. `projects/psp/build-code-banks.sh` lays out and packages translated code banks, then links the resident EBOOT.

Environment variables in the scripts select optimization mode, layout, output, memory budget, trace flags, and resident-symbol lists. `MKW_PSP_COMPACT_BANK_RELOCS=1` selects the compact bank format. `MKW_PSP_STREAM_CURSOR_GUARD=1` applies the stream diagnostic and `MKW_PSP_AX_CURSOR_NORMALIZE=1` enables the separate source correction in the PAL build. Use separate output directories for experiments. Keep QA macros and markers such as `qa-auto-confirm`, `qa-race-trace`, `qa-race-gx`, and `qa-batch-gx` in diagnostic packages. `stage-qa-build.py --menu-single` creates a one-archive `DATA-PSP` override for menu asset comparisons.

## Regression and sharing rules

- Preserve the original translated behavior and a callable original fallback for native fast paths.
- Compare candidates at the default PSP clock with the same save, assets, markers, and matched EBOOT/map/banks. Use one PPSSPP instance at a time.
- Separate stable-menu FPS from page-transition and synchronous course-load time. Record presented-frame counts, worst stalls, bank work, heap availability, and rendered output.
- A boot or course archive load is not a playable-race milestone. Verify grid, input, AI, and actual driving before calling Luigi Circuit playable.
- Never publish proprietary game assets, personal NAND data, Memory Stick logs, or local absolute paths. Ask an expert to reproduce with their own legally obtained game files.
- GitHub Actions are intentionally not part of this debugging loop. The PSP branch is shared without opening a pull request or dispatching a workflow.
