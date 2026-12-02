// FieldWell: the recessed well behind a numeric/combo field (same 6% text tint as ChipButton) and its value fill.
#pragma once
#include <string>
#include "app/ui/design/TokenColors.h"
#include <algorithm>
#include <cmath>
#include "app/ui/design/UiAnim.h"
#include <type_traits>
#include "imgui_internal.h"
#include "app/AppShared.h"
#include "app/selftest/UiAudit.h"

namespace FieldWell
{
   // Well background; hover and active deepen the tint.
   inline void Draw(ImDrawList* dl, ImVec2 mn, ImVec2 mx, bool hovered, bool active)
   {
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      const float a = active ? tok::alpha_fill_press : hovered ? tok::alpha_fill_hover : tok::alpha_fill_rest;
      UiAudit::NoteFill(ImVec4(t.x, t.y, t.z, tok::alpha_fill_rest));
      dl->AddRectFilled(mn, mx, ImGui::GetColorU32(ImVec4(t.x, t.y, t.z, a)), tok::radius_control);
      dl->AddRect(mn, mx, ImGui::GetColorU32(tok::Hairline(CategoryColors::IsThemeLight())),
                  tok::radius_control);
   }

   // Accent fill from the left edge to `fillX`, clipped inside the rounded well.
   inline void Fill(ImDrawList* dl, ImVec2 mn, ImVec2 mx, float fillX)
   {
      fillX = std::clamp(fillX, mn.x, mx.x);
      if (fillX <= mn.x) return;
      ImVec4 ac = app::AccentEmphasisSelected();
      ac.w = tok::alpha_accent_wash;
      dl->PushClipRect(mn, ImVec2(fillX, mx.y), true);
      dl->AddRectFilled(mn, mx, ImGui::GetColorU32(ac), tok::radius_control);
      dl->PopClipRect();
   }


   // For ImGui's own frames (DragFloat, combo): the same well colours and rounding; the arrow button is transparent.
   // With an item `id` (the id the widget will get) the hover tint eases in and out like the app's own
   // controls; the rect test uses the next item's cursor position and width, so call it right before the widget.
   inline void PushStyle(ImGuiID id = 0)
   {
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      float rest = tok::alpha_fill_rest, hover = tok::alpha_fill_hover;
      if (id != 0)
      {
         const ImVec2 mn = ImGui::GetCursorScreenPos();
         const bool hot = ImGui::IsMouseHoveringRect(mn, ImVec2(mn.x + ImGui::CalcItemWidth(), mn.y + ImGui::GetFrameHeight())) &&
                          ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
         rest = hover = tok::alpha_fill_rest + tok::alpha_lift * UiAnim::Hover(id, hot, tok::motion_hover_in, tok::motion_hover_out);
      }
      ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(t.x, t.y, t.z, rest));
      ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(t.x, t.y, t.z, hover));
      ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(t.x, t.y, t.z, tok::alpha_fill_press));
      ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_Border, tok::Hairline(CategoryColors::IsThemeLight()));
      ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, tok::radius_control);
      ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, tok::border_hairline);
   }
   inline void PopStyle()
   {
      ImGui::PopStyleVar(2);
      ImGui::PopStyleColor(6);
   }

   // Quiet look for the text field a slider turns into while a value is typed: no nav ring, 60% accent edge.
   inline void PushTypedEditStyle()
   {
      ImVec4 edge = ImGui::GetStyleColorVec4(ImGuiCol_SliderGrab);
      edge.w = tok::accent_selected;
      ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_Border, edge);
      ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::GetStyleColorVec4(ImGuiCol_PopupBg));
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_Text));
      ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, tok::border_hairline);
   }

   inline void PopTypedEditStyle()
   {
      // Enter / Esc / click-away must not leave a nav focus ring on the control the field replaced.
      if (ImGui::IsItemDeactivated())
         ImGui::GetCurrentContext()->NavCursorVisible = false;
      ImGui::PopStyleVar();
      ImGui::PopStyleColor(4);
   }

   // Slider in the well: accent fill drawn behind the value text; double-click or Ctrl+click types a number.
   // The first click of a double-click would otherwise snap the value to the click position, so it is undone
   // when the second click opens the text field (Esc then leaves the original value).
   template <class T>
   inline bool Slider(const char* label, T* v, T lo, T hi, const char* fmt, ImGuiSliderFlags fl = 0)
   {
      constexpr ImGuiDataType dt = std::is_same<T, int>::value ? ImGuiDataType_S32 : ImGuiDataType_Float;
      const ImGuiID id = ImGui::GetID(label);
      const float w = ImGui::CalcItemWidth();
      const ImVec2 mn = ImGui::GetCursorScreenPos(), mx(mn.x + w, mn.y + ImGui::GetFrameHeight());
      static ImGuiID sId = 0;
      static T sPrev = T();
      bool restored = false;
      const bool editing = ImGui::TempInputIsActive(id);
      if (!editing && ImGui::IsMouseHoveringRect(mn, mx) && ImGui::IsMouseClicked(0))
      {
         if (ImGui::GetIO().MouseClickedCount[0] == 1) { sId = id; sPrev = *v; }
         else if (sId == id && *v != sPrev) { *v = sPrev; restored = true; }
      }
      // Hover + start typing a number: opens the field next frame; the first character is replayed into it.
      static ImGuiID sTypeId = 0;
      static ImWchar sTypeCh = 0;
      if (editing && sTypeId == id && sTypeCh != 0)
      {
         ImGui::GetIO().AddInputCharacter(sTypeCh);
         sTypeId = 0;
         sTypeCh = 0;
      }
      else if (!editing && ImGui::GetCurrentContext()->ActiveId == 0 && ImGui::IsMouseHoveringRect(mn, mx) &&
               ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
      {
         for (const ImWchar c : ImGui::GetIO().InputQueueCharacters)
            if ((c >= '0' && c <= '9') || c == '-' || c == '.')
            {
               sTypeId = id;
               sTypeCh = c;
               ImGuiContext& g = *ImGui::GetCurrentContext();
               g.NavNextActivateId = id;
               g.NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
               break;
            }
      }
      if (!editing && hi != lo)
         Fill(ImGui::GetWindowDrawList(), mn, mx, mn.x + w * std::clamp((float)(*v - lo) / (float)(hi - lo), 0.0f, 1.0f));
      PushStyle(id ^ 0x9e3779b9u);
      ImGui::PushStyleColor(ImGuiCol_SliderGrab, ImVec4(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, ImVec4(0, 0, 0, 0));
      // The grab is invisible and the fill spans the whole well, so the value maps over the whole well too:
      // a press lands where the fill will end, even in a narrow well (ImGui otherwise maps over well minus grab).
      ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, tok::field_well_grab_min);
      // The text field gets a quiet accent edge instead of ImGui's bright blue nav ring.
      const bool typing = editing || sTypeId == id;
      if (typing)
      {
         ImVec4 ac = app::AccentEmphasisSelected();
         ac.w = tok::accent_selected;
         ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
         ImGui::PushStyleColor(ImGuiCol_Border, ac);
      }
      const bool r = ImGui::SliderScalar(label, dt, v, &lo, &hi, fmt, fl | ImGuiSliderFlags_AlwaysClamp);
      {
         char vb[64];
         ImGui::DataTypeFormatString(vb, sizeof vb, dt, v, fmt);
         // One shown step as a fraction of the range: the value rounds to the format's precision.
         const float step = hi != lo ? std::pow(10.0f, std::is_same<T, int>::value ? 0.0f : -(float)ImParseFormatPrecision(fmt, 3)) / std::fabs((float)(hi - lo)) : 0.0f;
         UiAudit::NoteSlider(id, hi != lo ? (float)(*v - lo) / (float)(hi - lo) : 0.0f, mn, mx, ImGui::CalcTextSize(vb).x, step);
      }
      if (typing)
         ImGui::PopStyleColor(2);
      ImGui::PopStyleVar();
      ImGui::PopStyleColor(2);
      PopStyle();
      return r || restored;
   }

   // Drag field in the same well, for values with no natural range (lo == hi means unbounded): no fill, the value
   // text and the drag. Double-click or Ctrl+click types a number, as in Slider.
   template <class T>
   inline bool Drag(const char* label, T* v, float speed, T lo = T(), T hi = T(), const char* fmt = nullptr, ImGuiSliderFlags fl = 0)
   {
      constexpr ImGuiDataType dt = std::is_same<T, int>::value ? ImGuiDataType_S32 : ImGuiDataType_Float;
      PushStyle(ImGui::GetID(label) ^ 0x9e3779b9u);
      const bool r = ImGui::DragScalar(label, dt, v, speed, lo != hi ? &lo : nullptr, lo != hi ? &hi : nullptr, fmt, fl);
      PopStyle();
      return r;
   }

   // A vector of `n` floats (position, rotation, quaternion) as one row of drag fields in the well.
   inline bool DragN(const char* label, float* v, int n, float speed, float lo = 0.0f, float hi = 0.0f, const char* fmt = "%.3f",
                     ImGuiSliderFlags fl = 0)
   {
      PushStyle(ImGui::GetID(label) ^ 0x9e3779b9u);
      const bool r = ImGui::DragScalarN(label, ImGuiDataType_Float, v, n, speed, lo != hi ? &lo : nullptr, lo != hi ? &hi : nullptr, fmt, fl);
      PopStyle();
      return r;
   }

   // A typed number (zoom percent): the text field in the well, no step buttons.
   inline bool InputFloat(const char* label, float* v, const char* fmt = "%.3f", ImGuiInputTextFlags flags = 0)
   {
      PushStyle();
      const bool r = ImGui::InputFloat(label, v, 0.0f, 0.0f, fmt, flags);
      PopStyle();
      return r;
   }

   // Text input in the same well (rename fields).
   inline bool InputText(const char* label, char* buf, size_t size, ImGuiInputTextFlags flags = 0)
   {
      PushStyle();
      const bool r = ImGui::InputText(label, buf, size, flags);
      PopStyle();
      return r;
   }

   inline bool InputText(const char* label, std::string* str, ImGuiInputTextFlags flags = 0)
   {
      PushStyle();
      const bool r = ImGui::InputText(label, str, flags);
      PopStyle();
      return r;
   }

   inline bool InputTextWithHint(const char* label, const char* hint, char* buf, size_t size, ImGuiInputTextFlags flags = 0)
   {
      PushStyle();
      const bool r = ImGui::InputTextWithHint(label, hint, buf, size, flags);
      PopStyle();
      return r;
   }

   inline bool InputTextMultiline(const char* label, char* buf, size_t size, ImVec2 sz, ImGuiInputTextFlags flags = 0)
   {
      PushStyle();
      const bool r = ImGui::InputTextMultiline(label, buf, size, sz, flags);
      PopStyle();
      return r;
   }

   inline bool InputTextWithHint(const char* label, const char* hint, std::string* str, ImGuiInputTextFlags flags = 0)
   {
      PushStyle();
      const bool r = ImGui::InputTextWithHint(label, hint, str, flags);
      PopStyle();
      return r;
   }

   inline bool InputTextMultiline(const char* label, std::string* str, ImVec2 sz, ImGuiInputTextFlags flags = 0,
                                  ImGuiInputTextCallback cb = nullptr, void* user = nullptr)
   {
      PushStyle();
      const bool r = ImGui::InputTextMultiline(label, str, sz, flags, cb, user);
      PopStyle();
      return r;
   }

   inline bool InputInt(const char* label, int* v, int step = 0, int stepFast = 0, ImGuiInputTextFlags flags = 0)
   {
      PushStyle();
      const bool r = ImGui::InputInt(label, v, step, stepFast, flags);
      PopStyle();
      return r;
   }

   // Row of round colour dots, `n` entries, `cols[i]` as ImU32. `selected` is the index with a ring (-1 = none).
   // Returns the clicked index or -1. `names[i]` feeds the tooltip.
   inline int SwatchRow(const ImU32* cols, const char* const* names, int n, int selected, float d = tok::page_swatch)
   {
      int clicked = -1;
      const float gap = tok::space_1;
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      for (int i = 0; i < n; ++i)
      {
         if (i > 0) ImGui::SameLine(0.0f, gap);
         ImGui::PushID(i);
         const ImVec2 p = ImGui::GetCursorScreenPos();
         if (ImGui::InvisibleButton("##sw", ImVec2(d, d))) clicked = i;
         const bool hov = ImGui::IsItemHovered();
         if (hov && names != nullptr) ImGui::SetTooltip("%s", names[i]);
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const ImVec2 c(p.x + d * 0.5f, p.y + d * 0.5f);
         dl->AddCircleFilled(c, d * 0.5f - (hov ? 0.0f : 1.0f), cols[i], tok::field_well_swatch_row_segments);
         if (i == selected)
            dl->AddCircle(c, d * 0.5f + tok::space_0_5, ImGui::GetColorU32(ImVec4(t.x, t.y, t.z, tok::field_well_swatch_row_im_vec4_alpha)), tok::field_well_swatch_row_segments, tok::field_well_swatch_row_stroke);
         ImGui::PopID();
      }
      return clicked;
   }
}
