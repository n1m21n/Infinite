// "Why is it black / silent / empty?" answered with the node at fault, and the measurements that answer rests on.
// Known faults (a wire, a file, an error in code) are read directly. For the rest the answer is proved, not guessed:
// find the first node on the way where the signal dies, put its controls back to their defaults, and keep only the
// ones without which it stays dead.
#include "audio/AudioEngine.h"
#include "audio/ParamMailbox.h"
#include "app/graph/ApiRegistry.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>

#include "app/AppShared.h"
#include "app/graph/StartOver.h"
#include "app/graph/OfflineGraph.h"
#include "platform/AppPaths.h"
#include "core/NodeFactory.h"
#include "nodes/AudioNodes.h"
#include "nodes/Geometry3DNodes.h"
#include "nodes/SceneNodes.h"

namespace app::api
{
   extern int gTakeFps;   // read where the frame loop paces itself (StagePresent.cpp)

   namespace
   {
      using Params = std::vector<std::pair<std::string, std::string>>;
      constexpr double kRate = 48000.0;
      constexpr double kSilent = 0.0032; // -50 dB
      constexpr double kPatience = 4.0;  // seconds listened to a control that moves

      std::string NameOf(const GraphNode& gn) { return gn.patchId.empty() ? NodeTitle(gn) : gn.patchId; }
      double Round(double v) { return std::isfinite(v) ? std::round(v * 1e4) / 1e4 : v; }
      double Db(double v) { return Round(20.0 * std::log10(std::max(v, 1e-9))); }
      std::string Lower(std::string s)
      {
         for (char& c : s)
            c = (char)std::tolower((unsigned char)c);
         return s;
      }

      // Which nodes feed which, as the nodes hold it now: the canvas's own copy (gLinks) lags a frame and is empty without a window.
      std::map<int, std::vector<int>> gFeeds;

      void ReadWiring()
      {
         gFeeds.clear();
         const Patch::Data d = BuildPatchData();
         for (const auto* list : { &d.cables, &d.geometry, &d.audio, &d.notes })
            for (const Patch::CableRecord& c : *list)
               if (auto& in = gFeeds[c.dstIndex]; std::find(in.begin(), in.end(), c.srcIndex) == in.end())
                  in.push_back(c.srcIndex);
      }

      std::vector<int> InputsOf(int index)
      {
         const auto it = gFeeds.find(index);
         return it == gFeeds.end() ? std::vector<int>() : it->second;
      }

      // Everything the target is made from, sources first.
      void Upstream(int index, std::set<int>& seen, std::vector<int>& order)
      {
         if (!seen.insert(index).second)
            return;
         for (int i : InputsOf(index))
            Upstream(i, seen, order);
         order.push_back(index);
      }

      struct Sound
      {
         std::vector<float> l, r;
         double settled = 0; // the peak after the first moment
         double peak = 0, rms = 0;
         bool ok = false;
      };

      // Every control an LFO, envelope or expression drives in what `index` is made from, played through once and
      // written down. Empty when nothing is driven, which costs nothing.
      std::vector<OfflineGraph::Moves> Driven(const Patch::Data& data, int index, double seconds)
      {
         const std::vector<int> chain = ChainTo(index);
         std::set<int> moving;
         for (const auto& m : data.modulation)
            if (std::find(chain.begin(), chain.end(), m.dstIndex) != chain.end())
               moving.insert(m.dstIndex);
         for (const auto& e : data.expressions)
            if (std::find(chain.begin(), chain.end(), e.dstIndex) != chain.end())
               moving.insert(e.dstIndex);
         std::vector<OfflineGraph::Moves> out;
         if (moving.empty())
            return out;
         std::map<std::pair<int, std::string>, OfflineGraph::Moves> kept;
         for (OfflineRun run; run.Seconds() < seconds; run.Step())
            for (const int i : moving)
            {
               GraphNode* gn = FindNodeByIndex(i);
               Params now;
               if (gn != nullptr && gn->node != nullptr)
                  Patch::SaveParams(gn->node.get(), now);
               for (auto& [key, text] : now)
               {
                  OfflineGraph::Moves& m = kept[{ i, key }];
                  if (m.at.empty() || m.at.back().second != text)
                     m.at.push_back({ run.Seconds(), text });
               }
            }
         for (auto& [id, m] : kept)
            if (m.at.size() > 1)
            {
               m.node = id.first, m.key = id.second;
               out.push_back(std::move(m));
            }
         return out;
      }

      Sound Hear(const Patch::Data& data, int index, double seconds, std::vector<OfflineGraph::Moves> moves = {})
      {
         Sound s;
         OfflineGraph g;
         for (OfflineGraph::Moves& m : moves)
            g.AddMoves(std::move(m));
         // The last frame's stamp is on the window's clock, not this one's: without this a moved control glides
         // towards a moment that never comes. The next frame stamps it again.
         ParamMailbox::PublishFrame(-1.0, 0.0);
         if (!g.Build(data, index) || !g.Prepare(kRate) || !g.Render((int)(seconds * kRate), s.l, s.r))
            return s;
         double sum = 0;
         for (size_t i = 0; i < s.l.size(); i++)
         {
            s.peak = std::max({ s.peak, (double)std::fabs(s.l[i]), (double)std::fabs(s.r[i]) });
            if (i > (size_t)(0.06 * kRate))
               s.settled = std::max({ s.settled, (double)std::fabs(s.l[i]), (double)std::fabs(s.r[i]) });
            sum += 0.5 * ((double)s.l[i] * s.l[i] + (double)s.r[i] * s.r[i]);
         }
         s.rms = std::sqrt(sum / std::max<size_t>(1, s.l.size()));
         s.ok = true;
         return s;
      }

      struct Picture
      {
         int w = 0, h = 0;
         std::vector<unsigned char> px;
         double mean[4] = {}, lo = 1, hi = 0;
         bool ok = false;
         bool Dead() const { return ok && (mean[3] < 0.002 || hi < 0.012); }
      };

      Picture See(INode* n, bool opaque = false)
      {
         Picture p;
         p.ok = n != nullptr && ReadNodeImageRgba8(n, 0, opaque, p.w, p.h, p.px) && p.w > 0 && p.h > 0;
         if (!p.ok)
            return p;
         const size_t count = (size_t)p.w * p.h;
         for (size_t i = 0; i < count; i++)
         {
            const unsigned char* q = &p.px[i * 4];
            const double y = (0.2126 * q[0] + 0.7152 * q[1] + 0.0722 * q[2]) / 255.0;
            p.lo = std::min(p.lo, y), p.hi = std::max(p.hi, y);
            for (int c = 0; c < 4; c++)
               p.mean[c] += q[c] / 255.0;
         }
         for (double& m : p.mean)
            m /= (double)count;
         return p;
      }

      // The fewest of a node's own settings that, put back to their defaults, make `alive` true again.
      // `apply` puts a full set of settings in place. Empty when the defaults do not help either.
      Params Culprits(const std::string& type, const Params& now, const std::function<void(const Params&)>& apply, const std::function<bool()>& alive)
      {
         std::unique_ptr<INode> fresh(NodeFactory::Instance().MakeNode(type));
         if (fresh == nullptr)
            return {};
         Params def, changed;
         Patch::SaveParams(fresh.get(), def);
         for (const auto& d : def)
            for (const auto& n : now)
               if (n.first == d.first && n.second != d.second)
                  changed.push_back(d);
         const auto with = [&](const Params& reset)
         {
            Params all = now;
            for (auto& a : all)
               for (const auto& r : reset)
                  if (a.first == r.first)
                     a.second = r.second;
            apply(all);
            return alive();
         };
         if (changed.empty() || changed.size() > 64 || !with(changed))
         {
            apply(now);
            return {};
         }
         for (size_t i = 0; i < changed.size();)
         {
            Params fewer = changed;
            fewer.erase(fewer.begin() + (long)i);
            if (with(fewer))
               changed = fewer;
            else
               i++;
         }
         apply(now);
         return changed;
      }

      // What kind of fault a control is, by what the control does.
      const char* CodeFor(const std::string& key, bool sound, bool fed)
      {
         const std::string k = Lower(key);
         const auto has = [&](std::initializer_list<const char*> words)
         { return std::any_of(words.begin(), words.end(), [&](const char* w) { return k.find(w) != std::string::npos; }); };
         if (sound)
            return has({ "volume", "gain", "level", "amp", "mix" }) || !fed ? "silent" : "turns_silent";
         if (has({ "pos", "offset", "translate", "centerx", "centery" }))
            return "outside_frame";
         if (has({ "size", "scale", "width", "height", "radius", "length" }))
            return "zero_size";
         if (has({ "opacity", "alpha", "color" }) && !has({ "bright" }))
            return "transparent";
         return "turns_black";
      }

      struct Finder
      {
         json causes = json::array();
         std::set<int> blamed;

         void Add(const GraphNode& gn, const char* code, std::string why, json fix = json())
         {
            if (!blamed.insert(gn.index).second)
               return;
            json c = { { "id", NameOf(gn) }, { "index", gn.index }, { "type", gn.typeName }, { "code", code }, { "why", std::move(why) } };
            if (!fix.is_null())
               c["fix"] = std::move(fix);
            causes.push_back(std::move(c));
         }

         void AddProved(const GraphNode& gn, const Params& reset, const Params& now, bool sound, bool fed)
         {
            std::string list;
            json fix = json::array();
            for (const auto& r : reset)
            {
               const std::string name = r.first.substr(r.first.find(' ') + 1);
               for (const auto& n : now)
                  if (n.first == r.first)
                     list += (list.empty() ? "" : " and ") + name + " is " + n.second;
               fix.push_back({ { "method", "set_param" }, { "params", { { "index", gn.index }, { "name", name }, { "value", r.second } } } });
            }
            Add(gn, CodeFor(reset.front().first, sound, fed),
                list + ". With the default value" + (reset.size() > 1 ? "s" : "") + " it " + (sound ? "sounds" : "shows") + " again", fix);
         }
      };

      // Faults that can be read without rendering anything.
      void Plain(Finder& f, GraphNode& gn)
      {
         INode* n = gn.node.get();
         if (const std::string e = n->CodeError(); !e.empty())
            return f.Add(gn, "code_error", e);
         Params params;
         Patch::SaveParams(n, params);
         const bool saves = dynamic_cast<OutputNode*>(n) != nullptr; // its path is where a picture will be written
         for (const auto& p : params)
         {
            if (saves)
               break;
            const std::string key = Lower(p.first);
            std::error_code ec;
            if (p.second.size() > 1 && p.second[0] == '/' && p.second.find('\n') == std::string::npos &&
                (key.find("path") != std::string::npos || key.find("file") != std::string::npos) &&
                !std::filesystem::exists(AppPaths::FsPath(p.second), ec))
               return f.Add(gn, "file_missing", "the file is not there: " + p.second);
         }
         if (const NodeIssue issue = n->Issue())
            return f.Add(gn, issue.fix == NodeIssue::Fix::Relink ? "file_missing" : "node_warning", issue.reason);
         if (dynamic_cast<LightNode*>(n) == nullptr && dynamic_cast<CameraNode*>(n) == nullptr && InputsOf(gn.index).empty() && InputCountFor(gn) > 0)
         {
            // A node that only passes on what it is given, given nothing.
            const bool sink = dynamic_cast<IAudioSource*>(n) == nullptr && n->AudioInputSlot(0) != nullptr;
            const bool scene = dynamic_cast<Render3DNode*>(n) != nullptr;
            const bool blank = !sink && !scene && n->AudioInputSlot(0) == nullptr && n->NoteInputSlot(0) == nullptr &&
                               dynamic_cast<IGeometrySource*>(n) == nullptr && n->ModulatorInputCount() == 0 &&
                               (n->GetOutputTexture() == 0 || See(n).Dead());
            auto* g = dynamic_cast<IGeometrySource*>(n);
            const bool hollow = g != nullptr && g->GetMesh().vertices.empty() && g->GetPointCloud() == nullptr && g->GetCurve() == nullptr &&
                                n->GeometryInputSlot(0) != nullptr;
            if (sink || scene || blank || hollow)
               f.Add(gn, "not_connected", "nothing is wired into it");
         }
      }

      // World-space corners of a shape's box; false when it has no surface.
      bool Bounds(IGeometrySource* g, float lo[3], float hi[3])
      {
         const Mat4 m = g->GetModelMatrix();
         const Mesh& mesh = g->GetMesh();
         if (mesh.vertices.empty())
            return false;
         for (int k = 0; k < 3; k++)
            lo[k] = 1e30f, hi[k] = -1e30f;
         for (const Vertex& v : mesh.vertices)
            for (int k = 0; k < 3; k++)
            {
               const float w = m.m[k] * v.px + m.m[4 + k] * v.py + m.m[8 + k] * v.pz + m.m[12 + k];
               lo[k] = std::min(lo[k], w), hi[k] = std::max(hi[k], w);
            }
         return true;
      }

      GraphNode* Behind(const void* node)
      {
         for (GraphNode& gn : gNodes)
            if (dynamic_cast<const void*>(gn.node.get()) == node)
               return &gn;
         return nullptr;
      }

      void Scene(Finder& f, GraphNode& gn, Render3DNode& r)
      {
         const Mat4 vp = Mat4::Multiply(r.LastCamera().proj, r.LastCamera().view);
         int shapes = 0, seen = 0;
         for (IGeometrySource* g : r.FlattenedGeometry())
         {
            float lo[3], hi[3];
            if (g == nullptr || !Bounds(g, lo, hi))
               continue;
            shapes++;
            if (hi[0] - lo[0] < 1e-6f && hi[1] - lo[1] < 1e-6f && hi[2] - lo[2] < 1e-6f)
            {
               if (GraphNode* src = Behind(dynamic_cast<const void*>(g)))
                  f.Add(*src, "zero_size", "its scale brings it down to a single point");
               continue;
            }
            if (g->GetMaterial().opacity <= 0.0f)
               if (GraphNode* src = Behind(dynamic_cast<const void*>(g)))
                  f.Add(*src, "transparent", "its material's opacity is 0");
            int out[6] = {};
            for (int c = 0; c < 8; c++)
            {
               const float p[3] = { c & 1 ? hi[0] : lo[0], c & 2 ? hi[1] : lo[1], c & 4 ? hi[2] : lo[2] };
               float q[4];
               for (int k = 0; k < 4; k++)
                  q[k] = vp.m[k] * p[0] + vp.m[4 + k] * p[1] + vp.m[8 + k] * p[2] + vp.m[12 + k];
               out[0] += q[0] < -q[3], out[1] += q[0] > q[3], out[2] += q[1] < -q[3], out[3] += q[1] > q[3], out[4] += q[3] <= 0.0f, out[5] += q[2] > q[3];
            }
            if (std::none_of(out, out + 6, [](int n) { return n == 8; }))
               seen++;
         }
         GraphNode* cam = r.camera != nullptr ? Behind(dynamic_cast<const void*>(r.camera)) : nullptr;
         if (shapes > 0 && seen == 0 && f.causes.empty() && r.LastCamera().valid)
            f.Add(cam != nullptr ? *cam : gn, "nothing_in_view", "every object is outside what the camera sees");
         bool any = false, lit = false;
         GraphNode* off = nullptr;
         for (LightNode* l : r.lights)
            if (l != nullptr)
            {
               any = true;
               lit = lit || l->intensity > 0.0f;
               off = off == nullptr && l->intensity <= 0.0f ? Behind(dynamic_cast<const void*>(l)) : off;
            }
         if (shapes > 0 && r.envIntensity <= 0.0f && !lit)
         {
            if (any && off != nullptr)
               f.Add(*off, "no_light", "its intensity is 0 and the surroundings give no light either");
            else if (!any)
               f.Add(gn, "no_light", "no light is wired in and the surroundings are at 0, so only the small built-in light is left");
         }
      }

      bool Why(const json& p, json& out, std::string& error)
      {
         const int index = ResolveNode(p.value("node", json("selected")), error);
         GraphNode* target = index < 0 ? nullptr : FindNodeByIndex(index);
         if (target == nullptr)
            return false;
         CookNow();
         ReadWiring();
         std::set<int> seen;
         std::vector<int> order;
         Upstream(index, seen, order);
         Finder f;
         for (int i : order)
            if (GraphNode* gn = FindNodeByIndex(i); gn != nullptr && !gn->node->bypassed)
               Plain(f, *gn);
         for (int i : order)
            if (GraphNode* gn = FindNodeByIndex(i))
               if (auto* r = dynamic_cast<Render3DNode*>(gn->node.get()); r != nullptr && f.causes.empty())
                  Scene(f, *gn, *r);

         // Where the signal dies: alive on the way in (or made here), dead on the way out.
         const bool sound = target->node->AudioInputSlot(0) != nullptr || dynamic_cast<IAudioSource*>(target->node.get()) != nullptr;
         json path = json::array();
         if (sound)
         {
            Patch::Data data = BuildPatchData();
            std::set<int> loud;
            for (int i : order)
            {
               GraphNode* gn = FindNodeByIndex(i);
               if (gn == nullptr || gn->node->bypassed || dynamic_cast<IAudioSource*>(gn->node.get()) == nullptr)
                  continue;
               Sound s = Hear(data, i, 0.5);
               if (s.peak < kSilent) // at rest: something may be turning it up later
                  if (auto moves = Driven(data, i, kPatience); !moves.empty())
                     s = Hear(data, i, kPatience, std::move(moves));
               path.push_back({ { "id", NameOf(*gn) }, { "peak_db", Db(s.peak) } });
               const auto in = InputsOf(i);
               const bool fed = std::any_of(in.begin(), in.end(), [&](int k) { return loud.count(k) != 0; });
               // A node being fed is judged once it settles: a closed filter still clicks as the sound starts.
               if ((fed ? s.settled : s.peak) >= kSilent)
               {
                  loud.insert(i);
                  continue;
               }
               if (f.blamed.count(i) != 0 || (!fed && !in.empty() && gn->node->AudioInputSlot(0) != nullptr))
                  continue;
               auto rec = std::find_if(data.nodes.begin(), data.nodes.end(), [&](const Patch::NodeRecord& r) { return r.index == i; });
               if (rec == data.nodes.end())
                  continue;
               const Params now = rec->params;
               const Params reset = Culprits(gn->typeName, now, [&](const Params& a) { rec->params = a; }, [&] { return Hear(data, i, 0.5).settled >= kSilent; });
               if (!reset.empty())
                  f.AddProved(*gn, reset, now, true, fed);
               else if (gn->node->NoteInputSlot(0) != nullptr)
                  f.Add(*gn, "no_notes", "it plays only when it is given notes, and none reach it");
               else if (fed)
                  f.Add(*gn, "turns_silent", "sound goes in and none comes out");
               else
                  f.Add(*gn, "silent", "it makes no sound");
            }
         }
         else
         {
            std::set<int> alive;
            for (int i : order)
            {
               GraphNode* gn = FindNodeByIndex(i);
               if (gn == nullptr || gn->node->bypassed || gn->node->GetOutputTexture() == 0)
                  continue;
               const Picture pic = See(gn->node.get());
               if (!pic.ok)
                  continue;
               path.push_back({ { "id", NameOf(*gn) }, { "brightest", Round(pic.hi) }, { "opacity", Round(pic.mean[3]) } });
               if (!pic.Dead())
               {
                  alive.insert(i);
                  continue;
               }
               const auto in = InputsOf(i);
               const bool fed = std::any_of(in.begin(), in.end(), [&](int k) { return alive.count(k) != 0; });
               if (f.blamed.count(i) != 0 || (!fed && !in.empty()))
                  continue;
               INode* n = gn->node.get();
               Params now;
               Patch::SaveParams(n, now);
               const Params reset = Culprits(gn->typeName, now, [&](const Params& a) { Patch::LoadParams(n, a); CookNow(); }, [&] { return !See(n).Dead(); });
               if (!reset.empty())
                  f.AddProved(*gn, reset, now, false, fed);
               else
                  f.Add(*gn, pic.mean[3] < 0.002 ? "transparent" : "turns_black", fed ? "a picture goes in and nothing comes out" : "it makes an empty picture");
            }
         }
         for (int i : order)
            if (GraphNode* gn = FindNodeByIndex(i); gn != nullptr && gn->node->bypassed)
               f.Add(*gn, "bypassed", "it is switched off, so its input passes through unchanged",
                     json::array({ { { "method", "set_bypass" }, { "params", { { "index", gn->index }, { "bypassed", false } } } } }));
         out = { { "node", NameOf(*FindNodeByIndex(index)) }, { "checked", order.size() }, { "path", path }, { "causes", f.causes } };
         if (f.causes.empty())
            out["note"] = sound ? "nothing wrong found: it makes sound" : "nothing wrong found on the way to it";
         return true;
      }

      double PitchOf(const std::vector<float>& x, double& sure)
      {
         // YIN: the shortest lag at which the wave best repeats itself.
         const int window = 4096, longest = 1600;
         sure = 0;
         if ((int)x.size() < window + longest + 1)
            return 0;
         const float* s = x.data() + (x.size() - window - longest);
         std::vector<double> d((size_t)longest + 1, 1.0);
         double sum = 0;
         for (int lag = 1; lag <= longest; lag++)
         {
            double e = 0;
            for (int i = 0; i < window; i++)
            {
               const double k = (double)s[i] - s[i + lag];
               e += k * k;
            }
            sum += e;
            d[(size_t)lag] = sum > 0 ? e * lag / sum : 1.0;
         }
         int best = 0;
         for (int lag = 12; lag < longest && best == 0; lag++)
            if (d[(size_t)lag] < 0.15)
            {
               while (lag + 1 < longest && d[(size_t)lag + 1] < d[(size_t)lag])
                  lag++;
               best = lag;
            }
         if (best == 0)
            return 0;
         const double a = d[(size_t)best - 1], b = d[(size_t)best], c = d[(size_t)best + 1], den = a - 2 * b + c;
         sure = 1.0 - b;
         return kRate / (best + (den != 0 ? 0.5 * (a - c) / den : 0.0));
      }

      bool MeasureAudio(const json& p, json& out, std::string& error)
      {
         int index = ResolveNode(p.value("node", json("selected")), error);
         GraphNode* gn = index < 0 ? nullptr : FindNodeByIndex(index);
         if (gn == nullptr)
            return false;
         if (dynamic_cast<IAudioSource*>(gn->node.get()) == nullptr)
         {
            const auto in = InputsOf(index);
            gn = in.empty() ? nullptr : FindNodeByIndex(in.front());
            if (gn == nullptr || dynamic_cast<IAudioSource*>(gn->node.get()) == nullptr)
            {
               error = "that node carries no sound";
               return false;
            }
            index = gn->index;
         }
         const Patch::Data data = BuildPatchData();
         const Sound s = Hear(data, index, p.value("seconds", 1.0), Driven(data, index, p.value("seconds", 1.0)));
         if (!s.ok)
         {
            error = "could not play " + NodeTitle(*gn);
            return false;
         }
         double sure = 0, dc = 0, side = 0, mid = 0;
         std::vector<float> mono(s.l.size());
         for (size_t i = 0; i < s.l.size(); i++)
         {
            mono[i] = 0.5f * (s.l[i] + s.r[i]);
            const double k = 0.5 * ((double)s.l[i] - s.r[i]);
            dc += mono[i], mid += (double)mono[i] * mono[i], side += k * k;
         }
         const double hz = s.peak >= kSilent ? PitchOf(mono, sure) : 0.0;
         out = { { "node", NameOf(*gn) }, { "peak_db", Db(s.peak) }, { "rms_db", Db(s.rms) }, { "silent", s.peak < kSilent }, { "clips", s.peak > 1.0 },
                 { "offset", Round(dc / std::max<size_t>(1, mono.size())) }, { "width", Round(side / std::max(1e-12, side + mid)) } };
         out["pitch_hz"] = hz > 0 ? json(Round(hz)) : json();
         if (hz > 0)
            out["pitch_note"] = Round(69.0 + 12.0 * std::log2(hz / 440.0)), out["pitch_sure"] = Round(sure);
         // Energy in third-octave steps, from the last 8192 samples.
         const size_t n = std::min<size_t>(8192, mono.size());
         const float* tail = mono.data() + (mono.size() - n);
         double low = 0, middle = 0, high = 0, weighted = 0, total = 0;
         for (double f = 31.25; f < 16000.0; f *= 1.05946)
         {
            double re = 0, im = 0;
            for (size_t i = 0; i < n; i++)
            {
               const double w = 0.5 - 0.5 * std::cos(6.283185307 * i / n), a = 6.283185307 * f * i / kRate;
               re += tail[i] * w * std::cos(a), im -= tail[i] * w * std::sin(a);
            }
            const double e = re * re + im * im;
            (f < 250 ? low : f < 4000 ? middle : high) += e;
            weighted += e * std::log2(f), total += e;
         }
         if (total > 0)
         {
            out["balance"] = { { "low", Round(low / total) }, { "middle", Round(middle / total) }, { "high", Round(high / total) } };
            out["brightness_hz"] = Round(std::exp2(weighted / total));
         }
         json level = json::array();
         const size_t step = std::max<size_t>(1, mono.size() / 20);
         for (size_t i = 0; i + step <= mono.size(); i += step)
         {
            double e = 0;
            for (size_t k = i; k < i + step; k++)
               e += (double)mono[k] * mono[k];
            level.push_back(Db(std::sqrt(e / step)));
         }
         out["level_over_time_db"] = level;
         return true;
      }

      bool MeasurePicture(const json& p, json& out, std::string& error)
      {
         const int index = ResolveNode(p.value("node", json("selected")), error);
         GraphNode* gn = index < 0 ? nullptr : FindNodeByIndex(index);
         if (gn == nullptr)
            return false;
         CookNow();
         const Picture pic = See(gn->node.get());
         if (!pic.ok)
         {
            error = NodeTitle(*gn) + " makes no picture";
            return false;
         }
         const auto luma = [&](int x, int y)
         {
            const unsigned char* q = &pic.px[((size_t)y * pic.w + x) * 4];
            return (0.2126 * q[0] + 0.7152 * q[1] + 0.0722 * q[2]) / 255.0;
         };
         double mean = 0, sq = 0, edge = 0, black = 0, white = 0;
         int x0 = pic.w, y0 = pic.h, x1 = -1, y1 = -1;
         for (int y = 0; y < pic.h; y++)
            for (int x = 0; x < pic.w; x++)
            {
               const double v = luma(x, y);
               mean += v, sq += v * v, black += v < 0.01, white += v > 0.99;
               if (x > 0 && y > 0)
                  edge += std::fabs(v - luma(x - 1, y)) + std::fabs(v - luma(x, y - 1));
               if (pic.px[((size_t)y * pic.w + x) * 4 + 3] > 8 && v > 0.012)
                  x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
            }
         const double n = (double)pic.w * pic.h;
         mean /= n;
         out = { { "node", NameOf(*gn) }, { "size", { pic.w, pic.h } }, { "color", { Round(pic.mean[0]), Round(pic.mean[1]), Round(pic.mean[2]) } },
                 { "opacity", Round(pic.mean[3]) }, { "brightness", Round(mean) }, { "darkest", Round(pic.lo) }, { "brightest", Round(pic.hi) },
                 { "contrast", Round(std::sqrt(std::max(0.0, sq / n - mean * mean))) }, { "detail", Round(edge / n) },
                 { "black", Round(black / n) }, { "white", Round(white / n) }, { "empty", pic.Dead() } };
         if (x1 >= 0)
            out["content"] = { { "left", Round((double)x0 / pic.w) }, { "top", Round((double)y0 / pic.h) }, { "right", Round((x1 + 1.0) / pic.w) }, { "bottom", Round((y1 + 1.0) / pic.h) } };
         if (const int g = p.value("grid", 0); g > 0)
         {
            json rows = json::array();
            for (int r = 0; r < g; r++)
            {
               json row = json::array();
               for (int c = 0; c < g; c++)
               {
                  double sum[3] = {}, count = 0;
                  for (int y = r * pic.h / g; y < (r + 1) * pic.h / g; y++)
                     for (int x = c * pic.w / g; x < (c + 1) * pic.w / g; x++, count++)
                        for (int k = 0; k < 3; k++)
                           sum[k] += pic.px[((size_t)y * pic.w + x) * 4 + k];
                  char hex[8];
                  const auto b = [&](int k) { return (int)std::lround(sum[k] / std::max(1.0, count)); };
                  std::snprintf(hex, sizeof hex, "#%02x%02x%02x", b(0), b(1), b(2));
                  row.push_back(hex);
               }
               rows.push_back(row);
            }
            out["grid"] = rows;
         }
         return true;
      }

      AudioOutputNode* sTake = nullptr;   // the Audio Output being recorded by take.start
      bool sTakePlayed = false;

      AudioOutputNode* TakeNode()   // null when it was deleted in the meantime
      {
         for (GraphNode& gn : gNodes)
            if (sTake != nullptr && gn.node.get() == static_cast<INode*>(sTake))
               return sTake;
         return sTake = nullptr;
      }

      // The Record button of an Audio Output, from a chosen second on. It records what goes to the sound device while the
      // piece plays in real time, which an export does not have to equal.
      bool TakeStart(const json& p, json& out, std::string& error)
      {
         const int index = ResolveNode(p["node"], error);
         GraphNode* gn = index < 0 ? nullptr : FindNodeByIndex(index);
         auto* to = gn == nullptr ? nullptr : dynamic_cast<AudioOutputNode*>(gn->node.get());
         if (to == nullptr)
            return error = error.empty() ? "not an Audio Output" : error, false;
         if (TakeNode() != nullptr || to->IsRecording())
            return error = "a take is being recorded already", false;
         const std::string path = p.value("path", std::string());
         if (std::filesystem::exists(std::filesystem::u8path(path)))
            return error = "that file exists already", false;
         if (!(AudioEngine::Instance().SampleRate() > 0.0) && !StartAudioEngine(gAudioStartError))
            return error = "the sound device does not start: " + gAudioStartError, false;
         Transport& t = Transport::Instance();
         sTakePlayed = t.IsPlaying();
         t.SetPlaying(false);
         if (!to->StartRecording(path, 0.0, 24))
            return error = "the file could not be written", false;
         to->SetTakeWindow(0, (int64_t)std::llround(p.value("seconds", 4.0) * AudioEngine::Instance().SampleRate()));
         PlayStartingOver(p.value("from", 0.0));   // nothing reaches the file before the piece plays
         sTake = to;
         gTakeFps = p.value("fps", 0);
         out = { { "path", path }, { "rate", AudioEngine::Instance().SampleRate() }, { "block", Platform::AudioDeviceBufferFrames(gAudioOutputDeviceId) } };
         return true;
      }

      bool TakeState(const json&, json& out, std::string& error)
      {
         AudioOutputNode* to = TakeNode();
         if (to == nullptr)
            return error = "no take is being recorded", false;
         out = { { "seconds", Round(to->ElapsedSeconds()) }, { "done", to->TakeComplete() }, { "lost_samples", to->DroppedSampleCount() } };
         if (!to->TakeComplete())
            return true;
         to->StopRecording();
         Transport::Instance().SetPlaying(sTakePlayed);
         out["peak_db"] = Db(to->TakePeak());
         sTake = nullptr;
         gTakeFps = 0;
         return true;
      }

      bool LibrarySearch(const json& p, json& out, std::string& error)
      {
         const bool media = p.value("kind", std::string("sample")) == "media";
         SampleScanner& scanner = media ? gMediaScanner : gSampleScanner;
         if (scanner.Index().empty() && !scanner.IsScanning())
            scanner.LoadFromDisk();
         const auto found = FilterAndSortSampleEntries(scanner.Index(), Lower(p.value("text", std::string())), BrowserFilterState(), media);
         json items = json::array();
         const size_t count = (size_t)p.value("count", 20);
         for (size_t i = 0; i < found.size() && items.size() < count; i++)
            items.push_back({ { "name", found[i]->fileName }, { "path", found[i]->path } });
         out = { { "items", items }, { "of", found.size() } };
         if (scanner.Index().empty())
            out["note"] = "no folder has been added yet: library add <folder>";
         return true;
      }
   }

   int gTakeFps = 0;

   std::vector<int> ChainTo(int index)
   {
      ReadWiring();
      std::set<int> seen;
      std::vector<int> order;
      Upstream(index, seen, order);
      return order;
   }

   bool HearNode(int index, double seconds, std::vector<float>& l, std::vector<float>& r)
   {
      const Patch::Data data = BuildPatchData();
      Sound s = Hear(data, index, seconds, Driven(data, index, seconds));
      l.swap(s.l), r.swap(s.r);
      return s.ok;
   }

   void DeclareWhy()
   {
      const auto add = [](const char* name, const char* area, const char* about, const char* args, const char* returns, const char* example, Cost cost, Run run)
      { Declare({ name, area, about, args, returns, example, false, cost, std::move(run), {} }); };
      add("why", "analysis", "Why a node is black, empty or silent: the node at fault, proved by putting its controls back, and the calls that fix it",
          "node:node! {where you noticed it: the output, or any node}", "causes, first one first: id, code, why, fix", R"j({"node":"out"})j", Cost::Cook, Why);
      add("measure.audio", "analysis", "Listen to any node without playing it: level, pitch, tone balance, width, level over time",
          "node:node! seconds:number[0.2,30]=1", "peak_db, rms_db, pitch_hz, balance, brightness_hz", R"j({"node":"o","seconds":1})j", Cost::Cook, MeasureAudio);
      add("take.start", "audio", "Play from a chosen second and record what goes to the sound device, as the Record button of an Audio Output does",
          "node:node! path:text! {.wav, a new file} seconds:number[0.1,600]=4 from:number=0 fps:int[0,120]=0 {draw no more frames a second than this meanwhile}", "path, rate, block; then ask take.state until done",
          R"j({"node":"out","path":"take.wav","seconds":4})j", Cost::Instant, TakeStart);
      add("take.state", "audio", "How far the take is; the call that finds it done closes the file", "", "seconds, done, lost_samples, peak_db", "{}", Cost::Instant, TakeState);
      add("measure.picture", "analysis", "Look at any node as numbers: colour, brightness, contrast, where the content sits, or a small grid of colours",
          "node:node! grid:int[0,32]=0 {also give the picture as this many squares a side}", "color, brightness, contrast, content, grid",
          R"j({"node":"out","grid":8})j", Cost::Cook, MeasurePicture);
      add("library.search", "files", "Find a sample or a media file by name in the folders added to the library",
          "text:text! kind:sample|media=sample count:int[1,500]=20", "items: name, path", R"j({"text":"kick","kind":"sample"})j", Cost::Instant, LibrarySearch);
   }
}
