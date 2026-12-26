# Artifact: one meaning

## 1. Provenance

- **Before the repair:** the engine of `fc2b0a21` (Field code as in 2.4.0). **After:** `8d71c56e` for the lines, `525352b4` for the shipped kernels; `src/core/field` is the same in both. Machine, compiler, flags: `data/provenance.json`.
- **Randomness:** the random lines (seeds 1 and 2, written out in `data/lines.json`), the rounding trials that find delicate places, and the bootstrap. All seeded.

## 2. Quick check (a few minutes, touches nothing in data/)

```bash
INFINITE_BIN=$PWD/build-linux/Infinite LP_NUM_THREADS=1 xvfb-run -a python3 tests/headless/field/test_one_meaning.py
```

## 3. Everything (about an hour, four cores, no graphics card)

```bash
INFINITE_BEFORE=<app of fc2b0a21> INFINITE_AFTER=$PWD/build-linux/Infinite docs/research/one-meaning/scripts/run_all.sh
```

## 4. Claim-to-Artifact Matrix

| Claim | Script | Raw data | Tolerance |
|---|---|---|---|
| The lines | `scripts/lines.py` | `data/lines.json` | exact |
| Practice and held-out agreement, H1, H3 | `scripts/measure.py`, `scripts/score.py` | `data/*_lines.jsonl` (one row per line), `data/*_scores.json`. The answers at all 256 places are not in the repo (size); `measure.py` makes them again | written lines: exact; random: 2 lines, another graphics driver may round differently |
| H2, the ten causes | `scripts/causes.py` | `data/practice_before_causes.json` | exact |
| H4, H5, shipped kernels | `scripts/shipped.py` | `data/shipped.jsonl`, `data/shipped_scores.json` | sameness exact; cost 5 points |
