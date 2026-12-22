#pragma once
// JavaScript over the command table: loops and arithmetic between calls, in one go. The code runs in the process that
// asked (the CLI or the tool server), never inside the app, and it can reach nothing but `api`: no files, no network.
//
//   const {index} = api.add({type: "Cube"});
//   for (let i = 0; i < 8; i++) api.set_param({index, key: "shape", value: i});
//   api("mesh.read", {node: index, what: "summary"})
#include <functional>
#include <string>
#include "json.hpp"

namespace InfiniteScript
{
   using json = nlohmann::json;
   // One command. False with the reason in `error`; must not throw.
   using Caller = std::function<bool(const std::string& method, const json& params, json& result, std::string& error)>;

   struct Outcome
   {
      bool ok = false;
      json value;            // what the last line, or a top-level `return`, gave
      std::string log;       // print() and console.log()
      std::string error;     // with the line it happened on
      int line = 0;
      int calls = 0;
   };

   Outcome Run(const std::string& code, const Caller& call, double seconds);

   // Runs `body` as one undo step: the first command that edits opens it; a failure puts everything back.
   // `body` gets a caller that does the bookkeeping. keep = false puts everything back after a run that worked too.
   // `note` says what happened to the patch when that is not simply "the changes are in".
   bool AsOneStep(const std::string& label, const Caller& call, const std::function<bool(const Caller&)>& body, bool keep, std::string& note);
}
