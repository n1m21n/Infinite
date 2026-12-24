// RPC command handler (moved verbatim from main.cpp).
#include "core/CookProbe.h"
#include "core/GlContext.h"
#include "app/ui/design/Tokens.gen.h"
#include "core/PatchReach.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <initializer_list>
#include <cmath>
#include "app/AppShared.h"
#include "app/graph/ApiRegistry.h"
#include "imgui_internal.h"

namespace app
{
   static int sLastSpawnIndex = -1;  // the last node create_node placed on its own, for the next one to sit beside

   // Dispatches one RemoteControl JSON-RPC request. Runs on the main thread,
   // once per frame per pending command (see RemoteControl::DrainPending's
   // call site, right after glfwPollEvents()) - so every case here is free to
   // touch gNodes/gEditor/etc exactly as the normal UI code does. Returns
   // false with outError set on any failure; RemoteControl wraps that into a
   // JSON-RPC error reply.
   // Every validation error propose gates on: PatchSchema (graph, keys, values) and node code that does not compile.
   static void CollectPatchErrors(Patch::Data data, nlohmann::json& errors)
   {
      std::vector<Headless::Issue> schemaErrors, schemaWarnings;
      const PatchSchema::Env env = MakeSchemaEnv(false);
      PatchSchema::Resolve(data, env, schemaErrors);
      if (schemaErrors.empty())
         PatchSchema::ResolveKeys(data, env, schemaErrors);
      if (schemaErrors.empty())
         PatchSchema::Validate(data, env, schemaErrors, schemaWarnings);
      for (const Headless::Issue& is : schemaErrors)
         errors.push_back({ {"code", is.code}, {"message", is.message}, {"line", is.line}, {"node", is.node}, {"hint", is.hint} });
      for (GraphNode& gn : gNodes)
         if (gn.node)
            if (const std::string err = gn.node->CodeError(); !err.empty())
            {
               const bool sketch = gn.typeName == "Sketch" || gn.typeName == "Sketch 3D";
               const bool glsl = gn.typeName == "Shadertoy";
               const bool formula = gn.typeName == "Formula" || gn.typeName == "Equation Synth";
               const char* code = glsl ? "E_GLSL_COMPILE" : sketch ? "E_SKETCH_COMPILE" : formula ? "E_FORMULA_COMPILE" : "E_FIELD_COMPILE";
               errors.push_back({ {"code", code}, {"node", gn.index}, {"type", gn.typeName}, {"message", err} });
            }
   }
   static std::chrono::steady_clock::time_point sCheckWindowStart {};

   // One way to name things (ai-engine C2). Agents, the CLI and the chat all name a node `node` (an index, "selected",
   // or a title or type only one node has) and a control `key`; connect takes `src` / `dst` ("4" or "4:1" for a pin),
   // `output` and `slot`. The handlers below still read their older fields (index, name, srcIndex ...), so the agent
   // names are mapped onto those here, once, before dispatch. Old spellings pass through untouched.
   namespace agentargs
   {
      using json = nlohmann::json;

      int SelectedNode()
      {
         ed::EditorContext* previous = ed::GetCurrentEditor();
         ed::SetCurrentEditor(gEditor);
         const int count = ed::GetSelectedObjectCount();
         std::vector<ed::NodeId> ids((size_t)std::max(1, count));
         const int got = ed::GetSelectedNodes(ids.data(), count);
         ed::SetCurrentEditor(previous);
         for (int i = 0; i < got; i++)
            if (GraphNode* gn = FindNodeByIndex((int)ids[(size_t)i].Get() / GraphNode::kStride))
               return gn->index;
         return -1;
      }

      // Names given to nodes added in the running batch / propose (`add` with "id"), so later calls can use them.
      std::map<std::string, int>& BatchIds()
      {
         static std::map<std::string, int> ids;
         return ids;
      }
      // Whether the node a name was given to is still the one with that number: another patch reuses the numbers.
      std::map<std::string, uint64_t>& BatchUids()
      {
         static std::map<std::string, uint64_t> uids;
         return uids;
      }
      void NameInBatch(const std::string& name, int index)
      {
         const GraphNode* gn = FindNodeByIndex(index);
         BatchIds()[name] = index;
         BatchUids()[name] = gn != nullptr ? gn->uid : 0;
      }

      // A node reference to an index; -1 with `err` set when it names nothing or more than one node.
      int Resolve(const json& ref, std::string& err)
      {
         if (ref.is_string())
            if (auto it = BatchIds().find(ref.get<std::string>()); it != BatchIds().end())
               if (const GraphNode* gn = FindNodeByIndex(it->second); gn != nullptr && gn->uid == BatchUids()[it->first])
                  return it->second;
         if (ref.is_number())
            return (int)ref.get<double>();
         if (!ref.is_string())
         {
            err = "node must be an index, \"selected\", or a node's title or type";
            return -1;
         }
         const std::string text = ref.get<std::string>();
         if (!text.empty() && std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; }))
            return atoi(text.c_str());
         if (text == "selected" || text == "sel")
         {
            const int i = SelectedNode();
            if (i < 0)
               err = "no node is selected";
            return i;
         }
         std::vector<int> hits;
         for (GraphNode& gn : gNodes)
            if (!gn.patchId.empty() && gn.patchId == text)
               hits.push_back(gn.index);
         if (hits.empty() && text.size() > 1 && text[0] == 'u' && text.find_first_not_of("0123456789abcdef", 1) == std::string::npos)
         {
            // The lasting name `tree.get` and `proof.make` give a node nobody named: patches saved in the window are full of them.
            const uint64_t uid = strtoull(text.c_str() + 1, nullptr, 16);
            for (GraphNode& gn : gNodes)
               if (uid != 0 && gn.uid == uid)
                  hits.push_back(gn.index);
         }
         if (hits.empty())
            for (GraphNode& gn : gNodes)
               if (NodeTitle(gn) == text)
                  hits.push_back(gn.index);
         if (hits.empty())
            for (GraphNode& gn : gNodes)
               if (gn.typeName == text)
                  hits.push_back(gn.index);
         if (hits.size() == 1)
            return hits[0];
         err = hits.empty() ? "no node named '" + text + "'" : "'" + text + "' matches " + std::to_string(hits.size()) + " nodes; use the index";
         return -1;
      }

      // "4:1" -> node "4", pin 1. A plain reference keeps `pin`.
      json SplitPin(const json& ref, int& pin)
      {
         if (!ref.is_string())
            return ref;
         const std::string text = ref.get<std::string>();
         const size_t colon = text.rfind(':');
         if (colon == std::string::npos || colon + 1 >= text.size() ||
             !std::all_of(text.begin() + (long)colon + 1, text.end(), [](char c) { return c >= '0' && c <= '9'; }))
            return ref;
         pin = atoi(text.c_str() + colon + 1);
         return json(text.substr(0, colon));
      }

      bool Has(const json& p, const char* k) { return p.contains(k) && !p[k].is_null(); }

      // A pin number as agents write it: 0 or "0", under any name the docs, the chat and the training data use
      // (slot / dstSlot / dst_slot). `fallback` when none is given or the value is not a whole number.
      int PinParam(const json& p, std::initializer_list<const char*> keys, int fallback)
      {
         for (const char* k : keys)
         {
            if (!Has(p, k))
               continue;
            const json& v = p[k];
            if (v.is_number())
               return (int)v.get<double>();
            if (v.is_string())
            {
               const std::string t = v.get<std::string>();
               if (!t.empty() && std::all_of(t.begin(), t.end(), [](char c) { return c >= '0' && c <= '9'; }))
                  return atoi(t.c_str());
            }
            return fallback;
         }
         return fallback;
      }

      // An agent's `add` with a plain one-word id names the node for later calls and keeps that name in the saved
      // patch, as an `id` line in a hand-written file does. Skipped when another node already has it.
      void NameAddedNode(int index, const json& p)
      {
         if (!p.contains("id") || !p["id"].is_string())
            return;
         const std::string id = p["id"].get<std::string>();
         // PatchSchema's rule for an `id` line: a letter or _ first, then letters, digits and _.
         if (id.empty() || std::isdigit((unsigned char)id[0]) ||
             !std::all_of(id.begin(), id.end(), [](char c) { return std::isalnum((unsigned char)c) || c == '_'; }))
            return;
         for (GraphNode& other : gNodes)
            if (other.patchId == id)
               return;
         if (GraphNode* gn = FindNodeByIndex(index))
            gn->patchId = id;
      }

      // A node type as an agent writes it: "Gaussian Blur", "gaussianblur", "Effects Gaussian Blur". Exact name first,
      // then ignoring case, spaces and the category word in front.
      bool ResolveType(const std::string& text, std::string& type, std::string& category)
      {
         auto squash = [](std::string t)
         {
            std::string o;
            for (char c : t)
               if (c != ' ' && c != '_' && c != '-')
                  o.push_back((char)std::tolower((unsigned char)c));
            return o;
         };
         const NodeFactory& f = NodeFactory::Instance();
         const std::string want = squash(text);
         for (const std::string& cat : f.GetCategories())
            for (const std::string& n : f.GetNodesInCategory(cat))
               if (n == text || squash(n) == want || squash(cat + n) == want)
               {
                  type = n, category = cat;
                  return true;
               }
         return false;
      }

      // The short edit verbs every agent surface teaches (add, remove, set, connect, disconnect, mod, expr, bypass),
      // as the handler methods they stand for. nullptr: not a short verb.
      const char* ShortVerb(const std::string& m)
      {
         if (m == "add") return "create_node";
         if (m == "remove") return "delete_node";
         if (m == "set") return "set_param";
         if (m == "mod") return "bind_mod";
         if (m == "unmod") return "unbind_mod";
         if (m == "expr") return "set_expr";
         if (m == "bypass") return "set_bypass";
         return nullptr;
      }

      // "0.9 0.4 0.2" for a colour given as [0.9, 0.4, 0.2]; the value text Patch::LoadParams reads.
      void FlattenValue(json& p)
      {
         if (!p.contains("value") || !p["value"].is_array())
            return;
         std::string t;
         for (const json& v : p["value"])
            t += (t.empty() ? "" : " ") + (v.is_string() ? v.get<std::string>() : v.dump());
         p["value"] = t;
      }

      // Methods whose own handler reads `index` for the node they act on.
      bool TakesIndex(const std::string& m)
      {
         static const char* kMethods[] = { "delete_node", "get_params", "param_ui_state", "output_hash", "geometry_stats", "set_param",
                                           "set_node_position", "import", "fit_view_node", "focus", "expand_node", "auto_wire_inputs",
                                           "screenshot_node", "set_bypass", "node", "mod_curve" };
         for (const char* k : kMethods)
            if (m == k)
               return true;
         return false;
      }

      bool NeedsWork(const std::string& m, const json& p)
      {
         if (!p.is_object())
            return false;
         if (m == "connect" || m == "disconnect")
            return Has(p, "src") || Has(p, "dst") || Has(p, "slot") || Has(p, "output") || Has(p, "dst_slot") || Has(p, "src_output") ||
                   (p.contains("dstSlot") && p["dstSlot"].is_string()) || (p.contains("srcOutput") && p["srcOutput"].is_string()) ||
                   (m == "connect" && !Has(p, "dstSlot"));
         if (m == "set_expr" || m == "bind_mod" || m == "unbind_mod")
         {
            for (const char* k : { "src", "dst", "node", "index" })
               if (Has(p, k) && p[k].is_string())
                  return true;
            return false;
         }
         if (TakesIndex(m))
            return (!Has(p, "index") && (Has(p, "node") || Has(p, "id") || (p.contains("index") && p["index"].is_string()))) ||
                   (m == "set_param" && ((Has(p, "key") && !Has(p, "name")) || (p.contains("value") && p["value"].is_array()) ||
                                         (Has(p, "name") && p["name"].is_string() && p["name"].get<std::string>().find(' ') == 1)));
         return false;
      }

      bool Canon(const std::string& m, json& p, std::string& err)
      {
         if (m == "connect" || m == "disconnect")
         {
            // A connect with no slot lands on slot 0, as the Python patch engine and every doc example assume;
            // a disconnect still has to say which cable it means.
            int srcPin = PinParam(p, { "output", "srcOutput", "src_output" }, 0);
            int dstPin = PinParam(p, { "slot", "dstSlot", "dst_slot" }, m == "connect" ? 0 : -1);
            if (Has(p, "src") && !Has(p, "srcIndex"))
            {
               const int i = Resolve(SplitPin(p["src"], srcPin), err);
               if (i < 0)
                  return false;
               p["srcIndex"] = i;
            }
            if (Has(p, "dst") && !Has(p, "dstIndex"))
            {
               const int i = Resolve(SplitPin(p["dst"], dstPin), err);
               if (i < 0)
                  return false;
               p["dstIndex"] = i;
            }
            p["srcOutput"] = srcPin;
            p["dstSlot"] = dstPin;
            if (m == "disconnect" && !Has(p, "linkId") && !Has(p, "dstPin"))
            {
               // A cable is named by where it lands: dst + slot. Check live wiring (not gLinks, which lags one frame
               // and misses cables added earlier in the same batch or headless --edit).
               GraphNode* gn = FindNodeByIndex(p.value("dstIndex", -1));
               if (gn == nullptr || dstPin < 0)
               {
                  err = "disconnect wants dst and slot (or linkId)";
                  return false;
               }
               const int dstIdx = gn->index;
               const Patch::Data wiring = BuildPatchData();
               auto hasDstSlot = [&](const std::vector<Patch::CableRecord>& list)
               {
                  for (const Patch::CableRecord& c : list)
                     if (c.dstIndex == dstIdx && c.dstSlot == dstPin)
                        return true;
                  return false;
               };
               const bool wired = hasDstSlot(wiring.cables) || hasDstSlot(wiring.audio) ||
                                  hasDstSlot(wiring.notes) || hasDstSlot(wiring.geometry);
               if (!wired)
               {
                  err = "nothing is cabled into " + NodeTitle(*gn) + " slot " + std::to_string(dstPin);
                  return false;
               }
               p["dstPin"] = gn->InputPinId(dstPin);
            }
            return true;
         }
         if (m == "set_expr" || m == "bind_mod" || m == "unbind_mod")
         {
            for (const char* k : { "src", "dst", "node", "index" })
               if (Has(p, k) && p[k].is_string())
               {
                  const int i = Resolve(p[k], err);
                  if (i < 0)
                     return false;
                  p[k] = i;
               }
            return true;
         }
         if (!Has(p, "index") || p["index"].is_string())
         {
            const json ref = Has(p, "index") ? p["index"] : Has(p, "node") ? p["node"] : p["id"];
            const int i = Resolve(ref, err);
            if (i < 0)
               return false;
            p["index"] = i;
         }
         if (m == "set_param")
         {
            if (Has(p, "key") && !Has(p, "name"))
               p["name"] = p["key"];
            // "f size" names the same control as "size": the handler matches the bare name.
            if (Has(p, "name") && p["name"].is_string())
               if (const std::string n = p["name"].get<std::string>(); n.find(' ') == 1 && n.size() > 1 + 1)
                  p["name"] = n.substr(n.find(' ') + 1);
            FlattenValue(p);
         }
         return true;
      }
   }

   bool HandleRpcCommandUnguarded(const std::string& method, const nlohmann::json& rawParams,
                         nlohmann::json& outResult, std::string& outError)
   {
      using json = nlohmann::json;
      // Short edit verbs (ai-engine C2): the same calls the docs, the chat and the benchmark teach.
      if (const char* real = agentargs::ShortVerb(method))
      {
         json p = rawParams.is_object() ? rawParams : json::object();
         if (method == "add")
         {
            std::string type, category;
            const std::string asked = p.value("type", p.value("typeName", std::string()));
            if (!agentargs::ResolveType(asked, type, category))
            {
               outError = "unknown node type '" + asked + "': `infinite find <words>` or list_node_types names them";
               return false;
            }
            p["typeName"] = type;
            p["category"] = category;
            const bool hasParams = p.contains("params") && p["params"].is_object() && !p["params"].empty();
            if (hasParams && !gSuppressUndoCheckpoints) // outside a batch: the node and its settings are one undo step
            {
               json one = p;
               one.erase("id");
               if (!HandleRpcCommand("batch", { { "calls", json::array({ { { "method", "add" }, { "params", one } } }) } }, outResult, outError))
                  return false;
               outResult = outResult["results"][0];
               if (p.contains("id") && p["id"].is_string())
                  agentargs::NameInBatch(p["id"].get<std::string>(), outResult.value("index", -1));
               agentargs::NameAddedNode(outResult.value("index", -1), p);
               return true;
            }
            if (!HandleRpcCommand(real, p, outResult, outError))
               return false;
            const int index = outResult.value("index", -1);
            if (p.contains("params") && p["params"].is_object())
               for (auto& [k, v] : p["params"].items())
               {
                  json r;
                  if (!HandleRpcCommand("set_param", { { "index", index }, { "key", k }, { "value", v } }, r, outError))
                     return false;
                  if (r.is_object() && r.contains("clamped"))
                  {
                     json c = r["clamped"];
                     c["key"] = k;
                     outResult["clamped"].push_back(c);
                  }
               }
            if (p.contains("id") && p["id"].is_string())
               agentargs::NameInBatch(p["id"].get<std::string>(), index);
            agentargs::NameAddedNode(index, p);
            return true;
         }
         if (method == "bypass" && !p.contains("bypassed"))
            p["bypassed"] = p.value("on", p.value("bypass", p.value("value", true)));
         if (method == "expr" && !p.contains("text"))
            p["text"] = p.value("expr", p.value("expression", std::string()));
         if ((method == "expr" || method == "mod" || method == "unmod") && !p.contains("dst"))
            for (const char* k : { "node", "index", "id" })
               if (p.contains(k))
               {
                  p["dst"] = p[k];
                  break;
               }
         return HandleRpcCommand(real, p, outResult, outError);
      }
      // look, place, camera, light (ai-engine C2): the verbs an agent uses the same way on the graph, the 2D View and
      // a 3D scene. Writes run as one batch, so each is one undo step the agent's `undo` can take back.
      if (method == "look" || method == "place" || method == "camera" || method == "light")
      {
         const json p = rawParams.is_object() ? rawParams : json::object();
         if (method == "look")
         {
            if (p.contains("layer") || p.value("view", std::string()) == "2d")
            {
               json q = p;
               q.erase("view");
               q["op"] = "look";
               return View2DRpc(q, outResult, outError);
            }
            if (!agentargs::Has(p, "node"))
               return HandleRpcCommand("get_graph", json::object(), outResult, outError);
            const int i = agentargs::Resolve(p["node"], outError);
            if (i < 0)
               return false;
            if (!HandleRpcCommand("get_params", { { "index", i }, { "full", p.value("full", false) } }, outResult, outError))
               return false;
            const GraphNode* gn = FindNodeByIndex(i);
            json g;
            std::string ge;
            if (gn != nullptr && NodeFactory::Instance().CategoryOf(gn->typeName) == "3D" &&
                HandleRpcCommand("geometry_stats", { { "index", i } }, g, ge) && outResult.is_object())
               outResult["geometry"] = g;
            // A Field node: does its code compile right now (the same text `check` and code_errors report).
            if (gn != nullptr && gn->node && outResult.is_object())
               if (const std::string err = gn->node->CodeError(); !err.empty())
                  outResult["codeError"] = err;
            return true;
         }
         json calls = json::array();
         auto set = [&](const json& node, const std::string& key, const json& value)
         { calls.push_back({ { "method", "set" }, { "params", { { "node", node }, { "key", key }, { "value", value } } } }); };
         auto axes = [&](const json& node, const char* name, const char* prefix)
         {
            if (!p.contains(name))
               return;
            const json& v = p[name];
            static const char* xyz[] = { "X", "Y", "Z" };
            for (int a = 0; a < 3; a++)
               if (v.is_array() ? a < (int)v.size() : v.is_number())
                  set(node, std::string(prefix) + xyz[a], v.is_array() ? v[a] : v);
         };
         if (method == "place")
         {
            if (!agentargs::Has(p, "node"))
            {
               outError = "place needs a node";
               return false;
            }
            const int i = agentargs::Resolve(p["node"], outError);
            if (i < 0)
               return false;
            if (!p.contains("at") && !p.contains("rotate") && !p.contains("scale"))
            {
               // No 3D fields: where the node sits on the canvas.
               if (!p.contains("x") || !p.contains("y"))
               {
                  outError = "place takes at [x,y,z] / rotate / scale for a 3D object, or x and y for a spot on the canvas";
                  return false;
               }
               return HandleRpcCommand("set_node_position", { { "index", i }, { "x", p["x"] }, { "y", p["y"] } }, outResult, outError);
            }
            axes(i, "at", "pos");
            axes(i, "rotate", "rot");
            axes(i, "scale", "scale");
         }
         else
         {
            // camera / light: a node wired into a Render 3D. Neither applies to the graph or the 2D View.
            int render = -1;
            if (agentargs::Has(p, "render"))
               render = agentargs::Resolve(p["render"], outError);
            else
               for (const GraphNode& gn : gNodes)
                  if (gn.typeName == "Render 3D")
                  {
                     if (render >= 0)
                     {
                        outError = "more than one Render 3D: say which with \"render\"";
                        return false;
                     }
                     render = gn.index;
                  }
            if (render < 0)
            {
               if (outError.empty())
                  outError = method + " applies to a 3D scene, and this patch has no Render 3D (the graph and the 2D View have no " +
                             method + "s); add one first";
               return false;
            }
            // The wiring as the nodes hold it now: gLinks is the canvas's copy, rebuilt only next frame, so a second
            // camera / light in the same batch or frame would miss the first.
            const Patch::Data wiring = BuildPatchData();
            auto wiredInto = [&](int slot)
            {
               for (const Patch::CableRecord& c : wiring.geometry)
                  if (c.dstIndex == render && c.dstSlot == slot)
                     return c.srcIndex;
               return -1;
            };
            json target;
            if (agentargs::Has(p, "node"))
            {
               const int i = agentargs::Resolve(p["node"], outError);
               if (i < 0)
                  return false;
               target = i;
            }
            else
            {
               int slot = -1;
               if (method == "camera")
               {
                  slot = 4;
                  if (const int c = wiredInto(4); c >= 0)
                     target = c;
               }
               else
                  for (int s = 5; s <= 7 && slot < 0; s++)
                     if (wiredInto(s) < 0)
                        slot = s;
               if (target.is_null())
               {
                  if (slot < 0)
                  {
                     outError = "Render 3D " + std::to_string(render) + " has three lights already: change one with light {\"node\": <its index>}";
                     return false;
                  }
                  calls.push_back({ { "method", "add" }, { "params", { { "type", method == "camera" ? "Camera" : "Light" }, { "id", "$new" } } } });
                  calls.push_back({ { "method", "connect" }, { "params", { { "src", "$new" }, { "dst", render }, { "slot", slot } } } });
                  target = "$new";
               }
            }
            axes(target, "target", "target");
            for (auto& [k, v] : p.items())
               if (k != "node" && k != "render" && k != "target" && k != "label")
                  set(target, k, v);
         }
         if (calls.empty())
         {
            outError = method + ": nothing to change";
            return false;
         }
         if (!HandleRpcCommand("batch", { { "calls", calls } }, outResult, outError))
            return false;
         if (method != "place")
         {
            const auto it = agentargs::BatchIds().find("$new");
            outResult[method] = it != agentargs::BatchIds().end() ? json(it->second) : p.value("node", json());
            if (it != agentargs::BatchIds().end())
               agentargs::BatchIds().erase(it);
         }
         return true;
      }
      // Agent names (node, key, src, dst ...) onto the fields the handlers read; a copy only when one is used.
      // Every undo step this call makes is the agent's (UndoEntry::agent); nested calls (batch, add) count once.
      struct AgentDepth
      {
         AgentDepth() { gAgentEditDepth++; }
         ~AgentDepth() { gAgentEditDepth--; }
      } agentDepth;
      json canonParams;
      const bool canon = agentargs::NeedsWork(method, rawParams);
      if (canon)
      {
         canonParams = rawParams;
         if (!agentargs::Canon(method, canonParams, outError))
            return false;
      }
      const json& params = canon ? canonParams : rawParams;
      // From the first command on, every control records whether it was drawn greyed or hidden
      // (read back by param_ui_state). Cheap: one flag test per registered control.
      static const bool sProbeSet = []() {
         Modulation::Instance().SetStateProbe([](bool& disabled, bool& hidden) {
            ImGuiContext* g = ImGui::GetCurrentContext();
            disabled = g != nullptr && (g->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
            hidden = gParamRegisterOnly;
         });
         return true;
      }();
      (void)sProbeSet;
      // Show lock (ShowSafety.cpp) keeps nodes and cables where they are and
      // stands undo/redo still; a remote caller gets that as an error, not a
      // silent no-op. A batch is checked whole before anything in it runs.
      auto MovesTheGraph = [](const std::string& verb)
      {
         const std::string m = agentargs::ShortVerb(verb) ? agentargs::ShortVerb(verb) : verb;
         return m == "place" || m == "camera" || m == "light" || m == "delete_node" || m == "connect" || m == "disconnect" || m == "set_node_position" ||
                m == "auto_wire_inputs" || m == "undo" || m == "redo" ||
                m == "load_patch" || m == "load_patch_text" || m == "new_patch" ||
                m == "bind_mod" || m == "unbind_mod" || m == "set_expr" || m == "set_bypass" ||
                m == "edit" || m == "spawn" || m == "propose";
      };
      bool movesGraph = MovesTheGraph(method);
      if ((method == "batch" || method == "propose") && params.contains("calls") && params["calls"].is_array())
         for (const json& call : params["calls"])
            movesGraph = movesGraph || (call.is_object() && MovesTheGraph(call.value("method", std::string())));
      if (movesGraph && ShowLockBlocks())
      {
         outError = "show lock is on";
         return false;
      }

      if (method == "list_node_types")
      {
         json categories = json::object();
         for (const std::string& cat : NodeFactory::Instance().GetCategories())
         {
            json names = json::array();
            for (const std::string& n : NodeFactory::Instance().GetNodesInCategory(cat))
               if (!IsUnreleasedNode(n))
                  names.push_back(n);
            categories[cat] = names;
         }
         outResult = categories;
         return true;
      }
      else if (method == "create_node")
      {
         const std::string typeName = params.value("typeName", std::string());
         const std::string category = params.value("category", std::string());
         float x = params.value("x", 0.0f);
         float y = params.value("y", 0.0f);
         // No place given (an agent's or the CLI's add): a free spot, not the origin. A run of adds a few
         // seconds apart reads left to right as a chain, each one right of the last; otherwise near the view.
         if (!params.contains("x") && !params.contains("y"))
         {
            static double lastAt = -100.0;
            static ImVec2 lastPos;
            double now = double{};
            if (ImGui::GetCurrentContext() != nullptr)
               now = ImGui::GetTime();
            const bool chain = now - lastAt < 20.0 && FindNodeByIndex(sLastSpawnIndex) != nullptr;
            const ImVec2 want = chain ? ImVec2(lastPos.x + 320.0f, lastPos.y) : gViewCenterCanvas;  // ui-audit-ok: rpc (RPC parsing and canvas spawn spots, patch data)
            const ImVec2 at = FindFreeSpawnPosition(want);
            x = at.x, y = at.y;
            lastAt = now, lastPos = at;
         }
         GraphNode* gn = SpawnNode(typeName, category, x, y);
         if (gn == nullptr)
         {
            outError = "unknown node type '" + typeName + "'";
            return false;
         }
         sLastSpawnIndex = gn->index;
         outResult = { {"index", gn->index} };
         return true;
      }
      else if (method == "delete_node")
      {
         const int index = params.value("index", -1);
         if (FindNodeByIndex(index) == nullptr)
         {
            outError = "unknown node index";
            return false;
         }
         RemoveNodeByIndex(index);
         outResult = json::object();
         return true;
      }
      else if (method == "connect")
      {
         const int srcIndex = params.value("srcIndex", -1);
         const int srcOutput = params.value("srcOutput", 0);
         const int dstIndex = params.value("dstIndex", -1);
         const int dstSlot = params.value("dstSlot", -1);
         if (!ConnectNodes(srcIndex, srcOutput, dstIndex, dstSlot, outError))
            return false;
         outResult = json::object();
         return true;
      }
      else if (method == "disconnect")
      {
         if (params.contains("dstPin"))
         {
            const int dstPin = params.value("dstPin", -1);
            if (dstPin < 0)
            {
               outError = "invalid destination pin";
               return false;
            }
            PushUndoCheckpoint();
            DisconnectDstPin(dstPin);
            outResult = json::object();
            return true;
         }
         const int linkId = params.value("linkId", -1);
         if (FindLink(linkId) == nullptr)
         {
            outError = "unknown link id";
            return false;
         }
         PushUndoCheckpoint();
         DisconnectLinkById(linkId);
         outResult = json::object();
         return true;
      }
      else if (method == "get_graph")
      {
         json out = PatchJson::ToJson(BuildPatchData());
         // Patch::Data's cable records carry endpoints but no link id, since
         // ids are a live editor concept and never hit the patch file. The
         // disconnect() method needs one, so publish gLinks alongside the
         // patch, with each pin decoded back to a node index + slot/output.
         json links = json::array();
         for (const LinkInfo& link : gLinks)
         {
            json entry = { {"id", link.id} };
            entry["srcIndex"] = GraphNode::NodeIndexFromPin(link.srcPin);
            entry["srcOutput"] = GraphNode::IsOutputPin(link.srcPin)
                                    ? GraphNode::OutputIndexFromPin(link.srcPin)
                                    : 0;
            entry["dstIndex"] = GraphNode::NodeIndexFromPin(link.dstPin);
            const int dstOff = GraphNode::OffsetFromPin(link.dstPin);
            if (GraphNode::IsParamPin(link.dstPin))
               entry["dstParamPin"] = dstOff - GraphNode::kParamBase;
            else if (GraphNode::IsColorPin(link.dstPin))
               entry["dstColorPin"] = GraphNode::ColorIndexFromPin(link.dstPin);
            else
               entry["dstSlot"] = dstOff - 1;
            links.push_back(entry);
         }
         out["links"] = links;
         if (CookProbe::gOn.load(std::memory_order_relaxed))   // View > Cook times on: each node's smoothed CPU cook ms
         {
            json cook = json::object();
            for (const GraphNode& gn : gNodes)
               if (gn.node != nullptr && CookProbe::Ms(gn.node.get()) >= 0.0f)
                  cook[std::to_string(gn.index)] = CookProbe::Ms(gn.node.get());
            out["cookMs"] = cook;
         }
         outResult = out;
         return true;
      }
      else if (method == "explain")
      {
         JoinLiveTier1();
         outResult = json::object();
         outResult["text"] = ExplainLive(false, params.value("all", false));
         outResult["graph"] = json::parse(ExplainLive(true, true));
         return true;
      }
      else if (method == "get_params")
      {
         const int index = params.value("index", -1);
         GraphNode* gn = FindNodeByIndex(index);
         if (gn == nullptr)
         {
            outError = "unknown node index";
            return false;
         }
         std::vector<std::pair<std::string, std::string>> raw;
         Patch::SaveParams(gn->node.get(), raw);
         json out = json::object();
         if (!params.value("full", false))
         {
            for (const auto& kv : raw)
               out[kv.first] = kv.second;
            outResult = out;
            return true;
         }
         // What a control says about itself is known once its node was drawn, and a node off screen or just opened may not
         // have been: draw it first, so the answer does not depend on the view or on how busy the machine is.
         if (RemoteControl::MayWait("get_params"))
         {
            constexpr int kMostFrames = 3;   // a node without controls never registers any
            static int sFrames = 0;
            const std::vector<ParamRef>& drawn = Modulation::Instance().FrameParams();
            const bool there = std::any_of(drawn.begin(), drawn.end(), [&](const ParamRef& r) { return r.nodeIndex == gn->index; });
            if (sFrames == 0 || (!there && sFrames < kMostFrames))
            {
               sFrames++;
               gParamProbeNode = gn->index;
               RemoteControl::Wait();
               return true;
            }
            sFrames = 0;
            gParamProbeNode = -1;
         }
         // full: each key with what the node's control says about it (label, range, options) and
         // whether it is modulated or has an expression. Keys with no drawn control carry the value only.
         for (const auto& kv : raw)
         {
            json entry = { { "value", kv.second } };
            // Saved keys carry the member's type letter ("f strength"); the controls and the chat know the bare name.
            const std::string bare = kv.first.size() > 2 && kv.first[1] == ' ' ? kv.first.substr(2) : kv.first;  // ui-audit-ok: rpc (RPC parsing and canvas spawn spots, patch data)
            const int param = ParamIndexOfKeyOnNode(*gn, bare);
            if (param >= 0)
               if (const ParamRef* ref = Modulation::Instance().KnownParam(gn->index, param))
               {
                  entry["label"] = ref->name;
                  entry["min"] = ref->minValue;
                  entry["max"] = ref->maxValue;
                  entry["step"] = ref->step;
                  entry["kind"] = ref->isEnum ? "enum" : ref->isBool ? "bool" : ref->step >= 1.0f ? "int" : "float";
                  if (!ref->enumOptions.empty())
                     entry["options"] = ref->enumOptions;
                  entry["modulatable"] = true;
                  entry["modulated"] = Modulation::Instance().IsModulated(gn->index, param);
                  entry["expression"] = Modulation::Instance().HasExpression(gn->index, param);
               }
            out[bare] = entry;
         }
         outResult = { { "index", gn->index }, { "type", gn->typeName }, { "title", NodeTitle(*gn) }, { "params", out } };
         return true;
      }
      else if (method == "param_ui_state")
      {
         // How each saved parameter of one node was drawn on the last frame: live, greyed out
         // (disabled) or not drawn (hidden, registered only). The dimming audit
         // (scripts/audit_dimming.py) pairs this with an output hash to find controls that are live
         // but change nothing, and greyed ones that change something. Expand the node first -
         // a collapsed node draws nothing, so every control reads as hidden.
         const int index = params.value("index", -1);
         GraphNode* gn = FindNodeByIndex(index);
         if (gn == nullptr)
         {
            outError = "unknown node index";
            return false;
         }
         struct Collector : public ParamVisitor
         {
            std::map<const void*, std::pair<std::string, char>> byAddr;
            std::vector<std::pair<std::string, char>> keys;
            void Float(const char* n, float& v) override { byAddr[&v] = { n, 'f' }; keys.push_back({ n, 'f' }); }
            void Int(const char* n, int& v) override { byAddr[&v] = { n, 'i' }; keys.push_back({ n, 'i' }); }
            void Bool(const char* n, bool& v) override { byAddr[&v] = { n, 'b' }; keys.push_back({ n, 'b' }); }
            void Text(const char*, std::string&) override {}
            void Color(const char*, float*) override {}
         } col;
         gn->node->VisitParams(col);
         json controls = json::array();
         std::set<std::string> matched;
         for (const ParamRef& r : Modulation::Instance().FrameParams())
         {
            if (r.nodeIndex != index)
               continue;
            json c = { {"name", r.name}, {"paramIndex", r.paramIndex}, {"min", r.minValue}, {"max", r.maxValue},
                       {"step", r.step}, {"isEnum", r.isEnum}, {"isBool", r.isBool}, {"momentary", r.momentary},
                       {"disabled", r.disabled}, {"hidden", r.hidden} };
            c["value"] = r.shownValue;
            auto it = r.srcAddr != nullptr ? col.byAddr.find(r.srcAddr) : col.byAddr.end();
            if (it != col.byAddr.end())
            {
               c["key"] = it->second.first;
               c["kind"] = std::string(1, it->second.second);
               matched.insert(it->second.first);
            }
            if (const ParamRef* k = Modulation::Instance().KnownParam(index, r.paramIndex))
               c["options"] = (int)k->enumOptions.size();
            controls.push_back(c);
         }
         json unmatched = json::array();
         for (const auto& k : col.keys)
            if (!matched.count(k.first))
               unmatched.push_back(k.first);
         outResult = { {"controls", controls}, {"unmatchedKeys", unmatched} };
         return true;
      }
      else if (method == "output_hash")
      {
         // A hash and mean brightness of one node's image output as of the last cooked frame, without
         // writing a file. The dimming audit compares these before and after changing a control.
         const int index = params.value("index", -1);
         const int output = params.value("output", 0);
         GraphNode* gn = FindNodeByIndex(index);
         if (gn == nullptr)
         {
            outError = "unknown node index";
            return false;
         }
         int w = 0, h = 0;
         std::vector<unsigned char> rgba;
         if (!ReadNodeImageRgba8(gn->node.get(), output, false, w, h, rgba))
         {
            outError = "the node has no image output";
            return false;
         }
         unsigned long long hash = 1469598103934665603ull;
         double sum = 0.0;
         for (size_t i = 0; i < rgba.size(); i++)
         {
            hash = (hash ^ rgba[i]) * 1099511628211ull;
            sum += rgba[i];
         }
         outResult = { {"hash", std::to_string(hash)}, {"width", w}, {"height", h},
                       {"mean", rgba.empty() ? 0.0 : sum / (double)rgba.size()} };
         return true;
      }
      else if (method == "geometry_stats")
      {
         // What a geometry node hands downstream after a cook: mesh size, any bad data, point cloud and curve
         // sizes, and the cook warning. The chain audit (scripts/audit_chains.py) reads this at the end of a chain.
         const int index = params.value("index", -1);
         GraphNode* gn = FindNodeByIndex(index);
         if (gn == nullptr)
         {
            outError = "unknown node index";
            return false;
         }
         static int sGeoFrame = 1 << 27;
         gn->node->CookIfNeeded(++sGeoFrame);
         IGeometrySource* gs = dynamic_cast<IGeometrySource*>(gn->node.get());
         if (gs == nullptr)
         {
            outError = "the node has no geometry output";
            return false;
         }
         const Mesh& m = gs->GetMesh();
         long long nonFinite = 0, badIndex = 0;
         for (const Vertex& v : m.vertices)
            if (!std::isfinite(v.px) || !std::isfinite(v.py) || !std::isfinite(v.pz) ||
                !std::isfinite(v.nx) || !std::isfinite(v.ny) || !std::isfinite(v.nz))
               nonFinite++;
         for (unsigned ix : m.indices)
            if (ix >= m.vertices.size())
               badIndex++;
         const std::vector<Particle>* pc = gs->GetPointCloud();
         const Polyline* cv = gs->GetCurve();
         long long cloudBad = 0;
         if (pc != nullptr)
            for (const Particle& q : *pc)
               if (!std::isfinite(q.px) || !std::isfinite(q.py) || !std::isfinite(q.pz))
                  cloudBad++;
         long long curveBad = 0;
         if (cv != nullptr)
            for (float c : cv->points)
               if (!std::isfinite(c))
                  curveBad++;
         std::string warning;
         if (auto* cw = dynamic_cast<ICookWarningSource*>(gn->node.get()))
            warning = cw->CookWarning();
         outResult = { {"verts", (long long)m.vertices.size()}, {"tris", (long long)(m.indices.size() / 3)},  // ui-audit-ok: rpc (RPC parsing and canvas spawn spots, patch data)
                       {"indexCount", (long long)m.indices.size()}, {"nonFinite", nonFinite},
                       {"badIndex", badIndex}, {"points", pc ? (long long)pc->size() : 0LL},
                       {"pointsBad", cloudBad}, {"curvePoints", cv ? (long long)(cv->points.size() / 3) : 0LL},  // ui-audit-ok: rpc (RPC parsing and canvas spawn spots, patch data)
                       {"curveBad", curveBad},
                       {"maskMismatch", (!m.faceMask.empty() && m.faceMask.size() != m.indices.size() / 3) ? 1 : 0},  // ui-audit-ok: rpc (RPC parsing and canvas spawn spots, patch data)
                       {"warning", warning} };
         return true;
      }
      else if (method == "audio_hash")
      {
         // Renders the patch's master output offline for `seconds` and returns a hash plus peak and RMS.
         // Any note source in the patch plays `notes` (MIDI numbers, default a C major triad) from time zero
         // for 60% of the render. This stops the live audio device and leaves it stopped; it exists so the
         // dimming audit can ask "did that control change the sound". Same loop as the headless audio take.
         const double seconds = std::clamp(params.value("seconds", 0.5), 0.05, 4.0);   // ui-audit-ok: rpc argument range
         std::vector<int> notes = params.value("notes", std::vector<int>{ 60, 64, 67 });
         if (AudioEngine::Instance().SampleRate() > 0.0)
            AudioEngine::Instance().Stop();
         if (gHeadlessAudioRate <= 0.0)
            gHeadlessAudioRate = 48000.0;
         const double rate = gHeadlessAudioRate;
         static int sFrame = 1 << 28;
         Transport::Instance().Seek(0.0);
         Transport::Instance().SetOfflineMode(true, rate);
         Transport::Instance().SetPlaying(true);
         Transport::Instance().SetOfflineVideoTime(0.0);
         ++sFrame;
         ApplyModulationAndPalette(sFrame);
         for (GraphNode& gn : gNodes)
            if (!gn.node->bypassed)
               gn.node->CookIfNeeded(sFrame);
         ForceAudioRepare();
         RebuildAudioTopology();

         static int sNoteTag = 0;
         std::vector<NoteEventQueue*> queues;
         for (GraphNode& gn : gNodes)
            if (auto* ns = dynamic_cast<INoteSource*>(gn.node.get()))
               if (AudioNode* an = ns->GetAudioNode())
                  if (NoteEventQueue* q = an->NoteOutbox())
                     queues.push_back(q);
         std::vector<int> voices(notes.size());
         for (size_t i = 0; i < notes.size(); i++)
         {
            voices[i] = NextVoiceId();
            NoteEvent ev;
            ev.note = notes[i];
            ev.velocity = 0.8f;
            ev.source = &sNoteTag;
            ev.voiceId = voices[i];
            ev.isNoteOn = true;
            ev.frameOffset = 0;
            for (NoteEventQueue* q : queues)
               q->Push(ev);
         }

         static float sL[kAudioMaxBlockFrames];
         static float sR[kAudioMaxBlockFrames];
         static float* sCh[2] = { sL, sR };
         const long long total = (long long)std::llround(seconds * rate);
         const long long offAt = (long long)std::llround(total * 0.6);
         bool released = false;
         long long done = 0, step = 0;
         unsigned long long hash = 1469598103934665603ull;
         double sumSq = 0.0, peak = 0.0, lowSq = 0.0, tailSq = 0.0, lowState = 0.0;
         long long zcr = 0, tailN = 0, sampleIdx = 0;
         float prevL = 0.0f;
         const double lowK = 1.0 - std::exp(-6.2831853 * 500.0 / rate);
         const int blockCap = OfflineAudioBlockFrames();
         while (done < total)
         {
            ++sFrame;
            Transport::Instance().SetOfflineVideoTime((double)step / 60.0);
            ApplyModulationAndPalette(sFrame);
            for (GraphNode& gn : gNodes)
               if (!gn.node->bypassed)
                  gn.node->CookIfNeeded(sFrame);
            ++step;
            const long long target = std::min(total, (long long)std::llround((double)step * rate / 60.0));
            while (done < target)
            {
               const int n = (int)std::min<long long>(blockCap, target - done);
               if (!released && done >= offAt)
               {
                  released = true;
                  for (size_t i = 0; i < notes.size(); i++)
                  {
                     NoteEvent ev;
                     ev.note = notes[i];
                     ev.source = &sNoteTag;
                     ev.voiceId = voices[i];
                     ev.isNoteOn = false;
                     ev.frameOffset = 0;
                     for (NoteEventQueue* q : queues)
                        q->Push(ev);
                  }
               }
               AudioBuffer buf;
               buf.channels = sCh;
               buf.numChannels = 2;
               buf.numFrames = n;
               AudioEngine::Instance().ProcessOffline(buf);
               for (int i = 0; i < n; i++)
                  for (int ch = 0; ch < 2; ch++)
                  {
                     const float v = sCh[ch][i];
                     unsigned int bits;
                     std::memcpy(&bits, &v, 4);
                     hash = (hash ^ bits) * 1099511628211ull;
                     sumSq += (double)v * v;
                     peak = std::max(peak, (double)std::fabs(v));
                  }
               for (int i = 0; i < n; i++, sampleIdx++)
               {
                  const float l = sCh[0][i];
                  if ((l >= 0.0f) != (prevL >= 0.0f))
                     zcr++;
                  prevL = l;
                  lowState += lowK * ((double)l - lowState);
                  lowSq += lowState * lowState;
                  if (sampleIdx >= offAt)
                  {
                     tailSq += (double)l * l;
                     tailN++;
                  }
               }
               done += n;
            }
         }
         Transport::Instance().SetOfflineMode(false);
         Transport::Instance().SetPlaying(false);
         outResult = { {"hash", std::to_string(hash)}, {"peak", peak},
                       {"rms", std::sqrt(sumSq / std::max(1.0, (double)total * 2.0))},
                       {"zcr", zcr}, {"lowRms", std::sqrt(lowSq / std::max(1.0, (double)total))},
                       {"tailRms", std::sqrt(tailSq / std::max(1.0, (double)tailN))},
                       {"noteSources", (int)queues.size()} };
         return true;
      }
      else if (method == "set_param")
      {
         const int index = params.value("index", -1);
         const std::string name = params.value("name", std::string());
         GraphNode* gn = FindNodeByIndex(index);
         if (gn == nullptr)
         {
            outError = "unknown node index";
            return false;
         }
         // Params are keyed "<type letter> <name>" (Patch.h's f/i/b/c/s
         // convention) - find the existing key for `name` so we replay it
         // with the right type letter rather than guessing one.
         std::vector<std::pair<std::string, std::string>> raw;
         Patch::SaveParams(gn->node.get(), raw);
         std::string matchedKey;
         for (const auto& kv : raw)
         {
            const size_t sp = kv.first.find(' ');
            if (sp != std::string::npos && kv.first.substr(sp + 1) == name)
            {
               matchedKey = kv.first;
               break;
            }
         }
         if (matchedKey.empty())
         {
            outError = "unknown param '" + name + "' on this node";
            return false;
         }
         std::string valueStr;
         if (params.contains("value"))
         {
            const json& v = params["value"];
            if (v.is_string())
               valueStr = v.get<std::string>();
            else
               valueStr = v.dump();
         }
         // `set <node> <key> =sin(t)` is a formula, as typing it into the field is: the param turns purple.
         const bool numeric = matchedKey[0] == 'f' || matchedKey[0] == 'i';
         const size_t lead = valueStr.find_first_not_of(" \t");
         if (numeric && lead != std::string::npos && valueStr[lead] == '=')
         {
            HandleTerminalRpc("set_expr", { { "index", index }, { "key", name }, { "text", valueStr } }, outResult, outError);
            return outError.empty();
         }
         PushUndoCheckpoint();
         Patch::LoadParams(gn->node.get(), { { matchedKey, valueStr } });
         // Text is code or a file path: compile it or load the file now, as the editor's Apply and a patch load do,
         // so the canvas shows what was set (a Field kernel otherwise keeps running its old program).
         if (matchedKey[0] == 's')
            ReloadDerivedState(gn->node.get());
         // A plain value replaces a formula, as it does in the field.
         if (numeric)
         {
            int param = ParamIndexOfKeyOnNode(*gn, name);
            if (param < 0)
               param = ParamIndexOfKeyOnNode(*gn, "p." + name);
            if (param >= 0)
               Modulation::Instance().ClearExpression(gn->index, param);
         }
         outResult = json::object();
         if (matchedKey[0] == 's')
            if (const std::string err = gn->node->CodeError(); !err.empty())
               outResult["codeError"] = err;  // set, but it does not compile: say so instead of a silent ok
         if (numeric)
         {
            // A value past the control's range is held at its edge. Say so, so an agent that asked for 14 and got 10
            // does not build on a number it never set.
            constexpr double kClampTolerance = 1e-4;
            char* endAsked = nullptr;
            const double asked = std::strtod(valueStr.c_str(), &endAsked);
            if (endAsked != valueStr.c_str() && *endAsked == '\0')
            {
               std::vector<std::pair<std::string, std::string>> after;
               Patch::SaveParams(gn->node.get(), after);
               for (const auto& kv : after)
                  if (kv.first == matchedKey)
                  {
                     const double got = std::strtod(kv.second.c_str(), nullptr);
                     if (std::isfinite(asked) && std::fabs(got - asked) > kClampTolerance * std::max(1.0, std::fabs(asked)))
                        outResult["clamped"] = { { "asked", asked }, { "got", got } };
                     break;
                  }
            }
         }
         return true;
      }
      else if (method == "set_node_position" || method == "get_node_position")
      {
         const int index = params.value("index", -1);
         GraphNode* gn = FindNodeByIndex(index);
         if (gn == nullptr)
         {
            outError = "unknown node index";
            return false;
         }
         ed::EditorContext* prevEditor = ed::GetCurrentEditor();
         ed::SetCurrentEditor(gEditor);
         if (method == "set_node_position")
         {
            const float x = params.value("x", 0.0f);
            const float y = params.value("y", 0.0f);
            ed::SetNodePosition(gn->NodeId(), ImVec2(x, y));
            outResult = json::object();
         }
         else
         {
            const ImVec2 p = ed::GetNodePosition(gn->NodeId());
            outResult = { {"x", p.x}, {"y", p.y} };
         }
         ed::SetCurrentEditor(prevEditor);
         return true;
      }
      else if (method == "import")
      {
         // Files from the user's computer, as if dropped on the canvas: on a node (`index`) they load into it, on a
         // free spot they spawn the node their kind wants (a sample, an image, a video, a model, a .mid, a patch).
         std::vector<std::string> paths;
         for (const json& p : params.value("paths", json::array()))
         {
            std::string path = p.is_string() ? p.get<std::string>() : std::string();
            std::error_code ec;
            if (path.empty() || !std::filesystem::exists(AppPaths::FsPath(path), ec))
            {
               outError = "no file at '" + path + "'";
               return false;
            }
            paths.push_back(path);
         }
         if (paths.empty())
         {
            outError = "import needs paths";
            return false;
         }
         ImVec2 at;
         if (params.contains("index"))
         {
            GraphNode* gn = FindNodeByIndex(params.value("index", -1));
            if (gn == nullptr)
            {
               outError = "unknown node index";
               return false;
            }
            ed::EditorContext* prevEditor = ed::GetCurrentEditor();
            ed::SetCurrentEditor(gEditor);
            at = ed::GetNodePosition(gn->NodeId()) + ImVec2(24.0f, 48.0f);  // ui-audit-ok: rpc (RPC parsing and canvas spawn spots, patch data)
            ed::SetCurrentEditor(prevEditor);
         }
         else
            at = FindFreeSpawnPosition(gViewCenterCanvas);
         gDropAtCanvas = true;
         gDropCanvasPos = at;
         gDropPos = ImVec2(-1e6f, -1e6f); // off every panel, so only the canvas takes it  // ui-audit-ok: rpc (RPC parsing and canvas spawn spots, patch data)
         gDroppedFiles.insert(gDroppedFiles.end(), paths.begin(), paths.end());
         outResult = { { "files", (int)paths.size() } };
         return true;
      }
      else if (method == "reveal")
      {
         // A file in Finder / Explorer, selected: where a save or render went.
         const std::string path = params.value("path", std::string());
         std::error_code ec;
         if (path.empty() || !std::filesystem::exists(AppPaths::FsPath(path), ec))
         {
            outError = "no file at '" + path + "'";
            return false;
         }
         Platform::RevealInFileManager(path);
         outResult = json::object();
         return true;
      }
      else if (method == "fit_view")
      {
         gRequestFitView = true;
         outResult = json::object();
         return true;
      }
      else if (method == "fit_view_node")
      {
         const int index = params.value("index", -1);
         if (FindNodeByIndex(index) == nullptr)
         {
            outError = "unknown node index";
            return false;
         }
         gRequestFitViewNodeIndex = index;
         gRequestFitViewNodeZoom = params.value("zoom", false);
         outResult = json::object();
         return true;
      }
      else if (method == "focus")
      {
         // The chat's node and param links: select the node and frame it, never zooming in.
         GraphNode* gn = FindNodeByIndex(params.value("index", -1));
         if (gn == nullptr)
         {
            outError = "unknown node index";
            return false;
         }
         ed::EditorContext* previous = ed::GetCurrentEditor();
         ed::SetCurrentEditor(gEditor);
         ed::ClearSelection();
         ed::SetCurrentEditor(previous);
         gPendingSelect.assign(1, gn->NodeId());
         gRequestFitViewNodeIndex = gn->index;
         gRequestFitViewNodeZoom = false;
         outResult = { { "index", gn->index } };
         // A param link also flashes that control: the same highlight "View in Modulation Matrix"
         // sets, which the matrix row and the node's own control both draw.
         const std::string key = params.value("key", std::string());
         const int param = key.empty() ? -1 : ParamIndexOfKeyOnNode(*gn, key);
         if (param >= 0)
         {
            // A control behind "show more" opens the node's params so there is something to see.
            bool drawn = false;
            for (const ParamRef& r : Modulation::Instance().FrameParams())
               drawn = drawn || (r.nodeIndex == gn->index && r.paramIndex == param && !r.hidden);
            if (!drawn)
               gn->showParams = gn->showAdvancedParams = true;
            gModMatrixHighlightNode = gn->index;
            gModMatrixHighlightParam = param;
            if (ImGui::GetCurrentContext() != nullptr)
               gModMatrixHighlightUntil = ImGui::GetTime() + tok::motion_s_highlight_long;
            gModMatrixScrollPending = true;
            outResult["param"] = param;
         }
         return true;
      }
      else if (method == "expand_node")
      {
         const int index = params.value("index", -1);
         GraphNode* gn = FindNodeByIndex(index);
         if (gn == nullptr)
         {
            outError = "unknown node index";
            return false;
         }
         // Documentation screenshots: both "params start collapsed" flags
         // (GraphNode.h) default off so a fresh node leads with its preview -
         // force them open so the full param body actually renders.
         gn->showParams = true;
         gn->showAdvancedParams = params.value("advanced", true);   // false: the "show less" look a fresh node has
         outResult = json::object();
         return true;
      }
      else if (method == "auto_wire_inputs")
      {
         // Feeds every otherwise-unconnected input slot on a node with a
         // plausible source, since most filter/effect/operator nodes render
         // blank with nothing wired in. Spawns one shared feeder per slot
         // *kind* needed (image/audio/note/geometry/modulator), tucked far
         // off in canvas space so it never intrudes on the target's own
         // on-screen rect that screenshot_node crops to - fit_view_node
         // frames only the target node regardless of where else on the
         // canvas a feeder sits.
         //
         // ConnectNodes() below re-validates every guess through the same
         // IsInputSlotCompatible() the UI itself uses, so a wrong guess here
         // just fails to wire that slot rather than mis-wiring it - this
         // deliberately doesn't cover Render3DNode's camera/light/environment
         // slots or SetColorNode's palette slot, both multi-kind special
         // cases not worth the complexity here.
         const int index = params.value("index", -1);
         GraphNode* gn = FindNodeByIndex(index);
         if (gn == nullptr)
         {
            outError = "unknown node index";
            return false;
         }

         std::map<std::string, int> feederIndexByType;
         // SpawnNode() push_backs onto gNodes, which can reallocate and
         // invalidate every GraphNode* into it - including whatever the
         // caller was holding. ensureFeeder always re-resolves through
         // FindNodeByIndex(), and callers below re-resolve `target` after
         // calling it, precisely so no pointer is held across a spawn.
         auto ensureFeeder = [&](const std::string& typeName,
                                 const std::string& category) -> GraphNode*
         {
            auto it = feederIndexByType.find(typeName);
            if (it != feederIndexByType.end())
               return FindNodeByIndex(it->second);
            GraphNode* feeder = SpawnNode(typeName, category, -8000.0f,
                                          -8000.0f + (float)feederIndexByType.size() * 400.0f);
            if (feeder != nullptr)
               feederIndexByType[typeName] = feeder->index;
            return feeder;
         };

         json wired = json::array();
         const int inputs = InputCountFor(*gn);
         for (int slot = 0; slot < inputs; slot++)
         {
            GraphNode* target = FindNodeByIndex(index); // re-resolve: a prior iteration may have spawned a feeder
            if (target == nullptr)
               break;

            GraphNode* feeder = nullptr;
            if (AudioCable* cable = target->node->AudioInputSlot(slot))
            {
               if (cable->IsConnected())
                  continue;
               feeder = ensureFeeder("Wavetable", "Synths");
            }
            else if (NoteCable* cable = target->node->NoteInputSlot(slot))
            {
               if (cable->IsConnected())
                  continue;
               feeder = ensureFeeder("MIDI Notes", "Notes");
            }
            else if (IGeometrySource** field = target->node->GeometryInputSlot(slot))
            {
               if (*field != nullptr)
                  continue;
               feeder = ensureFeeder("Sphere", "3D");
            }
            else if (IModulator** field = target->node->ModulatorInputSlot(slot))
            {
               if (*field != nullptr)
                  continue;
               feeder = ensureFeeder("Envelope", "Modulators");
            }
            else if (ImageCable* cable = CableFor(*target, slot))
            {
               if (cable->IsConnected())
                  continue;
               feeder = ensureFeeder("Shape", "Source");
            }
            if (feeder == nullptr)
               continue;

            std::string ignoredErr;
            if (ConnectNodes(feeder->index, 0, index, slot, ignoredErr))
               wired.push_back(slot);
         }

         json feederIndices = json::array();
         for (const auto& kv : feederIndexByType)
            feederIndices.push_back(kv.second);
         outResult = { {"wiredSlots", wired}, {"feederIndices", feederIndices} };
         return true;
      }
      else if (method == "load_patch_text")
      {
         // Patch source in the request, no temp file. Applied as one undo step.
         Patch::Data data;
         std::string readError;
         if (!Patch::ReadText(params.value("text", std::string()), data, readError))
         {
            outError = readError;
            return false;
         }
         if (!LoadPatchDataImpl(data, std::string(), true))
         {
            outError = gPatchStatus;
            return false;
         }
         outResult = { {"nodes", (int)gNodes.size()}, {"status", gPatchStatus} };
         return true;
      }
      else if (method == "patch_text")
      {
         // The open patch as .inf text, read-only: what a Field Coder propose card edits.
         std::string text;
         if (!Patch::WriteText(BuildPatchData(), text))
         {
            outError = "could not write the patch";
            return false;
         }
         outResult = { {"text", text} };
         return true;
      }
      else if (method == "validate_patch_text")
      {
         // The strict check the CLI runs before a load, against patch source
         // held in the request. Nothing on the canvas changes.
         Patch::Data data;
         std::string readError;
         std::vector<Headless::Issue> errors, warnings;
         if (!Patch::ReadText(params.value("text", std::string()), data, readError))
            errors.push_back({ "E_LOAD", readError, 0, -1 });
         else
         {
            const PatchSchema::Env env = MakeSchemaEnv(false);
            PatchSchema::Resolve(data, env, errors);
            if (errors.empty())
               PatchSchema::ResolveKeys(data, env, errors);
            if (errors.empty())
               PatchSchema::Validate(data, env, errors, warnings);
            if (params.value("strict", true))
               Headless::PromoteWarnings(warnings, errors);
         }
         auto issuesJson = [](const std::vector<Headless::Issue>& v)
         {
            json a = json::array();
            for (const Headless::Issue& is : v)
               a.push_back({ {"code", is.code}, {"message", is.message}, {"line", is.line}, {"node", is.node}, {"hint", is.hint} });
            return a;
         };
         outResult = { {"ok", errors.empty()}, {"errors", issuesJson(errors)}, {"warnings", issuesJson(warnings)},
                       {"nodes", (int)data.nodes.size()} };
         return true;
      }
      else if (method == "describe")
      {
         // The static schema of one node type (or the list of types when none is
         // given). Control ranges need a drawn node, so they are the CLI's job:
         // `Infinite --describe <type> --json`.
         const std::string type = params.value("type", std::string());
         if (type.empty())
         {
            json cats = json::object();
            for (const std::string& cat : NodeFactory::Instance().GetCategories())
            {
               json names = json::array();
               for (const std::string& n : NodeFactory::Instance().GetNodesInCategory(cat))
                  if (!IsUnreleasedNode(n))
                     names.push_back(n);
               cats[cat] = names;
            }
            outResult = { {"types", cats} };
            return true;
         }
         const PatchSchema::TypeSchema* ts = SchemaFor(type);
         if (ts == nullptr)
         {
            outError = "unknown node type '" + type + "'";
            return false;
         }
         json pj = json::array(), in = json::array(), out = json::array();
         for (const auto& pi : ts->params)
            pj.push_back({ {"key", pi.key}, {"kind", std::string(1, pi.kind)}, {"default", pi.def} });
         for (const auto& si : ts->inputs)
            in.push_back({ {"slot", si.slot}, {"kind", si.kind}, {"label", si.label} });
         for (const auto& oi : ts->outputs)
            out.push_back({ {"label", oi.label}, {"kind", oi.kind}, {"modulator", oi.modulator} });
         outResult = { {"type", ts->name}, {"category", ts->category}, {"params", pj}, {"inputs", in}, {"outputs", out},
                       {"canBypass", ts->canBypass}, {"hardwareDriven", ts->hardwareDriven},
                       {"liveInput", ts->liveInput}, {"machineDependent", ts->machineDependent}, {"profileDependent", ts->profileDependent},
                       {"help", NodeHelpTextFor(ts->name, ts->category)} };
         if (const auto notes = api::Notes(ts->name); !notes.empty())
            outResult["notes"] = notes;
         return true;
      }
      else if (method == "batch")
      {
         // Array of {method, params} run in one frame, all or nothing, as ONE
         // undo step. On the first failure everything already done is undone.
         // Node indices are renumbered by that undo (ApplyPatchData remaps), so
         // a caller that rolled back should re-read get_graph.
         if (!params.contains("calls") || !params["calls"].is_array())
         {
            outError = "batch needs a 'calls' array of {method, params}";
            return false;
         }
         PushUndoCheckpoint(); // the single checkpoint for the whole batch
         const size_t undoDepth = gUndoStack.size();
         const bool wasSuppressed = gSuppressUndoCheckpoints;
         if (!wasSuppressed)
            agentargs::BatchIds().clear();  // `add` ids name nodes within the outermost batch only
         gSuppressUndoCheckpoints = true; // calls inside must not add their own
         json results = json::array();
         std::string failMsg;
         int failAt = -1;
         for (size_t i = 0; i < params["calls"].size() && failAt < 0; i++)
         {
            const json& call = params["calls"][i];
            const std::string m = call.value("method", std::string());
            if (m.empty() || m == "batch" || m == "undo" || m == "redo" || m == "new_patch" || m == "load_patch")
            {
               failMsg = "method '" + m + "' is not allowed inside a batch";
               failAt = (int)i;
               break;
            }
            // A string "$N.field" in the params is result N's field, so one batch can add a node and
            // then wire it (the chat's `add <Type> after @a`).
            json callParams = call.contains("params") ? call["params"] : json::object();
            for (auto& [name, value] : callParams.items())
               if (value.is_string())
               {
                  const std::string text = value.get<std::string>();
                  const size_t dot = text.find('.');
                  if (text.size() > 3 && text[0] == '$' && dot != std::string::npos)  // ui-audit-ok: rpc (RPC parsing and canvas spawn spots, patch data)
                  {
                     const int at = atoi(text.substr(1, dot - 1).c_str());
                     const std::string field = text.substr(dot + 1);
                     if (at >= 0 && at < (int)results.size() && results[at].contains(field))
                        value = results[at][field];
                  }
               }
            json r;
            std::string e;
            if (!HandleRpcCommand(m, callParams, r, e))
            {
               failMsg = m + ": " + e;
               failAt = (int)i;
               break;
            }
            results.push_back(r);
         }
         gSuppressUndoCheckpoints = wasSuppressed;
         if (failAt >= 0)
         {
            if (gUndoStack.size() == undoDepth)
            {
               // Not a user undo: it backs out calls the lock let through.
               const bool wasLocked = gShowLock;
               gShowLock = false;
               Undo();
               gShowLock = wasLocked;
               gRedoStack.clear(); // the rolled-back attempt is not something to redo
            }
            outError = "batch call " + std::to_string(failAt) + " failed, nothing applied - " + failMsg;
            return false;
         }
         outResult = { {"results", results} };
         return true;
      }
      else if (method == "propose")
      {
         // Agent gate (agent-collab Block B): runs calls[] tentatively under one undo step,
         // validates the resulting graph (PatchSchema) and node code (CodeError()), and rolls
         // everything back if anything fails.
         if (!params.contains("calls") || !params["calls"].is_array())
         {
            outError = "propose needs a 'calls' array of {method, params}";
            return false;
         }
         const std::string label = params.value("label", std::string());
         const std::string undoLabel = label.empty() ? std::string("Agent") : ("Agent: " + label);
         PushUndoCheckpoint(undoLabel.c_str());
         const size_t undoDepth = gUndoStack.size();
         const bool wasSuppressed = gSuppressUndoCheckpoints;
         gSuppressUndoCheckpoints = true;

         json results = json::array();
         json errors = json::array();
         if (!wasSuppressed)
            agentargs::BatchIds().clear();  // `add` ids name nodes within the outermost batch only

         auto rollback = [&]()
         {
            gSuppressUndoCheckpoints = wasSuppressed;
            if (gUndoStack.size() == undoDepth)
            {
               const bool wasLocked = gShowLock;
               gShowLock = false;
               Undo();
               gShowLock = wasLocked;
               gRedoStack.clear();
            }
            outResult = { {"ok", false}, {"errors", errors} };
            return true;
         };

         for (size_t i = 0; i < params["calls"].size(); i++)
         {
            const json& call = params["calls"][i];
            const std::string m = call.value("method", std::string());
            if (m.empty() || m == "batch" || m == "propose" || m == "undo" || m == "redo" ||
                m == "new_patch" || m == "load_patch" || m == "load_patch_text")
            {
               errors.push_back({ {"code", "E_DISALLOWED_METHOD"}, {"call", (int)i}, {"method", m},
                                  {"message", "method '" + m + "' is not allowed inside propose"} });
               return rollback();
            }
            json callParams = call.contains("params") ? call["params"] : json::object();
            if (callParams.is_object())
               for (auto& [name, value] : callParams.items())
                  if (value.is_string())
                  {
                     const std::string text = value.get<std::string>();
                     const size_t dot = text.find('.');
                     if (text.size() > 3 && text[0] == '$' && dot != std::string::npos)  // ui-audit-ok: rpc (RPC parsing and canvas spawn spots, patch data)
                     {
                        const int at = atoi(text.substr(1, dot - 1).c_str());
                        const std::string field = text.substr(dot + 1);
                        if (at >= 0 && at < (int)results.size() && results[at].contains(field))
                           value = results[at][field];
                     }
                  }
            json r;
            std::string e;
            if (!HandleRpcCommand(m, callParams, r, e))
            {
               errors.push_back({ {"code", "E_CALL_FAILED"}, {"call", (int)i}, {"method", m}, {"message", e} });
               return rollback();
            }
            results.push_back(r);
         }
         gSuppressUndoCheckpoints = wasSuppressed;

         CollectPatchErrors(BuildPatchData(), errors);
         if (!errors.empty())
            return rollback();

         // The edit landed: the outcome `check` reports starts from here.
         AudioEngine::Instance().ResetCheckWindow();
         sCheckWindowStart = std::chrono::steady_clock::now();
         outResult = { {"ok", true}, {"results", results}, {"undo_id", gUndoStack.size()}, {"label", label},
                       {"next", "call check to hear and see the result"} };
         return true;
      }
      else if (method == "check")
      {
         // Agent outcome check: what propose cannot know. propose proves the edit is valid; check says
         // whether the patch now does anything - reaches an output, sounds, without NaN or clipping.
         // Never blocks: the window is whatever the audio thread has played since the last propose (or
         // reset), and an agent's next model round trip is longer than the window needs.
         if (params.value("reset", false))
         {
            AudioEngine::Instance().ResetCheckWindow();
            sCheckWindowStart = std::chrono::steady_clock::now();
            outResult = { {"ok", true}, {"reset", true}, {"note", "window restarted; call check again in a moment"} };
            return true;
         }
         json problems = json::array();
         const Patch::Data data = BuildPatchData();
         CollectPatchErrors(data, problems);

         std::string text;
         Patch::WriteText(data, text);
         const json unreachable = PatchReach::UnreachableNodes(text);
         bool hasAudioOut = false, hasOutput = false;
         for (const GraphNode& gn : gNodes)
         {
            hasAudioOut = hasAudioOut || gn.typeName == "Audio Out";
            hasOutput = hasOutput || gn.typeName == "Output";
         }
         if (!unreachable.empty())
            problems.push_back({ {"code", "W_UNREACHABLE"}, {"nodes", unreachable},
                                 {"message", std::to_string(unreachable.size()) + " node(s) reach no Output or Audio Out, so they do nothing"},
                                 {"hint", "cable them into the chain, or delete them"} });

         const AudioEngine::CheckWindow w = AudioEngine::Instance().ReadCheckWindow();
         const bool playing = Transport::Instance().IsPlaying();
         const double windowMs = sCheckWindowStart.time_since_epoch().count() == 0 ? -1.0   // ui-audit-ok: rpc sentinel
            : std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - sCheckWindowStart).count();
         const bool audioOn = AudioEngine::Instance().SampleRate() > 0.0;
         const bool heard = audioOn && w.resetLanded && w.samples > 0;
         if (hasAudioOut && !audioOn)
            problems.push_back({ {"code", "W_AUDIO_OFF"},
                                 {"message", "audio is off, so nothing in this patch can sound; loading a patch does not turn it on"},
                                 {"hint", "tell the user to turn audio on (New Synth, the Mixer's audio button, or Settings > Audio); do not change the patch for this"} });
         const auto db = [](float a) { return a > 1e-9f ? 20.0 * std::log10((double)a) : -180.0; };  // ui-audit-ok: unit (dB maths on a model value)
         if (heard && w.nonFinite > 0)
            problems.push_back({ {"code", "E_AUDIO_NAN"}, {"samples", w.nonFinite},
                                 {"message", "the output carried NaN/inf samples (a node is blowing up; the device hears silence or a burst)"},
                                 {"hint", "look for a feedback loop, a division by zero in code, or a filter with resonance past its limit"} });
         if (heard && w.over > 0)
            problems.push_back({ {"code", "W_AUDIO_CLIP"}, {"samples", w.over}, {"peak_db", db(w.peak)},
                                 {"message", "the output went past full scale and clips"},
                                 {"hint", "lower a gain or a level before Audio Out"} });
         if (heard && hasAudioOut && playing && w.nonFinite == 0 && w.peak < 3.2e-5f && windowMs >= 150.0)
            problems.push_back({ {"code", "W_AUDIO_SILENT"}, {"peak_db", db(w.peak)},
                                 {"message", "Audio Out is in the patch and the transport is playing, but nothing has sounded since the last edit"},
                                 {"hint", "check a sound source reaches Audio Out, a level is not at zero, and notes are being played"} });

         json sound = { {"playing", playing}, {"audio_out", hasAudioOut}, {"audio_on", audioOn},
                        {"peak_db", db(w.peak)}, {"rms_db", db(w.rms)}, {"non_finite", w.nonFinite}, {"clip_samples", w.over},
                        {"window_ms", windowMs < 0.0 ? json(nullptr) : json((int)windowMs)} };
         if (!w.resetLanded || (windowMs >= 0.0 && windowMs < 150.0))
            sound["settling"] = true;
         bool ok = true;
         for (const json& p : problems)
            ok = ok && p.value("code", std::string()).rfind("E_", 0) != 0;
         outResult = { {"ok", ok}, {"problems", problems}, {"sound", sound}, {"has_output", hasOutput},
                       {"unreachable", unreachable} };
         return true;
      }
      else if (method == "save_patch")
      {
         const std::string path = params.value("path", std::string());
         if (!SavePatchTo(path))
         {
            outError = gPatchStatus;
            return false;
         }
         outResult = json::object();
         return true;
      }
      else if (method == "load_patch")
      {
         const std::string path = params.value("path", std::string());
         if (!LoadPatchFrom(path))
         {
            outError = gPatchStatus;
            return false;
         }
         outResult = json::object();
         return true;
      }
      else if (method == "new_patch")
      {
         NewPatch();
         outResult = json::object();
         return true;
      }
      else if (method == "undo")
      {
         // The agent's undo: only a step an agent call made. The owner's own edits stay unless `any` is set
         // (`infinite undo any`), so an agent fixing its mistake never takes back something done by hand.
         if (!params.value("any", false))
         {
            if (gUndoStack.empty())
            {
               outError = "nothing to undo";
               return false;
            }
            if (!gUndoStack.back().agent)
            {
               outError = "the last change (" + UndoLabelAt(0) + ") was made by hand, not by an agent; `undo any` takes it back";
               return false;
            }
         }
         const std::string what = gUndoStack.empty() ? std::string() : UndoLabelAt(0);
         Undo();
         outResult = { { "undone", what } };
         return true;
      }
      else if (method == "redo")
      {
         Redo();
         outResult = json::object();
         return true;
      }
      else if (method == "screenshot_node")
      {
         // Documentation tooling: crop a PNG to exactly one node's on-screen
         // rect. Reads GL_FRONT (the last completed, already-swapped frame)
         // rather than GL_BACK, since this handler runs at the top of the
         // next frame (see RemoteControl::DrainPending's call site) - the
         // back buffer at that point holds stale/undefined content, while
         // front always holds what's actually on screen right now. Callers
         // should fit_view and let a couple of real frames pass first so the
         // node has settled into view and finished cooking.
         const int index = params.value("index", -1);
         const std::string path = params.value("path", std::string());
         GraphNode* gn = FindNodeByIndex(index);
         if (gn == nullptr)
         {
            outError = "unknown node index";
            return false;
         }
         if (path.empty())
         {
            outError = "missing path";
            return false;
         }

         ed::EditorContext* prevEditor = ed::GetCurrentEditor();
         ed::SetCurrentEditor(gEditor);
         const ImVec2 canvasPos = ed::GetNodePosition(gn->NodeId());
         const ImVec2 canvasSize = ed::GetNodeSize(gn->NodeId());
         const ImVec2 screenMin = ed::CanvasToScreen(canvasPos);
         const ImVec2 screenMax =
            ed::CanvasToScreen(ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y));
         ed::SetCurrentEditor(prevEditor);

         GLFWwindow* mainWin = CurrentGlWindow();
         int fbW = 0, fbH = 0;
         glfwGetFramebufferSize(mainWin, &fbW, &fbH);
         // ImGui points -> framebuffer pixels. fb/window alone misses the point scale that
         // Windows/X11 apply on hi-DPI monitors (core/UiScale.h).
         const float scaleX = ImGui::GetIO().DisplayFramebufferScale.x;
         const float scaleY = ImGui::GetIO().DisplayFramebufferScale.y;

         const int pad = params.value("padding", 12);  // ui-audit-ok: rpc (RPC request default (the caller's padding), not this app's layout)
         const int x0 = std::max(0, (int)std::floor(screenMin.x * scaleX) - pad);
         const int y0 = std::max(0, (int)std::floor(screenMin.y * scaleY) - pad);
         const int x1 = std::min(fbW, (int)std::ceil(screenMax.x * scaleX) + pad);
         const int y1 = std::min(fbH, (int)std::ceil(screenMax.y * scaleY) + pad);
         const int cropW = x1 - x0;
         const int cropH = y1 - y0;
         if (cropW <= 0 || cropH <= 0)
         {
            outError = "node has no visible on-screen rect to capture";
            return false;
         }

         std::vector<unsigned char> full((size_t)fbW * fbH * 4);  // ui-audit-ok: bytes (RGBA bytes per pixel)
         glReadBuffer(GL_FRONT);
         glReadPixels(0, 0, fbW, fbH, GL_RGBA, GL_UNSIGNED_BYTE, full.data());

         // full[] is OpenGL's bottom-up row order; x0/y0/x1/y1 are top-down
         // screen-space. Flip per row while cropping instead of flipping the
         // whole framebuffer first.
         std::vector<unsigned char> crop((size_t)cropW * cropH * 4);  // ui-audit-ok: bytes (RGBA bytes per pixel)
         for (int row = 0; row < cropH; ++row)
         {
            const int srcY = fbH - 1 - (y0 + row);
            std::memcpy(&crop[(size_t)row * cropW * 4], &full[((size_t)srcY * fbW + x0) * 4],
                        (size_t)cropW * 4);
         }
         stbi_write_png(path.c_str(), cropW, cropH, 4, crop.data(), cropW * 4);
         outResult = { {"width", cropW}, {"height", cropH} };
         return true;
      }

      else if (method == "render_frame")
      {
         // The live counterpart of `--frame`: writes the Output's current image (what the last
         // cooked frame produced, at the Output's own size) through the same ExportImage and
         // reports the same per-frame numbers. It does not seek the transport or step time, so
         // a running patch is left exactly as it was; use --frame for a frame at a given time.
         const std::string path = params.value("path", std::string());
         if (path.empty())
         {
            outError = "missing path";
            return false;
         }
         std::vector<int> outs;
         for (GraphNode& gn : gNodes)
            if (gn.typeName == "Output")
               outs.push_back(gn.index);
         if (outs.empty())
         {
            outError = "the patch has no Output node";
            return false;
         }
         int outIndex = params.value("output", -1);
         if (outIndex < 0 && outs.size() > 1)
         {
            outError = "the patch has " + std::to_string(outs.size()) + " Output nodes; pass output = node index";
            return false;
         }
         if (outIndex < 0)
            outIndex = outs.front();
         GraphNode* og = FindNodeByIndex(outIndex);
         if (og == nullptr || og->typeName != "Output")
         {
            outError = "output is not an Output node index";
            return false;
         }
         OutputNode* out = static_cast<OutputNode*>(og->node.get());
         const int w = out->GetOutputWidth(), h = out->GetOutputHeight();
         if (w <= 0 || h <= 0)
         {
            outError = "the Output produced no image (is its input connected?)";
            return false;
         }
         std::error_code ec;
         const std::filesystem::path parent = std::filesystem::path(path).parent_path();
         if (!parent.empty())
            std::filesystem::create_directories(parent, ec);
         std::vector<unsigned char> pixels;
         ExportImage(out, path, 90, &pixels);
         if (!std::filesystem::exists(path, ec))
         {
            outError = "could not write " + path;
            return false;
         }
         const ColorStats::FrameSummary fs = ColorStats::SummarizeRgba8(pixels.data(), w, h);
         outResult = { { "file", path }, { "width", w }, { "height", h }, { "output", outIndex },
                       { "frame_stats", json::parse("{" + ColorStats::FrameSummaryJsonFields(fs) + "}") } };
         if (fs.blackPercent >= 100.0)
            outResult["warning"] = "W_BLACK_FRAME: the frame is entirely black";
         return true;
      }

      if (HandleTerminalRpc(method, params, outResult, outError))
         return outError.empty();

      outError = "unknown method '" + method + "'";
      const std::vector<std::string> near = api::Nearest(method);
      for (size_t i = 0; i < near.size(); i++)
         outError += (i ? ", " : "; near it: ") + near[i];
      return false;
   }

   // The table's commands get a node that is there: a bare number is checked too, so none of them can be handed a gap.
   int api::ResolveNode(const json& ref, std::string& error)
   {
      const int i = agentargs::Resolve(ref, error);
      if (i >= 0 && FindNodeByIndex(i) == nullptr)
      {
         error = "no node " + std::to_string(i) + " (list_nodes names them)";
         return -1;
      }
      return i;
   }

   // The one door every agent call goes through (window RPC, headless --edit, batches, the Terminal). A handler that
   // reads a field with the wrong JSON type (value<int>() on a string, params that is an array, a calls entry that is
   // a number) throws nlohmann::json::exception; uncaught, that aborts the whole app on one bad call from an agent.
   // Here it becomes the same error a refused call returns, so a batch rolls back instead of the app dying.
   bool HandleRpcCommand(const std::string& method, const nlohmann::json& params,
                         nlohmann::json& outResult, std::string& outError)
   {
      try
      {
         // Undo steps from here on are the agent's (UndoEntry::agent), whichever table the command lives in.
         struct AgentDepth
         {
            AgentDepth() { gAgentEditDepth++; }
            ~AgentDepth() { gAgentEditDepth--; }
         } agentDepth;
         bool ok = false;
         if (api::Dispatch(method, params, outResult, outError, ok))
            return ok;
         return HandleRpcCommandUnguarded(method, params, outResult, outError);
      }
      catch (const nlohmann::json::exception& e)
      {
         outError = method + ": a value has the wrong type (" + e.what() + ")";
         return false;
      }
      catch (const std::exception& e)
      {
         outError = method + ": " + e.what();
         return false;
      }
   }
}
