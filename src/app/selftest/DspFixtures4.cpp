// DSP self-test fixtures, part 4: the effect wrapper's dry/wet contract and
// the Limiter's ceiling. Same rig as DelayTest (AppShared.h): a real
// AudioEffectNode -> AudioEffectRuntime -> kernel pipeline, one sample per
// block, so what is measured is what a patch hears.
#include "app/AppShared.h"
#include "audio/NoteEventQueue.h"
#include "audio/dsp/EquationDsp.h"
#include "audio/dsp/PeakLimiter.h"
#include "audio/dsp/SpatialMaster.h"
#include "nodes/Text3DNode.h"
#include <algorithm>
#include <climits>
#include <limits>

// Mixer console fixture sizes. File scope, not static constexpr in the test block: MSVC 19.4x
// crashes (C1001) when lambdas in that block use block-scope static constexpr arrays bounds.
namespace
{
constexpr int kMixFxBlock = 64;
constexpr int kMixFxBlocks = 40;
constexpr int kMixFxN = kMixFxBlock * kMixFxBlocks;
}

namespace app
{
namespace
{
   const EffectDef* FindEffectDef(const char* name)
   {
      for (const EffectDef& d : GetEffectDefs())
         if (d.name == name)
            return &d;
      return nullptr;
   }

   std::unique_ptr<AudioEffectNode> MakeEffect(const EffectDef& def, float mix, double sampleRate)
   {
      auto node = std::make_unique<AudioEffectNode>(def);
      node->mix = mix;
      node->GetAudioNode()->PrepareToPlay(sampleRate, 512);
      node->CookIfNeeded(1);
      return node;
   }

   // Deterministic white noise in [-1, 1].
   struct Lcg
   {
      uint32_t s = 12345u;
      float Next()
      {
         s = s * 1664525u + 1013904223u;
         return (float)((s >> 8) & 0xFFFFFF) / (float)0x7FFFFF - 1.0f;
      }
   };

   // Reference true peak: 16x band-limited interpolation with a long
   // (64-tap-per-side) Blackman-windowed sinc - much finer than the
   // limiter's own 4x detector, so it measures the detector rather than
   // agreeing with it.
   float ReferenceTruePeak(const std::vector<float>& x, size_t from)
   {
      constexpr int kUp = 16;
      constexpr int kHalf = 64;
      float peak = 0.0f;
      for (size_t k = from + kHalf; k + kHalf + 1 < x.size(); k++)
      {
         peak = std::max(peak, std::fabs(x[k]));
         for (int p = 1; p < kUp; p++)
         {
            const double frac = (double)p / kUp;
            double acc = 0.0;
            for (int j = -kHalf + 1; j <= kHalf; j++)
            {
               const double d = (double)j - frac;
               const double sinc = std::sin(M_PI * d) / (M_PI * d);
               const double r = (d + kHalf) / (2.0 * kHalf);
               const double win = 0.42 - 0.5 * std::cos(2.0 * M_PI * r) + 0.08 * std::cos(4.0 * M_PI * r);
               acc += x[k + j] * sinc * win;
            }
            peak = std::max(peak, (float)std::fabs(acc));
         }
      }
      return peak;
   }

   float Db(float lin) { return 20.0f * std::log10(std::max(lin, 1.0e-12f)); }
}

bool RunEffectMixAndLimiterFixture()
{
   bool all = true;
   const double sampleRate = 44100.0; // AudioEffectNode::CookIfNeeded's no-device fallback rate

   // 1) Dry path is latency-aligned. At mix 0 the output is the dry signal
   //    alone; the wrapper reports the kernel's latency to PDC, so that dry
   //    signal must come out exactly LatencySamples() late - otherwise any
   //    mix below 100% sums an early dry copy with the late wet one (a comb
   //    for the Limiter, a ~46 ms slapback for the 2048-point spectral
   //    effects). Checked for every effect that reports latency.
   {
      int checked = 0;
      bool ok = true;
      for (const EffectDef& def : GetEffectDefs())
      {
         if (def.forceFullyWet)
            continue;
         auto node = MakeEffect(def, 0.0f, sampleRate);
         const int latency = node->GetAudioNode()->LatencySamples();
         if (latency <= 0)
            continue;
         // Let the mix smoother settle on 0 before the impulse.
         const int warm = (int)(0.1 * sampleRate);
         const int tail = latency + 2048;
         std::vector<std::vector<float>> out;
         DelayTest::RunSamples(*node, warm + tail, 1, [warm](int i, int) { return i == warm ? 0.5f : 0.0f; }, &out);
         // A dry path that is a plain delay returns the impulse whole, at
         // `latency`. One that goes through the kernel's own filters with
         // the processing taken out (IEffectKernel::ProcessDry: Drive and
         // Wavetable Shaper's minimum-phase oversampler) smears it, so the
         // check is the one both designs owe PDC: unity gain at DC, and a
         // DC group delay sum(n h[n]) / sum(h[n]) equal to the reported
         // latency (exactly `latency` for a plain delay).
         double gain = 0.0, moment = 0.0;
         for (size_t i = (size_t)warm; i < out[0].size(); i++)
         {
            const double h = out[0][i] / 0.5;
            gain += h;
            moment += h * (double)((int)i - warm);
         }
         const double delay = std::fabs(gain) > 1.0e-9 ? moment / gain : -1.0;
         const bool thisOk = std::fabs(gain - 1.0) < 1.0e-3 && std::fabs(delay - (double)latency) < 0.5;
         if (!thisOk)
            printf("DSPTEST   %s: latency %d, dry DC gain %.5f, DC group delay %.3f samples\n", def.name.c_str(),
                   latency, gain, delay);
         ok &= thisOk;
         checked++;
      }
      ok &= checked > 0;
      printf("DSPTEST effect dry path delayed by reported latency: %d latent effects checked  %s\n", checked,
             ok ? "OK" : "FAIL");
      all &= ok;
   }

   // 1b) A NaN or inf block does not stick. Recursive kernels (filters,
   //     delay lines, reverb tails, oversamplers) kept the first non-finite
   //     input forever, so one bad block silenced the chain until reload
   //     (B-K-023). After 2048 frames of NaN then inf, a clean sine must come
   //     out finite for every effect.
   {
      int stuck = 0, checked = 0;
      for (const EffectDef& def : GetEffectDefs())
      {
         auto node = MakeEffect(def, 1.0f, sampleRate);
         const int burst = 2048, total = (int)(1.5 * sampleRate);
         std::vector<std::vector<float>> out;
         DelayTest::RunSamples(*node, total, 2,
                               [&](int i, int) {
                                  if (i < burst)
                                     return std::numeric_limits<float>::quiet_NaN();
                                  if (i < 2 * burst)
                                     return std::numeric_limits<float>::infinity();
                                  return 0.25f * std::sin(2.0f * (float)M_PI * 440.0f * (float)i / (float)sampleRate);
                               },
                               &out);
         long long bad = 0;
         for (const auto& ch : out)
            for (size_t i = (size_t)(0.5 * sampleRate); i < ch.size(); i++)
               bad += !std::isfinite(ch[i]);
         if (bad > 0)
         {
            printf("DSPTEST   %s: %lld non-finite samples a second after the burst\n", def.name.c_str(), bad);
            stuck++;
         }
         checked++;
      }
      const bool ok = stuck == 0 && checked > 0;
      printf("DSPTEST effect recovers from a NaN/inf block: %d effects checked, %d stuck  %s\n", checked, stuck,
             ok ? "OK" : "FAIL");
      all &= ok;
   }

   // 1c) A patch value past int range is dropped like NaN. Enums and counts
   //     are floats read back with (int)v, which was undefined for 1e30
   //     (B-K-026: 20+ effect bodies, kernels and shader uniforms). Every
   //     param keeps its default, an ordinary value still loads, and an int
   //     past range saturates instead of overflowing atoi.
   {
      int changed = 0, checked = 0;
      for (const EffectDef& def : GetEffectDefs())
      {
         auto node = MakeEffect(def, 1.0f, sampleRate);
         std::vector<std::pair<std::string, std::string>> before, after;
         Patch::SaveParams(node.get(), before);
         for (const char* big : { "1e30", "-1e30", "3e9", "-2147483648" })
         {
            auto hostile = before;
            for (auto& kv : hostile)
               if (kv.first.rfind("f ", 0) == 0)
                  kv.second = big;
            Patch::LoadParams(node.get(), hostile);
            Patch::SaveParams(node.get(), after);
            changed += after != before;
            checked++;
         }
      }
      auto eq = MakeEffect(*FindEffectDef("EQ"), 1.0f, sampleRate);
      Patch::LoadParams(eq.get(), { { "f mix", "0.25" } });
      const bool plainOk = std::fabs(eq->mix - 0.25f) < 1e-6f;
      MolderNode molder;
      Patch::LoadParams(&molder, { { "i seed", "99999999999" } });
      const bool intOk = molder.Seed() == (uint32_t)INT_MAX;
      const bool ok = changed == 0 && checked > 0 && plainOk && intOk;
      printf("DSPTEST patch values past int range are dropped: %d loads, %d changed a param, plain=%d int=%d  %s\n",
             checked, changed, plainOk, intOk, ok ? "OK" : "FAIL");
      all &= ok;
   }

   // 1d) A patch value in float range but past the def's range is clamped to
   //     it. 1e9 passes 1c; the knobs bind only the UI, and Stereo scaled its
   //     side signal by a width of 1e9 (B-K-031). Every param stores inside
   //     its range and a sine comes out finite; Stereo stays near unity.
   {
      int outOfRange = 0, nonFinite = 0, checked = 0;
      for (const EffectDef& def : GetEffectDefs())
      {
         for (const char* big : { "1e9", "-1e9" })
         {
            auto node = MakeEffect(def, 1.0f, sampleRate);
            std::vector<std::pair<std::string, std::string>> hostile;
            Patch::SaveParams(node.get(), hostile);
            for (auto& kv : hostile)
               if (kv.first.rfind("f ", 0) == 0)
                  kv.second = big;
            Patch::LoadParams(node.get(), hostile);
            bool inRange = node->mix >= 0.0f && node->mix <= 1.0f;
            for (size_t i = 0; i < def.params.size(); i++)
               inRange &= node->Param(i) >= def.params[i].minVal && node->Param(i) <= def.params[i].maxVal;
            node->CookIfNeeded(2);
            std::vector<std::vector<float>> out;
            DelayTest::RunSamples(*node, (int)(0.25 * sampleRate), 2,
                                  [&](int i, int) { return 0.25f * std::sin(2.0f * (float)M_PI * 440.0f * (float)i / (float)sampleRate); },
                                  &out);
            long long bad = 0;
            for (const auto& ch : out)
               for (float s : ch)
                  bad += !std::isfinite(s);
            if (!inRange || bad > 0)
               printf("DSPTEST   %s at %s: %s, %lld non-finite samples\n", def.name.c_str(), big,
                      inRange ? "in range" : "OUT OF RANGE", bad);
            outOfRange += !inRange;
            nonFinite += bad > 0;
            checked++;
         }
      }
      auto stereo = MakeEffect(*FindEffectDef("Stereo"), 1.0f, sampleRate);
      Patch::LoadParams(stereo.get(), { { "f width", "1e9" } });
      stereo->CookIfNeeded(2);
      std::vector<std::vector<float>> out;
      DelayTest::RunSamples(*stereo, (int)(0.25 * sampleRate), 2,
                            [&](int i, int ch) { return (ch == 0 ? 0.25f : -0.25f) * std::sin(2.0f * (float)M_PI * 440.0f * (float)i / (float)sampleRate); },
                            &out);
      float stereoPeak = 0.0f;
      for (const auto& ch : out)
         for (float s : ch)
            stereoPeak = std::max(stereoPeak, std::fabs(s));
      const bool ok = outOfRange == 0 && nonFinite == 0 && checked > 0 && stereoPeak < 1.0f;
      printf("DSPTEST patch values past a param's range are clamped: %d loads, %d out of range, %d non-finite, "
             "Stereo width 1e9 peak %.3g  %s\n",
             checked, outOfRange, nonFinite, stereoPeak, ok ? "OK" : "FAIL");
      all &= ok;
   }

   // 1e) The same for image filters. Shaders take the def's range on trust:
   //     dither loops uMode + 1 times, and uMode 1e9 hung the GPU (B-K-035).
   //     Every filter param but colours stores inside its range at ±1e9.
   //     Load only, no GL: the uniforms are the stored values.
   {
      int outOfRange = 0, checked = 0;
      for (const FilterDef& def : GetFilterDefs())
      {
         for (const char* big : { "1e9", "-1e9" })
         {
            FilterNode node(def);
            std::vector<std::pair<std::string, std::string>> hostile;
            Patch::SaveParams(&node, hostile);
            for (auto& kv : hostile)
               if (kv.first.rfind("f ", 0) == 0)
                  kv.second = big;
            Patch::LoadParams(&node, hostile);
            for (size_t i = 0; i < def.params.size(); i++)
            {
               const FilterParamDef& p = def.params[i];
               if (p.type == FilterParamDef::Type::Color || !(p.minVal < p.maxVal))
                  continue;
               const float v = node.GetParamValue(i);
               if (v < p.minVal || v > p.maxVal)
               {
                  printf("DSPTEST   %s.%s at %s: %g OUT OF RANGE\n", def.name.c_str(), p.uniformName.c_str(), big, v);
                  outOfRange++;
               }
            }
            checked++;
         }
      }
      const bool ok = outOfRange == 0 && checked > 0;
      printf("DSPTEST filter params past the def's range are clamped: %d loads, %d out of range  %s\n",
             checked, outOfRange, ok ? "OK" : "FAIL");
      all &= ok;
   }

   // 1f) Sample players: volume 1e9 from a patch played ~5e8 loud, and pitch or
   //     speed 1e9 overflowed a float-to-int read position (B-K-036, found by
   //     INFINITE_PARAMFUZZ). Each listed key stores inside its knob range.
   {
      struct Spec { const char* key; float lo, hi; };
      struct Player { const char* name; std::function<INode*()> make; std::vector<Spec> specs; };
      std::vector<std::string> drumKeys;
      for (int lane = 0; lane < DrumSequencerNode::kNumLanes; lane++)
         for (int step = 0; step < DrumSequencerNode::kMaxSteps; step++)
            drumKeys.push_back("lane" + std::to_string(lane) + "_step" + std::to_string(step));
      std::vector<Spec> drum = { { "volume", 0.0f, 1.0f } };
      for (const std::string& k : drumKeys)
         drum.push_back({ k.c_str(), 0.0f, 1.0f }); // step velocity, as the grid sets it
      const std::vector<Player> players = {
         { "Audio File", [] { return (INode*)new AudioFileNode(); },
           { { "volume", 0.0f, 1.0f }, { "gain", 0.1f, 16.0f }, { "pitch", -24.0f, 24.0f } } },
         { "Slicer", [] { return (INode*)new SlicerNode(); },
           { { "pitch", -24.0f, 24.0f }, { "finetune", -100.0f, 100.0f }, { "speed", 0.25f, 4.0f }, { "volume", 0.0f, 1.0f } } },
         { "PaulStretch", [] { return (INode*)new PaulStretchNode(); },
           { { "volume", 0.0f, 2.0f }, { "pitch_shift", -24.0f, 24.0f }, { "fine_tune", -100.0f, 100.0f },
             { "freq_shift", -1000.0f, 1000.0f } } },
         { "Molder", [] { return (INode*)new MolderNode(); },
           { { "level", 0.0f, 2.0f }, { "start", 0.0f, 1.0f }, { "end", 0.0f, 1.0f }, { "pitch", -24.0f, 24.0f } } },
         { "Granular", [] { return (INode*)new GranularNode(); },
           { { "volume", 0.0f, 2.0f }, { "pitchShift", -24.0f, 24.0f }, { "fineTune", -100.0f, 100.0f },
             { "start", 0.0f, 1.0f }, { "end", 0.0f, 1.0f } } },
         { "Sampler", [] { return (INode*)new SamplerNode(); },
           { { "pitch", -24.0f, 24.0f }, { "finetune", -50.0f, 50.0f }, { "speed", -2.0f, 2.0f }, { "volume", 0.0f, 1.0f },
             { "start", 0.0f, 1.0f }, { "end", 0.0f, 1.0f }, { "position", 0.0f, 1.0f } } }, // B-K-039
         // B-K-039: ballSize 1e9 reached ImGui's circle segment count as a float-to-int overflow
         { "Bouncing Balls", [] { return (INode*)new BouncingBallsNode(); }, { { "ballSize", 0.01f, 0.3f } } },
         { "Drum Sequencer", [] { return (INode*)new DrumSequencerNode(); }, drum },
      };
      int outOfRange = 0, checked = 0;
      for (const Player& pl : players)
      {
         for (const char* big : { "1e9", "-1e9" })
         {
            std::unique_ptr<INode> node(pl.make());
            std::vector<std::pair<std::string, std::string>> hostile;
            Patch::SaveParams(node.get(), hostile);
            for (auto& kv : hostile)
               if (kv.first.rfind("f ", 0) == 0)
                  kv.second = big;
            Patch::LoadParams(node.get(), hostile);
            std::vector<std::pair<std::string, std::string>> after;
            Patch::SaveParams(node.get(), after);
            for (const Spec& sp : pl.specs)
            {
               const std::string key = std::string("f ") + sp.key;
               bool found = false;
               for (const auto& kv : after)
               {
                  if (kv.first != key)
                     continue;
                  found = true;
                  const float v = std::strtof(kv.second.c_str(), nullptr);
                  if (!(v >= sp.lo && v <= sp.hi))
                  {
                     printf("DSPTEST   %s.%s at %s: %g OUT OF RANGE\n", pl.name, sp.key, big, v);
                     outOfRange++;
                  }
               }
               if (!found)
               {
                  printf("DSPTEST   %s.%s: no such key\n", pl.name, sp.key);
                  outOfRange++;
               }
               checked++;
            }
         }
      }
      const bool ok = outOfRange == 0 && checked > 0;
      printf("DSPTEST sample player params past the knob range are clamped: %d values, %d out of range  %s\n",
             checked, outOfRange, ok ? "OK" : "FAIL");
      all &= ok;
   }

   const EffectDef* limiterDef = FindEffectDef("Limiter");
   if (limiterDef == nullptr)
   {
      printf("DSPTEST limiter: no Limiter EffectDef registered  FAIL\n");
      return false;
   }

   auto makeLimiter = [&](float thresholdDb, float mix) {
      auto node = std::make_unique<AudioEffectNode>(*limiterDef);
      node->mix = mix;
      *node->ParamPtr("threshold") = thresholdDb;
      *node->ParamPtr("release") = 50.0f;
      *node->ParamPtr("inGain") = 0.0f;
      *node->ParamPtr("outGain") = 0.0f;
      node->GetAudioNode()->PrepareToPlay(sampleRate, 512);
      node->CookIfNeeded(1);
      // Settle the mailbox smoothers on the pushed values before measuring.
      DelayTest::RunSamples(*node, (int)(0.2 * sampleRate), 1, [](int, int) { return 0.0f; }, nullptr);
      return node;
   };

   const float thresholdDb = -6.0f;
   const float ceiling = std::pow(10.0f, thresholdDb / 20.0f);

   // 2) Sample-peak ceiling holds on the signals that broke the old one-pole
   //    attack: a sudden +12 dB tone burst, hot noise, and isolated spikes.
   {
      struct Case
      {
         const char* label;
         std::function<float(int)> fn;
      };
      const int n = (int)(0.5 * sampleRate);
      Lcg noise;
      std::vector<float> noiseBuf((size_t)n);
      for (float& v : noiseBuf)
         v = noise.Next() * 2.0f; // ~ +12 dB over the -6 dB ceiling at its peaks
      const Case cases[] = {
         { "tone burst", [&](int i) {
              const float a = (i > n / 4 && i < n / 2) ? 2.0f : 0.1f;
              return a * std::sin(2.0f * (float)M_PI * 220.0f * (float)i / (float)sampleRate);
           } },
         { "hot noise", [&](int i) { return noiseBuf[(size_t)i]; } },
         { "spikes", [&](int i) { return (i % 2000) == 1000 ? 4.0f : 0.0f; } },
      };
      bool ok = true;
      for (const Case& c : cases)
      {
         auto node = makeLimiter(thresholdDb, 1.0f);
         std::vector<std::vector<float>> out;
         DelayTest::RunSamples(*node, n, 1, [&](int i, int) { return c.fn(i); }, &out);
         float peak = 0.0f;
         for (float v : out[0])
            peak = std::max(peak, std::fabs(v));
         const bool thisOk = peak <= ceiling * (1.0f + 1.0e-5f);
         printf("DSPTEST limiter sample-peak ceiling (%s): peak %+.3f dB vs ceiling %+.1f dB  %s\n", c.label,
                Db(peak), thresholdDb, thisOk ? "OK" : "FAIL");
         ok &= thisOk;
      }
      all &= ok;
   }

   // 3) True peak. A tone at fs/4 sampled 45 degrees off its crest has every
   //    sample at 0.707 of its real peak: sample peaks sit under the ceiling
   //    while the reconstructed wave goes +3 dB over it. The limiter must
   //    catch the inter-sample peak.
   {
      auto node = makeLimiter(thresholdDb, 1.0f);
      const int n = (int)(0.25 * sampleRate);
      const float amp = ceiling * 0.98f / 0.70710678f; // sample peaks 0.98 x ceiling
      std::vector<std::vector<float>> out;
      DelayTest::RunSamples(
         *node, n, 1,
         [amp](int i, int) { return amp * std::sin(0.5f * (float)M_PI * (float)i + 0.25f * (float)M_PI); }, &out);
      const float tp = ReferenceTruePeak(out[0], (size_t)(0.1 * sampleRate));
      const bool ok = Db(tp) <= thresholdDb + 0.1f;
      printf("DSPTEST limiter true-peak ceiling (fs/4 tone, +2.8 dB inter-sample): true peak %+.2f dB vs ceiling "
             "%+.1f dB  %s\n",
             Db(tp), thresholdDb, ok ? "OK" : "FAIL");
      all &= ok;
   }

   // 4) Below the ceiling the limiter is a pure delay of exactly
   //    LatencySamples() - no gain change, no smearing.
   {
      auto node = makeLimiter(thresholdDb, 1.0f);
      const int latency = node->GetAudioNode()->LatencySamples();
      const int n = 4096;
      auto sig = [](int i) { return 0.25f * std::sin(2.0f * (float)M_PI * 997.0f * (float)i / 44100.0f); };
      std::vector<std::vector<float>> out;
      DelayTest::RunSamples(*node, n, 1, [&](int i, int) { return sig(i); }, &out);
      float maxErr = 0.0f;
      for (int i = latency; i < n; i++)
         maxErr = std::max(maxErr, std::fabs(out[0][(size_t)i] - sig(i - latency)));
      const bool ok = latency > 0 && maxErr < 1.0e-5f;
      printf("DSPTEST limiter transparent below ceiling: latency %d, max |out - delayed in| %.2e  %s\n", latency,
             maxErr, ok ? "OK" : "FAIL");
      all &= ok;
   }

   // 5) Mix law. The Limiter's wet signal below the ceiling is the dry signal
   //    itself, so at mix 0.5 the two must sum back to unity - an
   //    equal-power law (cos + sin = 1.414) makes a half-mixed limiter +3 dB
   //    louder than either end of the knob.
   {
      auto node = makeLimiter(thresholdDb, 0.5f);
      const int latency = node->GetAudioNode()->LatencySamples();
      const int n = 4096;
      auto sig = [](int i) { return 0.25f * std::sin(2.0f * (float)M_PI * 997.0f * (float)i / 44100.0f); };
      std::vector<std::vector<float>> out;
      DelayTest::RunSamples(*node, n, 1, [&](int i, int) { return sig(i); }, &out);
      double num = 0.0, den = 0.0;
      for (int i = latency + 1024; i < n; i++)
      {
         num += (double)out[0][(size_t)i] * out[0][(size_t)i];
         den += (double)sig(i - latency) * sig(i - latency);
      }
      const float gainDb = 10.0f * (float)std::log10(num / std::max(den, 1.0e-30));
      const bool ok = std::fabs(gainDb) < 0.05f;
      printf("DSPTEST limiter mix 0.5 below ceiling: level %+.2f dB (want 0.00)  %s\n", gainDb, ok ? "OK" : "FAIL");
      all &= ok;
   }

   // 5b) Non-finite input: NaN and +/-Inf are sanitized so that output and state stay finite.
   {
      PeakLimiter lim;
      lim.Prepare(sampleRate, 1.5f);
      lim.Reset();
      const float releaseCoeff = std::exp(-1.0f / (0.05f * (float)sampleRate));
      float frame[2] = { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() };
      lim.ProcessFrame(frame, 2, 0.5f, releaseCoeff);
      bool peakLimiterOk = true;
      for (int i = 0; i < lim.Latency() + 10; ++i)
      {
         float f[2] = { 0.1f, -0.1f };
         lim.ProcessFrame(f, 2, 0.5f, releaseCoeff);
         if (!std::isfinite(f[0]) || !std::isfinite(f[1]))
            peakLimiterOk = false;
      }

      SpatialMaster::Limiter smLim;
      smLim.Prepare(sampleRate);
      smLim.Reset();
      float l = std::numeric_limits<float>::quiet_NaN();
      float r = std::numeric_limits<float>::infinity();
      smLim.Process(l, r, true);
      bool smLimOk = true;
      for (int i = 0; i < 70; ++i)
      {
         float sl = 0.1f, sr = -0.1f;
         smLim.Process(sl, sr, true);
         if (!std::isfinite(sl) || !std::isfinite(sr))
            smLimOk = false;
      }
      const bool ok = peakLimiterOk && smLimOk;
      printf("DSPTEST limiter non-finite input safety (NaN/Inf): PeakLimiter=%s SpatialMaster=%s  %s\n",
             peakLimiterOk ? "OK" : "FAIL", smLimOk ? "OK" : "FAIL", ok ? "OK" : "FAIL");
      all &= ok;
   }

   // 6) Drive keeps the bass. Its always-on DC blocker was a fixed
   //    R = 0.995 one-pole, a 35 Hz high-pass at 44.1 kHz (76 Hz at
   //    96 kHz); it is now 8 Hz at every rate. At 0 dB drive and a small
   //    level the curve is nearly linear, so a 40 Hz tone must come out
   //    within 0.3 dB of a 1 kHz one - at 44.1 and 96 kHz.
   {
      const EffectDef* driveDef = FindEffectDef("Drive");
      bool ok = driveDef != nullptr;
      for (double rate : { 44100.0, 96000.0 })
      {
         if (!ok)
            break;
         auto levelAt = [&](double hz) {
            auto node = std::make_unique<AudioEffectNode>(*driveDef);
            node->mix = 1.0f;
            *node->ParamPtr("drive") = 0.0f;
            node->GetAudioNode()->PrepareToPlay(rate, 512);
            node->CookIfNeeded(1);
            const int n = (int)(1.5 * rate);
            std::vector<std::vector<float>> out;
            DelayTest::RunSamples(
               *node, n, 1,
               [hz, rate](int i, int) { return 0.05f * (float)std::sin(2.0 * M_PI * hz * (double)i / rate); }, &out);
            double sum = 0.0;
            const int from = n / 2;
            for (int i = from; i < n; i++)
               sum += (double)out[0][(size_t)i] * out[0][(size_t)i];
            return 10.0 * std::log10(sum / (double)(n - from));
         };
         const double diff = levelAt(40.0) - levelAt(1000.0);
         const bool thisOk = std::fabs(diff) < 0.3;
         printf("DSPTEST drive bass response @ %.0f Hz: 40 Hz vs 1 kHz %+.2f dB (want ~0)  %s\n", rate, diff,
                thisOk ? "OK" : "FAIL");
         ok &= thisOk;
      }
      all &= ok;
   }

   // 7) Bitcrush's `bits` is the bit depth it says: an N-bit converter has
   //    2^N levels. (It used to deliver 2^(N+1) - 1 - a bit more than shown.)
   //    And TPDF dither does what dither is for: a quiet tone through an
   //    8-bit crush has its quantisation distortion (harmonics) replaced by
   //    a noise floor.
   {
      const EffectDef* bcDef = FindEffectDef("Bitcrush");
      bool ok = bcDef != nullptr;
      auto makeCrush = [&](float bits, float dither) {
         auto node = std::make_unique<AudioEffectNode>(*bcDef);
         node->mix = 1.0f;
         *node->ParamPtr("rate") = 44100.0f; // no hold at the fixture's rate: quantiser only
         *node->ParamPtr("bits") = bits;
         *node->ParamPtr("dither") = dither;
         node->GetAudioNode()->PrepareToPlay(sampleRate, 512);
         node->CookIfNeeded(1);
         DelayTest::RunSamples(*node, 4410, 1, [](int, int) { return 0.0f; }, nullptr);
         return node;
      };
      if (ok)
      {
         for (float bits : { 1.0f, 4.0f, 8.0f })
         {
            auto node = makeCrush(bits, 0.0f);
            static constexpr int n = 1 << 16;
            std::vector<std::vector<float>> out;
            DelayTest::RunSamples(*node, n, 1, [](int i, int) { return -1.0f + 2.0f * (float)i / (float)n; }, &out);
            // Undo the output DC blocker to count the quantiser's own levels.
            DspMath::DcBlocker dc;
            dc.SetSampleRate(sampleRate);
            std::vector<float> v(out[0].size());
            double x = 0.0, prevY = 0.0;
            for (size_t i = 0; i < v.size(); i++)
            {
               x += (double)out[0][i] - (double)dc.r * prevY;
               prevY = out[0][i];
               v[i] = (float)x;
            }
            std::sort(v.begin(), v.end());
            const float apart = 0.5f / (float)(1 << (int)bits); // a quarter of a step
            const int levels = (int)(std::unique(v.begin(), v.end(), [apart](float a, float b) { return std::fabs(a - b) < apart; }) -
                                     v.begin());
            const int want = 1 << (int)bits;
            const bool thisOk = levels == want;
            printf("DSPTEST bitcrush %.0f bits: %d output levels on a full-scale ramp (want %d)  %s\n", bits, levels,
                   want, thisOk ? "OK" : "FAIL");
            ok &= thisOk;
         }

         // And no DC left on a full-scale tone at the depths that had it.
         for (float bits : { 1.0f, 2.0f })
         {
            auto node = makeCrush(bits, 0.0f);
            const int n = (int)sampleRate;
            std::vector<std::vector<float>> out;
            DelayTest::RunSamples(*node, n, 1,
                                  [&](int i, int) { return (float)std::sin(2.0 * M_PI * 100.0 * i / sampleRate); }, &out);
            double dcSum = 0.0;
            for (int i = n / 2; i < n; i++)
               dcSum += out[0][i];
            const double dcLevel = dcSum / (double)(n - n / 2);
            const bool thisOk = std::fabs(dcLevel) < 0.01;
            printf("DSPTEST bitcrush %.0f bits: DC %+.4f on a full-scale sine (want ~0)  %s\n", bits, dcLevel,
                   thisOk ? "OK" : "FAIL");
            ok &= thisOk;
         }

         // A 3-LSB, 1 kHz tone at 8 bits. Harmonics 2..10 re the fundamental,
         // by quadrature correlation over a whole number of cycles.
         auto harmonicsDb = [&](float dither) {
            auto node = makeCrush(8.0f, dither);
            const double f = 1000.0;
            const int n = 44100; // 1000 whole cycles
            const float amp = 3.0f * (2.0f / 256.0f);
            std::vector<std::vector<float>> out;
            DelayTest::RunSamples(
               *node, n, 1, [&](int i, int) { return amp * (float)std::sin(2.0 * M_PI * f * i / sampleRate); }, &out);
            auto power = [&](int h) {
               double c = 0.0, s = 0.0;
               for (int i = 0; i < n; i++)
               {
                  const double w = 2.0 * M_PI * f * h * i / sampleRate;
                  c += out[0][(size_t)i] * std::cos(w);
                  s += out[0][(size_t)i] * std::sin(w);
               }
               return c * c + s * s;
            };
            double harm = 0.0;
            for (int h = 2; h <= 10; h++)
               harm += power(h);
            return 10.0 * std::log10(std::max(harm, 1e-30) / power(1));
         };
         // Dithered, what is left in the nine harmonic bins is the dither's
         // own noise: TPDF + rounding is 0.25 LSB^2 against the tone's
         // 4.5 LSB^2, spread over 22 kHz, i.e. about -46 dB in nine 1 Hz
         // bins. So "at the noise floor" is the bar, not zero.
         const double plain = harmonicsDb(0.0f), dithered = harmonicsDb(1.0f);
         const bool ditherOk = plain > -30.0 && dithered < -40.0 && dithered < plain - 15.0;
         printf("DSPTEST bitcrush dither: harmonics of a 3-LSB tone %.1f dB undithered, %.1f dB dithered  %s\n", plain,
                dithered, ditherOk ? "OK" : "FAIL");
         ok &= ditherOk;
      }
      all &= ok;
   }

   // 8) Dynamics' `scHpf` takes bass out of the detector only: with it on, a
   //    loud 40 Hz tone barely moves the gain, while the audio path itself is
   //    unchanged (same output for a tone well above the cutoff).
   {
      const EffectDef* dynDef = FindEffectDef("Dynamics");
      bool ok = dynDef != nullptr;
      auto grDb = [&](float scHpf, double hz) {
         auto node = std::make_unique<AudioEffectNode>(*dynDef);
         node->mix = 1.0f;
         *node->ParamPtr("threshold") = -30.0f;
         *node->ParamPtr("ratio") = 8.0f;
         *node->ParamPtr("makeup") = 0.0f;
         *node->ParamPtr("scHpf") = scHpf;
         node->GetAudioNode()->PrepareToPlay(sampleRate, 512);
         node->CookIfNeeded(1);
         const int n = (int)(1.0 * sampleRate);
         std::vector<std::vector<float>> out;
         DelayTest::RunSamples(
            *node, n, 1, [&](int i, int) { return 0.5f * (float)std::sin(2.0 * M_PI * hz * i / sampleRate); }, &out);
         double in2 = 0.0, out2 = 0.0;
         for (int i = n / 2; i < n; i++)
         {
            const double x = 0.5 * std::sin(2.0 * M_PI * hz * i / sampleRate);
            in2 += x * x;
            out2 += (double)out[0][(size_t)i] * out[0][(size_t)i];
         }
         return 10.0 * std::log10(in2 / std::max(out2, 1e-30)); // gain reduction, dB
      };
      if (ok)
      {
         const double bassOff = grDb(0.0f, 40.0), bassOn = grDb(1.0f, 40.0);
         const double midOff = grDb(0.0f, 2000.0), midOn = grDb(1.0f, 2000.0);
         ok = bassOff > 15.0 && bassOn < bassOff - 10.0 && std::fabs(midOn - midOff) < 0.5;
         printf("DSPTEST dynamics sc hpf: 40 Hz reduction %.1f -> %.1f dB, 2 kHz %.1f -> %.1f dB  %s\n", bassOff,
                bassOn, midOff, midOn, ok ? "OK" : "FAIL");
      }
      all &= ok;
   }

   // 9) Stereo coherence of the spectral effects. Real stereo is mostly the
   //    same sources at different pans, so L and R are different mixes of
   //    the same partials (here two note groups panned apart, input L/R
   //    correlation ~0.9). The output must stay about as correlated: a phase
   //    vocoder that accumulates each channel's output phases on its own
   //    lets them random-walk apart, and the result cancels in mono.
   {
      struct Case
      {
         const char* effect;
         std::vector<std::pair<const char*, float>> params;
      };
      const Case cases[] = {
         { "Spectrum Slide", { { "slide", 0.5f } } },
         { "Key-Snap", {} },
         { "Spec Blur", { { "diffusion", 0.0f } } },
         { "Pitch Shifter", { { "pitch", 7.0f }, { "spectral", 1.0f } } },
      };
      bool ok = true;
      for (const Case& c : cases)
      {
         const EffectDef* def = FindEffectDef(c.effect);
         if (def == nullptr)
         {
            ok = false;
            continue;
         }
         auto node = std::make_unique<AudioEffectNode>(*def);
         node->mix = 1.0f;
         for (const auto& [k, v] : c.params)
            if (float* p = node->ParamPtr(k))
               *p = v;
         node->GetAudioNode()->PrepareToPlay(sampleRate, 512);
         node->CookIfNeeded(1);
         const int n = (int)(3.0 * sampleRate);
         Lcg rng;
         std::vector<float> noiseR((size_t)n);
         for (float& v : noiseR)
            v = 0.004f * rng.Next();
         // Group 1 (A3, E4, E6) panned left of centre, group 2 (C#4 + B4)
         // right of centre.
         auto groupA = [&](int i) {
            const double t = (double)i / sampleRate;
            return 0.2 * std::sin(2 * M_PI * 220.0 * t) + 0.12 * std::sin(2 * M_PI * 329.6 * t + 0.4) +
                   0.05 * std::sin(2 * M_PI * 1318.5 * t);
         };
         auto groupB = [&](int i) {
            const double t = (double)i / sampleRate;
            return 0.15 * std::sin(2 * M_PI * 277.2 * t) + 0.1 * std::sin(2 * M_PI * 493.9 * t + 1.1);
         };
         auto music = [&](int i, int ch) {
            return (float)(ch == 0 ? groupA(i) + 0.6 * groupB(i) : 0.6 * groupA(i) + groupB(i));
         };
         // Two-input effects (Spectrum Slide's "to") get a second near-mono
         // signal there - with no cable, Spectrum Slide mirrors A into B and
         // would hide the problem.
         auto other = [&](int i) {
            const double t = (double)i / sampleRate;
            return (float)(0.25 * std::sin(2 * M_PI * 440.0 * t) + 0.1 * std::sin(2 * M_PI * 660.0 * t + 1.0));
         };
         std::vector<std::vector<float>> out(2);
         {
            AudioNode* an = node->GetAudioNode();
            float inA[2], inB[2], o[2];
            float* pa[2] = { &inA[0], &inA[1] };
            float* pb[2] = { &inB[0], &inB[1] };
            float* po[2] = { &o[0], &o[1] };
            AudioBuffer ba, bb, bo;
            ba.channels = pa;
            bb.channels = pb;
            bo.channels = po;
            ba.numChannels = bb.numChannels = bo.numChannels = 2;
            ba.numFrames = bb.numFrames = bo.numFrames = 1;
            const AudioBuffer* inputs[2] = { &ba, &bb };
            const int numInputs = def->hasSidechain ? 2 : 1;
            for (int i = 0; i < n; i++)
            {
               for (int ch = 0; ch < 2; ch++)
               {
                  inA[ch] = music(i, ch) + (ch == 1 ? noiseR[(size_t)i] : 0.0f);
                  inB[ch] = other(i) + (ch == 1 ? 0.5f * noiseR[(size_t)i] : 0.0f);
               }
               an->ProcessBlock(inputs, numInputs, bo);
               out[0].push_back(o[0]);
               out[1].push_back(o[1]);
            }
         }
         auto correlation = [&](auto&& l, auto&& r) {
            double lr = 0.0, ll = 0.0, rr = 0.0;
            for (int i = n / 3; i < n; i++)
            {
               lr += (double)l(i) * r(i);
               ll += (double)l(i) * l(i);
               rr += (double)r(i) * r(i);
            }
            return lr / std::sqrt(std::max(ll * rr, 1e-30));
         };
         const double inCorr = correlation([&](int i) { return music(i, 0); }, [&](int i) { return music(i, 1); });
         const double corr =
            correlation([&](int i) { return out[0][(size_t)i]; }, [&](int i) { return out[1][(size_t)i]; });
         const bool thisOk = corr > inCorr - 0.1;
         printf("DSPTEST %s stereo coherence: input L/R correlation %.3f, output %.3f (want within 0.1)  %s\n",
                c.effect, inCorr, corr, thisOk ? "OK" : "FAIL");
         ok &= thisOk;
      }
      all &= ok;
   }

   // Mixer console strips (mixer-panel plan A2): 32 slots, trim, polarity,
   // solo-safe and pan law, and a default strip still mixes exactly as before.
   // Inputs are a short phrase (two notes, an attack and a decay), not a held tone.
   {
      const double sr = 48000.0;
      auto phrase = [&](int slot, int i, int ch) {
         const double t = (double)i / sr;
         const double f = 110.0 * (1.0 + 0.25 * (slot % 7)) * (i < kMixFxN / 2 ? 1.0 : 1.5);
         const double env = std::min(1.0, t * 200.0) * std::exp(-3.0 * std::fmod(t, (double)kMixFxN / 2.0 / sr));
         return (float)(0.4 * env * std::sin(2.0 * M_PI * f * t + 0.3 * ch + slot));
      };
      // Runs a mixer over the phrase on `used` slots; returns interleaved L/R.
      auto run = [&](MixerNode& m, int used, auto&& input) {
         m.CookIfNeeded(1);
         AudioNode* an = m.GetAudioNode();
         an->PrepareToPlay(sr, kMixFxBlock);
         std::vector<std::vector<float>> in((size_t)used * 2, std::vector<float>(kMixFxBlock));
         std::vector<float*> ptrs((size_t)used * 2);
         std::vector<AudioBuffer> bufs((size_t)used);
         std::vector<const AudioBuffer*> ins((size_t)used);
         for (int s = 0; s < used; s++)
         {
            ptrs[(size_t)s * 2] = in[(size_t)s * 2].data();
            ptrs[(size_t)s * 2 + 1] = in[(size_t)s * 2 + 1].data();
            bufs[(size_t)s].channels = &ptrs[(size_t)s * 2];
            bufs[(size_t)s].numChannels = 2;
            bufs[(size_t)s].numFrames = kMixFxBlock;
            ins[(size_t)s] = &bufs[(size_t)s];
         }
         float l[kMixFxBlock], r[kMixFxBlock];
         float* po[2] = { l, r };
         AudioBuffer bo;
         bo.channels = po;
         bo.numChannels = 2;
         bo.numFrames = kMixFxBlock;
         std::vector<float> out;
         for (int b = 0; b < kMixFxBlocks; b++)
         {
            for (int s = 0; s < used; s++)
               for (int i = 0; i < kMixFxBlock; i++)
                  for (int ch = 0; ch < 2; ch++)
                     in[(size_t)s * 2 + ch][(size_t)i] = input(s, b * kMixFxBlock + i, ch);
            an->ProcessBlock(ins.data(), used, bo);
            for (int i = 0; i < kMixFxBlock; i++)
            {
               out.push_back(l[i]);
               out.push_back(r[i]);
            }
         }
         return out;
      };
      auto maxDiff = [](const std::vector<float>& a, const std::vector<float>& b) {
         double d = 0.0;
         for (size_t i = 0; i < std::min(a.size(), b.size()); i++)
            d = std::max(d, (double)std::fabs(a[i] - b[i]));
         return d;
      };
      bool ok = true;

      // 1. A strip with none of the new controls touched mixes as the old law
      //    did (within float rounding; FMA contraction differs per call site): input * dB gain * equal-power pan scaled to unity at centre.
      {
         MixerNode m;
         m.numChannels = 3;
         const float gains[3] = { 0.0f, -6.0f, 3.5f }, pans[3] = { 0.0f, -0.7f, 0.4f };
         for (int s = 0; s < 3; s++)
         {
            m.gainDb[s] = gains[s];
            m.pan[s] = pans[s];
         }
         const std::vector<float> got = run(m, 3, phrase);
         std::vector<float> want;
         for (int i = 0; i < kMixFxN; i++)
            for (int ch = 0; ch < 2; ch++)
            {
               float sum = 0.0f;
               for (int s = 0; s < 3; s++)
               {
                  float pl, pr;
                  DspMath::EqualPowerPan(pans[s], pl, pr);
                  pl *= (float)M_SQRT2;
                  pr *= (float)M_SQRT2;
                  sum += phrase(s, i, ch) * DspMath::DbToLinear(gains[s]) * (ch == 1 ? pr : pl);
               }
               want.push_back(sum);
            }
         const double d = maxDiff(got, want);
         const bool thisOk = d < 1e-6;
         printf("DSPTEST Mixer default strip mixes as before: max diff %.3g  %s\n", d, thisOk ? "OK" : "FAIL");
         ok &= thisOk;
      }

      // 2. Trim is pre-fader dB on top of the fader: +6 trim with -6 fader = unity.
      {
         MixerNode a, b;
         a.numChannels = b.numChannels = 1;
         a.gainDb[0] = -6.0f;
         a.trimDb[0] = 6.0f;
         const double d = maxDiff(run(a, 1, phrase), run(b, 1, phrase));
         const bool thisOk = d < 1e-6;
         printf("DSPTEST Mixer trim adds to the fader: max diff %.3g  %s\n", d, thisOk ? "OK" : "FAIL");
         ok &= thisOk;
      }

      // 3. Polarity: the same phrase on two strips, one inverted, cancels.
      {
         MixerNode m;
         m.numChannels = 2;
         m.phase[1] = true;
         const std::vector<float> got = run(m, 2, [&](int, int i, int ch) { return phrase(0, i, ch); });
         double peak = 0.0;
         for (float v : got)
            peak = std::max(peak, (double)std::fabs(v));
         const bool thisOk = peak < 1e-6;
         printf("DSPTEST Mixer phase invert cancels an identical strip: peak %.3g  %s\n", peak, thisOk ? "OK" : "FAIL");
         ok &= thisOk;
      }

      // 4. Pan laws: unity at centre under every law; hard right raises the
      //    right side by 0 / 3 / 4.5 / 6 dB and silences the left.
      {
         const float wantDb[4] = { 0.0f, 3.0103f, 4.5154f, 6.0206f };
         for (int law = 0; law < 4; law++)
         {
            MixerNode c, h;
            c.numChannels = h.numChannels = 1;
            c.panLaw = h.panLaw = law;
            h.pan[0] = 1.0f;
            auto dc = [](int, int, int) { return 0.5f; };
            const std::vector<float> oc = run(c, 1, dc), oh = run(h, 1, dc);
            const float centreL = oc[oc.size() - 2] / 0.5f, centreR = oc.back() / 0.5f;
            const float hardL = oh[oh.size() - 2] / 0.5f, hardDb = 20.0f * std::log10(oh.back() / 0.5f);
            const bool thisOk = std::fabs(centreL - 1.0f) < 1e-5f && std::fabs(centreR - 1.0f) < 1e-5f &&
                                std::fabs(hardL) < 1e-6f && std::fabs(hardDb - wantDb[law]) < 0.05f;
            printf("DSPTEST Mixer pan law %d: centre %.4f/%.4f, hard right L %.2g R %+.2f dB (want %+.2f)  %s\n", law,
                   centreL, centreR, hardL, hardDb, wantDb[law], thisOk ? "OK" : "FAIL");
            ok &= thisOk;
         }
      }

      // 5. All 32 strips reach the sum.
      {
         MixerNode m;
         m.numChannels = MixerNode::kMaxSlots;
         const std::vector<float> got = run(m, MixerNode::kMaxSlots, [](int s, int, int) { return 0.001f * (float)(s + 1); });
         const float want = 0.001f * (float)(MixerNode::kMaxSlots * (MixerNode::kMaxSlots + 1) / 2);
         const bool thisOk = std::fabs(got.back() - want) < 1e-5f && std::fabs(got[got.size() - 2] - want) < 1e-5f;
         printf("DSPTEST Mixer sums all %d strips: %.5f (want %.5f)  %s\n", MixerNode::kMaxSlots, got.back(), want,
                thisOk ? "OK" : "FAIL");
         ok &= thisOk;
      }

      // 6. Solo-safe: strip 0 soloed, strip 1 solo-safe, strip 2 neither.
      {
         MixerNode m;
         m.numChannels = 3;
         m.solo[0] = true;
         m.soloSafe[1] = true;
         const std::vector<float> got = run(m, 3, [](int s, int, int) { return s == 0 ? 0.1f : (s == 1 ? 0.02f : 0.5f); });
         const bool thisOk = std::fabs(got.back() - 0.12f) < 1e-6f;
         printf("DSPTEST Mixer solo-safe strip stays in a solo: %.4f (want 0.1200)  %s\n", got.back(), thisOk ? "OK" : "FAIL");
         ok &= thisOk;
      }

      // 7. An old patch (no new params) loads the old defaults; junk is clamped.
      {
         MixerNode old;
         Patch::LoadParams(&old, { { "i channels", "8" }, { "f gain0", "-3" }, { "f pan0", "0.5" } });
         MixerNode junk;
         Patch::LoadParams(&junk, { { "f trim0", "1e9" }, { "i panlaw", "99" }, { "i channels", "1000" } });
         const bool thisOk = old.panLaw == 1 && old.trimDb[0] == 0.0f && !old.phase[0] && !old.soloSafe[0] &&
                             old.gainDb[0] == -3.0f && junk.trimDb[0] == 24.0f && junk.panLaw == 3 &&
                             junk.numChannels == MixerNode::kMaxSlots;
         printf("DSPTEST Mixer old patch keeps old defaults, junk is clamped  %s\n", thisOk ? "OK" : "FAIL");
         ok &= thisOk;
      }

      // 8. Mute, solo, sends, fader and meter on constant inputs, with the
      //    switch thrown mid-stream: no output step bigger than one block's ramp.
      {
         struct Out { std::vector<float> main, bus; float level = 0.0f; };
         // Strip s feeds the DC value in[s]; `change` runs before block 8 of 16.
         auto dc = [&](MixerNode& m, const std::vector<float>& in, auto&& change) {
            m.CookIfNeeded(1);
            AudioNode* an = m.GetAudioNode();
            an->PrepareToPlay(sr, kMixFxBlock);
            const size_t used = in.size();
            std::vector<std::vector<float>> data(used, std::vector<float>(kMixFxBlock));
            std::vector<float*> ptrs(used * 2);
            std::vector<AudioBuffer> bufs(used);
            std::vector<const AudioBuffer*> ins(used);
            for (size_t i = 0; i < used; i++)
            {
               std::fill(data[i].begin(), data[i].end(), in[i]);
               ptrs[i * 2] = ptrs[i * 2 + 1] = data[i].data();
               bufs[i].channels = &ptrs[i * 2];
               bufs[i].numChannels = 2;
               bufs[i].numFrames = kMixFxBlock;
               ins[i] = &bufs[i];
            }
            float ml[kMixFxBlock], mr[kMixFxBlock], bl[kMixFxBlock] = {}, br[kMixFxBlock] = {};
            float* mp[2] = { ml, mr };
            float* bp[2] = { bl, br };
            AudioBuffer mo, bo;
            mo.channels = mp;
            bo.channels = bp;
            mo.numChannels = bo.numChannels = 2;
            mo.numFrames = bo.numFrames = kMixFxBlock;
            AudioBuffer* outs[2] = { &mo, &bo };
            Out out;
            for (int b = 0; b < 16; b++)
            {
               if (b == 8)
               {
                  change(m);
                  m.CookIfNeeded(2);
               }
               an->ProcessBlockMulti(ins.data(), (int)used, outs, 1 + m.SendBuses());
               out.main.insert(out.main.end(), ml, ml + kMixFxBlock);
               out.bus.insert(out.bus.end(), bl, bl + kMixFxBlock);
            }
            m.CookIfNeeded(3);
            out.level = m.ChannelLevel(0);
            return out;
         };
         auto maxStep = [](const std::vector<float>& v) {
            float d = 0.0f;
            for (size_t i = 1; i < v.size(); i++)
               d = std::max(d, std::fabs(v[i] - v[i - 1]));
            return d;
         };
         auto expect = [&](const char* what, bool good) {
            printf("DSPTEST Mixer %s  %s\n", what, good ? "OK" : "FAIL");
            ok &= good;
         };
         auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
         const std::vector<float> in = { 0.5f, 0.2f };
         const float oneRamp = 0.5f / (float)kMixFxBlock + 1e-6f;
         const float half = std::pow(10.0f, -6.0f / 20.0f);
         {
            MixerNode m;
            m.numChannels = 2;
            const Out o = dc(m, in, [](MixerNode& n) { n.mute[0] = true; });
            expect("mute silences its strip only", near(o.main[8 * kMixFxBlock - 1], 0.7f) && near(o.main.back(), 0.2f));
            expect("mute does not click", maxStep(o.main) <= oneRamp);
            expect("muted strip meters silence", o.level == 0.0f);
         }
         {
            MixerNode m;
            m.numChannels = 2;
            const Out o = dc(m, in, [](MixerNode& n) { n.solo[1] = true; });
            expect("solo keeps only the soloed strip", near(o.main.back(), 0.2f));
            expect("solo does not click", maxStep(o.main) <= oneRamp);
         }
         {
            MixerNode m;
            m.numChannels = 2;
            m.mute[0] = true;
            const Out o = dc(m, in, [](MixerNode& n) { n.mute[0] = false; });
            expect("unmute fades in without a click", near(o.main.back(), 0.7f) && maxStep(o.main) <= oneRamp);
         }
         for (bool pre : { false, true })
         {
            MixerNode m;
            m.numChannels = 2;
            m.sendBuses = 1;
            m.gainDb[0] = -6.0f;
            m.sendDb[0][0] = 0.0f;
            m.sendPre[0] = pre;
            const Out o = dc(m, in, [](MixerNode& n) { n.mute[0] = true; });
            const float sent = pre ? 0.5f : 0.5f * half;
            expect(pre ? "pre-fader send carries the signal before the fader" : "post-fader send follows the fader",
                   near(o.bus[8 * kMixFxBlock - 1], sent) && near(o.main[8 * kMixFxBlock - 1], 0.5f * half + 0.2f));
            expect(pre ? "mute silences a pre-fader send without a click" : "mute silences a post-fader send without a click",
                   o.bus.back() == 0.0f && maxStep(o.bus) <= oneRamp);
         }
         {
            MixerNode m;
            m.numChannels = 2;
            const Out o = dc(m, in, [](MixerNode& n) { n.gainDb[0] = -60.0f; });
            // Smoothed in dB, so the first samples of a big cut move fastest.
            printf("DSPTEST Mixer 60 dB fader cut: largest sample step %.4f of 0.5\n", maxStep(o.main));
            expect("fader jump is smoothed", maxStep(o.main) < 0.03f);
         }
         {
            MixerNode m;
            m.numChannels = 2;
            m.gainDb[0] = -6.0f;
            const Out o = dc(m, in, [](MixerNode&) {});
            expect("strip meter reads the post-fader peak", near(o.level, 0.5f * half));
         }
      }
      all &= ok;
   }

   // A gain past the knob's range is clamped on load (B-K-032). 1e9 dB passes
   // Patch's int-range drop; 10^(1e9/20) is inf, and silence times inf is
   // NaN out of Gain. Mixer and Audio In share the -60..12 dB range; Velocity
   // Curve's curve of -1 sent 1/velocity downstream.
   {
      int bad = 0;
      auto expect = [&](const char* what, float got, float lo, float hi) {
         if (!(got >= lo && got <= hi))
         {
            printf("DSPTEST   %s = %g, outside %g..%g\n", what, got, lo, hi);
            bad++;
         }
      };
      long long nonFinite = 0;
      for (const char* big : { "1e9", "-1e9" })
      {
         GainNode gain;
         Patch::LoadParams(&gain, { { "f gainDb", big } });
         expect("Gain gainDb", gain.gainDb, -60.0f, 12.0f);
         AudioNode* an = gain.GetAudioNode();
         gain.CookIfNeeded(1);
         an->PrepareToPlay(sampleRate, 64);
         float l[64] = {}, r[64] = {};
         float* po[2] = { l, r };
         AudioBuffer bo;
         bo.channels = po;
         bo.numChannels = 2;
         bo.numFrames = 64;
         an->ProcessBlock(nullptr, 0, bo);
         for (int i = 0; i < 64; i++)
            nonFinite += !std::isfinite(l[i]) + !std::isfinite(r[i]);

         MixerNode mixer;
         Patch::LoadParams(&mixer, { { "f gain0", big }, { "f pan0", big } });
         expect("Mixer gain0", mixer.gainDb[0], -60.0f, 12.0f);
         expect("Mixer pan0", mixer.pan[0], -1.0f, 1.0f);

         AudioInputNode in;
         Patch::LoadParams(&in, { { "f gainDb", big } });
         expect("Audio In gainDb", in.gainDb, -60.0f, 12.0f);

         std::unique_ptr<INode> vc(VelocityCurveNode::Create());
         Patch::LoadParams(vc.get(), { { "f curve", big } });
         expect("Velocity Curve curve", static_cast<VelocityCurveNode*>(vc.get())->curve, 0.25f, 4.0f);
      }
      std::unique_ptr<INode> vc(VelocityCurveNode::Create());
      Patch::LoadParams(vc.get(), { { "f curve", "-1" } });
      expect("Velocity Curve curve -1", static_cast<VelocityCurveNode*>(vc.get())->curve, 0.25f, 4.0f);
      const bool ok = bad == 0 && nonFinite == 0;
      printf("DSPTEST gain and curve past the knob range are clamped: %d out of range, Gain 1e9 dB %lld non-finite  %s\n",
             bad, nonFinite, ok ? "OK" : "FAIL");
      all &= ok;
   }

   // Set Color's palette offset is an int any patch, OSC or RPC set can hold.
   // index + offset overflowed int at INT_MAX (UB); the swatch must stay in range.
   {
      int bad = 0;
      const int offsets[] = { 0, 3, -5, INT_MAX, INT_MIN, INT_MAX - 1 };
      const size_t indices[] = { 0, 1, 7, 199999 };
      for (int off : offsets)
         for (size_t i : indices)
         {
            const int s = PaletteSwatchIndex(i, off, 5);
            if (s < 0 || s >= 5)
               bad++;
         }
      const bool ok = bad == 0 && PaletteSwatchIndex(1, 3, 5) == 4 && PaletteSwatchIndex(0, -1, 5) == 4;
      printf("DSPTEST palette offset at the int limits stays in range: %d bad  %s\n", bad, ok ? "OK" : "FAIL");
      all &= ok;
   }

   // Render 3D and Fit size their targets from a float any patch, OSC or RPC
   // set can hold; 1e9 failed the render, 16000 asked the GPU for gigabytes.
   {
      const bool ok = GLUtil::TargetSide(1e9f, 16) == GLUtil::kMaxTargetSide &&
                      GLUtil::TargetSide(-1e9f, 16) == 16 &&
                      GLUtil::TargetSide(std::nanf(""), 1) == 1 &&
                      GLUtil::TargetSide(1920.0f, 16) == 1920 &&
                      GLUtil::TargetSide(8.0f, 16) == 16;
      printf("DSPTEST render target sides are capped: %s\n", ok ? "OK" : "FAIL");
      all &= ok;
   }

   // Equation Synth's formula is free text from a patch or the inspector. The
   // recursive-descent parser had no depth limit: 50000 '(' overflowed the
   // stack and killed the app (B-K-040). Deep input is a parse error; an
   // ordinary formula still parses.
   {
      bool refused = true;
      for (const std::string& text : { std::string(50000, '('), std::string(50000, '-') + "1",
                                       std::string(20000, '!') + "1", [] { std::string t; for (int i = 0; i < 20000; i++) t += "sin("; return t; }(),
                                       [] { std::string t = "1"; for (int i = 0; i < 200000; i++) t += "+1"; return t; }() })
      {
         EquationDsp::AstNodePtr ast;
         std::string err;
         refused &= !EquationDsp::Parser::Parse(text, ast, err) && !err.empty();
      }
      EquationDsp::AstNodePtr ast;
      std::string err;
      const bool plainOk = EquationDsp::Parser::Parse("sin(2*pi*x) + (((x)))", ast, err);
      const bool ok = refused && plainOk;
      printf("DSPTEST equation parser refuses deep nesting: refused=%d plain=%d  %s\n", refused, plainOk, ok ? "OK" : "FAIL");
      all &= ok;
   }

   // Text 3D's extrude cost grows roughly with the square of the length: 50000
   // characters took 56 s of a frame. Text past the cap builds nothing and
   // says why; ordinary text still builds (B-K-042).
   {
      Text3DNode longText;
      longText.text = std::string(5000, 'A');
      const bool refused = longText.GetMesh().indices.empty() && !longText.Status().empty();
      Text3DNode plain;
      plain.text = "Hi";
      const bool plainOk = !plain.GetMesh().indices.empty();
      const bool ok = refused && plainOk;
      printf("DSPTEST text 3D refuses over-long text: refused=%d plain=%d  %s\n", refused, plainOk, ok ? "OK" : "FAIL");
      all &= ok;
   }

   return all;
}

// A param that keeps moving while its node is out of the audio topology
// (Discord report: piano roll -> osc -> Gain <- 12 Hz LFO -> reverb -> out;
// switch the Gain off and on and the LFO crawls or freezes until playback is
// paused). While the node is bypassed nothing reads its ParamMailbox and it
// does not cook, but the engine clock and the UI frames keep going. The ramp
// it was on when it left kept an end stamp in the past, and every later ramp
// queued behind that stale stamp, so the param moved once per gap (up to
// 0.25 s) for good. Real Transport live clock, real LFO node, real mailbox;
// the frame and block schedule is modelled, as in MODAUDIT ZIPPER.
bool RunMailboxGapFixture()
{
   bool all = true;
   const double sr = 48000.0;
   const int block = 512;
   const double fps = 60.0;
   const float lo = 0.770f, hi = 0.850f;
   // Gap lengths, and a start that is not on a frame or block boundary so the
   // node leaves mid-ramp (what makes the report intermittent).
   const double gaps[] = { 0.0, 0.1, 0.3, 0.5, 1.0 };
   const double gapAt = 1.013;
   Transport& t = Transport::Instance();
   for (double gap : gaps)
   {
      t.NotifyAudioEngineStopped();
      t.SetOfflineMode(false);
      t.SetLoop(false, 0.0, 0.0);
      t.SetPlaying(false);
      t.SetTempo(150.0f);
      t.Seek(0.0);
      t.NotifyAudioEngineStarted(sr);
      t.SetPlaying(true);

      std::unique_ptr<LFONode> lfo(static_cast<LFONode*>(LFONode::Create()));
      lfo->shape = 0;
      lfo->rateMode = LFONode::kRateHz;
      lfo->rateHz = 12.0f;
      lfo->low = 0.0f;
      lfo->high = 1.0f;
      const auto paramOf = [&](float v01) { return lo + (hi - lo) * std::clamp(v01, 0.0f, 1.0f); };

      ParamMailbox box;
      box.PrepareToPlay(sr);
      box.SetImmediate(0, paramOf(lfo->Value01()));
      ParamMailbox::PublishFrame(-1.0, 0.0);

      const double measureFrom = gapAt + gap + 0.25, measureFor = 3.0;
      const long long total = (long long)((measureFrom + measureFor) * sr);
      long long n = 0;
      int frame = 0;
      std::vector<float> after;
      after.reserve((size_t)(measureFor * sr) + block);
      while (n < total)
      {
         const double engineNow = (double)n / sr;
         const bool out = engineNow >= gapAt && engineNow < gapAt + gap;
         // The UI frames that landed before this callback: the binding is
         // read and the frame stamped either way, the node only cooks (and
         // pushes) while it is in.
         while (frame / fps <= engineNow)
         {
            const float v = paramOf(lfo->Value01());
            // Stamped in engine time, which runs on across runs (it is never
            // reset): the start of the block about to be processed.
            const double stamp = t.EngineBlockStartSeconds() + t.LastBlockSeconds();
            ParamMailbox::PublishFrame(stamp, std::clamp(1.0 / fps + block / sr, 0.002, 0.25));
            if (!out)
               box.Push(0, v);
            frame++;
         }
         t.AdvanceAudioClock(block);
         for (int i = 0; i < block; i++, n++)
         {
            if (out)
               continue; // bypassed: not in the topology, ProcessBlock does not run
            const float v = box.SmoothedValue(0);
            if ((double)n / sr >= measureFrom)
               after.push_back(v);
         }
      }

      const float mid = 0.5f * (lo + hi);
      int ups = 0;
      float mn = hi, mx = lo;
      for (size_t i = 0; i < after.size(); i++)
      {
         if (i > 0 && after[i - 1] < mid && after[i] >= mid)
            ups++;
         mn = std::min(mn, after[i]);
         mx = std::max(mx, after[i]);
      }
      const double rateHz = ups / measureFor;
      const bool rateOk = std::fabs(rateHz - 12.0) <= 0.5;
      const bool rangeOk = (mx - mn) >= 0.8f * (hi - lo);
      printf("DSPTEST mailbox after a %.1f s bypass: LFO 12 Hz reads %.2f Hz, swing %.3f of %.3f  %s\n",
             gap, rateHz, mx - mn, hi - lo, (rateOk && rangeOk) ? "OK" : "FAIL");
      all &= rateOk && rangeOk;
   }
   t.NotifyAudioEngineStopped();
   t.SetPlaying(false);
   t.Seek(0.0);
   ParamMailbox::PublishFrame(-1.0, 0.0);
   return all;
}
// A note consumer that sleeps (its group switched off, so the engine skips its
// block) must not hold the producer's ring: the producer's other consumers keep
// hearing every note, and the sleeper comes back to no backlog. A note it had
// open when it went to sleep still gets its off on the first block back.
bool RunNoteSkipFixture()
{
   bool all = true;
   auto check = [&](bool cond, const char* what) {
      printf("DSPTEST note skip: %s  %s\n", what, cond ? "OK" : "FAIL");
      all = all && cond;
   };
   const double sr = 48000.0;
   const int block = 512;
   const double step = sr * 60.0 / 120.0 * 0.25; // 1/16 notes at 120 bpm
   NoteEventQueue q;
   NoteHeld awakeHeld, sleeperHeld;
   const int awake = q.RegisterConsumer();
   const int sleeper = q.RegisterConsumer();
   q.SetCursorTracker(awake, &awakeHeld);
   q.SetCursorTracker(sleeper, &sleeperHeld);

   int voice = 1;
   auto push = [&](int note, bool on, int id) {
      NoteEvent e;
      e.note = note;
      e.isNoteOn = on;
      e.velocity = on ? 0.8f : 0.0f;
      e.voiceId = id;
      e.source = &q;
      q.Push(e);
   };

   // The sleeper hears a held note before its group goes off.
   const int heldId = 100000;
   push(48, true, heldId);
   NoteEvent out[256];
   int n = q.Pop(awake, out, 256);
   n = q.Pop(sleeper, out, 256);
   check(n == 1 && out[0].isNoteOn && out[0].voiceId == heldId, "the sleeper opens a note before it sleeps");

   // 60 s of 1/16 notes while the sleeper sleeps. The held note's off comes
   // part way through.
   int pushedOns = 1, awakeOns = 1;
   double next = 0.0;
   long long pos = 0;
   bool heldOffSent = false;
   for (; pos < (long long)(60.0 * sr); pos += block)
   {
      while (next < (double)(pos + block))
      {
         push(60, true, voice);
         push(60, false, voice);
         voice++;
         pushedOns++;
         next += step;
      }
      if (!heldOffSent && pos >= (long long)(10.0 * sr))
      {
         push(48, false, heldId);
         heldOffSent = true;
      }
      n = q.Pop(awake, out, 256);
      for (int i = 0; i < n; i++)
         awakeOns += out[i].isNoteOn ? 1 : 0;
      q.Skip(sleeper);
   }
   printf("DSPTEST note skip: %d note-ons pushed over 60 s, the awake consumer heard %d\n", pushedOns, awakeOns);
   check(awakeOns == pushedOns, "a sleeping consumer does not starve the awake one");

   // First block back: only the held note's off, no backlog.
   n = q.Pop(sleeper, out, 256);
   int ons = 0, offs = 0;
   bool heldOff = false;
   for (int i = 0; i < n; i++)
   {
      ons += out[i].isNoteOn ? 1 : 0;
      offs += out[i].isNoteOn ? 0 : 1;
      heldOff = heldOff || (!out[i].isNoteOn && out[i].voiceId == heldId);
   }
   check(ons == 0, "the sleeper wakes to no burst of old notes");
   check(heldOff && offs == 1, "the note it held gets its off on the first block back");

   // And it hears new notes again.
   push(62, true, voice);
   push(62, false, voice);
   n = q.Pop(sleeper, out, 256);
   check(n == 2 && out[0].isNoteOn && out[0].note == 62, "the sleeper hears new notes once it is back");
   return all;
}
}
