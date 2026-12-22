// walker-check: the shipped gains on the four grounds of docs/plans/3d-goals (G1). Exit 1 if one falls.
#include "core/Walker.h"

#include <chrono>
#include <cmath>
#include <cstdio>

int main()
{
   using namespace Walker;
   const double steep = std::tan(10.0 * 3.14159265358979323846 / 180.0);
   Ground flat, up, down, stairs;
   up.slope = steep, down.slope = -steep;
   stairs.stepRise = 0.10, stairs.steps = 8;
   const struct { const char* name; Ground ground; Push push; double seconds; } cases[] = {
      { "flat", flat, {}, 30 },
      { "up 10 degrees", up, {}, 15 },
      { "down 10 degrees", down, {}, 15 },
      { "stairs of 10 cm", stairs, {}, 15 },
      { "push of 100 N", flat, { 5.0, 0.1, 100.0 }, 15 },
      { "push back of 100 N", flat, { 5.0, 0.1, -100.0 }, 15 },
   };
   int bad = 0;
   for (const auto& c : cases)
   {
      const auto from = std::chrono::steady_clock::now();
      const Report r = Run(Person(), c.ground, c.seconds, c.push);
      const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
      const bool same = Run(Person(), c.ground, c.seconds, c.push).print == r.print;
      const bool ok = !r.fell && same && r.steps > r.lasted;
      bad += !ok;
      std::printf("%-4s %-19s %4.1f s  %.2f m/s  %2.0f steps  foot slide %.1f mm a step  knee %.0f to %.0f  %.0fx real time%s\n", ok ? "ok" : "FAIL",
                  c.name, r.lasted, r.speed, r.steps, 1000.0 * r.slide / std::fmax(1.0, r.steps), r.jointMin[1], r.jointMax[1], r.lasted / took,
                  same ? "" : "  does not repeat");
   }
   std::printf("%s\n", bad == 0 ? "walker-check: all passed" : "walker-check: FAILED");
   return bad != 0;
}
