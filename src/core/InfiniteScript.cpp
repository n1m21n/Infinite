#include "core/InfiniteScript.h"

#include <chrono>
#include <cstdio>
#include <cstring>

#include "app/graph/ApiRegistry.h"
#include "quickjs.h"

namespace InfiniteScript
{
namespace
{
   constexpr size_t kMemory = 256u << 20;  // bytes a script may hold
   constexpr size_t kStack = 1u << 20;
   constexpr size_t kLogMost = 64u << 10;
   constexpr int kJoinEvery = 40;          // edits between two joins, well inside the undo list's length

   struct State
   {
      const Caller* call = nullptr;
      Outcome* out = nullptr;
      std::chrono::steady_clock::time_point deadline;
      bool late = false;
   };

   State* Of(JSContext* c) { return static_cast<State*>(JS_GetContextOpaque(c)); }

   int Interrupt(JSContext*, void* op)
   {
      State* s = static_cast<State*>(op);
      s->late = std::chrono::steady_clock::now() > s->deadline;
      return s->late ? 1 : 0;
   }

   std::string Text(JSContext* c, JSValueConst v)
   {
      const char* t = JS_ToCString(c, v);
      std::string s = t != nullptr ? t : "";
      if (t != nullptr)
         JS_FreeCString(c, t);
      return s;
   }

   JSValue Call(JSContext* c, JSValueConst, int argc, JSValueConst* argv)
   {
      State* s = Of(c);
      if (std::chrono::steady_clock::now() > s->deadline)
      {
         s->late = true;
         return JS_ThrowInternalError(c, "out of time");
      }
      const std::string name = argc > 0 ? Text(c, argv[0]) : std::string();
      const std::string raw = argc > 1 ? Text(c, argv[1]) : std::string("{}");
      const json params = json::parse(raw, nullptr, false);
      if (!params.is_object())
         return JS_ThrowTypeError(c, "%s takes one object, such as {node: 1}", name.c_str());
      json result;
      std::string error;
      s->out->calls++;
      if (!(*s->call)(name, params, result, error))
         return JS_ThrowTypeError(c, "%s: %s", name.c_str(), error.c_str());
      const std::string text = result.dump(-1, ' ', false, json::error_handler_t::replace);
      return JS_ParseJSON(c, text.c_str(), text.size(), "answer");
   }

   JSValue Print(JSContext* c, JSValueConst, int argc, JSValueConst* argv)
   {
      std::string& log = Of(c)->out->log;
      for (int i = 0; i < argc && log.size() < kLogMost; i++)
         log += (i > 0 ? " " : "") + Text(c, argv[i]);
      log += "\n";
      return JS_UNDEFINED;
   }

   // api.why({...}), api.mesh.read({...}) and api("mesh.read", {...}) are the same call.
   const char* kPrelude = R"JS(
((call, put) => {
   const go = (name, p) => call(name, JSON.stringify(p === undefined ? {} : p));
   const at = (path) => new Proxy(function () {}, {
      apply: (_t, _s, a) => path === "" ? go(a[0], a[1]) : go(path, a[0]),
      get: (_t, k) => typeof k !== "string" || k === "then" || k === "toJSON" ? undefined : at(path === "" ? k : path + "." + k),
   });
   const show = (v) => typeof v === "string" ? v : v === undefined ? "undefined" : JSON.stringify(v);
   globalThis.api = at("");
   globalThis.print = (...a) => put(...a.map(show));
   globalThis.console = { log: globalThis.print, warn: globalThis.print, error: globalThis.print };
})
)JS";

   void Take(JSContext* c, Outcome& out, const State& s, int before)
   {
      JSValue ex = JS_GetException(c);
      out.error = Text(c, ex);
      JSValue stack = JS_GetPropertyStr(c, ex, "stack");
      if (!JS_IsUndefined(stack))
      {
         const std::string at = Text(c, stack);
         if (const size_t p = at.find("script:"); p != std::string::npos)
            out.line = atoi(at.c_str() + p + std::strlen("script:")) - before;
      }
      JS_FreeValue(c, stack);
      JS_FreeValue(c, ex);
      if (s.late)
         out.error = "the script ran out of time and was stopped";
      if (out.line > 0)
         out.error += " (line " + std::to_string(out.line) + ")";
   }
}

Outcome Run(const std::string& code, const Caller& call, double seconds)
{
   Outcome out;
   State s;
   s.call = &call, s.out = &out;
   s.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds((long long)(seconds * 1000.0));
   JSRuntime* rt = JS_NewRuntime();
   if (rt == nullptr)
   {
      out.error = "could not start the script engine";
      return out;
   }
   JS_SetMemoryLimit(rt, kMemory);
   JS_SetMaxStackSize(rt, kStack);
   JS_SetInterruptHandler(rt, Interrupt, &s);
   JSContext* c = JS_NewContext(rt);
   JS_SetContextOpaque(c, &s);

   JSValue setup = JS_Eval(c, kPrelude, std::strlen(kPrelude), "prelude", JS_EVAL_TYPE_GLOBAL);
   JSValue fns[2] = { JS_NewCFunction(c, Call, "call", 2), JS_NewCFunction(c, Print, "put", 1) };
   JSValue done = JS_Call(c, setup, JS_UNDEFINED, 2, fns);
   for (JSValue v : { fns[0], fns[1], done, setup })
      JS_FreeValue(c, v);

   // The last line's value is the answer. Code with a top-level `return` only makes sense as a function body.
   int before = 0;
   JSValue r = JS_Eval(c, code.c_str(), code.size(), "script", JS_EVAL_TYPE_GLOBAL);
   if (JS_IsException(r) && out.calls == 0)
   {
      JSValue ex = JS_GetException(c);
      const std::string why = Text(c, ex);
      if (why.find("SyntaxError") != std::string::npos && why.find("return") != std::string::npos)
      {
         JS_FreeValue(c, ex);
         const std::string body = "(() => {\n" + code + "\n})()";
         before = 1;
         r = JS_Eval(c, body.c_str(), body.size(), "script", JS_EVAL_TYPE_GLOBAL);
      }
      else
         JS_Throw(c, ex);
   }
   if (JS_IsException(r))
      Take(c, out, s, before);
   else
   {
      out.ok = true;
      JSValue text = JS_JSONStringify(c, r, JS_UNDEFINED, JS_UNDEFINED);
      if (JS_IsException(text))
         Take(c, out, s, before), out.ok = false;
      else if (!JS_IsUndefined(text))
         out.value = json::parse(Text(c, text), nullptr, false);
      JS_FreeValue(c, text);
      JS_FreeValue(c, r);
   }
   JS_FreeContext(c);
   JS_FreeRuntime(rt);
   return out;
}

bool AsOneStep(const std::string& label, const Caller& call, const std::function<bool(const Caller&)>& body, bool keep, std::string& note)
{
   json since;       // where the undo list stood; null until something edits
   int edits = 0;
   const auto join = [&](std::string& error)
   {
      json r;
      return call("undo.join", { { "since", since }, { "label", label } }, r, error);
   };
   const Caller counted = [&](const std::string& method, const json& params, json& result, std::string& error)
   {
      const app::api::Command* c = app::api::Find(method);
      if (method == "undo" || method == "redo")
      {
         error = "a script is one undo step already; do it before or after";
         return false;
      }
      if (c == nullptr || c->edits)
      {
         json r;
         if (since.is_null())
         {
            if (!call("undo.mark", { { "label", label } }, r, error))
               return false;
            since = r["since"];
         }
         else if (++edits % kJoinEvery == 0 && !join(error))
            return false;
      }
      return call(method, params, result, error);
   };
   const bool ok = body(counted);
   if (since.is_null())
      return ok;
   std::string error;
   if (ok && keep)
   {
      if (!join(error))
         note = "the changes are in, as several undo steps: " + error;
      return true;
   }
   json r;
   if (!call("undo.back", { { "since", since } }, r, error))
      note = "could not put everything back: " + error;
   else
      note = "nothing was changed";
   return ok;
}
}
