#!/bin/sh
# About a minute: the regression test, then one patch planted and scored without touching data/.
set -e
cd "$(dirname "$0")"
R=$(mktemp -d)
xvfb-run -a python3 ../../../../tests/headless/proof/test_proof.py
xvfb-run -a python3 plant.py calibration --only templates/synths --jobs 1 --receipts "$R" --out "$R/rows.jsonl"
grep -c '"verdict"' "$R/rows.jsonl"
