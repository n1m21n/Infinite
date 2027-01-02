// Collapsed groups. A collapsed group is one compact box: its members are not drawn, but they keep cooking,
// their parameters stay driven, and every cable that crosses the group's edge is drawn on the box, because the
// box declares the members' own pin ids. So links, undo and saved patches never change shape.
#pragma once
#include <map>
#include <set>
#include "app/AppShared.h"

namespace app
{
   // Marks the members of collapsed groups (GraphNode::hiddenByGroup). Call before the nodes are drawn or cooked.
   void GroupCollapseRefresh();

   // Writes each collapsed group's membership into its saved text, and reads it back after a load or a paste.
   // `only`, when given, limits the restore to those group nodes (a paste must not touch the others).
   void SyncGroupMembersText();
   void RestoreGroupMembers(const std::map<int, int>& remap, const std::set<int>* only = nullptr);

   void SetGroupCollapsed(GraphNode& gn, GroupNode* n, bool collapsed);

   // The selected groups, for the Shift+G key and the Edit menu. Both need the node editor to be current.
   enum class SelectedFold { None, Collapse, Expand };
   SelectedFold SelectedGroupsFold();   // what folding would do now
   void FoldSelectedGroups();           // one undo step
   void DrawCollapsedGroupNode(GraphNode& gn, GroupNode* n);
}
