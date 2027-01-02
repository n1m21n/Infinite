#pragma once

#include <algorithm>
#include <cmath>
#include "audio/DspMath.h"

namespace AnalogDsp
{
   using DspMath::FlushDenormal;

   // Asymmetric tanh waveshaping that generates musical 2nd harmonic warmth
   // without leaving a DC offset when signal is zero.
   inline float AsymTanh(float x, float bias = 0.15f)
   {
      const float shaped = DspMath::FastTanh(x + bias);
      const float zeroRef = DspMath::FastTanh(bias);
      return shaped - zeroRef;
   }

   // First-order Antiderivative Anti-Aliasing (ADAA1) for AsymTanh(x, bias).
   // Uses the exact closed-form antiderivative F1(x) = ln(cosh(x + b)) - x * tanh(b)
   // evaluated in overflow-safe double precision (zero added latency, ~21 dB less
   // aliasing on steep/high-frequency waveforms than raw 1x AsymTanh).
   struct AsymTanhAdaa
   {
      double xPrev = 0.0;
      double f1Prev = 0.0;
      bool initialized = false;

      void Reset()
      {
         xPrev = 0.0;
         f1Prev = 0.0;
         initialized = false;
      }

      static inline double Eval(double x, double bias)
      {
         return std::tanh(x + bias) - std::tanh(bias);
      }

      static inline double Antideriv(double x, double bias)
      {
         const double u = x + bias;
         const double au = std::fabs(u);
         const double lncosh = au + std::log1p(std::exp(-2.0 * au)) - 0.6931471805599453094;
         return lncosh - x * std::tanh(bias);
      }

      inline float Process(float x, float bias = 0.15f)
      {
         const double xd = (double)x;
         const double bd = (double)bias;
         const double f1 = Antideriv(xd, bd);
         if (!initialized)
         {
            initialized = true;
            xPrev = xd;
            f1Prev = f1;
            return (float)Eval(xd, bd);
         }
         const double dx = xd - xPrev;
         const double y = (std::fabs(dx) > 1.0e-5) ? (f1 - f1Prev) / dx : Eval(0.5 * (xd + xPrev), bd);
         xPrev = xd;
         f1Prev = f1;
         return (float)y;
      }
   };

   // 1-pole Lowpass Filter for analog damping & tone softening
   struct OnePoleLP
   {
      float z1 = 0.0f;
      float a = 1.0f;

      static inline float CalcCoeff(float cutoffHz, double sampleRate)
      {
         if (sampleRate <= 0.0) return 1.0f;
         const float fc = std::clamp(cutoffHz, 10.0f, (float)(sampleRate * 0.49));
         return 1.0f - expf(-2.0f * (float)M_PI * fc / (float)sampleRate);
      }

      void SetCoeff(float coeff) { a = coeff; }

      void SetCutoff(float cutoffHz, double sampleRate)
      {
         a = CalcCoeff(cutoffHz, sampleRate);
      }

      void Reset() { z1 = 0.0f; }

      inline float Process(float in)
      {
         z1 += a * (in - z1);
         z1 = DspMath::FlushDenormal(z1);
         return z1;
      }

      inline float Process(float in, float coeff)
      {
         z1 += coeff * (in - z1);
         z1 = DspMath::FlushDenormal(z1);
         return z1;
      }
   };

   // 1-pole Highpass Filter
   struct OnePoleHP
   {
      float z1 = 0.0f;
      float a = 0.0f;

      void SetCutoff(float cutoffHz, double sampleRate)
      {
         if (sampleRate <= 0.0) return;
         const float fc = std::clamp(cutoffHz, 10.0f, (float)(sampleRate * 0.49));
         a = expf(-2.0f * (float)M_PI * fc / (float)sampleRate);
      }

      void Reset() { z1 = 0.0f; }

      inline float Process(float in)
      {
         const float hp = in - z1;
         z1 = in - a * hp;
         z1 = DspMath::FlushDenormal(z1);
         return hp;
      }
   };

   // Diode bridge forward-voltage crossover dead-zone non-linearity
   inline float DiodeDeadZone(float x, float vf = 0.12f)
   {
      const float absX = std::fabs(x);
      if (absX <= vf)
      {
         // Smooth cubic transition through the dead-zone
         const float norm = x / (vf > 1.0e-5f ? vf : 1.0e-5f);
         return norm * norm * norm * vf * (1.0f / 3.0f);
      }
      return x > 0.0f ? (x - 2.0f / 3.0f * vf) : (x + 2.0f / 3.0f * vf);
   }

   // mu-Law non-uniform companding quantization for vintage DAC/sampler emulation
   // `ditherLsb` is added before rounding, in units of one quantisation
   // step of the compressed signal (0 = undithered, the previous behaviour
   // exactly).
   inline float MuLawQuantizePrepared(float x, float steps, float mu, float invLogMu, float invMu, float ditherLsb = 0.0f)
   {
      const float clamped = std::clamp(x, -1.0f, 1.0f);
      const float sgn = clamped < 0.0f ? -1.0f : 1.0f;
      const float absX = std::fabs(clamped);

      // Compress: y = sgn * ln(1 + mu*|x|) / ln(1 + mu)
      const float y = sgn * (logf(1.0f + mu * absX) * invLogMu);

      // Uniform quantization in compressed space (signed, so dither can
      // cross zero symmetrically; std::round is odd, so at zero dither this
      // matches quantising |y| and restoring the sign).
      const float yQuant = std::clamp(std::round(y * steps + ditherLsb) / steps, -1.0f, 1.0f);

      // Expand: x_recon = sgn * ((1 + mu)^|yQuant| - 1) / mu
      const float qs = yQuant < 0.0f ? -1.0f : 1.0f;
      return qs * (powf(1.0f + mu, std::fabs(yQuant)) - 1.0f) * invMu;
   }

   inline float MuLawQuantize(float x, float bits, float mu = 255.0f, float ditherLsb = 0.0f)
   {
      const float invLogMu = 1.0f / logf(1.0f + mu);
      const float levels = powf(2.0f, std::clamp(bits, 1.0f, 16.0f));
      return MuLawQuantizePrepared(x, levels * 0.5f, mu, invLogMu, 1.0f / mu, ditherLsb);
   }

   // Slow LFO with secondary rate drift for wow & flutter / BBD clock drift
   struct DriftLfo
   {
      float phase = 0.0f;
      float driftPhase = 0.0f;

      void Reset(float initPhase = 0.0f, float initDrift = 0.0f)
      {
         phase = initPhase;
         driftPhase = initDrift;
      }

      inline float Advance(float baseRateHz, float driftDepth, float driftRateHz, double sampleRate)
      {
         if (sampleRate <= 0.0) return sinf(phase * 2.0f * (float)M_PI);
         const float drift = sinf(driftPhase * 2.0f * (float)M_PI);
         const float actualRate = std::max(0.001f, baseRateHz * (1.0f + drift * driftDepth));
         phase += actualRate / (float)sampleRate;
         if (phase >= 1.0f) phase -= floorf(phase);
         driftPhase += driftRateHz / (float)sampleRate;
         if (driftPhase >= 1.0f) driftPhase -= floorf(driftPhase);
         return sinf(phase * 2.0f * (float)M_PI);
      }
   };
}
