#include "core/InfiniteMcp.h"

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <vector>

#include "app/graph/ApiRegistry.h"

#ifndef INFINITE_VERSION_STRING
#define INFINITE_VERSION_STRING "0.0.0"
#endif

namespace InfiniteMcp
{
namespace
{
   using json = nlohmann::json;
   using InfiniteScript::Caller;

   constexpr size_t kMostText = 100000;     // characters in one answer
   constexpr double kScriptSeconds = 60.0;
   constexpr double kScriptMost = 1800.0;
   constexpr int kParseError = -32700, kNoMethod = -32601;

   const char* kGuide =
      "Infinite is a live audiovisual workstation: a patch of nodes (3D, image, audio, modulation, Field code) that is always running. "
      "These tools edit the window that is open, or a session of their own when none is.\n"
      "Work like this: infinite_discover to find the command and its arguments, infinite_read to look at the patch, infinite_change to edit it "
      "(all calls of one change are one undo step, and a failure puts everything back), infinite_see to look at a node, infinite_verify to learn "
      "what is wrong and which call fixes it. For loops, arithmetic or many edits, write one infinite_run script instead of many calls. "
      "infinite_discover with query 'recipes' lists worked examples. Save with infinite_change save_patch.";

   json Prop(const char* type, const char* about) { return { { "type", type }, { "description", about } }; }

   json Tool(const char* name, const char* title, const char* about, const json& props, const json& required, bool reads, bool destroys = false)
   {
      return { { "name", name }, { "title", title }, { "description", about },
               { "inputSchema", { { "type", "object" }, { "properties", props }, { "required", required } } },
               { "annotations", { { "readOnlyHint", reads }, { "destructiveHint", destroys }, { "openWorldHint", false } } } };
   }

   json Tools()
   {
      const json node = { { "type", json::array({ "string", "integer" }) }, { "description", "a node: its index, id, title or type, or 'selected'" } };
      const json calls = { { "type", "array" }, { "description", "commands in order; a param of \"$0.index\" takes that field from the first call's answer" },
                           { "items", { { "type", "object" }, { "required", json::array({ "command" }) },
                                        { "properties", { { "command", Prop("string", "a command's name") }, { "params", Prop("object", "its arguments") } } } } } };
      return json::array({
         Tool("infinite_discover", "Find a command", "Search every command in plain words, list an area, or get one command's arguments, answer and a working example. Needs no app.",
              { { "query", Prop("string", "what you want to do, such as 'bevel some edges', or 'recipes'") }, { "command", Prop("string", "full help for this command") },
                { "area", Prop("string", "every command of one area") } }, json::array(), true),
         Tool("infinite_read", "Read the patch", "Run one command that changes nothing: get_graph, tree.get, mesh.read, field.probe, measure.audio, why and the rest.",
              { { "command", Prop("string", "the command") }, { "params", Prop("object", "its arguments") } }, json::array({ "command" }), true),
         Tool("infinite_change", "Change the patch", "Run commands as one undo step. If any fails, nothing is changed. With dry_run, says what would change and puts it back.",
              { { "calls", calls }, { "label", Prop("string", "what this change is, for the undo list") }, { "dry_run", Prop("boolean", "only try it") } },
              json::array({ "calls" }), false, true),
         Tool("infinite_run", "Run a script", "JavaScript with every command as api.<name>({...}), such as api.mesh.read({node: 0, what: 'summary'}). print() logs, the last line is the answer. "
              "One undo step; an error puts everything back. No files or network.",
              { { "code", Prop("string", "the script") }, { "label", Prop("string", "what it does, for the undo list") },
                { "seconds", Prop("number", "time limit, 60 unless said") }, { "dry_run", Prop("boolean", "run it, answer, then put everything back") } },
              json::array({ "code" }), false, true),
         Tool("infinite_see", "See a node", "The picture a node makes now. Without a node, the patch's output.",
              { { "node", node }, { "size", Prop("integer", "longest side in pixels, 768 unless said") } }, json::array(), true),
         Tool("infinite_verify", "Check the patch", "Errors in the patch and its code. With a node, also why it is black, empty or silent and the calls that fix it.",
              { { "node", node } }, json::array(), true),
      });
   }

   struct Answer
   {
      json content = json::array();
      bool bad = false;

      void Text(std::string text)
      {
         if (text.size() > kMostText)
            text = text.substr(0, kMostText) + "\n[cut here: ask for less, such as one node, a path or a smaller count]";
         content.push_back({ { "type", "text" }, { "text", std::move(text) } });
      }
      void Json(const json& j) { Text(j.dump(-1, ' ', false, json::error_handler_t::replace)); }
      void Error(const std::string& why) { bad = true, Text(why); }
   };

   bool Local(const char* name, const json& params, json& out, std::string& error)
   {
      bool ok = true;
      app::api::Dispatch(name, params, out, error, ok);
      return ok && error.empty();
   }

   // Commands that replace the whole patch or walk the undo list: never part of a longer change.
   bool Whole(const std::string& name)
   {
      static const char* kNames[] = { "load_patch", "load_patch_text", "new_patch", "undo", "redo", "batch", "propose", "live.edit", "live.back", "live.screen" };
      return std::any_of(std::begin(kNames), std::end(kNames), [&](const char* n) { return name == n; });
   }

   std::string Unknown(const std::string& name)
   {
      std::string near;
      for (const std::string& n : app::api::Nearest(name))
         near += (near.empty() ? " Did you mean " : ", ") + n;
      return "no command '" + name + "'." + near;
   }

   json Fill(json params, const json& results)
   {
      if (params.is_object())
         for (auto& [key, value] : params.items())
         {
            if (!value.is_string())
               continue;
            const std::string text = value.get<std::string>();
            const size_t dot = text.find('.');
            if (text.size() < 4 || text[0] != '$' || dot == std::string::npos)
               continue;
            const size_t at = (size_t)atoi(text.c_str() + 1);
            if (at < results.size() && results[at].contains(text.substr(dot + 1)))
               value = results[at][text.substr(dot + 1)];
         }
      return params;
   }

   void Discover(const json& a, Answer& out)
   {
      json r;
      std::string error;
      const std::string query = a.value("query", std::string());
      bool ok;
      if (a.contains("command"))
         ok = Local("api.help", { { "name", a["command"] } }, r, error);
      else if (a.contains("area"))
         ok = Local("api", { { "area", a["area"] } }, r, error);
      else if (query == "recipes")
         ok = Local("api.recipes", json::object(), r, error);
      else if (!query.empty())
         ok = Local("api.search", { { "text", query } }, r, error);
      else
         ok = Local("api", json::object(), r, error);
      ok ? out.Json(r) : out.Error(error);
   }

   void Read(const json& a, const Caller& call, Answer& out)
   {
      const std::string name = a.value("command", std::string());
      const app::api::Command* c = app::api::Find(name);
      if (c == nullptr)
         return out.Error(Unknown(name));
      if (c->edits || Whole(name) || name == "save_patch")
         return out.Error(name + " changes something: use infinite_change");
      json r;
      std::string error;
      if (!call(name, a.value("params", json::object()), r, error))
         return out.Error(name + ": " + error);
      // A picture in the answer (live.hear, live.see, picture.get) goes back as a picture, not as text.
      for (const char* key : { "png", "history_png" })
         if (r.is_object() && r.contains(key) && r[key].is_string())
         {
            out.content.push_back({ { "type", "image" }, { "data", r[key] }, { "mimeType", "image/png" } });
            r.erase(key);
         }
      out.Json(r);
   }

   void Change(const json& a, const Caller& call, Answer& out)
   {
      const json& given = a.contains("calls") ? a["calls"] : json::array();
      if (!given.is_array() || given.empty())
         return out.Error("calls is a list of {command, params}");
      json calls = json::array();
      bool whole = false;
      for (const json& g : given)
      {
         const std::string name = g.is_object() ? g.value("command", g.value("method", std::string())) : std::string();
         if (app::api::Find(name) == nullptr)
            return out.Error("call " + std::to_string(calls.size()) + ": " + Unknown(name));
         whole = whole || Whole(name);
         calls.push_back({ { "method", name }, { "params", g.value("params", json::object()) } });
      }
      if (whole && calls.size() > 1)
         return out.Error("opening a patch, undo, redo and the live edits each go on their own, as the only call");
      json r;
      std::string error;
      if (a.value("dry_run", false))
      {
         if (whole)
            return out.Error("that call cannot be tried without doing it");
         call("tree.try", { { "calls", calls } }, r, error) ? out.Json(r) : out.Error(error);
         return;
      }
      if (whole)
      {
         call(calls[0]["method"], calls[0]["params"], r, error) ? out.Json(r) : out.Error(error);
         return;
      }
      const std::string label = a.value("label", std::string("change"));
      if (!call("propose", { { "calls", calls }, { "label", label } }, r, error))
         return out.Error(error);
      if (r.value("ok", false))
         return out.Json(r);
      if (r.dump(-1, ' ', false, json::error_handler_t::replace).find("retry on the next frame") == std::string::npos)
      {
         out.bad = true;
         r["note"] = "nothing was changed";
         return out.Json(r);
      }
      // Some controls exist only once a node has been drawn, so the calls go one by one, still as one undo step.
      json results = json::array();
      std::string note;
      const bool ok = InfiniteScript::AsOneStep(label, call, [&](const Caller& step)
      {
         for (const json& c : calls)
         {
            json one;
            if (!step(c["method"], Fill(c["params"], results), one, error))
            {
               error = "call " + std::to_string(results.size()) + " (" + c["method"].get<std::string>() + "): " + error;
               return false;
            }
            results.push_back(one);
         }
         return true;
      }, true, note);
      if (!ok)
         return out.Error(error + ". " + note);
      r = { { "ok", true }, { "results", results } };
      if (!note.empty())
         r["note"] = note;
      out.Json(r);
   }

   void Script(const json& a, const Caller& call, Answer& out)
   {
      const std::string code = a.value("code", std::string());
      if (code.empty())
         return out.Error("code is the script to run");
      const double seconds = std::clamp(a.value("seconds", kScriptSeconds), 1.0, kScriptMost);
      InfiniteScript::Outcome o;
      std::string note;
      InfiniteScript::AsOneStep(a.value("label", std::string("script")), call, [&](const Caller& step)
      {
         o = InfiniteScript::Run(code, step, seconds);
         return o.ok;
      }, !a.value("dry_run", false), note);
      json r = { { "ok", o.ok }, { "calls", o.calls } };
      if (o.ok)
         r["value"] = o.value;
      else
         r["error"] = o.error, out.bad = true;
      if (!o.log.empty())
         r["log"] = o.log;
      if (!note.empty())
         r["note"] = note;
      out.Json(r);
   }

   void See(const json& a, const Caller& call, Answer& out)
   {
      json r;
      std::string error;
      if (!call("picture.get", a, r, error))
         return out.Error(error);
      out.content.push_back({ { "type", "image" }, { "data", r["png"] }, { "mimeType", "image/png" } });
      r.erase("png");
      out.Json(r);
   }

   void Verify(const json& a, const Caller& call, Answer& out)
   {
      json r = json::object();
      const auto ask = [&](const char* name, const json& params)
      {
         json one;
         std::string error;
         r[name] = call(name, params, one, error) ? one : json{ { "error", error } };
      };
      ask("check", json::object());
      ask("code_errors", json::object());
      if (a.contains("node"))
         ask("why", { { "node", a["node"] } });
      out.Json(r);
   }

   void Send(const json& message)
   {
      const std::string text = message.dump(-1, ' ', false, json::error_handler_t::replace) + "\n";
      fwrite(text.data(), 1, text.size(), stdout);
      fflush(stdout);
   }
}

int Run(const Caller& call)
{
   for (std::string line; std::getline(std::cin, line);)
   {
      if (line.find_first_not_of(" \r\t") == std::string::npos)
         continue;
      const json m = json::parse(line, nullptr, false);
      if (!m.is_object())
      {
         Send({ { "jsonrpc", "2.0" }, { "id", nullptr }, { "error", { { "code", kParseError }, { "message", "not JSON" } } } });
         continue;
      }
      if (!m.contains("id") || !m.contains("method"))
         continue;  // a notification, or an answer to nothing we asked
      json reply = { { "jsonrpc", "2.0" }, { "id", m["id"] } };
      const std::string method = m["method"].is_string() ? m["method"].get<std::string>() : std::string();
      const json params = m.contains("params") && m["params"].is_object() ? m["params"] : json::object();
      if (method == "initialize")
         reply["result"] = { { "protocolVersion", params.value("protocolVersion", std::string("2025-06-18")) }, { "capabilities", { { "tools", json::object() } } },
                             { "serverInfo", { { "name", "infinite" }, { "title", "Infinite" }, { "version", INFINITE_VERSION_STRING } } }, { "instructions", kGuide } };
      else if (method == "ping")
         reply["result"] = json::object();
      else if (method == "tools/list")
         reply["result"] = { { "tools", Tools() } };
      else if (method == "tools/call")
      {
         const std::string name = params.value("name", std::string());
         const json a = params.contains("arguments") && params["arguments"].is_object() ? params["arguments"] : json::object();
         Answer out;
         // A field of the wrong type throws inside the JSON library; it is the caller's mistake, not the end of the server.
         try
         {
            if (name == "infinite_discover")
               Discover(a, out);
            else if (name == "infinite_read")
               Read(a, call, out);
            else if (name == "infinite_change")
               Change(a, call, out);
            else if (name == "infinite_run")
               Script(a, call, out);
            else if (name == "infinite_see")
               See(a, call, out);
            else if (name == "infinite_verify")
               Verify(a, call, out);
            else
               out.Error("no tool '" + name + "'");
         }
         catch (const std::exception& e)
         {
            out.Error(std::string("bad arguments: ") + e.what());
         }
         reply["result"] = { { "content", out.content }, { "isError", out.bad } };
      }
      else
         reply["error"] = { { "code", kNoMethod }, { "message", "no method " + method } };
      Send(reply);
   }
   return 0;
}
}
