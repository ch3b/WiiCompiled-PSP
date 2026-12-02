# Native PSP rival and finish verification

The race build is based on `b6c66cfca43f18ef8defe2b7f6746e8603ac9df9` with the existing Kinoko patch chain applied to `f9585995f86a79eef40ec50f749ae265396544af`. The replay uses 50cc Mushroom Cup, Luigi Circuit, Automatic drift, Mario in Standard Kart M, and one Luigi rival in Standard Kart M. The human replay sends analogue and throttle input through the native controller path. The rival uses the route packaged in `rival.route`. No Time Trial ghost is present.

## Finish order

The local WiiCompiled PAL reference waits for the configured human entrant to finish in Grand Prix. A rival finishing first does not end the human's race. The reference ranks finishers by time and favors the higher slot on an exact tie. It also estimates finish times for outstanding racers when Grand Prix ends and updates cumulative cup points. See `build-psp/physical-hardware/ai-reference-analysis/SOURCE-CLOSURE.md` in the reference checkout, particularly the `GMDataGP::CanRaceEnd`, `RaceinfoPlayer::EndRace`, and `GMData::HandlePositionTracking` source audit.

The native patch in `kinoko-finish-latch.patch` stops checkpoint and lap updates for both slots once their individual race timer is valid. Its guard applies during the finish cue, when physics is still running. `KinokoDrive::ReadState` computes the final local place on the tick that first observes the finish and then preserves it. `preview.cpp` stops simulation and backlogged steps while drawing Results. The PSP build covers the two-place order and the local finish condition. Estimated times, full-pack ranking, and cup points are open. An equal-millisecond finish was reviewed in source only.

## Rival steering and item decision boundary

The packaged file contains 38 X/Z points along one closed path through the course data. Each tick the waypoint driver searches for the nearest segment, aims ahead on that route, and throttles according to steering angle. There is no separate branch choice, traffic policy, or recovery controller. The live samples show the rival traversing the course with no respawns. Both kart portraits and the rival appear in the captured race frame.

The local normal-menu WiiCompiled 50cc GP recording has 480 ticks per controller for 12 streams. It shows acceleration before GO and drift, trick, brief braking, and item inputs after launch. The native rival currently emits only throttle and horizontal steering during the racing stage. Start boost, drift and mini-turbo policy, tricks, path choice, traffic reactions, respawn recovery and item decisions remain open. The reference uses a 12-kart field. Its timings and control packets cannot be mapped directly onto the native two-kart fixture without matched racer state. See the reference checkout's `build-psp/physical-hardware/wii-reference-host/grand-prix-reference-run/wii-cpu-input.csv` and `build-psp/physical-hardware/item-fx-sol/runtime-trace-proof/README.md`.

The handoff for Items is the normal per-racer use-button bit in the controller packet. A future CPU policy should choose whether to press it from its own inventory and race context. Items should apply pickup, roulette, eligibility and use for that racer through its existing gates. The snapshot calls item simulation for slot 0, and the rival submits only the accelerate bit. Keep the two-kart Items patch independent, and use the stable racer index to address item state when expanding the field. A CPU use decision requires per-racer inventory and shared race RNG ordering. The captured input bit alone cannot establish why a use occurred, whether it was accepted, or how many RNG calls preceded it.

## Twelve-racer and contact audit

The original local reference separates kart-to-kart contact (`Kart::Collision::CheckKartCollision`, PAL `8056F7F0`), its force response (`Kart::Player::ApplyCollisionForce`, `80597D4C`) and collision effects (`Effects::Mgr::UpdatePlayerFromKartCollision`, `8067DA78`, and `Effects::Player::UpdateFromKartCollision`, `806A1660`). The native Kinoko checkout has track and object collision and vehicle-specific convex hulls. Its kart manager does not run a racer-pair collision pass. A larger roster alone would leave that gap.

Kinoko has room for 12 scenario entries, and its kart and item managers already iterate the configured count. The PSP controller holder, progress manager, drive wrapper, and rendering and HUD bindings in the snapshot each have one rival slot. The renderer reserves 816 KiB of its PSP EDRAM for the color and depth surfaces and loads overflow textures from main memory. The physics arena is 8 MiB. These are existing budgets. Heap high-water use, texture traffic, and per-frame geometry with a 12-racer field are unmeasured. No 12-racer or collision implementation is included in this verification.

## Reproduce

Build `build-kinoko.sh` against a private Kinoko checkout, then run `build-drive.sh` with `PSP_RACE_BENCH=1`, the local Mario archive in `PSP_MARIO_KART_ARCHIVE`, and the normal Luigi, course, Common and menu pack inputs described in the [native course README](README.md). The cooked `EBOOT.PBP` SHA-256 in this run is `bc4a8ea4ef51743ab58af5264def39d0ba27186a6ae012873827a2b83cd9b6d1`. The `rival.route` SHA-256 is `c5901fc99b3a9e6f9083b05f1e64399fbe04a1a8bbe7023e59fcfe0b8c4a370f`.

In a fresh run directory, copy the package and run the following. Use PPSSPP SDL 1.20.4 with a private memory stick and no save state. For macOS, the private copy of PPSSPP used its own bundle identifier and the corresponding `UserPreferredMemoryStickDirectoryPath` preference. Relative game paths resolve from the replay directory. The private config sets Vulkan, 2× internal resolution, frame skip off, auto frame skip off and fast memory off. The EBOOT requests 333 MHz. Set `CPUSpeed = 333` under `[CPU]` to lock it in PPSSPP 1.20.4. [PPSSPP config source](https://github.com/hrydgard/ppsspp/blob/v1.20.4/Core/Config.cpp#L364-L374)

```sh
cp rival.route qa-gp-route.bin
touch qa-gp-mario qa-gp-finish-flow
printf '\126\064\022\000' > qa-gp-rng-seed
SDL_AUDIODRIVER=dummy "$PPSSPP" -j --windowed "--appendconfig=$PWD/private.ini" "$PWD/EBOOT.PBP"
python3 /path/to/Wiicompiled/projects/psp/tests/check_rival_finish.py "$PWD" --expected-place 2
```

The rival-first replay logged `rival-finish` at 153,070 ms and local finish at 153,420 ms. Results opened and continued in second place with the same time. All four finish and Results samples held the recorded time, and the Results-only return window recorded zero simulation steps. The native menu drew a new interactive Licence frame. The app counted 9,196 race frames over 153.420 seconds of PSP time (59.940 FPS). The 153 racing samples ranged from 59.956 to 59.957 FPS. Other PPSSPP processes started during this replay, so these figures are preliminary for a standalone performance comparison.

The player-first replay added `qa-gp-launch` containing `105`. The benchmark held player throttle from that countdown tick through the race. The launch trace recorded boost without burnout. The player finished in 119,867 ms, the rival was still racing, and Results held first place and the same time through Continue and return to Licence. The checker passed in both orders and rejected altered time, rank, resumed physics and duplicate rival finish logs. The full logs, screen captures, package manifests and private configs are in the worktree's ignored `build-psp/ai-lane/rival-first` and `build-psp/ai-lane/player-first` directories.

The standalone `solo-333` run repeated the rival-first route with the 333 MHz lock and one PPSSPP process at every host poll from course load through Results. Across 601 polls the monitor saw one emulator. The two-kart race again logged 9,196 frames and 59.940 FPS on the PSP clock, with a slowest stage-2 sample of 59.956 FPS. From the first observed racing-window completion through the 153rd, the host monotonic clock recorded 9,120 further frames in 152.2412 seconds, or 59.905 FPS. The result, checkpoint and pose checks passed. Its files are under `build-psp/ai-lane/solo-333`. The process exited after the next interactive Licence frame.
