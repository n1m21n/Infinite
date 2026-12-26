#!/bin/sh
# Everything in data/, from the patches: about seven hours on four cores without a GPU. Needs INFINITE_BIN, xvfb and numpy.
set -e
cd "$(dirname "$0")"
export LP_NUM_THREADS=1
for s in calibration held_out; do
   xvfb-run -a python3 look.py $s --jobs 3
   python3 score.py $s
done
