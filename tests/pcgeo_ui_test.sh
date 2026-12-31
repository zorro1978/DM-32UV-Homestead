#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu
sim=${SIM:-build/sim}
out=$(mktemp);trap 'rm -f "$out"' EXIT HUP INT TERM
start='myid:100002 gps geo1:seed openapp:FARM down tap:ok down down down tap:ok 1 t:300 flkreset'
base='geo1:fix:4071280,-7400600 geo1:fix:4071280,-7400600 geo1:fix:4071280,-7400600'
leave='geo1:fix:4071290,-7400600 geo1:fix:4071300,-7400600 geo1:fix:4071310,-7400600 geo1:fix:4071320,-7400600 geo1:fix:4071330,-7400600 geo1:fix:4071330,-7400600 geo1:fix:4071330,-7400600'
x=$(SIM_FLASH=/nonexistent SIM_FLICKER=1 "$sim" "$start $base geo1:state $leave geo1:state t:4000" "$out")
echo "$x" | grep -q 'seed=1|zones=1 state=1 pause=0 gps=1 last=0/-1|zones=1 state=2 pause=0 gps=1 last=1/0|'
echo "$x" | grep -q 'flicker: 0 pixels in 0 redraws'
printf '%s\n' 'PASS actual simulated LCD: provision, 3 accepted GPS fixes, gradual crossing, last exit, 0 transient pixels'
x=$(SIM_FLASH=/nonexistent SIM_FLICKER=1 "$sim" "$start $base geo1:state tap:ok geo1:state $leave geo1:state tap:ok geo1:state" "$out")
echo "$x" | grep -q 'state=1 pause=0 gps=1.*state=0 pause=1 gps=1.*state=0 pause=1 gps=1.*state=0 pause=0 gps=1'
printf '%s\n' 'PASS wearer pause/resume: no inferred crossing on resume'
x=$(SIM_FLASH=/nonexistent "$sim" "$start $base geo1:state gpslost:20 geo1:state" "$out")
echo "$x" | grep -q 'state=1 pause=0 gps=1.*state=0 pause=0 gps=0'
printf '%s\n' 'PASS GPS loss: status unknown, no crossing'
