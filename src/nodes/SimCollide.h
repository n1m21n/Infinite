#pragma once

#include <vector>

#include "nodes/SimCompute.h"
#include "nodes/SimShared.h"
#include "nodes/SimSharedBegin.h"

// A mesh the simulations bump into: a grid whose points each know the triangle
// nearest to them, so a query tests at most eight triangles, exactly.
SIM_SHARED(kColliderSource,
   struct ColliderP
   {
      enum { kSimConstants = 1 };
      float4 lo;      /* w: cell size */
      int4 size;      /* w: triangles */
      int step;
      int pad0;
      int pad1;
      int pad2;
   };
   struct ColliderHit { float3 normal; float dist; float side; int found; };

   inline float3 closestOnTriangle(float3 p, float3 a, float3 b, float3 c)
   {
      const float3 ab = b - a;
      const float3 ac = c - a;
      const float3 ap = p - a;
      const float d1 = dot(ab, ap);
      const float d2 = dot(ac, ap);
      if (d1 <= 0.0f && d2 <= 0.0f)
         return a;
      const float3 bp = p - b;
      const float d3 = dot(ab, bp);
      const float d4 = dot(ac, bp);
      if (d3 >= 0.0f && d4 <= d3)
         return b;
      const float vc = d1 * d4 - d3 * d2;
      if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
         return a + ab * (d1 / (d1 - d3));
      const float3 cp = p - c;
      const float d5 = dot(ab, cp);
      const float d6 = dot(ac, cp);
      if (d6 >= 0.0f && d5 <= d6)
         return c;
      const float vb = d5 * d2 - d1 * d6;
      if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
         return a + ac * (d2 / (d2 - d6));
      const float va = d3 * d6 - d5 * d4;
      if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
         return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
      const float denom = 1.0f / (va + vb + vc);
      return a + ab * (vb * denom) + ac * (vc * denom);
   }
   inline float3 colliderGridPoint(constant ColliderP& g, int x, int y, int z)
   {
      return xyz(g.lo) + float3((float)x, (float)y, (float)z) * g.lo.w;
   }
   inline float colliderDist(const device float4* tris, uint t, float3 p)
   {
      return length(p - closestOnTriangle(p, xyz(tris[t * 4]), xyz(tris[t * 4 + 1]), xyz(tris[t * 4 + 2])));
   }
   /* The nearest triangle around p. Where an edge or corner is nearest several faces tie; the one p
      stands most squarely over tells inside from outside. */
   inline ColliderHit colliderNear(const device float4* tris, const device uint* gridTri, const device float* gridDist,
                                   constant ColliderP& g, float3 p, float gap, float reach)
   {
      ColliderHit hit;
      hit.normal = float3(0.0f);
      hit.dist = 1e30f;
      hit.side = 0.0f;
      hit.found = 0;
      if (g.size.w == 0)
         return hit;
      const float3 f = (p - xyz(g.lo)) / g.lo.w;
      if (!(f.x >= 0.0f && f.y >= 0.0f && f.z >= 0.0f))
         return hit;
      const int3 c = int3(f);
      if (c.x >= g.size.x - 1 || c.y >= g.size.y - 1 || c.z >= g.size.z - 1)
         return hit;
      const int near = (int)(f.x + 0.5f) + g.size.x * ((int)(f.y + 0.5f) + g.size.y * (int)(f.z + 0.5f));
      const float d = gridDist[near];
      if (d > gap + g.lo.w * 0.9f || d < -(reach + g.lo.w * 0.9f))
         return hit;
      uint last = 0xffffffffu;
      uint best = 0xffffffffu;
      for (int i = 0; i < 8; i++)
      {
         const uint t = gridTri[(c.x + (i & 1)) + g.size.x * ((c.y + ((i >> 1) & 1)) + g.size.y * (c.z + (i >> 2)))];
         if (t == last || t == best || t == 0xffffffffu)
            continue;
         last = t;
         const float3 off = p - closestOnTriangle(p, xyz(tris[t * 4]), xyz(tris[t * 4 + 1]), xyz(tris[t * 4 + 2]));
         const float dist = length(off);
         const float3 n = xyz(tris[t * 4 + 3]);
         const float side = dot(off, n);
         const bool tie = fabs(dist - hit.dist) <= 1e-4f * g.lo.w;
         if (tie ? fabs(side) > fabs(hit.side) : dist < hit.dist)
         {
            hit.dist = dist;
            hit.side = side;
            hit.normal = n;
            hit.found = 1;
            best = t;
         }
      }
      return hit;
   }

   kernel void colliderClear(device uint* seed [[buffer(0)]], device uint* tri [[buffer(1)]], uint id [[thread_position_in_grid]])
   {
      seed[id] = 0xffffffffu;
      tri[id] = 0xffffffffu;
   }
   /* Each triangle marks the grid points beside it: first the distance, then (pass 1) who holds it. */
   kernel void colliderSeed(const device float4* tris [[buffer(0)]], device atomic_uint* seed [[buffer(1)]],
                            device atomic_uint* tri [[buffer(2)]], constant ColliderP& g [[buffer(3)]],
                            uint id [[thread_position_in_grid]])
   {
      const float3 a = (xyz(tris[id * 4]) - xyz(g.lo)) / g.lo.w;
      const float3 b = (xyz(tris[id * 4 + 1]) - xyz(g.lo)) / g.lo.w;
      const float3 c = (xyz(tris[id * 4 + 2]) - xyz(g.lo)) / g.lo.w;
      const int x0 = max(0, (int)min(a.x, min(b.x, c.x)));
      const int y0 = max(0, (int)min(a.y, min(b.y, c.y)));
      const int z0 = max(0, (int)min(a.z, min(b.z, c.z)));
      const int x1 = min(g.size.x - 1, (int)max(a.x, max(b.x, c.x)) + 1);
      const int y1 = min(g.size.y - 1, (int)max(a.y, max(b.y, c.y)) + 1);
      const int z1 = min(g.size.z - 1, (int)max(a.z, max(b.z, c.z)) + 1);
      const float3 n = xyz(tris[id * 4 + 3]);
      const float3 corner = xyz(tris[id * 4]);
      for (int z = z0; z <= z1; z++)
         for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++)
            {
               const float3 p = colliderGridPoint(g, x, y, z);
               if (fabs(dot(p - corner, n)) > g.lo.w * 1.75f)
                  continue;
               const float d = colliderDist(tris, id, p) / g.lo.w;
               if (d > 1.75f)
                  continue;
               const uint q = (uint)(d * 1048576.0f);
               const int at = x + g.size.x * (y + g.size.y * z);
               if (g.step == 0)
                  atomic_fetch_min_explicit(&seed[at], q, memory_order_relaxed);
               else if (atomic_load_explicit(&seed[at], memory_order_relaxed) == q)
                  atomic_fetch_min_explicit(&tri[at], id, memory_order_relaxed);
            }
   }
   kernel void colliderSpread(const device float4* tris [[buffer(0)]], const device uint* from [[buffer(1)]],
                              device uint* to [[buffer(2)]], device float* dist [[buffer(3)]],
                              constant ColliderP& g [[buffer(4)]], uint id [[thread_position_in_grid]])
   {
      const int x = (int)id % g.size.x;
      const int y = ((int)id / g.size.x) % g.size.y;
      const int z = (int)id / (g.size.x * g.size.y);
      const float3 p = colliderGridPoint(g, x, y, z);
      uint best = from[id];
      float bestD = best == 0xffffffffu ? 1e30f : colliderDist(tris, best, p);
      for (int i = 0; i < 27; i++)
      {
         const int nx = x + (i % 3 - 1) * g.step;
         const int ny = y + ((i / 3) % 3 - 1) * g.step;
         const int nz = z + (i / 9 - 1) * g.step;
         if (nx < 0 || ny < 0 || nz < 0 || nx >= g.size.x || ny >= g.size.y || nz >= g.size.z)
            continue;
         const uint t = from[nx + g.size.x * (ny + g.size.y * nz)];
         if (t == best || t == 0xffffffffu)
            continue;
         const float d = colliderDist(tris, t, p);
         const float slack = 1e-4f * g.lo.w;
         const float3 n = xyz(tris[t * 4 + 3]);
         bool take = d < bestD - slack;
         if (!take && d < bestD + slack && best != 0xffffffffu)
            take = fabs(dot(p - xyz(tris[t * 4]), n)) > fabs(dot(p - xyz(tris[best * 4]), xyz(tris[best * 4 + 3]))) + slack;
         if (take)
         {
            best = t;
            bestD = d;
         }
      }
      to[id] = best;
      if (best == 0xffffffffu)
         dist[id] = 1e30f;
      else
         dist[id] = dot(p - xyz(tris[best * 4]), xyz(tris[best * 4 + 3])) < 0.0f ? -bestD : bestD;
   }
)
#include "nodes/SimSharedEnd.h"

class SimCollider
{
public:
   // 9 floats a triangle and its unit normal. `gap`: how far outside a query matters; `reach`: how deep inside.
   void Build(const std::vector<float>& tris, const std::vector<float>& normals, float gap, float reach, int cells = 64);
   bool Active() const { return mP.size.w > 0; }
   const simshared::ColliderP& Params() const { return mP; }
   const simc::Buffer& Tris() const { return mTris; }
   const simc::Buffer& GridTri() const { return mTri[0]; }
   const simc::Buffer& GridDist() const { return mDist; }
   SimCollider();

private:
   simshared::ColliderP mP;
   simc::Buffer mTris, mSeed, mTri[2], mDist;
};
