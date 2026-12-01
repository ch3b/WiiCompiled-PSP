#!/bin/sh
# Run named packages serially with a common emulator configuration.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
out=$1
shift
test "$#" -gt 0
case "$out" in build-psp/*) ;; *) exit 2 ;; esac
app=${MKW_PSP_PPSSPP:-/Applications/PPSSPPSDL.app/Contents/MacOS/PPSSPPSDL}
config=${MKW_PSP_PPSSPP_CONFIG:-$root/build-psp/menu-layout-prep/benchmark.ini}
windowHelper=${MKW_PSP_WINDOW_HELPER:-$root/build-psp/menu-fixed-page/window}
checkpoints=${MKW_PSP_MENU_CHECKPOINTS:-"120 180 225 270 315 345 405"}
test -x "$app" && test -f "$config"
mkdir -p "$out"
out="$root/$out"
run_one() (
    name=${1%%=*}
    path=${1#*=}
    package="$root/$path"
    test -f "$package/EBOOT.PBP"
    test ! -e "$package/qa-fast-menu"
    if pgrep -x PPSSPPSDL >/dev/null; then
        echo "Close the other PPSSPP instance before benchmarking." >&2
        exit 5
    fi
    (
        cd "$package"
        SDL_AUDIODRIVER=dummy exec "$app" -j "--appendconfig=$config" "$package/EBOOT.PBP"
    ) >"$out/$name.log" 2>&1 &
    pid=$!
    trap 'kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true' EXIT
    for frame in $checkpoints; do
        attempts=400
        while ! rg -q "\\[display timing\\] shown=$frame\\b" "$out/$name.log"; do
            if ! kill -0 "$pid" 2>/dev/null; then
                echo "PPSSPP exited while waiting for $name at $frame" >&2
                exit 3
            fi
            attempts=$((attempts - 1))
            if [ "$attempts" -eq 0 ]; then
                echo "No timing window for $name at $frame" >&2
                exit 4
            fi
            sleep 1
        done
        if [ -x "$windowHelper" ]; then
            window=$("$windowHelper" "$pid")
            if [ -n "$window" ]; then screencapture -x -l "$window" "$out/$name-$frame.png"; fi
        fi
    done
)
for run in "$@"; do
    run_one "$run"
done
