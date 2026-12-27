#!/bin/sh
# Every run from the start. BEFORE and AFTER are builds of the two commits in ARTIFACT.md. Run nothing else heavy meanwhile.
set -e
cd "$(dirname "$0")"
export LP_NUM_THREADS=1
for run in "calibration before $BEFORE" "held_out before $BEFORE" "held_out after $AFTER" "calibration after $AFTER"; do
    set -- $run
    INFINITE_BIN=$3 xvfb-run -a python3 play.py "$1" --jobs 3 --tag "$2"
    python3 score.py "$1" "$2"
done
