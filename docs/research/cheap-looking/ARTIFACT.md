# Artifact: cheap looking

## 1. Provenance

- **Engine:** `853e99b5` (same app as `30f43050`), held-out set. Practice `all` rows are from the first build, whose old way is the same (README 3.1). Machine, compiler, flags: `data/provenance.json`, written on the second machine; the first is described in README 5.3 and had the same processor type, compiler and Mesa.
- **Randomness:** only the bootstrap, seed 20261224.

## 2. Quick check (a few minutes, touches nothing in data/)

```bash
INFINITE_BIN=$PWD/build-linux/Infinite LP_NUM_THREADS=1 xvfb-run -a python3 docs/research/cheap-looking/scripts/look.py calibration --only templates/field --out /tmp/rows.jsonl
```

Expected: `seen`, `all` and `all again` give the same hashes. `python3 tests/headless/session/test_unseen.py` holds one piece per trap.

## 3. Everything (about 13 hours, four cores, no graphics card)

```bash
INFINITE_BIN=$PWD/build-linux/Infinite docs/research/cheap-looking/scripts/run_all.sh
```

## 4. Claim-to-Artifact Matrix

| Claim | Script | Raw data | Tolerance |
|---|---|---|---|
| Corpus split | `docs/research/proof-of-done/scripts/corpus.py`, reused as is | `docs/research/proof-of-done/data/corpus.json` | exact |
| Practice set (section 4) | `scripts/look.py calibration`, `scripts/score.py calibration` | `data/calibration.jsonl`, `data/calibration_scores.json` | sameness exact; times 20 % |
| H1 (section 5) | `scripts/look.py held_out`, `scripts/score.py held_out` | `data/held_out.jsonl`, `data/held_out_scores.json` | exact on steady patches |
| H2 to H4 (section 5) | same | same | scores from the rows: exact; new rows: times 20 % |
| What holds the slow ones back (5.1) | `scripts/where.py` | none, read from the output | the names, not the counts |
| First practice run, set aside | none (older build) | `data/calibration_first_build.jsonl` | not used |
