#!/bin/bash
# usage: run.sh <before.app binary> <after.app binary>. Prints RESULT lines; never fails the job.
B="$1"; A="$2"; out="$PWD/maccheck-out"; mkdir -p "$out"
export INFINITE_NO_SCREEN=1 INFINITE_NO_UPDATE_CHECK=1
run() { # name seconds binary env...
   local name="$1" secs="$2" bin="$3"; shift 3
   env HOME="$(mktemp -d)" "$@" perl -e 'alarm shift; exec @ARGV' "$secs" "$bin" > "$out/$name.log" 2>&1
   echo "RESULT $name rc=$? fail=$(grep -cE '\[FAIL\]|^FAIL| FAIL ' "$out/$name.log") :: $(tail -1 "$out/$name.log" | cut -c1-120)"
}
for t in DSPTEST SYNTHSIMDTEST ALIASTEST FXAUDIT; do run "after-$t" 900 "$A" "INFINITE_$t=1" INFINITE_EXITAFTER=8; done
for r in 1 2; do
   for v in before after; do
      bin="$B"; [ $v = after ] && bin="$A"
      run "$v-sim$r" 1500 "$bin" INFINITE_SIMSPEED=1 INFINITE_EXITAFTER=8 "INFINITE_SIMSPEED_ONLY=cloth_100,rb_250,fluid_half,smoke_96,fire_96,liquid_64,liquid_thick,sand_64,snow_64"
      grep '^SIMSPEED' "$out/$v-sim$r.log" | sed "s/^/$v$r /" | cut -c1-260
   done
done
for v in before after; do
   bin="$B"; [ $v = after ] && bin="$A"
   for n in Terrain Displacement Liquid "Render 3D"; do
      run "$v-cook-$n" 600 "$bin" "INFINITE_COOKSWEEPTEST=$n" INFINITE_EXITAFTER=200
      grep '^COOKSWEEPTEST row' "$out/$v-cook-$n.log" | sed "s/^/$v /"
   done
   run "$v-GEOTEST" 900 "$bin" INFINITE_GEOTEST=1 INFINITE_EXITAFTER=8
   grep -E 'ms/frame' "$out/$v-GEOTEST.log" | tail -3 | sed "s/^/$v /"
   run "$v-R3DSWEEP" 900 "$bin" INFINITE_RENDER3DCACHESWEEPTEST=1 INFINITE_EXITAFTER=8
done
# Render 3D passes: new code against old, and with the all-at-once pass switched off.
for s in 0 1; do for sh in 0 2; do
   for m in before after after-nomrt; do
      bin="$A"; [ $m = before ] && bin="$B"; extra=INFINITE_MACCHECK=1; [ $m = after-nomrt ] && extra=INFINITE_R3D_NO_MRT=1
      d="$out/pass/s$s-sh$sh-$m"; mkdir -p "$d"
      run "pass-s$s-sh$sh-$m" 600 "$bin" INFINITE_RENDER3DCACHESWEEPTEST=1 INFINITE_EXITAFTER=8 INFINITE_R3D_SAMPLES=$s INFINITE_R3D_SHADING=$sh "INFINITE_R3D_DUMP_PASSES=$d" $extra
   done
   for m in before after-nomrt; do
      echo "RESULT passes s=$s shading=$sh after vs $m: files=$(ls "$out/pass/s$s-sh$sh-after" | wc -l | tr -d ' ') different=$(diff -rq "$out/pass/s$s-sh$sh-after" "$out/pass/s$s-sh$sh-$m" | wc -l | tr -d ' ')"
   done
done; done
run "after-VIEW2DTEST" 1500 "$A" INFINITE_VIEW2DTEST=1
grep -E '\[FAIL\]|\[gap\]' "$out/after-VIEW2DTEST.log" | cut -c1-200
echo "RESULT view2d pass=$(grep -c '\[pass\]' "$out/after-VIEW2DTEST.log")"
