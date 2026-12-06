# WiiCompiled PSP handoffs

The [6 December consolidated checkpoint](consolidated-dec06.md) is the
current shared PSP build. See also the [4 December baseline](consolidated-dec04.md).
The lane notes retain their original test context.

Start with the lane note below. Each recovery branch preserves a published
checkpoint plus selected local native source and reproduction scripts. These
are snapshots for inspection and recovery. Resume from the verified lane
tip if you need the last working configuration. Inspect and port the
individual recovery changes before integrating them.

| Agent | Area | Notes | Recovery branch |
| --- | --- | --- | --- |
| 1 | CPU and kart contact | [Agent 1](agent-1.md) | `codex/psp-handoff-agent-1` |
| 2 | Items | [Agent 2](agent-2.md) | `codex/psp-handoff-agent-2` |
| 3 | Race FX | [Agent 3](agent-3.md) | `codex/psp-handoff-agent-3` |
| 4 | Roster and field memory | [Agent 4](agent-4.md) | `codex/psp-handoff-agent-4` |
| 5 | Grand Prix UI | [Agent 5](agent-5.md) | `codex/psp-handoff-agent-5` |
| 6 | Pre-race menus | [Agent 6](agent-6.md) | `codex/psp-handoff-agent-6` |
| 7 | Courses | [Agent 7](agent-7.md) | `codex/psp-handoff-agent-7` |

Fetch the required recovery branch from the project fork and use Git to
compare it with the working tip named in the lane note. The recovery
copies inside `projects/psp/handoffs/recovery/` are outside the build.
Some diagnostic scripts still refer to the original workspace. Set up
the local assets, SDK and generated fixtures before running them.

Use the supplied WiiCompiled checkout and original asset tree as local,
read-only reference inputs. Original assets, saves, raw captures, generated
data and binaries are supplied locally. This handoff adds documentation
only to the consolidated branch. Its last tested product code was
`87f3af1c`. Both fresh and occupied Grand Prix routes passed in PPSSPP
at 333 MHz. The physical build remained at the older `32914029` test
when PSPLINK last responded. Reserve emulator, desktop and hardware
slots through the coordinator before launching.
