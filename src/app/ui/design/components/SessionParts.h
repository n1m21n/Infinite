// SessionParts: the drawn look of the Arrange panel's session grid - tiles in text ink, the selected and playing
// marks, the MPC-style progress ring, the stop square, drop lines and targets while dragging, and the grid's
// hairlines. Launch logic, hit areas and menus stay in ArrangeSessionGrid; these only paint.
// B3 of docs/plans/one-kit: chrome lives in the kit.
#pragma once
#include <algorithm>
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/Tokens.gen.h"
#include "imgui.h"

namespace SessionParts
{
   // Text ink at alpha `a`: every tile, mark and label in the grid is drawn in it.
   inline ImU32 Ink(float a)
   {
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      return ImGui::GetColorU32(ImVec4(t.x, t.y, t.z, a));
   }
   // A grid tile (track header, scene cell, stop cell) filled at ink alpha `a`.
   inline void Tile(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha) { dl->AddRectFilled(a, b, Ink(alpha), tok::radius_control); }
   // The selected scene's outline.
   inline void Selected(ImDrawList* dl, ImVec2 a, ImVec2 b)
   {
      dl->AddRect(a, b, Ink(tok::arrange_session_grid_outline_shade_sm), tok::radius_control, 0, tok::arrange_session_grid_stroke);
   }
   // A playing scene: a white wash over the tile.
   inline void Playing(ImDrawList* dl, ImVec2 a, ImVec2 b)
   {
      dl->AddRectFilled(a, b, tok::WithAlpha(tok::Role(tok::col::ink_white), tok::arrange_session_grid_fill_alpha), tok::radius_control);
   }

   // Progress ring: a faint full circle with the elapsed part in `col`, starting at twelve o'clock (the MPC pad ring).
   inline void ProgressRing(ImDrawList* dl, ImVec2 c, float r, float progress, ImU32 col)
   {
      dl->AddCircle(c, r, tok::WithAlpha(col, tok::arrange_session_grid_ring_alpha), tok::arrange_session_grid_progress_ring_segments, tok::arrange_session_grid_progress_ring_stroke);
      const float a0 = -IM_PI * 0.5f;
      const float a1 = a0 + std::clamp(progress, 0.0f, 1.0f) * 2.0f * IM_PI;
      if (a1 > a0 + 0.02f)
      {
         dl->PathArcTo(c, r, a0, a1, tok::arrange_session_grid_progress_ring_segments);
         dl->PathStroke(col, 0, tok::arrange_session_grid_progress_ring_stroke);
      }
   }
   inline void StopSquare(ImDrawList* dl, ImVec2 c, float s, ImU32 col)
   {
      dl->AddRectFilled(ImVec2(c.x - s * 0.5f, c.y - s * 0.5f), ImVec2(c.x + s * 0.5f, c.y + s * 0.5f), col, tok::arrange_session_grid_stop_square_radius);
   }

   // Where a dragged scene (a row line) or track (a column line) will land.
   inline void DropRow(ImDrawList* dl, float x0, float x1, float y)
   {
      dl->AddRectFilled(ImVec2(x0, y - tok::space_0_25), ImVec2(x1, y + tok::space_0_25), Ink(tok::arrange_session_grid_fill_shade_xl), tok::radius_xs);
   }
   inline void DropColumn(ImDrawList* dl, float x, float y0, float y1)
   {
      dl->AddRectFilled(ImVec2(x - tok::space_0_25, y0), ImVec2(x + tok::space_0_25, y1), Ink(tok::arrange_session_grid_fill_shade_xl), tok::radius_xs);
   }
   // The cell a dragged clip would land in.
   inline void DropCell(ImDrawList* dl, ImVec2 a, ImVec2 b)
   {
      dl->AddRect(a, b, Ink(tok::arrange_session_grid_progress_ring_shade), tok::radius_control, 0, tok::arrange_session_grid_outline_stroke_md);
   }
   // The grid's frame: a hairline under the headers and one above the stop row.
   inline void GridRule(ImDrawList* dl, float x0, float x1, float y)
   {
      dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), Ink(tok::arrange_session_grid_line_shade), tok::arrange_session_grid_outline_stroke_sm);
   }
   // The separator under the panel toolbar (same as the Timeline's).
   inline void ToolbarRule(ImDrawList* dl, float x0, float x1, float y) { dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), ImGui::GetColorU32(ImGuiCol_Separator)); }
}
