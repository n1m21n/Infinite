#!/bin/sh
# One template five ways, scored: INFINITE_BIN=<app> docs/research/same-twice/scripts/kick-the-tires.sh
set -e
cd "$(dirname "$0")"
python3 score.py calibration after > /dev/null && echo "stored calibration rows score"
out=$(mktemp)
xvfb-run -a python3 play.py calibration --jobs 3 --tag kick --only templates/synths --out "$out"
echo "$(wc -l < "$out") runs in $out"
