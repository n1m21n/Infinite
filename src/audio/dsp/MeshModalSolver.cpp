#include "MeshModalSolver.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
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
   Mesh3 Cluster(const Mesh3& in, double cell, const double lo[3])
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
   Modes SolveOperator(const Mesh3& m, std::vector<Edge>& edges, const std::vector<double>& mass, bool mergeByMax,
                       double diam, const double ext[3], int maxModes, Modes result)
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
      return result;
   }
} // namespace

Modes Solve(const float* positions, int numVertices, const uint32_t* indices, int numIndices, int maxModes, int vertexCap)
{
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
   Mesh3 m = Cluster(raw, diam * 1e-5, lo);
   result.weldedVertices = m.nv();
   // 2. Size cap: coarsen with a uniform grid until the system fits.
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
   return SolveOperator(m, edges, mass, false, diam, ext, maxModes, result);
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
