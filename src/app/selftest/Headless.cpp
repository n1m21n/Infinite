// Headless jobs: ExplainLive, ParamKeyJoiner, HeadlessTick (moved verbatim from main.cpp).
#include "platform/common/ProcessTree.h"
#include "core/RemoteControl.h"
#include "app/graph/ApiRegistry.h"
#include "engine/rhi/Rhi.h"
#include "core/field/MaterialRegistry.h"
#include "app/AppShared.h"
#include "core/AssetCache.h"
#include "core/MediaCollect.h"

void Render3DTrimEngines(); // Render3DEngine.cpp

#include "core/SpawnSeed.h"
#include "core/MovementStats.h"
#include "core/CoverageFlush.h"
#include "app/graph/GenerateSamplesNode.h"
#include <atomic>
#if defined(__APPLE__)
#include <malloc/malloc.h>
#endif
#ifndef _WIN32
#include <csignal>
#include <cxxabi.h>
#include <execinfo.h>
#include <unistd.h>
#endif
#include <chrono>
#include <functional>
#include <fstream>
#include <sstream>
#include <thread>

namespace
{
   // --geometry: one JSON line per exported time. World-space vertices as a flat
   // x,y,z list, triangles on the first line only (topology does not change
   // under a sim), and the point cloud as x,y,z when there is one.
   bool WriteGeometryLine(const std::string& path, double time, int frame, IGeometrySource& geo, bool first)
   {
      FILE* f = std::fopen(path.c_str(), first ? "wb" : "ab");
      if (f == nullptr)
         return false;
      const Mesh& mesh = geo.GetMesh();
      const Mat4 m = geo.GetModelMatrix();
      std::fprintf(f, "{\"time\":%.6g,\"frame\":%d,\"v\":[", time, frame);
      for (size_t k = 0; k < mesh.vertices.size(); k++)
      {
         const Vertex& v = mesh.vertices[k];
         const float x = m.m[0] * v.px + m.m[4] * v.py + m.m[8] * v.pz + m.m[12];
         const float y = m.m[1] * v.px + m.m[5] * v.py + m.m[9] * v.pz + m.m[13];
         const float z = m.m[2] * v.px + m.m[6] * v.py + m.m[10] * v.pz + m.m[14];
         std::fprintf(f, "%s%.6g,%.6g,%.6g", k ? "," : "", x, y, z);
      }
      std::fputs("]", f);
      if (first)
      {
         std::fputs(",\"i\":[", f);
         for (size_t k = 0; k < mesh.indices.size(); k++)
            std::fprintf(f, "%s%u", k ? "," : "", mesh.indices[k]);
         std::fputs("]", f);
      }
      if (const std::vector<Particle>* cloud = geo.GetPointCloud())
      {
         std::fputs(",\"p\":[", f);
         for (size_t k = 0; k < cloud->size(); k++)
         {
            const Particle& p = (*cloud)[k];
            std::fprintf(f, "%s%.6g,%.6g,%.6g", k ? "," : "", p.px, p.py, p.pz);
         }
         std::fputs("]", f);
      }
      std::fputs("}\n", f);
      return std::fclose(f) == 0;
   }
}

namespace app
{
// ---- headless jobs: the per-frame driver for --render / --frame ----
// Runs once per main-loop iteration AFTER the normal frame's ImGui pass. The
// hidden window keeps drawing frames on purpose: a node registers its ParamRefs
// (modulation, expressions, gestures) only by being drawn, so skipping the
// draw would render a patch whose modulation never lands.
std::string ExplainLive(bool json, bool all)
{
   static std::map<std::string, std::map<std::string, std::string>> sDefaults;
   PatchExplain::Env xenv;
   xenv.defaultParams = [&](const std::string& type) -> std::map<std::string, std::string>
   {
      auto it = sDefaults.find(type);
      if (it != sDefaults.end())
         return it->second;
      std::map<std::string, std::string> out;
      if (std::unique_ptr<INode> fresh { NodeFactory::Instance().MakeNode(type) })
      {
         std::vector<std::pair<std::string, std::string>> raw;
         Patch::SaveParams(fresh.get(), raw);
         for (const auto& kv : raw)
            out[kv.first] = kv.second;
      }
      return sDefaults[type] = out;
   };
   xenv.slotName = [&](const std::string& type, int slot, const std::string&) -> std::string
   {
      // Slots are one numbering across kinds (Wavetable: 0 notes, 1 fm in), and
      // SlotNames is parallel to inputs, not indexed by slot.
      const PatchSchema::TypeSchema* ts = SchemaFor(type);
      if (ts == nullptr)
         return std::string();
      const std::vector<std::string> names = PatchSchema::SlotNames(*ts);
      for (size_t i = 0; i < ts->inputs.size() && i < names.size(); i++)
         if (ts->inputs[i].slot == slot)
            return names[i];
      return std::string();
   };
   xenv.paramLabel = [&](int node, int param) -> std::string
   {
      const ParamRef* k = Modulation::Instance().KnownParam(node, param);
      return k != nullptr ? k->name : std::string();
   };
   // The join lives per type (the probe nodes are gone after the load), so a
   // running app that never probed answers "" and the label is shown instead.
   xenv.paramKey = [&](int node, int param) -> std::string
   {
      const GraphNode* gn = FindNodeByIndex(node);
      if (gn == nullptr)
         return std::string();
      auto it = gParamJoin.find(gn->typeName);
      if (it == gParamJoin.end())
         return std::string();
      auto k = it->second.keyOfParam.find(param);
      return k == it->second.keyOfParam.end() ? std::string() : k->second;
   };
   xenv.optionName = [&](const std::string& type, const std::string& key, int value) -> std::string
   {
      auto it = gParamJoin.find(type);
      if (it == gParamJoin.end())
         return std::string();
      auto o = it->second.optionsOfKey.find(key);
      if (o == it->second.optionsOfKey.end() || value < 0 || value >= (int)o->second.size())
         return std::string();
      return o->second[value];
   };
   xenv.resolveMod = [&](const Patch::ModRecord& m, float& lo, float& hi) -> bool
   {
      const ParamRef* k = Modulation::Instance().KnownParam(m.dstIndex, m.dstParam);
      if (k == nullptr)
         return false;
      const Modulation::Source src = Modulation::Instance().ResolvedSourceFor(*k);
      lo = src.lo;
      hi = src.hi;
      return true;
   };
   xenv.idOf = [&](int index) -> std::string
   {
      for (const Patch::NodeRecord& n : gHeadlessPatch.nodes)
         if (n.index == index)
            return n.id;
      return std::string();
   };
   xenv.nodeNotes = [&](int index, bool fileBypass) -> std::vector<std::string>
   {
      std::vector<std::string> out;
      GraphNode* gn = FindNodeByIndex(index);
      if (gn == nullptr || gn->node == nullptr)
         return out;
      auto num = [](float v)
      {
         char b[32];
         std::snprintf(b, sizeof(b), "%.4g", (double)v);
         return std::string(b);
      };
      // The file's flag, not the live one: the frame loop clears it where bypass cannot apply.
      bool fileFlag = fileBypass;
      for (const Patch::NodeRecord& n : gHeadlessPatch.nodes)
         if (n.index == index)
            fileFlag = n.bypassed;
      if (fileFlag)
      {
         if (!CanBypass(*gn))
            out.push_back("bypass ignored: " + std::to_string(InputCountFor(*gn)) + " inputs, nothing to pass through");
         else if (INode* src = gn->node->BypassSource())
         {
            std::string what = "its input";
            for (const GraphNode& o : gNodes)
               if (o.node.get() == src)
                  what = o.typeName + " (" + std::to_string(o.index) + ")";
            out.push_back("bypassed: passes " + what + " straight through");
         }
         else
            out.push_back("bypassed: silent (nothing passes through)");
      }
      if (gn->node->bypassed)
         return out; // a bypassed source hands out empty geometry
      if (auto* geo = dynamic_cast<IGeometrySource*>(gn->node.get()))
      {
         const Mesh& mesh = geo->GetMesh();
         if (mesh.HasGeometry())
         {
            float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
            const Mat4 mm = geo->GetModelMatrix();
            for (const Vertex& v : mesh.vertices)
            {
               const float p[3] = { mm.m[0] * v.px + mm.m[4] * v.py + mm.m[8] * v.pz + mm.m[12],
                                    mm.m[1] * v.px + mm.m[5] * v.py + mm.m[9] * v.pz + mm.m[13],
                                    mm.m[2] * v.px + mm.m[6] * v.py + mm.m[10] * v.pz + mm.m[14] };
               for (int k = 0; k < 3; k++)
               {
                  lo[k] = std::min(lo[k], p[k]);
                  hi[k] = std::max(hi[k], p[k]);
               }
            }
            out.push_back("geometry: " + std::to_string(mesh.vertices.size()) + " vertices, " +
                          std::to_string(mesh.FaceCount()) + " faces, world bbox (" + num(lo[0]) + " " + num(lo[1]) + " " +
                          num(lo[2]) + ") to (" + num(hi[0]) + " " + num(hi[1]) + " " + num(hi[2]) + ")");
            const Material mat = geo->GetMaterial();
            static const char* kShading[] = { "lit", "normals", "uv", "flat" };
            out.push_back(std::string("material: ") + (mat.shading >= 0 && mat.shading < 4 ? kShading[mat.shading] : "?") +
                          ", colour " + num(mat.color[0]) + " " + num(mat.color[1]) + " " + num(mat.color[2]) + ", metallic " +
                          num(mat.metallic) + ", roughness " + num(mat.roughness) + ", opacity " + num(mat.opacity) +
                          (mat.emission > 0.0f ? ", emission " + num(mat.emission) : std::string()));
         }
         else if (geo->IsGeometryOutputIndex(0))
            out.push_back("geometry: empty (no mesh output)");
      }
      return out;
   };
   const PatchExplain::Explanation ex = PatchExplain::Build(BuildPatchData(), xenv);
   return json ? PatchExplain::ToJson(ex) : PatchExplain::ToText(ex, all);
}

// A plugin that never loaded passes its input through untouched, so the render
// still "works" and nothing else would say the plugin was missing. The
// "plugins" block names every plugin node and whether it loaded; with
// --plugin-params it also carries the parameters with the plugin's own ranges
// (what a patch's map<N>_min/max/value must use - not the display units).
static void ReportPlugins(Headless::Status& st, bool withParams, bool withState = false)
{
   // A live input that does not refuse (Keyboard, OSC Receive) renders silent or still headless; say why,
   // so an empty render is not read as a broken patch. Hardware-driven sources already refuse.
   for (const GraphNode& gn : gNodes)
      if (gn.node && gn.node->IsLiveInput() && !gn.node->IsHardwareDriven())
         st.warnings.push_back({ "W_LIVE_INPUT", gn.typeName + " is played live (a person or the network); headless it adds nothing",
                                 0, gn.index, "drive the synth from a Piano Roll, Note Sequencer or MIDI File instead" });
   // Per-note gain and pan (`g=`, `pan=` on a note line) are saved but no voice reads them yet (ArrangeModel.h).
   int gainPanNotes = 0;
   auto countClip = [&](const Arrange::Clip& c)
   {
      for (const Arrange::Note& n : c.notes)
         if (n.gainDb != 0.0f || n.pan != 0.0f)
            gainPanNotes++;
   };
   for (const Arrange::Lane& lane : gArrange.lanes)
   {
      for (const Arrange::Clip& c : lane.clips)
         countClip(c);
      for (const Arrange::SessionSlot& s : lane.slots)
         countClip(s.clip);
   }
   if (gainPanNotes > 0)
      st.warnings.push_back({ "W_NOTE_GAIN_PAN_IGNORED", std::to_string(gainPanNotes) +
                                 " note(s) set per-note gain or pan, which no voice applies yet", 0, -1,
                              "use velocity for level, and the lane or clip pan" });
   std::string json;
   for (int i = 0; i < (int)gNodes.size(); i++)
   {
      auto* plugin = dynamic_cast<AudioPluginNode*>(gNodes[i].node.get());
      if (plugin == nullptr || !plugin->HasPlugin())
         continue;
      const std::string name = plugin->PluginDisplayName().empty() ? std::string("a plugin") : plugin->PluginDisplayName();
      if (!plugin->IsReady())
      {
         const std::string why = plugin->IsLoading() ? std::string("still loading when the render ended") : plugin->Status();
         st.warnings.push_back({ "W_PLUGIN_NOT_LOADED", name + " did not load (" + why + "); its input passed through unprocessed",
                                 0, gNodes[i].index, "check the plugin is installed and listed in the plugin index" });
      }
      const auto& params = plugin->AvailableParams();
      json += std::string(json.empty() ? "" : ",") + "{\"node\":" + std::to_string(gNodes[i].index) + ",\"name\":\"" +
              Headless::JsonEscape(name) + "\",\"ready\":" + (plugin->IsReady() ? "true" : "false") +
              ",\"param_count\":" + std::to_string(params.size());
      if (withParams)
      {
         json += ",\"params\":[";
         char num[160];
         for (size_t k = 0; k < params.size(); k++)
         {
            const Platform::PluginParamInfo& p = params[k];
            std::snprintf(num, sizeof(num), "\"min\":%.9g,\"max\":%.9g,\"default\":%.9g", p.minValue, p.maxValue, p.defaultValue);
            float value = 0.0f;
            char cur[48] = "";
            if (plugin->CurrentParamValue(p.address, value) && std::isfinite(value))
               std::snprintf(cur, sizeof(cur), ",\"value\":%.9g", value); // after the state loaded: the preset's knob
            json += std::string(k ? "," : "") + "{\"address\":\"" + std::to_string(p.address) + "\",\"name\":\"" +
                    Headless::JsonEscape(p.displayName) + "\"," + num + cur + ",\"unit\":\"" + Headless::JsonEscape(p.unit) + "\"}";
         }
         json += "]";
      }
      if (withState)
         json += ",\"state\":\"" + Headless::JsonEscape(plugin->LiveState()) + "\"";
      json += "}";
   }
   if (!json.empty())
      st.extraJson.push_back("\"plugins\":[" + json + "]");
}

// -1 until the job's status is out; then its exit code. Whoever claims it first
// (HeadlessFinish or the watchdog) emits, so the status line is never printed twice.
static std::atomic<int> gHeadlessEmitState { -1 };
static constexpr int kHeadlessEmitting = -2;

static void HeadlessFinish(GLFWwindow* window, Headless::Status& st, double startWall)
{
   int idle = -1;
   if (!gHeadlessEmitState.compare_exchange_strong(idle, kHeadlessEmitting))
      return; // the watchdog already reported, and is ending the process
   st.elapsedMs = (long long)((glfwGetTime() - startWall) * 1000.0);
   st.ok = st.errors.empty();
   gHeadlessExitCode = Headless::Emit(gHeadlessJob, st);
   gHeadlessEmitState = gHeadlessExitCode;
   glfwSetWindowShouldClose(window, GLFW_TRUE);
}

// --timeout is checked between ticks, so one tick that never returns (a decoder
// or GPU wait, as on Windows CI in B-J-001) used to outlive it. The watchdog is
// the hard stop, kHeadlessHardStopGraceSec past the deadline: if no status is out
// it reports E_TIMEOUT itself; if one is but the process is stuck shutting down,
// it exits with that status's code. Either way the process ends.
static constexpr double kHeadlessHardStopGraceSec = 5.0;
// The limit is one job's: --batch restarts it with every line (HeadlessJobBegins).
static double HeadlessSteadySeconds()
{
   return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
static std::atomic<double> gHeadlessJobBegan { 0.0 };
static void HeadlessJobBegins() { gHeadlessJobBegan = HeadlessSteadySeconds(); }
static void StartHeadlessWatchdog(const Headless::Job& job, Headless::Status started)
{
   HeadlessJobBegins();
   std::thread([job, started]() mutable {
      const double limit = job.timeoutSec + kHeadlessHardStopGraceSec;
      for (double left = limit; left > 0.0; left = gHeadlessJobBegan.load() + limit - HeadlessSteadySeconds())
         std::this_thread::sleep_for(std::chrono::duration<double>(left));
      int idle = -1;
      if (gHeadlessEmitState.compare_exchange_strong(idle, kHeadlessEmitting))
      {
         started.errors.push_back({ "E_TIMEOUT", "job exceeded --timeout " + std::to_string((int)job.timeoutSec) +
                                                    " s inside one step; stopped by the watchdog", 0, -1 });
         started.elapsedMs = (long long)(limit * 1000.0);
         started.ok = false;
         const int rc = Headless::Emit(job, started);
         FlushCoverageProfile();
         std::_Exit(rc);
      }
      // Status already out (or being written): give the writer a moment, then end with its code.
      for (int i = 0; i < 200 && gHeadlessEmitState.load() == kHeadlessEmitting; i++)
         std::this_thread::sleep_for(std::chrono::milliseconds(10));
      const int code = gHeadlessEmitState.load();
      std::fflush(stdout);
      FlushCoverageProfile();
      std::_Exit(code >= 0 ? code : 6);
   }).detach();
}

// A probe (validate / describe) is done once every spawned node has been drawn
// with its parameters open, and at least 3 ticks have passed so the first
// frame's layout has settled. Replaces a fixed 8-tick wait that a slow start
// or the off-screen cull could cut short (false "has no modulatable parameters").
static const int kHeadlessProbeCapTicks = 120;
static bool HeadlessProbeDone(const std::vector<std::pair<std::string, int>>& probed, int ticks)
{
   if (ticks < 3)
      return false;
   for (const auto& pr : probed)
      if (!gHeadlessDrawn.count(pr.second) && pr.first != "Group")   // a Group's frame is drawn elsewhere and has no controls
         return false;
   return true;
}


// ---- ParamRef.key join (docs/fix-briefs/headless-engine.md 3.1b) ------------
// A control registered by the draw pass knows its label, not the key the file
// stores. Two tiers find the key of each control on a drawn probe node:
//   1. by address: the widget hands over the member it edits (ParamRef::srcAddr)
//      and VisitParams hands out the address of every saved member;
//   2. by perturbation: for the rest (dropdowns take an int by value, some
//      knobs edit a local copy), change one saved value, draw a frame, and see
//      which unmatched control's value followed it.
// The result is remembered per type, so key -> parameter index works for any
// later node of that type.


class AddrCollector : public ParamVisitor
{
public:
   std::map<const void*, std::string> keyOfAddr;
   std::vector<std::pair<std::string, char>> keys; // f/i/b keys in file order
   void Float(const char* n, float& v) override { keyOfAddr[&v] = n; keys.push_back({ n, 'f' }); }
   void Int(const char* n, int& v) override { keyOfAddr[&v] = n; keys.push_back({ n, 'i' }); }
   void Bool(const char* n, bool& v) override { keyOfAddr[&v] = n; keys.push_back({ n, 'b' }); }
   void Text(const char*, std::string&) override {}
   void Color(const char*, float*) override {}
};

// Changes the value of one saved key (mode 0, remembering the old one) or puts it back (mode 1).
class KeyPerturber : public ParamVisitor
{
public:
   std::string key;
   int mode = 0;
   double old = 0.0;
   double now = 0.0;
   bool hit = false;
   char kind = 'f';
   int attempt = 0; // 0,1,2: which of the candidate values to try (a widget may clamp one away)
   void Float(const char* n, float& v) override
   {
      if (key != n) return;
      hit = true; kind = 'f';
      if (mode == 0)
      {
         old = v;
         static const float kCand[] = { 0.5f, 0.25f, 0.9f, 0.1f };
         int seen = 0;
         for (float c : kCand)
            if (std::fabs(c - v) > 1e-3f && seen++ == attempt)
            {
               v = c;
               break;
            }
         now = v;
      }
      else v = (float)old;
   }
   void Int(const char* n, int& v) override
   {
      if (key != n) return;
      hit = true; kind = 'i';
      if (mode == 0)
      {
         old = v;
         static const int kCand[] = { 0, 1, 2, 3, -1 };
         int seen = 0;
         for (int c : kCand)
            if (c != v && seen++ == attempt)
            {
               v = c;
               break;
            }
         now = v;
      }
      else v = (int)old;
   }
   void Bool(const char* n, bool& v) override
   {
      if (key != n) return;
      hit = true; kind = 'b';
      if (mode == 0) { old = v ? 1 : 0; v = !v; now = v ? 1 : 0; }
      else v = old != 0.0;
   }
   void Text(const char*, std::string&) override {}
   void Color(const char*, float*) override {}
};

// What every saved number of a node is now.
class ValueCollector : public ParamVisitor
{
public:
   std::map<std::string, double> of;
   void Float(const char* n, float& v) override { of[n] = v; }
   void Int(const char* n, int& v) override { of[n] = v; }
   void Bool(const char* n, bool& v) override { of[n] = v ? 1.0 : 0.0; }
   void Text(const char*, std::string&) override {}
   void Color(const char*, float*) override {}
};

class ParamKeyJoiner
{
public:
   // probed: (type, node index) of drawn probe nodes, one per type.
   void Begin(const std::vector<std::pair<std::string, int>>& probed)
   {
      mNodes.clear();
      for (const auto& pr : probed)
      {
         if (gParamJoin[pr.first].done)
            continue;
         Node n;
         n.type = pr.first;
         n.index = pr.second;
         mNodes.push_back(std::move(n));
      }
   }

   // Live use: match controls to keys by address only. Never perturbs a value, so it is safe on
   // nodes the user is looking at; controls the address match misses stay unkeyed.
   void SetTier1Only(bool on) { mTier1Only = on; }
   // For callers that read only the join: a finished node is not drawn again.
   void SkipFinished() { mSkipFinished = true; gHeadlessProbeSkip.clear(); }

   // Call once per tick after the frame was drawn. True when every node is finished.
   bool Step()
   {
      bool pending = false;
      for (Node& n : mNodes)
      {
         if (n.finished)
            continue;
         GraphNode* gn = FindNodeByIndex(n.index);
         if (gn == nullptr)
         {
            Finish(n);
            continue;
         }
         if (n.stage == 0)
         {
            // A node registers its controls only on a frame that draws its body; give a
            // slow first frame a few ticks before deciding it has none.
            bool any = false;
            for (const ParamRef& r : Modulation::Instance().FrameParams())
               any = any || r.nodeIndex == n.index;
            if (!any && n.wait++ < (gHeadlessJob.mode == Headless::Mode::Describe ? 3 : 30))
            {
               pending = true;
               continue;
            }
            n.stage = 1;
            Tier1(n, *gn);
         }
         else
            Tier2(n, *gn);
         if (!n.finished)
            pending = true;
      }
      return !pending;
   }

private:
   struct Node
   {
      std::string type;
      int index = 0;
      bool finished = false;
      ParamJoinType join;
      std::vector<std::pair<std::string, char>> keys;
      std::map<int, float> baseline;      // unmatched paramIndex -> value before perturbing
      std::map<int, std::string> label;   // unmatched paramIndex -> label
      std::map<int, std::pair<float, float>> range;
      std::set<int> whole;                // the menus and switches among them
      std::map<std::string, int> attempt;
      std::vector<std::string> queue;     // candidate keys still to try
      size_t next = 0;
      std::string trying;
      KeyPerturber perturb;
      bool applied = false;
      int wait = 0;
      int stage = 0;
   };
   std::vector<Node> mNodes;
   bool mTier1Only = false, mSkipFinished = false;

   void Finish(Node& n)
   {
      n.finished = true;
      if (mSkipFinished)
         gHeadlessProbeSkip.insert(n.index);   // nothing left to learn from drawing it
      ParamJoinType& out = gParamJoin[n.type];
      out = n.join;
      out.done = true;
      out.buttons = gProbeButtons[n.index];
      for (const auto& kv : n.label)
         if (!out.keyOfParam.count(kv.first))
         {
            out.unkeyed.insert(kv.first);
            out.unkeyedName[kv.first] = kv.second;
         }
      std::set<std::string> used;
      for (const auto& kv : out.keyOfParam)
         used.insert(kv.second);
      for (const auto& k : n.keys)
         if (!used.count(k.first))
            out.plainKeys.insert(k.first);
      // Remember the key on the probe's sticky record too.
      for (const auto& kv : out.keyOfParam)
      {
         Modulation::Instance().SetKnownKey(n.index, kv.first, kv.second);
         if (const ParamRef* k = Modulation::Instance().KnownParam(n.index, kv.first))
            if (!k->enumOptions.empty())
               out.optionsOfKey[kv.second] = k->enumOptions;
      }
   }

   void Tier1(Node& n, GraphNode& gn)
   {
      AddrCollector ac;
      gn.node->VisitParams(ac);
      n.keys = ac.keys;
      std::set<std::string> taken;
      for (const ParamRef& r : Modulation::Instance().FrameParams())
      {
         if (r.nodeIndex != n.index)
            continue;
         n.join.registered++;
         auto it = r.srcAddr != nullptr ? ac.keyOfAddr.find(r.srcAddr) : ac.keyOfAddr.end();
         if (it != ac.keyOfAddr.end() && !taken.count(it->second))
         {
            taken.insert(it->second);
            n.join.keyOfParam[r.paramIndex] = it->second;
            n.join.paramOfKey[it->second] = r.paramIndex;
         }
         else if (!n.join.keyOfParam.count(r.paramIndex))
         {
            n.label[r.paramIndex] = r.name;
            n.range[r.paramIndex] = { r.minValue, r.maxValue };
            if (r.isEnum || r.isBool)
               n.whole.insert(r.paramIndex);
            if (r.value != nullptr)
               n.baseline[r.paramIndex] = *r.value;
         }
      }
      // A param that ended up matched on a later ref is not unmatched.
      for (auto it = n.label.begin(); it != n.label.end();)
         it = n.join.keyOfParam.count(it->first) ? n.label.erase(it) : std::next(it);
      if (n.label.empty() || mTier1Only)
      {
         Finish(n);
         return;
      }
      // First the keys whose value a leftover control shows now, then the other whole numbers: a menu that leaves
      // some choices out shows a place in the menu, not the saved number. A menu or a switch never follows a decimal.
      ValueCollector vc;
      gn.node->VisitParams(vc);
      std::vector<std::string> later;
      for (const auto& k : n.keys)
      {
         if (taken.count(k.first))
            continue;
         bool shown = false;
         for (const auto& b : n.baseline)
            shown = shown || (n.label.count(b.first) && (k.second != 'f' || !n.whole.count(b.first)) &&
                              std::fabs((double)b.second - vc.of[k.first]) < 1e-3);
         if (shown)
            n.queue.push_back(k.first);
         else if (k.second == 'i' && !n.whole.empty())
            later.push_back(k.first);
      }
      n.queue.insert(n.queue.end(), later.begin(), later.end());
      Apply(n, gn);
   }

   // Perturb the next candidate key, or finish.
   void Apply(Node& n, GraphNode& gn)
   {
      if (n.next >= n.queue.size())
      {
         Finish(n);
         return;
      }
      n.trying = n.queue[n.next++];
      n.perturb = KeyPerturber();
      n.perturb.key = n.trying;
      n.perturb.attempt = n.attempt[n.trying];
      gn.node->VisitParams(n.perturb);
      n.applied = n.perturb.hit;
   }

   void Tier2(Node& n, GraphNode& gn)
   {
      if (n.applied)
      {
         // Which unmatched control followed the change?
         int found = -1, count = 0;
         for (const ParamRef& r : Modulation::Instance().FrameParams())
         {
            if (r.nodeIndex != n.index || !n.label.count(r.paramIndex) || r.value == nullptr)
               continue;
            const float base = n.baseline[r.paramIndex];
            const float v = *r.value;
            const bool moved = std::fabs(v - base) > 1e-4f;
            const bool followed = n.perturb.kind == 'f' ? std::fabs(v - (float)n.perturb.now) < 1e-3f
                                                        : std::lround(v) == std::lround(n.perturb.now);
            if (moved && followed)
            {
               found = r.paramIndex;
               count++;
            }
         }
         n.perturb.mode = 1;
         gn.node->VisitParams(n.perturb); // put it back
         if (count == 1)
         {
            n.join.keyOfParam[found] = n.trying;
            n.join.paramOfKey[n.trying] = found;
            n.label.erase(found);
            n.baseline.erase(found);
            n.range.erase(found);
         }
         else if (count == 0 && n.attempt[n.trying] < 2)
         {
            // The widget may have clamped the value away; try the next candidate.
            n.attempt[n.trying]++;
            n.queue.push_back(n.trying);
         }
      }
      if (n.label.empty())
      {
         Finish(n);
         return;
      }
      Apply(n, gn);
   }
};

// Fills a type's per-key control table from the join and the sticky ParamRef records of
// the drawn probe node `nodeIndex`. Options come from KnownParam (FrameParams drops them).
static void AttachControls(PatchSchema::TypeSchema& ts, int nodeIndex)
{
   auto it = gParamJoin.find(ts.name);
   ts.controls.clear();
   ts.controlsKnown = it != gParamJoin.end() && it->second.done;
   if (!ts.controlsKnown)
      return;
   for (const auto& kv : it->second.keyOfParam)
   {
      const ParamRef* k = Modulation::Instance().KnownParam(nodeIndex, kv.first);
      if (k == nullptr)
         continue;
      PatchSchema::ControlInfo c;
      c.key = kv.second;
      c.label = k->name.empty() ? kv.second : k->name;
      c.index = kv.first;
      c.hasRange = true;
      c.minValue = k->minValue;
      c.maxValue = k->maxValue;
      c.step = k->step;
      c.isEnum = k->isEnum;
      c.isBool = k->isBool;
      c.options = k->enumOptions;
      ts.controls.push_back(std::move(c));
   }
   ts.actions.clear();
   for (const std::string& b : it->second.buttons)
      ts.actions.push_back({ b, PatchSchema::ClassifyAction(b) });
}

// The running app never probes node types, so its key join is empty and `explain` could not name
// a control or a dropdown option. Fill it from the nodes already on the canvas, address match only.
void JoinLiveTier1()
{
   std::vector<std::pair<std::string, int>> live;
   std::set<std::string> seen;
   for (GraphNode& gn : gNodes)
      if (!gParamJoin[gn.typeName].done && seen.insert(gn.typeName).second)
         live.push_back({ gn.typeName, gn.index });
   if (live.empty())
      return;
   ParamKeyJoiner joiner;
   joiner.SetTier1Only(true);
   joiner.Begin(live);
   joiner.Step();
}

// The files are open: a render never asks for them again, so their decoded copies go back to the Mac before the frames.
static void DropDecodedFiles()
{
   AssetCaches::ClearAll();
#if defined(__APPLE__)
   malloc_zone_pressure_relief(nullptr, 0);
#endif
}

// A job list: the decoded files (models, pictures) the next patch opens again stay, up to this much of them.
static constexpr size_t kWarmFileBytes = 300u << 20;
static std::vector<std::string> FilesOf(Patch::Data data, const std::string& patch)
{
   std::vector<std::string> files;
   if (const size_t slash = patch.find_last_of("/\\"); slash != std::string::npos)
      MediaCollect::ResolveRelative(data, patch.substr(0, slash)); // the names the caches know them by
   for (const Patch::NodeRecord& n : data.nodes)
      for (const auto& p : n.params)
         if (p.first.rfind("s ", 0) == 0 && p.second.find_first_of("/\\") != std::string::npos)
            files.push_back(p.second);
   return files;
}

int RunHeadlessPack(const Headless::Job& job)
{
   Headless::Status st;
   st.mode = "pack";
   st.patch = job.patch;
   const auto say = [&](const char* code, const std::string& why)
   {
      st.errors.push_back({ code, why, 0, -1 });
      return Headless::Emit(job, st);
   };
   Patch::Data data;
   std::string err;
   if (!Patch::Read(job.patch, data, err))
      return say("E_LOAD", err);
   std::string folder = job.out;
   while (folder.size() > 1 && (folder.back() == '/' || folder.back() == '\\'))
      folder.pop_back();
   const std::filesystem::path from = AppPaths::FsPath(job.patch);
   const std::filesystem::path to = AppPaths::FsPath(folder) / from.filename();
   std::error_code ec;
   std::filesystem::create_directories(AppPaths::FsPath(folder), ec);
   if (std::filesystem::equivalent(from, to, ec))
      return say("E_USAGE", "the folder is the one the patch is already in: pack into another");
   const Patch::Data asWritten = data;
   MediaCollect::ResolveRelative(data, from.parent_path().u8string());
   const std::vector<MediaCollect::Item> items = MediaCollect::Plan(data, MediaCollect::MediaDirFor(job.patch));
   std::string files;
   for (const MediaCollect::Item& item : items)
   {
      const int node = item.node >= 0 && item.node < (int)data.nodes.size() ? data.nodes[(size_t)item.node].index : -1;
      if (item.state == MediaCollect::State::Missing)
         st.errors.push_back({ "E_MISSING_FILE", "not on this disk: " + item.source, 0, node });
      else if (item.state == MediaCollect::State::Copy)
         files += (files.empty() ? "\"" : ",\"") + Headless::JsonEscape(item.dest) + "\"";
   }
   if (!st.errors.empty())
      return Headless::Emit(job, st);   // a folder that would render something else is worse than none
   int copied = 0;
   if (!MediaCollect::CopyAll(items, folder, copied, err))
      return say("E_RENDER", "could not copy " + err);
   // The patch's own text with only the file names changed: names, menu words and comments stay as they were typed.
   std::vector<std::string> lines;
   {
      std::ifstream in(from, std::ios::binary);
      for (std::string line; std::getline(in, line);)
         lines.push_back(line);
   }
   for (size_t n = 0; n < data.nodes.size(); n++)
      for (size_t p = 0; p < data.nodes[n].params.size(); p++)
      {
         const auto& now = data.nodes[n].params[p];
         if (now.second == asWritten.nodes[n].params[p].second)
            continue;
         const int at = p < data.nodes[n].paramLines.size() ? data.nodes[n].paramLines[p] - 1 : -1;
         if (at < 0 || at >= (int)lines.size())
            return say("E_LOAD", "cannot find where the patch names " + asWritten.nodes[n].params[p].second);
         lines[(size_t)at] = "  " + now.first + " " + now.second;
      }
   {
      std::ofstream out(to, std::ios::binary | std::ios::trunc);
      for (const std::string& line : lines)
         out << line << "\n";
      out.close();
      if (!out)
         return say("E_RENDER", "could not write " + to.u8string());
   }
   // What a folder cannot carry: the other machine needs these installed.
   std::set<std::string> needs;
   for (const Patch::NodeRecord& n : data.nodes)
      for (const auto& p : n.params)
         if ((p.first == "s fontName" || p.first == "s font" || p.first == "s plugin_name") && !p.second.empty())
            needs.insert((p.first == "s plugin_name" ? "plugin " : "font ") + p.second);
   std::string list;
   for (const std::string& n : needs)
      list += (list.empty() ? "\"" : ",\"") + Headless::JsonEscape(n) + "\"";
   st.ok = true;
   st.out = to.u8string();
   st.files.push_back(st.out);
   st.extraJson.push_back("\"copied\":" + std::to_string(copied) + ",\"media\":[" + files + "],\"needs_installed\":[" + list + "]");
   return Headless::Emit(job, st);
}

// The run-up to a later start is cooked frame by frame, and never seen. INFINITE_RUNUP_DRAFT=1 (a resumed movie)
// lets the path tracer skip those pictures; leave it off when a trail or feedback node reads them.
static bool RunupDraft()
{
   static const bool sOn = std::getenv("INFINITE_RUNUP_DRAFT") != nullptr;
   return sOn;
}

// A take's first audio blocks start every node from its last pushed parameters. Those came from
// the wall-clock frame that cooked before the take (a modulator read at an arbitrary transport time),
// so two renders began from slightly different values and the smoothers carried the difference for
// a while. Cook one frame at the take's own start time, then re-prepare, so the starting state
// depends on the patch and the start time only.
static void PrimeOfflineStart(int& frameId, double startSeconds)
{
   ++frameId;
   Transport::Instance().SetOfflineVideoTime(startSeconds);
   ApplyModulationAndPalette(frameId);
   ArrangeSeekVideoSampleSources(Transport::Instance().Beats());
   for (GraphNode& gn : gNodes)
      if (!gn.node->bypassed)
         gn.node->CookIfNeeded(frameId);
   // Generate Samples makes its sound on a worker thread; a take that started without it would be silent.
   for (GraphNode& gn : gNodes)
      if (auto* gen = dynamic_cast<GenerateSamplesNode*>(gn.node.get()))
         for (int i = 0; i < 6000 && gen->GetState() == GenerateSamplesNode::State::Generating; i++)
         {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            gen->Poll();
         }
   ForceAudioRepare();
   RebuildAudioTopology();
}

// A node whose code does not compile produces nothing (Field) or keeps playing a fallback (Formula keeps
// its last program, Equation its last formula), so without this check --validate said ok and --frame
// blamed the Output's cable (re-survey D.md, P4). One error per node, citing the node's code line
// (`s code` for Field nodes, `s formula` for Formula and Equation) or its `node` line when the code is a
// default. E_FIELD_COMPILE for Field code, E_FORMULA_COMPILE for a formula.
static const char* CodeKeyOf(const Patch::NodeRecord& rec)
{
   for (const auto& kv : rec.params)
      if (kv.first == "s code" || kv.first == "s formula" || kv.first == "s stImage")
         return kv.first == "s code" ? "s code" : kv.first == "s formula" ? "s formula" : "s stImage";
   return nullptr;
}

static Headless::Issue CodeCompileIssue(const Patch::NodeRecord* rec, int node, const std::string& type,
                                        const std::string& error)
{
   const char* key = rec != nullptr ? CodeKeyOf(*rec) : nullptr;
   const bool formula = key != nullptr ? std::string(key) == "s formula" : (type == "Formula" || type == "Equation");
   const bool sketch = type == "Sketch" || type == "Sketch 3D";
   const bool glsl = type == "Shadertoy";
   Headless::Issue is;
   is.code = glsl ? "E_GLSL_COMPILE" : sketch ? "E_SKETCH_COMPILE" : formula ? "E_FORMULA_COMPILE" : "E_FIELD_COMPILE";
   is.node = node;
   is.message = type + " node " + std::to_string(node) +
                (glsl ? ": its shader does not compile: " : sketch ? ": its script does not compile: " :
                 formula ? ": its formula does not compile: " : ": its Field code does not compile: ") +
                NodeIssues::FirstLine(error);
   is.hint = glsl ? "fix the pass named in the error; the line number counts from the top of that pass, and `code docs glsl` lists what the preamble defines"
             : sketch ? "fix the script on the node's `s code` line; the last working picture stays until it compiles, and `code docs sketch` lists the API"
             : formula ? "fix the node's `s formula` line; a formula that does not compile never reaches the output"
                       : "fix the kernel on the node's `s code` line; a Field node whose code does not compile produces nothing";
   if (rec != nullptr)
   {
      is.line = rec->line;
      for (size_t i = 0; i < rec->params.size(); i++)
         if (key != nullptr && rec->params[i].first == key && i < rec->paramLines.size())
            is.line = rec->paramLines[i];
   }
   return is;
}

// --validate does not load the patch, so each node that carries code is built off-canvas the way the
// load builds it (LoadParams, then ReloadDerivedState runs the node's own Apply) and asked for its error.
// Same compile as the render, so the two can never disagree.
static void CheckFieldCode(const Patch::Data& data, std::vector<Headless::Issue>& errors)
{
   for (const Patch::NodeRecord& rec : data.nodes)
   {
      if (CodeKeyOf(rec) == nullptr)
         continue;
      std::unique_ptr<INode> node { NodeFactory::Instance().MakeNode(rec.typeName) };
      if (!node)
         continue;
      Patch::LoadParams(node.get(), rec.params);
      ReloadDerivedState(node.get());
      if (auto* sketch = dynamic_cast<SketchNode*>(node.get()))
         sketch->Apply();
      else if (auto* sketch3d = dynamic_cast<Sketch3DNode*>(node.get()))
         sketch3d->Apply();
      const std::string err = node->CodeError();
      if (!err.empty())
         errors.push_back(CodeCompileIssue(&rec, rec.index, rec.typeName, err));
   }
}

// The loaded graph's version of CheckFieldCode, for --frame / --render / --explain / --audio-summary.
static void CheckLiveFieldCode(const Patch::Data& file, std::vector<Headless::Issue>& errors)
{
   for (GraphNode& g : gNodes)
   {
      const std::string err = g.node ? g.node->CodeError() : std::string();
      if (err.empty())
         continue;
      const Patch::NodeRecord* rec = nullptr;
      for (const Patch::NodeRecord& r : file.nodes)
         if (r.index == g.index && r.typeName == g.typeName)
            rec = &r;
      errors.push_back(CodeCompileIssue(rec, g.index, g.typeName, err));
   }
}

// `expr` and `glob` lines are evaluated every frame and a bad one silently keeps the parameter where it
// was, so --validate compiles each one against exactly the names the frame loop binds: the target node's
// own parameter names plus `lo`/`hi` (CookFrame.cpp), every `glob` for an `expr`, only the globs above it
// for a `glob` (ExprGlobals::EvaluateAll). `siblingsOf(nodeIndex, names)` fills the node's parameter
// names, false when the node is unknown (already reported as a dangling reference, so skipped here).
static void CheckExpressions(const Patch::Data& data,
                             const std::function<bool(int, std::map<std::string, float>&)>& siblingsOf,
                             std::vector<Headless::Issue>& errors)
{
   std::map<std::string, float> globals;
   for (const Patch::GlobalRecord& g : data.globals)
   {
      std::string err;
      if (!g.expr.empty() && !Expression::Check(g.expr, &globals, nullptr, err))
         errors.push_back({ "E_EXPR_COMPILE", "glob " + g.name + " does not compile: " + NodeIssues::FirstLine(err), g.line, -1,
                            "a glob can use t, builtins and the globs declared above it" });
      globals[g.name] = 0.0f;
   }
   for (const Patch::ExprRecord& e : data.expressions)
   {
      std::map<std::string, float> siblings;
      if (!siblingsOf(e.dstIndex, siblings))
         continue;
      siblings["lo"] = 0.0f;
      siblings["hi"] = 0.0f;
      std::string err;
      if (!Expression::Check(e.text, &siblings, &globals, err))
         errors.push_back({ "E_EXPR_COMPILE", "expr on node " + std::to_string(e.dstIndex) + " does not compile: " + NodeIssues::FirstLine(err),
                            e.line, e.dstIndex, "an expr can use t, lo, hi, builtins, the node's own parameter names and any glob" });
   }
}

// Parameter names of a node index, from the ParamRefs the draw pass registered (what CookFrame binds).
static void ParamNamesOfNode(int nodeIndex, std::map<std::string, float>& names)
{
   for (const ParamRef& r : Modulation::Instance().FrameParams())
      if (r.nodeIndex == nodeIndex)
         names[r.name] = 0.0f;
}

// A job after the first in one process starts where the first one did: clock held offline at 0 and
// spawn counters at 1. Without it, a seedless or beat-synced patch renders from wherever the previous
// job left the transport, and the same file differs by its place in a batch.
// The learned movement statistics (Drift, Moves and the other green nodes read them) as they were before the
// first job: each job learns into them while it plays, so later jobs start from this copy, not from what the
// jobs before them taught.
static MovementStats::Engine& StatsAtStart()
{
   static MovementStats::Engine sCopy = MovementStats::Live();
   return sCopy;
}

static void ResetForNextJob()
{
   SpawnSeed::ResetAll();
   gNextNodeUid = 1; // a uid-less patch's nodes get the same uids in every job (Drift seeds its walk from them)
   MovementStats::Live() = StatsAtStart();
   Transport::Instance().SetOfflineMode(true, gHeadlessAudioRate);
   Transport::Instance().Seek(0.0);
   Transport::Instance().SetOfflineVideoTime(0.0);
}

// What the headless job was doing, for the crash hook: a fatal signal prints one status line (E_CRASH) and a
// demangled backtrace instead of dying silently, so an agent sees which stage and which code fell over.
static char sCrashPatch[512] = "";
static char sCrashStage[160] = "starting";
static void NoteCrashPatch(const std::string& patch)
{
   std::snprintf(sCrashPatch, sizeof(sCrashPatch), "%s", patch.c_str());
}
#ifndef _WIN32
static void HeadlessCrashHook(int sig)
{
   char line[1024];
   const int n = std::snprintf(line, sizeof(line),
                               "\n{\"ok\":false,\"mode\":\"crash\",\"patch\":\"%s\",\"errors\":[{\"code\":\"E_CRASH\",\"message\":\"signal %d while %s\","
                               "\"hint\":\"the backtrace is on stderr; the innermost Infinite frame names the node or renderer\"}]}\n",
                               sCrashPatch, sig, sCrashStage);
   if (n > 0)
      (void)!write(STDOUT_FILENO, line, std::min<size_t>((size_t)n, sizeof(line) - 1));
   // The process is dying anyway; demangling is worth its small risk here.
   void* frames[48];
   const int count = backtrace(frames, 48);
   char** syms = backtrace_symbols(frames, count);
   (void)!write(STDERR_FILENO, "Infinite headless crash backtrace:\n", 35);
   for (int i = 1; syms != nullptr && i < count; i++)
   {
      // macOS: "3   Infinite   0x0000 _ZN3Foo3barEv + 12"; Linux: "path(_ZN3Foo3barEv+0x12) [0x...]".
      std::string s = syms[i], name;
      size_t b = s.find(" _Z"), e = std::string::npos;
      if (b != std::string::npos) { b++; e = s.find(' ', b); }
      else if ((b = s.find("(_Z")) != std::string::npos) { b++; e = s.find('+', b); }
      if (b != std::string::npos)
      {
         int status = 0;
         char* d = abi::__cxa_demangle(s.substr(b, e == std::string::npos ? std::string::npos : e - b).c_str(), nullptr, nullptr, &status);
         if (status == 0 && d != nullptr)
            s = s.substr(0, b) + d + (e == std::string::npos ? "" : s.substr(e));
         std::free(d);
      }
      s += "\n";
      (void)!write(STDERR_FILENO, s.c_str(), s.size());
   }
   // A headless run must end here: returning from the handler would let a sent or async
   // signal resume a half-dead render that never exits. Default action = die with the signal.
   std::signal(sig, SIG_DFL);
   raise(sig);
}
#endif

// `infinite serve`: the patch stays open with no window and answers the same calls the window does. Called every
// frame; false once it is over. Each change is written to a log before it runs, so a crash loses nothing: `--replay`
// runs the log again and stops at the call that failed.
static bool ServeSession(const Headless::Job& job, Headless::Status& status)
{
   using nlohmann::json;
   static bool sStarted = false, sQuit = false;
   static std::string sLogPath;
   static std::ofstream sLog;
   static double sLast = 0.0;
   const auto note = [](const std::string& method, const json& params)
   {
      sLog << json{ { "method", method }, { "params", params } }.dump(-1, ' ', false, json::error_handler_t::replace) << "\n";
      sLog.flush();
   };
   const double now = glfwGetTime();
   if (!sStarted)
   {
      sStarted = true;
      sLast = now;
      json replayed = nullptr;
      std::vector<json> calls;
      if (!job.replay.empty())
      {
         std::ifstream in(AppPaths::FsPath(job.replay));
         for (std::string line; std::getline(in, line);)
            if (json c = json::parse(line, nullptr, false); c.is_object() && c.contains("method"))
               calls.push_back(std::move(c));
      }
      const std::string dir = AppPaths::AppSupportDir() + "/sessions";
      std::error_code ec;
      std::filesystem::create_directories(AppPaths::FsPath(dir), ec);
      sLogPath = dir + "/" + std::to_string(ProcessTree::Self()) + ".jsonl";
      sLog.open(AppPaths::FsPath(sLogPath), std::ios::binary | std::ios::trunc);
      sLog << json{ { "patch", job.patch } }.dump() << "\n";
      if (!job.replay.empty())
      {
         int done = 0;
         replayed = { { "of", calls.size() } };
         for (const json& c : calls)
         {
            json result;
            std::string error;
            bool ok = false;
            const std::string method = c.value("method", std::string());
            const json params = c.value("params", json::object());
            try { ok = HandleRpcCommand(method, params, result, error) && error.empty(); }
            catch (const std::exception& e) { error = e.what(); }
            if (!ok)
            {
               replayed["stopped_at"] = { { "call", done }, { "method", method }, { "error", error } };
               break;
            }
            note(method, params);
            done++;
         }
         replayed["done"] = done;
      }
      RemoteControl::StartSession(job.patch);
      if (RemoteControl::Port() == 0)
      {
         status.errors.push_back({ "E_SERVE", "could not open a local port", 0, -1 });
         return false;
      }
      json hello = { { "ok", true }, { "session", ProcessTree::Self() }, { "port", RemoteControl::Port() }, { "patch", job.patch }, { "log", sLogPath },
                     { "use", "INFINITE_SESSION=" + std::to_string(ProcessTree::Self()) + " infinite <command>" } };
      if (!replayed.is_null())
         hello["replayed"] = replayed;
      printf("%s\n", hello.dump().c_str());
      fflush(stdout);
   }
   // Nothing to draw between requests: wait for one instead of spinning the graphics chip.
   const bool busy = gOfflineRender.active || now - sLast < 0.25;
   RemoteControl::WaitPending(busy ? 1 : 200);
   RemoteControl::DrainPending([&](const std::string& method, const json& params, json& result, std::string& error)
   {
      sLast = glfwGetTime();
      if (method == "quit")
      {
         sQuit = true;
         result = json::object();
         return true;
      }
      const app::api::Command* c = app::api::Find(method);
      if (c == nullptr || c->edits)
         note(method, params);
      return HandleRpcCommand(method, params, result, error);
   });
   if (sQuit)
   {
      sLog.close();
      std::error_code ec;
      std::filesystem::remove(AppPaths::FsPath(sLogPath), ec);
      return false;
   }
   return glfwGetTime() - sLast < job.idleSec || gOfflineRender.active;
}

void HeadlessTick(int& frameId, GLFWwindow* window)
{
   enum class Phase { Warm, Running, Frames, NodeRender, Audio, TimelineRender, Done };
   static uint64_t sTimelineJobId = 0; // --render --timeline: the export-queue job this run waits on
   static Platform::RecorderHandle* sNodeRec = nullptr; // --render --node: the encoder, opened on the first frame
   static int sNodeRecW = 0, sNodeRecH = 0;
   static int sNodeStartFrame = 0, sNodeEndFrame = 0;
   static Phase sPhase = Phase::Warm;
   static int sTicks = 0;
   static int sPass = 0;                    // --frame --repeat: which pass is running (0-based)
   static double sWall = -1.0;
   static Headless::Status sStatus;
   static OutputNode* sOut = nullptr;
   static INode* sTap = nullptr;            // the node whose image --frame / --frames-dir reads (an Output, or --node)
   static int sTapOutput = 0;
   static std::vector<double> sTimes;       // --frame: the requested times; --frames-dir: start + i/fps
   static int sOutIndex = -1;
   static size_t sNextTime = 0;
   static int sNextFrame = 0;
   static std::string sFrameStats;          // --frame: one JSON object per exported frame
   static ContactSheet::Builder sSheet;     // --frame --contact-sheet
   static std::unique_ptr<PngSequenceWriter> sPngWriter; // --frames-dir: zlib off the GL thread
   // --audio-summary
   static std::unique_ptr<AudioSummary::Analyzer> sAnalyzer;
   static AudioFileWriter sSummaryWav;
   static AudioCaptureRing* sSinkRing = nullptr; // one sink picked with --output; null = the device mix
   static std::string sAudioSource;              // JSON describing what was measured
   static double sAudioSeconds = 0.0;
   static long long sAudioTotal = 0, sAudioDone = 0, sAudioStep = 0;
   // The graph's output latency after PDC, latched before the first block:
   // that many leading samples are rendered but not reported, and that many
   // more are rendered at the end, the same shift an export take applies
   // (OutputNode::LatchOfflineLatency). -1 = not latched yet.
   static long long sAudioLatency = -1;
   // --stems / --notes (R471 7.5)
   struct StemTap
   {
      std::string file;
      int nodeIndex = 0;
   };
   struct SchedEvent
   {
      long long sample = 0;
      NoteEvent ev;
      NoteEventQueue* queue = nullptr;
   };
   static std::vector<AudioEngine::OfflineTap> sTaps;
   static std::vector<StemTap> sStemInfo;
   static std::vector<SchedEvent> sSched;
   static size_t sSchedNext = 0;
   static int sNoteTag = 0; // NoteEvent::source for injected notes: any stable address
   static std::string sNotesJson;
   static int sPrepTicks = 0;
   struct BatchJob
   {
      std::string patch, out, wav;
      std::vector<std::string> options; // --frame: the line's own <key>=<value> columns
   };
   static std::vector<BatchJob> sBatch; // --batch: the jobs after the first, read when the first one is done
   static size_t sBatchNext = 0;
   static bool sBatchRead = false;
   static std::streamoff sBatchOffset = 0; // --serve: where the last read of the list stopped (whole lines only)
   static bool sServeQuit = false;         // --serve: a "quit" line was read
   static double sServeIdleSince = -1.0;   // --serve: when the list last ran dry
   static bool sSidecarWritten = false;    // --frame --batch: this job's <out>.json is out (the finish tick can repeat)
   // --batch: one job per line, "patch<TAB>out[<TAB>out.wav]"; false when the list cannot be opened.
   // Reads from where the last call stopped; a last line without its newline is left for the next read
   // (a writer may be half way through it).
   auto readBatch = [&]() -> bool
   {
      std::ifstream in(gHeadlessJob.batch, std::ios::binary);
      if (!in)
         return false;
      in.seekg(0, std::ios::end);
      const std::streamoff size = in.tellg();
      if (size < sBatchOffset)
         sBatchOffset = 0; // the list was rewritten from scratch
      in.seekg(sBatchOffset);
      std::string chunk((size_t)(size - sBatchOffset), '\0');
      in.read(chunk.data(), (std::streamsize)chunk.size());
      const size_t lastNl = chunk.rfind('\n');
      if (lastNl == std::string::npos)
         return true;
      sBatchOffset += (std::streamoff)(lastNl + 1);
      std::istringstream lines(chunk.substr(0, lastNl + 1));
      for (std::string line; std::getline(lines, line);)
      {
         if (!line.empty() && line.back() == '\r')
            line.pop_back();
         std::vector<std::string> col;
         for (size_t a = 0, b; a <= line.size(); a = b + 1)
         {
            b = std::min(line.find('\t', a), line.size());
            col.push_back(line.substr(a, b - a));
         }
         if (col.size() == 1 && col[0] == "quit")
            sServeQuit = true;
         else if (col.size() >= 2 && !col[0].empty() && !col[1].empty())
         {
            // Relative paths in the list mean the caller's cwd, not the bundle Cocoa moved us into.
            auto pin = [&](const std::string& p)
            {
               if (p.empty() || gHeadlessJob.cwd.empty() || std::filesystem::path(p).is_absolute())
                  return p;
               return (std::filesystem::path(gHeadlessJob.cwd) / p).lexically_normal().string() + (p.back() == '/' ? "/" : "");
            };
            if (gHeadlessJob.mode == Headless::Mode::Frame)
            {
               BatchJob line { pin(col[0]), pin(col[1]), std::string(), {} };
               for (size_t i = 2; i < col.size(); i++)
                  if (!col[i].empty())
                     line.options.push_back(col[i]);
               sBatch.push_back(std::move(line));
            }
            else
               sBatch.push_back({ pin(col[0]), pin(col[1]), pin(col.size() > 2 ? col[2] : std::string()), {} });
         }
      }
      return true;
   };

   const Headless::Job& job = gHeadlessJob;
   static Headless::Job sBaseJob; // --batch: the command line's job, which every line starts from
   static int sBatchFailed = 0;   // lines that ended in an error (their <out>.json says which)
   if (sPhase == Phase::Done || !HeadlessJobActive() || job.mode == Headless::Mode::Version ||
       glfwWindowShouldClose(window))
      return;
   {
      static const char* kPhaseNames[] = { "warming up", "running", "rendering frames", "rendering the node", "measuring audio",
                                           "rendering the timeline", "finishing" };
      std::snprintf(sCrashStage, sizeof(sCrashStage), "%s", kPhaseNames[(int)sPhase]);
   }
   if (sWall < 0.0)
   {
      NoteCrashPatch(job.patch);
      sBaseJob = job;
      rhi::gKeepEngines = job.mode == Headless::Mode::Frame && (!job.batch.empty() || job.repeat > 1);
#ifndef _WIN32
      Platform::gCrashHook = HeadlessCrashHook;
#endif
      sWall = glfwGetTime();
      sStatus.mode = job.mode == Headless::Mode::Render     ? "render"
                     : job.mode == Headless::Mode::Describe ? "describe"
                     : job.mode == Headless::Mode::Validate ? "validate"
                     : job.mode == Headless::Mode::Canonicalize ? "canonicalize"
                     : job.mode == Headless::Mode::Explain ? "explain"
                     : job.mode == Headless::Mode::Edit ? "edit"
                     : job.mode == Headless::Mode::AudioSummary ? "audio-summary"
                     : job.mode == Headless::Mode::Frames ? "frames"
                                                            : "frame";
      sStatus.warnings = gHeadlessPreWarnings;
      sStatus.patch = job.patch;
      sStatus.out = job.out;
      sStatus.fps = job.fps;
      if (!job.serve) // a warm session lives until "quit" or idle; --timeout is checked per job below
         StartHeadlessWatchdog(job, sStatus);
   }
   static double sJobWall = -1.0; // --batch: when the current job started (the session's own start is sWall)
   // --frame --batch: what a job leaves next to its pictures.
   auto writeSidecar = [](const std::string& out, const std::string& body)
   {
      std::string p = out;
      while (p.size() > 1 && p.back() == '/')
         p.pop_back();
      if (FILE* f = std::fopen((p + ".json").c_str(), "wb"))
      {
         std::fwrite(body.data(), 1, body.size(), f);
         std::fclose(f);
      }
   };
   auto errorList = [](const std::vector<Headless::Issue>& errors)
   {
      std::string s;
      for (const Headless::Issue& e : errors)
         s += std::string(s.empty() ? "" : ",") + "{\"code\":\"" + e.code + "\",\"message\":\"" + Headless::JsonEscape(e.message) + "\"}";
      return "[" + s + "]";
   };
   // The job cannot go on. One line of a film's list takes its errors to its own <out>.json and the next line
   // runs; anything else ends the process. The first job is the command line's own, so it still ends it.
   auto giveUp = [&]()
   {
      if (job.mode == Headless::Mode::Frame && sBatchRead && !sSidecarWritten)
      {
         sSidecarWritten = true;
         sBatchFailed++;
         writeSidecar(job.out, "{\"ok\":false,\"patch\":\"" + Headless::JsonEscape(job.patch) + "\",\"frame_stats\":[" + sFrameStats +
                                  "],\"errors\":" + errorList(sStatus.errors) + "}\n");
         sStatus.errors.clear();
         sTimes.clear();
         sNextTime = 0;
         sJobWall = glfwGetTime();
         HeadlessJobBegins();
         sPhase = Phase::Frames; // with nothing left to draw: the next tick takes the next line
         return;
      }
      sPhase = Phase::Done;
      HeadlessFinish(window, sStatus, sWall);
   };
   auto fail = [&](const char* code, const std::string& msg, int node = -1)
   {
      sStatus.errors.push_back({ code, msg, 0, node });
      giveUp();
   };

   if (sJobWall < 0.0)
      sJobWall = sWall;
   if (glfwGetTime() - sJobWall > job.timeoutSec && sServeIdleSince < 0.0)
   {
      if (gOfflineRender.active && gOfflineRender.node != nullptr)
         gOfflineRender.node->RequestFinishOfflineRender(true);
      if (sTimelineJobId != 0)
         ArrangeRenderCancelActive();
      fail("E_TIMEOUT", "job exceeded --timeout " + std::to_string((int)job.timeoutSec) + " s");
      return;
   }
   // Test hook for the watchdog: this tick never returns.
   static const bool sHangTick = getenv("INFINITE_HEADLESS_TEST_HANG_TICK") != nullptr;
   while (sHangTick)
      std::this_thread::sleep_for(std::chrono::seconds(1));

   // Frame jobs hold the clock at zero from the first tick: the probe/load ticks and the warm-up cook the
   // graph too, and a wall-clock frame in a history node (Time Machine ring, Trails) makes two renders differ.
   StatsAtStart(); // copy taken on the first tick, before any job has played
   const bool videoJob = job.mode == Headless::Mode::Frame || job.mode == Headless::Mode::Frames;
   static bool sClockHeld = false;
   if (videoJob && !sClockHeld)
   {
      sClockHeld = true;
      Transport::Instance().SetOfflineMode(true, gHeadlessAudioRate);
      Transport::Instance().SetOfflineVideoTime(0.0);
   }

   // The probe draws default nodes, never the patch; before a later start, loading cooks moment 0, which is not asked for.
   const bool loadDraft = videoJob && sPhase == Phase::Warm && RunupDraft() && job.start > 0.0;
   Transport::Instance().SetOfflineDraft(gHeadlessNeedProbe || loadDraft);
   if (gHeadlessNeedProbe)
   {
      // The file names controls (`mod 5 radius ...`) or dropdown options (`i shapeType Star`).
      // Both only exist once a node of each type has been drawn, so draw one of each, join
      // them to their saved keys, resolve the patch, and only then load it.
      static std::vector<std::pair<std::string, int>> sPr;
      static ParamKeyJoiner sPrJoin;
      static bool sPrBegun = false;
      static int sPrTicks = 0;
      const int t = ++sPrTicks;
      if (t == 1)
      {
         std::set<std::string> types;
         for (const Patch::NodeRecord& n : gHeadlessPatch.nodes)
            types.insert(n.typeName);
         if (job.mode == Headless::Mode::Edit && !job.calls.empty())
         {
            // Also probe types added by the edit batch so `mod` and `expr` can resolve
            // their control keys in the same headless batch without waiting for a UI frame.
            std::ifstream in(job.calls, std::ios::binary);
            std::stringstream buf;
            buf << in.rdbuf();
            nlohmann::json calls = nlohmann::json::parse(buf.str(), nullptr, false);
            if (calls.is_object() && calls.contains("calls"))
               calls = calls["calls"];
            else if (calls.is_object())
               calls = nlohmann::json::array({ calls });
            if (calls.is_array())
            {
               auto squash = [](const std::string& s)
               {
                  std::string o;
                  for (char c : s)
                     if (c != ' ' && c != '_' && c != '-')
                        o.push_back((char)std::tolower((unsigned char)c));
                  return o;
               };
               const NodeFactory& f = NodeFactory::Instance();
               auto addLoose = [&](const std::string& raw)
               {
                  if (raw.empty())
                     return;
                  const std::string want = squash(raw);
                  for (const std::string& cat : f.GetCategories())
                     for (const std::string& n : f.GetNodesInCategory(cat))
                        if (n == raw || squash(n) == want || squash(cat + n) == want)
                        {
                           types.insert(n);
                           return;
                        }
               };
               for (const auto& c : calls)
               {
                  if (!c.is_object())
                     continue;
                  // Wrong-typed fields are the batch's to refuse (E_EDIT); here they just add nothing to probe.
                  auto text = [](const nlohmann::json& o, const char* k) { return o.contains(k) && o[k].is_string() ? o[k].get<std::string>() : std::string(); };
                  const std::string m = text(c, "method");
                  const auto& p = c.contains("params") && c["params"].is_object() ? c["params"] : nlohmann::json::object();
                  if (m == "add" || m == "create_node")
                     addLoose(text(p, "type").empty() ? text(p, "typeName") : text(p, "type"));
                  else if (m == "camera")
                     types.insert("Camera");
                  else if (m == "light")
                     types.insert("Light");
               }
            }
         }
         int i = 0;
         for (const std::string& type : types)
         {
            const PatchSchema::TypeSchema* ts = SchemaFor(type);
            if (ts == nullptr || ts->hardwareDriven)
               continue;
            GraphNode* gn = SpawnNode(type, ts->category, (float)(i % 16) * 420.0f, (float)(i / 16) * 700.0f);
            if (gn == nullptr)
               continue;
            gn->showParams = true;
            sPr.push_back({ type, gn->index });
            i++;
         }
         gHeadlessProbeAll = true;
         gHeadlessDrawn.clear();
         return;
      }
      if (!HeadlessProbeDone(sPr, t) && t < kHeadlessProbeCapTicks)
         return;
      if (!sPrBegun)
      {
         std::vector<std::pair<std::string, int>> drawn;
         for (const auto& pr : sPr)
            if (gHeadlessDrawn.count(pr.second))
               drawn.push_back(pr);
         sPrJoin.Begin(drawn);
         sPrBegun = true;
      }
      if (!sPrJoin.Step() && t < 4 * kHeadlessProbeCapTicks)
         return;
      gHeadlessProbeAll = false;
      gHeadlessNeedProbe = false;
      Transport::Instance().SetOfflineDraft(loadDraft); // the patch is next
      std::vector<Headless::Issue> keyErrors;
      PatchSchema::ResolveKeys(gHeadlessPatch, MakeSchemaEnv(true), keyErrors);
      if (!keyErrors.empty())
      {
         for (const Headless::Issue& is : gHeadlessPromoted)
            sStatus.errors.push_back(is);
         for (const Headless::Issue& is : keyErrors)
            sStatus.errors.push_back(is);
         std::stable_sort(sStatus.errors.begin(), sStatus.errors.end(),
                          [](const Headless::Issue& a, const Headless::Issue& b)
                          { return (a.line > 0 ? a.line : 1 << 30) < (b.line > 0 ? b.line : 1 << 30); });
         sPhase = Phase::Done;
         HeadlessFinish(window, sStatus, sWall);
         return;
      }
      if (job.mode == Headless::Mode::Canonicalize)
      {
         FinishCanonicalize(gHeadlessPatch, job, sStatus);
         sPhase = Phase::Done;
         HeadlessFinish(window, sStatus, sWall);
         return;
      }
      SpawnSeed::ResetAll(); // seedless nodes number from 1 in every job
      gNextNodeUid = 1;
      if (gHeadlessPatch.nodes.empty())
         NewPatch();
      else
         LoadPatchFrom(job.patch); // starts from an empty canvas, so the probes are gone
      if (rhi::gKeepEngines)
         AssetCaches::KeepOnly(FilesOf(gHeadlessPatch, job.patch), kWarmFileBytes); // the next shot may open them again
      else
         DropDecodedFiles();
      return;
   }

   if (job.mode == Headless::Mode::Validate)
   {
      static Patch::Data sData;
      static std::vector<std::pair<std::string, int>> sProbed; // type, node index
      static std::vector<std::pair<std::string, int>> sRequired; // the ones a mod/expr line drives
      static ParamKeyJoiner sJoin;
      static bool sJoinBegun = false;
      const int t = ++sTicks;
      if (t == 1)
      {
         std::string err;
         if (!Patch::Read(job.patch, sData, err))
            return fail("E_LOAD", err);
         PatchSchema::Resolve(sData, MakeSchemaEnv(job.forRender), sStatus.errors);
         if (!sStatus.errors.empty())
         {
            sPhase = Phase::Done;
            HeadlessFinish(window, sStatus, sWall);
            return;
         }
         // The parameter indices a `mod`/`expr` line may use only exist once a
         // node has been drawn, so draw one of each type the file drives.
         std::set<std::string> driven;
         std::map<int, std::string> typeOfIndex;
         for (const Patch::NodeRecord& n : sData.nodes)
            typeOfIndex[n.index] = n.typeName;
         for (const Patch::ModRecord& m : sData.modulation)
            if (typeOfIndex.count(m.dstIndex))
               driven.insert(typeOfIndex[m.dstIndex]);
         for (const Patch::ExprRecord& e : sData.expressions)
            if (typeOfIndex.count(e.dstIndex))
               driven.insert(typeOfIndex[e.dstIndex]);
         // Every other type in the file is probed too, for its control ranges
         // (W_OUT_OF_RANGE / W_INTERNAL_PARAM), but a node that never draws
         // (a Group) is only an error when a mod/expr line needs it.
         std::set<std::string> all(driven);
         for (const Patch::NodeRecord& n : sData.nodes)
            all.insert(n.typeName);
         int i = 0;
         for (const std::string& type : all)
         {
            const PatchSchema::TypeSchema* ts = SchemaFor(type);
            if (ts == nullptr || ts->hardwareDriven)
               continue;
            GraphNode* gn = SpawnNode(type, ts->category, (float)(i % 16) * 420.0f, (float)(i / 16) * 700.0f);
            if (gn == nullptr)
               continue;
            gn->showParams = true;
            sProbed.push_back({ type, gn->index });
            if (driven.count(type))
               sRequired.push_back({ type, gn->index });
            i++;
         }
         if (!sProbed.empty())
         {
            gHeadlessProbeAll = true;
            gHeadlessDrawn.clear();
            return;
         }
      }
      else if (!sProbed.empty() && !HeadlessProbeDone(sProbed, t))
      {
         if (t < kHeadlessProbeCapTicks)
            return;
         if (!HeadlessProbeDone(sRequired, t))
            return fail("E_PROBE_TIMEOUT", "a node the patch drives never drew its parameters within " +
                                              std::to_string(kHeadlessProbeCapTicks) + " frames, so mod/expr lines cannot be checked");
      }
      if (!sProbed.empty())
      {
         if (!sJoinBegun)
         {
            std::vector<std::pair<std::string, int>> drawn;
            for (const auto& pr : sProbed)
               if (gHeadlessDrawn.count(pr.second))
                  drawn.push_back(pr);
            sJoin.Begin(drawn);
            sJoinBegun = true;
         }
         if (!sJoin.Step() && t < 4 * kHeadlessProbeCapTicks)
            return;
         for (const auto& pr : sProbed)
            if (gHeadlessDrawn.count(pr.second))
               if (PatchSchema::TypeSchema* mts = const_cast<PatchSchema::TypeSchema*>(SchemaFor(pr.first)))
                  AttachControls(*mts, pr.second);
      }
      gHeadlessProbeAll = false;

      for (const auto& pr : sProbed)
      {
         int max = -1;
         for (const ParamRef& r : Modulation::Instance().FrameParams())
            if (r.nodeIndex == pr.second)
               max = std::max(max, r.paramIndex);
         gModulatableMax[pr.first] = max;
      }
      const PatchSchema::Env env = MakeSchemaEnv(job.forRender);
      PatchSchema::ResolveKeys(sData, env, sStatus.errors);
      if (sStatus.errors.empty())
         PatchSchema::Validate(sData, env, sStatus.errors, sStatus.warnings);
      CheckFieldCode(sData, sStatus.errors);
      // An expr's names are its target type's parameters, read off that type's probe instance.
      CheckExpressions(sData, [&](int dst, std::map<std::string, float>& names)
      {
         for (const Patch::NodeRecord& n : sData.nodes)
            if (n.index == dst)
            {
               for (const auto& pr : sProbed)
                  if (pr.first == n.typeName)
                     ParamNamesOfNode(pr.second, names);
               return true;
            }
         return false;
      }, sStatus.errors);
      if (!job.lenient)
         Headless::PromoteWarnings(sStatus.warnings, sStatus.errors);
      sStatus.extraJson.push_back("\"nodes\":" + std::to_string(sData.nodes.size()));
      sPhase = Phase::Done;
      HeadlessFinish(window, sStatus, sWall);
      return;
   }

   if (job.mode == Headless::Mode::Describe)
   {
      static std::vector<std::pair<std::string, int>> sSpawned; // type, node index
      Transport::Instance().SetPlaying(false);   // a listing needs the pins and controls, not every simulation running
      const int t = ++sTicks;
      std::vector<std::string> types;
      for (const std::string& cat : NodeFactory::Instance().GetCategories())
         for (const std::string& n : NodeFactory::Instance().GetNodesInCategory(cat))
            if (job.describeType.empty() || n == job.describeType)
               types.push_back(n);
      if (t == 1)
      {
         if (types.empty())
         {
            std::vector<std::string> all;
            for (const std::string& cat : NodeFactory::Instance().GetCategories())
               for (const std::string& n : NodeFactory::Instance().GetNodesInCategory(cat))
                  all.push_back(n);
            Headless::Issue is;
            is.code = "E_UNKNOWN_TYPE";
            is.message = "unknown node type '" + job.describeType + "'";
            const std::vector<std::string> near = PatchSchema::Nearest(job.describeType, all, 3);
            for (size_t i = 0; i < near.size(); i++)
               is.hint += (i ? ", " : "did you mean: ") + near[i];
            sStatus.errors.push_back(is);
            sPhase = Phase::Done;
            HeadlessFinish(window, sStatus, sWall);
            return;
         }
         // Spawn one expanded instance of each type on the canvas so the draw
         // pass registers its modulatable parameters (ParamRef ranges, labels).
         // A node that opens a device on spawn is described from its schema alone.
         gSuppressUndoCheckpoints = true;   // nobody undoes a listing
         int i = 0;
         for (const std::string& n : types)
         {
            const PatchSchema::TypeSchema* ts = SchemaFor(n);
            if (ts == nullptr || ts->hardwareDriven)
               continue;
            GraphNode* gn = SpawnNode(n, ts->category, (float)(i % 16) * 420.0f, (float)(i / 16) * 700.0f);
            if (gn == nullptr)
               continue;
            gn->showParams = true;
            sSpawned.push_back({ n, gn->index });
            i++;
         }
         gHeadlessProbeAll = true;
         gHeadlessDrawn.clear();
         return;
      }
      if (!HeadlessProbeDone(sSpawned, t) && t < kHeadlessProbeCapTicks)
         return;
      // Which saved key is each control? Needs the nodes still drawing.
      static ParamKeyJoiner sJoiner;
      static bool sJoinBegun = false;
      if (!sJoinBegun)
      {
         std::vector<std::pair<std::string, int>> drawn;
         for (const auto& pr : sSpawned)
            if (gHeadlessDrawn.count(pr.second))
               drawn.push_back(pr);
         sJoiner.SkipFinished();
         sJoiner.Begin(drawn);
         sJoinBegun = true;
      }
      static bool sJoined = false;
      if (!sJoined && !sJoiner.Step() && t < 4 * kHeadlessProbeCapTicks)
         return;
      if (!sJoined)
      {
         sJoined = true;
         gHeadlessProbeSkip.clear();   // one last frame with every node on it: the list is read from that one
         return;
      }
      gHeadlessProbeAll = false;
      // A node that never draws (a Group, a Comment) registers nothing: it is
      // described from its schema alone and listed so that is visible.
      {
         std::string undrawn;
         for (const auto& pr : sSpawned)
            if (!gHeadlessDrawn.count(pr.second))
               undrawn += (undrawn.empty() ? "\"" : ",\"") + Headless::JsonEscape(pr.first) + "\"";
         if (!undrawn.empty())
            fprintf(stderr, "describe: never drawn: %s\n", undrawn.c_str());
      }

      std::map<std::string, int> indexOf(sSpawned.begin(), sSpawned.end());
      std::string typesJson = "\"types\":[";
      std::string unkeyedList;
      int joinRegistered = 0, joinKeyed = 0;
      bool first = true;
      for (const std::string& n : types)
      {
         PatchSchema::TypeSchema ts = *SchemaFor(n);
         auto it = indexOf.find(n);
         const ParamJoinType* join = gParamJoin.count(n) ? &gParamJoin[n] : nullptr;
         if (it != indexOf.end())
            for (const ParamRef& r : Modulation::Instance().FrameParams())
               if (r.nodeIndex == it->second)
               {
                  std::string key;
                  if (join != nullptr && join->keyOfParam.count(r.paramIndex))
                     key = join->keyOfParam.at(r.paramIndex);
                  const ParamRef* known = Modulation::Instance().KnownParam(r.nodeIndex, r.paramIndex);
                  ts.modulatable.push_back({ r.paramIndex, r.name, r.minValue, r.maxValue, r.step, r.isEnum, r.isBool,
                                             known != nullptr ? known->enumOptions : r.enumOptions, key });
                  ts.joinRegistered++;
                  if (!key.empty())
                     ts.joinKeyed++;
                  else
                     unkeyedList += (unkeyedList.empty() ? "" : ",") + std::string("{\"type\":\"") + Headless::JsonEscape(n) +
                                    "\",\"index\":" + std::to_string(r.paramIndex) + ",\"label\":\"" + Headless::JsonEscape(r.name) + "\"}";
               }
         if (it != indexOf.end())
            AttachControls(ts, it->second);
         joinRegistered += ts.joinRegistered;
         joinKeyed += ts.joinKeyed;
         std::sort(ts.modulatable.begin(), ts.modulatable.end(),
                   [](const auto& a, const auto& b) { return a.index < b.index; });
         // The node's in-app help text (Menu > Help), so agents can explain a node in its own words.
         std::string entry = PatchSchema::ToJson(ts);
         if (!entry.empty() && entry.back() == '}')
         {
            entry.pop_back();
            entry += ",\"help\":\"" + Headless::JsonEscape(NodeHelpTextFor(n, ts.category)) + "\"}";
         }
         typesJson += (first ? "" : ",") + entry;
         first = false;
      }
      typesJson += "]";
      sStatus.extraJson.push_back("\"join_stats\":{\"registered\":" + std::to_string(joinRegistered) + ",\"keyed\":" +
                                  std::to_string(joinKeyed) + ",\"unkeyed\":" + std::to_string(joinRegistered - joinKeyed) + "}");
      sStatus.extraJson.push_back("\"unkeyed\":[" + unkeyedList + "]");
      sStatus.extraJson.push_back("\"count\":" + std::to_string(types.size()));
      sStatus.extraJson.push_back(typesJson);
      sPhase = Phase::Done;
      HeadlessFinish(window, sStatus, sWall);
      return;
   }

   if (sPhase == Phase::Warm)
   {
      if (sTicks == 0)
      {
         gHeadlessProbeAll = true;
         gHeadlessDrawn.clear();
         // The warm-up frames cook the graph too. On the live clock they would feed wall-clock
         // time into anything that keeps history (Time Machine, feedback), so two renders of the
         // same patch differ; hold the clock at zero until the job takes over.
         Transport::Instance().SetOfflineMode(true, gHeadlessAudioRate);
         Transport::Instance().SetOfflineVideoTime(0.0);
      }
      if (++sTicks < 3)
         return;
      if (!videoJob && sTicks == 3)   // once: this phase can last while a session is already being asked to measure
         Transport::Instance().SetOfflineMode(false);
      // The parameter-index check below needs every node a mod/expr line
      // drives to have drawn (it registers its parameters by drawing). They
      // are param-driven, so the cull never skips them; this only guards a
      // slow first frame. Past the cap the check runs on what registered.
      if (sTicks < kHeadlessProbeCapTicks)
      {
         std::map<int, std::string> typeOfFileIndex;
         for (const Patch::NodeRecord& n : gHeadlessPatch.nodes)
            typeOfFileIndex[n.index] = n.typeName;
         std::set<std::string> drivenTypes;
         for (const Patch::ModRecord& m : gHeadlessPatch.modulation)
            if (typeOfFileIndex.count(m.dstIndex))
               drivenTypes.insert(typeOfFileIndex[m.dstIndex]);
         for (const Patch::ExprRecord& e : gHeadlessPatch.expressions)
            if (typeOfFileIndex.count(e.dstIndex))
               drivenTypes.insert(typeOfFileIndex[e.dstIndex]);
         for (const std::string& type : drivenTypes)
         {
            bool drew = false;
            for (GraphNode& g : gNodes)
               if (g.typeName == type && gHeadlessDrawn.count(g.index))
                  drew = true;
            if (!drew)
               return;
         }
      }
      gHeadlessProbeAll = false;

      // E_BAD_PARAM needs drawn nodes, so it is checked here on the loaded
      // graph rather than in the strict pass before load. A session is checked once, before it
      // opens: after that its code is being edited, and a half-written kernel must not end it.
      static bool sServing = false;
      if (!sServing)
      {
         for (const ParamRef& r : Modulation::Instance().FrameParams())
            if (GraphNode* g = FindNodeByIndex(r.nodeIndex))
            {
               auto it = gModulatableMax.find(g->typeName);
               gModulatableMax[g->typeName] = std::max(it == gModulatableMax.end() ? -1 : it->second, r.paramIndex);
            }
         for (GraphNode& g : gNodes)
            if (!gModulatableMax.count(g.typeName))
               gModulatableMax[g.typeName] = -1;
         std::vector<Headless::Issue> bad;
         PatchSchema::CheckParamIndices(gHeadlessPatch, MakeSchemaEnv(true), bad);
         CheckLiveFieldCode(gHeadlessPatch, bad);
         CheckExpressions(gHeadlessPatch, [](int dst, std::map<std::string, float>& names)
         {
            if (FindNodeByIndex(dst) == nullptr)
               return false;
            ParamNamesOfNode(dst, names);
            return true;
         }, bad);
         if (!bad.empty() || !gHeadlessPromoted.empty())
         {
            // Everything strict mode found, in file order, so one fix round clears it.
            for (const Headless::Issue& is : gHeadlessPromoted)
               sStatus.errors.push_back(is);
            for (const Headless::Issue& is : bad)
               sStatus.errors.push_back(is);
            std::stable_sort(sStatus.errors.begin(), sStatus.errors.end(),
                             [](const Headless::Issue& a, const Headless::Issue& b)
                             { return (a.line > 0 ? a.line : 1 << 30) < (b.line > 0 ? b.line : 1 << 30); });
            giveUp();
            return;
         }
      }

      if (job.mode == Headless::Mode::Explain)
      {
         // The live graph, read back after the load: what ApplyPatchData built, not the file.
         sStatus.stdoutText = ExplainLive(job.explainJson, job.explainAll);
         sStatus.warnings = gHeadlessPreWarnings;
         sStatus.ok = true;
         sPhase = Phase::Done;
         HeadlessFinish(window, sStatus, sWall);
         return;
      }

      if (job.mode == Headless::Mode::Edit && job.serve)
      {
         sServing = true;
         if (ServeSession(job, sStatus))
            return;
         sStatus.ok = sStatus.errors.empty();
         sPhase = Phase::Done;
         HeadlessFinish(window, sStatus, sWall);
         return;
      }

      if (job.mode == Headless::Mode::Edit)
      {
         // The same calls an agent sends the open window (docs/headless/GUIDE.md), run as one batch on the
         // loaded graph: all apply or none do. The edited graph is written back as text.
         std::ifstream in(job.calls, std::ios::binary);
         std::stringstream buf;
         buf << in.rdbuf();
         nlohmann::json calls = nlohmann::json::parse(buf.str(), nullptr, false);
         if (!in || calls.is_discarded())
            return fail("E_EDIT", "can't read the calls in " + job.calls + " (want a JSON array of {method, params})", -1);
         if (calls.is_object() && calls.contains("calls"))
            calls = calls["calls"];
         else if (calls.is_object())
            calls = nlohmann::json::array({ calls });
         if (!calls.is_array())
            return fail("E_EDIT", "the calls must be a JSON array of {method, params}", -1);
         nlohmann::json result;
         std::string error;
         // A call with a wrongly typed field must come back as E_EDIT, not abort the process (edit_fuzz.py).
         try
         {
            if (!HandleRpcCommand("batch", { { "calls", calls } }, result, error))
               return fail("E_EDIT", error, -1);
            nlohmann::json checked;
            std::string checkError;
            // Text a call echoed back may not be valid UTF-8; replace it instead of throwing.
            auto dumpSafe = [](const nlohmann::json& j) { return j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace); };
            if (HandleRpcCommand("check", nlohmann::json::object(), checked, checkError))
               sStatus.extraJson.push_back("\"check\":" + dumpSafe(checked));
            sStatus.extraJson.push_back("\"results\":" + dumpSafe(result.contains("results") ? result["results"] : result));
         }
         catch (const std::exception& e)
         {
            return fail("E_EDIT", std::string("a call has a value of the wrong type: ") + e.what(), -1);
         }
         std::string text;
         if (!Patch::WriteText(BuildPatchData(), text))
            return fail("E_EDIT", "can't write the edited patch", -1);
         std::ofstream out(job.out, std::ios::binary);
         out << text;
         if (!out)
            return fail("E_WRITE", "can't write " + job.out, -1);
         sStatus.files.push_back(job.out);
         {
            // The warnings that matter are the edited patch's, not the ones the file had before the calls
            // (an Output the edit just wired would otherwise still be reported as empty).
            std::vector<Headless::Issue> editErrors, editWarnings;
            PatchSchema::Validate(BuildPatchData(), MakeSchemaEnv(false), editErrors, editWarnings);
            sStatus.warnings = editWarnings;
         }
         sStatus.ok = true;
         sPhase = Phase::Done;
         HeadlessFinish(window, sStatus, sWall);
         return;
      }

      // An offline render outruns real time, so a node still building what it
      // plays from in the background (Shape Resonator's mode solve, a sample's
      // analysis in Partials / Slicer / Molder) would miss the start.
      // Wait for it, bounded so a patch that keeps re-solving still renders.
      if (job.mode == Headless::Mode::AudioSummary || job.mode == Headless::Mode::Render)
      {
         bool preparing = false;
         for (GraphNode& g : gNodes)
         {
            INode* n = g.node.get();
            if (auto* fx = dynamic_cast<AudioEffectNode*>(n))
               preparing = preparing || fx->KernelPreparing();
            else if (auto* pa = dynamic_cast<PartialsNode*>(n))
               preparing = preparing || pa->IsAnalyzing();
            else if (auto* sl = dynamic_cast<SlicerNode*>(n))
               preparing = preparing || sl->IsAnalyzing();
            else if (auto* mo = dynamic_cast<MolderNode*>(n))
               preparing = preparing || mo->IsRendering();
         }
         if (preparing && ++sPrepTicks < 4 * kHeadlessProbeCapTicks)
         {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            return;
         }
      }

      if (job.mode == Headless::Mode::AudioSummary)
      {
         // Offline audio only: nothing is encoded. The graph is stepped the
         // way --render steps it, so the numbers describe the audio a render
         // of the same range would carry.
         if (INode* hw = FindHardwareDrivenNode())
         {
            int hwIndex = -1;
            for (GraphNode& g : gNodes)
               if (g.node.get() == hw)
                  hwIndex = g.index;
            return fail("E_HARDWARE_SOURCE", "the patch has a live source (camera/MIDI/Syphon In) "
                                             "that can't be pre-synthesized offline", hwIndex);
         }

         // Every place audio leaves the graph: an Audio Out, or an Output with its audio input wired.
         struct Sink
         {
            int index;
            std::string type;
            AudioCaptureRing* ring;
         };
         std::vector<Sink> sinks;
         std::vector<OutputNode*> videoOuts;
         for (GraphNode& g : gNodes)
         {
            auto* audioOut = dynamic_cast<AudioOutputNode*>(g.node.get());
            auto* outNode = dynamic_cast<OutputNode*>(g.node.get());
            if (outNode != nullptr)
               videoOuts.push_back(outNode);
            auto* spatial = dynamic_cast<SpatialMixerNode*>(g.node.get());
            if (audioOut == nullptr && outNode == nullptr && spatial == nullptr)
               continue;
            bool wired = false;
            for (int slot = 0; slot < kMaxAudioSlots; slot++)
               if (AudioCable* cable = g.node->AudioInputSlot(slot))
                  wired = wired || cable->IsConnected();
            if (wired)
               sinks.push_back({ g.index, g.typeName,
                                 audioOut ? &audioOut->CaptureRing() : outNode ? &outNode->CaptureRing() : &spatial->CaptureRing() });
         }
         bool timelineClips = false;
         for (const Arrange::Lane& lane : gArrange.lanes)
            timelineClips = timelineClips || (lane.type == Arrange::kLaneAudio && !lane.clips.empty());
         if (job.timeline && !timelineClips)
            return fail("E_NO_AUDIO", "--timeline: the arrangement has no clip on an audio lane");
         if (sinks.empty() && !job.timeline)
            return fail("E_NO_AUDIO", "no audio reaches an Audio Out or an Output's audio input, so there is nothing to measure");

         sSinkRing = nullptr;
         sAudioSource = "\"source\":\"mix\"";
         if (!job.output.empty())
         {
            char* end = nullptr;
            const long want = std::strtol(job.output.c_str(), &end, 10);
            const bool numeric = end != nullptr && *end == '\0';
            for (const Sink& sk : sinks)
               if (numeric && sk.index == (int)want)
               {
                  sSinkRing = sk.ring;
                  sAudioSource = "\"source\":\"node\",\"source_node\":" + std::to_string(sk.index);
               }
            if (sSinkRing == nullptr)
               return fail("E_NO_OUTPUT", "--output " + job.output + " is not an Audio Out or an Output with audio wired in");
         }
         sAudioSource += ",\"sinks\":[";
         for (size_t i = 0; i < sinks.size(); i++)
            sAudioSource += std::string(i ? "," : "") + "{\"node\":" + std::to_string(sinks[i].index) + ",\"type\":\"" +
                            Headless::JsonEscape(sinks[i].type) + "\"}";
         sAudioSource += "]";

         // Same default range as --render: the one Output's own duration.
         sAudioSeconds = job.duration > 0.0 ? job.duration
                         : videoOuts.size() == 1 ? (double)std::max(1, videoOuts.front()->offlineDurationSeconds)
                                                 : 10.0;
         sAudioTotal = (long long)std::llround(sAudioSeconds * gHeadlessAudioRate);
         sAudioDone = 0;
         sAudioStep = 0;
         sAudioLatency = -1;

         std::error_code ec;
         for (const std::string* path : { &job.out, &job.wavPath, &job.diagnosticPng })
            if (!path->empty() && !std::filesystem::path(*path).parent_path().empty())
               std::filesystem::create_directories(std::filesystem::path(*path).parent_path(), ec);
         if (!job.wavPath.empty() &&
             !sSummaryWav.Open(job.wavPath, gHeadlessAudioRate, 2, AudioFileWriter::Format::Wav))
            return fail("E_RENDER", "could not create " + job.wavPath);

         // Node refs in --stems / --note-map: an index, or the patch's `id <word>`.
         auto resolveRef = [&](const std::string& ref) -> GraphNode*
         {
            char* e = nullptr;
            const long idx = std::strtol(ref.c_str(), &e, 10);
            if (e != ref.c_str() && *e == '\0')
               return FindNodeByIndex((int)idx);
            for (const Patch::NodeRecord& n : gHeadlessPatch.nodes)
               if (!n.id.empty() && n.id == ref)
                  return FindNodeByIndex(n.index);
            return nullptr;
         };

         sTaps.clear();
         sStemInfo.clear();
         sSched.clear();
         sSchedNext = 0;
         sNotesJson.clear();
         AudioEngine::Instance().SetOfflineTaps(nullptr);
         for (const std::string& ref : job.stems)
         {
            GraphNode* g = resolveRef(ref);
            if (g == nullptr)
               return fail("E_BAD_REF", "--stems " + ref + ": the patch has no such node");
            auto* as = dynamic_cast<IAudioSource*>(g->node.get());
            if (as == nullptr || as->GetAudioNode() == nullptr)
               return fail("E_BAD_REF", "--stems " + ref + ": " + g->typeName + " has no audio output", g->index);
            std::string name;
            for (char c : ref)
               name += (std::isalnum((unsigned char)c) || c == '_' || c == '-') ? c : '_';
            if (std::isdigit((unsigned char)name[0]) || name.empty())
               name = "node" + std::to_string(g->index);
            AudioEngine::OfflineTap tap;
            tap.node = as->GetAudioNode();
            tap.left.reserve((size_t)sAudioTotal);
            tap.right.reserve((size_t)sAudioTotal);
            sTaps.push_back(std::move(tap));
            sStemInfo.push_back({ (std::filesystem::path(job.stemsDir) / (name + ".wav")).string(), g->index });
         }
         if (!job.stemsDir.empty())
            std::filesystem::create_directories(job.stemsDir, ec);

         if (!job.notes.empty())
         {
            Headless::NoteSchedule plan;
            std::string notesError;
            if (!Headless::LoadNoteSchedule(job.notes, job.noteMap, plan, notesError))
               return fail("E_USAGE", notesError);
            std::map<std::string, NoteEventQueue*> queueOf;
            for (const std::string& ref : plan.nodes)
            {
               GraphNode* g = resolveRef(ref);
               if (g == nullptr)
                  return fail("E_BAD_REF", "--note-map: the patch has no node '" + ref + "'");
               AudioNode* an = nullptr;
               if (auto* as = dynamic_cast<IAudioSource*>(g->node.get()))
                  an = as->GetAudioNode();
               else if (auto* ns = dynamic_cast<INoteSource*>(g->node.get()))
                  an = ns->GetAudioNode();
               NoteEventQueue* q = an != nullptr ? an->NoteOutbox() : nullptr;
               for (int slot = 0; an != nullptr && q == nullptr && slot < AudioNode::kMaxNoteSlots; slot++)
                  q = an->appliedInbox[slot];
               if (q == nullptr)
                  return fail("E_BAD_REF", "--note-map: " + g->typeName + " '" + ref + "' has no note source wired in; "
                                           "patch a Keyboard or other note node into it", g->index);
               queueOf[ref] = q;
            }
            int injected = 0;
            for (const Headless::NoteHit& h : plan.hits)
            {
               const long long on = (long long)std::llround((h.t - job.start) * gHeadlessAudioRate);
               if (on < 0 || on >= sAudioTotal)
                  continue;
               NoteEvent ev;
               ev.note = h.pitch;
               ev.velocity = h.velocity;
               ev.source = &sNoteTag;
               ev.voiceId = NextVoiceId();
               ev.isNoteOn = true;
               sSched.push_back({ on, ev, queueOf[h.node] });
               ev.isNoteOn = false;
               sSched.push_back({ on + std::max<long long>(1, (long long)std::llround(h.length * gHeadlessAudioRate)), ev, queueOf[h.node] });
               injected++;
            }
            std::stable_sort(sSched.begin(), sSched.end(),
                             [](const SchedEvent& x, const SchedEvent& y) { return x.sample < y.sample; });
            std::string unmapped = "[";
            for (size_t i = 0; i < plan.unmappedTypes.size(); i++)
               unmapped += std::string(i ? "," : "") + "\"" + Headless::JsonEscape(plan.unmappedTypes[i]) + "\"";
            unmapped += "]";
            sNotesJson = "\"notes\":{\"events\":" + std::to_string(plan.hits.size()) + ",\"injected\":" + std::to_string(injected) +
                         ",\"unmapped_types\":" + unmapped + "}";
            if (!plan.unmappedTypes.empty())
               sStatus.warnings.push_back({ "W_UNMAPPED_EVENT", "no map entry for " + std::to_string(plan.unmappedTypes.size()) +
                                                                 " event type(s), ignored", 0, -1, "add them to --note-map to hear them" });
            if (!plan.panIgnoredNodes.empty())
               sStatus.warnings.push_back({ "W_NOTE_PAN_IGNORED", "pan_from is not applied: notes carry no per-note pan", 0, -1,
                                            "pan the node's own output instead" });
         }
         if (!sTaps.empty())
            AudioEngine::Instance().SetOfflineTaps(&sTaps);

         sAnalyzer = std::make_unique<AudioSummary::Analyzer>(gHeadlessAudioRate, !job.diagnosticPng.empty());
         // A loaded patch always opens in Canvas mode (the mode is not saved), so arrangement
         // clips only sound when asked for; PrimeOfflineStart's rebuild picks the mode up.
         if (job.timeline)
            gAudioMode = AudioMode::Timeline;
         Transport::Instance().Seek(job.start);
         Transport::Instance().SetOfflineMode(true, gHeadlessAudioRate);
         Transport::Instance().SetPlaying(true);
         PrimeOfflineStart(frameId, job.start);
         if (sSinkRing != nullptr)
         {
            float discard[4096];
            while (sSinkRing->Read(discard, 4096) > 0)
               ;
            sSinkRing->enabled.store(true, std::memory_order_relaxed);
         }
         sPhase = Phase::Audio;
         return;
      }

      // --render --timeline: the Timeline's own Render, queued exactly as its dialog queues it, so a headless
      // take of an arrangement is the in-app export. No canvas Output is needed.
      if (job.mode == Headless::Mode::Render && job.timeline)
      {
         std::string ext = std::filesystem::path(job.out).extension().string();
         for (char& c : ext)
            c = (char)tolower((unsigned char)c);
         if (ext != ".mp4" && ext != ".mov" && ext != ".wav")
            return fail("E_UNSUPPORTED_CONTAINER", "--render --timeline writes .mp4, .mov or .wav, got '" + ext + "'");
         if (!job.codec.empty() && job.codec != "h264")
            return fail("E_UNSUPPORTED_CODEC", "--timeline renders through the Timeline's encoder; --codec " + job.codec + " is for canvas renders");
         std::error_code ec;
         const std::filesystem::path outAbs = std::filesystem::absolute(job.out, ec);
         ArrangeRenderJob aj = ArrangeRenderJobFromSettings(0, 1, outAbs.u8string());
         const double bpm = std::max(1.0, (double)Transport::Instance().Tempo());
         if (job.start > 0.0)
            aj.startTick = Arrange::SecondsToTicks(job.start, bpm);
         if (job.duration > 0.0)
            aj.endTick = Arrange::SecondsToTicks(ArrangeRenderTickSeconds(aj.startTick) + job.duration, bpm);
         aj.videoSource = ArrangeRenderEffectiveVideoSource(aj.startTick, aj.endTick);
         if (ext == ".wav")
         {
            aj.videoSource = kArrangeVideoNone;
            aj.format = 2;
         }
         else
         {
            if (aj.videoSource == kArrangeVideoNone)
               return fail("E_NO_OUTPUT", "--timeline: no clip on a video lane in the range; render to .wav for the audio lanes");
            aj.format = ext == ".mov" ? 1 : 0;
         }
         if (job.sizeW > 0 && job.sizeH > 0)
         {
            aj.width = job.sizeW;
            aj.height = job.sizeH;
         }
         if (job.fpsGiven)
            aj.fps = job.fps;
         if (job.noAudio)
            aj.audioSource = kArrangeAudioNone;
         std::filesystem::remove(outAbs, ec);
         aj.id = gArrangeRenderNextJobId++;
         aj.status = kArrangeJobQueued;
         sTimelineJobId = aj.id;
         const double durSec = ArrangeRenderTickSeconds(aj.endTick) - ArrangeRenderTickSeconds(aj.startTick);
         sStatus.width = aj.videoSource == kArrangeVideoNone ? 0 : aj.width;
         sStatus.height = aj.videoSource == kArrangeVideoNone ? 0 : aj.height;
         sStatus.frames = aj.videoSource == kArrangeVideoNone ? 0 : ArrangeRenderFrameBudget(durSec, aj.fps);
         sStatus.fps = aj.fps;
         sStatus.audioSampleRate = aj.audioSource == kArrangeAudioNone ? 0.0 : gHeadlessAudioRate;
         sStatus.audioFrames = aj.audioSource == kArrangeAudioNone ? 0 : ArrangeRenderSampleBudget(durSec, gHeadlessAudioRate);
         gArrangeRenderQueue.insert(gArrangeRenderQueue.begin(), aj);
         gArrangeRenderQueueRunning = true;
         sPhase = Phase::TimelineRender;
         return;
      }

      sTap = nullptr;
      sTapOutput = 0;
      if (!job.node.empty())
      {
         // --node <index[:output]>: tap that node's image; no Output is needed.
         char* end = nullptr;
         const long idx = std::strtol(job.node.c_str(), &end, 10);
         long outSlot = 0;
         if (end == job.node.c_str() || (*end != '\0' && *end != ':') ||
             (*end == ':' && (outSlot = std::strtol(end + 1, &end, 10), *end != '\0')))
            return fail("E_USAGE", "--node needs a node index or index:output, got '" + job.node + "'");
         GraphNode* tg = FindNodeByIndex((int)idx);
         if (tg == nullptr)
            return fail("E_BAD_REF", "--node " + job.node + ": the patch has no node with index " + std::to_string(idx));
         if (outSlot < 0 || outSlot >= tg->node->OutputCount())
            return fail("E_BAD_SLOT", "--node " + job.node + ": " + tg->typeName + " has " +
                                         std::to_string(tg->node->OutputCount()) + " output(s)", (int)idx);
         sTap = tg->node.get();
         sTapOutput = (int)outSlot;
      }
      else
      {
         // Resolve the Output. --output takes a node index or a display name.
         std::vector<int> outs;
         for (GraphNode& gn : gNodes)
            if (gn.typeName == "Output")
               outs.push_back(gn.index);
         if (outs.empty())
            return fail("E_NO_OUTPUT", "the patch has no Output node");
         if (!job.output.empty())
         {
            char* end = nullptr;
            const long want = std::strtol(job.output.c_str(), &end, 10);
            const bool numeric = end != nullptr && *end == '\0';
            sOutIndex = -1;
            for (int idx : outs)
               if (numeric && idx == (int)want)
                  sOutIndex = idx;
            if (sOutIndex < 0)
               return fail("E_NO_OUTPUT", "--output " + job.output + " is not an Output node index");
         }
         else if (outs.size() > 1)
            return fail("E_AMBIGUOUS_OUTPUT", "the patch has " + std::to_string(outs.size()) +
                                                 " Output nodes; pick one with --output <index>");
         else
            sOutIndex = outs.front();
         GraphNode* gn = FindNodeByIndex(sOutIndex);
         sOut = gn != nullptr ? static_cast<OutputNode*>(gn->node.get()) : nullptr;
         if (sOut == nullptr)
            return fail("E_NO_OUTPUT", "Output node vanished");
         sTap = sOut;
      }

      if (job.mode == Headless::Mode::Render)
      {
         std::string ext = std::filesystem::path(job.out).extension().string();
         for (char& c : ext)
            c = (char)tolower((unsigned char)c);
         if (ext != ".mp4" && ext != ".mov")
            return fail("E_UNSUPPORTED_CONTAINER", "--render writes .mp4 or .mov, got '" + ext + "'");
         if (job.codec == "prores4444")
         {
#ifndef __APPLE__
            return fail("E_UNSUPPORTED_CODEC", "--codec prores4444 is only available on macOS", -1);
#endif
            if (ext != ".mov")
               return fail("E_UNSUPPORTED_CONTAINER", "--codec prores4444 writes .mov, got '" + ext + "'");
            if (sOut != nullptr)
               sOut->recordProRes4444 = true;
         }
         if (sOut == nullptr)
         {
            // --render --node: no Output to record from. Step the patch the way
            // --frames-dir does and hand each tapped frame to the recorder.
            // Video only: a tapped node's image has no audio of its own.
            std::error_code ec;
            const std::filesystem::path parent = std::filesystem::path(job.out).parent_path();
            if (!parent.empty())
               std::filesystem::create_directories(parent, ec);
            std::filesystem::remove(job.out, ec);
            if (!job.noAudio)
               sStatus.warnings.push_back({ "W_NODE_NO_AUDIO", "--render --node writes video only", 0, -1,
                                            "pass --no-audio to silence this, or render without --node for the Output's audio" });
            sNodeStartFrame = (int)std::llround(job.start * (double)job.fps);
            sNodeEndFrame = sNodeStartFrame + std::max(1, (int)std::llround(job.duration * (double)job.fps));
            Transport::Instance().SetOfflineMode(true, gHeadlessAudioRate);
            Transport::Instance().SetPlaying(true);
            sNextFrame = 0;
            sPhase = Phase::NodeRender;
            return;
         }
         std::error_code ec;
         const std::filesystem::path parent = std::filesystem::path(job.out).parent_path();
         if (!parent.empty())
            std::filesystem::create_directories(parent, ec);
         std::filesystem::remove(job.out, ec);

         sOut->recordVideoPath = job.out;
         sOut->offlineFps = job.fps;
         if (job.duration > 0.0)
         {
            const int secs = std::max(1, (int)std::ceil(job.duration - 1e-9));
            if ((double)secs != job.duration)
               sStatus.warnings.push_back({ "W_DURATION_ROUNDED",
                                            "--duration rounds up to whole seconds (" + std::to_string(secs) + ")", 0, -1 });
            sOut->offlineDurationSeconds = secs;
         }
         sOut->includeAudio = !job.noAudio;

         // Seek before the session starts: StartOfflineRenderSession captures
         // the transport position for SetOfflineMode and the audio clock, so
         // seeking after it left picture at S and audio at 0.
         Transport::Instance().Seek(job.start);
         StartOfflineRenderSession(sOut);
         if (!gOfflineRender.active)
         {
            const std::string why = sOut->RecordStatus();
            return fail(why.rfind("refused:", 0) == 0 ? "E_HARDWARE_SOURCE" : "E_RENDER",
                        why.empty() ? "offline render did not start" : why);
         }
         gOfflineRender.startSeconds = job.start;
         PrimeOfflineStart(frameId, job.start);
         sStatus.frames = sOut->OfflineFramesTotal();
         sStatus.audioSampleRate = sOut->OfflineNeedsGraphAudio() ? gHeadlessAudioRate : 0.0;
         sStatus.audioFrames = sOut->OfflineNeedsGraphAudio()
                                  ? (long long)(gHeadlessAudioRate * (double)sStatus.frames / (double)job.fps)
                                  : 0;
         sPhase = Phase::Running;
         return;
      }

      // --frames-dir: every frame of start .. start+duration at fps, as a numbered PNG sequence.
      if (job.mode == Headless::Mode::Frames)
      {
         std::error_code ec;
         std::filesystem::create_directories(job.out, ec);
         const long long count = std::max(1LL, (long long)std::llround(job.duration * (double)job.fps));
         sTimes.clear();
         for (long long i = 0; i < count; i++)
            sTimes.push_back(job.start + (double)i / (double)job.fps);
         if (job.frameFrom >= 0)
         {
            Headless::Job range = job;
            Headless::ResolveTimes(range, 0.0);
            sTimes = range.times;
         }
         // Fast zlib by default: a sequence is a hand-off to the film engine, not an archive.
         sPngWriter = std::make_unique<PngSequenceWriter>(job.pngLevel >= 0 ? job.pngLevel : 1);
         Transport::Instance().SetOfflineMode(true, gHeadlessAudioRate);
         Transport::Instance().SetPlaying(true);
         sNextTime = 0;
         sNextFrame = 0;
         sPhase = Phase::Frames;
         return;
      }
      {
         // A preview needs the shot's length: --duration, or the Output's own.
         double shot = 10.0;
         for (GraphNode& g : gNodes)
            if (auto* o = dynamic_cast<OutputNode*>(g.node.get()); o != nullptr && (sOut == nullptr || o == sOut))
            {
               shot = (double)std::max(1, o->offlineDurationSeconds);
               break;
            }
         Headless::ResolveTimes(gHeadlessJob, shot);
      }
      sTimes = job.times;
      if (job.pngLevel >= 0)
         stbi_write_png_compression_level = job.pngLevel;

      // --repeat N: every pass writes into its own pass<k>/ under the requested directory.
      if (job.repeat > 1)
      {
         static std::string sBaseOut;
         if (sPass == 0)
         {
            sBaseOut = job.out;
            std::string e = std::filesystem::path(sBaseOut).extension().string();
            for (char& c : e)
               c = (char)tolower((unsigned char)c);
            if (e == ".png")
               return fail("E_USAGE", "--repeat needs an output directory, not a .png file");
         }
         gHeadlessJob.out = sBaseOut + (sBaseOut.back() == '/' ? "" : "/") + "pass" + std::to_string(sPass + 1) + "/";
      }

      // --frame: a single .png, or a directory for one or several times.
      std::string ext = std::filesystem::path(job.out).extension().string();
      for (char& c : ext)
         c = (char)tolower((unsigned char)c);
      if (ext == ".png" && job.times.size() > 1)
         return fail("E_USAGE", "several --frame times need an output directory, not a .png file");
      if (ext != ".png")
      {
         std::error_code ec;
         std::filesystem::create_directories(job.out, ec);
      }
      else if (!std::filesystem::path(job.out).parent_path().empty())
      {
         std::error_code ec;
         std::filesystem::create_directories(std::filesystem::path(job.out).parent_path(), ec);
      }
      Transport::Instance().SetOfflineMode(true, gHeadlessAudioRate);
      Transport::Instance().SetPlaying(true);
      sNextTime = 0;
      sNextFrame = 0;
      sPhase = Phase::Frames;
      if (rhi::gKeepEngines)
         Render3DTrimEngines(); // this shot has everything it uses: the last one's leftovers go before its frames
      return;
   }

   if (sPhase == Phase::Running)
   {
      if (gOfflineRender.active || sOut->IsOfflineFinalizing())
         return;
      std::error_code ec;
      const auto size = std::filesystem::exists(job.out, ec) ? std::filesystem::file_size(job.out, ec) : 0;
      sStatus.statusText = sOut->RecordStatus();
      sStatus.width = sOut->GetOutputWidth();
      sStatus.height = sOut->GetOutputHeight();
      if (size == 0)
         return fail("E_RENDER", sStatus.statusText.empty() ? "no output file was written" : sStatus.statusText);
      if (!sOut->LastOfflineRenderOk())
         return fail("E_RENDER", sStatus.statusText.empty() ? "the encoder did not finish the file" : sStatus.statusText);
      // A size > 0 file can still have no index (the pre-fix finishWriting
      // race); never report ok for a file no player can open.
      if (!Headless::MovieHasIndex(job.out))
         return fail("E_RENDER", "the file was written but has no index (moov), so it cannot be played");
      sStatus.files.push_back(job.out);
      ReportPlugins(sStatus, job.pluginParams, job.pluginState);
      sPhase = Phase::Done;
      HeadlessFinish(window, sStatus, sWall);
      return;
   }

   if (sPhase == Phase::TimelineRender)
   {
      ArrangeRenderJob* aj = ArrangeRenderFindJob(sTimelineJobId);
      if (aj == nullptr)
         return fail("E_RENDER", "the timeline render job vanished");
      if (aj->status == kArrangeJobQueued || aj->status == kArrangeJobRendering || aj->status == kArrangeJobFinalizing)
         return;
      if (aj->status != kArrangeJobDone)
         return fail("E_RENDER", aj->message.empty() ? "the timeline render did not finish" : aj->message);
      if (aj->format != 2 && !Headless::MovieHasIndex(aj->path))
         return fail("E_RENDER", "the file was written but has no index (moov), so it cannot be played");
      if (!aj->message.empty())
         sStatus.warnings.push_back({ "W_CLIPPING", aj->message, 0, -1 });
      sStatus.files.push_back(aj->path);
      ReportPlugins(sStatus, job.pluginParams, job.pluginState);
      sPhase = Phase::Done;
      HeadlessFinish(window, sStatus, sWall);
      return;
   }

   if (sPhase == Phase::NodeRender)
   {
      const double budgetStart = glfwGetTime();
      while (sNextFrame < sNodeEndFrame)
      {
         // RecorderAppend drops a frame when its queue is full; a headless render
         // must not, so wait for the encoder to drain instead.
         if (sNodeRec != nullptr && Platform::RecorderPendingFrameCount(sNodeRec) > 6)
            return;
         ++frameId;
         Transport::Instance().SetOfflineVideoTime((double)sNextFrame / (double)job.fps);
         ApplyModulationAndPalette(frameId);
         ArrangeSeekVideoSampleSources(Transport::Instance().Beats());
         for (GraphNode& gn : gNodes)
            if (!gn.node->bypassed)
               gn.node->CookIfNeeded(frameId);
         if (sNextFrame >= sNodeStartFrame)
         {
            if (sTap->GetOutputWidth() <= 0 || sTap->GetOutputHeight() <= 0)
               return fail("E_RENDER", "the --node " + job.node + " produced no image");
            int rw = 0, rh = 0;
            std::vector<unsigned char> rgba;
            if (!ReadNodeImageRgba8(sTap, sTapOutput, job.codec != "prores4444", rw, rh, rgba))
               return fail("E_RENDER", "could not read the --node " + job.node + " image");
            if (job.sizeW > 0 && (rw != job.sizeW || rh != job.sizeH))
            {
               rgba = ResizeRgba8(rgba.data(), rw, rh, job.sizeW, job.sizeH);
               rw = job.sizeW;
               rh = job.sizeH;
            }
            // The encoder wants even sizes; crop the odd row/column.
            const int cw = rw & ~1, ch = rh & ~1;
            if (cw <= 0 || ch <= 0)
               return fail("E_RENDER", "the --node image is too small to encode");
            if (sNodeRec == nullptr)
            {
               std::string err;
               sNodeRec = Platform::RecorderStart(job.out, cw, ch, job.fps, err, std::string(), true, 0.0, 2,
                                                  job.codec == "prores4444");
               if (sNodeRec == nullptr)
                  return fail("E_RENDER", err.empty() ? "could not start the encoder" : err);
               Platform::RecorderSetInputIsBgra(sNodeRec, false);
               sNodeRecW = cw;
               sNodeRecH = ch;
            }
            else if (cw != sNodeRecW || ch != sNodeRecH)
               return fail("E_RENDER", "the --node image changed size mid-render (" + std::to_string(sNodeRecW) + "x" +
                                          std::to_string(sNodeRecH) + " -> " + std::to_string(cw) + "x" + std::to_string(ch) +
                                          "); pass --size to hold it fixed");
            // The recorder takes bottom-up rows; rgba is top-down.
            std::vector<unsigned char> frame = Platform::RecorderAcquireFrameBuffer(sNodeRec);
            frame.resize((size_t)cw * (size_t)ch * 4);
            for (int i = 0; i < ch; i++)
               std::memcpy(frame.data() + (size_t)i * cw * 4, rgba.data() + (size_t)(ch - 1 - i) * rw * 4, (size_t)cw * 4);
            if (!Platform::RecorderAppend(sNodeRec, std::move(frame), 1))
               return fail("E_RENDER", "the encoder refused a frame");
         }
         sNextFrame++;
         if (glfwGetTime() - budgetStart > 0.1)
            return;
      }
      Transport::Instance().SetOfflineMode(false);
      std::string err;
      int written = 0, dropped = 0;
      const bool stopped = Platform::RecorderStop(sNodeRec, err, &written, &dropped);
      sNodeRec = nullptr;
      std::error_code ec;
      const auto size = std::filesystem::exists(job.out, ec) ? std::filesystem::file_size(job.out, ec) : 0;
      if (!stopped || size == 0)
         return fail("E_RENDER", err.empty() ? "the encoder did not finish the file" : err);
      if (dropped > 0)
         return fail("E_RENDER", std::to_string(dropped) + " frame(s) were dropped by the encoder");
      if (!Headless::MovieHasIndex(job.out))
         return fail("E_RENDER", "the file was written but has no index (moov), so it cannot be played");
      sStatus.width = sNodeRecW;
      sStatus.height = sNodeRecH;
      sStatus.frames = written;
      sStatus.files.push_back(job.out);
      ReportPlugins(sStatus, job.pluginParams, job.pluginState);
      sPhase = Phase::Done;
      HeadlessFinish(window, sStatus, sWall);
      return;
   }

   if (sPhase == Phase::Frames)
   {
      const double budgetStart = glfwGetTime();
      while (sNextTime < sTimes.size())
      {
         const int target = (int)std::llround(sTimes[sNextTime] * (double)job.fps);
         if (sNextFrame > target)
            sNextFrame = target; // duplicate time: re-export what the last step cooked
         const bool needStep = sNextFrame <= target;
         if (needStep)
         {
            ++frameId;
            Transport::Instance().SetOfflineDraft(RunupDraft() && sNextFrame < target);
            Transport::Instance().SetOfflineVideoTime((double)sNextFrame / (double)job.fps);
            ApplyModulationAndPalette(frameId);
            ArrangeSeekVideoSampleSources(Transport::Instance().Beats());
            for (GraphNode& gn : gNodes)
               if (!gn.node->bypassed)
                  gn.node->CookIfNeeded(frameId);
            Transport::Instance().SetOfflineDraft(false);
         }
         if (sNextFrame == target && !job.geometry.empty())
         {
            auto* geo = dynamic_cast<IGeometrySource*>(sTap);
            if (geo == nullptr)
               return fail("E_USAGE", "--geometry: --node " + job.node + " is not a 3D node");
            if (!WriteGeometryLine(job.geometry, sTimes[sNextTime], target, *geo, sNextTime == 0))
               return fail("E_RENDER", "could not write " + job.geometry);
            if (sTap->GetOutputWidth() <= 0 || sTap->GetOutputHeight() <= 0)
            {
               sStatus.frames++;
               sNextTime++;
               continue;
            }
         }
         if (sNextFrame == target)
         {
            int w = sTap->GetOutputWidth(), h = sTap->GetOutputHeight();
            if (w <= 0 || h <= 0)
               return fail("E_RENDER", sOut != nullptr ? "the Output produced no image (is its input connected?)"
                                                       : "the --node " + job.node + " produced no image",
                           sOut != nullptr ? sOutIndex : -1);
            std::string path = job.out;
            std::vector<unsigned char> pixels;
            const bool sequence = job.mode == Headless::Mode::Frames;
            if (sequence || job.sizeW > 0)
            {
               if (sequence)
               {
                  char name[32];
                  std::snprintf(name, sizeof(name), "%06zu.png", sNextTime + (size_t)std::max(0LL, job.frameFrom));
                  path = job.out + (job.out.back() == '/' ? "" : "/") + name;
               }
               else if (std::filesystem::path(job.out).extension() != ".png" && std::filesystem::path(job.out).extension() != ".PNG")
               {
                  char name[96];
                  std::snprintf(name, sizeof(name), "/frame_%05d.png", target);
                  path = job.out + (job.out.back() == '/' ? std::string(name + 1) : std::string(name));
               }
               int rw = 0, rh = 0;
               std::vector<unsigned char> rgba;
               // --frame keeps alpha with or without --size (its full-size path writes straight alpha too);
               // only --frames-dir defaults to opaque.
               const bool opaque = sequence && !job.alpha;
               if (!ReadNodeImageRgba8(sTap, sTapOutput, opaque, rw, rh, rgba))
                  return fail("E_RENDER", "could not read " + path);
               std::vector<uint16_t> deep;
               if (sequence && job.depth == 16)
               {
                  if (!NodeImageIsFloat(sTap, sTapOutput))
                     return fail("E_UNSUPPORTED_DEPTH",
                                 "--depth 16 needs a float source: this image is 8 bits per channel, so a 16-bit PNG would only pad it; drop --depth or tap a node with a 16-bit float output",
                                 sOut != nullptr ? sOutIndex : -1);
                  int dw = 0, dh = 0;
                  if (!ReadNodeImageRgba16(sTap, sTapOutput, opaque, dw, dh, deep))
                     return fail("E_RENDER", "could not read " + path);
                  if (job.sizeW > 0 && (dw != job.sizeW || dh != job.sizeH))
                     return fail("E_UNSUPPORTED_DEPTH", "--size with --depth 16 is not supported: render at the native size, or use --depth 8",
                                 sOut != nullptr ? sOutIndex : -1);
               }
               else if (job.sizeW > 0 && (rw != job.sizeW || rh != job.sizeH))
               {
                  rgba = ResizeRgba8(rgba.data(), rw, rh, job.sizeW, job.sizeH);
                  rw = job.sizeW;
                  rh = job.sizeH;
               }
               w = rw;
               h = rh;
               if (sequence)
               {
                  sPngWriter->Submit(path, rw, rh, rgba, std::move(deep), job.pngLevel >= 0 ? job.pngLevel : 1);
                  pixels = std::move(rgba);
               }
               else
               {
                  if (!WriteSrgbPng(path, rw, rh, rgba.data()))
                     return fail("E_RENDER", "could not write " + path);
                  pixels = std::move(rgba);
               }
            }
            else
            {
               if (std::filesystem::path(job.out).extension() != ".png" && std::filesystem::path(job.out).extension() != ".PNG")
               {
                  char name[96];
                  std::snprintf(name, sizeof(name), "/frame_%05d.png", target);
                  path = job.out + (job.out.back() == '/' ? std::string(name + 1) : std::string(name));
               }
               ExportImage(sTap, path, 90, &pixels, sTapOutput);
            }
            std::error_code ec;
            if (!sequence && !std::filesystem::exists(path, ec))
               return fail("E_RENDER", "could not write " + path);
            sStatus.files.push_back(path);
            {
               // What the frame looks like, in numbers, so a caller that
               // cannot open the PNG still knows a black or blown-out one.
               const ColorStats::FrameSummary fs = ColorStats::SummarizeRgba8(pixels.data(), w, h);
               char head[96];
               std::snprintf(head, sizeof(head), "{\"time\":%.6g,\"frame\":%d,\"file\":\"", sTimes[sNextTime], target);
               sFrameStats += std::string(sFrameStats.empty() ? "" : ",") + head + Headless::JsonEscape(path) + "\"," +
                              ColorStats::FrameSummaryJsonFields(fs) + "}";
               char when[32];
               std::snprintf(when, sizeof(when), "%.6g", sTimes[sNextTime]);
               // A failed GPU command (timeout under memory pressure, lost device) leaves a black or half-drawn
               // frame that looks like a scene problem; report it as the render failure it is.
               static int sGpuErrorsSeen = 0;
               if (rhi::gGpuErrors.load() != sGpuErrorsSeen)
               {
                  sGpuErrorsSeen = rhi::gGpuErrors.load();
                  sStatus.errors.push_back({ "E_GPU", std::string("the GPU failed while drawing the frame at ") + when + " s (" + rhi::gGpuLastError + ")",
                                             0, sOutIndex, "close other GPU-heavy apps or lower the size / samples, then render again" });
               }
               // A surface program or engine shader that did not build draws something plainer without a word.
               if (const std::string bad = Field::TakeMaterialProblem(); !bad.empty())
                  sStatus.warnings.push_back({ "W_MATERIAL_PROGRAM", "a Field Pixel surface did not compile, so its material drew its plain settings: " + bad,
                                               0, sOutIndex, "fix the Field Pixel code wired into the Material" });
               static bool sEngineSaid = false;
               if (!rhi::LastError().empty() && !std::exchange(sEngineSaid, true))
                  sStatus.warnings.push_back({ "W_ENGINE", "part of the 3D engine did not start: " + rhi::LastError(), 0, sOutIndex, "" });
               if (fs.blackPercent >= 100.0)
                  sStatus.warnings.push_back({ "W_BLACK_FRAME", std::string("the frame at ") + when + " s is entirely black",
                                               0, sOutIndex, "check that something visible reaches the Output at that time" });
               if (!job.contactSheet.empty())
               {
                  char label[32];
                  std::snprintf(label, sizeof(label), "%.2fs", sTimes[sNextTime]);
                  sSheet.Add(pixels.data(), w, h, job.mode != Headless::Mode::Frames, label);
               }
            }
            sStatus.width = w;
            sStatus.height = h;
            sStatus.frames = (long long)sStatus.files.size();
            sNextTime++;
         }
         else
            sNextFrame++;
         if (glfwGetTime() - budgetStart > 0.1)
            return;
      }
      Transport::Instance().SetOfflineMode(false);
      if (job.mode == Headless::Mode::Frame && sPass + 1 < job.repeat)
      {
         // Another pass: reload the patch in this same process, so static state the first
         // load or render left behind is still alive when the second one runs.
         sPass++;
         sTicks = 0;
         sNextTime = 0;
         sNextFrame = 0;
         sPhase = Phase::Warm;
         ResetForNextJob();
         LoadPatchFrom(job.patch);
         return;
      }
      if (job.mode == Headless::Mode::Frame && !job.batch.empty())
      {
         // --frame --batch: every job leaves <out>.json with its frame_stats, then the next line loads in this
         // same process. A line that fails leaves its error there and is skipped, not fatal (giveUp).
         if (!sSidecarWritten)
         {
            sSidecarWritten = true;
            // Its own errors (E_GPU, ...) too: there is no status line per job.
            char ms[48];
            std::snprintf(ms, sizeof(ms), ",\"elapsed_ms\":%lld", (long long)((glfwGetTime() - sJobWall) * 1000.0));
            const std::string errs = std::string(ms) + ",\"errors\":" + errorList(sStatus.errors);
            if (job.serve)
               sStatus.errors.clear();
            writeSidecar(job.out, "{\"ok\":true,\"patch\":\"" + Headless::JsonEscape(job.patch) + "\",\"frame_stats\":[" + sFrameStats + "]" + errs + "}\n");
         }
         if (!sBatchRead || (job.serve && sBatchNext >= sBatch.size() && !sServeQuit))
         {
            const bool first = !sBatchRead;
            sBatchRead = true;
            if (!readBatch() && first)
               return fail("E_USAGE", "--batch: could not read " + job.batch);
         }
         while (sBatchNext < sBatch.size())
         {
            const BatchJob& b = sBatch[sBatchNext++];
            Patch::Data data;
            std::string err;
            if (!Patch::Read(b.patch, data, err))
            {
               sBatchFailed++;
               writeSidecar(b.out, "{\"ok\":false,\"patch\":\"" + Headless::JsonEscape(b.patch) + "\",\"errors\":[{\"code\":\"E_LOAD\",\"message\":\"" +
                                 Headless::JsonEscape(err) + "\"}]}\n");
               continue;
            }
            std::vector<Headless::Issue> ignored;
            PatchSchema::Resolve(data, MakeSchemaEnv(false), ignored);
            Headless::Job next = sBaseJob;
            next.patch = b.patch;
            next.out = b.out;
            next.repeat = 1;
            std::vector<Headless::Issue> bad;
            for (const std::string& column : b.options)
               if (std::string why; !Headless::ApplyJobOption(next, column, why))
                  bad.push_back({ "E_USAGE", why, 0, -1 });
            if (!next.node.empty())
            {
               // node= also takes the patch's own `id <word>`, as --node does.
               const size_t colon = next.node.find(':');
               for (const Patch::NodeRecord& n : data.nodes)
                  if (!n.id.empty() && n.id == next.node.substr(0, colon))
                  {
                     next.node = std::to_string(n.index) + (colon == std::string::npos ? "" : next.node.substr(colon));
                     break;
                  }
            }
            // The load applies them without a word; ask here what the line's own set= could not find.
            Headless::Job own;
            for (const std::string& column : b.options)
               if (column.rfind("set=", 0) == 0)
                  own.sets.push_back(column.substr(4));
            if (!own.sets.empty())
            {
               Patch::Data probe = data;
               std::swap(gHeadlessJob, own);
               ApplyHeadlessSets(probe, &bad, nullptr);
               std::swap(gHeadlessJob, own);
            }
            if (!bad.empty())
            {
               sBatchFailed++;
               writeSidecar(b.out, "{\"ok\":false,\"patch\":\"" + Headless::JsonEscape(b.patch) + "\",\"errors\":" + errorList(bad) + "}\n");
               continue;
            }
            gHeadlessPatch = data;
            gHeadlessJob = next;
            sStatus.patch = b.patch;
            sStatus.out = b.out;
            sFrameStats.clear();
            sStatus.files.clear();
            sTicks = 0;
            sPrepTicks = 0;
            sNextTime = 0;
            sNextFrame = 0;
            sPhase = Phase::Warm;
            sSidecarWritten = false;
            sServeIdleSince = -1.0;
            sJobWall = glfwGetTime();
            HeadlessJobBegins();
            ResetForNextJob();
            NoteCrashPatch(b.patch);
            AssetCaches::KeepOnly(FilesOf(data, b.patch), kWarmFileBytes);
            LoadPatchFrom(b.patch);
            return;
         }
         if (job.serve && !sServeQuit)
         {
            // Nothing queued: wait for the next line without spinning a core. Ten idle minutes end the
            // session, so a forgotten one does not hold the GPU.
            if (sServeIdleSince < 0.0)
               sServeIdleSince = glfwGetTime();
            if (glfwGetTime() - sServeIdleSince < 600.0)
            {
               std::this_thread::sleep_for(std::chrono::milliseconds(50));
               return;
            }
         }
         sStatus.extraJson.push_back("\"batch_jobs\":" + std::to_string(sBatchNext + 1) + ",\"batch_failed\":" + std::to_string(sBatchFailed));
      }
      if (sPngWriter != nullptr)
      {
         const std::vector<std::string> failed = sPngWriter->Finish();
         sPngWriter.reset();
         if (!failed.empty())
            return fail("E_RENDER", "could not write " + failed.front() + (failed.size() > 1 ? " (and " + std::to_string(failed.size() - 1) + " more)" : std::string()));
      }
      if (job.mode == Headless::Mode::Frames)
      {
         // What a film engine needs to read the sequence back: straight alpha, sRGB, fps, count.
         char meta[360];
         std::snprintf(meta, sizeof(meta),
                       "{\"fps\":%d,\"size\":[%d,%d],\"count\":%zu,\"first\":%lld,\"start\":%.6g,\"alpha\":%s,"
                       "\"premultiplied\":false,\"color_space\":\"srgb\",\"depth\":%d,\"pattern\":\"%%06d.png\"}\n",
                       job.fps, sStatus.width, sStatus.height, sTimes.size(), std::max(0LL, job.frameFrom), sTimes.empty() ? job.start : sTimes.front(), job.alpha ? "true" : "false", job.depth);
         const std::string metaPath = job.out + (job.out.back() == '/' ? "" : "/") + "frames.json";
         if (FILE* f = std::fopen(metaPath.c_str(), "wb"))
         {
            std::fwrite(meta, 1, std::strlen(meta), f);
            std::fclose(f);
            sStatus.files.push_back(metaPath);
         }
         if (!job.finishScript.empty())
         {
#ifdef _WIN32
            const std::string command = "\"\"" + job.finishScript + "\" \"" + job.out + "\"\"";   // cmd.exe drops the outer pair
#else
            const auto quoted = [](const std::string& s) {
               std::string q = "'";
               for (char c : s)
                  q += c == '\'' ? std::string("'\\''") : std::string(1, c);
               return q + "'";
            };
            const std::string command = quoted(job.finishScript) + " " + quoted(job.out) + " >&2";   // stdout is the status line's
#endif
            std::fflush(nullptr);
            if (const int code = std::system(command.c_str()); code != 0)
               return fail("E_RENDER", "the pictures are written, but the finishing script failed: " + job.finishScript);
         }
      }
      if (job.repeat > 1)
         sStatus.extraJson.push_back("\"passes\":" + std::to_string(job.repeat));
      sStatus.extraJson.push_back("\"frame_stats\":[" + sFrameStats + "]");
      if (!job.contactSheet.empty())
      {
         const ContactSheet::Image sheet = sSheet.Build();
         std::error_code ec;
         if (!std::filesystem::path(job.contactSheet).parent_path().empty())
            std::filesystem::create_directories(std::filesystem::path(job.contactSheet).parent_path(), ec);
         if (sheet.width <= 0 || !WriteSrgbPng(job.contactSheet, sheet.width, sheet.height, sheet.rgba.data()))
            return fail("E_RENDER", "could not write " + job.contactSheet);
         sStatus.files.push_back(job.contactSheet);
         sStatus.extraJson.push_back("\"contact_sheet\":{\"file\":\"" + Headless::JsonEscape(job.contactSheet) +
                                     "\",\"size\":[" + std::to_string(sheet.width) + "," + std::to_string(sheet.height) +
                                     "],\"cells\":" + std::to_string(sSheet.Count()) +
                                     ",\"cell_width\":" + std::to_string(ContactSheet::kCellWidth) + "}");
      }
      ReportPlugins(sStatus, job.pluginParams, job.pluginState);
      sPhase = Phase::Done;
      HeadlessFinish(window, sStatus, sWall);
      return;
   }

   if (sPhase == Phase::Audio)
   {
      static float sL[kAudioMaxBlockFrames];
      static float sR[kAudioMaxBlockFrames];
      static float* sChannels[2] = { sL, sR };
      static std::vector<float> sInterleaved;

      const double rate = gHeadlessAudioRate;
      const double budgetStart = glfwGetTime();
      const int blockCap = OfflineAudioBlockFrames();
      while (sAudioLatency < 0 || sAudioDone < sAudioTotal + sAudioLatency)
      {
         // One video frame of graph time, then the audio that belongs to it:
         // the order the offline render pump runs in, so modulators and
         // anything else cooked per frame move exactly as they do in a take.
         ++frameId;
         Transport::Instance().SetOfflineVideoTime(job.start + (double)sAudioStep / (double)job.fps);
         ApplyModulationAndPalette(frameId);
         ArrangeSeekVideoSampleSources(Transport::Instance().Beats());
         for (GraphNode& gn : gNodes)
            if (!gn.node->bypassed)
               gn.node->CookIfNeeded(frameId);
         // Once a video frame, as the GUI's frame pump does: a plugin or node
         // whose latency changed since the topology was built gets PDC again.
         PollAudioLatencyChanges();
         if (sAudioLatency < 0)
            sAudioLatency = std::max(0, AudioEngine::Instance().OutputLatencySamples());
         sAudioStep++;

         const long long target = std::min(sAudioTotal + sAudioLatency,
                                           (long long)std::llround((double)sAudioStep * rate / (double)job.fps));
         while (sAudioDone < target)
         {
            const int n = (int)std::min<long long>(blockCap, target - sAudioDone);
            AudioBuffer buf;
            buf.channels = sChannels;
            buf.numChannels = 2;
            buf.numFrames = n;
            // Film events land at their own sample, inside this block, not on a video frame.
            while (sSchedNext < sSched.size() && sSched[sSchedNext].sample < sAudioDone + n)
            {
               const SchedEvent& se = sSched[sSchedNext++];
               NoteEvent e = se.ev;
               e.frameOffset = (int)std::max<long long>(0, se.sample - sAudioDone);
               se.queue->Push(e);
            }
            AudioEngine::Instance().ProcessOffline(buf);

            sInterleaved.assign((size_t)n * 2, 0.0f);
            if (sSinkRing != nullptr)
            {
               // One sink: what RunTopology just wrote into its capture ring,
               // not the sum of every sink that the device buffer holds.
               sSinkRing->Read(sInterleaved.data(), n * 2);
               for (int i = 0; i < n; i++)
               {
                  sL[i] = sInterleaved[(size_t)i * 2 + 0];
                  sR[i] = sInterleaved[(size_t)i * 2 + 1];
               }
            }
            else
               for (int i = 0; i < n; i++)
               {
                  sInterleaved[(size_t)i * 2 + 0] = sL[i];
                  sInterleaved[(size_t)i * 2 + 1] = sR[i];
               }
            // Leading latency samples are the graph's delay, not the patch's sound.
            const int skip = (int)std::clamp<long long>(sAudioLatency - sAudioDone, 0, n);
            if (skip < n)
            {
               sAnalyzer->Push(sL + skip, sR + skip, n - skip);
               if (sSummaryWav.IsOpen())
                  sSummaryWav.Append(sInterleaved.data() + (size_t)skip * 2, n - skip);
            }
            sAudioDone += n;
         }
         if (glfwGetTime() - budgetStart > 0.1)
            return;
      }

      if (sSinkRing != nullptr)
         sSinkRing->enabled.store(false, std::memory_order_relaxed);
      Transport::Instance().SetOfflineMode(false);
      Transport::Instance().SetPlaying(false);
      AudioEngine::Instance().SetOfflineTaps(nullptr);
      for (size_t i = 0; i < sTaps.size(); i++)
      {
         AudioFileWriter w;
         if (!w.Open(sStemInfo[i].file, gHeadlessAudioRate, 2, AudioFileWriter::Format::Wav))
            return fail("E_RENDER", "could not create " + sStemInfo[i].file);
         const std::vector<float>& L = sTaps[i].left;
         const std::vector<float>& R = sTaps[i].right;
         // A stem is its node's own output, ahead of PDC: keep the requested
         // length, not the latency tail the master needed.
         const size_t len = std::min(L.size(), (size_t)sAudioTotal);
         std::vector<float> inter(len * 2);
         for (size_t k = 0; k < len; k++)
         {
            inter[k * 2] = L[k];
            inter[k * 2 + 1] = R[k];
         }
         w.Append(inter.data(), (int)len);
         w.Close();
         sStatus.files.push_back(sStemInfo[i].file);
      }
      if (!sNotesJson.empty())
         sStatus.extraJson.push_back(sNotesJson);

      const AudioSummary::Result res = sAnalyzer->Finish();
      char range[96];
      std::snprintf(range, sizeof(range), "\"start\":%.6g,\"duration\":%.6g,", job.start, sAudioSeconds);
      const std::string context = std::string(range) + sAudioSource;
      {
         // The file carries everything; the status line repeats the headline
         // numbers so one read of stdout is enough to judge the take.
         std::ofstream f(job.out, std::ios::binary | std::ios::trunc);
         // A batch prints one status line for every job, so each file carries its own plugins block.
         std::string plugins;
         if (!job.batch.empty())
         {
            Headless::Status ps;
            ReportPlugins(ps, job.pluginParams, job.pluginState);
            for (const std::string& x : ps.extraJson)
               plugins += x + ",";
         }
         f << "{\"patch\":\"" << Headless::JsonEscape(job.patch) << "\"," << plugins << context << ","
           << AudioSummary::ToJson(res, true).substr(1) << "\n";
         f.close();
         if (!f)
            return fail("E_RENDER", "could not write " + job.out);
      }
      sStatus.files.push_back(job.out);
      if (sSummaryWav.IsOpen())
      {
         sSummaryWav.Close();
         sStatus.files.push_back(job.wavPath);
      }
      if (!job.diagnosticPng.empty())
      {
         std::string diagErr;
         if (!sAnalyzer->WriteDiagnosticPng(job.diagnosticPng, res, diagErr))
            return fail("E_RENDER", diagErr);
         sStatus.files.push_back(job.diagnosticPng);
         sStatus.extraJson.push_back("\"diagnostic_png\":\"" + Headless::JsonEscape(job.diagnosticPng) + "\"");
      }
      if (!job.batch.empty())
      {
         if (!sBatchRead)
         {
            sBatchRead = true;
            if (!readBatch())
               return fail("E_USAGE", "--batch: could not read " + job.batch);
         }
         if (sBatchNext < sBatch.size())
         {
            // The next job in this same process: load its patch the way the first one was (lenient, no strict pass),
            // and run Warm -> Audio again. The app, the plugin index and the audio engine stay up; that start was the cost.
            const BatchJob& b = sBatch[sBatchNext++];
            gHeadlessJob.patch = b.patch;
            gHeadlessJob.out = b.out;
            gHeadlessJob.wavPath = b.wav;
            gHeadlessJob.diagnosticPng.clear();
            Patch::Data data;
            std::string err;
            if (!Patch::Read(b.patch, data, err))
               return fail("E_LOAD", err);
            std::vector<Headless::Issue> ignored;
            PatchSchema::Resolve(data, MakeSchemaEnv(false), ignored);
            gHeadlessPatch = data;
            sStatus.files.clear();
            sStatus.extraJson.clear();
            sStatus.patch = b.patch;
            sStatus.out = b.out;
            sTicks = 0;
            sPrepTicks = 0;
            sPhase = Phase::Warm;
            SpawnSeed::ResetAll(); // the Audio phase seeks to job.start itself
            gNextNodeUid = 1;
            MovementStats::Live() = StatsAtStart();
            NoteCrashPatch(b.patch);
            LoadPatchFrom(b.patch);
            return;
         }
      }
      sStatus.audioSampleRate = rate;
      sStatus.audioFrames = sAudioTotal;
      sStatus.extraJson.push_back(context);
      sStatus.extraJson.push_back("\"audio_summary\":" + AudioSummary::ToJson(res, false));

      char num[64];
      if (res.nonFiniteFrames > 0)
      {
         std::snprintf(num, sizeof(num), "%lld", res.nonFiniteFrames);
         sStatus.warnings.push_back({ "W_NONFINITE", std::string(num) + " frames are NaN or infinite; the rest of the summary treats them as silence",
                                      0, -1, "bypass nodes back toward the source until the summary is clean; the last one bypassed made the NaN" });
      }
      if (res.clippedFrames > 0)
      {
         std::snprintf(num, sizeof(num), "%+.2f dBFS, %.3f%% of frames", AudioSummary::Db(res.samplePeak), res.clippedPercent);
         sStatus.warnings.push_back({ "W_CLIPPING", std::string("the signal reaches or passes full scale (sample peak ") + num +
                                                       "); a file written from it will distort",
                                      0, -1, "lower the level feeding the Audio Out / Output" });
      }
      if (!std::isfinite(res.integratedLufs))
         sStatus.warnings.push_back({ "W_SILENT", "the whole range is silent (nothing above -70 LUFS)", 0, -1,
                                      "check that a note or audio source is playing in this range" });
      ReportPlugins(sStatus, job.pluginParams, job.pluginState);
      sPhase = Phase::Done;
      HeadlessFinish(window, sStatus, sWall);
   }
}
}
