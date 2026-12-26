// Param widget plumbing, audio sliders, taper maths, dropdown button, checkbox/slider styles (moved verbatim from main.cpp).
#include "app/ui/design/UiAnim.h"
#include "app/ui/design/ColourMath.h"
#include "app/ui/design/components/MenuParts.h"
#include "app/ui/design/UiInteract.h"
#include "app/ui/design/components/Tip.h"
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/components/CheckBox.h"
#include "app/ui/design/components/DropdownField.h"
#include "app/ui/design/components/PinDot.h"
#include "app/ui/design/components/StateRing.h"
#include "app/ui/design/UiScope.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/AppShared.h"
#include "app/ui/ParamHelp.h"
#include "imgui_internal.h"

#include <cmath>

namespace app
{
   void BeginNodeParams(int nodeIndex)
   {
      gCurrentNodeIndex = nodeIndex;
      gParamCounter = 0;
      gColorCounter = 0;
      gDiscreteParamCounter = kDiscreteParamBase;
   }


   // Node drawing is over: anything that draws afterwards (right/bottom-docked
   // panels, settings dialogs, the node browser) is not a node's param block.
   // Without this, gCurrentNodeIndex kept pointing at whichever node happened
   // to draw last, and every checkbox and dropdown in those panels would
   // register itself as a param of that node.
   void EndNodeParams()
   {
      gCurrentNodeIndex = -1;
      gParamCounter = 0;
      gColorCounter = 0;
      gDiscreteParamCounter = kDiscreteParamBase;
   }


   // Help tooltips (what a control does, its shortcut) are opt-in in Settings. Diagnostics - errors,
   // rejection reasons, live value readouts - use ImGui::SetTooltip directly and always show.
   void HelpTip(const char* fmt, ...)
   {
      if (!CategoryColors::GetTooltips())
         return;
      // One delay for every help tip (tok::motion_tooltip_delay), counted from when the pointer comes to rest on
      // the item, and one maximum width. Callers keep their own IsItemHovered() gate; this adds the delay.
      // The rest timer is ours (not ImGui's per-item one) because some callers gate on a rect, not the last item.
      static ImVec2 sRestPos(-1.0f, -1.0f);
      static double sRestSince = 0.0;
      static int sLastFrame = -10;
      const ImVec2 mp = ImGui::GetIO().MousePos;
      const int frame = ImGui::GetFrameCount();
      if (frame != sLastFrame + 1 && frame != sLastFrame)   // ui-audit-ok: timing (frame counter)
         sRestSince = ImGui::GetTime();
      if (std::fabs(mp.x - sRestPos.x) > tok::param_help_tip_limit || std::fabs(mp.y - sRestPos.y) > tok::param_help_tip_limit)
      {
         sRestPos = mp;
         sRestSince = ImGui::GetTime();
      }
      sLastFrame = frame;
      if ((ImGui::GetTime() - sRestSince) * 1000.0 < tok::motion_tooltip_delay)
         return;
      va_list args;
      va_start(args, fmt);
      // Inside a node the editor's canvas transform is live, and suspending it mid-node corrupts the node's draw
      // state (the rows above the tooltip vanish). Park the text; StageKeyboard draws it after the node loop.
      if (gInsideNodeCanvas)
      {
         char buf[512];
         vsnprintf(buf, sizeof(buf), fmt, args);
         gNodeHelpTip = buf;
         va_end(args);
         return;
      }
      if (Tip::Begin())
      {
         ImGui::TextV(fmt, args);   // Tip::Begin sets the one max width (tok::tip_wrap_em)
         Tip::End();
      }
      va_end(args);
   }


   // io.WantTextInput is computed at the end of the previous frame, so on the frame a text field takes
   // focus it is still false and hover-to-type would eat the first keystroke for a knob under the
   // pointer. This also reads the live ImGui state (an InputText or temp-input that already owns the
   // active id) and the app's own text owners, so every hover-to-type site shares one answer.
   bool TextFocusClaimed()
   {
      ImGuiContext& g = *ImGui::GetCurrentContext();
      if (g.IO.WantTextInput || !gTypedParam.empty() || gCommentEdit.target != nullptr || gNavOwnsKeys)
         return true;
      if (g.ActiveId != 0 && (g.InputTextState.ID == g.ActiveId || g.TempInputId == g.ActiveId))
         return true;
      return false;
   }


   // Opens the text field for a param, seeded either from its current numeric
   // value or (if it's already driven by an expression) from that expression
   // text with its '=' prefix - used by both double-click and right-click.
   void BeginTypedEditFromCurrent(const std::pair<int, int>& editKey, int nodeIndex, int paramIndex,
                                   float* value, const char* fmt, bool hasExpr)
   {
      if (hasExpr)
      {
         const std::string* expr = Modulation::Instance().ExpressionFor(nodeIndex, paramIndex);
         gTypedParamText[editKey] = std::string("=") + (expr != nullptr ? *expr : std::string());
      }
      else
      {
         char seed[64];
         snprintf(seed, sizeof(seed), fmt, *value);
         gTypedParamText[editKey] = seed;
         gTypedParamSeed[editKey] = seed;
      }
      gTypedParam.insert(editKey);
      gTypedParamJustOpened = editKey;
      gTypedParamPendingInit.insert(editKey);
   }


   // Hovering a param (whether it's a plain slider or already showing an
   // expression) and pressing a digit/'-'/'.'/'=' jumps straight into typing
   // mode with that keystroke seeded, without needing to double-click first.
   // '=' always starts a blank formula - even over an existing one, so typing
   // '=' is a reliable way back into formula mode - and a digit always starts
   // a blank numeric entry, overriding whatever mode the param was already in.
   void HandleParamTypeHotkeys(const std::pair<int, int>& editKey, float* value)
   {
      ImGuiIO& io = ImGui::GetIO();
      // A typed-entry field is already open (double-click) - every digit
      // belongs to it. Without this, a mouse resting over a different param
      // treated the same keystrokes as its own hover-to-type, stole the
      // focus, and the field the user actually double-clicked closed empty.
      if (TextFocusClaimed())
         return;
      for (int i = 0; i < io.InputQueueCharacters.Size; ++i)
      {
         ImWchar ch = io.InputQueueCharacters[i];
         if ((ch >= '0' && ch <= '9') || ch == '-' || ch == '.' || ch == '=')
         {
            HoldParamUndo(editKey, *value); // the typed field's commit records the step
            if (ch == '=')
               gTypedParamText[editKey] = "=";
            else if (ch >= '0' && ch <= '9')
            {
               *value = (float)(ch - '0');
               gTypedParamText[editKey] = std::string(1, (char)ch);
            }
            else if (ch == '-')
            {
               *value = -0.0f;
               gTypedParamText[editKey] = "-";
            }
            else
            {
               *value = 0.0f;
               gTypedParamText[editKey] = ".";
            }
            gTypedParamText[editKey] += FieldWell::TypedSeedTail(i);
            gTypedParam.insert(editKey);
            gTypedParamJustOpened = editKey;
            gTypedParamNoAutoSelect.insert(editKey);
            gTypedParamPendingInit.insert(editKey);
            break;
         }
      }
   }


   // Keyboard param focus (Tab). Called once at the end of ModSlider/ModKnob
   // (ints reach them through float slots, with step 1): records the param in
   // draw order for Tab, and for the focused one draws the ring, applies a
   // queued Left/Right nudge through the same min/max the widget clamps to,
   // and lets digits start typed entry as if it were hovered. Returns true
   // when the value changed so the caller reports it like a mouse edit.
   bool KbParamHook(int nodeIndex, int paramIndex, float* value, float minV, float maxV, float step,
                    const char* fmt, ImVec2 rmin, ImVec2 rmax, bool circle, const char* label)
   {
      bool seen = false;
      for (const KbParamEntry& e : gKbParams)
         seen = seen || (e.node == nodeIndex && e.param == paramIndex);
      if (!seen)
         gKbParams.push_back({ nodeIndex, paramIndex });
      if (CategoryColors::GetTooltips() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && !ImGui::IsItemActive())
      {
         char lo[48], hi[48];
         snprintf(lo, sizeof(lo), fmt, minV);
         snprintf(hi, sizeof(hi), fmt, maxV);
         // What the knob does, in plain words (ParamHelp's table), above its range. One tip, drawn
         // where the range tip always was, so it never lands on top of another item.
         const GraphNode* owner = label != nullptr ? FindNodeByIndex(nodeIndex) : nullptr;
         const char* help = owner != nullptr ? ParamHelp::Find(owner->typeName, label) : nullptr;
         if (help != nullptr)
         {
            char range[256];
            snprintf(range, sizeof(range), T("Range %s to %s\nDouble-click, or hover and type, to enter a value"), lo, hi);
            HelpTip("%s\n%s", T(help), range);
         }
         else
            HelpTip(T("Range %s to %s\nDouble-click, or hover and type, to enter a value"), lo, hi);
      }
      if (nodeIndex != gKbFocusNode || paramIndex != gKbFocusParam)
         return false;

      // The ring hugs the control itself: the slider's own box, the knob's
      // circle, the fader's track. Never the pin dot or the caption.
      ImDrawList* kdl = ImGui::GetWindowDrawList();
      if (circle)
         StateRing::DrawCircle(kdl, ImVec2((rmin.x + rmax.x) * 0.5f, (rmin.y + rmax.y) * 0.5f), (rmax.x - rmin.x) * 0.5f,
                               StateRing::Kind::Select, IsThemeLight());
      else
         StateRing::Draw(kdl, rmin, rmax, StateRing::Kind::Select, IsThemeLight(), tok::radius_control);
      bool changed = false;
      if (gKbNudge != 0 && !Modulation::Instance().IsModulated(nodeIndex, paramIndex))
      {
         float st = step;
         if (st <= 0.0f)
            st = (fmt != nullptr && strcmp(fmt, "%.0f") == 0) ? 1.0f : (maxV - minV) / 100.0f;
         const float before = *value;
         *value = std::clamp(*value + st * (float)gKbNudge, minV, maxV);
         changed = (*value != before);
      }
      gKbNudge = 0;
      HandleParamTypeHotkeys(std::make_pair(nodeIndex, paramIndex), value);
      return changed;
   }


   void SetAudioReadout(const char* label, const char* valueText)
   {
      if (gCurrentNodeIndex < 0)
         return;
      const char* name = label;
      if (name != nullptr && name[0] == '#')
         name = "";
      char buf[96];
      snprintf(buf, sizeof(buf), "%s   %s", name != nullptr ? name : "", valueText);
      gAudioReadout[gCurrentNodeIndex] = buf;
   }


   // Knob and slider readouts: a format whose one spec is followed by a known unit ("%.0f Hz", "%+.1f dB",
   // "%.0f%%", "%.0f\xC2\xB0", "%.2f m", "%+.0f ct", "%.2f oct") is shown through UiFmt, so every readout follows the unit table (owner 2026-11-24). Anything
   // else prints with its own format.
   void FormatAudioParam(char* outBuf, size_t outSize, const char* fmt, float val)
   {
      if (!outBuf || outSize == 0)
         return;
      if (!fmt || fmt[0] == '\0')
      {
         outBuf[0] = '\0';
         return;
      }

      const char* spec = strchr(fmt, '%');
      while (spec && spec[1] == '%')
         spec = strchr(spec + 2, '%');
      if (spec)
      {
         const char* e = spec + 1;
         bool sign = false;
         while (*e == '+' || *e == '-' || *e == ' ' || *e == '#' || *e == '0')
            sign |= (*e++ == '+');
         while (*e >= '0' && *e <= '9')
            ++e;
         int decimals = 6;   // printf's default precision
         if (*e == '.')
         {
            decimals = 0;
            while (*++e >= '0' && *e <= '9')
               decimals = decimals * 10 + (*e - '0');
         }
         if (*e == 'f' || *e == 'g')
         {
            const char* tail = e + 1;
            auto unit = [&](const char* u) {
               const size_t n = strlen(u);
               if (strncmp(tail, u, n) != 0) return (size_t)0;
               const char next = tail[n];
               return (next == '\0' || next == ' ' || next == ')' || next == ',') ? n : (size_t)0;
            };
            UiFmt::Str v;
            size_t n = 0;
            if ((n = unit(" kHz"))) v = UiFmt::KHz(val, sign);
            else if ((n = unit(" Hz"))) v = UiFmt::Hz(val, sign);
            else if ((n = unit(" dB"))) v = sign ? UiFmt::DbOffset(val) : UiFmt::Db(val);
            else if ((n = unit(" ms"))) v = UiFmt::Ms(val);
            else if ((n = unit(" s"))) v = UiFmt::Sec(val);
            else if ((n = unit(" st"))) v = UiFmt::Semi(val);
            else if ((n = unit(" BPM")) || (n = unit(" bpm"))) v = UiFmt::Bpm(val);
            else if ((n = unit("\xC2\xB0"))) v = UiFmt::Deg(val, decimals);
            else if ((n = unit(" m"))) v = UiFmt::Metres(val, decimals);
            else if ((n = unit(" ct"))) v = UiFmt::Cents(val);
            else if ((n = unit(" oct"))) v = UiFmt::Oct(val, decimals, sign);
            else if ((n = unit("%%"))) v = UiFmt::Pct(val, 0, sign);
            if (n)
            {
               snprintf(outBuf, outSize, "%.*s%s%s", (int)(spec - fmt), fmt, v.c, tail + n);
               return;
            }
         }
      }

      snprintf(outBuf, outSize, fmt, val);
   }


   // ---- horizontal audio slider -------------------------------------------
   // Label left, value right, both *inside* the track; a low-alpha fill from
   // the left edge to the current value instead of a grab handle. This is
   // the layout every plugin uses for a horizontal parameter, and it
   // replaces v2's ImGui-default look (label stranded in a ragged column to
   // the right of the widget, value floating mid-track, a lone purple grab
   // block) for audio nodes only - visual nodes keep plain ModSlider.
   //
   // Interaction is still ImGui::SliderFloat: the grab is styled fully
   // transparent and the format string emptied, so the widget behaves
   // exactly as it always has (drag, clamp, Ctrl+click, the
   // IsItemActivated/IsItemHovered surface ModSlider's surrounding logic
   // depends on) and only the pixels are ours.
   // The one text size of an audio node body's labels: the slider name and value
   // ("fine tune", "0 c") and any label drawn inside a widget (the MPC pads' number, mode
   // tag and file name) use it, so they cannot drift apart.
   float AudioLabelFontSize() { return ImGui::GetFontSize(); }

   void AudioLabelText(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* text)
   {
      dl->AddText(ImGui::GetFont(), AudioLabelFontSize(), pos, col, text);
   }

   ImVec2 AudioLabelSize(const char* text)
   {
      return ImGui::GetFont()->CalcTextSizeA(AudioLabelFontSize(), FLT_MAX, 0.0f, text);
   }


   bool AudioSliderFloat(const char* label, float* value, float minV, float maxV, const char* fmt,
                         float width, ImU32 fillColor, bool readOnly,
                         FaderPosToValueFn posToValue, FaderValueToPosFn valueToPos,
                         bool vividState)
   {
      const bool isLight = IsThemeLight();
      // The same recessed well as every other field (FieldWell): tint, hover, border and rounding come from there.
      FieldWell::PushStyle(ImGui::GetID(label));
      ImGui::PushStyleColor(ImGuiCol_SliderGrab, tok::RoleV4(tok::col::ink_black, 0.0f));
      ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, tok::RoleV4(tok::col::ink_black, 0.0f));

      auto ValueToPos01 = [&](float v) -> float
      {
         return valueToPos ? std::clamp(valueToPos(v, minV, maxV), 0.0f, 1.0f)
                           : ((maxV > minV) ? std::clamp((v - minV) / (maxV - minV), 0.0f, 1.0f) : 0.0f);
      };
      auto Pos01ToValue = [&](float pos) -> float
      {
         return posToValue ? std::clamp(posToValue(pos, minV, maxV), minV, maxV)
                           : std::clamp(minV + (maxV - minV) * pos, minV, maxV);
      };

      std::string id = std::string("##as_") + label;
      ImGui::SetNextItemWidth(width);
      bool changed = false;
      float pos01 = ValueToPos01(*value);
      if (posToValue != nullptr)
      {
         if (ImGui::SliderFloat(id.c_str(), &pos01, 0.0f, 1.0f, "",
                                readOnly ? ImGuiSliderFlags_NoInput : ImGuiSliderFlags_None))
         {
            const float next = Pos01ToValue(pos01);
            if (next != *value)
            {
               *value = next;
               changed = true;
            }
         }
      }
      else
      {
         changed = ImGui::SliderFloat(id.c_str(), value, minV, maxV, "",
                                      readOnly ? ImGuiSliderFlags_NoInput : ImGuiSliderFlags_None);
         pos01 = ValueToPos01(*value);
      }
      ImGui::PopStyleColor(2);
      FieldWell::PopStyle();

      const ImVec2 r0 = ImGui::GetItemRectMin();
      const ImVec2 r1 = ImGui::GetItemRectMax();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const float t = pos01;
      const float fillX = r0.x + (r1.x - r0.x) * t;
      if (t > 0.0f)
      {
         // Deliberately low alpha for the plain interactive fill: it's a
         // tint the label and value stay readable over, not a solid block
         // that hides them. modulated/expression/recording get the knob's
         // own full-strength ring color instead (see KnobFloat's fillColor
         // stroke) - those three states are exactly what the user pointed at
         // saying "match the knob's saturation", and a translucent wash of
         // the same RGB read as a different, washed-out color next to it.
         const ImU32 alpha = vividState ? (isLight ? tok::param_audio_slider_float_lg : tok::param_audio_slider_float_md) : (isLight ? tok::param_audio_slider_float_sm : tok::param_audio_slider_float_xs);
         const ImU32 soft = (fillColor & 0x00FFFFFF) | (alpha << 24);
         dl->PushClipRect(r0, ImVec2(fillX, r1.y), true);
         dl->AddRectFilled(r0, r1, soft, tok::radius_control);
         dl->PopClipRect();
      }

      std::string name(label);
      const size_t hash = name.find("##");
      if (hash != std::string::npos)
         name = name.substr(0, hash);
      char valBuf[48];
      FormatAudioParam(valBuf, sizeof(valBuf), fmt, *value);
      const float textY = r0.y + (r1.y - r0.y - ImGui::GetTextLineHeight()) * 0.5f;
      const ImVec2 valSize = AudioLabelSize(valBuf);
      const float valX = r1.x - tok::param_val_x_gap - valSize.x;
      dl->PushClipRect(r0, r1, true);
      ImU32 valCol, nameCol;
      if (vividState)
      {
         // The name label sits at the *unfilled* left edge until the value is
         // high enough to cover it, so text color has to follow the track's
         // own base (near-black dark / near-white light), not the fill's -
         // picking by the fill's hue (tried once) put dark text over purple,
         // which is invisible against the near-black track behind it. Same
         // white-on-dark/black-on-light rule as every other themed text in
         // the app, just forced to full strength since it now sits over a
         // near-opaque accent once the fill does cover it.
         valCol = isLight ? tok::Base(tok::col::surface_deep) : tok::Base(tok::col::ink_white);
         nameCol = isLight ? tok::Base(tok::col::surface_lo, tok::param_audio_slider_float_surface_lo_alpha) : tok::Base(tok::col::edge_hi, tok::param_audio_slider_float_edge_hi_alpha);
      }
      else
      {
         // Light-mode readOnly was a mid grey that read as low-contrast/washed
         // out against the card, and the light non-readOnly *name* below was
         // accidentally reusing the dark theme's pale blue-grey outright - all
         // but invisible on a light card. Darkened/raised-opacity across the
         // board in both themes per feedback that every one of these read too
         // faint.
         valCol = isLight
            ? (readOnly ? tok::Base(tok::col::surface_lo_pale_fixed) : tok::Base(tok::col::edge_deep))
            : (readOnly ? tok::Base(tok::col::surface_hi) : tok::Base(tok::col::edge_hi));
         nameCol = isLight
            ? (readOnly ? tok::Base(tok::col::edge_lo_pale) : tok::Base(tok::col::surface_lo_pale_fixed))
            : (readOnly ? tok::Role(tok::col::edge_mid_light_fixed) : tok::Role(tok::col::surface_hi));
      }
      AudioLabelText(dl, ImVec2(valX, textY), valCol, valBuf);

      dl->PushClipRect(r0, ImVec2(std::max(r0.x, valX - tok::space_1_5), r1.y), true);
      AudioLabelText(dl, ImVec2(r0.x + tok::param_audio_slider_float_gap, textY), nameCol, name.c_str());
      dl->PopClipRect();
      dl->PopClipRect();

      if (ImGui::IsItemHovered() || ImGui::IsItemActive())
         SetAudioReadout(name.c_str(), valBuf);
      return changed;
   }


   // A live output as a slider-shaped row: the same recessed well, name left, value right, but read-only and
   // filled in the modulation amber (the colour a modulated slider and its pin use). `inset` leaves the
   // slider's pin gutter blank so the row's edges line up with the sliders above it.
   void OutputMeterRow(const char* label, float v, float width)
   {
      const float inset = tok::pin_box + tok::space_1;
      const float w = std::max(tok::param_output_meter_row_min, width - inset);
      const bool isLight = IsThemeLight();
      const ImVec2 p0 = ImGui::GetCursorScreenPos();
      const float h = ImGui::GetFrameHeight();
      const ImVec2 r0(p0.x + inset, p0.y);
      const ImVec2 r1(r0.x + w, p0.y + h);
      Ui::Claim(ImVec2(width, h));

      ImDrawList* dl = ImGui::GetWindowDrawList();
      FieldWell::Draw(dl, r0, r1, false, false);
      const float t = std::clamp(v, 0.0f, 1.0f);
      if (t > 0.0f)
      {
         const ImU32 amber = tok::U32(tok::pin_mod, isLight);
         const ImU32 soft = (amber & 0x00FFFFFF) | ((ImU32)(isLight ? 110 : 86) << 24);
         dl->PushClipRect(r0, ImVec2(r0.x + w * t, r1.y), true);
         dl->AddRectFilled(r0, r1, soft, tok::radius_control);
         dl->PopClipRect();
      }

      char valBuf[16];
      snprintf(valBuf, sizeof(valBuf), "%s", UiFmt::F2(v).c);
      const float textY = r0.y + (h - ImGui::GetTextLineHeight()) * 0.5f;
      const float valX = r1.x - tok::param_val_x_gap - AudioLabelSize(valBuf).x;
      const ImU32 valCol = isLight ? tok::Base(tok::col::surface_lo_pale_fixed) : tok::Base(tok::col::surface_hi);
      const ImU32 nameCol = isLight ? tok::Base(tok::col::edge_lo_pale) : tok::Base(tok::col::edge_mid_light_fixed);
      dl->PushClipRect(r0, r1, true);
      AudioLabelText(dl, ImVec2(valX, textY), valCol, valBuf);
      dl->PushClipRect(r0, ImVec2(std::max(r0.x, valX - tok::space_1_5), r1.y), true);
      AudioLabelText(dl, ImVec2(r0.x + tok::param_output_meter_row_gap, textY), nameCol, label);
      dl->PopClipRect();
      dl->PopClipRect();
   }


   // Every modulator output of a node as OutputMeterRow rows, in `cols` columns of `colW`. The cable pins stay in
   // the node's bottom row; these are the readout, so the pins carry no bars of their own.
   void DrawOutputMeters(INode* node, float colW, int cols, float gutter)
   {
      // Meters are for modulator pins only: trailing image/audio pins (Brain Source) are left out.
      int count = node->OutputCount();
      while (count > 0 && node->ModulatorOutput(count - 1) == nullptr && count > 1)
         --count;
      cols = std::max(1, cols);
      const int rows = (count + cols - 1) / cols;
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      const float rowH = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y;
      for (int o = 0; o < count; o++)
      {
         const int c = o / rows;
         const int r = o % rows;
         ImGui::SetCursorScreenPos(ImVec2(origin.x + (float)c * (colW + gutter), origin.y + (float)r * rowH));
         IModulator* mod = node->ModulatorOutput(o);
         OutputMeterRow(node->OutputLabel(o), mod != nullptr ? mod->Value01() : 0.0f, colW);
      }
      ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + (float)rows * rowH));
      ImGui::Dummy(ImVec2(tok::param_spacer_w, 0.0f));
   }


   // Right-click on a modulated (read-only) param requests this: a polarity
   // toggle plus, in Bipolar mode, a depth slider - and Unbind, so there's
   // still a way to detach a cable without dragging it off or selecting the
   // link itself. Deliberately a context menu, not a panel - see 00-
   // modulation-polarity.md's "keep it minimal".
   //
   // Only records the request here - see gModBindingMenuNode's comment for
   // why the popup itself has to be opened and drawn later, outside
   // ed::Begin()/ed::End(), rather than right where the param is hovered.
   // Inactive controls (drawn inside BeginDisabled because the node's mode or a switch turns them
   // off). ImGui fades only what it draws itself, and the param widgets paint their fills and wells
   // straight from tokens, so a greyed slider used to keep its full accent bar. Every param widget
   // marks where its drawing starts (TakePendingSrcAddr) and ends here, so the fade happens once:
   // the widget's vertices go grey and lighter, still drawn, still wired, still in the layout.
   namespace
   {
      ImDrawList* sParamDrawList = nullptr;
      int sParamVtxStart = 0;
      // The last switch or dropdown drawn live on this node: what an inactive control below it
      // most likely depends on, for the hover hint.
      int sGateNode = -1;
      std::string sGateLabel;

      void FadeInactive(ImDrawList* dl, int start)
      {
         constexpr float kGrey = tok::param_grey;   // how far colours move to their own grey
         constexpr float kAlpha = tok::param_alpha;  // on top of ImGui's own DisabledAlpha for its parts
         for (int i = start; i < dl->VtxBuffer.Size; i++)
         {
            ImU32& c = dl->VtxBuffer[i].col;
            const float r = (float)((c >> IM_COL32_R_SHIFT) & 0xFF), g = (float)((c >> IM_COL32_G_SHIFT) & 0xFF);
            const float b = (float)((c >> IM_COL32_B_SHIFT) & 0xFF), a = (float)((c >> IM_COL32_A_SHIFT) & 0xFF);
            const float y = ColourMath::Luma709(r, g, b);
            auto mix = [&](float v) { return (ImU32)std::lround(v + (y - v) * kGrey); };
            c = IM_COL32(mix(r), mix(g), mix(b), (ImU32)std::lround(a * kAlpha));
         }
      }
   }

   void NoteParamDrawStart()
   {
      ImGuiContext* g = ImGui::GetCurrentContext();
      sParamDrawList = g != nullptr && g->CurrentWindow != nullptr ? ImGui::GetWindowDrawList() : nullptr;
      sParamVtxStart = sParamDrawList != nullptr ? sParamDrawList->VtxBuffer.Size : 0;
   }

   void EndParamDraw(int nodeIndex, int paramIndex)
   {
      ImGuiContext* g = ImGui::GetCurrentContext();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const bool disabled = g != nullptr && (g->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
      const bool owned = dl == sParamDrawList && sParamVtxStart <= dl->VtxBuffer.Size;
      sParamDrawList = nullptr;
      // A cable-driven param is drawn read-only the same way, but it is live: leave it alone.
      if (!disabled || !owned || (paramIndex >= 0 && Modulation::Instance().IsModulated(nodeIndex, paramIndex)))
         return;
      FadeInactive(dl, sParamVtxStart);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_ForTooltip))
      {
         if (sGateNode == nodeIndex && !sGateLabel.empty())
            Tip::Show("%s %s", T("Off: set by"), sGateLabel.c_str());
         else
            Tip::Show("%s", T("Off in this mode"));
      }
   }

   void DrawModulationBindingMenu(int nodeIndex, int paramIndex, bool hovered)
   {
      EndParamDraw(nodeIndex, paramIndex);
      // A link to this control (a chat chip, "View in Modulation Matrix"): ring it until the flash ends.
      if (nodeIndex == gModMatrixHighlightNode && paramIndex == gModMatrixHighlightParam && ImGui::GetTime() < gModMatrixHighlightUntil)
         StateRing::Draw(ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), StateRing::Kind::Target, IsThemeLight(), tok::radius_control);
      // What the user points at and last touched, for the agents' `infinite context`.
      if (hovered)
      {
         gHoverParamNode = nodeIndex;
         gHoverParamIndex = paramIndex;
         if (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsItemActive())
         {
            gTouchParamNode = nodeIndex;
            gTouchParamIndex = paramIndex;
         }
      }
      if (hovered && ImGui::GetIO().KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
      {
         if (ResetParamToDefault(nodeIndex, paramIndex, /*pushUndo=*/true))
            ImGui::ClearActiveID();
      }
      if (hovered && MenuParts::RightPressed())
      {
         gModBindingMenuNode = nodeIndex;
         gModBindingMenuParam = paramIndex;
         gOpenModBindingMenu = true;
         gParamRightClickConsumedThisFrame = true;
      }
   }


   // "mode##fitnode" -> "mode". The visible half of an ImGui label is what a
   // param is called in the matrix, the binding menu and the perf surface.
   std::string StripParamLabel(const char* label)
   {
      std::string shown(label != nullptr ? label : "");
      const size_t hash = shown.find("##");
      if (hash != std::string::npos)
         shown = shown.substr(0, hash);
      return shown;
   }

   const void* TakePendingSrcAddr(const void* fallback)
   {
      NoteParamDrawStart();  // every param widget starts here; DrawModulationBindingMenu ends it
      const void* a = gPendingSrcAddr != nullptr ? gPendingSrcAddr : fallback;
      gPendingSrcAddr = nullptr;
      return a;
   }


   // Keyboard focus for the discrete params (checkboxes, dropdowns): the same
   // Tab walk and ring as KbParamHook, called right after the widget is drawn
   // so the ring can hug its rect. Returns the queued Left/Right step (-1, 0,
   // +1) for the caller to apply the way its widget applies a click. A cable-
   // driven param is skipped: it ignores keys exactly as it ignores the mouse.
   int KbDiscreteHook(int nodeIndex, int paramIndex, bool modulated)
   {
      if (modulated)
         return 0;
      bool seen = false;
      for (const KbParamEntry& e : gKbParams)
         seen = seen || (e.node == nodeIndex && e.param == paramIndex);
      if (!seen)
         gKbParams.push_back({ nodeIndex, paramIndex });
      if (CategoryColors::GetTooltips() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && !ImGui::IsItemActive())
         HelpTip("%s", T("Click to change. With the node selected, Tab to focus it and Left/Right to step"));
      if (nodeIndex != gKbFocusNode || paramIndex != gKbFocusParam)
         return 0;
      const ImVec2 rmin = ImGui::GetItemRectMin();
      const ImVec2 rmax = ImGui::GetItemRectMax();
      StateRing::Draw(ImGui::GetWindowDrawList(), rmin, rmax, StateRing::Kind::Select, IsThemeLight(), tok::radius_control);
      const int step = gKbNudge > 0 ? 1 : (gKbNudge < 0 ? -1 : 0);
      gKbNudge = 0;
      return step;
   }


   DiscreteParamHandle RegisterDiscreteParam(const char* label, float current, float maxV,
                                             bool isBool, const std::vector<std::string>* options,
                                             bool momentary)
   {
      DiscreteParamHandle h;
      const void* srcAddr = TakePendingSrcAddr(nullptr);
      if (gCurrentNodeIndex < 0)
         return h; // a settings dialog / browser widget, not a node param
      h.registered = true;
      h.nodeIndex = gCurrentNodeIndex;
      h.paramIndex = DiscreteParamSlot(h.nodeIndex, label != nullptr ? label : "");
      if (ImGuiContext* g = ImGui::GetCurrentContext(); g != nullptr && (g->CurrentItemFlags & ImGuiItemFlags_Disabled) == 0)
      {
         sGateNode = h.nodeIndex;
         sGateLabel = StripParamLabel(label);
      }

      const std::pair<int, int> key(h.nodeIndex, h.paramIndex);
      float& slot = gDiscreteParamStore[key];
      const auto lastWritten = gDiscreteParamLastWritten.find(key);
      const bool external = lastWritten != gDiscreteParamLastWritten.end() &&
                            lastWritten->second != slot;
      h.modulated = Modulation::Instance().IsModulated(h.nodeIndex, h.paramIndex);
      h.driven = h.modulated || external;
      if (!h.driven)
         slot = current; // the widget owns the value until a cable takes it over

      ParamRef ref;
      ref.nodeIndex = h.nodeIndex;
      ref.paramIndex = h.paramIndex;
      ref.value = &slot;
      ref.minValue = 0.0f;
      ref.maxValue = maxV;
      ref.step = 1.0f; // discrete: ShapeToParam must never leave it between two states
      ref.name = StripParamLabel(label);
      ref.isBool = isBool;
      ref.isEnum = !isBool;
      ref.momentary = momentary; // a gate button: triggers pulse it instead of flipping it
      ref.srcAddr = srcAddr;
      // Only hand the option list over when the sticky store doesn't already
      // hold it: copying a dozens-long list of std::strings every frame for
      // every visible dropdown is exactly the allocation churn that made a
      // macro driving a mode feel less smooth than one driving a knob.
      if (options != nullptr)
      {
         const ParamRef* known = Modulation::Instance().KnownParam(h.nodeIndex, h.paramIndex);
         if (known == nullptr || known->enumOptions.size() != options->size() ||
             (!options->empty() && known->enumOptions.front() != options->front()))
            ref.enumOptions = *options;
      }
      Modulation::Instance().RegisterParam(ref);

      h.value = slot;
      gDiscreteParamLastWritten[key] = slot;
      h.draw = !gParamRegisterOnly;
      return h;
   }


   namespace
   {
      std::map<std::pair<int, int>, std::function<void(int)>> sMenus;

      // Where a node keeps its whole numbers and switches: only these are safe to write to later. Some controls edit a copy
      // that is gone once they are drawn.
      struct Members : ParamVisitor
      {
         std::set<const void*> whole, flag;
         void Float(const char*, float&) override {}
         void Int(const char*, int& v) override { whole.insert(&v); }
         void Bool(const char*, bool& v) override { flag.insert(&v); }
         void Text(const char*, std::string&) override {}
         void Color(const char*, float*) override {}
      };
   }

   void RememberMenu(const DiscreteParamHandle& h, const std::function<void(int)>& onSelect)
   {
      const std::pair<int, int> key(h.nodeIndex, h.paramIndex);
      if (h.registered && onSelect && (h.driven || sMenus.find(key) == sMenus.end()))
         sMenus[key] = onSelect;
   }

   void ForgetMenus(int nodeIndex)
   {
      for (auto it = sMenus.begin(); it != sMenus.end();)
         it = nodeIndex < 0 || it->first.first == nodeIndex ? sMenus.erase(it) : std::next(it);
   }

   WholeControls::WholeControls()
   {
      std::map<int, Members> of;
      for (const ParamRef& r : Modulation::Instance().FrameParams())
      {
         const std::pair<int, int> key(r.nodeIndex, r.paramIndex);
         const auto i = gIntParamStore.find(key);
         const auto d = gDiscreteParamStore.find(key);
         One o;
         o.isInt = i != gIntParamStore.end() && &i->second == r.value;
         if (!o.isInt && (d == gDiscreteParamStore.end() || &d->second != r.value))
            continue;
         auto m = of.find(r.nodeIndex);
         if (m == of.end())
         {
            m = of.emplace(r.nodeIndex, Members()).first;
            if (GraphNode* gn = FindNodeByIndex(r.nodeIndex); gn != nullptr && gn->node != nullptr)
               gn->node->VisitParams(m->second);
         }
         o.key = key;
         o.slot = r.value;
         o.lo = r.minValue, o.hi = r.maxValue;
         const auto menu = sMenus.find(key);
         if (!o.isInt && !r.isBool && menu != sMenus.end())
            o.menu = menu->second;
         else if (r.srcAddr != nullptr && m->second.whole.count(r.srcAddr) != 0)
            o.whole = static_cast<int*>(const_cast<void*>(r.srcAddr));
         else if (r.srcAddr != nullptr && m->second.flag.count(r.srcAddr) != 0)
            o.flag = static_cast<bool*>(const_cast<void*>(r.srcAddr));
         else
         {
            mUnreached += Modulation::Instance().IsModulated(key.first, key.second) ? 1 : 0;
            continue;
         }
         const auto was = gDiscreteParamLastWritten.find(key);
         o.last = o.whole != nullptr ? *o.whole : o.flag != nullptr ? (int)*o.flag
                : (int)std::lround(was != gDiscreteParamLastWritten.end() ? was->second : *r.value);
         mAll.push_back(std::move(o));
      }
   }

   void WholeControls::Take()
   {
      for (One& o : mAll)
      {
         const int v = (int)std::lround(std::clamp(*o.slot, o.lo, o.hi));
         if (v == o.last)
            continue;
         o.last = v;
         if (o.whole != nullptr)
            *o.whole = v;
         else if (o.flag != nullptr)
            *o.flag = v != 0;
         else
         {
            const bool was = gSuppressUndoCheckpoints;   // as when it is drawn: a cable makes no undo step
            gSuppressUndoCheckpoints = true;
            o.menu(v);
            gSuppressUndoCheckpoints = was;
         }
         if (o.isInt)
            gIntParamLastWritten[o.key] = v;
         else
            gDiscreteParamLastWritten[o.key] = *o.slot;
      }
   }


   // Same pin id scheme, colours and gParamPinScreenList entry as ModSlider's
   // pin - that list is what the performance matrix's "Assign Parameter" picker
   // hit-tests, so registering here is what makes a mode or a checkbox
   // assignable to a surface control. Leaves the cursor on the same line.
   // `controlHeight`, when non-zero, is the frame height of the control this
   // pin belongs to (a checkbox, a dropdown button, ...). The pin is drawn
   // vertically centred on that control instead of at the raw cursor Y -
   // fixed once here so no call site has to remember to offset it (P2). The
   // next widget still lands at the row's original, un-shifted Y: the cursor
   // is restored explicitly at the end rather than left to ImGui's SameLine
   // tracking, which would otherwise pick up the shifted line.
   void DrawDiscreteParamPin(const DiscreteParamHandle& h, const char* label, float width,
                             float controlHeight)
   {
      const int pinId = h.nodeIndex * GraphNode::kStride + GraphNode::kParamBase + h.paramIndex;
      gDrawnParamPins.insert(pinId);

      ed::BeginPin(pinId, ed::PinKind::Input);
      ed::PinPivotAlignment(ImVec2(tok::param_discrete_pin_pivot_alignment_x, tok::param_discrete_pin_pivot_alignment_y));
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      const float box = tok::pin_box;
      const ImVec2 p = controlHeight > 0.0f
         ? ImVec2(origin.x, origin.y + (controlHeight - box) * 0.5f)
         : origin;
      ImGui::SetCursorScreenPos(p);
      Ui::Claim(ImVec2(box, box));
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 c(p.x + box * 0.5f, p.y + box * 0.5f);
      const bool isLight = IsThemeLight();
      PinDot::Param(dl, c, h.modulated ? PinDot::State::Modulated : PinDot::State::Idle, isLight);
      ExpandPinHit(c, p.x + box);
      ed::EndPin();

      GraphNode* curGn = FindNodeByIndex(h.nodeIndex);
      // rowMin starts after the pin box + its SameLine gap, not at the pin
      // itself - the assign-mode highlight traces the actual widget, and
      // starting it at the pin left the highlight overhanging past the
      // widget's real left edge by the pin's own width.
      gParamPinScreenList.push_back({ h.nodeIndex, h.paramIndex, curGn ? curGn->typeName : "",
                                      StripParamLabel(label), c, ImVec2(p.x + box + tok::space_1, p.y),
                                      ImVec2(p.x + width, p.y + box + tok::space_1) });
      ImGui::SetCursorScreenPos(ImVec2(origin.x + box + tok::space_1, origin.y));
   }


   bool NodeDropdownField(const char* caption, ImVec2 size, const char* label)
   {
      return DropdownField::Draw(caption, size, label);
   }


   void NodeDropdownDriven(const char* caption, ImVec2 size, const char* label)
   {
      // a cable owns the value: the button shows it in the modulation colour and takes no clicks
      ImGui::PushStyleColor(ImGuiCol_Text, IsThemeLight() ? tok::BaseV4(tok::col::text_modulation)
                                                          : tok::BaseV4(tok::col::role_modulation));
      Ui::BeginDisabled();
      DropdownField::Draw(caption, size, label);
      Ui::EndDisabled();
      ImGui::PopStyleColor();
   }


   void DropdownButton(const char* label, const std::vector<std::string>& options,
                       int current, std::function<void(int)> onSelect, float width,
                       bool showCaption, bool segmented)
   {
      if (options.empty())
         return;
      const int lastIndex = (int)options.size() - 1;
      int safeCurrent = std::max(0, std::min(current, lastIndex));

      const DiscreteParamHandle h =
         RegisterDiscreteParam(label, (float)safeCurrent, (float)lastIndex, /*isBool=*/false, &options);
      RememberMenu(h, onSelect);
      if (h.registered)
      {
         // A cable wins over the button, exactly as it does on a slider. The
         // write goes back through onSelect rather than into a float, because
         // the node's enum is whatever that lambda assigns - some of them do
         // more than a plain store (reopen a device, reload a font).
         if (h.driven)
         {
            const int drivenIdx = std::clamp((int)lroundf(h.value), 0, lastIndex);
            if (drivenIdx != current && onSelect)
            {
               // Modulation never creates an undo entry or dirties the patch:
               // most onSelect lambdas open with PushUndoCheckpoint() for the
               // user-click path, so suppress it here. The param write still runs.
               const bool wasSuppressed = gSuppressUndoCheckpoints;
               gSuppressUndoCheckpoints = true;
               onSelect(drivenIdx);
               gSuppressUndoCheckpoints = wasSuppressed;
            }
            safeCurrent = drivenIdx;
         }
         if (!h.draw)
            return; // registered so the modulator keeps writing; just not drawn
         DrawDiscreteParamPin(h, label, width, ImGui::GetFrameHeight());
         width = std::max(tok::param_dropdown_button_min, width - tok::space_4); // the pin ate 12px + 4px of the row (DrawDiscreteParamPin's box)
      }

      const std::string caption = options[safeCurrent] + "##" + label;
      // R1: the parameter name lives inside the face, not beside it.
      const std::string inner = showCaption ? StripParamLabel(label) : std::string();
      if (segmented && !options.empty())
      {
         // Segments only when every option's text fits its cell; otherwise the labels print over each other,
         // so fall back to the dropdown face (same hit item, same behaviour).
         const float pad = tok::space_2;
         const float labelW = inner.empty() ? 0.0f : std::min(ImGui::CalcTextSize(inner.c_str()).x, width * tok::param_dropdown_button_ratio - pad) + tok::param_label_w_ratio * pad;
         const float cellW = (width - tok::space_0_5 - (inner.empty() ? tok::param_dropdown_button_cell_w : labelW)) / (float)options.size();
         for (const std::string& o : options)
            if (ImGui::CalcTextSize(o.c_str()).x + tok::space_0_5 > cellW)
            {
               segmented = false;
               break;
            }
      }
      PushDropdownStyle();
      if (h.modulated)
      {
         // Read-only look, matching a modulated slider: the value still reads
         // live, the control just stops taking input.
         ImGui::PushStyleColor(ImGuiCol_Text, IsThemeLight() ? tok::BaseV4(tok::col::text_modulation)
                                                             : tok::BaseV4(tok::col::role_modulation));
         Ui::BeginDisabled();
         if (segmented)
            DropdownField::DrawSegments(caption.c_str(), options, safeCurrent, width, inner.c_str());
         else
            NodeDropdownField(caption.c_str(), ImVec2(width, 0), inner.c_str());
         Ui::EndDisabled();
         ImGui::PopStyleColor();
         // BeginDisabled swallows hover, so ask the rect directly - otherwise
         // there is no way to right-click a modulated dropdown to unbind it.
         DrawModulationBindingMenu(h.nodeIndex, h.paramIndex,
                                   ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(),
                                                              ImGui::GetItemRectMax()));
      }
      else if (segmented)
      {
         // Short choices: a click selects directly (no popup); everything else is the dropdown's contract.
         const int picked = DropdownField::DrawSegments(caption.c_str(), options, safeCurrent, width, inner.c_str());
         if (picked >= 0 && picked != safeCurrent && onSelect)
            onSelect(picked);
      }
      else if (NodeDropdownField(caption.c_str(), ImVec2(width, 0), inner.c_str()))
      {
         gDropdown.options = options;
         gDropdown.categories.clear(); // this call site has no category grouping - drop whatever the last dropdown left behind
         gDropdown.onSelect = std::move(onSelect);
         gDropdown.current = safeCurrent;
         gDropdown.justOpened = true;
         gDropdown.focusSearch = false;
      }
      if (h.registered && h.draw)
      {
         // Tab + Left/Right on a focused dropdown steps to the previous / next option.
         const int step = KbDiscreteHook(h.nodeIndex, h.paramIndex, h.modulated);
         const int stepped = std::clamp(safeCurrent + step, 0, lastIndex);
         if (step != 0 && stepped != safeCurrent && onSelect) // empty if a click just moved it into gDropdown
            onSelect(stepped);
      }
      PopDropdownStyle();
   }


   void PushCheckboxStyle()
   {
      const bool isLight = IsThemeLight();
      // Same budget as PushDropdownStyle, and deliberately the same dark fill
      // - both are recesses in the same body, so they should read as the
      // same depth of chrome. CheckMark is the one element allowed full
      // accent brightness (bumped here vs. the old value): once the frame
      // stops competing with it, the checked state can and should be the
      // loudest thing in an unchecked row of quiet frames. See P10.
      ImGui::PushStyleColor(ImGuiCol_FrameBg, isLight ? tok::BaseV4(tok::col::surface_hi) : tok::BaseV4(tok::col::edge_lo));
      ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, isLight ? tok::BaseV4(tok::col::surface_hi) : tok::BaseV4(tok::col::edge_lo_light));
      ImGui::PushStyleColor(ImGuiCol_FrameBgActive, isLight ? tok::BaseV4(tok::col::surface_mid) : tok::BaseV4(tok::col::surface_lo_pale_fixed));
      ImGui::PushStyleColor(ImGuiCol_CheckMark, isLight ? tok::BaseV4(tok::col::accent) : tok::BaseV4(tok::col::accent_alt));
      ImGui::PushStyleColor(ImGuiCol_Border, isLight ? tok::BaseV4(tok::col::edge_mid_light_fixed) : tok::BaseV4(tok::col::edge_lo));
      ImGui::PushStyleColor(ImGuiCol_Text, isLight ? tok::BaseV4(tok::col::edge_lo) : tok::BaseV4(tok::col::edge_hi));
      ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, tok::radius_control);
      ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
   }


   // The node checkbox: the design-system box (CheckBox::Draw: rounded field-well tint, accent fill, self-drawing
   // tick) with ImGui::Checkbox's footprint (frame-height square, inner spacing, label), so rows keep their grid.
   // `modulated` swaps the accent for the modulation amber. Returns true when a click flipped the value.
   bool NodeCheckbox(const char* label, bool* value, bool modulated)
   {
      const ImGuiStyle& st = ImGui::GetStyle();
      const float box = ImGui::GetFrameHeight();
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float textW = ImGui::CalcTextSize(label, nullptr, true).x;
      const bool clicked = UiInteract::Hit(label, ImVec2(box + (textW > 0.0f ? st.ItemInnerSpacing.x + textW : 0.0f), box));
      const bool hovered = ImGui::IsItemHovered();
      const ImGuiID iid = ImGui::GetItemID();
      UiAudit::NoteKind("checkbox", label);
      if (clicked)
         *value = !*value;
      const float hv = UiAnim::Hover(iid, hovered, tok::motion_hover_in, tok::motion_hover_out);
      const float onv = UiAnim::Hover(iid ^ 0x5bd1e995u, *value, tok::motion_on, tok::motion_off);   // ui-audit-ok: hash mixing constant for the animation id
      const ImVec4 amber = IsThemeLight() ? tok::BaseV4(tok::col::state_warn) : tok::BaseV4(tok::col::role_modulation);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 bp(p.x + (box - CheckBox::Size()) * 0.5f, p.y + (box - CheckBox::Size()) * 0.5f);
      CheckBox::Draw(dl, bp, onv, hv, modulated ? &amber : nullptr);
      if (textW > 0.0f)
      {
         const char* end = ImGui::FindRenderedTextEnd(label);
         dl->AddText(ImVec2(p.x + box + st.ItemInnerSpacing.x, p.y + st.FramePadding.y), ImGui::GetColorU32(ImGuiCol_Text), label, end);
      }
      if (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible)
         dl->AddRect(ImVec2(bp.x - tok::space_0_5, bp.y - tok::space_0_5), ImVec2(bp.x + CheckBox::Size() + tok::space_0_5, bp.y + CheckBox::Size() + tok::space_0_5),
                     ImGui::GetColorU32(ImGuiCol_NavHighlight), tok::radius_control + tok::space_0_5, 0, tok::param_node_checkbox_stroke);
      return clicked;
   }


   void PopCheckboxStyle()
   {
      ImGui::PopStyleVar(2);
      ImGui::PopStyleColor(6);
   }


   // Same P10 budget as PushCheckboxStyle/PushDropdownStyle, applied to a
   // plain ImGui::SliderFloat/SliderInt track: the track fill is a recess
   // within ~0.06 luminance of the node/panel body in dark, no border stroke
   // in dark (FrameBorderSize 0), and the grab is the one element allowed to
   // sit at accent brightness so it stays findable against a quiet track.
   // Light keeps a hairline border, same reasoning as the dropdown/checkbox
   // case: the panel there is bright enough that a recess needs a real edge.
   // Never hand-roll a one-off slider colour at a call site - this is the
   // one place it's defined (P11).
   void PushSliderStyle()
   {
      const bool isLight = IsThemeLight();
      ImGui::PushStyleColor(ImGuiCol_FrameBg, isLight ? tok::BaseV4(tok::col::surface_hi) : tok::BaseV4(tok::col::edge_lo));
      ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, isLight ? tok::BaseV4(tok::col::surface_hi) : tok::BaseV4(tok::col::edge_lo_light));
      ImGui::PushStyleColor(ImGuiCol_FrameBgActive, isLight ? tok::BaseV4(tok::col::surface_mid) : tok::BaseV4(tok::col::surface_lo_pale_fixed));
      ImGui::PushStyleColor(ImGuiCol_SliderGrab, isLight ? tok::BaseV4(tok::col::accent) : tok::BaseV4(tok::col::accent_alt));
      ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, isLight ? tok::BaseV4(tok::col::accent) : tok::BaseV4(tok::col::accent_alt));
      ImGui::PushStyleColor(ImGuiCol_Border, isLight ? tok::BaseV4(tok::col::edge_mid_light_fixed) : tok::BaseV4(tok::col::edge_lo));
      ImGui::PushStyleColor(ImGuiCol_Text, isLight ? tok::BaseV4(tok::col::edge_lo) : tok::BaseV4(tok::col::edge_hi));
      ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, tok::radius_control);
      ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
   }


   void PopSliderStyle()
   {
      ImGui::PopStyleVar(2);
      ImGui::PopStyleColor(7);
   }


   uint64_t UidForIndex(int nodeIndex)
   {
      GraphNode* gn = FindNodeByIndex(nodeIndex);
      return gn != nullptr ? gn->uid : 0;
   }


   IPredictor* PredictorForParam(int nodeIndex, int paramIndex)
   {
      const Modulation::Source s = Modulation::Instance().ModulatorFor(nodeIndex, paramIndex);
      if (s.nodeIndex < 0)
         return nullptr;
      GraphNode* gn = FindNodeByIndex(s.nodeIndex);
      return (gn != nullptr && gn->node != nullptr) ? dynamic_cast<IPredictor*>(gn->node.get()) : nullptr;
   }


   // Why a predictor (green) source may not be bound to this destination, or nullptr if it may.
   // Every user-facing bind path calls this; patch load / paste / undo cannot (the destination has
   // not registered yet), so they rely on the apply loop's own discrete guard instead.
   const char* PredictorBindRefusal(INode* srcNode, int dstNodeIndex, int dstParamIndex)
   {
      if (srcNode == nullptr || dynamic_cast<IPredictor*>(srcNode) == nullptr)
         return nullptr;
      const ParamRef* known = Modulation::Instance().KnownParam(dstNodeIndex, dstParamIndex);
      if (known != nullptr && (known->isEnum || known->isBool))
         return "A predictor drives continuous parameters only, not switches or menus";
      return nullptr;
   }


   // A predictor bound to a discrete param is inert: the apply loop never writes it.
   bool IsInertPredictorBinding(int dstNodeIndex, int dstParamIndex)
   {
      return PredictorForParam(dstNodeIndex, dstParamIndex) != nullptr &&
             PredictorBindRefusal(FindNodeByIndex(Modulation::Instance().ModulatorFor(dstNodeIndex, dstParamIndex).nodeIndex)->node.get(),
                                  dstNodeIndex, dstParamIndex) != nullptr;
   }


   // Anything from the Prediction category that drives a parameter reads as "predicted"
   // (green): Predictive LFO / Macro (IPredictor) and Predictive Modulator alike. Only the
   // IPredictor ones also get the grab/ghost machinery above.
   bool IsPredictionSourceNode(const GraphNode* gn)
   {
      return gn != nullptr && gn->node != nullptr &&
             (gn->category == "Prediction" || dynamic_cast<IPredictor*>(gn->node.get()) != nullptr);
   }


   bool IsPredictionBinding(int nodeIndex, int paramIndex)
   {
      const Modulation::Source s = Modulation::Instance().ModulatorFor(nodeIndex, paramIndex);
      return s.nodeIndex >= 0 && IsPredictionSourceNode(FindNodeByIndex(s.nodeIndex));
   }


   // Fader position (0..1) <-> parameter value, honouring the widget's own taper when it has one.
   float ParamToPos(const ParamRef& r, float v)
   {
      if (r.valueToPos != nullptr)
         return std::clamp(r.valueToPos(v, r.minValue, r.maxValue), 0.0f, 1.0f);
      const float span = r.maxValue - r.minValue;
      return span != 0.0f ? std::clamp((v - r.minValue) / span, 0.0f, 1.0f) : 0.0f;
   }

   float PosToParam(const ParamRef& r, float pos)
   {
      if (r.posToValue != nullptr)
         return r.posToValue(pos, r.minValue, r.maxValue);
      return r.minValue + (r.maxValue - r.minValue) * pos;
   }


   PredictorGrabCtx BeginPredictorGrab(const ParamRef& ref)
   {
      PredictorGrabCtx c;
      c.pred = PredictorForParam(ref.nodeIndex, ref.paramIndex);
      if (c.pred == nullptr)
         return c;
      c.key = ParamKey{ UidForIndex(ref.nodeIndex), ref.paramIndex };
      c.editable = ImGui::GetIO().KeyShift || gPredictorGrabsPrev.count(c.key) > 0;
      return c;
   }


   // Predictor destination widgets: clean view with no overlaid dots.
   void DrawPredictorDecor(const ParamRef& ref, float laneMin, float laneMax, float laneY)
   {
      (void)ref; (void)laneMin; (void)laneMax; (void)laneY;
   }


   // Call right after the widget's item is drawn (so the IsItem* queries refer to it).
   void EndPredictorGrab(const PredictorGrabCtx& c, const ParamRef& ref)
   {
      if (c.pred == nullptr || !c.editable)
         return;
      // Release velocity from the last <=100 ms of this grab, in fader space. Computed here rather
      // than read from MovementStats: that engine lives on the log worker thread and sees the
      // release late, while OnRelease needs the number on the frame the hand lets go.
      struct Track { double t[8]; float pos[8]; int n = 0; };
      static std::map<ParamKey, Track> sTracks;
      Track& tr = sTracks[c.key];
      const double now = ImGui::GetTime();
      if (ImGui::IsItemActivated())
      {
         PushUndoCheckpoint();
         tr.n = 0;
         c.pred->OnGrab(c.key);
      }
      if (ImGui::IsItemActive())
      {
         gPredictorGrabs.insert(c.key);
         const float pos = ParamToPos(ref, *ref.value);
         if (tr.n == 8)
         {
            std::copy(tr.t + 1, tr.t + 8, tr.t);
            std::copy(tr.pos + 1, tr.pos + 8, tr.pos);
            tr.n = 7;
         }
         tr.t[tr.n] = now;
         tr.pos[tr.n] = pos;
         ++tr.n;
      }
      if (ImGui::IsItemDeactivated())
      {
         float vel = 0.0f;
         if (tr.n >= 2)
         {
            int i0 = tr.n - 1;
            while (i0 > 0 && tr.t[tr.n - 1] - tr.t[i0 - 1] <= 0.1)
               --i0;
            const double span = tr.t[tr.n - 1] - tr.t[i0];
            if (i0 < tr.n - 1 && span > 1e-3)
               vel = (float)((tr.pos[tr.n - 1] - tr.pos[i0]) / span);
         }
         c.pred->OnRelease(c.key, ParamToPos(ref, *ref.value), vel);
         tr.n = 0;
      }
   }
}
