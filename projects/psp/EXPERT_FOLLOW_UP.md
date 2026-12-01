# Select Class follow-up benchmarks

The target is a visibly correct Select Class menu at **15 fresh FPS**, or **66.7 ms per presentation**, at idle and during navigation. The earlier prepared-glyph package reached about **3.45 FPS** in PPSSPP. The new tests hold the same class menu, advance focus through 50cc, 100cc, 150cc, 100cc and 50cc, and exercise Back to Select Licence. The timing windows are presentations 105–150 and 150–345. Physical PSP startup and racing have their own test routes.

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

The runtime sequence was control, CPU slot, four slots, 333 MHz, four slots, CPU slot, control. The 333 MHz navigation run showed more interval variation than idle, so the separate model pair uses its own clock-matched control. Inspection of captures verified the visible highlight and description changes during the four-slot run. The model pair's settled 50cc captures show the same artwork. The layout bypass leaves a blank screen, but retains guest update and presentation. It averaged **22.3 ms of guest busy time**, including **8.3 ms of section update** and **3.6 ms of scanout**. The following phase can spend about **44 ms on keeping the menu visible**, after the measured non-layout work, if presentation is to meet 15 FPS. At the current model-skip timing the full menu needs about **14 ms less guest busy time**, plus headroom to catch vblank consistently.

## Runtime experiment

The QA link wrapper intercepts external Allegrex toolchain calls to `__emutls_get_address` in both banked and resident code. A runtime marker selects which four guest-scheduler slots use a cached pointer to their existing TLS storage. Fiber context switches continue using that same storage. Mask 1 selects the CPU-context pointer, mask 2 selects the translated execution address and mask 4 selects the two guest floating-point mode fields. The four-field mask is 7. The same executable supplies the off, mask 1, mask 7 and mask 7 at 333 MHz runs.

The initial control recorded roughly **18,100 wrapped lookups per idle frame**. About **3,740** were for the CPU-context pointer, **5,840** for the translated execution address and **6,890** for the two floating-point fields. The mask-7 candidate avoided approximately **16,100 lookups per idle frame** after warming. The initial matched run reduced inclusive scene time from **219.6 to 112.8 ms/frame**, section update from **22.7 to 12.6 ms/frame**, and kept native submission near **26 ms/frame** and **122 draws/frame**. This directly tests the expert's runtime diagnosis. The older PC-sampler share can remain a qualitative lead.

The wrapper includes a branch, descriptor tests and dynamic counters. Compare its variants using the wrapper-off-marker control from the same binary. Use the rebuild with actual globals to estimate the gain in a package without the wrapper. The four verified fields are behind `MKW_PSP_SINGLE_GUEST_THREAD`, with both generated and resident units compiled consistently. The scheduler and callbacks that execute translated guest code run on the same PSP thread. Diagnostics that sample that thread capture its state addresses from the owner. Other runtime TLS stays thread-local.

## Display and renderer experiments

- **Display timing.** `vblank_wait` and `vi_sleep` are accumulated separately. `guest_busy` is guest interval minus the measured display and scheduler waits. GPU wait remains visible separately since it can be nested inside scene draw and is part of the CPU/GE critical path. Host wall FPS comes from PPSSPP log timestamps. The opt-in `qa-async-flip` fixture confirms the previous page latched before recycling its buffer and counts completed flips. It observes a latch on the following submission, so asynchronous window boundaries can shift by a presentation.
- **Model pass.** The original indirect call in translated `RendererMenu::Draw` is timed when it resolves to `8059ED68`. Counters record native draw submissions inside the call and skips on the QA path. The `qa-bypass-class-models` probe is scoped by section and top-layer page, and the `qa-bypass-class-layout` experiment bypasses the two section-draw calls under the same condition. The layout bypass is a missing-art diagnostic. The model bypass still needs a check that driver and kart previews initialize correctly before it can ship.
- **GX state setters.** A rebuild isolates the effect of omitting the nonvolatile register guard and TLS lookup for setters that only modify native GX state. The experiment leaves GX begin, draw-done and texture setup in their original guarded paths. The ordered batching control remains available as a runtime marker. Release pipelines should use a measured hardware result for command-list and cache policy.
- **Floating point.** The final-link diagnostic can count external calls to the software double arithmetic helpers and single/double conversions. It also measures 10,000 real TLS lookups in a standalone loop. Intra-libgcc calls may be hidden from wrapping. The dispatch-counter build records direct, indirect call and indirect jump events, and the compile-time native subset of direct calls. These instrumented binaries are diagnostic controls.
- **Retained DrawSelf.** Before choosing retained list replay, measure the residual when the original class layout draw is bypassed. A reusable pane program must preserve the incoming and outgoing GX state, track texture generations and lifetimes, and validate the animated transforms, alpha, clipping and visible text. Matrix-only stability data underestimates that validation cost. Preserve prepared glyph runs until a wider retained renderer actually reduces the frame budget.

## Hardware and crash evidence

The attached macOS crash occurred on November 30 in PPSSPPSDL 1.20.4. The host `EmuThread` took an invalid memory access from an unsymbolicated frame below `MIPSState::RunLoopUntil`. The report contains no guest EPC or bank map. That signature alone cannot distinguish an emulator memory/JIT problem from a bad memory access in translated code, or explain the PSP-2000 startup failure. If it reproduces, capture the final in-game checkpoint and run the same package with fast memory disabled as a separate diagnostic. Keep diagnostic configuration out of the timed A/B.

For the PSP-2000, the opt-in `qa-bank-pre-read-cache` marker writes back and invalidates the destination range before reading executable code. The existing post-relocation cache operations still run. `MKW_PSP_QA_BANK_CANARY=1` captures the original banked caller's return address and instruction words before acquisition, then checks them after acquisition and before return. `qa-boot-heap` records libc heap and kernel partition measurements separately. Boot sampler builds persist host context allocation failures. The `qa-buffer-boot-trace` marker batches epilogue records and flushes at the known return checkpoints, the first frame or an exception caught by startup. A hard crash between flushes can leave the last records in RAM. These are diagnostic tools. The attached host crash does not validate any of these hardware hypotheses.

The fixed arena proposal depends on the bank layout. The existing constructor uses equal-size, 64-byte-aligned slots sized to the largest bank. The menu run's 229,376-byte slots require 5.25 MiB for 24 slots. The local 144 KiB race build has 147,456-byte slots and needs 3.375 MiB for 24 slots. A 3–4 MiB arena is feasible with the latter layout if the real hardware has that contiguous space at handoff. A smaller arena on the former layout would require different slot sizing or fewer live banks. Neither case validates how many simultaneous leases racing needs.

The packer already contains the reused MIPS LO16 relocation fix from `19008e3` and a regression test. Continue separating hardware exception capture, startup tracing, race bank allocation and race TEV diagnostics from menu acceptance.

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

Separate QA link modes are `timing`, `model`, `double` and `modeltls`. Use a distinct `MKW_PSP_MENU_EXPERT_DIR` for each. For ABI-matched fresh builds, run `projects/psp/build-menu-expert-full.sh` with `control`, `globals`, `pure` or `counts`. Use the existing generated input and appropriate locally staged service objects. Bank layouts changed across the full-rebuild variants, so keep each package's EBOOT, map and banks together. Local worktree experiments use the pre-existing boot and race source edits alongside these patches. The menu benchmarks should be interpreted within their matched pairs.
