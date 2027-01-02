# Artifact Evaluation Appendix: `interactive-modal-acoustics`

## Claim-to-Artifact Matrix

| Claim / Hypothesis | Reproducing Script | Output Data / Table | Tolerance / Pass Bar |
|---|---|---|---|
| **H1:** QEM vs. Uniform Grid Clustering (`Cluster`) pitch/overtone error in cents | `scripts/run_all.sh` | `data/phase0-calibration.csv` | ≥ 2.0× lower median overtone error at `vertexCap = 800` |
| **H2:** Edge-length-regularized QEM vs. pure QEM (`alpha = 0`) | `scripts/run_all.sh` | `data/phase0-calibration.csv` | ≥ 20% lower median error vs. pure QEM |
| **H3:** End-to-end coarsen + solve time on 8 GB M2 | `scripts/run_all.sh` | `data/phase0-calibration.csv` | Median ≤ 50 ms at `vertexCap = 800` |
| **Held-out blind validation:** 10 unseen procedural 3D shapes (seed `20270102`) | `scripts/run_all.sh` | `data/phase1-heldout.csv` | Scored once after method lock |
| **Quick sanity check (< 5 min)** | `scripts/kick-the-tires.sh` | stdout + `data/provenance.json` | Exit code 0 |
