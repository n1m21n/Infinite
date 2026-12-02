// ArrangeParts: the drawn look of the Arrange timeline's own pieces - the S / M track toggles, the lanes' recessed
// well, the opacity strip in a lane's mix column, the scrub time tag, and the "rendering" lock veil. Clicks, values
// and layout stay in ArrangePanel; these only paint. B3 of docs/plans/one-kit: chrome lives in the kit.
#pragma once
#include <algorithm>
#include <cmath>
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/Tokens.gen.h"
#include "imgui.h"

namespace ArrangeParts
{
   inline ImU32 Ink(float a)
   {
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      return ImGui::GetColorU32(ImVec4(t.x, t.y, t.z, a));
   }

   // Track-header toggle (S / M): a text-tinted well that `onCol` fills when on; `hover` 0..1 lifts it.
   inline void MixToggle(ImDrawList* dl, ImVec2 p, float sz, const char* letter, bool on, float hover, const ImVec4& onCol)
   {
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      const ImVec4 bg = on ? onCol : ImVec4(t.x, t.y, t.z, tok::arrange_mix_toggle_y_md + tok::arrange_mix_toggle_y_sm * hover);
      dl->AddRectFilled(p, ImVec2(p.x + sz, p.y + sz), ImGui::GetColorU32(bg), tok::radius_control);
      const ImVec2 ts = ImGui::CalcTextSize(letter);
      dl->AddText(ImVec2(std::round(p.x + (sz - ts.x) * 0.5f), std::round(p.y + (sz - ts.y) * 0.5f) - tok::space_0_25),
                  on ? ImGui::GetColorU32(tok::V4(tok::arrange_mix_toggle_shade)) : Ink(tok::arrange_mix_toggle_y_lg), letter);
   }

   // The recessed well the lanes sit in (the Library list's surface).
   inline void LaneWell(ImDrawList* dl, ImVec2 a, ImVec2 b, bool light)
   {
      dl->AddRectFilled(a, b, ImGui::GetColorU32(tok::V4(tok::arrange_shade_md, light ? tok::arrange_panel_content_col_6_alpha : tok::arrange_alpha)), tok::radius_container);
      dl->AddRect(a, b, ImGui::GetColorU32(light ? tok::V4(tok::arrange_shade_sm) : tok::V4(tok::arrange_shade_lg)), tok::radius_container);
   }

   // A lane's opacity strip: a well, a brighter fill up to `frac` (0..1), and the value centred in the current font.
   inline void OpacityStrip(ImDrawList* dl, ImVec2 a, ImVec2 b, float frac, bool hot, const char* text)
   {
      dl->AddRectFilled(a, b, Ink(tok::arrange_y_sm + (hot ? tok::alpha_band : 0.0f)), tok::radius_control);
      const float fx = a.x + (b.x - a.x) * std::clamp(frac, 0.0f, 1.0f);
      if (fx > a.x + tok::space_0_25)
      {
         dl->PushClipRect(a, ImVec2(fx, b.y), true);
         dl->AddRectFilled(a, b, Ink(tok::arrange_y_md), tok::radius_control);
         dl->PopClipRect();
      }
      const ImVec2 tz = ImGui::CalcTextSize(text);
      dl->AddText(ImVec2(std::round(a.x + (b.x - a.x - tz.x) * 0.5f), std::round(a.y + (b.y - a.y - tz.y) * 0.5f)), Ink(tok::arrange_y_xl), text);
   }

   // The time tag that rides the playhead while scrubbing: a small plate under the label, its top-left at `a`.
   inline void ScrubTag(ImDrawList* dl, ImVec2 a, float textX, const char* text, bool light)
   {
      const ImVec2 ts = ImGui::CalcTextSize(text);
      dl->AddRectFilled(a, ImVec2(a.x + ts.x + tok::space_1_5, a.y + ts.y + tok::space_0_5),
                        light ? tok::Base(tok::col::ink_white, tok::arrange_outline_alpha_lg) : tok::Base(tok::col::surface_deep, tok::arrange_fill_alpha_xl), tok::arrange_fill_radius_sm);
      dl->AddText(ImVec2(textX, a.y + tok::space_0_25), ImGui::GetColorU32(ImGuiCol_Text), text);
   }

   // The veil over the timeline while a render runs, with its reason centred on a plate.
   inline void LockVeil(ImDrawList* dl, ImVec2 a, ImVec2 b, const char* text)
   {
      dl->AddRectFilled(a, b, tok::Role(tok::col::ink_black, tok::arrange_fill_alpha_md));
      const ImVec2 ts = ImGui::CalcTextSize(text);
      const ImVec2 t0((a.x + b.x) * 0.5f - ts.x * 0.5f, (a.y + b.y) * 0.5f - ts.y * 0.5f);
      dl->AddRectFilled(ImVec2(t0.x - tok::space_3, t0.y - tok::arrange_fill_y), ImVec2(t0.x + ts.x + tok::space_3, t0.y + ts.y + tok::arrange_fill_y),
                        tok::Role(tok::col::surface_deep, tok::arrange_fill_alpha_lg), tok::arrange_outline_radius);
      dl->AddText(t0, tok::Role(tok::col::edge_hi), text);
   }
}
