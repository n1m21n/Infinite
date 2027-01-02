# Artifact Evaluation & Reproducibility Roadmap — Flicker-Free Pixels

Status: `killed` (all phases 0–5 complete: H1 confirmed on blind set B at locked commit `b0c89c503`; H2, H3, and H4 failed as registered; closed transparently as a negative/mixed result).

## 1. Provenance
- **Git Commit SHA:** `b0c89c503d6f5532439186cfe396833027f7fdc5` (predictor + calibration lock before blind set B; see `data/provenance.json` for exact binary sha256 and timestamps).
- **Compute:** Apple M2, 8 GB RAM, macOS (`640x360` for Corpus P; `160x90` for Corpus G and B; `1080p` planned for H2 cost and clips).
- **Determinism / Seeds:** fixed seed `20261122` for calibration set G (`corpus/G.json`); seed `20261123` for blind set B (`corpus/B.json`, D4).

## 2. Quick Verification ("Kick the Tires", < 30 s)
```bash
./scripts/kick-the-tires.sh
```
Re-extracts Corpus P, regenerates Corpus G, and runs the 64-sample linear-light oracle on 2 shipped presets (`P-02`, `P-19`) at 60 and 24 fps.

## 3. Claim-to-artifact matrix

| Claim / figure | Generating script | Raw data output |
|---|---|---|
| Shipped preset corpus P (22 in-scope of 45) | `scripts/extract_presets.py` | `corpus/P.json` |
| Calibration corpus G (200 kernels, seed 20261122) | `scripts/gen_kernels.py` | `corpus/G.json` |
| Blind set B (200 kernels, seed 20261123, D4) | `scripts/gen_blind_b.py` | `corpus/B.json` |
| Phase 0 baseline flicker B1 & fixed-F B3 on Corpus P (60/30/24 fps) | `scripts/run_all.sh` (`scripts/oracle.py`) | `data/phase0-P.csv`, `data/provenance.json` |
| Calibration baseline on Corpus G (200 kernels × 60/30/24 fps) | `scripts/oracle.py` | `data/phase0-G.csv` |
| Locked predictor calibration & G/P fit | `scripts/score_h1.py` (`scripts/predictor.py`) | `data/model_cal.json`, `data/phase1-G-pred.csv`, `data/phase1-P-pred.csv` |
| **H1 held-out blind score on B** (92.75% right/+1, 0.24% under, ρ=0.8023) | `scripts/oracle.py` + `scripts/score_h1.py` | `data/phase4-B.csv`, `data/phase4-B-pred.csv` |
| **H2 1080p GPU ms/pass (B2) & savings vs fixed F** (B: 8.41% pred / 64.97% oracle; P: 44.46% pred / 76.28% oracle) | `scripts/bench_h2.py` | `data/phase2-cost-P.csv`, `data/phase2-h2-summary.json` |
| **H3 Modulated set M comparison** (aware 77.19% / 0.00% under vs blind 65.61% / 19.30% under) | `scripts/gen_mod_m.py` + `scripts/oracle.py` + `scripts/score_h3.py` | `corpus/M.json`, `data/phase3-M.csv`, `data/phase3-M-aware.csv`, `data/phase3-M-blind.csv`, `data/phase3-h3-summary.json` |
| **H4 20-pair blind clip set, contact sheet & verdict** (seed `20261125`, 24 fps, rendered via `ire`; owner blind score **8 / 20 — FAIL**, p = 0.8684) | `scripts/make_h4_clips.py` | `data/h4-manifest.json`, `data/h4-result.json`, `results/contact-sheet.png` |
| **Phase 5 Web Lab Note** | `web/note.md`, `web/references.json` | `web/note.md` |
