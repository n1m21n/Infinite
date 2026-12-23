#include "MeshShading.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>

void MeshShading::SmoothByAngle(Mesh& mesh, float degrees)
{
   const size_t corners = mesh.indices.size() / 3 * 3, faces = corners / 3;
   if (faces == 0 || mesh.ribbonStart > 0)
      return;

   // One number per place.
   struct Key
   {
      int64_t x, y, z;
      bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; }
   };
   struct Hash
   {
      size_t operator()(const Key& k) const
      {
         uint64_t h = (uint64_t)k.x * 0x9E3779B97F4A7C15ull ^ (uint64_t)k.y * 0xC2B2AE3D27D4EB4Full ^ (uint64_t)k.z * 0x165667B19E3779F9ull;
         return (size_t)(h ^ h >> 31);
      }
   };
   float lo = 1e30f, hi = -1e30f;
   for (const Vertex& v : mesh.vertices)
      for (const float q : { v.px, v.py, v.pz })
         if (std::isfinite(q)) { lo = std::min(lo, q); hi = std::max(hi, q); }
   const double unit = std::max((double)hi - lo, 1e-12) * 1e-6;
   std::vector<unsigned> place(mesh.vertices.size());
   {
      std::unordered_map<Key, unsigned, Hash> seen;
      seen.reserve(mesh.vertices.size());
      for (size_t i = 0; i < place.size(); i++)
      {
         const Vertex& v = mesh.vertices[i];
         auto cell = [&](float q) { return std::isfinite(q) ? (int64_t)std::llround(q / unit) : INT64_MAX; };
         place[i] = seen.emplace(Key{ cell(v.px), cell(v.py), cell(v.pz) }, (unsigned)i).first->second;
      }
   }

   std::vector<std::array<float, 3>> normal(faces);
   for (size_t f = 0; f < faces; f++)
   {
      const Vertex &a = mesh.vertices[mesh.indices[f * 3]], &b = mesh.vertices[mesh.indices[f * 3 + 1]], &c = mesh.vertices[mesh.indices[f * 3 + 2]];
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
   std::unordered_map<uint64_t, std::array<unsigned, 3>> edges; // how many faces have the edge, and its first two corners
   edges.reserve(corners);
   auto edgeKey = [&](unsigned corner)
   {
      const unsigned a = place[mesh.indices[corner]], b = place[mesh.indices[corner / 3 * 3 + (corner + 1) % 3]];
      return a < b ? (uint64_t)a << 32 | b : (uint64_t)b << 32 | a;
   };
   for (unsigned c = 0; c < corners; c++)
   {
      const auto it = edges.emplace(edgeKey(c), std::array<unsigned, 3>{ 0, 0, 0 }).first;
      if (it->second[0] < 2)
         it->second[1 + it->second[0]] = c;
      it->second[0]++;
   }
   const float limit = std::cos(std::clamp(degrees, 0.0f, 180.0f) * 3.14159265f / 180.0f) - 1e-5f;
   for (const auto& e : edges)
   {
      if (e.second[0] != 2) // a border, or more than two faces: sharp
         continue;
      const unsigned a = e.second[1], b = e.second[2];
      const auto &p = normal[a / 3], &q = normal[b / 3];
      if (p[0] * q[0] + p[1] * q[1] + p[2] * q[2] < limit)
         continue;
      const unsigned a2 = a / 3 * 3 + (a + 1) % 3, b2 = b / 3 * 3 + (b + 1) % 3;
      const bool same = place[mesh.indices[a]] == place[mesh.indices[b]]; // both faces run the edge the same way
      join(a, same ? b : b2);
      join(a2, same ? b2 : b);
   }

   // Each face counts by its angle at the corner, so how a flat side is cut into triangles does not show.
   std::vector<std::array<double, 3>> sum(corners, { 0, 0, 0 });
   for (unsigned c = 0; c < corners; c++)
   {
      const Vertex &a = mesh.vertices[mesh.indices[c]], &b = mesh.vertices[mesh.indices[c / 3 * 3 + (c + 1) % 3]],
                   &d = mesh.vertices[mesh.indices[c / 3 * 3 + (c + 2) % 3]];
      const double u[3] = { (double)b.px - a.px, (double)b.py - a.py, (double)b.pz - a.pz };
      const double w[3] = { (double)d.px - a.px, (double)d.py - a.py, (double)d.pz - a.pz };
      const double l = std::sqrt((u[0] * u[0] + u[1] * u[1] + u[2] * u[2]) * (w[0] * w[0] + w[1] * w[1] + w[2] * w[2]));
      const double angle = l > 0.0 ? std::acos(std::clamp((u[0] * w[0] + u[1] * w[1] + u[2] * w[2]) / l, -1.0, 1.0)) : 0.0;
      std::array<double, 3>& s = sum[find(c)];
      for (int k = 0; k < 3; k++)
         s[k] += normal[c / 3][k] * angle;
   }

   const bool coloured = mesh.HasVertexColor(), masked = mesh.vertexMask.size() == mesh.vertices.size();
   Mesh out;
   out.vertices.reserve(mesh.vertices.size());
   std::unordered_map<uint64_t, unsigned> made; // (the old vertex, its set) -> the new one
   made.reserve(corners);
   std::vector<unsigned> indices(corners);
   for (unsigned c = 0; c < corners; c++)
   {
      const unsigned from = mesh.indices[c], s = find(c);
      const auto it = made.emplace((uint64_t)from << 32 | s, (unsigned)out.vertices.size());
      if (it.second)
      {
         Vertex v = mesh.vertices[from];
         const double l = std::sqrt(sum[s][0] * sum[s][0] + sum[s][1] * sum[s][1] + sum[s][2] * sum[s][2]);
         if (l > 0.0) { v.nx = (float)(sum[s][0] / l); v.ny = (float)(sum[s][1] / l); v.nz = (float)(sum[s][2] / l); }
         out.vertices.push_back(v);
         if (coloured)
            out.vertexColor.insert(out.vertexColor.end(), &mesh.vertexColor[from * 3], &mesh.vertexColor[from * 3] + 3);
         if (masked)
            out.vertexMask.push_back(mesh.vertexMask[from]);
      }
      indices[c] = it.first->second;
   }
   mesh.vertices.swap(out.vertices);
   mesh.indices.swap(indices);
   mesh.vertexColor.swap(out.vertexColor);
   mesh.vertexMask.swap(out.vertexMask);
}
