// LayerParts: the drawn look of the 2D View's layer list and option bar - the row fill, the colour label, the group
// disclosure, the clip arrow, thumbnail rings, the mask well and its "off" cross, a section hairline, and the
// align / distribute marks that have no glyph. Interaction stays in View2DLayers; these only paint.
// B3 of docs/plans/one-kit: chrome lives in the kit.
#pragma once
#include "app/AppShared.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/Tokens.gen.h"
#include "imgui.h"

namespace LayerParts
{
   // Selected row: full header colour on the active layer, a lighter wash on the other selected ones.
   inline void RowFill(ImDrawList* dl, ImVec2 a, ImVec2 b, bool active)
   {
      dl->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_Header, active ? 1.0f : tok::view2d_layer_rows_color_alpha_mul), tok::view2d_layer_rows_radius);
   }
   // A hovered menu-like row (the tool picker).
   inline void RowHover(ImDrawList* dl, ImVec2 a, ImVec2 b) { dl->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_HeaderHovered), tok::radius_control); }
   // The layer's colour label: a thin stripe down the row's left edge.
   inline void LabelStripe(ImDrawList* dl, ImVec2 rowTL, float rowH, ImU32 col)
   {
      dl->AddRectFilled(ImVec2(rowTL.x, rowTL.y + tok::space_0_75), ImVec2(rowTL.x + tok::space_0_75, rowTL.y + rowH - tok::space_0_75), col);
   }
   // A group's open / closed triangle, centred on `c`.
   inline void Disclosure(ImDrawList* dl, ImVec2 c, bool open)
   {
      const ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);
      if (open)
         dl->AddTriangleFilled(ImVec2(c.x - tok::space_1, c.y - tok::space_0_5), ImVec2(c.x + tok::space_1, c.y - tok::space_0_5), ImVec2(c.x, c.y + tok::space_0_75), col);
      else
         dl->AddTriangleFilled(ImVec2(c.x - tok::space_0_5, c.y - tok::space_1), ImVec2(c.x + tok::space_0_75, c.y), ImVec2(c.x - tok::space_0_5, c.y + tok::space_1), col);
   }
   // The bent arrow at `x` that points down at the layer a clipped layer is clipped to.
   inline void ClipArrow(ImDrawList* dl, float x, float rowTop, float rowH)
   {
      const ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);
      const float bottom = rowTop + rowH - tok::space_1_5;
      dl->AddLine(ImVec2(x, rowTop + tok::space_1_25), ImVec2(x, bottom), col, tok::view2d_layer_rows_stroke);
      dl->AddLine(ImVec2(x, bottom), ImVec2(x + tok::space_1_5, bottom), col, tok::view2d_layer_rows_stroke);
   }
   // The ring round the thumbnail that edits will go to.
   inline void TargetRing(ImDrawList* dl, ImVec2 a, ImVec2 b) { dl->AddRect(a, b, ImGui::GetColorU32(ImGuiCol_Text), tok::radius_cell); }
   // A mask thumbnail's ground, and the red cross over a mask that is switched off.
   inline void MaskWell(ImDrawList* dl, ImVec2 a, ImVec2 b) { dl->AddRectFilled(a, b, tok::U32(tok::backdrop_base, app::IsThemeLight()), tok::radius_cell); }
   inline void MaskOff(ImDrawList* dl, ImVec2 a, ImVec2 b)
   {
      const float i = tok::space_0_75;
      dl->AddLine(ImVec2(a.x + i, a.y + i), ImVec2(b.x - i, b.y - i), tok::U32(tok::record), tok::view2d_line_stroke_md);
      dl->AddLine(ImVec2(b.x - i, a.y + i), ImVec2(a.x + i, b.y - i), tok::U32(tok::record), tok::view2d_line_stroke_md);
   }
   // A hairline between tool sections, centred at `y`.
   inline void SectionRule(ImDrawList* dl, float x0, float x1, float y)
   {
      dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), ImGui::GetColorU32(ImGuiCol_Separator), tok::view2d_tool_strip_stroke);
   }

   // Align mark `i` (0-2 left/centre/right, 3-5 top/middle/bottom): a bar for the edge and two blocks lined up on it,
   // drawn to the icon set's ink so it matches the glyph icons beside it. `c` is the chip centre.
   inline void AlignMark(ImDrawList* dl, ImVec2 c, int i, ImU32 col)
   {
      const float k = tok::view2d_k_ratio * tok::icon_control / tok::view2d_tick_cross_scale;
      const int side = i % 3;
      if (i < 3)
      {
         const float x = side == 0 ? c.x - tok::view2d_context_bar_items_scale * k : side == 1 ? c.x : c.x + tok::view2d_context_bar_items_scale * k;
         dl->AddLine(ImVec2(x, c.y - tok::view2d_context_bar_items_ratio * k), ImVec2(x, c.y + tok::view2d_context_bar_items_ratio * k), col, tok::view2d_context_bar_items_stroke);
         const float w1 = 10 * k, w2 = 6 * k;
         const float s1 = side == 0 ? x : side == 1 ? x - w1 / 2 : x - w1, s2 = side == 0 ? x : side == 1 ? x - w2 / 2 : x - w2;
         dl->AddRectFilled(ImVec2(s1, c.y - tok::view2d_fill_y * k), ImVec2(s1 + w1, c.y - 1 * k), col);
         dl->AddRectFilled(ImVec2(s2, c.y + 1 * k), ImVec2(s2 + w2, c.y + tok::view2d_fill_y * k), col);
      }
      else
      {
         const float y = side == 0 ? c.y - tok::view2d_else_scale_sm * k : side == 1 ? c.y : c.y + tok::view2d_else_scale_sm * k;
         dl->AddLine(ImVec2(c.x - tok::view2d_context_bar_items_ratio * k, y), ImVec2(c.x + tok::view2d_context_bar_items_ratio * k, y), col, tok::view2d_context_bar_items_stroke);
         const float h1 = 10 * k, h2 = 6 * k;
         const float s1 = side == 0 ? y : side == 1 ? y - h1 / 2 : y - h1, s2 = side == 0 ? y : side == 1 ? y - h2 / 2 : y - h2;
         dl->AddRectFilled(ImVec2(c.x - tok::view2d_fill_y * k, s1), ImVec2(c.x - 1 * k, s1 + h1), col);
         dl->AddRectFilled(ImVec2(c.x + 1 * k, s2), ImVec2(c.x + tok::view2d_fill_y * k, s2 + h2), col);
      }
   }
   // Distribute mark: three bars evenly spaced across (`vertical` false) or down.
   inline void DistributeMark(ImDrawList* dl, ImVec2 c, bool vertical, ImU32 col)
   {
      const float ks = tok::view2d_ks_ratio * tok::icon_control / tok::view2d_ks_scale;
      for (int k = -1; k <= 1; k++)
      {
         const float o = k * 5.5f * ks, len = (k == 0 ? 4.0f : 6.0f) * ks;
         if (!vertical)
            dl->AddRectFilled(ImVec2(c.x + o - tok::view2d_context_bar_items_gap, c.y - len), ImVec2(c.x + o + tok::view2d_context_bar_items_gap, c.y + len), col);
         else
            dl->AddRectFilled(ImVec2(c.x - len, c.y + o - tok::view2d_context_bar_items_gap), ImVec2(c.x + len, c.y + o + tok::view2d_context_bar_items_gap), col);
      }
   }

   // A header action's press / hover wash.
   inline void HeaderWash(ImDrawList* dl, ImVec2 a, ImVec2 b, bool active) { dl->AddRectFilled(a, b, ImGui::GetColorU32(active ? ImGuiCol_FrameBgActive : ImGuiCol_FrameBgHovered), tok::radius_control); }
   // Option-bar text drawn at `at` (already snapped): a label, a dimmed note or a field label at label alpha.
   enum class Ink { Text, Dim, Label };
   inline void BarText(ImDrawList* dl, ImVec2 at, Ink ink, const char* text)
   {
      const ImU32 col = ink == Ink::Text ? ImGui::GetColorU32(ImGuiCol_Text) : ink == Ink::Dim ? ImGui::GetColorU32(ImGuiCol_TextDisabled) : ImGui::GetColorU32(ImVec4(ImGui::GetStyleColorVec4(ImGuiCol_Text).x, ImGui::GetStyleColorVec4(ImGuiCol_Text).y, ImGui::GetStyleColorVec4(ImGuiCol_Text).z, tok::alpha_label));
      dl->AddText(at, col, text);
   }
   // One cell of the 3 x 3 anchor grid: a filled square for the chosen anchor, a dim outline for the others.
   inline void AnchorDot(ImDrawList* dl, ImVec2 c, bool chosen)
   {
      if (chosen)
         dl->AddRectFilled(ImVec2(c.x - tok::space_1, c.y - tok::space_1), ImVec2(c.x + tok::space_1, c.y + tok::space_1), ImGui::GetColorU32(ImGuiCol_Text), tok::view2d_anchor_row_radius);
      else
         dl->AddRect(ImVec2(c.x - tok::space_0_75, c.y - tok::space_0_75), ImVec2(c.x + tok::space_0_75, c.y + tok::space_0_75), ImGui::GetColorU32(ImGuiCol_TextDisabled), tok::view2d_outline_radius);
   }

   // Text editing on the canvas: the layer's box outline, a selection quad behind the glyphs, and the caret.
   inline void TextBox(ImDrawList* dl, const ImVec2 (&c)[4], ImU32 col) { dl->AddPolyline(c, 4, col, ImDrawFlags_Closed, tok::stroke_rule); }
   inline void TextSelection(ImDrawList* dl, ImVec2 a, ImVec2 b, ImVec2 c, ImVec2 d, ImU32 col) { dl->AddQuadFilled(a, b, c, d, col); }
   inline void Caret(ImDrawList* dl, ImVec2 top, ImVec2 bottom, ImU32 col) { dl->AddLine(top, bottom, col, tok::stroke_caret); }
   // The upright divider between option-bar groups, at `x` from `y0` to `y1`.
   inline void BarDivider(ImDrawList* dl, float x, float y0, float y1)
   {
      dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), ImGui::GetColorU32(ImGuiCol_Separator), tok::view2d_bar_divider_stroke);
   }
}
