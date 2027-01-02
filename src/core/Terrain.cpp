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
      // ran straight along the coarse grid comes out winding. Fused 3-map variant
      // computes the warped noise coordinates ONCE per pixel instead of 3x.
      void Resize3(const std::vector<float>& in0, const std::vector<float>& in1, const std::vector<float>& in2,
                   int from, int to, uint32_t seed,
                   std::vector<float>& out0, std::vector<float>& out1, std::vector<float>& out2)
      {
         const size_t sz = (size_t)to * to;
         out0.resize(sz);
         out1.resize(sz);
         out2.resize(sz);
         const float r = (float)(from - 1) / (float)(to - 1);
         const float last = (float)(from - 1);
         const int maxIdx = from - 2;
         const float* __restrict s0 = in0.data();
         const float* __restrict s1 = in1.data();
         const float* __restrict s2 = in2.data();
         float* __restrict d0 = out0.data();
         float* __restrict d1 = out1.data();
         float* __restrict d2 = out2.data();
         Rows(to, [&](int y) {
            const float py = y * r;
            const float pyBend = py * 0.31f;
            const size_t rowOff = (size_t)y * to;
            for (int x = 0; x < to; x++)
            {
               constexpr float kWind = 0.9f, kBend = 0.31f;
               const float px = x * r;
               const float fx = std::clamp(px + kWind * Noise(px * kBend, pyBend, seed), 0.0f, last);
               const float fy = std::clamp(py + kWind * Noise(px * kBend + 31.7f, pyBend, seed), 0.0f, last);
               const int iy = std::min((int)fy, maxIdx);
               const float ty = fy - iy;
               const float oty = 1.0f - ty;
               const int ix = std::min((int)fx, maxIdx);
               const float tx = fx - ix;
               const size_t base = (size_t)iy * from + ix;
               const size_t baseB = base + from;
               const size_t outIdx = rowOff + x;
               d0[outIdx] = (s0[base] + (s0[base + 1] - s0[base]) * tx) * oty + (s0[baseB] + (s0[baseB + 1] - s0[baseB]) * tx) * ty;
               d1[outIdx] = (s1[base] + (s1[base + 1] - s1[base]) * tx) * oty + (s1[baseB] + (s1[baseB + 1] - s1[baseB]) * tx) * ty;
               d2[outIdx] = (s2[base] + (s2[base + 1] - s2[base]) * tx) * oty + (s2[baseB] + (s2[baseB + 1] - s2[baseB]) * tx) * ty;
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
      // taken from it only climb, so a compact 64-bucket radix heap gives the
      // same order as a binary heap while staying L1-resident.
      class Climb
      {
      public:
         static inline uint64_t Key(float h, int i)
         {
            uint32_t b;
            const float v = h + 0.0f;   // -0 sorts as 0
            std::memcpy(&b, &v, sizeof(b));
            b ^= (b >> 31) ? 0xffffffffu : 0x80000000u;
            return (uint64_t)b << 32 | (uint32_t)i;
         }
         void Clear()
         {
            uint64_t u = mUsed;
            while (u)
            {
               const int k = LowBit(u);
               u &= u - 1;
               mBucket[k].clear();
            }
            mUsed = 0;
            mLast = 0;
         }
         inline bool Empty() const { return mUsed == 0; }
         // Always above the last key taken: keys are unique and levels climb.
         inline void Push(uint64_t key)
         {
            const int k = HighBit(key ^ mLast);
            const uint64_t bit = 1ull << k;
            if (!(mUsed & bit))
               mUsed |= bit, mLow[k] = key;
            else if (key < mLow[k])
               mLow[k] = key;
            mBucket[k].push_back(key);
         }
         // The lowest key, left where it is: a later push may still go under it.
         inline uint64_t Top() const { return mLow[LowBit(mUsed)]; }
         inline uint64_t Pop()
         {
            const int k = LowBit(mUsed);
            mUsed &= ~(1ull << k);
            const uint64_t best = mLow[k];
            mLast = best;
            auto& bk = mBucket[k];
            if (bk.size() == 1)
            {
               bk.clear();
               return best;
            }
            mMove.swap(bk);
            const uint64_t* __restrict ptr = mMove.data();
            const size_t sz = mMove.size();
            for (size_t idx = 0; idx < sz; ++idx)
            {
               const uint64_t key = ptr[idx];
               if (key != best)
                  Push(key);
            }
            mMove.clear();
            return best;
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
         std::vector<int> order, to, pool; // lowest first; the next point downstream, itself at the edge
         std::vector<float> area;          // cells drained
         std::vector<unsigned char> seen;
         Climb open;

         Water(int side, float size)
            : n(side), cell(size / (float)(side - 1)), order((size_t)side * side), to((size_t)side * side),
              pool((size_t)side * side), area((size_t)side * side), seen((size_t)side * side)
         {
         }

         bool Edge(int i) const { const int x = i % n, y = i / n; return x == 0 || y == 0 || x == n - 1 || y == n - 1; }

         // Fills every hollow to its brim, a hair higher with each step from
         // the outlet, and leaves the points in climbing order.
         void Fill(std::vector<float>& h, float hair)
         {
            const size_t total = h.size();
            size_t head = 0, tail = 0, ordCount = 0;
            std::memset(seen.data(), 0, total);
            open.Clear();

            float* __restrict hp = h.data();
            unsigned char* __restrict sp = seen.data();
            int* __restrict ordOut = order.data();
            int* __restrict poolPtr = pool.data();
            const int off[8] = { 1, -1, n, -n, n + 1, -n + 1, n - 1, -n - 1 };
            const bool isPow2 = (n & (n - 1)) == 0;
            const int mask = n - 1;
            const int shift = isPow2 ? LowBit((uint64_t)n) : 0;

            for (int i = 0; i < n; i++)
               for (int e : { i, (n - 1) * n + i, i * n, i * n + n - 1 })
                  if (!sp[e])
                     sp[e] = 1, open.Push(Climb::Key(hp[e], e));

            while (head < tail || !open.Empty())
            {
               int i;
               if (head < tail)
               {
                  if (open.Empty() || hp[poolPtr[head]] <= hp[(uint32_t)open.Top()])
                     i = poolPtr[head++];
                  else
                     i = (int)(uint32_t)open.Pop();
                  if (head == tail)
                     head = tail = 0;
               }
               else
               {
                  i = (int)(uint32_t)open.Pop();
               }

               ordOut[ordCount++] = i;
               const float brim = hp[i] + hair;
               const int x = isPow2 ? (i & mask) : (i % n);
               const int y = isPow2 ? (i >> shift) : (i / n);
               if (x > 0 && y > 0 && x < n - 1 && y < n - 1)
               {
                  for (int k = 0; k < 8; k++)
                  {
                     const int j = i + off[k];
                     if (!sp[j])
                     {
                        sp[j] = 1;
                        if (hp[j] <= brim)
                           hp[j] = brim, poolPtr[tail++] = j;
                        else
                           open.Push(Climb::Key(hp[j], j));
                     }
                  }
               }
               else
               {
                  for (int k = 0; k < 8; k++)
                  {
                     const int nx = x + kDx[k], ny = y + kDy[k];
                     if (nx >= 0 && ny >= 0 && nx < n && ny < n)
                     {
                        const int j = ny * n + nx;
                        if (!sp[j])
                        {
                           sp[j] = 1;
                           if (hp[j] <= brim)
                              hp[j] = brim, poolPtr[tail++] = j;
                           else
                              open.Push(Climb::Key(hp[j], j));
                        }
                     }
                  }
               }
            }
         }

         // The steepest way down, with a little chance in it so rivers do not
         // all run along the grid's eight directions.
         void Route(const std::vector<float>& h, uint32_t chance)
         {
            const float* __restrict hp = h.data();
            int* __restrict top = to.data();
            const int off[8] = { 1, -1, n, -n, n + 1, -n + 1, n - 1, -n - 1 };

            Rows(n, [&](int y) {
               const int rowBase = y * n;
               if (y == 0 || y == n - 1)
               {
                  for (int x = 0; x < n; x++) top[rowBase + x] = rowBase + x;
                  return;
               }
               top[rowBase] = rowBase;
               top[rowBase + n - 1] = rowBase + n - 1;
               for (int x = 1; x < n - 1; x++)
               {
                  const int i = rowBase + x;
                  const float hi = hp[i];
                  int bestJ = i;
                  float best = 0.0f;
                  uint32_t r = Hash(x, y, chance);
                  for (int k = 0; k < 8; k++, r >>= 4)
                  {
                     const int j = i + off[k];
                     const float luck = 0.75f + 0.25f * (float)(r & 15u) / 15.0f;
                     const float d = (hi - hp[j]) * luck / (k < 4 ? 1.0f : kDiagonal);
                     if (d > best)
                        best = d, bestJ = j;
                  }
                  top[i] = bestJ;
               }
            });
         }

         void Drain()
         {
            float* __restrict ap = area.data();
            const int* __restrict top = to.data();
            const int* __restrict ord = order.data();
            std::fill(ap, ap + area.size(), 1.0f);
            for (size_t k = order.size(); k-- > 0;)
            {
               const int i = ord[k];
               const int j = top[i];
               if (j != i)
                  ap[j] += ap[i];
            }
         }

         float Reach(int i) const { const int d = std::abs(i - to[i]); return cell * (d == 1 || d == n ? 1.0f : kDiagonal); }
      };

      // One round: the land rises, rivers cut it, steep ground slides, and
      // part of what was cut settles where the water slows down.
      void Erode(const Settings& s, Water& w, const std::vector<float>& rise, std::vector<float>& h, std::vector<float>& soil,
                 std::vector<float>& load, std::vector<float>& minUpH, const std::vector<float>& hard,
                 const float* areaPowLut, int areaLutSize, float hair, uint32_t chance)
      {
         const int n = w.n;
         // The limit differs from place to place, as rock does, so no slope is a flat plane.
         const float steep = std::tan(s.steepest * kTau / 360.0f);
         const float cut = 0.12f * s.erosion * s.erosion;
         const float cellOrth = w.cell;
         const float cellDiag = w.cell * kDiagonal;

         // Rain and frost round off what the rivers leave sharp.
         load = h;
         {
            float* __restrict hp = h.data();
            const float* __restrict lp = load.data();
            const float* __restrict rp = rise.data();
            Rows(n, [&](int y) {
               if (y == 0 || y == n - 1)
                  return;
               for (int i = y * n + 1; i < (y + 1) * n - 1; i++)
                  hp[i] += rp[i] + kCreep * (lp[i - 1] + lp[i + 1] + lp[i - n] + lp[i + n] - 4.0f * lp[i]);
            });
         }
         w.Fill(h, hair);
         w.Route(h, chance);
         w.Drain();
         load.resize(h.size());
         std::memset(load.data(), 0, h.size() * sizeof(float));

         float* __restrict hp = h.data();
         float* __restrict lp = load.data();
         float* __restrict sp = soil.data();
         const float* __restrict ap = w.area.data();
         const float* __restrict hardp = hard.data();
         const int* __restrict top = w.to.data();
         const int* __restrict ord = w.order.data();
         const size_t ordSize = w.order.size();

         for (size_t k = 0; k < ordSize; ++k)
         {
            const int i = ord[k];
            const int j = top[i];
            if (j == i)
               continue;
            const int d = std::abs(i - j);
            const bool isOrth = (d == 1 || d == n);
            const float reach = isOrth ? cellOrth : cellDiag;
            const float a = ap[i];
            const int ai = (int)a;
            const float p = (ai < areaLutSize) ? areaPowLut[ai] : std::pow(a / ((float)n * n), 0.45f);
            const float f = cut * p * s.size / reach;
            const float was = hp[i];
            const float hj = hp[j];
            const float nh = std::max(std::min((was + f * hj) / (1.0f + f), hj + steep * hardp[i] * reach), hj + hair);
            hp[i] = nh;
            lp[i] = std::max(0.0f, was - nh);
         }
         if (s.settle <= 0.0f)
            return;

         // Because reverse `order` visits every upstream cell `up` (to[up] == i)
         // strictly before `i`, pushing `hp[i]` into `minUpH[j]` replaces the
         // 8-neighbour random-access scan with a single edge push (100% identical).
         constexpr float kNoUp = 1e30f;
         minUpH.assign(h.size(), kNoUp);
         float* __restrict upMin = minUpH.data();
         const float settleAmt = s.settle;
         for (size_t k = ordSize; k-- > 0;)
         {
            const int i = ord[k], j = top[i];
            if (j == i)
               continue;
            const float hi = hp[i];
            const int d = std::abs(i - j);
            const float reach = (d == 1 || d == n) ? cellOrth : cellDiag;
            const float slow = std::max(0.0f, 1.0f - (hi - hp[j]) / (reach * 0.25f));
            const float uMin = upMin[i];
            const float room = (uMin < kNoUp) ? (uMin - hi) : 0.0f;
            const float li = lp[i];
            const float drop = std::min(li * settleAmt * slow * slow, std::max(0.0f, room) * 0.5f);
            const float newH = hi + drop;
            hp[i] = newH;
            sp[i] = sp[i] * 0.9f + drop;
            lp[j] += li - drop;
            if (newH < upMin[j])
               upMin[j] = newH;
         }
      }

      // Fine grooves that run straight downhill: waves whose crests follow the
      // slope, one patch at a time, blended where patches meet.
      void Gullies(const Settings& s, int n, std::vector<float>& h)
      {
         const float cell = s.size / (float)(n - 1);
         std::vector<float> was;
         std::vector<float> jitX, jitY;
         const uint32_t seed = (uint32_t)s.seed * 104729u;
         float patch = s.size / (s.scale * 14.0f), amp = s.gullies * 0.09f;
         for (int octave = 0; octave < 3 && patch > cell * 4.0f; octave++, patch *= 0.5f, amp *= 0.5f)
         {
            was = h;
            const int r = std::max(1, (int)(patch * 0.35f / cell));
            const int maxC = (int)std::floor((n - 1) * cell / patch) + 1;
            const int gridW = maxC + 3; // covers cx + ox in [-1 .. maxC + 1]
            jitX.resize((size_t)gridW * gridW);
            jitY.resize((size_t)gridW * gridW);
            const uint32_t octSeed = seed + (uint32_t)octave;
            for (int gy = -1; gy <= maxC + 1; ++gy)
            {
               const size_t rowOff = (size_t)(gy + 1) * gridW;
               for (int gx = -1; gx <= maxC + 1; ++gx)
               {
                  const uint32_t k = Hash(gx, gy, octSeed);
                  jitX[rowOff + (gx + 1)] = (float)gx + Unit(k);
                  jitY[rowOff + (gx + 1)] = (float)gy + Unit(k * 0x9e3779b1u);
               }
            }

            const float* __restrict wp = was.data();
            float* __restrict hp = h.data();
            const float* __restrict jx = jitX.data();
            const float* __restrict jy = jitY.data();
            const float scaleOut = amp * patch * 4.0f;

            Rows(n, [&](int y) {
               const int y0 = std::max(0, y - r), y1 = std::min(n - 1, y + r);
               const float py = y * cell / patch;
               const int cy = (int)std::floor(py);
               const size_t rowY = (size_t)y * n;
               const size_t rowY0 = (size_t)y0 * n;
               const size_t rowY1 = (size_t)y1 * n;
               const size_t jRow0 = (size_t)(cy + 0) * gridW;
               const size_t jRow1 = (size_t)(cy + 1) * gridW;
               const size_t jRow2 = (size_t)(cy + 2) * gridW;

               for (int x = 0; x < n; x++)
               {
                  const int x0 = std::max(0, x - r), x1 = std::min(n - 1, x + r);
                  const float gx = (wp[rowY + x1] - wp[rowY + x0]) / ((x1 - x0) * cell);
                  const float gy = (wp[rowY1 + x] - wp[rowY0 + x]) / ((y1 - y0) * cell);
                  const float g = std::sqrt(gx * gx + gy * gy);
                  if (g < 1e-4f)
                     continue;
                  const float ax = -gy / g, ay = gx / g;
                  const float px = x * cell / patch;
                  const int cx = (int)std::floor(px);
                  float sum = 0.0f, weight = 1e-6f;
                  const size_t jRows[3] = { jRow0, jRow1, jRow2 };
                  for (int oy = 0; oy < 3; oy++)
                  {
                     const size_t jr = jRows[oy] + (size_t)cx;
                     for (int ox = 0; ox < 3; ox++)
                     {
                        const float dx = px - jx[jr + ox];
                        const float dy = py - jy[jr + ox];
                        const float near = 1.0f - (dx * dx + dy * dy) / 2.25f;
                        if (near <= 0.0f)
                           continue;
                        const float a = near * near * near;
                        sum += a * std::cos(kTau * (dx * ax + dy * ay) * 1.6f);
                        weight += a;
                     }
                  }
                  hp[rowY + x] += scaleOut * (g / (g + 0.35f)) * (sum / weight - 0.5f);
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

      std::vector<float> h, raw, soil, rise, load, hard, tmp, tmp2, tmp3;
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
            Resize3(raw, h, soil, was, n, bend, tmp, tmp2, tmp3);
            raw.swap(tmp);
            h.swap(tmp2);
            soil.swap(tmp3);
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
            constexpr int kAreaLutSize = 512;
            float areaPowLut[kAreaLutSize];
            areaPowLut[0] = 0.0f;
            for (int a = 1; a < kAreaLutSize; ++a)
               areaPowLut[a] = std::pow((float)a / ((float)n * n), 0.45f);
            for (int r = 0; r < rounds; r++)
               Erode(s, w, rise, h, soil, load, tmp, hard, areaPowLut, kAreaLutSize, hair, (uint32_t)(s.seed * 31 + (int)level * 1000 + r));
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
