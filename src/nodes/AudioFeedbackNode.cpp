#include "AudioFeedbackNode.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>

#include "audio/AudioBuffer.h"
#include "audio/AudioEngine.h"
#include "audio/AudioNode.h"
#include "audio/DspMath.h"
#include "audio/MeterRing.h"
#include "audio/ParamMailbox.h"

namespace
{
   enum FeedbackParam
   {
      kFbGain = 0,
      kFbDampingHz = 1
   };
}

class AudioFeedbackRuntime : public AudioNode
{
public:
   AudioFeedbackRuntime()
   {
      mBuffer.assign((size_t)kAudioMaxChannels * (size_t)kAudioMaxBlockFrames, 0.0f);
      PrepareToPlay(48000.0, kAudioMaxBlockFrames);
   }

   bool IsFeedbackNode() const override { return true; }
   bool SupportsMultichannel() const override { return true; }

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
      mMailbox.PrepareToPlay(mSampleRate);
      mMailbox.SetImmediate(kFbGain, mInitGain.load(std::memory_order_relaxed));
      mMailbox.SetImmediate(kFbDampingHz, mInitDamping.load(std::memory_order_relaxed));
      for (int ch = 0; ch < kAudioMaxChannels; ch++)
         mDcBlockers[ch].SetSampleRate(mSampleRate);
      Reset();
   }

   void Reset() override
   {
      std::fill(mBuffer.begin(), mBuffer.end(), 0.0f);
      mBufferedFrames = 0;
      mBufferedChannels = 0;
      for (int ch = 0; ch < kAudioMaxChannels; ch++)
      {
         mLpState[ch] = 0.0f;
         mDcBlockers[ch].Reset();
      }
      mLastDampHz = -1.0f;
      mLastLpCoeff = 0.0f;
   }

   // Phase 1: output the audio latched from block N-1 (never reads inputs[0]).
   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      const int numFrames = std::min(output.numFrames, kAudioMaxBlockFrames);
      const int numChannels = std::min(output.numChannels, kAudioMaxChannels);
      const bool limit = mSafetyLimit.load(std::memory_order_relaxed);
      const float maxDampHz = std::max(AudioFeedbackNode::kMinDampingHz, (float)(mSampleRate * 0.48));
      const float twoPiOverSr = (float)(2.0 * M_PI / mSampleRate);

      float peak = 0.0f;
      for (int i = 0; i < numFrames; i++)
      {
         const float g = std::clamp(mMailbox.SmoothedValue(kFbGain),
                                    AudioFeedbackNode::kMinGain, AudioFeedbackNode::kMaxGain);
         const float rawDamp = std::clamp(mMailbox.SmoothedValue(kFbDampingHz),
                                          AudioFeedbackNode::kMinDampingHz, AudioFeedbackNode::kMaxDampingHz);
         if (rawDamp != mLastDampHz)
         {
            mLastDampHz = rawDamp;
            if (rawDamp >= 19950.0f)
               mLastLpCoeff = 0.0f;
            else
               mLastLpCoeff = expf(-twoPiOverSr * std::min(rawDamp, maxDampHz));
         }
         const float a = mLastLpCoeff;
         const float b = 1.0f - a;

         for (int ch = 0; ch < numChannels; ch++)
         {
            float x = (ch < mBufferedChannels && i < mBufferedFrames)
                         ? mBuffer[(size_t)ch * (size_t)kAudioMaxBlockFrames + (size_t)i]
                         : 0.0f;
            if (!std::isfinite(x))
               x = 0.0f;
            x *= g;
            float y = b * x + a * mLpState[ch];
            mLpState[ch] = y;
            y = mDcBlockers[ch].Process(y);
            if (limit)
               y = DspMath::FastTanh(y);
            if (!std::isfinite(y))
            {
               y = 0.0f;
               mLpState[ch] = 0.0f;
               mDcBlockers[ch].Reset();
            }
            output.channels[ch][i] = y;
            peak = std::max(peak, std::fabs(y));
         }
      }
      for (int ch = numChannels; ch < output.numChannels; ch++)
         std::fill(output.channels[ch], output.channels[ch] + output.numFrames, 0.0f);
      for (int ch = 0; ch < numChannels; ch++)
         if (numFrames < output.numFrames)
            std::fill(output.channels[ch] + numFrames, output.channels[ch] + output.numFrames, 0.0f);
      mMeter.Write(&peak, 1);
   }

   // Phase 2: latch the upstream node's output buffer for block N+1.
   void LatchFeedback(const AudioBuffer* input, int numFrames, int numChannels) override
   {
      const int frames = std::clamp(numFrames, 0, kAudioMaxBlockFrames);
      const int chans = std::clamp(numChannels, 0, kAudioMaxChannels);
      if (input == nullptr)
      {
         for (int ch = 0; ch < chans; ch++)
         {
            float* dst = mBuffer.data() + (size_t)ch * (size_t)kAudioMaxBlockFrames;
            std::fill(dst, dst + frames, 0.0f);
         }
         mBufferedFrames = frames;
         mBufferedChannels = chans;
         return;
      }
      const int copyCh = std::min(chans, input->numChannels);
      const int copyFrames = std::min(frames, input->numFrames);
      for (int ch = 0; ch < copyCh; ch++)
      {
         const float* src = input->channels[ch];
         float* dst = mBuffer.data() + (size_t)ch * (size_t)kAudioMaxBlockFrames;
         if (src != nullptr)
         {
            for (int i = 0; i < copyFrames; i++)
            {
               const float v = src[i];
               dst[i] = std::isfinite(v) ? v : 0.0f;
            }
         }
         else
         {
            std::fill(dst, dst + copyFrames, 0.0f);
         }
         if (copyFrames < frames)
            std::fill(dst + copyFrames, dst + frames, 0.0f);
      }
      for (int ch = copyCh; ch < chans; ch++)
      {
         float* dst = mBuffer.data() + (size_t)ch * (size_t)kAudioMaxBlockFrames;
         std::fill(dst, dst + frames, 0.0f);
      }
      mBufferedFrames = frames;
      mBufferedChannels = chans;
   }

   void PushParams(float gain, float dampingHz, bool safetyLimit)
   {
      const float g = std::clamp(gain, AudioFeedbackNode::kMinGain, AudioFeedbackNode::kMaxGain);
      const float d = std::clamp(dampingHz, AudioFeedbackNode::kMinDampingHz, AudioFeedbackNode::kMaxDampingHz);
      mInitGain.store(g, std::memory_order_relaxed);
      mInitDamping.store(d, std::memory_order_relaxed);
      mSafetyLimit.store(safetyLimit, std::memory_order_relaxed);
      mMailbox.Push(kFbGain, g);
      mMailbox.Push(kFbDampingHz, d);
   }

   MeterRing& Meter() { return mMeter; }

private:
   std::vector<float> mBuffer;
   int mBufferedFrames = 0;
   int mBufferedChannels = 0;

   double mSampleRate = 48000.0;
   ParamMailbox mMailbox;
   DspMath::DcBlocker mDcBlockers[kAudioMaxChannels];
   float mLpState[kAudioMaxChannels] = {};
   float mLastDampHz = -1.0f;
   float mLastLpCoeff = 0.0f;

   std::atomic<float> mInitGain { 0.5f };
   std::atomic<float> mInitDamping { 8000.0f };
   std::atomic<bool> mSafetyLimit { true };
   MeterRing mMeter;
};

AudioFeedbackNode::AudioFeedbackNode() = default;
AudioFeedbackNode::~AudioFeedbackNode() = default;

void AudioFeedbackNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioFeedbackRuntime>();
   mAudioNode->PushParams(gain, damping, safetyLimit);

   float peak = 0.0f;
   if (mAudioNode->Meter().ReadLatest(peak))
      mLevel = peak;
}

void AudioFeedbackNode::VisitParams(ParamVisitor& v)
{
   v.Float("gain", gain);
   v.Float("damping", damping);
   v.Bool("safetyLimit", safetyLimit);
   gain = std::clamp(gain, kMinGain, kMaxGain);
   damping = std::clamp(damping, kMinDampingHz, kMaxDampingHz);
}

AudioNode* AudioFeedbackNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioFeedbackRuntime>();
   return mAudioNode.get();
}
