# Agent 2 · Items

Working tip `69a8e65d` on `codex/psp-gameplay-items`. Recovery branch
`codex/psp-handoff-agent-2` includes the private contact helper, hull
adapter and staged Banana renderer sources under `recovery/agent-2/`.

- At PPSSPP 333 MHz the controlled Banana award reached real box pickup,
  Triangle roulette stop, attach, release and rear landing. The visual
  package `5eaad3db` held 59.9567 FPS median over eleven moving windows,
  with two slower capture windows. The live displayed render showed
  black overlay corruption. The alpha-clear replacement `69c612fd`
  compiled and its manifest verified. It has no visual runtime result.
- The host contact oracle matched 46,912 decisions and 4,080 protection
  transitions, and the hull prototype linked for Allegrex. Live impact,
  removal and attribution remain open. No stationary hull accessor
  already existed in the native code.
- Next, replay the alpha-clear replacement with actual emulator-window
  captures, then test contact binding separately.
