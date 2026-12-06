#!/bin/bash
set -euo pipefail

if [[ $# != 2 ]]; then
  echo "Usage: $0 kinoko-checkout output-directory" >&2
  exit 2
fi
source_dir=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$source_dir/../../.." && pwd)
kinoko=$(cd "$1" && pwd)
mkdir -p "$2"
output=$(cd "$2" && pwd)
export PSPDEV="${PSPDEV:-$root/build-psp/pspdev}"
revision=f9585995f86a79eef40ec50f749ae265396544af
if [[ $(git -C "$kinoko" rev-parse HEAD) != "$revision" ]]; then
  echo "Expected Kinoko revision $revision" >&2
  exit 2
fi
ordered_patch="$source_dir/kinoko-ordered-gp.patch"
if ! git -C "$kinoko" apply --reverse --check -C0 "$ordered_patch" >/dev/null 2>&1; then
  for patch in kinoko-psp.patch kinoko-rival.patch kinoko-race-rng.patch \
    kinoko-item-input.patch kinoko-indexed-item-clears.patch kinoko-raw-stick.patch \
    kinoko-finish-latch.patch kinoko-pow.patch kinoko-farm-poses.patch; do
    if git -C "$kinoko" apply --check "$source_dir/$patch" >/dev/null 2>&1; then
      git -C "$kinoko" apply "$source_dir/$patch"
    else
      git -C "$kinoko" apply --reverse --check "$source_dir/$patch"
    fi
  done
  git -C "$kinoko" apply --check "$ordered_patch"
  git -C "$kinoko" apply "$ordered_patch"
fi
for patch in kinoko-banana-action.patch kinoko-item-course-contact.patch     kinoko-race-item-movement.patch kinoko-mushroom-audio.patch kinoko-item-kart-hull.patch kinoko-split-held.patch; do
  if git -C "$kinoko" apply --check "$source_dir/$patch" >/dev/null 2>&1; then
    git -C "$kinoko" apply "$source_dir/$patch"
  else
    git -C "$kinoko" apply --reverse --check "$source_dir/$patch"
  fi
done
for patch in kinoko-gorge-poses.patch kinoko-psp-rsqrt.patch kinoko-psp-fused-math.patch; do
  if ! git -C "$kinoko" apply --reverse --check "$source_dir/$patch" >/dev/null 2>&1; then
    git -C "$kinoko" apply "$source_dir/$patch"
  fi
done
kinoko_cxx_flags='-ffp-contract=off -ffunction-sections -fdata-sections -flto=4 -Wno-error'
if [[ ${PSP_GP_MERIT_HOOKS:-0} == 1 ]]; then
  kinoko_cxx_flags+=' -DMKW_PSP_GP_MERIT_HOOKS=1'
  patch="$source_dir/kinoko-merit-events.patch"
  if ! git -C "$kinoko" apply --reverse --check "$patch" >/dev/null 2>&1; then
    git -C "$kinoko" apply "$patch"
  fi
fi
cat > "$output/psp-toolchain.cmake" <<CMAKE
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR mips)
set(CMAKE_CXX_COMPILER "$PSPDEV/bin/psp-g++")
set(CMAKE_AR "$PSPDEV/bin/psp-gcc-ar")
set(CMAKE_RANLIB "$PSPDEV/bin/psp-gcc-ranlib")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
CMAKE
cmake -S "$kinoko" -B "$output" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  "-DCMAKE_TOOLCHAIN_FILE=$output/psp-toolchain.cmake" \
  "-DCMAKE_CXX_FLAGS=$kinoko_cxx_flags"
cmake --build "$output" --target libkinoko
