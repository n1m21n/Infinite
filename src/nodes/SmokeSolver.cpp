#include "nodes/SmokeSolver.h"

#include <algorithm>
#include <cmath>

#include "nodes/SimSharedBegin.h"

SIM_SHARED(kSmokeBase,
   struct SmokeP
   {
      enum { kSimConstants = 1 };
      int4 n;          /* cells, w: the floor is closed */
      float4 lo;       /* w: cell size */
      float4 emit;     /* w: radius */
      float4 give;     /* smoke, heat, fuel, speed */
      float4 force;    /* buoyancy, weight, swirl, turbulence */
      float4 keep;     /* smoke kept a step, heat kept, fuel burnt, soot */
      float4 light;    /* toward the light, w: thickness a world unit */
      float dt;
      float time;
      float expansion;
      int meshEmitter;
      float flame;     /* what is left of a flame after a step: exp(-7 dt) */
   };
   struct SmokeLevelP
   {
      enum { kSimConstants = 1 };
      int4 n;          /* w: the floor is closed */
      int4 up;         /* the finer (restrict) or coarser (prolong) grid */
      int colour;
      int pad0;
      int pad1;
      int pad2;
   };
   inline int smokeCell(int4 n, int x, int y, int z) { return x + n.x * (y + n.y * z); }
   inline int smokeFace(int4 n, int x, int y, int z) { return x + (n.x + 1) * (y + (n.y + 1) * z); }
   inline int3 smokeCellAt(int4 n, uint id)
   {
      return int3((int)id % n.x, ((int)id / n.x) % n.y, (int)id / (n.x * n.y));
   }
   inline int3 smokeFaceAt(int4 n, uint id)
   {
      return int3((int)id % (n.x + 1), ((int)id / (n.x + 1)) % (n.y + 1), (int)id / ((n.x + 1) * (n.y + 1)));
   }
   /* 1 when the cell is a solid, 0 when it is air. Outside the box counts as air, below a closed floor as solid. */
   inline bool smokeSolid(const device uint* kind, int4 n, int x, int y, int z)
   {
      if (y < 0)
         return n.w != 0;
      if (x < 0 || z < 0 || x >= n.x || y >= n.y || z >= n.z)
         return false;
      return kind[smokeCell(n, x, y, z)] != 0u;
   }
   /* A cell field at p, where (0,0,0) is the middle of the first cell. */
   inline float4 smokeSample(const device float4* f, int4 n, float3 p)
   {
      const float3 q = clamp(p, float3(0.0f), float3((float)(n.x - 1), (float)(n.y - 1), (float)(n.z - 1)));
      const int x = min((int)q.x, n.x - 2);
      const int y = min((int)q.y, n.y - 2);
      const int z = min((int)q.z, n.z - 2);
      const float u = q.x - (float)x;
      const float v = q.y - (float)y;
      const float w = q.z - (float)z;
      const int a = smokeCell(n, x, y, z);
      const int b = a + n.x;
      const int c = a + n.x * n.y;
      const int d = c + n.x;
      return mix(mix(mix(f[a], f[a + 1], u), mix(f[b], f[b + 1], u), v),
                 mix(mix(f[c], f[c + 1], u), mix(f[d], f[d + 1], u), v), w);
   }
   inline float smokePart(float4 v, int k) { return k == 0 ? v.x : (k == 1 ? v.y : v.z); }
   /* One face speed (k: 0 x, 1 y, 2 z) at p in cells from the box corner; lo and hi: the range around it. */
   inline float3 smokeFaceSample(const device float4* f, int4 n, float3 p, int k)
   {
      const float3 at = p - float3(k == 0 ? 0.0f : 0.5f, k == 1 ? 0.0f : 0.5f, k == 2 ? 0.0f : 0.5f);
      const int mx = k == 0 ? n.x : n.x - 1;
      const int my = k == 1 ? n.y : n.y - 1;
      const int mz = k == 2 ? n.z : n.z - 1;
      const float3 q = clamp(at, float3(0.0f), float3((float)mx, (float)my, (float)mz));
      const int x = min((int)q.x, mx - 1);
      const int y = min((int)q.y, my - 1);
      const int z = min((int)q.z, mz - 1);
      const float u = q.x - (float)x;
      const float v = q.y - (float)y;
      const float w = q.z - (float)z;
      float lo = 1e30f;
      float hi = -1e30f;
      float sum = 0.0f;
      for (int i = 0; i < 8; i++)
      {
         const int ox = i & 1;
         const int oy = (i >> 1) & 1;
         const int oz = i >> 2;
         const float s = smokePart(f[smokeFace(n, x + ox, y + oy, z + oz)], k);
         lo = min(lo, s);
         hi = max(hi, s);
         sum += s * (ox == 1 ? u : 1.0f - u) * (oy == 1 ? v : 1.0f - v) * (oz == 1 ? w : 1.0f - w);
      }
      return float3(sum, lo, hi);
   }
   /* Where the air at p (cells from the corner) was `back` seconds ago. */
   inline float3 smokeTrace(const device float4* centre, int4 n, float3 p, float back)
   {
      const float3 v = xyz(smokeSample(centre, n, p - float3(0.5f)));
      return p - xyz(smokeSample(centre, n, p - v * (0.5f * back) - float3(0.5f))) * back;
   }
)
SIM_SHARED(kSmokeMove,
   kernel void smokeShapes(device uint* kind [[buffer(0)]], device float* emit [[buffer(1)]],
                           const device float* solidDist [[buffer(2)]], constant ColliderP& solid [[buffer(3)]],
                           const device float* emitDist [[buffer(4)]], constant ColliderP& source [[buffer(5)]],
                           constant SmokeP& c [[buffer(6)]], uint id [[thread_position_in_grid]])
   {
      const int3 at = smokeCellAt(c.n, id);
      const float3 p = xyz(c.lo) + (float3(at) + float3(0.5f)) * c.lo.w;
      kind[id] = 0u;
      if (solid.size.w > 0)
      {
         const float3 f = (p - xyz(solid.lo)) / solid.lo.w;
         const int3 g = int3(floor(f + float3(0.5f)));
         if (g.x >= 0 && g.y >= 0 && g.z >= 0 && g.x < solid.size.x && g.y < solid.size.y && g.z < solid.size.z &&
             solidDist[g.x + solid.size.x * (g.y + solid.size.y * g.z)] < 0.0f)
            kind[id] = 1u;
      }
      float e = 0.0f;
      if (c.meshEmitter != 0)
      {
         if (source.size.w > 0)
         {
            const float3 f = (p - xyz(source.lo)) / source.lo.w;
            const int3 g = int3(floor(f + float3(0.5f)));
            if (g.x >= 0 && g.y >= 0 && g.z >= 0 && g.x < source.size.x && g.y < source.size.y && g.z < source.size.z)
               e = clamp(1.5f - emitDist[g.x + source.size.x * (g.y + source.size.y * g.z)] / c.lo.w, 0.0f, 1.0f);
         }
      }
      else
         e = clamp((c.emit.w - length(p - xyz(c.emit))) / c.lo.w + 0.5f, 0.0f, 1.0f);
      emit[id] = kind[id] != 0u ? 0.0f : e;
   }
   kernel void smokeCentre(const device float4* vel [[buffer(0)]], device float4* centre [[buffer(1)]],
                           constant SmokeP& c [[buffer(2)]], uint id [[thread_position_in_grid]])
   {
      const int3 a = smokeCellAt(c.n, id);
      const float4 v = vel[smokeFace(c.n, a.x, a.y, a.z)];
      centre[id] = float4((v.x + vel[smokeFace(c.n, a.x + 1, a.y, a.z)].x) * 0.5f / c.lo.w,
                          (v.y + vel[smokeFace(c.n, a.x, a.y + 1, a.z)].y) * 0.5f / c.lo.w,
                          (v.z + vel[smokeFace(c.n, a.x, a.y, a.z + 1)].z) * 0.5f / c.lo.w, 0.0f);
   }
   inline float3 smokeFacePoint(int3 a, int k)
   {
      return float3(a) + float3(k == 0 ? 0.0f : 0.5f, k == 1 ? 0.0f : 0.5f, k == 2 ? 0.0f : 0.5f);
   }
   inline bool smokeHasFace(int4 n, int3 a, int k)
   {
      return (k == 0 || a.x < n.x) && (k == 1 || a.y < n.y) && (k == 2 || a.z < n.z);
   }
   kernel void smokeCarrySpeed(const device float4* vel [[buffer(0)]], const device float4* centre [[buffer(1)]],
                               device float4* to [[buffer(2)]], constant SmokeP& c [[buffer(3)]],
                               uint id [[thread_position_in_grid]])
   {
      const int3 a = smokeFaceAt(c.n, id);
      float r[3];
      for (int k = 0; k < 3; k++)
         r[k] = smokeHasFace(c.n, a, k)
                   ? smokeFaceSample(vel, c.n, smokeTrace(centre, c.n, smokeFacePoint(a, k), c.dt), k).x : 0.0f;
      to[id] = float4(r[0], r[1], r[2], 0.0f);
   }
   /* The same trip backwards shows what the blending lost; half of it goes back in, within the range it came from. */
   kernel void smokeSharpSpeed(const device float4* vel [[buffer(0)]], const device float4* centre [[buffer(1)]],
                               const device float4* once [[buffer(2)]], device float4* to [[buffer(3)]],
                               constant SmokeP& c [[buffer(4)]], uint id [[thread_position_in_grid]])
   {
      const int3 a = smokeFaceAt(c.n, id);
      float r[3];
      for (int k = 0; k < 3; k++)
      {
         r[k] = 0.0f;
         if (!smokeHasFace(c.n, a, k))
            continue;
         const float3 p = smokeFacePoint(a, k);
         const float3 from = smokeFaceSample(vel, c.n, smokeTrace(centre, c.n, p, c.dt), k);
         const float again = smokeFaceSample(once, c.n, smokeTrace(centre, c.n, p, -c.dt), k).x;
         r[k] = clamp(smokePart(once[id], k) + 0.5f * (smokePart(vel[id], k) - again), from.y, from.z);
      }
      to[id] = float4(r[0], r[1], r[2], 0.0f);
   }
   inline bool smokeInside(int4 n, float3 p)
   {
      return p.x >= 0.0f && p.y >= 0.0f && p.z >= 0.0f && p.x <= (float)n.x && p.y <= (float)n.y && p.z <= (float)n.z;
   }
   kernel void smokeCarry(const device float4* s [[buffer(0)]], const device float4* centre [[buffer(1)]],
                          device float4* to [[buffer(2)]], constant SmokeP& c [[buffer(3)]],
                          uint id [[thread_position_in_grid]])
   {
      const float3 from = smokeTrace(centre, c.n, float3(smokeCellAt(c.n, id)) + float3(0.5f), c.dt);
      to[id] = smokeInside(c.n, from) ? smokeSample(s, c.n, from - float3(0.5f)) : float4(0.0f);
   }
   kernel void smokeSharp(const device float4* s [[buffer(0)]], const device float4* centre [[buffer(1)]],
                          const device float4* once [[buffer(2)]], device float4* to [[buffer(3)]],
                          constant SmokeP& c [[buffer(4)]], uint id [[thread_position_in_grid]])
   {
      const float3 p = float3(smokeCellAt(c.n, id)) + float3(0.5f);
      const float3 from = smokeTrace(centre, c.n, p, c.dt);
      const float3 ahead = smokeTrace(centre, c.n, p, -c.dt);
      to[id] = once[id];
      if (!smokeInside(c.n, from) || !smokeInside(c.n, ahead))
         return;
      const float4 guess = once[id] + (s[id] - smokeSample(once, c.n, ahead - float3(0.5f))) * 0.5f;
      const float3 q = clamp(from - float3(0.5f), float3(0.0f), float3((float)(c.n.x - 1), (float)(c.n.y - 1), (float)(c.n.z - 1)));
      const int base = smokeCell(c.n, min((int)q.x, c.n.x - 2), min((int)q.y, c.n.y - 2), min((int)q.z, c.n.z - 2));
      float4 lo = s[base];
      float4 hi = lo;
      for (int i = 1; i < 8; i++)
      {
         const float4 v = s[base + (i & 1) + c.n.x * (((i >> 1) & 1) + c.n.y * (i >> 2))];
         lo = float4(min(lo.x, v.x), min(lo.y, v.y), min(lo.z, v.z), min(lo.w, v.w));
         hi = float4(max(hi.x, v.x), max(hi.y, v.y), max(hi.z, v.z), max(hi.w, v.w));
      }
      to[id] = float4(clamp(guess.x, lo.x, hi.x), clamp(guess.y, lo.y, hi.y), clamp(guess.z, lo.z, hi.z), clamp(guess.w, lo.w, hi.w));
   }
)
SIM_SHARED(kSmokePush,
   /* Emits, burns and cools. `grow` is how fast each cell wants to swell. */
   kernel void smokeBurn(device float4* s [[buffer(0)]], const device float* emit [[buffer(1)]],
                         const device uint* kind [[buffer(2)]], device float* grow [[buffer(3)]],
                         constant SmokeP& c [[buffer(4)]], uint id [[thread_position_in_grid]])
   {
      if (kind[id] != 0u)
      {
         s[id] = float4(0.0f);
         grow[id] = 0.0f;
         return;
      }
      float4 v = s[id];
      const float e = emit[id] * c.dt;
      v.x += c.give.x * e;
      v.y += c.give.y * e;
      v.z += c.give.z * e;
      const float burnt = min(v.z, c.keep.z * c.dt * (0.25f + v.z));
      v.z -= burnt;
      v.y += burnt * 3.0f;
      v.x += burnt * c.keep.w;
      v.x *= c.keep.x;
      v.y *= c.keep.y;
      const float invDt = 1.0f / c.dt;
      const float burntRate = burnt * invDt;
      /* Flame shows while fuel burns and dies within a few frames after. */
      v.w = max(v.w * c.flame, min(4.0f, burntRate));
      s[id] = v;
      grow[id] = c.expansion * burntRate * c.lo.w;
   }
   kernel void smokeCurl(const device float4* centre [[buffer(0)]], device float4* curl [[buffer(1)]],
                         constant SmokeP& c [[buffer(2)]], uint id [[thread_position_in_grid]])
   {
      const int3 a = smokeCellAt(c.n, id);
      const float4 l = centre[smokeCell(c.n, max(a.x - 1, 0), a.y, a.z)];
      const float4 r = centre[smokeCell(c.n, min(a.x + 1, c.n.x - 1), a.y, a.z)];
      const float4 d = centre[smokeCell(c.n, a.x, max(a.y - 1, 0), a.z)];
      const float4 u = centre[smokeCell(c.n, a.x, min(a.y + 1, c.n.y - 1), a.z)];
      const float4 b = centre[smokeCell(c.n, a.x, a.y, max(a.z - 1, 0))];
      const float4 f = centre[smokeCell(c.n, a.x, a.y, min(a.z + 1, c.n.z - 1))];
      const float3 w = float3((u.z - d.z) - (f.y - b.y), (f.x - b.x) - (r.z - l.z), (r.y - l.y) - (u.x - d.x)) * 0.5f;
      curl[id] = float4(w, length(w));
   }
   /* What pushes on the air in a cell: heat up, smoke down, small swirls kept alive, wind. */
   kernel void smokeForces(const device float4* s [[buffer(0)]], const device float4* curl [[buffer(1)]],
                           const device float4* centre [[buffer(2)]], const device WindField* fields [[buffer(3)]],
                           constant WindUse& use [[buffer(4)]], device float4* push [[buffer(5)]],
                           constant SmokeP& c [[buffer(6)]], uint id [[thread_position_in_grid]])
   {
      const int3 a = smokeCellAt(c.n, id);
      const float4 v = s[id];
      float3 f = float3(0.0f, c.force.x * v.y - c.force.y * v.x, 0.0f);
      const float3 g = float3(curl[smokeCell(c.n, min(a.x + 1, c.n.x - 1), a.y, a.z)].w - curl[smokeCell(c.n, max(a.x - 1, 0), a.y, a.z)].w,
                              curl[smokeCell(c.n, a.x, min(a.y + 1, c.n.y - 1), a.z)].w - curl[smokeCell(c.n, a.x, max(a.y - 1, 0), a.z)].w,
                              curl[smokeCell(c.n, a.x, a.y, min(a.z + 1, c.n.z - 1))].w - curl[smokeCell(c.n, a.x, a.y, max(a.z - 1, 0))].w);
      const float gl = length(g);
      if (gl > 1e-6f)
         f += cross(g / gl, xyz(curl[id])) * (c.force.z * c.lo.w * 4.0f);
      const float3 p = xyz(c.lo) + (float3(a) + float3(0.5f)) * c.lo.w;
      const float body = min(1.0f, v.x + v.y + v.z);
      if (c.force.w > 0.0f && body > 0.001f)
         f += windCurl(p * 3.0f + float3(0.0f, -c.time * 0.8f, 0.0f), 91u) * (c.force.w * 2.0f * body);
      if (use.count > 0)
         f += windAt(fields, use, p) * 0.5f - xyz(centre[id]) * (c.lo.w * 1.5f);   /* air is carried up to the wind's speed, not past it */
      push[id] = float4(f, 0.0f);
   }
   kernel void smokePush(device float4* vel [[buffer(0)]], const device float4* push [[buffer(1)]],
                         const device float* emit [[buffer(2)]], const device uint* kind [[buffer(3)]],
                         constant SmokeP& c [[buffer(4)]], uint id [[thread_position_in_grid]])
   {
      const int3 a = smokeFaceAt(c.n, id);
      const int4 n = c.n;
      float r[3];
      for (int k = 0; k < 3; k++)
      {
         r[k] = 0.0f;
         if (!smokeHasFace(n, a, k))
            continue;
         const int bx = a.x - (k == 0 ? 1 : 0);
         const int by = a.y - (k == 1 ? 1 : 0);
         const int bz = a.z - (k == 2 ? 1 : 0);
         if (smokeSolid(kind, n, a.x, a.y, a.z) || smokeSolid(kind, n, bx, by, bz))
            continue;
         const bool hi = a.x < n.x && a.y < n.y && a.z < n.z;
         const bool lo = bx >= 0 && by >= 0 && bz >= 0;
         const int ih = hi ? smokeCell(n, a.x, a.y, a.z) : smokeCell(n, bx, by, bz);
         const int il = lo ? smokeCell(n, bx, by, bz) : ih;
         r[k] = smokePart(vel[id], k) + (smokePart(push[ih], k) + smokePart(push[il], k)) * 0.5f * c.dt;
         if (k == 1)
         {
            const float e = max(emit[ih], emit[il]);
            r[k] = mix(r[k], max(r[k], c.give.w), e);
         }
      }
      vel[id] = float4(r[0], r[1], r[2], 0.0f);
   }
   kernel void smokeSqueeze(const device float4* vel [[buffer(0)]], const device float* grow [[buffer(1)]],
                            const device uint* kind [[buffer(2)]], device float* rhs [[buffer(3)]],
                            constant SmokeP& c [[buffer(4)]], uint id [[thread_position_in_grid]])
   {
      const int3 a = smokeCellAt(c.n, id);
      const float4 v = vel[smokeFace(c.n, a.x, a.y, a.z)];
      const float out = vel[smokeFace(c.n, a.x + 1, a.y, a.z)].x - v.x + vel[smokeFace(c.n, a.x, a.y + 1, a.z)].y - v.y +
                        vel[smokeFace(c.n, a.x, a.y, a.z + 1)].z - v.z;
      rhs[id] = kind[id] != 0u ? 0.0f : grow[id] - out;
   }
   /* Speed change across a face: pressure is zero right at an open side, so that half cell counts double. */
   kernel void smokeRelease(device float4* vel [[buffer(0)]], const device float* p [[buffer(1)]],
                            const device uint* kind [[buffer(2)]], constant SmokeP& c [[buffer(3)]],
                            uint id [[thread_position_in_grid]])
   {
      const int3 a = smokeFaceAt(c.n, id);
      const int4 n = c.n;
      float r[3];
      for (int k = 0; k < 3; k++)
      {
         r[k] = 0.0f;
         if (!smokeHasFace(n, a, k))
            continue;
         const int bx = a.x - (k == 0 ? 1 : 0);
         const int by = a.y - (k == 1 ? 1 : 0);
         const int bz = a.z - (k == 2 ? 1 : 0);
         if (smokeSolid(kind, n, a.x, a.y, a.z) || smokeSolid(kind, n, bx, by, bz))
            continue;
         const bool hi = a.x < n.x && a.y < n.y && a.z < n.z;
         const bool lo = bx >= 0 && by >= 0 && bz >= 0;
         const float ph = hi ? p[smokeCell(n, a.x, a.y, a.z)] : 0.0f;
         const float pl = lo ? p[smokeCell(n, bx, by, bz)] : 0.0f;
         r[k] = smokePart(vel[id], k) - (ph - pl) * (hi && lo ? 1.0f : 2.0f);
      }
      vel[id] = float4(r[0], r[1], r[2], 0.0f);
   }
)
SIM_SHARED(kSmokeSolve,
   /* The six neighbours of a cell: x their pressures' sum, y how many count. */
   inline float2 smokeAround(const device float* p, const device uint* kind, int4 n, int3 a)
   {
      float sum = 0.0f;
      float count = 0.0f;
      for (int i = 0; i < 6; i++)
      {
         const int s = (i & 1) == 0 ? -1 : 1;
         const int x = a.x + (i < 2 ? s : 0);
         const int y = a.y + (i >= 2 && i < 4 ? s : 0);
         const int z = a.z + (i >= 4 ? s : 0);
         if (smokeSolid(kind, n, x, y, z))
            continue;
         if (x < 0 || y < 0 || z < 0 || x >= n.x || y >= n.y || z >= n.z)
            count += 2.0f;
         else
         {
            sum += p[smokeCell(n, x, y, z)];
            count += 1.0f;
         }
      }
      return float2(sum, count);
   }
   kernel void smokeSmooth(device float* p [[buffer(0)]], const device float* rhs [[buffer(1)]],
                           const device uint* kind [[buffer(2)]], constant SmokeLevelP& c [[buffer(3)]],
                           uint id [[thread_position_in_grid]])
   {
      const int3 a = smokeCellAt(c.n, id);
      if (((a.x + a.y + a.z) & 1) != c.colour || kind[id] != 0u)
         return;
      const float2 around = smokeAround(p, kind, c.n, a);
      p[id] = around.y > 0.0f ? (rhs[id] + around.x) / around.y : 0.0f;
   }
   kernel void smokeLeft(const device float* p [[buffer(0)]], const device float* rhs [[buffer(1)]],
                         const device uint* kind [[buffer(2)]], device float* r [[buffer(3)]],
                         constant SmokeLevelP& c [[buffer(4)]], uint id [[thread_position_in_grid]])
   {
      const float2 around = smokeAround(p, kind, c.n, smokeCellAt(c.n, id));
      r[id] = kind[id] != 0u ? 0.0f : rhs[id] - (p[id] * around.y - around.x);
   }
   /* A coarse cell is solid when all eight below it are. */
   kernel void smokeCoarseKind(const device uint* fine [[buffer(0)]], device uint* kind [[buffer(1)]],
                               constant SmokeLevelP& c [[buffer(2)]], uint id [[thread_position_in_grid]])
   {
      const int3 a = smokeCellAt(c.n, id);
      uint all = 1u;
      for (int i = 0; i < 8; i++)
         all &= fine[smokeCell(c.up, a.x * 2 + (i & 1), a.y * 2 + ((i >> 1) & 1), a.z * 2 + (i >> 2))];
      kind[id] = all;
   }
   kernel void smokeCoarser(const device float* r [[buffer(0)]], device float* rhs [[buffer(1)]],
                            device float* p [[buffer(2)]], constant SmokeLevelP& c [[buffer(3)]],
                            uint id [[thread_position_in_grid]])
   {
      const int3 a = smokeCellAt(c.n, id);
      float sum = 0.0f;
      for (int i = 0; i < 8; i++)
         sum += r[smokeCell(c.up, a.x * 2 + (i & 1), a.y * 2 + ((i >> 1) & 1), a.z * 2 + (i >> 2))];
      rhs[id] = sum * 0.5f;
      p[id] = 0.0f;
   }
   kernel void smokeFiner(device float* p [[buffer(0)]], const device uint* kind [[buffer(1)]],
                          const device float* coarse [[buffer(2)]], const device uint* coarseKind [[buffer(3)]],
                          constant SmokeLevelP& c [[buffer(4)]], uint id [[thread_position_in_grid]])
   {
      if (kind[id] != 0u)
         return;
      const int3 a = smokeCellAt(c.n, id);
      float sum = 0.0f;
      float weight = 0.0f;
      for (int i = 0; i < 8; i++)
      {
         const int x = a.x / 2 + ((i & 1) == 0 ? 0 : ((a.x & 1) == 0 ? -1 : 1));
         const int y = a.y / 2 + (((i >> 1) & 1) == 0 ? 0 : ((a.y & 1) == 0 ? -1 : 1));
         const int z = a.z / 2 + ((i >> 2) == 0 ? 0 : ((a.z & 1) == 0 ? -1 : 1));
         const float w = ((i & 1) == 0 ? 0.75f : 0.25f) * (((i >> 1) & 1) == 0 ? 0.75f : 0.25f) * ((i >> 2) == 0 ? 0.75f : 0.25f);
         if (smokeSolid(coarseKind, c.up, x, y, z))
            continue;
         weight += w;
         if (x >= 0 && y >= 0 && z >= 0 && x < c.up.x && y < c.up.y && z < c.up.z)
            sum += w * coarse[smokeCell(c.up, x, y, z)];
      }
      if (weight > 0.0f)
         p[id] += sum / weight;
   }
)
SIM_SHARED(kSmokeLook,
   /* The fire's light in blocks of 4x4x4 cells, spread outward a little each pass. */
   kernel void smokeGlow(const device float4* s [[buffer(0)]], device float4* glow [[buffer(1)]],
                         constant SmokeP& c [[buffer(2)]], constant SmokeLevelP& g [[buffer(3)]],
                         uint id [[thread_position_in_grid]])
   {
      const int3 a = smokeCellAt(g.n, id);
      float sum = 0.0f;
      for (int i = 0; i < 64; i++)
         sum += s[smokeCell(c.n, a.x * 4 + (i & 3), a.y * 4 + ((i >> 2) & 3), a.z * 4 + (i >> 4))].w;
      sum /= 64.0f;
      glow[id] = float4(sum, sum, 0.0f, 0.0f);
   }
   kernel void smokeSpread(const device float4* from [[buffer(0)]], device float4* to [[buffer(1)]],
                           constant SmokeLevelP& g [[buffer(2)]], uint id [[thread_position_in_grid]])
   {
      const int3 a = smokeCellAt(g.n, id);
      float sum = 0.0f;
      for (int i = 0; i < 6; i++)
      {
         const int s = (i & 1) == 0 ? -1 : 1;
         const int x = a.x + (i < 2 ? s : 0);
         const int y = a.y + (i >= 2 && i < 4 ? s : 0);
         const int z = a.z + (i >= 4 ? s : 0);
         if (x >= 0 && y >= 0 && z >= 0 && x < g.n.x && y < g.n.y && z < g.n.z)
            sum += from[smokeCell(g.n, x, y, z)].x;
      }
      to[id] = float4(from[id].y + sum * (0.94f / 6.0f), from[id].y, 0.0f, 0.0f);
   }
   kernel void smokePack(const device float4* s [[buffer(0)]], const device float4* glow [[buffer(1)]],
                         const device uint* kind [[buffer(2)]], device float4* to [[buffer(3)]],
                         constant SmokeP& c [[buffer(4)]], constant SmokeLevelP& g [[buffer(5)]],
                         uint id [[thread_position_in_grid]])
   {
      const int3 a = smokeCellAt(c.n, id);
      const float4 v = s[id];
      float lit = 0.0f;
      if (v.x > 0.0005f)
      {
         /* Toward the light, in steps that grow with distance. */
         float3 p = float3(a);
         float len = 1.0f;
         float thick = 0.0f;
         for (int i = 0; i < 20; i++)
         {
            p += xyz(c.light) * len;
            if (p.x < 0.0f || p.y < 0.0f || p.z < 0.0f || p.x > (float)(c.n.x - 1) || p.y > (float)(c.n.y - 1) || p.z > (float)(c.n.z - 1))
               break;
            thick += smokeSample(s, c.n, p).x * len;
            if (kind[smokeCell(c.n, (int)(p.x + 0.5f), (int)(p.y + 0.5f), (int)(p.z + 0.5f))] != 0u)
            {
               thick = 1e6f;
               break;
            }
            len *= 1.13f;
         }
         lit = exp(-thick * c.lo.w * c.light.w);
      }
      else
         lit = 1.0f;
      to[id] = float4(v.x, v.w, lit, smokeSample(glow, g.n, (float3(a) + float3(0.5f)) * 0.25f - float3(0.5f)).x);
   }
)
#include "nodes/SimSharedEnd.h"

namespace
{
   using namespace simshared;
   simc::Program gSmoke{ kWindSource, kColliderSource, kSmokeBase, kSmokeMove, kSmokePush, kSmokeSolve, kSmokeLook };
   simc::Kernel kShapes = SIM_KERNEL(gSmoke, smokeShapes);
   simc::Kernel kCentre = SIM_KERNEL(gSmoke, smokeCentre);
   simc::Kernel kCarrySpeed = SIM_KERNEL(gSmoke, smokeCarrySpeed);
   simc::Kernel kSharpSpeed = SIM_KERNEL(gSmoke, smokeSharpSpeed);
   simc::Kernel kCarry = SIM_KERNEL(gSmoke, smokeCarry);
   simc::Kernel kSharp = SIM_KERNEL(gSmoke, smokeSharp);
   simc::Kernel kBurn = SIM_KERNEL(gSmoke, smokeBurn);
   simc::Kernel kCurl = SIM_KERNEL(gSmoke, smokeCurl);
   simc::Kernel kForces = SIM_KERNEL(gSmoke, smokeForces);
   simc::Kernel kPush = SIM_KERNEL(gSmoke, smokePush);
   simc::Kernel kSqueeze = SIM_KERNEL(gSmoke, smokeSqueeze);
   simc::Kernel kRelease = SIM_KERNEL(gSmoke, smokeRelease);
   simc::Kernel kSmooth = SIM_KERNEL(gSmoke, smokeSmooth);
   simc::Kernel kLeft = SIM_KERNEL(gSmoke, smokeLeft);
   simc::Kernel kCoarseKind = SIM_KERNEL(gSmoke, smokeCoarseKind);
   simc::Kernel kCoarser = SIM_KERNEL(gSmoke, smokeCoarser);
   simc::Kernel kFiner = SIM_KERNEL(gSmoke, smokeFiner);
   simc::Kernel kGlow = SIM_KERNEL(gSmoke, smokeGlow);
   simc::Kernel kSpread = SIM_KERNEL(gSmoke, smokeSpread);
   simc::Kernel kPack = SIM_KERNEL(gSmoke, smokePack);

   constexpr int kBlock = 8;        // grid sides are whole blocks, so three halvings always work
   constexpr int kCycles = 2;
   constexpr int kGlowPasses = 10;
}

SmokeSolver::SmokeSolver() {}

void SmokeSolver::SetCollider(const std::vector<float>& tris, const std::vector<float>& normals)
{
   mCollider = SimCollider();
   if (!tris.empty())
      mCollider.Build(tris, normals, 0.0f, 0.02f, 96);
}

void SmokeSolver::SetEmitter(const std::vector<float>& tris, const std::vector<float>& normals)
{
   mEmitter = SimCollider();
   if (!tris.empty())
      mEmitter.Build(tris, normals, 0.0f, 0.02f, 96);
}

bool SmokeSolver::EnsureGrid(const Settings& s)
{
   const float longest = std::max({ 0.1f, s.size[0], s.size[1], s.size[2] });
   const float h = longest / (float)std::clamp(s.detail, 16, 256);
   int n[3];
   for (int k = 0; k < 3; k++)
      n[k] = std::max(kBlock, (int)std::lround(std::max(0.1f, s.size[k]) / h / kBlock) * kBlock);
   bool same = !mLevels.empty() && h == mH && s.floor == mFloor;
   for (int k = 0; k < 3; k++)
      same = same && n[k] == mN[k] && s.lo[k] == mLo[k];
   if (same)
      return true;
   const bool shape = mLevels.empty() || n[0] != mN[0] || n[1] != mN[1] || n[2] != mN[2];
   mH = h;
   mFloor = s.floor;
   for (int k = 0; k < 3; k++)
   {
      mN[k] = n[k];
      mLo[k] = s.lo[k];
   }
   if (!shape)
      return true;
   mFresh = true;
   const size_t cells = Cells(), faces = (size_t)(n[0] + 1) * (n[1] + 1) * (n[2] + 1);
   bool ok = mCentre.Ensure(cells * 16) && mCurl.Ensure(cells * 16) && mPush.Ensure(cells * 16) &&
             mEmitMask.Ensure(cells * 4) && mPack.Ensure(cells * 16) && mEmpty.Ensure(64) && mFieldBuf.Ensure(8 * sizeof(WindField));
   for (int i = 0; i < 3; i++)
      ok = ok && mVel[i].Ensure(faces * 16) && mS[i].Ensure(cells * 16);
   for (int i = 0; i < 2; i++)
      ok = ok && mGlow[i].Ensure(std::max<size_t>(64, cells / 64 * 16));
   mLevels.clear();
   for (int i = 0; i < 4 && ok; i++)
   {
      Level l;
      size_t count = 1;
      for (int k = 0; k < 3; k++)
      {
         l.n[k] = n[k] >> i;
         count *= (size_t)l.n[k];
      }
      ok = l.kind.Ensure(count * 4) && l.p.Ensure(count * 4) && l.rhs.Ensure(count * 4) && l.r.Ensure(count * 4);
      mLevels.push_back(l);
   }
   if (!ok)
      mLevels.clear();
   return ok;
}

static SmokeP Params(const SmokeSolver::Settings& s, const int* n, float h, float dt, float time, bool meshEmitter)
{
   SmokeP p;
   p.n = int4(n[0], n[1], n[2], s.floor ? 1 : 0);
   p.lo = float4(s.lo[0], s.lo[1], s.lo[2], h);
   p.emit = float4(s.emit[0], s.emit[1], s.emit[2], std::max(0.0f, s.radius));
   p.give = float4(s.smoke, s.heat, s.fuel, s.speed);
   p.force = float4(s.buoyancy, s.weight, s.swirl, s.turbulence);
   p.keep = float4(std::exp(-std::max(0.0f, s.fade) * dt), std::exp(-std::max(0.0f, s.cooling) * dt), std::max(0.0f, s.burn), s.soot);
   const float ll = std::max(1e-6f, std::sqrt(s.light[0] * s.light[0] + s.light[1] * s.light[1] + s.light[2] * s.light[2]));
   p.light = float4(s.light[0] / ll, s.light[1] / ll, s.light[2] / ll, std::max(0.0f, s.density));
   p.dt = dt;
   p.time = time;
   p.expansion = s.expansion;
   p.meshEmitter = meshEmitter ? 1 : 0;
   p.flame = std::exp(-7.0f * dt);
   return p;
}

bool SmokeSolver::Run(int steps, float dt, float time, const Settings& s)
{
   if (!EnsureGrid(s))
      return false;
   const size_t cells = Cells(), faces = (size_t)(mN[0] + 1) * (mN[1] + 1) * (mN[2] + 1);
   if (mFresh)
   {
      std::fill_n(mVel[0].As<float>(), faces * 4, 0.0f);
      std::fill_n(mS[0].As<float>(), cells * 4, 0.0f);
      std::fill_n(mLevels[0].p.As<float>(), cells, 0.0f);
      mFresh = false;
   }
   WindUse use;
   use.place = float4(0, 0, 0, 1);
   use.count = s.fields ? (int)std::min<size_t>(8, s.fields->size()) : 0;
   use.pad0 = use.pad1 = 0.0f;
   if (use.count > 0)
      mFieldBuf.Copy(s.fields->data(), (size_t)use.count * sizeof(WindField));

   auto level = [&](size_t i, int colour, int other) {
      SmokeLevelP l;
      l.n = int4(mLevels[i].n[0], mLevels[i].n[1], mLevels[i].n[2], mFloor ? 1 : 0);
      l.up = other < 0 ? l.n : int4(mLevels[(size_t)other].n[0], mLevels[(size_t)other].n[1], mLevels[(size_t)other].n[2], mFloor ? 1 : 0);
      l.colour = colour;
      l.pad0 = l.pad1 = l.pad2 = 0;
      return l;
   };
   auto count = [&](size_t i) { return (size_t)mLevels[i].n[0] * mLevels[i].n[1] * mLevels[i].n[2]; };

   for (int step = 0; step < steps; step++)
   {
      simc::Batch b;
      const SmokeP p = Params(s, mN, mH, dt, time + dt * (float)step, mEmitter.Active());
      use.time = p.time;
      if (step == 0)
      {
         // The emitter may move each frame; it costs one pass over the grid.
         b.Run(kShapes, cells, { mLevels[0].kind, mEmitMask, mCollider.Active() ? mCollider.GridDist() : mEmpty, mCollider.Params(),
                                 mEmitter.Active() ? mEmitter.GridDist() : mEmpty, mEmitter.Params(), p });
         for (size_t i = 1; i < mLevels.size(); i++)
            b.Run(kCoarseKind, count(i), { mLevels[i - 1].kind, mLevels[i].kind, level(i, 0, (int)i - 1) });
      }
      b.Run(kCentre, cells, { mVel[0], mCentre, p });
      b.Run(kCarrySpeed, faces, { mVel[0], mCentre, mVel[1], p });
      b.Run(kSharpSpeed, faces, { mVel[0], mCentre, mVel[1], mVel[2], p });
      b.Run(kCarry, cells, { mS[0], mCentre, mS[1], p });
      b.Run(kSharp, cells, { mS[0], mCentre, mS[1], mS[2], p });
      std::swap(mVel[0], mVel[2]);
      std::swap(mS[0], mS[2]);
      simc::Buffer& grow = mLevels[0].r;
      b.Run(kBurn, cells, { mS[0], mEmitMask, mLevels[0].kind, grow, p });
      b.Run(kCurl, cells, { mCentre, mCurl, p });
      b.Run(kForces, cells, { mS[0], mCurl, mCentre, mFieldBuf, use, mPush, p });
      b.Run(kPush, faces, { mVel[0], mPush, mEmitMask, mLevels[0].kind, p });
      b.Run(kSqueeze, cells, { mVel[0], grow, mLevels[0].kind, mLevels[0].rhs, p });

      auto smooth = [&](size_t i, int passes) {
         for (int k = 0; k < passes * 2; k++)
            b.Run(kSmooth, count(i), { mLevels[i].p, mLevels[i].rhs, mLevels[i].kind, level(i, k & 1, -1) });
      };
      const size_t last = mLevels.size() - 1;
      for (int cycle = 0; cycle < kCycles; cycle++)
      {
         for (size_t i = 0; i < last; i++)
         {
            smooth(i, 2);
            b.Run(kLeft, count(i), { mLevels[i].p, mLevels[i].rhs, mLevels[i].kind, mLevels[i].r, level(i, 0, -1) });
            b.Run(kCoarser, count(i + 1), { mLevels[i].r, mLevels[i + 1].rhs, mLevels[i + 1].p, level(i + 1, 0, (int)i) });
         }
         smooth(last, 16);
         for (size_t i = last; i-- > 0;)
         {
            b.Run(kFiner, count(i), { mLevels[i].p, mLevels[i].kind, mLevels[i + 1].p, mLevels[i + 1].kind, level(i, 0, (int)i + 1) });
            smooth(i, 2);
         }
      }
      b.Run(kRelease, faces, { mVel[0], mLevels[0].p, mLevels[0].kind, p });
      b.Commit();
      if (!b.Wait())
         return false;
   }
   return true;
}

bool SmokeSolver::Look(const Settings& s)
{
   if (mLevels.empty() || mFresh)
      return false;
   const SmokeP p = Params(s, mN, mH, 1.0f / 60.0f, 0.0f, mEmitter.Active());
   SmokeLevelP g;
   g.n = int4(mN[0] / 4, mN[1] / 4, mN[2] / 4, 0);
   g.up = p.n;
   g.colour = g.pad0 = g.pad1 = g.pad2 = 0;
   const size_t blocks = (size_t)g.n.x * g.n.y * g.n.z;
   simc::Batch b;
   b.Run(kGlow, blocks, { mS[0], mGlow[0], p, g });
   for (int i = 0; i < kGlowPasses; i++)
      b.Run(kSpread, blocks, { mGlow[i & 1], mGlow[(i + 1) & 1], g });
   b.Run(kPack, Cells(), { mS[0], mGlow[kGlowPasses & 1], mLevels[0].kind, mPack, p, g });
   b.Commit();
   return b.Wait();
}

float SmokeSolver::Leak() const
{
   if (mLevels.empty())
      return 0.0f;
   const float* v = mVel[0].As<float>();
   const unsigned int* kind = mLevels[0].kind.As<unsigned int>();
   const int4 n(mN[0], mN[1], mN[2], 0);
   float worst = 0.0f, fastest = 1e-6f;
   for (int z = 0; z < n.z; z++)
      for (int y = 0; y < n.y; y++)
         for (int x = 0; x < n.x; x++)
         {
            const float* a = v + (size_t)smokeFace(n, x, y, z) * 4;
            fastest = std::max({ fastest, std::fabs(a[0]), std::fabs(a[1]), std::fabs(a[2]) });
            if (kind[smokeCell(n, x, y, z)] != 0)
               continue;
            worst = std::max(worst, std::fabs(v[(size_t)smokeFace(n, x + 1, y, z) * 4] - a[0] + v[(size_t)smokeFace(n, x, y + 1, z) * 4 + 1] - a[1] +
                                              v[(size_t)smokeFace(n, x, y, z + 1) * 4 + 2] - a[2]));
         }
   return worst / fastest;
}
