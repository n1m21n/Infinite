#include "SpectrumSlideKernel.h"

#include <algorithm>
#include <cstring>

#include "SimdF4.h"
#include "nodes/AudioEffectNode.h"

namespace
{
   constexpr float kPi = 3.14159265358979323846f;
   constexpr float kHalfPi = 1.57079632679489661923f;
   constexpr float kTwoPi = 6.28318530717958647692f;
   constexpr float kInvTwoPi = 1.0f / kTwoPi;
   constexpr float kSilence = 1e-8f; // total spectral energy below this counts as silence

   inline float WrapPi(float x)
   {
      return x - kTwoPi * floorf((x + kPi) * kInvTwoPi);
   }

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

   // 4-wide sin and cos for angles in [-pi, pi], max error < 1.5e-7.
   inline void SinCosPiF4(VoiceSimd::F4 x, VoiceSimd::F4& outSin, VoiceSimd::F4& outCos)
   {
      using VoiceSimd::F4;
      const F4 ax = Abs(x);
      outCos = SinHalfPiF4(F4(kHalfPi) - ax);
      const F4 signedPi = SelectLess(x, F4(0.0f), F4(-kPi), F4(kPi));
      const F4 xs = SelectLess(F4(kHalfPi), ax, signedPi - x, x);
      outSin = SinHalfPiF4(xs);
   }

   inline VoiceSimd::F4 SqrtF4(VoiceSimd::F4 x)
   {
#if defined(INFINITE_F4_NEON)
      return VoiceSimd::F4(vsqrtq_f32(x.v));
#elif defined(INFINITE_F4_SSE)
      return VoiceSimd::F4(_mm_sqrt_ps(x.v));
#else
      VoiceSimd::F4 r;
      for (int i = 0; i < 4; i++) r.v[i] = sqrtf(x.v[i]);
      return r;
#endif
   }

   // 4-wide atan2(y, x) using octant + tan(pi/8) folding and degree-11
   // polynomial on [-0.4142, 0.4142] (max error < 1.5e-7 across all quadrants).
   inline VoiceSimd::F4 Atan2F4(VoiceSimd::F4 y, VoiceSimd::F4 x)
   {
      using VoiceSimd::F4;
      constexpr float kQuarterPi = 0.78539816339744830962f;
      constexpr float kTanPi8 = 0.41421356237309504880f;
      const F4 ax = Abs(x);
      const F4 ay = Abs(y);
      const F4 hi = Max(ax, ay);
      const F4 lo = Min(ax, ay);
      const F4 z0 = lo / Max(hi, F4(1.0e-30f));
      const F4 zFold = (z0 - F4(1.0f)) / (z0 + F4(1.0f));
      const F4 z = SelectLess(F4(kTanPi8), z0, zFold, z0);
      const F4 bias = SelectLess(F4(kTanPi8), z0, F4(kQuarterPi), F4(0.0f));
      const F4 z2 = z * z;
      F4 p(-0.0909090909f);
      p = p * z2 + F4(0.1111111111f);
      p = p * z2 + F4(-0.1428571429f);
      p = p * z2 + F4(0.2000000000f);
      p = p * z2 + F4(-0.3333333333f);
      F4 r = bias + z + z * (z2 * p);
      r = SelectLess(ax, ay, F4(kHalfPi) - r, r);
      r = SelectLess(x, F4(0.0f), F4(kPi) - r, r);
      r = SelectLess(y, F4(0.0f), F4(0.0f) - r, r);
      return r;
   }
}

void SpectrumSlideKernel::Side::Init()
{
   inputFifo.assign(kFftSize, 0.0f);
   phasePrev.assign(kNumBins + 1, 0.0f);
   fifoSamples = 0;
}

void SpectrumSlideKernel::Side::Reset()
{
   std::fill(inputFifo.begin(), inputFifo.end(), 0.0f);
   std::fill(phasePrev.begin(), phasePrev.end(), 0.0f);
   fifoSamples = 0;
}

void SpectrumSlideKernel::ChannelState::Init()
{
   a.Init();
   b.Init();
   outputOla.assign(kOlaSize, 0.0f);
   synthPhase.assign(kNumBins + 1, 0.0f);
   olaRead = 0;
}

void SpectrumSlideKernel::ChannelState::Reset()
{
   a.Reset();
   b.Reset();
   std::fill(outputOla.begin(), outputOla.end(), 0.0f);
   std::fill(synthPhase.begin(), synthPhase.end(), 0.0f);
   olaRead = 0;
}

void SpectrumSlideKernel::Spectrum::Init()
{
   re.assign(kNumBins, 0.0f);
   im.assign(kNumBins, 0.0f);
   mag.assign(kNumBins + 1, 0.0f);
   phase.assign(kNumBins + 1, 0.0f);
   inst.assign(kNumBins + 1, 0.0f);
   cdf.assign(kNumBins + 1, 0.0f);
   energy = 0.0f;
}

void SpectrumSlideKernel::PrepareToPlay(double sampleRate, int /*maxBlockSize*/)
{
   mSampleRate = sampleRate;
   mFft.Prepare(kLog2Fft);
   mWindow.resize(kFftSize);
   for (int n = 0; n < kFftSize; n++)
      mWindow[n] = 0.5f * (1.0f - cosf((float)(2.0 * M_PI * (double)n / (double)kFftSize)));
   mTime.assign(kFftSize, 0.0f);
   mOutRe.assign(kNumBins, 0.0f);
   mOutIm.assign(kNumBins, 0.0f);
   mA.Init();
   mB.Init();
   for (int ch = 0; ch < kMaxChannels; ch++)
   {
      mChA[ch].Init();
      mChB[ch].Init();
   }
   mMid.Init();
   mHist.assign(kNumBins + 2, 0.0f);
   mInstNum.assign(kNumBins + 2, 0.0f);
   mSrcA.assign(kNumBins + 2, 0.0f);
   mSrcB.assign(kNumBins + 2, 0.0f);
   mOutMag.assign(kNumBins + 2, 0.0f);
   mOutInst.assign(kNumBins + 2, 0.0f);
   for (int ch = 0; ch < kMaxChannels; ch++)
      mChannels[ch].Init();
}

void SpectrumSlideKernel::Reset()
{
   for (int ch = 0; ch < kMaxChannels; ch++)
      mChannels[ch].Reset();
   mMid.Reset();
}

void SpectrumSlideKernel::PushParams(const AudioEffectNode& node, double sampleRate)
{
   mSampleRate = sampleRate;
   mSlide.store(std::clamp(node.Param("slide"), 0.0f, 1.0f), std::memory_order_relaxed);
}

void SpectrumSlideKernel::Transform(const float* fifo, Spectrum& sp)
{
   for (int n = 0; n < kFftSize; n++)
      mTime[n] = fifo[n] * mWindow[n];
   mFft.Forward(mTime.data(), kLog2Fft, sp.re.data(), sp.im.data());
   for (int k = 0; k < kNumBins; k++)
   {
      sp.re[k] *= 0.5f;
      sp.im[k] *= 0.5f;
   }
}

// Magnitude / phase / instantaneous frequency (in bins) per bin and the
// normalised cumulative energy curve.
void SpectrumSlideKernel::AnalyseBins(Side& side, Spectrum& sp)
{
   const float hopAdv = kTwoPi * (float)kHopSize / (float)kFftSize;
   const float invHopAdv = 1.0f / hopAdv;
   float total = 0.0f;
   sp.cdf[0] = 0.0f;
   const float* rePtr = sp.re.data();
   const float* imPtr = sp.im.data();
   float* phasePrev = side.phasePrev.data();
   float* magPtr = sp.mag.data();
   float* phasePtr = sp.phase.data();
   float* instPtr = sp.inst.data();
   float* cdfPtr = sp.cdf.data();

   using VoiceSimd::F4;
   int k = 1;
   for (; k + 3 < kNumBins; k += 4)
   {
      const F4 vre = F4::Load(rePtr + k);
      const F4 vim = F4::Load(imPtr + k);
      const F4 vmag = SqrtF4(vre * vre + vim * vim);
      const F4 vph = Atan2F4(vim, vre);
      vmag.Store(magPtr + k);
      vph.Store(phasePtr + k);
   }
   for (; k < kNumBins; k++)
   {
      const float re = rePtr[k], im = imPtr[k];
      magPtr[k] = sqrtf(re * re + im * im);
      phasePtr[k] = atan2f(im, re);
   }

   for (int j = 1; j < kNumBins; j++)
   {
      const float mag = magPtr[j];
      const float ph = phasePtr[j];
      const float dev = WrapPi(ph - phasePrev[j] - (float)j * hopAdv);
      phasePrev[j] = ph;
      instPtr[j] = (float)j + dev * invHopAdv;
      total += mag * mag;
      cdfPtr[j] = total; // unnormalised for now
   }
   sp.energy = total;
   if (total > kSilence)
   {
      const float inv = 1.0f / total;
      for (int k = 1; k < kNumBins; k++)
         cdfPtr[k] *= inv;
      cdfPtr[kNumBins - 1] = 1.0f;
   }
}

void SpectrumSlideKernel::ProcessBlock(const AudioBuffer& in, const AudioBuffer* sidechain, AudioBuffer& out)
{
   const int numChannels = std::min({ in.numChannels, out.numChannels, kMaxChannels });
   const float normScale = 1.0f / ((float)kFftSize * 1.5f);
   const int olaMask = kOlaSize - 1;
   const bool hasSc = (sidechain && sidechain->numChannels > 0);

   if (numChannels > 0)
   {
      int pos = 0;
      while (pos < out.numFrames)
      {
         const int step = std::min(out.numFrames - pos, kFftSize - mChannels[0].a.fifoSamples);

         // Chunked OLA pop + bulk FIFO copy across all channels.
         for (int ch = 0; ch < numChannels; ch++)
         {
            ChannelState& st = mChannels[ch];
            const float* inA = in.channels[ch] + pos;
            const float* inB = hasSc
                                  ? sidechain->channels[std::min(ch, sidechain->numChannels - 1)] + pos
                                  : inA;
            float* outCh = out.channels[ch] + pos;
            float* ola = st.outputOla.data();

            const int r0 = st.olaRead;
            const int first = std::min(step, kOlaSize - r0);
            for (int i = 0; i < first; i++)
            {
               outCh[i] = DspMath::FlushDenormal(ola[r0 + i]);
               ola[r0 + i] = 0.0f;
            }
            const int rem = step - first;
            for (int i = 0; i < rem; i++)
            {
               outCh[first + i] = DspMath::FlushDenormal(ola[i]);
               ola[i] = 0.0f;
            }
            st.olaRead = (r0 + step) & olaMask;

            std::memcpy(st.a.inputFifo.data() + st.a.fifoSamples, inA, (size_t)step * sizeof(float));
            st.a.fifoSamples += step;
            std::memcpy(st.b.inputFifo.data() + st.b.fifoSamples, inB, (size_t)step * sizeof(float));
            st.b.fifoSamples += step;
         }
         pos += step;

         if (mChannels[0].a.fifoSamples < kFftSize)
            continue;

         if (numChannels == 1)
         {
            // Mono fast path: transform directly into mA/mB (no redundant ch0 copy/analysis).
            ChannelState& st = mChannels[0];
            Transform(st.a.inputFifo.data(), mA);
            AnalyseBins(mMid.a, mA);
            if (hasSc)
            {
               Transform(st.b.inputFifo.data(), mB);
               AnalyseBins(mMid.b, mB);
            }
            else
            {
               mB = mA;
               std::memcpy(mMid.b.phasePrev.data(), mMid.a.phasePrev.data(), mMid.a.phasePrev.size() * sizeof(float));
            }
            ProcessFrame(mMid, true);
         }
         else
         {
            // Stereo fast path: only compute mag+phase for per-channel spectra (inst/cdf are unused),
            // and skip B transform completely when no sidechain is connected.
            auto analyseMagPhase = [](Spectrum& sp) {
               using VoiceSimd::F4;
               const float* rePtr = sp.re.data();
               const float* imPtr = sp.im.data();
               float* magPtr = sp.mag.data();
               float* phasePtr = sp.phase.data();
               int k = 1;
               for (; k + 3 < kNumBins; k += 4)
               {
                  const F4 vre = F4::Load(rePtr + k);
                  const F4 vim = F4::Load(imPtr + k);
                  SqrtF4(vre * vre + vim * vim).Store(magPtr + k);
                  Atan2F4(vim, vre).Store(phasePtr + k);
               }
               for (; k < kNumBins; k++)
               {
                  const float re = rePtr[k], im = imPtr[k];
                  magPtr[k] = sqrtf(re * re + im * im);
                  phasePtr[k] = atan2f(im, re);
               }
            };

            const float avg = 1.0f / (float)numChannels;
            std::fill(mA.re.begin(), mA.re.end(), 0.0f);
            std::fill(mA.im.begin(), mA.im.end(), 0.0f);
            if (hasSc)
            {
               std::fill(mB.re.begin(), mB.re.end(), 0.0f);
               std::fill(mB.im.begin(), mB.im.end(), 0.0f);
            }
            for (int ch = 0; ch < numChannels; ch++)
            {
               ChannelState& st = mChannels[ch];
               Transform(st.a.inputFifo.data(), mChA[ch]);
               analyseMagPhase(mChA[ch]);
               for (int k = 0; k < kNumBins; k++)
               {
                  mA.re[k] += mChA[ch].re[k] * avg;
                  mA.im[k] += mChA[ch].im[k] * avg;
               }
               if (hasSc)
               {
                  Transform(st.b.inputFifo.data(), mChB[ch]);
                  analyseMagPhase(mChB[ch]);
                  for (int k = 0; k < kNumBins; k++)
                  {
                     mB.re[k] += mChB[ch].re[k] * avg;
                     mB.im[k] += mChB[ch].im[k] * avg;
                  }
               }
               else
               {
                  mChB[ch] = mChA[ch];
               }
            }
            AnalyseBins(mMid.a, mA);
            if (hasSc)
               AnalyseBins(mMid.b, mB);
            else
            {
               mB = mA;
               std::memcpy(mMid.b.phasePrev.data(), mMid.a.phasePrev.data(), mMid.a.phasePrev.size() * sizeof(float));
            }
            ProcessFrame(mMid, false);
         }

         const float* win = mWindow.data();
         float* timeBuf = mTime.data();
         for (int ch = 0; ch < numChannels; ch++)
         {
            ChannelState& st = mChannels[ch];
            if (numChannels > 1)
               ApplyToChannel(mChA[ch], mChB[ch]); // else mOutRe/mOutIm is already the channel's
            mFft.Inverse(mOutRe.data(), mOutIm.data(), kLog2Fft, timeBuf);

            // Contiguous OLA add (at most 2 spans, zero per-sample mask).
            float* ola = st.outputOla.data();
            const int w0 = st.olaRead;
            const int first = std::min(kFftSize, kOlaSize - w0);
            const int rem = kFftSize - first;
            for (int n = 0; n < first; n++)
               ola[w0 + n] += timeBuf[n] * win[n] * normScale;
            for (int n = 0; n < rem; n++)
               ola[n] += timeBuf[first + n] * win[first + n] * normScale;

            const size_t keep = (size_t)(kFftSize - kHopSize) * sizeof(float);
            std::memmove(st.a.inputFifo.data(), st.a.inputFifo.data() + kHopSize, keep);
            std::memmove(st.b.inputFifo.data(), st.b.inputFifo.data() + kHopSize, keep);
            st.a.fifoSamples = st.b.fifoSamples = kFftSize - kHopSize;
         }
      }
   }

   for (int ch = numChannels; ch < out.numChannels; ch++)
      std::memset(out.channels[ch], 0, (size_t)out.numFrames * sizeof(float));
}

// After ProcessFrame(mMid): output bin j carries the mid's transported
// magnitude mOutMag[j] at phase mMid.synthPhase[j], fed from source bins
// ~mSrcA[j]/mHist[j] and ~mSrcB[j]/mHist[j]. This channel gets the same, with
// its own level and phase relative to the mid at those source bins.
void SpectrumSlideKernel::ApplyToChannel(const Spectrum& chA, const Spectrum& chB)
{
   const float s = mSlide.load(std::memory_order_relaxed);
   const float oneMinusS = 1.0f - s;
   float* outRe = mOutRe.data();
   float* outIm = mOutIm.data();
   outRe[0] = oneMinusS * chA.re[0] + s * chB.re[0];
   outIm[0] = oneMinusS * chA.im[0] + s * chB.im[0];

   const Spectrum& midSrc = s < 0.5f ? mA : mB;
   const Spectrum& chSrc = s < 0.5f ? chA : chB;
   const bool useA = (s < 0.5f);

   alignas(16) float magBuf[kNumBins];
   alignas(16) float phaseBuf[kNumBins];
   const float* hist = mHist.data();
   const float* outMag = mOutMag.data();
   const float* srcA = mSrcA.data();
   const float* srcB = mSrcB.data();
   const float* chAMag = chA.mag.data();
   const float* chBMag = chB.mag.data();
   const float* mAMag = mA.mag.data();
   const float* mBMag = mB.mag.data();
   const float* midSynth = mMid.synthPhase.data();
   const float* chSrcPhase = chSrc.phase.data();
   const float* midSrcPhase = midSrc.phase.data();

   for (int j = 1; j < kNumBins; j++)
   {
      const float h = hist[j];
      const float om = outMag[j];
      if (h <= 1e-9f || om <= 0.0f)
      {
         magBuf[j] = 0.0f;
         phaseBuf[j] = 0.0f;
         continue;
      }
      const int sa = std::clamp((int)lroundf(srcA[j] / h), 1, kNumBins - 1);
      const int sb = std::clamp((int)lroundf(srcB[j] / h), 1, kNumBins - 1);
      const float rA = chAMag[sa] / std::max(mAMag[sa], 1e-9f);
      const float rB = chBMag[sb] / std::max(mBMag[sb], 1e-9f);
      const float ratio = std::clamp(oneMinusS * rA + s * rB, 0.0f, 4.0f);
      const int src = useA ? sa : sb;
      magBuf[j] = om * ratio;
      phaseBuf[j] = WrapPi(midSynth[j] + (chSrcPhase[src] - midSrcPhase[src]));
   }

   using VoiceSimd::F4;
   int j = 1;
   for (; j + 3 < kNumBins; j += 4)
   {
      F4 vs, vc;
      SinCosPiF4(F4::Load(phaseBuf + j), vs, vc);
      const F4 vm = F4::Load(magBuf + j);
      (vm * vc).Store(outRe + j);
      (vm * vs).Store(outIm + j);
   }
   for (; j < kNumBins; j++)
   {
      outRe[j] = magBuf[j] * cosf(phaseBuf[j]);
      outIm[j] = magBuf[j] * sinf(phaseBuf[j]);
   }
}

// mA / mB hold the two analysed spectra. Write the morph to mOutRe/mOutIm.
void SpectrumSlideKernel::ProcessFrame(ChannelState& st, bool writeOutput)
{
   const float s = mSlide.load(std::memory_order_relaxed);
   const float oneMinusS = 1.0f - s;
   const float hopAdv = kTwoPi * (float)kHopSize / (float)kFftSize;

   if (writeOutput)
   {
      std::fill(mOutRe.begin(), mOutRe.end(), 0.0f);
      std::fill(mOutIm.begin(), mOutIm.end(), 0.0f);
      mOutRe[0] = oneMinusS * mA.re[0] + s * mB.re[0];
      mOutIm[0] = oneMinusS * mA.im[0] + s * mB.im[0];
   }

   const bool haveA = mA.energy > kSilence;
   const bool haveB = mB.energy > kSilence;
   if (!haveA && !haveB)
   {
      std::fill(st.synthPhase.begin(), st.synthPhase.end(), 0.0f);
      std::fill(mOutMag.begin(), mOutMag.end(), 0.0f);
      std::fill(mHist.begin(), mHist.end(), 0.0f);
      return;
   }
   // A silent side has no distribution to move: borrow the other's shape so
   // the morph reduces to a level fade instead of dragging energy to a ghost.
   const Spectrum& dA = haveA ? mA : mB;
   const Spectrum& dB = haveB ? mB : mA;
   const float energy = oneMinusS * mA.energy + s * mB.energy;
   const Spectrum& phaseSrc = s < 0.5f ? dA : dB;

   // 1. Transport equal-energy quantile levels.
   std::memset(mHist.data(), 0, mHist.size() * sizeof(float));
   std::memset(mInstNum.data(), 0, mInstNum.size() * sizeof(float));
   std::memset(mSrcA.data(), 0, mSrcA.size() * sizeof(float));
   std::memset(mSrcB.data(), 0, mSrcB.size() * sizeof(float));

   const float* cdfA = dA.cdf.data();
   const float* cdfB = dB.cdf.data();
   const float* instA = dA.inst.data();
   const float* instB = dB.inst.data();
   float* hist = mHist.data();
   float* instNum = mInstNum.data();
   float* srcA = mSrcA.data();
   float* srcB = mSrcB.data();

   const float w = 1.0f / (float)kQuantiles;
   constexpr float kMaxBinF = (float)(kNumBins - 1);
   int ia = 1, ib = 1;

   for (int q = 0; q < kQuantiles; q++)
   {
      const float u = ((float)q + 0.5f) * w;
      while (ia < kNumBins - 1 && cdfA[ia] < u) ia++;
      while (ib < kNumBins - 1 && cdfB[ib] < u) ib++;
      const float mA_ = std::max(cdfA[ia] - cdfA[ia - 1], 1e-12f);
      const float mB_ = std::max(cdfB[ib] - cdfB[ib - 1], 1e-12f);
      const float qa = std::clamp((float)ia - 0.5f + (u - cdfA[ia - 1]) / mA_, 1.0f, kMaxBinF);
      const float qb = std::clamp((float)ib - 0.5f + (u - cdfB[ib - 1]) / mB_, 1.0f, kMaxBinF);
      const float x = oneMinusS * qa + s * qb;

      const int ra = std::clamp((int)lroundf(qa), 1, kNumBins - 1);
      const int rb = std::clamp((int)lroundf(qb), 1, kNumBins - 1);
      const float inst = x + oneMinusS * (instA[ra] - (float)ra) + s * (instB[rb] - (float)rb);

      const int j = std::clamp((int)lroundf(x), 1, kNumBins - 1);
      hist[j] += w;
      instNum[j] += w * inst;
      srcA[j] += w * (float)ra;
      srcB[j] += w * (float)rb;
   }

   // 2. Output magnitude and instantaneous frequency per bin.
   float maxMag = 0.0f;
   float* outMag = mOutMag.data();
   float* outInst = mOutInst.data();
   for (int j = 1; j < kNumBins; j++)
   {
      const float h = hist[j];
      if (h > 1e-9f)
      {
         const float mag = sqrtf(h * energy);
         outMag[j] = mag;
         outInst[j] = instNum[j] / h;
         if (mag > maxMag) maxMag = mag;
      }
      else
      {
         outMag[j] = 0.0f;
         outInst[j] = (float)j;
      }
   }

   // 3. Peaks of the output, regions valley to valley, one phase accumulator
   //    per peak; the rest of a region keeps the source phase relationships.
   int peaks[256];
   int numPeaks = 0;
   const float thresh = std::max(maxMag * 0.003f, 1e-6f);
   for (int k = 2; k < kNumBins - 2 && numPeaks < 256; k++)
   {
      const float m = outMag[k];
      if (m > thresh && m > outMag[k - 1] && m >= outMag[k + 1] && m > outMag[k - 2] && m >= outMag[k + 2])
         peaks[numPeaks++] = k;
   }

   alignas(16) float newPhase[kNumBins + 1];
   std::memcpy(newPhase, st.synthPhase.data(), (kNumBins + 1) * sizeof(float));

   const float* srcPick = (s < 0.5f) ? srcA : srcB;
   auto srcBin = [&](int j) {
      const float h = std::max(hist[j], 1e-9f);
      return std::clamp((int)lroundf(srcPick[j] / h), 1, kNumBins - 1);
   };

   const float* phaseSrcPtr = phaseSrc.phase.data();
   int prevValley = 0;
   for (int pi = 0; pi < numPeaks; pi++)
   {
      const int p = peaks[pi];
      int lo = (pi > 0) ? (prevValley + (prevValley < p ? 1 : 0)) : 1;
      int hi = kNumBins - 1;
      if (pi + 1 < numPeaks)
      {
         int v = p;
         const int pNext = peaks[pi + 1];
         float vMag = outMag[v];
         for (int k = p + 1; k <= pNext; k++)
         {
            if (outMag[k] < vMag)
            {
               vMag = outMag[k];
               v = k;
            }
         }
         hi = v;
         prevValley = v;
      }
      lo = std::min(lo, p);
      hi = std::max(hi, p);

      const float pPhase = WrapPi(st.synthPhase[p] + hopAdv * outInst[p]);
      const float srcP = phaseSrcPtr[srcBin(p)];
      for (int k = lo; k <= hi; k++)
         newPhase[k] = WrapPi(pPhase + (phaseSrcPtr[srcBin(k)] - srcP));
   }

   // Bins outside any region (no peaks at all) run free at their own frequency.
   if (numPeaks == 0)
      for (int k = 1; k < kNumBins; k++)
         newPhase[k] = WrapPi(st.synthPhase[k] + hopAdv * outInst[k]);

   std::memcpy(st.synthPhase.data() + 1, newPhase + 1, (size_t)(kNumBins - 1) * sizeof(float));

   if (writeOutput)
   {
      using VoiceSimd::F4;
      float* outRe = mOutRe.data();
      float* outIm = mOutIm.data();
      int k = 1;
      for (; k + 3 < kNumBins; k += 4)
      {
         F4 vs, vc;
         SinCosPiF4(F4::Load(newPhase + k), vs, vc);
         const F4 vm = F4::Load(outMag + k);
         (vm * vc).Store(outRe + k);
         (vm * vs).Store(outIm + k);
      }
      for (; k < kNumBins; k++)
      {
         outRe[k] = outMag[k] * cosf(newPhase[k]);
         outIm[k] = outMag[k] * sinf(newPhase[k]);
      }
   }
}
