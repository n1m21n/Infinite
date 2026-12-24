#include "app/graph/ApiRegistry.h"
#include "app/graph/ApiProof.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include "app/AppShared.h"

namespace app::api
{
   namespace
   {
      std::vector<Command>& Table()
      {
         static std::vector<Command> t;
         return t;
      }

      std::string Lower(std::string s)
      {
         for (char& c : s)
            c = (char)std::tolower((unsigned char)c);
         return s;
      }

      std::vector<std::string> Words(const std::string& s)
      {
         std::vector<std::string> out;
         std::string w;
         for (char c : s + " ")
            if (std::isalnum((unsigned char)c))
               w.push_back((char)std::tolower((unsigned char)c));
            else if (!w.empty())
            {
               out.push_back(w);
               w.clear();
            }
         return out;
      }

      std::vector<std::string> Choices(const std::string& type)
      {
         std::vector<std::string> out;
         if (type.find('|') == std::string::npos)
            return out;
         size_t a = 0;
         while (a <= type.size())
         {
            const size_t b = std::min(type.find('|', a), type.size());
            out.push_back(type.substr(a, b - a));
            a = b + 1;
         }
         return out;
      }

      int Distance(const std::string& a, const std::string& b)
      {
         std::vector<int> row(b.size() + 1);
         for (size_t j = 0; j <= b.size(); j++)
            row[j] = (int)j;
         for (size_t i = 1; i <= a.size(); i++)
         {
            int diag = row[0];
            row[0] = (int)i;
            for (size_t j = 1; j <= b.size(); j++)
            {
               const int up = row[j];
               row[j] = std::min({ up + 1, row[j - 1] + 1, diag + (a[i - 1] == b[j - 1] ? 0 : 1) });
               diag = up;
            }
         }
         return row[b.size()];
      }

      // "code:text! {the kernel} n:int[1,64]=8 {how many}": name, type, ! = required, [lo,hi], = what absent means.
      std::vector<Arg> ParseArgs(const std::string& s)
      {
         std::vector<Arg> out;
         size_t i = 0;
         while (i < s.size())
         {
            if (s[i] == ' ')
            {
               i++;
               continue;
            }
            if (s[i] == '{')
            {
               const size_t e = std::min(s.find('}', i), s.size());
               if (!out.empty())
                  out.back().about = s.substr(i + 1, e - i - 1);
               i = e + 1;
               continue;
            }
            size_t e = i;
            int depth = 0;
            while (e < s.size() && (depth > 0 || s[e] != ' '))
            {
               depth += s[e] == '[' ? 1 : s[e] == ']' ? -1 : 0;
               e++;
            }
            std::string t = s.substr(i, e - i);
            i = e;
            Arg a;
            const size_t colon = t.find(':');
            a.name = t.substr(0, colon);
            t = colon == std::string::npos ? "any" : t.substr(colon + 1);
            if (const size_t eq = t.find('='); eq != std::string::npos)
            {
               a.fallback = t.substr(eq + 1);
               t.resize(eq);
            }
            if (const size_t b = t.find('['); b != std::string::npos)
            {
               a.ranged = sscanf(t.c_str() + b, "[%lf,%lf]", &a.lo, &a.hi) == 2;
               t.erase(b, t.find(']', b) - b + 1);
            }
            if (!t.empty() && t.back() == '!')
            {
               a.required = true;
               t.pop_back();
            }
            a.type = t;
            out.push_back(a);
         }
         return out;
      }

      bool Fits(const Arg& a, const json& v, std::string& why)
      {
         const std::string& t = a.type;
         if (t == "number" || t == "int")
         {
            if (!v.is_number() || (t == "int" && v.get<double>() != std::floor(v.get<double>())))
            {
               why = t == "int" ? "a whole number" : "a number";
               return false;
            }
            const double x = v.get<double>();
            if (a.ranged && (x < a.lo || x > a.hi))
            {
               char b[96];
               snprintf(b, sizeof b, "between %g and %g", a.lo, a.hi);
               why = b;
               return false;
            }
            return true;
         }
         if (t == "text" && !v.is_string()) return why = "text", false;
         if (t == "bool" && !v.is_boolean()) return why = "true or false", false;
         if (t == "list" && !v.is_array()) return why = "a list", false;
         if (t == "object" && !v.is_object()) return why = "an object", false;
         if (t == "node" && !v.is_string() && !v.is_number()) return why = "a node (index, id, title or \"selected\")", false;
         if (const auto c = Choices(t); !c.empty())
            if (!v.is_string() || std::find(c.begin(), c.end(), v.get<std::string>()) == c.end())
            {
               why = "one of ";
               for (size_t i = 0; i < c.size(); i++)
                  why += (i ? ", " : "") + c[i];
               return false;
            }
         return true;
      }

      bool CheckArgs(const Command& c, const json& p, std::string& error)
      {
         for (const auto& [key, value] : p.items())
         {
            (void)value;
            const std::string& argName = key;
            if (std::any_of(c.parsed.begin(), c.parsed.end(), [&](const Arg& a) { return a.name == argName; }))
               continue;
            error = c.name + " has no '" + key + "'; it takes ";
            for (size_t i = 0; i < c.parsed.size(); i++)
               error += (i ? ", " : "") + c.parsed[i].name;
            if (c.parsed.empty())
               error += "nothing";
            return false;
         }
         for (const Arg& a : c.parsed)
         {
            const bool given = p.contains(a.name) && !p[a.name].is_null();
            std::string why;
            if (!given && a.required)
               error = c.name + " needs '" + a.name + "'" + (a.about.empty() ? "" : ": " + a.about) + ". Example: " + c.example;
            else if (given && !Fits(a, p[a.name], why))
               error = c.name + ": '" + a.name + "' must be " + why + ", not " + p[a.name].dump().substr(0, 60);
            if (!error.empty())
               return false;
         }
         return true;
      }
   }

   void Declare(Command c, const char* where)
   {
      c.where = where;
      c.parsed = ParseArgs(c.args);
      Table().push_back(std::move(c));
   }

   const std::vector<Command>& Commands()
   {
      static const bool once = []
      {
         DeclareCore();
         DeclareField();
         DeclareScene();
         DeclareScene3D();
         DeclareView2D();
         DeclareFieldBoxes();
         DeclareStudio();
         DeclareWhy();
         DeclareMeasure();
         DeclareProof();
         DeclareTree();
         DeclareScript();
         DeclareNodes();
         DeclareArrange();
         DeclareWindow();
         DeclareLearn();
         return true;
      }();
      (void)once;
      return Table();
   }

   const std::vector<Renamed>& OldNames()
   {
      static const std::vector<Renamed> names;   // { "old.name", "new.name", "1.1" }
      return names;
   }

   const Command* Find(const std::string& name)
   {
      static const std::map<std::string, size_t> index = []
      {
         std::map<std::string, size_t> m;
         const auto& all = Commands();
         for (size_t i = 0; i < all.size(); i++)
            m.emplace(all[i].name, i);
         for (const Renamed& r : OldNames())
            if (const auto now = m.find(r.to); now != m.end())
               m.emplace(r.from, now->second);
         return m;
      }();
      const auto it = index.find(name);
      return it == index.end() ? nullptr : &Commands()[it->second];
   }

   std::vector<std::string> Nearest(const std::string& name, size_t count)
   {
      const std::string want = Lower(name);
      std::vector<std::pair<int, std::string>> scored;
      for (const Command& c : Commands())
      {
         const std::string have = Lower(c.name);
         const std::string tail = have.substr(have.find('.') == std::string::npos ? 0 : have.find('.') + 1);
         int d = std::min(Distance(want, have), Distance(want, tail) + 1);
         if (have.find(want) != std::string::npos || want.find(tail) != std::string::npos)
            d = std::min(d, 2);
         if (d <= std::max(2, (int)want.size() / 3))
            scored.push_back({ d, c.name });
      }
      std::sort(scored.begin(), scored.end());
      std::vector<std::string> out;
      for (size_t i = 0; i < scored.size() && i < count; i++)
         out.push_back(scored[i].second);
      return out;
   }

   json ToJson(const Command& c, bool full)
   {
      json j = { { "name", c.name }, { "area", c.area }, { "about", c.about } };
      if (!full)
         return j;
      json args = json::array();
      for (const Arg& a : c.parsed)
      {
         json o = { { "name", a.name }, { "type", a.type }, { "required", a.required } };
         if (const auto ch = Choices(a.type); !ch.empty())
         {
            o["type"] = "choice";
            o["choices"] = ch;
         }
         if (!a.fallback.empty()) o["default"] = a.fallback;
         if (a.ranged) o["range"] = { a.lo, a.hi };
         if (!a.about.empty()) o["about"] = a.about;
         args.push_back(o);
      }
      j["args"] = args;
      j["returns"] = c.returns;
      if (!c.example.empty())
         j["example"] = { { "method", c.name }, { "params", json::parse(c.example, nullptr, false) } };
      j["edits"] = c.edits;
      j["cost"] = c.cost == Cost::Instant ? "instant" : c.cost == Cost::Cook ? "cooks the patch" : "renders";
      return j;
   }

   bool Dispatch(const std::string& name, const json& raw, json& result, std::string& error, bool& ok)
   {
      const Command* c = Find(name);
      if (c == nullptr || !c->run)
         return false;
      const json params = raw.is_object() ? raw : json::object();
      ok = CheckArgs(*c, params, error);
      if (!ok)
         return true;
      if (c->edits && !c->ownUndo)
      {
         PushUndoCheckpoint();   // does nothing inside a batch, which is one step of its own
         gPatchDirty = true;
      }
      ok = c->run(params, result, error);
      if (ok && c->edits)
         gPatchDirty = true;
      if (!ok && error.empty())
         error = c->name + " failed";
      if (ok && name != c->name && result.is_object())
         result["renamed"] = name + " is now " + c->name;
      return true;
   }

   // ---- looking commands up -------------------------------------------------------------------------------------
   static bool Index(const json& p, json& out, std::string& error)
   {
      const std::string area = p.value("area", std::string());
      if (p.value("full", false))
      {
         out["contract"] = kContract;
         for (const Renamed& r : OldNames())
            out["renamed"][r.from] = { { "to", r.to }, { "since", r.since } };
         out["commands"] = json::array();
         for (const Command& c : Commands())
            if (area.empty() || c.area == area)
               out["commands"].push_back(ToJson(c, true));
         return true;
      }
      std::map<std::string, json> areas;
      for (const Command& c : Commands())
      {
         json& a = areas[c.area];
         if (area.empty())
            a.push_back(c.name);
         else
            a.push_back({ { "name", c.name }, { "about", c.about } });
      }
      if (!area.empty())
      {
         if (!areas.count(area))
         {
            error = "no area '" + area + "'; there are:";
            for (const auto& [k, v] : areas)
               error += " " + k;
            return false;
         }
         out = { { "area", area }, { "commands", areas[area] } };
         return true;
      }
      out["areas"] = json::array();
      for (const auto& [k, v] : areas)
         out["areas"].push_back({ { "name", k }, { "commands", v } });
      out["next"] = "api.help {\"name\":\"...\"} for one command, api.search {\"text\":\"...\"} in plain words";
      return true;
   }

   static bool Help(const json& p, json& out, std::string& error)
   {
      const std::string name = p["name"].get<std::string>();
      if (const Command* c = Find(name))
      {
         out = ToJson(*c, true);
         if (const auto notes = Notes(c->name); !notes.empty())
            out["notes"] = notes;
         return true;
      }
      error = "no command '" + name + "'";
      const auto near = Nearest(name);
      for (size_t i = 0; i < near.size(); i++)
         error += (i ? ", " : "; near it: ") + near[i];
      return false;
   }

   static bool Search(const json& p, json& out, std::string&)
   {
      // Words people use for things the table names differently.
      static const std::map<std::string, std::string> kSame = {
         { "keyframe", "keys" }, { "animate", "keys" }, { "shader", "field" }, { "kernel", "field" }, { "glsl", "field" },
         { "colour", "color" }, { "delete", "remove" }, { "wire", "connect" }, { "cable", "connect" }, { "knob", "set" },
         { "slider", "set" }, { "picture", "render" }, { "image", "render" }, { "screenshot", "render" }, { "black", "why" },
         { "broken", "why" }, { "silent", "why" }, { "polygon", "mesh" }, { "vertex", "mesh" }, { "volume", "audio" },
         { "loud", "audio" }, { "pitch", "audio" }, { "midi", "notes" }, { "automation", "curve" }, { "lfo", "mod" },
      };
      std::vector<std::string> want = Words(p["text"].get<std::string>());
      const size_t asked = want.size();
      for (size_t i = 0; i < asked; i++)
         if (const auto it = kSame.find(want[i]); it != kSame.end())
            want.push_back(it->second);
      std::vector<std::pair<int, const Command*>> hits;
      for (const Command& c : Commands())
      {
         const auto name = Words(c.name + " " + c.area), about = Words(c.about + " " + c.returns + " " + c.args);
         int score = 0;
         for (const std::string& w : want)
         {
            if (w.size() < 3)
               continue;
            const std::string stem = w.substr(0, std::max<size_t>(3, w.size() - (w.size() > 4 ? 1 : 0)));
            const auto starts = [&](const std::string& x) { return x.rfind(stem, 0) == 0; };
            if (std::any_of(name.begin(), name.end(), starts)) score += 4;
            if (std::any_of(about.begin(), about.end(), starts)) score += 2;
         }
         if (score > 0)
            hits.push_back({ score, &c });
      }
      std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
      out["commands"] = json::array();
      const size_t n = (size_t)p.value("count", 8);
      for (size_t i = 0; i < hits.size() && i < n; i++)
      {
         json j = ToJson(*hits[i].second, false);
         j["args"] = hits[i].second->args;
         out["commands"].push_back(j);
      }
      return true;
   }

   static void Old(const char* area, const char* name, const char* about, const char* args = "", bool edits = false,
                   const char* returns = "", Cost cost = Cost::Instant)
   {
      Command c;
      c.name = name;
      c.area = area;
      c.about = about;
      c.args = args;
      c.returns = returns;
      c.edits = edits;
      c.cost = cost;
      Declare(std::move(c));
   }

   void DeclareCore()
   {
      Declare({ "api", "help", "Every area and the commands in it", "area:text {only this area} full:bool=false {everything about each command}",
                "areas: name and commands", "{}", false, Cost::Instant, Index, {} });
      Declare({ "api.help", "help", "Everything about one command: arguments, ranges, result, a working example", "name:text!",
                "args, returns, example, edits, cost", R"({"name":"field.probe"})", false, Cost::Instant, Help, {} });
      Declare({ "api.search", "help", "Find a command from plain words", "text:text! count:int[1,50]=8", "commands, best first",
                R"({"text":"why is my picture black"})", false, Cost::Instant, Search, {} });

      // Older handlers. Declared from their own code; their checks stay where they are.
      Old("nodes", "add", "Add a node, with its settings, and name it", "type:text! id:text {name for later calls} params:object x:number y:number", true, "index");
      Old("nodes", "remove", "Delete a node", "node:node!", true);
      Old("nodes", "set", "Set one control of a node", "node:node! key:text! value:any!", true);
      Old("nodes", "reset_param", "Put a control back to its default", "node:node! key:text!", true);
      Old("nodes", "bypass", "Switch a node off or on", "node:node! on:bool=true", true);
      Old("nodes", "connect", "Wire an output to an input", "src:node! dst:node! output:int=0 slot:int=0", true);
      Old("nodes", "disconnect", "Pull the wire out of an input", "dst:node! slot:int=0", true);
      Old("nodes", "auto_wire_inputs", "Wire a node's free inputs from its neighbours", "node:node!", true);
      Old("nodes", "set_node_position", "Move a node on the canvas", "node:node! x:number! y:number!", true);
      Old("nodes", "get_node_position", "Where a node sits on the canvas", "node:node!", false, "x, y");
      Old("nodes", "describe", "What a node type takes, gives and controls", "type:text!", false, "inputs, outputs, params");
      Old("nodes", "list_node_types", "Every node type by category");
      Old("nodes", "list_nodes", "Every node in the open patch");
      Old("nodes", "get_params", "Read a node's controls", "node:node! full:bool=false {label, range, options too}");
      Old("nodes", "param_ui_state", "How a control is drawn: dimmed, hidden, driven", "node:node! key:text");
      Old("patch", "batch", "Run many commands as one undo step; all or none", "calls:list! label:text", true, "results");
      Old("patch", "propose", "Try commands and report errors without keeping them", "calls:list! label:text", false, "ok, errors");
      Old("patch", "check", "Errors and warnings in the open patch");
      Old("patch", "explain", "The patch in words and as a graph", "all:bool=false", false, "text, graph");
      Old("patch", "get_graph", "Nodes and wires of the open patch");
      Old("patch", "patch_text", "The open patch as .inf text");
      Old("patch", "validate_patch_text", "Check .inf text without opening it", "text:text! strict:bool=false");
      Old("patch", "load_patch_text", "Open .inf text", "text:text!", true);
      Old("patch", "undo", "Undo the last step", "any:bool=false");
      Old("patch", "redo", "Redo the last undone step");
      Old("patch", "edit", "Copy, paste, duplicate, group, align", "action:text! nodes:list", true);
      Old("patch", "select", "Select nodes", "nodes:list");
      Old("patch", "selection", "Which nodes are selected");
      Old("files", "new_patch", "Start an empty patch");
      Old("files", "load_patch", "Open a patch file", "path:text!");
      Old("files", "save_patch", "Save the patch to a file", "path:text!");
      Old("files", "recent", "Recently opened patches");
      Old("files", "import", "Bring pictures, sounds, models or MIDI in as nodes", "paths:list!", true);
      Old("files", "reveal", "Show a file in the Finder", "path:text!");
      Old("files", "library", "Sample and media folders", "action:text! args:list fields:object");
      Old("render", "look", "See the picture, or one node's picture", "node:node layer:text view:text full:bool=false", false, "nodes, controls, picture path", Cost::Render);
      Old("render", "render_frame", "Render the output to a file", "path:text! output:int=0", false, "path", Cost::Render);
      Old("render", "screenshot_node", "Picture of one node on the canvas", "node:node! path:text! padding:number", false, "path", Cost::Render);
      Old("render", "output_hash", "Fingerprint of a node's picture, to tell if a change did anything", "node:node! output:int=0", false, "hash", Cost::Cook);
      Old("scene", "place", "Put an object somewhere: on, beside or at a position", "node:node! at:any rotate:any scale:any", true);
      Old("scene", "camera", "Aim the camera of a Render 3D", "render:node", true);
      Old("scene", "light", "Set the light of a Render 3D", "render:node", true);
      Old("mesh", "geometry_stats", "Size of a node's mesh, cloud and curve, and bad data in it", "node:node!", false, "vertices, triangles, bad data", Cost::Cook);
      Old("modulation", "mod", "Drive a control with a modulator", "src:node! dst:node! key:text! lo:number hi:number", true);
      Old("modulation", "unmod", "Take the modulator off a control", "dst:node! key:text!", true);
      Old("modulation", "expr", "Drive a control with an expression", "node:node! key:text! text:text!", true);
      Old("modulation", "mod_curve", "Bend how a modulator or a typed expression maps to its control", "node:node! key:text! curve:number[-1,1]=0", true);
      Old("audio", "audio_hash", "Render the sound for a moment: hash, peak and level", "seconds:number[0.05,4]=0.5 notes:list", false, "hash, peak, rms", Cost::Render);
      Old("timeline", "transport", "Play, stop, rewind, seek, tempo, loop, time signature, key and scale", "action:text! seconds:number bpm:number enabled:bool start:number end:number numerator:int[1,99] denominator:int[1,16] key:any scale:any", false);
      Old("timeline", "timeline", "Tracks, clips, markers, groups, loop and render range", "noun:text! action:text! args:list fields:object", true);
      Old("timeline", "session", "Clip launcher", "action:text! args:list fields:object", true);
      Old("timeline", "notes", "Read and write notes in a clip", "action:text! args:list fields:object", true);
      Old("timeline", "launch_quantize", "When launched clips start", "action:text! args:list");
      Old("instruments", "studio", "Sample studio: generate, slice, edit, zoom, record, export. set|generate|status|export|node|slices|tool|zoom|select|split|slice|join|clear|normalise|copy|paste|delete|duplicate|play|samplers|save|record|settings", "action:text! args:list fields:object", true);
      Old("performance", "perf", "Performance panel controls", "action:text! args:list fields:object", true);
      Old("view2d", "view2d", "Every 2D View layer, paint and selection command", "action:text! args:list fields:object", true);
      Old("nodes", "node", "A node's menu: rename, params or viewport on|off, window, panel, timeline or session, drum, mixer, pianoroll, preset", "node:node! action:text! args:list", true);
      Old("patch", "spawn", "A starter patch: a playable synth, an effect chain or a 3D scene", "what:synth|effect|3d!", true, "index");
      Old("window", "view", "Show or hide every node's controls, the metronome, clear the viewport cards", "action:params|metronome|clearcards! show:bool on:bool accent:bool volume:number");
      Old("window", "show", "Show set: step, go to, add, lock and panic", "action:text! index:int path:text on:bool");
      Old("window", "quit", "Close the app; unsaved work still asks");
      Old("window", "panel", "Open, close or dock a panel", "name:text! open:bool dock:text");
      Old("window", "fit_view", "Fit the canvas to the window");
      Old("window", "fit_view_node", "Fit the canvas to one node", "node:node! zoom:number");
      Old("window", "focus", "Show a node's control to the user", "node:node! key:text");
      Old("window", "status", "What is open and running");
      Old("window", "settings", "Read or change app settings", "key:text value:any");
      Old("window", "shortcuts", "Keyboard shortcuts");
      Old("field", "code_errors", "Compile errors of every code node in the patch");
   }
}
