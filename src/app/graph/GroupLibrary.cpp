// Saved groups: see GroupLibrary.h.
#include "app/graph/GroupLibrary.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "app/AppShared.h"
#include "app/graph/NodeClipboard.h"
#include "app/ui/design/Tokens.gen.h"
#include "app/ui/design/components/DialogParts.h"
#include "app/ui/design/UiScope.h"
#include "core/MediaCollect.h"
#include "core/Notices.h"
#include "core/Patch.h"
#include "core/ShareBundle.h"

namespace app
{
namespace
{
   namespace fs = std::filesystem;

   fs::path Dir(const std::string& id) { return AppPaths::FsPath(GroupLibraryDir()) / AppPaths::FsPath(id); }

   bool ReadAll(const fs::path& path, std::string& out)
   {
      std::ifstream f(AppPaths::FsPath(path.u8string()), std::ios::binary);
      if (!f)
         return false;
      std::ostringstream ss;
      ss << f.rdbuf();
      out = ss.str();
      return true;
   }

   // Written whole or not at all: a half-written group would be lost on the next replace.
   bool WriteAll(const fs::path& path, const std::string& text)
   {
      fs::path tmp = path;
      tmp += ".tmp";
      {
         std::ofstream f(AppPaths::FsPath(tmp.u8string()), std::ios::binary | std::ios::trunc);
         f << text;
         if (!f.good())
            return false;
      }
      std::error_code ec;
      fs::rename(tmp, path, ec);
      return !ec;
   }

   std::string Trimmed(std::string s)
   {
      while (!s.empty() && (s.back() == ' ' || s.back() == '\n' || s.back() == '\r' || s.back() == '\t'))
         s.pop_back();
      const size_t from = s.find_first_not_of(" \t\r\n");
      return from == std::string::npos ? std::string() : s.substr(from);
   }

   // The clipboard text is a header line and then an ordinary patch body.
   bool SplitBody(const std::string& text, std::string& header, Patch::Data& data, std::string& error)
   {
      const size_t eol = text.find('\n');
      if (eol == std::string::npos)
      {
         error = "empty";
         return false;
      }
      header = text.substr(0, eol + 1);
      return Patch::ReadText(text.substr(eol + 1), data, error);
   }
}

std::string GroupLibraryDir()
{
   if (const char* dir = std::getenv("INFINITE_GROUPLIB_DIR"))
      return dir;
   return AppPaths::AppSupportDir() + "/groups";
}

std::vector<SavedGroup> ListSavedGroups()
{
   std::vector<SavedGroup> out;
   std::error_code ec;
   for (const fs::directory_entry& e : fs::directory_iterator(AppPaths::FsPath(GroupLibraryDir()), ec))
   {
      std::string text, name;
      if (!e.is_directory(ec) || !ReadAll(e.path() / "group.inf", text))
         continue;
      SavedGroup g;
      g.id = e.path().filename().u8string();
      ReadAll(e.path() / "name.txt", name);
      g.name = Trimmed(name).empty() ? g.id : Trimmed(name);
      std::istringstream lines(text);
      std::string line;
      while (std::getline(lines, line))
         if (line.rfind("node ", 0) == 0)
            g.nodes++;
      g.nodes = std::max(0, g.nodes - 1);
      for (const fs::directory_entry& m : fs::directory_iterator(e.path() / "media", ec))
      {
         (void)m;
         g.files++;
      }
      out.push_back(g);
   }
   std::sort(out.begin(), out.end(), [](const SavedGroup& a, const SavedGroup& b) { return a.name < b.name; });
   return out;
}

bool SaveGroupToLibrary(int groupIndex, const std::string& name, const std::string& replaceId, std::string& message)
{
   GraphNode* gn = FindNodeByIndex(groupIndex);
   auto* group = gn != nullptr ? dynamic_cast<GroupNode*>(gn->node.get()) : nullptr;
   const std::string shown = Trimmed(name);
   if (group == nullptr || shown.empty())
   {
      message = T("Give the group a name");
      return false;
   }
   std::set<int> indices = gGroupMembers[group];
   indices.insert(groupIndex);
   std::string header, error;
   Patch::Data data;
   if (!SplitBody(NodeClipboardSerialize(indices), header, data, error))
   {
      message = T("Could not save the group");
      return false;
   }

   // A fresh folder each time: patches that already added this group keep pointing at their own copies.
   std::error_code ec;
   std::string id = ShareBundle::SafeName(shown);
   for (int n = 2; fs::exists(Dir(id), ec); n++)
      id = ShareBundle::SafeName(shown) + " " + std::to_string(n);
   fs::create_directories(Dir(id), ec);
   if (ec)
   {
      message = T("Could not save the group");
      return false;
   }
   const std::vector<MediaCollect::Item> items = MediaCollect::Plan(data, "media");
   int copied = 0, missing = 0;
   for (const MediaCollect::Item& it : items)
      missing += it.state == MediaCollect::State::Missing ? 1 : 0;
   std::string body;
   if (!MediaCollect::CopyAll(items, Dir(id).u8string(), copied, error) || !Patch::WriteText(data, body) ||
       !WriteAll(Dir(id) / "group.inf", header + body) || !WriteAll(Dir(id) / "name.txt", shown + "\n"))
   {
      fs::remove_all(Dir(id), ec);
      message = std::string(T("Could not save the group")) + (error.empty() ? "" : ": " + error);
      return false;
   }
   if (!replaceId.empty() && replaceId != id)
      DeleteSavedGroup(replaceId);
   message = std::string(T("Saved group")) + " \"" + shown + "\"";
   char part[96];
   if (copied > 0)
   {
      snprintf(part, sizeof(part), copied == 1 ? T("%d media file") : T("%d media files"), copied);
      message += std::string(", ") + part;
   }
   if (missing > 0)
   {
      snprintf(part, sizeof(part), missing == 1 ? T("%d media file was not found") : T("%d media files were not found"), missing);
      message += std::string(". ") + part;
   }
   return true;
}

bool RenameSavedGroup(const std::string& id, const std::string& name)
{
   const std::string shown = Trimmed(name);
   return !id.empty() && !shown.empty() && WriteAll(Dir(id) / "name.txt", shown + "\n");
}

bool DeleteSavedGroup(const std::string& id)
{
   if (id.empty())
      return false;
   std::error_code ec;
   const bool removed = fs::remove(Dir(id) / "group.inf", ec);
   fs::remove(Dir(id) / "name.txt", ec);
   // Media stays: patches that added the group read it from here. An empty folder goes.
   if (fs::is_empty(Dir(id) / "media", ec) && !ec)
      fs::remove(Dir(id) / "media", ec);
   fs::remove(Dir(id), ec);
   return removed;
}

bool AddSavedGroup(const std::string& id, const ImVec2& at, std::string& message)
{
   std::string text, header, error;
   Patch::Data data;
   if (!ReadAll(Dir(id) / "group.inf", text) || !SplitBody(text, header, data, error))
   {
      message = T("That saved group could not be read");
      return false;
   }
   MediaCollect::ResolveRelative(data, Dir(id).u8string());
   std::string body;
   if (!Patch::WriteText(data, body))
   {
      message = T("That saved group could not be read");
      return false;
   }
   const NodePasteResult r = NodeClipboardPaste(header + body, at);
   message = r.message;
   if (r.ok)
   {
      // Select the group's box only: its members move, copy and delete with it.
      ed::ClearSelection();
      std::string name;
      ReadAll(Dir(id) / "name.txt", name);
      for (int index : r.newIndices)
         if (GraphNode* gn = FindNodeByIndex(index))
            if (auto* group = dynamic_cast<GroupNode*>(gn->node.get()))
            {
               // The name it was saved (or renamed) under, not the label it had when saved.
               if (!Trimmed(name).empty())
                  group->label = Trimmed(name);
               ed::SelectNode(gn->NodeId(), true);
            }
   }
   return r.ok;
}

namespace
{
   struct DialogState
   {
      bool openSave = false, openList = false, focusRename = false;
      int groupIndex = 0;
      char name[128] = { 0 };
      std::string renaming, deleting;   // saved group ids
      std::vector<SavedGroup> groups;
   };
   DialogState sDialog;

   void Report(bool ok, const std::string& message)
   {
      gPatchStatus = message;
      Notices::Post(ok ? Notices::Level::Info : Notices::Level::Warning, "group.library", message.c_str(), "");
   }
}

void OpenSaveGroupDialog(int groupIndex)
{
   GraphNode* gn = FindNodeByIndex(groupIndex);
   auto* group = gn != nullptr ? dynamic_cast<GroupNode*>(gn->node.get()) : nullptr;
   if (group == nullptr)
      return;
   sDialog.groupIndex = groupIndex;
   snprintf(sDialog.name, sizeof(sDialog.name), "%s", group->label.c_str());
   sDialog.groups = ListSavedGroups();
   sDialog.openSave = true;
}

void OpenSavedGroupsDialog()
{
   sDialog.groups = ListSavedGroups();
   sDialog.renaming.clear();
   sDialog.deleting.clear();
   sDialog.openList = true;
}

void DrawGroupLibraryDialogs()
{
   if (sDialog.openSave)
   {
      ImGui::OpenPopup("##savegroup");
      sDialog.openSave = false;
   }
   if (DialogParts::Begin("##savegroup"))
   {
      DialogParts::Title(T("Save group"));
      DialogParts::Message(T("Keeps these nodes, their settings, the cables between them and the media they use, ready to add to any patch."));
      const bool entered = DialogParts::TextField("##savegroupname", T("Group name"), sDialog.name, sizeof(sDialog.name), tok::dialog_w_min);
      std::string existing;
      for (const SavedGroup& g : sDialog.groups)
         if (g.name == Trimmed(sDialog.name))
            existing = g.id;
      if (!existing.empty())
         DialogParts::Message(T("A saved group already has this name. Saving replaces it."));
      const int hit = DialogParts::Buttons({ L("Cancel"), existing.empty() ? L("Save") : L("Replace") });
      if (hit == 1 || (entered && !Trimmed(sDialog.name).empty()))
      {
         std::string message;
         const bool ok = SaveGroupToLibrary(sDialog.groupIndex, sDialog.name, existing, message);
         Report(ok, message);
         if (ok)
            ImGui::CloseCurrentPopup();
      }
      else if (hit == 0 || DialogParts::Cancelled())
         ImGui::CloseCurrentPopup();
      DialogParts::End();
   }

   if (sDialog.openList)
   {
      ImGui::OpenPopup("##savedgroups");
      sDialog.openList = false;
   }
   if (DialogParts::Begin("##savedgroups"))
   {
      DialogParts::Title(T("Saved groups"));
      if (sDialog.groups.empty())
         DialogParts::Message(T("No saved groups yet. Right-click a group and choose Save Group..."));
      // Name and size on the left, its actions in one column to the right of the widest row.
      auto sizeText = [](const SavedGroup& g)
      {
         char nodes[64], files[64] = "";
         snprintf(nodes, sizeof(nodes), g.nodes == 1 ? T("%d node") : T("%d nodes"), g.nodes);
         if (g.files > 0)
            snprintf(files, sizeof(files), g.files == 1 ? T("%d media file") : T("%d media files"), g.files);
         return std::string(nodes) + (files[0] ? ", " : "") + files;
      };
      float widest = 0.0f;
      auto rowW = [&](const SavedGroup& g)
      { return ImGui::CalcTextSize(g.name.c_str()).x + tok::space_2 + ImGui::CalcTextSize(sizeText(g).c_str()).x; };
      for (const SavedGroup& g : sDialog.groups)
         widest = std::max(widest, rowW(g));
      bool changed = false, escapeUsed = false;
      for (const SavedGroup& g : sDialog.groups)
      {
         ImGui::PushID(g.id.c_str());
         if (sDialog.renaming == g.id)
         {
            const bool entered = DialogParts::TextField("##rename", T("Group name"), sDialog.name, sizeof(sDialog.name), Ui::AvailW(), sDialog.focusRename);
            sDialog.focusRename = false;
            if (ChipButton::Draw(L("Cancel"), false, DialogParts::kButtonH) || DialogParts::Cancelled())
            {
               sDialog.renaming.clear();
               escapeUsed = true;
            }
            Ui::SameRow(Ui::Space::S2);
            if (ChipButton::Draw(L("Save name"), true, DialogParts::kButtonH) || entered)
            {
               RenameSavedGroup(g.id, sDialog.name);
               sDialog.renaming.clear();
               changed = true;
            }
         }
         else if (sDialog.deleting == g.id)
         {
            char ask[256];
            snprintf(ask, sizeof(ask), T("Delete \"%s\"? Patches that use it keep working."), g.name.c_str());
            DialogParts::Message(ask);
            if (ChipButton::Draw(L("Cancel"), false, DialogParts::kButtonH) || DialogParts::Cancelled())
            {
               sDialog.deleting.clear();
               escapeUsed = true;
            }
            Ui::SameRow(Ui::Space::S2);
            if (ChipButton::Draw(L("Delete"), true, DialogParts::kButtonH))
            {
               DeleteSavedGroup(g.id);
               sDialog.deleting.clear();
               changed = true;
            }
         }
         else
         {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(g.name.c_str());
            Ui::SameRow(Ui::Space::S2);
            ImGui::TextDisabled("%s", sizeText(g).c_str());
            // Padding to the widest row keeps the actions in one column.
            Ui::SameRow(Ui::Space::None);
            Ui::Claim(ImVec2(widest - rowW(g), 0.0f));
            Ui::SameRow(Ui::Space::S4);
            if (ChipButton::Draw(L("Add"), false, DialogParts::kButtonH))
            {
               std::string message;
               const bool ok = AddSavedGroup(g.id, gViewCenterCanvas, message);
               Report(ok, ok ? std::string(T("Added group")) + " \"" + g.name + "\"" : message);
               ImGui::CloseCurrentPopup();
            }
            Ui::SameRow(Ui::Space::S2);
            if (ChipButton::Draw(L("Rename"), false, DialogParts::kButtonH))
            {
               sDialog.renaming = g.id;
               sDialog.focusRename = true;
               sDialog.deleting.clear();
               snprintf(sDialog.name, sizeof(sDialog.name), "%s", g.name.c_str());
            }
            Ui::SameRow(Ui::Space::S2);
            if (ChipButton::Draw(L("Delete"), false, DialogParts::kButtonH))
            {
               sDialog.deleting = g.id;
               sDialog.renaming.clear();
            }
         }
         ImGui::PopID();
      }
      if (changed)
         sDialog.groups = ListSavedGroups();
      if (DialogParts::Buttons({ L("Close") }) == 0 || (!escapeUsed && DialogParts::Cancelled()))
         ImGui::CloseCurrentPopup();
      DialogParts::End();
   }
}
}
