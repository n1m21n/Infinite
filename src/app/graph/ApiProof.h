#pragma once
// What ApiProof.cpp borrows from the tree and the measuring commands.
#include <string>
#include <vector>
#include "json.hpp"

namespace Patch { struct Data; }
class INode;

namespace app::api
{
   // ApiTree.cpp: the patch as a tree of names, the changes between two trees, a saved moment as patch text. Between
   // PutAside and TakeBack other patches may be opened: the piece, its undo list and its saved mark come back as they were.
   nlohmann::json PatchTree(const Patch::Data& data);
   nlohmann::json TreeChanges(const nlohmann::json& a, const nlohmann::json& b);
   std::string NodeKey(const Patch::Data& data, int index);
   bool MomentText(const std::string& name, std::string& text, std::string& error);
   void PutAside();
   bool TakeBack(std::string& error);

   // ApiMeasure.cpp: `verify` on these checks.
   nlohmann::json CheckAll(const std::vector<nlohmann::json>& checks);

   // True while a proof waits for the controls of a patch it has just opened to be drawn. Nothing may play or be worked out
   // meanwhile: how many frames that takes depends on the machine, and whatever the nodes kept of them would be heard and
   // seen in the measurement. CooksWhileStill: the few nodes that need the time to make what they play from.
   bool StandsStill();
   bool CooksWhileStill(INode* node);

   void DeclareProof();
}
