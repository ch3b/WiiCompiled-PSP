#!/bin/bash
set -euo pipefail
if [[ $# != 5 ]]; then
  printf 'Usage: %s beginner_course.szs mdf_kart-lg.szs Common.szs menu-pack-directory output-directory\n' "$0" >&2
  printf 'Use PSP_ITEMS_RESOURCES=/path/to/native-item-resources for the combined Items preview.\n' >&2
  printf 'Optional: PSP_KART_ROSTER=/path/to/roster.txt for extra driver/vehicle archives with Kinoko.\n' >&2
  printf 'Use PSP_KART_BANK=1 to build the full stock roster, or use both options for a subset.\n' >&2
  printf 'Use PSP_ORDERED_GP=1 with Kinoko and PSP_KART_BANK=1 for 12 racers in the opening GP race.\n' >&2
  printf 'Use PSP_QA_DIRECT_COURSE=1 with Kinoko for private direct course QA.\n' >&2
  printf 'PSP_QA_EXTRA_COURSES accepts truck_course, old_peach_gc, old_falls_ds, old_sherbet_64 and old_koopa_64.\n' >&2
  exit 2
fi
source_dir=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$source_dir/../../.." && pwd)
export PSPDEV="${PSPDEV:-$root/build-psp/pspdev}"
export PATH="$PSPDEV/bin:$PATH"
if [[ -n ${PSP_QA_EXTRA_COURSES:-} && ${PSP_QA_DIRECT_COURSE:-0} != 1 ]]; then
  printf 'PSP_QA_EXTRA_COURSES requires PSP_QA_DIRECT_COURSE=1.\n' >&2
  exit 2
fi
mkdir -p "$5"
dest=$(cd "$5" && pwd)
for pack in cup driver kart licence mii start; do
  cp "$4/$pack.ui" "$dest/$pack.ui"
done

platform="$root/runtime/src/platform/psp"
"${CXX:-c++}" -std=c++20 -O2 -I"$platform" -I"$root/runtime/include" -I"$root/aurora-main/include" \
  "$source_dir/decode-texture.cpp" "$platform/psp_gx_texture.cpp" -o "$dest/decode-texture"
cxx=(psp-g++ -std=c++20 -O2 -Wall -Wextra -DMKW_PSP_NATIVE_BOOT=1 -DMKW_PSP_NATIVE_DRIVE=1
     -I"$platform" -I"$(psp-config --pspsdk-path)/include")
if [[ ${PSP_RACE_BENCH:-0} == 1 ]]; then
  cxx+=(-DMKW_PSP_RACE_BENCH=1)
fi
if [[ ${PSP_QA_DIRECT_COURSE:-0} == 1 ]]; then
  : "${KINOKO_SOURCE:?Set KINOKO_SOURCE for direct course QA}"
  cxx+=(-DMKW_PSP_QA_DIRECT_COURSE=1)
fi
if [[ ${PSP_ORDERED_GP:-0} == 1 ]]; then
  : "${KINOKO_SOURCE:?Set KINOKO_SOURCE for the ordered Grand Prix field}"
  if [[ ${PSP_KART_BANK:-0} != 1 ]]; then
    printf 'PSP_ORDERED_GP=1 requires PSP_KART_BANK=1.\n' >&2
    exit 2
  fi
  cxx+=(-DMKW_PSP_ORDERED_GP=1)
fi
physics="$source_dir/driving.cpp"
extra_libs=
item_audio_lib=
extra_sources=()
art_options=()
manifest=(EBOOT.PBP course.psp {cup,driver,kart,licence,mii,start}.ui)
for optional in licence.view driver-lights.view drift.view drift.movie mii.view guest.view ui-name.font driver.view kart-frames.view cup.view cup-status.view cup-{0,1,2,3,4,5,6,7}.movie \
    {main-menu,single-player}.{view,movie} class-{3,4}.view class-selection.movie; do
  if [[ -f "$4/$optional" ]]; then
    cp "$4/$optional" "$dest/$optional"
    manifest+=("$optional")
  fi
done
if [[ -n ${KINOKO_SOURCE:-} ]]; then
  : "${KINOKO_PSP_LIB:?Set KINOKO_PSP_LIB to the PSP physics library}"
  if [[ ${PSP_GP_MERIT_HOOKS:-0} == 1 ]]; then
    cxx+=(-DMKW_PSP_GP_MERIT_HOOKS=1)
  fi
  cxx+=(-std=c++23 -O3 -flto=4 -ffp-contract=off -fshort-wchar -DREVOLUTION -DMKW_PSP_KINOKO=1
        -isystem "$KINOKO_SOURCE/include" -isystem "$KINOKO_SOURCE/source")
  roster=${PSP_KART_ROSTER:-}
  if [[ ${PSP_KART_BANK:-0} == 1 ]]; then
    if [[ -z $roster ]]; then
      roster="$dest/stock-kart-roster.txt"
      "${PYTHON:-python3}" "$source_dir/pack-stock-roster.py" "$(dirname "$2")" "$roster"
    fi
    cxx+=(-DMKW_PSP_KART_BANK=1)
    art_options+=(--kart-bank "$dest/karts.psp" --common "$3")
    manifest+=(karts.psp)
  fi
  physics="$source_dir/kinoko-drive.cpp"
  extra_sources+=("$source_dir/grand-prix-items.cpp")
  if [[ -n ${PSP_ITEM_BANANA_DOL:-} ]]; then
    "${PYTHON:-python3}" "$source_dir/pack-item-sine.py" "$PSP_ITEM_BANANA_DOL" "$dest/item-sine.bin"
    manifest+=(item-sine.bin)
  fi
  if [[ ${PSP_FARM_ACTORS:-0} == 1 || ${PSP_GORGE_ACTORS:-0} == 1 ]]; then
    cxx+=(-DMKW_PSP_COURSE_ACTORS=1 "-DMKW_PSP_FARM_ACTORS=${PSP_FARM_ACTORS:-0}"
          "-DMKW_PSP_GORGE_ACTORS=${PSP_GORGE_ACTORS:-0}")
    extra_sources+=("$source_dir/course-actors.cpp")
  fi
  extra_libs="-flto=4 $KINOKO_PSP_LIB"
  art_options+=(--stock-pose)
  hud_options=()
  if [[ -n $roster ]]; then
    art_options+=(--kart-roster "$roster")
    hud_options+=(--kart-roster "$roster")
  fi
  if [[ -n ${PSP_MARIO_KART_ARCHIVE:-} ]]; then
    art_options+=(--kart-variant 0 1 "$PSP_MARIO_KART_ARCHIVE")
  fi
  if [[ -n $roster || -n ${PSP_MARIO_KART_ARCHIVE:-} ]]; then
    hud_options+=(--mario-icon)
  fi
  scenery_options=(--stock-pose)
  if [[ ${PSP_FULL_ROAD:-1} == 1 ]]; then
    art_options+=(--full-road)
    scenery_options+=(--full-road)
  fi
  mkdir -p "$dest/Race/Course"
  cp "$KINOKO_SOURCE/LICENSE" "$dest/KINOKO-LICENSE"
  "${PYTHON:-python3}" "$source_dir/pack-physics-archives.py" "$3" "$1" "$dest/Race"
  race_ui_dir=${RACE_UI_DIR:-$(dirname "$1")/../../Scene/UI}
  "${PYTHON:-python3}" "$source_dir/pack-race-hud.py" "$race_ui_dir/Race_E.szs" "$race_ui_dir/Race.szs" "$race_ui_dir/Font.szs" "$1" "$dest/race.ui" "${hud_options[@]}"
  "${PYTHON:-python3}" "$source_dir/pack-race-pause.py" "$race_ui_dir/Race.szs" "$race_ui_dir/Race_E.szs" "$race_ui_dir/Font.szs" "$dest/pause.ui"
  "${PYTHON:-python3}" "$source_dir/pack-lakitu.py" "$3" "$dest/decode-texture" "$dest/lakitu.actor"
  "${PYTHON:-python3}" "$source_dir/pack-race-wipe.py" "$race_ui_dir/Race.szs" "$dest/decode-texture" "$dest/wipe.ui"
  # The driving build targets Luigi Circuit. Reuse the validated closed route
  # for the native rival in both the launcher and the benchmark package.
  "${PYTHON:-python3}" "$source_dir/pack-bench-route.py" "$1" "$dest/rival.route" 0 4 3 1
  manifest+=(KINOKO-LICENSE Race/Common.szs Race/Course/beginner_course.szs race.ui pause.ui lakitu.actor wipe.ui rival.route)
else
  if [[ -n ${PSP_KART_ROSTER:-} || ${PSP_KART_BANK:-0} == 1 ]]; then
    printf 'PSP_KART_ROSTER requires KINOKO_SOURCE and KINOKO_PSP_LIB.\n' >&2
    exit 2
  fi
  "${PYTHON:-python3}" "$source_dir/pack-collision.py" "$1" "$dest/collision.psp" "$3"
  manifest+=(collision.psp)
fi
"${PYTHON:-python3}" "$source_dir/pack-course.py" "$1" "$dest/decode-texture" "$dest/course.psp" --kart "$2" "${art_options[@]}"
if [[ ${PSP_ORDERED_GP:-0} == 1 ]]; then
  "${PYTHON:-python3}" "$source_dir/pack-roster-index.py" "$dest/course.psp" "$dest/karts.psp" "$dest/course.psp.field"
  "${PYTHON:-python3}" "$source_dir/pack-race-ranks.py" "$race_ui_dir/Race_E.szs" "$dest/race-ranks.ui"
  manifest+=(course.psp.field race-ranks.ui)
fi
if [[ -n ${KINOKO_SOURCE:-} ]]; then
  if [[ ${PSP_KART_BANK:-0} == 1 ]]; then
    successor_options=(--banked-scenery "${scenery_options[@]}")
  else
    successor_options=(--kart "$2" "${art_options[@]}")
  fi
  pack_track() {
    local track="$1" stem="$2"
    local original="$(dirname "$course_archive")/$stem.szs" track_dest="$dest/courses/$track"
    shift 2
    mkdir -p "$track_dest"
    "${PYTHON:-python3}" "$source_dir/pack-physics-archives.py" "$common_archive" "$original" "$dest/Race"
    "${PYTHON:-python3}" "$source_dir/pack-race-hud.py" "$race_ui_dir/Race_E.szs" "$race_ui_dir/Race.szs" \
      "$race_ui_dir/Font.szs" "$original" "$track_dest/race.ui" "${hud_options[@]}"
    "${PYTHON:-python3}" "$source_dir/pack-bench-route.py" "$original" "$track_dest/rival.route" "$@"
    "${PYTHON:-python3}" "$source_dir/pack-course.py" "$original" "$dest/decode-texture" \
      "$track_dest/course.psp" "${successor_options[@]}"
    manifest+=("Race/Course/$stem.szs" "courses/$track/"{course.psp,race.ui,rival.route})
    if [[ ${PSP_ORDERED_GP:-0} == 1 ]]; then
      "${PYTHON:-python3}" "$source_dir/pack-roster-index.py" "$track_dest/course.psp" \
        "$dest/karts.psp" "$track_dest/course.psp.field"
      manifest+=("courses/$track/course.psp.field")
    fi
    if [[ $track == farm && ${PSP_FARM_ACTORS:-0} == 1 ]] ||
       [[ $track == kinoko && ${PSP_GORGE_ACTORS:-0} == 1 ]]; then
      "${PYTHON:-python3}" "$source_dir/pack-course-actors.py" "$original" "$dest/decode-texture" \
        "$track_dest/actors.psp"
      manifest+=("courses/$track/actors.psp")
    fi
  }
  course_archive="$1"
  common_archive="$3"
  if [[ ${PSP_GRAND_PRIX_CUP:-1} == 1 ]]; then
    default_successors=farm
    if [[ ${PSP_ORDERED_GP:-0} == 1 ]]; then
      default_successors='farm kinoko factory'
    fi
    for track in ${PSP_GP_SUCCESSORS:-$default_successors}; do
      case "$track" in
        farm) pack_track farm farm_course 0 1 2 5 6 ;;
        kinoko) pack_track kinoko kinoko_course 0 1 3 4 5 ;;
        factory) pack_track factory factory_course 0 1 2 4 9 10 15 14 ;;
        *) printf 'Unknown Grand Prix successor: %s\n' "$track" >&2; exit 2 ;;
      esac
    done
  fi
  for track in ${PSP_QA_EXTRA_COURSES:-}; do
    case "$track" in
      truck_course) pack_track truck_course truck_course 0 8 7 1 2 4 6 10 ;;
      old_peach_gc) pack_track old_peach_gc old_peach_gc 0 10 9 2 ;;
      old_falls_ds) pack_track old_falls_ds old_falls_ds 0 1 2 3 7 6 ;;
      old_sherbet_64) pack_track old_sherbet_64 old_sherbet_64 0 16 17 1 12 3 6 7 5 4 13 14 ;;
      old_koopa_64) pack_track old_koopa_64 old_koopa_64 0 2 1 ;;
      *) printf 'Unknown direct-only course: %s\n' "$track" >&2; exit 2 ;;
    esac
  done
fi
if [[ -n ${PSP_ITEMS_RESOURCES:-} ]]; then
  : "${KINOKO_SOURCE:?Set KINOKO_SOURCE for native Items}"
  cxx+=(-DMKW_PSP_ITEM_AUDIO=1 -DMKW_PSP_OTHER_ITEM_VISUALS=1 -DMKW_PSP_HIGH_ITEM_BOX=1
        -DMKW_PSP_PICKUP_FX=1 -DMKW_PSP_BULLET_BATCH=1 -DMKW_PSP_BLUE_SHELL_BATCH=1
        -DMKW_PSP_SHELL_BATCH=1 -DMKW_PSP_SHELL_KART_HULL=1 -DMKW_PSP_POWER_BATCH=1
        -DMKW_PSP_THROWABLE_BATCH=1 -DMKW_PSP_BLOOPER_BATCH=1 -DMKW_PSP_TRIPLE_BANANA_BATCH=1
        -DMKW_PSP_CLOUD_BATCH=1)
  extra_sources+=("$source_dir/item-actors/native-item-contact.cpp")
  item_audio_lib=-lpspaudio
  item_resources=(audio-item-{envelopes,instruments,sequences,spatial,stream,waves}.psp
                  audio-roulette-{instruments,waves}.psp
                  banana.psp blooper-ink.psp bomb.psp bombCore.psp gesso.psp
                  item-sine.bin itemBoxNise.psp itembox-{distant,high}.psp kart_killer.psp
                  koura_{green,red}.psp kumo.psp pickup-textures.psp pickup.ef togezo_koura.psp)
  dash_instruments=audio-vehicle-dash-instruments.psp
  dash_waves=audio-vehicle-dash-waves.psp
  if [[ -f "$PSP_ITEMS_RESOURCES/$dash_instruments" && -f "$PSP_ITEMS_RESOURCES/$dash_waves" ]]; then
    item_resources+=("$dash_instruments" "$dash_waves")
  fi
  mushroom_fx=(boost-sockets.psp mushroom-boost-{child,emitters,ring,textures,turbo}.psp)
  have_mushroom_fx=1
  for resource in "${mushroom_fx[@]}"; do
    if [[ ! -f "$PSP_ITEMS_RESOURCES/$resource" ]]; then have_mushroom_fx=0; break; fi
  done
  if [[ $have_mushroom_fx == 1 ]]; then
    cxx+=(-DMKW_PSP_MUSHROOM_FX=1)
    item_resources+=("${mushroom_fx[@]}")
  fi
  for resource in "${item_resources[@]}"; do
    cp "$PSP_ITEMS_RESOURCES/$resource" "$dest/$resource"
    if [[ " ${manifest[*]} " != *" $resource "* ]]; then manifest+=("$resource"); fi
  done
fi
if [[ -f "$4/cup.view" ]] && [[ $(head -c 8 "$4/cup.view") == WCCUPV04 ]]; then
  back_model="$(dirname "$1")/../../Scene/Model/BackModel.szs"
  "${PYTHON:-python3}" "$source_dir/../native-menu/pack-trophy.py" \
    "$back_model" "$dest/decode-texture" "$dest"
  manifest+=(trophy.mesh trophy.pose trophy.refl)
fi
if [[ -f "$4/driver.view" ]]; then
  menu_source=$(cd "$(dirname "$1")/../../../../.." && pwd)
  "${PYTHON:-python3}" "$source_dir/../native-menu/pack-menu-drivers.py" \
    "$menu_source" "$dest/decode-texture" "$dest/menu-drivers"
  "${PYTHON:-python3}" "$source_dir/../native-menu/pack-menu-vehicles.py" \
    "$menu_source" "$dest/decode-texture" "$dest/menu-vehicles"
  for asset in "$dest"/menu-drivers/*.{mesh,skin} "$dest"/menu-vehicles/*.{kart,kpose}; do
    manifest+=("${asset#"$dest/"}")
  done
fi
objects=()
for unit in "$source_dir/"{drive-main,preview}.cpp "$physics" "${extra_sources[@]}" "$source_dir/../native-menu/native-boot.cpp" \
            "$platform/"{psp_native_cup_state,psp_native_cup_page}.cpp "$platform/menu-trophy/trophy-gu.cpp" \
            "$platform/menu-model/"{menu-driver-preview,menu-driver-render,menu-driver-surface,menu-vehicle-preview,menu-vehicle-gu}.cpp; do
  name=$(basename "${unit%.cpp}").o
  "${cxx[@]}" -c "$unit" -o "$dest/$name"
  objects+=("$name")
done
make -C "$dest" -f "$root/projects/psp/Makefile" TARGET=luigi-drive "OBJS=${objects[*]}" \
  "PSP_EBOOT_TITLE=${PSP_EBOOT_TITLE:-WiiCompiled PSP - Luigi Driving}" \
  "LIBS=$extra_libs -lpspdebug -lpspgum -lpspgu -lpspvfpu -lpspdisplay -lpspge -lpspctrl $item_audio_lib -lpsppower -lstdc++ -lm"
(cd "$dest" && shasum -a 256 "${manifest[@]}" > package.sha256)
