#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "audio/dsp/MeshModalSolver.h"

class AudioEffectNode;
class IGeometrySource;

// Shape Resonator's "tune shape": give target pitches for the first two or three modes and search the parameters of
// the geometry nodes feeding the shape pin until the modes ring there. A derivative-free search (spread samples, then
// a shrinking coordinate step) that asks for one shape at a time: set the parameters, let the graph cook, solve on a
// worker thread, score in cents. Step() is called once per cook on the main thread and never blocks on a solve.
class ShapeTune
{
public:
   struct Var
   {
      float* value = nullptr;
      float lo = 0.0f, hi = 1.0f;
      std::string name;
   };
   // The float parameters that change the shape `geo` hands out, its own first, then upstream ones (at most 6).
   static std::vector<Var> Variables(IGeometrySource* geo);

   // targets[0..count): Hz of modes 1..count, count 2 or 3.
   ShapeTune(AudioEffectNode& node, const float* targets, int count);
   ~ShapeTune();

   bool Running() const { return mState != State::kDone; }
   void Step(AudioEffectNode& node);
   // One line per target when done: what it rings at and how far off, or why nothing could be done.
   const std::vector<std::string>& Report() const { return mReport; }
   bool Reached() const { return mReached; } // every target within kReachedCents
   float WorstCents() const { return mWorstCents; }
   int Evaluations() const { return mEvals; }

   static constexpr float kReachedCents = 10.0f;

private:
   enum class State { kPropose, kCooking, kSolving, kDone };
   void Propose();
   void Score();
   void Finish(AudioEffectNode& node);
   void Fail(const std::string& why, bool restore);
   void Apply(const std::vector<float>& x);

   IGeometrySource* mGeo = nullptr;
   std::vector<Var> mVars;
   std::vector<float> mStart, mCurrent, mBest, mBase; // in 0..1 of each variable's range
   float mTargets[3] = {};
   int mCount = 0;
   State mState = State::kPropose;
   int mWait = 0;
   int mEvals = 0;
   int mSample = 0;        // spread samples taken
   int mAxis = 0;          // coordinate step: which variable and direction next
   float mStep = 0.2f;
   bool mImproved = false;
   bool mFinal = false;    // verifying the best at full resolution
   double mBestCost = 1e30;
   bool mReached = false;
   float mWorstCents = 0.0f;
   std::vector<std::string> mReport;

   std::thread mWorker;
   std::atomic<bool> mSolved { false };
   MeshModalSolver::Modes mModes;
};
