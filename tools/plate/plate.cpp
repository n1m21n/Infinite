// The domed plate kernel on its own: cost, stability, and the Cymbal node's hit.
//
//   g++ -std=c++17 -O3 -I src tools/plate/plate.cpp -o plate
//   ./plate bench            CPU per voice against mode count, at 48 kHz
//   ./plate check            frequencies, energy and stability checks (exit 1 on failure)
//   ./plate node OUT.wav HZ POSITION HARDNESS CRASH DOME DECAY DAMP VELOCITY [SECONDS]

#include "audio/dsp/DomeKernel.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace DomeDsp;

namespace
{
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
   Config c;
   c.dome = kNodeDomeMost * std::lround(std::clamp(dome, 0.0f, 1.0f) * 20.0f) / 20.0;
   c.modes = kNodeModes;
   c.prune = kNodePrune;
   Shell s;
   s.Build(c);
   auto p = std::make_unique<Dome>();
   p->Setup(&s, 48000.0);
   p->Tune(hz, decay, NodeT60High(decay, damp), 20000.0);
   std::vector<float> pl((size_t)kMaxModes), pr((size_t)kMaxModes);
   p->Pickup(pl.data(), kPickLr, kPickLa);
   p->Pickup(pr.data(), kPickRr, kPickRa);
   const Strike hit = NodeStrike(hardness, crash, velocity);
   p->Hit(hit.force, hit.ms, StrikeRadius(position), kStrikeAngle);
   std::vector<float> out((size_t)(seconds * 48000.0));
   const float gain = NodeLevel(hardness) * OutputGain(MaxForce(crash)) * 0.8f;
   Radiation airL, airR;
   airL.Tune(kAirCorner * hz, 48000.0);
   airR.Tune(kAirCorner * hz, 48000.0);
   for (float& v : out)
   {
      float l, r;
      p->Step(pl.data(), pr.data(), l, r);
      v = 0.5f * (airL.Process(l) + airR.Process(r)) * gain;
   }
   Wav(path, out, 48000, false);
   return 0;
}

// The domed plate: does it agree with published free-plate values, keep its energy, survive any
// hit, and what does it cost.
int Check()
{
   int failed = 0;
   auto check = [&](bool ok, const char* what, double value)
   {
      std::printf("%s  %-52s %g\n", ok ? "ok  " : "FAIL", what, value);
      failed += !ok;
   };
   {
      // Flat, free rim, nu = 0.33: lambda^2 as tabulated by Leissa.
      Config c;
      c.dome = 0.0;
      c.modes = 40;
      Shell s;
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
      Config c;
      c.dome = dome;
      c.modes = 100;
      Shell s;
      s.Build(c);
      auto d = std::make_unique<Dome>();
      std::vector<float> pl((size_t)kMaxModes);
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

int Bench()
{
   std::printf("modes  couplings  build s   %%core (2 s after a hard hit)\n");
   for (int want : { 60, 80, 90, 100, 120 })
   {
      Config c;
      c.dome = 8.0;
      c.modes = want;
      c.prune = 0.02;
      const auto b0 = std::chrono::steady_clock::now();
      Shell s;
      s.Build(c);
      const double build = std::chrono::duration<double>(std::chrono::steady_clock::now() - b0).count();
      auto d = std::make_unique<Dome>();
      std::vector<float> pl((size_t)kMaxModes);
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
   if (mode == "node" && argc > 10)
      return Node(argv[2], (float)std::atof(argv[3]), (float)std::atof(argv[4]), (float)std::atof(argv[5]), (float)std::atof(argv[6]),
                  (float)std::atof(argv[7]), (float)std::atof(argv[8]), (float)std::atof(argv[9]), (float)std::atof(argv[10]),
                  argc > 11 ? std::atof(argv[11]) : 4.0);
   std::printf("plate node OUT.wav HZ POSITION HARDNESS CRASH DOME DECAY DAMP VELOCITY [SECONDS]\n");
   std::printf("plate bench | check\n");
   return 2;
}
