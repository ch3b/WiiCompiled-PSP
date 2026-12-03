# Agent 1 · CPU and kart contact

Working tip `0bd715f8` on `codex/psp-gameplay-rival`. Recovery branch
`codex/psp-handoff-agent-1` includes the saved verification notes, private
native CPU implementation, and selected field fixtures and replays.
Historical snapshots have suffixes `8ef9f7b7`, `7312d59b`, `a1047b77`,
and `e7fd8066` after `codex/psp-handoff-agent-1-`.

- Controlled PPSSPP contact fixtures at 333 MHz verified paired contact
  force, a near miss, cooldown, launch action 6 and crush action 13.
  The standalone route, steering and drift checks compiled for Allegrex
  and covered 9,664 host route transitions. Live CPU binding remains open.
- Cold Farm `2497e1ca` assembled 12 physics slots and loaded Farm actors.
  It stopped before the Lakitu load result and the first frame. Luigi
  finished in a separate fixture but returned from legacy Results before
  Farm. The leaderboard atlas allocation is a hypothesis. Build manifests
  and package assets must be regenerated using the supplied local inputs.
- Next, reproduce the original AI callback and route input on the desktop
  reference, then bind it to a stable native opponent slot. Coordinate any
  field memory or results-layer tests with Agents 4 and 5.
