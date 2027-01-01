# Artifact Evaluation & Reproducibility Roadmap — AI Engine

Status: `published` (H1 confirmed on dev + 81-task held-out test; H2 killed on 10-task C5 swarm A/B).

## 1. Provenance
- **Git Commit SHA:** `cfcca1d534a54bf28d54c8f10d444d94f37282e3` *(see `data/provenance.json` for earlier dev run SHAs and shipped `Infinite.app` sha256)*.
- **Benchmark:** `bench_v3@c111a8fc` (dev split `n = 39`, held-out test split `n = 81`) + 10-task C5 multi-domain A/V suite.
- **Compute:** Apple M2, 8 GB RAM, macOS (`Infinite.app` headless oracle).

## 2. Claim-to-artifact matrix

| Claim / table | Generating script | Raw data output |
|---|---|---|
| Reference oracle 39/39 sanity check | `tools/ai-engine/c1_bench.py` | `data/c1-reference-dev.json` |
| Haiku 5.5 dev C4 lift (20/39 → 30/39, +25.6 pp) | `tools/ai-engine/c1_bench.py [--context]` | `data/c1-haiku-dev-c4base.json`, `data/c1-haiku-dev-c4.json` |
| **H1 held-out test (81 tasks, Gemini Hydrogen Medium): 55/81 → 61/81 (+7.4 pp pass, +8.7 pp compile)** | `tools/ai-engine/c1_bench.py --replay` | `data/c1-hydrogen-test-c4base.json`, `data/c1-hydrogen-test-c4.json` |
| **H2 C5 Swarm A/B (10 multi-domain A/V tasks, Gemini Hydrogen Medium): 6/10 vs 6/10 (KILLED)** | `tools/ai-engine/c5_swarm.py` + headless `Infinite --edit` | `data/c5-swarm-hydrogen-ab.json`, `data/c5-swarm-ab.json` |
