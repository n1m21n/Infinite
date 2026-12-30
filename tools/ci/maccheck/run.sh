#!/bin/bash
# usage: run.sh <app binary>. Prints RESULT lines; never fails the job.
# Round 3: does Render 3D link and draw on the Mac.
A="$1"; out="$PWD/maccheck-out"; mkdir -p "$out"
export INFINITE_NO_SCREEN=1 INFINITE_NO_UPDATE_CHECK=1
for t in RENDER3DCACHESWEEPTEST GEOTEST; do
   env HOME="$(mktemp -d)" INFINITE_$t=1 INFINITE_EXITAFTER=8 perl -e 'alarm shift; exec @ARGV' 4500 "$A" > "$out/$t.log" 2>&1
   echo "RESULT $t rc=$? last: $(tail -1 "$out/$t.log" | cut -c1-120)"
   grep -iE 'fail|error|\[pass\]' "$out/$t.log" | cut -c1-220 | head -30 | sed "s/^/R3D /"
done
