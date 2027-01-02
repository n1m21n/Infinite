#include "AudioFilterKernel.h"

#include "nodes/AudioEffectNode.h"

// Main thread only. Reads the node's raw params (type/freq/Q/gain) and
// pushes precomputed coefficients - never freq/Q themselves - so
// ProcessBlock (audio thread) never runs tan()/cos().
void AudioFilterKernel::PushParams(const AudioEffectNode& node, double sampleRate)
{
   mSampleRate = sampleRate;

   const int type = std::clamp((int)(node.Param("type") + 0.5f), 0, AudioFilterDsp::kNumFilterTypes - 1);
   const float freq = node.Param("freq");
   const float q = node.Param("q");
   const float gainDb = node.Param("gain");

   mOldSound.store(node.OldSound() ? 1 : 0, std::memory_order_relaxed);
   // Before the coefficients: see ProcessBlockWithMod.
   mType.store(type, std::memory_order_release);

   float coeffs[kStages][kCoeffsPerStage] = {};
   if (AudioFilterDsp::IsSvf(type))
   {
      const float g = tanf((float)M_PI * freq / (float)sampleRate);
      const int stages = AudioFilterDsp::SvfStageCount(type);
      for (int s = 0; s < stages; s++)
      {
         coeffs[s][0] = g;
         coeffs[s][1] = AudioFilterDsp::SvfStageK(stages, s, q);
      }
   }
   else
   {
      DspMath::Biquad bq;
      AudioFilterDsp::ConfigureBiquad(bq, type, freq, q, gainDb, sampleRate);
      coeffs[0][0] = bq.b0;
      coeffs[0][1] = bq.b1;
      coeffs[0][2] = bq.b2;
      coeffs[0][3] = bq.a1;
      coeffs[0][4] = bq.a2;
   }

   for (int s = 0; s < kStages; s++)
      for (int c = 0; c < kCoeffsPerStage; c++)
         mMailbox.Push(s * kCoeffsPerStage + c, coeffs[s][c]);

   mMailbox.Push(kOutputGainSlot, node.Param("outputGainDb"));

   // Raw freq/Q/gain, for ProcessBlock's per-sample recompute when the env
   // knob is driving the cutoff - see the class comment on kFreqSlot.
   mMailbox.Push(kFreqSlot, freq);
   mMailbox.Push(kQSlot, q);
   mMailbox.Push(kGainSlot, gainDb);
   mMailbox.Push(kEnvAmountSlot, node.Param("envAmount"));
   mMailbox.Push(kRateSlot, node.Param("rate"));
   mMailbox.Push(kDriveSlot, node.Param("drive"));
   mSync.store(node.Param("sync") != 0.0f ? 1 : 0, std::memory_order_relaxed);
   mRateDiv.store(std::clamp((int)(node.Param("rateDiv") + 0.5f), 0, MusicTime::kNumRateDivisions - 1),
                  std::memory_order_relaxed);
   mFreqParam.store(node.ParamIndex("freq"), std::memory_order_relaxed);
   mQParam.store(node.ParamIndex("q"), std::memory_order_relaxed);
   mGainParam.store(node.ParamIndex("gain"), std::memory_order_relaxed);
   mOutGainParam.store(node.ParamIndex("outputGainDb"), std::memory_order_relaxed);
   mEnvAmountParam.store(node.ParamIndex("envAmount"), std::memory_order_relaxed);
   mRateParam.store(node.ParamIndex("rate"), std::memory_order_relaxed);
   mDriveParam.store(node.ParamIndex("drive"), std::memory_order_relaxed);
}
