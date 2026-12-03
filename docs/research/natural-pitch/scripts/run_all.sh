#!/usr/bin/env bash
# Full reproduction (a few hours on an M2): fetch, prep, baseline renders, method, metrics, held-out set,
# listening set. Everything goes under C5_ROOT (default ~/Infinite/datasets/vocalset-c5-rerun), never over
# the study's own data. INFINITE_BIN must be the pinned 2.1.0 binary (sha256 baadb6e51dbcd33e...).
set -euo pipefail
S=$(cd "$(dirname "$0")" && pwd); D=${C5_ROOT:-$HOME/Infinite/datasets/vocalset-c5-rerun}
PY=${C5_PY:-$HOME/Infinite/datasets/.c5venv/bin/python}; APP=${INFINITE_BIN:?set INFINITE_BIN}
mkdir -p "$D/audio" "$D/heldout/audio"
"$PY" "$S/fetch_vocalset.py" list "$D/members.txt"
"$PY" "$S/select_subset.py" "$D/members.txt" > "$D/subset.txt"
"$PY" "$S/select_subset.py" "$D/members.txt" --held-out > "$D/heldout/subset.txt"
for R in "$D" "$D/heldout"; do
  "$PY" "$S/fetch_vocalset.py" get "$R/subset.txt" "$R/audio"
  "$PY" "$S/prep.py" "$R/audio" "$R/bench"
done
"$PY" "$S/render.py" "$APP" "$D/bench" "$D/renders"
"$PY" "$S/render.py" "$APP" "$D/heldout/bench" "$D/heldout/renders" --only pass,ks_g0,ks_g60
for R in "$D" "$D/heldout"; do
  "$PY" "$S/method.py" batch "$R/bench" "$R/renders"
  "$PY" "$S/metrics.py" "$R/bench" "$R/renders" "$R/metrics.json"
  "$PY" "$S/summarize.py" "$R/metrics.json" "$R/tables.md" > /dev/null
  "$PY" "$S/f0_check.py" "$R/bench" > "$R/f0_check.md"
done
"$PY" "$S/listening.py" "$D/renders" "$D/bench" "$D/listening"
echo "done: compare $D/tables.md with method/tables.md and $D/heldout/tables.md with data/heldout-tables.md"
