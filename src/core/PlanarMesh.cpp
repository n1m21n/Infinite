#include "PlanarMesh.h"

#include <algorithm>
#include <cmath>
#include <deque>

PlanarMesh::PlanarMesh(double x0, double y0, double x1, double y1)
{
   const double size = std::max({ x1 - x0, y1 - y0, 1e-300 });
   mX0 = x0; mY0 = y0;
   mScale = (double)(1 << 26) / size;
   const long long s = 1ll << 26;
   mP = { { -3 * s, -2 * s }, { 5 * s, -2 * s }, { s / 2, 6 * s } };
   mTris.push_back({ { 0, 1, 2 }, { -1, -1, -1 }, 0 });
   mAt = { 0, 0, 0 };
}

long long PlanarMesh::Side(int a, int b, const Pt& c) const
{
   const Pt &p = mP[a], &q = mP[b];
   return (q.x - p.x) * (c.y - p.y) - (q.y - p.y) * (c.x - p.x);
}
long long PlanarMesh::Side(int a, int b, int c) const { return Side(a, b, mP[c]); }

bool PlanarMesh::InCircle(int a, int b, int c, int d) const
{
   const double ax = (double)(mP[a].x - mP[d].x), ay = (double)(mP[a].y - mP[d].y);
   const double bx = (double)(mP[b].x - mP[d].x), by = (double)(mP[b].y - mP[d].y);
   const double cx = (double)(mP[c].x - mP[d].x), cy = (double)(mP[c].y - mP[d].y);
   const double A = ax * ax + ay * ay, B = bx * bx + by * by, C = cx * cx + cy * cy;
   const double t1 = A * (bx * cy - cx * by), t2 = B * (cx * ay - ax * cy), t3 = C * (ax * by - bx * ay);
   // Rounded maths: only a clear win flips, so two flips can never undo each other for ever.
   return t1 + t2 + t3 > 1e-12 * (std::fabs(t1) + std::fabs(t2) + std::fabs(t3));
}

void PlanarMesh::Link(int t, int from, int to)
{
   if (t < 0)
      return;
   for (int& n : mTris[t].n)
      if (n == from)
      {
         n = to;
         return;
      }
}

// Swaps the edge opposite v[i] of t for the other diagonal. t keeps v[i] and the new edge; so does its neighbour.
bool PlanarMesh::Flip(int t, int i)
{
   const int o = mTris[t].n[i];
   if (o < 0 || (mTris[t].fixed >> i & 1))
      return false;
   Tri &T = mTris[t], &O = mTris[o];
   int j = 0;
   while (O.n[j] != t)
      j++;
   const int a = T.v[i], b = T.v[(i + 1) % 3], c = T.v[(i + 2) % 3], d = O.v[j];
   const int nb = T.n[(i + 1) % 3], nc = T.n[(i + 2) % 3];     // opposite b (edge ca), opposite c (edge ab)
   const int fb = T.fixed >> (i + 1) % 3 & 1, fc = T.fixed >> (i + 2) % 3 & 1;
   // In O the shared edge runs c -> b: d, c, b.
   const int mc = O.n[(j + 1) % 3], mb = O.n[(j + 2) % 3];     // opposite c (edge bd), opposite b (edge dc)
   const int gc = O.fixed >> (j + 1) % 3 & 1, gb = O.fixed >> (j + 2) % 3 & 1;
   T = { { a, b, d }, { mc, o, nc }, (unsigned char)(gc | fc << 2) };
   O = { { a, d, c }, { mb, nb, t }, (unsigned char)(gb | fb << 1) };
   Link(mc, o, t);
   Link(nb, t, o);
   mAt[a] = mAt[b] = mAt[d] = t;
   mAt[c] = o;
   return true;
}

void PlanarMesh::Settle(std::vector<int>& stack, int p)
{
   while (!stack.empty())
   {
      const int t = stack.back();
      stack.pop_back();
      int i = 0;
      while (i < 3 && mTris[t].v[i] != p)
         i++;
      if (i == 3)
         continue;
      const int o = mTris[t].n[i];
      if (o < 0 || (mTris[t].fixed >> i & 1))
         continue;
      int j = 0;
      while (mTris[o].n[j] != t)
         j++;
      if (InCircle(mTris[t].v[0], mTris[t].v[1], mTris[t].v[2], mTris[o].v[j]) && Flip(t, i))
      {
         stack.push_back(t);
         stack.push_back(o);
      }
   }
}

int PlanarMesh::Add(double x, double y)
{
   const Pt p = { std::llround((x - mX0) * mScale), std::llround((y - mY0) * mScale) };
   int t = mLast;
   int zero[3], zeros = 0;
   for (size_t guard = 0;; guard++)
   {
      const Tri& T = mTris[t];
      zeros = 0;
      int next = -1;
      for (int k = 0; k < 3 && next < 0; k++)
      {
         const int i = (int)((k + guard) % 3); // a turning start keeps the walk from circling
         const long long s = Side(T.v[(i + 1) % 3], T.v[(i + 2) % 3], p);
         if (s < 0)
            next = i;
         else if (s == 0)
            zero[zeros++] = i;
      }
      if (next < 0)
         break;
      if (T.n[next] < 0 || guard > mTris.size() * 2 + 64)
         return -1;
      t = T.n[next];
   }
   mLast = t;
   if (zeros >= 2) // on a corner: the vertex opposite neither edge
      return mTris[t].v[3 - zero[0] - zero[1]];
   const int v = (int)mP.size();
   mP.push_back(p);
   mAt.push_back(t);
   std::vector<int> stack;
   if (zeros == 0)
   {
      const Tri T = mTris[t];
      const int t1 = (int)mTris.size(), t2 = t1 + 1;
      auto f = [&](int i) { return (unsigned char)(T.fixed >> i & 1); };
      mTris[t] = { { v, T.v[1], T.v[2] }, { T.n[0], t1, t2 }, f(0) };
      mTris.push_back({ { v, T.v[2], T.v[0] }, { T.n[1], t2, t }, f(1) });
      mTris.push_back({ { v, T.v[0], T.v[1] }, { T.n[2], t, t1 }, f(2) });
      Link(T.n[1], t, t1);
      Link(T.n[2], t, t2);
      mAt[T.v[0]] = t1; mAt[T.v[1]] = t; mAt[T.v[2]] = t;
      stack = { t, t1, t2 };
   }
   else
   {
      // On an edge: both triangles beside it are cut in two, and a fixed edge stays fixed on both halves.
      const int i = zero[0], o = mTris[t].n[i];
      if (o < 0)
         return -1;
      const Tri T = mTris[t], O = mTris[o];
      int j = 0;
      while (O.n[j] != t)
         j++;
      const int a = T.v[i], b = T.v[(i + 1) % 3], c = T.v[(i + 2) % 3], d = O.v[j];
      const int t1 = (int)mTris.size(), t2 = t1 + 1;
      const unsigned char fx = T.fixed >> i & 1;
      const unsigned char fb = T.fixed >> (i + 1) % 3 & 1, fc = T.fixed >> (i + 2) % 3 & 1;
      const unsigned char gc = O.fixed >> (j + 1) % 3 & 1, gb = O.fixed >> (j + 2) % 3 & 1;
      const int nb = T.n[(i + 1) % 3], nc = T.n[(i + 2) % 3], mc = O.n[(j + 1) % 3], mb = O.n[(j + 2) % 3];
      mTris[t] = { { v, a, b }, { nc, o, t1 }, (unsigned char)(fc | fx << 1) };
      mTris.push_back({ { v, c, a }, { nb, t, t2 }, (unsigned char)(fb | fx << 2) });
      mTris[o] = { { v, b, d }, { mc, t2, t }, (unsigned char)(gc | fx << 2) };
      mTris.push_back({ { v, d, c }, { mb, t1, o }, (unsigned char)(gb | fx << 1) });
      Link(nb, t, t1);
      Link(mb, o, t2);
      mAt[a] = t; mAt[b] = t; mAt[c] = t1; mAt[d] = o;
      stack = { t, t1, o, t2 };
   }
   Settle(stack, v);
   return v;
}

int PlanarMesh::TriWith(int v) const { return mAt[v]; }

bool PlanarMesh::Constrain(int a, int b)
{
   if (a == b || a < 0 || b < 0)
      return true;
   // Turn around a to the triangle the segment leaves through.
   int t = TriWith(a);
   const int start = t;
   int i = 0;
   for (;;)
   {
      i = 0;
      while (mTris[t].v[i] != a)
         i++;
      const int p = mTris[t].v[(i + 1) % 3], q = mTris[t].v[(i + 2) % 3];
      if (p == b || q == b)
      {
         const int e = p == b ? (i + 2) % 3 : (i + 1) % 3;
         mTris[t].fixed |= 1 << e;
         const int o = mTris[t].n[e];
         if (o >= 0)
            for (int k = 0; k < 3; k++)
               if (mTris[o].n[k] == t)
                  mTris[o].fixed |= 1 << k;
         return true;
      }
      const long long sp = Side(a, b, p), sq = Side(a, b, q);
      auto ahead = [&](int c)
      {
         return (mP[c].x - mP[a].x) * (mP[b].x - mP[a].x) + (mP[c].y - mP[a].y) * (mP[b].y - mP[a].y) > 0;
      };
      if (sp == 0 && ahead(p))
      {
         const bool first = Constrain(a, p);   // the second part is wanted even when this one fails
         return Constrain(p, b) && first;
      }
      if (sq == 0 && ahead(q))
      {
         const bool first = Constrain(a, q);   // the second part is wanted even when this one fails
         return Constrain(q, b) && first;
      }
      if (sp < 0 && sq > 0)
         break;
      t = mTris[t].n[(i + 1) % 3]; // across the edge q-a
      if (t < 0 || t == start)
         return false;
   }
   // The edges in the way, in order.
   std::deque<std::pair<int, int>> way;
   int from = t, e = i;
   for (;;)
   {
      if (mTris[from].fixed >> e & 1)
         return false;
      const int p = mTris[from].v[(e + 1) % 3], q = mTris[from].v[(e + 2) % 3];
      way.push_back({ p, q });
      const int o = mTris[from].n[e];
      if (o < 0)
         return false;
      int j = 0;
      while (mTris[o].n[j] != from)
         j++;
      const int d = mTris[o].v[j];
      if (d == b)
         break;
      const long long s = Side(a, b, d);
      if (s == 0)
      {
         const bool first = Constrain(a, d);   // the second part is wanted even when this one fails
         return Constrain(d, b) && first;
      }
      // Leave through the edge whose ends lie on both sides.
      from = o;
      for (int k = 0; k < 3; k++)
      {
         const int v = mTris[o].v[k];
         if (s < 0 ? v == p : v == q)
            e = k;
      }
   }
   size_t left = way.size() * way.size() * 4 + 64;
   while (!way.empty() && left-- > 0)
   {
      const auto [p, q] = way.front();
      way.pop_front();
      // Find the edge again: flips have moved it.
      int s = TriWith(p), k = -1;
      const int first = s;
      for (;;)
      {
         int m = 0;
         while (mTris[s].v[m] != p)
            m++;
         if (mTris[s].v[(m + 1) % 3] == q) { k = (m + 2) % 3; break; }
         if (mTris[s].v[(m + 2) % 3] == q) { k = (m + 1) % 3; break; }
         s = mTris[s].n[(m + 1) % 3];
         if (s < 0 || s == first)
            break;
      }
      if (k < 0)
         return false;
      const int o = mTris[s].n[k];
      int j = 0;
      while (mTris[o].n[j] != s)
         j++;
      const int c = mTris[s].v[k], d = mTris[o].v[j];
      const long long s1 = Side(c, d, p), s2 = Side(c, d, q);
      if (!((s1 > 0 && s2 < 0) || (s1 < 0 && s2 > 0)))
      {
         way.push_back({ p, q });
         continue;
      }
      Flip(s, k);
      if (c != a && c != b && d != a && d != b)
      {
         const long long c1 = Side(a, b, c), c2 = Side(a, b, d);
         if ((c1 > 0 && c2 < 0) || (c1 < 0 && c2 > 0))
            way.push_back({ c, d });
      }
   }
   if (!way.empty())
      return false;
   // The edge a-b exists now: mark it.
   int s = TriWith(a);
   const int first = s;
   do
   {
      int m = 0;
      while (mTris[s].v[m] != a)
         m++;
      if (mTris[s].v[(m + 1) % 3] == b || mTris[s].v[(m + 2) % 3] == b)
         return Constrain(a, b);
      s = mTris[s].n[(m + 1) % 3];
   } while (s >= 0 && s != first);
   return false;
}
