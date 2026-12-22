#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

#include "core/ModShapes.h"

// Audio-thread control-buffer modulation runtime for effects (AudioEffectNode).
//
// Eliminates the 60 Hz UI-frame ParamMailbox staircase for audio-thread-capable
// modulators (LFO, Random, MSEG, Envelope) patched into AudioEffectNode params
// (including dry/wet `mix`). Mirrors VoiceMod.h's design:
//
//   main (CookFrame apply loop)        audio (AudioEffectRuntime::ProcessBlock)
//   IAudioModSource::AudioModSpec -> Plan -> PlanBox -> Runtime::BeginBlock
//   IAudioModTarget::AudioModParamFor                  Runtime::RenderBlock -> BlockView
//
// Real-time guarantees: Plan is fixed-size POD, PlanBox is a lock-free triple
// buffer, and Runtime allocates nothing and takes no locks on the audio thread.
namespace AudioMod
{
   constexpr int kMaxSources = 8;
   constexpr int kMaxRoutes = 16;
   constexpr int kMaxPoints = 256; // MSEG points
   // Dedicated param ID for AudioEffectNode::mix (outside EffectDef::params range).
   constexpr int kMixParam = 10000;

   enum Kind
   {
      kNone = 0,
      kLfo,
      kRandom,
      kMseg,
      kEnvelope // AHDSR evaluated per sample in seconds
   };

   // One modulator, as plain data copied from the node on the main thread.
   struct Spec
   {
      int kind = kNone;
      uint64_t id = 0; // modulator node uid; keeping it preserves audio-thread state
      bool hz = false;
      bool transportSync = true; // true: locked to Transport beats/seconds; false: free-running accumulator
      float rateHz = 1.0f;
      double periodBeats = 1.0;
      float low = 0.0f;
      float high = 1.0f;
      uint64_t salt = 0; // ModShapes::SeedSalt for seeded S&H / Random
      int maths = 1;     // 0 = legacy unseeded hash, 1 = seeded Mix64
      // LFO
      int shape = 0;
      float phase = 0.0f;
      // Random
      float smooth = 0.0f;
      // MSEG
      bool loop = false;
      float loopStart = 0.0f;
      float loopEnd = 1.0f;
      int msegPlay = ModShapes::kPlayRepeat;
      bool msegExpression = false;
      float msegTable[1024] = {};
      int numPoints = 0;
      ModShapes::MsegPoint points[kMaxPoints];
      // Envelope
      ModShapes::Ahdsr env;
      bool gate = false; // gate level from source (e.g. EnvelopeNode constantIn >= threshold)
   };

   // One binding: source -> effect parameter (index into EffectDef::params, or kMixParam).
   // Shaped identically to CookFrame.cpp / VoiceMod.h.
   struct Route
   {
      int source = 0;
      int param = -1;
      float lo = 0.0f;
      float hi = 1.0f;
      float curve = 0.0f;
      float smoothMs = 0.0f;
      float minValue = 0.0f;
      float maxValue = 1.0f;
      float step = 0.0f;
   };

   struct Plan
   {
      int numSources = 0;
      Spec sources[kMaxSources];
      int numRoutes = 0;
      Route routes[kMaxRoutes];

      bool HasParam(int param) const
      {
         for (int r = 0; r < numRoutes; r++)
            if (routes[r].param == param)
               return true;
         return false;
      }
   };

   // Read-only view of rendered per-sample control buffers for one audio block.
   // Passed to IEffectKernel::ProcessBlockWithMod. Zero allocation, O(1) fast-path
   // reject when unmodulated or when a param is not routed.
   struct BlockView
   {
      const float* const* routeBuffers = nullptr; // [numRoutes][numFrames]
      const int* routeParams = nullptr;           // [numRoutes]
      int numRoutes = 0;
      int numFrames = 0;
      uint64_t paramMask = 0; // bit p set when param p in [0, 63] is active
      bool hasMix = false;

      bool Active() const { return numRoutes > 0; }

      bool HasParam(int param) const
      {
         if (numRoutes <= 0 || param < 0)
            return false;
         if (param < 64)
            return (paramMask & (1ULL << param)) != 0;
         if (param == kMixParam)
            return hasMix;
         for (int r = 0; r < numRoutes; r++)
            if (routeParams[r] == param)
               return true;
         return false;
      }

      const float* BufferFor(int param) const
      {
         if (!HasParam(param))
            return nullptr;
         for (int r = 0; r < numRoutes; r++)
            if (routeParams[r] == param)
               return routeBuffers[r];
         return nullptr;
      }
   };

   // A modulator that can run sample-accurately on the audio thread. Main thread.
   // Returns false when it depends on main-thread-only inputs (e.g. arbitrary
   // trigger modulators), in which case the binding stays on ParamMailbox.
   class IAudioModSource
   {
   public:
      virtual ~IAudioModSource() {}
      virtual bool AudioModSpec(Spec& out) = 0;
   };

   // An audio effect whose parameters accept audio-thread control buffers. Main thread.
   class IAudioModTarget
   {
   public:
      virtual ~IAudioModTarget() {}
      // Returns the EffectDef param index for `member`, kMixParam for `mix`, or -1.
      virtual int AudioModParamFor(const float* member) const = 0;
      virtual void PublishAudioModPlan(const Plan& plan) = 0;
   };

   // Single-writer (main), single-reader (audio) lock-free triple buffer.
   class PlanBox
   {
   public:
      void Publish(const Plan& plan)
      {
         mSlots[mWrite] = plan;
         mWrite = mShared.exchange(mWrite | kDirty, std::memory_order_acq_rel) & kIndex;
      }

      const Plan& Acquire()
      {
         if (mShared.load(std::memory_order_acquire) & kDirty)
            mRead = mShared.exchange(mRead, std::memory_order_acq_rel) & kIndex;
         return mSlots[mRead];
      }

   private:
      static constexpr int kDirty = 4;
      static constexpr int kIndex = 3;
      Plan mSlots[3];
      std::atomic<int> mShared { 1 };
      int mWrite = 0; // main thread
      int mRead = 2;  // audio thread
   };

   // Per-effect audio-thread modulation runtime. Evaluates all active sources
   // and shaped routes per sample into caller-provided control buffers.
   class Runtime
   {
   public:
      void Prepare(double sampleRate)
      {
         mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
         mSecPerSample = 1.0 / mSampleRate;
      }

      void Reset()
      {
         for (int s = 0; s < kMaxSources; s++)
         {
            mSrc[s] = SourceState();
            mIds[s] = 0;
            mKinds[s] = kNone;
         }
         for (int r = 0; r < kMaxRoutes; r++)
            mRoute[r] = RouteState();
      }

      // Optional explicit note/gate trigger for audio-thread envelope modulators.
      void SetGate(int source, bool open)
      {
         if (source < 0 || source >= kMaxSources)
            return;
         SetSourceGate(mSrc[source], open);
      }

      void TriggerAllGates(bool open)
      {
         for (int s = 0; s < kMaxSources; s++)
            if (mKinds[s] == kEnvelope)
               SetSourceGate(mSrc[s], open);
      }

      // Audio thread, top of each block. Acquires the latest published plan and
      // prepares per-sample increments and smoothing coefficients.
      void BeginBlock(PlanBox& box, double bpm, double blockStartBeats, double blockStartSeconds, bool playing)
      {
         mPlan = &box.Acquire();
         mPlaying = playing;
         mBlockStartBeats = blockStartBeats;
         mBlockStartSeconds = blockStartSeconds;
         const double safeBpm = std::max(1.0, bpm);
         const double beatsPerSecond = safeBpm / 60.0;
         mBeatsPerSample = playing ? beatsPerSecond * mSecPerSample : 0.0;
         mSecsPerSampleStep = playing ? mSecPerSample : 0.0;

         mParamMask = 0;
         mHasMix = false;
         for (int s = 0; s < mPlan->numSources; s++)
         {
            const Spec& sp = mPlan->sources[s];
            if (sp.id != mIds[s] || sp.kind != mKinds[s])
            {
               mIds[s] = sp.id;
               mKinds[s] = sp.kind;
               mSrc[s] = SourceState();
               if (sp.kind == kEnvelope && sp.gate)
                  SetSourceGate(mSrc[s], true);
            }
            else if (sp.kind == kEnvelope && sp.gate != mSrc[s].specGate)
            {
               SetSourceGate(mSrc[s], sp.gate);
               mSrc[s].specGate = sp.gate;
            }
            const double perSecond = sp.hz ? (double)std::max(0.001f, sp.rateHz)
                                           : beatsPerSecond / std::max(1.0e-3, sp.periodBeats);
            mInc[s] = perSecond * mSecPerSample;
         }
         for (int r = 0; r < mPlan->numRoutes; r++)
         {
            const Route& rt = mPlan->routes[r];
            const bool sameBinding = (mRouteParam[r] == rt.param && mRouteSource[r] == rt.source);
            if (!sameBinding)
            {
               mRoute[r].primed = false;
               mRouteParam[r] = rt.param;
               mRouteSource[r] = rt.source;
            }
            const float ms = rt.smoothMs;
            mRouteA[r] = ms > 0.0f ? (float)std::exp(-1000.0 / ((double)ms * mSampleRate)) : 0.0f;
            if (rt.param >= 0 && rt.param < 64)
               mParamMask |= (1ULL << rt.param);
            else if (rt.param == kMixParam)
               mHasMix = true;
         }
      }

      bool Active() const { return mPlan != nullptr && mPlan->numRoutes > 0; }
      int NumRoutes() const { return mPlan != nullptr ? mPlan->numRoutes : 0; }

      // Renders `numFrames` samples for every active route into `outBuffers[0..numRoutes-1]`.
      // Returns a BlockView referencing those buffers. Audio thread only, zero alloc.
      BlockView RenderBlock(int numFrames, float* const* outBuffers)
      {
         BlockView view;
         if (!Active() || numFrames <= 0 || outBuffers == nullptr)
            return view;

         const int nSrc = mPlan->numSources;
         const int nRoutes = mPlan->numRoutes;

         for (int i = 0; i < numFrames; i++)
         {
            float srcVal[kMaxSources];
            for (int s = 0; s < nSrc; s++)
               srcVal[s] = StepSource(mPlan->sources[s], mSrc[s], mInc[s], i);

            for (int r = 0; r < nRoutes; r++)
            {
               const Route& rt = mPlan->routes[r];
               if (rt.source < 0 || rt.source >= nSrc)
               {
                  outBuffers[r][i] = std::clamp(rt.lo, rt.minValue, rt.maxValue);
                  continue;
               }
               float v = std::clamp(srcVal[rt.source], 0.0f, 1.0f);
               if (std::fabs(rt.curve) >= 0.0001f)
                  v = std::pow(v, std::exp2(rt.curve * 3.0f));
               RouteState& st = mRoute[r];
               if (!st.primed || mRouteA[r] <= 0.0f)
                  st.y = v;
               else
                  st.y = v + (st.y - v) * mRouteA[r];
               st.primed = true;
               float out = rt.lo + (rt.hi - rt.lo) * std::clamp(st.y, 0.0f, 1.0f);
               if (rt.step > 0.0f)
                  out = std::round(out / rt.step) * rt.step;
               outBuffers[r][i] = std::clamp(out, rt.minValue, rt.maxValue);
            }
         }

         view.routeBuffers = outBuffers;
         view.routeParams = mRouteParam;
         view.numRoutes = nRoutes;
         view.numFrames = numFrames;
         view.paramMask = mParamMask;
         view.hasMix = mHasMix;
         return view;
      }

   private:
      struct SourceState
      {
         double pos = 0.0;
         mutable int msegHint = -1;
         bool gate = false;
         bool specGate = false;
         int envStage = ModShapes::kEnvIdle;
         double envStart = 0.0;
         float envStartLevel = 0.0f;
         float envLevel = 0.0f;
      };

      struct RouteState
      {
         float y = 0.0f;
         bool primed = false;
      };

      void SetSourceGate(SourceState& st, bool open)
      {
         if (open == st.gate)
            return;
         st.gate = open;
         st.specGate = open;
         if (open)
         {
            st.envStage = ModShapes::kEnvAttack;
            st.envStart = st.pos;
            st.envStartLevel = st.envLevel;
         }
         else if (st.envStage != ModShapes::kEnvIdle && st.envStage != ModShapes::kEnvRelease)
         {
            st.envStage = ModShapes::kEnvRelease;
            st.envStart = st.pos;
            st.envStartLevel = st.envLevel;
         }
      }

      static float RandomHash(long long step, int maths, uint64_t salt)
      {
         if (maths >= 1)
            return ModShapes::HashSeeded(step, salt);
         return ModShapes::Hash01((long long)((unsigned long long)step * 6364136223ULL + salt * 1442695040888963407ULL));
      }

      float StepSource(const Spec& sp, SourceState& st, double inc, int sampleIdx)
      {
         if (sp.kind == kEnvelope)
         {
            st.envLevel = std::clamp(
               ModShapes::AhdsrLevel(sp.env, st.envStage, st.envStart, st.envStartLevel, st.pos), 0.0f, 1.0f);
            st.pos += mSecPerSample;
            return st.envLevel;
         }

         double pos;
         if (sp.transportSync)
         {
            if (sp.hz)
               pos = (mBlockStartSeconds + (double)sampleIdx * mSecsPerSampleStep) * (double)std::max(0.001f, sp.rateHz);
            else
               pos = (mBlockStartBeats + (double)sampleIdx * mBeatsPerSample) / std::max(1.0e-3, sp.periodBeats);
         }
         else
         {
            pos = st.pos;
            st.pos += inc;
         }

         switch (sp.kind)
         {
            case kLfo:
               return ModShapes::Remap(ModShapes::Lfo(sp.shape, pos + (double)sp.phase, sp.maths, sp.salt), sp.low, sp.high);
            case kRandom:
            {
               const long long step = (long long)std::floor(pos);
               const float cur = RandomHash(step, sp.maths, sp.salt);
               const float next = sp.smooth > 0.0f ? RandomHash(step + 1, sp.maths, sp.salt) : cur;
               return ModShapes::Remap(ModShapes::RandomGlide(cur, next, ModShapes::Frac(pos), sp.smooth), sp.low, sp.high);
            }
            case kMseg:
            {
               const float x = ModShapes::MsegPositionFree(pos, sp.msegPlay, sp.loop, sp.loopStart, sp.loopEnd);
               if (sp.msegExpression)
               {
                  const float at = std::clamp(x, 0.0f, 1.0f) * 1023.0f;
                  const int idx = std::min(1022, (int)at);
                  return sp.msegTable[idx] + (sp.msegTable[idx + 1] - sp.msegTable[idx]) * (at - idx);
               }
               return std::clamp(ModShapes::MsegEvaluate(sp.points, sp.numPoints, x, st.msegHint), 0.0f, 1.0f);
            }
            default:
               return 0.0f;
         }
      }

      const Plan* mPlan = nullptr;
      double mSampleRate = 48000.0;
      double mSecPerSample = 1.0 / 48000.0;
      bool mPlaying = true;
      double mBlockStartBeats = 0.0;
      double mBlockStartSeconds = 0.0;
      double mBeatsPerSample = 0.0;
      double mSecsPerSampleStep = 0.0;
      uint64_t mIds[kMaxSources] = {};
      int mKinds[kMaxSources] = {};
      double mInc[kMaxSources] = {};
      int mRouteParam[kMaxRoutes] = {};
      int mRouteSource[kMaxRoutes] = {};
      float mRouteA[kMaxRoutes] = {};
      uint64_t mParamMask = 0;
      bool mHasMix = false;
      SourceState mSrc[kMaxSources];
      RouteState mRoute[kMaxRoutes];
   };
}
