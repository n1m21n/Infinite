// Surface: the drawn chrome under hand-laid panels (chat, mixer, perf). One fill ladder in ink, one edge pair,
// one hairline, one pane, one popup, an accent wash, a dot and a text mark, so panels that place their own
// rects still draw them with the kit's look. B3 of docs/plans/one-kit: chrome goes here, never raw draw calls.
#pragma once
#include "app/AppShared.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/Tokens.gen.h"
#include "core/CategoryColors.h"
#include "imgui.h"

namespace Surface
{
   // The fill ladder, quietest first. Band: a resting group behind rows. Rest: a card or chip at rest.
   // Row: a hovered row or a raised card. Hover / Press: a control under the pointer. On: a chosen item.
   enum class Tone { Band, Rest, Row, Hover, Press, On };

   inline float Alpha(Tone t)
   {
      switch (t)
      {
         case Tone::Band: return tok::alpha_band;
         case Tone::Rest: return tok::alpha_fill_rest;
         case Tone::Row: return tok::alpha_row_hover;
         case Tone::Hover: return tok::alpha_fill_hover;
         case Tone::Press: return tok::alpha_fill_press;
         case Tone::On: return tok::alpha_fill_on;
      }
      return tok::alpha_fill_rest;
   }
   inline ImU32 Ink(Tone t) { return tok::TextTint(Alpha(t)); }
   // Rest when idle, `hot` when hovered: the usual pair for a card that lifts under the pointer.
   inline Tone Lift(bool hovered, Tone rest = Tone::Rest, Tone hot = Tone::Hover) { return hovered ? hot : rest; }

   inline void Well(ImDrawList* dl, ImVec2 a, ImVec2 b, Tone t, float r = tok::radius_control, ImDrawFlags f = 0)
   {
      dl->AddRectFilled(a, b, Ink(t), r, f);
   }
   // The outline round a card or tile: 12% ink at rest, 16% when hot (the divider weight), one rule stroke.
   inline void Edge(ImDrawList* dl, ImVec2 a, ImVec2 b, bool hot = false, float r = tok::radius_control, ImDrawFlags f = 0)
   {
      dl->AddRect(a, b, tok::TextTint(hot ? tok::alpha_divider : tok::opacity_12), r, f, tok::stroke_rule);
   }
   // A hairline between two points, in the divider look.
   inline void Rule(ImDrawList* dl, ImVec2 a, ImVec2 b)
   {
      dl->AddLine(a, b, tok::TextTint(tok::alpha_divider), tok::stroke_rule);
   }
   // The flat ground of a terminal-like pane (chat body, rail, transcript).
   inline void Pane(ImDrawList* dl, ImVec2 a, ImVec2 b, float r = 0.0f, ImDrawFlags f = 0)
   {
      dl->AddRectFilled(a, b, tok::U32(tok::terminal_bg, CategoryColors::IsThemeLight()), r, f);
   }
   // A floating bubble drawn by hand (a selection toolbar): the popup ground and border.
   inline void Popup(ImDrawList* dl, ImVec2 a, ImVec2 b, float r = tok::radius_control)
   {
      dl->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_PopupBg), r);
      dl->AddRect(a, b, ImGui::GetColorU32(ImGuiCol_Border), r, 0, tok::stroke_rule);
   }
   // The accent wash: hovered or selected item in the accent colour.
   inline void Accent(ImDrawList* dl, ImVec2 a, ImVec2 b, bool selected, float r = tok::radius_control, ImDrawFlags f = 0)
   {
      dl->AddRectFilled(a, b, ImGui::GetColorU32(selected ? app::AccentEmphasisSelected() : app::AccentEmphasisHover()), r, f);
   }
   // The accent outline round a chosen chip.
   inline void AccentEdge(ImDrawList* dl, ImVec2 a, ImVec2 b, float r = tok::radius_control)
   {
      dl->AddRect(a, b, ImGui::GetColorU32(app::AccentEmphasisSelected()), r, 0, tok::stroke_rule);
   }
   // A solid bar in a role colour (a reply's accent edge, a busy stripe).
   inline void Bar(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float r = 0.0f, ImDrawFlags f = 0)
   {
      dl->AddRectFilled(a, b, col, r, f);
   }
   // A stroked line or open path in a given colour (a menu bar's bottom edge, a hand-drawn tick).
   inline void Line(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float stroke) { dl->AddLine(a, b, col, stroke); }
   inline void Path(ImDrawList* dl, const ImVec2* pts, int n, ImU32 col, float stroke) { dl->AddPolyline(pts, n, col, 0, stroke); }
   // An outline in a given colour and stroke (a focus ring round a live view).
   inline void Frame(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float r, float stroke) { dl->AddRect(a, b, col, r, 0, stroke); }
   inline void Dot(ImDrawList* dl, ImVec2 c, float r, ImU32 col) { dl->AddCircleFilled(c, r, col); }
   inline void Ring(ImDrawList* dl, ImVec2 c, float r, ImU32 col) { dl->AddCircle(c, r, col, 0, tok::stroke_rule); }

   // Text placed by hand (a centred initial, a caption inside a drawn tile). The wrapped form takes a font.
   inline void Text(ImDrawList* dl, ImVec2 p, ImU32 col, const char* s, const char* end = nullptr) { dl->AddText(p, col, s, end); }
   inline void Text(ImDrawList* dl, ImFont* font, float size, ImVec2 p, ImU32 col, const char* s, const char* end = nullptr,
                    float wrap = 0.0f)
   {
      dl->AddText(font, size, p, col, s, end, wrap);
   }

   // Step marks: a tick for done, a dash for not started, centred on `m` with half-width `r`.
   inline void Tick(ImDrawList* dl, ImVec2 m, float r, ImU32 col, float stroke)
   {
      const ImVec2 pts[tok::chat_line_num_points] = { ImVec2(m.x - r, m.y), ImVec2(m.x - r * tok::chat_step_row_ratio, m.y + r * tok::chat_step_row_y),
                                                       ImVec2(m.x + r, m.y - r * tok::chat_line_x) };
      dl->AddPolyline(pts, tok::chat_line_num_points, col, 0, stroke);
   }
   inline void Dash(ImDrawList* dl, ImVec2 m, float r, ImU32 col, float stroke)
   {
      dl->AddLine(ImVec2(m.x - r, m.y), ImVec2(m.x + r, m.y), col, stroke);
   }
}
