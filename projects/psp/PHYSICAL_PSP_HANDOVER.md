# Physical PSP handover

Checkpoint saved on 1 December 2026. Menu optimization is paused at review commit `7fd35a31a253143b54619ba719db0a01a0de7d74`. The full-render Select Class package reached 15.244 and 15.254 FPS idle and 15.220 and 15.199 FPS navigating in PPSSPP at 333 MHz. The route was verified through Cup selection. The report includes each experiment, raw timing windows, package hashes and remaining limitations. The physical PSP has yet to reach a playable menu in the recorded tests. [Expert follow-up](EXPERT_FOLLOW_UP.md) · [Raw benchmarks](menu-expert-benchmarks.csv) · [Boot and race history](PORTING_STATUS.md)

## Prompt to paste into a new chat

> Focus exclusively on getting WiiCompiled PSP to boot and respond to input on my physical PSP-2000. Work in `/Users/cameronhb/.codex/worktrees/psp-upstream/Wiicompiled` on `codex/psp-expert-review`. Verify the branch, inspect the dirty diff, and preserve the existing uncommitted boot and race work. Use a separate ignored directory for your builds and logs. Menu performance and the independent race investigation are paused.
>
> Start with the end of `projects/psp/PORTING_STATUS.md`, the hardware section of `projects/psp/EXPERT_FOLLOW_UP.md`, and `build-psp/psp-fiber-c-entry-probe/physical-latest.log`. Check whether newer physical logs exist and identify the exact installed package before drawing conclusions. The recorded PSP passed the assembly round trips and the normal trampoline's returning C sentinel and kernel-timer tests on the real heap-backed stack. The log stopped after the timer returned and before a persisted checkpoint from the real guest fiber. PPSSPP passed these probes and produced frame one. Follow the real entry through guest context loading, interrupt restoration and translated dispatch. Treat the last persisted log as a boundary, since a shutdown can also prevent later records from reaching storage.
>
> Identify the firmware, launcher, PSP model and installed build where available. Keep `EBOOT.PBP`, `StaticR.map` and `StaticR.banks` from the same build and record their hashes, plus relevant asset and QA settings. Preserve and back up the card's existing files, saves and logs before any deployment. If access to the PSP or an on-device action is needed, prepare and smoke-test a diagnostic package first, then ask me for the exact physical step needed. Keep a rollback package available.
>
> Prefer an actual hardware exception capture with PSPLINK if the current setup supports it. Record EPC, Cause, BadVAddr, register and stack state, and map the failure through the resident image or loaded bank. If that is unavailable, use a small set of low-overhead checkpoints along the real thread path. Distinguish stack, register, executable-cache and allocation hypotheses with one controlled change per attempt. Existing opt-in tools include `qa-boot-heap`, `qa-bank-pre-read-cache`, `qa-buffer-boot-trace` with the boot sampler, and the compile-time bank return canary. Pick probes based on the failure evidence and keep the failing comparison package intact.
>
> The hardware milestone is two cold boots from the normal launcher, a real rendered menu, and visible response to manual directional input, Confirm and Back. Carry the test from first frame through those checks. Record every attempt, its package hashes, its last checkpoint and its outcome in a dedicated hardware log or Markdown file. If the device is unavailable or a run fails, report the furthest verified milestone and the single best next diagnostic. Keep emulator results identified as emulator results. Once hardware menu boot and input are repeatable, report the exact working package and pause for review.

## Gameplay workstreams

Use five dedicated Sol assignments. Keep their ownership stable across turns
and report each assignment separately. Run the work in waves because this
chat can run three workers alongside the main agent.

1. **CPU and AI** — Own driving behavior, race progression, finish order and
   results placement. Start with the local WiiCompiled reference and a
   like-for-like 50cc Grand Prix trace for Luigi Circuit.
2. **Items** — Own pickup, roulette, use, hits, rival interactions and
   item-specific FX. Verify live use and the resulting state change.
3. **Race FX and animation** — Own idle exhaust, rev and launch cues, chassis
   and driver movement, wheel and body steering, drift and contact effects.
   Check the existing animation and effect data and an observable race before
   changing native code.
4. **Characters and vehicles** — Own selection-to-race consistency, loaded
   character and vehicle data, handling stats and model bindings. Verify that
   the race actually uses the pair selected in the menu.
5. **Grand Prix UI** — Own pause, finish, results and their controls. Compare
   the current screens with the local reference and verify the live flow
   from the race back to the menu.

Each worker starts with the existing code and reference evidence. Record the
starting gap, the source or trace that establishes it, and the in-game check
that will close it. Avoid guessed timings and mechanics. Keep fixes native to
PSP and work with the assets already integrated into the port. Verify normal
input and visible behavior alongside the roughly 60 FPS PPSSPP regression
target. Record physical PSP results separately when hardware is available.
Keep package and renderer tuning tied to an identified gameplay blocker or a
measured performance regression. Completion belongs to each workstream's
in-game checks.
