// The node dock: category buttons at the bottom left of the canvas. With node previews on (the default) they open a
// strip of node cards across the bottom: scroll it, search it, filter it with the buttons, click a card to add the
// node or drag it where it should go. With previews off they open a plain list. An extra way in beside search and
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

      int AllGroup() { return (int)DockGroups().size(); }   // the "All" button, only with previews on
      bool Shown(int group) { return group == AllGroup() ? gNodeDockPreviews : (gNodeDockGroups & (1 << group)) != 0; }

      int ShownCount()
      {
         int n = 0;
         for (int i = 0; i <= AllGroup(); i++)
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

      // ---------------------------------------------------------------- the preview strip

      std::string sDrag, sDragCategory;   // the card being dragged to the canvas
      std::string sHover;
      double sHoverSince = 0.0;
      std::string sShownQuery;
      int sShownCards = -2;               // the group the row was last scrolled for

      // Experiments stay out of the strip.
      bool InBrowser(const std::string& name)
      {
         return IsUserSpawnable(name) && name.rfind("Brain ", 0) != 0 && name.find("Watch") == std::string::npos;
      }

      std::vector<Item> BrowserItems(int open, const std::string& query)
      {
         std::vector<Item> out;
         for (int g = 0; g < AllGroup(); g++)
         {
            if (open != AllGroup() ? g != open : !Shown(g))
               continue;
            for (const char* category : DockGroups()[(size_t)g].categories)
            {
               const size_t from = out.size();
               for (const std::string& name : NodeFactory::Instance().GetNodesInCategory(category))
                  if (InBrowser(name) && (query.empty() || NodeSearchMatches(NodeSearchHaystack(name, category), query)))
                     out.push_back({ name, category });
               std::sort(out.begin() + (std::ptrdiff_t)from, out.end(),
                         [](const Item& a, const Item& b) { return ILess(DisplayName(a.name), DisplayName(b.name)); });
            }
         }
         // Name matches first when searching, favourites first otherwise.
         std::stable_partition(out.begin(), out.end(), [&query](const Item& i)
         { return query.empty() ? gBrowserFavorites.IsFavoriteModule(i.name) : NameHas(i.name, query); });
         return out;
      }

      float CardH()
      {
         return std::clamp(gGraphScreenSize.y * tok::node_dock_browser_h_ratio, tok::node_dock_card_h_min, tok::node_dock_card_h_max);
      }
      float BrowserH() { return LibraryParts::kFieldH + CardH() + tok::space_3_5 + Both(tok::space_2) + tok::space_2; }

      void DrawBrowser(const ImVec2& dockTL, bool justOpened)
      {
         const float pad = tok::space_3_5;
         const float w = gGraphScreenSize.x - Both(pad);
         const float h = BrowserH();
         const ImVec2 origin(dockTL.x, dockTL.y - tok::space_2 - h);
         if (origin.y < gGraphScreenTL.y)
            return;
         std::string query = sFilter;
         std::transform(query.begin(), query.end(), query.begin(), ::tolower);
         NodePreviewsEnsure();

         const bool focus = justOpened || sRefocus;
         sRefocus = false;
         if (focus)
            DockParts::TakeFocus();
         const float bleed = tok::space_1;
         if (!PanelFrame::BeginOverlay("##node_browser", ImVec2(origin.x - bleed, origin.y - bleed), ImVec2(w + Both(bleed), h + bleed + tok::space_1)))
            return;
         DockParts::Surface(ImGui::GetWindowDrawList(), origin, ImVec2(origin.x + w, origin.y + h), tok::radius_dialog);
         const ImVec2 m = ImGui::GetMousePos();
         const bool inside = m.x >= origin.x && m.x <= origin.x + w && m.y >= origin.y && m.y <= origin.y + h;

         const std::vector<Item> items = BrowserItems(sOpen, query);
         ImGui::SetCursorScreenPos(ImVec2(origin.x + tok::space_2, origin.y + tok::space_2));
         std::string picked, pickedCategory, hovered;
         float hoverX = 0.0f;
         {
            PanelFrame::BeginRail("##node_browser_body", ImVec2(w - Both(tok::space_2), h - Both(tok::space_2)));
            if (focus)
               DockParts::TakeKeyboard();
            const std::string hint = sOpen == AllGroup() ? std::string(T("Search all nodes"))
                                                         : std::string(T("Search")) + " " + T(DockGroups()[(size_t)sOpen].name);
            const float searchW = std::min(Both(tok::node_dock_list_col_w), Ui::AvailW());
            Ui::CentreNext((Ui::AvailW() - searchW) * 0.5f);   // centred over the row
            DockParts::BeginSlot("##node_browser_search", searchW, LibraryParts::kFieldH);
            LibraryParts::SearchField("##node_browser_filter", hint.c_str(), sFilter, sizeof(sFilter));
            if (sFilter[0] != '\0' && DockParts::Submitted() && !items.empty())
            {
               picked = items.front().name;
               pickedCategory = items.front().category;
            }
            DockParts::EndSlot();

            // The cards share the row's width exactly, so the first and last sit the same distance from the edges.
            const float rowW = Ui::AvailW();
            const int fit = std::max(1, (int)((rowW + tok::space_2) / (tok::node_dock_card_w + tok::space_2)));
            const float cardW = (rowW + tok::space_2) / (float)fit - tok::space_2, step = cardW + tok::space_2;
            const bool rewind = sShownCards != sOpen || sShownQuery != query;
            sShownCards = sOpen;
            sShownQuery = query;
            const float cardH = CardH();
            const int first = DockParts::BeginCardRow(cardH + tok::space_3_5, step, (int)items.size(), fit, rewind);
            if (items.empty())
               EmptyState::DrawInWindow(T("No matches"));
            const int last = std::min((int)items.size(), first + fit + 1);
            const ImVec2 rowAt = ImGui::GetCursorScreenPos();   // scrolls with the row
            // Fewer cards than fit sit in the middle.
            const float lead = (int)items.size() < fit ? (float)(fit - (int)items.size()) * step * 0.5f : 0.0f;
            for (int i = first; i < last; i++)
            {
               const Item& item = items[(size_t)i];
               ImGui::SetCursorScreenPos(ImVec2(rowAt.x + lead + (float)i * step, rowAt.y));
               const float cardX = ImGui::GetCursorScreenPos().x;
               const NodePreview pic = NodePreviewFor(item.name);
               const std::string full = DisplayName(item.name);
               const std::string label = TruncateWithEllipsis(full, cardW - Both(tok::space_1));
               const DockParts::CardState card = DockParts::Card(item.name.c_str(), ImVec2(cardW, cardH), pic.texture, pic.w, pic.h, label.c_str(),
                                                                 HelpT(NodeHelpTextFor(item.name, item.category)), DockGroups()[0].icon);
               if (card.hovered)
               {
                  hovered = item.name;
                  hoverX = cardX + cardW * 0.5f;
               }
               if (card.active && sDrag.empty() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
               {
                  sDrag = item.name;
                  sDragCategory = item.category;
               }
               if (card.clicked && sDrag.empty())
               {
                  picked = item.name;
                  pickedCategory = item.category;
               }
            }
            DockParts::EndCardRow();
            PanelFrame::EndRail();
         }
         PanelFrame::EndOverlay();

         // The hovered node, whole, above the strip; or the dragged one under the pointer.
         if (hovered != sHover)
         {
            sHover = hovered;
            sHoverSince = ImGui::GetTime();
         }
         const float pixelScale = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x);
         if (!sDrag.empty())
         {
            const NodePreview pic = NodePreviewFor(sDrag);
            if (pic.texture != 0)
               DockParts::Enlarged(ImVec2(m.x, m.y + tok::node_dock_card_h_min * 0.5f),
                                   ImVec2(tok::node_dock_card_w, tok::node_dock_card_h_min), pic.texture, pic.w, pic.h, pixelScale);
            else
               Tip::Show("%s", DisplayName(sDrag).c_str());
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
               if (!inside)
               {
                  const ImVec2 at = ed::ScreenToCanvas(m);
                  if (SpawnNode(sDrag, sDragCategory, at.x, at.y) != nullptr)
                     gPatchDirty = true;
               }
               sDrag.clear();
            }
         }
         else if (!sHover.empty() && ImGui::GetTime() - sHoverSince > tok::node_dock_enlarge_after_s)
         {
            const NodePreview pic = NodePreviewFor(sHover);
            const float room = origin.y - gGraphScreenTL.y - Both(tok::space_3_5);
            if (pic.texture != 0 && room > tok::node_dock_card_h_min)
               DockParts::Enlarged(ImVec2(std::clamp(hoverX, origin.x + tok::node_dock_enlarged_w * 0.5f, origin.x + w - tok::node_dock_enlarged_w * 0.5f),
                                          origin.y - tok::space_3_5),
                                   ImVec2(tok::node_dock_enlarged_w, room), pic.texture, pic.w, pic.h, pixelScale);
         }

         if (!picked.empty())
         {
            const ImVec2 pos = FindFreeSpawnPosition(gViewCenterCanvas);
            if (SpawnNode(picked, pickedCategory, pos.x, pos.y) != nullptr)
               gPatchDirty = true;
         }
         if (!justOpened && sDrag.empty() && DockParts::Dismissed(inside, dockTL, ImVec2(dockTL.x + CapsuleW(), dockTL.y + CapsuleH())))
            sOpen = -1;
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
         const float bleed = tok::space_1;
         if (!PanelFrame::BeginOverlay("##node_dock_list", ImVec2(origin.x - bleed, origin.y - bleed), ImVec2(w + Both(bleed), h + bleed + tok::space_2)))
            return;
         DockParts::Surface(ImGui::GetWindowDrawList(), origin, ImVec2(origin.x + w, origin.y + h), tok::radius_dialog);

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
      if (!gNodeDockEnabled || !Fits())
         return 0.0f;
      return CapsuleH() + tok::space_2 + (gNodeDockPreviews && sOpen >= 0 ? BrowserH() + tok::space_2 : 0.0f);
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
      const float bleed = tok::space_1;
      if (!PanelFrame::BeginOverlay("##node_dock", ImVec2(tl.x - bleed, tl.y - bleed), ImVec2(CapsuleW() + Both(bleed), CapsuleH() + Both(bleed))))
         return;
      DockParts::Surface(ImGui::GetWindowDrawList(), tl, ImVec2(tl.x + CapsuleW(), tl.y + CapsuleH()), CapsuleH() * 0.5f);

      static const DockGroup kAll = { "All", IconsInfinite::GridDots, "Every node", {} };
      const std::vector<DockGroup>& groups = DockGroups();
      int slot = 0;
      for (int k = 0; k <= AllGroup(); k++)
      {
         const int i = k == 0 ? AllGroup() : k - 1;   // "All" first
         if (!Shown(i))
            continue;
         const DockGroup& g = i == AllGroup() ? kAll : groups[(size_t)i];
         ImGui::SetCursorScreenPos(ImVec2(tl.x + tok::space_1 + (float)slot++ * tok::node_dock_tile, tl.y + tok::space_1));
         const DockParts::TileState st = DockParts::Tile(g.name, g.icon, sOpen == i);
         if (st.clicked)
         {
            sOpen = sOpen == i && sHoverOpened != i ? -1 : i;
            sHoverOpened = -1;
            sRefocus = sOpen >= 0;
         }
         else if (st.hovered && sOpen >= 0 && sOpen != i && !gNodeDockPreviews)
            sOpen = sHoverOpened = i;   // with a list open, moving along the buttons switches lists, as along a menu bar
         if (st.hovered && sOpen < 0)
         {
            // Above the capsule, so it never covers the button beside the one under the pointer.
            ImGui::SetNextWindowPos(ImVec2(tl.x, tl.y - tok::space_2), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
            Tip::Show("%s: %s", T(g.name), T(g.hint));
         }
      }
      PanelFrame::EndOverlay();

      const bool justOpened = sOpen >= 0 && sOpen != sShown && (!gNodeDockPreviews || sShown < 0);
      if (justOpened)
         sFilter[0] = '\0';
      if (sOpen < 0)
         sDrag.clear();
      sShown = sOpen;
      if (sOpen >= 0)
      {
         if (gNodeDockPreviews)
            DrawBrowser(tl, justOpened);
         else
            DrawList(tl, justOpened);
         if (sOpen < 0)
            sShown = -1;
      }
   }
}
