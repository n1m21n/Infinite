// DockParts: the node dock's chrome. One glass surface (soft shadow, tinted see-through fill, a light sheen on the
// upper half and a bright rim) for the capsule and its list, and the category tile that sits in the capsule.
#pragma once
#include <algorithm>
#include "app/AppShared.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiAnim.h"
#include "core/CategoryColors.h"   // the theme's panel and border colours

namespace DockParts
{
   // `sheen` is for the capsule; on a tall sheet a half-height highlight reads as a seam, so the list goes without.
   inline void Glass(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, bool shine = true)
   {
      const CategoryColors::UiTheme& t = CategoryColors::CurrentUiTheme();
      const bool light = CategoryColors::IsThemeLight();
      const int rings = (int)tok::node_dock_shadow_rings;
      for (int i = rings; i >= 1; --i)
         dl->AddRectFilled(ImVec2(a.x - i, a.y - i + tok::space_1), ImVec2(b.x + i, b.y + i + tok::space_1),
                           IM_COL32(0, 0, 0, light ? tok::node_dock_shadow_alpha_light : tok::node_dock_shadow_alpha), r + i);
      dl->AddRectFilled(a, b, IM_COL32((int)(t.panelBg.r * 255.0f), (int)(t.panelBg.g * 255.0f), (int)(t.panelBg.b * 255.0f), tok::node_dock_fill_alpha), r);
      const int sheen = light ? tok::node_dock_sheen_alpha_light : tok::node_dock_sheen_alpha_dark;
      if (shine)
      dl->AddRectFilled(ImVec2(a.x + tok::space_0_5, a.y + tok::space_0_5),
                        ImVec2(b.x - tok::space_0_5, a.y + (b.y - a.y) * tok::node_dock_sheen_h_ratio),
                        IM_COL32(tok::node_dock_highlight_white, tok::node_dock_highlight_white, tok::node_dock_highlight_white, sheen), std::max(0.0f, r - tok::space_0_5), ImDrawFlags_RoundCornersTop);
      dl->AddRect(a, b, IM_COL32((int)(t.border.r * 255.0f), (int)(t.border.g * 255.0f), (int)(t.border.b * 255.0f), tok::node_dock_border_alpha), r, 0, tok::stroke_rule);
      dl->AddRect(ImVec2(a.x + tok::space_0_25, a.y + tok::space_0_25), ImVec2(b.x - tok::space_0_25, b.y - tok::space_0_25),
                  IM_COL32(tok::node_dock_highlight_white, tok::node_dock_highlight_white, tok::node_dock_highlight_white, light ? tok::node_dock_rim_alpha_light : tok::node_dock_rim_alpha_dark), std::max(0.0f, r - tok::space_0_25), 0, tok::stroke_rule);
   }

   // The list's keys and focus, kept in the kit with the rest of the dock's behaviour.
   inline void TakeFocus() { ImGui::SetNextWindowFocus(); }             // before the list's window begins
   inline void TakeKeyboard() { ImGui::SetKeyboardFocusHere(); }        // before the filter box
   inline bool Submitted() { return ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter); }
   // Esc, or a press of either button that is neither in the list nor on the capsule.
   inline bool Dismissed(bool insideList, ImVec2 dockMin, ImVec2 dockMax)
   {
      if (ImGui::IsKeyPressed(ImGuiKey_Escape))
         return true;
      const ImVec2 m = ImGui::GetMousePos();
      const bool onDock = m.x >= dockMin.x && m.x <= dockMax.x && m.y >= dockMin.y && m.y <= dockMax.y;
      return (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) && !insideList && !onDock;
   }

   struct TileState
   {
      bool clicked = false;
      bool hovered = false;
   };

   // One group button: a plain glyph in the text colour, with a soft neutral circle on hover or while its list is
   // open. No category colours and no dots (owner: keep it clean). Takes the cursor and advances it like any item.
   inline TileState Tile(const char* id, const char* icon, bool open)
   {
      const float s = tok::node_dock_tile;
      const ImVec2 p = ImGui::GetCursorScreenPos();
      TileState st;
      ImGui::PushID(id);
      st.clicked = ImGui::InvisibleButton("##tile", ImVec2(s, s));
      st.hovered = ImGui::IsItemHovered();
      const ImGuiID aid = ImGui::GetItemID();
      const bool down = ImGui::IsItemActive();
      ImGui::PopID();
      const float hv = UiAnim::Hover(aid, st.hovered, tok::motion_hover_in, tok::motion_hover_out);
      ImVec4 ink = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const float wash = down ? tok::alpha_fill_press : (open ? tok::alpha_fill_on : tok::alpha_fill_hover * hv);
      if (wash > 0.001f)
         dl->AddRectFilled(p, ImVec2(p.x + s, p.y + s), ImGui::GetColorU32(ImVec4(ink.x, ink.y, ink.z, wash)), s * 0.5f);
      ink.w = open || st.hovered ? 1.0f : tok::alpha_head;
      glyph::Draw(dl, ImVec2(p.x + s * 0.5f, p.y + s * 0.5f), tok::icon_control, ImGui::GetColorU32(ink), icon);
      return st;
   }
}
