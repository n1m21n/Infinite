# Artifact Evaluation & Reproducibility Roadmap

Status: `phase-0-framing`. No standalone study measurements exist yet; this directory currently provides the shared headless RPC session helper used by `docs/research/one-meaning`.

## 1. Provenance
- **Git Commit SHA:** `16e9fb440fa5a1ce9a0202b8f59d200aecd707c9` (initial `scripts/session.py` helper).

## 2. Claim-to-artifact matrix

| Component | Script | Used by |
|---|---|---|
| Isolated headless Infinite RPC session (`Session`) | `scripts/session.py` | `docs/research/one-meaning/scripts/{lines,measure,home,shipped}.py` |
