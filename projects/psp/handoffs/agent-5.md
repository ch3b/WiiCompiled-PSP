# Agent 5 · Grand Prix UI

Working tip `5574b86c` on `codex/psp-grand-prix-ui`. Recovery branch
`codex/psp-handoff-agent-5` preserves the lighting and lap research
source and relevant replay scripts.

- Standalone `8304ec6b` at PPSSPP 333 MHz passed ordinary Gorge fall,
  shutter, and recovery with median 59.957 FPS. Shutter closed, checkpoint
  snapped under black, shutter opened, then rescue ended. The authored
  shutter requires a locally cooked `wipe.ui`. The consolidated shutter
  draft linked but its replay missed the cliff. It was not integrated.
- The cloud remains brighter than the supplied desktop reference. Light
  map readback and an original 16:9 paired capture are pending. The lap
  signs were cooked on host. Live native event binding is pending.
- Next, capture the supplied 16:9 Gorge reference with a reserved desktop
  slot. Coordinate changes to the leaderboard loader before integrating
  field memory or results diagnostics.
