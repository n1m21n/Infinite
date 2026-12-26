// Movement, picture and sound over time as numbers and sheets; several settings tried and ranked in one call; and checks
// that are saved with the patch and pass or fail with what was found. Every run here is offline and puts the patch back.
#include "app/graph/ApiRegistry.h"
#include "app/graph/ApiProof.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <numeric>

#include "app/AppShared.h"
#include "nodes/Geometry3DNodes.h"
#include "nodes/SceneNodes.h"

bool& Render3DTimeLive(); // in Render3DEngine.cpp

namespace app::api
{
   namespace
   {
      constexpr double kFps = 60.0;
      constexpr double kRate = 48000.0;
      constexpr int kCols = 16, kRows = 9;      // the grid a picture is followed on
      constexpr int kPoints = 600;              // points of a shape followed at most
      constexpr int kTile = 320;                // a strip's or a sheet's picture, longest side
      constexpr int kGap = 6;
      constexpr size_t kMostVariants = 64;

      struct P3 { double x = 0, y = 0, z = 0; };
      P3 operator-(P3 a, P3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
      double Len(P3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
      double Round(double v) { return std::isfinite(v) ? std::round(v * 1e5) / 1e5 : v; }
      json J(P3 p) { return json::array({ Round(p.x), Round(p.y), Round(p.z) }); }
      std::string NameOf(const GraphNode& gn) { return gn.patchId.empty() ? NodeTitle(gn) : gn.patchId; }
      P3 Through(const Mat4& m, const Vertex& v)
      {
         return { m.m[0] * v.px + m.m[4] * v.py + m.m[8] * v.pz + m.m[12], m.m[1] * v.px + m.m[5] * v.py + m.m[9] * v.pz + m.m[13],
                  m.m[2] * v.px + m.m[6] * v.py + m.m[10] * v.pz + m.m[14] };
      }

      GraphNode* NodeAt(const json& p, const char* key, std::string& error)
      {
         const int i = ResolveNode(p.value(key, json("selected")), error);
         GraphNode* gn = i < 0 ? nullptr : FindNodeByIndex(i);
         if (gn == nullptr && error.empty())
            error = "that node is gone";
         return gn;
      }

      void Leaves(IGeometrySource* g, std::vector<IGeometrySource*>& out, int depth = 0)
      {
         if (g == nullptr || depth > 32)
            return;
         if (g->GroupChildCount() == 0)
            out.push_back(g);
         for (int i = 0; i < g->GroupChildCount(); i++)
            Leaves(g->GroupChild(i), out, depth + 1);
      }

      // ---- movement ----------------------------------------------------------------------------------------------
      bool Motion(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeAt(p, "node", error);
         if (gn == nullptr)
            return false;
         auto* g = dynamic_cast<IGeometrySource*>(gn->node.get());
         if (g == nullptr)
         {
            error = NodeTitle(*gn) + " does not make a 3D shape: measure.change follows a picture";
            return false;
         }
         const int steps = std::max(5, (int)std::lround(p.value("seconds", 4.0) * kFps));
         std::vector<std::vector<P3>> at;
         size_t whole = 0;
         bool remade = false;
         OfflineRun run(p.value("from", 0.0));
         for (int s = 0; s <= steps; s++)
         {
            if (s > 0)
               run.Step();
            std::vector<IGeometrySource*> parts;
            Leaves(g, parts);
            size_t count = 0;
            for (IGeometrySource* q : parts)
               count += q->GetPointCloud() ? q->GetPointCloud()->size() : q->GetMesh().vertices.size();
            remade |= s > 0 && count != whole;
            whole = count;
            const size_t every = std::max<size_t>(1, (count + kPoints - 1) / kPoints);
            std::vector<P3> now;
            size_t k = 0;
            for (IGeometrySource* q : parts)
            {
               const Mat4 m = q->GetModelMatrix();
               if (const auto* cloud = q->GetPointCloud())
               {
                  for (const Particle& c : *cloud)
                     if (k++ % every == 0)
                        now.push_back({ c.px, c.py, c.pz });
               }
               else
                  for (const Vertex& v : q->GetMesh().vertices)
                     if (k++ % every == 0)
                        now.push_back(Through(m, v));
            }
            if (now.empty())
            {
               error = NodeTitle(*gn) + " has no points to follow";
               return false;
            }
            at.push_back(std::move(now));
         }
         // Where the middle goes, whatever happens to the points.
         std::vector<P3> middle;
         double low = 1e30, high = -1e30;
         for (const auto& f : at)
         {
            P3 c;
            for (const P3& q : f)
               c.x += q.x, c.y += q.y, c.z += q.z, low = std::min(low, q.y), high = std::max(high, q.y);
            const double n = (double)f.size();
            middle.push_back({ c.x / n, c.y / n, c.z / n });
         }
         double travelled = 0;
         for (size_t i = 1; i < middle.size(); i++)
            travelled += Len(middle[i] - middle[i - 1]);
         out = { { "node", NameOf(*gn) }, { "seconds", Round(steps / kFps) }, { "travelled", Round(travelled) }, { "from", J(middle.front()) }, { "to", J(middle.back()) } };
         json path = json::array();
         const int rows = std::min<int>(p.value("path", 12), steps);
         for (int i = 0; i <= rows && rows > 0; i++)
            path.push_back(J(middle[(size_t)i * steps / rows]));
         out["path"] = path;
         if (remade)
         {
            out["note"] = "the number of points changes while it runs, so only the middle is followed";
            return true;
         }
         const size_t n = at[0].size();
         double mean = 0, top = 0, shake = 0, worst = 0, slide = 0, contact = 0;
         std::vector<double> perFrame(steps, 0.0);
         const double ground = p.contains("ground") ? p["ground"].get<double>() : low;
         const double near = p.contains("near") ? p["near"].get<double>() : 0.01 * std::max(1e-9, high - low);
         for (int s = 1; s <= steps; s++)
            for (size_t k = 0; k < n; k++)
            {
               const double v = Len(at[s][k] - at[s - 1][k]) * kFps;
               perFrame[s - 1] += v / n, mean += v, top = std::max(top, v);
               if (at[s][k].y < ground + near && at[s - 1][k].y < ground + near)
                  slide += std::hypot(at[s][k].x - at[s - 1][k].x, at[s][k].z - at[s - 1][k].z), contact++;
            }
         // Shake: how far a point is from where its neighbours in time say it should be. Smooth movement scores near zero.
         for (int s = 2; s + 2 <= steps; s++)
            for (size_t k = 0; k < n; k++)
            {
               const P3 &a = at[s - 2][k], &b = at[s - 1][k], &c = at[s + 1][k], &d = at[s + 2][k], &q = at[s][k];
               const P3 off { q.x - (4 * (b.x + c.x) - a.x - d.x) / 6, q.y - (4 * (b.y + c.y) - a.y - d.y) / 6, q.z - (4 * (b.z + c.z) - a.z - d.z) / 6 };
               const double e = Len(off);
               shake += e * e, worst = std::max(worst, e);
            }
         mean /= (double)n * steps;
         out["speed"] = { { "mean", Round(mean) }, { "max", Round(top) } };
         out["still"] = top < 1e-6;
         out["shake"] = { { "rms", Round(std::sqrt(shake / std::max(1.0, (double)n * (steps - 3)))) }, { "worst", Round(worst) } };
         // A jump: one frame that moves far more than the frames around it.
         json jumps = json::array();
         for (int s = 1; s + 1 < steps; s++)
            if (const double around = std::max(perFrame[s - 1], perFrame[s + 1]); perFrame[s] > 4 * around + 0.05 * std::max(1e-9, high - low) * kFps && jumps.size() < 20)
               jumps.push_back(Round((s + 1) / kFps));
         out["jumps_at"] = jumps;
         out["ground"] = { { "height", Round(ground) }, { "touching", Round(contact / ((double)n * steps)) },
                           { "slide_speed", Round(contact > 0 ? slide / contact * kFps : 0.0) } };
         return true;
      }

      // Does every object stand on something? Straight down from its lowest points, straight up from its highest.
      struct Solid
      {
         std::string name;
         std::vector<P3> v;
         const std::vector<unsigned int>* tri = nullptr;
         P3 lo { 1e30, 1e30, 1e30 }, hi { -1e30, -1e30, -1e30 };
      };

      // The heights at which the upright line through (x, z) crosses the shape; the one closest to `y`.
      bool HeightNear(const Solid& s, double x, double z, double y, double& found)
      {
         bool any = false;
         for (size_t i = 0; i + 2 < s.tri->size(); i += 3)
         {
            const P3 &a = s.v[(*s.tri)[i]], &b = s.v[(*s.tri)[i + 1]], &c = s.v[(*s.tri)[i + 2]];
            const double area = (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z);
            if (std::fabs(area) < 1e-14)
               continue;
            const double u = ((x - a.x) * (c.z - a.z) - (c.x - a.x) * (z - a.z)) / area, w = ((b.x - a.x) * (z - a.z) - (x - a.x) * (b.z - a.z)) / area;
            if (u < -1e-9 || w < -1e-9 || u + w > 1 + 1e-9)
               continue;
            const double h = a.y + u * (b.y - a.y) + w * (c.y - a.y);
            if (!any || std::fabs(h - y) < std::fabs(found - y))
               found = h, any = true;
         }
         return any;
      }

      bool Standing(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeAt(p, "node", error);
         if (gn == nullptr)
            return false;
         CookNow();
         std::vector<IGeometrySource*> shapes;
         if (auto* r = dynamic_cast<Render3DNode*>(gn->node.get()))
            for (IGeometrySource* g : r->FlattenedGeometry())
               Leaves(g, shapes);
         else
            Leaves(dynamic_cast<IGeometrySource*>(gn->node.get()), shapes);
         std::vector<Solid> all;
         double low = 1e30, high = -1e30;
         for (IGeometrySource* g : shapes)
         {
            Solid s;
            const Mesh& mesh = g->GetMesh();
            const Mat4 m = g->GetModelMatrix();
            for (const Vertex& v : mesh.vertices)
            {
               s.v.push_back(Through(m, v));
               const P3& q = s.v.back();
               s.lo = { std::min(s.lo.x, q.x), std::min(s.lo.y, q.y), std::min(s.lo.z, q.z) }, s.hi = { std::max(s.hi.x, q.x), std::max(s.hi.y, q.y), std::max(s.hi.z, q.z) };
            }
            if (s.v.empty())
               continue;
            s.tri = &mesh.indices;
            const INode* n = dynamic_cast<INode*>(g);
            for (const GraphNode& q : gNodes)
               if (n != nullptr && q.node.get() == n)
                  s.name = NameOf(q);
            low = std::min(low, s.lo.y), high = std::max(high, s.hi.y);
            all.push_back(std::move(s));
         }
         if (all.empty())
         {
            error = NodeTitle(*gn) + " has no 3D shapes in it";
            return false;
         }
         const double near = p.contains("near") ? p["near"].get<double>() : std::max(1e-6, 0.005 * (high - low));
         json list = json::array(), floating = json::array(), sunk = json::array();
         for (const Solid& s : all)
         {
            std::vector<size_t> order(s.v.size());
            std::iota(order.begin(), order.end(), size_t(0));
            const size_t some = std::min<size_t>(8, order.size());
            double below = 1e30, above = 1e30;
            std::string on;
            for (const bool down : { true, false })
            {
               std::partial_sort(order.begin(), order.begin() + some, order.end(), [&](size_t a, size_t b) { return down ? s.v[a].y < s.v[b].y : s.v[a].y > s.v[b].y; });
               for (const Solid& o : all)
               {
                  if (&o == &s || o.lo.x > s.hi.x || o.hi.x < s.lo.x || o.lo.z > s.hi.z || o.hi.z < s.lo.z)
                     continue;
                  for (size_t k = 0; k < some; k++)
                  {
                     const P3& q = s.v[order[k]];
                     double h = 0;
                     if (!HeightNear(o, q.x, q.z, q.y, h))
                        continue;
                     double& best = down ? below : above;
                     const double gap = down ? q.y - h : h - q.y;
                     if (std::fabs(gap) < std::fabs(best))
                     {
                        best = gap;
                        if (down)
                           on = o.name;
                     }
                  }
               }
            }
            const bool ground = s.lo.y <= low + near;
            const bool held = ground || std::fabs(below) <= near || std::fabs(above) <= near;
            const char* how = ground ? "is the lowest" : std::fabs(below) <= near ? "stands" : std::fabs(above) <= near ? "hangs" : below < 0 ? "sunk" : "floats";
            json row = { { "name", s.name }, { "how", how }, { "lowest", Round(s.lo.y) } };
            if (below < 1e29)
               row["gap_below"] = Round(below), row["over"] = on;
            list.push_back(row);
            if (!held)
               (below < 0 ? sunk : floating).push_back(s.name);
         }
         out = { { "objects", list }, { "floating", floating }, { "sunk", sunk }, { "near", Round(near) },
                 { "note", "looks straight up and down from each object's outermost points; something held only from the side counts as floating" } };
         return true;
      }

      // ---- picture over time -------------------------------------------------------------------------------------
      struct Shot
      {
         int w = 0, h = 0;
         std::vector<unsigned char> px;
         bool Read(INode* n) { return ReadNodeImageRgba8(n, 0, true, w, h, px) && w > 0 && h > 0; }
         void Cells(std::vector<double>& c, int cols = kCols, int rows = kRows) const
         {
            c.assign((size_t)cols * rows, 0.0);
            std::vector<int> n(c.size(), 0);
            const int skip = std::max(1, std::min(w, h) / 180);
            for (int y = 0; y < h; y += skip)
               for (int x = 0; x < w; x += skip)
               {
                  const unsigned char* q = &px[((size_t)y * w + x) * 4];
                  const size_t k = (size_t)(y * rows / h) * cols + x * cols / w;
                  c[k] += (0.2126 * q[0] + 0.7152 * q[1] + 0.0722 * q[2]) / 255.0, n[k]++;
               }
            for (size_t k = 0; k < c.size(); k++)
               c[k] /= std::max(1, n[k]);
         }
      };

      // Brightness of every cell, one row per sixtieth of a second.
      bool Follow(GraphNode& gn, double from, double seconds, std::vector<std::vector<double>>& cells, std::string& error)
      {
         const int steps = std::max(5, (int)std::lround(seconds * kFps));
         OfflineRun run(from);
         for (int s = 0; s <= steps; s++)
         {
            if (s > 0)
               run.Step();
            Shot shot;
            if (!shot.Read(gn.node.get()))
            {
               error = NodeTitle(gn) + " makes no picture: `why` says what is missing";
               return false;
            }
            cells.emplace_back();
            shot.Cells(cells.back());
         }
         return true;
      }
      double Mean(const std::vector<double>& v) { return std::accumulate(v.begin(), v.end(), 0.0) / std::max<size_t>(1, v.size()); }
      double Middle(std::vector<double> v)
      {
         if (v.empty())
            return 0;
         std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
         return v[v.size() / 2];
      }

      bool Change(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeAt(p, "node", error);
         std::vector<std::vector<double>> f;
         if (gn == nullptr || !Follow(*gn, p.value("from", 0.0), p.value("seconds", 4.0), f, error))
            return false;
         std::vector<double> moved, bright;
         double flicker = 0, count = 0;
         for (size_t s = 0; s < f.size(); s++)
         {
            bright.push_back(Mean(f[s]));
            double d = 0;
            for (size_t k = 0; s > 0 && k < f[s].size(); k++)
               d += std::fabs(f[s][k] - f[s - 1][k]) / f[s].size();
            if (s > 0)
               moved.push_back(d);
            for (size_t k = 0; s >= 1 && s + 1 < f.size() && k < f[s].size(); k++, count++)
            {
               // Up and straight back down (or the other way) between neighbours is flicker; a steady change is not.
               const double a = f[s][k] - f[s - 1][k], b = f[s][k] - f[s + 1][k];
               if (a * b > 0)
                  flicker += std::min(std::fabs(a), std::fabs(b));
            }
         }
         const double usual = Middle(moved);
         json cuts = json::array(), level = json::array();
         size_t frozen = 0, run = 0;
         for (size_t s = 0; s < moved.size(); s++)
         {
            if (moved[s] > 0.06 && moved[s] > 8 * usual && cuts.size() < 40)
               cuts.push_back(Round((s + 1) / kFps));
            run = moved[s] < 1e-5 ? run + 1 : 0;
            frozen = std::max(frozen, run);
         }
         for (int i = 0; i < 20; i++)
            level.push_back(Round(bright[i * (bright.size() - 1) / 19]));
         out = { { "node", NameOf(*gn) }, { "still", *std::max_element(moved.begin(), moved.end()) < 1e-5 }, { "change_a_frame", Round(Mean(moved)) },
                 { "flicker", Round(flicker / std::max(1.0, count)) }, { "cuts_at", cuts }, { "longest_freeze", Round(frozen / kFps) }, { "brightness_over_time", level } };
         return true;
      }

      void Paste(std::vector<unsigned char>& sheet, int sw, int x, int y, const std::vector<unsigned char>& px, int w, int h)
      {
         for (int j = 0; j < h; j++)
            std::copy_n(&px[(size_t)j * w * 4], (size_t)w * 4, &sheet[((size_t)(y + j) * sw + x) * 4]);
      }

      // Pictures side by side, left to right, top to bottom, all the first one's shape.
      bool Sheet(std::vector<Shot>& shots, int tile, int across, json& out, std::string& error)
      {
         if (shots.empty())
         {
            error = "there is no picture to show";
            return false;
         }
         const int longest = std::max(shots[0].w, shots[0].h);
         const int tw = std::max(1, (int)((long long)shots[0].w * tile / longest)), th = std::max(1, (int)((long long)shots[0].h * tile / longest));
         const int n = (int)shots.size(), cols = across > 0 ? std::min(across, n) : std::min(n, std::max(1, (int)std::ceil(std::sqrt(n * 1.5 * th / tw)))), rows = (n + cols - 1) / cols;
         const int w = cols * (tw + kGap) - kGap, h = rows * (th + kGap) - kGap;
         std::vector<unsigned char> sheet((size_t)w * h * 4, 255);
         for (int i = 0; i < n; i++)
            if (shots[i].w > 0)
               Paste(sheet, w, i % cols * (tw + kGap), i / cols * (th + kGap), ShrinkPicture(shots[i].px, shots[i].w, shots[i].h, tw, th), tw, th);
         out["across"] = cols;
         return PackPicture(std::move(sheet), w, h, std::max(w, h), out, error);
      }

      bool Strip(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeAt(p, "node", error);
         if (gn == nullptr)
            return false;
         const int frames = p.value("frames", 12);
         const double seconds = p.value("seconds", 4.0), from = p.value("from", 0.0);
         const int steps = (int)std::lround(seconds * kFps);
         std::vector<Shot> shots;
         json times = json::array();
         OfflineRun run(from);
         for (int s = 0; s <= steps && (int)shots.size() < frames; s++)
         {
            const bool seen = s >= (int)std::lround((double)shots.size() * steps / std::max(1, frames - 1));
            if (s > 0)
               run.Step(seen);
            if (!seen)
               continue;
            shots.emplace_back();
            if (!shots.back().Read(gn->node.get()))
            {
               error = NodeTitle(*gn) + " makes no picture: wire it into a Render 3D or look at a node after it";
               return false;
            }
            times.push_back(Round(from + s / kFps));
         }
         out = { { "node", NameOf(*gn) }, { "times", times } };
         return Sheet(shots, p.value("size", kTile), p.value("across", 0), out, error);
      }

      // ---- sound -------------------------------------------------------------------------------------------------
      void Transform(std::vector<double>& re, std::vector<double>& im)
      {
         const size_t n = re.size();
         for (size_t i = 1, j = 0; i < n; i++)
         {
            size_t bit = n >> 1;
            for (; j & bit; bit >>= 1)
               j ^= bit;
            j ^= bit;
            if (i < j)
               std::swap(re[i], re[j]), std::swap(im[i], im[j]);
         }
         for (size_t len = 2; len <= n; len <<= 1)
         {
            const double a = -6.283185307179586 / (double)len, wr = std::cos(a), wi = std::sin(a);
            for (size_t i = 0; i < n; i += len)
            {
               double cr = 1, ci = 0;
               for (size_t k = 0; k < len / 2; k++)
               {
                  const size_t u = i + k, v = u + len / 2;
                  const double tr = re[v] * cr - im[v] * ci, ti = re[v] * ci + im[v] * cr;
                  re[v] = re[u] - tr, im[v] = im[u] - ti, re[u] += tr, im[u] += ti;
                  const double nr = cr * wr - ci * wi;
                  ci = cr * wi + ci * wr, cr = nr;
               }
            }
         }
      }

      bool Listen(GraphNode& gn, double seconds, std::vector<float>& mono, std::string& error)
      {
         std::vector<float> l, r;
         if (!HearNode(gn.index, seconds, l, r) || l.empty())
         {
            error = "could not play " + NodeTitle(gn);
            return false;
         }
         mono.resize(l.size());
         for (size_t i = 0; i < l.size(); i++)
            mono[i] = 0.5f * (l[i] + r[i]);
         return true;
      }

      // Time left to right, pitch bottom to top in equal steps an octave, 90 dB from dark to bright.
      bool Spectrogram(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeAt(p, "node", error);
         std::vector<float> s;
         const double seconds = p.value("seconds", 4.0);
         if (gn == nullptr || !Listen(*gn, seconds, s, error))
            return false;
         constexpr size_t kFft = 4096;
         constexpr double kLow = 30.0, kHigh = 18000.0, kRange = 90.0;
         const int w = p.value("size", 768), h = w / 2;
         std::vector<double> db((size_t)w * h), re(kFft), im(kFft);
         double top = -200;
         for (int x = 0; x < w; x++)
         {
            const long mid = (long)((x + 0.5) * s.size() / w);
            for (size_t i = 0; i < kFft; i++)
            {
               const long at = mid + (long)i - (long)kFft / 2;
               re[i] = at < 0 || at >= (long)s.size() ? 0.0 : s[at] * (0.5 - 0.5 * std::cos(6.283185307 * i / kFft)), im[i] = 0;
            }
            Transform(re, im);
            for (int y = 0; y < h; y++)
            {
               const auto bin = [&](double t) { return kLow * std::pow(kHigh / kLow, t) * kFft / kRate; };
               const double a = bin((double)y / h), b = bin((y + 1.0) / h);
               double e = 0;
               for (size_t k = (size_t)a; k <= std::max((size_t)a, (size_t)b) && k < kFft / 2; k++)
                  e = std::max(e, re[k] * re[k] + im[k] * im[k]);
               top = std::max(top, db[(size_t)(h - 1 - y) * w + x] = 10 * std::log10(e / (kFft * kFft / 16.0) + 1e-20));
            }
         }
         std::vector<unsigned char> px((size_t)w * h * 4, 255);
         for (size_t i = 0; i < db.size(); i++)
         {
            const double t = std::clamp((db[i] - top + kRange) / kRange, 0.0, 1.0);
            px[i * 4] = (unsigned char)(255 * std::clamp(t * 2.2 - 0.6, 0.0, 1.0)), px[i * 4 + 1] = (unsigned char)(255 * t * t);
            px[i * 4 + 2] = (unsigned char)(255 * std::clamp(t < 0.5 ? t * 1.3 : 1.3 - t * 0.9, 0.0, 1.0));
         }
         out = { { "node", NameOf(*gn) }, { "seconds", seconds }, { "bottom_hz", kLow }, { "top_hz", kHigh }, { "loudest_db", Round(top) } };
         return PackPicture(std::move(px), w, h, w, out, error);
      }

      // Moments where a level rises fast: at least `rise` over its lowest value just before, and near its own local peak.
      std::vector<double> Hits(const std::vector<double>& v, double each, double rise)
      {
         std::vector<double> at;
         const int back = std::max(1, (int)std::lround(0.05 / each)), rest = std::max(1, (int)std::lround(0.12 / each));
         int last = -rest;
         for (int i = 1; i < (int)v.size(); i++)
         {
            double lowest = v[i];
            for (int k = std::max(0, i - back); k < i; k++)
               lowest = std::min(lowest, v[k]);
            if (v[i] - lowest >= rise && i - last >= rest)
               at.push_back(i * each), last = i;
         }
         return at;
      }

      bool Timing(const json& p, json& out, std::string& error)
      {
         GraphNode *picture = NodeAt(p, "picture", error), *sound = picture ? NodeAt(p, "sound", error) : nullptr;
         const double seconds = p.value("seconds", 4.0);
         std::vector<float> s;
         std::vector<std::vector<double>> f;
         if (sound == nullptr || !Listen(*sound, seconds, s, error) || !Follow(*picture, 0.0, seconds, f, error))
            return false;
         constexpr double kEach = 0.002;
         const size_t block = (size_t)(kEach * kRate);
         std::vector<double> level, light;
         double peak = 1e-9;
         for (size_t i = 0; i + block <= s.size(); i += block)
         {
            double e = 0;
            for (size_t k = i; k < i + block; k++)
               e = std::max(e, (double)std::fabs(s[k]));
            level.push_back(e), peak = std::max(peak, e);
         }
         for (double& v : level)
            v /= peak;
         double lo = 1, hi = 0;
         for (const auto& c : f)
            light.push_back(Mean(c)), lo = std::min(lo, light.back()), hi = std::max(hi, light.back());
         for (double& v : light)
            v = hi - lo > 0.004 ? (v - lo) / (hi - lo) : 0.0;
         std::vector<double> heard = peak > 0.0032 ? Hits(level, kEach, 0.3) : std::vector<double>(), seen = Hits(light, 1.0 / kFps, 0.3);
         // A hit on the very first sample has nothing before it to rise from.
         if (!level.empty() && level[0] > 0.3 && peak > 0.0032)
            heard.insert(heard.begin(), 0.0);
         if (!light.empty() && light[0] > 0.7 && light.size() > 8 && light[8] < light[0] - 0.2)
            seen.insert(seen.begin(), 0.0);
         json pairs = json::array();
         std::vector<bool> used(seen.size());
         double sum = 0, worst = 0;
         int missed = 0, matched = 0;
         for (const double t : heard)
         {
            int best = -1;
            for (size_t k = 0; k < seen.size(); k++)
               if (!used[k] && std::fabs(seen[k] - t) < p.value("within", 0.2) && (best < 0 || std::fabs(seen[k] - t) < std::fabs(seen[best] - t)))
                  best = (int)k;
            if (best < 0)
            {
               missed++;
               continue;
            }
            used[best] = true, matched++;
            const double ms = (seen[best] - t) * 1000;
            sum += ms, worst = std::fabs(ms) > std::fabs(worst) ? ms : worst;
            if (pairs.size() < 40)
               pairs.push_back({ { "sound", Round(t) }, { "picture", Round(seen[best]) }, { "late_ms", Round(ms) } });
         }
         out = { { "sound_hits", heard.size() }, { "picture_hits", seen.size() }, { "matched", matched }, { "sound_without_picture", missed },
                 { "picture_without_sound", (int)std::count(used.begin(), used.end(), false) }, { "pairs", pairs }, { "one_frame_ms", Round(1000.0 / kFps) } };
         out["late_ms"] = matched ? json(Round(sum / matched)) : json();
         out["worst_ms"] = matched ? json(Round(worst)) : json();
         return true;
      }

      // ---- more kinds of why -------------------------------------------------------------------------------------
      // A number that changes when what the node gives changes: its picture, its shape or its own controls.
      double Print(INode* n, bool& has)
      {
         double sum = 0;
         has = false;
         if (auto* g = dynamic_cast<IGeometrySource*>(n))
         {
            const Mat4 m = g->GetModelMatrix();
            for (int i = 0; i < 16; i++)
               sum += m.m[i] * (i + 1.37);
            const auto& v = g->GetMesh().vertices;
            const size_t every = std::max<size_t>(1, v.size() / 512);
            for (size_t i = 0; i < v.size(); i += every)
               sum += (v[i].px * 1.1 + v[i].py * 2.3 + v[i].pz * 3.7) * (double)(i % 97 + 1);
            if (const auto* cloud = g->GetPointCloud())
               for (size_t i = 0; i < cloud->size(); i += std::max<size_t>(1, cloud->size() / 512))
                  sum += ((*cloud)[i].px * 1.1 + (*cloud)[i].py * 2.3 + (*cloud)[i].pz * 3.7) * (double)(i % 97 + 1);
            has = true;
         }
         Shot s;
         if (s.Read(n))
         {
            has = true;
            std::vector<double> c;
            s.Cells(c, 32, 18);
            for (size_t i = 0; i < c.size(); i++)
               sum += c[i] * (double)(i % 89 + 1);
         }
         return sum;
      }

      bool WhyStill(const json& p, json& out, std::string& error)
      {
         GraphNode* target = NodeAt(p, "node", error);
         if (target == nullptr)
            return false;
         const std::vector<int> chain = ChainTo(target->index);
         struct Seen { double first = 0; bool has = false, moves = false; };
         std::map<int, Seen> seen;
         {
            OfflineRun run;
            const int steps = (int)std::lround(p.value("seconds", 2.0) * kFps);
            for (int s = 0; s <= steps; s++)
            {
               if (s > 0)
                  run.Step(s % 10 == 0);
               if (s % 10 != 0)
                  continue;
               for (int i : chain)
                  if (GraphNode* gn = FindNodeByIndex(i))
                  {
                     Seen& q = seen[i];
                     bool has = false;
                     const double v = Print(gn->node.get(), has);
                     if (s == 0)
                        q.first = v;
                     q.has |= has, q.moves |= std::fabs(v - q.first) > 1e-6 * (1 + std::fabs(q.first));
                  }
            }
         }
         json list = json::array();
         std::string stops;
         bool any = false;
         for (int i : chain)
         {
            const GraphNode* gn = FindNodeByIndex(i);
            const Seen& q = seen[i];
            if (gn == nullptr || !q.has)
               continue;
            list.push_back({ { "node", NameOf(*gn) }, { "moves", q.moves } });
            if (any && !q.moves && stops.empty())
               stops = NameOf(*gn);
            any |= q.moves;
         }
         const Patch::Data data = BuildPatchData();
         int driven = 0;
         for (const auto& m : data.modulation)
            driven += std::find(chain.begin(), chain.end(), m.dstIndex) != chain.end();
         const bool moves = seen[target->index].moves;
         out = { { "moves", moves }, { "chain", list }, { "controls_driven", driven } };
         out["why"] = moves ? "it moves when the patch plays" + std::string(Transport::Instance().IsPlaying() ? "" : ": the transport is stopped, press play")
                    : any   ? "movement goes in but stops at " + stops
                    : driven > 0 ? "controls are driven, but not enough to see: check the range with curve.get"
                                 : "nothing before it moves: no control is driven, keyed or running on time";
         if (!moves && any)
            out["stops_at"] = stops;
         return true;
      }

      bool WhySlow(const json& p, json& out, std::string&)
      {
         const int frames = p.value("frames", 30);
         std::map<int, double> spent;
         double total = 0;
         static int sFrame = 1 << 27;
         Transport& t = Transport::Instance();
         const double was = t.Seconds();
         const bool playing = t.IsPlaying();
         t.Seek(0.0);
         t.SetOfflineMode(true, kRate);
         Render3DTimeLive() = !p.value("export", false); // as the window draws it, not the many passes of a saved frame
         t.SetPlaying(true);
         for (int f = 0; f < frames; f++)
         {
            t.SetOfflineVideoTime(f / kFps);
            ApplyModulationAndPalette(++sFrame);
            for (GraphNode& gn : gNodes)
            {
               if (gn.node == nullptr || gn.node->bypassed)
                  continue;
               const auto from = std::chrono::steady_clock::now();
               gn.node->CookIfNeeded(sFrame);
               glFinish(); // so the picture work is counted against the node that asked for it
               const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
               if (f > 0) // the first frame builds what later ones reuse
                  spent[gn.index] += ms / std::max(1, frames - 1), total += ms / std::max(1, frames - 1);
            }
         }
         t.SetOfflineMode(false);
         Render3DTimeLive() = false;
         t.SetPlaying(playing);
         t.Seek(was);
         std::vector<std::pair<double, int>> order;
         for (const auto& [i, ms] : spent)
            order.push_back({ ms, i });
         std::sort(order.rbegin(), order.rend());
         json rows = json::array();
         for (const auto& [ms, i] : order)
            if (const GraphNode* gn = FindNodeByIndex(i); gn != nullptr && rows.size() < 10 && ms > 0.01)
               rows.push_back({ { "node", NameOf(*gn) }, { "ms", Round(ms) }, { "share", Round(ms / std::max(1e-9, total)) } });
         out = { { "ms_a_frame", Round(total) }, { "frames_a_second", Round(1000.0 / std::max(1e-6, total)) }, { "slowest", rows },
                 { "note", "a node pays for what it asks for first, and drawing the window is not counted" } };
         return true;
      }

      bool WhyPixel(const json& p, json& out, std::string& error)
      {
         GraphNode* target = NodeAt(p, "node", error);
         if (target == nullptr)
            return false;
         CookNow();
         json rows = json::array();
         std::string last;
         for (int i : ChainTo(target->index))
         {
            GraphNode* gn = FindNodeByIndex(i);
            Shot s;
            if (gn == nullptr || !s.Read(gn->node.get()))
               continue;
            const int x = std::clamp((int)(p.value("x", 0.5) * s.w), 0, s.w - 1), y = std::clamp((int)(p.value("y", 0.5) * s.h), 0, s.h - 1);
            const unsigned char* q = &s.px[((size_t)y * s.w + x) * 4];
            char hex[8];
            std::snprintf(hex, sizeof hex, "#%02x%02x%02x", q[0], q[1], q[2]);
            rows.push_back({ { "node", NameOf(*gn) }, { "color", hex }, { "same_as_result", false } });
            last = hex;
         }
         if (rows.empty())
         {
            error = NodeTitle(*target) + " makes no picture";
            return false;
         }
         std::string made;
         for (json& r : rows)
            if ((r["same_as_result"] = r["color"] == last) && made.empty())
               made = r["node"];
         out = { { "color", last }, { "first_seen_in", made }, { "chain", rows } };
         return true;
      }

      bool WhySound(const json& p, json& out, std::string& error)
      {
         GraphNode* target = NodeAt(p, "node", error);
         if (target == nullptr)
            return false;
         const double at = p.value("at", 0.5), window = 0.1;
         json rows = json::array();
         for (int i : ChainTo(target->index))
         {
            GraphNode* gn = FindNodeByIndex(i);
            std::vector<float> l, r;
            if (gn == nullptr || !HearNode(i, at + window, l, r))
               continue;
            double e = 0, peak = 0;
            const size_t from = std::min(l.size(), (size_t)(at * kRate));
            for (size_t k = from; k < l.size(); k++)
               e += 0.5 * ((double)l[k] * l[k] + (double)r[k] * r[k]), peak = std::max({ peak, (double)std::fabs(l[k]), (double)std::fabs(r[k]) });
            const auto db = [](double v) { return Round(20 * std::log10(std::max(v, 1e-9))); };
            rows.push_back({ { "node", NameOf(*gn) }, { "rms_db", db(std::sqrt(e / std::max<size_t>(1, l.size() - from))) }, { "peak_db", db(peak) } });
         }
         if (rows.empty())
         {
            error = NodeTitle(*target) + " makes no sound";
            return false;
         }
         out = { { "at", at }, { "chain", rows } };
         return true;
      }

      // ---- checks ------------------------------------------------------------------------------------------------
      int Hex(const std::string& s, size_t i) { return (int)std::strtol(s.substr(i, 2).c_str(), nullptr, 16); }
      // How far apart two answers are: numbers by size, "#rrggbb" by colour (0 to 1), lists by their mean.
      double Apart(const json& a, const json& b)
      {
         if (a.is_number() && b.is_number())
            return std::fabs(a.get<double>() - b.get<double>());
         if (a.is_string() && b.is_string())
         {
            const std::string s = a, t = b;
            if (s.size() == 7 && t.size() == 7 && s[0] == '#' && t[0] == '#')
               return (std::abs(Hex(s, 1) - Hex(t, 1)) + std::abs(Hex(s, 3) - Hex(t, 3)) + std::abs(Hex(s, 5) - Hex(t, 5))) / 765.0;
         }
         if (a.is_array() && b.is_array() && a.size() == b.size() && !a.empty())
         {
            double sum = 0;
            for (size_t i = 0; i < a.size(); i++)
               sum += Apart(a[i], b[i]) / a.size();
            return sum;
         }
         return a == b ? 0.0 : 1e30;
      }

      bool Holds(const json& found, const std::string& is, const json& want, double within)
      {
         if (is == "empty")
            return found.is_null() || ((found.is_array() || found.is_object() || found.is_string()) && found.empty()) || (found.is_string() && found.get<std::string>().empty());
         if (is == "has")
            return found.is_array() ? std::find(found.begin(), found.end(), want) != found.end()
                 : found.is_string() && want.is_string() && found.get<std::string>().find(want.get<std::string>()) != std::string::npos;
         if (is == "near")
            return Apart(found, want) <= within;
         if (is == "is")
            return Apart(found, want) <= 1e-9;
         if (is == "not")
            return Apart(found, want) > 1e-9;
         if (!found.is_number() || !want.is_number())
            return false;
         return is == "under" ? found.get<double>() < want.get<double>() : found.get<double>() > want.get<double>();
      }

      const char* kIs[] = { "is", "not", "under", "over", "near", "has", "empty" };

      bool GoodCheck(const json& c, std::string& error)
      {
         const std::string method = c.is_object() ? c.value("method", std::string()) : std::string();
         const Command* cmd = Find(method);
         if (cmd == nullptr || cmd->edits)
         {
            error = method.empty() ? "a check needs a method: the command that measures, such as measure.motion"
                                   : cmd == nullptr ? "there is no command " + method : method + " changes the patch; a check only looks";
            return false;
         }
         const std::string path = c.value("path", std::string());
         if (!path.empty() && path[0] != '/')
         {
            error = "path says where in the answer to look, like /speed/max";
            return false;
         }
         const std::string is = c.value("is", std::string("is"));
         if (std::find(std::begin(kIs), std::end(kIs), is) == std::end(kIs))
         {
            error = is == "more" || is == "less" ? "\"" + is + "\" compares with the piece before an edit: only a goal of proof.make can say that"
                                                 : "is must be one of: is, not, under, over, near, has, empty";
            return false;
         }
         if (is != "empty" && !c.contains("value"))
         {
            error = "a check with \"" + is + "\" needs a value";
            return false;
         }
         return true;
      }

      // Checks that ask the same question share one answer.
      json RunChecks(const std::vector<json>& checks)
      {
         std::map<std::string, std::pair<json, std::string>> answers;
         json rows = json::array();
         int passed = 0;
         for (const json& c : checks)
         {
            json row = { { "name", c.value("name", c.value("method", std::string("check"))) } };
            std::string error;
            if (!GoodCheck(c, error))
            {
               row["pass"] = false, row["error"] = error;
               rows.push_back(row);
               continue;
            }
            const json params = c.value("params", json::object());
            const std::string key = c["method"].get<std::string>() + params.dump();
            auto it = answers.find(key);
            if (it == answers.end())
            {
               json r;
               std::string e;
               if (!HandleRpcCommand(c["method"], params, r, e) && e.empty())
                  e = "it could not be measured";
               it = answers.emplace(key, std::make_pair(r, e)).first;
            }
            const std::string path = c.value("path", std::string()), is = c.value("is", std::string("is"));
            if (!it->second.second.empty())
               row["pass"] = false, row["error"] = it->second.second;
            else
            {
               const json& answer = it->second.first;
               json found;
               bool there = true;
               try
               {
                  const json::json_pointer at(path);
                  there = answer.contains(at);
                  if (there)
                     found = answer.at(at);
               }
               catch (const std::exception&) { there = false; }
               if (!there)
                  row["pass"] = false, row["error"] = "the answer has nothing at " + path;
               else
               {
                  const json want = c.value("value", json());
                  const bool ok = Holds(found, is, want, c.value("within", 0.0));
                  row["pass"] = ok, passed += ok;
                  if (is == "near" && found.is_structured())
                     row["apart"] = Round(Apart(found, want)), row["allowed"] = c.value("within", 0.0);
                  else
                  {
                     row["found"] = found;
                     if (is != "empty")
                        row["wanted"] = is + " " + want.dump();
                  }
               }
            }
            rows.push_back(row);
         }
         return { { "pass", passed == (int)checks.size() }, { "passed", passed }, { "of", checks.size() }, { "checks", rows } };
      }

      std::vector<json> Saved()
      {
         std::vector<json> all;
         for (const std::string& s : SavedChecks())
            if (json c = json::parse(s, nullptr, false); c.is_object())
               all.push_back(std::move(c));
         return all;
      }

      bool Verify(const json& p, json& out, std::string& error)
      {
         std::vector<json> checks;
         if (p.contains("checks"))
            for (const json& c : p["checks"])
               checks.push_back(c);
         else
            checks = Saved();
         if (checks.empty())
         {
            error = "this patch has no checks yet: give some as checks, or save them with check.add";
            return false;
         }
         out = RunChecks(checks);
         return true;
      }

      void Keep(const json& c)
      {
         auto& all = SavedChecks();
         const std::string name = c.value("name", std::string());
         all.erase(std::remove_if(all.begin(), all.end(), [&](const std::string& s)
         {
            const json was = json::parse(s, nullptr, false);
            return was.is_object() && was.value("name", std::string()) == name;
         }), all.end());
         all.push_back(c.dump());
      }

      bool CheckAdd(const json& p, json& out, std::string& error)
      {
         if (!GoodCheck(p, error))
            return false;
         Keep(p);
         out = RunChecks({ p });
         out["saved"] = SavedChecks().size();
         return true;
      }

      bool CheckList(const json&, json& out, std::string&)
      {
         out["checks"] = Saved();
         return true;
      }

      bool CheckRemove(const json& p, json& out, std::string& error)
      {
         auto& all = SavedChecks();
         const std::string name = p["name"];
         const size_t before = all.size();
         all.erase(std::remove_if(all.begin(), all.end(), [&](const std::string& s)
         {
            const json c = json::parse(s, nullptr, false);
            return c.is_object() && c.value("name", std::string()) == name;
         }), all.end());
         if (all.size() == before)
         {
            error = "no check is called " + name;
            return false;
         }
         out["left"] = all.size();
         return true;
      }

      // ---- variants ----------------------------------------------------------------------------------------------
      struct Offer
      {
         json calls;
         json label;
         json look;     // what the picture was, as a grid of colours
      };
      std::vector<Offer>& Offers()
      {
         static std::vector<Offer> o;
         return o;
      }
      std::string& OfferedNode()
      {
         static std::string n;
         return n;
      }

      bool Variants(const json& p, json& out, std::string& error)
      {
         std::vector<Offer> offers;
         if (p.contains("path") && p.contains("values"))
            for (const json& v : p["values"])
               offers.push_back({ json::array({ { { "method", "tree.set" }, { "params", { { "path", p["path"] }, { "value", v } } } } }), v, {} });
         else if (p.contains("options"))
            for (const json& o : p["options"])
               offers.push_back({ o.is_object() ? o.value("calls", json::array()) : o, o.is_object() && o.contains("name") ? o["name"] : json(offers.size() + 1), {} });
         if (offers.empty() || offers.size() > kMostVariants)
         {
            error = offers.empty() ? "say what to vary: a path with values, or options as lists of calls" : "that is more than " + std::to_string(kMostVariants) + " settings in one call";
            return false;
         }
         GraphNode* look = p.contains("look") ? NodeAt(p, "look", error) : nullptr;
         if (p.contains("look") && look == nullptr)
            return false;
         const int lookAt = look ? look->index : -1;
         const json measure = p.value("measure", json());
         if (!measure.is_null())
         {
            json c = measure;
            if (c.is_object())
               c["is"] = "empty";
            if (!GoodCheck(c, error))
               return false;
         }
         const double at = p.value("at", 0.0);
         std::vector<Shot> shots;
         json rows = json::array();
         for (size_t i = 0; i < offers.size(); i++)
         {
            json row = { { "n", i + 1 }, { "setting", offers[i].label } };
            Shot shot;
            const bool back = TryCalls(offers[i].calls, [&](bool ok, const json&, const std::string& why)
            {
               if (!ok)
               {
                  row["error"] = why;
                  return;
               }
               if (!measure.is_null())
               {
                  json r;
                  std::string e;
                  if (!HandleRpcCommand(measure["method"], measure.value("params", json::object()), r, e))
                     row["error"] = e;
                  else
                     try { row["value"] = r.at(json::json_pointer(measure.value("path", std::string()))); }
                     catch (const std::exception&) { row["error"] = "the answer has nothing at " + measure.value("path", std::string()); }
               }
               if (lookAt >= 0)
               {
                  OfflineRun run(at > 0 ? 0.0 : at); // a simulation has to be played up to the moment
                  for (int s = (int)std::lround(at * kFps); s > 0; s--)
                     run.Step(s == 1);
                  if (GraphNode* gn = FindNodeByIndex(lookAt); gn != nullptr && shot.Read(gn->node.get()))
                  {
                     json m;
                     std::string e;
                     if (HandleRpcCommand("measure.picture", { { "node", lookAt }, { "grid", 8 } }, m, e))
                        offers[i].look = m["grid"];
                  }
               }
            }, error);
            if (!back)
               return false;
            if (lookAt >= 0)
               shots.push_back(std::move(shot));
            rows.push_back(row);
         }
         // Best first: the highest, the lowest, or the closest to a number.
         if (!measure.is_null())
         {
            const json want = p.value("want", json("highest"));
            const auto score = [&](const json& r)
            {
               if (!r.contains("value") || !r["value"].is_number())
                  return 1e300;
               const double v = r["value"];
               return want.is_number() ? std::fabs(v - want.get<double>()) : want == "lowest" ? v : -v;
            };
            std::vector<int> order(rows.size());
            std::iota(order.begin(), order.end(), 0);
            std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return score(rows[a]) < score(rows[b]); });
            json best = json::array();
            for (int i : order)
               if (score(rows[i]) < 1e299)
                  best.push_back(i + 1);
            out["best_first"] = best;
         }
         out["variants"] = rows;
         out["next"] = "variants.pick with n puts one in";
         if (lookAt >= 0 && !Sheet(shots, p.value("size", kTile), p.value("across", 0), out, error))
            return false;
         Offers() = std::move(offers);
         OfferedNode() = lookAt >= 0 ? NameOf(*FindNodeByIndex(lookAt)) : std::string();
         return true;
      }

      bool Pick(const json& p, json& out, std::string& error)
      {
         const size_t n = p["n"].get<size_t>();
         if (n < 1 || n > Offers().size())
         {
            error = Offers().empty() ? "nothing has been offered: call variants first" : "pick a number from 1 to " + std::to_string(Offers().size());
            return false;
         }
         const Offer o = Offers()[n - 1];
         json r;
         if (!HandleRpcCommand("batch", { { "calls", o.calls } }, r, error))
            return false;
         out = { { "picked", o.label } };
         // The choice is remembered as a check: the picture should go on looking like the one that was picked.
         if (p.value("remember", true) && !o.look.is_null() && !OfferedNode().empty())
         {
            const std::string name = p.value("name", "looks like the picked " + OfferedNode());
            Keep({ { "name", name }, { "method", "measure.picture" }, { "params", { { "node", OfferedNode() }, { "grid", 8 } } }, { "path", "/grid" },
                   { "is", "near" }, { "value", o.look }, { "within", 0.05 } });
            out["check"] = name;
         }
         return true;
      }
   }

   json CheckAll(const std::vector<json>& checks) { return RunChecks(checks); }

   std::vector<std::string>& SavedChecks()
   {
      static std::vector<std::string> checks;
      return checks;
   }

   void DeclareMeasure()
   {
      const auto add = [](const char* name, const char* area, const char* about, const char* args, const char* returns, const char* example, Run run, Cost cost = Cost::Cook, bool edits = false)
      { Declare({ name, area, about, args, returns, example, edits, cost, std::move(run), {} }); };
      add("measure.motion", "analysis", "How a 3D shape moves: path, speed, shake, sudden jumps, and how much it slides on the ground",
          "node:node! seconds:number[0.1,120]=4 from:number[0,36000]=0 ground:number {height of the ground; the lowest point unless said} near:number[0,1000] {closer than this counts as touching} path:int[0,200]=12 {points of the path to give}",
          "path, travelled, speed, shake, jumps_at, ground: touching, slide_speed", R"j({"node":"walker","seconds":4})j", Motion);
      add("measure.standing", "analysis", "Does every object in a 3D scene stand on something: which float, which are sunk in, and by how much",
          "node:node! near:number[0,1000] {a gap smaller than this is touching}", "floating, sunk, objects: how, gap_below, over", R"j({"node":"r"})j", Standing);
      add("measure.change", "analysis", "How a picture changes while the patch plays: movement, flicker, cuts, freezes, brightness over time",
          "node:node! seconds:number[0.1,120]=4 from:number[0,36000]=0", "still, change_a_frame, flicker, cuts_at, longest_freeze, brightness_over_time", R"j({"node":"out","seconds":2})j", Change);
      add("measure.timing", "analysis", "Do the flashes in a picture land on the hits in a sound: how many milliseconds late, hit by hit",
          "picture:node! sound:node! seconds:number[0.5,60]=4 within:number[0.01,2]=0.2 {seconds apart that still count as a pair}",
          "late_ms, worst_ms, matched, sound_without_picture, picture_without_sound, pairs", R"j({"picture":"out","sound":"kick","seconds":4})j", Timing);
      add("picture.strip", "render", "A film strip: a node's picture at evenly spaced times, side by side in one PNG",
          "node:node! seconds:number[0,600]=4 from:number[0,36000]=0 frames:int[2,64]=12 size:int[32,1024]=320 {longest side of one picture} across:int[0,64]=0 {pictures in a row; 0 chooses}",
          "times, across, size, png", R"j({"node":"out","seconds":4,"frames":12})j", Strip, Cost::Render);
      add("picture.sound", "render", "A sound as a picture (spectrogram): time left to right, low to high notes bottom to top",
          "node:node! seconds:number[0.2,60]=4 size:int[128,2048]=768", "png, bottom_hz, top_hz, loudest_db", R"j({"node":"kick","seconds":2})j", Spectrogram);
      add("why.still", "analysis", "Why something does not move: which node on the way moves, and where the movement stops",
          "node:node! seconds:number[0.2,60]=2", "moves, why, stops_at, chain", R"j({"node":"out"})j", WhyStill);
      add("why.slow", "analysis", "Which nodes take the time: milliseconds a frame for each, slowest first", "frames:int[2,600]=30 export:bool=false {time saved frames instead of live ones}", "ms_a_frame, frames_a_second, slowest", R"j({"frames":30})j", WhySlow);
      add("why.pixel", "analysis", "Where the colour at one spot of a picture comes from, node by node", "node:node! x:number[0,1]=0.5 {0 is left} y:number[0,1]=0.5 {0 is top}",
          "color, first_seen_in, chain", R"j({"node":"out","x":0.5,"y":0.5})j", WhyPixel);
      add("why.sound", "analysis", "What is sounding at a moment: how loud each node on the way to this one is", "node:node! at:number[0,120]=0.5 {seconds from the start}", "chain: node, rms_db, peak_db",
          R"j({"node":"out","at":0.5})j", WhySound);
      const char* check = "name:text! method:text! {a command that measures} params:object {what to give it} path:text {where in its answer, like /speed/max} is:is|not|under|over|near|has|empty=is value:any within:number[0,1e9]=0 {for near: how far off is fine}";
      add("verify", "analysis", "Run checks and say which pass, with what was found: the patch's own saved ones, or the ones given here",
          "checks:list {each: name, method, params, path, is, value, within}", "pass, passed, of, checks: name, pass, found, wanted",
          R"j({"checks":[{"name":"nothing floats","method":"measure.standing","params":{"node":"r"},"path":"/floating","is":"empty"}]})j", Verify);
      add("check.add", "analysis", "Save a check with the patch, so verify can run it from now on", check, "pass, checks, saved",
          R"j({"name":"flash lands on the kick","method":"measure.timing","params":{"picture":"out","sound":"kick"},"path":"/late_ms","is":"near","value":0,"within":20})j", CheckAdd, Cost::Cook, true);
      add("check.list", "analysis", "The checks saved with this patch", "", "checks", "{}", CheckList, Cost::Instant);
      add("check.remove", "analysis", "Forget a saved check", "name:text!", "left", R"j({"name":"nothing floats"})j", CheckRemove, Cost::Instant, true);
      add("variants", "analysis", "Try many settings in one call: a sheet of pictures, a measurement of each, ranked; nothing is changed",
          "path:text {one address to vary, like /nodes/noise/params/scale} values:list options:list {or whole edits: a list of objects with a name and calls, each call a method and its params} look:node {the picture to show} at:number[0,600]=0 {seconds into the patch} "
          "measure:object {method, params, path: the number to rank by} want:any {highest, lowest or a number to be near} size:int[32,1024]=320 across:int[0,64]=0",
          "variants, best_first, png", R"j({"path":"/nodes/noise/params/scale","values":[1,3,6,12],"look":"out"})j", Variants, Cost::Render);
      add("variants.pick", "analysis", "Put one of the last variants in the patch, and save a check that it goes on looking like that",
          "n:int[1,64]! remember:bool=true name:text", "picked, check", R"j({"n":2})j", Pick, Cost::Cook, true);
   }
}
