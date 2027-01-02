// The screen a person watches while an agent codes live (docs/plans/live-coding/README.md): the picture behind,
// the change that is coming or just landed, what the agent heard and saw, and the ways to stop it.
// Nothing here blinks; a mark appears once and fades once.
#include "app/graph/Live.h"

#include "app/AppShared.h"
#include "app/ui/design/UiType.h"
#include "app/ui/design/components/LiveParts.h"
#include "app/ui/design/components/TextButton.h"
#include "app/ui/design/components/Thumb.h"
#include "core/Transport.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace app::live
{
   namespace
   {
      constexpr double kHoldBars = 2;  // a landed change stays marked this long (README)
      constexpr size_t kMost = 1000;   // lines compared

      bool sCode = true;
      int sMarked = -1;
      size_t sVerdicts = 0;
      double sMarkedAt = 0.0;

      struct Line
      {
         std::string text;
         bool changed = false;
      };

      std::vector<std::string> Split(const std::string& s)
      {
         std::vector<std::string> out(1);
         for (char c : s)
            if (c == '\n')
               out.emplace_back();
            else if (c == '\t')
               out.back() += "   ";
            else if (c != '\r')
               out.back() += c;
         return out;
      }

      // Only the lines that really differ are marked (longest common subsequence), each with a line of the code
      // around it; the stretches between are left out.
      std::vector<Line> Diff(const std::string& before, const std::string& after)
      {
         const std::vector<std::string> a = Split(before), b = Split(after);
         const size_t n = std::min(a.size(), kMost), m = std::min(b.size(), kMost);
         std::vector<int> len((n + 1) * (m + 1), 0);
         const auto at = [&](size_t i, size_t j) -> int& { return len[i * (m + 1) + j]; };
         for (size_t i = n; i-- > 0;)
            for (size_t j = m; j-- > 0;)
               at(i, j) = a[i] == b[j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
         std::vector<bool> changed(m, true);
         for (size_t i = 0, j = 0; i < n && j < m;)
            if (a[i] == b[j])
               changed[j] = false, i++, j++;
            else if (at(i + 1, j) >= at(i, j + 1))
               i++;
            else
               j++;
         std::vector<Line> out;
         size_t shown = 0;   // one past the last line taken
         for (size_t j = 0; j < m && out.size() < (size_t)tok::live_code_lines; j++)
         {
            if (!(changed[j] || (j > 0 && changed[j - 1]) || (j + 1 < m && changed[j + 1])))
               continue;
            if (!out.empty() && j > shown)
               out.push_back({ "...", false });
            out.push_back({ b[j], changed[j] });
            shown = j + 1;
         }
         return out;
      }

      // The one change worth reading: the one still waiting, or else the last to land while it is fresh.
      void Change(ImDrawList* dl, const UiLayout::Rect& area)
      {
         const Edit* next = Waiting();
         const Edit* e = next != nullptr ? next : Latest();
         if (e == nullptr)
            return;
         const double barSeconds = Transport::Instance().BeatsPerBar() * 60.0 / std::max(1.0, (double)Transport::Instance().Tempo());
         const double now = ImGui::GetTime();
         if (next == nullptr)
         {
            // The verdicts arrive a bar later: the card comes back for them.
            if (sMarked != e->id || sVerdicts != e->verdicts.size())
               sMarked = e->id, sVerdicts = e->verdicts.size(), sMarkedAt = now;
            const bool settled = !e->result.empty() && e->result != "landed";
            // A refusal or a take-back stays twice as long: it is the thing to understand.
            if (now - sMarkedAt > kHoldBars * barSeconds * (settled ? 2.0 : 1.0))
               return;
         }
         const std::vector<Line> lines = sCode && !e->after.empty() ? Diff(e->before, e->after) : std::vector<Line>();

         std::string state;
         if (next != nullptr)
            state = Paused() ? I18n::T("Held") : std::string(I18n::T("Next, in beats: ")) + std::to_string((int)std::ceil(BeatsLeft(*e)));
         else if (e->result.empty() || e->result == "landed")
            state = I18n::T("Just changed");
         else
         {
            state = e->result;
            state[0] = (char)std::toupper((unsigned char)state[0]);
            state = state.substr(0, state.find('\n'));
         }

         const float pad = tok::space_4;
         const float row = LiveParts::LineHeight(UiType::Size::Body) + tok::space_1;
         const float mono = LiveParts::MonoLine();

         const size_t says = next != nullptr ? 0 : e->verdicts.size();
         const float h = pad + pad + row + row + mono * (float)lines.size() + row * (float)says + (lines.empty() ? 0.0f : tok::space_2);
         const UiLayout::Rect r{ area.x, area.Bottom() - h, area.w, h };
         LiveParts::Card(dl, r);
         float y = r.y + pad;
         LiveParts::Text(dl, ImVec2(r.x + pad, y), state, tok::alpha_head, UiType::Size::Body, UiType::Weight::Semibold, r.w - (pad + pad));
         y += row;
         LiveParts::Text(dl, ImVec2(r.x + pad, y), e->label + (e->node.empty() ? "" : "  ·  " + e->node), 1.0f,
              UiType::Size::Body, UiType::Weight::Medium, r.w - (pad + pad));
         y += row + (lines.empty() ? 0.0f : tok::space_2);

         // The mark eases in once, when the change lands, and stays.
         const float in = next != nullptr ? 0.0f : std::min(1.0f, (float)((now - sMarkedAt) / tok::motion_hover_out));
         for (const Line& line : lines)
         {
            LiveParts::Code(dl, r, y, line.text, line.changed, next != nullptr, in);
            y += mono;
         }
         for (size_t i = 0; i < says; i++, y += row)
            LiveParts::Text(dl, ImVec2(r.x + pad, y), e->verdicts[i], tok::alpha_head, UiType::Size::Body, UiType::Weight::Regular, r.w - pad - pad);
      }

      // The last bar's score in plain words: the number, the chords, and what is out of range.
      void Rating(ImDrawList* dl, const UiLayout::Rect& area)
      {
         const score::Bar* b = LastBar();
         if (b == nullptr || b->points < 0)
            return;
         std::vector<std::string> lines;
         if (!b->chords.empty())
            lines.push_back(std::string(I18n::T("Chords: ")) + b->chords);
         for (const score::Part& part : b->parts)
            if (part.points < 80)
               lines.push_back(part.name + ": " + part.word);
         if (lines.empty() || (lines.size() == 1 && !b->chords.empty()))
            lines.push_back(I18n::T("Everything in range. Not a judge of taste."));
         const float pad = tok::space_3;
         const float row = LiveParts::LineHeight(UiType::Size::Body) + tok::space_1;
         const float head = LiveParts::LineHeight(UiType::Size::Display, UiType::Weight::Semibold);
         const UiLayout::Rect r{ area.x, area.y, area.w, pad + pad + head + tok::space_2 + row * (float)lines.size() };
         LiveParts::Card(dl, r);
         float y = r.y + pad;
         LiveParts::Text(dl, ImVec2(r.x + pad, y), std::string(I18n::T("Score ")) + std::to_string(b->points) + I18n::T("  ·  bar ") + std::to_string(b->number),
                         1.0f, UiType::Size::Display, UiType::Weight::Semibold, r.w - pad - pad);
         y += head + tok::space_2;
         for (const std::string& line : lines)
         {
            LiveParts::Text(dl, ImVec2(r.x + pad, y), line, tok::alpha_head, UiType::Size::Body, UiType::Weight::Regular, r.w - pad - pad);
            y += row;
         }
      }

      // What the agent heard and saw the last time it did.
      void Senses(ImDrawList* dl, const UiLayout::Rect& r)
      {
         const Sensed& s = AgentSensed();
         LiveParts::Card(dl, r);
         const float pad = tok::space_3;
         const float half = (r.w - pad - pad - pad) * 0.5f;
         const float top = r.y + pad;
         const double now = ImGui::GetTime();
         const auto ago = [&](double at) { return std::to_string((int)(now - at)) + I18n::T(" s ago"); };

         float x = r.x + pad;
         float y = top + LiveParts::Text(dl, ImVec2(x, top), s.heardAt < 0.0 ? I18n::T("Agent has not listened") : std::string(I18n::T("Agent heard, ")) + ago(s.heardAt),
                              tok::alpha_head, UiType::Size::Caption, UiType::Weight::Semibold, half) + tok::space_2;
         const float bottom = r.Bottom() - pad;
         if (s.heard.any)
         {
            LiveParts::Wave(dl, { x, y, half, bottom - y - tok::space_4 }, s.heard.envelope);
            const std::string level = s.heard.peakDb <= -70.0f ? std::string(I18n::T("Silent"))
                                      : std::string(I18n::T("Peak dB: ")) + std::to_string((int)std::lround(s.heard.peakDb));
            LiveParts::Text(dl, ImVec2(x, bottom - tok::space_4 + tok::space_1), level, tok::alpha_head, UiType::Size::Caption);
         }

         x += half + pad;
         y = top + LiveParts::Text(dl, ImVec2(x, top), s.sawAt < 0.0 ? I18n::T("Agent has not looked") : std::string(I18n::T("Agent saw, ")) + ago(s.sawAt),
                        tok::alpha_head, UiType::Size::Caption, UiType::Weight::Semibold, half) + tok::space_2;
         if (s.picture != 0 && s.width > 0 && s.height > 0)
         {
            const float scale = std::min(half / (float)s.width, (bottom - y) / (float)s.height);
            Thumb::Add(dl, (ImTextureID)(intptr_t)s.picture, ImVec2(x, y), ImVec2(x + s.width * scale, y + s.height * scale));
         }
      }
   }

   void DrawScreen()
   {
      if (!ScreenShown())
         return;
      if (!LiveParts::Begin())
      {
         LiveParts::End();
         return;
      }
      const ImGuiViewport* view = ImGui::GetMainViewport();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const UiLayout::Rect all{ view->Pos.x, view->Pos.y, view->Size.x, view->Size.y };

      // The picture, letterboxed, as large as it goes.
      INode* out = nullptr;
      for (const GraphNode& gn : gNodes)
         if (dynamic_cast<OutputNode*>(gn.node.get()) != nullptr)
         {
            out = gn.node.get();
            break;
         }
      const unsigned int tex = out != nullptr ? out->GetOutputTexture() : 0;
      if (tex != 0 && out->GetOutputWidth() > 0 && out->GetOutputHeight() > 0)
      {
         const float scale = std::min(all.w / out->GetOutputWidth(), all.h / out->GetOutputHeight());
         const float w = out->GetOutputWidth() * scale, h = out->GetOutputHeight() * scale;
         const ImVec2 at(all.CenterX() - w * 0.5f, all.CenterY() - h * 0.5f);
         Thumb::Add(dl, (ImTextureID)(intptr_t)tex, at, ImVec2(at.x + w, at.y + h), ImVec2(0, 1), ImVec2(1, 0));
      }

      const float pad = tok::space_4;

      // Top left: where the music is.
      {
         const Transport& t = Transport::Instance();
         const double perBar = std::max(1.0, t.BeatsPerBar()), beats = t.Beats();
         const int beat = (int)std::fmod(beats, perBar);
         const std::string where = std::string(TakenOver() ? I18n::T("You have it") : I18n::T("Live")) + "   " +
                                   std::to_string((int)(beats / perBar) + 1) + " . " + std::to_string(beat + 1) +
                                   (t.IsPlaying() ? "" : std::string("   ") + I18n::T("stopped"));
         const float textW = LiveParts::TextWidth(where, UiType::Size::Display, UiType::Weight::Semibold);
         const float textH = LiveParts::LineHeight(UiType::Size::Display, UiType::Weight::Semibold);
         const UiLayout::Rect r{ all.x + pad, all.y + pad, std::max(textW, LiveParts::BeatsWidth((int)perBar)) + (pad + pad),
                                 textH + (pad + pad) + tok::space_3 };
         LiveParts::Card(dl, r);
         LiveParts::Text(dl, ImVec2(r.x + pad, r.y + pad), where, 1.0f, UiType::Size::Display, UiType::Weight::Semibold);
         LiveParts::Beats(dl, ImVec2(r.x + pad, r.Bottom() - pad), (int)perBar, beat);
      }

      // Bottom: the buttons, then the change above the senses on the right.
      const char* labels[] = { Paused() ? I18n::T("Resume changes") : I18n::T("Pause changes"),
                               TakenOver() ? I18n::T("Hand back") : I18n::T("Take over"), I18n::T("Go back"),
                               sCode ? I18n::T("Hide code") : I18n::T("Show code"), I18n::T("Exit") };
      const char* keys[] = { "live.pause", "live.take", "live.back", "live.code", "live.exit" };
      float width[5], total = tok::space_2;
      for (int i = 0; i < 5; i++)
         total += (width[i] = TextButton::WidthFor(labels[i])) + tok::space_2;
      const float buttonH = tok::control_h;
      const UiLayout::Rect bar{ all.x + pad, all.Bottom() - pad - buttonH - (tok::space_2 + tok::space_2), total, buttonH + (tok::space_2 + tok::space_2) };
      LiveParts::Card(dl, bar);
      float x = bar.x + tok::space_2;
      int clicked = -1;
      for (int i = 0; i < 5; i++)
      {
         if (TextButton::Draw(keys[i], { x, bar.y + tok::space_2, width[i], buttonH }, labels[i]))
            clicked = i;
         x += width[i] + tok::space_2;
      }

      const float side = std::min(tok::app_state_perf_panel_width, all.w * tok::live_side_ratio);
      const float senses = side * 0.4f;
      const UiLayout::Rect heard{ all.Right() - pad - side, bar.y - tok::space_3 - senses, side, senses };
      Senses(dl, heard);
      Rating(dl, { heard.x, all.y + pad, side, heard.y });
      Change(dl, { heard.x, all.y + pad, side, heard.y - tok::space_3 - all.y - pad });

      std::string said;
      if (clicked == 0)
         SetPaused(!Paused());
      else if (clicked == 1)
         SetTakenOver(!TakenOver());
      else if (clicked == 2)
         Back(said);
      else if (clicked == 3 || LiveParts::ToggledCode())
         sCode = !sCode;
      if (clicked == 4 || LiveParts::Dismissed())
         ShowScreen(false);
      LiveParts::End();
   }
}
