#include "KeySnapKernel.h"

#include <algorithm>
#include <cstring>

#include "SimdF4.h"
#include "audio/MusicTime.h"
#include "core/Transport.h"
#include "nodes/AudioEffectNode.h"

namespace
{
   constexpr float kPi = 3.14159265358979323846f;
   constexpr float kHalfPi = 1.57079632679489661923f;
   constexpr float kTwoPi = 6.28318530717958647692f;
   constexpr float kMinHz = 40.0f;
   constexpr float kMaxHz = 8000.0f;
   // A peak must be within 40 dB of the frame's strongest, and above an
   // absolute floor, to be corrected. Quieter content passes through.
   constexpr float kPeakRelFloor = 0.01f;
   constexpr float kPeakAbsFloor = 1e-3f;

   inline float WrapPi(float x)
   {
      constexpr float kInvTwoPi = 0.15915494309189533577f;
      x -= kTwoPi * std::nearbyintf(x * kInvTwoPi);
      if (x > 3.14159265f) x -= kTwoPi;
      else if (x <= -3.14159265f) x += kTwoPi;
      return x;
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

   inline VoiceSimd::F4 Atan2F4(VoiceSimd::F4 y, VoiceSimd::F4 x)
   {
      using VoiceSimd::F4;
      constexpr float kQuarterPi = 0.78539816339744830962f;
      constexpr float kTanPi8 = 0.41421356237309504880f;
      const F4 ax = Abs(x), ay = Abs(y);
      const F4 hi = Max(ax, ay), lo = Min(ax, ay);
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

void KeySnapKernel::ChannelState::Init(int fftSize, int olaSize)
{
   const int numBins = fftSize / 2;
   inputFifo.assign(fftSize, 0.0f);
   outputOla.assign(olaSize, 0.0f);
   phasePrev.assign(numBins + 1, 0.0f);
   synthPhase.assign(numBins + 1, 0.0f);
   synthPhaseNext.assign(numBins + 1, 0.0f);
   glideSt.assign(numBins + 1, 0.0f);
   glideStNext.assign(numBins + 1, 0.0f);
   hasSynth.assign(numBins + 1, 0);
   hasSynthNext.assign(numBins + 1, 0);
   fifoSamples = 0;
   olaRead = 0;
}

void KeySnapKernel::ChannelState::Reset()
{
   std::fill(inputFifo.begin(), inputFifo.end(), 0.0f);
   std::fill(outputOla.begin(), outputOla.end(), 0.0f);
   std::fill(phasePrev.begin(), phasePrev.end(), 0.0f);
   std::fill(hasSynth.begin(), hasSynth.end(), (uint8_t)0);
   std::fill(hasSynthNext.begin(), hasSynthNext.end(), (uint8_t)0);
   fifoSamples = 0;
   olaRead = 0;
}

uint32_t KeySnapKernel::ScaleMask(int scale, int root)
{
   const MusicTime::ScaleDef& def = MusicTime::ScaleTable(scale);
   uint32_t mask = 0;
   for (int i = 0; i < def.count; i++)
      mask |= 1u << (((def.intervals[i] + root) % 12 + 12) % 12);
   return mask;
}

float KeySnapKernel::NearestScaleNote(float midi, uint32_t mask)
{
   if ((mask & 0xFFFu) == 0)
      return midi;
   const int base = (int)std::lround(midi);
   float best = midi;
   float bestDist = 1e9f;
   for (int n = base - 6; n <= base + 6; n++)
   {
      const int pc = ((n % 12) + 12) % 12;
      if (!(mask & (1u << pc)))
         continue;
      const float d = std::fabs((float)n - midi);
      if (d < bestDist)
      {
         bestDist = d;
         best = (float)n;
      }
   }
   return best;
}

void KeySnapKernel::PrepareToPlay(double sampleRate, int /*maxBlockSize*/)
{
   mSampleRate = sampleRate;
   // Same frame length and bin width in seconds/Hz at every rate: 2048 at
   // 44.1/48 kHz, 4096 at 88.2/96, 8192 above. A fixed 2048 halved both at
   // 96 kHz, so peaks split differently and 6 kHz read 3.3 dB apart.
   const int rateFactor = sampleRate > 132000.0 ? 4 : sampleRate > 66000.0 ? 2 : 1;
   mLog2Fft = kBaseLog2Fft + (rateFactor == 4 ? 2 : rateFactor == 2 ? 1 : 0);
   mFftSize = 1 << mLog2Fft;
   mHopSize = mFftSize / 4;
   mNumBins = mFftSize / 2;
   mOlaSize = mFftSize * 2;
   mFft.Prepare(mLog2Fft);

   mWindow.resize(mFftSize);
   for (int n = 0; n < mFftSize; n++)
      mWindow[n] = 0.5f * (1.0f - cosf((float)(2.0 * M_PI * (double)n / (double)mFftSize)));

   mRe.assign(mNumBins, 0.0f);
   mIm.assign(mNumBins, 0.0f);
   mOutRe.assign(mNumBins, 0.0f);
   mOutIm.assign(mNumBins, 0.0f);
   mTime.assign(mFftSize, 0.0f);
   mMag.assign(mNumBins + 1, 0.0f);
   mPhaseA.assign(mNumBins + 1, 0.0f);
   mInstBin.assign(mNumBins + 1, 0.0f);

   for (int ch = 0; ch < kMaxChannels; ch++)
   {
      mChannels[ch].Init(mFftSize, mOlaSize);
      mChRe[ch].assign(mNumBins, 0.0f);
      mChIm[ch].assign(mNumBins, 0.0f);
   }
   mMid.Init(mFftSize, mOlaSize);
   mMapTarget.assign(mNumBins, -1);
   mMapRc.assign(mNumBins, 1.0f);
   mMapRs.assign(mNumBins, 0.0f);
}

void KeySnapKernel::Reset()
{
   for (int ch = 0; ch < kMaxChannels; ch++)
      mChannels[ch].Reset();
   mMid.Reset();
}

void KeySnapKernel::PushParams(const AudioEffectNode& node, double sampleRate)
{
   mSampleRate = sampleRate;

   int scale = (int)std::lround(node.Param("scale"));
   int root = (int)std::lround(node.Param("root"));
   if (node.Param("globalKey") > 0.5f)
   {
      scale = Transport::Instance().Scale();
      root = Transport::Instance().Key();
   }
   scale = std::clamp(scale, 0, (int)MusicTime::kNumScaleTypes - 1);
   root = ((root % 12) + 12) % 12;

   mSnap.store(std::clamp(node.Param("snap"), 0.0f, 1.0f), std::memory_order_relaxed);
   mGlideSec.store(std::clamp(node.Param("glide"), 0.0f, 1000.0f) * 0.001f, std::memory_order_relaxed);
   mMask.store(ScaleMask(scale, root), std::memory_order_relaxed);
}

void KeySnapKernel::ProcessBlock(const AudioBuffer& in, const AudioBuffer* /*sidechain*/, AudioBuffer& out)
{
   const int numChannels = std::min({ in.numChannels, out.numChannels, kMaxChannels });
   const float normScale = 1.0f / ((float)mFftSize * 1.5f);
   const int olaMask = mOlaSize - 1;
   const float* win = mWindow.data();
   float* timeBuf = mTime.data();

   if (numChannels > 0)
   {
      int pos = 0;
      while (pos < out.numFrames)
      {
         const int step = std::min(out.numFrames - pos, mFftSize - mChannels[0].fifoSamples);

         // Chunked OLA pop + bulk FIFO copy across all channels.
         for (int ch = 0; ch < numChannels; ch++)
         {
            ChannelState& st = mChannels[ch];
            float* outCh = out.channels[ch] + pos;
            float* ola = st.outputOla.data();
            const int r0 = st.olaRead;
            const int first = std::min(step, mOlaSize - r0);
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

            std::memcpy(st.inputFifo.data() + st.fifoSamples, in.channels[ch] + pos, (size_t)step * sizeof(float));
            st.fifoSamples += step;
         }
         pos += step;

         if (mChannels[0].fifoSamples < mFftSize)
            continue;

         // Every channel's spectrum, and their average (the mid).
         if (numChannels == 1)
         {
            ChannelState& st = mChannels[0];
            const float* fifo = st.inputFifo.data();
            for (int n = 0; n < mFftSize; n++)
               timeBuf[n] = fifo[n] * win[n];
            mFft.Forward(timeBuf, mLog2Fft, mChRe[0].data(), mChIm[0].data());
            float* cRe = mChRe[0].data();
            float* cIm = mChIm[0].data();
            float* midRe = mRe.data();
            float* midIm = mIm.data();
            for (int k = 0; k < mNumBins; k++)
            {
               const float r = cRe[k] * 0.5f;
               const float im = cIm[k] * 0.5f;
               cRe[k] = midRe[k] = r;
               cIm[k] = midIm[k] = im;
            }
         }
         else
         {
            const float avg = 0.5f / (float)numChannels;
            std::memset(mRe.data(), 0, (size_t)mNumBins * sizeof(float));
            std::memset(mIm.data(), 0, (size_t)mNumBins * sizeof(float));
            float* midRe = mRe.data();
            float* midIm = mIm.data();
            for (int ch = 0; ch < numChannels; ch++)
            {
               ChannelState& st = mChannels[ch];
               const float* fifo = st.inputFifo.data();
               for (int n = 0; n < mFftSize; n++)
                  timeBuf[n] = fifo[n] * win[n];
               float* cRe = mChRe[ch].data();
               float* cIm = mChIm[ch].data();
               mFft.Forward(timeBuf, mLog2Fft, cRe, cIm);
               for (int k = 0; k < mNumBins; k++)
               {
                  const float rRaw = cRe[k];
                  const float iRaw = cIm[k];
                  cRe[k] = rRaw * 0.5f;
                  cIm[k] = iRaw * 0.5f;
                  midRe[k] += rRaw * avg;
                  midIm[k] += iRaw * avg;
               }
            }
         }

         ProcessFrame(mMid); // decides the mapping on the mid

         for (int ch = 0; ch < numChannels; ch++)
         {
            ChannelState& st = mChannels[ch];
            ApplyMapping(mChRe[ch].data(), mChIm[ch].data());
            mFft.Inverse(mOutRe.data(), mOutIm.data(), mLog2Fft, timeBuf);

            // Contiguous OLA accumulate (at most 2 spans).
            float* ola = st.outputOla.data();
            const int w0 = st.olaRead;
            const int first = std::min(mFftSize, mOlaSize - w0);
            const int rem = mFftSize - first;
            for (int n = 0; n < first; n++)
               ola[w0 + n] += timeBuf[n] * win[n] * normScale;
            for (int n = 0; n < rem; n++)
               ola[n] += timeBuf[first + n] * win[first + n] * normScale;

            std::memmove(st.inputFifo.data(), st.inputFifo.data() + mHopSize, (size_t)(mFftSize - mHopSize) * sizeof(float));
            st.fifoSamples = mFftSize - mHopSize;
         }
      }
   }

   for (int ch = numChannels; ch < out.numChannels; ch++)
      std::memset(out.channels[ch], 0, (size_t)out.numFrames * sizeof(float));
}

void KeySnapKernel::ApplyMapping(const float* re, const float* im)
{
   float* outRe = mOutRe.data();
   float* outIm = mOutIm.data();
   // DC and Nyquist pass through untouched.
   outRe[0] = re[0];
   outIm[0] = im[0];
   if (mMapPassthrough)
   {
      std::memcpy(outRe + 1, re + 1, (size_t)(mNumBins - 1) * sizeof(float));
      std::memcpy(outIm + 1, im + 1, (size_t)(mNumBins - 1) * sizeof(float));
      return;
   }
   std::memset(outRe + 1, 0, (size_t)(mNumBins - 1) * sizeof(float));
   std::memset(outIm + 1, 0, (size_t)(mNumBins - 1) * sizeof(float));
   const int* target = mMapTarget.data();
   const float* rc = mMapRc.data();
   const float* rs = mMapRs.data();
   for (int k = 1; k < mNumBins; k++)
   {
      const int kt = target[k];
      if (kt < 1)
         continue;
      const float r = re[k], i = im[k];
      outRe[kt] += r * rc[k] - i * rs[k];
      outIm[kt] += r * rs[k] + i * rc[k];
   }
}

// Analyse mRe/mIm (the mid), correct every peak, and record the result as a
// per-source-bin mapping (mMapTarget/mMapRc/mMapRs) for ApplyMapping.
void KeySnapKernel::ProcessFrame(ChannelState& st)
{
   const float snap = mSnap.load(std::memory_order_relaxed);
   const float glideSec = mGlideSec.load(std::memory_order_relaxed);
   const uint32_t mask = mMask.load(std::memory_order_relaxed);
   const float sr = (float)mSampleRate;
   const float hopPhaseAdv = kTwoPi * (float)mHopSize / (float)mFftSize;
   const float invHopPhaseAdv = 1.0f / hopPhaseAdv;
   const float hzPerBin = sr / (float)mFftSize;
   const float glideA = glideSec <= 0.0f ? 1.0f : 1.0f - expf(-(float)mHopSize / (sr * glideSec));

   // 1. Magnitude, phase and instantaneous frequency (in bins) per bin (4-wide SIMD polar).
   const float* reIn = mRe.data();
   const float* imIn = mIm.data();
   float* magArr = mMag.data();
   float* phaseArr = mPhaseA.data();
   float* instArr = mInstBin.data();
   float* phasePrev = st.phasePrev.data();

   using VoiceSimd::F4;
   int k = 1;
   for (; k + 3 < mNumBins; k += 4)
   {
      const F4 vre = F4::Load(reIn + k);
      const F4 vim = F4::Load(imIn + k);
      SqrtF4(vre * vre + vim * vim).Store(magArr + k);
      Atan2F4(vim, vre).Store(phaseArr + k);
   }
   for (; k < mNumBins; k++)
   {
      const float re = reIn[k], im = imIn[k];
      magArr[k] = sqrtf(re * re + im * im);
      phaseArr[k] = atan2f(im, re);
   }

   float maxMag = 0.0f;
   for (int j = 1; j < mNumBins; j++)
   {
      const float mag = magArr[j];
      const float phase = phaseArr[j];
      const float dev = WrapPi(phase - phasePrev[j] - (float)j * hopPhaseAdv);
      phasePrev[j] = phase;
      instArr[j] = (float)j + dev * invHopPhaseAdv;
      if (mag > maxMag) maxMag = mag;
   }

   std::fill(mMapTarget.begin(), mMapTarget.end(), -1);
   mMapPassthrough = false;

   // 2. Peaks.
   int peaks[kMaxPeaks];
   int numPeaks = 0;
   const float thresh = std::max(maxMag * kPeakRelFloor, kPeakAbsFloor);
   for (int j = 2; j < mNumBins - 2 && numPeaks < kMaxPeaks; j++)
   {
      const float m = magArr[j];
      if (m > thresh && m > magArr[j - 1] && m >= magArr[j + 1] && m > magArr[j - 2] && m >= magArr[j + 2])
         peaks[numPeaks++] = j;
   }

   std::memset(st.hasSynthNext.data(), 0, st.hasSynthNext.size());

   if (numPeaks == 0)
   {
      mMapPassthrough = true;
      st.hasSynth.swap(st.hasSynthNext);
      return;
   }

   // 3. Per peak: region, target, shift, phase (cache inter-peak valley once).
   int prevValley = 1;
   for (int pi = 0; pi < numPeaks; pi++)
   {
      const int p = peaks[pi];
      int lo = (pi > 0) ? prevValley : 1;
      int hi = mNumBins - 1;
      if (pi + 1 < numPeaks)
      {
         int v = p;
         const int pNext = peaks[pi + 1];
         float vMag = magArr[v];
         for (int j = p + 1; j <= pNext; j++)
         {
            if (magArr[j] < vMag)
            {
               vMag = magArr[j];
               v = j;
            }
         }
         hi = v;
         prevValley = v;
      }
      if (lo > p) lo = p;
      if (hi < p) hi = p;

      // Target offset in semitones.
      const float inst = instArr[p];
      const float hz = inst * hzPerBin;
      float targetSt = 0.0f;
      if (hz >= kMinHz && hz <= kMaxHz)
      {
         const float midi = 69.0f + 12.0f * log2f(hz / 440.0f);
         targetSt = (KeySnapKernel::NearestScaleNote(midi, mask) - midi) * snap;
      }

      // Glide: continue from last frame's offset at (or next to) this bin.
      float prevSt = targetSt;
      bool hadPrev = false;
      for (int d = 0; d <= 1 && !hadPrev; d++)
      {
         for (int s = -d; s <= d; s += (d == 0 ? 1 : 2))
         {
            const int b = p + s;
            if (b >= 1 && b < mNumBins && st.hasSynth[b])
            {
               prevSt = st.glideSt[b];
               hadPrev = true;
               break;
            }
         }
      }
      const float smoothSt = prevSt + glideA * (targetSt - prevSt);
      const float ratio = exp2f(smoothSt / 12.0f);

      const int pTarget = std::clamp((int)std::lround(inst * ratio), 1, mNumBins - 1);
      const int shift = pTarget - p;

      // Synthesis phase of the shifted peak: advance last frame's phase there
      // by hop * shifted frequency; with no history, start from analysis phase.
      float prevPhase = mPhaseA[p];
      bool havePhase = false;
      for (int d = 0; d <= 1 && !havePhase; d++)
      {
         for (int s = -d; s <= d; s += (d == 0 ? 1 : 2))
         {
            const int b = pTarget + s;
            if (b >= 1 && b < mNumBins && st.hasSynth[b])
            {
               prevPhase = st.synthPhase[b];
               havePhase = true;
               break;
            }
         }
      }
      const float newPhase = havePhase ? WrapPi(prevPhase + hopPhaseAdv * inst * ratio) : mPhaseA[p];

      // Identity phase locking: rotate every bin of the region by the same
      // angle and move it by `shift` bins.
      const float theta = newPhase - mPhaseA[p];
      const float rc = cosf(theta);
      const float rs = sinf(theta);
      for (int k = lo; k <= hi; k++)
      {
         const int kt = k + shift;
         if (kt < 1 || kt >= mNumBins)
            continue;
         // Last region to claim a shared valley bin wins - as before, where
         // the bin was summed into both; this keeps it counted once.
         mMapTarget[k] = kt;
         mMapRc[k] = rc;
         mMapRs[k] = rs;
      }

      st.synthPhaseNext[pTarget] = newPhase;
      st.glideStNext[pTarget] = smoothSt;
      st.hasSynthNext[pTarget] = 1;
   }

   st.synthPhase.swap(st.synthPhaseNext);
   st.glideSt.swap(st.glideStNext);
   st.hasSynth.swap(st.hasSynthNext);
}
