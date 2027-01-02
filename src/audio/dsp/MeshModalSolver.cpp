#include "MeshModalSolver.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include <queue>
#include <unordered_map>
#include <vector>

namespace MeshModalSolver
{
namespace
{
   struct Csr
   {
      int n = 0;
      std::vector<int> rowStart, col;
      std::vector<double> val;

      void Mul(const double* x, double* y) const
      {
         for (int i = 0; i < n; i++)
         {
            double acc = 0.0;
            const int beg = rowStart[i], end = rowStart[i + 1];
            for (int k = beg; k < end; k++)
               acc += val[k] * x[col[k]];
            y[i] = acc;
         }
      }
   };

   struct Edge
   {
      int u, v;
      double w;
   };

   struct Mesh3
   {
      std::vector<double> p; // 3 per vertex
      std::vector<int> tri;  // 3 per triangle
      int nv() const { return (int)(p.size() / 3); }
   };

   uint64_t HashCell(int64_t x, int64_t y, int64_t z)
   {
      return (uint64_t)(x * 73856093LL) ^ (uint64_t)(y * 19349663LL) ^ (uint64_t)(z * 83492791LL);
   }

   // Merge vertices that share a cell of size `cell` (average position) and
   // drop triangles that collapse. Uses a flat open-addressing hash table.
   Mesh3 Cluster(const Mesh3& in, double cell, const double lo[3], std::vector<int>* remapOut = nullptr)
   {
      Mesh3 out;
      const int nv = in.nv();
      size_t cap = 16;
      while (cap < (size_t)nv * 2)
         cap <<= 1;
      const size_t mask = cap - 1;
      struct Slot
      {
         uint64_t key = 0;
         int val = -1;
      };
      std::vector<Slot> table(cap);
      std::vector<int> remap(nv);
      std::vector<int> counts;
      counts.reserve(nv);
      out.p.reserve((size_t)nv * 3);
      const double invCell = 1.0 / cell;

      for (int v = 0; v < nv; v++)
      {
         const int64_t cx = (int64_t)std::floor((in.p[3 * v] - lo[0]) * invCell);
         const int64_t cy = (int64_t)std::floor((in.p[3 * v + 1] - lo[1]) * invCell);
         const int64_t cz = (int64_t)std::floor((in.p[3 * v + 2] - lo[2]) * invCell);
         const uint64_t key = HashCell(cx, cy, cz);
         size_t idx = (size_t)(key * 11400714819323198485ULL) & mask;
         int id = -1;
         for (;;)
         {
            if (table[idx].val < 0)
            {
               id = (int)counts.size();
               table[idx].key = key;
               table[idx].val = id;
               counts.push_back(0);
               out.p.push_back(0.0);
               out.p.push_back(0.0);
               out.p.push_back(0.0);
               break;
            }
            if (table[idx].key == key)
            {
               id = table[idx].val;
               break;
            }
            idx = (idx + 1) & mask;
         }
         remap[v] = id;
         counts[id]++;
         out.p[3 * id + 0] += in.p[3 * v + 0];
         out.p[3 * id + 1] += in.p[3 * v + 1];
         out.p[3 * id + 2] += in.p[3 * v + 2];
      }
      for (size_t i = 0; i < counts.size(); i++)
      {
         const double invC = 1.0 / (double)counts[i];
         out.p[3 * i + 0] *= invC;
         out.p[3 * i + 1] *= invC;
         out.p[3 * i + 2] *= invC;
      }
      out.tri.reserve(in.tri.size());
      for (size_t t = 0; t + 2 < in.tri.size(); t += 3)
      {
         const int a = remap[in.tri[t]], b = remap[in.tri[t + 1]], c = remap[in.tri[t + 2]];
         if (a == b || b == c || a == c)
            continue;
         out.tri.push_back(a);
         out.tri.push_back(b);
         out.tri.push_back(c);
      }
      if (remapOut)
      {
         if (remapOut->empty())
            *remapOut = remap;
         else
            for (int& v : *remapOut)
               v = v < 0 ? -1 : remap[v]; // compose with the earlier weld
      }
      return out;
   }

   // Boundary-preserving, edge-length-regularized Quadric Error Metric (QEM) edge-collapse
   // coarsener (Garland & Heckbert 1997 + isotropic edge regularizer). Preserves surface
   // topology (never welds opposite walls of thin shells) and prevents obtuse sliver triangles
   // that get clamped in the cotangent Laplacian.
   struct SymQuadric
   {
      double q[10] = {};

      void AddPlane(double a, double b, double c, double d, double weight)
      {
         q[0] += weight * a * a;
         q[1] += weight * a * b;
         q[2] += weight * a * c;
         q[3] += weight * a * d;
         q[4] += weight * b * b;
         q[5] += weight * b * c;
         q[6] += weight * b * d;
         q[7] += weight * c * c;
         q[8] += weight * c * d;
         q[9] += weight * d * d;
      }

      void Add(const SymQuadric& o)
      {
         for (int i = 0; i < 10; i++)
            q[i] += o.q[i];
      }

      double Eval(double x, double y, double z) const
      {
         return q[0] * x * x + 2.0 * q[1] * x * y + 2.0 * q[2] * x * z + 2.0 * q[3] * x +
                q[4] * y * y + 2.0 * q[5] * y * z + 2.0 * q[6] * y + q[7] * z * z + 2.0 * q[8] * z + q[9];
      }

      bool SolveOptimal(double& ox, double& oy, double& oz) const
      {
         const double a00 = q[0], a01 = q[1], a02 = q[2];
         const double a11 = q[4], a12 = q[5], a22 = q[7];
         const double b0 = -q[3], b1 = -q[6], b2 = -q[8];
         const double c00 = a11 * a22 - a12 * a12;
         const double c01 = a02 * a12 - a01 * a22;
         const double c02 = a01 * a12 - a02 * a11;
         const double det = a00 * c00 + a01 * c01 + a02 * c02;
         if (std::fabs(det) < 1e-12)
            return false;
         const double c11 = a00 * a22 - a02 * a02;
         const double c12 = a01 * a02 - a00 * a12;
         const double c22 = a00 * a11 - a01 * a01;
         const double invD = 1.0 / det;
         ox = (c00 * b0 + c01 * b1 + c02 * b2) * invD;
         oy = (c01 * b0 + c11 * b1 + c12 * b2) * invD;
         oz = (c02 * b0 + c12 * b1 + c22 * b2) * invD;
         return std::isfinite(ox) && std::isfinite(oy) && std::isfinite(oz);
      }
   };

   Mesh3 DecimateQem(const Mesh3& in, int targetVerts, double diam, double regAlpha = 1e-2,
                     std::vector<int>* remapOut = nullptr)
   {
      const int n = in.nv();
      const int nf = (int)(in.tri.size() / 3);
      if (n <= targetVerts || nf < 4)
         return in;

      const double invDiam2 = 1.0 / std::max(diam * diam, 1e-18);
      std::vector<int> mergedInto(n, -1);
      std::vector<double> px(n), py(n), pz(n);
      for (int i = 0; i < n; i++)
      {
         px[i] = in.p[3 * i + 0];
         py[i] = in.p[3 * i + 1];
         pz[i] = in.p[3 * i + 2];
      }

      struct Tri
      {
         int v[3];
         bool dead = false;
      };
      std::vector<Tri> tris(nf);
      std::vector<std::vector<int>> vTris(n);
      std::vector<SymQuadric> Q(n);

      size_t eCap = 16;
      while (eCap < (size_t)nf * 6)
         eCap <<= 1;
      const size_t eMask = eCap - 1;
      struct ESlot
      {
         uint64_t key = ~0ull;
         int cnt = 0;
      };
      std::vector<ESlot> eTable(eCap);
      auto packE = [](int a, int b) -> uint64_t {
         const uint32_t u = (uint32_t)(a < b ? a : b);
         const uint32_t v = (uint32_t)(a < b ? b : a);
         return ((uint64_t)u << 32) | v;
      };
      auto hashE = [](uint64_t k) -> size_t {
         k ^= k >> 30;
         k *= 0xbf58476d1ce4e5b9ull;
         k ^= k >> 27;
         k *= 0x94d049bb133111ebull;
         return (size_t)(k ^ (k >> 31));
      };
      auto incE = [&](int a, int b) {
         const uint64_t key = packE(a, b);
         size_t idx = hashE(key) & eMask;
         for (;;)
         {
            if (eTable[idx].key == ~0ull)
            {
               eTable[idx].key = key;
               eTable[idx].cnt = 1;
               return;
            }
            if (eTable[idx].key == key)
            {
               eTable[idx].cnt++;
               return;
            }
            idx = (idx + 1) & eMask;
         }
      };
      auto getE = [&](int a, int b) -> int {
         const uint64_t key = packE(a, b);
         size_t idx = hashE(key) & eMask;
         for (;;)
         {
            if (eTable[idx].key == ~0ull)
               return 0;
            if (eTable[idx].key == key)
               return eTable[idx].cnt;
            idx = (idx + 1) & eMask;
         }
      };

      for (int f = 0; f < nf; f++)
      {
         const int a = in.tri[3 * f + 0], b = in.tri[3 * f + 1], c = in.tri[3 * f + 2];
         tris[f].v[0] = a;
         tris[f].v[1] = b;
         tris[f].v[2] = c;
         if (a == b || b == c || a == c)
         {
            tris[f].dead = true;
            continue;
         }
         vTris[a].push_back(f);
         vTris[b].push_back(f);
         vTris[c].push_back(f);
         incE(a, b);
         incE(b, c);
         incE(c, a);

         const double ux = px[b] - px[a], uy = py[b] - py[a], uz = pz[b] - pz[a];
         const double vx = px[c] - px[a], vy = py[c] - py[a], vz = pz[c] - pz[a];
         double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
         const double len = std::sqrt(nx * nx + ny * ny + nz * nz);
         if (len < 1e-18)
            continue;
         nx /= len;
         ny /= len;
         nz /= len;
         const double d = -(nx * px[a] + ny * py[a] + nz * pz[a]);
         const double area = 0.5 * len * invDiam2;
         Q[a].AddPlane(nx, ny, nz, d, area);
         Q[b].AddPlane(nx, ny, nz, d, area);
         Q[c].AddPlane(nx, ny, nz, d, area);
      }

      // Boundary preservation planes keep free Neumann plate/shell rims sharp.
      for (int f = 0; f < nf; f++)
      {
         if (tris[f].dead)
            continue;
         const int v[3] = { tris[f].v[0], tris[f].v[1], tris[f].v[2] };
         const double ux = px[v[1]] - px[v[0]], uy = py[v[1]] - py[v[0]], uz = pz[v[1]] - pz[v[0]];
         const double vx = px[v[2]] - px[v[0]], vy = py[v[2]] - py[v[0]], vz = pz[v[2]] - pz[v[0]];
         double fnx = uy * vz - uz * vy, fny = uz * vx - ux * vz, fnz = ux * vy - uy * vx;
         const double flen = std::sqrt(fnx * fnx + fny * fny + fnz * fnz);
         if (flen < 1e-18)
            continue;
         fnx /= flen;
         fny /= flen;
         fnz /= flen;

         for (int k = 0; k < 3; k++)
         {
            const int a = v[k], b = v[(k + 1) % 3];
            if (getE(a, b) == 1)
            {
               const double ex = px[b] - px[a], ey = py[b] - py[a], ez = pz[b] - pz[a];
               double bnx = ey * fnz - ez * fny, bny = ez * fnx - ex * fnz, bnz = ex * fny - ey * fnx;
               const double blen = std::sqrt(bnx * bnx + bny * bny + bnz * bnz);
               if (blen > 1e-18)
               {
                  bnx /= blen;
                  bny /= blen;
                  bnz /= blen;
                  const double bd = -(bnx * px[a] + bny * py[a] + bnz * pz[a]);
                  const double bw = 10.0 * (blen * blen) * invDiam2;
                  Q[a].AddPlane(bnx, bny, bnz, bd, bw);
                  Q[b].AddPlane(bnx, bny, bnz, bd, bw);
               }
            }
         }
      }

      struct Cand
      {
         double cost;
         int u, v;
         int verU, verV;
         double tx, ty, tz;
         bool operator>(const Cand& o) const { return cost > o.cost; }
      };

      std::vector<int> ver(n, 0);
      std::vector<uint8_t> deadV(n, 0);

      auto evalCand = [&](int u, int v) -> Cand {
         SymQuadric qSum = Q[u];
         qSum.Add(Q[v]);
         double tx, ty, tz, err;
         const double dx = px[v] - px[u], dy = py[v] - py[u], dz = pz[v] - pz[u];
         const double e2 = dx * dx + dy * dy + dz * dz;
         const double mx = 0.5 * (px[u] + px[v]), my = 0.5 * (py[u] + py[v]), mz = 0.5 * (pz[u] + pz[v]);
         bool okOpt = qSum.SolveOptimal(tx, ty, tz);
         if (okOpt)
         {
            const double d2 = (tx - mx) * (tx - mx) + (ty - my) * (ty - my) + (tz - mz) * (tz - mz);
            if (d2 > 2.25 * e2)
               okOpt = false;
            else
               err = std::max(0.0, qSum.Eval(tx, ty, tz));
         }
         if (!okOpt)
         {
            const double eu = qSum.Eval(px[u], py[u], pz[u]);
            const double ev = qSum.Eval(px[v], py[v], pz[v]);
            const double em = qSum.Eval(mx, my, mz);
            if (em <= eu && em <= ev)
            {
               tx = mx;
               ty = my;
               tz = mz;
               err = std::max(0.0, em);
            }
            else if (eu <= ev)
            {
               tx = px[u];
               ty = py[u];
               tz = pz[u];
               err = std::max(0.0, eu);
            }
            else
            {
               tx = px[v];
               ty = py[v];
               tz = pz[v];
               err = std::max(0.0, ev);
            }
         }
         const double reg = regAlpha * e2 * invDiam2;
         return { err + reg, u, v, ver[u], ver[v], tx, ty, tz };
      };

      std::vector<Cand> heapBuf;
      heapBuf.reserve((size_t)nf * 2);
      for (const auto& sl : eTable)
      {
         if (sl.key == ~0ull)
            continue;
         const int u = (int)(sl.key >> 32), v = (int)(sl.key & 0xffffffffu);
         heapBuf.push_back(evalCand(u, v));
      }
      std::priority_queue<Cand, std::vector<Cand>, std::greater<Cand>> pq(std::greater<Cand>(), std::move(heapBuf));

      int liveVerts = n;
      std::vector<int> nbrU, nbrV;

      while (liveVerts > targetVerts && !pq.empty())
      {
         const Cand c = pq.top();
         pq.pop();
         if (deadV[c.u] || deadV[c.v] || ver[c.u] != c.verU || ver[c.v] != c.verV)
            continue;

         nbrU.clear();
         nbrV.clear();
         int sharedTris = 0;
         for (int f : vTris[c.u])
         {
            if (tris[f].dead)
               continue;
            bool hasV = false;
            for (int k = 0; k < 3; k++)
               if (tris[f].v[k] == c.v)
                  hasV = true;
            if (hasV)
               sharedTris++;
            for (int k = 0; k < 3; k++)
            {
               const int w = tris[f].v[k];
               if (w != c.u && w != c.v)
                  nbrU.push_back(w);
            }
         }
         if (sharedTris == 0)
            continue;
         for (int f : vTris[c.v])
         {
            if (tris[f].dead)
               continue;
            for (int k = 0; k < 3; k++)
            {
               const int w = tris[f].v[k];
               if (w != c.u && w != c.v)
                  nbrV.push_back(w);
            }
         }
         std::sort(nbrU.begin(), nbrU.end());
         nbrU.erase(std::unique(nbrU.begin(), nbrU.end()), nbrU.end());
         std::sort(nbrV.begin(), nbrV.end());
         nbrV.erase(std::unique(nbrV.begin(), nbrV.end()), nbrV.end());
         int commonNbrs = 0;
         size_t iu = 0, iv = 0;
         while (iu < nbrU.size() && iv < nbrV.size())
         {
            if (nbrU[iu] == nbrV[iv])
            {
               commonNbrs++;
               iu++;
               iv++;
            }
            else if (nbrU[iu] < nbrV[iv])
               iu++;
            else
               iv++;
         }
         if (commonNbrs != sharedTris)
            continue;

         bool flips = false;
         auto checkFlips = [&](int movedV) {
            for (int f : vTris[movedV])
            {
               if (tris[f].dead)
                  continue;
               const int a = tris[f].v[0], b = tris[f].v[1], cc = tris[f].v[2];
               if ((a == c.u || b == c.u || cc == c.u) && (a == c.v || b == c.v || cc == c.v))
                  continue;
               const double ox0 = px[a], oy0 = py[a], oz0 = pz[a];
               const double ox1 = px[b], oy1 = py[b], oz1 = pz[b];
               const double ox2 = px[cc], oy2 = py[cc], oz2 = pz[cc];
               const double onx = (oy1 - oy0) * (oz2 - oz0) - (oz1 - oz0) * (oy2 - oy0);
               const double ony = (oz1 - oz0) * (ox2 - ox0) - (ox1 - ox0) * (oz2 - oz0);
               const double onz = (ox1 - ox0) * (oy2 - oy0) - (oy1 - oy0) * (ox2 - ox0);
               const double nx0 = (a == movedV) ? c.tx : ox0, ny0 = (a == movedV) ? c.ty : oy0, nz0 = (a == movedV) ? c.tz : oz0;
               const double nx1 = (b == movedV) ? c.tx : ox1, ny1 = (b == movedV) ? c.ty : oy1, nz1 = (b == movedV) ? c.tz : oz1;
               const double nx2 = (cc == movedV) ? c.tx : ox2, ny2 = (cc == movedV) ? c.ty : oy2, nz2 = (cc == movedV) ? c.tz : oz2;
               const double nnx = (ny1 - ny0) * (nz2 - nz0) - (nz1 - nz0) * (ny2 - ny0);
               const double nny = (nz1 - nz0) * (nx2 - nx0) - (nx1 - nx0) * (nz2 - nz0);
               const double nnz = (nx1 - nx0) * (ny2 - ny0) - (ny1 - ny0) * (nx2 - nx0);
               if (onx * nnx + ony * nny + onz * nnz <= 0.0)
               {
                  flips = true;
                  return;
               }
            }
         };
         checkFlips(c.u);
         if (!flips)
            checkFlips(c.v);
         if (flips)
            continue;

         px[c.u] = c.tx;
         py[c.u] = c.ty;
         pz[c.u] = c.tz;
         Q[c.u].Add(Q[c.v]);
         deadV[c.v] = 1;
         mergedInto[c.v] = c.u;
         ver[c.u]++;
         liveVerts--;

         for (int f : vTris[c.v])
         {
            if (tris[f].dead)
               continue;
            bool hasU = false;
            for (int k = 0; k < 3; k++)
            {
               if (tris[f].v[k] == c.u)
                  hasU = true;
               if (tris[f].v[k] == c.v)
                  tris[f].v[k] = c.u;
            }
            if (hasU)
               tris[f].dead = true;
            else
               vTris[c.u].push_back(f);
         }
         auto& vu = vTris[c.u];
         vu.erase(std::remove_if(vu.begin(), vu.end(), [&](int f) { return tris[f].dead; }), vu.end());

         nbrU.clear();
         for (int f : vu)
            for (int k = 0; k < 3; k++)
            {
               const int w = tris[f].v[k];
               if (w != c.u && !deadV[w])
                  nbrU.push_back(w);
            }
         std::sort(nbrU.begin(), nbrU.end());
         nbrU.erase(std::unique(nbrU.begin(), nbrU.end()), nbrU.end());
         for (int w : nbrU)
            pq.push(evalCand(c.u, w));
      }

      Mesh3 out;
      out.p.reserve((size_t)liveVerts * 3);
      out.tri.reserve(in.tri.size());
      std::vector<int> remap(n, -1);
      for (int i = 0; i < n; i++)
      {
         if (deadV[i])
            continue;
         remap[i] = out.nv();
         out.p.push_back(px[i]);
         out.p.push_back(py[i]);
         out.p.push_back(pz[i]);
      }
      if (remapOut)
         for (int& v : *remapOut)
         {
            int at = v;
            while (at >= 0 && remap[at] < 0)
               at = mergedInto[at];
            v = at < 0 ? -1 : remap[at];
         }
      for (int f = 0; f < nf; f++)
      {
         if (tris[f].dead)
            continue;
         const int a = remap[tris[f].v[0]], b = remap[tris[f].v[1]], c = remap[tris[f].v[2]];
         if (a < 0 || b < 0 || c < 0 || a == b || b == c || a == c)
            continue;
         out.tri.push_back(a);
         out.tri.push_back(b);
         out.tri.push_back(c);
      }
      return out;
   }

   // Implicit QL algorithm with Wilkinson shift for a symmetric tridiagonal matrix.
   // Input: d[0..n-1] diagonal, e[0..n-2] subdiagonal (e resized to n with e[n-1]=0).
   // Output: eigenvalues in d, eigenvectors as columns of row-major Z (n x n).
   void TridiagEigen(std::vector<double>& d, std::vector<double>& e, int n, std::vector<double>& Z)
   {
      Z.assign((size_t)n * n, 0.0);
      for (int i = 0; i < n; i++)
         Z[(size_t)i * n + i] = 1.0;
      if (n <= 1)
         return;
      e.resize(n, 0.0);
      e[n - 1] = 0.0;

      for (int l = 0; l < n; l++)
      {
         int iter = 0;
         for (;;)
         {
            int m = l;
            for (; m < n - 1; m++)
            {
               const double dd = std::fabs(d[m]) + std::fabs(d[m + 1]);
               if (std::fabs(e[m]) <= 1e-15 * dd)
                  break;
            }
            if (m == l || ++iter > 60)
               break;
            double g = (d[l + 1] - d[l]) / (2.0 * e[l]);
            double r = std::hypot(g, 1.0);
            g = d[m] - d[l] + e[l] / (g + (g >= 0.0 ? r : -r));
            double s = 1.0, c = 1.0, p = 0.0;
            for (int i = m - 1; i >= l; i--)
            {
               const double f = s * e[i];
               const double b = c * e[i];
               r = std::hypot(f, g);
               e[i + 1] = r;
               if (r == 0.0)
               {
                  d[i + 1] -= p;
                  e[m] = 0.0;
                  break;
               }
               s = f / r;
               c = g / r;
               g = d[i + 1] - p;
               r = (d[i] - g) * s + 2.0 * c * b;
               p = s * r;
               d[i + 1] = g + p;
               g = c * r - b;
               for (int k = 0; k < n; k++)
               {
                  const double zki1 = Z[(size_t)k * n + (i + 1)];
                  const double zki = Z[(size_t)k * n + i];
                  Z[(size_t)k * n + (i + 1)] = s * zki + c * zki1;
                  Z[(size_t)k * n + i] = c * zki - s * zki1;
               }
            }
            if (r == 0.0 && l < m)
               continue;
            d[l] -= p;
            e[l] = g;
            e[m] = 0.0;
         }
      }
   }

   // Exact skyline LDL^T factorization with Reverse Cuthill-McKee (RCM) bandwidth reduction.
   // Returns false if the skyline envelope exceeds `maxNnz` (e.g. dense non-planar graph),
   // in which case the caller falls back to IC(0)-PCG.
   struct SkylineLDLT
   {
      int n = 0;
      std::vector<int> perm, invPerm, colStart, offset;
      std::vector<double> L, D, invD;

      bool Build(const Csr& K, size_t maxNnz = 2000000)
      {
         n = K.n;
         perm.clear();
         perm.reserve(n);
         std::vector<char> vis(n, 0);
         std::vector<int> deg(n), dist(n, -1), qbuf(n), nbrs;
         for (int i = 0; i < n; i++)
            deg[i] = K.rowStart[i + 1] - K.rowStart[i];

         for (;;)
         {
            int seed = -1, bestDeg = n + 1;
            for (int i = 0; i < n; i++)
               if (!vis[i] && deg[i] < bestDeg)
               {
                  bestDeg = deg[i];
                  seed = i;
               }
            if (seed < 0)
               break;
            // Pseudo-peripheral starting vertex via 2 BFS passes
            for (int pass = 0; pass < 2; pass++)
            {
               std::fill(dist.begin(), dist.end(), -1);
               int qh = 0, qt = 0;
               qbuf[qt++] = seed;
               dist[seed] = 0;
               int farV = seed, farD = 0;
               while (qh < qt)
               {
                  const int u = qbuf[qh++];
                  if (dist[u] > farD || (dist[u] == farD && deg[u] < deg[farV]))
                  {
                     farD = dist[u];
                     farV = u;
                  }
                  for (int k = K.rowStart[u]; k < K.rowStart[u + 1]; k++)
                  {
                     const int v = K.col[k];
                     if (!vis[v] && dist[v] < 0)
                     {
                        dist[v] = dist[u] + 1;
                        qbuf[qt++] = v;
                     }
                  }
               }
               seed = farV;
            }
            int qh = 0, qt = 0;
            qbuf[qt++] = seed;
            vis[seed] = 1;
            while (qh < qt)
            {
               const int u = qbuf[qh++];
               perm.push_back(u);
               nbrs.clear();
               for (int k = K.rowStart[u]; k < K.rowStart[u + 1]; k++)
               {
                  const int v = K.col[k];
                  if (!vis[v])
                  {
                     vis[v] = 1;
                     nbrs.push_back(v);
                  }
               }
               std::sort(nbrs.begin(), nbrs.end(), [&](int a, int b) { return deg[a] < deg[b]; });
               for (int v : nbrs)
                  qbuf[qt++] = v;
            }
         }
         std::reverse(perm.begin(), perm.end());
         invPerm.resize(n);
         for (int i = 0; i < n; i++)
            invPerm[perm[i]] = i;

         colStart.resize(n);
         for (int i = 0; i < n; i++)
         {
            int first = i;
            const int orig = perm[i];
            for (int k = K.rowStart[orig]; k < K.rowStart[orig + 1]; k++)
            {
               const int j = invPerm[K.col[k]];
               if (j < first)
                  first = j;
            }
            colStart[i] = first;
         }
         offset.resize(n + 1, 0);
         size_t totalNnz = 0;
         for (int i = 0; i < n; i++)
         {
            totalNnz += (size_t)(i - colStart[i]);
            if (totalNnz > maxNnz)
               return false;
            offset[i + 1] = (int)totalNnz;
         }

         L.assign(totalNnz, 0.0);
         D.assign(n, 0.0);
         invD.assign(n, 0.0);
         for (int i = 0; i < n; i++)
         {
            const int orig = perm[i], f = colStart[i], off = offset[i];
            for (int k = K.rowStart[orig]; k < K.rowStart[orig + 1]; k++)
            {
               const int j = invPerm[K.col[k]];
               if (j == i)
                  D[i] = K.val[k];
               else if (j < i)
                  L[off + (j - f)] = K.val[k];
            }
         }
         // In-place row-wise skyline LDL^T factorization
         for (int i = 0; i < n; i++)
         {
            const int fi = colStart[i], offI = offset[i];
            double di = D[i];
            for (int j = fi; j < i; j++)
            {
               const int fj = colStart[j];
               const int k0 = std::max(fi, fj);
               const int offJ = offset[j];
               double s = L[offI + (j - fi)];
               const double* li = &L[offI + (k0 - fi)];
               const double* lj = &L[offJ + (k0 - fj)];
               const int len = j - k0;
               for (int t = 0; t < len; t++)
                  s -= li[t] * lj[t];
               L[offI + (j - fi)] = s;
            }
            for (int j = fi; j < i; j++)
            {
               const double lij_dj = L[offI + (j - fi)];
               const double lij = lij_dj * invD[j];
               di -= lij_dj * lij;
               L[offI + (j - fi)] = lij;
            }
            D[i] = std::max(di, 1e-18);
            invD[i] = 1.0 / D[i];
         }
         return true;
      }

      void Solve(const double* b, double* x, std::vector<double>& tmp) const
      {
         tmp.resize(n);
         for (int i = 0; i < n; i++)
            tmp[i] = b[perm[i]];
         for (int i = 0; i < n; i++)
         {
            const int fi = colStart[i], len = i - fi;
            const double* li = &L[offset[i]];
            const double* y = &tmp[fi];
            double s = tmp[i];
            for (int t = 0; t < len; t++)
               s -= li[t] * y[t];
            tmp[i] = s;
         }
         for (int i = 0; i < n; i++)
            tmp[i] *= invD[i];
         for (int i = n - 1; i >= 0; i--)
         {
            const double wi = tmp[i];
            const int fi = colStart[i], len = i - fi;
            const double* li = &L[offset[i]];
            double* y = &tmp[fi];
            for (int t = 0; t < len; t++)
               y[t] -= li[t] * wi;
         }
         for (int i = 0; i < n; i++)
            x[perm[i]] = tmp[i];
      }
   };

   // Zero-fill Incomplete Cholesky IC(0) fallback for symmetric M-matrix K.
   // Guaranteed breakdown-free (Meijerink & van der Vorst 1977).
   struct IC0
   {
      int n = 0;
      std::vector<int> rowStart, col, uRowStart, uCol;
      std::vector<double> val, invDiag, uVal;

      void Build(const Csr& K)
      {
         n = K.n;
         rowStart.assign(n + 1, 0);
         col.clear();
         val.clear();
         for (int i = 0; i < n; i++)
         {
            for (int k = K.rowStart[i]; k < K.rowStart[i + 1]; k++)
            {
               if (K.col[k] <= i)
               {
                  col.push_back(K.col[k]);
                  val.push_back(K.val[k]);
               }
            }
            rowStart[i + 1] = (int)col.size();
         }
         invDiag.resize(n);
         for (int i = 0; i < n; i++)
         {
            const int rBeg = rowStart[i], rEnd = rowStart[i + 1];
            for (int k = rBeg; k < rEnd - 1; k++)
            {
               const int j = col[k];
               double s = val[k];
               int pi = rBeg, pj = rowStart[j];
               const int pjEnd = rowStart[j + 1] - 1;
               while (pi < k && pj < pjEnd)
               {
                  const int ci = col[pi], cj = col[pj];
                  if (ci == cj)
                  {
                     s -= val[pi] * val[pj];
                     pi++;
                     pj++;
                  }
                  else if (ci < cj)
                     pi++;
                  else
                     pj++;
               }
               val[k] = s * invDiag[j];
            }
            double d = val[rEnd - 1];
            for (int k = rBeg; k < rEnd - 1; k++)
               d -= val[k] * val[k];
            const double diag = std::sqrt(std::max(d, 1e-18));
            val[rEnd - 1] = diag;
            invDiag[i] = 1.0 / diag;
         }
         uRowStart.assign(n + 1, 0);
         for (int i = 0; i < n; i++)
            for (int k = rowStart[i]; k < rowStart[i + 1] - 1; k++)
               uRowStart[col[k] + 1]++;
         for (int i = 0; i < n; i++)
            uRowStart[i + 1] += uRowStart[i];
         uCol.resize(uRowStart[n]);
         uVal.resize(uRowStart[n]);
         std::vector<int> cur = uRowStart;
         for (int i = 0; i < n; i++)
            for (int k = rowStart[i]; k < rowStart[i + 1] - 1; k++)
            {
               const int dst = cur[col[k]]++;
               uCol[dst] = i;
               uVal[dst] = val[k];
            }
      }

      void Apply(const double* r, double* z) const
      {
         for (int i = 0; i < n; i++)
         {
            double s = r[i];
            const int beg = rowStart[i], end = rowStart[i + 1] - 1;
            for (int k = beg; k < end; k++)
               s -= val[k] * z[col[k]];
            z[i] = s * invDiag[i];
         }
         for (int i = n - 1; i >= 0; i--)
         {
            double s = z[i];
            const int beg = uRowStart[i], end = uRowStart[i + 1];
            for (int k = beg; k < end; k++)
               s -= uVal[k] * z[uCol[k]];
            z[i] = s * invDiag[i];
         }
      }
   };

   // Eigen-solve of an assembled operator (edge list `edges`, lumped mass `mass`) on the welded/size-capped
   // vertex set `m`. If `mergeByMax` is true (point clouds), duplicate (u,v) weights combine via max;
   // otherwise (meshes/curves) they sum.
   // Dense helpers for ModalTracker's small problem.
   // Dense symmetric eigen-decomposition by cyclic Jacobi. a is n x n
   // row-major (destroyed); eigenvalues to w, eigenvectors as columns of v.
   void JacobiEigen(std::vector<double>& a, int n, std::vector<double>& w, std::vector<double>& v)
   {
      v.assign((size_t)n * n, 0.0);
      for (int i = 0; i < n; i++)
         v[(size_t)i * n + i] = 1.0;
      for (int sweep = 0; sweep < 60; sweep++)
      {
         double off = 0.0;
         for (int i = 0; i < n; i++)
            for (int j = i + 1; j < n; j++)
               off += a[(size_t)i * n + j] * a[(size_t)i * n + j];
         if (off < 1e-26)
            break;
         for (int p = 0; p < n - 1; p++)
            for (int q = p + 1; q < n; q++)
            {
               const double apq = a[(size_t)p * n + q];
               if (std::fabs(apq) < 1e-300)
                  continue;
               const double theta = (a[(size_t)q * n + q] - a[(size_t)p * n + p]) / (2.0 * apq);
               const double t = (theta >= 0 ? 1.0 : -1.0) / (std::fabs(theta) + std::sqrt(theta * theta + 1.0));
               const double c = 1.0 / std::sqrt(t * t + 1.0), s = t * c;
               for (int k = 0; k < n; k++)
               {
                  const double akp = a[(size_t)k * n + p], akq = a[(size_t)k * n + q];
                  a[(size_t)k * n + p] = c * akp - s * akq;
                  a[(size_t)k * n + q] = s * akp + c * akq;
               }
               for (int k = 0; k < n; k++)
               {
                  const double apk = a[(size_t)p * n + k], aqk = a[(size_t)q * n + k];
                  a[(size_t)p * n + k] = c * apk - s * aqk;
                  a[(size_t)q * n + k] = s * apk + c * aqk;
               }
               for (int k = 0; k < n; k++)
               {
                  const double vkp = v[(size_t)k * n + p], vkq = v[(size_t)k * n + q];
                  v[(size_t)k * n + p] = c * vkp - s * vkq;
                  v[(size_t)k * n + q] = s * vkp + c * vkq;
               }
            }
      }
      w.resize(n);
      for (int i = 0; i < n; i++)
         w[i] = a[(size_t)i * n + i];
   }

   // Generalised small problem A x = lambda B x (B SPD). Ascending order;
   // x columns are B-orthonormal. Returns false if B is not SPD.
   bool SmallGeneralisedEigen(const std::vector<double>& A, const std::vector<double>& B, int n,
                              std::vector<double>& lam, std::vector<double>& X)
   {
      // B = L L^T.
      std::vector<double> L((size_t)n * n, 0.0);
      for (int i = 0; i < n; i++)
         for (int j = 0; j <= i; j++)
         {
            double s = B[(size_t)i * n + j];
            for (int k = 0; k < j; k++)
               s -= L[(size_t)i * n + k] * L[(size_t)j * n + k];
            if (i == j)
            {
               if (s <= 1e-14)
                  return false;
               L[(size_t)i * n + i] = std::sqrt(s);
            }
            else
               L[(size_t)i * n + j] = s / L[(size_t)j * n + j];
         }
      // C = L^-1 A L^-T.
      std::vector<double> T((size_t)n * n), C((size_t)n * n);
      for (int col = 0; col < n; col++) // T = L^-1 A, column by column
         for (int i = 0; i < n; i++)
         {
            double s = A[(size_t)i * n + col];
            for (int k = 0; k < i; k++)
               s -= L[(size_t)i * n + k] * T[(size_t)k * n + col];
            T[(size_t)i * n + col] = s / L[(size_t)i * n + i];
         }
      for (int row = 0; row < n; row++) // C = T L^-T, row by row
         for (int i = 0; i < n; i++)
         {
            double s = T[(size_t)row * n + i];
            for (int k = 0; k < i; k++)
               s -= L[(size_t)i * n + k] * C[(size_t)row * n + k];
            C[(size_t)row * n + i] = s / L[(size_t)i * n + i];
         }
      for (int i = 0; i < n; i++) // symmetrise
         for (int j = i + 1; j < n; j++)
            C[(size_t)i * n + j] = C[(size_t)j * n + i] = 0.5 * (C[(size_t)i * n + j] + C[(size_t)j * n + i]);
      std::vector<double> w, V;
      JacobiEigen(C, n, w, V);
      std::vector<int> order(n);
      for (int i = 0; i < n; i++)
         order[i] = i;
      std::sort(order.begin(), order.end(), [&](int a, int b) { return w[a] < w[b]; });
      lam.resize(n);
      X.assign((size_t)n * n, 0.0);
      for (int c = 0; c < n; c++)
      {
         const int src = order[c];
         lam[c] = w[src];
         // x = L^-T y
         for (int i = n - 1; i >= 0; i--)
         {
            double s = V[(size_t)i * n + src];
            for (int k = i + 1; k < n; k++)
               s -= L[(size_t)k * n + i] * X[(size_t)k * n + c];
            X[(size_t)i * n + c] = s / L[(size_t)i * n + i];
         }
      }
      return true;
   }

void BuildStiffness(const std::vector<std::unordered_map<int, double>>& w, Csr& S)
{
   const int n = (int)w.size();
   S.n = n;
   S.rowStart.assign(n + 1, 0);
   S.col.clear();
   S.val.clear();
   for (int i = 0; i < n; i++)
   {
      double diag = 0.0;
      std::vector<std::pair<int, double>> row;
      for (const auto& kv : w[i])
      {
         const double wt = std::max(kv.second, 0.0); // keep it an M-matrix on obtuse triangles
         if (wt <= 0.0)
            continue;
         row.emplace_back(kv.first, -wt);
         diag += wt;
      }
      row.emplace_back(i, diag);
      std::sort(row.begin(), row.end());
      for (const auto& e : row)
      {
         S.col.push_back(e.first);
         S.val.push_back(e.second);
      }
      S.rowStart[i + 1] = (int)S.col.size();
   }
}

// Cotangent stiffness weights and lumped (vertex-area) mass of a triangle set.
void CotWeights(const Mesh3& m, std::vector<std::unordered_map<int, double>>& w, std::vector<double>& mass)
{
   const int n = m.nv();
   w.assign(n, {});
   mass.assign(n, 0.0);
   auto P = [&](int v, int a) { return m.p[3 * v + a]; };
   for (size_t t = 0; t + 2 < m.tri.size(); t += 3)
   {
      const int idx[3] = { m.tri[t], m.tri[t + 1], m.tri[t + 2] };
      auto cross = [](const double* a, const double* b, double* o) {
         o[0] = a[1] * b[2] - a[2] * b[1];
         o[1] = a[2] * b[0] - a[0] * b[2];
         o[2] = a[0] * b[1] - a[1] * b[0];
      };
      double cr[3];
      const double ab[3] = { P(idx[1], 0) - P(idx[0], 0), P(idx[1], 1) - P(idx[0], 1), P(idx[1], 2) - P(idx[0], 2) };
      const double ac[3] = { P(idx[2], 0) - P(idx[0], 0), P(idx[2], 1) - P(idx[0], 1), P(idx[2], 2) - P(idx[0], 2) };
      cross(ab, ac, cr);
      const double area2 = std::sqrt(cr[0] * cr[0] + cr[1] * cr[1] + cr[2] * cr[2]);
      if (area2 < 1e-18)
         continue;
      for (int k = 0; k < 3; k++)
      {
         // cot at corner k = dot(u, v) / |u x v|, u,v the two edges meeting at k.
         const int i = idx[(k + 1) % 3], j = idx[(k + 2) % 3];
         double u[3], vv[3];
         for (int a = 0; a < 3; a++)
         {
            u[a] = P(i, a) - P(idx[k], a);
            vv[a] = P(j, a) - P(idx[k], a);
         }
         const double dot = u[0] * vv[0] + u[1] * vv[1] + u[2] * vv[2];
         const double wgt = 0.5 * dot / area2 * 2.0 * 0.5; // 0.5 * cot, cot = dot / area2
         w[i][j] += wgt;
         w[j][i] += wgt;
         mass[idx[k]] += area2 * 0.5 / 3.0;
      }
   }
}

   Modes SolveOperator(const Mesh3& m, std::vector<Edge>& edges, const std::vector<double>& mass, bool mergeByMax,
                       double diam, const double ext[3], int maxModes, Modes result, Basis* basis = nullptr)
   {
      const int n = m.nv();
      auto P = [&](int v, int a) { return m.p[3 * v + a]; };

      std::vector<double> mDiag(n), sqrtM(n);
      double totalMass = 0.0;
      for (int i = 0; i < n; i++)
      {
         mDiag[i] = std::max(mass[i], 1e-12);
         sqrtM[i] = std::sqrt(mDiag[i]);
         totalMass += mDiag[i];
      }

      const double sigma = 0.3 * std::pow(3.14159265358979 / diam, 2.0);
      std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) {
         return a.u != b.u ? a.u < b.u : a.v < b.v;
      });

      // Assemble shifted SPD M-matrix K = S + sigma * M directly into CSR.
      Csr K;
      K.n = n;
      K.rowStart.assign(n + 1, 0);
      K.col.reserve(edges.size() / 2 + (size_t)n);
      K.val.reserve(edges.size() / 2 + (size_t)n);
      size_t ei = 0;
      for (int i = 0; i < n; i++)
      {
         double diag = sigma * mDiag[i];
         int diagPos = -1;
         while (ei < edges.size() && edges[ei].u == i)
         {
            const int v = edges[ei].v;
            double wAcc = edges[ei].w;
            ei++;
            while (ei < edges.size() && edges[ei].u == i && edges[ei].v == v)
            {
               wAcc = mergeByMax ? std::max(wAcc, edges[ei].w) : (wAcc + edges[ei].w);
               ei++;
            }
            const double wt = std::max(wAcc, 0.0); // keep an M-matrix on obtuse triangles
            if (wt <= 0.0 || v == i)
               continue;
            if (diagPos < 0 && v > i)
            {
               diagPos = (int)K.col.size();
               K.col.push_back(i);
               K.val.push_back(0.0);
            }
            K.col.push_back(v);
            K.val.push_back(-wt);
            diag += wt;
         }
         if (diagPos < 0)
         {
            K.col.push_back(i);
            K.val.push_back(diag);
         }
         else
         {
            K.val[diagPos] = diag;
         }
         K.rowStart[i + 1] = (int)K.col.size();
      }

      // Connected components -> exact O(n) deflation of all zero rigid-translation modes.
      std::vector<int> comp(n, -1);
      std::vector<double> invCompMass;
      std::vector<int> stack;
      for (int s0 = 0; s0 < n; s0++)
      {
         if (comp[s0] >= 0)
            continue;
         const int cid = (int)invCompMass.size();
         double cm = 0.0;
         stack.push_back(s0);
         comp[s0] = cid;
         while (!stack.empty())
         {
            const int v = stack.back();
            stack.pop_back();
            cm += mDiag[v];
            for (int k = K.rowStart[v]; k < K.rowStart[v + 1]; k++)
            {
               const int nb = K.col[k];
               if (comp[nb] < 0)
               {
                  comp[nb] = cid;
                  stack.push_back(nb);
               }
            }
         }
         invCompMass.push_back(1.0 / std::max(cm, 1e-30));
      }
      const int numComp = (int)invCompMass.size();
      const int nonZeroDim = n - numComp;
      if (nonZeroDim < 1)
         return result;
      const int want = std::min(maxModes, nonZeroDim);

      std::vector<double> compDot(numComp);
      auto Deflate = [&](double* v) {
         std::fill(compDot.begin(), compDot.end(), 0.0);
         for (int i = 0; i < n; i++)
            compDot[comp[i]] += sqrtM[i] * v[i];
         for (int c = 0; c < numComp; c++)
            compDot[c] *= invCompMass[c];
         for (int i = 0; i < n; i++)
            v[i] -= compDot[comp[i]] * sqrtM[i];
      };

      // Factor K = P^T L D L^T P via RCM Skyline LDL^T; fall back to IC(0)-PCG if envelope is too wide.
      SkylineLDLT ldlt;
      const bool useDirect = ldlt.Build(K, 2000000);
      IC0 ic0;
      std::vector<double> pcgR, pcgZ, pcgD, pcgKd;
      if (!useDirect)
      {
         ic0.Build(K);
         pcgR.resize(n);
         pcgZ.resize(n);
         pcgD.resize(n);
         pcgKd.resize(n);
      }
      std::vector<double> solveTmp(n);

      auto SolveK = [&](const double* b, double* x) {
         if (useDirect)
         {
            ldlt.Solve(b, x, solveTmp);
            return;
         }
         double bn = 0.0;
         for (int i = 0; i < n; i++)
         {
            x[i] = 0.0;
            pcgR[i] = b[i];
            bn += b[i] * b[i];
         }
         ic0.Apply(pcgR.data(), pcgZ.data());
         double rz = 0.0;
         for (int i = 0; i < n; i++)
         {
            pcgD[i] = pcgZ[i];
            rz += pcgR[i] * pcgZ[i];
         }
         const double tol = 1e-16 * std::max(bn, 1e-30);
         for (int it = 0; it < 400; it++)
         {
            double rr = 0.0;
            for (int i = 0; i < n; i++)
               rr += pcgR[i] * pcgR[i];
            if (rr < tol)
               break;
            K.Mul(pcgD.data(), pcgKd.data());
            double dKd = 0.0;
            for (int i = 0; i < n; i++)
               dKd += pcgD[i] * pcgKd[i];
            if (dKd <= 0.0)
               break;
            const double a = rz / dKd;
            for (int i = 0; i < n; i++)
            {
               x[i] += a * pcgD[i];
               pcgR[i] -= a * pcgKd[i];
            }
            ic0.Apply(pcgR.data(), pcgZ.data());
            double rzNew = 0.0;
            for (int i = 0; i < n; i++)
               rzNew += pcgR[i] * pcgZ[i];
            const double betaP = rzNew / rz;
            rz = rzNew;
            for (int i = 0; i < n; i++)
               pcgD[i] = pcgZ[i] + betaP * pcgD[i];
         }
      };

      // Adaptive Shift-Invert Lanczos on T = M^{1/2} K^{-1} M^{1/2} (Euclidean inner product)
      // with 2-pass 4-column-unrolled Classical Gram-Schmidt (CGS2) reorthogonalization.
      const int mMax = std::min(nonZeroDim, std::max(4 * want + 16, 128));
      const int mInit = std::min(mMax, std::max(2 * want + 16, 40));

      std::vector<double> Q((size_t)mMax * n, 0.0);
      std::vector<double> rhs(n), w(n), alpha(mMax, 0.0), beta(mMax, 0.0), h(mMax, 0.0);

      uint32_t seed = 12345u;
      auto InitRandomUnit = [&](double* dst, int orthoCols) -> bool {
         for (int attempt = 0; attempt < 4; attempt++)
         {
            for (int i = 0; i < n; i++)
            {
               seed = seed * 1664525u + 1013904223u;
               dst[i] = ((double)(seed >> 8) / 16777216.0) - 0.5;
            }
            Deflate(dst);
            for (int pass = 0; pass < 2; pass++)
            {
               for (int k = 0; k < orthoCols; k++)
               {
                  const double* qk = &Q[(size_t)k * n];
                  double s = 0.0;
                  for (int i = 0; i < n; i++)
                     s += qk[i] * dst[i];
                  for (int i = 0; i < n; i++)
                     dst[i] -= s * qk[i];
               }
            }
            double nrmSq = 0.0;
            for (int i = 0; i < n; i++)
               nrmSq += dst[i] * dst[i];
            if (nrmSq > 1e-24)
            {
               const double invN = 1.0 / std::sqrt(nrmSq);
               for (int i = 0; i < n; i++)
                  dst[i] *= invN;
               return true;
            }
         }
         return false;
      };

      if (!InitRandomUnit(Q.data(), 0))
         return result;

      int curM = 0;
      int nextCheck = mInit;
      std::vector<double> dTri, eTri, Z;
      std::vector<int> order;

      for (int j = 0; j < mMax; j++)
      {
         const double* qj = &Q[(size_t)j * n];
         for (int i = 0; i < n; i++)
            rhs[i] = sqrtM[i] * qj[i];
         SolveK(rhs.data(), w.data());
         for (int i = 0; i < n; i++)
            w[i] *= sqrtM[i];
         Deflate(w.data());

         if (j > 0)
         {
            const double* qprev = &Q[(size_t)(j - 1) * n];
            const double bj = beta[j - 1];
            for (int i = 0; i < n; i++)
               w[i] -= bj * qprev[i];
         }
         double aj = 0.0;
         for (int i = 0; i < n; i++)
            aj += qj[i] * w[i];
         alpha[j] = aj;
         for (int i = 0; i < n; i++)
            w[i] -= aj * qj[i];

         // 2-pass Classical Gram-Schmidt (CGS2), 4-column unrolled
         for (int pass = 0; pass < 2; pass++)
         {
            int k = 0;
            for (; k + 3 <= j; k += 4)
            {
               const double* q0 = &Q[(size_t)k * n];
               const double* q1 = &Q[(size_t)(k + 1) * n];
               const double* q2 = &Q[(size_t)(k + 2) * n];
               const double* q3 = &Q[(size_t)(k + 3) * n];
               double s0 = 0.0, s1 = 0.0, s2 = 0.0, s3 = 0.0;
               for (int i = 0; i < n; i++)
               {
                  const double wi = w[i];
                  s0 += q0[i] * wi;
                  s1 += q1[i] * wi;
                  s2 += q2[i] * wi;
                  s3 += q3[i] * wi;
               }
               h[k] = s0;
               h[k + 1] = s1;
               h[k + 2] = s2;
               h[k + 3] = s3;
            }
            for (; k <= j; k++)
            {
               const double* qk = &Q[(size_t)k * n];
               double s = 0.0;
               for (int i = 0; i < n; i++)
                  s += qk[i] * w[i];
               h[k] = s;
            }
            k = 0;
            for (; k + 3 <= j; k += 4)
            {
               const double* q0 = &Q[(size_t)k * n];
               const double* q1 = &Q[(size_t)(k + 1) * n];
               const double* q2 = &Q[(size_t)(k + 2) * n];
               const double* q3 = &Q[(size_t)(k + 3) * n];
               const double s0 = h[k], s1 = h[k + 1], s2 = h[k + 2], s3 = h[k + 3];
               for (int i = 0; i < n; i++)
                  w[i] -= s0 * q0[i] + s1 * q1[i] + s2 * q2[i] + s3 * q3[i];
            }
            for (; k <= j; k++)
            {
               const double* qk = &Q[(size_t)k * n];
               const double s = h[k];
               for (int i = 0; i < n; i++)
                  w[i] -= s * qk[i];
            }
         }

         double bSq = 0.0;
         for (int i = 0; i < n; i++)
            bSq += w[i] * w[i];
         const double b = std::sqrt(bSq);
         beta[j] = b;
         curM = j + 1;

         if (j + 1 < mMax)
         {
            double* qn = &Q[(size_t)(j + 1) * n];
            if (b < 1e-12)
            {
               beta[j] = 0.0;
               if (!InitRandomUnit(qn, j + 1))
                  break;
            }
            else
            {
               const double invB = 1.0 / b;
               for (int i = 0; i < n; i++)
                  qn[i] = w[i] * invB;
            }
         }

         // Check Ritz convergence at checkpoints via exact Paige residual |beta_j * Z[j, c]| / mu_c
         if (curM == nextCheck || curM == mMax)
         {
            dTri.assign(alpha.begin(), alpha.begin() + curM);
            eTri.assign(beta.begin(), beta.begin() + curM);
            eTri[curM - 1] = 0.0;
            TridiagEigen(dTri, eTri, curM, Z);

            order.resize(curM);
            std::iota(order.begin(), order.end(), 0);
            // Largest mu = smallest lambda = 1/mu - sigma
            std::sort(order.begin(), order.end(), [&](int a, int bIdx) { return dTri[a] > dTri[bIdx]; });

            if (curM == mMax)
               break;

            bool converged = true;
            const int checkCnt = std::min(want, curM);
            for (int c = 0; c < checkCnt; c++)
            {
               const int idx = order[c];
               const double mu = dTri[idx];
               if (mu <= 1e-14)
               {
                  converged = false;
                  break;
               }
               const double resid = std::fabs(beta[curM - 1] * Z[(size_t)(curM - 1) * curM + idx]) / mu;
               if (resid > 1e-4)
               {
                  converged = false;
                  break;
               }
            }
            if (converged)
               break;
            nextCheck = std::min(mMax, curM + 16);
         }
      }

      if (curM < 1)
         return result;

      // Ensure eigendecomposition is up to date if invariant subspace breakdown exited early.
      if ((int)order.size() != curM)
      {
         dTri.assign(alpha.begin(), alpha.begin() + curM);
         eTri.assign(beta.begin(), beta.begin() + curM);
         eTri[curM - 1] = 0.0;
         TridiagEigen(dTri, eTri, curM, Z);
         order.resize(curM);
         std::iota(order.begin(), order.end(), 0);
         std::sort(order.begin(), order.end(), [&](int a, int bIdx) { return dTri[a] > dTri[bIdx]; });
      }

      // Filter positive non-zero modes.
      const double zeroTol = 1e-5 * std::pow(3.14159265358979 / diam, 2.0);
      std::vector<int> keep;
      std::vector<double> keepLam;
      keep.reserve(want);
      keepLam.reserve(want);
      for (int c = 0; c < curM && (int)keep.size() < want; c++)
      {
         const int idx = order[c];
         if (dTri[idx] <= 1e-14)
            continue;
         const double lam = 1.0 / dTri[idx] - sigma;
         if (lam >= zeroTol)
         {
            keep.push_back(idx);
            keepLam.push_back(lam);
         }
      }
      const int count = (int)keep.size();
      if (count < 1)
         return result;

      // Order of vertices along the longest bounding-box axis, for the pickup points.
      int axis = 0;
      for (int a = 1; a < 3; a++)
         if (ext[a] > ext[axis])
            axis = a;
      std::vector<int> byAxis(n);
      std::iota(byAxis.begin(), byAxis.end(), 0);
      std::sort(byAxis.begin(), byAxis.end(), [&](int a, int b) { return P(a, axis) < P(b, axis); });

      int pickVtx[kPickPoints];
      double pickScale[kPickPoints];
      const double sqrtTotalMass = std::sqrt(totalMass);
      for (int k = 0; k < kPickPoints; k++)
      {
         const int vtx = byAxis[std::min(n - 1, (int)(((double)k + 0.5) / kPickPoints * n))];
         pickVtx[k] = vtx;
         // psi = M^{1/2} phi has ||psi||_2 = 1 => phi^T M phi = 1 => RMS = 1 / sqrt(totalMass)
         // => phi[vtx] / RMS = psi[vtx] * sqrt(totalMass / mDiag[vtx])
         pickScale[k] = sqrtTotalMass / sqrtM[vtx];
      }

      result.count = count;
      for (int c = 0; c < count; c++)
      {
         const int src = keep[c];
         result.lambda[c] = (float)keepLam[c];
         for (int k = 0; k < kPickPoints; k++)
         {
            const int vtx = pickVtx[k];
            double val = 0.0;
            for (int j = 0; j < curM; j++)
               val += Q[(size_t)j * n + vtx] * Z[(size_t)j * curM + src];
            result.shape[c][k] = (float)(val * pickScale[k]);
         }
      }
      result.valid = true;
      if (basis)
      {
         // The tracker's space: one constant per connected part, then up to kMaxSlots Ritz vectors, the sounding
         // ones first. All M-orthonormal.
         std::vector<int> span;
         for (int c = 0; c < curM && (int)span.size() < kMaxSlots; c++)
            if (dTri[order[c]] > 1e-14 && 1.0 / dTri[order[c]] - sigma >= zeroTol)
               span.push_back(order[c]);
         const int columns = numComp + (int)span.size();
         basis->solverVertices = n;
         basis->columns = columns;
         basis->firstMode = numComp;
         basis->triangles = m.tri;
         basis->vectors.assign((size_t)n * columns, 0.0);
         for (int i = 0; i < n; i++)
            basis->vectors[(size_t)comp[i] * n + i] = std::sqrt(invCompMass[comp[i]]);
         for (size_t s = 0; s < span.size(); s++)
         {
            double* v = basis->vectors.data() + (numComp + s) * (size_t)n;
            for (int j = 0; j < curM; j++)
            {
               const double z = Z[(size_t)j * curM + span[s]];
               for (int i = 0; i < n; i++)
                  v[i] += Q[(size_t)j * n + i] * z;
            }
            for (int i = 0; i < n; i++)
               v[i] /= sqrtM[i];
         }
         // Each pick point as a raw vertex, so it stays glued to the same spot of the surface as the shape moves.
         std::vector<int> rawOf(n, -1);
         for (size_t r = 0; r < basis->remap.size(); r++)
            if (rawOf[basis->remap[r]] < 0)
               rawOf[basis->remap[r]] = (int)r;
         for (int k = 0; k < kPickPoints; k++)
            basis->pickVertex[k] = std::max(0, rawOf[pickVtx[k]]);
         basis->valid = true;
      }
      return result;
   }
} // namespace

bool SmallEigen(const std::vector<double>& A, const std::vector<double>& B, int n, std::vector<double>& lambda,
                std::vector<double>& X)
{
   return SmallGeneralisedEigen(A, B, n, lambda, X);
}

bool Assemble(const Basis& basis, const float* positions, Operator& out)
{
   Mesh3 m;
   const int n = basis.solverVertices;
   m.p.assign((size_t)n * 3, 0.0);
   std::vector<int> count(n, 0);
   for (int r = 0; r < basis.rawVertices; r++)
   {
      const int v = basis.remap[r];
      count[v]++;
      for (int a = 0; a < 3; a++)
      {
         if (!std::isfinite(positions[3 * r + a]))
            return false;
         m.p[3 * v + a] += positions[3 * r + a];
      }
   }
   double lo[3] = { 1e30, 1e30, 1e30 }, hi[3] = { -1e30, -1e30, -1e30 };
   for (int v = 0; v < n; v++)
      for (int a = 0; a < 3; a++)
      {
         m.p[3 * v + a] /= std::max(count[v], 1);
         m.p[3 * v + a] += basis.offset[3 * v + a];
         lo[a] = std::min(lo[a], m.p[3 * v + a]);
         hi[a] = std::max(hi[a], m.p[3 * v + a]);
      }
   double d2 = 0.0;
   for (int a = 0; a < 3; a++)
      d2 += (hi[a] - lo[a]) * (hi[a] - lo[a]);
   out.diameter = std::sqrt(d2);
   if (!(out.diameter > 1e-9))
      return false;
   m.tri = basis.triangles;
   std::vector<std::unordered_map<int, double>> w;
   CotWeights(m, w, out.mass);
   for (double& v : out.mass)
      v = std::max(v, 1e-12);
   Csr S;
   BuildStiffness(w, S);
   out.rowStart = std::move(S.rowStart);
   out.col = std::move(S.col);
   out.val = std::move(S.val);
   return true;
}


Modes Solve(const float* positions, int numVertices, const uint32_t* indices, int numIndices, int maxModes, int vertexCap,
            Basis* basis)
{
   if (basis)
      *basis = Basis();
   Modes result;
   maxModes = std::clamp(maxModes, 1, kMaxModes);
   if (!positions || !indices || numVertices < 4 || numIndices < 3)
      return result;

   Mesh3 raw;
   raw.p.resize((size_t)numVertices * 3);
   double lo[3] = { 1e30, 1e30, 1e30 }, hi[3] = { -1e30, -1e30, -1e30 };
   for (int v = 0; v < numVertices; v++)
      for (int a = 0; a < 3; a++)
      {
         const double x = positions[3 * v + a];
         if (!std::isfinite(x))
            return result;
         raw.p[3 * v + a] = x;
         lo[a] = std::min(lo[a], x);
         hi[a] = std::max(hi[a], x);
      }
   raw.tri.reserve((size_t)numIndices);
   for (int t = 0; t + 2 < numIndices; t += 3)
   {
      const uint32_t a = indices[t], b = indices[t + 1], c = indices[t + 2];
      if ((int)a >= numVertices || (int)b >= numVertices || (int)c >= numVertices)
         continue;
      raw.tri.push_back((int)a);
      raw.tri.push_back((int)b);
      raw.tri.push_back((int)c);
   }
   const double ext[3] = { hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2] };
   const double diam = std::sqrt(ext[0] * ext[0] + ext[1] * ext[1] + ext[2] * ext[2]);
   if (!(diam > 1e-9))
      return result;

   // 1. Weld coincident vertices (flat-shaded meshes duplicate them per face).
   std::vector<int>* remap = basis ? &basis->remap : nullptr;
   Mesh3 m = Cluster(raw, diam * 1e-5, lo, remap);
   result.weldedVertices = m.nv();
   // 2. Size cap: edge-length-regularized QEM decimation preserves thin shells,
   //    free boundaries, and FEM triangle quality; pre-cluster only extreme (>8x) scans,
   //    and fall back to Cluster if disconnected/non-manifold topology stalls QEM.
   if (m.nv() > vertexCap)
   {
      if (m.nv() > vertexCap * 8)
      {
         double cell = diam / std::cbrt((double)(vertexCap * 4)) * 0.5;
         for (int it = 0; it < 20 && m.nv() > vertexCap * 4; it++)
         {
            m = Cluster(m, cell, lo, remap);
            cell *= 1.25;
         }
      }
      if (m.nv() > vertexCap && m.tri.size() >= 12)
         m = DecimateQem(m, vertexCap, diam, 1e-2, remap);
      if (m.nv() > vertexCap)
      {
         double cell = diam / std::cbrt((double)vertexCap) * 0.5;
         for (int it = 0; it < 40 && m.nv() > vertexCap; it++)
         {
            m = Cluster(m, cell, lo, remap);
            cell *= 1.25;
         }
      }
   }
   const int n = m.nv();
   result.solverVertices = n;
   if (n < 8 || m.tri.size() < 3)
      return result;

   // 3. Cotangent stiffness and lumped mass.
   std::vector<Edge> edges;
   edges.reserve(m.tri.size() * 2);
   std::vector<double> mass(n, 0.0);
   auto P = [&](int v, int a) { return m.p[3 * v + a]; };
   for (size_t t = 0; t + 2 < m.tri.size(); t += 3)
   {
      const int idx[3] = { m.tri[t], m.tri[t + 1], m.tri[t + 2] };
      const double ab[3] = { P(idx[1], 0) - P(idx[0], 0), P(idx[1], 1) - P(idx[0], 1), P(idx[1], 2) - P(idx[0], 2) };
      const double ac[3] = { P(idx[2], 0) - P(idx[0], 0), P(idx[2], 1) - P(idx[0], 1), P(idx[2], 2) - P(idx[0], 2) };
      const double cr[3] = { ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2],
                             ab[0] * ac[1] - ab[1] * ac[0] };
      const double area2 = std::sqrt(cr[0] * cr[0] + cr[1] * cr[1] + cr[2] * cr[2]);
      if (area2 < 1e-18)
         continue;
      const double invArea2 = 0.5 / area2;
      const double mTri = area2 * (0.5 / 3.0);
      for (int k = 0; k < 3; k++)
      {
         // cot at corner k = dot(u, v) / |u x v|, u,v the two edges meeting at k.
         const int i = idx[(k + 1) % 3], j = idx[(k + 2) % 3];
         const double dot = (P(i, 0) - P(idx[k], 0)) * (P(j, 0) - P(idx[k], 0)) +
                            (P(i, 1) - P(idx[k], 1)) * (P(j, 1) - P(idx[k], 1)) +
                            (P(i, 2) - P(idx[k], 2)) * (P(j, 2) - P(idx[k], 2));
         const double wgt = dot * invArea2;
         edges.push_back({ i, j, wgt });
         edges.push_back({ j, i, wgt });
         mass[idx[k]] += mTri;
      }
   }
   // Tracking needs every raw vertex to have landed somewhere; if one did not, this mesh is solved in full each time.
   if (basis && std::find(basis->remap.begin(), basis->remap.end(), -1) != basis->remap.end())
      basis = nullptr;
   if (basis)
   {
      basis->rawVertices = numVertices;
      basis->indices.assign(indices, indices + numIndices);
      // Decimation moves a vertex off the average of the raw ones it stands for; keep that shift.
      std::vector<int> count(n, 0);
      basis->offset.assign((size_t)n * 3, 0.0);
      for (int r = 0; r < numVertices; r++)
      {
         const int v = basis->remap[r];
         count[v]++;
         for (int a = 0; a < 3; a++)
            basis->offset[3 * v + a] -= positions[3 * r + a];
      }
      for (int v = 0; v < n; v++)
         for (int a = 0; a < 3; a++)
            basis->offset[3 * v + a] = m.p[3 * v + a] + basis->offset[3 * v + a] / std::max(count[v], 1);
   }
   return SolveOperator(m, edges, mass, false, diam, ext, maxModes, result, basis);
}

Modes SolveCloud(const float* positions, int numVertices, int maxModes, int vertexCap)
{
   Modes result;
   maxModes = std::clamp(maxModes, 1, kMaxModes);
   if (!positions || numVertices < 8)
      return result;
   Mesh3 m;
   m.p.resize((size_t)numVertices * 3);
   double lo[3] = { 1e30, 1e30, 1e30 }, hi[3] = { -1e30, -1e30, -1e30 };
   for (int v = 0; v < numVertices; v++)
      for (int a = 0; a < 3; a++)
      {
         const double x = positions[3 * v + a];
         if (!std::isfinite(x))
            return result;
         m.p[3 * v + a] = x;
         lo[a] = std::min(lo[a], x);
         hi[a] = std::max(hi[a], x);
      }
   const double ext[3] = { hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2] };
   const double diam = std::sqrt(ext[0] * ext[0] + ext[1] * ext[1] + ext[2] * ext[2]);
   if (!(diam > 1e-9))
      return result;
   m = Cluster(m, diam * 1e-5, lo);
   result.weldedVertices = m.nv();
   if (m.nv() > vertexCap)
   {
      double cell = diam / std::cbrt((double)vertexCap) * 0.5;
      for (int it = 0; it < 40 && m.nv() > vertexCap; it++)
      {
         m = Cluster(m, cell, lo);
         cell *= 1.25;
      }
   }
   const int n = m.nv();
   result.solverVertices = n;
   if (n < 8)
      return result;

   // Graph Laplacian over each point's nearest neighbours, edge weight 1/d^2 and unit vertex mass.
   constexpr int kNeighbours = 6;
   std::vector<Edge> edges;
   edges.reserve((size_t)n * kNeighbours * 2);
   std::vector<double> mass(n, 1.0);
   const double minD2 = diam * diam * 1e-12;
   for (int i = 0; i < n; i++)
   {
      const double px = m.p[3 * i + 0], py = m.p[3 * i + 1], pz = m.p[3 * i + 2];
      double bestD[kNeighbours] = { 1e30, 1e30, 1e30, 1e30, 1e30, 1e30 };
      int bestJ[kNeighbours] = { -1, -1, -1, -1, -1, -1 };
      for (int j = 0; j < n; j++)
      {
         if (j == i)
            continue;
         const double dx = px - m.p[3 * j + 0];
         const double dy = py - m.p[3 * j + 1];
         const double dz = pz - m.p[3 * j + 2];
         const double d2 = dx * dx + dy * dy + dz * dz;
         if (d2 < bestD[kNeighbours - 1])
         {
            int pos = kNeighbours - 1;
            while (pos > 0 && d2 < bestD[pos - 1])
            {
               bestD[pos] = bestD[pos - 1];
               bestJ[pos] = bestJ[pos - 1];
               pos--;
            }
            bestD[pos] = d2;
            bestJ[pos] = j;
         }
      }
      for (int q = 0; q < kNeighbours && bestJ[q] >= 0; q++)
      {
         const double wt = 1.0 / std::max(bestD[q], minD2);
         edges.push_back({ i, bestJ[q], wt });
         edges.push_back({ bestJ[q], i, wt });
      }
   }
   return SolveOperator(m, edges, mass, true, diam, ext, maxModes, result);
}

Modes SolveCurve(const float* positions, int numVertices, bool closed, int maxModes)
{
   Modes result;
   maxModes = std::clamp(maxModes, 1, kMaxModes);
   if (!positions || numVertices < 2)
      return result;
   const int segs = closed ? numVertices : numVertices - 1;
   std::vector<double> cum(segs + 1, 0.0);
   for (int s = 0; s < segs; s++)
   {
      const float* a = positions + 3 * s;
      const float* b = positions + 3 * ((s + 1) % numVertices);
      double d2 = 0.0;
      for (int k = 0; k < 3; k++)
      {
         if (!std::isfinite(a[k]) || !std::isfinite(b[k]))
            return result;
         const double d = (double)b[k] - (double)a[k];
         d2 += d * d;
      }
      cum[s + 1] = cum[s] + std::sqrt(d2);
   }
   const double total = cum[segs];
   if (!(total > 1e-9))
      return result;

   // Resample to evenly spaced points along the arc length, so the string's modes do not depend on how
   // the curve happened to be sampled (a two-point line is a perfectly good string).
   constexpr int kSamples = 200;
   const int n = kSamples;
   Mesh3 m;
   m.p.resize((size_t)n * 3);
   int seg = 0;
   for (int i = 0; i < n; i++)
   {
      const double t = closed ? total * i / n : total * i / (n - 1);
      while (seg < segs - 1 && cum[seg + 1] < t)
         seg++;
      const double len = std::max(cum[seg + 1] - cum[seg], 1e-12);
      const double u = std::clamp((t - cum[seg]) / len, 0.0, 1.0);
      const float* a = positions + 3 * seg;
      const float* b = positions + 3 * ((seg + 1) % numVertices);
      for (int k = 0; k < 3; k++)
         m.p[3 * i + k] = (double)a[k] + ((double)b[k] - (double)a[k]) * u;
   }
   double lo[3] = { 1e30, 1e30, 1e30 }, hi[3] = { -1e30, -1e30, -1e30 };
   for (int i = 0; i < n; i++)
      for (int a = 0; a < 3; a++)
      {
         lo[a] = std::min(lo[a], m.p[3 * i + a]);
         hi[a] = std::max(hi[a], m.p[3 * i + a]);
      }
   const double ext[3] = { hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2] };
   // A string's first mode has wavelength 2 * its length, so use the arc length as the length scale
   // (a bounding box of a coiled curve would put the shift and zero-mode tolerance in the wrong place).
   const double diam = total;
   result.weldedVertices = n;
   result.solverVertices = n;

   // 1D finite elements: stiffness 1/h per segment, mass h/2 to each end. Free ends (Neumann), like the
   // free edge of a plate; a closed curve is a ring and its modes come in pairs.
   const double h = total / (closed ? n : n - 1);
   const double invH = 1.0 / h;
   std::vector<Edge> edges;
   const int links = closed ? n : n - 1;
   edges.reserve((size_t)links * 2);
   std::vector<double> mass(n, 0.0);
   for (int i = 0; i < links; i++)
   {
      const int j = (i + 1) % n;
      edges.push_back({ i, j, invH });
      edges.push_back({ j, i, invH });
      mass[i] += 0.5 * h;
      mass[j] += 0.5 * h;
   }
   return SolveOperator(m, edges, mass, false, diam, ext, maxModes, result);
}
} // namespace MeshModalSolver
