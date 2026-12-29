#include "nodes/LiquidSolver.h"

#include <algorithm>
#include <cmath>

#include "nodes/SimScatter.h"

#include "nodes/SimSharedBegin.h"

SIM_SHARED(kLiquidBase,
   struct LiquidP
   {
      enum { kSimConstants = 1 };
      int4 n;          /* cells, w: closed box */
      float4 lo;       /* w: cell size */
      float4 pull;     /* gravity, cells a second squared */
      float dt;
      float thick;     /* how strongly neighbouring faces drag each other along */
      float spread;    /* how fast crowded cells push apart */
      float omega;
      int colour;
      int pad0;
      int pad1;
      int pad2;
   };
   inline int liqCell(int4 n, int x, int y, int z) { return x + n.x * (y + n.y * z); }
   inline int liqFace(int4 n, int x, int y, int z) { return x + (n.x + 1) * (y + (n.y + 1) * z); }
   inline int3 liqCellAt(int4 n, uint id) { return int3((int)id % n.x, ((int)id / n.x) % n.y, (int)id / (n.x * n.y)); }
   inline int3 liqFaceAt(int4 n, uint id)
   {
      return int3((int)id % (n.x + 1), ((int)id / (n.x + 1)) % (n.y + 1), (int)id / ((n.x + 1) * (n.y + 1)));
   }
   inline bool liqHasFace(int4 n, int3 a, int k)
   {
      return a.x >= 0 && a.y >= 0 && a.z >= 0 && a.x <= n.x && a.y <= n.y && a.z <= n.z &&
             (k == 0 || a.x < n.x) && (k == 1 || a.y < n.y) && (k == 2 || a.z < n.z);
   }
   /* 0 air, 1 solid, 2 liquid; the floor is always solid. */
   inline uint liqKindAt(const device uint* kind, int4 n, int x, int y, int z)
   {
      if (x < 0 || y < 0 || z < 0 || x >= n.x || y >= n.y || z >= n.z)
         return n.w != 0 || y < 0 ? 1u : 0u;
      return kind[liqCell(n, x, y, z)];
   }
   inline float liqPart(float4 v, int k) { return k == 0 ? v.x : (k == 1 ? v.y : v.z); }
   inline float3 liqFacePoint(int k)
   {
      return float3(k == 0 ? 0.0f : 0.5f, k == 1 ? 0.0f : 0.5f, k == 2 ? 0.0f : 0.5f);
   }
   inline float3 liqFaceMax(int4 n, int k)
   {
      return float3((float)(k == 0 ? n.x : n.x - 1), (float)(k == 1 ? n.y : n.y - 1), (float)(k == 2 ? n.z : n.z - 1));
   }
   inline bool liqKnown(float4 v, int k) { return (((int)v.w >> k) & 1) != 0; }
)
SIM_SHARED(kLiquidGrid,
   kernel void liqClear(device int* sum [[buffer(0)]], uint id [[thread_position_in_grid]]) { sum[id] = 0; }
   kernel void liqScatter(const device float4* pos [[buffer(0)]], const device float4* speed [[buffer(1)]],
                          const device float4* spinX [[buffer(2)]], const device float4* spinY [[buffer(3)]],
                          const device float4* spinZ [[buffer(4)]], device atomic_int* sum [[buffer(5)]],
                          device atomic_int* inCell [[buffer(6)]], constant LiquidP& c [[buffer(7)]],
                          uint id [[thread_position_in_grid]])
   {
      if (!(pos[id].w > 0.0f))
         return;
      const float3 p = xyz(pos[id]);
      atomic_fetch_add_explicit(&inCell[liqCell(c.n, clamp((int)p.x, 0, c.n.x - 1), clamp((int)p.y, 0, c.n.y - 1), clamp((int)p.z, 0, c.n.z - 1))],
                                1, memory_order_relaxed);
      for (int k = 0; k < 3; k++)
      {
         const float3 off = liqFacePoint(k);
         const float3 top = liqFaceMax(c.n, k);
         const float3 q = clamp(p - off, float3(0.0f), top);
         const int x = min((int)q.x, (int)top.x - 1);
         const int y = min((int)q.y, (int)top.y - 1);
         const int z = min((int)q.z, (int)top.z - 1);
         const float u = q.x - (float)x;
         const float v = q.y - (float)y;
         const float w = q.z - (float)z;
         const float3 spin = xyz(k == 0 ? spinX[id] : (k == 1 ? spinY[id] : spinZ[id]));
         const float mine = liqPart(speed[id], k);
         for (int i = 0; i < 8; i++)
         {
            const int ox = i & 1;
            const int oy = (i >> 1) & 1;
            const int oz = i >> 2;
            const float part = (ox == 1 ? u : 1.0f - u) * (oy == 1 ? v : 1.0f - v) * (oz == 1 ? w : 1.0f - w);
            const float3 d = float3((float)(x + ox), (float)(y + oy), (float)(z + oz)) + off - p;
            const float s = clamp(mine + dot(spin, d), -1000.0f, 1000.0f);
            const int at = liqFace(c.n, x + ox, y + oy, z + oz) * 6 + k;
            atomic_fetch_add_explicit(&sum[at], (int)(part * s * 16384.0f), memory_order_relaxed);
            atomic_fetch_add_explicit(&sum[at + 3], (int)(part * 16384.0f), memory_order_relaxed);
         }
      }
   }
   kernel void liqKinds(const device uint* solid [[buffer(0)]], const device int* inCell [[buffer(1)]],
                        device uint* kind [[buffer(2)]], uint id [[thread_position_in_grid]])
   {
      kind[id] = solid[id] != 0u ? 1u : (inCell[id] > 0 ? 2u : 0u);
   }
   /* The liquid's speed on every face, with gravity and wind on its surface. */
   kernel void liqFaces(const device int* sum [[buffer(0)]], const device uint* kind [[buffer(1)]],
                        device float4* vel [[buffer(2)]], const device WindField* fields [[buffer(3)]],
                        constant WindUse& use [[buffer(4)]], constant LiquidP& c [[buffer(5)]],
                        uint id [[thread_position_in_grid]])
   {
      const int3 a = liqFaceAt(c.n, id);
      float r[3];
      int known = 0;
      for (int k = 0; k < 3; k++)
      {
         r[k] = 0.0f;
         if (!liqHasFace(c.n, a, k))
            continue;
         const uint hi = liqKindAt(kind, c.n, a.x, a.y, a.z);
         const uint lo = liqKindAt(kind, c.n, a.x - (k == 0 ? 1 : 0), a.y - (k == 1 ? 1 : 0), a.z - (k == 2 ? 1 : 0));
         if (hi == 1u || lo == 1u)
         {
            known |= hi != lo ? 1 << k : 0;
            continue;
         }
         const int w = sum[id * 6 + 3 + k];
         if (w <= 0)
            continue;
         known |= 1 << k;
         r[k] = (float)sum[id * 6 + k] / (float)w + (k == 0 ? c.pull.x : (k == 1 ? c.pull.y : c.pull.z)) * c.dt;
         if (use.count > 0 && (hi == 0u || lo == 0u))
         {
            const float3 blow = windAt(fields, use, xyz(c.lo) + (float3(a) + liqFacePoint(k)) * c.lo.w) / c.lo.w;
            r[k] += ((k == 0 ? blow.x : (k == 1 ? blow.y : blow.z)) - r[k]) * min(1.0f, 1.5f * c.dt);
         }
      }
      vel[id] = float4(r[0], r[1], r[2], (float)known);
   }
   inline int3 liqBeside(int3 a, int i)
   {
      const int s = (i & 1) == 0 ? -1 : 1;
      return int3(a.x + (i < 2 ? s : 0), a.y + (i >= 2 && i < 4 ? s : 0), a.z + (i >= 4 ? s : 0));
   }
   /* Thick liquid: each face settles between its own speed and its neighbours'. */
   kernel void liqThicken(const device float4* start [[buffer(0)]], const device float4* from [[buffer(1)]],
                          device float4* to [[buffer(2)]], const device uint* kind [[buffer(3)]],
                          constant LiquidP& c [[buffer(4)]], uint id [[thread_position_in_grid]])
   {
      const int3 a = liqFaceAt(c.n, id);
      float r[3];
      for (int k = 0; k < 3; k++)
      {
         r[k] = liqPart(start[id], k);
         if (!liqKnown(start[id], k) || liqKindAt(kind, c.n, a.x, a.y, a.z) == 1u ||
             liqKindAt(kind, c.n, a.x - (k == 0 ? 1 : 0), a.y - (k == 1 ? 1 : 0), a.z - (k == 2 ? 1 : 0)) == 1u)
            continue;
         float sum = 0.0f;
         float count = 0.0f;
         for (int i = 0; i < 6; i++)
         {
            const int3 b = liqBeside(a, i);
            if (!liqHasFace(c.n, b, k))
            {
               count += c.n.w != 0 || b.y < 0 ? 1.0f : 0.0f;   /* it sticks to the walls */
               continue;
            }
            const float4 v = from[liqFace(c.n, b.x, b.y, b.z)];
            if (!liqKnown(v, k))
               continue;
            sum += liqPart(v, k);
            count += 1.0f;
         }
         r[k] = (r[k] + c.thick * sum) / (1.0f + c.thick * count);
      }
      to[id] = float4(r[0], r[1], r[2], start[id].w);
   }
   kernel void liqSqueeze(const device float4* vel [[buffer(0)]], const device uint* kind [[buffer(1)]],
                          const device int* inCell [[buffer(2)]], device float* p [[buffer(3)]], device float* rhs [[buffer(4)]],
                          constant LiquidP& c [[buffer(5)]], uint id [[thread_position_in_grid]])
   {
      rhs[id] = 0.0f;
      if (kind[id] != 2u)
      {
         p[id] = 0.0f;
         return;
      }
      const int3 a = liqCellAt(c.n, id);
      const float4 v = vel[liqFace(c.n, a.x, a.y, a.z)];
      const float out = vel[liqFace(c.n, a.x + 1, a.y, a.z)].x - v.x + vel[liqFace(c.n, a.x, a.y + 1, a.z)].y - v.y +
                        vel[liqFace(c.n, a.x, a.y, a.z + 1)].z - v.z;
      rhs[id] = clamp((float)inCell[id] / 8.0f - 1.2f, 0.0f, 1.0f) * c.spread - out;
   }
   kernel void liqSolve(device float* p [[buffer(0)]], const device float* rhs [[buffer(1)]], const device uint* kind [[buffer(2)]],
                        constant LiquidP& c [[buffer(3)]], uint id [[thread_position_in_grid]])
   {
      if (kind[id] != 2u)
         return;
      const int3 a = liqCellAt(c.n, id);
      if (((a.x + a.y + a.z) & 1) != c.colour)
         return;
      float sum = 0.0f;
      float count = 0.0f;
      for (int i = 0; i < 6; i++)
      {
         const int3 b = liqBeside(a, i);
         const uint what = liqKindAt(kind, c.n, b.x, b.y, b.z);
         if (what == 1u)
            continue;
         count += 1.0f;
         if (what == 2u)
            sum += p[liqCell(c.n, b.x, b.y, b.z)];
      }
      p[id] = count > 0.0f ? mix(p[id], (rhs[id] + sum) / count, c.omega) : 0.0f;
   }
   kernel void liqRelease(device float4* vel [[buffer(0)]], const device float* p [[buffer(1)]], const device uint* kind [[buffer(2)]],
                          constant LiquidP& c [[buffer(3)]], uint id [[thread_position_in_grid]])
   {
      const int3 a = liqFaceAt(c.n, id);
      float r[3];
      int known = 0;
      for (int k = 0; k < 3; k++)
      {
         r[k] = 0.0f;
         if (!liqHasFace(c.n, a, k))
            continue;
         const int bx = a.x - (k == 0 ? 1 : 0);
         const int by = a.y - (k == 1 ? 1 : 0);
         const int bz = a.z - (k == 2 ? 1 : 0);
         const uint hi = liqKindAt(kind, c.n, a.x, a.y, a.z);
         const uint lo = liqKindAt(kind, c.n, bx, by, bz);
         if (hi == 1u || lo == 1u)
         {
            known |= hi != lo ? 1 << k : 0;
            continue;
         }
         if (hi != 2u && lo != 2u)
            continue;
         known |= 1 << k;
         r[k] = liqPart(vel[id], k) - (hi == 2u ? p[liqCell(c.n, a.x, a.y, a.z)] : 0.0f) + (lo == 2u ? p[liqCell(c.n, bx, by, bz)] : 0.0f);
      }
      vel[id] = float4(r[0], r[1], r[2], (float)known);
   }
   /* Speeds one face further out into the air, for particles that leave the liquid this step. */
   kernel void liqSpread(const device float4* from [[buffer(0)]], device float4* to [[buffer(1)]], constant LiquidP& c [[buffer(2)]],
                         uint id [[thread_position_in_grid]])
   {
      const int3 a = liqFaceAt(c.n, id);
      float r[3];
      int known = (int)from[id].w;
      for (int k = 0; k < 3; k++)
      {
         r[k] = liqPart(from[id], k);
         if (liqKnown(from[id], k) || !liqHasFace(c.n, a, k))
            continue;
         float sum = 0.0f;
         float count = 0.0f;
         for (int i = 0; i < 6; i++)
         {
            const int3 b = liqBeside(a, i);
            if (!liqHasFace(c.n, b, k))
               continue;
            const float4 v = from[liqFace(c.n, b.x, b.y, b.z)];
            if (!liqKnown(v, k))
               continue;
            sum += liqPart(v, k);
            count += 1.0f;
         }
         if (count > 0.0f)
         {
            r[k] = sum / count;
            known |= 1 << k;
         }
      }
      to[id] = float4(r[0], r[1], r[2], (float)known);
   }
)
SIM_SHARED(kLiquidMove,
   /* One part of the speed at p, and how it changes across space. */
   inline float4 liqRead(const device float4* vel, int4 n, float3 p, int k)
   {
      const float3 top = liqFaceMax(n, k);
      const float3 q = clamp(p - liqFacePoint(k), float3(0.0f), top);
      const int x = min((int)q.x, (int)top.x - 1);
      const int y = min((int)q.y, (int)top.y - 1);
      const int z = min((int)q.z, (int)top.z - 1);
      const float u = q.x - (float)x;
      const float v = q.y - (float)y;
      const float w = q.z - (float)z;
      float3 slope = float3(0.0f);
      float sum = 0.0f;
      for (int i = 0; i < 8; i++)
      {
         const int ox = i & 1;
         const int oy = (i >> 1) & 1;
         const int oz = i >> 2;
         const float s = liqPart(vel[liqFace(n, x + ox, y + oy, z + oz)], k);
         const float wx = ox == 1 ? u : 1.0f - u;
         const float wy = oy == 1 ? v : 1.0f - v;
         const float wz = oz == 1 ? w : 1.0f - w;
         sum += s * wx * wy * wz;
         slope += float3((ox == 1 ? s : -s) * wy * wz, (oy == 1 ? s : -s) * wx * wz, (oz == 1 ? s : -s) * wx * wy);
      }
      return float4(slope, sum);
   }
   kernel void liqMove(device float4* pos [[buffer(0)]], device float4* speed [[buffer(1)]], device float4* spinX [[buffer(2)]],
                       device float4* spinY [[buffer(3)]], device float4* spinZ [[buffer(4)]], const device float4* vel [[buffer(5)]],
                       const device float4* tris [[buffer(6)]], const device uint* gridTri [[buffer(7)]],
                       const device float* gridDist [[buffer(8)]], constant ColliderP& solid [[buffer(9)]],
                       constant LiquidP& c [[buffer(10)]], uint id [[thread_position_in_grid]])
   {
      if (!(pos[id].w > 0.0f))
         return;
      float3 p = xyz(pos[id]);
      spinX[id] = liqRead(vel, c.n, p, 0);
      spinY[id] = liqRead(vel, c.n, p, 1);
      spinZ[id] = liqRead(vel, c.n, p, 2);
      float3 v = float3(spinX[id].w, spinY[id].w, spinZ[id].w);
      const float3 half1 = p + v * (0.5f * c.dt);
      p += float3(liqRead(vel, c.n, half1, 0).w, liqRead(vel, c.n, half1, 1).w, liqRead(vel, c.n, half1, 2).w) * c.dt;
      if (solid.size.w > 0)
      {
         const float gap = 0.25f * c.lo.w;
         const ColliderHit hit = colliderNear(tris, gridTri, gridDist, solid, xyz(c.lo) + p * c.lo.w, gap, 4.0f * c.lo.w);
         if (hit.found != 0 && (hit.side < 0.0f || hit.dist < gap))
         {
            p += hit.normal * ((hit.side < 0.0f ? gap + hit.dist : gap - hit.dist) / c.lo.w);
            const float in = dot(v, hit.normal);
            if (in < 0.0f)
               v -= hit.normal * in;
         }
      }
      float alive = 1.0f;
      const float e = 0.02f;
      const float3 top = float3((float)c.n.x, (float)c.n.y, (float)c.n.z);
      if (c.n.w == 0 && (p.x < 0.0f || p.z < 0.0f || p.x > top.x || p.y > top.y || p.z > top.z))
         alive = 0.0f;
      if (!(fabs(p.x) + fabs(p.y) + fabs(p.z) < 1e6f))
      {
         p = float3(0.0f);
         v = float3(0.0f);
         alive = 0.0f;
      }
      p = clamp(p, float3(e), top - float3(e));
      pos[id] = float4(p, alive);
      speed[id] = float4(v, 0.0f);
   }
)
#include "nodes/SimSharedEnd.h"

namespace
{
   using namespace simshared;
   simc::Program gLiquid{ kWindSource, kColliderSource, kLiquidBase, kLiquidGrid, kLiquidMove };
   simc::Kernel kClear = SIM_KERNEL(gLiquid, liqClear);
   simc::Kernel kScatter = SIM_KERNEL(gLiquid, liqScatter);
   simc::Kernel kKinds = SIM_KERNEL(gLiquid, liqKinds);
   simc::Kernel kFaces = SIM_KERNEL(gLiquid, liqFaces);
   simc::Kernel kThicken = SIM_KERNEL(gLiquid, liqThicken);
   simc::Kernel kSqueeze = SIM_KERNEL(gLiquid, liqSqueeze);
   simc::Kernel kSolve = SIM_KERNEL(gLiquid, liqSolve);
   simc::Kernel kRelease = SIM_KERNEL(gLiquid, liqRelease);
   simc::Kernel kSpread = SIM_KERNEL(gLiquid, liqSpread);
   simc::Kernel kMove = SIM_KERNEL(gLiquid, liqMove);

   constexpr int kSpreads = 4;
   constexpr int kThickPasses = 16;
}

bool LiquidSolver::Buffers(size_t limit)
{
   const size_t cells = GridCells(), faces = (size_t)(mN[0] + 1) * (mN[1] + 1) * (mN[2] + 1);
   bool ok = mSum.Ensure(faces * 24) && mInCell.Ensure(cells * 4) && mKind.Ensure(cells * 4) && mP.Ensure(cells * 4) && mRhs.Ensure(cells * 4);
   for (int k = 0; k < 3; k++)
      ok = ok && mSpin[k].Ensure(limit * 16) && mVel[k].Ensure(faces * 16);
   return ok;
}

void LiquidSolver::Cleared()
{
   std::fill_n(mP.As<float>(), GridCells(), 0.0f);
}

void LiquidSolver::Born(size_t i)
{
   for (auto& spin : mSpin)
      spin.As<float4>()[i] = float4(0.0f);
}

void LiquidSolver::Moved(size_t to, size_t from)
{
   for (auto& spin : mSpin)
      spin.As<float4>()[to] = spin.As<float4>()[from];
}

bool LiquidSolver::Run(int steps, float dt, float time, const Settings& s, float thickness)
{
   if (!Prepare(s))
      return false;
   WindUse use = Wind(s);

   const int subs = std::clamp(s.substeps, 1, 16);
   const float h = dt / (float)subs;
   LiquidP c;
   c.n = int4(mN[0], mN[1], mN[2], s.walls ? 1 : 0);
   c.lo = float4(mLo[0], mLo[1], mLo[2], mH);
   c.pull = float4(s.gravity[0] / mH, s.gravity[1] / mH, s.gravity[2] / mH, 0.0f);
   c.dt = h;
   c.thick = std::max(0.0f, thickness) * h / (mH * mH);
   c.spread = 0.15f / h;
   const int side = std::max({ mN[0], mN[1], mN[2] });
   c.omega = 2.0f / (1.0f + std::sin(3.14159265f / (float)side));
   c.colour = c.pad0 = c.pad1 = c.pad2 = 0;
   const int passes = std::max(24, side);
   const size_t cells = GridCells(), faces = (size_t)(mN[0] + 1) * (mN[1] + 1) * (mN[2] + 1);

   for (int step = 0; step < steps * subs; step++)
   {
      if (step % subs == 0)
         Feed(s);
      if (mCount == 0)
         continue;
      use.time = time + h * (float)step;
      simc::Batch b;
      b.Run(kClear, faces * 6, { mSum });
      b.Run(kClear, cells, { mInCell });
      {
         // On the processor, slabs of planes replace the atomic adds.
         void* args[] = { mPos.Data(), mSpeed.Data(), mSpin[0].Data(), mSpin[1].Data(), mSpin[2].Data(), mSum.Data(), mInCell.Data(), (void*)&c };
         if (simc::OnGpu() || !simc::ScatterInSlabs(kScatter, args, mPos.As<simshared::float4>(), mCount, 0.0f, c.n.z + 1))
            b.Run(kScatter, mCount, { mPos, mSpeed, mSpin[0], mSpin[1], mSpin[2], mSum, mInCell, c });
      }
      b.Run(kKinds, cells, { mSolid, mInCell, mKind });
      b.Run(kFaces, faces, { mSum, mKind, mVel[0], mFieldBuf, use, c });
      if (c.thick > 0.0f)
      {
         b.Run(kThicken, faces, { mVel[0], mVel[0], mVel[1], mKind, c });
         for (int i = 1; i < kThickPasses; i++)
            b.Run(kThicken, faces, { mVel[0], mVel[2 - (i & 1)], mVel[1 + (i & 1)], mKind, c });
         std::swap(mVel[0], mVel[2]);
      }
      b.Run(kSqueeze, cells, { mVel[0], mKind, mInCell, mP, mRhs, c });
      for (int i = 0; i < passes * 2; i++)
      {
         LiquidP half = c;
         half.colour = i & 1;
         b.Run(kSolve, cells, { mP, mRhs, mKind, half });
      }
      b.Run(kRelease, faces, { mVel[0], mP, mKind, c });
      for (int i = 0; i < kSpreads; i++)
      {
         b.Run(kSpread, faces, { mVel[0], mVel[1], c });
         std::swap(mVel[0], mVel[1]);
      }
      const bool hit = mCollider.Active();
      b.Run(kMove, mCount, { mPos, mSpeed, mSpin[0], mSpin[1], mSpin[2], mVel[0], hit ? mCollider.Tris() : mEmpty,
                             hit ? mCollider.GridTri() : mEmpty, hit ? mCollider.GridDist() : mEmpty, mCollider.Params(), c });
      b.Commit();
      if (!b.Wait())
         return false;
      if (!s.walls)
         DropLost();
   }
   return true;
}

float LiquidSolver::Leak() const
{
   if (mCount == 0 || mVel[0].Data() == nullptr)
      return 0.0f;
   const float4* v = mVel[0].As<float4>();
   const unsigned int* kind = mKind.As<unsigned int>();
   const int* have = mInCell.As<int>();
   const int4 n(mN[0], mN[1], mN[2], 0);
   float worst = 0.0f, fastest = 1e-6f;
   for (int z = 0; z < n.z; z++)
      for (int y = 0; y < n.y; y++)
         for (int x = 0; x < n.x; x++)
         {
            const int at = liqCell(n, x, y, z);
            if (kind[at] != 2u)
               continue;
            const float4& a = v[liqFace(n, x, y, z)];
            fastest = std::max({ fastest, std::fabs(a.x), std::fabs(a.y), std::fabs(a.z) });
            if (have[at] > 9)
               continue;   // crowded cells swell on purpose
            worst = std::max(worst, std::fabs(v[liqFace(n, x + 1, y, z)].x - a.x + v[liqFace(n, x, y + 1, z)].y - a.y + v[liqFace(n, x, y, z + 1)].z - a.z));
         }
   return worst / fastest;
}
