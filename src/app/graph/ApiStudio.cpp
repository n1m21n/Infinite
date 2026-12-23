// The studio side: a mixer's strips and inserts, recorded knob movements, presets, plugins and exports. Each command
// calls what the panel's own button calls.
#include "app/graph/ApiRegistry.h"

#include <algorithm>
#include <cmath>
#include <filesystem>

#include "app/AppShared.h"
#include "core/FactoryPresets.h"
#include "core/GestureRecorder.h"
#include "core/Modulation.h"
#include "nodes/AudioNodes.h"
#include "nodes/AudioPluginNode.h"
#include "nodes/EquationNode.h"
#include "nodes/FieldElementNode.h"
#include "nodes/FieldNotesNode.h"
#include "nodes/FieldPixelNode.h"
#include "nodes/FieldPrimitiveNode.h"
#include "nodes/FieldSynthNode.h"
#include "nodes/FormulaNode.h"
#include "nodes/Sketch3DNode.h"
#include "nodes/SketchNode.h"
#include "platform/Platform.h"

namespace app::api
{
   namespace
   {
      constexpr size_t kPair = 2;          // a [time, value] row
      constexpr size_t kMostListed = 400;  // rows in one answer

      GraphNode* NodeOf(const json& p, std::string& error)
      {
         const int i = ResolveNode(p.value("node", json("selected")), error);
         return i < 0 ? nullptr : FindNodeByIndex(i);
      }

      template <class T> T* Of(const json& p, const char* what, GraphNode*& gn, std::string& error)
      {
         gn = NodeOf(p, error);
         T* n = gn != nullptr ? dynamic_cast<T*>(gn->node.get()) : nullptr;
         if (gn != nullptr && n == nullptr)
            error = NodeTitle(*gn) + " is not a " + what;
         return n;
      }

      // ---- mixer --------------------------------------------------------------------------------------------------
      json StripRow(const MixerNode& m, int mixerIndex, int s)
      {
         json sends = json::array();
         for (int b = 0; b < m.SendBuses(); b++)
            sends.push_back(m.sendDb[b][s]);
         json inserts = json::array();
         for (int index : MixerPanelInsertChain(mixerIndex, s))
            if (GraphNode* g = FindNodeByIndex(index))
               inserts.push_back({ { "node", index }, { "name", NodeTitle(*g) }, { "on", !g->node->bypassed } });
         return { { "strip", s + 1 }, { "name", m.chName[s] }, { "gain", m.gainDb[s] }, { "trim", m.trimDb[s] }, { "pan", m.pan[s] },
                  { "mute", m.mute[s] }, { "solo", m.solo[s] }, { "solo_safe", m.soloSafe[s] }, { "pre_sends", m.sendPre[s] },
                  { "colour", m.chColor[s] }, { "sends", sends }, { "inserts", inserts }, { "level", m.ChannelLevel(s) } };
      }

      bool MixerRead(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = nullptr;
         auto* m = Of<MixerNode>(p, "Mixer", gn, error);
         if (m == nullptr)
            return false;
         json rows = json::array();
         for (int s = 0; s < m->numChannels; s++)
            rows.push_back(StripRow(*m, gn->index, s));
         out = { { "strips", rows }, { "master", m->masterDb }, { "level", m->Level() }, { "meters_running", m->MetersRunning() } };
         if (m->MetersRunning())
            out["loudness"] = { { "now", m->LoudnessMomentary() }, { "short", m->LoudnessShort() }, { "whole", m->LoudnessIntegrated() }, { "true_peak_db", m->TruePeakDb() } };
         return true;
      }

      bool StripOf(const json& p, const MixerNode& m, int& s, std::string& error)
      {
         s = p.value("strip", 0) - 1;
         if (s >= 0 && s < m.numChannels)
            return true;
         error = "strip is 1 to " + std::to_string(m.numChannels);
         return false;
      }

      bool MixerStrip(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = nullptr;
         auto* m = Of<MixerNode>(p, "Mixer", gn, error);
         int s = 0;
         if (m == nullptr || !StripOf(p, *m, s, error))
            return false;
         if (p.value("reset", false))
         {
            m->gainDb[s] = m->trimDb[s] = m->pan[s] = 0.0f;
            m->mute[s] = m->solo[s] = m->phase[s] = false;
         }
         if (p.contains("name"))
            m->chName[s] = p["name"].get<std::string>();
         if (p.contains("colour"))
            m->chColor[s] = (unsigned)p["colour"].get<int>();
         if (p.contains("solo_safe"))
            m->soloSafe[s] = p["solo_safe"].get<bool>();
         if (p.contains("pre_sends"))
            m->sendPre[s] = p["pre_sends"].get<bool>();
         out = StripRow(*m, gn->index, s);
         return true;
      }

      bool MixerMove(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = nullptr;
         auto* m = Of<MixerNode>(p, "Mixer", gn, error);
         int s = 0;
         if (m == nullptr || !StripOf(p, *m, s, error))
            return false;
         const int to = p.value("to", 0) - 1;
         const int mixer = gn->index;
         if (!p.contains("insert"))
         {
            if (to < 0 || to >= m->numChannels || !MixerPanelStripMove(mixer, s, to))
            {
               error = "to is a strip, 1 to " + std::to_string(m->numChannels);
               return false;
            }
            out = { { "strip", to + 1 } };
            return true;
         }
         const int n = (int)MixerPanelInsertChain(mixer, s).size(), i = p.value("insert", 0) - 1;
         if (i < 0 || i >= n || to < 0 || to >= n || !MixerPanelInsertMove(mixer, s, i, to))
         {
            error = n == 0 ? "that strip has no inserts" : "insert and to are places in the chain, 1 to " + std::to_string(n);
            return false;
         }
         out = { { "strip", s + 1 }, { "insert", to + 1 } };
         return true;
      }

      // ---- a recorded knob movement -------------------------------------------------------------------------------
      bool ControlOf(const json& p, GraphNode*& gn, int& param, std::string& error)
      {
         gn = NodeOf(p, error);
         if (gn == nullptr)
            return false;
         const std::string key = p.value("key", std::string());
         param = ParamIndexOfKeyOnNode(*gn, key);
         if (param < 0)
            param = ParamIndexOfKeyOnNode(*gn, "p." + key);
         if (param >= 0)
            return true;
         gParamProbeNode = gn->index;
         error = NodeTitle(*gn) + " has no control named '" + key + "' yet; if the name is right, retry on the next frame";
         return false;
      }

      bool GestureGet(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = nullptr;
         int param = -1;
         if (!ControlOf(p, gn, param, error))
            return false;
         const auto& all = GestureRecorder::Instance().Playbacks();
         const auto it = all.find({ gn->index, param });
         if (it == all.end())
         {
            error = "nothing is recorded on that control";
            return false;
         }
         const GestureRecorder::Playback& g = it->second;
         json points = json::array();
         const size_t step = std::max<size_t>(1, g.samples.size() / kMostListed);
         for (size_t i = 0; i < g.samples.size(); i += step)
            points.push_back({ g.samples[i].timeSec - g.samples.front().timeSec, g.samples[i].value });
         out = { { "points", points }, { "seconds", g.samples.empty() ? 0.0 : g.samples.back().timeSec - g.samples.front().timeSec },
                 { "speed", g.speed }, { "bend", g.curve }, { "lo", g.hasRangeOverride ? g.rangeLo : g.recordedMin },
                 { "hi", g.hasRangeOverride ? g.rangeHi : g.recordedMax } };
         return true;
      }

      bool GestureSet(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = nullptr;
         int param = -1;
         if (!ControlOf(p, gn, param, error))
            return false;
         GestureRecorder& rec = GestureRecorder::Instance();
         if (p.contains("points"))
         {
            GestureRecorder::Playback g;
            for (const json& q : p["points"])
            {
               if (!q.is_array() || q.size() < kPair || !q[0].is_number() || !q[1].is_number() ||
                   (!g.samples.empty() && q[0].get<double>() <= g.samples.back().timeSec))
               {
                  error = "points is a list of [seconds, value], later each time";
                  return false;
               }
               g.samples.push_back({ q[1].get<float>(), q[0].get<double>() });
            }
            if (g.samples.size() < kPair)
            {
               error = "a movement needs at least two points";
               return false;
            }
            const auto [lo, hi] = std::minmax_element(g.samples.begin(), g.samples.end(), [](const auto& a, const auto& b) { return a.value < b.value; });
            g.recordedMin = lo->value, g.recordedMax = hi->value;
            g.startTime = GestureClockNow();
            rec.SetPlayback(gn->index, param, std::move(g));
         }
         else if (rec.Playbacks().count({ gn->index, param }) == 0)
         {
            error = "nothing is recorded on that control: give points";
            return false;
         }
         if (p.contains("speed"))
            rec.SetPlaybackSpeed(gn->index, param, p["speed"].get<float>());
         if (p.contains("bend"))
            rec.SetPlaybackCurve(gn->index, param, p["bend"].get<float>());
         if (p.contains("lo") && p.contains("hi"))
            rec.SetPlaybackRange(gn->index, param, p["lo"].get<float>(), p["hi"].get<float>());
         return GestureGet(p, out, error);
      }

      bool GestureRemove(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = nullptr;
         int param = -1;
         if (!ControlOf(p, gn, param, error))
            return false;
         GestureRecorder::Instance().StopPlayback(gn->index, param);
         out = { { "removed", true } };
         return true;
      }

      // ---- presets ------------------------------------------------------------------------------------------------
      template <class T> bool Presets(INode* node, const std::vector<std::string>*& names, std::function<void(int)>& pick, int& now)
      {
         auto* n = dynamic_cast<T*>(node);
         if (n == nullptr)
            return false;
         names = &T::PresetNames();
         now = n->presetIndex;
         pick = [n](int i) { n->presetIndex = i, n->LoadPreset(i); };
         return true;
      }

      bool Preset(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeOf(p, error);
         if (gn == nullptr)
            return false;
         INode* n = gn->node.get();
         const std::vector<std::string>* names = nullptr;
         std::function<void(int)> pick;
         int now = 0;
         if (!Presets<EquationNode>(n, names, pick, now) && !Presets<FieldElementNode>(n, names, pick, now) && !Presets<FieldNotesNode>(n, names, pick, now) &&
             !Presets<FieldPixelNode>(n, names, pick, now) && !Presets<FieldPrimitiveNode>(n, names, pick, now) && !Presets<FieldSynthNode>(n, names, pick, now) &&
             !Presets<FormulaNode>(n, names, pick, now) && !Presets<Sketch3DNode>(n, names, pick, now) && !Presets<SketchNode>(n, names, pick, now))
         {
            // The factory presets (Gold, Glass and the rest of the materials, and the instruments').
            if (const auto* factory = FactoryPresets::For(gn->typeName))
            {
               json list = json::array();
               int found = -1;
               for (size_t i = 0; i < factory->size(); i++)
               {
                  list.push_back((*factory)[i].name);
                  if (p.contains("name") && (*factory)[i].name == p["name"].get<std::string>())
                     found = (int)i;
               }
               if (p.contains("name") && found < 0)
               {
                  error = "no preset called '" + p["name"].get<std::string>() + "'; call without name for the list";
                  return false;
               }
               if (found >= 0)
               {
                  FactoryPresets::Apply(n, gn->typeName, found);
                  gPatchDirty = true;
               }
               out = { { "presets", list }, { "now", found >= 0 ? (*factory)[(size_t)found].name : std::string() } };
               return true;
            }
            error = NodeTitle(*gn) + " has no named presets; its settings are controls (get_params), and field.save keeps a kernel";
            return false;
         }
         if (p.contains("name"))
         {
            const auto it = std::find(names->begin(), names->end(), p["name"].get<std::string>());
            if (it == names->end())
            {
               error = "no preset called '" + p["name"].get<std::string>() + "'; call without name for the list";
               return false;
            }
            pick(now = (int)(it - names->begin()));
         }
         out = { { "presets", *names }, { "now", now >= 0 && now < (int)names->size() ? (*names)[now] : std::string() } };
         return true;
      }

      // ---- plugins ------------------------------------------------------------------------------------------------
      bool PluginLoad(const json& p, json& out, std::string& error)
      {
         std::vector<Platform::PluginDesc> all;
         Platform::EnumerateAudioUnits(all);
         const std::string want = p.value("name", std::string());
         if (want.empty())
         {
            json rows = json::array();
            for (size_t i = 0; i < all.size() && i < kMostListed; i++)
               rows.push_back({ { "name", all[i].name }, { "by", all[i].manufacturer } });
            out = { { "plugins", rows } };
            return true;
         }
         GraphNode* gn = nullptr;
         auto* n = Of<AudioPluginNode>(p, "plugin node", gn, error);
         if (n == nullptr)
            return false;
         const auto it = std::find_if(all.begin(), all.end(), [&](const auto& d) { return d.name == want; });
         if (it == all.end())
         {
            error = "no plugin called '" + want + "' is installed; call without name for the list";
            return false;
         }
         n->LoadPlugin(*it);
         out = { { "loading", want } };
         return true;
      }

      bool PluginControl(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = nullptr;
         auto* n = Of<AudioPluginNode>(p, "plugin node", gn, error);
         if (n == nullptr)
            return false;
         if (n->IsLoading() || n->AvailableParams().empty())
         {
            error = n->IsLoading() ? "the plugin is still loading; retry in a moment" : "no plugin is loaded, or it has no controls";
            return false;
         }
         const std::string want = p.value("name", std::string());
         json rows = json::array();
         for (const auto& c : n->AvailableParams())
         {
            if (want.empty() && rows.size() < kMostListed)
               rows.push_back({ { "name", c.displayName }, { "lo", c.minValue }, { "hi", c.maxValue }, { "unit", c.unit } });
            if (want.empty() || c.displayName != want)
               continue;
            // Mapped first, so the control shows on the node and is saved with the patch.
            const int slot = n->MapParameter(c.address);
            if (slot < 0)
            {
               error = "every slot for a plugin control is taken on this node";
               return false;
            }
            if (p.contains("value"))
               n->mappings[slot].value = std::clamp(p["value"].get<float>(), c.minValue, c.maxValue);
            out = { { "name", want }, { "value", n->mappings[slot].value }, { "lo", c.minValue }, { "hi", c.maxValue }, { "slot", slot + 1 } };
            return true;
         }
         if (!want.empty())
         {
            error = "the plugin has no control called '" + want + "'; call without name for the list";
            return false;
         }
         out = { { "controls", rows } };
         return true;
      }

      // ---- exports ------------------------------------------------------------------------------------------------
      json JobRow(const ArrangeRenderJob& j)
      {
         static const char* const kStates[] = { "waiting", "rendering", "finishing", "done", "failed", "stopped" };
         return { { "id", j.id }, { "path", j.path }, { "state", kStates[std::clamp(j.status, 0, (int)std::size(kStates) - 1)] },
                  { "frames_done", j.framesDone }, { "frames", j.framesTotal }, { "message", j.message } };
      }

      bool ExportStart(const json& p, json& out, std::string& error)
      {
         const std::string asked = p.value("path", std::string());
         const std::string ext = std::filesystem::path(asked).extension().string();
         const bool sound = ext == ".wav";
         if (!sound && ext != ".mp4" && ext != ".mov")
         {
            error = "path ends in .mp4, .mov or .wav (sound only)";
            return false;
         }
         ArrangeRenderJob job = ArrangeRenderJobFromSettings(-1, -1, ArrangeRenderUniquePath(asked));
         if (p.contains("from") || p.contains("to"))
         {
            job.rangeKind = kArrangeRangeCustom;
            job.startTick = Arrange::BeatsToTicks(p.value("from", 0.0));
            if (p.contains("to"))
               job.endTick = Arrange::BeatsToTicks(p["to"].get<double>());
         }
         if (job.endTick <= job.startTick)
         {
            error = "nothing to export: the timeline is empty there, so give from and to in beats";
            return false;
         }
         job.format = sound ? 2 : ext == ".mov" ? 1 : 0;
         if (sound)
            job.videoSource = kArrangeVideoNone;
         else if (job.videoSource == kArrangeVideoNone)
         {
            error = "the timeline has no picture in that range: put a video clip on it, or export a .wav";
            return false;
         }
         if (!p.value("sound", true))
            job.audioSource = kArrangeAudioNone;
         job.width = p.value("width", job.width) / 2 * 2;   // video sizes are even
         job.height = p.value("height", job.height) / 2 * 2;
         job.fps = p.value("fps", job.fps);
         job.id = gArrangeRenderNextJobId++;
         gArrangeRenderQueue.push_back(job);
         gArrangeRenderQueueRunning = true;
         out = JobRow(gArrangeRenderQueue.back());
         out["seconds"] = ArrangeRenderTickSeconds(job.endTick) - ArrangeRenderTickSeconds(job.startTick);
         return true;
      }

      bool ExportList(const json&, json& out, std::string&)
      {
         json rows = json::array();
         for (const ArrangeRenderJob& j : gArrangeRenderQueue)
            rows.push_back(JobRow(j));
         out = { { "exports", rows }, { "busy", ArrangeRenderBusy() } };
         return true;
      }

      bool ExportStop(const json& p, json& out, std::string& error)
      {
         if (p.value("all", false))
            ArrangeRenderCancelAll();
         else
            ArrangeRenderCancelActive();
         return ExportList(p, out, error);
      }
   }

   void DeclareStudio()
   {
      const auto add = [](const char* name, const char* area, const char* about, const char* args, const char* returns, const char* example, bool edits,
                          Cost cost, Run run, bool ownUndo = false) {
         Command c { name, area, about, args, returns, example, edits, cost, std::move(run), {} };
         c.where = "ApiStudio.cpp";
         c.ownUndo = ownUndo;
         Declare(std::move(c), "src/app/graph/ApiStudio.cpp");
      };
      add("mixer.read", "mixer", "A mixer as it stands: every strip's settings, sends and inserts, its level now, and the loudness of the mix",
          "node:node! {a Mixer}", "strips, master, level, loudness while the meters run", R"j({"node":"mixer"})j", false, Cost::Instant, MixerRead);
      add("mixer.strip", "mixer", "Name, colour or reset a strip, keep it out of solo, or take its sends before the fader",
          "node:node! strip:int! {from 1} name:text {empty for the automatic name} colour:int {0xRRGGBB; 0 is automatic} solo_safe:bool pre_sends:bool reset:bool=false {gain, trim, pan, mute, solo, phase}",
          "the strip", R"j({"node":"mixer","strip":1,"name":"kick"})j", true, Cost::Instant, MixerStrip);
      add("mixer.move", "mixer", "Move a strip to another place, or an insert up and down its strip's chain",
          "node:node! strip:int! {from 1} to:int! {the new place, from 1} insert:int {which insert; without it the strip moves}",
          "strip, insert", R"j({"node":"mixer","strip":2,"to":1})j", true, Cost::Instant, MixerMove, true);
      add("gesture.get", "modulation", "The knob movement recorded on a control", "node:node! key:text!", "points as [seconds, value], speed, bend, lo, hi",
          R"j({"node":"move","key":"offsetX"})j", false, Cost::Instant, GestureGet);
      add("gesture.set", "modulation", "Record a knob movement by its points, looping, or change one that is there",
          "node:node! key:text! points:list {[seconds, value], later each time} speed:number bend:number[-1,1] lo:number {with hi: the range it plays over} hi:number",
          "points, seconds, speed, bend, lo, hi", R"j({"node":"move","key":"offsetX","points":[[0,0],[1,2],[2,0]]})j", true, Cost::Instant, GestureSet);
      add("gesture.remove", "modulation", "Take a recorded movement off a control", "node:node! key:text!", "removed", R"j({"node":"move","key":"offsetX"})j", true,
          Cost::Instant, GestureRemove);
      add("preset", "instruments", "A node's named presets, and pick one by name", "node:node! name:text {without it, only the list}", "presets, now",
          R"j({"node":"synth"})j", true, Cost::Instant, Preset);
      add("plugin.load", "instruments", "The installed audio plugins, and load one into a plugin node by name", "node:node name:text {without it, only the list}",
          "plugins, or loading", R"j({})j", true, Cost::Cook, PluginLoad);
      add("plugin.control", "instruments", "A loaded plugin's controls; set one by name, which also puts it on the node", "node:node! name:text value:number",
          "controls, or name, value, lo, hi", R"j({"node":"plugin"})j", true, Cost::Instant, PluginControl);
      add("export.start", "render", "Write the timeline to a video or sound file; it runs while the window stays open, and never writes over a file",
          "path:text! {.mp4, .mov or .wav} from:number {beats; else the timeline's own range} to:number width:int[16,8192] height:int[16,8192] fps:int[1,240] sound:bool=true",
          "id, path, state, seconds", R"j({"path":"take.mp4","from":0,"to":16,"width":1280,"height":720,"fps":30})j", false, Cost::Render, ExportStart);
      add("export.list", "render", "How far each export is", "", "exports with state and frames, busy", R"j({})j", false, Cost::Instant, ExportList);
      add("export.stop", "render", "Stop the export that is running", "all:bool=false {the waiting ones too}", "exports, busy", R"j({})j", false, Cost::Instant, ExportStop);
   }
}
