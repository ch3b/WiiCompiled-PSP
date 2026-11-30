#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
if ! command -v psp-g++ >/dev/null 2>&1; then
    export PSPDEV="${PSPDEV:-$root/build-psp/pspdev}"
    export PATH="$PSPDEV/bin:$PATH"
fi
cd "$root"
set -- generated/build_shards/base_common/*.cpp
if [ ! -f "$1" ]; then
    echo "Generate the base game translation shards first." >&2
    exit 1
fi
printf '%s\n' "$@" | xargs -P 4 -I '{}' psp-g++ -std=c++20 -DMKW_PSP_RUNTIME \
    -Iruntime/include -Igenerated -I. -fsyntax-only '{}'
