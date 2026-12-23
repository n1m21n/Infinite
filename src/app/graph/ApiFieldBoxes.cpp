// Field as boxes and wires, for agents: read a kernel as the Field Patcher shows it, change it box by box, and keep a
// kernel as a .field file. The source text stays the model; boxes are a view of it, exactly as in the panel.
#include "app/graph/ApiRegistry.h"

#include <algorithm>
#include <map>

#include "app/AppShared.h"
#include "core/field/FieldBoxGraph.h"
#include "core/field/FieldDevice.h"
#include "nodes/FieldElementNode.h"
#include "nodes/FieldGraphNode.h"
#include "nodes/FieldNotesNode.h"
#include "nodes/FieldPixelNode.h"
#include "nodes/FieldPrimitiveNode.h"
#include "nodes/FieldSampleNode.h"
#include "nodes/FieldSynthNode.h"
#include "nodes/FormulaNode.h"
#include "nodes/SpectralFieldNode.h"

namespace app::api
{
   namespace
   {
      const std::map<std::string, uint32_t>& Masks()
      {
         static const std::map<std::string, uint32_t> m = {
            { "notes", Field::HostNotes }, { "primitive", Field::HostPrimitive }, { "element", Field::HostElement },
            { "pixel", Field::HostPixel }, { "effect", Field::HostSample }, { "synth", Field::HostSynth }, { "any", Field::HostAll },
         };
         return m;
      }

      GraphNode* NodeOf(const json& p, std::string& error)
      {
         const int i = ResolveNode(p["node"], error);
         GraphNode* gn = i < 0 ? nullptr : FindNodeByIndex(i);
         if (gn == nullptr && error.empty())
            error = "no such node";
         return gn;
      }

      // A kernel to show as boxes: text given in the call, or the text of a node the Field Patcher can open.
      struct Source
      {
         GraphNode* gn = nullptr;
         std::string* text = nullptr;
         uint32_t mask = Field::HostAll;
         std::string code;
      };

      bool Take(const json& p, Source& s, std::string& error)
      {
         const auto kind = Masks().find(p.value("kind", std::string("any")));
         if (kind != Masks().end())
            s.mask = kind->second;
         s.code = p.value("code", std::string());
         if (!p.contains("node"))
            return true;   // an empty text is an empty page
         s.gn = NodeOf(p, error);
         if (s.gn == nullptr)
            return false;
         INode* n = s.gn->node.get();
         const auto use = [&](auto* node, uint32_t mask) { s.text = &node->code; s.mask = mask; };
         if (auto* a = dynamic_cast<FieldNotesNode*>(n)) use(a, Field::HostNotes);
         else if (auto* b = dynamic_cast<FieldPrimitiveNode*>(n)) use(b, Field::HostPrimitive);
         else if (auto* c = dynamic_cast<FieldElementNode*>(n)) use(c, Field::HostElement);
         else if (auto* d = dynamic_cast<FieldPixelNode*>(n)) use(d, Field::HostPixel);
         else if (auto* e = dynamic_cast<FieldSampleNode*>(n)) use(e, Field::HostSample);
         else
         {
            error = NodeTitle(*s.gn) + " cannot be shown as boxes; Field Notes, Primitive, Modifier, Pixel and Effect can";
            return false;
         }
         s.code = *s.text;
         return true;
      }

      // Runs the node's own compile. False with the compiler's message when the text does not work there.
      bool Apply(INode* n, std::string& error)
      {
         const auto run = [&](auto* node) { const bool ok = node->Apply(); if (!ok) error = node->LastError(); return ok; };
         if (auto* a = dynamic_cast<FieldNotesNode*>(n)) return run(a);
         if (auto* b = dynamic_cast<FieldPrimitiveNode*>(n)) return run(b);
         if (auto* c = dynamic_cast<FieldElementNode*>(n)) return run(c);
         if (auto* d = dynamic_cast<FieldPixelNode*>(n)) return run(d);
         if (auto* e = dynamic_cast<FieldSampleNode*>(n)) return run(e);
         return false;
      }

      bool Parse(const std::string& code, uint32_t mask, Field::BoxGraph& g, std::string& error)
      {
         Field::FieldError e;
         if (Field::ParseCodeToBoxGraph(code, mask, g, e))
            return true;
         error = "line " + std::to_string(std::max(1, e.span.line)) + ": " + e.message;
         return false;
      }

      json GraphJson(const Field::BoxGraph& g)
      {
         json boxes = json::array(), wires = json::array();
         for (const Field::BoxNode& b : g.boxes)
         {
            json j = { { "box", b.id }, { "kind", b.specId }, { "label", b.label }, { "x", b.x }, { "y", b.y } };
            const auto names = [](const std::vector<Field::BoxPin>& pins) { json a = json::array(); for (const auto& p : pins) a.push_back(p.name); return a; };
            j["in"] = names(b.inlets);
            j["out"] = names(b.outlets);
            if (!b.title.empty()) j["title"] = b.title;
            if (!b.varName.empty()) j["name"] = b.varName;
            if (b.specId == "number" || b.specId == "knob") j["value"] = b.numberValue;
            if (b.specId == "knob") j["range"] = { b.minVal, b.maxVal };
            if (!b.rawCode.empty()) j["code"] = b.rawCode;
            boxes.push_back(j);
         }
         for (const Field::BoxWire& w : g.wires)
            wires.push_back({ { "from", w.srcBoxId }, { "output", w.srcPinIdx }, { "to", w.dstBoxId }, { "input", w.dstPinIdx } });
         return { { "boxes", boxes }, { "wires", wires } };
      }

      bool Boxes(const json& p, json& out, std::string& error)
      {
         Source s;
         Field::BoxGraph g;
         if (!Take(p, s, error) || !Parse(s.code, s.mask, g, error))
            return false;
         Field::AutoLayoutBoxGraph(g);
         out = GraphJson(g);
         out["code"] = s.code;
         return true;
      }

      bool BoxKinds(const json& p, json& out, std::string&)
      {
         out["kinds"] = json::array();
         for (const Field::BoxSpec* b : Field::FindBoxSpecsByQuery(p.value("find", std::string()), Masks().at(p.value("kind", std::string("any")))))
         {
            const auto pins = [](const std::vector<Field::PinSpec>& v) { json a = json::array(); for (const auto& x : v) a.push_back(x.name); return a; };
            out["kinds"].push_back({ { "kind", b->id }, { "label", b->label }, { "field", b->fieldWord },
                                     { "family", Field::BoxFamilyName(b->family) }, { "in", pins(b->inlets) }, { "out", pins(b->outlets) } });
         }
         return true;
      }

      // One list of edits on a graph. A box is its number, its title or name, or "$2" for what edit 2 made.
      struct Editor
      {
         Field::BoxGraph& g;
         std::map<int, int> made;
         std::string error;

         int NextBox() const
         {
            int id = 0;
            for (const auto& b : g.boxes) id = std::max(id, b.id);
            return id + 1;
         }
         std::string Fresh(const std::string& stem) const
         {
            for (int i = 1;; i++)
            {
               const std::string n = stem + std::to_string(i);
               if (std::none_of(g.boxes.begin(), g.boxes.end(), [&](const auto& b) { return b.varName == n || b.wireName == n; }))
                  return n;
            }
         }
         Field::BoxNode* Box(const json& e, const char* key)
         {
            const json v = e.value(key, json());
            if (v.is_number_integer())
            {
               if (Field::BoxNode* b = g.FindBox(v.get<int>()))
                  return b;
            }
            else if (v.is_string())
            {
               const std::string s = v.get<std::string>();
               if (s.size() > 1 && s[0] == '$')
               {
                  for (const auto& [at, id] : made)
                     if (s == "$" + std::to_string(at))
                        return g.FindBox(id);
               }
               else
                  for (Field::BoxNode& b : g.boxes)
                     if (!s.empty() && (b.title == s || b.varName == s || b.wireName == s))
                        return &b;
            }
            error = std::string("'") + key + "' names no box: " + v.dump();
            return nullptr;
         }
         int Pin(const json& e, const char* key, const std::vector<Field::BoxPin>& pins)
         {
            const json v = e.value(key, json(0));
            if (v.is_number_integer() && v.get<int>() >= 0 && v.get<int>() < (int)pins.size())
               return v.get<int>();
            if (v.is_string())
               for (size_t i = 0; i < pins.size(); i++)
                  if (pins[i].name == v.get<std::string>())
                     return (int)i;
            error = std::string("no ") + key + " " + v.dump() + "; there are:";
            for (const auto& x : pins) error += " " + x.name;
            return -1;
         }
         void CutWires(int box)
         {
            g.wires.erase(std::remove_if(g.wires.begin(), g.wires.end(), [&](const auto& w) { return w.srcBoxId == box || w.dstBoxId == box; }), g.wires.end());
         }
         bool Set(Field::BoxNode& b, const json& e)
         {
            if (e.contains("value"))
            {
               if (!e["value"].is_number())
                  return error = "'value' is a number", false;
               b.numberValue = e["value"].get<double>();
               b.literalText = e["value"].dump();
            }
            if (e.contains("range"))
            {
               const json& r = e["range"];
               if (!r.is_array() || r.size() != 2 || !r[0].is_number() || !r[1].is_number())
                  return error = "'range' is [low, high]", false;
               b.minVal = r[0].get<double>();
               b.maxVal = r[1].get<double>();
            }
            const auto text = [&](const char* key, std::string& to)
            {
               if (!e.contains(key)) return true;
               if (!e[key].is_string()) return error = std::string("'") + key + "' is text", false;
               to = e[key].get<std::string>();
               return true;
            };
            return text("name", b.varName) && text("code", b.rawCode) && text("title", b.title) && text("part", b.swizzleField);
         }
         bool One(const json& e, int at)
         {
            const std::string what = e.is_object() && e.value("do", json()).is_string() ? e["do"].get<std::string>() : std::string();
            if (what == "add")
            {
               const json kind = e.value("kind", json());
               const Field::BoxSpec* spec = kind.is_string() ? Field::FindBoxSpec(kind.get<std::string>()) : nullptr;
               if (spec == nullptr)
                  return error = "no box kind " + kind.dump() + "; field.box_kinds lists them", false;
               Field::BoxNode b;
               b.id = NextBox();
               b.specId = spec->id;
               b.label = spec->label;
               for (const auto& x : spec->inlets) b.inlets.push_back({ x.name, x.kind, x.defaultValue });
               for (const auto& x : spec->outlets) b.outlets.push_back({ x.name, x.kind, x.defaultValue });
               // The same starting values the panel gives a new box.
               if (b.specId == "number") b.numberValue = 1.0, b.literalText = "1";
               else if (b.specId == "knob") b.varName = Fresh("k"), b.varType = "float", b.numberValue = 0.5, b.minVal = 0.0, b.maxVal = 1.0;
               else if (b.specId == "previous") b.varName = Fresh("s"), b.varType = "float";
               else if (b.specId == "swizzle") b.swizzleField = "x";
               else if (b.specId == "reduce") b.swizzleField = "max";
               else if (b.specId == "neighbour") b.varName = "P";
               else if (b.specId == "code") b.rawCode = "# Field";
               if (!Set(b, e))
                  return false;
               made[at] = b.id;
               g.boxes.push_back(b);
               return true;
            }
            if (what == "wire")
            {
               Field::BoxNode *a = Box(e, "from"), *b = a != nullptr ? Box(e, "to") : nullptr;
               if (b == nullptr)
                  return false;
               const int o = Pin(e, "output", a->outlets), i = o < 0 ? -1 : Pin(e, "input", b->inlets);
               if (i < 0)
                  return false;
               // What a box reads must not come from itself, or the text could never be written.
               std::vector<int> open = { a->id }, seen;
               while (!open.empty())
               {
                  const int id = open.back();
                  open.pop_back();
                  if (id == b->id)
                     return error = "that wire would make a loop; use a \"previous\" box to read last time's value", false;
                  if (std::find(seen.begin(), seen.end(), id) != seen.end())
                     continue;
                  seen.push_back(id);
                  for (const auto& w : g.wires)
                     if (w.dstBoxId == id)
                        open.push_back(w.srcBoxId);
               }
               int id = 0;
               for (const auto& w : g.wires) id = std::max(id, w.id);
               g.wires.erase(std::remove_if(g.wires.begin(), g.wires.end(), [&](const auto& w) { return w.dstBoxId == b->id && w.dstPinIdx == i; }), g.wires.end());
               g.wires.push_back({ id + 1, a->id, o, b->id, i, a->outlets[(size_t)o].kind });
               return true;
            }
            if (what != "unwire" && what != "remove" && what != "disconnect" && what != "copy" && what != "set")
               return error = "'do' is add, wire, unwire, set, copy, disconnect or remove", false;
            Field::BoxNode* b = Box(e, what == "unwire" ? "to" : "box");
            if (b == nullptr)
               return false;
            const int id = b->id;
            if (what == "set")
               return Set(*b, e);
            if (what == "unwire")
            {
               const int i = Pin(e, "input", b->inlets);
               if (i < 0)
                  return false;
               g.wires.erase(std::remove_if(g.wires.begin(), g.wires.end(), [&](const auto& w) { return w.dstBoxId == id && w.dstPinIdx == i; }), g.wires.end());
               return true;
            }
            if (what == "copy")
            {
               Field::BoxNode c = *b;
               c.id = NextBox();
               c.key.clear();
               c.wireName.clear();
               c.stmtOrder = -1;
               c.hasExplicitPos = false;
               if (c.specId == "knob") c.varName = Fresh("k");
               else if (c.specId == "previous") c.varName = Fresh("s");
               if (!Set(c, e))
                  return false;
               made[at] = c.id;
               g.boxes.push_back(c);
               return true;
            }
            CutWires(id);
            if (what == "remove")
            {
               g.boxes.erase(std::remove_if(g.boxes.begin(), g.boxes.end(), [&](const auto& x) { return x.id == id; }), g.boxes.end());
               for (Field::BoxGroup& x : g.groups)
                  x.boxIds.erase(std::remove(x.boxIds.begin(), x.boxIds.end(), id), x.boxIds.end());
            }
            return true;
         }
      };

      bool BoxEdit(const json& p, json& out, std::string& error)
      {
         Source s;
         Field::BoxGraph g, again;
         if (!Take(p, s, error) || !Parse(s.code, s.mask, g, error))
            return false;
         Editor ed{ g, {}, {} };
         int at = 0;
         for (const json& e : p["edits"])
         {
            if (!ed.One(e, at))
            {
               error = "edit " + std::to_string(at) + ": " + ed.error;
               return false;
            }
            at++;
         }
         std::string code = Field::PrintBoxGraphToCode(g, true);
         if (!Parse(code, s.mask, again, error))
         {
            error = "the boxes do not make a kernel: " + error;
            return false;
         }
         if (s.text != nullptr)
         {
            const std::string before = *s.text;
            *s.text = code;
            if (!Apply(s.gn->node.get(), error))
            {
               std::string ignored;
               *s.text = before;
               Apply(s.gn->node.get(), ignored);
               error = "the node keeps its old kernel; the new one does not compile: " + error;
               return false;
            }
         }
         Field::AutoLayoutBoxGraph(again);
         out = GraphJson(again);   // numbers are given afresh from the text, so read them here before the next edit
         out["code"] = code;
         return true;
      }

      template <class F> bool WithDevice(INode* n, F&& f)
      {
         if (auto* a = dynamic_cast<FieldNotesNode*>(n)) return f(a), true;
         if (auto* b = dynamic_cast<FieldPrimitiveNode*>(n)) return f(b), true;
         if (auto* c = dynamic_cast<FieldElementNode*>(n)) return f(c), true;
         if (auto* d = dynamic_cast<FieldPixelNode*>(n)) return f(d), true;
         if (auto* e = dynamic_cast<FieldSampleNode*>(n)) return f(e), true;
         if (auto* g = dynamic_cast<FieldSynthNode*>(n)) return f(g), true;
         if (auto* h = dynamic_cast<FieldGraphNode*>(n)) return f(h), true;
         if (auto* i = dynamic_cast<SpectralFieldNode*>(n)) return f(i), true;
         if (auto* j = dynamic_cast<FormulaNode*>(n)) return f(j), true;
         return false;
      }

      bool Save(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeOf(p, error);
         if (gn == nullptr)
            return false;
         Field::DeviceFile d;
         if (!WithDevice(gn->node.get(), [&](auto* n) { d = n->ToDeviceFile(); }))
         {
            error = NodeTitle(*gn) + " holds no Field kernel";
            return false;
         }
         d.name = p.value("name", d.name);
         d.author = p.value("author", d.author);
         d.description = p.value("about", d.description);
         const std::string path = p["path"].get<std::string>();
         if (!Field::SaveToFieldFile(path, d))
         {
            error = "could not write " + path;
            return false;
         }
         out = { { "path", path }, { "domain", d.domain }, { "controls", d.params } };
         return true;
      }

      bool LoadFile(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeOf(p, error);
         Field::DeviceFile d;
         if (gn == nullptr || !Field::LoadFromFieldFile(p["path"].get<std::string>(), d, error))
            return false;
         std::string takes;
         if (!WithDevice(gn->node.get(), [&](auto* n) { takes = n->ToDeviceFile().domain; if (takes == d.domain) n->LoadDeviceFile(d); }))
         {
            error = NodeTitle(*gn) + " holds no Field kernel";
            return false;
         }
         if (takes != d.domain)
         {
            error = "that file is a kernel for '" + d.domain + "'; " + NodeTitle(*gn) + " takes '" + takes + "'";
            return false;
         }
         out = { { "name", d.name }, { "domain", d.domain }, { "controls", d.params } };
         return true;
      }
   }

   void DeclareFieldBoxes()
   {
      const auto add = [](const char* name, const char* about, const char* args, const char* returns, const char* example, bool edits, Run run)
      { Declare({ name, "field", about, args, returns, example, edits, Cost::Instant, std::move(run), {} }); };
      const char* const kKind = "kind:any|notes|primitive|element|pixel|effect=any ";
      static const std::string what = std::string("code:text {a kernel} node:node {or a node that holds one} ") + kKind;
      static const std::string kinds = std::string("find:text ") + kKind;
      static const std::string edit = what + "edits:list! {each {do: add|wire|unwire|set|copy|disconnect|remove}: add has kind; wire has from, "
                                             "output, to, input; set has box and value, range, name, title or code. \"$0\" is the box edit 0 made}";

      add("field.boxes", "A kernel as the Field Patcher's boxes and wires", what.c_str(), "boxes, wires, code",
          R"j({"code":"param float speed = 0.5 [0, 2]\npublish = sin(t * speed)"})j", false, Boxes);
      add("field.box_kinds", "The boxes there are, with their inputs and outputs", kinds.c_str(), "kinds", R"j({"find":"sine"})j", false, BoxKinds);
      add("field.box_edit", "Build or change a kernel box by box; writes the node's kernel, or answers with the text when no node is given",
          edit.c_str(), "boxes, wires, code",
          R"j({"code":"publish = sin(t)","edits":[{"do":"add","kind":"knob","name":"speed","value":0.5,"range":[0,2]}]})j", true, BoxEdit);
      add("field.save", "Keep a node's kernel and its settings as a .field file, to use in other patches",
          "node:node! path:text! name:text author:text about:text", "path, domain, controls", R"j({"node":"waves","path":"/tmp/waves.field","name":"Waves"})j", false, Save);
      add("field.load", "Put a .field file's kernel and settings into a node of the same kind", "node:node! path:text!", "name, domain, controls",
          R"j({"node":"waves","path":"/tmp/waves.field"})j", true, LoadFile);
   }
}
