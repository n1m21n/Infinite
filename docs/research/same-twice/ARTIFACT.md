# Artifact: same twice

## 1. Provenance

- **Before:** app of commit `fc2b0a21`. **After:** app of commit `05ae0d5b`.
- **Machine, compiler, flags:** `data/provenance.json`. No graphics card: pictures by Mesa llvmpipe, one thread per app.
- **Build here:** as in `docs/research/HANDOFF.md`, "Build".

## 2. Quick check

```bash
INFINITE_BIN=<after> docs/research/same-twice/scripts/kick-the-tires.sh
```

## 3. Everything

```bash
BEFORE=<build of fc2b0a21> AFTER=<build of 05ae0d5b> docs/research/same-twice/scripts/run_all.sh
```

## 4. Claim-to-Artifact Matrix

| Claim | Script | Raw data | Tolerance |
|---|---|---|---|
| Sets (3.1) | written by hand from a seeded draw | `data/corpus.json` | exact |
| H1, H2 | `scripts/play.py held_out --tag before`, `scripts/score.py held_out before` | `data/held_out_before.jsonl` | which pieces differ can change from run to run: 5 points |
| H3 | `scripts/play.py calibration --tag before` | `data/calibration_before.jsonl` | as above |
| H4, H5 | `scripts/play.py held_out --tag after`, `scripts/score.py held_out after` | `data/held_out_after.jsonl` | as above |
