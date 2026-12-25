#pragma once

#include <cmath>
#include <cstring>
#include <vector>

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
         // Stride 1 serves the real split/join pass; stride 2 serves the
         // half-size complex FFT.
         mCos.resize(maxM);
         mSin.resize(maxM);
         for (int i = 0; i < maxM; i++)
         {
            const double a = -2.0 * 3.14159265358979323846 * (double)i / (double)maxN;
            mCos[i] = (float)std::cos(a);
            mSin[i] = (float)std::sin(a);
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
      // Stages 2 and 4 are unrolled with zero twiddle multiplies; Inverse is
      // a compile-time constant so there is no branch in the inner loop.
      template <bool Inverse>
      void RunCore(int m, int revShift)
      {
         float* re = mRe.data();
         float* im = mIm.data();
         const float* cosTab = mCos.data();
         const float* sinTab = mSin.data();

         // Stage 1: size = 2 (twiddle = 1 + 0i)
         if (m < 2)
            return;
         for (int start = 0; start < m; start += 2)
         {
            const float ar = re[start], ai = im[start];
            const float br = re[start + 1], bi = im[start + 1];
            re[start] = ar + br;
            im[start] = ai + bi;
            re[start + 1] = ar - br;
            im[start + 1] = ai - bi;
         }

         // Stage 2: size = 4 (twiddles = 1 and -/+i)
         if (m < 4)
            return;
         for (int start = 0; start < m; start += 4)
         {
            const float a0r = re[start], a0i = im[start];
            const float a1r = re[start + 1], a1i = im[start + 1];
            const float b0r = re[start + 2], b0i = im[start + 2];
            const float b1r = re[start + 3], b1i = im[start + 3];

            re[start] = a0r + b0r;
            im[start] = a0i + b0i;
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

         const int coreStep = 2 << revShift;
         for (int size = 8; size <= m; size <<= 1)
         {
            const int half = size >> 1;
            const int step = coreStep * (m / size);
            for (int start = 0; start < m; start += size)
            {
               int tw = 0;
               for (int j = 0; j < half; j++, tw += step)
               {
                  const float wr = cosTab[tw];
                  const float wi = Inverse ? -sinTab[tw] : sinTab[tw];
                  const int a = start + j;
                  const int b = a + half;
                  const float tr = re[b] * wr - im[b] * wi;
                  const float ti = re[b] * wi + im[b] * wr;
                  re[b] = re[a] - tr;
                  im[b] = im[a] - ti;
                  re[a] += tr;
                  im[a] += ti;
               }
            }
         }
      }

      int mMaxLog2 = 0;
      std::vector<int> mRev;
      std::vector<float> mCos, mSin;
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
