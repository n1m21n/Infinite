#!/bin/bash
# usage: run.sh APP LABEL [ENV=VAL...]  -> one line: label p50 p95 p99 max
APP="$1"; LABEL="$2"; shift 2
log=$(mktemp)
env INFINITE_BENCH_B4SHADOW=2048 INFINITE_BENCH_GPUTIMERS=0 INFINITE_BENCH_UNPACED=1 "$@" INFINITE_EXITAFTER=${EXITAFTER:-160} "$APP" -ApplePersistenceIgnoreState YES > "$log" 2>&1
j=$(grep '^BENCH_JSON ' "$log" | tail -1 | sed 's/^BENCH_JSON //')
if [ -z "$j" ]; then echo "$LABEL NO_JSON $(tail -3 $log | tr '\n' ' ')"; else
python3 -c "import json,sys;d=json.loads(sys.argv[1]);f=d['frame_ms'];print(sys.argv[2], 'p50 %.1f p95 %.1f p99 %.1f max %.0f' % (f['p50'],f['p95'],f['p99'],f['max']), 'bodies %.1f swap %.1f' % (d['stages_cpu_ms']['node_bodies'], d['stages_cpu_ms']['swap']), 'audio', d.get('audio'))" "$j" "$LABEL"; fi
rm -f "$log"
