#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
if ! command -v psp-ld >/dev/null 2>&1; then
    export PSPDEV="${PSPDEV:-$root/build-psp/pspdev}"
    export PATH="$PSPDEV/bin:$PATH"
fi
cd "$root"
case "${MKW_PSP_OPT:-O0}" in
    O0) output="$root/build-psp/translated-objects" ;;
    Os) output="$root/build-psp/translated-size-objects" ;;
    Oz) output="$root/build-psp/translated-oz-objects" ;;
    *) echo "MKW_PSP_OPT must be O0, Os, or Oz." >&2; exit 2 ;;
esac
output=${MKW_PSP_TRANSLATED_DIR:-"$output"}
set --
for source in generated/build_shards/base_common/*.cpp generated/build_shards/base_registration/*.cpp; do
    object="$output/$(basename "$source" .cpp).o"
    if [ ! -f "$source" ] || [ ! -f "$object" ] || [ "$source" -nt "$object" ]; then
        echo "Missing or stale object for $source. Run build-translated-shards.sh first." >&2
        exit 1
    fi
    set -- "$@" "$object"
done
psp-ld -r -o "$output/game-translation.o.tmp" "$@"
mv "$output/game-translation.o.tmp" "$output/game-translation.o"
psp-nm -uC "$output/game-translation.o" > "$output/unresolved.txt"
