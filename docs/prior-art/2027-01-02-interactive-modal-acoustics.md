# Prior Art: Geometry Coarsening vs. Acoustic Pitch Fidelity for Real-Time 3D Modal Instruments

Date: 2027-01-02
Slug: `interactive-modal-acoustics`
Clean-room policy: primary published papers and public technical documentation only.

## Opened and Verified Sources

| Citation | Key Result | Gap Relevant to Infinite |
|---|---|---|
| U. Pinkall, K. Polthier, *"Computing Discrete Minimal Surfaces and Their Conjugates"*, Experimental Mathematics, 2(1):15–36, 1993 | Derives the discrete cotangent-weight surface Laplacian ($L_{ij} = \frac{1}{2}(\cot \alpha_{ij} + \cot \beta_{ij})$) for triangle meshes. | Assumes a well-shaped mesh; does not characterize spectral pitch drift under aggressive coarsening or obtuse-weight clamping. |
| M. Garland, P. S. Heckbert, *"Surface Simplification Using Quadric Error Metrics"*, Proc. SIGGRAPH 1997, pp. 209–216 | Fast $O(n \log n)$ iterative pair contraction using $4 \times 4$ fundamental error quadrics $Q = \sum p p^T$, preserving sharp silhouettes and surface topology. | Optimizes geometric $L_2$ distance to tangent planes, not FEM triangle aspect ratio or surface-Laplacian eigenvalue preservation; pure QEM can produce skinny/obtuse triangles on flat regions. |
| J. F. O'Brien, C. Shen, C. M. Gatchalian, *"Synthesizing Sounds from Rigid-Body Simulations"*, Proc. ACM SIGGRAPH / Eurographics SCA 2002 | Pioneered modal sound synthesis from 3D FEM eigen-decomposition coupled to rigid-body contact forces, validated against wind chimes. | Offline precomputation on volumetric tetrahedral meshes; does not address sub-30 ms interactive coarsening + surface-Laplacian solving on arbitrary user-sculpted triangle meshes. |
| Infinite `MeshModalSolver.cpp` (`30b725920`) | Adaptive Shift-Invert Lanczos with RCM Skyline $LDL^T$ + `IC(0)` fallback + $O(n)$ kernel deflation solves 2,500-vertex surface-Laplacian eigenproblems in 14–27 ms on an 8 GB M2. | Still coarsens meshes above `vertexCap` via iterative uniform-grid vertex clustering (`Cluster`, `cell *= 1.25`), which ignores surface topology, can weld thin opposing walls, and overshoots `vertexCap`. |

## Summary of Gap

No published benchmark measures how **uniform grid clustering** vs. **pure QEM edge-collapse decimation** vs. **edge-length-regularized QEM** (preventing skinny/obtuse triangles that get clamped in the M-matrix cotangent Laplacian) affects **musical pitch and overtone ratio accuracy in cents** across 3D musical instrument geometries (plates, singing bowls, bells, gongs, thin bars, non-uniform meshes) under a sub-50 ms interactive budget on an 8 GB ARM64 laptop.
