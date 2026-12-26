#pragma once
// Menu choices a file gives by name (`i a.table Vocal`). A menu's names are known once a node of the type has drawn, so
// opening a file keeps them here and PollPendingKeyed sets them with the bindings by control name.
#include <string>
#include <vector>

namespace app
{
   struct PendingName
   {
      int node;               // its number in the file
      std::string key, word;  // "i a.table", "Vocal"
   };
   std::vector<PendingName>& PendingNames();
}
