#include "PatchSchema.h"
#include "audio/NoteEventQueue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>

namespace PatchSchema
{
   namespace
   {
      std::string Lower(std::string s)
      {
         for (char& c : s)
            c = (char)std::tolower((unsigned char)c);
         return s;
      }

      int EditDistance(const std::string& a, const std::string& b)
      {
         std::vector<int> prev(b.size() + 1), cur(b.size() + 1);
         for (size_t j = 0; j <= b.size(); j++)
            prev[j] = (int)j;
         for (size_t i = 1; i <= a.size(); i++)
         {
            cur[0] = (int)i;
            for (size_t j = 1; j <= b.size(); j++)
               cur[j] = std::min({ prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1) });
            std::swap(prev, cur);
         }
         return prev[b.size()];
      }

      std::string Num(float v)
      {
         char buf[48];
         std::snprintf(buf, sizeof(buf), "%.9g", v);
         return buf;
      }

      std::string Q(const std::string& s) { return "\"" + Headless::JsonEscape(s) + "\""; }

      std::string Join(const std::vector<std::string>& v)
      {
         std::string s;
         for (size_t i = 0; i < v.size(); i++)
            s += (i ? ", " : "") + v[i];
         return s;
      }

      Headless::Issue Make(const char* code, const std::string& msg, int line, int node, const std::string& hint = "")
      {
         Headless::Issue is;
         is.code = code;
         is.message = msg;
         is.line = line;
         is.node = node;
         is.hint = hint;
         return is;
      }
   }

   std::vector<std::string> SlotNames(const TypeSchema& t)
   {
      std::vector<std::string> out;
      std::set<std::string> used;
      for (const SlotInfo& in : t.inputs)
      {
         std::string n;
         bool gap = false;
         for (char ch : in.label)
         {
            const unsigned char c = (unsigned char)ch;
            if (std::isalnum(c))
            {
               if (gap && !n.empty())
                  n += '_';
               gap = false;
               n += (char)std::tolower(c);
            }
            else
               gap = true;
         }
         if (n.empty())
            n = "input";
         else if (std::isdigit((unsigned char)n[0]))
            n = "in_" + n;
         std::string unique = n;
         for (int k = 2; !used.insert(unique).second; k++)
            unique = n + "_" + std::to_string(k);
         out.push_back(unique);
      }
      return out;
   }

   void Resolve(Patch::Data& data, const Env& env, std::vector<Headless::Issue>& errors)
   {
      if (!data.hasNamedRefs)
         return;
      std::map<std::string, int> ids;
      std::vector<std::string> idPool;
      for (Patch::NodeRecord& n : data.nodes)
      {
         if (n.id.empty())
            continue;
         bool ok = !std::isdigit((unsigned char)n.id[0]);
         for (char ch : n.id)
            ok = ok && (std::isalnum((unsigned char)ch) || ch == '_');
         if (!ok)
         {
            errors.push_back(Make("E_BAD_ID", "'" + n.id + "' is not a valid id", n.idLine, n.index,
                                  "an id starts with a letter or _ and holds letters, digits and _"));
            continue;
         }
         if (!ids.insert({ n.id, n.index }).second)
         {
            errors.push_back(Make("E_DUPLICATE_ID", "id '" + n.id + "' is used by two nodes", n.idLine, n.index,
                                  "give every node its own id"));
            continue;
         }
         idPool.push_back(n.id);
      }

      std::map<int, const Patch::NodeRecord*> byIndex;
      for (const Patch::NodeRecord& n : data.nodes)
         byIndex.insert({ n.index, &n });

      auto node = [&](std::string& word, int& index, int line) {
         if (word.empty())
            return;
         auto it = ids.find(word);
         if (it == ids.end())
         {
            const std::vector<std::string> near = Nearest(word, idPool, 3);
            errors.push_back(Make("E_BAD_REF", "no node has the id '" + word + "'", line, -1,
                                  near.empty() ? "add an `id " + word + "` line to the node" : "did you mean: " + Join(near)));
         }
         else
            index = it->second;
         word.clear();
      };
      auto slot = [&](std::string& word, int dstIndex, int& out, int line) {
         if (word.empty())
            return;
         auto nd = byIndex.find(dstIndex);
         const TypeSchema* t = nd == byIndex.end() || !env.schema ? nullptr : env.schema(nd->second->typeName);
         bool found = false;
         std::vector<std::string> names;
         if (t != nullptr)
         {
            names = SlotNames(*t);
            for (size_t i = 0; i < names.size(); i++)
               if (names[i] == word)
               {
                  out = t->inputs[i].slot;
                  found = true;
                  break;
               }
         }
         // A pin only this node's saved state has (a Mixer set to 12
         // channels, a Plugin holding an instrument): ask the instance.
         if (!found && t != nullptr && env.instanceSchema)
            if (const TypeSchema* inst = env.instanceSchema(*nd->second))
            {
               const std::vector<std::string> instNames = SlotNames(*inst);
               for (size_t i = 0; i < instNames.size() && !found; i++)
                  if (instNames[i] == word)
                  {
                     out = inst->inputs[i].slot;
                     found = true;
                  }
               if (!found)
                  names = instNames;
            }
         if (!found && t != nullptr)
            errors.push_back(Make("E_BAD_REF", "'" + word + "' is not an input of " + t->name, line, dstIndex,
                                  "inputs: " + Join(names)));
         word.clear();
      };
      // An output label, as `--describe` lists it (Audio Analyze: level, low, ...). A number
      // never reaches here: ReadRef keeps digits as the index, so Note Router's "1" is output 1.
      auto output = [&](std::string& word, int srcIndex, int& out, int line) {
         if (word.empty())
            return;
         auto nd = byIndex.find(srcIndex);
         const TypeSchema* t = nd == byIndex.end() || !env.schema ? nullptr : env.schema(nd->second->typeName);
         std::vector<std::string> labels;
         bool found = false;
         if (t != nullptr)
            for (size_t i = 0; i < t->outputs.size(); i++)
            {
               labels.push_back(t->outputs[i].label);
               if (!found && Lower(t->outputs[i].label) == Lower(word))
               {
                  out = (int)i;
                  found = true;
               }
            }
         // An unknown source type is E_UNKNOWN_TYPE's to report; a dangling one E_DANGLING's.
         if (!found && t != nullptr)
            errors.push_back(Make("E_BAD_REF", "'" + word + "' is not an output of " + t->name, line, srcIndex,
                                  labels.empty() ? t->name + " has no outputs" : "outputs: " + Join(labels)));
         word.clear();
      };
      auto cable = [&](Patch::CableRecord& c) {
         node(c.dstRef, c.dstIndex, c.line);
         node(c.srcRef, c.srcIndex, c.line);
         slot(c.slotRef, c.dstIndex, c.dstSlot, c.line);
         output(c.outRef, c.srcIndex, c.srcOutput, c.line);
      };
      for (Patch::CableRecord& c : data.cables)
         cable(c);
      for (Patch::CableRecord& c : data.geometry)
         cable(c);
      for (Patch::CableRecord& c : data.audio)
         cable(c);
      for (Patch::CableRecord& c : data.notes)
         cable(c);
      for (Patch::ModRecord& m : data.modulation)
      {
         node(m.dstRef, m.dstIndex, m.line);
         node(m.srcRef, m.srcIndex, m.line);
         output(m.outRef, m.srcIndex, m.srcOutput, m.line);
      }
      for (Patch::PaletteRecord& p : data.palette)
      {
         node(p.dstRef, p.dstIndex, 0);
         node(p.srcRef, p.srcIndex, 0);
      }
      for (Patch::ExprRecord& e : data.expressions)
         node(e.dstRef, e.dstIndex, e.line);
      data.hasNamedRefs = false;
   }

   void ResolveKeys(Patch::Data& data, const Env& env, std::vector<Headless::Issue>& errors)
   {
      if (!data.hasKeyRefs)
         return;
      std::map<int, const Patch::NodeRecord*> byIndex;
      for (const Patch::NodeRecord& n : data.nodes)
         byIndex.insert({ n.index, &n });
      auto key = [&](const std::string& word, int dstIndex, int& out, int line) -> bool {
         auto nd = byIndex.find(dstIndex);
         if (nd == byIndex.end())
            return true; // E_DANGLING is Validate's to report
         const std::string& type = nd->second->typeName;
         const int idx = env.paramIndexOfKey ? env.paramIndexOfKey(type, word) : -2;
         if (idx >= 0)
         {
            out = idx;
            return true;
         }
         const std::vector<std::string> pool = env.modulatableKeys ? env.modulatableKeys(type) : std::vector<std::string>();
         errors.push_back(Make("E_BAD_KEY",
                               idx == -2 ? "cannot look up '" + word + "': " + type + " could not be drawn here"
                                         : "'" + word + "' is not a modulatable control of " + type,
                               line, dstIndex, pool.empty() ? "" : "did you mean: " + Join(Nearest(word, pool, 3))));
         return false;
      };
      for (Patch::ModRecord& m : data.modulation)
         if (!m.dstKey.empty() && key(m.dstKey, m.dstIndex, m.dstParam, m.line))
            m.dstKey.clear();
      for (Patch::ExprRecord& e : data.expressions)
         if (!e.dstKey.empty() && key(e.dstKey, e.dstIndex, e.dstParam, e.line))
            e.dstKey.clear();
      for (Patch::NodeRecord& n : data.nodes)
         for (size_t i = 0; i < n.params.size(); i++)
         {
            std::string& value = n.params[i].second;
            if (n.params[i].first.size() < 3 || n.params[i].first[0] != 'i' || value.empty())
               continue;
            char* end = nullptr;
            std::strtod(value.c_str(), &end);
            if (end != value.c_str() && *end == '\0')
               continue;
            const std::string k = n.params[i].first.substr(2);
            const int line = i < n.paramLines.size() ? n.paramLines[i] : n.line;
            const std::vector<std::string> opts = env.optionsOf ? env.optionsOf(n.typeName, k) : std::vector<std::string>();
            int found = -1;
            for (size_t o = 0; o < opts.size(); o++)
               if (Lower(opts[o]) == Lower(value))
                  found = (int)o;
            if (found >= 0)
               value = std::to_string(found);
            else
               errors.push_back(Make("E_BAD_VALUE",
                                     opts.empty() ? "'" + value + "' is not a number, and " + k + " has no named options"
                                                  : "'" + value + "' is not an option of " + k,
                                     line, n.index, opts.empty() ? "write the number" : "did you mean: " + Join(Nearest(value, opts, 3))));
         }
      bool left = false;
      for (const Patch::ModRecord& m : data.modulation)
         left = left || !m.dstKey.empty();
      for (const Patch::ExprRecord& e : data.expressions)
         left = left || !e.dstKey.empty();
      data.hasKeyRefs = left;
   }

   std::string ParamKindName(char kind)
   {
      switch (kind)
      {
      case 'f': return "float";
      case 'i': return "int";
      case 'b': return "bool";
      case 'c': return "color";
      case 's': return "text";
      }
      return "unknown";
   }

   std::vector<std::string> Nearest(const std::string& word, const std::vector<std::string>& pool, size_t n)
   {
      const std::string w = Lower(word);
      std::vector<std::pair<int, std::string>> scored;
      for (const std::string& p : pool)
      {
         const std::string lp = Lower(p);
         int d = EditDistance(w, lp);
         // A name that merely contains the word is a better hint than its distance says.
         if (!w.empty() && lp.find(w) != std::string::npos)
            d = std::min(d, 1 + (int)(lp.size() - w.size()) / 4);
         scored.push_back({ d, p });
      }
      std::stable_sort(scored.begin(), scored.end(),
                       [](const auto& a, const auto& b) { return a.first < b.first; });
      std::vector<std::string> out;
      for (size_t i = 0; i < scored.size() && i < n; i++)
         out.push_back(scored[i].second);
      return out;
   }

   std::string ClassifyAction(const std::string& label)
   {
      std::string l;
      for (char c : label)
         l += (char)std::tolower((unsigned char)c);
      auto has = [&](const char* w) { return l.find(w) != std::string::npos; };
      if (has("random") || has("reset") || has("clear") || has("default") || has("shuffle") || has("mutate"))
         return "randomizes or resets params (use --set or a seed)";
      if (has("load") || has("open") || has("browse") || has("choose") || has("import") || has("select file") ||
          has("pick") || has("replace"))
         return "sets a file path (write the key instead)";
      if (has("record") || has("learn") || has("train") || has("editor") || has("capture") || has("calibrat") ||
          has("scan") || has("tap") || has("panic") || has("midi"))
         return "UI-only (live state, not saved with the patch)";
      return "unclassified";
   }

   std::string ToJson(const TypeSchema& t)
   {
      std::string s = "{\"type\":" + Q(t.name) + ",\"category\":" + Q(t.category);
      s += ",\"hardware_driven\":" + std::string(t.hardwareDriven ? "true" : "false");
      s += ",\"live_input\":" + std::string(t.liveInput ? "true" : "false");
      s += ",\"machine_dependent\":" + std::string(t.machineDependent ? "true" : "false");
      s += ",\"profile_dependent\":" + std::string(t.profileDependent ? "true" : "false");
      s += ",\"can_bypass\":" + std::string(t.canBypass ? "true" : "false");
      s += ",\"params\":[";
      for (size_t i = 0; i < t.params.size(); i++)
      {
         const ParamInfo& p = t.params[i];
         s += (i ? "," : "") + std::string("{\"key\":") + Q(p.key) + ",\"tag\":\"" + std::string(1, p.kind) +
              "\",\"kind\":" + Q(ParamKindName(p.kind)) + ",\"default\":" + Q(p.def) + "}";
      }
      s += "],\"inputs\":[";
      const std::vector<std::string> slotNames = SlotNames(t);
      for (size_t i = 0; i < t.inputs.size(); i++)
      {
         const SlotInfo& in = t.inputs[i];
         s += (i ? "," : "") + std::string("{\"slot\":") + std::to_string(in.slot) + ",\"kind\":" + Q(in.kind) +
              ",\"label\":" + Q(in.label) + ",\"name\":" + Q(slotNames[i]) + "}";
      }
      s += "],\"outputs\":[";
      for (size_t i = 0; i < t.outputs.size(); i++)
         s += (i ? "," : "") + std::string("{\"output\":") + std::to_string(i) + ",\"kind\":" + Q(t.outputs[i].kind) +
              ",\"label\":" + Q(t.outputs[i].label) + "}";
      s += "],\"modulatable\":[";
      for (size_t i = 0; i < t.modulatable.size(); i++)
      {
         const ModulatableInfo& m = t.modulatable[i];
         s += (i ? "," : "") + std::string("{\"index\":") + std::to_string(m.index) + ",\"label\":" + Q(m.label) +
              (m.key.empty() ? "" : ",\"key\":" + Q(m.key)) +
              ",\"min\":" + Num(m.minValue) + ",\"max\":" + Num(m.maxValue) + ",\"step\":" + Num(m.step);
         if (m.isBool)
            s += ",\"bool\":true";
         if (m.isEnum)
         {
            s += ",\"enum\":[";
            for (size_t k = 0; k < m.enumOptions.size(); k++)
               s += (k ? "," : "") + Q(m.enumOptions[k]);
            s += "]";
         }
         s += "}";
      }
      s += "],\"rows\":[";
      {
         bool firstRow = true;
         for (const ParamInfo& p : t.params)
         {
            const ControlInfo* c = nullptr;
            for (const ControlInfo& ci : t.controls)
               if (ci.key == p.key)
                  c = &ci;
            s += (firstRow ? "" : ",") + std::string("{\"key\":") + Q(p.key) + ",\"tag\":\"" + std::string(1, p.kind) +
                 "\",\"kind\":" + Q(ParamKindName(p.kind)) + ",\"default\":" + Q(p.def);
            firstRow = false;
            s += ",\"label\":" + (c && !c->label.empty() ? Q(c->label) : std::string("null"));
            s += c && c->hasRange ? ",\"min\":" + Num(c->minValue) + ",\"max\":" + Num(c->maxValue) + ",\"step\":" + Num(c->step)
                                  : std::string(",\"min\":null,\"max\":null,\"step\":null");
            s += ",\"options\":[";
            if (c)
               for (size_t k = 0; k < c->options.size(); k++)
                  s += (k ? "," : "") + Q(c->options[k]);
            s += "],\"modulatable_index\":" + (c && c->index >= 0 ? std::to_string(c->index) : std::string("null"));
            // ui: a widget registers this key when the node is drawn at its defaults. false = none did
            // (internal state, a plain control, or a control the current mode hides); null = not probed.
            s += std::string(",\"ui\":") + (!t.controlsKnown ? "null" : (c && !c->label.empty() ? "true" : "false")) + "}";
         }
      }
      s += "],\"actions\":[";
      for (size_t i = 0; i < t.actions.size(); i++)
         s += (i ? "," : "") + std::string("{\"label\":") + Q(t.actions[i].label) + ",\"effect\":" + Q(t.actions[i].effect) + "}";
      s += "],\"join\":{\"registered\":" + std::to_string(t.joinRegistered) + ",\"keyed\":" + std::to_string(t.joinKeyed) + "}}";
      return s;
   }

   void Validate(const Patch::Data& data, const Env& env, std::vector<Headless::Issue>& errors,
                 std::vector<Headless::Issue>& warnings)
   {
      std::map<int, const Patch::NodeRecord*> byIndex;
      std::map<uint64_t, int> uidSeen;
      for (const Patch::NodeRecord& n : data.nodes)
      {
         // A headless load keeps the file's indices (ApplyPatchData keepIndices), so they must
         // be ones a live node can carry.
         if (n.index < 1 || n.index > Patch::kMaxNodeIndex)
            errors.push_back(Make("E_BAD_INDEX", "node index " + std::to_string(n.index) + " is out of range", n.line, n.index,
                                  "use an index from 1 to " + std::to_string(Patch::kMaxNodeIndex)));
         if (!byIndex.insert({ n.index, &n }).second)
            errors.push_back(Make("E_DUPLICATE_INDEX", "node index " + std::to_string(n.index) + " is used twice",
                                  n.line, n.index, "give every node its own index"));
         if (n.uid != 0 && !uidSeen.insert({ n.uid, n.index }).second)
            warnings.push_back(Make("W_DUPLICATE_UID", "uid " + std::to_string(n.uid) + " is shared by two nodes", n.line, n.index));

         const TypeSchema* t = env.schema(n.typeName);
         if (t == nullptr)
         {
            errors.push_back(Make("E_UNKNOWN_TYPE", "unknown node type '" + n.typeName + "'", n.line, n.index,
                                  "did you mean: " + Join(Nearest(n.typeName, env.allTypes, 3))));
            continue;
         }
         if (n.bypassed && !t->canBypass)
         {
            Headless::Issue is = Make("W_BYPASS_IGNORED",
                                      t->name + " cannot be bypassed (it has more than one input, or it is an instrument with no pass-through), so bypassed=1 is ignored and the node stays on",
                                      n.line, n.index, "remove the node or its cables to switch it off; only single-input nodes can be bypassed");
            warnings.push_back(is);
         }
         std::set<std::string> seenKeys;
         std::vector<std::string> keys;
         for (const ParamInfo& p : t->params)
            keys.push_back(p.key);
         for (size_t i = 0; i < n.params.size(); i++)
         {
            const std::string& full = n.params[i].first; // "f radius"
            const int line = i < n.paramLines.size() ? n.paramLines[i] : n.line;
            if (full.size() < 3)
               continue;
            const char kind = full[0];
            const std::string key = full.substr(2);
            const ParamInfo* found = nullptr;
            for (const ParamInfo& p : t->params)
               if (p.key == key)
                  found = &p;
            if (found == nullptr && env.instanceSchema)
               if (const TypeSchema* inst = env.instanceSchema(n))
                  for (const ParamInfo& p : inst->params)
                     if (p.key == key)
                        found = &p;
            if (found == nullptr)
            {
               // `uid`-style keys owned by dynamic nodes are not in a fresh node's list; still worth a warning.
               const std::vector<std::string> near = Nearest(key, keys, 1);
               warnings.push_back(Make("W_UNKNOWN_PARAM", "'" + key + "' is not a parameter of " + t->name, line, n.index,
                                       near.empty() ? "" : "did you mean '" + near.front() + "'?"));
            }
            else if (found->kind == kind && t->controlsKnown)
            {
               const ControlInfo* c = nullptr;
               for (const ControlInfo& ci : t->controls)
                  if (ci.key == key)
                     c = &ci;
               // W_INTERNAL_PARAM is deliberately not raised: a key with no registered widget
               // is often just hidden by the current mode (Shape's size/aspect), and patch_1
               // (GUI-saved) would give ~180 false hits. `ui:false` in --describe carries the fact.
               if (c != nullptr && !c->label.empty() && c->hasRange && (kind == 'f' || kind == 'i') && c->maxValue > c->minValue)
               {
                  const double v = std::atof(n.params[i].second.c_str());
                  const double slack = 1e-4 * (c->maxValue - c->minValue);
                  // Rotations come in two units: primitives run -pi..pi (radians), Transform and
                  // the camera -180..180 (degrees). Say which, since that is the usual cause.
                  const bool isRot = key.rfind("rot", 0) == 0;
                  const bool radiansControl = isRot && std::fabs(c->maxValue - 3.14159) < 0.01;
                  const bool degreesControl = isRot && std::fabs(c->maxValue - 180.0) < 0.5;
                  if (v < c->minValue - slack || v > c->maxValue + slack)
                     warnings.push_back(Make("W_OUT_OF_RANGE",
                                             "'" + key + "' is " + n.params[i].second + " but its control runs " + Num(c->minValue) + ".." + Num(c->maxValue),
                                             line, n.index,
                                             radiansControl ? "this rotation is in radians (90 degrees = 1.5708)"
                                                            : "the node clamps it; use a value inside the range"));
                  else if (degreesControl && v != 0.0)
                  {
                     // 1.5708 on a degrees control is almost always a radian written by mistake.
                     const double q = std::fabs(v) / (3.14159265 / 4.0);
                     if (std::fabs(v) <= 6.3 && std::fabs(q - std::round(q)) < 0.002)
                        warnings.push_back(Make("W_ROTATION_UNITS",
                                                "'" + key + "' is " + n.params[i].second + ", which looks like radians, but this rotation is in degrees",
                                                line, n.index, "write " + Num(v * 180.0 / 3.14159265) + " for that angle"));
                  }
               }
            }
            if (found != nullptr && found->kind != kind)
               warnings.push_back(Make("W_TYPE_MISMATCH",
                                       "'" + key + "' is written as " + ParamKindName(kind) + " but " + t->name +
                                          " reads it as " + ParamKindName(found->kind),
                                       line, n.index, std::string("write it with the '") + found->kind + "' tag"));
         }
      }

      // A 3D View draws only the nodes its scene lists, by uid. An empty scene renders an empty stage,
      // and an item whose uid no node carries silently drops out of the picture.
      for (const Patch::NodeRecord& n : data.nodes)
      {
         if (n.typeName != "3D View")
            continue;
         std::string scene;
         for (const auto& kv : n.params)
            if (kv.first == "s scene")
               scene = kv.second;
         int items = 0;
         std::set<unsigned long long> itemIds;
         unsigned long long cameraItem = 0;
         size_t at = 0;
         while (at <= scene.size())
         {
            size_t end = scene.find("\\n", at);
            if (end == std::string::npos)
               end = scene.size();
            std::istringstream ls(scene.substr(at, end - at));
            std::string word;
            ls >> word;
            unsigned long long id = 0, uid = 0;
            if (word == "camera")
               ls >> cameraItem;   // an item id, not a uid
            else if (word == "item" || word == "world")
            {
               if (word == "item")
               {
                  ls >> id;
                  itemIds.insert(id);
                  items++;
               }
               ls >> uid;
               if (uid != 0 && uidSeen.count(uid) == 0)
                  warnings.push_back(Make("W_SCENE_MISSING_NODE",
                                          "the 3D View's scene lists " + word + " uid " + std::to_string(uid) + ", which no node carries",
                                          n.line, n.index, "add `uid " + std::to_string(uid) + "` after the referenced node's id line"));
            }
            at = end + 2;
         }
         if (cameraItem != 0 && itemIds.count(cameraItem) == 0)
            warnings.push_back(Make("W_SCENE_MISSING_NODE",
                                    "the 3D View's camera is item " + std::to_string(cameraItem) + ", which the scene does not list",
                                    n.line, n.index, "point `camera` at the id of the camera's item line"));
         if (items == 0)
            warnings.push_back(Make("W_SCENE_EMPTY", "the 3D View's scene has no items, so it renders an empty stage", n.line, n.index,
                                    "list each node to draw with `item <id> <uid> px py pz rx ry rz sx sy sz 1` in `s scene`"));
      }

      // Edges for reachability and cycle checks: from -> to (data flows from -> to).
      std::multimap<int, int> flowsTo;
      auto known = [&](int index) { return byIndex.count(index) != 0; };
      auto typeOf = [&](int index) { return byIndex.at(index)->typeName; };

      auto checkCables = [&](const std::vector<Patch::CableRecord>& list, const char* tag)
      {
         std::map<std::pair<int, int>, int> slotLine; // (dst, slot) -> line of the first cable
         for (const Patch::CableRecord& c : list)
         {
            // Two cables into one slot: the later one silently replaces the first.
            if (known(c.dstIndex))
            {
               auto ins = slotLine.insert({ { c.dstIndex, c.dstSlot }, c.line });
               if (!ins.second)
               {
                  errors.push_back(Make("E_SLOT_TAKEN",
                                        typeOf(c.dstIndex) + " slot " + std::to_string(c.dstSlot) + " already has a cable (line " +
                                           std::to_string(ins.first->second) + "); this one (line " + std::to_string(c.line) +
                                           ") would replace it",
                                        c.line, c.dstIndex, "an input takes one cable; one output can feed many inputs, so fan out from the source, or merge with a Blend/Mixer"));
                  continue;
               }
            }
            if (!known(c.dstIndex) || !known(c.srcIndex))
            {
               errors.push_back(Make("E_DANGLING",
                                     std::string(tag) + " line refers to node " +
                                        std::to_string(!known(c.dstIndex) ? c.dstIndex : c.srcIndex) + " which does not exist",
                                     c.line, !known(c.dstIndex) ? c.dstIndex : c.srcIndex));
               continue;
            }
            flowsTo.insert({ c.srcIndex, c.dstIndex });
            if (!env.schema(typeOf(c.dstIndex)) || !env.schema(typeOf(c.srcIndex)) || !env.link)
               continue;
            // The line's own tag must match the kind of slot it lands on
            // (an `aud` line into an image slot is a kind mismatch, not a bad slot).
            const TypeSchema* dstSchema = env.schema(typeOf(c.dstIndex));
            const SlotInfo* slotInfo = nullptr;
            for (const SlotInfo& in : dstSchema->inputs)
               if (in.slot == c.dstSlot)
                  slotInfo = &in;
            // A pin only this node's saved state has (a Plugin holding an
            // instrument): the type-level probe below would call it a bad slot.
            bool instanceSlot = false;
            if (slotInfo == nullptr && env.instanceSchema)
               if (const TypeSchema* inst = env.instanceSchema(*byIndex.at(c.dstIndex)))
                  for (const SlotInfo& in : inst->inputs)
                     if (in.slot == c.dstSlot)
                     {
                        slotInfo = &in;
                        instanceSlot = true;
                     }
            if (slotInfo != nullptr)
            {
               const std::string t = tag;
               const bool tagOk = (t == "cable" && (slotInfo->kind == "image" || slotInfo->kind == "environment")) ||
                                  (t == "aud" && slotInfo->kind == "audio") ||
                                  (t == "note" && slotInfo->kind == "note") ||
                                  (t == "geo" && (slotInfo->kind == "geometry" || slotInfo->kind == "modulator" ||
                                                  slotInfo->kind == "camera" || slotInfo->kind == "light" ||
                                                  slotInfo->kind == "palette"));
               if (!tagOk)
               {
                  static const std::map<std::string, std::string> kTagFor = {
                     { "image", "cable" }, { "environment", "cable" }, { "audio", "aud" }, { "note", "note" }, { "geometry", "geo" }, { "modulator", "geo" },
                     { "camera", "geo" }, { "light", "geo" }, { "palette", "geo" } };
                  errors.push_back(Make("E_KIND_MISMATCH",
                                        typeOf(c.dstIndex) + " slot " + std::to_string(c.dstSlot) + " takes " + slotInfo->kind +
                                           ", but the line is '" + t + "'",
                                        c.line, c.dstIndex, "use a '" + kTagFor.at(slotInfo->kind) + "' line for that slot"));
                  continue;
               }
            }
            if (instanceSlot)
               continue;
            const Link r = env.link(typeOf(c.srcIndex), c.srcOutput, typeOf(c.dstIndex), c.dstSlot);
            if (r == Link::BadSlot)
               errors.push_back(Make("E_BAD_SLOT",
                                     typeOf(c.dstIndex) + " has no input slot " + std::to_string(c.dstSlot), c.line, c.dstIndex,
                                     "run Infinite --describe \"" + typeOf(c.dstIndex) + "\" for its slots"));
            else if (r == Link::KindMismatch)
               errors.push_back(Make("E_KIND_MISMATCH",
                                     std::string(tag) + " from " + typeOf(c.srcIndex) + " cannot plug into slot " +
                                        std::to_string(c.dstSlot) + " of " + typeOf(c.dstIndex),
                                     c.line, c.dstIndex, "the source's output kind does not match that slot's kind"));
         }
      };
      checkCables(data.cables, "cable");
      checkCables(data.geometry, "geo");
      checkCables(data.audio, "aud");
      checkCables(data.notes, "note");

      for (const Patch::ModRecord& m : data.modulation)
      {
         if (!known(m.dstIndex) || !known(m.srcIndex))
            errors.push_back(Make("E_DANGLING", "mod line refers to a node that does not exist", m.line,
                                  !known(m.dstIndex) ? m.dstIndex : m.srcIndex));
         else
         {
            flowsTo.insert({ m.srcIndex, m.dstIndex });
            const TypeSchema* srcSchema = env.schema(typeOf(m.srcIndex));
            if (srcSchema != nullptr)
            {
               const bool ok = m.srcOutput >= 0 && m.srcOutput < (int)srcSchema->outputs.size() &&
                               srcSchema->outputs[m.srcOutput].modulator;
               if (!ok)
               {
                  std::string which;
                  for (size_t o = 0; o < srcSchema->outputs.size(); o++)
                     if (srcSchema->outputs[o].modulator)
                        which += (which.empty() ? "" : ", ") + std::to_string(o);
                  errors.push_back(Make("E_NOT_A_MODULATOR",
                                        typeOf(m.srcIndex) + " output " + std::to_string(m.srcOutput) + " is not a modulator, so it cannot drive a parameter",
                                        m.line, m.dstIndex,
                                        which.empty() ? "use an LFO, Envelope, Macro, Path or an analyzer output as the mod source"
                                                      : "that node's modulator outputs are: " + which));
               }
            }
         }
      }
      CheckParamIndices(data, env, errors);
      for (const Patch::ExprRecord& e : data.expressions)
         if (!known(e.dstIndex))
            errors.push_back(Make("E_DANGLING", "expr line refers to node " + std::to_string(e.dstIndex) + " which does not exist",
                                  e.line, e.dstIndex));
      for (const Patch::PaletteRecord& p : data.palette)
      {
         if (!known(p.dstIndex) || !known(p.srcIndex))
            errors.push_back(Make("E_DANGLING", "pal line refers to a node that does not exist", 0, !known(p.dstIndex) ? p.dstIndex : p.srcIndex));
         else
            flowsTo.insert({ p.srcIndex, p.dstIndex });
      }

      // Audio and note feedback: edges into an Audio Feedback node are legal
      // 1-block-delayed back-edges; any other audio or note loop is rejected.
      auto findCycle = [&](const std::vector<Patch::CableRecord>& list, const char* what, bool allowAudioFeedback)
      {
         std::map<int, std::vector<int>> adj;
         for (const Patch::CableRecord& c : list)
         {
            if (!known(c.srcIndex) || !known(c.dstIndex))
               continue;
            if (allowAudioFeedback && typeOf(c.dstIndex) == "Audio Feedback")
               continue;
            adj[c.srcIndex].push_back(c.dstIndex);
         }
         std::map<int, int> state; // 0 new, 1 on stack, 2 done
         bool reported = false;
         std::function<void(int)> dfs = [&](int u)
         {
            state[u] = 1;
            for (int v : adj[u])
            {
               if (state[v] == 1 && !reported)
               {
                  reported = true;
                  errors.push_back(Make("E_CYCLE", std::string("the ") + what + " cables form a feedback loop through node " +
                                                      std::to_string(v), 0, v,
                                        allowAudioFeedback ? "insert an Audio Feedback node in the loop or remove a cable"
                                                           : "break the loop with a delay node or remove a cable"));
               }
               else if (state[v] == 0)
                  dfs(v);
            }
            state[u] = 2;
         };
         for (const auto& kv : adj)
            if (state[kv.first] == 0)
               dfs(kv.first);
      };
      findCycle(data.audio, "audio", true);
      findCycle(data.notes, "note", false);

      // Image and geometry loops. The cook hands a node its own last-frame
      // texture when it meets it again, so a loop of plain nodes is a hidden
      // one-frame delay whose result depends on cook order. A Feedback node
      // is the sanctioned delay: edges leaving one do not count. Modulator-
      // input pins (Math, Smooth...) ride on `geo` lines too; those loops are
      // a different case and not reported here.
      {
         std::map<int, std::vector<int>> adj;
         auto addEdges = [&](const std::vector<Patch::CableRecord>& list)
         {
            for (const Patch::CableRecord& c : list)
            {
               if (!known(c.srcIndex) || !known(c.dstIndex) || typeOf(c.srcIndex) == "Feedback")
                  continue;
               const TypeSchema* d = env.schema(typeOf(c.dstIndex));
               bool modSlot = false;
               if (d != nullptr)
                  for (const SlotInfo& in : d->inputs)
                     if (in.slot == c.dstSlot && in.kind == "modulator")
                        modSlot = true;
               if (!modSlot)
                  adj[c.srcIndex].push_back(c.dstIndex);
            }
         };
         addEdges(data.cables);
         addEdges(data.geometry);
         std::map<int, int> state;
         std::vector<int> path;
         std::set<int> inReported;
         std::function<void(int)> dfs = [&](int u)
         {
            state[u] = 1;
            path.push_back(u);
            for (int v : adj[u])
            {
               if (state[v] == 1)
               {
                  std::string names;
                  bool on = false;
                  bool fresh = false;
                  for (int n : path)
                  {
                     if (n == v)
                        on = true;
                     if (on)
                     {
                        names += typeOf(n) + " " + std::to_string(n) + " -> ";
                        fresh = inReported.insert(n).second || fresh;
                     }
                  }
                  if (fresh)
                     warnings.push_back(Make("W_IMAGE_CYCLE",
                                             "these nodes feed each other with no Feedback node in the loop: " + names + typeOf(v) + " " + std::to_string(v),
                                             0, v, "the loop becomes a hidden one-frame delay whose result depends on cook order; put a Feedback node in it"));
               }
               else if (state[v] == 0)
                  dfs(v);
            }
            path.pop_back();
            state[u] = 2;
         };
         for (const auto& kv : adj)
            if (state[kv.first] == 0)
               dfs(kv.first);
      }

      // Terminals: an Output, the audio master, or a Spatial Mixer (a terminal like Audio Out). Everything that cannot reach one does nothing.
      std::vector<int> terminals;
      int outputs = 0;
      for (const Patch::NodeRecord& n : data.nodes)
      {
         if (n.typeName == "Output")
            outputs++;
         if (n.typeName == "Output" || n.typeName == "Audio Out" || n.typeName == "Spatial Mixer")
            terminals.push_back(n.index);
      }
      // A clip's source node plays from the timeline, which is its own routing: it needs no cable.
      for (const Patch::NodeRecord& n : data.nodes)
         for (const Patch::StreamRecord& st : data.streams)
            for (const Patch::ClipRecord& c : st.clips)
               if (n.uid != 0 && c.srcUid == n.uid && std::find(terminals.begin(), terminals.end(), n.index) == terminals.end())
                  terminals.push_back(n.index);
      if (outputs == 0)
      {
         if (env.forRender)
            errors.push_back(Make("E_NO_OUTPUT", "the patch has no Output node", 0, -1, "add a node 'Utility Output' and cable your image into it"));
         else if (terminals.empty())   // an audio-only patch (Audio Out / Spatial Mixer) is complete: it is measured, not rendered
            warnings.push_back(Make("W_NO_OUTPUT", "the patch has no Output node, so it cannot be rendered", 0, -1));
      }
      // A 3D View and a Scene 2D read their sources by uid, so their scene / doc text is their cables.
      for (const Patch::NodeRecord& n : data.nodes)
      {
         const bool view2d = n.typeName == "Scene 2D";
         if (n.typeName != "3D View" && !view2d)
            continue;
         for (const auto& param : n.params)
         {
            if (param.first != (view2d ? "s doc" : "s scene"))
               continue;
            std::string text = param.second;
            for (size_t at = text.find("\\n"); at != std::string::npos; at = text.find("\\n", at))
               text.replace(at, 2, "\n");
            std::istringstream lines(text);
            std::string line, key;
            while (std::getline(lines, line))
            {
               std::istringstream l(line);
               uint64_t uid = 0;
               int id = 0;
               l >> key;
               if (key == "item")
                  l >> id >> uid;
               else if (key == "world" || key == "cam")
                  l >> uid;
               else if (view2d && key == "layer")
               {
                  int kind = 0, parent = 0;
                  l >> id >> kind >> parent >> uid;
                  if (kind != 0)
                     uid = 0;
               }
               else if (view2d && key == "mask")
                  l >> id >> uid;
               if (uid == 0)
                  continue;
               for (const Patch::NodeRecord& src : data.nodes)
                  if (src.uid == uid)
                     flowsTo.insert({ src.index, n.index });
            }
         }
      }
      std::multimap<int, int> flowsFrom;
      for (const auto& kv : flowsTo)
         flowsFrom.insert({ kv.second, kv.first });
      std::set<int> reaches(terminals.begin(), terminals.end());
      std::vector<int> stack = terminals;
      while (!stack.empty())
      {
         const int u = stack.back();
         stack.pop_back();
         auto range = flowsFrom.equal_range(u);
         for (auto it = range.first; it != range.second; ++it)
            if (reaches.insert(it->second).second)
               stack.push_back(it->second);
      }
      for (const Patch::NodeRecord& n : data.nodes)
         if (!reaches.count(n.index) && n.typeName != "Comment" && env.schema(n.typeName) != nullptr)
            warnings.push_back(Make("W_UNUSED_NODE", n.typeName + " does not reach an Output or Audio Out", n.line, n.index));

      // Cables per destination, by slot, over every cable kind.
      std::map<int, std::set<int>> filled;
      for (const auto* list : { &data.cables, &data.geometry, &data.audio, &data.notes })
         for (const Patch::CableRecord& c : *list)
            if (known(c.srcIndex) && known(c.dstIndex))
               filled[c.dstIndex].insert(c.dstSlot);

      // A merge node with an empty input does not fail, it dims: the missing
      // side counts as transparent black (or silence). Only where it matters,
      // that is on a node that reaches an Output.
      struct MergeRule { const char* type; size_t need; const char* what; };
      static const MergeRule kMerge[] = { { "Blend", 2, "both A and B" },
                                          { "Blend Audio", 2, "both A and B" },
                                          { "Layer Stack", 1, "at least its base layer" },
                                          { "Mixer", 1, "at least one input" } };
      for (const Patch::NodeRecord& n : data.nodes)
      {
         if (!reaches.count(n.index))
            continue;
         for (const MergeRule& r : kMerge)
            if (n.typeName == r.type && filled[n.index].size() < r.need)
               warnings.push_back(Make("W_OPEN_INPUT",
                                       n.typeName + " needs " + r.what + " connected; " + std::to_string(filled[n.index].size()) +
                                          " of its inputs " + (filled[n.index].size() == 1 ? "is" : "are") + " wired, so the empty side counts as transparent black or silence",
                                       n.line, n.index, "cable something into every input, or use a single-input node instead"));
      }

      // One note output feeds at most NoteEventQueue::kMaxConsumers notes-in
      // pins; the rest get no notes and stay silent.
      {
         std::map<std::pair<int, int>, int> fanout;
         std::map<std::pair<int, int>, int> overLine;
         for (const Patch::CableRecord& c : data.notes)
            if (known(c.srcIndex) && known(c.dstIndex) && ++fanout[{ c.srcIndex, c.srcOutput }] == NoteEventQueue::kMaxConsumers + 1)
               overLine[{ c.srcIndex, c.srcOutput }] = c.line;
         for (const auto& [key, line] : overLine)
            warnings.push_back(Make("W_NOTE_FANOUT",
                                    "one note output feeds " + std::to_string(fanout[key]) + " nodes; only the first " +
                                       std::to_string(NoteEventQueue::kMaxConsumers) + " receive notes",
                                    line, key.first, "split the fan-out across a second note source"));
      }

      // An Output whose image pin is empty renders a blank frame without complaint.
      for (const Patch::NodeRecord& n : data.nodes)
      {
         if (n.typeName != "Output")
            continue;
         bool imageWired = false;
         for (const Patch::CableRecord& c : data.cables)
            // An Output carrying only sound (audio slot 1 wired) is a sound patch, not a blank picture.
            if (c.dstIndex == n.index && (c.dstSlot == 0 || c.dstSlot == 1) && known(c.srcIndex))
               imageWired = true;
         if (!imageWired)
            warnings.push_back(Make("W_OUTPUT_EMPTY", "Output " + std::to_string(n.index) + " has nothing cabled into its image input, so every frame is blank",
                                    n.line, n.index, "add a 'cable " + std::to_string(n.index) + " 0 <source node>' line"));
      }
   }

   void CheckParamIndices(const Patch::Data& data, const Env& env, std::vector<Headless::Issue>& errors)
   {
      if (!env.maxParamIndex)
         return;
      std::map<int, std::string> typeOfIndex;
      for (const Patch::NodeRecord& n : data.nodes)
         typeOfIndex[n.index] = n.typeName;
      auto check = [&](int dst, int param, int line, const char* what)
      {
         auto it = typeOfIndex.find(dst);
         if (it == typeOfIndex.end())
            return;
         const int max = env.maxParamIndex(it->second);
         if (max == -2)
            return;
         if (param < 0 || param > max)
            errors.push_back(Make("E_BAD_PARAM",
                                  std::string(what) + " line targets parameter " + std::to_string(param) + " but " + it->second +
                                     (max < 0 ? " has no modulatable parameters" : " only has parameters 0.." + std::to_string(max)),
                                  line, dst, "run Infinite --describe \"" + it->second + "\" for the modulatable indices"));
      };
      for (const Patch::ModRecord& m : data.modulation)
         check(m.dstIndex, m.dstParam, m.line, "mod");
      for (const Patch::ExprRecord& e : data.expressions)
         check(e.dstIndex, e.dstParam, e.line, "expr");
   }
}
