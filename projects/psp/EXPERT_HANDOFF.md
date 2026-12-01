# Read-only PSP performance review

**Date:** 1 December 2026
**Review branch:** `codex/psp-expert-review`
**Priority:** Explain why Select Class runs at about 3.4 FPS and identify the architectural changes most likely to deliver at least 15 FPS.

## Brief for the reviewer

Work read-only. Inspect the branch, benchmarks, profiler hooks and relevant external sources. Return a written review with source locations, evidence, proposed architecture and a staged measurement plan. Leave files, builds, packages, branch state and devices as provided. The author can run new experiments from your measurement plan.

Select Class is a basic 2D menu with three choices, labels, a highlight and a changing description. **15 FPS is the minimum acceptable sustained result**, equivalent to **66.7 ms per fresh presentation**, during both settled idle and repeatable navigation. Our best verified full-render navigation result is roughly **291 ms per presentation in PPSSPP**. That is a **4.36× throughput gap**, or about **224 ms per frame to remove**. The eventual acceptance target is the physical PSP. The current evidence is emulator timing.

Start from the design and implementation practices in existing PSP games and ports. Compare code paths directly wherever source is available. The review can propose a substantial rewrite of a rendering subsystem, data pipeline or CPU/GE interface if that is what the budget demands. Use the existing game and assets as the project boundary. Explain how a replacement would get live state from the game and preserve input, navigation, animation, Back, page transitions and race setup.

## Measurements to explain

| PPSSPP workload | Full-render FPS | Wall ms per fresh presentation | Evidence |
|---|---:|---:|---|
| Historical automated route, presentations 150–195 | 1.915 | 522.3 | Older package and mixed-page workload |
| Settled Select Class, first clean 50cc control | 3.153 | 317.2 | Section `0x48`, visible Select Class, no bank loads in the measured interval |
| Select Class idle, matched ABBA controls → prepared glyph runs | 3.155 / 3.147 → 3.450 / 3.453 | 317.3 → 289.7 | Same executable and assets. Presentations 105–150 |
| Select Class navigation, matched ABBA controls → prepared glyph runs | 3.121 / 3.121 → 3.445 / 3.430 | 320.4 → 290.9 | Presentations 150–345. 50cc → 100cc → 150cc → 100cc → 50cc |
| Settled Select Class with picture and text managers bypassed | 4.997 | 200.1 | Missing artwork. Diagnostic only |

[Batched-run results, hashes, captures and reproduction notes](MENU_OPTIMIZATION.md#prepared-glyph-runs-on-select-class) · [Committed 15-presentation timing samples](menu-glyph-runs-benchmarks.csv) · [Earlier architecture and hardware review](NATIVE_PORT_REVIEW.md)

The pre-batching diagnostic measured roughly **249 ms inside the scene** and **32 ms inside native submission**, with overlapping timers. An exclusive call-site profile measured **81 ms** in the per-glyph routine including its descendants, **45 ms** in picture management including unprobed descendants, and **29 ms** in recursive pane transforms. A separate call-site diagnostic measured **59 ms in `RendererMenu::DrawModels`** on the settled 2D page. The two `80565DA0` calls together took **4.3 ms**. Treat these figures as leads from separate diagnostic runs. Establish a new exclusive budget before adding them together or estimating savings.

The prepared-run experiment bypasses **216 translated glyph calls per steady frame**, cuts idle native draws from **319 to 122** and saves about **30 ms** of wall time with the complete menu visible. Earlier per-glyph wrappers had negligible FPS effect. All **4,410** sampled stationary local/world matrices were bitwise identical, and **99.3% local / 97.4% world** matched during navigation. The older no-native-draw route still spent about **210 ms per presentation inside scene draw** in its final interval. These results suggest there are several large CPU-side costs upstream of GE submission. [Exclusive profiles, stability data and diagnostics](MENU_OPTIMIZATION.md#where-the-remaining-time-goes) · [Model call-site profile](MENU_OPTIMIZATION.md#renderer-call-site-profile)

## Reference implementations

| Reference | Code to compare | Review question |
|---|---|---|
| Wagic, native PSP homebrew | Its font loop updates a texture rectangle per glyph. Native `RenderQuad` uses PSP vertices, cached texture binding and direct `sceGuDrawArray`. | How short could our text and picture path become if it started from decoded pane and glyph data? [Font loop](https://github.com/WagicProject/wagic/blob/f71bffd65739f83a920d5ba2209e396afcc9b9d8/JGE/src/JLBFont.cpp#L198) · [PSP backend](https://github.com/WagicProject/wagic/blob/f71bffd65739f83a920d5ba2209e396afcc9b9d8/JGE/src/JGfx.cpp#L542) |
| Super Mario 64 PSP source port | The port uses original text APIs, caches converted textures and accumulates compatible triangles for submission. | What is the earliest boundary where we can retain original menu logic and give the PSP backend larger batches of prepared data? [Options text call](https://github.com/z2442/sm64-port/blob/653db7488cf1ea0ae60e4130709ef23882fef268/src/game/psp_options.c#L1502) · [Triangle flush](https://github.com/z2442/sm64-port/blob/653db7488cf1ea0ae60e4130709ef23882fef268/src/pc/gfx/gfx_pc.c#L924) · [Texture lookup](https://github.com/z2442/sm64-port/blob/653db7488cf1ea0ae60e4130709ef23882fef268/src/pc/gfx/gfx_pc.c#L1150) |
| Mario Kart 64 PSP and PSPSDK | The kart port documents PSP-specific subsystems. PSPSDK exposes the GE command and memory interface. | Which choices around asset preparation, GE transforms, draw lists, synchronization and memory are transferable to our menu? [MK64 PSP](https://github.com/beckerd/psp_mk64_portable) · [PSPSDK GU API](https://pspdev.github.io/pspsdk/group__GU.html) |

The external projects are source examples. We have no matched FPS measurements for them.

## What the written review should answer

1. **Trace a real idle frame.** Follow section update, `RendererMenu::Draw` (`8059F508`), `DrawModels` (`8059ED68`), pane/layout preparation, text/picture/material work, guest memory and translated dispatch, then GX lowering, GE submission and presentation. Explain what DrawModels does on Select Class, what actually renders, what mutates game state and what the existing measurements leave unknown.
2. **Rank the biggest wins against 66.7 ms.** Compare extending the current compatibility renderer, moving the 2D presentation boundary upstream, and a larger native PSP menu renderer fed by the existing game. Show an estimated residual budget for each credible design, the measurements behind it and its failure modes. Look for work that can leave the frame entirely, including off-line asset conversion, static layers and unused 3D passes where evidence permits.
3. **Make it PSP-specific.** Discuss GE versus CPU work, PSP-ready textures and vertex data, material reduction, painter order, buffer ownership, command-list synchronization, RAM/eDRAM limits and memory handoff to racing. Explain which practices from the reference games apply to this port's workload.
4. **Propose a decisive experiment.** Name the first code boundary to replace, the data and state it must preserve, and what will demonstrate that it removed upstream work. Define matched idle and navigation workloads, fresh presentations, transition timing, verification captures and a physical PSP check once startup permits it. Surface any gaps that need a new trace.

The branch contains QA source and retained findings. EBOOTs, game data, generated translations, full logs and local captures live in ignored build directories. The committed CSV carries the timing samples needed to check the decisive comparison without those artifacts. The candidate was verified through Back to Select Licence. Held repeat, settled class re-entry, race handoff and physical PSP performance remain open.
