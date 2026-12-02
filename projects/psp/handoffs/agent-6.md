# Agent 6 · Pre-race menus

Working tip `c2f26c51` on `codex/psp-pre-race-visuals`. Recovery branch
`codex/psp-handoff-agent-6` restores the unverified Driver patch and its
new cooker as normal Git files. It also preserves the source navigation
oracles and replay scripts under `recovery/agent-6/`.

- Consolidated build `87f3af1c` verified Circle Back, disabled non-GP
  controls, fresh and occupied Licence and Luigi race handoff at 333 MHz.
  Main, Single Player, Class and Driver held 59.940 FPS in PPSSPP.
- The Driver layout and PAL slot candidate `a1369a42` linked and
  passed ASan/UBSan over 6,400 host cases. It still needs a live two-,
  three- and four-column replay. The original selected character, bike
  or kart and trophy models require further binding.
- On physical `32914029`, Main and Single were about 15 FPS over
  PSPLINK. The streaming versus held-frame comparison is staged and
  passed its emulator smoke, but has not diagnosed the hardware.
- Next, run the exact Driver replay at 333 MHz for each layout with
  isolated saves. Confirm only valid visual slots resolve to PAL IDs.
