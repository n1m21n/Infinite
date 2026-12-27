#!/bin/sh
# One practice piece, both wordings: INFINITE_BIN=<app> docs/research/relative-goals/scripts/kick-the-tires.sh
set -e
cd "$(dirname "$0")"
python3 score.py practice > /dev/null && echo "stored practice rows score"
out=$(mktemp)
xvfb-run -a python3 ask.py practice --jobs 1 --only authoring/modulation --out "$out"
echo "$(grep -c findings "$out") edits proved, rows in $out"
