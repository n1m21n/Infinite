#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "audio/PhaseShape.h"
#include "audio/SynthModes.h"
#include "audio/Wavetable.h"
#include "audio/dsp/PortableFft.h"

// Band-limited warped-cycle synthesis for WavetableSynthCore's static
// phase-domain warps (Sync, Formant, Bend+/-, Asym+/-, Mirror, Pinch, Skew,
// Quantize).
//
// Why this exists instead of relying on read-speed mip + BLEP/BLAMP alone:
//   - asym+ (p^(4^-a)) has an unbounded slope (cusp) at p = 0, so neither a
//     read-speed mip nor a slope-jump BLAMP can band-limit it (-15 to -16 dB
//     aliasing on 1.75 kHz sine/saw).
//   - pinch has opposite curvature across the wrap (-50 dB sine, -32 dB saw).
//   - skew at high depth compresses the tail up to 50x (-4.8 dB at 100%).
//   - Bright tables under formant/sync/skew/quantize jump across mip levels
//     at breakpoints, producing large false BLEP events (+12.7 dB on saw
//     formant x2.7).
//
// Building one periodic warped cycle via O(N log N) FFT with smooth
// integration near cusps/steep edges and zeroing harmonics strictly above
// Nyquist removes all in-band foldback across every static phase warp.
// Rebuilding happens only when the warp, table position, or harmonic ceiling
// changes, and never more often than once per kXfadeSamples with a smooth
// crossfade so automation and sweeps stay click-free.
//
// Real-time: zero heap allocations after Prepare(). The caller shares one
// RealFft across voices/engines.
namespace WarpedTable
{
   constexpr int kLog2Size = 11;
   constexpr int kSize = 1 << kLog2Size; // 2048: keeps cubic interp images < -100 dB even at low pitch (h~100)
   constexpr int kXfadeSamples = 128; // ~2.67 ms at 48 kHz; smooth and ~4x fewer rebuilds during sweeps

   inline bool SupportsWarpMode(int mode)
   {
      switch (mode)
      {
         case SynthModes::kWarpSync:
         case SynthModes::kWarpFormant:
         case SynthModes::kWarpBendPlus:
         case SynthModes::kWarpBendMinus:
         case SynthModes::kWarpAsymPlus:
         case SynthModes::kWarpAsymMinus:
         case SynthModes::kWarpMirror:
         case SynthModes::kWarpPinch:
         case SynthModes::kWarpSkew:
         case SynthModes::kWarpQuantize:
            return true;
         default:
            return false;
      }
   }

   inline double WarpBlendedRatio(float amount, float ratio)
   {
      return 1.0 + (double)amount * ((double)ratio - 1.0);
   }

   inline int QuantizeSteps(float amount)
   {
      const double inv = 1.0 - (double)amount;
      return 2 + (int)(inv * inv * 62.0);
   }

   // 4-point Catmull-Rom cubic interpolation on a periodic kSize table.
   // Needed because warped waves often boost harmonics near Nyquist where
   // linear interpolation leaves audible foldback (~-55 dB on sync x2.7);
   // cubic drops that below -90..-135 dB.
   inline float SampleCubic(const float* tab, double phase01)
   {
      const double x = std::isfinite(phase01) ? phase01 * (double)kSize : 0.0;
      const double f = std::floor(x);
      const float t = (float)(x - f);
      const int i1 = (int)(int64_t)f & (kSize - 1);
      const int i0 = (i1 - 1) & (kSize - 1);
      const int i2 = (i1 + 1) & (kSize - 1);
      const int i3 = (i1 + 2) & (kSize - 1);
      const float y0 = tab[i0], y1 = tab[i1], y2 = tab[i2], y3 = tab[i3];
      const float c0 = y1;
      const float c1 = 0.5f * (y2 - y0);
      const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
      const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
      return ((c3 * t + c2) * t + c1) * t + c0;
   }

   // Builds one strictly band-limited periodic cycle containing harmonics
   // 0..maxH (inclusive, maxH <= kSize/2 - 1). Caller supplies scratch buffers
   // of size kSize/2 (re, im) and an already-prepared RealFft(kLog2Size).
   // Mode constants (pow(4, a), ratios, knees, step count) are hoisted outside
   // the loop, and supersampling runs only on cusp/knee/wrap bins so sweeps
   // stay cheap while eliminating aliasing on bright tables and hard cusps.
   inline void BuildCycle(PortableFft::RealFft& fft, float* re, float* im,
                          int table, int frameLo, int frameHi, float frameFrac,
                          int mode, float amount, float ratio, int maxH,
                          float* outTable)
   {
      const float* lo = Wavetable::Frame(table, frameLo, 0);
      const float* hi = Wavetable::Frame(table, frameHi, 0);
      const double a = std::isfinite(amount) ? (double)std::clamp(amount, 0.0f, 1.0f) : 0.0;
      const float safeRatio = std::isfinite(ratio) ? ratio : 1.0f;
      const float safeFrac = std::isfinite(frameFrac) ? std::clamp(frameFrac, 0.0f, 1.0f) : 0.0f;
      auto sample = [&](double u) -> float {
         return Wavetable::Sample(lo, hi, safeFrac, u);
      };
      constexpr double kInvN = 1.0 / (double)kSize;

      switch (mode)
      {
         case SynthModes::kWarpAsymPlus:
         {
            // u = p^e (e = 4^-a in [0.25, 1)) has unbounded slope at p = 0.
            // Integrate in u near the cusp (p = u^invE, dp = invE * u^(invE-1) du)
            // so the integrand is smooth even inside [0, 1/kSize].
            const double e = std::pow(4.0, -a);
            const double invE = 1.0 / e;
            for (int i = 0; i < kSize; i++)
            {
               const double p0 = (double)i * kInvN;
               const double p1 = (double)(i + 1) * kInvN;
               if (p0 < 0.0625)
               {
                  const double u0 = std::pow(p0, e);
                  const double u1 = std::pow(p1, e);
                  constexpr int kSub = 8;
                  const double du = (u1 - u0) / kSub;
                  double acc = 0.0;
                  for (int s = 0; s < kSub; s++)
                  {
                     const double u = u0 + (s + 0.5) * du;
                     acc += (double)sample(u) * invE * std::pow(u, invE - 1.0) * du;
                  }
                  outTable[i] = (float)(acc * (double)kSize);
               }
               else
               {
                  outTable[i] = sample(std::pow(p0 + 0.5 * kInvN, e));
               }
            }
            break;
         }

         case SynthModes::kWarpAsymMinus:
         {
            const double e = std::pow(4.0, a);
            for (int i = 0; i < kSize; i++)
               outTable[i] = sample(std::pow(((double)i + 0.5) * kInvN, e));
            break;
         }

         case SynthModes::kWarpBendPlus:
            for (int i = 0; i < kSize; i++)
            {
               const double p = ((double)i + 0.5) * kInvN;
               outTable[i] = sample(p + a * p * (1.0 - p));
            }
            break;

         case SynthModes::kWarpBendMinus:
            for (int i = 0; i < kSize; i++)
            {
               const double p = ((double)i + 0.5) * kInvN;
               outTable[i] = sample(p - a * p * (1.0 - p));
            }
            break;

         case SynthModes::kWarpMirror:
            for (int i = 0; i < kSize; i++)
            {
               const double p = ((double)i + 0.5) * kInvN;
               const double m = 1.0 - std::fabs(2.0 * p - 1.0);
               outTable[i] = sample(p + (m - p) * a);
            }
            break;

         case SynthModes::kWarpPinch:
         {
            const double e = std::pow(4.0, a);
            for (int i = 0; i < kSize; i++)
            {
               const double p = ((double)i + 0.5) * kInvN;
               const double x = 2.0 * p - 1.0;
               const double y = x < 0.0 ? -std::pow(-x, e) : std::pow(x, e);
               outTable[i] = sample(0.5 * (y + 1.0));
            }
            break;
         }

         case SynthModes::kWarpSkew:
         {
            const double knee = 0.5 + 0.49 * a;
            const double slope1 = 0.5 / knee;
            const double slope2 = 0.5 / (1.0 - knee);
            for (int i = 0; i < kSize; i++)
            {
               const double p0 = (double)i * kInvN;
               const double p1 = (double)(i + 1) * kInvN;
               if (p1 <= knee)
               {
                  outTable[i] = sample((p0 + 0.5 * kInvN) * slope1);
               }
               else
               {
                  double acc = 0.0;
                  if (p0 < knee)
                  {
                     const double w1 = knee - p0;
                     acc += (double)sample((p0 + 0.5 * w1) * slope1) * w1;
                  }
                  const double s0 = std::max(p0, knee);
                  const double w2 = p1 - s0;
                  constexpr int kSub = 8;
                  const double sd = w2 / kSub;
                  for (int s = 0; s < kSub; s++)
                     acc += (double)sample(0.5 + (s0 + (s + 0.5) * sd - knee) * slope2) * sd;
                  outTable[i] = (float)(acc * (double)kSize);
               }
            }
            break;
         }

         case SynthModes::kWarpSync:
         {
            const double r = std::clamp(WarpBlendedRatio((float)a, safeRatio), 0.25, 64.0);
            for (int i = 0; i < kSize; i++)
            {
               const double p0 = (double)i * kInvN;
               const double p1 = (double)(i + 1) * kInvN;
               const double q0 = p0 * r;
               const double q1 = p1 * r;
               if (r > 1.0 && std::floor(q0) != std::floor(q1))
               {
                  constexpr int kSub = 8;
                  const double sd = (q1 - q0) / kSub;
                  double acc = 0.0;
                  for (int s = 0; s < kSub; s++)
                  {
                     const double q = q0 + (s + 0.5) * sd;
                     acc += (double)sample(q - std::floor(q));
                  }
                  outTable[i] = (float)(acc / kSub);
               }
               else
               {
                  const double q = 0.5 * (q0 + q1);
                  outTable[i] = sample(q - std::floor(q));
               }
            }
            break;
         }

         case SynthModes::kWarpFormant:
         {
            const double r = std::clamp(WarpBlendedRatio((float)a, safeRatio), 1.0, 64.0);
            const double knee = 1.0 / r;
            const float endVal = sample(1.0);
            for (int i = 0; i < kSize; i++)
            {
               const double p0 = (double)i * kInvN;
               const double p1 = (double)(i + 1) * kInvN;
               if (p0 >= knee)
               {
                  outTable[i] = endVal;
               }
               else if (p1 > knee)
               {
                  const double w1 = knee - p0;
                  constexpr int kSub = 4;
                  double acc = 0.0;
                  for (int s = 0; s < kSub; s++)
                     acc += (double)sample((p0 + (s + 0.5) * (w1 / kSub)) * r) * (w1 / kSub);
                  acc += (double)endVal * (p1 - knee);
                  outTable[i] = (float)(acc * (double)kSize);
               }
               else
               {
                  outTable[i] = sample((p0 + 0.5 * kInvN) * r);
               }
            }
            break;
         }

         case SynthModes::kWarpQuantize:
         {
            const double steps = (double)QuantizeSteps(amount);
            const double invSteps = 1.0 / steps;
            for (int i = 0; i < kSize; i++)
            {
               const double p0 = (double)i * kInvN;
               const double p1 = (double)(i + 1) * kInvN;
               if (std::floor(p0 * steps) != std::floor(p1 * steps))
               {
                  constexpr int kSub = 8;
                  const double sd = kInvN / kSub;
                  double acc = 0.0;
                  for (int s = 0; s < kSub; s++)
                  {
                     const double p = p0 + (s + 0.5) * sd;
                     const double q = std::floor(p * steps) * invSteps;
                     acc += (double)sample(p + (q - p) * a);
                  }
                  outTable[i] = (float)(acc / kSub);
               }
               else
               {
                  const double p = p0 + 0.5 * kInvN;
                  const double q = std::floor(p * steps) * invSteps;
                  outTable[i] = sample(p + (q - p) * a);
               }
            }
            break;
         }

         default:
            for (int i = 0; i < kSize; i++)
               outTable[i] = sample(((double)i + 0.5) * kInvN);
            break;
      }

      fft.Forward(outTable, kLog2Size, re, im);

      // PortableFft::Forward outputs 2*X_k and Inverse expects X_k scaled to
      // yield N*x, so multiplying every kept bin by 0.5 / N round-trips cleanly.
      const int clampedMaxH = std::clamp(maxH, 1, kSize / 2 - 1);
      constexpr float kScale = 0.5f / (float)kSize;
      re[0] *= kScale;
      im[0] = 0.0f; // drop Nyquist bin strictly
      for (int k = 1; k <= clampedMaxH; k++)
      {
         re[k] *= kScale;
         im[k] *= kScale;
      }
      for (int k = clampedMaxH + 1; k < kSize / 2; k++)
      {
         re[k] = 0.0f;
         im[k] = 0.0f;
      }

      fft.Inverse(re, im, kLog2Size, outTable);
   }

   // Per-EngineState cache: keeps the current band-limited cycle plus the
   // previous cycle for click-free crossfading when parameters or pitch move.
   struct Cache
   {
      float cur[kSize] = {};
      float prev[kSize] = {};
      int table = -1;
      int frameLo = -1;
      int frameHi = -1;
      float frameFrac = -1.0f;
      int mode = -1;
      float amount = -1.0f;
      float ratio = -1.0f;
      int maxH = 0;
      int xfadePos = kXfadeSamples;
      int cooldown = 0;
      bool valid = false;

      void Reset()
      {
         table = -1;
         frameLo = -1;
         frameHi = -1;
         frameFrac = -1.0f;
         mode = -1;
         amount = -1.0f;
         ratio = -1.0f;
         maxH = 0;
         xfadePos = kXfadeSamples;
         cooldown = 0;
         valid = false;
      }

      void Update(PortableFft::RealFft& fft, float* re, float* im,
                  int newTable, int newFrameLo, int newFrameHi, float newFrameFrac,
                  int newMode, float newAmount, float newRatio, double maxAbsInc)
      {
         if (cooldown > 0)
            cooldown--;

         // Choose the highest harmonic safely below Nyquist. Use a small
         // hysteresis window (0.41..0.49) so vibrato doesn't trigger needless
         // rebuilds while keeping everything below 20 kHz audible at 48 kHz.
         const double inc = std::isfinite(maxAbsInc) ? std::max(maxAbsInc, 1.0e-6) : 1.0e-6;
         const int targetMaxH = std::clamp((int)std::floor(0.45 / inc), 1, kSize / 2 - 1);
         const bool mipOk = valid && (double)maxH * inc <= 0.49 &&
                            (maxH == kSize / 2 - 1 || (double)maxH * inc >= 0.41);

         const bool sameShape = valid &&
                                table == newTable &&
                                frameLo == newFrameLo &&
                                frameHi == newFrameHi &&
                                std::fabs(frameFrac - newFrameFrac) < 1.0e-4f &&
                                mode == newMode &&
                                std::fabs(amount - newAmount) < 1.0e-4f &&
                                (!SynthModes::WarpUsesRatio(newMode) || std::fabs(ratio - newRatio) < 1.0e-4f);

         if (sameShape && mipOk)
            return;

         // Don't rebuild faster than once per crossfade window while valid.
         // Exception: if the harmonic ceiling would cross Nyquist, rebuild
         // right away to stay strictly alias-free.
         const bool overNyquist = valid && (double)maxH * inc > 0.495;
         if (valid && cooldown > 0 && !overNyquist)
            return;

         const int nextMaxH = (!valid || !mipOk) ? targetMaxH : maxH;
         if (valid)
         {
            std::copy(cur, cur + kSize, prev);
            xfadePos = 0;
         }
         else
         {
            xfadePos = kXfadeSamples;
         }

         BuildCycle(fft, re, im, newTable, newFrameLo, newFrameHi, newFrameFrac,
                    newMode, newAmount, newRatio, nextMaxH, cur);

         table = newTable;
         frameLo = newFrameLo;
         frameHi = newFrameHi;
         frameFrac = newFrameFrac;
         mode = newMode;
         amount = newAmount;
         ratio = newRatio;
         maxH = nextMaxH;
         cooldown = kXfadeSamples;
         valid = true;
      }

      float Read(double phase01) const
      {
         // Each entry cur[i] is the average over [i/kSize, (i+1)/kSize),
         // centered at (i + 0.5)/kSize. Shift by half a bin so phase 0 stays
         // aligned with the unwarped table.
         const double aligned = phase01 - 0.5 / (double)kSize;
         const float c = SampleCubic(cur, aligned);
         if (xfadePos >= kXfadeSamples)
            return c;
         const float a = (float)xfadePos / (float)kXfadeSamples;
         const float p = SampleCubic(prev, aligned);
         return p + (c - p) * a;
      }

      void AdvanceFade()
      {
         if (xfadePos < kXfadeSamples)
            xfadePos++;
      }
   };
}
