#pragma once

#include "audio/FpContract.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>

// Header-only DSP building blocks shared by every audio node. Each piece is
// implemented directly from its primary reference (cited per-function below)
// rather than copied from any existing synth engine's source. Everything
// here is audio-thread-safe: no allocation, no locks, no syscalls - plain
// arithmetic and state structs only.
namespace DspMath
{
   // ---------------------------------------------------------------- OnePole
   // Exponential one-pole smoother: current moves toward target by a fixed
   // fraction each sample, coeff = exp(-1 / (timeConstantSec * sampleRate)).
   // This is the exact formula ParamMailbox::SmoothedValue used inline
   // before this header existed; factored out here so there's one copy.
   struct OnePole
   {
      float current = 0.0f;
      float coeff = 0.0f; // set via SetTimeConstant
      float lastTimeSec = std::numeric_limits<float>::quiet_NaN();
      double lastSampleRate = std::numeric_limits<double>::quiet_NaN();

      void SetTimeConstant(float timeConstantSec, double sampleRate)
      {
         if (timeConstantSec == lastTimeSec && sampleRate == lastSampleRate)
            return;
         lastTimeSec = timeConstantSec;
         lastSampleRate = sampleRate;
         coeff = (timeConstantSec > 0.0f && sampleRate > 0.0)
            ? expf(-1.0f / (timeConstantSec * (float)sampleRate))
            : 0.0f;
      }

      void SetImmediate(float value) { current = value; }

      float Process(float target)
      {
         // In float the step stops moving once it rounds back to `current`,
         // ~0.5 ulp / (1 - coeff) short of target (hundreds of ulps at 96 kHz
         // with a 5 ms time constant). Harmless for a gain; fatal for a
         // smoothed biquad coefficient, where a 50 Hz band's 1 + a1 + a2 is
         // ~1e-5 and that error moved its response by up to 18 dB. Snap
         // when a step makes no progress.
         const float next = target + (current - target) * coeff;
         current = (next == current) ? target : next;
         return current;
      }
   };

   // One-pole DC blocker (y[n] = x[n] - x[n-1] + R*y[n-1]). R =
   // exp(-2 pi fc / fs) puts the cutoff at kCutoffHz at every sample rate, so
   // it has no audible effect on the signal itself. (Drive's used to be a
   // fixed R = 0.995, which is 35 Hz at 44.1 kHz and 76 Hz at 96 kHz -
   // audibly thinning the bass of everything through it.) Used after Drive's
   // and Wavetable Shaper's asymmetric shapers and as Analog's AC coupling.
   struct DcBlocker
   {
      static constexpr double kCutoffHz = 8.0;

      float prevIn = 0.0f, prevOut = 0.0f;
      float r = (float)std::exp(-2.0 * M_PI * kCutoffHz / 44100.0);

      void SetSampleRate(double sampleRate)
      {
         if (sampleRate > 0.0)
            r = (float)std::exp(-2.0 * M_PI * kCutoffHz / sampleRate);
      }

      void Reset() { prevIn = prevOut = 0.0f; }

      float Process(float x)
      {
         INFINITE_NO_FMA
         const float y = x - prevIn + r * prevOut;
         prevIn = x;
         prevOut = y;
         return y;
      }
   };

   // ------------------------------------------------------------- dB <-> lin
   inline float LinearToDb(float lin)
   {
      return 20.0f * log10f(lin > 1e-9f ? lin : 1e-9f);
   }

   inline float DbToLinear(float db)
   {
      return powf(10.0f, db / 20.0f);
   }

   // sin(2*pi*p) for any p (wrapped to [0, 1) first). Folds to [-pi/2, pi/2]
   // and evaluates an odd degree-9 polynomial: max error 1.9e-7, the same
   // order as sinf's own. Branch-free apart from the wrap, so LFO loops
   // vectorise; replaces a libm sinf per LFO per sample.
   inline float FastSinCycles(float p)
   {
      p -= floorf(p);
      float x = p - 0.5f; // sin(2*pi*p) = -sin(2*pi*x)
      const float half = copysignf(0.5f, x);
      x = fabsf(x) > 0.25f ? half - x : x;
      const float y = x * 6.28318531f;
      const float y2 = y * y;
      const float r = ((((2.5904942e-6f * y2 - 1.9800900e-4f) * y2 + 8.3328998e-3f) * y2 - 0.16666648f) * y2 + 1.0f) * y;
      return -r;
   }

   // DbToLinear with a one-entry memo: powf runs only when the dB value
   // changes, so a settled knob costs one compare per sample. Output is
   // bit-identical to DbToLinear (the NaN start never equals a real key).
   struct DbLinCache
   {
      float db = std::numeric_limits<float>::quiet_NaN();
      float lin = 1.0f;
      float Get(float v)
      {
         if (!(v == db))
         {
            db = v;
            lin = DbToLinear(v);
         }
         return lin;
      }
   };

   // ------------------------------------------------------------- Equal-power pan
   // Quarter-sine-wave law: pan in [-1, 1], 0 = center. Constant total power
   // across the pan range (unlike a linear crossfade).
   inline void EqualPowerPan(float pan, float& leftGain, float& rightGain)
   {
      const float clamped = pan < -1.0f ? -1.0f : (pan > 1.0f ? 1.0f : pan);
      const float angle = (clamped + 1.0f) * (float)M_PI / 4.0f;
      leftGain = cosf(angle);
      rightGain = sinf(angle);
   }

   // -------------------------------------------------------- FlushDenormal
   // Flushes denormal / subnormal floating point numbers to zero to prevent
   // CPU performance stalls in recursive filter & delay feedback loops.
   inline float FlushDenormal(float x)
   {
      return std::fabs(x) < 1.0e-20f ? 0.0f : x;
   }

   // A voice taken for a new note while it still rings stops on a step, which is a click. Take() keeps the level it
   // was cut at and Next() lets that level fall away over about 3 ms, so what is left is a bend and not a step.
   struct StealFade
   {
      float level = 0.0f, k = 0.99f;

      void SetSampleRate(double sampleRate) { k = (float)std::exp(-1.0 / (0.003 * std::max(1.0, sampleRate))); }
      void Reset() { level = 0.0f; }
      void Take(float lastOut) { level += lastOut; }
      float Next()
      {
         const float y = level;
         level = std::fabs(level) < 1e-7f ? 0.0f : level * k;
         return y;
      }
   };

   // A voice's velocity gain, glided over about 3 ms when a new note re-hits a
   // voice that is still sounding, so a different velocity is not a step.
   // While the target holds still the value is exactly the target.
   struct VelGlide
   {
      float value = 0.0f, k = 0.99f;

      void SetSampleRate(double sampleRate) { k = (float)std::exp(-1.0 / (0.003 * std::max(1.0, sampleRate))); }
      void Snap(float target) { value = target; }
      float Next(float target)
      {
         if (value != target)
            value = std::fabs(value - target) < 1e-5f ? target : target + (value - target) * k;
         return value;
      }
   };

   // Soft ceiling: the identity below `knee`, then a tanh shoulder that is C1
   // at the knee and tops out at 1. For a feedback loop or a resonator that
   // must stay bounded without colouring anything at normal levels -
   // bit-identical to no limiter at all while |x| <= knee.
   inline float SoftCeiling(float x, float knee = 0.8f)
   {
      const float a = std::fabs(x);
      if (a <= knee)
         return x;
      const float y = knee + (1.0f - knee) * std::tanh((a - knee) / (1.0f - knee));
      return x < 0.0f ? -y : y;
   }

   // ------------------------------------------------------------- Fast tanh
   // Pade-style rational approximation, x*(27+x*x)/(27+9*x*x), clamped
   // outside +/-3 where the rational form stops tracking tanh (saturates to
   // +/-1 instead, which is the correct limit anyway). Common cheap
   // saturator approximation; max error versus std::tanh is small enough for
   // audio-rate soft clipping and much cheaper than the libm transcendental.
   inline float FastTanh(float x)
   {
      INFINITE_NO_FMA
      if (x < -3.0f)
         return -1.0f;
      if (x > 3.0f)
         return 1.0f;
      const float x2 = x * x;
      return x * (27.0f + x2) / (27.0f + 9.0f * x2);
   }

   // Antiderivative of FastTanh: the rational part x(27+x^2)/(27+9x^2)
   // divides to x/9 + 24x/(9x^2+27), and past |x| = 3 the curve is a flat
   // +-1. Continuous at 3, and even.
   // Range-reduced log(t) for t strictly in [3, 12] (i.e. a^2 + 3 for |a| <= 3).
   // Maps t -> m in (0.707, 1.5] via 1-2 halvings, then evaluates the degree-11
   // atanh series in u = (m - 1) / (m + 1). Max error: 1.3e-10.
   inline double FastLog3to12(double t)
   {
      static constexpr double kLn2 = 0.693147180559945309417232121458;
      int e = 2;
      double m = t * 0.25;
      if (m > 1.4142135623730951)
      {
         m *= 0.5;
         e = 3;
      }
      const double u = (m - 1.0) / (m + 1.0);
      const double u2 = u * u;
      const double p = ((((1.0 / 11.0 * u2 + 1.0 / 9.0) * u2 + 1.0 / 7.0) * u2 + 1.0 / 5.0) * u2 + 1.0 / 3.0) * u2 + 1.0;
      return (double)e * kLn2 + 2.0 * u * p;
   }

   inline double FastTanhAntiderivative(double u)
   {
      static constexpr double kLn9 = 2.197224577336219382790490473845;
      static const double atThree = 9.0 / 18.0 + (4.0 / 3.0) * std::log(9.0 * 9.0 + 27.0);
      const double a = std::fabs(u);
      if (a > 3.0)
         return atThree + (a - 3.0);
      return a * a * (1.0 / 18.0) + (4.0 / 3.0) * (kLn9 + FastLog3to12(a * a + 3.0));
   }

   // First-order antiderivative anti-aliasing (ADAA) of FastTanh: the
   // average of the curve over the straight line between the previous input
   // and this one, (F(u) - F(u')) / (u - u'), instead of its value at one
   // point (Parker, Zavalishin & Le Bivic, DAFx-16). Suppresses the aliasing
   // a saturator generates by roughly an extra 6 dB/octave, at the cost of
   // half a sample of delay. Double precision: the difference quotient of
   // two antiderivative values is mostly rounding in float.
   struct FastTanhAdaa
   {
      double prevU = 0.0;
      double prevF = FastTanhAntiderivative(0.0);

      void Reset()
      {
         prevU = 0.0;
         prevF = FastTanhAntiderivative(0.0);
      }

      float Process(float u)
      {
         const double F = FastTanhAntiderivative(u);
         const double du = (double)u - prevU;
         const float y = (std::fabs(du) < 1.0e-5) ? FastTanh((float)(0.5 * ((double)u + prevU)))
                                                   : (float)((F - prevF) / du);
         prevU = u;
         prevF = F;
         return y;
      }
   };

   // --------------------------------------------------------------- PolyBLEP
   // Band-limited sawtooth/square/sine/triangle via a phase-accumulator
   // oscillator with polynomial band-limited step (PolyBLEP) correction
   // applied at discontinuities, per Valimaki & Huovilainen's band-limited
   // oscillator algorithms (the standard PolyBLEP formulation used to
   // suppress aliasing at a waveform's hard edges without oversampling).
   //
   // Generation is split from advancing the phase accumulator (`Generate`
   // reads an explicit phase and has no side effects; `Advance` is the only
   // thing that moves `phase` forward) so a caller doing phase modulation -
   // Oscillator's 2-op FM section - can read the waveform at
   // `phase + instantaneous offset` without that offset ever leaking into
   // the persistent accumulator (which would detune the oscillator instead
   // of modulating it). Call `Generate` then `Advance` exactly once per
   // sample; `Advance` always uses the true, unoffset phase.
   enum Waveform
   {
      kWaveSine = 0,
      kWaveTriangle,
      kWaveSaw,
      kWaveSquare,
      kWavePulse,
   };

   // PolyBLEP: 2nd-order polynomial approximation of the band-limited
   // step, applied within one sample (dt = phaseInc) of a discontinuity.
   inline float PolyBlepCorrection(double t, double dt)
   {
      if (dt <= 0.0)
         return 0.0f;
      if (t < dt)
      {
         const double x = t / dt;
         return (float)(x + x - x * x - 1.0);
      }
      if (t > 1.0 - dt)
      {
         const double x = (t - 1.0) / dt;
         return (float)(x * x + x + x + 1.0);
      }
      return 0.0f;
   }

   // Band-limited sawtooth in [-1, 1] for arbitrary phase (wrapped to [0, 1))
   // and phase increment dt = freq / sampleRate (clamped to [0, 0.5]).
   inline float PolyBlepSaw(double phase, double dt)
   {
      if (!(phase == phase) || !(dt == dt))
         return 0.0f;
      const double p = phase - floor(phase);
      const double d = dt < 0.0 ? 0.0 : (dt > 0.5 ? 0.5 : dt);
      float out = (float)(2.0 * p - 1.0);
      out -= PolyBlepCorrection(p, d);
      return out;
   }

   // Band-limited pulse/square wave in [-1, 1] for arbitrary phase (wrapped
   // to [0, 1)), phase increment dt = freq / sampleRate, and pulse width pw
   // (clamped to [0.02, 0.98]).
   inline float PolyBlepPulse(double phase, double dt, double pw)
   {
      if (!(phase == phase) || !(dt == dt) || !(pw == pw))
         return 0.0f;
      const double p = phase - floor(phase);
      const double d = dt < 0.0 ? 0.0 : (dt > 0.5 ? 0.5 : dt);
      const double w = pw < 0.02 ? 0.02 : (pw > 0.98 ? 0.98 : pw);
      float out = p < w ? 1.0f : -1.0f;
      out += PolyBlepCorrection(p, d);
      double shifted = p - w;
      if (shifted < 0.0)
         shifted += 1.0;
      out -= PolyBlepCorrection(shifted, d);
      return out;
   }

   struct PolyBlepOsc
   {
      double phase = 0.0;    // 0..1
      double phaseInc = 0.0; // cycles per sample

      void SetFrequency(double hz, double sampleRate)
      {
         phaseInc = (sampleRate > 0.0) ? hz / sampleRate : 0.0;
      }

      // Reads `atPhase` (normally `phase`, or `phase` plus a momentary
      // modulation offset) rather than the member directly - see the class
      // comment. `pulseWidth` skews every waveform, not just
      // kWaveSquare/kWavePulse: it moves where in the cycle the shape's
      // "midpoint" falls (see WarpPhase), the same way it moves a square's
      // duty cycle. At 0.5 every waveform is unchanged from its symmetric
      // form.
      float Generate(int waveform, float pulseWidth, double atPhase) const
      {
         atPhase -= floor(atPhase); // wrap into [0, 1) - floor handles negative offsets too
         switch (waveform)
         {
            case kWaveSine:
               return (float)sin(2.0 * M_PI * WarpPhase(atPhase, pulseWidth));

            case kWaveTriangle:
            {
               // Naive (non-BLEP) triangle: its harmonics already roll off
               // at -12 dB/octave, so residual aliasing is far less audible
               // than on saw/square - not worth a second integrator state
               // to correct, especially once phase can be offset per-sample
               // by FM (an integrator's running state can't be "read at an
               // offset" the way this stateless formula can). Same naive
               // treatment extends to the pulseWidth-skewed peak below.
               const double w = WarpPhase(atPhase, pulseWidth);
               return (float)(1.0 - 4.0 * fabs(w - 0.5));
            }

            case kWaveSaw:
            {
               // Phase-warped ramp: pulseWidth bends how fast phase crosses
               // the first vs. second half of the cycle (a Casio CZ-style
               // phase-distortion "warm-up"), while the hard wrap edge stays
               // exactly where the un-warped BLEP correction expects it.
               const double w = WarpPhase(atPhase, pulseWidth);
               float out = (float)(2.0 * w - 1.0);
               out -= BlepCorrection(atPhase, phaseInc);
               return out;
            }

            case kWaveSquare:
            case kWavePulse:
            default:
            {
               const double pw = pulseWidth < 0.01 ? 0.01 : (pulseWidth > 0.99 ? 0.99 : pulseWidth);
               float out = atPhase < pw ? 1.0f : -1.0f;
               out += BlepCorrection(atPhase, phaseInc);
               double shifted = atPhase - pw;
               if (shifted < 0.0)
                  shifted += 1.0;
               out -= BlepCorrection(shifted, phaseInc);
               return out;
            }
         }
      }

      float Generate(int waveform, float pulseWidth = 0.5f) const
      {
         return Generate(waveform, pulseWidth, phase);
      }

      void Advance()
      {
         phase += phaseInc;
         if (phase >= 1.0)
            phase -= floor(phase);
         else if (phase < 0.0)
            phase -= floor(phase);
      }

   private:
      // Remaps atPhase so its "midpoint" - the point every non-square shape
      // below treats as its symmetric centre - falls at pulseWidth instead
      // of always at 0.5, stretching [0, pulseWidth) and [pulseWidth, 1)
      // each into half the returned range. Continuous at 0/pulseWidth/1 (no
      // new value discontinuity), so it's safe to feed into sin/saw/triangle
      // without additional BLEP handling.
      static double WarpPhase(double atPhase, float pulseWidth)
      {
         const double pw = pulseWidth < 0.01f ? 0.01 : (pulseWidth > 0.99f ? 0.99 : (double)pulseWidth);
         return atPhase < pw ? (atPhase / pw) * 0.5 : 0.5 + (atPhase - pw) / (1.0 - pw) * 0.5;
      }

      static float BlepCorrection(double t, double dt)
      {
         return PolyBlepCorrection(t, dt);
      }
   };

   // ------------------------------------------------------------- Noise
   // Deterministic (seeded), allocation-free, audio-thread-safe generators.
   //
   // White: xorshift32 (Marsaglia, "Xorshift RNGs", 2003 - a standard
   // public-domain fast PRNG), mapped from its uint32 output to [-1, 1).
   //
   // Pink: Voss-McCartney (McCartney's discrete realisation of Voss's 1/f
   // process, widely described in DSP literature/the public
   // musicdsp/dsprelated write-ups): sum a bank of white generators, each
   // updated only when its bit of an incrementing counter flips, so lower
   // rows update (and therefore contribute energy) exponentially less often
   // - the sum approximates the ~3 dB/octave rolloff of pink noise. Also the
   // technique `docs/plans/audio/README.md` §2 names as an allowed
   // primary-literature algorithm.
   //
   // Brown/red: leaky integration of white noise (a first-order lowpass
   // random walk - standard textbook technique), leaked to stay bounded
   // instead of drifting off with a true unbounded random walk.
   struct WhiteNoise
   {
      uint32_t state = 0x9E3779B9u; // never 0 - xorshift's fixed point

      float Next()
      {
         state ^= state << 13;
         state ^= state >> 17;
         state ^= state << 5;
         return (float)(state) * (1.0f / 2147483648.0f) - 1.0f; // -> [-1, 1)
      }
   };

   struct PinkNoise
   {
      static constexpr int kRows = 7;
      WhiteNoise white;
      float rows[kRows] = {};
      uint32_t counter = 0;

      float Next()
      {
         const uint32_t prev = counter++;
         const uint32_t changed = prev ^ counter;
         float sum = white.Next(); // row 0 updates every sample
         for (int i = 0; i < kRows; i++)
         {
            if (changed & (1u << i))
               rows[i] = white.Next();
            sum += rows[i];
         }
         return sum / (float)(kRows + 1);
      }
   };

   struct BrownNoise
   {
      WhiteNoise white;
      float state = 0.0f;

      float Next()
      {
         state += white.Next() * 0.02f;
         state -= state * 0.001f; // leak: keeps the random walk bounded
         if (state > 1.0f) state = 1.0f;
         else if (state < -1.0f) state = -1.0f;
         return state * 3.5f; // the leaky walk sits well under unity; restore headroom
      }
   };

   // -------------------------------------------------------------- TPT SVF
   // Topology-preserving transform state-variable filter, per Vadim
   // Zavalishin's "The Art of VA Filter Design" (the trapezoidal-integrator
   // SVF, also known as the "cytomic" or "Zavalishin" SVF). Produces
   // low/high/band/notch simultaneously from one pair of state variables.
   struct TptSvf
   {
      float sampleRate = 44100.0f;
      float g = 0.0f;  // pre-warped cutoff coefficient
      float k = 1.0f;  // damping = 1/Q
      float s1 = 0.0f; // integrator states
      float s2 = 0.0f;

      void SetSampleRate(double sr) { sampleRate = (float)sr; }

      void SetCutoff(float hz, float q)
      {
         const float freq = hz < 1.0f ? 1.0f : hz;
         g = tanf((float)M_PI * freq / sampleRate);
         k = 1.0f / (q < 0.01f ? 0.01f : q);
      }

      void Reset()
      {
         s1 = 0.0f;
         s2 = 0.0f;
      }

      struct Outputs
      {
         float low, high, band, notch;
      };

      Outputs Process(float in)
      {
         INFINITE_NO_FMA
         const float a1 = 1.0f / (1.0f + g * (g + k));
         const float a2 = g * a1;
         const float band = a1 * s1 + a2 * (in - s2);
         const float low = s2 + g * band;
         const float high = in - low - k * band;
         const float notch = in - k * band;

         s1 = 2.0f * band - s1;
         s2 = 2.0f * low - s2;

         return { low, high, band, notch };
      }
   };

   // ---------------------------------------------------------------- Biquad
   // Robert Bristow-Johnson's Audio EQ Cookbook coefficients, direct form I.
   // One struct, per-type Set* functions compute b0..a2; Process runs the
   // difference equation. Direct form I (not II) - no coefficient
   // modulation happening yet, so the extra state of form II buys nothing
   // here.
   struct Biquad
   {
      float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
      float x1 = 0.0f, x2 = 0.0f, y1 = 0.0f, y2 = 0.0f;

      void Reset()
      {
         x1 = x2 = y1 = y2 = 0.0f;
      }

      float Process(float in)
      {
         const float out = b0 * in + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
         x2 = x1;
         x1 = in;
         y2 = y1;
         y1 = out;
         return out;
      }

      void SetLowpass(double freq, double q, double sampleRate)
      {
         const double w0 = 2.0 * M_PI * freq / sampleRate;
         const double cosw0 = cos(w0), sinw0 = sin(w0);
         const double alpha = sinw0 / (2.0 * q);
         const double a0 = 1.0 + alpha;
         const double B0 = (1.0 - cosw0) / 2.0;
         const double B1 = 1.0 - cosw0;
         const double B2 = B0;
         const double A1 = -2.0 * cosw0;
         const double A2 = 1.0 - alpha;
         Assign(B0, B1, B2, a0, A1, A2);
      }

      void SetHighpass(double freq, double q, double sampleRate)
      {
         const double w0 = 2.0 * M_PI * freq / sampleRate;
         const double cosw0 = cos(w0), sinw0 = sin(w0);
         const double alpha = sinw0 / (2.0 * q);
         const double a0 = 1.0 + alpha;
         const double B0 = (1.0 + cosw0) / 2.0;
         const double B1 = -(1.0 + cosw0);
         const double B2 = B0;
         const double A1 = -2.0 * cosw0;
         const double A2 = 1.0 - alpha;
         Assign(B0, B1, B2, a0, A1, A2);
      }

      void SetBandpass(double freq, double q, double sampleRate)
      {
         const double w0 = 2.0 * M_PI * freq / sampleRate;
         const double cosw0 = cos(w0), sinw0 = sin(w0);
         const double alpha = sinw0 / (2.0 * q);
         const double a0 = 1.0 + alpha;
         const double B0 = alpha;
         const double B1 = 0.0;
         const double B2 = -alpha;
         const double A1 = -2.0 * cosw0;
         const double A2 = 1.0 - alpha;
         Assign(B0, B1, B2, a0, A1, A2);
      }

      void SetNotch(double freq, double q, double sampleRate)
      {
         const double w0 = 2.0 * M_PI * freq / sampleRate;
         const double cosw0 = cos(w0), sinw0 = sin(w0);
         const double alpha = sinw0 / (2.0 * q);
         const double a0 = 1.0 + alpha;
         const double B0 = 1.0;
         const double B1 = -2.0 * cosw0;
         const double B2 = 1.0;
         const double A1 = -2.0 * cosw0;
         const double A2 = 1.0 - alpha;
         Assign(B0, B1, B2, a0, A1, A2);
      }

      void SetAllpass(double freq, double q, double sampleRate)
      {
         const double w0 = 2.0 * M_PI * freq / sampleRate;
         const double cosw0 = cos(w0), sinw0 = sin(w0);
         const double alpha = sinw0 / (2.0 * q);
         const double a0 = 1.0 + alpha;
         const double B0 = 1.0 - alpha;
         const double B1 = -2.0 * cosw0;
         const double B2 = 1.0 + alpha;
         const double A1 = -2.0 * cosw0;
         const double A2 = 1.0 - alpha;
         Assign(B0, B1, B2, a0, A1, A2);
      }

      void SetPeaking(double freq, double q, double gainDb, double sampleRate)
      {
         const double A = pow(10.0, gainDb / 40.0);
         const double w0 = 2.0 * M_PI * freq / sampleRate;
         const double cosw0 = cos(w0), sinw0 = sin(w0);
         const double alpha = sinw0 / (2.0 * q);
         const double a0 = 1.0 + alpha / A;
         const double B0 = 1.0 + alpha * A;
         const double B1 = -2.0 * cosw0;
         const double B2 = 1.0 - alpha * A;
         const double A1 = -2.0 * cosw0;
         const double A2 = 1.0 - alpha / A;
         Assign(B0, B1, B2, a0, A1, A2);
      }

      void SetLowShelf(double freq, double q, double gainDb, double sampleRate)
      {
         const double A = pow(10.0, gainDb / 40.0);
         const double w0 = 2.0 * M_PI * freq / sampleRate;
         const double cosw0 = cos(w0), sinw0 = sin(w0);
         const double alpha = sinw0 / (2.0 * q);
         const double sqrtA = sqrt(A);
         const double a0 = (A + 1.0) + (A - 1.0) * cosw0 + 2.0 * sqrtA * alpha;
         const double B0 = A * ((A + 1.0) - (A - 1.0) * cosw0 + 2.0 * sqrtA * alpha);
         const double B1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosw0);
         const double B2 = A * ((A + 1.0) - (A - 1.0) * cosw0 - 2.0 * sqrtA * alpha);
         const double A1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosw0);
         const double A2 = (A + 1.0) + (A - 1.0) * cosw0 - 2.0 * sqrtA * alpha;
         Assign(B0, B1, B2, a0, A1, A2);
      }

      void SetHighShelf(double freq, double q, double gainDb, double sampleRate)
      {
         const double A = pow(10.0, gainDb / 40.0);
         const double w0 = 2.0 * M_PI * freq / sampleRate;
         const double cosw0 = cos(w0), sinw0 = sin(w0);
         const double alpha = sinw0 / (2.0 * q);
         const double sqrtA = sqrt(A);
         const double a0 = (A + 1.0) - (A - 1.0) * cosw0 + 2.0 * sqrtA * alpha;
         const double B0 = A * ((A + 1.0) + (A - 1.0) * cosw0 + 2.0 * sqrtA * alpha);
         const double B1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosw0);
         const double B2 = A * ((A + 1.0) + (A - 1.0) * cosw0 - 2.0 * sqrtA * alpha);
         const double A1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosw0);
         const double A2 = (A + 1.0) - (A - 1.0) * cosw0 - 2.0 * sqrtA * alpha;
         Assign(B0, B1, B2, a0, A1, A2);
      }

   private:
      void Assign(double B0, double B1, double B2, double a0, double A1, double A2)
      {
         b0 = (float)(B0 / a0);
         b1 = (float)(B1 / a0);
         b2 = (float)(B2 / a0);
         a1 = (float)(A1 / a0);
         a2 = (float)(A2 / a0);
      }
   };

   // ------------------------------------------------------------- Comb
   // Feedback comb filter: y[n] = x[n] + g*y[n-M]. A single integer-sample
   // delay line with feedback, tuned so the delay period M matches the
   // comb's fundamental frequency (M = sampleRate / freq). Unlike TptSvf/
   // Biquad this has genuine memory (up to ~50ms at 20 Hz), which is why no
   // other filter type in this codebase needed one - LP/HP/BP/notch are all
   // built from TptSvf, whose "state" is two single-sample integrators, not
   // a delay buffer. Positive feedback reinforces every harmonic of the
   // fundamental (the metallic Karplus-Strong ring); negative feedback
   // flips alternate harmonics into cancellation, leaving only the odd
   // ones (a hollower, clarinet-like comb).
   struct CombFilter
   {
      // 20 Hz at up to 192 kHz needs 9600 samples of delay; round up with
      // headroom so SetParams never has to clamp the low end of the shared
      // filter cutoff range (20 Hz .. Nyquist) on any supported device rate.
      static constexpr int kMaxDelay = 16384;

      float buffer[kMaxDelay] = {};
      int writePos = 0;
      int delaySamples = 1;
      float feedback = 0.0f; // signed: positive or negative polarity

      void Reset()
      {
         std::fill(std::begin(buffer), std::end(buffer), 0.0f);
         writePos = 0;
         apState = 0.0f;
         tunedFreq = -1.0f;
      }

      // freqHz sets the comb spacing (delay = 1/freqHz); feedbackAmount is
      // 0..1 off the filter's resonance knob, clamped short of 1 so the
      // loop can ring hard without ever diverging.
      void SetParams(float freqHz, float feedbackAmount, bool negativePolarity, double sampleRate)
      {
         const float clampedFreq = std::clamp(freqHz, 20.0f, (float)(sampleRate * 0.5));
         delaySamples = std::clamp((int)std::lround(sampleRate / clampedFreq), 1, kMaxDelay - 1);
         tunedFreq = -1.0f; // delaySamples no longer belongs to SetParamsTuned
         const float g = std::clamp(feedbackAmount, 0.0f, 0.995f);
         feedback = negativePolarity ? -g : g;
      }

      // The tuned form: SetParams rounds the loop to whole samples, which put
      // a 7 kHz comb at 6857 Hz at 48 kHz and 7350 Hz at 44.1. Here a
      // first-order allpass supplies the fraction, set so its delay is exact
      // at the comb's first peak (freqHz, or freqHz / 2 for the negative
      // comb). Its magnitude is flat, so the ring is not damped. It is run as
      // a rotation of (input, state): that form cannot gain energy while the
      // coefficient moves, where the one-multiply form reached 1e21 under a
      // fast sweep at full resonance.
      static void TunedDelay(float freqHz, bool negativePolarity, double sampleRate, int& whole, float& coeff)
      {
         const double freq = std::clamp((double)freqHz, 20.0, sampleRate * 0.48);
         const double total = sampleRate / freq;
         whole = std::clamp((int)std::floor(total - 0.1), 2, kMaxDelay - 1);
         const double frac = std::max(0.05, total - (double)whole);
         const double w = (negativePolarity ? 1.0 : 2.0) * M_PI * freq / sampleRate;
         coeff = (float)(std::sin(0.5 * (1.0 - frac) * w) / std::sin(0.5 * (1.0 + frac) * w));
      }

      float apCoeff = 0.0f, apNorm = 1.0f, apState = 0.0f; // apNorm = sqrt(1 - apCoeff^2)
      float tunedFreq = -1.0f; // the last TunedDelay inputs: its sines only on a change
      double tunedRate = 0.0;
      bool tunedNegative = false;

      void SetParamsTuned(float freqHz, float feedbackAmount, bool negativePolarity, double sampleRate)
      {
         if (freqHz != tunedFreq || negativePolarity != tunedNegative || sampleRate != tunedRate)
         {
            tunedFreq = freqHz;
            tunedNegative = negativePolarity;
            tunedRate = sampleRate;
            TunedDelay(freqHz, negativePolarity, sampleRate, delaySamples, apCoeff);
            apNorm = std::sqrt(std::max(0.0f, 1.0f - apCoeff * apCoeff));
         }
         const float g = std::clamp(feedbackAmount, 0.0f, 0.995f);
         feedback = negativePolarity ? -g : g;
      }

      float ProcessTuned(float in)
      {
         int readPos = writePos - delaySamples;
         if (readPos < 0)
            readPos += kMaxDelay;
         const float delayed = buffer[readPos];
         const float shifted = apCoeff * delayed + apNorm * apState;
         apState = FlushDenormal(apNorm * delayed - apCoeff * apState);
         const float out = in + feedback * shifted;
         buffer[writePos] = out;
         writePos = (writePos + 1 == kMaxDelay) ? 0 : writePos + 1;
         return out;
      }

      float Process(float in)
      {
         int readPos = writePos - delaySamples;
         if (readPos < 0)
            readPos += kMaxDelay;
         const float delayed = buffer[readPos];
         const float out = in + feedback * delayed;
         buffer[writePos] = out;
         writePos = (writePos + 1 == kMaxDelay) ? 0 : writePos + 1;
         return out;
      }
   };

   // Knob position (0..1) -> comb feedback. Both families of comb call site
   // land here so one knob position means one sound everywhere.
   //
   // Not the identity map it used to be. A feedback comb's tooth depth is a
   // brutally non-linear function of g: the ripple between a peak and a
   // notch is 0.9 dB at g = 0.05, 2.6 dB at 0.15, 9.5 dB at 0.5 and 52 dB at
   // 0.995. Feeding a 0..1 knob in raw therefore spends its entire lower half
   // on differences no one can hear - and puts g = 0 at "exactly a wire",
   // since y[n] = x[n] + g*y[n-M] with g = 0 is the input unchanged. Selecting
   // "comb +" at any ordinary resonance setting did nothing audible, and the
   // cutoff knob it greyed out (see SynthModes::FilterUsesCutoff) had nothing
   // to control.
   //
   // Instead the knob is linear in the comb's *peak gain in dB*, which is
   // roughly how the depth is heard: 4 dB at zero, 40 dB at full. Zero is a
   // shallow comb rather than a bypass, because for a comb the resonance is
   // not an optional extra on top of a filter - it IS the filter, and the
   // choice of "comb" in the type dropdown is the request for one.
   inline float CombFeedbackFromResonance(float resonance01)
   {
      constexpr float kPeakDbMin = 4.0f, kPeakDbMax = 40.0f;
      const float r = std::clamp(resonance01, 0.0f, 1.0f);
      const float peakDb = kPeakDbMin + (kPeakDbMax - kPeakDbMin) * r;
      const float g = 1.0f - powf(10.0f, -peakDb / 20.0f);
      return std::clamp(g, 0.0f, 0.995f);
   }

   // Comb has no continuous-Q concept of its own, so every filter node that
   // adds it repurposes its existing 0.1..18.0 "Q" knob as "how much ring" -
   // the same way those knobs already repurpose "gain" as a no-op for LP/HP
   // types. Normalises to 0..1 and defers to the shared law above rather than
   // carrying a second one; before that it was a bare linear map into g, so
   // the Filter node's comb at its default Q of 1.0 was a 0.9 dB ripple.
   inline float CombFeedbackFromQ(float q)
   {
      constexpr float kQMin = 0.1f, kQMax = 18.0f;
      return CombFeedbackFromResonance((q - kQMin) / (kQMax - kQMin));
   }

   // Closed-form |H(e^jw)| of a feedback comb y[n] = x[n] + g*y[n-M], in dB:
   // H(z) = 1 / (1 - g*z^-M), so |H(e^jw)|^2 = 1 / (1 - 2g*cos(wM) + g^2).
   // Used by the filter-response-curve visualizers instead of rendering a
   // settled sine through a scratch CombFilter (AudioFilterDsp::MagnitudeDb's
   // approach for TptSvf/Biquad types) - a comb's memory is up to ~50ms, so
   // settling one by brute force for every curve point would be far more
   // expensive than this one-line formula.
   inline float CombMagnitudeDb(float freqHz, float feedbackAmount, bool negativePolarity,
                                 float evalHz, double sampleRate)
   {
      if (evalHz <= 0.0f || sampleRate <= 0.0 || freqHz <= 1.0f)
         return 0.0f;
      const float g = negativePolarity ? -feedbackAmount : feedbackAmount;
      const int delaySamples = std::clamp((int)std::lround(sampleRate / (double)freqHz), 1, 1 << 20);
      const double w = 2.0 * M_PI * (double)evalHz / sampleRate;
      const double denom = 1.0 - 2.0 * (double)g * cos(w * (double)delaySamples) + (double)g * (double)g;
      return (float)(-10.0 * log10(std::max(1e-9, denom)));
   }
}
