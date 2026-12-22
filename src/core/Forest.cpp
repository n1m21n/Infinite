#include "Forest.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>

namespace
{
   constexpr float kPi = 3.14159265f;
   constexpr int kSeeds = 7;            // seeds that fall for every tree wanted
   constexpr float kSqueeze = 0.86f;    // tighter than touching: crowns do mingle

   uint64_t Mix(uint64_t z)
   {
      z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
      z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
      return z ^ (z >> 31);
   }
   float Roll(uint64_t seed, uint64_t i, uint64_t what)
   {
      return (float)(Mix(seed * 0x9E3779B97F4A7C15ull + i * 0xD1342543DE82EF95ull + what * 0xA0761D6478BD642Full) >> 40) / 16777216.0f;
   }
   // Soft lumps, 0..1, for groves and clearings.
   float Lumps(float x, float y, uint64_t seed)
   {
      const float fx = std::floor(x), fy = std::floor(y);
      float tx = x - fx, ty = y - fy;
      tx = tx * tx * (3 - 2 * tx), ty = ty * ty * (3 - 2 * ty);
      auto At = [&](float dx, float dy) { return Roll(seed, (uint64_t)(int64_t)(fx + dx + 4096.0f) * 8192 + (uint64_t)(int64_t)(fy + dy + 4096.0f), 77); };
      const float a = At(0, 0), b = At(1, 0), c = At(0, 1), d = At(1, 1);
      return (a + (b - a) * tx) * (1 - ty) + (c + (d - c) * tx) * ty;
   }
   float Smooth(float a, float b, float x)
   {
      const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
      return t * t * (3.0f - 2.0f * t);
   }

   // What a species asks of the ground, and how wide its crown is over its height.
   struct Taste { float high, wet, steep, crown; };
   constexpr Taste kTastes[3] = {
      { 0.22f, 0.55f, 0.55f, 0.40f },   // oak: low, good soil
      { 0.68f, 0.30f, 0.90f, 0.19f },   // pine: high, holds on slopes
      { 0.42f, 0.60f, 0.75f, 0.20f },   // birch: damp ground, first into gaps
   };

   struct Seed { float x, z, y, nx, ny, nz, size, crown; int kind; };
}

void Forest::Sow(const Settings& s, const Terrain::Land& land, float side, float tall, std::vector<Plant>& out)
{
   out.clear();
   const bool ground = land.n > 1 && !land.height.empty();
   if (ground)
      side = land.size;
   if (s.count <= 0 || side <= 0.0f)
      return;
   const uint64_t seed = (uint64_t)(uint32_t)s.seed + 11;
   const int n = land.n;
   const float steep = std::clamp(s.steepest, 1.0f, 90.0f);
   auto Read = [&](const std::vector<float>& m, float u, float v) {
      const float x = std::clamp(u, 0.0f, 1.0f) * (n - 1), y = std::clamp(v, 0.0f, 1.0f) * (n - 1);
      const int ix = std::min((int)x, n - 2), iy = std::min((int)y, n - 2);
      const float fx = x - ix, fy = y - iy;
      const float* p = &m[(size_t)iy * n + ix];
      return (p[0] * (1 - fx) + p[1] * fx) * (1 - fy) + (p[n] * (1 - fx) + p[n + 1] * fx) * fy;
   };

   std::vector<Seed> seeds;
   const size_t fall = (size_t)s.count * kSeeds;
   seeds.reserve(fall);
   const int row = std::max(1, (int)std::ceil(std::sqrt((double)fall)));
   for (size_t i = 0; i < (size_t)row * row; i++)
   {
      // One to a square, anywhere in it: even, without a pattern.
      const float u = ((i % row) + Roll(seed, i, 1)) / row, v = ((i / row) + Roll(seed, i, 2)) / row;
      Seed d;
      d.x = (u - 0.5f) * side, d.z = (v - 0.5f) * side;
      d.y = 0.0f, d.nx = 0.0f, d.ny = 1.0f, d.nz = 0.0f;
      float high = 0.3f, wet = 0.5f, slope = 0.0f, live = 1.0f;
      if (ground)
      {
         d.y = Read(land.height, u, v);
         slope = Read(land.slope, u, v) * 90.0f;
         high = d.y / std::max(tall, 1e-6f);
         wet = std::clamp(Read(land.soil, u, v) * 0.7f + Read(land.flow, u, v) * 0.6f, 0.0f, 1.0f);
         const float e = 1.0f / (n - 1), w = 2.0f * e * side;
         const float gx = (Read(land.height, u + e, v) - Read(land.height, u - e, v)) / w, gz = (Read(land.height, u, v + e) - Read(land.height, u, v - e)) / w;
         const float l = 1.0f / std::sqrt(gx * gx + gz * gz + 1.0f);
         d.nx = -gx * l, d.ny = l, d.nz = -gz * l;
         live = 1.0f - Smooth(steep * 0.75f, steep, slope);
         live *= s.treeline >= 1.0f ? 1.0f : 1.0f - Smooth(s.treeline * 0.85f, s.treeline, high);
         live *= 1.0f - Smooth(0.72f, 0.9f, Read(land.flow, u, v));   // not in the river
      }
      const float grove = Lumps(u * 7.0f, v * 7.0f, seed) * 0.65f + Lumps(u * 17.0f, v * 17.0f, seed + 1) * 0.35f;
      live *= 1.0f - s.clump * (1.0f - Smooth(0.30f, 0.62f, grove));
      if (Roll(seed, i, 3) >= live)
         continue;
      float best = -1e9f;
      d.kind = 0;
      for (int k = 0; k < 3; k++)
      {
         if (!s.on[k])
            continue;
         const Taste& t = kTastes[k];
         const float stand = Lumps(u * 4.0f + 31.0f * k, v * 4.0f, seed + 5 + k);
         const float want = 1.0f - 1.6f * std::fabs(high - t.high) - 0.7f * std::fabs(wet - t.wet) - 0.9f * std::max(0.0f, slope / steep - t.steep) +
                            0.9f * stand + s.mix * 1.4f * Roll(seed, i, 10 + k);
         if (want > best)
            best = want, d.kind = k;
      }
      // Old trees are few; near the tree line all stay small.
      const float luck = Roll(seed, i, 4);
      const float cold = ground && s.treeline < 1.0f ? 1.0f - 0.55f * Smooth(s.treeline * 0.5f, s.treeline, high) : 1.0f;
      d.size = s.size * cold * (0.28f + 0.72f * std::pow(luck, 1.6f - 1.1f * s.age)) * (0.92f + 0.16f * Roll(seed, i, 5));
      d.crown = d.size * kTastes[d.kind].crown;
      seeds.push_back(d);
   }

   // The tallest first: it holds its ground, and whatever stands in its shade is
   // gone. A birch or a pine bears less shade than an oak.
   std::vector<int> order(seeds.size());
   std::iota(order.begin(), order.end(), 0);
   std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return seeds[a].size > seeds[b].size; });
   const float cell = std::max(s.size * 0.44f, side / 512.0f);
   const int across = std::max(1, (int)std::ceil(side / cell)) + 2;
   std::vector<std::vector<int>> grid((size_t)across * across);
   auto Cell = [&](float v) { return std::clamp((int)((v + side * 0.5f) / cell) + 1, 0, across - 1); };
   std::vector<int> alive;
   alive.reserve(s.count);
   const float squeeze = kSqueeze * (0.55f + 0.6f * s.age);
   for (int i : order)
   {
      const Seed& d = seeds[i];
      const int cx = Cell(d.x), cz = Cell(d.z);
      bool shaded = false;
      for (int z = std::max(cz - 2, 0); z <= std::min(cz + 2, across - 1) && !shaded; z++)
         for (int x = std::max(cx - 2, 0); x <= std::min(cx + 2, across - 1) && !shaded; x++)
            for (int j : grid[(size_t)z * across + x])
            {
               const Seed& o = seeds[j];
               const float dx = o.x - d.x, dz = o.z - d.z, room = (o.crown + d.crown) * squeeze;
               if (dx * dx + dz * dz < room * room)
               {
                  shaded = true;
                  break;
               }
            }
      if (shaded)
         continue;
      grid[(size_t)cz * across + cx].push_back(i);
      alive.push_back(i);
   }
   // More than were asked for: some go at random, so that no size is favoured.
   if ((int)alive.size() > s.count)
   {
      std::stable_sort(alive.begin(), alive.end(), [&](int a, int b) { return Roll(seed, a, 6) < Roll(seed, b, 6); });
      alive.resize(s.count);
      std::sort(alive.begin(), alive.end());
   }

   out.reserve(alive.size());
   for (int i : alive)
   {
      const Seed& d = seeds[i];
      Plant p;
      p.p[0] = d.x, p.p[1] = d.y, p.p[2] = d.z;
      p.up[0] = d.nx, p.up[1] = d.ny, p.up[2] = d.nz;
      p.turn = Roll(seed, i, 7) * 2.0f * kPi;
      p.size = d.size;
      p.tint = Roll(seed, i, 8);
      p.kind = d.kind;
      p.shape = (int)(Roll(seed, i, 9) * 65536.0f);
      out.push_back(p);
   }
}
