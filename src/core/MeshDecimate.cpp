// MeshOps::Decimate - quadric error metric edge collapse (Garland & Heckbert,
// SIGGRAPH 1997), own implementation. Topology is computed on position-welded
// "groups" so a UV seam or a flat-shaded duplicate vertex never reads as a
// border; each face keeps its own original vertices (and so its UVs, colours
// and normals) and only their positions move.
#include "Mesh.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <queue>
#include <vector>

namespace
{
   struct FlatWeldMap
   {
      struct Slot { long long x, y, z; int val = -1; };
      std::vector<Slot> slots;
      size_t mask = 0;

      explicit FlatWeldMap(size_t expected)
      {
         size_t cap = 16;
         while (cap < expected * 2) cap <<= 1;
         slots.resize(cap);
         mask = cap - 1;
      }

      static inline size_t Hash(long long x, long long y, long long z)
      {
         uint64_t h = (uint64_t)x * 0x9e3779b97f4a7c15ull;
         h ^= (uint64_t)y * 0xbf58476d1ce4e5b9ull;
         h ^= (uint64_t)z * 0x94d049bb133111ebull;
         h ^= h >> 30; h *= 0xbf58476d1ce4e5b9ull; h ^= h >> 27;
         return (size_t)h;
      }

      inline int FindOrInsert(long long x, long long y, long long z, int newVal)
      {
         size_t idx = Hash(x, y, z) & mask;
         for (;;)
         {
            Slot& s = slots[idx];
            if (s.val < 0) { s.x = x; s.y = y; s.z = z; s.val = newVal; return newVal; }
            if (s.x == x && s.y == y && s.z == z) return s.val;
            idx = (idx + 1) & mask;
         }
      }
   };

   struct FlatEdgeCount
   {
      struct Slot { uint64_t key = ~0ull; int count = 0; };
      std::vector<Slot> slots;
      size_t mask = 0;
      size_t size = 0;

      explicit FlatEdgeCount(size_t expected)
      {
         size_t cap = 16;
         while (cap < expected * 2) cap <<= 1;
         slots.resize(cap);
         mask = cap - 1;
      }

      static inline uint64_t Pack(int a, int b)
      {
         const uint32_t lo = (uint32_t)(a < b ? a : b);
         const uint32_t hi = (uint32_t)(a < b ? b : a);
         return ((uint64_t)lo << 32) | hi;
      }

      static inline size_t Hash(uint64_t k)
      {
         k ^= k >> 30; k *= 0xbf58476d1ce4e5b9ull; k ^= k >> 27; k *= 0x94d049bb133111ebull;
         return (size_t)(k ^ (k >> 31));
      }

      inline void Increment(int a, int b)
      {
         if ((size + 1) * 2 >= slots.size()) Rehash(slots.size() * 2);
         const uint64_t key = Pack(a, b);
         size_t idx = Hash(key) & mask;
         for (;;)
         {
            Slot& s = slots[idx];
            if (s.key == ~0ull) { s.key = key; s.count = 1; size++; return; }
            if (s.key == key) { s.count++; return; }
            idx = (idx + 1) & mask;
         }
      }

      inline int Get(int a, int b) const
      {
         const uint64_t key = Pack(a, b);
         size_t idx = Hash(key) & mask;
         for (;;)
         {
            const Slot& s = slots[idx];
            if (s.key == ~0ull) return 0;
            if (s.key == key) return s.count;
            idx = (idx + 1) & mask;
         }
      }

      void Rehash(size_t newCap)
      {
         std::vector<Slot> next(newCap);
         const size_t newMask = newCap - 1;
         for (const Slot& s : slots)
         {
            if (s.key == ~0ull) continue;
            size_t idx = Hash(s.key) & newMask;
            while (next[idx].key != ~0ull) idx = (idx + 1) & newMask;
            next[idx] = s;
         }
         slots.swap(next);
         mask = newMask;
      }
   };
   struct Quadric
   {
      double q[10] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }; // a2 ab ac ad b2 bc bd c2 cd d2

      void AddPlane(double a, double b, double c, double d, double w)
      {
         q[0] += w * a * a; q[1] += w * a * b; q[2] += w * a * c; q[3] += w * a * d;
         q[4] += w * b * b; q[5] += w * b * c; q[6] += w * b * d;
         q[7] += w * c * c; q[8] += w * c * d; q[9] += w * d * d;
      }
      void Add(const Quadric& o) { for (int i = 0; i < 10; i++) q[i] += o.q[i]; }
      double Eval(const double p[3]) const
      {
         const double x = p[0], y = p[1], z = p[2];
         return q[0] * x * x + 2 * q[1] * x * y + 2 * q[2] * x * z + 2 * q[3] * x +
                q[4] * y * y + 2 * q[5] * y * z + 2 * q[6] * y +
                q[7] * z * z + 2 * q[8] * z + q[9];
      }
   };

   struct Cand
   {
      double cost;
      int a, b;
      unsigned va, vb;
      double p[3];
      bool operator<(const Cand& o) const { return cost > o.cost; } // min-heap
   };
}

Mesh MeshOps::Decimate(const Mesh& in, float ratio, bool lockBorder)
{
   const size_t nv = in.vertices.size();
   const size_t nf = in.indices.size() / 3;
   ratio = std::min(std::max(ratio, 0.01f), 1.0f);
   if (nf < 4 || ratio >= 0.999f)
      return in;

   // ---- weld positions into groups
   double lo[3] = { 1e30, 1e30, 1e30 }, hi[3] = { -1e30, -1e30, -1e30 };
   for (const Vertex& v : in.vertices)
   {
      const double p[3] = { v.px, v.py, v.pz };
      for (int k = 0; k < 3; k++) { lo[k] = std::min(lo[k], p[k]); hi[k] = std::max(hi[k], p[k]); }
   }
   const double diag = std::max(std::sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) +
                                           (hi[2] - lo[2]) * (hi[2] - lo[2])), 1e-9);
   const double cell = diag * 1e-6;
   const double invCell = 1.0 / cell;
   FlatWeldMap weld(nv);
   std::vector<int> grp(nv);
   std::vector<std::array<double, 3>> pos;
   pos.reserve(nv);
   for (size_t i = 0; i < nv; i++)
   {
      const Vertex& v = in.vertices[i];
      const long long kx = (long long)std::llround(v.px * invCell);
      const long long ky = (long long)std::llround(v.py * invCell);
      const long long kz = (long long)std::llround(v.pz * invCell);
      const int nextId = (int)pos.size();
      const int g = weld.FindOrInsert(kx, ky, kz, nextId);
      if (g == nextId)
         pos.push_back({ v.px, v.py, v.pz });
      grp[i] = g;
   }
   const int ng = (int)pos.size();

   // ---- faces: original vertex ids, group ids
   std::vector<std::array<unsigned, 3>> fv;
   std::vector<std::array<int, 3>> fg;
   fv.reserve(nf);
   fg.reserve(nf);
   for (size_t f = 0; f < nf; f++)
   {
      const unsigned a = in.indices[f * 3], b = in.indices[f * 3 + 1], c = in.indices[f * 3 + 2];
      if (a >= nv || b >= nv || c >= nv) continue;
      if (grp[a] == grp[b] || grp[b] == grp[c] || grp[a] == grp[c]) continue;
      fv.push_back({ a, b, c });
      fg.push_back({ grp[a], grp[b], grp[c] });
   }
   std::vector<char> alive(fv.size(), 1);
   size_t aliveCount = fv.size();
   const size_t target = std::max<size_t>(4, (size_t)std::llround((double)aliveCount * ratio));
   if (aliveCount <= target)
      return in;

   std::vector<std::vector<int>> vf(ng);
   for (size_t f = 0; f < fg.size(); f++)
      for (int k = 0; k < 3; k++) vf[fg[f][k]].push_back((int)f);

   auto triNormal = [&](int a, int b, int c, double n[3])
   {
      const auto &p = pos[a], &q = pos[b], &r = pos[c];
      const double u[3] = { q[0] - p[0], q[1] - p[1], q[2] - p[2] };
      const double w[3] = { r[0] - p[0], r[1] - p[1], r[2] - p[2] };
      n[0] = u[1] * w[2] - u[2] * w[1];
      n[1] = u[2] * w[0] - u[0] * w[2];
      n[2] = u[0] * w[1] - u[1] * w[0];
   };

   // ---- border groups and quadrics
   FlatEdgeCount edgeUse(fg.size() * 2 + 16);
   for (const auto& g : fg)
      for (int k = 0; k < 3; k++)
         edgeUse.Increment(g[k], g[(k + 1) % 3]);
   std::vector<char> border(ng, 0);
   std::vector<Quadric> Q(ng);
   for (size_t f = 0; f < fg.size(); f++)
   {
      double n[3];
      triNormal(fg[f][0], fg[f][1], fg[f][2], n);
      const double len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
      if (len < 1e-18) continue;
      const double area = len * 0.5;
      const double nx = n[0] / len, ny = n[1] / len, nz = n[2] / len;
      const auto& p0 = pos[fg[f][0]];
      const double d = -(nx * p0[0] + ny * p0[1] + nz * p0[2]);
      for (int k = 0; k < 3; k++)
      {
         Q[fg[f][k]].AddPlane(nx, ny, nz, d, area);
         const int a = fg[f][k], b = fg[f][(k + 1) % 3];
         if (edgeUse.Get(a, b) == 1)
         {
            border[a] = border[b] = 1;
            // Plane through the border edge, perpendicular to the face: keeps
            // an unlocked border from sliding inward.
            const double e[3] = { pos[b][0] - pos[a][0], pos[b][1] - pos[a][1], pos[b][2] - pos[a][2] };
            double m[3] = { e[1] * nz - e[2] * ny, e[2] * nx - e[0] * nz, e[0] * ny - e[1] * nx };
            const double ml = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
            if (ml > 1e-18)
            {
               m[0] /= ml; m[1] /= ml; m[2] /= ml;
               const double dd = -(m[0] * pos[a][0] + m[1] * pos[a][1] + m[2] * pos[a][2]);
               const double w = 100.0 * (ml * ml);
               Q[a].AddPlane(m[0], m[1], m[2], dd, w);
               Q[b].AddPlane(m[0], m[1], m[2], dd, w);
            }
         }
      }
   }

   std::vector<char> gone(ng, 0);
   std::vector<unsigned> ver(ng, 0);
   std::vector<int> parent(ng);
   for (int i = 0; i < ng; i++) parent[i] = i;

   auto neighbours = [&](int g, std::vector<int>& out)
   {
      out.clear();
      for (int f : vf[g])
      {
         if (!alive[f]) continue;
         for (int k = 0; k < 3; k++)
            if (fg[f][k] != g) out.push_back(fg[f][k]);
      }
      const size_t n = out.size();
      if (n <= 32)
      {
         for (size_t i = 1; i < n; i++)
         {
            const int key = out[i];
            size_t j = i;
            while (j > 0 && out[j - 1] > key) { out[j] = out[j - 1]; j--; }
            out[j] = key;
         }
      }
      else
         std::sort(out.begin(), out.end());
      out.erase(std::unique(out.begin(), out.end()), out.end());
   };

   std::vector<Cand> heapBuf;
   heapBuf.reserve(edgeUse.size * 2);
   auto makeCand = [&](int a, int b, Cand& c) -> bool
   {
      if (lockBorder && (border[a] || border[b])) return false;
      Quadric s = Q[a];
      s.Add(Q[b]);
      c.a = a; c.b = b; c.va = ver[a]; c.vb = ver[b];
      const double mid[3] = { (pos[a][0] + pos[b][0]) * 0.5, (pos[a][1] + pos[b][1]) * 0.5, (pos[a][2] + pos[b][2]) * 0.5 };
      const double pa[3] = { pos[a][0], pos[a][1], pos[a][2] }, pb[3] = { pos[b][0], pos[b][1], pos[b][2] };
      const double ca = s.Eval(pa), cb = s.Eval(pb), cm = s.Eval(mid);
      const double* best = pa; c.cost = ca;
      if (cb < c.cost) { best = pb; c.cost = cb; }
      if (cm < c.cost) { best = mid; c.cost = cm; }
      for (int k = 0; k < 3; k++) c.p[k] = best[k];
      return true;
   };
   for (const auto& slot : edgeUse.slots)
   {
      if (slot.key == ~0ull) continue;
      Cand c;
      if (makeCand((int)(slot.key >> 32), (int)(slot.key & 0xffffffffu), c))
         heapBuf.push_back(c);
   }
   std::priority_queue<Cand, std::vector<Cand>> heap(std::less<Cand>(), std::move(heapBuf));
   auto push = [&](int a, int b)
   {
      Cand c;
      if (makeCand(a, b, c)) heap.push(c);
   };

   std::vector<int> na, nb;
   while (aliveCount > target && !heap.empty())
   {
      const Cand c = heap.top();
      heap.pop();
      if (gone[c.a] || gone[c.b] || ver[c.a] != c.va || ver[c.b] != c.vb) continue;

      // Link condition: the shared neighbours must be exactly the apexes of the
      // faces on the edge, or the collapse pinches the surface non-manifold.
      neighbours(c.a, na);
      neighbours(c.b, nb);
      int common = 0;
      for (size_t ia = 0, ib = 0; ia < na.size() && ib < nb.size(); )
      {
         if (na[ia] == nb[ib]) { common++; ia++; ib++; }
         else if (na[ia] < nb[ib]) ia++;
         else ib++;
      }
      int sharedFaces = 0;
      for (int f : vf[c.a])
         if (alive[f] && (fg[f][0] == c.b || fg[f][1] == c.b || fg[f][2] == c.b)) sharedFaces++;
      if (common != sharedFaces) continue;

      // Reject collapses that fold a surviving face over or squash it flat.
      bool bad = false;
      auto checkSide = [&](int from)
      {
         for (int f : vf[from])
         {
            if (!alive[f]) continue;
            const auto& g = fg[f];
            if (g[0] == c.a || g[1] == c.a || g[2] == c.a)
               if (g[0] == c.b || g[1] == c.b || g[2] == c.b) continue; // dies
            double before[3], after[3];
            triNormal(g[0], g[1], g[2], before);
            const auto sa = pos[c.a], sb = pos[c.b];
            pos[c.a] = { c.p[0], c.p[1], c.p[2] };
            pos[c.b] = { c.p[0], c.p[1], c.p[2] };
            triNormal(g[0], g[1], g[2], after);
            pos[c.a] = sa; pos[c.b] = sb;
            const double lb2 = before[0] * before[0] + before[1] * before[1] + before[2] * before[2];
            if (lb2 < 1e-36) continue;
            const double la2 = after[0] * after[0] + after[1] * after[1] + after[2] * after[2];
            const double dot = before[0] * after[0] + before[1] * after[1] + before[2] * after[2];
            if (la2 < lb2 * 1e-6 || dot <= 0.0 || dot * dot < 0.04 * lb2 * la2)
            { bad = true; return; }
         }
      };
      checkSide(c.a);
      if (!bad) checkSide(c.b);
      if (bad) continue;

      // Collapse a into b at the chosen point.
      for (int f : vf[c.a])
      {
         if (!alive[f]) continue;
         auto& g = fg[f];
         const bool hasB = g[0] == c.b || g[1] == c.b || g[2] == c.b;
         if (hasB) { alive[f] = 0; aliveCount--; continue; }
         for (int k = 0; k < 3; k++) if (g[k] == c.a) g[k] = c.b;
         vf[c.b].push_back(f);
      }
      pos[c.b] = { c.p[0], c.p[1], c.p[2] };
      Q[c.b].Add(Q[c.a]);
      border[c.b] = border[c.a] || border[c.b];
      gone[c.a] = 1;
      parent[c.a] = c.b;
      ver[c.b]++;
      vf[c.a].clear();
      // Compact dead face references out of vf[c.b] so repeated merges into one
      // vertex (e.g. coplanar regions) stay O(degree) instead of growing O(N^2).
      {
         auto& list = vf[c.b];
         size_t w = 0;
         for (size_t r = 0; r < list.size(); r++)
            if (alive[list[r]]) list[w++] = list[r];
         list.resize(w);
      }

      neighbours(c.b, nb);
      for (int x : nb) push(std::min(c.b, x), std::max(c.b, x));
   }

   auto root = [&](int g)
   {
      while (parent[g] != g) g = parent[g];
      return g;
   };

   // ---- emit: original vertices, moved to their group's final position
   Mesh out;
   std::vector<int> remap(nv, -1);
   const bool hasColor = in.vertexColor.size() == nv * 3;
   for (size_t f = 0; f < fv.size(); f++)
   {
      if (!alive[f]) continue;
      for (int k = 0; k < 3; k++)
      {
         const unsigned ov = fv[f][k];
         if (remap[ov] < 0)
         {
            Vertex v = in.vertices[ov];
            const auto& p = pos[root(grp[ov])];
            v.px = (float)p[0]; v.py = (float)p[1]; v.pz = (float)p[2];
            remap[ov] = (int)out.vertices.size();
            out.vertices.push_back(v);
            if (hasColor)
            {
               out.vertexColor.push_back(in.vertexColor[ov * 3]);
               out.vertexColor.push_back(in.vertexColor[ov * 3 + 1]);
               out.vertexColor.push_back(in.vertexColor[ov * 3 + 2]);
            }
         }
         out.indices.push_back((unsigned)remap[ov]);
      }
   }
   return out;
}
