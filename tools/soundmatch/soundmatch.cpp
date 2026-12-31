// Sound to patch from the command line, without the app, and its checks.
//
//   soundmatch demo <dir>                      a clean sound and three effected copies
//   soundmatch probe <dry.wav> <wet.wav>       what was measured
//   soundmatch fit <dry> <wet> <effect.field>  tune that effect's knobs to match
//   soundmatch match <dry> <wet> --out <dir>   write the effect from built-in structures
//   soundmatch prompt <dry> <wet>              the text an agent would be given
//   soundmatch compare <reference> <yours> what differs between any two sounds
//   soundmatch selftest                        checks (CI runs this)
//
// The three demo effects are plain C++ written apart from Field, so the matcher
// cannot succeed by reproducing its own code.
#include "core/soundmatch/SoundMatch.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace SoundMatch;

namespace
{
   constexpr double kPi = 3.14159265358979323846;
   constexpr double kRate = 48000.0;

   // Six seconds: plucked notes, drum-like hits, a chord that swells from
   // quiet to loud, and gaps where tails can be heard.
   Clip CleanSound()
   {
      const int n = (int)(6.0 * kRate);
      std::vector<float> x(n, 0.0f);
      uint32_t seed = 12345;
      auto noise = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 8388608.0 - 1.0; };
      auto saw = [](double phase)
      {
         double v = 0.0;
         for (int h = 1; h <= 24; h++)
            v += std::sin(2.0 * kPi * h * phase) / h;
         return v * 0.55;
      };
      auto pluck = [&](double start, double hz, double level, double decay)
      {
         for (int i = (int)(start * kRate); i < n; i++)
         {
            const double t = i / kRate - start, env = std::min(1.0, t / 0.003) * std::exp(-t / decay);
            if (t > 6 * decay)
               break;
            x[i] += (float)(level * env * saw(hz * t));
         }
      };
      auto hit = [&](double start, double level)
      {
         for (int i = (int)(start * kRate); i < (int)((start + 0.08) * kRate) && i < n; i++)
            x[i] += (float)(level * noise() * std::exp(-(i / kRate - start) / 0.012));
      };
      hit(0.05, 0.5);
      pluck(0.30, 110.0, 0.5, 0.06);
      pluck(0.90, 220.0, 0.35, 0.05);
      hit(1.40, 0.35);
      pluck(1.75, 329.63, 0.15, 0.08);
      pluck(2.05, 164.81, 0.6, 0.08);
      // The swell.
      for (int i = (int)(2.6 * kRate); i < (int)(4.6 * kRate); i++)
      {
         const double t = i / kRate - 2.6;
         const double env = (0.04 + 0.30 * (t / 2.0) * (t / 2.0)) * std::min(1.0, t / 0.02) * std::min(1.0, (2.0 - t) / 0.02);
         x[i] += (float)(env * (saw(130.81 * t) + saw(196.0 * t) + saw(261.63 * t)) * 0.7);
      }
      hit(4.75, 0.6);
      pluck(5.00, 440.0, 0.4, 0.05);
      pluck(5.30, 98.0, 0.55, 0.07);
      Clip c;
      c.sampleRate = kRate;
      c.l = x;
      c.r = x;
      return c;
   }

   Clip Map(const Clip& in, const std::function<double(double, int)>& f)
   {
      Clip out = in;
      for (int i = 0; i < in.Frames(); i++)
         out.l[i] = (float)f(in.l[i], i);
      out.r = out.l;
      return out;
   }

   // tanh drive of 4, then an RBJ low-pass at 1.8 kHz with Q 2.5.
   Clip FilterDrive(const Clip& in)
   {
      const double w = 2.0 * kPi * 1800.0 / kRate, alpha = std::sin(w) / (2.0 * 2.5), a0 = 1.0 + alpha;
      const double b0 = (1.0 - std::cos(w)) / 2.0 / a0, b1 = (1.0 - std::cos(w)) / a0, a1 = -2.0 * std::cos(w) / a0, a2 = (1.0 - alpha) / a0;
      double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
      return Map(in, [=](double v, int) mutable
      {
         const double x = std::tanh(4.0 * v) * 0.35;
         const double y = b0 * x + b1 * x1 + b0 * x2 - a1 * y1 - a2 * y2;
         x2 = x1; x1 = x; y2 = y1; y1 = y;
         return y;
      });
   }

   // Sine tremolo, 5.3 Hz, depth 0.7.
   Clip Tremolo(const Clip& in)
   {
      return Map(in, [](double v, int i) { return v * (1.0 - 0.7 * (0.5 + 0.5 * std::sin(2.0 * kPi * 5.3 * i / kRate + 1.9))); });
   }

   // Echo at 310 ms, feedback 0.45, a 3.5 kHz one-pole on the repeats, wet 0.6.
   Clip EchoEffect(const Clip& in)
   {
      std::vector<double> ring((size_t)(0.31 * kRate), 0.0);
      size_t at = 0;
      double z = 0.0, last = 0.0;
      const double k = std::exp(-2.0 * kPi * 3500.0 / kRate);
      return Map(in, [=](double v, int) mutable
      {
         const double out = ring[at];
         z = out + (z - out) * k;
         last = z;
         ring[at] = v + 0.45 * last;
         at = (at + 1) % ring.size();
         return v + 0.6 * last;
      });
   }

   const struct { const char* name; Clip (*run)(const Clip&); } kDemos[] = {
      { "filter_drive", FilterDrive }, { "tremolo", Tremolo }, { "echo", EchoEffect }
   };

   bool Load(const std::string& path, Clip& c)
   {
      std::string error;
      if (ReadWav(path, c, error))
         return true;
      std::fprintf(stderr, "%s\n", error.c_str());
      return false;
   }

   void Save(const std::string& path, const Clip& c)
   {
      std::string error;
      if (!WriteWav(path, c, error))
         std::fprintf(stderr, "%s\n", error.c_str());
   }

   void PrintErrors(const char* label, const Errors& e, double residualDb)
   {
      std::printf("%-8s total %6.2f   stft %6.2f dB   spectrum %6.2f dB   movement %5.2f   waveform residual %6.1f dB\n",
                  label, e.total, e.stft, e.spectrum, e.movement, residualDb);
   }

   void Report(const Result& r)
   {
      for (const Round& round : r.rounds)
         if (round.error.empty())
            std::printf("  %-28s error %.2f (%d tries)\n", round.source.c_str(), round.errors.total, round.tries);
         else
            std::printf("  %-28s %s\n", round.source.c_str(), round.error.c_str());
      if (!r.ok)
      {
         std::printf("no match: %s\n", r.error.c_str());
         return;
      }
      PrintErrors("before", r.before, r.residualBeforeDb);
      PrintErrors("after", r.after, r.residualAfterDb);
      std::printf("best: %s\n%s", r.source.c_str(), r.code.c_str());
      for (const std::string& w : r.probes.warnings)
         std::printf("warning: %s\n", w.c_str());
   }

   int Failures = 0;
   void Check(bool ok, const char* what)
   {
      std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
      Failures += ok ? 0 : 1;
   }

   void Print(const Comparison& c)
   {
      std::printf("error %.2f (0 = identical)\n", c.error);
      for (const Difference& d : c.differences)
         std::printf("  %-9s %s\n", d.what.c_str(), d.text.c_str());
   }

   // Sounds that differ in one known way each, so the words can be checked.
   void CompareTest()
   {
      const auto tone = [](double hz, double level, double start, double length, double decay)
      {
         Clip c;
         c.sampleRate = kRate;
         c.l.assign((size_t)(2.0 * kRate), 0.0f);
         for (size_t i = 0; i < c.l.size(); i++)
         {
            const double t = i / kRate - start;
            if (t >= 0.0 && t < length)
               c.l[i] = (float)(level * std::min(1.0, t / 0.002) * std::exp(-t / decay) * std::sin(2.0 * kPi * hz * t));
         }
         c.r = c.l;
         return c;
      };
      const Clip ref = tone(220.0, 0.5, 0.1, 1.5, 1.0);
      const auto says = [&](const Clip& mine, const char* what, const char* words)
      {
         for (const Difference& d : CompareSounds(ref, mine).differences)
            if (d.what == what && d.text.find(words) != std::string::npos)
               return true;
         Print(CompareSounds(ref, mine));
         return false;
      };
      Check(CompareSounds(ref, ref).error < 1e-9 && CompareSounds(ref, ref).differences.empty(), "compare: the same sound has no differences");
      Check(says(tone(220.0, 0.25, 0.1, 1.5, 1.0), "loudness", "6.0 dB quieter"), "compare: half as loud");
      Check(says(tone(440.0, 0.5, 0.1, 1.5, 1.0), "pitch", "down 12.0 semitones"), "compare: an octave high");
      Check(says(tone(220.0, 0.5, 0.35, 1.5, 1.0), "timing", "250 ms late"), "compare: starts late");
      Check(says(tone(220.0, 0.5, 0.1, 1.5, 0.1), "shape", "fall 20 dB"), "compare: dies too fast");
      Check(says(Tremolo(ref), "movement", "5.3 Hz"), "compare: a missing wobble");
      const std::vector<Partial> found = Partials(tone(440.0, 0.5, 0.0, 1.5, 0.2));
      Check(found.size() >= 1 && std::fabs(found[0].hz - 440.0) < 1.0 && found[0].fall > 0.35 && found[0].fall < 0.6,
            "partials: one tone, its pitch and how fast it dies");
      const Clip dry = CleanSound();
      Check(says(tone(3000.0, 0.5, 0.1, 1.5, 1.0), "tone", "brighter"), "compare: too bright");

      const std::string dir = (std::filesystem::temp_directory_path() / "soundmatch-loop").string();
      std::filesystem::remove_all(dir);
      LoopState state;
      std::string failure;
      const double errors[] = { 8.0, 5.0, 6.0, 5.0, 4.99 };
      bool ok = true;
      for (double e : errors)
         ok = ok && KeepRound(dir, ref, dry, "", e, 8, state, failure);
      Check(ok && state.round == 5 && state.best == 4.99 && state.first == 8.0 && state.stop, "loop: keeps the best and stops when stuck");
      std::filesystem::remove_all(dir);
   }

   int SelfTest()
   {
      CompareTest();
      const Clip dry = CleanSound();
      Kernel k;
      std::string error;

      // A long delay can be a knob, and lands on the exact sample.
      Check(k.Compile("param float time = 0.5 [0.02, 1.3]\nout = allpass(in, time * sr, 0.0, 65000)\n", error), "4-argument allpass compiles");
      Clip click = dry, out;
      std::fill(click.l.begin(), click.l.end(), 0.0f);
      click.l[100] = 1.0f;
      click.r = click.l;
      Check(k.Render(click, { 0.5 }, out) && std::fabs(out.l[100 + 24000] - 1.0f) < 1e-4f, "0.5 s delay lands on sample 24000");
      Check(!k.Compile("out = allpass(in, 10, 0.0, 100000)\n", error), "a line over the cap is refused");

      // Noise: rand() is there, sounds the same every run, and is one stream on both sides.
      Check(k.Compile("out = rand() * 2.0 - 1.0\n", error), "rand() compiles in a Field Effect");
      Clip stereo = click, again2;
      stereo.r[100] = 0.0f;
      const bool ran = k.Render(stereo, {}, out) && k.Render(stereo, {}, again2);
      double sum = 0.0, power = 0.0;
      for (float v : out.l)
         sum += v, power += (double)v * v;
      const double frames = std::max<size_t>(1, out.l.size());
      Check(ran && out.l == again2.l && out.l == out.r, "noise repeats and is the same left and right");
      Check(std::fabs(sum / frames) < 0.02 && std::fabs(std::sqrt(power / frames) - 0.577) < 0.02, "noise is white's level");

      // The loss: nothing for the same sound, something for a different one.
      const Target same(dry, dry);
      Check(same.Compare(dry).total < 1e-9, "identical sounds score 0");
      Check(same.Compare(Tremolo(dry)).total > 1.0, "a tremolo scores well above 0");

      // The inner search recovers knobs it was not told.
      const char* kernel = "param float cutoff = 6000.0 [100.0, 18000.0]\nparam float level = 1.0 [0.1, 4.0]\n"
                           "out = svf_lp(in, cutoff, 0.707) * level\n";
      Check(k.Compile(kernel, error), "kernel compiles");
      Clip hidden;
      k.Render(dry, { 900.0, 0.5 }, hidden);
      const Target target(dry, hidden);
      const FitResult f = Fit(k, target, 180, 1);
      std::printf("     recovered cutoff %.0f (900), level %.3f (0.5), error %.3f\n", f.knobs[0].value, f.knobs[1].value, f.best.total);
      Check(std::fabs(f.knobs[0].value - 900.0) < 60.0 && std::fabs(f.knobs[1].value - 0.5) < 0.03, "knobs recovered");
      const std::string tuned = WithDefaults(kernel, f.knobs);
      Kernel again;
      Check(again.Compile(tuned, error) && std::fabs(again.Knobs()[0].value - f.knobs[0].value) < 0.5, "fitted code carries the knobs");

      // The three known effects, with no agent.
      const struct { const char* name; double total; const char* source; } want[] = {
         { "filter_drive", 2.5, nullptr }, { "tremolo", 1.5, "built-in: tremolo" }, { "echo", 2.0, "built-in: echo" } };
      for (int i = 0; i < 3; i++)
      {
         const Result r = Match(dry, kDemos[i].run(dry), Options{});
         std::printf("     %s: %.2f -> %.2f with %s\n", kDemos[i].name, r.before.total, r.after.total, r.source.c_str());
         Check(r.ok && r.after.total < want[i].total && r.after.total < 0.4 * r.before.total, kDemos[i].name);
         if (want[i].source != nullptr)
            Check(r.source == want[i].source, "picked the matching structure");
      }

      // The agent route: a reply that does not compile gets one repair turn,
      // and the next round is told what is still wrong.
      std::vector<std::string> prompts;
      Options o;
      o.rounds = 2;
      o.budget = 60;
      o.agent = [&](const std::string& prompt, const std::string&, std::string& reply, std::string&)
      {
         prompts.push_back(prompt);
         reply = prompts.size() == 1 ? "```\nout = nope(in)\n```" : "Here:\n```field\n" + std::string(kernel) + "```\n";
         return true;
      };
      const Result a = Match(dry, FilterDrive(dry), o);
      Check(a.ok && prompts.size() == 3, "agent: repair turn then a second round");
      Check(prompts.size() == 3 && prompts[1].find("did not compile") != std::string::npos &&
            prompts[2].find("minus target") != std::string::npos, "agent: feedback carries errors and residuals");

      const std::string patch = PatchText("/tmp/a.wav", tuned);
      Check(patch.find("Field Effect") != std::string::npos && patch.find("\\nout = ") != std::string::npos, "patch text");

      std::printf(Failures == 0 ? "all checks passed\n" : "%d checks FAILED\n", Failures);
      return Failures == 0 ? 0 : 1;
   }
}

int main(int argc, char** argv)
{
   std::vector<std::string> args(argv + 1, argv + argc);
   const std::string verb = args.empty() ? "" : args[0];
   std::string outDir;
   Options options;
   for (size_t i = 1; i + 1 < args.size();)
   {
      if (args[i] == "--out")
         outDir = args[i + 1];
      else if (args[i] == "--budget")
         options.budget = std::max(10, std::atoi(args[i + 1].c_str()));
      else
      {
         i++;
         continue;
      }
      args.erase(args.begin() + i, args.begin() + i + 2);
   }

   if (verb == "selftest")
      return SelfTest();
   if (verb == "demo" && args.size() == 2)
   {
      std::filesystem::create_directories(args[1]);
      const Clip dry = CleanSound();
      Save(args[1] + "/clean.wav", dry);
      for (const auto& d : kDemos)
         Save(args[1] + "/" + d.name + "_target.wav", d.run(dry));
      return 0;
   }
   Clip dry, wet;
   if (args.size() < 3 || !Load(args[1], dry) || !Load(args[2], wet))
   {
      std::fprintf(stderr, "usage: soundmatch demo <dir> | probe|prompt|match <dry.wav> <wet.wav> | fit <dry> <wet> <effect.field> | selftest\n"
                           "       [--out <dir>] [--budget <n>]\n");
      return 2;
   }
   wet = Resample(wet, dry.sampleRate);
   if (verb == "probe")
   {
      std::printf("%s", Describe(Measure(dry, wet)).c_str());
      return 0;
   }
   if (verb == "prompt")
   {
      std::printf("%s\n", AgentPrompt(Measure(dry, wet)).c_str());
      return 0;
   }
   if (verb == "fit" && args.size() == 4)
   {
      std::ifstream file(args[3]);
      std::stringstream code;
      code << file.rdbuf();
      // The same single-kernel path the agent loop uses.
      options.rounds = 1;
      options.agent = [&](const std::string&, const std::string&, std::string& reply, std::string&)
      {
         reply = "```\n" + code.str() + "\n```";
         return true;
      };
   }
   else if (verb == "compare")
   {
      Print(CompareSounds(dry, wet));
      return 0;
   }
   else if (verb != "match")
      return 2;
   const Result r = Match(dry, wet, options);
   Report(r);
   if (r.ok && !outDir.empty())
   {
      std::string saveError;
      if (!SaveResult(outDir, args[1], r, saveError))
      {
         std::fprintf(stderr, "%s\n", saveError.c_str());
         return 1;
      }
      std::printf("wrote %s: result.wav, target.wav, effect.field, match.inf\n", outDir.c_str());
   }
   return r.ok ? 0 : 1;
}
