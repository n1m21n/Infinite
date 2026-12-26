#!/bin/sh
# Everything in data/. Needs two apps, INFINITE_BEFORE (fc2b0a21) and INFINITE_AFTER, xvfb and numpy. About an hour.
set -e
cd "$(dirname "$0")"
export LP_NUM_THREADS=1
python3 lines.py
for s in practice held_out; do
   INFINITE_BIN=$INFINITE_BEFORE xvfb-run -a python3 measure.py $s before; python3 score.py $s before; python3 causes.py $s before
   INFINITE_BIN=$INFINITE_AFTER xvfb-run -a python3 measure.py $s after; python3 score.py $s after
done
xvfb-run -a python3 shipped.py run; python3 shipped.py score
