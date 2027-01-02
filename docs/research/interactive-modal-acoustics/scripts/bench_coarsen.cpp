#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <numeric>
#include <queue>
#include <string>
#include <vector>

#include "audio/dsp/MeshModalSolver.h"

using Clock = std::chrono::steady_clock;
static double Ms(Clock::time_point t0, Clock::time_point t1)
{
   return std::chrono::duration<double, std::milli>(t1 - t0).count();
}

struct SimpleMesh
{
   std::string name;
   std::vector<float> pos;
   std::vector<uint32_t> idx;
   int nv() const { return (int)(pos.size() / 3); }
};

// ============================================================================
// Fast QEM Edge-Collapse Coarsener (Garland & Heckbert 1997 + optional
// edge-length regularization to prevent obtuse/sliver triangles for FEM)
// ============================================================================
struct SymQuadric
{
   double q[10] = {}; // upper triangle of 4x4 symmetric matrix: 00,01,02,03, 11,12,13, 22,23, 33

   void AddPlane(double a, double b, double c, double d, double weight = 1.0)
   {
      q[0] += weight * a * a; q[1] += weight * a * b; q[2] += weight * a * c; q[3] += weight * a * d;
      q[4] += weight * b * b; q[5] += weight * b * c; q[6] += weight * b * d;
      q[7] += weight * c * c; q[8] += weight * c * d;
      q[9] += weight * d * d;
   }

   void Add(const SymQuadric& o)
   {
      for (int i = 0; i < 10; i++) q[i] += o.q[i];
   }

   double Eval(double x, double y, double z) const
   {
      return q[0]*x*x + 2.0*q[1]*x*y + 2.0*q[2]*x*z + 2.0*q[3]*x
           + q[4]*y*y + 2.0*q[5]*y*z + 2.0*q[6]*y
           + q[7]*z*z + 2.0*q[8]*z + q[9];
   }

   bool SolveOptimal(double& ox, double& oy, double& oz) const
   {
      // 3x3 symmetric linear system A * p = -b
      const double a00 = q[0], a01 = q[1], a02 = q[2];
      const double a11 = q[4], a12 = q[5], a22 = q[7];
      const double b0 = -q[3], b1 = -q[6], b2 = -q[8];
      const double c00 = a11 * a22 - a12 * a12;
      const double c01 = a02 * a12 - a01 * a22;
      const double c02 = a01 * a12 - a02 * a11;
      const double det = a00 * c00 + a01 * c01 + a02 * c02;
      if (std::fabs(det) < 1e-12) return false;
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

static SimpleMesh DecimateQem(const SimpleMesh& in, int targetVerts, double regAlpha)
{
   const int n = in.nv();
   const int nf = (int)(in.idx.size() / 3);
   if (n <= targetVerts || nf < 4) return in;

   // Compute bounding box diameter for scale-invariant regularization
   double lo[3] = {1e30,1e30,1e30}, hi[3] = {-1e30,-1e30,-1e30};
   std::vector<double> px(n), py(n), pz(n);
   for (int i = 0; i < n; i++)
   {
      px[i] = in.pos[3 * i + 0]; py[i] = in.pos[3 * i + 1]; pz[i] = in.pos[3 * i + 2];
      lo[0] = std::min(lo[0], px[i]); hi[0] = std::max(hi[0], px[i]);
      lo[1] = std::min(lo[1], py[i]); hi[1] = std::max(hi[1], py[i]);
      lo[2] = std::min(lo[2], pz[i]); hi[2] = std::max(hi[2], pz[i]);
   }
   const double diam = std::max(1e-9, std::sqrt((hi[0]-lo[0])*(hi[0]-lo[0])+(hi[1]-lo[1])*(hi[1]-lo[1])+(hi[2]-lo[2])*(hi[2]-lo[2])));
   const double invDiam2 = 1.0 / (diam * diam);

   struct Tri { int v[3]; bool dead = false; };
   std::vector<Tri> tris(nf);
   std::vector<std::vector<int>> vTris(n);
   std::vector<SymQuadric> Q(n);

   // Edge count for boundary detection (open-addressing hash)
   size_t eCap = 16;
   while (eCap < (size_t)nf * 6) eCap <<= 1;
   const size_t eMask = eCap - 1;
   struct ESlot { uint64_t key = ~0ull; int cnt = 0; };
   std::vector<ESlot> eTable(eCap);
   auto packE = [](int a, int b) -> uint64_t {
      uint32_t u = (uint32_t)(a < b ? a : b), v = (uint32_t)(a < b ? b : a);
      return ((uint64_t)u << 32) | v;
   };
   auto hashE = [](uint64_t k) -> size_t {
      k ^= k >> 30; k *= 0xbf58476d1ce4e5b9ull; k ^= k >> 27; k *= 0x94d049bb133111ebull;
      return (size_t)(k ^ (k >> 31));
   };
   auto incE = [&](int a, int b) {
      uint64_t key = packE(a, b);
      size_t idx = hashE(key) & eMask;
      for (;;)
      {
         if (eTable[idx].key == ~0ull) { eTable[idx].key = key; eTable[idx].cnt = 1; return; }
         if (eTable[idx].key == key) { eTable[idx].cnt++; return; }
         idx = (idx + 1) & eMask;
      }
   };
   auto getE = [&](int a, int b) -> int {
      uint64_t key = packE(a, b);
      size_t idx = hashE(key) & eMask;
      for (;;)
      {
         if (eTable[idx].key == ~0ull) return 0;
         if (eTable[idx].key == key) return eTable[idx].cnt;
         idx = (idx + 1) & eMask;
      }
   };

   for (int f = 0; f < nf; f++)
   {
      int a = (int)in.idx[3*f], b = (int)in.idx[3*f+1], c = (int)in.idx[3*f+2];
      tris[f].v[0] = a; tris[f].v[1] = b; tris[f].v[2] = c;
      if (a == b || b == c || a == c) { tris[f].dead = true; continue; }
      vTris[a].push_back(f); vTris[b].push_back(f); vTris[c].push_back(f);
      incE(a, b); incE(b, c); incE(c, a);

      double ux = px[b]-px[a], uy = py[b]-py[a], uz = pz[b]-pz[a];
      double vx = px[c]-px[a], vy = py[c]-py[a], vz = pz[c]-pz[a];
      double nx = uy*vz - uz*vy, ny = uz*vx - ux*vz, nz = ux*vy - uy*vx;
      double len = std::sqrt(nx*nx + ny*ny + nz*nz);
      if (len < 1e-18) continue;
      nx /= len; ny /= len; nz /= len;
      double d = -(nx*px[a] + ny*py[a] + nz*pz[a]);
      // Area-weighted plane quadric (Garland & Heckbert)
      double area = 0.5 * len * invDiam2;
      Q[a].AddPlane(nx, ny, nz, d, area);
      Q[b].AddPlane(nx, ny, nz, d, area);
      Q[c].AddPlane(nx, ny, nz, d, area);
   }

   // Add boundary penalty planes so free Neumann plate/bowl rims stay sharp
   std::vector<uint8_t> isBoundary(n, 0);
   for (int f = 0; f < nf; f++)
   {
      if (tris[f].dead) continue;
      int v[3] = { tris[f].v[0], tris[f].v[1], tris[f].v[2] };
      double ux = px[v[1]]-px[v[0]], uy = py[v[1]]-py[v[0]], uz = pz[v[1]]-pz[v[0]];
      double vx = px[v[2]]-px[v[0]], vy = py[v[2]]-py[v[0]], vz = pz[v[2]]-pz[v[0]];
      double fnx = uy*vz - uz*vy, fny = uz*vx - ux*vz, fnz = ux*vy - uy*vx;
      double flen = std::sqrt(fnx*fnx + fny*fny + fnz*fnz);
      if (flen < 1e-18) continue;
      fnx /= flen; fny /= flen; fnz /= flen;

      for (int k = 0; k < 3; k++)
      {
         int a = v[k], b = v[(k + 1) % 3];
         if (getE(a, b) == 1)
         {
            isBoundary[a] = isBoundary[b] = 1;
            double ex = px[b]-px[a], ey = py[b]-py[a], ez = pz[b]-pz[a];
            double bnx = ey*fnz - ez*fny, bny = ez*fnx - ex*fnz, bnz = ex*fny - ey*fnx;
            double blen = std::sqrt(bnx*bnx + bny*bny + bnz*bnz);
            if (blen > 1e-18)
            {
               bnx /= blen; bny /= blen; bnz /= blen;
               double bd = -(bnx*px[a] + bny*py[a] + bnz*pz[a]);
               double bw = 10.0 * (blen * blen) * invDiam2;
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
      if (qSum.SolveOptimal(tx, ty, tz))
      {
         err = std::max(0.0, qSum.Eval(tx, ty, tz));
         // Keep optimal point reasonably near segment [u, v]
         double dx = px[v]-px[u], dy = py[v]-py[u], dz = pz[v]-pz[u];
         double e2 = dx*dx + dy*dy + dz*dz;
         double mx = 0.5*(px[u]+px[v]), my = 0.5*(py[u]+py[v]), mz = 0.5*(pz[u]+pz[v]);
         double d2 = (tx-mx)*(tx-mx) + (ty-my)*(ty-my) + (tz-mz)*(tz-mz);
         if (d2 > 2.25 * e2)
         {
            double eu = qSum.Eval(px[u], py[u], pz[u]);
            double ev = qSum.Eval(px[v], py[v], pz[v]);
            double em = qSum.Eval(mx, my, mz);
            if (em <= eu && em <= ev) { tx = mx; ty = my; tz = mz; err = std::max(0.0, em); }
            else if (eu <= ev) { tx = px[u]; ty = py[u]; tz = pz[u]; err = std::max(0.0, eu); }
            else { tx = px[v]; ty = py[v]; tz = pz[v]; err = std::max(0.0, ev); }
         }
      }
      else
      {
         double mx = 0.5*(px[u]+px[v]), my = 0.5*(py[u]+py[v]), mz = 0.5*(pz[u]+pz[v]);
         double eu = qSum.Eval(px[u], py[u], pz[u]);
         double ev = qSum.Eval(px[v], py[v], pz[v]);
         double em = qSum.Eval(mx, my, mz);
         if (em <= eu && em <= ev) { tx = mx; ty = my; tz = mz; err = std::max(0.0, em); }
         else if (eu <= ev) { tx = px[u]; ty = py[u]; tz = pz[u]; err = std::max(0.0, eu); }
         else { tx = px[v]; ty = py[v]; tz = pz[v]; err = std::max(0.0, ev); }
      }
      double dx = px[v]-px[u], dy = py[v]-py[u], dz = pz[v]-pz[u];
      double reg = regAlpha * (dx*dx + dy*dy + dz*dz) * invDiam2;
      return { err + reg, u, v, ver[u], ver[v], tx, ty, tz };
   };

   // Build initial heap of unique edges
   std::vector<Cand> heapBuf;
   heapBuf.reserve((size_t)nf * 2);
   for (const auto& sl : eTable)
   {
      if (sl.key == ~0ull) continue;
      int u = (int)(sl.key >> 32), v = (int)(sl.key & 0xffffffffu);
      heapBuf.push_back(evalCand(u, v));
   }
   std::priority_queue<Cand, std::vector<Cand>, std::greater<Cand>> pq(std::greater<Cand>(), std::move(heapBuf));

   int liveVerts = n;
   std::vector<int> nbrU, nbrV, shared;

   while (liveVerts > targetVerts && !pq.empty())
   {
      Cand c = pq.top();
      pq.pop();
      if (deadV[c.u] || deadV[c.v] || ver[c.u] != c.verU || ver[c.v] != c.verV)
         continue;

      // Link condition + foldover check
      nbrU.clear(); nbrV.clear();
      int sharedTris = 0;
      for (int f : vTris[c.u])
      {
         if (tris[f].dead) continue;
         bool hasV = false;
         for (int k = 0; k < 3; k++) if (tris[f].v[k] == c.v) hasV = true;
         if (hasV) sharedTris++;
         for (int k = 0; k < 3; k++)
         {
            int w = tris[f].v[k];
            if (w != c.u && w != c.v) nbrU.push_back(w);
         }
      }
      if (sharedTris == 0) continue;
      for (int f : vTris[c.v])
      {
         if (tris[f].dead) continue;
         for (int k = 0; k < 3; k++)
         {
            int w = tris[f].v[k];
            if (w != c.u && w != c.v) nbrV.push_back(w);
         }
      }
      std::sort(nbrU.begin(), nbrU.end()); nbrU.erase(std::unique(nbrU.begin(), nbrU.end()), nbrU.end());
      std::sort(nbrV.begin(), nbrV.end()); nbrV.erase(std::unique(nbrV.begin(), nbrV.end()), nbrV.end());
      int commonNbrs = 0;
      size_t iu = 0, iv = 0;
      while (iu < nbrU.size() && iv < nbrV.size())
      {
         if (nbrU[iu] == nbrV[iv]) { commonNbrs++; iu++; iv++; }
         else if (nbrU[iu] < nbrV[iv]) iu++;
         else iv++;
      }
      if (commonNbrs != sharedTris) continue; // link condition violated -> would create non-manifold fin

      // Normal flip check
      bool flips = false;
      auto checkFlips = [&](int movedV) {
         for (int f : vTris[movedV])
         {
            if (tris[f].dead) continue;
            int a = tris[f].v[0], b = tris[f].v[1], cc = tris[f].v[2];
            if (a == c.u || b == c.u || cc == c.u)
               if (a == c.v || b == c.v || cc == c.v) continue;
            double ox0 = px[a], oy0 = py[a], oz0 = pz[a];
            double ox1 = px[b], oy1 = py[b], oz1 = pz[b];
            double ox2 = px[cc], oy2 = py[cc], oz2 = pz[cc];
            double onx = (oy1-oy0)*(oz2-oz0) - (oz1-oz0)*(oy2-oy0);
            double ony = (oz1-oz0)*(ox2-ox0) - (ox1-ox0)*(oz2-oz0);
            double onz = (ox1-ox0)*(oy2-oy0) - (oy1-oy0)*(ox2-ox0);
            double nx0 = (a == movedV) ? c.tx : ox0, ny0 = (a == movedV) ? c.ty : oy0, nz0 = (a == movedV) ? c.tz : oz0;
            double nx1 = (b == movedV) ? c.tx : ox1, ny1 = (b == movedV) ? c.ty : oy1, nz1 = (b == movedV) ? c.tz : oz1;
            double nx2 = (cc == movedV) ? c.tx : ox2, ny2 = (cc == movedV) ? c.ty : oy2, nz2 = (cc == movedV) ? c.tz : oz2;
            double nnx = (ny1-ny0)*(nz2-nz0) - (nz1-nz0)*(ny2-ny0);
            double nny = (nz1-nz0)*(nx2-nx0) - (nx1-nx0)*(nz2-nz0);
            double nnz = (nx1-nx0)*(ny2-ny0) - (ny1-ny0)*(nx2-nx0);
            if (onx*nnx + ony*nny + onz*nnz <= 0.0) { flips = true; return; }
         }
      };
      checkFlips(c.u);
      if (!flips) checkFlips(c.v);
      if (flips) continue;

      // Perform collapse: merge v into u
      px[c.u] = c.tx; py[c.u] = c.ty; pz[c.u] = c.tz;
      Q[c.u].Add(Q[c.v]);
      deadV[c.v] = 1;
      ver[c.u]++;
      liveVerts--;

      for (int f : vTris[c.v])
      {
         if (tris[f].dead) continue;
         bool hasU = false;
         for (int k = 0; k < 3; k++)
         {
            if (tris[f].v[k] == c.u) hasU = true;
            if (tris[f].v[k] == c.v) tris[f].v[k] = c.u;
         }
         if (hasU) tris[f].dead = true;
         else vTris[c.u].push_back(f);
      }
      // Compact dead faces out of vTris[c.u]
      auto& vu = vTris[c.u];
      vu.erase(std::remove_if(vu.begin(), vu.end(), [&](int f) { return tris[f].dead; }), vu.end());

      // Re-push incident edges of u
      nbrU.clear();
      for (int f : vu)
         for (int k = 0; k < 3; k++)
         {
            int w = tris[f].v[k];
            if (w != c.u && !deadV[w]) nbrU.push_back(w);
         }
      std::sort(nbrU.begin(), nbrU.end());
      nbrU.erase(std::unique(nbrU.begin(), nbrU.end()), nbrU.end());
      for (int w : nbrU)
         pq.push(evalCand(c.u, w));
   }

   SimpleMesh out;
   out.name = in.name;
   std::vector<int> remap(n, -1);
   for (int i = 0; i < n; i++)
   {
      if (deadV[i]) continue;
      remap[i] = out.nv();
      out.pos.push_back((float)px[i]);
      out.pos.push_back((float)py[i]);
      out.pos.push_back((float)pz[i]);
   }
   for (int f = 0; f < nf; f++)
   {
      if (tris[f].dead) continue;
      int a = remap[tris[f].v[0]], b = remap[tris[f].v[1]], c = remap[tris[f].v[2]];
      if (a < 0 || b < 0 || c < 0 || a == b || b == c || a == c) continue;
      out.idx.push_back((uint32_t)a);
      out.idx.push_back((uint32_t)b);
      out.idx.push_back((uint32_t)c);
   }
   return out;
}

// ============================================================================
// 6 Calibration 3D Instrument Shapes + 10 Blind Procedural Shapes
// ============================================================================
static SimpleMesh MakeGrid(const char* name, int nx, int ny, float lx, float ly, bool nonUniform = false)
{
   SimpleMesh m; m.name = name;
   for (int j = 0; j < ny; j++)
   {
      float v = (float)j / (ny - 1);
      if (nonUniform) { float s = 2.0f * v - 1.0f; v = 0.5f + 0.5f * s * s * s; }
      for (int i = 0; i < nx; i++)
      {
         float u = (float)i / (nx - 1);
         if (nonUniform) { float s = 2.0f * u - 1.0f; u = 0.5f + 0.5f * s * s * s; }
         m.pos.insert(m.pos.end(), { u * lx, v * ly, 0.0f });
      }
   }
   for (int j = 0; j < ny - 1; j++)
      for (int i = 0; i < nx - 1; i++)
      {
         uint32_t a = (uint32_t)(j * nx + i);
         m.idx.insert(m.idx.end(), { a, a+1, a+(uint32_t)nx+1, a, a+(uint32_t)nx+1, a+(uint32_t)nx });
      }
   return m;
}

// Thin double-walled hemispherical singing bowl (tests grid welding across thin walls!)
static SimpleMesh MakeSingingBowl(const char* name, int nu, int nv, float thickness)
{
   SimpleMesh m; m.name = name;
   auto addShell = [&](float R, bool flip) {
      int base = m.nv();
      for (int j = 0; j <= nv; j++)
      {
         float phi = 0.08f + (1.48f - 0.08f) * (float)j / nv; // near pole to rim
         float r = R * std::sin(phi), z = -R * std::cos(phi);
         for (int i = 0; i < nu; i++)
         {
            float th = 6.283185307f * i / nu;
            m.pos.insert(m.pos.end(), { r * std::cos(th), r * std::sin(th), z });
         }
      }
      for (int j = 0; j < nv; j++)
         for (int i = 0; i < nu; i++)
         {
            int in = (i + 1) % nu;
            uint32_t a = base + j*nu + i, b = base + j*nu + in, c = base + (j+1)*nu + in, d = base + (j+1)*nu + i;
            if (!flip) m.idx.insert(m.idx.end(), { a,b,c, a,c,d });
            else       m.idx.insert(m.idx.end(), { a,c,b, a,d,c });
         }
      return base;
   };
   int bOut = addShell(1.0f, false);
   int bIn  = addShell(1.0f - thickness, true);
   // Stitch rim
   for (int i = 0; i < nu; i++)
   {
      int in = (i + 1) % nu;
      uint32_t a = bOut + nv*nu + i, b = bOut + nv*nu + in;
      uint32_t c = bIn + nv*nu + in, d = bIn + nv*nu + i;
      m.idx.insert(m.idx.end(), { a,b,c, a,c,d });
   }
   return m;
}

static SimpleMesh MakeChurchBell(const char* name, int nu, int nv)
{
   SimpleMesh m; m.name = name;
   for (int j = 0; j <= nv; j++)
   {
      float t = (float)j / nv; // 0=crown, 1=flared lip
      float r = 0.25f + 0.35f * t + 0.45f * t * t * t;
      float z = 1.4f * (1.0f - t);
      for (int i = 0; i < nu; i++)
      {
         float th = 6.283185307f * i / nu;
         m.pos.insert(m.pos.end(), { r * std::cos(th), r * std::sin(th), z });
      }
   }
   for (int j = 0; j < nv; j++)
      for (int i = 0; i < nu; i++)
      {
         int in = (i + 1) % nu;
         uint32_t a = j*nu + i, b = j*nu + in, c = (j+1)*nu + in, d = (j+1)*nu + i;
         m.idx.insert(m.idx.end(), { a,b,c, a,c,d });
      }
   return m;
}

static SimpleMesh MakeTorus(const char* name, int nu, int nv, float R, float r)
{
   SimpleMesh m; m.name = name;
   for (int j = 0; j < nv; j++)
   {
      float v = 6.283185307f * j / nv;
      for (int i = 0; i < nu; i++)
      {
         float u = 6.283185307f * i / nu;
         m.pos.insert(m.pos.end(), { (R + r*std::cos(v))*std::cos(u), (R + r*std::cos(v))*std::sin(u), r*std::sin(v) });
      }
   }
   for (int j = 0; j < nv; j++)
   {
      int jn = (j + 1) % nv;
      for (int i = 0; i < nu; i++)
      {
         int in = (i + 1) % nu;
         uint32_t a = j*nu+i, b = j*nu+in, c = jn*nu+in, d = jn*nu+i;
         m.idx.insert(m.idx.end(), { a,b,c, a,c,d });
      }
   }
   return m;
}

struct Metrics
{
   double f0Cents = 9999.0;
   double medRatioCents = 9999.0;
   double p95RatioCents = 9999.0;
   double coarsenMs = 0.0;
   double solveMs = 0.0;
   int finalVerts = 0;
};

static Metrics EvalCoarsener(const SimpleMesh& refMesh, const MeshModalSolver::Modes& refModes,
                             int method, int cap, double regAlpha)
{
   Metrics mt;
   auto t0 = Clock::now();
   MeshModalSolver::Modes m;
   if (method == 0)
   {
      // Current uniform grid Cluster inside MeshModalSolver::Solve
      m = MeshModalSolver::Solve(refMesh.pos.data(), refMesh.nv(), refMesh.idx.data(), (int)refMesh.idx.size(), 24, cap);
      mt.solveMs = Ms(t0, Clock::now());
      mt.finalVerts = m.solverVertices;
   }
   else
   {
      SimpleMesh coarse = DecimateQem(refMesh, cap, regAlpha);
      auto t1 = Clock::now();
      mt.coarsenMs = Ms(t0, t1);
      m = MeshModalSolver::Solve(coarse.pos.data(), coarse.nv(), coarse.idx.data(), (int)coarse.idx.size(), 24, 100000);
      mt.solveMs = Ms(t1, Clock::now());
      mt.finalVerts = m.solverVertices;
   }
   if (!m.valid || m.count < 16 || !refModes.valid || refModes.count < 16)
      return mt;

   mt.f0Cents = 600.0 * std::fabs(std::log2((double)m.lambda[0] / (double)refModes.lambda[0]));
   std::vector<double> errs;
   for (int k = 1; k < 16; k++)
   {
      double rC = (double)m.lambda[k] / (double)m.lambda[0];
      double rR = (double)refModes.lambda[k] / (double)refModes.lambda[0];
      errs.push_back(600.0 * std::fabs(std::log2(rC / rR)));
   }
   std::sort(errs.begin(), errs.end());
   mt.medRatioCents = errs[errs.size() / 2];
   mt.p95RatioCents = errs[(size_t)(errs.size() * 0.95)];
   return mt;
}

int main(int argc, char** argv)
{
   const std::string mode = (argc > 1) ? argv[1] : "calibration";
   const std::string outPath = (argc > 2) ? argv[2] : "out.csv";

   if (mode == "calibration")
   {
      std::vector<SimpleMesh> shapes;
      shapes.push_back(MakeGrid("FreePlate_5041", 71, 71, 1.0f, 1.37f, false));
      shapes.push_back(MakeSingingBowl("SingingBowl_5120", 80, 31, 0.045f));
      shapes.push_back(MakeChurchBell("ChurchBell_4800", 80, 59));
      shapes.push_back(MakeGrid("ThinBar_4800", 240, 20, 4.0f, 0.4f, false));
      shapes.push_back(MakeGrid("NonUnifPlate_5041", 71, 71, 1.0f, 1.37f, true));
      shapes.push_back(MakeTorus("TorusGong_4800", 120, 40, 1.8f, 0.3f));

      std::ofstream f(outPath);
      f << "shape,orig_verts,cap,method,final_verts,f0_cents,med_ratio_cents,p95_ratio_cents,coarsen_ms,solve_ms,total_ms\n";

      printf("=== PHASE C: Calibration Coarsening vs Acoustic Pitch Fidelity (cap = 800) ===\n");
      printf("%-18s | %-10s | %5s | %7s %7s %7s | %6s + %6s = %6s ms\n",
             "Shape", "Method", "Verts", "f0_cnt", "MedCnt", "P95Cnt", "Coarse", "Solve", "Total");
      printf("-------------------------------------------------------------------------------------------\n");

      const int caps[3] = { 400, 800, 1500 };
      for (const auto& s : shapes)
      {
         auto refM = MeshModalSolver::Solve(s.pos.data(), s.nv(), s.idx.data(), (int)s.idx.size(), 24, 100000);
         for (int cap : caps)
         {
            struct MDef { const char* name; int id; double alpha; };
            const MDef mdefs[3] = {
               { "Cluster",  0, 0.0   },
               { "QEM_Pure", 1, 0.0   },
               { "QEM_Reg",  1, 1e-2  },
            };
            for (const auto& md : mdefs)
            {
               auto mt = EvalCoarsener(s, refM, md.id, cap, md.alpha);
               double tot = mt.coarsenMs + mt.solveMs;
               f << s.name << "," << s.nv() << "," << cap << "," << md.name << "," << mt.finalVerts << ","
                 << mt.f0Cents << "," << mt.medRatioCents << "," << mt.p95RatioCents << ","
                 << mt.coarsenMs << "," << mt.solveMs << "," << tot << "\n";
               if (cap == 800)
               {
                  printf("%-18s | %-10s | %5d | %7.1f %7.1f %7.1f | %6.1f + %6.1f = %6.1f ms\n",
                         s.name.c_str(), md.name, mt.finalVerts,
                         mt.f0Cents, mt.medRatioCents, mt.p95RatioCents,
                         mt.coarsenMs, mt.solveMs, tot);
               }
            }
         }
      }
      f.close();
      return 0;
   }

   // Phase D: Held-out blind 10-shape corpus (seed = 20270102)
   if (mode == "heldout")
   {
      const double lockedAlpha = (argc > 3) ? std::atof(argv[3]) : 1e-4;
      uint32_t rng = 20270102u;
      auto rndF = [&]() { rng = rng * 1664525u + 1013904223u; return (float)(rng >> 8) / 16777216.0f; };

      std::vector<SimpleMesh> blind;
      for (int i = 0; i < 10; i++)
      {
         int kind = i % 5;
         char nm[64];
         std::snprintf(nm, sizeof(nm), "Blind_%02d_k%d", i, kind);
         if (kind == 0)
         {
            // Warped corrugated gong plate (non-uniform)
            auto m = MakeGrid(nm, 72, 72, 1.0f + rndF(), 1.0f + rndF(), true);
            float amp = 0.05f + 0.12f * rndF(), freq = 3.0f + 4.0f * rndF();
            for (int v = 0; v < m.nv(); v++)
               m.pos[3*v+2] = amp * std::sin(freq * m.pos[3*v]) * std::cos(freq * m.pos[3*v+1]);
            blind.push_back(std::move(m));
         }
         else if (kind == 1)
         {
            // Thin double-walled bowl with random thickness
            blind.push_back(MakeSingingBowl(nm, 84, 30, 0.03f + 0.04f * rndF()));
         }
         else if (kind == 2)
         {
            // Asymmetric flared bell with elliptical cross-section
            auto m = MakeChurchBell(nm, 82, 58);
            float sx = 1.0f + 0.4f * rndF();
            for (int v = 0; v < m.nv(); v++) m.pos[3*v] *= sx;
            blind.push_back(std::move(m));
         }
         else if (kind == 3)
         {
            // Twisted high-aspect bar
            auto m = MakeGrid(nm, 220, 22, 3.5f + rndF(), 0.35f + 0.15f * rndF(), false);
            float twist = 0.6f + 1.2f * rndF();
            for (int v = 0; v < m.nv(); v++)
            {
               float x = m.pos[3*v], y = m.pos[3*v+1] - 0.2f;
               float ang = twist * x * 0.3f;
               m.pos[3*v+1] = y * std::cos(ang);
               m.pos[3*v+2] = y * std::sin(ang);
            }
            blind.push_back(std::move(m));
         }
         else
         {
            // Warped torus shell
            auto m = MakeTorus(nm, 110, 44, 1.5f + 0.6f * rndF(), 0.22f + 0.15f * rndF());
            blind.push_back(std::move(m));
         }
      }

      std::ofstream f(outPath);
      f << "shape,orig_verts,cap,cluster_f0,cluster_med,cluster_ms,qem_f0,qem_med,qem_ms\n";
      printf("\n=== PHASE D: Held-Out Blind 10-Shape Validation (cap = 800, alpha = %.1e) ===\n", lockedAlpha);
      printf("%-14s | Clust f0/Med (ms)      | QEM f0/Med (ms)        | Ratio\n", "Shape");
      printf("------------------------------------------------------------------------\n");

      std::vector<double> cMeds, qMeds, qTimes;
      for (const auto& s : blind)
      {
         auto refM = MeshModalSolver::Solve(s.pos.data(), s.nv(), s.idx.data(), (int)s.idx.size(), 24, 100000);
         auto mc = EvalCoarsener(s, refM, 0, 800, 0.0);
         auto mq = EvalCoarsener(s, refM, 1, 800, lockedAlpha);
         double cTot = mc.coarsenMs + mc.solveMs;
         double qTot = mq.coarsenMs + mq.solveMs;
         cMeds.push_back(mc.medRatioCents);
         qMeds.push_back(mq.medRatioCents);
         qTimes.push_back(qTot);
         f << s.name << "," << s.nv() << ",800," << mc.f0Cents << "," << mc.medRatioCents << "," << cTot << ","
           << mq.f0Cents << "," << mq.medRatioCents << "," << qTot << "\n";
         printf("%-14s | %6.1f / %6.1f (%5.1f) | %6.1f / %6.1f (%5.1f) | %5.1fx\n",
                s.name.c_str(), mc.f0Cents, mc.medRatioCents, cTot,
                mq.f0Cents, mq.medRatioCents, qTot,
                mc.medRatioCents / std::max(mq.medRatioCents, 0.01));
      }
      f.close();
      std::sort(cMeds.begin(), cMeds.end());
      std::sort(qMeds.begin(), qMeds.end());
      std::sort(qTimes.begin(), qTimes.end());
      printf("\nBLIND SUMMARY (10 shapes, cap=800): Cluster med=%.1f cents, QEM med=%.1f cents (%.2fx better), QEM med time=%.1f ms\n",
             cMeds[5], qMeds[5], cMeds[5] / std::max(qMeds[5], 0.01), qTimes[5]);
   }
   return 0;
}
