// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/panels/View2DInternal.h"

namespace app
{
using json = nlohmann::json;

// INFINITE_VIEW2DTEST: the panel's own actions on a real document (the Effects menu, the 3D gizmo). Returns failures.
// PhotoCraft ledger parity checks that need the panel's own state (View2DParityTests.cpp runs them); "" = all.
int View2DPanelParityTests(Scene2DNode* doc, const char* only)
{
   int fails = 0;
   const auto want = [&](const char* tag) { return only[0] == '\0' || std::strncmp(tag, only, std::strlen(only)) == 0; };
   auto expect = [&](const char* what, bool pass) {
      printf("  [%s] panel: %s\n", pass ? "pass" : "FAIL", what);
      SelfTestFreeRetiredNodes();
      fails += pass ? 0 : 1;
   };
   const size_t keep = sUserPresets.size();
   if (want("parity.preset"))
   {
      // brush_preset_cmds tests rename_checks_names.
      BrushEngine::Brush b;
      const int a = SaveUserPreset(b, false), c = SaveUserPreset(b, false);
      const bool renamed = RenameUserPreset(a, "  Alpha One ") && sUserPresets[(size_t)a].name == "Alpha One";
      const bool clash = !RenameUserPreset(c, "alpha one");
      const bool caseOnly = RenameUserPreset(a, "ALPHA ONE") && sUserPresets[(size_t)a].name == "ALPHA ONE";
      const bool builtinName = !RenameUserPreset(c, BrushEngine::Presets()[0].name) && !RenameUserPreset(c, "   ");
      const size_t n = sUserPresets.size();
      const int copy = RenamePreset(-1, BrushEngine::Presets()[0].brush, false, "My Round");
      expect("parity: Rename Preset refuses another preset's name (any case), takes a case-only rename of itself",
             renamed && clash && caseOnly && builtinName);
      expect("parity: renaming a built-in preset makes a saved one under the new name",
             copy >= 0 && sUserPresets.size() == n + 1 && sUserPresets[(size_t)copy].name == "My Round");
      expect("parity: a refused rename of a built-in preset leaves no copy behind",
             RenamePreset(-1, BrushEngine::Presets()[0].brush, false, "my round") < 0 && sUserPresets.size() == n + 1);
      // brush_preset_size: a preset saved at size 40 with a dual tip of 10 comes back as (40, 10) on a 200 px brush.
      BrushEngine::Brush d;
      d.size = 40.0f;
      d.dualTip = 1;
      d.dualScale = 0.25f;
      sSaveCapSize = true;
      const int dp = SaveUserPreset(d, false);
      BrushEngine::Brush big = d;
      big.size = 200.0f;
      PickUserPreset(dp, big);
      expect("parity: a brush preset's size and dual tip size are not scaled twice",
             std::fabs(big.size - 40.0f) < 1e-4f && std::fabs(big.size * big.dualScale - 10.0f) < 1e-4f);
   }
   if (want("parity.pencil") && doc != nullptr)
   {
      // pencil_auto_erase_exact_tests.rs: the start pixel must be the foreground exactly (alpha aside); a level off is not.
      const int S = 8;
      std::vector<uint8_t> px((size_t)S * S * 4);
      for (size_t i = 0; i < px.size(); i += 4)
         px[i] = 220, px[i + 1] = 30, px[i + 2] = 30, px[i + 3] = 128;
      const int id = doc->AddFileLayer(0, "auto erase", 0, 0, S, S, px);
      doc->Commit();
      float k[3] = { 0, 0, 0 };
      const bool got = doc->Pick(S * 0.5f, S * 0.5f, k, 1, id);
      const float red[3] = { 220 / 255.0f, 30 / 255.0f, 30 / 255.0f }, off[3] = { 221 / 255.0f, 30 / 255.0f, 30 / 255.0f };
      expect("parity: Pencil Auto Erase matches the exact foreground on a half-transparent pixel",
             got && PencilOnForeground(k, red));
      expect("parity: Pencil Auto Erase paints the foreground when it is one level off", got && !PencilOnForeground(k, off));
      doc->RemoveLayer(id);
      doc->Commit();
   }
   if (want("parity.replace") && doc != nullptr)
   {
      // replace_color_range.rs selected_work_bounds_...: a selection with a hole still edits everywhere but the hole,
      // a selection hanging off the canvas edits only its part on the layer, none edits the whole layer.
      using SN = Scene2DNode;
      // Replace Color works on a layer that fills the document, unmoved.
      const int W = std::max(doc->Doc().w, 40), H = std::max(doc->Doc().h, 40);
      std::vector<uint8_t> px((size_t)W * H * 4);
      for (size_t i = 0; i < px.size(); i += 4)
         px[i] = 217, px[i + 1] = 26, px[i + 2] = 26, px[i + 3] = 255;
      const int id = doc->AddFileLayer(0, "replace colour", 0, 0, W, H, px);
      doc->Commit();
      auto reset = [&]() {
         const float red[3] = { 217 / 255.0f, 26 / 255.0f, 26 / 255.0f };
         doc->Deselect();
         doc->FillPixels(id, red, 1.0f);
         doc->Commit();
      };
      auto changed = [&](float x, float y) {
         float c[3] = {};
         doc->Pick(x, y, c, 1, id);
         return c[0] < 0.5f;   // red turned towards cyan
      };
      auto run = [&]() {
         SelectMaths::Sample k;
         k.rgb[0] = 217 / 255.0f, k.rgb[1] = k.rgb[2] = 26 / 255.0f;
         k.x = k.y = 5.0f;
         SelectMaths::RangeParams cp;
         cp.fuzziness = 40.0f;
         return doc->ReplaceColor(id, { k }, cp, 180.0f, 0.0f, 0.0f);
      };
      reset();
      doc->SelectRect(0, 0, (float)doc->Doc().w, (float)doc->Doc().h, SN::kSelNew, 0.0f, false);
      doc->SelectRect(12, 12, 15, 15, SN::kSelSub, 0.0f, false);
      const bool hole = run() && changed(5, 5) && changed(35, 35) && !changed(13.5f, 13.5f);
      reset();
      doc->SelectRect(-20, -20, 10, 10, SN::kSelNew, 0.0f, false);
      const bool edge = run() && changed(5, 5) && !changed(20, 20) && !changed(35, 5);
      reset();
      const bool none = run() && changed(5, 5) && changed(35, 35);
      printf("  parity replace colour: hole %d edge %d none %d\n", (int)hole, (int)edge, (int)none);
      expect("parity: Replace Color edits the selected pixels around a hole, a selection past the edge, or the whole layer",
             hole && edge && none);
      doc->Deselect();
      doc->RemoveLayer(id);
      doc->Commit();
   }
   if (want("parity.fillmask") && doc != nullptr)
   {
      // pattern_fill_cmds.rs create_preview_and_commit_honor_default_masks_option: the option decides whether a new
      // fill layer has a mask, made in the same undo step as the layer.
      const bool was = Scene2DNode::sDefaultFillMasks;
      doc->Deselect();
      bool ok = true;
      for (int on = 0; on < 2; on++)
      {
         Scene2DNode::sDefaultFillMasks = on != 0;
         const size_t undo0 = gUndoStack.size();
         AddFill(doc);
         const Layer* l = Active(doc);
         const bool masked = l != nullptr && l->kind == Kind::Fill && l->HasPixelMask();
         const int id = l != nullptr ? l->id : 0;
         const bool oneStep = gUndoStack.size() == undo0 + 1;   // the layer and its mask are one undo step
         doc->RemoveLayer(id);
         doc->Commit();
         RollbackUndoTo(undo0);
         printf("  parity fill mask: option %d -> mask %d, one undo step %d\n", on, (int)masked, (int)oneStep);
         ok = ok && masked == (on != 0) && id != 0 && oneStep;
      }
      Scene2DNode::sDefaultFillMasks = was;
      expect("parity: Default Masks on Fill Layers decides whether a new fill layer has a mask; undo removes it", ok);
   }
   sUserPresets.resize(keep);
   return fails;
}


bool View2DPanelSelfCheckPart1(Scene2DNode*& doc, int& fails)
{
   auto expect = [&](const char* what, bool pass) {
      printf("  [%s] panel: %s\n", pass ? "pass" : "FAIL", what);
      SelfTestFreeRetiredNodes();
      fails += pass ? 0 : 1;
   };
   // Edit > Define Custom Shape: a path kept fitted to its box and drawn back into any box.
   {
      Shape tri;
      tri.type = Shape::kPath;
      tri.closed = true;
      const float pts[3][2] = { { 10, 10 }, { 30, 10 }, { 20, 40 } };
      for (const auto& p : pts)
         for (int r = 0; r < 3; r++)
         {
            tri.pts.push_back(p[0]);
            tri.pts.push_back(p[1]);
         }
      const size_t n0 = CustomShapes().size();
      const int made = DefineCustomShape(tri);
      Shape out;
      out.x0 = 100, out.y0 = 100, out.x1 = 200, out.y1 = 300;
      if (made >= 0)
         FitCustomShape(CustomShapes()[(size_t)made], out);
      expect("Define Custom Shape keeps a path and draws it into a new box",
             made == (int)n0 && CustomShapes().size() == n0 + 1 && CustomShapes().back().closed && out.pts.size() == 18 &&
             std::fabs(out.pts[12] - 150.0f) < 0.01f && std::fabs(out.pts[13] - 300.0f) < 0.01f && std::fabs(out.pts[6] - 200.0f) < 0.01f);
      Shape line;
      line.type = Shape::kRect;
      expect("Define Custom Shape takes only paths", DefineCustomShape(line) < 0);
      CustomShapes().resize(n0);
   }
   // Edit > Define Brush Preset: the picture becomes a tip, saved and picked.
   {
      const BrushEngine::Brush was = sBrush;
      const int pick0 = sUserPick;
      LoadUserPresets();
      const size_t n0 = sUserPresets.size();
      doc->CookIfNeeded(1 << 27);
      const bool made = DefineBrushPreset(doc);
      expect("Define Brush Preset makes a picture tip and a saved preset",
             made && sBrush.sampledTip > 0 && BrushEngine::SampledTipTexture(sBrush.sampledTip) != 0 && sUserPresets.size() == n0 + 1 &&
             sUserPresets.back().brush.sampledTip == sBrush.sampledTip && std::fabs(sBrush.spacing - params::view2d::kTipSpacing) < 1e-6f);
      const std::string text = UserPresetText();
      ParseUserPresets(text);
      expect("a saved picture tip comes back from the preset file",
             sUserPresets.size() == n0 + 1 && sUserPresets.back().brush.sampledTip == sBrush.sampledTip);
      sUserPresets.resize(n0);
      sBrush = was;
      sUserPick = pick0;
   }
   // View > Proof Colours / Gamut Warning: the canvas shows a display-only copy; the document's texture stays its own.
   {
      doc->CookIfNeeded((1 << 27) + 1);
      const unsigned own = doc->GetOutputTexture();
      const unsigned off = ProofTexture(doc, false, false, 1), on = ProofTexture(doc, true, true, 1);
      expect("Proof Colours draws through its own texture and leaves the document's alone",
             own != 0 && off == own && on != 0 && on != own && doc->GetOutputTexture() == own);
   }
   // Canvas rotate: a turned view maps screen to document and back exactly, turning about the pointer keeps the
   // document point under it fixed, and Esc during a turn puts the view back.
   {
      const float zoom0 = sZoom, angle0 = sViewAngle;
      const ImVec2 pan0 = sPan, mn0 = sViewMn, mx0 = sViewMx;
      sViewMn = ImVec2(0, 0), sViewMx = ImVec2(800, 600), sZoom = 0.5f, sPan = ImVec2(13, -7), sViewAngle = 0.0f;
      const ImVec2 pin(250, 180), under = ToDoc(doc, pin);
      TurnViewAbout(doc, 30.0f * 3.14159265f / 180.0f, pin);
      const ImVec2 still = ToDoc(doc, pin);
      expect("turning about the pointer keeps the document point under it", std::fabs(still.x - under.x) < 0.01f && std::fabs(still.y - under.y) < 0.01f);
      const ImVec2 s0 = ToScreen(doc, 37.0f, 91.0f), back = ToDoc(doc, s0);
      expect("a turned view maps document to screen and back", std::fabs(back.x - 37.0f) < 0.01f && std::fabs(back.y - 91.0f) < 0.01f);
      const ImVec2 sx = ToScreen(doc, 1.0f, 0.0f), so = ToScreen(doc, 0.0f, 0.0f);
      expect("the view turns by the asked angle", std::fabs(std::atan2(sx.y - so.y, sx.x - so.x) - 30.0f * 3.14159265f / 180.0f) < 1e-3f);
      expect("near a 15 degree step the turn settles on it", std::fabs(SnapViewAngle(46.5f * 3.14159265f / 180.0f) - 45.0f * 3.14159265f / 180.0f) < 1e-5f);
      sOp = Op();
      BeginOp(doc, 22, ImVec2(600, 300), nullptr);
      sOp.angle0 = sViewAngle;
      const ImVec2 panTurn = sPan;
      TurnViewAbout(doc, 1.0f, ImVec2(400, 300));
      CancelOp(doc);
      expect("Esc during a turn puts the view back", std::fabs(sViewAngle - 30.0f * 3.14159265f / 180.0f) < 1e-5f && std::fabs(sPan.x - panTurn.x) < 1e-3f && std::fabs(sPan.y - panTurn.y) < 1e-3f);
      sOp = Op();
      sZoom = zoom0, sPan = pan0, sViewAngle = angle0, sViewMn = mn0, sViewMx = mx0;
   }
   // Effect Add sheet: every entry makes its node, every "Effects" entry is a filter of that name, and every
   // group is a listed tab (catches a key that names another node, as "wind" names the Wind synth).
   {
      int badNode = 0, badFilter = 0, badGroup = 0;
      for (const NodeEffectEntry& ne : kNodeEffects)
      {
         bool inGroup = false;
         for (const char* g : kEffGroups)
            inGroup = inGroup || std::strcmp(g, ne.group) == 0;
         badGroup += inGroup ? 0 : 1;
         std::unique_ptr<INode> made(NodeFactory::Instance().MakeNode(ne.type));
         if (made == nullptr)
         {
            printf("  panel: no node for effect %s (%s)\n", ne.label, ne.type);
            badNode++;
            continue;
         }
         if (std::strcmp(ne.category, "Effects") == 0)
         {
            auto* fn = dynamic_cast<FilterNode*>(made.get());
            if (fn == nullptr || fn->Def().name != ne.type)
            {
               printf("  panel: effect %s (%s) is not that filter\n", ne.label, ne.type);
               badFilter++;
            }
         }
      }
      expect("every Add-sheet effect makes its node", badNode == 0);
      expect("every Add-sheet filter is the filter it names", badFilter == 0);
      expect("every Add-sheet effect sits in a listed group", badGroup == 0);
   }
   // Swatches round-trip through their saved text; recent colours keep ten, newest first, no repeats.
   {
      const std::string keep = gView2DSwatches;
      const std::vector<Rgb> was = sRecentCols;
      SetSwatches({ Rgb{ { 1.0f, 0.5f, 0.0f } }, Rgb{ { 0.0f, 0.0f, 1.0f } } });
      const std::vector<Rgb> sw = Swatches();
      expect("swatches save and load", gView2DSwatches == "ff8000,0000ff" && sw.size() == 2 && std::fabs(sw[0].c[1] - 128 / 255.0f) < 1e-4f);
      sRecentCols.clear();
      for (int i = 0; i < 12; i++)
      {
         const float c[3] = { i / 12.0f, 0.0f, 0.0f };
         NoteColourUsed(c);
      }
      const float again[3] = { 5 / 12.0f, 0.0f, 0.0f }, last[3] = { 11 / 12.0f, 0.0f, 0.0f };
      NoteColourUsed(again);
      expect("recent colours keep ten, newest first, no repeats", sRecentCols.size() == 10 && SameColour(sRecentCols[0].c, again)
                                                                   && !SameColour(sRecentCols[6].c, again) && SameColour(sRecentCols[1].c, last));
      gView2DSwatches = keep;
      sRecentCols = was;
   }
   // Free transform: drags inside it share one undo step; Esc puts the layer back, Enter keeps it.
   if (Layer* a = Active(doc))
   {
      const int id = a->id;
      const float x0 = a->x;
      const size_t depth = gUndoStack.size();
      BeginFreeTransform(doc);
      expect("Cmd+T starts a free transform", FreeTransformOn(doc) && gUndoStack.size() == depth + 1);
      BeginOp(doc, 1, ImVec2(0, 0), "Move layer");
      sOp = Op();
      BeginOp(doc, 3, ImVec2(0, 0), "Rotate layer");
      sOp = Op();
      doc->FindLayer(id)->x = x0 + 40.0f;
      expect("drags inside a free transform add no steps of their own", gUndoStack.size() == depth + 1);
      EndFreeTransform(doc, false);
      expect("Esc puts the layer back and drops the step", doc->FindLayer(id)->x == x0 && gUndoStack.size() == depth && !FreeTransformOn(doc));
      BeginFreeTransform(doc);
      doc->FindLayer(id)->x = x0 + 40.0f;
      EndFreeTransform(doc, true);
      expect("Enter keeps the transform as one step", doc->FindLayer(id)->x == x0 + 40.0f && gUndoStack.size() == depth + 1);
      doc->FindLayer(id)->x = x0;
   }
   // Free transform from any tool goes back to it; flips and quarter turns undo themselves; the modes pull corners.
   if (Layer* a = Active(doc); a != nullptr && Flippable(*a) && !a->is3d)
   {
      const int id = a->id;
      const Layer keep = *a;
      a->angle = a->shear = 0.0f;   // upright, so the corner checks read in document axes
      a->warpOn = a->flipX = a->flipY = false;
      std::fill(std::begin(a->warp), std::end(a->warp), 0.0f);
      const Layer upright = *a;
      auto near = [](float p, float q) { return std::fabs(p - q) < 0.05f; };
      auto corners = [&](float c[8]) { doc->Corners(*doc->FindLayer(id), c); };
      SelectOnly(id);
      sTool = kBrush;
      BeginFreeTransform(doc);
      expect("Cmd+T from the brush shows the box", FreeTransformOn(doc) && sTool == kMove);
      EndFreeTransform(doc, true);
      expect("ending it goes back to the brush", sTool == kBrush);
      float c0[8], c1[8];
      // A cut-out flips in place: the pivot is what the layer shows, not its whole (document-sized) box.
      static int sTestFrame = 1 << 24;
      float v0lo[2], v0hi[2], v1lo[2], v1hi[2];
      const bool seen0 = doc->VisibleBounds({ id }, ++sTestFrame, v0lo, v0hi);
      corners(c0);   // after the render: a node layer's box is the document until its source has a size
      FlipSelection(doc, false);
      corners(c1);
      const bool seen1 = doc->VisibleBounds({ id }, ++sTestFrame, v1lo, v1hi);
      // A node layer whose canvas has no picture yet shows nothing to mirror; the cut-out flips below cover pixels.
      if (seen0)
         expect("Flip Horizontal mirrors the layer where its pixels are",
                seen1 && std::fabs(v0lo[0] - v1lo[0]) < 1.5f && std::fabs(v0hi[0] - v1hi[0]) < 1.5f
                   && std::fabs(v0lo[1] - v1lo[1]) < 1.5f && std::fabs(v0hi[1] - v1hi[1]) < 1.5f && near(c1[1], c0[3]));
      FlipSelection(doc, false);
      FlipSelection(doc, true);
      FlipSelection(doc, true);
      corners(c1);
      bool same = true;
      for (int i = 0; i < 8; i++)
         same &= near(c0[i], c1[i]);
      expect("two flips each way put it back", same && !doc->FindLayer(id)->flipX && !doc->FindLayer(id)->flipY);
      for (int i = 0; i < 4; i++)
         TurnSelection(doc, 90.0f);
      corners(c1);
      same = true;
      for (int i = 0; i < 8; i++)
         same &= std::fabs(c0[i] - c1[i]) < 0.5f;
      expect("four quarter turns put it back", same);
      *doc->FindLayer(id) = upright;
      if (CanWarp(doc))
      {
         BeginFreeTransform(doc);
         sFreeMode = kFreeSkew;
         corners(c0);
         BeginOp(doc, 18, ImVec2(0, 0), nullptr);
         sOp.warpHandle = 2;   // top-right corner
         sOp.warpStyle = 1;
         sOp.docStart = ImVec2(0, 0);
         WarpActive(doc, ToScreen(doc, 30.0f, 4.0f));
         corners(c1);
         expect("Skew slides a corner along one edge", near(c1[3], c0[3]) && std::fabs(c1[2] - c0[2] - 30.0f) < 1.0f && near(c1[0], c0[0]));
         sOp = Op();
         *doc->FindLayer(id) = upright;
         BeginOp(doc, 18, ImVec2(0, 0), nullptr);
         sOp.warpHandle = 1;   // top edge
         sOp.warpStyle = 2;
         sOp.docStart = ImVec2(0, 0);
         WarpActive(doc, ToScreen(doc, 5.0f, 20.0f));
         corners(c1);
         expect("Distort moves an edge where it is dragged", near(c1[1] - c0[1], 20.0f) && near(c1[3] - c0[3], 20.0f) && near(c1[7], c0[7]));
         sOp = Op();
         EndFreeTransform(doc, false);
         expect("Esc after a distort puts the layer back", !doc->FindLayer(id)->warpOn && sFreeMode == kFreeAny);
      }
      *doc->FindLayer(id) = keep;
      sTool = kMove;
   }
   // Effects menu: each pick adds that adjustment, not always the first (Pixelate).
   for (int type : { (int)Scene2DNode::kAdjThreshold, (int)Scene2DNode::kAdjPosterize, (int)Scene2DNode::kAdjHalftone })
   {
      sPending.what = Pending::AddAdjust;
      sPending.arg = type;
      RunPending(doc);
      const Layer* l = Active(doc);
      expect("an Effects pick adds that adjustment", l != nullptr && l->kind == Kind::Adjust && l->adjType == type);
   }

   // Tool strip: a fresh profile shows the essentials only; every other tool waits in the picker.
   {
      const std::string keepTools = gView2DTools;
      gView2DTools.clear();
      sStripParsed = "\x01";
      ParseStrip();
      int shownN = 0, essentialN = 0;
      bool offOk = true;
      for (int i = 0; i < kToolCount; i++)
      {
         shownN += !sStripHidden[i];
         essentialN += Essential(kTools[i].tool);
         offOk = offOk && (sStripHidden[i] == !Essential(kTools[i].tool));
      }
      expect("a fresh tool strip shows the essentials only", offOk && shownN == essentialN && shownN < kToolCount / 2 + 2);
      // Every tool is in exactly one picker group, so none can be lost from the picker.
      int grouped = 0;
      for (const std::vector<ToolGroup>& col : PickerColumns())
         for (const ToolGroup& g : col)
            grouped += (int)g.tools.size();
      expect("every tool sits in the picker", grouped == kToolCount);
      gView2DTools = keepTools;
      sStripParsed = "\x01";
   }

   // Pixels of the composite, for "the render changed".
   auto picture = [&](Scene2DNode* d) {
      static int frame = 7000000;
      d->CookIfNeeded(++frame);
      std::vector<uint8_t> px;
      int w = 0, h = 0;
      d->ReadOutput(px, w, h);
      return px;
   };
   const float W = (float)doc->Doc().w, H = (float)doc->Doc().h;
   auto stroke = [&](int id, float x0, float y0, float x1, float y1) {
      BrushEngine::Brush b;
      b.size = 30.0f;
      b.hardness = 1.0f;
      b.color[0] = 1.0f;
      if (doc->BeginPaint(id, 0, b, x0, y0, 1.0f))
      {
         doc->PaintTo(x1, y1, 1.0f);
         doc->EndPaint();
      }
   };
   // Layer marquee: touches only layers whose paint it covers; Shift adds to what is picked.
   {
      const int a = doc->AddPaintLayer();
      stroke(a, W * 0.08f, H * 0.12f, W * 0.1f, H * 0.12f);
      const int b = doc->AddPaintLayer();
      stroke(b, W * 0.85f, H * 0.85f, W * 0.88f, H * 0.85f);
      doc->Commit();
      sSel = { b };
      MarqueeLayers(doc, ImVec2(W * 0.05f, H * 0.08f), ImVec2(W * 0.14f, H * 0.16f), false);
      expect("marquee picks the layer it covers, not one painted elsewhere", Selected(a) && !Selected(b));
      sSel = { b };
      MarqueeLayers(doc, ImVec2(W * 0.05f, H * 0.08f), ImVec2(W * 0.14f, H * 0.16f), true);
      expect("Shift marquee adds to the selection", Selected(a) && Selected(b));
      MarqueeLayers(doc, ImVec2(W * 0.45f, H * 0.45f), ImVec2(W * 0.46f, H * 0.46f), false);
      expect("marquee over empty paint picks neither", !Selected(a) && !Selected(b));
      // Pixel-accurate hit: the top layer is b, painted bottom right; a click on a's paint is a, not b's empty box.
      expect("a click on paint picks that layer", HitLayer(doc, ImVec2(W * 0.09f, H * 0.12f)) == a);
      const int empty = HitLayer(doc, ImVec2(W * 0.5f, H * 0.5f));
      // A group scales and turns as one box; a click on a layer inside picks the group.
      {
         const int g = doc->GroupLayers({ a, b });
         doc->Commit();
         expect("a click inside a group picks the group", OuterGroup(doc, HitLayer(doc, ImVec2(W * 0.09f, H * 0.12f))) == g);
         const int tool0 = sTool;
         sTool = kMove;
         sSel = { g };
         expect("a picked group shows one transform box", GroupTarget(doc));
         float lo[2], hi[2], lo2[2], hi2[2];
         SelBounds(doc, lo, hi);
         BeginOp(doc, 20, ToScreen(doc, hi[0], hi[1]), nullptr);
         SelBounds(doc, sOp.g0, sOp.g0 + 2);
         sOp.hx = sOp.hy = 1.0f;
         ScaleGroup(doc, ToScreen(doc, lo[0] + (hi[0] - lo[0]) * 0.5f, lo[1] + (hi[1] - lo[1]) * 0.5f));
         doc->Commit();
         SelBounds(doc, lo2, hi2);
         const float kw = (hi2[0] - lo2[0]) / (hi[0] - lo[0]), kh = (hi2[1] - lo2[1]) / (hi[1] - lo[1]);
         expect("group corner drag halves the group, top-left stays", std::fabs(kw - 0.5f) < 0.06f && std::fabs(kh - 0.5f) < 0.06f &&
                                                                  std::fabs(lo2[0] - lo[0]) < 4.0f && std::fabs(lo2[1] - lo[1]) < 4.0f);
         sOp = Op();
         const ImVec2 c = ToScreen(doc, (lo2[0] + hi2[0]) * 0.5f, (lo2[1] + hi2[1]) * 0.5f);
         BeginOp(doc, 21, ImVec2(c.x + 50.0f, c.y), nullptr);
         SelBounds(doc, sOp.g0, sOp.g0 + 2);
         RotateGroup(doc, ImVec2(c.x, c.y + 50.0f));
         doc->Commit();
         const Layer* la = doc->FindLayer(a);
         const Layer* lb = doc->FindLayer(b);
         expect("group turn turns every layer in it", la != nullptr && lb != nullptr && std::fabs(la->angle - 90.0f) < 1.0f && std::fabs(lb->angle - 90.0f) < 1.0f);
         sOp = Op();
         sTool = tool0;
         doc->Ungroup(g);
      }
      expect("a click on empty paint picks neither paint layer", empty != a && empty != b);
   }
   // Flatten Group flattens that group alone; Select Layer Pixels takes what a layer shows; a cut-out flips in place.
   {
      const size_t n0 = doc->Layers().size();
      const int a = doc->AddPaintLayer();
      stroke(a, W * 0.2f, H * 0.2f, W * 0.25f, H * 0.2f);
      const int b = doc->AddPaintLayer();
      stroke(b, W * 0.3f, H * 0.3f, W * 0.35f, H * 0.3f);
      const int c = doc->AddPaintLayer();
      stroke(c, W * 0.6f, H * 0.7f, W * 0.7f, H * 0.7f);
      doc->Commit();
      const int g = doc->GroupLayers({ a, b });
      doc->Commit();
      SelectOnly(g);
      sPending.what = Pending::FlattenGroup;
      RunPending(doc);
      doc->Commit();
      const Layer* flat = Active(doc);
      const int flatId = flat != nullptr ? flat->id : 0;
      expect("Flatten Group makes one pixel layer of the group", flat != nullptr && flat->kind == Kind::Paint && doc->FindLayer(g) == nullptr
                                                                  && doc->FindLayer(a) == nullptr && doc->FindLayer(b) == nullptr);
      expect("Flatten Group leaves the other layers alone", doc->FindLayer(c) != nullptr && doc->Layers().size() == n0 + 2);
      // Stamp Visible and Copy Merged (Photoshop): one picture of what shows; the layers stay.
      {
         const size_t before = doc->Layers().size();
         SelectOnly(c);
         sPending.what = Pending::StampVisible;
         RunPending(doc);
         doc->Commit();
         const Layer* st = Active(doc);
         expect("Stamp Visible adds one pixel layer above the active one", doc->Layers().size() == before + 1 && st != nullptr &&
                                                                             st->kind == Kind::Paint && st->name == "Stamp" &&
                                                                             doc->FindLayer(c) != nullptr);
         if (st != nullptr && st->id != c)
            doc->RemoveLayer(st->id);
         doc->Commit();
         SelectOnly(c);
         sClip.clear();
         sPending.what = Pending::CopyMerged;
         RunPending(doc);
         expect("Copy Merged fills the clip and leaves the layers alone", !sClip.empty() && doc->Layers().size() == before);
         sClip.clear();
      }
      static int sTestFrame2 = 1 << 23;
      float vlo[2], vhi[2], slo[2], shi[2];
      const bool seen = doc->VisibleBounds({ c }, ++sTestFrame2, vlo, vhi);
      SelectOnly(c);
      SelectLayerPixels(doc, c, Scene2DNode::kSelNew);
      expect("Select Layer Pixels selects what the layer shows", seen && doc->SelectionBounds(slo, shi)
                                                                 && std::fabs(slo[0] - vlo[0]) < 2.0f && std::fabs(shi[0] - vhi[0]) < 2.0f
                                                                 && std::fabs(slo[1] - vlo[1]) < 2.0f && std::fabs(shi[1] - vhi[1]) < 2.0f);
      doc->Deselect();
      FlipSelection(doc, false);
      doc->Commit();
      float flo[2], fhi[2];
      const bool seenF = doc->VisibleBounds({ c }, ++sTestFrame2, flo, fhi);
      expect("a cut-out on a full-size layer flips where it is", seen && seenF && std::fabs(flo[0] - vlo[0]) < 2.0f && std::fabs(fhi[0] - vhi[0]) < 2.0f);
      if (flatId != 0)
         doc->RemoveLayer(flatId);
      doc->RemoveLayer(c);
      doc->Commit();
      sSel.clear();
   }
   // A marquee on a paint layer: Free Transform, Flip and Rotate take the selected pixels only (lift, move, stamp
   // back); Esc puts them back; the marquee follows; the whole action is one undo step.
   {
      static int sLiftFrame = 1 << 22;
      const float red[3] = { 1, 0, 0 };
      const int p = doc->AddPaintLayer();
      doc->SelectRect(100, 100, 200, 200, Scene2DNode::kSelNew, 0, false);
      doc->FillPixels(p, red, 1.0f);
      doc->SelectRect(300, 100, 400, 200, Scene2DNode::kSelNew, 0, false);
      doc->FillPixels(p, red, 1.0f);
      doc->Commit();
      SelectOnly(p);
      const size_t n0 = doc->Layers().size();
      const std::vector<std::string> tiles0 = doc->FindLayer(p)->tiles;
      auto bounds = [&](float lo[2], float hi[2]) { return doc->VisibleBounds({ p }, ++sLiftFrame, lo, hi); };
      float lo[2], hi[2];
      // Free transform, move 50 right, Enter.
      doc->SelectRect(100, 100, 200, 200, Scene2DNode::kSelNew, 0, false);
      BeginFreeTransform(doc);
      const bool lifted = sFloat.id != 0 && sFloat.src == p;
      if (Layer* f = sFloat.id != 0 ? doc->FindLayer(sFloat.id) : nullptr)
         f->x += 50.0f;
      EndFreeTransform(doc, true);
      doc->Commit();
      const Layer* act = Active(doc);
      const bool b1 = bounds(lo, hi);
      float slo[2], shi[2];
      const bool s1 = doc->SelectionBounds(slo, shi);
      expect("lift: free transform with a marquee lifts the selected pixels", lifted);
      expect("lift: moved pixels land in the layer (150..400)", b1 && std::fabs(lo[0] - 150) < 2 && std::fabs(hi[0] - 400) < 2);
      expect("lift: no extra layer, the source stays active", doc->Layers().size() == n0 && act != nullptr && act->id == p);
      expect("lift: the marquee follows the pixels (150..250)", s1 && std::fabs(slo[0] - 150) < 2 && std::fabs(shi[0] - 250) < 2);
      // Same, then Esc: nothing changes.
      doc->FindLayer(p)->tiles = tiles0;
      doc->SelectRect(100, 100, 200, 200, Scene2DNode::kSelNew, 0, false);
      doc->Commit();
      BeginFreeTransform(doc);
      if (Layer* f = sFloat.id != 0 ? doc->FindLayer(sFloat.id) : nullptr)
         f->x += 50.0f;
      EndFreeTransform(doc, false);
      doc->Commit();
      expect("lift: Esc puts the pixels back, no extra layer", doc->FindLayer(p) != nullptr && doc->FindLayer(p)->tiles == tiles0 &&
                                                                doc->Layers().size() == n0 && sFloat.id == 0);
      // Flip Horizontal with a marquee 100..300 over A: A lands at 200..300, B stays.
      doc->SelectRect(100, 100, 300, 200, Scene2DNode::kSelNew, 0, false);
      SelectOnly(p);
      FlipSelection(doc, false);
      doc->Commit();
      const bool b2 = bounds(lo, hi);
      expect("lift: flip with a marquee flips inside it (A -> 200..300)", b2 && std::fabs(lo[0] - 200) < 2 && std::fabs(hi[0] - 400) < 2 &&
                                                                         doc->Layers().size() == n0);
      // Rotate 90 with a marquee: one undo step brings it all back.
      doc->FindLayer(p)->tiles = tiles0;
      doc->SelectRect(100, 100, 200, 200, Scene2DNode::kSelNew, 0, false);
      SelectOnly(p);
      doc->Commit();
      const std::string t0 = doc->DocText();
      const size_t u0 = gUndoStack.size();
      TurnSelection(doc, 90.0f);
      doc->Commit();
      const bool changed = doc->DocText() != t0;
      expect("lift: rotate with a marquee is one undo step", changed && gUndoStack.size() == u0 + 1 && doc->Layers().size() == n0);
      Undo();
      doc = FindDoc();
      expect("lift: one undo after rotate brings it all back", doc != nullptr && doc->DocText() == t0);
      if (doc == nullptr)
         return false;
      doc->Deselect();
      doc->RemoveLayer(p);
      doc->Commit();
      sSel.clear();
   }
   // Parity fixes against PhotoCraft's rules (2026-11-18): one check per fixed bug.
   {
      static int sParFrame = (1 << 21) + 0 * (1 << 16);
      const int W = doc->Doc().w, H = doc->Doc().h;
      const float red[3] = { 1, 0, 0 }, green[3] = { 0, 1, 0 };
      auto pixel = [&](const std::vector<int>& set, int x, int y, uint8_t out[4]) {
         std::vector<uint8_t> rgba;
         if (!doc->RenderSet(set, ++sParFrame, rgba) || rgba.size() < (size_t)W * H * 4)
            return false;
         std::copy_n(&rgba[((size_t)y * W + x) * 4], 4, out);
         return true;
      };
      auto undoBack = [&]() {
         Undo();
         doc = FindDoc();
         if (doc != nullptr)
            doc->Layers();   // the rebuilt node parses its text on the next frame; the const getters read the parse
         return doc != nullptr;
      };
      auto about = [](float a, float b) { return std::fabs(a - b) < 2.0f; };
      float lo[2], hi[2];
      (void)lo;
      (void)hi;
      (void)pixel;
      (void)undoBack;
      (void)about;
      (void)red;
      (void)green;
      (void)W;
      (void)H;
      // Bug 1: Canvas Size, Crop and Image Size all drop the selection; undo brings it back.
      doc->SelectRect(100, 100, 200, 200, Scene2DNode::kSelNew, 0, false);
      doc->Commit();
      PushUndoCheckpoint("test canvas size");
      doc->CanvasSize(W + 100, H, 4);
      expect("parity: canvas size drops the selection", !doc->HasSelection());
      if (!undoBack())
         return false;
      PushUndoCheckpoint("test crop");
      doc->CropTo(50, 0, (float)W, (float)H);
      expect("parity: crop drops the selection", !doc->HasSelection());
      if (!undoBack())
         return false;
      PushUndoCheckpoint("test image size");
      doc->ImageSize(W / 2, H / 2);
      expect("parity: image size drops the selection", !doc->HasSelection());
      if (!undoBack())
         return false;
      expect("parity: undo brings size and selection back", doc->Doc().w == W && doc->Doc().h == H && doc->HasSelection());
      // Bug 14: a bucket region the selection hides wholly adds no undo step and changes nothing.
      {
         const int p = doc->AddPaintLayer();
         doc->SelectRect(100, 100, 200, 200, Scene2DNode::kSelNew, 0, false);
         doc->FillPixels(p, red, 1.0f);
         doc->SelectRect(0, 0, 50, 50, Scene2DNode::kSelNew, 0, false);
         doc->Commit();
         SelectOnly(p);
         const auto keepTool = sTool;
         const int keepTol = sTolerance;
         const bool keepAll = sAllLayers, keepCont = sContiguous;
         sTolerance = 0;
         sAllLayers = false;
         sContiguous = true;
         const std::vector<std::string> t0 = doc->FindLayer(p)->tiles;
         const size_t u0 = gUndoStack.size();
         FillAt(doc, ImVec2(150, 150));
         expect("parity: a bucket region outside the selection adds no undo step", gUndoStack.size() == u0 && doc->FindLayer(p)->tiles == t0);
         // A click outside the selection fills nothing even when its region (the clear area) reaches it.
         const float outside = 400.0f; // doc px outside the selection
         FillAt(doc, ImVec2(outside, outside));
         expect("parity: a bucket click outside the selection adds no state though its region reaches it",
                gUndoStack.size() == u0 && doc->FindLayer(p)->tiles == t0);
         // Bug 12: transparent pixels match each other whatever colour they hide. Erase the red square
         // (alpha 0, colour kept), then a bucket on the clear part floods through it.
         doc->SelectRect(100, 100, 200, 200, Scene2DNode::kSelNew, 0, false);
         doc->ClearPixels(p);
         doc->Deselect();
         doc->Commit();
         doc->Bucket(p, 10, 10, green, 1.0f, 0, true, false);
         uint8_t c[4] = {};
         expect("parity: a bucket floods through erased pixels", pixel({ p }, 150, 150, c) && c[1] > 200 && c[0] < 40 && c[3] > 200);
         sTool = keepTool;
         sTolerance = keepTol;
         sAllLayers = keepAll;
         sContiguous = keepCont;
         doc->RemoveLayer(p);
         doc->Commit();
      }
      // Bug 11: Feather is a Gaussian with sigma = radius; Expand is round (Euclidean), not square.
      {
         doc->SelectRect(100, 100, 300, 300, Scene2DNode::kSelNew, 0, false);
         doc->ModifySelection(5, 10);
         const float in = doc->SelectionAt(110, 200), out = doc->SelectionAt(90, 200);
         expect("parity: feather spreads one radius as one sigma (0.84 / 0.16)", in > 0.76f && in < 0.92f && out > 0.08f && out < 0.24f);
         doc->SelectRect(100, 100, 200, 200, Scene2DNode::kSelNew, 0, false);
         doc->ModifySelection(0, 10);
         expect("parity: expand rounds the corners", doc->SelectionAt(205, 205) > 0.5f && doc->SelectionAt(208, 208) < 0.5f &&
                                                      doc->SelectionAt(208, 150) > 0.5f);
         doc->Deselect();
         doc->Commit();
      }
      // Off-canvas selection (PhotoCraft selection_off_canvas): a marquee moved past the edge keeps the part
      // outside; Add and Subtract keep it, New and Intersect drop it; undo brings it back.
      {
         using S = Scene2DNode;
         auto ext = [&](int ex0, int ey0, int ex1, int ey1)
         {
            int a = 0, b = 0, c = 0, d = 0;
            return doc->SelectionExtent(a, b, c, d) && a == ex0 && b == ey0 && c == ex1 && d == ey1;
         };
         auto box = [&]() { doc->SelectRect(10, 50, 110, 120, S::kSelNew, 0, false); };
         box();
         doc->ShiftSelection(-60, 0);
         expect("off-canvas: a marquee moved past the edge keeps the part outside",
                ext(-50, 50, 50, 120) && doc->SelectionAt(0, 60) > 0.5f && doc->SelectionAt(60, 60) < 0.5f);
         doc->ShiftSelection(60, 0);
         expect("off-canvas: moved back, the whole marquee returns", ext(10, 50, 110, 120) && doc->SelectionAt(10, 60) > 0.5f);
         doc->ShiftSelection(-60, 0);
         doc->Commit();
         const std::string t0 = doc->DocText();
         const size_t u0 = gUndoStack.size();
         SelStep("Move selection outline");
         doc->ShiftSelection(60, 0);
         Undo();
         doc = FindDoc();
         if (doc != nullptr)
            doc->Layers();   // the frame after an undo parses the restored text
         expect("off-canvas: undo brings back the part outside", doc != nullptr && doc->DocText() == t0 && ext(-50, 50, 50, 120) &&
                                                                    gUndoStack.size() == u0);
         if (doc == nullptr)
            return false;
         doc->SelectRect(200, 200, 220, 220, S::kSelAdd, 0, false);
         doc->ShiftSelection(60, 0);
         expect("off-canvas: Add keeps the part outside", doc->SelectionAt(10, 60) > 0.5f && doc->SelectionAt(270, 210) > 0.5f);
         box();
         doc->ShiftSelection(-60, 0);
         doc->SelectRect(0, 50, 20, 120, S::kSelSub, 0, false);
         doc->ShiftSelection(60, 0);
         expect("off-canvas: Subtract keeps the part outside", doc->SelectionAt(15, 60) > 0.5f && doc->SelectionAt(65, 60) < 0.5f &&
                                                                 doc->SelectionAt(90, 60) > 0.5f);
         box();
         doc->ShiftSelection(-60, 0);
         doc->SelectRect(200, 200, 220, 220, S::kSelNew, 0, false);
         expect("off-canvas: Replace drops the part outside", ext(200, 200, 220, 220));
         box();
         doc->ShiftSelection(-60, 0);
         doc->SelectRect(0, 0, 30, 200, S::kSelIntersect, 0, false);
         expect("off-canvas: Intersect drops the part outside", ext(0, 50, 30, 120));
         box();
         doc->ShiftSelection(-200, 0);
         const bool gone = !doc->HasSelection();
         doc->ShiftSelection(200, 0);
         expect("off-canvas: moved wholly off and back, it returns", gone && ext(10, 50, 110, 120));
         doc->ShiftSelection(-60, 0);
         doc->Deselect();
         doc->ShiftSelection(60, 0);
         expect("off-canvas: Deselect forgets the part outside", !doc->HasSelection());
         doc->Commit();
      }
      // Bug 8: Patch in Destination mode ("selection is source") moves the marquee with the pixels.
      {
         const int p = doc->AddPaintLayer();
         doc->SelectRect(0, 0, (float)W, (float)H, Scene2DNode::kSelNew, 0, false);
         doc->FillPixels(p, green, 1.0f);
         doc->SelectRect(100, 100, 150, 150, Scene2DNode::kSelNew, 0, false);
         doc->FillPixels(p, red, 1.0f);
         doc->Commit();
         const bool keepSrc = sPatchSrc, keepClear = sPatchClear;
         sPatchSrc = true;
         sPatchClear = false;
         const bool ok = PatchApply(doc, p, 100.0f, 0.0f);
         expect("parity: patch destination mode moves the marquee (200..250)", ok && doc->SelectionBounds(lo, hi) && about(lo[0], 200) && about(hi[0], 250));
         sPatchSrc = false;
         doc->SelectRect(100, 100, 150, 150, Scene2DNode::kSelNew, 0, false);
         const bool ok2 = PatchApply(doc, p, 100.0f, 0.0f);
         expect("parity: patch source mode keeps the marquee", ok2 && doc->SelectionBounds(lo, hi) && about(lo[0], 100));
         sPatchSrc = keepSrc;
         sPatchClear = keepClear;
         doc->Deselect();
         doc->RemoveLayer(p);
         doc->Commit();
      }
      // ai-tools 1.5-1.6 maths, on made-up pixels: Color Range rules and the Select and Mask edge sliders.
      {
         namespace SM = SelectMaths;
         auto pic = [](std::initializer_list<std::array<int, 3>> cols) {
            std::vector<uint8_t> px;
            for (const auto& c : cols)
               for (const int v : { c[0], c[1], c[2], 255 }) // not insert(): gcc 13 -Wstringop-overflow false positive
                  px.push_back((uint8_t)v);
            return px;
         };
         auto sample = [](int r, int g, int b, float x, bool sub) {
            SM::Sample k;
            k.rgb[0] = r / 255.0f, k.rgb[1] = g / 255.0f, k.rgb[2] = b / 255.0f;
            k.x = x + 0.5f, k.y = 0.5f, k.subtract = sub;
            return k;
         };
         std::vector<uint8_t> m;
         SM::RangeParams rp;
         const std::vector<uint8_t> row = pic({ { 200, 0, 0 }, { 201, 0, 0 }, { 0, 200, 0 }, { 0, 0, 200 } });
         rp.fuzziness = 0.0f;
         SM::ColorRange(row.data(), 4, 1, { sample(200, 0, 0, 0, false) }, rp, m);
         expect("ai: color range fuzziness zero takes the exact colour only", m[0] == 255 && m[1] == 0 && m[2] == 0);
         rp.fuzziness = 40.0f;
         SM::ColorRange(row.data(), 4, 1, { sample(200, 0, 0, 0, false), sample(200, 0, 0, 0, true) }, rp, m);
         const bool cut = m[0] == 0;
         SM::ColorRange(row.data(), 4, 1, { sample(200, 0, 0, 0, false), sample(200, 0, 0, 0, true), sample(200, 0, 0, 0, false) }, rp, m);
         expect("ai: color range subtract follows the click order", cut && m[0] == 255);
         SM::ColorRange(row.data(), 4, 1, { sample(200, 0, 0, 0, false), sample(0, 0, 200, 3, false) }, rp, m);
         expect("ai: color range takes several samples", m[0] == 255 && m[3] == 255 && m[2] == 0);
         const std::vector<uint8_t> ramp = pic({ { 200, 0, 0 }, { 200, 30, 30 }, { 200, 60, 60 }, { 200, 120, 120 } });
         SM::ColorRange(ramp.data(), 4, 1, { sample(200, 0, 0, 0, false) }, rp, m);
         expect("ai: color range falls off with colour distance", m[0] == 255 && m[1] > m[2] && m[2] >= m[3] && m[1] < 255 && m[3] < 128);
         std::vector<uint8_t> wide(64 * 4, 0);
         for (int x = 0; x < 64; x++)
            wide[x * 4] = 200, wide[x * 4 + 3] = 255;
         rp.localized = true;
         rp.localRange = 10.0f;
         SM::ColorRange(wide.data(), 64, 1, { sample(200, 0, 0, 0, false) }, rp, m);
         expect("ai: localized color range reaches only near its sample", m[0] == 255 && m[63] == 0);
         rp = SM::RangeParams();
         auto w = [&](SM::Range r, int R, int G, int B) {
            const float c[3] = { R / 255.0f, G / 255.0f, B / 255.0f };
            return SM::RangeWeight(r, c, rp);
         };
         expect("ai: hue families take their own colours", w(SM::Range::Reds, 220, 20, 20) > 0.95f && w(SM::Range::Reds, 20, 220, 20) < 0.05f &&
                                                           w(SM::Range::Blues, 20, 20, 220) > 0.95f && w(SM::Range::Greens, 20, 220, 20) > 0.95f &&
                                                           w(SM::Range::Yellows, 220, 220, 20) > 0.95f && w(SM::Range::Reds, 128, 128, 128) < 0.05f);
         expect("ai: hue families weigh dull colours less", w(SM::Range::Reds, 160, 120, 120) < w(SM::Range::Reds, 220, 20, 20));
         expect("ai: tonal ranges split by lightness", w(SM::Range::Highlights, 250, 250, 250) > 0.95f && w(SM::Range::Highlights, 10, 10, 10) < 0.05f &&
                                                       w(SM::Range::Shadows, 10, 10, 10) > 0.95f && w(SM::Range::Midtones, 128, 128, 128) > 0.95f &&
                                                       w(SM::Range::Midtones, 250, 250, 250) < 0.05f);
         expect("ai: skin tones take skin, not cream or white", w(SM::Range::Skin, 224, 172, 140) > 0.8f && w(SM::Range::Skin, 255, 253, 208) < 0.05f &&
                                                                w(SM::Range::Skin, 255, 255, 255) < 0.05f);
         // Shift Edge and Contrast on a soft ramp.
         std::vector<uint8_t> soft(32);
         for (int x = 0; x < 32; x++)
            soft[x] = (uint8_t)std::lround(x * 255.0 / 31.0);
         std::vector<uint8_t> out = soft, hard = soft;
         SM::AdjustEdge(out, 32, 1, 0, 0, 0, 50.0f);
         SM::AdjustEdge(hard, 32, 1, 0, 0, 80.0f, 0);
         expect("ai: shift edge moves a soft edge out and contrast hardens it", out[16] > soft[16] + 40 && hard[24] == 255 && hard[7] == 0 && soft[24] < 255);
         std::vector<uint8_t> all(64 * 64, 255), keep;
         std::vector<uint8_t> grey(64 * 64 * 4, 128);
         keep = all;
         SM::Refine(grey.data(), keep, 64, 64, { 20.0f, true, 30.0f, 0, 0, 0 });
         expect("ai: refine keeps a solid selection whole", keep == all);
         // Decontaminate: a dark fringe in the soft edge takes the subject's colour.
         std::vector<uint8_t> fr(16 * 4), fm(16);
         for (int x = 0; x < 16; x++)
         {
            const bool subj = x < 8;
            fm[x] = subj ? 255 : x == 8 ? 128 : 0;
            const int v = subj ? 220 : 20;
            fr[x * 4] = (uint8_t)v, fr[x * 4 + 1] = (uint8_t)(subj ? 40 : 20), fr[x * 4 + 2] = (uint8_t)(subj ? 40 : 20), fr[x * 4 + 3] = 255;
         }
         SM::Decontaminate(fr.data(), fm, 16, 1, 1.0f);
         expect("ai: decontaminate pulls a dark fringe to the subject colour", fr[8 * 4] > 150 && fr[0] == 220 && fr[12 * 4] == 20);
      }
      // ai-tools 1.5-1.6: Select and Mask and Color Range on a red square (100..200) over green.
      {
         namespace SM = SelectMaths;
         const int p = doc->AddPaintLayer();
         doc->SelectRect(0, 0, (float)W, (float)H, Scene2DNode::kSelNew, 0, false);
         doc->FillPixels(p, green, 1.0f);
         doc->SelectRect(100, 100, 200, 200, Scene2DNode::kSelNew, 0, false);
         doc->FillPixels(p, red, 1.0f);
         doc->Commit();
         doc->SelectRect(92, 92, 208, 208, Scene2DNode::kSelNew, 0, false);
         SM::RefineParams rp;
         rp.radius = 20.0f;
         const bool began = doc->LiveSelBegin(false, p);
         doc->RefinePreview(rp);
         expect("ai: refine edge snaps a rough box to the square", began && doc->SelectionAt(150, 150) > 0.95f &&
                                                                   doc->SelectionAt(95, 150) < 0.2f && doc->SelectionAt(105, 150) > 0.8f);
         doc->LiveSelEnd(false);
         expect("ai: cancelling select and mask puts the selection back", doc->SelectionAt(95, 150) > 0.95f);
         SM::Sample k;
         std::copy(red, red + 3, k.rgb);
         k.x = k.y = 150.0f;
         SM::RangeParams cr;
         doc->Deselect();
         doc->SelectColorRange({ k }, cr, false, Scene2DNode::kSelNew, false, p);
         expect("ai: color range takes the sampled colour", doc->SelectionAt(150, 150) > 0.95f && doc->SelectionAt(50, 50) < 0.05f);
         doc->SelectRect(0, 0, 150, (float)H, Scene2DNode::kSelNew, 0, false);
         doc->SelectColorRange({ k }, cr, false, Scene2DNode::kSelNew, false, p);
         expect("ai: color range inside a selection looks only there", doc->SelectionAt(125, 150) > 0.95f && doc->SelectionAt(175, 150) < 0.05f);
         cr.range = SM::Range::Reds;
         doc->Deselect();
         doc->SelectColorRange({}, cr, false, Scene2DNode::kSelNew, false, p);
         expect("ai: the Reds range takes red, not green", doc->SelectionAt(150, 150) > 0.95f && doc->SelectionAt(50, 50) < 0.05f);
         doc->Deselect();
         doc->SelectColorRange({}, cr, true, Scene2DNode::kSelNew, false, p);
         expect("ai: inverted range flips it", doc->SelectionAt(150, 150) < 0.05f && doc->SelectionAt(50, 50) > 0.95f);
         doc->SelectRect(0, 0, 150, (float)H, Scene2DNode::kSelNew, 0, false);
         doc->SelectColorRange({}, cr, true, Scene2DNode::kSelNew, false, p);
         expect("ai: inverted range stays inside the prior selection", doc->SelectionAt(50, 50) > 0.95f && doc->SelectionAt(125, 150) < 0.05f &&
                                                                       doc->SelectionAt(175, 50) < 0.05f);
         {
            // A new range keeps inside the selection; an Add sample reaches past it (PhotoCraft eyedropper rule).
            SM::RangeParams one;
            doc->SelectRect(0, 0, 150, (float)H, Scene2DNode::kSelNew, 0, false);
            doc->SelectColorRange({ k }, one, false, Scene2DNode::kSelAdd, false, p);
            expect("ai: color range add reaches past the selection", doc->SelectionAt(175, 150) > 0.95f &&
                                                                     doc->SelectionAt(50, 50) > 0.95f && doc->SelectionAt(175, 50) < 0.05f);
            // The preset ranges follow the same rule: a new one stays in the selection, an Add reaches the canvas.
            SM::RangeParams reds;
            reds.range = SM::Range::Reds;
            doc->SelectRect(0, 0, 150, (float)H, Scene2DNode::kSelNew, 0, false);
            doc->SelectColorRange({}, reds, false, Scene2DNode::kSelNew, false, p);
            const bool scoped = doc->SelectionAt(125, 150) > 0.95f && doc->SelectionAt(175, 150) < 0.05f;
            doc->SelectRect(0, 0, 50, (float)H, Scene2DNode::kSelNew, 0, false);
            doc->SelectColorRange({}, reds, false, Scene2DNode::kSelAdd, false, p);
            expect("ai: a preset range is scoped to the selection, an added one reaches the canvas",
                   scoped && doc->SelectionAt(175, 150) > 0.95f && doc->SelectionAt(25, 50) > 0.95f && doc->SelectionAt(75, 50) < 0.05f);
            SM::RangeParams greens;
            greens.range = SM::Range::Greens;
            doc->Deselect();
            doc->SelectColorRange({}, greens, false, Scene2DNode::kSelNew, false, p);
            expect("ai: the Greens range takes green, not red", doc->SelectionAt(50, 50) > 0.95f && doc->SelectionAt(150, 150) < 0.05f);
            // Sample All Layers reads the visible picture, not the empty layer on top.
            const int top = doc->AddPaintLayer();
            doc->Commit();
            doc->Deselect();
            doc->SelectColorRange({ k }, one, false, Scene2DNode::kSelNew, false, top);
            const float own = doc->SelectionAt(150, 150);
            doc->Deselect();
            static int rangeFrame = 7100000;   // Sample All Layers reads the drawn picture: draw it first
            doc->CookIfNeeded(++rangeFrame);
            doc->SelectColorRange({ k }, one, false, Scene2DNode::kSelNew, true, top);
            const float vis = doc->SelectionAt(150, 150);
            expect("ai: color range samples the visible layers, not the active one", own < 0.05f && vis > 0.95f &&
                                                                                     doc->SelectionAt(50, 50) < 0.05f);
            if (!(own < 0.05f && vis > 0.95f))
               fprintf(stderr, "PROBE range all layers: own %.2f vis %.2f\n", own, vis);
            doc->RemoveLayer(top);
            doc->Commit();
         }
         {
            // Object selection by a click, without the select pack (PhotoCraft object_selection_point rows).
            doc->Deselect();
            const bool patch = doc->SelectObjectPoint(150, 150, Scene2DNode::kSelNew, false, p);
            expect("ai: an object click on an opaque picture takes the colour patch", patch && doc->SelectionAt(150, 150) > 0.95f &&
                                                                                    doc->SelectionAt(50, 50) < 0.05f);
            const int top = doc->AddPaintLayer();
            doc->Commit();
            doc->Deselect();
            const bool none = doc->SelectObjectPoint(40, 40, Scene2DNode::kSelNew, false, top);
            expect("ai: an object click on an empty layer finds nothing and says so", !none && !doc->HasSelection());
            const float blue[3] = { 0, 0, 1 };
            doc->SelectRect(20, 20, 60, 60, Scene2DNode::kSelNew, 0, false);
            doc->FillPixels(top, red, 1.0f);
            doc->SelectRect(120, 20, 160, 60, Scene2DNode::kSelNew, 0, false);
            doc->FillPixels(top, blue, 1.0f);
            doc->Commit();
            doc->Deselect();
            const bool hit = doc->SelectObjectPoint(40, 40, Scene2DNode::kSelNew, false, top);
            expect("ai: an object click selects the shape under it, not its neighbour", hit && doc->SelectionAt(30, 30) > 0.95f &&
                                                                                     doc->SelectionAt(140, 40) < 0.05f && doc->SelectionAt(80, 40) < 0.05f);
            doc->SelectObjectPoint(140, 40, Scene2DNode::kSelAdd, false, top);
            const bool both = doc->SelectionAt(30, 30) > 0.95f && doc->SelectionAt(140, 40) > 0.95f;
            doc->SelectObjectPoint(40, 40, Scene2DNode::kSelSub, false, top);
            expect("ai: object clicks honour add and subtract", both && doc->SelectionAt(30, 30) < 0.05f && doc->SelectionAt(140, 40) > 0.95f);
            const bool clear = doc->SelectObjectPoint(90, 40, Scene2DNode::kSelNew, false, top);
            expect("ai: an object click on transparency selects nothing", !clear && !doc->HasSelection());
            {
               // A grey ramp on the clear layer is one object from either end; Sample All Layers finds it too once
               // the opaque layer under it is hidden; and a solid grey box stands out from a faint grey wash.
               const float g0[4] = { 0.1f, 0.1f, 0.1f, 1 }, g1[4] = { 0.9f, 0.9f, 0.9f, 1 };
               doc->SelectRect(20, 100, 180, 140, Scene2DNode::kSelNew, 0, false);
               doc->Gradient(top, 20, 120, 180, 120, g0, g1, 0);
               doc->Commit();
               doc->Deselect();
               const bool a = doc->SelectObjectPoint(25, 120, Scene2DNode::kSelNew, false, top) && doc->SelectionAt(175, 120) > 0.95f &&
                              doc->SelectionAt(100, 150) < 0.05f;
               doc->Deselect();
               const bool b = doc->SelectObjectPoint(175, 120, Scene2DNode::kSelNew, false, top) && doc->SelectionAt(25, 120) > 0.95f;
               expect("ai: a grey ramp on a clear layer is found from both ends", a && b);
               if (Scene2DNode::Layer* pl = doc->FindLayer(p))
               {
                  pl->visible = false;
                  doc->Commit();
                  static int rampFrame = 7200000;
                  doc->CookIfNeeded(++rampFrame);
                  doc->Deselect();
                  const bool c = doc->SelectObjectPoint(25, 120, Scene2DNode::kSelNew, true, top) && doc->SelectionAt(175, 120) > 0.95f &&
                                 doc->SelectionAt(100, 150) < 0.05f;
                  expect("ai: sampling all layers still finds the ramp", c);
                  if (Scene2DNode::Layer* pl2 = doc->FindLayer(p))
                     pl2->visible = true;
                  doc->Commit();
               }
               const int wash = doc->AddPaintLayer();
               const float grey[3] = { 0.5f, 0.5f, 0.5f };
               doc->SelectAll();
               doc->FillPixels(wash, grey, 0.3f);
               doc->SelectRect(60, 60, 100, 100, Scene2DNode::kSelNew, 0, false);
               doc->FillPixels(wash, grey, 1.0f);
               doc->Commit();
               doc->Deselect();
               const bool d = doc->SelectObjectPoint(80, 80, Scene2DNode::kSelNew, false, wash) && doc->SelectionAt(70, 70) > 0.95f &&
                              doc->SelectionAt(30, 30) < 0.05f;
               expect("ai: a solid grey box is found on a faint grey layer", d);
               // A soft disc: the click keeps its edge soft (Hard Edge off), the middle whole, the outside out.
               const int disc = doc->AddPaintLayer();
               const float discRed[3] = { 0.9f, 0.1f, 0.1f };
               doc->SelectEllipse(130, 20, 190, 80, Scene2DNode::kSelNew, 6.0f, true);
               doc->FillPixels(disc, discRed, 1.0f);
               doc->Commit();
               doc->Deselect();
               const bool e = doc->SelectObjectPoint(160, 50, Scene2DNode::kSelNew, false, disc);
               const float mid = doc->SelectionAt(160, 50), out = doc->SelectionAt(160, 95);
               float rim = 0;
               for (int x = 160; x < 200; ++x)
               {
                  const float v = doc->SelectionAt(x, 50);
                  if (v > 0.1f && v < 0.9f)
                     rim = v;
               }
               if (!(e && mid > 0.95f && out < 0.05f && rim > 0))
                  fprintf(stderr, "PROBE disc e=%d mid=%.2f out=%.2f rim=%.2f\n", e, mid, out, rim);
               expect("ai: an object click on a soft disc keeps its soft edge", e && mid > 0.95f && out < 0.05f && rim > 0);
               doc->RemoveLayer(disc);
               doc->Commit();
               // Select Subject: a centred disc on a plain ground is the subject, the ground is not; with the
               // selected layer read, and the composite when no pixel layer is picked.
               const int subj = doc->AddPaintLayer();
               const float ground[3] = { 0.85f, 0.85f, 0.8f };
               doc->SelectAll();
               doc->FillPixels(subj, ground, 1.0f);
               doc->SelectEllipse(W * 0.35f, H * 0.3f, W * 0.65f, H * 0.7f, Scene2DNode::kSelNew, 0, true);
               doc->FillPixels(subj, discRed, 1.0f);
               doc->Commit();
               doc->Deselect();
               auto subject = [&](bool all, int layer) {
                  doc->Deselect();
                  if (!doc->SelectSubject(Scene2DNode::kSelNew, all, layer))
                     return -1;
                  for (int i = 0; i < 300 && doc->AiSelectWaiting(); i++)
                  {
                     doc->AiSelectPoll();
                     std::this_thread::sleep_for(std::chrono::milliseconds(50));
                  }
                  doc->AiSelectPoll();
                  return doc->SelectionAt((int)(W * 0.5f), (int)(H * 0.5f)) > 0.9f && doc->SelectionAt(8, 8) < 0.1f ? 1 : 0;
               };
               const int own = subject(false, subj);
               static int subjFrame = 7300000;
               doc->CookIfNeeded(++subjFrame);
               const int comp = subject(false, 0);
               if (own != 1 || comp != 1)
                  fprintf(stderr, "PROBE select subject: own %d composite %d\n", own, comp);
               expect("ai: select subject takes the centred object, not the ground", own == 1);
               expect("ai: select subject reads the selected layer, else the composite", own == 1 && comp == 1);
               doc->RemoveLayer(subj);
               doc->Commit();
               doc->Deselect();
               doc->RemoveLayer(wash);
               doc->Commit();
            }
            doc->RemoveLayer(top);
            doc->Commit();
         }
         doc->SelectRect(100, 100, 200, 200, Scene2DNode::kSelNew, 4.0f, false);
         const int copy = doc->RefineOutput(2, p, 1.0f);
         const Scene2DNode::Layer* cl = copy != 0 ? doc->FindLayer(copy) : nullptr;
         expect("ai: select and mask output makes a masked copy", cl != nullptr && cl->HasPixelMask() && copy != p);
         if (copy != 0)
            doc->RemoveLayer(copy);
         // ai-tools 1.7 Depth Select on a made-up map: the top half near (0.9), the bottom half far (0.1).
         doc->Deselect();
         std::vector<float> dm((size_t)W * H);
         for (int y = 0; y < H; y++)
            std::fill(dm.begin() + (size_t)y * W, dm.begin() + (size_t)(y + 1) * W, y < H / 2 ? 0.9f : 0.1f);
         doc->LiveSelBegin(false, p);
         doc->SetLiveDepth(dm);
         expect("ai: depth map reads the right way up", std::fabs(doc->LiveDepthAt(10, 10) - 0.9f) < 1e-4f &&
                                                        std::fabs(doc->LiveDepthAt(10, (float)H - 10) - 0.1f) < 1e-4f);
         doc->DepthPreview(0.7f, 1.0f, 0.05f, false, Scene2DNode::kSelNew);
         doc->LiveSelEnd(true);
         expect("ai: depth select takes the near half only", doc->SelectionAt(10, 10) > 0.95f && doc->SelectionAt(10, (float)H - 10) < 0.05f);
         doc->LiveSelBegin(false, p);
         doc->SetLiveDepth(dm);
         doc->DepthPreview(0.7f, 1.0f, 0.05f, true, Scene2DNode::kSelNew);
         doc->LiveSelEnd(false);
         expect("ai: cancelled depth select keeps the old selection", doc->SelectionAt(10, 10) > 0.95f);
         doc->Deselect();
         doc->RemoveLayer(p);
         doc->Commit();
      }
      // ai-tools 1.6 Quick Select with edges: a red square (100..200) over green; a dab of radius 12 near its left
      // edge (it reaches 2.5 x the radius: 90..150 across).
      {
         const int p = doc->AddPaintLayer();
         doc->SelectRect(0, 0, W, H, Scene2DNode::kSelNew, 0, false);
         doc->FillPixels(p, green, 1.0f);
         doc->SelectRect(100, 100, 200, 200, Scene2DNode::kSelNew, 0, false);
         doc->FillPixels(p, red, 1.0f);
         doc->Deselect();
         doc->Commit();
         picture(doc);
         auto dab = [&](bool all, int on) {
            doc->Deselect();
            if (doc->QuickSelectBegin(all, on))
            {
               doc->QuickSelectDab(120, 150, 12, false);
               doc->QuickSelectEnd();
            }
         };
         auto grew = [&]() { return doc->SelectionAt(102, 150) > 0.9f && doc->SelectionAt(120, 176) > 0.9f && doc->SelectionAt(95, 150) < 0.1f; };
         dab(false, p);
         expect("ai: quick select grows to the square's edge and stops there", grew());
         doc->QuickSelectBegin(false, p);
         doc->QuickSelectDab(120, 150, 12, true);
         doc->QuickSelectEnd();
         expect("ai: quick select's subtract takes the region back out", doc->SelectionAt(120, 150) < 0.1f && doc->SelectionAt(102, 150) < 0.1f);
         const int g = doc->AddLayer(Kind::Group, 0, p).id;
         doc->Commit();
         dab(true, g);
         expect("parity: a group with sample all layers reads the composite", grew());
         dab(false, g);
         expect("parity: a group without sample all layers selects only the brush disc",
                doc->SelectionAt(120, 150) > 0.9f && doc->SelectionAt(102, 150) < 0.1f);
         Layer& adj = doc->AddLayer(Kind::Adjust, 0, p);
         adj.adjType = Scene2DNode::kAdjBrightness;
         adj.adjAmt = adj.adjTo = 0.0f;
         const int aid = adj.id;
         doc->Commit();
         picture(doc);
         dab(false, aid);
         expect("parity: an adjustment layer reads the composite", grew());
         const int v = doc->AddVectorLayer();
         doc->Commit();
         picture(doc);
         dab(false, v);
         expect("parity: an artboard or a frame still reads the composite", grew());
         doc->Deselect();
         for (int id : { v, aid, g, p })
            if (doc->FindLayer(id) != nullptr)
               doc->RemoveLayer(id);
         doc->Commit();
      }
      // ledger-gaps Block A: Grow / Similar. Columns 0..100 red, 100..200 purple (between red and blue), 200..300 blue,
      // 300..400 grey, 400..500 red again (not touching the first red).
      {
         const int p = doc->AddPaintLayer();
         const float red[3] = { 1, 0, 0 }, purple[3] = { 0.5f, 0, 0.5f }, blue[3] = { 0, 0, 1 }, grey[3] = { 0.5f, 0.5f, 0.5f };
         const float* cols[5] = { red, purple, blue, grey, red };
         for (int k = 0; k < 5; k++)
         {
            doc->SelectRect((float)k * 100, 0, (float)(k + 1) * 100, (float)H, Scene2DNode::kSelNew, 0, false);
            doc->FillPixels(p, cols[k], 1.0f);
         }
         doc->Deselect();
         doc->Commit();
         picture(doc);
         expect("parity: grow needs a selection", !doc->GrowSelection(false, 32, false, p));
         doc->SelectRect(20, 20, 40, 40, Scene2DNode::kSelNew, 0, false);
         doc->SelectRect(220, 20, 240, 40, Scene2DNode::kSelAdd, 0, false);
         doc->GrowSelection(false, 32, false, p);
         expect("parity: grow takes the touching pixels of each selected colour",
                doc->SelectionAt(50, 500) > 0.95f && doc->SelectionAt(250, 500) > 0.95f && doc->SelectionAt(450, 500) < 0.05f);
         expect("parity: grow and similar multi color does not select the intermediate hull",
                doc->SelectionAt(150, 500) < 0.05f && doc->SelectionAt(350, 500) < 0.05f);
         doc->SelectRect(20, 20, 40, 40, Scene2DNode::kSelNew, 0, false);
         doc->GrowSelection(true, 32, false, p);
         expect("parity: similar takes the matching colour everywhere", doc->SelectionAt(50, 500) > 0.95f && doc->SelectionAt(450, 500) > 0.95f &&
                                                                       doc->SelectionAt(150, 500) < 0.05f && doc->SelectionAt(250, 500) < 0.05f);
         doc->SelectRect(20, 20, 40, 40, Scene2DNode::kSelNew, 0, false);
         doc->GrowSelection(true, 255, false, p);
         expect("parity: similar at full tolerance takes every colour", doc->SelectionAt(150, 500) > 0.95f && doc->SelectionAt(350, 500) > 0.95f);
         // Focus Area: sharp 3 px checks on the left half, a slow wave on the right.
         {
            const int fw = 300, fh = 100;
            std::vector<uint8_t> f((size_t)fw * fh * 4);
            for (int y = 0; y < fh; y++)
               for (int x = 0; x < fw; x++)
               {
                  uint8_t* c = &f[((size_t)y * fw + x) * 4];
                  const int v = x < fw / 2 ? (((x / 3 + y / 3) & 1) != 0 ? 220 : 40) : (int)std::lround(128 + 60 * std::sin(x * 0.02));
                  c[0] = c[1] = c[2] = (uint8_t)v;
                  c[3] = 255;
               }
            std::vector<float> map;
            std::vector<uint8_t> sel;
            SelectMaths::FocusMap(f.data(), fw, fh, 0.1f, map);
            SelectMaths::FocusSelect(map, fw, fh, 0.5f, sel);
            int sharp = 0, soft = 0;
            for (int y = 0; y < fh; y++)
               for (int x = 0; x < fw; x++)
               {
                  sharp += x < fw / 2 - 10 && sel[(size_t)y * fw + x] >= 128;
                  soft += x > fw / 2 + 10 && sel[(size_t)y * fw + x] >= 128;
               }
            expect("parity: focus area command selects the sharp half, not the soft one", sharp > (fw / 2 - 10) * fh * 9 / 10 && soft == 0);
            SelectMaths::FocusSelect(map, fw, fh, 1.0f, sel);
            expect("parity: focus area's full range takes everything", std::all_of(sel.begin(), sel.end(), [](uint8_t v) { return v == 255; }));
         }
         doc->SelectRect(20, 20, 40, 40, Scene2DNode::kSelNew, 0, false);
         doc->LiveSelBegin(false, p);
         doc->FocusPreview(0.5f, 0.1f, false, Scene2DNode::kSelNew);
         doc->LiveSelEnd(false);
         expect("parity: a cancelled focus area keeps the old selection", doc->SelectionAt(30, 30) > 0.95f && doc->SelectionAt(60, 60) < 0.05f);
         doc->Deselect();
         doc->RemoveLayer(p);
         doc->Commit();
      }
      // ledger-gaps Block A: mask view, Apply Mask (soft and disabled), Invert on the targeted mask, Reveal Selection.
      {
         const float red[3] = { 1, 0, 0 };
         auto redLayer = [&]() {
            const int id = doc->AddPaintLayer();
            doc->SelectAll();
            doc->FillPixels(id, red, 1.0f);
            return id;
         };
         auto maskAt = [&](int id, int x, int y) {
            std::vector<uint8_t> m;
            return doc->MaskInDoc(id, m) ? (int)m[(size_t)((int)H - 1 - y) * (size_t)W + x] : -1;
         };
         const int p = redLayer();
         doc->SelectRect(0, 0, W / 2, H, Scene2DNode::kSelNew, 20.0f, false);   // a feathered edge down the middle
         doc->MaskFromSelection(p);
         doc->Deselect();
         doc->Commit();
         SelectOnly(p);
         const std::vector<uint8_t> before = picture(doc);
         ToggleMaskView(doc);
         expect("parity: backslash command toggles the overlay", sMaskView == p && doc->MaskViewTexture(p) != 0);
         expect("parity: a mask view never alters pixels", picture(doc) == before);
         ToggleMaskView(doc);
         expect("parity: backslash again turns the overlay off", sMaskView == 0);
         {
            // The view ends with its layer or mask: another layer made active, or the mask gone.
            ToggleMaskView(doc);
            const int other = doc->AddPaintLayer();
            SelectOnly(other);
            const bool endsWithLayer = MaskViewLayer(doc) == 0;
            doc->RemoveLayer(other);
            SelectOnly(p);
            const int q = redLayer();
            doc->SelectRect(0, 0, W / 2, H, Scene2DNode::kSelNew, 0, false);
            doc->MaskFromSelection(q);
            doc->Deselect();
            doc->Commit();
            SelectOnly(q);
            ToggleMaskView(doc);
            const bool shown = sMaskView == q;
            doc->RemovePixelMask(q);
            const bool endsWithMask = MaskViewLayer(doc) == 0;
            expect("parity: the mask view ends with its layer or mask", endsWithLayer && shown && endsWithMask);
            doc->RemoveLayer(q);
            doc->Commit();
            SelectOnly(p);
         }
         const int soft = maskAt(p, (int)W / 2, 100);
         // Apply: the alpha takes the mask as it shows, soft edge and all.
         const size_t u0 = gUndoStack.size();
         sPending.what = Pending::ApplyMask;
         RunPending(doc);
         std::vector<uint8_t> px;
         int pw = 0, ph = 0;
         doc->ReadPaint(p, px, pw, ph);
         auto alphaAt = [&](int x, int y) { return (int)px[((size_t)(ph - 1 - y) * pw + x) * 4 + 3]; };
         const Layer* pl = doc->FindLayer(p);
         expect("parity: applying a feathered mask preserves its soft composite",
                pl != nullptr && !pl->HasPixelMask() && soft > 20 && soft < 235 && std::abs(alphaAt((int)W / 2, 100) - soft) <= 1 &&
                alphaAt(10, 100) == 255 && alphaAt((int)W - 10, 100) == 0 && gUndoStack.size() == u0 + 1 &&
                gUndoStack.back().label == "Apply layer mask");
         // A disabled mask hides nothing, so applying it keeps every pixel.
         const int q = redLayer();
         doc->SelectRect(0, 0, W / 2, H, Scene2DNode::kSelNew, 0, false);
         doc->MaskFromSelection(q);
         doc->Deselect();
         doc->FindLayer(q)->pmaskOn = false;
         doc->Commit();
         doc->ApplyPixelMask(q);
         doc->ReadPaint(q, px, pw, ph);
         expect("parity: applying a disabled feathered mask does not hide pixels",
                !doc->FindLayer(q)->HasPixelMask() && alphaAt((int)W - 10, 100) == 255 && alphaAt(10, 100) == 255);
         // Reveal Selection makes the mask and drops the selection, so Invert on the mask flips all of it.
         const int r = redLayer();
         doc->SelectRect(0, 0, W / 2, H, Scene2DNode::kSelNew, 0, false);
         SelectOnly(r);
         sPending.what = Pending::MaskFromSel;
         RunPending(doc);
         expect("parity: reveal selection drops the selection so invert flips the whole mask (reveal)",
                !doc->HasSelection() && sEditMask && maskAt(r, 10, 100) == 255 && maskAt(r, (int)W - 10, 100) == 0);
         sPending.what = Pending::InvertMask;
         RunPending(doc);
         expect("parity: invert with the mask targeted inverts the mask", maskAt(r, 10, 100) == 0 && maskAt(r, (int)W - 10, 100) == 255 &&
                                                                          gUndoStack.back().label == "Invert mask");
         SelectOnly(r);
         ToggleMaskView(doc);
         SelectOnly(q);
         expect("parity: the view ends with its layer or mask (layer)", MaskViewLayer(doc) == 0);
         SelectOnly(r);
         ToggleMaskView(doc);
         doc->RemovePixelMask(r);
         expect("parity: the view ends with its layer or mask (mask)", MaskViewLayer(doc) == 0);
         sEditMask = sEditFxMask = false;
         for (int id : { r, q, p })
            doc->RemoveLayer(id);
         doc->Deselect();
         doc->Commit();
      }
      // Block A commands: mask From Transparency, Hide Selection, Mask All Objects, Select and Mask's Refine Edge
      // Brush (with object / subject edits and on a layer mask), Quick Selection's Enhance Edge.
      {
         const int Wi = (int)W, Hi = (int)H;
         const float red[3] = { 1, 0, 0 };
         auto maskAt = [&](int id, int x, int y) {
            std::vector<uint8_t> m;
            return doc->MaskInDoc(id, m) ? (int)m[(size_t)(Hi - 1 - y) * (size_t)Wi + x] : -1;
         };
         auto redLayer = [&]() {
            const int id = doc->AddPaintLayer();
            doc->SelectAll();
            doc->FillPixels(id, red, 1.0f);
            doc->Deselect();
            doc->Commit();
            return id;
         };
         {
            // From Transparency: a layer wider than the canvas, opaque only in the 30 px left of it and in the left
            // half; its alpha becomes the mask and its pixels opaque. Moved 40 px right, the strip that lay past
            // the edge shows, so the mask kept it.
            const int lw = Wi + 80;
            std::vector<uint8_t> rgba((size_t)lw * Hi * 4, 0);
            for (int y = 0; y < Hi; y++)
               for (int x = 0; x < lw; x++)
                  if (x < 30 || (x >= 40 && x < 40 + Wi / 2))
                  {
                     uint8_t* c = &rgba[((size_t)y * lw + x) * 4];
                     c[0] = 255;
                     c[3] = 255;
                  }
            const int t = doc->AddFileLayer(0, "Alpha", -40, 0, lw, Hi, rgba);
            doc->Commit();
            SelectOnly(t);
            const size_t u0 = gUndoStack.size();
            sPending.what = Pending::MaskFromAlpha;
            RunPending(doc);
            std::vector<uint8_t> px;
            int pw = 0, ph = 0;
            doc->ReadPaint(t, px, pw, ph);
            bool opaque = px.size() == (size_t)lw * Hi * 4;
            for (size_t i = 3; opaque && i < px.size(); i += 4)
               opaque = px[i] == 255;
            const bool masked = maskAt(t, 10, 100) == 255 && maskAt(t, Wi - 10, 100) == 0;
            if (Layer* tl = doc->FindLayer(t))
               tl->x += 40;
            doc->Commit();
            const bool kept = maskAt(t, 10, 100) == 255 && maskAt(t, 35, 100) == 0;
            if (!(opaque && masked && kept))
               fprintf(stderr, "PROBE from transparency: opaque %d masked %d kept %d (%d %d)\n", opaque, masked, kept, maskAt(t, 10, 100), maskAt(t, 35, 100));
            expect("parity: mask from transparency moves the alpha into the mask, past the canvas too",
                   opaque && masked && kept && gUndoStack.size() == u0 + 1 && gUndoStack.back().label == "Mask from transparency");
            doc->RemoveLayer(t);
            doc->Commit();
         }
         {
            // A layer 20 px past the right edge: Hide Selection with a feathered selection hides only the selection,
            // and applying that feathered mask keeps the off-canvas pixels it reveals (PhotoCraft
            // applying_a_feathered_mask_keeps_off_canvas_pixels_it_reveals).
            std::vector<uint8_t> rgba((size_t)Wi * Hi * 4, 0);
            for (size_t i = 0; i < (size_t)Wi * Hi; i++)
            {
               rgba[i * 4] = 255;
               rgba[i * 4 + 3] = 255;
            }
            const int t = doc->AddFileLayer(0, "Past the edge", 20, 0, Wi, Hi, rgba);
            doc->Commit();
            doc->SelectRect(30, 30, 60, 60, Scene2DNode::kSelNew, 2.0f, false);
            const bool hid = doc->MaskHideSelection(t);
            doc->Deselect();
            const int offMask = maskAt(t, 10, 100), holeMask = maskAt(t, 45, 45);
            const bool applied = doc->ApplyPixelMask(t);
            std::vector<uint8_t> px;
            int pw = 0, ph = 0;
            doc->ReadPaint(t, px, pw, ph);
            auto a = [&](int lx, int ly) { return pw > lx && ph > ly ? (int)px[((size_t)(ph - 1 - ly) * pw + lx) * 4 + 3] : -1; };
            fprintf(stderr, "PROBE feathered mask off canvas: hid %d applied %d mask %d hole %d alpha past edge %d hole %d\n", (int)hid,
                    (int)applied, offMask, holeMask, a(Wi - 5, 100), a(25, 45));
            expect("parity: applying a feathered mask keeps off-canvas pixels it reveals",
                   hid && applied && holeMask < 5 && a(Wi - 5, 100) == 255 && a(25, 45) < 5);
            doc->RemoveLayer(t);
            doc->Commit();
         }
         {
            // Hide Selection: every selected layer gets a mask hiding the selection, one undo step, no selection left.
            const int a = redLayer(), b = redLayer();
            doc->SelectRect(0, 0, W / 2, H, Scene2DNode::kSelNew, 0, false);
            sSel = { a, b };
            const size_t u0 = gUndoStack.size();
            sPending.what = Pending::HideSel;
            RunPending(doc);
            const bool both = maskAt(a, 10, 100) == 0 && maskAt(a, Wi - 10, 100) == 255 && maskAt(b, 10, 100) == 0 && maskAt(b, Wi - 10, 100) == 255;
            expect("parity: hide selection masks every selected layer in one step",
                   both && !doc->HasSelection() && gUndoStack.size() == u0 + 1 && gUndoStack.back().label == "Hide selection");
            doc->SelectRect(0, 0, W / 2, H, Scene2DNode::kSelNew, 0, false);
            expect("parity: hide selection needs a layer without a mask", !doc->MaskHideSelection(a));
            doc->Deselect();
            for (int id : { a, b })
               doc->RemoveLayer(id);
            doc->Commit();
            sEditMask = sEditFxMask = false;
         }
         {
            // Mask All Objects: the centred disc lands in the mask; the selection there before stays.
            const int subj = doc->AddPaintLayer();
            const float ground[3] = { 0.85f, 0.85f, 0.8f };
            doc->SelectAll();
            doc->FillPixels(subj, ground, 1.0f);
            doc->SelectEllipse(W * 0.35f, H * 0.3f, W * 0.65f, H * 0.7f, Scene2DNode::kSelNew, 0, true);
            doc->FillPixels(subj, red, 1.0f);
            doc->Commit();
            doc->SelectRect(0, 0, 20, 20, Scene2DNode::kSelNew, 0, false);
            SelectOnly(subj);
            sPending.what = Pending::MaskObjects;
            RunPending(doc);
            for (int i = 0; i < 300 && doc->AiSelectWaiting(); i++)
            {
               doc->AiSelectPoll();
               std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            doc->AiSelectPoll();
            const int mid = maskAt(subj, Wi / 2, Hi / 2), corner = maskAt(subj, Wi - 8, Hi - 8);
            const bool selKept = doc->SelectionAt(10, 10) > 0.95f && doc->SelectionAt(Wi / 2, Hi / 2) < 0.05f;
            if (!(mid > 230 && corner >= 0 && corner < 25 && selKept))
               fprintf(stderr, "PROBE mask all objects: mid %d corner %d sel %d\n", mid, corner, selKept);
            expect("parity: mask all objects masks the subject and keeps the selection", mid > 230 && corner >= 0 && corner < 25 && selKept);
            doc->Deselect();
            doc->RemoveLayer(subj);
            doc->Commit();
         }
         {
            // Refine Edge Brush: black left of x = W/2, white right; the selection stops 8 px into the white. A
            // stroke over the edge at y 100 pulls it back to the picture's edge there; far from the stroke it stays.
            const int e = doc->AddPaintLayer();
            const float black[3] = { 0, 0, 0 }, white[3] = { 1, 1, 1 };
            doc->SelectAll();
            doc->FillPixels(e, white, 1.0f);
            doc->SelectRect(0, 0, W / 2, H, Scene2DNode::kSelNew, 0, false);
            doc->FillPixels(e, black, 1.0f);
            doc->Commit();
            SelectOnly(e);
            const bool keepAll = sAllLayers;
            sAllLayers = false;
            sRefine = SelectMaths::RefineParams();
            sRefineOut = 0;
            sRefineDecon = false;
            const float edge = W / 2 + 8;
            doc->SelectRect(0, 0, edge, H, Scene2DNode::kSelNew, 0, false);
            LiveOpen(doc, 1);
            const bool open = sLiveDlg == 1;
            sRefineBrush = true;
            sRefineBrushSize = 40;
            ImVec2 stroke;
            stroke.x = W / 2 + 4;
            stroke.y = 100;
            RangeClick(doc, stroke, false, false);
            sOp = Op();
            LivePreview(doc);
            const float near = doc->SelectionAt(Wi / 2 + 5, 100), far = doc->SelectionAt(Wi / 2 + 5, 20), inside = doc->SelectionAt(Wi / 2 - 6, 100);
            if (!(open && near < 0.5f && far > 0.95f && inside > 0.5f))
               fprintf(stderr, "PROBE refine brush: open %d near %.2f far %.2f inside %.2f\n", open, near, far, inside);
            expect("parity: the refine edge brush redraws the edge where it strokes, nowhere else", open && near < 0.5f && far > 0.95f && inside > 0.5f);
            // Its edit reaches the output: Layer Mask.
            sRefineOut = 1;
            LiveClose(doc, true);
            const int mNear = maskAt(e, Wi / 2 + 5, 100), mFar = maskAt(e, Wi / 2 + 5, 20);
            expect("parity: the refine edge brush's edit reaches the layer mask output", mNear >= 0 && mNear < 128 && mFar > 240);
            sRefineOut = 0;
            sRefineBrush = false;
            doc->RemovePixelMask(e);
            doc->Deselect();
            // An object click and Select Subject inside Select and Mask add to the selection it refines.
            const int o = doc->AddPaintLayer();
            doc->SelectEllipse(W * 0.6f, H * 0.3f, W * 0.8f, H * 0.5f, Scene2DNode::kSelNew, 0, false);
            doc->FillPixels(o, red, 1.0f);
            doc->Commit();
            SelectOnly(o);
            doc->SelectRect(0, 0, 20, 20, Scene2DNode::kSelNew, 0, false);
            LiveOpen(doc, 1);
            doc->SelectObjectPoint(W * 0.7f, H * 0.4f, Scene2DNode::kSelNew, false, o);
            const bool changed = doc->LiveBaseChanged();
            LivePreview(doc);
            const bool both = doc->SelectionAt(10, 10) > 0.95f && doc->SelectionAt((int)(W * 0.7f), (int)(H * 0.4f)) > 0.95f;
            LiveClose(doc, true);
            const bool keptBoth = doc->SelectionAt(10, 10) > 0.95f && doc->SelectionAt((int)(W * 0.7f), (int)(H * 0.4f)) > 0.95f;
            if (!(changed && both && keptBoth))
               fprintf(stderr, "PROBE refine object: changed %d both %d kept %d\n", changed, both, keptBoth);
            expect("parity: an object click inside select and mask adds to what it refines", changed && both && keptBoth);
            doc->RemoveLayer(o);
            doc->Commit();
            // On a targeted layer mask with no selection, Select and Mask refines the mask and writes it back.
            doc->SelectRect(0, 0, W / 2, H, Scene2DNode::kSelNew, 0, false);
            doc->MaskFromSelection(e);
            doc->Deselect();
            doc->Commit();
            SelectOnly(e);
            sEditMask = true;
            LiveOpen(doc, 1);
            const bool onMask = sRefineMask == e && doc->SelectionAt(10, 100) > 0.95f;
            sRefine.feather = 8;
            LivePreview(doc);
            LiveClose(doc, true);
            const int softEdge = maskAt(e, Wi / 2 - 2, 100);
            const Layer* el = doc->FindLayer(e);
            if (!(onMask && softEdge > 20 && softEdge < 250 && !doc->HasSelection() && el != nullptr && el->pmaskOn))
               fprintf(stderr, "PROBE refine mask: on %d soft %d sel %d\n", onMask, softEdge, doc->HasSelection());
            expect("parity: select and mask refines a layer mask with no selection",
                   onMask && softEdge > 20 && softEdge < 250 && maskAt(e, 10, 100) > 240 && !doc->HasSelection() && el != nullptr && el->pmaskOn);
            sRefine = SelectMaths::RefineParams();
            sEditMask = false;
            sAllLayers = keepAll;
            // Quick Selection's Enhance Edge: subtracting from Select All, the hole's edge is refined (it differs
            // from the plain stroke's near the hole) and nothing far from it changes.
            auto hole = [&](bool enhance) {
               doc->SelectAll();
               doc->QuickSelectBegin(false, e);
               doc->QuickSelectDab(W / 2, 100, 12, true);
               doc->QuickSelectEnd(enhance ? 2.0f : 0.0f, 15.0f);
               std::vector<float> v;
               for (int y = 70; y < 130; y++)
                  for (int x = Wi / 2 - 30; x < Wi / 2 + 30; x++)
                     v.push_back(doc->SelectionAt(x, y));
               return v;
            };
            const std::vector<float> plain = hole(false), enh = hole(true);
            const bool holed = doc->SelectionAt(Wi / 2, 100) < 0.1f && doc->SelectionAt(10, 10) > 0.95f && doc->SelectionAt(Wi - 10, Hi - 10) > 0.95f;
            expect("parity: quick selection subtracts from select all, and enhance edge refines the hole's edge",
                   holed && plain != enh && plain.size() == enh.size());
            doc->Deselect();
            doc->RemoveLayer(e);
            doc->Commit();
         }
      }
      // Block B: Levels' and Curves' eyedroppers. A colour-cast layer under the adjustment; the pick reads the adjusted
      // picture (the layer below the adjustment, through it), the point is set from the colour before it, and the
      // picture then shows white, black or a neutral grey of the same luma. Survives the document text round trip.
      {
         auto expectS = [&](const std::string& what, bool pass) { expect(what.c_str(), pass); };
         auto castDoc = [&](const float c[3], int type) {
            const int base = doc->AddPaintLayer();
            doc->SelectAll();
            doc->FillPixels(base, c, 1.0f);
            doc->Deselect();
            doc->Commit();
            AddAdjust(doc, type);
            return std::make_pair(base, sSel.empty() ? 0 : sSel.back());
         };
         int pickFrame = 1 << 20;
         auto pickAt = [&](float out[3]) {
            doc->CookIfNeeded(++pickFrame);
            return doc->Pick(W * 0.5f, H * 0.5f, out, 3, 0);
         };
         // The pick reads the picture as the eyedropper does: before this point is set (Photoshop samples the
         // picture the adjustment is editing, not its own preview of the point).
         auto setPointFrom = [&](int adj, int point, float c[3]) {
            Layer* a = doc->FindLayer(adj);
            if (a == nullptr)
               return false;
            Scene2DNode::PointFromPick(a->adjType, a->adjAmt, a->levels, a->levelsCh, a->adjP, a->curve, a->curveCh, c, point);
            doc->Commit();
            return true;
         };
         auto setPoint = [&](int adj, int point) {
            float c[3];
            return pickAt(c) && setPointFrom(adj, point, c);
         };
         auto luma = [](const float c[3]) { return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; };
         auto neutral = [](const float c[3], float tol) {
            return std::fabs(c[0] - c[1]) <= tol && std::fabs(c[1] - c[2]) <= tol && std::fabs(c[0] - c[2]) <= tol;
         };
         auto drop = [&](std::pair<int, int> ids) {
            doc->RemoveLayer(ids.second);
            doc->RemoveLayer(ids.first);
            doc->Commit();
         };
         const float warm[3] = { 0.62f, 0.47f, 0.31f };
         for (int type : { Scene2DNode::kAdjLevels, Scene2DNode::kAdjCurves })
         {
            const char* nm = type == Scene2DNode::kAdjLevels ? "levels" : "curves";
            float before[3], after[3];
            auto ids = castDoc(warm, type);
            const bool w = pickAt(before) && setPointFrom(ids.second, 3, before) && pickAt(after);
            if (const Layer* a = doc->FindLayer(ids.second))
            {
               fprintf(stderr, "PROBE %s white: before %.3f %.3f %.3f after %.3f %.3f %.3f amt %.3f lin %d\n", nm, before[0], before[1], before[2],
                       after[0], after[1], after[2], a->adjAmt, (int)doc->Doc().linear);
               for (int ch = 0; ch < 3; ch++)
               {
                  fprintf(stderr, "PROBE   ch%d levels %.3f %.3f %.3f %.3f g %.3f curve", ch, a->levelsCh[ch][0], a->levelsCh[ch][1], a->levelsCh[ch][2],
                          a->levelsCh[ch][3], a->adjP.size() > 3 ? a->adjP[(size_t)ch] : -1.0f);
                  for (float v : a->curveCh[ch])
                     fprintf(stderr, " %.3f", v);
                  fprintf(stderr, "\n");
               }
            }
            expectS(std::string("parity: ") + nm + " white eyedropper makes the sample white",
                   w && after[0] > 0.97f && after[1] > 0.97f && after[2] > 0.97f);
            drop(ids);
            ids = castDoc(warm, type);
            const bool b = setPoint(ids.second, 1) && pickAt(after);
            expectS(std::string("parity: ") + nm + " black eyedropper makes the sample black",
                   b && after[0] < 0.03f && after[1] < 0.03f && after[2] < 0.03f);
            // Black then white on the same adjustment: the input references move, black stays below white.
            float lightSpot[3] = { 0.95f, 0.9f, 0.85f };
            const bool both = setPointFrom(ids.second, 3, lightSpot);
            const Layer* bl = doc->FindLayer(ids.second);
            bool ordered = bl != nullptr;
            if (ordered && type == Scene2DNode::kAdjLevels)
               for (int ch = 0; ch < 3; ch++)
                  ordered = ordered && bl->levelsCh[ch][0] < bl->levelsCh[ch][1];
            if (ordered && type == Scene2DNode::kAdjCurves)
               for (int ch = 0; ch < 3; ch++)
                  for (size_t i = 2; i + 1 < bl->curveCh[ch].size(); i += 2)
                     ordered = ordered && bl->curveCh[ch][i] > bl->curveCh[ch][i - 2] && bl->curveCh[ch][i + 1] >= bl->curveCh[ch][i - 1];
            expectS(std::string("parity: ") + nm + " black and white eyedroppers move the input references in order", both && ordered);
            drop(ids);
            // The grey point, from a dark and from a light cast: neutral, luma kept.
            const float dark[3] = { 0.26f, 0.18f, 0.11f }, light[3] = { 0.86f, 0.77f, 0.66f };
            for (const float* c : { dark, light })
            {
               ids = castDoc(c, type);
               const bool g = pickAt(before) && setPoint(ids.second, 2) && pickAt(after);
               if (!(g && neutral(after, 0.025f) && std::fabs(luma(after) - luma(before)) < 0.03f))
               {
                  fprintf(stderr, "PROBE %s grey: before %.3f %.3f %.3f after %.3f %.3f %.3f\n", nm, before[0], before[1], before[2], after[0], after[1], after[2]);
                  if (const Layer* a = doc->FindLayer(ids.second))
                     for (int ch = 0; ch < 3; ch++)
                     {
                        fprintf(stderr, "PROBE   ch%d curve", ch);
                        for (float v : a->curveCh[ch])
                           fprintf(stderr, " %.3f", v);
                        fprintf(stderr, "  master");
                        for (float v : a->curve)
                           fprintf(stderr, " %.3f", v);
                        fprintf(stderr, "\n");
                     }
               }
               expectS(std::string("parity: ") + nm + (c == dark ? " neutral grey keeps the luma of a dark cast" : " neutral grey keeps the luma of a light cast"),
                      g && neutral(after, 0.025f) && std::fabs(luma(after) - luma(before)) < 0.03f);
               drop(ids);
            }
            // Near black and near white grey samples: the points stay in range and in order, the text round-trips.
            const float nb[3] = { 0.02f, 0.015f, 0.01f }, nw[3] = { 0.985f, 0.975f, 0.96f };
            bool sane = true, trip = true;
            for (const float* c : { nb, nw })
            {
               ids = castDoc(c, type);
               sane = sane && setPoint(ids.second, 2) && pickAt(after);
               for (float v : after)
                  sane = sane && std::isfinite(v) && v >= 0.0f && v <= 1.0f;
               if (const Layer* a = doc->FindLayer(ids.second))
               {
                  for (int ch = 0; ch < 3; ch++)
                  {
                     if (type == Scene2DNode::kAdjLevels)   // Levels keeps a gamma per channel in adjP; Curves only a flag
                        sane = sane && a->adjP.size() >= 3 && std::isfinite(a->adjP[(size_t)ch]);
                     for (size_t i = 2; i < a->curveCh[ch].size(); i += 2)
                        sane = sane && a->curveCh[ch][i] > a->curveCh[ch][i - 2];
                  }
                  const std::string t0 = doc->DocText();
                  doc->Commit();
                  trip = trip && doc->DocText() == t0;
               }
               drop(ids);
            }
            if (!sane)
               fprintf(stderr, "PROBE %s near: after %.3f %.3f %.3f\n", nm, after[0], after[1], after[2]);
            expectS(std::string("parity: ") + nm + " grey eyedropper handles near black and near white samples", sane);
            expectS(std::string("parity: ") + nm + " eyedropper points round-trip through the document text", trip);
         }
      }
      // Block B: the eyedroppers' refusals and fallbacks (PhotoCraft adjust_params tests). A black / white pick past
      // the room the curve keeps makes a plateau with every point kept; a grey pick between two tight points makes a
      // plateau between them; bad samples and points are refused; Curves picks drive a destructive Apply; a layer pick
      // reads the picture below the layer, so a second click keeps the curve.
      {
         using SN = Scene2DNode;
         float lv[4] = { 0, 1, 0, 1 }, lvCh[3][4] = { { 0, 1, 0, 1 }, { 0, 1, 0, 1 }, { 0, 1, 0, 1 } };
         const float k = 1.0f / 255.0f;
         auto five = [&]() { return std::vector<float>{ 0, 0, 64 * k, 50 * k, 128 * k, 100 * k, 192 * k, 200 * k, 1, 1 }; };
         bool endOk = true;
         for (int pass = 0; pass < 2; pass++)
         {
            const bool black = pass == 0;
            const float v = black ? 0.995f : 0.005f, smp[3] = { v, v, v };
            std::vector<float> adjP = SN::AdjParamDefault(SN::kAdjCurves), master = five();
            std::vector<float> ch[3] = { five(), five(), five() };
            endOk = endOk && SN::PointFromPick(SN::kAdjCurves, 1.0f, lv, lvCh, adjP, master, ch, smp, black ? 1 : 3);
            const std::vector<float> ref = five();
            for (const std::vector<float>& c : ch)
            {
               bool kept = c.size() == ref.size();
               for (size_t i = 0; kept && i < c.size(); i += 2)
                  kept = std::fabs(c[i] - ref[i]) < 1e-5f;
               const bool plateau = kept && (black ? c[7] == 0.0f && c[9] == 0.0f : c[1] == 1.0f && c[3] == 1.0f);
               if (!plateau)
               {
                  fprintf(stderr, "PROBE end fallback %s:", black ? "black" : "white");
                  for (float f : c)
                     fprintf(stderr, " %.3f", f);
                  fprintf(stderr, "\n");
               }
               endOk = endOk && plateau;
            }
            endOk = endOk && master == ref;
         }
         expect("parity: endpoint eyedroppers fall back when serialization collapses curve points", endOk);
         {
            const std::vector<float> tight = { 0, 0, 100 * k, 100 * k, 100.51f * k, 100 * k, 1, 1 };
            std::vector<float> adjP = SN::AdjParamDefault(SN::kAdjCurves), master = { 0, 0, 1, 1 };
            std::vector<float> ch[3] = { tight, tight, tight };
            const float raw[3] = { 100.25f * k, 100.1f * k, 100.4f * k };
            const float shown[3] = { 100 * k, 100 * k, 100 * k };   // the flat pair shows every raw sample at 100
            const float target = 0.2126f * raw[0] + 0.7152f * raw[1] + 0.0722f * raw[2];
            bool ok = SN::PointFromPick(SN::kAdjCurves, 1.0f, lv, lvCh, adjP, master, ch, shown, 2);
            for (const std::vector<float>& c : ch)
            {
               const bool kept = c.size() == 8 && c[2] == tight[2] && c[4] == tight[4];
               ok = ok && kept && c[3] == c[5] && std::fabs(c[3] - target) < 0.001f;
               fprintf(stderr, "PROBE grey fallback: n %zu plateau %.5f %.5f target %.5f\n", c.size() / 2, c.size() > 5 ? c[3] : -1.0f,
                       c.size() > 5 ? c[5] : -1.0f, target);
            }
            expect("parity: gray point fallback keeps tightly spaced points round trip safe", ok);
         }
         {
            const float grey4[3] = { 0.4f, 0.4f, 0.4f }, nan3[3] = { std::nanf(""), 0, 0 };
            std::vector<float> adjP = SN::AdjParamDefault(SN::kAdjCurves), master = { 0, 0, 1, 1 };
            std::vector<float> ch[3] = { { 0, 0, 1, 1 }, { 0, 0, 1, 1 }, { 0, 0, 1, 1 } };
            adjP[0] = 1.0f;   // luma only, Photoshop's Grayscale curve
            const bool lumaBW = SN::PointFromPick(SN::kAdjCurves, 1.0f, lv, lvCh, adjP, master, ch, grey4, 1) &&
                                SN::PointFromPick(SN::kAdjCurves, 1.0f, lv, lvCh, adjP, master, ch, grey4, 3);
            const std::vector<float> before = master;
            const bool lumaGrey = SN::PointFromPick(SN::kAdjCurves, 1.0f, lv, lvCh, adjP, master, ch, grey4, 2);
            adjP[0] = 0.0f;
            const bool nanPick = SN::PointFromPick(SN::kAdjCurves, 1.0f, lv, lvCh, adjP, master, ch, nan3, 1);
            const bool badPoint = SN::PointFromPick(SN::kAdjCurves, 1.0f, lv, lvCh, adjP, master, ch, grey4, 0) ||
                                  SN::PointFromPick(SN::kAdjCurves, 1.0f, lv, lvCh, adjP, master, ch, grey4, 4);
            std::vector<float> hueP = SN::AdjParamDefault(SN::kAdjHue);
            const bool hue = SN::PointFromPick(SN::kAdjHue, 1.0f, lv, lvCh, hueP, master, ch, grey4, 3);
            expect("parity: curves eyedropper support is explicit and bad samples fail",
                   lumaBW && !lumaGrey && master == before && !nanPick && !badPoint && !hue);
         }
         int ef = 1 << 23;
         const float tan6[3] = { 0.6f, 0.5f, 0.4f };
         auto curvesOver = [&](int& base) {
            base = doc->AddPaintLayer();
            doc->SelectAll();
            doc->FillPixels(base, tan6, 1.0f);
            doc->Deselect();
            doc->Commit();
            AddAdjust(doc, SN::kAdjCurves);
            return sSel.empty() ? 0 : sSel.back();
         };
         auto pickAt = [&](float x, float y, float out[3]) {
            doc->CookIfNeeded(++ef);
            return doc->Pick(x, y, out, 1, 0);
         };
         auto pointFrom = [&](int adj, const float c[3], int point, bool isInput = false) {
            Layer* a = doc->FindLayer(adj);
            const bool ok = a != nullptr && SN::PointFromPick(a->adjType, a->adjAmt, a->levels, a->levelsCh, a->adjP, a->curve, a->curveCh, c, point, isInput);
            doc->Commit();
            return ok;
         };
         {
            int base = 0;
            const int adj = curvesOver(base);
            float c[3] = { -1, -1, -1 }, got[3] = { -1, -1, -1 };
            const bool white = pickAt(2.5f, 2.5f, c) && pointFrom(adj, c, 3) && ApplyAdjustmentBelow(doc, adj) && pickAt(2.5f, 2.5f, got) &&
                               got[0] > 0.99f && got[1] > 0.99f && got[2] > 0.99f;
            const int adj2 = (AddAdjust(doc, SN::kAdjCurves), sSel.empty() ? 0 : sSel.back());
            const float one[3] = { 1, 1, 1 };
            const bool black = pointFrom(adj2, one, 1) && ApplyAdjustmentBelow(doc, adj2) && pickAt(2.5f, 2.5f, got) && got[0] < 0.01f &&
                               got[1] < 0.01f && got[2] < 0.01f;
            float o[3];
            const bool outside = pickAt((float)W + 99, 1.5f, o) || pickAt(-1.0f, 1.5f, o);
            const int adj3 = (AddAdjust(doc, SN::kAdjCurves), sSel.empty() ? 0 : sSel.back());
            const float nan3[3] = { std::nanf(""), 0.5f, 0.5f }, half[3] = { 0.5f, 0.5f, 0.5f };
            const bool refused = !pointFrom(adj3, nan3, 1) && !pointFrom(adj3, half, 7);
            fprintf(stderr, "PROBE curves command: white %d black %d outside %d refused %d\n", (int)white, (int)black, (int)outside, (int)refused);
            expect("parity: curves eyedropper param drives the command", white && black && !outside && refused);
            doc->RemoveLayer(adj3);
            doc->RemoveLayer(base);
            doc->Commit();
         }
         {
            int base = 0;
            const int adj = curvesOver(base);
            const size_t steps = gUndoStack.size();
            float c[3] = { -1, -1, -1 }, got[3] = { -1, -1, -1 };
            PushUndoCheckpoint("Adjust from picture");
            bool ok = pickAt(2.5f, 2.5f, c) && pointFrom(adj, c, 3) && gUndoStack.size() == steps + 1 && pickAt(2.5f, 2.5f, got) &&
                      got[0] > 0.99f && got[1] > 0.99f && got[2] > 0.99f;
            std::vector<float> first[3];
            if (const Layer* a = doc->FindLayer(adj))
               for (int i = 0; i < 3; i++)
                  first[i] = a->curveCh[i];
            PushUndoCheckpoint("Adjust from picture");
            doc->CookIfNeeded(++ef);
            ok = ok && PickUnderAdj(doc, adj, 2.5f, 2.5f, c, 1) && pointFrom(adj, c, 3, true);
            if (const Layer* a = doc->FindLayer(adj))
               for (int i = 0; i < 3; i++)
               {
                  bool same = a->curveCh[i].size() == first[i].size();
                  for (size_t j = 0; same && j < first[i].size(); j++)
                     same = std::fabs(a->curveCh[i][j] - first[i][j]) < 2e-3f;
                  if (!same)
                     fprintf(stderr, "PROBE layer pick moved channel %d\n", i);
                  ok = ok && same;
               }
            ok = ok && undoBack() && undoBack() && gUndoStack.size() == steps;
            float o[3];
            const bool outside = pickAt((float)W + 99, 1.5f, o);
            AddAdjust(doc, SN::kAdjHue);
            const int hueId = sSel.empty() ? 0 : sSel.back();
            const float half[3] = { 0.5f, 0.5f, 0.5f };
            const bool hue = pointFrom(hueId, half, 3);
            expect("parity: layer eyedropper samples below the curves layer", ok && !outside && !hue);
            doc->RemoveLayer(hueId);
            doc->RemoveLayer(adj);
            doc->RemoveLayer(base);
            doc->Commit();
         }
      }
      // Block B: the eyedropper's N by N box on real pixels (PhotoCraft sample_zoom_box_tests): black with one white
      // pixel; at 100 % a 3 by 3 is 4 x 4 (x-1..x+2) and reads 16, a 5 by 5 is 6 x 6 (x-2..x+3) and reads 7.
      {
         const int cx = W / 2, cy = H / 2;
         const float black[3] = { 0, 0, 0 }, white[3] = { 1, 1, 1 };
         const int pl = doc->AddPaintLayer();
         doc->SelectAll();
         doc->FillPixels(pl, black, 1.0f);
         doc->SelectRect((float)cx, (float)cy, (float)cx + 1, (float)cy + 1, Scene2DNode::kSelNew, 0, false);
         doc->FillPixels(pl, white, 1.0f);
         doc->Deselect();
         doc->Commit();
         doc->CookIfNeeded(1 << 24);
         bool ok = true;
         auto read = [&](int x, int y, int size) {
            float c[3] = { -1, -1, -1 };
            doc->Pick(x + 0.5f, y + 0.5f, c, size, 0, 1.0f);
            return (int)std::lround(c[0] * 255.0f);
         };
         for (int d = -3; d <= 2; d++)
         {
            const int want = d >= -2 && d <= 1 ? 16 : 0;
            const int gx = read(cx + d, cy, 3), gy = read(cx, cy + d, 3);
            if (gx != want || gy != want)
               fprintf(stderr, "PROBE pick box 3: d %d got %d %d want %d\n", d, gx, gy, want);
            ok = ok && gx == want && gy == want;
         }
         for (int d = -4; d <= 3; d++)
         {
            const int want = d >= -3 && d <= 2 ? 7 : 0;
            const int g = read(cx + d, cy, 5);
            if (g != want)
               fprintf(stderr, "PROBE pick box 5: d %d got %d want %d\n", d, g, want);
            ok = ok && g == want;
         }
         expect("parity: the probe at 100 percent reads 16 for 3 by 3 and 7 for 5 by 5", ok);
         doc->RemoveLayer(pl);
         doc->Commit();
      }
      // Block B: the gradient's interpolation method (PhotoCraft gradient_alpha_method_tests and
      // paint_gradient_sample_tests): without one the ramp is straight; Smooth at 100 % follows Photoshop's measured
      // black-to-white curve every tenth and keeps an opaque gradient opaque; the unmeasured methods and Smooth at 50 %
      // keep the straight opacity.
      {
         const float x0 = std::floor(W * 0.125f), L = std::floor(W * 0.075f) * 10.0f, gy = std::floor(H * 0.5f);
         auto draw = [&](const float* a, const float* b, int method, float smooth, std::vector<uint8_t>& px, int& pw) {
            const int pl = doc->AddPaintLayer();
            doc->Deselect();
            int ph = 0;
            bool ok = doc->Gradient(pl, x0, gy, x0 + L, gy, a, b, 1, 1.0f, 0, false, method, smooth) && doc->ReadPaint(pl, px, pw, ph) &&
                      pw > 0 && ph > (int)gy && px.size() >= (size_t)pw * ph * 4;
            if (ok)   // keep the middle row only (surface rows run bottom first)
               px = std::vector<uint8_t>(px.begin() + (size_t)(ph - 1 - (int)gy) * pw * 4, px.begin() + (size_t)(ph - (int)gy) * pw * 4);
            doc->RemoveLayer(pl);
            doc->Commit();
            return ok;
         };
         auto at = [&](const std::vector<uint8_t>& row, float x, int ch) { return (int)row[(size_t)std::floor(x) * 4 + ch]; };
         const float fg[4] = { 0.2f, 0.3f, 0.8f, 1.0f }, clear[4] = { 0.2f, 0.3f, 0.8f, 0.0f };
         std::vector<uint8_t> row;
         int pw = 0;
         bool straight = draw(fg, clear, 0, 1.0f, row, pw);
         const int want[3] = { 191, 128, 64 };
         for (int q = 1; q <= 3; q++)
            straight = straight && std::abs(at(row, x0 + L * q / 4.0f, 3) - want[q - 1]) <= 2;
         fprintf(stderr, "PROBE gradient straight: %d (alpha %d %d %d)\n", (int)straight, row.empty() ? -1 : at(row, x0 + L / 4, 3),
                 row.empty() ? -1 : at(row, x0 + L / 2, 3), row.empty() ? -1 : at(row, x0 + L * 0.75f, 3));
         expect("parity: without a method the ramp stays straight", straight);
         bool kept = true;
         const std::pair<int, float> others[] = { { 2, 1.0f }, { 3, 1.0f }, { 4, 1.0f }, { 1, 0.5f } };
         for (const auto& m : others)
         {
            std::vector<uint8_t> r;
            bool ok = draw(fg, clear, m.first, m.second, r, pw);
            for (int q = 1; q <= 3; q++)
               ok = ok && std::abs(at(r, x0 + L * q / 4.0f, 3) - want[q - 1]) <= 1;
            if (!ok)
               fprintf(stderr, "PROBE gradient method %d smooth %.1f moved the opacity\n", m.first, m.second);
            kept = kept && ok;
         }
         expect("parity: unmeasured methods and smoothness keep todays ramp", kept);
         const float k0[4] = { 0, 0, 0, 1 }, k1[4] = { 1, 1, 1, 1 };
         std::vector<uint8_t> sm, st;
         bool opaque = draw(k0, k1, 1, 1.0f, sm, pw) && draw(k0, k1, 0, 1.0f, st, pw);
         bool differs = false;
         for (int x = (int)x0; opaque && x < (int)(x0 + L); x++)
         {
            opaque = opaque && at(sm, (float)x, 3) == 255;
            differs = differs || at(sm, (float)x, 0) != at(st, (float)x, 0);
         }
         expect("parity: opaque gradients paint the same with a method", opaque && differs);
         const int linear[11] = { 0, 2, 17, 42, 70, 99, 129, 162, 196, 228, 255 };
         bool tenths = !sm.empty();
         for (int i = 0; tenths && i <= 10; i++)
         {
            const int got = at(sm, std::min(x0 + L * i / 10.0f, (float)pw - 1), 0);
            if (std::abs(got - linear[i]) > 1)
               fprintf(stderr, "PROBE smooth tenth %d: got %d want %d\n", i, got, linear[i]);
            tenths = tenths && std::abs(got - linear[i]) <= 1;
         }
         expect("parity: linear values stay within one level", tenths);
      }
      // Block B: absolute Selective Colour against Photoshop 27.11 (PhotoCraft's measured table: range, cyan, grey,
      // Photoshop's red, within 1.5 levels).
      {
         struct M { int range; float cyan; int grey, want; };
         const M table[] = { { 7, 0.5f, 64, 32 }, { 7, 0.5f, 192, 129 }, { 7, -0.5f, 192, 223 }, { 7, -0.5f, 64, 128 },
                             { 6, -0.5f, 192, 224 }, { 6, -0.5f, 240, 253 }, { 8, 0.5f, 64, 32 }, { 8, 0.5f, 16, 2 } };
         bool all = true;
         int sc = 1 << 21;
         for (const M& m : table)
         {
            const float g = m.grey / 255.0f, grey[3] = { g, g, g };
            const int base = doc->AddPaintLayer();
            doc->SelectAll();
            doc->FillPixels(base, grey, 1.0f);
            doc->Deselect();
            doc->Commit();
            AddAdjust(doc, Scene2DNode::kAdjSelective);
            const int adj = sSel.empty() ? 0 : sSel.back();
            float out[3] = { -1, -1, -1 };
            if (Layer* a = doc->FindLayer(adj))
            {
               a->adjP = Scene2DNode::AdjParamDefault(Scene2DNode::kAdjSelective);
               a->adjP[36] = 0.0f;
               a->adjP[(size_t)m.range * 4] = m.cyan;
               doc->Commit();
               doc->CookIfNeeded(++sc);
               doc->Pick(W * 0.5f, H * 0.5f, out, 3, 0);
            }
            const float got = out[0] * 255.0f;
            if (std::fabs(got - m.want) > 1.5f)
            {
               all = false;
               fprintf(stderr, "PROBE selective abs: range %d cyan %.2f grey %d got %.1f want %d\n", m.range, m.cyan, m.grey, got, m.want);
            }
            doc->RemoveLayer(adj);
            doc->RemoveLayer(base);
            doc->Commit();
         }
         expect("parity: absolute selective colour matches Photoshop's measured table", all);
      }
      // Block B: Apply to Layer Below bakes an adjustment layer into the paint layer under it as one undo step; a
      // selection limits it; selective colour gives the same picture as a layer and baked.
      {
         int sc = 1 << 22;
         const float g = 0.25f, grey[3] = { g, g, g };
         auto bakeCase = [&](int type, bool sel, const float* fill, auto setUp, float px0[3], float px1[3], float live[3], bool& oneStep,
                             bool& gone, bool& back) {
            const int base = doc->AddPaintLayer();
            doc->SelectAll();
            doc->FillPixels(base, fill, 1.0f);
            doc->Deselect();
            doc->Commit();
            AddAdjust(doc, type);
            const int adj = sSel.empty() ? 0 : sSel.back();
            if (Layer* a = doc->FindLayer(adj))
               setUp(*a);
            doc->Commit();
            doc->CookIfNeeded(++sc);
            doc->Pick(W * 0.25f, H * 0.5f, live, 3, 0);
            if (sel)
            {
               doc->SelectRect(0, 0, W * 0.5f, (float)H, Scene2DNode::kSelNew, 0, false);
               doc->Commit();
            }
            const size_t u0 = gUndoStack.size();
            const bool ok = ApplyAdjustmentBelow(doc, adj);
            oneStep = ok && gUndoStack.size() == u0 + 1 && gUndoStack.back().label == "Apply adjustment";
            gone = doc->FindLayer(adj) == nullptr && doc->FindLayer(base) != nullptr;
            doc->Deselect();
            doc->Commit();
            doc->CookIfNeeded(++sc);
            doc->Pick(W * 0.25f, H * 0.5f, px0, 3, 0);
            doc->Pick(W * 0.75f, H * 0.5f, px1, 3, 0);
            float after[3] = { -1, -1, -1 };
            back = undoBack() && doc->FindLayer(adj) != nullptr;
            if (back)
            {
               doc->CookIfNeeded(++sc);
               doc->Pick(W * 0.25f, H * 0.5f, after, 3, 0);
               back = std::fabs(after[0] - live[0]) < 0.01f;
            }
            fprintf(stderr, "PROBE apply below type %d sel %d: ok %d step %d gone %d in %.3f out %.3f live %.3f back %d\n", type, (int)sel,
                    (int)ok, (int)oneStep, (int)gone, px0[0], px1[0], live[0], (int)back);
            doc->RemoveLayer(adj);
            doc->RemoveLayer(base);
            doc->Deselect();
            doc->Commit();
         };
         auto none = [](Layer&) {};
         float a0[3], a1[3], al[3], b0[3], b1[3], bl[3];
         bool s1 = false, g1 = false, k1 = false, s2 = false, g2 = false, k2 = false;
         bakeCase(Scene2DNode::kAdjInvert, false, grey, none, a0, a1, al, s1, g1, k1);
         bakeCase(Scene2DNode::kAdjBrightness, false, grey, [](Layer& a) { a.adjAmt = a.adjTo = 1.5f; }, b0, b1, bl, s2, g2, k2);
         const bool inv = std::fabs(a0[0] - 0.75f) < 0.02f && std::fabs(a1[0] - 0.75f) < 0.02f;
         const bool bright = std::fabs(b0[0] - bl[0]) < 0.02f && b0[0] > g + 0.02f;
         expect("parity: destructive adjustments all depths and modes one undo step", inv && bright && s1 && g1 && k1 && s2 && g2 && k2);
         float c0[3], c1[3], cl[3];
         bool s3 = false, g3 = false, k3 = false;
         bakeCase(Scene2DNode::kAdjInvert, true, grey, none, c0, c1, cl, s3, g3, k3);
         expect("parity: destructive adjustments respect selection",
                s3 && g3 && k3 && std::fabs(c0[0] - 0.75f) < 0.02f && std::fabs(c1[0] - g) < 0.02f);
         const float red[3] = { 0.9f, 0.1f, 0.1f };
         auto reds = [](Layer& a) {
            a.adjP = Scene2DNode::AdjParamDefault(Scene2DNode::kAdjSelective);
            a.adjP[36] = 0.0f;
            a.adjP[3] = 0.6f;   // reds: black +60%, absolute
         };
         float d0[3], d1[3], dl[3];
         bool s4 = false, g4 = false, k4 = false;
         bakeCase(Scene2DNode::kAdjSelective, false, red, reds, d0, d1, dl, s4, g4, k4);
         const bool darker = dl[0] < red[0] - 0.1f && std::fabs(d0[0] - dl[0]) < 0.02f && std::fabs(d0[1] - dl[1]) < 0.02f &&
                             std::fabs(d0[2] - dl[2]) < 0.02f;
         expect("parity: selective color layer and destructive", s4 && g4 && k4 && darker);
      }
      // Block B: Match Color (PhotoCraft tone.rs match_color). A bluish two-tone layer matched to a flat #e05010 picture
      // turns orange (red up, blue down); fade 100 changes nothing; an empty source fails; no source with no options is a
      // no-op; the menu path is one "Match Color" undo step.
      {
         const int ml = doc->AddPaintLayer();
         const float blueA[3] = { 0.2f, 0.3f, 0.8f }, blueB[3] = { 0.4f, 0.5f, 0.9f };
         doc->SelectRect(0, 0, W * 0.5f, (float)H, Scene2DNode::kSelNew, 0, false);
         doc->FillPixels(ml, blueA, 1.0f);
         doc->SelectRect(W * 0.5f, 0, W * 0.5f, (float)H, Scene2DNode::kSelNew, 0, false);
         doc->FillPixels(ml, blueB, 1.0f);
         doc->Deselect();
         doc->Commit();
         int mc = 1 << 23;
         auto at = [&](float fx, float out[3]) {
            doc->CookIfNeeded(++mc);
            doc->Pick(W * fx, H * 0.5f, out, 1, 0);
         };
         float before[3], same[3], after[3], self[3], neut[3];
         at(0.25f, before);
         std::vector<uint8_t> orange(16 * 16 * 4);
         for (size_t i = 0; i < 16 * 16; i++)
         {
            orange[i * 4 + 0] = 0xe0;
            orange[i * 4 + 1] = 0x50;
            orange[i * 4 + 2] = 0x10;
            orange[i * 4 + 3] = 255;
         }
         auto d = [](const float* a, const float* b) { return std::max({ std::fabs(a[0] - b[0]), std::fabs(a[1] - b[1]), std::fabs(a[2] - b[2]) }); };
         const bool faded = doc->MatchColor(ml, orange.data(), 16 * 16, 100.0f, 100.0f, 100.0f, false);
         at(0.25f, same);
         const bool noop = doc->MatchColor(ml, nullptr, 0);
         at(0.25f, self);
         std::string err;
         const bool empty = !doc->MatchColor(ml, orange.data(), 0, 100.0f, 100.0f, 0.0f, false, &err) && !err.empty();
         std::vector<uint8_t> clear(16 * 16 * 4, 0);
         const bool clearFails = !doc->MatchColor(ml, clear.data(), 16 * 16);
         const bool matched = doc->MatchColor(ml, orange.data(), 16 * 16);
         at(0.25f, after);
         const bool warm = after[0] > before[0] + 0.3f && after[2] < before[2] - 0.3f && std::fabs(after[0] - 0xe0 / 255.0f) < 0.06f;
         fprintf(stderr, "PROBE match color: before %.3f %.3f %.3f after %.3f %.3f %.3f fade %.4f self %.4f empty %d clear %d\n", before[0],
                 before[1], before[2], after[0], after[1], after[2], d(same, before), d(self, before), (int)empty, (int)clearFails);
         expect("parity: match color from another document",
                faded && d(same, before) < 2.0f / 255.0f && noop && d(self, before) < 2.0f / 255.0f && empty && clearFails && matched && warm);
         const size_t u0 = gUndoStack.size();
         const bool viaMenu = MatchColorFrom(doc, ml, nullptr, 0.0f, true);
         at(0.25f, neut);
         const bool neutral = viaMenu && gUndoStack.size() == u0 + 1 && gUndoStack.back().label == "Match Color" &&
                              std::fabs(neut[0] - neut[2]) < std::fabs(after[0] - after[2]);
         fprintf(stderr, "PROBE match color neutralize: %.3f %.3f %.3f step %d\n", neut[0], neut[1], neut[2], (int)neutral);
         expect("parity: match color neutralize is one undo step", neutral);
         doc->RemoveLayer(ml);
         doc->Commit();
      }
      // Block B: .3dl lookups and the folder list. A Lustre file whose Mesh line declares a 3-wide cube and 12-bit
      // output inverts (64,128,192) to Photoshop's (191,127,63); a 10-bit-shaper file with 12-bit codes reads its range
      // from the codes; the folder list keeps .cube / .3dl files by name, without hidden files or folders.
      {
         const std::string dir = AppPaths::TempDir() + "/v2d_lut_test";
         std::error_code ec;
         std::filesystem::remove_all(AppPaths::FsPath(dir), ec);
         AppPaths::EnsureDir(dir);
         std::string mesh = "3DMESH\nMesh 1 12\n0 512 1023\n";
         for (int r = 0; r < 3; ++r)
            for (int g = 0; g < 3; ++g)
               for (int b = 0; b < 3; ++b)
               {
                  const int c[3] = { r, g, b };
                  for (int k = 0; k < 3; ++k)
                     mesh += std::to_string((int)std::lround(4095.0 - 4095.0 * c[k] / 2.0)) + (k < 2 ? " " : "\n");
               }
         std::string plain = "0 1023\n";
         for (int r = 0; r < 2; ++r)
            for (int g = 0; g < 2; ++g)
               for (int b = 0; b < 2; ++b)
                  plain += std::to_string((1 - r) * 4095) + " " + std::to_string((1 - g) * 4095) + " " + std::to_string((1 - b) * 4095) + "\n";
         auto put = [&](const std::string& name, const std::string& text)
         {
            std::ofstream o(AppPaths::FsPath(dir + "/" + name));
            o << text;
         };
         put("inverse.3dl", mesh);
         put("Plain.3DL", plain);
         put("b.cube", "LUT_3D_SIZE 2\n0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n");
         put("notes.txt", "x");
         put(".hidden.cube", "x");
         std::filesystem::create_directory(AppPaths::FsPath(dir + "/sub.cube"), ec);
         int n = 0;
         std::vector<float> rgb;
         const bool plainOk = Scene2DNode::ReadCube(dir + "/Plain.3DL", n, rgb) && n == 2 && rgb.size() == 24 &&
                              std::fabs(rgb[0] - 1.0f) < 1e-4f && std::fabs(rgb[3 * 1 + 0]) < 1e-4f &&   // red fastest: node 1 is r=1
                              std::fabs(rgb[3 * 1 + 1] - 1.0f) < 1e-4f;
         if (!plainOk)
            fprintf(stderr, "PROBE 3dl plain: n %d size %zu first %.3f %.3f %.3f\n", n, rgb.size(), rgb.size() > 2 ? rgb[0] : -1.f,
                    rgb.size() > 4 ? rgb[3] : -1.f, rgb.size() > 4 ? rgb[4] : -1.f);
         expect("parity: a .3dl without a Mesh line reads its range from its codes", plainOk);
         float out[3] = { -1, -1, -1 };
         {
            const float c[3] = { 64 / 255.0f, 128 / 255.0f, 192 / 255.0f };
            const int base = doc->AddPaintLayer();
            doc->SelectAll();
            doc->FillPixels(base, c, 1.0f);
            doc->Deselect();
            doc->Commit();
            AddAdjust(doc, Scene2DNode::kAdjLookup);
            const int adj = sSel.empty() ? 0 : sSel.back();
            if (Layer* a = doc->FindLayer(adj))
            {
               a->adjFile = dir + "/inverse.3dl";
               doc->Commit();
               doc->CookIfNeeded(1 << 22);
               doc->Pick(W * 0.5f, H * 0.5f, out, 3, 0);
            }
            doc->RemoveLayer(adj);
            doc->RemoveLayer(base);
            doc->Commit();
         }
         const float want[3] = { 191, 127, 63 };
         bool meshOk = true;
         for (int k = 0; k < 3; ++k)
            meshOk = meshOk && std::fabs(out[k] * 255.0f - want[k]) <= 1.5f;
         if (!meshOk)
            fprintf(stderr, "PROBE 3dl mesh: got %.1f %.1f %.1f\n", out[0] * 255, out[1] * 255, out[2] * 255);
         expect("parity: a Lustre .3dl honours its Mesh header", meshOk);
         std::string names;
         for (const auto& [nm, file] : Scene2DNode::FolderLuts(dir))
            names += nm + ",";
         const bool listOk = names == "b.cube,inverse.3dl,Plain.3DL," && Scene2DNode::FolderLuts("").empty() &&
                             Scene2DNode::FolderLuts(dir + "/missing").empty();
         if (!listOk)
            fprintf(stderr, "PROBE lut folder: %s\n", names.c_str());
         expect("parity: the lookup folder lists LUT files by name", listOk);
         std::filesystem::remove_all(AppPaths::FsPath(dir), ec);
      }
      // Block A: Hue/Saturation's ranges (PhotoCraft doc/adjust.rs and compose tone tests, Photoshop's own render).
      {
         using S = Scene2DNode;
         const std::vector<float> def = S::AdjParamDefault(S::kAdjHue);
         const float* reds = &def[S::kHueRangeBase + 3];
         const float* blues = &def[S::kHueRangeBase + 4 * S::kHueRangeStride + 3];
         const float odd[4] = { 10, 10, 10, 10 };
         const float nan[4] = { NAN, NAN, NAN, NAN };
         const bool w = S::HueRangeWeight(reds, 0) == 1.0f && S::HueRangeWeight(reds, 350) == 1.0f &&
                        std::fabs(S::HueRangeWeight(reds, 30) - 0.5f) < 1e-5f && std::fabs(S::HueRangeWeight(reds, 330) - 0.5f) < 1e-5f &&
                        S::HueRangeWeight(reds, 60) == 0.0f && S::HueRangeWeight(reds, 180) == 0.0f && S::HueRangeWeight(blues, 240) == 1.0f &&
                        S::HueRangeWeight(blues, 120) == 0.0f && std::isfinite(S::HueRangeWeight(odd, 10)) &&
                        std::isfinite(S::HueRangeWeight(odd, 200)) && std::isfinite(S::HueRangeWeight(nan, 10));
         if (!w)
            fprintf(stderr, "PROBE hue weights: r0 %.3f r350 %.3f r30 %.3f r330 %.3f r60 %.3f b240 %.3f\n", S::HueRangeWeight(reds, 0),
                    S::HueRangeWeight(reds, 350), S::HueRangeWeight(reds, 30), S::HueRangeWeight(reds, 330), S::HueRangeWeight(reds, 60),
                    S::HueRangeWeight(blues, 240));
         expect("parity: hue range weights match Photoshop's default ranges", w);
         float b[4] = { 100, 90, 200, 150 };
         S::CanonicalHueBounds(b);
         const bool ordered = b[0] <= b[1] && b[1] <= b[2] && b[2] <= b[3] && b[3] - b[0] < 360.0f;
         if (!ordered)
            fprintf(stderr, "PROBE hue bounds: %.1f %.1f %.1f %.1f\n", b[0], b[1], b[2], b[3]);
         expect("parity: hue range sliders stay ordered", ordered);
         // Reds Lightness -11 (-57 4 82 175), Yellows +100 (12 45 75 105), Magentas +100 (-117 -50 39 104), master
         // Lightness +17: Photoshop renders three dull magentas as greys, and a grey moves by the master alone.
         struct R { int range; float light, b0, b1, b2, b3; };
         const R rs[3] = { { 0, -0.11f, -57, 4, 82, 175 }, { 1, 1.0f, 12, 45, 75, 105 }, { 5, 1.0f, -117, -50, 39, 104 } };
         struct M { int in[3], want[3]; };
         const M ms[4] = { { { 126, 97, 120 }, { 148, 148, 148 } }, { { 131, 103, 125 }, { 152, 152, 152 } },
                           { { 95, 69, 90 }, { 122, 122, 122 } }, { { 102, 102, 102 }, { 128, 128, 128 } } };
         bool all = true;
         // Photoshop's numbers are an 8-bit gamma document's: the default (linear, light above 1.0) takes the 32-bit path.
         const bool keepLinear = doc->Doc().linear, keepHead = doc->Doc().headroom;
         doc->Doc().linear = doc->Doc().headroom = false;
         for (const M& m : ms)
         {
            const float c[3] = { m.in[0] / 255.0f, m.in[1] / 255.0f, m.in[2] / 255.0f };
            const int base = doc->AddPaintLayer();
            doc->SelectAll();
            doc->FillPixels(base, c, 1.0f);
            doc->Deselect();
            doc->Commit();
            AddAdjust(doc, S::kAdjHue);
            const int adj = sSel.empty() ? 0 : sSel.back();
            float out[3] = { -1, -1, -1 };
            if (Layer* a = doc->FindLayer(adj))
            {
               a->adjAmt = a->adjTo = 0.0f;
               a->adjP = def;
               a->adjP[1] = 0.17f;
               for (const R& r : rs)
               {
                  float* q = &a->adjP[(size_t)(S::kHueRangeBase + r.range * S::kHueRangeStride)];
                  q[2] = r.light;
                  q[3] = r.b0; q[4] = r.b1; q[5] = r.b2; q[6] = r.b3;
               }
               doc->Commit();
               doc->CookIfNeeded((1 << 22) + 1 + (int)(&m - ms));
               doc->Pick(W * 0.5f, H * 0.5f, out, 3, 0);
            }
            for (int k = 0; k < 3; k++)
               if (std::fabs(out[k] * 255.0f - m.want[k]) > 2.0f)
                  all = false;
            if (!all)
               fprintf(stderr, "PROBE hue dull: in %d %d %d got %.1f %.1f %.1f want %d\n", m.in[0], m.in[1], m.in[2], out[0] * 255, out[1] * 255,
                       out[2] * 255, m.want[0]);
            doc->RemoveLayer(adj);
            doc->RemoveLayer(base);
            doc->Commit();
         }
         doc->Doc().linear = keepLinear;
         doc->Doc().headroom = keepHead;
         doc->Commit();
         expect("parity: hue ranges apply in full to dull colours (Photoshop's render)", all);
      }
      // Block B: Sample All Layers for Blur, Sharpen and Smudge. Red left, blue right on the layer below; the strokes
      // go on an empty layer above. With All layers they lay the picture's blur / smear there; without, nothing.
      {
         const float red[3] = { 1, 0, 0 }, blue[3] = { 0, 0, 1 };
         const int under = doc->AddPaintLayer();
         doc->SelectAll();
         doc->FillPixels(under, blue, 1.0f);
         doc->SelectRect(0, 0, W * 0.5f, H, Scene2DNode::kSelNew, 0, false);
         doc->FillPixels(under, red, 1.0f);
         doc->Deselect();
         doc->Commit();
         const int top = doc->AddPaintLayer();
         doc->Commit();
         int saFrame = 1 << 22;
         auto strokeOn = [&](int mode, bool all, float x0, float x1) {
            doc->CookIfNeeded(++saFrame);
            BrushEngine::Brush b;
            b.mode = mode;
            b.size = 24.0f;
            b.opacity = 1.0f;
            b.flow = 1.0f;
            b.sampleAll = all;
            if (!doc->BeginPaint(top, 0, b, x0, H * 0.5f, 1.0f))
               return false;
            for (int i = 1; i <= 12; i++)
               doc->PaintTo(x0 + (x1 - x0) * i / 12.0f, H * 0.5f, 1.0f);
            doc->EndPaint();
            doc->Commit();
            return true;
         };
         auto topAt = [&](float x, float y, uint8_t out[4]) {
            std::vector<uint8_t> px;
            int w = 0, h = 0;
            if (!doc->ReadPaint(top, px, w, h) || w <= 0 || h <= 0)
               return false;
            const int ix = std::clamp((int)x, 0, w - 1), iy = std::clamp(h - 1 - (int)y, 0, h - 1);
            std::copy_n(&px[((size_t)iy * w + ix) * 4], 4, out);
            return true;
         };
         auto clearTop = [&]() {
            doc->SelectAll();
            doc->ClearPixels(top);
            doc->Deselect();
            doc->Commit();
         };
         uint8_t p0[4] = {}, p1[4] = {};
         const float mx = W * 0.5f, my = H * 0.5f;
         for (int mode : { (int)BrushEngine::kBlur, (int)BrushEngine::kSharpen })
         {
            const char* nm = mode == BrushEngine::kBlur ? "blur" : "sharpen";
            const bool on = strokeOn(mode, true, mx - 20, mx + 20) && topAt(mx, my, p0);
            clearTop();
            const bool off = strokeOn(mode, false, mx - 20, mx + 20) && topAt(mx, my, p1);
            clearTop();
            if (!(on && off && p0[3] > 200 && p1[3] == 0))
               fprintf(stderr, "PROBE sample all %s: on %d %d %d %d off %d %d %d %d\n", nm, p0[0], p0[1], p0[2], p0[3], p1[0], p1[1], p1[2], p1[3]);
            expect(std::string("parity: sample all layers ") .append(nm).append(" works on an empty layer").c_str(),
                   on && off && p0[3] > 200 && p1[3] == 0 && (mode != BrushEngine::kBlur || (p0[0] > 30 && p0[2] > 30)));
         }
         const bool sm = strokeOn(BrushEngine::kSmudge, true, mx - 40, mx + 30) && topAt(mx + 26, my, p0);
         if (!(sm && p0[3] > 60 && p0[0] > p0[2]))
            fprintf(stderr, "PROBE sample all smudge: %d %d %d %d\n", p0[0], p0[1], p0[2], p0[3]);
         expect("parity: sample all layers smudge drags colour from below", sm && p0[3] > 60 && p0[0] > p0[2]);
         doc->RemoveLayer(top);
         doc->RemoveLayer(under);
         doc->Commit();
      }
      // ledger-gaps Block A: the painted filter mask. A red layer under an Invert effect shows cyan; black on its
      // filter mask brings the red back there. A layer mask hides the bottom band, so a copy can tell the two apart.
      {
         const float red[3] = { 1, 0, 0 };
         const int Wi = (int)W, Hi = (int)H;
         const int p = doc->AddPaintLayer();
         doc->SelectAll();
         doc->FillPixels(p, red, 1.0f);
         doc->SelectRect(0, 0, W, H - 60, Scene2DNode::kSelNew, 0, false);
         doc->MaskFromSelection(p);
         doc->Deselect();
         doc->FindLayer(p)->effects.push_back(NewNativeEffect(Scene2DNode::kAdjInvert));
         doc->Commit();
         SelectOnly(p);
         sEditMask = sEditFxMask = false;
         auto fmAt = [&](int x, int y) {
            std::vector<uint8_t> m;
            return doc->FilterMaskPixels(p, m) ? (int)m[(size_t)(Hi - 1 - y) * Wi + x] : -1;
         };
         auto isRed = [&](const std::vector<uint8_t>& px, int x, int y) {
            const uint8_t* c = &px[((size_t)(Hi - 1 - y) * Wi + x) * 4];
            return c[0] > 200 && c[1] < 60 && c[2] < 60;
         };
         auto isCyan = [&](const std::vector<uint8_t>& px, int x, int y) {
            const uint8_t* c = &px[((size_t)(Hi - 1 - y) * Wi + x) * 4];
            return c[0] < 60 && c[1] > 200 && c[2] > 200;
         };
         auto layerRed = [&](int x, int y) {
            std::vector<uint8_t> px;
            int pw = 0, ph = 0;
            if (!doc->ReadPaint(p, px, pw, ph) || x >= pw || y >= ph)
               return false;
            const uint8_t* c = &px[((size_t)(ph - 1 - y) * pw + x) * 4];
            return c[0] > 250 && c[1] < 5 && c[3] == 255;
         };
         size_t u0 = gUndoStack.size();
         sPending.what = Pending::AddFxMask;
         RunPending(doc);
         const std::vector<uint8_t> fx0 = picture(doc);
         expect("filter mask: added white, the brush targets it, one undo step",
                doc->FindLayer(p)->HasFilterMask() && sEditFxMask && !sEditMask && fmAt(200, 100) == 255 &&
                gUndoStack.size() == u0 + 1 && gUndoStack.back().label == "Add filter mask" && isCyan(fx0, 200, 100));
         int target = -1;
         expect("parity: a shown filter mask takes the paint", PaintTarget(doc, target, false) == p && target == 3);
         // A black stroke through the real canvas path.
         const int keepTool = sTool;
         float keepFg[3];
         std::copy(sFg, sFg + 3, keepFg);
         sTool = kBrush;
         BrushEngine::Brush& br = ToolBrush();
         const BrushEngine::Brush keepBrush = br;
         br.mode = 0;
         br.size = 40.0f;
         br.hardness = 1.0f;
         br.opacity = br.flow = 1.0f;
         br.pressureSize = br.pressureOpacity = false;
         br.lockAlpha = false;
         sFg[0] = sFg[1] = sFg[2] = 0.0f;
         sHaveLast = false;
         u0 = gUndoStack.size();
         const float sx0 = 100.0f, sy0 = 100.0f, sy1 = 200.0f;
         BeginStroke(doc, ImVec2(sx0, sy0), false);
         for (int i = 1; i <= 32; i++)
            doc->PaintTo(100.0f + 200.0f * i / 32.0f, 100.0f, 1.0f);
         EndStroke(doc);
         const std::vector<uint8_t> fx1 = picture(doc);
         expect("parity: painting the filter mask hides the filters there in one undo step",
                fmAt(200, 100) == 0 && fmAt(200, 300) == 255 && isRed(fx1, 200, 100) && isCyan(fx1, 200, 300) &&
                layerRed(200, 100) && gUndoStack.size() == u0 + 1);
         // Clear and Cut with the filter mask targeted act on the mask, never on the layer's colour pixels.
         doc->SelectRect(W - 300, 300, W - 100, 400, Scene2DNode::kSelNew, 0, false);
         const bool cleared = ClearOrFill(doc, 0);
         const std::vector<uint8_t> fx2 = picture(doc);
         doc->SelectRect(W - 300, 500, W - 100, 600, Scene2DNode::kSelNew, 0, false);
         sPending.what = Pending::Cut;
         RunPending(doc);
         expect("parity: a shown filter mask wins over color selection for cut and clear",
                cleared && fmAt(Wi - 200, 350) == 0 && layerRed(Wi - 200, 350) && isRed(fx2, Wi - 200, 350) && isCyan(fx2, Wi - 400, 350) &&
                fmAt(Wi - 200, 550) == 0 && layerRed(Wi - 200, 550) && sClip.size() == 1 && Active(doc) == doc->FindLayer(p));
         // Copy where the layer mask hides (the bottom band) but the filter mask is white: the clip is the white grey,
         // opaque, with no layer mask riding along.
         doc->SelectRect(W - 300, H - 40, W - 100, H - 10, Scene2DNode::kSelNew, 0, false);
         sPending.what = Pending::Copy;
         RunPending(doc);
         bool clipOk = sClip.size() == 1 && sClip[0].kind == Kind::Paint && !sClip[0].HasPixelMask() && !sClip[0].HasFilterMask();
         if (clipOk)
         {
            const std::vector<int> pasted = doc->PasteLayers(sClip, p, 0, 0);
            std::vector<uint8_t> px;
            int pw = 0, ph = 0;
            clipOk = pasted.size() == 1 && doc->ReadPaint(pasted[0], px, pw, ph) && pw == Wi && ph == Hi;
            if (clipOk)
            {
               const uint8_t* in = &px[((size_t)(ph - 1 - (Hi - 25)) * pw + (Wi - 200)) * 4];
               const uint8_t* out = &px[((size_t)(ph - 1 - 100) * pw + 200) * 4];
               clipOk = in[0] == 255 && in[3] == 255 && out[3] == 0;
            }
            for (int id : pasted)
               doc->RemoveLayer(id);
         }
         expect("parity: copying the filter mask never copies the layer mask", clipOk);
         // Blur: a hard edge in the mask goes soft.
         doc->SelectRect(0, 700, W / 2, H - 60, Scene2DNode::kSelNew, 0, false);
         doc->FillFilterMask(p, 0.0f);
         doc->Deselect();
         const int hard = fmAt(Wi / 2 + 2, 800);
         sFxMaskBlur = 8.0f;
         u0 = gUndoStack.size();
         sPending.what = Pending::BlurFxMask;
         RunPending(doc);
         const int soft = fmAt(Wi / 2 + 2, 800);
         expect("parity: blurring the filter mask feathers it", hard == 255 && soft > 20 && soft < 235 && fmAt(200, 800) == 0 &&
                                                               fmAt(Wi - 200, 800) == 255 && gUndoStack.size() == u0 + 1 &&
                                                               gUndoStack.back().label == "Blur filter mask");
         // A node layer (smart object) with the filter mask targeted: the brush paints the mask and the layer stays a
         // live node layer (no rasterised copy, no new layer); Duplicate still copies the whole layer with its mask.
         Layer& nl = doc->AddLayer(Kind::Node, 0, p);
         const int n = nl.id;
         nl.effects.push_back(NewNativeEffect(Scene2DNode::kAdjInvert));
         doc->Commit();
         SelectOnly(n);
         sPending.what = Pending::AddFxMask;
         RunPending(doc);
         const size_t layers0 = doc->Layers().size();
         sHaveLast = false;
         BeginStroke(doc, ImVec2(sx0, sy1), false);
         doc->PaintTo(300, 200, 1.0f);
         EndStroke(doc);
         std::vector<uint8_t> nm;
         const bool painted = doc->FilterMaskPixels(n, nm) && nm[(size_t)(Hi - 1 - 200) * Wi + 200] == 0;
         sPending.what = Pending::Duplicate;
         RunPending(doc);
         const Layer* dup = Active(doc);
         expect("parity: the filter mask target leaves the smart object commands alone",
                painted && doc->FindLayer(n) != nullptr && doc->FindLayer(n)->kind == Kind::Node && doc->Layers().size() == layers0 + 1 &&
                dup != nullptr && dup->id != n && dup->kind == Kind::Node && dup->HasFilterMask() && dup->fmtiles == doc->FindLayer(n)->fmtiles);
         // Saved and loaded with the document.
         const std::string text = doc->DocText();
         expect("filter mask: saved with the document", text.find("fmask " + std::to_string(p) + " ") != std::string::npos);
         sPending.what = Pending::RemoveFxMask;
         SelectOnly(p);
         RunPending(doc);
         expect("filter mask: delete removes it", !doc->FindLayer(p)->HasFilterMask() && !sEditFxMask);
         br = keepBrush;
         std::copy(keepFg, keepFg + 3, sFg);
         sTool = keepTool;
         sEditMask = sEditFxMask = false;
         for (int id : { dup != nullptr ? dup->id : 0, n, p })
            if (id != 0)
               doc->RemoveLayer(id);
         doc->Deselect();
         doc->Commit();
      }
      // Copy Merged with a selection keeps the selected area where it is (the render is top-down, the selection is
      // not): a selection near the top copies the top.
      {
         const float green[3] = { 0, 1, 0 };
         const int g = doc->AddPaintLayer();
         doc->SelectAll();
         doc->FillPixels(g, green, 1.0f);
         doc->SelectRect(0, 0, W, 100, Scene2DNode::kSelNew, 0, false);
         doc->Commit();
         const int m = MergedLayer(doc, { g }, true, 0);
         std::vector<uint8_t> px;
         int pw = 0, ph = 0;
         bool ok = m != 0 && doc->ReadPaint(m, px, pw, ph) && ph == (int)H;
         if (ok)
            ok = px[((size_t)(ph - 1 - 50) * pw + 10) * 4 + 3] == 255 && px[((size_t)(ph - 1 - ((int)H - 50)) * pw + 10) * 4 + 3] == 0;
         expect("copy merged with a selection keeps the selected area in place", ok);
         for (int id : { m, g })
            if (id != 0)
               doc->RemoveLayer(id);
         doc->Deselect();
         doc->Commit();
      }
      // Content-aware move (ledger-gaps section 13 Q1; PhotoCraft content_aware_move tests mirrored). The solve on a
      // 128 x 64 picture, top row first: a grey ramp with a blue 12 px object at (20, 26), selected (16, 22, 20, 20).
      {
         using CP = Scene2DNode::CamParams;
         const int cw = 128, ch = 64;
         auto ramp = [&](std::vector<uint8_t>& px) {
            px.assign((size_t)cw * ch * 4, 255);
            for (int y = 0; y < ch; y++)
               for (int x = 0; x < cw; x++)
                  px[((size_t)y * cw + x) * 4] = px[((size_t)y * cw + x) * 4 + 1] = px[((size_t)y * cw + x) * 4 + 2] = (uint8_t)(60 + x);
         };
         auto box = [&](std::vector<uint8_t>& m, int x0, int y0, int w, int h, uint8_t v) {
            for (int y = y0; y < y0 + h; y++)
               for (int x = x0; x < x0 + w; x++)
                  m[(size_t)y * cw + x] = v;
         };
         auto paint = [&](std::vector<uint8_t>& px, int x0, int y0, int w, int h, uint8_t r, uint8_t g, uint8_t b) {
            for (int y = y0; y < y0 + h; y++)
               for (int x = x0; x < x0 + w; x++)
               {
                  uint8_t* c = &px[((size_t)y * cw + x) * 4];
                  c[0] = r;
                  c[1] = g;
                  c[2] = b;
               }
         };
         auto blue = [&](const std::vector<uint8_t>& px, int x, int y) {
            const uint8_t* c = &px[((size_t)y * cw + x) * 4];
            return c[2] > 200 && c[0] < 40 && c[1] < 40;
         };
         auto allBlue = [&](const std::vector<uint8_t>& px, int x0, int y0, int x1, int y1) {
            for (int y = y0; y <= y1; y++)
               for (int x = x0; x <= x1; x++)
                  if (!blue(px, x, y))
                     return false;
            return true;
         };
         auto anyBlue = [&](const std::vector<uint8_t>& px, int x0, int y0, int x1, int y1) {
            for (int y = y0; y <= y1; y++)
               for (int x = x0; x <= x1; x++)
                  if (blue(px, x, y))
                     return true;
            return false;
         };
         std::vector<uint8_t> src, sel((size_t)cw * ch, 0), out, write, selOut;
         ramp(src);
         paint(src, 20, 26, 12, 12, 0, 0, 255);
         box(sel, 16, 22, 20, 20, 255);
         CP mv;
         mv.dx = 70;
         std::string e = Scene2DNode::ContentAwareSolve(src, cw, ch, sel, mv, out, write, selOut);
         std::vector<uint8_t> shifted((size_t)cw * ch, 0);
         box(shifted, 86, 22, 20, 20, 255);
         expect("content-aware move: the object lands, its old place is filled, far pixels and the selection follow",
                e.empty() && allBlue(out, 93, 30, 98, 35) && !anyBlue(out, 16, 22, 35, 41) &&
                std::equal(&out[0], &out[4], &src[0]) && std::equal(&out[((size_t)60 * cw + 120) * 4], &out[((size_t)60 * cw + 120) * 4 + 4], &src[((size_t)60 * cw + 120) * 4]) &&
                selOut == shifted && write[(size_t)30 * cw + 25] != 0 && write[(size_t)5 * cw + 5] == 0);
         CP ex;
         ex.extend = true;
         ex.dx = 60;
         ex.dy = -10;
         e = Scene2DNode::ContentAwareSolve(src, cw, ch, sel, ex, out, write, selOut);
         expect("content-aware extend keeps the original and copies it", e.empty() && allBlue(out, 20, 26, 31, 37) && allBlue(out, 83, 20, 88, 25));
         std::vector<uint8_t> o3, o7, o2, o1;
         CP s3 = mv, s7 = mv, s2 = mv, s1 = mv;
         s3.structure = 3;
         s7.structure = 7;
         s2.structure = 2;
         s1.structure = 1;
         Scene2DNode::ContentAwareSolve(src, cw, ch, sel, s3, o3, write, selOut);
         Scene2DNode::ContentAwareSolve(src, cw, ch, sel, s7, o7, write, selOut);
         Scene2DNode::ContentAwareSolve(src, cw, ch, sel, s2, o2, write, selOut);
         Scene2DNode::ContentAwareSolve(src, cw, ch, sel, s1, o1, write, selOut);
         auto same = [&](const std::vector<uint8_t>& a, int x, int y, int sx, int sy) {   // a at (x, y) == src at (sx, sy)
            return std::equal(&a[((size_t)y * cw + x) * 4], &a[((size_t)y * cw + x) * 4 + 4], &src[((size_t)sy * cw + sx) * 4]);
         };
         expect("content-aware move: structure 3 and 7 give the same picture", !o3.empty() && o3 == o7);
         expect("content-aware move: structure 2 rebuilds the edge and keeps the centre", same(o2, 95, 31, 25, 31) && !same(o2, 87, 31, 17, 31));
         expect("content-aware move: structure 1 rebuilds the centre too", !o1.empty() && !blue(o1, 95, 31));
         // Colour: a light left half and a dark right half; the content moved from light to dark.
         std::vector<uint8_t> two((size_t)cw * ch * 4, 255), sel2((size_t)cw * ch, 0);
         for (int y = 0; y < ch; y++)
            for (int x = 0; x < cw; x++)
               two[((size_t)y * cw + x) * 4] = two[((size_t)y * cw + x) * 4 + 1] = two[((size_t)y * cw + x) * 4 + 2] = x < 64 ? 204 : 51;
         box(sel2, 10, 20, 20, 20, 255);
         auto centreAfter = [&](int color) {
            CP c;
            c.dx = 80;
            c.color = color;
            std::vector<uint8_t> o, w2, s2o;
            Scene2DNode::ContentAwareSolve(two, cw, ch, sel2, c, o, w2, s2o);
            return o.empty() ? -1 : (int)o[((size_t)30 * cw + 100) * 4];
         };
         const int c0 = centreAfter(0), c3 = centreAfter(3), c10 = centreAfter(10);
         expect("content-aware move: colour 0 and 3 keep the content, 10 takes its new place's light",
                std::abs(c0 - 204) <= 2 && std::abs(c3 - 204) <= 2 && std::abs(c10 - 51) <= 8);
         // An overlapping move to the canvas edge.
         std::vector<uint8_t> selE((size_t)cw * ch, 0);
         box(selE, 100, 22, 20, 20, 255);
         CP ov;
         ov.dx = 8;
         expect("content-aware move: an overlapping move to the canvas edge works",
                Scene2DNode::ContentAwareSolve(src, cw, ch, selE, ov, out, write, selOut).empty() && selOut[(size_t)30 * cw + 127] != 0);
         // Refusals.
         auto refused = [&](CP p, const std::vector<uint8_t>& s) { return !Scene2DNode::ContentAwareSolve(src, cw, ch, s, p, out, write, selOut).empty(); };
         CP bad = mv;
         int nRef = 0;
         bad.structure = 0; nRef += refused(bad, sel);
         bad = mv; bad.structure = 8; nRef += refused(bad, sel);
         bad = mv; bad.color = 11; nRef += refused(bad, sel);
         bad = mv; bad.scaleX = 0.5f; nRef += refused(bad, sel);
         bad = mv; bad.scaleY = 20000; nRef += refused(bad, sel);
         bad = mv; bad.rotate = 40000; nRef += refused(bad, sel);
         bad = mv; bad.dx = NAN; nRef += refused(bad, sel);
         bad = mv; bad.dx = 0; nRef += refused(bad, sel);                    // no offset, no transform
         bad = mv; bad.dx = 200; nRef += refused(bad, sel);                  // a plain move off the canvas
         bad = mv; bad.dx = 1000; bad.scaleX = 50; nRef += refused(bad, sel);   // a transformed landing off the canvas
         bad = mv; nRef += refused(bad, std::vector<uint8_t>((size_t)cw * ch, 0));   // nothing selected
         bad = mv; bad.patch = true; bad.rotate = 10; nRef += refused(bad, sel);     // patch takes no transform
         expect("content-aware move refuses bad settings, no offset, off-canvas landings and no selection", nRef == 12);
         // Transform: a red bar 20 x 4 turned 90 and widened 125% stands upright where it lands.
         std::vector<uint8_t> bar((size_t)cw * ch * 4, 255), selB((size_t)cw * ch, 0);
         for (size_t i = 0; i < bar.size(); i += 4)
            bar[i] = bar[i + 1] = bar[i + 2] = 128;
         paint(bar, 20, 30, 20, 4, 255, 0, 0);
         box(selB, 16, 20, 28, 24, 255);
         CP tr;
         tr.dx = 50;
         tr.rotate = 90;
         tr.scaleX = 125;
         std::vector<uint8_t> ot;
         e = Scene2DNode::ContentAwareSolve(bar, cw, ch, selB, tr, ot, write, selOut);
         auto red = [&](int x, int y) { const uint8_t* c = &ot[((size_t)y * cw + x) * 4]; return c[0] > 200 && c[1] < 60; };
         expect("content-aware move: rotate 90 with width 125% turns the bar upright", e.empty() && red(80, 24) && red(80, 40) && !red(88, 32) && !red(72, 32));
         // Patch: the selection over the object is mended from the clean ramp 40 px right; the selection stays.
         CP pa;
         pa.patch = true;
         pa.dx = 40;
         e = Scene2DNode::ContentAwareSolve(src, cw, ch, sel, pa, out, write, selOut);
         expect("content-aware patch mends the selection from where it was dragged and keeps the selection",
                e.empty() && !anyBlue(out, 16, 22, 35, 41) && same(out, 25, 31, 65, 31) && selOut == sel);
         {
            // Color: a flat grey patch moved from a grey 90 half into a grey 170 (or green) half.
            const int w2 = 128, h2 = 64;
            auto halves = [&](uint8_t r, uint8_t g, uint8_t b) {
               std::vector<uint8_t> px((size_t)w2 * h2 * 4);
               for (int y = 0; y < h2; y++)
                  for (int x = 0; x < w2; x++)
                  {
                     uint8_t* c = &px[((size_t)y * w2 + x) * 4];
                     const bool right = x >= w2 / 2;
                     c[0] = right ? r : 90; c[1] = right ? g : 90; c[2] = right ? b : 90; c[3] = 255;
                  }
               return px;
            };
            std::vector<uint8_t> s2((size_t)w2 * h2, 0), o, wr, so;
            for (int y = 20; y < 44; y++)
               for (int x = 12; x < 36; x++)
                  s2[(size_t)y * w2 + x] = 255;
            auto mid = [&](const std::vector<uint8_t>& grey, int color, int x, int ch2) {
               CP c;
               c.dx = 64;
               c.color = color;
               if (!Scene2DNode::ContentAwareSolve(grey, w2, h2, s2, c, o, wr, so).empty())
                  return -1;
               return (int)o[((size_t)32 * w2 + x) * 4 + ch2];
            };
            const std::vector<uint8_t> light = halves(170, 170, 170), green = halves(90, 170, 90);
            const int m0 = mid(light, 0, 88, 0), m5 = mid(light, 5, 88, 0), m7 = mid(light, 7, 88, 0), m10 = mid(light, 10, 88, 0);
            expect("content-aware move: a brightness change shifts the middle only past color five",
                   std::abs(m0 - 90) <= 3 && std::abs(m5 - 90) <= 3 && m7 > m5 + 15 && m7 < m10 - 15);
            expect("content-aware move: a flat patch matches the new surroundings at color ten", std::abs(m10 - 170) <= 4);
            const int gm = mid(green, 10, 88, 1), gr = mid(green, 10, 88, 0), ge = mid(green, 10, 77, 1);
            expect("content-aware move: at color ten a hue change leaves the middle and blends the edge",
                   std::abs(gm - 90) <= 3 && std::abs(gr - 90) <= 3 && ge > 95 && ge < 168);
            if (!(std::abs(gm - 90) <= 3 && ge > 95 && ge < 168) || m7 <= m5 + 15)
               fprintf(stderr, "PROBE cam colour: m0 %d m5 %d m7 %d m10 %d gm %d gr %d ge %d\n", m0, m5, m7, m10, gm, gr, ge);
         }
      }
      // Content-aware move through the tool on the document: one undo step with the selection, a transparent
      // layer's old place goes clear, and Sample All Layers moves the picture onto an empty layer.
      {
         const float grey[3] = { 0.5f, 0.5f, 0.5f }, blueC[3] = { 0, 0, 1 };
         const int p = doc->AddPaintLayer();
         doc->SelectAll();
         doc->FillPixels(p, grey, 1.0f);
         doc->SelectRect(100, 100, 160, 160, Scene2DNode::kSelNew, 0, false);
         doc->FillPixels(p, blueC, 1.0f);
         doc->SelectRect(90, 90, 170, 170, Scene2DNode::kSelNew, 0, false);
         SelectOnly(p);
         doc->Commit();
         const int keepTool = sTool;
         const bool keepExt = sCamExtend, keepAll = sCamAll;
         sTool = kCAMove;
         sCamExtend = sCamAll = false;
         const int iw = (int)W, ih = (int)H;
         auto at = [&](const std::vector<uint8_t>& px, int x, int y) { return &px[((size_t)(ih - 1 - y) * iw + x) * 4]; };
         const std::string t0 = doc->DocText();
         size_t u0 = gUndoStack.size();
         bool ok = CamApply(doc, CamParamsNow(200, 0));
         std::vector<uint8_t> pic = picture(doc);
         float lo[2], hi[2];
         const bool moved = doc->SelectionBounds(lo, hi) && std::fabs(lo[0] - 290) < 1.5f && std::fabs(hi[0] - 370) < 1.5f;
         expect("content-aware move tool: the object moves, its place is filled, the selection follows, one undo step",
                ok && at(pic, 330, 130)[2] > 200 && at(pic, 330, 130)[0] < 40 && at(pic, 130, 130)[2] < 200 && moved &&
                gUndoStack.size() == u0 + 1 && gUndoStack.back().label == "Content-Aware Move");
         Undo();
         doc = FindDoc();
         expect("content-aware move tool: one undo brings back the pixels and the selection", doc != nullptr && doc->DocText() == t0);
         if (doc == nullptr)
            return false;
         {
            // The held drop's preview: the result on its own picture, the document untouched; a big selection
            // coarse first, then exact; scaled and extended landings inside the size limit; a faint sparse
            // selection still shows.
            std::vector<uint8_t> pe, pc;
            int ew = 0, eh = 0, cw2 = 0, ch2 = 0;
            float er[4], cr2[4];
            Scene2DNode::CamParams q = CamParamsNow(200, 0);
            const size_t u1 = gUndoStack.size();
            const bool exact = doc->ContentAwarePreview(p, q, 0, pe, ew, eh, er);
            auto pv = [&](const std::vector<uint8_t>& px, int pw2, const float* r, float x, float y) {
               const int ix = (int)std::lround((x - r[0]) * pw2 / std::max(1.0f, r[2] - r[0]));
               const int iy = (int)std::lround((y - r[1]) * pw2 / std::max(1.0f, r[2] - r[0]));
               return &px[((size_t)iy * pw2 + ix) * 4];
            };
            const bool shows = exact && er[0] <= 95 && er[2] >= 365 && pv(pe, ew, er, 330, 130)[2] > 200 && pv(pe, ew, er, 330, 130)[0] < 40;
            expect("content-aware move: the preview shows the result and leaves the document alone",
                   shows && doc->DocText() == t0 && gUndoStack.size() == u1);
            const bool coarse = doc->ContentAwarePreview(p, q, 1000, pc, cw2, ch2, cr2);
            expect("content-aware move: a big selection previews coarse first, then exact",
                   coarse && exact && cw2 * ch2 * 4 < ew * eh && std::fabs(cr2[0] - er[0]) < 6 && std::fabs(cr2[2] - er[2]) < 6);
            Scene2DNode::CamParams t2 = q;
            t2.extend = true;
            t2.scaleX = 200;
            t2.rotate = 0;
            const bool tx = doc->ContentAwarePreview(p, t2, 1000, pc, cw2, ch2, cr2);
            expect("content-aware move: a coarse preview handles transform, extend and the size limit",
                   tx && cw2 * ch2 <= 4000 && cr2[2] - cr2[0] > 140 && cr2[0] > 200 && doc->DocText() == t0);
            doc->Deselect();
            for (int y = 92; y < 168; y += 12)
               for (int x = 92; x < 168; x += 12)
                  doc->SelectRect((float)x, (float)y, (float)x + 1, (float)y + 1, Scene2DNode::kSelAdd, 0, false);
            doc->ModifySelection(4, 1);
            const bool faint = doc->ContentAwarePreview(p, q, 400, pc, cw2, ch2, cr2) && cw2 > 0;
            if (!(shows && coarse && tx && faint))
               fprintf(stderr, "PROBE cam preview: exact %d [%.0f %.0f %.0f %.0f] %dx%d coarse %d %dx%d tx %d faint %d\n", exact, er[0], er[1], er[2],
                       er[3], ew, eh, coarse, cw2, ch2, tx, faint);
            expect("content-aware move: a coarse preview keeps a faint sparse selection", faint);
            doc->SelectRect(90, 90, 170, 170, Scene2DNode::kSelNew, 0, false);
         }
         // Refused with nothing selected: no step.
         doc->Deselect();
         u0 = gUndoStack.size();
         expect("content-aware move tool: nothing selected is refused without a step", !CamApply(doc, CamParamsNow(200, 0)) && gUndoStack.size() == u0);
         // A transparent layer: only the blue square, moved; its old place goes clear.
         const int t = doc->AddPaintLayer();
         doc->SelectRect(100, 300, 160, 360, Scene2DNode::kSelNew, 0, false);
         doc->FillPixels(t, blueC, 1.0f);
         doc->SelectRect(90, 290, 170, 370, Scene2DNode::kSelNew, 0, false);
         SelectOnly(t);
         doc->Commit();
         ok = CamApply(doc, CamParamsNow(200, 0));
         std::vector<uint8_t> tp;
         int pw = 0, ph = 0;
         ok = ok && doc->ReadPaint(t, tp, pw, ph) && pw == iw;
         expect("content-aware move on a transparent layer leaves its old place clear",
                ok && at(tp, 130, 330)[3] < 8 && at(tp, 330, 330)[3] == 255 && at(tp, 330, 330)[2] > 200);
         // Sample All Layers onto an empty layer above: the moved object and its fill land there, nothing else.
         const int s = doc->AddPaintLayer();
         doc->SelectRect(90, 90, 170, 170, Scene2DNode::kSelNew, 0, false);
         SelectOnly(s);
         doc->Commit();
         sCamAll = true;
         const std::vector<uint8_t> comp0 = picture(doc);   // Sample All Layers reads the composite, which the app draws every frame
         ok = CamApply(doc, CamParamsNow(200, 0));
         std::vector<uint8_t> sp;
         ok = ok && doc->ReadPaint(s, sp, pw, ph) && pw == iw;
         expect("content-aware move with Sample All Layers paints the picture onto an empty layer, nothing else",
                ok && at(sp, 330, 130)[3] == 255 && at(sp, 330, 130)[2] > 200 && at(sp, 130, 130)[3] == 255 && at(sp, 130, 130)[2] < 200 &&
                at(sp, 600 < iw ? 600 : iw - 1, 600 < ih ? 600 : ih - 1)[3] == 0);
         sTool = keepTool;
         sCamExtend = keepExt;
         sCamAll = keepAll;
         for (int id : { s, t, p })
            doc->RemoveLayer(id);
         doc->Deselect();
         doc->Commit();
      }
      // ai-tools 1.8 Remove: red marks on a left-to-right grey gradient. The picture after a Remove is compared
      // with the gradient as it was (the read runs bottom row first, so rows compare as they are).
      {
         const int p = doc->AddPaintLayer();
         const float g0[4] = { 0.1f, 0.1f, 0.1f, 1.0f }, g1[4] = { 0.9f, 0.9f, 0.9f, 1.0f };
         doc->Deselect();
         doc->Gradient(p, 0, 0, W, 0, g0, g1, 1, 1.0f, 0, false);
         doc->Commit();
         const std::vector<uint8_t> ref = picture(doc);
         const int iw = (int)W, ih = (int)H;
         auto worst = [&](const std::vector<uint8_t>& a, int x0, int y0, int x1, int y1) {   // doc rect, top row first
            int e = 0;
            if (a.size() != ref.size() || a.size() != (size_t)iw * ih * 4)
               return 999;
            for (int y = std::max(0, y0); y < std::min(ih, y1); y++)
               for (int x = std::max(0, x0); x < std::min(iw, x1); x++)
                  for (int c = 0; c < 3; c++)
                  {
                     const size_t i = ((size_t)(ih - 1 - y) * iw + x) * 4 + c;
                     e = std::max(e, std::abs((int)a[i] - (int)ref[i]));
                  }
            return e;
         };
         auto mark = [&](float x0, float y0, float x1, float y1) {
            doc->SelectRect(x0, y0, x1, y1, Scene2DNode::kSelNew, 0, false);
            doc->FillPixels(p, red, 1.0f);
            doc->Deselect();
            doc->Commit();
         };
         auto line = [&](float x0, float y0, float x1, float y1, float r) {
            Scene2DNode::RemoveStroke st;
            st.size = r * 2.0f;
            for (int k = 0; k <= 20; k++)
            {
               st.xy.push_back(x0 + (x1 - x0) * k / 20.0f);
               st.xy.push_back(y0 + (y1 - y0) * k / 20.0f);
            }
            return st;
         };
         auto ring = [&](float cx, float cy, float R, float r) {
            Scene2DNode::RemoveStroke st;
            st.size = r * 2.0f;
            for (int k = 0; k <= 48; k++)
            {
               st.xy.push_back(cx + R * std::cos(k * 6.2831853f / 48.0f));
               st.xy.push_back(cy + R * std::sin(k * 6.2831853f / 48.0f));
            }
            return st;
         };
         SelectOnly(p);
         sAllLayers = false;
         sRemoveNewLayer = false;
         // A wide square and a 2 px scratch, removed by two strokes of their own sizes, waiting and applied together.
         mark(120, 120, 180, 180);
         mark(30, 60, 270, 62);
         size_t u0 = gUndoStack.size();
         sRemoveQueue = { line(150, 150, 150, 150, 44.0f), line(30, 61, 270, 61, 3.0f) };
         RunRemove(doc);
         std::vector<uint8_t> out = picture(doc);
         expect("parity: removes thin and wide holes from a gradient", worst(out, 0, 0, iw, ih) <= 8);
         expect("parity: thin scratches take their surroundings", worst(out, 30, 58, 270, 65) <= 6);
         expect("parity: several strokes apply as one job and one undo step",
                gUndoStack.size() == u0 + 1 && gUndoStack.back().label == "Remove Tool" && sRemoveQueue.empty());
         expect("parity: remove strokes each keep their own brush", worst(out, 100, 100, 200, 200) <= 8);
         // A ring round a square takes the square with it.
         mark(130, 130, 170, 170);
         u0 = gUndoStack.size();
         sRemoveQueue = { ring(150, 150, 40.0f, 4.0f) };
         RunRemove(doc);
         out = picture(doc);
         expect("parity: remove a ring around an object removes it in one undo step", worst(out, 0, 0, iw, ih) <= 8 && gUndoStack.size() == u0 + 1);
         // AI fill: without the Inpaint pack Remove falls back to the classic fill; with it MI-GAN fills the hole
         // and the pixels outside stay as they were.
         {
            mark(130, 130, 170, 170);
            const std::vector<uint8_t> marked = picture(doc);
            const bool had = sRemoveAi;
            sRemoveAi = true;
            u0 = gUndoStack.size();
            sRemoveQueue = { line(150, 150, 150, 150, 30.0f) };
            RunRemove(doc);
            sRemoveAi = had;
            out = picture(doc);
            const size_t c = ((size_t)(ih - 1 - 150) * iw + 150) * 4;
            const bool red0 = marked.size() == out.size() && marked[c] > 200 && marked[c + 1] < 60;
            const bool gone = out.size() > c + 2 && !(out[c] > 200 && out[c + 1] < 60);
            bool outside = out.size() == marked.size();   // rows away from the hole match the picture before
            for (int y = 0; y < ih && outside; y++)
               if (y < 100 || y >= 200)
                  for (int x = 0; x < iw && outside; x++)
                     for (int k = 0; k < 3; k++)
                     {
                        const size_t i = ((size_t)(ih - 1 - y) * iw + x) * 4 + k;
                        outside = outside && std::abs((int)out[i] - (int)marked[i]) <= 1;
                     }
            if (!outside || !doc->RemoveUsedAi() || !gone)
               fprintf(stderr, "  PROBE ai fill: used %d red0 %d gone %d outside %d c %d,%d,%d\n", doc->RemoveUsedAi(), red0, gone,
                       outside, out.size() > c + 2 ? out[c] : -1, out.size() > c + 2 ? out[c + 1] : -1,
                       out.size() > c + 2 ? out[c + 2] : -1);
            if (AiSelect::InpaintAvailable())
               expect("AI fill: MI-GAN removes the square and leaves the rest alone",
                      doc->RemoveUsedAi() && red0 && gone && outside && gUndoStack.size() == u0 + 1);
            else
               expect("AI fill: without the Inpaint pack Remove falls back to the classic fill",
                      !doc->RemoveUsedAi() && worst(out, 0, 0, iw, ih) <= 8 && gUndoStack.size() == u0 + 1);
         }
         // An open stroke changes only where it went; a selection limits it further.
         mark(130, 130, 170, 170);
         const std::vector<uint8_t> marked = picture(doc);
         sRemoveQueue = { line(100, 150, 200, 150, 4.0f) };
         RunRemove(doc);
         out = picture(doc);
         bool kept = true;
         for (int y : { 135, 165 })
            for (int x : { 135, 150, 165 })
            {
               const size_t i = ((size_t)(ih - 1 - y) * iw + x) * 4;
               kept = kept && out.size() == marked.size() && out[i] == marked[i] && out[i + 1] == marked[i + 1];
            }
         // A thin red bar on the clean gradient, the stroke along it, a selection over its left half: the left
         // half takes the gradient, the right half stays red.
         doc->Gradient(p, 0, 0, W, 0, g0, g1, 1, 1.0f, 0, false);
         mark(138, 139, 162, 142);
         doc->SelectRect(0, 0, 150, H, Scene2DNode::kSelNew, 0, false);
         const std::vector<uint8_t> before = picture(doc);
         sRemoveQueue = { line(136, 140, 164, 140, 4.0f) };
         RunRemove(doc);
         out = picture(doc);
         const size_t lI = ((size_t)(ih - 1 - 140) * iw + 145) * 4, rI = ((size_t)(ih - 1 - 140) * iw + 156) * 4;
         expect("parity: remove open strokes and the selection limit what changes",
                kept && out.size() == before.size() && out[lI + 1] != before[lI + 1] && out[rI] == before[rI] && out[rI + 1] == before[rI + 1]);
         doc->Deselect();
         // The ring rows of the hole maths.
         {
            const int n = 64;
            auto disc = [&](bool open) {
               std::vector<uint8_t> m((size_t)n * n, 0);
               for (int y = 0; y < n; y++)
                  for (int x = 0; x < n; x++)
                  {
                     const float d = std::hypot(x - 31.5f, y - 31.5f);
                     if (d >= 14 && d < 17 && !(open && x > 40 && (y == 31 || y == 32)))
                        m[(size_t)y * n + x] = 255;
                  }
               return m;
            };
            std::vector<uint8_t> closed = disc(false), gap1 = disc(true), bar((size_t)n * n, 0);
            for (int y = 30; y < 33; y++)
               for (int x = 10; x < 50; x++)
                  bar[(size_t)y * n + x] = 255;
            const std::vector<uint8_t> bar0 = bar;
            SelectMaths::CloseRings(closed, n, n);
            SelectMaths::CloseRings(gap1, n, n);
            SelectMaths::CloseRings(bar, n, n);
            expect("parity: a ring closes into a disc and an open line does not", closed[32 * n + 32] == 255 && bar == bar0);
            expect("parity: a loop open at one pixel encloses nothing", gap1[32 * n + 32] == 0);
            std::vector<uint8_t> two((size_t)n * n, 0);
            for (int y = 10; y < 13; y++)
               for (int x = 5; x < 60; x++)
                  two[(size_t)y * n + x] = 255;
            for (int y = 30; y < 50; y++)
               for (int x = 20; x < 40; x++)
                  two[(size_t)y * n + x] = 255;
            expect("parity: radius measures the thickest part", std::fabs(SelectMaths::HoleRadius(two, n, n) - 10.0f) < 0.01f);
            std::vector<uint8_t> dot((size_t)n * n, 0);
            dot[32 * n + 32] = 255;
            SelectMaths::Dilate(dot, n, n, 5.0f);
            expect("parity: dilate grows by the radius", dot[32 * n + 37] == 255 && dot[32 * n + 38] == 0 && dot[36 * n + 35] == 255);
         }
         // To a new layer: the target keeps its pixels, the fill lands above it, names count up and free on undo.
         mark(130, 130, 170, 170);
         const std::vector<uint8_t> withMark = picture(doc);
         sRemoveNewLayer = true;
         sAllLayers = true;
         const size_t nl0 = doc->Layers().size();
         u0 = gUndoStack.size();
         sRemoveQueue = { line(150, 150, 150, 150, 30.0f) };
         RunRemove(doc);
         auto top = [&]() -> Scene2DNode::Layer* {   // the layer right above p
            const auto& ls = doc->Layers();
            for (size_t i = 0; i + 1 < ls.size(); i++)
               if (ls[i].id == p)
                  return doc->FindLayer(ls[i + 1].id);
            return nullptr;
         };
         Scene2DNode::Layer* e0 = top();
         const int e0id = e0 != nullptr ? e0->id : 0;
         expect("parity: sample all layers and create new layer are one step named remove tool",
                doc->Layers().size() == nl0 + 1 && gUndoStack.size() == u0 + 1 && gUndoStack.back().label == "Remove Tool");
         out = picture(doc);
         bool targetKept = false;
         if (e0 != nullptr)
         {
            e0->visible = false;
            doc->Commit();
            targetKept = picture(doc) == withMark;
            e0->visible = true;
            doc->Commit();
         }
         expect("parity: remove to a new layer leaves the target untouched", targetKept && worst(out, 0, 0, iw, ih) <= 8);
         sRemoveQueue = { line(150, 150, 150, 150, 30.0f) };
         RunRemove(doc);
         Scene2DNode::Layer* e1 = top();
         sRemoveQueue = { line(150, 150, 150, 150, 30.0f) };
         RunRemove(doc);
         Scene2DNode::Layer* e2 = top();
         const Scene2DNode::Layer* first = doc->FindLayer(e0id);
         expect("parity: successive strokes name remove tool edits then 1 then 2 each above the active layer",
                first != nullptr && first->name == "Remove Tool Edits" && e1 != nullptr && e2 != nullptr && e2->name == "Remove Tool Edits 2" &&
                std::any_of(doc->Layers().begin(), doc->Layers().end(), [](const Scene2DNode::Layer& l) { return l.name == "Remove Tool Edits 1"; }));
         expect("parity: the background job records remove tool and undo redo keep the name", gUndoStack.back().label == "Remove Tool");
         // Without sample all layers the new layer reads the target, which still has the mark.
         sAllLayers = false;
         int e1id = 0;
         for (const Scene2DNode::Layer& l : doc->Layers())
            if (l.name == "Remove Tool Edits 1")
               e1id = l.id;
         if (e1id != 0)
            doc->RemoveLayer(e1id);
         doc->Commit();
         expect("parity: a taken name gives the first free one", doc->RemoveLayerName() == "Remove Tool Edits 1");
         sRemoveQueue = { line(150, 150, 150, 150, 30.0f) };
         RunRemove(doc);
         expect("parity: two strokes without sample all layers name remove tool edits then 1",
                std::any_of(doc->Layers().begin(), doc->Layers().end(), [](const Scene2DNode::Layer& l) { return l.name == "Remove Tool Edits 1"; }));
         std::vector<int> edits;
         for (const Scene2DNode::Layer& l : doc->Layers())
            if (l.name.rfind("Remove Tool Edits", 0) == 0)
               edits.push_back(l.id);
         for (int id : edits)
            doc->RemoveLayer(id);   // what an undo of each step leaves
         doc->Commit();
         expect("parity: undo frees the name for the next stroke", doc->RemoveLayerName() == "Remove Tool Edits");
         sRemoveNewLayer = false;
         // Without a new layer the fill goes into the active layer; queued strokes are one step.
         sRemoveEach = false;
         mark(40, 200, 60, 220);
         mark(240, 200, 260, 220);
         u0 = gUndoStack.size();
         sRemoveQueue = { line(50, 210, 50, 210, 16.0f), line(250, 210, 250, 210, 16.0f) };
         RunRemove(doc);
         out = picture(doc);
         expect("parity: waiting strokes applied together are one step named remove tool",
                gUndoStack.size() == u0 + 1 && gUndoStack.back().label == "Remove Tool");
         expect("parity: without create new layer the fill goes into the active layer",
                worst(out, 30, 190, 270, 230) <= 8 && doc->Layers().size() == nl0);
         sRemoveEach = true;
         // An empty layer has nothing to remove: no fill, no step.
         const int empty = doc->AddPaintLayer(p);
         SelectOnly(empty);
         u0 = gUndoStack.size();
         sRemoveQueue = { line(150, 150, 150, 150, 20.0f) };
         RunRemove(doc);
         expect("parity: remove on an empty layer is a no op without a history step", gUndoStack.size() == u0);
         doc->RemoveLayer(empty);
         doc->RemoveLayer(p);
         doc->Commit();
      }
   }
   return true;
}
} // namespace app
