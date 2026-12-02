#!/bin/sh
set -eu

if [ "$#" != 2 ]; then
    printf 'Usage: %s MenuSingle.szs output.atlas\n' "$0" >&2
    exit 2
fi

root=$(CDPATH='' cd "$(dirname "$0")/../../.." && pwd)
mkdir -p "$(dirname "$2")"
scratch=$(mktemp -d "$(dirname "$2")/.cup-atlas.XXXXXX")
trap 'rm -rf "$scratch"' EXIT

python3 - "$root/projects/psp/optimize-menu-archives.py" "$1" "$scratch/MenuSingle.u8" <<'PY'
from pathlib import Path
import runpy
import sys

tool, source, output = map(Path, sys.argv[1:])
data = source.read_bytes()
if data[:4] == b"Yaz0":
    data = runpy.run_path(str(tool))["decode_yaz0"](data)
output.write_bytes(data)
PY

"${CXX:-c++}" -std=c++20 -O2 -Wall -Wextra -Werror \
    -I"$root/runtime/include" -I"$root/runtime/src/platform/psp" -I"$root/aurora-main/include" \
    "$root/projects/psp/native-menu/pack-cup-atlas.cpp" "$root/runtime/src/platform/psp/psp_gx_texture.cpp" \
    -o "$scratch/pack-cup-atlas"
"$scratch/pack-cup-atlas" "$scratch/MenuSingle.u8" "$scratch/cup.atlas"
mv "$scratch/cup.atlas" "$2"
