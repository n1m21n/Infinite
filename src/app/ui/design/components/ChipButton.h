// ChipButton: the small toggle/action chip used in toolbars and table cells. Same construction as the Library
// chips and mode tabs: a 6% well (accent when on), eased hover, centred label. Label may carry a "###key" suffix.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include "app/AppShared.h"
#include "app/ui/design/UiAnim.h"
#include "app/ui/design/UiDensity.h"

namespace ChipButton
{
   inline float Height() { return UiDensity::M().row; }   // one control tall at the current density

   // The width Draw gives a chip that hugs `label`: the shown text (no "##"/"###" suffix, so an L() label measures
   // what it shows) plus the chip's inset on both sides. Lay out a row of chips with this, not CalcTextSize.
   inline float Width(const char* label)
   {
      return ImGui::CalcTextSize(label, nullptr, true).x + tok::chip_button_min * (UiDensity::IsCompact() ? tok::compact_frame_pad_x : tok::space_2);
   }

   // Returns true when clicked. `onCol` overrides the accent used when on (e.g. solo amber).
   //  `h` is the chip height (0 = one control tall), `minW` an optional width floor (0 = hug the label).
   inline bool Draw(const char* label, bool on, float h = 0.0f, float minW = 0.0f, bool soft = false, const ImVec4* onCol = nullptr)
   {
      if (h <= 0.0f)
         h = Height();
      const char* key = std::strstr(label, "##");
      const std::string shown = key != nullptr ? std::string(label, key) : std::string(label);
      const ImVec2 ts = ImGui::CalcTextSize(shown.c_str());
      const ImVec2 sz(std::max(minW, Width(label)), h);
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const bool clicked = ImGui::InvisibleButton(label, sz);
      const float hv = UiAnim::Hover(ImGui::GetItemID(), ImGui::IsItemHovered(), tok::motion_hover_in, tok::motion_hover_out);
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec4 a = onCol != nullptr ? *onCol : app::AccentEmphasisSelected();
      // soft: a quiet selected state (text-tinted well, full-strength label) for secondary groups next to an accent chip
      const bool acc = on && !soft;
      const ImVec4 bg = acc ? a : ImVec4(t.x, t.y, t.z, (on ? tok::alpha_fill_on : tok::alpha_fill_rest) + tok::alpha_hover_add * hv);
      dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y), ImGui::GetColorU32(bg), tok::radius_control);
      dl->AddText(ImVec2(std::round(p.x + (sz.x - ts.x) * 0.5f), std::round(p.y + (sz.y - ts.y) * 0.5f)),
                  ImGui::GetColorU32(acc ? ImVec4(1, 1, 1, 1) : ImVec4(t.x, t.y, t.z, on ? 1.0f : tok::alpha_text_quiet)), shown.c_str());
      return clicked;
   }
}
