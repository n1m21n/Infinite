#!/usr/bin/env bash
# Quick check (about 1 minute): reruns DPW studio on 2 clips and compares the metrics with method/metrics.json.
# Needs the bench from prep.py (C5_DATA, default ~/Infinite/datasets/vocalset-c5/bench) and the venv (C5_PY).
set -euo pipefail
S=$(cd "$(dirname "$0")" && pwd); DATA=${C5_DATA:-$HOME/Infinite/datasets/vocalset-c5/bench}
PY=${C5_PY:-$HOME/Infinite/datasets/.c5venv/bin/python}; T=$(mktemp -d)
mkdir -p "$T/bench/natural" "$T/bench/synthetic" "$T/r/natural/dpw_studio" "$T/r/synthetic"
for c in f1_caro_straight m3_caro_vibrato; do
  cp "$DATA/natural/$c.wav" "$DATA/natural/$c.wav.f0.npz" "$T/bench/natural/" 2>/dev/null || cp "$DATA/natural/$c.wav" "$T/bench/natural/"
  cp "$DATA/synthetic/$c.wav" "$T/bench/synthetic/"; cp "$DATA/synthetic/$c.wav.f0.npz" "$T/bench/synthetic/" 2>/dev/null || true
  "$PY" "$S/method.py" one "$T/bench/natural/$c.wav" "$T/r/natural/dpw_studio/$c.wav" --mode studio > /dev/null
done
"$PY" "$S/metrics.py" "$T/bench" "$T/r" "$T/m.json" > /dev/null
"$PY" - "$T/m.json" "$S/../method/metrics.json" <<'PY'
import json, sys
new, ref = json.load(open(sys.argv[1])), json.load(open(sys.argv[2]))
bad = 0
for k, v in new.items():
    if "/dpw_studio/" not in k:
        continue
    for m in ("note_err_c", "motion_err_c", "partial_dev_c", "env_db"):
        d = abs(v[m] - ref[k][m])
        ok = d <= 0.05
        bad += not ok
        print(("ok  " if ok else "FAIL"), k, m, round(v[m], 3), "ref", round(ref[k][m], 3))
print(bad, "failed")
sys.exit(1 if bad else 0)
PY
rm -rf "$T"
