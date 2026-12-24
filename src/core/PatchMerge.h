#pragma once
#include <functional>
#include <string>
#include <vector>
#include "core/Patch.h"

namespace Patch
{
   // One place both sides changed, in different ways. What `mine` has is what the merge keeps.
   struct MergeConflict
   {
      std::string where, base, mine, theirs;
   };

   // Joins two edits of one patch. A thing only one side changed takes that side's value; a control, a cable input, a
   // binding, a clip each count as one thing. Nodes are the same when their uid is, or their index where a file has none.
   // A node that one side removed and the other worked on is kept, and is a conflict.
   // `driven` says which saved values a cable moves: those are wherever the driver left them, so they are never an edit.
   Data Merge(const Data& base, const Data& mine, const Data& theirs, std::vector<MergeConflict>& conflicts,
              const std::function<bool(const NodeRecord& node, const std::string& key)>& driven = {});
}
