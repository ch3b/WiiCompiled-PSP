# PSP consolidated checkpoint, 6 December 2026

The 450-file package was built from `a5667c2f` with PSP SDK v20261202
and Kinoko `f9585995`. It adds a persistent 12-racer roster and an
exact-size course index on all four Mushroom Cup tracks, guarded 50cc
award saving, Star and Mega local sound routing, Mushroom dash audio
and ring/spark/turbo effects, and the distant item-box mip chain.

For a normal build, enable `PSP_KART_BANK=1`, `PSP_ORDERED_GP=1`,
`PSP_GP_MERIT_HOOKS=1`, `PSP_FARM_ACTORS=1` and `PSP_GORGE_ACTORS=1`.
Set the merit flag when building both Kinoko and the drive. Use the
locally cooked menu packs and item resources, including the two dash
banks, six Mushroom effect files and the distant item-box bank. The
consolidated native cooker supports legacy distant banks and produces
ordered indexes for the three successor courses. Keep benchmark and
direct-course modes disabled for normal play.

The first round now allocates the exact course payload before reserving
physics. In a normal-input PPSSPP run at 333 MHz with a live lineup seed,
all four Mushroom Cup races completed with a 12-racer field. The player
won with 60 points. Gold and two stars persisted through a cold restart.
The replay verified the save checksum, byte-identical finish/restart
files, and unchanged unrelated Licence bytes.

EBOOT SHA-256
`7037c84bb1b557012672a4925768912f96ba71115c8d6c5049220a88669007af`.
Package manifest SHA-256
`17fcaeee66ba0fcd2ae82f441a77f63b0fd9d351167487b136cb06f57a2843f4`.

Higher-class awards, other roster seeds, and physical PSP verification
remain open. The award writer leaves the record unchanged when unresolved
merit counters could alter the rank.
The standalone exhaust update, near-box diagnostic renderer and
physically unmeasured collision optimization remain separate.

## Shell update

`7d3b4e03` corrects the Green, Red and Blue shell body texture coordinates
and allows shell art to use the race heap when libc allocation fails.
Rebuild the three shell resources from the supplied local assets. The
450-file combined package verified all three models loaded and all twelve
racers moved through the normal Luigi Circuit start in PPSSPP at 333 MHz.
The complete held Green Shell was verified separately in the earlier
diagnostic with ordinary depth and stencil coverage.

Shell update EBOOT SHA-256
`10e93acec0919869ed1220367097de4640af8d6c1008639c1320f3411f2746d5`.
Manifest SHA-256
`d1b521c5c4368a21145d2c16d89aac842eb837ee50bc0b526c09a55c9a712056`.

## Inventory and Mega update

`a770cbb0` separates item inventory from attached actors and applies
the live Mega size to kart models and wheels. Rebuild Kinoko with the
updated patch list. The combined package uses the same 450 files and
reached the Luigi Circuit green flag at 333 MHz in PPSSPP with all
12 racers, normal throttle and a byte-identical occupied save. The
overlapping Banana/Mushroom sequence and Mega growth/restoration were
verified in separate targeted emulator packages.

Inventory and Mega update EBOOT SHA-256
`0f866008745225db307d2b8a97af23798dd464e51f0366b7b47ff99dc5508051`.
Manifest SHA-256
`dab4d0984447d9e11e3c8b0378f91c5caae4552958d371316b618f604d6c9f25`.

## Blooper update

`e2eda847` draws the original local-target Blooper attack and exit.
No package assets changed. Both forward-view poses were captured under
a controlled effect stimulus in a separate 333 MHz PPSSPP diagnostic.
The exact 450-file release package passed normal menu-to-race startup,
12-racer movement, and unchanged occupied Licence save verification.
Rear-view rendering, natural acquisition in the visual replay, audio
and physical PSP behavior remain unverified.

Blooper update EBOOT SHA-256
`8d6ed44947810ef7719694c650b15ada2a0e75f0f57f4e73865ca1f1a5769a9d`.
Manifest SHA-256
`baf57ecf905df0257ba0e02c9e7bf02ca8cc6b25b87adc928539385cadc9a1b0`.
