# Artifact Evaluation & Reproducibility Roadmap

Status: measuring. Early `bench_v3` dev runs and C5 pilot A/B are committed; held-out test evaluation is pending.

## 1. Provenance
- **Git Commit SHA:** `4420527bbfdb0cb6ade45a08830ffcc8f3901d00` (with earlier C1/C4 runs at `bb15539b6bc636aaf118b87218c5405b99528328` and `bd6219eb0e2239d6eaa0c09830ba643428367d94`).
- **Benchmark:** `bench_v3@c111a8fc` (dev split, `n = 39`).
- **Compute:** Apple M2, 8 GB RAM, macOS (`build-dev/Infinite.app/Contents/MacOS/Infinite`).

## 2. Claim-to-artifact matrix

| Claim / table | Generating script | Raw data output |
|---|---|---|
| Reference oracle 39/39 sanity check | `tools/ai-engine/c1_bench.py` | `c1-reference-dev.json` |
| Haiku one-shot baseline (23/39) | `tools/ai-engine/c1_bench.py` | `c1-haiku-dev.json` |
| Haiku Python engine no-context baseline (20/39) | `tools/ai-engine/c1_bench.py` | `c1-haiku-dev-c4base.json` |
| Haiku Python engine + C4 task context (30/39) | `tools/ai-engine/c1_bench.py --context` | `c1-haiku-dev-c4.json` |
| C5 Swarm pilot A/B (`n = 2`) | `tools/ai-engine/c5_swarm.py` | `c5-swarm-ab.json` |
