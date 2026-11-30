// PerfParts: the drawn look of the Performance panel's controls - the card, its edges, the horizontal fader,
// the XY pad, the bang, the step pads, the bypassed veil and tag, and the MIDI-learn strip. Interaction,
// values and layout stay in PerfPanel; these only paint. B3 of docs/plans/one-kit: chrome lives in the kit.
#pragma once
#include <cmath>
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/Tokens.gen.h"
#include "imgui.h"

namespace PerfParts
{
   // Text ink at alpha `a`: the one recessed-well colour every field-like control uses.
   inline ImU32 Well(float a)
   {
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      return ImGui::GetColorU32(ImVec4(t.x, t.y, t.z, a));
   }
   inline ImU32 CardBg(bool light)
   {
      return light ? ImGui::GetColorU32(tok::V4(tok::perf_card_bg_shade)) : Well(tok::perf_card_bg_y);
   }

   inline void Card(ImDrawList* dl, ImVec2 a, ImVec2 b, bool light) { dl->AddRectFilled(a, b, CardBg(light), tok::radius_container); }
   // Edit mode: the card's outline in the control's colour, or dim ink when it drives nothing.
   inline void EditEdge(ImDrawList* dl, ImVec2 a, ImVec2 b, const ImU32* tint)
   {
      dl->AddRect(a, b, tint ? *tint : Well(tok::perf_element_y_sm), tok::radius_container, 0, tok::perf_element_stroke);
   }
   inline void Hair(ImDrawList* dl, ImVec2 a, ImVec2 b, bool light)
   {
      dl->AddRect(a, b, ImGui::GetColorU32(tok::V4(light ? tok::perf_card_hair_shade_sm : tok::perf_card_hair_shade_lg)), tok::radius_container, 0,
                  tok::perf_line_stroke_md);
   }

   // The horizontal slider (a fader on its side): ticks above and below, a thin recessed track, a fill to the cap, a cap with a centre line.
   inline void HSlider(ImDrawList* dl, float left, float right, float cy, float capX, ImU32 fill, bool light, bool hover, bool active)
   {
      const ImU32 tick = Well(tok::perf_tick_col_well_alpha);
      for (int i = 0; i <= 4; i++)
      {
         const float x = left + (float)i * tok::perf_x_ratio * (right - left);
         dl->AddLine(ImVec2(x, cy - tok::space_3), ImVec2(x, cy - tok::perf_line_y_lg), tick, tok::perf_line_stroke_md);
         dl->AddLine(ImVec2(x, cy + tok::perf_line_y_lg), ImVec2(x, cy + tok::space_3), tick, tok::perf_line_stroke_md);
      }
      dl->AddRectFilled(ImVec2(left - tok::space_1, cy - tok::space_0_75), ImVec2(right + tok::space_1, cy + tok::space_0_75), Well(tok::perf_element_well_col_alpha_sm),
                        tok::perf_element_radius);
      if (capX > left)
         dl->AddRectFilled(ImVec2(left - tok::space_1, cy - tok::space_0_5), ImVec2(capX, cy + tok::space_0_5), fill, tok::radius_cell);
      const ImVec2 cTL(capX - tok::space_1_5, cy - tok::perf_line_y_lg), cBR(capX + tok::space_1_5, cy + tok::perf_line_y_lg);
      dl->AddRectFilled(cTL, cBR, light ? ImGui::GetColorU32(tok::V4(tok::perf_element_shade)) : Well(tok::perf_element_well_col_alpha_lg), tok::perf_element_radius);
      dl->AddRect(cTL, cBR, Well(active ? tok::perf_element_well_col_alpha_xl : (hover ? tok::perf_element_lg : tok::perf_element_sm)), tok::perf_element_radius);
      dl->AddLine(ImVec2(capX, cy - tok::perf_line_y_sm), ImVec2(capX, cy + tok::perf_line_y_sm), Well(tok::perf_element_well_col_alpha_xxl), tok::perf_line_stroke_lg);
   }

   // A field well (number box, XY pad ground).
   inline void Field(ImDrawList* dl, ImVec2 a, ImVec2 b) { dl->AddRectFilled(a, b, Well(tok::perf_element_well_col_alpha_xxs), tok::radius_control); }

   // XY pad: the well, a centre cross, and the orb with its halo.
   inline void XYPad(ImDrawList* dl, ImVec2 a, ImVec2 b, ImVec2 orb, ImU32 tint)
   {
      Field(dl, a, b);
      const float mx = (a.x + b.x) * 0.5f, my = (a.y + b.y) * 0.5f;
      dl->AddLine(ImVec2(mx, a.y + tok::space_1), ImVec2(mx, b.y - tok::space_1), Well(tok::perf_element_well_col_alpha_xs));
      dl->AddLine(ImVec2(a.x + tok::space_1, my), ImVec2(b.x - tok::space_1, my), Well(tok::perf_element_well_col_alpha_xs));
      dl->AddCircleFilled(orb, tok::perf_element_r, (tint & 0x00FFFFFF) | tok::perf_element_alpha);  // ui-audit-ok: mask (channel mask / bit packing, not a colour value)
      dl->AddCircleFilled(orb, tok::perf_dot_r_lg, tint);
   }

   // Bang: a round pad, a resting dot, a flash that fills and rings out as `flash` decays from 1 to 0.
   inline void Bang(ImDrawList* dl, ImVec2 c, float r, float flash, ImU32 tint, bool hovered)
   {
      dl->AddCircleFilled(c, r, Well(tok::perf_base_col_well_alpha), tok::perf_element_segments);
      if (flash > 0.0f)
      {
         const ImU32 flashCol = (tint & 0x00FFFFFF) | ((ImU32)(flash * (float)tok::alpha8_flash) << 24);
         dl->AddCircleFilled(c, r * (tok::perf_element_inset_sm + tok::perf_element_scale_sm * flash), flashCol, tok::perf_element_segments);
         dl->AddCircle(c, r + tok::perf_ring_r * (1.0f - flash), (tint & 0x00FFFFFF) | ((ImU32)(flash * tok::perf_element_scale_lg) << 24), tok::perf_element_segments,
                       tok::perf_ring_stroke);
      }
      else
         dl->AddCircleFilled(c, r * tok::perf_dot_r_sm, (tint & 0x00FFFFFF) | tok::perf_dot_alpha, tok::perf_element_segments);  // ui-audit-ok: mask (channel mask / bit packing, not a colour value)
      if (hovered)
         dl->AddCircle(c, r + tok::space_0_5, Well(tok::perf_element_well_col_alpha_md), tok::perf_element_segments, tok::perf_element_stroke);
   }

   // One step pad: the control's colour when on, a well when off, and a bar under the step the transport is on.
   inline void Step(ImDrawList* dl, ImVec2 a, ImVec2 b, bool on, bool playing, ImU32 tint)
   {
      dl->AddRectFilled(a, b, on ? tint : Well(tok::perf_base_col_well_alpha), tok::radius_control);
      if (playing)
         dl->AddRectFilled(ImVec2(a.x + tok::space_0_5, b.y + tok::space_0_75), ImVec2(b.x - tok::space_0_5, b.y + tok::space_1_25), Well(tok::perf_element_well_col_alpha_xxxl),
                           tok::radius_xs);
   }

   // A control whose every target is bypassed: the body dims and a "bypassed" tag sits in the header.
   inline void BypassVeil(ImDrawList* dl, ImVec2 a, ImVec2 b, bool light)
   {
      dl->AddRectFilled(a, b, light ? tok::Base(tok::col::ink_white, tok::perf_fill_alpha_sm) : tok::Base(tok::col::edge_deep, tok::perf_fill_alpha_lg), tok::radius_container,
                        ImDrawFlags_RoundCornersBottom);
   }
   inline void BypassTag(ImDrawList* dl, ImVec2 a, ImVec2 b, ImVec2 textAt, bool light, const char* tag)
   {
      dl->AddRectFilled(a, b, CardBg(light), tok::perf_element_radius);
      dl->AddText(textAt, light ? tok::Base(tok::col::text_warn_deep_fixed) : tok::Base(tok::col::text_modulation_pale), tag);
   }

   // The inline MIDI-learn strip: the Library's recessed well (neutral, no accent), and its text at one size.
   inline void ListenStrip(ImDrawList* dl, ImVec2 a, ImVec2 b, bool light)
   {
      dl->AddRectFilled(a, b, ImGui::GetColorU32(tok::V4(tok::perf_shade_rgbaf, light ? tok::perf_panel_content_col_4_alpha : tok::perf_alpha)), tok::radius_container);
      dl->AddRect(a, b, ImGui::GetColorU32(tok::V4(tok::perf_shade_pairf, light)), tok::radius_container);
   }
   // Text centred on the strip's middle line `cy`, in the current font, at ink alpha `a`.
   inline void ListenText(ImDrawList* dl, float x, float cy, float a, const char* s)
   {
      dl->AddText(ImVec2(x, std::round(cy - ImGui::GetFontSize() * 0.5f)), Well(a), s);
   }
}
