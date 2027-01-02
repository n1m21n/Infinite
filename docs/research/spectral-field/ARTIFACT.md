# Artifact Evaluation & Reproducibility Roadmap — Spectral Field

Follows **ACM Artifact Review and Badging v1.1** (*Artifacts Available, Evaluated — Functional/Reusable, Results Reproduced*).

## 1. Provenance
- **Git Commit SHA:** `6ad05eb5176d77cd1d9dd68f9b8136c4fa036bdf` *(see `data/provenance.json` for exact binary sha256 and Apple clang 21.0.0 flags)*
- **Archival DOI (on release):** `pending`
- **OS / Hardware:** macOS arm64 (Apple Silicon)
- **Toolchain & Build Flags:** CMake Release / Dev build (`Infinite` headless test binary)
- **Determinism / Seeds:** Fixed `Lcg` seed `12345u` in `src/app/selftest/SpectralFieldTests.cpp`

## 2. Quick Verification ("Kick the Tires", < 5 min)
```bash
./scripts/kick-the-tires.sh
```
Runs `INFINITE_SPECTRALFIELDTEST=1` headless checks (identity round-trip, zero-allocation `ProcessBlock`, failed-compile recovery, latency/Mix, and 2048/8192 timing).

## 3. Full Reproduction
```bash
INFINITE_BIN=/path/to/Infinite ./scripts/run_all.sh
```

## 4. Claim-to-Artifact Matrix

| Paper Claim / Figure / Table | Generating Script / Command | Raw Data Output | Expected Runtime | Numerical Tolerance |
|---|---|---|---|---|
| H1 partial (Phase 0: 512/2048/8192 noise in shipped app) | `./scripts/run_all.sh` (`INFINITE_SPECTRALFIELDTEST=1` + `scripts/parse_bench.py`) | `data/spectral-bench.csv` | < 10 s | $\pm 0.5\text{ dB}$ |
| **H1 full grid + 16 EBU SQAM external dry stems** (136.94–152.01 dB synthetic; 137.07–138.75 dB external; PASS) | `./scripts/fetch_stems.sh` + `./scripts/run_all.sh --phase1` (`scripts/spectral_phase1_bench.cpp`) | `data/h1-synthetic-grid.csv`, `data/h1-external-stems.csv`, `data/phase1-summary.json` | ~30 s | $\pm 0.5\text{ dB}$ |
| **H2 Zero-Alloc & Stereo CPU** (0 allocs; 1.17%–2.31% across 8 shipped + 12 held-out kernels; PASS) | `./scripts/run_all.sh --phase1` | `data/h2-heldout-cpu.csv`, `data/phase1-summary.json` | ~15 s | $\pm 10\%$ CPU variance |
| **H3 Phase-Locking Transient Ablation** (16 EBU SQAM stems, Octave up, $N=2048$; locked 0.6794 vs raw 0.9778, Wilcoxon $p=1.0$; FAIL — flat-phase bug caught) | `./scripts/run_all.sh --phase1` + `scripts/score_phase1.py` | `data/h3-phase-locking.csv`, `data/phase1-summary.json` | ~10 s | Exact deterministic |
