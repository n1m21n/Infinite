#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

// Finds the steadiest single note in a piece of audio, and where it can loop, so a sampler can play
// it in tune across the keys. Pitch by the cumulative-mean-normalised difference function (de
// Cheveigne and Kawahara, "YIN", 2002). Main thread: it allocates, and takes a fraction of a second
// on a long loop.
namespace RootPitch
{
   struct Result
   {
      bool found = false;  // a single note was heard
      bool loops = false;  // it holds its level, so [start, end) repeats; else [start, end) is one shot
      double midi = 0.0;   // its pitch, fractional
      int start = 0, end = 0; // frames of the input
   };

   // The nearest whole-octave home for `midi`: the semitones to add so that key 60 plays a C in the
   // sample's own register, -6..6.
   inline double ShiftToC(double midi) { return 12.0 * std::floor(midi / 12.0 + 0.5) - midi; }

   namespace detail
   {
      struct Frame
      {
         double midi = 0.0;
         float rms = 0.0f;
         bool pitched = false;
      };

      inline Frame Measure(const float* x, int window, int minLag, int maxLag, double rate, std::vector<float>& d)
      {
         Frame f;
         double energy = 0.0;
         for (int i = 0; i < window; i++)
            energy += (double)x[i] * x[i];
         f.rms = (float)std::sqrt(energy / window);
         if (f.rms < 0.004f)
            return f;
         double sum = 0.0;
         int best = -1;
         d[0] = 1.0f;
         for (int lag = 1; lag <= maxLag; lag++)
         {
            float diff = 0.0f;
            for (int i = 0; i < window; i++)
            {
               const float e = x[i] - x[i + lag];
               diff += e * e;
            }
            sum += diff;
            d[lag] = sum > 0.0 ? (float)(diff * lag / sum) : 1.0f;
            // The first dip under the threshold, followed to its bottom.
            if (best < 0 && lag > minLag && d[lag - 1] < 0.12f && d[lag] >= d[lag - 1])
            {
               best = lag - 1;
               break;
            }
         }
         if (best < minLag || best >= maxLag)
            return f;
         const double a = d[best - 1], b = d[best], c = d[best + 1];
         const double bend = a - 2.0 * b + c;
         const double lag = best + (bend > 0.0 ? 0.5 * (a - c) / bend : 0.0);
         f.midi = 69.0 + 12.0 * std::log2(rate / lag / 440.0);
         f.pitched = true;
         return f;
      }

      // The first rise through zero at or after `from`, or `from` when there is none before `to`.
      inline int Rise(const std::vector<float>& x, int from, int to)
      {
         for (int i = std::max(1, from); i < std::min<int>(to, (int)x.size()); i++)
            if (x[i - 1] <= 0.0f && x[i] > 0.0f)
               return i;
         return from;
      }
   }

   inline Result Analyse(const std::vector<float>& mono, double rate)
   {
      Result r;
      // Half rate is plenty for notes up to 1.5 kHz and four times quicker.
      std::vector<float> half(mono.size() / 2);
      for (size_t i = 0; i < half.size(); i++)
         half[i] = 0.5f * (mono[2 * i] + mono[2 * i + 1]);
      const double hr = rate * 0.5;
      const int window = (int)(hr * 0.04), hop = window / 2;
      const int minLag = (int)(hr / 1500.0), maxLag = (int)(hr / 45.0);
      std::vector<float> d((size_t)maxLag + 1, 1.0f);
      std::vector<detail::Frame> frames;
      for (size_t at = 0; at + (size_t)(window + maxLag) <= half.size(); at += (size_t)hop)
         frames.push_back(detail::Measure(half.data() + at, window, minLag, maxLag, hr, d));

      // The best run of frames that stay on one pitch: long and loud wins.
      int bestFrom = -1, bestTo = -1;
      double bestScore = 0.0, bestMidi = 0.0;
      for (size_t i = 0; i < frames.size();)
      {
         if (!frames[i].pitched)
         {
            i++;
            continue;
         }
         size_t j = i;
         double sum = 0.0, score = 0.0;
         while (j < frames.size() && frames[j].pitched && (j == i || std::fabs(frames[j].midi - sum / (double)(j - i)) < 0.35))
         {
            sum += frames[j].midi;
            score += frames[j].rms;
            j++;
         }
         if (j - i >= 5 && score > bestScore) // 5 frames: a tenth of a second
         {
            bestScore = score;
            bestFrom = (int)i;
            bestTo = (int)j;
            bestMidi = sum / (double)(j - i);
         }
         i = j;
      }
      if (bestFrom < 0)
         return r;

      r.found = true;
      r.midi = bestMidi;
      const int from = bestFrom * hop * 2, to = std::min<int>((bestTo - 1) * hop * 2 + window * 2, (int)mono.size());
      r.start = from;
      r.end = to;

      // Level over the run, past its attack: a note that falls away is played once, not looped.
      const int quarter = (bestTo - bestFrom) / 4 + 1;
      double early = 0.0, late = 0.0;
      for (int k = 0; k < quarter; k++)
      {
         early += frames[(size_t)std::min(bestFrom + quarter / 2 + k, bestTo - 1)].rms;
         late += frames[(size_t)(bestTo - 1 - k)].rms;
      }
      if (late < 0.6 * early)
         return r;

      // Loop a whole number of periods, between rises through zero, where the wave matches best.
      const double period = rate / (440.0 * std::pow(2.0, (bestMidi - 69.0) / 12.0));
      const int p = (int)std::lround(period);
      const int a = detail::Rise(mono, from + (to - from) / 5, to);
      const int laps = (int)((to - p - a) / period);
      if (laps < 4)
         return r;
      int bestEnd = -1;
      double bestError = 0.0;
      for (int k = laps; k >= std::max(4, laps * 3 / 4); k--)
      {
         const int around = a + (int)std::lround(k * period);
         const int b = detail::Rise(mono, around - p / 8, around + p / 8);
         if (b + p > (int)mono.size())
            continue;
         double diff = 0.0, energy = 1e-9;
         for (int i = 0; i < p; i++)
         {
            const double e = (double)mono[(size_t)(a + i)] - mono[(size_t)(b + i)];
            diff += e * e;
            energy += (double)mono[(size_t)(a + i)] * mono[(size_t)(a + i)];
         }
         if (bestEnd < 0 || diff / energy < bestError)
         {
            bestError = diff / energy;
            bestEnd = b;
         }
      }
      if (bestEnd < 0 || bestError > 0.25)
         return r;
      r.loops = true;
      r.start = a;
      r.end = bestEnd;
      return r;
   }
}
