#pragma once

// A plain triangle BVH and the hemisphere directions the bakes shoot through it: shared by the Bake node (texture
// bakes) and the per-vertex wear bake the 3D engines read (MeshWear.h).

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace tribvh
{
   struct V3
   {
      float x = 0, y = 0, z = 0;
   };
   inline V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
   inline V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
   inline V3 operator*(V3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
   inline V3 Cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
   inline float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
   inline V3 Norm(V3 a)
   {
      const float l = std::sqrt(Dot(a, a));
      return l > 1e-12f ? a * (1.0f / l) : V3{ 0, 1, 0 };
   }

   // A plain median-split BVH over triangles: enough for the few thousand
   // to few hundred thousand triangles a bake sees.
   struct Bvh
   {
      // Compact 32-byte node (2 nodes per 64-byte cache line).
      // Leaf: count > 0, firstOrRight = first index into `triData`.
      // Interior: count == 0, left child is implicitly (nodeIdx + 1), right child is firstOrRight.
      struct Node
      {
         V3 lo;
         int firstOrRight = 0;
         V3 hi;
         int count = 0;
      };
      struct Tri
      {
         V3 a, e1, e2;
      };
      struct BuildItem
      {
         int triIdx;
         float cx, cy, cz;
      };

      std::vector<Node> nodes;
      std::vector<Tri> triData;

      // Triangles from a flat position list (3 floats a vertex, stride floats apart) and an index list.
      void Build(const float* pos, size_t stride, const unsigned int* idx, size_t indexCount)
      {
         const int n = (int)(indexCount / 3);
         std::vector<Tri> raw(n);
         std::vector<BuildItem> items(n);
         auto P = [&](unsigned int i) { const float* q = pos + (size_t)i * stride; return V3{ q[0], q[1], q[2] }; };
         for (int f = 0; f < n; f++)
         {
            const V3 p0 = P(idx[f * 3]), p1 = P(idx[f * 3 + 1]), p2 = P(idx[f * 3 + 2]);
            raw[f] = { p0, p1 - p0, p2 - p0 };
            items[f] = { f, (p0.x + p1.x + p2.x) * (1.0f / 3.0f),
                            (p0.y + p1.y + p2.y) * (1.0f / 3.0f),
                            (p0.z + p1.z + p2.z) * (1.0f / 3.0f) };
         }
         nodes.clear();
         triData.clear();
         if (n == 0)
            return;
         nodes.reserve((size_t)n * 2 + 1);
         triData.resize((size_t)n);
         Split(0, n, items, raw);
      }

      // The split axis comes from the centroids' extent; a node's box is its leaves' triangles or its children's
      // union, so each triangle's corners are read once. Leaves pack triangles contiguously into `triData`.
      int Split(int first, int count, std::vector<BuildItem>& items, const std::vector<Tri>& raw)
      {
         const int index = (int)nodes.size();
         nodes.push_back(Node{});
         V3 lo = { 1e30f, 1e30f, 1e30f }, hi = { -1e30f, -1e30f, -1e30f };
         auto grow = [&](V3 p) {
            lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y); lo.z = std::min(lo.z, p.z);
            hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y); hi.z = std::max(hi.z, p.z);
         };
         if (count <= 4)
         {
            for (int i = first; i < first + count; i++)
            {
               const Tri& tr = raw[(size_t)items[(size_t)i].triIdx];
               triData[(size_t)i] = tr;
               grow(tr.a);
               grow(tr.a + tr.e1);
               grow(tr.a + tr.e2);
            }
            nodes[(size_t)index].lo = lo;
            nodes[(size_t)index].hi = hi;
            nodes[(size_t)index].firstOrRight = first;
            nodes[(size_t)index].count = count;
            return index;
         }
         for (int i = first; i < first + count; i++)
         {
            const BuildItem& it = items[(size_t)i];
            lo.x = std::min(lo.x, it.cx); lo.y = std::min(lo.y, it.cy); lo.z = std::min(lo.z, it.cz);
            hi.x = std::max(hi.x, it.cx); hi.y = std::max(hi.y, it.cy); hi.z = std::max(hi.z, it.cz);
         }
         const V3 ext = hi - lo;
         const int axis = (ext.x > ext.y && ext.x > ext.z) ? 0 : (ext.y > ext.z ? 1 : 2);
         const int mid = first + count / 2;
         if (axis == 0)
            std::nth_element(items.begin() + first, items.begin() + mid, items.begin() + first + count,
                             [](const BuildItem& l, const BuildItem& r) { return l.cx < r.cx; });
         else if (axis == 1)
            std::nth_element(items.begin() + first, items.begin() + mid, items.begin() + first + count,
                             [](const BuildItem& l, const BuildItem& r) { return l.cy < r.cy; });
         else
            std::nth_element(items.begin() + first, items.begin() + mid, items.begin() + first + count,
                             [](const BuildItem& l, const BuildItem& r) { return l.cz < r.cz; });

         const int left = Split(first, mid - first, items, raw); // always == index + 1
         const int right = Split(mid, first + count - mid, items, raw);
         const Node &l = nodes[(size_t)left], &r = nodes[(size_t)right];
         nodes[(size_t)index].lo = { std::min(l.lo.x, r.lo.x), std::min(l.lo.y, r.lo.y), std::min(l.lo.z, r.lo.z) };
         nodes[(size_t)index].hi = { std::max(l.hi.x, r.hi.x), std::max(l.hi.y, r.hi.y), std::max(l.hi.z, r.hi.z) };
         nodes[(size_t)index].firstOrRight = right;
         nodes[(size_t)index].count = 0;
         return index;
      }

      static inline float HitBoxDist(const Node& n, V3 inv, V3 negOInv, float best)
      {
         const float tx0 = n.lo.x * inv.x + negOInv.x;
         const float tx1 = n.hi.x * inv.x + negOInv.x;
         float tmin = std::min(tx0, tx1);
         float tmax = std::max(tx0, tx1);

         const float ty0 = n.lo.y * inv.y + negOInv.y;
         const float ty1 = n.hi.y * inv.y + negOInv.y;
         tmin = std::max(tmin, std::min(ty0, ty1));
         tmax = std::min(tmax, std::max(ty0, ty1));

         const float tz0 = n.lo.z * inv.z + negOInv.z;
         const float tz1 = n.hi.z * inv.z + negOInv.z;
         tmin = std::max(tmin, std::min(tz0, tz1));
         tmax = std::min(tmax, std::max(tz0, tz1));

         return (tmax >= 0.0f && tmin <= std::min(tmax, best)) ? std::max(tmin, 0.0f) : 1e30f;
      }

      static inline bool IntersectTri(const Tri& tr, V3 o, V3 d, float& best)
      {
         // Division-free Moller-Trumbore (both sides): reject on u, v, and t*det
         // before paying for a single floating-point divide.
         const V3 p = Cross(d, tr.e2);
         const float det = Dot(tr.e1, p);
         if (det > 1e-12f)
         {
            const V3 s = o - tr.a;
            const float u = Dot(s, p);
            if (u < 0.0f || u > det)
               return false;
            const V3 q = Cross(s, tr.e1);
            const float v = Dot(d, q);
            if (v < 0.0f || u + v > det)
               return false;
            const float t = Dot(tr.e2, q);
            if (t > 0.0f && t < best * det)
            {
               best = t / det;
               return true;
            }
         }
         else if (det < -1e-12f)
         {
            const V3 s = o - tr.a;
            const float u = Dot(s, p);
            if (u > 0.0f || u < det)
               return false;
            const V3 q = Cross(s, tr.e1);
            const float v = Dot(d, q);
            if (v > 0.0f || u + v < det)
               return false;
            const float t = Dot(tr.e2, q);
            if (t < 0.0f && t > best * det)
            {
               best = t / det;
               return true;
            }
         }
         return false;
      }

      static inline bool HitBox(const Node& n, V3 inv, V3 negOInv, float best)
      {
         const float tx0 = n.lo.x * inv.x + negOInv.x;
         const float tx1 = n.hi.x * inv.x + negOInv.x;
         float tmin = std::min(tx0, tx1);
         float tmax = std::max(tx0, tx1);

         const float ty0 = n.lo.y * inv.y + negOInv.y;
         const float ty1 = n.hi.y * inv.y + negOInv.y;
         tmin = std::max(tmin, std::min(ty0, ty1));
         tmax = std::min(tmax, std::max(ty0, ty1));

         const float tz0 = n.lo.z * inv.z + negOInv.z;
         const float tz1 = n.hi.z * inv.z + negOInv.z;
         tmin = std::max(tmin, std::min(tz0, tz1));
         tmax = std::min(tmax, std::max(tz0, tz1));

         return tmax >= 0.0f && tmin <= std::min(tmax, best);
      }

      // Nearest hit distance below tMax, or tMax. anyHit stops at the first.
      float Cast(V3 o, V3 d, float tMax, bool anyHit) const
      {
         if (nodes.empty())
            return tMax;
         const V3 inv = { 1.0f / (std::fabs(d.x) > 1e-12f ? d.x : 1e-12f),
                          1.0f / (std::fabs(d.y) > 1e-12f ? d.y : 1e-12f),
                          1.0f / (std::fabs(d.z) > 1e-12f ? d.z : 1e-12f) };
         const V3 negOInv = { -o.x * inv.x, -o.y * inv.y, -o.z * inv.z };

         const Node* nodePtr = nodes.data();
         const Tri* triPtr = triData.data();
         float best = tMax;

         if (anyHit)
         {
            if (!HitBox(nodePtr[0], inv, negOInv, best))
               return tMax;
            int stack[64];
            int sp = 0;
            int cur = 0;
            while (true)
            {
               const Node& n = nodePtr[cur];
               if (n.count > 0)
               {
                  const Tri* tr = triPtr + n.firstOrRight;
                  const int cnt = n.count;
                  for (int i = 0; i < cnt; i++)
                     if (IntersectTri(tr[i], o, d, best))
                        return best;
               }
               else
               {
                  const int leftIdx = cur + 1;
                  const int rightIdx = n.firstOrRight;
                  const bool hitL = HitBox(nodePtr[leftIdx], inv, negOInv, best);
                  const bool hitR = HitBox(nodePtr[rightIdx], inv, negOInv, best);
                  if (hitL && hitR)
                  {
                     if (sp < 64) stack[sp++] = rightIdx;
                     cur = leftIdx;
                     continue;
                  }
                  if (hitL) { cur = leftIdx; continue; }
                  if (hitR) { cur = rightIdx; continue; }
               }
               if (sp == 0)
                  return tMax;
               cur = stack[--sp];
            }
         }

         if (HitBoxDist(nodePtr[0], inv, negOInv, best) >= 1e29f)
            return tMax;

         struct StackEntry { int idx; float dist; };
         StackEntry stack[64];
         int sp = 0;
         int cur = 0;

         while (true)
         {
            const Node& n = nodePtr[cur];
            if (n.count > 0)
            {
               const Tri* tr = triPtr + n.firstOrRight;
               const int cnt = n.count;
               for (int i = 0; i < cnt; i++)
                  IntersectTri(tr[i], o, d, best);
            }
            else
            {
               const int leftIdx = cur + 1;
               const int rightIdx = n.firstOrRight;
               const float dL = HitBoxDist(nodePtr[leftIdx], inv, negOInv, best);
               const float dR = HitBoxDist(nodePtr[rightIdx], inv, negOInv, best);
               const bool hitL = dL < 1e29f;
               const bool hitR = dR < 1e29f;
               if (hitL && hitR)
               {
                  if (dL <= dR)
                  {
                     if (sp < 64) stack[sp++] = { rightIdx, dR };
                     cur = leftIdx;
                  }
                  else
                  {
                     if (sp < 64) stack[sp++] = { leftIdx, dL };
                     cur = rightIdx;
                  }
                  continue;
               }
               if (hitL) { cur = leftIdx; continue; }
               if (hitR) { cur = rightIdx; continue; }
            }

            // Pop next node whose entry distance is still closer than `best`.
            while (true)
            {
               if (sp == 0)
                  return best;
               const StackEntry e = stack[--sp];
               if (e.dist <= best)
               {
                  cur = e.idx;
                  break;
               }
            }
         }
      }
   };

   // Low-discrepancy cosine-weighted directions about n, turned per texel so
   // neighbouring texels do not band.
   inline V3 HemiDir(V3 n, int i, int count, float turn)
   {
      const float u1 = ((float)i + 0.5f) / (float)count;
      unsigned b = (unsigned)i;
      b = (b << 16u) | (b >> 16u);
      b = ((b & 0x55555555u) << 1u) | ((b & 0xAAAAAAAAu) >> 1u);
      b = ((b & 0x33333333u) << 2u) | ((b & 0xCCCCCCCCu) >> 2u);
      b = ((b & 0x0F0F0F0Fu) << 4u) | ((b & 0xF0F0F0F0u) >> 4u);
      b = ((b & 0x00FF00FFu) << 8u) | ((b & 0xFF00FF00u) >> 8u);
      const float u2 = std::fmod((float)b * 2.3283064e-10f + turn, 1.0f);
      const float r = std::sqrt(u1), phi = 6.2831853f * u2;
      const V3 up = std::fabs(n.y) < 0.99f ? V3{ 0, 1, 0 } : V3{ 1, 0, 0 };
      const V3 t = Norm(Cross(up, n)), bt = Cross(n, t);
      return Norm(t * (r * std::cos(phi)) + bt * (r * std::sin(phi)) + n * std::sqrt(std::max(0.0f, 1.0f - u1)));
   }

}
