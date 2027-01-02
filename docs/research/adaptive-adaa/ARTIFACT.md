# Artifact Evaluation Appendix: `adaptive-adaa`

## Claim-to-Artifact Matrix

| Claim / Hypothesis | Reproducing Script | Output Data / Table | Tolerance / Pass Bar |
|---|---|---|---|
| **H1:** `4x + SerialGL4` vs `8x + SerialGL8` on high-gain monotonic serial chains | `scripts/run_all.sh` | `data/phase1-serial-gl.csv` | ASR ≤ −70 dB AND speedup ≥ 2.5× |
| **H2:** Adaptive `(OS, Method)` policy across full parameter grid | `scripts/run_all.sh` | `data/phase0-pareto.csv` | ≥ 90% cells ≤ −70 dB (or within 3 dB of 8×) AND ≥ 40% geomean CPU reduction |
| **H3:** Hard-curve boundary (`fold`, `crush`) at 2×/4× vs 8× | `scripts/run_all.sh` | `data/phase0-pareto.csv` | Empirical ASR table across drives 0.25..1.0 |
| **Held-out blind validation:** 60 random patches + 5 diverse musical signals | `scripts/run_all.sh` | `data/phase2-heldout.csv` | Scored once after policy lock |
| **Quick sanity check (< 5 min)** | `scripts/kick-the-tires.sh` | stdout + `data/provenance.json` | Exit code 0 |
