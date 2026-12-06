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
