#include "CycleShaperKernel.h"

#include "nodes/AudioEffectNode.h"

void CycleShaperKernel::PushParams(const AudioEffectNode& node, double /*sampleRate*/)
{
   const int waveform = std::clamp((int)std::round(node.Param("waveform")), 0, 2);
   const float thresholdDb = std::clamp(node.Param("threshold"), -60.0f, 0.0f);
   const float thresholdLinear = powf(10.0f, thresholdDb / 20.0f);
   const int smooth = std::clamp((int)std::round(node.Param("smooth")), 0, kMaxTail);
   const bool analog = node.Param("analog") > 0.5f;

   mWaveform.store(waveform, std::memory_order_relaxed);
   mThresholdLinear.store(thresholdLinear, std::memory_order_relaxed);
   mSmoothSamples.store(smooth, std::memory_order_relaxed);
   mAnalog.store(analog ? 1 : 0, std::memory_order_relaxed);
}

namespace
{
   // Exact monomial form of the Lagrange quintic through h[0..5] at t = -2..3:
   // P(t) = c0 + c1*t + c2*t^2 + c3*t^3 + c4*t^4 + c5*t^5.
   // Computed once per crossing/crest so Newton and golden-section search run in
   // 5 FMAs (with exact analytic derivative) instead of 30 divisions per eval.
   struct QuinticPoly
   {
      double c0, c1, c2, c3, c4, c5;

      explicit QuinticPoly(const float* h)
      {
         const double y0 = (double)h[0], y1 = (double)h[1], y2 = (double)h[2];
         const double y3 = (double)h[3], y4 = (double)h[4], y5 = (double)h[5];
         c0 = y2;
         c1 = (1.0 / 20.0) * y0 - 0.5 * y1 - (1.0 / 3.0) * y2 + y3 - 0.25 * y4 + (1.0 / 30.0) * y5;
         c2 = (-1.0 / 24.0) * y0 + (2.0 / 3.0) * y1 - 1.25 * y2 + (2.0 / 3.0) * y3 - (1.0 / 24.0) * y4;
         c3 = (-1.0 / 24.0) * y0 - (1.0 / 24.0) * y1 + (5.0 / 12.0) * y2 - (7.0 / 12.0) * y3 + (7.0 / 24.0) * y4 - (1.0 / 24.0) * y5;
         c4 = (1.0 / 24.0) * y0 - (1.0 / 6.0) * y1 + 0.25 * y2 - (1.0 / 6.0) * y3 + (1.0 / 24.0) * y4;
         c5 = (-1.0 / 120.0) * y0 + (1.0 / 24.0) * y1 - (1.0 / 12.0) * y2 + (1.0 / 12.0) * y3 - (1.0 / 24.0) * y4 + (1.0 / 120.0) * y5;
      }

      inline double Eval(double t) const
      {
         return ((((c5 * t + c4) * t + c3) * t + c2) * t + c1) * t + c0;
      }

      inline double Deriv(double t) const
      {
         return (((5.0 * c5 * t + 4.0 * c4) * t + 3.0 * c3) * t + 2.0 * c2) * t + c1;
      }
   };

   // Upward zero crossing of the interpolant between h[2] (<= 0) and h[3]
   // (> 0), as a fraction past h[2]. Bisection-safeguarded Newton from the
   // straight-line guess; the bracket always holds a root.
   inline double CrossingFraction(const float* h)
   {
      if (h[2] == 0.0f)
         return 0.0;
      const QuinticPoly p(h);
      double lo = 0.0, hi = 1.0;
      double t = (double)h[2] / ((double)h[2] - (double)h[3]);
      for (int it = 0; it < 8; it++)
      {
         const double v = p.Eval(t);
         if (std::fabs(v) <= 1.0e-15)
            return t;
         if (v > 0.0)
            hi = t;
         else
            lo = t;
         const double d = p.Deriv(t);
         if (d > 0.0)
         {
            const double step = -v / d;
            if (std::fabs(step) < 1.0e-9)
               return std::clamp(t + step, lo, hi);
            const double next = t + step;
            t = (next > lo && next < hi) ? next : 0.5 * (lo + hi);
         }
         else
         {
            t = 0.5 * (lo + hi);
         }
         if (hi - lo < 1.0e-9)
            return t;
      }
      return t;
   }

   // |interpolant| at its extreme within half a sample of h[2] (the crest
   // between samples). Golden-section search; |h[2]| is the floor.
   inline float CrestHeight(const float* h)
   {
      const QuinticPoly p(h);
      const double g = 0.6180339887;
      double a = -0.5, b = 0.5;
      double c = b - g * (b - a), d = a + g * (b - a);
      double fc = std::fabs(p.Eval(c)), fd = std::fabs(p.Eval(d));
      for (int it = 0; it < 24; it++)
      {
         if (fc > fd)
         {
            b = d; d = c; fd = fc;
            c = b - g * (b - a);
            fc = std::fabs(p.Eval(c));
         }
         else
         {
            a = c; c = d; fc = fd;
            d = a + g * (b - a);
            fd = std::fabs(p.Eval(d));
         }
      }
      return std::max(std::fabs(h[2]), (float)std::max(fc, fd));
   }

   inline float ReadTable(const float* t, double phase)
   {
      const double x = phase * CycleShaperKernel::kTableSize;
      const int i = (int)x;
      const float f = (float)(x - i);
      return t[i] + (t[i + 1] - t[i]) * f;
   }
}

void CycleShaperKernel::ProcessBlock(const AudioBuffer& in, const AudioBuffer* /*sidechain*/, AudioBuffer& out)
{
   const int waveform = mWaveform.load(std::memory_order_relaxed);
   const float threshLinear = mThresholdLinear.load(std::memory_order_relaxed);
   const int smoothSamples = mSmoothSamples.load(std::memory_order_relaxed);
   const bool analog = mAnalog.load(std::memory_order_relaxed) != 0;
   const ShapeTables& tables = Tables();
   const double edgeSamples = (double)std::max(1, smoothSamples);

   const int numChannels = std::min({ in.numChannels, out.numChannels, kMaxChannels });

   for (int ch = 0; ch < numChannels; ch++)
   {
      ChannelState& s = mChannels[ch];
      const float* inData = in.channels[ch];
      float* outData = out.channels[ch];

      for (int i = 0; i < out.numFrames; i++)
      {
         // Everything below runs kLookAhead samples behind the input: x is
         // hist[3], with hist[4..5] still to come.
         for (int k = 0; k < 5; k++)
            s.hist[k] = s.hist[k + 1];
         s.hist[5] = inData[i];
         const float* h = s.hist;
         const float x = h[3];
         s.sinceCrossing += 1.0;

         if (h[2] <= 0.0f && x > 0.0f)
         {
            // Crossing between the previous sample and this one, `after`
            // samples before this one.
            const double frac = CrossingFraction(h);
            const double after = 1.0 - frac;
            const double measured = s.sinceCrossing - after;
            // Smooth the period across cycles: steady pitch stays steady,
            // a real change still lands within a couple of cycles.
            const double period = (s.period > 0.0 && std::fabs(measured - s.period) < 0.1 * s.period)
                                     ? 0.5 * (s.period + measured)
                                     : measured;
            const bool valid = s.haveCrossing && period >= 4.0 && period <= (double)kMaxCycleSamples;
            if (valid && s.cyclePeak >= threshLinear)
            {
               const double target = after / period; // where the phase should be now
               if (!s.locked)
               {
                  s.phase = target;
                  s.inc = 1.0 / period;
                  s.amp = s.cyclePeak;
                  s.ampSteps = 0;
                  s.locked = true;
               }
               else
               {
                  double err = target - s.phase;
                  err -= std::floor(err + 0.5); // wrap to [-0.5, 0.5)
                  s.inc = (1.0 + 0.5 * err) / period;
                  s.ampSteps = std::max(1, (int)period);
                  s.ampStep = (s.cyclePeak - s.amp) / (float)s.ampSteps;
               }
               s.gateTarget = 1.0f;
               s.lastCycleLen = (float)period;
               s.lastCyclePeak = s.cyclePeak;
            }
            else if (s.haveCrossing)
            {
               s.gateTarget = 0.0f; // below threshold, or not a usable cycle
            }
            s.haveCrossing = true;
            s.period = (valid ? period : 0.0);
            s.sinceCrossing = after;
            s.cyclePeak = std::fabs(x);
         }
         else
         {
            // The previous sample was a crest of |x|: take the true peak
            // between samples, not the nearest sample.
            if (std::fabs(h[2]) >= std::fabs(h[1]) && std::fabs(h[2]) >= std::fabs(x))
               s.cyclePeak = std::max(s.cyclePeak, CrestHeight(h));
            s.cyclePeak = std::max(s.cyclePeak, std::fabs(x));
            if (s.sinceCrossing > (double)kMaxCycleSamples)
            {
               // No crossing for longer than the longest cycle: DC or
               // sub-audio. Hand back to the dry signal.
               s.gateTarget = 0.0f;
               s.locked = false;
               s.haveCrossing = false;
            }
         }

         s.gate = s.gateTarget + (s.gate - s.gateTarget) * mGateCoeff;
         if (s.gateTarget == 1.0f && s.gate > 1.0f - 1.0e-5f)
            s.gate = 1.0f;
         else if (s.gateTarget == 0.0f && s.gate < 1.0e-6f)
         {
            s.gate = 0.0f;
            s.locked = false;
            s.analogAdaa.Reset();
         }

         float y = 0.0f;
         if (s.gate > 0.0f)
         {
            if (s.ampSteps > 0)
            {
               s.amp += s.ampStep;
               s.ampSteps--;
            }
            s.phase += s.inc;
            s.phase -= std::floor(s.phase);

            float shape;
            if (waveform == 0)
               shape = (float)std::sin(2.0 * M_PI * s.phase);
            else
            {
               // Harmonic ceiling: under Nyquist, and no more than an
               // `smooth`-sample edge allows (see the header). Level L is
               // safe when L >= log2(1024 * edge * inc); the +1 keeps the
               // brighter of the two crossfaded levels safe too - this runs
               // at the base rate, so there is no decimator to remove a
               // harmonic that slips over Nyquist.
               const float mipPos = std::clamp(
                  1.0f + (float)std::log2(std::max(1.0e-9, (double)kTableSize * edgeSamples * s.inc)), 0.0f,
                  (float)(kMips - 1));
               const int lo = (int)mipPos;
               const int hi = std::min(lo + 1, kMips - 1);
               const float f = mipPos - (float)lo;
               const auto& t = (waveform == 1) ? tables.square : tables.triangle;
               const float a = ReadTable(t[lo], s.phase);
               shape = (f > 0.0f) ? a + (ReadTable(t[hi], s.phase) - a) * f : a;
            }
            y = s.amp * shape;
            if (analog)
               y = s.analogAdaa.Process(y);
            else
               s.analogAdaa.Reset();
         }

         outData[i] = DspMath::FlushDenormal(s.gate * y + (1.0f - s.gate) * x);
      }
   }

   for (int ch = numChannels; ch < out.numChannels; ch++)
   {
      for (int i = 0; i < out.numFrames; i++)
         out.channels[ch][i] = 0.0f;
   }
}
