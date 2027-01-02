#pragma once

#include <vector>

#include "audio/dsp/MeshModalSolver.h"

// Keeps one mesh's modes consistent while its vertices move. Individual modes swap order and flip sign as a shape
// changes, but the space spanned by the lowest ones changes smoothly (Kato; Nittoor et al., "Spectral Frame Fields
// over Shape Spaces", arXiv 2612.26610, who learn that space with a network). Here the space is simply the last full
// solve's vectors: each moved shape projects its stiffness and mass onto them and solves a problem of about 40 x 40
// (Rayleigh-Ritz), a few milliseconds instead of a full solve. The result is then matched to the previous one by
// mass-weighted overlap, never by order, so a mode keeps its slot and its sign through a crossing.
//
// Not thread safe: one thread at a time, and never the audio thread.
class ModalTracker
{
public:
   // Start from a full solve: slot i is its i-th mode.
   void Reset(MeshModalSolver::Basis basis, const MeshModalSolver::Modes& first);
   // A newer full solve of the same triangles: its space replaces the old one, slots are kept.
   void Rebase(MeshModalSolver::Basis basis);
   void Clear();
   bool Valid() const { return mBasis.valid && mSlots > 0; }

   // The modes with the vertices at `positions`. out.count slots, in identity order (NOT sorted by lambda); a slot
   // with nothing to match has silent shapes. False (out untouched) when the mesh cannot be solved.
   bool Update(const float* positions, MeshModalSolver::Modes& out);

private:
   MeshModalSolver::Basis mBasis;
   int mSlots = 0;
   std::vector<double> mPrev;  // basis.rawVertices x mSlots: last vectors, per raw vertex so a re-weld keeps them
   std::vector<float> mLambda; // last eigenvalue per slot
};
