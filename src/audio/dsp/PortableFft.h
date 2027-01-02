#pragma once

#include <cmath>
#include <cstring>
#include <vector>

#include "audio/dsp/SimdF4.h"

// Portable stand-in for the subset of vDSP's real FFT API the two nodes that
// use it depend on (AudioFilePlayerAudioNode in AnalyzeNodes.cpp and
// AudioPaulStretchNode in PaulStretchNode.cpp). Iterative radix-2 complex
// FFT with a real-signal wrapper.
//
// Deliberately mirrors vDSP_fft_zrip's conventions so the calling code keeps
// its existing de-interleaving (*0.5) and normalization factors unchanged:
//
//   Forward:  N real samples -> N/2-bin split spectrum, scaled x2 versus the
//             mathematical DFT. Bin 0 holds 2*Re(X_0) (DC), bin index 0 of
//             the IMAG array holds 2*Re(X_N/2) (Nyquist) - same packing zrip
//             uses.
//
//   Inverse:  matches vDSP_fft_zrip's FFT_INVERSE exactly, which is what the
//             shared (unfenced) normalisation in PaulStretchNode assumes -
//             it applies normScale = 1/(N*1.5) to whichever backend ran, so
//             the two must agree bit-for-bit in scaling, not just in shape.
//             vDSP's inverse is UNNORMALISED: on a standard-DFT-scaled
//             packed spectrum (PaulStretch's paths all halve Forward's x2
//             before reconstructing) it yields N*x, not x. So there is no
//             1/N here on purpose. Forward-then-inverse round-trips to N*x.
//
// Tables are prepared once for a maximum size (main thread, construction);
// runs at smaller power-of-two sizes reuse them via stride indexing, which
// is what PaulStretch needs when its window size changes at runtime.

namespace PortableFft
{
   class RealFft
   {
   public:
      RealFft() = default;
      ~RealFft() = default;
      RealFft(const RealFft&) = delete;
      RealFft& operator=(const RealFft&) = delete;

      bool Prepare(int maxLog2Size)
      {
         if (maxLog2Size < 2 || maxLog2Size > 20)
            return false;
         mMaxLog2 = maxLog2Size;
         const int maxN = 1 << mMaxLog2;
         const int maxM = maxN >> 1;

         // Bit-reversal table for the half-size complex core (smaller sizes
         // shift right to use the high bits via left-shift indexing).
         mRev.resize(maxM);
         const int bits = mMaxLog2 - 1;
         for (int i = 0; i < maxM; i++)
         {
            unsigned r = 0;
            for (int b = 0; b < bits; b++)
               if (i & (1 << b))
                  r |= 1u << (bits - 1 - b);
            mRev[i] = (int)r;
         }

         // Twiddle factors exp(-i * 2*pi*k / maxN) for k in [0, maxN/2).
         // Stride 1 serves the real split/join pass.
         mCos.resize(maxM);
         mSin.resize(maxM);
         for (int i = 0; i < maxM; i++)
         {
            const double a = -2.0 * 3.14159265358979323846 * (double)i / (double)maxN;
            mCos[i] = (float)std::cos(a);
            mSin[i] = (float)std::sin(a);
         }

         // Contiguous per-stage twiddles for RunCore stages size = 8, 16, ..., maxM.
         // Stage `size` (half = size/2) occupies [half - 4, size - 4) so any
         // log2N <= maxLog2Size reads contiguous 4-wide SIMD twiddles with zero
         // strided gathers.
         if (maxM >= 8)
         {
            mStageCos.resize((size_t)(maxM - 4));
            mStageSinFwd.resize((size_t)(maxM - 4));
            mStageSinInv.resize((size_t)(maxM - 4));
            for (int size = 8; size <= maxM; size <<= 1)
            {
               const int half = size >> 1;
               const int off = half - 4;
               const int step = (maxM << 1) / size;
               for (int j = 0; j < half; j++)
               {
                  const int tw = j * step;
                  mStageCos[(size_t)(off + j)] = mCos[(size_t)tw];
                  mStageSinFwd[(size_t)(off + j)] = mSin[(size_t)tw];
                  mStageSinInv[(size_t)(off + j)] = -mSin[(size_t)tw];
               }
            }
         }
         else
         {
            mStageCos.clear();
            mStageSinFwd.clear();
            mStageSinInv.clear();
         }

         mRe.resize(maxM);
         mIm.resize(maxM);
         mStageRe.resize(maxM);
         mStageIm.resize(maxM);
         return true;
      }

      int MaxSize() const { return 1 << mMaxLog2; }

      // `samples` has N real values; outReal/outImag have N/2 each and receive
      // the x2-scaled split spectrum (see class comment).
      void Forward(const float* samples, int log2N, float* outReal, float* outImag)
      {
         const int log2M = log2N - 1;
         const int m = 1 << log2M;
         const int revShift = (mMaxLog2 - 1) - log2M;
         const int splitStep = 1 << (mMaxLog2 - log2N);

         // Pack N real samples as M complex pairs in bit-reversed order.
         for (int i = 0; i < m; i++)
         {
            const int r = mRev[i << revShift] << 1;
            mRe[i] = samples[r];
            mIm[i] = samples[r + 1];
         }

         RunCore<false>(m, revShift);

         // Split the M-point complex DFT Z[k] into the x2-scaled real DFT X[k].
         const float z0r = mRe[0], z0i = mIm[0];
         outReal[0] = (z0r + z0i) * 2.0f; // 2 * DC
         outImag[0] = (z0r - z0i) * 2.0f; // 2 * Nyquist
         for (int k = 1; k < m; k++)
         {
            const int j = m - k;
            const int tw = k * splitStep;
            const float wr = mCos[tw];
            const float wi = mSin[tw];
            const float ar = mRe[k], ai = mIm[k];
            const float br = mRe[j], bi = -mIm[j];
            const float er = ar + br, ei = ai + bi;
            const float dr = ai - bi, di = br - ar; // -i * (a - b)
            outReal[k] = er + (wr * dr - wi * di);
            outImag[k] = ei + (wr * di + wi * dr);
         }
      }

      // `inReal`/`inImag` hold the packed x2 spectrum (same layout Forward
      // writes); outSamples receives N time-domain values.
      void Inverse(const float* inReal, const float* inImag, int log2N, float* outSamples)
      {
         const int log2M = log2N - 1;
         const int m = 1 << log2M;
         const int revShift = (mMaxLog2 - 1) - log2M;
         const int splitStep = 1 << (mMaxLog2 - log2N);

         // Un-split directly into the M-point complex staging buffer (exact
         // algebraic inverse of Forward's split, preserving unnormalised N*x).
         mStageRe[0] = inReal[0] + inImag[0];
         mStageIm[0] = inReal[0] - inImag[0];
         for (int k = 1; k < m; k++)
         {
            const int j = m - k;
            const int tw = k * splitStep;
            const float wr = mCos[tw];
            const float wi = mSin[tw];
            const float xr = inReal[k], xi = inImag[k];
            const float yr = inReal[j], yi = inImag[j];
            const float er = xr + yr, ei = xi - yi;
            const float dr = xr - yr, di = xi + yi;
            // O = i * conj(W) * D
            const float tr = dr * wr + di * wi;
            const float ti = di * wr - dr * wi;
            mStageRe[k] = er - ti;
            mStageIm[k] = ei + tr;
         }

         for (int i = 0; i < m; i++)
         {
            const int r = mRev[i << revShift];
            mRe[i] = mStageRe[r];
            mIm[i] = mStageIm[r];
         }

         RunCore<true>(m, revShift);

         for (int i = 0; i < m; i++)
         {
            outSamples[2 * i] = mRe[i];
            outSamples[2 * i + 1] = mIm[i];
         }
      }

   private:
      // In-place radix-2 DIT complex FFT of length `m` on mRe/mIm.
      // Stages 2 and 4 are fused into a single radix-4 pass with zero twiddle
      // multiplies; stages >= 8 run 4-wide NEON/SSE2 SIMD butterflies over
      // contiguous per-stage twiddle tables.
      template <bool Inverse>
      void RunCore(int m, int /*revShift*/)
      {
         float* re = mRe.data();
         float* im = mIm.data();

         if (m < 2)
            return;

         if (m == 2)
         {
            const float ar = re[0], ai = im[0];
            const float br = re[1], bi = im[1];
            re[0] = ar + br; im[0] = ai + bi;
            re[1] = ar - br; im[1] = ai - bi;
            return;
         }

         // Fused Stage 1 (size=2) + Stage 2 (size=4) radix-4 pass.
         for (int start = 0; start < m; start += 4)
         {
            const float x0r = re[start],     x0i = im[start];
            const float x1r = re[start + 1], x1i = im[start + 1];
            const float x2r = re[start + 2], x2i = im[start + 2];
            const float x3r = re[start + 3], x3i = im[start + 3];

            const float a0r = x0r + x1r, a0i = x0i + x1i;
            const float a1r = x0r - x1r, a1i = x0i - x1i;
            const float b0r = x2r + x3r, b0i = x2i + x3i;
            const float b1r = x2r - x3r, b1i = x2i - x3i;

            re[start]     = a0r + b0r;
            im[start]     = a0i + b0i;
            re[start + 2] = a0r - b0r;
            im[start + 2] = a0i - b0i;

            // (b1r + i b1i) * (Inverse ? +i : -i)
            const float tr = Inverse ? -b1i : b1i;
            const float ti = Inverse ? b1r : -b1r;
            re[start + 1] = a1r + tr;
            im[start + 1] = a1i + ti;
            re[start + 3] = a1r - tr;
            im[start + 3] = a1i - ti;
         }

         if (m < 8)
            return;

         using VoiceSimd::F4;
         const float* stageCos = mStageCos.data();
         const float* stageSin = Inverse ? mStageSinInv.data() : mStageSinFwd.data();

         // Stage 3 (size = 8, half = 4): keep the 4 twiddles in registers.
         {
            const F4 wr = F4::Load(stageCos);
            const F4 wi = F4::Load(stageSin);
            for (int start = 0; start < m; start += 8)
            {
               const F4 ar = F4::Load(re + start);
               const F4 ai = F4::Load(im + start);
               const F4 br = F4::Load(re + start + 4);
               const F4 bi = F4::Load(im + start + 4);
               const F4 tr = br * wr - bi * wi;
               const F4 ti = br * wi + bi * wr;
               (ar + tr).Store(re + start);
               (ai + ti).Store(im + start);
               (ar - tr).Store(re + start + 4);
               (ai - ti).Store(im + start + 4);
            }
         }

         // Stages size = 16 .. m: 4-wide SIMD butterflies over contiguous twiddles.
         for (int size = 16; size <= m; size <<= 1)
         {
            const int half = size >> 1;
            const float* wCos = stageCos + (half - 4);
            const float* wSin = stageSin + (half - 4);
            for (int start = 0; start < m; start += size)
            {
               float* reA = re + start;
               float* imA = im + start;
               float* reB = reA + half;
               float* imB = imA + half;
               for (int j = 0; j < half; j += 4)
               {
                  const F4 wr = F4::Load(wCos + j);
                  const F4 wi = F4::Load(wSin + j);
                  const F4 ar = F4::Load(reA + j);
                  const F4 ai = F4::Load(imA + j);
                  const F4 br = F4::Load(reB + j);
                  const F4 bi = F4::Load(imB + j);
                  const F4 tr = br * wr - bi * wi;
                  const F4 ti = br * wi + bi * wr;
                  (ar + tr).Store(reA + j);
                  (ai + ti).Store(imA + j);
                  (ar - tr).Store(reB + j);
                  (ai - ti).Store(imB + j);
               }
            }
         }
      }

      int mMaxLog2 = 0;
      std::vector<int> mRev;
      std::vector<float> mCos, mSin;
      std::vector<float> mStageCos, mStageSinFwd, mStageSinInv;
      std::vector<float> mRe, mIm;
      std::vector<float> mStageRe, mStageIm;
   };

   // Matches vDSP_hann_window with vDSP_HANN_NORM: denominator N (not N-1).
   inline void HannWindowNorm(float* out, int n)
   {
      for (int i = 0; i < n; i++)
         out[i] = 0.5f * (1.0f - std::cos(2.0f * 3.14159265358979323846f * (float)i / (float)n));
   }
}
