// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/ui/design/UiScope.h"
#include "app/ui/design/components/FormParts.h"
#include "app/panels/View2DInternal.h"

namespace app::v2d
{
// ---- the pixel tools' context bar ---------------------------------------

void BarSlider(const char* id, float* v, float lo, float hi, const char* fmt, float w)
{
   // As wide as its longest text ("Hardness 100%") plus the well's padding, so bars carry no empty wells.
   char a[64], b[64];
   std::snprintf(a, sizeof a, fmt, lo);
   std::snprintf(b, sizeof b, fmt, hi);
   const float fit = std::max(ImGui::CalcTextSize(a).x, ImGui::CalcTextSize(b).x) + tok::view2d_fit_ratio * tok::space_2 + tok::space_1;
   // One width for every bar slider (wider only when its text needs it), so bars line up tool to tool.
   ImGui::SetNextItemWidth(w > 0.0f ? std::max(w, fit) : fit);
   FieldWell::Slider(id, v, lo, hi, fmt);
   FormParts::Inline(0.0f, tok::space_1);
}

void SelOpChips(const char* idBase)
{
   static const char* kGlyphs[4] = { IconsInfinite::SelNew, IconsInfinite::SelAdd, IconsInfinite::SelSubtract, IconsInfinite::SelIntersect };
   static const char* kTips[4] = { "New selection", "Add to selection (Shift)", "Subtract from selection (Alt)", "Intersect with selection (Shift+Alt)" };
   for (int i = 0; i < 4; i++)
   {
      if (i > 0)
         FormParts::Inline(0.0f, tok::space_1);
      const std::string id = std::string("##") + idBase + std::to_string(i);
      if (IconChip(id.c_str(), kGlyphs[i], sSelOp == i, T(kTips[i])))
         sSelOp = i;
   }
}

// Expand, contract, smooth or border the live selection by sSelModPx.

void SelModChips(Scene2DNode* doc)
{
   // Always on the bar, greyed without a selection, so the bar never changes shape under the pointer.
   BarDivider();
   Ui::BeginDisabled(!doc->HasSelection());
   BarSlider("##v2dselmod", &sSelModPx, params::view2d::sel_mod_px_lo, params::view2d::sel_mod_px_hi, "%.0f px", kWellL);
   static const char* kOps[5] = { "Expand##v2dsm0", "Contract##v2dsm1", "Smooth##v2dsm2", "Border##v2dsm3", "Feather##v2dsm5" };
   static const char* kUndo[5] = { "Expand selection", "Contract selection", "Smooth selection", "Border selection", "Feather selection" };
   static const int kOp[5] = { 0, 1, 2, 3, 5 };
   for (int i = 0; i < 5; i++)
   {
      if (i > 0)
         FormParts::Inline(0.0f, tok::space_1);
      if (TextChip(L(kOps[i]), false, nullptr))
      {
         PushUndoCheckpoint(kUndo[i]);
         doc->ModifySelection(kOp[i], (int)std::lround(sSelModPx));
         Touch();
      }
   }
   // Select > Grow / Similar: the selected colours, within the Magic Wand's tolerance, next to it or anywhere.
   static const char* kGrow[2] = { "Grow##v2dgrow", "Similar##v2dsimilar" };
   static const char* kGrowTips[2] = { "Grow: add the touching pixels that match a selected colour (Magic Wand tolerance)",
                                        "Similar: add every pixel that matches a selected colour (Magic Wand tolerance)" };
   for (int i = 0; i < 2; i++)
   {
      FormParts::Inline(0.0f, tok::space_1);
      if (TextChip(L(kGrow[i]), false, T(kGrowTips[i])))
      {
         Layer* al = Active(doc);
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint(i == 0 ? "Grow" : "Similar");
         if (doc->GrowSelection(i == 1, sTolerance, sAllLayers, al != nullptr ? al->id : 0))
            Touch();
         else
            RollbackUndoTo(undo0);
      }
   }
   FormParts::Inline(0.0f, tok::space_1);
   const bool refOpen = sLiveDlg == 1;
   if (TextChip(L("Refine##v2drefine"), refOpen, T("Select and Mask: redraw the selection's edge from the picture")))
      LiveOpen(doc, refOpen ? 0 : 1);
   Ui::EndDisabled();
   LiveSelDialogs(doc);
}

void MoreHeader(const char* text, bool first, bool startOpen)
{
   PanelKit::GridScope::EndRow();
   sMoreOpen = PanelKit::FoldHeader(text, first, startOpen);
}

// A percent row in a BarMore form: v is 0..1 (or 0..hi/100), shown as percent.

void MorePct(const char* label, float* v, float lo, float hi)
{
   if (!sMoreOpen)
      return;
   const char* fmt = RowSlot(label, "%.0f%%");
   float pct = *v * 100.0f;
   if (FieldWell::Slider(FormParts::Id(label).c_str(), &pct, lo, hi, fmt))
      *v = pct / 100.0f;
}

void MoreSlider(const char* label, float* v, float lo, float hi, const char* fmt)
{
   if (!sMoreOpen)
      return;
   FieldWell::Slider(FormParts::Id(label).c_str(), v, lo, hi, RowSlot(label, fmt));
}

void MoreCheck(const char* label, bool* v)
{
   if (sMoreOpen)
      FormParts::Check(label, v);
}

// A dropdown on a tool bar: the value well alone, names translated.

bool BarCombo(const char* id, int* v, const char* const* names, int n, float w)
{
   bool changed = false;
   ImGui::SetNextItemWidth(w);
   if (MenuParts::BeginCombo(id, T(names[std::clamp(*v, 0, n - 1)])))
   {
      for (int i = 0; i < n; i++)
         if (MenuParts::Choice(T(names[i]), *v == i) && *v != i)
         {
            *v = i;
            changed = true;
         }
      MenuParts::EndCombo();
   }
   return changed;
}

// A dropdown row in a BarMore form.

bool MoreCombo(const char* label, int* v, const char* const* names, int n)
{
   if (!sMoreOpen)
      return false;
   PanelKit::GridScope::EndRow(); // a list is a full row
   FieldLabel(label);
   return BarCombo(FormParts::Id(label).c_str(), v, names, n, sFieldW);
}

// Layer > Trace to Vector (Illustrator's Image Trace): the layer as drawn becomes filled paths on a new vector

// layer above it, the original kept. Colour clusters the picture; B&W and Line Art keep only the dark ink.

// The Trace button: the picked layer to vector shapes, with the dialog's settings.
void TraceRow(Scene2DNode* doc)
{
   Layer* a = Active(doc);
   if (MenuParts::Item(T("Trace"), nullptr, false, a != nullptr && a->kind != Kind::Group && a->kind != Kind::Adjust))
   {
      const size_t undo0 = gUndoStack.size();
      PushUndoCheckpoint("Trace to vector");
      static int sTraceFrame = 1 << 29;
      if (const int vid = doc->TraceLayer(a->id, ++sTraceFrame, sTrace))
      {
         SelectOnly(vid);
         Touch();
      }
      else
         RollbackUndoTo(undo0);
   }
}

void DrawTraceDialog(Scene2DNode* doc)
{
   if (sTraceAsk)
   {
      sTraceAsk = false;
      ImGui::SetNextWindowPos(ImGui::GetMousePos(), ImGuiCond_Appearing);
      ImGui::OpenPopup("##v2dtracedlg");
   }
   if (!MenuParts::BeginPopup("##v2dtracedlg"))
      return;
   static const char* kModes[3] = { "Colour", "Black & White", "Line Art" };
   BarCombo("##v2dtracemode", &sTrace.mode, kModes, (int)std::size(kModes), tok::view2d_field_w);
   if (sTrace.mode == Scene2DNode::kTraceColour)
   {
      float cols = (float)sTrace.colours;
      BarSlider("##v2dtracecols", &cols, params::view2d::trace_colours_lo, params::view2d::trace_colours_hi, "%.0f colours", tok::view2d_field_w);
      sTrace.colours = (int)std::lround(cols);
   }
   else
      BarSlider("##v2dtracethr", &sTrace.threshold, params::view2d::threshold_lo, params::view2d::threshold_hi, "Threshold %.0f", tok::view2d_field_w);
   float speck = (float)sTrace.speckle;
   BarSlider("##v2dtracespeck", &speck, params::view2d::speck_lo, params::view2d::speck_hi, "Noise %.0f px", tok::view2d_field_w);
   sTrace.speckle = (int)std::lround(speck);
   BarSlider("##v2dtracecorner", &sTrace.corner, params::view2d::corner_lo, params::view2d::corner_hi, "Corners %.0f°", tok::view2d_field_w);
   BarSlider("##v2dtracetol", &sTrace.tol, params::view2d::tol_2_lo, params::view2d::tol_2_hi, "Paths %.1f px", tok::view2d_field_w);
   TraceRow(doc);
   MenuParts::EndPopup();
}

void LivePreview(Scene2DNode* doc)
{
   if (sLiveDlg == 1)
   {
      doc->RefinePreview(sRefine);
      return;
   }
   if (sLiveDlg == 2)
      doc->ColorRangePreview(sRangeSamples, sRange, sRangeInvert, sSelOp);
   if (sLiveDlg == 3 && doc->LiveDepthReady())
      doc->DepthPreview(std::min(sDepthFar, sDepthNear), std::max(sDepthFar, sDepthNear), sDepthSoft, sDepthInvert, sSelOp);
   if (sLiveDlg == 4)
      doc->FocusPreview(sFocusRange, sFocusNoise, sFocusInvert, sSelOp);
}

void LiveClose(Scene2DNode* doc, bool keep)
{
   const int which = sLiveDlg;
   sLiveDlg = 0;
   SettingsWindow::Close(kLiveKeys[1]);
   SettingsWindow::Close(kLiveKeys[2]);
   SettingsWindow::Close(kLiveKeys[3]);
   SettingsWindow::Close(kLiveKeys[4]);
   if (!doc->LiveSelActive())
      return;
   static const char* const kSteps[5] = { "", "Select and Mask", "Color Range", "Depth Select", "Focus Area" };
   if (keep)
      SelStep(kSteps[std::clamp(which, 1, 4)]);
   doc->LiveSelEnd(keep);
   const int maskId = which == 1 ? sRefineMask : 0;
   sRefineMask = 0;
   if (maskId != 0)
   {
      // Refining a layer mask with no selection: the result goes back into that mask, and no selection is left.
      if (keep)
         if (const Layer* l = doc->FindLayer(maskId))
         {
            const bool on = l->pmaskOn;
            doc->RemovePixelMask(maskId);
            doc->MaskFromSelection(maskId);
            if (Layer* m = doc->FindLayer(maskId))
               m->pmaskOn = on;
         }
      doc->Deselect();
      Touch();
      return;
   }
   if (keep && which == 1 && sRefineOut >= 3)
      if (Layer* al = Active(doc))
      {
         // To a new document: made once the dialog is gone (spawning a document node mid-draw is not safe).
         sPending.what = Pending::RefineDoc;
         sPending.arg = al->id;
         sPending.uid = sRefineOut == 4 ? 1 : 0;
         Touch();
         return;
      }
   if (keep && which == 1 && sRefineOut != 0)
      if (Layer* al = Active(doc))
         if (const int id = doc->RefineOutput(sRefineOut, al->id, sRefineDecon ? sRefineDeconAmt : 0.0f); id != 0)
         {
            SelectOnly(id);
            doc->Deselect();   // Photoshop: a mask output leaves no selection
         }
   Touch();
}

void LiveOpen(Scene2DNode* doc, int which)
{
   if (sLiveDlg != 0)
      LiveClose(doc, false);
   if (which == 0)
      return;
   Layer* al = Active(doc);
   if (!doc->LiveSelBegin(sAllLayers, al != nullptr ? al->id : 0))
      return;
   sRefineMask = 0;
   if (which == 1 && !doc->HasSelection() && sEditMask && al != nullptr && al->HasPixelMask() && doc->LiveSelFromMask(al->id))
      sRefineMask = al->id;
   sLiveDlg = which;
   SettingsWindow::Opens()[kLiveKeys[which]] = true;
   if (which == 2)
      sRangeSamples.clear();
   if (which == 3)
      sDepthState = doc->LiveDepthPoll();
   LivePreview(doc);
}

// Color Range's eyedropper: a canvas click while the dialog samples colours. Shift adds, Alt subtracts.

bool RangeClick(Scene2DNode* doc, ImVec2 at, bool add, bool sub)
{
   if (sLiveDlg == 1 && sRefineBrush)   // Refine Edge Brush: a stroke where the edge is redrawn (Alt takes it back)
   {
      doc->LiveRefineDab(at.x, at.y, sRefineBrushSize * 0.5f, sub);
      sRefineLast = at;
      sOp = Op();
      sOp.kind = 32;
      sOp.docStart = at;
      return true;
   }
   if (sLiveDlg == 3)   // Depth: a click picks the depth there; Shift / Alt stretch the range to take it in
   {
      const float d = doc->LiveDepthAt(at.x, at.y);
      if (d < 0.0f)
         return true;
      if (add || sub)
      {
         sDepthNear = std::max(sDepthNear, d);
         sDepthFar = std::min(sDepthFar, d);
      }
      else
      {
         sDepthNear = std::min(1.0f, d + 0.08f);
         sDepthFar = std::max(0.0f, d - 0.08f);
      }
      LivePreview(doc);
      return true;
   }
   if (sLiveDlg != 2 || sRange.range != SelectMaths::Range::Sampled)
      return false;
   SelectMaths::Sample k;
   if (!doc->LivePixel(at.x, at.y, k.rgb))
      return true;
   k.x = at.x;
   k.y = at.y;
   k.subtract = sub;
   if (!add && !sub)
      sRangeSamples.clear();
   sRangeSamples.push_back(k);
   LivePreview(doc);
   return true;
}

void OkCancel(Scene2DNode* doc)
{
   PanelKit::GridScope::EndRow();
   if (TextChip(L("OK##v2dliveok"), false, nullptr))
      LiveClose(doc, true);
   FormParts::Inline(0.0f, tok::space_1);
   if (TextChip(L("Cancel##v2dlivecancel"), false, nullptr))
      LiveClose(doc, false);
}

void RefineRows(Scene2DNode* doc)
{
   const SelectMaths::RefineParams was = sRefine;
   MoreHeader(T("Edge Detection"), true);
   MoreSlider(T("Radius"), &sRefine.radius, params::view2d::refine_radius_lo, params::view2d::refine_radius_hi, "%.0f px");
   MoreCheck(T("Smart Radius"), &sRefine.smart);
   MoreCheck(T("Refine Edge Brush"), &sRefineBrush);
   if (sRefineBrush)
      MoreSlider(T("Brush Size"), &sRefineBrushSize, params::view2d::refine_brush_lo, params::view2d::refine_brush_hi, "%.0f px");
   PanelKit::GridScope::EndRow();
   if (TextChip(L("Select Subject##v2drefsubj"), false, T("Adds the main subject to the selection being refined")) && !doc->AiSelectWaiting())
   {
      Layer* al = Active(doc);
      doc->SelectSubject(Scene2DNode::kSelAdd, sAllLayers, al != nullptr ? al->id : 0);
   }
   MoreHeader(T("Global Refinements"));
   MoreSlider(T("Smooth"), &sRefine.smooth, params::view2d::smooth_lo, params::view2d::smooth_hi, "%.0f");
   MoreSlider(T("Feather"), &sRefine.feather, params::view2d::feather_lo, params::view2d::feather_hi, "%.1f px");
   MoreSlider(T("Contrast"), &sRefine.contrast, params::view2d::contrast_lo, params::view2d::contrast_hi, "%.0f%%");
   MoreSlider(T("Shift Edge"), &sRefine.shift, params::view2d::shift_lo, params::view2d::shift_hi, "%.0f%%");
   MoreHeader(T("Output"));
   static const char* kOut[5] = { "Selection", "Layer Mask", "New Layer with Mask", "New Document",
                                  "New Document with Layer Mask" };
   MoreCombo(T("Output To"), &sRefineOut, kOut, 5);
   MoreCheck(T("Decontaminate"), &sRefineDecon);
   if (sRefineDecon)
   {
      if (sRefineOut < 2)
         sRefineOut = 2;   // Photoshop: decontaminated colours go to a new layer (or document)
      MorePct(T("Amount"), &sRefineDeconAmt, params::view2d::refine_decon_amt_lo, params::view2d::refine_decon_amt_hi);
   }
   if (was.radius != sRefine.radius || was.smart != sRefine.smart || was.smooth != sRefine.smooth ||
       was.feather != sRefine.feather || was.contrast != sRefine.contrast || was.shift != sRefine.shift)
      LivePreview(doc);
   OkCancel(doc);
}

void RangeRows(Scene2DNode* doc)
{
   const SelectMaths::RangeParams was = sRange;
   const bool inv = sRangeInvert;
   static const char* kRanges[11] = { "Sampled Colors", "Reds", "Yellows", "Greens", "Cyans", "Blues", "Magentas",
                                      "Highlights", "Midtones", "Shadows", "Skin Tones" };
   int r = (int)sRange.range;
   if (MoreCombo(T("Select"), &r, kRanges, 11))
      sRange.range = (SelectMaths::Range)r;
   if (sRange.range == SelectMaths::Range::Sampled)
   {
      MoreSlider(T("Fuzziness"), &sRange.fuzziness, params::view2d::fuzziness_lo, params::view2d::fuzziness_hi, "%.0f");
      MoreCheck(T("Localized"), &sRange.localized);
      if (sRange.localized)
         MoreSlider(T("Range"), &sRange.localRange, params::view2d::local_range_lo, params::view2d::local_range_hi, "%.0f%%");
      if (sMoreOpen)
      {
         PanelKit::GridScope::EndRow();
         ImGui::TextDisabled("%s", T("Click the picture. Shift adds, Alt subtracts"));
      }
   }
   else if (sRange.range == SelectMaths::Range::Highlights || sRange.range == SelectMaths::Range::Midtones ||
            sRange.range == SelectMaths::Range::Shadows)
      MoreSlider(T("Fuzziness"), &sRange.tonalFuzz, params::view2d::tonal_fuzz_lo, params::view2d::tonal_fuzz_hi, "%.0f%%");
   MoreCheck(T("Invert"), &sRangeInvert);
   if (was.range != sRange.range || was.fuzziness != sRange.fuzziness || was.localized != sRange.localized ||
       was.localRange != sRange.localRange || was.tonalFuzz != sRange.tonalFuzz || inv != sRangeInvert)
      LivePreview(doc);
   // Replace Color: the same clicks change the paint layer's colours instead of selecting them.
   Layer* al = Active(doc);
   if (sRange.range == SelectMaths::Range::Sampled && !sRangeInvert && al != nullptr && al->kind == Scene2DNode::Kind::Paint)
   {
      MoreHeader(T("Replace"));
      MoreSlider(T("Hue"), &sReplaceHue, params::view2d::replace_hue_lo, params::view2d::replace_hue_hi, "%.0f°");
      MoreSlider(T("Saturation"), &sReplaceSat, params::view2d::shift_lo, params::view2d::shift_hi, "%.0f");
      MoreSlider(T("Lightness"), &sReplaceLight, params::view2d::shift_lo, params::view2d::shift_hi, "%.0f");
      PanelKit::GridScope::EndRow();
      if (TextChip(L("Replace##v2dreplcol"), false, T("Replace Color: shift the sampled colours on this layer")) && !sRangeSamples.empty())
      {
         const std::vector<SelectMaths::Sample> samples = sRangeSamples;
         const int id = al->id;
         LiveClose(doc, false);
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint("Replace Color");
         if (!doc->ReplaceColor(id, samples, sRange, sReplaceHue, sReplaceSat, sReplaceLight, nullptr, sFg))   // subtract-only: from the foreground
            RollbackUndoTo(undo0);
         Touch();
         return;
      }
   }
   OkCancel(doc);
}

void DepthRows(Scene2DNode* doc)
{
   if (sDepthState == 0)
   {
      sDepthState = doc->LiveDepthPoll();
      if (sDepthState == 1)
         LivePreview(doc);
   }
   PanelKit::GridScope::EndRow();
   if (sDepthState < 0)
   {
      ImGui::TextDisabled("%s", T("Needs the Select pack's depth model (Settings > Extensions)"));
      OkCancel(doc);
      return;
   }
   if (sDepthState == 0)
      ImGui::TextDisabled("%s", T("Analysing depth..."));
   else
      ImGui::TextDisabled("%s", T("Click the picture to pick a depth. Shift widens"));
   const float n = sDepthNear, f = sDepthFar, so = sDepthSoft;
   const bool inv = sDepthInvert;
   MorePct(T("Near"), &sDepthNear, params::view2d::depth_sel_lo, params::view2d::depth_sel_hi);
   MorePct(T("Far"), &sDepthFar, params::view2d::depth_sel_lo, params::view2d::depth_sel_hi);
   MorePct(T("Softness"), &sDepthSoft, params::view2d::depth_sel_lo, params::view2d::depth_sel_hi);
   MoreCheck(T("Invert"), &sDepthInvert);
   if (n != sDepthNear || f != sDepthFar || so != sDepthSoft || inv != sDepthInvert)
      LivePreview(doc);
   OkCancel(doc);
}

// Focus Area: the in-focus part of the picture by how much fine detail each region holds.

void FocusRows(Scene2DNode* doc)
{
   PanelKit::GridScope::EndRow();
   ImGui::TextDisabled("%s", T("Selects the sharp parts. More range takes in softer ones"));
   const float r = sFocusRange, n = sFocusNoise;
   const bool inv = sFocusInvert;
   MorePct(T("In-focus range"), &sFocusRange, params::view2d::depth_sel_lo, params::view2d::depth_sel_hi);
   MorePct(T("Noise level"), &sFocusNoise, params::view2d::depth_sel_lo, params::view2d::depth_sel_hi);
   MoreCheck(T("Invert"), &sFocusInvert);
   if (r != sFocusRange || n != sFocusNoise || inv != sFocusInvert)
      LivePreview(doc);
   OkCancel(doc);
}

void LiveSelDialogs(Scene2DNode* doc)
{
   sLiveFrame = ImGui::GetFrameCount();
   FormParts::Inline(0.0f, tok::space_1);
   const bool rngOpen = sLiveDlg == 2;
   if (TextChip(L("Range##v2drange"), rngOpen, T("Color Range: select by colour or tone")))
      LiveOpen(doc, rngOpen ? 0 : 2);
   FormParts::Inline(0.0f, tok::space_1);
   const bool depOpen = sLiveDlg == 3;
   if (TextChip(L("Depth##v2ddepth"), depOpen, T("Depth Select: select near or far from the camera")))
      LiveOpen(doc, depOpen ? 0 : 3);
   FormParts::Inline(0.0f, tok::space_1);
   const bool focOpen = sLiveDlg == 4;
   if (TextChip(L("Focus##v2dfocus"), focOpen, T("Focus Area: select the parts in focus")))
      LiveOpen(doc, focOpen ? 0 : 4);
   FormParts::Inline(0.0f, tok::space_1);
   if (TextChip(L("Text##v2dtext"), false, T("Select Text: select text regions (uses PP-OCR when installed, edge fallback offline)")))
   {
      Layer* al = Active(doc);
      PushUndoCheckpoint("Select Text");
      doc->SelectText(Scene2DNode::kSelNew, sAllLayers, al != nullptr ? al->id : 0);
      Touch();
   }
   FormParts::Inline(0.0f, tok::space_1);
   if (TextChip(L("All Objects##v2dallobj"), false, T("Select All Objects: detect objects with D-FINE-S and select them")))
   {
      Layer* al = Active(doc);
      PushUndoCheckpoint("Select All Objects");
      doc->SelectAllObjectsAi(Scene2DNode::kSelNew, sAllLayers, al != nullptr ? al->id : 0);
      Touch();
   }
   const ImVec2 at = ImGui::GetItemRectMax();
   static const char* const kTitles[5] = { "", "Select and Mask", "Color Range", "Depth Select", "Focus Area" };
   for (int which = 1; which <= 4; which++)
      SettingsWindow::Draw(kLiveKeys[which], T(kTitles[which]), ImVec2(at.x, at.y + tok::space_1), [&]()
      {
         MoreRows rows;
         sMoreOpen = true;
         if (which == 1)
            RefineRows(doc);
         else if (which == 2)
            RangeRows(doc);
         else if (which == 3)
            DepthRows(doc);
         else
            FocusRows(doc);
         sMoreOpen = true;
      });
   // Closed by the window's own button, Esc, or the dialog's buttons: Cancel unless OK already ran.
   if (sLiveDlg != 0 && !SettingsWindow::IsOpen(kLiveKeys[sLiveDlg]))
      LiveClose(doc, false);
}

// The material stroke's rows: light and height, canvas texture, dual tip, colour along, wet mix.

void MaterialRows(BrushEngine::Brush& b)
{
   MoreHeader(T("Material"), false, false);
   static std::vector<const char*> mats;
   if (mats.empty())
   {
      mats.push_back("Flat");
      for (const std::string& n : BrushEngine::MaterialNames())
         mats.push_back(n.c_str());
   }
   int m = b.material + 1;
   if (MoreCombo(T("Look"), &m, mats.data(), (int)mats.size()))
      b.material = m - 1;
   if (b.material >= 0)
   {
      static const char* kProfiles[4] = { "Flat", "Round", "Ridge", "Ribbon" };
      MoreCombo(T("Profile"), &b.profile, kProfiles, 4);
      MorePct(T("Depth"), &b.depth, params::view2d::depth_lo, params::view2d::depth_hi);
      MoreSlider(T("Light"), &b.lightAz, params::view2d::light_az_lo, params::view2d::light_az_hi, "%.0f°");
      MoreSlider(T("Light height"), &b.lightEl, params::view2d::light_el_lo, params::view2d::light_el_hi, "%.0f°");
   }
   MoreHeader(T("Texture"), false, false);
   static const char* kGrains[4] = { "Off", "Paper", "Weave", "Noise" };
   MoreCombo(T("Grain"), &b.grain, kGrains, 4);
   if (b.grain > 0)
   {
      static const char* kGrainModes[3] = { "Multiply", "Subtract", "Height" };
      MoreCombo(T("Grain mode"), &b.grainMode, kGrainModes, 3);
      MorePct(T("Grain scale"), &b.grainScale, params::view2d::grain_scale_lo, params::view2d::grain_scale_hi);
      MorePct(T("Grain depth"), &b.grainDepth, params::view2d::grain_depth_lo, params::view2d::grain_depth_hi);
   }
   MoreCheck(T("Protect Texture"), &b.protectTexture);
   MoreHeader(T("Dual tip"), false, false);
   static std::vector<const char*> tips;
   if (tips.empty())
   {
      tips.push_back("Off");
      for (const std::string& n : BrushEngine::TipNames())
         tips.push_back(n.c_str());
   }
   int d = b.dualTip + 1;
   if (MoreCombo(T("Second tip"), &d, tips.data(), (int)tips.size()))
      b.dualTip = d - 1;
   if (b.dualTip >= 0)
   {
      MorePct(T("Second size"), &b.dualScale, params::view2d::dual_scale_lo, params::view2d::dual_scale_hi);
      MorePct(T("Second scatter"), &b.dualScatter, params::view2d::dual_scatter_lo, params::view2d::dual_scatter_hi);
   }
   MoreHeader(T("Colour"), false, false);
   static const char* kAlong[3] = { "Flat", "Along", "Across" };
   MoreCombo(T("Gradient"), &b.colorAlong, kAlong, 3);
   if (sMoreOpen && b.colorAlong > 0)
   {
      PanelKit::GridScope::EndRow();
      FieldLabel(T("Second colour"));
      FormParts::ColorDot("##v2dcolb", b.colorB, tok::colour_dot, ImGui::GetFrameHeight());
      if (b.colorAlong == 1)
         MoreSlider(T("Repeat"), &b.colorPeriod, params::view2d::color_period_lo, params::view2d::color_period_hi, "%.0f px");
   }
   MorePct(T("Wet mix"), &b.wet, params::view2d::wet_lo, params::view2d::wet_hi);
   if (b.wet > 0.0f)
   {
      MorePct(T("Refill"), &b.refill, params::view2d::refill_lo, params::view2d::refill_hi);
      MorePct(T("Wet jitter"), &b.wetJitter, params::view2d::wet_lo, params::view2d::wet_hi);
      MorePct(T("Refill jitter"), &b.refillJitter, params::view2d::refill_lo, params::view2d::refill_hi);
   }
}

// A canvas node feeds the brush: its picture as the tip, the canvas grain, or the colour (Rebelle's custom

// tips, Krita's pattern texture, Procreate's colour from a source). Kept by the document, so it saves.

void BrushSourceRows(Scene2DNode* doc)
{
   Scene2DNode::Document& d = doc->Doc();
   MoreHeader(T("From a node"), false, false);
   static const char* const kLabels[3] = { "Tip from", "Grain from", "Colour from" };
   for (int k = 0; k < 3; k++)
   {
      std::vector<std::string> names = { "Built in" };
      std::vector<uint64_t> uids = { 0 };
      int cur = 0;
      for (GraphNode& gn : gNodes)
      {
         if (gn.node.get() == doc || !View2DCanAdd(gn) || WouldCreateDocCycle(doc, gn.node.get()))
            continue;
         if (gn.uid == d.brushSrc[k])
            cur = (int)uids.size();
         names.push_back(gn.typeName + " " + std::to_string(gn.index));
         uids.push_back(gn.uid);
      }
      if (d.brushSrc[k] != 0 && cur == 0)
      {
         cur = (int)uids.size();
         names.push_back("Node gone");
         uids.push_back(d.brushSrc[k]);
      }
      std::vector<const char*> ptrs;
      for (const std::string& n : names)
         ptrs.push_back(n.c_str());
      int pick = cur;
      if (MoreCombo(T(kLabels[k]), &pick, ptrs.data(), (int)ptrs.size()) && pick != cur)
      {
         PushUndoCheckpoint("Brush source");
         d.brushSrc[k] = uids[pick];
         Touch();
      }
   }
   if (d.brushSrc[0] != 0 || d.brushSrc[1] != 0 || d.brushSrc[2] != 0)
   {
      bool live = d.brushLive;
      MoreCheck(T("Live"), &live);
      if (live != d.brushLive)
      {
         PushUndoCheckpoint("Brush source live");
         d.brushLive = live;
         Touch();
      }
   }
}

// The pattern picker the Pattern Stamp and the bucket's Pattern fill share, with Define Pattern at its foot.

void PatternCombo(Scene2DNode* doc)
{
   std::vector<PatternTile>& pats = Patterns();
   sPatternPick = std::clamp(sPatternPick, 0, (int)pats.size() - 1);
   ImGui::SetNextItemWidth(kWellL);
   if (MenuParts::BeginCombo("##v2dpattern", T(pats[(size_t)sPatternPick].name.c_str())))
   {
      for (int i = 0; i < (int)pats.size(); i++)
      {
         ImGui::PushID(i);
         if (MenuParts::Choice(T(pats[(size_t)i].name.c_str()), i == sPatternPick))
            sPatternPick = i;
         ImGui::PopID();
      }
      MenuParts::Separator();
      if (MenuParts::Item(T("Define Pattern")))
         DefinePattern(doc);
      MenuParts::EndCombo();
   }
}

void MatchChips()
{
   // Shown as Affinity shows it, a share of the colour range (kept 0..255 inside, as patches and the wand read it).
   float tol = (float)sTolerance * (100.0f / 255.0f);
   BarSlider("##v2dtol", &tol, params::view2d::tol_lo, params::view2d::tol_hi, "Tolerance %.0f%%", kWellL);
   sTolerance = std::clamp((int)std::lround(tol * 2.55f), 0, 255);  // ui-audit-ok: unit (percent to 0-255)
   if (TextChip(L("Contiguous##v2dcont"), sContiguous, T("Only touching pixels")))
      sContiguous = !sContiguous;
   FormParts::Inline(0.0f, tok::space_1);
   if (TextChip(L("All layers##v2dall"), sAllLayers, T("Sample the whole picture")))
      sAllLayers = !sAllLayers;
}

// Painting symmetry (Procreate's drawing guide, Krita's mirror): every stroke repeats across the axes or round

// the centre. The document keeps it, so it saves with the patch; the canvas shows the guides while it is on.

void SymmetryChip(Scene2DNode* doc)
{
   Scene2DNode::Document& d = doc->Doc();
   static const char* const kNames[5] = { "Off", "Left-right", "Top-bottom", "Both", "Radial" };
   if (TextChip(L("Symmetry##v2dsym"), d.symmetry > 0, T("Repeat strokes across the picture")))
      ImGui::OpenPopup("##v2dsympop");
   MorePopupScope scope;
   if (MenuParts::BeginPopup("##v2dsympop"))
   {
      for (int i = 0; i < 5; i++)
         if (MenuParts::Choice(T(kNames[i]), d.symmetry == i) && d.symmetry != i)
         {
            PushUndoCheckpoint("Symmetry");
            d.symmetry = i;
            Touch();
         }
      if (d.symmetry == 4)
      {
         MoreRows rows;
         MenuParts::Separator();
         float n = (float)d.symN;
         FieldLabel(T("Spokes"));
         ImGui::SetNextItemWidth(sFieldW);
         if (FieldWell::Slider("##v2dsymn", &n, params::Scene2D::n_lo, params::Scene2D::n_hi, "%.0f"))
         {
            d.symN = std::clamp((int)std::lround(n), 2, 32);
            Touch();
         }
         UndoOnActivate("Symmetry spokes");
      }
      MenuParts::EndPopup();
   }
}

// The preset list's foot: what a saved preset keeps, and save, update, rename, delete for the brush or eraser in hand.
void BrushPresetRows()
{
   BrushEngine::Brush& b = ToolBrush();
   const bool erasing = sTool == kEraser;
   int& preset = erasing ? sEraserPreset : sBrushPreset;
   int& user = erasing ? sUserPickErase : sUserPick;
   const auto& presets = BrushEngine::Presets();
   LoadUserPresets();
   if (user >= (int)sUserPresets.size())
      user = -1;
   if (MenuParts::Item(T("Capture Size"), nullptr, sSaveCapSize))
      sSaveCapSize = !sSaveCapSize;
   if (MenuParts::Item(T("Include Tool Settings"), nullptr, sSaveCapTool))
      sSaveCapTool = !sSaveCapTool;
   if (MenuParts::Item(T("Include Colour"), nullptr, sSaveCapColour))
      sSaveCapColour = !sSaveCapColour;
   if (MenuParts::Item(T("Save Brush Preset")))
   {
      user = SaveUserPreset(b, erasing);
      preset = -1;
   }
   if (MenuParts::Item(T("Update Preset"), nullptr, false, user >= 0))
   {
      sUserPresets[(size_t)user].brush = b;
      SaveUserPresets();
   }
   if (MenuParts::Item(T("Rename Preset"), nullptr, false, user >= 0 || preset >= 0))
   {
      sPresetRename.open = true;
      sPresetRename.user = user;
      sPresetRename.brush = b;
      sPresetRename.erase = erasing;
      sPresetRename.name = user >= 0 ? sUserPresets[(size_t)user].name : std::string(presets[(size_t)preset].name);
   }
   if (MenuParts::Item(T("Delete Preset"), nullptr, false, user >= 0))
   {
      const int gone = user;
      sUserPresets.erase(sUserPresets.begin() + gone);
      for (int* other : { &sUserPick, &sUserPickErase })
         *other = *other == gone ? -1 : *other > gone ? *other - 1 : *other;
      SaveUserPresets();
   }
}

void DrawPixelBar(Scene2DNode* doc)
{
   auto gap = []() { BarDivider(); };
   auto next = []() { FormParts::Inline(0.0f, tok::space_1); };
   Layer* a = Active(doc);
   if (RetouchTool(sTool))
   {
      BrushEngine::Brush& b = ToolBrush();
      BarSlider("##v2drsize", &b.size, params::view2d::size_lo, params::view2d::size_hi, "Size %.0f px", kWellL);
      if (sTool == kInpaint)
      {
         gap();
         if (TextChip(L("All layers##v2drmall"), sAllLayers, T("Sample the whole picture")))
            sAllLayers = !sAllLayers;
         next();
         if (TextChip(L("New layer##v2drmnew"), sRemoveNewLayer, T("Put the fill on a new layer above")))
            sRemoveNewLayer = !sRemoveNewLayer;
         next();
         {
            // AI fill: the Inpaint pack's MI-GAN; without the pack the chip says how to get it.
            const bool can = AiSelect::InpaintAvailable();
            const std::string tip = can ? std::string(T("Fill with the MI-GAN model (Inpaint pack; trained on research-only data)"))
                                        : AiSelect::InpaintMissing();
            if (TextChip(L("AI fill##v2drmai"), sRemoveAi && can, tip.c_str()) && can)
               sRemoveAi = !sRemoveAi;
         }
         next();
         if (TextChip(L("Each stroke##v2drmeach"), sRemoveEach, T("Remove after each stroke; off, strokes wait for Apply")))
            sRemoveEach = !sRemoveEach;
         if (!sRemoveEach && !sRemoveQueue.empty())
         {
            next();
            if (TextChip(L("Apply##v2drmapply"), false, T("Remove what the waiting strokes cover (Enter)")))
               RunRemove(doc);
         }
         return;
      }
      float hard = b.hardness * tok::view2d_hard_ratio, op = b.opacity * 100.0f, flow = b.flow * 100.0f;  // ui-audit-ok: unit (0-1 brush param shown as percent)
      BarSlider("##v2drhard", &hard, params::view2d::hard_lo, params::view2d::hard_hi, "Hardness %.0f%%", kWellL);
      BarSlider("##v2drop", &op, params::view2d::op_lo, params::view2d::op_hi, "Opacity %.0f%%", kWellL);
      BarSlider("##v2drflow", &flow, params::view2d::flow_lo, params::view2d::flow_hi, "Flow %.0f%%", kWellL);
      b.hardness = hard / 100.0f;
      b.opacity = op / tok::view2d_v2drsize_scale;
      b.flow = flow / 100.0f;
      if (sTool == kDodge || sTool == kBurn)
      {
         gap();
         static const char* kRange[3] = { "Shadows", "Midtones", "Highlights" };
         BarCombo("##v2drange", &b.range, kRange, 3, kWellL);
      }
      if (sTool == kDodge || sTool == kBurn || sTool == kSponge)
      {
         gap();
         if (TextChip(L("Protect hue##v2dphue"), b.protectHue, nullptr))
            b.protectHue = !b.protectHue;
      }
      if (sTool == kSponge)
      {
         next();
         static const char* kSpongeModes[3] = { "Saturate", "Desaturate", "Vibrance" };
         BarCombo("##v2dspongemode", &b.spongeMode, kSpongeModes, 3, kWellL);
      }
      if (sTool == kUndoBrush)
      {
         gap();
         if (TextChip(L("Protect alpha##v2dupa"), b.lockAlpha, nullptr))
            b.lockAlpha = !b.lockAlpha;
         next();
         static const char* kUndoBlend[7] = { "Normal", "Multiply", "Screen", "Overlay", "Darken", "Lighten", "Difference" };
         if (!sArt.on)
            BarCombo("##v2dublend", &b.sourceBlend, kUndoBlend, 7, kWellM);
         gap();
         if (TextChip(L("Art##v2duart"), sArt.on, nullptr))
            sArt.on = !sArt.on;
         if (sArt.on)
         {
            next();
            static const char* kArtStyles[ArtHistory::kStyleCount];
            for (int i = 0; i < ArtHistory::kStyleCount; i++)
               kArtStyles[i] = ArtHistory::StyleName((ArtHistory::Style)i);
            BarCombo("##v2dartstyle", &sArt.style, kArtStyles, ArtHistory::kStyleCount, kWellL);
            next();
            BarSlider("##v2dartarea", &sArt.area, 0.0f, Scene2DNode::kArtAreaMax, "Area %.0f px", kWellL);
            next();
            BarSlider("##v2darttol", &sArt.tolerance, 0.0f, 1.0f, "Tolerance %.2f", kWellL);
         }
      }
      if (sTool == kSharpen)
      {
         gap();
         static const char* kSharp[4] = { "Clarity", "Unsharp", "Harsh", "Protect detail" };
         BarCombo("##v2dsharpmode", &b.sharpMode, kSharp, 4, kWellL);
      }
      if (sTool == kColourReplace || sTool == kBgErase)
      {
         gap();
         float tol = b.keyTolerance * 100.0f;
         BarSlider("##v2dkeytol", &tol, params::view2d::tol_lo, params::view2d::tol_hi, "Tolerance %.0f%%", kWellL);
         b.keyTolerance = tol / 100.0f;
         if (sTool == kBgErase)
         {
            next();
            if (TextChip(L("Protect##v2dbgprot"), b.protectFg, T("Keep the foreground colour: the tolerance stops short of it")))
               b.protectFg = !b.protectFg;
            next();
            if (TextChip(L("Contiguous##v2dbgcont"), b.bgContiguous, T("Erase only what joins the stroke through the sampled colour")))
               b.bgContiguous = !b.bgContiguous;
         }
      }
      if (sTool == kPatternStamp)
      {
         gap();
         PatternCombo(doc);
         next();
         if (TextChip(L("Aligned##v2dpalign"), b.patternAligned, T("The pattern keeps its place across strokes")))
            b.patternAligned = !b.patternAligned;
         next();
         float sc = b.patternScale * 100.0f;
         BarSlider("##v2dpscale", &sc, params::view2d::sc_lo, params::view2d::sc_hi, "Scale %.0f%%", kWellM);
         b.patternScale = sc / 100.0f;
         next();
         static const char* kPatBlend[8] = { "Normal", "Multiply", "Screen", "Overlay", "Darken", "Lighten", "Difference", "Behind" };
         BarCombo("##v2dpblend", &b.sourceBlend, kPatBlend, 8, kWellM);
         next();
         if (TextChip(L("Impressionist##v2dpimp"), b.impressionist, T("Each dab takes the pattern's colour, scattered")))
            b.impressionist = !b.impressionist;
      }
      if (sTool == kBlur || sTool == kSharpen || (sTool == kBrush && ToolBrush().mode == BrushEngine::kSmudge))
      {
         gap();
         if (TextChip(L("All layers##v2dretall"), sAllLayers, T("Sample the whole picture")))
            sAllLayers = !sAllLayers;
         if (sTool == kBrush && ToolBrush().mode == BrushEngine::kSmudge)
         {
            next();
            static const char* kSmudgeModes[7] = { "Normal", "Darken", "Lighten", "Hue", "Saturation", "Color", "Luminosity" };
            BarCombo("##v2dsmmode", &b.smudgeMode, kSmudgeModes, 7, kWellM);
         }
      }
      if (sTool == kClone || sTool == kHeal)
      {
         gap();
         if (TextChip(L("Aligned##v2dalign"), sCloneAligned, T("The source moves with each stroke")))
            sCloneAligned = !sCloneAligned;
         next();
         if (TextChip(L("All layers##v2dcloneall"), sCloneAll, T("Copy from the whole picture")))
            sCloneAll = !sCloneAll;
         gap();
         BarSlider("##v2dsrot", &b.sourceRotate, params::view2d::source_rotate_lo, params::view2d::source_rotate_hi, "Rotation %.0f°", kWellM);
         next();
         float sc = b.sourceScale * 100.0f;
         BarSlider("##v2dsscale", &sc, params::view2d::sc_lo, params::view2d::sc_hi, "Scale %.0f%%", kWellM);
         b.sourceScale = sc / 100.0f;
         next();
         if (TextChip(L("Flip X##v2dsflipx"), b.sourceFlipX, nullptr))
            b.sourceFlipX = !b.sourceFlipX;
         next();
         if (TextChip(L("Flip Y##v2dsflipy"), b.sourceFlipY, nullptr))
            b.sourceFlipY = !b.sourceFlipY;
         if (sTool == kClone)
         {
            next();
            static const char* kCloneBlend[7] = { "Normal", "Multiply", "Screen", "Overlay", "Darken", "Lighten", "Difference" };
            BarCombo("##v2dsblend", &b.sourceBlend, kCloneBlend, 7, kWellM);
         }
      }
      gap();
      SymmetryChip(doc);
      if (sTool == kBrush || sTool == kEraser || sTool == kClone || sTool == kHeal || sTool == kPatternStamp)
      {
         next();
         if (TextChip(L("Wrap##v2dwrap"), b.wrap, T("A stroke past one edge comes back on the other, for seamless tiles")))
            b.wrap = !b.wrap;
      }
      FormParts::Inline(0.0f, tok::space_1);
      BarMore("##v2drmore", [&]()
      {
         MoreHeader(T("Tip"), true);
         MorePct(T("Spacing"), &b.spacing, params::view2d::spacing_lo, params::view2d::spacing_hi);
         MorePct(T("Roundness"), &b.roundness, params::view2d::roundness_lo, params::view2d::roundness_hi);
         MoreSlider(T("Angle"), &b.angle, params::view2d::angle_lo, params::view2d::angle_hi, "%.0f°");
         MorePct(T("Smoothing"), &b.smoothing, params::view2d::smoothing_lo, params::view2d::smoothing_hi);
         float stab = (float)b.stabiliser;
         MoreSlider(T("Stabiliser"), &stab, params::view2d::stab_lo, params::view2d::stab_hi, "%.0f");
         b.stabiliser = (int)std::lround(stab);
         MoreCheck(T("Wet edges"), &b.wetEdges);
         MoreHeader(T("Pen & tilt"));
         {
            Pairs g;
            MoreCheck(T("Size"), &b.pressureSize);
            MoreCheck(T("Opacity"), &b.pressureOpacity);
            MoreSlider(T("Response"), &b.pressureCurve, params::view2d::pressure_curve_lo, params::view2d::pressure_curve_hi, "%.2f");
            if (b.pressureSize)
               MoreSlider(T("Size curve"), &b.sizeCurveMid, params::view2d::curve_mid_lo, params::view2d::curve_mid_hi, "%.2f");
            if (b.pressureOpacity)
               MoreSlider(T("Opacity curve"), &b.opacityCurveMid, params::view2d::curve_mid_lo, params::view2d::curve_mid_hi, "%.2f");
            MoreCheck(T("Tilt size"), &b.tiltSize);
            MoreCheck(T("Tilt angle"), &b.tiltAngle);
            MoreCheck(T("Tilt flatness"), &b.tiltRound);
            MoreCheck(T("Projection"), &b.projection);
            MoreCheck(T("Pose"), &b.pose);
            if (b.pose)
            {
               MoreCheck(T("Fix pressure"), &b.posePressureOn);
               if (b.posePressureOn)
                  MoreSlider(T("Pressure"), &b.posePressure, params::view2d::pose_pressure_lo, params::view2d::pose_pressure_hi, "%.2f");
               MoreCheck(T("Fix tilt X"), &b.poseTiltXOn);
               if (b.poseTiltXOn)
                  MoreSlider(T("Tilt X"), &b.poseTiltX, params::view2d::pose_tilt_lo, params::view2d::pose_tilt_hi, "%.2f");
               MoreCheck(T("Fix tilt Y"), &b.poseTiltYOn);
               if (b.poseTiltYOn)
                  MoreSlider(T("Tilt Y"), &b.poseTiltY, params::view2d::pose_tilt_lo, params::view2d::pose_tilt_hi, "%.2f");
               MoreCheck(T("Fix rotation"), &b.poseRotOn);
               if (b.poseRotOn)
                  MoreSlider(T("Rotation"), &b.poseRot, params::view2d::pose_rot_lo, params::view2d::pose_rot_hi, "%.0f");
            }
         }
      });
   }
   else if (sTool == kBrush || sTool == kEraser)
   {
      BrushEngine::Brush& b = ToolBrush();
      int& preset = sTool == kEraser ? sEraserPreset : sBrushPreset;
      const auto& presets = BrushEngine::Presets();
      ImGui::SetNextItemWidth(kWellL);
      LoadUserPresets();
      int& user = sTool == kEraser ? sUserPickErase : sUserPick;
      if (user >= (int)sUserPresets.size())
         user = -1;
      const char* shown = user >= 0 ? sUserPresets[(size_t)user].name.c_str() : preset >= 0 && preset < (int)presets.size() ? presets[preset].name : "";
      ImGui::SetNextWindowSizeConstraints(ImVec2(tok::view2d_window_w_sm, 0.0f), ImVec2(FLT_MAX, MenuParts::ListMaxH()));
      if (MenuParts::BeginCombo("##v2dpreset", T(shown)))
      {
         const char* group = nullptr;
         for (int i = 0; i < (int)presets.size(); i++)
         {
            const bool erase = presets[i].brush.mode == BrushEngine::kErase;
            if (erase != (sTool == kEraser))
               continue;
            if (!erase && presets[i].group != nullptr && (group == nullptr || std::strcmp(group, presets[i].group) != 0))
            {
               if (group != nullptr)
                  MenuParts::Separator();
               group = presets[i].group;
               ImGui::TextDisabled("%s", T(group));
            }
            const bool chose = MenuParts::Choice(T(presets[i].name), i == preset);
            if (const unsigned thumb = erase ? 0u : BrushThumb(i))
            {
               const ImVec2 rmx = ImGui::GetItemRectMax(), rmn = ImGui::GetItemRectMin();
               const float cy = (rmn.y + rmx.y) * 0.5f;
               Thumb::Add(ImGui::GetWindowDrawList(), (ImTextureID)(intptr_t)thumb, ImVec2(rmx.x - tok::view2d_pixel_bar_span - tok::space_2, cy - tok::space_3),
                                                    ImVec2(rmx.x - tok::space_2, cy + tok::space_3), ImVec2(0, 1), ImVec2(1, 0));
            }
            if (chose)
            {
               preset = i;
               user = -1;
               b = BrushEngine::WithProtectedTexture(presets[i].brush, b);
               if (sTool == kEraser)
                  b.mode = BrushEngine::kErase;
               // A material's colour is part of the look (gold, steel, denim): it becomes the foreground.
               else if (presets[i].group != nullptr && std::strcmp(presets[i].group, "Material") == 0)
                  std::copy(b.color, b.color + 3, sFg);
            }
         }
         const bool erasing = sTool == kEraser;
         bool savedHead = false;
         for (int i = 0; i < (int)sUserPresets.size(); i++)
         {
            if (sUserPresets[i].erase != erasing)
               continue;
            if (!savedHead)
            {
               MenuParts::Separator();
               ImGui::TextDisabled("%s", T("Saved"));
               savedHead = true;
            }
            ImGui::PushID(i);
            if (MenuParts::Choice(sUserPresets[i].name.c_str(), i == user))
            {
               user = i;
               preset = -1;
               PickUserPreset(i, b);
            }
            ImGui::PopID();
         }
         MenuParts::Separator();
         BrushPresetRows();
         MenuParts::EndCombo();
      }
      next();
      const bool brush = &b == &sBrush;   // the brush's numbers can follow a modulator (sound, LFO); the eraser's do not
      if (brush)
         ModNextParam(kBrushSizeParam);
      ModBegin();
      BarSlider("##v2dsize", &b.size, params::view2d::size_lo, params::view2d::size_hi, "Size %.0f px", kWellL);
      ModEnd();
      float hard = b.hardness * tok::view2d_hard_ratio, op = b.opacity * 100.0f, flow = b.flow * 100.0f;  // ui-audit-ok: unit (0-1 brush param shown as percent)
      BarSlider("##v2dhard", &hard, params::view2d::hard_lo, params::view2d::hard_hi, "Hardness %.0f%%", kWellL);
      if (brush)
         ModNextParam(kBrushOpacityParam);
      ModBegin();
      BarSlider("##v2dop", &op, params::view2d::op_lo, params::view2d::op_hi, "Opacity %.0f%%", kWellL);
      ModEnd();
      if (brush)
         ModNextParam(kBrushFlowParam);
      ModBegin();
      BarSlider("##v2dflow", &flow, params::view2d::flow_lo, params::view2d::flow_hi, "Flow %.0f%%", kWellL);
      ModEnd();
      b.hardness = hard / 100.0f;
      b.opacity = op / tok::view2d_v2drsize_scale;
      b.flow = flow / 100.0f;
      float smooth = b.smoothing * 100.0f;
      BarSlider("##v2dsmooth", &smooth, params::view2d::smooth_lo, params::view2d::smooth_hi, "Smoothing %.0f%%", kWellL);
      b.smoothing = smooth / 100.0f;
      gap();
      SymmetryChip(doc);
      FormParts::Inline(0.0f, tok::space_1);
      BarMore("##v2dbmore", [&]()
      {
         MoreHeader(T("Tip"), true);
         {
            Pairs g;
            MorePct(T("Spacing"), &b.spacing, params::view2d::spacing_lo, params::view2d::spacing_hi);
            MoreCheck(T("Spacing off"), &b.spacingOff);
            MorePct(T("Roundness"), &b.roundness, params::view2d::roundness_lo, params::view2d::roundness_hi);
            MoreSlider(T("Angle"), &b.angle, params::view2d::angle_lo, params::view2d::angle_hi, "%.0f°");
            MoreCheck(T("Hard edge"), &b.pencil);
            if (b.pencil && sTool == kBrush)
               MoreCheck(T("Auto erase"), &b.autoErase);
            MoreCheck(T("Shape Snap"), &sShapeSnap);
            if (sTool == kEraser)
               MoreCheck(T("Erase to History"), &sEraseHistory);
         }
         MoreHeader(T("Dynamics"));
         {
            Pairs g;
            float scatterY = b.scatterY < 0.0f ? b.jitter : b.scatterY;
            MorePct(T("Scatter"), &b.jitter, params::view2d::jitter_lo, params::view2d::jitter_hi);
            MorePct(T("Scatter Y"), &scatterY, params::view2d::scatter_y_lo, params::view2d::scatter_y_hi);
            if (std::fabs(scatterY - (b.scatterY < 0.0f ? b.jitter : b.scatterY)) > tok::view2d_pixel_bar_limit)
               b.scatterY = scatterY;
            MoreSlider(T("Taper in"), &b.taperIn, params::view2d::taper_in_lo, params::view2d::taper_in_hi, "%.0f px");
            MoreSlider(T("Taper out"), &b.taperOut, params::view2d::taper_out_lo, params::view2d::taper_out_hi, "%.0f px");
            float fs = (float)b.fadeSize, fo = (float)b.fadeOpacity;
            MoreSlider(T("Fade size"), &fs, params::view2d::fade_lo, params::view2d::fade_hi, "%.0f dabs");
            MoreSlider(T("Fade opacity"), &fo, params::view2d::fade_lo, params::view2d::fade_hi, "%.0f dabs");
            b.fadeSize = (int)std::lround(fs);
            b.fadeOpacity = (int)std::lround(fo);
            float stab = (float)b.stabiliser;
            MoreSlider(T("Stabiliser"), &stab, params::view2d::stab_lo, params::view2d::stab_hi, "%.0f");
            b.stabiliser = (int)std::lround(stab);
            MorePct(T("Accumulation"), &b.accumulation, params::view2d::accumulation_lo, params::view2d::accumulation_hi);
            MoreSlider(T("Airbrush"), &b.airbrushRate, 0.0f, 1.0f, "%.2f");
            MoreCheck(T("Adaptive smooth"), &b.oneEuro);
            MoreCheck(T("Catch up"), &b.catchUp);
            MoreCheck(T("Follow stroke"), &b.follow);
            MoreCheck(T("Wet edges"), &b.wetEdges);
         }
         if (brush && sMoreOpen)
         {
            FieldLabel(T("Hue"));
            ImGui::SetNextItemWidth(sFieldW);
            ModNextParam(kBrushHueParam);
            ModBegin();
            FieldWell::Slider("##v2dhue", &sBrushHue, params::view2d::brush_hue_lo, params::view2d::brush_hue_hi, "%+.0f");
            ModEnd();
         }
         MoreHeader(T("Jitter"), false, false);
         {
            // The header names the set, so each well says only what jitters.
            Pairs g;
            ImGui::PushID("jit");
            MorePct(T("Size"), &b.sizeJitter, params::view2d::size_jitter_lo, params::view2d::size_jitter_hi);
            MorePct(T("Flow"), &b.opacityJitter, params::view2d::opacity_jitter_lo, params::view2d::opacity_jitter_hi);
            MorePct(T("Hardness"), &b.hardJitter, params::view2d::hard_jitter_lo, params::view2d::hard_jitter_hi);
            MorePct(T("Rotation"), &b.angleJitter, params::view2d::angle_jitter_lo, params::view2d::angle_jitter_hi);
            MorePct(T("Shape"), &b.roundJitter, params::view2d::round_jitter_lo, params::view2d::round_jitter_hi);
            MorePct(T("Accumulation"), &b.accumJitter, params::view2d::accum_jitter_lo, params::view2d::accum_jitter_hi);
            if (brush)
            {
               MorePct(T("Hue"), &b.hueJitter, params::view2d::hue_jitter_lo, params::view2d::hue_jitter_hi);
               MorePct(T("Saturation"), &b.satJitter, params::view2d::sat_jitter_lo, params::view2d::sat_jitter_hi);
               MorePct(T("Brightness"), &b.valJitter, params::view2d::val_jitter_lo, params::view2d::val_jitter_hi);
            }
            ImGui::PopID();
         }
         MoreHeader(T("Pen & tilt"));
         {
            Pairs g;
            MoreCheck(T("Size"), &b.pressureSize);
            MoreCheck(T("Opacity"), &b.pressureOpacity);
            MoreSlider(T("Response"), &b.pressureCurve, params::view2d::pressure_curve_lo, params::view2d::pressure_curve_hi, "%.2f");
            if (b.pressureSize)
               MoreSlider(T("Size curve"), &b.sizeCurveMid, params::view2d::curve_mid_lo, params::view2d::curve_mid_hi, "%.2f");
            if (b.pressureOpacity)
               MoreSlider(T("Opacity curve"), &b.opacityCurveMid, params::view2d::curve_mid_lo, params::view2d::curve_mid_hi, "%.2f");
            MoreCheck(T("Tilt size"), &b.tiltSize);
            MoreCheck(T("Tilt angle"), &b.tiltAngle);
            MoreCheck(T("Tilt flatness"), &b.tiltRound);
            MoreCheck(T("Projection"), &b.projection);
            MoreCheck(T("Pose"), &b.pose);
            if (b.pose)
            {
               MoreCheck(T("Fix pressure"), &b.posePressureOn);
               if (b.posePressureOn)
                  MoreSlider(T("Pressure"), &b.posePressure, params::view2d::pose_pressure_lo, params::view2d::pose_pressure_hi, "%.2f");
               MoreCheck(T("Fix tilt X"), &b.poseTiltXOn);
               if (b.poseTiltXOn)
                  MoreSlider(T("Tilt X"), &b.poseTiltX, params::view2d::pose_tilt_lo, params::view2d::pose_tilt_hi, "%.2f");
               MoreCheck(T("Fix tilt Y"), &b.poseTiltYOn);
               if (b.poseTiltYOn)
                  MoreSlider(T("Tilt Y"), &b.poseTiltY, params::view2d::pose_tilt_lo, params::view2d::pose_tilt_hi, "%.2f");
               MoreCheck(T("Fix rotation"), &b.poseRotOn);
               if (b.poseRotOn)
                  MoreSlider(T("Rotation"), &b.poseRot, params::view2d::pose_rot_lo, params::view2d::pose_rot_hi, "%.0f");
            }
         }
         MoreHeader(T("Paint"));
         if (brush)
         {
            // Relief and marbling presets have their own modes.
            static const char* kModeNames[5] = { "Normal", "Behind", "Multiply", "Screen", "Smudge" };
            static const int kModeOf[5] = { BrushEngine::kNormal, BrushEngine::kBehind, BrushEngine::kMultiply, BrushEngine::kScreen, BrushEngine::kSmudge };
            static const char* kReliefNames[4] = { "Raise", "Stack", "Press", "Erase" };
            static const int kReliefOf[4] = { BrushEngine::kNormal, BrushEngine::kStack, BrushEngine::kPress, BrushEngine::kErase };
            static const char* kMarbleNames[3] = { "Drop", "Comb", "Swirl" };
            static const int kMarbleOf[3] = { BrushEngine::kDrop, BrushEngine::kComb, BrushEngine::kSwirl };
            static const char* kLiquifyNames[4] = { "Push", "Twirl", "Bloat", "Pinch" };
            static const int kLiquifyOf[4] = { BrushEngine::kPush, BrushEngine::kTwirl, BrushEngine::kBloat, BrushEngine::kPinch };
            const bool marble = BrushEngine::MarbleMode(b.mode), liquify = BrushEngine::LiquifyMode(b.mode);
            const char* const* names = b.relief >= 0 ? kReliefNames : marble ? kMarbleNames : liquify ? kLiquifyNames : kModeNames;
            const int* of = b.relief >= 0 ? kReliefOf : marble ? kMarbleOf : liquify ? kLiquifyOf : kModeOf;
            const int count = b.relief >= 0 ? 4 : marble ? 3 : liquify ? 4 : 5;
            int m = 0;
            for (int i = 0; i < count; i++)
               if (of[i] == b.mode)
                  m = i;
            if (MoreCombo(T("Mode"), &m, names, count))
               b.mode = of[m];
            if (b.mode == BrushEngine::kComb)
            {
               float tines = (float)b.tines;
               MoreSlider(T("Tines"), &tines, params::view2d::tines_lo, params::view2d::tines_hi, "%.0f");
               b.tines = std::clamp((int)std::lround(tines), 1, 16);
            }
            MoreCheck(T("Lock alpha"), &b.lockAlpha);
         }
         if (brush && !BrushEngine::DirectMode(b.mode) && b.relief < 0)
         {
            MaterialRows(b);
            BrushSourceRows(doc);
         }
         MoreHeader(T("Mask"));
         Ui::BeginDisabled(a == nullptr || !a->HasPixelMask());
         bool mask = sEditMask && a != nullptr && a->HasPixelMask();
         MoreCheck(T("Paint the mask"), &mask);
         if (a != nullptr && a->HasPixelMask())
            sEditMask = mask;
         Ui::EndDisabled();
      });
   }
   else if (sTool == kMixer || sTool == kSelBrush)
   {
      BrushEngine::Brush& b = ToolBrush();
      BarSlider("##v2dxsize", &b.size, params::view2d::size_lo, params::view2d::size_hi, "Size %.0f px", kWellL);
      float hard = b.hardness * 100.0f;
      BarSlider("##v2dxhard", &hard, params::view2d::hard_lo, params::view2d::hard_hi, "Hardness %.0f%%", kWellL);
      b.hardness = hard / 100.0f;
      if (sTool == kMixer)
      {
         float op = b.opacity * tok::view2d_op_ratio, flow = b.flow * 100.0f, wet = b.wet * 100.0f, refill = b.refill * 100.0f;
         BarSlider("##v2dxop", &op, params::view2d::op_lo, params::view2d::op_hi, "Opacity %.0f%%", kWellL);
         BarSlider("##v2dxflow", &flow, params::view2d::flow_lo, params::view2d::flow_hi, "Flow %.0f%%", kWellL);
         gap();
         BarSlider("##v2dxwet", &wet, params::view2d::wet_lo, params::view2d::wet_hi, "Wet %.0f%%", kWellL);
         BarSlider("##v2dxrefill", &refill, params::view2d::refill_lo, params::view2d::refill_hi, "Refill %.0f%%", kWellL);
         b.opacity = op / tok::view2d_v2drsize_scale;
         b.flow = flow / 100.0f;
         b.wet = wet / 100.0f;
         b.refill = refill / 100.0f;
         next();
         if (TextChip(L("Auto clean##v2dxclean"), b.autoClean, T("Empty the brush after each stroke")))
            b.autoClean = !b.autoClean;
         next();
         if (TextChip(L("Auto load##v2dxload"), b.autoLoad, T("Fill the brush with the colour after each stroke")))
            b.autoLoad = !b.autoLoad;
         gap();
         SymmetryChip(doc);
         FormParts::Inline(0.0f, tok::space_1);
         BarMore("##v2dxmore", [&]()
         {
            MoreHeader(T("Pen pressure"), true);
            {
               Pairs g;
               MoreCheck(T("Size"), &b.pressureSize);
               MoreCheck(T("Opacity"), &b.pressureOpacity);
            }
            MoreHeader(T("Paint"));
            MoreCheck(T("Lock alpha"), &b.lockAlpha);
         });
      }
      else
      {
         gap();
         if (TextChip(L("Add##v2dsbadd"), !sSelBrushSub, T("Paint into the selection")))
            sSelBrushSub = false;
         next();
         if (TextChip(L("Subtract##v2dsbsub"), sSelBrushSub, T("Paint out of the selection (Alt)")))
            sSelBrushSub = true;
         next();
         if (TextChip(L("Edges##v2dsbedges"), sSelBrushEdges, T("Quick Select: each dab grows to the picture's edges")))
            sSelBrushEdges = !sSelBrushEdges;
         next();
         if (sSelBrushEdges && TextChip(L("Enhance##v2dsbenh"), sSelBrushEnhance, T("Enhance Edge: each stroke's edge follows the picture, smoother")))
            sSelBrushEnhance = !sSelBrushEnhance;
         if (sSelBrushEdges)
            next();
         if (!sSelBrushEdges && TextChip(L("Soft edges##v2dsbsoft"), sSelBrushSoft, nullptr))
            sSelBrushSoft = !sSelBrushSoft;
         gap();
         SelModChips(doc);
      }
   }
   else if (sTool == kBlemish)
      BarSlider("##v2dblemsize", &sBlemishSize, params::view2d::blemish_size_lo, params::view2d::blemish_size_hi, "Size %.0f px", kWellL);
   else if (sTool == kFloodErase)
      MatchChips();
   else if (sTool == kObjectSel)
   {
      SelOpChips("v2doop");
      gap();
      if (TextChip(L("All layers##v2doall"), sAllLayers, T("Sample the whole picture")))
         sAllLayers = !sAllLayers;
      next();
      if (TextChip(L("Soft edges##v2dosoft"), sObjSoft, nullptr))
         sObjSoft = !sObjSoft;
      gap();
      // Select Subject (Photoshop's button in this bar): the main subject, found on a worker; it lands in AiSelectPoll.
      if (TextChip(L("Subject##v2dosubj"), false, T("Select the main subject of the picture")) && !doc->AiSelectWaiting())
      {
         Layer* al = Active(doc);
         SelStep("Select subject");
         if (doc->SelectSubject(sSelOp, sAllLayers, al != nullptr ? al->id : 0))
            sObjSoftPending = sObjSoft;
      }
      gap();
      SelModChips(doc);
   }
   else if (sTool == kPatch)
   {
      if (TextChip(L("Selection is source##v2dpsrc"), sPatchSrc, T("Drag the selection's pixels onto another place")))
         sPatchSrc = !sPatchSrc;
      next();
      if (TextChip(L("Transparent##v2dpclear"), sPatchClear, T("Blend the patch with what is there")))
         sPatchClear = !sPatchClear;
      next();
      if (TextChip(L("Content-Aware##v2dpca"), sPatchCa, T("Blend the patch's edge into what is there instead of healing it")))
         sPatchCa = !sPatchCa;
      if (sPatchCa)
      {
         gap();
         BarSlider("##v2dpcastr", &sCamStructure, params::view2d::cam_structure_lo, params::view2d::cam_structure_hi, "Structure %.0f", kWellL);
         next();
         BarSlider("##v2dpcacol", &sCamColor, params::view2d::cam_color_lo, params::view2d::cam_color_hi, "Color %.0f", kWellL);
      }
   }
   else if (sTool == kCAMove && sCam.doc == doc)
   {
      // The held drop: scale and turn, then Enter.
      BarSlider("##v2dcasx", &sCam.p.scaleX, params::view2d::cam_scale_lo, params::view2d::cam_scale_hi, "Width %.0f%%", kWellL);
      next();
      BarSlider("##v2dcasy", &sCam.p.scaleY, params::view2d::cam_scale_lo, params::view2d::cam_scale_hi, "Height %.0f%%", kWellL);
      next();
      BarSlider("##v2dcarot", &sCam.p.rotate, params::view2d::cam_rotate_lo, params::view2d::cam_rotate_hi, "Turn %.0f\xc2\xb0", kWellL);
      gap();
      if (TextChip(L("Apply##v2dcaok"), false, T("Apply the move (Enter)")))
         CamEnd(true);
      next();
      if (TextChip(L("Cancel##v2dcano"), false, T("Drop the move (Esc)")))
         CamEnd(false);
   }
   else if (sTool == kCAMove)
   {
      if (TextChip(L("Move##v2dcamove"), !sCamExtend, T("The content leaves its place, which is filled")))
         sCamExtend = false;
      next();
      if (TextChip(L("Extend##v2dcaext"), sCamExtend, T("The content is copied; its place stays")))
         sCamExtend = true;
      gap();
      BarSlider("##v2dcastr", &sCamStructure, params::view2d::cam_structure_lo, params::view2d::cam_structure_hi, "Structure %.0f", kWellL);
      next();
      BarSlider("##v2dcacol", &sCamColor, params::view2d::cam_color_lo, params::view2d::cam_color_hi, "Color %.0f", kWellL);
      gap();
      if (TextChip(L("Sample All Layers##v2dcaall"), sCamAll, T("Move what the picture shows, onto this layer")))
         sCamAll = !sCamAll;
      next();
      if (TextChip(L("Transform On Drop##v2dcatr"), sCamTransform, T("Scale and turn the content before it lands")))
         sCamTransform = !sCamTransform;
   }
   else if (sTool == kMeshWarp)
   {
      if (TextChip(L("Nearest##v2dmnear"), sMeshNearest, T("Resample nearest neighbour, no smoothing")))
         sMeshNearest = !sMeshNearest;
      // Photoshop's Split Warp: arm one, then click on the grid where the line goes.
      static const char* kSplit[4] = { "Split Cross##v2dmsc", "Split H##v2dmsh", "Split V##v2dmsv", "Remove Split##v2dmsr" };
      static const char* kSplitTip[4] = { "Next click adds a row and a column line", "Next click adds a row line",
                                          "Next click adds a column line", "Next click removes the nearest split line" };
      for (int k = 0; k < (int)std::size(kSplit); k++)
      {
         gap();
         if (TextChip(L(kSplit[k]), sMeshSplit == k, T(kSplitTip[k])))
            sMeshSplit = sMeshSplit == k ? -1 : k;
      }
   }
   else if (sTool == kStylePick)
   {
      // What travels from the held layer: each part on or off.
      static const char* kParts[7] = { "Stroke##v2dsp0", "Fill##v2dsp1", "Opacity##v2dsp2", "Effects##v2dsp3",
                                       "Character##v2dsp4", "Paragraph##v2dsp5", "Object##v2dsp6" };
      for (int i = 0; i < 7; i++)
      {
         if (i > 0)
            next();
         const bool on = (sStyleParts & (1 << i)) != 0;
         if (TextChip(L(kParts[i]), on, nullptr))
            sStyleParts ^= 1 << i;
      }
   }
   else if (sTool == kMeasure)
   {
      if (sMeasureOn)
      {
         const float dx = sMeasureB.x - sMeasureA.x, dy = sMeasureB.y - sMeasureA.y;
         ImGui::AlignTextToFramePadding();
         ImGui::Text(T("%s   %s   W %s  H %s"), UiFmt::Tr(UiFmt::Px(std::hypot(dx, dy))).c, UiFmt::Rad(std::atan2(-dy, dx)).c,
                     UiFmt::F0(std::fabs(dx)).c, UiFmt::F0(std::fabs(dy)).c);
         next();
         if (TextChip(L("Clear##v2dmclear"), false, nullptr))
            sMeasureOn = false;
      }
      else
      {
         ImGui::AlignTextToFramePadding();
         ImGui::TextDisabled("%s", T("Drag to measure"));
      }
   }
   else if (sTool == kFill)
   {
      MatchChips();
      FormParts::Inline(0.0f, tok::space_1);
      if (TextChip(L("Pattern##v2dfillpat"), sFillPattern, T("Fill with a pattern instead of the foreground colour")))
         sFillPattern = !sFillPattern;
      if (sFillPattern)
      {
         FormParts::Inline(0.0f, tok::space_1);
         PatternCombo(doc);
      }
   }
   else if (sTool == kGradient)
   {
      static const char* kKinds[5] = { "Linear", "Radial", "Angle", "Reflected", "Diamond" };
      int k = std::clamp(sFillKind, 1, 5) - 1;
      if (BarCombo("##v2dgkind", &k, kKinds, 5, kWellL))
         sFillKind = k + 1;
      gap();
      float op = sGradOpacity * tok::view2d_op_ratio;
      BarSlider("##v2dgop", &op, params::view2d::op_lo, params::view2d::op_hi, "Opacity %.0f%%", kWellL);
      sGradOpacity = op / tok::view2d_grad_opacity_ratio;
      next();
      if (TextChip(L("Reverse##v2dgrev"), sGradReverse, T("Background colour to foreground")))
         sGradReverse = !sGradReverse;
      gap();
      static const char* kExtend[3] = { "Pad", "Repeat", "Reflect" };
      BarCombo("##v2dgext", &sGradExtend, kExtend, 3, kWellM);
      next();
      if (TextChip(L("Dither##v2dgdither"), sGradDither, T("No banding")))
         sGradDither = !sGradDither;
      gap();
      static const char* kMethod[2] = { "Straight", "Smooth" };
      BarCombo("##v2dgmethod", &sGradMethod, kMethod, 2, kWellM);
   }
   else if (sTool == kMarquee || sTool == kLasso)
   {
      const bool m = sTool == kMarquee;
      int& kind = m ? sMarqueeShape : sLassoKind;
      if (TextChip(m ? L("Rectangle##v2dsh0") : L("Freehand##v2dsh0"), kind == 0, nullptr)) { kind = 0; sPoly.clear(); }
      next();
      if (TextChip(m ? L("Ellipse##v2dsh1") : L("Polygon##v2dsh1"), kind == 1, m ? nullptr : T("Click corners; Enter closes")))
         kind = 1;
      gap();
      SelOpChips("v2dop");
      gap();
      BarSlider("##v2dfeather", &sFeather, params::view2d::feather_lo, params::view2d::feather_hi, "Feather %.0f px", kWellL);
      if (m)
      {
         next();
         if (TextChip(L("From centre##v2dmcentre"), sMarqueeCentre, nullptr))
            sMarqueeCentre = !sMarqueeCentre;
         next();
         if (TextChip(L("Antialias##v2dmaa"), sMarqueeAA, nullptr))
            sMarqueeAA = !sMarqueeAA;
         gap();
         static const char* kRatio[5] = { "Free", "1:1", "4:3", "16:9", "Fixed size" };
         BarCombo("##v2dmratio", &sMarqueeRatio, kRatio, 5, kWellM);
         if (sMarqueeRatio == 4)
         {
            next();
            BarSlider("##v2dmfw", &sMarqueeFixed[0], params::view2d::marquee_fixed_0_lo, params::view2d::marquee_fixed_0_hi, "W %.0f px", kWellM);
            next();
            BarSlider("##v2dmfh", &sMarqueeFixed[1], params::view2d::marquee_fixed_1_lo, params::view2d::marquee_fixed_1_hi, "H %.0f px", kWellM);
         }
      }
      SelModChips(doc);
   }
   else if (sTool == kPick)
   {
      static const char* kSample[7] = { "Point", "3x3 average", "5x5 average", "11x11 average",
                                        "31x31 average", "51x51 average", "101x101 average" };
      int si = (int)(std::find(std::begin(kPickSizes), std::end(kPickSizes), sPickSize) - std::begin(kPickSizes));
      if (BarCombo("##v2dpsize", &si, kSample, (int)std::size(kSample), kWellL))
         sPickSize = kPickSizes[std::clamp(si, 0, (int)std::size(kPickSizes) - 1)];
      gap();
      static const char* kFrom[2] = { "All layers", "Current layer" };
      int from = sPickLayer ? 1 : 0;
      if (BarCombo("##v2dpfrom", &from, kFrom, 2, kWellL))
         sPickLayer = from == 1;
   }
   else if (sTool == kWand)
   {
      SelOpChips("v2dwop");
      gap();
      MatchChips();
      FormParts::Inline(0.0f, tok::space_1);
      if (TextChip(L("Antialias##v2dwaa"), doc->wandAntialias, nullptr))
         doc->wandAntialias = !doc->wandAntialias;
      SelModChips(doc);
   }
}

// ---- the vector and text tools' context bars ----------------------------

// Edits the picked item when there is one, and always what the next item gets.

// The vector bar's Deform list, on the picked shape.
void DeformRows(Shape& shape)
{
   Shape* picked = &shape;
   auto undo = []() { PushUndoCheckpoint("Shape style"); };
   if (MenuParts::Item(T("Subdivide Points"))) { undo(); Scene2DNode::SubdividePath(*picked); sTool = kNode; Touch(); }
   if (MenuParts::Item(T("Simplify"), nullptr, false, picked->type == Scene2DNode::Shape::kPath)) { undo(); Scene2DNode::SimplifyShape(*picked, 1.0f); sTool = kNode; Touch(); }
   if (MenuParts::Item(T("Simplify More"), nullptr, false, picked->type == Scene2DNode::Shape::kPath)) { undo(); Scene2DNode::SimplifyShape(*picked, 4.0f); sTool = kNode; Touch(); }
   if (MenuParts::Item(T("Wave"))) { undo(); Scene2DNode::DeformShape(*picked, 0, 18.0f, 2.0f); sTool = kNode; Touch(); }
   if (MenuParts::Item(T("Roughen"))) { undo(); Scene2DNode::DeformShape(*picked, 1, 10.0f, 2.0f); sTool = kNode; Touch(); }
   if (MenuParts::Item(T("Twist"))) { undo(); Scene2DNode::DeformShape(*picked, 2, 24.0f, 1.5f); sTool = kNode; Touch(); }
   if (MenuParts::Item(T("Bulge"))) { undo(); Scene2DNode::DeformShape(*picked, 3, 28.0f, 1.0f); sTool = kNode; Touch(); }
   if (MenuParts::Item(T("Pinch"))) { undo(); Scene2DNode::DeformShape(*picked, 3, -24.0f, 1.0f); sTool = kNode; Touch(); }
}

void DrawVectorBar(Scene2DNode* doc)
{
   auto gap = []() { BarDivider(); };
   auto next = []() { FormParts::Inline(0.0f, tok::space_1); };
   Shape* picked = PickedItem(doc);
   Shape& t = picked != nullptr ? *picked : sStyle;
   bool changed = false;
   auto undo = [&]() { if (picked != nullptr) PushUndoCheckpoint("Shape style"); };
   if (sTool == kShape)
   {
      ImGui::SetNextItemWidth(kWellL);
      const int custom = CustomKind();
      if (custom < 0)
         sShapeKind = std::clamp(sShapeKind, 0, kShapeKinds - 1);
      if (MenuParts::BeginCombo("##v2dshapekind", custom >= 0 ? CustomShapes()[(size_t)custom].name.c_str() : T(kKinds[sShapeKind])))
      {
         for (int i = 0; i < kShapeKinds; i++)
            if (MenuParts::Choice(T(kKinds[i]), sShapeKind == i))
               sShapeKind = i;
         if (!CustomShapes().empty())
            MenuParts::Separator();
         for (int i = 0; i < (int)CustomShapes().size(); i++)
         {
            ImGui::PushID(i);
            if (MenuParts::Choice(CustomShapes()[(size_t)i].name.c_str(), sShapeKind == kShapeKinds + i))
               sShapeKind = kShapeKinds + i;
            ImGui::PopID();
         }
         MenuParts::EndCombo();
      }
      gap();
      if (TextChip(L("Path##v2dshpath"), sShapePathMode, T("Draw into the Work Path instead of a layer")))
         sShapePathMode = !sShapePathMode;
      gap();
   }
   // Fill and stroke: the chip toggles, the dot beside it picks the colour (Photopea: "Fill [ ] Stroke [ ] 1 px").
   if (TextChip(L("Fill##v2dvfill"), t.fillOn, T("Fill on or off")))
   {
      undo();
      t.fillOn = !t.fillOn;
      changed = true;
   }
   next();
   if (FormParts::ColorDot("##v2dvfillc", t.fillC, std::min(tok::colour_dot, sRowH - tok::space_1), sRowH))
   {
      // One undo step per colour edit, as ColorRow: the first change in a second pushes it.
      static double sAt = -1.0;
      if (ImGui::GetTime() - sAt > tok::motion_s_undo_merge)
         undo();
      sAt = ImGui::GetTime();
      changed = true;
   }
   next();
   // Gradient fills live in one popup, beside the stroke's: type, angle and the stops.
   if (IconChip("##v2dvfillgrad", IconsInfinite::Gradient, t.fillType > 0, T("Fill gradient")))
      ImGui::OpenPopup("##v2dvfillpop");
   if (MenuParts::BeginPopup("##v2dvfillpop"))
   {
      ImGui::TextDisabled("%s", T("Fill"));
      static const char* kFillKinds[7] = { "Solid", "Linear", "Radial", "Reflected", "Conical", "Bitmap", "Mesh" };
      for (int i = 0; i < 7; i++)
      {
         if (i > 0 && i != 4)
            FormParts::Inline(0.0f, tok::space_1);
         const std::string cid = std::string(T(kFillKinds[i])) + "##v2dvft" + std::to_string(i);
         if (TextChip(cid.c_str(), t.fillType == i, nullptr) && t.fillType != i)
         {
            undo();
            t.fillType = i;
            changed = true;
         }
      }
      if (t.fillType >= 1 && t.fillType <= 4)
      {
         if (t.fillType != 2)
            changed |= SliderRow(T("Angle##v2dvfa"), &t.fillAngle, params::view2d::fill_angle_lo, params::view2d::fill_angle_hi, "%.0f°");
         const float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
         if (GradientRows("##v2dvfillstops", t.fillStops, t.fillC, white))
            changed = true;
      }
      else if (t.fillType == 5)
      {
         // Bitmap: an image file, placed in the shape's box. Opacity is the fill colour's alpha.
         const std::string shown = t.fillImage.empty() ? std::string(T("Choose image")) : t.fillImage.substr(t.fillImage.find_last_of("/\\") + 1);
         if (ActionButton::Draw((shown + "##v2dvfimg").c_str(), ImVec2(0.0f, 0.0f), ActionButton::Kind::Plain))
         {
            const std::string path = AskOpenImage();
            if (!path.empty())
            {
               undo();
               t.fillImage = path;
               changed = true;
            }
         }
         static const char* kModes[4] = { "Stretch", "Fill", "Fit", "Tile" };
         for (int i = 0; i < 4; i++)
         {
            if (i > 0)
               FormParts::Inline(0.0f, tok::space_1);
            const std::string cid = std::string(T(kModes[i])) + "##v2dvfim" + std::to_string(i);
            if (TextChip(cid.c_str(), t.imageMode == i, nullptr) && t.imageMode != i)
            {
               undo();
               t.imageMode = i;
               changed = true;
            }
         }
      }
      else if (t.fillType == 6)
      {
         // Mesh: one colour per corner, blended across the box.
         static const char* kCorner[4] = { "Top left", "Top right", "Bottom right", "Bottom left" };
         for (int i = 0; i < 4; i++)
            changed |= ColorRow((std::string(T(kCorner[i])) + "##v2dvmesh" + std::to_string(i)).c_str(), t.meshC[i]);
      }
      if (t.fillType > 0)
      {
         changed |= SliderRow(T("Noise##v2dvfnoise"), &t.noise, 0.0f, 1.0f, "%.2f");
      }
      MenuParts::EndPopup();
   }
   gap();
   if (TextChip(L("Stroke##v2dvstroke"), t.strokeOn, T("Stroke on or off")))
   {
      undo();
      t.strokeOn = !t.strokeOn;
      changed = true;
   }
   next();
   if (FormParts::ColorDot("##v2dvstrokec", t.strokeC, std::min(tok::colour_dot, sRowH - tok::space_1), sRowH))
   {
      // One undo step per colour edit, as ColorRow: the first change in a second pushes it.
      static double sAt = -1.0;
      if (ImGui::GetTime() - sAt > tok::motion_s_undo_merge)
         undo();
      sAt = ImGui::GetTime();
      changed = true;
   }
   next();
   ImGui::SetNextItemWidth(kWellS);
   changed |= FieldWell::Slider("##v2dvwidth", &t.width, params::view2d::width_lo, params::view2d::width_hi, "%.0f px");
   if (ImGui::IsItemActivated())
      undo();
   next();
   // Caps, joins, alignment and dashes live in one popup, as Photoshop's stroke options do.
   if (IconChip("##v2dvstyle", IconsInfinite::StrokeStyle, false, T("Stroke options")))
      ImGui::OpenPopup("##v2dvstylepop");
   if (MenuParts::BeginPopup("##v2dvstylepop"))
   {
      auto pick = [&](const char* title, int* v, std::initializer_list<const char*> names) {
         std::vector<const char*> n(names);
         ImGui::TextDisabled("%s", T(title));
         for (int i = 0; i < (int)n.size(); i++)
         {
            if (i > 0)
               FormParts::Inline(0.0f, tok::space_1);
            const std::string id = std::string(T(n[i])) + "##" + title + std::to_string(i);
            if (TextChip(id.c_str(), *v == i, nullptr) && *v != i)
            {
               undo();
               *v = i;
               changed = true;
            }
         }
      };
      pick("Cap", &t.cap, { "Butt", "Round", "Square" });
      pick("Join", &t.join, { "Miter", "Round", "Bevel" });
      pick("Align", &t.align, { "Centre", "Inside", "Outside" });
      // Gradient strokes, as the fill's: kind, angle and stops over the item's box.
      pick("Paint", &t.strokeType, { "Solid", "Linear", "Radial", "Reflected", "Conical" });
      if (t.strokeType >= 1 && t.strokeType <= 4)
      {
         if (t.strokeType != 2)
            changed |= SliderRow(T("Angle##v2dvsa"), &t.strokeAngle, params::view2d::fill_angle_lo, params::view2d::fill_angle_hi, "%.0f°");
         const float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
         if (GradientRows("##v2dvstrokestops", t.strokeStops, t.strokeC, white))
            changed = true;
      }
      ImGui::TextDisabled("%s", T("Dash"));
      ImGui::SetNextItemWidth(kWellL);
      changed |= FieldWell::Slider("##v2dvdash", &t.dash, params::view2d::dash_lo, params::view2d::dash_hi, t.dash > 0.0f ? "Dash %.0f" : "Solid");
      if (ImGui::IsItemActivated())
         undo();
      FormParts::Inline(0.0f, tok::space_1);
      Ui::BeginDisabled(t.dash <= 0.0f);
      ImGui::SetNextItemWidth(kWellL);
      changed |= FieldWell::Slider("##v2dvgap", &t.gap, params::view2d::gap_lo, params::view2d::gap_hi, "Gap %.0f");
      if (ImGui::IsItemActivated())
         undo();
      FormParts::Inline(0.0f, tok::space_1);
      ImGui::SetNextItemWidth(kWellL);
      changed |= FieldWell::Slider("##v2dvphase", &t.dashPhase, params::view2d::dash_phase_lo, params::view2d::dash_phase_hi, "Phase %.0f");
      if (ImGui::IsItemActivated())
         undo();
      FormParts::Inline(0.0f, tok::space_1);
      if (TextChip(L("Balanced##v2dvbal"), t.balanced, T("Even dashes round a closed shape")))
      {
         undo();
         t.balanced = !t.balanced;
         changed = true;
      }
      Ui::EndDisabled();
      if (t.join == 0)
      {
         ImGui::SetNextItemWidth(kWellL);
         changed |= FieldWell::Slider("##v2dvmiter", &t.miter, params::view2d::miter_lo, params::view2d::miter_hi, "Miter %.1f");
         if (ImGui::IsItemActivated())
            undo();
      }
      pick("Start", &t.arrowS, { "None", "Arrow", "Triangle", "Circle", "Square", "Bar" });
      pick("End", &t.arrowE, { "None", "Arrow", "Triangle", "Circle", "Square", "Bar" });
      if (t.arrowS > 0 || t.arrowE > 0)
      {
         ImGui::SetNextItemWidth(kWellL);
         changed |= FieldWell::Slider("##v2dvarrow", &t.arrowSize, params::view2d::arrow_size_lo, params::view2d::arrow_size_hi, "Head %.1f\xC3\x97");
         if (ImGui::IsItemActivated())
            undo();
         if (t.arrowS == 2 || t.arrowE == 2)
         {
            ImGui::SetNextItemWidth(kWellL);
            if (FieldWell::Slider("##v2dvconcave", &t.arrowConcave, params::view2d::arrow_concave_lo, params::view2d::arrow_concave_hi, "Concavity %.0f%%"))
            {
               t.arrowConcave = std::round(t.arrowConcave);   // whole percents, as Photoshop's field
               changed = true;
            }
            if (ImGui::IsItemActivated())
               undo();
         }
      }
      ImGui::TextDisabled("%s", T("Pressure"));
      ImGui::SetNextItemWidth(kWellL);
      changed |= FieldWell::Slider("##v2dvtaps", &t.taperS, 0.0f, 1.0f, "In %.2f");
      if (ImGui::IsItemActivated())
         undo();
      FormParts::Inline(0.0f, tok::space_1);
      ImGui::SetNextItemWidth(kWellL);
      changed |= FieldWell::Slider("##v2dvtape", &t.taperE, 0.0f, 1.0f, "Out %.2f");
      if (ImGui::IsItemActivated())
         undo();
      FormParts::Inline(0.0f, tok::space_1);
      Ui::BeginDisabled(t.taperS <= 0.0f && t.taperE <= 0.0f);
      ImGui::SetNextItemWidth(kWellL);
      changed |= FieldWell::Slider("##v2dvpmin", &t.pressMin, 0.0f, 1.0f, "Min %.2f");
      if (ImGui::IsItemActivated())
         undo();
      Ui::EndDisabled();
      if (TextChip(L("Behind##v2dvbehind"), t.behind, T("Stroke under the fill")))
      {
         undo();
         t.behind = !t.behind;
         changed = true;
      }
      FormParts::Inline(0.0f, tok::space_1);
      if (TextChip(L("Scale##v2dvscst"), t.scaleStroke, T("Stroke width scales with the layer")))
      {
         undo();
         t.scaleStroke = !t.scaleStroke;
         changed = true;
      }
      MenuParts::EndPopup();
   }
   gap();
   static const char* kOpGlyphs[4] = { IconsInfinite::SelAdd, IconsInfinite::SelSubtract, IconsInfinite::SelIntersect, IconsInfinite::SelExclude };
   static const char* kOpTips[4] = { "Combine shapes", "Subtract front shape", "Intersect shape areas", "Exclude overlapping shapes" };
   for (int i = 0; i < 4; i++)
   {
      if (i > 0)
         next();
      const std::string id = std::string("##v2dvop") + std::to_string(i);
      if (IconChip(id.c_str(), kOpGlyphs[i], t.op == i, T(kOpTips[i])) && t.op != i)
      {
         undo();
         t.op = i;
         changed = true;
      }
   }
   // The live shape's own numbers.
   const bool rect = picked != nullptr ? picked->type == Shape::kRect : sShapeKind <= 1;
   const bool poly = picked != nullptr ? (picked->type == Shape::kPolygon || picked->type == Shape::kStar) : (sShapeKind == 3 || sShapeKind == 4);
   const bool star = picked != nullptr ? picked->type == Shape::kStar : sShapeKind == 4;
   const bool tri = picked != nullptr ? picked->type == Shape::kTriangle : sShapeKind == 6;
   if ((rect || poly || tri) && (picked != nullptr || sTool == kShape))
   {
      gap();
      ImGui::SetNextItemWidth(kWellL);
      // Absolute: the radius in px; off, in % of the shape's short side (kept in px either way).
      const float side = std::max(1.0f, std::min(std::fabs(t.x1 - t.x0), std::fabs(t.y1 - t.y0)));
      if (sRadiusAbs || picked == nullptr)
         changed |= FieldWell::Slider("##v2dvrad", &t.radius, params::view2d::radius_lo, params::view2d::radius_hi, "Radius %.0f");
      else
      {
         float pct = t.radius / side * 100.0f;
         if (FieldWell::Slider("##v2dvradp", &pct, params::view2d::pct_2_lo, params::view2d::pct_2_hi, "Radius %.0f%%"))
         {
            t.radius = pct * side / tok::view2d_radius_ratio;
            changed = true;
         }
      }
      if (ImGui::IsItemActivated())
      {
         if (const char* rn = RadiusEditName(picked))
            PushUndoCheckpoint(rn);
         else
            undo();
      }
      next();
      if (TextChip(L("Absolute##v2dvrabs"), sRadiusAbs, T("Radius in px, not a percentage of the shape")))
         sRadiusAbs = !sRadiusAbs;
      next();
      // Each corner on its own (rectangles): radius (blank follows Radius) and type.
      // 20 controls: a settings window (the shared adaptive form), not a fixed-width popover. Each corner is a
      // labelled radius row and its type chips; the window takes their width.
      const bool cornOpen = SettingsWindow::IsOpen("v2dcorners");
      if (rect && IconChip("##v2dvcorners", IconsInfinite::StrokeStyle, cornOpen, T("Corners")))
         SettingsWindow::Toggle("v2dcorners");
      const ImVec2 cornMx = ImGui::GetItemRectMax();
      static const char* kCorner[4] = { "Top left", "Top right", "Bottom right", "Bottom left" };
      static const char* kTypes[4] = { "Round", "Straight", "Concave", "Inset" };
      static const char* kCornFmt = "%.0f";   // the radius in whole px, as the bar's Radius well prints it
      if (rect)
      SettingsWindow::Draw("v2dcorners", T("Corners"), ImVec2(cornMx.x, cornMx.y + tok::space_1), [&]()
      {
         MoreRows rows;
         for (int c = 0; c < 4; c++)
         {
            float r = t.CornerR(c);
            RowSlot(T(kCorner[c]), nullptr);   // the label column; the field takes the form's field width
            if (FieldWell::Slider(("##v2dvcr" + std::to_string(c)).c_str(), &r, params::view2d::r_lo, params::view2d::r_hi, kCornFmt))
            {
               t.cornerR[c] = r;
               changed = true;
            }
            if (ImGui::IsItemActivated())
               undo();
            Ui::Claim(ImVec2(sLabelW - ImGui::GetCursorPosX(), 0.0f));   // the chips sit under the field
            for (int k = 0; k < 4; k++)
            {
               FormParts::Inline(0.0f, k == 0 ? 0.0f : tok::space_1);
               const std::string cid = std::string(T(kTypes[k])) + "##v2dvct" + std::to_string(c) + std::to_string(k);
               if (TextChip(cid.c_str(), t.cornerType[c] == k, nullptr) && t.cornerType[c] != k)
               {
                  undo();
                  t.cornerType[c] = k;
                  changed = true;
               }
            }
            PanelKit::NoteRow(ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x);   // the window fits the chips
         }
         if (ActionButton::Draw(T("Same for all##v2dvcrall"), ImVec2(0.0f, 0.0f), ActionButton::Kind::Plain))
         {
            undo();
            for (int c = 0; c < 4; c++)
            {
               t.cornerR[c] = -1.0f;
               t.cornerType[c] = t.cornerType[0];
            }
            changed = true;
         }
      });
   }
   if (poly && (picked != nullptr || sTool == kShape))
   {
      gap();
      float sides = (float)t.sides;
      ImGui::SetNextItemWidth(kWellL);
      if (FieldWell::Slider("##v2dvsides", &sides, params::view2d::sides_lo, params::view2d::sides_hi, star ? "Points %.0f" : "Sides %.0f"))
      {
         t.sides = (int)std::lround(sides);
         changed = true;
      }
      if (ImGui::IsItemActivated())
         undo();
      if (star)
      {
         next();
         ImGui::SetNextItemWidth(kWellL);
         changed |= FieldWell::Slider("##v2dvinner", &t.inner, params::view2d::inner_lo, params::view2d::inner_hi, "Inner %.2f");
         if (ImGui::IsItemActivated())
            undo();
      }
   }
   // A picked live shape's box size (Photoshop's W / H): it grows from its top-left corner.
   if (picked != nullptr && picked->type != Shape::kPath && picked->type != Shape::kLine)
   {
      gap();
      float w = std::fabs(t.x1 - t.x0), h = std::fabs(t.y1 - t.y0);
      ImGui::SetNextItemWidth(kWellM);
      if (FieldWell::Slider("##v2dvw", &w, params::view2d::w_lo, params::view2d::w_hi, "W %.0f"))
      {
         const float lo = std::min(t.x0, t.x1);
         t.x0 = lo;
         t.x1 = lo + std::max(1.0f, w);
         changed = true;
      }
      if (ImGui::IsItemActivated())
         undo();
      next();
      ImGui::SetNextItemWidth(kWellM);
      if (FieldWell::Slider("##v2dvh", &h, params::view2d::h_lo, params::view2d::h_hi, "H %.0f"))
      {
         const float lo = std::min(t.y0, t.y1);
         t.y0 = lo;
         t.y1 = lo + std::max(1.0f, h);
         changed = true;
      }
      if (ImGui::IsItemActivated())
         undo();
   }
   if (picked != nullptr && picked->type != Shape::kSvg)
   {
      if (picked->type != Shape::kPath)
      {
         gap();
         if (TextChip(L("To Path##v2dtopath"), false, T("Convert shape into editable Bezier points (A)")))
         {
            undo();
            Scene2DNode::ShapeToPath(*picked);
            sTool = kNode;
            changed = true;
         }
      }
      gap();
      if (TextChip(L("Deform##v2ddef"), false, T("Subdivide or deform vector shape")))
         ImGui::OpenPopup("##v2ddefpop");
      if (MenuParts::BeginPopup("##v2ddefpop"))
      {
         DeformRows(*picked);
         MenuParts::EndPopup();
      }
   }
   Layer* a = Active(doc);
   if (a != nullptr && a->hasVMask)
   {
      gap();
      if (TextChip(L("Mask##v2dvmask"), sVecTarget == 1, T("Draw and edit the vector mask")))
      {
         sVecTarget = sVecTarget == 1 ? 0 : 1;
         sItem = -1;
         sPenItem = -1;
      }
      next();
      if (TextChip(L("Inv##v2dvminv"), a->vmaskInvert, T("Invert vector mask")))
      {
         PushUndoCheckpoint("Invert vector mask");
         a->vmaskInvert = !a->vmaskInvert;
         Touch();
      }
      next();
      ImGui::SetNextItemWidth(kWellM);
      if (FieldWell::Slider("##v2dvmf", &a->vmaskFeather, params::view2d::fill_pct_lo, params::view2d::vmask_feather_hi, "%.0f"))
         Touch();
      if (ImGui::IsItemActivated())
         PushUndoCheckpoint("Feather vector mask");
      if (ImGui::IsItemHovered())
         HelpTip("%s", T("Vector mask feather radius"));
      next();
      ImGui::SetNextItemWidth(kWellM);
      float dens = a->vmaskDensity * 100.0f;   // shown in whole percents, as Photoshop's Properties
      if (FieldWell::Slider("##v2dvmd", &dens, params::view2d::fill_pct_lo, params::view2d::fill_pct_hi, "Density %.0f%%"))
      {
         a->vmaskDensity = std::round(dens) / 100.0f;
         Touch();
      }
      if (ImGui::IsItemActivated())
         PushUndoCheckpoint("Vector mask density");
      if (ImGui::IsItemHovered())
         HelpTip("%s", T("How much the vector mask hides beyond its path"));
   }
   if (changed)
   {
      if (picked != nullptr)
      {
         CopyStyle(*picked, sStyle);
         sStyle.radius = picked->radius;
         sStyle.sides = picked->sides;
         sStyle.inner = picked->inner;
      }
      Touch();
   }
}

// Rows of ink in an RGBA canvas: [y0, y1], and columns [x0, x1]. False when empty.

bool InkBox(const std::vector<unsigned char>& px, int w, int h, int& x0, int& y0, int& x1, int& y1)
{
   x0 = w, y0 = h, x1 = -1, y1 = -1;
   for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
         if (px[((size_t)y * w + x) * 4 + 3] > 8)
         {
            x0 = std::min(x0, x);
            x1 = std::max(x1, x);
            y0 = std::min(y0, y);
            y1 = std::max(y1, y);
         }
   return x1 >= x0;
}

// Each face is drawn at one cap height (the UI font's), on one baseline, so a list of very different

// typefaces reads as one even column instead of jumping in size row to row.

const FontFace* FaceFor(const std::string& fam, int& budget)
{
   FontFace& f = sFaces[fam];
   if (f.tried)
      return f.tex != 0 ? &f : nullptr;
   if (budget <= 0)
      return nullptr;
   budget--;
   f.tried = true;
   const float scale = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.y);
   const float probe = tok::view2d_probe_ratio * scale;   // render big, then scale down to the row
   const int cw = (int)std::ceil(probe * 16.0f), ch = (int)std::ceil(probe * 2.0f);
   auto raster = [&](const std::string& text, std::vector<unsigned char>& buf)
   {
      buf.assign((size_t)cw * ch * 4, 0);
      Platform::TextRasterRequest req;
      req.text = text;
      req.fontName = fam;
      req.fontSize = probe;
      req.align = 1;
      req.posX = tok::view2d_pos_x;
      req.posY = tok::view2d_pos_y;
      req.wrapWidth = 1.0f;
      req.wrapHeight = 1.0f;
      float fitted = probe;
      Platform::RasterizeText(req, cw, ch, buf.data(), fitted);
   };
   std::vector<unsigned char> name, cap;
   raster(fam, name);
   raster("H", cap);
   int nx0, ny0, nx1, ny1, hx0, hy0, hx1, hy1;
   if (!InkBox(name, cw, ch, nx0, ny0, nx1, ny1))
      return nullptr;
   float capPx = probe * tok::view2d_cap_px_ratio, baseRow = (float)ny1;
   if (InkBox(cap, cw, ch, hx0, hy0, hx1, hy1) && hy1 > hy0)
   {
      capPx = (float)(hy1 - hy0 + 1);
      baseRow = (float)hy1 + 1.0f;
   }
   // Target: the UI font's cap height, in screen points.
   const float k = std::clamp(ImGui::GetFontSize() * tok::type_cap_em / capPx, 0.0f, 4.0f);   // probe px -> points
   const int w = nx1 - nx0 + 1, h = ny1 - ny0 + 1;
   std::vector<unsigned char> out((size_t)w * h * 4);  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
   for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
      {
         const unsigned char* sp = &name[((size_t)(ny0 + y) * cw + nx0 + x) * 4];
         unsigned char* dp = &out[((size_t)y * w + x) * 4];
         dp[0] = dp[1] = dp[2] = 255;   // white, tinted by the row's text colour
         dp[3] = sp[3];
      }
   glGenTextures(1, &f.tex);
   glBindTexture(GL_TEXTURE_2D, f.tex);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
   glGenerateMipmap(GL_TEXTURE_2D);
   glBindTexture(GL_TEXTURE_2D, 0);
   f.w = (float)w * k;
   f.h = (float)h * k;
   f.base = (baseRow - (float)ny0) * k;   // image top to the baseline, points
   return &f;
}

// One row: the name in its own face on the row's baseline (the UI font until the face is ready).

bool FontRow(const std::string& fam, const char* shownName, bool cur, int& budget)
{
   ImGui::PushID(fam.c_str());
   const bool hit = MenuParts::Choice("##row", cur);
   ImGui::PopID();
   const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
   if (!ImGui::IsRectVisible(a, b))
      return hit;
   ImDrawList* dl = ImGui::GetWindowDrawList();
   const ImU32 col = cur ? ImGui::GetColorU32(app::AccentEmphasisSelected()) : ImGui::GetColorU32(ImGuiCol_Text);
   const float baseline = a.y + ImGui::GetFontBaked()->Ascent;
   const FontFace* f = fam.empty() ? nullptr : FaceFor(fam, budget);
   if (f != nullptr)
   {
      const float maxW = b.x - a.x;
      const float w = std::min(f->w, maxW);
      const float top = std::round(baseline - f->base);
      dl->PushClipRect(ImVec2(a.x, a.y - tok::space_2), ImVec2(b.x, b.y + tok::space_2), true);
      Thumb::Add(dl, (ImTextureID)(intptr_t)f->tex, ImVec2(a.x, top), ImVec2(a.x + w, top + f->h), ImVec2(0, 0), ImVec2(w / f->w, 1), col);
      dl->PopClipRect();
   }
   else
      // ui-content-begin: 2D canvas: the font's own sample
      dl->AddText(a, col, shownName);
      // ui-content-end
   return hit;
}

void NoteRecentFont(const std::string& fam)
{
   if (fam.empty())
      return;
   sRecentFonts.erase(std::remove(sRecentFonts.begin(), sRecentFonts.end(), fam), sRecentFonts.end());
   sRecentFonts.insert(sRecentFonts.begin(), fam);
   if (sRecentFonts.size() > tok::view2d_note_recent_font_limit)
      sRecentFonts.resize(5);
}

void DimHeader(const char* text)
{
   const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
   Ui::PushTextTone(ImVec4(t.x, t.y, t.z, tok::view2d_dim_header_y));
   ImGui::TextUnformatted(text);
   ImGui::PopStyleColor();
}

// Justified: an icon chip with four full-width lines (the icon font has left, centre and right only).

bool JustifyChip(const char* id, bool on, float w) { return IconChip(id, IconsInfinite::TextJustify, on, T("Justify text"), w); }

void DrawTextBar(Scene2DNode* doc)
{
   auto gap = []() { BarDivider(); };
   auto next = []() { FormParts::Inline(0.0f, tok::space_1); };
   Layer* a = Active(doc);
   Layer* l = a != nullptr && a->kind == Kind::Text ? a : nullptr;
   std::string& font = l != nullptr ? l->font : sFont;
   float autoSize = std::clamp(std::round(doc->Doc().h / tok::view2d_text_bar_ratio), tok::view2d_auto_size_lo, tok::view2d_auto_size_hi);
   float& size = l != nullptr ? l->fontSize : (sTextSize > 0.0f ? sTextSize : (sTextSize = autoSize));
   float& leading = l != nullptr ? l->leading : sLeading;
   float& tracking = l != nullptr ? l->tracking : sTracking;
   int& align = l != nullptr ? l->align : sTextAlign;
   float* colour = l != nullptr ? l->textC : sTextC;
   bool changed = false;
   auto undo = [&]() { if (l != nullptr) PushUndoCheckpoint("Text style"); };
   if (TextChip(L("Mask##v2dtmask"), sTypeMask, T("Type Mask: the text you type becomes a selection (Shift adds, Alt subtracts)")))
   {
      if (sTextEdit != 0)
         EndTextEdit(doc);
      sTypeMask = !sTypeMask;
   }
   next();
   if (TextChip(L("Vertical##v2dtvert"), sTypeVertical, T("Vertical Type: new type stacks its letters in columns")))
      sTypeVertical = !sTypeVertical;
   gap();
   changed |= FontPicker("##v2dfont", font, 2.0f * kWellM, undo);
   next();
   ImGui::SetNextItemWidth(kWellM);
   changed |= FieldWell::Slider("##v2dfsize", &size, params::view2d::size_2_lo, params::view2d::size_2_hi, "%.0f px");
   if (ImGui::IsItemActivated())
      undo();
   next();
   ImGui::SetNextItemWidth(kWellL);
   changed |= FieldWell::Slider("##v2dlead", &leading, params::view2d::leading_lo, params::view2d::leading_hi, "Leading %.2f");
   if (ImGui::IsItemActivated())
      undo();
   next();
   ImGui::SetNextItemWidth(kWellL);
   changed |= FieldWell::Slider("##v2dtrack", &tracking, params::view2d::tracking_lo, params::view2d::tracking_hi, "Tracking %.0f");
   if (ImGui::IsItemActivated())
      undo();
   gap();
   static const char* kAlignGlyphs[3] = { IconsInfinite::TextLeft, IconsInfinite::TextCenter, IconsInfinite::TextRight };
   static const char* kAlignTips[3] = { "Left align text", "Centre text", "Right align text" };
   for (int i = 0; i < 4; i++)
   {
      if (i > 0)
         next();
      const std::string id = std::string("##v2dtal") + std::to_string(i);
      if ((i < 3 ? IconChip(id.c_str(), kAlignGlyphs[i], align == i, T(kAlignTips[i])) : JustifyChip(id.c_str(), align == i)) && align != i)
      {
         undo();
         align = i;
         changed = true;
      }
   }
   gap();
   changed |= TextStyleChips(l != nullptr ? &l->bold : &sBold, l != nullptr ? &l->italic : &sItalic,
                             l != nullptr ? &l->underline : &sUnder, l != nullptr ? &l->caps : &sCaps, undo, next);
   gap();
   if (FormParts::ColorDot("##v2dtextc", colour, std::min(tok::colour_dot, sRowH - tok::space_1), sRowH))
   {
      // One undo step per colour edit, as ColorRow: the first change in a second pushes it.
      static double sAt = -1.0;
      if (ImGui::GetTime() - sAt > tok::motion_s_undo_merge)
         undo();
      sAt = ImGui::GetTime();
      changed = true;
   }
   if (changed && l != nullptr)
      Touch();
}
} // namespace app::v2d
