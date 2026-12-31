#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Exercise the Base Command Center using simulated data only.
set -eu
sim=${SIM:-build/sim}
out=$(mktemp)
trap 'rm -f "$out"' EXIT HUP INT TERM
run() { SIM_DEMO_FLEET=1 SIM_FLASH=/nonexistent SIM_POKE="${2:-}" "$sim" "$1" "$out"; }
check() {
    printf '%s\n' "$2" | grep -Eq "$3" || { printf 'FAIL %s: %s\n' "$1" "$2"; exit 1; }
    printf 'ok   %s\n' "$1"
}
s=$(run 'gps j19g:seed j19g:baseboot t:100 j19g:state 5 t:50 j19g:state 5 t:50 j19g:state p1 t:50 j19g:state down ok t:50 j19g:state p2 t:50 j19g:state p1 j19g:wx t:3000 j19g:state p2 t:50 j19g:state p1 4 j19g:state')
check "fleet/relay/details navigation; base remains active; WX latch survives switching and acknowledges" "$s" 'base=1 page=3 wx=0.*base=1 page=1 wx=0.*base=1 page=3 wx=0.*base=1 page=1 wx=0.*base=1 page=2 wx=0.*base=1 page=3 wx=0.*base=1 page=1 wx=1.*base=1 page=3 wx=1.*base=1 page=1 wx=0'
check "position reports produce base-relative distance" "$s" 'origin=1 pos=1 metres=1828'
s=$(run 'gps j19g:home j19g:seed j19g:baseboot gpslost:20 t:100 j19g:state')
check "lost GPS uses configured fixed Home" "$s" 'base=1 page=3 wx=0 origin=2 pos=1 metres=1828'
s=$(run 'gps j19g:seed j19g:baseboot 5 j19g:state j19g:wxlocal t:3000 j19g:state 4 j19g:state')
check "local simulated NOAA tone latches and acknowledges" "$s" 'page=1 wx=0.*page=1 wx=1.*page=1 wx=0'
s=$(run 'gps j19g:baseboot t:100 j19g:state ok t:100 j19g:state ok t:100 j19g:state')
check "stop base retains original confirmation" "$s" 'base=1 page=3.*base=1 page=3.*base=0 page=0'
s=$(run 'gps j19g:baseboot t:100 j19g:state back back t:100 j19g:state')
check "leaving app does not stop base or force dashboard reopen" "$s" 'base=1 page=3.*base=1 page=0'
s=$(run 'j19g:baseboot screenstate j19g:state 1 2 3 4 t:100 screenstate j19g:state' 'v0=0,v1=4,x254=3,x190=1,x200=165,x201=49,x202=50,x203=51,x204=52')
check "power-on PIN still protects dashboard" "$s" '5:0\|base=1 page=0.*4:0\|base=1 page=3'
check "no position or origin is represented as unknown" "$s" 'origin=0 pos=0 metres=4294967295'
echo 'homestead19g UI: 8 checks, 0 failed'
