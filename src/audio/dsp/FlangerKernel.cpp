#include "FlangerKernel.h"

#include "core/Transport.h"
#include "nodes/AudioEffectNode.h"

void FlangerKernel::PushParams(const AudioEffectNode& node, double sampleRate)
{
   mSampleRate = sampleRate;
   mMailbox.Push(kDelayMs, node.Param("delay"));
   mMailbox.Push(kDepthMs, node.Param("depth"));
   mMailbox.Push(kRateHz, node.Param("rate"));
   mMailbox.Push(kFeedback, node.Param("feedback"));
   mMailbox.Push(kSpread, node.Param("spread"));
   mSync.store(node.Param("sync") != 0.0f ? 1 : 0, std::memory_order_relaxed);
   mRateDiv.store(std::clamp((int)(node.Param("rateDiv") + 0.5f), 0, MusicTime::kNumRateDivisions - 1),
                  std::memory_order_relaxed);
   mAnalog.store(node.Param("analog") != 0.0f ? 1 : 0, std::memory_order_relaxed);
}

void FlangerKernel::ProcessBlock(const AudioBuffer& in, const AudioBuffer* /*sidechain*/, AudioBuffer& out)
{
   const int numChannels = std::min(in.numChannels, std::min(out.numChannels, 2));
   const float lineCapacityMs = kMaxDelayMs - 2.0f;
   const bool sync = mSync.load(std::memory_order_relaxed) != 0;
   const int rateDiv = mRateDiv.load(std::memory_order_relaxed);
   const int modeTarget = mAnalog.load(std::memory_order_relaxed) != 0 ? 1 : 0;

   for (int i = 0; i < out.numFrames; i++)
   {
      if (mSwitch.Tick(modeTarget))
         for (int k = 0; k < 2; k++)
         {
            mFilterL[k].Reset();
            mFilterR[k].Reset();
         }
      const bool analog = mSwitch.Active() != 0;

      float delayMs = mMailbox.SmoothedValue(kDelayMs);
      float depthMs = mMailbox.SmoothedValue(kDepthMs);
      if (!mDelaySlewInit)
      {
         mDelaySlew.SetImmediate(delayMs);
         mDepthSlew.SetImmediate(depthMs);
         mDelaySlewInit = true;
      }
      delayMs = mDelaySlew.Process(delayMs);
      depthMs = mDepthSlew.Process(depthMs);
      float rateHz;
      if (sync)
      {
         const double bpm = std::max(1.0, (double)Transport::Instance().Tempo());
         rateHz = (float)MusicTime::HzForRateDivision((MusicTime::RateDivision)rateDiv, bpm);
      }
      else
         rateHz = std::max(0.0f, mMailbox.SmoothedValue(kRateHz));
      const float feedback = std::clamp(mMailbox.SmoothedValue(kFeedback), -0.95f, 0.95f);
      const float spread = std::clamp(mMailbox.SmoothedValue(kSpread), 0.0f, 1.0f);
      // A feedback comb's white-noise power gain is 1/(1 - fb^2): +10 dB at
      // fb 0.95, with its peaks at +26 dB (a 0 dBFS input left the wet at
      // ~8x full scale). Scaling the wet by sqrt(1 - fb^2) keeps the overall
      // level where the feedback knob found it while the comb's peaks and
      // notches - the sound - stay exactly as deep.
      const float fbComp = std::sqrt(1.0f - feedback * feedback);

      mPhase += rateHz / mSampleRate;
      if (mPhase >= 1.0)
         mPhase -= floor(mPhase);

      const float inL = in.channels[0][i];
      const float inR = numChannels >= 2 ? in.channels[1][i] : inL;

      if (analog)
      {
         const float lfoDrift = mDriftLfo.Advance(std::max(0.1f, rateHz), 0.15f, 0.05f, mSampleRate) * 0.05f;
         const float lMs = std::clamp(delayMs + depthMs * DspMath::FastSinCycles(((float)mPhase + lfoDrift)), 0.2f, lineCapacityMs);
         const float rMs = std::clamp(
            delayMs + depthMs * DspMath::FastSinCycles(((float)mPhase + spread * 0.5f + lfoDrift)), 0.2f, lineCapacityMs);

         float delayedL = mLineL.Read(lMs * 0.001f * (float)mSampleRate);
         float delayedR = mLineR.Read(rMs * 0.001f * (float)mSampleRate);

         const float dampedL = mFbDampL.Process(delayedL);
         const float dampedR = mFbDampR.Process(delayedR);
         const float fbL = AnalogDsp::AsymTanh(dampedL * feedback, 0.15f);
         const float fbR = AnalogDsp::AsymTanh(dampedR * feedback, 0.15f);
         mLineL.Write(inL + fbL);
         mLineR.Write(inR + fbR);

         // 4th-order 9kHz lowpass reconstruction filter
         delayedL = mFilterL[1].Process(mFilterL[0].Process(delayedL).low).low;
         delayedR = mFilterR[1].Process(mFilterR[0].Process(delayedR).low).low;

         out.channels[0][i] = delayedL * fbComp * mSwitch.Gain();
         if (numChannels >= 2)
            out.channels[1][i] = delayedR * fbComp * mSwitch.Gain();
      }
      else
      {
         const float lMs = std::clamp(delayMs + depthMs * DspMath::FastSinCycles((float)mPhase), 0.2f, lineCapacityMs);
         const float rMs = std::clamp(
            delayMs + depthMs * DspMath::FastSinCycles(((float)mPhase + spread * 0.5f)), 0.2f, lineCapacityMs);

         const float delayedL = mLineL.Read(lMs * 0.001f * (float)mSampleRate);
         const float delayedR = mLineR.Read(rMs * 0.001f * (float)mSampleRate);

         const float dampedL = mFbDampL.Process(delayedL);
         const float dampedR = mFbDampR.Process(delayedR);
         mLineL.Write(inL + dampedL * feedback);
         mLineR.Write(inR + dampedR * feedback);

         out.channels[0][i] = delayedL * fbComp * mSwitch.Gain();
         if (numChannels >= 2)
            out.channels[1][i] = delayedR * fbComp * mSwitch.Gain();
      }

      for (int ch = 2; ch < out.numChannels; ch++)
         out.channels[ch][i] = 0.0f;
   }
}
