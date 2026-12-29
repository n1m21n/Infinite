# Artifact: one meaning

## 1. Provenance

- **Before the repair:** the engine of `fc2b0a21` (Field code as in 2.4.0). **After:** `8d71c56e` for the lines, `525352b4` for the shipped kernels; `src/core/field` is the same in both. Machine, compiler, flags: `data/provenance.json`.
- **Randomness:** the random lines (seeds 1 and 2, written out in `data/lines.json`), the rounding trials that find delicate places, and the bootstrap. All seeded.

- **Second round (README 8):** before is the same app; after is `m3`, built from the commit that registers the round. Outside lines come from three published collections named in `scripts/others.py`; the lines are in `data/others.json`, the collections are not in the repo.

**Which build.** The four-place lines can be repeated with the released 2.5.0 (`MAC_STEPS.md`). The graphics points, the quick check below and the newest tests need the engine of the study branch at [877892928](https://github.com/n1m21n/Infinite/commit/877892928), which is not in a release.

## 2. Quick check (a few minutes, touches nothing in data/)

```bash
INFINITE_BIN=$PWD/build-linux/Infinite LP_NUM_THREADS=1 xvfb-run -a python3 tests/headless/field/test_one_meaning.py
```

## 3. Everything (about an hour for the first round, three more for the second, four cores, no graphics card)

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
| R1, R2: outside lines before and after | `scripts/others.py` (needs the collections; `data/others.json` is its output), `measure.py --file others.json` | `data/others_*_lines.jsonl`, `data/others_*_scores.json` | exact |
| R3: the graphics points | `measure.py ... --graphics` | `data/held_out_five_*`, `data/others_held_out_after_*` | exact |
| R4: second driver | the same with `GALLIUM_DRIVER=softpipe` | `data/*_softpipe_*` | exact |
| R5: lines read in their own kernel | `scripts/home.py` | `data/home_*.jsonl`, `data/home_*_scores.json` | exact |
| R6, R7: vectors and noise | `scripts/lines3.py`, `measure.py --file lines3.json`, `score.py` | `data/lines3.json`, `data/lines3_*` | exact with the app of `05ae0d5b` |
| Every table in the report | `web/figures.py`, `scripts/publish.py` | `data/*_scores.json`, `data/*_causes.json`, `data/lines3_held_out_after3_lines.jsonl` | exact |
