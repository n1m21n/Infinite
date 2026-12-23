#include "nodes/ClothSolver.h"

#include <algorithm>
#include <cmath>

#include "nodes/SimCollide.h"
#include "nodes/SimSharedBegin.h"

SIM_SHARED(kClothSource,
   struct ClothP
   {
      enum { kSimConstants = 1 };
      float4 gravity;     /* w: 1 / mass */
      float4 wind;        /* w: turbulence */
      float dt;
      float retain;
      float pull;
      float elapsed;
      float groundHeight;
      float bounce;
      float slide;
      int ground;
      float gap;
      float reach;
      float mu;
      float substeps;
   };
   struct ClothLinkP
   {
      enum { kSimConstants = 1 };
      float k;
      uint first;
   };
   struct ClothLink { uint a; uint b; float rest; float pad; };

   inline float clothNoise(float x, float y, float z)
   {
      const float v = sin(x * 12.9898f + y * 78.233f + z * 37.719f) * 43758.5453f;
      return (v - floor(v)) * 2.0f - 1.0f;
   }
   /* A step of dt to a small step and back: the state holds the last position, not a speed. */
   kernel void clothRescale(device float4* pos [[buffer(0)]], device float4* prev [[buffer(1)]],
                            constant ClothLinkP& c [[buffer(2)]], uint id [[thread_position_in_grid]])
   {
      prev[id] = float4(xyz(pos[id]) - (xyz(pos[id]) - xyz(prev[id])) * c.k, 0.0f);
   }
   kernel void clothMove(device float4* pos [[buffer(0)]], device float4* prev [[buffer(1)]],
                         constant ClothP& c [[buffer(2)]], const device WindField* fields [[buffer(3)]],
                         constant WindUse& use [[buffer(4)]], uint id [[thread_position_in_grid]])
   {
      const float4 at = pos[id];
      const float3 p = xyz(at);
      if (at.w == 0.0f)
      {
         prev[id] = float4(p, 0.0f);
         return;
      }
      float3 a = xyz(c.wind);
      if (c.wind.w > 0.0f)
         a += float3(clothNoise(p.x + c.elapsed, p.y, p.z), clothNoise(p.y, p.z + c.elapsed, p.x),
                     clothNoise(p.z, p.x, p.y + c.elapsed)) * c.wind.w;
      if (use.count > 0)
         a += windAt(fields, use, p);
      a = a * c.gravity.w + xyz(c.gravity);
      const float3 v = (p - xyz(prev[id])) * c.retain;
      prev[id] = float4(p, 0.0f);
      pos[id] = float4(p + v + a * (c.dt * c.dt), at.w);
   }
   kernel void clothLinks(device float4* pos [[buffer(0)]], const device ClothLink* links [[buffer(1)]],
                          constant ClothLinkP& c [[buffer(2)]], uint id [[thread_position_in_grid]])
   {
      const ClothLink l = links[c.first + id];
      const float4 a = pos[l.a];
      const float4 b = pos[l.b];
      const float3 d = xyz(b) - xyz(a);
      const float len = length(d);
      if (len < 1e-6f)
         return;
      const float3 move = d * ((len - l.rest) / len * c.k / (a.w + b.w));
      if (a.w > 0.0f)
         pos[l.a] = float4(xyz(a) + move, a.w);
      if (b.w > 0.0f)
         pos[l.b] = float4(xyz(b) - move, b.w);
   }
   kernel void clothTouch(device float4* pos [[buffer(0)]], device float4* prev [[buffer(1)]],
                          const device float4* rest [[buffer(2)]], constant ClothP& c [[buffer(3)]],
                          const device float4* tris [[buffer(4)]], const device uint* gridTri [[buffer(5)]],
                          const device float* gridDist [[buffer(6)]], constant ColliderP& g [[buffer(7)]],
                          uint id [[thread_position_in_grid]])
   {
      const float4 at = pos[id];
      if (at.w == 0.0f)
         return;
      float3 p = xyz(at);
      float3 q = xyz(prev[id]);
      p += (xyz(rest[id]) - p) * c.pull;
      const ColliderHit hit = colliderNear(tris, gridTri, gridDist, g, p, c.gap, c.reach);
      if (hit.found != 0 && (hit.side < 0.0f ? hit.dist <= c.reach : hit.dist < c.gap))
      {
         const float push = c.gap - hit.side;
         p += hit.normal * push;
         const float3 d = p - q;
         const float dn = dot(d, hit.normal);
         float3 t = d - hit.normal * dn;
         const float tl = length(t);
         const float hold = tl > 1e-9f ? min(1.0f, c.mu * push / tl) : 0.0f;
         p -= t * hold;
         t *= 1.0f - hold;
         q = p - hit.normal * max(0.0f, dn) - t;
      }
      if (c.ground != 0 && p.y < c.groundHeight)
      {
         p.y = c.groundHeight;
         q = float3(p.x - (p.x - q.x) * c.slide, p.y - (q.y - p.y) * c.bounce, p.z - (p.z - q.z) * c.slide);
      }
      pos[id] = float4(p, at.w);
      prev[id] = float4(q, 0.0f);
   }
   kernel void clothNormals(const device float4* pos [[buffer(0)]], const device uint* triPoints [[buffer(1)]],
                            const device uint* start [[buffer(2)]], const device uint* list [[buffer(3)]],
                            device float4* normals [[buffer(4)]], uint id [[thread_position_in_grid]])
   {
      float3 n = float3(0.0f);
      for (uint e = start[id]; e < start[id + 1]; e++)
      {
         const uint t = list[e] * 3;
         const float3 a = xyz(pos[triPoints[t]]);
         n += cross(xyz(pos[triPoints[t + 1]]) - a, xyz(pos[triPoints[t + 2]]) - a);
      }
      const float len = length(n);
      normals[id] = float4(len > 1e-8f ? n / len : n, 0.0f);
   }
)
#include "nodes/SimSharedEnd.h"

using namespace simshared;

namespace
{
   simc::Program gProgram{ kWindSource, kColliderSource, kClothSource };
   simc::Kernel kRescale = SIM_KERNEL(gProgram, clothRescale);
   simc::Kernel kMove = SIM_KERNEL(gProgram, clothMove);
   simc::Kernel kLinks = SIM_KERNEL(gProgram, clothLinks);
   simc::Kernel kTouch = SIM_KERNEL_N(gProgram, clothTouch, 512);
   simc::Kernel kNormals = SIM_KERNEL(gProgram, clothNormals);

   void Widen(simc::Buffer& to, const std::vector<float>& from, const unsigned char* pinned)
   {
      float4* out = to.As<float4>();
      const size_t n = from.size() / 3;
      for (size_t i = 0; i < n; i++)
         out[i] = float4(from[i * 3], from[i * 3 + 1], from[i * 3 + 2], pinned && !pinned[i] ? 1.0f : 0.0f);
   }
   void Narrow(std::vector<float>& to, const simc::Buffer& from, size_t n)
   {
      to.resize(n * 3);
      const float4* in = from.As<float4>();
      for (size_t i = 0; i < n; i++)
      {
         to[i * 3] = in[i].x; to[i * 3 + 1] = in[i].y; to[i * 3 + 2] = in[i].z;
      }
   }
}

void ClothSolver::SetSheet(const std::vector<float>& rest, const std::vector<unsigned char>& pinned,
                           const std::vector<Link>* links, const std::vector<unsigned int>* starts,
                           const std::vector<unsigned int>& trianglePoints,
                           const std::vector<unsigned int>& pointTriStart, const std::vector<unsigned int>& pointTris)
{
   mPoints = pinned.size();
   mPinned = pinned;
   mRest.Ensure(mPoints * 16);
   mPos.Ensure(mPoints * 16);
   mPrev.Ensure(mPoints * 16);
   mNormals.Ensure(mPoints * 16);
   Widen(mRest, rest, nullptr);
   for (int s = 0; s < 2; s++)
   {
      mLinks[s].Upload(links[s]);
      mStarts[s] = starts[s];
   }
   mTriPoints.Upload(trianglePoints);
   mPointTriStart.Upload(pointTriStart);
   mPointTris.Upload(pointTris);
}

void ClothSolver::SetCollider(const std::vector<float>& tris, const std::vector<float>& normals, float reach, float gap)
{
   mCollider.Build(tris, normals, std::max(gap, 0.0f), reach);
}

bool ClothSolver::Run(std::vector<float>& pos, std::vector<float>& prev, std::vector<float>& normals, int steps,
                      float dt, float elapsed, const Settings& s)
{
   if (mPoints == 0 || pos.size() != mPoints * 3)
      return false;
   const int sub = std::max(1, std::min(s.substeps, 40));
   Widen(mPos, pos, mPinned.data());
   Widen(mPrev, prev, nullptr);
   static const std::vector<WindField> kNone(1);
   const bool fields = s.fields && !s.fields->empty();
   mFields.Upload(fields ? *s.fields : kNone);

   ClothP c;
   c.dt = dt / (float)sub;
   c.gravity = float4(s.gravity[0], s.gravity[1], s.gravity[2], s.invMass);
   // The turbulence is a fresh random kick every step; more, smaller kicks add up to less, so they are larger.
   c.wind = float4(s.wind[0], s.wind[1], s.wind[2], s.turbulence * std::sqrt((float)sub));
   c.retain = std::pow(std::max(0.0f, 1.0f - s.damping), 1.0f / (float)sub);
   c.pull = s.pull * dt / (float)sub;
   c.groundHeight = s.groundHeight;
   c.bounce = std::max(0.0f, std::min(s.bounce, 1.0f));
   c.slide = std::pow(std::max(0.0f, 1.0f - s.friction), 1.0f / (float)sub);
   c.ground = s.ground ? 1 : 0;
   c.gap = std::max(0.0f, s.gap);
   c.reach = s.reach;
   c.mu = std::max(0.0f, s.colliderFriction);
   c.substeps = (float)sub;
   WindUse use;
   use.place = float4(s.place[0], s.place[1], s.place[2], s.place[3]);
   use.count = fields ? (int)s.fields->size() : 0;
   // Bending is a weak spring: the small steps share out what one full step's passes did.
   // The links are shared out the same way; at 2 the sheet gives as much as the classic one, and as Blender's
   // (tools/blender-ab: hammock, swing, drapes).
   const float kStretch = 2.0f;
   const float k[2] = { std::min(1.0f, std::max(0.0f, std::min(s.stretch, 1.0f)) * kStretch / (float)sub), s.bend / (float)sub * (sub >= 4 ? 2.0f : 1.0f) };

   simc::Batch batch(mPoints < 1200 && !mCollider.Active());
   ClothLinkP scale;
   scale.first = 0;
   scale.k = 1.0f / (float)sub;
   batch.Run(kRescale, mPoints, { mPos, mPrev, scale });
   for (int step = 0; step < steps; step++)
      for (int i = 0; i < sub; i++)
      {
         c.elapsed = elapsed + dt * ((float)step + (float)(i + 1) / (float)sub);
         use.time = c.elapsed;
         batch.Run(kMove, mPoints, { mPos, mPrev, c, mFields, use });
         for (int set = 0; set < 2; set++)
         {
            // Bending is soft enough to visit every other small step, twice as strongly.
            if (k[set] <= 0.0f || (set == 1 && sub >= 4 && (i & 1)))
               continue;
            for (size_t colour = 0; colour + 1 < mStarts[set].size(); colour++)
            {
               ClothLinkP l;
               l.k = k[set];
               l.first = mStarts[set][colour];
               batch.Run(kLinks, mStarts[set][colour + 1] - l.first, { mPos, mLinks[set], l });
            }
         }
         if (c.pull > 0.0f || c.ground != 0 || mCollider.Active())
            batch.Run(kTouch, mPoints, { mPos, mPrev, mRest, c, mCollider.Tris(), mCollider.GridTri(), mCollider.GridDist(), mCollider.Params() });
      }
   scale.k = (float)sub;
   batch.Run(kRescale, mPoints, { mPos, mPrev, scale });
   batch.Run(kNormals, mPoints, { mPos, mTriPoints, mPointTriStart, mPointTris, mNormals });
   batch.Commit();
   if (!batch.Wait())
      return false;
   Narrow(pos, mPos, mPoints);
   Narrow(prev, mPrev, mPoints);
   Narrow(normals, mNormals, mPoints);
   return true;
}
