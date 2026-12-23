// What an agent reads before it works: what this machine can do, tested recipes, and where a command or node lives.
#include "app/graph/ApiRegistry.h"

#include <cstdlib>
#include <thread>
#if defined(__GNUG__)
#include <cxxabi.h>
#endif

#include "app/AppShared.h"
#include "core/GLUtil.h"
#include "core/NodeFactory.h"

#ifndef INFINITE_VERSION_STRING
#define INFINITE_VERSION_STRING "0.0.0"
#endif

namespace app::api
{
   namespace
   {
      struct Recipe
      {
         const char* name;
         const char* about;
         const char* calls; // a batch that works on an empty patch; tools/api/jobs.py runs every one
      };

      const std::vector<Recipe>& Recipes()
      {
         static const std::vector<Recipe> r = {
            { "lit-object", "A 3D object, lit, on screen", R"j([
{"method":"add","params":{"type":"Sphere","id":"ball"}},
{"method":"add","params":{"type":"Light","id":"sun","params":{"intensity":2}}},
{"method":"add","params":{"type":"Render 3D","id":"scene"}},
{"method":"add","params":{"type":"Output","id":"screen"}},
{"method":"connect","params":{"src":"ball","dst":"scene","slot":0}},
{"method":"connect","params":{"src":"sun","dst":"scene","slot":5}},
{"method":"connect","params":{"src":"scene","dst":"screen"}},
{"method":"why","params":{"node":"screen"}}])j" },
            { "shape-by-rule", "Change part of a mesh by a rule instead of by picking faces", R"j([
{"method":"add","params":{"type":"Cube","id":"box"}},
{"method":"mesh.select","params":{"node":"box","rule":"normal.y > 0.9"}},
{"method":"mesh.read","params":{"node":"box","what":"summary"}}])j" },
            { "field-picture", "Write a kernel, check it before it is in the patch, then read its pixels as numbers", R"j([
{"method":"field.check","params":{"kind":"pixel","code":"param float zoom = 6 [1, 20]\nvec3(0.5 + 0.5 * sin(uv.x * zoom))"}},
{"method":"add","params":{"type":"Field Pixel","id":"waves","params":{"code":"param float zoom = 6 [1, 20]\nvec3(0.5 + 0.5 * sin(uv.x * zoom))"}}},
{"method":"measure.picture","params":{"node":"waves","grid":4}}])j" },
            { "field-signal", "Try a kernel's values with no patch at all", R"j([
{"method":"field.probe","params":{"kind":"signal","code":"0.5 + 0.5 * sin(time)","at":[0,1,2]}}])j" },
            { "tone-checked", "A sound, and proof of its pitch and level without playing it", R"j([
{"method":"add","params":{"type":"Oscillator","id":"tone","params":{"frequency":220,"volume":0.5}}},
{"method":"add","params":{"type":"Audio Out","id":"speakers"}},
{"method":"connect","params":{"src":"tone","dst":"speakers"}},
{"method":"measure.audio","params":{"node":"tone","seconds":1}}])j" },
            { "keyframes", "Move a control over time and read it back at any moment", R"j([
{"method":"add","params":{"type":"Cube","id":"box"}},
{"method":"add","params":{"type":"Transform","id":"move"}},
{"method":"connect","params":{"src":"box","dst":"move"}},
{"method":"keys.set","params":{"node":"move","key":"offsetX","at":0,"value":0}},
{"method":"keys.set","params":{"node":"move","key":"offsetX","at":4,"value":2}},
{"method":"keys.value","params":{"node":"move","key":"offsetX","at":2}}])j" },
            { "cloth-numbers", "Run a simulation to a moment and read what it did", R"j([
{"method":"add","params":{"type":"Cube","id":"sheet"}},
{"method":"add","params":{"type":"Cloth","id":"cloth"}},
{"method":"connect","params":{"src":"sheet","dst":"cloth"}},
{"method":"sim.read","params":{"node":"cloth","at":1}}])j" },
         };
         return r;
      }

      bool RecipesRun(const json& p, json& out, std::string& error)
      {
         const std::string want = p.value("name", std::string());
         json list = json::array();
         for (const Recipe& r : Recipes())
         {
            if (!want.empty() && want != r.name)
               continue;
            json one = { { "name", r.name }, { "about", r.about } };
            if (!want.empty() || p.value("full", false))
               one["calls"] = json::parse(r.calls);
            list.push_back(one);
         }
         if (list.empty())
         {
            error = "no recipe called " + want;
            return false;
         }
         out = want.empty() ? json{ { "recipes", list } } : list[0];
         return true;
      }

      bool Where(const json& p, json& out, std::string& error)
      {
         const std::string name = p.value("name", std::string());
         if (const Command* c = Find(name))
         {
            std::string file = c->where;
            if (const size_t at = file.rfind("src/"); at != std::string::npos)
               file = file.substr(at);
            out = { { "command", c->name }, { "file", c->run ? file : "src/app/graph/Rpc*.cpp" },
                    { "look_for", c->run ? "\"" + c->name + "\"" : "method == \"" + c->name + "\"" } };
            return true;
         }
         const std::unique_ptr<INode> n(NodeFactory::Instance().MakeNode(name));
         if (n == nullptr)
         {
            error = "no command or node type called " + name;
            return false;
         }
         const INode& node = *n;
         std::string cls = typeid(node).name();
#if defined(__GNUG__)
         int status = 0;
         if (char* plain = abi::__cxa_demangle(cls.c_str(), nullptr, nullptr, &status); plain != nullptr)
         {
            cls = plain;
            std::free(plain);
         }
#endif
         out = { { "node", name }, { "class", cls }, { "look_in", "src/nodes" } };
         return true;
      }

      bool Capabilities(const json&, json& out, std::string&)
      {
         GLint texture = 0;
         glGetIntegerv(GL_MAX_TEXTURE_SIZE, &texture);
         const char* gpu = (const char*)glGetString(GL_RENDERER);
         size_t nodes = 0;
         for (const std::string& c : NodeFactory::Instance().GetCategories())
            nodes += NodeFactory::Instance().GetNodesInCategory(c).size();
         json areas = json::object();
         for (const Command& c : Commands())
            areas[c.area] = areas.value(c.area, 0) + 1;
         out = { { "version", INFINITE_VERSION_STRING }, { "contract", kContract },
#if defined(__APPLE__)
                 { "system", "macOS" },
#elif defined(_WIN32)
                 { "system", "Windows" },
#else
                 { "system", "Linux" },
#endif
                 { "graphics", gpu != nullptr ? gpu : "none" }, { "largest_picture", texture }, { "processor_cores", std::thread::hardware_concurrency() },
                 { "node_types", nodes }, { "commands", areas }, { "window", !HeadlessJobActive() },
                 { "limits", { { "render3d_objects", 4 }, { "render3d_lights", 3 }, { "note", "more objects: Merge or Scatter them first; a Render 3D has inputs 0-3 for objects, 4 camera, 5-7 lights, 8 surroundings" } } } };
         return true;
      }
   }

   void DeclareLearn()
   {
      const auto add = [](const char* name, const char* about, const char* args, const char* returns, const char* example, Run run)
      { Declare({ name, "help", about, args, returns, example, false, Cost::Instant, std::move(run), {} }); };
      add("api.recipes", "Short tested lists of commands that work as written, one per kind of work", "name:text full:bool=false {the calls of every recipe}",
          "recipes, or one recipe's calls for `batch`", R"j({"name":"lit-object"})j", RecipesRun);
      add("api.where", "Where a command or a node type lives in the source", "name:text!", "file or class", R"j({"name":"why"})j", Where);
      add("capabilities", "What this copy of Infinite and this machine can do, and the limits worth knowing first", "",
          "version, graphics, limits, commands per area", "{}", Capabilities);
   }
}
