// LiveParts: the drawn look of the live screen - the full-window stage, solid cards for text over the picture,
// the beat marks, the code with its changed lines and the heard waveform. State and layout stay in LiveScreen.
// Nothing blinks: a mark appears once and fades once.
#pragma once
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/components/ArrangeParts.h"
#include "app/ui/design/components/Tip.h"
#include <algorithm>
#include <string>
#include <vector>
#include "app/AppShared.h"
#include "app/ui/design/TokenColors.h"
#include "core/CategoryColors.h"
#include "app/ui/design/UiLayout.h"
#include "app/ui/design/UiType.h"
#include "app/ui/design/components/Surface.h"
#include "imgui.h"
#include "imgui_internal.h"

namespace LiveParts
{
   // A window over everything. Pair with End() whatever it returns.
   // `beside`: room left on the right for the chat.
   inline bool Begin(float beside = 0.0f)
   {
      const ImGuiViewport* view = ImGui::GetMainViewport();
      ImGui::SetNextWindowPos(view->Pos);
      ImGui::SetNextWindowSize(ImVec2(view->Size.x - beside, view->Size.y));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
      const bool open = ImGui::Begin("##livescreen", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
      ImGui::PopStyleVar(3);
      // Over the app, but under any menu opened from here or from the chat.
      if (open && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
         ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
      return open;
   }
   // The chat's place, the full height on the right.
   inline bool BeginBeside(float width)
   {
      const ImGuiViewport* view = ImGui::GetMainViewport();
      ImGui::SetNextWindowPos(ImVec2(view->Pos.x + view->Size.x - width, view->Pos.y));
      ImGui::SetNextWindowSize(ImVec2(width, view->Size.y));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
      const bool open = ImGui::Begin("##livechat", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
      ImGui::PopStyleVar(2);
      if (open && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
         ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
      return open;
   }
   inline bool Escaped() { return !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape, false); }
   inline void End() { ImGui::End(); }

   inline bool Dismissed() { return ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape, false); }
   inline bool ToggledCode() { return ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_H, false); }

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

   // A line of code inside `card`. A changed one is in full ink with a + before it (so it reads without colour),
   // the lines around it dim. `fresh` runs 0 to 1 once after it lands.
   inline void Code(ImDrawList* dl, const UiLayout::Rect& card, float y, const std::string& text, bool changed, bool diff, float fresh)
   {
      const float h = MonoLine();
      const float pad = tok::space_4;
      const std::string line = diff ? (changed ? "+ " : "  ") + text : text;
      ImGui::PushFont(app::TerminalMonoFont(), 0.0f);
      dl->PushClipRect(ImVec2(card.x + pad, y), ImVec2(card.Right() - pad, y + h), true);
      dl->AddText(ImVec2(card.x + pad, y), Ink(changed ? tok::alpha_head + (1.0f - tok::alpha_head) * fresh : tok::alpha_head), line.c_str());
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

   // A colour a layer keeps, from the theme's category colours.
   inline ImU32 Hue(int index)
   {
      const std::vector<std::string>& names = CategoryColors::CategoryNames();
      const CategoryColors::Color c = CategoryColors::ColorFor(names[(size_t)index % names.size()]);
      return ImGui::GetColorU32(ImVec4(c.r, c.g, c.b, 1.0f));
   }
   inline std::string PitchName(int pitch)
   {
      static const char* kNames[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
      return std::string(kNames[pitch % IM_ARRAYSIZE(kNames)]) + std::to_string(pitch / IM_ARRAYSIZE(kNames) - 1);
   }
   inline float Wheel(const UiLayout::Rect& r)
   {
      return ImGui::IsMouseHoveringRect(ImVec2(r.x, r.y), ImVec2(r.Right(), r.Bottom())) ? ImGui::GetIO().MouseWheel : 0.0f;
   }
   inline void Clip(ImDrawList* dl, const UiLayout::Rect& r) { dl->PushClipRect(ImVec2(r.x, r.y), ImVec2(r.Right(), r.Bottom()), true); }
   inline void Unclip(ImDrawList* dl) { dl->PopClipRect(); }
   // A layer's state in a plain word.
   inline void Flag(ImDrawList* dl, ImVec2 at, const char* text) { dl->AddText(at, Ink(1.0f), text); }

   // Focus that the keyboard is using, not the focus a click leaves behind.
   inline bool KeyFocus() { return ImGui::IsItemFocused() && ImGui::GetIO().NavVisible; }

   // A clickable area over something already drawn, with a hand cursor and a plain outline on hover.
   inline bool Hit(ImDrawList* dl, const char* id, const UiLayout::Rect& r)
   {
      if (r.w <= 0.0f || r.h <= 0.0f)
         return false;
      const ImVec2 back = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(ImVec2(r.x, r.y));
      const bool clicked = ImGui::InvisibleButton(id, ImVec2(r.w, r.h));
      if (ImGui::IsItemHovered() || KeyFocus())
      {
         ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
         dl->AddRect(ImVec2(r.x, r.y), ImVec2(r.Right(), r.Bottom()), Surface::Ink(Surface::Tone::Hover), tok::radius_control);
      }
      ImGui::SetCursorScreenPos(back);
      return clicked;
   }

   // A popup: a card whose rows scroll when they do not fit. Pair with PanelEnd(). Returns the width for rows.
   inline float PanelBegin(const UiLayout::Rect& r)
   {
      Card(ImGui::GetWindowDrawList(), r);
      ImGui::SetCursorScreenPos(ImVec2(r.x, r.y));
      ImGui::BeginChild("##livepopup", ImVec2(r.w, r.h), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
      ImGui::Indent(tok::space_3);
      ImGui::SetCursorPosY(tok::space_3);
      return r.w - tok::space_3 - tok::space_3;
   }
   // Returns the height the rows needed.
   inline float PanelEnd()
   {
      const float used = ImGui::GetCursorPosY() + tok::space_2;
      EndChildSafe();
      return used;
   }
   // An icon that only says something, centred in a rect.
   inline void Glyph(const UiLayout::Rect& r, const char* g, float alpha = 1.0f)
   {
      glyph::Draw(ImGui::GetWindowDrawList(), ImVec2(r.CenterX(), r.CenterY()), tok::icon_md, Ink(alpha), g);
   }
   // A level as a filled strip; past full it shows as clipping.
   inline void LevelBar(const UiLayout::Rect& r, float level, bool clipped)
   {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(ImVec2(r.x, r.y), ImVec2(r.Right(), r.Bottom()), Surface::Ink(Surface::Tone::Rest), tok::radius_cell);
      const float w = r.w * std::min(1.0f, std::sqrt(level));
      if (w >= 1.0f)
         dl->AddRectFilled(ImVec2(r.x, r.y), ImVec2(r.x + w, r.Bottom()), Ink(tok::alpha_head), tok::radius_cell);
      if (clipped)
         dl->AddRectFilled(ImVec2(r.Right() - r.h, r.y), ImVec2(r.Right(), r.Bottom()), tok::Role(tok::col::state_err), tok::radius_cell);
   }
   // A horizontal fader with the level running inside it. Drag; double click puts it back at `rest`.
   inline bool Volume(const char* id, const UiLayout::Rect& r, float& at, float rest, float level, bool clipped, const char* tip)
   {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 back = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(ImVec2(r.x, r.y));
      ImGui::InvisibleButton(id, ImVec2(r.w, r.h));
      const bool hover = ImGui::IsItemHovered();
      bool changed = false;
      if (hover && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
         at = rest, changed = true;
      else if (ImGui::IsItemActive() && (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)))
         at = std::clamp((ImGui::GetIO().MousePos.x - r.x) / r.w, 0.0f, 1.0f), changed = true;
      LevelBar(r, level, clipped);
      const float x = r.x + r.w * at;
      dl->AddRectFilled(ImVec2(x - tok::space_0_5, r.y - tok::space_0_5), ImVec2(x + tok::space_0_5, r.Bottom() + tok::space_0_5),
                        Ink(1.0f), tok::radius_cell);
      if (hover && tip != nullptr)
         Tip::Show("%s", tip);
      ImGui::SetCursorScreenPos(back);
      return changed;
   }
   // Left to right with the middle marked. Drag; double click centres.
   inline bool Pan(const char* id, const UiLayout::Rect& r, float& pan, const char* tip)
   {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 back = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(ImVec2(r.x, r.y));
      ImGui::InvisibleButton(id, ImVec2(r.w, r.h));
      const bool hover = ImGui::IsItemHovered();
      bool changed = false;
      if (hover && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
         pan = 0.0f, changed = true;
      else if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f))
         pan = std::clamp((ImGui::GetIO().MousePos.x - r.CenterX()) / (r.w * 0.5f), -1.0f, 1.0f), changed = true;
      dl->AddRectFilled(ImVec2(r.x, r.y), ImVec2(r.Right(), r.Bottom()), Surface::Ink(Surface::Tone::Rest), tok::radius_cell);
      const float x = r.CenterX() + pan * r.w * 0.5f;
      dl->AddRectFilled(ImVec2(std::min(x, r.CenterX()), r.y), ImVec2(std::max(x, r.CenterX()), r.Bottom()), Ink(tok::alpha_fill_on), tok::radius_cell);
      dl->AddRectFilled(ImVec2(x - tok::space_0_5, r.y - tok::space_0_5), ImVec2(x + tok::space_0_5, r.Bottom() + tok::space_0_5),
                        Ink(1.0f), tok::radius_cell);
      if (hover && tip != nullptr)
         Tip::Show("%s", tip);
      ImGui::SetCursorScreenPos(back);
      return changed;
   }
   // A number dragged sideways.
   inline bool Number(const char* id, const UiLayout::Rect& r, float& v, float lo, float hi, const std::string& face, const char* tip)
   {
      const ImVec2 back = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(ImVec2(r.x, r.y));
      ImGui::InvisibleButton(id, ImVec2(r.w, r.h));
      const bool hover = ImGui::IsItemHovered() || ImGui::IsItemActive();
      bool changed = false;
      if (ImGui::IsItemActive() && ImGui::GetIO().MouseDelta.x != 0.0f)
         v = std::clamp(v + ImGui::GetIO().MouseDelta.x * 0.5f, lo, hi), changed = true;
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(ImVec2(r.x, r.y), ImVec2(r.Right(), r.Bottom()), Surface::Ink(hover ? Surface::Tone::Hover : Surface::Tone::Rest),
                        tok::radius_control);
      const ImVec2 size = ImGui::CalcTextSize(face.c_str());
      dl->AddText(ImVec2(r.CenterX() - size.x * 0.5f, r.CenterY() - size.y * 0.5f), Ink(1.0f), face.c_str());
      if (hover)
         ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
      if (hover && tip != nullptr)
         Tip::Show("%s", tip);
      ImGui::SetCursorScreenPos(back);
      return changed;
   }
   // A square icon button, its name on hover. `on` fills it with `onCol`.
   inline bool Icon(const char* id, const UiLayout::Rect& r, const char* g, const char* tip, bool on = false, ImU32 onCol = 0)
   {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 back = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(ImVec2(r.x, r.y));
      const bool clicked = ImGui::InvisibleButton(id, ImVec2(r.w, r.h));
      const bool hover = ImGui::IsItemHovered() || KeyFocus();
      const ImVec2 q(r.Right(), r.Bottom());
      if (on)
         dl->AddRectFilled(ImVec2(r.x, r.y), q, onCol != 0 ? onCol : ImGui::GetColorU32(app::AccentEmphasisSelected()), tok::radius_control);
      else
         dl->AddRectFilled(ImVec2(r.x, r.y), q, Surface::Ink(hover ? Surface::Tone::Hover : Surface::Tone::Rest), tok::radius_control);
      glyph::Draw(dl, ImVec2(r.CenterX(), r.CenterY()), tok::icon_md, Ink(on || hover ? 1.0f : tok::alpha_head), g);
      if (hover && tip != nullptr)
         Tip::Show("%s", tip);
      ImGui::SetCursorScreenPos(back);
      return clicked;
   }

   // The desk's lettered key (M, S), drawn as the timeline's.
   inline bool Letter(const char* id, const UiLayout::Rect& r, const char* letter, const char* tip, bool on, ImU32 onCol)
   {
      const ImVec2 back = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(ImVec2(r.x, r.y));
      const bool clicked = ImGui::InvisibleButton(id, ImVec2(r.w, r.h));
      const bool hover = ImGui::IsItemHovered() || KeyFocus();
      ArrangeParts::MixToggle(ImGui::GetWindowDrawList(), ImVec2(r.x, r.y), r.h, letter, on, hover ? 1.0f : 0.0f, ImGui::ColorConvertU32ToFloat4(onCol));
      if (hover)
         Tip::Show("%s", tip);
      ImGui::SetCursorScreenPos(back);
      return clicked;
   }

   // A silenced layer's colour: still there, no longer loud.
   inline ImU32 Faded(ImU32 c) { return (c & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, (int)(255.0f * tok::alpha_head * 0.5f)); }

   // The cursor, and a scrolling region inside a strip; returns where its first row starts.
   inline void MoveTo(float x, float y) { ImGui::SetCursorScreenPos(ImVec2(x, y)); }
   inline void Take(float w, float h) { ImGui::Dummy(ImVec2(w, h)); }
   inline ImVec2 ScrollBegin(const char* id, const UiLayout::Rect& r)
   {
      MoveTo(r.x, r.y);
      ImGui::BeginChild(id, ImVec2(r.w, r.h), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
      return ImGui::GetCursorScreenPos();
   }
   inline void ScrollEnd() { EndChildSafe(); }

   inline bool Typing() { return ImGui::GetIO().WantTextInput; }

   inline void Rule(ImDrawList* dl, const UiLayout::Rect& r)
   {
      dl->AddLine(ImVec2(r.x, r.y), ImVec2(r.Right(), r.y), Surface::Ink(Surface::Tone::Hover), tok::border_hairline);
   }
   inline void Strip(ImDrawList* dl, const UiLayout::Rect& r)
   {
      dl->AddRectFilled(ImVec2(r.x, r.y), ImVec2(r.Right(), r.Bottom()), Ink(tok::alpha_fill_rest * 0.5f), tok::radius_control);
   }

   // A layer's sound: what has played (solid), and from the playhead on what plays if nothing changes (outline
   // only). `cut` is the column a waiting change lands on; past it nothing is drawn, because that sound does not
   // exist yet.
   inline void Wave(ImDrawList* dl, const UiLayout::Rect& r, const std::vector<float>& peaks, const std::vector<float>& again,
                    int columns, int cut, ImU32 hue)
   {
      const float step = r.w / (float)std::max(1, columns);
      const float mid = r.CenterY(), half = r.h * 0.5f;
      float top = tok::alpha_fill_rest;
      for (float v : peaks)
         top = std::max(top, v);
      for (float v : again)
         top = std::max(top, v);
      for (size_t i = 0; i < peaks.size(); i++)
      {
         const float a = std::max(peaks[i] / top * half, tok::border_hairline * 0.5f);
         const float x = r.x + step * (float)i;
         dl->AddRectFilled(ImVec2(x, mid - a), ImVec2(x + std::max(step, tok::border_hairline), mid + a), hue);
      }
      for (size_t i = 0; i < again.size(); i++)
      {
         const int col = (int)(peaks.size() + i);
         if (cut >= 0 && col >= cut)
            break;
         const float a = again[i] / top * half, b = (i + 1 < again.size() ? again[i + 1] : again[i]) / top * half;
         const float x = r.x + step * (float)col;
         dl->AddLine(ImVec2(x, mid - a), ImVec2(x + step, mid - b), hue, tok::border_hairline);
         dl->AddLine(ImVec2(x, mid + a), ImVec2(x + step, mid + b), hue, tok::border_hairline);
      }
   }

   // A note: where it starts, how long it is, and how high (0 low to 1 high). Outlined when expected.
   inline void Note(ImDrawList* dl, const UiLayout::Rect& r, float from, float to, float high, ImU32 hue, bool expected)
   {
      const float y = r.Bottom() - tok::space_1 - tok::space_1 - high * (r.h - tok::space_3);
      const ImVec2 a(r.x + from * r.w, y), b(r.x + std::max(to * r.w - tok::border_hairline, from * r.w + tok::space_1), y + tok::space_1);
      if (expected)
         dl->AddRect(a, b, hue);
      else
         dl->AddRectFilled(a, b, hue);
   }

   // The bar and beat grid behind the lanes, the playhead, and where the change lands.
   inline void Upright(ImDrawList* dl, const UiLayout::Rect& r, float at, float alpha, bool strong)
   {
      const float x = r.x + at * r.w;
      dl->AddLine(ImVec2(x, r.y), ImVec2(x, r.Bottom()), Ink(alpha), strong ? tok::space_0_5 : tok::border_hairline);
   }
}
