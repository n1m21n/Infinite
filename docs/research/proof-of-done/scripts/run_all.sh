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
xvfb-run -a python3 cost.py --jobs 4        # the build with lasting names (README 5.2); the sets above used the one before it
xvfb-run -a python3 plant.py held_out_user --jobs 4 --receipts "$R/held_out_user"
python3 score.py held_out_user
xvfb-run -a python3 rerun.py held_out --receipts "$R/held_out" --jobs 4
