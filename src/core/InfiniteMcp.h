#pragma once
// One tool server for every agent: MCP over stdin/stdout (`infinite mcp`), six tools over the whole command table.
// A new command shows up here by itself; there is no second list to keep.
#include "core/InfiniteScript.h"

namespace InfiniteMcp
{
   // Serves until stdin closes. `call` reaches the open app or the session.
   int Run(const InfiniteScript::Caller& call);
}
