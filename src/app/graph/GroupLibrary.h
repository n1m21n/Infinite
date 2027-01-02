// Saved groups: a group of nodes kept on disk and added to any patch.
//
// One folder per saved group under <app data>/groups:
//   group.inf   the group and its nodes in the node clipboard text form, media paths relative
//   name.txt    the name shown (renaming never moves the folder)
//   media/      copies of the files the nodes read
// Patches that add a saved group point at these copies, so deleting a saved group keeps the media folder.
#pragma once
#include <string>
#include <vector>
#include "imgui.h"

namespace app
{
   struct SavedGroup
   {
      std::string id;     // folder name
      std::string name;
      int nodes = 0;      // members, not counting the group itself
      int files = 0;      // media files stored with it
   };

   std::string GroupLibraryDir();
   std::vector<SavedGroup> ListSavedGroups();   // sorted by name

   // The group at node `groupIndex` and its members. `replaceId` empty makes a new entry. On success `message`
   // says what was saved (and names any media that was missing).
   bool SaveGroupToLibrary(int groupIndex, const std::string& name, const std::string& replaceId, std::string& message);
   bool RenameSavedGroup(const std::string& id, const std::string& name);
   bool DeleteSavedGroup(const std::string& id);
   // Adds a copy centred on `at` (canvas space), as one undo step.
   bool AddSavedGroup(const std::string& id, const ImVec2& at, std::string& message);

   // The dialogs: "Save Group..." for one group, and the "Saved Groups" list.
   void OpenSaveGroupDialog(int groupIndex);
   void OpenSavedGroupsDialog();
   void DrawGroupLibraryDialogs();
}
