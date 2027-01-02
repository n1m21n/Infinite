// The person's side of the live screen: its settings, which layers are on it, and changing a layer by hand while
// the agent carries on with the rest. Main thread only.
#include "app/graph/Live.h"

#include "app/AppShared.h"
#include "app/graph/ApiRegistry.h"
#include "nodes/AudioNodes.h"
#include "nodes/FieldPixelNode.h"
#include "nodes/FieldPrimitiveNode.h"
#include "nodes/FieldSampleNode.h"
#include "nodes/FieldSynthNode.h"
#include "nodes/Sketch3DNode.h"

#include <algorithm>
#include <set>
#include <sstream>

namespace app
{
   // The command handlers under the agent's wrapper (Rpc.cpp).
   bool HandleRpcCommandUnguarded(const std::string& method, const nlohmann::json& params, nlohmann::json& outResult, std::string& outError);
}

namespace app::live
{
   namespace
   {
      using json = nlohmann::json;

      Settings sPrefs;
      std::set<uint64_t> sPinned, sHidden;

      IAudioSource* Sounding(const GraphNode& gn)
      {
         auto* source = dynamic_cast<IAudioSource*>(gn.node.get());
         return source != nullptr && source->GetAudioNode() != nullptr ? source : nullptr;
      }

      // A command run as the person: not refused by their own holds, and not counted as the agent's undo step.
      bool Do(const std::string& method, const json& params, json& out, std::string& error)
      {
         Acting acting;
         error.clear();
         return HandleRpcCommandUnguarded(method, params, out, error);
      }

      // A Field node's own parameters, which have no drawn range until the node has been on screen.
      const Field::ParamTable* DeclaredParams(INode* node)
      {
         if (auto* n = dynamic_cast<FieldSynthNode*>(node))
            return &n->GetParamTable();
         if (auto* n = dynamic_cast<FieldSampleNode*>(node))
            return &n->GetParamTable();
         if (auto* n = dynamic_cast<FieldPixelNode*>(node))
            return &n->GetParamTable();
         if (auto* n = dynamic_cast<FieldPrimitiveNode*>(node))
            return &n->GetParamTable();
         if (auto* n = dynamic_cast<Sketch3DNode*>(node))
            return &n->GetParamTable();
         return nullptr;
      }

      // Saved text keeps line breaks and backslashes escaped.
      std::string Unescape(const std::string& text)
      {
         std::string out;
         for (size_t i = 0; i < text.size(); i++)
            if (text[i] == '\\' && i + 1 < text.size() && (text[i + 1] == 'n' || text[i + 1] == '\\'))
               out += text[++i] == 'n' ? '\n' : '\\';
            else
               out += text[i];
         return out;
      }
   }

   namespace
   {
      // "cutoff 2800 to 5740", or just what was changed for code.
      std::string Said(const std::string& name, const std::string& before, const std::string& after)
      {
         const std::string key = name.rfind("p.", 0) == 0 ? name.substr(2) : name;
         if (name == "code")
            return key;
         return key + " " + ShortValue(before) + " to " + ShortValue(after);
      }

      // A value the person set: a drag is one change, from where it started to where it is.
      void NotedValue(uint64_t uid, const std::string& name, const std::string& before, const std::string& after, bool first)
      {
         if (!first)
            if (LogEntry* last = LastChange(); last != nullptr && last->person && !last->undone && last->was.size() == 1 &&
                                            last->was[0].uid == uid && last->was[0].name == name)
            {
               last->what = Said(name, last->was[0].value, after);
               return;
            }
         LogEntry c;
         c.person = true;
         c.uid = uid;
         c.what = Said(name, before, after);
         c.undoable = true;
         c.was.push_back({ uid, name, before });
         Note(std::move(c));
      }
   }

   Settings& Prefs() { return sPrefs; }

   namespace
   {
      bool sChat = false;
   }
   void ShowChat(bool on) { sChat = on; }
   bool ChatShown() { return sChat; }

   std::string SavePrefs()
   {
      const Settings& s = sPrefs;
      std::ostringstream out;
      for (int v : { s.size, (int)s.notes, (int)s.sound, s.barsBack, (int)s.names, (int)s.change, (int)s.senses, (int)s.code, s.fps,
                     (int)s.layers, s.take })
         out << v << ' ';
      return out.str();
   }

   void LoadPrefs(const std::string& text)
   {
      std::istringstream in(text);
      Settings s;
      int notes = 1, sound = 1, names = 1, change = 1, senses = 1, code = 1, layers = 0;
      if (!(in >> s.size >> notes >> sound >> s.barsBack >> names >> change >> senses >> code >> s.fps >> layers >> s.take))
         return;
      s.notes = notes != 0, s.sound = sound != 0, s.names = names != 0, s.change = change != 0;
      s.senses = senses != 0, s.code = code != 0, s.layers = layers != 0;
      s.size = std::clamp(s.size, 0, 2);
      s.barsBack = std::clamp(s.barsBack, 1, 4);
      s.fps = s.fps > 30 ? 60 : 30;
      s.take = std::clamp(s.take, 0, 2);
      sPrefs = s;
   }

   bool Pinned(uint64_t uid) { return sPinned.count(uid) > 0; }
   void SetPinned(uint64_t uid, bool on)
   {
      if (on ? sPinned.insert(uid).second : sPinned.erase(uid) > 0)
         RebuildAudioTopology();   // a pinned node runs and gets a lane even with nothing wired after it
      if (on)
         sHidden.erase(uid);
   }
   bool Hidden(uint64_t uid) { return sHidden.count(uid) > 0; }
   void SetHidden(uint64_t uid, bool on)
   {
      if (on != Hidden(uid))
         Noted(uid, on ? "hid it from the screen" : "put it back on the screen");
      if (on)
         sHidden.insert(uid);
      else
         sHidden.erase(uid);
   }
   int HiddenCount() { return (int)sHidden.size(); }
   void ShowAllLayers() { sHidden.clear(); }

   LayerInfo Inspect(uint64_t uid)
   {
      LayerInfo info;
      GraphNode* gn = FindNodeByUid(uid);
      if (gn == nullptr)
         return info;
      info.exists = true;
      info.name = NodeName(uid);
      info.sound = Sounding(*gn) != nullptr;
      if (auto* in = dynamic_cast<AudioInputNode*>(gn->node.get()))
      {
         info.input = true;
         info.inputs = AudioInOptions(in, info.chosen);
      }
      info.fault = gn->node->CodeError();
      const Field::ParamTable* declared = DeclaredParams(gn->node.get());
      if (declared != nullptr)
         for (const Field::ParamEntry& entry : declared->Params())
         {
            Control c;
            c.key = "p." + entry.name;
            c.label = entry.name;
            c.kind = "float";
            c.value = entry.value;
            c.min = entry.minValue;
            c.max = entry.maxValue;
            info.controls.push_back(std::move(c));
         }
      json out;
      std::string error;
      if (!Do("get_params", { { "index", gn->index }, { "full", true } }, out, error) || !out.contains("params"))
         return info;
      for (const auto& [key, entry] : out["params"].items())
      {
         const std::string value = entry.value("value", std::string());
         if (key == "code")
         {
            info.code = Unescape(value);
            continue;
         }
         if (!entry.contains("kind") || (declared != nullptr && key.rfind("p.", 0) == 0))
            continue;
         Control c;
         c.key = key;
         c.label = entry.value("label", key);
         // A mixer's strips are labelled with a bare number on the node, where the column says what it is.
         if (c.label.find_first_not_of("0123456789") == std::string::npos)
            c.label = "level " + c.label;
         c.kind = entry.value("kind", std::string("float"));
         c.options = entry.value("options", std::vector<std::string>());
         c.value = (float)std::strtod(value.c_str(), nullptr);
         c.min = entry.value("min", 0.0f);
         c.max = entry.value("max", 1.0f);
         c.driven = entry.value("modulated", false) || entry.value("expression", false);
         info.controls.push_back(std::move(c));
      }
      return info;
   }

   bool PersonSet(uint64_t uid, const std::string& name, const std::string& value, std::string& error, bool undoStep)
   {
      GraphNode* gn = FindNodeByUid(uid);
      if (gn == nullptr)
         return false;
      HoldKnob(uid, name);   // what they touch is theirs until they let go; the rest stays the agent's
      std::vector<std::pair<std::string, std::string>> raw;
      Patch::SaveParams(gn->node.get(), raw);
      const auto old = std::find_if(raw.begin(), raw.end(), [&](const auto& kv) { return kv.first.substr(kv.first.find(' ') + 1) == name; });
      const std::string before = old != raw.end() ? old->second : std::string();
      json out;
      const bool suppressed = gSuppressUndoCheckpoints;
      gSuppressUndoCheckpoints = suppressed || !undoStep;   // a drag is one undo step, not one a frame
      const bool ok = Do("set_param", { { "index", gn->index }, { "name", name }, { "value", value } }, out, error);
      gSuppressUndoCheckpoints = suppressed;
      if (ok && old != raw.end())
         NotedValue(uid, name, before, value, undoStep);
      return ok;
   }

   void PersonChooseInput(uint64_t uid, int choice, bool noted)
   {
      if (GraphNode* gn = FindNodeByUid(uid))
         if (auto* in = dynamic_cast<AudioInputNode*>(gn->node.get()))
         {
            int was = 0;
            const std::vector<std::string> options = AudioInOptions(in, was);
            SetHeld(uid, true);
            AudioInChoose(in, choice);
            if (!noted || choice == was || choice < 0 || choice >= (int)options.size())
               return;
            LogEntry c;
            c.person = true;
            c.uid = uid;
            c.what = "input " + options[choice];
            c.undoable = true;
            c.was.push_back({ uid, kInputChoice, std::to_string(was) });
            Note(std::move(c));
         }
   }

   void OpenInPatch(uint64_t uid)
   {
      GraphNode* gn = FindNodeByUid(uid);
      if (gn == nullptr)
         return;
      StopTake();
      ShowScreen(false);
      json out;
      std::string error;
      Do("focus", { { "index", gn->index } }, out, error);
   }

   std::vector<Source> SoundSources()
   {
      std::vector<Source> out;
      for (const GraphNode& gn : gNodes)
         if (Sounding(gn) != nullptr)
            out.push_back({ gn.uid, NodeName(gn.uid), gn.typeName });
      return out;
   }

   uint64_t AddInput(std::string& error)
   {
      json out;
      if (!Do("create_node", { { "typeName", "Audio In" }, { "category", "Utility" } }, out, error))
         return 0;
      const GraphNode* gn = FindNodeByIndex(out.value("index", -1));
      if (gn == nullptr)
         return 0;
      SetPinned(gn->uid, true);
      SetHeld(gn->uid, true);
      Noted(gn->uid, "added a microphone or line input");
      return gn->uid;
   }
}
