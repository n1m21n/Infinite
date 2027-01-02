#include "SpectralFieldEngine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "SimdF4.h"
#include "audio/DspMath.h"
#include "core/field/SampleRuntime.h"

namespace
{
   constexpr double kTwoPiD = 6.28318530717958647692;
   constexpr float kTwoPi = 6.28318530717958647692f;
   constexpr float kInvTwoPi = 0.15915494309189533577f;
   constexpr float kPi = 3.14159265358979323846f;
   constexpr float kHalfPi = 1.57079632679489661923f;
   constexpr int kStride = Field::kSpectralMaxStateCells;
   constexpr float kMagCeiling = 1000.0f; // +60 dB over a full-scale sine

   inline float WrapPi(float x)
   {
      x -= kTwoPi * std::nearbyintf(x * kInvTwoPi);
      if (x > kPi) x -= kTwoPi;
      else if (x <= -kPi) x += kTwoPi;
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

   inline VoiceSimd::F4 RoundF4(VoiceSimd::F4 x)
   {
#if defined(INFINITE_F4_NEON)
      return VoiceSimd::F4(vrndnq_f32(x.v));
#else
      alignas(16) float t[4];
      x.Store(t);
      for (int i = 0; i < 4; i++) t[i] = std::nearbyintf(t[i]);
      return VoiceSimd::F4::Load(t);
#endif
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

   inline void SinCosF4(VoiceSimd::F4 x, VoiceSimd::F4& outSin, VoiceSimd::F4& outCos)
   {
      using VoiceSimd::F4;
      // Range-reduce arbitrary finite angle to [-pi, pi].
      const F4 xr = x - F4(kTwoPi) * RoundF4(x * F4(kInvTwoPi));
      const F4 ax = Abs(xr);
      outCos = SinHalfPiF4(F4(kHalfPi) - ax);
      const F4 signedPi = SelectLess(xr, F4(0.0f), F4(-kPi), F4(kPi));
      const F4 xs = SelectLess(F4(kHalfPi), ax, signedPi - xr, xr);
      outSin = SinHalfPiF4(xs);
   }

   inline bool Finite(float v) { return v == v && v < 3.0e38f && v > -3.0e38f; }
}

void SpectralFieldEngine::Prepare(double sampleRate)
{
   mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
   mFft.Prepare(kMaxLog2);
   mWindow.assign(kMaxSize, 0.0f);
   mTime.assign(kMaxSize, 0.0f);
   mRe.assign(kMaxSize / 2, 0.0f);
   mIm.assign(kMaxSize / 2, 0.0f);
   for (Channel& c : mCh)
   {
      c.fifo.assign(kMaxSize, 0.0f);
      c.bfifo.assign(kMaxSize, 0.0f);
      c.ola.assign(kOlaSize, 0.0f);
      for (std::vector<float>* v : { &c.mag, &c.phase, &c.freq, &c.prevPhase, &c.bmag, &c.bphase, &c.bfreq,
                                     &c.bprevPhase, &c.outMag, &c.outPhase, &c.outFreq })
         v->assign(kMaxBins, 0.0f);
      c.synthPhase.assign(kMaxBins, 0.0);
      c.moved.assign(kMaxBins, 0);
      c.stateA.assign((size_t)kMaxBins * kStride, 0.0f);
      c.stateB.assign((size_t)kMaxBins * kStride, 0.0f);
      c.statePrev = c.stateA.data();
      c.stateNext = c.stateB.data();
   }
   mPeaks.assign(kMaxBins, 0);
   const int log2 = mLog2;
   mLog2 = -1; // force the size setup
   SetSizeLog2(log2);
}

void SpectralFieldEngine::SetSizeLog2(int log2Size)
{
   log2Size = std::clamp(log2Size, kMinLog2, kMaxLog2);
   if (log2Size == mLog2)
      return;
   mLog2 = log2Size;
   mSize = 1 << log2Size;
   mHop = mSize / 4;
   mBins = mSize / 2 + 1;
   for (int n = 0; n < mSize; n++)
      mWindow[(size_t)n] = 0.5f * (1.0f - cosf((float)(kTwoPiD * (double)n / (double)mSize)));

   const double binhz = mSampleRate / (double)mSize;
   const double fLo = 20.0, fHi = mSampleRate * 0.5;
   for (int b = 0; b < kBands; b++)
   {
      const double f0 = fLo * std::pow(fHi / fLo, (double)b / kBands);
      const double f1 = fLo * std::pow(fHi / fLo, (double)(b + 1) / kBands);
      int lo = (int)std::floor(f0 / binhz);
      int hi = (int)std::ceil(f1 / binhz) - 1;
      lo = std::clamp(lo, 0, mBins - 1);
      hi = std::clamp(std::max(hi, lo), 0, mBins - 1);
      mBandLo[b] = lo;
      mBandHi[b] = hi;
   }
   Reset();
}

void SpectralFieldEngine::Reset()
{
   for (Channel& c : mCh)
   {
      if (c.fifo.empty())
         continue; // not prepared
      std::fill(c.fifo.begin(), c.fifo.end(), 0.0f);
      std::fill(c.bfifo.begin(), c.bfifo.end(), 0.0f);
      std::fill(c.ola.begin(), c.ola.end(), 0.0f);
      std::fill(c.prevPhase.begin(), c.prevPhase.end(), 0.0f);
      std::fill(c.bprevPhase.begin(), c.bprevPhase.end(), 0.0f);
      std::fill(c.bmag.begin(), c.bmag.end(), 0.0f);
      std::fill(c.bphase.begin(), c.bphase.end(), 0.0f);
      std::fill(c.bfreq.begin(), c.bfreq.end(), 0.0f);
      std::fill(c.synthPhase.begin(), c.synthPhase.end(), 0.0);
      c.stateValid = false;
      c.lastProg = nullptr;
      c.firstFrame = true;
      // Start one hop short of a full frame: the first frame lands after one
      // hop and the latency is still exactly Size (x0 sits at Size - hop).
      c.fifoCount = mSize - mHop;
      c.olaRead = 0;
   }
   std::fill(mBandsIn, mBandsIn + kBands, 0.0f);
   std::fill(mBandsOut, mBandsOut + kBands, 0.0f);
}

float SpectralFieldEngine::Process(int ch, float x, float b, const Field::SampleProgram* prog, const float* params)
{
   Channel& c = mCh[ch];
   constexpr int olaMask = kOlaSize - 1;
   const float y = DspMath::FlushDenormal(c.ola[(size_t)c.olaRead]);
   c.ola[(size_t)c.olaRead] = 0.0f;
   c.olaRead = (c.olaRead + 1) & olaMask;

   c.fifo[(size_t)c.fifoCount] = x;
   c.bfifo[(size_t)c.fifoCount] = b;
   c.fifoCount++;
   if (c.fifoCount >= mSize)
   {
      Frame(c, ch, prog, params);
      const size_t keep = (size_t)(mSize - mHop) * sizeof(float);
      std::memmove(c.fifo.data(), c.fifo.data() + mHop, keep);
      std::memmove(c.bfifo.data(), c.bfifo.data() + mHop, keep);
      c.fifoCount = mSize - mHop;
   }
   return y;
}

void SpectralFieldEngine::Analyse(const float* fifo, float* mag, float* phase, float* freq, float* prevPhase, bool first)
{
   const int n2 = mSize / 2;
   const float* win = mWindow.data();
   float* timeBuf = mTime.data();
   for (int n = 0; n < n2; n++)
      timeBuf[n + n2] = fifo[n] * win[n];
   for (int n = 0; n < n2; n++)
      timeBuf[n] = fifo[n + n2] * win[n + n2];
   mFft.Forward(timeBuf, mLog2, mRe.data(), mIm.data());

   // PortableFft's bins are x2 the DFT; a Hann-windowed sine of amplitude A
   // peaks at A * Size / 4 in the DFT. One factor maps both to mag = A.
   const float magScale = 0.5f * 4.0f / (float)mSize;
   const float hopAdv = kTwoPi * (float)mHop / (float)mSize;
   const float invHopAdv = 1.0f / hopAdv;
   const float binhz = (float)(mSampleRate / (double)mSize);

   const float* reIn = mRe.data();
   const float* imIn = mIm.data();

   // DC (k = 0) and Nyquist (k = n2, packed in imIn[0])
   {
      const float ph0 = atan2f(0.0f, reIn[0]);
      mag[0] = std::fabs(reIn[0]) * magScale;
      phase[0] = ph0;
      freq[0] = first ? 0.0f : (WrapPi(ph0 - prevPhase[0]) * invHopAdv) * binhz;
      prevPhase[0] = ph0;

      const float phN = atan2f(0.0f, imIn[0]);
      mag[n2] = std::fabs(imIn[0]) * magScale;
      phase[n2] = phN;
      freq[n2] = first ? (float)n2 * binhz : ((float)n2 + WrapPi(phN - prevPhase[n2] - (float)n2 * hopAdv) * invHopAdv) * binhz;
      prevPhase[n2] = phN;
   }

   // Complex bins 1 .. n2 - 1: 4-wide SIMD polar conversion.
   using VoiceSimd::F4;
   const F4 vMagScale(magScale);
   int k = 1;
   for (; k + 3 < n2; k += 4)
   {
      const F4 vre = F4::Load(reIn + k);
      const F4 vim = F4::Load(imIn + k);
      (SqrtF4(vre * vre + vim * vim) * vMagScale).Store(mag + k);
      Atan2F4(vim, vre).Store(phase + k);
   }
   for (; k < n2; k++)
   {
      const float re = reIn[k], im = imIn[k];
      mag[k] = sqrtf(re * re + im * im) * magScale;
      phase[k] = atan2f(im, re);
   }

   if (first)
   {
      for (int j = 1; j < n2; j++)
      {
         prevPhase[j] = phase[j];
         freq[j] = (float)j * binhz;
      }
   }
   else
   {
      for (int j = 1; j < n2; j++)
      {
         const float ph = phase[j];
         const float dev = WrapPi(ph - prevPhase[j] - (float)j * hopAdv);
         prevPhase[j] = ph;
         freq[j] = ((float)j + dev * invHopAdv) * binhz;
      }
   }
}

void SpectralFieldEngine::SyncState(Channel& c, const Field::SampleProgram* prog)
{
   if (c.stateValid && prog == c.lastProg && !c.swapPending)
      return;
   const int cells = (int)prog->state.size();
   const bool canTransplant = c.stateValid;
   for (int k = 0; k < mBins; k++)
   {
      const float* src = c.statePrev + (size_t)k * kStride;
      float* dst = c.stateNext + (size_t)k * kStride;
      for (int i = 0; i < cells; i++)
      {
         const Field::SampleStateInit& cell = prog->state[(size_t)i];
         const int from = cell.transplantFromIndex;
         dst[i] = (canTransplant && from >= 0 && from < kStride) ? src[from] : cell.initialValue;
      }
   }
   std::swap(c.statePrev, c.stateNext);
   c.lastProg = prog;
   c.stateValid = true;
   c.swapPending = false;
}

void SpectralFieldEngine::Frame(Channel& c, int ch, const Field::SampleProgram* prog, const float* params)
{
   const bool first = c.firstFrame;
   c.firstFrame = false;
   Analyse(c.fifo.data(), c.mag.data(), c.phase.data(), c.freq.data(), c.prevPhase.data(), first);

   const bool run = prog != nullptr && prog->valid && prog->spectral;
   if (run && prog->hasSpectralInput)
      Analyse(c.bfifo.data(), c.bmag.data(), c.bphase.data(), c.bfreq.data(), c.bprevPhase.data(), first);

   const float binhz = (float)(mSampleRate / (double)mSize);
   bool raw = false;
   if (run)
   {
      SyncState(c, prog);
      Field::SpectralBinInput sp;
      sp.mag = c.mag.data();
      sp.phase = c.phase.data();
      sp.freq = c.freq.data();
      sp.bmag = c.bmag.data();
      sp.bphase = c.bphase.data();
      sp.bfreq = c.bfreq.data();
      sp.statePrevBank = c.statePrev;
      sp.stateStride = kStride;
      sp.bins = mBins;
      sp.binhz = binhz;
      sp.hop = (float)mHop;

      Field::SampleRuntimeInput in;
      in.sr = (float)mSampleRate;
      in.rng = &c.rng;
      in.paramVals = params;
      in.spec = &sp;
      float regs[Field::kSampleMaxRegs];
      const int magR = prog->magOutReg, phR = prog->phaseOutReg, frR = prog->freqOutReg;
      for (int k = 0; k < mBins; k++)
      {
         in.bin = k;
         in.stateCur = c.statePrev + (size_t)k * kStride;
         in.stateNext = c.stateNext + (size_t)k * kStride;
         Field::RunSampleProgram(*prog, in, regs);
         c.outMag[k] = regs[magR];
         c.outPhase[k] = regs[phR];
         c.outFreq[k] = regs[frR];
      }
      std::swap(c.statePrev, c.stateNext);
      raw = prog->writesPhase;
   }
   else
   {
      std::memcpy(c.outMag.data(), c.mag.data(), (size_t)mBins * sizeof(float));
      std::memcpy(c.outPhase.data(), c.phase.data(), (size_t)mBins * sizeof(float));
      std::memcpy(c.outFreq.data(), c.freq.data(), (size_t)mBins * sizeof(float));
   }

   // Sanitize: non-finite -> 0; a negative mag is the same bin turned by pi.
   for (int k = 0; k < mBins; k++)
   {
      float m = c.outMag[k];
      float ph = c.outPhase[k];
      if (!Finite(m)) m = 0.0f;
      if (!Finite(ph)) ph = 0.0f;
      if (!Finite(c.outFreq[k])) c.outFreq[k] = c.freq[k];
      if (m < 0.0f) { m = -m; ph += kPi; c.moved[k] = 2; } else c.moved[k] = 0;
      c.outMag[k] = std::min(m, kMagCeiling);
      c.outPhase[k] = ph;
   }

   if (!raw)
   {
      // Vocoder: untouched bins keep the analysis phase (exact); moved bins
      // advance from last frame's synthesis phase at their new frequency.
      const double adv = kTwoPiD * (double)mHop / mSampleRate;
      for (int k = 0; k < mBins; k++)
      {
         const float flip = (c.moved[k] == 2) ? kPi : 0.0f;
         if (c.outFreq[k] == c.freq[k])
         {
            c.moved[k] = 0;
            c.outPhase[k] = c.phase[k] + flip;
         }
         else
         {
            c.moved[k] = 1;
            double ph = c.synthPhase[k] + adv * (double)c.outFreq[k];
            ph -= kTwoPiD * std::floor(ph / kTwoPiD);
            c.outPhase[k] = (float)ph + flip;
         }
      }
      // Advance synthesis phase for moved bins before peak locking so each bin
      // keeps an uncorrupted phase accumulator across frames.
      for (int k = 0; k < mBins; k++)
         c.synthPhase[k] = (double)c.outPhase[k];

      // Coherent tonal identity phase locking (Laroche & Dolson 1999):
      // Under zero-phase Hann framing, a stationary sinusoid's main lobe spans
      // at most +-2 bins around its peak and shares the peak's instantaneous
      // frequency. Restricting locking to coherent main-lobe bins preserves
      // tonal phase coherence without flattening the linear phase ramp
      // (group delay) of broadband percussive transients.
      int k = mPhaseLocking ? 0 : mBins;
      const float coherentTolHz = 0.75f * binhz;
      while (k < mBins)
      {
         if (c.moved[k] != 1) { k++; continue; }
         const int s = k;
         while (k < mBins && c.moved[k] == 1) k++;
         const int e = k - 1;
         int np = 0;
         for (int j = s; j <= e; j++)
         {
            const float m = c.outMag[j];
            const bool left = (j == s) || m > c.outMag[j - 1];
            const bool right = (j == e) || m >= c.outMag[j + 1];
            if (left && right && m > 0.0f)
               mPeaks[(size_t)np++] = j;
         }
         if (np == 0)
            continue;
         int lo = s;
         for (int pi = 0; pi < np; pi++)
         {
            const int p = mPeaks[(size_t)pi];
            int hi = e;
            if (pi + 1 < np)
            {
               hi = p;
               for (int j = p; j <= mPeaks[(size_t)pi + 1]; j++)
                  if (c.outMag[j] < c.outMag[hi]) hi = j;
               if (hi == mPeaks[(size_t)pi + 1]) hi--;
            }
            const float php = c.outPhase[p];
            const float fp = c.outFreq[p];
            const int jLo = std::max(lo, p - 2);
            const int jHi = std::min(hi, p + 2);
            for (int j = jLo; j <= jHi; j++)
               if (std::fabs(c.outFreq[j] - fp) <= coherentTolHz)
                  c.outPhase[j] = php;
            lo = hi + 1;
         }
      }
   }
   else
   {
      for (int k = 0; k < mBins; k++)
         c.synthPhase[k] = (double)c.outPhase[k];
   }

   // Rebuild the packed spectrum at DFT scale, inverse, window, overlap-add.
   const int n2 = mSize / 2;
   const float synthScale = (float)mSize / 4.0f;
   const float* outMag = c.outMag.data();
   const float* outPhase = c.outPhase.data();
   float* reOut = mRe.data();
   float* imOut = mIm.data();

   using VoiceSimd::F4;
   const F4 vSynthScale(synthScale);
   int ks = 1;
   for (; ks + 3 < n2; ks += 4)
   {
      F4 vs, vc;
      SinCosF4(F4::Load(outPhase + ks), vs, vc);
      const F4 vm = F4::Load(outMag + ks) * vSynthScale;
      (vm * vc).Store(reOut + ks);
      (vm * vs).Store(imOut + ks);
   }
   for (; ks < n2; ks++)
   {
      const float m = outMag[ks] * synthScale;
      reOut[ks] = m * cosf(outPhase[ks]);
      imOut[ks] = m * sinf(outPhase[ks]);
   }
   reOut[0] = outMag[0] * synthScale * cosf(outPhase[0]);
   imOut[0] = outMag[n2] * synthScale * cosf(outPhase[n2]);
   float* timeBuf = mTime.data();
   mFft.Inverse(reOut, imOut, mLog2, timeBuf);

   constexpr int olaMask = kOlaSize - 1;
   const float normScale = 1.0f / ((float)mSize * 1.5f);
   const float* win = mWindow.data();
   float* ola = c.ola.data();
   auto addSpan = [&](int dstStart, const float* src, const float* w, int count) {
      const int firstSpan = std::min(count, kOlaSize - dstStart);
      float* d0 = ola + dstStart;
      for (int i = 0; i < firstSpan; i++)
         d0[i] += src[i] * w[i] * normScale;
      const int rem = count - firstSpan;
      for (int i = 0; i < rem; i++)
         ola[i] += src[firstSpan + i] * w[firstSpan + i] * normScale;
   };
   addSpan(c.olaRead, timeBuf + n2, win, n2);
   addSpan((c.olaRead + n2) & olaMask, timeBuf, win + n2, n2);

   if (ch == 0)
      UpdateBands(c);
}

void SpectralFieldEngine::UpdateBands(const Channel& c)
{
   for (int b = 0; b < kBands; b++)
   {
      float mi = 0.0f, mo = 0.0f;
      for (int k = mBandLo[b]; k <= mBandHi[b]; k++)
      {
         mi = std::max(mi, c.mag[k]);
         mo = std::max(mo, c.outMag[k]);
      }
      mBandsIn[b] = mi;
      mBandsOut[b] = mo;
   }
   mFrames++;
}
