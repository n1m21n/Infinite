#!/bin/bash
# usage: run.sh <before.app binary> <after.app binary>. Prints RESULT lines; never fails the job.
# Round 2: the three checks round 1 could not judge without the old code beside the new.
B="$1"; A="$2"; out="$PWD/maccheck-out"; mkdir -p "$out"
export INFINITE_NO_SCREEN=1 INFINITE_NO_UPDATE_CHECK=1
run() { # name seconds binary env...
   local name="$1" secs="$2" bin="$3"; shift 3
   env HOME="$(mktemp -d)" "$@" perl -e 'alarm shift; exec @ARGV' "$secs" "$bin" > "$out/$name.log" 2>&1
   echo "RESULT $name rc=$? last: $(tail -1 "$out/$name.log" | cut -c1-120)"
}
for v in before after; do
   bin="$B"; [ $v = after ] && bin="$A"
   run "$v-ALIASTEST" 900 "$bin" INFINITE_ALIASTEST=1 INFINITE_EXITAFTER=10
   grep -E 'FAIL' "$out/$v-ALIASTEST.log" | cut -c1-200 | sed "s/^/ALIAS $v /"
   run "$v-R3DSWEEP" 900 "$bin" INFINITE_RENDER3DCACHESWEEPTEST=1 INFINITE_EXITAFTER=8
   grep -iE 'fail|error|incomplete' "$out/$v-R3DSWEEP.log" | cut -c1-220 | head -30 | sed "s/^/R3D $v /"
done
run before-VIEW2DTEST 5400 "$B" INFINITE_VIEW2DTEST=1 &
run after-VIEW2DTEST 5400 "$A" INFINITE_VIEW2DTEST=1 &
wait
for v in before after; do
   grep -E '\[FAIL\]' "$out/$v-VIEW2DTEST.log" | cut -c1-200 > "$out/$v-view2d-fails.txt"
   sed "s/^/VIEW2D $v /" "$out/$v-view2d-fails.txt"
   echo "RESULT view2d $v pass=$(grep -c '\[pass\]' "$out/$v-VIEW2DTEST.log") fail=$(wc -l < "$out/$v-view2d-fails.txt" | tr -d ' ')"
done
