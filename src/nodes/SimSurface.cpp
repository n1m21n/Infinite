#include "nodes/SimSurface.h"

#include <algorithm>
#include <cmath>

#include "nodes/SimShared.h"
#include "nodes/SimThreads.h"

#include "nodes/SimSharedBegin.h"

SIM_SHARED(kSurfaceSource,
   struct SurfaceP
   {
      enum { kSimConstants = 1 };
      int4 n;          /* grid points; w: points outside the box on each side */
      float scale;     /* grid points per simulation cell */
      float reach;     /* in grid points */
      float radius;
      int flat;
   };
   inline int surfaceAt(int4 n, int x, int y, int z) { return x + n.x * (y + n.y * z); }

   kernel void surfaceClear(device int* sum [[buffer(0)]], uint id [[thread_position_in_grid]]) { sum[id] = 0; }
   /* Every particle adds its weight and its weighted offset to the points around it. */
   kernel void surfaceSplat(const device float4* pos [[buffer(0)]], device atomic_int* sum [[buffer(1)]],
                            constant SurfaceP& c [[buffer(2)]], uint id [[thread_position_in_grid]])
   {
      const float4 q = pos[id];
      if (!(q.w > 0.0f))
         return;
      const float3 p = xyz(q) * c.scale + float3((float)c.n.w);
      const int3 lo = int3(floor(p - float3(c.reach))) + int3(1, 1, 1);
      const int3 hi = int3(floor(p + float3(c.reach)));
      for (int z = max(0, lo.z); z <= min(c.n.z - 1, hi.z); z++)
         for (int y = max(0, lo.y); y <= min(c.n.y - 1, hi.y); y++)
            for (int x = max(0, lo.x); x <= min(c.n.x - 1, hi.x); x++)
            {
               const float3 d = (p - float3((float)x, (float)y, (float)z)) / c.reach;
               const float t = 1.0f - dot(d, d);
               if (t <= 0.0f)
                  continue;
               const float w = t * t * t * 65536.0f;
               const int at = surfaceAt(c.n, x, y, z) * 4;
               atomic_fetch_add_explicit(&sum[at], (int)(d.x * w), memory_order_relaxed);
               atomic_fetch_add_explicit(&sum[at + 1], (int)(d.y * w), memory_order_relaxed);
               atomic_fetch_add_explicit(&sum[at + 2], (int)(d.z * w), memory_order_relaxed);
               atomic_fetch_add_explicit(&sum[at + 3], (int)w, memory_order_relaxed);
            }
   }
   /* Distance to the blended middle of the particles nearby, below zero inside. */
   kernel void surfaceField(const device int* sum [[buffer(0)]], device float* f [[buffer(1)]],
                            constant SurfaceP& c [[buffer(2)]], uint id [[thread_position_in_grid]])
   {
      const int at = (int)id * 4;
      f[id] = c.reach - c.radius;
      if (sum[at + 3] > 0)
         f[id] = length(float3((float)sum[at], (float)sum[at + 1], (float)sum[at + 2])) / (float)sum[at + 3] * c.reach - c.radius;
   }
   inline float surfaceRead(const device float* f, constant SurfaceP& c, int x, int y, int z)
   {
      const int edge = c.flat != 0 ? c.n.w : 0;
      return f[surfaceAt(c.n, clamp(x, edge, c.n.x - 1 - edge), clamp(y, edge, c.n.y - 1 - edge), clamp(z, edge, c.n.z - 1 - edge))];
   }
   kernel void surfaceSmooth(const device float* from [[buffer(0)]], device float* to [[buffer(1)]],
                             constant SurfaceP& c [[buffer(2)]], uint id [[thread_position_in_grid]])
   {
      const int x = (int)id % c.n.x;
      const int y = ((int)id / c.n.x) % c.n.y;
      const int z = (int)id / (c.n.x * c.n.y);
      const float around = surfaceRead(from, c, x - 1, y, z) + surfaceRead(from, c, x + 1, y, z) + surfaceRead(from, c, x, y - 1, z) +
                           surfaceRead(from, c, x, y + 1, z) + surfaceRead(from, c, x, y, z - 1) + surfaceRead(from, c, x, y, z + 1);
      to[id] = surfaceRead(from, c, x, y, z) * 0.5f + around * (0.5f / 6.0f);
   }
   kernel void surfaceCut(device float* f [[buffer(0)]], constant SurfaceP& c [[buffer(1)]], uint id [[thread_position_in_grid]])
   {
      const int x = (int)id % c.n.x;
      const int y = ((int)id / c.n.x) % c.n.y;
      const int z = (int)id / (c.n.x * c.n.y);
      const int e = c.n.w;
      const int out = max(max(max(e - x, x - (c.n.x - 1 - e)), max(e - y, y - (c.n.y - 1 - e))), max(e - z, z - (c.n.z - 1 - e)));
      f[id] = max(f[id], (float)out - 0.02f);
   }
)
#include "nodes/SimSharedEnd.h"

namespace
{
   using namespace simshared;
   simc::Program gSurface{ kSurfaceSource };
   simc::Kernel kClear = SIM_KERNEL(gSurface, surfaceClear);
   simc::Kernel kSplat = SIM_KERNEL(gSurface, surfaceSplat);
   simc::Kernel kField = SIM_KERNEL(gSurface, surfaceField);
   simc::Kernel kSmooth = SIM_KERNEL(gSurface, surfaceSmooth);
   simc::Kernel kCut = SIM_KERNEL(gSurface, surfaceCut);
   constexpr int kEdge = 2;

   // surfaceSplat for the processor, with plain adds: the planes are shared out, and each is written by one
   // thread only. The sums are whole numbers, so they come out as the kernel's, to the bit.
   void SplatOnCpu(const float4* pos, size_t count, int* sum, const SurfaceP& c)
   {
      const int nz = c.n.z;
      // The particles in order of the first plane each one reaches.
      std::vector<int> first(count, -1), start((size_t)nz + 1, 0), list;
      for (size_t i = 0; i < count; i++)
      {
         const float4 q = pos[i];
         if (!(q.w > 0.0f))
            continue;
         const float z = q.z * c.scale + (float)c.n.w;
         const int lo = std::max(0, (int)std::floor(z - c.reach) + 1);
         if (lo > std::min(nz - 1, (int)std::floor(z + c.reach)))
            continue;
         first[i] = lo;
         start[(size_t)lo + 1]++;
      }
      for (int z = 0; z < nz; z++)
         start[(size_t)z + 1] += start[(size_t)z];
      list.resize((size_t)start[(size_t)nz]);
      std::vector<int> at(start.begin(), start.end());
      for (size_t i = 0; i < count; i++)
         if (first[i] >= 0)
            list[(size_t)at[(size_t)first[i]]++] = (int)i;

      // Slabs of planes with about as many particles each.
      const int slabs = std::max(1, std::min(nz, SimThreads::Threads() * 4));
      std::vector<int> edge((size_t)slabs + 1, nz);
      edge[0] = 0;
      for (int s = 1, z = 0; s < slabs; s++)
      {
         const long long want = (long long)list.size() * s / slabs;
         while (z < nz && start[(size_t)z] < want)
            z++;
         edge[(size_t)s] = z;
      }
      const int span = (int)std::floor(2.0f * c.reach) + 1;   // planes one particle can touch
      SimThreads::ParallelFor((size_t)slabs, 1, [&](size_t a, size_t b) {
         const int from = edge[a], to = edge[b];
         if (from >= to)
            return;
         for (int n = start[(size_t)std::max(0, from - span)]; n < start[(size_t)to]; n++)
         {
            const float3 p = xyz(pos[list[(size_t)n]]) * c.scale + float3((float)c.n.w);
            const int3 lo = int3(floor(p - float3(c.reach))) + int3(1, 1, 1);
            const int3 hi = int3(floor(p + float3(c.reach)));
            for (int z = std::max(from, lo.z); z <= std::min(to - 1, hi.z); z++)
               for (int y = std::max(0, lo.y); y <= std::min(c.n.y - 1, hi.y); y++)
                  for (int x = std::max(0, lo.x); x <= std::min(c.n.x - 1, hi.x); x++)
                  {
                     const float3 d = (p - float3((float)x, (float)y, (float)z)) / c.reach;
                     const float t = 1.0f - dot(d, d);
                     if (t <= 0.0f)
                        continue;
                     const float w = t * t * t * 65536.0f;
                     int* cell = sum + (size_t)surfaceAt(c.n, x, y, z) * 4;
                     cell[0] += (int)(d.x * w);
                     cell[1] += (int)(d.y * w);
                     cell[2] += (int)(d.z * w);
                     cell[3] += (int)w;
                  }
         }
      });
   }
}

bool SimSurface::Build(const simc::Buffer& pos, size_t count, const Settings& s, Mesh& out)
{
   out.vertices.clear();
   out.indices.clear();
   if (count == 0)
      return true;
   SurfaceP c;
   const int fine = std::max(1, s.fine);
   const int m[3] = { s.n[0] * fine + 1 + 2 * kEdge, s.n[1] * fine + 1 + 2 * kEdge, s.n[2] * fine + 1 + 2 * kEdge };
   c.n = int4(m[0], m[1], m[2], kEdge);
   c.scale = (float)fine;
   c.reach = (fine == 1 ? 1.5f : 1.25f) * (float)fine;
   c.radius = std::min(s.radius * (float)fine, c.reach * 0.9f);
   c.flat = s.flat ? 1 : 0;
   const size_t points = (size_t)m[0] * m[1] * m[2];
   if (!mSum.Ensure(points * 16) || !mField[0].Ensure(points * 4) || !mField[1].Ensure(points * 4))
      return false;
   simc::Batch b;
   b.Run(kClear, points * 4, { mSum });
   // A shallow box (a flat one) has too few planes to share out, as a particle reaches most of them.
   if (simc::OnGpu() || c.n.z < 3 * ((int)std::floor(2.0f * c.reach) + 1))
      b.Run(kSplat, count, { pos, mSum, c });
   else
      SplatOnCpu(pos.As<float4>(), count, mSum.As<int>(), c);
   b.Run(kField, points, { mSum, mField[0], c });
   int at = 0;
   for (int i = 0; i < std::clamp(s.smooth, 0, 20); i++, at ^= 1)
      b.Run(kSmooth, points, { mField[at], mField[at ^ 1], c });
   if (s.flat)
      b.Run(kCut, points, { mField[at], c });
   b.Commit();
   if (!b.Wait())
      return false;
   Net(mField[at].As<float>(), m, s, out);
   return true;
}

void SimSurface::Net(const float* f, const int* m, const Settings& s, Mesh& out)
{
   const int nx = m[0], ny = m[1], nz = m[2];
   const float step = s.cell / (float)std::max(1, s.fine);
   const size_t row = (size_t)nx, slice = (size_t)nx * ny;
   mIndex.assign(slice * nz, -1);
   if (mVerts.size() < (size_t)nz)
      mVerts.resize((size_t)nz);
   if (mQuads.size() < (size_t)nz)
      mQuads.resize((size_t)nz);
   for (int z = 0; z < nz; z++)
   {
      mVerts[(size_t)z].clear();
      mQuads[(size_t)z].clear();
   }
   auto& verts = mVerts;
   auto& quads = mQuads;
   const size_t corner[8] = { 0, 1, row, row + 1, slice, slice + 1, slice + row, slice + row + 1 };
   static const int kEdges[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
   SimThreads::ParallelFor((size_t)nz - 1, 1, [&](size_t z0, size_t z1) {
      for (size_t z = z0; z < z1; z++)
         for (int y = 0; y < ny - 1; y++)
            for (int x = 0; x < nx - 1; x++)
            {
               const size_t at = (size_t)x + row * y + slice * z;
               float v[8];
               int inside = 0;
               for (int i = 0; i < 8; i++)
               {
                  v[i] = f[at + corner[i]];
                  inside += v[i] < 0.0f;
               }
               if (inside == 0 || inside == 8)
                  continue;
               float p[3] = { 0, 0, 0 };
               int crossings = 0;
               for (const auto& e : kEdges)
               {
                  const float a = v[e[0]], b = v[e[1]];
                  if ((a < 0.0f) == (b < 0.0f))
                     continue;
                  const float t = a / (a - b);
                  for (int k = 0; k < 3; k++)
                     p[k] += (float)((e[0] >> k) & 1) * (1.0f - t) + (float)((e[1] >> k) & 1) * t;
                  crossings++;
               }
               for (float& k : p)
                  k /= (float)crossings;
               // The slope of the blended field across the cell is the way out.
               float g[3];
               for (int k = 0; k < 3; k++)
               {
                  const int a = 1 << k, b = 1 << ((k + 1) % 3), c = 1 << ((k + 2) % 3);
                  const float u = p[(k + 1) % 3], w = p[(k + 2) % 3];
                  g[k] = (v[a] - v[0]) * (1 - u) * (1 - w) + (v[a | b] - v[b]) * u * (1 - w) + (v[a | c] - v[c]) * (1 - u) * w + (v[a | b | c] - v[b | c]) * u * w;
               }
               const float len = std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
               Vertex o;
               o.px = s.lo[0] + ((float)(x - kEdge) + p[0]) * step;
               o.py = s.lo[1] + ((float)(y - kEdge) + p[1]) * step;
               o.pz = s.lo[2] + ((float)((int)z - kEdge) + p[2]) * step;
               o.nx = len > 1e-12f ? g[0] / len : 0.0f;
               o.ny = len > 1e-12f ? g[1] / len : 1.0f;
               o.nz = len > 1e-12f ? g[2] / len : 0.0f;
               o.u = ((float)(x - kEdge) + p[0]) / (float)std::max(1, nx - 1 - 2 * kEdge);
               o.v = ((float)((int)z - kEdge) + p[2]) / (float)std::max(1, nz - 1 - 2 * kEdge);
               mIndex[at] = (int)verts[z].size();
               verts[z].push_back(o);
            }
   });
   mFirst.assign((size_t)nz + 1, 0);
   auto& first = mFirst;
   for (int z = 0; z < nz; z++)
      first[(size_t)z + 1] = first[(size_t)z] + (unsigned int)verts[(size_t)z].size();
   // Each grid edge the skin crosses gets the four cells around it as a quad, facing out.
   const size_t stride[3] = { 1, row, slice };
   SimThreads::ParallelFor((size_t)nz - 1, 1, [&](size_t z0, size_t z1) {
      for (size_t z = std::max<size_t>(1, z0); z < z1; z++)
         for (int y = 1; y < ny - 1; y++)
            for (int x = 1; x < nx - 1; x++)
            {
               const size_t at = (size_t)x + row * y + slice * z;
               const bool in = f[at] < 0.0f;
               for (int k = 0; k < 3; k++)
               {
                  if ((f[at + stride[k]] < 0.0f) == in)
                     continue;
                  const int ka = (k + 1) % 3, kb = (k + 2) % 3;
                  const size_t a = stride[ka], b = stride[kb];
                  const size_t cells[4] = { at - a - b, at - b, at, at - a };
                  const size_t low[4] = { z - (ka == 2) - (kb == 2), z - (kb == 2), z, z - (ka == 2) };
                  unsigned int q[4];
                  bool whole = true;
                  for (int i = 0; i < 4; i++)
                  {
                     whole = whole && mIndex[cells[i]] >= 0;
                     q[i] = first[low[i]] + (unsigned int)std::max(0, mIndex[cells[i]]);
                  }
                  if (!whole)
                     continue;
                  if (!in)
                     std::swap(q[1], q[3]);
                  auto& qz = quads[z];
                  qz.push_back(q[0]); qz.push_back(q[1]); qz.push_back(q[2]);
                  qz.push_back(q[0]); qz.push_back(q[2]); qz.push_back(q[3]);
               }
            }
   });
   size_t total = 0;
   for (int z = 0; z < nz; z++)
      total += quads[(size_t)z].size();
   out.vertices.reserve(first[(size_t)nz]);
   out.indices.reserve(total);
   for (int z = 0; z < nz; z++)
      out.vertices.insert(out.vertices.end(), verts[(size_t)z].begin(), verts[(size_t)z].end());
   for (int z = 0; z < nz; z++)
      out.indices.insert(out.indices.end(), quads[(size_t)z].begin(), quads[(size_t)z].end());
}
