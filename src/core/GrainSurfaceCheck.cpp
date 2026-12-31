// grain-check: the grain surface (GrainSurface.h) against slow versions of itself. No GPU.
//   grain-check            every check; exit 1 when one fails
//   grain-check --bench    the CPU numbers only
#include "GrainSurface.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace Grain;

namespace
{
int sFails = 0;

void Check(bool ok, const char* what, const char* fmt, double a, double b = 0.0, double c = 0.0)
{
   char detail[200];
   std::snprintf(detail, sizeof(detail), fmt, a, b, c);
   std::printf("GRAINCHECK %s %s: %s\n", ok ? "PASS" : "FAIL", what, detail);
   if (!ok)
      sFails++;
}

void Push(std::vector<float>& t, const float* a, const float* b, const float* c)
{
   for (const float* v : { a, b, c })
      t.insert(t.end(), v, v + 3);
}

// A closed torus (major R, minor r), outward facing.
std::vector<float> Torus(float R, float r, int seg = 160, int ring = 80)
{
   std::vector<float> t;
   auto at = [&](int i, int j, float* p) {
      const float u = 6.2831853f * (float)(i % seg) / seg, v = 6.2831853f * (float)(j % ring) / ring;
      p[0] = (R + r * std::cos(v)) * std::cos(u);
      p[1] = r * std::sin(v);
      p[2] = (R + r * std::cos(v)) * std::sin(u);
   };
   for (int i = 0; i < seg; i++)
      for (int j = 0; j < ring; j++)
      {
         float a[3], b[3], c[3], d[3];
         at(i, j, a);
         at(i + 1, j, b);
         at(i + 1, j + 1, c);
         at(i, j + 1, d);
         Push(t, a, c, b);
         Push(t, a, d, c);
      }
   return t;
}

std::vector<float> Sphere(float r, int seg = 128, int ring = 96)
{
   std::vector<float> t;
   auto at = [&](int i, int j, float* p) {
      const float u = 6.2831853f * (float)(i % seg) / seg, v = 3.14159265f * (float)j / ring;
      p[0] = r * std::sin(v) * std::cos(u);
      p[1] = r * std::cos(v);
      p[2] = r * std::sin(v) * std::sin(u);
   };
   for (int i = 0; i < seg; i++)
      for (int j = 0; j < ring; j++)
      {
         float a[3], b[3], c[3], d[3];
         at(i, j, a);
         at(i + 1, j, b);
         at(i + 1, j + 1, c);
         at(i, j + 1, d);
         if (j > 0)
            Push(t, a, b, c);
         if (j < ring - 1)
            Push(t, a, c, d);
      }
   return t;
}

struct Rng
{
   uint32_t s = 1234567u;
   float Unit()
   {
      s = s * 747796405u + 2891336453u;
      const uint32_t w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
      return (float)(((w >> 22u) ^ w) >> 8u) * (1.0f / 16777216.0f);
   }
};

// Rays from a sphere around the shape toward points near it.
void MakeRay(Rng& rng, float radius, Vec3& o, Vec3& d)
{
   const float z = rng.Unit() * 2.0f - 1.0f, a = rng.Unit() * 6.2831853f, s = std::sqrt(1.0f - z * z);
   o = { radius * s * std::cos(a), radius * z, radius * s * std::sin(a) };
   const Vec3 aim = { (rng.Unit() - 0.5f) * 1.6f, (rng.Unit() - 0.5f) * 1.2f, (rng.Unit() - 0.5f) * 1.6f };
   d = { aim.x - o.x, aim.y - o.y, aim.z - o.z };
   const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
   d = { d.x / len, d.y / len, d.z / len };
}

struct Compare
{
   int rays = 0, both = 0, hitMiss = 0, far = 0;
   double median = 0.0, p99 = 0.0, fastSteps = 0.0, bruteSteps = 0.0;
};

// Depth errors in grain lengths. direct: the reference sums the noise instead of reading the cache.
Compare Versus(const Field& fd, const Distance& mean, const Noise& noise, int rays, bool direct)
{
   Compare c;
   c.rays = rays;
   Rng rng;
   std::vector<float> err;
   for (int i = 0; i < rays; i++)
   {
      Vec3 o, d;
      MakeRay(rng, 3.0f, o, d);
      const Hit a = Trace(fd, mean, noise, o, d, 0.0f, 10.0f);
      const Hit b = TraceBrute(fd, mean, noise, o, d, 0.0f, 10.0f, direct);
      c.fastSteps += a.steps;
      c.bruteSteps += b.steps;
      if (a.hit != b.hit)
         c.hitMiss++;
      else if (a.hit)
      {
         c.both++;
         const float e = std::fabs(a.t - b.t) / fd.ell;
         err.push_back(e);
         if (e > 0.5f)
            c.far++;
      }
   }
   std::sort(err.begin(), err.end());
   if (!err.empty())
   {
      c.median = err[err.size() / 2];
      c.p99 = err[(err.size() * 99) / 100];
   }
   c.fastSteps /= rays;
   c.bruteSteps /= rays;
   return c;
}

double Ms(std::chrono::steady_clock::time_point t0)
{
   return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
} // namespace

int main(int argc, char** argv)
{
   const bool benchOnly = argc > 1 && std::strcmp(argv[1], "--bench") == 0;
   auto t0 = std::chrono::steady_clock::now();
   Noise noise;
   noise.Build(1);
   const double noiseMs = Ms(t0);
   t0 = std::chrono::steady_clock::now();
   Distance torus;
   torus.Build(Torus(0.75f, 0.32f), 160);
   const double sdfMs = Ms(t0);
   std::printf("GRAINCHECK build: noise %d^3 in %.0f ms (%zu impulses), distance %dx%dx%d of 25600 triangles in %.0f ms\n",
               kNoiseSide, noiseMs, noise.impulses.size(), torus.nx, torus.ny, torus.nz, sdfMs);

   if (!benchOnly)
   {
      // 1. The noise: unit variance, correlation exp(-d^2 / (2 l^2)).
      Rng rng;
      double m = 0, v = 0, cov[3] = { 0, 0, 0 };
      const float lag[3] = { 0.5f, 1.0f, 2.0f };
      const int n = 200000;
      for (int i = 0; i < n; i++)
      {
         const float x = rng.Unit() * kNoiseSide, y = rng.Unit() * kNoiseSide, z = rng.Unit() * kNoiseSide;
         const float a = noise.Cached(x, y, z);
         m += a;
         v += (double)a * a;
         for (int k = 0; k < 3; k++)
            cov[k] += a * noise.Cached(x + lag[k] * kNoiseKappa, y, z);
      }
      m /= n;
      v = v / n - m * m;
      Check(std::fabs(m) < 0.05, "noise mean", "%.4f", m);
      Check(std::fabs(v - 1.0) < 0.1, "noise variance", "%.4f (want 1)", v);
      for (int k = 0; k < 3; k++)
      {
         const double got = (cov[k] / n - m * m) / v, want = std::exp(-0.5 * lag[k] * lag[k]);
         Check(std::fabs(got - want) < 0.08, "noise correlation", "at %.1f grain lengths %.3f (Gaussian %.3f)", lag[k], got, want);
      }
      // The cache against the sum it caches.
      double worst = 0, rms = 0;
      for (int i = 0; i < 2000; i++)
      {
         const float x = rng.Unit() * kNoiseSide, y = rng.Unit() * kNoiseSide, z = rng.Unit() * kNoiseSide;
         const double e = noise.Cached(x, y, z) - noise.Direct(x, y, z);
         rms += e * e;
         worst = std::max(worst, std::fabs(e));
      }
      rms = std::sqrt(rms / 2000);
      Check(rms < 0.08 && worst < 0.35, "noise cache vs direct sum", "rms %.3f, worst %.3f (noise deviation 1)", rms, worst);

      // 2. The mean distance field against a sphere's and a box of triangles' true distance.
      Distance ball;
      ball.Build(Sphere(0.9f), 128);
      double sdfWorst = 0;
      int wrongSign = 0;
      for (int i = 0; i < 20000; i++)
      {
         const float x = rng.Unit() * 2.6f - 1.3f, y = rng.Unit() * 2.6f - 1.3f, z = rng.Unit() * 2.6f - 1.3f;
         const float want = std::sqrt(x * x + y * y + z * z) - 0.9f;
         const float got = ball.Sample(x, y, z);
         // Outside the grid the value is a lower bound, not the distance.
         if (std::max({ std::fabs(x), std::fabs(y), std::fabs(z) }) < 1.0f)
            sdfWorst = std::max(sdfWorst, (double)std::fabs(got - want));
         else if (got > want + 0.01f)
            wrongSign++;
         if (std::fabs(want) > ball.h && (got < 0) != (want < 0))
            wrongSign++;
      }
      Check(sdfWorst < ball.h * 0.5, "distance field, sphere", "worst %.4f, voxel %.4f", sdfWorst, ball.h);
      Check(wrongSign == 0, "distance field sign and bound", "%.0f wrong of 20000", wrongSign);

      // 3. With no noise the surface is the shape.
      {
         Knobs k;
         k.crumble = 0.0f;
         k.rough = 0.0f;
         const Field fd = MakeField(k, ball, noise);
         double worstT = 0;
         int missed = 0;
         for (int i = 0; i < 2000; i++)
         {
            const float x = (rng.Unit() - 0.5f) * 1.2f, y = (rng.Unit() - 0.5f) * 1.2f;
            const Hit h = Trace(fd, ball, noise, { x, y, 3.0f }, { 0, 0, -1 }, 0.0f, 10.0f);
            const float want = 3.0f - std::sqrt(std::max(0.0f, 0.81f - x * x - y * y));
            if (x * x + y * y < 0.75f)
            {
               if (!h.hit)
                  missed++;
               else
                  worstT = std::max(worstT, (double)std::fabs(h.t - want));
            }
         }
         Check(missed == 0 && worstT < ball.h, "no crumble is the shape", "missed %.0f, worst depth %.4f (voxel %.4f)", missed, worstT, ball.h);
      }
   }

   // 4. The fast tracer against fixed steps of grain / 32, over the regimes.
   struct Case
   {
      const char* name;
      Knobs k;
   };
   std::vector<Case> cases;
   auto add = [&](const char* name, float crumble, float scatter, float thin, float rough, float fine, float fall, int from, float grain) {
      Knobs k;
      k.crumble = crumble;
      k.scatter = scatter;
      k.thin = thin;
      k.rough = rough;
      k.fine = fine;
      k.fall = fall;
      k.from = from;
      k.grain = grain;
      cases.push_back({ name, k });
   };
   add("whole, rough", 0.0f, 0.05f, 1.1f, 0.012f, 0.0f, 0.0f, kTop, 0.03f);
   add("half crumbled", 0.5f, 0.06f, 1.1f, 0.004f, 0.0f, 0.0f, kTop, 0.03f);
   add("all loose", 1.0f, 0.06f, 1.4f, 0.004f, 0.0f, 0.0f, kTop, 0.03f);
   add("fine grains, sag", 0.6f, 0.05f, 1.1f, 0.004f, 0.7f, 0.15f, kRight, 0.025f);
   add("from outside, small grain", 0.6f, 0.04f, 0.9f, 0.004f, 0.0f, 0.0f, kOutside, 0.015f);

   for (const Case& cs : cases)
   {
      const Field fd = MakeField(cs.k, torus, noise);
      const int rays = benchOnly ? 200 : 2000;
      const Compare c = Versus(fd, torus, noise, rays, false);
      if (!benchOnly)
      {
         const double miss = 100.0 * c.hitMiss / c.rays, off = c.both ? 100.0 * c.far / c.both : 0.0;
         std::printf("GRAINCHECK case %-26s: %d rays, %d hit, steps %.0f against %.0f\n", cs.name, c.rays, c.both, c.fastSteps, c.bruteSteps);
         Check(c.both > c.rays / 5, "rays reach the shape", "%.0f hits of %.0f", c.both, c.rays);
         Check(miss < 1.0, "hit or miss agrees with brute force", "%.2f%% differ", miss);
         Check(c.median < 0.01 && off < 1.5, "depth agrees with brute force", "median %.4f grains, %.2f%% off by over half a grain", c.median, off);
      }
      t0 = std::chrono::steady_clock::now();
      Rng rng;
      const int timed = 20000;
      for (int i = 0; i < timed; i++)
      {
         Vec3 o, d;
         MakeRay(rng, 3.0f, o, d);
         Trace(fd, torus, noise, o, d, 0.0f, 10.0f);
      }
      std::printf("GRAINCHECK speed %-26s: %.2f us per camera ray on one CPU core\n", cs.name, Ms(t0) * 1000.0 / timed);
   }

   // 5. The whole method against the direct sum (no noise cache anywhere), the reference of the paper's kind.
   if (!benchOnly)
   {
      Distance small;
      small.Build(Torus(0.75f, 0.32f, 96, 48), 96);
      Knobs k;
      k.grain = 0.06f;
      k.crumble = 0.55f;
      const Field fd = MakeField(k, small, noise);
      // The direct sum visits every impulse, so only those near the rays' grain are kept fast by
      // using few rays.
      const Compare c = Versus(fd, small, noise, 40, true);
      std::printf("GRAINCHECK direct: %d rays, %d both hit, %d hit/miss differ, median %.3f grains, p99 %.3f\n", c.rays,
                  c.both, c.hitMiss, c.median, c.p99);
      Check(c.hitMiss <= 3 && c.median < 0.08, "cached surface against the uncached one", "%.0f of 40 differ, median %.3f grains", c.hitMiss, c.median);
   }

   std::printf("GRAINCHECK %s (%d failed)\n", sFails ? "FAILED" : "OK", sFails);
   return sFails ? 1 : 0;
}
