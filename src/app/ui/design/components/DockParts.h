// DockParts: the node dock's chrome. One flat surface (solid fill, one hairline border, no shadow or gloss) for the
// capsule, its list and the browser strip, the category tile in the capsule and the browser's node card.
#pragma once
#include <algorithm>
#include <string>
#include "app/AppShared.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiAnim.h"
#include "app/ui/design/UiType.h"
#include "app/ui/design/components/Thumb.h"
#include "core/CategoryColors.h"   // the theme's panel and border colours

namespace DockParts
{
   inline float Inset() { return tok::space_2 + tok::space_2; }

   inline void Surface(ImDrawList* dl, ImVec2 a, ImVec2 b, float r)
   {
      const CategoryColors::UiTheme& t = CategoryColors::CurrentUiTheme();
      dl->AddRectFilled(a, b, IM_COL32((int)(t.panelBg.r * 255.0f), (int)(t.panelBg.g * 255.0f), (int)(t.panelBg.b * 255.0f), 255), r);
      dl->AddRect(a, b, IM_COL32((int)(t.border.r * 255.0f), (int)(t.border.g * 255.0f), (int)(t.border.b * 255.0f), tok::node_dock_border_alpha), r, 0, tok::stroke_rule);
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

   // A box of a set size for a part that fills the width it is given (the search field).
   inline void BeginSlot(const char* id, float w, float h) { ImGui::BeginChild(id, ImVec2(w, h), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar); }
   inline void EndSlot() { EndChildSafe(); }

   // The browser's card row: one line that scrolls sideways by whole cards (mouse wheel too), so a card is never
   // cut in half. Only the visible ones are drawn. `toStart` rewinds it when the filter changes.
   inline int BeginCardRow(float height, float step, int count, int fit, bool toStart)
   {
      ImGui::SetNextWindowContentSize(ImVec2(std::max(1.0f, (float)count * step - tok::space_2), 0.0f));
      ImGui::BeginChild("##cards", ImVec2(0.0f, height), ImGuiChildFlags_None,
                        ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
      int first = (int)(ImGui::GetScrollX() / step + 0.5f);
      const float wheel = ImGui::GetIO().MouseWheel + ImGui::GetIO().MouseWheelH;
      if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && wheel != 0.0f)
         first += wheel > 0.0f ? -1 : 1;
      first = toStart ? 0 : std::clamp(first, 0, std::max(0, count - fit));
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))   // not while the scrollbar is being pulled
         ImGui::SetScrollX((float)first * step);
      return first;
   }
   inline void EndCardRow() { EndChildSafe(); }

   // The stored picture inside the card's picture area, never stretched. The whole node when that keeps it readable;
   // a very tall one is shown from its top (title and first controls) and fades out.
   inline void Picture(ImDrawList* dl, ImVec2 a, ImVec2 b, ImTextureID tex, int w, int h, ImU32 ground)
   {
      const float boxW = b.x - a.x, boxH = b.y - a.y;
      const float whole = std::min(boxW / (float)w, boxH / (float)h);
      if ((float)w * whole >= boxW * tok::node_dock_card_min_fill)
      {
         const ImVec2 size((float)w * whole, (float)h * whole);
         const ImVec2 at(a.x + (boxW - size.x) * 0.5f, a.y + (boxH - size.y) * 0.5f);
         Thumb::Add(dl, tex, at, ImVec2(at.x + size.x, at.y + size.y));
         return;
      }
      const float drawW = boxW * tok::node_dock_card_min_fill;
      const float x = a.x + (boxW - drawW) * 0.5f, drawH = drawW * (float)h / (float)w;
      Thumb::Add(dl, tex, ImVec2(x, a.y), ImVec2(x + drawW, b.y), ImVec2(0.0f, 0.0f), ImVec2(1.0f, std::min(1.0f, boxH / drawH)));
      const ImU32 clear = ground & ~IM_COL32_A_MASK;
      dl->AddRectFilledMultiColor(ImVec2(x, b.y - tok::node_dock_card_fade), ImVec2(x + drawW, b.y), clear, clear, ground, ground);
   }

   // `text` on at most two lines of `width`; the second ends in "..." when there is more.
   inline void TwoLines(const char* text, float width, std::string& first, std::string& second)
   {
      const auto wide = [](const std::string& s) { return ImGui::CalcTextSize(s.c_str()).x; };
      // The longest start of `s` that fits, cut at a space where there is one and never inside a character.
      const auto fits = [&wide, width](const std::string& s)
      {
         size_t best = 0, space = 0;
         for (size_t i = 1; i <= s.size(); i++)
         {
            if (i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80)
               continue;
            if (wide(s.substr(0, i)) > width)
               return space > 0 ? space : best;
            best = i;
            if (i == s.size() || s[i] == ' ')
               space = i;
         }
         return s.size();
      };
      std::string rest = text;
      std::replace(rest.begin(), rest.end(), '\n', ' ');
      const size_t cut = fits(rest);
      first = rest.substr(0, cut);
      rest.erase(0, cut);
      rest.erase(0, rest.find_first_not_of(' '));
      second = rest;
      if (wide(second) > width)
      {
         second = rest.substr(0, fits(rest + "..."));
         while (!second.empty() && wide(second + "...") > width)
         {
            do
               second.pop_back();
            while (!second.empty() && ((unsigned char)second.back() & 0xC0) == 0x80);
         }
         while (!second.empty() && (second.back() == ' ' || second.back() == ',' || second.back() == '.'))
            second.pop_back();
         second += "...";
      }
   }

   inline void Centred(ImDrawList* dl, float x, float width, float y, ImU32 col, const std::string& s)
   {
      dl->AddText(ImVec2(x + std::max(0.0f, (width - ImGui::CalcTextSize(s.c_str()).x) * 0.5f), y), col, s.c_str());
   }

   struct CardState
   {
      bool clicked = false;
      bool hovered = false;
      bool active = false;
   };

   // Height of the words under a card's picture: the name and two lines of description.
   inline float CardTextH() { return tok::row_h + 2.0f * UiType::Px(UiType::Size::Caption) + tok::space_2; }

   // One node: picture, name, two lines saying what it is for. Every card is the same size with each of those at the
   // same height. A plain neutral fill on hover, nothing else.
   inline CardState Card(const char* id, ImVec2 size, ImTextureID tex, int w, int h, const char* name, const char* about,
                         const char* icon)
   {
      const ImVec2 p = ImGui::GetCursorScreenPos();
      CardState st;
      ImGui::PushID(id);
      st.clicked = ImGui::InvisibleButton("##card", size);
      st.hovered = ImGui::IsItemHovered();
      st.active = ImGui::IsItemActive();
      ImGui::PopID();
      const CategoryColors::UiTheme& t = CategoryColors::CurrentUiTheme();
      const ImVec4 ink = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      const float wash = st.active ? tok::alpha_fill_press : (st.hovered ? tok::alpha_fill_on : tok::alpha_fill_hover);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 q(p.x + size.x, p.y + size.y);
      const ImU32 ground = ImGui::GetColorU32(ImVec4(t.panelBg.r + (ink.x - t.panelBg.r) * wash, t.panelBg.g + (ink.y - t.panelBg.g) * wash,
                                                     t.panelBg.b + (ink.z - t.panelBg.b) * wash, 1.0f));
      dl->AddRectFilled(p, q, ground, tok::radius_control);
      const ImVec2 a(p.x + tok::space_2, p.y + tok::space_2), b(q.x - tok::space_2, q.y - CardTextH() - tok::space_1);
      if (tex != 0 && w > 0)
         Picture(dl, a, b, tex, w, h, ground);
      else
         glyph::Draw(dl, ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), tok::icon_control,
                     ImGui::GetColorU32(ImVec4(ink.x, ink.y, ink.z, tok::alpha_head)), icon);
      float y = q.y - CardTextH();
      Centred(dl, p.x, size.x, y + tok::space_1, ImGui::GetColorU32(ImGuiCol_Text), name);
      y += tok::row_h;
      {
         const UiType::Scope small(UiType::Size::Caption);
         std::string one, two;
         TwoLines(about, size.x - Inset(), one, two);
         Centred(dl, p.x, size.x, y, ImGui::GetColorU32(ImGuiCol_TextDisabled), one);
         Centred(dl, p.x, size.x, y + ImGui::GetFontSize(), ImGui::GetColorU32(ImGuiCol_TextDisabled), two);
      }
      return st;
   }

   // The whole node, larger, above the strip while a card is hovered (and under the pointer while it is dragged).
   inline void Enlarged(ImVec2 anchor, ImVec2 maxSize, ImTextureID tex, int w, int h, float pixelScale)
   {
      const float k = std::min({ maxSize.x / (float)w, maxSize.y / (float)h, 1.0f / pixelScale });
      const ImVec2 size((float)w * k, (float)h * k);
      const ImVec2 a(anchor.x - size.x * 0.5f, anchor.y - size.y);
      ImDrawList* dl = ImGui::GetForegroundDrawList();
      Surface(dl, ImVec2(a.x - tok::space_2, a.y - tok::space_2), ImVec2(a.x + size.x + tok::space_2, a.y + size.y + tok::space_2), tok::radius_container);
      Thumb::Add(dl, tex, a, ImVec2(a.x + size.x, a.y + size.y));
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
