// Field node parameter bodies and scopes (moved verbatim from main.cpp).
#include "app/ui/design/TokenColors.h"
#include "app/graph/NodeParams.h"
#include "app/ui/design/components/Tip.h"
#include "app/AppShared.h"
#include "app/ui/design/DrawParam.h"
#include "app/panels/FieldPatcherPanel.h"
#include "app/ui/design/components/AudioViz.h"
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/UiScope.h"

namespace app
{
   // Drains WavetableNode's MeterRing into a small cache on the node itself
   // and redraws the trace from that cache at most 30x/sec (README.md §1's
   // scope-drawing cap), regardless of how often the app frame runs.
   // ui-content-begin: node visualizer: the signal picture (trace, spectrum, meter, grid)
   void DrawWavetableScope(WavetableNode* n, float h, float width)
   {
      const double now = ImGui::GetTime();
      if (n->scopeCacheTime < 0.0 || now - n->scopeCacheTime > 1.0 / tok::motion_hz_scope)
      {
         float buf[WavetableNode::kScopeCacheCapacity];
         const int count = n->ReadScope(buf, WavetableNode::kScopeCacheCapacity);
         if (count > 0)
         {
            std::copy(buf, buf + count, n->scopeCache);
            n->scopeCacheCount = count;
         }
         n->scopeCacheTime = now;
      }

      const float w = width > 0.0f ? width : gAudioContentW;
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 br(origin.x + w, origin.y + h);
      AudioViz::Fill(dl, origin, br);
      dl->PushClipRect(origin, br, true);

      const float midY = origin.y + h * 0.5f;
      for (int i = 1; i < 8; i++)
         dl->AddLine(ImVec2(origin.x + w * i / tok::field_params_wavetable_scope_ratio, origin.y), ImVec2(origin.x + w * i / tok::field_params_wavetable_scope_ratio, br.y),
                     ScopeGridCol(), tok::field_params_wavetable_scope_stroke);
      AudioViz::MidLine(dl, origin.x, br.x, midY);

      if (n->scopeCacheCount > 1)
      {
         const bool isLight = IsThemeLight();
         const int count = n->scopeCacheCount;
         for (int pass = 0; pass < 2; pass++)
         {
            dl->PathClear();
            for (int i = 0; i < count; i++)
            {
               const float t = (float)i / (float)(count - 1);
               const float v = std::max(-1.0f, std::min(1.0f, n->scopeCache[i]));
               dl->PathLineTo(ImVec2(origin.x + t * w, midY - v * h * tok::field_params_path_line_to_y));
            }
            const ImU32 strokeCol = isLight
               ? (pass == 0 ? tok::Base(tok::col::accent, tok::field_params_wavetable_scope_accent_alpha) : tok::Base(tok::col::accent))
               : (pass == 0 ? tok::Role(tok::col::accent_pale_muted_warm, tok::field_params_wavetable_scope_accent_pale_muted_warm_alpha) : tok::Role(tok::col::accent_alt, tok::field_params_wavetable_scope_accent_alt_alpha));
            dl->PathStroke(strokeCol, 0, pass == 0 ? tok::field_params_path_stroke_lg : tok::field_params_path_stroke_sm);
         }
      }
      else
      {
         if (!EmptyState::gMuted)
            dl->AddText(ImVec2(origin.x + tok::space_2, origin.y + tok::space_1), ScopeTextCol(), "idle");
      }

      dl->PopClipRect();
      AudioViz::Border(dl, origin, br);
      Ui::Claim(ImVec2(w, h));
   }
   // ui-content-end


   // ui-content-begin: node visualizer: the signal picture (trace, spectrum, meter, grid)
   void DrawFieldSampleScope(FieldSampleNode* n, float h, float width)
   {
      const double now = ImGui::GetTime();
      if (n->scopeCacheTime < 0.0 || now - n->scopeCacheTime > 1.0 / tok::motion_hz_scope)
      {
         float buf[FieldSampleNode::kScopeCacheCapacity];
         const int count = n->ReadScope(buf, FieldSampleNode::kScopeCacheCapacity);
         if (count > 0)
         {
            std::copy(buf, buf + count, n->scopeCache);
            n->scopeCacheCount = count;
         }
         n->scopeCacheTime = now;
      }

      const float w = width > 0.0f ? width : gAudioContentW;
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 br(origin.x + w, origin.y + h);
      AudioViz::Fill(dl, origin, br);
      dl->PushClipRect(origin, br, true);

      const float midY = origin.y + h * 0.5f;
      for (int i = 1; i < 8; i++)
         dl->AddLine(ImVec2(origin.x + w * i / tok::field_params_sample_scope_ratio, origin.y), ImVec2(origin.x + w * i / tok::field_params_sample_scope_ratio, br.y),
                     ScopeGridCol(), tok::field_params_sample_scope_stroke);
      AudioViz::MidLine(dl, origin.x, br.x, midY);

      if (n->scopeCacheCount > 1)
      {
         const bool isLight = IsThemeLight();
         const int count = n->scopeCacheCount;
         for (int pass = 0; pass < 2; pass++)
         {
            dl->PathClear();
            for (int i = 0; i < count; i++)
            {
               const float t = (float)i / (float)(count - 1);
               const float v = std::max(-1.0f, std::min(1.0f, n->scopeCache[i]));
               dl->PathLineTo(ImVec2(origin.x + t * w, midY - v * h * tok::field_params_path_line_to_y));
            }
            const ImU32 strokeCol = isLight
               ? (pass == 0 ? tok::Base(tok::col::accent, tok::field_params_sample_scope_accent_alpha) : tok::Base(tok::col::accent))
               : (pass == 0 ? tok::Role(tok::col::accent_pale_muted_warm, tok::field_params_sample_scope_accent_pale_muted_warm_alpha) : tok::Role(tok::col::accent_alt, tok::field_params_sample_scope_accent_alt_alpha));
            dl->PathStroke(strokeCol, 0, pass == 0 ? tok::field_params_path_stroke_lg : tok::field_params_path_stroke_sm);
         }
      }
      else
      {
         if (!EmptyState::gMuted)
            dl->AddText(ImVec2(origin.x + tok::space_2, origin.y + tok::space_1), ScopeTextCol(), "idle");
      }

      dl->PopClipRect();
      AudioViz::Border(dl, origin, br);
      Ui::Claim(ImVec2(w, h));
   }
   // ui-content-end


   // Spectral Field preview: 64 log bands, input as a faint fill, output as
   // the stroke. dB scale -90..0.
   // ui-content-begin: node visualizer: the signal picture (trace, spectrum, meter, grid)
   void DrawSpectralFieldSpectrum(SpectralFieldNode* n, float h, float width)
   {
      constexpr int kB = SpectralFieldNode::kBands;
      float in[kB], out[kB];
      const bool valid = n->ReadSpectrum(in, out);

      const float w = width > 0.0f ? width : gAudioContentW;
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 br(origin.x + w, origin.y + h);
      AudioViz::Fill(dl, origin, br);
      dl->PushClipRect(origin, br, true);
      for (int i = 1; i < 4; i++)
         dl->AddLine(ImVec2(origin.x, origin.y + h * i / tok::field_params_spectral_spectrum_ratio), ImVec2(br.x, origin.y + h * i / tok::field_params_spectral_spectrum_ratio), ScopeGridCol(), tok::field_params_spectral_spectrum_stroke);

      if (valid)
      {
         auto yFor = [&](float mag) {
            const float db = 20.0f * std::log10(std::max(mag, 1e-6f));
            const float t = std::clamp((db + 90.0f) / 90.0f, 0.0f, 1.0f);
            return br.y - t * h;
         };
         const bool isLight = IsThemeLight();
         const ImU32 fillCol = isLight ? tok::Base(tok::col::accent, tok::field_params_spectral_spectrum_accent_alpha) : tok::Base(tok::col::accent_pale_muted_warm, tok::field_params_spectral_spectrum_accent_pale_muted_warm_alpha);
         const ImU32 strokeCol = isLight ? tok::Base(tok::col::accent) : tok::Base(tok::col::accent_alt, tok::field_params_spectral_spectrum_accent_alt_alpha);
         const float bw = w / (float)kB;
         for (int i = 0; i < kB; i++)
            dl->AddRectFilled(ImVec2(origin.x + i * bw, yFor(in[i])), ImVec2(origin.x + (i + 1) * bw, br.y), fillCol);
         dl->PathClear();
         for (int i = 0; i < kB; i++)
            dl->PathLineTo(ImVec2(origin.x + (i + tok::field_params_spectral_spectrum_inset) * bw, yFor(out[i])));
         dl->PathStroke(strokeCol, 0, tok::field_params_path_stroke_sm);
      }
      else
      {
         if (!EmptyState::gMuted)
            dl->AddText(ImVec2(origin.x + tok::space_2, origin.y + tok::space_1), ScopeTextCol(), "idle");
      }

      dl->PopClipRect();
      AudioViz::Border(dl, origin, br);
      Ui::Claim(ImVec2(w, h));
   }
   // ui-content-end


   // ui-content-begin: node visualizer: the signal picture (trace, spectrum, meter, grid)
   void DrawFieldSynthScope(FieldSynthNode* n, float h, float width)
   {
      const double now = ImGui::GetTime();
      if (n->scopeCacheTime < 0.0 || now - n->scopeCacheTime > 1.0 / tok::motion_hz_scope)
      {
         float buf[FieldSynthNode::kScopeCacheCapacity];
         const int count = n->ReadScope(buf, FieldSynthNode::kScopeCacheCapacity);
         if (count > 0)
         {
            std::copy(buf, buf + count, n->scopeCache);
            n->scopeCacheCount = count;
         }
         n->scopeCacheTime = now;
      }

      const float w = width > 0.0f ? width : gAudioContentW;
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 br(origin.x + w, origin.y + h);
      AudioViz::Fill(dl, origin, br);
      dl->PushClipRect(origin, br, true);

      const float midY = origin.y + h * 0.5f;
      for (int i = 1; i < 8; i++)
         dl->AddLine(ImVec2(origin.x + w * i / tok::field_params_synth_scope_ratio, origin.y), ImVec2(origin.x + w * i / tok::field_params_synth_scope_ratio, br.y),
                     ScopeGridCol(), tok::field_params_synth_scope_stroke);
      AudioViz::MidLine(dl, origin.x, br.x, midY);

      if (n->scopeCacheCount > 1)
      {
         const bool isLight = IsThemeLight();
         const int count = n->scopeCacheCount;
         for (int pass = 0; pass < 2; pass++)
         {
            dl->PathClear();
            for (int i = 0; i < count; i++)
            {
               const float t = (float)i / (float)(count - 1);
               const float v = std::max(-1.0f, std::min(1.0f, n->scopeCache[i]));
               dl->PathLineTo(ImVec2(origin.x + t * w, midY - v * h * tok::field_params_path_line_to_y));
            }
            const ImU32 strokeCol = isLight
               ? (pass == 0 ? tok::Base(tok::col::accent, tok::field_params_synth_scope_accent_alpha) : tok::Base(tok::col::accent))
               : (pass == 0 ? tok::Role(tok::col::accent_pale_muted_warm, tok::field_params_synth_scope_accent_pale_muted_warm_alpha) : tok::Role(tok::col::accent_alt, tok::field_params_synth_scope_accent_alt_alpha));
            dl->PathStroke(strokeCol, 0, pass == 0 ? tok::field_params_path_stroke_lg : tok::field_params_path_stroke_sm);
         }
      }
      else
      {
         if (!EmptyState::gMuted)
            dl->AddText(ImVec2(origin.x + tok::space_2, origin.y + tok::space_1), ScopeTextCol(), "idle");
      }

      dl->PopClipRect();
      AudioViz::Border(dl, origin, br);
      Ui::Claim(ImVec2(w, h));
   }
   // ui-content-end


   // Last two bars (8 beats) of what the script played: one bar per note,
   // pitch on the y axis (auto-ranged to what is on screen, never narrower
   // than an octave), brightness = velocity. Reads main-thread readouts only.
   // ui-content-begin: node preview: the node's output picture
   void DrawFieldNotesRoll(FieldNotesNode* n, float h, float width)
   {
      const float w = width > 0.0f ? width : gAudioContentW;
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 br(origin.x + w, origin.y + h);
      AudioViz::Fill(dl, origin, br);
      dl->PushClipRect(origin, br, true);

      constexpr double kWindowBeats = 8.0;
      const double nowBeat = Transport::Instance().Beats();
      const double startBeat = nowBeat - kWindowBeats;

      for (int i = 1; i < 8; i++)
         dl->AddLine(ImVec2(origin.x + w * i / tok::field_params_notes_roll_ratio, origin.y), ImVec2(origin.x + w * i / tok::field_params_notes_roll_ratio, br.y),
                     ScopeGridCol(), tok::field_params_notes_roll_stroke);

      float lo = 127.0f, hi = 0.0f;
      int visible = 0;
      for (int i = 0; i < n->RollCount(); i++)
      {
         const auto& r = n->RollAt(i);
         if (r.beat < startBeat || r.beat > nowBeat + 0.01) continue;
         lo = std::min(lo, r.note);
         hi = std::max(hi, r.note);
         visible++;
      }

      if (visible == 0)
      {
         if (!EmptyState::gMuted)
            dl->AddText(ImVec2(origin.x + tok::space_2, origin.y + tok::space_1), ScopeTextCol(), "idle");
      }
      else
      {
         if (hi - lo < 11.0f)
         {
            const float mid = 0.5f * (hi + lo);
            lo = mid - 5.5f;
            hi = mid + 5.5f;
         }
         const bool isLight = IsThemeLight();
         const float barH = std::max(tok::field_params_bar_h_min, h / (hi - lo + tok::field_params_notes_roll_bar_h));
         const float barW = std::max(tok::field_params_bar_h_min, w / (float)(kWindowBeats * tok::field_params_notes_roll_bar_w));
         for (int i = 0; i < n->RollCount(); i++)
         {
            const auto& r = n->RollAt(i);
            if (r.beat < startBeat || r.beat > nowBeat + 0.01) continue;
            const float x = origin.x + (float)((r.beat - startBeat) / kWindowBeats) * w;
            const float y = br.y - barH - ((r.note - lo + 1.0f) / (hi - lo + tok::field_params_notes_roll_bar_h)) * (h - barH);
            const float v = std::max(0.15f, std::min(1.0f, r.vel));
            const ImU32 col = isLight ? tok::Base(tok::col::accent) : tok::Base(tok::col::accent_alt, tok::field_params_notes_roll_accent_alt_alpha);
            ImVec4 c = ImGui::ColorConvertU32ToFloat4(col);
            c.w *= v;
            dl->AddRectFilled(ImVec2(x, y), ImVec2(x + barW, y + barH), ImGui::ColorConvertFloat4ToU32(c), 1.0f);
         }
      }

      dl->PopClipRect();
      AudioViz::Border(dl, origin, br);
      Ui::Claim(ImVec2(w, h));
   }
   // ui-content-end


   namespace
   {
      using FieldElementParamsRow = params::Row<FieldElementNode>;
   }

   void DrawFieldElementParams(FieldElementNode* n)
   {
      gParamWidthLive = std::max(gParamWidthLive, kPreviewSize);   // sliders as wide as the preview and buttons above them
      n->SetNodeIndex(gCurrentNodeIndex);

      if (!gParamRegisterOnly)
      {
         DrawFieldDeviceControls<FieldElementNode>(n, "element", &FieldElementNode::PresetNames(),
                                                   [](FieldElementNode* n2, int i) { n2->presetIndex = i; n2->LoadPreset(i); });

         if (ActionButton::Draw("Edit Field...", ImVec2(kPreviewSize, 0)))
         {
            gFieldElementEditor = n;
            gFieldElementEditorOpen = true;
         }
         if (ActionButton::Draw(T("Boxes"), ImVec2(kPreviewSize, 0)) && gCurrentNodeIndex >= 0 && gCurrentNodeIndex < (int)gNodes.size())
            FieldPatcherOpenNode(gNodes[gCurrentNodeIndex].uid);

         if (!n->LastError().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::V4(tok::field_params_element_shade), "%s", n->LastError().c_str());
            PopTextWrapWidth();
         }

         if (n->WasTruncated())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::role_modulation), "Truncated to %s vertices", UiFmt::Count((long long)(n->ActualElementCount())).c);
            PopTextWrapWidth();
         }

         if (!n->Notice().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::role_modulation), "%s", n->Notice().c_str());
            PopTextWrapWidth();
         }

         if (n->State().CellCount() > 0)
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextDisabled("%s", n->CostReadout());
            PopTextWrapWidth();
         }
      }

      Ui::DrawParam(n, FieldElementParamsRow::SliderInt<&FieldElementNode::maxElements>("max elements", params::FieldElement::max_elements_lo, params::FieldElement::max_elements_hi));
      if (!n->input)
         Ui::DrawParam(n, FieldElementParamsRow::SliderInt<&FieldElementNode::generateCount>("generate count", params::FieldElement::generate_count_lo, params::FieldElement::generate_count_hi));

      {
         bool publish = n->publishScalarOutput;
         bool byUser = false;
         if (ModCheckbox("publish scalar output", &publish, &byUser) && publish != n->publishScalarOutput)
         {
            if (byUser)
               PushUndoCheckpoint();   // a cable flipping it is not an edit
            if (!publish && FieldOutputPinHasLiveCable(gCurrentNodeIndex, 1))
            {
               n->pinRefusal = "refused: publish output is still wired";
            }
            else
            {
               n->publishScalarOutput = publish;
               n->pinRefusal.clear();
            }
         }
         if (!gParamRegisterOnly && !n->pinRefusal.empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::text_warn), "%s", n->pinRefusal.c_str());
            PopTextWrapWidth();
         }
      }

      DrawFieldParamSliders(n);
   }


   namespace
   {
      using FieldPrimitiveParamsRow = params::Row<FieldPrimitiveNode>;
      const FieldPrimitiveParamsRow kFieldPrimitiveParamsRows[] = {
         FieldPrimitiveParamsRow::SliderInt<&FieldPrimitiveNode::count>("count", params::FieldPrimitive::count_lo, params::FieldPrimitive::count_hi),
         FieldPrimitiveParamsRow::SliderInt<&FieldPrimitiveNode::maxElements>("max elements", params::FieldPrimitive::max_elements_lo, params::FieldPrimitive::max_elements_hi),
      };
   }

   void DrawFieldPrimitiveParams(FieldPrimitiveNode* n)
   {
      gParamWidthLive = std::max(gParamWidthLive, kPreviewSize);   // sliders as wide as the preview and buttons above them
      n->SetNodeIndex(gCurrentNodeIndex);

      if (!gParamRegisterOnly)
      {
         DrawFieldDeviceControls<FieldPrimitiveNode>(n, "primitive", &FieldPrimitiveNode::PresetNames(),
                                                     [](FieldPrimitiveNode* n2, int i) { n2->presetIndex = i; n2->LoadPreset(i); });

         if (ActionButton::Draw("Edit Field...", ImVec2(kPreviewSize, 0)))
         {
            gFieldPrimitiveEditor = n;
            gFieldPrimitiveEditorOpen = true;
         }
         if (ActionButton::Draw(T("Boxes"), ImVec2(kPreviewSize, 0)) && gCurrentNodeIndex >= 0 && gCurrentNodeIndex < (int)gNodes.size())
            FieldPatcherOpenNode(gNodes[gCurrentNodeIndex].uid);

         if (!n->LastError().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::V4(tok::field_params_primitive_shade), "%s", n->LastError().c_str());
            PopTextWrapWidth();
         }

         if (n->WasTruncated())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::role_modulation), "Truncated to %s vertices", UiFmt::Count((long long)(n->ActualElementCount())).c);
            PopTextWrapWidth();
         }

         if (!n->Notice().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::role_modulation), "%s", n->Notice().c_str());
            PopTextWrapWidth();
         }

         if (n->State().CellCount() > 0)
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextDisabled("%s", n->CostReadout());
            PopTextWrapWidth();
         }
      }

      {
         // A Field Modulator is always a value (VisitParams forces it), so its box is shown but locked. It is
         // still drawn: the controls after it keep their numbers, which saved bindings point at.
         const bool locked = dynamic_cast<FieldModulatorNode*>(n) != nullptr;
         bool value = n->valueMode;
         bool byUser = false;
         if (locked)
            Ui::BeginDisabled();
         const bool flipped = ModCheckbox("value", &value, &byUser);
         if (locked)
            Ui::EndDisabled();
         if (flipped && !locked && value != n->valueMode)
         {
            if (byUser)
               PushUndoCheckpoint();   // a cable flipping it is not an edit
            n->valueMode = value;
            if (value)
               n->publishScalarOutput = true;
         }
      }
      static const std::vector<std::string> kTopologies = {
         "Points", "Plane (Grid)", "Sphere", "Cylinder", "Torus", "Disc"
      };
      if (!n->valueMode || gParamRegisterOnly)
      {
         DropdownButton("topology", kTopologies, n->topology, [n](int i) { n->topology = i; });
         Ui::DrawParams(n, kFieldPrimitiveParamsRows);
      }

      if (!n->valueMode || gParamRegisterOnly)
      {
         bool publish = n->publishScalarOutput;
         bool byUser = false;
         if (ModCheckbox("publish scalar output", &publish, &byUser) && publish != n->publishScalarOutput)
         {
            if (byUser)
               PushUndoCheckpoint();   // a cable flipping it is not an edit
            if (!publish && FieldOutputPinHasLiveCable(gCurrentNodeIndex, 1))
            {
               n->pinRefusal = "refused: publish output is still wired";
            }
            else
            {
               n->publishScalarOutput = publish;
               n->pinRefusal.clear();
            }
         }
         if (!gParamRegisterOnly && !n->pinRefusal.empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::text_warn), "%s", n->pinRefusal.c_str());
            PopTextWrapWidth();
         }
      }

      DrawFieldParamSliders(n);
   }


   void DrawFieldSampleParams(FieldSampleNode* n)
   {
      gParamWidthLive = std::max(gParamWidthLive, kPreviewSize);   // sliders as wide as the preview and buttons above them
      n->SetNodeIndex(gCurrentNodeIndex);

      if (!gParamRegisterOnly)
      {
         DrawFieldDeviceControls<FieldSampleNode>(n, "sample", &FieldSampleNode::PresetNames(),
                                                  [](FieldSampleNode* n2, int i) { n2->presetIndex = i; n2->LoadPreset(i); });

         if (ActionButton::Draw("Edit Field...", ImVec2(kPreviewSize, 0)))
         {
            gFieldSampleEditor = n;
            gFieldSampleEditorOpen = true;
         }

         if (!n->LastError().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::V4(tok::field_params_sample_shade), "%s", n->LastError().c_str());
            PopTextWrapWidth();
         }

         if (!n->Notice().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::role_modulation), "%s", n->Notice().c_str());
            PopTextWrapWidth();
         }

         uint64_t faults = n->FaultCount();
         if (faults > 0)
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::text_warn), "%llu NaN/inf recovery event(s)", (unsigned long long)faults);
            PopTextWrapWidth();
         }
      }

      {
         bool expose = n->exposeRmsOutput;
         bool byUser = false;
         if (ModCheckbox("expose rms output", &expose, &byUser) && expose != n->exposeRmsOutput)
         {
            if (byUser)
               PushUndoCheckpoint();   // a cable flipping it is not an edit
            if (!expose && FieldOutputPinHasLiveCable(gCurrentNodeIndex, 1))
            {
               n->pinRefusal = "refused: rms output is still wired";
            }
            else
            {
               n->exposeRmsOutput = expose;
               n->pinRefusal.clear();
            }
         }
         if (!gParamRegisterOnly && !n->pinRefusal.empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::text_warn), "%s", n->pinRefusal.c_str());
            PopTextWrapWidth();
         }
      }

      DrawFieldParamSliders(n);
   }


   namespace
   {
      using SpectralFieldParamsRow = params::Row<SpectralFieldNode>;
      const SpectralFieldParamsRow kSpectralFieldParamsRows[] = {
         SpectralFieldParamsRow::Choice<&SpectralFieldNode::sizeIndex>("size", &SpectralFieldNode::SizeNames),
         SpectralFieldParamsRow::Slider<&SpectralFieldNode::mix>("mix", 0.0f, 1.0f).Fmt("%.2f"),
      };
   }

   void DrawSpectralFieldParams(SpectralFieldNode* n)
   {
      gParamWidthLive = std::max(gParamWidthLive, kPreviewSize);
      n->SetNodeIndex(gCurrentNodeIndex);

      if (!gParamRegisterOnly)
      {
         DrawFieldDeviceControls<SpectralFieldNode>(n, "bin", &SpectralFieldNode::PresetNames(),
                                                    [](SpectralFieldNode* n2, int i) { n2->presetIndex = i; n2->LoadPreset(i); });

         if (ActionButton::Draw("Edit Field...", ImVec2(kPreviewSize, 0)))
         {
            gSpectralFieldEditor = n;
            gSpectralFieldEditorOpen = true;
         }

         if (!n->LastError().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::V4(tok::field_params_spectral_shade), "%s", n->LastError().c_str());
            PopTextWrapWidth();
         }

         if (!n->Notice().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::role_modulation), "%s", n->Notice().c_str());
            PopTextWrapWidth();
         }
      }

      Ui::DrawParams(n, kSpectralFieldParamsRows);

      DrawFieldParamSliders(n);
   }


   void DrawFieldSynthParams(FieldSynthNode* n)
   {
      gParamWidthLive = std::max(gParamWidthLive, kPreviewSize);   // sliders as wide as the preview and buttons above them
      n->SetNodeIndex(gCurrentNodeIndex);

      if (!gParamRegisterOnly)
      {
         DrawFieldDeviceControls<FieldSynthNode>(n, "synth", &FieldSynthNode::PresetNames(),
                                                 [](FieldSynthNode* n2, int i) { n2->presetIndex = i; n2->LoadPreset(i); });

         if (ActionButton::Draw("Edit Field...", ImVec2(kPreviewSize, 0)))
         {
            gFieldSynthEditor = n;
            gFieldSynthEditorOpen = true;
         }

         if (!n->LastError().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::V4(tok::field_params_synth_shade), "%s", n->LastError().c_str());
            PopTextWrapWidth();
         }

         if (!n->Notice().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::role_modulation), "%s", n->Notice().c_str());
            PopTextWrapWidth();
         }

         uint64_t faults = n->FaultCount();
         if (faults > 0)
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::text_warn), "%llu NaN/inf recovery event(s)", (unsigned long long)faults);
            PopTextWrapWidth();
         }
      }

      {
         int voices = n->maxVoices;
         if (ModSliderInt("voices", &voices, params::field_params::voices_lo, params::field_params::voices_hi))
         {
            n->maxVoices = voices;
         }
      }

      {
         bool expose = n->exposeRmsOutput;
         bool byUser = false;
         if (ModCheckbox("expose rms output", &expose, &byUser) && expose != n->exposeRmsOutput)
         {
            if (byUser)
               PushUndoCheckpoint();   // a cable flipping it is not an edit
            if (!expose && FieldOutputPinHasLiveCable(gCurrentNodeIndex, 1))
            {
               n->pinRefusal = "refused: rms output is still wired";
            }
            else
            {
               n->exposeRmsOutput = expose;
               n->pinRefusal.clear();
            }
         }
         if (!gParamRegisterOnly && !n->pinRefusal.empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::text_warn), "%s", n->pinRefusal.c_str());
            PopTextWrapWidth();
         }
      }

      DrawFieldParamSliders(n);
   }


   void DrawFieldNotesParams(FieldNotesNode* n)
   {
      gParamWidthLive = std::max(gParamWidthLive, kPreviewSize);
      n->SetNodeIndex(gCurrentNodeIndex);

      if (!gParamRegisterOnly)
      {
         DrawFieldDeviceControls<FieldNotesNode>(n, "notes", &FieldNotesNode::PresetNames(),
                                                 [](FieldNotesNode* n2, int i) { n2->presetIndex = i; n2->LoadPreset(i); });

         if (ActionButton::Draw("Edit Field...", ImVec2(kPreviewSize, 0)))
         {
            gFieldNotesEditor = n;
            gFieldNotesEditorOpen = true;
         }
         if (ActionButton::Draw(T("Boxes"), ImVec2(kPreviewSize, 0)) && gCurrentNodeIndex >= 0 && gCurrentNodeIndex < (int)gNodes.size())
            FieldPatcherOpenNode(gNodes[gCurrentNodeIndex].uid);

         if (!n->LastError().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::V4(tok::field_params_notes_shade), "%s", n->LastError().c_str());
            PopTextWrapWidth();
         }

         if (!n->Notice().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::role_modulation), "%s", n->Notice().c_str());
            PopTextWrapWidth();
         }

         if (n->DroppedTotal() > 0)
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::text_warn), "%llu note(s) dropped", (unsigned long long)n->DroppedTotal());
            PopTextWrapWidth();
         }
      }

      {
         int root = n->root;
         if (ModSliderInt("root", &root, params::field_params::root_lo, params::field_params::root_hi))
            n->root = root;
         int scale = n->scale;
         if (ModSliderInt("scale", &scale, 0, MusicTime::kNumScaleTypes - 1))
            n->scale = scale;
      }

      {
         bool publish = n->publishScalarOutput;
         bool byUser = false;
         if (ModCheckbox("publish scalar output", &publish, &byUser) && publish != n->publishScalarOutput)
         {
            if (byUser)
               PushUndoCheckpoint();   // a cable flipping it is not an edit
            if (!publish && FieldOutputPinHasLiveCable(gCurrentNodeIndex, 1))
               Tip::Show("%s", T("refused: publish output is still wired"));
            else
               n->publishScalarOutput = publish;
         }
      }

      DrawFieldParamSliders(n);
   }


   void DrawFieldGraphParams(FieldGraphNode* n)
   {
      gParamWidthLive = std::max(gParamWidthLive, kPreviewSize);   // sliders as wide as the preview and buttons above them
      n->SetNodeIndex(gCurrentNodeIndex);

      if (!gParamRegisterOnly)
      {
         DrawFieldDeviceControls<FieldGraphNode>(n, "graph", &FieldGraphNode::PresetNames(),
                                                 [](FieldGraphNode* n2, int i) { n2->presetIndex = i; n2->LoadPreset(i); });

         if (ActionButton::Draw("Edit Field...", ImVec2(kPreviewSize, 0)))
         {
            gFieldGraphEditor = n;
            gFieldGraphEditorOpen = true;
         }

         // Queues the actual mutation rather than calling it here: this runs
         // nested inside ed::Begin()/ed::End(), and Regenerate() spawns/
         // removes/reconnects real nodes - see gFieldGraphPendingRegenerate's
         // drain after ed::End() (trap T14).
         if (ActionButton::Draw("Regenerate", ImVec2(kPreviewSize, 0)))
            gFieldGraphPendingRegenerate = n;

         // Build step 16: only meaningful once there is something
         // encapsulated to unpack (doc §4.1's precondition). Same
         // queue-rather-than-mutate-here shape as "Regenerate" just above -
         // this also runs nested in ed::Begin()/ed::End(), and unpacking
         // reveals real gNodes entries and eventually spawns a GroupNode
         // (trap T14).
         const bool canUnpack = n->encapsulated && !n->MountedIndices().empty();
         if (!canUnpack)
            Ui::BeginDisabled();
         if (ActionButton::Draw("Unpack to Canvas", ImVec2(kPreviewSize, 0)) && canUnpack)
            gFieldGraphPendingUnpack = n;
         if (!canUnpack)
            Ui::EndDisabled();

         if (!n->LastError().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::V4(tok::field_params_graph_shade), "%s", n->LastError().c_str());
            PopTextWrapWidth();
         }

         if (!n->Notice().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::role_modulation), "%s", n->Notice().c_str());
            PopTextWrapWidth();
         }
      }

      {
         bool addTrigger = n->addTriggerInput;
         bool byUser = false;
         if (ModCheckbox("trigger input", &addTrigger, &byUser) && addTrigger != n->addTriggerInput)
         {
            if (byUser)
               PushUndoCheckpoint();   // a cable flipping it is not an edit
            if (!addTrigger && n->TriggerInputWired())
            {
               n->pinRefusal = "refused: trigger input is still wired";
            }
            else
            {
               n->addTriggerInput = addTrigger;
               n->pinRefusal.clear();
            }
         }
         if (!gParamRegisterOnly && !n->pinRefusal.empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::text_warn), "%s", n->pinRefusal.c_str());
            PopTextWrapWidth();
         }
      }

      DrawFieldParamSliders(n);
   }


   namespace
   {
      using FieldPixelParamsRow = params::Row<FieldPixelNode>;
      const FieldPixelParamsRow kFieldPixelParamsRows[] = {
         FieldPixelParamsRow::Slider<&FieldPixelNode::width>("width", params::FieldPixel::width_lo, params::FieldPixel::width_hi).Fmt("%.0f"),
         FieldPixelParamsRow::Slider<&FieldPixelNode::height>("height", params::FieldPixel::height_lo, params::FieldPixel::height_hi).Fmt("%.0f"),
         FieldPixelParamsRow::Toggle<&FieldPixelNode::animate>("animate"),
      };
   }

   void DrawFieldPixelParams(FieldPixelNode* n)
   {
      gParamWidthLive = std::max(gParamWidthLive, kPreviewSize);   // sliders as wide as the preview and buttons above them
      n->SetNodeIndex(gCurrentNodeIndex);

      if (!gParamRegisterOnly)
      {
         DrawFieldDeviceControls<FieldPixelNode>(n, "pixel", &FieldPixelNode::PresetNames(),
                                                 [](FieldPixelNode* n2, int i) { n2->presetIndex = i; n2->LoadPreset(i); });

         if (ActionButton::Draw("Edit Field...", ImVec2(kPreviewSize, 0)))
         {
            gFieldPixelEditor = n;
            gFieldPixelEditorOpen = true;
         }

         if (!n->LastError().empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::V4(tok::field_params_pixel_shade), "%s", n->LastError().c_str());
            PopTextWrapWidth();
         }

         if (n->BranchCount() > 0)
         {
            PushTextWrapWidth(kPreviewSize);
            char bBuf[64];
            snprintf(bBuf, sizeof(bBuf), "%d branch%s -> %d paths evaluated per pixel",
                     n->BranchCount(), n->BranchCount() == 1 ? "" : "es", 1 << n->BranchCount());
            ImGui::TextDisabled("%s", bBuf);
            PopTextWrapWidth();
         }

         if (n->StateCellCount() > 0)
         {
            PushTextWrapWidth(kPreviewSize);
            char sBuf[64];
            snprintf(sBuf, sizeof(sBuf), "%d state cell%s (RGBA16F ping-pong)",
                     n->StateCellCount(), n->StateCellCount() == 1 ? "" : "s");
            ImGui::TextDisabled("%s", sBuf);
            PopTextWrapWidth();
         }
      }

      DropdownButton("domain", FieldPixelNode::DomainNames(), n->domain, [n](int i)
      {
         if (i == n->domain) return;
         n->domain = i;
         n->Apply();
      });
      Ui::DrawParams(n, kFieldPixelParamsRows);

      {
         bool expose = n->exposeAuxTexture;
         bool byUser = false;
         if (ModCheckbox("expose state texture output", &expose, &byUser) && expose != n->exposeAuxTexture)
         {
            if (byUser)
               PushUndoCheckpoint();   // a cable flipping it is not an edit
            if (!expose && FieldOutputPinHasLiveCable(gCurrentNodeIndex, 1))
            {
               n->pinRefusal = "refused: state output is still wired";
            }
            else
            {
               n->exposeAuxTexture = expose;
               n->pinRefusal.clear();
            }
         }
         if (!gParamRegisterOnly && !n->pinRefusal.empty())
         {
            PushTextWrapWidth(kPreviewSize);
            ImGui::TextColored(tok::RoleV4(tok::col::text_warn), "%s", n->pinRefusal.c_str());
            PopTextWrapWidth();
         }
      }

      DrawFieldParamSliders(n);
   }
}
