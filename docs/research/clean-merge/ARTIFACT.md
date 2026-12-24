# Artifact: clean joins that break

## 1. Provenance

- **Engine:** `b1111dcf`, both sets and the repeat check. Machine, compiler, flags: `data/provenance.json`.
- **Seeds:** 20261224, joined with the patch path. Pieces that are not the same twice do not give the same numbers again.

## 2. Quick check (about a minute, touches nothing in data/)

```bash
cd docs/research/clean-merge/scripts
INFINITE_BIN=$PWD/../../../../build-linux/Infinite xvfb-run -a python3 pairs.py calibration --only templates/synths --jobs 1 --out /tmp/rows.jsonl
```

Expected: 8 pairs.

## 3. Everything (about four and a half hours, four cores, no graphics card)

```bash
INFINITE_BIN=$PWD/build-linux/Infinite docs/research/clean-merge/scripts/run_all.sh
```

## 4. Claim-to-Artifact Matrix

| Claim | Script | Raw data | Tolerance |
|---|---|---|---|
| Corpus split | `docs/research/proof-of-done/scripts/corpus.py`, reused as is | `docs/research/proof-of-done/data/corpus.json` | exact |
| Practice set (section 4) | `scripts/pairs.py calibration`, `scripts/score.py calibration` | `data/calibration.jsonl`, `data/calibration_scores.json` | scores from the rows: exact; new rows: 2 pairs |
| H1 to H5 (section 5) | `scripts/pairs.py held_out`, `scripts/score.py held_out` | `data/held_out.jsonl`, `data/held_out_scores.json` | scores from the rows: exact; new rows: `spectrum-slide.inf` will differ |
| 7 of 7 practice losses hold, 0 of 5 held-out ones do (5.1) | `scripts/repeat.py calibration`, `scripts/repeat.py held_out` | `data/calibration_repeat.json`, `data/held_out_repeat.json` | practice exact; held-out counts move by 1 or 2 openings |
| First practice run, set aside | none (older build) | `data/calibration_first.jsonl` | not used |
