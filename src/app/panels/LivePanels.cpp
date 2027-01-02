// The panel on the right of the live screen: its settings, adding a sound as a layer, and one layer opened to be
// changed by hand while the agent carries on with the others. Drawing only; what a click does is LivePerson.cpp.
#include "app/graph/Live.h"

#include "app/AppShared.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/UiType.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/ui/design/components/LiveParts.h"
#include "app/ui/design/components/Switch.h"
#include "app/ui/design/components/TextButton.h"

#include <cmath>
#include <string>
#include <vector>

namespace app::live
{
   namespace
   {
      Side sSide = Side::None;
      uint64_t sLayer = 0;
      std::string sText;            // the code being edited
      uint64_t sTextOf = 0;
      bool sEdited = false;
      std::string sError;

      float RowHeight() { return tok::control_h + tok::space_1; }

      // One row of the panel: returns where it is and moves the cursor past it.
      UiLayout::Rect Row(float w, float h = 0.0f)
      {
         const ImVec2 at = ImGui::GetCursorScreenPos();
         const float high = h > 0.0f ? h : RowHeight();
         LiveParts::Take(w, high);
         return { at.x, at.y, w, high };
      }

      void Label(const std::string& text, float w, UiType::Weight weight = UiType::Weight::Regular, float alpha = 1.0f)
      {
         const UiLayout::Rect r = Row(w, LiveParts::LineHeight(UiType::Size::Body, weight) + tok::space_1);
         LiveParts::Text(ImGui::GetWindowDrawList(), ImVec2(r.x, r.y), text, alpha, UiType::Size::Body, weight, r.w);
      }

      bool Press(const char* key, float w, const std::string& label, bool enabled = true)
      {
         const UiLayout::Rect r = Row(w);
         // Only as wide as its words, so every row starts at the same edge.
         return TextButton::Draw(key, { r.x, r.y, std::min(r.w, TextButton::WidthFor(label.c_str())), tok::control_h }, label.c_str(),
                                 TextButton::Kind::Quiet, enabled);
      }

      // "Name ............ [switch]"
      bool Toggle(const char* id, float w, const char* name, bool& value)
      {
         const UiLayout::Rect r = Row(w);
         LiveParts::Text(ImGui::GetWindowDrawList(), ImVec2(r.x, r.y + tok::space_1), name, 1.0f, UiType::Size::Body, UiType::Weight::Regular,
                         r.w - Switch::kW - tok::space_2);
         const ImVec2 back = ImGui::GetCursorScreenPos();
         LiveParts::MoveTo(r.Right() - Switch::kW, r.y + tok::space_0_5);
         const bool changed = Switch::Box(id, &value);
         LiveParts::MoveTo(back.x, back.y);
         return changed;
      }

      // "Name ............ [value]": each press takes the next choice.
      bool Cycle(const char* key, float w, const char* name, const std::string& value)
      {
         const UiLayout::Rect r = Row(w);
         const float bw = std::min(r.w * 0.5f, TextButton::WidthFor(value.c_str()));
         LiveParts::Text(ImGui::GetWindowDrawList(), ImVec2(r.x, r.y + tok::space_1), name, 1.0f, UiType::Size::Body, UiType::Weight::Regular,
                         r.w - bw - tok::space_2);
         return TextButton::Draw(key, { r.Right() - bw, r.y, bw, tok::control_h }, value.c_str());
      }

      void Header(float w, const std::string& title)
      {
         const UiLayout::Rect r = Row(w);
         const float bw = tok::control_h;
         LiveParts::Text(ImGui::GetWindowDrawList(), ImVec2(r.x, r.y + tok::space_1), title, 1.0f, UiType::Size::Body, UiType::Weight::Semibold,
                         r.w - bw - tok::space_2);
         if (LiveParts::Icon("live.side.close", { r.Right() - bw, r.y, bw, bw }, IconsInfinite::Close, I18n::T("Close")))
            ShowSide(Side::None);
      }

      void SettingsRows(float w)
      {
         Settings& s = Prefs();
         Header(w, I18n::T("Settings"));
         const char* sizes[] = { I18n::T("Small"), I18n::T("Medium"), I18n::T("Large") };
         if (Cycle("live.set.size", w, I18n::T("Layer size"), sizes[s.size]))
            s.size = (s.size + 1) % IM_ARRAYSIZE(sizes);
         if (Cycle("live.set.bars", w, I18n::T("History bars"), std::to_string(s.barsBack)))
            s.barsBack = s.barsBack >= tok::live_history_most ? 1 : s.barsBack + s.barsBack;
         const char* takes[] = { I18n::T("Sound"), I18n::T("Picture"), I18n::T("Both") };
         if (!Recording() && Cycle("live.record.what", w, I18n::T("Record takes"), takes[s.take]))
            s.take = (s.take + 1) % 3;
         Toggle("##notes", w, I18n::T("Notes"), s.notes);
         Toggle("##sound", w, I18n::T("Sound waves"), s.sound);
         Toggle("##names", w, I18n::T("Names on picture"), s.names);
         Toggle("##change", w, I18n::T("Change card"), s.change);
         Toggle("##code", w, I18n::T("Code in card"), s.code);
         Toggle("##senses", w, I18n::T("Agent's view"), s.senses);
         if (Cycle("live.set.fps", w, I18n::T("Video fps"), std::to_string(s.fps)))
            s.fps = s.fps > 30 ? 30 : 60;
         if (HiddenCount() > 0 && Press("live.set.hidden", w, std::string(I18n::T("Show hidden layers: ")) + std::to_string(HiddenCount())))
            ShowAllLayers();
      }

      // Newest first: who, which layer, what. Pressing one puts the patch back as it was right after it.
      void HistoryRows(float w)
      {
         Header(w, I18n::T("History"));
         std::vector<const LogEntry*> rows;
         for (auto it = Changes().rbegin(); it != Changes().rend() && rows.size() < (size_t)tok::live_changes_shown; ++it)
            if (it->undoable)
               rows.push_back(&*it);
         if (rows.empty())
         {
            Label(I18n::T("No changes yet"), w, UiType::Weight::Regular, tok::alpha_head);
            return;
         }
         int to = -1;
         for (const LogEntry* c : rows)
         {
            const UiLayout::Rect r = Row(w);
            const float icon = tok::control_h;
            LiveParts::Glyph({ r.x, r.y, icon, icon }, c->person ? IconsInfinite::Hand : IconsInfinite::Spark, c->undone ? tok::alpha_head : 1.0f);
            const std::string label = (c->layer.empty() || c->layer.rfind(c->what, 0) == 0 ? "" : c->layer + "  ") + c->what;
            if (TextButton::Draw(("live.history." + std::to_string(c->id)).c_str(),
                                 { r.x + icon + tok::space_1, r.y, std::min(r.w - icon - tok::space_1, TextButton::WidthFor(label.c_str())), tok::control_h },
                                 label.c_str(), TextButton::Kind::Quiet, !c->undone))
               to = c->id;
         }
         if (Press("live.history.start", w, I18n::T("Before all of these")))
            to = rows.back()->id - 1;
         std::string said;
         if (to >= 0 && !GoBack(to, true, said))
            sError = said;
         if (!sError.empty())
            Label(sError, w);
      }

      void AddRows(float w)
      {
         Header(w, I18n::T("Add sound"));
         if (Press("live.add.input", w, I18n::T("Mic / line in")))
         {
            if (const uint64_t uid = AddInput(sError); uid != 0)
            {
               Prefs().layers = true;
               OpenLayer(uid);
            }
         }
         Label(I18n::T("From the patch"), w, UiType::Weight::Semibold);
         const std::vector<Source> sources = SoundSources();
         if (sources.empty())
            Label(I18n::T("Nothing in the patch makes sound yet"), w, UiType::Weight::Regular, tok::alpha_head);
         for (const Source& s : sources)
            if (Press(("live.add." + std::to_string(s.uid)).c_str(), w, s.name == s.type ? s.name : s.name + "  (" + s.type + ")"))
            {
               SetPinned(s.uid, true);
               Prefs().layers = true;
               OpenLayer(s.uid);
            }
         if (!sError.empty())
            Label(sError, w);
      }

      // One knob: the app's own, with its value under its name.
      void KnobCell(uint64_t uid, const Control& c, const UiLayout::Rect& cell)
      {
         ImGui::PushID(c.key.c_str());
         LiveParts::MoveTo(cell.x, cell.y);
         const bool whole = c.kind == "int";
         float v = c.value;
         const bool changed = app::KnobFloat(c.label.c_str(), &v, c.min, c.max, whole || c.max >= tok::live_knob_whole_from ? UiFmt::Spec::F0 : UiFmt::Spec::F2, kKnobStd,
                                             ImGui::GetColorU32(app::AccentEmphasisSelected()), c.driven, cell.w);
         static std::string sDragged;
         if (ImGui::IsItemActivated())
            sDragged.clear();
         if (changed && !c.driven)
         {
            // The first change of a drag makes the undo step; the rest ride on it.
            const std::string key = std::to_string(uid) + c.key;
            std::string error;
            PersonSet(uid, c.key, std::to_string(whole ? std::round(v) : v), error, sDragged != key);
            sDragged = key;
         }
         const UiFmt::Str value = whole || c.max >= tok::live_knob_whole_from ? UiFmt::F0(v) : UiFmt::F2(v);
         const float y = cell.y + kKnobStd + tok::space_1 + ImGui::GetTextLineHeight();
         const float wide = ImGui::CalcTextSize(value.c).x;
         LiveParts::Text(ImGui::GetWindowDrawList(), ImVec2(cell.x + (cell.w - wide) * 0.5f, y), value.c, tok::alpha_head);
         ImGui::PopID();
      }

      // A switch or a list is a button in a knob's place, with its name under it.
      void ButtonCell(uint64_t uid, const Control& c, const UiLayout::Rect& cell)
      {
         const bool flag = c.kind == "bool";
         const int count = (int)c.options.size();
         const int at = count > 0 ? std::clamp((int)std::lround(c.value), 0, count - 1) : 0;
         const std::string value = flag ? I18n::T(c.value > 0.5f ? "on" : "off") : count > 0 ? c.options[at] : std::string();
         ImGui::PushID(c.key.c_str());
         if (TextButton::Draw("live.cell", { cell.x, cell.y + (kKnobStd - tok::control_h) * 0.5f, cell.w, tok::control_h }, value.c_str(),
                              TextButton::Kind::Quiet, !c.driven))
         {
            std::string error;
            PersonSet(uid, c.key, flag ? (c.value > 0.5f ? "0" : "1") : std::to_string(count > 0 ? (at + 1) % count : 0), error);
         }
         ImGui::PopID();
         const float wide = std::min(cell.w, ImGui::CalcTextSize(c.label.c_str()).x);
         LiveParts::Text(ImGui::GetWindowDrawList(), ImVec2(cell.x + (cell.w - wide) * 0.5f, cell.y + kKnobStd + tok::space_1), c.label, 1.0f,
                         UiType::Size::Body, UiType::Weight::Regular, wide);
      }

      void KnobGrid(uint64_t uid, const LayerInfo& info, const UiLayout::Rect& r)
      {
         ImVec2 at = LiveParts::ScrollBegin("##liveknobs", r);
         at.y += tok::space_1;   // room for the ring round a knob
         const int columns = std::max(1, (int)(r.w / tok::live_knob_cell));
         const float rowH = kKnobStd + tok::space_2 + ImGui::GetTextLineHeight() + ImGui::GetTextLineHeight() + tok::space_1;
         int n = 0;
         for (const Control& c : info.controls)
         {
            const float lockX = at.x + (float)(n % columns + 1) * tok::live_knob_cell - tok::space_5;
            const float lockY = at.y + (float)(n / columns) * rowH;
            const UiLayout::Rect cell{ at.x + (float)(n % columns) * tok::live_knob_cell, at.y + (float)(n / columns) * rowH,
                                       (float)tok::live_knob_cell, rowH };
            if (c.kind == "bool" || c.kind == "enum")
               ButtonCell(uid, c, cell);
            else
               KnobCell(uid, c, cell);
            if (KnobHeld(uid, c.key) && LiveParts::Icon(("live.knob.free." + c.key).c_str(), { lockX, lockY - tok::space_1, tok::space_5, tok::space_5 },
                                                       IconsInfinite::Lock, I18n::T("Yours: press to give it back"), true))
               ReleaseKnob(uid, c.key);
            n++;
         }
         // An Audio In: which microphone or input it hears, in columns beside its trim.
         const int perColumn = std::max(1, (int)(r.h / RowHeight()));
         const float listX = at.x + (float)std::min(n, columns) * tok::live_knob_cell + tok::space_3;
         for (int i = 0; info.input && i < (int)info.inputs.size(); i++)
         {
            const float x = listX + (float)(i / perColumn) * tok::live_input_w;
            const float y = at.y + (float)(i % perColumn) * RowHeight();
            const float w = std::min((float)tok::live_input_w - tok::space_2, TextButton::WidthFor(info.inputs[i].c_str()));
            if (TextButton::Draw(("live.in." + std::to_string(i)).c_str(), { x, y, w, tok::control_h }, info.inputs[i].c_str(),
                                 i == info.chosen ? TextButton::Kind::Primary : TextButton::Kind::Quiet))
               PersonChooseInput(uid, i);
         }
         LiveParts::MoveTo(at.x, at.y);
         const int rows = (n + columns - 1) / columns;
         LiveParts::Take(tok::space_1, (float)rows * rowH);
         LiveParts::ScrollEnd();
      }

      void CodePane(uint64_t uid, const LayerInfo& info, const UiLayout::Rect& r)
      {
         ImDrawList* dl = ImGui::GetWindowDrawList();
         if (sTextOf != uid || !sEdited)
            sText = info.code, sTextOf = uid, sEdited = false;
         const float foot = tok::control_h + tok::space_2;
         LiveParts::MoveTo(r.x, r.y);
         if (FieldWell::InputTextMultiline("##livecode", &sText, ImVec2(r.w, r.h - foot), ImGuiInputTextFlags_AllowTabInput))
            sEdited = true, HoldKnob(uid, "code");
         const float y = r.Bottom() - tok::control_h;
         const float apply = TextButton::WidthFor(I18n::T("Apply code"));
         if (TextButton::Draw("live.layer.apply", { r.x, y, apply, tok::control_h }, I18n::T("Apply code"), TextButton::Kind::Quiet, sEdited))
         {
            sError.clear();
            if (PersonSet(uid, "code", sText, sError))
               sEdited = false;
         }
         float x = r.x + apply + tok::space_2;
         if (sEdited)
         {
            const float w = TextButton::WidthFor(I18n::T("Discard"));
            if (TextButton::Draw("live.layer.discard", { x, y, w, tok::control_h }, I18n::T("Discard")))
               sEdited = false;
            x += w + tok::space_2;
         }
         const std::string& why = !sError.empty() ? sError : info.fault;
         if (!why.empty())
            LiveParts::Text(dl, ImVec2(x, y + tok::space_1), why, 1.0f, UiType::Size::Body, UiType::Weight::Semibold, r.Right() - x);
      }

      // The header of an opened layer: its name and its buttons.
      bool LayerBar(const LayerInfo& info, const UiLayout::Rect& r)
      {
         const float name = std::min((float)tok::live_head_w, LiveParts::TextWidth(info.name, UiType::Size::Body, UiType::Weight::Semibold));
         LiveParts::Text(ImGui::GetWindowDrawList(), ImVec2(r.x, r.y + tok::space_1), info.name, 1.0f, UiType::Size::Body,
                         UiType::Weight::Semibold, name);
         float x = r.x + name + tok::space_3;
         ImGui::PushID("dock");   // the same buttons stand on the layer too
         x += DrawLayerButtons(x, r.y, sLayer, info.sound);
         if (info.input)
            x += tok::space_1, x += DrawLoopButton(x, r.y, sLayer);
         x += tok::space_3;
         ImGui::PopID();
         const float s = tok::control_h;
         if (info.sound)
         {
            if (LiveParts::Icon("live.layer.hide", { x, r.y, s, s }, Hidden(sLayer) ? IconsInfinite::EyeOff : IconsInfinite::Eye,
                                Hidden(sLayer) ? I18n::T("Show layer") : I18n::T("Hide layer")))
               SetHidden(sLayer, !Hidden(sLayer));
            x += s + tok::space_1;
            if (Pinned(sLayer))
            {
               if (LiveParts::Icon("live.layer.unpin", { x, r.y, s, s }, IconsInfinite::Trash, I18n::T("Take off the screen")))
                  SetPinned(sLayer, false);
               x += s + tok::space_1;
            }
         }
         bool gone = false;
         if (LiveParts::Icon("live.layer.open", { x, r.y, s, s }, IconsInfinite::PopOut, I18n::T("Open in the patch")))
            OpenInPatch(sLayer), gone = true;
         if (LiveParts::Icon("live.side.close", { r.Right() - s, r.y, s, s }, IconsInfinite::Close, I18n::T("Close")))
            ShowSide(Side::None), gone = true;
         return gone;
      }
   }

   float DrawLayerButtons(float x, float y, uint64_t uid, bool sound)
   {
      const float s = tok::control_h, gap = tok::space_1;
      const std::string id = std::to_string(uid);
      float at = x;
      if (sound)
      {
         if (LiveParts::Letter(("##m" + id).c_str(), { at, y, s, s }, "M", I18n::T("Mute"), Muted(uid), ImGui::GetColorU32(app::AccentEmphasisSelected())))
            SetMuted(uid, !Muted(uid));
         at += s + gap;
         if (LiveParts::Letter(("##s" + id).c_str(), { at, y, s, s }, "S", I18n::T("Solo"), Soloed(uid), tok::Role(tok::col::text_warn)))
            SetSoloed(uid, !Soloed(uid));
         at += s + gap;
         const bool rec = RecordingLayer() == uid;
         if (LiveParts::Letter(("##r" + id).c_str(), { at, y, s, s }, "R", rec ? I18n::T("Stop recording") : I18n::T("Record this layer"), rec,
                               tok::Role(tok::col::state_err)))
         {
            const bool was = rec;
            StopTake();
            if (!was)
            {
               SetPinned(uid, true);
               StartTake(Take::Sound, uid);
            }
         }
         at += s + gap;
      }
      const bool mine = Held(uid);
      if (LiveParts::Icon(("##h" + id).c_str(), { at, y, s, s }, IconsInfinite::Lock,
                          mine ? I18n::T("Yours: the agent leaves it alone") : I18n::T("Keep the agent off this layer"), mine))
         SetHeld(uid, !mine);
      return at + s - x;
   }

   float DrawLoopButton(float x, float y, uint64_t uid)
   {
      if (LiveParts::Icon(("##loop" + std::to_string(uid)).c_str(), { x, y, tok::control_h, tok::control_h }, IconsInfinite::Loop,
                          I18n::T("Record a loop that plays in time")))
      {
         std::string error;
         if (!LoopTake(uid, error))
            sError = error;
      }
      return tok::control_h;
   }

   Side SideShown() { return sSide; }
   void ShowSide(Side side)
   {
      if (side != sSide)
         sError.clear();
      sSide = side;
   }
   void OpenLayer(uint64_t uid)
   {
      if (uid != sLayer)
         sEdited = false, sError.clear();
      sLayer = uid;
      sSide = Side::Layer;
   }
   uint64_t OpenedLayer() { return sSide == Side::Layer ? sLayer : 0; }

   void DrawDock(float x, float y, float w, float h)
   {
      const LayerInfo info = Inspect(sLayer);
      if (!info.exists)
      {
         ShowSide(Side::None);
         return;
      }
      LiveParts::Card(ImGui::GetWindowDrawList(), { x, y, w, h });
      const UiLayout::Rect inner{ x + tok::space_3, y + tok::space_3, w - tok::space_3 - tok::space_3, h - tok::space_3 - tok::space_3 };
      if (LayerBar(info, { inner.x, inner.y, inner.w, (float)tok::control_h }))
         return;
      const float top = inner.y + tok::control_h + tok::space_3;
      const bool knobs = !info.controls.empty() || info.input;
      const float codeW = info.code.empty() ? 0.0f : knobs ? std::min((float)tok::live_code_w, inner.w * 0.5f) : inner.w;
      if (knobs)
         KnobGrid(sLayer, info, { inner.x, top, inner.w - (codeW > 0.0f ? codeW + tok::space_3 : 0.0f), inner.Bottom() - top });
      if (codeW > 0.0f)
         CodePane(sLayer, info, { inner.Right() - codeW, top, codeW, inner.Bottom() - top });
   }

   float PopupWidth(Side side) { return side == Side::History ? (float)tok::live_history_w : (float)tok::live_popup_w; }

   void DrawPopup(float x, float bottom, float maxHeight)
   {
      static float sNeeded = 0.0f;
      const float h = std::min(maxHeight, sNeeded > 0.0f ? sNeeded : maxHeight);
      const float inner = LiveParts::PanelBegin({ x, bottom - h, PopupWidth(sSide), h });
      if (sSide == Side::Settings)
         SettingsRows(inner);
      else if (sSide == Side::Add)
         AddRows(inner);
      else if (sSide == Side::History)
         HistoryRows(inner);
      sNeeded = LiveParts::PanelEnd();
   }
}
