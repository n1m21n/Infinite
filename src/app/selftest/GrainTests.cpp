// INFINITE_GRAINTEST: the grain surface in the path tracer's shader against core/GrainSurface.cpp (which
// grain-check holds to a brute-force trace), ray by ray, plus the time one sample takes. INFINITE_GRAINTEST_SIZE
// sets the timing resolution (default 512).
#include "app/AppShared.h"
#include "core/Mesh.h"
#include "nodes/Render3DPathTrace.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace app
{
bool RunGrainTest()
{
   const Mesh shape = Primitives::TorusKnot(240, 24, 0.22f, 2, 3);
   std::vector<float> tris;
   for (unsigned int index : shape.indices)
   {
      const Vertex& v = shape.vertices[index];
      tris.insert(tris.end(), { v.px, v.py, v.pz });
   }
   Grain::Distance sdf;
   if (!sdf.Build(tris, 160))
   {
      std::printf("[GRAIN TEST] FAIL: no distance field\n");
      return false;
   }
   const Grain::Noise& noise = Render3DPathTrace::GrainNoise();

   struct Case { const char* name; Grain::Knobs knobs; };
   std::vector<Case> cases(4);
   cases[0].name = "whole rough";
   cases[0].knobs.crumble = 0.0f;
   cases[1].name = "half crumbled";
   cases[1].knobs.from = Grain::kRight;
   cases[2].name = "all loose";
   cases[2].knobs.crumble = 1.0f;
   cases[3].name = "fine grains and sag";
   cases[3].knobs.from = Grain::kOutside;
   cases[3].knobs.fine = 0.5f;
   cases[3].knobs.fall = 0.15f;
   cases[3].knobs.seed = 7;

   const float eye[3] = { 0.6f, 0.9f, 3.6f }, target[3] = { 0.0f, 0.0f, 0.0f }, up[3] = { 0.0f, 1.0f, 0.0f };
   const float fov = 40.0f;
   auto norm = [](float* v) {
      const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
      for (int k = 0; k < 3; k++)
         v[k] /= l;
   };
   float f[3] = { target[0] - eye[0], target[1] - eye[1], target[2] - eye[2] };
   norm(f);
   float r[3] = { f[1] * up[2] - f[2] * up[1], f[2] * up[0] - f[0] * up[2], f[0] * up[1] - f[1] * up[0] };
   norm(r);
   const float u[3] = { r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0] };
   const float tanHalf = std::tan(fov * 0.5f * 3.14159265f / 180.0f);

   const int side = 128;
   const int benchSide = getenv("INFINITE_GRAINTEST_SIZE") ? std::max(64, atoi(getenv("INFINITE_GRAINTEST_SIZE"))) : 512;
   bool all = true;
   for (const Case& c : cases)
   {
      Render3DPathTrace::PtGrain g;
      g.material = 0;
      g.sdfKey = 1;
      g.field = Grain::MakeField(c.knobs, sdf, noise);
      Grain::Bounds(g.field, sdf, g.lo, g.hi);
      Mesh box = Primitives::Cube(1);
      float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
      for (const Vertex& v : box.vertices)
      {
         const float p[3] = { v.px, v.py, v.pz };
         for (int k = 0; k < 3; k++)
         {
            lo[k] = std::min(lo[k], p[k]);
            hi[k] = std::max(hi[k], p[k]);
         }
      }
      for (Vertex& v : box.vertices)
      {
         float* p[3] = { &v.px, &v.py, &v.pz };
         for (int k = 0; k < 3; k++)
            *p[k] = g.lo[k] + (*p[k] - lo[k]) / (hi[k] - lo[k]) * (g.hi[k] - g.lo[k]);
      }
      Bvh::Instance inst;
      inst.blasIndex = 0;
      inst.materialId = 0;
      Render3DPathTrace pt;
      if (!pt.UploadScene({ box }, { inst }, { Render3DPathTrace::PtMaterial() }))
      {
         std::printf("[GRAIN TEST] FAIL: scene upload\n");
         return false;
      }
      pt.SetGrain(g, &sdf);
      pt.SetCameraLookAt(eye, target, up, fov, 1.0f);
      pt.SetWorldColorLinear(0.8f, 0.8f, 0.8f);
      std::vector<float> gpu;
      if (!pt.DebugGrainDepth(side, side, gpu))
      {
         std::printf("[GRAIN TEST] FAIL: the trace shader did not run\n");
         return false;
      }

      int rays = 0, disagree = 0, both = 0, far = 0;
      std::vector<float> diffs;
      for (int y = 0; y < side; y++)
         for (int x = 0; x < side; x++)
         {
            const float cx = ((float)x + 0.5f) / side * 2.0f - 1.0f, cy = ((float)y + 0.5f) / side * 2.0f - 1.0f;
            float d[3];
            for (int k = 0; k < 3; k++)
               d[k] = f[k] + cx * tanHalf * r[k] + cy * tanHalf * u[k];
            norm(d);
            const Grain::Hit cpu = Grain::Trace(g.field, sdf, noise, { eye[0], eye[1], eye[2] }, { d[0], d[1], d[2] }, 1e-4f, 1e30f);
            const float t = gpu[((size_t)y * side + x) * 2];
            const bool gpuHit = t >= 0.0f;
            if (!cpu.hit && !gpuHit)
               continue;
            rays++;
            if (cpu.hit != gpuHit)
               disagree++;
            else
            {
               both++;
               const float e = std::fabs(t - cpu.t) / g.field.ell;
               diffs.push_back(e);
               if (e > 0.5f)
                  far++;
            }
         }
      std::sort(diffs.begin(), diffs.end());
      const float median = diffs.empty() ? 0.0f : diffs[diffs.size() / 2];
      // A sparse cloud is all silhouettes, where a hair's difference turns a hit into a miss.
      const bool ok = rays > 500 && disagree < rays * 0.03f && median < 0.05f && far < both * 0.04f;
      std::printf("[GRAIN TEST] %-20s %s  rays %d  hit/miss differ %.2f %%  median %.4f grains  over half a grain %.2f %%\n",
                  c.name, ok ? "ok  " : "FAIL", rays, rays ? 100.0f * disagree / rays : 0.0f, median,
                  both ? 100.0f * far / both : 0.0f);
      all = all && ok;

      // Time: whole samples at benchSide, 6 bounces under a sun and the grey world.
      Render3DPathTrace::PtLight sun;
      sun.type = 0;
      sun.posOrDir[0] = 0.4f;
      sun.posOrDir[1] = 0.8f;
      sun.posOrDir[2] = 0.45f;
      pt.SetLights({ sun });
      pt.maxBounces = 6;
      pt.ResetAccumulation();
      pt.StepSamples(benchSide, benchSide, 1, false);
      glFinish();
      const auto t0 = std::chrono::steady_clock::now();
      pt.StepSamples(benchSide, benchSide, 4, false);
      glFinish();
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 4.0;
      std::printf("[GRAIN TEST] %-20s %.1f ms per sample at %dx%d\n", c.name, ms, benchSide, benchSide);
   }
   std::printf("[GRAIN TEST] renderer: %s\n", (const char*)glGetString(GL_RENDERER));
   std::printf("GRAINTEST %s\n", all ? "PASS" : "FAIL");
   return all;
}
} // namespace app
