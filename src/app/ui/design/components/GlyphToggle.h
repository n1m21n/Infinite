// GlyphToggle: the small header toggle (eye, viewport, scale snap, bypass) - C8. A bare glyph, no tile, so it fits the
// single-row node header. Off = dim text colour, hover = full text colour (eased), on = accent glyph. `lit` draws the
// bypass-style filled disc behind a white glyph instead. `enabled` false draws it dimmed and takes no click (a
// toggle that cannot act right now). Returns true on click; the tooltip is the caller's job.
#pragma once
#include "app/AppShared.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/UiAnim.h"

namespace GlyphToggle
{
   inline bool DrawLive(const char* id, const char* glyphOff, const char* glyphOn, bool on, float w, bool lit);

   inline bool Draw(const char* id, const char* glyphOff, const char* glyphOn, bool on, float w = tok::glyph_toggle_w, bool lit = false,
                    bool enabled = true)
   {
      ImGui::BeginDisabled(!enabled);
      const bool pressed = DrawLive(id, glyphOff, glyphOn, on, w, lit);
      ImGui::EndDisabled();
      return pressed && enabled;
   }

   inline bool DrawLive(const char* id, const char* glyphOff, const char* glyphOn, bool on, float w, bool lit)
   {
      const float h = tok::compact_row;
      const ImVec2 o = ImGui::GetCursorScreenPos();
      const bool pressed = ImGui::InvisibleButton(id, ImVec2(w, h));
      const float hv = UiAnim::Hover(ImGui::GetItemID(), ImGui::IsItemHovered(), tok::motion_hover_in, tok::motion_hover_out);
      const ImVec2 c(o.x + w * 0.5f, o.y + h * 0.5f);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      if (on && lit)
      {
         const ImVec4 a = hv > tok::glyph_toggle_a_limit ? app::AccentEmphasisHover() : app::AccentEmphasisSelected();
         dl->AddCircleFilled(glyph::SnappedCentre(c, tok::glyph_toggle_snapped_centre_size), tok::glyph_toggle_dot_r, ImGui::GetColorU32(a), tok::glyph_toggle_dot_segments);
         glyph::Draw(dl, c, tok::icon_md, ImGui::GetColorU32(ImVec4(1, 1, 1, 1)), glyphOn);
         return pressed;
      }
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      ImVec4 col = ImVec4(t.x, t.y, t.z, tok::glyph_toggle_y_lg + 0.5f * hv);
      if (on)
      {
         const ImVec4 a = app::AccentEmphasisSelected();
         col = ImVec4(a.x + (t.x - a.x) * tok::glyph_toggle_y_sm * hv, a.y + (t.y - a.y) * tok::glyph_toggle_y_sm * hv, a.z + (t.z - a.z) * tok::glyph_toggle_y_sm * hv, 1.0f);
      }
      glyph::Draw(dl, c, tok::icon_md, ImGui::GetColorU32(col), on ? glyphOn : glyphOff);
      return pressed;
   }
}
