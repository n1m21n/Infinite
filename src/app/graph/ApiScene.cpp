// Commands that read and change shapes, scenes, motion and curves as data: what a node's mesh really is, which faces
// answer a rule, what stands in a 3D scene and how big it is, what a simulation did, keys on any control.
#include "app/graph/ApiRegistry.h"

#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <tuple>

#include "app/AppShared.h"
#include "core/EditMesh.h"
#include "core/Expression.h"
#include "core/Modulation.h"
#include "core/ModShapes.h"
#include "core/Transport.h"
#include "nodes/EditMeshNode.h"
#include "nodes/FeedbackNodes.h"
#include "nodes/FluidNode.h"
#include "nodes/GenerativeNodes.h"
#include "nodes/Geometry3DNodes.h"
#include "nodes/GeometryFeedbackNode.h"
#include "nodes/LiquidNode.h"
#include "nodes/ModulatorNodes.h"
#include "nodes/PointTrailsNode.h"
#include "nodes/ResynthNode.h"
#include "nodes/RigidBodyNode.h"
#include "nodes/SceneNodes.h"
#include "nodes/SimulationNodes.h"
#include "nodes/SimBoxNode.h"
#include "nodes/SmokeNode.h"
#include "nodes/TimeMachineNode.h"
#include "platform/AppPaths.h"

namespace app { void GestureStartLoops(double seconds); }   // PatchIO.cpp

namespace app::api
{
   void CookNow()
   {
      static int sFrame = 1 << 28;
      ++sFrame;
      ApplyModulationAndPalette(sFrame);
      for (GraphNode& gn : gNodes)
         if (gn.node != nullptr && !gn.node->bypassed)
            gn.node->CookIfNeeded(sFrame);
   }

   namespace
   {
      // Nodes that keep earlier frames start over, or the run would show what the piece did before it. Particle System,
      // Cloth, Rigid Bodies and the like start over by themselves when time jumps back, but not when it stood at the start.
      void ForgetFrames(INode* n)
      {
         if (auto* x = dynamic_cast<TrailsNode*>(n)) x->Clear();
         else if (auto* x = dynamic_cast<FeedbackNode*>(n)) x->Clear();
         else if (auto* x = dynamic_cast<ReactionDiffusionNode*>(n)) x->Rewind();
         else if (auto* x = dynamic_cast<TimeMachineNode*>(n)) x->Clear();
         else if (auto* x = dynamic_cast<PointTrailsNode*>(n)) x->Clear();
         else if (auto* x = dynamic_cast<GeometryFeedbackNode*>(n)) x->Reset();
         else if (auto* x = dynamic_cast<FluidNode*>(n)) x->Reset();
         else if (auto* x = dynamic_cast<ResynthNode*>(n)) x->Reset();
         else if (auto* x = dynamic_cast<MeshResynthNode*>(n)) x->Reset();
         else if (auto* x = dynamic_cast<SmokeNode*>(n)) x->Restart();
         else if (auto* x = dynamic_cast<SimBoxNode*>(n)) x->Restart();
      }
   }

   OfflineRun::OfflineRun(double from)
      : mFrom(from), mWas(Transport::Instance().Seconds()), mPlaying(Transport::Instance().IsPlaying())
   {
      Transport& t = Transport::Instance();
      t.Seek(from);
      t.SetOfflineMode(true, gHeadlessAudioRate > 0.0 ? gHeadlessAudioRate : 48000.0);
      t.SetPlaying(true);
      for (GraphNode& gn : gNodes)
         ForgetFrames(gn.node.get());
      GestureStartLoops(0.0);   // recorded movements were stamped with the clock the window runs on
      mWhole = std::make_unique<WholeControls>();
      Settle();
      Step();
   }

   // A control that drives a control that drives a control arrives a frame late at each, so the first frame of a run would
   // still hear what the piece happened to be doing before it. Standing at the start until nothing moves any more makes
   // the first frame depend on the piece alone.
   void OfflineRun::Settle()
   {
      constexpr int kMost = 12;   // a loop of controls never comes to rest
      constexpr int kSettling = (1 << 29) - kMost;
      std::vector<float> was, is;
      for (int i = 0; i < kMost; i++)
      {
         ApplyModulationAndPalette(kSettling + i, false, false);
         mWhole->Take();
         is.clear();
         for (const ParamRef& r : Modulation::Instance().FrameParams())
            if (r.value != nullptr)
               is.push_back(*r.value);
         if (is == was)
            return;
         was.swap(is);
      }
   }

   // A number no node has cooked for yet. The low 16 bits count from the start of the run: that is what a Field kernel sees.
   int OfflineRun::NextFrame()
   {
      constexpr int kFirst = 1 << 29, kRun = 1 << 16, kRuns = 1 << 13;
      static int sRun = 0;
      if (mFrame < 0)
         mFrame = 0, sRun = (sRun + 1) % kRuns, mRun = kFirst + sRun * kRun;
      return mRun + ++mFrame % kRun;
   }

   OfflineRun::~OfflineRun()
   {
      Transport& t = Transport::Instance();
      t.SetOfflineMode(false);
      t.SetPlaying(mPlaying);
      t.Seek(mWas);
   }

   void OfflineRun::Step(bool seen)
   {
      static const bool sAll = std::getenv("INFINITE_DRAW_UNSEEN") != nullptr;
      const int frame = NextFrame();
      ++mSteps;
      Transport::Instance().SetOfflineVideoTime(Seconds());
      seen |= sAll;
      ApplyModulationAndPalette(frame, false, seen);
      for (GraphNode& gn : gNodes)
         if (gn.node != nullptr && !gn.node->bypassed)
            seen ? gn.node->CookIfNeeded(frame) : gn.node->CookUnseen(frame);
      mWhole->Take();   // where a window would draw the controls, so a frame later than the cables, as in a live piece and an export
   }

   namespace
   {
      constexpr size_t kCorners = 3;            // of a face
      constexpr size_t kWord = 4;               // bytes in a .glb float or index; its chunks are padded to it
      constexpr size_t kGlbHead = 28;           // bytes of a .glb before and between its two chunks
      constexpr size_t kPointsCompared = 3000;  // enough to tell two shapes apart
      constexpr size_t kTrackMost = 600;        // samples of a sim kept in one answer
      constexpr double kStill = 0.01;           // metres a second: slower than this is at rest
      constexpr int kEnds = 2;                  // points every curve needs
      constexpr float kShortest = 1e-6f;        // seconds
      constexpr float kBeside = 300.0f, kBelow = 40.0f; // canvas units from a node to the one made for it

      struct V3 { double x = 0, y = 0, z = 0; };
      V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
      V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
      V3 operator*(V3 a, double k) { return { a.x * k, a.y * k, a.z * k }; }
      V3 Cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
      double Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
      double Len(V3 a) { return std::sqrt(Dot(a, a)); }
      V3 At(const Vertex& v) { return { v.px, v.py, v.pz }; }
      V3 Through(const Mat4& m, V3 p)
      {
         return { m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12], m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
                  m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14] };
      }
      double Round(double v) { return std::isfinite(v) ? std::round(v * 1e5) / 1e5 : v; }
      json J(V3 v) { return json::array({ Round(v.x), Round(v.y), Round(v.z) }); }

      struct Box
      {
         V3 lo { 1e30, 1e30, 1e30 }, hi { -1e30, -1e30, -1e30 };
         void Add(V3 p)
         {
            lo = { std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z) };
            hi = { std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z) };
         }
         bool Empty() const { return lo.x > hi.x; }
         void Put(json& out) const
         {
            const V3 zero;
            out["size"] = J(Empty() ? zero : hi - lo);
            out["center"] = J(Empty() ? zero : (hi + lo) * 0.5);
            out["lowest"] = Round(Empty() ? 0.0 : lo.y);
         }
      };

      GraphNode* NodeOf(const json& p, std::string& error)
      {
         const int i = ResolveNode(p.value("node", json("selected")), error);
         return i < 0 ? nullptr : FindNodeByIndex(i);
      }

      std::string NameOf(const GraphNode& gn) { return gn.patchId.empty() ? NodeTitle(gn) : gn.patchId; }

      IGeometrySource* GeometryOf(const json& p, GraphNode*& gn, std::string& error)
      {
         gn = NodeOf(p, error);
         if (gn == nullptr)
            return nullptr;
         CookNow();
         auto* g = dynamic_cast<IGeometrySource*>(gn->node.get());
         if (g == nullptr)
            error = NodeTitle(*gn) + " does not make a 3D shape";
         return g;
      }

      GraphNode* NodeBehind(IGeometrySource* g)
      {
         INode* n = dynamic_cast<INode*>(g);
         for (GraphNode& gn : gNodes)
            if (n != nullptr && gn.node.get() == n)
               return &gn;
         return nullptr;
      }

      // The separate shapes under a source: a group's members, or the source itself.
      void Leaves(IGeometrySource* g, std::vector<IGeometrySource*>& out, int depth = 0)
      {
         if (g == nullptr || depth > 32)
            return;
         if (g->GroupChildCount() == 0)
            out.push_back(g);
         for (int i = 0; i < g->GroupChildCount(); i++)
            Leaves(g->GroupChild(i), out, depth + 1);
      }

      struct Shape
      {
         std::vector<int> point;    // vertex -> welded point
         int points = 0, edges = 0, open = 0, parts = 0, tangled = 0;
         double area = 0, volume = 0;
      };

      Shape Study(const Mesh& m)
      {
         Shape s;
         s.point = EditMesh::PointIds(m, &s.points);
         std::map<std::pair<int, int>, int> edges;
         std::vector<int> up((size_t)std::max(0, s.points));
         for (size_t i = 0; i < up.size(); i++)
            up[i] = (int)i;
         const auto root = [&](int a) { while (up[a] != a) a = up[a] = up[up[a]]; return a; };
         for (size_t i = 0; i + 2 < m.indices.size(); i += 3)
         {
            const V3 a = At(m.vertices[m.indices[i]]), b = At(m.vertices[m.indices[i + 1]]), c = At(m.vertices[m.indices[i + 2]]);
            s.area += Len(Cross(b - a, c - a)) * 0.5;
            s.volume += Dot(a, Cross(b, c)) / 6.0;
            for (int k = 0; k < 3; k++)
            {
               const int p = s.point[m.indices[i + k]], q = s.point[m.indices[i + (k + 1) % 3]];
               if (p == q)
                  continue;
               edges[{ std::min(p, q), std::max(p, q) }]++;
               up[root(p)] = root(q);
            }
         }
         s.edges = (int)edges.size();
         for (const auto& e : edges)
            s.open += e.second == 1, s.tangled += e.second > 2;
         std::set<int> used;
         for (unsigned int i : m.indices)
            used.insert(root(s.point[i]));
         s.parts = (int)used.size();
         return s;
      }

      bool MeshRead(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = nullptr;
         IGeometrySource* g = GeometryOf(p, gn, error);
         if (g == nullptr)
            return false;
         const Mesh& m = g->GetMesh();
         const std::string what = p.value("what", std::string("summary"));
         const size_t from = (size_t)std::max(0, p.value("from", 0)), count = (size_t)p.value("count", 100);
         out["node"] = NameOf(*gn);
         if (what == "summary")
         {
            const Shape s = Study(m);
            Box box;
            for (const Vertex& v : m.vertices)
               box.Add(At(v));
            box.Put(out);
            out["faces"] = m.FaceCount();
            out["points"] = s.points;
            out["corners"] = m.vertices.size();
            out["edges"] = s.edges;
            out["open_edges"] = s.open;
            out["edges_shared_by_3_or_more"] = s.tangled;
            out["closed"] = s.edges > 0 && s.open == 0;
            out["parts"] = s.parts;
            out["area"] = Round(s.area);
            if (s.edges > 0 && s.open == 0)
               out["volume"] = Round(std::fabs(s.volume));
            if (const auto* cloud = g->GetPointCloud())
               out["particles"] = cloud->size();
            if (const Polyline* c = g->GetCurve())
               out["curve_points"] = c->Count();
            if (g->GroupChildCount() > 0)
               out["members"] = g->GroupChildCount();
            return true;
         }
         json rows = json::array();
         size_t total = 0;
         if (what == "faces")
         {
            total = m.indices.size() / kCorners;
            for (size_t f = from; f < total && rows.size() < count; f++)
            {
               const V3 a = At(m.vertices[m.indices[f * 3]]), b = At(m.vertices[m.indices[f * 3 + 1]]), c = At(m.vertices[m.indices[f * 3 + 2]]);
               V3 n = Cross(b - a, c - a);
               const double l = Len(n);
               rows.push_back({ { "corners", { m.indices[f * 3], m.indices[f * 3 + 1], m.indices[f * 3 + 2] } },
                                { "center", J((a + b + c) * (1.0 / 3.0)) }, { "normal", J(l > 0 ? n * (1.0 / l) : n) }, { "area", Round(l * 0.5) } });
            }
         }
         else if (what == "curve")
         {
            const Polyline* c = g->GetCurve();
            total = c != nullptr ? (size_t)c->Count() : 0;
            for (size_t i = from; i < total && rows.size() < count; i++)
               rows.push_back(J({ c->points[i * 3], c->points[i * 3 + 1], c->points[i * 3 + 2] }));
         }
         else if (what == "particles")
         {
            const auto* cloud = g->GetPointCloud();
            total = cloud != nullptr ? cloud->size() : 0;
            for (size_t i = from; i < total && rows.size() < count; i++)
            {
               const Particle& q = (*cloud)[i];
               rows.push_back({ { "at", J({ q.px, q.py, q.pz }) }, { "speed", J({ q.vx, q.vy, q.vz }) }, { "size", q.scale }, { "age", q.age } });
            }
         }
         else
         {
            total = m.vertices.size();
            for (size_t i = from; i < total && rows.size() < count; i++)
            {
               const Vertex& v = m.vertices[i];
               rows.push_back({ { "at", J(At(v)) }, { "normal", J({ v.nx, v.ny, v.nz }) }, { "uv", { Round(v.u), Round(v.v) } } });
            }
         }
         out["of"] = total;
         out["rows"] = rows;
         return true;
      }

      // The faces a rule is true for. The rule is ordinary arithmetic over each face's own numbers.
      bool FacesWhere(const Mesh& m, const Mat4& world, std::string rule, std::vector<unsigned char>& picked, std::string& error)
      {
         const std::pair<const char*, const char*> names[] = { { "normal.", "n" }, { "center.", "c" }, { "world.", "w" } };
         for (const auto& n : names)
            for (size_t at; (at = rule.find(n.first)) != std::string::npos;)
               rule.replace(at, std::strlen(n.first), n.second);
         const size_t faces = m.indices.size() / kCorners;
         picked.assign(faces, 0);
         Box box;
         for (const Vertex& v : m.vertices)
            box.Add(At(v));
         const V3 span = box.Empty() ? V3() : box.hi - box.lo;
         std::map<std::string, float> k;
         for (size_t f = 0; f < faces; f++)
         {
            const Vertex &va = m.vertices[m.indices[f * 3]], &vb = m.vertices[m.indices[f * 3 + 1]], &vc = m.vertices[m.indices[f * 3 + 2]];
            const V3 a = At(va), b = At(vb), c = At(vc), mid = (a + b + c) * (1.0 / 3.0), w = Through(world, mid);
            V3 n = Cross(b - a, c - a);
            const double l = Len(n);
            n = l > 0 ? n * (1.0 / l) : n;
            k["nx"] = (float)n.x, k["ny"] = (float)n.y, k["nz"] = (float)n.z;
            k["cx"] = (float)mid.x, k["cy"] = (float)mid.y, k["cz"] = (float)mid.z;
            k["wx"] = (float)w.x, k["wy"] = (float)w.y, k["wz"] = (float)w.z;
            k["area"] = (float)(l * 0.5), k["index"] = (float)f, k["faces"] = (float)faces;
            k["u"] = (va.u + vb.u + vc.u) / 3.0f, k["v"] = (va.v + vb.v + vc.v) / 3.0f;
            k["height"] = span.y > 0 ? (float)((mid.y - box.lo.y) / span.y) : 0.0f;
            float r = 0.0f;
            if (!Expression::Evaluate(rule, 0.0, &k, nullptr, r, error))
            {
               error += ". A rule can use normal.x/y/z, center.x/y/z, world.x/y/z, height (0 bottom to 1 top), area, u, v, index, faces";
               return false;
            }
            picked[f] = r != 0.0f && !std::isnan(r);
         }
         return true;
      }

      bool MeshSelect(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = nullptr;
         IGeometrySource* g = GeometryOf(p, gn, error);
         if (g == nullptr)
            return false;
         const Mesh& m = g->GetMesh();
         std::vector<unsigned char> picked;
         if (!FacesWhere(m, g->GetModelMatrix(), p.value("rule", std::string()), picked, error))
            return false;
         json list = json::array();
         int n = 0;
         double area = 0;
         Box box;
         const size_t limit = (size_t)p.value("list", 0);
         for (size_t f = 0; f < picked.size(); f++)
            if (picked[f])
            {
               n++;
               const V3 a = At(m.vertices[m.indices[f * 3]]), b = At(m.vertices[m.indices[f * 3 + 1]]), c = At(m.vertices[m.indices[f * 3 + 2]]);
               area += Len(Cross(b - a, c - a)) * 0.5;
               box.Add(a), box.Add(b), box.Add(c);
               if (list.size() < limit)
                  list.push_back(f);
            }
         out = { { "node", NameOf(*gn) }, { "count", n }, { "of", picked.size() }, { "area", Round(area) } };
         box.Put(out);
         if (limit > 0)
            out["faces"] = list;
         if (n > 0 && n <= 2000)
            out["selection"] = "sel f" + EditMesh::FaceSelectors(m, picked);
         return true;
      }

      // Edits a shape without touching the node that makes it: an Edit Mesh after it, or more steps on one already there.
      bool MeshEdit(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = nullptr;
         IGeometrySource* g = GeometryOf(p, gn, error);
         if (g == nullptr)
            return false;
         std::string ops = p.value("ops", std::string());
         const Mesh before = g->GetMesh();
         if (p.contains("rule"))
         {
            std::vector<unsigned char> picked;
            if (!FacesWhere(before, g->GetModelMatrix(), p.value("rule", std::string()), picked, error))
               return false;
            if (std::none_of(picked.begin(), picked.end(), [](unsigned char c) { return c != 0; }))
            {
               error = "no face answers the rule, so nothing would change";
               return false;
            }
            ops = "sel f" + EditMesh::FaceSelectors(before, picked) + "\n" + ops;
         }
         int missed = 0;
         const Mesh after = EditMesh::Apply(before, ops, &missed);
         if (missed > 0)
         {
            error = std::to_string(missed) + " step(s) did nothing: a name is wrong or its selection is empty";
            return false;
         }
         const int src = gn->index;
         auto* edit = dynamic_cast<EditMeshNode*>(gn->node.get());
         if (edit == nullptr)
         {
            std::vector<std::pair<int, int>> readers;
            for (const LinkInfo& l : gLinks)
               if (GraphNode::NodeIndexFromPin(l.srcPin) == src && GraphNode::OutputIndexFromPin(l.srcPin) == 0 &&
                   !GraphNode::IsParamPin(l.dstPin) && !GraphNode::IsColorPin(l.dstPin))
                  readers.push_back({ GraphNode::NodeIndexFromPin(l.dstPin), GraphNode::OffsetFromPin(l.dstPin) - 1 });
            const ImVec2 at = FindFreeSpawnPosition(ImVec2(gn->liveX + kBeside, gn->liveY));
            GraphNode* made = SpawnNode("Edit Mesh", "3D", at.x, at.y);
            if (made == nullptr)
            {
               error = "could not add an Edit Mesh";
               return false;
            }
            const int index = made->index;
            edit = dynamic_cast<EditMeshNode*>(made->node.get());
            if (!ConnectNodes(src, 0, index, 0, error))
               return false;
            for (const auto& r : readers)
               if (!ConnectNodes(index, 0, r.first, r.second, error))
                  return false;
            out["index"] = index;
         }
         else
            out["index"] = src;
         if (!edit->ops.empty() && edit->ops.back() != '\n')
            edit->ops += '\n';
         edit->ops += ops;
         out["faces_before"] = before.FaceCount();
         out["faces"] = after.FaceCount();
         Box box;
         for (const Vertex& v : after.vertices)
            box.Add(At(v));
         box.Put(out);
         return true;
      }

      // Binary glTF: one node per shape with its place, normals, UVs and plain material values.
      bool MeshExport(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeOf(p, error);
         if (gn == nullptr)
            return false;
         CookNow();
         std::vector<IGeometrySource*> shapes;
         if (auto* r = dynamic_cast<Render3DNode*>(gn->node.get()))
            for (IGeometrySource* g : r->FlattenedGeometry())
               Leaves(g, shapes);
         else
            Leaves(dynamic_cast<IGeometrySource*>(gn->node.get()), shapes);
         json doc = { { "asset", { { "version", "2.0" }, { "generator", "Infinite" } } }, { "scene", 0 } };
         json nodes = json::array(), meshes = json::array(), materials = json::array(), views = json::array(), access = json::array(),
              roots = json::array();
         std::string bin;
         const auto put = [&](const void* data, size_t bytes, int target)
         {
            views.push_back({ { "buffer", 0 }, { "byteOffset", bin.size() }, { "byteLength", bytes }, { "target", target } });
            bin.append((const char*)data, bytes);
            while (bin.size() % kWord != 0)
               bin.push_back('\0');
            return views.size() - 1;
         };
         size_t faces = 0;
         for (IGeometrySource* g : shapes)
         {
            const Mesh& m = g->GetMesh();
            if (m.vertices.empty() || m.indices.size() < kCorners)
               continue;
            std::vector<float> pos, nor, uv;
            Box box;
            for (const Vertex& v : m.vertices)
            {
               pos.insert(pos.end(), { v.px, v.py, v.pz });
               const double l = std::sqrt((double)v.nx * v.nx + (double)v.ny * v.ny + (double)v.nz * v.nz);
               if (l > 1e-12)
                  nor.insert(nor.end(), { (float)(v.nx / l), (float)(v.ny / l), (float)(v.nz / l) });
               else
                  nor.insert(nor.end(), { 0.0f, 1.0f, 0.0f });
               uv.insert(uv.end(), { v.u, 1.0f - v.v });
               box.Add(At(v));
            }
            const size_t n = m.vertices.size(), a = access.size();
            access.push_back({ { "bufferView", put(pos.data(), pos.size() * kWord, 34962) }, { "componentType", 5126 }, { "count", n }, { "type", "VEC3" },
                               { "min", { (float)box.lo.x, (float)box.lo.y, (float)box.lo.z } }, { "max", { (float)box.hi.x, (float)box.hi.y, (float)box.hi.z } } });
            access.push_back({ { "bufferView", put(nor.data(), nor.size() * kWord, 34962) }, { "componentType", 5126 }, { "count", n }, { "type", "VEC3" } });
            access.push_back({ { "bufferView", put(uv.data(), uv.size() * kWord, 34962) }, { "componentType", 5126 }, { "count", n }, { "type", "VEC2" } });
            access.push_back({ { "bufferView", put(m.indices.data(), m.indices.size() * kWord, 34963) }, { "componentType", 5125 }, { "count", m.indices.size() }, { "type", "SCALAR" } });
            const Material mat = g->GetMaterial();
            json jm = { { "pbrMetallicRoughness", { { "baseColorFactor", { mat.color[0], mat.color[1], mat.color[2], mat.opacity } },
                                                   { "metallicFactor", mat.metallic }, { "roughnessFactor", mat.roughness } } } };
            if (mat.emission > 0.0f)
            {
               const auto e = [&](int i) { return std::clamp(mat.emissionColor[i] * mat.emission, 0.0f, 1.0f); };
               jm["emissiveFactor"] = { e(0), e(1), e(2) };
            }
            if (mat.opacity < 1.0f)
               jm["alphaMode"] = "BLEND";
            jm["doubleSided"] = m.twoSided;
            materials.push_back(jm);
            meshes.push_back({ { "primitives", json::array({ { { "attributes", { { "POSITION", a }, { "NORMAL", a + 1 }, { "TEXCOORD_0", a + 2 } } },
                                                                { "indices", a + 3 }, { "material", materials.size() - 1 } } }) } });
            json node = { { "mesh", meshes.size() - 1 } };
            const Mat4 world = g->GetModelMatrix();
            node["matrix"] = std::vector<float>(world.m, world.m + 16);
            if (const GraphNode* src = NodeBehind(g))
               node["name"] = NameOf(*src);
            roots.push_back(nodes.size());
            nodes.push_back(node);
            faces += m.indices.size() / kCorners;
         }
         if (nodes.empty())
         {
            error = NodeTitle(*gn) + " has no surface to export";
            return false;
         }
         doc["scenes"] = json::array({ { { "nodes", roots } } });
         doc["nodes"] = nodes, doc["meshes"] = meshes, doc["materials"] = materials, doc["bufferViews"] = views, doc["accessors"] = access;
         doc["buffers"] = json::array({ { { "byteLength", bin.size() } } });
         std::string text = doc.dump();
         while (text.size() % kWord != 0)
            text.push_back(' ');
         const std::string path = p.value("path", std::string());
         std::ofstream f(AppPaths::FsPath(path), std::ios::binary);
         const auto word = [&](uint32_t v) { f.write((const char*)&v, 4); };
         word(0x46546C67), word(2), word((uint32_t)(kGlbHead + text.size() + bin.size()));
         word((uint32_t)text.size()), word(0x4E4F534A), f.write(text.data(), (std::streamsize)text.size());
         word((uint32_t)bin.size()), word(0x004E4942), f.write(bin.data(), (std::streamsize)bin.size());
         f.close();
         if (!f)
         {
            error = "could not write " + path;
            return false;
         }
         out = { { "path", path }, { "bytes", kGlbHead + text.size() + bin.size() }, { "shapes", nodes.size() }, { "faces", faces } };
         return true;
      }

      json DescribeShape(IGeometrySource* g)
      {
         json o = json::object();
         if (const GraphNode* src = NodeBehind(g))
            o["name"] = NameOf(*src), o["index"] = src->index, o["type"] = src->typeName;
         const Mat4 world = g->GetModelMatrix();
         Box box;
         for (const Vertex& v : g->GetMesh().vertices)
            box.Add(Through(world, At(v)));
         if (const auto* cloud = g->GetPointCloud())
         {
            for (const Particle& q : *cloud)
               box.Add(Through(world, { q.px, q.py, q.pz }));
            o["particles"] = cloud->size();
         }
         box.Put(o);
         o["faces"] = g->GetMesh().FaceCount();
         if (const auto* copies = g->InstanceTransformOverride())
            o["copies"] = copies->size();
         const Material m = g->GetMaterial();
         o["material"] = { { "color", { Round(m.color[0]), Round(m.color[1]), Round(m.color[2]) } }, { "metallic", Round(m.metallic) },
                           { "roughness", Round(m.roughness) }, { "opacity", Round(m.opacity) }, { "glow", Round(m.emission) }, { "glass", Round(m.transmission) } };
         o["casts_shadow"] = g->CastsShadow();
         return o;
      }

      bool SceneList(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeOf(p, error);
         if (gn == nullptr)
            return false;
         CookNow();
         std::vector<IGeometrySource*> shapes;
         auto* r = dynamic_cast<Render3DNode*>(gn->node.get());
         if (r != nullptr)
            for (IGeometrySource* g : r->FlattenedGeometry())
               Leaves(g, shapes);
         else
            Leaves(dynamic_cast<IGeometrySource*>(gn->node.get()), shapes);
         if (r == nullptr && shapes.empty())
         {
            error = NodeTitle(*gn) + " is not a 3D scene or shape";
            return false;
         }
         out["objects"] = json::array();
         for (IGeometrySource* g : shapes)
            out["objects"].push_back(DescribeShape(g));
         if (r == nullptr)
            return true;
         json lights = json::array();
         for (LightNode* l : r->lights)
            if (l != nullptr)
            {
               json jl = { { "color", { Round(l->color[0]), Round(l->color[1]), Round(l->color[2]) } }, { "intensity", Round(l->intensity) } };
               for (const GraphNode& n : gNodes)
                  if (n.node.get() == static_cast<INode*>(l))
                     jl["name"] = NameOf(n), jl["index"] = n.index;
               lights.push_back(jl);
            }
         out["lights"] = lights;
         out["surroundings"] = Round(r->envIntensity);
         if (r->LastCamera().valid)
            out["camera"] = { { "eye", J({ r->LastCamera().eye[0], r->LastCamera().eye[1], r->LastCamera().eye[2] }) } };
         return true;
      }

      // How two shapes stand to each other: gap or overlap of their boxes, and the nearest pair of points.
      bool SceneMeasure(const json& p, json& out, std::string& error)
      {
         std::vector<V3> pts[2];
         Box box[2];
         const char* keys[2] = { "a", "b" };
         CookNow();
         for (int i = 0; i < 2; i++)
         {
            const int at = ResolveNode(p.value(keys[i], json()), error);
            GraphNode* gn = at < 0 ? nullptr : FindNodeByIndex(at);
            if (gn == nullptr)
               return false;
            std::vector<IGeometrySource*> shapes;
            Leaves(dynamic_cast<IGeometrySource*>(gn->node.get()), shapes);
            for (IGeometrySource* g : shapes)
               for (const Vertex& v : g->GetMesh().vertices)
                  pts[i].push_back(Through(g->GetModelMatrix(), At(v))), box[i].Add(pts[i].back());
            if (pts[i].empty())
            {
               error = NodeTitle(*gn) + " has no surface to measure";
               return false;
            }
         }
         const V3 gap { std::max(box[0].lo.x - box[1].hi.x, box[1].lo.x - box[0].hi.x), std::max(box[0].lo.y - box[1].hi.y, box[1].lo.y - box[0].hi.y),
                        std::max(box[0].lo.z - box[1].hi.z, box[1].lo.z - box[0].hi.z) };
         out["gap"] = J(gap);
         out["boxes_overlap"] = gap.x < 0 && gap.y < 0 && gap.z < 0;
         out["center_to_center"] = Round(Len((box[1].lo + box[1].hi) * 0.5 - (box[0].lo + box[0].hi) * 0.5));
         out["a_rests_on_b_by"] = Round(box[0].lo.y - box[1].hi.y);
         double best = 1e30;
         const size_t sa = std::max<size_t>(1, pts[0].size() / kPointsCompared), sb = std::max<size_t>(1, pts[1].size() / kPointsCompared);
         for (size_t i = 0; i < pts[0].size(); i += sa)
            for (size_t j = 0; j < pts[1].size(); j += sb)
            {
               const V3 d = pts[0][i] - pts[1][j];
               best = std::min(best, Dot(d, d));
            }
         out["nearest_points"] = Round(std::sqrt(best));
         out["nearest_is_exact"] = sa == 1 && sb == 1;
         return true;
      }

      bool SimRead(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeOf(p, error);
         if (gn == nullptr)
            return false;
         auto* g = dynamic_cast<IGeometrySource*>(gn->node.get());
         if (g == nullptr)
         {
            error = NodeTitle(*gn) + " does not make a 3D shape";
            return false;
         }
         std::vector<V3> now, before;
         const auto read = [&]
         {
            before.swap(now);
            now.clear();
            if (const auto* cloud = g->GetPointCloud())
               for (const Particle& q : *cloud)
                  now.push_back({ q.px, q.py, q.pz });
            else
               for (const Vertex& v : g->GetMesh().vertices)
                  now.push_back(At(v));
         };
         const double at = p.value("at", 1.0);
         const int every = std::max(1, p.value("every", 0));
         json track = json::array();
         OfflineRun run;
         read();
         double fastest = 0;
         const long steps = std::max(1L, std::lround(at * 60.0));
         double mean = 0, top = 0;
         size_t bad = 0;
         Box box;
         for (long i = 1; i <= steps; i++)
         {
            run.Step();
            read();
            const bool last = i == steps;
            mean = top = 0;
            bad = 0;
            const size_t n = std::min(now.size(), before.size());
            for (size_t k = 0; k < n; k++)
            {
               const double s = Len(now[k] - before[k]) * 60.0;
               if (!std::isfinite(s))
               {
                  bad++;
                  continue;
               }
               mean += s, top = std::max(top, s);
            }
            mean /= std::max<size_t>(1, n);
            fastest = std::max(fastest, top);
            if (last || (p.contains("every") && i % every == 0))
            {
               box = Box();
               for (const V3& v : now)
                  if (std::isfinite(v.x + v.y + v.z))
                     box.Add(v);
               if (p.contains("every") && track.size() < kTrackMost)
               {
                  json row = { { "at", Round(i / 60.0) }, { "speed", Round(mean) } };
                  box.Put(row);
                  track.push_back(row);
               }
            }
         }
         box.Put(out);
         out["points"] = now.size();
         out["max_speed"] = Round(fastest);
         out["speed_at_end"] = { { "mean", Round(mean) }, { "max", Round(top) } };
         out["at_rest"] = top < kStill;
         out["broken_points"] = bad;
         if (p.contains("every"))
            out["track"] = track;
         return true;
      }

      // Back to the first frame: one simulation, or every one in the patch.
      bool SimRestart(const json& p, json& out, std::string& error)
      {
         GraphNode* only = p.contains("node") ? NodeOf(p, error) : nullptr;
         if (p.contains("node") && only == nullptr)
            return false;
         json names = json::array();
         for (GraphNode& gn : gNodes)
         {
            if (only != nullptr && gn.index != only->index)
               continue;
            INode* n = gn.node.get();
            if (auto* rigid = dynamic_cast<RigidBodyNode*>(n))
               rigid->Reset();
            else if (auto* cloth = dynamic_cast<ClothNode*>(n))
               cloth->Reset();
            else if (auto* particles = dynamic_cast<ParticleSystemNode*>(n))
               particles->Reset();
            else if (auto* box = dynamic_cast<SimBoxNode*>(n))
               box->Restart();
            else if (auto* smoke = dynamic_cast<SmokeNode*>(n))
               smoke->Restart();
            else if (auto* walker = dynamic_cast<WalkerNode*>(n))
               walker->Restart();
            else
               continue;
            names.push_back(NameOf(gn));
         }
         if (names.empty())
         {
            error = only != nullptr ? NameOf(*only) + " is not a simulation" : "there is no simulation in the patch";
            return false;
         }
         out["restarted"] = names;
         return true;
      }

      // The node's own kick, aimed at one body: by number, or the one nearest a place.
      bool SimPush(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeOf(p, error);
         if (gn == nullptr)
            return false;
         auto* rigid = dynamic_cast<RigidBodyNode*>(gn->node.get());
         const json by = p.value("by", json::array());
         const auto isPlace = [](const json& v) { return v.size() == kCorners && std::all_of(v.begin(), v.end(), [](const json& x) { return x.is_number(); }); };
         if (rigid == nullptr || !isPlace(by) || (p.contains("near") && !isPlace(p["near"])))
         {
            error = rigid == nullptr ? NameOf(*gn) + " is not a Rigid Body" : "by and near are three numbers, x, y and z";
            return false;
         }
         CookNow();
         int body = p.value("body", 0);
         if (p.contains("near"))
         {
            double best = std::numeric_limits<double>::max();
            for (size_t i = 0; i < rigid->BodyCount(); i++)
            {
               float at[kCorners];
               rigid->BodyPlace(i, at);
               double far = 0;
               for (size_t k = 0; k < kCorners; k++)
                  far += std::pow(at[k] - p["near"][k].get<double>(), 2);
               if (far < best)
                  best = far, body = (int)i + 1;
            }
         }
         if (body < 0 || (size_t)body > rigid->BodyCount())
         {
            error = "there are " + std::to_string(rigid->BodyCount()) + " bodies; 0 is all of them";
            return false;
         }
         rigid->kickBody = body;
         rigid->kickX = by[0], rigid->kickY = by[1], rigid->kickZ = by[2];
         rigid->kickTime = p.value("at", 0.0f);
         rigid->Reset();
         out = { { "body", body }, { "bodies", rigid->BodyCount() }, { "at", rigid->kickTime } };
         return true;
      }

      struct Key { double at, value; int interp, easing; };

      // Keys live in an MSEG set to seconds, bound to the control; the binding's range carries the values' real units.
      struct Track
      {
         GraphNode* target = nullptr;
         int param = -1, source = -1;
         MSEGNode* curve = nullptr;
         std::vector<Key> keys;
         float lo = 0, hi = 1;
      };

      // The bend of a held stretch changes nothing, so it can mark an end point that is not a key. Saves exactly.
      constexpr float kNotAKey = 0.0078125f;

      bool LoadTrack(const json& p, Track& t, std::string& error)
      {
         t.target = NodeOf(p, error);
         if (t.target == nullptr)
            return false;
         const std::string key = p.value("key", std::string());
         t.param = ParamIndexOfKeyOnNode(*t.target, key);
         if (t.param < 0)
            t.param = ParamIndexOfKeyOnNode(*t.target, "p." + key);
         if (t.param < 0)
         {
            const std::vector<std::string> keys = ModulatableKeysOfType(t.target->typeName);
            const auto& drawn = Modulation::Instance().FrameParams();
            if (keys.empty() && std::none_of(drawn.begin(), drawn.end(), [&](const ParamRef& r) { return r.nodeIndex == t.target->index; }))
            {
               // A node registers its controls when it is drawn; the client retries on this text.
               gParamProbeNode = t.target->index;
               error = t.target->typeName + " has no controls yet; retry on the next frame";
               return false;
            }
            error = NodeTitle(*t.target) + " has no slider named '" + key + "' to key";
            for (size_t i = 0; i < keys.size(); i++)
               error += (i == 0 ? "; it has: " : ", ") + keys[i];
            if (dynamic_cast<IGeometrySource*>(t.target->node.get()) != nullptr &&
                (key.rfind("pos", 0) == 0 || key.rfind("rot", 0) == 0 || key.rfind("scale", 0) == 0))
               error += ". To move it, wire it into a Transform node and key that node's offsetX, rotX or scaleX";
            return false;
         }
         const Modulation::Source s = Modulation::Instance().ModulatorFor(t.target->index, t.param);
         GraphNode* from = s.nodeIndex >= 0 ? FindNodeByIndex(s.nodeIndex) : nullptr;
         auto* m = from != nullptr ? dynamic_cast<MSEGNode*>(from->node.get()) : nullptr;
         if (m == nullptr || m->rateMode != MSEGNode::kRateSeconds)
         {
            if (from != nullptr)
            {
               error = "'" + key + "' already follows " + NodeTitle(*from) + "; unbind it first";
               return false;
            }
            return true;
         }
         t.source = from->index, t.curve = m;
         t.lo = s.hasRange ? s.lo : 0.0f, t.hi = s.hasRange ? s.hi : 1.0f;
         const auto& q = m->points;
         size_t a = 0, b = q.size();
         // An end the shape needs but nobody keyed carries kNotAKey (StoreTrack).
         if (b - a > 1 && q[a].curve == kNotAKey)
            a++;
         if (b - a > 1 && q[b - 1].curve == kNotAKey)
            b--;
         for (size_t i = a; i < b; i++)
            t.keys.push_back({ q[i].x * m->lengthSec, t.lo + (t.hi - t.lo) * q[i].y, q[i].interp, q[i].easing });
         return true;
      }

      bool StoreTrack(Track& t, std::string& error)
      {
         std::sort(t.keys.begin(), t.keys.end(), [](const Key& a, const Key& b) { return a.at < b.at; });
         const int target = t.target->index;
         if (t.curve == nullptr)
         {
            const ImVec2 at = FindFreeSpawnPosition(ImVec2(t.target->liveX - kBeside, t.target->liveY + kBelow));
            GraphNode* made = SpawnNode("MSEG", "Modulators", at.x, at.y);
            if (made == nullptr)
            {
               error = "could not add the curve that holds the keys";
               return false;
            }
            t.source = made->index;
            t.curve = dynamic_cast<MSEGNode*>(made->node.get());
            t.curve->rateMode = MSEGNode::kRateSeconds;
            t.curve->play = ModShapes::kPlayOnce;
            t.curve->freeRun = false;
            t.curve->loop = false;
            t.curve->speed = 1.0f;
            Modulation::Instance().Bind(target, t.param, t.source, 0);
         }
         double lo = 1e30, hi = -1e30;
         for (const Key& k : t.keys)
            lo = std::min(lo, k.value), hi = std::max(hi, k.value);
         if (hi - lo < 1e-9)
            hi = lo + 1.0;
         const double end = t.keys.back().at, length = end > 0.0 ? end : 1.0;
         auto& q = t.curve->points;
         q.clear();
         const auto add = [&](double at, double value, int interp, int easing, float mark = 0.0f)
         {
            MSEGNode::Point pt { (float)(at / length), (float)((value - lo) / (hi - lo)), mark };
            pt.interp = interp, pt.easing = easing;
            q.push_back(pt);
         };
         if (t.keys.front().at > 0.0)
            add(0.0, t.keys.front().value, ModShapes::kInterpConstant, 0, kNotAKey);
         for (const Key& k : t.keys)
            add(k.at, k.value, k.interp, k.easing);
         if (end <= 0.0) // same value at both ends, so the key keeps the ease it was given
            add(length, t.keys.back().value, ModShapes::kInterpConstant, 0, kNotAKey);
         t.curve->lengthSec = (float)length;
         ModShapes::MsegAutoHandles(q.data(), (int)q.size());
         t.curve->Normalize();
         t.lo = (float)lo, t.hi = (float)hi;
         Modulation::Instance().SetRange(target, t.param, t.lo, t.hi);
         return true;
      }

      const char* EaseName(int interp)
      {
         return interp == ModShapes::kInterpConstant ? "hold" : interp == ModShapes::kInterpBezier ? "smooth" : "linear";
      }

      void PutKeys(const Track& t, json& out)
      {
         out["keys"] = json::array();
         for (const Key& k : t.keys)
            out["keys"].push_back({ { "at", Round(k.at) }, { "value", Round(k.value) }, { "ease", EaseName(k.interp) } });
         if (t.source >= 0)
            out["curve"] = t.source;
      }

      bool KeysSet(const json& p, json& out, std::string& error)
      {
         Track t;
         if (!LoadTrack(p, t, error))
            return false;
         json rows = p.contains("keys") ? p["keys"] : json::array({ p });
         if (!p.contains("keys") && (!p.contains("at") || !p.contains("value")))
         {
            error = "give at (seconds) and value, or keys: a list of {at, value, ease}";
            return false;
         }
         for (const json& r : rows)
         {
            if (!r.is_object() || !r.contains("at") || !r["at"].is_number() || !r.contains("value") || !r["value"].is_number() || r["at"].get<double>() < 0.0)
            {
               error = "each key needs at (seconds, 0 or later) and a number for value";
               return false;
            }
            const std::string ease = r.value("ease", p.value("ease", std::string("linear")));
            const Key k { r["at"].get<double>(), r["value"].get<double>(),
                          ease == "hold" ? ModShapes::kInterpConstant : ease == "smooth" ? ModShapes::kInterpBezier : ModShapes::kInterpLinear, 0 };
            t.keys.erase(std::remove_if(t.keys.begin(), t.keys.end(), [&](const Key& o) { return std::fabs(o.at - k.at) < 1e-4; }), t.keys.end());
            t.keys.push_back(k);
         }
         if ((int)t.keys.size() + kEnds > MSEGNode::kMaxPoints)
         {
            error = "too many keys on one control; the most is " + std::to_string(MSEGNode::kMaxPoints - 2);
            return false;
         }
         if (!StoreTrack(t, error))
            return false;
         PutKeys(t, out);
         return true;
      }

      bool KeysRemove(const json& p, json& out, std::string& error)
      {
         Track t;
         if (!LoadTrack(p, t, error))
            return false;
         const double at = p.value("at", 0.0);
         const size_t was = t.keys.size();
         t.keys.erase(std::remove_if(t.keys.begin(), t.keys.end(), [&](const Key& o) { return std::fabs(o.at - at) < 1e-3; }), t.keys.end());
         if (t.keys.size() == was)
         {
            error = "there is no key at that time";
            return false;
         }
         if (t.keys.empty())
            Modulation::Instance().Unbind(t.target->index, t.param);
         else if (!StoreTrack(t, error))
            return false;
         PutKeys(t, out);
         return true;
      }

      bool KeysList(const json& p, json& out, std::string& error)
      {
         Track t;
         if (!LoadTrack(p, t, error))
            return false;
         PutKeys(t, out);
         return true;
      }

      bool KeysValue(const json& p, json& out, std::string& error)
      {
         Track t;
         if (!LoadTrack(p, t, error))
            return false;
         if (t.curve == nullptr)
         {
            error = "that control has no keys";
            return false;
         }
         const double x = std::clamp(p.value("at", 0.0) / std::max(kShortest, t.curve->lengthSec), 0.0, 1.0);
         out["value"] = Round(t.lo + (t.hi - t.lo) * t.curve->Evaluate((float)x));
         return true;
      }

      // How a control follows what drives it, as numbers: the transfer curve, plus the drawn shape when there is one.
      bool CurveGet(const json& p, json& out, std::string& error)
      {
         const int i = ResolveNode(p.contains("dst") ? p["dst"] : p.value("node", json("selected")), error);
         GraphNode* gn = i < 0 ? nullptr : FindNodeByIndex(i);
         if (gn == nullptr)
            return false;
         const std::string key = p.value("key", std::string());
         int param = ParamIndexOfKeyOnNode(*gn, key);
         if (param < 0)
            param = ParamIndexOfKeyOnNode(*gn, "p." + key);
         const Modulation::Source s = param < 0 ? Modulation::Source() : Modulation::Instance().ModulatorFor(gn->index, param);
         if (param < 0 || s.nodeIndex < 0)
         {
            error = param < 0 ? NodeTitle(*gn) + " has no control named '" + key + "'" : "nothing drives '" + key + "'";
            return false;
         }
         const float lo = s.hasRange ? s.lo : 0.0f, hi = s.hasRange ? s.hi : 1.0f;
         out = { { "from", s.nodeIndex }, { "lo", lo }, { "hi", hi }, { "bend", s.curve }, { "smooth_ms", s.smoothMs }, { "on", s.enabled } };
         json pts = json::array();
         const int n = std::max(2, p.value("count", 9));
         for (int k = 0; k < n; k++)
         {
            const float x = (float)k / (n - 1);
            pts.push_back({ Round(x), Round(lo + (hi - lo) * ApplyModulationCurve(x, s.curve)) });
         }
         out["points"] = pts;
         GraphNode* from = FindNodeByIndex(s.nodeIndex);
         if (auto* m = from != nullptr ? dynamic_cast<MSEGNode*>(from->node.get()) : nullptr)
         {
            json shape = json::array();
            for (const auto& q : m->points)
               shape.push_back({ Round(q.x), Round(q.y) });
            out["shape"] = shape;
         }
         return true;
      }

      bool CurveSet(const json& p, json& out, std::string& error)
      {
         const int i = ResolveNode(p.contains("dst") ? p["dst"] : p.value("node", json("selected")), error);
         GraphNode* gn = i < 0 ? nullptr : FindNodeByIndex(i);
         if (gn == nullptr)
            return false;
         Modulation& mod = Modulation::Instance();
         // A drawn shape is edited on the MSEG itself; a binding's bend, range and smoothing on the control it drives.
         if (auto* m = dynamic_cast<MSEGNode*>(gn->node.get()); m != nullptr && p.contains("points"))
         {
            std::vector<MSEGNode::Point> pts;
            for (const json& q : p["points"])
            {
               if (!q.is_array() || q.size() < kEnds || !q[0].is_number() || !q[1].is_number())
               {
                  error = "points is a list of [x, y], each 0 to 1";
                  return false;
               }
               MSEGNode::Point pt { std::clamp(q[0].get<float>(), 0.0f, 1.0f), std::clamp(q[1].get<float>(), 0.0f, 1.0f), 0.0f };
               pt.interp = p.value("ease", std::string("linear")) == "smooth" ? ModShapes::kInterpBezier : ModShapes::kInterpLinear;
               pts.push_back(pt);
            }
            if (pts.size() < kEnds || (int)pts.size() > MSEGNode::kMaxPoints)
            {
               error = "a shape needs 2 to " + std::to_string(MSEGNode::kMaxPoints) + " points";
               return false;
            }
            std::sort(pts.begin(), pts.end(), [](const auto& a, const auto& b) { return a.x < b.x; });
            pts.front().x = 0.0f, pts.back().x = 1.0f;
            m->points.assign(pts.begin(), pts.end());
            ModShapes::MsegAutoHandles(m->points.data(), (int)m->points.size());
            m->Normalize();
            out["points"] = m->points.size();
            return true;
         }
         const std::string key = p.value("key", std::string());
         int param = ParamIndexOfKeyOnNode(*gn, key);
         if (param < 0)
            param = ParamIndexOfKeyOnNode(*gn, "p." + key);
         if (param < 0 || !mod.IsModulated(gn->index, param))
         {
            error = "nothing drives '" + key + "' on " + NodeTitle(*gn);
            return false;
         }
         if (p.contains("bend"))
            mod.SetCurve(gn->index, param, p.value("bend", 0.0f));
         if (p.contains("smooth_ms"))
            mod.SetSmooth(gn->index, param, p.value("smooth_ms", 0.0f));
         if (p.contains("on"))
            mod.SetEnabled(gn->index, param, p.value("on", true));
         if (p.contains("lo") && p.contains("hi"))
            mod.SetRange(gn->index, param, p.value("lo", 0.0f), p.value("hi", 1.0f));
         return CurveGet(p, out, error);
      }
   }

   void DeclareScene()
   {
      const auto add = [](const char* name, const char* area, const char* about, const char* args, const char* returns, const char* example, bool edits,
                          Cost cost, Run run) { Declare({ name, area, about, args, returns, example, edits, cost, std::move(run), {} }); };

      add("mesh.read", "mesh", "What a node's shape really is: faces, points, holes, size, area, volume; or its rows of data",
          "node:node! what:summary|points|faces|curve|particles=summary from:int=0 count:int[1,10000]=100", "faces, points, closed, size, area, or rows",
          R"j({"node":"a","what":"summary"})j", false, Cost::Cook, MeshRead);
      add("mesh.select", "mesh", "Find faces by a rule instead of by number, so it still holds when the shape changes",
          "node:node! rule:text! {arithmetic over normal.x/y/z, center.x/y/z, world.x/y/z, height, area, u, v, index, faces} list:int[0,10000]=0 {how many face numbers to give back}",
          "count, of, area, selection for mesh.edit", R"j({"node":"a","rule":"normal.y > 0.9"})j", false, Cost::Cook, MeshSelect);
      add("mesh.edit", "mesh", "Change a shape without destroying it: adds an Edit Mesh after the node, or more steps to one, and moves its wires over",
          "node:node! ops:text! {one step per line: sel, move, rotate, scale, extrude, inset, delete, bend, shear, tosphere, or loopcut ax ay az bx by bz count slide: new edges round the ring the edge a-b is in} rule:text {faces to select first, as in mesh.select}",
          "index of the Edit Mesh, faces before and after, size", R"j({"node":"a","rule":"normal.y > 0.9","ops":"extrude 0.3"})j", true, Cost::Cook, MeshEdit);
      add("mesh.export", "mesh", "Write a shape or a whole scene to a .glb file other 3D apps open",
          "node:node! path:text!", "path, bytes, shapes, faces", R"j({"node":"r","path":"scene.glb"})j", false, Cost::Cook, MeshExport);
      add("scene.list", "scene3d", "Everything standing in a 3D scene: each object's place, real size and material, the lights and the camera",
          "node:node! {a Render 3D, a group or one shape}", "objects, lights, camera", R"j({"node":"r"})j", false, Cost::Cook, SceneList);
      add("scene.measure", "scene3d", "How two objects stand to each other: gap on each axis, overlap, nearest points",
          "a:node! b:node!", "gap, boxes_overlap, nearest_points, a_rests_on_b_by", R"j({"a":"cup","b":"table"})j", false, Cost::Cook, SceneMeasure);
      add("sim.read", "simulation", "Run a simulation from the start to a time and read what happened: speed, size, whether it settled or broke",
          "node:node! at:number[0,120]=1 {seconds} every:int[1,3600] {also give a row every so many frames}",
          "points, max_speed, at_rest, broken_points, track", R"j({"node":"c","at":1.0})j", false, Cost::Cook, SimRead);
      add("sim.restart", "simulation", "Send a simulation back to its first frame, or all of them", "node:node", "restarted", R"j({"node":"c"})j", false, Cost::Instant, SimRestart);
      add("sim.push", "simulation", "Push one body of a Rigid Body at a chosen moment, or all of them, then run it from the start",
          "node:node! by:list! {speed added, x, y, z} at:number[0,20]=0 {seconds} body:int[0,256]=0 {which one, from 1; 0 is all} near:list {or the one nearest this place}",
          "body, bodies, at", R"j({"node":"rb","by":[0,5,0],"at":0.5,"body":1})j", true, Cost::Cook, SimPush);
      add("keys.set", "animation", "Put a key on any control: at this second it has this value",
          "node:node! key:text! {the control's name} at:number {seconds} value:number ease:linear|smooth|hold=linear keys:list {or many at once: {at, value, ease}}",
          "keys", R"j({"node":"move","key":"offsetX","at":4,"value":2})j", true, Cost::Instant, KeysSet);
      add("keys.list", "animation", "The keys on a control", "node:node! key:text!", "keys", R"j({"node":"move","key":"offsetX"})j", false, Cost::Instant, KeysList);
      add("keys.value", "animation", "What a keyed control is at a time", "node:node! key:text! at:number!", "value",
          R"j({"node":"move","key":"offsetX","at":2})j", false, Cost::Instant, KeysValue);
      add("keys.remove", "animation", "Take one key off a control", "node:node! key:text! at:number!", "keys",
          R"j({"node":"a","key":"posX","at":4})j", true, Cost::Instant, KeysRemove);
      add("curve.get", "curves", "How a control follows what drives it, as points, with its range, bend and smoothing",
          "dst:node node:node key:text! count:int[2,1025]=9", "points, lo, hi, bend, shape", R"j({"dst":"c","key":"sizeX"})j", false, Cost::Instant, CurveGet);
      add("curve.set", "curves", "Change that: range, bend, smoothing; or draw an MSEG's shape from points",
          "dst:node node:node key:text lo:number hi:number bend:number[-1,1] smooth_ms:number on:bool points:list {[x, y] pairs, for an MSEG} ease:linear|smooth=linear",
          "points, lo, hi", R"j({"dst":"c","key":"sizeX","lo":0.2,"hi":0.8,"bend":0.5})j", true, Cost::Instant, CurveSet);
   }
}
