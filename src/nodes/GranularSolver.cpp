#include "nodes/GranularSolver.h"

#include <algorithm>
#include <cmath>

#include "nodes/SimScatter.h"

#include "nodes/SimSharedBegin.h"

SIM_SHARED(kGranularSource,
   struct GrainP
   {
      enum { kSimConstants = 1 };
      int4 n;          /* grid points, kGrainEdge outside the box on each side; w: closed box */
      float4 lo;       /* the box's corner, w: cell size */
      float4 pull;     /* gravity, cells a second squared */
      float dt;
      float stiff;     /* push speed squared, cells a second squared */
      float slope;     /* sand's friction */
      float cohesion;
      float harden;
      float hold;      /* how far snow gives before it packs */
      float grip;      /* friction on the walls and the collider */
      float limit;     /* fastest a grid point may move */
      int snow;
   };
   inline int grainAt(int4 n, int x, int y, int z) { return x + n.x * (y + n.y * z); }
   /* The three weights of a quadratic spline, d from its first point. */
   inline float grainWeight(float d, int i)
   {
      if (i == 0)
         return 0.5f * (1.5f - d) * (1.5f - d);
      if (i == 1)
         return 0.75f - (d - 1.0f) * (d - 1.0f);
      return 0.5f * (d - 0.5f) * (d - 0.5f);
   }
   struct GrainEigen
   {
      float3 value;
      float3 a;
      float3 b;
      float3 c;
   };
   /* Principal stretches of a symmetric matrix by Jacobi turns. */
   inline GrainEigen grainEigen(float3 d, float3 o)
   {
      float m[3][3] = { { d.x, o.x, o.y }, { o.x, d.y, o.z }, { o.y, o.z, d.z } };
      float v[3][3] = { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } };
      for (int sweep = 0; sweep < 4; sweep++)
      {
         bool moved = false;
         for (int pair = 0; pair < 3; pair++)
         {
            const int p = pair == 2 ? 1 : 0;
            const int q = pair == 0 ? 1 : 2;
            const int r = 3 - p - q;
            const float x = m[p][q];
            if (fabs(x) < 1e-9f)
               continue;
            moved = true;
            const float th = (m[q][q] - m[p][p]) / (2.0f * x);
            const float t = (th >= 0.0f ? 1.0f : -1.0f) / (fabs(th) + sqrt(th * th + 1.0f));
            const float c = 1.0f / sqrt(t * t + 1.0f);
            const float s = t * c;
            const float mpp = m[p][p];
            const float mqq = m[q][q];
            const float mpr = m[p][r];
            const float mqr = m[q][r];
            m[p][p] = mpp - t * x;
            m[q][q] = mqq + t * x;
            m[p][q] = 0.0f;
            m[q][p] = 0.0f;
            m[p][r] = c * mpr - s * mqr;
            m[r][p] = m[p][r];
            m[q][r] = s * mpr + c * mqr;
            m[r][q] = m[q][r];
            for (int k = 0; k < 3; k++)
            {
               const float g = v[k][p];
               const float h = v[k][q];
               v[k][p] = c * g - s * h;
               v[k][q] = s * g + c * h;
            }
         }
         if (!moved)
            break;
      }
      GrainEigen res;
      res.value = float3(m[0][0], m[1][1], m[2][2]);
      res.a = float3(v[0][0], v[1][0], v[2][0]);
      res.b = float3(v[0][1], v[1][1], v[2][1]);
      res.c = float3(v[0][2], v[1][2], v[2][2]);
      return res;
   }
   kernel void grainClear(device int* sum [[buffer(0)]], uint id [[thread_position_in_grid]]) { sum[id] = 0; }
   kernel void grainScatter(const device float4* pos [[buffer(0)]], const device float4* speed [[buffer(1)]],
                            const device float4* spinX [[buffer(2)]], const device float4* spinY [[buffer(3)]],
                            const device float4* spinZ [[buffer(4)]], device float4* shapeA [[buffer(5)]],
                            device float4* shapeB [[buffer(6)]], device atomic_int* sum [[buffer(7)]],
                            constant GrainP& c [[buffer(8)]], uint id [[thread_position_in_grid]])
   {
      if (!(pos[id].w > 0.0f))
         return;
      /* The stretch follows the flow: B = (1 + dt C) B (1 + dt C)^T */
      const float3 fx = float3(1.0f, 0.0f, 0.0f) + xyz(spinX[id]) * c.dt;
      const float3 fy = float3(0.0f, 1.0f, 0.0f) + xyz(spinY[id]) * c.dt;
      const float3 fz = float3(0.0f, 0.0f, 1.0f) + xyz(spinZ[id]) * c.dt;
      const float3 rx = float3(shapeA[id].x, shapeB[id].x, shapeB[id].y);
      const float3 ry = float3(shapeB[id].x, shapeA[id].y, shapeB[id].z);
      const float3 rz = float3(shapeB[id].y, shapeB[id].z, shapeA[id].z);
      const float3 gx = float3(dot(fx, rx), dot(fx, ry), dot(fx, rz));
      const float3 gy = float3(dot(fy, rx), dot(fy, ry), dot(fy, rz));
      const float3 gz = float3(dot(fz, rx), dot(fz, ry), dot(fz, rz));
      const GrainEigen e = grainEigen(float3(dot(gx, fx), dot(gy, fy), dot(gz, fz)), float3(dot(gx, fy), dot(gx, fz), dot(gy, fz)));
      float kept = shapeA[id].w;
      const float3 ev = float3(max(e.value.x, 1e-6f), max(e.value.y, 1e-6f), max(e.value.z, 1e-6f));
      const float3 s0 = float3(0.5f * log(ev.x), 0.5f * log(ev.y), 0.5f * log(ev.z));
      float3 s = s0;
      const float mu = 0.3846f;
      const float la = 0.5769f;
      const float slopeFactor = (3.0f * la + 2.0f * mu) / (2.0f * mu) * c.slope;
      if (c.snow != 0)
      {
         const float3 was = s;
         /* Packing makes it stronger, loosening weaker; packed to the limit it only pushes back. */
         const float hold = clamp(c.hold * exp(-c.harden * kept), 0.001f, 0.35f);
         s = clamp(s, float3(-hold), float3(0.3f * hold));
         kept = kept + (was.x + was.y + was.z) - (s.x + s.y + s.z);
         if (kept < -0.5f)
            s = s + float3((kept + 0.5f) / 3.0f);
         kept = clamp(kept, -0.5f, 0.3f);
      }
      else
      {
         const float3 was = s;
         s = s + float3(kept / 3.0f - c.cohesion);
         const float tr = s.x + s.y + s.z;
         if (tr >= 0.0f)
         {
            s = float3(0.0f);
         }
         else
         {
            const float3 dev = s - float3(tr / 3.0f);
            const float size = length(dev);
            const float over = size + slopeFactor * tr;
            if (over > 0.0f)
               s = size > 1e-9f ? s - dev * (over / size) : s;
            s = s + float3(c.cohesion);
         }
         kept = clamp(kept + (was.x + was.y + was.z) - (s.x + s.y + s.z), 0.0f, 0.2f);
      }
      const bool sSame = (s.x == s0.x && s.y == s0.y && s.z == s0.z);
      const float3 b = sSame ? ev : float3(exp(2.0f * s.x), exp(2.0f * s.y), exp(2.0f * s.z));
      const float3 a0 = e.a;
      const float3 a1 = e.b;
      const float3 a2 = e.c;
      shapeA[id] = float4(a0.x * a0.x * b.x + a1.x * a1.x * b.y + a2.x * a2.x * b.z, a0.y * a0.y * b.x + a1.y * a1.y * b.y + a2.y * a2.y * b.z,
                          a0.z * a0.z * b.x + a1.z * a1.z * b.y + a2.z * a2.z * b.z, kept);
      shapeB[id] = float4(a0.x * a0.y * b.x + a1.x * a1.y * b.y + a2.x * a2.y * b.z, a0.x * a0.z * b.x + a1.x * a1.z * b.y + a2.x * a2.z * b.z,
                          a0.y * a0.z * b.x + a1.y * a1.z * b.y + a2.y * a2.z * b.z, 0.0f);
      const float3 t = (s * (2.0f * mu) + float3(la * (s.x + s.y + s.z))) * (-4.0f * c.dt * c.stiff);
      const float3 p = xyz(pos[id]) + float3(3.0f);
      const int3 base = int3(floor(p - float3(0.5f)));
      const float3 d = p - float3(base);
      const float3 v = xyz(speed[id]);
      const float wx[3] = { grainWeight(d.x, 0), grainWeight(d.x, 1), grainWeight(d.x, 2) };
      const float wy[3] = { grainWeight(d.y, 0), grainWeight(d.y, 1), grainWeight(d.y, 2) };
      const float wz[3] = { grainWeight(d.z, 0), grainWeight(d.z, 1), grainWeight(d.z, 2) };
      const int ix[3] = { clamp(base.x, 0, c.n.x - 1), clamp(base.x + 1, 0, c.n.x - 1), clamp(base.x + 2, 0, c.n.x - 1) };
      const int iy[3] = { clamp(base.y, 0, c.n.y - 1), clamp(base.y + 1, 0, c.n.y - 1), clamp(base.y + 2, 0, c.n.y - 1) };
      const int iz[3] = { clamp(base.z, 0, c.n.z - 1), clamp(base.z + 1, 0, c.n.z - 1), clamp(base.z + 2, 0, c.n.z - 1) };
      const float3 spx = xyz(spinX[id]);
      const float3 spy = xyz(spinY[id]);
      const float3 spz = xyz(spinZ[id]);
      /* The grid speed is v + (spin + push) r, one matrix for all 27 points. The push
         a diag(t) a^T is symmetric, so fold it into spin once and keep the columns. */
      const float3 ta = a0 * t.x;
      const float3 tb = a1 * t.y;
      const float3 tc = a2 * t.z;
      const float3 cx = float3(spx.x, spy.x, spz.x) + ta * a0.x + tb * a1.x + tc * a2.x;
      const float3 cy = float3(spx.y, spy.y, spz.y) + ta * a0.y + tb * a1.y + tc * a2.y;
      const float3 cz = float3(spx.z, spy.z, spz.z) + ta * a0.z + tb * a1.z + tc * a2.z;
      for (int oz = 0; oz < 3; oz++)
      {
         const float rz = (float)oz - d.z;
         const float3 mz = v + cz * rz;
         const int zOff = c.n.y * iz[oz];
         for (int oy = 0; oy < 3; oy++)
         {
            const float ry = (float)oy - d.y;
            const float wzy = wz[oz] * wy[oy];
            const int yzOff = c.n.x * (iy[oy] + zOff);
            const float3 mzy = mz + cy * ry;
            for (int ox = 0; ox < 3; ox++)
            {
               const float rx = (float)ox - d.x;
               const float w = wzy * wx[ox];
               const float k = w * 65536.0f;
               /* Nothing to add. Not (int)k == 0: momentum can still round to whole units there. */
               if (k == 0.0f)
                  continue;
               const float3 m = mzy + cx * rx;
               const int at = (ix[ox] + yzOff) * 4;
               const float3 mm = clamp(m, float3(-2000.0f), float3(2000.0f));
               atomic_fetch_add_explicit(&sum[at], (int)(mm.x * k), memory_order_relaxed);
               atomic_fetch_add_explicit(&sum[at + 1], (int)(mm.y * k), memory_order_relaxed);
               atomic_fetch_add_explicit(&sum[at + 2], (int)(mm.z * k), memory_order_relaxed);
               atomic_fetch_add_explicit(&sum[at + 3], (int)k, memory_order_relaxed);
            }
         }
      }
   }
   /* Speed against a surface facing `up`: no way in, and friction along it. */
   inline float3 grainAgainst(float3 v, float3 up, float grip)
   {
      const float in = dot(v, up);
      if (in >= 0.0f)
         return v;
      const float3 along = v - up * in;
      const float size = length(along);
      return size > 1e-6f ? along * (max(0.0f, size + in * grip) / size) : float3(0.0f);
   }
   kernel void grainPoints(const device int* sum [[buffer(0)]], device float4* vel [[buffer(1)]],
                           const device WindField* fields [[buffer(2)]], constant WindUse& use [[buffer(3)]],
                           const device float4* tris [[buffer(4)]], const device uint* gridTri [[buffer(5)]],
                           const device float* gridDist [[buffer(6)]], constant ColliderP& solid [[buffer(7)]],
                           constant GrainP& c [[buffer(8)]], uint id [[thread_position_in_grid]])
   {
      const float mass = (float)sum[id * 4 + 3];
      vel[id] = float4(0.0f, 0.0f, 0.0f, 0.0f);
      if (mass <= 0.0f)
         return;
      float3 v = float3((float)sum[id * 4], (float)sum[id * 4 + 1], (float)sum[id * 4 + 2]) / mass + xyz(c.pull) * c.dt;
      const int x = (int)id % c.n.x - 3;
      const int y = ((int)id / c.n.x) % c.n.y - 3;
      const int z = (int)id / (c.n.x * c.n.y) - 3;
      const float3 world = xyz(c.lo) + float3((float)x, (float)y, (float)z) * c.lo.w;
      if (use.count > 0 && mass < 5.0f * 65536.0f)
         v += (windAt(fields, use, world) / c.lo.w - v) * min(1.0f, (c.snow != 0 ? 1.5f : 0.6f) * c.dt);
      if (solid.size.w > 0)
      {
         const ColliderHit hit = colliderNear(tris, gridTri, gridDist, solid, world, 0.0f, 2.0f * c.lo.w);
         if (hit.found != 0 && (hit.side < 0.0f || hit.dist < 0.5f * c.lo.w))
            v = grainAgainst(v, hit.normal, c.grip);
      }
      if (y <= 0)
         v = grainAgainst(v, float3(0.0f, 1.0f, 0.0f), c.grip);
      if (c.n.w != 0)
      {
         if (x <= 0)
            v = grainAgainst(v, float3(1.0f, 0.0f, 0.0f), c.grip);
         if (z <= 0)
            v = grainAgainst(v, float3(0.0f, 0.0f, 1.0f), c.grip);
         if (x >= c.n.x - 7)
            v = grainAgainst(v, float3(-1.0f, 0.0f, 0.0f), c.grip);
         if (z >= c.n.z - 7)
            v = grainAgainst(v, float3(0.0f, 0.0f, -1.0f), c.grip);
         if (y >= c.n.y - 7)
            v = grainAgainst(v, float3(0.0f, -1.0f, 0.0f), c.grip);
      }
      const float fast = length(v);
      if (fast > c.limit)
         v = v * (c.limit / fast);
      vel[id] = float4(v, mass);
   }
   kernel void grainMove(device float4* pos [[buffer(0)]], device float4* speed [[buffer(1)]], device float4* spinX [[buffer(2)]],
                         device float4* spinY [[buffer(3)]], device float4* spinZ [[buffer(4)]], const device float4* vel [[buffer(5)]],
                         constant GrainP& c [[buffer(6)]], uint id [[thread_position_in_grid]])
   {
      if (!(pos[id].w > 0.0f))
         return;
      const float3 p = xyz(pos[id]) + float3(3.0f);
      const int3 base = int3(floor(p - float3(0.5f)));
      const float3 d = p - float3(base);
      float3 v = float3(0.0f);
      float3 sx = float3(0.0f);
      float3 sy = float3(0.0f);
      float3 sz = float3(0.0f);
      const float wx[3] = { grainWeight(d.x, 0), grainWeight(d.x, 1), grainWeight(d.x, 2) };
      const float wy[3] = { grainWeight(d.y, 0), grainWeight(d.y, 1), grainWeight(d.y, 2) };
      const float wz[3] = { grainWeight(d.z, 0), grainWeight(d.z, 1), grainWeight(d.z, 2) };
      const int ix[3] = { clamp(base.x, 0, c.n.x - 1), clamp(base.x + 1, 0, c.n.x - 1), clamp(base.x + 2, 0, c.n.x - 1) };
      const int iy[3] = { clamp(base.y, 0, c.n.y - 1), clamp(base.y + 1, 0, c.n.y - 1), clamp(base.y + 2, 0, c.n.y - 1) };
      const int iz[3] = { clamp(base.z, 0, c.n.z - 1), clamp(base.z + 1, 0, c.n.z - 1), clamp(base.z + 2, 0, c.n.z - 1) };
      for (int oz = 0; oz < 3; oz++)
      {
         const float rz = (float)oz - d.z;
         const int zOff = c.n.y * iz[oz];
         for (int oy = 0; oy < 3; oy++)
         {
            const float ry = (float)oy - d.y;
            const float wzy = wz[oz] * wy[oy];
            const int yzOff = c.n.x * (iy[oy] + zOff);
            for (int ox = 0; ox < 3; ox++)
            {
               const float w = wzy * wx[ox];
               const float3 g = xyz(vel[ix[ox] + yzOff]);
               const float3 r = float3((float)ox - d.x, ry, rz) * (4.0f * w);
               v += g * w;
               sx += r * g.x;
               sy += r * g.y;
               sz += r * g.z;
            }
         }
      }
      float3 to = xyz(pos[id]) + v * c.dt;
      const float3 top = float3((float)(c.n.x - 7), (float)(c.n.y - 7), (float)(c.n.z - 7));
      float alive = 1.0f;
      if (c.n.w == 0 && (to.x < 0.0f || to.z < 0.0f || to.x > top.x || to.y > top.y || to.z > top.z))
         alive = 0.0f;
      if (!(fabs(to.x) + fabs(to.y) + fabs(to.z) < 1e6f))
      {
         to = float3(0.0f);
         v = float3(0.0f);
         alive = 0.0f;
      }
      pos[id] = float4(clamp(to, float3(0.01f), top - float3(0.01f)), alive);
      speed[id] = float4(v, 0.0f);
      spinX[id] = float4(sx, 0.0f);
      spinY[id] = float4(sy, 0.0f);
      spinZ[id] = float4(sz, 0.0f);
   }
)
#include "nodes/SimSharedEnd.h"

namespace
{
   using namespace simshared;
   simc::Program gGranular{ kWindSource, kColliderSource, kGranularSource };
   simc::Kernel kClear = SIM_KERNEL(gGranular, grainClear);
   simc::Kernel kScatter = SIM_KERNEL(gGranular, grainScatter);
   simc::Kernel kPoints = SIM_KERNEL(gGranular, grainPoints);
   simc::Kernel kMove = SIM_KERNEL(gGranular, grainMove);
   constexpr int kEdge = 3;   // grid points past the box, as the kernels have it
}

bool GranularSolver::Buffers(size_t limit)
{
   const size_t points = (size_t)(mN[0] + 1 + 2 * kEdge) * (mN[1] + 1 + 2 * kEdge) * (mN[2] + 1 + 2 * kEdge);
   bool ok = mSum.Ensure(points * 16) && mVel.Ensure(points * 16);
   for (auto& b : mSpin)
      ok = ok && b.Ensure(limit * 16);
   for (auto& b : mShape)
      ok = ok && b.Ensure(limit * 16);
   return ok;
}

void GranularSolver::Born(size_t i)
{
   for (auto& b : mSpin)
      b.As<float4>()[i] = float4(0.0f);
   mShape[0].As<float4>()[i] = float4(1.0f, 1.0f, 1.0f, 0.0f);
   mShape[1].As<float4>()[i] = float4(0.0f);
}

void GranularSolver::Moved(size_t to, size_t from)
{
   for (auto& b : mSpin)
      b.As<float4>()[to] = b.As<float4>()[from];
   for (auto& b : mShape)
      b.As<float4>()[to] = b.As<float4>()[from];
}

bool GranularSolver::Run(int steps, float dt, float time, const Settings& s, const Matter& m)
{
   if (!Prepare(s))
      return false;
   WindUse use = Wind(s);
   const int subs = std::clamp(s.substeps, 1, 64);
   const float h = dt / (float)subs;
   GrainP c;
   c.n = int4(mN[0] + 1 + 2 * kEdge, mN[1] + 1 + 2 * kEdge, mN[2] + 1 + 2 * kEdge, s.walls ? 1 : 0);
   c.lo = float4(mLo[0], mLo[1], mLo[2], mH);
   c.pull = float4(s.gravity[0] / mH, s.gravity[1] / mH, s.gravity[2] / mH, 0.0f);
   c.dt = h;
   // A push may cross a third of a cell a small step; stiffer than that would blow up.
   const float push = std::min(std::max(0.1f, m.stiffness) / mH, 0.45f / h);
   c.stiff = push * push;
   // Snow yields at a fixed strength (fresh snow holds up about its own weight at a metre), so a softer
   // one has to give further first.
   c.hold = std::clamp(8.7f / (push * push * mH * mH), 0.005f, 0.2f);
   const float sine = std::sin(std::clamp(m.friction, 1.0f, 80.0f) * 3.14159265f / 180.0f);
   c.slope = std::sqrt(2.0f / 3.0f) * 2.0f * sine / (3.0f - sine);
   c.cohesion = std::clamp(m.cohesion, 0.0f, 1.0f) * 0.02f;
   c.harden = std::max(0.0f, m.harden);
   c.grip = std::max(0.0f, m.wallFriction);
   c.limit = 0.5f / h;
   c.snow = m.kind == kSnow ? 1 : 0;
   const size_t points = (size_t)c.n.x * c.n.y * c.n.z;
   const bool hit = mCollider.Active();
   for (int step = 0; step < steps; step++)
   {
      Feed(s);
      if (mCount == 0)
         continue;
      use.time = time + dt * (float)step;
      simc::Batch b;
      for (int i = 0; i < subs; i++)
      {
         b.Run(kClear, points * 4, { mSum });
         {
            // On the processor, slabs of planes replace the atomic adds.
            void* args[] = { mPos.Data(), mSpeed.Data(), mSpin[0].Data(), mSpin[1].Data(), mSpin[2].Data(), mShape[0].Data(), mShape[1].Data(), mSum.Data(), (void*)&c };
            if (simc::OnGpu() || !simc::ScatterInSlabs(kScatter, args, mPos.As<simshared::float4>(), mCount, 3.0f, c.n.z))
               b.Run(kScatter, mCount, { mPos, mSpeed, mSpin[0], mSpin[1], mSpin[2], mShape[0], mShape[1], mSum, c });
         }
         b.Run(kPoints, points, { mSum, mVel, mFieldBuf, use, hit ? mCollider.Tris() : mEmpty, hit ? mCollider.GridTri() : mEmpty,
                                  hit ? mCollider.GridDist() : mEmpty, mCollider.Params(), c });
         b.Run(kMove, mCount, { mPos, mSpeed, mSpin[0], mSpin[1], mSpin[2], mVel, c });
      }
      b.Commit();
      if (!b.Wait())
         return false;
      DropLost();
   }
   return true;
}
