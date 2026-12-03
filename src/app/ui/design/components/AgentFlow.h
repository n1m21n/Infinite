// AgentFlow: the live view of who is working in a chat (docs/plans/band). Two shapes from one data set:
//  Strip   a row of agent chips under the chat header when the chat is docked (narrow)
//  Canvas  chat -> agents -> patch, three columns of glass cards joined by cables, when the chat is wide
// The caller collects the state (runs, thread, patch); this file only draws it and reports what was clicked.
// Colour stays quiet: text tints for everything idle, the accent only on a working agent, record red on errors
// and Stop. Cards are the chat's own glass (the composer's well and hairline); ports are PinDot cable pins.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include "app/AppShared.h"
#include "core/I18n.h"
#include "app/ui/design/UiInteract.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/UiType.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/components/ChipButton.h"
#include "app/ui/design/components/PinDot.h"
#include "app/ui/design/components/Tip.h"

namespace AgentFlow
{
   struct Agent
   {
      std::string id;        // the @handle ("claude", "codex", ...)
      std::string name;      // shown name
      std::string line;      // its last step or reply, one line
      bool working = false;
      bool error = false;
      bool canStop = false;  // a live run the caller can stop
      double elapsed = 0.0;  // seconds, while working
      int steps = 0;
      int edits = 0;
      bool delegate = false; // works only through another agent (Field Coder): shown, never @mentioned
   };

   struct Summary
   {
      std::string intent;    // the latest thing the user asked, one line
      int nodes = 0;         // nodes in the patch
      int changes = 0;       // edits the agents made in this thread
   };

   // What was clicked this frame: an agent to @mention, an agent to stop, or Stop all.
   struct Action
   {
      int mention = -1;
      int stop = -1;
      bool stopAll = false;
   };

   using AvatarFn = void (*)(ImDrawList* dl, ImVec2 centre, float radius, const std::string& id);

   inline bool Wide(float width) { return width >= tok::agent_flow_wide_min; }

   namespace detail
   {
      inline ImU32 Accent() { return ImGui::GetColorU32(app::AccentEmphasisSelected()); }
      inline ImU32 Dim() { return ImGui::GetColorU32(ImGuiCol_TextDisabled); }
      inline ImU32 Text() { return ImGui::GetColorU32(ImGuiCol_Text); }

      // The chat's glass card; a working card gets an accent edge, an errored one a red edge.
      inline void Card(ImDrawList* dl, ImVec2 mn, ImVec2 mx, bool on, bool error, bool isLight)
      {
         const float r = tok::radius_container;
         dl->AddRectFilled(mn, mx, tok::U32(tok::terminal_bg, isLight), r);
         dl->AddRectFilled(mn, mx, tok::TextTint(on ? tok::agent_flow_card_on_shade : tok::agent_flow_card_fill_shade), r);
         const ImU32 edge = error ? tok::WithAlpha(tok::V4(tok::action_record, isLight), tok::agent_flow_edge_on_shade)
                          : on    ? tok::WithAlpha(app::AccentEmphasisSelected(), tok::agent_flow_edge_on_shade)
                                  : tok::TextTint(tok::agent_flow_edge_idle_shade);
         dl->AddRect(mn, mx, edge, r, 0, on || error ? tok::stroke_ring : tok::agent_flow_card_stroke);
      }

      // A status word in a small well, right-aligned so it ends at `right`. Returns its left edge.
      inline float Pill(ImDrawList* dl, float right, float y, const char* text, bool on, ImU32 textCol)
      {
         UiType::Scope cap(UiType::Size::Caption);
         const ImVec2 ts = ImGui::CalcTextSize(text);
         const float w = ts.x + tok::space_3, x = right - w;
         dl->AddRectFilled(ImVec2(x, y), ImVec2(right, y + tok::control_h),
                           on ? tok::WithAlpha(app::AccentEmphasisSelected(), tok::alpha_fill_on) : tok::TextTint(tok::alpha_fill_rest),
                           tok::radius_control);
         dl->AddText(ImVec2(std::round(x + (w - ts.x) * 0.5f), std::round(y + (tok::control_h - ts.y) * 0.5f)), textCol, text);
         return x;
      }

      // One line of text clipped with an ellipsis between x0 and x1.
      inline void Line(ImDrawList* dl, float x0, float x1, float y, ImU32 col, const char* text)
      {
         ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(col));
         ImGui::RenderTextEllipsis(dl, ImVec2(x0, y), ImVec2(x1, y + ImGui::GetFontSize()), x1, text, nullptr, nullptr);
         ImGui::PopStyleColor();
      }

      // The node canvas's cable shape: a horizontal S from an output to an input.
      inline void Cable(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float thickness)
      {
         const float dx = std::max(tok::space_5, std::abs(b.x - a.x) * tok::agent_flow_cable_bend);
         dl->AddBezierCubic(a, ImVec2(a.x + dx, a.y), ImVec2(b.x - dx, b.y), b, col, thickness);
      }

      inline const char* Status(const Agent& a, char* buf, size_t n)
      {
         if (a.working)
            std::snprintf(buf, n, "%s", UiFmt::Clock(a.elapsed).c);
         else
            std::snprintf(buf, n, "%s", a.error ? I18n::T("Error") : (a.steps > 0 || a.edits > 0 ? I18n::T("Done") : I18n::T("Ready")));
         return buf;
      }
   }

   // The docked strip: one chip per agent (lit while it works), Stop all at the right while anything runs.
   inline Action Strip(float width, const Agent* agents, int n, bool isLight)
   {
      Action act;
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 o = ImGui::GetCursorScreenPos();
      const float h = tok::agent_flow_strip_h, y = o.y + (h - tok::control_h) * 0.5f;
      dl->AddRectFilled(o, ImVec2(o.x + width, o.y + h), tok::TextTint(tok::alpha_band));
      dl->AddLine(ImVec2(o.x, o.y + h - tok::px_align), ImVec2(o.x + width, o.y + h - tok::px_align), ImGui::GetColorU32(tok::Hairline(isLight)));
      UiType::Scope cap(UiType::Size::Caption);
      float right = o.x + width - tok::space_2;
      bool anyWorking = false;
      for (int i = 0; i < n; ++i)
         anyWorking = anyWorking || agents[i].working;
      if (anyWorking)
      {
         right -= tok::agent_flow_stop_w;
         ImGui::SetCursorScreenPos(ImVec2(right, y));
         const ImVec4 red = tok::V4(tok::action_record, isLight);
         if (ChipButton::Draw((std::string(I18n::T("Stop all")) + "##flowstopall").c_str(), true, tok::control_h, tok::agent_flow_stop_w, false, &red))
            act.stopAll = true;
         right -= tok::space_2;
      }
      float x = o.x + tok::space_2;
      for (int i = 0; i < n; ++i)
      {
         const Agent& a = agents[i];
         const float w = ImGui::CalcTextSize(a.name.c_str()).x + tok::space_4;
         if (x + w > right)
            break;
         ImGui::SetCursorScreenPos(ImVec2(x, y));
         if (ChipButton::Draw((a.name + "##flowchip_" + a.id).c_str(), a.working, tok::control_h, w, !a.working) && !a.delegate)
            act.mention = i;
         if (ImGui::IsItemHovered())
         {
            if (a.delegate)
               Tip::Show("%s", I18n::T("Edits the chat hands to the local model"));
            else
               Tip::Show(I18n::T("Talk to @%s"), a.id.c_str());
         }
         x += w + tok::space_1;
      }
      ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + h));
      return act;
   }

   // The wide canvas: Chat on the left, one card per agent in the middle, the patch on the right.
   inline Action Canvas(ImVec2 size, const Agent* agents, int n, const Summary& sum, AvatarFn avatar, bool isLight)
   {
      using namespace detail;
      Action act;
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 o = ImGui::GetCursorScreenPos(), end(o.x + size.x, o.y + size.y);
      int working = 0;
      for (int i = 0; i < n; ++i)
         working += agents[i].working ? 1 : 0;

      // Ground: the chat's well with the canvas's dot grid, and a hairline where the chat column starts.
      dl->AddRectFilled(o, end, tok::U32(tok::terminal_bg, isLight), tok::radius_control);
      dl->PushClipRect(o, end, true);
      const ImU32 dot = tok::TextTint(isLight ? tok::alpha_rule_light : tok::alpha_rule_dark);
      for (float gx = o.x + tok::space_3; gx < end.x; gx += tok::space_5)
         for (float gy = o.y + tok::agent_flow_top_h + tok::space_3; gy < end.y; gy += tok::space_5)
            dl->AddCircleFilled(ImVec2(gx, gy), tok::stroke_rule, dot);
      dl->PopClipRect();
      dl->AddLine(ImVec2(end.x - tok::px_align, o.y), ImVec2(end.x - tok::px_align, end.y), ImGui::GetColorU32(tok::Hairline(isLight)));

      // Title row: what this is, how many are working, and Stop all while any are.
      const float topH = tok::agent_flow_top_h;
      dl->AddRectFilled(o, ImVec2(end.x, o.y + topH), tok::TextTint(tok::alpha_band));
      dl->AddLine(ImVec2(o.x, o.y + topH - tok::px_align), ImVec2(end.x, o.y + topH - tok::px_align), ImGui::GetColorU32(tok::Hairline(isLight)));
      {
         UiType::Scope head(UiType::Size::Body, UiType::Weight::Medium);
         dl->AddText(ImVec2(o.x + tok::space_3, o.y + (topH - ImGui::GetFontSize()) * 0.5f), Text(), I18n::T("Agents"));
      }
      float right = end.x - tok::space_2;
      if (working > 0)
      {
         right -= tok::agent_flow_stop_w;
         ImGui::SetCursorScreenPos(ImVec2(right, o.y + (topH - tok::control_h) * 0.5f));
         UiType::Scope cap(UiType::Size::Caption);
         const ImVec4 red = tok::V4(tok::action_record, isLight);
         if (ChipButton::Draw((std::string(I18n::T("Stop all")) + "##flowcanvasstop").c_str(), true, tok::control_h, tok::agent_flow_stop_w, false, &red))
            act.stopAll = true;
         right -= tok::space_2;
         char buf[32];
         std::snprintf(buf, sizeof buf, I18n::T("%d working"), working);
         const float w = ImGui::CalcTextSize(buf).x;
         dl->AddText(ImVec2(right - w, o.y + (topH - ImGui::GetFontSize()) * 0.5f), Accent(), buf);
      }

      // Columns: chat | gap | agents | gap | patch (the patch column drops out when narrow).
      const float padX = tok::space_4;
      const float availW = std::max(tok::agent_flow_avail_min, size.x - 2.0f * padX);
      const bool showPatch = availW >= tok::agent_flow_patch_min;
      const float cols = showPatch ? 2.0f : 1.0f;
      const float chatW = std::clamp(availW * tok::agent_flow_chat_frac, tok::agent_flow_chat_w_min, tok::agent_flow_chat_w_max);
      const float patchW = showPatch ? tok::agent_flow_patch_w : 0.0f;
      const float gapX = std::clamp((availW - chatW - patchW - tok::agent_flow_agent_w_min) / cols, tok::agent_flow_gap_min, tok::agent_flow_gap_max);
      const float agentW = std::clamp(availW - chatW - patchW - gapX * cols, tok::agent_flow_agent_w_min, tok::agent_flow_agent_w_max);
      const float flowW = chatW + agentW + patchW + gapX * cols;
      const float chatX = o.x + padX + std::max(0.0f, (availW - flowW) * 0.5f);
      const float agentX = chatX + chatW + gapX, patchX = agentX + agentW + gapX;

      // Rows: every card is one height; the agent stack centres in the area, the side cards on its middle.
      const float cardH = tok::agent_flow_card_h, gapY = tok::space_3;
      const float areaY = o.y + topH + tok::space_4;
      const float areaH = std::max(tok::agent_flow_area_h_min, size.y - topH - tok::space_5);
      const float stackH = n * cardH + std::max(0, n - 1) * gapY;
      const float stackY = areaY + std::max(0.0f, (areaH - stackH) * tok::agent_flow_stack_top_frac);
      const float midY = stackY + stackH * 0.5f;
      const ImVec2 chatOut(chatX + chatW, midY), patchIn(patchX, midY);

      // Cables first, under the cards: lit while the agent works, quiet once it has done something, faint before.
      const ImU32 quiet = tok::TextTint(tok::agent_flow_wire_shade), faint = tok::TextTint(tok::agent_flow_wire_idle_shade);
      for (int i = 0; i < n; ++i)
      {
         const Agent& a = agents[i];
         const float cy = stackY + i * (cardH + gapY) + cardH * 0.5f;
         const bool used = a.steps > 0 || a.edits > 0;
         const ImU32 in = a.error ? tok::U32(tok::action_record, isLight) : (a.working ? Accent() : (used ? quiet : faint));
         Cable(dl, chatOut, ImVec2(agentX, cy), in, a.working ? tok::stroke_wire : tok::stroke_rule);
         if (showPatch)
            Cable(dl, ImVec2(agentX + agentW, cy), patchIn, a.working ? Accent() : (a.edits > 0 ? quiet : faint),
                  a.working ? tok::stroke_wire : tok::stroke_rule);
      }

      const float pad = tok::space_3;
      const float row1 = tok::space_2;                                 // title row, control tall
      const float row2 = row1 + tok::control_h + tok::space_2;         // one line of body text
      const float row3 = row2 + ImGui::GetFontSize() + tok::space_1;   // one line of caption

      // Chat card: what was asked, who it went to.
      {
         const float y = midY - cardH * 0.5f;
         const ImVec2 mn(chatX, y), mx(chatX + chatW, y + cardH);
         Card(dl, mn, mx, working > 0, false, isLight);
         const float pillX = Pill(dl, mx.x - pad, y + row1, working > 0 ? I18n::T("Running") : I18n::T("Ready"), working > 0, working > 0 ? Accent() : Dim());
         glyph::Draw(dl, ImVec2(mn.x + pad + tok::icon_sm * 0.5f, y + row1 + tok::control_h * 0.5f), tok::icon_sm,
                     working > 0 ? Accent() : tok::TextTint(tok::alpha_text_soft), IconsInfinite::Chat);
         {
            UiType::Scope head(UiType::Size::Body, UiType::Weight::Semibold);
            Line(dl, mn.x + pad + tok::icon_sm + tok::space_2, pillX - tok::space_1, y + row1 + (tok::control_h - ImGui::GetFontSize()) * 0.5f, Text(), I18n::T("Chat"));
         }
         UiType::Scope cap(UiType::Size::Caption);
         Line(dl, mn.x + pad, mx.x - pad, y + row2, Text(), sum.intent.empty() ? I18n::T("Ask in the chat, or @mention an agent") : sum.intent.c_str());
         char buf[32];
         std::snprintf(buf, sizeof buf, n == 1 ? I18n::T("%d agent") : I18n::T("%d agents"), n);
         Line(dl, mn.x + pad, mx.x - pad, y + row3, Dim(), buf);
         PinDot::Cable(dl, chatOut, false, isLight, true);
      }

      // Agent cards: avatar, name, status; its last step; what it did. Click the card to @mention it.
      for (int i = 0; i < n; ++i)
      {
         const Agent& a = agents[i];
         const float y = stackY + i * (cardH + gapY);
         const ImVec2 mn(agentX, y), mx(agentX + agentW, y + cardH);
         ImGui::SetCursorScreenPos(mn);
         ImGui::PushID(i);
         // The card's hit area stops above the Stop row, so Stop never also mentions the agent.
         const float hitH = a.canStop ? cardH - pad - tok::control_h : cardH;
         const bool clicked = UiInteract::Hit("##flowcard", ImVec2(agentW, hitH));
         const bool hovered = ImGui::IsItemHovered();
         ImGui::PopID();
         Card(dl, mn, mx, a.working || hovered, a.error, isLight);
         char st[32];
         const ImU32 stCol = a.working ? Accent() : (a.error ? tok::U32(tok::action_record, isLight) : Dim());
         const float pillX = Pill(dl, mx.x - pad, y + row1, Status(a, st, sizeof st), a.working, stCol);
         const float avR = tok::pin_r_cable;
         if (avatar != nullptr)
            avatar(dl, ImVec2(mn.x + pad + avR, y + row1 + tok::control_h * 0.5f), avR, a.id);
         {
            UiType::Scope head(UiType::Size::Body, UiType::Weight::Medium);
            Line(dl, mn.x + pad + 2.0f * avR + tok::space_2, pillX - tok::space_1, y + row1 + (tok::control_h - ImGui::GetFontSize()) * 0.5f, Text(), a.name.c_str());
         }
         UiType::Scope cap(UiType::Size::Caption);
         Line(dl, mn.x + pad, mx.x - pad, y + row2, Text(), a.line.empty() ? I18n::T("Idle") : a.line.c_str());
         char meta[48];
         if (a.edits > 0 && a.steps > 0)
            std::snprintf(meta, sizeof meta, I18n::T("%d edits, %d steps"), a.edits, a.steps);
         else if (a.edits > 0)
            std::snprintf(meta, sizeof meta, a.edits == 1 ? I18n::T("%d edit") : I18n::T("%d edits"), a.edits);
         else if (a.steps > 0)
            std::snprintf(meta, sizeof meta, a.steps == 1 ? I18n::T("%d step") : I18n::T("%d steps"), a.steps);
         else
            std::snprintf(meta, sizeof meta, "@%s", a.id.c_str());
         float metaRight = mx.x - pad;
         if (a.canStop)
         {
            const float sx = mx.x - pad - tok::agent_flow_stop_w;
            ImGui::SetCursorScreenPos(ImVec2(sx, y + cardH - pad - tok::control_h));
            ImGui::PushID(i);
            const ImVec4 red = tok::V4(tok::action_record, isLight);
            if (ChipButton::Draw((std::string(I18n::T("Stop")) + "##flowstop").c_str(), true, tok::control_h, tok::agent_flow_stop_w, false, &red))
               act.stop = i;
            ImGui::PopID();
            metaRight = sx - tok::space_1;
         }
         Line(dl, mn.x + pad, metaRight, y + cardH - pad - (tok::control_h + ImGui::GetFontSize()) * 0.5f,
              a.edits > 0 ? tok::TextTint(tok::alpha_text_soft) : Dim(), meta);
         if (clicked && !a.delegate)
            act.mention = i;
         if (hovered)
         {
            if (a.delegate)
               Tip::Show("%s", I18n::T("Edits the chat hands to the local model"));
            else
               Tip::Show(I18n::T("Talk to @%s"), a.id.c_str());
         }
         PinDot::Cable(dl, ImVec2(agentX, y + cardH * 0.5f), false, isLight, true);
         if (showPatch)
            PinDot::Cable(dl, ImVec2(agentX + agentW, y + cardH * 0.5f), false, isLight, true);
      }

      // Patch card: where the edits land.
      if (showPatch)
      {
         const float y = midY - cardH * 0.5f;
         const ImVec2 mn(patchX, y), mx(patchX + patchW, y + cardH);
         Card(dl, mn, mx, false, false, isLight);
         glyph::Draw(dl, ImVec2(mn.x + pad + tok::icon_sm * 0.5f, y + row1 + tok::control_h * 0.5f), tok::icon_sm,
                     tok::TextTint(tok::alpha_text_soft), IconsInfinite::Patch);
         {
            UiType::Scope head(UiType::Size::Body, UiType::Weight::Semibold);
            Line(dl, mn.x + pad + tok::icon_sm + tok::space_2, mx.x - pad, y + row1 + (tok::control_h - ImGui::GetFontSize()) * 0.5f, Text(), I18n::T("Patch"));
         }
         UiType::Scope cap(UiType::Size::Caption);
         char a[32], b[32];
         std::snprintf(a, sizeof a, sum.nodes == 1 ? I18n::T("%d node") : I18n::T("%d nodes"), sum.nodes);
         std::snprintf(b, sizeof b, sum.changes == 1 ? I18n::T("%d change") : I18n::T("%d changes"), sum.changes);
         Line(dl, mn.x + pad, mx.x - pad, y + row2, Text(), a);
         Line(dl, mn.x + pad, mx.x - pad, y + row3, sum.changes > 0 ? tok::TextTint(tok::alpha_text_soft) : Dim(), b);
         PinDot::Cable(dl, patchIn, false, isLight, true);
      }
      ImGui::SetCursorScreenPos(o);
      return act;
   }
}
