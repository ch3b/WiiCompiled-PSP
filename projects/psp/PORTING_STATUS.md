# PSP port status

## Goal

Run the original translated Wii Mario Kart on PSP: one licence, direct Grand Prix flow, character/vehicle selection, Luigi Circuit, and a race against AI. Preserve gameplay and optimize low-impact menus/assets. Audio is deferred. Do not run GitHub Actions.

## Luna handoff: shortest path to 15 FPS

**Start here.** `build-psp/psp-stream-cursor-qa` passes the old frame-611 stall in PPSSPP. The AX stream callback had a 14-block ring but asked for block 786,432 after dividing sample `0xc0000060` by 4,096. `guard-stream-cursor.py` discards unreachable positions and keeps the valid path intact. The replay reached frame 652 and ran kart physics, course collision and AI code, but captures show only broken intro text followed by a dark course. The new `build-psp/psp-race-gx-qa` replay traces rendered color/depth and copy/clear events and logs the raw AX cursor for the underlying address issue. Log: `build/psp-upstream/race-gx-qa.log`. The physical PSP and a controllable visible race are still outstanding.

**Time budget.** 15 FPS means at most 1.00 s per 15 fresh frames. These are default-clock PPSSPP samples from `build/psp-upstream/menu-lean-qa.log`. Scope timings are inclusive and overlap. Use them to choose the work, then verify at the PSP-2000's normal game clock.

| Frames ending at | Wall time | Scene draw | Layout routine `0x80078EF0` | Native GX submission | Bank loads |
|---|---:|---:|---:|---:|---:|
| 120 | 6.26 s | 5.20 s | 2.68 s | 0.49 s | 0 |
| 195 | 11.33 s | 10.30 s | 7.73 s | 0.49 s | 0 |
| 345 | 5.71 s | 4.69 s | 2.79 s | 0.40 s | 0 |
| 435 | 13.78 s | 11.63 s | 10.95 s | 0.99 s | 180 / 0.91 s |

**Work in this order.**

1. **Layout and scene CPU.** Current sample: 512 calls to `Pane::CalculateMtx` (`0x80078EF0`) take about 1.15 s inclusive, but their 512 matrix concats consume only about 33 ms total. The matrix cache is not worthwhile. Time the indirect layout draw call (`0x8007918C`) and exclusive remainder next. If scalar layout calculations/helper calls dominate, implement only that routine as a native PSP fast path under a QA marker; retain original fallback and compare pane state/output, rendered pages, text/highlight, select and Back. Do not change animation, visibility or input semantics to gain speed. This is the largest measured opportunity.
2. **Rest of scene draw and page update.** Measure time outside layout, GX submission and bank loads, plus separately timed `section_update` and native vertex preparation. Follow the highest exclusive timer. Move repeated menu-only computation out of per-frame loops, reuse results across unchanged inputs, and keep update/input ticks at their original semantics. Prioritize the slowest measured page once the common layout path improves. Existing exclusions for cosmetic animation and 3D character preview define the scope for visual cuts.
3. **Native GX, decode and state traffic.** At late windows GX submission alone approaches the whole 1 s budget. Profile vertex preparation, texture decode and upload, state publication and actual waits separately. Start with repeated atlas misses and redundant state writes. Reuse decoded textures or batch compatible adjacent quads only where order, scissor, blend and sampling stay equivalent. Keep the cache bounded and release it at race load. Avoid a general texture resolution cut while these avoidable costs remain.
4. **Banks, frame pacing and memory.** Lean translation already eliminates bank loads on several settled pages. Keep 32 slots for menu timing. Revisit bank placement only where measured late-page misses remain, and track storage reads, relocation time and largest free block. For race allocation pressure, check pinned banks and split costly groups if the lean build still fails. Treat retrace, deferred callbacks, display copy and scanout separately; keep cadence unless a trace proves redundant work. The 333 MHz experiment produced brief gains and increased bank work, so use normal clock for acceptance.

**Regression gate for every candidate.** Keep the full matched EBOOT, map and banks, same staged assets and starting save, and one PPSSPP instance. Use `qa-auto-confirm`, `qa-auto-course-confirm` and the same `qa-profile-layout` setting for both sides. Leave `qa-fast-menu` and `qa-clock-333` absent. Compare steady windows on every page and time page transitions separately. Count fresh presentations from `[display timing] shown=`, and record worst frame time or stalls. Include a manual run that changes class, character, kart and cup selection, backs out, and re-enters. Compare screenshots, selection highlight, text, and accept/back behavior. Run the host GX and arithmetic checks for renderer or float changes. Retain the previous matched package for rollback.

**Race gate.** Reach the Luigi Circuit archive, starting grid and actual driving against AI, then finish a race and return to the menu. Compare peak memory, largest free block, load failures and controls. Check the same release candidate on the PSP-2000 before claiming hardware FPS or offering it as a verified playable package. The older gradient build passed its old corrupt scheduler read and then failed allocating bank 164; the live lean replay passed both 512-byte gradient allocations and is still loading race code.

## Earlier Luna handover — native PSP menu performance, November 30

**Acceptance.** Keep the original translated game in charge of licence, engine class, driver, kart, drift and cup selection. Preserve manual X confirmation and Back. Deliver at least 15 newly presented game frames per second while navigating each settled menu (67 ms per frame), and time synchronous page/course loads separately. Retain the larger port goal of driving Luigi Circuit against AI. Audio is deferred. The physical PSP startup investigation has its own diagnostic build.

**Latest performance/cache experiment — Nov 30.** The lean 7.24 MB PRX used 10.5–14.3 seconds of code-bank work per 15 presented frames. The 521-routine resident set (1.125 MB text; PRX 8.70 MB) cut loads further but added about 1.46 MB to the PRX and reduced PSP kernel free memory by about 0.45 MB; do not make it the default. A profile-guided 90-routine set (164,828 bytes text; PRX 7.45 MB) covered 798/864 sampled misses. Added a 1,024-slot exact-address cache to `ResidentBankMap::Resolve` (8 KB): it hit on 5,828,605 of 5,969,951 lookups (97.6%) in a 15-frame sample and reduced relocation from 7.40 s to 4.04 s and total code-bank work from 9.90 s to 6.53 s. Later menu windows measured 3.9–5.7 s of code-bank work per 15 frames; displayed cadence remains roughly 1–2 FPS, below the 15 FPS target. The cache addition is small and the 90-routine set is a much lighter speed/memory trade than the 521-routine set. Candidate `build-psp/psp-menu-hot90-stage-qa/`: EBOOT `31c5452298314ac4328134a9264b7a94918be89f7ee35064e8ddc3d0b2d25ca0`, map `db38e6e443e7005de9abeecffa57cc49f73ed43b1ac83db327c693be2bc3e99f`, banks `e1226d4895da2f3e571141d41af9c0de143f1c7145221888c5da89bca54e2dcb`. PPSSPP with QA automation reached deferred menu page 0x6e (cup selection) through presented frame 375 with no fatal allocation or null-dispatch error. QA intentionally stops before page 0x6f/course launch; course and race remain unverified on this build. `free_mem` is PSP kernel-partition availability, not total game heap or physical-device evidence. Measurements: `build/psp-upstream/{menu-lean-profile-qa,menu-hot90-perf-qa,reloc-cache-qa}.log`.

**Cache budget A/B — Nov 30.** The bank cache is RAM for reusable translated PPC code, not swap; it neither extends memory nor spills data to storage. Added a QA-only allocated-byte counter because `free_mem` reports the PSP kernel partition and misses code buffers allocated from the user heap. On matched menu runs, 32 preferred slots held about 6.5–6.6 MiB; 24 slots held about 4.7–4.9 MiB, saving roughly 1.7 MiB (about 26%). The 24-slot run took about 5.6–7.7 seconds of bank work per 15 presented frames versus 3.9–6.5 seconds at 32, and a page transition peaked at 15.7 seconds. Twenty slots were slower still without a material memory improvement over 24. Keep 32 as the performance default for now; retain the 20/24 QA markers for memory-pressure comparisons. The candidate `build-psp/psp-menu-hot90-bank24-qa/` reached deferred page 0x6e (cup selection) at shown=420 with no fatal allocation or null dispatch, but QA stops before launching the course. EBOOT `c4c5e19c44852073a1d332b5e639e6709e63c00aa21bab68c32325f57c40e40b`, map `2fb15403f89a1696a572cd93889a8eec0a134c60b74def96c424098e5a0fc0d7`, banks `29deb870a62c096a38e893e273c346bf90c4e74a843df0f5f7d0a7241450d779`. Logs: `build/psp-upstream/cache-usage-{20,24-full,32-fixed}.log`.

The timed `func_80078EF0` layout/update path accumulated 12.6 seconds over 8,032 calls in the QA replay (one 20.9 ms maximum); it is not the main source of the multi-second menu intervals. Bank read/relocation work remains dominant. The slot A/B and layout measurements are PPSSPP QA results, not physical PSP performance.

**Next work.** Preserve the 32-slot menu default and profile/optimize the bank load and relocation path without increasing the resident PRX. Keep the 24-slot setting available for a low-memory experiment, but do not promote it while it slows page transitions and the 15 FPS target remains unmet. Extend QA confirmation through course launch, then diagnose the existing course-start null virtual target at guest LR `0x80555cbc`; verify the grid and driving before calling Luigi Circuit playable. Keep the 90-routine set and lookup cache under QA until the full selection-to-race route passes.

**Reproduce.** On the Mac, run `build-psp/psp-menu-interactive/Play in PPSSPP.command` for manual control. The folder references local Wii data. For repeatable timing use the identical executable/map/banks in `build-psp/psp-native-menu-qa`, with the interpreter (`-i`), `qa-wide-bank-cache`, `qa-auto-confirm` and `qa-profile-menu`. Keep `qa-fast-menu` absent: it displays one frame in twelve. Test elapsed wall time to the same visible page and to the actual `stderr: Race/Course/beginner_course.szs` load; the optional file probe at boot is unrelated. Record actual presentation cadence from successive PPSSPP wall timestamps on `[display timing] shown=` lines (15 successful colour submissions per interval). For settled-page figures, discard the first interval after boot and intervals crossing a load or fade. Keep save, artwork and emulator settings fixed for each comparison. IR JIT stalled on VIWaitForRetrace at frame zero in this pass; ordinary ARM JIT reached engine class but gave no clear speed advantage.

**Measured changes.** At the first sampled frame 150, the old full-render interpreter run reached that point in 162 s with 5,631 cumulative reloads at the last bank report. The native-menu build took 71 s with 1,279. This is a combined change, and benchmark runs shared the Mac with other diagnostics. In equivalent 15-frame licence windows (shown=15 to 30), intermediate build `menu-resident-qa.log` took 21.64 s and `native-menu-qa.log` took 15.72 s (0.95 visible FPS). Wii display-copy time fell from 3.29 s to 0.003 s per 15 frames. Scanout dropped from 0.51 s to 0.084 s. Texture decoding still took 1.50 s, GPU finish waits only 0.033 s. The remaining gap to 15 FPS is substantial.

**Where to look first.** On the full-render route the licence page is 0x65, class 0x6a, driver 0x6b, kart 0x6c, drift 0x6d and cup 0x6e. The current class screenshot is `build/psp-upstream/native-menu-class.png`. In the 15-frame licence window ending at shown=30 the CPU decoded 492 textures. Test a repeated atlas before removing any more artwork. Menu drawing still samples the translated function at 0x80078ef0 in recursive calls through 0x800791a4. A periodic last-dispatch sample can be stale, so time this routine including and excluding its children before optimizing it. Avoid counting recursively nested time twice.

**What is native today.** Translated routines already compile into PSP machine code. The scene and input still run the game's original logic. The licence and Grand Prix screens now hand their PSP RGB render target directly to VI for progressive display with ordinary gamma and filtering disabled. This path treats the menu XFB as display-only and bypasses writing the Wii-format copy to guest RAM. Audit any future screenshot, effects or raw XFB reader before extending it. Cropped source scaling is preserved. Race, field and filtered copies retain the Wii-format path; the renderer now honours `disable_copy_filter`. Check `psp_gx_target.cpp`, `psp_framebuffer.cpp` and `hle/vi.cpp` under `runtime/src/platform/psp`. Menu loads show short messages on the PSP display. Confirm, back and page transitions remain game-owned.

**Start the refactor here.** A settled driver-page sample took 41.41 wall seconds for 15 submitted frames (0.36 FPS, shown=180 to 195). The latest bank counters increased by about 3.80 s of load time over that interval (reported only every 128 loads). Texture decoding took 1.20 s, timing polls 0.64 s, scanout 0.084 s and display copy under 1 ms. These costs alone cannot explain 41 s. Start by isolating time in the original page update and draw. For a narrow experiment, `func_80078EF0` has five static call sites to `func_80199D64`; the latter loads two 3×4 float matrices through r3/r4, operates on paired singles and writes through r5. Confirm the affine multiply and measure actual inclusive time/call count. If hot, implement an alias-safe PSP single-precision matrix routine for supported GQR0 and inputs, preserving byte order, register calling contract and original fallback. Compare identity, translation, nonuniform scale/rotation and in-place output against the translated implementation. Compare screenshots and CPU time before generalizing. The actual MIPS image contains 13 paired-load fast-helper call sites in the matrix routine and an alternative generic branch; the layout routine contains 30 Read32 and 11 software float-to-double extension call sites. These are static site counts, not runtime timings. Use the recorded guest pointers with checked memory mapping and preserve in-place operand aliases. A recursive pane stack alone cannot identify a dominant child.

**Other work, guided by that profile.**

1. **Reduce storage reads on the live menu path.** `[menu misses]` in `build/psp-upstream/{menu-profile,menu-resident-qa,native-menu-qa}.log` samples failed code-cache lookups in two out of every 16 frames. Resolve linked addresses with `psp-nm -n -S build-psp/bank-layout/wiicompiled_game.elf`. `projects/psp/menu-resident.txt` holds 179 measured routines (about 287 KiB of original text); the resident linker keeps their original bodies directly callable without a reload. The external bank file stays byte-identical. The larger preferred cache and resident list are opt-in on hardware. Measure misses *after* each promotion: promoting a caller can shift misses to its callees. Use the bank relocation graph to group frequently executed caller/callee pairs into compact banks. Start with a small bounded group. Preserve cross-bank boundaries for native overrides and keep pinned return addresses valid across fiber switches. Run through course allocation and measure memory before raising the permanent code budget. Use `MKW_PSP_MENU_RESIDENT_LIST=/dev/null` for a no-promotion control.
2. **Avoid decoding the same artwork on every rebind.** `psp_gx_texture_binding.cpp::RefreshTexture` owns one decoded scratch buffer; profile source address, format, dimensions, decode time and rebind count on class/driver/cup. If the same font atlas or panel dominates, cache that decoded surface with a hard byte cap, maintain texture/palette invalidation and release it under memory pressure or scene change. Preserve glyph quality. This pass already limits range invalidation to overlapping active data and skips unused texels when sampling reduced textures. Run `projects/psp/tests/gx_texture.cpp` after changing invalidation. Measure again before changing GPU submission.
3. **Time the remaining translated work before moving more code.** The display timing counters measure GPU finish, decode, copy, scanout and deferred timing polls. Bank load time is a separate cumulative counter; callbacks may themselves reload banks, so avoid adding overlapping timers. Time the outer page update and scene draw separately. Record per-page time to first visible frame and first accepted input. If original transition waits dominate, shorten only the verified presentation delays, preserving page construction, selection callbacks, Back and input release. If layout or matrix evaluation dominates, port the specific measured routine to native PSP math and compare against the original on recorded inputs. Keep the original game running through every screen.
4. **Verify the complete route.** Use the full-render fixture and check licence, class, character, kart, drift, cup, course load. For the manual test also change a selection and back out. Compare per-page steady FPS and worst frame time separately from course loading. A successful archive load does not establish grid or driving. Do not replace the physical startup diagnostic or report hardware FPS until the PSP-2000 runs the candidate.

**Build identity.** Working directory is this upstream PSP worktree. Current manual/replay SHA-256: EBOOT `9ac50d27680e445866d43fbc714c03319a837102f8286aa1eb94165070de35b5`, map `b6a42964c350384c5c924e6cb914fa66a621f7eb6f837da021a9c1218988aff6`, banks `55bb4b55347e485a5dd64cde332c76fb12acdacc0d1a1fb91aee03979244eadc`. Runtime logs, page captures and `native-menu-stages.txt` are in `build/psp-upstream`. Build with `MKW_PSP_BOOT_TRACE=1` for both service and resident link scripts. The existing bank layout is sufficient for this pass. Earlier notes below are historical.

## Current verified state

- Regression check, Nov 30: `build-psp/psp-matrix-qa` was launched in PPSSPP with its trace log at `build/psp-upstream/menu-course-navigation-regression.log`. The bank builder had silently ignored `--max-bank-bytes`; fixing that in `projects/psp/build-code-banks.sh` capped banks at `0x38000` (192 banks, largest 229,324 bytes). The earlier 372,040-byte bank 66 could not fit the largest 245,760-byte free block and caused PPSSPP to exit. With the fix, manual input reached the rendered 50cc class, character, vehicle, drift, and cup pages. Cup page `0x6e` now visibly shows Mushroom Cup with Luigi Circuit first. The vehicle and cup tiles show checkerboard/question-mark artwork; verify those assets/rendering separately. This run has not entered the race.
- On the way, a 3 MiB `ExpHeapAlloc` request from caller `0x80529b1c` failed on heap `0x81405a3c`; subsequent `class_top.thp` and `cup_select.thp` reads had null destinations. This was not fatal in the observed run: class, driver, kart, drift, and cup pages rendered and accepted input. Treat it as a separate menu-animation allocation issue, not evidence that the bank-cap fix regressed gameplay. Recheck the exact source call and whether these THPs are required before changing allocator ownership.
- A capped banked PPSSPP run passed licence/class/character/vehicle/drift/cup flow, showed Luigi Circuit, loaded `Race/Course/beginner_course.szs`, kart archives, race heaps, and model animation allocations. It did **not** reach the starting grid.
- The last stopping signature was a null virtual target (`Guest target=00000000`) at guest caller LR `0x80555cbc`. The call reads vtable slot `+0x20` from an object around `0x90a90724`. Need inspect object construction/type and fix the source of the null method; do not mask the dispatch failure.
- Latest diagnostic EBOOT was rebuilt with trace hooks at `build-psp/psp-test/EBOOT.PBP`; its PPSSPP interpreter run reaches GP course loading, then crashes before the grid at `LR=0x80555cbc` because the animation object's vtable is zero. Vtable slot data itself is present at `0x808b4458`; newly added diagnostics are intended to log the object/list constructor state next. Recorded crash `build-psp/psp-test/wiicompiled-crash.log`.
- Physical PSP reported `80020001`. Sol checked the complete physical folder: no symlinks, extracted DATA and NAND setting.txt present. The symlinks previously reported were in `build-psp/psp-test` only. Keep the existing WiiCompiled/Config.toml layout. A portable.txt marker would redirect the config to UserData.
- Sol ran the exact non-trace physical EBOOT in PPSSPP interpreter. It reached module entry and loaded StaticR.rel. The exact package has yet to be verified at course selection. Log: `build/psp-upstream/physical-exact-ppsspp.log`.
- PPSSPP logged “Trying to relocate non-loaded section (null)” before starting the module. The current resident ELF has a .rel.dyn containing only 23 R_MIPS_NONE entries. Check the exact physical payload for the same section. This is a hardware loader lead, not a confirmed cause of 80020001.

- Hardware retry candidate: `build-psp/psp-physical-reloc-fix/WiiCompiledPSP`. Cloned complete bundle with matched map/banks. Verified original DATA.PSP had an orphan .rel.dyn made entirely of zero (R_MIPS_NONE) entries. Reclassified just that section as non-allocated data, preserving offsets and loadable bytes. PPSSPP interpreter boots the revised PBP and loads StaticR; the old relocation warning is absent. Course selection on this exact candidate and real PSP startup remain unverified. SHA-256 of EBOOT.PBP: `d9e5b51a2a3aae34a93d679d12e6589c610b8c250083071c144763889fbdf935`. Log: `build/psp-upstream/physical-reloc-fix.log`. If hardware confirms, implement guarded removal before psp-prxgen in the normal build. If hardware returns 80020001 again, compare behavior with previously working homebrew under the same firmware and verify copied EBOOT hash.

- Luigi Circuit diagnosis: original instructions at 0x8055de78 and 0x8055ded4 request 68/60 bytes from the model heap. Prior PPSSPP logs show 0x8055ded8 in the stack of failed allocations on race MEM1 heap 0x813ff2dc. The caller stores that null at director+0x28 and invokes LinkAnimationByName with it (r28=0 at crash). The list then writes through a low address with a zero node offset. Added a size/site-gated retry for those allocations in the existing model reserve, and corrected the diagnostic to read live r28. Trace build linked successfully. Re-run log: `build/psp-upstream/luigi-sol-overflow.log`. Verify fallback succeeds, grid renders, and controls/AI move before calling it playable.
- Future PSP deliveries should be merge folders containing only changed files. Keep resident EBOOT/map paired and include banks only when their content changes. Keep the 2.6 GiB bundle as a full-install fallback.

- New PPSSPP result: the revised allocator build loaded Luigi Circuit and advanced beyond the animation-controller failure. It stopped during later race setup before the grid at a different null dispatch: `LR=805561d8, CTR=00000000`. Current crash report: `build-psp/psp-test/wiicompiled-crash.log`. Trace this caller’s object producer next.
- User reported physical PSP powered off with the relocation candidate. Hardware launch remains unresolved. Check for boot/crash logs from the card and use a small changed-files package with persistent early boot checkpoints for a future retry.

## PSP constraints and performance

- PSP-2000 memory is tight; PSP guest-memory allocation is 24 MiB in the current profile, with Wii MEM2 reduced to 6 MiB. No swap.
- Bank cap `0x38000` produces 192 banks, largest 229,324 bytes. At race setup the previous trace recorded about 31k bank loads / 30k reloads with frame count stuck at 588, so runtime performance still needs major work.
- Audio remains disabled/deferred. Menu reductions: bypass intro/mode selection, one licence, skip non-gameplay menu assets/animations where already hooked. Preserve race rendering, collision, AI, and controls.

## Latest changes

- Cache profiling on Nov 30 found bank 158 as the top late course-setup bank: 435 loads by the 6,272-load report at frame 588. Added `projects/psp/race-resident-158.txt` (273 routines, 228,668 bytes) and `MKW_PSP_RACE_RESIDENT_LIST` support in `link-resident-game.sh` to keep that code resident for a controlled QA build. Its PRX grew by about 0.3 MiB, while `StaticR.banks` stayed byte-identical. Candidate: `build-psp/psp-race-bank158-qa/`; current EBOOT SHA-256 `6062525ac622d12258d194d10b32d2e488a2ea2020a9ed57ad11cd4f8f5f3f65`, map `91b0dc9c59852093a548e00e55155838390d78054584f215c09b3a766158cf26`, banks `d13a881be51bbab2aca27f1c0eda07472e69d37cb197f15c9c455585a00218a3`. PPSSPP boot and progression through engine class page 0x6b passed; bank 158 has not been loaded through 768 misses. This verifies startup/menu behavior so far, not race performance or physical PSP safety.
- Bank-load trace reports the eight most frequently loaded banks every 128 misses. At frame 280, page 0x6b, banks 189/184/39/123 were the most frequent (26/21/19/19 of 768 misses); 640 were reloads. That early-menu miss rate shows bank 158 residency alone will not establish a meaningful FPS gain. Use later matched-stage histogram data before promoting more sections. Active PPSSPP log: `build/psp-upstream/race-bank158-topbanks.log`.
- Added `--max-bank-bytes` to `projects/psp/layout-code-banks.py` / capped bank build path to avoid PSP contiguous-allocation failures.
- Registered menu startup hooks and split REL at `0x8062c3a4` to avoid same-bank calls bypassing overrides.
- Added race model allocation fallback to scene-owned MEM2 for the 20-byte allocation caller whose MEM1 heap was exhausted.
- Built trace EBOOT with detailed animation object/list diagnostics; build completed successfully.
- Confirmed the complete physical folder already uses real files. Keep it distinct from the diagnostic fixture, which uses Mac-only symlinks.

## Next actions

1. Let the bank-158 candidate reach the same furthest stage as the baseline; compare stage time and reloads, and verify the known null-dispatch blocker still reports accurately. Do not widen physical defaults yet. Use the new top-eight histogram to select the next small, high-value resident group.
2. Verify the exact non-trace bundle in PPSSPP through cold boot and manual Luigi Circuit selection. Freeze EBOOT/map/banks together and record their hashes. Preserve the complete folder and existing NAND. If known homebrew still boots under the same firmware, compare its PRX metadata to the rejected build. Isolate the relocation warning only after confirming all .rel.dyn entries are R_MIPS_NONE. Recheck emulator behavior and physical safety before another PSP attempt.
3. Run the newest trace EBOOT separately and capture the animation list at LR 0x80555cbc. The saved r28 at SP+192 is the caller’s register, not reliably the current function’s this. Prefer instrumenting List_Append at entry and after writes for the specific caller to verify list node offset and whether it overwrites the vptr. Fix the producer only once observed.
4. Verify Luigi Circuit reaches the grid and can be driven against AI. Then measure frame time, bank reloads, and memory on PSP before targeting the largest cost. Audio stays deferred.
5. Escalate to Sol if the same blocker remains after three evidence-driven attempts or if hardware and interpreter results disagree without an isolated reason. Include exact hashes, last stage, error, and what each attempt ruled out.

## Key files

- Build: `projects/psp/build-startup-services.sh`, `projects/psp/build-code-banks.sh`, `projects/psp/link-resident-game.sh`
- Runtime: `runtime/src/platform/psp/psp_game_boot.cpp`, `runtime/src/platform/psp/psp_code_banks.cpp`, `runtime/src/platform/psp/psp_runtime_diagnostics.cpp`
- Current logs: `build/psp-upstream/gp-race-holder.log`, `gp-null-vtable.log`, `gp-null-vtable2.log`, `physical-build-services.log`, `physical-build-link.log`

## Model reserve follow-up

The call returning to 0x805561d8 uses the result of the animation factory called at 0x80556040. In the preceding run, the model allocator returned zero on a 2,912-byte request after a same-size request succeeded in the model reserve. Changed the race model allocation fallback to try the race's MEM2 heap if the model reserve cannot serve the request. The build linked and the PPSSPP run is in progress with log `build/psp-upstream/luigi-model-reserve.log`. Poll this run before relaunching. On the Grand Prix OK dialog, use Cross (Z) if it stays open. Verify race start and control response separately from asset loads.

Early boot and exception checkpoints now write wiicompiled-boot.log in normal builds as well. The periodic tracing thread remains debug-only. The PSP boot translation unit compiled with tracing disabled. This gives the next hardware build a way to distinguish failures that happen before main from failures during initialization, if the card records the log.

Non-trace boot-checkpoint candidate built and staged privately at `build-psp/psp-boot-checkpoints-candidate/WiiCompiledPSP` (~6.9 MiB, EBOOT plus matching map, banks byte-identical to the last folder). PPSSPP booted those exact files, persisted all nine early phases through “running Wii startup”, and loaded StaticR. Hardware and race behavior remain unverified. The separate trace run with the race allocation retry continues.

November 30 hardware log (EBOOT hash d7345d4130acd238beaa57ab50493f9ef4a171690e6fda1db395f8b7adc0e17c) reaches “running Wii startup” on the physical PSP. Native application entry and initial guest memory/code cache setup are verified on hardware for that build. The new two-file diagnostic update at `build-psp/psp-bank-checkpoints-update/WiiCompiledPSP` records before and after the first eight bank loads. Exact merged files booted in PPSSPP and wrote all eight checkpoint pairs. Hardware retry pending.

Physical PSP log for EBOOT f522d420c5fecc961e01b48cf615375d56197609b02e42c8e62d98e506623e55 confirms the first eight bank loads returned. That was the old logging limit, so the shutdown is not localized to bank 180. New merge candidate logs first 32 loads, then powers of two up to 4096, and game module staging boundaries. Candidate: `build-psp/psp-rel-checkpoints-update/WiiCompiledPSP`.

PPSSPP model-reserve run passed the 0x805561d8 null dispatch: the 2,912 byte allocation succeeds in race MEM2. It later exits with AccessViolation in Object::LoadAnimations (active 0x8082072c, LR 0x80820c84), before the grid. After the IsLodDisabled virtual call, the original code reads object+8, then director+0x28, and asks GetAnmHolderByType for a holder. Inspect the actual fault address and these fields before changing ownership or animation behavior.

Recovered exact Object::LoadAnimations fault: unmapped 4-byte access at 0x188310aa. Added a crash-time snapshot at LR 0x80820c84 of the object → director → transformator → animation-holder chain. No gameplay behavior changed. Trace rebuild session 64786; logs `luigi-holder-services.log` and `luigi-holder-link.log` under `build/psp-upstream`. The Memory Stick still has the eight-bank checkpoint log as of this check.

The existing split PPSSPP hex dump already establishes object+8 = 0x90ace7f8 at the final access violation (object 0x90ace69c). The director pointer is in guest MEM2. The new replay should distinguish a bad director field from a bad holder table or vtable. Current replay PID 8528, log `build/psp-upstream/luigi-holder-trial.log`; reuse it instead of restarting. Memory Stick was unmounted at last check.

Earlier in the same emulator race load, the decoded log shows repeated invalid reads at 0x73737e73 in OS::LockMutex and OS::UnlockMutex, with heap/lock objects near 0x90b30000 and 0x901129d4. These are separate from the terminal 0x188310aa animation read. Preserve this evidence when checking whether an allocator or memory lifetime issue precedes the terminal failure.

Hardware extended log matches EBOOT SHA-256 85371b5503353a9f392822cb335a0925424789dfe236095cd06893f692d632dd and ends after completed load 32 (bank 188). PPSSPP reached checkpoint 64 on the same EBOOT. The unlogged interval 33–63 prevents pinning the fault to bank 188. Next diagnostic logs every bank miss through load 64, with the marker moved before destination allocation. Non-trace rebuild session 93972. Emulator animation-holder replay remains active separately.

Hardware sampler log now reaches completed bank load 45, bank 143, linked entry 0x0186c370 = guest 0x800aef80 (nw4r::ut::List_Append, resolved against the bank layout ELF). Last timed sample was guest 0x80009194, LR 0x800092d0, frame 0. The same checkpoint was passed in PPSSPP. No crash log on the card. This proves bank read and relocation returned; it does not prove the entry ran or returned. Next hardware instrumentation should bracket this specific native bank invocation and capture its guest arguments.

Holder replay confirmed `Object animation kind=4 object=90acb93c director=90acba98(1) transformator=00000000(1)`. This is a valid director with a missing controller, not an unmapped director. Extended the 60/68-byte controller allocation fallback to try both the model reserve and race MEM2, retaining the original allocation arguments for each attempt. Diagnostic build session 11512 logs site, heap, and result for controller retries. Re-run to verify this exact call passes and race reaches grid. Await new card log from the call-window diagnostic separately.

Hardware call-window log proves List_Append returns repeatedly. Last completed linked entry 0x014d7130 maps to guest 0x80008e80, called from EGG::ProcessMeter constructor at 0x80238a74. Original DOL then restores registers and returns to 0x800092d0, stores the meter at boot object +0x50, then makes a virtual call through meter vtable +0x44 (return LR 0x800092e8). Those are the next boundaries to inspect. Controller retry trace build linked and replay is `build/psp-upstream/luigi-controller-trial.log` (session 9548).

First-frame trace hardware merge copied and byte-verified on card, backed up locally in psp-card-before-first-frame.*. The build keeps sampler + bank checkpoints and adds bank failure details, first GX copy and present checkpoints, and scanout request/conversion/submission/vblank results for initial black and game buffers. PPSSPP verified black setup and first GX frame copy/present returns. Card bank file matched. Controller replay still runs separately.

Cross-check of archived physical call-window log: EGG::ProcessMeter constructor (linked 0x01f34ad0) was dispatched but its lease release was never recorded. Its child 0x80008e80 did release. Original DOL's remaining constructor instructions call _rest_gpr_18 at 0x80238a80, restore LR/SP, then return. PPSSPP records constructor release and dispatch/release of the subsequent ProcessMeter::setVisible virtual method (0x80238f14, linked 0x01f30aac, primary vtable 0x802a3ce0 + 0x44). Therefore the old physical log ends before proof of constructor return. Await the first-frame log before modifying that path. Controller replay PID 14541 remains live.

Disassembled the actual MIPS ProcessMeter constructor epilogue at linked 0x01f35440–0x01f3552c. The compiler inlines the Wii register restoration into guest stack reads before the native return. An _rest_gpr_18 call-boundary log would therefore not identify the failure. Compare the first-frame hardware log first, then instrument the constructor's guest stack read boundary if the same gap remains. No new card log available while unmounted.

QA performance baseline at late race setup: 32,896 bank loads, 32,754 reloads, 318,171 ms reported inside bank loads in the reference interpreter run. Current cache retains 12 preferred slots and uses the other 20 only when preferred slots are pinned. Added opt-in qa-wide-bank-cache marker in trace builds to use all 32 as preferred slots. Keep this marker out of PSP hardware packages. Build session 5276; compare elapsed time to course load and bank reload counts using the same interpreter/settings and save. Do not interrupt the controller replay solely for the comparison.

## Astra performance pass

- Goal for this pass: shorten the PPSSPP edit-to-race loop. Keep the real PSP profile and race behavior intact. Menu cuts already reduce drawing, but the interpreter still runs translated code and the cache repeatedly loads, relocates, and synchronizes banks.
- Reference interpreter run (`luigi-model-reserve.log`): 32,896 bank loads, 32,754 reloads, 318,171 ms reported in loads by late race setup. The controller run (`luigi-controller-trial.log`) had already recorded 17,917 reloads by menu frame 420. Treat load_ms as an internal counter and compare wall time separately.
- Use the staged trace EBOOT in `build-psp/psp-qa-wide-cache`. With qa-wide-bank-cache present it uses 32 preferred bank slots; without it the same EBOOT uses 12. Use the same interpreter, save, qa-auto-confirm, and qa-fast-menu settings in both runs. Run serially. Measure wall time to matched frame/menu page and beginner_course.szs, reload count, and memory pressure. Compare separately with qa-fast-menu off for visible menu cadence. The larger cache speedup is unmeasured.
- Inspect BankCache::Acquire in `runtime/src/platform/psp/psp_code_banks.cpp`. The 20 overflow slots normally serve pinned-bank pressure rather than extending the preferred working set. Check eviction, 16 KiB reuse slack, and relocation/file-read cost based on measurements. Do not widen hardware defaults based solely on emulator results. JIT is a separate experiment because an earlier build had a host exception in that mode.
- Current controller-fix interpreter process PID 14541 (check liveness first), `build/psp-upstream/luigi-controller-trial.log`. Preserve it until it reports the race result. Physical startup trace is a separate build and should not be used for speed comparisons.
- Deep startup trace staged in `build-psp/psp-deep-startup-update/WiiCompiledPSP`. PPSSPP confirmed the targeted ProcessMeter restore log. It covers the first 128 bank loads, up to 4,096 dispatch/lease records, and first-frame checkpoints. Copy EBOOT.PBP and StaticR.map together once the Memory Stick is mounted. Keep backups and verify copied bytes.

Deep startup trace copied to the physical Memory Stick on November 30: EBOOT.PBP and StaticR.map were both compared byte for byte after replacement, with matching existing banks. Previous pair and boot log backed up in `build-psp/psp-card-before-deep-startup.9qgqUU`. Hardware retry pending. The same build logged ProcessMeter restore and first GX copy/present in PPSSPP. Controller-fix replay reached Luigi Circuit race setup at frame 588; grid and driving have yet to be verified.

## Menu cache release pass (Nov 30)

- Bank cache clarification: it is an in-RAM cache for translated PPC code. It avoids reading/re-relocating code banks from the Memory Stick; it is not swap and does not extend available memory. The normal resident preference is 12 slots; `qa-wide-bank-cache` opts the QA build into 32 and must stay out of physical builds.
- Added `PspGx::ClearDecodedTextureCache()` and call it once when the first race archive begins loading. It unbinds stale menu texture pointers and frees both the 256 KiB bounded decoded-atlas cache and the reusable oversized-texture scratch vector. This returns heap space for the course/model allocations; race textures can still decode normally afterward. `psp_gx_texture_binding.cpp` and boot services compile, and the linked ELF contains the new entry point.
- Rebuilt the banked image, resident executable and map as a matched set. Current QA folder `build-psp/psp-race-bank158-qa/` has the matched latest hashes recorded in the newest section below. Discard earlier test results from this pass: they paired newly linked binaries/maps with stale banks and failed relocation at boot.
- Current matched interpreter replay `build/psp-upstream/texture-release-finalqa.log` booted without the relocation failure and reached menu page `0x6b` at frame 231. In steady menu windows, 15 visible submissions took about 8–12 seconds (roughly 1.3–1.9 FPS), far below the 15 FPS target. Texture cache occupied about 192–256 KiB and showed frequent hits. It has not yet reached the first race archive, so the release hook’s runtime memory reduction is not yet verified. No grid, control, AI, or playable race milestone.
- Immediate next step: continue the matched QA run through the next menu selections and race load; verify `[psp memory] released decoded menu textures before race load`, heap delta, and whether the prior frame-588 lock failure remains. Keep this trace candidate off the physical PSP until the paired files and race startup are verified.

- Added trace-only QA auto-confirm coverage for the known selection pages 0x65–0x6e to shorten the automated route; production controls are unchanged. Rebuilt services, banks, EBOOT and map together. Latest QA hashes: EBOOT `9312094c96001e3c9e1abe194b1a0aab599c4bff5020fc4e32c7e0cfe00b516f`, map `7e80400d716d9e40e0168904f026c37a99c3fd24cb378b14c7dae9c65255f9cf`, banks `f7777e9368b3ec09819d2053419818ec1b71220f59dd433f6b28d14e6102860f`. Replay `build/psp-upstream/qa-route-current.log` reaches the license flow and confirms page 0x3f; at latest check it remains on page 0x65 around frame 122. No relocation error, race-load release log, or race verification yet. CUA could not inspect/control PPSSPP because macOS reported the Mac is locked. Unlock the Mac for manual emulator input if the QA input loop does not advance on its own.

- Memory/performance follow-up: evidence showed the 12 preferred-slot cache caused about 4x as many menu-stage bank loads as the 32-slot QA run. Changed the runtime to prefer all 32 slots during menu navigation, then switch to 12 preferred slots and free every idle bank buffer when race archive loading begins. Active guest calls remain pinned. This targets faster menu navigation while restoring idle code memory at the course transition; cold PPSSPP verification is pending. Trace builds can retain the 12-slot baseline with `qa-small-bank-cache`.
- New matched QA candidate `build-psp/psp-race-bank158-memory-release-qa/` booted to the selection route and reached race archive loading at frame 588. It verified freeing the 262,144-byte decoded menu cache and 22 idle code banks totaling 3,512,552 bytes before `/Race/Common.szs`. The recurring invalid mutex thread pointer `0x73737b7b` still occurs at `OSLockMutex` (`LR=0x801983ac`), after the memory release; course/grid/control remain unverified. This candidate used the standard 12 preferred bank slots and churned to 10,752 loads / 10,612 reloads by ~02:12 log time. The older wide-cache trace had 3,712 loads by a similar frame region. That is evidence of a speed-vs-memory tradeoff; do not change physical defaults without a controlled comparison. Its EBOOT/map/banks hashes are recorded above.
- Next diagnostic build adds trace-only visibility for partial stores and bad reads/writes of `OSRunningContext` (`0x800000e4`), because the previous full-word invalid-value watch saw no event. Rebuild passed with four existing warnings and no errors; run a cold PPSSPP test through the first bad mutex read. Keep the extra memory access slow-path hooks trace-only.
- Watch-3 matched candidate hashes: EBOOT `b5336832715b4fd241fd5e5bdf39df56521f3679164464857685173773b737c1`, map `abe6fad8a82360b54c1f65cd23847bec45f4e9e8984283dfe7edb64704de6773`, banks `5188067fd2980070e5b3ae5c0e8b7c0917aed3cdd0e446487d00c8c049eb78a8`. Cold PPSSPP interpreter run `build/psp-upstream/running-context-watch3.log` boots; it has started the menu path. Initial trace heap sample used 43,723,304 bytes with 628,952 free. Await bad-pointer read/store evidence; this is instrumentation-only and not a physical PSP build.
- Dispatch hot-path pass: `Banks::FindBank` now returns repeated accesses via a last-bank fast path, and `BankCache::Acquire` uses a bank-to-slot map for O(1) cache hits instead of scanning all 32 slots. The scan remains only on misses. Build passed (same four existing warnings, no errors). Candidate `build-psp/psp-bank-lookup-profile-qa/`, EBOOT `762dc5738cb50df7f07d97aefab8e55323912ad9b83f937a36d7846f1f20f4bb`, map `0234713a6348d042a578d4ecfc497080f387fea3842bcf9db715d006b64cb88f`, banks `5188067fd2980070e5b3ae5c0e8b7c0917aed3cdd0e446487d00c8c049eb78a`. PPSSPP interpreter run `build/psp-upstream/bank-lookup-profile-qa.log` cold-boots and reaches page 0x5e by frame 144 in 40 s. Menu-miss profiling marker is enabled; wait for an equivalent later menu window and the existing race/mutex boundary before judging improvement.

## Resource and matrix profiling follow-up (Nov 30)

- User priority: reduce PSP RAM and unnecessary loads without degrading racing. Preserve one licence, Grand Prix selections, character/kart choice, Luigi Circuit, AI race; audio remains deferred.
- The menu-to-race transition already drops the decoded UI texture working set (budget capped at 256 KiB) and releases idle translated-code buffers. A matched interpreter replay verified 22 idle code banks reclaimed 3,806,128 bytes before the race archives. The 32-slot cache remains during menu navigation because a 12-slot menu run churned about 4x as many reloads; after course entry the cache prefers 12 and can grow into overflow slots only when active guest frames require them. This is RAM cache, not swap. Do not globally shrink capacity without measuring the deepest nested call set.
- Lookup pass uses a last-bank fast path plus direct bank-to-slot mapping; clean trace build passed. New QA candidate `build-psp/psp-matrix-profile-qa/` has EBOOT `6f6441b17134a2d629e6248a70a5724be1cbdff0507267a63c63fe029dca0f59`, map `6151641e2c0faff12d2eba977d8c3064c4c7b20c1d9fda8445ff9181ca60d83c`, banks `58507d80597e6755b75fc8791dbc47d8ed9807d7eab9d6376a1e75d618a49c3c`. Trace-only QA auto-confirm now includes page 0x4b; current run `build/psp-upstream/qa-route-4b.log` has advanced into the post-license GP route (page 0x6b) without the prior mutex fault so far, but has not reached course load/grid.
- Sampled PSP matrix timing in interpreter trace: the 3x4 native matrix path handles 512 calls per window, with sampled mean generally 75–81 microseconds per call (rare 100+ outliers), no fallback. This is a candidate hot path, not yet a verified PSP hardware cost. `fmaf` expands to software double helpers in this target. Do not replace fused arithmetic without accuracy and menu/race regression checks; Allegrex assembler rejected scalar `madd.s` under the PSP toolchain. Consider single-precision multiply/add only as an isolated experiment with randomized output comparisons and the original fallback available.
- Latest build used four existing warnings and no errors; `git diff --check` passed. Next: let the current automated route reach the race transition, record whether the bad mutex repeats, verify the 3.8 MB release on this exact adaptive-cache candidate, and collect matrix timing on a settled menu window. No 15 FPS, physical-PSP, grid, AI, or playable-race milestone yet.

## Cache pressure and running-context trace (Nov 30)

- Matched diagnostic run with a 20-slot race preference reached Luigi Circuit archive setup and then failed allocating translated bank 164. At failure the PSP kernel had 310,784 bytes total free, with a 229,376-byte largest block; the bank payload was 229,352 bytes. The allocator was adding 60 bytes of alignment slack before trying the kernel partition, so a payload that narrowly fit was rejected. Thirteen active banks pinned 2,791,316 bytes. The separate race-resident bank-158 list also cost about 0.46 MiB in the PRX and is omitted from the lean follow-up build.
- Changed the PSP partition fallback to request the exact payload first, accepting it only if its returned pointer is 64-byte aligned. The general `malloc` path keeps alignment padding; a padded kernel allocation remains the fallback if the exact block is not suitably aligned. Trace build passed. Candidate `build-psp/psp-exact-fit-no-race-resident-qa/` has EBOOT `6f2f457f57f93fff3fc2380e6e214b38e8e6ad9541a52b2b257699beb6535529`, map `c44d348a7e500d7d81dc68136b8a73bb6daf2b357be0c0c90c038b8a9d25e28f`, banks `ce1d4d05227d6e524bc2d0a0da309602e0449a3d3bbef4eb105ac5ce71979d05`; PPSSPP JIT replay is in progress.
- The 12-slot replay avoids the immediate allocation failure but reproduces `OSRunningContext=0x73737b7b` during mutex access. Translated writes are now compiled with trace watches; the run found invalid reads at LR `0x8023e7e8` and `0x801983ac`, without an invalid aligned or partial store. Added a trace-only 32-entry history of aligned context-pointer writes, dumped on the bad read, to distinguish an unobserved raw overwrite from an earlier valid context assignment/free. This instrumented candidate is being tested.
- Keep 32 preferred code slots for menu navigation: 20 slots showed materially more menu reloads and lower observed menu cadence. At the menu-to-race transition, texture-cache release plus idle-bank release reclaimed about 4.08 MB in the 20-slot trace. This is a working-set cache, not swap. Audio remains deferred; 15 FPS, race grid, AI, and physical PSP performance are not verified.

## Latest cup-to-race attempt (Nov 30)

- Matched candidate `build-psp/psp-menu-hot90-course-qa/`: EBOOT `07737f4dac6068b6af929e7afd215bd1bdc28904b1459f533f13683afc808764`, map `7e93ae276f03fcae227d048f2125eb6f5fbd166f02a37c571b17e3d02ede9d82`, banks `28f94dca4182213b3c0b855f91a0f0cb48f19a258a9a779f74a78b9b8eb47155`.
- QA auto-confirm advanced through cup selection into race transition (shown=480). The cache fell from roughly 6.5 MiB to 4.44 MiB as idle code buffers were released. PPSSPP then displayed black and logged repeated invalid accesses at `0x73737e73` in OS mutex lock/unlock; grid/gameplay are unverified. The optional `beginner_course_Dif.szs` probe is missing; the main course archive exists.
- Cache reduction is confirmed but not implicated as the mutex-corruption cause. Keep 32 slots through menus: 24 saved ~1.7 MiB but increased bank work and page-transition time. Race-stage idle-buffer release remains the best measured low-impact reduction.
- Added trace-only fault context logging in `os_scheduler.cpp` to capture the actual mutex pointer, running thread, PPC LR and failing address. Next: build and replay this diagnostic, then trace the corrupted lock/thread field to its writer. Do not suppress the access or reduce menu slots further without a matched performance/memory result.
- The first diagnostic relink used the 535-entry `menu-resident.txt` set, not the matched hot90 configuration (7.45 MB PRX); PPSSPP exited on a missing bank relocation target when paired with the old linked-rel data. That debug package was discarded. Source instrumentation compiled, but no new course-route result is claimed; regenerate a fully matched hot90 triplet before replay.

## Sol checkpoint: PPSSPP boot and 5 FPS pass

- PPSSPP JIT boots the matched EBOOT, map and banks in `build-psp/psp-menu-quiet549-qa` and reached 150 presented frames. Launch from the QA package with the linked REL and staged data present. Never mix the EBOOT/map/banks across links. The build with 535 resident functions reached race transition at 480 presentations, then logged allocation failures. Luigi Circuit gameplay remains unverified.
- The post-link bank pass pre-resolves 1,499,072 external jumps using resident module offsets. Runtime adds the actual module base. The first absolute-address implementation jumped to `0x00001ec0`; that error is resolved in the matched candidate.
- Keeping 32 menu slots and making 14 repeatedly missed routines resident reduced bank loads from 255 to 135 at shown=105 and 258 to 135 at shown=120. Bank time fell from roughly 1.35 s to 0.70 s per 15 frames. The quiet build reached 3.57 FPS in the early shown=30–45 interval and 2.10 FPS at shown=90–120. Draw time was 5.46 s per 15 frames at shown=105/120 and 10.43 s at shown=150. Treat draw time as inclusive. The section update took 0.72 s at shown=105/120. Do not keep shrinking the cache to chase FPS.
- Rebuild the quiet profile with `MKW_PSP_QA_AUTOCONFIRM=1 MKW_PSP_QA_PERF=1 sh projects/psp/build-startup-services.sh`, then pass `MKW_PSP_QA_PERF=1 MKW_PSP_MENU_RESIDENT_LIST=projects/psp/menu-resident.txt` to `link-resident-game.sh`. Copy all three matched code files. The route markers are `qa-auto-confirm` and `qa-auto-course-confirm`. Use `qa-profile-layout` only for a focused run. Read `scene_draw` and `section_update` in the 15-presentation wall-time windows in `build/psp-upstream/menu-quiet549-qa.log`.
- The clock A/B packages in `build-psp/psp-menu-clock-{base,clock333}-qa` share one binary. PPSSPP accepted the QA request for a 333 MHz CPU and 166 MHz bus. The clock run hit 5.32 FPS at shown=30–45 versus 3.56 at default, and 2.79 FPS at shown=90–120 versus 2.11. At shown=105/120 it loaded 240 banks per window versus 134/135 at default, and bank time rose from about 0.70 to 1.12 s. Keep the clock marker off by default. Both traces are in `build/psp-upstream/menu-clock{333,-base}-qa.log`.
- Latest QA package `build-psp/psp-menu-texture-writeback-qa` boots and reached shown=120 at default clock. Move CPU cache writeback to decoded texture creation so a cache hit only binds the existing pixels. PPSSPP cadence held at 2.09 FPS at shown=90–120 and 135 bank loads per window. Physical PSP benefit and visual equivalence remain to be checked. At shown=105/120, native GX submission including texture refresh accounted for 0.48 s of the 5.46–5.48 s inclusive scene draw. Log: `build/psp-upstream/menu-texture-writeback-qa.log`. The automated route continues in this package.
- Next: read the running replay for cup selection and the first blocking race error. For FPS, profile the translated layout/draw callers and vertex preparation outside native GX submission. Use `qa-profile-layout` only during targeted profiling. Compare matched frame windows, bank loads and menu navigation at the default clock. Preserve the 32-slot setting and game visuals.

## PSP work reduction and race gradient

- Default-clock writeback baseline reached cup selection (deferred page `0x6e`) and the race transition at shown=480. At shown=255 and 270 it loaded zero code banks, yet scene draw still took about 6 s per 15 frames. Further cache work alone cannot reach the menu target.
- The first damaged scheduler word is explained by `prelink-menu-qa.log` near the first invalid OSRunningContext read. A 512-byte gradient texture allocation returns zero (parent `0x80218ab4`, race caller `0x80236328`). Byte stores through guest alias zero write `73 73 7b 7b` at `0x000000e4`–`0x000000e7`; a 512-byte range operation follows, then the mutex reads the damaged word. The race-only gradient override now checks largest aligned allocation in the original heap, the existing scene reserve, then race MEM2 before calling the original initializer. A descriptive error stops the load if all three are exhausted.
- PSP renderer changes remove the packet encode/decode round trip for basic layout quads and bypass polygon clipping for fully visible triangles. The fallback retains multi-texture and other layout formats and triangles crossing the clip planes. Both changes reduce CPU work in the PSP executable at the default clock.
- Matched QA package `build-psp/psp-menu-direct-gradient-qa` booted. At shown=90–120 it averaged 2.14 FPS versus 2.09 for the writeback baseline, with 135 bank loads per interval in both builds. The running PPSSPP log is `build/psp-upstream/menu-direct-gradient-qa.log`; keep it running through cup and race, and look for `[psp race] gradient texture heap=` and progression beyond the old mutex fault.
- Follow-up `build-psp/psp-menu-shared-transform-qa` built successfully. It reuses transformed vertices across each quad's two triangles, reducing six transforms to four, and tightens the direct layout format guard. Replay after the current gradient run reaches its race checkpoint, then compare the same menu window. No physical PSP FPS or gameplay result yet.

## Lean PSP translation and next race blocker

- The direct-gradient replay reached race load at shown=480 and selected heap `0x80a45d18` for the 512-byte gradient. It advanced past the previous corrupt scheduler read. The next failure is native bank allocation: bank 164 needs 229,352 bytes, 14 active banks pin 2,963,004 bytes, and the largest free kernel block is 66,816 bytes. See `build/psp-upstream/menu-direct-gradient-qa.log`, at 05:48–05:49. Course render and driving remain unverified.
- Rebuilt the translated shards without the boot watch branches, keeping runtime QA counters, the same 12 MiB MEM2 and the 549-routine resident list. Separate build dirs preserve earlier artifacts. Packed banks went from 247 to 192, with total code bytes 45,820,456 to 30,866,664 and relocations 1,511,254 to 1,100,217. PRX dropped from about 8.73 to 8.22 MB. This changes both code size and bank grouping. Timed QA replay: `build/psp-upstream/menu-lean-qa.log`.
- At shown=90–120 the lean replay averaged 2.40 FPS versus 2.14 with the traced translation. Both 15-frame settled windows had zero bank loads versus 135 before. Each still spent 5.19 s in scene draw and 0.49 s in native GX. The optional layout profiler measured about 2.7 s inclusive in `func_80078EF0` per settled window (three groups of 512 calls). Investigate its translated float and matrix path while tracking nested time. PPSSPP kernel free/max was 786,432/524,288 at shown=120, compared with 99,840/66,560 before. Leave the lean run through race to test the actual pinned-bank limit.
- The layout profiler resolves its linked address during each link. Also made the PSP runtime options check fold away for unrelated static calls. The PSP assembly probe shows no instructions beyond the return for an ordinary target, while the renderer target still calls the filter. Matched `psp-menu-lean-calls-qa` built successfully with 189 banks, 29,872,432 code bytes and 1,036,110 relocations. Replay after the lean race checkpoint. Host GX clipping (including the new shared-quad regression) and texture checks passed.
- Lean replay reached the race transition at shown=480. At that checkpoint the largest kernel block was 524,288 bytes. Still awaiting the gradient and pinned-bank load checkpoints. Keep the same process running.
- Added a guarded Allegrex `mul.s` path for translated single multiplies. It accepts exact normal binary32 inputs only when their product stays normal. Remaining cases use the existing reference implementation, including NI subnormal behavior. Host `projects/psp/tests/fmuls.cpp` passed across 200,000 sampled pairs and boundary cases. The PSP assembly probe shows one hardware multiply and no software float helper on the accepted path.
- FMULS variant built successfully into `build-psp/psp-menu-fmuls-qa`. It includes the lean static-call change. Use the same layout profiler marker on the lean-calls control and FMULS build. Compare identical settled windows, layout time per call, bank load time and the final race checkpoint before judging performance.

## Race stall trace and sparse matrix follow-up

- Lean replay passed both gradient allocations and loaded additional banks (last logged bank 50). It stayed at shown=480 for over 100 seconds after its last log entry. A host process sample shows PPSSPP still advancing its frame loop and running MIPS code. This is a guest race-loading stall to investigate, with no reported fatal bank allocation or driving milestone.
- Replaced that replay with `build-psp/psp-menu-race-trace-qa` (FMULS layout, default clock). Its `qa-race-trace` marker starts a 120-sample diagnostic only at race loading, logging the active CPU context, guest LR/returns, running thread and frame. Use `build/psp-upstream/menu-race-trace-qa.log`. Do not restart it during the selection route. It reached shown=120 at 2.40 FPS across frames 90–120, the same rounded rate as the previous lean baseline.
- `build-psp/psp-menu-sparse-matrix-qa` also built. Its matrix concat skips software FMA for finite zero products with a normal accumulator. Exceptional inputs keep the original fused implementation. The host regression passed all 1,331 combinations of signed zeros, normals, subnormals, infinities and NaN. Compare after the current race trace identifies the blocking call. No device FPS result.

## Luna continuation checkpoint — measured matrix-cache A/B (Nov 30)

- The race trace completed all 120 samples. It advanced from frame 576 to 588, then spent multiple samples in translated `nw4r::lyt::MultiArcResourceAccessor::GetResource` (guest `0x800841B0`), with callers including `ControlLoader::Load` and `RecognizePad`. Earlier samples were in `ResAnmChr::GetAnmResult_RT` and race instance setup. This is evidence of slow guest course initialization/resource traversal, not a PPSSPP crash; grid and driving are still unverified. Optional `beginner_course_d.szs`/`beginner_course_Dif.szs` and `cup_select.thp` reads report missing/null destinations, but no fatal error was observed in this trace.
- Built matched `build-psp/psp-menu-matrix-cache-qa` from the FMULS layout/resident baseline. The opt-in exact-input matrix cache (`qa-cache-matrix`) is disabled during race-resource loading. At shown=120 it recorded 40,960 calls and 4,031 hits (~9.8%). Cache and no-cache replay timings were effectively the same in matching windows: 60→75 about 6.1 s, 75→90 about 8.7 s, 90→105 about 6.1 s, 105→120 about 6.2 s. Do not promote this cache as an FPS fix; it adds roughly 10 KiB and lookup overhead without a repeatable gain. The matched EBOOT/map/banks are in the QA folder; log `build/psp-upstream/matrix-cache-qa.log`.
- Added opt-in matrix and resource lookup timers to the diagnostic source. In the no-cache run, 512 matrix concats averaged 64–65 μs each in stable windows (about 33 ms total), versus about 1.15 s inclusive for 512 calls to `Pane::CalculateMtx` (`0x80078EF0`). That makes the concat itself only a small part of this hot path; further matrix/FMA/cache tuning is the wrong priority. Candidate `build-psp/psp-menu-resource-profile-qa` uses `qa-profile-matrix` and `qa-profile-resources`; its matched hashes are EBOOT `37f0db6a89bdf94b7f86472b47696b3d94dc47200d2a543fb365091514c3914a`, map `47d5b72136505de28190a247ab885f4da308a161e877b9004b89e58b455a8f35`, banks `9e507f61131bd9907340a9640361747078cee2120387bd09035ff1a22570a9b4`. The replay is underway at `build/psp-upstream/matrix-resource-profile-qa.log`.
- Current measured priority remains CPU inside scene/layout work: settled 15-frame scene-draw intervals range about 5.0–6.3 s, while native GX submission is about 0.4–0.5 s and display copy/scanout are much smaller. Bank work explains some slow transitions, but settled windows sometimes have zero bank loads. The target requires cutting each 15-frame interval to at most 1.0 s, so optimize measured inclusive/exclusive CPU work, not the matrix-cache hit count.
- Shortest safe next pass: time indirect layout draw (`0x8007918C`) and the exclusive remainder of the page's scene draw; the matrix timer already ruled out matrix concat as the main cost. If `Pane::CalculateMtx` scalar/float and memory-helper work dominates, port only that routine to native Allegrex C++ behind an opt-in marker, compare its state/output to the original on the same menu pages, and retain a fallback for unsupported pane flags. Do not approximate animation or visibility semantics. Rank costs on the same steady page, then compare matched default-clock EBOOT/map/banks plus screenshots and manual select/back behavior. For race-load delay, wait for the opt-in lookup timer; if repeated linear accessor searches dominate, add a bounded index tied to accessor attach/detach lifetime, verify pointer/type on hits and misses, and never retain raw resource pointers across archive destruction.
- Latest PPSSPP menu candidate is still at the selection route (matrix-cache log has reached shown=195). QA runs use auto-confirm; they do not verify manual input or race behavior. Physical PSP frame rate remains unmeasured. Do not report 15 FPS or playable Luigi Circuit until measured on the PSP and the race reaches grid, controls and AI.

## External review follow-up

- The linked FMULS control has 22 direct software double helper call sites in `Pane::CalculateMtx` plus eight calls to its translated multiply helper. A small opt-in experiment specializes five `lfs`/multiply sites in that function only. Normal inputs with normal products and finite signed-zero cases use Allegrex single precision. Guest register state and the original path for exceptional inputs stay intact. The host comparison passed random and edge cases. This is a probe of the larger float hypothesis, not whole-program FPR inference.
- Candidate `build-psp/psp-menu-single-qa` and control `build-psp/psp-menu-resource-profile-qa` use 189 banks, the 549-symbol resident list, and the QA selection route. Logs: `build/psp-upstream/single-menu-{control,candidate}.log`. The experiment is built by running `specialize-menu-float.py SOURCE OUTPUT` on the generated shard containing `func_80078EF0`, compiling that shard in a separate copy of the control object directory with the same `-Os` flags and original shard directory on the include path, then running the existing object and bank link scripts.
- The resident packager now reclassifies the orphan `.rel.dyn` after `psp-prxgen` only when its section metadata matches and its full payload is zero. Checking known PRX input changed exactly three section-header bytes. Repeating the operation did nothing, and a fixture with a live relocation remained byte identical. Physical PSP startup and the later power-off still require separate verification.
- Keep the rest of the review in scope: profile other float-heavy layout routines and exact conversion idioms; try proven-RAM accesses without weakening unknown-address checks; align shard build defaults and compare targeted `-O2` with `-Os`; reconsider fixed overlays only if measured bank cost warrants it; profile GE transform and native texture formats; measure heap ownership and stack headroom before tuning at the source. Keep one route and report guest time separately from emulator wall time. For the race stall at `0x800841B0`, check the archive list invariant first: the original loop terminates at its sentinel, and a sampled resource-helper argument of 8 is consistent with a null list node. Capture live list/node registers before attributing the delay to legitimate lookup cost.
- The automated PPSSPP replay took both packages through cup selection. Wall FPS (control → candidate) over matched shown-frame windows: 90–120, 2.401 → 2.400; 150–195, 1.249 → 1.256; 240–270, 2.156 → 2.159; 315–345, 2.704 → 2.720. Guest scene timing moved by less than 0.3% in those windows. Leave the five-site specialization opt-in and draw no conclusion about broader single-precision lowering. Manual input, rendering equivalence, and physical timing were not tested. The control logged an orphan relocation warning and the candidate booted without it.
- The next matched package `build-psp/psp-race-list-qa` uses the original FMULS translation, the guarded PRX packaging fix, and two QA-only probes. `qa-profile-layout` also times the nested `PSMTXRotRad` entry at `0x8019A188`. `qa-race-trace` reports the resource lookup's live list iterator, sentinel, and readable links when it samples the inner call. Note that `0x8007918C` is an interior block of `Pane::CalculateMtx` and so needs an instruction-level probe to measure directly. Do not conflate inclusive pane totals with exclusive work.
- The single-precision candidate also reached race setup at frame 588 and reproduced the control's archive lookup stall at `0x800841B0`, with the same caller stack and `r3=8`. The race list diagnostic replay follows in `build/psp-upstream/race-list-profile-qa.log`. Use the list probe to trace the invalid state back to its creator if confirmed. Neither candidate reached grid, controls, or AI.
- Rotation timing result from PPSSPP shown frames 90–120: 9,728 calls to `PSMTXRotRad` cost 266 ms total (~27 µs each), versus 5,298 ms inclusive across 3,072 measured pane calls. Rotation alone cannot close the menu gap. A matched opt-in package `build-psp/psp-pane-profile-qa` now measures `outside_children_us` and `child_dispatch_us` at the recursive dispatch site. It builds from the control translation using `specialize-menu-float.py --profile` instead of the five-site float transform. The runtime measurements are pending.
- The archive-list QA replay reproduced the frame-588 stall. Its asynchronous list fields were samples taken inside `ArcResourceAccessor::GetResourceSub`, which repurposes r30 (size output pointer) and r31 (entry number or -1). Treat those values as child registers and discard them as list evidence. The control loader requested resource type `ctrl`; its virtual call receives the accessor from control +204. The next combined QA run instruments the translated `GetResource` loop itself to check the incoming accessor's head/tail and compare the node and sentinel across the child call. This distinguishes damaged list storage from translated state clobber at the call boundary.
- Combined package `build-psp/psp-pane-archive-profile-qa` built and is running in PPSSPP. Log `build/psp-upstream/pane-archive-profile-qa.log`. This is the first package that measures pane work outside child dispatch and observes archive-list invariants directly at the translated call site. The archive logger takes a numeric phase in banked code and formats it in resident code, avoiding an ambiguous bank-to-rodata relocation seen in the first link attempt.
- The combined replay has presented 30 frames and confirmed the pane probe runs. First 3,072 pane invocations accumulated 0.954 s outside child calls and 2.695 s inside child dispatch. Child time includes descendants and overlaps between recursive calls, so this is not a frame percentage or a measure of dispatch overhead alone. Get matched settled windows and rank child targets before changing layout or traversal semantics.
- In settled shown frames 90–120, 3,072 measured pane calls accumulated 1.422 s outside child calls and 3.916 s inside child dispatch, versus 10.289 s in scene draw. At shown frames 150–195 they accumulated 5.861 s outside child calls and 16.175 s inside child dispatch, versus 31.423 s in scene draw. Nested times overlap. Even removing all measured pane-local work would leave most of the frame-time gap. Evaluate `Layout::Draw` / `Pane::Draw` and scene submission separately before further float tuning.
- Built a conservative read-path candidate `build-psp/psp-pane-fields-qa` with `specialize-menu-float.py --resolve-fields`. It groups 15 guest reads in `Pane::CalculateMtx` across the pane and draw-info objects, invalidates the borrowed mapping if a call changes its guest base register, and keeps the existing fallback for unresolvable ranges. It changes no writable access policy. Emulator timing and regression verification are pending.
- Direct archive evidence at frame 588: `RecognizePadWindow.brctr`, caller `0x805C2CD4`, accessor `0x90AE5A0C`. Both the head and tail links were zero with a count of two **before** the first child lookup. The lookup then follows the null link repeatedly. This rules out child call clobber as the immediate source. Do not force a return or substitute a resource: track construction, attach, and destruction of this accessor to identify how its links became inconsistent.
- The next QA build combines the resolved-field candidate, layout root timings and the direct archive lifecycle probe so menu comparison and race diagnosis can use one replay. The extra probes are diagnostic and the smaller field-only package remains available for an isolated A/B.
- Mapped-read replay passed the menu route. Wall FPS (FMULS control → combined candidate) was 3.682 → 3.683 at shown frames 30–45, 2.401 → 2.398 at 90–120, 1.249 → 1.242 at 150–195, 2.156 → 2.156 at 240–270, and 2.704 → 2.680 at 315–345. No meaningful gain. The candidate adds probes as well as mapped reads, so retain this as a wide regression check, not a clean sub-percent A/B. The bank profiler saw 256 root `Layout::CalculateMtx` calls totaling 1.496 s in frames 90–120. It saw no `Layout::Draw` entry in the bank lease path, which may be bypassed by directly linked calls. Do not interpret that as zero draw work.
- Verified that the staged race U8 archive contains the real 162-byte `RecognizePadWindow.brctr` payload with `bctr` magic. The confirmed null list is still the immediate problem.
- Staged `build-psp/psp-layout-o2`. Its four targeted layout routines use `-O2` with the rest of the control translation at `-Os`. Total translated code grew 3,340 bytes with the same 189 banks. Timing pending. Additional QA bank profiling covers `Pane::Draw`, `ScnMgr::DrawMain` and the scene capture path.
- Staged `build-psp/psp-fast-race-qa` for the next race diagnosis. It enables the existing `qa-fast-menu` marker in quiet performance builds, where it skips menu draw work in eleven of twelve eligible frames and advances retrace on each. Keep it out of performance comparisons, acceptance runs, and physical packages.
- Lifecycle trace confirmed the allocation path. `MainLayout::CreateResourceAccessor` constructs `0x90adffac` with both links pointing at its sentinel. Two calls from `ArchiveMgr::AttachLayoutResources` at LR `0x8054194C` then pass a null node, zero the links, and leave the count at two. The translated layout caller allocates the 164-byte-per-link array at LR `0x805E87DC`, then passes count zero to the array initializer when allocation fails, while the downstream archive loop still attaches required links. This is why lookup hangs even with a valid resource on disk.
- The targeted allocator fallback now tries the original heap, the scene runtime pool, and the active race scene's MEM2 and MEM1 heaps. It keeps heap ownership in the guest allocator and fails explicitly at allocation if all eligible heaps are exhausted. The next diagnostic replay must confirm the fallback is invoked, both attached nodes are nonzero, and the race passes the frame-588 lookup.
- Race allocator fix verified on fast PPSSPP replay. The first fallback heap `0x80B47FF8` still failed for 344 bytes. Race MEM2 heap `0x90A7E0DC` returned `0x90AE9B20`; the archive loader attached nodes `0x90AE9B30` and `0x90AE9BD4`, leaving valid links and count two. The replay passed the previous endless lookup, then exited at `TPL.c:25` with an invalid texture-palette version. No grid, controls or AI verified. Logs: `build/psp-upstream/fix-archive-links-qa.log` and `build-psp/psp-fix-archive-links-qa/wiicompiled-crash.log`.
- Checked the raw staged Race UI archive entries and localized Race variants: all recorded TPL files passed bounds and magic checks, and the controller message layouts' referenced texture names exist in the staged race archives. This does not yet identify the failing texture. `build-psp/psp-tpl-race-qa` adds a diagnostic at TPLBind and a bad `timg` lookup record with resource name, result and magic. The guards log and let the original failure proceed. The isolated `-O2` PPSSPP run is live in `build/psp-upstream/layout-o2-qa.log`; switch to the staged palette replay once it has matched menu timings.
- Targeted `-O2` A/B stopped after shown frame 195 to start the palette diagnosis. Control → candidate was 2.401 → 2.398 wall FPS at frames 90–120 and 1.249 → 1.242 at 150–195. No measurable improvement. `ScnMgr::DrawMain` was the frequently reached outer scope (40.407 s inclusive over its first 128 calls in the candidate). Divide this into its dynamic draw, lights, and finish/shutdown scopes to find the next high-impact path; the direct pane work and rotation cost do not explain it. The palette diagnostic process is now running.
- The palette replay identified `st_battle_icon_balloon.tpl` as a missing `timg` entry at lookup LR `0x8007F944`. The null result reached `TPLBind` through `TexMap::ReplaceImage` at LR `0x8008258C`; this is why a valid on-disk header check missed it. The source archive compactor was stripping that entire icon family and the related battle number atlas from the shared race HUD archive. The existing resize and dedup steps remain active. The isolated staged replacement restored and validated 24 TPL entries using the original local data, adding 139,680 bytes across the expanded Race.szs. It uses the same EBOOT/map/banks as the palette replay. Recheck race heap behavior because the archive is larger.
- `build-psp/psp-scene-phase-qa` built and awaits an available PPSSPP slot. The QA modifier instruments the actual draw call sites in `ScnMgr::DrawMain`, recording time and target for lights, virtual scene draw, completion, and root switch. This bypasses the previous bank-lease measurement gap for intra-bank calls. Do not add `qa-fast-menu` to this timing package.
- The first restored HUD asset run stopped at a different earlier crash before the archive lifecycle checkpoints. It reported a read from unmapped address `0x84A641FC` while requesting 32 bytes in `ModelTransformator::LinkAnimationByBRRESIdx` (LR `0x80556BAC`, CTR `0x80226C04`). Do not attribute that to an exhausted heap without accounting for the invalid address. The compact HUD candidate repeatedly halves only battle-only palettes kept to satisfy shared material initialization, while Grand Prix art is untouched. All 24 were verified with valid headers and in-range offsets, none larger than 2,112 bytes. QA staging can now use `stage-qa-build.py` to keep the executable, banks, and map paired, isolate the save and one replacement archive, and opt into fast menu explicitly. Local tests verified exact copied build bytes and both staging modes.
- Compact HUD replay in PPSSPP passed the earlier fault and palette init. Race MEM2 satisfied multiple 344-byte layout archive-link requests. The trace advanced through `RaceScene::OnEnterEnd` (frame 589), `RaceScene::OnCalc` and camera/model rendering to at least frame 596. A host capture showed a dark transition with faint text and no visible grid. Individual frames after race entry take several host seconds, so continue the same process and separate simulation progress from visible grid or playability claims.
- The compact race run advanced to confirmed counter 611 with a dark frame and brightening HUD text but no visible course geometry. Sampled the running emulator after the game log stopped: host MIPS emulation still ran, and a targeted Cross input produced no visible change. This is a guest-side stall or very slow state after the initial race entry, not a recorded crash. Captures are in `build/psp-upstream/compact-hud-race-*-preview.png` and do not show the grid.
- Race-transition shown frames 60–75 reported 12,092 code-bank loads, 64.871 s spent in loads, 4,779,556 bytes of retained bank buffers, and only 328,192 bytes kernel free (295,424 largest block). The previous run was stopped after three minutes without new game output to start a matched diagnostic with `qa-profile-race-banks` and `qa-race-trace-long`. The first marker reports the top missed bank IDs, count, total KiB read, and a linked entry for each 4,096-miss window. The second extends the race sampling from 120 to 480 samples. Neither changes the race cache limit. Use the trace to target bank churn and diagnose the post-611 state before widening the cache.
- Opt-in `MKW_PSP_COMPACT_BANK_RELOCS=1` builds a v2 bank file. Most prelinked jumps now store the relative target in the instruction and need only one word of relocation metadata. The bank code and cached allocation sizes are unchanged. The complete file shrank 42,310,308 → 34,131,892 bytes. A host test loaded all 189 real banks from both formats using the same resident map at two addresses and compared every relocated word. The existing v1 pack test also passed. `build-psp/psp-compact-relocs-qa` is staged for PPSSPP timing with unchanged eviction.
- In the v1 live profile, 4,096 misses during frames 588–594 included 2,949 slot replacements. During frames 594–600 the same miss count included only 2,598 replacements. Hot misses span several banks, leaving no single dominant pinning candidate. `build-psp/psp-compact-reuse-qa` is staged with a QA-only experiment that prefers a cold, idle, already compatible buffer instead of resizing the oldest slot. It records pressure-driven releases and reuses separately, keeps the 24-slot limit and the prior 16 KiB slack cap, and leaves the default eviction policy active without `qa-race-bank-reuse`.
- The cursor candidate `build-psp/psp-stream-cursor-qa` is live in PPSSPP with the compact v2 bank file, unchanged eviction policy and the compact race HUD. It booted and reached Luigi Circuit setup at frame 588. Against the v1 fast-route control at shown=30, 280 bank loads in both runs took 1.354 s → 1.050 s (relocation 0.692 s → 0.391 s, instruction reads 0.661 s → 0.659 s). The matched fast-route interval was 23.75 s → 23.55 s, so this is a bank-cost reduction with little menu-cadence benefit. The EBOOT's orphan zero relocation section is now non-allocated data and the real PSP relocation section is intact. The Memory Stick is unmounted. Log: `build/psp-upstream/stream-cursor-qa.log`.
- The race window ending at shown=75 took 51.44 s in bank loads versus 67.22 s with v1 (12,467 versus 12,537 loads). Relocation fell from 34.82 s to 19.12 s, while code reads were about 32 s in both. Buffer capacity stayed near 4.7 MiB. The stream guard fixes a guest loop that waited for an impossible block index with interrupts disabled. Its bounded diagnostic logged `0xc0000060`, `0xc00000c0` and `0xc0000120` samples with 4,096 samples per block and 14 available blocks. The updated probe also logs the raw voice address and DSP cursor.
- Native GU batching is opt-in under `qa-batch-gx` using the existing command buffer and unchanged draw order. It completes queued draws before texture storage can change or any rendering readback, clear or guest sync. Matched, full-render packages `build-psp/psp-gx-batch-{control,candidate}-qa` differ only by the marker. Compare `gpu=` wait calls and wall presentations, then compare selection visuals before enabling it by default.
- Both matched batching runs reached shown=195. Control → batch wall FPS was 3.656 → 3.685 (shown 30–45), 2.398 → 2.474 (90–120), and 1.244 → 1.256 (150–195). At shown=120, waits dropped 4,800 → 240 while native submissions stayed at 4,785. Native draw time fell 483 → 368 ms per 15 frames and scene draw fell 5.14 → 5.02 s. Visual and manual parity beyond this route are pending. Keep batching opt-in and profile draw phases next. Logs: `build/psp-upstream/gx-batch-{control,candidate}-qa.log`.
- Race GX baseline at frame 591 recorded 2,168 submitted draws, 10 texture copies, 11 clears, zero nonblack color samples, and 105 depth samples before scanout. The Wii clears the source rectangle after a copy. The PSP port cleared the whole render target even for small texture copies. A scoped fix uses the copy source as the clear scissor and preserves the existing color/depth write policy. Candidate `build-psp/psp-copy-rect-qa` is running with the same data, cursor guard and scene probes. [Dolphin GX copy reference](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/VideoCommon/BPStructs.cpp).
- Raw AX readback at frame 593 recorded PCM16, physical byte base `0x0001e000`, and next DSP cursor `0x0000f060`. Unconditionally subtracting the cached RAM base produced `0x4000f000` in PCM16 sample units. Subtracting it from the DSP cursor yielded `0xc0000060` instead of `0x60`. `MKW_PSP_AX_CURSOR_NORMALIZE=1` casts physical and virtual RAM addresses into the same DSP address space at both playing-sample readback paths. A host calculation reproduced the logged failure and recovered sample 96 for MEM1 and MEM2 physical, cached and uncached aliases. Candidate `build-psp/psp-ax-cursor-qa` is built and still needs replay.
- The copy-rectangle candidate passed the fast selection route and reached the same early race frames. At frame 592 the number of depth samples increased from 105 to 266, with the same 20 nonblack samples. The display issue persists in these frames. Trace color before and after the fullscreen black draw and intermediate texture copies to locate the remaining loss. Log: `build/psp-upstream/copy-rect-qa.log`.
- `build-psp/psp-gx-phases-qa` combines the four `ScnMgr::DrawMain` call-site timings with inclusive `GXCallDisplayList` parsing, `GXEnd` processing, and direct layout quad timings. Compare these with native submission time, and account for overlap. This full-render run is staged for the next menu pass.
- The full-render phase probe identifies `RendererMenu::Draw` (`0x8059f508`) as the dominant dynamic scene call. From calls 64 to 96 it used 11.85 s, while lights used 0.19 s, completion 0.005 s, and root switch 0.031 s. In the 15 presentations ending at shown=195, the 10.19 s scene cost included 0.49 s native submission, 0.66 s GXEnd (inclusive), 0.52 s layout quads (inclusive), no display lists, and zero bank loads. Source inspection shows separate `Section::Draw` calls with flags 1 and 0, and both lead to `ControlGroup::Draw` via `Page::Draw`. The deeper probe times them individually. Log: `build/psp-upstream/gx-phases-qa.log`.
- The deeper probe recorded 19.38 s in the flag-0 `Section::Draw` pass versus 0.019 s in flag 1 over calls 128–160. `ControlGroup::Draw` performs an in-place quadratic depth sort before drawing. The new matched `sort` and `exact-sort` probes time that sort without the later draw calls. The candidate compares the original 32-bit depth values with exact guest condition flags, then widens the final values before passing guest FPR state to the draw loop. Host checks matched the original flags for 100,000 random pairs and edge cases. Enable it only if the measured sort cost and menu regression checks support it. Logs: `build/psp-upstream/menu-phases-qa.log`.
- Early course color remains unchanged with copy bounds fixed (frame 600 produced 32 nonblack samples with either implementation). The next diagnostics sample each texture copy and the frame before its fullscreen black draw, recording the black draw's alpha and blend mode. `build-psp/psp-gx-loss-qa` also has the opt-in AX address normalization. Keep the course/GPU result separate from confirmed physics progression.

## Luna checkpoint — PSP-first menu profiling (Nov 30)

- Depth sorting is not the menu bottleneck: it took about 7 ms over 704 `ControlGroup::Draw` calls. A guarded direct-dispatch experiment for the recursive `Pane::CalculateMtx` call changed matched 15-frame scene time by less than 1% (about 3.54 s to 3.53 s); retain the original indirect fallback and do not promote this as an FPS fix.
- A bounded profiler found every sampled pane child call targeted `0x80078EF0` itself (three 4,096-call windows). Pane dirty-state samples were repeatable: 2,661 set the pane recalc flag, 1,435 entered recalculation through the parent flag, and zero returned via the clean early exit. This points to repeated translated matrix work, not dispatch lookup.
- Flattening 721 `MenuSingle` BRLAN assets to their final keys did not change the pane dirty-state ratio or settled scene time (about 3.54 s per 15 presentations). This broad experiment is not retained in the asset script. The narrower static `bg_Loop.brlan` transform remains as a visual simplification for the previously reported buggy class backgrounds; it did not improve FPS. QA comparisons: `build/psp-upstream/pane-{target,direct,state}-qa.log` and `menu-animations-static-qa.log`.
- `specialize-menu-float.py` now offers bounded `--profile-child-targets`, `--profile-dirty-states`, and `--direct-self-recursion` experiments. `stage-qa-build.py --menu-single` stages a one-file `DATA-PSP` overlay while linking unrelated local assets. The option is diagnostic only; no physical PSP result is claimed.
- **Next PSP-first target:** rewrite the hot pane matrix traversal/calculation around the existing guest layout data and PSP Allegrex FPU, preserving translated fallback for unhandled pane types and exact behavior. Do not spend another iteration on comparator changes, generic bank-cache tuning, or more single-precision substitutions without a changed exclusive profile. Menu remains below 5 FPS in PPSSPP; Luigi Circuit visual rendering, manual controls, and physical PSP startup are still unverified.

## Expert handoff — menu FPS investigation (Nov 30, 2026)

### Goal and current milestone

- Primary near-term target is **15 newly presented frames/s on stable PPSSPP menu pages** (no more than 1.00 s per 15 frames) to shorten the development feedback loop. Do not treat route automation, page transitions, or synchronous course loading as stable-menu performance.
- Earlier matched samples reached about 3.68 FPS (30–45), 2.40 (90–120), 1.25 (150–195), 2.16 (240–270), and 2.70 (315–345). The varying results depend heavily on page and sampled interval.
- The latest run still traversed the menu to Mushroom Cup selection and entered the dark course transition. It did **not** verify a visible starting grid or manual driving. General race traces in earlier entries show game/race update progression; visual course playability remains unresolved.

### Latest diagnostic build and measurement

- Opt-in `--optimize-draw-o2` was added to `projects/psp/specialize-menu-float.py`. It annotates only translated `func_8059ED68` (`RendererMenu::DrawModels`) and `func_8059F508` (`RendererMenu::Draw`) with GCC O2; other translated code retains Os. Built candidate: `build-psp/psp-menu-draw-o2-qa/`, EBOOT SHA-256 `59d4fcceb71ecf09871a2a3812e6bf63b91fd4d313ad30ba884e8fe5176550b2`.
- Current diagnostic windows were about 1.54 FPS (shown 30–45), 1.17 (60–75), 0.98 (90–105), 0.74 (120–135), 1.05 (165–180), 0.86 (225–240), 0.70 (255–270), and 0.79 (285–300). These are **not comparable A/B evidence**: route transitions and course-load work contaminate the windows and they were not matched to the earlier stable-page windows. Do not report a confirmed regression or gain from this run.
- At shown=300, profile totals were `scene_draw` 12.277 s / 15 frames, `section_update` 1.988 s, `native_draw` 0.572 s, code-bank work 6.149 s across 1,281 loads, and bank cache about 5.5 MiB. Scopes overlap; the sample is mixed route/load, not a stable menu baseline.
- The prior full-render profile singled out `RendererMenu::Draw` (`0x8059F508`) at 11.85 s over calls 64–96; lights took 0.19 s, completion 0.005 s, and root switch 0.031 s. For a separate 15-presentation window, total scene draw was 10.19 s, with 0.49 s native GX submission (inclusive timing overlap applies). This is the strongest current call-site lead, but collect **exclusive** and stable-page costs before designing a large rewrite.
- Full log: `build/psp-upstream/draw-o2-repro.log`. Failed model-skip attempt logs: `build/psp-upstream/menu-no-models-services.log` (services build passed) and `build/psp-upstream/menu-no-models-link.log` (link failed). Logs and candidate are ignored local artifacts, not committed.

### Failed experiment / regression guard

- A native override experiment intended to skip character/vehicle model rendering failed at link with `psp-objcopy: --redefine-sym: Multiple redefinition of symbol "func_8059ED68"`. Its source edits were reverted; no model-skip runtime change remains. Rework only with a non-conflicting native override/dispatch design. Preserve original selection/input semantics and compare screenshots and manual controls.
- The O2 change is an opt-in experiment, not a proven FPS optimization and not default-on. Earlier targeted tests also found less than 1% timing change from direct self-recursion, no meaningful gain from single-precision conversion, and no stable-menu gain from broad animation flattening. Depth sorting took only ~7 ms/704 calls. Avoid repeating these experiments without new profile evidence.

### Next expert actions

1. Run a fair Os-vs-O2 A/B on the **same settled page** using the same PPSSPP build/settings, clock, save, game assets, cache, and build except for the marker. Wait out transition/load spikes; report each 15-frame interval and page identity.
2. Add/enable exclusive timers for `RendererMenu::Draw`, its major children, `Section::Draw`, native GX preparation/submission, and bank load/read/relocation work. Keep inclusive timings labeled and avoid summing overlapping scopes.
3. Implement the highest measured PSP Allegrex CPU hot path behind a QA marker with the translated implementation available as fallback. Do not change game update/input cadence. Compare frame time, rendered pixels/menu highlight, input selection and Back behavior, bank churn and memory.
4. Keep the independent Luigi Circuit milestone separate: capture the load transition and diagnose why the scene is dark; claim playable only after a visible grid, input response, AI and driving are verified.

At handoff the last known previously working route reached cup selection, and current candidate also reaches the cup selector before entering a dark course transition. Physical PSP boot and performance are not verified by the latest experiment. See `README.md`'s dated expert handoff for the concise results table and the immutable EBOOT identity.

## Expert follow-up — repeatable PPSSPP baseline

Replayed the lean full-render package (`psp-menu-lean-qa`, EBOOT SHA-256
`81e904886d5404732b45b4fd90d0111e9854ba508b59bc8f614187a4f1b6c965`).
Staged a fresh copy with `qa-auto-confirm` active and the course-confirm and
layout profiling markers disabled. PPSSPP 1.20.4 SDL used the existing
configuration (CPUCore=1, CPUSpeed=0, Vulkan, 2× resolution, no frame skip).
The normal display timing logs were enabled.

| Presented frames | Earlier lean run | Fresh lean run | Fresh bank loads |
|---|---:|---:|---:|
| 30–45 | 3.609 FPS | 3.613 FPS | 3 |
| 90–105 | 2.398 FPS | 2.397 FPS | 0 |
| 105–120 | 2.398 FPS | 2.398 FPS | 0 |

The 90–120 interval follows the route's logged page `0x48` input. Both
15-frame samples took about 6.26 s and each included about 5.19 s of
inclusive scene draw. Those samples establish a stable, bank-load-free
reference window. Local log: `build-psp/menu-baseline.m4EcHs/package/ppsspp.log`.
Use `python3 projects/psp/report-menu-fps.py LOG --start 90 --end 120`
for wall timing. Confirm page identity from the route before comparing
FPS and run debugger sampling separately from wall timing.

Disassembling `build-psp/bank-layout-lean/wiicompiled_game.elf` with
`psp-objdump -dr --no-show-raw-insn` found 53,886 direct calls to selected
software double helpers across 3,511 symbols, including 25,054
`__extendsfdf2`, 11,354 `__subdf3`, 9,586 `__adddf3`, and 5,242
`__truncdfsf2` call sites. These are static counts over the linked ELF
and do not identify which code runs on this page. The previous float
experiment covered five sites in one routine. Program-wide inference
remains untested.

Next, sample PSP PCs on this page and resolve resident and banked addresses
against the matching symbols and bank placements. Report the unmapped share
alongside software float, memory, dispatch, GX and translated-code shares
before choosing a code generation change.

### PPSSPP guest PC sampling

The lean EBOOT also crossed frames 90–120 under the local PPSSPP 1.20.4
WebSocket debugger with zero bank loads. The module entry was `0x088041a4`,
and the matching resident ELF's `module_start` was `0x1a4`, giving a
relocation base of `0x08804000`. Raw capture is local at
`build-psp/menu-baseline.m4EcHs/pc-90-120.txt`.

Of 1,336 captures, 463 repeat the same PC and emulated tick. Among the
remaining 873, 314 landed on the emulator idle PC, 328 in
`__getTlsStructFromThread`, and 68 in `pte_osTlsGetValue`. There were 14
software double samples and eight unmapped samples. The concentration at
idle and TLS and the small number inside translated bodies make this a
suspect estimator of exclusive CPU time. It does establish the location
of a TLS path to investigate. Inspect its callers and corroborate with
an independently timed probe before changing TLS or using these shares
to rule out any optimization.

With the local debugger enabled and the matching package running, capture
with `python3 projects/psp/sample-menu-pcs.py LOG 90 120 --port PORT`
(requires `websocket-client`). Pass the captured stdout to
`report-menu-pcs.py SAMPLES ELF --base 0x08804000` with the PSP toolchain on
PATH. Use a separate debugger-free run for the FPS comparison.

### GX timing TLS experiment

`ServiceDeferredTimingDuringGxWork` runs from `GXBegin` and used two
separate thread-local variables for its deadline and reentry guard. The
candidate groups them in one thread-local object. The PSP object drops
from three to two static `__emutls_get_address` call sites in that routine,
with one lookup on the normal deadline check instead of two. The callback
cadence, reentry guard and exception cleanup are preserved. This probes
one concrete source of TLS calls without changing fiber ownership or
guest dispatch state.

Matched packages and local logs are under `build-psp/gx-timing-tls/`.
`build.sh` recompiles only the changed GX object for each variant and
relinks with the same lean translation and startup services. `run.sh`
executes one PPSSPP instance at a time and reports frames 90–120. Keep
the change only if both packages advance through that window without
regression. Compare the control against the previous baseline before
attributing any difference to this edit.

### Fresh physical PSP package

Staged `build-psp/psp-hardware-fresh.I7ksrS/WiiCompiledPSP` as a complete
standalone copy of the stream-cursor build for manual testing. Dereferenced
all asset links and excluded QA markers and old boot logs. Verified the
EBOOT, resident map, banks, linked REL and DOL against the source build and
checked that the packaged NAND has `setting.txt`. The EBOOT SHA-256 is
`4ba9db4a4ea389bc15cfbff1b3aea1e36ef8195c3bd27d2a5f5c7707247ef515`.
The earlier PPSSPP QA run for this executable reached race simulation,
with the dark display still unresolved. This standalone folder still
needs a manual hardware run. Future executable updates should ship the
matching EBOOT, map and banks together.

Both GX TLS variants advanced through frame 120 with identical submission
counts, no bank loads in the measured intervals, and the same kernel free
memory. Wall time over frames 90–120 was 12.515 s control vs 12.514 s
candidate (both 2.397 FPS). Inclusive scene draw fell from 10.323 s to
10.253 s. Keep the reduced TLS lookup as a local cleanup. The timed result
does not support expanding this approach as a route to 15 FPS.

The dark-display investigation now replays `psp-gx-loss-qa` past the early
fade. Earlier frame 600 still had black-quad alpha 141 and 35 color samples
before the fade, so a late frame is needed before assigning the darkness
to the fade, scene materials, or scanout. The bounded replay looks for
frame 630 and writes `build/psp-upstream/gx-loss-post-fade-qa.log`.

### Race color trace through scanout

The older texture-copy trace counted the entire EFB for each copy, including
small offscreen passes. It now samples only the actual clamped copy source.
The new QA-only scanout trace reports the sampled nonblack count, peak RGB
channel, XFB address, frame and display submission result. Join these against
the GX copy records by frame and XFB address. This distinguishes darkness
already present in the source from loss at display conversion or submission.

The instrumented EBOOT linked successfully from the AX cursor bank layout
and is staged at `build-psp/race-scanout-probe/package`. Its bounded replay
is queued behind the in-progress unmodified race trace so the runs do not
compete for the emulator. The new log is
`build-psp/race-scanout-probe/ppsspp.log`. Runtime scanout evidence is pending.

### Race bank access trace

Historical race windows repeatedly show more than 3,300 replacements per
4,096 misses, with multiple hot banks recurring from frame 600 through 649.
Testing a different policy needs hits as well as misses. The new QA marker
`qa-race-bank-access` captures the bank transition sequence in frames
615–617 with a fixed 8 KiB buffer. Each frame logs the full transition and
written byte counts so incomplete captures can be rejected. This adds no
state or work to non-QA builds.

The combined bank-access and scanout package linked at
`build-psp/race-bank-access/package`. Its replay replaces the queued
scanout-only run and starts when the live control finishes. Compare
`report-race-bank-access.py TRACE --transitions COUNT` at 12, 24 and 32
slots. Optimal misses with full foresight lower-bound misses for a
fixed-size cache without prefetch or pinned-bank constraints. If even this
model misses frequently, prioritize data from the access trace to guide
placement or reduce the code working set. Host checks on known sequences
passed. A real race capture remains pending.

The bank analyzer also accepts `--banks StaticR.banks` to report modeled
bytes read, including relocation records, for each policy. The minimum
miss count does not imply minimum bytes because the banks vary in size.
The directory reader and byte accounting passed checks against the real
v1 and v2 files (189 banks each) and a known access sequence. In the live
control, frames 599–607 logged 4,096 misses and 3,149 replacements. The
control reached frame 608 with continuing race updates. The combined
capture is still queued behind it.

### Post-fade race control result

Frame 615 shows no fullscreen black quad. The EFB immediately before
display copy still has only 35 nonblack sample points out of 2,040, 266
depth samples and 2,048 draw submissions. Compare frame 600: 32 nonblack
samples, 266 depth samples and a fade at alpha 141. The small color
increase once the fade is removed rules out the fade as the sole cause.
At frame 615 the full-size texture copy also sampled zero color, but the
control trace does not label the copy format, so that observation alone
cannot distinguish a depth pass from a black color pass. The main
display copy is already sparse before scanout. The queued instrumented
run will identify whether scanout preserves those samples and how the
texture copy regions differ.

The control reached frame 630 and exited at its intended checkpoint.
Frame 630 still has 35 nonblack EFB samples and 266 depth samples with
no full-screen fade quad, reproducing frame 615 after another 15 race
updates. The combined scanout and bank-access replay is now running.

### GX alpha comparison CPU experiment

The fallback for dual GX alpha comparisons evaluated both predicates for
all 256 byte values. The candidate evaluates the same predicate across
at most five constant intervals split at the two references and their
successors. The existing PSP compare selection and unsupported cases
keep their prior behavior. Host comparison against the original loop
matched all four output fields over 1,764,864 combinations, including
all comparison operators and reference extremes. Matched PSP builds
are staged under `build-psp/alpha-compare-check` as they finish linking.
Measure frames 90–120 after the race replay before attributing any FPS gain.

### Stage 0 material state from display lists

The combined control reached Luigi Circuit and verified matching XFB
addresses and successful display submission. For example, GX frame 592
copied to `90087ee0`, and scanout submitted that same address at frame 593
with peak RGB 14 and result 0 while the fade was still active. PPSSPP split
formatted scanout output across multiple log lines, and the VI counter
can be one ahead of its GX copy. The new probe emits intact lines and
samples both the GX checkpoint and the next tick. Texture-copy traces now
include format and destination, so depth copies can be identified.

The display list interpreter feeds BP register writes to `GXApplyBPReg`,
but register `0xc0` was falling through. It now decodes the four stage 0
TEV color inputs into the existing direct-call mapping. Register and
field reference: [Dolphin BPMemory.h](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/VideoCommon/BPMemory.h).
Higher stages and unsupported combiner formulas still require separate
work. The new candidate linked and is staged in
`build-psp/race-tev-stage0-v2/package`. It is queued after the live
bank-access trace and the menu alpha comparison. Judge race visibility
against the frame 615/630 control and run a full-render menu regression
check before promoting it to the hardware package.

### First measured race bank working set

Frames 615–617 produced about 15,600 bank transitions each and exceeded
the 8,192-byte trace limit. The frame 615 prefix alone spans 86 banks.
At 12 slots, cold LRU predicts 1,644 loads and 339 MiB of payload over
that prefix. Even the ideal fixed-slot model predicts 860 loads and 185
MiB under its minimum-miss policy. At 24 slots the modeled miss counts
are 435 LRU and 221 ideal. These are prefix results with cold initial
state and no pinned-bank restrictions. Frames 615 and 616 gave identical
prefix metrics. Keep the PSP memory budget fixed while reducing the
working set and studying bank placement.

The capture now writes in 8 KiB chunks rather than truncating the frame.
It still verifies total bytes written against the transition count.
The refreshed TEV candidate linked at
`build-psp/race-tev-stage0-full-access/package` and replaced the older
queued test. Use the complete captures to choose which banks or
translated routines to group before changing the eviction policy.

### Race bank placement inputs

The first frame 615 prefix switches between banks 132/133 494 times and
91/122 448 times. Their combined instruction sizes are 357,076 and
289,876 bytes respectively, both beyond the existing 229,376-byte bank
cap. Whole-bank merges are therefore a poor fit for the current memory
budget. The new `qa-race-bank-entry-access` marker records the linked
function target at each bank transition, using the same 8 KiB buffer.
The reporter resolves those entries to their original banks and to
function symbols from the matching layout ELF, while preserving the
existing single-byte trace mode.

Host checks matched entries from the actual 189-bank directory and
rejected an address outside the code ranges. The patched TEV candidate
linked at `build-psp/race-tev-stage0-entries/package` with the new marker
and replaced the earlier queued test. When a capture is available, pass
`--entry-records --banks StaticR.banks --elf LAYOUT_ELF` and the logged
transition count to the analyzer. The control reproduced 35 nonblack
EFB samples at frame 630. The alpha menu comparison took over the
emulator after that checkpoint.

### GX alpha menu comparison result

The matched lean builds completed the full-render frames 90–120 window.
Control took 12.512 s (2.398 FPS) and candidate took 12.517 s (2.397 FPS).
Both submitted 4,785 native draws per 15-frame interval, loaded no banks
in the measured intervals, and reported the same free and largest kernel
memory blocks. Scene draw totals were 10.251 s control and 10.249 s
candidate. Keep the bounded alpha setup with its matching host results,
but measured menu performance gives no reason to pursue alpha setup as
a material part of the 15 FPS gap.

The entry-aware TEV candidate has taken over PPSSPP and loaded StaticR.
Its race rendering and bank captures are still pending.

### TEV candidate race setup regression

The stage 0 candidate reached frame 588, but before the first race scene
transition it exited through the PSP runtime after failing to allocate
bank 156 (229,136 bytes). Sixteen active banks pinned 3,151,852 bytes,
and the kernel reported 81,920 bytes free with a 65,536-byte largest block.
PPSSPP stayed open at its menu after the guest called `sceKernelExitGame`.
The later ISO warnings were from the emulator screen after that exit.

The failed linked entry `0x019b7adc` is `func_80124894`, 1,220 bytes of
translated text. Reused the existing resident-list mechanism with this
one function, with no larger cache or smaller guest arena. The retry
linked, and the resident ELF confirms the full 1,220-byte symbol at
`0x000915b0`. The opt-in list and matched build are under
`build-psp/race-tev-stage0-resident156`. Its replay waits for the full-render
TEV menu check and recognizes guest powerdown as a terminal failure.
The promotion only avoids bank 156 when the caller uses that entry via
a resident reference. Measure whether it passes the previous setup
failure before retaining the change or interpreting its rendering.

### TEV menu regression window and scalar widening experiment

The full-render TEV control and candidate reached presented frame 120.
Frames 90–120 measured 2.399 and 2.401 FPS respectively. Both reported
4,785 submissions per 15 frames, no bank loads and the same free kernel
memory. This timing window does not establish visual or input parity.
The targeted bank-156 residency retry is running the race route now.

The translator emits over 23,000 single-result widening expressions
across the current local shards. The opt-in PSP fast widening path
constructs exact binary64 bits for normal binary32 inputs and retains
the existing cast for zero, subnormal, infinity and NaN. Host comparison
passed for sampled fractions across all exponents and both signs.
The PSP compiler's assembly only calls `__extendsfdf2` on the fallback
branch. `MKW_PSP_FAST_SINGLE_WIDEN=1` selects this path in the local shard
build. An older generated shard also compiled through that build path.
The wider rebuild is running under `build-psp/fast-single-widen`.
Measure code bytes, bank working set and menu FPS before drawing a
performance conclusion. Keep the feature opt-in through the comparison.

### Bank 156 retry and widening build result

The single-function residency retry reached frame 588 and then failed
on bank 156 again, this time through `func_80124CC0` at linked address
`0x019b84b8`. The largest free block was 67,328 bytes versus the bank's
229,136-byte instruction payload. The failure moved to a second entry
in the same bank. The next build splits the original bank's guest
interval at 0x801284b4, 0x8012b2c4, 0x8012e52c, 0x801322fc and preserves
the following bank boundary at 0x80132630. Planned pieces are at most
57,324 instruction bytes before link alignment. This tests a lower
contiguous allocation requirement with the same guest arena and
slot budget. Build and replay are queued under
`build-psp/race-tev-stage0-split156`.

The fast-widen translation and PSP package linked. The C# translator
core built with zero warnings or errors. The comparison packs share
the same runtime services and menu residency list. Relative to the
control, the candidate EBOOT is 8,272 bytes larger and the bank file is
28,248 bytes larger. The full-render PPSSPP comparison is running under
`build-psp/fast-single-widen`. The next race build waits for that
benchmark so no compiler load affects its timings.

### Scalar widening result and checked read groups

Program-wide fast widening reduced linked `__extendsfdf2` call relocation
sites from 25,053 to 3,112. Full-render frames 90–120 measured 2.401 FPS
control and 2.411 candidate, with 4,785 native draws per interval and
zero bank loads. The earlier 30–45 window was 3.700 versus 3.687 FPS.
Reported kernel free memory dropped from 786,432 to 557,056 bytes, and
the largest free block from 524,288 to 294,912 bytes. Leave it opt-in.
The small timing differences do not justify the memory result.

The next opt-in translation build, `MKW_PSP_RESOLVE_READ_RANGES=1`,
allows the existing resolver to reuse a published readable bias for
read-only groups within one page. Missing or deferred mappings, page
crossings, wrapped and empty ranges, and all writes use the previous
paths. The current local shards have 5,043 read-only range sites.
Host checks of the resolver logic and a PSP assembly probe passed.
The full rebuild and matched menu replay are under
`build-psp/resolve-read-ranges`.

On the separate race track, the linked bank-156 split was verified:
55,912 / 55,396 / 57,324 / 57,148 / 3,356 instruction bytes. Its
EBOOT is running the course replay with the original memory budget.

### Split bank clears the observed race setup crash

The bank-156 split passed the setup failure at frame 588 and reached
race drawing and successful scanout at frame 592/593. The opening fade
is still active there, and the EFB counts match the older control
(20 nonblack and 266 depth samples at frame 592). The trace now confirms
the full-size copy at frame 592 is RGBA8 (format 6), with zero sampled
color at that point. By final display copy the HUD/fade path has
produced the sparse output above. Keep the replay running through
the post-fade checkpoint before judging the material change.

The guarded grouped-read build linked. Relative to its control, the
EBOOT grew by 62,472 bytes and the bank file by 2,314,612 bytes. It
remains opt-in and the menu comparison is queued behind the running
race. Judge any runtime gain alongside this size cost and memory headroom.

### Physical PSP diagnostic install

Replaced the boot triplet and PSP-specific overlays on the mounted
Memory Stick in `PSP/GAME/WiiCompiledPSP`. The new executable uses the
split-bank layout with the persistent boot sampler enabled, plus
normal startup and bank checkpoints. Its EBOOT SHA-256 is
`2ba1304ffa75eaf8f82334bddf23a1e0f1dd67c51ac3efa2c40685c09f55a7bc`.
Verified all three boot files against the linked output and all 48
replaced overlay/bootstrap files against the staged source. Retained
base game DATA, configuration and NAND. The prior files and boot log
are backed up outside PSP/GAME. The prior hardware trace still ended
before the first displayed frame. The next physical startup is pending.

### Post-fade result and targeted residency trial

The split-bank build reached the frame 630 checkpoint and successfully
submitted that XFB on frame 631. Frame 630 still had 35 nonblack EFB
samples and 266 depth samples with no fade quad, matching the previous
control. The stage 0 TEV state correction alone did not resolve the dark
scene. The next QA replay, `build-psp/race-neutral-vertex-rgb`, sets only
vertex RGB to white for textured, depth-tested modulation draws during
the race. Source alpha and depth state are preserved. Its trace counts
affected draws to test whether black vertex modulation is hiding the
course; this is a diagnostic switch and is absent from the hardware build.

Frames 615–617 captured 15,557 / 15,595 / 15,620 complete transitions.
Frame 615 alone touched 97 banks and would have 937 misses in the ideal
12-slot model. A 12-function resident list totalling 6,372 instruction
bytes was selected by testing the effect of dropping recorded entries
in the model. For the three frames, cold 12-slot LRU dropped from 5,321
to 2,525 modeled misses. 24-slot LRU changed from 1,452 to 968.
Those are estimates: normal bank jumps and lease pinning can change the
actual result. The trial links the complete resident bodies (all 12
verified in the ELF) against the split layout, with the same cache and
guest arena sizes. Replay `build-psp/race-resident-fit` after the neutral
RGB probe and compare observed misses, bytes and largest free block.

### Grouped PSP read range result

Full-render frames 90–120 measured 2.398 FPS control and 2.401 FPS
with grouped checked reads. Both had zero bank loads during the measured
windows and submitted 4,785 native draws per interval. The approximately
2.3 MB bank file cost does not justify this result. It remains opt-in.

The exact control EBOOT reported 557,056 free kernel bytes in this
replay, versus 786,432 in the earlier scalar-widen comparison. The
grouped-read candidate reported 557,312 bytes. This demonstrates that
the earlier scalar free-memory difference does not isolate the effect
of that executable change. Retain those measurements as run-specific
and compare peak arena use and loaded bank buffers as well as kernel
free blocks before drawing a memory conclusion.

The neutral vertex RGB race probe has started in PPSSPP. Its matched
control reproduces 35 nonblack EFB samples at the post-fade checkpoint.

### Physical PSP split-bank boot result

The mounted card's EBOOT matches the installed diagnostic hash. Its
fresh log reaches application entry, guest scheduler and bank-cache
initialization, and translated Wii startup. It records 41 completed
bank-load checkpoints and 71 CPU samples, all at frame zero. The last
timed sample is guest `0x80226c04`, LR `0x80226c5c`. The final recorded
call releases resolve to guest `0x80008e7c` and `0x80008e80` in the
split layout. The latter also appears in the prior physical startup
trace. No fatal message or first frame was recorded, so the log
narrows the startup window without establishing the cause. Local
copy: `build-psp/psp-split156-hardware-logs/physical-latest.log`.

The fresh hardware log does contain all 14 recorded ProcessMeter GPR
stack reads with successful returns. The final two guest routines are
trivial returns; the old log did not print their caller LR, and its
"released" marker preceded the actual lease decrement. The new sampler
resolves the target addresses from the linked layout rather than using
the old hardcoded address, records guest LR/SP, and brackets release
for those named startup targets. Logging remains bounded to 4,096
records. The updated EBOOT, map and banks linked and were byte verified
in `build-psp/psp-split156-hardware-caller/UPDATE`. This diagnostic has
not yet run on the device. Its data and saves are the same as the
installed split-bank package.

### Extended hardware boot trace installed

On the mounted Memory Stick, replaced the matched EBOOT, map and banks
with the split-bank sampler build at
`build-psp/psp-split156-hardware-full-trace/UPDATE`. Installed EBOOT SHA-256:
`e0b88dbc78fd3f748cdbff2fc6470636ebb5b6efbeffe2d8c6a14feae884df81`.
All three files compare byte for byte after copy. The diagnostic keeps
the previous data, save, and configuration. The old boot files and log
were backed up outside PSP/GAME. The previous hardware log was also
saved locally.

The boot sampler now records startup status, monotonic time, total and
largest free kernel memory, boot-thread stack headroom, guest stack
returns and menu phase. The bank trace records guest LR/SP and logs
the requested allocation and pinned banks on failure. Recompiled
GX copy and scanout objects with the sampler enabled so the first
copies, submissions and vblank returns are persisted if reached.
Verified the checkpoint strings in the linked PRX. This exact
diagnostic still needs a physical launch.

### Race vertex color result and depth isolation

At frame 615 the neutral vertex RGB probe changed 55 textured,
depth-tested modulation draws. The EFB still contained 35 nonblack and
266 depth sample points, and scanout of that XFB returned success with
the same logged color and peak metrics as the control. Whitening vertex
RGB alone does not restore the course.

The next QA-only probe `qa-race-probe-depth-compare` lets color-capable,
depth-tested fragments through the PSP depth comparator while masking
depth writes for those draws. Alpha, texture state and geometry are
unmodified. The probe is intended to isolate depth rejection, and it
records how many draws were affected. Built with the same split bank
layout at `build-psp/race-depth-probe`. Its replay waits behind the
trace-guided residency candidate. The marker is absent from the
installed hardware build.

The extended physical trace verified a successful initial black
scanout and vblank. No game framebuffer copy was recorded. The last
timed sample reported 73,984 free kernel bytes, a 58,368-byte largest
block, and 172,708 bytes of boot-thread stack headroom. The final
call to guest `0x80008E80` completed its bank lease release. Its
guest LR `0x802436C4` identifies the four stack reads and return in
`func_802435DC`, nested under the ProcessMeter startup path. This
is a more precise checkpoint than the earlier constructor restore
hypothesis. There is no recorded bank failure or explicit fatal.
Local log: `build-psp/psp-split156-hardware-full-trace/physical-latest.log`.

### Exact startup return instrumentation

The next hardware diagnostic brackets the indirect virtual return in
`func_802435DC`, each of the four saved stack reads at `0x802436C4`,
and the final native return. The PSP-only logger caps this path at
64 records. `probe-boot-epilogue.py` validates the original shard
patterns before inserting the checkpoints. Recompiled that shard
against the previous AX layout inputs and rebuilt the split-bank
package. The bank packaging script now uses the explicitly selected
startup service directory in both link stages.

The linked PRX contains the intended checkpoint strings. The matched
boot triplet is staged at `build-psp/psp-split156-hardware-epilogue/UPDATE`.
A standalone PPSSPP startup check is queued after the current race
trials and will look for both the native return and first GX present.
The card still holds the earlier diagnostics build.

Installed the detailed epilogue diagnostic on the mounted PSP. The three
files compare with the staged update. Installed EBOOT SHA-256:
`f16e3d5e6e5ad1aab3bf27f42c0ea8ca038f563c17ae0e33255f9d7423a4b692`.
Backed up the previous triplet and device log. The new run should
produce a fresh `wiicompiled-boot.log` and include the startup,
memory, GX and bank checkpoints in addition to the per-read trace.

### Race residency allocation follow-up

The 12-function trial reached race frame 598, then exited. Bank 125
needed 229,148 contiguous bytes; only 228,864 were available in the
largest block (311,296 bytes total). The failed entry `0x0152b2d8`
resolves to `func_80035400`. The trial stopped before the matched late
capture, so the modeled residency gain remains unverified.

The next build keeps the same resident list, cache limits and guest
memory. It splits only the affected bank into 113,692 and 115,456
instruction bytes, restoring the existing following boundary. These
sizes were checked in the layout output. The EBOOT linked at
`build-psp/race-resident-fit-split125/package`; its replay is queued
after the depth probe and the exact hardware diagnostic smoke run.

### Hardware epilogue trace result

The installed EBOOT hash matches the detailed package. The physical log
records the virtual call returning, then all four saved-register reads
completing. Saved guest LR is `0x80238a78` and guest SP is restored to
`0x803990f8`. The last line is the inner native-return checkpoint.
The Allegrex compiler tail-calls that logger after restoring its native
frame, so this line does not prove that ProcessMeter resumed. No
ProcessMeter restore lines, allocation failure or game framebuffer
copy followed it. Next isolate native return to the banked caller and
its first post-call instruction. Local log:
`build-psp/psp-split156-hardware-epilogue/physical-latest.log`.

### Complete startup return-chain trace installed

Added 26 bounded checkpoints across the inner return, ProcessMeter
constructor and startup caller. The trace distinguishes child dispatch,
child return, each GPR restore pair, saved LR read and native return,
then the caller resuming or reaching its next virtual dispatch. It
retains the boot sampler, heap/stack, bank failure and first GX/scanout
checkpoints. Checkpoint names live in resident code so banked calls
do not need local string relocations.

Recompiled the three affected shards, linked the split-bank package,
verified all installed files and archived the prior triplet and boot
log. Installed EBOOT SHA-256:
`c5439d92ff6f2b98a23bf6b6e8b123dcd307b0ccf5b8b2645f0072247301da58`.
Staged copy: `build-psp/psp-startup-complete-log/UPDATE`.
The ProcessMeter residency variation remains a separate candidate.
The depth probe at race frame 615 affected 55 draws and changed depth
coverage from 266 to 161 samples, while color remained at 35. Its
post-fade screenshot still shows a dark course and broken intro text.

The earlier epilogue-only hardware diagnostic package passed its PPSSPP
smoke test. It resumed beyond the last physical return marker and
logged the first game framebuffer presentation (608×456). That narrows
the physical failure to behavior the emulator did not reproduce with
that package. The Memory Stick is currently unmounted, so the newer
return-chain trace still needs a physical log.

The resident-code replay with bank 125 split advanced through frame 588
into course setup, past the earlier bank 125 allocation failure. The
post-fade rendering check is still pending.

The resident/split-125 replay presented frame 593. PPSSPP took 41.455 s
from scanout 588 to 589 versus 72.306 s for the stage-0 split-156
baseline, about 43% less wall time in that course setup interval.
This comparison combines residency and bank layout changes. The next
frame timings vary, so it does not establish a steady-state gain.
At GX frame 591 the two builds matched on all reported draw and
coverage counters, including 2,168 draws, 266 depth samples and
35 color samples before the opaque fade. The render defect remains.

At GX frame 600 the resident/split-125 run matched the baseline's
2,122 draws, 266 depth samples and 35 color samples before the fade.
The full 608×456 scene texture copy already has zero sampled RGB at
that stage. This also occurred at frame 615 in the depth bypass run,
so investigate scene draw submission and state before post-processing.

Added QA-only cumulative counts of submitted color draws, textured
color draws, and color draw bounds intersecting the scissor to each
sampled EFB texture copy. Compiled the one changed object and linked
`build-psp/race-scene-color/package` with the split-125 layout. The
diagnostic replay waits for the ongoing baseline replay to exit.

### Physical return-path isolation

The complete trace reproduced the same cutoff. All four saved-register
reads completed and the inner native-return marker was last. The
ProcessMeter child-return checkpoint never ran. The last sample showed
73,984 free bytes and a 58,368-byte largest block, with no allocation
failure logged. Archived the card log at
`build-psp/psp-startup-complete-log/physical-latest.log`.

Installed and verified the ProcessMeter-resident test triplet on the
card. It moves the caller out of the bank cache and uses the earlier
inner epilogue logger. This is a return-path isolation test. Physical
boot is pending. EBOOT SHA-256:
`6966856bcb8b08d00bd4b4830b479f8094bd40df8fc4ebc05e615e4e7f2f3fd9`.
The previous triplet and log are in the hidden rollback directory
recorded by `build-psp/psp-startup-meter-resident/card-backup.txt`.

The resident/split-125 replay reached GX frame 615 after the fade with
35 nonblack samples, unchanged from baseline. Separately, compiled a
PSP vertex lighting optimization that skips transforming and normalizing
normals for unlit vertices and reuses the distance already calculated
for each point light. Runtime and FPS verification are pending.

The resident/split-125 replay completed through scanout 631. Scanouts
616–631 took 106.251 s versus 116.938 s in the split-156 baseline.
At GX frame 630 the output stayed at 35 sampled color pixels with
266 depth samples, so the course is still visually blocked. The
scene-color diagnostic now owns PPSSPP. A full-menu A/B of the
native lighting change is queued behind it under
`build-psp/gx-lighting-cost`, using the same compiler flags, bank
layout, assets and route for both packages.

Disassembly of the comprehensive trace places a resident
`InvokeDirectCpu<0x801AA58C>` wrapper between the last inner marker
and the banked ProcessMeter resume instruction. On return the wrapper
can restore the context scope, nonvolatile guest registers and
translated-address TLS before transferring control back to the caller.
If the resident-caller test stops at the same marker, instrument
those wrapper exits before drawing conclusions about bank eviction.

The scene-color replay stopped at scanout 588 before emitting the
new draw counters. macOS recorded a PPSSPPSDL SIGSEGV with an
unmapped native address in a generated-code frame directly above
`MIPSState::RunLoopUntil`, shortly after an ARM64 JIT cache clear.
There was no guest fatal or allocation failure recorded for this
exit. Keep this run separate from the physical startup fault.
The full-menu lighting control is now running. If the scene probe
faults again at the same stage, use a separate emulator config with
fast memory disabled to distinguish host JIT behavior from a guest
address failure.

The lighting A/B's full-render control reproduced the known menu
baseline, 3.683 FPS at presentations 30–45 and 2.401 FPS at 90–120.
Frames 90–120 had zero bank loads and 10.195 seconds of inclusive
scene draw over 12.496 seconds wall time. Native submission within
that scope accounts for 0.960 seconds. Even eliminating all measured
native submission alone would leave this window around 2.6 FPS.
The benchmark will also cover presentations 150–195.

The matched lighting runs both reached presentation 195. Control →
candidate was 2.401 → 2.401 FPS at 90–120, and 1.259 → 1.264 at
150–195. This is no demonstrated menu speedup. The unchanged
scene-color package is retrying in PPSSPP after the earlier host
crash, with a separate save directory and output log. For the menu,
the next profiling scope targets the dynamic per-control draw in
`ControlGroup::Draw`, after the measured inexpensive depth sort.

The scene-color retry reproduced the host SIGSEGV after scanout 588
and before the first new counter. Both macOS reports put the fault
in a generated frame above `MIPSState::RunLoopUntil`. A third
unchanged retry would add little. Use checked guest memory in the
next diagnostic run and restore the emulator's normal timing config
before benchmarking. The menu-control draw probe was linked and
staged, and is now running in PPSSPP.

The physical resident-caller test reproduced the same last marker
at `802436C4 native return`, with 184,064 free bytes and a 124,672-byte
largest block. The archive is
`build-psp/psp-startup-meter-resident/physical-latest.log`.
Moving ProcessMeter out of the bank cache did not fix the failure.
A targeted sampler build is compiling with checkpoints immediately
after the raw invoker and after context, GPR, FPR and translated
address restores in `InvokeDirectCpu<0x801AA58C>`.

The menu control probe found a single observed virtual target,
`LayoutUIControl::Draw` (0x8063DB84). Its first 3,072 calls took 55.29 s
inclusive across multiple menu pages. Instrument its child calls
next to separate layout traversal and drawing from the remaining
per-control work.

The dispatch wrapper trace uses a distinct template specialization so
an uninstrumented COMDAT copy cannot win the incremental link. PPSSPP
confirmed context, GPR, FPR and translated-address restores and a
successful first game framebuffer presentation for the exact EBOOT.
Installed and byte-verified the three matched files on the PSP card
and preserved the previous files and log in the hidden rollback
directory listed in `build-psp/psp-startup-dispatch-return/card-backup.txt`.
Installed EBOOT SHA-256:
`f876a29ebdee960d2f22c033ca8340c1e0badc1a3b4fe977dbf4a1ab0ea055b5`.
Physical verification is pending.

The checked-memory race diagnostic is running with PPSSPP
`FastMemoryAccess=False`; its runner restores that setting after
the run and preserves the original configuration locally. It is
using the same scene-color EBOOT, map and banks as the two host
crashes. Built and queued a menu probe behind it that separately
times `MainLayout::Animate`, `Update`, `Draw` and recursive
`ControlGroup::Draw` from `LayoutUIControl::Draw`. The latter is
inclusive and can overlap the other measured calls.

With fast memory disabled, the scene-color replay did not emit a
host fault or invalid-access log, but remained at scanout 588.
The PPSSPP debugger showed advancing idle ticks and a ready
`user_main` parked around 0x08b9ad00–0x08b9ad08. The matching ELF
maps both addresses (base 0x08804000) to the same `_malloc_r`
free-list traversal. This narrows the live failure to allocator
activity around course setup, with heap corruption still a
hypothesis. Stopped the diagnostic after capturing the PC and
thread state so the queued menu layout test can run.

Menu layout probe, equal call-count delta 288→608: `MainLayout::Draw`
used 7.089 s, `Update` 1.788 s, `Animate` 0.502 s, and the measured
nested control call 0.002 s. Draw accounts for about 76% of these
measured child times. The generated Draw body mainly invokes one
virtual layout draw, and the next probe scope instruments that
call so the native work can target the resolved implementation.

The live virtual-draw probe resolves the calls to
`PicturePaneManager::Draw` (0x805E7F38) and `TextPaneManager::Draw`
(0x805E805C). By guest frame 183 the picture path logged 5.710 s
over 4,320 calls, and text logged 4.439 s over 1,088 calls. The
picture path is called about four times more often, while a
text call costs about three times as much. Both paths check pane
and ancestor visibility before invoking the actual renderer.
Separate the visibility cost from the rendering calls before
replacing either path. The instrumented run remains active.

The physical dispatch test confirmed `dispatch wrapper enter` and
again stopped at the inner native-return line before the wrapper's
raw-invoker-return line. Thus context and register cleanup are later
than the observed cutoff. Archived the log at
`build-psp/psp-startup-dispatch-return/physical-latest.log`.
The next diagnostic disables sibling-call optimization for the
inner function and logs its Allegrex return PC before and after
the body. This probes the native return independently of guest LR.

PPSSPP matched the native return address at entry and exit and
presented the first game frame with sibling calls disabled in
the traced function. Installed the package and verified all three
files on the card. EBOOT SHA-256:
`aa6395cb90be64325abdaeb748b661782644f092fbdf2ae50d2f4d68dc2a250a`.
The previous triplet and physical log are preserved in the
rollback directory listed in
`build-psp/psp-startup-native-return/card-backup.txt`.

The physical no-sibling-call test still stopped before first frame.
Native return PC matched at entry and exit (0x08806778), matching
PPSSPP. The linked ELF maps it to the branch immediately after
`jalr` in `InvokeIndirectCpuSlow`, inside the EGG thread-switch
callback invoked by OSResumeThread. Its next work is indirect
dispatch guard cleanup, before resuming the scheduler. The earlier
direct-wrapper checkpoints were outside this nested dispatch.
Archived the fresh hardware log at
`build-psp/psp-startup-native-return/physical-latest.log`.

The pane draw probe is running. By guest frame 217 it measured
8.730 s in `nw4r::lyt::Picture::DrawSelf` and 7.756 s in
`Text::PaneHandler::Draw`. The bounded fallback visibility samples
are much smaller. The active focus is now the renderers themselves.

Installed the nested scheduler-callback probe after its PPSSPP
smoke passed the callback return and first game frame. It scopes
the register/context checkpoints to the exact callback during
ProcessMeter startup. EBOOT SHA-256
`c24aa07899d33a7eb032c95df6a8a3d91e42e6f054e13a0906b1c9cac6322c17`.
The preceding package and log are backed up, with the directory
recorded in `build-psp/psp-startup-scheduler-callback/card-backup.txt`.

The pane probe passed presentation 195. The sampled picture
renderer accounted for 34.04 s of picture manager time totaling
35.20 s. The text handler accounted for 11.65 s against 11.90 s
in the text manager. These are inclusive cumulative totals and
the final text records are within two guest frames. Prioritize
material setup and quad emission in Picture::DrawSelf and the
glyph submission loop in Text::PaneHandler::Draw.

The picture-format candidate replaces the single vertex-format call
in Picture::DrawSelf with native C++ invoking the existing PSP GX
state setters. It keeps descriptor order, component formats and
texture-coordinate count. Other draw callers retain the translated
implementation. Both changed objects compiled with the PSP toolkit
and resolve the same native symbol. The incremental link and
full-menu replay are running under `build-psp/menu-picture-format`.

Installed the expanded startup scheduler diagnostic after PPSSPP
confirmed thread selection, callback return, fiber switch/resume
and first framebuffer presentation. It logs context writes and the
fallback load-context path as well as the prior return-address,
register, bank, heap, and scanout checkpoints. Verified EBOOT, map
and banks on the card. EBOOT SHA-256:
`f88307cbaebd6b0b3e938fe3e89350ee8bdc69a8cf675dab5ff27bc7a2a28a39`.
The previous triplet is backed up. Await physical verification.

The picture-format candidate completed the menu route through
presentation 195. Compared with the pane-probe baseline, wall
FPS increased 2.398→2.495 at 90–120 and 1.238→1.299 at 150–195.
Visual parity and hardware timing are pending. The rebuilt shard
and native service changed the link layout, so confirm the gain in
a fresh matched comparison before promoting it.

Matched picture-render call counters 4,096–19,072 (guest frames
208–295) took 26.131 s baseline and 23.340 s with native vertex
setup, about 10.7% less inside `Picture::DrawSelf`. This agrees
with the smaller end-to-end timing gain. The next incremental
candidate folds four guest channel reads per modulated quad color
into a big-endian word read and leaves the alpha formula unchanged.
Its PSP object passed compilation, and the same bank layout is
linking under `build-psp/menu-picture-color`.

The packed color read reached 2.483 FPS at presentations 90–120
versus 2.495 for native vertex setup alone. No speedup is established
for this change. A separate candidate on the same layout removes the
full HLE vertex-state snapshot from the direct PSP quad path. Native
submission does not mutate those guest descriptor, format and array
tables, so it restores only the current format. The package is built
and queued behind the running color-read replay.

The physical expanded scheduler trace passed the native callback
return and all dispatch guards, restored the callback scope, wrote
the running/current contexts and found a target fiber. The last
checkpoint was the switch from 0x80347498 to 0x8042a680, with no
fiber-resume or game-frame record. This moves the failure boundary
past the earlier callback path. Next trace the transition into the
PSP host context switch and the target fiber entry, including stack
and initial return target. Physical log:
`build-psp/psp-startup-scheduler-full/physical-latest.log`.

Installed the expanded PSP fiber handoff diagnostic. It records
the saved native stack pointer, return PC, GP and FCSR, then the
assembly trampoline, guest context load, interrupt restoration,
guest dispatch and return to the previous stack. The exact EBOOT
completed these checkpoints and first presentation in PPSSPP.
Verified the matched triplet on the Memory Stick and preserved
the previous package/log. EBOOT SHA-256:
`e4e93f7019743fbb9d37164f31ffc751ca436908da863666676a5c51f64c8165`.

The quad snapshot removal passed the menu route through shown 195.
Its matched packed-color baseline → candidate was 2.483→2.494 FPS
at 90–120 and 1.298→1.313 at 150–195. These are modest timing changes,
with visual and hardware validation pending.

The PSP GU now tracks the stage-0 TEV alpha equation, including BP
register 0xc1. For a single neutral stage whose alpha is exactly
raster alpha and whose color uses texture MODULATE or REPLACE,
the GU selects RGB texture components to preserve raster alpha.
Other equations retain the prior behavior. The candidate is linked
and replaying with the full split-125 race markers and data in
`build-psp/race-raster-alpha`. Compare visible geometry and frame
615/630 EFB color with the prior split-125 baseline.

The raster-alpha run reproduced PPSSPP's host segmentation fault
at guest frame 588, before a post-fade sample. Retaining all race
markers did not avoid it. Treat the alpha change as unverified.
The older split-125 build is still the known frame-631 reference,
and the checked-memory scene-color run identified an allocator
traversal to investigate before further render-only relinks.

The raster-alpha host fault used the same unmapped address as the
first scene-color crash (0x00000003130408eb). Started a QA-only
race allocation-order experiment on the same split-125 layout
and alpha candidate. From frame 573 it tries the existing aligned
PSP partition allocation before libc malloc, with the same cache
limits and malloc fallback. This tests whether reducing bank
churn through the libc heap alters the frame-588 failure.
Artifacts and replay: `build-psp/race-bank-partition-first`.

The partition-first alpha build also crashed at frame 588, with
host invalid address 0x000000030004dcdd. Its last guest sample
was `ScnProc::G3dProc`; that sample alone does not identify the
faulting instruction. An exact byte-matched repeat of the
previous frame-631 split-125 control is running from an isolated
copy of the same save/route, to distinguish a reproducible build
regression from nondeterminism in the baseline.

The exact split-125 control also crashed at frame 588 on repeat.
This rules out attributing the new crash solely to the renderer
or allocation-order changes. Started a replay of the same triplet
under the IR interpreter to separate the ARM64 JIT from guest
behavior. Installed PPSSPP did not recognize the newer
`--cpu=ir` switch, so this uses a temporary CPUCore setting with
restoration after the diagnostic.

The IR interpreter reproduced the race crash at frame 588.
Disassembly of the exact host fault address resolves to a 32-bit
store `str w8, [x10, w9, uxtw]` in IRInterpret, with x10 loaded
from PPSSPP's Memory::base. The reported address is consistent
with an invalid guest store, so this is not specific to the
ARM64 dynarec. The identical triplet is now replaying with both
the IR interpreter and checked memory to capture the guest PC.

Checked IR reproduced the fault and reported the guest PC
0x08b9af6c before the host exit. The first alignment faults were at
0x08df0f06, 0x08df0f0e and 0x08df0f0a, all unaligned interior
addresses in libc's `__malloc_av_` bin table. The invalid word
store then targeted 0x0f0408eb. The matching resident ELF maps
all reported fault PCs and the LR to newlib `_malloc_r`, confirming
that it is following malformed bin links. Its lock uses an SDK
lightweight mutex. Next identify the caller and the write that
first changes the bin metadata, rather than changing bank policy
again. PPSSPP normal CPU and fast-memory settings were restored.

The first ARM64 watchpoint reported a write into the allocator bin
table from `std::__basic_file<char>::close`, but its saved stack
operand and captured registers show the actual store target was a
host fiber stack object (0x0b9ced54). Treat that hit as a debugger
false positive, not a source-level finding. Use the IR interpreter
for watchpoint validation and verify each effective address against
the instruction and registers before attributing the corruption.

The IR watchpoint caught a byte store at 0x08df0fc0 inside
`__malloc_av_` during frame 588, from temporary bank code at
0x0be79400. The last guest sample was
`RaceScene::CreateAndInitInstances`. The GPR snapshot includes
s5=0x08df0000, consistent with a store through a relocated base,
but the stored instruction itself is needed before assigning
cause. A second IR replay is configured to capture the opcode
bytes and registers before stopping, under
`build-psp/race-bin-watch-opcode`.

Identified a concrete bank packer error in bank 87: two LO16
instructions share one HI16 for the same cached verdict. The old
packer used the already linked low half as another addend on the
second use, mapping the store to a different resident address.
The rebuilt bank records send all three to the same symbol.
Started a bank-only A/B replay under `build-psp/race-reloc-fix`.
The EBOOT and StaticR.map are byte-for-byte the frame-631 control.
Offline comparison found 14 changed LO16 records across 194 banks,
with matching record counts, offsets, and types. The existing
bank prelink test passed. Gameplay verification is pending.

The bank-only fix passed the repeated frame-588 course-load crash
and presented frame 589 in PPSSPP. The replay continues through
the fade. Added a regression test for a linked LUI shared by a load
and a later store; both bank tests pass. Also rebuilt the matched
hardware diagnostic banks with the same fix under
`build-psp/psp-fiber-reloc-fix/UPDATE`. That triplet is staged
locally while the current physical fiber-handoff log is pending.

Queued the raster-alpha renderer with the corrected bank records
under `build-psp/race-raster-alpha-reloc-fixed`. It uses the prior
alpha EBOOT and map, with the rebuilt banks prelinked to that map.
This retry waits for the corrected control to finish so both
render paths can be measured without concurrent emulators.

Staged a full-menu regression replay with the corrected bank
packer, using the same native picture and quad setup EBOOT and
resident map as `menu-quad-format-save`. This run will preserve
normal menu rendering and compare the existing presentation
windows. It is queued behind the alpha comparison in
`build-psp/menu-quad-reloc-fixed`.

Archived the fresh physical fiber log. It prints a valid PSP stack
address and the expected trampoline PC, then stops before the
trampoline checkpoint. The saved FCSR is 0x01801e04, compared
with 0x01800e00 in PPSSPP. The new hardware candidate clears
latched exception cause bits on fiber initialization and restore,
preserving mode, enables and sticky flags. This is a hypothesis
test, not proof of the physical fault. The relink also uses the
corrected bank packer output.

The corrected race control reached scanout 616. The screenshot
`build-psp/race-reloc-fix/post-fade.png` shows broken intro text
over a black course, so the bank fix does not solve rendering.

The corrected control completed through scanout 631, with the
same dark scene after the fade (35 sampled color pixels at GX
frame 630). The FCSR candidate then passed PPSSPP guest fiber
dispatch and first framebuffer presentation. Installed and
verified the matching three files on the physical card, with
the previous package and log backed up. EBOOT SHA-256
`1819d909b4a0554df5345f5f341421e8b29f8bf9427c943f65769b63988ec323`.
The alpha replay resumed afterward. Physical verification is
pending.

Built a menu vertex candidate that projects an entirely in-frustum
quad's shared vertices once while retaining the two original
triangles and the clipping fallback. The host GX clipping test
passed with TARGET_PC. Its package uses the corrected banks and
is queued behind the matching full-menu baseline.

Raster-alpha frame 591 sampled zero RGB in the full scene copy.
Of 2,087 preceding draws, five enabled color writes and none of
those used a texture. A diagnostic build now counts mask, Z24
format and alpha rejection separately. Also staged a candidate
for a concrete state bug: direct GX setters update the native
raster flags while the BP shadow used for masked display-list
writes can retain old bits. The candidate synchronizes the
0x41 blend, dither, RGB and alpha bits with the setters and
preserves the raw merged word after a BP command. This needs
race and menu verification.

After repacking the banks, raster-alpha reached scanout 616.
Its screenshot is byte-identical to the corrected control's
screenshot. At GX 615 the EFB still samples 35 colored pixels,
and the full scene copy is black after 1,968 draws, with only
five color-capable draws and zero textured color draws. This
rules out the tested single-stage alpha change as a solution.
The color-mask diagnostic and BP shadow candidate are built
and queued consecutively after the full-menu timing comparison.

The raster-alpha replay completed through scanout 631 with no
course setup regression. At GX frame 630 the 35 color and 266
depth samples still match the corrected control. The full-menu
regression replay started after it.

The corrected-bank full-menu baseline reached shown 150, with
2.498 FPS at shown 90–120 versus 2.494 before the relocation
fix. This window crossed PPSSPP's hourly timestamp wrap. The
timing reporter now handles 59→00 rollover, verified using both
a one-second fixture and the live log.

The corrected-bank full-menu baseline completed through presentation
195. The later 150–195 window is 1.312 FPS versus 1.313 before the
bank fix. Both timing windows therefore reproduced baseline
performance. The isolated quad projection candidate is now running.

The physical FCSR candidate cleared the saved cause bits as intended
(0x01800e04), but still stopped after logging the saved stack and
return PC, before the trampoline checkpoint. This rules out stale
cause bits alone. Keep the archived
`build-psp/psp-fiber-fcsr/physical-latest.log` and distinguish
raw stack switching from failure in the first C logger on the
new stack. The menu quad candidate measured 2.494 FPS at shown
90–120 versus 2.498 control; the vertex object also enabled
GXEnd timing absent in the earlier control, so the tiny difference
is not a clean projection-only measurement.

Built a diagnostic that switches to a small reserved stack and
back before initializing the guest scheduler, using the same
Allegrex save/restore routine and an assembly-only entry. The
probe records its result after returning to the original stack,
so a first C logger on the alternate stack cannot mask the result.
It is queued for PPSSPP boot smoke before hardware installation.
The quad projection candidate finished at 1.313 FPS in the later
window against 1.312 control, with no demonstrated menu gain.

The assembly round-trip reached its sentinel and first frame in
PPSSPP. Installed the exact probe triplet on the Memory Stick,
with the previous build and hardware log backed up. EBOOT
SHA-256 `af1aa8ef91d116a9159a3b99734c7f7c4d69d45fc75d1bb78301a77ad0770360`.
The physical assembly result is pending.

Race color-mask control reached scanout 592. At the full-scene
copy of GX frame 591, 2,082 of 2,087 draws were explicitly RGB
masked. None were forced depth-only by the pixel format or
constant alpha rejection. BP41 was 0x0034a1. The BP shadow
candidate is replaying next with the same counters.

The BP41 shadow fix restored color writes on all 2,087 draws
at GX frame 591, including 1,043 textured color draws. The
scene copy recorded 104 nonzero color samples. Course visibility
after the fade and driving remain unverified.

The hardware trace build adds seven assembly checkpoints at the
fiber switch and samples them from a separate PSP thread. The
last hardware log ends after saving the target SP, return PC,
GP and FCSR, before the trampoline log. An abrupt shutdown may
occur before the sampler records a checkpoint. The matched
trace build is staged in `build-psp/psp-fiber-stages/UPDATE`.

The fiber-stage triplet passed the PPSSPP smoke test: sampler
observed stage 7 and frames=1. All three staged hashes match.
The Memory Stick was absent, so hardware deployment is pending.

The PE shadow replay completed scanout 616. The screenshot at
615 still shows a black track and garbled intro text. In GX 615,
the full-scene copy had 146 nonzero color samples, but the final
EFB had 35, unchanged from the old control. The next QA replay
logs each clear rectangle and color coverage before and after it
to distinguish a clear from a subsequent draw or composite.

The copy-clear control is running under `build-psp/race-clear-trace`.
A matched follow-up `race-clear-mask` is built and queued after it.
The candidate keeps the SDK's forced depth clear and preserves the
RGB/alpha write enables, with the GU stencil clear value sourced from
the requested alpha. The control still uses unconditional RGB/depth
clear. Compare full-frame color samples at each corresponding clear,
then compare course scanout and the menu route before adopting it.

The matched fast-menu control confirmed the destructive clear. In GX
frame 591, the full-scene copy had 104 nonzero RGB samples while BP41
was 0x0034a5 (RGB writes disabled). The unconditional clear reduced
coverage from 104 to 0. The mask candidate should retain those samples
at this exact checkpoint. The candidate also captures scanout 616.

The copy-mask candidate passed the exact failure checkpoint. At GX
591, scene copy 3 held 1,674 nonzero RGB samples. The following
depth-only clear retained all 1,674. The control discarded all 104
of its samples. Six subsequent depth-only clears in that frame
also retained RGB. The post-fade image remains the visual gate.

Luigi Circuit rendered in PPSSPP at scanout 595 after the clear-mask
fix. The screenshot `build-psp/race-clear-mask/intro-fade.png` shows
the road, scenery and course geometry during the fade, with texture
and text artifacts still visible. Scanout had 1,716 nonzero samples,
up from 735 in the control. The longer replay is running through
scanout 781 and will capture earlier checkpoints. Driving controls,
AI, full-rate menu performance and physical PSP remain unverified.

Built a PSP texture-cache candidate that invalidates only the guest
destination range after EFB texture copies. Unrelated decoded atlases
can survive, with the same 256 KiB memory cap and explicit GX global
invalidation still supported. The supported encode formats all have
matching tile extents in GXGetTexBufferSize. Replay is queued after
the longer clear-mask run. Compare decode counts, cache misses, GPU
wait, EFB coverage and the screenshot at scanout 616.

The longer clear-mask replay reached scanout 616. The screenshot
shows a nearly white course pass with garbled text, despite
preserving scene color during the earlier fade. At GX 615 the full
scene copy had 1,496 nonzero samples and the final EFB had 1,824.
Capture the later camera/grid checkpoints before concluding that
the white fill persists. If it does, trace the full-screen draws
after texture copy 10 with blend mode, bound texture, and RGB
coverage before and after the draw.

A separate RGBA8 EFB encoder candidate reuses sample row/column
coordinates across each tile and writes each output byte once.
Host differential checks passed 520 byte-exact comparisons for
RGBA8 and Z24X8, including the course scene resolution, both host
pixel orders, odd tile boundaries, and padded source rows. A PSP
incremental link is underway under `build-psp/race-copy-encoder`.

Scanout 631 reproduced the near-white image. GX 630 clear logs
show the post-copy clears are black and preserve color when RGB
writes are disabled. The white fill therefore remains unexplained.
Built a matched QA renderer under `build-psp/race-composite-trace`
that counts exact white pixels before and after large post-copy
draws and logs their texture size, blend factors and TEV stages.
The live race will continue to later camera checkpoints first.

Scanout 661 still showed the near-white intro. Ended that replay
after the capture and prioritized the composite trace over the
queued texture-cache comparison. The composite build is running
to scanout 616.

Reanalyzed the current three-frame bank trace (37,423 entries).
A 12-slot LRU model estimated 4,084 misses and 874.55 MiB read.
Keeping 18 selected routines resident (6,124 bytes of measured
body text) reduced that model to 1,948 misses and 394.09 MiB.
The candidate linked with all 18 bodies present and the same
bank cache limits. Artifacts: `build-psp/race-bank-residency-current`.
These are modeled results. In-game misses, timing and the largest
free block still need an A/B replay after the visual diagnosis.

The composite replay reached 616 and identified a large 152×114
texture draw after copy 10. It uses screen blending (inverse
destination color, plus destination). The exact-white probe read
zero before and after, which is insufficient for the washout:
screen sampling found many RGB 251–254 pixels. The follow-up
counts RGB >=240 and also samples the bound texture, to distinguish
an already-bright source texture from the blend operation.
Artifacts and replay: `build-psp/race-brightness-trace`.

The brightness replay exited at GX 600 before the post-fade
checkpoint. Bank 105 requested 229,172 bytes, 308 bytes more than
the largest free block of 228,864, with 2,132,276 bytes pinned
by 11 active banks. At frames 591–594 the suspected full-screen
pass changed no near-white samples, and its source had none.
That leaves the later washout unproven. The 18-routine residency
candidate is now replaying to GX 615/scanout 616, holding the
same cache limit so its effect on peak pressure can be measured.

The resident-code variant passed scanout 601, beyond the earlier
bank allocation failure. Later race and timings are pending.
The separate brightness diagnostic now has a bank layout that
splits only bank 105 into 109,836 and 119,336 bytes. Verified
29,312 translated section assignments against the control.
The matched package is built under `build-psp/race-bank105-split`.

The 18-routine variant completed scanout 616. In the 15
presentations ending at shown 90, bank loads fell from 6,532
to 4,345 versus the clear-mask control, and bank time fell
from 27.75 to 18.19 s. Wall time for shown 75–90 fell from
96.44 to 77.09 s. The matching render trace still reports
2,039 nonzero scanout samples and a peak of 255. The gain
is for the race intro, with menu frame rate and physical PSP
still unverified. The split-bank brightness trace is now live.

Added an opt-in `text-glyphs` probe for the three callees of
the measured menu text handler at 0x805CEE08 (11.65 s inclusive
in the previous menu run). Generation matches all three call
sites and the PSP shard compiled. An isolated menu link/replay
will identify which part of glyph drawing to port or optimize.

Installed the verified seven-stage hardware triplet after the
Memory Stick reappeared. EBOOT SHA-256
`5b73b8a61acac72839668dbe764b1df8e1203875ce89ecfc0aa554e11fcfcb06`.
All three hashes were verified after copying and synced. The
previous files are backed up, with the backup path recorded in
`build-psp/psp-fiber-stages/card-backup.txt`. Await physical boot.

The split-bank trace located the washout. At GX 591, the
152×114 texture used by the final screen blend already contained
266 bright samples. The draw raised bright EFB coverage from 42
to 1,824. At GX 590 the same pass did this even though the
full-scene copy was black. The incorrect pixels originate in
one of the preceding post-processing passes. A follow-up logs
the TEV inputs, operation and constants for those draws only,
at GX 590.

At scanout 616, the split-bank brightness trace confirmed the
screen blend raises bright samples 44→1,824 from an already
bright 152×114 texture. The GX 590 post-processing trace
identified missing TEV color operations: draw 7 uses subtract
and scale 2, several earlier passes use weighted 8-stage
sampling, and the fullscreen draw 14 uses texture × K0
(RGB 0x8a8060). The current GU approximation used white
vertex RGB and dropped this last tint. A matched candidate
implements this single-stage texture × constant formula and
is building under `build-psp/race-konst-rgb`. It does not yet
implement the multi-stage or threshold formulas.

The separate menu glyph probe linked after giving its timer
a unique symbol. Its full-rate replay remains pending.

Built a second candidate for the traced clamped single-stage
threshold, RGB = clamp(2 × (texture − K0)). The PSP applies it
during decode, uses the same cache memory cap, and keys the
decoded variant by the threshold. The source alpha is unchanged.
The threshold precedes the GU texture filter, an approximation
when the draw uses linear filtering. Its replay is queued after
the tint-only run. Both use the single-bank split layout.

The tint replay verified that the final screen blend now uses
RGB 0x8a8060. At GX 594 near-white coverage after that draw fell
from 1,824 in the control to 53 (41 before the draw). The bound
source still has 266 near-white samples, so the earlier bloom
problem persists. The post-fade visual check and threshold
comparison are pending.

The tint-only post-fade capture passed at scanout 616. The road,
scenery and statue are visible again, with a pale color cast and
garbled text. Artifact: `build-psp/race-konst-rgb/frame-616.png`.
At GX 615 the final composite had 50 rather than 1,824 near-white
samples. The threshold-only addition is replaying next. A separate
package combining it with the measured 18-routine residency change
is staged under `build-psp/race-threshold-resident` for later race
checkpoints. Treat that combined build as unverified.

The threshold candidate reached scanout 616. Final source
brightness stayed at 266 samples and the composite count was
51 versus 50 for tint-only. No brightness improvement was
demonstrated. The next diagnostic checks whether the threshold
matched, the texcoord/map selection in the first scratch draw,
and bright coverage at each copy. It is queued behind the
full-rate menu glyph profile, which is now running.

The full-rate glyph probe identifies 0x805CF598 as the active
glyph draw path. From guest frame 150 to 263 it consumed 7.003 s
over 20,864 calls, compared with 1.123 s for text setup. No
0x805CF680 samples appeared in that window. Built an opt-in
shard transform that combines its seven individual FIFO words
and existing tail into one 32-byte write. The same generated
reads, register updates and byte order remain. The PSP package
is linking under `build-psp/menu-glyph-fifo`; compare the same
text counters and presentation windows before adopting it.

The first post-processing input replay exited at NAND setup.
Its staged bootstrap resource crossed 33 filesystem links,
one beyond the previous working package. Updated QA staging
to link directly to resolved asset paths and repaired the
local package without touching the isolated NAND data. A
40-stage fixture now keeps direct links. The repaired race
replay is queued after the live full-rate glyph FIFO A/B.

The glyph FIFO A/B completed presentation 195. Matching
20,864 glyph calls took 7.003→6.990 s. Real wall FPS was
2.443→2.471 at shown 90–120 and 1.302→1.303 at 150–195.
This shows no meaningful speedup. Keep it experimental.
The next menu probe times Picture::DrawSelf's material
and draw callees. The repaired race input trace is live
with the same code triplet and direct bootstrap links.

The picture profile reached presentation 195. By guest frame
296, Material::SetupGX (0x80081210) accounted for 23.79 s of
31.35 s in Picture::DrawSelf. Quad submission was 4.53 s.
An opt-in specialization preserves the runtime call options
and sends eight common TEV setter types through the existing
PSP-native wrappers directly. This bypasses guest dispatch
for those setters while preserving arguments and C-side checks.
The changed shard is compiling under `menu-material-direct`.

The bloom texture bind trace confirmed a 304×228 RGBA8
scene capture could not allocate its 512 KiB padded decode
buffer. The draw fell through with no texture. Added a
bounded same-frame list of copied texture ranges and limited
their decoded size to the existing 256 KiB budget. The failing
capture now requests 128 KiB at half resolution; regular
textures retain their existing sampling rules. The candidate
is linking under `race-transient-texture`, queued after the
live matched menu material comparison.

The eight-setter native menu candidate completed presentation
195. Matching material calls 4,096–19,456 took 18.82→11.03 s
(41% less). Presented FPS went 2.414→2.607 at shown 90–120
and 1.295→1.501 at 150–195. Full visual and hardware parity
are still pending. Extended the opt-in candidate to the other
17 matching PSP GX wrappers for the next comparison.

The transient texture candidate fixed the missing allocation
in PPSSPP. GX 590 draw 6 bound the 304×228 capture at 152×114.
The following copy had zero near-white samples (70 in control);
the final composite texture had zero (266 in control). The live
replay will take later course captures without restarting.

Also corrected the PSP GXLoadTexObjPreLoaded call signature
to accept the guest region argument and use the third argument
as the texture map, matching the shared runtime implementation.
It builds under `race-preloaded-texture`. Current gameplay has
not been verified with this change. A separate combined package
adds the measured resident-code selection for later testing.

The fresh seven-stage hardware log confirms the assembly
round-trip on the scheduler's reserved stack and then stops
before the first guest-fiber trampoline log. Its last sampled
stage 5 precedes the real handoff and is left over from the
reserved-stack probe, so it cannot localize the crash further.
Archived at `psp-fiber-stages/physical-latest.log`.

Installed a matched follow-up that probes the exact heap-backed
guest stack before entering the guest trampoline. The first
emulator attempt restored only three words after the round-trip;
the probe saved registers into the overlapping frame. Restoring
all 96 bytes resolved the test regression. The final build passed
both probes and frame 1 in PPSSPP. All three card files were
verified and synced, with the old build and log backed up.
EBOOT SHA-256 `cb7395e86821f7332a40e7ced4b77af8e7d96e0c2eff73e33ec3d72d5d4cc64a`.

The race transient-capture fix reached scanout 616. The road is
clearly visible, but lighting and text are still incorrect.
The same replay remains live to reach the later race checkpoints.

The transient-capture replay reached scanout 661 with a changed
course camera angle and the track still visible. Colors remain
too pale and the intro labels remain garbled. The same process
continues toward scanout 721 and 781. The latest physical build
is on the mounted card and has no new boot log yet.

The long race replay is still advancing after the bounded
instruction trace stopped at frame 663. Continued scanout
and bank counters are the liveness checks. Added a PSP
fixed-vertex conversion candidate that replaces per-component
division by the exact reciprocal for the 5-bit GX fraction.
Host comparison passed all 4,194,304 signed/unsigned 16-bit
cases. Its incremental PSP build is under
`build-psp/psp-gx-fixed-vertex`; runtime timing is pending.

The fixed-vertex PSP candidate linked and staged. The live
course reached scanout 691. Confirmed that PPSSPP v1.20.4
answers a version query on its existing local debugger port.
Its documented button and analog events can drive the regular
PSP controller path when the grid is visible. An empty input
request did not answer within four seconds, so allow longer
than a course frame before treating input as unavailable.

The long race run ended around GX 693. The macOS crash
report faults inside PPSSPP's Vulkan allocation path
(`VmaBlockVector::AllocatePage` → `vmaCreateImage`), with
no guest panic or PSP power-down in the log. Saved it as
`race-transient-texture/host-vulkan-crash.ips`. The queued
long test uses the combined resident/texture/vertex PSP build
and OpenGL for this PPSSPP run only, after the matched Vulkan
menu comparison completes. There is no new physical boot log.

The 25-wrapper material specialization completed presentation 195.
Versus control, matching material calls 4,096–19,456 took
18.82→4.01 s (79% less). Wall FPS improved from 3.685→4.124
at shown 30–45, 2.414→2.854 at 90–120, and 1.295→1.758
at 150–195. All tests used the same Vulkan mode and menu route;
manual selection and hardware timing are pending.

The installed PPSSPP binary treated the OpenGL launch flag as
a path and stayed on Vulkan. Restarted with only its backend
setting temporarily overridden and verified Apple M5 OpenGL
in the log. The runner restores the previous Vulkan value at
exit. The combined race replay is live.

Reused the native GX call specialization for the measured
glyph path (0x805CF598), targeting texture bind and GXBegin.
Verified the refactor reproduces the exact material candidate
source. The glyph shard is compiling for a subsequent matched
comparison; no glyph timing gain is claimed.

The OpenGL race exited at GX 596 with a guest bank allocation
error. Bank 11 requested 229,124 bytes, but the largest free
block was 66,048 and ten active banks pinned 1,860,152 bytes.
The runner restored the Vulkan preference. Added a fallback
that flushes outstanding draws, releases decoded texture
storage while retaining guest bindings, and retries the bank
allocation once. The candidate is building for an OpenGL
retry. The glyph direct package also linked, ready for a later
full-rate Vulkan menu comparison.

The texture reclamation replay reclaimed the cache at the
former failure, passed scanout 596, and reached 601 in OpenGL.
It remains live toward later checkpoints. Also built a fallback
layout capped at 144 KiB of instructions (253 banks). An offline
comparison on the 27,825 entries that map to exact symbols
estimated 409→331 MiB of instruction loads at 12 LRU slots,
with misses increasing 2,250→2,564. Modeling excludes pinned
leases, relocation bytes and unmatched entries. Keep that
layout as a separate candidate for runtime memory/timing tests.

The OpenGL reclamation replay reached and captured scanout 616.
The course contrast is stronger than the prior Vulkan capture,
with visible road, grass and scenery. Text and some geometry
are still visibly wrong. The starting grid is still unverified.

The first menu layout-prep link used older benchmark texture
objects, without the new trim entry point. Made the bank
fallback conditional on that PSP service being linked, while
keeping the fallback enabled in matched current PSP builds.
The menu benchmark now links and is staged. It will break down
the 14.58 s layout-preparation scope from the prior profile.

The OpenGL replay passed 661 with the same installed memory
reclamation candidate and no new reclaim since GX 595. Added
a separate PSP GE command candidate that initializes the
constant 8888 texture mode once and removes the explicit
flush after sceGuTexImage. Disassembled the installed PSPSDK
to verify sceGuTexImage itself flushes. The new package links;
visual parity and timing are pending.

The regular PSP shard build now accepts `MKW_PSP_NATIVE_MENU_GX=1`
for the previously replayed picture and material transforms. Both
target shards compiled with the installed PSP toolchain. The option
is off by default pending a combined runtime comparison.

The OpenGL replay reached scanout 705, beyond the earlier
Vulkan host image-allocation crash near 693. The replay is
still running. Verify the grid and driving input separately.

Scanout 721 capture shows the moving Luigi statue flyover.
The course renders in PPSSPP with visible texture and text
defects. An extended monitor is running to retain the same
process beyond the original scanout 781 cutoff for grid testing.

The OpenGL replay ended in a host CoreAudio thread SIGSEGV
after guest matrix frame 728. Archived the log and macOS
report under `race-bank-trim-textures/`. Restarted the same
OpenGL game package with SDL dummy host audio to isolate the
failure. Confirmed the emulator controller endpoint responds;
in-game acceleration and steering still need verification.

The dummy-audio replay has started and is presenting menu
frames. The sampled SDL audio thread sleeps in the dummy
driver path instead of rendering through CoreAudio. Added
`--phases` to `report-menu-fps.py` to compare existing timing
windows. Luigi flyover presentations 105–165 averaged
0.195 FPS on the prior OpenGL run. The largest measured
costs per presentation were scene draw 2054 ms, GX list
1220 ms within draw, and code-bank loading 1193 ms.
Phase timers overlap and should be compared individually.

The dummy-audio replay reached the race again. Prepared a
separate GX display-list candidate that enumerates active
vertex attributes once per primitive and decodes them in
the original order, avoiding a full descriptor scan for
every vertex. The changed object compiled with the PSP
toolchain. Timing and frame comparison are pending.

The active-attribute candidate linked and staged at
`build-psp/psp-gx-active-attributes/package`. The first link
exposed a trace-only configuration error in the boot logger.
It now reads the fiber stage only in builds with the sampler
enabled. The trace-only package link passes.

Built the matched active-attribute control under
`build-psp/psp-gx-active-attributes/control-package`. The
live replay uses older bank and memory objects. This control
and the new candidate have byte-identical bank, memory,
translation and boot input objects, so they can isolate the
vertex change once the live race run finishes.

Rechecked selective residency against the complete dummy-audio
bank-entry captures for GX 615–617. Removing the 12 most frequent
entries in the 12-slot LRU model slightly increased read volume.
Picking eight entries by marginal modeled reads reduced volume
by only 4.91 MiB per frame (134.32 to 129.41 MiB at GX 615)
for 12,944 resident text bytes. This model excludes pinning and
runtime heap pressure. Test the already-staged 144 KiB layout
before adding more resident code on this evidence.

Relinked the 144 KiB layout as `race-banks-144k/matched-package`
using the same PSP service objects and resident choices as
the refreshed control. The two builds have identical guest
memory objects. Exact symbol mapping covers all 35,843
captured entry transitions across GX 615–617. With 12 simulated
LRU slots, GX 615 reads 123.6 MiB instead of 134.3 MiB while
misses rise from 670 to 842. The runtime test must weigh read
savings against extra relocations, cache flushes and pinning.

The host GX texture regression now covers the 304×228 copy
binding at 152×114, cache trimming and rebinding, and a
next-frame invalidated bind at the original size. Texture
and clipping checks pass with `TARGET_PC`, as do the two
bank packaging tests.

The same OpenGL package with dummy host audio passed the prior
CoreAudio crash point around GX 728. Scanout 735 shows the
camera continuing past the Luigi statue, with the same visible
graphics defects. The emulator is still running and capturing
frames. The starting grid and driving remain unverified.

With dummy audio, PPSSPP later exited in SDL2's host
`CVDisplayLink` thread after scanout 736. The preceding failure
was in CoreAudio. Archived this run and macOS crash report.
Restarted the same package with fast guest memory access disabled
to check for a bad guest address using checked accesses. This is an
emulator diagnostic setting. The race grid remains unverified.

Texture decode/cache and vertex clipping host tests also pass
under AddressSanitizer and UndefinedBehaviorSanitizer. These
checks exercise CPU-side code. The checked PPSSPP run is needed
for the emulator crash and race progression.

The checked-memory control self-powered down at race scanout
593 with a guest bank allocation failure. Bank 11 needed
229,124 bytes while the largest free block was 228,352 after
reclaim. The log reported no invalid memory access before the
failure. Started the matched 144 KiB candidate with the same
OpenGL, dummy audio and checked-memory settings to test whether
the smaller allocations get through that pressure point.

The checked 144 KiB replay passed scanout 594, clearing the
229 KiB bank allocation failure that ended the checked control
at 593. In the fast-menu run at shown=30, it retained 4.32 MB
of bank buffers versus 6.02 MB for the checked control, while
loads during that interval rose from 288 to 823. The fast-menu
run is a boot and memory check. The full menu and race speed
still need separate runtime measurements.

The 144 KiB checked replay reached scanout 616 and rendered
the flyover. PPSSPP saved a checkpoint to an empty slot and
continued running. Archived the state, preview and package
hashes in `race-banks-144k/flyover-checkpoint`. Restore only
with the matching package. Resume from disk is unverified.
At shown=75, bank memory fell from 4.74 MB to 3.47 MB relative
to the earlier dummy-audio run, while bank work increased from
32.27 s to 44.57 s. The older run had fast memory enabled, so
the comparison does not isolate the layout's effect on time.

Rechecked the archived 144 KiB checkpoint and matching package
SHA-256 hashes. The live checked run continued past scanout 631
with free kernel memory at 753,664 bytes and largest block at
524,288 at shown=105. The first flyover timing window was
0.178 FPS versus 0.185 FPS for the older fast-memory replay;
bank time increased from 1.277 to 2.017 s per frame. These runs
have different emulator memory settings.

Saved and archived a second PPSSPP checkpoint after scanout
691. The first checkpoint remains available. The game resumed
after saving and is still progressing through the flyover.

The live 144 KiB run reached scanout 706 despite repeated
recoverable allocator warnings at guest routine 80074770.
Added a QA-only diagnostic for the final decoded-texture
allocation failure, limited to one record per frame. It
reports the requested bytes and the existing capacity. The
PSP object compiles. The live replay predates this probe.

The checked 144 KiB replay reached scanout 750, clearing the
earlier SDL display-thread crash window at 736. It is still
running. Linked a separate 144 KiB QA package under
`race-banks-144k/texture-probe/package` with the texture
failure record and one allocator bank dump per GX frame.
The live replay continues on the original package.

Scanout 780 still shows the course flyover. In presentations
240–255, the live 144 KiB run spent 29.0 s in GX display-list
work and 30.3 s loading code banks over 15 frames. These
overlapping timings support testing the staged vertex change
as well as further bank layout work. The emulator remains live.

The staged Luigi Circuit course has three linked opening
camera records (11 → 12 → 13) whose duration fields are 220,
257 and 294. The observed camera change near GX 820 is
consistent with the first 220-frame segment after race entry.
If the remaining two use the same cadence, the flyover can
continue to roughly GX 1360 before the grid. Frame 885 is
still visibly in the second camera segment.

The layout-prep menu replay reached shown=195 while the race
continued in a separate PPSSPP process. The new nested probe
attributes almost all layout preparation time to
`Layout::CalculateMtx` (8007A970), 13.68 of 13.71 seconds
over the first 2,176 calls. Capture nested pane traversal and
exclusive time inside that routine before rewriting it.
Concurrent wall FPS is unsuitable as a regression baseline.

The layout calculation wrapper reads the root pane and tail
calls its virtual calculation. Built and started a menu probe
that times that dispatch, child calls in `Pane::CalculateMtx`,
and its fixed matrix helper sites. The live race is unaffected
by the build and remains a separate process.

The nested pane probe passed through shown=195. Near the
end of the captured window root layout calculation totaled
16.23 s. The directly timed pane matrix concat and rotation
helpers accounted for approximately 8.55 s and 3.42 s,
respectively. The recursive pane totals overlap and should
not be added. Extended the existing native concat shortcut
to equal-sign zero sums with normal or zero multiplicands.
The bitwise host matrix regression and PSP object build pass.
Runtime timing of the shortcut is pending.

Linked and launched the menu matrix zero-shortcut comparison
under the same Vulkan concurrent-probe settings as its control.
The bank, translation and guest memory input objects match
byte-for-byte. The signed-zero shortcut also matches the
library result bitwise in all four host rounding modes.

The zero-shortcut replay reached the same menu checkpoint.
At 114,688 identical concat calls, inclusive time fell from
8.144 s to 3.319 s (59%). Root layout calculation at 2,176
calls fell from 15.474 s to 10.720 s (31%). Concurrent wall
FPS changed from 4.033 to 4.203, 2.738 to 2.905, and 1.708
to 1.869 over the usual three windows. Treat wall figures
as provisional until an isolated replay and visual/input
checks. The live race reached scanout 1006.

The pane rotation input probe linked and ran while the race
continued. Its first 16,384 calls all passed positive zero.
The existing rotation routine still calls two translated trig
helpers and the rotation matrix writer. Test an exact zero-angle
route against the original matrix bytes and live-out registers,
including signed zero, before changing the dispatch.

The completed menu rotation probe counted 86,016 positive-zero
angles and no negative or nonzero angles through shown=195.
A narrow experiment now replaces only the two trig kernels'
float-to-integer conversions on exact zero, retaining their
original stack, condition register and output paths. Built the
changed PSP shard. The full wrapper still needs a differential
audit before any broader shortcut.

Matched rotation control and candidate both packed 194 banks
with identical relocation counts. The zero-conversion change
cut 81,920 rotation calls from 3.111 s to 2.930 s (5.8%).
Concurrent menu wall FPS was essentially unchanged at the
study's resolution (control 4.221/2.900/1.855, candidate
4.218/2.948/1.871). Keep this experimental. The race replay
reached scanout 1081 and shows a new flyover angle.

Physical run of the heap-backed stack probe reported sentinel 1
for both stack round trips, then stopped before the C fiber entry
log at frames=0. Archived the hardware log under
`psp-fiber-heap-probe/physical-latest.log`. The follow-up removes
synchronous file logging on that stack during entry. The sampler
reports stage 6 at the assembly entry, 7 immediately before the
C call, 8 at C entry and 12 before the translated dispatch.
PPSSPP observed stage 12 and frame 1. The three matched files
were copied and verified on the Memory Stick, with the previous
build and log backed up under `psp-fiber-sampled-entry`.
Physical verification is pending.

The opt-in unit-product matrix probe reached shown=195, with
concat time of 2.567 s at 114,688 calls versus 3.319 s for the
signed-zero-only build. Both ran concurrently with the race
replay. An isolated FPS and visual comparison is still needed.

Saved a third flyover checkpoint after scanout 1111, in
PPSSPP slot 4, and archived it with the same package hashes.
The replay resumed after saving. The hardware log still
matches the prior run, so the updated hardware diagnostic
has no fresh result yet.

The unit-product and signed-zero-only menu replays had
identical draw, update and submission counts through all
13 sampled windows. Wall FPS changed 4.203→4.258,
2.905→2.993 and 1.869→1.888. Both ran beside the race.
Started sequential glyph-dispatch control and candidate
replays under matched settings to measure the text path.

The physical sampled-entry build still stops immediately
after both assembly round trips succeed. No sampler record
after the real handoff was persisted. Moving the entry
logging to the sampler did not resolve the hardware shutdown.
The assembly probe replaces the saved return PC and bypasses
the real entry trampoline. Test the normal trampoline with
a returning sentinel C callback before drawing conclusions
about the real guest thread. Archived the new result at
`psp-fiber-sampled-entry/physical-latest.log`.

The next hardware package runs two additional checks through
the unmodified assembly trampoline on the real heap-backed
stack. The first calls C and switches back with a sentinel.
The second calls a PSP kernel timer before returning. Each
start and result is logged from the original stack. PPSSPP
passed both and rendered frame 1.

Direct GX dispatch in menu glyph drawing reduced 24,576
profiled calls from 8.947 s to 8.029 s (10.3%). Concurrent
wall FPS barely changed (4.106/2.854/1.761 to
4.159/2.860/1.765). The race reached scanout 1141.

The physical PSP passed both new checks. The normal trampoline
called the C sentinel and returned 1, then used the PSP
kernel timer and returned 0x00f04943 on the real heap-backed
stack. The log ended after that return and before a sampled
real-thread checkpoint. This rules out a general inability
to enter C or call that kernel API on the alternate stack.
The failure is specific to the real entry or its next work.
Archived in `psp-fiber-c-entry-probe/physical-latest.log`.

Compiled a native GE change that installs the texture image,
wrap and filter once per open command list while the decoded
binding stays valid. Rebinding invalidates the installation
even when the buffer address is reused. A matched menu A/B
is running with batching enabled in both packages. The
existing test compiler disables framebuffer probes that
require immediate draw completion.

The previous long race process closed cleanly after scanout
1186, with no guest panic in the log. Queued a restore from
archived slot 4 on the identical 144 KiB package once the GE
test finishes. Restore and further grid progress are pending.

The isolated GE texture-state A/B matched native draw counts at
shown 165, 180 and 195. Frames 150–195 ran at 1.915 FPS control
and 1.910 FPS candidate. Scene draw remained 419 ms per frame
and native draw 28 ms, inclusive. Removed the unhelpful change.
Prioritize replacing the translated picture and text traversal
with PSP-native rendering from original layout data. Cache static
geometry and update changed pane state, then test selection, Back,
and scene transitions before enabling it.

Verified slot 4 restored on the matched package under OpenGL.
Guest matrix work advanced past GX 1122, and a fresh window
capture confirmed the course flyover is rendering. The grid
and controls remain unverified, with texture and text corruption
visible in `race-banks-144k/resumed-live.png`. Keep the same
process running to avoid replaying the opening. The next menu
slice starts at `Picture::DrawSelf` (8007B220), where two virtual
calls remain around the native vertex-format and quad paths.
Resolve these targets and their measured costs before replacing
the path, and preserve per-pane material and alpha behavior.

Found the existing complete picture probe under
`build-psp/menu-picture-material`. Both indirect calls resolved
consistently over roughly 19,500 samples to the pane matrix setup
(80079770, 1.81 s) and material setup (80081210, 23.79 s).
The material specialization already addresses much of the second
cost. The opt-in native menu shard now also calls the two native
GX matrix setters directly from 80079770 while preserving matrix
concatenation and the existing runtime call options. Original
generated shard compiled successfully. Combined build is in
`build-psp/menu-picture-native-gx`; FPS and visual parity are
pending. Resumed race passed guest matrix frame 1134.
