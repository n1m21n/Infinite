// The plate kernel on its own: cost, stability, and what a harder hit does.
//
//   g++ -std=c++17 -O3 -I src tools/plate/plate.cpp -o plate
//   ./plate bench            CPU per voice against mode count, at 48 kHz
//   ./plate check            energy, stability and hit-strength checks (exit 1 on failure)
//   ./plate dome-check       the same for the domed plate, plus its frequencies
//   ./plate dome-bench       CPU per voice of the domed plate
//   ./plate render OUT.wav FORCE [MODES] [BASEHZ]

#include "audio/dsp/DomeKernel.h"
#include "audio/dsp/PlateKernel.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace PlateDsp;

namespace
{
std::vector<float> Run(const Config& c, const Strike& s, double seconds, bool linear = false, double* maxDrift = nullptr)
{
   auto p = std::make_unique<Plate>();
   p->Setup(c);
   p->SetLinear(linear);
   static float pl[kMaxModes], pr[kMaxModes];
   p->Pickup(pl, 0.57f, 0.64f);
   p->Pickup(pr, 0.71f, 0.38f);
   p->Hit(s);
   std::vector<float> out((size_t)(seconds * c.sampleRate));
   for (size_t i = 0; i < out.size(); i++)
   {
      float l, r;
      p->Step(pl, pr, l, r);
      out[i] = l;
      if (maxDrift && i > 480)
         *maxDrift = std::max(*maxDrift, std::fabs(p->Drift()));
   }
   return out;
}

// Share of the energy above `hz` in a slice (plain DFT bins, Hann window).
double ShareAbove(const std::vector<float>& x, size_t from, size_t n, double sr, double hz)
{
   double hi = 0.0, all = 0.0;
   for (size_t k = 1; k < n / 2; k++)
   {
      double re = 0.0, im = 0.0;
      const double w = 6.283185307179586 * k / n;
      for (size_t i = 0; i < n; i++)
      {
         const double v = x[from + i] * (0.5 - 0.5 * std::cos(6.283185307179586 * i / n));
         re += v * std::cos(w * i);
         im += v * std::sin(w * i);
      }
      const double e = re * re + im * im;
      all += e;
      if (k * sr / n > hz)
         hi += e;
   }
   return all > 0.0 ? hi / all : 0.0;
}

// Strongest frequency near `near` Hz in a slice.
double PeakHz(const std::vector<float>& x, size_t from, size_t n, double sr, double lo, double hi)
{
   double best = 0.0, at = lo;
   for (double f = lo; f <= hi; f += 0.25)
   {
      double re = 0.0, im = 0.0;
      const double w = 6.283185307179586 * f / sr;
      for (size_t i = 0; i < n; i++)
      {
         const double v = x[from + i] * (0.5 - 0.5 * std::cos(6.283185307179586 * i / n));
         re += v * std::cos(w * i);
         im += v * std::sin(w * i);
      }
      if (re * re + im * im > best)
         best = re * re + im * im, at = f;
   }
   return at;
}

void Wav(const std::string& path, const std::vector<float>& x, int sr, bool normalise = true)
{
   float peak = 1e-9f;
   for (float v : x)
      peak = std::max(peak, std::fabs(v));
   const float scale = normalise ? 29000.0f / peak : 32000.0f;
   FILE* f = std::fopen(path.c_str(), "wb");
   if (!f)
      return;
   const uint32_t bytes = (uint32_t)(x.size() * 2), riff = 36 + bytes, fmt = 16, rate = (uint32_t)sr, br = rate * 2;
   const uint16_t pcm = 1, ch = 1, align = 2, bits = 16;
   std::fwrite("RIFF", 1, 4, f);
   std::fwrite(&riff, 4, 1, f);
   std::fwrite("WAVEfmt ", 1, 8, f);
   std::fwrite(&fmt, 4, 1, f);
   std::fwrite(&pcm, 2, 1, f);
   std::fwrite(&ch, 2, 1, f);
   std::fwrite(&rate, 4, 1, f);
   std::fwrite(&br, 4, 1, f);
   std::fwrite(&align, 2, 1, f);
   std::fwrite(&bits, 2, 1, f);
   std::fwrite("data", 1, 4, f);
   std::fwrite(&bytes, 4, 1, f);
   for (float v : x)
   {
      const int16_t s = (int16_t)std::lrint(std::clamp(v * scale, -32767.0f, 32767.0f));
      std::fwrite(&s, 2, 1, f);
   }
   std::fclose(f);
   std::printf("%s peak %.4g\n", path.c_str(), peak);
}

// A hit of the Cymbal node, as the node plays it (both pickups mixed to one). `hz` is the note's
// frequency, `dome` the knob.
int Node(const std::string& path, float hz, float position, float hardness, float crash, float dome, float decay, float damp,
         float velocity, double seconds)
{
   DomeDsp::Config c;
   c.dome = DomeDsp::kNodeDomeMost * std::lround(std::clamp(dome, 0.0f, 1.0f) * 10.0f) / 10.0;
   c.modes = DomeDsp::kNodeModes;
   c.prune = DomeDsp::kNodePrune;
   DomeDsp::Shell s;
   s.Build(c);
   auto p = std::make_unique<DomeDsp::Dome>();
   p->Setup(&s, 48000.0);
   p->Tune(hz, decay, NodeT60High(decay, damp), 20000.0);
   std::vector<float> pl((size_t)DomeDsp::kMaxModes), pr((size_t)DomeDsp::kMaxModes);
   p->Pickup(pl.data(), DomeDsp::kPickLr, DomeDsp::kPickLa);
   p->Pickup(pr.data(), DomeDsp::kPickRr, DomeDsp::kPickRa);
   const Strike hit = NodeStrike(position, hardness, crash, velocity);
   p->Hit(hit.force, hit.ms, DomeDsp::StrikeRadius(position), DomeDsp::kStrikeAngle);
   std::vector<float> out((size_t)(seconds * 48000.0));
   const float gain = DomeDsp::kNodeLevel * OutputGain(MaxForce(crash)) * 0.8f;
   Radiation airL, airR;
   airL.Tune(DomeDsp::kAirCorner * hz, 48000.0);
   airR.Tune(DomeDsp::kAirCorner * hz, 48000.0);
   for (float& v : out)
   {
      float l, r;
      p->Step(pl.data(), pr.data(), l, r);
      v = 0.5f * (airL.Process(l) + airR.Process(r)) * gain;
   }
   Wav(path, out, 48000, false);
   return 0;
}

int Bench()
{
   std::printf("modes  side    grid    top Hz   linear %%core   nonlinear %%core\n");
   for (int want : { 30, 60, 90, 120, 180, 240, 320 })
   {
      Config c;
      c.maxModes = want;
      c.topHz = 21000.0;
      auto p = std::make_unique<Plate>();
      p->Setup(c);
      double load[2];
      for (int mode = 0; mode < 2; mode++)
      {
         const auto t0 = std::chrono::steady_clock::now();
         const auto x = Run(c, Strike { 4.0f, 0.5f }, 2.0, mode == 0);
         const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
         load[mode] = 100.0 * sec / 2.0;
         if (!std::isfinite(x.back()))
            return 1;
      }
      std::printf("%5d  %2dx%-2d  %2dx%-2d  %7.0f   %8.2f       %8.2f\n", p->Modes(), p->SideX(), p->SideY(), p->GridX(),
                  p->GridY(), p->HighestHz(), load[0], load[1]);
   }
   return 0;
}

int Check()
{
   int failed = 0;
   auto check = [&](bool ok, const char* what, double value)
   {
      std::printf("%s  %-52s %g\n", ok ? "ok  " : "FAIL", what, value);
      failed += !ok;
   };

   // Lossless: the discrete energy must stay put after the strike, however hard.
   for (float force : { 0.05f, 1.0f, 8.0f, 60.0f })
   {
      Config c;
      c.t60Low = c.t60High = 1e9;
      auto p = std::make_unique<Plate>();
      p->Setup(c);
      static float pl[kMaxModes];
      p->Pickup(pl, 0.57f, 0.64f);
      p->Hit(Strike { force, 0.6f });
      float l, r;
      for (int i = 0; i < 960; i++)
         p->Step(pl, pl, l, r);
      const double e0 = p->Energy();
      double worst = 0.0;
      bool finite = true;
      for (int i = 0; i < 96000; i++)
      {
         p->Step(pl, pl, l, r);
         finite = finite && std::isfinite(l);
         if (i % 100 == 0)
            worst = std::max(worst, std::fabs(p->Energy() - e0) / e0);
      }
      std::printf("      force %g, energy %g\n", force, e0);
      check(finite && worst < 0.02, "lossless energy drifts by less than 2 %", worst);
   }

   {
      Config c;
      c.t60Low = 0.3;
      c.t60High = 0.1;
      auto p = std::make_unique<Plate>();
      p->Setup(c);
      static float pl[kMaxModes];
      p->Pickup(pl, 0.57f, 0.64f);
      p->Hit(Strike { 8.0f, 0.6f });
      float l, r;
      for (int i = 0; i < 48000 * 3; i++)
         p->Step(pl, pl, l, r);
      check(p->Quiet() && l == 0.0f, "a rung-down plate stops and costs nothing", p->Quiet());
      p->Hit(Strike { 1.0f, 0.6f });
      p->Tune(140.0, 4.0, 1.0);
      for (int i = 0; i < 4800; i++)
         p->Step(pl, pl, l, r);
      check(!p->Quiet() && std::isfinite(l), "and wakes, retuned, on the next hit", l);
   }

   Config c;
   c.t60Low = 4.0;
   double drift = 0.0;
   const auto soft = Run(c, Strike { 0.02f, 1.0f }, 2.0);
   const auto softLin = Run(c, Strike { 0.02f, 1.0f }, 2.0, true);
   const auto hard = Run(c, Strike { 20.0f, 1.0f }, 2.0, false, &drift);
   double diff = 0.0, ref = 0.0;
   for (size_t i = 0; i < 24000; i++)
      diff += std::pow(soft[i] - softLin[i], 2), ref += std::pow(softLin[i], 2);
   check(diff / ref < 0.05, "a soft hit rings like the linear plate (error share)", diff / ref);
   const double softHi = ShareAbove(soft, 4800, 4096, 48000, 1500), hardHi = ShareAbove(hard, 4800, 4096, 48000, 1500);
   std::printf("      energy above 1.5 kHz at 100 ms: soft %.3g, hard %.3g\n", softHi, hardHi);
   check(hardHi > 3.0 * softHi, "a hard hit throws energy upward (times soft)", hardHi / std::max(1e-12, softHi));
   const double early = PeakHz(hard, 9600, 8192, 48000, 70, 260), late = PeakHz(hard, 81000, 8192, 48000, 70, 260);
   const double softEarly = PeakHz(soft, 9600, 8192, 48000, 70, 260), softLate = PeakHz(soft, 81000, 8192, 48000, 70, 260);
   std::printf("      strongest low tone: soft %.2f -> %.2f Hz, hard %.2f -> %.2f Hz\n", softEarly, softLate, early, late);
   check(std::fabs(softEarly - softLate) < 0.6, "a soft hit holds its pitch (Hz)", softEarly - softLate);
   check(drift < 0.2, "psi stays with sqrt(2V) (largest relative gap)", drift);

   {
      // No pitch, rate or strength, struck five times in a row, may leave the plate stuck (psi far
      // below sqrt(2V) and the sound gone while the energy stays in).
      int stuck = 0;
      auto p = std::make_unique<Plate>();
      std::vector<float> pl((size_t)kMaxModes);
      for (double rate : { 44100.0, 48000.0 })
         for (int note = 28; note <= 76; note += 2) // the node stops at 600 Hz
            for (float force : { 2.0f, 8.0f, 60.0f })
            {
               Config at;
               at.sampleRate = rate, at.maxModes = kNodeModes, at.topHz = 20000.0, at.baseHz = 40.0;
               p->Setup(at);
               p->Pickup(pl.data(), kPickLx, kPickLy);
               p->Tune(std::min(kMaxBaseHz, 440.0 * std::exp2((note - 69) / 12.0)), 6.0, NodeT60High(6.0f, 0.2f));
               p->Reset();
               float l, r;
               for (int hit = 0; hit < 5; hit++)
               {
                  p->Hit(Strike { force, hit % 2 ? 0.11f : 1.0f });
                  for (int i = 0; i < (int)(rate * (hit == 4 ? 0.6 : 0.08)); i++)
                     p->Step(pl.data(), pl.data(), l, r);
               }
               if (p->Drift() < -0.75)
                  stuck++;
            }
      check(stuck == 0, "no pitch or strength leaves the plate stuck (cases)", stuck);
   }
   std::printf(failed ? "%d checks FAILED\n" : "all checks passed\n", failed);
   return failed ? 1 : 0;
}
// The domed plate: does it agree with published free-plate values, keep its energy, survive any
// hit, and what does it cost.
int DomeCheck()
{
   int failed = 0;
   auto check = [&](bool ok, const char* what, double value)
   {
      std::printf("%s  %-52s %g\n", ok ? "ok  " : "FAIL", what, value);
      failed += !ok;
   };
   {
      // Flat, free rim, nu = 0.33: lambda^2 as tabulated by Leissa.
      DomeDsp::Config c;
      c.dome = 0.0;
      c.modes = 40;
      DomeDsp::Shell s;
      s.Build(c);
      std::vector<double> v(s.lambda2, s.lambda2 + s.modes);
      std::sort(v.begin(), v.end());
      const double want[] = { 5.262, 5.262, 9.076, 12.244, 12.244, 20.52, 20.52, 21.53 };
      double worst = 0.0;
      for (int i = 0; i < 8; i++)
         worst = std::max(worst, std::fabs(v[i] / want[i] - 1.0));
      check(worst < 0.005, "a flat free plate has the tabulated frequencies", worst);
   }
   for (double dome : { 0.0, 5.0, 15.0 })
   {
      DomeDsp::Config c;
      c.dome = dome;
      c.modes = 100;
      DomeDsp::Shell s;
      s.Build(c);
      auto d = std::make_unique<DomeDsp::Dome>();
      std::vector<float> pl((size_t)DomeDsp::kMaxModes);
      // No loss: the energy stays put.
      for (double force : { 0.05, 1.0 })
      {
         d->Setup(&s, 48000.0);
         d->Tune(100.0, 1e9, 1e9, 20000.0);
         d->Pickup(pl.data(), 0.82f, 1.0f);
         d->Hit(force, 0.6, 0.7f, 0.3f);
         float l, r;
         for (int i = 0; i < 960; i++)
            d->Step(pl.data(), pl.data(), l, r);
         const double e0 = d->Energy();
         double worst = 0.0;
         for (int i = 0; i < 48000; i++)
         {
            d->Step(pl.data(), pl.data(), l, r);
            if (i % 100 == 0)
               worst = std::max(worst, std::fabs(d->Energy() / e0 - 1.0));
         }
         std::printf("      dome %g force %g\n", dome, force);
         check(worst < 0.03, "lossless energy drifts by less than 3 %", worst);
      }
      // No pitch, rate or strength may blow up (the guard catching it counts as a failure).
      int bad = 0;
      for (double rate : { 44100.0, 48000.0, 96000.0 })
         for (double hz : { 25.0, 50.0, 100.0, 200.0, 400.0, 600.0 })
            for (double force : { 2.0, 8.0, 30.0, 100.0 })
            {
               d->Setup(&s, rate);
               d->Tune(hz, 6.0, 1.5, 20000.0);
               d->Pickup(pl.data(), 0.82f, 1.0f);
               float l, r;
               double peak = 0.0;
               for (int hit = 0; hit < 5; hit++)
               {
                  d->Hit(force, hit % 2 ? 0.11 : 1.0, 0.7f, 0.3f);
                  for (int i = 0; i < (int)(rate * (hit == 4 ? 0.3 : 0.05)); i++)
                  {
                     d->Step(pl.data(), pl.data(), l, r);
                     peak = std::max(peak, (double)std::fabs(l));
                  }
               }
               bad += d->Guarded() > 0 || !(peak < 1e4) || d->Quiet();
            }
      std::printf("      dome %g\n", dome);
      check(bad == 0, "no pitch, rate or strength blows up (cases)", bad);
   }
   std::printf(failed ? "%d checks FAILED\n" : "all checks passed\n", failed);
   return failed ? 1 : 0;
}

int DomeBench()
{
   std::printf("modes  couplings  build s   %%core (2 s after a hard hit)\n");
   for (int want : { 60, 80, 90, 100, 120 })
   {
      DomeDsp::Config c;
      c.dome = 8.0;
      c.modes = want;
      c.prune = 0.02;
      const auto b0 = std::chrono::steady_clock::now();
      DomeDsp::Shell s;
      s.Build(c);
      const double build = std::chrono::duration<double>(std::chrono::steady_clock::now() - b0).count();
      auto d = std::make_unique<DomeDsp::Dome>();
      std::vector<float> pl((size_t)DomeDsp::kMaxModes);
      d->Setup(&s, 48000.0);
      d->Tune(100.0, 6.0, 1.5, 20000.0);
      d->Pickup(pl.data(), 0.82f, 1.0f);
      d->Hit(4.0, 0.5, 0.7f, 0.3f);
      float l = 0.0f, r = 0.0f;
      const auto t0 = std::chrono::steady_clock::now();
      for (int i = 0; i < 96000; i++)
         d->Step(pl.data(), pl.data(), l, r);
      const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      std::printf("%5d  %9zu  %7.2f   %8.2f\n", s.modes, s.Couplings(), build, 50.0 * sec);
      if (!std::isfinite(l))
         return 1;
   }
   return 0;
}
} // namespace

int main(int argc, char** argv)
{
   const std::string mode = argc > 1 ? argv[1] : "";
   if (mode == "bench")
      return Bench();
   if (mode == "check")
      return Check();
   if (mode == "dome-check")
      return DomeCheck();
   if (mode == "dome-bench")
      return DomeBench();
   if (mode == "render" && argc > 3)
   {
      Config c;
      if (argc > 4)
         c.maxModes = std::atoi(argv[4]);
      if (argc > 5)
         c.baseHz = std::atof(argv[5]);
      Wav(argv[2], Run(c, Strike { (float)std::atof(argv[3]), 0.8f }, 4.0), 48000);
      return 0;
   }
   if (mode == "node" && argc > 10)
      return Node(argv[2], (float)std::atof(argv[3]), (float)std::atof(argv[4]), (float)std::atof(argv[5]), (float)std::atof(argv[6]),
                  (float)std::atof(argv[7]), (float)std::atof(argv[8]), (float)std::atof(argv[9]), (float)std::atof(argv[10]),
                  argc > 11 ? std::atof(argv[11]) : 4.0);
   std::printf("plate node OUT.wav HZ POSITION HARDNESS CRASH DOME DECAY DAMP VELOCITY [SECONDS]\n");
   std::printf("plate bench | check | render OUT.wav FORCE [MODES] [BASEHZ]\n");
   return 2;
}
