#include "EditMesh.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>

namespace EditMesh
{
std::vector<int> PointIds(const Mesh& m, int* count);

namespace
{
   using Key = std::tuple<long long, long long, long long>;

   Key KeyOf(const Vertex& v)
   {
      // Welded by position: a cube's split corners are one point.
      return Key(std::llround(v.px * 1e5), std::llround(v.py * 1e5), std::llround(v.pz * 1e5));
   }

   void FaceData(const Mesh& m, size_t f, float c[3], float n[3], float* area = nullptr)
   {
      const Vertex& a = m.vertices[m.indices[f * 3]];
      const Vertex& b = m.vertices[m.indices[f * 3 + 1]];
      const Vertex& d = m.vertices[m.indices[f * 3 + 2]];
      c[0] = (a.px + b.px + d.px) / 3.0f;
      c[1] = (a.py + b.py + d.py) / 3.0f;
      c[2] = (a.pz + b.pz + d.pz) / 3.0f;
      const float ux = b.px - a.px, uy = b.py - a.py, uz = b.pz - a.pz;
      const float vx = d.px - a.px, vy = d.py - a.py, vz = d.pz - a.pz;
      n[0] = uy * vz - uz * vy;
      n[1] = uz * vx - ux * vz;
      n[2] = ux * vy - uy * vx;
      const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
      if (area)
         *area = len * 0.5f;
      if (len > 1e-12f)
         for (int k = 0; k < 3; k++)
            n[k] /= len;
   }

   // Normals through the mesh's own indices: shared vertices smooth, split
   // ones (a cube's corners, an extrude's walls) stay hard, as in Blender.
   // MeshOps::RecalculateNormals welds first and would round every edge.
   void IndexNormals(Mesh& m)
   {
      std::vector<float> acc(m.vertices.size() * 3, 0.0f);
      for (size_t f = 0; f < m.FaceCount(); f++)
      {
         float c[3], n[3], area;
         FaceData(m, f, c, n, &area);
         for (int k = 0; k < 3; k++)
            for (int j = 0; j < 3; j++)
               acc[m.indices[f * 3 + k] * 3 + j] += n[j] * area;
      }
      for (size_t i = 0; i < m.vertices.size(); i++)
      {
         const float* a = &acc[i * 3];
         const float len = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
         if (len < 1e-12f)
            continue;
         m.vertices[i].nx = a[0] / len;
         m.vertices[i].ny = a[1] / len;
         m.vertices[i].nz = a[2] / len;
      }
   }

   float Diagonal(const Mesh& m)
   {
      if (m.vertices.empty())
         return 1.0f;
      float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
      for (const Vertex& v : m.vertices)
      {
         const float p[3] = { v.px, v.py, v.pz };
         for (int k = 0; k < 3; k++)
         {
            lo[k] = std::min(lo[k], p[k]);
            hi[k] = std::max(hi[k], p[k]);
         }
      }
      const float d = std::sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) +
                                (hi[2] - lo[2]) * (hi[2] - lo[2]));
      return std::max(d, 1e-6f);
   }

   std::string Fmt(const float* x, int n)
   {
      std::string s;
      char buf[32];
      for (int i = 0; i < n; i++)
      {
         snprintf(buf, sizeof(buf), " %.5g", std::fabs(x[i]) < 1e-6f ? 0.0f : x[i]);
         s += buf;
      }
      return s;
   }

   // The nearest vertex to p within tol, or -1.
   int NearestVertex(const Mesh& m, const float p[3], float tol)
   {
      int best = -1;
      float bestD = tol * tol;
      for (size_t i = 0; i < m.vertices.size(); i++)
      {
         const Vertex& v = m.vertices[i];
         const float d = (v.px - p[0]) * (v.px - p[0]) + (v.py - p[1]) * (v.py - p[1]) + (v.pz - p[2]) * (v.pz - p[2]);
         if (d <= bestD)
         {
            bestD = d;
            best = (int)i;
         }
      }
      return best;
   }

   // Every vertex of a selected point, so split corners move together.
   void WeldExpand(const Mesh& m, Selection& s)
   {
      const std::vector<int> ids = PointIds(m);
      std::set<int> on;
      for (size_t i = 0; i < s.point.size(); i++)
         if (s.point[i])
            on.insert(ids[i]);
      for (size_t i = 0; i < s.point.size(); i++)
         if (on.count(ids[i]))
            s.point[i] = 1;
   }

   Selection FromFaceMask(const Mesh& m)
   {
      Selection s;
      s.point.assign(m.vertices.size(), 0);
      s.face.assign(m.FaceCount(), 0);
      if (m.faceMask.empty())
         return s;
      for (size_t f = 0; f < s.face.size(); f++)
         if (m.FaceSelected(f))
         {
            s.face[f] = 1;
            for (int k = 0; k < 3; k++)
               s.point[m.indices[f * 3 + k]] = 1;
         }
      WeldExpand(m, s);
      return s;
   }

   bool Any(const std::vector<unsigned char>& v)
   {
      return std::find(v.begin(), v.end(), 1) != v.end();
   }

   void Median(const Mesh& m, const Selection& s, float c[3])
   {
      // Each point counts once, however many vertices share it.
      const std::vector<int> ids = PointIds(m);
      std::set<int> seen;
      double sum[3] = { 0, 0, 0 };
      int n = 0;
      for (size_t i = 0; i < s.point.size(); i++)
         if (s.point[i] && seen.insert(ids[i]).second)
         {
            sum[0] += m.vertices[i].px;
            sum[1] += m.vertices[i].py;
            sum[2] += m.vertices[i].pz;
            n++;
         }
      for (int k = 0; k < 3; k++)
         c[k] = n ? (float)(sum[k] / n) : 0.0f;
   }
}

std::vector<int> PointIds(const Mesh& m, int* count)
{
   std::map<Key, int> ids;
   std::vector<int> out(m.vertices.size());
   for (size_t i = 0; i < m.vertices.size(); i++)
      out[i] = ids.emplace(KeyOf(m.vertices[i]), (int)ids.size()).first->second;
   if (count)
      *count = (int)ids.size();
   return out;
}

std::string FaceSelector(const Mesh& m, size_t face)
{
   float c[3], n[3];
   FaceData(m, face, c, n);
   return Fmt(c, 3) + Fmt(n, 3);
}

std::string PointSelector(const Mesh& m, unsigned int vertex)
{
   const Vertex& v = m.vertices[vertex];
   const float p[3] = { v.px, v.py, v.pz };
   return Fmt(p, 3);
}

namespace
{
   // The shortest edge that leaves position p: how far the point reaches (a regular grid's spacing).
   float PointReach(const Mesh& m, const float p[3])
   {
      float best = 1e30f;
      auto at = [&](const Vertex& v) {
         return std::fabs(v.px - p[0]) < 1e-5f && std::fabs(v.py - p[1]) < 1e-5f && std::fabs(v.pz - p[2]) < 1e-5f;
      };
      for (size_t f = 0; f < m.FaceCount(); f++)
         for (int k = 0; k < 3; k++)
         {
            const Vertex &a = m.vertices[m.indices[f * 3 + k]], &b = m.vertices[m.indices[f * 3 + (k + 1) % 3]];
            if (!at(a) && !at(b))
               continue;
            const float len = std::sqrt((a.px - b.px) * (a.px - b.px) + (a.py - b.py) * (a.py - b.py) + (a.pz - b.pz) * (a.pz - b.pz));
            if (len > 1e-7f)
               best = std::min(best, len);
         }
      return best > 1e29f ? 0.0f : best;
   }
}

std::string FaceSelectors(const Mesh& m, const std::vector<unsigned char>& face)
{
   std::string line, tail;
   for (size_t f = 0; f < face.size() && f < m.FaceCount(); f++)
   {
      if (!face[f])
         continue;
      line += FaceSelector(m, f);
      float corners[9];
      for (int k = 0; k < 3; k++)
      {
         const Vertex& v = m.vertices[m.indices[f * 3 + k]];
         corners[k * 3] = v.px;
         corners[k * 3 + 1] = v.py;
         corners[k * 3 + 2] = v.pz;
      }
      tail += Fmt(corners, 9);
   }
   return tail.empty() ? line : line + " t" + tail;
}

std::string PointSelectors(const Mesh& m, const std::vector<unsigned int>& vertices)
{
   std::string line, tail;
   for (unsigned int v : vertices)
   {
      line += PointSelector(m, v);
      const float p[3] = { m.vertices[v].px, m.vertices[v].py, m.vertices[v].pz };
      const float reach = PointReach(m, p);
      tail += Fmt(&reach, 1);
   }
   return tail.empty() ? line : line + " r" + tail;
}

std::vector<size_t> FlatPatch(const Mesh& m, size_t face, float angleDeg)
{
   std::vector<size_t> out;
   const size_t faces = m.FaceCount();
   if (face >= faces)
      return out;
   const std::vector<int> ids = PointIds(m);
   std::map<std::pair<int, int>, std::vector<size_t>> edges;
   for (size_t f = 0; f < faces; f++)
      for (int k = 0; k < 3; k++)
      {
         int a = ids[m.indices[f * 3 + k]], b = ids[m.indices[f * 3 + (k + 1) % 3]];
         edges[{ std::min(a, b), std::max(a, b) }].push_back(f);
      }
   const float cosLimit = std::cos(angleDeg * 3.14159265f / 180.0f);
   float c0[3], n0[3];
   FaceData(m, face, c0, n0);
   std::vector<unsigned char> seen(faces, 0);
   std::vector<size_t> todo = { face };
   seen[face] = 1;
   while (!todo.empty())
   {
      const size_t f = todo.back();
      todo.pop_back();
      out.push_back(f);
      for (int k = 0; k < 3; k++)
      {
         int a = ids[m.indices[f * 3 + k]], b = ids[m.indices[f * 3 + (k + 1) % 3]];
         for (size_t g : edges[{ std::min(a, b), std::max(a, b) }])
         {
            if (seen[g])
               continue;
            float c[3], n[3];
            FaceData(m, g, c, n);
            if (n[0] * n0[0] + n[1] * n0[1] + n[2] * n0[2] < cosLimit)
               continue;
            seen[g] = 1;
            todo.push_back(g);
         }
      }
   }
   std::sort(out.begin(), out.end());
   return out;
}

Selection Select(const Mesh& m, const std::string& selLine, int* missed)
{
   Selection s;
   s.point.assign(m.vertices.size(), 0);
   s.face.assign(m.FaceCount(), 0);
   std::istringstream in(selLine);
   std::string word, mode;
   in >> word >> mode;
   s.kind = mode == "all" ? 'a' : mode.empty() ? 'f' : mode[0];
   if (mode == "all")
   {
      std::fill(s.point.begin(), s.point.end(), 1);
      std::fill(s.face.begin(), s.face.end(), 1);
      return s;
   }
   // Numbers up to a `t` (triangle footprints) or `r` (point reach) marker, then that marker's numbers.
   std::vector<float> nums, tail;
   char tailKind = 0;
   for (std::string w; in >> w;)
   {
      if (w == "t" || w == "r")
      {
         tailKind = w[0];
         continue;
      }
      char* end = nullptr;
      const float x = std::strtof(w.c_str(), &end);
      if (end == w.c_str())
         continue;
      (tailKind ? tail : nums).push_back(x);
   }
   // Near enough to follow an upstream change that keeps the shape in place.
   const float tol = Diagonal(m) * 0.05f;
   int miss = 0;
   if (mode == "f")
   {
      std::vector<float> fc(s.face.size() * 3), fn(s.face.size() * 3);
      for (size_t f = 0; f < s.face.size(); f++)
         FaceData(m, f, &fc[f * 3], &fn[f * 3]);
      auto pick = [&](size_t f) {
         s.face[f] = 1;
         for (int k = 0; k < 3; k++)
            s.point[m.indices[f * 3 + k]] = 1;
      };
      for (size_t i = 0, g = 0; i + 5 < nums.size(); i += 6, g++)
      {
         const float* nrm = &nums[i + 3];
         // The coarse triangle's footprint (when the line has one): every face of the mesh that lies inside it.
         bool hit = false;
         if (tail.size() >= (g + 1) * 9)
         {
            const float* t = &tail[g * 9];
            const float e0[3] = { t[3] - t[0], t[4] - t[1], t[5] - t[2] }, e1[3] = { t[6] - t[0], t[7] - t[1], t[8] - t[2] };
            const float n0[3] = { e0[1] * e1[2] - e0[2] * e1[1], e0[2] * e1[0] - e0[0] * e1[2], e0[0] * e1[1] - e0[1] * e1[0] };
            const float nl = std::sqrt(n0[0] * n0[0] + n0[1] * n0[1] + n0[2] * n0[2]);
            const float d00 = e0[0] * e0[0] + e0[1] * e0[1] + e0[2] * e0[2], d11 = e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2];
            const float d01 = e0[0] * e1[0] + e0[1] * e1[1] + e0[2] * e1[2];
            const float den = d00 * d11 - d01 * d01;
            if (nl > 1e-12f && std::fabs(den) > 1e-20f)
            {
               const float edge = std::sqrt(std::max({ d00, d11, d00 + d11 - 2.0f * d01 }));
               const float planeTol = std::max(edge * 0.15f, Diagonal(m) * 1e-4f), eps = 1e-3f;
               for (size_t f = 0; f < s.face.size(); f++)
               {
                  const float* n = &fn[f * 3];
                  if (n[0] * nrm[0] + n[1] * nrm[1] + n[2] * nrm[2] < 0.9f)
                     continue;
                  const float d[3] = { fc[f * 3] - t[0], fc[f * 3 + 1] - t[1], fc[f * 3 + 2] - t[2] };
                  if (std::fabs(d[0] * n0[0] + d[1] * n0[1] + d[2] * n0[2]) / nl > planeTol)
                     continue;
                  const float d0 = d[0] * e0[0] + d[1] * e0[1] + d[2] * e0[2], d1 = d[0] * e1[0] + d[1] * e1[1] + d[2] * e1[2];
                  const float u = (d11 * d0 - d01 * d1) / den, v = (d00 * d1 - d01 * d0) / den;
                  if (u >= -eps && v >= -eps && u + v <= 1.0f + eps)
                  {
                     pick(f);
                     hit = true;
                  }
               }
            }
         }
         if (hit)
            continue;
         int best = -1;
         float bestD = tol * tol;
         for (size_t f = 0; f < s.face.size(); f++)
         {
            const float* c = &fc[f * 3];
            const float* n = &fn[f * 3];
            if (n[0] * nums[i + 3] + n[1] * nums[i + 4] + n[2] * nums[i + 5] < 0.9f)
               continue;
            const float d = (c[0] - nums[i]) * (c[0] - nums[i]) + (c[1] - nums[i + 1]) * (c[1] - nums[i + 1]) +
                            (c[2] - nums[i + 2]) * (c[2] - nums[i + 2]);
            if (d <= bestD)
            {
               bestD = d;
               best = (int)f;
            }
         }
         if (best < 0)
         {
            miss++;
            continue;
         }
         pick((size_t)best);
      }
      WeldExpand(m, s);
   }
   else if (mode == "v" || mode == "e")
   {
      const size_t group = mode == "v" ? 3 : 6;
      // A point that reached further on the mesh it was picked on than the mesh now has edges is refined:
      // its move is spread over that reach as a tent, so the bump keeps its footprint and no spike appears.
      std::vector<float> soft;
      std::vector<std::pair<int, float>> tents;
      for (size_t i = 0, g = 0; i + group - 1 < nums.size(); i += group, g++)
      {
         int ends[2] = { -1, -1 };
         for (size_t j = 0; j < group; j += 3)
         {
            const int v = NearestVertex(m, &nums[i + j], tol);
            ends[j / 3] = v;
            if (v < 0)
               miss++;
            else
               s.point[v] = 1;
         }
         if (group == 6 && ends[0] >= 0 && ends[1] >= 0)
            s.edges.push_back({ (unsigned int)ends[0], (unsigned int)ends[1] });
         if (group == 3 && ends[0] >= 0 && g < tail.size() && tail[g] > 0.0f)
         {
            const float p[3] = { m.vertices[ends[0]].px, m.vertices[ends[0]].py, m.vertices[ends[0]].pz };
            if (PointReach(m, p) < tail[g] * 0.6f)
               tents.push_back({ ends[0], tail[g] });
         }
      }
      if (!tents.empty())
      {
         soft.assign(m.vertices.size(), 0.0f);
         for (const auto& t : tents)
         {
            const Vertex& c = m.vertices[t.first];
            for (size_t w = 0; w < soft.size(); w++)
            {
               const Vertex& q = m.vertices[w];
               const float d = std::sqrt((q.px - c.px) * (q.px - c.px) + (q.py - c.py) * (q.py - c.py) + (q.pz - c.pz) * (q.pz - c.pz));
               if (d < t.second)
                  soft[w] += 1.0f - d / t.second;
            }
         }
         // Points that were not refined move whole.
         for (size_t w = 0; w < soft.size(); w++)
            if (s.point[w])
               soft[w] = 1.0f;
         for (float& x : soft)
            x = std::min(x, 1.0f);
         s.soft = soft;
      }
      WeldExpand(m, s);
      // A face is selected when all its points are, as in Blender.
      for (size_t f = 0; f < s.face.size(); f++)
         s.face[f] = s.point[m.indices[f * 3]] && s.point[m.indices[f * 3 + 1]] && s.point[m.indices[f * 3 + 2]];
   }
   if (missed)
      *missed += miss;
   return s;
}

Mesh ExtrudeRegion(const Mesh& in, float distance)
{
   const size_t faces = in.FaceCount();
   float N[3] = { 0, 0, 0 };
   for (size_t f = 0; f < faces; f++)
      if (in.FaceSelected(f))
      {
         float c[3], n[3], area;
         FaceData(in, f, c, n, &area);
         for (int k = 0; k < 3; k++)
            N[k] += n[k] * area;
      }
   const float len = std::sqrt(N[0] * N[0] + N[1] * N[1] + N[2] * N[2]);
   if (len < 1e-12f)
      return in;
   for (int k = 0; k < 3; k++)
      N[k] = N[k] / len * distance;

   const bool colours = in.HasVertexColor();
   Mesh out;
   out.vertices = in.vertices;
   if (colours)
      out.vertexColor = in.vertexColor;
   auto colourOf = [&](unsigned int v) {
      if (colours)
         for (int k = 0; k < 3; k++)
            out.vertexColor.push_back(in.vertexColor[v * 3 + k]);
   };
   auto lifted = [&](const Vertex& v) {
      Vertex w = v;
      w.px += N[0];
      w.py += N[1];
      w.pz += N[2];
      return w;
   };

   for (size_t f = 0; f < faces; f++)
      if (!in.FaceSelected(f))
         for (int k = 0; k < 3; k++)
            out.indices.push_back(in.indices[f * 3 + k]);
   const size_t kept = out.FaceCount();

   // The cap: a lifted copy of every vertex the region uses.
   std::unordered_map<unsigned int, unsigned int> cap;
   for (size_t f = 0; f < faces; f++)
      if (in.FaceSelected(f))
         for (int k = 0; k < 3; k++)
         {
            const unsigned int v = in.indices[f * 3 + k];
            auto it = cap.find(v);
            if (it == cap.end())
            {
               it = cap.emplace(v, (unsigned int)out.vertices.size()).first;
               out.vertices.push_back(lifted(in.vertices[v]));
               colourOf(v);
            }
            out.indices.push_back(it->second);
         }
   const size_t capEnd = out.FaceCount();

   // The outline: directed edges whose reverse no selected face has.
   const std::vector<int> ids = PointIds(in);
   std::set<std::pair<int, int>> directed;
   for (size_t f = 0; f < faces; f++)
      if (in.FaceSelected(f))
         for (int k = 0; k < 3; k++)
            directed.insert({ ids[in.indices[f * 3 + k]], ids[in.indices[f * 3 + (k + 1) % 3]] });
   for (size_t f = 0; f < faces; f++)
   {
      if (!in.FaceSelected(f))
         continue;
      for (int k = 0; k < 3; k++)
      {
         const unsigned int a = in.indices[f * 3 + k], b = in.indices[f * 3 + (k + 1) % 3];
         if (directed.count({ ids[b], ids[a] }))
            continue;
         // Its own four vertices, so the wall shades flat against the cap.
         const unsigned int base = (unsigned int)out.vertices.size();
         Vertex wa = in.vertices[a], wb = in.vertices[b];
         wa.u = 0; wa.v = 0;
         wb.u = 1; wb.v = 0;
         Vertex ta = lifted(wa), tb = lifted(wb);
         ta.v = 1;
         tb.v = 1;
         out.vertices.push_back(wa);
         out.vertices.push_back(wb);
         out.vertices.push_back(tb);
         out.vertices.push_back(ta);
         colourOf(a);
         colourOf(b);
         colourOf(b);
         colourOf(a);
         const unsigned int tri[6] = { base, base + 1, base + 2, base, base + 2, base + 3 };
         out.indices.insert(out.indices.end(), tri, tri + 6);
      }
   }
   out.faceMask.assign(out.FaceCount(), 0);
   for (size_t f = kept; f < capEnd; f++)
      out.faceMask[f] = 1;
   IndexNormals(out);
   return out;
}

namespace
{
// Loop Cut: walks from the edge nearest a-b across quads (triangle pairs that share their longest edge) both
// ways, and splits each into n + 1 strips. A triangle at an open end is fanned, so no crack opens there.
bool LoopCut(Mesh& m, const float ea[3], const float eb[3], int n, float slide, Selection& sel)
{
   constexpr int kMaxCuts = 64;
   constexpr float kFlat = 0.7f;   // cosine: how far two triangles may fold and still be one quad
   n = std::clamp(n, 1, kMaxCuts);
   slide = std::clamp(slide, -0.99f, 0.99f);
   const size_t faces = m.FaceCount();
   const std::vector<int> ids = PointIds(m);
   const auto key = [](int a, int b) { return std::make_pair(std::min(a, b), std::max(a, b)); };
   const auto far = [&](unsigned int i, const float p[3]) {
      const Vertex& v = m.vertices[i];
      return (v.px - p[0]) * (v.px - p[0]) + (v.py - p[1]) * (v.py - p[1]) + (v.pz - p[2]) * (v.pz - p[2]);
   };
   std::map<std::pair<int, int>, std::vector<size_t>> byEdge;
   std::vector<int> longest(faces, 0);
   for (size_t f = 0; f < faces; f++)
   {
      float most = -1.0f;
      for (int k = 0; k < 3; k++)
      {
         const unsigned int i = m.indices[f * 3 + k], j = m.indices[f * 3 + (k + 1) % 3];
         byEdge[key(ids[i], ids[j])].push_back(f);
         const float p[3] = { m.vertices[j].px, m.vertices[j].py, m.vertices[j].pz };
         if (const float len = far(i, p); len > most)
         {
            most = len;
            longest[f] = k;
         }
      }
   }
   // The quad a triangle belongs to: its four corners in winding order, and the other triangle.
   const auto quadOf = [&](size_t f, unsigned int c[4], size_t& g) {
      const int k = longest[f];
      const unsigned int x = m.indices[f * 3 + k], y = m.indices[f * 3 + (k + 1) % 3];
      for (size_t o : byEdge[key(ids[x], ids[y])])
      {
         const int ko = longest[o];
         const unsigned int ox = m.indices[o * 3 + ko], oy = m.indices[o * 3 + (ko + 1) % 3];
         if (o == f || ids[ox] != ids[y] || ids[oy] != ids[x])
            continue;
         float cf[3], nf[3], co[3], no[3];
         FaceData(m, f, cf, nf);
         FaceData(m, o, co, no);
         if (nf[0] * no[0] + nf[1] * no[1] + nf[2] * no[2] < kFlat)
            continue;
         g = o;
         c[0] = m.indices[f * 3 + (k + 2) % 3];
         c[1] = x;
         c[2] = m.indices[o * 3 + (ko + 2) % 3];
         c[3] = y;
         return true;
      }
      return false;
   };
   // The edge meant: of the edges that bound a quad, the one whose ends lie nearest a and b.
   float best = 1e30f;
   int startA = -1, startB = -1;
   for (size_t f = 0; f < faces; f++)
   {
      unsigned int c[4];
      size_t g;
      if (!quadOf(f, c, g))
         continue;
      for (int k = 0; k < 4; k++)
      {
         const unsigned int i = c[k], j = c[(k + 1) % 4];
         const float ab = far(i, ea) + far(j, eb), ba = far(j, ea) + far(i, eb);
         if (std::min(ab, ba) < best)
         {
            best = std::min(ab, ba);
            startA = ids[ab <= ba ? i : j];
            startB = ids[ab <= ba ? j : i];
         }
      }
   }
   if (startA < 0)
      return false;
   struct Cut { unsigned int a, b, a2, b2; bool forward; };   // the edge toward b, the edge across, whether a comes first in winding
   std::vector<Cut> cuts;
   std::vector<unsigned char> used(faces, 0);
   std::vector<std::pair<int, int>> ends;
   for (int way = 0; way < 2; way++)
   {
      int a = startA, b = startB;
      for (bool on = true; on;)
      {
         on = false;
         for (size_t f : byEdge[key(a, b)])
         {
            unsigned int c[4];
            size_t g;
            if (used[f] || !quadOf(f, c, g) || used[g])
               continue;
            int k = 0;
            while (k < 4 && key(ids[c[k]], ids[c[(k + 1) % 4]]) != key(a, b))
               k++;
            if (k == 4)
               continue;
            const unsigned int i = c[k], j = c[(k + 1) % 4], j2 = c[(k + 2) % 4], i2 = c[(k + 3) % 4];
            const bool forward = ids[i] == a;
            cuts.push_back(forward ? Cut{ i, j, i2, j2, true } : Cut{ j, i, j2, i2, false });
            used[f] = used[g] = 1;
            a = ids[cuts.back().a2];
            b = ids[cuts.back().b2];
            on = true;
            break;
         }
      }
      ends.push_back({ a, b });
   }
   if (cuts.empty())
      return false;
   const size_t old = m.vertices.size();
   const bool color = m.HasVertexColor(), mask = m.vertexMask.size() == old;
   std::map<std::tuple<unsigned int, unsigned int, int>, unsigned int> made;
   const auto at = [&](unsigned int a, unsigned int b, int j) {
      if (j == 0 || j == n + 1)
         return j == 0 ? a : b;
      const auto [it, fresh] = made.try_emplace({ a, b, j }, (unsigned int)m.vertices.size());
      if (!fresh)
         return it->second;
      const float t = ((float)j + slide) / (float)(n + 1);
      const auto mix = [t](float x, float y) { return x + (y - x) * t; };
      const Vertex p = m.vertices[a], q = m.vertices[b];
      Vertex v;
      v.px = mix(p.px, q.px), v.py = mix(p.py, q.py), v.pz = mix(p.pz, q.pz);
      v.nx = mix(p.nx, q.nx), v.ny = mix(p.ny, q.ny), v.nz = mix(p.nz, q.nz);
      v.u = mix(p.u, q.u), v.v = mix(p.v, q.v);
      const float len = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
      if (len > 1e-9f)
         v.nx /= len, v.ny /= len, v.nz /= len;
      m.vertices.push_back(v);
      for (int k = 0; k < 3 && color; k++)
         m.vertexColor.push_back(mix(m.vertexColor[a * 3 + k], m.vertexColor[b * 3 + k]));
      if (mask)
         m.vertexMask.push_back(mix(m.vertexMask[a], m.vertexMask[b]));
      return it->second;
   };
   std::vector<unsigned int> out;
   const auto tri = [&out](unsigned int a, unsigned int b, unsigned int c) { out.insert(out.end(), { a, b, c }); };
   for (size_t f = 0; f < faces; f++)
   {
      if (used[f])
         continue;
      int side = -1;
      bool flip = false;
      for (int k = 0; k < 3 && side < 0; k++)
      {
         const int i = ids[m.indices[f * 3 + k]], j = ids[m.indices[f * 3 + (k + 1) % 3]];
         for (const auto& e : ends)
            if (key(i, j) == key(e.first, e.second))
            {
               side = k;
               flip = i != e.first;
            }
      }
      const unsigned int i = m.indices[f * 3 + std::max(side, 0)], j = m.indices[f * 3 + (std::max(side, 0) + 1) % 3], tip = m.indices[f * 3 + (std::max(side, 0) + 2) % 3];
      if (side < 0)
         tri(i, j, tip);
      else
         for (int s = 0; s <= n; s++)
         {
            const unsigned int lo = flip ? at(j, i, s) : at(i, j, s), hi = flip ? at(j, i, s + 1) : at(i, j, s + 1);
            tri(flip ? hi : lo, flip ? lo : hi, tip);
         }
   }
   for (const Cut& c : cuts)
      for (int s = 0; s <= n; s++)
      {
         const unsigned int p = at(c.a, c.b, s), q = at(c.a, c.b, s + 1), p2 = at(c.a2, c.b2, s), q2 = at(c.a2, c.b2, s + 1);
         tri(p, c.forward ? q : q2, c.forward ? q2 : q);
         tri(p, c.forward ? q2 : p2, c.forward ? p2 : q2);
      }
   m.indices = std::move(out);
   m.faceMask.clear();
   m.selectionGroup.clear();
   sel = Selection();
   sel.kind = 'v';
   sel.point.assign(m.vertices.size(), 0);
   std::fill(sel.point.begin() + (std::ptrdiff_t)old, sel.point.end(), (unsigned char)1);
   sel.face.assign(m.FaceCount(), 0);
   return true;
}

}

Mesh Apply(const Mesh& in, const std::string& ops, int* missed, Selection* selection)
{
   Mesh cur = in;
   if (ops.empty())
      return cur;
   Selection sel;
   sel.point.assign(cur.vertices.size(), 0);
   sel.face.assign(cur.FaceCount(), 0);
   bool moved = false;
   std::istringstream lines(ops);
   std::string line;
   while (std::getline(lines, line))
   {
      std::istringstream in(line);
      std::string op;
      if (!(in >> op))
         continue;
      if (op == "sel")
      {
         sel = Select(cur, line, missed);
         continue;
      }
      float a[3] = { 0, 0, 0 };
      in >> a[0] >> a[1] >> a[2];
      if (op == "move" || op == "rotate" || op == "scale")
      {
         if (!Any(sel.point))
            continue;
         float c[3];
         Median(cur, sel, c);
         float deg = 0.0f;
         in >> deg;
         // Rodrigues: the turn about the unit axis.
         float ax[3] = { a[0], a[1], a[2] };
         const float alen = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
         if (op == "rotate" && alen < 1e-9f)
            continue;
         for (int k = 0; k < 3 && op == "rotate"; k++)
            ax[k] /= alen;
         const float th = deg * 3.14159265f / 180.0f, ct = std::cos(th), st = std::sin(th);
         for (size_t i = 0; i < cur.vertices.size(); i++)
         {
            const float w = sel.soft.size() == cur.vertices.size() ? sel.soft[i] : (sel.point[i] ? 1.0f : 0.0f);
            if (w <= 0.0f)
               continue;
            Vertex& v = cur.vertices[i];
            if (op == "move")
            {
               v.px += a[0] * w;
               v.py += a[1] * w;
               v.pz += a[2] * w;
               continue;
            }
            float p[3] = { v.px - c[0], v.py - c[1], v.pz - c[2] };
            if (op == "scale")
               for (int k = 0; k < 3; k++)
                  p[k] *= a[k];
            else
            {
               const float d = ax[0] * p[0] + ax[1] * p[1] + ax[2] * p[2];
               const float x[3] = { ax[1] * p[2] - ax[2] * p[1], ax[2] * p[0] - ax[0] * p[2], ax[0] * p[1] - ax[1] * p[0] };
               for (int k = 0; k < 3; k++)
                  p[k] = p[k] * ct + x[k] * st + ax[k] * d * (1.0f - ct);
            }
            v.px += (p[0] + c[0] - v.px) * w;
            v.py += (p[1] + c[1] - v.py) * w;
            v.pz += (p[2] + c[2] - v.pz) * w;
         }
         moved = true;
         continue;
      }
      if (op == "tosphere" || op == "pushpull" || op == "shrink" || op == "shear" || op == "bend" || op == "vslide")
      {
         if (!Any(sel.point))
            continue;
         float c[3];
         Median(cur, sel, c);
         float b4 = 0.0f, n[3] = { 0, 0, 0 };
         in >> b4 >> n[0] >> n[1] >> n[2];
         const size_t nv = cur.vertices.size();
         auto weight = [&](size_t i) { return sel.soft.size() == nv ? sel.soft[i] : (sel.point[i] ? 1.0f : 0.0f); };
         int idCount = 0;
         const std::vector<int> ids = PointIds(cur, &idCount);
         std::vector<float> target((size_t)idCount * 3, 0.0f);
         std::vector<unsigned char> has((size_t)idCount, 0);
         auto len3 = [](const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); };
         // Per point id: the new place at full weight; split corners share one place.
         if (op == "tosphere")
         {
            // To Sphere: each point toward the mean distance from the median, by factor a[0].
            double mean = 0.0;
            int cnt = 0;
            for (size_t i = 0; i < nv; i++)
               if (weight(i) > 0.0f)
               {
                  const float d[3] = { cur.vertices[i].px - c[0], cur.vertices[i].py - c[1], cur.vertices[i].pz - c[2] };
                  mean += len3(d);
                  cnt++;
               }
            const float r = cnt > 0 ? (float)(mean / cnt) : 0.0f;
            for (size_t i = 0; i < nv; i++)
            {
               const float d[3] = { cur.vertices[i].px - c[0], cur.vertices[i].py - c[1], cur.vertices[i].pz - c[2] };
               const float l = len3(d), k = l > 1e-9f ? 1.0f + a[0] * (r / l - 1.0f) : 1.0f;
               for (int j = 0; j < 3; j++)
                  target[(size_t)ids[i] * 3 + j] = c[j] + d[j] * k;
               has[(size_t)ids[i]] = 1;
            }
         }
         else if (op == "pushpull")
         {
            // Push / Pull: each point along its line to the median by a distance (positive pulls away).
            for (size_t i = 0; i < nv; i++)
            {
               const float d[3] = { cur.vertices[i].px - c[0], cur.vertices[i].py - c[1], cur.vertices[i].pz - c[2] };
               const float l = len3(d), k = l > 1e-9f ? (l + a[0]) / l : 1.0f;
               for (int j = 0; j < 3; j++)
                  target[(size_t)ids[i] * 3 + j] = c[j] + d[j] * k;
               has[(size_t)ids[i]] = 1;
            }
         }
         else if (op == "shrink")
         {
            // Shrink / Fatten: along the point's averaged normal (its faces' area-weighted normals).
            std::vector<float> nn((size_t)idCount * 3, 0.0f);
            for (size_t f = 0; f < cur.FaceCount(); f++)
            {
               const Vertex& p0 = cur.vertices[cur.indices[f * 3]];
               const Vertex& p1 = cur.vertices[cur.indices[f * 3 + 1]];
               const Vertex& p2 = cur.vertices[cur.indices[f * 3 + 2]];
               const float u[3] = { p1.px - p0.px, p1.py - p0.py, p1.pz - p0.pz }, w[3] = { p2.px - p0.px, p2.py - p0.py, p2.pz - p0.pz };
               const float fn[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
               for (int k = 0; k < 3; k++)
                  for (int j = 0; j < 3; j++)
                     nn[(size_t)ids[cur.indices[f * 3 + k]] * 3 + j] += fn[j];
            }
            for (size_t i = 0; i < nv; i++)
            {
               float* v = &nn[(size_t)ids[i] * 3];
               const float l = len3(v);
               const float p[3] = { cur.vertices[i].px, cur.vertices[i].py, cur.vertices[i].pz };
               for (int j = 0; j < 3; j++)
                  target[(size_t)ids[i] * 3 + j] = p[j] + (l > 1e-12f ? v[j] / l : 0.0f) * a[0];
               has[(size_t)ids[i]] = 1;
            }
         }
         else if (op == "shear")
         {
            // Shear: along the unit direction a by factor b4 times the distance along the unit axis n.
            for (size_t i = 0; i < nv; i++)
            {
               const float d[3] = { cur.vertices[i].px - c[0], cur.vertices[i].py - c[1], cur.vertices[i].pz - c[2] };
               const float t = (d[0] * n[0] + d[1] * n[1] + d[2] * n[2]) * b4;
               for (int j = 0; j < 3; j++)
                  target[(size_t)ids[i] * 3 + j] = c[j] + d[j] + a[j] * t;
               has[(size_t)ids[i]] = 1;
            }
         }
         else if (op == "bend")
         {
            // Bend: the selection's span along u rolled into an arc of b4 degrees about the axis a.
            float ax[3] = { a[0], a[1], a[2] }, u[3] = { n[0], n[1], n[2] };
            const float al = len3(ax), ul = len3(u);
            if (al < 1e-9f || ul < 1e-9f)
               continue;
            for (int j = 0; j < 3; j++)
            {
               ax[j] /= al;
               u[j] /= ul;
            }
            const float h[3] = { ax[1] * u[2] - ax[2] * u[1], ax[2] * u[0] - ax[0] * u[2], ax[0] * u[1] - ax[1] * u[0] };
            float lo = 1e30f, hi = -1e30f;
            for (size_t i = 0; i < nv; i++)
               if (weight(i) > 0.0f)
               {
                  const float t = (cur.vertices[i].px - c[0]) * u[0] + (cur.vertices[i].py - c[1]) * u[1] + (cur.vertices[i].pz - c[2]) * u[2];
                  lo = std::min(lo, t);
                  hi = std::max(hi, t);
               }
            const float th = b4 * 3.14159265f / 180.0f;
            if (std::fabs(th) < 1e-6f || hi - lo < 1e-9f)
               continue;
            const float R = (hi - lo) / th;
            for (size_t i = 0; i < nv; i++)
            {
               const float d[3] = { cur.vertices[i].px - c[0], cur.vertices[i].py - c[1], cur.vertices[i].pz - c[2] };
               const float x = d[0] * u[0] + d[1] * u[1] + d[2] * u[2], y = d[0] * h[0] + d[1] * h[1] + d[2] * h[2];
               const float z = d[0] * ax[0] + d[1] * ax[1] + d[2] * ax[2];
               const float phi = x / R, x2 = (R - y) * std::sin(phi), y2 = R - (R - y) * std::cos(phi);
               for (int j = 0; j < 3; j++)
                  target[(size_t)ids[i] * 3 + j] = c[j] + u[j] * x2 + h[j] * y2 + ax[j] * z;
               has[(size_t)ids[i]] = 1;
            }
         }
         else
         {
            // Vertex Slide: each point along the edge to the neighbour that points most along a, by factor b4.
            std::vector<float> pos((size_t)idCount * 3, 0.0f);
            for (size_t i = 0; i < nv; i++)
            {
               pos[(size_t)ids[i] * 3] = cur.vertices[i].px;
               pos[(size_t)ids[i] * 3 + 1] = cur.vertices[i].py;
               pos[(size_t)ids[i] * 3 + 2] = cur.vertices[i].pz;
            }
            std::vector<int> best((size_t)idCount, -1);
            std::vector<float> score((size_t)idCount, -2.0f);
            const float dl = len3(a);
            for (size_t f = 0; dl > 1e-9f && f < cur.FaceCount(); f++)
               for (int k = 0; k < 3; k++)
                  for (int e = 1; e < 3; e++)
                  {
                     const int p = ids[cur.indices[f * 3 + k]], q = ids[cur.indices[f * 3 + (k + e) % 3]];
                     if (p == q)
                        continue;
                     const float d[3] = { pos[(size_t)q * 3] - pos[(size_t)p * 3], pos[(size_t)q * 3 + 1] - pos[(size_t)p * 3 + 1],
                                          pos[(size_t)q * 3 + 2] - pos[(size_t)p * 3 + 2] };
                     const float l = len3(d);
                     const float sc = l > 1e-9f ? (d[0] * a[0] + d[1] * a[1] + d[2] * a[2]) / (l * dl) : -2.0f;
                     if (sc > score[(size_t)p])
                     {
                        score[(size_t)p] = sc;
                        best[(size_t)p] = q;
                     }
                  }
            for (size_t i = 0; i < nv; i++)
            {
               const int p = ids[i], q = best[(size_t)p];
               for (int j = 0; j < 3; j++)
                  target[(size_t)p * 3 + j] = pos[(size_t)p * 3 + j] + (q >= 0 ? (pos[(size_t)q * 3 + j] - pos[(size_t)p * 3 + j]) * b4 : 0.0f);
               has[(size_t)p] = 1;
            }
         }
         for (size_t i = 0; i < nv; i++)
         {
            const float w = weight(i);
            if (w <= 0.0f || !has[(size_t)ids[i]])
               continue;
            Vertex& v = cur.vertices[i];
            const float* t = &target[(size_t)ids[i] * 3];
            v.px += (t[0] - v.px) * w;
            v.py += (t[1] - v.py) * w;
            v.pz += (t[2] - v.pz) * w;
         }
         moved = true;
         continue;
      }
      if (op == "loopcut")
      {
         float b[3] = { 0, 0, 0 }, count = 1.0f, slide = 0.0f;
         in >> b[0] >> b[1] >> b[2] >> count >> slide;
         if (!LoopCut(cur, a, b, (int)count, slide, sel) && missed != nullptr)
            ++*missed;
         continue;
      }
      if (op != "extrude" && op != "inset" && op != "delete")
         continue;
      if (op == "delete" && (sel.kind == 'v' || sel.kind == 'e'))
      {
         // Delete Vertices / Delete Edges take every face that uses them, a whole flat patch at a time.
         const std::vector<int> ids = PointIds(cur);
         std::set<int> edgeIds;
         for (const auto& e : sel.edges)
            edgeIds.insert(std::min(ids[e.first], ids[e.second]) * 1000003 + std::max(ids[e.first], ids[e.second]));
         std::vector<unsigned char> hit(cur.FaceCount(), 0);
         for (size_t f = 0; f < hit.size(); f++)
         {
            int p[3];
            for (int k = 0; k < 3; k++)
               p[k] = ids[cur.indices[f * 3 + k]];
            bool use = false;
            for (int k = 0; k < 3; k++)
            {
               if (sel.kind == 'v')
                  use = use || sel.point[cur.indices[f * 3 + k]];
               else
                  use = use || edgeIds.count(std::min(p[k], p[(k + 1) % 3]) * 1000003 + std::max(p[k], p[(k + 1) % 3]));
            }
            if (use && !hit[f])
               for (size_t g : FlatPatch(cur, f))
                  hit[g] = 1;
         }
         sel.face = hit;
      }
      if (!Any(sel.face))
         continue;
      if (moved)
         IndexNormals(cur);
      cur.faceMask = sel.face;
      if (op == "extrude")
         cur = ExtrudeRegion(cur, a[0]);
      else if (op == "inset")
      {
         cur = MeshOps::InsetFaces(cur, a[0], 0.0f, 30.0f);
         IndexNormals(cur);
      }
      else
      {
         cur = MeshOps::DeleteSelected(cur, false);
         cur.faceMask.clear();
      }
      sel = FromFaceMask(cur);
      moved = false;
   }
   if (moved)
      IndexNormals(cur);
   cur.faceMask.clear();
   if (selection)
      *selection = std::move(sel);
   return cur;
}
}
