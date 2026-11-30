#!/bin/bash
# Usage: BISECT_DIR=<worktree> BISECT_MS=<cutoff> [BISECT_ENV=INFINITE_LIVE_ENGINE=16] [IBUILD=<newer ibuild.py copy>] git bisect run tools/perf/b4/bisect_step.sh
# Old commits have no bench build mode: copy today's scripts/ibuild.py into the bisect worktree as an untracked file and pass it as IBUILD.
# git bisect run step: build bench, one GL B4 m run; good if p50 < 20 ms
S=$(cd "$(dirname "$0")" && pwd)
cd "${BISECT_DIR:?set BISECT_DIR to the bisect worktree}" || exit 128
git submodule update --init --recursive -q 2>/dev/null
python3 "${IBUILD:-scripts/ibuild.py}" build --mode bench --jobs 2 > /dev/null 2>&1 || { echo "$(git rev-parse --short HEAD) BUILD_FAIL" >> ${BISECT_LOG:-/tmp/b4_bisect.log}; exit 125; }
out=$(bash $S/run.sh build-bench/Infinite.app/Contents/MacOS/Infinite "$(git rev-parse --short HEAD)" INFINITE_BENCH_B4SCALE=m $BISECT_ENV)
echo "$out $(git log -1 --format=%ad --date=short)" >> ${BISECT_LOG:-/tmp/b4_bisect.log}
p=$(echo "$out" | awk '{for(i=1;i<=NF;i++) if($i=="p50") print $(i+1)}')
[ -z "$p" ] && exit 125
python3 -c "import sys; sys.exit(0 if float("$p") < ${BISECT_MS:-20} else 1)"
