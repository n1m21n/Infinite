# Artifact: brighter than what?

## 1. Provenance

- **App:** commit `05ae0d5b` for T and U (the commit that locked the method, README 3.1).
- **Machine, compiler, flags:** `data/provenance.json`. No graphics card: pictures by Mesa llvmpipe, one thread per app.
- **Build here:** as in `docs/research/HANDOFF.md`, "Build".

## 2. Quick check

```bash
INFINITE_BIN=<build of 05ae0d5b> docs/research/relative-goals/scripts/kick-the-tires.sh
```

## 3. Everything

```bash
INFINITE_BIN=<build of 05ae0d5b> docs/research/relative-goals/scripts/run_all.sh
```

## 4. Claim-to-Artifact Matrix

| Claim | Script | Raw data | Tolerance |
|---|---|---|---|
| Sets fixed by seed and hash | `scripts/corpus.py` | `data/corpus.json` | exact |
| Practice rates (README 4) | `scripts/ask.py practice`, `scripts/score.py practice` | `data/practice.jsonl`, `data/practice_scores.json` | scores from rows: exact |
| H1 to H3 on T | `scripts/ask.py T`, `scripts/score.py T` | `data/T.jsonl`, `data/T_scores.json` | from rows: exact; new rows: 3 points |
| H4, H5 on U | `scripts/ask.py U`, `scripts/score.py U` | `data/U.jsonl`, `data/U_scores.json` | pieces judged depends on the machine |
| Simpler checks and sign test (3.2) | `scripts/baselines.py` | `data/*_baselines.json` | exact |
