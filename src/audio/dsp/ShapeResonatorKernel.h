#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

#include "IEffectKernel.h"
#include "audio/dsp/MeshModalSolver.h"
#include "audio/dsp/ModalTracker.h"

class AudioEffectNode;

// Shape Resonator: rings the vibration modes of a geometry input. The mesh's
// surface-Laplacian eigenvalues (MeshModalSolver) give the mode frequencies
// f_i = tune * sqrt(lambda_i / lambda_0) - the dispersion of a membrane or
// thin plate, where frequency goes as the square root of the eigenvalue - so
// a square plate rings its familiar inharmonic set and a long thin bar rings
// a near-harmonic one. Each mode is a two-pole resonator; the input is
// weighted by the mode shape at the strike position and the output by the
// shape at the pickup position, so where you hit the shape changes which modes
// speak (a node of a mode does not ring when struck there).
//
// The solve (about 0.3 s for 1000 vertices) runs on a worker thread, never the
// audio thread; the audio thread only ever sees finished resonator
// coefficients, handed over through a lock-free triple buffer.
//
// A mesh that moves but keeps its triangles is not re-solved from scratch each
// time: ModalTracker re-solves it in the span of the last full solve (a few ms,
// on its own worker), and a new full solve runs behind it at most every 400 ms.
// Each resonator stays with one mode shape by overlap, not by pitch order.
class ShapeResonatorKernel : public IEffectKernel
{
public:
   static constexpr int kMaxModes = MeshModalSolver::kMaxModes;
   static constexpr int kMaxSlots = MeshModalSolver::kMaxSlots; // resonators; at most kMaxModes sound at once
   static constexpr int kMaxChannels = 2;
   static_assert(kMaxSlots % 4 == 0, "the SIMD loop pads the slot count to a multiple of four");

   ShapeResonatorKernel();
   ~ShapeResonatorKernel() override;

   void PrepareToPlay(double sampleRate, int maxBlockSize) override;
   void Reset() override;
   void PushParams(const AudioEffectNode& node, double sampleRate) override;
   void ProcessBlock(const AudioBuffer& in, const AudioBuffer* sidechain, AudioBuffer& out) override;

   // Main thread only (UI): frequencies of the modes currently sounding, Hz.
   int ModeFrequencies(float* out, int maxCount) const;
   // Main thread only: the last finished solve had this many modes, or 0 while
   // the first solve is still running.
   int SolvedModeCount() const { return mModes.valid ? mModes.count : 0; }
   // Main thread only (UI): a solve with nothing to play meanwhile. A background refresh of a moving shape is not one.
   bool Solving() const { return mJobRunning && !mTracker.Valid() && !mTrackRunning; }
   bool Preparing() const override { return !mHaveRequest || mJobRunning || mTrackRunning || mHaveRefresh; }

private:
   struct Coeffs
   {
      int n = 0;
      // Each mode is a coupled-form (rotating phasor) resonator: the state
      // turns by (c, s) = r (cos w, sin w) per sample. Unlike a direct-form
      // two-pole, its stored energy does not depend on w, so moving tune
      // while a mode rings only bends its pitch instead of rescaling it.
      alignas(16) float bIn[kMaxSlots] = {};
      alignas(16) float c[kMaxSlots] = {};
      alignas(16) float s[kMaxSlots] = {};
      alignas(16) float gOut[kMaxSlots] = {};
   };

   // What the worker solves: triangles, a point cloud (no indices) or a curve.
   enum class Kind { kMesh, kCloud, kCurve };
   void StartSolve(Kind kind, bool closed, std::vector<float> positions, std::vector<uint32_t> indices);
   void CollectSolve();
   void StartTrack(std::vector<float> positions, unsigned long long rev);
   void CollectTrack();
   void DropTracking();
   void Publish(const Coeffs& c);

   double mSampleRate = 44100.0;

   // --- main thread ---
   MeshModalSolver::Modes mModes;
   const void* mSolvedGeo = nullptr;
   unsigned long long mSolvedRev = 0;
   bool mHaveRequest = false;
   bool mJobRunning = false;
   // An animated source (particles, Ocean, Cloth) bumps its revision every frame; re-solving that often
   // would pin a core and swap the modes under the player. Solves start at most this far apart.
   std::chrono::steady_clock::time_point mLastSolveStart {};
   const void* mJobGeo = nullptr;
   unsigned long long mJobRev = 0;
   std::thread mWorker;
   std::atomic<bool> mJobDone { false };
   MeshModalSolver::Modes mJobResult;
   MeshModalSolver::Basis mJobBasis;

   // Moving mesh. The tracker belongs to the track worker while mTrackRunning.
   ModalTracker mTracker;
   const void* mTopoGeo = nullptr;  // source, vertex count and triangles of the basis being tracked
   int mTopoVertices = 0;
   std::vector<uint32_t> mTopoIndices;
   unsigned long long mShownRev = 0; // shape revision mModes belongs to
   std::thread mTrackWorker;
   std::atomic<bool> mTrackDone { false };
   bool mTrackRunning = false;
   bool mTrackOk = false;
   unsigned long long mTrackRev = 0;
   MeshModalSolver::Modes mTrackResult;
   MeshModalSolver::Basis mRefresh;  // a finished background solve waiting for the track worker to be free
   bool mHaveRefresh = false;
   bool mSounding[kMaxSlots] = {};

   float mFreqs[kMaxModes] = {};
   int mFreqCount = 0;

   // --- triple buffer main -> audio ---
   Coeffs mBuf[3];
   int mWriteIdx = 0;
   int mReadIdx = 1;
   std::atomic<int> mMailbox { 2 }; // buffer index | 4 when fresh

   // --- audio thread ---
   Coeffs mCur, mTarget;
   alignas(16) float mRe[kMaxChannels][kMaxSlots] = {};
   alignas(16) float mIm[kMaxChannels][kMaxSlots] = {};
};
