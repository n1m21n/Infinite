// The screen a person watches while an agent codes live (docs/plans/live-coding/README.md): the picture behind,
// the change that is coming or just landed, what the agent heard and saw, and the ways to stop it.
// Nothing here blinks; a mark appears once and fades once.
#include "app/graph/Live.h"

#include "app/AppShared.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiFmt.h"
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
         const std::vector<Line> lines = Prefs().code && !e->after.empty() ? Diff(e->before, e->after) : std::vector<Line>();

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
         LiveParts::Text(dl, ImVec2(r.x + pad, y), e->label + (e->node.empty() ? "" : ", " + e->node), 1.0f,
              UiType::Size::Body, UiType::Weight::Medium, r.w - (pad + pad));
         y += row + (lines.empty() ? 0.0f : tok::space_2);

         // The mark eases in once, when the change lands, and stays.
         const float in = next != nullptr ? 0.0f : std::min(1.0f, (float)((now - sMarkedAt) / tok::motion_hover_out));
         for (const Line& line : lines)
         {
            LiveParts::Code(dl, r, y, line.text, line.changed, !e->before.empty(), next != nullptr ? 1.0f : in);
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
            if (layer.uid != 0 && LiveParts::Hit(dl, ("##picture" + std::to_string(i)).c_str(), { r.x + tok::space_1, y, r.w - tok::space_2, row }))
               OpenLayer(layer.uid);
            const float x = r.x + pad;
            const char* mark = layer.held ? I18n::T("yours") : layer.changing ? I18n::T("changing") : nullptr;
            LiveParts::Text(dl, ImVec2(x, y), layer.name, 1.0f, UiType::Size::Body,
                            mark != nullptr ? UiType::Weight::Semibold : UiType::Weight::Regular, r.Right() - x - pad - (mark != nullptr ? tok::live_flag_w : 0.0f));
            if (mark != nullptr)
               LiveParts::Flag(dl, ImVec2(r.Right() - pad - tok::live_flag_w, y), mark);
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
         const float h = LiveParts::LineHeight(UiType::Size::Body) + pad + pad;
         const UiLayout::Rect r{ at.x, at.y - h, LiveParts::TextWidth(text, UiType::Size::Body, UiType::Weight::Regular) + pad + pad, h };
         LiveParts::Card(dl, r);
         LiveParts::Text(dl, ImVec2(r.x + pad, r.y + pad), text, 1.0f, UiType::Size::Body,
                         Recording() ? UiType::Weight::Semibold : UiType::Weight::Regular);
      }

      bool sDrawingChat = false;
      float sScroll = 0.0f;        // of the layers, when they do not all fit
      int sScrolledFor = -1;       // the edit the view has already jumped to

      // One layer: its name on the left, its notes on their own strip, its sound on the strip below.
      void Layer(ImDrawList* dl, const UiLayout::Rect& r, const UiLayout::Rect& names, const Lanes& view, const Lane& lane)
      {
         const double span = view.to - view.from;
         const auto at = [&](double beat) { return (float)((beat - view.from) / span); };
         const float nowAt = at(view.now);
         const bool lands = view.change >= 0.0 && view.change < view.to;
         const int cut = lands && lane.changing ? (int)(at(view.change) * (float)view.columns) : -1;
         const ImU32 hue = LiveParts::Hue(lane.shade);
         const float row = LiveParts::LineHeight(UiType::Size::Body);

         if (LiveParts::Hit(dl, ("##lane" + std::to_string(lane.uid)).c_str(), { names.x - tok::space_1, names.y, names.w, row + tok::space_1 }))
            OpenLayer(lane.uid);
         LiveParts::Text(dl, ImVec2(names.x, names.y), lane.name, 1.0f, UiType::Size::Body, UiType::Weight::Semibold, names.w);
         float y = names.y + row + tok::space_2;
         const float buttons = DrawLayerButtons(names.x, y, lane.uid, true);
         if (lane.input)
            DrawLoopButton(names.x + buttons + tok::space_1, y, lane.uid);
         y += tok::control_h + tok::space_2;
         // The fader, with the layer's level in it, and its pan.
         Mix mix = LayerMix(lane.uid);
         const float pan = (float)tok::live_pan_w, fader = names.w - pan - tok::space_2;
         const UiFmt::Str db = UiFmt::DbOffset(VolumeDb(mix.volume));
         bool mixed = LiveParts::Volume(("##vol" + std::to_string(lane.uid)).c_str(), { names.x, y, fader, tok::live_mix_h }, mix.volume,
                                       Mix::kUnity, lane.level, lane.clipped, mix.volume <= 0.0f ? I18n::T("Silent") : db.c);
         mixed |= LiveParts::Pan(("##pan" + std::to_string(lane.uid)).c_str(), { names.x + fader + tok::space_2, y, pan, tok::live_mix_h },
                                 mix.pan, I18n::T("Pan"));
         if (mixed)
            SetLayerMix(lane.uid, mix);
         y += tok::live_mix_h + tok::space_2;
         if (lane.changing && y + row <= names.Bottom())
            LiveParts::Flag(dl, ImVec2(names.x, y), view.change >= 0.0 ? I18n::T("about to change") : I18n::T("changed"));

         // A layer nothing sends notes to (a sampler, a drone) is all sound.
         const bool hasNotes = !lane.notes.empty() && Prefs().notes;
         const float noteH = hasNotes ? (Prefs().sound ? r.h * tok::live_notes_ratio : r.h) : 0.0f;
         const UiLayout::Rect notes{ r.x, r.y, r.w, noteH };
         const UiLayout::Rect sound{ r.x, r.y + noteH + (hasNotes ? tok::space_1 : 0.0f), r.w, r.h - noteH - (hasNotes ? tok::space_1 : 0.0f) };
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
         }
         if (Prefs().sound)
            LiveParts::Wave(dl, sound, lane.peaks, lane.again, view.columns, cut, lane.muted ? LiveParts::Faded(hue) : hue);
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
            // A first visit: what this is for, and the one thing to press.
            float y = area.y + pad;
            LiveParts::Text(dl, ImVec2(area.x + pad, y), I18n::T("Nothing is making sound yet"), 1.0f, UiType::Size::Body, UiType::Weight::Semibold);
            y += row + tok::space_2;
            LiveParts::Text(dl, ImVec2(area.x + pad, y), I18n::T("Ask your agent for a beat: its layers show up here, and you mix them."), tok::alpha_head);
            y += row + tok::space_3;
            const char* next = ChatAnyAgentReady() ? I18n::T("Open chat") : I18n::T("Connect an agent");
            if (!ChatShown() && TextButton::Draw("live.empty.chat", { area.x + pad, y, TextButton::WidthFor(next), tok::control_h }, next,
                                                 TextButton::Kind::Primary))
               ShowChat(true);
            return;
         }
         const float namesW = tok::live_head_w;
         const UiLayout::Rect grid{ area.x + pad + namesW, area.y + pad + row + tok::space_2, area.w - pad - pad - namesW,
                                    area.h - pad - pad - (row + tok::space_2) };
         const double span = view.to - view.from;
         const auto at = [&](double beat) { return (float)((beat - view.from) / span); };
         const float nowAt = at(view.now);

         const int count = (int)view.lanes.size();
         const float sizes[] = { tok::live_layer_small_h, tok::live_layer_min_h, tok::live_layer_max_h };
         // Layers share the height up to the chosen size and never shrink below the small one.
         const float laneH = std::clamp(grid.h / (float)count, sizes[Prefs().size], sizes[Prefs().size] * tok::live_layer_stretch);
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
            Layer(dl, r, { area.x + pad, r.y, namesW - tok::space_3, r.h }, view, view.lanes[i]);
            LiveParts::Rule(dl, { area.x + pad, top, area.w - pad - pad, laneH });
         }
         LiveParts::Unclip(dl);

         LiveParts::Upright(dl, grid, nowAt, 1.0f, true);
         // Only what the picture of the music cannot say: that layers are out of view, and what lands next.
         if (above + below > 0)
            LiveParts::Text(dl, ImVec2(area.x + pad, area.y + pad), "+" + std::to_string(above + below) + " " + I18n::T("more"), tok::alpha_head);
         if (view.change >= 0.0 && view.change < view.to)
            LiveParts::Text(dl, ImVec2(grid.x + at(view.change) * grid.w + tok::space_2, grid.Bottom() - row), view.changeSays, 1.0f,
                            UiType::Size::Body, UiType::Weight::Semibold, grid.w * (1.0f - at(view.change)) - tok::space_2);
      }
   }

   void DrawScreen()
   {
      if (!ScreenShown())
         return;
      const ImGuiViewport* view = ImGui::GetMainViewport();
      const float beside = ChatShown() ? std::min((float)tok::live_chat_w, view->Size.x * 0.5f) : 0.0f;
      if (!LiveParts::Begin(beside))
      {
         LiveParts::End();
         return;
      }
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const UiLayout::Rect all{ view->Pos.x, view->Pos.y, view->Size.x - beside, view->Size.y };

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
      if (Prefs().layers && tex != 0)
         LiveParts::Card(dl, all);   // the layers stand on their own ground, not over the picture
      const bool picture = tex != 0 && out->GetOutputWidth() > 0 && out->GetOutputHeight() > 0;

      // Top left: where the music is, play and tempo, and the level of the whole mix.
      {
         Transport& t = Transport::Instance();
         const double perBar = std::max(1.0, t.BeatsPerBar()), beats = t.Beats();
         const int beat = (int)std::fmod(beats, perBar);
         const std::string where = std::string(TakenOver() ? I18n::T("You have it") : I18n::T("Live")) + "   " +
                                   std::to_string((int)(beats / perBar) + 1) + " . " + std::to_string(beat + 1);
         const float textW = LiveParts::TextWidth(where, UiType::Size::Display, UiType::Weight::Semibold);
         const float textH = LiveParts::LineHeight(UiType::Size::Display, UiType::Weight::Semibold);
         const float play = tok::control_h, tempoW = tok::live_tempo_w, meterW = tok::live_meter_w;
         const float controls = play + tok::space_1 + tempoW + tok::space_3 + meterW;
         const UiLayout::Rect r{ all.x + pad, all.y + pad, std::max({ textW, LiveParts::BeatsWidth((int)perBar), controls }) + (pad + pad),
                                 textH + (pad + pad) + tok::space_3 + tok::space_2 + tok::control_h };
         LiveParts::Card(dl, r);
         LiveParts::Text(dl, ImVec2(r.x + pad, r.y + pad), where, 1.0f, UiType::Size::Display, UiType::Weight::Semibold);
         LiveParts::Beats(dl, ImVec2(r.x + pad, r.y + pad + textH + tok::space_3), (int)perBar, beat);
         const float y = r.Bottom() - pad - tok::control_h;
         if (LiveParts::Icon("live.play", { r.x + pad, y, play, play }, t.IsPlaying() ? IconsInfinite::StopFill : IconsInfinite::PlayFill,
                             t.IsPlaying() ? I18n::T("Stop") : I18n::T("Play")))
            t.TogglePlay();
         float bpm = t.Tempo();
         const UiFmt::Str face = UiFmt::Bpm(bpm);
         if (LiveParts::Number("live.tempo", { r.x + pad + play + tok::space_1, y, tempoW, tok::control_h }, bpm, 20.0f, 300.0f, face.c,
                               I18n::T("Tempo: drag sideways")))
            t.SetTempo(bpm);
         bool clipped = false;
         const float level = MasterLevel(clipped);
         LiveParts::LevelBar({ r.x + pad + play + tok::space_1 + tempoW + tok::space_3, y + (tok::control_h - tok::live_mix_h) * 0.5f, meterW,
                            tok::live_mix_h }, level, clipped);
      }

      // The transport: icons in groups (record | the agent | the screen | leave), their names on hover.
      Settings& prefs = Prefs();
      const bool layers = !picture || prefs.layers;
      struct Button
      {
         int what;
         const char* key;
         const char* glyph;
         const char* tip;
         bool on;
         int group;
      };
      const bool taking = Recording() && RecordingLayer() == 0;
      std::vector<Button> buttons = {
         { 5, "live.record", nullptr, taking ? I18n::T("Stop recording") : I18n::T("Record"), taking, 0 },
         { 0, "live.pause", Paused() ? IconsInfinite::PlayFill : IconsInfinite::PauseFill, Paused() ? I18n::T("Resume the agent's changes") : I18n::T("Hold the agent's changes"), Paused(), 1 },
         { 1, "live.take", IconsInfinite::Hand, TakenOver() ? I18n::T("Hand back to the agent") : I18n::T("Take over"), TakenOver(), 1 },
         { 2, "live.back", IconsInfinite::UndoBrush, I18n::T("Take back the last change"), false, 1 },
         { 10, "live.history", IconsInfinite::History, I18n::T("History"), SideShown() == Side::History, 1 },
         { 8, "live.add", IconsInfinite::Plus, I18n::T("Add sound"), SideShown() == Side::Add, 2 },
      };
      if (picture)
         buttons.push_back({ 7, "live.view", prefs.layers ? IconsInfinite::Eye : IconsInfinite::Layers, prefs.layers ? I18n::T("Show picture") : I18n::T("Show layers"), false, 2 });
      buttons.push_back({ 11, "live.chat", IconsInfinite::Chat, I18n::T("Chat"), ChatShown(), 2 });
      buttons.push_back({ 9, "live.settings", IconsInfinite::Settings, I18n::T("Settings"), SideShown() == Side::Settings, 2 });
      buttons.push_back({ 4, "live.exit", IconsInfinite::Close, I18n::T("Leave the live screen"), false, 3 });
      const float buttonH = tok::control_h;
      const float groups = (float)buttons.back().group;
      const float total = (float)buttons.size() * (buttonH + tok::space_1) + groups * tok::space_3 + tok::space_2 + tok::space_1;
      const UiLayout::Rect bar{ all.x + pad, all.Bottom() - pad - buttonH - (tok::space_2 + tok::space_2), total, buttonH + (tok::space_2 + tok::space_2) };
      LiveParts::Card(dl, bar);
      float x = bar.x + tok::space_2;
      float addX = x, settingsX = x, historyX = x;   // where their popups stand
      int clicked = -1, group = 0;
      for (const Button& b : buttons)
      {
         if (b.group != group)
            x += tok::space_3, group = b.group;
         addX = b.what == 8 ? x : addX;
         settingsX = b.what == 9 ? x : settingsX;
         historyX = b.what == 10 ? x : historyX;
         // Record is the desk's R, as on a layer.
         const UiLayout::Rect key{ x, bar.y + tok::space_2, buttonH, buttonH };
         if (b.what == 5 ? LiveParts::Letter(b.key, key, "R", b.tip, b.on, tok::Role(tok::col::state_err))
                         : LiveParts::Icon(b.key, key, b.glyph, SideShown() == Side::None || SideShown() == Side::Layer ? b.tip : nullptr, b.on))
            clicked = b.what;
         x += buttonH + tok::space_1;
      }

      const float side = std::min(tok::app_state_perf_panel_width, all.w * tok::live_side_ratio);
      const float senses = side * tok::live_senses_ratio;
      const float right = all.Right() - pad - side;
      // An opened layer is a strip along the bottom; everything above it makes room.
      const bool dock = SideShown() == Side::Layer;
      float floorY = bar.y - tok::space_3;
      const float dockY = floorY - tok::live_dock_h;
      if (dock)
         floorY = dockY - tok::space_3;
      // The take's status stands on the bar, or on the strip when there is one.
      const float statusY = dock ? floorY : bar.y - tok::space_2;

      const float top = all.y + pad + tok::live_lanes_top;
      // The layers are the main thing and take the whole width.
      const float wide = all.w - pad - pad;
      if (layers)
         Sound(dl, { all.x + pad, top, wide, floorY - top });
      else if (prefs.names)
         PictureNames(dl, ImVec2(all.x + pad, top), floorY - tok::live_lanes_top - top);

      float columnFloor = floorY;
      // With no picture the layers already show the sound, so only the change card stands beside them.
      if (picture && !layers && prefs.senses && !dock && (AgentSensed().heardAt >= 0.0 || AgentSensed().sawAt >= 0.0))
      {
         Senses(dl, { right, columnFloor - senses, side, senses });
         columnFloor -= senses + tok::space_3;
      }
      // A change waiting or just landed shows as a card in the corner, over the part still to come.
      if (prefs.change)
         Change(dl, { right, all.y + pad, side, columnFloor - all.y - pad });

      TakeStatus(dl, ImVec2(bar.x, statusY));
      if (dock)
         DrawDock(all.x + pad, dockY, all.w - pad - pad, tok::live_dock_h);
      else if (SideShown() != Side::None)
         DrawPopup(std::min(SideShown() == Side::Add ? addX : SideShown() == Side::History ? historyX : settingsX,
                            all.Right() - pad - PopupWidth(SideShown())),
                   bar.y - tok::space_2, bar.y - all.y - pad - tok::space_3);

      std::string said;
      if (clicked == 0)
         SetPaused(!Paused());
      else if (clicked == 1)
         SetTakenOver(!TakenOver());
      else if (clicked == 2)
         PersonBack(said);
      else if (clicked == 5)
      {
         if (Recording())
            StopTake();
         else
            StartTake(picture ? (Take)prefs.take : Take::Sound);
      }
      else if (clicked == 7)
         prefs.layers = !prefs.layers;
      else if (clicked == 8)
         ShowSide(SideShown() == Side::Add ? Side::None : Side::Add);
      else if (clicked == 9)
         ShowSide(SideShown() == Side::Settings ? Side::None : Side::Settings);
      else if (clicked == 11)
         ShowChat(!ChatShown());
      else if (clicked == 10)
         ShowSide(SideShown() == Side::History ? Side::None : Side::History);
      if (LiveParts::ToggledCode())
         prefs.code = !prefs.code;
      // Escape closes the chat first, whichever of the two has the keyboard.
      const bool escaped = ChatShown() && LiveParts::Escaped();
      if (escaped)
         ShowChat(false);
      const bool dismissed = !escaped && LiveParts::Dismissed();
      if (dismissed && SideShown() != Side::None)
         ShowSide(Side::None);
      else if (clicked == 4 || dismissed)
      {
         StopTake();   // a take never runs on where nothing shows it
         ShowScreen(false);
         ShowChat(false);
      }
      LiveParts::End();

      // The same chat as the panel's: same conversation, same agent, same half-typed line.
      if (beside > 0.0f && ScreenShown())
      {
         if (LiveParts::BeginBeside(beside))
         {
            sDrawingChat = true;
            DrawChatPanel();
            sDrawingChat = false;
         }
         LiveParts::End();
      }
   }

   bool DrawingChat() { return sDrawingChat; }
}
