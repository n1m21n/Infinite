#!/bin/bash
# mem.sh LABEL ENV... : runs B4 m for ~3000 frames, prints phys footprint at 20 s and 80 s
LABEL=$1; shift
env INFINITE_BENCH_B4SCALE=m INFINITE_BENCH_B4FRAMES=3000 INFINITE_BENCH_UNPACED=1 INFINITE_EXITAFTER=3300 "$@" build-bench/Infinite.app/Contents/MacOS/Infinite -ApplePersistenceIgnoreState YES > /dev/null 2>&1 &
p=$!
a=0; for t in ${TS:-20 80}; do while [ $a -lt $t ]; do sleep 1; a=$((a+1)); kill -0 $p 2>/dev/null || break; done; f=$(footprint $p 2>/dev/null | grep -i "phys_footprint:" | head -1 | awk '{print $2,$3}'); echo "$LABEL t=${t}s footprint $f"; done
kill $p 2>/dev/null; wait $p 2>/dev/null
