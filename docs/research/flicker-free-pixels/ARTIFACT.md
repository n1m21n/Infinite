# Artifact Evaluation & Reproducibility Roadmap — Flicker-Free Pixels

Status: `measuring` (Phase 0 complete for B4, Corpus P extraction, Corpus G generation, and B1/B3 baseline on all 22 in-scope shipped presets).

## 1. Provenance
- **Git Commit SHA:** `edbbfa4923e36619d63366c9c445d42815cc81d7` (see `data/provenance.json` for exact binary sha256 and timestamp).
- **Compute:** Apple M2, 8 GB RAM, macOS (`640x360` corpus oracle; `1080p` planned for H2 cost and clips).
- **Determinism / Seeds:** fixed seed `20261122` for calibration set G (`corpus/G.json`); seed `20261123` locked for blind set B (D4, not yet generated).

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
| Phase 0 baseline flicker B1 & fixed-F B3 on Corpus P (60/30/24 fps) | `scripts/run_all.sh` (`scripts/oracle.py`) | `data/phase0-P.csv`, `data/provenance.json` |
| Predictor accuracy & Spearman ρ (H1) | `scripts/run_all.sh` (planned) | `data/phase1-predictions.csv` |
| Per-kernel vs fixed-shutter GPU time (H2) | `scripts/run_all.sh` (planned) | `data/phase2-cost.csv` |
| Modulated set M comparison (H3) | `scripts/run_all.sh` (planned) | `data/phase3-modulated.csv` |
| Blind set B held-out score (H1–H3) | `scripts/run_all.sh` (planned) | `data/phase4-heldout.csv` |
| 20-pair blind clip check & contact sheet (H4) | `scripts/kick-the-tires.sh` (planned) | `results/contact-sheet.png`, `results/clips/` |
