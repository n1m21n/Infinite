---
title: "Geometry Coarsening vs. Acoustic Pitch Fidelity for Real-Time 3D Modal Instruments"
slug: "interactive-modal-acoustics"
status: "published"
owner: "namansoni"
date: "2027-01-02"
prior_art: "docs/prior-art/2027-01-02-interactive-modal-acoustics.md"
commit_sha: "c7b39765bb5c580594d85df3b1e93901343f41c3"
---

# Geometry Coarsening vs. Acoustic Pitch Fidelity for Real-Time 3D Modal Instruments

## 1. Problem & Signal / Execution Model

- **Problem:** Infinite's `ShapeResonator` lets artists turn any sculpted 3D mesh (a bell, singing bowl, plate, bar, or surreal object) into a playable physical instrument by solving the surface-Laplacian eigenproblem $S \phi = \lambda M \phi$. While our recent RCM Skyline $LDL^T$ + Adaptive Shift-Invert Lanczos solver (`30b725920`) reduced solve time to 6–27 ms for $N \le 2500$, meshes larger than `vertexCap` are still coarsened by **iterative uniform-grid vertex clustering (`Cluster`)**. Uniform grid clustering ignores surface topology (risking welding opposing walls of thin shells or bells), produces jagged boundaries, and overshoots `vertexCap` in coarse 1.25× cell-size jumps.
- **Model:** Triangle meshes of 4,000–10,000 vertices coarsened to `vertexCap ∈ {400, 800, 1500}`, solved via `MeshModalSolver::Solve` (cotangent stiffness with obtuse-weight clamping `wt = max(w, 0)`, lumped vertex-area mass, free Neumann boundary, `maxModes = 24`). Ground truth is the uncoarsened high-resolution mesh solved with the same exact operator. Hardware budget: Apple M2 (8 GB unified RAM), single worker thread, interactive target ≤ 50 ms end-to-end (coarsen + modal solve).
- **Assumptions:** `Float32` input vertices, `Float64` stiffness/mass assembly and eigensolve. Frequencies are proportional to $\omega_k \propto \sqrt{\lambda_k}$.

## 2. Formal Definitions & Theoretical Bounds

- **Fundamental Pitch Drift (cents):**
  $$\Delta f_0 = 1200 \left| \log_2 \sqrt{\frac{\lambda_0^{\text{coarse}}}{\lambda_0^{\text{ref}}}} \right| = 600 \left| \log_2 \frac{\lambda_0^{\text{coarse}}}{\lambda_0^{\text{ref}}} \right|$$
- **Overtone Ratio Error (cents, modes $k = 1 \dots K-1$, $K = 16$):** Because `ShapeResonator` tunes the fundamental $\lambda_0$ to the MIDI note and uses the ratios $r_k = \sqrt{\lambda_k / \lambda_0}$ to set the timbre/inharmonicity of all upper partials, the musical timbre error of mode $k$ is:
  $$E_k = 600 \left| \log_2 \left(\frac{\lambda_k^{\text{coarse}} / \lambda_0^{\text{coarse}}}{\lambda_k^{\text{ref}} / \lambda_0^{\text{ref}}}\right) \right|$$
  We report both **median $E_k$** and **p95 $E_k$** across modes $1 \dots 15$ (human just-noticeable pitch difference for complex tones is ~5–15 cents; > 50 cents is half a semitone out of tune!).
- **Why Pure QEM Can Hurt Cotangent Laplacians (Hypothesis):** Garland & Heckbert QEM minimizes plane-distance error $v^T Q v$, which equals 0 on flat regions regardless of triangle aspect ratio — potentially creating long skinny/obtuse triangles whose cotangent weights turn negative and get clamped to 0 in `MeshModalSolver`. Adding a mild **edge-length regularizer** $\text{cost}(u, v) = v'^T (Q_u + Q_v) v' + \alpha \|p_u - p_v\|^2$ (with boundary-plane weighting to preserve free Neumann edges) penalizes long-edge collapses and keeps triangles well-shaped for FEM stiffness.
- **Floating-Point & Numerical Caveats:** On symmetric shapes with degenerate eigenvalues (e.g., spheres, symmetric bells/bowls), individual mode indices inside a degenerate cluster can permute, so sorted eigenvalue ratios $r_k$ are invariant while per-mode MAC is only defined on well-separated non-degenerate modes.

## 3. Pre-Registered Hypotheses & Kill Criteria

*(Locked before running Phase C evaluation at commit `c7b39765bb5c580594d85df3b1e93901343f41c3`.)*

| ID | Hypothesis | Metric & Statistical Bar | Kill Criterion | Held-Out Validation Plan |
|---|---|---|---|---|
| **H1** | **Edge-collapse decimation beats uniform grid clustering on musical timbre (overtone ratios):** At `vertexCap = 800`, QEM (pure or edge-length-regularized) reduces median overtone ratio error $E_k$ by **≥ 2.0×** compared to `Cluster` across the calibration instrument corpus. | Ratio $\text{median}(E_k^{\text{Cluster}}) / \text{median}(E_k^{\text{QEM}}) \ge 2.0$ at `vertexCap = 800`, AND lower worst-case fundamental drift $\Delta f_0$. | Improvement ratio $< 2.0\times$ across the corpus. | 10 unseen blind procedural 3D shapes (seed `20270102`) scored once. |
| **H2** | **Edge-length regularization beats pure QEM on cotangent FEM:** Adding edge-length regularization ($\alpha > 0$) reduces overtone ratio error $E_k$ vs. pure QEM ($\alpha = 0$) on flat/low-curvature regions (plates, bars, gongs) by **≥ 20%** by avoiding obtuse/sliver triangles. | $\ge 20\%$ lower median $E_k$ on calibration shapes vs. pure QEM ($\alpha = 0$). | $< 20\%$ improvement over pure QEM (if killed, pure QEM is simpler and preferred). | Blind 10-shape corpus. |
| **H3** | **Real-time interactive budget on 8 GB M2:** End-to-end coarsening + modal solve (from 5,000–8,000 vertices down to `vertexCap = 800` or `1500`) finishes in **≤ 50 ms median** on M2 (`-O3`, single thread). | Median end-to-end wall time ≤ 50 ms at `vertexCap = 800`. | Median time > 50 ms. | Blind 10-shape corpus. |
| **H4** | **Practical loop closure into `MeshModalSolver.cpp`:** If H1 and H3 pass on both calibration and blind sets, the winning coarsener integrates cleanly into `MeshModalSolver.cpp` (pure std C++, zero external deps, ASan+UBSan clean, passes all `DspFixtures2` degenerate/non-manifold tests). | Passes all tests + ASan+UBSan + `preflight --fast` 7/7. | Fails degenerate/non-manifold safety or exceeds 50 ms. | Standalone verifier + `DspFixtures2` edge cases. |

## 4. Phases & Gate Checklist

- [x] **Phase A (Frame & Prior Art):** Reviewed Garland & Heckbert (1997), O'Brien et al. (2002), Pinkall & Polthier (1993), and `MeshDecimate.cpp`; saved `docs/prior-art/2027-01-02-interactive-modal-acoustics.md`.
- [x] **Phase B (Formalize & Pre-Register):** Locked H1–H4 and kill criteria above before running experiments.
- [x] **Phase C (Measure & Package):** Ran `scripts/run_all.sh` (`scripts/kick-the-tires.sh`); saved `data/phase0-calibration.csv` and `data/provenance.json`.
- [x] **Phase D (Held-Out Blind Validation):** Scored locked `QEM_Reg (alpha = 1e-2)` once on 10 unseen procedural 3D shapes (`data/phase1-heldout.csv`); `research_lint.py` exit code 0.
- [x] **Phase E (Close the Loop):** Integrated `DecimateQem` (with `Cluster` pre-cap for extreme >8× meshes and non-manifold fallback) directly into `src/audio/dsp/MeshModalSolver.cpp`; verified ASan+UBSan, `DspFixtures2` edge cases, and `preflight --fast` 7/7.

## 5. Results & Observations

### Verdict Summary (All 4 Pre-Registered Hypotheses Confirmed)

| ID | Pre-Registered Bar | Measured Result | Verdict |
|---|---|---|---|
| **H1** (QEM vs `Cluster` timbre fidelity) | ≥ 2.0× lower median overtone error at `cap = 800` | Calibration: **4.4×–60.0× better** across all 6 shapes (`2.2–7.6 cents` vs `16.1–425.7 cents`). Blind 10-shape set: **4.56× better median** (`6.7` vs `30.6 cents`, up to **96.0×** on thin bowls). | **CONFIRMED** |
| **H2** (Edge-length regularization vs pure QEM) | ≥ 20% lower median error vs pure QEM (`alpha = 0`) | Pure QEM failed catastrophically on flat/anisotropic surfaces (**388–846 cents** error from obtuse sliver triangles clamped in the cotangent Laplacian). `QEM_Reg (alpha = 1e-2)` cut error by **> 95%** and ran up to **14× faster** on flat plates. | **CONFIRMED** |
| **H3** (Interactive budget on 8 GB M2) | Median end-to-end time ≤ 50 ms at `cap = 800` | Calibration: **8.0–10.4 ms** total. Blind 10-shape set: **10.1 ms median** (`8.6–17.7 ms`). | **CONFIRMED** |
| **H4** (Loop closure in `MeshModalSolver.cpp`) | Pure std C++, ASan+UBSan clean, passes `DspFixtures2` + `preflight --fast` | Integrated directly into `MeshModalSolver::Solve`; ASan+UBSan clean, 0 warnings, all degenerate/non-manifold tests PASS. | **CONFIRMED** |

### Phase C Calibration Table (`data/phase0-calibration.csv`, `vertexCap = 800`)

| Shape (4.8k–5.1k verts) | `Cluster` Med / P95 (cents) | `QEM_Pure` Med / P95 (cents) | `QEM_Reg (1e-2)` Med / P95 (cents) | `QEM_Reg` Total Time |
|---|---:|---:|---:|---:|
| `FreePlate_5041` | 16.1 / 50.5 | 388.2 / 608.5 | **3.0 / 10.9** (**5.4×**) | **9.0 ms** |
| `SingingBowl_5120` | 425.7 / 876.5 | 7.6 / 24.5 | **7.1 / 27.3** (**60.0×**) | **10.4 ms** |
| `ChurchBell_4800` | 28.1 / 123.9 | 14.9 / 115.0 | **4.0 / 11.6** (**7.0×**) | **8.5 ms** |
| `ThinBar_4800` | 42.5 / 232.5 | 98.4 / 348.1 | **5.7 / 13.7** (**7.5×**) | **8.0 ms** |
| `NonUnifPlate_5041` | 21.3 / 70.3 | 387.9 / 561.2 | **2.2 / 7.6** (**9.7×**) | **9.4 ms** |
| `TorusGong_4800` | 33.8 / 105.8 | 846.0 / 1066.4 | **7.6 / 20.3** (**4.4×**) | **9.5 ms** |

## 6. Held-Out Validation

Scored once on 10 unseen procedural 3D shapes (seed `20270102`, `data/phase1-heldout.csv`: warped corrugated gongs, thin double-walled bowls, asymmetric elliptical bells, twisted high-aspect bars, warped tori) at `vertexCap = 800`:
- **10/10 shapes improved** (`3.1×` to `96.0×` lower overtone ratio error).
- **Median overtone ratio error:** `Cluster` **30.6 cents** → `QEM_Reg (alpha = 1e-2)` **6.7 cents** (**4.56× better**, below the ~10-cent human JND for complex tones).
- **Median end-to-end time (coarsen + modal solve):** **10.1 ms** (range `8.6–17.7 ms`).

## 7. Threats to Validity & Caveats

- **Internal validity:** Ground truth is the discrete cotangent Laplacian of the 4,000–8,000-vertex mesh rather than an analytical continuous PDE (except on the flat plate/sphere where analytical modes are known); this isolates *coarsening* error cleanly.
- **External validity:** Calibration and blind shapes are procedural parametric surfaces (plates, singing bowls, church bells, thin bars, tori, corrugated gongs, non-uniformly tessellated shells) rather than scanned CAD/sculpted meshes, though non-uniform tessellation and thin double-walled shells specifically stress both grid clustering and QEM.
- **Construct validity:** Eigenvalue ratio error in cents measures pitch/inharmonicity fidelity directly, while strike-position timbre also depends on mode shapes (`shape[c][k]`); degenerate modes are evaluated by sorted frequency ratios.
