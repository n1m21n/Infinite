#pragma once

#include <cstdint>
#include <vector>

// Vibration modes of a triangle mesh: the lowest eigenpairs of the surface
// Laplacian, L phi = lambda M phi, with the cotangent stiffness matrix (Pinkall
// & Polthier 1993; Meyer et al. 2003) and a lumped (vertex-area) mass matrix.
// An open boundary is left free (Neumann, the natural boundary of the
// discrete form), like the edge of a free plate. Solved by shift-invert
// subspace iteration with Rayleigh-Ritz, preconditioned CG for the inner
// solves. Pure std, no mesh type: callable from a worker thread and from tests.
namespace MeshModalSolver
{
   constexpr int kMaxModes = 32;
   constexpr int kPickPoints = 64; // locations along the longest axis at which each mode is sampled
   // Modes a tracked (moving) shape carries: kMaxModes plus a few above them, so a mode that crosses the top of the
   // band already has an identity of its own.
   constexpr int kMaxSlots = kMaxModes + 8;

   struct Modes
   {
      int count = 0;
      // Eigenvalues lambda_i, ascending, in 1 / (mesh length unit)^2; the
      // zero mode(s) of rigid translation are not included.
      float lambda[kMaxSlots] = {};
      // Mode shape sampled at kPickPoints vertices spread along the mesh's
      // longest bounding-box axis (rank order), scaled so each mode has
      // unit RMS over the surface. Sign is arbitrary but fixed per solve.
      float shape[kMaxSlots][kPickPoints] = {};
      int weldedVertices = 0;
      int solverVertices = 0; // after the size cap
      bool valid = false;
   };

   // What a solve leaves behind so the same mesh, with its vertices moved, can be re-solved in the span of the
   // modes already found (ModalTracker.h): how the raw vertices were welded, and the solver's whole block of vectors.
   struct Basis
   {
      int rawVertices = 0;
      std::vector<uint32_t> indices; // as passed in: "same triangles" means these are equal
      std::vector<int> remap;        // raw vertex -> solver vertex
      std::vector<int> triangles;    // in solver vertices
      std::vector<double> offset;    // per solver vertex: its place minus the average of its raw vertices
      int solverVertices = 0;
      int columns = 0;
      std::vector<double> vectors;   // solverVertices x columns, column after column, M-orthonormal
      int firstMode = 0;             // columns before this one are the rigid (zero) modes
      int pickVertex[kPickPoints] = {}; // raw vertex sampled at each pick point
      bool valid = false;
   };

   // `positions`: 3 floats per vertex. `indices`: 3 per triangle.
   // `maxModes` is clamped to kMaxModes. `vertexCap` bounds the system size
   // (larger meshes are clustered down first).
   Modes Solve(const float* positions, int numVertices, const uint32_t* indices, int numIndices, int maxModes,
               int vertexCap = 3000, Basis* basis = nullptr);

   // The mesh's stiffness and lumped mass with its vertices at `positions` (basis.rawVertices x 3), welded as the
   // basis was. `rowStart/col/val` is the sparse stiffness. False on a non-finite or fully collapsed mesh.
   struct Operator
   {
      std::vector<int> rowStart, col;
      std::vector<double> val, mass;
      double diameter = 0.0;
   };
   bool Assemble(const Basis& basis, const float* positions, Operator& out);

   // Small generalised eigenproblem A x = lambda B x (n x n, row-major, B positive definite): eigenvalues
   // ascending, eigenvectors as columns of X, B-orthonormal.
   bool SmallEigen(const std::vector<double>& A, const std::vector<double>& B, int n, std::vector<double>& lambda,
                   std::vector<double>& X);

   // The same modes for geometry that has no triangles (R616).
   // Point cloud: graph Laplacian over each point's nearest neighbours (positions only, 3 floats per
   // point); sparse or disconnected clouds ring as separate clusters.
   Modes SolveCloud(const float* positions, int numVertices, int maxModes, int vertexCap = 3000);
   // Curve (polyline, xyz triples, optionally closed): a free-ended string, or a ring when closed. The
   // curve is resampled evenly in arc length first, so its modes do not depend on the point spacing.
   Modes SolveCurve(const float* positions, int numVertices, bool closed, int maxModes);
}
