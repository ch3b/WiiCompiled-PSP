#!/bin/bash
set -euo pipefail
qa='/Users/cameronhb/.codex/worktrees/psp-course-parity/Wiicompiled/build-psp/course-qa'
package="$qa/farm-contact-bike"
emulator=/Applications/PPSSPPSDL.app/Contents/MacOS/PPSSPPSDL
controls='/Users/cameronhb/.codex/worktrees/psp-upstream/Wiicompiled/build-psp/physical-hardware/native-chord'
if pgrep -x PPSSPPSDL >/dev/null; then
  printf 'The isolated PPSSPP slot is occupied.\n' >&2
  exit 1
fi
run=$(mktemp -d "$qa/farm-contact-bike-333.XXXXXX")
echo "$run"
while read -r checksum asset; do
  mkdir -p "$run/$(dirname "$asset")"
  cp -c "$package/$asset" "$run/$asset"
done < "$package/package.sha256"
cp "$package/package.sha256" "$run/"
mkdir -p "$run/memstick/PSP/SYSTEM"
cp '/Users/cameronhb/.codex/worktrees/psp-consolidated/Wiicompiled/build-psp/consolidated/memstick/PSP/SYSTEM/controls.ini' "$run/memstick/PSP/SYSTEM/"
cp '/Users/cameronhb/.codex/worktrees/psp-consolidated/Wiicompiled/build-psp/consolidated/ppsspp-333.ini' "$run/run.ini"
cd "$run"
shasum -a 256 -c package.sha256 > hashes.log

launch() {
  rm -f luigi-drive.log luigi-physics.log native-boot.log
  SDL_AUDIODRIVER=dummy "$emulator" -j --windowed --appendconfig="$run/run.ini" \
    --root="$run" "$run/EBOOT.PBP" > "$1-ppsspp.log" 2>&1 &
  pid=$!
}

stop() {
  kill "$pid" 2>/dev/null || true
  wait "$pid" 2>/dev/null || true
}

wait_log() {
  for (( tick = 0; tick < 415; ++tick )); do
    if [[ -f "$1" ]] && rg -q "$2" "$1"; then return; fi
    sleep 0.08
  done
  printf 'Timed out waiting for %s in %s\n' "$2" "$1" >&2
  return 1
}

trap 'stop' EXIT
printf '1 4 21\n' > qa-direct-course.txt
cp '/Users/cameronhb/Developer/Wiicompiled/Assets/DATA/files/Race/TimeAttack/ghost2/ghost2_comp_01.rkg' qa-kinoko-ghost.rkg
shasum -a 256 qa-kinoko-ghost.rkg > ghost.sha256
launch farm
wait_log luigi-drive.log '^gp-course id=1 '
wait_log luigi-drive.log '^sample .*stage=2 '
for tick in {1..630}; do
  if rg -q '^farm-contact .*actor=choropu_ground ' luigi-drive.log; then
    sleep .65
    break
  fi
  sleep .1
done
stop
rg '^farm-(contact|offroad)' luigi-drive.log > contact.log || true
