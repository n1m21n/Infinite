#!/bin/sh
# Everything in data/, from the patches: about three hours on four cores without a GPU. Needs INFINITE_BIN, xvfb, numpy and Pillow.
set -e
cd "$(dirname "$0")"
export LP_NUM_THREADS=1
R=${RECEIPTS:-$(mktemp -d)}
for s in calibration held_out; do
   xvfb-run -a python3 plant.py $s --jobs 4 --receipts "$R/$s"
   python3 score.py $s
done
xvfb-run -a python3 rerun.py held_out --receipts "$R/held_out" --jobs 4
