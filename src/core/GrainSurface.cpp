#include "GrainSurface.h"

#include <algorithm>
#include <cmath>
#include <thread>

namespace Grain
{
// Two turns by angles with no common period; rows.
const float kRot[9] = { 0.36f, 0.48f, -0.80f, -0.80f, 0.60f, 0.0f, 0.48f, 0.64f, 0.60f };

namespace
{
struct Rng
{
   uint32_t s;
   explicit Rng(uint32_t seed) : s(seed * 747796405u + 2891336453u) {}
   uint32_t Next()
   {
      const uint32_t prev = s;
      s = prev * 747796405u + 2891336453u;
      const uint32_t w = ((prev >> ((prev >> 28u) + 4u)) ^ prev) * 277803737u;
      return (w >> 22u) ^ w;
   }
   float Unit() { return (float)(Next() >> 8u) * (1.0f / 16777216.0f); }
};

constexpr float kSupport = 2.12132034f * kNoiseKappa; // 3 l / sqrt(2), voxels

float Kernel(float r2)
{
   constexpr float cut = 0.011108997f; // exp(-4.5): the kernel reaches zero at the support
   return std::exp(-r2 / (kNoiseKappa * kNoiseKappa)) - cut;
}

int Wrap(int i) { return ((i % kNoiseSide) + kNoiseSide) % kNoiseSide; }

template <class F>
void Parallel(int count, F f)
{
   const int n = (int)std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
   std::vector<std::thread> pool;
   for (int t = 0; t < n; t++)
      pool.emplace_back([=]() {
         for (int i = t; i < count; i += n)
            f(i);
      });
   for (auto& th : pool)
      th.join();
}
} // namespace

void Noise::Build(uint32_t seed)
{
   const float side = (float)kNoiseSide / kNoiseKappa; // in grain lengths
   const int count = (int)(kImpulses * side * side * side);
   Rng rng(seed);
   impulses.resize((size_t)count);
   for (Impulse& im : impulses)
   {
      im.x = rng.Unit() * kNoiseSide;
      im.y = rng.Unit() * kNoiseSide;
      im.z = rng.Unit() * kNoiseSide;
      im.w = (rng.Next() & 1u) ? 1.0f : -1.0f;
   }
   data.assign((size_t)kNoiseSide * kNoiseSide * kNoiseSide, 0.0f);
   const int reach = (int)std::ceil(kSupport);
   const float s2 = kSupport * kSupport;
   // Splat, one thread per block of z slabs so no two write the same voxel.
   const int slabs = (int)std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
   Parallel(slabs, [&](int slab) {
      const int z0 = kNoiseSide * slab / slabs, z1 = kNoiseSide * (slab + 1) / slabs;
      for (const Impulse& im : impulses)
      {
         const int cx = (int)std::floor(im.x), cy = (int)std::floor(im.y), cz = (int)std::floor(im.z);
         for (int dz = -reach; dz <= reach + 1; dz++)
         {
            const int z = Wrap(cz + dz);
            if (z < z0 || z >= z1)
               continue;
            const float rz = (float)(cz + dz) - im.z;
            for (int dy = -reach; dy <= reach + 1; dy++)
            {
               const float ry = (float)(cy + dy) - im.y;
               const int y = Wrap(cy + dy);
               for (int dx = -reach; dx <= reach + 1; dx++)
               {
                  const float rx = (float)(cx + dx) - im.x;
                  const float r2 = rx * rx + ry * ry + rz * rz;
                  if (r2 < s2)
                     data[((size_t)z * kNoiseSide + y) * kNoiseSide + Wrap(cx + dx)] += im.w * Kernel(r2);
               }
            }
         }
      }
   });
   double sum = 0.0, sq = 0.0;
   for (float v : data)
   {
      sum += v;
      sq += (double)v * v;
   }
   const double mean = sum / (double)data.size();
   const double var = sq / (double)data.size() - mean * mean;
   scale = (float)(1.0 / std::sqrt(std::max(var, 1e-12)));
   for (float& v : data)
      v *= scale; // the mean is left alone so Direct() matches exactly
   // Largest slope of the trilinear cache: per axis the largest neighbour difference.
   float g[3] = { 0, 0, 0 };
   for (int z = 0; z < kNoiseSide; z++)
      for (int y = 0; y < kNoiseSide; y++)
         for (int x = 0; x < kNoiseSide; x++)
         {
            const float v = data[((size_t)z * kNoiseSide + y) * kNoiseSide + x];
            g[0] = std::max(g[0], std::fabs(data[((size_t)z * kNoiseSide + y) * kNoiseSide + Wrap(x + 1)] - v));
            g[1] = std::max(g[1], std::fabs(data[((size_t)z * kNoiseSide + Wrap(y + 1)) * kNoiseSide + x] - v));
            g[2] = std::max(g[2], std::fabs(data[((size_t)Wrap(z + 1) * kNoiseSide + y) * kNoiseSide + x] - v));
         }
   // All three axes never peak at once; the middle of "one axis" and "all three" is what is used.
   maxGrad = kNoiseKappa * 0.5f * (std::max({ g[0], g[1], g[2] }) + std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]));
}

float Noise::Cached(float x, float y, float z) const
{
   const float fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
   const float ax = x - fx, ay = y - fy, az = z - fz;
   const int x0 = Wrap((int)fx), y0 = Wrap((int)fy), z0 = Wrap((int)fz);
   const int x1 = Wrap(x0 + 1), y1 = Wrap(y0 + 1), z1 = Wrap(z0 + 1);
   auto at = [&](int i, int j, int k) { return data[((size_t)k * kNoiseSide + j) * kNoiseSide + i]; };
   const float a = at(x0, y0, z0) + (at(x1, y0, z0) - at(x0, y0, z0)) * ax;
   const float b = at(x0, y1, z0) + (at(x1, y1, z0) - at(x0, y1, z0)) * ax;
   const float c = at(x0, y0, z1) + (at(x1, y0, z1) - at(x0, y0, z1)) * ax;
   const float d = at(x0, y1, z1) + (at(x1, y1, z1) - at(x0, y1, z1)) * ax;
   const float ab = a + (b - a) * ay, cd = c + (d - c) * ay;
   return ab + (cd - ab) * az;
}

float Noise::Direct(float x, float y, float z) const
{
   // Every impulse within reach, periodic. Slow on purpose.
   const float s2 = kSupport * kSupport;
   double sum = 0.0;
   for (const Impulse& im : impulses)
   {
      float rx = x - im.x, ry = y - im.y, rz = z - im.z;
      rx -= kNoiseSide * std::floor(rx / kNoiseSide + 0.5f);
      ry -= kNoiseSide * std::floor(ry / kNoiseSide + 0.5f);
      rz -= kNoiseSide * std::floor(rz / kNoiseSide + 0.5f);
      const float r2 = rx * rx + ry * ry + rz * rz;
      if (r2 < s2)
         sum += im.w * Kernel(r2);
   }
   return (float)sum * scale;
}

// --- distance field ---------------------------------------------------------

namespace
{
struct Tri
{
   float a[3], ab[3], ac[3];
};

struct Node
{
   float lo[3], hi[3];
   int first, count, right; // count > 0: leaf
};

struct Tree
{
   std::vector<Tri> tris;
   std::vector<Node> nodes;

   void Box(Node& n, int first, int count) const
   {
      for (int k = 0; k < 3; k++)
      {
         n.lo[k] = 1e30f;
         n.hi[k] = -1e30f;
      }
      for (int i = first; i < first + count; i++)
         for (int k = 0; k < 3; k++)
         {
            const Tri& t = tris[(size_t)i];
            const float v0 = t.a[k], v1 = t.a[k] + t.ab[k], v2 = t.a[k] + t.ac[k];
            n.lo[k] = std::min({ n.lo[k], v0, v1, v2 });
            n.hi[k] = std::max({ n.hi[k], v0, v1, v2 });
         }
   }

   int Split(int first, int count)
   {
      const int id = (int)nodes.size();
      nodes.push_back({});
      Node n;
      Box(n, first, count);
      n.first = first;
      n.count = count;
      n.right = 0;
      if (count > 6)
      {
         int axis = 0;
         for (int k = 1; k < 3; k++)
            if (n.hi[k] - n.lo[k] > n.hi[axis] - n.lo[axis])
               axis = k;
         const int half = count / 2;
         std::nth_element(tris.begin() + first, tris.begin() + first + half, tris.begin() + first + count,
                          [axis](const Tri& p, const Tri& q) {
                             return 3.0f * p.a[axis] + p.ab[axis] + p.ac[axis] < 3.0f * q.a[axis] + q.ab[axis] + q.ac[axis];
                          });
         n.count = 0;
         Split(first, half);
         n.right = Split(first + half, count - half);
      }
      nodes[(size_t)id] = n;
      return id;
   }

   static float BoxDist2(const Node& n, const float p[3])
   {
      float d = 0.0f;
      for (int k = 0; k < 3; k++)
      {
         const float e = std::max({ n.lo[k] - p[k], 0.0f, p[k] - n.hi[k] });
         d += e * e;
      }
      return d;
   }

   // Ericson's closest point on a triangle, squared distance.
   static float TriDist2(const Tri& t, const float p[3])
   {
      const float ap[3] = { p[0] - t.a[0], p[1] - t.a[1], p[2] - t.a[2] };
      auto dot = [](const float* u, const float* v) { return u[0] * v[0] + u[1] * v[1] + u[2] * v[2]; };
      const float d1 = dot(t.ab, ap), d2 = dot(t.ac, ap);
      const float bb = dot(t.ab, t.ab), bc = dot(t.ab, t.ac), cc = dot(t.ac, t.ac);
      const float d3 = d1 - bb, d4 = d2 - bc, d5 = d1 - bc, d6 = d2 - cc;
      float v = 0.0f, w = 0.0f;
      const float vc = d1 * d4 - d3 * d2, vb = d5 * d2 - d1 * d6, va = d3 * d6 - d5 * d4;
      if (d1 <= 0.0f && d2 <= 0.0f)
      {
      }
      else if (d3 >= 0.0f && d4 <= d3)
         v = 1.0f;
      else if (d6 >= 0.0f && d5 <= d6)
         w = 1.0f;
      else if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
         v = d1 / std::max(d1 - d3, 1e-30f);
      else if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
         w = d2 / std::max(d2 - d6, 1e-30f);
      else if (va <= 0.0f && d4 - d3 >= 0.0f && d5 - d6 >= 0.0f)
      {
         w = (d4 - d3) / std::max((d4 - d3) + (d5 - d6), 1e-30f);
         v = 1.0f - w;
      }
      else
      {
         const float den = 1.0f / std::max(va + vb + vc, 1e-30f);
         v = vb * den;
         w = vc * den;
      }
      float s = 0.0f;
      for (int k = 0; k < 3; k++)
      {
         const float e = ap[k] - t.ab[k] * v - t.ac[k] * w;
         s += e * e;
      }
      return s;
   }

   float Nearest2(const float p[3], float best) const
   {
      int stack[64], top = 0, cur = 0;
      for (;;)
      {
         const Node& n = nodes[(size_t)cur];
         if (n.count > 0)
         {
            for (int i = n.first; i < n.first + n.count; i++)
               best = std::min(best, TriDist2(tris[(size_t)i], p));
         }
         else
         {
            const int l = cur + 1, r = n.right;
            const float dl = BoxDist2(nodes[(size_t)l], p), dr = BoxDist2(nodes[(size_t)r], p);
            const int nearC = dl <= dr ? l : r, farC = dl <= dr ? r : l;
            if (std::max(dl, dr) < best)
               stack[top++] = farC;
            if (std::min(dl, dr) < best)
            {
               cur = nearC;
               continue;
            }
         }
         for (;;)
         {
            if (top == 0)
               return best;
            cur = stack[--top];
            if (BoxDist2(nodes[(size_t)cur], p) < best)
               break;
         }
      }
   }

   // Signed crossings of the line through (u, v) along `axis`.
   void Line(int axis, float u, float v, std::vector<std::pair<float, int>>& out) const
   {
      const int a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
      int stack[64], top = 0;
      stack[top++] = 0;
      while (top > 0)
      {
         const Node& n = nodes[(size_t)stack[--top]];
         if (u < n.lo[a1] || u > n.hi[a1] || v < n.lo[a2] || v > n.hi[a2])
            continue;
         if (n.count == 0)
         {
            const int id = (int)(&n - nodes.data());
            stack[top++] = id + 1;
            stack[top++] = n.right;
            continue;
         }
         for (int i = n.first; i < n.first + n.count; i++)
         {
            const Tri& t = tris[(size_t)i];
            const float det = t.ab[a1] * t.ac[a2] - t.ab[a2] * t.ac[a1];
            if (std::fabs(det) < 1e-20f)
               continue;
            const float du = u - t.a[a1], dv = v - t.a[a2];
            const float b = (du * t.ac[a2] - dv * t.ac[a1]) / det;
            const float c = (dv * t.ab[a1] - du * t.ab[a2]) / det;
            if (b < 0.0f || c < 0.0f || b + c > 1.0f)
               continue;
            out.push_back({ t.a[axis] + b * t.ab[axis] + c * t.ac[axis], det > 0.0f ? 1 : -1 });
         }
      }
   }
};
} // namespace

float Distance::Size() const
{
   return std::max({ boxHi[0] - boxLo[0], boxHi[1] - boxLo[1], boxHi[2] - boxLo[2], 1e-6f });
}

bool Distance::Build(const std::vector<float>& tris, int resolution)
{
   const size_t count = tris.size() / 9;
   data.clear();
   nx = ny = nz = 0;
   if (count == 0)
      return false;
   Tree tree;
   tree.tris.resize(count);
   for (int k = 0; k < 3; k++)
   {
      boxLo[k] = 1e30f;
      boxHi[k] = -1e30f;
   }
   for (size_t i = 0; i < count; i++)
      for (int k = 0; k < 3; k++)
      {
         const float a = tris[i * 9 + k], b = tris[i * 9 + 3 + k], c = tris[i * 9 + 6 + k];
         tree.tris[i].a[k] = a;
         tree.tris[i].ab[k] = b - a;
         tree.tris[i].ac[k] = c - a;
         boxLo[k] = std::min({ boxLo[k], a, b, c });
         boxHi[k] = std::max({ boxHi[k], a, b, c });
      }
   tree.nodes.reserve(count * 2);
   tree.Split(0, (int)count);

   resolution = std::clamp(resolution, 16, 320);
   const float size = Size();
   const float pad = 0.12f * size;
   h = (size + 2.0f * pad) / (float)(resolution - 1);
   int dims[3];
   for (int k = 0; k < 3; k++)
   {
      dims[k] = std::max(4, (int)std::ceil((boxHi[k] - boxLo[k] + 2.0f * pad) / h) + 1);
      lo[k] = 0.5f * (boxLo[k] + boxHi[k]) - 0.5f * h * (float)(dims[k] - 1);
   }
   nx = dims[0];
   ny = dims[1];
   nz = dims[2];
   data.assign((size_t)nx * ny * nz, 0.0f);

   Parallel(nz, [&](int z) {
      for (int y = 0; y < ny; y++)
      {
         float prev = 1e15f;
         for (int x = 0; x < nx; x++)
         {
            const float p[3] = { lo[0] + h * x, lo[1] + h * y, lo[2] + h * z };
            const float bound = x == 0 ? 1e30f : (prev + h) * (prev + h) * 1.0001f + 1e-12f;
            prev = std::sqrt(tree.Nearest2(p, bound));
            data[((size_t)z * ny + y) * nx + x] = prev;
         }
      }
   });

   std::vector<uint8_t> votes(data.size(), 0);
   for (int axis = 0; axis < 3; axis++)
   {
      const int a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
      const size_t stride[3] = { 1, (size_t)nx, (size_t)nx * ny };
      Parallel(dims[a2], [&](int j) {
         std::vector<std::pair<float, int>> xs;
         for (int i = 0; i < dims[a1]; i++)
         {
            xs.clear();
            // Nudged off the grid line so a shared edge is not counted twice.
            tree.Line(axis, lo[a1] + h * ((float)i + 0.000317f), lo[a2] + h * ((float)j + 0.000521f), xs);
            std::sort(xs.begin(), xs.end());
            size_t at = 0;
            int wind = 0;
            for (int s = 0; s < dims[axis]; s++)
            {
               const float c = lo[axis] + h * (float)s;
               while (at < xs.size() && xs[at].first < c)
                  wind += xs[at++].second;
               if (wind != 0)
                  votes[(size_t)s * stride[axis] + (size_t)i * stride[a1] + (size_t)j * stride[a2]]++;
            }
         }
      });
   }
   thickness = 0.0f;
   for (size_t i = 0; i < data.size(); i++)
      if (votes[i] >= 2)
      {
         thickness = std::max(thickness, data[i]);
         data[i] = -data[i];
      }
   return true;
}

float Distance::Sample(float x, float y, float z) const
{
   const float g[3] = { (x - lo[0]) / h, (y - lo[1]) / h, (z - lo[2]) / h };
   const int dims[3] = { nx, ny, nz };
   int i[3];
   float a[3], out2 = 0.0f;
   for (int k = 0; k < 3; k++)
   {
      const float c = std::clamp(g[k], 0.0f, (float)(dims[k] - 1));
      const float e = (g[k] - c) * h;
      out2 += e * e;
      i[k] = std::min((int)c, dims[k] - 2);
      a[k] = c - (float)i[k];
   }
   auto at = [&](int u, int v, int w) { return data[((size_t)w * ny + v) * nx + u]; };
   const float p = at(i[0], i[1], i[2]) + (at(i[0] + 1, i[1], i[2]) - at(i[0], i[1], i[2])) * a[0];
   const float q = at(i[0], i[1] + 1, i[2]) + (at(i[0] + 1, i[1] + 1, i[2]) - at(i[0], i[1] + 1, i[2])) * a[0];
   const float r = at(i[0], i[1], i[2] + 1) + (at(i[0] + 1, i[1], i[2] + 1) - at(i[0], i[1], i[2] + 1)) * a[0];
   const float s = at(i[0], i[1] + 1, i[2] + 1) + (at(i[0] + 1, i[1] + 1, i[2] + 1) - at(i[0], i[1] + 1, i[2] + 1)) * a[0];
   const float pq = p + (q - p) * a[1], rs = r + (s - r) * a[1];
   const float v = pq + (rs - pq) * a[2];
   // The surface lies inside the grid, so from outside it is at least this far.
   return out2 > 0.0f ? std::sqrt(v * v + out2) : v;
}

// --- the field --------------------------------------------------------------

Field MakeField(const Knobs& k, const Distance& mean, const Noise& noise)
{
   Field f;
   const float size = mean.Size();
   f.ell = std::clamp(k.grain, 0.003f, 0.2f) * size;
   f.sigRough = std::clamp(k.rough, 0.0f, 0.1f) * size;
   f.sigLoose = std::max(f.sigRough, std::clamp(k.scatter, 0.0f, 0.3f) * size);
   f.thin = std::clamp(k.thin, 0.0f, 3.0f);
   f.fine = std::clamp(k.fine, 0.0f, 1.0f);
   f.fall = std::clamp(k.fall, 0.0f, 1.0f) * size;
   for (int a = 0; a < 3; a++)
      f.centre[a] = 0.5f * (mean.boxLo[a] + mean.boxHi[a]);
   static const float dirs[kFromCount][3] = { { 0, 1, 0 }, { 0, -1, 0 }, { 1, 0, 0 }, { -1, 0, 0 },
                                              { 0, 0, 1 }, { 0, 0, -1 }, { 0, 1, 0 }, { 0, 1, 0 } };
   const int from = std::clamp(k.from, 0, (int)kFromCount - 1);
   for (int a = 0; a < 3; a++)
      f.dir[a] = dirs[from][a];
   f.radial = from == kOutside ? 1 : from == kCore ? -1 : 0;
   float half[3];
   for (int a = 0; a < 3; a++)
      half[a] = 0.5f * (mean.boxHi[a] - mean.boxLo[a]);
   // The range of the position value across the shape's box.
   float sLo, sHi;
   if (f.radial == 0)
   {
      sHi = std::fabs(f.dir[0]) * half[0] + std::fabs(f.dir[1]) * half[1] + std::fabs(f.dir[2]) * half[2];
      sLo = -sHi;
   }
   else
   {
      const float r = std::max({ half[0], half[1], half[2] });
      sLo = f.radial > 0 ? 0.0f : -r;
      sHi = f.radial > 0 ? r : 0.0f;
   }
   const float span = std::max(sHi - sLo, 1e-6f);
   f.width = std::clamp(k.edge, 0.02f, 1.5f) * span;
   f.patch = std::clamp(k.patchy, 0.0f, 1.0f) * 0.12f * span;
   // Far enough past both ends that crumble 0 is whole and 1 is loose everywhere, ragged front or not.
   const float spare = f.patch * kClamp * 0.6f;
   f.start = (sHi + spare) - std::clamp(k.crumble, 0.0f, 1.0f) * (span + f.width + 2.0f * spare);
   Rng rng((uint32_t)k.seed * 2654435761u + 17u);
   for (int a = 0; a < 3; a++)
      f.off[a] = k.seed == 0 ? 0.0f : rng.Unit() * kNoiseSide;
   f.maxGrad = noise.maxGrad;
   f.thickness = mean.thickness;
   return f;
}

namespace
{
float Smooth(float a, float b, float x)
{
   const float t = std::clamp((x - a) / std::max(b - a, 1e-9f), 0.0f, 1.0f);
   return t * t * (3.0f - 2.0f * t);
}

// Two copies of the volume, one turned: the sum is the same noise with no visible period.
float Unit(const Noise& n, float x, float y, float z, bool direct)
{
   const float* R = kRot;
   const float rx = R[0] * x + R[1] * y + R[2] * z + 37.3f;
   const float ry = R[3] * x + R[4] * y + R[5] * z + 11.9f;
   const float rz = R[6] * x + R[7] * y + R[8] * z + 71.7f;
   const float s = direct ? n.Direct(x, y, z) + n.Direct(rx, ry, rz) : n.Cached(x, y, z) + n.Cached(rx, ry, rz);
   return s * 0.70710678f;
}

float Mask(const Field& fd, const Noise& noise, const Vec3& p, bool direct)
{
   const float u[3] = { p.x - fd.centre[0], p.y - fd.centre[1], p.z - fd.centre[2] };
   float s;
   if (fd.radial == 0)
      s = u[0] * fd.dir[0] + u[1] * fd.dir[1] + u[2] * fd.dir[2];
   else
      s = (float)fd.radial * std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
   if (fd.patch > 0.0f)
   {
      // Lumps about three front patches wide, from the same volume.
      const float q = kNoiseKappa / std::max(fd.patch * 2.0f, 1e-6f);
      s += fd.patch * noise.Cached(u[0] * q + fd.off[1] + 53.0f, u[1] * q + fd.off[2], u[2] * q + fd.off[0]);
      (void)direct;
   }
   return Smooth(fd.start, fd.start + fd.width, s);
}
} // namespace

Sample Eval(const Field& fd, const Distance& mean, const Noise& noise, const Vec3& p, bool direct)
{
   Sample r;
   r.m = Mask(fd, noise, p, direct);
   r.sig = fd.sigRough + (fd.sigLoose - fd.sigRough) * r.m;
   r.mu = mean.Sample(p.x, p.y + fd.fall * r.m * r.m, p.z); // the sag: look up higher, find matter lower
   const float loose = fd.thin * r.sig + kBeta * std::max(r.mu, 0.0f);
   const float g = r.mu + (loose - r.mu) * r.m;
   if (r.sig <= 0.0f)
   {
      r.f = g;
      return r;
   }
   const float k = kNoiseKappa / fd.ell;
   const float x = p.x * k + fd.off[0], y = p.y * k + fd.off[1], z = p.z * k + fd.off[2];
   float n = Unit(noise, x, y, z, direct);
   const float a = fd.fine * r.m;
   if (a > 0.0f)
      n = std::sqrt(1.0f - a) * n + std::sqrt(a) * Unit(noise, 2.0f * x + 19.0f, 2.0f * y + 47.0f, 2.0f * z + 5.0f, direct);
   r.f = g - r.sig * std::clamp(n, -kClamp, kClamp);
   return r;
}

// Past this mean distance nothing can be solid, whatever the noise does.
static float Band(const Field& fd) { return std::max(fd.sigRough, fd.sigLoose) * kClamp / kBeta; }

void Bounds(const Field& fd, const Distance& mean, float lo[3], float hi[3])
{
   const float band = Band(fd) + mean.h;
   for (int a = 0; a < 3; a++)
   {
      lo[a] = mean.boxLo[a] - band;
      hi[a] = mean.boxHi[a] + band;
   }
   lo[1] -= fd.fall;
}

namespace
{
bool ClipBox(const float lo[3], const float hi[3], const Vec3& o, const Vec3& d, float& t0, float& t1)
{
   const float ov[3] = { o.x, o.y, o.z }, dv[3] = { d.x, d.y, d.z };
   for (int a = 0; a < 3; a++)
   {
      const float inv = 1.0f / (std::fabs(dv[a]) > 1e-20f ? dv[a] : 1e-20f);
      float n = (lo[a] - ov[a]) * inv, f = (hi[a] - ov[a]) * inv;
      if (n > f)
         std::swap(n, f);
      t0 = std::max(t0, n);
      t1 = std::min(t1, f);
   }
   return t0 < t1;
}

Vec3 At(const Vec3& o, const Vec3& d, float t) { return { o.x + d.x * t, o.y + d.y * t, o.z + d.z * t }; }

float Bisect(const Field& fd, const Distance& mean, const Noise& noise, const Vec3& o, const Vec3& d, float a, float b,
             bool startSolid, bool direct)
{
   for (int i = 0; i < 8; i++)
   {
      const float c = 0.5f * (a + b);
      if ((Eval(fd, mean, noise, At(o, d, c), direct).f < 0.0f) == startSolid)
         a = c;
      else
         b = c;
   }
   return 0.5f * (a + b);
}
} // namespace

Hit Trace(const Field& fd, const Distance& mean, const Noise& noise, const Vec3& o, const Vec3& d, float tMin, float tMax)
{
   Hit hit;
   float lo[3], hi[3];
   Bounds(fd, mean, lo, hi);
   float t = tMin, t1 = tMax;
   if (!ClipBox(lo, hi, o, d, t, t1))
      return hit;

   const float band = Band(fd);
   const float ellFine = fd.fine > 0.0f ? fd.ell * 0.5f : fd.ell;
   const float hMin = ellFine * 0.2f;
   const float hMax = fd.ell;
   // Slopes: the mask's, then what it multiplies.
   const float dMask = 1.5f / fd.width * (1.0f + (fd.patch > 0.0f ? fd.maxGrad * 0.5f : 0.0f));
   const float dMu = 1.0f + (fd.fall > 0.0f ? fd.fall * 3.0f / fd.width : 0.0f);
   const float dSig = (fd.sigLoose - fd.sigRough) * dMask;
   const float dG = dMu + dMask * std::min(fd.thickness + fd.thin * fd.sigLoose, fd.width);
   const float dN = fd.maxGrad / ellFine;

   bool solid = false, started = false;
   float prev = t;
   for (int i = 0; i < kMaxSteps && t <= t1; i++)
   {
      hit.steps = i + 1;
      const Vec3 p = At(o, d, t);
      // Empty space: the mean alone says nothing can be here.
      const float far = mean.Sample(p.x, p.y + (fd.fall > 0.0f ? fd.fall * std::pow(Mask(fd, noise, p, false), 2.0f) : 0.0f), p.z) - band;
      if (far > fd.ell * 0.5f)
      {
         if (started && solid) // left the band from inside: cannot happen outside, keep the sign honest
         {
            hit.hit = true;
            hit.t = Bisect(fd, mean, noise, o, d, prev, t, solid, false);
            return hit;
         }
         started = true;
         solid = false;
         prev = t;
         t += far / dMu;
         continue;
      }
      const Sample s = Eval(fd, mean, noise, p);
      const bool here = s.f < 0.0f;
      if (!started)
      {
         started = true;
         solid = here;
      }
      else if (here != solid)
      {
         hit.hit = true;
         hit.t = Bisect(fd, mean, noise, o, d, prev, t, solid, false);
         return hit;
      }
      prev = t;
      const float L = dG + std::min(fd.sigLoose, s.sig + dSig * hMax) * dN + dSig * (kClamp + fd.thin);
      t += std::clamp(std::fabs(s.f) / L, hMin, hMax);
   }
   return hit;
}

Hit TraceBrute(const Field& fd, const Distance& mean, const Noise& noise, const Vec3& o, const Vec3& d, float tMin,
               float tMax, bool direct)
{
   Hit hit;
   float lo[3], hi[3];
   Bounds(fd, mean, lo, hi);
   float t = tMin, t1 = tMax;
   if (!ClipBox(lo, hi, o, d, t, t1))
      return hit;
   const float step = fd.ell / 32.0f;
   bool solid = Eval(fd, mean, noise, At(o, d, t), direct).f < 0.0f;
   for (int i = 1; t < t1; i++)
   {
      const float next = std::min(t + step, t1);
      hit.steps = i;
      if ((Eval(fd, mean, noise, At(o, d, next), direct).f < 0.0f) != solid)
      {
         hit.hit = true;
         hit.t = Bisect(fd, mean, noise, o, d, t, next, solid, direct);
         return hit;
      }
      t = next;
   }
   return hit;
}

Vec3 Normal(const Field& fd, const Distance& mean, const Noise& noise, const Vec3& p)
{
   const float e = std::max(fd.ell / kNoiseKappa * 0.5f, 1e-5f);
   Vec3 n;
   n.x = Eval(fd, mean, noise, { p.x + e, p.y, p.z }).f - Eval(fd, mean, noise, { p.x - e, p.y, p.z }).f;
   n.y = Eval(fd, mean, noise, { p.x, p.y + e, p.z }).f - Eval(fd, mean, noise, { p.x, p.y - e, p.z }).f;
   n.z = Eval(fd, mean, noise, { p.x, p.y, p.z + e }).f - Eval(fd, mean, noise, { p.x, p.y, p.z - e }).f;
   const float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
   if (len > 1e-20f)
   {
      n.x /= len;
      n.y /= len;
      n.z /= len;
   }
   return n;
}
} // namespace Grain
