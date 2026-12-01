# Select Class follow-up benchmarks

The target is a visibly correct Select Class menu at **15 fresh FPS**, or **66.7 ms per presentation**, at idle and during navigation. The earlier prepared-glyph package reached about **3.45 FPS** in PPSSPP. The new tests hold the same class menu, advance focus through 50cc, 100cc, 150cc, 100cc and 50cc, and exercise Back to Select Licence. The timing windows are presentations 105–150 and 150–345. Physical PSP startup and racing have their own test routes.

## Read-only review brief

Review these changes and the timing samples without editing the workspace, running a build or applying changes to a device. Compare the current design with the existing PSP games and ports in the original brief. Check where retained PSP-native data, GE submission, memory layout and code residency could give us more headroom. The target remains at least 15 FPS through ordinary Select Class navigation and eventual confirmation on the physical PSP. Call out visual or lifecycle risks in the existing approach and put an estimated frame-budget impact next to any proposed architecture change. [Original expert brief and reference ports](EXPERT_HANDOFF.md)

## Result

**The full menu met the 15 FPS target in repeated PPSSPP runs.** The final package reached **15.244 and 15.254 FPS idle** and **15.220 and 15.199 FPS in navigation**, including the remaining input-triggered code-bank loads. That is roughly **4.4×** the prepared-glyph menu at 3.45 FPS. The earlier 1.915 FPS headline used a different route. Hardware acceptance remains open.

| Exact scanout A/B | Idle FPS | Navigation FPS | Idle scanout ms | Navigation scanout ms |
|---|---:|---:|---:|---:|
| Original scanout in the combined package | 15.131 | 14.906 | 3.810 | 3.685 |
| Reuse the screen-to-source mapping and unroll the native row copy | 15.296 | 15.010 | 3.252 | 3.247 |
| Repeat with the same mapping | 15.234 | 15.000 | See CSV | See CSV |
| Reverse-order original scanout | 15.152 | 14.888 | 3.610 | 3.719 |
| Keep 12 profiled functions resident on the mapped path | 15.244 / 15.254 | 15.220 / 15.199 | See CSV | See CSV |

The four focus changes dispatched the same 13 linked functions every time. The resident list keeps 12 whole functions, about **29,000 bytes of translated text**. The scene entry `8051BC78` keeps its existing native-wrapper routing. The final EBOOT grew **35,800 bytes**. Total navigation bank loads dropped from **52 to 3** and measured load time fell from **173–176 ms to about 9.4 ms** over 195 presentations. The three loads occurred at the first focus change. This targets the input-stall source directly and leaves the underlying bank allocator available for the rest of the game. [Resident function list](menu-class-navigation-resident.txt)

The scanout path uses the same nearest-neighbour mapping and original source pixels. It keeps one 1,512-byte map keyed on source dimensions. The raster-state experiment reuses exact state only within the same GE list. It avoids about 95 redundant state submissions per idle frame, for about 0.18 ms less inside native draw. The timing experiment leaves presentation, scene, update and draw counts active while dropping the two per-call timer pairs for native draws and atlas checks. It saves about 0.11 ms in the matched test. These smaller changes matter because navigation is within a few tenths of a millisecond of the target.

## Matched results

| Change | Idle FPS | Navigation FPS | Idle wall ms/frame | Evidence |
|---|---:|---:|---:|---|
| Wrapped TLS control, 222 MHz | 3.363 / 3.389 | 3.330 / 3.341 | 297.36 / 295.07 | Off in both runs |
| Cache CPU-context slot only | 3.777 / 3.772 | 3.732 / 3.672 | 264.78 / 265.09 | About 32 ms saved |
| Cache four guest-state slots | 6.657 / 6.662 | 6.549 / 6.566 | 150.22 / 150.11 | About 147 ms saved |
| Four cached slots, 333 MHz | 9.989 | 9.300 | 100.11 | Clock request read back 333/166 MHz |
| Model probe control, 222 MHz | 3.450 | 3.427 | 289.89 | 59.24 ms/frame and zero native model draws |
| Model probe control, cached TLS and 333 MHz | 9.991 | 9.789 | 100.09 | 13.31 ms/frame and zero native model draws after TLS work |
| Skip class-only model pass on that control | 11.990 | 11.735 | 83.40 | 15 skips per steady interval, complete menu visible |
| Also bypass class layout | 29.960 | — | 33.38 | Missing-art diagnostic, sampled through the first navigation input |

The runtime sequence was control, CPU slot, four slots, 333 MHz, four slots, CPU slot, control. The 333 MHz navigation run showed more interval variation than idle, so the separate model pair uses its own clock-matched control. Inspection of captures verified the visible highlight and description changes during the four-slot run. The model pair's settled 50cc captures show the same artwork. The layout bypass leaves a blank screen and retains guest update and presentation. The separate 222 MHz layout-only bypass reached 6.662 FPS with 72.86 ms/frame still in scene work. It averaged **22.3 ms of guest busy time**, including **8.3 ms of section update** and **3.6 ms of scanout**. The following phase can spend about **44 ms on keeping the menu visible**, after the measured non-layout work, if presentation is to meet 15 FPS. At the current model-skip timing the full menu needs about **14 ms less guest busy time**, plus headroom to catch vblank consistently.

## Runtime experiment

The QA link wrapper intercepts external Allegrex toolchain calls to `__emutls_get_address` in both banked and resident code. A runtime marker selects which four guest-scheduler slots use a cached pointer to their existing TLS storage. Fiber context switches continue using that same storage. Mask 1 selects the CPU-context pointer, mask 2 selects the translated execution address and mask 4 selects the two guest floating-point mode fields. The four-field mask is 7. The same executable supplies the off, mask 1, mask 7 and mask 7 at 333 MHz runs.

The initial control recorded roughly **18,100 wrapped lookups per idle frame**. About **3,740** were for the CPU-context pointer, **5,840** for the translated execution address and **6,890** for the two floating-point fields. The mask-7 candidate avoided approximately **16,100 lookups per idle frame** after warming. The initial matched run reduced inclusive scene time from **219.6 to 112.8 ms/frame**, section update from **22.7 to 12.6 ms/frame**, and kept native submission near **26 ms/frame** and **122 draws/frame**. This directly tests the expert's runtime diagnosis. The older PC-sampler share can remain a qualitative lead.

The standalone loop measured **86.404 ms for 10,000 real lookups**, or **8.64 µs per lookup** in this PPSSPP run at 222 MHz. The linked `pthread_getspecific` counter matched the wrapped TLS counter in the settled windows. That puts the cost of the removed lookups in the same range as the full-frame A/B saving. The same windows recorded about **12,900 external soft-double arithmetic calls**, **15,750 single-to-double conversions**, and **13,000 double-to-single conversions per frame**. Those counts justify using real traces to pick narrower float improvements. They are below the report's threshold of 50,000 arithmetic calls per frame for prioritizing a wholesale FPR representation change. Hardware costs can differ.

The wrapper includes a branch, descriptor tests and dynamic counters. Compare its variants using the wrapper-off-marker control from the same binary. Use the rebuild with actual globals to estimate the gain in a package without the wrapper. The four verified fields are behind `MKW_PSP_SINGLE_GUEST_THREAD`, with both generated and resident units compiled consistently. The scheduler and callbacks that execute translated guest code run on the same PSP thread. Diagnostics that sample that thread capture its state addresses from the owner. Other runtime TLS stays thread-local.

## Texture and presentation follow-up

| Change | Idle FPS | Navigation FPS | Idle guest busy ms | Evidence |
|---|---:|---:|---:|---|
| Atlas comparison at 256 KiB, TLS and 333 MHz | 9.989 | See CSV | 94.81 | 15 decodes per frame |
| Raise decoded atlas budget to 768 KiB | 9.987 | See CSV | 94.76 | Same 15 decodes per frame |
| Model skip and larger atlas, control for validation | 11.987 | See CSV | 80.77 | 12.37 ms/frame in decode |
| Check encoded bytes and palette on broad invalidation | 11.981 | See CSV | 74.28 | 14 exact revalidations and one decode per frame |
| Add ordered GE batching | 11.981 | See CSV | 72.38 | Waits fall from about 123 to three per idle frame |
| Add asynchronous flips | 13.620 | 13.337 | 72.41 | Zero measured vblank waits on the settled page |
| Increase the raw snapshot cap for the remaining font | 14.196 | 13.853 | 69.64 | Zero decodes. 590,464 snapshot bytes, 4.14 ms/frame validating |
| Store the actual sampled IA4 font bytes | 14.832 | 14.498 | 66.47 | Zero decodes. 98,944 snapshot bytes, 1.11 ms/frame validating |

The cache-size change shows why the new timing was necessary. A larger decoded cache retains more pixels but the original global GX invalidation discarded their validity. Checking the encoded texture and any palette bytes recovered 14 of the 15 recurring decodes while the wall rate stayed around 12 FPS on synchronous presentation. A debug run identified the last miss as a 1024×512 IA4 font sheet with a four-texel sampling step. Its 524,288 raw bytes did not fit in the original snapshot budget. The compact path stores the two bytes from each complete GX IA4 tile that the existing decoder samples. The host test flips every byte in four representative tiles and checks that the comparison and decoder agree about which edits affect the rendered output.

Use `qa-menu-atlas-cache` to raise the decoded cap within section `0x48`, `qa-validate-menu-atlas` for exact snapshot revalidation, and `qa-compact-menu-atlas` for the sampled IA4 optimization. The tested compact package used the 192 KiB snapshot cap, which is separate from the decoded-pixel cap. Transient range invalidations and palette binding changes force the original decode. Cache allocation failures and unsupported textures retain the original fallback. Existing menu cleanup releases its texture cache before race load.

The GE-copy test only handles exact native source dimensions and alignment. Select Class did not satisfy that guard, so the reported timings used the original CPU scanout. A direct native backbuffer renderer would eliminate the copy on a wider set of layouts by taking ownership of draw and scanout buffers. [PSPSDK transfer implementation](https://github.com/pspdev/pspsdk/blob/master/src/gu/sceGuCopyImage.c)

## Full rebuild with scheduler-owned storage

The separately rebuilt 333 MHz candidate, with scheduler-owned globals, compact atlas validation, batching, asynchronous flips and model skip, reached **15.146 and 15.085 FPS idle** and **14.838 and 14.832 FPS in navigation**. Its matching control in the same EBOOT used whole encoded snapshots at the default 192 KiB cap. That left one recurring font decode per frame and measured **13.893 and 13.923 FPS idle**, **13.677 and 13.670 FPS in navigation**. The order was whole-snapshot control, compact candidate, compact candidate, whole-snapshot control.

Four navigation windows each loaded 13 banks, with approximately 43 ms spent loading across each 15-frame window. That costs about 0.89 ms per presented frame in the complete navigation workload. The 14.83 FPS aggregate includes these stalls. The 15-frame median was 15.03 FPS in the first run, which describes settled portions and cannot replace the full navigation result. The captured navigation and Back output remain visible.

| Fresh rebuild, 222 MHz | Idle FPS | Navigation FPS | Idle guest busy ms |
|---|---:|---:|---:|
| TLS storage | 2.854 | 2.837 | 345.21 |
| Four scheduler-owned globals | 6.660 | 6.600 | 138.71 |
| Globals and the original setter flag | 6.661 | 6.601 | 138.76 |

These builds use their own fresh control. The linked ELF contains emulated TLS descriptors for the four fields in the control and ordinary symbols in the globals build. The dispatch probe recorded about 4,467 direct helper calls, 1,430 indirect calls and 50 indirect jumps per idle frame. The compile-time native subset was zero. The shared PAL shards omit `MKW_TRANSLATED_GUEST_REGION`, so the original setter flag never selected its typed native path. The identical result measured that inactive flag. The separate `fastcall-gx` build explicitly binds the audited PAL setters and keeps the rest of the dispatch catalogue behind the original region guard. The final package's linked translated image contains no inherited `ScenePhaseTimer`, `RecordScenePhase`, or per-glyph scene-timer symbols.

## Compiler and ABI experiments

| Build, 222 MHz, presentations 105–150 | FPS | Guest busy ms | Bank-loading ms |
|---|---:|---:|---:|
| Fresh compatibility control with globals | 6.661 | 138.67 | 0.00 |
| Fast single widening | 6.660 | 138.48 | 0.00 |
| Grouped guest memory reads | 5.438 | 175.81 | 35.61 |
| Native quad for fallback glyphs | 6.664 | 137.60 | 0.00 |
| Five text routines at `-O2` | 6.663 | 138.57 | 0.00 |
| All four together | 5.437 | 172.39 | 34.53 |
| Audited PAL GX setters, ABI-matched rebuild | 6.661 | 135.34 | 0.00 |

The combined regression follows the grouped-read variant. It increased the translated instruction payload from **29,872,928 to 31,875,024 bytes**, with **197 banks instead of 189**, and introduced bank loads in a previously load-free idle window. The small native-quad saving is visible in busy time. It never moved this blocking-vblank control to a faster frame cadence. The final 15 FPS package leaves all four earlier experiments out. The separate PAL setter experiment saved about **3.33 ms of busy time**. The linked translated object directly references the audited setters, and the visible menu reached the first navigation input. The package stayed in the same blocking-vblank cadence, so the setter flag remains separate from the final full-route package.

## Independent display controls

| Same control package, 105–150 | FPS | Guest busy ms | Vblank wait ms | GPU wait ms |
|---|---:|---:|---:|---:|
| Blocking scanout and original clock | 3.479 | 281.70 | 4.90 | 2.35 |
| Asynchronous scanout only | 3.534 | 281.97 | 0.00 | 2.33 |
| 333 MHz only | 5.012 | 185.09 | 13.41 | 1.54 |
| GU batching only | 3.525 | 279.15 | 3.65 | 0.30 |
| Exact-size GE copy probe | 3.467 | 282.07 | See CSV | See CSV |

The 333 MHz test saved about 97 ms of measured work. Vblank consumed more of the shorter frame, which explains why the 1.44× wall-rate gain is smaller than the busy-time gain. The non-blocking change removes waiting without materially changing preparation time. The largest gain from batching in the final menu comes after decoded texture reuse reduces forced list flushes.

## Remaining frame budget

In the first final navigation run, guest interval averaged 65.71 ms and guest busy time averaged 64.77 ms. The inclusive scene time was 45.66 ms. Section update was 7.85 ms and native scanout was 3.27 ms. The separate GPU-wait counter read 0.025 ms, bank loading averaged 0.048 ms and the decoder recorded zero calls in the same window. These counters overlap. The largest remaining measured category is scene preparation, and the 15 FPS result leaves less than 2 ms of guest busy-time headroom.

After Back, Select Licence in the original model control was 3.161 FPS over presentations 375–405, with 178.60 ms in scene, 40.28 ms in display copy and 37.43 ms in scanout. In the final Select Class package, the same Licence window was 7.724 FPS, with 65.28 ms in scene, 26.59 ms in display copy and 25.12 ms in scanout. The native scanout fast path originally admits sections `0x3f` and `0x48`. Back selects `0x41`, which pays the Wii-format round trip. A matched QA candidate admitting `0x41` under the original field, gamma and filter guards raised Select Licence from **7.720 to 12.215 FPS**. Display copy and scanout fell from **26.64 and 25.18 ms** to **0.02 and 3.26 ms**. Both captures show the same licence selection and artwork. It remains a separate package under `build-psp/menu-expert-licence/native-licence`.

## Display and renderer experiments

- **Display timing.** `vblank_wait` and `vi_sleep` are accumulated separately. `guest_busy` is guest interval minus the measured display and scheduler waits. GPU wait remains visible separately since it can be nested inside scene draw and is part of the CPU/GE critical path. Host wall FPS comes from PPSSPP log timestamps. The opt-in `qa-async-flip` fixture confirms the previous page latched before recycling its buffer and counts completed flips. It observes a latch on the following submission, so asynchronous window boundaries can shift by a presentation.
- **Model pass.** The original indirect call in translated `RendererMenu::Draw` is timed when it resolves to `8059ED68`. Counters record native draw submissions inside the call and skips on the QA path. The `qa-bypass-class-models` probe is scoped by section and top-layer page, and the `qa-bypass-class-layout` experiment bypasses the two section-draw calls under the same condition. The layout bypass is a missing-art diagnostic. The model bypass still needs a check that driver and kart previews initialize correctly before it can ship.
- **GX state setters.** A rebuild isolates the effect of omitting the nonvolatile register guard and TLS lookup for setters that only modify native GX state. The experiment leaves GX begin, draw-done and texture setup in their original guarded paths. The ordered batching control remains available as a runtime marker. Release pipelines should use a measured hardware result for command-list and cache policy.
- **Floating point.** The final-link diagnostic can count external calls to the software double arithmetic helpers and single/double conversions. It also measures 10,000 real TLS lookups in a standalone loop. Intra-libgcc calls may be hidden from wrapping. The dispatch-counter build records direct, indirect call and indirect jump events, and the compile-time native subset of direct calls. These instrumented binaries are diagnostic controls.
- **Retained DrawSelf.** Before choosing retained list replay, measure the residual when the original class layout draw is bypassed. A reusable pane program must preserve the incoming and outgoing GX state, track texture generations and lifetimes, and validate the animated transforms, alpha, clipping and visible text. Matrix-only stability data underestimates that validation cost. Preserve prepared glyph runs until a wider retained renderer actually reduces the frame budget.

## Visual and route checks

The final benchmark holds active layer `0x6a` in section `0x48`. The repeated final runs show 50cc, 100cc, 150cc, 100cc and 50cc, including the moving highlight and changed description. Back returns to Select Licence. A separate matched route without the class-model skip reached character, vehicle, drift and cup selection. The model-skip route and the final resident-function package also reached those pages. The vehicle checkerboard placeholders are visible in the control and candidate. Cup selection shows Mushroom Cup and its course list. The route stops at cup selection. Held-repeat, settled class re-entry and driving are outside this verified route.

Local evidence includes `build-psp/menu-expert-next/focus-resident-{120,180,225,270,315,405}.png` and `focus-route-{405,510,600,750}.png`. The model-skip control captures are `map-route-control-{405,510,600,750}.png` in the same directory. Checkpoints give comparable selections and approximate animation phases.

## Hardware and crash evidence

The attached macOS crash occurred on November 30 in PPSSPPSDL 1.20.4. The host `EmuThread` took an invalid memory access from an unsymbolicated frame below `MIPSState::RunLoopUntil`. The report contains no guest EPC or bank map. That signature alone cannot distinguish an emulator memory/JIT problem from a bad memory access in translated code, or explain the PSP-2000 startup failure. If it reproduces, capture the final in-game checkpoint and run the same package with fast memory disabled as a separate diagnostic. Keep diagnostic configuration out of the timed A/B.

For the PSP-2000, the opt-in `qa-bank-pre-read-cache` marker writes back and invalidates the destination range before reading executable code. The existing post-relocation cache operations still run. `MKW_PSP_QA_BANK_CANARY=1` captures the original banked caller's return address and instruction words before acquisition, then checks them after acquisition and before return. `qa-boot-heap` records libc heap and kernel partition measurements separately. Boot sampler builds persist host context allocation failures. The `qa-buffer-boot-trace` marker batches epilogue records and flushes at the known return checkpoints, the first frame or an exception caught by startup. A hard crash between flushes can leave the last records in RAM. These are diagnostic tools. The attached host crash does not validate any of these hardware hypotheses.

The fixed arena proposal depends on the bank layout. The existing constructor uses equal-size, 64-byte-aligned slots sized to the largest bank. The menu run's 229,376-byte slots require 5.25 MiB for 24 slots. The local 144 KiB race build has 147,456-byte slots and needs 3.375 MiB for 24 slots. A 3–4 MiB arena is feasible with the latter layout if the real hardware has that contiguous space at handoff. A smaller arena on the former layout would require different slot sizing or fewer live banks. Measure the actual simultaneous leases before choosing the slot count. The archived frame-615 trace contains 12,558 transitions across 98 banks. Its matched bank image gave simulated LRU/optimal miss counts of 732/402 at 16 slots, 376/186 at 24, and 158/118 at 32. This model counts executable residency. It cannot reproduce active call leases, allocator fragmentation or hardware storage latency. The local porting log also records course geometry becoming visible after the clear-mask fix and subsequent texture and text corruption on the flyover. That history narrows the older dark-course hypothesis without making it a verified driving result. [Independent porting history](PORTING_STATUS.md)

The packer already contains the reused MIPS LO16 relocation fix from `19008e3` and a regression test. Continue separating hardware exception capture, startup tracing, race bank allocation and race TEV diagnostics from menu acceptance.

## Scope of the next review

The measured fixes cover the scheduler-owned state, model pass, atlas validation, GU batching, display pacing, scanout and focused residency. Full pane command retention, a PSP backbuffer renderer, a wider FPR representation change and a race cache arena remain architecture options. The scene budget and bank/texture measurements above give the reviewer starting points. Physical PSP startup remains the limiting dependency for hardware acceptance.

The host IA4 snapshot and decoder test, matrix and FMULS checks, and Python bank relocation tests passed. The PSP toolchain compiled the main runtime, selected comparison builds and the optional hardware diagnostic source. [Raw per-window benchmark data](menu-expert-benchmarks.csv)

## Reproduction

Run from the review worktree with the generated translation, PSPSDK, emulator settings, and the previous prepared-glyph package staged locally. The benchmark log exporter retains each 15-frame interval for inspection. Assets, saves, packages and screenshots live under ignored build directories.

```sh
MKW_PSP_MENU_EXPERT_MODE=tls sh projects/psp/build-menu-expert-qa.sh
sh projects/psp/replay-menu-expert.sh build-psp/menu-expert-logs \
  control=build-psp/menu-expert-runtime/control \
  cpu=build-psp/menu-expert-runtime/cpu \
  all=build-psp/menu-expert-runtime/all \
  all333=build-psp/menu-expert-runtime/all333
python3 projects/psp/export-menu-expert-benchmarks.py build-psp/menu-expert-logs/*.log
```

Separate QA link modes are `timing`, `model`, `double` and `modeltls`. Use a distinct `MKW_PSP_MENU_EXPERT_DIR` for each. For ABI-matched fresh builds, run `projects/psp/build-menu-expert-full.sh` with `control`, `globals`, `pure`, `counts`, `compat`, `widen`, `ranges`, `glyph-quad`, `text-o2` or `fastcall-gx`. Use the existing generated input and appropriate locally staged service objects. Bank layouts changed across the full-rebuild variants, so keep each package's EBOOT, map and banks together. Local worktree experiments use the pre-existing boot and race source edits alongside these patches. The menu benchmarks should be interpreted within their matched pairs.


## Runnable full-render package

The measured package is `build-psp/menu-expert-focus-resident/timing-control`. It contains the matching EBOOT, map, banks, original local data links and QA markers. SHA-256 values follow.

| File | SHA-256 |
|---|---|
| `EBOOT.PBP` | `84eacfedf7c73b63e3393627b13e76bc78b82600c552f38916c43b218b82bf68` |
| `StaticR.map` | `2dba1655f2e18125f8ce6e3a4938c0a44462e6e68a9eca141c9550b3b5621570` |
| `StaticR.banks` | `4f4140f59984dd17fa0c88269fb0e311bd6a128bfcc67d5049224451caf472e5` |

The route starts with `qa-auto-confirm`, `qa-hold-section` set to `48`, and `qa-navigate-class`. The full-render changes use `qa-native-glyph-runs`, `qa-clock-333`, `qa-bypass-class-models`, `qa-menu-atlas-cache`, `qa-validate-menu-atlas`, `qa-compact-menu-atlas`, `qa-batch-gx`, `qa-async-flip`, `qa-light-menu-metrics`, `qa-cache-menu-raster`, and `qa-menu-scanout-map`. The model probe counts submissions on the stock path. No class-layout bypass is present in the full-render package.

```sh
sh projects/psp/replay-menu-expert.sh build-psp/expert-recheck \
  current=build-psp/menu-expert-focus-resident/timing-control
python3 projects/psp/report-menu-fps.py build-psp/expert-recheck/current.log \
  --start 105 --end 150 --phases
python3 projects/psp/report-menu-fps.py build-psp/expert-recheck/current.log \
  --start 150 --end 345 --phases
```

To rebuild the last link experiment, combine the existing menu-resident list from the staged build with `menu-class-navigation-resident.txt` and pass it as `MKW_PSP_MENU_RESIDENT_LIST`. Use the previous staged full-pure/compact package as the template. The fixture requires local generated code, the PSP toolchain, the game data and the PPSSPP benchmark configuration. Package hashes identify the exact measured binaries from the local snapshot, which included earlier independent boot and race work.
