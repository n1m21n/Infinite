#include "app/graph/LiveScore.h"

#include "core/AudioSummary.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <map>
#include <set>

namespace app::live::score
{
   namespace
   {
      const char* const kNames[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
      constexpr int kMajor[] = { 0, 2, 4, 5, 7, 9, 11 };
      constexpr int kMinor[] = { 0, 2, 3, 5, 7, 8, 10 };
      constexpr double kGrid = 4.0;        // sixteenth notes
      constexpr double kOnGrid = 0.06;     // beats off the grid still counted as on it
      constexpr int kListed = 12;          // notes written out per voice

      std::string Fmt(const char* f, double v)
      {
         char b[48];
         snprintf(b, sizeof b, f, v);
         return b;
      }

      std::string Name(int pitch) { return std::string(kNames[pitch % 12]) + std::to_string(pitch / 12 - 1); }

      // 100 inside [lo, hi], falling straight to 0 at `zeroLo` and `zeroHi`.
      int Range(double v, double zeroLo, double lo, double hi, double zeroHi)
      {
         if (v >= lo && v <= hi)
            return 100;
         const double t = v < lo ? (v - zeroLo) / (lo - zeroLo) : (zeroHi - v) / (zeroHi - hi);
         return (int)std::lround(std::clamp(t, 0.0, 1.0) * 100.0);
      }

      void Add(Bar& b, const char* name, double value, const char* unit, int points, const char* low, const char* high, double mid)
      {
         b.parts.push_back({ name, value, unit, points, points >= 80 ? "good" : value < mid ? low : high });
      }

      std::string Chord(const std::set<int>& classes)
      {
         if (classes.size() < 3)
            return "";
         static const std::pair<const char*, std::vector<int>> kShapes[] = {
            { "", { 0, 4, 7 } }, { "m", { 0, 3, 7 } }, { "dim", { 0, 3, 6 } }, { "sus2", { 0, 2, 7 } }, { "sus4", { 0, 5, 7 } },
            { "7", { 0, 4, 7, 10 } }, { "maj7", { 0, 4, 7, 11 } }, { "m7", { 0, 3, 7, 10 } } };
         std::string best;
         double top = 0.0;
         for (int root = 0; root < 12; root++)
            for (const auto& [suffix, steps] : kShapes)
            {
               int hit = 0;
               for (int s : steps)
                  hit += classes.count((root + s) % 12) ? 1 : 0;
               // Missing notes and extra notes both count against it.
               const double fit = (double)hit / (double)(steps.size() + classes.size() - hit);
               if (fit > top + 1e-9)
                  top = fit, best = std::string(kNames[root]) + suffix;
            }
         return top >= 0.6 ? best : "";
      }

      void Played(const Input& in, Bar& b)
      {
         std::vector<Note> notes = in.notes;
         std::stable_sort(notes.begin(), notes.end(), [](const Note& x, const Note& y) { return x.beat < y.beat; });
         std::map<std::string, std::string> lines;
         std::map<std::string, int> counts;
         for (const Note& n : notes)
         {
            if (++counts[n.voice] <= kListed)
               lines[n.voice] += " " + Name(n.pitch) + "@" + Fmt("%g", std::round((n.beat + 1.0) * 100.0) / 100.0);
            b.shape.push_back({ (int)std::lround(n.beat * kGrid), n.pitch });
         }
         std::sort(b.shape.begin(), b.shape.end());
         for (const auto& [voice, line] : lines)
            b.notes += (b.notes.empty() ? "" : "; ") + voice + ":" + line + (counts[voice] > kListed ? " (+" + std::to_string(counts[voice] - kListed) + ")" : "");
         b.measures.push_back({ "notes", (double)notes.size() });
         if (notes.empty())
            return;

         // Chords by half bar, from what is sounding in it.
         std::string last;
         for (int half = 0; half < 2; half++)
         {
            const double from = half * in.beatsPerBar / 2.0, to = from + in.beatsPerBar / 2.0;
            std::set<int> classes;
            for (const Note& n : notes)
               if (n.beat < to - kOnGrid && (n.length <= 0.0 || n.beat + n.length > from + kOnGrid))
                  classes.insert(n.pitch % 12);
            const std::string c = Chord(classes);
            if (!c.empty() && c != last)
               b.chords += (b.chords.empty() ? "" : " | ") + c, last = c;
         }

         int onGrid = 0, offBeat = 0, lo = 127, hi = 0;
         for (const Note& n : notes)
         {
            onGrid += std::fabs(n.beat * kGrid - std::round(n.beat * kGrid)) <= kOnGrid * kGrid ? 1 : 0;
            offBeat += std::fabs(n.beat - std::round(n.beat)) > kOnGrid ? 1 : 0;
            lo = std::min(lo, n.pitch), hi = std::max(hi, n.pitch);
         }
         const double grid = (double)onGrid / notes.size();
         b.measures.push_back({ "off_beat_share", (double)offBeat / notes.size() });
         b.measures.push_back({ "range_semitones", (double)(hi - lo) });
         Add(b, "timing", grid * 100.0, "% on the grid", Range(grid, 0.5, 0.95, 1.0, 1.01), "loose", "loose", 95.0);

         // One pitch over and over is a pulse, not a line; three or more is enough.
         std::set<int> pitches;
         for (const Note& n : notes)
            pitches.insert(n.pitch);
         b.measures.push_back({ "pitches", (double)pitches.size() });
         if (notes.size() >= 4)
            Add(b, "pitch variety", (double)pitches.size(), "pitches", pitches.size() >= 3 ? 100 : pitches.size() == 2 ? 65 : 30,
                pitches.size() == 1 ? "one note only" : "two notes only", "", 3.0);

         // How many of the notes the best single major or minor scale holds.
         double inKey = 0.0;
         for (int root = 0; root < 12; root++)
            for (const int* scale : { kMajor, kMinor })
            {
               int hit = 0;
               for (const Note& n : notes)
                  hit += std::find(scale, scale + 7, (n.pitch - root + 120) % 12) != scale + 7 ? 1 : 0;
               inKey = std::max(inKey, (double)hit / notes.size());
            }
         Add(b, "key", inKey * 100.0, "% in one key", Range(inKey, 0.6, 0.9, 1.0, 1.01), "clashing", "clashing", 90.0);
      }

      void Heard(const Input& in, Bar& b)
      {
         if (in.left.empty() || in.sampleRate <= 0.0)
            return;
         AudioSummary::Analyzer analyzer(in.sampleRate, false);
         analyzer.Push(in.left.data(), in.right.data(), (int)in.left.size());
         const AudioSummary::Result r = analyzer.Finish();
         const double peak = AudioSummary::Db(r.samplePeak);
         if (!std::isfinite(peak) || peak < -70.0)
         {
            b.measures.push_back({ "silent", 1.0 });
            b.parts.push_back({ "level", -70.0, "LUFS", 0, "silent" });
            return;
         }
         const double lufs = std::isfinite(r.integratedLufs) ? r.integratedLufs : -70.0;
         const double crest = std::isfinite(r.crestFactorDb) ? r.crestFactorDb : 0.0;
         const auto power = [](double db) { return std::isfinite(db) ? std::pow(10.0, db / 10.0) : 0.0; };
         const double low = power(r.mixBands.sub) + power(r.mixBands.low);
         const double mid = power(r.mixBands.lowMid) + power(r.mixBands.mid);
         const double high = power(r.mixBands.highMid) + power(r.mixBands.air);
         const double all = std::max(low + mid + high, 1e-12);
         b.measures.push_back({ "lufs", lufs });
         b.measures.push_back({ "peak_db", peak });
         b.measures.push_back({ "punch_db", crest });
         b.measures.push_back({ "centre_hz", std::isfinite(r.spectralCentroidHz) ? r.spectralCentroidHz : 0.0 });
         b.measures.push_back({ "low_share", low / all });
         b.measures.push_back({ "mid_share", mid / all });
         b.measures.push_back({ "high_share", high / all });
         b.measures.push_back({ "hits", (double)r.onsetCount });
         b.measures.push_back({ "width", std::isfinite(r.correlation) ? 1.0 - r.correlation : 0.0 });

         Add(b, "level", lufs, "LUFS", Range(lufs, -45.0, -24.0, -9.0, -5.0), "too quiet", "too loud", -16.0);
         Add(b, "headroom", peak, "dB peak", Range(peak, -99.0, -98.0, -0.3, 1.0), "good", "clipping", -0.3);
         Add(b, "punch", crest, "dB", Range(crest, 2.0, 7.0, 18.0, 28.0), "flat", "spiky", 12.0);
         // Balance: no third of the spectrum takes nearly everything.
         const double biggest = std::max({ low, mid, high }) / all;
         b.parts.push_back({ "balance", biggest * 100.0, "% in one band", Range(biggest, 0.0, 0.0, 0.85, 1.0),
                             biggest <= 0.89 ? "good" : low >= mid && low >= high ? "mostly bass" : mid >= high ? "mostly middle" : "mostly treble" });
      }

      void Change(const Input& in, Bar& b)
      {
         if (b.shape.empty() && !b.Has("lufs"))   // nothing was played or heard
            return;
         const Bar* p = in.previous;
         if (p == nullptr)
            return;
         double change = 0.0;
         if (!b.shape.empty() || !p->shape.empty())
         {
            std::vector<std::pair<int, int>> both, any;
            std::set_intersection(b.shape.begin(), b.shape.end(), p->shape.begin(), p->shape.end(), std::back_inserter(both));
            std::set_union(b.shape.begin(), b.shape.end(), p->shape.begin(), p->shape.end(), std::back_inserter(any));
            change = any.empty() ? 0.0 : 1.0 - (double)both.size() / any.size();
         }
         // A change of timbre counts too, so a filter sweep is not "the same bar".
         const double was = p->Measure("centre_hz"), now = b.Measure("centre_hz");
         if (was > 0.0 && now > 0.0)
            change = std::max(change, std::min(1.0, std::fabs(std::log2(now / was))));
         b.sameBars = change < 0.03 ? p->sameBars + 1 : 0;
         b.measures.push_back({ "change", change });
         // Repeating is how music works: it costs points only after eight bars of nothing new.
         int points = change > 0.6 ? Range(change, 0.0, 0.0, 0.6, 1.4) : 100;
         const char* word = change > 0.6 ? "all new" : change < 0.03 ? "repeating" : "developing";
         if (b.sameBars >= 8)
            points = std::max(20, 100 - (b.sameBars - 7) * 10), word = "stuck";
         b.parts.push_back({ "movement in the music", change * 100.0, "% new", points, word });
      }

      void Seen(const Input& in, Bar& b)
      {
         const size_t px = (size_t)in.width * in.height;
         if (in.frames.empty() || px == 0)
            return;
         double light = 0.0, contrast = 0.0, sat = 0.0, hx = 0.0, hy = 0.0, moved = 0.0, onBeat = 0.0, offBeat = 0.0;
         int onCount = 0, offCount = 0;
         for (size_t f = 0; f < in.frames.size(); f++)
         {
            const auto& c = in.frames[f].rgba;
            double sum = 0.0, sq = 0.0;
            for (size_t i = 0; i < px; i++)
            {
               const double r = c[i * 4] / 255.0, g = c[i * 4 + 1] / 255.0, bl = c[i * 4 + 2] / 255.0;
               const double y = 0.2126 * r + 0.7152 * g + 0.0722 * bl;
               sum += y, sq += y * y;
               const double mx = std::max({ r, g, bl }), mn = std::min({ r, g, bl }), d = mx - mn;
               if (d > 1e-6)
               {
                  const double h = mx == r ? std::fmod((g - bl) / d, 6.0) : mx == g ? (bl - r) / d + 2.0 : (r - g) / d + 4.0;
                  hx += d * std::cos(h * 1.0471975512), hy += d * std::sin(h * 1.0471975512);
                  sat += d / mx;
               }
            }
            const double mean = sum / px;
            light += mean;
            contrast += std::sqrt(std::max(0.0, sq / px - mean * mean));
            if (f == 0)
               continue;
            double diff = 0.0;
            const auto& p = in.frames[f - 1].rgba;
            for (size_t i = 0; i < px * 4; i++)
               diff += i % 4 == 3 ? 0.0 : std::fabs((double)c[i] - p[i]);
            diff /= px * 3 * 255.0;
            const double seconds = std::max(1e-3, in.frames[f].beat - in.frames[f - 1].beat);
            moved += diff;
            const double at = in.frames[f].beat;
            if (std::fabs(at - std::round(at)) <= 0.2)
               onBeat += diff / seconds, onCount++;
            else
               offBeat += diff / seconds, offCount++;
         }
         const double n = (double)in.frames.size();
         light /= n, contrast /= n, sat /= n * px;
         const double span = std::max(1e-3, in.frames.back().beat - in.frames.front().beat);
         const double motion = moved / span;   // share of the picture per beat
         b.measures.push_back({ "brightness", light });
         b.measures.push_back({ "contrast", contrast });
         b.measures.push_back({ "colour", sat });
         b.measures.push_back({ "motion", motion });
         if (sat > 0.08)
         {
            double hue = std::atan2(hy, hx) / 6.283185307 * 360.0;
            b.measures.push_back({ "hue_deg", hue < 0.0 ? hue + 360.0 : hue });
         }
         Add(b, "brightness", light * 100.0, "%", Range(light, 0.0, 0.12, 0.85, 1.0), "dark", "washed out", 50.0);
         Add(b, "contrast", contrast * 100.0, "%", Range(contrast, 0.0, 0.08, 0.45, 0.6), "flat", "harsh", 25.0);
         if (in.frames.size() > 2)
         {
            Add(b, "motion", motion * 100.0, "% a beat", Range(motion, -0.001, 0.005, 0.5, 1.0), "still", "frantic", 5.0);
            if (motion > 0.005 && onCount > 0 && offCount > 0 && offBeat > 0.0)
            {
               const double sync = (onBeat / onCount) / (offBeat / offCount);
               b.measures.push_back({ "on_beat", sync });
               Add(b, "on the beat", sync, "x more change on beats", Range(sync, 0.5, 1.15, 100.0, 101.0), "off the beat", "good", 1.15);
            }
         }
      }

      struct Want
      {
         const char* word;
         const char* measure;
         double direction;     // +1 up, -1 down
         double least;         // smaller moves are noise
         bool ratio;           // `least` is a share of the old value
         const char* shown;    // unit text
         double scale;
      };

      const Want kWants[] = {
         { "louder", "lufs", 1, 1.0, false, "LUFS", 1 },          { "quieter", "lufs", -1, 1.0, false, "LUFS", 1 },
         { "brighter", "centre_hz", 1, 0.08, true, "Hz", 1 },     { "darker", "centre_hz", -1, 0.08, true, "Hz", 1 },
         { "punchier", "punch_db", 1, 1.0, false, "dB punch", 1 }, { "smoother", "punch_db", -1, 1.0, false, "dB punch", 1 },
         { "heavier", "low_share", 1, 0.04, false, "% bass", 100 }, { "lighter", "low_share", -1, 0.04, false, "% bass", 100 },
         { "wider", "width", 1, 0.04, false, "width", 1 },
         { "busier", "notes", 1, 1.0, false, "notes", 1 },        { "sparser", "notes", -1, 1.0, false, "notes", 1 },
         { "more syncopated", "off_beat_share", 1, 0.08, false, "% off the beat", 100 },
         { "higher", "range_semitones", 1, 1.0, false, "semitones of range", 1 },
         { "brighter picture", "brightness", 1, 0.03, false, "% light", 100 }, { "darker picture", "brightness", -1, 0.03, false, "% light", 100 },
         { "more colourful", "colour", 1, 0.04, false, "% colour", 100 },      { "more movement", "motion", 1, 0.2, true, "% a beat", 100 },
         { "less movement", "motion", -1, 0.2, true, "% a beat", 100 },        { "on the beat", "on_beat", 1, 0.1, false, "x", 1 },
      };

      const Want* Find(const std::string& word)
      {
         for (const Want& w : kWants)
            if (word == w.word)
               return &w;
         return nullptr;
      }
   }

   double Bar::Measure(const char* name, double fallback) const
   {
      for (const auto& [k, v] : measures)
         if (k == name)
            return v;
      return fallback;
   }

   bool Bar::Has(const char* name) const
   {
      return std::any_of(measures.begin(), measures.end(), [&](const auto& m) { return m.first == name; });
   }

   Bar Rate(const Input& in)
   {
      Bar b;
      Played(in, b);
      Heard(in, b);
      Change(in, b);
      Seen(in, b);
      int sum = 0;
      for (const Part& p : b.parts)
         sum += p.points;
      if (!b.parts.empty())
         b.points = (sum + (int)b.parts.size() / 2) / (int)b.parts.size();
      return b;
   }

   std::string Text(const Bar& b)
   {
      std::string out = "bar " + std::to_string(b.number) + ": " + (b.points < 0 ? "nothing to rate" : "score " + std::to_string(b.points));
      if (!b.chords.empty())
         out += "\nchords: " + b.chords;
      if (!b.notes.empty())
         out += "\nnotes: " + b.notes;
      std::string good, off;
      for (const Part& p : b.parts)
         if (p.points >= 80)
            good += (good.empty() ? "" : ", ") + p.name;
         else
            off += (off.empty() ? "" : ", ") + p.name + " " + p.word + " (" + Fmt("%.3g", p.value) + " " + p.unit + ")";
      if (!off.empty())
         out += "\nfix: " + off;
      if (!good.empty())
         out += "\nfine: " + good;
      return out;
   }

   bool Known(const std::string& want) { return Find(want) != nullptr; }

   std::string Wants()
   {
      std::string all;
      for (const Want& w : kWants)
         all += (all.empty() ? "" : ", ") + std::string(w.word);
      return all;
   }

   std::string Judge(const std::string& want, const Bar& before, const Bar& after, bool& met)
   {
      met = false;
      const Want* w = Find(want);
      if (w == nullptr)
         return want + ": not a thing the score can check";
      // A still picture has no beat sync to compare with, so this one is also judged on its own.
      if (std::string(w->measure) == "on_beat" && !before.Has(w->measure) && after.Has(w->measure))
      {
         met = after.Measure(w->measure) >= 1.15;
         return want + ": " + (met ? "yes" : "no") + " (" + Fmt("%.3g", after.Measure(w->measure)) + "x more change on beats)";
      }
      if (!before.Has(w->measure) || !after.Has(w->measure))
         return want + ": not measured in both bars";
      const double a = before.Measure(w->measure), b = after.Measure(w->measure);
      const double moved = (b - a) * w->direction;
      const double least = w->ratio ? std::fabs(a) * w->least : w->least;
      met = moved >= least && moved > 0.0;
      const char* verdict = met ? "yes" : -moved >= least && -moved > 0.0 ? "no, it went the other way" : "no change";
      return want + ": " + verdict + " (" + Fmt("%.3g", a * w->scale) + " -> " + Fmt("%.3g", b * w->scale) + " " + w->shown + ")";
   }
}
