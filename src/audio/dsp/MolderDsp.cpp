#include "MolderDsp.h"
#include "SimdF4.h"

#ifdef INFINITE_RUST_KERNELS
#include "infinite_kernels.h"
#endif

// Accelerate on Apple; the portable radix-2 backend everywhere else. Every
// vDSP call in this file is confined to FftContext below, and PortableFft's
// Forward/Inverse are deliberate drop-ins for the exact vDSP_ctoz +
// vDSP_fft_zrip (+ vDSP_ztoc) pairs used there - same x2-scaled zrip packing,
// same unnormalised inverse - so the surrounding maths is untouched.
#if defined(__APPLE__)
   #include <Accelerate/Accelerate.h>
#else
   #include "PortableFft.h"
#endif
#include <algorithm>
#include <cmath>
#include <cstring>

namespace MolderDsp
{
   namespace
   {
      constexpr float kTwoPi = 6.28318530717958647692f;
      constexpr float kPi = 3.14159265358979323846f;
      constexpr float kHalfPi = 1.57079632679489661923f;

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

      inline VoiceSimd::F4 CosPiF4(VoiceSimd::F4 x)
      {
         return SinHalfPiF4(VoiceSimd::F4(kHalfPi) - Abs(x));
      }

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

      inline float HorizontalSum(VoiceSimd::F4 v)
      {
#if defined(INFINITE_F4_NEON)
         return vaddvq_f32(v.v);
#elif defined(INFINITE_F4_SSE)
         __m128 shuf = _mm_shuffle_ps(v.v, v.v, _MM_SHUFFLE(2, 3, 0, 1));
         __m128 sums = _mm_add_ps(v.v, shuf);
         shuf = _mm_movehl_ps(shuf, sums);
         return _mm_cvtss_f32(_mm_add_ss(sums, shuf));
#else
         return (v.v[0] + v.v[1]) + (v.v[2] + v.v[3]);
#endif
      }

      inline bool Aborted(const std::atomic<bool>* abort)
      {
         return abort != nullptr && abort->load(std::memory_order_relaxed);
      }

      inline float Smoothstep(float lo, float hi, float x)
      {
         if (hi <= lo)
            return x < lo ? 0.0f : 1.0f;
         float t = (x - lo) / (hi - lo);
         t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
         return t * t * (3.0f - 2.0f * t);
      }

      int Log2(int n)
      {
         int log2 = 0;
         while ((1 << log2) < n) ++log2;
         return log2;
      }

      // ------------------------------------------------------------- YIN --
      // de Cheveigne & Kawahara 2002. Cumulative-mean-normalized difference
      // function; first dip below threshold (not the global minimum - that
      // is the octave-error guard), plus an explicit x2/x3 octave-multiple
      // correction pass.
      struct YinResult
      {
         float f0 = 220.0f;
         float confidence = 0.0f;
      };

      YinResult RunYin(const float* window, int n, double sr)
      {
         YinResult result;
         const int maxLag = std::min(n / 2, (int)(sr / 40.0));
         const int minLag = std::max(2, (int)(sr / 1500.0));
         if (maxLag <= minLag)
            return result;

         std::vector<float> diff(maxLag + 1, 0.0f);
         using VoiceSimd::F4;
         for (int lag = 1; lag <= maxLag; ++lag)
         {
            const int count = n - lag;
            const float* a = window;
            const float* b = window + lag;
            F4 acc0(0.0f), acc1(0.0f);
            int i = 0;
            for (; i + 7 < count; i += 8)
            {
               const F4 d0 = F4::Load(a + i) - F4::Load(b + i);
               const F4 d1 = F4::Load(a + i + 4) - F4::Load(b + i + 4);
#if defined(INFINITE_F4_NEON)
               acc0 = F4(vfmaq_f32(acc0.v, d0.v, d0.v));
               acc1 = F4(vfmaq_f32(acc1.v, d1.v, d1.v));
#else
               acc0 += d0 * d0;
               acc1 += d1 * d1;
#endif
            }
            float sum = HorizontalSum(acc0 + acc1);
            for (; i < count; ++i)
            {
               const float d = a[i] - b[i];
               sum += d * d;
            }
            diff[lag] = sum;
         }

         std::vector<float> norm(maxLag + 1, 1.0f);
         float running = 0.0f;
         norm[0] = 1.0f;
         for (int lag = 1; lag <= maxLag; ++lag)
         {
            running += diff[lag];
            norm[lag] = running > 1e-12f ? diff[lag] * (float)lag / running : 1.0f;
         }

         constexpr float kThreshold = 0.15f;
         int bestLag = -1;
         for (int lag = minLag; lag <= maxLag; ++lag)
         {
            if (norm[lag] < kThreshold)
            {
               // Walk to the local minimum of this dip.
               while (lag + 1 <= maxLag && norm[lag + 1] < norm[lag])
                  ++lag;
               bestLag = lag;
               break;
            }
         }
         if (bestLag < 0)
         {
            // No dip cleared the threshold - fall back to the global
            // minimum across the searched range (unpitched/noisy material).
            float best = norm[minLag];
            bestLag = minLag;
            for (int lag = minLag + 1; lag <= maxLag; ++lag)
            {
               if (norm[lag] < best)
               {
                  best = norm[lag];
                  bestLag = lag;
               }
            }
         }

         // Octave-error guard: if a longer integer multiple of this lag is
         // nearly as good, prefer it (avoids reporting an upper harmonic's
         // period as the fundamental).
         for (int multiple = 2; multiple <= 3; ++multiple)
         {
            const int longerLag = bestLag * multiple;
            if (longerLag <= maxLag && norm[longerLag] < norm[bestLag] * 1.15f)
               bestLag = longerLag;
         }

         // Parabolic interpolation around bestLag for sub-sample precision.
         float refinedLag = (float)bestLag;
         if (bestLag > minLag && bestLag < maxLag)
         {
            const float y0 = norm[bestLag - 1], y1 = norm[bestLag], y2 = norm[bestLag + 1];
            const float denom = (y0 - 2.0f * y1 + y2);
            if (std::fabs(denom) > 1e-9f)
               refinedLag += 0.5f * (y0 - y2) / denom;
         }

         result.f0 = refinedLag > 0.0f ? (float)(sr / refinedLag) : 220.0f;
         result.confidence = 1.0f - norm[bestLag];
         result.confidence = std::clamp(result.confidence, 0.0f, 1.0f);
         return result;
      }

      // Scans mono[0..len) in strided blocks to find the loudest 8192-sample
      // window, for a stable global-pitch YIN pass.
      int FindLoudestWindow(const float* mono, int len, int windowLen)
      {
         if (len <= windowLen)
            return 0;
         const int stride = std::max(1, len / 32);
         int bestStart = 0;
         float bestEnergy = -1.0f;
         for (int start = 0; start + windowLen <= len; start += stride)
         {
            float energy = 0.0f;
            for (int i = 0; i < windowLen; i += 4) // coarse scan is enough to find "loudest"
               energy += mono[start + i] * mono[start + i];
            if (energy > bestEnergy)
            {
               bestEnergy = energy;
               bestStart = start;
            }
         }
         return bestStart;
      }
   }

   // ---------------------------------------------------------------- Rng --
   uint32_t Rng::NextU32()
   {
      state ^= state << 13;
      state ^= state >> 17;
      state ^= state << 5;
      return state;
   }

   float Rng::NextFloat()
   {
      return (float)(NextU32() & 0x00FFFFFFu) * (1.0f / 16777216.0f);
   }

   float Rng::NextRange(float lo, float hi)
   {
      return lo + (hi - lo) * NextFloat();
   }

   // ------------------------------------------------------------ Analyze --
   namespace
   {
      struct FftContext
      {
#if defined(__APPLE__)
         FFTSetup setup = nullptr;
#else
         PortableFft::RealFft fft;
#endif
         int fftSize = 2048;
         int log2n = 11;
         std::vector<float> window;      // Hann, periodic (N-point)
         std::vector<float> real, imag;  // split-complex scratch, fftSize/2 each
         std::vector<float> mag, phase;  // fftSize/2 + 1 each

         void Init(int size)
         {
            fftSize = size;
            log2n = Log2(size);
#if defined(__APPLE__)
            setup = vDSP_create_fftsetup((vDSP_Length)log2n, FFT_RADIX2);
#else
            fft.Prepare(log2n);
#endif
            window.resize(size);
            for (int i = 0; i < size; ++i)
               window[i] = 0.5f * (1.0f - cosf(kTwoPi * (float)i / (float)size));
            real.resize(size / 2);
            imag.resize(size / 2);
            mag.resize(size / 2 + 1);
            phase.resize(size / 2 + 1);
         }

         ~FftContext()
         {
#if defined(__APPLE__)
            if (setup != nullptr)
               vDSP_destroy_fftsetup(setup);
#endif
         }

         std::vector<float> input;
         std::vector<float> raw;

         // Extracts a centred, windowed frame from mono[0..len) starting at
         // (frameIdx*hop - fftSize/2), zero-padding past either end, then
         // forward-transforms it into mag/phase. Also fills `timeDomain`
         // (windowed input, unfft'd) when non-null - used for the raw
         // periodicity autocorrelation and the "skip the inverse transform"
         // fast path.
         void AnalyzeFrame(const float* mono, int len, int hop, int frameIdx, float* timeDomainOut)
         {
            if ((int)input.size() != fftSize)
               input.resize(fftSize);
            const int start = frameIdx * hop - fftSize / 2;
            const int lo = std::max(0, -start);
            const int hi = std::min(fftSize, len - start);
            if (lo > 0)
            {
               std::memset(input.data(), 0, (size_t)lo * sizeof(float));
               if (timeDomainOut != nullptr)
                  std::memset(timeDomainOut, 0, (size_t)lo * sizeof(float));
            }
            for (int i = lo; i < hi; ++i)
            {
               const float s = mono[start + i];
               input[i] = s * window[i];
               if (timeDomainOut != nullptr)
                  timeDomainOut[i] = s;
            }
            if (hi < fftSize)
            {
               std::memset(input.data() + hi, 0, (size_t)(fftSize - hi) * sizeof(float));
               if (timeDomainOut != nullptr)
                  std::memset(timeDomainOut + hi, 0, (size_t)(fftSize - hi) * sizeof(float));
            }

#if defined(__APPLE__)
            DSPSplitComplex split;
            split.realp = real.data();
            split.imagp = imag.data();
            vDSP_ctoz((const DSPComplex*)input.data(), 2, &split, 1, fftSize / 2);
            vDSP_fft_zrip(setup, &split, 1, (vDSP_Length)log2n, FFT_FORWARD);
#else
            fft.Forward(input.data(), log2n, real.data(), imag.data());
#endif

            const int nBins = fftSize / 2;
            mag[0] = std::fabs(real[0] * 0.5f);
            phase[0] = 0.0f;
            mag[nBins] = std::fabs(imag[0] * 0.5f);
            phase[nBins] = 0.0f;

            using VoiceSimd::F4;
            const F4 vHalf(0.5f);
            int k = 1;
            for (; k + 3 < nBins; k += 4)
            {
               const F4 vre = F4::Load(real.data() + k) * vHalf;
               const F4 vim = F4::Load(imag.data() + k) * vHalf;
               SqrtF4(vre * vre + vim * vim).Store(mag.data() + k);
               Atan2F4(vim, vre).Store(phase.data() + k);
            }
            for (; k < nBins; ++k)
            {
               const float re = real[k] * 0.5f;
               const float im = imag[k] * 0.5f;
               mag[k] = sqrtf(re * re + im * im);
               phase[k] = atan2f(im, re);
            }
         }

         // Inverse-transforms real/imag (already populated, e.g. by
         // ReconstructFromMagPhase) into `out` (fftSize samples), windowed
         // and analytically scaled per MolderDsp's fixed-gain contract
         // (4*hop/N^2, applied by the caller during OLA - this just does
         // the raw IFFT + window).
         void InverseToWindowed(float* out)
         {
            if ((int)raw.size() != fftSize)
               raw.resize(fftSize);
#if defined(__APPLE__)
            DSPSplitComplex split;
            split.realp = real.data();
            split.imagp = imag.data();
            vDSP_fft_zrip(setup, &split, 1, (vDSP_Length)log2n, FFT_INVERSE);
            vDSP_ztoc(&split, 1, (DSPComplex*)raw.data(), 2, fftSize / 2);
#else
            // Note PortableFft::Inverse does not clobber its input, whereas
            // zrip transforms real/imag in place. Nothing here reads them
            // afterwards, so the two stay interchangeable.
            fft.Inverse(real.data(), imag.data(), log2n, raw.data());
#endif
            for (int i = 0; i < fftSize; ++i)
               out[i] = raw[i] * window[i];
         }

         // Packs mag[]*phase[] (already attenuated as desired) back into
         // real/imag split-complex form, ready for InverseToWindowed.
         void PackFromMagPhase()
         {
            const int nBins = fftSize / 2;
            real[0] = mag[0] * 2.0f;
            imag[0] = mag[nBins] * 2.0f;
            using VoiceSimd::F4;
            const F4 vTwo(2.0f);
            int k = 1;
            for (; k + 3 < nBins; k += 4)
            {
               F4 vs, vc;
               SinCosPiF4(F4::Load(phase.data() + k), vs, vc);
               const F4 vm = F4::Load(mag.data() + k) * vTwo;
               (vm * vc).Store(real.data() + k);
               (vm * vs).Store(imag.data() + k);
            }
            for (; k < nBins; ++k)
            {
               real[k] = mag[k] * cosf(phase[k]) * 2.0f;
               imag[k] = mag[k] * sinf(phase[k]) * 2.0f;
            }
         }
      };

      // Octave-band centre frequencies for the residual EQ bank.
      constexpr float kBandCentres[kNumBands] = { 80.0f, 160.0f, 320.0f, 640.0f, 1280.0f, 2560.0f, 5120.0f, 10240.0f };
   }

   void Analyze(const float* mono, int len, double sr, Analysis& out, const std::atomic<bool>* abort)
   {
      out = Analysis();
      out.sourceSR = sr;
      out.sourceLen = len;
      if (mono == nullptr || len <= 0 || sr <= 0.0)
         return;

      const double durationSec = (double)len / sr;
      out.hop = durationSec > 20.0 ? 1024 : (durationSec > 5.0 ? 512 : 256);
      out.fftSize = 2048;

      // ---- 1. global pitch + confidence, via YIN -------------------------
      const int windowLen = std::min(len, 8192);
      const int loudestStart = FindLoudestWindow(mono, len, windowLen);
      YinResult yin = RunYin(mono + loudestStart, windowLen, sr);
      out.globalF0 = std::clamp(yin.f0, 40.0f, 1500.0f);
      out.globalConfidence = yin.confidence;

      if (Aborted(abort))
         return;

      // ---- 2/3. STFT + per-frame f0 tracking -----------------------------
      FftContext fft;
      fft.Init(out.fftSize);
      const int hop = out.hop;
      const int fftSize = out.fftSize;
      const int nBins = fftSize / 2;
      const float binHz = (float)(sr / fftSize);

      out.numFrames = (int)((double)len / hop) + 2;
      out.numFrames = std::max(out.numFrames, 1);
      out.numPartials = std::min(kMaxPartials, std::max(4, (int)(sr * 0.45 / std::max(1.0f, out.globalF0))));
      out.frameF0.assign(out.numFrames, out.globalF0);
      out.frameVoicing.assign(out.numFrames, 0.0f);
      out.partialAmp.assign((size_t)out.numFrames * kMaxPartials, 0.0f);
      out.partialFreq.assign((size_t)out.numFrames * kMaxPartials, 0.0f);

      out.residualSteady.assign(len, 0.0f);
      out.residualTransient.assign(len, 0.0f);

      std::vector<float> prevMag(nBins + 1, 0.0f);
      float trackedF0 = out.globalF0;
      float bestFrameEnergy = -1.0f;
      float measuredRatioAccum[kMaxPartials] = {};
      float measuredRatioWeight[kMaxPartials] = {};
      float envelopeAmpAccum[kMaxPartials] = {};
      // Phase-vocoder instantaneous-frequency tracking (4b), used here to
      // get a precise measuredRatio[h] rather than the magnitude-peak's
      // bin-quantized estimate: a fixed bin's phase advances by exactly
      // 2*pi*f*hop/sr between frames for a stationary sinusoid, so
      // unwrapping the deviation from the bin's nominal advance recovers
      // the true frequency far more precisely than a parabolic magnitude
      // fit - the difference matters because a partial rendered even a
      // fraction of a Hz off drifts audibly out of phase with the source
      // over a one-second render.
      std::vector<float> prevPhaseSpectrum(nBins + 1, 0.0f);
      std::vector<bool> havePrevPartialPhase(kMaxPartials, false);
      std::vector<uint8_t> freqMeasured((size_t)out.numFrames * kMaxPartials, 0);
      float prevF0Phase = 0.0f;
      int prevF0Bin = -1;

      std::vector<float> timeDomain(fftSize);

      for (int f = 0; f < out.numFrames; ++f)
      {
         if (Aborted(abort))
            return;

         fft.AnalyzeFrame(mono, len, hop, f, timeDomain.data());

         // -- periodicity: single-lag normalized autocorrelation ----------
         const float lagF = trackedF0 > 1.0f ? (float)(sr / trackedF0) : 1.0f;
         const int lag = std::clamp((int)(lagF + 0.5f), 1, fftSize - 1);
         float energy = 0.0f, corr = 0.0f, energyLag = 0.0f;
         for (int i = 0; i < fftSize - lag; ++i)
         {
            energy += timeDomain[i] * timeDomain[i];
            energyLag += timeDomain[i + lag] * timeDomain[i + lag];
            corr += timeDomain[i] * timeDomain[i + lag];
         }
         const float meanEnergy = energy / (float)std::max(1, fftSize - lag);
         float periodicity = 0.0f;
         if (meanEnergy >= 1e-8f)
         {
            const float denom = sqrtf(energy * energyLag) + 1e-12f;
            periodicity = std::clamp(corr / denom, 0.0f, 1.0f);
         }

         // -- harmonic salience --------------------------------------------
         const float frameMaxMag = *std::max_element(fft.mag.begin(), fft.mag.end());
         const float radius = std::clamp(trackedF0 / binHz * 0.4f, 1.0f, 8.0f);
         float onEnergy = 0.0f, betweenEnergy = 0.0f;
         const int numHarmonicsToCheck = std::min(out.numPartials, (int)((sr * 0.45) / std::max(1.0f, trackedF0)));
         for (int h = 0; h < numHarmonicsToCheck; ++h)
         {
            const float harmonicFreq = trackedF0 * (float)(h + 1);
            const float betweenFreq = trackedF0 * ((float)(h + 1) + 0.5f);
            const int onCenter = (int)(harmonicFreq / binHz + 0.5f);
            const int betweenCenter = (int)(betweenFreq / binHz + 0.5f);
            const int r = std::max(1, (int)radius);
            for (int d = -r; d <= r; ++d)
            {
               const int onBin = onCenter + d;
               if (onBin >= 0 && onBin <= nBins)
                  onEnergy += fft.mag[onBin] * fft.mag[onBin];
               const int betweenBin = betweenCenter + d;
               if (betweenBin >= 0 && betweenBin <= nBins)
                  betweenEnergy += fft.mag[betweenBin] * fft.mag[betweenBin];
            }
         }
         const float salience = (onEnergy + betweenEnergy) > 1e-12f ? onEnergy / (onEnergy + betweenEnergy) : 0.5f;
         const float salienceGate = Smoothstep(0.05f, 0.25f, (salience - 0.5f) * 2.0f);

         float voicing = periodicity * salienceGate;
         if (meanEnergy < 1e-8f)
            voicing = 0.0f;
         out.frameVoicing[f] = voicing;

         // -- per-frame f0 tracking: parabolic peak in [0.55,1.8]*tracked --
         if (trackedF0 > 1.0f)
         {
            const int loBin = std::max(1, (int)(trackedF0 * 0.55f / binHz));
            const int hiBin = std::min(nBins - 1, (int)(trackedF0 * 1.8f / binHz));
            if (hiBin > loBin)
            {
               int peakBin = loBin;
               float peakMag = fft.mag[loBin];
               for (int k = loBin + 1; k <= hiBin; ++k)
               {
                  if (fft.mag[k] > peakMag)
                  {
                     peakMag = fft.mag[k];
                     peakBin = k;
                  }
               }
               if (peakMag >= 0.1f * frameMaxMag && peakBin > 0 && peakBin < nBins)
               {
                  float estimate;
                  // Phase-vocoder refinement when the peak bin held steady
                  // from the previous frame - far more precise than the
                  // parabolic magnitude fit alone, which this engine's own
                  // reconstruction test (INFINITE_MOLDERTEST) found
                  // converging about 1% low on a stationary tone (the
                  // additive resynthesis integrates that error into
                  // audible phase drift over anything longer than a
                  // fraction of a second).
                  if (peakBin == prevF0Bin)
                  {
                     const float expectedAdvance = kTwoPi * (float)peakBin * binHz * (float)hop / (float)sr;
                     float delta = fft.phase[peakBin] - prevF0Phase - expectedAdvance;
                     delta = delta - kTwoPi * roundf(delta / kTwoPi);
                     estimate = (float)peakBin * binHz + delta * (float)sr / (kTwoPi * (float)hop);
                  }
                  else
                  {
                     const float y0 = fft.mag[peakBin - 1], y1 = fft.mag[peakBin], y2 = fft.mag[peakBin + 1];
                     const float denom = (y0 - 2.0f * y1 + y2);
                     float refined = (float)peakBin;
                     if (std::fabs(denom) > 1e-9f)
                        refined += 0.5f * (y0 - y2) / denom;
                     estimate = refined * binHz;
                  }
                  prevF0Phase = fft.phase[peakBin];
                  prevF0Bin = peakBin;

                  // A small constant pull toward the (very precise, YIN-derived)
                  // global f0 keeps a genuinely stationary tone's per-frame
                  // estimate from drifting away under a run of low-confidence
                  // frames (e.g. the heavily zero-padded very first frame)
                  // while still letting a real sweep (kick drum) move the
                  // tracked value substantially frame to frame.
                  const float glided = 0.45f * trackedF0 + 0.45f * estimate + 0.1f * out.globalF0;
                  const float minF = out.globalF0 * 0.5f, maxF = out.globalF0 * 2.0f;
                  trackedF0 = std::clamp(glided, minF, maxF);
               }
            }
         }
         out.frameF0[f] = trackedF0;

         // -- partial extraction: peak mag in a spacing-proportional window
         const int r = std::max(1, (int)radius);
         float rawFrameEnergy = 0.0f; // pre-scalloping-correction, picks the peak frame
         for (int h = 0; h < out.numPartials; ++h)
         {
            const float harmonicFreq = trackedF0 * (float)(h + 1);
            if (harmonicFreq >= (float)(sr * 0.45))
               break;
            const int center = (int)(harmonicFreq / binHz + 0.5f);
            float peakMag = 0.0f;
            int peakBin = center;
            for (int d = -r; d <= r; ++d)
            {
               const int bin = center + d;
               if (bin >= 0 && bin <= nBins && fft.mag[bin] > peakMag)
               {
                  peakMag = fft.mag[bin];
                  peakBin = bin;
               }
            }
            // Analytic scaling: a Hann-windowed sine of amplitude A reads
            // as A*N/4 in this magnitude spectrum -> partial envelopes get 4/N.
            const float partialAmpVal = peakMag * (4.0f / (float)fftSize) * voicing;
            rawFrameEnergy += partialAmpVal;
            out.partialAmp[(size_t)f * kMaxPartials + h] = partialAmpVal;
            // Nominal fallback - overwritten below whenever the
            // phase-vocoder estimate is available this frame.
            out.partialFreq[(size_t)f * kMaxPartials + h] = harmonicFreq;

            if (voicing > 0.3f && peakMag > 1e-6f)
            {
               // Phase-vocoder instantaneous frequency: this frame's and the
               // previous frame's phase at the SAME bin. That bin is the
               // peak bin (where the partial dominates leakage); reading
               // the previous phase from the previous frame's own nominal
               // bin instead mixed two bins whenever trackedF0 jitter moved
               // `center`, reading ~+/-90Hz off at a high harmonic.
               const float thisPhase = fft.phase[peakBin];
               if (havePrevPartialPhase[h])
               {
                  const float expectedAdvance = kTwoPi * (float)peakBin * binHz * (float)hop / (float)sr;
                  float delta = thisPhase - prevPhaseSpectrum[peakBin] - expectedAdvance;
                  delta = delta - kTwoPi * roundf(delta / kTwoPi); // wrap to (-pi, pi]
                  const float instFreq = (float)peakBin * binHz + delta * (float)sr / (kTwoPi * (float)hop);
                  out.partialFreq[(size_t)f * kMaxPartials + h] = instFreq;
                  freqMeasured[(size_t)f * kMaxPartials + h] = 1;
                  // Accumulate the absolute frequency, not frequency/trackedF0:
                  // trackedF0 jitters frame to frame and gets box-smoothed
                  // afterward for Render's use, so dividing by it here would
                  // calibrate the ratio against a value Render never actually
                  // sees. Dividing by the single stable out.globalF0 (YIN,
                  // already accurate to a fraction of a percent) below keeps
                  // the ratio consistent with what Render multiplies by.
                  const float weight = peakMag * voicing;
                  measuredRatioAccum[h] += instFreq * weight;
                  measuredRatioWeight[h] += weight;
               }
               havePrevPartialPhase[h] = true;
            }
            else
            {
               havePrevPartialPhase[h] = false; // gap in voicing breaks the phase chain
            }

            // Scalloping: a Hann-windowed tone d bins off the peak bin
            // reads sinc(d)/(1-d^2) of its on-bin magnitude (down to
            // -1.42dB at d=0.5). Undo it with the measured frequency's
            // offset, only when this frame measured one (the nominal
            // fallback's offset means nothing).
            const bool measured = freqMeasured[(size_t)f * kMaxPartials + h] != 0;
            const float d = std::clamp(out.partialFreq[(size_t)f * kMaxPartials + h] / binHz - (float)peakBin, -0.5f, 0.5f);
            if (measured && std::fabs(d) > 1e-4f)
            {
               const float pd = kPi * d;
               const float response = (std::sin(pd) / pd) / (1.0f - d * d);
               out.partialAmp[(size_t)f * kMaxPartials + h] = partialAmpVal / response;
            }
         }

         std::copy(fft.phase.begin(), fft.phase.begin() + (nBins + 1), prevPhaseSpectrum.begin());

         // -- track the frame with the most voiced energy, for phase/envelope
         //    seeding and the "peak frame" pivot the render time-warp uses --
         const float frameEnergy = rawFrameEnergy;
         if (frameEnergy > bestFrameEnergy)
         {
            bestFrameEnergy = frameEnergy;
            out.peakFrame = f;
         }

         // -- residual: attenuate claimed bins by (1-voicing), keep phase --
         float fluxSum = 0.0f;
         for (int k = 0; k <= nBins; ++k)
         {
            const float d = fft.mag[k] - prevMag[k];
            if (d > 0.0f)
               fluxSum += d;
            prevMag[k] = fft.mag[k];
         }
         // Transient frames have a spectral flux well above the running
         // frame-to-frame norm; a fixed-ish threshold in "flux per bin per
         // frame-max" units is stable enough without a running normalizer.
         const float fluxNorm = frameMaxMag > 1e-9f ? fluxSum / ((float)nBins * frameMaxMag) : 0.0f;
         const float transientWeight = Smoothstep(0.02f, 0.12f, fluxNorm);

         // Two OLA scaling constants, not one - the two branches below sum
         // a DIFFERENT window power into the reconstruction and need
         // different normalizers, derived from the periodic-Hann
         // constant-overlap-add identity at M = fftSize/hop non-overlapping
         // copies per period (valid for M a multiple of 4, i.e. hop <= fftSize/4 -
         // true for every hop this engine picks): the plain window sums to
         // a constant 0.5*M, so single-windowed OLA needs 1/(0.5*M) = 2/M.
         // The window-SQUARED case (windowed once on analysis, again on
         // synthesis) sums to a constant 0.375*M, and vDSP_fft_zrip's
         // forward-then-inverse round trip (unnormalized) scales by a
         // further 2*fftSize on top of that - so that branch needs
         // 1/(2*fftSize * 0.375*M) = fftSize/(0.75*fftSize^2*M) here written
         // via M = fftSize/hop.
         const float M = (float)fftSize / (float)hop;
         const float scaleUnvoiced = 2.0f / M;
         const float scaleVoiced = 1.0f / (0.75f * (float)fftSize * (float)fftSize / (float)hop);

         std::vector<float> windowedOut(fftSize);
         float branchScale;
         if (voicing < 1e-4f)
         {
            // Nothing claimed: skip the inverse transform, OLA the windowed
            // input directly (halves cost on unpitched material).
            for (int i = 0; i < fftSize; ++i)
               windowedOut[i] = timeDomain[i] * fft.window[i];
            branchScale = scaleUnvoiced;
         }
         else
         {
            for (int h = 0; h < out.numPartials; ++h)
            {
               const float harmonicFreq = trackedF0 * (float)(h + 1);
               if (harmonicFreq >= (float)(sr * 0.45))
                  break;
               const int center = (int)(harmonicFreq / binHz + 0.5f);
               for (int d = -r; d <= r; ++d)
               {
                  const int bin = center + d;
                  if (bin >= 0 && bin <= nBins)
                     fft.mag[bin] *= (1.0f - voicing);
               }
            }
            fft.PackFromMagPhase();
            fft.InverseToWindowed(windowedOut.data());
            branchScale = scaleVoiced;
         }

         const int start = f * hop - fftSize / 2;
         for (int i = 0; i < fftSize; ++i)
         {
            const int idx = start + i;
            if (idx < 0 || idx >= len)
               continue;
            const float sample = windowedOut[i] * branchScale;
            out.residualSteady[idx] += sample * (1.0f - transientWeight);
            out.residualTransient[idx] += sample * transientWeight;
         }
      }

      // -- smooth the tracked f0 contour before Render uses it as every --
      // partial's frequency modulator: the per-frame magnitude-peak tracker
      // above is precise enough for voicing/salience decisions but jitters
      // by a fraction of a bin frame to frame, and since every partial's
      // instantaneous frequency is trackedF0(t)*ratio[h], that jitter
      // phase-modulates the entire additive stack. A short centred box
      // filter kills the jitter while still tracking a real pitch glide
      // (which evolves over many more than 5 frames).
      {
         std::vector<float> smoothed = out.frameF0;
         constexpr int kRadius = 2;
         for (int f = 0; f < out.numFrames; ++f)
         {
            float sum = 0.0f;
            int count = 0;
            for (int d = -kRadius; d <= kRadius; ++d)
            {
               const int idx = f + d;
               if (idx >= 0 && idx < out.numFrames)
               {
                  sum += out.frameF0[idx];
                  ++count;
               }
            }
            smoothed[f] = count > 0 ? sum / (float)count : out.frameF0[f];
         }
         out.frameF0 = std::move(smoothed);
      }

      // Frames that measured no frequency for a partial (onset, release,
      // a voicing gap) hold only the nominal trackedF0*(h+1) fallback, and
      // Render integrates phase through them: a fraction of a percent off
      // at a high harmonic is a full cycle of drift within tens of ms,
      // which garbled the attack and release. Hold the nearest measured
      // value instead (backward into the onset, forward into the tail).
      for (int h = 0; h < out.numPartials; ++h)
      {
         int last = -1;
         for (int f = 0; f < out.numFrames; ++f)
         {
            if (freqMeasured[(size_t)f * kMaxPartials + h])
            {
               const float v = out.partialFreq[(size_t)f * kMaxPartials + h];
               for (int g = last + 1; g < f; ++g)
                  out.partialFreq[(size_t)g * kMaxPartials + h] = v; // fills gaps from the later side
               last = f;
            }
         }
         if (last >= 0)
            for (int g = last + 1; g < out.numFrames; ++g)
               out.partialFreq[(size_t)g * kMaxPartials + h] = out.partialFreq[(size_t)last * kMaxPartials + h];
      }

      // -- finalize per-partial measured ratio, envelope, seed phase ------
      for (int h = 0; h < out.numPartials; ++h)
      {
         out.measuredRatio[h] = measuredRatioWeight[h] > 1e-9f
                                    ? (measuredRatioAccum[h] / measuredRatioWeight[h]) / std::max(1.0f, out.globalF0)
                                    : (float)(h + 1);
      }

      // Seed phase + spectral envelope from the peak (most voiced) frame.
      //
      // Phase comes from a joint least-squares fit of every partial at once
      // over the peak frame's analysis buffer, not from one FFT bin per
      // partial: a bin also holds its neighbours' leakage and needs a
      // window/fractional-bin phase correction, which is what held
      // reconstruction of a dense harmonic source at -6.7dB. Fitting
      // a*cos + b*sin for all partials together separates them exactly
      // (the fit is the "subtract each neighbour's leakage" step done in
      // closed form) and references the phase to a known sample. The seed
      // is then carried back to sample 0 along the same per-frame
      // frequency path Render integrates, so baseline playback lands on
      // the fitted phase at that sample.
      if (Aborted(abort))
         return;
      {
         constexpr double kPiD = 3.14159265358979323846;
         const int centre = std::clamp(out.peakFrame * hop, 0, len - 1);
         const int fitStart = std::max(0, centre - fftSize / 2);
         const int fitEnd = std::min(len, centre + fftSize / 2);
         std::vector<int> fitIdx;
         std::vector<double> fitW;
         for (int h = 0; h < out.numPartials; ++h)
         {
            const float hf = out.partialFreq[(size_t)out.peakFrame * kMaxPartials + h];
            if (hf > 0.0f && hf < (float)(sr * 0.45))
               fitIdx.push_back(h);
         }
         const int k = (int)fitIdx.size();
         const int dim = 2 * k;
         std::vector<double> normal((size_t)dim * dim, 0.0), rhs(dim, 0.0), basis(dim), coef(dim, 0.0);
         std::vector<double> omega(k);
         for (int j = 0; j < k; ++j)
            omega[j] = 2.0 * kPiD * (double)out.partialFreq[(size_t)out.peakFrame * kMaxPartials + fitIdx[j]] / sr;
         const int span = std::max(1, fitEnd - fitStart);
         for (int n = fitStart; n < fitEnd; ++n)
         {
            const double w = 0.5 - 0.5 * std::cos(2.0 * kPiD * (double)(n - fitStart + 0.5) / (double)span);
            const double t = (double)(n - centre);
            for (int j = 0; j < k; ++j)
            {
               basis[2 * j] = std::cos(omega[j] * t);
               basis[2 * j + 1] = std::sin(omega[j] * t);
            }
            for (int r = 0; r < dim; ++r)
            {
               const double br = w * basis[r];
               rhs[r] += br * (double)mono[n];
               double* row = &normal[(size_t)r * dim];
               for (int c = 0; c <= r; ++c)
                  row[c] += br * basis[c];
            }
         }
         // Cholesky (lower triangle), with a tiny ridge for partials the
         // buffer cannot tell apart.
         double trace = 0.0;
         for (int r = 0; r < dim; ++r)
            trace += normal[(size_t)r * dim + r];
         const double ridge = 1e-9 * trace / std::max(1, dim);
         bool solved = dim > 0;
         for (int r = 0; r < dim && solved; ++r)
         {
            for (int c = 0; c <= r; ++c)
            {
               double v = normal[(size_t)r * dim + c] + (r == c ? ridge : 0.0);
               for (int m = 0; m < c; ++m)
                  v -= normal[(size_t)r * dim + m] * normal[(size_t)c * dim + m];
               if (r == c)
               {
                  if (!(v > 0.0))
                  {
                     solved = false;
                     break;
                  }
                  normal[(size_t)r * dim + r] = std::sqrt(v);
               }
               else
                  normal[(size_t)r * dim + c] = v / normal[(size_t)c * dim + c];
            }
         }
         if (solved)
         {
            for (int r = 0; r < dim; ++r)
            {
               double v = rhs[r];
               for (int m = 0; m < r; ++m)
                  v -= normal[(size_t)r * dim + m] * coef[m];
               coef[r] = v / normal[(size_t)r * dim + r];
            }
            for (int r = dim - 1; r >= 0; --r)
            {
               double v = coef[r];
               for (int m = r + 1; m < dim; ++m)
                  v -= normal[(size_t)m * dim + r] * coef[m];
               coef[r] = v / normal[(size_t)r * dim + r];
            }
         }

         for (int j = 0; j < k; ++j)
         {
            const int h = fitIdx[j];
            const float harmonicFreq = out.partialFreq[(size_t)out.peakFrame * kMaxPartials + h];
            // a*cos(wt) + b*sin(wt) = A*cos(wt + phi) with phi = atan2(-b, a).
            const double phiAtCentre = solved ? std::atan2(-coef[2 * j + 1], coef[2 * j]) : 0.0;
            // Render advances phase before using it, through the per-frame
            // measured frequency interpolated at i/hop: subtract exactly
            // that advance over samples 0..centre.
            double advance = 0.0;
            for (int i = 0; i <= centre; ++i)
            {
               const float framePos = (float)i / (float)hop;
               const int f0i = std::clamp((int)framePos, 0, out.numFrames - 1);
               const int f1i = std::min(f0i + 1, out.numFrames - 1);
               const float frac = framePos - (float)f0i;
               const float a = out.partialFreq[(size_t)f0i * kMaxPartials + h];
               const float b = out.partialFreq[(size_t)f1i * kMaxPartials + h];
               advance += 2.0 * kPiD * (double)(a + (b - a) * frac) / sr;
            }
            double seed = phiAtCentre - advance;
            seed -= 2.0 * kPiD * std::floor((seed + kPiD) / (2.0 * kPiD));
            out.seedPhase[h] = (float)seed;
            out.envelopeFreq[h] = harmonicFreq;
            out.envelopeAmp[h] = std::max(1e-6f, out.partialAmp[(size_t)out.peakFrame * kMaxPartials + h]);
         }
      }

      // -- residual band decomposition (fixed octave bands, TptSvf) -------
      for (int b = 0; b < kNumBands; ++b)
      {
         out.residualBand[b].assign(len, 0.0f);
         float g1 = 0.0f, s1 = 0.0f, s2 = 0.0f; // simple 2-pole bandpass via cascaded one-poles is enough here
         const float rc = 1.0f / (kTwoPi * kBandCentres[b]);
         const float dt = 1.0f / (float)sr;
         const float alpha = dt / (rc + dt);
         float lowState = 0.0f;
         float prevLow = 0.0f;
         (void)g1; (void)s1; (void)s2;
         for (int i = 0; i < len; ++i)
         {
            const float combined = out.residualSteady[i] + out.residualTransient[i];
            lowState += alpha * (combined - lowState);
            const float band = lowState - prevLow * (1.0f - alpha * 4.0f);
            prevLow = lowState;
            out.residualBand[b][i] = combined - lowState; // highpass complement, cheap band isolation
         }
         if (Aborted(abort))
            return;
      }

      out.valid = true;
   }

   // ------------------------------------------------------------- Mutate --
   void Mutate(Genome& g, float strength, Rng& rng)
   {
      const Genome baseline;
      const float s = std::clamp(strength, 0.25f, 1.3f);

      // Revert 10% toward baseline before this generation's jitter, so a
      // partial knocked to zero can come back on a later roll.
      auto revert = [](float v, float base) { return v + (base - v) * 0.1f; };

      for (int h = 0; h < kMaxPartials; ++h)
         g.partialAmp[h] = revert(g.partialAmp[h], baseline.partialAmp[h]);
      for (int b = 0; b < kNumBands; ++b)
         g.bandAmp[b] = revert(g.bandAmp[b], baseline.bandAmp[b]);
      g.attackScale = revert(g.attackScale, baseline.attackScale);
      g.decayScale = revert(g.decayScale, baseline.decayScale);
      g.decayTilt = revert(g.decayTilt, baseline.decayTilt);
      g.brightnessTilt = revert(g.brightnessTilt, baseline.brightnessTilt);
      g.inharmonicity = revert(g.inharmonicity, baseline.inharmonicity);
      g.harmonicStretch = revert(g.harmonicStretch, baseline.harmonicStretch);

      // Per-partial log-normal jitter - symmetric in dB, always positive.
      for (int h = 0; h < kMaxPartials; ++h)
         g.partialAmp[h] *= expf(rng.NextRange(-s, s) * 0.9f);
      for (int b = 0; b < kNumBands; ++b)
         g.bandAmp[b] *= expf(rng.NextRange(-s, s) * 0.6f);

      g.attackScale = std::clamp(g.attackScale * expf(rng.NextRange(-s, s) * 0.3f), 0.25f, 4.0f);
      g.decayScale = std::clamp(g.decayScale * expf(rng.NextRange(-s, s) * 0.3f), 0.1f, 4.0f);
      g.brightnessTilt = std::clamp(g.brightnessTilt + rng.NextRange(-s, s) * 0.2f, -1.0f, 1.0f);
      g.inharmonicity = std::clamp(g.inharmonicity + rng.NextRange(0.0f, s) * 0.3f, 0.0f, 3.0f);
      g.harmonicStretch = std::clamp(g.harmonicStretch + rng.NextRange(-s, s) * 0.05f, 0.8f, 1.2f);

      const float p = std::clamp(s * 0.35f, 0.0f, 0.9f);

      // Keep-every-Nth-partial decimation.
      if (rng.NextFloat() < p)
      {
         const int n = 2 + (int)(rng.NextFloat() * 3.0f);
         for (int h = 0; h < kMaxPartials; ++h)
            if ((h % n) != 0)
               g.partialAmp[h] *= 0.05f;
      }

      // Amplitude shuffle between adjacent partials (formant-shift feel).
      if (rng.NextFloat() < p)
      {
         const int span = std::min(kMaxPartials - 1, 4 + (int)(rng.NextFloat() * 8.0f));
         for (int h = 0; h + span < kMaxPartials; h += span)
            std::swap(g.partialAmp[h], g.partialAmp[h + span]);
      }

      // Outright partial dropouts.
      if (rng.NextFloat() < p)
      {
         for (int h = 0; h < kMaxPartials; ++h)
            if (rng.NextFloat() < 0.15f * s)
               g.partialAmp[h] = 0.0f;
      }

      // Real pitch walk, +/-10 semitones.
      if (rng.NextFloat() < p)
         g.pitchShiftSemitones = std::clamp(g.pitchShiftSemitones + rng.NextRange(-s, s) * 2.5f, -10.0f, 10.0f);

      // Residual reverse.
      if (rng.NextFloat() < p * 0.5f)
         g.reverseResidual = !g.reverseResidual;
   }

   // -------------------------------------------------------------- Render --
   void Render(const Analysis& analysis, const Genome& genome, std::vector<float>& out,
               const std::atomic<bool>* abort, std::vector<float>* outR)
   {
      out.assign(std::max(0, analysis.sourceLen), 0.0f);
      if (outR) outR->assign(std::max(0, analysis.sourceLen), 0.0f);
      if (!analysis.valid || analysis.sourceLen <= 0)
         return;

#ifdef INFINITE_RUST_KERNELS
      {
         InfiniteRust::RustMolderAnalysisView view{};
         view.source_sr = analysis.sourceSR;
         view.source_len = analysis.sourceLen;
         view.hop = analysis.hop;
         view.num_frames = analysis.numFrames;
         view.num_partials = analysis.numPartials;
         view.peak_frame = analysis.peakFrame;
         view.global_f0 = analysis.globalF0;
         view.valid = analysis.valid;
         view.frame_f0 = analysis.frameF0.data();
         view.partial_amp = analysis.partialAmp.data();
         view.partial_freq = analysis.partialFreq.data();
         view.seed_phase = analysis.seedPhase;
         view.envelope_freq = analysis.envelopeFreq;
         view.envelope_amp = analysis.envelopeAmp;
         view.residual_steady = analysis.residualSteady.data();
         view.residual_transient = analysis.residualTransient.data();
         for (int b = 0; b < kNumBands; ++b)
            view.residual_bands[b] = analysis.residualBand[b].empty() ? nullptr : analysis.residualBand[b].data();

         InfiniteRust::RustMolderGenome rg{};
         for (int i = 0; i < kMaxPartials; ++i) rg.partial_amp[i] = genome.partialAmp[i];
         for (int i = 0; i < kNumBands; ++i) rg.band_amp[i] = genome.bandAmp[i];
         rg.noise_amount = genome.noiseAmount;
         rg.transient_amount = genome.transientAmount;
         rg.tonal_amount = genome.tonalAmount;
         rg.attack_scale = genome.attackScale;
         rg.decay_scale = genome.decayScale;
         rg.decay_tilt = genome.decayTilt;
         rg.brightness_tilt = genome.brightnessTilt;
         rg.inharmonicity = genome.inharmonicity;
         rg.harmonic_stretch = genome.harmonicStretch;
         rg.pitch_shift_semitones = genome.pitchShiftSemitones;
         rg.reverse_residual = genome.reverseResidual;

         auto abortCb = [](const void* ctx) -> bool {
            const auto* flag = static_cast<const std::atomic<bool>*>(ctx);
            return flag && flag->load(std::memory_order_relaxed);
         };
         if (InfiniteRust::infinite_molder_render(&view, &rg, out.data(), outR ? outR->data() : nullptr,
                                                  abort ? +abortCb : nullptr, abort))
            return;
      }
#endif

      const int len = analysis.sourceLen;
      const double sr = analysis.sourceSR;
      const int hop = analysis.hop;
      const int numFrames = analysis.numFrames;
      const int numPartials = analysis.numPartials;

      // ---- time-warp curve: output-time fraction -> source sample -------
      // Monotonic and length-preserving: linear ramp to the pivot (the
      // analysed peak frame), then a decay-shaped ramp to the end. Building
      // it as an explicit curve (rather than the naive per-segment formula)
      // is what keeps the read position from running off the buffer at low
      // decayScale.
      constexpr int kCurvePoints = 2049;
      std::vector<float> warpCurve(kCurvePoints);
      {
         const float sourcePivot = std::clamp((float)(analysis.peakFrame * hop), 0.0f, (float)(len - 1));
         const float attackScale = std::clamp(genome.attackScale, 0.25f, 4.0f);
         const float decayScale = std::clamp(genome.decayScale, 0.1f, 4.0f);
         // Must divide by the SAME span (len-1) the post-pivot segment below
         // uses, or the two segments' slopes don't cancel to an exact
         // identity at attackScale==decayScale==1 - the mismatch is worst
         // (and was caught by INFINITE_MOLDERTEST) when the pivot sits near
         // either end of the buffer.
         float pivotSourceFrac = sourcePivot / (float)std::max(1, len - 1);
         // Wide bounds, not a musical clamp: at attackScale==1 (baseline)
         // this must never actually clip pivotSourceFrac (which is always
         // in [0,1] by construction) - a tight clamp here broke exact
         // reconstruction whenever the analysed peak-energy frame happened
         // to sit near either end of the buffer. It only guards the
         // genuine divide-by-near-zero case at extreme attackScale.
         float outputPivotFrac = std::clamp(pivotSourceFrac / attackScale, 0.001f, 0.999f);

         for (int i = 0; i < kCurvePoints; ++i)
         {
            const float u = (float)i / (float)(kCurvePoints - 1);
            float sourceTime;
            if (u <= outputPivotFrac)
            {
               sourceTime = (u / std::max(1e-6f, outputPivotFrac)) * sourcePivot;
            }
            else
            {
               const float v = (u - outputPivotFrac) / std::max(1e-6f, 1.0f - outputPivotFrac);
               sourceTime = sourcePivot + powf(v, decayScale) * ((float)(len - 1) - sourcePivot);
            }
            warpCurve[i] = std::clamp(sourceTime, 0.0f, (float)(len - 1));
         }
      }

      // Spectral envelope lookup table (sorted by frequency) for formant
      // preservation across pitch shift (4e).
      std::vector<std::pair<float, float>> envelope;
      envelope.reserve(numPartials);
      for (int h = 0; h < numPartials; ++h)
         if (analysis.envelopeAmp[h] > 1e-6f)
            envelope.emplace_back(analysis.envelopeFreq[h], analysis.envelopeAmp[h]);
      std::sort(envelope.begin(), envelope.end());
      auto EnvelopeAt = [&](float freqHz) -> float
      {
         if (envelope.empty())
            return 1.0f;
         if (freqHz <= envelope.front().first)
            return envelope.front().second;
         if (freqHz >= envelope.back().first)
            return envelope.back().second;
         auto it = std::lower_bound(envelope.begin(), envelope.end(), std::make_pair(freqHz, 0.0f));
         const auto& hi = *it;
         const auto& lo = *(it - 1);
         const float t = (hi.first - lo.first) > 1e-6f ? (freqHz - lo.first) / (hi.first - lo.first) : 0.0f;
         return lo.second + (hi.second - lo.second) * t;
      };

      // ---- compact active partials with ALL loop-invariant terms hoisted ---
      const float pitchRatio = powf(2.0f, genome.pitchShiftSemitones / 12.0f);
      const float stretchExp = std::clamp(genome.harmonicStretch, 0.8f, 1.2f);
      const float inharmMul = 1.0f + std::clamp(genome.inharmonicity, 0.0f, 3.0f);
      const float twoPiOverSr = kTwoPi / (float)sr;

      // Active partial tables (padded to multiple of 4 for 4-wide SIMD CosPiF4).
      int activeMap[kMaxPartials];
      alignas(16) float pGain[kMaxPartials] = {};
      alignas(16) float pGainL[kMaxPartials] = {};
      alignas(16) float pGainR[kMaxPartials] = {};
      alignas(16) float pHarmBase[kMaxPartials] = {};
      alignas(16) float pHarmShaped[kMaxPartials] = {};
      alignas(16) float pPhaseIncMulL[kMaxPartials] = {};
      alignas(16) float pPhaseIncMulR[kMaxPartials] = {};
      alignas(16) float phaseL[kMaxPartials] = {};
      alignas(16) float phaseR[kMaxPartials] = {};
      int numActive = 0;

      for (int h = 0; h < numPartials; ++h)
      {
         if (genome.partialAmp[h] < 1e-4f || analysis.envelopeAmp[h] < 1e-5f)
            continue;
         const float envAmpAtBase = analysis.envelopeAmp[h];
         const float envFreqAtBase = analysis.envelopeFreq[h] > 0.0f ? analysis.envelopeFreq[h] : analysis.globalF0 * (float)(h + 1);
         const float formant = EnvelopeAt(envFreqAtBase * pitchRatio) / std::max(1e-6f, envAmpAtBase);
         const float octavesFromBase = log2f(std::max(1.0f, (float)(h + 1)));
         const float tiltGain = powf(2.0f, genome.brightnessTilt * octavesFromBase * 0.15f);
         const float gain = genome.partialAmp[h] * genome.tonalAmount * formant * tiltGain;
         const float harmBase = (float)(h + 1);
         const float detuneRatio = (h % 2 == 0) ? 1.00173461f : 0.99826716f;
         const float panL = (h % 2 == 0) ? 1.0f : 0.75f;
         const float panR = (h % 2 == 0) ? 0.75f : 1.0f;

         const int a = numActive++;
         activeMap[a] = h;
         pGain[a] = gain;
         pGainL[a] = gain * panL;
         pGainR[a] = gain * panR;
         pHarmBase[a] = harmBase;
         pHarmShaped[a] = powf(harmBase, stretchExp);
         pPhaseIncMulL[a] = twoPiOverSr * detuneRatio;
         pPhaseIncMulR[a] = twoPiOverSr / detuneRatio;
         phaseL[a] = analysis.seedPhase[h];
         phaseR[a] = analysis.seedPhase[h];
      }

      // Pre-pack active band EQ deltas so the inner sample loop skips unity bands.
      int activeBands[kNumBands];
      float activeBandDelta[kNumBands];
      int numActiveBands = 0;
      for (int b = 0; b < kNumBands; ++b)
      {
         const float delta = genome.bandAmp[b] - 1.0f;
         if (std::fabs(delta) >= 1e-4f)
         {
            activeBands[numActiveBands] = b;
            activeBandDelta[numActiveBands] = delta;
            numActiveBands++;
         }
      }

      const bool stereo = (outR != nullptr);
      const float nyquist = (float)(0.45 * sr);
      const bool reverseRes = genome.reverseResidual;
      const float invHop = 1.0f / (float)hop;
      const float warpScale = (float)(kCurvePoints - 1) / (float)std::max(1, len - 1);
      const float* warpPtr = warpCurve.data();
      const float* frameF0Ptr = analysis.frameF0.data();
      const float* pAmpPtr = analysis.partialAmp.data();
      const float* pFreqPtr = analysis.partialFreq.data();
      const float* resSteadyPtr = analysis.residualSteady.data();
      const float* resTransPtr = analysis.residualTransient.data();
      float* outLPtr = out.data();
      float* outRPtr = stereo ? outR->data() : nullptr;

      constexpr int kAbortCheckEvery = 8192;
      using VoiceSimd::F4;

      alignas(16) float tmpAmpL[kMaxPartials];
      alignas(16) float tmpAmpR[kMaxPartials];
      alignas(16) float tmpPhL[kMaxPartials];
      alignas(16) float tmpPhR[kMaxPartials];

      for (int i = 0; i < len; ++i)
      {
         if ((i & (kAbortCheckEvery - 1)) == 0 && Aborted(abort))
            return;

         const float pos = (float)i * warpScale;
         const int w0 = std::min((int)pos, kCurvePoints - 2);
         const float srcTime = warpPtr[w0] + (warpPtr[w0 + 1] - warpPtr[w0]) * (pos - (float)w0);

         const float framePos = srcTime * invHop;
         const int f0i = std::clamp((int)framePos, 0, numFrames - 1);
         const int f1i = std::min(f0i + 1, numFrames - 1);
         const float frac = framePos - (float)f0i;

         const float f0Now = frameF0Ptr[f0i] + (frameF0Ptr[f1i] - frameF0Ptr[f0i]) * frac;
         const float* ampRow0 = pAmpPtr + (size_t)f0i * kMaxPartials;
         const float* ampRow1 = pAmpPtr + (size_t)f1i * kMaxPartials;
         const float* freqRow0 = pFreqPtr + (size_t)f0i * kMaxPartials;
         const float* freqRow1 = pFreqPtr + (size_t)f1i * kMaxPartials;

         float tonalSample = 0.0f;
         float tonalSampleR = 0.0f;

         if (!stereo)
         {
            int nLive = 0;
            for (int a = 0; a < numActive; ++a)
            {
               const int h = activeMap[a];
               const float amp = ampRow0[h] + (ampRow1[h] - ampRow0[h]) * frac;
               if (amp < 1e-6f)
                  continue;
               const float measuredFreq = freqRow0[h] + (freqRow1[h] - freqRow0[h]) * frac;
               const float freq = (f0Now * pHarmShaped[a] + inharmMul * (measuredFreq - f0Now * pHarmBase[a])) * pitchRatio;
               if (freq >= nyquist || freq <= 0.0f)
                  continue;
               float ph = phaseL[a] + freq * twoPiOverSr;
               if (ph > kPi) ph -= kTwoPi;
               phaseL[a] = ph;
               tmpAmpL[nLive] = amp * pGain[a];
               tmpPhL[nLive] = ph;
               nLive++;
            }
            F4 acc(0.0f);
            int k = 0;
            for (; k + 3 < nLive; k += 4)
               acc += F4::Load(tmpAmpL + k) * CosPiF4(F4::Load(tmpPhL + k));
            tonalSample = HorizontalSum(acc);
            for (; k < nLive; ++k)
               tonalSample += tmpAmpL[k] * cosf(tmpPhL[k]);
         }
         else
         {
            int nLive = 0;
            for (int a = 0; a < numActive; ++a)
            {
               const int h = activeMap[a];
               const float amp = ampRow0[h] + (ampRow1[h] - ampRow0[h]) * frac;
               if (amp < 1e-6f)
                  continue;
               const float measuredFreq = freqRow0[h] + (freqRow1[h] - freqRow0[h]) * frac;
               const float freq = (f0Now * pHarmShaped[a] + inharmMul * (measuredFreq - f0Now * pHarmBase[a])) * pitchRatio;
               if (freq >= nyquist || freq <= 0.0f)
                  continue;
               float phL = phaseL[a] + freq * pPhaseIncMulL[a];
               if (phL > kPi) phL -= kTwoPi;
               phaseL[a] = phL;
               float phR = phaseR[a] + freq * pPhaseIncMulR[a];
               if (phR > kPi) phR -= kTwoPi;
               phaseR[a] = phR;
               tmpAmpL[nLive] = amp * pGainL[a];
               tmpAmpR[nLive] = amp * pGainR[a];
               tmpPhL[nLive] = phL;
               tmpPhR[nLive] = phR;
               nLive++;
            }
            F4 accL(0.0f), accR(0.0f);
            int k = 0;
            for (; k + 3 < nLive; k += 4)
            {
               accL += F4::Load(tmpAmpL + k) * CosPiF4(F4::Load(tmpPhL + k));
               accR += F4::Load(tmpAmpR + k) * CosPiF4(F4::Load(tmpPhR + k));
            }
            tonalSample = HorizontalSum(accL);
            tonalSampleR = HorizontalSum(accR);
            for (; k < nLive; ++k)
            {
               tonalSample += tmpAmpL[k] * cosf(tmpPhL[k]);
               tonalSampleR += tmpAmpR[k] * cosf(tmpPhR[k]);
            }
         }

         const int srcFloor = (int)srcTime;
         const float srcFrac = srcTime - (float)srcFloor;
         const int srcIdx = reverseRes ? (len - 1) - srcFloor : srcFloor;
         const int i0 = std::clamp(srcIdx, 0, len - 1);
         const int i1 = std::clamp(srcIdx + 1, 0, len - 1);

         const float steady = (resSteadyPtr[i0] + (resSteadyPtr[i1] - resSteadyPtr[i0]) * srcFrac) * genome.noiseAmount;
         const float transient = (resTransPtr[i0] + (resTransPtr[i1] - resTransPtr[i0]) * srcFrac) * genome.transientAmount;
         float residualSample = steady + transient;

         for (int bi = 0; bi < numActiveBands; ++bi)
         {
            const float* bp = analysis.residualBand[activeBands[bi]].data();
            const float bandVal = bp[i0] + (bp[i1] - bp[i0]) * srcFrac;
            residualSample += bandVal * activeBandDelta[bi];
         }

         outLPtr[i] = tonalSample + residualSample;
         if (stereo)
            outRPtr[i] = tonalSampleR + residualSample;
      }
   }
}
