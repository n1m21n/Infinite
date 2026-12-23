#pragma once

#include "nodes/SimShared.h"
#include "nodes/SimSharedBegin.h"

// Wind as the simulations see it (PLAN_SIM_10X D2): one function of place and
// time, the same on the graphics chip and the processor. The Wind Field node
// fills these; cloth, particles, smoke, liquid and sand read them.
SIM_SHARED(kWindSource,
   struct WindField
   {
      float4 push;     /* xyz steady force, w gust amount */
      float4 centre;   /* xyz, w radius (0: everywhere) */
      float4 axis;     /* xyz unit, w swirl strength */
      float4 noise;    /* strength, scale, drift speed, gust rate */
      float4 more;     /* pull to the centre, seed, 0, 0 */
   };
   struct WindUse
   {
      enum { kSimConstants = 1 };
      float4 place;    /* sim space to world: xyz offset, w scale */
      int count;
      float time;
      float pad0;
      float pad1;
   };
   inline uint windHash(int x, int y, int z, uint seed)
   {
      uint h = (uint)x * 0x8da6b343u ^ (uint)y * 0xd8163841u ^ (uint)z * 0xcb1ab31fu ^ seed * 0x9e3779b9u;
      h ^= h >> 15; h *= 0x2c1b3c6du;
      h ^= h >> 12; h *= 0x297a2d39u;
      h ^= h >> 15;
      return h;
   }
   /* The curl of a smooth random field: swirls that neither pile up nor thin out. */
   inline float3 windCurl(float3 p, uint seed)
   {
      const float3 f = floor(p);
      const int3 c = int3(f);
      const float3 u = p - f;
      const float3 s = u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f);
      const float3 d = 30.0f * u * u * (u * (u - 2.0f) + 1.0f);
      float3 gx = float3(0.0f);
      float3 gy = float3(0.0f);
      float3 gz = float3(0.0f);
      for (int i = 0; i < 8; i++)
      {
         const int ox = i & 1;
         const int oy = (i >> 1) & 1;
         const int oz = i >> 2;
         const uint h = windHash(c.x + ox, c.y + oy, c.z + oz, seed);
         const float3 v = float3((float)(h & 1023u), (float)((h >> 10) & 1023u), (float)((h >> 20) & 1023u)) / 511.5f - 1.0f;
         const float wx = ox == 1 ? s.x : 1.0f - s.x;
         const float wy = oy == 1 ? s.y : 1.0f - s.y;
         const float wz = oz == 1 ? s.z : 1.0f - s.z;
         gx += v * ((ox == 1 ? d.x : -d.x) * wy * wz);
         gy += v * (wx * (oy == 1 ? d.y : -d.y) * wz);
         gz += v * (wx * wy * (oz == 1 ? d.z : -d.z));
      }
      return float3(gy.z - gz.y, gz.x - gx.z, gx.y - gy.x);
   }
   inline float windGust(float t, uint seed)
   {
      const float f = floor(t);
      const float u = t - f;
      const float a = (float)(windHash((int)f, 0, 0, seed) & 65535u) / 32767.5f - 1.0f;
      const float b = (float)(windHash((int)f + 1, 0, 0, seed) & 65535u) / 32767.5f - 1.0f;
      return a + (b - a) * u * u * (3.0f - 2.0f * u);
   }
   inline float3 windOne(WindField w, float3 p, float t)
   {
      const float3 r = p - xyz(w.centre);
      const float dist = length(r);
      float fall = 1.0f;
      if (w.centre.w > 0.0f)
      {
         const float q = dist / w.centre.w;
         if (q >= 1.0f)
            return float3(0.0f);
         fall = (1.0f - q * q) * (1.0f - q * q);
      }
      const uint seed = (uint)w.more.y;
      const float3 push = xyz(w.push);
      const float speed = length(push);
      float3 a = push;
      if (w.push.w > 0.0f && speed > 0.0f)
      {
         const float along = dot(p, push) / speed;
         a = push * max(0.0f, 1.0f + w.push.w * windGust(t * w.noise.w - along * 0.35f, seed + 7u));
      }
      if (w.noise.x > 0.0f)
      {
         const float3 way = speed > 0.0f ? push / speed : float3(0.37f, 0.74f, 0.56f);
         const float3 q = (p - way * (w.noise.z * t)) * w.noise.y;
         a += (windCurl(q, seed) + windCurl(q * 2.03f + 17.1f, seed + 1u) * 0.4f) * (w.noise.x * 0.7f);
      }
      if (dist > 1e-5f)
      {
         const float3 ax = xyz(w.axis);
         const float3 side = cross(ax, r);
         const float sl = length(side);
         if (w.axis.w != 0.0f && sl > 1e-5f)
            a += side * (w.axis.w * min(1.0f, sl * 4.0f) / sl);
         a -= r * (w.more.x * min(1.0f, dist * 4.0f) / dist);
      }
      return a * fall;
   }
   inline float3 windAt(const device WindField* w, constant WindUse& use, float3 p)
   {
      float3 a = float3(0.0f);
      const float3 at = p * use.place.w + xyz(use.place);
      for (int i = 0; i < use.count; i++)
         a += windOne(w[i], at, use.time);
      return a;
   }
)
#include "nodes/SimSharedEnd.h"
