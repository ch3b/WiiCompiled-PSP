# Native PSP gameplay coordination

The five Sol chats share a Luigi Circuit 50cc Grand Prix target. Use the local
WiiCompiled build, source, and captured logs as technical reference. Compare
equivalent settings before treating a difference as a defect. Keep the
existing standalone PSP runtime and the assets already integrated in the
port. Use the existing cooker and local source inputs for those assets. Keep
new fixes native to PSP, with stable memory use, bounded per-frame work,
and existing GU/VFPU rendering conventions. The assignments cover
maintenance and verification of the port. Exact recreation of commercial
game code, screens, or assets is outside their scope.

## Shared baseline and testing

- Work only in your chat's Git worktree and keep changes on its own branch.
  Record the starting revision and list the files changed. Leave the shared
  source checkout and all other worktrees untouched.
- Read the handover in this directory and inspect the current implementation
  and relevant evidence before editing. Report the source or trace, what the
  user sees, and how to reproduce it. Avoid guessed timings and substitute
  behavior when the reference is unclear.
- Shared reference and dependencies are under
  `/Users/cameronhb/.codex/worktrees/psp-upstream/Wiicompiled`. Treat that
  checkout, its `Assets`, `generated`, and `build-psp/physical-hardware`
  as read-only inputs. Build and keep logs, test markers, PPSSPP screenshots,
  and local fixtures in an ignored directory in your own worktree.
- Local dependencies include the PSP SDK under the reference checkout's
  `build-psp/pspdev`, the cooker virtual environment and ABMatt under
  `build-psp/physical-hardware/vehicle-preview-tools`, and the menu packs
  at `build-psp/physical-hardware/menu-agent/authored`. Use a separate
  Kinoko checkout and output when applying the PSP patch chain. Borrow a
  reference library only if it matches your source and patch set.
- Launch your own PPSSPP process from your private run directory using its
  specific `EBOOT.PBP` and a private `--appendconfig=` file. The reference
  preset is `build-psp/physical-hardware/luigi-preview.ini`. Keep each test's
  working directory and any save state or memory stick directory isolated.
  Verify the save path if a test needs it. Use targeted input by process ID
  where possible. Leave global settings and other PPSSPP processes alone.
  Schedule comparable FPS measurements without another emulator competing
  for host resources. Physical PSP and PSPLINK belong to the integration chat.
- Use normal controls where practical and record emulator clock, test route,
  exercised behavior, FPS windows, and the exact build. Aim for about 60 FPS
  in the 333 MHz PPSSPP reference replay and report dips. A passing FPS result
  does not close a behavior or visual gap. Distinguish host unit checks,
  emulator runs, and physical PSP runs.

## Ownership and handoff

| Chat | Owns | Coordinate before touching |
| --- | --- | --- |
| CPU and AI | Rival input, race progression, finish ordering and placement | Item AI hooks, effect cues, and shared Kinoko or race-renderer changes |
| Items | Pickup, roulette, use, item responses and item-specific effects | CPU use decisions, general race effects, and shared simulation integration |
| Race FX | Vehicle and driver motion, idle and launch, drift and contact effects | Item FX, mesh bindings, and shared renderer entry points |
| Characters and vehicles | Packaged roster, selection-to-race binding, stats and model hookup | Kart cooker formats, race bootstrap, and selection UI shared with Grand Prix UI |
| Grand Prix UI | Pause, finish, Results and their controls | Finish state from CPU, selection UI, and shared renderer entry points |

Keep edits within the owned path. For a crossing change, give the integration
chat the affected files, contract, and proposed order before editing shared
code. Keep changes reviewable as a small branch or patch. Report test paths,
revision or diff, known gaps, and any shared-file follow-up. Do not merge
another chat's branch, deploy, or alter the integration worktree yourself.

The integration chat owns cross-workstream decisions, merges, combined
PPSSPP runs, and physical PSP builds and testing. No workstream is done
until its specific behavior and visual checks pass or its remaining gap is
explicitly documented.
