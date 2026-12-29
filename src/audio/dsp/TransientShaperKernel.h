#pragma once

#include <algorithm>
#include <cmath>

#include "IEffectKernel.h"
#include "audio/DspMath.h"
#include "audio/ParamMailbox.h"

// Transient Shaper's kernel - a dual-envelope difference detector (fast
// follower tracks instantaneous peaks, slow follower tracks the sustained
// level; how far the fast one sits above the slow one is "how much
// transient is happening right now") drives a continuous crossfade between
// an `attack` gain and a `sustain` gain. This is the standard transient-
// designer topology described generically in DSP transient-shaping
// literature (e.g. Case, "Sound FX: Unlocking the Creative Potential of
// Recording Studio Effects", ch. 9's transient-shaper section) - envelope-
// difference detection, not a compressor's threshold/ratio gain computer.
// Two knobs (KHS Audio's own Transient Shaper is also just Attack/Sustain)
// plus mix - `pump`/`sidechain` from the design doc's reference image are
// cut per .claude/skills/new-audio-node/SKILL.md's minimalism rule.
class AudioEffectNode;

class TransientShaperKernel : public IEffectKernel
{
public:
   enum ParamSlot
   {
      kAttackDb = 0,
      kSustainDb,
      kNumSlots
   };

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate;
      mMailbox.PrepareToPlay(sampleRate);
      UpdateCoeffs();
      Reset();
   }

   void Reset() override
   {
      mFastEnv = 0.0f;
      mSlowEnv = 0.0f;
   }

   void PushParams(const AudioEffectNode& node, double sampleRate) override;

   void ProcessBlock(const AudioBuffer& in, const AudioBuffer* sidechain, AudioBuffer& out) override;

   int LatencySamples() const override { return 0; }
   MeterRing* ExtraMeter() override { return &mTransientMeter; } // {transientAmount 0..1}

private:
   // The envelope coefficients depend on the rate alone.
   void UpdateCoeffs()
   {
      mCoeffRate = mSampleRate;
      mFastAtk = expf(-1.0f / (0.0005f * (float)mSampleRate)); // 0.5ms
      mFastRel = expf(-1.0f / (0.030f * (float)mSampleRate));  // 30ms
      mSlowAtk = expf(-1.0f / (0.030f * (float)mSampleRate));  // 30ms
      mSlowRel = expf(-1.0f / (0.300f * (float)mSampleRate));  // 300ms
   }

   ParamMailbox mMailbox;
   double mSampleRate = 44100.0;
   double mCoeffRate = 0.0;
   float mFastAtk = 0.0f, mFastRel = 0.0f, mSlowAtk = 0.0f, mSlowRel = 0.0f;

   float mFastEnv = 0.0f, mSlowEnv = 0.0f;
   MeterRing mTransientMeter;
};
