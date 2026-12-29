// Music style cards compiled into a patch. See SampleStyles.h; the card format
// is documented in tools/catalog/styles_music.json's _doc.
#include "app/graph/SampleStyles.h"
#include "app/graph/NeuralSampleGen.h"

#include "app/graph/UserStyle.h"
#include "audio/MusicTime.h"
#include "core/FactoryPresets.h"
#include "nodes/DrumSequencerNode.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <map>
#include <atomic>
#include <set>
#include <sstream>

namespace
{
   // Compile's picks list while it runs (Compile is reentrant per thread, never nested).
   thread_local std::vector<std::string>* gPicks = nullptr;
   void NotePick(std::string what)
   {
      if (gPicks)
         gPicks->push_back(std::move(what));
   }
   struct PickScope
   {
      explicit PickScope(std::vector<std::string>& v) { gPicks = &v; }
      ~PickScope() { gPicks = nullptr; }
   };
   // The learned weights Compile leans on while it runs; null for a recipe that is not personal.
   std::shared_ptr<const std::map<std::string, double>> gPickWeights;
   thread_local const std::map<std::string, double>* gLean = nullptr;
   thread_local const char* gLeanPart = "";

   struct GenStyle
   {
      const char* id;
      const char* name;
      const char* family;
      int bpmLo, bpmHi;
      float swing;
      const char* scales;
      const char* drums[8];
      const char* bass;
      const char* fx;
      const char* synth;
      const char* ban;
      float mod;
      bool sidechain;
      const char* notefx;
      float groove, fill, gain, trim;
      bool hasChords;
      const char* chordSizes;
      float chordBeats;
      int chordSteps;
      float chordStrum, chordHuman;
      bool hasMotif;
      const char* motifSynth;
      float motifDensity;
      int motifOctave;
      float motifGate, motifGain;
      int motifRange;
      float motifRate;
      const char* motifNotefx;
   };

   struct GenType
   {
      const char* name;
      const char* category;
      int noteSlot;           // -1 = no note pin
      const char* audioSlots; // comma list
   };

   struct GenRow
   {
      const char* type;
      const char* key;
      char tag;     // f, i, b
      float lo, hi;
      int options;  // > 0: an enum of this many entries
      bool moves;   // a modulatable timbre param a style's LFOs may sweep
   };

#include "app/graph/GenerateSamplesTables.inc"
#include "app/graph/GenerateSamplesCritic.inc"
#include "app/graph/GenerateSamplesGrooves.inc"
#include "app/graph/GenerateSamplesGrooves909.inc"
#include "app/graph/GenerateSamplesVoices.inc"
#include "app/graph/GenerateSamplesNotes.inc"
#include "app/graph/GenerateSamplesChords.inc"
#include "app/graph/GenerateSamplesKits.inc"
#include "app/graph/SampleCompat.inc"

   const char* kKitFiles[8] = { "01-kick", "02-snare", "03-closed-hat", "04-open-hat", "05-clap", "06-low-tom", "07-high-tom", "08-bell" };
   // styled.py's ban-free families that always get a chord layer.
   const char* kChordFamilies[] = { "ambient", "house", "trance", "downtempo", "retro", "techno", "experimental", "bass_music", "piano" };

   std::vector<std::string> Split(const char* list)
   {
      std::vector<std::string> out;
      std::string cur;
      for (const char* p = list; *p; p++)
      {
         if (*p == ',')
         {
            out.push_back(cur);
            cur.clear();
         }
         else
            cur += *p;
      }
      if (!cur.empty())
         out.push_back(cur);
      return out;
   }

   // splitmix64 over an FNV-1a hash of the seed string: one stream per
   // (style, seed), the same keying styled.py's random.Random("id:seed") uses.
   struct Rng
   {
      uint64_t s;
      explicit Rng(const std::string& key)
      {
         s = 1469598103934665603ull;
         for (unsigned char c : key)
            s = (s ^ c) * 1099511628211ull;
      }
      uint64_t Next()
      {
         uint64_t z = (s += 0x9E3779B97F4A7C15ull);
         z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
         z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
         return z ^ (z >> 31);
      }
      double Uniform() { return (double)(Next() >> 11) * (1.0 / 9007199254740992.0); }
      double Uniform(double lo, double hi) { return lo + (hi - lo) * Uniform(); }
      int Range(int n) { return n > 0 ? (int)(Next() % (uint64_t)n) : 0; }
      int Int(int lo, int hi) { return lo + Range(hi - lo + 1); }
      template <typename T> const T& Choice(const std::vector<T>& v) { return v[(size_t)Range((int)v.size())]; }
   };

   const GenType* TypeOf(const std::string& name)
   {
      for (const GenType& t : kGenTypes)
         if (name == t.name)
            return &t;
      return nullptr;
   }

   std::string Num(double v)
   {
      char b[32];
      snprintf(b, sizeof(b), "%.6g", v);
      return b;
   }

   using Params = std::map<std::string, std::pair<char, std::string>>; // key -> (tag, text)

   // An instrument the physical-model nodes were voiced for: one of a type's factory presets by name, drawn from
   // `names`, its tone moved a little so two takes differ. Added with seed 0, which leaves the preset as it is.
   Params RealVoice(const char* type, std::initializer_list<const char*> names, Rng& r)
   {
      Params out;
      const char* want = *(names.begin() + r.Range((int)names.size()));
      const double nudge = r.Uniform(-0.08, 0.08);
      if (const std::vector<FactoryPresets::Preset>* list = FactoryPresets::For(type))
         for (const FactoryPresets::Preset& p : *list)
            if (p.name == want)
               for (const auto& [key, value] : p.values)
               {
                  const bool whole = key == "model" || key == "exciter" || key == "bodyType" || key == "instrument";
                  out[key] = { whole ? 'i' : 'f', key == "tone" ? Num(std::clamp(std::stod(value) + nudge, 0.0, 1.0)) : value };
               }
      return out;
   }

   // A patch under construction: scene.Graph's add/connect, writing .inf lines.
   struct Graph
   {
      std::vector<std::string> lines { "infinite-patch 1", "rev 3" };
      std::map<int, std::string> types;
      std::set<std::pair<int, int>> used; // (dst, slot) already wired
      int n = 0;
      float variation = 0.5f;
      float tone = 0.0f, energy = 0.0f, space = 0.0f, mood = 0.0f; // the recipe's dots
      // Set by a builder around the Add of a voice that plays above the bass
      // (keys, leads, chords, plucks, pads): mood and energy move its octave.
      bool melodic = false;

      // Mood and energy are felt through every part of a sound, not only its
      // notes (music-emotion studies, e.g. Juslin and Laukka 2003; Eerola 2013):
      //   happy  (bright, driving): major, high register, bright, quick even strikes, dry
      //   tense  (dark, driving):   harmonic minor, sharp attacks, resonant and rough, dry
      //   sad    (dark, calm):      natural minor, low register, dark, soft and slow, long tail
      //   calm   (bright, calm):    major with sevenths, soft swells, slow, wide and wet
      // The quadrant is only named past 0.35 on a dot; below that nothing changes its kind.
      enum Quad { kNoQuad, kHappy, kTense, kSad, kCalm };
      Quad Quadrant() const
      {
         if (mood > 0.35f)
            return energy < -0.2f ? kCalm : kHappy;
         if (mood < -0.35f)
            return energy > 0.2f ? kTense : kSad;
         return kNoQuad;
      }
      // Reverb and tail: calm and sad music sits in more room, driving music closer.
      double Room() const { return std::clamp((double)space - 0.5 * energy + 0.2 * std::max(0.0f, -mood) * std::max(0.0f, -energy), -1.0, 1.0); }
      double Tension() const { return (double)std::max(0.0f, -mood) * std::max(0.0f, energy); }

      // Chords: a mood picks a progression that says it (in the scale mood chose), energy
      // picks how often the chord is struck and how often it changes.
      void ShapeChords(Params& ps, int seed) const
      {
         if (std::abs(mood) <= 0.35f && std::abs(energy) <= 0.35f)
            return;
         auto num = [&](const char* k, double d) { auto it = ps.find(k); return it == ps.end() ? d : std::stod(it->second.second); };
         const double r0 = num("rateBeats", 1.0);
         double strike = r0, change = std::max(r0, 4.0);
         if (energy > 0.35f)
            strike = std::min(r0, energy > 0.75f ? 0.5 : 1.0), change = 2.0;
         else if (energy < -0.35f)
            strike = std::max(r0, 4.0), change = strike;
         ps["rateBeats"] = { 'f', Num(strike) };
         ps["strumMs"] = { 'f', Num(std::clamp(num("strumMs", 15.0) * std::pow(2.0, -1.2 * energy), 0.0, 120.0)) };
         const Quad q = Quadrant();
         if (q == kNoQuad)
            return;
         // Scale degrees, 0-based; types: 0 the chord knob, 1 seventh, 2 sus2, 3 sus4.
         struct Prog { int n; int deg[4]; int type[4]; };
         static const Prog kHappyP[] = { { 4, { 0, 4, 5, 3 }, {} }, { 4, { 0, 3, 4, 0 }, {} }, { 4, { 0, 5, 3, 4 }, {} }, { 4, { 3, 0, 4, 4 }, { 0, 0, 3, 0 } } };
         static const Prog kTenseP[] = { { 4, { 0, 3, 4, 0 }, {} }, { 4, { 0, 5, 6, 4 }, {} }, { 4, { 0, 1, 4, 4 }, { 0, 0, 3, 0 } }, { 4, { 0, 0, 5, 4 }, {} } };
         // Sad stays on the minor chords (i, iv, v of natural minor): VI, III and VII are major and lift it.
         static const Prog kSadP[] = { { 4, { 0, 3, 0, 4 }, {} }, { 4, { 0, 4, 3, 0 }, {} }, { 4, { 0, 3, 5, 4 }, {} }, { 4, { 0, 0, 3, 3 }, {} } };
         static const Prog kCalmP[] = { { 4, { 0, 3, 0, 3 }, { 1, 1, 1, 1 } }, { 4, { 0, 5, 3, 0 }, { 1, 1, 1, 2 } }, { 4, { 3, 0, 1, 0 }, { 1, 1, 1, 2 } }, { 4, { 0, 2, 3, 3 }, { 1, 1, 1, 2 } } };
         const Prog* list = q == kHappy ? kHappyP : q == kTense ? kTenseP : q == kSad ? kSadP : kCalmP;
         Rng r("affect-chords:" + std::to_string(seed));
         const Prog& p = list[r.Range(4)];
         const int per = std::clamp((int)std::lround(change / strike), 1, 8);
         const int chords = std::max(1, std::min(p.n, 8 / per));
         ps["mode"] = { 'i', "1" };
         ps["progSteps"] = { 'i', std::to_string(chords * per) };
         for (int c = 0; c < 8; c++)
         {
            const int i = std::min(c / per, chords - 1);
            ps["progDeg" + std::to_string(c)] = { 'i', std::to_string(c < chords * per ? p.deg[i] : 0) };
            ps["progType" + std::to_string(c)] = { 'i', std::to_string(c < chords * per ? p.type[i] : 0) };
         }
         if (q == kCalm)
            ps["chordSize"] = { 'i', "4" };
         else if (q == kTense || q == kHappy)
            ps["chordSize"] = { 'i', "3" };
         ps["upperHarmonics"] = { 'f', Num(q == kHappy ? 35.0 : q == kSad ? 5.0 : 15.0) };
      }

      // The dots, applied to one node's params as it is placed. A key the
      // seed left at its default starts from the node's own default, so a dot
      // moves every voice, not only the ones the seed touched.
      void Shape(const std::string& type, Params& ps, int seed) const
      {
         if (type == "Chorder")
            ShapeChords(ps, seed);
         if (type == "Arpeggiator" && std::abs(energy) > 0.35f)
         {
            auto it = ps.find("rateBeats");
            if (it != ps.end())
            {
               const double rb = std::stod(it->second.second);
               it->second.second = Num(energy > 0.0f ? std::min(rb, 0.25) : std::min(rb * 2.0, 1.0));
            }
         }
         auto scale = [&](const char* key, double fallback, double mul, double lo, double hi, bool fill)
         {
            auto it = ps.find(key);
            if (it == ps.end() && !fill)
               return;
            const double v = it == ps.end() ? fallback : std::stod(it->second.second);
            ps[key] = { 'f', Num(std::clamp(v * mul, lo, hi)) };
         };
         const bool synth = type == "Analog" || type == "Wavetable" || type == "Metallic" || type == "Oscillator" || type == "Spectral Synth" ||
                            type == "Field Synth" || type == "Partials";
         // Tense is not dark: anger and fear are bright and harsh, so tension opens the filter back up.
         // The bass takes half of it: darkened as much as the voices above it, it turns to sub and muddies the mix.
         const double feel = 0.6 * energy + 0.45 * mood + 0.9 * Tension();
         const double bright = std::pow(2.0, 1.2 * tone + (melodic ? feel : 0.5 * feel));
         if (synth && bright != 1.0)
         {
            for (const char* k : { "cutoff", "a.cutoff", "filterCutoff" })
               scale(k, 12000.0, bright, 80.0, 18000.0, (type == "Analog" && !strcmp(k, "cutoff")) || (type == "Wavetable" && !strcmp(k, "a.cutoff")) ||
                                                            (type == "Metallic" && !strcmp(k, "filterCutoff")));
            scale("b.cutoff", 12000.0, bright, 80.0, 18000.0, false);
            scale("p.cutoff", 6000.0, bright, 200.0, 10000.0, false);
         }
         // Energy shapes how long the voices above the bass hold; a bass held longer only rings as sub.
         const double tail = std::pow(2.0, 1.5 * space - (melodic ? 0.6 * energy : 0.0));
         if (synth && energy != 0.0f)
         {
            // Calm swells in and holds its notes; driving strikes hard and lets go.
            const double soft = 60.0 * std::max(0.0f, -energy);
            auto attack = [&](const char* key)
            {
               auto it = ps.find(key);
               if (it == ps.end() || it->second.first != 'f')
                  return;
               const double v = std::stod(it->second.second);
               it->second.second = Num(std::clamp(energy > 0.0f ? v * (1.0 - 0.6 * energy) : v + soft, 0.5, 8000.0));
            };
            for (const char* k : { "attack", "a.ampAttack", "ampAttack" })
               attack(k);
            const double hold = melodic ? std::pow(2.0, -0.8 * energy) : 1.0;
            for (const char* k : { "decay", "a.ampDecay", "ampDecay" })
               scale(k, 0.0, hold, 20.0, 12000.0, false);
         }
         if (synth && melodic && (mood != 0.0f || energy != 0.0f))
         {
            // Register: happy sits higher, sad lower.
            const int lift = std::clamp((int)std::lround(0.55 * mood + 0.3 * energy), -1, 1);
            auto it = ps.find("a.octave");
            if (type == "Wavetable" && lift != 0)
            {
               const int o = it == ps.end() ? 0 : std::stoi(it->second.second);
               ps["a.octave"] = { 'i', std::to_string(std::clamp(o + lift, -2, 2)) };
            }
         }
         if (synth && Tension() > 0.0)
         {
            // Tense: a resonant edge and beating voices, the roughness of anger and fear.
            const double t = Tension();
            for (const char* k : { "a.resonance", "resonance" })
               if (ps.count(k) || (type == "Wavetable" && !strcmp(k, "a.resonance")))
                  ps[k] = { 'f', Num(std::clamp((ps.count(k) ? std::stod(ps[k].second) : 0.0) + 0.45 * t, 0.0, 0.85)) };
            if (type == "Wavetable")
            {
               const double d = ps.count("a.detune") ? std::stod(ps["a.detune"].second) : 0.0;
               ps["a.detune"] = { 'f', Num(std::clamp(d + 14.0 * t, 0.0, std::max(40.0, d))) };
            }
         }
         if (synth && tail != 1.0)
         {
            scale("release", 250.0, tail, 5.0, 8000.0, type == "Analog" || type == "Partials");
            scale("a.ampRelease", 260.0, tail, 5.0, 8000.0, type == "Wavetable");
            scale("b.ampRelease", 260.0, tail, 5.0, 8000.0, false);
            scale("ampRelease", 250.0, tail, 5.0, 8000.0, type == "Spectral Synth");
         }
         auto add = [&](const char* key, double by, double lo, double hi)
         {
            auto it = ps.find(key);
            if (it != ps.end() && it->second.first == 'f')
               it->second.second = Num(std::clamp(std::stod(it->second.second) + by, lo, hi));
         };
         const double room = Room();
         if (type == "Reverb" && room != 0.0)
         {
            add("mix", 0.25 * room, 0.0, 0.9);
            scale("decay", 1.2, std::pow(2.0, room), 0.2, 12.0, false);
         }
         // A tempo delay, not the few-ms bursts that build a clap.
         auto tm = ps.find("timeMs");
         if (type == "Delay" && room != 0.0 && tm != ps.end() && std::stod(tm->second.second) > 60.0)
            add("mix", 0.15 * room, 0.0, 0.8);
         if ((type == "Note Sequencer" || type == "Drum Sequencer") && energy != 0.0f)
            for (auto& [k, v] : ps)
               if (k.rfind("vel", 0) == 0 && k.size() > 3 && isdigit((unsigned char)k[3]) && v.first == 'f' && std::stod(v.second) > 0.0)
                  v.second = Num(std::clamp(std::stod(v.second) * (1.0 + 0.3 * energy), 0.15, 1.0));
      }

      // Seeded params (universe.py seeded_params): each ui row leaves its
      // default with chance 0.7 * variation, to a uniform (log for wide
      // positive ranges) value. File keys get a bundled kit sample.
      Params Seeded(const std::string& type, int seed)
      {
         Rng r(type + ":" + std::to_string(seed));
         Params out;
         static const std::map<std::string, std::vector<std::string>> kFileKeys = {
            { "Sampler", { "path" } }, { "Granular", { "filePath" } }, { "Partials", { "path", "pathB" } } };
         auto files = kFileKeys.find(type);
         if (files != kFileKeys.end())
            for (const std::string& k : files->second)
               out[k] = { 's', DrumSequencerNode::KitDir() + "/" + kKitFiles[r.Range(8)] + ".wav" };
         if (seed == 0)
            return out;
         const double pSet = 0.7 * std::clamp(variation, 0.0f, 1.0f);
         for (const GenRow& row : kGenRows)
         {
            if (type != row.type || r.Uniform() > pSet)
               continue;
            if (row.tag == 'b')
               out[row.key] = { 'b', std::to_string(r.Range(2)) };
            else if (row.options > 0)
               out[row.key] = { 'i', std::to_string(r.Range(row.options)) };
            else if (row.hi > row.lo)
            {
               if (row.tag == 'i')
                  out[row.key] = { 'i', std::to_string(r.Int((int)row.lo, (int)row.hi)) };
               else if (row.lo > 0.0f && row.hi / row.lo > 50.0f)
                  out[row.key] = { 'f', Num(std::exp(r.Uniform(std::log(row.lo), std::log(row.hi)))) };
               else
                  out[row.key] = { 'f', Num(r.Uniform(row.lo, row.hi)) };
            }
         }
         // Parameter Critic: clamp against learned safe bounds [p05, p95] & enforce 2D audibility invariants.
         for (const SampleCriticData::SafeParam& sp : SampleCriticData::kSafeParams)
            if (type == sp.type)
            {
               auto it = out.find(sp.key);
               if (it != out.end() && it->second.first == 'f')
               {
                  const double v = std::stod(it->second.second);
                  const double span = std::max(0.0, (double)sp.p95 - (double)sp.p05);
                  const double lo = (double)sp.p05 - 0.15 * span;
                  const double hi = (double)sp.p95 + 0.15 * span;
                  if (v < lo || v > hi)
                     it->second.second = Num(std::clamp(v, lo, hi));
               }
            }
         for (const char* vk : { "volume", "a.volume" })
         {
            auto it = out.find(vk);
            if (it != out.end() && it->second.first == 'f' && std::stod(it->second.second) < 0.25)
               it->second.second = "0.65";
         }
         for (const char* ck : { "cutoff", "a.cutoff", "filterCutoff" })
         {
            auto it = out.find(ck);
            if (it != out.end() && it->second.first == 'f' && std::stod(it->second.second) < 220.0)
               it->second.second = "420";
         }
         // The file is a kit one-shot: a start past its first fifth lands in the tail, and a fade-in longer than a few ms
         // outlasts the hit; either way the take comes out silent.
         if (type == "Sampler")
         {
            auto st = out.find("start");
            if (st != out.end() && st->second.first == 'f' && std::stod(st->second.second) > 0.2)
               st->second.second = Num(0.2 * std::stod(st->second.second));
            auto fi = out.find("fadeIn");
            if (fi != out.end() && fi->second.first == 'f' && std::stod(fi->second.second) > 8.0)
               fi->second.second = Num(0.05 * std::stod(fi->second.second));
         }
         if (type == "Wavetable")
         {
            out["a.on"] = { 'b', "1" };
            auto mx = out.find("mix"), bOn = out.find("b.on");
            if (mx != out.end() && (bOn == out.end() || bOn->second.second == "0") && std::stod(mx->second.second) > 0.65)
               mx->second.second = "0.45";
         }
         return out;
      }

      int Add(const std::string& type, int seed, const Params& force = {})
      {
         const GenType* t = TypeOf(type);
         n++;
         lines.push_back("node " + std::to_string(n) + " " + (t ? t->category : "Synths") + " " + type);
         Params ps = Seeded(type, seed);
         for (const auto& kv : force)
            ps[kv.first] = kv.second;
         Shape(type, ps, seed);
         for (const auto& [k, v] : ps)
            lines.push_back(std::string("  ") + v.first + " " + k + " " + v.second);
         lines.push_back("end");
         types[n] = type;
         return n;
      }

      // First free pin of the kind; false when the node has none left.
      bool Connect(int src, int dst, bool note)
      {
         const GenType* t = TypeOf(types[dst]);
         if (t == nullptr)
            return false;
         std::vector<int> slots;
         if (note)
         {
            if (t->noteSlot >= 0)
               slots.push_back(t->noteSlot);
         }
         else
            for (const std::string& s : Split(t->audioSlots))
               slots.push_back(std::stoi(s));
         for (int s : slots)
            if (!used.count({ dst, s }))
            {
               used.insert({ dst, s });
               lines.push_back(std::string(note ? "note " : "aud ") + std::to_string(dst) + " " + std::to_string(s) + " " + std::to_string(src));
               return true;
            }
         return false;
      }

      std::string Text() const
      {
         std::string out;
         for (const std::string& l : lines)
            out += l + "\n";
         return out;
      }
   };

   Params F(std::initializer_list<std::pair<const char*, double>> fs)
   {
      Params p;
      for (const auto& [k, v] : fs)
         p[k] = { 'f', Num(v) };
      return p;
   }

   Params NoteFx(const std::string& type)
   {
      if (type == "Humanizer") return F({ { "timingMs", 14.0 }, { "velocityPct", 18.0 } });
      if (type == "Note Echo") { Params p = F({ { "decay", 55.0 }, { "rateBeats", 0.75 } }); p["repeats"] = { 'i', "3" }; return p; }
      if (type == "Velocity Curve") return F({ { "curve", 1.6 } });
      if (type == "Note Strum") return F({ { "strumMs", 45.0 } });
      return {};
   }

   // Python's int(c, 36): a pattern digit is a scale degree, '.' a rest.
   int Degree(char c)
   {
      if (c >= '0' && c <= '9') return c - '0';
      if (c >= 'a' && c <= 'z') return c - 'a' + 10;
      if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
      return 0;
   }

   // ---- Compositional Proposer & 3-Stage Trained Critic ----------------------------------------

   uint16_t MaskOfLane(const std::string& s)
   {
      uint16_t m = 0;
      for (int i = 0; i < 16 && i < (int)s.size(); i++)
         if (s[(size_t)i] != '.')
            m |= (uint16_t)(1u << i);
      return m;
   }

   std::string LaneOfMask(uint16_t m, uint16_t ghostMask = 0)
   {
      if (m == 0)
         return "";
      std::string out(16, '.');
      for (int i = 0; i < 16; i++)
         if (m & (1u << i))
            out[(size_t)i] = (ghostMask & (1u << i)) ? 'o' : 'x';
      return out;
   }

   [[maybe_unused]] uint16_t EuclideanMask(int k, int rot)
   {
      if (k <= 0) return 0;
      if (k >= 16) return 0xffffu;
      uint16_t m = 0;
      for (int i = 0; i < 16; i++)
         if (((i * k) % 16) < k)
            m |= (uint16_t)(1u << ((i + rot) & 15));
      return m;
   }

   int PopCount16(uint16_t m)
   {
      int c = 0;
      for (; m; m &= (uint16_t)(m - 1))
         c++;
      return c;
   }

   int MaxRun16(uint16_t m)
   {
      int best = 0, cur = 0;
      for (int i = 0; i < 16; i++)
      {
         cur = (m & (1u << i)) ? (cur + 1) : 0;
         best = std::max(best, cur);
      }
      return best;
   }

   float BerlyneSweetSpot(float ll, float lo, float mid, float hi)
   {
      if (ll <= mid)
         return std::clamp(0.5f + 0.5f * (ll - lo) / std::max(1e-4f, mid - lo), 0.2f, 1.0f);
      return std::clamp(1.0f - 0.7f * (ll - mid) / std::max(1e-4f, hi - mid), 0.15f, 1.0f);
   }

   bool CriticJudgeDrum(const uint16_t m[8], const uint16_t cardM[8], bool ambient, float& outScore, float& outSync)
   {
      int activeLanes = 0, totalHits = 0;
      for (int l = 0; l < 8; l++)
      {
         const int h = PopCount16(m[l]);
         if (h > 0)
         {
            activeLanes++;
            totalHits += h;
         }
         if (l != 2 && l != 3)
         {
            if (h > 12 || MaxRun16(m[l]) > 8)
               return false; // stuck / machine-gun lane
         }
      }
      if (totalHits == 0)
         return false;
      const float dens = (float)totalHits / (float)std::max(48, activeLanes * 16);
      if (dens > 0.60f || (float)totalHits / (float)(activeLanes * 16) < 0.05f)
         return false;
      const int kh = PopCount16(m[0]), sh = PopCount16(m[1]);
      if (!ambient && kh == 0)
         return false;
      if (!ambient && kh >= 4 && (m[0] & 0x5555u) == 0)
         return false; // wrong meter: no kick on any 8th-note pulse
      if (kh >= 5 && sh >= 5 && m[0] == m[1])
         return false; // 100% kick-snare clash

      // Plausibility log-likelihood under corpus step model
      float ll = 0.0f;
      for (int l = 0; l < 8; l++)
         for (int s = 0; s < 16; s++)
         {
            const float p = std::clamp(SampleCriticData::kDrumStepP[l][s], 1e-4f, 1.0f - 1e-4f);
            const bool hit = (m[l] & (1u << s)) != 0;
            ll += std::log2(hit ? p : (1.0f - p));
         }
      ll /= 128.0f;
      if (ll < SampleCriticData::kDrumFloor)
         return false;

      // Syncopation & card-escape novelty
      static const int kMetW[16] = { 4, 1, 2, 1, 3, 1, 2, 1, 4, 1, 2, 1, 3, 1, 2, 1 };
      float sync = 0.0f, syncTot = 0.0f;
      for (int l : { 0, 1, 4, 5, 6 })
         for (int s = 0; s < 16; s++)
            if (m[l] & (1u << s))
            {
               syncTot += 1.0f;
               if (kMetW[s] <= 2 && (m[l] & (1u << ((s + 1) & 15))) == 0)
                  sync += (float)(3 - kMetW[s]) * 0.5f;
            }
      const float anchor = ((m[0] & 1u) || (m[0] & (1u << 8))) ? 1.0f : 0.4f;
      outSync = std::min(1.0f, (sync / std::max(1.0f, syncTot)) * anchor);
      int diff = 0;
      for (int l = 0; l < 8; l++)
         diff += PopCount16(m[l] ^ cardM[l]);
      const float cdist = std::min(1.0f, (float)diff / 18.0f);
      const float surp = BerlyneSweetSpot(ll, SampleCriticData::kDrumFloor, SampleCriticData::kDrumMidLl, SampleCriticData::kDrumHiLl);
      outScore = 0.38f * cdist + 0.35f * outSync + 0.27f * surp;
      return true;
   }

   const SampleCriticData::StyleDirective& StyleDirectiveFor(const char* styleId)
   {
      if (styleId != nullptr)
         for (int i = 0; i < SampleCriticData::kStyleDirectiveCount; i++)
            if (std::strcmp(SampleCriticData::kStyleDirectives[i].id, styleId) == 0)
               return SampleCriticData::kStyleDirectives[i];
      return SampleCriticData::kStyleDirectives[0];
   }

   int PickDirectiveKind(Rng& r, const float w[6])
   {
      double sum = 0.0;
      for (int i = 0; i < 6; i++)
         sum += std::max(0.0f, w[i]);
      if (sum <= 1e-6)
         return r.Range(6);
      double u = r.Uniform() * sum;
      for (int i = 0; i < 6; i++)
      {
         u -= std::max(0.0f, w[i]);
         if (u <= 0.0)
            return i;
      }
      return 5;
   }

   [[maybe_unused]] void ProposeGroove(Rng& cr, const GenStyle& st, bool mine, const char* inLanes[8], std::string outLanes[8], float& outNov, float& outSync)
   {
      const SampleCriticData::StyleDirective& dir = StyleDirectiveFor(st.id);
      const float emoGroove = dir.pocket;     // groove pocket
      uint16_t baseM[8] = {}, baseG[8] = {};
      for (int l = 0; l < 8; l++)
      {
         const std::string s = inLanes[l] ? inLanes[l] : "";
         baseM[l] = MaskOfLane(s);
         for (int i = 0; i < 16 && i < (int)s.size(); i++)
            if (s[(size_t)i] == 'o')
               baseG[l] |= (uint16_t)(1u << i);
      }
      const bool ambient = std::string(st.family) == "ambient";
      uint16_t bestM[8];
      for (int l = 0; l < 8; l++) bestM[l] = baseM[l];
      float bestScore = -1.0f, bestSync = 0.2f;
      CriticJudgeDrum(baseM, baseM, ambient, bestScore, bestSync);

      for (int cand = 0; cand < 8; cand++)
      {
         uint16_t m[8];
         for (int l = 0; l < 8; l++) m[l] = baseM[l];
         // Hat density from real bars (groove-2h.md): the hat count is drawn from the counts of real unique bars, capped at
         // the card's count + 4, and its steps from the shipped step table, tripled where the card already hits.
         // Euclidean hat masks and cluster hats doubled the hat lane (B4 AUC 0.79).
         for (int lane = 2; lane <= 3; lane++)
         {
            if (lane == 3 && baseM[3] == 0 && cr.Uniform() >= 0.3)
               continue;
            int n = std::min((int)SampleCriticData::kHatCount[lane - 2][cr.Range(SampleCriticData::kHatCountN)],
                             PopCount16(baseM[lane]) + 4);
            if (n == 0 && m[lane])
               n = PopCount16(m[lane]);
            n = std::min(n, 14);
            m[lane] = 0;
            float w[16];
            for (int s = 0; s < 16; s++)
               w[s] = SampleCriticData::kDrumStepP[lane][s] * ((baseM[lane] >> s) & 1u ? 3.0f : 1.0f);
            for (int k = 0; k < n; k++)
            {
               float tot = 0.0f;
               for (int s = 0; s < 16; s++)
                  tot += w[s];
               if (tot <= 0.0f)
                  break;
               float u = (float)cr.Uniform() * tot;
               for (int s = 0; s < 16; s++)
               {
                  u -= w[s];
                  if (u <= 0.0f || s == 15)
                  {
                     if (w[s] > 0.0f)
                     {
                        m[lane] |= (uint16_t)(1u << s);
                        w[s] = 0.0f;
                     }
                     break;
                  }
               }
            }
         }
         if (!ambient && m[0] == 0)
            m[0] = 0x0101u;
         float sc = 0.0f, sy = 0.0f;
         if (CriticJudgeDrum(m, baseM, ambient, sc, sy))
         {
            sc += 0.10f * sy * emoGroove;
            if (mine)
            {
               float phi[UserStyle::kFeatureDim] = {};
               phi[0] = (float)PopCount16(m[0]) / 8.0f;
               phi[1] = (float)PopCount16(m[2]) / 16.0f;
               phi[2] = sy;
               phi[3] = st.swing * 3.0f;
               phi[4] = st.groove;
               phi[5] = sc;
               phi[15] = 1.0f;
               float tw = 0.0f;
               const float ts = UserStyle::ScoreFeatures(phi, cr.Uniform(), tw);
               sc += tw * (ts - 0.5f) * 1.6f;
            }
            if (sc > bestScore)
            {
               bestScore = sc;
               bestSync = sy;
               for (int l = 0; l < 8; l++) bestM[l] = m[l];
            }
         }
      }
      outNov = std::max(0.1f, bestScore);
      outSync = bestSync;
      for (int l = 0; l < 8; l++)
         outLanes[l] = LaneOfMask(bestM[l], baseG[l]);
   }

   bool CriticJudgeBass(const std::string& st, const std::string& cardBass, uint16_t kickMask, float& outScore)
   {
      if (st.size() != 16)
         return false;
      int notes = 0, rootFifth = 0, prevDeg = -1, maxJump = 0, offbeats = 0, kickLock = 0;
      float ll = 0.0f;
      for (int s = 0; s < 16; s++)
      {
         const char c = st[(size_t)s];
         int sym = 0;
         if (c != '.')
         {
            const int d = Degree(c);
            if (d < 0 || d > 9)
               return false;
            sym = d + 1;
            notes++;
            if (d == 0 || d == 4 || d == 7)
               rootFifth++;
            if (prevDeg >= 0)
               maxJump = std::max(maxJump, std::abs(d - prevDeg));
            prevDeg = d;
            if (s & 1)
               offbeats++;
            if (kickMask & (1u << s))
               kickLock++;
         }
         ll += SampleCriticData::kBassLogP[s & 3][sym];
      }
      if (notes < 2 || notes > 12 || maxJump > 7)
         return false;
      if ((float)rootFifth / (float)notes < 0.35f)
         return false;
      ll /= 16.0f;
      if (ll < SampleCriticData::kBassFloor)
         return false;
      int diff = 0;
      for (int s = 0; s < 16 && s < (int)cardBass.size(); s++)
         if (st[(size_t)s] != cardBass[(size_t)s])
            diff++;
      const float cdist = std::min(1.0f, (float)diff / 8.0f);
      const float pocket = std::min(1.0f, ((float)offbeats + 0.5f * (float)kickLock) / (float)std::max(1, notes));
      outScore = 0.45f * cdist + 0.55f * pocket;
      return true;
   }

   [[maybe_unused]] std::string ProposeBass(Rng& cr, bool mine, const std::string& cardBass, const std::string& kickLane)
   {
      if (cardBass.find_first_not_of('.') == std::string::npos)
         return cardBass;
      const uint16_t km = MaskOfLane(kickLane);
      std::string best = cardBass;
      float bestScore = -1.0f;
      CriticJudgeBass(cardBass, cardBass, km, bestScore);
      static const int kDegPool[8] = { 0, 0, 0, 2, 3, 4, 4, 6 };
      for (int cand = 0; cand < 8; cand++)
      {
         std::string s(16, '.');
         const int mode = cr.Range(3);
         int prev = 0, hits = 0;
         for (int i = 0; i < 16; i++)
         {
            const bool kOn = (km & (1u << i)) != 0;
            bool on = false;
            if (i == 0)
               on = true;
            else if (mode == 0) // kick-locked pocket + offbeat answer
               on = kOn || ((i == 6 || i == 10 || i == 14) && cr.Uniform() < 0.45);
            else if (mode == 1) // offbeat pump
               on = (i % 4 == 2) || (kOn && (i == 0 || i == 8)) || ((i == 7 || i == 15) && cr.Uniform() < 0.35);
            else // mutated card rhythm with new scale degree motion
               on = (cardBass[(size_t)i] != '.' && cr.Uniform() < 0.8) || (i % 2 == 1 && cr.Uniform() < 0.22);
            if (on)
            {
               int d = (i == 0 || (kOn && cr.Uniform() < 0.65)) ? 0 : kDegPool[cr.Range(8)];
               if (std::abs(d - prev) > 5)
                  d = 4;
               prev = d;
               s[(size_t)i] = (char)('0' + d);
               hits++;
            }
         }
         float sc = 0.0f;
         if (CriticJudgeBass(s, cardBass, km, sc))
         {
            if (mine)
            {
               float phi[UserStyle::kFeatureDim] = {};
               phi[9] = (float)hits / 16.0f;
               phi[15] = 1.0f;
               float tw = 0.0f;
               const float ts = UserStyle::ScoreFeatures(phi, cr.Uniform(), tw);
               sc += tw * (ts - 0.5f) * 1.4f;
            }
            if (sc > bestScore)
            {
               bestScore = sc;
               best = s;
            }
         }
      }
      return best;
   }

   int PrevIntervalBin(int iv, bool first)
   {
      if (first) return 6;
      if (iv <= -5) return 0;
      if (iv <= -3) return 1;
      if (iv <= -1) return 2;
      if (iv == 0)  return 3;
      if (iv <= 2)  return 4;
      if (iv <= 4)  return 5;
      return 6;
   }

   bool CriticJudgePitches(const std::vector<int>& pitches, int root, float& outScore);

   bool CriticJudgeMelody(const std::vector<std::pair<int, bool>>& seq, int root, int scaleId, int octave, float& outScore)
   {
      std::vector<int> pitches;
      for (int k = 0; k < (int)seq.size(); k++)
         if (seq[(size_t)k].second)
         {
            int n = MusicTime::DegreeToNote(seq[(size_t)k].first, octave + 1, root, scaleId);
            while (n < 28) n += 12;
            pitches.push_back(n);
         }
      return CriticJudgePitches(pitches, root, outScore);
   }

   bool CriticJudgePitches(const std::vector<int>& pitches, int root, float& outScore)
   {
      if (pitches.size() < 6)
         return false;
      int lo = pitches[0], hi = pitches[0], maxLeap = 0, extremeLeaps = 0;
      std::set<int> distinct, distinctIv;
      float ll = 0.0f;
      int prevIv = 0;
      for (size_t i = 0; i < pitches.size(); i++)
      {
         lo = std::min(lo, pitches[i]);
         hi = std::max(hi, pitches[i]);
         distinct.insert(pitches[i]);
         if (i + 1 < pitches.size())
         {
            const int iv = pitches[i + 1] - pitches[i];
            maxLeap = std::max(maxLeap, std::abs(iv));
            if (std::abs(iv) > 12 || std::abs(iv) == 6)
               extremeLeaps++;
            distinctIv.insert(std::clamp(iv, -12, 12));
            const int pb = PrevIntervalBin(prevIv, i == 0);
            const int rel = ((pitches[i] - root) % 12 + 12) % 12;
            const int idx = std::clamp(iv, -12, 12) + 12;
            ll += SampleCriticData::kMelodyLogP[pb][rel][idx];
            prevIv = iv;
         }
      }
      if (hi - lo > 36 || maxLeap > 24 || distinct.size() < 3)
         return false;
      const int nSteps = (int)pitches.size() - 1;
      if ((float)extremeLeaps / (float)std::max(1, nSteps) > 0.65f)
         return false;
      ll /= (float)std::max(1, nSteps);
      if (ll < SampleCriticData::kMelodyFloor)
         return false;
      const float surp = BerlyneSweetSpot(ll, SampleCriticData::kMelodyFloor, SampleCriticData::kMelodyMidLl, SampleCriticData::kMelodyHiLl);
      const float ivVar = std::min(1.0f, (float)distinctIv.size() / 6.0f);
      outScore = 0.55f * surp + 0.45f * ivVar;
      return true;
   }

   [[maybe_unused]] void ProposeMotif(Rng& cr, const GenStyle& st, bool mine, int root, int scaleId, std::vector<std::pair<int, bool>>& seq, float& outNov)
   {
      const SampleCriticData::StyleDirective& dir = StyleDirectiveFor(st.id);
      const float emoHappy = dir.affect[0];        // valence
      const float emoSad   = 1.0f - dir.affect[0]; // its opposite pole
      const float emoIntel = dir.complexity;
      std::vector<std::pair<int, bool>> best = seq;
      float bestScore = -1.0f;
      CriticJudgeMelody(seq, root, scaleId, st.motifOctave, bestScore);

      static const int kMoves[8] = { -3, -2, -1, -1, 0, 1, 1, 2 };
      for (int cand = 0; cand < 8; cand++)
      {
         std::vector<std::pair<int, bool>> cur;
         cur.reserve(16);
         int deg = cr.Range(4), active = 0;
         int arcType = cr.Range(4); // 0 arch, 1 wave, 2 climb, 3 cascade
         if (emoHappy > emoSad + 0.20f && cr.Uniform() < 0.45)
            arcType = 2; // rising uplift contour
         else if (emoSad > emoHappy + 0.20f && cr.Uniform() < 0.45)
            arcType = 3; // descending sighing cascade
         int prevDeg = deg;
         for (int k = 0; k < 16; k++)
         {
            if (k == 0)
               deg = cr.Range(3) * 2; // 0, 2, or 4
            else if (k == 7)
               deg = std::clamp(deg + (cr.Range(2) ? 1 : -1), -2, st.motifRange); // half-cadence tension
            else if (k == 15)
               deg = cr.Range(3) == 0 ? 4 : 0; // full-cadence resolution to root or fifth
            else
            {
               int move = kMoves[cr.Range(8)];
               if ((arcType == 0 && k < 8) || arcType == 2)
                  move = cr.Uniform() < (0.35 + 0.20 * emoHappy) ? std::abs(move) : move;
               else if ((arcType == 0 && k >= 8) || arcType == 3)
                  move = cr.Uniform() < (0.35 + 0.20 * emoSad) ? -std::abs(move) : move;
               if (std::abs(deg - prevDeg) >= 3 && cr.Uniform() < 0.58)
                  move = (deg > prevDeg) ? -1 : 1;
               prevDeg = deg;
               deg = std::clamp(deg + move, -2, st.motifRange);
            }
            const bool on = (k % 4 == 0) || (k == 7) || (k == 15) || (cr.Uniform() < st.motifDensity);
            if (on) active++;
            cur.push_back({ deg, on });
         }
         float sc = 0.0f;
         if (CriticJudgeMelody(cur, root, scaleId, st.motifOctave, sc))
         {
            sc += 0.08f * emoIntel * sc;
            if (mine)
            {
               float phi[UserStyle::kFeatureDim] = {};
               phi[6] = (float)active / 16.0f;
               phi[7] = (float)st.motifRange / 8.0f;
               phi[8] = sc;
               phi[15] = 1.0f;
               float tw = 0.0f;
               const float ts = UserStyle::ScoreFeatures(phi, cr.Uniform(), tw);
               sc += tw * (ts - 0.5f) * 1.5f;
            }
            if (sc > bestScore)
            {
               bestScore = sc;
               best = cur;
            }
         }
      }
      seq = best;
      outNov = std::max(0.2f, bestScore);
   }
}

namespace
{
   // The seeded draw leaves engine A off half the time and scatters the pitch
   // envelope and fine tune; a built voice sets all of them.
   void CleanWavetable(std::map<std::string, std::pair<char, std::string>>& k)
   {
      k["a.on"] = { 'b', "1" };
      k["a.volume"] = { 'f', "1" };
      k["a.fine"] = { 'f', "0" };
      k["pitchBend"] = { 'f', "0" };
      k["glide"] = { 'f', "0" };
      k["a.pitchAmount"] = { 'f', "0" };
      k["a.pitchAttack"] = { 'f', "0" };
      k["a.pitchSustain"] = { 'f', "0" };
      k["a.filterAttack"] = { 'f', "0" };
      k["a.warpAmount"] = { 'f', "0" };
      k["fmDepth"] = { 'f', "0" };
      k["b.on"] = { 'b', "0" };
   }
   // Designed voices (owner's review, 2026-10-29: "too dark, too distorted, too muddy"; leads "should sound
   // massive"). Every Wavetable key is pinned, so nothing is left to the seeded draw. Numbers follow Welsh's
   // Synthesizer Cookbook (lead, bass and pluck patches) and Szabo's supersaw: seven voices spread wide with
   // free-running phases, a second stack an octave up, a gentle low-pass that stays open.
   enum class Voice { Supersaw, SawStack, SquareLead, BrassStack, FmStack, SynthBass, ReeseBass, SynthPluck };

   // One engine: its table and frame, its unison stack, its register and level; pitch envelope off.
   void Engine(Params& k, char e, int table, double pos, int unison, double detune, int octave, double vol)
   {
      const std::string p = std::string(1, e) + ".";
      k[p + "on"] = { 'b', "1" };
      k[p + "table"] = { 'i', std::to_string(table) };
      k[p + "position"] = { 'f', Num(pos) };
      k[p + "unison"] = { 'i', std::to_string(unison) };
      k[p + "detune"] = { 'f', Num(std::round(detune * 10.0) / 10.0) };
      k[p + "stereoWidth"] = { 'f', unison > 1 ? "1" : "0" };
      k[p + "phaseRandomize"] = { 'f', unison > 1 ? "1" : "0" };
      k[p + "octave"] = { 'i', std::to_string(octave) };
      k[p + "semi"] = { 'i', "0" };
      k[p + "fine"] = { 'f', "0" };
      k[p + "phase"] = { 'f', "0" };
      k[p + "pan"] = { 'f', "0" };
      k[p + "volume"] = { 'f', Num(vol) };
      k[p + "warpMode"] = { 'i', "0" };
      k[p + "warpAmount"] = { 'f', "0" };
      k[p + "warpRatio"] = { 'f', "1" };
      for (const char* s : { "pitchAmount", "pitchAttack", "pitchDecay", "pitchSustain", "pitchRelease" })
         k[p + s] = { 'f', "0" };
   }
   // The engine's filter and its envelope: `amt` octaves of opening at the envelope's peak (ms, sustain 0-1).
   void EngineFilter(Params& k, char e, int type, double cut, double res, double amt, double a, double d, double s, double r)
   {
      const std::string p = std::string(1, e) + ".";
      k[p + "filterType"] = { 'i', std::to_string(type) };
      k[p + "cutoff"] = { 'f', Num(std::round(cut)) };
      k[p + "resonance"] = { 'f', Num(std::round(res * 100.0) / 100.0) };
      k[p + "filterAmount"] = { 'f', Num(std::round(amt * 100.0) / 100.0) };
      k[p + "filterAttack"] = { 'f', Num(std::round(a)) };
      k[p + "filterDecay"] = { 'f', Num(std::round(d)) };
      k[p + "filterSustain"] = { 'f', Num(std::round(s * 100.0) / 100.0) };
      k[p + "filterRelease"] = { 'f', Num(std::round(r)) };
   }
   void EngineAmp(Params& k, char e, double a, double d, double s, double r)
   {
      const std::string p = std::string(1, e) + ".";
      k[p + "ampAttack"] = { 'f', Num(std::round(a)) };
      k[p + "ampDecay"] = { 'f', Num(std::round(d)) };
      k[p + "ampSustain"] = { 'f', Num(std::round(s * 100.0) / 100.0) };
      k[p + "ampRelease"] = { 'f', Num(std::round(r)) };
   }

   // Basic Shapes frames: sine 0, triangle 1/3, saw 2/3, square 1.
   constexpr double kSine = 0.0, kSaw = 0.667, kSquare = 1.0;

   // A whole voice: both engines, the A/B balance (equal power), one filter and one amp shape on both.
   [[maybe_unused]] Params DesignVoice(Voice v, Rng& r)
   {
      NotePick("voice:designed:" + std::to_string((int)v));
      Params k;
      k["volume"] = { 'f', "0.9" };
      k["frequency"] = { 'f', "440" };
      k["glide"] = { 'f', "0" };
      k["pitchBend"] = { 'f', "0" };
      k["fmDepth"] = { 'f', "0" };
      k["fmMode"] = { 'i', "0" };
      double mix = 0.4, cut = 8000.0, res = 0.1, amt = 1.0, fa = 2.0, fd = 400.0, fs = 0.6, fr = 300.0;
      double aa = 3.0, ad = 300.0, as = 0.85, ar = r.Uniform(180.0, 320.0);
      int filter = 1; // LP12
      switch (v)
      {
      case Voice::Supersaw:
      {
         const bool multi = r.Uniform() < 0.5; // Basic Shapes' saw, or the Multi Saw table's frames
         Engine(k, 'a', multi ? 24 : 0, multi ? r.Uniform(0.3, 0.7) : kSaw, 7, r.Uniform(34.0, 48.0), 0, 1.0);
         Engine(k, 'b', 0, kSaw, 5, r.Uniform(18.0, 28.0), 1, 0.7);
         mix = r.Uniform(0.3, 0.42), cut = r.Uniform(6500.0, 10000.0), amt = 0.8;
         break;
      }
      case Voice::SawStack: // a wide saw stack over a square an octave down
         Engine(k, 'a', 0, kSaw, 5, r.Uniform(24.0, 34.0), 0, 1.0);
         Engine(k, 'b', 0, kSquare, 1, 0.0, -1, 0.8);
         mix = r.Uniform(0.35, 0.45), cut = r.Uniform(5000.0, 8000.0), amt = 1.2, fs = 0.5;
         break;
      case Voice::SquareLead: // a hollow square stack with a saw an octave up for edge
         Engine(k, 'a', 0, kSquare, 3, r.Uniform(12.0, 20.0), 0, 1.0);
         Engine(k, 'b', 0, kSaw, 3, r.Uniform(16.0, 24.0), 1, 0.6);
         filter = 2, mix = 0.35, cut = r.Uniform(4000.0, 6500.0), res = 0.15, amt = 1.5, fd = 250.0, fs = 0.45;
         break;
      case Voice::BrassStack: // brass frames, swelled in, a saw stack under it for width
         Engine(k, 'a', 53, r.Uniform(0.3, 0.7), 3, r.Uniform(10.0, 18.0), 0, 1.0);
         Engine(k, 'b', 0, kSaw, 5, r.Uniform(26.0, 34.0), 0, 0.7);
         mix = 0.45, cut = r.Uniform(3500.0, 6000.0), amt = 1.5, fa = 40.0, fd = 350.0, aa = 25.0;
         break;
      case Voice::FmStack: // a bell tone on top of a supersaw body
         Engine(k, 'a', 12, r.Uniform(0.2, 0.5), 2, 8.0, 0, 1.0);
         Engine(k, 'b', 0, kSaw, 7, r.Uniform(30.0, 40.0), 0, 0.7);
         mix = 0.5, cut = r.Uniform(8000.0, 11000.0), amt = 0.6;
         break;
      case Voice::SynthBass: // one saw or square over a sine at its root; the envelope gives the bite
         Engine(k, 'a', 0, r.Uniform() < 0.6 ? kSaw : kSquare, 1, 0.0, 0, 1.0);
         Engine(k, 'b', 0, kSine, 1, 0.0, 0, 0.9); // at the note: an octave under a bass note is under 40 Hz, sub no speaker gives back
         filter = 2, mix = 0.45, cut = r.Uniform(900.0, 1600.0), res = r.Uniform(0.1, 0.3), amt = 2.0, fa = 0.0;
         fd = r.Uniform(160.0, 280.0), fs = 0.25, fr = 80.0, aa = 1.0, ad = 300.0, as = 0.8, ar = 60.0;
         break;
      case Voice::ReeseBass: // two saws beating against each other over a clean sine
         Engine(k, 'a', 0, kSaw, 2, r.Uniform(10.0, 18.0), 0, 1.0);
         Engine(k, 'b', 0, kSine, 1, 0.0, 0, 0.9); // at the note: an octave under a bass note is under 40 Hz, sub no speaker gives back
         filter = 2, mix = 0.45, cut = r.Uniform(1200.0, 2200.0), res = 0.1, amt = 0.8, fa = 0.0, fd = 300.0, fs = 0.5, fr = 100.0;
         aa = 2.0, ad = 300.0, as = 0.9, ar = 80.0;
         break;
      case Voice::SynthPluck: // a short bright stab: the filter snaps shut
         Engine(k, 'a', 0, kSaw, 3, r.Uniform(10.0, 18.0), 0, 1.0);
         Engine(k, 'b', 0, kSquare, 1, 0.0, 1, 0.4);
         filter = 2, mix = 0.3, cut = r.Uniform(1400.0, 2400.0), res = 0.2, amt = 3.0, fa = 0.0;
         fd = r.Uniform(180.0, 320.0), fs = 0.1, fr = 200.0, aa = 1.0, ad = r.Uniform(350.0, 600.0), as = 0.25, ar = 250.0;
         break;
      }
      k["mix"] = { 'f', Num(std::round(mix * 100.0) / 100.0) };
      for (char e : { 'a', 'b' })
      {
         EngineFilter(k, e, filter, cut, res, amt, fa, fd, fs, fr);
         EngineAmp(k, e, aa, ad, as, ar);
      }
      return k;
   }
   // A voice from the Vital bank (owner, 2026-10-30: "data is gold and a slight variation can give many results"):
   // a real preset's oscillators, filter sweep and envelopes, drawn from the presets of the part's style and jittered.
   // The guardrails keep the review's complaints out: melodic voices open to at least 2.5 kHz at the sweep's peak,
   // nothing resonates past 0.6, releases stay short enough for a loop, and the louder engine plays the note itself
   // (the part's own register logic places it), the other keeping its interval to it.
   enum class BankRole { Bass, Lead, Synth, Pluck };
   [[maybe_unused]] Params BankVoice(BankRole role, Rng& r)
   {
      static const int kStyles[][2] = { { 0, 0 }, { 2, 2 }, { 1, 4 }, { 4, 1 } }; // Bass; Lead; Keys, Sequence; Sequence, Keys
      std::vector<const BankRow*> pool;
      // Diva rows (src 1) stay out: measured again on 30 takes each (2026-10-30) they make leads lower (low share
      // 0.10 -> 0.19) and synths darker (centroid 931 -> 741 Hz). Their cutoffs are fitted to the renders' average.
      for (const BankRow& v : kBankVoices)
         if (v.src == 0 && (v.style == kStyles[(int)role][0] || v.style == kStyles[(int)role][1]))
            pool.push_back(&v);
      const BankRow& v = *pool[(size_t)r.Range((int)pool.size())];
      static const char* const kRoleNames[] = { "bass", "lead", "synth", "pluck" };
      NotePick(std::string("voice:vital:") + kRoleNames[(int)role] + ":" + std::to_string(&v - kBankVoices));
      const bool bass = role == BankRole::Bass, pluck = role == BankRole::Pluck;
      const BankOsc* o[2] = { &v.a, &v.b };
      if (!v.a.on || (v.b.on && v.b.level > v.a.level))
         std::swap(o[0], o[1]); // engine A is the louder one
      Params k;
      k["volume"] = { 'f', "0.9" };
      k["frequency"] = { 'f', "440" };
      k["glide"] = { 'f', "0" };
      k["pitchBend"] = { 'f', "0" };
      k["fmDepth"] = { 'f', "0" };
      k["fmMode"] = { 'i', "0" };
      const auto jit = [&](double x, double spread) { return x * std::exp2(r.Uniform(-spread, spread)); };
      for (int i = 0; i < 2; i++)
      {
         const char e = i ? 'b' : 'a';
         if (!o[i]->on)
         {
            Engine(k, e, 0, kSaw, 1, 0.0, 0, 0.0);
            k[std::string(1, e) + ".on"] = { 'b', "0" };
            continue;
         }
         // Semitones off engine A, folded into octaves the node takes (+-4) and a semi it takes (+-12).
         int rel = std::clamp(o[i]->semi - o[0]->semi, -12, 24); // nothing more than an octave under the note: that is the mud
         if (!bass && rel < 0)
            rel += 12; // a melodic line keeps its second engine over the note, not under it
         int oct = (int)std::floor((rel + 6) / 12.0);
         const int semi = rel - 12 * oct;
         if (!bass && o[i]->table == 0 && o[i]->pos < 0.4f)
            oct += 1; // a sine or triangle carries only its fundamental: an octave up, or the line measures as bass
         const double detune = std::min(50.0, jit(o[i]->detune, 0.25));
         Engine(k, e, o[i]->table, std::clamp(o[i]->pos + (o[i]->table ? r.Uniform(-0.08, 0.08) : 0.0), 0.0, 1.0),
                bass && i == 0 ? std::min(o[i]->unison, 4) : o[i]->unison, detune, oct, i ? std::clamp(o[1]->level / std::max(0.05f, o[0]->level), 0.2f, 1.0f) : 1.0);
         k[std::string(1, e) + ".semi"] = { 'i', std::to_string(semi) };
      }
      k["mix"] = { 'f', o[1]->on ? "0.45" : "0" };
      int type = v.filter;
      double cut = jit(v.cutoff, 0.3), amt = std::clamp((double)v.famt, -3.0, 5.0), res = std::min(0.6, (double)v.res);
      if (type >= 4 && type <= 6)
         cut = std::min(cut, bass ? 60.0 : 400.0); // a high-pass stays under the note
      else if (type == 7 || type == 8)
         type = 1, cut = std::max(cut, 1500.0); // a band-pass thins a loop to a phone: a low-pass at its centre instead
      if (type >= 1 && type <= 3)
      {
         const double floorPeak = bass ? 500.0 : 2500.0, roof = bass ? 3500.0 : 16000.0;
         if (cut * std::exp2(std::max(0.0, amt)) < floorPeak)
            cut = floorPeak / std::exp2(std::max(0.0, amt));
         if (!bass && cut * std::exp2(std::max(0.0, amt) * v.fs) < 1500.0)
            cut = 1500.0 / std::exp2(std::max(0.0, amt) * v.fs); // where the sweep settles stays open too
         cut = std::clamp(cut, bass ? 150.0 : 400.0, roof);
      }
      double fa = std::min(200.0, (double)v.fa), fd = jit(std::clamp((double)v.fd, 40.0, 2000.0), 0.3), fs = v.fs, fr = std::min(600.0, (double)v.fr);
      double aa = std::min(bass || pluck ? 5.0 : role == BankRole::Lead ? 60.0 : 30.0, (double)v.aa);
      double ad = jit(std::clamp((double)v.ad, 60.0, 3000.0), 0.25), as = v.as;
      double ar = std::min(bass ? 120.0 : pluck ? 350.0 : 600.0, (double)v.ar);
      if (pluck)
         as = std::min(as, 0.25), ad = std::clamp(ad, 200.0, 900.0);
      for (char e : { 'a', 'b' })
      {
         EngineFilter(k, e, type, cut, res, amt, fa, fd, fs, fr);
         EngineAmp(k, e, aa, ad, as, ar);
      }
      return k;
   }

   const char* NeuralEngineName(NeuralSampleGen::SynthEngine e)
   {
      using E = NeuralSampleGen::SynthEngine;
      switch (e)
      {
      case E::Analog:   return "Analog";
      case E::FM:       return "FM";
      case E::Partials: return "Partials";
      default:          return "Wavetable";
      }
   }

   // Convert Brain 2's Multi-Engine Neural Synth CVAE + Link Layer output into exact native DSP Params.
   Params NeuralVoiceParams(const NeuralSampleGen::SynthVoiceOutput& nv)
   {
      using E = NeuralSampleGen::SynthEngine;
      Params k;
      if (nv.engine == E::Analog)
      {
         k["volume"]    = { 'f', "0.88" };
         k["glide"]     = { 'f', "0" };
         k["pitchBend"] = { 'f', "0" };
         k["voices"]    = { 'f', Num(std::clamp((double)nv.aUnison, 1.0, 7.0)) };
         k["spread"]    = { 'f', Num(std::clamp(0.25 + 0.65 * (double)nv.chorusMix, 0.0, 1.0)) };
         k["detune"]    = { 'f', Num(std::clamp((double)nv.aDetune * 1.1, 0.0, 65.0)) };
         k["osc1Vol"]   = { 'f', "0.95" };
         k["osc2Vol"]   = { 'f', nv.bOn ? Num(std::clamp((double)nv.bMix * 1.4, 0.2, 0.95)) : "0.0" };
         k["oscMix"]    = { 'f', nv.bOn ? Num(std::clamp((double)nv.bMix, 0.15, 0.65)) : "0.0" };
         k["oct1"]      = { 'f', Num((double)nv.aOctave) };
         k["oct2"]      = { 'f', Num((double)nv.bOctave) };
         k["semi2"]     = { 'f', Num((double)nv.bSemi) };
         k["pw1"]       = { 'f', Num(std::clamp(0.15 + 0.70 * (double)nv.aPos, 0.05, 0.95)) };
         k["sub"]       = { 'f', Num(std::clamp(0.10 + 0.45 * (double)nv.bMix, 0.0, 0.7)) };
         k["noise"]     = { 'f', Num(std::clamp(0.02 + 0.08 * (double)nv.drive, 0.0, 0.15)) };
         k["cutoff"]    = { 'f', Num(std::clamp((double)nv.cutoff, 220.0, 16000.0)) };
         k["resonance"] = { 'f', Num(std::clamp((double)nv.resonance, 0.0, 0.65)) };
         k["drive"]     = { 'f', Num(std::clamp((double)nv.drive * 0.55, 0.0, 0.65)) };
         k["keyTrack"]  = { 'f', "0.5" };
         k["attack"]    = { 'f', Num(std::clamp((double)nv.aAttack, 1.0, 1500.0)) };
         k["decay"]     = { 'f', Num(std::clamp((double)nv.aDecay, 40.0, 3000.0)) };
         k["sustain"]   = { 'f', Num(std::clamp((double)nv.aSustain, 0.0, 1.0)) };
         k["release"]   = { 'f', Num(std::clamp((double)nv.aRelease, 30.0, 2200.0)) };
         NotePick("neural:analog:c" + std::to_string(nv.clusterA));
         return k;
      }
      if (nv.engine == E::FM)
      {
         static const double kModRatios[6] = { 1.0, 2.0, 3.0, 4.0, 1.5, 2.5 };
         const double modR = kModRatios[(nv.clusterA + nv.clusterB) % 6];
         const double modIdx = std::clamp(0.18 + 0.55 * (double)(nv.cutoff / 14000.0f) + 0.20 * (double)nv.drive, 0.12, 0.85);
         k["algorithm"] = { 'i', std::to_string(nv.clusterA % 4) };
         k["feedback"]  = { 'f', Num(std::clamp(0.05 + 0.35 * (double)nv.resonance, 0.0, 0.55)) };
         k["volume"]    = { 'f', "0.88" };
         // Op 1 = carrier, Op 2..4 = harmonic modulators shaped by Brain 2's filter/amp envelopes
         const double ratios[4] = { 1.0, modR, (double)(1 + (nv.clusterB % 3)), 0.5 };
         const double levels[4] = { 0.95, modIdx, nv.bOn ? modIdx * 0.6 : 0.0, nv.bOn ? 0.25 : 0.0 };
         for (int o = 0; o < 4; o++)
         {
            const std::string idx = std::to_string(o + 1);
            k["ratio" + idx]   = { 'f', Num(ratios[o]) };
            k["fixed" + idx]   = { 'b', "0" };
            k["level" + idx]   = { 'f', Num(levels[o]) };
            k["attack" + idx]  = { 'f', Num(std::clamp((double)(o == 0 ? nv.aAttack : nv.fAttack), 1.0, 800.0)) };
            k["decay" + idx]   = { 'f', Num(std::clamp((double)(o == 0 ? nv.aDecay : nv.fDecay), 40.0, 2400.0)) };
            k["sustain" + idx] = { 'f', Num(std::clamp((double)(o == 0 ? nv.aSustain : nv.fSustain), 0.0, 1.0)) };
            k["release" + idx] = { 'f', Num(std::clamp((double)(o == 0 ? nv.aRelease : nv.fRelease), 30.0, 1800.0)) };
         }
         NotePick("neural:fm:c" + std::to_string(nv.clusterA));
         return k;
      }
      if (nv.engine == E::Partials)
      {
         k["volume"]   = { 'f', "0.88" };
         k["pitch"]    = { 'f', "0.0" };
         k["formant"]  = { 'f', Num(std::clamp((double)nv.aPos * 2.0 - 1.0, -0.8, 0.8)) };
         k["partials"] = { 'f', Num(std::clamp(0.30 + 0.65 * (double)(nv.cutoff / 14000.0f), 0.25, 1.0)) };
         k["morph"]    = { 'f', Num(std::clamp((double)nv.bPos, 0.0, 1.0)) };
         k["speed"]    = { 'f', Num(std::clamp(0.15 + 0.65 * (double)nv.lfoRate, 0.1, 0.85)) };
         k["noise"]    = { 'f', Num(std::clamp(0.03 + 0.18 * (double)nv.drive, 0.0, 0.25)) };
         k["release"]  = { 'f', Num(std::clamp((double)nv.aRelease, 80.0, 2200.0)) };
         k["loop"]     = { 'b', "1" };
         NotePick("neural:partials:c" + std::to_string(nv.clusterA));
         return k;
      }
      // Wavetable (default dual-engine layered synth)
      k["volume"] = { 'f', "0.9" };
      k["frequency"] = { 'f', "440" };
      k["glide"] = { 'f', "0" };
      k["pitchBend"] = { 'f', "0" };
      k["fmDepth"] = { 'f', "0" };
      k["fmMode"] = { 'i', "0" };
      Engine(k, 'a', nv.aTable, nv.aPos, nv.aUnison, nv.aDetune, nv.aOctave, nv.aLevel);
      if (nv.bOn)
      {
         Engine(k, 'b', nv.bTable, nv.bPos, nv.bUnison, nv.bDetune, nv.bOctave, nv.bMix);
         k["b.semi"] = { 'i', std::to_string(nv.bSemi) };
      }
      else
      {
         Engine(k, 'b', 0, kSaw, 1, 0.0, 0, 0.0);
         k["b.on"] = { 'b', "0" };
      }
      k["mix"] = { 'f', nv.bOn ? Num(nv.bMix) : "0" };
      for (char e : { 'a', 'b' })
      {
         EngineFilter(k, e, nv.filterType, nv.cutoff, nv.resonance, nv.filterEnvAmt, nv.fAttack, nv.fDecay, nv.fSustain, nv.fRelease);
         EngineAmp(k, e, nv.aAttack, nv.aDecay, nv.aSustain, nv.aRelease);
      }
      NotePick("neural:wavetable:c" + std::to_string(nv.clusterA) + "_" + std::to_string(nv.clusterB));
      return k;
   }

   // Attach rhythmic time-varying modulation (OfflineGraph::Motion) driven by Brain 2's LFO head.
   void AddNeuralMotion(std::vector<app::OfflineGraph::Motion>& motions, int nodeId, const NeuralSampleGen::SynthVoiceOutput& nv, bool isPad)
   {
      using E = NeuralSampleGen::SynthEngine;
      if (nv.lfoDepth < 0.14f && !isPad)
         return;
      app::OfflineGraph::Motion m;
      m.node = nodeId;
      m.periodBeats = isPad ? (32.0f - 20.0f * nv.lfoRate) : (16.0f - 10.0f * nv.lfoRate);
      m.phase = 0.0f;
      if (nv.engine == E::Wavetable)
      {
         m.key = "a.position";
         const float span = 0.12f + 0.38f * nv.lfoDepth;
         const float mid = std::clamp(nv.aPos, 0.22f, 0.78f);
         m.lo = std::max(0.02f, mid - span * 0.5f);
         m.hi = std::min(0.98f, mid + span * 0.5f);
         motions.push_back(m);
      }
      else if (nv.engine == E::Analog)
      {
         m.key = "cutoff";
         const float spread = 1.0f + 0.55f * nv.lfoDepth;
         m.lo = std::max(260.0f, nv.cutoff / spread);
         m.hi = std::min(15000.0f, nv.cutoff * spread);
         motions.push_back(m);
      }
      else if (nv.engine == E::Partials)
      {
         m.key = "morph";
         const float span = 0.15f + 0.40f * nv.lfoDepth;
         const float mid = std::clamp(nv.bPos, 0.25f, 0.75f);
         m.lo = std::max(0.02f, mid - span * 0.5f);
         m.hi = std::min(0.98f, mid + span * 0.5f);
         motions.push_back(m);
      }
   }

   NeuralSampleGen::Context MakeNeuralCtx(const GenStyle& st, const SampleStyles::Recipe& recipe, float bpm, int scale, int role, uint64_t salt, bool isPluck = false, bool isSound = false)
   {
      NeuralSampleGen::Context c;
      const uint32_t effSeed = isSound ? (recipe.soundSeed > 0 ? recipe.soundSeed : recipe.seed)
                                       : (recipe.noteSeed > 0 ? recipe.noteSeed : recipe.seed);
      c.seed = ((uint64_t)effSeed * 6364136223846793005ull + 1442695040888963407ull) ^ salt;
      c.familyIndex = NeuralSampleGen::FamilyIndex(st.family);
      c.role = role;
      c.minor = !(scale == MusicTime::kMajor || scale == MusicTime::kLydian || scale == MusicTime::kMixolydian || scale == MusicTime::kMajorPentatonic);
      c.bpm = bpm;
      c.tone = recipe.tone;
      c.energy = recipe.energy;
      c.space = recipe.space;
      c.mood = recipe.mood;
      c.variation = recipe.variation;
      c.isPluck = isPluck;
      return c;
   }
   // The note bank (tools/universe/note_bank.py): progressions and one-bar lines the owner's note library plays, as
   // degrees of the family the scale belongs to (a degree is a different chord in the other family).
   bool MinorFamily(int scale)
   {
      using namespace MusicTime;
      return !(scale == kMajor || scale == kLydian || scale == kMixolydian || scale == kMajorPentatonic);
   }
   // One of the pool: uniform (the same draw as ever) with no learned weights.
   int LeanedPick(const std::vector<int>& pool, const char* kind, Rng& r)
   {
      if (!gLean)
         return pool[(size_t)r.Range((int)pool.size())];
      std::vector<double> w(pool.size(), 1.0);
      double sum = 0.0;
      for (size_t i = 0; i < pool.size(); i++)
      {
         const auto it = gLean->find(std::string(gLeanPart) + "|" + kind + std::to_string(pool[i]));
         if (it != gLean->end())
            w[i] = it->second;
         sum += w[i];
      }
      double u = r.Uniform() * sum;
      for (size_t i = 0; i < pool.size(); i++)
         if ((u -= w[i]) <= 0.0)
            return pool[i];
      return pool.back();
   }
   // A progression as real songs use them: common ones often, the rest now and then, leaning further with a taste profile.
   [[maybe_unused]] const int* BankProg(int scale, Rng& r)
   {
      const int minor = MinorFamily(scale) ? 1 : 0;
      std::vector<double> w;
      std::vector<int> pool;
      double sum = 0.0;
      for (int i = 0; i < (int)(sizeof(kChordProgs) / sizeof(kChordProgs[0])); i++)
      {
         if (kChordProgs[i].minor != minor)
            continue;
         double lean = 1.0;
         if (gLean)
         {
            const auto it = gLean->find(std::string(gLeanPart) + "|prog:" + std::to_string(i));
            if (it != gLean->end())
               lean = it->second;
         }
         pool.push_back(i);
         w.push_back(kChordProgs[i].weight * lean);
         sum += w.back();
      }
      double u = r.Uniform() * sum;
      int pick = pool.back();
      for (size_t i = 0; i < pool.size(); i++)
         if ((u -= w[i]) <= 0.0)
         {
            pick = pool[i];
            break;
         }
      NotePick("prog:" + std::to_string(pick));
      return kChordProgs[pick].d;
   }
   // A bank line as 16 (degree, velocity 0..1) steps, velocity 0 a rest. The slight variation that makes one line many:
   // a note now and then steps to its neighbour degree, never the downbeat.
   std::vector<std::pair<int, double>> BankLine(int scale, bool bass, Rng& r)
   {
      std::vector<int> pool;
      for (int i = 0; i < (int)(sizeof(kNoteLines) / sizeof(kNoteLines[0])); i++)
         if (kNoteLines[i].minor == (MinorFamily(scale) ? 1 : 0) && kNoteLines[i].bass == (bass ? 1 : 0))
            pool.push_back(i);
      const int li = LeanedPick(pool, "line:", r);
      NotePick("line:" + std::to_string(li));
      const NoteLine& l = kNoteLines[li];
      std::vector<std::pair<int, double>> out(16, { 0, 0.0 });
      for (int i = 0; i < 16; i++)
         if (l.d[i] != '.')
         {
            int d = l.d[i] - 'a';
            if (i > 0 && r.Uniform() < 0.1)
               d += r.Range(2) ? 1 : -1;
            out[(size_t)i] = { d, (l.v[i] - '0') / 9.0 };
         }
      return out;
   }
   // A pluck is a note that is struck and then dies: a bright start that
   // closes fast. Each kit is a Wavetable voice whose own filter envelope
   // (octaves of sweep from a dark cutoff) gives the snap, whose amp envelope
   // has no sustain, and whose table is an instrument that is plucked or
   // struck. Ranges are drawn per take, so no two takes of a kit match.
   struct PluckKit
   {
      const char* name;
      int tableA, tableB;      // two tables to draw between (same when one)
      double posLo, posHi;     // wavetable position
      int filter;              // 1 = lp 12, 2 = lp 24
      double cutLo, cutHi;     // resting cutoff, Hz
      double amtLo, amtHi;     // filter envelope, octaves above the cutoff on the strike
      double ampLo, ampHi;     // amp decay, ms
      double resLo, resHi;
      int unisonLo, unisonHi;
      double detuneLo, detuneHi;
      double pitchLo, pitchHi; // strike pitch chirp, semitones
      int octaveLo, octaveHi;
   };
   const PluckKit kPluckKits[] = {
      { "string", 50, 50, 0.15, 0.85, 2, 450, 1400, 2.5, 4.5, 260, 720, 0.0, 0.25, 1, 2, 4, 14, 0, 0, 0, 1 },
      { "harp", 50, 53, 0.1, 0.6, 1, 900, 2400, 1.5, 3.0, 500, 1100, 0.0, 0.15, 1, 1, 0, 0, 0, 0, 0, 1 },
      { "mallet", 16, 49, 0.0, 0.6, 1, 2500, 6000, 0.5, 1.5, 150, 480, 0.0, 0.1, 1, 1, 0, 0, 0, 2, 0, 1 },
      { "kalimba", 55, 55, 0.05, 0.7, 1, 3000, 7000, 0.0, 1.0, 300, 800, 0.0, 0.1, 1, 1, 0, 0, 0, 0, 0, 1 },
      { "tine", 17, 17, 0.0, 0.7, 1, 2000, 5000, 1.0, 2.0, 300, 800, 0.0, 0.1, 1, 2, 3, 9, 0, 0, 0, 0 },
      { "saw stab", 24, 0, 0.45, 0.8, 2, 380, 1000, 3.5, 5.5, 160, 420, 0.0, 0.2, 3, 5, 10, 26, 0, 0, -1, 0 },
      { "squelch", 4, 35, 0.2, 0.7, 2, 300, 800, 4.0, 6.0, 140, 360, 0.3, 0.6, 1, 2, 3, 12, 0, 0, -1, 0 },
      { "fm pluck", 12, 32, 0.1, 0.7, 1, 4000, 9000, 0.0, 1.0, 180, 520, 0.0, 0.1, 1, 2, 2, 8, 3, 7, 0, 1 },
      { "glass", 11, 60, 0.1, 0.8, 1, 3500, 8000, 0.5, 1.5, 250, 700, 0.0, 0.2, 1, 3, 4, 14, 0, 1, 0, 1 },
   };
   // A pad is a note that swells in, holds and leaves slowly: the attack is
   // hundreds of ms to seconds, the filter opens with it, and the release hangs
   // into the reverb. Unison and width make it a field of sound rather than a line.
   struct PadKit
   {
      const char* name;
      int tableA, tableB;
      double posLo, posHi;
      int filter;
      double cutLo, cutHi;
      double amtLo, amtHi;     // filter swell, octaves
      double atkLo, atkHi;     // amp attack, ms
      double relLo, relHi;     // amp release, ms
      int unisonLo, unisonHi;
      double detuneLo, detuneHi;
      int octaveLo, octaveHi;
   };
   const PadKit kPadKits[] = {
      { "warm saw", 24, 0, 0.4, 0.8, 1, 500, 1600, 1.0, 2.5, 500, 2200, 2000, 4500, 5, 7, 12, 30, -1, 0 },
      { "strings", 0, 24, 0.55, 0.85, 1, 900, 2600, 0.5, 1.5, 700, 2800, 1800, 4000, 6, 8, 8, 20, 0, 0 },
      { "choir", 43, 5, 0.1, 0.7, 1, 1500, 4000, 0.3, 1.0, 500, 1800, 1800, 4200, 2, 4, 4, 12, 0, 0 },
      { "glass", 11, 60, 0.1, 0.9, 1, 3000, 9000, 0.0, 0.8, 600, 2600, 2200, 4500, 2, 5, 6, 18, 0, 1 },
      { "shimmer", 62, 63, 0.0, 1.0, 1, 2500, 8000, 0.0, 1.0, 900, 3000, 2500, 4500, 2, 4, 6, 20, 0, 1 },
      { "dark drone", 56, 59, 0.0, 1.0, 2, 250, 900, 1.0, 3.0, 1200, 3500, 2500, 4500, 2, 4, 2, 10, -2, -1 },
      { "organ", 14, 2, 0.0, 0.6, 1, 2000, 6000, 0.0, 0.5, 300, 900, 900, 2200, 1, 2, 2, 8, -1, 0 },
      { "soft keys", 17, 6, 0.0, 0.6, 1, 1500, 4500, 0.2, 1.0, 300, 1200, 1800, 4000, 1, 3, 3, 10, 0, 0 },
   };
   constexpr int kPadKitCount = (int)(sizeof(kPadKits) / sizeof(kPadKits[0]));
   constexpr int kPluckKitCount = (int)(sizeof(kPluckKits) / sizeof(kPluckKits[0]));
   // Which pluck kits a family plays (indices into kPluckKits): one draw from the shape stream, as before, but a psytrance
   // pluck is no longer a kalimba and an ambient one no longer a saw stab. A family not listed draws from every kit.
   int PluckKitFor(const char* family, Rng& r)
   {
      struct Palette { const char* family; int kits[5]; int n; };
      // 0 string, 1 harp, 2 mallet, 3 kalimba, 4 tine, 5 saw stab, 6 squelch, 7 fm pluck, 8 glass
      static const Palette kPalettes[] = {
         { "house", { 4, 5, 7, 2 }, 4 },        { "techno", { 7, 6, 2, 8 }, 4 },       { "trance", { 5, 7, 6, 8 }, 4 },
         { "breaks", { 5, 6, 7 }, 3 },          { "ambient", { 1, 3, 8, 0 }, 4 },      { "experimental", { 7, 8, 2, 3, 6 }, 5 },
         { "downtempo", { 0, 4, 3, 1 }, 4 },    { "retro", { 5, 4, 7 }, 3 },           { "hard", { 5, 6 }, 2 },
         { "piano", { 1, 0, 3, 4 }, 4 },        { "drum_and_bass", { 7, 8, 4, 5 }, 4 }, { "bass_music", { 7, 2, 8, 4 }, 4 },
      };
      for (const Palette& p : kPalettes)
         if (std::string(family) == p.family)
            return p.kits[r.Range(p.n)];
      return r.Range(kPluckKitCount);
   }
   // Which Piano node models the piano part plays per family: one draw from the piano stream. A techno piano is a dark
   // grand or a barking tine, a retro one a Wurli or a honky-tonk, an ambient one felt. Each model sits in two to four
   // families, so no one model piles up across cards. Bell Tine is left out: the piano critic rejects it every time
   // (it reads as a mallet), so it only cost redraws. A family not listed draws from every model.
   const char* PianoModelFor(const char* family, Rng& r)
   {
      struct Palette { const char* family; const char* models[4]; };
      static const Palette kPalettes[] = {
         { "house", { "Mark I", "Wurli 200A", "Suitcase", "Bright Grand" } },
         { "techno", { "Dark Grand", "Muted", "Barking Tine", "Soft Reed" } },
         { "trance", { "Bright Grand", "Grand", "Felt Piano", "Mark I" } },
         { "breaks", { "Wurli Bark", "Barking Tine", "Honky-Tonk", "Upright" } },
         { "ambient", { "Felt Piano", "Soft Reed", "Grand", "Wurli Vibrato" } },
         { "experimental", { "Muted", "Barking Tine", "Honky-Tonk", "Soft Reed" } },
         { "downtempo", { "Wurli Vibrato", "Suitcase", "Felt Piano", "Upright" } },
         { "retro", { "Wurli 200A", "Honky-Tonk", "Mark I", "Suitcase" } },
         { "hard", { "Bright Grand", "Barking Tine", "Upright", "Dark Grand" } },
         { "piano", { "Grand", "Upright", "Felt Piano", "Dark Grand" } },
         { "drum_and_bass", { "Mark I", "Suitcase", "Wurli Bark", "Muted" } },
         { "bass_music", { "Dark Grand", "Wurli Bark", "Muted", "Wurli 200A" } },
      };
      for (const Palette& p : kPalettes)
         if (std::string(family) == p.family)
            return p.models[r.Range(4)];
      static const char* const kAll[] = { "Mark I", "Suitcase", "Barking Tine", "Wurli 200A", "Wurli Vibrato", "Wurli Bark", "Soft Reed",
                                          "Grand", "Bright Grand", "Upright", "Felt Piano", "Honky-Tonk", "Dark Grand", "Muted" };
      return kAll[r.Range(14)];
   }
   // Which Wind node presets the winds part plays per family: one draw from the lead's real-voice stream. Each preset
   // sits in three to five families. No brass lean here: a family with one brass preset then played it on every brass
   // draw, every redraw included (a uk garage take failed all three on Brass Swell).
   const char* WindModelFor(const char* family, Rng& r)
   {
      struct Palette { const char* family; const char* models[3]; int n; };
      static const Palette kPalettes[] = {
         { "house", { "Tenor Sax", "Soft Horn", "Breathy Flute" }, 3 },     { "techno", { "Dark Clarinet", "Brass Swell", "Pan Flute" }, 3 },
         { "trance", { "Breathy Flute", "Brass Swell", "Solo Trumpet" }, 3 }, { "breaks", { "Tenor Sax", "Solo Trumpet", "Overblown Sax" }, 3 },
         { "ambient", { "Pan Flute", "Soft Horn", "Breathy Flute" }, 3 },   { "experimental", { "Overblown Sax", "Dark Clarinet", "Pan Flute" }, 3 },
         { "downtempo", { "Clarinet", "Tenor Sax", "Soft Horn" }, 3 },      { "retro", { "Solo Trumpet", "Clarinet", "Tenor Sax" }, 3 },
         { "hard", { "Overblown Sax", "Brass Swell" }, 2 },                 { "piano", { "Clarinet", "Soft Horn", "Breathy Flute" }, 3 },
         { "drum_and_bass", { "Dark Clarinet", "Overblown Sax", "Solo Trumpet" }, 3 },
         { "bass_music", { "Brass Swell", "Dark Clarinet", "Clarinet" }, 3 },
      };
      for (const Palette& p : kPalettes)
         if (std::string(family) == p.family)
            return p.models[r.Range(p.n)];
      static const char* const kAll[] = { "Solo Trumpet", "Soft Horn", "Brass Swell", "Clarinet", "Dark Clarinet", "Tenor Sax", "Overblown Sax",
                                          "Breathy Flute", "Pan Flute" };
      return kAll[r.Range(9)];
   }
   bool PianoModelIsElectric(const std::string& m)
   {
      return m == "Mark I" || m == "Suitcase" || m == "Bell Tine" || m == "Barking Tine" || m == "Wurli 200A" || m == "Wurli Vibrato" ||
             m == "Wurli Bark" || m == "Soft Reed";
   }

   // Native Field Synth voices adapted from the Dec 2026 Music Kits system
   // (crack_to_node.py, sounds.py, acid.py, press.py). Bare names, no sigils,
   // single-state per-note variation to stay well inside Field's 128-register cap.
   std::string EscapeFieldCode(const std::string& raw)
   {
      std::string out;
      out.reserve(raw.size() + 32);
      for (char ch : raw)
      {
         if (ch == '\\')
            out += "\\\\";
         else if (ch == '\n')
            out += "\\n";
         else
            out += ch;
      }
      return out;
   }

   Params MakeFieldSynthParams(const std::string& code, int maxVoices,
                               const std::vector<std::pair<const char*, double>>& pvals)
   {
      Params p;
      p["code"] = { 's', EscapeFieldCode(code) };
      p["maxVoices"] = { 'i', std::to_string(maxVoices) };
      p["field_nextParamId"] = { 'i', std::to_string((int)pvals.size() + 1) };
      std::string mapStr;
      for (size_t i = 0; i < pvals.size(); i++)
      {
         if (i > 0)
            mapStr += ",";
         mapStr += std::string(pvals[i].first) + ":" + std::to_string(i + 1);
         p[std::string("p.") + pvals[i].first] = { 'f', Num(pvals[i].second) };
      }
      p["field_paramMap"] = { 's', mapStr };
      return p;
   }

   // 2-stage pitch dive + smooth attack bloom + cubic saturation + bandpass click
   // (spectrogram-fitted against real club kicks in musickits/crack_to_node.py).
   const char* const kFieldKickCode =
      "param float sweep_hz = 110 [10,400]\n"
      "param float sweep_rate = 30 [4,80]\n"
      "param float chirp_hz = 200 [0,1500]\n"
      "param float chirp_rate = 160 [40,500]\n"
      "param float rise_s = 0.008 [0.0004,0.03]\n"
      "param float decay_s = 0.28 [0.03,0.8]\n"
      "param float drive = 0.35 [0,1.5]\n"
      "param float click_amt = 0.35 [0,1.2]\n"
      "param float click_hz = 1800 [500,9000]\n"
      "param float click_decay = 0.02 [0.002,0.08]\n"
      "state float a = 9\n"
      "state float ns = 0\n"
      "state float ph = 0\n"
      "state float r0 = 0.5\n"
      "a = if(noteOn > 0.5, 0, a + 1 / sr)\n"
      "r0 = if(noteOn > 0.5, fract(r0 * 97.31 + freq * 0.13), r0)\n"
      "v = 0.94 + 0.12 * r0\n"
      "f = freq + sweep_hz * exp(0 - a * sweep_rate) + chirp_hz * exp(0 - a * chirp_rate)\n"
      "ph = if(noteOn > 0.5, 0, (ph + f / sr) % 1)\n"
      "ns = (ns + 1) % 9973\n"
      "nz = 2 * fract(sin(ns * 12.9898) * 43758.5453) - 1\n"
      "att = 1 - exp(0 - a / rise_s)\n"
      "env = att * exp(0 - a / (decay_s * v))\n"
      "s = sin(6.283185 * ph)\n"
      "b = tanh((s + 0.25 * drive * s * s * s) * (1 + 3.8 * drive) * env)\n"
      "ck = svf_bp(nz, click_hz, 1.4) * (click_amt * v) * exp(0 - a / click_decay)\n"
      "out = tanh(b + ck) * 0.85";

   // 2-mode drum body with pitch drop + shaped noise wire + soft saturation.
   const char* const kFieldSnareCode =
      "param float tone = 0.45 [0,1]\n"
      "param float rattle = 0.6 [0,1]\n"
      "param float length = 0.11 [0.03,0.6]\n"
      "param float bright = 0.35 [0,1]\n"
      "param float shell = 0.55 [0,1]\n"
      "param float ringing = 0.55 [0.2,4]\n"
      "state float a = 9\n"
      "state float ns = 0\n"
      "state float p1 = 0\n"
      "state float p2 = 0\n"
      "state float lw = 0\n"
      "state float l2 = 0\n"
      "a = if(noteOn > 0.5, 0, a + 1 / sr)\n"
      "f = freq * (1 + 0.7 * exp(0 - a * 70))\n"
      "p1 = (p1 + f / sr) % 1\n"
      "p2 = (p2 + f * 1.72 / sr) % 1\n"
      "ns = (ns + 1) % 9973\n"
      "nz = 2 * fract(sin(ns * 12.9898) * 43758.5453) - 1\n"
      "lw = lw + 0.12 * (nz - lw)\n"
      "h = nz - lw\n"
      "l2 = l2 + (0.2 + 0.7 * bright) * (h - l2)\n"
      "body = (sin(6.283185 * p1) + shell * sin(6.283185 * p2)) * exp(0 - a / (length * ringing))\n"
      "wire = l2 * (0.75 * exp(0 - a / length) + 0.6 * exp(0 - a * 160))\n"
      "out = tanh((body * tone + wire * rattle * 1.7) * 1.6) * 0.62 * min(a / 0.0006, 1)";

   // 3-osc inharmonic FM metallic ring + HPF noise; noteNum cleanly chooses shut vs open decay.
   const char* const kFieldHatCode =
      "param float metal = 0.45 [0,1]\n"
      "param float shut = 0.032 [0.008,0.2]\n"
      "param float ring = 0.18 [0.05,1]\n"
      "param float grain = 0.65 [0,1]\n"
      "param float cut = 6600 [300,8000]\n"
      "param float hold = 1.5 [0.5,4]\n"
      "state float a = 9\n"
      "state float ns = 0\n"
      "state float q1 = 0\n"
      "state float q2 = 0\n"
      "state float q3 = 0\n"
      "state float d = 0.032\n"
      "a = if(noteOn > 0.5, 0, a + 1 / sr)\n"
      "d = if(noteOn > 0.5, if(noteNum > 59, ring, shut), d)\n"
      "q1 = (q1 + 337 / sr) % 1\n"
      "q2 = (q2 + 487.7 / sr) % 1\n"
      "q3 = (q3 + 845.1 / sr) % 1\n"
      "ns = (ns + 1) % 9973\n"
      "nz = 2 * fract(sin(ns * 12.9898) * 43758.5453) - 1\n"
      "m = sin(6.283185 * q1 + 5 * sin(6.283185 * q3 + 4 * sin(6.283185 * q2)))\n"
      "z = svf_hp(m * metal * 1.4 + nz * grain, cut, 0.35)\n"
      "out = z * exp(0 - a / (d * hold)) * min(a / 0.0005, 1) * 0.9";

   // Native 3-burst (~11 ms) handclap + tail (replaces Delay mono-folding loop).
   const char* const kFieldClapCode =
      "param float spread = 0.011 [0.004,0.03]\n"
      "param float tail = 0.12 [0.03,0.6]\n"
      "param float bright = 0.4 [0,1]\n"
      "param float thump = 0 [0,1]\n"
      "state float a = 9\n"
      "state float ns = 0\n"
      "state float lw = 0\n"
      "state float hw = 0\n"
      "a = if(noteOn > 0.5, 0, a + 1 / sr)\n"
      "ns = (ns + 1) % 9973\n"
      "nz = 2 * fract(sin(ns * 12.9898) * 43758.5453) - 1\n"
      "hw = hw + 0.09 * (nz - hw)\n"
      "x = nz - hw\n"
      "lw = lw + (0.2 + 0.6 * bright) * (x - lw)\n"
      "k = floor(min(a / spread, 3))\n"
      "b = a - k * spread\n"
      "e = if(k < 3, exp(0 - b * 330), exp(0 - b / tail))\n"
      "out = lw * e * 1.05 + thump * 0.45 * sin(6.283185 * 95 * a) * exp(0 - a * 45)";

   // Resonant acid mono synth with per-note squelch/decay/shape/slide variation.
   const char* const kFieldAcidCode =
      "param float low = 190 [40,2000]\n"
      "param float squelch = 6.5 [0.5,14]\n"
      "param float jump = 2.2 [0,5]\n"
      "param float decay = 0.15 [0.02,2]\n"
      "param float shape = 0.2 [0,1]\n"
      "param float wild = 0.55 [0,1]\n"
      "param float grind = 2.0 [0,6]\n"
      "param float body = 0.30 [0,1]\n"
      "param float release = 0.008 [0.001,1]\n"
      "state float fr = 55\n"
      "state float ra = 0.5\n"
      "state float a = 9\n"
      "state float g = 0\n"
      "state float ph = 0\n"
      "a = if(noteOn > 0.5, 0, a + 1 / sr)\n"
      "g = g + (gate - g) / (sr * release)\n"
      "ra = if(noteOn > 0.5, fract(ra * 97.31 + freq), ra)\n"
      "rb = fract(ra * 7.3)\n"
      "rc = fract(ra * 13.7) * wild\n"
      "fr = fr + (freq - fr) / (sr * (0.0015 + 0.03 * rc * rc * rc * rc))\n"
      "ph = (ph + fr / sr) % 1\n"
      "w = sin(6.283185 * ph)\n"
      "s = mix(2 * ph - 1, tanh(5 * w), clamp(shape + wild * (rb - 0.5), 0, 1))\n"
      "cut = min(low * exp(jump * (1 - rc * 0.7) * exp(0 - a / (decay * (1 + wild * (2 * rb - 0.8))))), 7000)\n"
      "f = svf_lp(s, cut, squelch * (1 - wild * 0.45 * ra))\n"
      "out = (tanh(f * grind) * 0.7 + body * w) * g * 0.4";
}

namespace SampleStyles
{
const char* PartName(Part p)
{
   static const char* const kNames[] = { "all", "synths", "pads", "plucks", "percussion", "drums", "bass", "fx", "foley", "keys", "leads", "textures", "kicks", "snares", "hats", "toms", "strings", "winds", "piano" };
   const int i = (int)p;
   return i >= 0 && i < (int)Part::Count ? kNames[i] : kNames[0];
}

int Count() { return (int)(sizeof(kGenStyles) / sizeof(kGenStyles[0])); }

Style At(int i)
{
   const GenStyle& s = kGenStyles[std::clamp(i, 0, Count() - 1)];
   return { s.id, s.name, s.family };
}

int Find(const std::string& id)
{
   for (int i = 0; i < Count(); i++)
      if (id == kGenStyles[i].id)
         return i;
   return -1;
}

void SetPickWeights(std::shared_ptr<const std::map<std::string, double>> weights)
{
   std::atomic_store(&gPickWeights, std::move(weights));
}

Compiled Compile(const Recipe& recipe)
{
   Compiled out;
   PickScope picks(out.picks);
   const auto lean = recipe.personal ? std::atomic_load(&gPickWeights) : nullptr;
   gLean = lean.get();
   gLeanPart = PartName(recipe.part);
   const int si = Find(recipe.style);
   if (si < 0)
   {
      out.error = "unknown style " + recipe.style;
      return out;
   }
   const GenStyle& st = kGenStyles[si];
   Rng rng(std::string(st.id) + ":" + std::to_string(recipe.seed));
   const int cardBpm = rng.Int(st.bpmLo, st.bpmHi);
   const int cardRoot = rng.Range(12);
   const std::vector<std::string> scales = Split(st.scales);
   const int scale = scales.empty() ? 0 : std::stoi(rng.Choice(scales));
   // The player's own habits (empty when off or not yet learned): how hard
   // the generator leans on them. A card stays a direction, not a rule.
   const UserStyle::Profile& user = UserStyle::Get();
   const bool mine = recipe.personal && user.valid;
   int root0 = recipe.key >= 0 ? recipe.key % 12 : cardRoot;
   int scale0 = recipe.scale >= 0 ? recipe.scale : scale;
   if (mine && user.hasPitch)
   {
      // The root the player lands on most, drawn by how often they play it, and
      // the card's scale that holds the most of what they play from that root.
      if (recipe.key < 0 && rng.Uniform() < std::min(0.95, (double)user.pitchW + 0.15))
      {
         double r = rng.Uniform();
         for (int i = 0; i < 12; i++)
         {
            r -= user.pitchClass[i];
            if (r <= 0.0)
            {
               root0 = i;
               break;
            }
         }
      }
      if (recipe.scale < 0 && !scales.empty())
      {
         double best = -1.0;
         for (const std::string& sc : scales)
         {
            const int id = std::stoi(sc);
            const MusicTime::ScaleDef& def = MusicTime::ScaleTable(id);
            double fit = 0.0;
            for (int k = 0; k < def.count; k++)
               fit += user.pitchClass[(root0 + def.intervals[k]) % 12];
            if (fit > best)
            {
               best = fit;
               scale0 = id;
            }
         }
      }
   }
   // No history yet: lean the root toward where catalogue music sits. Spotify's whole-catalogue count
   // (Ning, 2015) puts G major at 10.7% and C major at 10.2%, with the guitar and piano keys next; the
   // other weights are an estimate in that spirit. Its own stream, so nothing else moves.
   if (recipe.personal && recipe.key < 0 && !(mine && user.hasPitch))
   {
      static const double kPrior[12] = { 10.2, 3.0, 9.0, 4.0, 6.5, 6.0, 3.5, 10.7, 4.0, 8.0, 5.0, 4.0 }; // C .. B
      Rng pr(std::string("prior:") + std::to_string(recipe.seed));
      if (pr.Uniform() < 0.6)
      {
         double total = 0.0, r;
         for (double w : kPrior)
            total += w;
         r = pr.Uniform() * total;
         for (int i = 0; i < 12; i++)
         {
            r -= kPrior[i];
            if (r <= 0.0)
            {
               root0 = i;
               break;
            }
         }
      }
   }
   // Tempo: where the player usually runs the transport, when they have a history of it.
   float myBpm = 0.0f, bpmW = 0.0f;
   bool tempoFromUser = false;
   if (recipe.personal && recipe.bpm <= 0.0f && UserStyle::DrawTempo(rng.Uniform(), myBpm, bpmW) && rng.Uniform() < bpmW)
      tempoFromUser = true, out.bpm = std::clamp(myBpm + (float)rng.Uniform(-1.5, 1.5), (float)st.bpmLo * 0.6f, (float)st.bpmHi * 1.6f);
   else
      out.bpm = recipe.bpm > 0.0f ? recipe.bpm : (float)cardBpm;
   // Energy and mood lean the tempo (busier and brighter feel faster), within
   // reach of the card's band; a set tempo is the player's and stays.
   auto leanTempo = [&]()
   {
      if (recipe.bpm > 0.0f || tempoFromUser || (recipe.energy == 0.0f && recipe.mood == 0.0f))
         return;
      out.bpm = std::round(out.bpm * (1.0f + 0.15f * recipe.energy + 0.05f * recipe.mood) * 10.0f) / 10.0f;
   };
   leanTempo();
   // Mood swaps the scale family when the card picked it: mode is the
   // strongest single happy/sad cue in music, so a minor card turns major.
   // A strong mood takes a seven-note scale: a pentatonic has no full triads,
   // so its chords never sound plainly major or minor. Dark and driving is
   // tense (harmonic minor: the raised seventh pulls); dark and calm is sad.
   if (recipe.scale < 0)
   {
      using namespace MusicTime;
      if (recipe.mood > 0.35f)
         switch (scale0)
         {
            case kNaturalMinor: case kHarmonicMinor: case kMelodicMinor: case kPhrygian: case kLocrian: case kMinorPentatonic: case kBlues:
            case kMajorPentatonic: scale0 = kMajor; break;
            case kDorian: scale0 = kMixolydian; break;
            default: break;
         }
      else if (recipe.mood < -0.35f)
         switch (scale0)
         {
            case kMajor: case kMajorPentatonic: case kMinorPentatonic: case kBlues: case kNaturalMinor:
               scale0 = recipe.energy > 0.35f || recipe.mood < -0.85f ? kHarmonicMinor : kNaturalMinor; break;
            case kLydian: case kMixolydian: scale0 = kDorian; break;
            default: break;
         }
   }
   out.root = root0;
   out.scale = scale0;
   const int root = out.root;
   const Part part = recipe.part;
   const bool full = part == Part::Full;
   // Each of kick and bass alone matches the library's loops of its part, but summed in the full mix they put 39% of
   // the power at 40-80 Hz against 19% in the library's electronic full mixes, and the loudness match then turns the
   // mids down to 0.34x (mix_bands.py). In the full mix only, both sit lower; no draw moves.
   const float fullLowDb = full ? -6.0f : 0.0f;
   // Every layer is built whatever the part, so the random stream stays the
   // same and a part is that layer of the seed's full mix; a layer the part
   // leaves out goes no further than the mixer (the offline graph renders
   // only what reaches the tap). The drums still feed the sidechains.
   // Strings ride the pads path (bowed) or the plucks path (plucked), on the String node; the choice has its own stream.
   const bool stringsPart = part == Part::Strings;
   const bool bowed = stringsPart && Rng(std::string("strings:") + std::to_string(recipe.seed)).Uniform() < 0.5;
   const bool pads = part == Part::Pads || bowed, plucks = part == Part::Plucks || (stringsPart && !bowed);
   const bool wantBass = full || part == Part::Synths;
   bool wantChords = full || pads || plucks;
   const bool wantMotif = wantBass;
   // Pads and plucks play the chords on a voice whose envelope is set for
   // them (the seeded spread runs attacks up to 4 s, which is neither). The
   // voice and envelope come from their own stream, so nothing else moves.
   Rng shapeRng(std::string("shape:") + std::to_string(recipe.seed));
   std::string shapedVoice;
   Params shapedEnv;
   double padWet = 0.45, padDecay = 3.0, padDelayMix = 0.25, padDelayFb = 40.0, padDelayBeats = 0.75;
   bool padDelay = false;
   bool pluckArp = true;
   double pluckRate = 0.25, pluckGate = 50.0, pluckStab = 1.0;
   int pluckMode = 0, pluckOctaves = 2;
   if (pads || plucks)
   {
      const bool analog = shapeRng.Range(2) == 0 && !plucks && !pads;
      shapedVoice = analog ? "Analog" : "Wavetable";
      const PluckKit* kit = plucks ? &kPluckKits[PluckKitFor(st.family, shapeRng)] : nullptr;
      const PadKit* pk = pads ? &kPadKits[shapeRng.Range(kPadKitCount)] : nullptr;
      if (pads)
         shapedVoice = "Wavetable";
      const char* const keys[4] = { analog ? "attack" : "a.ampAttack", analog ? "decay" : "a.ampDecay", analog ? "sustain" : "a.ampSustain",
                                    analog ? "release" : "a.ampRelease" };
      // A pluck rings about as long as this player holds a note.
      const double theirDecay = mine && user.durW > 0.0f ? std::clamp((double)user.durBeats * 60.0 / out.bpm * 1000.0 * 0.8, 60.0, 600.0) : 0.0;
      double decay = pads ? shapeRng.Uniform(800.0, 1600.0) : shapeRng.Uniform(kit->ampLo, kit->ampHi);
      if (plucks && theirDecay > 0.0)
         decay += (theirDecay - decay) * user.durW;
      const double env[4] = { pads ? shapeRng.Uniform(pk->atkLo, pk->atkHi) : shapeRng.Uniform(1.0, 5.0),
                              decay,
                              pads ? shapeRng.Uniform(0.7, 0.9) : 0.0,
                              pads ? shapeRng.Uniform(pk->relLo, pk->relHi) : shapeRng.Uniform(80.0, 200.0) };
      double fin[4] = { env[0], env[1], env[2], env[3] };
      // Where this player leaves the envelope knobs (milliseconds here; the habit is log2 seconds).
      // Their own stream, so the sound's other draws do not move when the habit does.
      if (mine)
      {
         Rng habit(std::string("habit:") + std::to_string(recipe.seed));
         const char* const roles[4] = { "env.attack", "env.decay", "env.sustain", "env.release" };
         for (int i = 0; i < 4; i++)
         {
            float v = 0.0f, w = 0.0f;
            const double u = habit.Uniform(), pick = habit.Uniform();
            if (!UserStyle::DrawKnob(roles[i], u, v, w) || pick >= w)
               continue;
            const double theirs = i == 2 ? std::clamp((double)v, 0.0, 1.0) : std::clamp(std::exp2((double)v) * 1000.0, 1.0, 4000.0);
            // Pluck decay is already pulled toward the note length; the habit only nudges that.
            const double share = (i == 1 && plucks) ? 0.5 : 1.0;
            fin[i] += (theirs - fin[i]) * share * w;
         }
         fin[2] = plucks ? 0.0 : fin[2]; // a pluck has no sustain
      }
      for (int i = 0; i < 4; i++)
         shapedEnv[keys[i]] = { 'f', Num(std::round(fin[i] * 1000.0) / 1000.0) };
      if (pads)
      {
         CleanWavetable(shapedEnv);
         auto put = [&](const char* k, double v) { shapedEnv[k] = { 'f', Num(std::round(v * 1000.0) / 1000.0) }; };
         auto putI = [&](const char* k, int v) { shapedEnv[k] = { 'i', std::to_string(v) }; };
         putI("a.table", shapeRng.Range(2) == 0 ? pk->tableA : pk->tableB);
         put("a.position", shapeRng.Uniform(pk->posLo, pk->posHi));
         putI("a.filterType", pk->filter);
         put("a.cutoff", shapeRng.Uniform(pk->cutLo, pk->cutHi));
         put("a.resonance", shapeRng.Uniform(0.0, 0.25));
         // The swell: the filter opens over about the same time the amp does.
         put("a.filterAmount", shapeRng.Uniform(pk->amtLo, pk->amtHi));
         put("a.filterAttack", fin[0] * shapeRng.Uniform(0.8, 1.6));
         put("a.filterDecay", shapeRng.Uniform(1200.0, 3500.0));
         put("a.filterSustain", shapeRng.Uniform(0.3, 0.8));
         put("a.filterRelease", fin[3]);
         putI("a.unison", pk->unisonLo + shapeRng.Range(pk->unisonHi - pk->unisonLo + 1));
         put("a.detune", shapeRng.Uniform(pk->detuneLo, pk->detuneHi));
         put("a.stereoWidth", shapeRng.Uniform(0.6, 1.0));
         putI("a.octave", pk->octaveLo + shapeRng.Range(pk->octaveHi - pk->octaveLo + 1));
         padWet = shapeRng.Uniform(0.35, 0.7);
         padDecay = shapeRng.Uniform(2.5, 7.0);
         padDelay = shapeRng.Uniform() < 0.6;
         padDelayMix = shapeRng.Uniform(0.15, 0.4);
         padDelayFb = shapeRng.Uniform(30.0, 60.0);
         padDelayBeats = shapeRng.Range(2) == 0 ? 0.75 : 1.5;
      }
      if (plucks)
      {
         CleanWavetable(shapedEnv);
         auto put = [&](const char* k, double v) { shapedEnv[k] = { 'f', Num(std::round(v * 1000.0) / 1000.0) }; };
         auto putI = [&](const char* k, int v) { shapedEnv[k] = { 'i', std::to_string(v) }; };
         putI("a.table", shapeRng.Range(2) == 0 ? kit->tableA : kit->tableB);
         put("a.position", shapeRng.Uniform(kit->posLo, kit->posHi));
         putI("a.filterType", kit->filter);
         put("a.cutoff", shapeRng.Uniform(kit->cutLo, kit->cutHi));
         put("a.resonance", shapeRng.Uniform(kit->resLo, kit->resHi));
         // The snap: the filter opens on the strike and closes in a share of the note's life.
         put("a.filterAmount", shapeRng.Uniform(kit->amtLo, kit->amtHi));
         put("a.filterAttack", 0.0);
         put("a.filterDecay", std::max(40.0, fin[1] * shapeRng.Uniform(0.3, 0.8)));
         put("a.filterSustain", 0.0);
         put("a.filterRelease", 60.0);
         putI("a.unison", kit->unisonLo + shapeRng.Range(kit->unisonHi - kit->unisonLo + 1));
         put("a.detune", shapeRng.Uniform(kit->detuneLo, kit->detuneHi));
         put("a.stereoWidth", shapeRng.Uniform(0.2, 0.9));
         if (kit->pitchHi > 0.0)
         {
            put("a.pitchAmount", shapeRng.Uniform(kit->pitchLo, kit->pitchHi));
            put("a.pitchAttack", 0.0);
            put("a.pitchDecay", shapeRng.Uniform(18.0, 55.0));
            put("a.pitchSustain", 0.0);
            put("a.pitchRelease", 20.0);
         }
         putI("a.octave", kit->octaveLo + shapeRng.Range(kit->octaveHi - kit->octaveLo + 1));
      }
      // How the plucks are played: an arpeggio at some rate, or chord stabs.
      pluckArp = shapeRng.Uniform() < 0.78;
      static const double kRates[] = { 0.125, 0.25, 0.25, 0.5, 0.1667 };
      pluckRate = kRates[shapeRng.Range(5)];
      pluckMode = shapeRng.Range(6);
      pluckOctaves = 1 + shapeRng.Range(3);
      pluckGate = shapeRng.Uniform(25.0, 70.0);
      static const double kStab[] = { 0.5, 1.0, 1.0, 2.0 };
      pluckStab = kStab[shapeRng.Range(4)];
      // Some takes are a real instrument: plucked and hammered strings, a bowed section. On its own stream.
      Rng rv(std::string("real:chords:") + std::to_string(recipe.seed));
      if (stringsPart)
      {
         shapedVoice = "String";
         shapedEnv = bowed ? RealVoice("String", { "Violin Bowed", "Cello Bowed" }, rv)
                           : RealVoice("String", { "Nylon Guitar", "Steel Guitar", "Concert Harp", "Violin Pizzicato", "Cello Pizzicato", "Struck Dulcimer" }, rv);
      }
      else if (plucks && rv.Uniform() < 0.35)
      {
         shapedVoice = "String";
         shapedEnv = RealVoice("String", { "Nylon Guitar", "Steel Guitar", "Concert Harp", "Violin Pizzicato", "Cello Pizzicato", "Struck Dulcimer" }, rv);
      }
      else if (pads && rv.Uniform() < 0.25)
      {
         shapedVoice = "String";
         shapedEnv = RealVoice("String", { "Violin Bowed", "Cello Bowed" }, rv);
      }
      if (plucks && !stringsPart)
      {
         // A hand on the pluck, one a take (its own stream: no other draw moves). Same-kit and same-model plucks from
         // different cards were near-duplicates (cross-family 0.40): the strike, the tone and the ring now move per take.
         Rng hp(std::string("hand:pluck:") + std::to_string(recipe.seed));
         auto nudge = [&](const char* key, double lo, double hi, double mul) {
            if (auto it = shapedEnv.find(key); it != shapedEnv.end())
               it->second.second = Num(std::round(std::clamp(mul > 0.0 ? std::stod(it->second.second) * std::exp2(hp.Uniform(-mul, mul))
                                                                         : std::stod(it->second.second) + hp.Uniform(lo, hi), lo < 0.0 ? 0.0 : lo,
                                                   mul > 0.0 ? 1e9 : 0.95) * 1000.0) / 1000.0);
         };
         if (shapedVoice == "String")
         {
            for (const char* key : { "hardness", "position", "body" })
               nudge(key, -0.15, 0.15, 0.0);
            nudge("tone", -0.05, 0.2, 0.0); // brighter more than darker, as with the cutoff
            nudge("decay", 0.0, 0.0, 0.5);
         }
         else
         {
            if (auto it = shapedEnv.find("a.cutoff"); it != shapedEnv.end()) // up more than down: the 8 kHz air stays
               it->second.second = Num(std::round(std::min(16000.0, std::stod(it->second.second) * std::exp2(hp.Uniform(-0.15, 0.45)))));
            nudge("a.filterDecay", 0.0, 0.0, 0.5);
            nudge("a.position", -0.12, 0.12, 0.0);
         }
      }
   }

   std::set<std::string> ban;
   for (const std::string& b : Split(st.ban))
      ban.insert(b);
   auto pick = [&](const char* list) -> std::string
   {
      std::vector<std::string> ok;
      for (const std::string& n : Split(list))
         if (!ban.count(n) && TypeOf(n) != nullptr)
            ok.push_back(n);
      return ok.empty() ? std::string() : rng.Choice(ok);
   };
   // A card is a direction, not a rule: two in five times a voice comes from
   // any card's pool, so one card + part does not always sound the same.
   auto pickVoice = [&](const char* list) -> std::string
   {
      if (rng.Uniform() < 0.4)
      {
         std::vector<std::string> any;
         for (int i = 0; i < Count(); i++)
            for (const std::string& n : Split(kGenStyles[i].synth))
               if (!ban.count(n) && TypeOf(n) != nullptr && std::find(any.begin(), any.end(), n) == any.end())
                  any.push_back(n);
         if (!any.empty())
            return rng.Choice(any);
      }
      return pick(list);
   };
   auto seed = [&]() { return rng.Range(1 << 30); };
   // A step's gate, drawn toward how long this player holds a note.
   auto myGate = [&](double card, double stepBeats) -> double
   {
      if (!mine || user.durW <= 0.0f || stepBeats <= 0.0)
         return card;
      const double theirs = std::clamp((double)user.durBeats / stepBeats * 100.0, 15.0, 100.0);
      return card + (theirs - card) * user.durW;
   };

   Graph g;
   g.variation = recipe.variation;
   g.tone = std::clamp(recipe.tone, -1.0f, 1.0f);
   g.energy = std::clamp(recipe.energy, -1.0f, 1.0f);
   g.space = std::clamp(recipe.space, -1.0f, 1.0f);
   g.mood = std::clamp(recipe.mood, -1.0f, 1.0f);
   std::vector<std::pair<int, float>> chans; // (node, gain dB)
   std::set<int> lowNodes; // channels that stay dry and centred on the send bus: the kit and the full mix's bass
   std::vector<int> synths;
   int layers = 0; // layers the full mix has, whatever the part keeps

   // `clean`: a melodic voice keeps only an echo or a chorus, set by hand. Drive, saturation, crushing and a second
   // filter drawn at random are what made the synths distorted and muddy (owner's review, 2026-10-29). The card's
   // picks are drawn either way, so every part after keeps its draws.
   auto chain = [&](int src, int fxN, bool clean = false)
   {
      int end = src;
      for (int i = 0; i < fxN; i++)
      {
         const std::string n = pick(st.fx);
         if (n.empty())
            break;
         const int sd = seed();
         int id = 0;
         if (!clean)
            id = g.Add(n, sd);
         else if (n == "Delay")
         {
            Rng fr(std::string("cleanfx:") + std::to_string(sd));
            id = g.Add("Delay", sd, F({ { "mix", fr.Uniform(0.15, 0.25) }, { "timeMs", (fr.Uniform() < 0.6 ? 0.75 : 0.5) * 60000.0 / out.bpm },
                                         { "feedback", fr.Uniform(25.0, 40.0) }, { "tone", -0.2 }, { "sync", 0.0 }, { "wow", 0.0 }, { "flutter", 0.0 },
                                         { "saturation", 0.0 }, { "diffusion", 0.0 } })); // sync off, or timeMs is ignored
         }
         else if (n == "Chorus")
         {
            Rng fr(std::string("cleanfx:") + std::to_string(sd));
            id = g.Add("Chorus", sd, F({ { "mix", fr.Uniform(0.2, 0.35) }, { "delay", fr.Uniform(10.0, 16.0) }, { "depth", fr.Uniform(2.0, 5.0) },
                                          { "rate", fr.Uniform(0.2, 0.6) }, { "spread", 0.8 } }));
         }
         if (id == 0)
            continue;
         g.Connect(end, id, false);
         end = id;
      }
      return end;
   };
   auto noteChain = [&](int src, const char* list)
   {
      int cur = src;
      for (const std::string& nf : Split(list))
      {
         const int id = g.Add(nf, seed(), NoteFx(nf));
         g.Connect(cur, id, true);
         cur = id;
      }
      return cur;
   };
   // Nothing sits below E1 (41 Hz): lower than that is felt, not heard, and vanishes on most speakers.
   auto degreeNote = [&](int deg, int octave) {
      int n = MusicTime::DegreeToNote(deg, octave + 1, root, out.scale);
      while (n < 28)
         n += 12;
      return n;
   };

   // Drums: the card's 16-step lanes over two bars, each hit breathing a
   // little, ghost notes between the beats and maybe a fill into bar 3.
   // Drums and percussion are the card's lanes split in two (kick, snare,
   // hats | clap, toms, bell). A card with no drums asked for drums gets a
   // plain kit; one with no percussion plays its kit's figures on the
   // percussion sounds (snare on clap, kick on low tom, open hat on high
   // tom, closed hat on bell).
   const char* lanes[8];
   bool hasDrums = false;
   for (int i = 0; i < 8; i++)
   {
      lanes[i] = st.drums[i] != nullptr ? st.drums[i] : "";
      hasDrums = hasDrums || *lanes[i] != 0;
   }
   const bool subPart = part == Part::Kicks || part == Part::Snares || part == Part::Hats || part == Part::Toms;
   const bool drumPart = part == Part::Drums || part == Part::Percussion || subPart;
   auto none = [&](int from) { return !*lanes[from] && !*lanes[from + 1] && !*lanes[from + 2] && !*lanes[from + 3]; };
   if (drumPart && none(0) && ((part != Part::Percussion && part != Part::Toms) || none(4)))
   {
      lanes[0] = "x...x...x...x...";
      lanes[1] = "....x.......x...";
      lanes[2] = "..x...x...x...x.";
      hasDrums = true;
   }
   if ((part == Part::Percussion || part == Part::Toms) && none(4))
   {
      lanes[4] = lanes[1];
      lanes[5] = lanes[0];
      lanes[6] = lanes[3];
      lanes[7] = lanes[2];
      hasDrums = true;
   }
   // A genre feel for the drum family: its own stream, so nothing else moves.
   // Direction, not rules: one skeleton per feel, the hits then breathe as usual.
   if (drumPart)
   {
      Rng feel(std::string("feel:") + std::to_string(recipe.seed));
      struct Feel { const char* k; const char* s; const char* h; const char* o; const char* c; double lo, hi; };
      static const Feel kFeels[] = {
         { "x...x...x...x...", "....x.......x...", "..x...x...x...x.", "..o...o...o...o.", "....x.......x...", 118, 128 },   // house
         { "x...x...x...x...", "................", "xxxxxxxxxxxxxxxx", "..o...o...o...o.", "....x.......x...", 126, 136 },   // techno
         { "x.....x...x.....", "....x.......x...", "x.x.x.x.x.x.x.x.", "......o.......o.", "....x.......x...", 86, 98 },     // boom bap
         { "x.......x.x.....", "........x.......", "xxxxxxxxxxxxxxxx", "......o.......o.", "........x.......", 134, 148 },  // trap
         { "x.........x.....", "....x.......x...", "x.x.x.x.x.x.x.x.", "......o.........", "....x.......x...", 170, 176 },  // dnb
         { "x.....x.....x...", "....x..x..x.x...", "x.x.x.x.x.x.x.x.", "........o.......", "....x.......x...", 112, 140 },  // breakbeat
      };
      const int nf = (int)(sizeof(kFeels) / sizeof(kFeels[0]));
      const Feel& f = kFeels[feel.Range(nf)];
      const bool own = recipe.bpm > 0.0f || tempoFromUser;
      if (subPart && !own)
      {
         out.bpm = (float)feel.Uniform(f.lo, f.hi);
         leanTempo();
      }
      if (subPart)
      {
         lanes[0] = f.k;
         lanes[1] = f.s;
         lanes[2] = f.h;
         lanes[3] = f.o;
         lanes[4] = f.c;
         if (!*lanes[1])
            lanes[1] = "....x.......x...";
         lanes[5] = "x...............";
         lanes[6] = "........x.......";
         lanes[7] = "..x.....x.....x.";
         hasDrums = true;
      }
      // Hats, toms and percussion play a groove of their own, not just the
      // feel's skeleton: closed hat, open hat | low tom, high tom | clap, bell.
      if (part == Part::Hats)
      {
         static const char* kHats[][2] = {
            { "x.x.x.x.x.x.x.x.", "......o.......o." },   // eighths
            { "xoxoxoxoxoxoxoxo", "" },                    // sixteenths, accented
            { "x.o.x.o.x.o.x.o.", "..x...x...x...x." },    // offbeat open
            { "x.x.xxx.x.x.xxxx", "" },                    // trap rolls
            { "x..x..x..x..x..x", "" },                    // dotted
            { "x.......x.......", "....o.......o..." },    // sparse
            { "xoxxxoxoxoxxxoxo", "..............o." },    // ghosted sixteenths
            { "x.xxx.x.x.xxx.x.", "......x.......x." },    // broken
            { "o.x.o.x.o.x.o.xx", "" },                    // swung eighths with a push
            { "xxx.xxx.xxx.xxx.", "...x.......x...." },    // triplet feel
         };
         const int pick = feel.Range((int)(sizeof(kHats) / sizeof(kHats[0])));
         lanes[2] = kHats[pick][0];
         lanes[3] = kHats[pick][1];
      }
      if (part == Part::Snares && feel.Uniform() < 0.6)
         lanes[4] = ""; // a snare on its own, no clap on top
      if (part == Part::Toms)
      {
         static const char* kToms[][2] = {
            { "x...............", "........x......." },
            { "x..x..x.........", "..........x.x..." },
            { "x.......x.x.....", "....x.......x..x" },
            { "x.x.............", "......x.x.x....." },
            { "x..x....x..x....", "..x...x...x..x.." },
            { "x...x...x...x...", "..x...x...x...xx" },
         };
         const int pick = feel.Range((int)(sizeof(kToms) / sizeof(kToms[0])));
         lanes[5] = kToms[pick][0];
         lanes[6] = kToms[pick][1];
      }
   }
   if (part == Part::Percussion)
   {
      Rng feel(std::string("perc:") + std::to_string(recipe.seed));
      static const char* kPerc[][4] = {
         { "....x.......x...", "x..x..x.........", "........x.x.....", "..x...x...x...x." },
         { "....x..x....x...", "x.....x...x.....", "..x.x.....x.x...", "x.x.x.x.x.x.x.x." },
         { "................", "x..x....x..x....", "....x..x....x..x", "o.o.o.o.o.o.o.o." },
         { "....x.......x.x.", "x.......x.......", "..x.....x.x.....", "..o..o..o..o..o." },
         { "..x...x...x...x.", "x...x.......x...", "......x.x.......", "x.....x.....x..." },
         { "....x.......x...", "x..x..x..x..x...", "..x..x..x..x..x.", "o...o...o...o..." },
      };
      const int pick = feel.Range((int)(sizeof(kPerc) / sizeof(kPerc[0])));
      lanes[4] = kPerc[pick][0];
      lanes[5] = kPerc[pick][1];
      lanes[6] = kPerc[pick][2];
      lanes[7] = kPerc[pick][3];
      hasDrums = true;
   }
   if (part == Part::Drums)
      lanes[4] = lanes[5] = lanes[6] = lanes[7] = "";
   if (part == Part::Percussion)
      lanes[0] = lanes[1] = lanes[2] = lanes[3] = "";
   if (part == Part::Kicks)
      lanes[1] = lanes[2] = lanes[3] = lanes[4] = lanes[5] = lanes[6] = lanes[7] = "";
   if (part == Part::Snares)
      lanes[0] = lanes[2] = lanes[3] = lanes[5] = lanes[6] = lanes[7] = "";
   if (part == Part::Hats)
      lanes[0] = lanes[1] = lanes[4] = lanes[5] = lanes[6] = lanes[7] = "";
   if (part == Part::Toms)
      lanes[0] = lanes[1] = lanes[2] = lanes[3] = lanes[4] = lanes[7] = ""; // no bell: it is the high metallic ring

   // The Drums part plays a groove of its genre, not the card's one figure (owner's review, 2026-10-29: "after some
   // generation the pattern repeats"). A groove is a skeleton, hats and maybe ghost notes, each a figure several
   // Groove MIDI drummers share, put together from the genres whose drummers play the card's family: breaks and
   // drum & bass take funk and hip-hop breaks at their own tempo, as jungle does; four-on-the-floor families keep the
   // kick and backbeat and take the hats and ghosts; bass music is half-time. Its own stream: only this part moves.
   std::string bank[4], clap909;
   if (part == Part::Drums && hasDrums)
   {
      Rng gb(std::string("groove-bank:") + std::to_string(recipe.seed));
      const std::string fam = st.family;
      enum { kFunk, kHiphop, kRock, kPop, kSoul, kReggae, kLatin, kAfrobeat, kNewOrleans, kDance };
      std::vector<int> pool;
      const bool four = fam == "house" || fam == "techno" || fam == "trance" || fam == "hard";
      const bool half = fam == "bass_music";
      if (fam == "breaks" || fam == "drum_and_bass")
         pool = { kFunk, kFunk, kHiphop, kRock };
      else if (fam == "downtempo" || fam == "piano")
         pool = { kHiphop, kFunk, kSoul, kPop, kLatin };
      else if (fam == "retro")
         pool = { kRock, kPop, kDance };
      else if (four)
         pool = { kFunk, kLatin, kAfrobeat, kDance, kRock };
      else if (half)
         pool = { kHiphop, kFunk };
      else
         pool = { kFunk, kHiphop, kRock, kLatin, kAfrobeat };
      auto inPool = [&](int genre) { return std::find(pool.begin(), pool.end(), genre) != pool.end(); };
      std::vector<const GrooveSkeleton*> sk;
      std::vector<const GrooveHats*> hs;
      std::vector<const GrooveGhosts*> gh;
      for (const GrooveSkeleton& x : kGrooveSkeletons)
         if (inPool(x.genre))
            sk.push_back(&x);
      for (const GrooveHats& x : kGrooveHats)
         if (inPool(x.genre))
            hs.push_back(&x);
      for (const GrooveGhosts& x : kGrooveGhosts)
         if (inPool(x.genre))
            gh.push_back(&x);
      if (!sk.empty() && !hs.empty())
      {
         const GrooveSkeleton& s0 = *sk[(size_t)gb.Range((int)sk.size())];
         const GrooveHats& h0 = *hs[(size_t)gb.Range((int)hs.size())];
         std::string kick = s0.k, snare = s0.s;
         if (four)
         {
            kick = "x...x...x...x...";
            snare = *lanes[1] ? std::string(lanes[1]) : std::string("....x.......x...");
            snare.resize(16, '.');
         }
         else if (half)
         {
            snare = "........x.......";
            for (int i = 6; i <= 9; i++) // the half-time backbeat on 3 stands alone
               kick[(size_t)i] = '.';
         }
         if (!gh.empty() && gb.Uniform() < 0.6)
         {
            const std::string gs = gh[(size_t)gb.Range((int)gh.size())]->s;
            for (int i = 0; i < 16; i++)
               if (snare[(size_t)i] == '.' && gs[(size_t)i] == 'o')
                  snare[(size_t)i] = 'o';
         }
         bank[0] = kick, bank[1] = snare, bank[2] = h0.h, bank[3] = h0.o;
         // Four-on-the-floor takes the hats, open hat and clap of a 909 pattern on about half its takes (item 17):
         // drawn after the Groove MIDI draws, so the other half is unchanged.
         if (four && gb.Uniform() < 0.5)
         {
            std::vector<const Groove909*> nine;
            for (const Groove909& x : kGroove909)
               if (x.four)
                  nine.push_back(&x);
            const Groove909& g = *nine[(size_t)gb.Range((int)nine.size())];
            bank[2] = g.h, bank[3] = g.o;
            if (std::string(g.c).find('x') != std::string::npos)
               clap909 = g.c;
         }
         if (bank[3].find_first_not_of('.') == std::string::npos)
            bank[3].clear();
         for (int i = 0; i < 4; i++)
            lanes[i] = bank[i].c_str();
         if (!four)
            lanes[4] = ""; // the skeleton's snare is the backbeat; a card clap on top doubles it
         else if (!clap909.empty())
            lanes[4] = clap909.c_str();
      }
   }

   Rng criticRng(std::string("critic:") + st.id + ":" + std::to_string(recipe.seed));
   std::string propLanes[8];
   float drumNov = 0.0f, drumSync = 0.0f, melNov = 0.0f;
   float neuralKickDensity = 0.25f, neuralSwing = -1.0f;
   bool hasNeuralFx = false;
   NeuralSampleGen::SynthVoiceOutput lastNeuralFx;
   if (hasDrums && !subPart && part != Part::Percussion && std::string(st.family) != "ambient")
   {
      // Brain 1B: Neural Drum Groove + Expression CVAE (replaces deterministic hat-mutating ProposeGroove).
      const auto gCtx = MakeNeuralCtx(st, recipe, out.bpm, out.scale, 5, 0x67007E11ull);
      const auto ng = NeuralSampleGen::GenerateGroove(gCtx, lanes);
      for (int i = 0; i < 8; i++)
      {
         propLanes[i] = ng.lanes32[i];
         lanes[i] = propLanes[i].c_str();
      }
      drumSync = ng.syncopation;
      neuralKickDensity = ng.kickDensity;
      neuralSwing = ng.swing;
      drumNov = 0.7f;
      if (part == Part::Drums)
         lanes[4] = lanes[5] = lanes[6] = lanes[7] = "";
   }

   // Energy thins or fills the closed hats: the cheapest measured lever on how
   // busy a groove feels (groove-2h). Calm keeps the eighths, then quarters;
   // driving fills the eighths, then every sixteenth with ghosts between.
   std::string hatLane;
   const char* cardHats = lanes[2];
   if (lanes[2] && *lanes[2] && std::abs(recipe.energy) > 0.3f)
   {
      std::string h = lanes[2];
      h.resize(16, '.');
      const int keep = recipe.energy < -0.7f ? 4 : 2;
      std::string thin = h;
      for (int k = 0; k < 16; k++)
      {
         if (recipe.energy < 0.0f && k % keep)
            thin[(size_t)k] = '.';
         else if (recipe.energy > 0.0f && thin[(size_t)k] == '.' && (k % 2 == 0 || recipe.energy > 0.7f))
            thin[(size_t)k] = k % 2 ? 'o' : 'x';
      }
      if (thin.find_first_not_of('.') != std::string::npos)
      {
         hatLane = thin;
         lanes[2] = hatLane.c_str();
      }
   }

   int drums = 0, duckKey = 0;
   bool is808Kick = false;
   if (hasDrums)
   {
      // A swung card plays a real machine's swing (MPC 3000 / SP 1200 16ths, item 17): one within 0.12 of the card's,
      // else the nearest. Its own stream.
      float swing = neuralSwing >= 0.0f ? (0.65f * neuralSwing + 0.35f * st.swing) : st.swing;
      if (neuralSwing < 0.0f && st.swing > 0.02f)
      {
         std::vector<float> near;
         float best = kSwing909[0];
         for (float v : kSwing909)
         {
            if (std::abs(v - st.swing) <= 0.12f)
               near.push_back(v);
            if (std::abs(v - st.swing) < std::abs(best - st.swing))
               best = v;
         }
         Rng sr(std::string("swing909:") + std::to_string(recipe.seed));
         swing = near.empty() ? best : near[(size_t)sr.Range((int)near.size())];
      }
      Params force = F({ { "swing", swing }, { "volume", 0.9 } });
      force["steps"] = { 'i', "32" };
      force["rate"] = { 'i', "12" };
      force["run"] = { 'b', "1" };
      const char* fillLane = nullptr;
      const int fillIdx[] = { 1, 4, 5, 2 }; // snare, clap, tom, closed hat
      for (int li : fillIdx)
         if (*lanes[li])
         {
            fillLane = lanes[li];
            break;
         }
      const int fn = (fillLane != nullptr && rng.Uniform() < st.fill) ? 2 + rng.Range(3) : 0;
      // Velocity feel: one metric accent depth per take, downbeats over 8ths over 16ths, drawn wide from
      // theory (feel.json's corpus bands are the critic's limits, not a target). Its own stream, so the
      // patterns and the kit voicing do not move when the feel does.
      Rng fr(std::string("feel:") + std::to_string(recipe.seed));
      const double accentDepth = std::min(0.45, fr.Uniform(0.0, 0.32) * (0.6 + 0.8 * st.groove));
      static const double kLaneAccent[8] = { 0.6, 0.6, 1.0, 0.8, 0.6, 0.8, 0.8, 1.0 }; // hats carry the alternation
      // The hats energy added or took away draw from their own stream: the
      // shared one is spent on the card's lane exactly as with the dots at
      // zero, so the voices picked after it stay the same sample.
      Rng hx(std::string("hats:") + std::to_string(recipe.seed));
      for (int i = 0; i < 8; i++)
      {
         const std::string lane = "lane" + std::to_string(i);
         force[lane + "_path"] = { 's', DrumSequencerNode::KitDir() + "/" + kKitFiles[i] + ".wav" };
         force[lane + "_volume"] = { 'f', Num(i == 2 ? 0.55 : part == Part::Percussion && i == 5 ? 0.6 : i == 0 ? 0.85 * std::pow(10.0, fullLowDb / 20.0) : 0.85) };
         const std::string pat = lanes[i];
         const std::string cardPat = i == 2 && !hatLane.empty() ? std::string(cardHats) : pat;
         const bool ghostLane = i == 1 || i == 2 || i == 3 || i == 4;
         auto stepVel = [&](const std::string& p, int k, Rng& r)
         {
            const char c = p.empty() ? '.' : p[(size_t)(k % (int)p.size())];
            double v = c == 'x' ? 1.0 : c == 'o' ? 0.45 : 0.0;
            if (v > 0.0)
            {
               const double metric = k % 4 == 0 ? 1.0 : k % 2 == 0 ? 0.72 : 0.5;
               v *= 1.0 - 2.0 * accentDepth * kLaneAccent[i] * (1.0 - metric);
               v = std::clamp(v + r.Uniform(-0.12, 0.12) * st.groove, 0.2, 1.0);
            }
            if (v > 0.0 && mine && user.hasVelocity)
               v = std::clamp(v * (1.0 + (std::clamp(user.velMean / 0.75, 0.6, 1.15) - 1.0) * user.velW), 0.2, 1.0); // as hard as they play
            else if (!p.empty() && ghostLane && k % 2 == 1 && r.Uniform() < 0.22 * st.groove * (1.0 + 2.0 * (mine && user.hasTiming ? user.offGrid * user.timingW : 0.0)))
               v = 0.18 + 0.1 * r.Uniform();
            return v;
         };
         for (int k = 0; k < 32; k++)
         {
            double v = stepVel(cardPat, k, rng);
            if (cardPat != pat)
            {
               const char was = cardPat[(size_t)(k % 16)], now = pat[(size_t)(k % 16)];
               if (now == '.')
                  v = 0.0;
               else if (now != was)
                  v = stepVel(pat, k, hx);
            }
            if (fn > 0 && k >= 32 - fn)
            {
               if (lanes[i] == fillLane)
                  v = 0.55 + 0.45 * (k - (32 - fn) + 1) / fn;
               else if (i == 0 && k == 31)
                  v = 0.0;
            }
            force[lane + "_step" + std::to_string(k)] = { 'f', Num(std::round(v * 1000.0) / 1000.0) };
         }
      }
      // Each take voices its own kit: a character that shapes every lane, then
      // each lane's pitch, decay, snap and place in the stereo field. Its own
      // stream, so the grooves above do not move when the voicing does.
      Rng dr(std::string("drum:") + std::to_string(recipe.seed));
      struct Character { double pitch, decay, snap, spread; };
      static const Character kChars[] = { { 0.0, 0.35, 0.5, 0.3 },   // tight
                                          { -3.0, 0.0, 0.0, 0.2 },   // boomy
                                          { 2.0, 0.2, 0.9, 0.5 },    // crunchy
                                          { -1.0, 0.1, -0.5, 0.4 },  // soft
                                          { 4.0, 0.5, 0.7, 0.6 } };  // snappy
      const Character& cr = kChars[dr.Range(5)];
      const bool lowLane[8] = { true, false, false, false, false, true, false, false };
      for (int i = 0; i < 8; i++)
      {
         const std::string lane = "lane" + std::to_string(i);
         // Sample kicks, snares and toms sit lower: a kick under its pitch, a snare with body, toms at tom pitch.
         static const double kLower[8] = { -1.0, -3.0, 0.0, 0.0, 0.0, -3.0, -4.0, 0.0 };
         const double pitch = cr.pitch * (lowLane[i] ? 0.5 : 1.0) + dr.Uniform(-4.0, 4.0) * (lowLane[i] ? 0.6 : 1.0) + (subPart || part == Part::Drums ? kLower[i] : 0.0);
         force[lane + "_pitch"] = { 'f', Num(std::round(pitch * 100.0) / 100.0) };
         force[lane + "_finetune"] = { 'f', Num(std::round(dr.Uniform(-30.0, 30.0))) };
         force[lane + "_decay"] = { 'f', Num(std::round(std::clamp(cr.decay + dr.Uniform(-0.2, 0.3), 0.0, 0.85) * 100.0) / 100.0) };
         force[lane + "_transient"] = { 'f', Num(std::round(std::clamp(cr.snap + dr.Uniform(-0.4, 0.4), -1.0, 1.0) * 100.0) / 100.0) };
         const double pan = (i == 0 || i == 1) ? 0.0 : dr.Uniform(-cr.spread, cr.spread);
         force[lane + "_pan"] = { 'f', Num(std::round(pan * 100.0) / 100.0) };
      }
      // The genre's own kick and snare: decay and kick body from the real packs of the style (GenerateSamplesKits.inc),
      // each still a little different per take. Its own stream, so no other draw moves.
      if (!std::getenv("INFINITE_NOGENREKIT"))
         for (const GenKit& gk : kGenKits)
            if (std::strcmp(gk.id, st.id) == 0)
            {
               Rng gr(std::string("genrekit:") + std::to_string(recipe.seed));
               auto put = [&](int i, const char* k, double v) { force["lane" + std::to_string(i) + k] = { 'f', Num(std::round(v * 100.0) / 100.0) }; };
               put(0, "_decay", std::clamp(gk.kickDecay * gr.Uniform(0.8, 1.25), 0.03, 0.85));
               put(1, "_decay", std::clamp(gk.snareDecay * gr.Uniform(0.8, 1.25), 0.03, 0.85));
               put(0, "_pitch", gk.kickSemis + gr.Uniform(-1.0, 1.0));
               put(0, "_transient", std::clamp((double)gk.kickTransient + gr.Uniform(-0.15, 0.15), -1.0, 1.0));
               break;
            }
      // A kick or hat built from a synth, in place of the sample, two takes in five:
      // pitch-dropped sub kicks from tight to 808, and metallic hats.
      struct Replace { int lane; int node; float gain; };
      std::vector<Replace> synthDrums;
      auto lanePattern = [&](int li, double base, std::vector<double>& v)
      {
         v.assign(16, 0.0);
         const std::string pat = lanes[li];
         for (int k = 0; k < 16; k++)
         {
            const char c = pat.empty() ? '.' : pat[(size_t)k];
            v[(size_t)k] = c == 'x' ? 1.0 : c == 'o' ? base : 0.0;
         }
      };
      auto drumSeq = [&](int li, int note, double gate, int& outNode)
      {
         std::vector<double> v;
         lanePattern(li, 0.5, v);
         Params p = F({ { "rateBeats", 0.25 }, { "gatePercent", gate } });
         p["steps"] = { 'i', "16" };
         p["rateMode"] = { 'i', "0" };
         for (int k = 0; k < 16; k++)
         {
            p["note" + std::to_string(k)] = { 'i', std::to_string(note) };
            p["en" + std::to_string(k)] = { 'b', v[(size_t)k] > 0.0 ? "1" : "0" };
            p["vel" + std::to_string(k)] = { 'f', Num(v[(size_t)k] > 0.0 ? v[(size_t)k] : 0.0) };
         }
         outNode = g.Add("Note Sequencer", dr.Range(1 << 30), p);
      };
      auto noiseVoice = [&](int filter, double cut, double res, double dec, double vol)
      {
         Params nn = F({ { "volume", vol }, { "osc1Vol", 0.0 }, { "osc2Vol", 0.0 }, { "sub", 0.0 }, { "noise", 1.0 }, { "attack", 0.0 },
                         { "decay", dec }, { "sustain", 0.0 }, { "release", dec * 0.5 }, { "cutoff", cut }, { "resonance", res },
                         { "voices", 1.0 }, { "keyTrack", 0.0 } });
         nn["filterType"] = { 'i', std::to_string(filter) };
         return g.Add("Analog", dr.Range(1 << 30), nn);
      };
      auto toneVoice = [&](double drop, double dropMs, double decMs, int table, double cutoff)
      {
         Params k = F({ { "mix", 0.45 }, { "volume", 0.9 }, { "a.cutoff", cutoff }, { "a.resonance", 0.0 }, { "a.filterAmount", 0.0 },
                        { "a.ampAttack", 0.0 }, { "a.ampSustain", 0.0 }, { "a.pitchSustain", 0.0 }, { "a.pitchRelease", 20.0 },
                        { "a.ampRelease", 30.0 }, { "a.detune", 0.0 }, { "a.warpAmount", 0.0 }, { "fmDepth", 0.0 } });
         CleanWavetable(k);
         k["a.table"] = { 'i', std::to_string(table) };
         k["a.unison"] = { 'i', "1" };
         k["a.filterType"] = { 'i', "1" };
         k["a.octave"] = { 'i', "0" };
         k["a.pitchAmount"] = { 'f', Num(drop) };
         k["a.pitchDecay"] = { 'f', Num(dropMs) };
         k["a.ampDecay"] = { 'f', Num(decMs) };
         return g.Add("Wavetable", dr.Range(1 << 30), k);
      };
      // Music Kits Field Synth drum stream (separate stream so unrelated draws stay stable).
      Rng mk(std::string("musickits:drums:") + std::to_string(recipe.seed));
      if (*lanes[0] && dr.Uniform() < (part == Part::Kicks ? 0.95 : subPart ? 0.75 : 0.4))
      {
         int sq = 0;
         static const int kKinds[4] = { 1, 0, 1, 2 };
         const int kind = kKinds[dr.Range(4)]; // 0 punch, 1 808 (twice as likely), 2 thump
         is808Kick = (kind == 1);
         drumSeq(0, 29 + dr.Range(7), 90.0, sq); // 46-73 Hz: the kick's fundamental, audible on a small speaker too
         if (kind != 1 && mk.Uniform() < 0.65)
         {
            // Spectrogram-informed 2-stage pitch dive + sub bloom + bandpass click kick (musickits/crack_to_node.py).
            const bool nocturnal = mk.Uniform() < 0.5;
            const double sweepHz = nocturnal ? mk.Uniform(60.0, 115.0) : mk.Uniform(80.0, 165.0);
            const double sweepRate = nocturnal ? mk.Uniform(26.0, 42.0) : mk.Uniform(18.0, 36.0);
            const double chirpHz = nocturnal ? mk.Uniform(120.0, 240.0) : mk.Uniform(180.0, 420.0);
            const double chirpRate = nocturnal ? mk.Uniform(160.0, 280.0) : mk.Uniform(100.0, 220.0);
            const double riseS = mk.Uniform(0.004, 0.016);
            const double decayS = kind == 2 ? mk.Uniform(0.28, 0.40) : mk.Uniform(0.18, 0.34);
            const double drive = mk.Uniform(0.22, 0.68);
            const double clickAmt = mk.Uniform(0.18, 0.56);
            const double clickHz = mk.Uniform(950.0, 2800.0);
            const double clickDecay = mk.Uniform(0.012, 0.042);
            const Params fp = MakeFieldSynthParams(kFieldKickCode, 1, {
               { "sweep_hz", sweepHz }, { "sweep_rate", sweepRate },
               { "chirp_hz", chirpHz }, { "chirp_rate", chirpRate },
               { "rise_s", riseS }, { "decay_s", decayS },
               { "drive", drive }, { "click_amt", clickAmt },
               { "click_hz", clickHz }, { "click_decay", clickDecay }
            });
            const int sy = g.Add("Field Synth", 0, fp);
            g.Connect(sq, sy, true);
            force["lane0_volume"] = { 'f', "0" };
            synthDrums.push_back({ 0, sy, -3.0f + fullLowDb });
         }
         else
         {
            Params k = F({ { "mix", 0.45 }, { "volume", 0.9 }, { "a.position", dr.Uniform(0.0, 0.3) }, { "a.cutoff", 9000.0 }, { "a.resonance", 0.0 },
                           { "a.filterAmount", 0.0 }, { "a.ampAttack", 0.0 }, { "a.ampSustain", 0.0 }, { "a.pitchAttack", 0.0 },
                           { "a.pitchSustain", 0.0 }, { "a.pitchRelease", 20.0 }, { "a.ampRelease", 30.0 }, { "a.detune", 0.0 },
                           { "a.warpAmount", 0.0 }, { "fmDepth", 0.0 } });
            CleanWavetable(k);
            k["a.table"] = { 'i', kind == 2 ? "10" : "0" };
            k["a.unison"] = { 'i', "1" };
            k["a.filterType"] = { 'i', "1" };
            k["b.on"] = { 'b', "0" };
            k["a.octave"] = { 'i', "0" };
            k["a.pitchAmount"] = { 'f', Num(kind == 0 ? dr.Uniform(14.0, 26.0) : kind == 1 ? dr.Uniform(8.0, 16.0) : dr.Uniform(20.0, 36.0)) };
            k["a.pitchDecay"] = { 'f', Num(kind == 0 ? dr.Uniform(18.0, 40.0) : kind == 1 ? dr.Uniform(50.0, 110.0) : dr.Uniform(25.0, 60.0)) };
            k["a.ampDecay"] = { 'f', Num(kind == 0 ? dr.Uniform(200.0, 340.0) : kind == 1 ? dr.Uniform(600.0, 1100.0) : dr.Uniform(300.0, 520.0)) };
            const int sy = g.Add("Wavetable", dr.Range(1 << 30), k);
            g.Connect(sq, sy, true);
            force["lane0_volume"] = { 'f', "0" };
            synthDrums.push_back({ 0, sy, -3.0f + fullLowDb });
            if (dr.Uniform() < 0.45) // a 2-5 ms noise click on the front, 0.5-2.2 kHz: SubLab's attacks (item 16, click_measure.py)
            {
               const int ck = noiseVoice(2, dr.Uniform(500.0, 2200.0), 0.1, dr.Uniform(2.0, 5.0), 0.8);
               g.Connect(sq, ck, true);
               synthDrums.push_back({ 0, ck, -13.0f });
            }
         }
      }
      if (*lanes[2] && dr.Uniform() < (part == Part::Hats ? 0.9 : subPart ? 0.75 : 0.35))
      {
         int sq = 0;
         if (mk.Uniform() < 0.65)
         {
            // Field Synth metallic hat (musickits/sounds.py): noteNum 42 (closed) cleanly separates from open (>59).
            drumSeq(2, 42, 20.0, sq);
            const Params hp = MakeFieldSynthParams(kFieldHatCode, 1, {
               { "metal", mk.Uniform(0.32, 0.62) }, { "shut", mk.Uniform(0.018, 0.048) },
               { "ring", mk.Uniform(0.12, 0.24) }, { "grain", mk.Uniform(0.55, 0.82) },
               { "cut", mk.Uniform(6000.0, 7800.0) }, { "hold", mk.Uniform(1.0, 1.45) }
            });
            const int sy = g.Add("Field Synth", 0, hp);
            g.Connect(sq, sy, true);
            force["lane2_volume"] = { 'f', "0" };
            synthDrums.push_back({ 2, sy, -6.5f });
         }
         else
         {
            // A hat is mostly noise: band-passed hiss around 7-9 kHz with a short decay, and only a little ring of metal under it.
            drumSeq(2, 84, 20.0, sq);
            const int hz = noiseVoice(8, dr.Uniform(6500.0, 9500.0), dr.Uniform(0.15, 0.4), dr.Uniform(22.0, 80.0), 0.8);
            g.Connect(sq, hz, true);
            force["lane2_volume"] = { 'f', "0" };
            synthDrums.push_back({ 2, hz, -7.0f });
            if (dr.Uniform() < 0.6)
            {
               Params h = F({ { "transient", dr.Uniform(0.5, 1.6) }, { "decay", dr.Uniform(0.02, 0.07) }, { "stiffness", dr.Uniform(0.8, 2.0) },
                              { "filterCutoff", dr.Uniform(7000.0, 16000.0) }, { "filterResonance", dr.Uniform(0.0, 0.3) },
                              { "volume", 0.7 }, { "width", dr.Uniform(0.2, 0.8) } });
               h["material"] = { 'i', std::to_string(dr.Range(8)) };
               const int sy = g.Add("Metallic", dr.Range(1 << 30), h);
               g.Connect(sq, sy, true);
               synthDrums.push_back({ 2, sy, -18.0f });
            }
         }
      }
      // A snare, clap or toms from a synth, each about one take in three: noise
      // through a band for the crack, a dropped sine for the body.
      if (*lanes[1] && dr.Uniform() < (part == Part::Snares ? 0.9 : subPart ? 0.75 : 0.33))
      {
         int sq = 0;
         drumSeq(1, 49 + dr.Range(7), 25.0, sq); // 140-210 Hz body, the snare's fundamental
         if (mk.Uniform() < 0.6)
         {
            // Field Synth 2-mode body + noise wire snare (musickits/sounds.py).
            const Params sp = MakeFieldSynthParams(kFieldSnareCode, 1, {
               { "tone", mk.Uniform(0.38, 0.60) }, { "rattle", mk.Uniform(0.40, 0.72) },
               { "length", mk.Uniform(0.075, 0.145) }, { "bright", mk.Uniform(0.20, 0.45) },
               { "shell", mk.Uniform(0.42, 0.68) }, { "ringing", mk.Uniform(0.45, 0.85) }
            });
            const int sy = g.Add("Field Synth", 0, sp);
            g.Connect(sq, sy, true);
            force["lane1_volume"] = { 'f', "0" };
            synthDrums.push_back({ 1, sy, -4.0f });
         }
         else
         {
            const int nz = noiseVoice(dr.Range(2) ? 6 : 2, dr.Uniform(1500.0, 4500.0), dr.Uniform(0.05, 0.3), dr.Uniform(60.0, 160.0), 0.8);
            g.Connect(sq, nz, true);
            const int bd = toneVoice(dr.Uniform(6.0, 12.0), dr.Uniform(15.0, 45.0), dr.Uniform(110.0, 220.0), dr.Range(2) ? 0 : 10, 4500.0);
            g.Connect(sq, bd, true);
            force["lane1_volume"] = { 'f', "0" };
            synthDrums.push_back({ 1, nz, -6.0f });
            synthDrums.push_back({ 1, bd, -3.0f });
         }
      }
      if (*lanes[4] && dr.Uniform() < (subPart ? 0.75 : 0.33))
      {
         int sq = 0;
         drumSeq(4, 60, 20.0, sq);
         if (mk.Uniform() < 0.75)
         {
            // Native 3-burst clap (musickits/sounds.py): avoids mono-folding Delay feedback loop.
            const Params cp = MakeFieldSynthParams(kFieldClapCode, 1, {
               { "spread", mk.Uniform(0.0085, 0.0135) }, { "tail", mk.Uniform(0.085, 0.16) },
               { "bright", mk.Uniform(0.26, 0.56) }, { "thump", mk.Uniform(0.0, 0.18) }
            });
            const int sy = g.Add("Field Synth", 0, cp);
            g.Connect(sq, sy, true);
            force["lane4_volume"] = { 'f', "0" };
            synthDrums.push_back({ 4, sy, -4.5f });
         }
         else
         {
            const int nz = noiseVoice(6, dr.Uniform(900.0, 2800.0), dr.Uniform(0.1, 0.6), dr.Uniform(90.0, 280.0), 0.9);
            g.Connect(sq, nz, true);
            // The 909 clap is one noise burst retriggered about four times, ~11 ms apart.
            const int bursts = g.Add("Delay", dr.Range(1 << 30), F({ { "mix", 0.5 }, { "timeMs", dr.Uniform(9.0, 16.0) }, { "feedback", dr.Uniform(0.3, 0.5) } }));
            g.Connect(nz, bursts, false);
            force["lane4_volume"] = { 'f', "0" };
            synthDrums.push_back({ 4, bursts, -4.0f });
         }
      }
      // A struck head (owner's review, 2026-10-29: toms "sound like bass"; Farnell's Designing Sound and the membrane
      // modes): a body that drops in pitch as the head relaxes, the head's second mode about 1.59 times higher and
      // shorter, and the stick's noise on the front. Short and bright enough that it never rings as a bass note.
      auto headVoice = [&](double dropSemis, double dropMs, double decMs, double modeVol, double brightness)
      {
         Params k;
         CleanWavetable(k);
         k["volume"] = { 'f', "0.9" };
         k["mix"] = { 'f', "0.4" };
         Engine(k, 'a', 0, kSine, 1, 0.0, 0, 1.0);
         Engine(k, 'b', 0, kSine, 1, 0.0, 0, modeVol);
         k["b.semi"] = { 'i', "8" };
         k["b.fine"] = { 'f', "4" };
         for (char e : { 'a', 'b' })
         {
            const std::string p = std::string(1, e) + ".";
            k[p + "pitchAmount"] = { 'f', Num(std::round(dropSemis * 100.0) / 100.0) };
            k[p + "pitchDecay"] = { 'f', Num(std::round(dropMs)) };
            EngineFilter(k, e, 1, brightness, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
            EngineAmp(k, e, 0.0, e == 'a' ? decMs : decMs * 0.45, 0.0, 30.0);
         }
         return g.Add("Wavetable", dr.Range(1 << 30), k);
      };
      if (part != Part::Percussion && (*lanes[5] || *lanes[6]) && dr.Uniform() < (part == Part::Toms ? 1.0 : subPart ? 0.75 : 0.33))
      {
         // Floor 98-130 Hz, rack 165-233 Hz: tom pitch, an octave above where a bass plays.
         const int notes[2] = { 43 + dr.Range(6), 52 + dr.Range(7) };
         for (int ti = 0; ti < 2; ti++)
         {
            if (!*lanes[5 + ti])
               continue;
            int sq = 0;
            drumSeq(5 + ti, notes[ti], 70.0, sq);
            const int tm = headVoice(dr.Uniform(3.0, 7.0), dr.Uniform(60.0, 140.0), ti == 0 ? dr.Uniform(220.0, 380.0) : dr.Uniform(160.0, 300.0),
                                     dr.Uniform(0.25, 0.45), dr.Uniform(5000.0, 9000.0));
            g.Connect(sq, tm, true);
            const int st2 = noiseVoice(8, dr.Uniform(2500.0, 5000.0), 0.2, dr.Uniform(8.0, 18.0), 0.8); // the stick
            g.Connect(sq, st2, true);
            force["lane" + std::to_string(5 + ti) + "_volume"] = { 'f', "0" };
            synthDrums.push_back({ 5 + ti, tm, -4.0f });
            synthDrums.push_back({ 5 + ti, st2, -14.0f });
          }
      }
      if (part == Part::Percussion)
      {
         // Percussion is hand drums, shakers and struck wood or metal playing interlocking figures (MusicRadar's clave,
         // shaker and percussion guides; Production Expert): one drum pair, one continuous shaker or tambourine, one
         // accent instrument, each with its own pattern. All synthesised; the kit's samples are left silent.
         Rng pe(std::string("perc-ens:") + std::to_string(recipe.seed));
         for (int i = 4; i < 8; i++)
            force["lane" + std::to_string(i) + "_volume"] = { 'f', "0" };
         const std::string fam = st.family;
         const bool four = fam == "house" || fam == "techno" || fam == "trance" || fam == "hard";
         auto patSeq = [&](const std::string& pat, int note, double gate)
         {
            Params p = F({ { "rateBeats", 0.25 }, { "gatePercent", gate } });
            p["steps"] = { 'i', "16" };
            p["rateMode"] = { 'i', "0" };
            for (int k = 0; k < 16; k++)
            {
               const char c = pat[(size_t)k];
               const double v = c == 'x' ? pe.Uniform(0.85, 1.0) : c == 'o' ? pe.Uniform(0.35, 0.55) : 0.0;
               p["note" + std::to_string(k)] = { 'i', std::to_string(note) };
               p["en" + std::to_string(k)] = { 'b', v > 0.0 ? "1" : "0" };
               p["vel" + std::to_string(k)] = { 'f', Num(std::round(v * 100.0) / 100.0) };
            }
            return g.Add("Note Sequencer", pe.Range(1 << 30), p);
         };
         auto place = [&](int node, float gain, double pan)
         {
            if (std::abs(pan) > 0.01)
            {
               const int pn = g.Add("Mixer", pe.Range(1 << 30), F({ { "pan0", pan } }));
               g.Connect(node, pn, false);
               node = pn;
            }
            chans.push_back({ node, gain });
         };
         // 1. Hand drums: congas (low tone + high slap) or bongos (macho + hembra), tumbao- or martillo-like figures.
         {
            static const char* kDrumPat[][2] = {
               { "......x.....x.x.", "....x.......x..." }, // tumbao: open tones on the and of 2 and on 4, slaps on 2 and 4
               { "x.....x.x.....x.", "..x.x.....x.x..." },
               { "x..x..x...x.....", "....x.o.....x.o." },
               { "xooo.ooox.oo.ooo", "....x.......x..." }, // martillo: steady strokes, the open note on the beat
               { "x.....x...x.....", "...x..x....x..x." },
            };
            const bool bongo = pe.Uniform() < 0.35;
            const int pk = pe.Range(5);
            const int low = bongo ? 64 + pe.Range(4) : 52 + pe.Range(5), high = low + (bongo ? 5 : 7);
            for (int d = 0; d < 2; d++)
            {
               const int sq = patSeq(kDrumPat[pk][d], d == 0 ? low : high, 60.0);
               const int hv = headVoice(pe.Uniform(1.5, 3.5), pe.Uniform(15.0, 35.0), bongo ? pe.Uniform(90.0, 160.0) : pe.Uniform(140.0, 260.0),
                                        pe.Uniform(0.35, 0.6), 12000.0);
               g.Connect(sq, hv, true);
               const int slap = noiseVoice(8, pe.Uniform(3000.0, 6000.0), 0.3, pe.Uniform(6.0, 14.0), 0.8);
               g.Connect(sq, slap, true);
               // The drums sit under the shaker and accent, as in percussion loops (low-mid 0.80 against the library's 0.30).
               place(hv, -9.0f, d == 0 ? -0.35 : 0.35);
               place(slap, -15.0f, d == 0 ? -0.35 : 0.35);
            }
         }
         // 2. A shaker (soft attack, high hiss) or a tambourine (hiss plus jingles), on 16ths or offbeats.
         {
            static const char* kShake[] = { "xoxoxoxoxoxoxoxo", "oxoxoxoxoxoxoxox", "x.o.x.o.x.o.x.o.", "..x...x...x...x.", "xoox xoox xoox xoox" };
            std::string pat = four ? kShake[pe.Range(2) ? 3 : 1] : kShake[pe.Range(4)];
            pat.erase(std::remove(pat.begin(), pat.end(), ' '), pat.end());
            pat.resize(16, '.');
            const int sq = patSeq(pat, 84, 30.0);
            const bool tamb = pe.Uniform() < 0.35;
            Params nn = F({ { "volume", 0.8 }, { "osc1Vol", 0.0 }, { "osc2Vol", 0.0 }, { "sub", 0.0 }, { "noise", 1.0 }, { "attack", pe.Uniform(4.0, 12.0) },
                            { "decay", tamb ? pe.Uniform(80.0, 140.0) : pe.Uniform(35.0, 70.0) }, { "sustain", 0.0 }, { "release", 30.0 },
                            { "cutoff", pe.Uniform(6000.0, 9000.0) }, { "resonance", 0.2 }, { "voices", 1.0 }, { "keyTrack", 0.0 } });
            nn["filterType"] = { 'i', "8" };
            const int sh = g.Add("Analog", pe.Range(1 << 30), nn);
            g.Connect(sq, sh, true);
            place(sh, tamb ? -9.0f : -7.0f, pe.Uniform(-0.5, 0.5));
            if (tamb)
            {
               Params h = F({ { "transient", 1.0 }, { "decay", pe.Uniform(0.08, 0.14) }, { "stiffness", 1.6 }, { "filterCutoff", 12000.0 },
                              { "filterResonance", 0.1 }, { "volume", 0.7 }, { "width", 0.6 } });
               h["material"] = { 'i', "2" };
               const int jg = g.Add("Metallic", pe.Range(1 << 30), h);
               g.Connect(sq, jg, true);
               place(jg, -17.0f, 0.3);
            }
         }
         // 3. An accent: clave (son or rumba), cowbell, woodblock or rim, the figure the others lock to.
         {
            static const char* kAccent[] = { "x..x..x...x.x...", "x..x...x..x.x...", "x..x..x...x..x..", "x.x.x.xx.x.x.xx.", "..x..x..x...x...", "...x..x....x..x." };
            const int kind = pe.Range(4); // 0 clave, 1 cowbell, 2 woodblock, 3 rim
            const std::string pat = kAccent[four ? 4 + pe.Range(2) : kind == 1 ? 3 : pe.Range(3)];
            Params k;
            CleanWavetable(k);
            k["volume"] = { 'f', "0.9" };
            int note = 96;
            double dec = 40.0;
            if (kind == 1) // the 808 cowbell: two squares a fifth apart, band-limited, ringing a little
            {
               Engine(k, 'a', 0, kSquare, 1, 0.0, 0, 1.0);
               Engine(k, 'b', 0, kSquare, 1, 0.0, 0, 0.8);
               k["b.semi"] = { 'i', "7" };
               k["mix"] = { 'f', "0.5" };
               note = 72 + pe.Range(3), dec = pe.Uniform(150.0, 280.0);
            }
            else
            {
               Engine(k, 'a', 0, kind == 3 ? 0.333 : kSine, 1, 0.0, 0, 1.0);
               k["mix"] = { 'f', "0" };
               note = kind == 0 ? 98 + pe.Range(3) : kind == 2 ? 84 + pe.Range(5) : 76 + pe.Range(4);
               dec = kind == 0 ? pe.Uniform(25.0, 45.0) : kind == 2 ? pe.Uniform(35.0, 70.0) : pe.Uniform(15.0, 30.0);
               k["a.pitchAmount"] = { 'f', Num(kind == 2 ? 2.0 : 1.0) };
               k["a.pitchDecay"] = { 'f', "8" };
            }
            for (char e : { 'a', 'b' })
            {
               EngineFilter(k, e, kind == 1 ? 7 : 0, kind == 1 ? 2600.0 : 12000.0, 0.3, 0.0, 0.0, 0.0, 0.0, 0.0);
               EngineAmp(k, e, 0.0, dec, 0.0, 20.0);
            }
            const int sq = patSeq(pat, note, 30.0);
            const int ac = g.Add("Wavetable", pe.Range(1 << 30), k);
            g.Connect(sq, ac, true);
            place(ac, kind == 1 ? -10.0f : -8.0f, pe.Uniform(-0.3, 0.3));
            if (kind == 3) // the rim's crack
            {
               const int ck = noiseVoice(8, 3500.0, 0.3, 10.0, 0.8);
               g.Connect(sq, ck, true);
               place(ck, -12.0f, 0.0);
            }
         }
      }
      // Kit coherence: kick, snare and hat drawn as a set. The genre prior above proposes candidates per lane (its own
      // formulas, its own stream), the compat models (SampleCompat.inc) score every pair, the best total wins. The prior's
      // own draw is candidate 0, so a weak or absent pair leaves the kit exactly as it was. Off unless INFINITE_COMPAT is set:
      // held out (the "check" model) the picked kit scores below the prior's in 5 of 7 families (GENSAMPLETEST compat), so
      // takes keep the prior's kit; both scores are still measured for the gate.
      {
         auto get = [&](int i, const char* k) { auto it = force.find("lane" + std::to_string(i) + k); return it == force.end() ? 0.0 : std::stod(it->second.second); };
         const char* role[3] = { "kick", "snare", "hat" };
         bool live[3];
         int nLive = 0;
         for (int i = 0; i < 3; i++)
            nLive += (live[i] = lanes[i] != nullptr && *lanes[i] && get(i, "_volume") > 0.0);
         struct Cand { double pitch, decay, transient; CompatSound s; };
         std::vector<Cand> cand[3];
         const GenKit* genKit = nullptr;
         if (!std::getenv("INFINITE_NOGENREKIT"))
            for (const GenKit& gk : kGenKits)
               if (std::strcmp(gk.id, st.id) == 0)
                  genKit = &gk;
         Rng cp(std::string("compat:") + std::to_string(recipe.seed));
         constexpr int kCand = 8;
         for (int i = 0; i < 3; i++)
         {
            const double fine = get(i, "_finetune") / 100.0;
            cand[i].push_back({ get(i, "_pitch"), get(i, "_decay"), get(i, "_transient"), {} });
            static const double kLower[3] = { -1.0, -3.0, 0.0 };
            for (int c = 1; c < kCand; c++)
            {
               const Character& ch = kChars[cp.Range(5)];
               const bool low = i == 0;
               double p = ch.pitch * (low ? 0.5 : 1.0) + cp.Uniform(-4.0, 4.0) * (low ? 0.6 : 1.0) + (subPart || part == Part::Drums ? kLower[i] : 0.0);
               double d = std::clamp(ch.decay + cp.Uniform(-0.2, 0.3), 0.0, 0.85);
               double t = std::clamp(ch.snap + cp.Uniform(-0.4, 0.4), -1.0, 1.0);
               if (genKit != nullptr && i == 0)
                  d = std::clamp(genKit->kickDecay * cp.Uniform(0.8, 1.25), 0.03, 0.85), p = genKit->kickSemis + cp.Uniform(-1.0, 1.0),
                  t = std::clamp((double)genKit->kickTransient + cp.Uniform(-0.15, 0.15), -1.0, 1.0);
               else if (genKit != nullptr && i == 1)
                  d = std::clamp(genKit->snareDecay * cp.Uniform(0.8, 1.25), 0.03, 0.85);
               cand[i].push_back({ std::round(p * 100.0) / 100.0, std::round(d * 100.0) / 100.0, std::round(t * 100.0) / 100.0, {} });
            }
            for (Cand& c : cand[i])
               c.s = CompatLane(i, c.pitch + fine, c.decay, c.transient);
         }
         // the score of a set: mean P(together) over its strong live pairs, -1 when it has none
         auto setScore = [&](const int* pick, bool check)
         {
            double sum = 0.0;
            int n = 0;
            for (int a = 0; a < 3; a++)
               for (int b = a + 1; b < 3; b++)
                  if (live[a] && live[b])
                  {
                     const double p = CompatScore(role[a], cand[a][(size_t)pick[a]].s, role[b], cand[b][(size_t)pick[b]].s, check);
                     if (p >= 0.0)
                        sum += p, n++;
                  }
            return n > 0 ? sum / n : -1.0;
         };
         const int zero[3] = { 0, 0, 0 };
         // only the whole set was validated held out (kick-snare-hat 0.713; a pair alone is under 0.70): all three live or nothing
         if (nLive == 3 && setScore(zero, false) >= 0.0)
         {
            int best[3] = { 0, 0, 0 };
            double top = setScore(zero, false);
            int pick[3];
            for (pick[0] = 0; pick[0] < (live[0] ? kCand : 1); pick[0]++)
               for (pick[1] = 0; pick[1] < (live[1] ? kCand : 1); pick[1]++)
                  for (pick[2] = 0; pick[2] < (live[2] ? kCand : 1); pick[2]++)
                  {
                     const double s = setScore(pick, false);
                     if (s > top + 1e-9)
                        top = s, std::copy(pick, pick + 3, best);
                  }
            out.compatOld = (float)setScore(zero, true);
            out.compatNew = (float)setScore(best, true);   // what the picker's kit scores, applied or not
            if (std::getenv("INFINITE_COMPAT") != nullptr)
               for (int i = 0; i < 3; i++)
                  if (best[i] != 0)
                  {
                     const Cand& c = cand[i][(size_t)best[i]];
                     force["lane" + std::to_string(i) + "_pitch"] = { 'f', Num(c.pitch) };
                     force["lane" + std::to_string(i) + "_decay"] = { 'f', Num(c.decay) };
                     force["lane" + std::to_string(i) + "_transient"] = { 'f', Num(c.transient) };
                  }
         }
      }
      drums = g.Add("Drum Sequencer", seed(), force);
      for (const Replace& r : synthDrums)
         if (r.lane == 0)
            duckKey = r.node; // the synth kick keys the pump when it replaces the sample
      if (full || drumPart)
      {
         chans.push_back({ chain(drums, 0), 0.0f });
         lowNodes.insert(chans.back().first);
         for (const Replace& r : synthDrums)
         {
            chans.push_back({ r.node, r.gain });
            lowNodes.insert(r.node);
         }
      }
      layers++;
   }

   // Bass: Brain 1C (Neural Note/MIDI GRU + velocity/gate expressions) -> Link Layer -> Brain 2 (Clustered Synth CVAE).
   std::string bass = std::string(st.bass) + std::string(16, '.');
   bass.resize(16);
   if (bass.find_first_not_of('.') != std::string::npos)
   {
      const auto bCtx = MakeNeuralCtx(st, recipe, out.bpm, out.scale, 0, 0xBA550001ull);
      const auto bSeq = NeuralSampleGen::GenerateNoteSeq(bCtx, true, MaskOfLane(lanes[0] ? lanes[0] : ""), 7);
      const auto bNoteCtx = NeuralSampleGen::BuildNoteContext(bSeq, true, false, false, neuralKickDensity, drumSync, 0.25f);
      const double avgGate = std::clamp((double)bNoteCtx.gateMean * 100.0, 28.0, 92.0);
      Params p = F({ { "rateBeats", 0.25 }, { "gatePercent", myGate(avgGate, 0.25) } });
      p["steps"] = { 'i', "16" };
      p["rateMode"] = { 'i', "0" };
      for (int k = 0; k < 16; k++)
      {
         const bool on = bSeq.degree[k] >= 0;
         p["note" + std::to_string(k)] = { 'i', std::to_string(degreeNote(on ? bSeq.degree[k] : 0, 1)) };
         p["en" + std::to_string(k)] = { 'b', on ? "1" : "0" };
         p["vel" + std::to_string(k)] = { 'f', Num(std::round(std::clamp((double)bSeq.vel[k], 0.35, 1.0) * 100.0) / 100.0) };
      }
      const int sq = g.Add("Note Sequencer", seed(), p);
      const std::string picked = pickVoice(st.synth);
      if (!picked.empty())
      {
         // Brain 2: Multi-Engine Clustered Synth CVAE conditioned on Brain 1's NoteContext (Link Layer).
         const auto bsCtx = MakeNeuralCtx(st, recipe, out.bpm, out.scale, 0, 0xBA550001ull, false, true);
         const auto nv = NeuralSampleGen::GenerateSynthVoice(bsCtx, bNoteCtx);
         const int sy = g.Add(NeuralEngineName(nv.engine), seed(), NeuralVoiceParams(nv));
         AddNeuralMotion(out.motions, sy, nv, false);
         g.Connect(sq, sy, true);
         const int fxChoices[] = { 0, 1, 1, 2 };
         int end = chain(sy, fxChoices[rng.Range(4)], true);
         if (wantBass && (is808Kick || st.sidechain) && drums != 0)
         {
            // Kick-Bass frequency slotting: duck the bass under an 808 sub or sidechain kick so 30-90 Hz stays clean.
            const int dy = g.Add("Dynamics", seed(), F({ { "sidechainExternal", 1.0 }, { "ratio", 4.5 }, { "threshold", -26.0 },
                                                          { "attack", 3.0 }, { "release", 110.0 } }));
            g.Connect(end, dy, false);
            g.Connect(duckKey != 0 ? duckKey : drums, dy, false);
            end = dy;
         }
         layers++;
         // A synth loop is the melodic layer: with the card's bass under it the Synths part measured as a bass (low
         // share 0.93 against the library's 0.08). The bass stays in the full mix only.
         if (full)
         {
            synths.push_back(sy);
            chans.push_back({ end, -4.0f + fullLowDb });
            lowNodes.insert(end);
         }
      }
   }

   // A card with no motif (solo piano, a bass-and-drums card) has only its chords: they are its synths.
   if (part == Part::Synths && !st.hasMotif)
      wantChords = true;

   // Chords: a progression from the Chorder, through the card's note effects.
   bool chordFamily = false;
   for (const char* f : kChordFamilies)
      chordFamily = chordFamily || std::string(st.family) == f;
   const bool chordsInFull = st.hasChords || chordFamily || layers == 0;
   if (chordsInFull || wantChords)
   {
      const std::vector<std::string> sizes = Split(st.chordSizes);
      // Pads change chord at most once a bar.
      Params p = F({ { "rateBeats", pads ? std::max(4.0, (double)st.chordBeats) : (plucks && !pluckArp) ? pluckStab : st.chordBeats },
                     { "strumMs", st.chordStrum },
                     { "humanizeTimingMs", st.chordHuman }, { "humanizeVelocity", st.chordHuman } });
      p["root"] = { 'i', std::to_string(root) };
      p["scale"] = { 'i', std::to_string(out.scale) };
      p["chordSize"] = { 'i', sizes.empty() ? "3" : rng.Choice(sizes) };
      const SampleCriticData::StyleDirective& cDir = StyleDirectiveFor(st.id);
      const float calm = 1.0f - cDir.affect[1];
      if (p["chordSize"].second == "3" && (cDir.complexity > 0.62f || calm > 0.72f) &&
          criticRng.Uniform() < 0.35 * (cDir.complexity + calm))
         p["chordSize"] = { 'i', "4" }; // 7th chords for complex or calm styles
      if (mine && user.hasChords && rng.Uniform() < user.chordW)
      {
         // The chord sizes this player actually plays, by how often they play them.
         double r = rng.Uniform();
         for (int i = 0; i < 4; i++)
         {
            r -= user.chordSize[i];
            if (r <= 0.0)
            {
               p["chordSize"] = { 'i', std::to_string(i + 2) };
               break;
            }
         }
      }
      p["progSteps"] = { 'i', std::to_string(st.chordSteps) };
      if (plucks || pads) // Brain 1A: Neural Chord Progression GRU (replaces static BankProg lookup)
      {
         const auto cCtx = MakeNeuralCtx(st, recipe, out.bpm, out.scale, pads ? 3 : 4, plucks ? 0xC407D001ull : 0xC407D002ull, plucks);
         const auto nc = NeuralSampleGen::GenerateChords(cCtx);
         p["progSteps"] = { 'i', "4" };
         for (int i = 0; i < 4; i++)
            p["progDeg" + std::to_string(i)] = { 'i', std::to_string(nc.degrees[i]) };
         if (nc.quality[0] == 1 || nc.quality[1] == 1)
            p["chordSize"] = { 'i', "4" }; // 7th voicing chosen by ChordNet
      }
      const int ch = g.Add("Chorder", seed(), p);
      int notes = noteChain(ch, st.notefx);
      const std::string fam = st.family;
      // Plucks always run the chords through the arpeggiator; pads never do.
      if (((fam == "trance" || fam == "retro" || fam == "house") && rng.Uniform() < 0.6 && !pads) || (plucks && pluckArp))
      {
         Params a = F({ { "rateBeats", plucks ? pluckRate : 0.25 }, { "gatePercent", plucks ? pluckGate : 50.0 } });
         a["rateMode"] = { 'i', "0" };
         a["octaves"] = { 'i', plucks ? std::to_string(pluckOctaves) : "2" };
         a["mode"] = { 'i', plucks ? std::to_string(pluckMode) : "0" };
         const int ar = g.Add("Arpeggiator", seed(), a);
         g.Connect(notes, ar, true);
         notes = ar;
      }
      const std::string picked = pickVoice(st.synth);
      if (!picked.empty())
      {
         g.melodic = true;
         int sy = 0;
         if ((pads || plucks) && std::string(shapedVoice) == "Wavetable")
         {
            // Brain 2: Multi-Engine Clustered Synth CVAE for Pads (role=3) & Plucks (role=4, isPluck=true) + Link Layer.
            const auto ppCtx = MakeNeuralCtx(st, recipe, out.bpm, out.scale, pads ? 3 : 4, pads ? 0x9AD50001ull : 0x910C0001ull, plucks, true);
            NeuralSampleGen::NoteContext ppNoteCtx;
            ppNoteCtx.noteDensity = pads ? 0.14f : 0.72f;
            ppNoteCtx.medianPitchNorm = 0.56f;
            ppNoteCtx.pitchSpanNorm = pads ? 0.45f : 0.65f;
            ppNoteCtx.velMean = pads ? 0.65f : 0.82f;
            ppNoteCtx.gateMean = pads ? 0.90f : 0.32f;
            ppNoteCtx.syncopation = drumSync;
            ppNoteCtx.kickDensity = neuralKickDensity;
            ppNoteCtx.harmonicDensity = pads ? 0.85f : 0.60f;
            ppNoteCtx.isPluckHint = plucks ? 1.0f : 0.0f;
            const auto ppVoice = NeuralSampleGen::GenerateSynthVoice(ppCtx, ppNoteCtx);
            lastNeuralFx = ppVoice;
            hasNeuralFx = true;
            sy = g.Add(NeuralEngineName(ppVoice.engine), seed(), NeuralVoiceParams(ppVoice));
            AddNeuralMotion(out.motions, sy, ppVoice, pads);
         }
         else
         {
            sy = (pads || plucks) ? g.Add(shapedVoice, shapedVoice == "String" ? (seed(), 0) : seed(), shapedEnv) : g.Add(picked, seed());
         }
         g.melodic = false;
         g.Connect(notes, sy, true);
         if (wantChords)
            synths.push_back(sy);
         int pad = chain(sy, 1 + rng.Range(2), !pads);
         if (st.sidechain && drums != 0)
         {
            // The kick ducks the chords: the pump that makes house breathe.
            const int dy = g.Add("Dynamics", seed(), F({ { "sidechainExternal", 1.0 }, { "ratio", 6.0 }, { "threshold", -28.0 },
                                                          { "attack", 5.0 }, { "release", 160.0 } }));
            g.Connect(pad, dy, false);
            g.Connect(duckKey != 0 ? duckKey : drums, dy, false);
            pad = dy;
         }
         if (wantChords)
            chans.push_back({ pad, st.gain });
      }
   }

   // Motif: eight steps asked, then answered with the last three changed.
   if (st.hasMotif && (full || wantMotif))
   {
      int deg = rng.Range(4);
      std::vector<std::pair<int, bool>> seq;
      for (int k = 0; k < 8; k++)
      {
         const int steps[] = { -2, -1, -1, 0, 1, 1, 2 };
         int move = steps[rng.Range(7)];
         double density = st.motifDensity;
         if (mine && user.hasPitch && rng.Uniform() < user.pitchW)
         {
            // The player's own melodic moves, drawn by how often they make them.
            double r = rng.Uniform();
            for (int i = 0; i < 6; i++)
            {
               r -= user.step[i];
               if (r <= 0.0)
               {
                  move = i - 2;
                  break;
               }
            }
         }
         if (mine && user.hasTiming)
            density += (0.25 + 0.75 * user.onset[(k * 2) % 16] - density) * user.timingW;
         deg = std::clamp(deg + move, -2, st.motifRange);
         seq.push_back({ deg, k % 4 == 0 || rng.Uniform() < std::clamp(density * (1.0 + 0.6 * recipe.energy), 0.05, 0.95) });
      }
      std::vector<std::pair<int, bool>> answer(seq.begin(), seq.begin() + 5);
      for (int k = 0; k < 3; k++)
      {
         const int steps[] = { -2, -1, 1, 2, 3 };
         deg = std::clamp(deg + steps[rng.Range(5)], -2, st.motifRange);
         answer.push_back({ deg, rng.Uniform() < 0.85 });
      }
      seq.insert(seq.end(), answer.begin(), answer.end());
      // Brain 1C: Neural Melody + Note Expressions GRU (replaces hardcoded random walk & BankLine).
      const auto mCtx = MakeNeuralCtx(st, recipe, out.bpm, out.scale, 4, 0xAE10D001ull, false);
      const auto mSeq = NeuralSampleGen::GenerateNoteSeq(mCtx, false, MaskOfLane(lanes[0] ? lanes[0] : ""), std::max(5, st.motifRange + 2));
      const auto mNoteCtx = NeuralSampleGen::BuildNoteContext(mSeq, false, false, false, neuralKickDensity, drumSync, 0.35f);
      const double mAvgGate = std::clamp((double)mNoteCtx.gateMean * 100.0, 28.0, 92.0);
      Params p = F({ { "rateBeats", st.motifRate }, { "gatePercent", myGate(mAvgGate, st.motifRate) } });
      p["steps"] = { 'i', "16" };
      p["rateMode"] = { 'i', "0" };
      // The card's motif octave sits over its bass in the full mix; played alone as the synths part it rises to octave 3.
      const int motifOct = part == Part::Synths ? std::max(st.motifOctave, 3) : st.motifOctave;
      for (int k = 0; k < 16; k++)
      {
         const bool on = mSeq.degree[k] >= 0;
         p["note" + std::to_string(k)] = { 'i', std::to_string(degreeNote(on ? mSeq.degree[k] : 0, motifOct)) };
         p["en" + std::to_string(k)] = { 'b', on ? "1" : "0" };
         double v = on ? (double)mSeq.vel[k] : 0.7;
         if (mine && user.hasVelocity)
            v += (user.vel[(size_t)rng.Range((int)user.vel.size())] - v) * user.velW;
         p["vel" + std::to_string(k)] = { 'f', Num(std::round(std::clamp(v, 0.25, 1.0) * 100.0) / 100.0) };
      }
      const int ms = g.Add("Note Sequencer", seed(), p);
      // Human pocket: neural micro-timing & velocity humanization driven by GrooveNet swing + NoteSeqNet velocity spread.
      int mn = noteChain(ms, st.motifNotefx);
      if (recipe.energy < 0.85f)
      {
         const double hMs = std::clamp(3.0 + 18.0 * (double)(neuralSwing >= 0.0f ? neuralSwing : st.swing), 2.0, 14.0);
         const double hVel = std::clamp(6.0 + 35.0 * (double)mNoteCtx.velStd, 4.0, 18.0);
         const int hm = g.Add("Humanizer", seed(), F({ { "timingMs", hMs }, { "velocityPct", hVel } }));
         g.Connect(mn, hm, true);
         mn = hm;
      }
      std::string synth = pick(st.motifSynth);
      if (synth.empty())
         synth = Split(st.motifSynth).empty() ? "" : Split(st.motifSynth)[0];
      if (!synth.empty() && TypeOf(synth) != nullptr)
      {
         g.melodic = true;
         const int motifSeed = seed();
         // Brain 2: Multi-Engine Clustered Synth CVAE conditioned on Brain 1's NoteContext (Link Layer).
         const auto msCtx = MakeNeuralCtx(st, recipe, out.bpm, out.scale, 4, 0xAE10D001ull, false, true);
         const auto nv = NeuralSampleGen::GenerateSynthVoice(msCtx, mNoteCtx);
         lastNeuralFx = nv;
         hasNeuralFx = true;
         const Params k = NeuralVoiceParams(nv);
         const char* synthType = NeuralEngineName(nv.engine);
         // The full mix's motif plays a real instrument, one a take (its own stream: no other draw moves).
         Params real;
         const char* realType = nullptr;
         if (full)
         {
            Rng rv(std::string("real:full:") + std::to_string(recipe.seed));
            const int which = rv.Range(3);
            realType = which == 0 ? "Piano" : which == 1 ? "String" : "Wind";
            real = which == 0 ? RealVoice("Piano", { "Grand", "Felt Piano", "Upright", "Mark I", "Suitcase", "Wurli 200A", "Soft Reed" }, rv)
                 : which == 1 ? RealVoice("String", { "Nylon Guitar", "Steel Guitar", "Concert Harp", "Violin Pizzicato", "Struck Dulcimer" }, rv)
                              : RealVoice("Wind", { "Tenor Sax", "Clarinet", "Breathy Flute", "Solo Trumpet", "Soft Horn" }, rv);
         }
         const int sy = real.empty() ? g.Add(synthType, motifSeed, k) : g.Add(realType, 0, real);
         if (real.empty())
            AddNeuralMotion(out.motions, sy, nv, false);
         g.melodic = false;
         g.Connect(mn, sy, true);
         synths.push_back(sy);
         int lead = chain(sy, 1, true);
         if (st.sidechain && drums != 0)
         {
            const int dy = g.Add("Dynamics", seed(), F({ { "sidechainExternal", 1.0 }, { "ratio", 4.0 }, { "threshold", -26.0 },
                                                          { "attack", 5.0 }, { "release", 140.0 } }));
            g.Connect(lead, dy, false);
            g.Connect(duckKey != 0 ? duckKey : drums, dy, false);
            lead = dy;
         }
         chans.push_back({ lead, st.motifGain });
      }
   }

   // Bass, fx and foley are built from their own stream and their own kits:
   // each take picks a kit (an instrument or a kind of sound), then draws the
   // kit's ranges and a rhythm. Nothing here moves the other parts' draws.
   const bool bassPart = part == Part::Bass, fxPart = part == Part::Fx, foleyPart = part == Part::Foley;
   const bool keysPart = part == Part::Keys || part == Part::Piano, leadPart = part == Part::Leads || part == Part::Winds, texPart = part == Part::Textures;
   const bool ownSpace = fxPart || foleyPart || keysPart || leadPart || texPart; // sets its own reverb
   double specialWet = 0.2, specialDecay = 1.6;
   if (bassPart || fxPart || foleyPart || keysPart || leadPart || texPart)
   {
      Rng sp(std::string("special:") + std::to_string(recipe.seed));
      const double beatMs = 60000.0 / out.bpm;
      const int loopBeats = recipe.bars * 4;
      const int preBeats = (recipe.bars == 1 ? 1 : 2) * 4;
      auto num = [](double v) { return Num(std::round(v * 1000.0) / 1000.0); };
      auto wt = [&](Params& k, int table, double pos, int filter, double cut, double res)
      {
         CleanWavetable(k);
         k["mix"] = { 'f', "0.45" }; // mix 1 is silent
         k["volume"] = { 'f', "0.9" };
         k["a.table"] = { 'i', std::to_string(table) };
         k["a.position"] = { 'f', num(pos) };
         k["a.filterType"] = { 'i', std::to_string(filter) };
         k["a.cutoff"] = { 'f', num(cut) };
         k["a.resonance"] = { 'f', num(res) };
         k["a.unison"] = { 'i', "1" };
         k["a.detune"] = { 'f', "0" };
         k["a.warpAmount"] = { 'f', "0" };
         k["fmDepth"] = { 'f', "0" };
         k["b.on"] = { 'b', "0" };
         k["a.octave"] = { 'i', "0" };
         k["a.ampAttack"] = { 'f', "1" };
         k["a.filterAmount"] = { 'f', "0" };
         k["a.pitchAmount"] = { 'f', "0" };
      };
      // Sixteen steps of notes: `vel[k] > 0` plays `note[k]` at that velocity.
      auto sequence = [&](const std::vector<double>& vel, const std::vector<int>& note, double rate, double gate, int steps)
      {
         Params q = F({ { "rateBeats", rate }, { "gatePercent", gate } });
         q["steps"] = { 'i', std::to_string(steps) };
         q["rateMode"] = { 'i', "0" };
         for (int k = 0; k < steps; k++)
         {
            q["note" + std::to_string(k)] = { 'i', std::to_string(note[(size_t)k]) };
            q["en" + std::to_string(k)] = { 'b', vel[(size_t)k] > 0.0 ? "1" : "0" };
            q["vel" + std::to_string(k)] = { 'f', num(std::max(0.0, vel[(size_t)k])) };
         }
         return g.Add("Note Sequencer", sp.Range(1 << 30), q);
      };
      auto sweep = [&](int node, const char* key, double lo, double hi, double periodBeats, double phase)
      {
         app::OfflineGraph::Motion m;
         m.node = node;
         m.key = key;
         m.lo = (float)lo;
         m.hi = (float)hi;
         m.periodBeats = periodBeats;
         m.phase = phase - std::floor(phase);
         out.motions.push_back(m);
      };

      const SampleCriticData::StyleDirective& dir = StyleDirectiveFor(st.id);

      if (bassPart)
      {
         // A bass is a sound and a way of playing it (owner's review, 2026-10-29: "rhythmic, melodic, long, wobbly,
         // funky"; Lunacy, eMastered and Beat Kitchen's bass guides). The card's learned weights pick the sound; the
         // sound picks the roles it is played in; each role writes its own line over a short progression.
         enum Role { kLong, kRolling, kMelodic, kFunk, kWobble, kTrap, kAcid };
         const int kind = PickDirectiveKind(sp, dir.bassW); // 0 sub, 1 808, 2 reese, 3 plucked, 4 fm, 5 acid
         static const int kRoles[6][4] = { { kLong, kLong, kRolling, kMelodic }, { kTrap, kTrap, kTrap, kLong },
                                           { kLong, kWobble, kWobble, kRolling }, { kFunk, kFunk, kMelodic, kRolling },
                                           { kWobble, kRolling, kFunk, kMelodic }, { kAcid, kAcid, kAcid, kRolling } };
         int role = kRoles[kind][sp.Range(4)];
         if (recipe.bassRole >= 0)
            role = std::clamp(recipe.bassRole, (int)kLong, (int)kAcid);
         // Brain 1A: Neural Chord Progression GRU for solo bass part
         const auto bpCtx = MakeNeuralCtx(st, recipe, out.bpm, out.scale, 0, 0xC407DBA5ull);
         const auto bpNeural = NeuralSampleGen::GenerateChords(bpCtx);
         const int* prog = bpNeural.degrees;
         Rng nb(std::string("notes:bass:") + st.id + ":" + std::to_string(recipe.seed));
         const int chords = loopBeats >= 8 ? 4 : 2;
         std::vector<double> vel(16, 0.0);
         std::vector<int> note(16, 0);
         int steps = 16;
         double rate = 0.25, gate = 70.0;
         auto hit = [&](int i, int deg, int oct, double v) {
            vel[(size_t)i] = std::clamp(v + sp.Uniform(-dir.velSpread, dir.velSpread) * 0.5, 0.2, 1.0);
            note[(size_t)i] = degreeNote(deg, oct);
         };
         switch (role)
         {
         case kLong: // one held note per chord
         case kWobble: // held notes; the movement is a synced sweep on the filter
            steps = role == kLong ? chords : std::min(16, loopBeats / 2);
            rate = (double)loopBeats / steps;
            gate = 96.0;
            for (int i = 0; i < steps; i++)
               hit(i, prog[(i * chords / steps) % 4], kind == 1 ? 0 : 1, i == 0 ? 1.0 : 0.85);
            break;
         case kRolling: // driving 16ths around the kick: offbeat 8ths, a gallop, or every 16th but the downbeat
         {
            static const char* kRoll[] = { "..x...x...x...x.", ".xxx.xxx.xxx.xxx", "x.xx.xxx.xx.x.xx", "..xx..xx..xx..xx", ".x.x.x.x.x.x.x.x" };
            const char* pat = kRoll[sp.Range(5)];
            gate = sp.Uniform(45.0, 70.0);
            const int turn = sp.Uniform() < 0.6 ? (sp.Range(2) ? 4 : 7) : 0; // the last beat moves to the fifth or octave
            for (int i = 0; i < 16; i++)
               if (pat[i] == 'x')
                  hit(i, i >= 12 ? turn : 0, 1, (i % 4 == 2) ? 0.95 : 0.7);
            break;
         }
         case kMelodic: // a walking line: the chord's root, its tones, and a step into the next chord
         {
            if (nb.Uniform() < 0.6) // or a bar a bass player in the note library plays
            {
               gate = sp.Uniform(55.0, 85.0);
               const auto line = BankLine(out.scale, true, nb);
               for (int i = 0; i < 16; i++)
                  if (line[(size_t)i].second > 0.0)
                     hit(i, line[(size_t)i].first % 14, 1, 0.45 + 0.55 * line[(size_t)i].second);
               break;
            }
            static const char* kWalk[] = { "x.x.x.xx", "x..x.xx.", "x.xxx.x.", "x..x..x.", "x.x..xx." };
            rate = loopBeats >= 8 ? 0.5 : 0.25;
            gate = sp.Uniform(65.0, 90.0);
            const int per = 16 / 2;
            for (int c = 0; c < 2; c++)
            {
               const char* pat = kWalk[sp.Range(5)];
               const int r0 = prog[(c * 2) % 4], next = prog[((c + 1) * 2) % 4];
               int last = -1;
               for (int j = 0; j < per; j++)
                  if (pat[j] == 'x')
                     last = j;
               for (int j = 0; j < per; j++)
                  if (pat[j] == 'x')
                  {
                     static const int kTone[] = { 0, 2, 4, 7, 4, 2 };
                     int d = j == 0 ? r0 : r0 + kTone[sp.Range(6)];
                     if (j == last && j != 0 && sp.Uniform() < 0.6)
                        d = next + (sp.Range(2) ? 1 : -1); // approach note
                     hit(c * per + j, d, 1, j == 0 ? 1.0 : 0.8);
                  }
            }
            break;
         }
         case kFunk: // root on the one, octave pops on the 16ths, ghost notes, the flat seventh and the fifth
         {
            static const char* kFunkPat[] = { "R..gO.R.g.R.O5.7", "R.gR..O.R.g.5.O.", "R..R.gO..R.gO.7.", "R.O.gR.O.R.gO.5g", "R...O.gRR.O.g5O." };
            std::string pat = kFunkPat[sp.Range(5)];
            for (int i = 1; i < 16; i++) // a little variation per take, never on the one
               if (sp.Uniform() < 0.12)
                  std::swap(pat[(size_t)i], pat[(size_t)(1 + sp.Range(15))]);
            gate = sp.Uniform(35.0, 55.0);
            for (int i = 0; i < 16; i++)
               switch (pat[(size_t)i])
               {
               case 'R': hit(i, 0, 1, i == 0 ? 1.0 : 0.85); break;
               case 'O': hit(i, 7, 1, 0.9); break;
               case '5': hit(i, 4, 1, 0.75); break;
               case '7': hit(i, 6, 1, 0.75); break;
               case 'g': hit(i, 0, 1, 0.28); break; // a muted ghost
               }
            break;
         }
         case kTrap: // 808: syncopated hits that ring, a slide up to the octave at the end
         {
            static const char* kTrapPat[] = { "x..x..x...x.x...", "x.....x.x..x....", "x..x......x..x..", "x......xx.....x.", "x..x...x..x....." };
            const char* pat = kTrapPat[sp.Range(5)];
            rate = loopBeats >= 8 && sp.Uniform() < 0.4 ? 0.5 : 0.25;
            gate = 95.0;
            int lastHit = 0;
            for (int i = 0; i < 16; i++)
               if (pat[i] == 'x')
                  lastHit = i;
            for (int i = 0; i < 16; i++)
               if (pat[i] == 'x')
                  hit(i, i == lastHit && sp.Uniform() < 0.5 ? (sp.Range(2) ? 7 : 4) : (i >= 8 ? prog[1] : 0), 0, i == 0 ? 1.0 : 0.9);
            break;
         }
         default: // acid: Brain 1C Neural Note/MIDI GRU for expressive 303 bassline
         {
            const auto aCtx = MakeNeuralCtx(st, recipe, out.bpm, out.scale, 0, 0xAC1D0001ull);
            const auto aSeq = NeuralSampleGen::GenerateNoteSeq(aCtx, true, MaskOfLane(lanes[0] ? lanes[0] : ""), 7);
            gate = std::clamp((double)NeuralSampleGen::BuildNoteContext(aSeq, true, false, false, neuralKickDensity, drumSync, 0.25f).gateMean * 105.0, 65.0, 98.0);
            for (int i = 0; i < 16; i++)
               if (aSeq.degree[i] >= 0)
                  hit(i, aSeq.degree[i], sp.Uniform() < 0.3 ? 2 : 1, aSeq.vel[i]);
            break;
         }
         }

         // Brain 2: Clustered Conditional Synth CVAE (role=0 Bass) + Link Layer for Solo Bass part.
         NeuralSampleGen::NoteSeqOutput soloBassSeq;
         for (int i = 0; i < 16; i++)
         {
            soloBassSeq.degree[i] = vel[(size_t)i] > 0.0 ? (note[(size_t)i] % 12) : -1;
            soloBassSeq.vel[i] = (float)vel[(size_t)i];
            soloBassSeq.gate[i] = (float)(gate / 100.0);
         }
         const auto sbCtx = MakeNeuralCtx(st, recipe, out.bpm, out.scale, 0, 0xBA555010ull);
         const auto sbNoteCtx = NeuralSampleGen::BuildNoteContext(soloBassSeq, true, false, kind == 3, neuralKickDensity, drumSync, 0.20f);
         const auto sbVoice = NeuralSampleGen::GenerateSynthVoice(sbCtx, sbNoteCtx);
         lastNeuralFx = sbVoice;
         hasNeuralFx = true;
         Params k = NeuralVoiceParams(sbVoice);
         int filter = sbVoice.filterType;
         double cut = sbVoice.cutoff, res = sbVoice.resonance, amt = sbVoice.filterEnvAmt;
         double fd = sbVoice.fDecay, fs = sbVoice.fSustain, aa = sbVoice.aAttack, ad = sbVoice.aDecay, as = sbVoice.aSustain, ar = sbVoice.aRelease;
         if (kind == 1) // 808 pitch-drop envelope
         {
            k["a.pitchAmount"] = { 'f', num(sp.Uniform(7.0, 14.0)) };
            k["a.pitchDecay"] = { 'f', num(sp.Uniform(30.0, 80.0)) };
            k["glide"] = { 'f', num(sp.Uniform(0.06, 0.12)) };
         }
         else if (kind == 5) // acid 303 glide
         {
            k["glide"] = { 'f', num(sp.Uniform(0.04, 0.07)) };
            res = std::max(res, 0.42);
         }
         if (k["b.on"].second == "0")
            k["mix"] = { 'f', "0" };
         {
            // A hand on the sound, one a take (its own stream: no other draw moves). Same-kind basses from different cards
            // were near-duplicates (cross-family 0.40); the filter, its envelope and the layer balance now move per take.
            Rng hb(std::string("hand:bass:") + std::to_string(recipe.seed));
            cut = std::clamp(cut * std::exp2(hb.Uniform(-0.5, 0.5)), 250.0, 3500.0);
            res = std::clamp(res + hb.Uniform(-0.08, 0.12), 0.0, 0.8);
            fd = std::clamp(fd * std::exp2(hb.Uniform(-0.6, 0.6)), 60.0, 1200.0);
            ad = std::clamp(ad * std::exp2(hb.Uniform(-0.5, 0.5)), 120.0, 2000.0);
            if (k["b.on"].second == "1")
               k["mix"] = { 'f', num(std::clamp(std::stod(k["mix"].second) + hb.Uniform(-0.15, 0.15), 0.15, 0.8)) };
         }
         for (char e : { 'a', 'b' })
         {
            EngineFilter(k, e, filter, cut, res, amt, 0.0, fd, fs, 80.0);
            EngineAmp(k, e, aa, ad, as, ar);
         }
         if (kind == 1) // the 808's sine takes no filter
            k["b.filterType"] = k["a.filterType"] = { 'i', "0" };
         const int sq = sequence(vel, note, rate, gate, steps);
         Rng mkAcid(std::string("musickits:acid:") + std::to_string(recipe.seed));
         const bool useFieldAcid = (kind == 5) && mkAcid.Uniform() < 0.65;
         int sy = 0;
         if (useFieldAcid)
         {
            // Music Kits acid_box (acid.py): per-note randomized squelch, decay, slide, and shape.
            const Params ap = MakeFieldSynthParams(kFieldAcidCode, 1, {
               { "low", mkAcid.Uniform(165.0, 310.0) }, { "squelch", mkAcid.Uniform(5.0, 8.8) },
               { "jump", mkAcid.Uniform(1.8, 3.0) }, { "decay", mkAcid.Uniform(0.09, 0.22) },
               { "shape", mkAcid.Uniform(0.08, 0.38) }, { "wild", mkAcid.Uniform(0.38, 0.72) },
               { "grind", mkAcid.Uniform(1.5, 2.8) }, { "body", mkAcid.Uniform(0.18, 0.42) },
               { "release", mkAcid.Uniform(0.004, 0.015) }
            });
            sy = g.Add("Field Synth", 0, ap);
            g.Connect(sq, sy, true);
            Params hp = F({ { "freq", 38.0 }, { "q", 0.707 }, { "mix", 1.0 }, { "gain", 0.0 }, { "envAmount", 0.0 }, { "drive", 0.0 } });
            hp["type"] = { 'f', "4" }; // AudioFilterDsp::kHP24
            const int cut38 = g.Add("Audio Filter", 0, hp);
            g.Connect(sy, cut38, false);
            synths.push_back(sy);
            chans.push_back({ cut38, 0.0f });
         }
         else
         {
            sy = g.Add("Wavetable", sp.Range(1 << 30), k);
            g.Connect(sq, sy, true);
            synths.push_back(sy);
            chans.push_back({ sy, 0.0f });
         }
         if (role == kWobble && !useFieldAcid)
         {
            // The wobble: the filter swept in time, a quarter, eighth, triplet or sixteenth.
            static const double kWob[] = { 1.0, 0.5, 0.5, 2.0 / 3.0, 0.25 };
            const double period = kWob[sp.Range(5)], lo = sp.Uniform(250.0, 450.0), hi = sp.Uniform(2500.0, 4500.0);
            sweep(sy, "a.cutoff", lo, hi, period, 0.0);
            if (k["b.on"].second == "1")
               sweep(sy, "b.cutoff", lo, hi, period, 0.0);
         }
         // The click: a separate short, high layer on each note's start (a sine pitched down from four octaves up in a
         // few ms, high-passed), as bass and kick designers layer their transients. It is what lets a bass cut through.
         // High-pass and decay sit SubLab's attack samples (item 16): 1-5 ms, centroid ~470 Hz, not the 2 kHz it had.
         if (sp.Uniform() < (kind == 1 ? 0.35 : kind == 0 ? 0.5 : 0.6))
         {
            Params c;
            CleanWavetable(c);
            c["volume"] = { 'f', "0.9" };
            c["mix"] = { 'f', "0" };
            c["glide"] = { 'f', "0" };
            Engine(c, 'a', 0, sp.Uniform() < 0.5 ? kSine : 0.333, 1, 0.0, 1, 1.0);
            c["a.pitchAmount"] = { 'f', num(sp.Uniform(30.0, 44.0)) };
            c["a.pitchDecay"] = { 'f', num(sp.Uniform(2.0, 6.0)) };
            EngineFilter(c, 'a', 4, sp.Uniform(250.0, 700.0), 0.0, 0.0, 0.0, 0.0, 0.0, 0.0); // HP12
            EngineAmp(c, 'a', 0.0, sp.Uniform(3.0, 8.0), 0.0, 6.0);
            const int ck = g.Add("Wavetable", sp.Range(1 << 30), c);
            g.Connect(sq, ck, true);
            chans.push_back({ ck, (float)sp.Uniform(-12.0, -7.0) });
         }
      }
      else if (fxPart)
      {
         const int kind = sp.Range(7);
         const double period = 2.0 * loopBeats;
         // Phase that puts the preroll's end at the trough (rising) or the crest (falling) of the sweep.
         const double rise = 0.75 - preBeats / period, fall = 0.25 - preBeats / period;
         auto noiseVoice = [&](double attackMs, double releaseMs)
         {
            Params n = F({ { "volume", 0.8 }, { "osc1Vol", 0.0 }, { "osc2Vol", 0.0 }, { "sub", 0.0 }, { "noise", 1.0 },
                           { "attack", std::min(4000.0, attackMs) }, { "decay", 200.0 }, { "sustain", 1.0 }, { "release", releaseMs },
                           { "cutoff", 18000.0 }, { "resonance", 0.1 }, { "voices", 1.0 }, { "keyTrack", 0.0 } });
            n["filterType"] = { 'i', "0" };
            return g.Add("Analog", sp.Range(1 << 30), n);
         };
         auto hold = [&](double beats)
         {
            std::vector<double> vel(16, 0.0);
            std::vector<int> note(16, 60);
            vel[0] = 1.0;
            return sequence(vel, note, beats, 100.0, 1);
         };
         specialWet = sp.Uniform(0.25, 0.55);
         specialDecay = sp.Uniform(2.0, 6.0);
         if (kind <= 1) // riser / downlifter: noise through a band-pass that sweeps, over the whole loop
         {
            const bool up = kind == 0;
            const int nv = noiseVoice(up ? loopBeats * beatMs * 0.9 : 30.0, up ? 200.0 : loopBeats * beatMs * 0.5);
            g.Connect(hold(loopBeats), nv, true);
            Params f = F({ { "freq", 1000.0 }, { "q", sp.Uniform(1.5, 6.0 ) }, { "mix", 1.0 } });
            f["type"] = { 'f', "6" }; // effect params are floats: an "i" key is never read
            const int af = g.Add("Audio Filter", sp.Range(1 << 30), f);
            g.Connect(nv, af, false);
            sweep(af, "freq", sp.Uniform(200.0, 500.0), sp.Uniform(5000.0, 12000.0), period, up ? rise : fall);
            // A tonal line under the noise: a saw whose pitch the loop climbs.
            Params k;
            wt(k, 24, 0.6, 1, 2500, 0.0);
            k["a.unison"] = { 'i', "4" };
            k["a.detune"] = { 'f', "25" };
            k["a.ampAttack"] = { 'f', num(up ? loopBeats * beatMs * 0.8 : 20.0) };
            k["a.ampSustain"] = { 'f', "1" };
            k["a.ampRelease"] = { 'f', "300" };
            k["volume"] = { 'f', "0.3" };
            const int tone = g.Add("Wavetable", sp.Range(1 << 30), k);
            std::vector<double> vel(16, 0.0);
            std::vector<int> note(16, degreeNote(sp.Range(3) * 2, 1));
            vel[0] = 1.0;
            g.Connect(sequence(vel, note, loopBeats, 100.0, 1), tone, true);
            sweep(tone, "a.cutoff", 300.0, 9000.0, period, up ? rise : fall);
            synths.push_back(tone);
            chans.push_back({ af, 0.0f });
            chans.push_back({ tone, -9.0f });
         }
         else if (kind == 2) // impact: a pitch-dropped boom with a noise burst, once at the start
         {
            Params k;
            wt(k, 10, 0.1, 1, 900, 0.0);
            k["a.pitchAmount"] = { 'f', num(sp.Uniform(18.0, 40.0)) };
            k["a.pitchDecay"] = { 'f', num(sp.Uniform(60.0, 250.0)) };
            k["a.ampDecay"] = { 'f', num(sp.Uniform(1200.0, 3500.0)) };
            k["a.ampSustain"] = { 'f', "0" };
            k["a.ampRelease"] = { 'f', "400" };
            const int boom = g.Add("Wavetable", sp.Range(1 << 30), k);
            std::vector<double> vel(16, 0.0);
            std::vector<int> note(16, 24 + sp.Range(8));
            vel[0] = 1.0;
            g.Connect(sequence(vel, note, loopBeats, 30.0, 1), boom, true);
            Params nn = F({ { "volume", 0.7 }, { "osc1Vol", 0.0 }, { "osc2Vol", 0.0 }, { "sub", 0.0 }, { "noise", 1.0 }, { "attack", 1.0 },
                            { "decay", sp.Uniform(250.0, 1200.0) }, { "sustain", 0.0 }, { "release", 300.0 }, { "cutoff", sp.Uniform(1500.0, 9000.0) },
                            { "voices", 1.0 }, { "keyTrack", 0.0 } });
            nn["filterType"] = { 'i', "1" };
            const int burst = g.Add("Analog", sp.Range(1 << 30), nn);
            g.Connect(sequence(vel, std::vector<int>(16, 60), loopBeats, 30.0, 1), burst, true);
            chans.push_back({ boom, 0.0f });
            chans.push_back({ burst, -6.0f });
         }
         else if (kind == 3) // whoosh: a pass-by, noise swept up and down over about a second, panned across
         {
            const double secs = sp.Uniform(0.5, 1.2);
            const double beats = secs * 1000.0 / beatMs;
            const int nv = noiseVoice(secs * 450.0, secs * 500.0);
            // The pass-by lands at the start of the loop so the tail rings into the next.
            std::vector<double> vel(16, 0.0);
            std::vector<int> note(16, 60);
            vel[0] = 1.0;
            g.Connect(sequence(vel, note, loopBeats, std::clamp(secs * 1000.0 / (loopBeats * beatMs) * 100.0, 5.0, 100.0), 1), nv, true);
            Params f = F({ { "freq", 800.0 }, { "q", sp.Uniform(0.8, 2.5) }, { "mix", 1.0 } });
            f["type"] = { 'f', "6" }; // effect params are floats: an "i" key is never read
            const int af = g.Add("Audio Filter", sp.Range(1 << 30), f);
            g.Connect(nv, af, false);
            const double lo = sp.Uniform(250.0, 600.0), hi = sp.Uniform(4000.0, 9000.0);
            sweep(af, "freq", lo, hi, std::max(0.25, beats * 2.0), 0.75 - preBeats / std::max(0.25, beats * 2.0));
            const int pn = g.Add("Stereo", sp.Range(1 << 30), F({ { "width", 1.0 } }));
            g.Connect(af, pn, false);
            sweep(pn, "pan", -0.9, 0.9, std::max(0.25, beats * 2.0), 0.75 - preBeats / std::max(0.25, beats * 2.0));
            chans.push_back({ pn, 0.0f });
         }
         else if (kind == 4) // zaps: falling or rising lasers, a few to a bar
         {
            Params k;
            wt(k, sp.Range(2) ? 12 : 37, sp.Uniform(0.1, 0.8), 1, 8000, 0.0);
            k["a.pitchAmount"] = { 'f', num(sp.Uniform(0.0, 1.0) < 0.5 ? sp.Uniform(-36.0, -14.0) : sp.Uniform(14.0, 30.0)) };
            k["a.pitchDecay"] = { 'f', num(sp.Uniform(80.0, 300.0)) };
            k["a.ampDecay"] = { 'f', num(sp.Uniform(150.0, 500.0)) };
            k["a.ampSustain"] = { 'f', "0" };
            k["a.ampRelease"] = { 'f', "80" };
            const int zp = g.Add("Wavetable", sp.Range(1 << 30), k);
            std::vector<double> vel(16, 0.0);
            std::vector<int> note(16, 72);
            for (int i = 0; i < 16; i++)
               if (sp.Uniform() < 0.2)
               {
                  vel[(size_t)i] = sp.Uniform(0.5, 1.0);
                  note[(size_t)i] = 60 + sp.Range(24);
               }
            vel[0] = 1.0;
            g.Connect(sequence(vel, note, 0.5, 25.0, 16), zp, true);
            chans.push_back({ zp, 0.0f });
         }
         else if (kind == 6) // endless riser: three octave-spaced voices climbing, fading in low and out high
         {
            for (int v = 0; v < 3; v++)
            {
               Params k;
               wt(k, v == 0 ? 24 : 0, 0.5, 1, 3500, 0.0);
               k["a.unison"] = { 'i', "2" };
               k["a.detune"] = { 'f', "10" };
               k["a.ampAttack"] = { 'f', "40" };
               k["a.ampSustain"] = { 'f', "1" };
               k["a.ampRelease"] = { 'f', "120" };
               k["glide"] = { 'f', "0.25" };
               k["volume"] = { 'f', "0.4" };
               const int sv = g.Add("Wavetable", sp.Range(1 << 30), k);
               std::vector<double> vel(16, 0.0), note0(0);
               std::vector<int> note(16, 48);
               const int steps = 8;
               for (int i = 0; i < steps; i++)
               {
                  vel[(size_t)i] = 1.0;
                  // Each voice climbs one octave over the loop, starting a third of the way further on.
                  note[(size_t)i] = 40 + ((i * 12 / steps + v * 12 / 3 * 3) % 36);
               }
               g.Connect(sequence(vel, note, loopBeats / (double)steps, 100.0, steps), sv, true);
               // Loudest mid-climb, silent at the edges: the ear loses the seam.
               sweep(sv, "volume", 0.02, 0.45, loopBeats * 1.0, 0.25 + v / 3.0 - preBeats / (double)loopBeats);
               synths.push_back(sv);
               chans.push_back({ sv, -4.0f });
            }
         }
         else // sparkle: high metallic ticks scattered, bell-like, over a long tail
         {
            Params m = F({ { "transient", sp.Uniform(0.3, 1.2) }, { "decay", sp.Uniform(0.6, 2.5) }, { "stiffness", sp.Uniform(0.4, 1.6) },
                           { "filterCutoff", sp.Uniform(5000.0, 15000.0) }, { "volume", 0.8 }, { "width", 0.8 } });
            m["material"] = { 'i', std::to_string(sp.Range(8)) };
            const int mt = g.Add("Metallic", sp.Range(1 << 30), m);
            std::vector<double> vel(16, 0.0);
            std::vector<int> note(16, 84);
            for (int i = 0; i < 16; i++)
               if (sp.Uniform() < 0.3)
               {
                  vel[(size_t)i] = sp.Uniform(0.4, 1.0);
                  note[(size_t)i] = 72 + sp.Range(24);
               }
            vel[0] = 1.0;
            g.Connect(sequence(vel, note, 0.5, 30.0, 16), mt, true);
            chans.push_back({ mt, 0.0f });
         }
      }
      else if (keysPart || leadPart)
      {
         Params k;
         if (keysPart)
         {
            // Chords struck on an instrument: a tine piano, organ, mallet keys, a clav or a plucked-string piano.
            int kind = PickDirectiveKind(sp, dir.keysW);
            // A named mood picks the instrument too (its own stream, so the notes do not move): bright tines,
            // mallets and clav for happy; clav and organ for tense; felt piano and pipes for sad; felt, vibes
            // and tines for calm.
            if (g.Quadrant() != Graph::kNoQuad)
            {
               static const int kByQuad[5][3] = { { 0, 0, 0 }, { 0, 3, 4 }, { 4, 1, 4 }, { 2, 5, 2 }, { 2, 3, 0 } };
               Rng vr(std::string("affect-voice:") + std::to_string(recipe.seed));
               kind = kByQuad[g.Quadrant()][vr.Range(3)];
            }
            double rate = sp.Uniform() < 0.5 ? 2.0 : 4.0, strum = sp.Uniform(4.0, 28.0);
            // Most electric and felt pianos are the Piano node's own models. On its own stream: the draws stay put.
            Rng rv(std::string("real:keys:") + std::to_string(recipe.seed));
            Params real;
            // The piano part always plays the Piano node: half acoustic, half electric (its own stream as well).
            if (part == Part::Piano)
            {
               Rng pr(std::string("piano:") + std::to_string(recipe.seed));
               const char* model = PianoModelFor(st.family, pr);
               kind = PianoModelIsElectric(model) ? 0 : 2;
               real = RealVoice("Piano", { model }, pr);
               // A preset alone leaves two takes of one model near-identical (every cross-family near-duplicate was a
               // same-model pair): each take plays its own hand on the preset's continuous knobs.
               for (const char* key : { "hardness", "tone", "body", "decay" })
                  if (auto it = real.find(key); it != real.end())
                     it->second.second = Num(std::clamp(std::stod(it->second.second) + pr.Uniform(-0.18, 0.18), 0.05, 0.95));
            }
            else if (kind == 0 && rv.Uniform() < 0.75)
               real = RealVoice("Piano", { "Mark I", "Suitcase", "Bell Tine", "Barking Tine", "Wurli 200A", "Wurli Vibrato", "Wurli Bark", "Soft Reed" }, rv);
            else if (kind == 2 && rv.Uniform() < 0.75)
               real = RealVoice("Piano", { "Grand", "Felt Piano", "Upright", "Dark Grand" }, rv);
            auto keysVoice = [&]() {
               const int s = sp.Range(1 << 30);
               return real.empty() ? g.Add("Wavetable", s, k) : g.Add("Piano", 0, real);
            };
            switch (kind)
            {
            case 0: // electric piano: tine table, bell-like top, long decay
               wt(k, 17, sp.Uniform(0.0, 0.5), 1, sp.Uniform(3000.0, 6500.0), 0.0);
               k["a.ampDecay"] = { 'f', num(sp.Uniform(900.0, 1800.0)) };
               k["a.ampSustain"] = { 'f', num(sp.Uniform(0.0, 0.2)) };
               k["a.ampRelease"] = { 'f', "350" };
               break;
            case 1: // organ: drawbars, no decay, sits on the key
               wt(k, 14, sp.Uniform(0.0, 0.6), 1, sp.Uniform(3500.0, 7000.0), 0.0);
               k["a.ampAttack"] = { 'f', "6" };
               k["a.ampSustain"] = { 'f', "1" };
               k["a.ampRelease"] = { 'f', "90" };
               break;
            case 2: // felt piano: a plucked string with a soft filter on the strike
               wt(k, 50, sp.Uniform(0.05, 0.4), 2, sp.Uniform(1200.0, 2600.0), 0.0);
               k["a.filterAmount"] = { 'f', num(sp.Uniform(1.5, 2.8)) };
               k["a.filterDecay"] = { 'f', num(sp.Uniform(250.0, 600.0)) };
               k["a.filterSustain"] = { 'f', "0" };
               k["a.ampDecay"] = { 'f', num(sp.Uniform(1100.0, 2400.0)) };
               k["a.ampSustain"] = { 'f', "0" };
               k["a.ampRelease"] = { 'f', "300" };
               break;
            case 3: // vibes: struck bars that ring
               wt(k, 49, sp.Uniform(0.0, 0.5), 1, sp.Uniform(4000.0, 8000.0), 0.0);
               k["a.ampDecay"] = { 'f', num(sp.Uniform(1500.0, 2800.0)) };
               k["a.ampSustain"] = { 'f', "0" };
               k["a.ampRelease"] = { 'f', "400" };
               break;
            case 4: // clav: a short, hard, nasal chord stab
               wt(k, 50, sp.Uniform(0.5, 0.85), 1, sp.Uniform(1500.0, 3200.0), 0.15);
               k["a.filterAmount"] = { 'f', num(sp.Uniform(1.5, 2.5)) };
               k["a.filterDecay"] = { 'f', num(sp.Uniform(60.0, 140.0)) };
               k["a.filterSustain"] = { 'f', "0" };
               k["a.ampDecay"] = { 'f', num(sp.Uniform(140.0, 320.0)) };
               k["a.ampSustain"] = { 'f', "0" };
               k["a.ampRelease"] = { 'f', "60" };
               rate = sp.Uniform() < 0.5 ? 1.0 : 0.5;
               strum = sp.Uniform(0.0, 8.0);
               break;
            default: // pipes: a church organ, slow to speak
               wt(k, 29, sp.Uniform(0.0, 0.6), 1, sp.Uniform(2500.0, 5500.0), 0.0);
               k["a.ampAttack"] = { 'f', num(sp.Uniform(40.0, 160.0)) };
               k["a.ampSustain"] = { 'f', "1" };
               k["a.ampRelease"] = { 'f', num(sp.Uniform(300.0, 900.0)) };
               rate = 4.0;
               break;
            }
            k["a.octave"] = { 'i', "0" };
            k["a.unison"] = { 'i', std::to_string(1 + sp.Range(2)) };
            k["a.detune"] = { 'f', num(sp.Uniform(2.0, 9.0)) };
            // How the keys are played (owner's review, 2026-10-29: "note effects, chord progressions, melody, arps"):
            // held chords through a progression, a comped rhythm that re-strikes and pushes the change onto an offbeat,
            // an arpeggio over the progression, or held chords with a top line. Organs and pipes hold; a clav comps.
            enum { kHeld, kComp, kArp, kTopLine };
            int play = sp.Range(4);
            if ((kind == 1 || kind == 5) && play == kArp)
               play = kTopLine;
            if (kind == 4 && play == kHeld)
               play = kComp;
            if (recipe.keysPlay >= 0)
               play = std::clamp(recipe.keysPlay, (int)kHeld, (int)kTopLine);
            // Brain 1A: Neural Chord Progression GRU for keys part
            const auto kpCtx = MakeNeuralCtx(st, recipe, out.bpm, out.scale, 1, 0xC407D4E7ull);
            const auto kpNeural = NeuralSampleGen::GenerateChords(kpCtx);
            const int* pk = kpNeural.degrees;
            const int nChords = loopBeats >= 8 ? 4 : 2;
            std::vector<int> cells;
            if (play == kComp)
            {
               // Eight cells: a strikes the first chord, b the second, - lets it ring.
               static const char* kCompPat[] = { "a--a-b-b", "a-a--b-b", "a--a--b-", "a-ab--b-", "a--ab-b-", "a-a-b-bb" };
               const char* pat = kCompPat[sp.Range(6)];
               rate = loopBeats >= 8 ? 1.0 : 0.5;
               for (int i = 0; i < 8; i++)
                  cells.push_back(pat[i] == 'a' ? pk[0] : pat[i] == 'b' ? pk[1] : -1);
               strum = std::min(strum, 10.0);
            }
            else
            {
               rate = (double)loopBeats / nChords;
               for (int i = 0; i < nChords; i++)
                  cells.push_back(pk[i]);
            }
            Params p = F({ { "rateBeats", rate }, { "strumMs", strum }, { "humanizeTimingMs", sp.Uniform(3.0, 14.0) }, { "humanizeVelocity", sp.Uniform(5.0, 20.0) } });
            p["root"] = { 'i', std::to_string(root) };
            p["scale"] = { 'i', std::to_string(out.scale) };
            p["chordSize"] = { 'i', kpNeural.quality[0] == 1 ? "4" : std::to_string(3 + sp.Range(2)) }; // ChordNet voicing quality
            if (recipe.chordSize > 0)
               p["chordSize"] = { 'i', std::to_string(std::clamp(recipe.chordSize, 2, 6)) };
            p["mode"] = { 'i', "1" };
            p["progSteps"] = { 'i', std::to_string(cells.size()) };
            for (size_t i = 0; i < cells.size(); i++)
               p["progDeg" + std::to_string(i)] = { 'i', std::to_string(cells[i]) };
            const int ch = g.Add("Chorder", sp.Range(1 << 30), p);
            int notes = ch;
            if (play == kArp)
            {
               static const int kArpMode[] = { 0, 2, 2, 6, 11, 13, 1, 8 }; // up, up-down, random, spread, stairs, down, repeat
               Params a = F({ { "rateBeats", sp.Uniform() < 0.7 ? 0.25 : 0.5 }, { "gatePercent", sp.Uniform(45.0, 85.0) } });
               a["rateMode"] = { 'i', "0" };
               a["octaves"] = { 'i', std::to_string(1 + sp.Range(2)) };
               a["mode"] = { 'i', std::to_string(kArpMode[sp.Range(8)]) };
               if (recipe.arpOctaves > 0)
                  a["octaves"] = { 'i', std::to_string(std::clamp(recipe.arpOctaves, 1, 4)) };
               if (recipe.arpMode >= 0)
                  a["mode"] = { 'i', std::to_string(recipe.arpMode) };
               notes = g.Add("Arpeggiator", sp.Range(1 << 30), a);
               g.Connect(ch, notes, true);
            }
            g.melodic = true;
            const int sy = keysVoice();
            g.melodic = false;
            g.Connect(notes, sy, true);
            synths.push_back(sy);
            chans.push_back({ sy, play == kTopLine ? -2.0f : 0.0f });
            if (play == kTopLine)
            {
               // The right hand: a line above the chords that lands on each chord's tones on the beat.
               std::vector<double> vel(16, 0.0);
               std::vector<int> note(16, 0);
               const double lineRate = loopBeats >= 8 ? 0.5 : 0.25;
               const int per = 16 / nChords;
               int d = 4;
               for (int i = 0; i < 16; i++)
               {
                  const int c = pk[std::min(nChords - 1, i / per)];
                  const bool beat = i % 2 == 0;
                  if (!(i == 0 || sp.Uniform() < (beat ? 0.7 : 0.3)))
                     continue;
                  if (beat || i % per == 0)
                  {
                     static const int kTone[] = { 0, 2, 4, 7 };
                     const int t = c + kTone[sp.Range(4)];
                     d = std::abs(t - d) <= 4 ? t : t + (t < d ? 7 : -7); // the nearest chord tone, not a leap
                  }
                  else
                     d += sp.Range(2) ? 1 : -1;
                  d = std::clamp(d, -2, 11);
                  vel[(size_t)i] = std::clamp((beat ? 0.8 : 0.65) + sp.Uniform(-0.1, 0.1), 0.3, 1.0);
                  note[(size_t)i] = degreeNote(d, 3);
               }
               const int lq = sequence(vel, note, lineRate, sp.Uniform(70.0, 95.0), 16);
               g.melodic = true;
               const int ly = keysVoice();
               g.melodic = false;
               g.Connect(lq, ly, true);
               synths.push_back(ly);
               chans.push_back({ ly, 0.0f });
            }
            specialWet = sp.Uniform(0.1, 0.3);
            specialDecay = sp.Uniform(1.0, 2.4);
         }
         else
         {
            // Brain 1C: Neural Lead Melody + Note Expressions GRU -> Link Layer -> Brain 2: Clustered Synth CVAE.
            const int kind = PickDirectiveKind(sp, dir.leadW);
            const auto lCtx = MakeNeuralCtx(st, recipe, out.bpm, out.scale, 2, 0x1EAD5001ull, false);
            const auto lSeq = NeuralSampleGen::GenerateNoteSeq(lCtx, false, MaskOfLane(lanes[0] ? lanes[0] : ""), 7);
            const auto lNoteCtx = NeuralSampleGen::BuildNoteContext(lSeq, false, false, false, neuralKickDensity, drumSync, 0.30f);
            const auto lVoice = NeuralSampleGen::GenerateSynthVoice(lCtx, lNoteCtx);
            lastNeuralFx = lVoice;
            hasNeuralFx = true;
            k = NeuralVoiceParams(lVoice);
            // A horn or reed in place of the stacks: a brass kind always leans to brass.
            Rng rv(std::string("real:lead:") + std::to_string(recipe.seed));
            Params real;
            // The winds part always plays one, from the whole set.
            if (part == Part::Winds)
            {
               real = RealVoice("Wind", { WindModelFor(st.family, rv) }, rv);
               // Each take plays its own breath on the preset, so two takes of one horn do not land on top of each other.
               for (const char* key : { "breath", "tone", "noise", "vibrato" })
                  if (auto it = real.find(key); it != real.end())
                     it->second.second = Num(std::clamp(std::stod(it->second.second) + rv.Uniform(-0.25, 0.25), 0.0, key == std::string("noise") ? 0.6 : 0.95));
               // Attack only a little slower: a 2-bar loop has no room for a longer swell (a Brass Swell at 640 ms failed every redraw).
               if (auto it = real.find("attack"); it != real.end())
                  it->second.second = Num(std::round(std::stod(it->second.second) * rv.Uniform(0.6, 1.25)));
            }
            else if (kind == 0 ? rv.Uniform() < 0.7 : kind != 4 && rv.Uniform() < 0.15)
               real = kind == 0 ? RealVoice("Wind", { "Solo Trumpet", "Soft Horn" }, rv)
                                : RealVoice("Wind", { "Tenor Sax", "Clarinet", "Breathy Flute", "Solo Trumpet" }, rv);
            if (kind == 4) // vowel: a sung stack on top of the supersaw
            {
               Engine(k, 'a', 47, sp.Uniform(0.0, 0.9), 3, sp.Uniform(10.0, 18.0), 0, 1.0);
               k["a.ampAttack"] = { 'f', num(sp.Uniform(20.0, 60.0)) };
            }
            k["glide"] = { 'f', num(sp.Uniform(0.0, 0.06)) };
            std::vector<double> vel(16, 0.0);
            std::vector<int> note(16, 0);
            std::vector<std::pair<int, bool>> leadSeq;
            leadSeq.reserve(16);
            for (int i = 0; i < 16; i++)
               leadSeq.push_back({ lSeq.degree[i] >= 0 ? lSeq.degree[i] : 0, lSeq.degree[i] >= 0 });
            // Call and response: the second half opens like the first and then lands somewhere new, on the root or fifth.
            for (int i = 8; i < 13; i++)
               leadSeq[(size_t)i] = leadSeq[(size_t)i - 8];
            for (int i = 15; i >= 13; i--)
               if (leadSeq[(size_t)i].second || i == 13)
               {
                  leadSeq[(size_t)i] = { sp.Uniform() < 0.6 ? 0 : 4, true };
                  break;
               }
            // A named mood leans the line onto the chord: the beats land on root, third or fifth and the
            // line opens on the third, the note that says major or minor.
            if (g.Quadrant() != Graph::kNoQuad)
            {
               bool first = true;
               for (int i = 0; i < 16; i++)
                  if (leadSeq[(size_t)i].second && (i % 4 == 0 || first))
                  {
                     int& dg = leadSeq[(size_t)i].first;
                     const int m = ((dg % 7) + 7) % 7;
                     if (first)
                        dg += 2 - m;
                     else if (m == 1 || m == 3 || m == 5)
                        dg -= 1;
                     else if (m == 6)
                        dg += 1;
                     dg = std::clamp(dg, -2, 7);
                     first = false;
                  }
            }
            Rng nb(std::string("notes:lead:") + st.id + ":" + std::to_string(recipe.seed));
            if (!mine && nb.Uniform() < 0.5) // a bar a player in the note library plays, in place of the drawn line
            {
               const auto line = BankLine(out.scale, false, nb);
               for (int i = 0; i < 16; i++)
                  leadSeq[(size_t)i] = { line[(size_t)i].first > 9 ? line[(size_t)i].first - 7 : line[(size_t)i].first, line[(size_t)i].second > 0.0 };
            }
            for (int i = 0; i < 16; i++)
               if (leadSeq[(size_t)i].second)
               {
                  vel[(size_t)i] = std::clamp((i % 4 == 0 ? dir.velMean + 0.15 : dir.velMean) + sp.Uniform(-dir.velSpread, dir.velSpread), 0.3, 1.0);
                  note[(size_t)i] = degreeNote(leadSeq[(size_t)i].first, 3);
               }
            const double leadRate = sp.Uniform() < 0.3 || recipe.energy < -0.35f ? 0.5 : 0.25;
            const double leadGate = sp.Uniform(60.0, 100.0) * (recipe.energy > 0.35f ? 0.7 : 1.0);
            const int sq = sequence(vel, note, leadRate, leadGate, 16);
            g.melodic = true;
            const int leadSeed = sp.Range(1 << 30);
            const int sy = real.empty() ? g.Add("Wavetable", leadSeed, k) : g.Add("Wind", 0, real);
            g.melodic = false;
            g.Connect(sq, sy, true);
            int end = sy;
            if (sp.Uniform() < 0.85) // a dotted echo is how a lead gets its space
            {
               const int dl = g.Add("Delay", sp.Range(1 << 30), F({ { "mix", sp.Uniform(0.18, 0.3) }, { "timeMs", 0.75 * beatMs }, { "feedback", sp.Uniform(25.0, 45.0) }, { "tone", -0.1 },
                                                                    { "sync", 0.0 }, { "wow", 0.0 }, { "flutter", 0.0 }, { "saturation", 0.0 }, { "diffusion", 0.0 } }));
               g.Connect(end, dl, false);
               end = dl;
            }
            synths.push_back(sy);
            chans.push_back({ end, 0.0f });
            specialWet = sp.Uniform(0.1, 0.3);
            specialDecay = sp.Uniform(1.0, 2.2);
         }
      }
      else if (texPart)
      {
         // Sound with no pulse: it holds, drifts and breathes across the loop.
         // Kinds 6-8 are nature foley merged into textures (owner, 2026-10-30: birds, water, leaves, wind; wind is kind 4).
         const int kind = sp.Range(9);
         const double cyc = sp.Uniform() < 0.5 ? (double)loopBeats : loopBeats / 2.0; // a whole number of cycles per loop, so it loops
         specialWet = sp.Uniform(0.3, 0.6);
         specialDecay = sp.Uniform(3.0, 6.0);
         auto bed = [&](int table, int filter, double cutLo, double cutHi, double res, int octave)
         {
            Params k;
            wt(k, table, sp.Uniform(0.0, 1.0), filter, sp.Uniform(cutLo, cutHi), res);
            k["a.unison"] = { 'i', std::to_string(2 + sp.Range(3)) };
            k["a.detune"] = { 'f', num(sp.Uniform(8.0, 40.0)) };
            k["a.stereoWidth"] = { 'f', "1" };
            k["a.ampAttack"] = { 'f', num(std::min(3500.0, loopBeats * beatMs * 0.5)) };
            k["a.ampSustain"] = { 'f', "1" };
            k["a.ampRelease"] = { 'f', "2500" };
            k["a.octave"] = { 'i', std::to_string(octave) };
            const int tx = g.Add("Wavetable", sp.Range(1 << 30), k);
            std::vector<double> vel(16, 0.0);
            std::vector<int> note(16, degreeNote(sp.Range(5), 1));
            vel[0] = 1.0;
            g.Connect(sequence(vel, note, loopBeats, 100.0, 1), tx, true);
            sweep(tx, "a.cutoff", cutLo * 0.6, cutHi * 1.5, cyc, sp.Uniform(0.0, 1.0));
            sweep(tx, "a.position", 0.1, 0.9, cyc, sp.Uniform(0.0, 1.0));
            synths.push_back(tx);
            return tx;
         };
         // Owner's review, 2026-10-29: textures "mostly sound like grumbly bass" (low share 0.113 vs the library's pad
         // loops 0.042), so the beds sit an octave up and the rumble became an ocean (item 18).
         if (kind == 0) // drone: dark, wide, slow
            chans.push_back({ bed(sp.Range(2) ? 56 : 59, 2, 450.0, 1600.0, sp.Uniform(0.1, 0.35), 1), 0.0f });
         else if (kind == 1) // vowel bed: a held, breathy formant
            chans.push_back({ bed(sp.Range(2) ? 46 : 43, 1, 1500.0, 4500.0, 0.0, 0), 0.0f });
         else if (kind == 2) // shimmer: high, bright, glassy
            chans.push_back({ bed(sp.Range(2) ? 62 : 63, 1, 3000.0, 8000.0, 0.0, 1), 0.0f });
         else if (kind == 3) // ocean: low-passed noise whose cutoff swells and falls once or twice a loop, like waves
         {
            Params n = F({ { "volume", 0.8 }, { "osc1Vol", 0.0 }, { "osc2Vol", 0.0 }, { "sub", 0.0 }, { "noise", 1.0 }, { "attack", 1500.0 },
                           { "decay", 200.0 }, { "sustain", 1.0 }, { "release", 2000.0 }, { "cutoff", 900.0 }, { "resonance", 0.0 },
                           { "voices", 1.0 }, { "keyTrack", 0.0 } });
            n["filterType"] = { 'i', "2" };
            const int nv = g.Add("Analog", sp.Range(1 << 30), n);
            std::vector<double> vel(16, 0.0);
            vel[0] = 1.0;
            g.Connect(sequence(vel, std::vector<int>(16, 60), loopBeats, 100.0, 1), nv, true);
            sweep(nv, "cutoff", sp.Uniform(250.0, 450.0), sp.Uniform(1800.0, 3500.0), cyc, sp.Uniform(0.0, 1.0));
            chans.push_back({ nv, -2.0f });
         }
         else if (kind == 4) // wind: noise through a band-pass that wanders
         {
            Params n = F({ { "volume", 0.8 }, { "osc1Vol", 0.0 }, { "osc2Vol", 0.0 }, { "sub", 0.0 }, { "noise", 1.0 }, { "attack", 1200.0 },
                           { "decay", 200.0 }, { "sustain", 1.0 }, { "release", 1800.0 }, { "cutoff", 18000.0 }, { "voices", 1.0 }, { "keyTrack", 0.0 } });
            n["filterType"] = { 'i', "0" };
            const int nv = g.Add("Analog", sp.Range(1 << 30), n);
            std::vector<double> vel(16, 0.0);
            vel[0] = 1.0;
            g.Connect(sequence(vel, std::vector<int>(16, 60), loopBeats, 100.0, 1), nv, true);
            Params f = F({ { "freq", 700.0 }, { "q", sp.Uniform(0.8, 3.0) }, { "mix", 1.0 } });
            f["type"] = { 'f', "6" }; // effect params are floats: an "i" key is never read
            const int af = g.Add("Audio Filter", sp.Range(1 << 30), f);
            g.Connect(nv, af, false);
            sweep(af, "freq", sp.Uniform(250.0, 500.0), sp.Uniform(1800.0, 4000.0), cyc, sp.Uniform(0.0, 1.0));
            chans.push_back({ af, 0.0f });
         }
         else if (kind >= 6) // nature: events in phrases (Farnell, Designing Sound) over a quiet bed of moving air
         {
            // A bed of low-passed noise whose cutoff drifts, under every nature kind.
            Params n = F({ { "volume", 0.7 }, { "osc1Vol", 0.0 }, { "osc2Vol", 0.0 }, { "sub", 0.0 }, { "noise", 1.0 }, { "attack", 1500.0 },
                           { "decay", 200.0 }, { "sustain", 1.0 }, { "release", 2000.0 }, { "cutoff", 1200.0 }, { "resonance", 0.0 },
                           { "voices", 1.0 }, { "keyTrack", 0.0 } });
            n["filterType"] = { 'i', "2" };
            const int air = g.Add("Analog", sp.Range(1 << 30), n);
            std::vector<double> held(16, 0.0);
            held[0] = 1.0;
            g.Connect(sequence(held, std::vector<int>(16, 60), loopBeats, 100.0, 1), air, true);
            sweep(air, "cutoff", sp.Uniform(500.0, 900.0), sp.Uniform(1800.0, 3200.0), cyc, sp.Uniform(0.0, 1.0));
            chans.push_back({ air, kind == 7 ? -6.0f : -12.0f });
            // Phrases: two to five events close together, then a gap.
            std::vector<double> vel(16, 0.0);
            std::vector<int> note(16, 96);
            for (int b = sp.Range(3); b < 16; b += 4 + sp.Range(5))
               for (int j = 0; j < 2 + sp.Range(4) && b + j < 16; j++)
                  vel[(size_t)(b + j)] = sp.Uniform(0.4, 1.0);
            vel[(size_t)sp.Range(4)] = 0.9;
            if (kind == 6) // birds: sine chirps, 2-5 kHz, a fast glide up or down in each
            {
               for (int i = 0; i < 16; i++)
                  note[(size_t)i] = 96 + sp.Range(10);
               Params k;
               wt(k, 0, 0.0, 0, 18000, 0.0);
               k["a.pitchAmount"] = { 'f', num(sp.Uniform() < 0.5 ? sp.Uniform(-14.0, -5.0) : sp.Uniform(5.0, 14.0)) };
               k["a.pitchDecay"] = { 'f', num(sp.Uniform(20.0, 70.0)) };
               k["a.ampDecay"] = { 'f', num(sp.Uniform(30.0, 90.0)) };
               k["a.ampSustain"] = { 'f', "0" };
               k["a.ampRelease"] = { 'f', "20" };
               const int bird = g.Add("Wavetable", sp.Range(1 << 30), k);
               const int src = sequence(vel, note, 0.25, 30.0, 16);
               const int bh = g.Add("Humanizer", sp.Range(1 << 30), F({ { "timingMs", sp.Uniform(10.0, 35.0) }, { "velocityPct", 30.0 } }));
               g.Connect(src, bh, true);
               g.Connect(bh, bird, true);
               chans.push_back({ bird, -6.0f });
            }
            else if (kind == 7) // water: bubbles, sines that rise as they form (Minnaert), dense over the stream's hiss
            {
               for (int i = 0; i < 16; i++)
                  if (vel[(size_t)i] == 0.0 && sp.Uniform() < 0.5)
                     vel[(size_t)i] = sp.Uniform(0.2, 0.6);
               for (int i = 0; i < 16; i++)
                  note[(size_t)i] = 79 + sp.Range(20);
               Params k;
               wt(k, 0, 0.0, 0, 18000, 0.0);
               k["a.pitchAmount"] = { 'f', num(sp.Uniform(-18.0, -6.0)) };
               k["a.pitchDecay"] = { 'f', num(sp.Uniform(10.0, 40.0)) };
               k["a.ampDecay"] = { 'f', num(sp.Uniform(20.0, 70.0)) };
               k["a.ampSustain"] = { 'f', "0" };
               k["a.ampRelease"] = { 'f', "20" };
               const int drop = g.Add("Wavetable", sp.Range(1 << 30), k);
               const int src = sequence(vel, note, 0.125, 30.0, 16);
               const int wh = g.Add("Humanizer", sp.Range(1 << 30), F({ { "timingMs", sp.Uniform(15.0, 40.0) }, { "velocityPct", 40.0 } }));
               g.Connect(src, wh, true);
               g.Connect(wh, drop, true);
               chans.push_back({ drop, -8.0f });
            }
            else // leaves: short band-passed noise crackles in gusts, 2.5-7 kHz
            {
               Params nn = F({ { "volume", 0.8 }, { "osc1Vol", 0.0 }, { "osc2Vol", 0.0 }, { "sub", 0.0 }, { "noise", 1.0 }, { "attack", 0.0 },
                               { "decay", sp.Uniform(15.0, 60.0) }, { "sustain", 0.0 }, { "release", 20.0 }, { "cutoff", sp.Uniform(2500.0, 7000.0) },
                               { "resonance", 0.15 }, { "voices", 4.0 }, { "keyTrack", 0.0 } });
               nn["filterType"] = { 'i', "8" };
               const int leaf = g.Add("Analog", sp.Range(1 << 30), nn);
               const int src = sequence(vel, note, 0.125, 30.0, 16);
               const int lh = g.Add("Humanizer", sp.Range(1 << 30), F({ { "timingMs", sp.Uniform(10.0, 35.0) }, { "velocityPct", 30.0 } }));
               g.Connect(src, lh, true);
               g.Connect(lh, leaf, true);
               chans.push_back({ leaf, -4.0f });
            }
            specialWet = sp.Uniform(0.2, 0.45);
         }
         else // grain: scattered glassy specks over a quiet bed
         {
            Params k;
            wt(k, 58, sp.Uniform(0.0, 1.0), 1, sp.Uniform(5000.0, 12000.0), 0.0);
            k["a.ampDecay"] = { 'f', num(sp.Uniform(60.0, 240.0)) };
            k["a.ampSustain"] = { 'f', "0" };
            k["a.ampRelease"] = { 'f', "60" };
            const int gr = g.Add("Wavetable", sp.Range(1 << 30), k);
            std::vector<double> vel(16, 0.0);
            std::vector<int> note(16, 72);
            for (int i = 0; i < 16; i++)
               if (sp.Uniform() < 0.35)
               {
                  vel[(size_t)i] = sp.Uniform(0.25, 0.9);
                  note[(size_t)i] = 66 + sp.Range(24);
               }
            vel[(size_t)sp.Range(4)] = 0.8;
            g.Connect(sequence(vel, note, 0.5, 25.0, 16), gr, true);
            sweep(gr, "a.position", 0.0, 1.0, cyc, sp.Uniform(0.0, 1.0));
            chans.push_back({ gr, 0.0f });
            chans.push_back({ bed(sp.Range(2) ? 56 : 59, 2, 400.0, 1400.0, 0.1, 1), -9.0f });
            specialWet = sp.Uniform(0.45, 0.7);
         }
      }
      else // foley: taps, steps, knocks, drips and rustles, placed by hand-like irregular timing
      {
         const int kind = sp.Range(10);
         specialWet = sp.Uniform(0.08, 0.3);
         specialDecay = sp.Uniform(0.6, 1.8);
         std::vector<double> vel(16, 0.0);
         std::vector<int> note(16, 60);
         const double density = kind == 5 ? sp.Uniform(0.5, 0.9) : kind == 2 ? sp.Uniform(0.2, 0.4) : sp.Uniform(0.15, 0.5);
         for (int i = 0; i < 16; i++)
            if (sp.Uniform() < density)
            {
               vel[(size_t)i] = sp.Uniform(0.35, 1.0);
               note[(size_t)i] = 52 + sp.Range(14);
            }
         // Three ways to place the hits: scattered, in bursts with gaps, or walking evenly.
         const int layout = sp.Range(3);
         if (layout == 1)
         {
            std::fill(vel.begin(), vel.end(), 0.0);
            for (int b = sp.Range(4); b < 16; b += 5 + sp.Range(4))
               for (int j = 0; j < 2 + sp.Range(3) && b + j < 16; j++)
               {
                  vel[(size_t)(b + j)] = sp.Uniform(0.4, 1.0);
                  note[(size_t)(b + j)] = 52 + sp.Range(14);
               }
         }
         else if (layout == 2)
         {
            std::fill(vel.begin(), vel.end(), 0.0);
            const int gap = 2 + sp.Range(3);
            for (int i = sp.Range(gap); i < 16; i += gap)
               vel[(size_t)i] = sp.Uniform(0.55, 1.0);
         }
         vel[(size_t)sp.Range(4)] = 1.0;
         const double rate = kind == 5 || kind == 7 || kind == 9 ? 0.25 : 0.5;
         int src = sequence(vel, note, rate, 20.0, 16);
         src = [&]()
         {
            const int hu = g.Add("Humanizer", sp.Range(1 << 30), F({ { "timingMs", sp.Uniform(15.0, 45.0) }, { "velocityPct", 25.0 } }));
            g.Connect(src, hu, true);
            return hu;
         }();
         auto noiseHit = [&](int filter, double cut, double res, double dec, double vol)
         {
            Params nn = F({ { "volume", vol }, { "osc1Vol", 0.0 }, { "osc2Vol", 0.0 }, { "sub", 0.0 }, { "noise", 1.0 }, { "attack", 0.0 },
                            { "decay", dec }, { "sustain", 0.0 }, { "release", dec * 0.5 }, { "cutoff", cut }, { "resonance", res },
                            { "voices", 1.0 }, { "keyTrack", 0.0 } });
            nn["filterType"] = { 'i', std::to_string(filter) };
            return g.Add("Analog", sp.Range(1 << 30), nn);
         };
         int voice = 0;
         switch (kind)
         {
         case 0: // footsteps: a low thud under a soft filtered scuff
         {
            // Surface drives the scuff: dirt is dull, wood hollow, concrete short and bright, gravel long and crunchy.
            const int surface = sp.Range(4);
            const double cuts[4][2] = { { 250.0, 600.0 }, { 900.0, 2200.0 }, { 2500.0, 5000.0 }, { 4000.0, 9000.0 } };
            const double decs[4][2] = { { 90.0, 170.0 }, { 60.0, 130.0 }, { 30.0, 70.0 }, { 140.0, 280.0 } };
            voice = noiseHit(surface == 3 ? 2 : 1, sp.Uniform(cuts[surface][0], cuts[surface][1]), surface == 1 ? 0.35 : 0.1,
                             sp.Uniform(decs[surface][0], decs[surface][1]), 0.9);
            g.Connect(src, voice, true);
            Params k;
            wt(k, 10, 0.1, 1, 500, 0.0);
            k["a.pitchAmount"] = { 'f', "8" };
            k["a.pitchDecay"] = { 'f', "30" };
            k["a.ampDecay"] = { 'f', num(sp.Uniform(80.0, 160.0)) };
            k["a.ampSustain"] = { 'f', "0" };
            k["a.ampRelease"] = { 'f', "30" };
            k["a.octave"] = { 'i', "-1" };
            const int th = g.Add("Wavetable", sp.Range(1 << 30), k);
            g.Connect(src, th, true);
            chans.push_back({ th, -3.0f });
            break;
         }
         case 1: // knocks: a struck wooden body
         {
            Params k;
            wt(k, sp.Range(2) ? 16 : 49, sp.Uniform(0.0, 0.5), 1, sp.Uniform(1500.0, 4000.0), 0.0);
            k["a.ampDecay"] = { 'f', num(sp.Uniform(40.0, 160.0)) };
            k["a.ampSustain"] = { 'f', "0" };
            k["a.ampRelease"] = { 'f', "30" };
            k["a.octave"] = { 'i', std::to_string(-1 + sp.Range(2)) };
            voice = g.Add("Wavetable", sp.Range(1 << 30), k);
            g.Connect(src, voice, true);
            break;
         }
         case 2: // drips: a sine that bends up fast, high, with a tail
         {
            Params k;
            wt(k, 0, 0.0, 0, 18000, 0.0);
            k["a.pitchAmount"] = { 'f', num(sp.Uniform(-12.0, -4.0)) };
            k["a.pitchDecay"] = { 'f', num(sp.Uniform(25.0, 70.0)) };
            k["a.ampDecay"] = { 'f', num(sp.Uniform(70.0, 200.0)) };
            k["a.ampSustain"] = { 'f', "0" };
            k["a.ampRelease"] = { 'f', "50" };
            k["a.octave"] = { 'i', "2" };
            voice = g.Add("Wavetable", sp.Range(1 << 30), k);
            g.Connect(src, voice, true);
            specialWet = sp.Uniform(0.3, 0.55);
            break;
         }
         case 3: // clock ticks: two short metallic clicks
         {
            Params m = F({ { "transient", 1.6 }, { "decay", sp.Uniform(0.05, 0.14) }, { "stiffness", sp.Uniform(1.0, 2.0) },
                           { "filterCutoff", sp.Uniform(4000.0, 12000.0) }, { "volume", 0.8 }, { "width", 0.2 } });
            m["material"] = { 'i', std::to_string(sp.Range(8)) };
            voice = g.Add("Metallic", sp.Range(1 << 30), m);
            g.Connect(src, voice, true);
            break;
         }
         case 4: // paper and cloth: a high, breathy rustle
            voice = noiseHit(2, sp.Uniform(3000.0, 9000.0), 0.15, sp.Uniform(80.0, 260.0), 0.8);
            g.Connect(src, voice, true);
            break;
         case 5: // crackle: many tiny ticks, fire or vinyl
            voice = noiseHit(1, sp.Uniform(5000.0, 14000.0), 0.0, sp.Uniform(8.0, 25.0), 0.9);
            g.Connect(src, voice, true);
            break;
         case 6: // glass: bright clinks that ring
         {
            Params m = F({ { "transient", 1.2 }, { "decay", sp.Uniform(0.25, 0.7) }, { "stiffness", sp.Uniform(1.5, 2.0) },
                           { "filterCutoff", sp.Uniform(9000.0, 16000.0) }, { "volume", 0.7 }, { "width", 0.5 } });
            m["material"] = { 'i', std::to_string(sp.Range(8)) };
            voice = g.Add("Metallic", sp.Range(1 << 30), m);
            g.Connect(src, voice, true);
            specialWet = sp.Uniform(0.2, 0.45);
            break;
         }
         case 7: // typing: tiny dry clicks, a hard and a soft one
            voice = noiseHit(2, sp.Uniform(2500.0, 7000.0), 0.3, sp.Uniform(6.0, 18.0), 0.9);
            g.Connect(src, voice, true);
            specialWet = sp.Uniform(0.03, 0.12);
            break;
         case 8: // bubbles: little sines that bend up
         {
            Params k;
            wt(k, 0, 0.0, 0, 18000, 0.0);
            k["a.pitchAmount"] = { 'f', num(sp.Uniform(5.0, 14.0)) };
            k["a.pitchDecay"] = { 'f', num(sp.Uniform(15.0, 45.0)) };
            k["a.ampDecay"] = { 'f', num(sp.Uniform(40.0, 110.0)) };
            k["a.ampSustain"] = { 'f', "0" };
            k["a.ampRelease"] = { 'f', "30" };
            k["a.octave"] = { 'i', std::to_string(1 + sp.Range(2)) };
            voice = g.Add("Wavetable", sp.Range(1 << 30), k);
            g.Connect(src, voice, true);
            specialWet = sp.Uniform(0.15, 0.4);
            break;
         }
         default: // heartbeat or hand-on-table: soft double thumps
         {
            Params k;
            wt(k, 10, 0.0, 1, 400, 0.0);
            k["a.pitchAmount"] = { 'f', num(sp.Uniform(10.0, 20.0)) };
            k["a.pitchDecay"] = { 'f', num(sp.Uniform(40.0, 90.0)) };
            k["a.ampDecay"] = { 'f', num(sp.Uniform(110.0, 240.0)) };
            k["a.ampSustain"] = { 'f', "0" };
            k["a.ampRelease"] = { 'f', "60" };
            k["a.octave"] = { 'i', "-1" };
            voice = g.Add("Wavetable", sp.Range(1 << 30), k);
            g.Connect(src, voice, true);
            break;
         }
         }
         chans.push_back({ voice, 0.0f });
      }
   }

   const bool dryDrums = part == Part::Kicks || part == Part::Snares || part == Part::Toms;
   const bool reverbOn = (!ban.count("Reverb") || pads || ownSpace) && !bassPart && !dryDrums;
   // The melodic parts and the full mix take their room as a send: the kit and the bass stay dry and centred, the
   // rest is spread across the stereo field, and the return is high-passed so the tail never smears the low end.
   // Pads, drums, bass, fx, foley and textures keep the insert below (their room is the sound).
   const bool sendBus = !pads && !fxPart && !foleyPart && !texPart && !drumPart && !bassPart && !dryDrums;
   int end = 0;
   auto mixOf = [&](const std::vector<std::pair<int, float>>& in, const std::vector<double>& pans)
   {
      Params mp;
      mp["channels"] = { 'i', std::to_string(in.size()) };
      for (size_t i = 0; i < in.size(); i++)
      {
         mp["gain" + std::to_string(i)] = { 'f', Num(in[i].second) };
         if (i < pans.size() && std::abs(pans[i]) > 0.01)
            mp["pan" + std::to_string(i)] = { 'f', Num(pans[i]) };
      }
      const int m = g.Add("Mixer", 0, mp);
      for (const auto& ch : in)
         g.Connect(ch.first, m, false);
      return m;
   };
   auto highPass = [&](int from, double freq)
   {
      // Every knob pinned: Add() draws the ones left out, and a drawn envAmount sweeps the cutoff into the loop.
      Params hp = F({ { "freq", freq }, { "q", 0.707 }, { "mix", 1.0 }, { "gain", 0.0 }, { "envAmount", 0.0 }, { "drive", 0.0 } });
      hp["type"] = { 'f', "3" }; // AudioFilterDsp::kHP12
      const int f = g.Add("Audio Filter", 0, hp);
      g.Connect(from, f, false);
      return f;
   };
   // Music Kits cut_space / clear EQ shaping (more.py, mixdown.py, ref_match.py):
   // removes 200-400 Hz mud build-up, tames 2.5-5 kHz harshness, and shelves extreme air.
   auto clearEq = [&](int from, double hpHz, double mudDipDb, double harshDipDb, double airDb, double airHz)
   {
      Params eq = F({
         { "band1Type", hpHz > 0.0 ? 4.0 : 0.0 }, { "band1Freq", hpHz > 0.0 ? hpHz : 80.0 }, { "band1Q", 0.707 }, { "band1Gain", 0.0 },
         { "band2Freq", 290.0 }, { "band2Q", 0.8 }, { "band2Gain", mudDipDb },
         { "band3Freq", 3300.0 }, { "band3Q", 0.8 }, { "band3Gain", harshDipDb },
         { "band5Freq", airHz }, { "band5Q", 0.707 }, { "band5Gain", airDb }
      });
      const int f = g.Add("EQ", 0, eq);
      g.Connect(from, f, false);
      return f;
   };
   if (sendBus)
   {
      std::vector<std::pair<int, float>> low, mid;
      for (const auto& ch : chans)
         (lowNodes.count(ch.first) ? low : mid).push_back({ ch.first, ch.second + st.trim });
      // Gentle symmetric stereo spread across upper/melodic layers while keeping low end dead centre
      // (musickits target side: -3 to -7 dB against mid).
      std::vector<double> midPans;
      if (mid.size() > 1)
      {
         midPans.resize(mid.size(), 0.0);
         for (size_t i = 0; i < mid.size(); i++)
         {
            const double t = (double)i / (double)(mid.size() - 1) * 2.0 - 1.0; // -1..1
            midPans[i] = t * 0.42;
         }
      }
      int midEnd = mid.empty() ? 0 : mixOf(mid, midPans);
      if (full && midEnd != 0)
         midEnd = clearEq(highPass(midEnd, 150.0), 0.0, -1.5, -2.5, -1.5, 10500.0);
      std::vector<std::pair<int, float>> bus;
      if (!low.empty())
         bus.push_back({ mixOf(low, {}), 0.0f });
      if (midEnd != 0)
         bus.push_back({ midEnd, 0.0f });
      if (reverbOn && midEnd != 0)
      {
         const double wet = ownSpace ? specialWet : std::string(st.family) == "ambient" ? 0.45 : 0.15;
         const double decay = ownSpace ? specialDecay : std::string(st.family) == "ambient" ? 3.0 : 1.2;
         const int rv = g.Add("Reverb", seed(), F({ { "mix", 1.0 }, { "decay", decay } }));
         g.Connect(midEnd, rv, false);
         // Equal-power insert at mix m is dry cos, wet sin; the same balance as a send is tan(pi m / 2).
         const double retDb = 20.0 * std::log10(std::max(1e-4, std::tan(M_PI * 0.5 * std::clamp(wet, 0.0, 0.98))));
         // Shape the reverb return (more.py::cut_space): 320 Hz HP24 + 3.3 kHz -3 dB dip + 8 kHz -2 dB shelf.
         bus.push_back({ clearEq(rv, 320.0, 0.0, -3.0, -2.0, 8000.0), (float)retDb });
      }
      end = mixOf(bus, {});
   }
   else
   {
   Params mp;
   mp["channels"] = { 'i', std::to_string(chans.size()) };
   for (size_t i = 0; i < chans.size(); i++)
      mp["gain" + std::to_string(i)] = { 'f', Num(chans[i].second + st.trim) };
   const int mx = g.Add("Mixer", 0, mp);
   for (const auto& ch : chans)
      g.Connect(ch.first, mx, false);
   end = mx;
   if (hasNeuralFx && !drumPart)
   {
      // Neural Studio FX Chain (Brain 2 FX Head): analog tube saturation, lush stereo phaser, subtle lo-fi texture.
      if (lastNeuralFx.drive > 0.36f && !ban.count("Saturator"))
      {
         const double amt = std::clamp((double)(lastNeuralFx.drive - 0.25f) * 0.75, 0.12, 0.55);
         const int sat = g.Add("Saturator", seed(), F({ { "model1", 1.0 }, { "amount1", amt }, { "mix", 0.55 } }));
         g.Connect(end, sat, false);
         end = sat;
      }
      if (lastNeuralFx.chorusMix > 0.36f && !bassPart && !pads && !ban.count("Phaser"))
      {
         const double pMix = std::clamp((double)(lastNeuralFx.chorusMix - 0.20f) * 0.8, 0.12, 0.42);
         const int ph = g.Add("Phaser", seed(), F({ { "cutoff", 700.0 + 1200.0 * (double)lastNeuralFx.aPos }, { "depth", 0.55 },
                                                    { "order", 4.0 }, { "spread", 0.65 }, { "rate", 0.18 + 0.65 * (double)lastNeuralFx.lfoRate },
                                                    { "mix", pMix } }));
         g.Connect(end, ph, false);
         end = ph;
      }
      if (recipe.variation > 0.78f && recipe.tone < 0.15f && !bassPart && !pads && !ban.count("Bitcrush"))
      {
         const int bc = g.Add("Bitcrush", seed(), F({ { "rate", 14000.0 }, { "bits", 10.0 }, { "dither", 1.0 }, { "mix", 0.22 } }));
         g.Connect(end, bc, false);
         end = bc;
      }
   }
   // Tame harshness & extreme air on bright drum layers (never touching kicks' low end).
   if (part == Part::Hats || part == Part::Snares || part == Part::Drums)
      end = clearEq(end, 0.0, 0.0, -2.0, -1.5, 10500.0);
   if (reverbOn)
   {
      const bool wide = std::string(st.family) == "ambient" || pads || fxPart || texPart;
      // Delay runs BEFORE Chorus so DelayKernel's mono sum never collapses Chorus stereo width (HANDOFF.md).
      if (pads && padDelay)
      {
         const double dlMix = hasNeuralFx ? std::clamp((double)lastNeuralFx.delayMix, 0.08, 0.45) : padDelayMix;
         const int dl = g.Add("Delay", seed(), F({ { "mix", dlMix }, { "timeMs", padDelayBeats * 60000.0 / out.bpm }, { "feedback", padDelayFb },
                                                   { "tone", -0.4 }, { "bounce", 1.0 }, { "sync", 0.0 } }));
         g.Connect(end, dl, false);
         end = dl;
      }
      if (pads)
      {
         Rng cr(std::string("padchorus:") + std::to_string(recipe.seed));
         const double chMix = hasNeuralFx ? std::clamp((double)lastNeuralFx.chorusMix * 1.15, 0.15, 0.60) : cr.Uniform(0.25, 0.5);
         const int ch = g.Add("Chorus", seed(), F({ { "mix", chMix }, { "delay", cr.Uniform(8.0, 18.0) }, { "depth", cr.Uniform(3.0, 8.0) },
                                                    { "rate", cr.Uniform(0.15, 0.6) }, { "spread", cr.Uniform(0.5, 1.0) } }));
         g.Connect(end, ch, false);
         end = ch;
      }
      double rvMix = pads ? padWet : ownSpace ? specialWet : wide ? 0.45 : drumPart ? 0.05 : 0.15;
      double rvDec = pads ? padDecay : ownSpace ? specialDecay : wide ? 3.0 : drumPart ? 0.5 : 1.2;
      if (hasNeuralFx && !drumPart)
      {
         rvMix = std::clamp(0.65 * (double)lastNeuralFx.reverbMix + 0.35 * rvMix, 0.05, pads ? 0.65 : 0.45);
         rvDec = std::clamp(0.65 * (0.4 + 4.5 * (double)lastNeuralFx.reverbDecay) + 0.35 * rvDec, 0.35, pads ? 6.0 : 3.2);
      }
      // Parallel shaped reverb return keeps dry warmth intact while preventing muddy/harsh tails.
      const int rv = g.Add("Reverb", seed(), F({ { "mix", 1.0 }, { "decay", rvDec } }));
      g.Connect(end, rv, false);
      const double retDb = 20.0 * std::log10(std::max(1e-4, std::tan(M_PI * 0.5 * std::clamp(rvMix, 0.0, 0.98))));
      const int wetEnd = clearEq(rv, drumPart ? 250.0 : 320.0, 0.0, -3.0, -2.0, 8000.0);
      end = mixOf({ { end, 0.0f }, { wetEnd, (float)retDb } }, {});
   }
   }
   // The master's floor: nothing under 30 Hz. A voice an octave down under a low note plays near 20 Hz, which no
   // speaker gives back; left in, it is half the loop's power and the loudness match turns everything audible down.
   {
      // Every knob pinned: Add() draws the ones left out, and a drawn envAmount sweeps the cutoff into the loop.
      Params hp = F({ { "freq", 30.0 }, { "q", 0.707 }, { "mix", 1.0 }, { "gain", 0.0 }, { "envAmount", 0.0 }, { "drive", 0.0 } });
      hp["type"] = { 'f', "4" }; // AudioFilterDsp::kHP24; an "i" key is never read (effect params are floats)
      const int hpf = g.Add("Audio Filter", 0, hp);
      g.Connect(end, hpf, false);
      end = hpf;
   }
   const int lm = g.Add("Limiter", 0);
   g.Connect(end, lm, false);

   // Motion: round(mod * 3) timbre params on the synths, each swept around
   // the middle of its range, as styled.py's LFO cables do.
   std::vector<std::pair<int, const GenRow*>> targets;
   for (int sy : synths)
      for (const GenRow& row : kGenRows)
         if (row.moves && g.types[sy] == row.type)
            targets.push_back({ sy, &row });
   for (size_t i = targets.size(); i > 1; i--)
      std::swap(targets[i - 1], targets[(size_t)rng.Range((int)i)]);
   const int k = (int)std::lround(st.mod * 3.0f);
   for (int i = 0; i < k && i < (int)targets.size(); i++)
   {
      const GenRow& row = *targets[i].second;
      const float depth = 0.1f + 0.5f * st.mod * (float)rng.Uniform();
      // A sweep around the middle of a knob's whole range overrides a designed voice (a bass's 1 kHz cutoff swept
      // to 9 kHz, drive swept to half): only the parts with no designed voice keep it (pads, textures, fx, foley).
      // The draws stay, so nothing after moves.
      const bool keep = pads || part == Part::Textures || part == Part::Fx || part == Part::Foley;
      app::OfflineGraph::Motion m;
      m.node = targets[i].first;
      m.key = row.key;
      m.lo = row.lo + (row.hi - row.lo) * (0.5f - 0.5f * depth);
      m.hi = row.lo + (row.hi - row.lo) * (0.5f + 0.5f * depth);
      const double periods[] = { 4.0, 8.0, 16.0 };
      m.periodBeats = periods[rng.Range(3)];
      m.phase = rng.Uniform();
      if (keep)
         out.motions.push_back(m);
   }

   char head[96];
   snprintf(head, sizeof(head), "transport %g 4 4 %d %d", out.bpm, root, out.scale);
   g.lines.insert(g.lines.begin() + 2, head);
   g.lines.insert(g.lines.begin() + 3, std::string("# style: ") + st.id + " seed " + std::to_string(recipe.seed) + " part " + PartName(part));
   out.patch = g.Text();
   out.tap = lm;
   if (mine)
   {
      const SampleCriticData::StyleDirective& dir = StyleDirectiveFor(st.id);
      float phi[UserStyle::kFeatureDim] = {};
      int kicks = 0, hats = 0, bassHits = 0;
      for (int s = 0; s < 16; s++)
      {
         if (*lanes[0] && lanes[0][s] != '.') kicks++;
         if (*lanes[2] && lanes[2][s] != '.') hats++;
         if (s < (int)bass.size() && bass[(size_t)s] != '.') bassHits++;
      }
      phi[0] = (float)kicks / 8.0f;
      phi[1] = (float)hats / 16.0f;
      phi[2] = drumSync;
      phi[3] = st.swing * 3.0f;
      phi[4] = st.groove;
      phi[5] = drumNov;
      phi[6] = st.motifDensity;
      phi[7] = (float)st.motifRange / 8.0f;
      phi[8] = melNov;
      phi[9] = (float)bassHits / 16.0f;
      // Perceptual pillars + valence/arousal + style descriptors
      const float tension = std::clamp(2.0f * dir.affect[1] * (1.0f - dir.affect[0]), 0.0f, 1.0f); // tense quadrant
      phi[10] = 0.5f * (dir.pillars[0] + dir.pocket);     // danceability & pocket
      phi[11] = 0.5f * (dir.pillars[1] + dir.affect[1]);  // energy & arousal
      phi[12] = 0.5f * (dir.pillars[2] + dir.affect[0]);  // valence
      phi[13] = 0.5f * (dir.pillars[3] + dir.complexity); // brightness & complexity
      phi[14] = 0.5f * (dir.pillars[4] + tension);        // contrast & tension
      phi[15] = 1.0f;
      UserStyle::NoteFeatures(phi);
   }
   return out;
}

bool JudgeMelody(const std::vector<int>& pitches, int root, int scale, float& score)
{
   (void)scale; // the corpus model is in pitch classes from the root; the scale is the caller's snap
   score = 0.0f;
   return CriticJudgePitches(pitches, root, score);
}

std::vector<std::string> PoolTypes()
{
   std::set<std::string> fixed = { "Drum Sequencer", "Note Sequencer", "Chorder", "Arpeggiator", "Mixer", "Limiter" };
   std::vector<std::string> out;
   for (const GenType& t : kGenTypes)
      if (!fixed.count(t.name))
         out.push_back(t.name);
   return out;
}

Compiled Probe(const std::string& type)
{
   Compiled out;
   const GenType* t = TypeOf(type);
   if (t == nullptr)
   {
      out.error = "unknown type " + type;
      return out;
   }
   Graph g;
   Params p = F({ { "rateBeats", 0.5 }, { "gatePercent", 70.0 } });
   p["steps"] = { 'i', "4" };
   p["rateMode"] = { 'i', "0" };
   for (int k = 0; k < 4; k++)
   {
      p["note" + std::to_string(k)] = { 'i', std::to_string(k % 2 == 0 ? 48 : 55) };
      p["en" + std::to_string(k)] = { 'b', "1" };
      p["vel" + std::to_string(k)] = { 'f', "0.9" };
   }
   const int sq = g.Add("Note Sequencer", 0, p);
   const std::string cat = t->category;
   if (cat == "Synths")
   {
      out.tap = g.Add(type, 0);
      g.Connect(sq, out.tap, true);
   }
   else if (cat == "Notes")
   {
      const int nf = g.Add(type, 0, NoteFx(type));
      g.Connect(sq, nf, true);
      out.tap = g.Add("Analog", 0);
      g.Connect(nf, out.tap, true);
   }
   else
   {
      const int sy = g.Add("Analog", 0);
      g.Connect(sq, sy, true);
      out.tap = g.Add(type, 0);
      g.Connect(sy, out.tap, false);
   }
   out.bpm = 120.0f;
   g.lines.insert(g.lines.begin() + 2, "transport 120 4 4 0 0");
   out.patch = g.Text();
   return out;
}

float CompatParityError()
{
   float worst = 0.0f;
   for (int k = 0; k < (int)(sizeof(compat::kParityP) / sizeof(compat::kParityP[0])); k++)
   {
      const float* in = compat::kParityIn[k];
      static const char* role[3] = { "kick", "snare", "hat" };
      const CompatSound a = CompatLane((int)in[0], in[1], in[2], 0.0), b = CompatLane((int)in[3], in[4], in[5], 0.0);
      const double p = CompatScore(role[(int)in[0]], a, role[(int)in[3]], b, false);
      worst = std::max(worst, (float)std::abs(p - compat::kParityP[k]));
   }
   return worst;
}

std::string UpstreamOf(const std::string& patch, int tap, int& newTap)
{
   std::map<int, std::string> blocks; // node -> its "node ... end" lines
   std::vector<std::array<int, 3>> wires; // dst, slot, src
   std::vector<std::string> wireLines;
   std::istringstream in(patch);
   std::string line;
   int cur = -1;
   while (std::getline(in, line))
   {
      if (cur >= 0)
      {
         blocks[cur] += line + "\n";
         if (line == "end")
            cur = -1;
      }
      else if (line.rfind("node ", 0) == 0)
      {
         cur = atoi(line.c_str() + 5);
         blocks[cur] = line + "\n";
      }
      else if (line.rfind("aud ", 0) == 0 || line.rfind("note ", 0) == 0)
      {
         int d = 0, sl = 0, sr = 0;
         if (sscanf(line.c_str() + line.find(' ') + 1, "%d %d %d", &d, &sl, &sr) == 3)
         {
            wires.push_back({ d, sl, sr });
            wireLines.push_back(line.substr(0, line.find(' ')));
         }
      }
   }
   // A compressor keyed from the drums (sidechain ducking) would drag the whole kit in through its key, so it is
   // spliced out: whatever reads it reads its main input instead.
   std::map<int, int> mainIn; // ducker -> its main input
   for (const auto& [k, b] : blocks)
      if (b.find(" sidechainExternal ") != std::string::npos)
      {
         int slot = INT_MAX;
         for (const auto& w : wires)
            if (w[0] == k && wireLines[&w - wires.data()] == "aud" && w[1] < slot)
            {
               slot = w[1];
               mainIn[k] = w[2];
            }
      }
   auto through = [&](int n)
   {
      for (int hops = 0; mainIn.count(n) && hops < 64; hops++)
         n = mainIn[n];
      return n;
   };
   tap = through(tap);
   std::set<int> keep = { tap };
   for (bool grew = true; grew;)
   {
      grew = false;
      for (const auto& w : wires)
         if (keep.count(w[0]) && !mainIn.count(w[2]) && keep.insert(w[2]).second)
            grew = true;
         else if (keep.count(w[0]) && mainIn.count(w[2]) && keep.insert(through(w[2])).second)
            grew = true;
   }
   for (auto& w : wires)
      w[2] = through(w[2]);
   std::map<int, int> to;
   for (int k : keep)
      to[k] = (int)to.size() + 1;
   std::string out;
   for (int k : keep)
   {
      const std::string& b = blocks[k];
      const size_t sp = b.find(' ', 5);
      out += "node " + std::to_string(to[k]) + b.substr(sp);
   }
   for (size_t i = 0; i < wires.size(); i++)
      if (keep.count(wires[i][0]) && keep.count(wires[i][2]))
         out += wireLines[i] + " " + std::to_string(to[wires[i][0]]) + " " + std::to_string(wires[i][1]) + " " +
                std::to_string(to[wires[i][2]]) + "\n";
   newTap = to[tap];
   return out;
}
}
