# PSP menu rendering pass

The [read-only expert brief](EXPERT_HANDOFF.md) summarizes the current performance target, comparisons with PSP ports and review questions.

This pass uses the existing Mario Kart menu, input state, assets and scene flow on `codex/psp-expert-review`. The baseline from the earlier review is 1.915 FPS over presentations 150–195. That historical run used a different renderer build and command-list batching. Compare it for scale and use the fresh paired control to isolate the change.

## Exact affine matrix accumulation

The resident linker now enables the branch's existing `MKW_PSP_MATRIX_UNIT_PRODUCT` shortcut by default. Set it to `0` to rebuild the old control. When the accumulator is zero and one operand has magnitude exactly one, the fused multiply-add can return the other operand with the correct product sign, provided that operand is normal. The fallback still handles subnormals, NaNs, infinities and other arithmetic. The change uses the same existing guest matrix inputs and output writes, including in-place operands.

The host regression now runs all four rounding modes and includes minimum and maximum normal floats, signed zeros, subnormals and nonfinite values. It passed with the shortcut enabled at `-O2 -frounding-math`.

## Benchmark setup

The benchmark uses fresh copies of the saved zero-shortcut and unit-product packages from `build-psp/menu-calc-phases`, with byte-identical translated objects and the same assets, initial save and flags. Both have identical menu profiling instrumentation. Launch one PPSSPP process at a time with JIT and the same Vulkan/fast-memory configuration. Both replays use the existing QA confirm sequence to exercise the actual menu draw path. FPS uses elapsed wall time between fresh PSP presentations. Guest scope counters are inclusive and can overlap.

Raw logs are in `build-psp/menu-optimization-isolated`. To inspect an interval from the worktree root, run:

```sh
python3 projects/psp/report-menu-fps.py \
  build-psp/menu-optimization-isolated/zero.log --start 150 --end 195 --phases
```

## Measured results

| Run | 150–165 | 165–180 | 180–195 | Aggregate 150–195 | Scene draw |
|---|---:|---:|---:|---:|---:|
| Historical review baseline | 1.581 | 2.140 | 2.141 | 1.915 FPS | 419.05 ms/frame |
| Matched control | 1.532 | 2.067 | 2.067 | 1.852 FPS | 432.82 ms/frame |
| Unit-product shortcut | 1.575 | 2.142 | 2.135 | 1.911 FPS | 424.92 ms/frame |
| Unit-product shortcut + GU batching | 1.574 | 2.141 | 2.141 | 1.911 FPS | 419.24 ms/frame |

The shortcut cut the aggregate presentation window from 24.302 s to 23.551 s, a **3.2% FPS gain** over its matched control. At equal call counts, matrix concatenation dropped from 3.302 s to 2.556 s across 114,688 calls (**22.6% less time**). Root layout calculation dropped from 10.726 s to 9.993 s across 2,176 calls (**6.8% less time**). Those counters are cumulative, while the FPS table covers frames 150–195.

The third run used the same candidate EBOOT with the existing `qa-batch-gx` marker added. Batching cut inclusive native draw time from 33.58 to 27.97 ms per frame (**16.7% less time**), while the aggregate window changed by only 8 ms (23.551 to 23.543 s). Batching remains opt-in.

The candidate remains in the historical 1–2 FPS range. The matching interval with no bank loads still takes roughly seven seconds for 15 presentations. A larger gain needs less repeated work across the existing picture, text and material path.

## Remaining work

- Compare manual selection and Back, transitions and visual output on the current branch build. The automated timing window alone cannot verify that route or the race handoff.
- Reduce repeated picture material and glyph work using cached decoded resources and prepared draw data. Preserve compositing order, scissor, alpha and animation. Measure layout calculation and drawing separately to avoid assigning the same time twice.
- Check every settled page with fixed input and measure page-transition latency separately. Verify on a PSP-2000 once the existing build's independent startup issue is resolved.

## Follow-up pane benchmark

The fresh control uses the existing picture/material native-GX layout and the default unit-product matrix shortcut. It was relinked into `build-psp/menu-pane-pass/control-link` with the prior compiled service objects and resident list. The candidate adds the existing direct PSP GX glyph calls to the normal `MKW_PSP_NATIVE_MENU_GX=1` shard build. It replaces translated dispatch at glyph texture binding and GX Begin with the equivalent native wrappers. The glyph vertices, FIFO commands, and per-glyph render order continue through the existing path.

The three diagnostic packages derive from the fresh control. For each one, the first two instructions of the selected banked manager draw entries were replaced with an immediate return and a no-op delay slot. The entries resolve to linked addresses `0x005ee6a0` for pictures and `0x005eea74` for text in this layout. No relocation touches the patched words. The diagnostic packages can omit original artwork and bypass manager-side state effects. Their measurements are exploratory estimates of removable work and need a fixed-page comparison before using them to set a performance ceiling.

The new logs are under `build-psp/menu-pane-pass`. The automated runs use the established 150–195 benchmark window, and therefore include any transition occurring in that window.

For reproduction, launch the staged packages in `build-psp/menu-pane-pass` with `build-psp/menu-calc-phases/run-menu-probe.sh` and the absolute path to `build-psp/menu-layout-prep/benchmark.ini` as its second argument. The first argument is the absolute package directory, and the third is the output log. The runner passes `-j` to PPSSPP and stops after presentation 195. Use one instance and start each run from a freshly staged copy of `build-psp/menu-picture-native-gx/package` via `projects/psp/stage-qa-build.py`.

The candidate and its dedicated matched control rebuild the same glyph shard with `MKW_PSP_OPT=Os`, setting `MKW_PSP_NATIVE_MENU_GX` to 1 and 0 respectively for that shard alone. Both builds reuse all other object files from the native picture package, use the same prior service objects, compact bank relocations, resident symbols and `MKW_PSP_MEM2_MIB=12`. The fresh diagnostic control uses the pre-existing layout objects. The matched full-render builds regenerate the layout with the regular bank build script. Both sets inherit some per-call profiling from retained shards.

| Diagnostic over presentations 150–195 | Wall ms/frame | FPS | Wall saving vs full control |
|---|---:|---:|---:|
| Fresh full control | 499.8 | 2.001 | — |
| Picture manager bypassed | 372.5 | 2.685 | 127.3 ms |
| Text manager bypassed | 455.0 | 2.198 | 44.8 ms |
| Both managers bypassed | 338.9 | 2.951 | 160.9 ms |

All four runs logged the deferred menu milestones `0x6b` and `0x6c` and produced 195 fresh presentations by the existing counter. The window from 165 to 195 contained zero code-bank loads in the full control. Over that shorter window, bypassing both managers increased the rate from 2.305 to 3.525 FPS (1.53×). Even the combined bypass falls about 89 ms/frame short of the 249.9 ms/frame doubling budget in the established 150–195 window. Scene draw still averaged 235.8 ms/frame after both bypasses. A larger optimization needs to reach outside the two manager draw routines. Earlier nested timings point to layout preparation and control traversal as candidates. Per-phase timers are inclusive.

These results come from one automated run per package. The page milestones and consistent render counts support a comparison along the automated route. Fixed-page idle, moving highlight, visual comparisons and downstream race verification remain open.

### Full-render result

| Full-render package, presentations 150–195 | Wall time | Wall ms/frame | FPS | Scene draw ms/frame |
|---|---:|---:|---:|---:|
| Dedicated matched control | 21.979 s | 488.4 | 2.047 | See matched.log |
| Direct GX glyph calls | 21.929 s | 487.3 | 2.052 | 384.1 |

The measured difference is about 0.23% in FPS, or 1.1 ms/frame. Over presentations 165–195 the difference was 4 ms total. Both reached deferred page `0x6c` with the same native draw counts across the three windows. I removed the build integration for this experiment because the timing does not establish a useful gain. The exact runnable candidate remains in `build-psp/menu-pane-pass/candidate`. Its EBOOT SHA-256 is `70c999e4e28d03ac846c63ff083d18815d2394c6ad0a1abaf618fc91eb11d408`. The matched control EBOOT SHA-256 is `3923de48baf71702031908b6e2d6f86e8ac53b22f1c56ea5a21033b7a50bba3d`. Keep the respective maps and banks alongside them.

The candidate still needs approximately 243 ms/frame of additional savings to double the dedicated matched control. Layout preparation and the work that remains in the 235.8 ms diagnostic scene scope are the next measured boundaries to isolate. There is no verified full-render 2× improvement, paired screenshot comparison or manual input validation from this pass.

## Fixed-section follow-up

The matched translated object list from the previous pass contains three shards with compiled `[psp scene phase]` logging. The low-overhead package rebuilds those same derived sources with the per-call timer instances removed. This retains the earlier picture/material and matrix changes. The QA pad service supports a `qa-hold-section` file containing a hexadecimal section ID. The harness uses `48`, the active section observed along the prior automated route. Upon reading that active section from the game, the QA service logs the guest GX frame and withholds synthetic confirm. Physical input still goes through the normal pad mapping.

The original combined-bypass log gives the following inclusive deltas between presentations 180 and 195. The accumulated call counters are updated in batches of 32, so these are estimates at the two reporting boundaries.

| Resolved scope | Calls in sample | Inclusive ms/presentation |
|---|---:|---:|
| LayoutUIControl::Draw | 448 | 251.4 |
| ControlGroup::Draw | 288 | 115.0 |
| MainLayout preparation at 0x805E91BC | 288 | 79.5 |
| MainLayout call at 0x805E91A8 | 288 | 39.8 |
| MainLayout draw at 0x805E9268 | 288 | 10.8 |

The scene wrapper measured 210.1 ms/presentation in the same interval. The larger cumulative control timer includes repeated nested calls. The table cannot be summed or used to assign exclusive costs. It does show substantial preparation work surviving the removal of picture and text draw bodies.

Builds, logs, and the local harness are under `build-psp/menu-fixed-page`. The clean and profiled builds share the held-section service object and the same menu data. The cache experiment stages a copy of the clean package with the existing `qa-cache-matrix` opt-in.

The capture confirms section `0x48` is Select Class with 50cc focused. The hold began at guest GX frame 160. After settling, presentations 105–195 spanned 28.548 s in the low-overhead build and 28.727 s in the instrumented build. That is 3.153 and 3.133 FPS respectively, with 0.64% higher FPS after removing the probes in these single runs. The clean run emitted zero scene-phase lines and experienced zero bank loads in the measured window. This is a distinct workload from the historical 1.915 FPS and diagnostic 2.001 FPS route averages.

On Select Class, the instrumented window attributed 95.6 ms/presentation inclusive to the text manager, 34.9 ms to pictures, 28.8 ms to MainLayout preparation and 14.0 ms to the MainLayout call at `0x805E91A8`. The whole scene averaged 250.1 ms. The older no-draw window ran later in the route and had heavier control and preparation timings. These scopes do not establish an exclusive breakdown for either workload.

[Select Class baseline](../../build-psp/menu-fixed-page/clean.png) · [Instrumented capture](../../build-psp/menu-fixed-page/profile.png) · [Low-overhead package](../../build-psp/menu-fixed-page/clean/EBOOT.PBP)

The clean package EBOOT SHA-256 is `8608f26e75e29132ea1221284be3075b798201706183738d5f937affbe83a842`. Its map and banks hashes are `29d496686a815696c39ba9b11c3c5fd209abc3e7b4602233eb8a36b73557170a` and `d6805c0c2db1765e520edf3756c0f139c76eff328bb9749c814d34f1662935ae`.

The existing 64-entry exact matrix cache reached 3.146 FPS versus 3.153 FPS on the same clean EBOOT and held selection. That is a difference of roughly 0.2% over the 90-presentation window. Its cumulative counter ended at 7,525 hits in 73,728 calls (10.2%, including warm-up). The static 64-entry array consumes approximately 10 KiB, and each hit still compares the input matrices, identity constant and FP mode. The experiment stays opt-in. Both captures show the same 50cc selection and text at their respective animation phases. [Cache capture](../../build-psp/menu-fixed-page/cached.png)

From the worktree root, reproduce the clean FPS calculation with:

```sh
python3 projects/psp/report-menu-fps.py \
  build-psp/menu-fixed-page/clean.log --start 105 --end 195 --phases
```

For a rerun, stage a fresh package from the desired link folder and the same menu-picture-native-gx template. Write `48` to its `qa-hold-section` file and run the same one-instance PPSSPP harness as above. Use `qa-cache-matrix` only for the cache experiment.

The combined picture/text manager bypass on the same held Select Class section reached 4.997 FPS at 200.1 ms/presentation. The normal frame counter advanced, and the scene still submitted some draws from other paths. Removing the two managers' artwork saved 117.1 ms/presentation versus the clean control and reduced scene draw from 248.8 to 122.7 ms/presentation. This diagnostic covers about 74% of the 158.6 ms/presentation saving required for doubling on this page. Even a zero-cost replacement at those two boundaries would leave about 41.5 ms/presentation to recover elsewhere. Text preparation has the larger measured draw scope on this page, while the earlier moving route has heavier layout/control work. A reusable prepared-text path needs the original writer's formatting, animation, material, clipping, ordering and texture lifetime dependencies established before caching can be enabled.

The repeated clean control reached 3.155 FPS. A separate full-render experiment applied `-O2` to the text writer and four related routines (`805CEE08`, `805CF2BC`, `805CF598`, `805CF680`, `805CF7E4`) while retaining `-Os` elsewhere. It reached 3.153 FPS across the same 90 presentations. Scene draw averaged 248.0 ms versus 248.7–248.8 ms for the clean runs. That is within the observed variation and the experiment remains isolated. [Text candidate screenshot](../../build-psp/menu-fixed-page/text.png) · [Text candidate EBOOT](../../build-psp/menu-fixed-page/text/EBOOT.PBP)

The 4.997 FPS diagnostic gives a budget for changing the renderer. The translated text writer already traverses prepared glyph records, so the appropriate replacement boundary is the run submission, with the existing renderer handling unsupported material or clipping cases. Measure reuse of formatted runs and the residual scene traversal before claiming a production speedup. Active navigation, re-entry, race handoff and exclusive timings for the residual scene work remain open. The retained source change is the QA section hold.

## Native glyph quad submission

`MKW_PSP_NATIVE_GLYPH_QUAD=1` builds a guarded native path for complete 32-byte glyph quads in the PSP text writer. It submits the four signed XY and unsigned UV vertices through the native PSP vertex path, bypassing the FIFO attribute parser for the supported format. Display lists, partial packets and other descriptors still use the FIFO. The replacement works at one glyph per draw and preserves the current material/setup calls.

On held Select Class, presentations 105–195 averaged **3.155 FPS** versus **3.153 and 3.155 FPS** on the two clean control runs. The scene timer decreased from 248.7–248.8 to 242.4 ms per presentation. Wall FPS stayed within control variation. The build remains opt-in. The candidate capture shows the same visible selection, artwork and readable text as the baseline. Manual navigation and race handoff remain unverified. The linked glyph routine calls the new helper, but this run did not collect fast-path hit counts.

[Candidate screenshot](../../build-psp/menu-native-glyph/select-class.png) · [Candidate EBOOT](../../build-psp/menu-native-glyph/package/EBOOT.PBP) · [Run log](../../build-psp/menu-native-glyph/ppsspp.log)

Candidate EBOOT SHA-256 is `045b452329c703b0de4ba7ae355ce7f0a343f11ad6202b150a13665f8c95572e`. Keep the staged map and banks alongside it. The result leaves compatible glyph-run batching and removing repeated upstream preparation as distinct implementation work.

## Retained rendering investigation

The first full-art diagnostic adds exclusive scopes to five derived translation
shards. The scene wrapper starts a window, and each scope subtracts the elapsed
time of its instrumented children, including recursive pane calls. The collector
tracks address and visits in a bounded table. It reports after 15 scene draws.
A visit is marked repeated when the same scope and address recur within one
scene draw. The settled display log has one scene draw per presentation.

The table averages five complete windows at guest GX frames 214–288 on Select
Class. The page was held at active section `0x48` with 50cc focused. The
exclusive profile takes 334.8 wall ms/presentation and reaches **2.987 FPS**
over shown 105–195. The saved low-overhead run takes 317.2 ms and reaches
3.153 FPS. The deeper diagnostic adds about 17.6 wall ms/presentation relative
to that reference. Changes in code layout and timer overhead both contribute to
that difference. Use the uninstrumented build for performance comparisons.

| Scope | Entry | Calls per scene | Exclusive ms per scene |
|---|---|---:|---:|
| Text manager, including its uninstrumented children | `805E805C` | 18 | 94.45 |
| Scene work outside the measured descendants | `8051BC78` | 1 | 73.18 |
| Picture manager, including its uninstrumented children | `805E7F38` | 53 | 44.86 |
| Recursive pane calculation | `80078EF0` | 105 | 28.85 |
| MainLayout pre-draw | `805E91A8` | 9 | 14.43 |
| MainLayout draw outside the measured descendants | `805E9268` | 9 | 5.61 |
| Control group outside the measured descendants | `805C2948` | 14 | 0.93 |
| MainLayout preparation outside pane calculation | `805E91BC` | 9 | 0.71 |
| Layout UI control outside the measured descendants | `8063DB84` | 20 | 0.15 |
| **Total exclusive scene** | | | **263.16** |

Ten unique Layout UI controls each receive two calls per scene. Twelve unique
control groups receive fourteen calls. All 105 pane addresses are unique inside
each settled scene. There was no table overflow in these windows. Skipping
duplicate traversal alone has little budget in the wrappers, and the pane
calculator does no same-scene duplicate work here. The original code writes
the local matrix at pane offset 84 and the transformed matrix at offset 132.
The latter depends on the current parent matrix or draw-info matrix. The
original path also recursively visits children. Equality of a local transform
alone is insufficient evidence for skipping the whole pane call.

The approximately 32 ms of native draws on this page is inside the scene
measurements. The 73 ms remainder includes all unprobed descendants and some
diagnostic overhead. It is unresolved in this first profile. The earlier
210 ms no-draw result came from a different route and cannot be assigned the
costs measured on this page.

The low-overhead resident and full bank-layout ELFs had no
`ScenePhaseTimer`, `RecordScenePhase` or `RecordGlyphPhase` symbol under
`psp-nm -C`. The full-render control retains the normal display window counters.
The original held-page screenshot and the diagnostic capture both show the
class rows, description and 50cc selection.
[Control capture](../../build-psp/menu-fixed-page/clean.png) ·
[Diagnostic capture](../../build-psp/menu-retained/profile.png) ·
[Diagnostic log](../../build-psp/menu-retained/profile.log)

The diagnostic EBOOT, map and banks SHA-256 values are respectively
`e4e238ff3c3adfe29927b2cd27750b05a715e3d3c32b675eb397d1d8617eb63d`,
`2b742283f855d3f468e6068f0c0e9d07eb13f7d950630d50dd4898b8cdafd1ea` and
`bbafd9201989c36e512b9fcfa4b18de6b47594b99d72025bf0af6594aedda4e7`.
Its full-art package is under `build-psp/menu-retained/profile`.

### Navigation control

Adding `qa-navigate-class` to the QA package with `qa-hold-section` set to
`48` sends two Down presses, two Up presses and Back at fixed GX frame
offsets. The inputs use the normal pad path. The runtime logs the actual
delivery frame, and screenshots verify the observed focus and help text
independently of the input log.

| Full-art control workload | Presentations | FPS | Wall ms/presentation |
|---|---:|---:|---:|
| 50cc idle, shown 105–150 | 45 | 3.132 | 319.3 |
| Directional navigation, shown 150–345 | 195 | 3.124 | 320.1 |

The focus moved 50cc → 100cc → 150cc → 100cc → 50cc. Back was delivered
at GX frame 445. The shown=360 capture is in the exit animation.
That 15-presentation sample spans 4.804 s and cannot resolve time to the
next settled page.

[50cc](../../build-psp/menu-retained/nav-control-120.png) ·
[100cc](../../build-psp/menu-retained/nav-control-180.png) ·
[150cc](../../build-psp/menu-retained/nav-control-225.png) ·
[100cc after Up](../../build-psp/menu-retained/nav-control-270.png) ·
[50cc after Up](../../build-psp/menu-retained/nav-control-315.png) ·
[Back transition](../../build-psp/menu-retained/nav-control-360.png)

The navigation control is `build-psp/menu-retained/nav-control/EBOOT.PBP`.
The EBOOT, map and banks SHA-256 hashes are respectively
`763e9d18b0f6e968a541e9d4a3cf58757733d3e4383016b14f7904f4c00c4f88`,
`7e48b9b37d181085f8935947fb75012578478465702e74ec1a3d246776e57006` and
`b5dd4d158e0d544ffa4b180e528c8de5a4661d6df3883791f81c762574c498c0`.

Reproduce from the worktree root using a fresh staging directory and the
existing PPSSPP installation. Run one PPSSPP instance and keep
`qa-fast-menu` absent.

```sh
p="$PWD/build-psp/menu-retained"
python3 projects/psp/stage-qa-build.py build-psp/menu-picture-native-gx/package \
    "$p/nav-control-link" "$p/nav-control-replay"
printf '48\n' > "$p/nav-control-replay/qa-hold-section"
touch "$p/nav-control-replay/qa-navigate-class"
sh "$p/run-navigation.sh" "$p/nav-control-replay" "$p/nav-control-replay.log" "$p/replay"
python3 projects/psp/report-menu-fps.py "$p/nav-control-replay.log" --start 105 --end 150
python3 projects/psp/report-menu-fps.py "$p/nav-control-replay.log" --start 150 --end 345
```

### Where the remaining time goes

A second full-art diagnostic splits the scene remainder and the text manager.
The idle column covers three complete 15-scene windows at guest GX frames
199–243. Directional navigation leaves the same two layers dominant.

| Child scope | Entry | Exclusive idle ms per scene |
|---|---:|---:|
| Menu renderer outside the measured Section draw | `8059F508` | 65.54 |
| Scene dispatcher outside the measured menu renderer | `80564D60` | 7.18 |
| Section draw outside the measured descendants | `80622764` | 0.48 |
| Per-glyph path, including its unprobed GX calls | `805CF598` | 81.03 |
| Text GX setup | `805CF2BC` | 13.56 |
| Text writer loop outside the sampled children | `805CEE08` | 0.71 |
| Alternate glyph path | `805CF680` | 0.00 |

The writer calls `805CF598` roughly 266 times per settled scene. That
routine reads prepared glyph records, prepares vertices and UVs, loads the
texture and emits GX calls. A retained label must skip this per-glyph work
at the writer boundary to recover a material fraction of the 81 ms. It
still needs to apply the current label transform, visibility and draw state.
The existing glyph experiment changes only the final submission. The 65.54
ms in the menu renderer still needs call-site isolation. In particular, the
renderer enters `80565DA0` on both sides of its first Section draw. Timing
those calls and recording their resource IDs and draw counts would show how
much work can be shared across the two passes.

The first attempt to sample pane inputs and outputs used the translated
flat-range resolver. It recorded zero valid comparisons under checked guest
memory. This reflects the resolver contract and says nothing about how often
the data changes. The follow-up uses the checked memory range API and
reports validation effort separately from the scene scopes.

The checked-memory diagnostic compared 4,410 consecutive idle samples. All
4,410 local-field snapshots, local matrices and world matrices were bitwise
identical. During directional navigation, local fields and local matrices
matched in 17,513 of 17,640 comparisons (99.28%). World matrices matched in
17,185 (97.42%). The comparison copies the 32 bytes starting at pane offset
44 and compares the resulting 48-byte matrices at offsets 84 and 132.
The average cost of reading, copying and comparing these samples was
0.37 ms/scene idle and 0.38 ms/scene during navigation. This measures
snapshot cost. A production guard also needs the draw-info inputs, parent
dependencies, quantization state and lifecycle checks.

The corrected diagnostic ran at 2.994 FPS idle and 2.973 FPS during
directional navigation over the same shown windows as the control. The
highlight and description at 150cc were visible in both captures. After
Back, the diagnostic showed Select Licence at presentation 405. The
43,240-byte profiling table resides only in the diagnostic build.
[150cc diagnostic](../../build-psp/menu-retained/checked-225.png) ·
[Back destination](../../build-psp/menu-retained/checked-405.png) ·
[Log](../../build-psp/menu-retained/checked.log)

The checked diagnostic package is `build-psp/menu-retained/checked/EBOOT.PBP`.
Its EBOOT, map and banks SHA-256 values are
`4591b66ea8a233a92236f914b41c01b9eeceaec4afe3dc82d8be00491d30ea12`,
`19c005978cac0174c0596397491374a8852b6a020c74e0a5b2c93841e94939d8` and
`44561d3c589e86215b6c0f48291c0a89e6c910c7fba44075ccd0fc117f6a30f3`.
`build-psp/menu-retained/build-checked.sh` contains the shard compile,
bank link and package steps. Replay the same navigation harness with this
package and read `[menu exclusive]`, `[menu visits]` and `[menu pose]` in the log.

### Implementation status

This pass added QA profiling and deterministic input. No draw preparation
was skipped. There is no retained-render package, per-change speedup or
production cache-memory figure. The navigation control still needs about
160 ms/presentation of savings to exceed 2×. Even removing all 29 ms of
pane math would leave about 131 ms/presentation to recover. The previous
4.997 FPS number still refers to a different, missing-art diagnostic.

The next implementation boundary is the text writer's submission of a
whole prepared run. Establish the lifetime of its source glyph records
and textures and replay stable runs with current transform, inherited
alpha and clipping. The `805CF598` path is the best measured source of
recoverable work there. In parallel with that investigation, resolve the
two `80565DA0` calls before relying on the 65 ms menu renderer scope as a
source of savings. It may contain work with different state on each pass.
Held repeat and a settled Select Class re-entry remain unverified.

A separate fresh control run with the QA hold removed reached visible
driver, vehicle, drift and Mushroom Cup Start confirmation screens by
presentation 405. The vehicle screen already shows checkerboard
placeholders in the control. This run stopped at confirmation. Race
handoff and the previously reported dark course transition remain
unverified in this pass.

[Driver](../../build-psp/menu-retained/route-control-180.png) ·
[Vehicle](../../build-psp/menu-retained/route-control-225.png) ·
[Drift](../../build-psp/menu-retained/route-control-315.png) ·
[Cup Start confirmation](../../build-psp/menu-retained/route-control-405.png) ·
[Route log](../../build-psp/menu-retained/route-control.log)

## Prepared glyph runs on Select Class

The new QA path enters at the original 24-byte glyph-record loop in
`805CEE08`. The original first glyph establishes GX state. Eligible
consecutive glyphs with matching material mode, colour selector and texture
object are submitted as one quad batch. The original loop draws a matching
successor after each batch, preserving its normal register outputs. The
alternate 68-byte glyph records, state changes, clipped-out records and
unsupported GX descriptors continue through the existing path.

The cache holds eight runs of up to 16 glyphs and occupies 7,200 bytes in the
QA build. It stores exact record bytes and decoded XY/UV data. Reuse checks
the current records, so replacing or reusing guest backing memory cannot
reuse stale geometry. The renderer still uses the currently bound GX
texture, transform and clipping state. The cache owns no textures or guest
pointers. The experiment is gated by the `qa-native-glyph-runs` marker in a
QA build and active section `0x48`.

The isolated build and replay scripts are under
`build-psp/menu-glyph-runs/{build,replay}.sh`. The control and candidate
have identical EBOOT, map and bank contents. The marker is the sole
package configuration change. The run order is control, candidate,
candidate repeat, control repeat. The existing navigation harness uses
the 105–150 idle window and 150–345 directional navigation window, with
Back checked separately.

The prepared-run path actually skipped 6,480 translated glyph calls over
each 30-frame steady interval, or 216 per frame. The idle full-menu native
draw count fell from 319 to 122 per presentation. The cache reported
1,616 hits and 3,418 misses by GX frame 427 in the first candidate replay.
The A/B measures the combined effect of preparing and batching runs with
cache reuse enabled.

The two packages matched visually at the inspected 50cc and 150cc
captures. The 100cc capture at presentation 180, the return to 50cc at 315
and the Select Licence capture at 405 were byte-identical PNGs in the
first control and candidate. Directional input and Back ran through the
existing game flow.

[Control 150cc](../../build-psp/menu-glyph-runs/control-225.png) ·
[Candidate 150cc](../../build-psp/menu-glyph-runs/candidate-225.png) ·
[Candidate Back destination](../../build-psp/menu-glyph-runs/candidate-405.png)

The runnable QA package is
`build-psp/menu-glyph-runs/candidate/EBOOT.PBP`. SHA-256 values for the
EBOOT, map and banks are respectively
`e5d84d25d45aee0433b569ff978e93aa01da143127f318c8b98f4636b36cabd7`,
`383a4cb5e69401d63b207adada75ce950693656cbbad1eb5f8f6eac1e12f2dc7` and
`41dc607e641f912b2724becf2bc58074ecd42b8a95a74dff6709d71b8ae3b82b`.
Keep the three files together with the staged assets and QA markers.
The linked benchmark ELF contains no `ScenePhaseTimer` or
`RecordScenePhase` symbol.

```sh
export MENU_GLYPH_RUNS_DIR=build-psp/menu-glyph-runs-repro
sh build-psp/menu-glyph-runs/build.sh
sh build-psp/menu-glyph-runs/replay.sh
python3 projects/psp/report-menu-fps.py \
    "$MENU_GLYPH_RUNS_DIR/candidate.log" --start 105 --end 150 --phases
python3 projects/psp/report-menu-fps.py \
    "$MENU_GLYPH_RUNS_DIR/candidate.log" --start 150 --end 345 --phases
```


| Full-render workload | Control FPS, first / repeat | Prepared-run FPS, first / repeat | Mean wall time, control → candidate | FPS change |
|---|---:|---:|---:|---:|
| Idle, 45 presentations | 3.155 / 3.147 | 3.450 / 3.453 | 317.3 → 289.7 ms | +9.5% |
| Navigation, 195 presentations | 3.121 / 3.121 | 3.445 / 3.430 | 320.4 → 290.9 ms | +10.1% |

The scene scope fell by approximately 31 ms per presentation. The
overlapping native draw timer fell by about 6 ms. The speedup leaves
about 131 ms/presentation to reach 2× on navigation. Held input, class
re-entry, race handoff and physical PSP operation remain unverified in
the candidate. All four logs reached presentation 405. The original
replay shell printed a trailing error after the final capture because
its source was edited in place to parameterize future output folders.
The current replay script passes a shell syntax check.

### Renderer call-site profile

A separate fixed-page diagnostic timed every call in `8059F508` with
glyph-run batching disabled. Over settled GX frames 204–268,
`RendererMenu::DrawModels` (`8059ED68`) took **58.82 ms per frame**.
The two `80565DA0` calls took **2.13 ms** and **2.14 ms**. Their
cumulative child timers are inclusive and already covered by those
totals. The measured model-rendering scope accounts for most of the
65 ms renderer remainder from the earlier exclusive profile. The data
supports investigating what DrawModels submits or prepares on Select
Class before attempting to share the two smaller passes. The call-site
profile does not establish that any DrawModels work can already be
removed safely.

[Call-site log](../../build-psp/menu-glyph-runs/details.log) ·
[Diagnostic build and replay](../../build-psp/menu-glyph-runs/profile-details.sh)

## Expert follow-up on Allegrex runtime overhead

The [follow-up report](EXPERT_FOLLOW_UP.md) records the matched TLS and clock
experiments, display wait and renderer probes, independent startup diagnostics,
and the [raw timing windows](menu-expert-benchmarks.csv). The prepared-glyph
package above is the starting point for these experiments.
