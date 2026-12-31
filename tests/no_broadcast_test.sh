#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Broadcast receiver is not part of this build; legacy IDs, normal FM, DMR and PIN still work.
set -eu
sim=${SIM:-build/sim}
out=$(mktemp)
trap 'rm -f "$out"' EXIT HUP INT TERM
n=0
run() { SIM_FLASH=/nonexistent SIM_POKE="${2:-}" "$sim" "$1" "$out" | tr -d '\n'; }
check() {
    n=$((n+1))
    if [ "$2" = "$3" ]; then printf 'ok   %s\n' "$1"
    else printf 'FAIL %s: got %s, want %s\n' "$1" "$2" "$3"; exit 1; fi
}
check "former app and tile IDs cannot launch broadcast receiver" "$(run 'screenstate open:211 screenstate open:11 screenstate')" '0:0|0:0|0:0|'
check "default SK2 stays on Home" "$(run 'screenstate tap:sk2 t:200 screenstate')" '0:0|0:0|'
check "old broadcast shortcut ID remains harmless" "$(run 'screenstate hold:sk2 t:200 screenstate' 'v0=0,v1=4,x254=5,x221=1')" '0:0|0:0|'
check "NOAA weather app remains available" "$(run 'open:209 screenstate')" '4:0|'
check "analog FM VFO and PTT" "$(run 'vfo:146520000 vfomode:0 t:500 rfhz PTT t:500 rfhz PTTUP t:500 rfhz')" '146520000 0 0|146520000 0 1|146520000 0 0|'
check "DMR VFO and PTT" "$(run 'myid:1234567 vfo:146520000 vfomode:1 t:500 rfhz PTT t:500 rfhz PTTUP t:500 rfhz')" '146520000 1 0|146520000 1 1|146520000 1 0|'
check "existing Power-on PIN still locks and unlocks" "$(run 'screenstate 1 2 3 4 screenstate' 'v0=0,v1=4,x254=3,x190=1,x200=165,x201=49,x202=50,x203=51,x204=52')" '5:0|0:0|'
# These are implementation symbols, not the ordinary FM PTT/RX path.
if nm "$sim" | grep -Eq ' [Tt] (bcast_[a-zA-Z0-9_]+|rds_[a-zA-Z0-9_]+|fm_button|fm_playing|ui_tick_fm_rds)$'; then
    echo 'FAIL broadcast code remains linked'; exit 1
fi
n=$((n+1))
echo 'ok   broadcast receiver and RDS symbols omitted'
printf 'no_broadcast_test: %s checks, 0 failed\n' "$n"
