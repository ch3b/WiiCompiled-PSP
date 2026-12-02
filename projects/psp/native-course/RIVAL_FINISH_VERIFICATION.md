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

## Twelve-racer integration gates

The offline route audit ran the existing cooker against Luigi Circuit. All four closed paths accepted by the course links also meet the PSP loader's segment-length and point-count limits. Their packed assets total 1,216 bytes. The 38-point path is byte-for-byte identical to the verified two-kart package.

| Course groups | Points | Packed bytes |
| --- | ---: | ---: |
| 0 → 4 → 2 → 1 | 36 | 292 |
| 0 → 4 → 3 → 1 | 38 | 308 |
| 0 → 5 → 2 → 1 | 37 | 300 |
| 0 → 5 → 3 → 1 | 39 | 316 |

Reproduce each row with `python3 pack-bench-route.py /path/to/beginner_course.szs /path/to/output.bin 0 4 2 1` using the local course cooker environment and substituting the group numbers. Check the first little-endian word for the point count and the rest for finite X/Z coordinates. Validate every segment including the closing segment. This is asset validation. Only the 38-point route has a complete native replay in this workstream.

1. **Field size and finish.** Keep the verified two-kart package as the control. Drive the existing controller and progress APIs from stable slots, with the player in slot 0. Once the interface is agreed, check 1, 2, 4, 8 and 12 karts. Require one distinct starting position and one controller update per racer per simulation tick. Exercise a rival finishing before the player, the player finishing while other racers remain active, and a finish tie. Compare finish order and latched local Results against the native race log.
2. **Rival movement.** The four assets provide candidate lines. They do not establish distinct pacing or corner behavior. A live test should record each rival's path, segment, throttle, steering, speed and respawn transitions through the same 50cc race. Require observable differences in routes and corner-entry speeds and confirm that each path advances the checkpoint sequence. Preserve the prior two-kart replay inputs as the regression control.
3. **Racer contact.** Establish where the native per-vehicle hulls and kart dynamics can be reused. On a 12-kart field there are at most 66 unordered pairs per tick before distance and height rejection. Verify a side rub and a rear tap at racing speed, and a near miss with no contact event. Record positions and velocities before and after and check that persistent overlap does not emit a new presentation cue on every tick.
4. **Memory and frame time.** Measure physics arena headroom, loaded texture bytes in EDRAM and main memory, visible draw batches, command-list high-water usage, and frame time on the start grid and first bend with the pack visible. The 8 MiB physics arena, 816 KiB frame/depth reservation, 128-texture package limit and 4,096-batch package limit are existing constraints. Verify a complete standalone 333 MHz race near the two-kart baseline of 59.905 host FPS before promoting the 12-kart build. Short grid and corner runs can diagnose individual limits.

The current Roster release package contains seven model slots for six distinct drivers. It fits the cooker limits at 5,882,729 bytes, 60 texture records and 1,274 batches. Selecting all slots would put 1,246,336 of the available 1,261,568 texture bytes in EDRAM and leave 2,502,400 texture bytes in main memory. The verified two-kart package has the same estimated EDRAM residency and 848,640 bytes in main memory. These are offline estimates from the road-first texture placement rules. Texture traffic and frame time still require a live test.

Run `python3 projects/psp/tests/report_course_roster.py /path/to/course.psp --min-drivers 12` to check the asset prerequisite independently. A second vehicle for the same driver leaves the distinct driver count unchanged. The current Roster package fails the 12-driver gate.

CPU owns input, race progression, finish ordering and contact detection. The proposed shared handoff is a stable racer index, read-only model and race state for presentation, and a bounded stream of contact events for Race FX. Roster supplies and verifies 12 distinct packaged character/vehicle bindings. Grand Prix UI owns all-place HUD and Results support. Items owns per-racer inventory and use eligibility. Keep the existing two-kart Items patch independently verifiable. Integration must agree on the shared interfaces in `kinoko-drive.h`, `kinoko-drive.cpp` and `preview.cpp` before any changes land.

## Native racer-slot compatibility patch

`kinoko-racer-slots.patch` extends the existing native Kinoko pad and progress storage to the capacity already declared in `RaceConfig::Scenario`. It binds each active racer to the existing controller and checkpoint methods. Only the local pad retains the ghost buffer. The original native race scene still advances each controller and progress entry once per tick. The terminal timer guard and slot-0 finish condition come from the existing patch chain.

Apply the existing chain with `build-kinoko.sh` in a paired private source and build directory. Then apply this patch in that Kinoko source checkout and rebuild the same output with `cmake --build /path/to/kinoko-build --target libkinoko`. The patch follows `kinoko-finish-latch.patch`. The production build script and the shared draw, Items and Effects interfaces continue to use their current entry points.

The private PPSSPP diagnostic loaded 1, 2, 4, 8 and 12 racers at 333 MHz and advanced into racing. In each run, the logged grid had one distinct finite position per racer and every progress object held its own controller. Each rival received a different pair of raw stick values across two ticks, and the logs matched the expected current and previous values. On the PSP build the controller director is 11,244 bytes and the progress manager is 920 bytes, excluding their referenced objects.

The test runner is `build-psp/ai-lane/run-slots-probe.zsh`. Individual logs are under that directory's `slots-1.*`, `slots-2.*`, `slots-4.*`, `slots-8.*` and `slots-12.*` runs. The marker `qa-racer-slots` sets the diagnostic count. The diagnostic repeats an already packaged model for extra simulation slots and retains the existing two-model renderer. The drive trace validates slot capacity and binding. A 12-character presentation, distinct CPU policies and collision remain separate checks.

The full two-kart control used the candidate EBOOT with the diagnostic marker absent. It reproduced the rival finish at 153,070 ms and the local finish at 153,420 ms in second place. The terminal checker passed. At 333 MHz it recorded 59.940 FPS on the PSP clock and 59.913 FPS on the host clock over 9,120 frames. All 601 host polls saw one PPSSPP process. Find the run under `build-psp/ai-lane/slots-control-333` (EBOOT SHA-256 `4ac64ed6dad54be5cde3dae8428ff35109b00fddc7421f59cffb55232e764355`).

### Source dependencies

Paths in this table are relative to the supplied WiiCompiled reference worktree. The generated routines are reference evidence. The native candidate links the PSP-compiled Kinoko library and runs in the standalone GU renderer.

| Work | Local source | Native integration dependency |
| --- | --- | --- |
| CPU direction and route | `build-psp/physical-hardware/wii-reference-host/translated/shards/base_common/shard_17f587af09227da733c08df8.cpp`, functions `80732A70` and `8073B690`. The local course archive provides ENPT/ENPH, and the existing cooker can pack its closed paths. | The generated routine takes `CpuContext` and reads the Wii AI objects, route-controller state, and shared guest RNG. The native port lacks those inputs and equivalents for its indirect action calls. The racer-slot patch provides isolated controller holders and keeps the existing waypoint input. |
| Progress and ordering | `build-psp/physical-hardware/wii-reference-host/translated/shards/base_common/shard_995a3b5212543fb3a91af3e0.cpp`, functions `805336D8` and `80535F28`. The existing native `RaceManager.cc` already has reusable per-racer checkpoints and finish latches. | The slot patch runs the existing checkpoint methods for each configured racer. The PSP wrapper and Results renderer still expose the two-racer order. An all-racer terminal view needs an agreed shared interface and verification against the reference's unfinished-racer handling. |
| Pair contact and cues | `build-psp/physical-hardware/wii-reference-host/translated/shards/base_common/shard_66bef60458a9d8b7f524490d.cpp` (`8056F7F0`), `shard_ed97300fd326ff54ed7595db.cpp` (`80597D4C`), and `shard_39b257e1414c9e7195078381.cpp` (`806A1660`). The native Kinoko library has reusable hull and physics classes. | Its native contact path handles course and object contacts. Racer-pair filtering, native force dispatch, and a contact event consumed by Race FX have no shared binding in the current port. A direct reference call would depend on guest physics and effect objects. |

The unmodified native `ObjectCollisionBase::check` also passed a host probe with three overlapping sphere pairs on separate axes and one separated pair. It returned the expected finite separation vectors. The probe source and output are in `build-psp/ai-lane/contact-primitive-probe.cpp` and `contact-primitive-probe.log`. This checks a reusable geometric primitive. It does not exercise kart-pair filtering, force response or impact effects.

## Racer contact source audit

The PAL caller for both contact routines is `Kart::Player::ApplyPhysics` (`80596CFC`, `shard_ed97300fd326ff54ed7595db.cpp:74901`, relative to the reference shard directory above). It uses the entity manager's prepared kart iterator to select candidates. It calls `CheckKartCollision` for each returned candidate before the object, item and terrain phases. It calls `ApplyCollisionForce` later in that player's physics update, before `Kart::PhysicsHolder::UpdateMat`. The static call order does not establish the order of accepted pairs or which contacts remain eligible on later ticks. Replacing the iterator with an all-pairs loop would require evidence about those differences.

`CheckKartCollision` calls through guest kart and state interfaces and reaches audio, rumble and effect paths. The generated routine contains 38 indirect dispatch sites. `ApplyCollisionForce` has no indirect sites in its own body. It still reads guest kart and collision state and calls four distinct routines. Compiling the latter in isolation would leave those data and call dependencies unresolved. The available 50cc reference captures log controller packets and kart stats. They do not record contact candidates, accepted contacts, per-kart accumulator state, or paired pre/post velocity. No matched side rub, rear tap or near miss is present in those logs.

In native Kinoko, `source/game/field/ObjectCollisionKart.cc` already owns vehicle-specific hulls and pose/scale transforms. Its current transform can be skipped when there is no nearby course object, so exposing the cached hull alone would risk stale geometry for racer contact. `source/game/kart/KartParam.hh` exposes vehicle weight, and `source/game/kart/KartDynamics.cc` has linear and angular force accumulators. The missing native contracts are the reference's eligible-pair iterator, the per-kart contact accumulator and its application phase, and which accepted contact produces an effects cue. The candidate interface to review with Race FX is a read-only cue associated with the two stable racer indices after simulation accepts contact. The source audit has not established the cue's payload or suppression cadence.

### Private 50cc reference capture and native probe

The private WiiCompiled host ran normal-menu 50cc Mushroom Cup on Luigi Circuit with Mario, Standard Kart M and Automatic drift. LLDB observed entry and return for `80785D8C`, `8056F7F0` and `80597D4C`. It ran on the desktop reference process only and used a private NAND and configuration. The debugger and concurrent desktop reference prevent an FPS comparison.

- `build-psp/ai-lane/contact-reference/contact-grid.jsonl` contains 90 completed iterator calls with null returns and 90 completed force calls. The sampled 12-byte field at player offset 72 was zero before and after each force call. This is a no-candidate baseline.
- `build-psp/ai-lane/contact-reference/contact-pairs.jsonl` contains 90 completed iterator calls with 13 non-null returns, 14 completed pair checks and 76 completed force calls. The first pair call enabled the other breakpoints, which explains the extra pair. The same force field stayed zero. A candidate or pair-check entry is not proof of accepted contact. These snapshots retain raw guest identities and fields. They do not establish mapped stable racer IDs, per-kart velocities or an impact cue.

Use the private scripts `capture_contact.py` and `capture_pair.py` in that run directory with LLDB on the existing Apple Silicon reference binary. Load the former for the grid baseline and the latter before GO for the first candidate window. Launch with `--trace-gameplay` and select the normal GP menu. The reference process exited after capture.

The private native EBOOT in `build-psp/ai-lane/contact-native-run` gates logging on `qa-contact-trace`. The probe refreshes the existing hulls from live poses independent of course-object proximity. It records stable slots 0 and 1, positions, velocities, external velocities, overlap and separation before and after a normal simulation tick. It introduces no force response or effects. Running it in PPSSPP is pending an assigned window. Reference bytes and native tick snapshots do not yet provide a matched side rub, rear tap, or near miss.

### Captured field and banked roster

All 13 non-null iterator returns in the live candidate window immediately supplied the same candidate pointer to `CheckKartCollision`. This confirms the iterator-to-check handoff for the logged candidates. Stable racer indices, accepted contact and nonzero paired force remain unproven.

The same 50cc run logged the same 12 distinct driver/vehicle pairs across two kart initialization passes. All 12 match entries in the integration branch's `combined-stock-roster/karts.psp` at revision `2935712`. The current bank has 288 parcels for 24 drivers. The field therefore has a complete asset source. For the captured field and course, applying the current parcel alignment and metadata layout to 12 slots would require 8,967,312 payload bytes, with 81 texture records and 1,379 batches. These fit the existing 12 MiB, 128-texture and 4,096-batch limits. These figures exclude live heap use, texture traffic and per-frame draw costs.

The current `course-bank.h` selects only the local player and one rival, so the full set is not resident in the existing race. The private `build-psp/ai-lane/contact-reference/check_banked_field.py` reads the PSP parcel headers and the captured Wii kart-stat rows, and writes `banked-field-budget.json`. This audit has not assembled or rendered the 12-kart field.

A private fixture then reused the bank loader's header checks and parcel-copy routine to assemble the captured roster, with one slot per observed driver/vehicle pair. The 12-slot output passed the existing roster verifier and contained 8,967,312 bytes, 81 texture records and 1,379 batches. Independent validation compared all 13 copied content ranges byte-for-byte and checked every relocated batch's texture against its source slot. Its two-slot control was byte-for-byte identical to the integration loader's output. The same fixture source compiled with the PSP SDK. The files are in `build-psp/ai-lane/banked-field-fixture`; the SHA-256 of `course-12.psp` is `da3a9afeb4e5a2c97e4e49cac18ee9b14b6b32bc2d7beb20b55a2f168ebf9c64`. The offline estimate puts 4,678,400 bytes of active textures in main memory. Rendering and performance still need a full-field integration test.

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
