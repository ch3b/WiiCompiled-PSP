# Agent 7 · Courses

Working tip `990fe714` on `codex/psp-gameplay-courses`. Recovery branch
`codex/psp-handoff-agent-7` restores the unverified Gorge renderer,
including the new pose patch, and preserves selected course replay tools.

- Farm/Gorge terrain fixes and the Farm mip update were published.
  The consolidated Farm moving A/B matched 59.957 FPS median with
  and without the mip upgrade at emulator 333 MHz. Four direct-course
  steering fixtures passed at that median. The course sweep remains 28/32.
- The exact Gorge mushroom and Goomba capture `23644a07` compiled and
  remains unrun. Farm mole trail contact and slowdown passed a host
  replay with original bike ghost 2. The physical and PPSSPP contact and
  particle visuals are pending. The grayscale boost-pad report is
  consistent with omitted color/indirect layers in a known material.
- Next, run the prepared 18-second Gorge actor PPSSPP test. Verify
  mushrooms and Goombas independently of the separate Farm bike probe.
