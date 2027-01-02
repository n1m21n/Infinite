#include "MeshShading.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace
{
   inline size_t NextPow2(size_t n)
   {
      size_t cap = 16;
      while (cap < n)
         cap <<= 1;
      return cap;
   }

   inline uint64_t HashU64(uint64_t x)
   {
      x ^= x >> 33;
      x *= 0xff51afd7ed558ccdull;
      x ^= x >> 33;
      x *= 0xc4ceb9fe1a85ec53ull;
      return x ^ (x >> 33);
   }
}

void MeshShading::SmoothByAngle(Mesh& mesh, float degrees)
{
   const size_t corners = mesh.indices.size() / 3 * 3, faces = corners / 3;
   if (faces == 0 || mesh.ribbonStart > 0)
      return;

   const size_t nv = mesh.vertices.size();
   const Vertex* verts = mesh.vertices.data();
   const unsigned* idxIn = mesh.indices.data();

   // One number per place (flat open-addressing table, zero per-node heap allocs).
   float lo = 1e30f, hi = -1e30f;
   for (size_t i = 0; i < nv; i++)
   {
      const Vertex& v = verts[i];
      if (std::isfinite(v.px)) { lo = std::min(lo, v.px); hi = std::max(hi, v.px); }
      if (std::isfinite(v.py)) { lo = std::min(lo, v.py); hi = std::max(hi, v.py); }
      if (std::isfinite(v.pz)) { lo = std::min(lo, v.pz); hi = std::max(hi, v.pz); }
   }
   const double unit = std::max((double)hi - lo, 1e-12) * 1e-6;
   const double invUnit = 1.0 / unit;
   std::vector<unsigned> place(nv);
   {
      struct PlaceSlot
      {
         int64_t x, y, z;
         unsigned id = UINT32_MAX;
      };
      const size_t cap = NextPow2(nv + nv / 2 + 1);
      const size_t mask = cap - 1;
      std::vector<PlaceSlot> table(cap);
      auto cell = [&](float q) { return std::isfinite(q) ? (int64_t)std::llround((double)q * invUnit) : INT64_MAX; };
      for (size_t i = 0; i < nv; i++)
      {
         const Vertex& v = verts[i];
         const int64_t cx = cell(v.px), cy = cell(v.py), cz = cell(v.pz);
         uint64_t h = (uint64_t)cx * 0x9E3779B97F4A7C15ull ^ (uint64_t)cy * 0xC2B2AE3D27D4EB4Full ^ (uint64_t)cz * 0x165667B19E3779F9ull;
         size_t slot = (size_t)(h ^ (h >> 31)) & mask;
         while (true)
         {
            PlaceSlot& s = table[slot];
            if (s.id == UINT32_MAX)
            {
               s.x = cx; s.y = cy; s.z = cz; s.id = (unsigned)i;
               place[i] = (unsigned)i;
               break;
            }
            if (s.x == cx && s.y == cy && s.z == cz)
            {
               place[i] = s.id;
               break;
            }
            slot = (slot + 1) & mask;
         }
      }
   }

   std::vector<std::array<float, 3>> normal(faces);
   for (size_t f = 0; f < faces; f++)
   {
      const Vertex &a = verts[idxIn[f * 3]], &b = verts[idxIn[f * 3 + 1]], &c = verts[idxIn[f * 3 + 2]];
      const double u[3] = { (double)b.px - a.px, (double)b.py - a.py, (double)b.pz - a.pz };
      const double w[3] = { (double)c.px - a.px, (double)c.py - a.py, (double)c.pz - a.pz };
      const double n[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
      const double l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
      normal[f] = l > 0.0 && std::isfinite(l) ? std::array<float, 3>{ (float)(n[0] / l), (float)(n[1] / l), (float)(n[2] / l) }
                                              : std::array<float, 3>{ 0, 0, 0 };
   }

   // Corners joined across every edge that is round enough: each set shares one normal.
   std::vector<unsigned> set(corners);
   for (size_t i = 0; i < corners; i++)
      set[i] = (unsigned)i;
   auto find = [&](unsigned i)
   {
      while (set[i] != i)
         i = set[i] = set[set[i]];
      return i;
   };
   auto join = [&](unsigned a, unsigned b) { set[find(a)] = find(b); };

   // Flat edge hash table (count == 0 marks empty slot).
   {
      struct EdgeSlot
      {
         uint64_t key = 0;
         unsigned count = 0;
         unsigned c0 = 0;
         unsigned c1 = 0;
      };
      const size_t cap = NextPow2(corners + corners / 2 + 1);
      const size_t mask = cap - 1;
      std::vector<EdgeSlot> edges(cap);
      const unsigned* placePtr = place.data();

      for (size_t f = 0; f < faces; f++)
      {
         const unsigned base = (unsigned)(f * 3);
         const unsigned p0 = placePtr[idxIn[base]];
         const unsigned p1 = placePtr[idxIn[base + 1]];
         const unsigned p2 = placePtr[idxIn[base + 2]];
         const unsigned pa[3] = { p0, p1, p2 };
         const unsigned pb[3] = { p1, p2, p0 };
         for (unsigned k = 0; k < 3; k++)
         {
            const unsigned a = pa[k], b = pb[k];
            const uint64_t key = a < b ? ((uint64_t)a << 32 | b) : ((uint64_t)b << 32 | a);
            size_t slot = (size_t)HashU64(key) & mask;
            while (true)
            {
               EdgeSlot& e = edges[slot];
               if (e.count == 0)
               {
                  e.key = key;
                  e.count = 1;
                  e.c0 = base + k;
                  break;
               }
               if (e.key == key)
               {
                  if (e.count == 1)
                     e.c1 = base + k;
                  e.count++;
                  break;
               }
               slot = (slot + 1) & mask;
            }
         }
      }

      const float limit = std::cos(std::clamp(degrees, 0.0f, 180.0f) * 3.14159265f / 180.0f) - 1e-5f;
      for (const EdgeSlot& e : edges)
      {
         if (e.count != 2) // empty, border, or more than two faces: sharp
            continue;
         const unsigned a = e.c0, b = e.c1;
         const auto &p = normal[a / 3], &q = normal[b / 3];
         if (p[0] * q[0] + p[1] * q[1] + p[2] * q[2] < limit)
            continue;
         const unsigned a2 = a / 3 * 3 + (a + 1) % 3, b2 = b / 3 * 3 + (b + 1) % 3;
         const bool same = placePtr[idxIn[a]] == placePtr[idxIn[b]]; // both faces run the edge the same way
         join(a, same ? b : b2);
         join(a2, same ? b2 : b);
      }
   }

   // Each face counts by its angle at the corner, so how a flat side is cut into triangles does not show.
   std::vector<std::array<double, 3>> sum(corners, { 0, 0, 0 });
   for (size_t f = 0; f < faces; f++)
   {
      const unsigned base = (unsigned)(f * 3);
      const Vertex& v0 = verts[idxIn[base]];
      const Vertex& v1 = verts[idxIn[base + 1]];
      const Vertex& v2 = verts[idxIn[base + 2]];
      const auto& nf = normal[f];
      const double nf0 = nf[0], nf1 = nf[1], nf2 = nf[2];

      // Edge vectors between the 3 corners (computed once per face).
      const double e01[3] = { (double)v1.px - v0.px, (double)v1.py - v0.py, (double)v1.pz - v0.pz };
      const double e02[3] = { (double)v2.px - v0.px, (double)v2.py - v0.py, (double)v2.pz - v0.pz };
      const double e12[3] = { (double)v2.px - v1.px, (double)v2.py - v1.py, (double)v2.pz - v1.pz };

      const double len01 = e01[0] * e01[0] + e01[1] * e01[1] + e01[2] * e01[2];
      const double len02 = e02[0] * e02[0] + e02[1] * e02[1] + e02[2] * e02[2];
      const double len12 = e12[0] * e12[0] + e12[1] * e12[1] + e12[2] * e12[2];

      auto addCorner = [&](unsigned c, double dotUW, double l2) {
         const double l = std::sqrt(l2);
         const double angle = l > 0.0 ? std::acos(std::clamp(dotUW / l, -1.0, 1.0)) : 0.0;
         std::array<double, 3>& s = sum[find(c)];
         s[0] += nf0 * angle;
         s[1] += nf1 * angle;
         s[2] += nf2 * angle;
      };

      // Corner 0: u = v1 - v0 = e01, w = v2 - v0 = e02
      addCorner(base,     e01[0] * e02[0] + e01[1] * e02[1] + e01[2] * e02[2], len01 * len02);
      // Corner 1: u = v2 - v1 = e12, w = v0 - v1 = -e01
      addCorner(base + 1, -(e12[0] * e01[0] + e12[1] * e01[1] + e12[2] * e01[2]), len12 * len01);
      // Corner 2: u = v0 - v2 = -e02, w = v1 - v2 = -e12
      addCorner(base + 2, e02[0] * e12[0] + e02[1] * e12[1] + e02[2] * e12[2], len02 * len12);
   }

   const bool coloured = mesh.HasVertexColor(), masked = mesh.vertexMask.size() == nv;
   Mesh out;
   out.vertices.reserve(nv);
   if (coloured) out.vertexColor.reserve(nv * 3);
   if (masked) out.vertexMask.reserve(nv);

   // Direct-indexed fast path per old vertex (handles all non-crease vertices
   // in O(1) without hashing), plus a small open-addressing overflow table only
   // for vertices split across multiple smoothing groups.
   std::vector<unsigned> firstSet(nv, UINT32_MAX);
   std::vector<unsigned> firstIdx(nv, 0);

   struct MadeSlot
   {
      uint64_t key = 0;
      unsigned idx = UINT32_MAX;
   };
   std::vector<MadeSlot> overflow;
   size_t overflowCount = 0;

   auto emitVertex = [&](unsigned from, unsigned s) -> unsigned {
      const unsigned newIdx = (unsigned)out.vertices.size();
      Vertex v = verts[from];
      const double sx = sum[s][0], sy = sum[s][1], sz = sum[s][2];
      const double l = std::sqrt(sx * sx + sy * sy + sz * sz);
      if (l > 0.0) { v.nx = (float)(sx / l); v.ny = (float)(sy / l); v.nz = (float)(sz / l); }
      out.vertices.push_back(v);
      if (coloured)
         out.vertexColor.insert(out.vertexColor.end(), &mesh.vertexColor[from * 3], &mesh.vertexColor[from * 3] + 3);
      if (masked)
         out.vertexMask.push_back(mesh.vertexMask[from]);
      return newIdx;
   };

   auto growOverflow = [&](size_t newCap) {
      std::vector<MadeSlot> next(newCap);
      const size_t mask = newCap - 1;
      for (const MadeSlot& old : overflow)
      {
         if (old.idx == UINT32_MAX) continue;
         size_t slot = (size_t)HashU64(old.key) & mask;
         while (next[slot].idx != UINT32_MAX) slot = (slot + 1) & mask;
         next[slot] = old;
      }
      overflow.swap(next);
   };

   std::vector<unsigned> indices(corners);
   for (unsigned c = 0; c < corners; c++)
   {
      const unsigned from = idxIn[c], s = find(c);
      if (firstSet[from] == UINT32_MAX)
      {
         const unsigned newIdx = emitVertex(from, s);
         firstSet[from] = s;
         firstIdx[from] = newIdx;
         indices[c] = newIdx;
         continue;
      }
      if (firstSet[from] == s)
      {
         indices[c] = firstIdx[from];
         continue;
      }
      if (overflow.empty())
         overflow.resize(NextPow2(std::max<size_t>(64, nv / 4)));
      else if ((overflowCount + 1) * 2 >= overflow.size())
         growOverflow(overflow.size() * 2);

      const size_t mask = overflow.size() - 1;
      const uint64_t key = (uint64_t)from << 32 | s;
      size_t slot = (size_t)HashU64(key) & mask;
      while (true)
      {
         MadeSlot& m = overflow[slot];
         if (m.idx == UINT32_MAX)
         {
            const unsigned newIdx = emitVertex(from, s);
            m.key = key;
            m.idx = newIdx;
            overflowCount++;
            indices[c] = newIdx;
            break;
         }
         if (m.key == key)
         {
            indices[c] = m.idx;
            break;
         }
         slot = (slot + 1) & mask;
      }
   }
   mesh.vertices.swap(out.vertices);
   mesh.indices.swap(indices);
   mesh.vertexColor.swap(out.vertexColor);
   mesh.vertexMask.swap(out.vertexMask);
}
