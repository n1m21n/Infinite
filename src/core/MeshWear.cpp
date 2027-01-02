#include "MeshWear.h"
#include "TriBvh.h"
#include "nodes/SimThreads.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace MeshWear
{
   using namespace tribvh;

   // splitmix64: the weld keys are small integers, which a plain xor-multiply hash folds onto each other.
   inline unsigned long long Mix(unsigned long long x)
   {
      x += 0x9E3779B97F4A7C15ull;
      x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
      x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
      return x ^ (x >> 31);
   }

   std::vector<float> Bake(const float* pos, size_t stride, size_t nv, const unsigned int* idx, size_t ni)
   {
      std::vector<float> out;
      const size_t nt = ni / 3;
      if (nv == 0 || nt == 0)
         return out;
      auto P = [&](size_t i) { const float* q = pos + i * stride; return V3{ q[0], q[1], q[2] }; };
      V3 lo = P(0), hi = lo;
      for (size_t i = 1; i < nv; i++)
      {
         const V3 p = P(i);
         lo = { std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z) };
         hi = { std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z) };
      }
      // Bounding radius: the farthest vertex from the box centre (a sphere's own radius).
      const V3 mid = (lo + hi) * 0.5f;
      float r2 = 0.0f;
      for (size_t i = 0; i < nv; i++)
      {
         const V3 d = P(i) - mid;
         r2 = std::max(r2, Dot(d, d));
      }
      const float radius = std::sqrt(r2);
      if (!(radius > 1e-12f))
         return std::vector<float>(nv * 2, 0.0f);

      // Weld by position (a grid 1e-5 of the radius) using a flat open-addressing table.
      const float q = 1.0f / (radius * 1e-5f);
      size_t cap = 16;
      while (cap < nv * 2) cap <<= 1;
      const size_t mask = cap - 1;
      struct WeldSlot { unsigned long long h = 0; unsigned id = UINT32_MAX; };
      std::vector<WeldSlot> ids(cap);
      std::vector<unsigned> weld(nv);
      unsigned nextId = 0;
      for (size_t i = 0; i < nv; i++)
      {
         const V3 p = P(i);
         unsigned long long h = 0;
         h = Mix(h ^ Mix((unsigned long long)(long long)std::llround(p.x * q)));
         h = Mix(h ^ Mix((unsigned long long)(long long)std::llround(p.y * q)));
         h = Mix(h ^ Mix((unsigned long long)(long long)std::llround(p.z * q)));
         size_t slot = (size_t)h & mask;
         while (true)
         {
            WeldSlot& s = ids[slot];
            if (s.id == UINT32_MAX)
            {
               s.h = h;
               s.id = nextId;
               weld[i] = nextId++;
               break;
            }
            if (s.h == h)
            {
               weld[i] = s.id;
               break;
            }
            slot = (slot + 1) & mask;
         }
      }
      const size_t w = (size_t)nextId;
      std::vector<V3> wp(w), lap(w), wn(w);
      std::vector<float> area(w, 0.0f);
      for (size_t i = 0; i < nv; i++)
         wp[weld[i]] = P(i);
      // Cotangent Laplacian, barycentric area: K_i = 1/(2A_i) sum (cot a + cot b)(x_i - x_j) = 2 H n.
      for (size_t t = 0; t < nt; t++)
      {
         const unsigned v[3] = { weld[idx[t * 3]], weld[idx[t * 3 + 1]], weld[idx[t * 3 + 2]] };
         if (v[0] == v[1] || v[1] == v[2] || v[0] == v[2])
            continue;
         const V3 c = Cross(wp[v[1]] - wp[v[0]], wp[v[2]] - wp[v[0]]);
         const float a2 = std::sqrt(Dot(c, c)); // twice the area
         if (a2 < 1e-20f)
            continue;
         for (int k = 0; k < 3; k++)
         {
            area[v[k]] += a2 / 6.0f;
            wn[v[k]] = wn[v[k]] + c; // area-weighted face normal
            // The angle at k faces edge (k+1, k+2): its cotangent weights that edge.
            const unsigned o = v[k], i = v[(k + 1) % 3], j = v[(k + 2) % 3];
            const V3 ea = wp[i] - wp[o], eb = wp[j] - wp[o];
            const float cot = Dot(ea, eb) / a2;
            const V3 d = (wp[i] - wp[j]) * cot;
            lap[i] = lap[i] + d;
            lap[j] = lap[j] - d;
         }
      }
      std::vector<float> curv(w, 0.0f), cav(w, 0.0f);
      for (size_t i = 0; i < w; i++)
      {
         wn[i] = Norm(wn[i]);
         if (area[i] > 1e-20f)
            curv[i] = Dot(lap[i], wn[i]) / (4.0f * area[i]) * radius; // H = K.n / 2, K = lap / (2A)
      }

      // Cavity: 16 cosine rays per welded vertex, short (5 % of the radius), any hit counts.
      Bvh bvh;
      bvh.Build(pos, stride, idx, ni);
      const float reach = 0.05f * radius, eps = radius * 1e-4f;
      constexpr int kRays = 16;

      // Precompute the 16 canonical cosine-weighted hemisphere directions once
      // (eliminates 16x fmod/sqrt/cos/sin/Norm per vertex inside the ray loop).
      float hx[kRays], hy[kRays], hz[kRays];
      for (int s = 0; s < kRays; s++)
      {
         const float u1 = ((float)s + 0.5f) / (float)kRays;
         unsigned b = (unsigned)s;
         b = (b << 16u) | (b >> 16u);
         b = ((b & 0x55555555u) << 1u) | ((b & 0xAAAAAAAAu) >> 1u);
         b = ((b & 0x33333333u) << 2u) | ((b & 0xCCCCCCCCu) >> 2u);
         b = ((b & 0x0F0F0F0Fu) << 4u) | ((b & 0xF0F0F0F0u) >> 4u);
         b = ((b & 0x00FF00FFu) << 8u) | ((b & 0xFF00FF00u) >> 8u);
         const float phi = 6.2831853f * ((float)b * 2.3283064e-10f);
         const float r = std::sqrt(u1);
         hx[s] = r * std::cos(phi);
         hy[s] = r * std::sin(phi);
         hz[s] = std::sqrt(std::max(0.0f, 1.0f - u1));
      }

      auto shade = [&](size_t a, size_t b) {
         for (size_t i = a; i < b; i++)
         {
            const V3 n = wn[i];
            const V3 orig = wp[i] + n * eps;
            const V3 up = std::fabs(n.y) < 0.99f ? V3{ 0, 1, 0 } : V3{ 1, 0, 0 };
            const V3 t = Norm(Cross(up, n));
            const V3 bt = Cross(n, t);
            const float turn = (float)(((unsigned)i * 2654435769u) >> 8) / 16777216.0f;
            const float ang = 6.2831853f * turn;
            const float ct = std::cos(ang), st = std::sin(ang);
            const V3 tRot = t * ct + bt * st;
            const V3 btRot = bt * ct - t * st;

            int hit = 0;
            for (int s = 0; s < kRays; s++)
            {
               const V3 dir = tRot * hx[s] + btRot * hy[s] + n * hz[s];
               if (bvh.Cast(orig, dir, reach, true) < reach)
                  hit++;
            }
            cav[i] = (float)hit / kRays;
         }
      };
      SimThreads::ParallelFor(w, 256, shade);

      out.resize(nv * 2);
      for (size_t i = 0; i < nv; i++)
      {
         out[i * 2] = curv[weld[i]];
         out[i * 2 + 1] = cav[weld[i]];
      }
      return out;
   }

   std::vector<float> Stream(const float* pos, size_t stride, size_t nv, const unsigned int* idx, size_t ni, bool bake,
                             const std::vector<float>& mask)
   {
      const std::vector<float> w = bake ? Bake(pos, stride, nv, idx, ni) : std::vector<float>();
      const bool hasW = w.size() == nv * 2, hasM = mask.size() == nv;
      std::vector<float> out(nv * 3, 0.0f);
      for (size_t i = 0; i < nv; i++)
      {
         if (hasW) { out[i * 3] = w[i * 2]; out[i * 3 + 1] = w[i * 2 + 1]; }
         if (hasM) out[i * 3 + 2] = mask[i];
      }
      return out;
   }
}
