#include "SpecBlurKernel.h"

#include "SimdF4.h"
#include "nodes/AudioEffectNode.h"

namespace
{
   constexpr float kPi = 3.14159265358979323846f;
   constexpr float kHalfPi = 1.57079632679489661923f;
   constexpr float kTwoPi = 6.28318530717958647692f;
   constexpr float kInvTwoPi = 1.0f / kTwoPi;

   inline float WrapPi(float x)
   {
      return x - kTwoPi * floorf((x + kPi) * kInvTwoPi);
   }

   // Degree-9 minimax sin polynomial on [-pi/2, pi/2], max error < 1e-7.
   inline VoiceSimd::F4 SinHalfPiF4(VoiceSimd::F4 x)
   {
      using VoiceSimd::F4;
      const F4 x2 = x * x;
      F4 p(2.75573192e-6f);
      p = p * x2 + F4(-1.98412698e-4f);
      p = p * x2 + F4(8.33333333e-3f);
      p = p * x2 + F4(-1.66666667e-1f);
      return x + x * (x2 * p);
   }

   // 4-wide sin and cos for angles already in [-pi, pi], max error < 1.5e-7.
   inline void SinCosPiF4(VoiceSimd::F4 x, VoiceSimd::F4& outSin, VoiceSimd::F4& outCos)
   {
      using VoiceSimd::F4;
      const F4 ax = Abs(x);
      // cos(x) = sin(pi/2 - |x|), argument is directly in [-pi/2, pi/2].
      outCos = SinHalfPiF4(F4(kHalfPi) - ax);
      // sin(x): fold |x| > pi/2 via copysign(pi, x) - x into [-pi/2, pi/2].
      const F4 signedPi = SelectLess(x, F4(0.0f), F4(-kPi), F4(kPi));
      const F4 xs = SelectLess(F4(kHalfPi), ax, signedPi - x, x);
      outSin = SinHalfPiF4(xs);
   }
}

void SpecBlurKernel::PrepareToPlay(double sampleRate, int /*maxBlockSize*/)
{
   mSampleRate = sampleRate;
   mFft.Prepare(kLog2Fft);

   mWindow.resize(kFftSize);
   for (int n = 0; n < kFftSize; n++)
   {
      mWindow[n] = 0.5f * (1.0f - cosf((float)(2.0 * M_PI * (double)n / (double)kFftSize)));
   }

   mRealScratch.assign(kNumBins, 0.0f);
   mImagScratch.assign(kNumBins, 0.0f);
   mTimeScratch.assign(kFftSize, 0.0f);

   for (int ch = 0; ch < kMaxChannels; ch++)
   {
      mChannels[ch].Init();
      mChannels[ch].rngState = 0x853c49e6u ^ (uint32_t)(ch * 0x1f3d5b79u);
   }

   Reset();
}

void SpecBlurKernel::Reset()
{
   for (int ch = 0; ch < kMaxChannels; ch++)
      mChannels[ch].Reset();
}

void SpecBlurKernel::PushParams(const AudioEffectNode& node, double sampleRate)
{
   mSampleRate = sampleRate;

   const float blurTimeMs = std::clamp(node.Param("blurTime"), 10.0f, 5000.0f);
   const float blurSec = blurTimeMs / 1000.0f;
   const float tilt = std::clamp(node.Param("tilt"), -1.0f, 1.0f);
   const float diffusion = std::clamp(node.Param("diffusion"), 0.0f, 1.0f);
   const bool freeze = node.Param("freeze") > 0.5f;
   const bool analog = node.Param("analog") > 0.5f;

   float tempAlpha[kNumBins + 1];
   for (int k = 0; k <= kNumBins; k++)
   {
      const float f_k = (float)k * (float)sampleRate / (float)kFftSize;
      const float fNorm = std::max(f_k, 20.0f) / 1000.0f;
      float tau_k = blurSec * powf(fNorm, tilt);
      tau_k = std::max(tau_k, 0.0001f);
      float alpha_k = expf(-(float)kHopSize / ((float)sampleRate * tau_k));
      tempAlpha[k] = std::clamp(alpha_k, 0.0f, 0.99999f);
   }

   mSeq.fetch_add(1, std::memory_order_release);
   memcpy(mAlphaTableTarget, tempAlpha, sizeof(tempAlpha));
   mDiffusionTarget = diffusion;
   mFreezeTarget = freeze ? 1 : 0;
   mAnalogTarget = analog ? 1 : 0;
   mSeq.fetch_add(1, std::memory_order_release);
}

void SpecBlurKernel::ProcessBlock(const AudioBuffer& in, const AudioBuffer* /*sidechain*/, AudioBuffer& out)
{
   // Seqlock snapshot
   uint32_t s0, s1;
   do {
      s0 = mSeq.load(std::memory_order_acquire);
      if (s0 & 1u) break;
      memcpy(mAlphaTableLocal, mAlphaTableTarget, sizeof(mAlphaTableLocal));
      mDiffusionLocal = mDiffusionTarget;
      mFreezeLocal = mFreezeTarget;
      mAnalogLocal = mAnalogTarget;
      s1 = mSeq.load(std::memory_order_acquire);
   } while (s0 != s1);

   const int numChannels = std::min({ in.numChannels, out.numChannels, kMaxChannels });
   const float hopPhaseAdv = kTwoPi * (float)kHopSize / (float)kFftSize;
   const float normScale = 1.0f / ((float)kFftSize * 1.5f);
   constexpr int kOlaMask = kFftSize * 2 - 1;

   for (int ch = 0; ch < numChannels; ch++)
   {
      ChannelState& state = mChannels[ch];
      const float* inData = in.channels[ch];
      float* outData = out.channels[ch];
      float* ola = state.outputOla.data();
      float* fifo = state.inputFifo.data();
      const float* win = mWindow.data();
      float* timeBuf = mTimeScratch.data();
      float* reBuf = mRealScratch.data();
      float* imBuf = mImagScratch.data();

      int pos = 0;
      while (pos < out.numFrames)
      {
         const int step = std::min(out.numFrames - pos, kFftSize - state.fifoSamples);

         // Contiguous OLA pop + zero (at most 2 spans, zero per-sample mask).
         {
            const int r0 = state.olaRead;
            const int first = std::min(step, (kFftSize * 2) - r0);
            for (int i = 0; i < first; i++)
            {
               outData[pos + i] = DspMath::FlushDenormal(ola[r0 + i]);
               ola[r0 + i] = 0.0f;
            }
            const int rem = step - first;
            for (int i = 0; i < rem; i++)
            {
               outData[pos + first + i] = DspMath::FlushDenormal(ola[i]);
               ola[i] = 0.0f;
            }
            state.olaRead = (r0 + step) & kOlaMask;
         }

         std::memcpy(fifo + state.fifoSamples, inData + pos, (size_t)step * sizeof(float));
         state.fifoSamples += step;
         pos += step;

         if (state.fifoSamples >= kFftSize)
         {
            if (mPassthroughOnly)
            {
               for (int n = 0; n < kFftSize; n++)
                  timeBuf[n] = fifo[n] * win[n];
               mFft.Forward(timeBuf, kLog2Fft, reBuf, imBuf);
               for (int k = 0; k < kNumBins; k++)
               {
                  reBuf[k] *= 0.5f;
                  imBuf[k] *= 0.5f;
               }
            }
            else if (mFreezeLocal)
            {
               // Frozen fast path: magState and deltaPhiFrozen are constant, so
               // skip the full Forward FFT and per-bin sqrtf/atan2f completely.
               // Compute DC and Nyquist signs directly in O(N) multiply-adds.
               float dcSum = 0.0f, nyqSum = 0.0f;
               for (int n = 0; n < kFftSize; n += 2)
               {
                  const float e = fifo[n] * win[n];
                  const float o = fifo[n + 1] * win[n + 1];
                  dcSum += e + o;
                  nyqSum += e - o;
               }
               reBuf[0] = (dcSum >= 0.0f ? 1.0f : -1.0f) * state.magState[0];
               imBuf[0] = (nyqSum >= 0.0f ? 1.0f : -1.0f) * state.magState[kNumBins];

               // Advance synth phases and resynthesise 4 bins at a time via SIMD SinCosPiF4.
               uint32_t rng = state.rngState;
               const float diffPi = mDiffusionLocal * kPi;
               float* phaseSynth = state.phaseSynth.data();
               const float* deltaPhi = state.deltaPhiFrozen.data();
               const float* magState = state.magState.data();

               for (int k = 1; k < kNumBins; k++)
               {
                  rng ^= rng << 13;
                  rng ^= rng >> 17;
                  rng ^= rng << 5;
                  const float rngFloat = ((float)(rng & 0x00FFFFFFu) * (1.0f / 8388608.0f)) - 1.0f;
                  phaseSynth[k] = WrapPi(phaseSynth[k] + deltaPhi[k] + diffPi * rngFloat);
               }
               state.rngState = rng;

               using VoiceSimd::F4;
               int k = 1;
               for (; k + 3 < kNumBins; k += 4)
               {
                  F4 vs, vc;
                  SinCosPiF4(F4::Load(phaseSynth + k), vs, vc);
                  const F4 vm = F4::Load(magState + k);
                  (vm * vc).Store(reBuf + k);
                  (vm * vs).Store(imBuf + k);
               }
               for (; k < kNumBins; k++)
               {
                  reBuf[k] = magState[k] * cosf(phaseSynth[k]);
                  imBuf[k] = magState[k] * sinf(phaseSynth[k]);
               }
            }
            else
            {
               // Active blur path: window + Forward FFT + polar smoothing + SIMD SinCos resynthesis.
               for (int n = 0; n < kFftSize; n++)
                  timeBuf[n] = fifo[n] * win[n];

               mFft.Forward(timeBuf, kLog2Fft, reBuf, imBuf);

               for (int k = 0; k < kNumBins; k++)
               {
                  reBuf[k] *= 0.5f;
                  imBuf[k] *= 0.5f;
               }

               // 1. DC (real[0]) and Nyquist (imag[0]) as independent real magnitudes
               const float dcAlpha = mAlphaTableLocal[0];
               const float nyqAlpha = mAlphaTableLocal[kNumBins];
               const float magDc = std::fabs(reBuf[0]);
               const float magNyq = std::fabs(imBuf[0]);
               const float sgnDc = (reBuf[0] >= 0.0f ? 1.0f : -1.0f);
               const float sgnNyq = (imBuf[0] >= 0.0f ? 1.0f : -1.0f);

               state.magState[0] = dcAlpha * state.magState[0] + (1.0f - dcAlpha) * magDc;
               state.magState[kNumBins] = nyqAlpha * state.magState[kNumBins] + (1.0f - nyqAlpha) * magNyq;
               reBuf[0] = sgnDc * state.magState[0];
               imBuf[0] = sgnNyq * state.magState[kNumBins];

               // 2. Complex bins 1 .. kNumBins - 1
               uint32_t rng = state.rngState;
               const float diffPi = mDiffusionLocal * kPi;
               float* magState = state.magState.data();
               float* phasePrev = state.phasePrev.data();
               float* deltaPhi = state.deltaPhiFrozen.data();
               float* phaseSynth = state.phaseSynth.data();
               const float* alphaTab = mAlphaTableLocal;

               for (int k = 1; k < kNumBins; k++)
               {
                  const float r = reBuf[k];
                  const float im = imBuf[k];
                  const float mag = sqrtf(r * r + im * im);
                  const float phase = atan2f(im, r);

                  const float alpha_k = alphaTab[k];
                  const float expectedAdv = (float)k * hopPhaseAdv;

                  magState[k] = alpha_k * magState[k] + (1.0f - alpha_k) * mag;

                  const float phaseDev = WrapPi(phase - phasePrev[k] - expectedAdv);
                  phasePrev[k] = phase;
                  deltaPhi[k] = expectedAdv + phaseDev;

                  rng ^= rng << 13;
                  rng ^= rng >> 17;
                  rng ^= rng << 5;
                  const float rngFloat = ((float)(rng & 0x00FFFFFFu) * (1.0f / 8388608.0f)) - 1.0f;
                  phaseSynth[k] = WrapPi(phaseSynth[k] + deltaPhi[k] + diffPi * rngFloat);
               }
               state.rngState = rng;

               using VoiceSimd::F4;
               int k = 1;
               for (; k + 3 < kNumBins; k += 4)
               {
                  F4 vs, vc;
                  SinCosPiF4(F4::Load(phaseSynth + k), vs, vc);
                  const F4 vm = F4::Load(magState + k);
                  (vm * vc).Store(reBuf + k);
                  (vm * vs).Store(imBuf + k);
               }
               for (; k < kNumBins; k++)
               {
                  reBuf[k] = magState[k] * cosf(phaseSynth[k]);
                  imBuf[k] = magState[k] * sinf(phaseSynth[k]);
               }
            }

            mFft.Inverse(reBuf, imBuf, kLog2Fft, timeBuf);

            // Contiguous OLA accumulate (at most 2 spans, analog check hoisted).
            const int w0 = state.olaRead;
            const int first = std::min(kFftSize, (kFftSize * 2) - w0);
            const int rem = kFftSize - first;
            if (mAnalogLocal)
            {
               for (int n = 0; n < first; n++)
                  ola[w0 + n] += AnalogDsp::AsymTanh(timeBuf[n] * win[n] * normScale);
               for (int n = 0; n < rem; n++)
                  ola[n] += AnalogDsp::AsymTanh(timeBuf[first + n] * win[first + n] * normScale);
            }
            else
            {
               for (int n = 0; n < first; n++)
                  ola[w0 + n] += timeBuf[n] * win[n] * normScale;
               for (int n = 0; n < rem; n++)
                  ola[n] += timeBuf[first + n] * win[first + n] * normScale;
            }

            std::memmove(fifo, fifo + kHopSize, (kFftSize - kHopSize) * sizeof(float));
            state.fifoSamples = kFftSize - kHopSize;
         }
      }
   }

   for (int ch = numChannels; ch < out.numChannels; ch++)
   {
      for (int i = 0; i < out.numFrames; i++)
         out.channels[ch][i] = 0.0f;
   }
}
