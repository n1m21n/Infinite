// SettingsParts: the drawn look of the Settings window's own pieces - a section tab in the left nav, a theme
// fingerprint swatch, and an expression-preset row (name, then the expression dimmed and clipped). Which tab is
// open and what a pick does stay in SettingsWindow; these only paint. B3 of docs/plans/one-kit: chrome lives in the kit.
#pragma once
#include <cmath>
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/Tokens.gen.h"
#include "imgui.h"

namespace SettingsParts
{
   inline ImU32 Ink(float a)
   {
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      return ImGui::GetColorU32(ImVec4(t.x, t.y, t.z, a));
   }

   // A nav tab of `w` x `h` at `p`: a wash when selected or hovered, the label `inset` in, full ink when selected.
   inline void NavTab(ImDrawList* dl, ImVec2 p, float w, float h, float inset, bool sel, bool hov, const char* label)
   {
      if (sel || hov)
         dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), Ink(sel ? tok::settings_window_y_xs : tok::settings_window_y_xxs), tok::radius_control);
      const ImVec2 ts = ImGui::CalcTextSize(label);
      dl->AddText(ImVec2(p.x + inset, p.y + (h - ts.y) * 0.5f), Ink(sel ? 1.0f : tok::settings_window_y_lg), label);
   }

   // One theme swatch: a filled circle of `sz` centred on `mid`, ringed in text ink so a swatch the colour of the
   // popup behind it still shows.
   inline void Swatch(ImDrawList* dl, ImVec2 mid, float sz, ImVec4 col)
   {
      col.w = 1.0f;
      dl->AddCircleFilled(mid, sz * 0.5f, ImGui::GetColorU32(col), tok::settings_window_segments);
      dl->AddCircle(mid, sz * tok::settings_ring_r - tok::px_align, Ink(tok::settings_window_y_sm), tok::settings_window_segments, 1.0f);
   }

   // An expression-preset row over the last item: the name at the left, the expression from `exprX` dimmed and
   // clipped at `right`.
   inline void PresetRow(ImDrawList* dl, float exprX, float right, const char* name, const char* expr)
   {
      const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
      const float ty = std::floor((mn.y + mx.y - ImGui::GetTextLineHeight()) * 0.5f);
      dl->AddText(ImVec2(mn.x + tok::space_1, ty), Ink(ImGui::GetStyleColorVec4(ImGuiCol_Text).w), name);
      dl->PushClipRect(ImVec2(exprX, mn.y), ImVec2(right, mx.y), true);
      dl->AddText(ImVec2(exprX, ty), Ink(tok::settings_window_y_md), expr);
      dl->PopClipRect();
   }
}
