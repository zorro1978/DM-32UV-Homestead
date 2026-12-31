#!/bin/sh
# The former VOR database and Games source are not present in homestead4 or later.
# Fail if the removed functionality is accidentally linked or re-exposed;
# keep testing the surviving receiver tools.
set -eu
sim=${SIM:-build/sim}
out=$(mktemp)
trap 'rm -f "$out"' EXIT HUP INT TERM
if grep -Eq '\bA_(VOR|GAMES)\b' src/ui/route.h; then
    echo "FAIL removed app enum returned"; exit 1
fi
if nm "$sim" | grep -Eq ' [Tt] (vor_(open|draw|tick|key|get|near)|games_(open|draw|key)|game_(open|draw|key))$'; then
    echo "FAIL removed app linked"; exit 1
fi
got=$(SIM_FLASH=/nonexistent "$sim" 'openapp:FCOUNT appis:FCOUNT back openapp:TONE appis:TONE back openapp:RSSI appis:RSSI' "$out")
[ "$got" = '1|1|1|' ] || { echo "FAIL remaining receiver tools: $got"; exit 1; }
echo "removed_tools_test: retired VOR/Games absent; frequency counter, tone finder, signal graph present"
