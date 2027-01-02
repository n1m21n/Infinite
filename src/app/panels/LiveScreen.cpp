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
      bool Change(ImDrawList* dl, const UiLayout::Rect& area)
      {
         const Edit* next = Waiting();
         const Edit* e = next != nullptr ? next : Latest();
         if (e == nullptr)
            return false;
         const double barSeconds = Transport::Instance().BeatsPerBar() * 60.0 / std::max(1.0, (double)Transport::Instance().Tempo());
         const double now = ImGui::GetTime();
         if (next == nullptr)
         {
            if (sMarked != e->id)
               sMarked = e->id, sMarkedAt = now;
            const bool settled = !e->result.empty() && e->result != "landed";
            // A refusal or a take-back stays twice as long: it is the thing to understand.
            if (now - sMarkedAt > kHoldBars * barSeconds * (settled ? 2.0 : 1.0))
               return false;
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

         const size_t says = e->wants.empty() ? 0 : 1;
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
         if (says > 0)
         {
            std::string aim;
            for (const std::string& want : e->wants)
               aim += (aim.empty() ? std::string(I18n::T("Aim: ")) : std::string(", ")) + want;
            LiveParts::Text(dl, ImVec2(r.x + pad, y), aim, tok::alpha_head, UiType::Size::Body, UiType::Weight::Regular, r.w - pad - pad);
         }
         return true;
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

   namespace
   {
      int sTakeWhat = 2;           // Take: 0 sound, 1 picture, 2 both

      // The names of what is in the picture, small, with the one being changed marked.
      void PictureNames(ImDrawList* dl, ImVec2 at, float maxH)
      {
         const PictureLayers view = ReadPictureLayers();
         if (view.layers.empty() && view.alsoChanging.empty())
            return;
         const float pad = tok::space_3;
         const float row = LiveParts::LineHeight(UiType::Size::Body) + tok::space_1;
         // Rows are kept back for "more" and for the change further down.
         const int fit = std::max(1, (int)((maxH - pad - pad) / row - tok::live_names_spare));
         const int shown = std::min((int)view.layers.size(), fit);
         const int rows = shown + ((int)view.layers.size() > shown ? 1 : 0) + (view.alsoChanging.empty() ? 0 : 1);
         const UiLayout::Rect r{ at.x, at.y, tok::live_names_w, pad + pad + row * (float)rows };
         LiveParts::Card(dl, r);
         float y = r.y + pad;
         for (int i = 0; i < shown; i++, y += row)
         {
            const PictureLayer& layer = view.layers[i];
            LiveParts::Chip(dl, ImVec2(r.x + pad, y), LiveParts::Hue(i), row - tok::space_1);
            const float x = r.x + pad + tok::space_4;
            LiveParts::Text(dl, ImVec2(x, y), layer.name, layer.changing ? 1.0f : tok::alpha_head, UiType::Size::Body,
                            layer.changing ? UiType::Weight::Semibold : UiType::Weight::Regular, r.Right() - x - pad - (layer.changing ? tok::live_flag_w : 0.0f));
            if (layer.changing)
               LiveParts::Flag(dl, ImVec2(r.Right() - pad - tok::live_flag_w, y), I18n::T("changing"));
         }
         if ((int)view.layers.size() > shown)
         {
            LiveParts::Text(dl, ImVec2(r.x + pad, y), "+" + std::to_string((int)view.layers.size() - shown) + " " + I18n::T("more"), tok::alpha_head);
            y += row;
         }
         if (!view.alsoChanging.empty())
            LiveParts::Text(dl, ImVec2(r.x + pad, y), std::string(I18n::T("changing: ")) + view.alsoChanging, 1.0f, UiType::Size::Body,
                            UiType::Weight::Semibold, r.w - pad - pad);
      }

      // Above the buttons: that it is recording, or where the last take went.
      void TakeStatus(ImDrawList* dl, ImVec2 at)
      {
         std::string text;
         if (Recording())
         {
            const int s = (int)RecordedSeconds();
            text = std::string(I18n::T("Recording")) + "  " + std::to_string(s / 60) + (s % 60 < 10 ? ":0" : ":") + std::to_string(s % 60);
         }
         else if (!TakeNote().empty() && ImGui::GetTime() - TakeNoteAt() < tok::live_note_seconds)
            text = TakeNote();
         if (text.empty())
            return;
         const float pad = tok::space_3;
         const float dot = Recording() ? tok::space_4 : 0.0f;
         const float h = LiveParts::LineHeight(UiType::Size::Body) + pad + pad;
         const UiLayout::Rect r{ at.x, at.y - h, LiveParts::TextWidth(text, UiType::Size::Body, UiType::Weight::Regular) + pad + pad + dot, h };
         LiveParts::Card(dl, r);
         if (Recording())
            LiveParts::RecordDot(dl, ImVec2(r.x + pad + tok::space_1, r.CenterY()));
         LiveParts::Text(dl, ImVec2(r.x + pad + dot, r.y + pad), text, 1.0f);
      }

      float sScroll = 0.0f;        // of the layers, when they do not all fit
      int sScrolledFor = -1;       // the edit the view has already jumped to

      // One layer: its name on the left, its notes on their own strip, its sound on the strip below.
      void Layer(ImDrawList* dl, const UiLayout::Rect& r, const UiLayout::Rect& names, const Lanes& view, const Lane& lane, int index)
      {
         const double span = view.to - view.from;
         const auto at = [&](double beat) { return (float)((beat - view.from) / span); };
         const float nowAt = at(view.now);
         const bool lands = view.change >= 0.0 && view.change < view.to;
         const int cut = lands && lane.changing ? (int)(at(view.change) * (float)view.columns) : -1;
         const ImU32 hue = LiveParts::Hue(index);
         const float row = LiveParts::LineHeight(UiType::Size::Body);

         LiveParts::Chip(dl, ImVec2(names.x, names.y), hue, row);
         const float textX = names.x + tok::space_4;
         LiveParts::Text(dl, ImVec2(textX, names.y), lane.name, 1.0f, UiType::Size::Body, UiType::Weight::Semibold, names.Right() - textX);
         float y = names.y + row;
         if (!lane.from.empty())
         {
            LiveParts::Text(dl, ImVec2(textX, y), std::string(I18n::T("from ")) + lane.from, tok::alpha_head, UiType::Size::Body,
                            UiType::Weight::Regular, names.Right() - textX);
            y += row;
         }
         if (lane.changing)
            LiveParts::Flag(dl, ImVec2(textX, y), view.change >= 0.0 ? I18n::T("about to change") : I18n::T("changed"));

         // A layer nothing sends notes to (a sampler, a drone) is all sound.
         const bool hasNotes = !lane.notes.empty();
         const float noteH = hasNotes ? r.h * tok::live_notes_ratio : 0.0f;
         const UiLayout::Rect notes{ r.x, r.y, r.w, noteH };
         const UiLayout::Rect sound{ r.x, r.y + noteH + (hasNotes ? tok::space_1 : 0.0f), r.w, r.h - noteH - (hasNotes ? tok::space_1 : 0.0f) };
         if (cut >= 0)
            LiveParts::Landing(dl, r, std::clamp(at(view.change), 0.0f, 1.0f));
         if (hasNotes)
         {
            LiveParts::Strip(dl, notes);
            int lo = 127, hi = 0;
            for (const Blip& n : lane.notes)
               lo = std::min(lo, n.pitch), hi = std::max(hi, n.pitch);
            const auto high = [&](int pitch) { return hi > lo ? (float)(pitch - lo) / (float)(hi - lo) : 0.5f; };
            for (const Blip& n : lane.notes)
            {
               LiveParts::Note(dl, notes, at(n.beat), std::min(nowAt, at(n.beat + n.length)), high(n.pitch), hue, false);
               // The same note a bar on, if it is still ahead and no change comes first.
               const double again = n.beat + view.beatsPerBar;
               if (again > view.now && again < view.to && (cut < 0 || again < view.change))
                  LiveParts::Note(dl, notes, at(again), at(again + n.length), high(n.pitch), hue, true);
            }
            // The pitches the strip spans, so a person can read it.
            const std::string range = LiveParts::PitchName(lo) + (hi > lo ? " - " + LiveParts::PitchName(hi) : "");
            const float w = LiveParts::TextWidth(range, UiType::Size::Body, UiType::Weight::Regular);
            LiveParts::Text(dl, ImVec2(names.Right() - w, names.Bottom() - row), range, tok::alpha_head);
         }
         LiveParts::Wave(dl, sound, lane.peaks, lane.again, view.columns, cut, hue);
      }

      // With no picture, the music is the show: a layer an instrument, past to the left of the playhead,
      // what is coming to the right of it.
      void Sound(ImDrawList* dl, const UiLayout::Rect& area)
      {
         const Lanes view = ReadLanes();
         const float pad = tok::space_3;
         const float row = LiveParts::LineHeight(UiType::Size::Body);
         LiveParts::Card(dl, area);
         if (view.lanes.empty())
         {
            LiveParts::Text(dl, ImVec2(area.x + pad, area.y + pad), I18n::T("Nothing is making sound yet"), tok::alpha_head);
            return;
         }
         const float namesW = area.w * tok::live_names_ratio;
         const UiLayout::Rect grid{ area.x + pad + namesW, area.y + pad + row + tok::space_2, area.w - pad - pad - namesW,
                                    area.h - pad - pad - (row + tok::space_2) - (row + tok::space_2) };
         const double span = view.to - view.from;
         const auto at = [&](double beat) { return (float)((beat - view.from) / span); };
         const float nowAt = at(view.now);

         // Layers share the height; past their smallest readable size the list scrolls.
         const int count = (int)view.lanes.size();
         const float laneH = std::clamp(grid.h / (float)count, (float)tok::live_layer_min_h, (float)tok::live_layer_max_h);
         const float most = std::max(0.0f, laneH * (float)count - grid.h);
         sScroll -= LiveParts::Wheel(area) * laneH * tok::live_wheel_step;
         if (const Edit* next = Waiting(); next != nullptr && next->id != sScrolledFor)
            for (int i = 0; i < count; i++)
               if (view.lanes[i].changing)
               {
                  // Bring what the agent is about to change into view, once.
                  sScroll = std::clamp(sScroll, laneH * (float)(i + 1) - grid.h, laneH * (float)i);
                  sScrolledFor = next->id;
                  break;
               }
         sScroll = std::clamp(sScroll, 0.0f, most);

         for (double beat = std::ceil(view.from); beat < view.to; beat += 1.0)
         {
            const bool bar = std::fmod(beat, view.beatsPerBar) == 0.0;
            LiveParts::Upright(dl, grid, at(beat), bar ? tok::alpha_fill_on : tok::alpha_fill_rest, false);
            if (bar)
               LiveParts::Text(dl, ImVec2(grid.x + at(beat) * grid.w + tok::space_1, area.y + pad),
                               std::to_string((int)(beat / view.beatsPerBar) + 1), tok::alpha_head);
         }
         int changing = 0;
         for (const Lane& lane : view.lanes)
            changing += lane.changing ? 1 : 0;
         std::string total = std::to_string(count) + " " + I18n::T("layers");
         if (changing > 0)
            total += ", " + std::to_string(changing) + " " + I18n::T("changing");
         LiveParts::Text(dl, ImVec2(area.x + pad, area.y + pad), total, 1.0f, UiType::Size::Body, UiType::Weight::Semibold, namesW - pad);

         int above = 0, below = 0;
         LiveParts::Clip(dl, { area.x, grid.y, area.w, grid.h });
         for (int i = 0; i < count; i++)
         {
            const float top = grid.y + laneH * (float)i - sScroll;
            above += top + laneH * 0.5f < grid.y ? 1 : 0;
            below += top + laneH * 0.5f > grid.Bottom() ? 1 : 0;
            if (top > grid.Bottom() || top + laneH < grid.y)
               continue;
            const UiLayout::Rect r{ grid.x, top + tok::space_2, grid.w, laneH - tok::space_3 };
            Layer(dl, r, { area.x + pad, r.y, namesW - tok::space_3, r.h }, view, view.lanes[i], i);
            LiveParts::Rule(dl, { area.x + pad, top, area.w - pad - pad, laneH });
         }
         LiveParts::Unclip(dl);

         LiveParts::Upright(dl, grid, nowAt, 1.0f, true);
         const float foot = grid.Bottom() + tok::space_2;
         if (above + below > 0)
         {
            const std::string more = std::to_string(above) + " " + I18n::T("above") + ", " + std::to_string(below) + " " +
                                     I18n::T("below: scroll");
            LiveParts::Text(dl, ImVec2(area.x + pad, foot), more, 1.0f, UiType::Size::Body, UiType::Weight::Regular, namesW);
         }
         LiveParts::Text(dl, ImVec2(grid.x, foot), I18n::T("played"), tok::alpha_head);
         std::string ahead = I18n::T("outline: last bar again, if nothing changes");
         if (view.change >= 0.0 && view.change < view.to)
            ahead = std::string(I18n::T("changes here: ")) + view.changeSays;
         LiveParts::Text(dl, ImVec2(grid.x + nowAt * grid.w + tok::space_2, foot), ahead, tok::alpha_head,
                         UiType::Size::Body, UiType::Weight::Regular, grid.w * (1.0f - nowAt) - tok::space_2);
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
      const bool picture = tex != 0 && out->GetOutputWidth() > 0 && out->GetOutputHeight() > 0;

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
                               sCode ? I18n::T("Hide code") : I18n::T("Show code"), I18n::T("Exit"),
                               Recording() ? I18n::T("Stop recording") : I18n::T("Record"),
                               sTakeWhat == 0 ? I18n::T("Sound only") : sTakeWhat == 1 ? I18n::T("Picture only") : I18n::T("Sound and picture") };
      const char* keys[] = { "live.pause", "live.take", "live.back", "live.code", "live.exit", "live.record", "live.record.what" };
      // With no picture there is only sound to record, and while recording the choice is made.
      const int count = picture && !Recording() ? 7 : 6;
      float width[7], total = tok::space_2;
      for (int i = 0; i < count; i++)
         total += (width[i] = TextButton::WidthFor(labels[i])) + tok::space_2;
      const float buttonH = tok::control_h;
      const UiLayout::Rect bar{ all.x + pad, all.Bottom() - pad - buttonH - (tok::space_2 + tok::space_2), total, buttonH + (tok::space_2 + tok::space_2) };
      LiveParts::Card(dl, bar);
      float x = bar.x + tok::space_2;
      int clicked = -1;
      // Exit stays at the far end, whatever else is in the row.
      const int order[] = { 0, 1, 2, 3, 5, 6, 4 };
      for (int i : order)
      {
         if (i >= count)
            continue;
         if (TextButton::Draw(keys[i], { x, bar.y + tok::space_2, width[i], buttonH }, labels[i]))
            clicked = i;
         x += width[i] + tok::space_2;
      }

      const float side = std::min(tok::app_state_perf_panel_width, all.w * tok::live_side_ratio);
      const float senses = side * 0.4f;
      const UiLayout::Rect heard{ all.Right() - pad - side, bar.y - tok::space_3 - senses, side, senses };
      // With no picture the layers already show the sound, so only the change card stands beside them.
      if (picture)
         Senses(dl, heard);
      const float floorY = picture ? heard.y - tok::space_3 : bar.y - tok::space_3;
      // Beside the layers an empty column reads as something missing, so it says there is nothing waiting.
      if (!Change(dl, { heard.x, all.y + pad, side, floorY - all.y - pad }) && !picture)
      {
         const float h = LiveParts::LineHeight(UiType::Size::Body) + tok::space_3 + tok::space_3;
         const UiLayout::Rect quiet{ heard.x, floorY - h, side, h };
         LiveParts::Card(dl, quiet);
         LiveParts::Text(dl, ImVec2(quiet.x + tok::space_4, quiet.y + tok::space_3), I18n::T("No change waiting"), tok::alpha_head);
      }

      TakeStatus(dl, ImVec2(bar.x, bar.y - tok::space_2));
      if (picture)
      {
         const float top = all.y + pad + tok::live_lanes_top;
         PictureNames(dl, ImVec2(all.x + pad, top), bar.y - tok::space_3 - tok::live_lanes_top - top);
      }
      if (!picture)
      {
         // Between the beat card and the buttons, beside the cards on the right.
         const float top = all.y + pad + tok::live_lanes_top;
         Sound(dl, { all.x + pad, top, heard.x - tok::space_3 - all.x - pad, bar.y - tok::space_3 - top });
      }

      std::string said;
      if (clicked == 0)
         SetPaused(!Paused());
      else if (clicked == 1)
         SetTakenOver(!TakenOver());
      else if (clicked == 2)
         Back(said);
      else if (clicked == 3 || LiveParts::ToggledCode())
         sCode = !sCode;
      if (clicked == 5)
      {
         if (Recording())
            StopTake();
         else
            StartTake(picture ? (Take)sTakeWhat : Take::Sound);
      }
      else if (clicked == 6)
         sTakeWhat = (sTakeWhat + 1) % 3;
      if (clicked == 4 || LiveParts::Dismissed())
      {
         StopTake();   // a take never runs on where nothing shows it
         ShowScreen(false);
      }
      LiveParts::End();
   }
}
