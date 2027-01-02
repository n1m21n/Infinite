// LiveParts: the drawn look of the live screen - the full-window stage, solid cards for text over the picture,
// the beat marks, the code with its changed lines and the heard waveform. State and layout stay in LiveScreen.
// Nothing blinks: a mark appears once and fades once.
#pragma once
#include <algorithm>
#include <string>
#include <vector>
#include "app/AppShared.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiLayout.h"
#include "app/ui/design/UiType.h"
#include "app/ui/design/components/Surface.h"
#include "imgui.h"
#include "imgui_internal.h"

namespace LiveParts
{
   // A window over everything. Pair with End() whatever it returns.
   inline bool Begin()
   {
      const ImGuiViewport* view = ImGui::GetMainViewport();
      ImGui::SetNextWindowPos(view->Pos);
      ImGui::SetNextWindowSize(view->Size);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
      const bool open = ImGui::Begin("##livescreen", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
      ImGui::PopStyleVar(3);
      if (open)
         ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
      return open;
   }
   inline void End() { ImGui::End(); }

   inline bool Dismissed() { return ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape, false); }
   inline bool ToggledCode() { return ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_H, false); }

   inline ImU32 Ink(float alpha)
   {
      ImVec4 c = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      c.w *= alpha;
      return ImGui::GetColorU32(c);
   }

   // A solid ground for text, so nothing is read straight off the picture.
   inline void Card(ImDrawList* dl, const UiLayout::Rect& r)
   {
      ImVec4 ground = ImGui::GetStyleColorVec4(ImGuiCol_PopupBg);
      ground.w = 1.0f;
      dl->AddRectFilled(ImVec2(r.x, r.y), ImVec2(r.Right(), r.Bottom()), ImGui::GetColorU32(ground), tok::radius_container);
      dl->AddRect(ImVec2(r.x, r.y), ImVec2(r.Right(), r.Bottom()), Surface::Ink(Surface::Tone::Hover), tok::radius_container);
   }

   inline float LineHeight(UiType::Size size, UiType::Weight weight = UiType::Weight::Regular)
   {
      UiType::Scope scope(size, weight);
      return ImGui::GetTextLineHeight();
   }
   inline float MonoLine()
   {
      ImGui::PushFont(app::TerminalMonoFont(), 0.0f);
      const float h = ImGui::GetTextLineHeight() + tok::space_1;
      ImGui::PopFont();
      return h;
   }
   inline float TextWidth(const std::string& s, UiType::Size size, UiType::Weight weight)
   {
      UiType::Scope scope(size, weight);
      return ImGui::CalcTextSize(s.c_str()).x;
   }

   // One line, cut to `width` when given. Returns the height used.
   inline float Text(ImDrawList* dl, ImVec2 at, const std::string& s, float alpha, UiType::Size size = UiType::Size::Body,
                     UiType::Weight weight = UiType::Weight::Regular, float width = 0.0f)
   {
      UiType::Scope scope(size, weight);
      const float h = ImGui::GetTextLineHeight();
      if (width > 0.0f)
         dl->PushClipRect(at, ImVec2(at.x + width, at.y + h), true);
      dl->AddText(at, Ink(alpha), s.c_str());
      if (width > 0.0f)
         dl->PopClipRect();
      return h;
   }

   // One mark per beat of the bar, those played filled. Position says where we are; nothing flashes.
   inline float BeatsWidth(int beats) { return (float)beats * tok::space_4; }
   inline void Beats(ImDrawList* dl, ImVec2 at, int beats, int now)
   {
      for (int i = 0; i < beats; i++)
      {
         const ImVec2 a(at.x + (float)i * tok::space_4, at.y);
         dl->AddRectFilled(a, ImVec2(a.x + tok::space_3, a.y + tok::space_1), Ink(i <= now ? 1.0f : tok::alpha_fill_on));
      }
   }

   // A line of code inside `card`. A changed one has a wash and a bar at the side (the bar says so without colour);
   // `fresh` runs 0 to 1 once after it lands, and a line still waiting is only faintly washed.
   inline void Code(ImDrawList* dl, const UiLayout::Rect& card, float y, const std::string& text, bool changed, bool waiting, float fresh)
   {
      const float h = MonoLine();
      const float pad = tok::space_4;
      if (changed)
      {
         ImVec4 accent = app::AccentEmphasisSelected();
         accent.w = waiting ? tok::alpha_fill_rest : tok::alpha_fill_on + (1.0f - fresh) * tok::alpha_fill_on;
         dl->AddRectFilled(ImVec2(card.x + tok::space_2, y), ImVec2(card.Right() - tok::space_2, y + h), ImGui::GetColorU32(accent), tok::radius_control);
         accent.w = 1.0f;
         dl->AddRectFilled(ImVec2(card.x + tok::space_2, y), ImVec2(card.x + tok::space_2 + tok::space_0_5, y + h), ImGui::GetColorU32(accent));
      }
      ImGui::PushFont(app::TerminalMonoFont(), 0.0f);
      dl->PushClipRect(ImVec2(card.x + pad, y), ImVec2(card.Right() - pad, y + h), true);
      dl->AddText(ImVec2(card.x + pad, y), Ink(changed ? 1.0f : tok::alpha_head), text.c_str());
      dl->PopClipRect();
      ImGui::PopFont();
   }

   // Peak per slice, mirrored about the middle.
   inline void Wave(ImDrawList* dl, const UiLayout::Rect& r, const std::vector<float>& peaks)
   {
      if (peaks.empty())
         return;
      const float step = r.w / (float)peaks.size();
      for (size_t i = 0; i < peaks.size(); i++)
      {
         const float a = std::max(peaks[i] * r.h * 0.5f, tok::border_hairline * 0.5f);
         dl->AddRectFilled(ImVec2(r.x + step * (float)i, r.CenterY() - a), ImVec2(r.x + step * (float)(i + 1) - tok::border_hairline, r.CenterY() + a), Ink(tok::alpha_head));
      }
   }

   // One part's lane: its name, the sound that has played (solid), and from the playhead on what plays if
   // nothing changes (outline only). `cut` is the column a waiting change lands on; past it nothing is drawn,
   // because that sound does not exist yet.
   inline void Lane(ImDrawList* dl, const UiLayout::Rect& r, const std::vector<float>& peaks, const std::vector<float>& again,
                    int columns, int cut, bool changing)
   {
      const float step = r.w / (float)std::max(1, columns);
      const float mid = r.CenterY(), half = r.h * 0.5f;
      const ImU32 solid = changing ? ImGui::GetColorU32(app::AccentEmphasisSelected()) : Ink(tok::alpha_head);
      float top = tok::alpha_fill_rest;
      for (float v : peaks)
         top = std::max(top, v);
      for (float v : again)
         top = std::max(top, v);
      for (size_t i = 0; i < peaks.size(); i++)
      {
         const float a = std::max(peaks[i] / top * half, tok::border_hairline * 0.5f);
         const float x = r.x + step * (float)i;
         dl->AddRectFilled(ImVec2(x, mid - a), ImVec2(x + std::max(step, tok::border_hairline), mid + a), solid);
      }
      for (size_t i = 0; i < again.size(); i++)
      {
         const int col = (int)(peaks.size() + i);
         if (cut >= 0 && col >= cut)
            break;
         const float a = again[i] / top * half, b = (i + 1 < again.size() ? again[i + 1] : again[i]) / top * half;
         const float x = r.x + step * (float)col;
         dl->AddLine(ImVec2(x, mid - a), ImVec2(x + step, mid - b), Ink(tok::alpha_head), tok::border_hairline);
         dl->AddLine(ImVec2(x, mid + a), ImVec2(x + step, mid + b), Ink(tok::alpha_head), tok::border_hairline);
      }
   }

   // A note on a lane: where it starts, how long it is, and how high (0 low to 1 high). Outlined when expected.
   inline void Note(ImDrawList* dl, const UiLayout::Rect& r, float from, float to, float high, bool expected)
   {
      const float y = r.Bottom() - tok::space_1 - high * (r.h - tok::space_2);
      const ImVec2 a(r.x + from * r.w, y), b(r.x + std::max(to * r.w, from * r.w + tok::space_1), y + tok::space_1);
      if (expected)
         dl->AddRect(a, b, Ink(tok::alpha_head));
      else
         dl->AddRectFilled(a, b, Ink(1.0f));
   }

   // The bar and beat grid behind the lanes, the playhead, and where the change lands.
   inline void Upright(ImDrawList* dl, const UiLayout::Rect& r, float at, float alpha, bool strong)
   {
      const float x = r.x + at * r.w;
      dl->AddLine(ImVec2(x, r.y), ImVec2(x, r.Bottom()), Ink(alpha), strong ? tok::space_0_5 : tok::border_hairline);
   }
   inline void Landing(ImDrawList* dl, const UiLayout::Rect& r, float at)
   {
      ImVec4 accent = app::AccentEmphasisSelected();
      accent.w = tok::alpha_fill_rest;
      dl->AddRectFilled(ImVec2(r.x + at * r.w, r.y), ImVec2(r.Right(), r.Bottom()), ImGui::GetColorU32(accent));
      accent.w = 1.0f;
      dl->AddLine(ImVec2(r.x + at * r.w, r.y), ImVec2(r.x + at * r.w, r.Bottom()), ImGui::GetColorU32(accent), tok::space_0_5);
   }
}
