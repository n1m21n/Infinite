#!/bin/sh
# Everything in data/. Needs two apps, INFINITE_BEFORE (fc2b0a21) and INFINITE_AFTER, xvfb and numpy. About four hours, most of it softpipe.
set -e
cd "$(dirname "$0")"
export LP_NUM_THREADS=1
python3 lines.py
for s in practice held_out; do
   INFINITE_BIN=$INFINITE_BEFORE xvfb-run -a python3 measure.py $s before; python3 score.py $s before; python3 causes.py $s before
   INFINITE_BIN=$INFINITE_AFTER xvfb-run -a python3 measure.py $s after; python3 score.py $s after
done
xvfb-run -a python3 shipped.py run; python3 shipped.py score

# second round: lines by other people (data/others.json, made by others.py), a fifth place, a second driver, lines in their own kernel
for s in practice held_out; do
   INFINITE_BIN=$INFINITE_BEFORE xvfb-run -a python3 measure.py $s before --file others.json; python3 score.py others_$s before
   INFINITE_BIN=$INFINITE_AFTER xvfb-run -a python3 measure.py $s after --file others.json --graphics; python3 score.py others_$s after
   GALLIUM_DRIVER=softpipe INFINITE_BIN=$INFINITE_AFTER xvfb-run -a python3 measure.py $s softpipe --file others.json --graphics --lines-at-once 200; python3 score.py others_$s softpipe
   INFINITE_BIN=$INFINITE_BEFORE xvfb-run -a python3 home.py $s before; python3 home.py $s before score
   INFINITE_BIN=$INFINITE_AFTER xvfb-run -a python3 home.py $s after; python3 home.py $s after score
done
INFINITE_BIN=$INFINITE_AFTER xvfb-run -a python3 measure.py held_out five --kind written --graphics; python3 score.py held_out five
GALLIUM_DRIVER=softpipe INFINITE_BIN=$INFINITE_AFTER xvfb-run -a python3 measure.py held_out softpipe --kind written --graphics --lines-at-once 200; python3 score.py held_out softpipe
# third round: vectors and noise over space
python3 lines3.py
for s in practice held_out; do
   INFINITE_BIN=$INFINITE_AFTER xvfb-run -a python3 measure.py $s after3 --file lines3.json --kind vector,noise --graphics; python3 score.py lines3_$s after3
done
python3 build_tables.py
