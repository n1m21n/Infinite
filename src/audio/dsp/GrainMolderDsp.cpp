#include "GrainMolderDsp.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include "audio/dsp/PortableFft.h"
#include "audio/dsp/SimdF4.h"

namespace GrainMolderDsp
{
   void Process(const float* mono, int len, double sr, const Params& p,
                std::vector<float>& outL, std::vector<float>* outR,
                const float* rightIn,
                const std::atomic<bool>* abort)
   {
      outL.assign(len, 0.0f);
      if (outR)
         outR->assign(len, 0.0f);

      if (!mono || len <= 0 || sr <= 0.0)
         return;

      const int grainLen = std::max(4, (int)(p.grainMs * sr / 1000.0));
      const int hop = std::max(2, grainLen / 2);

      // If sample is too short to form multiple overlapping grains, copy through
      if (len < 2 * grainLen)
      {
         std::copy(mono, mono + len, outL.begin());
         if (outR && rightIn)
            std::copy(rightIn, rightIn + len, outR->begin());
         else if (outR)
            std::copy(mono, mono + len, outR->begin());
         return;
      }

      int K = (len - grainLen) / hop + 1;
      K = std::clamp(K, 2, 8192);

      // Analysis / synthesis Hann window
      std::vector<float> window(grainLen);
      for (int n = 0; n < grainLen; n++)
         window[n] = 0.5f * (1.0f - cosf((float)(2.0 * M_PI * (double)n / (double)grainLen)));

      // Prepare FFT if spectral centroid key is requested
      PortableFft::RealFft fft;
      int fftLog2 = 0;
      int fftSize = 0;
      std::vector<float> fftTimeBuf;
      std::vector<float> fftReal;
      std::vector<float> fftImag;

      if (p.key == 1) // Brightness
      {
         fftSize = 1;
         fftLog2 = 0;
         while (fftSize < grainLen)
         {
            fftSize <<= 1;
            fftLog2++;
         }
         fft.Prepare(fftLog2);
         fftTimeBuf.assign(fftSize, 0.0f);
         fftReal.assign(fftSize / 2, 0.0f);
         fftImag.assign(fftSize / 2, 0.0f);
      }

      // Compute metric per grain
      std::vector<float> metrics(K, 0.0f);
      for (int g = 0; g < K; g++)
      {
         if (abort && abort->load(std::memory_order_relaxed))
            return;

         const int startIdx = g * hop;
         const int available = std::min(grainLen, len - startIdx);

         if (p.key == 0) // Level (RMS)
         {
            double sumSq = 0.0;
            for (int i = 0; i < available; i++)
            {
               const float s = mono[startIdx + i];
               sumSq += (double)s * (double)s;
            }
            metrics[g] = (float)sqrt(sumSq / (double)grainLen);
         }
         else if (p.key == 1) // Brightness (Spectral Centroid)
         {
            const float* src = mono + startIdx;
            float* tBuf = fftTimeBuf.data();
            const float* win = window.data();
            for (int i = 0; i < available; i++)
               tBuf[i] = src[i] * win[i];
            if (available < fftSize)
               std::memset(tBuf + available, 0, (size_t)(fftSize - available) * sizeof(float));

            fft.Forward(tBuf, fftLog2, fftReal.data(), fftImag.data());

            // Note: PortableFft's x2 scaling cancels in num/den, and (sr/fftSize)
            // factors out of the bin-weighted sum.
            const int half = fftSize / 2;
            const float* rePtr = fftReal.data();
            const float* imPtr = fftImag.data();

            double num = 0.0;
            double den = 0.0;

            // DC (scaled x2 -> *0.5 matches threshold on den > 1e-9)
            den += (double)std::fabs(rePtr[0]) * 0.5;

            // Nyquist
            const double magNyq = (double)std::fabs(imPtr[0]) * 0.5;
            num += (double)half * magNyq;
            den += magNyq;

            // Complex bins: 4-wide SIMD magnitude
            using VoiceSimd::F4;
            int k = 1;
            alignas(16) float mags[4];
            for (; k + 3 < half; k += 4)
            {
               const F4 r = F4::Load(rePtr + k);
               const F4 im = F4::Load(imPtr + k);
               const F4 m2 = r * r + im * im;
#if defined(INFINITE_F4_NEON)
               F4(vsqrtq_f32(m2.v)).Store(mags);
#elif defined(INFINITE_F4_SSE)
               F4(_mm_sqrt_ps(m2.v)).Store(mags);
#else
               for (int j = 0; j < 4; j++) mags[j] = sqrtf(m2.v[j]);
#endif
               const double m0 = (double)mags[0] * 0.5;
               const double m1 = (double)mags[1] * 0.5;
               const double m2d = (double)mags[2] * 0.5;
               const double m3 = (double)mags[3] * 0.5;
               num += (double)k * m0 + (double)(k + 1) * m1 + (double)(k + 2) * m2d + (double)(k + 3) * m3;
               den += m0 + m1 + m2d + m3;
            }
            for (; k < half; k++)
            {
               const double r = (double)rePtr[k] * 0.5;
               const double im = (double)imPtr[k] * 0.5;
               const double mag = sqrt(r * r + im * im);
               num += (double)k * mag;
               den += mag;
            }

            const double binHz = sr / (double)fftSize;
            metrics[g] = (den > 1e-9) ? (float)((num * binHz) / den) : 0.0f;
         }
         else // Random (seeded xorshift)
         {
            uint32_t rng = p.seed ^ (uint32_t)(g * 0x9e3779b9u);
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            metrics[g] = ((float)(rng & 0x00FFFFFFu) / 16777216.0f);
         }
      }

      // Rank grains by metric
      std::vector<int> sortedIndices(K);
      std::iota(sortedIndices.begin(), sortedIndices.end(), 0);

      if (p.descending)
      {
         std::stable_sort(sortedIndices.begin(), sortedIndices.end(), [&](int a, int b) {
            return metrics[a] > metrics[b];
         });
      }
      else
      {
         std::stable_sort(sortedIndices.begin(), sortedIndices.end(), [&](int a, int b) {
            return metrics[a] < metrics[b];
         });
      }

      std::vector<int> rank(K);
      for (int r = 0; r < K; r++)
         rank[sortedIndices[r]] = r;

      // Blend original position against sorted rank
      const float amt = std::clamp(p.amount, 0.0f, 1.0f);
      std::vector<float> sortKey(K);
      for (int g = 0; g < K; g++)
         sortKey[g] = (1.0f - amt) * (float)g + amt * (float)rank[g];

      // Final permutation of grain indices for output slots 0..K-1
      std::vector<int> perm(K);
      std::iota(perm.begin(), perm.end(), 0);
      std::stable_sort(perm.begin(), perm.end(), [&](int a, int b) {
         return sortKey[a] < sortKey[b];
      });

      // Resynthesis via Overlap-Add (precompute w^2 and hoist stereo branch).
      std::vector<float> windowSq(grainLen);
      for (int n = 0; n < grainLen; n++)
         windowSq[n] = window[n] * window[n];
      const float* w2Ptr = windowSq.data();

      std::vector<float> olaNorm(len, 0.0f);
      float* outLPtr = outL.data();
      float* outRPtr = outR ? outR->data() : nullptr;
      float* normPtr = olaNorm.data();

      if (outRPtr && rightIn)
      {
         for (int j = 0; j < K; j++)
         {
            if (abort && abort->load(std::memory_order_relaxed))
               return;
            const int srcPos = perm[j] * hop;
            const int dstPos = j * hop;
            const int nSamples = std::min({ grainLen, len - srcPos, len - dstPos });
            const float* sL = mono + srcPos;
            const float* sR = rightIn + srcPos;
            float* dL = outLPtr + dstPos;
            float* dR = outRPtr + dstPos;
            float* dN = normPtr + dstPos;
            for (int n = 0; n < nSamples; n++)
            {
               const float w2 = w2Ptr[n];
               dL[n] += sL[n] * w2;
               dR[n] += sR[n] * w2;
               dN[n] += w2;
            }
         }
      }
      else if (outRPtr)
      {
         for (int j = 0; j < K; j++)
         {
            if (abort && abort->load(std::memory_order_relaxed))
               return;
            const int srcPos = perm[j] * hop;
            const int dstPos = j * hop;
            const int nSamples = std::min({ grainLen, len - srcPos, len - dstPos });
            const float* sL = mono + srcPos;
            float* dL = outLPtr + dstPos;
            float* dR = outRPtr + dstPos;
            float* dN = normPtr + dstPos;
            for (int n = 0; n < nSamples; n++)
            {
               const float w2 = w2Ptr[n];
               const float v = sL[n] * w2;
               dL[n] += v;
               dR[n] += v;
               dN[n] += w2;
            }
         }
      }
      else
      {
         for (int j = 0; j < K; j++)
         {
            if (abort && abort->load(std::memory_order_relaxed))
               return;
            const int srcPos = perm[j] * hop;
            const int dstPos = j * hop;
            const int nSamples = std::min({ grainLen, len - srcPos, len - dstPos });
            const float* sL = mono + srcPos;
            float* dL = outLPtr + dstPos;
            float* dN = normPtr + dstPos;
            for (int n = 0; n < nSamples; n++)
            {
               const float w2 = w2Ptr[n];
               dL[n] += sL[n] * w2;
               dN[n] += w2;
            }
         }
      }

      // Normalise by OLA window sum. Only one grain covers each end of the buffer, so dividing
      // by its own window gives the source back however small that window is. Only the very
      // first sample, where it is zero, is left alone.
      if (outRPtr)
      {
         for (int i = 0; i < len; i++)
         {
            const float norm = normPtr[i];
            if (norm > 1e-20f)
            {
               const float inv = 1.0f / norm;
               outLPtr[i] *= inv;
               outRPtr[i] *= inv;
            }
         }
      }
      else
      {
         for (int i = 0; i < len; i++)
         {
            const float norm = normPtr[i];
            if (norm > 1e-20f)
               outLPtr[i] /= norm;
         }
      }

      // Any remaining tail past K*hop is filled from original tail if unfilled
      for (int i = (K - 1) * hop + grainLen; i < len; i++)
      {
         if (olaNorm[i] <= 1e-20f)
         {
            outL[i] = mono[i];
            if (outR && rightIn)
               (*outR)[i] = rightIn[i];
            else if (outR)
               (*outR)[i] = mono[i];
         }
      }

      // Peak normalise only if result exceeds 0 dBFS (> 1.0)
      float maxPeak = 0.0f;
      for (int i = 0; i < len; i++)
      {
         maxPeak = std::max(maxPeak, std::fabs(outL[i]));
         if (outR)
            maxPeak = std::max(maxPeak, std::fabs((*outR)[i]));
      }

      if (maxPeak > 1.0f)
      {
         const float scale = 1.0f / maxPeak;
         for (int i = 0; i < len; i++)
         {
            outL[i] *= scale;
            if (outR)
               (*outR)[i] *= scale;
         }
      }
   }
}
