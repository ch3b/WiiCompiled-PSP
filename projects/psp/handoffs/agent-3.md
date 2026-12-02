# Agent 3 · Race FX

Working tip `7232208b` on `codex/psp-gameplay-race-fx`. Recovery branch
`codex/psp-handoff-agent-3` restores the sampler edits and preserves
selected driver pose, bike and slipstream source and extraction scripts.

- PPSSPP at 333 MHz verified corrected idle billboard size, a four-particle
  launch pulse and ordinary right steering/drift in `fdf7b603`, median
  59.957 FPS. Reference screenshots still differed in opacity and camera.
  The later one-channel rounding correction compiled and passed host
  arithmetic checks. Its exact build `6e7455b6` has no emulator replay.
- Continuous driver/pose and bike checks are host evidence. The slipstream
  logic has no live charge/release state producer in the current field code
  and its material texture transforms still need a native binding.
- Next, use a granted desktop reference slot for the prepared driver clip
  selector and bike handle trace. Recreate generated oracle code locally
  using the supplied source.
