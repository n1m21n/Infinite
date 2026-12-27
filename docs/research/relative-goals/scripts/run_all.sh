#!/bin/sh
# Every set from the start. Use the app of the commit named in ARTIFACT.md. Run nothing else heavy meanwhile.
set -e
cd "$(dirname "$0")"
for s in practice T U; do
    jobs=3; [ "$s" = T ] && jobs=1
    xvfb-run -a python3 ask.py "$s" --jobs "$jobs"
    python3 score.py "$s"
    python3 baselines.py "$s"
done
python3 ../../proof-of-done/scripts/build_tables.py
