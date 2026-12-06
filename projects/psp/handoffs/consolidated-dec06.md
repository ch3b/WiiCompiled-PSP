# PSP consolidated checkpoint, 6 December 2026

The 450-file package was built from `ecbbbf06` with PSP SDK v20261202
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

An occupied 50cc Mushroom Cup ran to completion in PPSSPP at 333 MHz
using regular inputs and a normal, unpinned lineup. Rank E persisted
after a cold restart. Finishing 12th earned no trophy. The replay
verified the save checksum, byte-identical finish/restart files and
unchanged unrelated Licence bytes.

EBOOT SHA-256
`07660554d404812c5c9ea0a393a45ec08b1d0000b4163712e536f87d65a9a9d7`.
Package manifest SHA-256
`df173b0b62ae0672a6ee9bf62317235ac2017c41718aa98aa6e09693cdc54614`.

Trophy persistence, higher-class awards, other roster seeds and
physical PSP verification remain open. The award writer leaves the
record unchanged when unresolved merit counters could alter the rank.
The standalone exhaust update, near-box diagnostic renderer and
physically unmeasured collision optimization remain separate.
