#include "core/Terrain.h"

#include "nodes/SimThreads.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace Terrain
{
   namespace
   {
      constexpr float kTau = 6.28318531f;
      constexpr int kCoarsest = 64;
      constexpr float kCreep = 0.12f;
      constexpr size_t kRows = 8;              // smallest share of rows for a thread
      constexpr float kDiagonal = 1.41421356f;
      const int kDx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
      const int kDy[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };

      uint32_t Hash(int x, int y, uint32_t seed)
      {
         uint32_t h = (uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u ^ seed * 0xcb1ab31fu;
         h ^= h >> 15; h *= 0x2c1b3c6du;
         h ^= h >> 12; h *= 0x297a2d39u;
         return h ^ (h >> 15);
      }
      float Unit(uint32_t h) { return (float)(h >> 8) / 16777216.0f; }

      float Corner(int ix, int iy, float fx, float fy, uint32_t seed)
      {
         // Sixteen directions: enough that no axis shows, and no sine per point.
         static const struct Dirs
         {
            float x[16], y[16];
            Dirs() { for (int i = 0; i < 16; i++) x[i] = std::cos(kTau * (i + 0.5f) / 16), y[i] = std::sin(kTau * (i + 0.5f) / 16); }
         } d;
         const uint32_t k = Hash(ix, iy, seed) & 15u;
         return d.x[k] * fx + d.y[k] * fy;
      }

      // Smooth noise, about -1 to 1.
      float Noise(float x, float y, uint32_t seed)
      {
         const float flX = std::floor(x), flY = std::floor(y);
         const int ix = (int)flX, iy = (int)flY;
         const float fx = x - flX, fy = y - flY;
         const float u = fx * fx * fx * (fx * (fx * 6 - 15) + 10), v = fy * fy * fy * (fy * (fy * 6 - 15) + 10);
         const float a = Corner(ix, iy, fx, fy, seed), b = Corner(ix + 1, iy, fx - 1, fy, seed);
         const float c = Corner(ix, iy + 1, fx, fy - 1, seed), d = Corner(ix + 1, iy + 1, fx - 1, fy - 1, seed);
         return 1.5f * (a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v);
      }

      template <class F>
      void Rows(int n, const F& f)
      {
         SimThreads::ParallelFor((size_t)n, kRows, [&](size_t a, size_t b) { for (size_t y = a; y < b; y++) f((int)y); });
      }

      // The octaves [from, to) of the raw land, added to `h`. Heights are in
      // units of the map's height here; the first octave has `scale` waves
      // across the map.
      void AddNoise(const Settings& s, int n, int from, int to, std::vector<float>& h)
      {
         const float step = 1.0f / (float)(n - 1);
         const uint32_t seed = (uint32_t)s.seed * 7919u;
         Rows(n, [&](int y) {
            for (int x = 0; x < n; x++)
            {
               const float u = x * step * s.scale, v = y * step * s.scale;
               const float wx = u + s.warp * Noise(u + 5.2f, v + 1.3f, seed + 101u);
               const float wy = v + s.warp * Noise(u + 9.7f, v + 8.1f, seed + 102u);
               float amp = std::pow(s.rough, (float)from), freq = std::ldexp(1.0f, from), sum = 0.0f;
               for (int o = from; o < to; o++, amp *= s.rough, freq *= 2.0f)
               {
                  float k = Noise(wx * freq, wy * freq, seed + (uint32_t)o);
                  if (o < 2 && s.shape != kHills)
                     k = 1.0f - 2.0f * std::fabs(k);   // sharp crests for the big forms only
                  sum += amp * k;
               }
               h[(size_t)y * n + x] += sum;
            }
         });
      }

      // To a finer grid, each point read a little off its place: a river that
      // ran straight along the coarse grid comes out winding.
      void Resize(const std::vector<float>& in, int from, int to, uint32_t seed, std::vector<float>& out)
      {
         out.resize((size_t)to * to);
         const float r = (float)(from - 1) / (float)(to - 1);
         Rows(to, [&](int y) {
            for (int x = 0; x < to; x++)
            {
               constexpr float kWind = 0.9f, kBend = 0.31f;
               const float px = x * r, py = y * r, last = (float)(from - 1);
               const float fx = std::clamp(px + kWind * Noise(px * kBend, py * kBend, seed), 0.0f, last);
               const float fy = std::clamp(py + kWind * Noise(px * kBend + 31.7f, py * kBend, seed), 0.0f, last);
               const int iy = std::min((int)fy, from - 2);
               const float ty = fy - iy;
               const int ix = std::min((int)fx, from - 2);
               const float tx = fx - ix;
               const float* a = &in[(size_t)iy * from + ix];
               const float* b = a + from;
               out[(size_t)y * to + x] = (a[0] + (a[1] - a[0]) * tx) * (1 - ty) + (b[0] + (b[1] - b[0]) * tx) * ty;
            }
         });
      }

      // Which bit is the lowest or highest set; x is never 0.
#ifdef _MSC_VER
      int LowBit(uint64_t x) { unsigned long k; _BitScanForward64(&k, x); return (int)k; }
      int HighBit(uint64_t x) { unsigned long k; _BitScanReverse64(&k, x); return (int)k; }
#else
      int LowBit(uint64_t x) { return __builtin_ctzll(x); }
      int HighBit(uint64_t x) { return 63 - __builtin_clzll(x); }
#endif

      // The frontier of the flood: lowest first, ties by point index. The levels
      // taken from it only climb, so a radix heap gives the same order as a
      // binary heap with far less moving about.
      class Climb
      {
      public:
         static uint64_t Key(float h, int i)
         {
            uint32_t b;
            const float v = h + 0.0f;   // -0 sorts as 0
            std::memcpy(&b, &v, sizeof(b));
            b ^= (b >> 31) ? 0xffffffffu : 0x80000000u;
            return (uint64_t)b << 32 | (uint32_t)i;
         }
         void Clear()
         {
            for (auto& b : mBucket)
               b.clear();
            mUsed = 0;
            mLast = 0;
         }
         bool Empty() const { return mUsed == 0; }
         // Always above the last key taken: keys are unique and levels climb.
         void Push(uint64_t key)
         {
            const int k = HighBit(key ^ mLast);
            if (!(mUsed >> k & 1))
               mUsed |= 1ull << k, mLow[k] = key;
            else
               mLow[k] = std::min(mLow[k], key);
            mBucket[k].push_back(key);
         }
         // The lowest key, left where it is: a later push may still go under it.
         uint64_t Top() const { return mLow[LowBit(mUsed)]; }
         void Pop()
         {
            const int k = LowBit(mUsed);
            mUsed &= ~(1ull << k);
            mLast = mLow[k];
            mMove.swap(mBucket[k]);
            for (uint64_t key : mMove)
               if (key != mLast)
                  Push(key);
            mMove.clear();
         }

      private:
         std::vector<uint64_t> mBucket[64], mMove;
         uint64_t mLow[64] = {};
         uint64_t mUsed = 0, mLast = 0;
      };

      // One map at one size, and the way water leaves every point of it.
      struct Water
      {
         int n;
         float cell;
         std::vector<int> order, to;     // lowest first; the next point downstream, itself at the edge
         std::vector<float> area;        // cells drained
         std::vector<unsigned char> seen;
         Climb open;

         Water(int side, float size) : n(side), cell(size / (float)(side - 1)), to((size_t)side * side), area((size_t)side * side) {}

         bool Edge(int i) const { const int x = i % n, y = i / n; return x == 0 || y == 0 || x == n - 1 || y == n - 1; }

         // Fills every hollow to its brim, a hair higher with each step from
         // the outlet, and leaves the points in climbing order.
         void Fill(std::vector<float>& h, float hair)
         {
            std::vector<int> pool;        // points inside a hollow need no sorting
            size_t head = 0;
            seen.assign(h.size(), 0);
            order.clear();
            order.reserve(h.size());
            open.Clear();
            for (int i = 0; i < n; i++)
               for (int e : { i, (n - 1) * n + i, i * n, i * n + n - 1 })
                  if (!seen[e])
                     seen[e] = 1, open.Push(Climb::Key(h[e], e));
            while (head < pool.size() || !open.Empty())
            {
               int i;
               if (head < pool.size() && (open.Empty() || h[pool[head]] <= h[(uint32_t)open.Top()]))
                  i = pool[head++];
               else
                  i = (int)(uint32_t)open.Top(), open.Pop();
               if (head == pool.size())
                  pool.clear(), head = 0;
               order.push_back(i);
               // Every edge point starts as seen, so an edge point's missing
               // neighbours are the only ones that need a bounds test.
               auto visit = [&](int j) {
                  if (seen[j])
                     return;
                  seen[j] = 1;
                  const float brim = h[i] + hair;
                  if (h[j] <= brim)
                     h[j] = brim, pool.push_back(j);
                  else
                     open.Push(Climb::Key(h[j], j));
               };
               const int x = i % n, y = i / n;
               if (x > 0 && y > 0 && x < n - 1 && y < n - 1)
               {
                  for (int k = 0; k < 8; k++)
                     visit(i + kDy[k] * n + kDx[k]);
               }
               else
                  for (int k = 0; k < 8; k++)
                  {
                     const int nx = x + kDx[k], ny = y + kDy[k];
                     if (nx >= 0 && ny >= 0 && nx < n && ny < n)
                        visit(ny * n + nx);
                  }
            }
         }

         // The steepest way down, with a little chance in it so rivers do not
         // all run along the grid's eight directions.
         void Route(const std::vector<float>& h, uint32_t chance)
         {
            Rows(n, [&](int y) {
               for (int x = 0; x < n; x++)
               {
                  const int i = y * n + x;
                  to[i] = i;
                  if (x == 0 || y == 0 || x == n - 1 || y == n - 1)
                     continue;
                  float best = 0.0f;
                  const uint32_t r = Hash(x, y, chance);
                  for (int k = 0; k < 8; k++)
                  {
                     const int j = i + kDy[k] * n + kDx[k];
                     const float luck = 0.75f + 0.25f * (float)((r >> (k * 4)) & 15u) / 15.0f;
                     const float d = (h[i] - h[j]) * luck / (k < 4 ? 1.0f : kDiagonal);
                     if (d > best)
                        best = d, to[i] = j;
                  }
               }
            });
         }

         void Drain()
         {
            std::fill(area.begin(), area.end(), 1.0f);
            for (size_t k = order.size(); k-- > 0;)
               if (to[order[k]] != order[k])
                  area[to[order[k]]] += area[order[k]];
         }

         float Reach(int i) const { const int d = std::abs(i - to[i]); return cell * (d == 1 || d == n ? 1.0f : kDiagonal); }
      };

      // One round: the land rises, rivers cut it, steep ground slides, and
      // part of what was cut settles where the water slows down.
      void Erode(const Settings& s, Water& w, const std::vector<float>& rise, std::vector<float>& h, std::vector<float>& soil,
                 std::vector<float>& load, const std::vector<float>& hard, float hair, uint32_t chance)
      {
         const int n = w.n;
         // The limit differs from place to place, as rock does, so no slope is a flat plane.
         const float steep = std::tan(s.steepest * kTau / 360.0f);
         const float cut = 0.12f * s.erosion * s.erosion;
         // Rain and frost round off what the rivers leave sharp.
         load = h;
         Rows(n, [&](int y) {
            if (y == 0 || y == n - 1)
               return;
            for (int i = y * n + 1; i < (y + 1) * n - 1; i++)
               h[i] += rise[i] + kCreep * (load[i - 1] + load[i + 1] + load[i - n] + load[i + n] - 4.0f * load[i]);
         });
         w.Fill(h, hair);
         w.Route(h, chance);
         w.Drain();
         load.assign(h.size(), 0.0f);
         for (int i : w.order)
         {
            const int j = w.to[i];
            if (j == i)
               continue;
            const float reach = w.Reach(i);
            // Water grows with the land it drains; the power 0.45 is what rivers show.
            const float f = cut * std::pow(w.area[i] / ((float)n * n), 0.45f) * s.size / reach;
            const float was = h[i];
            h[i] = std::max(std::min((was + f * h[j]) / (1.0f + f), h[j] + steep * hard[i] * reach), h[j] + hair);
            load[i] = std::max(0.0f, was - h[i]);
         }
         if (s.settle <= 0.0f)
            return;
         for (size_t k = w.order.size(); k-- > 0;)
         {
            const int i = w.order[k], j = w.to[i];
            if (j == i)
               continue;
            const float slow = std::max(0.0f, 1.0f - (h[i] - h[j]) / (w.Reach(i) * 0.25f));
            // Never above a neighbour that drains in here, so no dam forms.
            float room = 0.0f;
            bool fed = false;
            for (int d = 0; d < 8; d++)
            {
               const int up = i + kDy[d] * n + kDx[d];
               if (w.to[up] == i)
                  room = fed ? std::min(room, h[up] - h[i]) : h[up] - h[i], fed = true;
            }
            const float drop = std::min(load[i] * s.settle * slow * slow, std::max(0.0f, room) * 0.5f);
            h[i] += drop;
            soil[i] = soil[i] * 0.9f + drop;
            load[j] += load[i] - drop;
         }
      }

      // Fine grooves that run straight downhill: waves whose crests follow the
      // slope, one patch at a time, blended where patches meet.
      void Gullies(const Settings& s, int n, std::vector<float>& h)
      {
         const float cell = s.size / (float)(n - 1);
         std::vector<float> was;
         const uint32_t seed = (uint32_t)s.seed * 104729u;
         float patch = s.size / (s.scale * 14.0f), amp = s.gullies * 0.09f;
         for (int octave = 0; octave < 3 && patch > cell * 4.0f; octave++, patch *= 0.5f, amp *= 0.5f)
         {
            was = h;
            const int r = std::max(1, (int)(patch * 0.35f / cell));
            Rows(n, [&](int y) {
               const int y0 = std::max(0, y - r), y1 = std::min(n - 1, y + r);
               for (int x = 0; x < n; x++)
               {
                  const int x0 = std::max(0, x - r), x1 = std::min(n - 1, x + r);
                  const float gx = (was[(size_t)y * n + x1] - was[(size_t)y * n + x0]) / ((x1 - x0) * cell);
                  const float gy = (was[(size_t)y1 * n + x] - was[(size_t)y0 * n + x]) / ((y1 - y0) * cell);
                  const float g = std::sqrt(gx * gx + gy * gy);
                  if (g < 1e-4f)
                     continue;
                  const float ax = -gy / g, ay = gx / g;   // across the slope
                  const float px = x * cell / patch, py = y * cell / patch;
                  const int cx = (int)std::floor(px), cy = (int)std::floor(py);
                  float sum = 0.0f, weight = 1e-6f;
                  for (int oy = -1; oy <= 1; oy++)
                     for (int ox = -1; ox <= 1; ox++)
                     {
                        const uint32_t k = Hash(cx + ox, cy + oy, seed + (uint32_t)octave);
                        const float dx = px - (cx + ox + Unit(k)), dy = py - (cy + oy + Unit(k * 0x9e3779b1u));
                        const float near = 1.0f - (dx * dx + dy * dy) / 2.25f;
                        if (near <= 0.0f)
                           continue;
                        const float a = near * near * near;
                        sum += a * std::cos(kTau * (dx * ax + dy * ay) * 1.6f);
                        weight += a;
                     }
                  h[(size_t)y * n + x] += amp * patch * 4.0f * (g / (g + 0.35f)) * (sum / weight - 0.5f);
               }
            });
         }
      }
   }

   bool Settings::operator==(const Settings& o) const
   {
      return shape == o.shape && seed == o.seed && detail == o.detail && size == o.size && height == o.height && scale == o.scale &&
             rough == o.rough && warp == o.warp && erosion == o.erosion && steepest == o.steepest && settle == o.settle && gullies == o.gullies;
   }

   void Build(const Settings& in, Land& out)
   {
      Settings s = in;
      s.detail = std::clamp(s.detail, kCoarsest, 4096);
      s.size = std::max(s.size, 1e-3f);
      s.height = std::max(s.height, 1e-4f);
      s.scale = std::max(s.scale, 0.1f);
      std::vector<int> sizes = { s.detail };
      while (sizes.back() / 2 >= kCoarsest)
         sizes.push_back(sizes.back() / 2);
      std::reverse(sizes.begin(), sizes.end());
      const float hair = s.height * 2e-6f;

      std::vector<float> h, raw, soil, rise, load, hard, tmp;
      int octaves = 0;
      for (size_t level = 0; level < sizes.size(); level++)
      {
         const int n = sizes[level];
         // As many bands of noise as this size can show: four points a wave.
         const int fits = std::max(1, (int)std::floor(std::log2((float)n / (4.0f * s.scale))) + 1);
         const size_t count = (size_t)n * n;
         if (level == 0)
         {
            raw.assign(count, 0.0f);
            soil.assign(count, 0.0f);
            AddNoise(s, n, 0, fits, raw);
            octaves = fits;
         }
         else
         {
            const int was = sizes[level - 1];
            const uint32_t bend = (uint32_t)(s.seed * 17 + (int)level);
            Resize(raw, was, n, bend, tmp); raw.swap(tmp);
            Resize(h, was, n, bend, tmp); h.swap(tmp);
            Resize(soil, was, n, bend, tmp); soil.swap(tmp);
         }
         // The raw land as heights: 0 at its lowest, `height` at its highest.
         if (level == 0)
         {
            const auto ends = std::minmax_element(raw.begin(), raw.end());
            const float low = *ends.first, span = std::max(1e-6f, *ends.second - low);
            Rows(n, [&](int y) {
               for (int x = 0; x < n; x++)
               {
                  float v = (raw[(size_t)y * n + x] - low) / span;
                  if (s.shape == kIsland)
                  {
                     const float u = 2.0f * x / (n - 1) - 1.0f, w = 2.0f * y / (n - 1) - 1.0f;
                     const float edge = std::max(0.0f, 1.0f - std::pow(u * u + w * w, 1.2f));
                     v = std::max(0.0f, v * edge + 0.25f * edge - 0.1f);
                  }
                  raw[(size_t)y * n + x] = v * s.height;
               }
            });
            h = raw;
         }
         else if (fits > octaves)
         {
            std::vector<float> band(count, 0.0f);
            AddNoise(s, n, octaves, fits, band);
            octaves = fits;
            Rows(n, [&](int y) {
               for (size_t i = (size_t)y * n; i < (size_t)(y + 1) * n; i++)
               {
                  // Rougher where the land is high, calm on the plains.
                  const float add = band[i] * raw[i] * 0.35f;
                  raw[i] += add;
                  h[i] += add;
               }
            });
         }
         if (s.erosion > 0.0f)
         {
            // Many rounds while a round is cheap, a few once the map is big.
            const int rounds = std::clamp(4096 / n, 3, 48);
            rise = raw;
            const float share = 0.35f * s.erosion / (float)std::clamp(4096 / n, 3, 48);
            for (float& v : rise)
               v *= share;
            hard.resize(count);
            const float grain = 9.0f * s.scale / (float)(n - 1);
            Rows(n, [&](int y) {
               for (int x = 0; x < n; x++)
                  hard[(size_t)y * n + x] = std::max(0.3f, 0.85f + 0.45f * Noise(x * grain, y * grain, (uint32_t)s.seed + 77u) + 0.25f * Noise(x * grain * 3, y * grain * 3, (uint32_t)s.seed + 78u));
            });
            Water w(n, s.size);
            for (int r = 0; r < rounds; r++)
               Erode(s, w, rise, h, soil, load, hard, hair, (uint32_t)(s.seed * 31 + (int)level * 1000 + r));
         }
      }

      const int n = s.detail;
      if (s.gullies > 0.0f)
         Gullies(s, n, h);
      const auto ends = std::minmax_element(h.begin(), h.end());
      const float low = *ends.first, grow = s.height / std::max(1e-6f, *ends.second - low);
      for (float& v : h)
         v = (v - low) * grow;
      Water w(n, s.size);
      tmp = h;
      w.Fill(h, hair);
      w.Route(h, (uint32_t)s.seed);
      w.Drain();

      out.n = n;
      out.size = s.size;
      out.slope.resize(h.size());
      out.flow.resize(h.size());
      out.soil.resize(h.size());
      const float most = std::log((float)h.size()), deep = s.height * 0.004f;
      Rows(n, [&](int y) {
         for (int x = 0; x < n; x++)
         {
            const size_t i = (size_t)y * n + x;
            const int x0 = std::max(0, x - 1), x1 = std::min(n - 1, x + 1), y0 = std::max(0, y - 1), y1 = std::min(n - 1, y + 1);
            const float gx = (h[(size_t)y * n + x1] - h[(size_t)y * n + x0]) / ((x1 - x0) * w.cell);
            const float gy = (h[(size_t)y1 * n + x] - h[(size_t)y0 * n + x]) / ((y1 - y0) * w.cell);
            out.slope[i] = std::atan(std::sqrt(gx * gx + gy * gy)) * 4.0f / kTau;
            out.flow[i] = std::log(w.area[i]) / most;
            const float sat = soil[i] * grow + (h[i] - tmp[i]);
            out.soil[i] = sat / (sat + deep);
         }
      });
      out.height = std::move(h);
   }

   size_t Pits(const Land& land)
   {
      const int n = land.n;
      size_t pits = 0;
      for (int y = 1; y < n - 1; y++)
         for (int x = 1; x < n - 1; x++)
         {
            const size_t i = (size_t)y * n + x;
            bool way = false;
            for (int k = 0; k < 8 && !way; k++)
               way = land.height[i + kDy[k] * n + kDx[k]] < land.height[i];
            pits += !way;
         }
      return pits;
   }

   size_t Forks(const Land& land, float share)
   {
      const int n = land.n;
      const float line = std::log(std::max(1.0f, share * n * n)) / std::log((float)n * n);
      // A point is fed by the streams beside it whose steepest way down is here.
      auto way = [&](size_t i) {
         size_t best = i;
         float d = 0.0f;
         for (int k = 0; k < 8; k++)
         {
            const size_t j = i + kDy[k] * n + kDx[k];
            const float drop = (land.height[i] - land.height[j]) / (k < 4 ? 1.0f : kDiagonal);
            if (drop > d)
               d = drop, best = j;
         }
         return best;
      };
      size_t forks = 0;
      for (int y = 2; y < n - 2; y++)
         for (int x = 2; x < n - 2; x++)
         {
            const size_t i = (size_t)y * n + x;
            int fed = 0;
            for (int k = 0; k < 8; k++)
            {
               const size_t j = i + kDy[k] * n + kDx[k];
               fed += land.flow[j] >= line && way(j) == i;
            }
            forks += fed > 1;
         }
      return forks;
   }

   void ToMesh(const Land& land, int step, Mesh& out)
   {
      out = Mesh();
      if (land.n < 2)
         return;
      step = std::clamp(step, 1, land.n - 1);
      const int m = (land.n - 1) / step + 1;
      const float cell = land.size / (float)(land.n - 1), half = (float)((m - 1) * step) * cell * 0.5f;
      out.vertices.resize((size_t)m * m);
      out.indices.resize((size_t)(m - 1) * (m - 1) * 6);
      Rows(m, [&](int y) {
         for (int x = 0; x < m; x++)
         {
            const int gx = x * step, gy = y * step, n = land.n;
            const int x0 = std::max(0, gx - step), x1 = std::min(n - 1, gx + step), y0 = std::max(0, gy - step), y1 = std::min(n - 1, gy + step);
            const float sx = (land.height[(size_t)gy * n + x1] - land.height[(size_t)gy * n + x0]) / ((x1 - x0) * cell);
            const float sy = (land.height[(size_t)y1 * n + gx] - land.height[(size_t)y0 * n + gx]) / ((y1 - y0) * cell);
            const float len = 1.0f / std::sqrt(sx * sx + sy * sy + 1.0f);
            Vertex& v = out.vertices[(size_t)y * m + x];
            v.px = gx * cell - half; v.py = land.height[(size_t)gy * n + gx]; v.pz = gy * cell - half;
            v.nx = -sx * len; v.ny = len; v.nz = -sy * len;
            v.u = (float)x / (m - 1); v.v = (float)y / (m - 1);
            if (x + 1 < m && y + 1 < m)
            {
               unsigned int* t = &out.indices[((size_t)y * (m - 1) + x) * 6];
               const unsigned int a = (unsigned int)(y * m + x), b = a + 1, c = a + m, d = c + 1;
               t[0] = a; t[1] = c; t[2] = b;
               t[3] = b; t[4] = c; t[5] = d;
            }
         }
      });
   }
}
