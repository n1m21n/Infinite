#include "DriveKernel.h"

#include "nodes/AudioEffectNode.h"

// The sample rate comes from PrepareToPlay, never from here: writing it
// from the main thread raced the audio thread's read.
void DriveKernel::PushParams(const AudioEffectNode& node, double /*sampleRate*/)
{
   mMailbox.Push(kDriveDb, node.Param("drive"));
   mMailbox.Push(kBias, node.Param("bias"));
   mMailbox.Push(kTone, node.Param("tone"));
   mMailbox.Push(kColor, node.Param("color"));
   mMailbox.Push(kOutputDb, node.Param("output"));
   mDriveParam.store(node.ParamIndex("drive"), std::memory_order_relaxed);
   mBiasParam.store(node.ParamIndex("bias"), std::memory_order_relaxed);
   mToneParam.store(node.ParamIndex("tone"), std::memory_order_relaxed);
   mColorParam.store(node.ParamIndex("color"), std::memory_order_relaxed);
   mOutputParam.store(node.ParamIndex("output"), std::memory_order_relaxed);
}

void DriveKernel::ProcessBlock(const AudioBuffer& in, const AudioBuffer* sidechain, AudioBuffer& out)
{
   ProcessBlockWithMod(in, sidechain, out, AudioMod::BlockView());
}

void DriveKernel::ProcessBlockWithMod(const AudioBuffer& in, const AudioBuffer* /*sidechain*/, AudioBuffer& out,
                                      const AudioMod::BlockView& mod)
{
   const int numChannels = std::min(in.numChannels, std::min(out.numChannels, kMaxChannels));
   const float* driveMod = mod.Active() ? mod.BufferFor(mDriveParam.load(std::memory_order_relaxed)) : nullptr;
   const float* biasMod = mod.Active() ? mod.BufferFor(mBiasParam.load(std::memory_order_relaxed)) : nullptr;
   const float* toneMod = mod.Active() ? mod.BufferFor(mToneParam.load(std::memory_order_relaxed)) : nullptr;
   const float* colorMod = mod.Active() ? mod.BufferFor(mColorParam.load(std::memory_order_relaxed)) : nullptr;
   const float* outputMod = mod.Active() ? mod.BufferFor(mOutputParam.load(std::memory_order_relaxed)) : nullptr;

   for (int i = 0; i < out.numFrames; i++)
   {
      const float driveDb = driveMod != nullptr ? driveMod[i] : mMailbox.SmoothedValue(kDriveDb);
      const float bias = biasMod != nullptr ? biasMod[i] : mMailbox.SmoothedValue(kBias);
      const float tone = toneMod != nullptr ? toneMod[i] : mMailbox.SmoothedValue(kTone);
      const float color = std::clamp(colorMod != nullptr ? colorMod[i] : mMailbox.SmoothedValue(kColor), 0.0f, 1.0f);
      const float outputDb = outputMod != nullptr ? outputMod[i] : mMailbox.SmoothedValue(kOutputDb);
      if (!mHasOutputGain || outputDb != mLastOutputDb)
      {
         mHasOutputGain = true;
         mLastOutputDb = outputDb;
         mLastOutputGain = DspMath::DbToLinear(outputDb);
      }
      const float outputGain = mLastOutputGain;

      if (!mHasShape || driveDb != mLastDriveDb || bias != mLastBias || color != mLastColor)
      {
         mHasShape = true;
         mLastDriveDb = driveDb;
         mLastBias = bias;
         mLastColor = color;
         mLastShape = DriveDsp::ShapeParams(driveDb, bias, color);
      }
      const DriveDsp::ShapeParams& shape = mLastShape;
      const int factor = mOversampler.Factor();
      int ch = 0;
      for (; ch + 1 < numChannels; ch += 2)
      {
         const int pair = ch >> 1;
         float os0[MinPhaseOversampler::kMaxFactor], os1[MinPhaseOversampler::kMaxFactor];
         mOversampler.UpStereo(pair, in.channels[ch][i], in.channels[ch + 1][i], os0, os1);
         for (int k = 0; k < factor; k++)
         {
            os0[k] = mAdaa[ch].Process(os0[k], shape);
            os1[k] = mAdaa[ch + 1].Process(os1[k], shape);
         }
         float x0 = 0.0f, x1 = 0.0f;
         mOversampler.DownStereo(pair, os0, os1, x0, x1);
         x0 = mToneFilters[ch].Process(mDcBlockers[ch].Process(x0), tone, (float)mSampleRate);
         x1 = mToneFilters[ch + 1].Process(mDcBlockers[ch + 1].Process(x1), tone, (float)mSampleRate);
         out.channels[ch][i] = x0 * outputGain;
         out.channels[ch + 1][i] = x1 * outputGain;
      }
      for (; ch < numChannels; ch++)
      {
         float os[MinPhaseOversampler::kMaxFactor];
         mOversampler.Up(ch, in.channels[ch][i], os);
         for (int k = 0; k < factor; k++)
            os[k] = mAdaa[ch].Process(os[k], shape);
         float x = mOversampler.Down(ch, os);
         x = mDcBlockers[ch].Process(x);
         x = mToneFilters[ch].Process(x, tone, (float)mSampleRate);
         out.channels[ch][i] = x * outputGain;
      }
      for (int c = numChannels; c < out.numChannels; c++)
         out.channels[c][i] = 0.0f;
   }
}

// The input through the same up + down filters as the wet path, with no
// curve between them: what the mix has to blend against (DriveKernel.h).
bool DriveKernel::ProcessDry(const AudioBuffer& in, AudioBuffer& dry)
{
   const int numChannels = std::min(in.numChannels, std::min(dry.numChannels, kMaxChannels));
   int ch = 0;
   for (; ch + 1 < numChannels; ch += 2)
   {
      const int pair = ch >> 1;
      for (int i = 0; i < dry.numFrames; i++)
      {
         float os0[MinPhaseOversampler::kMaxFactor], os1[MinPhaseOversampler::kMaxFactor];
         mDryOversampler.UpStereo(pair, in.channels[ch][i], in.channels[ch + 1][i], os0, os1);
         mDryOversampler.DownStereo(pair, os0, os1, dry.channels[ch][i], dry.channels[ch + 1][i]);
      }
   }
   for (; ch < numChannels; ch++)
      for (int i = 0; i < dry.numFrames; i++)
      {
         float os[MinPhaseOversampler::kMaxFactor];
         mDryOversampler.Up(ch, in.channels[ch][i], os);
         dry.channels[ch][i] = mDryOversampler.Down(ch, os);
      }
   for (int c = numChannels; c < dry.numChannels; c++)
      std::fill(dry.channels[c], dry.channels[c] + dry.numFrames, 0.0f);
   return true;
}
