#include "RigidBodyNode.h"
#include "SimLimbs.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

#include "Transport.h"
#include "GeometryOpNodes.h"
#include "SimThreads.h"

namespace
{
   const std::vector<std::string> kColliderNames = { "Box", "Sphere", "Convex hull" };

   // 120 Hz, the same step as Cloth and Particle System.
   const float kFixedStep = 1.0f / 120.0f;
   const float kMaxCatchUp = 0.25f;
   const double kSnapshotEvery = 0.25;
   const size_t kMaxSnapshots = 4800;   // 20 minutes of quarter seconds
   const double kMaxRestartCatchUp = 30.0;
   // The body limit's range (maxBodies): ContactKey keeps a body index in 16 bits.
   const int kBodyLimit = 16000;
   // sleeping: under these for this long, with everything it touches, a body sleeps.
   const float kSleepSpeed = 0.05f, kSleepSpin = 0.1f, kSleepAfter = 0.5f;

   using Vec3 = RigidBodyNode::Vec3;
   using Quat = RigidBodyNode::Quat;
   using Plane = RigidBodyNode::Plane;
   using Body = RigidBodyNode::Body;

   struct Mat3 { float m[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }; };   // row major

   Vec3 V(float x, float y, float z) { Vec3 r; r.x = x; r.y = y; r.z = z; return r; }
   Vec3 operator+(Vec3 a, Vec3 b) { return V(a.x + b.x, a.y + b.y, a.z + b.z); }
   Vec3 operator-(Vec3 a, Vec3 b) { return V(a.x - b.x, a.y - b.y, a.z - b.z); }
   Vec3 operator*(Vec3 a, float s) { return V(a.x * s, a.y * s, a.z * s); }
   float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
   Vec3 Cross(Vec3 a, Vec3 b) { return V(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
   float Len(Vec3 a) { return std::sqrt(Dot(a, a)); }
   Vec3 Norm(Vec3 a) { const float l = Len(a); return l > 1e-12f ? a * (1.0f / l) : V(0, 1, 0); }

   Mat3 ToMat(const Quat& q)
   {
      Mat3 r;
      const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
      const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
      const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
      r.m[0] = 1 - 2 * (yy + zz); r.m[1] = 2 * (xy - wz);     r.m[2] = 2 * (xz + wy);
      r.m[3] = 2 * (xy + wz);     r.m[4] = 1 - 2 * (xx + zz); r.m[5] = 2 * (yz - wx);
      r.m[6] = 2 * (xz - wy);     r.m[7] = 2 * (yz + wx);     r.m[8] = 1 - 2 * (xx + yy);
      return r;
   }
   Vec3 Mul(const Mat3& a, Vec3 v)
   {
      return V(a.m[0] * v.x + a.m[1] * v.y + a.m[2] * v.z,
               a.m[3] * v.x + a.m[4] * v.y + a.m[5] * v.z,
               a.m[6] * v.x + a.m[7] * v.y + a.m[8] * v.z);
   }
   Vec3 MulT(const Mat3& a, Vec3 v)   // transpose, i.e. the inverse of a rotation
   {
      return V(a.m[0] * v.x + a.m[3] * v.y + a.m[6] * v.z,
               a.m[1] * v.x + a.m[4] * v.y + a.m[7] * v.z,
               a.m[2] * v.x + a.m[5] * v.y + a.m[8] * v.z);
   }

   Quat FromMat(const Mat3& r)
   {
      Quat q;
      const float* m = r.m;
      const float tr = m[0] + m[4] + m[8];
      if (tr > 0.0f)
      {
         const float s = std::sqrt(tr + 1.0f) * 2.0f;
         q.w = 0.25f * s; q.x = (m[7] - m[5]) / s; q.y = (m[2] - m[6]) / s; q.z = (m[3] - m[1]) / s;
      }
      else if (m[0] > m[4] && m[0] > m[8])
      {
         const float s = std::sqrt(1.0f + m[0] - m[4] - m[8]) * 2.0f;
         q.w = (m[7] - m[5]) / s; q.x = 0.25f * s; q.y = (m[1] + m[3]) / s; q.z = (m[2] + m[6]) / s;
      }
      else if (m[4] > m[8])
      {
         const float s = std::sqrt(1.0f + m[4] - m[0] - m[8]) * 2.0f;
         q.w = (m[2] - m[6]) / s; q.x = (m[1] + m[3]) / s; q.y = 0.25f * s; q.z = (m[5] + m[7]) / s;
      }
      else
      {
         const float s = std::sqrt(1.0f + m[8] - m[0] - m[4]) * 2.0f;
         q.w = (m[3] - m[1]) / s; q.x = (m[2] + m[6]) / s; q.y = (m[5] + m[7]) / s; q.z = 0.25f * s;
      }
      const float l = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
      q.w /= l; q.x /= l; q.y /= l; q.z /= l;
      return q;
   }

   // The piece's own axes, from its faces: the direction with the most face
   // area, then the most-area direction at right angles to it. Columns of the
   // result are those axes in world space, ordered and signed to sit closest to
   // x, y and z, so a piece that is already square to the world keeps the
   // identity. False when the faces give no two perpendicular directions.
   bool FaceFrame(const std::vector<Vec3>& p, const std::vector<unsigned int>& tris, Mat3& out)
   {
      struct Dir { Vec3 n; float area; };
      std::vector<Dir> dirs;
      for (size_t t = 0; t + 2 < tris.size(); t += 3)
      {
         Vec3 n = Cross(p[tris[t + 1]] - p[tris[t]], p[tris[t + 2]] - p[tris[t]]);
         const float l = Len(n);
         if (l < 1e-12f)
            continue;
         n = n * (1.0f / l);
         bool merged = false;
         for (Dir& d : dirs)
         {
            const float c = Dot(d.n, n);
            if (std::fabs(c) > 0.995f)
            {
               d.area += l;
               merged = true;
               break;
            }
         }
         if (!merged)
            dirs.push_back({ n, l });
      }
      if (dirs.size() < 2)
         return false;
      std::stable_sort(dirs.begin(), dirs.end(), [](const Dir& a, const Dir& b) { return a.area > b.area; });
      const Vec3 a1 = dirs[0].n;
      int second = -1;
      for (size_t i = 1; i < dirs.size(); i++)
         if (std::fabs(Dot(dirs[i].n, a1)) < 0.05f) { second = (int)i; break; }
      if (second < 0)
         return false;
      const Vec3 a3 = Norm(Cross(a1, dirs[(size_t)second].n));
      const Vec3 a2 = Cross(a3, a1);
      Vec3 cols[3] = { a1, a2, a3 };
      // Greedy: world x, y, z each take the free axis most parallel to it.
      const Vec3 world[3] = { V(1, 0, 0), V(0, 1, 0), V(0, 0, 1) };
      bool used[3] = { false, false, false };
      Vec3 picked[3];
      for (int w = 0; w < 3; w++)
      {
         int best = -1;
         float bestDot = -1.0f;
         for (int c = 0; c < 3; c++)
            if (!used[c] && std::fabs(Dot(cols[c], world[w])) > bestDot) { bestDot = std::fabs(Dot(cols[c], world[w])); best = c; }
         used[best] = true;
         picked[w] = Dot(cols[best], world[w]) < 0.0f ? cols[best] * -1.0f : cols[best];
      }
      if (Dot(Cross(picked[0], picked[1]), picked[2]) < 0.0f)
         picked[2] = picked[2] * -1.0f;
      for (int r = 0; r < 3; r++)
      {
         out.m[r * 3 + 0] = r == 0 ? picked[0].x : r == 1 ? picked[0].y : picked[0].z;
         out.m[r * 3 + 1] = r == 0 ? picked[1].x : r == 1 ? picked[1].y : picked[1].z;
         out.m[r * 3 + 2] = r == 0 ? picked[2].x : r == 1 ? picked[2].y : picked[2].z;
      }
      return true;
   }

   // The inertia of a box or sphere, per unit mass, in the body frame (diagonal).
   Vec3 UnitInertia(const Body& b)
   {
      if (b.sphere)
      {
         const float i = 0.4f * b.radius * b.radius;
         return V(i, i, i);
      }
      const float x = b.half.x, y = b.half.y, z = b.half.z;
      return V((y * y + z * z) / 3.0f, (x * x + z * z) / 3.0f, (x * x + y * y) / 3.0f);
   }

   struct Pose { Vec3 pos; Mat3 rot; };

   struct Contact
   {
      int a = -1, b = -1;       // b = -1: the world (ground or a wall)
      Vec3 p, n;                // n pushes a away; b gets the opposite push
      float depth = 0.0f;
      float vn0 = 0.0f;         // closing speed when the step began
      float jn = 0.0f, jt1 = 0.0f, jt2 = 0.0f;
      unsigned long long key = 0;   // the same body pair and feature next step
      Vec3 t1, t2;
      Vec3 ra, rb;              // from each body's centre to p
      bool limb = false;        // against a figure's limb, which moves at vb there
      Vec3 vb;
      // Effective mass along n, t1 and t2: fixed for the step (the poses do
      // not move while the impulses are solved), so worked out once.
      float mn = 0.0f, mt1 = 0.0f, mt2 = 0.0f;
   };

   // A convex hull as inward-bounded planes, by brute force over the triples
   // of a small point set. Only run when the input changes.
   void BuildHull(const std::vector<Vec3>& src, Body& body)
   {
      // Extreme points along a fixed set of directions keep the set small and
      // the choice deterministic.
      std::vector<Vec3> dirs;
      for (int x = -1; x <= 1; x++)
         for (int y = -1; y <= 1; y++)
            for (int z = -1; z <= 1; z++)
               if (x != 0 || y != 0 || z != 0)
                  dirs.push_back(Norm(V((float)x, (float)y, (float)z)));
      std::vector<Vec3> pts;
      for (const Vec3& d : dirs)
      {
         size_t best = 0;
         float bestDot = -1e30f;
         for (size_t i = 0; i < src.size(); i++)
         {
            const float t = Dot(src[i], d);
            if (t > bestDot + 1e-7f) { bestDot = t; best = i; }
         }
         bool dup = false;
         for (const Vec3& q : pts)
            if (Len(q - src[best]) < 1e-5f) { dup = true; break; }
         if (!dup)
            pts.push_back(src[best]);
      }

      Vec3 cent;
      for (const Vec3& p : pts) cent = cent + p;
      if (!pts.empty()) cent = cent * (1.0f / (float)pts.size());
      float scale = 1e-3f;
      for (const Vec3& p : pts) scale = std::max(scale, Len(p - cent));
      const float eps = scale * 1e-3f;

      body.planes.clear();
      for (size_t i = 0; i < pts.size(); i++)
         for (size_t j = i + 1; j < pts.size(); j++)
            for (size_t k = j + 1; k < pts.size(); k++)
            {
               Vec3 n = Cross(pts[j] - pts[i], pts[k] - pts[i]);
               const float l = Len(n);
               if (l < scale * scale * 1e-4f)
                  continue;
               n = n * (1.0f / l);
               if (Dot(n, cent - pts[i]) > 0.0f)
                  n = n * -1.0f;
               const float d = Dot(n, pts[i]);
               bool ok = true;
               for (const Vec3& p : pts)
                  if (Dot(n, p) > d + eps) { ok = false; break; }
               if (!ok)
                  continue;
               bool dup = false;
               for (const Plane& q : body.planes)
                  if (Dot(q.n, n) > 0.9995f && std::fabs(q.d - d) < eps * 4.0f) { dup = true; break; }
               if (!dup)
               {
                  Plane pl; pl.n = n; pl.d = d;
                  body.planes.push_back(pl);
               }
            }

      body.points = pts;
      // The centre of each flat face rests better than its corners alone.
      for (const Plane& pl : body.planes)
      {
         Vec3 c; int cnt = 0;
         for (const Vec3& p : pts)
            if (std::fabs(Dot(pl.n, p) - pl.d) < eps * 4.0f) { c = c + p; cnt++; }
         if (cnt >= 3)
            body.points.push_back(c * (1.0f / (float)cnt));
      }
   }

   void BuildBox(Body& body)
   {
      const Vec3 h = body.half;
      body.planes.clear();
      const Vec3 axes[3] = { V(1, 0, 0), V(0, 1, 0), V(0, 0, 1) };
      const float ext[3] = { h.x, h.y, h.z };
      for (int a = 0; a < 3; a++)
      {
         Plane p; p.n = axes[a]; p.d = ext[a];
         body.planes.push_back(p);
         p.n = axes[a] * -1.0f;
         body.planes.push_back(p);
      }
      // Corners, edge midpoints and face centres.
      body.points.clear();
      for (int x = -1; x <= 1; x++)
         for (int y = -1; y <= 1; y++)
            for (int z = -1; z <= 1; z++)
               if (x != 0 || y != 0 || z != 0)
                  body.points.push_back(V(x * h.x, y * h.y, z * h.z));
   }

   // Everything below works on a pose snapshot taken at the start of a step.
   struct World
   {
      std::vector<Pose> poses;
   };

   // Does `p` (world space) sit inside the convex body? On a hit, pushes the
   // point out along the face it is closest to leaving through.
   bool PointInside(const Body& b, const Pose& pose, Vec3 p, Vec3& outN, float& depth)
   {
      const Vec3 l = MulT(pose.rot, p - pose.pos);
      float best = -1e30f;
      int bestPlane = -1;
      for (size_t i = 0; i < b.planes.size(); i++)
      {
         const float d = Dot(b.planes[i].n, l) - b.planes[i].d;
         if (d > 0.0f)
            return false;   // outside one face is outside the body
         if (d > best) { best = d; bestPlane = (int)i; }
      }
      if (bestPlane < 0)
         return false;
      outN = Mul(pose.rot, b.planes[(size_t)bestPlane].n);
      depth = -best;
      return true;
   }

   // Is all of P's sample ball clear of one of Q's faces? Then none of P's
   // points can be inside Q. The slack is well past the rounding in where a
   // point lands, so this only skips tests that would all say no.
   bool PointsClear(const Body& P, const Pose& pp, const Body& Q, const Pose& pq)
   {
      const Vec3 l = MulT(pq.rot, pp.pos - pq.pos);
      const float clear = P.pointRadius + 1e-5f * (Len(pp.pos) + Len(pq.pos) + P.pointRadius + Q.boundRadius);
      for (const Plane& q : Q.planes)
         if (Dot(q.n, l) - q.d > clear)
            return true;
      return false;
   }

   // Body a, body b (-1 the world, with the plane in the feature's high bits)
   // and the sample point: what makes a contact the same one from step to step.
   unsigned long long ContactKey(int a, int b, unsigned int feature)
   {
      return ((unsigned long long)(unsigned int)a << 48) | ((unsigned long long)(unsigned int)(b + 1) << 32) | feature;
   }

   void CollidePair(const std::vector<Body>& bodies, const std::vector<Pose>& poses, int ia, int ib,
                    std::vector<Contact>& out)
   {
      const Body& A = bodies[(size_t)ia];
      const Body& B = bodies[(size_t)ib];
      const Pose& pa = poses[(size_t)ia];
      const Pose& pb = poses[(size_t)ib];
      const float reach = A.boundRadius + B.boundRadius;
      if (Len(pa.pos - pb.pos) > reach)
         return;

      auto add = [&](int a, int b, Vec3 p, Vec3 n, float depth, unsigned int feature)
      {
         Contact c; c.a = a; c.b = b; c.p = p; c.n = n; c.depth = depth;
         c.key = ContactKey(a, b, feature);
         out.push_back(c);
      };

      if (A.sphere && B.sphere)
      {
         const Vec3 d = pa.pos - pb.pos;
         const float l = Len(d);
         const float pen = A.radius + B.radius - l;
         if (pen > 0.0f)
         {
            const Vec3 n = l > 1e-8f ? d * (1.0f / l) : V(0, 1, 0);
            add(ia, ib, pb.pos + n * B.radius, n, pen, 0);
         }
         return;
      }

      // A sphere against a convex body: the centre against the faces, and the
      // body's points against the sphere (which is what catches its corners).
      auto sphereVsPoly = [&](int is, const Body& S, const Pose& ps, int ip, const Body& P, const Pose& pp)
      {
         const Vec3 l = MulT(pp.rot, ps.pos - pp.pos);
         float best = -1e30f;
         int bestPlane = -1;
         for (size_t i = 0; i < P.planes.size(); i++)
         {
            const float d = Dot(P.planes[i].n, l) - P.planes[i].d;
            if (d > best) { best = d; bestPlane = (int)i; }
         }
         if (bestPlane >= 0 && best < S.radius)
         {
            const Vec3 n = Mul(pp.rot, P.planes[(size_t)bestPlane].n);
            add(is, ip, ps.pos - n * S.radius, n, S.radius - best, 0);
         }
         for (size_t k = 0; k < P.points.size(); k++)
         {
            const Vec3 w = pp.pos + Mul(pp.rot, P.points[k]);
            const Vec3 d = w - ps.pos;
            const float dl = Len(d);
            if (dl < S.radius && dl > 1e-8f)
               add(ip, is, w, d * (1.0f / dl), S.radius - dl, (unsigned int)k);
         }
      };
      if (A.sphere) { sphereVsPoly(ia, A, pa, ib, B, pb); return; }
      if (B.sphere) { sphereVsPoly(ib, B, pb, ia, A, pa); return; }

      const bool skipA = PointsClear(A, pa, B, pb), skipB = PointsClear(B, pb, A, pa);
      for (size_t k = 0; !skipA && k < A.points.size(); k++)
      {
         const Vec3 w = pa.pos + Mul(pa.rot, A.points[k]);
         Vec3 n; float depth;
         if (PointInside(B, pb, w, n, depth))
            add(ia, ib, w, n, depth, (unsigned int)k);
      }
      for (size_t k = 0; !skipB && k < B.points.size(); k++)
      {
         const Vec3 w = pb.pos + Mul(pb.rot, B.points[k]);
         Vec3 n; float depth;
         if (PointInside(A, pa, w, n, depth))
            add(ib, ia, w, n, depth, (unsigned int)k);
      }
   }
}

namespace
{
   // Broad phase: the body pairs whose bounding spheres could touch, in the
   // order the all-pairs loop visits them (i, then j > i). A sweep along x
   // over each body's sphere, padded a little so rounding never drops a pair
   // the exact test in CollidePair would keep; CollidePair still does that
   // test, so the contacts found are the same, in the same order.
   void CandidatePairs(const std::vector<Body>& bodies, const std::vector<Pose>& poses,
                       std::vector<std::pair<unsigned int, unsigned int>>& out)
   {
      out.clear();
      const size_t n = bodies.size();
      if (n < 2)
         return;
      if (n <= 24)
      {
         for (size_t i = 0; i < n; i++)
            for (size_t j = i + 1; j < n; j++)
               out.push_back({ (unsigned int)i, (unsigned int)j });
         return;
      }
      struct Span { float lo, hi; unsigned int i; };
      std::vector<Span> spans(n);
      for (size_t i = 0; i < n; i++)
      {
         const float r = bodies[i].boundRadius;
         const float x = poses[i].pos.x;
         const float pad = 1e-4f + std::fabs(r) * 1e-4f + std::fabs(x) * 1e-6f;
         spans[i] = { x - r - pad, x + r + pad, (unsigned int)i };
      }
      std::sort(spans.begin(), spans.end(), [](const Span& a, const Span& b) {
         return a.lo < b.lo || (a.lo == b.lo && a.i < b.i);
      });
      for (size_t a = 0; a < n; a++)
         for (size_t b = a + 1; b < n && spans[b].lo <= spans[a].hi; b++)
         {
            const unsigned int i = std::min(spans[a].i, spans[b].i), j = std::max(spans[a].i, spans[b].i);
            // CollidePair's own first test: most x neighbours fail it, and a
            // failed pair is one less to sort.
            if (Len(poses[i].pos - poses[j].pos) > bodies[i].boundRadius + bodies[j].boundRadius)
               continue;
            out.push_back({ i, j });
         }
      std::sort(out.begin(), out.end());
   }

   // CollidePair over every candidate, split across threads, with the
   // contacts joined back in candidate order.
   void CollidePairs(const std::vector<Body>& bodies, const std::vector<Pose>& poses,
                     const std::vector<std::pair<unsigned int, unsigned int>>& pairs, std::vector<Contact>& out)
   {
      constexpr size_t kChunk = 128;
      const size_t chunks = (pairs.size() + kChunk - 1) / kChunk;
      if (chunks < 2)
      {
         for (const auto& pr : pairs)
            CollidePair(bodies, poses, (int)pr.first, (int)pr.second, out);
         return;
      }
      std::vector<std::vector<Contact>> found(chunks);
      SimThreads::ParallelFor(chunks, 1, [&](size_t begin, size_t end)
      {
         for (size_t c = begin; c < end; c++)
            for (size_t k = c * kChunk; k < std::min(pairs.size(), (c + 1) * kChunk); k++)
               CollidePair(bodies, poses, (int)pairs[k].first, (int)pairs[k].second, found[c]);
      });
      for (const auto& f : found)
         out.insert(out.end(), f.begin(), f.end());
   }

   // The contact iterations with later ones started before earlier ones end,
   // wherever they touch different bodies: the same impulses, to the bit.
   // World contacts come first in the list, then body pairs, so those are the
   // two lists of a pass. False when it is not worth it (few contacts, or
   // pairs in an order where each pass would wait for most of the last).
   template <typename Solve>
   bool SolveOverlapped(const std::vector<Contact>& contacts, size_t bodies, int iters, const Solve& solve)
   {
      if (contacts.size() < 256 || iters < 2 || SimThreads::FastTeam() < 2)
         return false;
      size_t split = 0;
      while (split < contacts.size() && contacts[split].b < 0)
         split++;
      const size_t first[2] = { 0, split };
      const size_t count[2] = { split, contacts.size() - split };
      constexpr size_t kBlock = 32;
      std::vector<size_t> last[2], need[2][2];
      for (int y = 0; y < 2; y++)
      {
         last[y].assign(bodies, 0);
         for (size_t i = 0; i < count[y]; i++)
         {
            const Contact& c = contacts[first[y] + i];
            last[y][(size_t)c.a] = i + 1;
            if (c.b >= 0)
               last[y][(size_t)c.b] = i + 1;
         }
      }
      for (int x = 0; x < 2; x++)
         for (int y = 0; y < 2; y++)
         {
            need[x][y].assign((count[x] + kBlock - 1) / kBlock, 0);
            size_t most = 0;
            for (size_t i = 0; i < count[x]; i++)
            {
               const Contact& c = contacts[first[x] + i];
               most = std::max(most, last[y][(size_t)c.a]);
               if (c.b >= 0)
                  most = std::max(most, last[y][(size_t)c.b]);
               need[x][y][i / kBlock] = most;
            }
         }
      double trail = 0.0;
      for (size_t b = 0; b < need[1][1].size(); b++)
         trail += (double)need[1][1][b] - (double)(b * kBlock);
      if (!need[1][1].empty() && trail / (double)need[1][1].size() > 0.6 * (double)count[1])
         return false;
      SimThreads::Pipeline(iters, 2, count, kBlock,
         [&](int x, int y, size_t b) { return need[x][y][b]; },
         [&](int x, size_t begin, size_t end) { solve(first[x] + begin, first[x] + end); });
      return true;
   }
}

const std::vector<std::string>& RigidBodyNode::ColliderNames() { return kColliderNames; }

size_t RigidBodyNode::SleepingCount() const
{
   size_t n = 0;
   for (const Body& b : mBodies)
      n += b.asleep ? 1 : 0;
   return n;
}

void RigidBodyNode::RebuildFromInput()
{
   mMesh = Mesh();
   mBodies.clear();
   if (input == nullptr)
      return;

   Mesh srcLocal;
   if (InstanceOnPointsNode* instancer = FindInstancer(input))
      srcLocal = MeshOps::RealizeInstances(input->GetMesh(), ResolveInstanceTransforms(input, instancer),
                                           input->GetInstanceGroupMatrix(), &instancer->InstanceColors(), 256);
   else
      srcLocal = input->GetMesh();
   if (srcLocal.Empty())
      return;

   const Mesh src = MeshOps::Transform(srcLocal, input->GetModelMatrix());
   mMesh = src;

   // Pieces: vertices that share a position are one point, and triangles join
   // the points they touch. Each connected piece is a body.
   const std::vector<unsigned int> weld = MeshOps::BuildWeldMap(src);
   std::vector<unsigned int> parent(src.vertices.size());
   std::iota(parent.begin(), parent.end(), 0u);
   auto find = [&](unsigned int x)
   {
      while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; }
      return x;
   };
   auto join = [&](unsigned int a, unsigned int b)
   {
      a = find(a); b = find(b);
      if (a != b) parent[std::max(a, b)] = std::min(a, b);   // lowest index wins
   };
   for (size_t i = 0; i < weld.size(); i++)
      join((unsigned int)i, weld[i]);
   for (size_t t = 0; t + 2 < src.indices.size(); t += 3)
   {
      join(src.indices[t], src.indices[t + 1]);
      join(src.indices[t], src.indices[t + 2]);
   }

   std::map<unsigned int, size_t> bodyOf;   // root -> body, in order of lowest vertex
   for (size_t i = 0; i < src.vertices.size(); i++)
   {
      const unsigned int root = find((unsigned int)i);
      auto it = bodyOf.find(root);
      size_t index;
      if (it == bodyOf.end())
      {
         index = std::min(mBodies.size(), (size_t)std::clamp(maxBodies, 1, kBodyLimit) - 1);
         if (index == mBodies.size())
            mBodies.emplace_back();
         bodyOf[root] = index;
      }
      else
         index = it->second;
      mBodies[index].verts.push_back((unsigned int)i);
   }

   // Each body's triangles, for its face frame.
   std::vector<int> bodyOfVertex(src.vertices.size(), -1);
   for (size_t bi = 0; bi < mBodies.size(); bi++)
      for (unsigned int vi : mBodies[bi].verts)
         bodyOfVertex[vi] = (int)bi;
   std::vector<std::vector<unsigned int>> bodyTris(mBodies.size());
   for (size_t t = 0; t + 2 < src.indices.size(); t += 3)
   {
      const int bi = bodyOfVertex[src.indices[t]];
      if (bi >= 0)
         for (int k = 0; k < 3; k++)
            bodyTris[(size_t)bi].push_back(src.indices[t + (size_t)k]);
   }
   std::vector<Vec3> world(src.vertices.size());
   for (size_t i = 0; i < src.vertices.size(); i++)
      world[i] = V(src.vertices[i].px, src.vertices[i].py, src.vertices[i].pz);

   for (size_t bi = 0; bi < mBodies.size(); bi++)
   {
      Body& b = mBodies[bi];
      // The box (and the hull's frame and inertia) sits on the piece's own
      // axes when that box is tighter than the world-aligned one, so a turned
      // cube is a turned cube and not its larger axis-aligned bounds.
      auto bounds = [&](const Mat3& r, Vec3& lo, Vec3& hi)
      {
         lo = V(1e30f, 1e30f, 1e30f);
         hi = V(-1e30f, -1e30f, -1e30f);
         for (unsigned int vi : b.verts)
         {
            const Vec3 l = MulT(r, world[vi]);
            lo = V(std::min(lo.x, l.x), std::min(lo.y, l.y), std::min(lo.z, l.z));
            hi = V(std::max(hi.x, l.x), std::max(hi.y, l.y), std::max(hi.z, l.z));
         }
      };
      Mat3 frame;
      Vec3 lo, hi;
      bounds(frame, lo, hi);
      Mat3 faces;
      if (collider != kSphere && FaceFrame(world, bodyTris[bi], faces))
      {
         Vec3 flo, fhi;
         bounds(faces, flo, fhi);
         const Vec3 e = hi - lo, fe = fhi - flo;
         if (fe.x * fe.y * fe.z < e.x * e.y * e.z * 0.99f)
         {
            frame = faces;
            lo = flo;
            hi = fhi;
         }
      }
      b.pos = Mul(frame, (lo + hi) * 0.5f);
      b.rot = FromMat(frame);
      b.half = V(std::max(0.005f, (hi.x - lo.x) * 0.5f), std::max(0.005f, (hi.y - lo.y) * 0.5f),
                 std::max(0.005f, (hi.z - lo.z) * 0.5f));
      b.local.reserve(b.verts.size());
      b.localNormal.reserve(b.verts.size());
      for (unsigned int vi : b.verts)
      {
         const Vertex& v = src.vertices[vi];
         b.local.push_back(MulT(frame, world[vi] - b.pos));
         b.localNormal.push_back(MulT(frame, V(v.nx, v.ny, v.nz)));
      }

      b.sphere = (collider == kSphere);
      if (b.sphere)
      {
         b.radius = std::max(b.half.x, std::max(b.half.y, b.half.z));
         b.boundRadius = b.radius;
         continue;
      }
      if (collider == kHull)
      {
         BuildHull(b.local, b);
         if (b.planes.size() < 4)
            BuildBox(b);
      }
      else
         BuildBox(b);
      b.boundRadius = 0.0f;
      for (const Vec3& p : b.local)
         b.boundRadius = std::max(b.boundRadius, Len(p));
      b.pointRadius = 0.0f;
      for (const Vec3& p : b.points)
         b.pointRadius = std::max(b.pointRadius, Len(p));
   }
}

void RigidBodyNode::Reset()
{
   // Back to the rest pose: the bodies are rebuilt from the input, then given
   // their starting velocity and spin.
   RebuildFromInput();
   for (Body& b : mBodies)
   {
      b.vel = V(velX, velY, velZ);
      b.spin = V(spinX, spinY, spinZ);
   }
   mWarm.clear();
   mAccumulator = 0.0f;
   mElapsed = 0.0f;
   mLastBeats = -1.0;
   mKickDone = false;
   mSnapshots.clear();
   mRevision = NextMeshRevision();
}

void RigidBodyNode::Step(float dt)
{
   const size_t n = mBodies.size();
   if (n == 0)
      return;

   const float m = std::max(0.001f, mass);
   const float invMass = 1.0f / m;
   const Vec3 g = V(gravityX, gravityY, gravityZ);

   if (!mKickDone && mElapsed >= kickTime)
   {
      mKickDone = true;
      for (size_t i = 0; i < mBodies.size(); i++)
      {
         if (kickBody > 0 && i + 1 != (size_t)kickBody)
            continue;
         Body& b = mBodies[i];
         b.vel = b.vel + V(kickX, kickY, kickZ);
         b.asleep = false;
         b.stillFor = 0.0f;
      }
   }
   const bool sleep = sleeping;
   if (!sleep)
      for (Body& b : mBodies)
         b.asleep = false;

   // Velocities first, then contacts from the current positions, then the
   // positions move with the corrected velocities.
   const float ld = 1.0f / (1.0f + linearDamping * dt * 10.0f);
   const float ad = 1.0f / (1.0f + angularDamping * dt * 10.0f);
   std::vector<Pose> poses(n);
   std::vector<std::pair<unsigned int, unsigned int>> candidates;
   std::vector<Contact> pairContacts;
   if (sleep)
   {
      // Sleeping: pairs first, from the poses, so a body hit by an awake one
      // wakes before this step's gravity and ground contacts are made.
      for (size_t i = 0; i < n; i++)
      {
         poses[i].pos = mBodies[i].pos;
         poses[i].rot = ToMat(mBodies[i].rot);
      }
      CandidatePairs(mBodies, poses, candidates);
      for (const auto& pr : candidates)
         if (!(mBodies[pr.first].asleep && mBodies[pr.second].asleep))
            CollidePair(mBodies, poses, (int)pr.first, (int)pr.second, pairContacts);
      for (const Contact& c : pairContacts)
         if (c.b >= 0)
            for (int idx : { c.a, c.b })
               if (mBodies[(size_t)idx].asleep)
               {
                  mBodies[(size_t)idx].asleep = false;
                  mBodies[(size_t)idx].stillFor = 0.0f;
               }
   }
   for (Body& b : mBodies)
   {
      if (b.asleep)
         continue;
      b.vel = (b.vel + g * dt) * ld;
      b.spin = b.spin * ad;
   }

   std::vector<Vec3> invI(n);
   for (size_t i = 0; i < n; i++)
   {
      poses[i].pos = mBodies[i].pos;
      poses[i].rot = ToMat(mBodies[i].rot);
      const Vec3 ui = UnitInertia(mBodies[i]);
      invI[i] = V(1.0f / (ui.x * m), 1.0f / (ui.y * m), 1.0f / (ui.z * m));
   }
   auto applyInvI = [&](size_t i, Vec3 v)
   {
      const Vec3 l = MulT(poses[i].rot, v);
      return Mul(poses[i].rot, V(l.x * invI[i].x, l.y * invI[i].y, l.z * invI[i].z));
   };

   std::vector<Contact> contacts;
   // The world: ground and walls are half-spaces; a point is in contact when
   // it is past the plane.
   struct HalfSpace { Vec3 n; float s; };
   std::vector<HalfSpace> world;
   if (groundEnabled)
      world.push_back({ V(0, 1, 0), groundHeight });
   if (wallsEnabled)
   {
      world.push_back({ V(1, 0, 0), -wallSize });
      world.push_back({ V(-1, 0, 0), -wallSize });
      world.push_back({ V(0, 0, 1), -wallSize });
      world.push_back({ V(0, 0, -1), -wallSize });
   }
   for (size_t i = 0; i < n; i++)
   {
      const Body& b = mBodies[i];
      if (b.asleep)
         continue;
      for (size_t hi = 0; hi < world.size(); hi++)
      {
         const HalfSpace& h = world[hi];
         if (b.sphere)
         {
            const float pen = h.s - (Dot(h.n, b.pos) - b.radius);
            if (pen > 0.0f)
            {
               Contact c; c.a = (int)i; c.b = -1; c.n = h.n; c.depth = pen;
               c.p = b.pos - h.n * b.radius;
               c.key = ContactKey((int)i, -1, (unsigned int)hi << 16);
               contacts.push_back(c);
            }
            continue;
         }
         if (Dot(h.n, b.pos) - b.boundRadius > h.s)
            continue;
         for (size_t k = 0; k < b.points.size(); k++)
         {
            const Vec3 w = b.pos + Mul(poses[i].rot, b.points[k]);
            const float pen = h.s - Dot(h.n, w);
            if (pen > 0.0f)
            {
               Contact c; c.a = (int)i; c.b = -1; c.n = h.n; c.depth = pen; c.p = w;
               c.key = ContactKey((int)i, -1, ((unsigned int)hi << 16) | (unsigned int)k);
               contacts.push_back(c);
            }
         }
      }
   }
   // A figure's limbs: thick lines, tested at points along them. The figure takes part as one more body with its own
   // weight that does not turn; what it was pushed by goes back to it after the step.
   ISimLimbs* figure = dynamic_cast<ISimLimbs*>(pusher);
   Vec3 figureVel = V(0, 0, 0);
   const float invFigure = figure != nullptr ? 1.0f / std::max(0.1f, figure->LimbsWeight()) : 0.0f;
   bool touched = false;
   if (figure != nullptr)
   {
      unsigned int feature = 1u << 30;
      for (const ISimLimbs::Limb& l : figure->Limbs())
      {
         const Vec3 a = V(l.a[0], l.a[1], l.a[2]), ab = V(l.b[0], l.b[1], l.b[2]) - a;
         const Vec3 va = V(l.va[0], l.va[1], l.va[2]), vab = V(l.vb[0], l.vb[1], l.vb[2]) - va;
         const int along = std::max(1, std::min(8, (int)std::ceil(Len(ab) / std::max(1e-4f, l.r))));
         for (int k = 0; k <= along; k++, feature++)
         {
            const float t = (float)k / (float)along;
            const Vec3 at = a + ab * t;
            for (size_t i = 0; i < n; i++)
            {
               Body& b = mBodies[i];
               const Vec3 d = at - b.pos;
               const float reach = (b.sphere ? b.radius : b.boundRadius) + l.r, far = Len(d);
               if (far >= reach)
                  continue;
               Vec3 out;          // from the body to the limb
               float gap;         // from the body's surface to the limb's middle
               if (b.sphere)
                  out = far > 1e-6f ? d * (1.0f / far) : V(0, 1, 0), gap = far - b.radius;
               else
               {
                  const Vec3 q = MulT(poses[i].rot, d);
                  gap = -1e30f;
                  Vec3 face = V(0, 1, 0);
                  for (const Plane& p : b.planes)
                  {
                     const float past = Dot(p.n, q) - p.d;
                     if (past > gap)
                        gap = past, face = p.n;
                  }
                  out = Mul(poses[i].rot, face);
               }
               if (gap >= l.r || gap < -1e29f)
                  continue;
               Contact c; c.a = (int)i; c.b = -1; c.n = out * -1.0f; c.depth = l.r - gap; c.p = at - out * gap;
               c.key = ContactKey((int)i, -1, feature);
               c.limb = true, c.vb = va + vab * t;
               contacts.push_back(c);
               b.asleep = false, b.stillFor = 0.0f;
               touched = true;
            }
         }
      }
   }
   if (sleep)
      contacts.insert(contacts.end(), pairContacts.begin(), pairContacts.end());
   else
   {
      CandidatePairs(mBodies, poses, candidates);
      CollidePairs(mBodies, poses, candidates, contacts);
   }

   for (Contact& c : contacts)
   {
      const Body& a = mBodies[(size_t)c.a];
      c.ra = c.p - a.pos;
      if (c.b >= 0)
         c.rb = c.p - mBodies[(size_t)c.b].pos;
      Vec3 va = a.vel + Cross(a.spin, c.p - a.pos);
      if (c.b >= 0)
      {
         const Body& b = mBodies[(size_t)c.b];
         va = va - (b.vel + Cross(b.spin, c.p - b.pos));
      }
      if (c.limb)
         va = va - c.vb;
      c.vn0 = Dot(va, c.n);
      const Vec3 ref = std::fabs(c.n.y) < 0.9f ? V(0, 1, 0) : V(1, 0, 0);
      c.t1 = Norm(Cross(c.n, ref));
      c.t2 = Cross(c.n, c.t1);
   }

   const float slop = 0.002f;
   const float beta = 0.2f / dt;
   const int iters = std::max(1, std::min(100, iterations));
   const float mu = std::max(0.0f, friction);
   const float e = std::max(0.0f, std::min(1.0f, bounce));

   auto effMass = [&](const Contact& c, Vec3 dir)
   {
      const size_t ia = (size_t)c.a;
      const Vec3 ra = c.p - mBodies[ia].pos;
      const Vec3 rna = Cross(ra, dir);
      float k = invMass + Dot(Cross(applyInvI(ia, rna), ra), dir);
      if (c.b >= 0)
      {
         const size_t ib = (size_t)c.b;
         const Vec3 rb = c.p - mBodies[ib].pos;
         const Vec3 rnb = Cross(rb, dir);
         k += invMass + Dot(Cross(applyInvI(ib, rnb), rb), dir);
      }
      if (c.limb)
         k += invFigure;
      return k > 1e-12f ? 1.0f / k : 0.0f;
   };
   auto relVel = [&](const Contact& c)
   {
      const Body& a = mBodies[(size_t)c.a];
      Vec3 v = a.vel + Cross(a.spin, c.ra);
      if (c.b >= 0)
      {
         const Body& b = mBodies[(size_t)c.b];
         v = v - (b.vel + Cross(b.spin, c.rb));
      }
      if (c.limb)
         v = v - (c.vb + figureVel);
      return v;
   };
   auto apply = [&](const Contact& c, Vec3 impulse)
   {
      Body& a = mBodies[(size_t)c.a];
      a.vel = a.vel + impulse * invMass;
      a.spin = a.spin + applyInvI((size_t)c.a, Cross(c.ra, impulse));
      if (c.b >= 0)
      {
         Body& b = mBodies[(size_t)c.b];
         b.vel = b.vel - impulse * invMass;
         b.spin = b.spin - applyInvI((size_t)c.b, Cross(c.rb, impulse));
      }
      if (c.limb)
         figureVel = figureVel - impulse * invFigure;
   };

   for (Contact& c : contacts)
   {
      c.mt1 = effMass(c, c.t1);
      c.mt2 = effMass(c, c.t2);
      c.mn = effMass(c, c.n);
   }

   // Nobody pushes harder than about their own weight: past that the figure gives way, however heavy the piece is.
   // Without this, limbs that keep walking into something that will not move collect a push that throws the figure.
   int limbs = 0;
   for (const Contact& c : contacts)
      limbs += c.limb ? 1 : 0;
   const float limbMost = limbs > 0 ? figure->LimbsWeight() * 9.8f * dt / (float)limbs : 0.0f;

   // Warm start: a contact that was there last step begins with last step's
   // impulses, so a resting stack carries its weight from the first iteration
   // instead of sinking a little and sliding a little every step.
   for (Contact& c : contacts)
   {
      const auto it = mWarm.find(c.key);
      if (it == mWarm.end())
         continue;
      c.jn = c.limb ? std::min(it->second.x, limbMost) : it->second.x;
      const float limit = mu * c.jn;
      c.jt1 = std::max(-limit, std::min(limit, it->second.y));
      c.jt2 = std::max(-limit, std::min(limit, it->second.z));
      apply(c, c.n * c.jn + c.t1 * c.jt1 + c.t2 * c.jt2);
   }

   auto solve = [&](size_t begin, size_t end)
   {
      for (size_t ci = begin; ci < end; ci++)
      {
         Contact& c = contacts[ci];
         // Friction first, limited by the normal impulse built up so far, so
         // the normal constraint always gets the last word.
         const Vec3 dirs[2] = { c.t1, c.t2 };
         float* acc[2] = { &c.jt1, &c.jt2 };
         const float mass[2] = { c.mt1, c.mt2 };
         for (int k = 0; k < 2; k++)
         {
            const float vt = Dot(relVel(c), dirs[k]);
            float j = -vt * mass[k];
            const float limit = mu * c.jn;
            const float old = *acc[k];
            *acc[k] = std::max(-limit, std::min(limit, old + j));
            apply(c, dirs[k] * (*acc[k] - old));
         }
         const float vn = Dot(relVel(c), c.n);
         float target = beta * std::max(0.0f, c.depth - slop);
         if (c.vn0 < -1.0f)
            target = std::max(target, -e * c.vn0);
         const float j = (target - vn) * c.mn;
         const float old = c.jn;
         c.jn = std::max(0.0f, old + j);
         if (c.limb)
            c.jn = std::min(c.jn, limbMost);
         apply(c, c.n * (c.jn - old));
      }
   };
   if (touched || !SolveOverlapped(contacts, n, iters, solve))
      for (int it = 0; it < iters; it++)
         solve(0, contacts.size());
   if (touched)
   {
      const Vec3 j = figureVel * (1.0f / invFigure);
      const float back[3] = { j.x, j.y, j.z };
      figure->Bumped(back);
   }
   mWarm.clear();
   for (const Contact& c : contacts)
      mWarm[c.key] = V(c.jn, c.jt1, c.jt2);

   for (size_t i = 0; i < n; i++)
   {
      Body& b = mBodies[i];
      if (b.asleep)
         continue;
      b.pos = b.pos + b.vel * dt;
      const Quat q = b.rot;
      const Vec3 w = b.spin;
      Quat dq;   // 0.5 * (0, w) * q
      dq.w = 0.5f * (-w.x * q.x - w.y * q.y - w.z * q.z);
      dq.x = 0.5f * (w.x * q.w + w.y * q.z - w.z * q.y);
      dq.y = 0.5f * (w.y * q.w + w.z * q.x - w.x * q.z);
      dq.z = 0.5f * (w.z * q.w + w.x * q.y - w.y * q.x);
      Quat r;
      r.w = q.w + dq.w * dt; r.x = q.x + dq.x * dt; r.y = q.y + dq.y * dt; r.z = q.z + dq.z * dt;
      const float l = std::sqrt(r.w * r.w + r.x * r.x + r.y * r.y + r.z * r.z);
      if (l > 1e-12f)
      {
         r.w /= l; r.x /= l; r.y /= l; r.z /= l;
         b.rot = r;
      }
   }

   // A body that is touching something and has all but stopped is put to rest,
   // so a stack settles instead of shimmering.
   std::vector<char> touching(n, 0);
   for (const Contact& c : contacts)
   {
      touching[(size_t)c.a] = 1;
      if (c.b >= 0) touching[(size_t)c.b] = 1;
   }
   for (size_t i = 0; i < n; i++)
   {
      Body& b = mBodies[i];
      if (touching[i] && Len(b.vel) < 0.05f && Len(b.spin) < 0.1f)
      {
         b.vel = b.vel * 0.9f;
         b.spin = b.spin * 0.9f;
      }
   }

   if (!sleep)
      return;
   // A body slow and touching something counts its still time; a group of
   // bodies resting on each other sleeps together once every one has been
   // still long enough, so a pile never sleeps under a body still sliding.
   for (size_t i = 0; i < n; i++)
   {
      Body& b = mBodies[i];
      if (b.asleep)
         continue;
      const bool still = touching[i] && Len(b.vel) < kSleepSpeed && Len(b.spin) < kSleepSpin;
      b.stillFor = still ? b.stillFor + dt : 0.0f;
   }
   std::vector<unsigned int> group(n);
   std::iota(group.begin(), group.end(), 0u);
   auto root = [&](unsigned int x)
   {
      while (group[x] != x) { group[x] = group[group[x]]; x = group[x]; }
      return x;
   };
   for (const Contact& c : contacts)
      if (c.b >= 0)
      {
         const unsigned int ra = root((unsigned int)c.a), rb = root((unsigned int)c.b);
         if (ra != rb)
            group[std::max(ra, rb)] = std::min(ra, rb);
      }
   std::vector<char> ready(n, 1);
   for (size_t i = 0; i < n; i++)
      if (!mBodies[i].asleep && mBodies[i].stillFor < kSleepAfter)
         ready[root((unsigned int)i)] = 0;
   for (size_t i = 0; i < n; i++)
   {
      Body& b = mBodies[i];
      if (!b.asleep && ready[root((unsigned int)i)])
      {
         b.asleep = true;
         b.vel = V(0, 0, 0);
         b.spin = V(0, 0, 0);
      }
   }
}

void RigidBodyNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;

   if (auto* upstream = dynamic_cast<INode*>(input))
      upstream->CookIfNeeded(frameId);
   if (auto* walker = dynamic_cast<INode*>(pusher))
      walker->CookIfNeeded(frameId);

   if (bypassed)
   {
      mCookWarning.clear();
      return;
   }
   mCookWarning = DescribeGeometryMismatch(input, GeometryRequirement::kMeshSurface);

   // Rebuilt only when the incoming topology, the input transform or the
   // collider changes; an input that merely moved its vertices keeps the
   // running simulation.
   const unsigned long long upstreamRevision = input ? input->MeshRevision() : 0;
   const Mat4 inputModel = input ? input->GetModelMatrix() : Mat4::Identity();
   size_t vertexCount = 0, indexCount = 0;
   InstanceOnPointsNode* instancer = input ? FindInstancer(input) : nullptr;
   if (instancer != nullptr)
   {
      const std::vector<Mat4>& xforms = ResolveInstanceTransforms(input, instancer);
      const size_t instCount = std::min((size_t)256, xforms.size());
      const Mesh& peek = input->GetMesh();
      vertexCount = peek.vertices.size() * instCount;
      indexCount = peek.indices.size() * instCount;
   }
   else if (input != nullptr)
   {
      const Mesh& peek = input->GetMesh();
      vertexCount = peek.vertices.size();
      indexCount = peek.indices.size();
   }
   const bool topologyChanged = vertexCount != mBuiltVertexCount || indexCount != mBuiltIndexCount;
   if (!mHasBuilt || mBuiltInput != (const void*)input ||
       (mBuiltUpstream != upstreamRevision && topologyChanged) ||
       mBuiltCollider != collider || mBuiltMaxBodies != maxBodies || !(mBuiltInputModel == inputModel))
   {
      Reset();
      mBuiltInput = input;
      mBuiltUpstream = upstreamRevision;
      mBuiltCollider = collider;
      mBuiltMaxBodies = maxBodies;
      mBuiltInputModel = inputModel;
      mBuiltVertexCount = vertexCount;
      mBuiltIndexCount = indexCount;
      mHasBuilt = true;
   }
   else
      mBuiltUpstream = upstreamRevision;

   if (mBodies.empty())
      return;

   const double beats = Transport::Instance().Beats();
   const float bpm = std::max(1.0f, Transport::Instance().Tempo());
   const double toSeconds = 60.0 / (double)bpm;
   const double now = beats * toSeconds;
   const double lo = useRange ? (double)simStart : -1e30;
   const double hi = useRange ? (double)std::max(simStart, simEnd) : 1e30;

   if (mLastBeats < 0.0 || beats < mLastBeats)
   {
      // Scrubbed back: resume from the nearest snapshot at or before the
      // playhead, else start over from the rest pose.
      const double target = std::min(now, hi);
      if (useCache && RestoreBefore(target))
      {
         const double from = mSnapshots.back().seconds;
         mLastBeats = beats;
         Advance((float)(target - from));
         WriteMesh();
         return;
      }
      const double keep = beats;
      Reset();
      mLastBeats = keep;
      if (useRange && now > lo)
      {
         Advance((float)std::min(target - lo, kMaxRestartCatchUp));
         WriteMesh();
      }
      return;
   }

   const double prev = mLastBeats * toSeconds;
   mLastBeats = beats;
   // Only the part of this frame inside the window is simulated.
   const double a = std::max(prev, lo), b = std::min(now, hi);
   float dt = (float)(b - a);
   if (dt <= 0.0f)
      return;
   dt = std::min(dt, kMaxCatchUp);
   Advance(dt);
   if (useCache && (mSnapshots.empty() || b - mSnapshots.back().seconds >= kSnapshotEvery) && mSnapshots.size() < kMaxSnapshots)
   {
      Snapshot snap;
      snap.seconds = b;
      snap.elapsed = mElapsed;
      snap.accumulator = mAccumulator;
      snap.kickDone = mKickDone;
      snap.warm = mWarm;
      snap.bodies.reserve(mBodies.size());
      for (const Body& body : mBodies)
         snap.bodies.push_back({body.pos, body.vel, body.spin, body.rot, body.stillFor, body.asleep});
      mSnapshots.push_back(std::move(snap));
   }
   WriteMesh();
}

void RigidBodyNode::Advance(float dt)
{
   // Fixed steps; a long catch-up (a restore far from its snapshot) is
   // bounded by the snapshot spacing, so it stays a few dozen steps.
   mAccumulator += dt;
   const int maxSteps = (int)(std::max(dt, kMaxCatchUp) / kFixedStep) + 1;
   int steps = 0;
   while (mAccumulator >= kFixedStep && steps < maxSteps)
   {
      Step(kFixedStep);
      mElapsed += kFixedStep;
      mAccumulator -= kFixedStep;
      steps++;
   }
}

bool RigidBodyNode::RestoreBefore(double seconds)
{
   while (!mSnapshots.empty() && mSnapshots.back().seconds > seconds)
      mSnapshots.pop_back();
   if (mSnapshots.empty() || mSnapshots.back().bodies.size() != mBodies.size())
      return false;
   const Snapshot& snap = mSnapshots.back();
   for (size_t i = 0; i < mBodies.size(); i++)
   {
      mBodies[i].pos = snap.bodies[i].pos;
      mBodies[i].vel = snap.bodies[i].vel;
      mBodies[i].spin = snap.bodies[i].spin;
      mBodies[i].rot = snap.bodies[i].rot;
      mBodies[i].stillFor = snap.bodies[i].stillFor;
      mBodies[i].asleep = snap.bodies[i].asleep;
   }
   mWarm = snap.warm;
   mElapsed = snap.elapsed;
   mAccumulator = snap.accumulator;
   mKickDone = snap.kickDone;
   return true;
}

void RigidBodyNode::WriteMesh()
{
   for (const Body& b : mBodies)
   {
      const Mat3 r = ToMat(b.rot);
      for (size_t k = 0; k < b.verts.size(); k++)
      {
         Vertex& v = mMesh.vertices[b.verts[k]];
         const Vec3 p = b.pos + Mul(r, b.local[k]);
         const Vec3 nn = Mul(r, b.localNormal[k]);
         v.px = p.x; v.py = p.y; v.pz = p.z;
         v.nx = nn.x; v.ny = nn.y; v.nz = nn.z;
      }
   }
   mRevision = NextMeshRevision();
}
