# Artifact: proof of done

## 1. Provenance

- **Engine:** calibration, first held-out set and first re-run of receipts: `fdf4c79a4cc744f5bbc02636ceb8a166d11536fd`. Second held-out set: `b6ef6d24` (lasting node names). Re-run after the repair: the commit after `2d621433` that changes `ApiProof.cpp`.
- **Machine, compiler, flags:** `data/provenance.json`. No graphics card: pictures by Mesa llvmpipe, one thread per app, four apps at a time.
- **Seeds:** 20261224, joined with the patch path. Timings and `LOOKS` readings of unsteady pieces do not repeat exactly.

## 2. Quick check (about two minutes)

```bash
INFINITE_BIN=$PWD/build-linux/Infinite docs/research/proof-of-done/scripts/kick-the-tires.sh
```

## 3. Everything (about four hours)

```bash
INFINITE_BIN=$PWD/build-linux/Infinite docs/research/proof-of-done/scripts/run_all.sh
```

## 4. Claim-to-Artifact Matrix

| Claim | Script | Raw data | Tolerance |
|---|---|---|---|
| Corpus split | `scripts/corpus.py` | `data/corpus.json` | exact |
| Calibration: P3 107 of 107, 6 of 77 good ones rejected | `scripts/plant.py calibration`, `scripts/score.py calibration` | `data/calibration.jsonl`, `data/calibration_scores.json` | 2 edits |
| H1 to H4, H6 on templates (5.1) | `scripts/plant.py held_out`, `scripts/score.py held_out` | `data/held_out.jsonl`, `data/held_out_scores.json` | scores from the rows: exact; from new rows: 3 points, times 2x |
| 15 of 20 user patches need over 30 s (5.3) | `scripts/cost.py` | `data/cost_user.json` | depends on the machine |
| Second set inconclusive (5.4) | `scripts/plant.py held_out_user`, `scripts/score.py held_out_user` | `data/held_out_user.jsonl`, `data/held_out_user_scores.json` | as above |
| H5: 111 of 111 agree, one forgery accepted (5.5) | `scripts/rerun.py held_out` | `data/held_out_rerun.jsonl`, `data/held_out_rerun_scores.json` | exact |
| After the repair none accepted (5.5) | `scripts/rerun.py held_out --skip /3d.inf --tag _fixed` | `data/held_out_rerun_fixed.jsonl`, `data/held_out_rerun_fixed_scores.json` | exact |
| The repairs hold | `tests/headless/proof/test_proof.py` | 21 tests | all pass |
