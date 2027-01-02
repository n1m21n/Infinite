// The node dock: five category buttons at the bottom left of the canvas. A click opens that category's nodes in a
// list (with a filter box); a click on a node adds it to the middle of the view. An extra way in beside search and
// the Library, not a replacement for either.
#include "app/ui/design/components/DockParts.h"
#include "app/ui/design/components/EmptyState.h"
#include "app/ui/design/components/LibraryParts.h"
#include "app/ui/design/components/ListRow.h"
#include "app/ui/design/components/PanelFrame.h"
#include "app/ui/design/components/Tip.h"
#include "app/AppShared.h"
#include "core/NodeFactory.h"

namespace app
{
   namespace
   {
      struct DockGroup
      {
         const char* name;
         const char* icon;
         const char* hint;
         std::vector<const char*> categories;
      };

      const std::vector<DockGroup>& DockGroups()
      {
         static const std::vector<DockGroup> kGroups = {
            { "Image", IconsInfinite::GroupImage, "Sources, compositing and effects", { "Source", "Compositing", "Effects" } },
            { "3D", IconsInfinite::Family3d, "Shapes, scenes and shaders", { "3D", "Shader" } },
            { "Audio", IconsInfinite::FamilyNotes, "Notes, synths and audio effects", { "Notes", "Synths", "AudioEffects" } },
            { "Control", IconsInfinite::FamilyUtility, "Modulators, prediction and macros", { "Modulators", "Prediction", "Macros" } },
            { "Utility", IconsInfinite::GroupUtility, "Outputs and tools", { "Utility" } },
         };
         return kGroups;
      }

      int sOpen = -1;          // the group whose list is showing
      int sShown = -1;         // the group the filter text belongs to
      char sFilter[64] = "";
      bool sRefocus = false;   // a button click took the keyboard from a list that stays open
      int sHoverOpened = -1;   // the list the pointer just slid onto: a click there keeps it, not closes it

      constexpr float Both(float inset) { return inset + inset; }   // an inset on both sides

      bool Shown(int group) { return (gNodeDockGroups & (1 << group)) != 0; }

      int ShownCount()
      {
         int n = 0;
         for (int i = 0; i < (int)DockGroups().size(); i++)
            n += Shown(i) ? 1 : 0;
         return n;
      }

      float CapsuleW()
      {
         return (float)ShownCount() * tok::node_dock_tile + Both(tok::space_1);
      }
      float CapsuleH() { return tok::node_dock_tile + Both(tok::space_1); }

      bool Fits()
      {
         return ShownCount() > 0 && gGraphScreenSize.x >= CapsuleW() + Both(tok::space_3_5) && gGraphScreenSize.y >= CapsuleH() + Both(tok::space_3_5);
      }

      void Spawn(const std::string& name, const std::string& category)
      {
         const ImVec2 pos = FindFreeSpawnPosition(gViewCenterCanvas);
         if (SpawnNode(name, category, pos.x, pos.y) != nullptr)
            gPatchDirty = true;
         if (!ImGui::GetIO().KeyShift)
            sOpen = -1;
      }

      struct Item
      {
         std::string name, category;
      };

      struct Section
      {
         std::string title;
         std::vector<Item> items;
      };

      bool NameHas(const std::string& name, const std::string& query)
      {
         std::string s = DisplayName(name);
         std::transform(s.begin(), s.end(), s.begin(), ::tolower);
         return s.find(query) != std::string::npos;
      }

      std::vector<Section> SectionsOf(const DockGroup& g, const std::string& query)
      {
         std::vector<Section> out;
         Section favourites { T("Favourites"), {} };
         for (const char* category : g.categories)
         {
            Section sec { DisplayName(category), {} };
            for (const std::string& name : NodeFactory::Instance().GetNodesInCategory(category))
            {
               if (!IsUserSpawnable(name))
                  continue;
               if (!query.empty() && !NodeSearchMatches(NodeSearchHaystack(name, category), query))
                  continue;
               sec.items.push_back({ name, category });
               if (query.empty() && gBrowserFavorites.IsFavoriteModule(name))
                  favourites.items.push_back({ name, category });
            }
            std::sort(sec.items.begin(), sec.items.end(),
                      [&query](const Item& a, const Item& b)
                      {
                         // Names that contain the filter come before those that only match by keyword.
                         const bool an = !query.empty() && NameHas(a.name, query), bn = !query.empty() && NameHas(b.name, query);
                         return an != bn ? an : ILess(DisplayName(a.name), DisplayName(b.name));
                      });
            if (!sec.items.empty())
               out.push_back(std::move(sec));
         }
         if (!favourites.items.empty())
            out.insert(out.begin(), std::move(favourites));
         return out;
      }

      void DrawList(const ImVec2& dockTL, bool justOpened)
      {
         const DockGroup& g = DockGroups()[(size_t)sOpen];
         std::string query = sFilter;
         std::transform(query.begin(), query.end(), query.begin(), ::tolower);

         size_t total = 0;
         for (const char* category : g.categories)
            for (const std::string& name : NodeFactory::Instance().GetNodesInCategory(category))
               total += IsUserSpawnable(name) ? 1 : 0;

         // Columns follow the size of the group, then give way to a narrow canvas.
         const float pad = tok::space_3_5;
         const float maxW = gGraphScreenSize.x - Both(pad);
         int cols = total > 40 ? 3 : (total > 14 ? 2 : 1);
         while (cols > 1 && cols * tok::node_dock_list_col_w + Both(tok::space_2) > maxW)
            cols--;
         const float w = std::min(maxW, std::max(CapsuleW(), cols * tok::node_dock_list_col_w + Both(tok::space_2)));

         const std::vector<Section> sections = SectionsOf(g, query);
         // Height from the unfiltered list, so typing never makes the sheet jump about.
         float rowsH = 0.0f;
         for (const Section& s : SectionsOf(g, std::string()))
            rowsH += tok::row_h + tok::space_3 + (float)((s.items.size() + (size_t)cols - 1) / (size_t)cols) * tok::row_h;
         const float headH = LibraryParts::kFieldH + Both(tok::space_2) + tok::space_2;
         const float room = dockTL.y - tok::space_2 - gGraphScreenTL.y - pad;
         const float h = std::min({ headH + rowsH + tok::space_2, tok::node_dock_list_max_h, room });
         if (h < headH + tok::row_h)
            return;

         const ImVec2 origin(dockTL.x, dockTL.y - tok::space_2 - h);
         const bool focus = justOpened || sRefocus;
         sRefocus = false;
         if (focus)
            DockParts::TakeFocus();
         const float bleed = tok::node_dock_shadow_rings + tok::space_1;
         if (!PanelFrame::BeginOverlay("##node_dock_list", ImVec2(origin.x - bleed, origin.y - bleed), ImVec2(w + Both(bleed), h + bleed + tok::space_2)))
            return;
         DockParts::Glass(ImGui::GetWindowDrawList(), origin, ImVec2(origin.x + w, origin.y + h), tok::radius_dialog, false);

         ImGui::SetCursorScreenPos(ImVec2(origin.x + tok::space_2, origin.y + tok::space_2));
         ImGui::BeginGroup();
         {
            PanelFrame::BeginRail("##node_dock_head", ImVec2(w - Both(tok::space_2), h - Both(tok::space_2)));
            if (focus)
               DockParts::TakeKeyboard();
            const std::string hint = std::string(T("Search")) + " " + T(g.name);
            LibraryParts::SearchField("##node_dock_filter", hint.c_str(), sFilter, sizeof(sFilter));
            // Enter in the filter box adds the first match.
            const bool enter = sFilter[0] != '\0' && DockParts::Submitted();

            LibraryParts::BeginWell("##node_dock_rows");
            if (sections.empty())
               EmptyState::DrawInWindow(T("No matches"));
            bool first = true;
            std::string pickedName, pickedCategory;
            if (enter && !sections.empty())
            {
               const Item* best = &sections.front().items.front();
               for (const Section& s : sections)
                  if (NameHas(s.items.front().name, query))   // name matches sort first in each section
                  {
                     best = &s.items.front();
                     break;
                  }
               pickedName = best->name;
               pickedCategory = best->category;
            }
            for (const Section& s : sections)
            {
               if (sections.size() > 1 || s.title != DisplayName(g.name))
                  LibraryParts::SectionHeader(s.title.c_str(), -1, first);   // a lone section repeating the group's name is left out
               first = false;
               ImGui::PushID(s.title.c_str());
               if (ListRow::BeginTable("##grid", cols, ImGuiTableFlags_SizingStretchSame))
               {
                  // Down each column, then across, so the alphabet reads top to bottom.
                  const int n = (int)s.items.size();
                  const int rows = (n + cols - 1) / cols;
                  for (int r = 0; r < rows; r++)
                  {
                     ImGui::TableNextRow();
                     for (int c = 0; c < cols; c++)
                     {
                        const int i = c * rows + r;
                        if (i >= n)
                           continue;
                        ImGui::TableSetColumnIndex(c);
                        const Item& item = s.items[(size_t)i];
                        const std::string full = DisplayName(item.name);
                        const std::string label = TruncateWithEllipsis(full, std::max(tok::space_3, Ui::AvailW() - tok::stage_side_panels_span));
                        ImGui::PushID(item.name.c_str());
                        const LibraryParts::RowResult row = LibraryParts::Row("row", label, nullptr, gBrowserFavorites.IsFavoriteModule(item.name));
                        if (row.clicked)
                        {
                           pickedName = item.name;
                           pickedCategory = item.category;
                        }
                        if (row.hovered && label != full)
                           Tip::Show("%s", full.c_str());
                        ImGui::PopID();
                     }
                  }
                  ImGui::EndTable();
               }
               ImGui::PopID();
            }
            EndChildSafe();
            PanelFrame::EndRail();
            if (!pickedName.empty())
               Spawn(pickedName, pickedCategory);
         }
         ImGui::EndGroup();

         // A click anywhere else, or Esc, puts the list away.
         const bool inside = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
         PanelFrame::EndOverlay();
         if (!justOpened && DockParts::Dismissed(inside, dockTL, ImVec2(dockTL.x + CapsuleW(), dockTL.y + CapsuleH())))
            sOpen = -1;
      }
   }

   float NodeDockLift()
   {
      return gNodeDockEnabled && Fits() ? CapsuleH() + tok::space_2 : 0.0f;
   }

   int NodeDockGroupCount() { return (int)DockGroups().size(); }
   const char* NodeDockGroupName(int group) { return DockGroups()[(size_t)group].name; }

   // Drawn inside the ed::Suspend() block, like the minimap.
   void DrawNodeDock()
   {
      if (sOpen >= 0 && !Shown(sOpen))
         sOpen = -1;
      if (!gNodeDockEnabled || !Fits())
      {
         sOpen = -1;
         return;
      }
      const float pad = tok::space_3_5;
      const ImVec2 tl(gGraphScreenTL.x + pad, gGraphScreenTL.y + gGraphScreenSize.y - CapsuleH() - pad);
      const float bleed = tok::node_dock_shadow_rings + tok::space_1;
      if (!PanelFrame::BeginOverlay("##node_dock", ImVec2(tl.x - bleed, tl.y - bleed), ImVec2(CapsuleW() + Both(bleed), CapsuleH() + Both(bleed))))
         return;
      DockParts::Glass(ImGui::GetWindowDrawList(), tl, ImVec2(tl.x + CapsuleW(), tl.y + CapsuleH()), CapsuleH() * 0.5f);

      const std::vector<DockGroup>& groups = DockGroups();
      int slot = 0;
      for (int i = 0; i < (int)groups.size(); i++)
      {
         if (!Shown(i))
            continue;
         const DockGroup& g = groups[(size_t)i];
         ImGui::SetCursorScreenPos(ImVec2(tl.x + tok::space_1 + (float)slot++ * tok::node_dock_tile, tl.y + tok::space_1));
         const DockParts::TileState st = DockParts::Tile(g.name, g.icon, sOpen == i);
         if (st.clicked)
         {
            sOpen = sOpen == i && sHoverOpened != i ? -1 : i;
            sHoverOpened = -1;
            sRefocus = sOpen >= 0;
         }
         else if (st.hovered && sOpen >= 0 && sOpen != i)
            sOpen = sHoverOpened = i;   // with a list open, moving along the buttons switches lists, as along a menu bar
         if (st.hovered && sOpen < 0)
         {
            // Above the capsule, so it never covers the button beside the one under the pointer.
            ImGui::SetNextWindowPos(ImVec2(tl.x, tl.y - tok::space_2), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
            Tip::Show("%s: %s", T(g.name), T(g.hint));
         }
      }
      PanelFrame::EndOverlay();

      const bool justOpened = sOpen >= 0 && sOpen != sShown;
      if (justOpened)
         sFilter[0] = '\0';
      sShown = sOpen;
      if (sOpen >= 0)
      {
         DrawList(tl, justOpened);
         if (sOpen < 0)
            sShown = -1;
      }
   }
}
