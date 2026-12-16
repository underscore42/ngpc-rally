#!/bin/sh
# PC harness: builds the real src/main.c natively (registers remapped into R[])
# with a K2GE line renderer. Usage: tools/sim/build.sh [scen_race.c|scen_stage.c|scen_menu.c]
#   ./sim                      scen_race: Konami, race, initials, ghost rerun
#   STAGE=1 CAR=2 MAN=1 SHOTS=10,20 RANGE=40,46 ./sim   (scen_stage)
# Frames land in out/*.ppm; python3 sheet.py makes a contact sheet.
set -e
H=$(cd "$(dirname "$0")" && pwd); SRC="$H/../../src"; W="${SIMDIR:-/tmp/rally-sim}"
mkdir -p "$W/out" "$W/shim"; cp "$H"/shim/*.h "$W/shim/"; cp "$H"/*.c "$H"/*.inc "$H"/sheet.py "$W/"
sed -E 's/\(volatile (u8|u16|u32) \*\)(0x[0-9A-Fa-f]+)/(volatile \1 *)(R+\2)/g' "$SRC/main.c" > "$W/main.c"
cat "$H/dbg.inc" >> "$W/main.c"
cp "$SRC"/rally_data.c "$SRC"/rally_data.h "$SRC"/sound.c "$SRC"/sound.h "$SRC"/carthdr.h "$W/"
cd "$W" && gcc -O1 -w -Ishim -I. -o sim sim.c main.c rally_data.c sound.c "${1:-scen_race.c}"
echo "built $W/sim"
