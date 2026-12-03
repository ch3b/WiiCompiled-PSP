# Agent 4 · Roster and field memory

Working tip `4dc7afe0` on `codex/psp-gameplay-roster`. Recovery branch
`codex/psp-handoff-agent-4` preserves the experimental cap-four edit,
two previously untracked index sources and the EDRAM HUD overlay.
The working selector uses cap five.

- Host checks covered 288 bank pairs across four courses. Separate
  `4e09b5b0` PPSSPP fixtures at 333 MHz showed 12 ordered render slots,
  a mixed 150cc lineup and pause/resume at 59.957 FPS median. They do
  not verify active 12-racer CPU driving or physical PSP behavior.
- Cold Farm stopped after Farm actors loaded and before a Lakitu result.
  A leaderboard-atlas allocation is one possible earlier GP transition
  limit. Arena free-space samples alone do not identify the failed call.
  A smaller physics reserve and scratch release need direct measurements.
- Next, coordinate one instrumented 12-racer diagnostic with Agents 1
  and 5. Preserve the whole course reservation and record allocation
  state at the actor and leaderboard boundaries.
