// Fur and hair strands (docs/plans/fur). See MeshOps::Fur in Mesh.h.
#include "Mesh.h"
#include "nodes/SimThreads.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace
{
   struct V3
   {
      float x = 0, y = 0, z = 0;
   };
   V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
   V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
   V3 operator*(V3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
   float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
   V3 Cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
   float Len(V3 a) { return std::sqrt(Dot(a, a)); }
   V3 Norm(V3 a, V3 fallback = { 0, 1, 0 })
   {
      const float l = Len(a);
      return l > 1e-12f ? a * (1.0f / l) : fallback;
   }
   V3 Lerp(V3 a, V3 b, float t) { return a + (b - a) * t; }

   // Small, fast and stable across platforms (no std:: distributions, whose output differs between libraries).
   struct Rng
   {
      uint32_t s;
      explicit Rng(uint32_t seed) : s(seed * 747796405u + 2891336453u) {}
      float Next()
      {
         s = s * 747796405u + 2891336453u;
         uint32_t w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
         w = (w >> 22u) ^ w;
         return (float)(w >> 8) * (1.0f / 16777216.0f);
      }
      // Exact O(log N) LCG jump-ahead (mod 2^32) so parallel chunks produce the
      // bit-for-bit identical sequence as a single sequential pass.
      void Advance(uint64_t delta)
      {
         uint32_t accMult = 1u;
         uint32_t accPlus = 0u;
         uint32_t curMult = 747796405u;
         uint32_t curPlus = 2891336453u;
         while (delta > 0)
         {
            if (delta & 1u)
            {
               accMult = accMult * curMult;
               accPlus = accPlus * curMult + curPlus;
            }
            curPlus = (curMult + 1u) * curPlus;
            curMult = curMult * curMult;
            delta >>= 1;
         }
         s = accMult * s + accPlus;
      }
   };

   // Rotation taking unit `a` onto unit `b` (Rodrigues), applied to v.
   V3 RotateOnto(V3 v, V3 a, V3 b)
   {
      const V3 k = Cross(a, b);
      const float s = Len(k), c = Dot(a, b);
      if (s < 1e-6f)
      {
         if (c > 0.0f)
            return v;
         // Opposite: half turn about any axis perpendicular to a.
         const V3 ax = Norm(std::fabs(a.y) < 0.9f ? Cross(a, { 0, 1, 0 }) : Cross(a, { 1, 0, 0 }));
         return ax * (2.0f * Dot(ax, v)) - v;
      }
      const V3 kn = k * (1.0f / s);
      return v * c + Cross(kn, v) * s + kn * (Dot(kn, v) * (1.0f - c));
   }

   struct Root
   {
      V3 p, n;
      float u = 0, v = 0;
      float c[3] = { 1, 1, 1 };
   };
}

Mesh MeshOps::Fur(const Mesh& in, const FurParams& prm, const Polyline* guide)
{
   Mesh out = in;
   const size_t nv = in.vertices.size(), nf = in.indices.size() / 3;
   if (nf == 0 || !std::isfinite(prm.length) || prm.length <= 0.0f || !std::isfinite(prm.density) || prm.density <= 0.0f)
      return out;
   const bool inColour = in.HasVertexColor();
   if (!inColour)
      out.vertexColor.assign(nv * 3, 1.0f);

   // Area table over the faces fur may grow on.
   std::vector<double> cum(nf, 0.0);
   double total = 0.0;
   for (size_t f = 0; f < nf; f++)
   {
      if (in.FaceSelected(f))
      {
         const Vertex& a = in.vertices[in.indices[f * 3]];
         const Vertex& b = in.vertices[in.indices[f * 3 + 1]];
         const Vertex& c = in.vertices[in.indices[f * 3 + 2]];
         const V3 e1 = { b.px - a.px, b.py - a.py, b.pz - a.pz }, e2 = { c.px - a.px, c.py - a.py, c.pz - a.pz };
         total += 0.5 * Len(Cross(e1, e2));
      }
      cum[f] = total;
   }
   if (total <= 0.0)
      return out;

   const int kClump = 8;
   const int maxStrands = std::clamp(prm.maxStrands, 1, 400000);
   const double want = std::min<double>(prm.density * total * 1e4, (double)maxStrands);
   const int clumps = std::max(1, (int)std::ceil(want / kClump));
   const int segs = std::clamp(prm.segments, 1, 32);
   const int pts = segs + 1;
   const float clumpRadius = prm.length * 0.35f;

   auto sampleRoot = [&](float r0, float r1, float r2) {
      const double target = r0 * total;
      size_t f = (size_t)(std::lower_bound(cum.begin(), cum.end(), target) - cum.begin());
      f = std::min(f, nf - 1);
      while (f < nf - 1 && !in.FaceSelected(f)) f++;
      float b1 = r1, b2 = r2;
      if (b1 + b2 > 1.0f) { b1 = 1.0f - b1; b2 = 1.0f - b2; }
      const float b0 = 1.0f - b1 - b2;
      const unsigned ia = in.indices[f * 3], ib = in.indices[f * 3 + 1], ic = in.indices[f * 3 + 2];
      const Vertex& a = in.vertices[ia];
      const Vertex& b = in.vertices[ib];
      const Vertex& c = in.vertices[ic];
      Root r;
      r.p = { a.px * b0 + b.px * b1 + c.px * b2, a.py * b0 + b.py * b1 + c.py * b2, a.pz * b0 + b.pz * b1 + c.pz * b2 };
      const V3 fn = Norm(Cross({ b.px - a.px, b.py - a.py, b.pz - a.pz }, { c.px - a.px, c.py - a.py, c.pz - a.pz }));
      r.n = Norm({ a.nx * b0 + b.nx * b1 + c.nx * b2, a.ny * b0 + b.ny * b1 + c.ny * b2, a.nz * b0 + b.nz * b1 + c.nz * b2 }, fn);
      r.u = a.u * b0 + b.u * b1 + c.u * b2;
      r.v = a.v * b0 + b.v * b1 + c.v * b2;
      if (inColour)
         for (int k = 0; k < 3; k++)
            r.c[k] = in.vertexColor[ia * 3 + k] * b0 + in.vertexColor[ib * 3 + k] * b1 + in.vertexColor[ic * 3 + k] * b2;
      return r;
   };

   // The guide, resampled by arc length to `pts` points, as offsets from its first point in units of its length.
   std::vector<V3> shape;
   V3 shapeDir = { 0, 1, 0 };
   if (guide && guide->Count() >= 2)
   {
      float len = 0.0f;
      for (size_t i = 1; i < guide->Count(); i++)
      {
         const float* a = &guide->points[(i - 1) * 3];
         const float* b = &guide->points[i * 3];
         len += Len({ b[0] - a[0], b[1] - a[1], b[2] - a[2] });
      }
      if (len > 1e-6f)
      {
         float p0[3], t0[3];
         MeshOps::SamplePolyline(*guide, 0.0f, p0, t0);
         for (int j = 0; j < pts; j++)
         {
            float q[3], t[3];
            MeshOps::SamplePolyline(*guide, (float)j / segs, q, t);
            shape.push_back(V3 { q[0] - p0[0], q[1] - p0[1], q[2] - p0[2] } * (1.0f / len));
         }
         shapeDir = Norm(shape[1] - shape[0]);
      }
   }

   const V3 comb = { prm.comb[0], prm.comb[1], prm.comb[2] };
   const V3 down = { 0, -1, 0 };
   const Rng baseRng((uint32_t)prm.seed * 2654435761u + 17u);
   const size_t strands = (size_t)clumps * kClump;
   const size_t vertsPerStrand = (size_t)pts * 2;
   const size_t indsPerStrand = (size_t)segs * 6;
   const size_t baseVerts = nv;
   const size_t baseInds = in.indices.size();

   // Pre-size all output buffers once so each clump writes directly into its
   // disjoint slice without per-vertex push_back or reallocation overhead.
   out.vertices.resize(baseVerts + strands * vertsPerStrand);
   out.indices.resize(baseInds + strands * indsPerStrand);
   out.vertexColor.resize((baseVerts + strands * vertsPerStrand) * 3);
   if (!in.faceMask.empty())
      out.faceMask.resize(out.faceMask.size() + strands * (size_t)segs * 2, 1);
   if (!in.selectionGroup.empty())
      out.selectionGroup.resize(out.selectionGroup.size() + strands * (size_t)segs * 2, 0xFFFFFFF0u);

   // Precompute segment parameter tables (segs <= 32, pts <= 33).
   float tTable[33];
   float wTable[33];
   for (int j = 0; j < pts; j++)
   {
      const float t = (float)j / segs;
      tTable[j] = t;
      wTable[j] = 0.5f * 1.5707963f * prm.width * (1.0f - 0.8f * t);
   }

   const bool hasClump = prm.clump > 0.0f;
   const bool hasCurl = prm.curl > 0.0f;
   const bool hasShape = !shape.empty();
   const bool tangentNormals = (prm.normals == 1);
   const uint64_t callsPerClump = hasClump
      ? (uint64_t)(4 + kClump * 4)
      : (uint64_t)(4 + 2 + (kClump - 1) * 5);

   Vertex* const vOutBase = out.vertices.data();
   float* const cOutBase = out.vertexColor.data();
   unsigned* const iOutBase = out.indices.data();

   auto processClumpRange = [&](size_t kBegin, size_t kEnd) {
      Rng rng = baseRng;
      rng.Advance((uint64_t)kBegin * callsPerClump);

      V3 lead[33];
      V3 path[33];

      auto grow = [&](const Root& r, float L, V3* o) {
         const V3 d0 = Norm(r.n + comb, r.n);
         if (!hasShape)
         {
            for (int j = 0; j < pts; j++)
            {
               const float t = tTable[j];
               o[j] = r.p + (d0 * t) * L + down * (prm.gravity * L * t * t);
            }
         }
         else
         {
            for (int j = 0; j < pts; j++)
            {
               const float t = tTable[j];
               o[j] = r.p + RotateOnto(shape[j], shapeDir, d0) * L + down * (prm.gravity * L * t * t);
            }
         }
      };

      for (size_t k = kBegin; k < kEnd; k++)
      {
         // Stratified over the area table so strands cover the surface evenly.
         const Root lr = hasClump ? sampleRoot(((int)k + rng.Next()) / clumps, rng.Next(), rng.Next())
                                  : sampleRoot(((int)k * kClump + rng.Next()) / (float)strands, rng.Next(), rng.Next());
         const float leadLen = prm.length * (1.0f - prm.lengthJitter * rng.Next());
         if (hasClump)
            grow(lr, leadLen, lead);
         const V3 t1 = Norm(std::fabs(lr.n.y) < 0.9f ? Cross(lr.n, { 0, 1, 0 }) : Cross(lr.n, { 1, 0, 0 }));
         const V3 t2 = Cross(lr.n, t1);

         for (int m = 0; m < kClump; m++)
         {
            Root r = lr;
            if (hasClump)
            {
               const float ang = 6.2831853f * rng.Next(), rad = clumpRadius * std::sqrt(rng.Next());
               r.p = lr.p + (t1 * std::cos(ang) + t2 * std::sin(ang)) * rad;
            }
            else if (m > 0) // no clumps: every strand its own root, spread evenly over the area table
               r = sampleRoot(((int)k * kClump + m + rng.Next()) / (float)strands, rng.Next(), rng.Next());
            const float L = prm.length * (1.0f - prm.lengthJitter * rng.Next());
            grow(r, L, path);

            // Clump: tips meet the lead strand's path (shifted to share this root), more toward the tip.
            if (hasClump)
            {
               const V3 rootDelta = r.p - lr.p;
               for (int j = 1; j < pts; j++)
               {
                  const float t = tTable[j];
                  const V3 onLead = lead[j] + rootDelta * (1.0f - t);
                  path[j] = Lerp(path[j], onLead, prm.clump * t);
               }
            }

            // Curl: a helix around the strand's own axis, opening toward the tip.
            const float twist = 6.2831853f * rng.Next();
            if (hasCurl)
            {
               const V3 ax = Norm(path[pts - 1] - path[0], r.n);
               const V3 c1 = Norm(std::fabs(ax.y) < 0.9f ? Cross(ax, { 0, 1, 0 }) : Cross(ax, { 1, 0, 0 }));
               const V3 c2 = Cross(ax, c1);
               const float cr = 0.12f * L * prm.curl, turns = 1.0f + 3.0f * prm.curl;
               for (int j = 1; j < pts; j++)
               {
                  const float t = tTable[j], a = twist + 6.2831853f * turns * t;
                  path[j] = path[j] + (c1 * std::cos(a) + c2 * std::sin(a)) * (cr * t);
               }
            }

            // Hoist cos/sin(twist) out of the per-segment ribbon loop.
            const float cosTwist = std::cos(twist);
            const float sinTwist = std::sin(twist);

            const size_t strandIdx = k * (size_t)kClump + (size_t)m;
            const size_t vOff = baseVerts + strandIdx * vertsPerStrand;
            const size_t iOff = baseInds + strandIdx * indsPerStrand;
            const unsigned base = (unsigned)vOff;

            Vertex* vDst = vOutBase + vOff;
            float* cDst = cOutBase + vOff * 3;
            const float cr0 = r.c[0], cr1 = r.c[1], cr2 = r.c[2];

            for (int j = 0; j < pts; j++)
            {
               const V3 T = Norm(j + 1 < pts ? path[j + 1] - path[j] : path[j] - path[j - 1], r.n);
               const V3 b1 = Norm(Cross(T, r.n), t1);
               const V3 b2 = Cross(T, b1);
               const V3 side = b1 * cosTwist + b2 * sinTwist;
               const float w = wTable[j];
               const V3 n = tangentNormals ? T : Norm(Cross(side, T), r.n);
               const V3 q0 = path[j] + side * (-w);
               vDst[0].px = q0.x; vDst[0].py = q0.y; vDst[0].pz = q0.z;
               vDst[0].nx = n.x;  vDst[0].ny = n.y;  vDst[0].nz = n.z;
               vDst[0].u = r.u;   vDst[0].v = r.v;

               const V3 q1 = path[j] + side * w;
               vDst[1].px = q1.x; vDst[1].py = q1.y; vDst[1].pz = q1.z;
               vDst[1].nx = n.x;  vDst[1].ny = n.y;  vDst[1].nz = n.z;
               vDst[1].u = r.u;   vDst[1].v = r.v;

               vDst += 2;
               cDst[0] = cr0; cDst[1] = cr1; cDst[2] = cr2;
               cDst[3] = cr0; cDst[4] = cr1; cDst[5] = cr2;
               cDst += 6;
            }

            unsigned* iDst = iOutBase + iOff;
            for (int j = 0; j < segs; j++)
            {
               const unsigned a = base + (unsigned)(j * 2);
               iDst[0] = a; iDst[1] = a + 1; iDst[2] = a + 3;
               iDst[3] = a; iDst[4] = a + 3; iDst[5] = a + 2;
               iDst += 6;
            }
         }
      }
   };

   SimThreads::ParallelFor((size_t)clumps, 128, processClumpRange);

   out.twoSided = true;
   out.ribbonStart = (unsigned int)in.indices.size();
   return out;
}
