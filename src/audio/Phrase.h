#pragma once

#include <cmath>
#include <cstdint>

// Where a beat falls in a phrase of 4, 8 or 16 bars counted from the start of the song, for the
// generators that shape their playing by it. Pure functions, audio thread safe.
namespace Phrase
{
   struct At
   {
      bool on = false;        // a phrase length is set
      double length = 0.0;    // beats in a phrase
      double into = 0.0;      // beats since it began
      double left = 0.0;      // beats until the next one
      float tension = 0.0f;   // 0 at the start, 1 as the last bar begins, back down through it
   };

   inline At Locate(double beats, double beatsPerBar, int bars)
   {
      At a;
      if (bars <= 0 || beatsPerBar <= 0.0)
         return a;
      a.on = true;
      a.length = bars * beatsPerBar;
      a.into = beats - std::floor((beats + 1e-6) / a.length) * a.length;
      a.left = a.length - a.into;
      const double peak = a.length - beatsPerBar;
      const double t = a.into < peak ? a.into / (peak > 0.0 ? peak : 1.0) : 1.0 - 0.5 * (a.into - peak) / beatsPerBar;
      a.tension = (float)(t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t));
      return a;
   }

   // The loudness a note gets for where it is.
   inline float Gain(const At& a) { return a.on ? 0.82f + 0.3f * a.tension : 1.0f; }

   // Whether a note between beats is left out: up to half of them where the tension is low. The
   // same note is always kept or dropped, so a phrase repeats the same way.
   inline bool Drop(const At& a, double beats, uint32_t seed)
   {
      if (!a.on || std::fabs(beats - std::round(beats)) < 1e-3)
         return false;
      uint32_t h = (uint32_t)std::llround(beats * 480.0) * 2654435761u + seed * 40503u;
      h ^= h >> 15;
      h *= 2246822519u;
      h ^= h >> 13;
      return (float)(h % 1000u) < 500.0f * (1.0f - a.tension);
   }
}
