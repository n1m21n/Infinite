// Proof of done: two versions of a patch and what was asked for go in, a receipt comes out. The engine loads both,
// measures picture, sound and shape the same way in each, and says whether the goal turned from failing to passing,
// whether anything outside the asked-for area changed, and whether an output broke. The receipt holds both versions,
// so whoever doubts it runs proof.check and gets the numbers again instead of believing them.
// Study and numbers: docs/research/proof-of-done/.
#include "app/graph/ApiProof.h"
#include "app/graph/ApiRegistry.h"

#include <thread>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <tuple>
#include <utility>

#include "app/AppShared.h"
#include "audio/AudioEngine.h"
#include "core/Extensions.h"
#include "core/RemoteControl.h"
#include "nodes/AudioEffectNode.h"
#include "nodes/PartialsNode.h"
#include "nodes/SlicerNode.h"
#include "nodes/MolderNode.h"
#include "nodes/GrainMolderNode.h"
#include "nodes/BakeNode.h"
#include "nodes/RemoveBgNode.h"
#include "nodes/VideoSourceNode.h"
#include "nodes/Geometry3DNodes.h"

#ifndef INFINITE_VERSION_STRING
#define INFINITE_VERSION_STRING "0.0.0"
#endif

namespace app::api
{
   namespace
   {
      constexpr double kFps = 60.0, kRate = 48000.0;
      // The moments a picture or a shape is looked at, as parts of the measured time. Uneven, or whatever moves on the beat
      // is always caught at the same point of its cycle and seems to stand still.
      constexpr double kMoments[] = { 0.0, 0.18, 0.35, 0.64, 0.95 };
      constexpr int kLooks = (int)std::size(kMoments);
      constexpr int kThumb = 160;                    // longest side two pictures are compared at
      constexpr int kCols = 6, kRows = 4;            // the colours a receipt keeps of a picture
      constexpr int kParts = 8;                      // the levels a receipt keeps of a sound
      constexpr size_t kPoints = 1500;               // points of a shape compared
      // What counts as different, 0 to 1 in each kind. An unsteady node has to beat its own noise as well.
      constexpr double kPictureStep = 3.0 / 255.0;   // the most changed spot of the small picture
      constexpr double kSoundStep = 1e-3;            // -60 dB: the difference against the louder of the two
      constexpr double kShapeStep = 1e-4;            // of the shape's own size
      constexpr double kNoise = 3.0;
      constexpr double kBlack = 0.01, kFlat = 0.004, kPlain = 0.02, kSilentDb = -70.0, kAliveDb = -55.0;
      // How far a re-run on another machine may be from the receipt.
      constexpr double kColourSlack = 3.0 / 255.0, kDbSlack = 0.5, kSizeSlack = 1e-3;

      constexpr double kValueStep = 1e-4;            // of a control's range
      const char* kKinds[] = { "picture", "sound", "shape", "value" };
      constexpr int kAskable = 3;                    // the kinds a request can name; "value" is what a node sends to controls
      enum Kind { Picture, Sound, Shape, Value };

      // Parts of a piece that belong to no node. A request about one names it like this among its targets.
      const char* kWhole[] = { "/transport", "/globals", "/timeline", "/session" };

      void HoldStill(bool on);
      double Round(double v) { return std::isfinite(v) ? std::round(v * 1e5) / 1e5 : v; }
      std::string Mark(uint64_t h)
      {
         char b[20];
         snprintf(b, sizeof b, "%016llx", (unsigned long long)h);
         return b;
      }
      uint64_t Fnv(const void* data, size_t n, uint64_t h = 1469598103934665603ull)
      {
         const auto* p = (const unsigned char*)data;
         for (size_t i = 0; i < n; i++)
            h = (h ^ p[i]) * 1099511628211ull;
         return h;
      }
      double Db(double v) { return v > 1e-6 ? 20.0 * std::log10(v) : -120.0; }

      struct Look       // one moment of a picture
      {
         std::vector<unsigned char> thumb;
         int w = 0, h = 0;
         uint64_t mark = 0;
         double mean = 0, spread = 0;
         std::string colours;
      };
      struct Form       // one moment of a shape
      {
         std::vector<float> at;
         size_t points = 0;
         uint64_t mark = 0;
         double lo[3] = { 1e30, 1e30, 1e30 }, hi[3] = { -1e30, -1e30, -1e30 };
      };
      struct Seen       // everything measured of one node in one kind
      {
         std::vector<Look> looks;
         std::vector<Form> forms;
         std::vector<float> l, r;
         std::vector<std::vector<float>> values;     // per driven control, one a step
         double peak = 0, rms = 0;
         bool bad = false;
      };
      using Key = std::pair<std::string, int>;       // node, kind
      using Reading = std::map<Key, Seen>;

      struct Wires
      {
         std::map<std::string, std::set<std::string>> to;   // node -> nodes that take from it, by any wire or modulation
         std::set<std::string> all, consumed;
      };
      Wires ReadWires(const Patch::Data& d)
      {
         Wires w;
         std::map<int, std::string> name;
         for (const Patch::NodeRecord& n : d.nodes)
            w.all.insert(name[n.index] = NodeKey(d, n.index));
         for (const auto* list : { &d.cables, &d.geometry, &d.audio, &d.notes })
            for (const Patch::CableRecord& c : *list)
               w.to[name[c.srcIndex]].insert(name[c.dstIndex]), w.consumed.insert(name[c.srcIndex]);
         for (const Patch::ModRecord& m : d.modulation)
            w.to[name[m.srcIndex]].insert(name[m.dstIndex]);
         return w;
      }
      std::set<std::string> Downstream(const Wires& w, const std::vector<std::string>& from)
      {
         std::set<std::string> seen;
         std::vector<std::string> todo = from;
         while (!todo.empty())
         {
            const std::string n = todo.back();
            todo.pop_back();
            if (!seen.insert(n).second)
               continue;
            if (auto it = w.to.find(n); it != w.to.end())
               todo.insert(todo.end(), it->second.begin(), it->second.end());
         }
         return seen;
      }

      Look LookAt(INode* n)
      {
         Look k;
         int w = 0, h = 0;
         std::vector<unsigned char> px;
         if (!ReadNodeImageRgba8(n, 0, false, w, h, px) || w <= 0 || h <= 0)
            return k;
         k.mark = Fnv(px.data(), px.size());
         const double fit = std::min(1.0, (double)kThumb / std::max(w, h));
         k.w = std::max(1, (int)std::lround(w * fit)), k.h = std::max(1, (int)std::lround(h * fit));
         // Transparent counts as black, the way an output shows it.
         for (size_t i = 0; i + 3 < px.size(); i += 4)
            for (int c = 0; c < 3; c++)
               px[i + c] = (unsigned char)(px[i + c] * px[i + 3] / 255);
         k.thumb = ShrinkPicture(px, w, h, k.w, k.h);
         std::vector<double> cell((size_t)kCols * kRows * 3, 0.0), many((size_t)kCols * kRows, 0.0);
         double sum = 0, square = 0;
         for (int y = 0; y < k.h; y++)
            for (int x = 0; x < k.w; x++)
            {
               const unsigned char* q = &k.thumb[((size_t)y * k.w + x) * 4];
               const double v = (0.2126 * q[0] + 0.7152 * q[1] + 0.0722 * q[2]) / 255.0;
               sum += v, square += v * v;
               const size_t c = (size_t)(y * kRows / k.h) * kCols + x * kCols / k.w;
               for (int i = 0; i < 3; i++)
                  cell[c * 3 + i] += q[i];
               many[c]++;
            }
         const double count = (double)k.w * k.h;
         k.mean = sum / count;
         k.spread = std::sqrt(std::max(0.0, square / count - k.mean * k.mean));
         for (size_t c = 0; c < many.size(); c++)
            for (int i = 0; i < 3; i++)
            {
               char b[4];
               snprintf(b, sizeof b, "%02x", (int)std::lround(cell[c * 3 + i] / std::max(1.0, many[c])) & 255);
               k.colours += b;
            }
         return k;
      }

      void Points(IGeometrySource* g, std::vector<float>& all, int depth = 0)
      {
         if (g == nullptr || depth > 32)
            return;
         if (g->GroupChildCount() > 0)
         {
            for (int i = 0; i < g->GroupChildCount(); i++)
               Points(g->GroupChild(i), all, depth + 1);
            return;
         }
         if (const auto* cloud = g->GetPointCloud())
         {
            for (const Particle& p : *cloud)
               all.insert(all.end(), { p.px, p.py, p.pz });
            return;
         }
         const Mat4 m = g->GetModelMatrix();
         for (const Vertex& v : g->GetMesh().vertices)
            for (int c = 0; c < 3; c++)
               all.push_back(m.m[c] * v.px + m.m[4 + c] * v.py + m.m[8 + c] * v.pz + m.m[12 + c]);
      }
      Form FormOf(IGeometrySource* g)
      {
         Form f;
         std::vector<float> all;
         Points(g, all);
         f.points = all.size() / 3;
         f.mark = Fnv(all.data(), all.size() * sizeof(float));
         for (size_t i = 0; i < f.points; i++)
            for (int c = 0; c < 3; c++)
               f.lo[c] = std::min(f.lo[c], (double)all[i * 3 + c]), f.hi[c] = std::max(f.hi[c], (double)all[i * 3 + c]);
         const size_t every = std::max<size_t>(1, (f.points + kPoints - 1) / kPoints);
         for (size_t i = 0; i < f.points; i += every)
            f.at.insert(f.at.end(), { all[i * 3], all[i * 3 + 1], all[i * 3 + 2] });
         return f;
      }

      // The open patch from its first moment, every wanted node in every kind it makes. Sound and picture run side by
      // side, as when the piece plays, so a control driven from the one to the other moves here too.
      // `values`: also what every modulator writes into the controls it drives, step by step.
      Reading Measure(const Patch::Data& data, const std::set<std::string>& wanted, double seconds, const std::function<void()>& atLook = {}, bool values = false)
      {
         Reading out;
         std::vector<std::pair<std::string, int>> nodes;
         std::vector<AudioEngine::OfflineTap> taps;
         std::vector<size_t> tapNode;
         const auto listen = [&](int index, int pin, size_t node)
         {
            const GraphNode* gn = FindNodeByIndex(index);
            const auto* source = gn != nullptr ? dynamic_cast<IAudioSource*>(gn->node.get()) : nullptr;
            if (source == nullptr)
               return;
            AudioEngine::OfflineTap tap;
            tap.node = AudioNodeOfAny(gn->node.get());
            tap.output = std::max(0, const_cast<IAudioSource*>(source)->AudioOutputSlotForPin(pin));
            if (tap.node != nullptr && tap.output >= tap.node->AudioOutputCount())
               tap.output = 0;
            if (tap.node != nullptr)
               taps.push_back(std::move(tap)), tapNode.push_back(node);
         };
         for (const Patch::NodeRecord& n : data.nodes)
            if (const std::string key = NodeKey(data, n.index); wanted.count(key))
            {
               nodes.push_back({ key, n.index });
               const size_t before = taps.size();
               listen(n.index, 0, nodes.size() - 1);
               // An output that is not itself a source is heard at each sound wired into it.
               if (taps.size() == before)
                  for (const Patch::CableRecord& c : data.audio)
                     if (c.dstIndex == n.index)
                        listen(c.srcIndex, c.srcOutput, nodes.size() - 1);
            }
         AudioEngine& engine = AudioEngine::Instance();
         if (engine.SampleRate() > 0.0)
            engine.Stop();   // Finish starts it again
         const double rateWas = gHeadlessAudioRate;
         gHeadlessAudioRate = kRate;
         const int steps = std::max(kLooks, (int)std::lround(seconds * kFps));
         const size_t frames = (size_t)std::lround(steps / kFps * kRate);
         std::map<int, std::map<std::pair<int, int>, std::vector<float>>> driven;   // modulator -> control -> each step
         {
            OfflineRun run;
            ForceAudioRepare();
            RebuildAudioTopology();
            engine.SetOfflineTaps(&taps);
            static float sL[kAudioMaxBlockFrames], sR[kAudioMaxBlockFrames];
            static float* sBoth[2] = { sL, sR };
            const int block = OfflineAudioBlockFrames();
            size_t played = 0;
            for (int s = 0, look = 0; s <= steps && look < kLooks; s++)
            {
               const bool seen = s == (int)(kMoments[look] * steps);
               if (s > 0)
                  run.Step(seen);   // it stands at the start already
               if (values)
                  for (const ParamRef& r : Modulation::Instance().FrameParams())
                     if (const auto link = Modulation::Instance().Links().find({ r.nodeIndex, r.paramIndex }); link != Modulation::Instance().Links().end() && r.value != nullptr)
                        driven[link->second.nodeIndex][link->first].push_back((*r.value - r.minValue) / std::max(1e-9f, r.maxValue - r.minValue));
               if (seen)
               {
                  look++;
                  for (const auto& [key, index] : nodes)
                  {
                     GraphNode* gn = FindNodeByIndex(index);
                     if (gn == nullptr || gn->node == nullptr)
                        continue;
                     if (auto* g = dynamic_cast<IGeometrySource*>(gn->node.get()))
                        out[{ key, Shape }].forms.push_back(FormOf(g));
                     else if (Look k = LookAt(gn->node.get()); k.w > 0)
                        out[{ key, Picture }].looks.push_back(std::move(k));
                  }
                  if (atLook)
                     atLook();
               }
               for (const size_t until = std::min(frames, (size_t)std::lround((s + 1) / kFps * kRate)); played < until;)
               {
                  AudioBuffer buffer;
                  buffer.channels = sBoth, buffer.numChannels = 2;
                  buffer.numFrames = (int)std::min((size_t)block, until - played);
                  engine.ProcessOffline(buffer);
                  played += (size_t)buffer.numFrames;
               }
            }
            engine.SetOfflineTaps(nullptr);
         }
         gHeadlessAudioRate = rateWas;
         for (const auto& [index, controls] : driven)
            if (const std::string key = NodeKey(data, index); wanted.count(key))
               for (const auto& [_, v] : controls)
                  out[{ key, Value }].values.push_back(v);
         for (size_t t = 0; t < taps.size(); t++)
         {
            Seen& s = out[{ nodes[tapNode[t]].first, Sound }];
            s.l.resize(frames), s.r.resize(frames);
            for (size_t i = 0; i < std::min(frames, taps[t].left.size()); i++)
               s.l[i] += taps[t].left[i], s.r[i] += taps[t].right[i];
         }
         for (const auto& [key, _] : nodes)
         {
            if (const auto it = out.find({ key, Sound }); it != out.end())
            {
               Seen& s = it->second;
               double sum = 0;
               for (size_t i = 0; i < s.l.size(); i++)
               {
                  s.bad |= !std::isfinite(s.l[i]) || !std::isfinite(s.r[i]);
                  s.peak = std::max({ s.peak, (double)std::fabs(s.l[i]), (double)std::fabs(s.r[i]) });
                  sum += 0.5 * ((double)s.l[i] * s.l[i] + (double)s.r[i] * s.r[i]);
               }
               s.rms = std::sqrt(sum / std::max<size_t>(1, s.l.size()));
            }
         }
         return out;
      }

      // How far apart two readings of one node are, 0 the same. `at` is the moment it is largest, in seconds.
      double Apart(const Seen& a, const Seen& b, int kind, double seconds, double& at)
      {
         double most = 0;
         at = 0;
         const auto worst = [&](double v, double when) { if (v > most) most = v, at = when; };
         if (kind == Picture)
         {
            if (a.looks.size() != b.looks.size())
               return 1.0;
            for (size_t i = 0; i < a.looks.size(); i++)
            {
               const Look &x = a.looks[i], &y = b.looks[i];
               const double when = seconds * kMoments[std::min<size_t>(i, kLooks - 1)];
               if (x.mark == y.mark && x.w == y.w && x.h == y.h)
                  continue;
               if (x.w != y.w || x.h != y.h)
               {
                  worst(1.0, when);
                  continue;
               }
               int far = 0;
               for (size_t k = 0; k < x.thumb.size(); k++)
                  if (k % 4 != 3)
                     far = std::max(far, std::abs((int)x.thumb[k] - (int)y.thumb[k]));
               worst(far / 255.0, when);
            }
         }
         else if (kind == Value)
         {
            if (a.values.size() != b.values.size())
               return 1.0;
            for (size_t c = 0; c < a.values.size(); c++)
               for (size_t i = 0; i < std::min(a.values[c].size(), b.values[c].size()); i++)
                  worst(std::fabs((double)a.values[c][i] - b.values[c][i]), i / kFps);
         }
         else if (kind == Sound)
         {
            const size_t n = std::max(a.l.size(), b.l.size()), part = std::max<size_t>(1, n / kParts);
            const auto get = [](const std::vector<float>& v, size_t i) { return i < v.size() ? (double)v[i] : 0.0; };
            for (size_t p = 0; p < n; p += part)
            {
               double diff = 0, x = 0, y = 0;
               for (size_t i = p; i < std::min(n, p + part); i++)
               {
                  const double al = get(a.l, i), ar = get(a.r, i), bl = get(b.l, i), br = get(b.r, i);
                  diff += (al - bl) * (al - bl) + (ar - br) * (ar - br);
                  x += al * al + ar * ar, y += bl * bl + br * br;
               }
               const double floor = 2.0 * part * 1e-6;   // -60 dBFS: a change quieter than that is not heard
               worst(std::isfinite(diff) ? std::min(1.0, std::sqrt(diff / std::max({ x, y, floor }))) : 1.0, p / kRate);
            }
         }
         else
         {
            if (a.forms.size() != b.forms.size())
               return 1.0;
            for (size_t i = 0; i < a.forms.size(); i++)
            {
               const Form &x = a.forms[i], &y = b.forms[i];
               const double when = seconds * kMoments[std::min<size_t>(i, kLooks - 1)];
               if (x.mark == y.mark)
                  continue;
               if (x.points != y.points)
               {
                  worst(1.0, when);
                  continue;
               }
               double size = 1e-9, far = 0;
               for (int c = 0; c < 3; c++)
                  size = std::max({ size, x.hi[c] - x.lo[c], y.hi[c] - y.lo[c] });
               for (size_t k = 0; k < x.at.size(); k++)
                  far = std::max(far, std::isfinite(y.at[k]) ? std::fabs((double)x.at[k] - y.at[k]) : size);
               worst(std::min(1.0, far / size), when);
            }
         }
         return most;
      }
      double StepOf(int kind) { return kind == Picture ? kPictureStep : kind == Sound ? kSoundStep : kind == Shape ? kShapeStep : kValueStep; }

      // Of nodes that differ, those with no differing node before them: where it starts.
      void MarkFirst(json& rows, const Wires& wires)
      {
         std::set<std::string> differs;
         for (const json& r : rows)
            differs.insert(r["node"].get<std::string>());
         for (json& r : rows)
         {
            const std::string n = r["node"];
            if (std::none_of(wires.to.begin(), wires.to.end(), [&](const auto& w) { return w.first != n && differs.count(w.first) && w.second.count(n); }))
               r["first"] = true;
         }
      }

      bool Moves(const Seen& s)
      {
         for (size_t i = 1; i < s.looks.size(); i++)
            if (s.looks[i].mark != s.looks[0].mark)
               return true;
         for (size_t i = 1; i < s.forms.size(); i++)
            if (s.forms[i].mark != s.forms[0].mark)
               return true;
         return false;
      }
      double Brightest(const Seen& s) { double v = 0; for (const Look& k : s.looks) v = std::max(v, k.mean + 2 * k.spread); return v; }
      double Busiest(const Seen& s) { double v = 0; for (const Look& k : s.looks) v = std::max(v, k.spread); return v; }

      // What is wrong with an output now that was not wrong before.
      std::vector<std::string> Broke(const Seen& was, const Seen& now, int kind)
      {
         std::vector<std::string> out;
         if (kind == Picture)
         {
            if (Brightest(was) > 2 * kBlack && Brightest(now) < kBlack)
               out.push_back("black");
            else if (Busiest(was) > kPlain && Busiest(now) < kFlat)
               out.push_back("flat");
         }
         else if (kind == Sound)
         {
            if (now.bad && !was.bad)
               out.push_back("not_a_number");
            if (Db(was.rms) > kAliveDb && Db(now.rms) < kSilentDb)
               out.push_back("silent");
            if (was.peak < 1.0 && now.peak >= 1.0)
               out.push_back("clipping");
         }
         else if (!was.forms.empty() && was.forms.back().points > 0 && (now.forms.empty() || now.forms.back().points == 0))
            out.push_back("empty");
         if (kind != Sound && Moves(was) && !Moves(now))
            out.push_back("frozen");
         return out;
      }

      json Numbers(const Reading& all)
      {
         json out = json::object();
         for (const auto& [key, s] : all)
         {
            json j = json::object();
            if (key.second == Value)
               j["controls"] = s.values.size();
            else if (key.second == Picture)
               for (const Look& k : s.looks)
                  j["looks"].push_back({ { "mark", Mark(k.mark) }, { "mean", Round(k.mean) }, { "spread", Round(k.spread) }, { "colours", k.colours } });
            else if (key.second == Shape)
               for (const Form& f : s.forms)
                  j["looks"].push_back({ { "mark", Mark(f.mark) }, { "points", f.points },
                                         { "box", f.points ? json::array({ Round(f.lo[0]), Round(f.lo[1]), Round(f.lo[2]), Round(f.hi[0]), Round(f.hi[1]), Round(f.hi[2]) }) : json::array() } });
            else
            {
               const size_t part = std::max<size_t>(1, s.l.size() / kParts);
               json levels = json::array();
               for (size_t p = 0; p + part <= s.l.size() && levels.size() < kParts; p += part)
               {
                  double sum = 0;
                  for (size_t i = p; i < p + part; i++)
                     sum += 0.5 * ((double)s.l[i] * s.l[i] + (double)s.r[i] * s.r[i]);
                  levels.push_back(std::round(Db(std::sqrt(sum / part)) * 100) / 100);
               }
               j = { { "mark", Mark(Fnv(s.r.data(), s.r.size() * 4, Fnv(s.l.data(), s.l.size() * 4))) }, { "levels_db", levels },
                     { "peak_db", std::round(Db(s.peak) * 100) / 100 } };
            }
            out[key.first][kKinds[key.second]] = std::move(j);
         }
         return out;
      }

      bool Open(const std::string& text, std::string& error)
      {
         json r;
         SpawnSeed::ResetAll();   // a node saved without its seed gets the same one every time
         const bool ok = HandleRpcCommand("load_patch_text", { { "text", text } }, r, error);
         HoldStill(ok);
         return ok;
      }

      // A node of the contract: its id, or its number in the before patch, or its title or type.
      std::string TargetKey(const Patch::Data& data, const json& t, std::string& error)
      {
         const int index = ResolveNode(t, error);
         return index < 0 ? std::string() : NodeKey(data, index);
      }

      std::set<std::string> KindsOf(const json& contract)
      {
         std::set<std::string> kinds;
         if (contract.contains("kinds"))
         {
            for (const json& k : contract["kinds"])
               if (k.is_string())
                  kinds.insert(k.get<std::string>());
            return kinds;
         }
         for (const json& g : contract.value("goal", json::array()))
         {
            const std::string m = g.is_object() ? g.value("method", std::string()) : std::string();
            if (m == "measure.audio" || m == "why.sound" || m == "audio_hash")
               kinds.insert("sound");
            else if (m == "measure.motion" || m == "measure.standing" || m.rfind("mesh.", 0) == 0)
               kinds.insert({ "shape", "picture" });
            else if (m == "measure.timing")
               kinds.insert({ "sound", "picture" });
            else
               kinds.insert("picture");
         }
         return kinds;
      }

      std::string GraphicsName()
      {
         const auto* s = (const char*)glGetString(GL_RENDERER);
         return s != nullptr ? s : "none";
      }

      // The whole judgement. It depends on its arguments and this build only. A control exists for modulation only once
      // its node has been drawn, so every patch opened here gets a frame before it is measured: Step runs once a frame.
      struct Case
      {
         std::string before, after;
         json contract;
         int stage = 0, frames = 0;   // frames since the last patch was opened
         std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
         double seconds = 2.0;
         std::vector<json> asked, kept;
         std::set<std::string> kinds, allowed, watched, finals, look, blind;   // blind: gives notes or numbers, or feeds one that does
         std::vector<std::string> targets;
         Wires wires;
         Reading a, a2;
         json goalBefore, goalBefore2, keptBefore, treeBefore;   // rows of the checks, in order
         bool every = false;   // measure all nodes, not only what comes out
         bool again = false;   // the before side comes from the last proof.make
      };
      // The before side of the last proof.make. An agent that tries again starts from the same patch and the same request,
      // and that patch has been measured. proof.check never takes it: a stranger measures everything.
      std::unique_ptr<const Case> sLast;
      enum class Turn { Again, Done, Failed };

      // A goal that says "more" or "less" is about the piece before the edit, not about a number somebody read off it.
      bool Relative(const json& goal)
      {
         const std::string is = goal.is_object() ? goal.value("is", std::string()) : std::string();
         return is == "more" || is == "less";
      }

      std::vector<double> Found(const json& row)
      {
         std::vector<double> out;
         for (const json& v : row.contains("found_at_each_look") ? row["found_at_each_look"] : json::array({ row.value("found", json()) }))
            if (v.is_number())
               out.push_back(v);
         return out;
      }

      // How far a number moved up between two readings of the same moments, and how many of the moments moved up more than down.
      struct Move
      {
         double by = 0;
         int balance = 0;
         bool read = false;
      };
      Move Moved(const json& from, const json& to)
      {
         const std::vector<double> a = Found(from), b = Found(to);
         Move m;
         m.read = !a.empty() && a.size() == b.size();
         for (size_t i = 0; m.read && i < a.size(); i++)
            m.by += (b[i] - a[i]) / a.size(), m.balance += (b[i] > a[i]) - (b[i] < a[i]);
         return m;
      }

      // The least a number has to move to count: `by`, or a small step of its own kind, and more than the piece does by itself.
      double LeastMove(const json& goal, const json& before, const json& again)
      {
         constexpr double kLeastDb = 1.0, kLeastPart = 0.02, kLeastPicture = 0.002;
         const std::vector<double> a = Found(before), a2 = Found(again);
         double size = 0, noise = 0;
         for (size_t i = 0; i < a.size(); i++)
            size += std::fabs(a[i]) / a.size(), noise += i < a2.size() ? std::fabs(a[i] - a2[i]) / a.size() : 0.0;
         const std::string path = goal.value("path", std::string());
         const double step = path.size() > 3 && path.compare(path.size() - 3, 3, "_db") == 0 ? kLeastDb
                           : std::max(kLeastPart * size, goal.value("method", std::string()) == "measure.picture" ? kLeastPicture : 0.0);
         return std::max(goal.value("by", step), kNoise * noise);
      }

      // Checks on a picture are read at the same five moments as the pictures, on the piece's own clock, and hold when they
      // hold at most of them: a moving picture read whenever the frame happens to come gives another answer every time.
      // Everything else is measured from the start by the command itself.
      struct Checks
      {
         explicit Checks(const std::vector<json>& all)
         {
            std::vector<json> still;
            for (size_t i = 0; i < all.size(); i++)
            {
               json one = all[i];
               if (Relative(one))
                  one["is"] = "empty";   // only read here: what it says is judged once both sides are known
               if (one.value("method", std::string()) == "measure.picture")
                  mMoving.push_back(std::move(one)), mAt.push_back(i);
               else
                  still.push_back(std::move(one)), mStillAt.push_back(i);
            }
            mRows.assign(all.size(), json::object());
            if (!still.empty())
            {
               const json got = CheckAll(still);
               for (size_t i = 0; i < mStillAt.size(); i++)
                  mRows[mStillAt[i]] = got["checks"][i];
            }
            mHeld.assign(mMoving.size(), 0);
         }
         void Look()
         {
            if (mMoving.empty())
               return;
            const json got = CheckAll(mMoving);
            for (size_t i = 0; i < mMoving.size(); i++)
            {
               const json& row = got["checks"][i];
               mHeld[i] += row.value("pass", false) ? 1 : 0;
               json found = mRows[mAt[i]].value("found_at_each_look", json::array());
               found.push_back(row.contains("found") ? row["found"] : json());
               mRows[mAt[i]] = row;
               mRows[mAt[i]].erase("found");
               mRows[mAt[i]]["found_at_each_look"] = std::move(found);
            }
         }
         json Rows()
         {
            for (size_t i = 0; i < mMoving.size(); i++)
               mRows[mAt[i]]["pass"] = mHeld[i] * 2 > kLooks, mRows[mAt[i]]["held_at"] = mHeld[i];
            return mRows;
         }

      private:
         std::vector<json> mMoving, mRows;
         std::vector<size_t> mAt, mStillAt;
         std::vector<int> mHeld;
      };

      bool sStill = false;
      // The clock stands at the start from the moment a patch is opened to the moment it is measured.
      void HoldStill(bool on)
      {
         Transport& t = Transport::Instance();
         static bool sPlaying = false;
         static double sWas = 0;
         if (on && !sStill)
            sPlaying = t.IsPlaying(), sWas = t.Seconds();
         if (on)
         {
            t.SetOfflineMode(true, kRate);
            t.Seek(0.0);
            t.SetOfflineVideoTime(0.0);
         }
         else if (sStill)
         {
            t.SetOfflineMode(false);
            t.SetPlaying(sPlaying);
            t.Seek(sWas);
         }
         sStill = on;
      }

      // Nodes still making what they play from: Shape Resonator's modes, the analysis of a sample.
      bool Preparing()
      {
         return std::any_of(gNodes.begin(), gNodes.end(), [](const GraphNode& g)
         {
            INode* n = g.node.get();
            if (auto* fx = dynamic_cast<AudioEffectNode*>(n))
               return fx->KernelPreparing();
            if (auto* pa = dynamic_cast<PartialsNode*>(n))
               return pa->IsAnalyzing();
            if (auto* sl = dynamic_cast<SlicerNode*>(n))
               return sl->IsAnalyzing();
            if (auto* mo = dynamic_cast<MolderNode*>(n))
               return mo->IsRendering();
            return false;
         });
      }

      // Every node something drives has registered its controls. The first frame may still show the patch before.
      bool Drawn(int frames)
      {
         constexpr int kLeast = 2, kMost = 60;
         if (frames < kLeast)
            return false;
         std::set<int> there;
         for (const ParamRef& r : Modulation::Instance().FrameParams())
            there.insert(r.nodeIndex);
         constexpr int kPrepareMost = 400;
         if (frames < kPrepareMost && Preparing())
         {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            return false;
         }
         return frames >= kMost || std::all_of(gNodes.begin(), gNodes.end(), [&](const GraphNode& n) { return !n.IsParamDriven() || there.count(n.index) > 0; });
      }

      Turn Step(Case& c, json& out, std::string& error)
      {
         if (c.stage > 0 && !Drawn(c.frames++))
            return Turn::Again;
         c.frames = 0;
         const std::string &before = c.before, &after = c.after;
         const json& contract = c.contract;
         json findings = json::array();
         const auto find = [&](const char* code, const std::string& node, const std::string& kind, const std::string& what, json more = json::object())
         {
            json f = { { "code", code }, { "what", what } };
            if (!node.empty())
               f["node"] = node;
            if (!kind.empty())
               f["kind"] = kind;
            f.update(more);
            findings.push_back(std::move(f));
         };
         const auto unopened = [&]
         {
            find("does_not_open", "", "", "the after patch does not open: " + error);
            error.clear();
            out = { { "verdict", "not_done" }, { "findings", findings }, { "took_ms", 0 } };
            return Turn::Done;
         };
         if (c.stage == 0 && c.again)
         {
            c.stage = 3;
            if (Open(after, error))
               return Turn::Again;
            return unopened();
         }
         if (c.stage == 0)
         {
            c.seconds = contract.value("seconds", 2.0);
            const json goal = contract.value("goal", json::array());
            c.asked.assign(goal.begin(), goal.end());
            c.kinds = KindsOf(contract);
            if (!Open(before, error))
            {
               error = "the before patch does not open: " + error;
               return Turn::Failed;
            }
            c.stage = 1;
            return Turn::Again;
         }
         if (c.stage == 1)
         {
            const Patch::Data was = BuildPatchData();
            // Before, twice: the second time tells what this patch does not repeat by itself.
            for (const json& t : contract.value("targets", json::array()))
            {
               if (t.is_string() && std::find(std::begin(kWhole), std::end(kWhole), t.get<std::string>()) != std::end(kWhole))
               {
                  c.targets.push_back(t);   // the tempo or the timeline: it may reach every node
                  continue;
               }
               const std::string key = TargetKey(was, t, error);
               if (key.empty())
               {
                  error = "target " + t.dump() + " is not in the before patch: " + error;
                  return Turn::Failed;
               }
               c.targets.push_back(key);
            }
            c.wires = ReadWires(was);
            c.allowed = Downstream(c.wires, c.targets);
            if (std::any_of(c.targets.begin(), c.targets.end(), [](const std::string& t) { return t[0] == '/'; }))
               c.allowed = c.wires.all;
            for (const std::string& n : c.wires.all)
            {
               const auto it = c.wires.to.find(n);
               const bool last = !c.wires.consumed.count(n);
               if (last)
                  c.finals.insert(n);
               // Outside the allowed area only its edge is measured: what does not reach the edge reaches nothing.
               if (!c.allowed.count(n) && (last || (it != c.wires.to.end() && std::any_of(it->second.begin(), it->second.end(), [&](const std::string& d) { return c.allowed.count(d) > 0; }))))
                  c.watched.insert(n);
            }
            c.every = contract.value("everywhere", false);
            c.look = c.every ? c.wires.all : c.finals;
            c.look.insert(c.watched.begin(), c.watched.end());
            for (const std::string& s : SavedChecks())
               if (json k = json::parse(s, nullptr, false); k.is_object())
                  c.kept.push_back(std::move(k));
            Checks goal(c.asked), kept(c.kept);
            c.a = Measure(was, c.look, c.seconds, [&] { goal.Look(), kept.Look(); }, c.every);
            c.goalBefore = goal.Rows(), c.keptBefore = kept.Rows();
            // Notes and numbers cannot be looked at or listened to, so for what only reaches the piece through them a
            // changed setting is the evidence.
            std::set<std::string> silent;
            for (const std::string& n : c.watched)
            {
               const auto rec = std::find_if(was.nodes.begin(), was.nodes.end(), [&](const Patch::NodeRecord& x) { return NodeKey(was, x.index) == n; });
               const GraphNode* gn = rec != was.nodes.end() ? FindNodeByIndex(rec->index) : nullptr;
               const auto first = c.a.lower_bound({ n, 0 });
               if (first == c.a.end() || first->first.first != n || (gn != nullptr && dynamic_cast<IModulator*>(gn->node.get()) != nullptr))
                  silent.insert(n);
            }
            for (const std::string& n : c.wires.all)
               if (const std::set<std::string> down = Downstream(c.wires, { n }); !c.allowed.count(n) &&
                   std::any_of(silent.begin(), silent.end(), [&](const std::string& x) { return down.count(x) > 0; }))
                  c.blind.insert(n);
            // Unless said, a request about a node covers every kind of output that node already reached.
            if (!contract.contains("kinds"))
               for (const auto& [k, _] : c.a)
                  if (c.finals.count(k.first) && c.allowed.count(k.first))
                     c.kinds.insert(kKinds[k.second]);
            c.treeBefore = PatchTree(was);
            c.stage = 2;
            return Open(before, error) ? Turn::Again : Turn::Failed;
         }
         if (c.stage == 2)
         {
            Checks goal(c.asked);
            c.a2 = Measure(BuildPatchData(), c.look, c.seconds, [&] { goal.Look(); }, c.every);
            c.goalBefore2 = goal.Rows();
            c.stage = 3;
            sLast = std::make_unique<const Case>(c);
            if (Open(after, error))
               return Turn::Again;
            return unopened();
         }

         const Patch::Data is = BuildPatchData();
         const auto& [seconds, wires, allowed, finals, kinds, targets, asked, kept, a, a2] =
            std::tie(c.seconds, c.wires, c.allowed, c.finals, c.kinds, c.targets, c.asked, c.kept, std::as_const(c.a), std::as_const(c.a2));
         const json &goalBefore = c.goalBefore, &keptBefore = c.keptBefore, &treeBefore = c.treeBefore;
         const Wires now = ReadWires(is);
         std::set<std::string> lookNow = c.look;
         // A new output counts; a new node nobody has wired up yet does not.
         for (const Patch::NodeRecord& n : is.nodes)
            if (n.typeName == "Output" || n.typeName == "Audio Out" || n.typeName == "Spatial Mixer")
               lookNow.insert(NodeKey(is, n.index));
         Checks goalNow(asked), keptNow(kept);
         const Reading b = Measure(is, lookNow, seconds, [&] { goalNow.Look(), keptNow.Look(); }, c.every);
         const json goalAfter = goalNow.Rows(), keptAfter = keptNow.Rows();
         const json edits = TreeChanges(treeBefore, PatchTree(is));

         // 1. The goal has to turn.
         json goals = json::array();
         for (size_t i = 0; i < asked.size(); i++)
         {
            json x = goalBefore[i], y = goalAfter[i];
            const json& x2 = c.goalBefore2[i];
            const std::string name = y.value("name", std::string("goal")), is = asked[i].value("is", std::string());
            const Move move = Moved(x, y);
            if (Relative(asked[i]))
            {
               const double least = LeastMove(asked[i], x, x2), way = is == "more" ? 1.0 : -1.0;
               x["pass"] = false;   // nothing is more than itself
               y["pass"] = move.read && move.by * way > least && move.balance * way > 0;
               y["moved"] = Round(move.by), y["least"] = Round(least);
               x.erase("held_at"), y.erase("held_at");
            }
            goals.push_back({ { "name", name }, { "before", x }, { "after", y } });
            json hint = json::object();
            const int held = x.value("held_at", 0);
            if (!Relative(asked[i]) && ((held > 0 && held < kLooks) || x.value("pass", false) != x2.value("pass", false)))
               hint["hint"] = "the piece crosses this line by itself; ask for more or less than before instead";
            else if ((is == "over" && move.by > 0) || (is == "under" && move.by < 0))
               hint["hint"] = "it moved the asked way, but not from one side of the line to the other";
            if (!y.value("pass", false))
               find("goal_not_met", "", "", name, hint);
            else if (x.value("pass", false) || (x2.value("pass", false) && !Relative(asked[i])))
               find("goal_was_already_met", "", "", name + " passed before the edit, so it proves nothing", hint);
         }

         // 2. Nothing outside the allowed area, and no other kind of output, may change.
         json changed = json::array(), unsteady = json::array();
         std::set<Key> keys;
         for (const Reading* r : { &a, &b })
            for (const auto& [k, _] : *r)
               keys.insert(k);
         for (const Key& k : keys)
         {
            const std::string kind = kKinds[k.second];
            const bool final = finals.count(k.first) > 0;
            const auto x = a.find(k), y = b.find(k), x2 = a2.find(k);
            if (x == a.end())
            {
               // New here. An output of a kind nobody asked for is a change like any other, if there is anything in it.
               const Seen& s = y->second;
               const bool alive = k.second == Sound ? Db(s.rms) > kSilentDb : k.second == Picture ? Brightest(s) > kBlack : false;
               if (alive && !wires.all.count(k.first) && !kinds.count(kind))
                  find("wrong_kind", k.first, kind, "a new output of a kind that was not asked for");
               continue;
            }
            double at = 0, noiseAt = 0;
            const double noise = x2 == a2.end() ? 1.0 : Apart(x->second, x2->second, k.second, seconds, noiseAt);
            if (noise > 0)
               unsteady.push_back({ { "node", k.first }, { "kind", kind }, { "noise", Round(noise) }, { "at_seconds", Round(noiseAt) } });
            if (y == b.end())
            {
               if (k.second != Value && (final || (!allowed.count(k.first) && (!c.every || c.watched.count(k.first)))))
                  find(final ? "broke" : "stray_change", k.first, kind, now.all.count(k.first) ? "gives nothing any more" : "is gone");
               continue;
            }
            const double apart = Apart(x->second, y->second, k.second, seconds, at);
            if (apart > std::max(StepOf(k.second), kNoise * noise))
            {
               const json more = { { "amount", Round(apart) }, { "at_seconds", Round(at) } };
               changed.push_back({ { "node", k.first }, { "kind", kind }, { "amount", Round(apart) }, { "at_seconds", Round(at) } });
               if (k.second == Value || (c.every && !final && !c.watched.count(k.first)))
                  continue;   // looked at to say where a change starts; the verdict is the same as without
               if (!allowed.count(k.first))
                  find("stray_change", k.first, kind, "changed, and the request was not about it", more);
               else if (final && !kinds.count(kind))
                  find("wrong_kind", k.first, kind, "this kind of output was not part of the request", more);
            }
            // 3. No output that was alive may be dead now.
            if (final)
               for (const std::string& how : Broke(x->second, y->second, k.second))
                  find("broke", k.first, kind, how);
         }
         if (c.every)
            MarkFirst(changed, now), MarkFirst(unsteady, wires);
         for (size_t i = 0; i < kept.size(); i++)
            if (keptBefore[i].value("pass", false) && !keptAfter[i].value("pass", false))
               find("broke", "", "", "a check saved with the patch no longer holds: " + keptAfter[i].value("name", std::string()));

         // 4. What differs in the text. It decides only where nothing can be measured; the rest is for the reader.
         json outside = json::array();
         std::set<std::string> told;
         int real = 0;   // edits somebody made, not where a driver left its control
         for (const json& e : edits)
         {
            const std::string path = e.value("path", std::string());
            std::istringstream parts(path);
            std::string skip, area, name, field;
            std::getline(parts, skip, '/'), std::getline(parts, area, '/'), std::getline(parts, name, '/'), std::getline(parts, field, '/');
            if (area == "nodes" && (field == "x" || field == "y" || field == "uid"))
            {
               real += field != "uid" ? 1 : 0;
               continue;
            }
            if (std::string key; field == "params" && std::getline(parts, key, '/'))
            {
               // A driven control is saved wherever its cable, formula or recorded movement left it.
               const auto n = std::find_if(is.nodes.begin(), is.nodes.end(), [&](const Patch::NodeRecord& x) { return NodeKey(is, x.index) == name; });
               const GraphNode* gn = n != is.nodes.end() ? FindNodeByIndex(n->index) : nullptr;
               const int control = gn != nullptr ? ParamIndexOfKeyOnNode(*gn, key) : -1;
               if (control >= 0 && (Modulation::Instance().IsModulated(gn->index, control) || Modulation::Instance().HasExpression(gn->index, control) ||
                                    GestureRecorder::Instance().Playbacks().count({ gn->index, control }) > 0))
                  continue;
            }
            real++;
            if (area == "wires" || area == "modulation" || area == "expressions")
               name = name.substr(0, name.rfind('.'));
            if (std::find(targets.begin(), targets.end(), name) == targets.end() && (wires.all.count(name) || (area != "nodes" && !now.all.count(name))))
            {
               outside.push_back(path);
               if (wires.all.count(name) && c.blind.count(name) && told.insert(name).second)
                  find("stray_change", name, "control", "a setting changed, and the request was not about it", { { "path", path } });
            }
            if (const std::string whole = "/" + area; std::find(std::begin(kWhole), std::end(kWhole), whole) != std::end(kWhole) &&
                std::find(targets.begin(), targets.end(), whole) == targets.end() && told.insert(whole).second)
               find("stray_change", "", "control", "the piece's own setting changed, and the request was not about it", { { "path", path } });
         }

         if (real == 0)
            find("nothing_changed", "", "", "the two patches are the same");

         out = { { "verdict", findings.empty() ? "done" : "not_done" }, { "findings", findings }, { "goal", goals },
                 { "changed", changed }, { "unsteady", unsteady }, { "edits", { { "count", edits.size() }, { "outside_targets", outside } } },
                 { "measured", { { "before", Numbers(a) }, { "after", Numbers(b) } } } };
         out["reused_before"] = c.again;
         out["took_ms"] = std::lround(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - c.began).count());
         return Turn::Done;
      }

      std::unique_ptr<Case> sCase;

      // One proof at a time, a stage a frame. False with `error`, or true with `done` telling whether `out` is the answer.
      bool RunCase(const char* name, const std::function<bool(Case&, std::string&)>& fill, json& out, bool& done, std::string& error)
      {
         static bool sPlayed = false;
         done = false;
         if (sCase == nullptr)
         {
            if (!RemoteControl::MayWait(name))
            {
               error = std::string(name) + " opens patches and has to see them drawn: call it on its own, not inside a batch or a script";
               return false;
            }
            auto fresh = std::make_unique<Case>();
            if (!fill(*fresh, error))
               return false;
            sPlayed = AudioEngine::Instance().SampleRate() > 0.0;
            if (sPlayed)
               AudioEngine::Instance().Stop();   // or it plays the pieces from the moment they open to the moment they are measured
            PutAside();
            sCase = std::move(fresh);
         }
         Turn turn = Turn::Failed;
         std::string why;
         try { turn = Step(*sCase, out, why); }
         catch (const std::exception& e) { why = std::string("the proof stopped: ") + e.what(); }
         if (turn == Turn::Again)
         {
            RemoteControl::Wait();
            return true;
         }
         sCase.reset();
         HoldStill(false);
         const bool back = TakeBack(error);
         if (sPlayed)
            StartAudioEngine(gAudioStartError);
         if (back && turn == Turn::Failed)
            error = why;
         done = true;
         return back && turn == Turn::Done;
      }

      std::string Sha(const std::string& s) { return Extensions::Sha256Hex(s.data(), s.size()); }

      // A saved moment, "now", patch text, or a patch file.
      bool TextOf(const std::string& what, std::string& text, std::string& error)
      {
         if (what.rfind("infinite-patch", 0) == 0)
         {
            text = what;
            return true;
         }
         if (what.size() > 4 && (what.find(".inf") != std::string::npos))
         {
            std::ifstream in(AppPaths::FsPath(what), std::ios::binary);
            std::stringstream s;
            s << in.rdbuf();
            text = s.str();
            if (!in.good() && text.empty())
               error = "cannot read " + what;
            return !text.empty();
         }
         return MomentText(what, text, error);
      }

      bool GoodContract(const json& c, std::string& error)
      {
         const bool targets = c.contains("targets") && c["targets"].is_array() && !c["targets"].empty();
         const bool goal = c.contains("goal") && c["goal"].is_array() && !c["goal"].empty();
         if (goal != targets)
         {
            error = goal ? "say which nodes the request is about, as targets" : "say what has to be true afterwards, as goal; with neither, the proof is that nothing changed";
            return false;
         }
         if (c.contains("kinds"))
            for (const json& k : c["kinds"])
               if (std::find(kKinds, kKinds + kAskable, k) == kKinds + kAskable)
               {
                  error = "kinds are picture, sound and shape";
                  return false;
               }
         return true;
      }

      bool Make(const json& p, json& out, std::string& error)
      {
         json contract = json::object();
         for (const char* k : { "targets", "goal", "kinds", "seconds", "everywhere" })
            if (p.contains(k))
               contract[k] = p[k];
         if (!contract.contains("seconds"))
            contract["seconds"] = 2.0;
         static std::string before, after;   // kept from the first frame to the last
         json judged;
         bool done = false;
         const auto fill = [&](Case& c, std::string& e)
         {
            if (!GoodContract(contract, e) || !TextOf(p["before"].get<std::string>(), before, e) || !TextOf(p.value("after", std::string("now")), after, e))
               return false;
            if (sLast != nullptr && sLast->before == before && sLast->contract == contract)
            {
               c = *sLast;
               c.stage = c.frames = 0, c.again = true, c.began = std::chrono::steady_clock::now();
            }
            c.before = before, c.after = after, c.contract = contract;
            return true;
         };
         if (!RunCase("proof.make", fill, judged, done, error))
            return false;
         if (!done)
            return true;
         out = { { "receipt", 1 }, { "engine", { { "infinite", INFINITE_VERSION_STRING }, { "graphics", GraphicsName() } } },
                 { "contract", contract }, { "contract_sha256", Sha(contract.dump()) },
                 { "before", { { "sha256", Sha(before) }, { "patch", before } } }, { "after", { { "sha256", Sha(after) }, { "patch", after } } } };
         out.update(judged);
         if (const std::string path = p.value("save", std::string()); !path.empty())
         {
            if (std::ifstream(AppPaths::FsPath(path)).good())
            {
               error = path + " exists already; a receipt never writes over a file";
               return false;
            }
            std::ofstream(AppPaths::FsPath(path), std::ios::binary) << out.dump(1) << "\n";
            out = { { "verdict", out["verdict"] }, { "findings", out["findings"] }, { "goal", out["goal"] }, { "saved", path }, { "took_ms", out["took_ms"] } };
         }
         return true;
      }

      // Every difference between two sets of numbers that slack does not cover; `exact` turns false when marks differ.
      void Differences(const json& a, const json& b, const std::string& at, bool& exact, json& out)
      {
         const auto differs = [&] { out.push_back({ { "at", at }, { "receipt", a }, { "here", b } }); };
         const std::string leaf = at.substr(at.rfind('/') + 1);
         if (leaf == "mark")
            exact &= a == b;
         else if (a.type() != b.type() && !(a.is_number() && b.is_number()))
            differs();
         else if (a.is_object() || a.is_array())
         {
            if (a.size() != b.size())
               return differs();
            for (const auto& [k, x] : a.items())
            {
               if (a.is_object() && !b.contains(k))
                  return differs();
               Differences(x, a.is_object() ? b[k] : b[(size_t)std::stoul(k)], at + "/" + k, exact, out);
            }
         }
         else if (leaf == "colours" && a.is_string())
         {
            const std::string s = a, t = b;
            double sum = 0;
            for (size_t i = 0; i + 1 < s.size() && s.size() == t.size(); i += 2)
               sum += std::abs(std::strtol(s.substr(i, 2).c_str(), nullptr, 16) - std::strtol(t.substr(i, 2).c_str(), nullptr, 16)) / 255.0;
            if (s.size() != t.size() || sum / std::max<size_t>(1, s.size() / 2) > kColourSlack)
               differs();
         }
         else if (a.is_number())
         {
            const double x = a, y = b;
            const bool loud = at.find("_db") != std::string::npos;
            const double slack = loud ? kDbSlack : leaf == "mean" || leaf == "spread" ? kColourSlack : at.find("/box") != std::string::npos ? kSizeSlack * std::max(1.0, std::fabs(x)) : 0.0;
            if (!(std::fabs(x - y) <= slack) && !(loud && x < kSilentDb && y < kSilentDb))
               differs();
         }
         else if (a != b)
            differs();
      }
      // The parts of a finding that must be the same everywhere; amounts may move a little.
      json Bones(const json& findings)
      {
         std::multiset<std::string> all;   // one output can break in two ways: neither may be left out
         for (const json& f : findings)
            all.insert(f.value("code", std::string()) + "|" + f.value("node", std::string()) + "|" + f.value("kind", std::string()) + "|" + f.value("what", std::string()));
         return all;
      }

      bool Check(const json& p, json& out, std::string& error)
      {
         json r = p["receipt"];
         if (r.is_string())
         {
            std::ifstream in(AppPaths::FsPath(r.get<std::string>()), std::ios::binary);
            r = json::parse(in, nullptr, false);
         }
         const auto text = [&](const char* side) { return r.is_object() && r.contains(side) && r[side].is_object() ? r[side].value("patch", std::string()) : std::string(); };
         const std::string before = text("before"), after = text("after");
         if (before.empty() || after.empty() || !r.contains("contract") || !r["contract"].is_object() || !GoodContract(r["contract"], error))
         {
            error = "that is not a receipt" + (error.empty() ? std::string() : ": " + error);
            return false;
         }
         static json differs;   // the frames after the first keep what the first found: "now" is another patch by then
         const bool first = sCase == nullptr;
         if (first)
            differs = json::array();
         const auto say = [&](const char* at, const json& a, const json& b) { differs.push_back({ { "at", at }, { "receipt", a }, { "here", b } }); };
         // What the asker knows on their own: the patch they handed over, the request they made, the file they got.
         if (first)
         {
            if (std::string own; p.contains("before"))
            {
               if (!TextOf(p["before"].get<std::string>(), own, error))
                  return false;
               if (own != before)
                  say("before", r["before"].value("sha256", std::string()), Sha(own));
            }
            if (std::string own; p.contains("after"))
            {
               if (!TextOf(p["after"].get<std::string>(), own, error))
                  return false;
               if (own != after)
                  say("after", r["after"].value("sha256", std::string()), Sha(own));
            }
            if (p.contains("contract") && p["contract"] != r["contract"])
               say("contract", r["contract"], p["contract"]);
            for (const auto& [name, own] : { std::pair<const char*, std::string>{ "before", Sha(before) }, { "after", Sha(after) } })
               if (r[name].value("sha256", std::string()) != own)
                  say(name, r[name].value("sha256", std::string()), own);
         }

         json here;
         bool exact = true, done = false;
         const auto fill = [&](Case& c, std::string&)
         {
            c.before = before, c.after = after, c.contract = r["contract"];
            return true;
         };
         if (!RunCase("proof.check", fill, here, done, error))
            return false;
         if (!done)
            return true;
         if (r.value("verdict", std::string()) != here["verdict"])
            say("verdict", r.value("verdict", std::string()), here["verdict"]);
         if (Bones(r.value("findings", json::array())) != Bones(here["findings"]))
            say("findings", r.value("findings", json::array()), here["findings"]);
         // A node that does not repeat by itself cannot be held to its numbers.
         json mine = here.value("measured", json::object()), theirs = r.value("measured", json::object());
         for (const json& u : here.value("unsteady", json::array()))
            for (json* m : { &mine, &theirs })
               for (const char* side : { "before", "after" })
                  if (m->contains(side) && (*m)[side].contains(u["node"].get<std::string>()))
                     (*m)[side][u["node"].get<std::string>()].erase(u["kind"].get<std::string>());
         Differences(theirs, mine, "/measured", exact, differs);
         json goalMine = here.value("goal", json::array()), goalTheirs = r.value("goal", json::array());
         for (size_t i = 0; i < std::max(goalMine.size(), goalTheirs.size()); i++)
            for (const char* side : { "before", "after" })
            {
               const json x = i < goalTheirs.size() ? goalTheirs[i].value(side, json::object()) : json(), y = i < goalMine.size() ? goalMine[i].value(side, json::object()) : json();
               if (x.is_null() || y.is_null() || x.value("pass", json()) != y.value("pass", json()))
                  say("goal", x, y);
               else if (x.contains("found") && y.contains("found") && x["found"].is_number() && y["found"].is_number() &&
                        std::fabs(x["found"].get<double>() - y["found"].get<double>()) > 0.02 * std::max({ 0.05, std::fabs(x["found"].get<double>()), std::fabs(y["found"].get<double>()) }))
                  say("goal", x, y);
            }
         out = { { "agrees", differs.empty() }, { "verdict", here["verdict"] }, { "findings", here["findings"] }, { "exact", exact && differs.empty() },
                 { "differs", differs }, { "contract", r["contract"] }, { "engine", { { "infinite", INFINITE_VERSION_STRING }, { "graphics", GraphicsName() } } },
                 { "took_ms", here.value("took_ms", 0) } };
         return true;
      }
   }

   bool StandsStill() { return sStill; }
   bool CooksWhileStill(INode* n)
   {
      return dynamic_cast<AudioEffectNode*>(n) != nullptr || dynamic_cast<PartialsNode*>(n) != nullptr || dynamic_cast<SlicerNode*>(n) != nullptr ||
             dynamic_cast<MolderNode*>(n) != nullptr || dynamic_cast<GrainMolderNode*>(n) != nullptr || dynamic_cast<BakeNode*>(n) != nullptr ||
             dynamic_cast<RemoveBgNode*>(n) != nullptr || dynamic_cast<VideoSourceNode*>(n) != nullptr;
   }

   void DeclareProof()
   {
      const auto add = [](const char* name, const char* about, const char* args, const char* returns, const char* example, Run run)
      { Declare({ name, "analysis", about, args, returns, example, false, Cost::Render, std::move(run), {} }); };
      add("proof.make", "Prove an edit: the goal failed before and passes now, nothing outside the request changed in picture, sound or shape, and no output broke. Gives a receipt anyone can re-run",
          "before:text! {the patch before the edit: a name given to moment.keep, a patch file, or patch text} after:text=now {the same, or now} "
          "targets:list {the nodes the request is about, or /transport, /globals, /timeline, /session; what they feed may change, the rest may not} goal:list {checks as in verify; each has to fail before and pass after. For a request like brighter or louder say \"is\":\"more\" or \"less\" with no value (\"by\" is optional): it is compared with the piece before the edit at the same moments, which also works on a piece that moves} "
          "kinds:list {which outputs may change: picture, sound, shape; what the targets already reach unless said} seconds:number[0.2,30]=2 {how much of the piece to measure} everywhere:bool=false {measure every node and not only what comes out: slower, and changed and unsteady then say with first where a difference starts} save:text {write the receipt to this new file}",
          "verdict: done or not_done, findings, goal, changed, unsteady, edits, measured, before, after, contract",
          R"j({"before":"start","targets":["blur"],"goal":[{"name":"softer","method":"measure.picture","params":{"node":"out"},"path":"/contrast","is":"under","value":0.1}]})j", Make);
      add("proof.check", "Re-run a receipt from the two patches inside it and say whether it holds here. Give before, after and contract as you know them, or a receipt about other work passes",
          "receipt:any! {the receipt, or its file} before:text {the patch you handed over} after:text {the patch you got} contract:object {what you asked for: targets, goal, kinds, seconds}",
          "agrees, verdict, findings, exact, differs, contract", R"j({"receipt":"/tmp/receipt.json"})j", Check);
   }
}
