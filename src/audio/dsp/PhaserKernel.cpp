#include "PhaserKernel.h"

#include "core/Transport.h"
#include "nodes/AudioEffectNode.h"

void PhaserKernel::PushParams(const AudioEffectNode& node, double sampleRate)
{
   mSampleRate = sampleRate;
   mMailbox.Push(kCutoffHz, node.Param("cutoff"));
   mMailbox.Push(kRateHz, node.Param("rate"));
   mMailbox.Push(kDepth, node.Param("depth"));
   mMailbox.Push(kSpread, node.Param("spread"));
   mStageCount.store(std::clamp((int)(node.Param("order") + 0.5f) & ~1, 2, kMaxStages), std::memory_order_relaxed);
   mSync.store(node.Param("sync") != 0.0f ? 1 : 0, std::memory_order_relaxed);
   mRateDiv.store(std::clamp((int)(node.Param("rateDiv") + 0.5f), 0, MusicTime::kNumRateDivisions - 1),
                  std::memory_order_relaxed);
   mAnalog.store(node.Param("analog") != 0.0f ? 1 : 0, std::memory_order_relaxed);
   mOldSound.store(node.OldSound() ? 1 : 0, std::memory_order_relaxed);
}

void PhaserKernel::ProcessBlock(const AudioBuffer& in, const AudioBuffer* /*sidechain*/, AudioBuffer& out)
{
   const int numChannels = std::min(in.numChannels, std::min(out.numChannels, 2));
   const int modeTarget = (mStageCount.load(std::memory_order_relaxed) << 1) |
                          (mAnalog.load(std::memory_order_relaxed) != 0 ? 1 : 0);
   const bool oldSound = mOldSound.load(std::memory_order_relaxed) != 0;
   const bool sync = mSync.load(std::memory_order_relaxed) != 0;
   const int rateDiv = mRateDiv.load(std::memory_order_relaxed);

   // The resonance lifts everything the cascade turns a whole number of
   // times, up to +7 dB, so full wet was about 4 dB louder than dry. The same
   // trim the Flanger uses for its feedback.
   const float trimDigital = oldSound ? 1.0f : std::sqrt(1.0f - kFeedbackDigital * kFeedbackDigital);
   const float trimAnalog = oldSound ? 1.0f : std::sqrt(1.0f - kFeedbackAnalog * kFeedbackAnalog);

   const double invSr = 1.0 / mSampleRate;
   const float srF = (float)mSampleRate;
   auto cachedAllpassL = [&](float fc) {
      if (fc != mLastFcL || srF != mLastSr) { mLastFcL = fc; mLastAL = AllpassCoeff(fc, srF); }
      return mLastAL;
   };
   auto cachedAllpassR = [&](float fc) {
      if (fc != mLastFcR || srF != mLastSr) { mLastFcR = fc; mLastAR = AllpassCoeff(fc, srF); }
      return mLastAR;
   };

   for (int i = 0; i < out.numFrames; i++)
   {
      // A stage that was not running still holds whatever it last heard.
      if (mSwitch.Tick(modeTarget))
      {
         for (int s = 0; s < kMaxStages; s++)
         {
            mStagesL[s].Reset();
            mStagesR[s].Reset();
         }
         mFbL = mFbR = 0.0f;
      }
      const int stages = mSwitch.Active() >> 1;
      const bool analog = (mSwitch.Active() & 1) != 0;
      const float fade = mSwitch.Gain();

      const float cutoffHz = mMailbox.SmoothedValue(kCutoffHz);
      float rateHz;
      if (sync)
      {
         const double bpm = std::max(1.0, (double)Transport::Instance().Tempo());
         rateHz = (float)MusicTime::HzForRateDivision((MusicTime::RateDivision)rateDiv, bpm);
      }
      else
         rateHz = std::max(0.0f, mMailbox.SmoothedValue(kRateHz));
      const float depth = std::clamp(mMailbox.SmoothedValue(kDepth), 0.0f, 1.0f);
      const float spread = std::clamp(mMailbox.SmoothedValue(kSpread), 0.0f, 1.0f);

      mPhase += rateHz * invSr;
      if (mPhase >= 1.0)
         mPhase = mPhase < 2.0 ? mPhase - 1.0 : mPhase - floor(mPhase);

      const float octaves = depth;

      if (analog)
      {
         const float lfoDrift = mDriftLfo.Advance(std::max(0.1f, rateHz), 0.15f, 0.04f, mSampleRate) * 0.04f;
         const float fcL = octaves > 0.0f ? cutoffHz * exp2f(octaves * DspMath::FastSinCycles(((float)mPhase + lfoDrift))) : cutoffHz;
         const float fcR = octaves > 0.0f ? cutoffHz * exp2f(octaves * DspMath::FastSinCycles(((float)mPhase + spread * 0.5f + lfoDrift))) : cutoffHz;
         const float aL = cachedAllpassL(fcL);
         const float aR = cachedAllpassR(fcR);
         mLastSr = srF;

         float xL = AnalogDsp::AsymTanh(in.channels[0][i] + kFeedbackAnalog * mFbL, 0.06f);
         float xR = numChannels >= 2 ? AnalogDsp::AsymTanh(in.channels[1][i] + kFeedbackAnalog * mFbR, 0.06f) : xL;
         for (int s = 0; s < stages; s++)
         {
            xL = mStagesL[s].Process(xL, aL);
            xL = AnalogDsp::AsymTanh(xL, 0.04f);
            xR = mStagesR[s].Process(xR, aR);
            xR = AnalogDsp::AsymTanh(xR, 0.04f);
         }
         mFbL = xL;
         mFbR = xR;

         out.channels[0][i] = xL * trimAnalog * fade;
         if (numChannels >= 2)
            out.channels[1][i] = xR * trimAnalog * fade;
      }
      else
      {
         const float fcL = octaves > 0.0f ? cutoffHz * exp2f(octaves * DspMath::FastSinCycles((float)mPhase)) : cutoffHz;
         const float fcR = octaves > 0.0f ? cutoffHz * exp2f(octaves * DspMath::FastSinCycles(((float)mPhase + spread * 0.5f))) : cutoffHz;
         const float aL = cachedAllpassL(fcL);
         const float aR = cachedAllpassR(fcR);
         mLastSr = srF;

         // Delay-free feedback: the cascade's output is y = G u + S (G the
         // product of the stage coefficients, S what the stage states already
         // fix), and u = x + k y, so y = (G x + S) / (1 - k G) and the loop
         // needs no unit delay. A z^-1 in the loop is a different time at each
         // rate, so it moved the feedback's peaks (6 kHz read 1.4 dB apart
         // between 44.1 and 96 kHz); this is the analog loop at every rate.
         float gL = 1.0f, sL = 0.0f, gR = 1.0f, sR = 0.0f;
         for (int s = 0; s < stages; s++)
         {
            gL *= aL;
            sL = aL * sL + mStagesL[s].State(aL);
            gR *= aR;
            sR = aR * sR + mStagesR[s].State(aR);
         }
         const float inL = in.channels[0][i];
         const float inR = numChannels >= 2 ? in.channels[1][i] : in.channels[0][i];
         const float yL = (gL * inL + sL) / (1.0f - kFeedbackDigital * gL);
         const float yR = (gR * inR + sR) / (1.0f - kFeedbackDigital * gR);
         float xL = inL + kFeedbackDigital * yL;
         float xR = inR + kFeedbackDigital * yR;
         for (int s = 0; s < stages; s++)
         {
            xL = mStagesL[s].Process(xL, aL);
            xR = mStagesR[s].Process(xR, aR);
         }
         mFbL = xL;
         mFbR = xR;

         out.channels[0][i] = xL * trimDigital * fade;
         if (numChannels >= 2)
            out.channels[1][i] = xR * trimDigital * fade;
      }

      for (int ch = 2; ch < out.numChannels; ch++)
         out.channels[ch][i] = 0.0f;
   }
}
