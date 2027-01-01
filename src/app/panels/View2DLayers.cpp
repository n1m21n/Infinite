// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/ui/design/UiScope.h"
#include "app/ui/design/components/FormParts.h"
#include "app/ui/design/components/ColourChip.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/ui/design/components/LayerParts.h"
#include "app/ui/design/components/Surface.h"
#include "app/panels/View2DInternal.h"

namespace app::v2d
{
// "Brush (B). Alt picks..." -> "Brush"

const char* ToolTitle(const char* tip)
{
   static std::string buf;
   buf = tip;
   const size_t cut = buf.find_first_of("(.");
   if (cut != std::string::npos)
      buf.erase(buf.find_last_not_of(' ', cut - 1) + 1);
   return buf.c_str();
}

const ToolDef* ToolFor(int tool)
{
   for (const ToolDef& t : kTools)
      if (t.tool == tool)
         return &t;
   return nullptr;
}

const char* ToolGlyph(int tool)
{
   const ToolDef* t = ToolFor(tool);
   return t != nullptr ? t->glyph : nullptr;
}

// The tools a first-time user needs; the rest wait in the tool picker (the grid button under the strip).

bool Essential(int tool)
{
   switch (tool)
   {
      case kMove: case kMarquee: case kLasso: case kWand: case kCrop: case kPick: case kHeal: case kBrush: case kClone:
      case kEraser: case kGradient: case kFill: case kPen: case kNode: case kText: case kShape: case kHand: case kZoom:
         return true;
      default:
         return false;
   }
}

const std::vector<std::vector<ToolGroup>>& PickerColumns()
{
   static const std::vector<std::vector<ToolGroup>> cols = {
      { { "Move", { kMove, kPerspective, kMeshWarp } },
        { "Select", { kMarquee, kLasso, kWand, kSelBrush, kObjectSel } },
        { "Crop and sample", { kCrop, kPick, kStylePick, kMeasure } } },
      { { "Retouch", { kHeal, kBlemish, kPatch, kCAMove, kInpaint, kRedEye } },
        { "Paint", { kBrush, kMixer, kColourReplace, kClone, kPatternStamp, kUndoBrush } },
        { "Erase", { kEraser, kBgErase, kFloodErase } } },
      { { "Fill and tune", { kGradient, kFill, kBlur, kSharpen, kMedian, kDodge, kBurn, kSponge } },
        { "Draw and type", { kPen, kText, kNode, kShape } },
        { "View", { kHand, kZoom } } },
   };
   return cols;
}

void ParseStrip()
{
   if (sStripParsed == gView2DTools)
      return;
   sStripParsed = gView2DTools;
   sStripOrder.clear();
   sStripHidden.assign(kToolCount, false);
   std::vector<bool> seen(kToolCount, false);
   size_t at = 0;
   while (at < gView2DTools.size())
   {
      size_t end = gView2DTools.find(',', at);
      if (end == std::string::npos)
         end = gView2DTools.size();
      std::string name = gView2DTools.substr(at, end - at);
      at = end + 1;
      const bool hide = !name.empty() && name[0] == '-';
      if (hide)
         name.erase(0, 1);
      for (int i = 0; i < kToolCount; i++)
         if (!seen[i] && name == kTools[i].id + 5)
         {
            seen[i] = true;
            sStripOrder.push_back(i);
            sStripHidden[i] = hide;
         }
   }
   for (int i = 0; i < kToolCount; i++)   // tools added since the order was saved go at their default place
      if (!seen[i])
      {
         sStripOrder.insert(sStripOrder.begin() + std::min((size_t)i, sStripOrder.size()), i);
         sStripHidden[i] = !Essential(kTools[i].tool);   // only the essentials show until the user picks more
      }
}

void SaveStrip()
{
   std::string out;
   for (int i : sStripOrder)
      out += (out.empty() ? "" : ",") + std::string(sStripHidden[i] ? "-" : "") + (kTools[i].id + 5);
   gView2DTools = out;
   sStripParsed = out;
   SaveWorkspaceSettings();
}

int VisibleTools()
{
   ParseStrip();
   int n = 0;
   for (int i : sStripOrder)
      n += !sStripHidden[i] || kTools[i].tool == sTool;
   return n;
}

// One column when the tools fit the height, else as many as it takes (never clipped, never scrolled).

int StripColumns(float h)
{
   const int n = VisibleTools();
   const float step = PanelKit::Chip() + tok::space_1;
   const float oneCol = n * step + tok::view2d_one_col_ratio * (tok::space_1 + 1.0f) + tok::space_1 + tok::view2d_one_col_scale * step;   // + sections + chips rows
   if (oneCol <= h)
      return 1;
   for (int cols = 2; cols < 6; cols++)
      if (((n + cols - 1) / cols + (cols >= 3 ? 1 : tok::view2d_strip_columns)) * step + tok::space_1 <= h)
         return cols;
   return 6;
}

float StripWidth(int cols) { return cols * PanelKit::Chip() + (cols - 1) * tok::space_1; }

// Foreground over background in one tile, Photoshop's corner layout. Click either square for its picker;

// the small corner arrow swaps (X), the tiny pair resets (D).

void FgBgTile()
{
   const ImVec2 p = ImGui::GetCursorScreenPos();
   const float t = PanelKit::Chip(), sq = std::round(t * 0.6f);
   UiInteract::Hit("##v2dcolours", ImVec2(t, t));
   const ImVec2 m = ImGui::GetIO().MousePos;
   const bool inFg = m.x < p.x + sq + 1 && m.y < p.y + sq + 1;
   const bool inSwap = !inFg && m.x > p.x + sq && m.y < p.y + t - sq;
   const bool inReset = !inFg && m.x < p.x + t - sq && m.y > p.y + sq;
   if (ImGui::IsItemHovered())
      HelpTip("%s", T(inFg ? "Foreground" : inSwap ? "Swap colours (X)" : inReset ? "Default colours (D)" : "Background"));
   if (ImGui::IsItemClicked())
   {
      if (inSwap) SwapColours();
      else if (inReset) DefaultColours();
      else ImGui::OpenPopup(inFg ? "##v2dfgpick" : "##v2dbgpick");
   }
   ImDrawList* dl = ImGui::GetWindowDrawList();
   const ImU32 edge = ImGui::GetColorU32(ImGuiCol_TextDisabled);
   ColourChip::Swatch(dl, ImVec2(p.x + t - sq, p.y + t - sq), sq, sBg);
   ColourChip::Swatch(dl, p, sq, sFg);
   const ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text);
   // swap: a bent arrow in the top-right corner
   const ImVec2 s0(p.x + sq + tok::view2d_fg_bg_tile_gap, p.y + tok::view2d_fg_bg_tile_gap);
   // ui-content-begin: 2D canvas: the user's colours
   dl->AddBezierQuadratic(ImVec2(s0.x, s0.y + tok::px_align), ImVec2(s0.x + tok::space_1_5, s0.y + tok::px_align), ImVec2(s0.x + tok::space_1_5, s0.y + tok::view2d_curve_y), ink, tok::view2d_curve_stroke);
   // reset: a tiny black-over-white pair in the bottom-left corner
   const ImVec2 r0(p.x + tok::view2d_r0_inset, p.y + sq + tok::space_0_75);
   dl->AddRectFilled(ImVec2(r0.x + tok::view2d_fg_bg_tile_gap, r0.y + tok::view2d_fg_bg_tile_gap), ImVec2(r0.x + tok::view2d_fill_x_lg, r0.y + tok::view2d_fill_x_lg), tok::U32(tok::canvas_ink));
   dl->AddRectFilled(r0, ImVec2(r0.x + tok::view2d_fill_x_sm, r0.y + tok::view2d_fill_x_sm), tok::U32(tok::canvas_shade));
   dl->AddRect(r0, ImVec2(r0.x + tok::view2d_fill_x_sm, r0.y + tok::view2d_fill_x_sm), edge);
   // ui-content-end
   for (int i = 0; i < 2; i++)
      if (MenuParts::BeginPopup(i == 0 ? "##v2dfgpick" : "##v2dbgpick"))
      {
         float* col = i == 0 ? sFg : sBg;
         ColourChip::PickColour(col);
         if (!sRecentCols.empty())
         {
            ImGui::TextDisabled("%s", T("Recent"));
            const int r = SwatchStrip("##recent", sRecentCols, false, nullptr);
            if (r >= 0)
            {
               std::copy(sRecentCols[r].c, sRecentCols[r].c + 3, col);
               ImGui::CloseCurrentPopup();   // a pick is the whole job, as a swatch click is in Affinity
            }
         }
         ImGui::TextDisabled("%s", T("Swatches"));
         std::vector<Rgb> sw = Swatches();
         int removed = -1;
         const int k = SwatchStrip("##swatches", sw, true, &removed);
         if (k == (int)sw.size())
         {
            if (std::none_of(sw.begin(), sw.end(), [&](const Rgb& r) { return SameColour(r.c, col); }))
               sw.push_back(Rgb{ { col[0], col[1], col[2] } });
            SetSwatches(sw);
         }
         else if (k >= 0)
         {
            std::copy(sw[k].c, sw[k].c + 3, col);
            ImGui::CloseCurrentPopup();
         }
         if (removed >= 0)
         {
            sw.erase(sw.begin() + removed);
            SetSwatches(sw);
         }
         MenuParts::EndPopup();
      }
}

// The window behind the grid button: every tool in its group with a tick, the strip shows the ticked ones.

void DrawToolPicker()
{
   if (!MenuParts::BeginPopup("##v2dtoolpick"))
      return;
   ParseStrip();
   // Header: the title, then the two set-alls as chips on the right.
   ImGui::AlignTextToFramePadding();
   ImGui::TextDisabled("%s", T("Tools on the strip"));
   {
      const char* a = T("Essentials");
      const char* b = T("All");
      const float pad = tok::view2d_essentials_scale * tok::space_2;
      const float wa = ImGui::CalcTextSize(a).x + pad, wb = ImGui::CalcTextSize(b).x + pad;
      Ui::SameRow();
      const float x = ImGui::GetWindowContentRegionMax().x - wa - wb - tok::space_1;
      Ui::ColumnAt(x);
      if (TextChip(L("Essentials##v2dpickess"), false, T("Show essentials only"), wa))
      {
         gView2DTools.clear();
         ParseStrip();
         sStripParsed = "\x01";
         SaveWorkspaceSettings();
      }
      FormParts::Inline(0.0f, tok::space_1);
      if (TextChip(L("All##v2dpickall"), false, T("Show all tools"), wb))
      {
         for (int i = 0; i < kToolCount; i++)
            sStripHidden[i] = false;
         SaveStrip();
      }
   }
   ImGui::Spacing();
   if (ListRow::BeginTable("##v2dpicktbl", tok::view2d_tool_picker_begin_table_layout, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings))
   {
      ImGui::TableNextRow();
      for (const std::vector<ToolGroup>& col : PickerColumns())
      {
         ImGui::TableNextColumn();
         for (const ToolGroup& g : col)
         {
            ImGui::TextDisabled("%s", T(g.name));
            for (int tool : g.tools)
            {
               int idx = -1;
               for (int i = 0; i < kToolCount; i++)
                  if (kTools[i].tool == tool)
                     idx = i;
               if (idx < 0)
                  continue;
               const bool on = !sStripHidden[idx];
               ImGui::PushID(idx);
               // The whole row is the toggle: the icon and name dim when the tool is off the strip.
               const char* name = T(ToolTitle(kTools[idx].tip));
               const float rh = ImGui::GetFrameHeight();
               const float rw = std::max(Ui::AvailW(), tok::view2d_tool_picker_gap + tok::space_2 + ImGui::CalcTextSize(name).x + tok::space_2);
               const ImVec2 rp = ImGui::GetCursorScreenPos();
               if (UiInteract::Hit("##row", ImVec2(rw, rh)))
               {
                  sStripHidden[idx] = on;
                  SaveStrip();
               }
               UiAudit::NoteKind("toggle", name);
               if (on)
                  UiAudit::NoteOn();
               ImDrawList* pdl = ImGui::GetWindowDrawList();
               if (ImGui::IsItemHovered())
                  LayerParts::RowHover(pdl, rp, ImVec2(rp.x + rw, rp.y + rh));
               const ImU32 ink = ImGui::GetColorU32(on ? ImGuiCol_Text : ImGuiCol_TextDisabled, on ? 1.0f : tok::view2d_ink_color_alpha_mul_sm);
               glyph::Draw(pdl, ImVec2(rp.x + tok::space_1 + tok::space_2, rp.y + rh * 0.5f), tok::icon_control, ink, kTools[idx].glyph);
               const ImVec2 tp(rp.x + tok::space_1 + tok::view2d_tool_picker_gap + tok::space_2, rp.y + (rh - ImGui::GetTextLineHeight()) * 0.5f);
               Surface::Text(pdl, tp, ink, name);
               UiAudit::NoteInk(0, tp, ImVec2(tp.x + ImGui::CalcTextSize(name).x, tp.y + ImGui::GetTextLineHeight()));
               ImGui::PopID();
            }
            Ui::Spacer(Ui::Space::S1);
         }
      }
      ImGui::EndTable();
   }
   MenuParts::EndPopup();
}

void DrawToolStrip(float h, Scene2DNode* doc)
{
   const int cols = StripColumns(h);
   const float w = StripWidth(cols);
   ImGui::BeginChild("##v2dtools", ImVec2(w, h), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
   Ui::PushItemGap(ImVec2(tok::space_1, tok::space_1));
   ImDrawList* dl = ImGui::GetWindowDrawList();
   ParseStrip();
   int shown = 0, lastSection = -1;
   bool openPicker = false;
   // The tools on show, in strip order; a drag reorders among them.
   std::vector<int> vis;
   for (int k = 0; k < (int)sStripOrder.size(); k++)
      if (!sStripHidden[sStripOrder[k]] || kTools[sStripOrder[k]].tool == sTool)
         vis.push_back(k);
   // One column is a list (the others slide aside); two or more is an icon grid (a drop swaps two icons).
   for (int v : ReorderDrag::Order("V2DTOOL", (int)vis.size(), cols == 1, cols > 1))
   {
      const int i = sStripOrder[vis[v]];
      if (cols == 1 && shown > 0 && kTools[i].section != lastSection)
      {
         // A hairline between sections, centred in its gap.
         const ImVec2 p = ImGui::GetCursorScreenPos();
         const float y = std::round(p.y + 0.5f * (tok::space_1 + 1.0f) - tok::space_1 * 0.5f);
         LayerParts::SectionRule(dl, p.x + tok::space_1, p.x + w - tok::space_1, y);
         Ui::Claim(ImVec2(w, tok::view2d_spacer_h_sm));
      }
      else if (cols > 1 && shown % cols != 0)
         FormParts::Inline(0.0f, tok::space_1);
      lastSection = kTools[i].section;
      shown++;
      ReorderDrag::Flow(v);
      if (IconChip(kTools[i].id, kTools[i].glyph, sTool == kTools[i].tool, Sc(T(kTools[i].tip))))
         sTool = kTools[i].tool;
      ReorderDrag::Item(v, nullptr);
   }
   if (const ReorderDrag::Move m = ReorderDrag::End())
   {
      const int from = vis[m.from], to = vis[m.to];
      if (m.swap)
         std::swap(sStripOrder[from], sStripOrder[to]);
      else
      {
         const int moved = sStripOrder[from];
         sStripOrder.erase(sStripOrder.begin() + from);
         sStripOrder.insert(sStripOrder.begin() + to, moved);
      }
      SaveStrip();
   }
   if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && MenuParts::RightPressed())
      openPicker = true;
   Ui::Claim(ImVec2(w, 0.0f));
   FgBgTile();
   if (cols == 1)
      Ui::Claim(ImVec2(w, 0.0f));
   else
      FormParts::Inline(0.0f, tok::space_1);
   if (IconChip("##v2dqm", IconsInfinite::QuickMask, doc->quickMask, T(doc->quickMask ? "Quick mask on (Q)" : "Quick mask (Q)")))
      ToggleQuickMask(doc);
   if (cols >= 3)
      FormParts::Inline(0.0f, tok::space_1);
   if (IconChip("##v2dmoretools", IconsInfinite::GridDots, false, T("More tools. Tick the ones to show")))
      openPicker = true;
   if (openPicker)
      ImGui::OpenPopup("##v2dtoolpick");
   DrawToolPicker();
   ImGui::PopStyleVar();
   EndChildSafe();
}

// Text centred on the chip row, so labels share the chips' centre line.

[[maybe_unused]] void RowLabel(const char* text)
   {
      Ui::CentreInRow centred(sRowH, ImGui::GetTextLineHeight());
      ImGui::TextDisabled("%s", text);
   }

bool FreeTransformOne(Scene2DNode* doc) { const Layer* a = Active(doc); return a != nullptr && sSel.size() == 1 && Flippable(*a) && !a->is3d; }

// Transform as one submenu on both right-click menus (Photoshop's Edit > Transform): turn or flip without

// starting Free Transform first. Groups turn and flip with everything in them.

void TransformSubMenu(Scene2DNode* doc)
{
   const Layer* a = Active(doc);
   const bool can = a != nullptr && !sSel.empty() && (Flippable(*a) || a->kind == Kind::Group);
   if (!MenuParts::SubMenu(T("Transform"), can))
      return;
   if (MenuParts::Item(T("Free Transform"), Keymap::Text(Keymap::Act::V2FreeTransform))) BeginFreeTransform(doc);
   // Again repeats the last turn or flip made from this menu on what is selected now.
   if (MenuParts::Item(T("Again"), nullptr, false, sLastXf != 0))
      sLastXf == 1 ? TurnSelection(doc, sLastXfDeg) : FlipSelection(doc, sLastXfVert);
   MenuParts::Separator();
   static const char* const kTurn[3] = { "Rotate 90° Clockwise", "Rotate 90° Counter Clockwise", "Rotate 180°" };
   static const float kTurnDeg[3] = { 90.0f, -90.0f, 180.0f };
   for (int i = 0; i < 3; i++)
      if (MenuParts::Item(T(kTurn[i])))
      {
         TurnSelection(doc, kTurnDeg[i]);
         RecordTransform(1, kTurnDeg[i], false);
      }
   MenuParts::Separator();
   for (int v = 0; v < 2; v++)
      if (MenuParts::Item(T(v == 0 ? "Flip Horizontal" : "Flip Vertical")))
      {
         FlipSelection(doc, v == 1);
         RecordTransform(2, 0.0f, v == 1);
      }
   MenuParts::EndMenu();
}

// Layer > Combine Shapes with two or more vector layers selected: they merge into the top one (PhotoCraft

// combine_shapes_*). One undo step; a refusal (locked layer, untransformable item) leaves nothing behind.

int SelectedVectorLayers(Scene2DNode* doc)
{
   int n = 0;
   for (int id : sSel)
      if (const Layer* l = doc->FindLayer(id); l != nullptr && l->kind == Kind::Vector)
         n++;
   return n;
}

void CombineShapes(Scene2DNode* doc, int op)
{
   const size_t undo0 = gUndoStack.size();
   PushUndoCheckpoint(kCombineNames[std::clamp(op, 0, 3)]);
   const int keep = doc->CombineShapeLayers(sSel, op);
   if (keep == 0)
   {
      RollbackUndoTo(undo0);
      return;
   }
   sSel = { keep };
   sItem = -1;
   Touch();
}

void CombineShapesSubMenu(Scene2DNode* doc)
{
   if (!MenuParts::SubMenu(T("Combine Shapes"), SelectedVectorLayers(doc) > 1))
      return;
   for (int i = 0; i < 4; i++)
      if (MenuParts::Item(T(kCombineNames[i])))
         CombineShapes(doc, i);
   MenuParts::EndMenu();
}

void AlignSubMenus(Scene2DNode* doc)
{
   static const char* const kAlignNames[6] = { "Left Edges", "Horizontal Centres", "Right Edges", "Top Edges", "Vertical Centres", "Bottom Edges" };
   if (MenuParts::SubMenu(T("Align"), !sSel.empty()))
   {
      bool content = false;   // a blank paint layer alone has nothing to line up
      for (int id : sSel)
      {
         float a[2], b[2];
         content = content || ContentBounds(doc, id, a, b);
      }
      for (int i = 0; i < 6; i++)
      {
         if (i == 3)
            MenuParts::Separator();
         if (ItemIf(T(kAlignNames[i]), content, T("The selected layers are empty")))
            Align(doc, i);
      }
      MenuParts::Separator();
      static const char* const kTo[3] = { "Align to Selection", "Align to Canvas", "Align to Key Object" };
      for (int i = 0; i < 3; i++)
         if (MenuParts::Item(T(kTo[i]), nullptr, sAlignTo == i))
            sAlignTo = i;
      MenuParts::EndMenu();
   }
   if (sSel.size() > 1 && MenuParts::SubMenu(T("Distribute")))
   {
      for (int i = 0; i < 6; i++)
      {
         if (i == 3)
            MenuParts::Separator();
         if (MenuParts::Item(T(kAlignNames[i])))
            Distribute(doc, i);
      }
      MenuParts::Separator();
      if (MenuParts::Item(T("Horizontal Spacing")))
         Distribute(doc, 6);
      if (MenuParts::Item(T("Vertical Spacing")))
         Distribute(doc, 7);
      // The key-object gap is a short list of choices: a menu holds verbs, not fields.
      if (MenuParts::SubMenu(T("Spacing"), sAlignTo == 2))
      {
         static const struct { const char* label; float gap; } kGaps[] = {
            { "None", 0.0f }, { "2 px", 2.0f }, { "4 px", 4.0f }, { "8 px", 8.0f }, { "16 px", 16.0f }, { "32 px", 32.0f }, { "64 px", 64.0f } };
         for (const auto& g : kGaps)
            if (MenuParts::Choice(T(g.label), sDistSpacing == g.gap))
               sDistSpacing = g.gap;
         MenuParts::EndMenu();
      }
      MenuParts::EndMenu();
   }
}

// Document crops from a menu: to the selection's box, or Trim to what the layers show (transparent edges cut).

void CropToSelection(Scene2DNode* doc)
{
   float lo[2], hi[2];
   if (!doc->SelectionBounds(lo, hi))
      return;
   PushUndoCheckpoint("Crop to selection");
   doc->CropTo(lo[0], lo[1], hi[0], hi[1]);
   sNeedFit = true;
   Touch();
}

void TrimDocument(Scene2DNode* doc)
{
   static int sTrimFrame = 1 << 27;
   float lo[2], hi[2];
   if (!doc->VisibleBounds(doc->ChildrenOf(0), ++sTrimFrame, lo, hi))
      return;
   const auto& d = doc->Doc();
   if (lo[0] <= 0 && lo[1] <= 0 && hi[0] >= d.w && hi[1] >= d.h)
      return;
   PushUndoCheckpoint("Trim");
   doc->CropTo(lo[0], lo[1], hi[0], hi[1]);
   sNeedFit = true;
   Touch();
}

// Trim based on a corner's colour (Photoshop's Trim > Top Left / Bottom Right Pixel Color): the edges that are

// exactly that colour, alpha included, are cut. A picture that is all that colour is left alone.

bool TrimByCornerColour(Scene2DNode* doc, bool bottomRight)
{
   static int sTrimColFrame = 1 << 26;
   doc->CookIfNeeded(++sTrimColFrame);
   std::vector<uint8_t> px;
   int w = 0, h = 0;
   if (!doc->ReadOutput(px, w, h) || w <= 0 || h <= 0 || px.size() < (size_t)w * h * params::view2d::kRgba)
      return false;
   // Rows come bottom first: document row y is texture row h - 1 - y.
   auto at = [&](int x, int y) { return &px[((size_t)(h - 1 - y) * w + x) * params::view2d::kRgba]; };
   uint8_t ref[params::view2d::kRgba];
   std::copy_n(bottomRight ? at(w - 1, h - 1) : at(0, 0), params::view2d::kRgba, ref);
   int x0 = w, y0 = h, x1 = -1, y1 = -1;
   for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
         if (!std::equal(ref, ref + 4, at(x, y)))
         {
            x0 = std::min(x0, x);
            y0 = std::min(y0, y);
            x1 = std::max(x1, x);
            y1 = std::max(y1, y);
         }
   if (x1 < 0 || (x0 == 0 && y0 == 0 && x1 == w - 1 && y1 == h - 1))
      return false;
   PushUndoCheckpoint("Trim");
   doc->CropTo((float)x0, (float)y0, (float)(x1 + 1), (float)(y1 + 1));
   sNeedFit = true;
   Touch();
   return true;
}

// Cmd-click a layer thumbnail (Photoshop): its pixels become the selection; Shift adds, Alt takes away.

void SelectLayerPixels(Scene2DNode* doc, int id, int op)
{
   static int sSelPxFrame = 1 << 28;
   SelStep("Select layer pixels");
   doc->SelectLayerPixels(id, op, ++sSelPxFrame);
}

void FreeTransformMenu(Scene2DNode* doc)
{
   const bool pulls = FreeTransformOne(doc) && CanWarp(doc);
   for (int m = kFreeScale; m < kFreeModes; m++)
   {
      const bool needsPull = m >= kFreeSkew;
      if (MenuParts::Item(T(kFreeModeNames[m]), nullptr, sFreeMode == m, !needsPull || pulls))
         sFreeMode = sFreeMode == m ? kFreeAny : m;
   }
   const Layer* a = Active(doc);
   // Warp bends the picture on a grid: the Mesh Warp tool, on a paint layer.
   if (MenuParts::Item(T("Warp"), nullptr, false, a != nullptr && sSel.size() == 1 && a->kind == Kind::Paint))
   {
      EndFreeTransform(doc, true);
      sTool = kMeshWarp;
   }
   // Warp styles (Photoshop's Warp presets) at a 50% bend, as one mesh warp step; the Mesh Warp tool edits it on.
   if (a != nullptr && sSel.size() == 1 && a->kind == Kind::Paint && MenuParts::SubMenu(T("Warp Style")))
   {
      for (int st = 1; st < Scene2DNode::kWarpStyleCount; st++)
         if (MenuParts::Item(T(Scene2DNode::WarpStyleName(st))))
         {
            EndFreeTransform(doc, true);
            PushUndoCheckpoint("Warp style");
            doc->WarpLayerStyle(a->id, st, 50.0f, 0.0f, 0.0f, false);
            Touch();
         }
      MenuParts::EndMenu();
   }
   MenuParts::Separator();
   if (MenuParts::Item(T("Rotate 180°"))) TurnSelection(doc, 180.0f);
   if (MenuParts::Item(T("Rotate 90° Clockwise"))) TurnSelection(doc, 90.0f);
   if (MenuParts::Item(T("Rotate 90° Counter Clockwise"))) TurnSelection(doc, -90.0f);
   MenuParts::Separator();
   if (MenuParts::Item(T("Flip Horizontal"))) FlipSelection(doc, false);
   if (MenuParts::Item(T("Flip Vertical"))) FlipSelection(doc, true);
   MenuParts::Separator();
   if (MenuParts::Item(T("Apply"), "Enter")) EndFreeTransform(doc, true);
   if (MenuParts::Item(T("Cancel"), "Esc")) EndFreeTransform(doc, false);
}

// A tick or a cross drawn in the last item, in the bar icons' ink.

void DrawTickCross(bool tick)
{
   const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
   glyph::Draw(ImGui::GetWindowDrawList(), ImVec2((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f), tok::icon_control, ImGui::GetColorU32(ImGuiCol_Text),
               tick ? IconsInfinite::Check : IconsInfinite::Close);
}

// Photoshop's transform options bar: where it is, how big against where it began, its angle; the mode; tick / cross.

void DrawFreeTransformBar(Scene2DNode* doc)
{
   auto next = []() { FormParts::Inline(0.0f, tok::space_1); };
   Layer* a = Active(doc);
   const Layer* b0 = nullptr;
   for (const Layer& b : sFreeT.before)
      if (a != nullptr && b.id == a->id)
         b0 = &b;
   if (FreeTransformOne(doc) && b0 != nullptr)
   {
      float bw = 1, bh = 1, m[6], cx, cy;
      doc->LayerBox(*a, bw, bh);
      doc->LayerMatrix(*a, m);
      Apply(m, bw * 0.5f, bh * 0.5f, cx, cy);
      float v[5] = { cx, cy, std::fabs(b0->sx) > 1e-6f ? a->sx / b0->sx * 100.0f : 100.0f,
                     std::fabs(b0->sy) > 1e-6f ? a->sy / b0->sy * 100.0f : 100.0f, a->angle };
      static const char* kId[5] = { "##ftx", "##fty", "##ftw", "##fth", "##fta" };
      static const char* kFmt[5] = { "X %.0f", "Y %.0f", "W %.1f%%", "H %.1f%%", "%.1f°" };
      static const float kSpeed[5] = { 1.0f, 1.0f, 0.5f, 0.5f, 0.5f };
      int changed = -1;
      for (int i = 0; i < 5; i++)
      {
         ImGui::SetNextItemWidth(kWellM);
         FieldWell::PushStyle();
         if (FieldWell::Drag<float>(kId[i], &v[i], kSpeed[i], 0.0f, 0.0f, kFmt[i]))
            changed = i;
         FieldWell::PopStyle();
         next();
      }
      if (changed >= 0)
      {
         if (changed == 2) a->sx = b0->sx * std::max(0.1f, v[2]) / 100.0f;
         if (changed == 3) a->sy = b0->sy * std::max(0.1f, v[3]) / 100.0f;
         if (changed == 4) a->angle = std::fmod(v[4] + 540.0f, 360.0f) - 180.0f;
         // The middle stays put (or goes where X / Y say).
         float m1[6], nx, ny;
         doc->LayerMatrix(*a, m1);
         Apply(m1, bw * 0.5f, bh * 0.5f, nx, ny);
         a->x += (changed == 0 ? v[0] : cx) - nx;
         a->y += (changed == 1 ? v[1] : cy) - ny;
         Touch();
      }
      BarDivider();
   }
   if (!FreeTransformOne(doc) || !CanWarp(doc))
      sFreeMode = std::min(sFreeMode, (int)kFreeRotate);
   BarCombo("##ftmode", &sFreeMode, kFreeModeNames, FreeTransformOne(doc) && CanWarp(doc) ? kFreeModes : kFreeSkew, kWellL);
   BarDivider();
   if (ActionButton::Draw("##ftok", ImVec2(kIconW, sRowH)))
      EndFreeTransform(doc, true);
   if (ImGui::IsItemHovered())
      HelpTip("%s", T("Apply (Enter)"));
   DrawTickCross(true);
   next();
   if (ActionButton::Draw("##ftno", ImVec2(kIconW, sRowH)))
      EndFreeTransform(doc, false);
   if (ImGui::IsItemHovered())
      HelpTip("%s", T("Cancel (Esc)"));
   DrawTickCross(false);
}

// Wells, combos and chips share one row height (the bar's sRowH): a well taller than its chips sat low and made

// the chips look like they floated.

void DrawContextBar(Scene2DNode* doc)
{
   Ui::PushFramePad(ImVec2(tok::space_2, std::max(tok::view2d_context_bar_min, (sRowH - ImGui::GetFontSize()) * 0.5f)));
   DrawContextBarItems(doc);
   ImGui::PopStyleVar();
}

void DrawContextBarItems(Scene2DNode* doc)
{
   auto gap = []() { BarDivider(); };
   auto next = []() { FormParts::Inline(0.0f, tok::space_1); };
   Layer* a = Active(doc);
   if (FreeTransformOn(doc))
   {
      DrawFreeTransformBar(doc);
      return;
   }
   if (sTool == kMove)
   {
      bool autoSel = sAutoSelect;
      // Checkbox and label sit on the chips' centre line; the cursor then returns to the row's top edge.
      const ImVec2 row0 = ImGui::GetCursorScreenPos();
      // In by the box's hit margin, so the hit area starts on the bar's edge, not past it.
      ImGui::SetCursorScreenPos(ImVec2(row0.x + CheckBox::HitMargin(), row0.y + (sRowH - CheckBox::Size()) * 0.5f));
      if (CheckBox::Box("##v2dauto", &autoSel))
         sAutoSelect = autoSel;
      ImGui::SetCursorScreenPos(ImVec2(ImGui::GetItemRectMax().x + tok::space_1, row0.y));
      CentredText(row0.y, T("Auto-select"));
      if (ImGui::IsItemClicked())
         sAutoSelect = !sAutoSelect;
      gap();
      // The 3D gizmo's modes: only with a 3D layer active. Greyed on a flat layer they read as a 2D Rotate that
      // will not turn on; a flat layer turns from just outside a corner handle, or in Free Transform.
      if (a != nullptr && a->is3d)
      {
         Ui::BeginDisabled(false);
         static const char* kModes[3] = { "Move##v2dgz0", "Rotate##v2dgz1", "Scale##v2dgz2" };
         static const char* kModeTip[3] = { "Move along X, Y or Z", "Rotate about X, Y or Z", "Scale the card" };
         for (int i = 0; i < 3; i++)
         {
            if (i > 0)
               next();
            if (TextChip(L(kModes[i]), sGizmoMode == i && a != nullptr && a->is3d, T(kModeTip[i])))
               sGizmoMode = i;
         }
         Ui::EndDisabled();
         gap();
      }
      static const char* kAlign[6] = { "##al0", "##al1", "##al2", "##al3", "##al4", "##al5" };
      static const char* kAlignTip[6] = { "Align left edges", "Align horizontal centres", "Align right edges",
                                          "Align top edges", "Align vertical centres", "Align bottom edges" };
      for (int i = 0; i < 6; i++)
      {
         if (i > 0)
            next();
         Ui::BeginDisabled(sSel.empty());
         const bool hit = ActionButton::Draw(kAlign[i], ImVec2(kIconW, sRowH));
         Ui::EndDisabled();
         if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            HelpTip("%s", T(kAlignTip[i]));
         // Drawn: a bar for the edge and two blocks lined up on it; bar at +-5 so bar + 10 pt block is centred in the chip.
         const ImVec2 bmin = ImGui::GetItemRectMin(), bmax = ImGui::GetItemRectMax();
         const ImVec2 c((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f);
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const ImU32 col = ImGui::GetColorU32(sSel.empty() ? ImGuiCol_TextDisabled : ImGuiCol_Text);
         LayerParts::AlignMark(dl, c, i, col);
         if (hit)
            Align(doc, i);
      }
      // Distribute: three bars, evenly spaced across (horizontal) or down (vertical).
      for (int i = 0; i < 2; i++)
      {
         next();
         Ui::BeginDisabled(sSel.size() < tok::view2d_disabled_limit);
         const bool hit = ActionButton::Draw(i == 0 ? "##dist0" : "##dist1", ImVec2(kIconW, sRowH));
         Ui::EndDisabled();
         if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            HelpTip("%s", T(i == 0 ? "Distribute horizontally" : "Distribute vertically"));
         const ImVec2 bmin = ImGui::GetItemRectMin(), bmax = ImGui::GetItemRectMax();
         const ImVec2 c((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f);
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const ImU32 col = ImGui::GetColorU32(sSel.size() < tok::view2d_color_limit ? ImGuiCol_TextDisabled : ImGuiCol_Text);
         LayerParts::DistributeMark(dl, c, i != 0, col);
         if (hit)
            Distribute(doc, kBarDistribute[i]);   // the bar's two: centres across, centres down
      }
      {
         gap();
         const bool canFlip = a != nullptr && !sSel.empty() && (Flippable(*a) || a->kind == Kind::Group);
         Ui::BeginDisabled(!canFlip);
         if (TextChip(L("Flip H##v2dfh"), false, T("Flip horizontal")))
            FlipSelection(doc, false);
         next();
         if (TextChip(L("Flip V##v2dfv"), false, T("Flip vertical")))
            FlipSelection(doc, true);
         Ui::EndDisabled();
      }
   }
   else if (sTool == kCrop && sCropOn)
   {
      char dims[64];
      int qw = 0, qh = 0;
      if (sCropPersp && Scene2DNode::PerspectiveCropSize(CropQuadF(), doc->Doc().w * 0.5f, doc->Doc().h * 0.5f, 0, 0, qw, qh))
         std::snprintf(dims, sizeof(dims), "%d x %d", qw, qh);
      else
         std::snprintf(dims, sizeof(dims), "%d x %d", (int)std::fabs(sCrop[2] - sCrop[0]), (int)std::fabs(sCrop[3] - sCrop[1]));
      const float rowTop = ImGui::GetCursorScreenPos().y;
      CentredText(rowTop, dims);
      gap();
      static const char* kRatio[7] = { "Free", "Original", "1:1", "4:3", "3:2", "16:9", "9:16" };
      if (TextChip(L("Perspective##v2dcpersp"), sCropPersp, T("Drag four corners onto a slanted rectangle; it becomes the document")))
      {
         if (!sCropPersp)
            StartCropQuad();
         sCropPersp = !sCropPersp;
         sCropNote.clear();
      }
      next();
      if (!sCropPersp)
      {
         if (BarCombo("##v2dcratio", &sCropRatio, kRatio, (int)std::size(kRatio), kWellM))
            FitCropRatio(doc);
         next();
         BarSlider("##v2dcangle", &sCropAngle, params::view2d::crop_angle_lo, params::view2d::crop_angle_hi, "Angle %.1f°", kWellM);
         next();
         if (TextChip(L("Straighten##v2dcstr"), sCropStraighten, T("Draw a line along what should be level")))
            sCropStraighten = !sCropStraighten;
         next();
      }
      if (TextChip(L("Thirds##v2dthirds"), sCropThirds, T("Rule of thirds guides")))
         sCropThirds = !sCropThirds;
      next();
      if (TextChip(L("Darken##v2dcdark"), sCropDarken, T("Dim outside the crop")))
         sCropDarken = !sCropDarken;
      next();
      if (TextChip(L("Reveal##v2dcrev"), sCropReveal, T("Show outside the crop")))
         sCropReveal = !sCropReveal;
      next();
      if (TextChip(L("Delete##v2dcdel"), sCropDelete, T("Delete Cropped Pixels: paint layers lose what lies outside; type and node layers stay whole")))
         sCropDelete = !sCropDelete;
      if (!sCropPersp)
      {
         next();
         if (TextChip(L("Fill##v2dcfill"), sCropFill, T("Content-Aware: rebuild what the crop uncovers from the active layer")))
            sCropFill = !sCropFill;
      }
      gap();
      if (!sCropPersp)
      {
         float* const pt[3] = { &sCropTarget[0], &sCropTarget[1], &sCropTarget[2] };
         const char* const ft[3] = { "W %.0f", "H %.0f", "%.0f ppi" };
         DragMulti(T("Target"), pt, ft, params::view2d::crop_target_fields, 1.0f, 0.0f, params::view2d::size_def, nullptr, nullptr, true);
         gap();
      }
      if (!sCropNote.empty())
      {
         ImGui::TextUnformatted(sCropNote.c_str());
         next();
      }
      if (TextChip(L("Apply##v2dcropok"), false, T("Crop the document (Enter)")) && CropBoxOk())
      {
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint("Crop document");
         if (ApplyCrop(doc))
         {
            sCropOn = false;
            sTool = kMove;
            sNeedFit = true;
         }
         else
            RollbackUndoTo(undo0);
      }
      next();
      if (TextChip(L("Cancel##v2dcropno"), false, T("Esc")))
      {
         sCropOn = false;
         sTool = kMove;
      }
   }
   else if (PixelTool(sTool))
      DrawPixelBar(doc);
   else if (VectorTool(sTool))
      DrawVectorBar(doc);
   else if (sTool == kText)
      DrawTextBar(doc);
   else
   {
      if (TextChip(L("Fit##v2dfit"), false, Sc(T("Fit on screen (Ctrl+0)"))))
         FitView(doc);
      next();
      if (TextChip("100%##v2d100", false, Sc(T("Actual pixels (Ctrl+1)"))))
      {
         sZoom = 1.0f;
         sPan = ImVec2(0, 0);
      }
   }
}

void DrawHeader(Scene2DNode* doc)
{
   const float availW = Ui::AvailW();
   const float startX = ImGui::GetCursorPosX();
   if (sTool != kCrop)
   {
      sCropOn = sCropStraighten = sCropPersp = false;
      sCropAngle = 0.0f;
      sCropNote.clear();
   }
   if (sTool != kLasso)
      sPoly.clear();
   if (sTool != kPen && sPenItem >= 0)
      FinishPen(doc);
   if (sTool != kText && sTextEdit != 0)
      EndTextEdit(doc);
   // Right cluster first, so the bar knows its room: [Convert] [Render] [Layers], right-aligned on the bar's row.
   const char* renderL = L("Render##v2drender");
   const char* convertL = L("Convert##v2dconvert");
   auto chipW = [](const char* l) { return ImGui::CalcTextSize(l, ImGui::FindRenderedTextEnd(l)).x + tok::view2d_header_ratio * tok::space_2; };
   const float rightW = (doc->panelOnly ? chipW(convertL) + tok::space_1 : 0.0f) + chipW(renderL) + tok::view2d_right_w_ratio * (tok::space_1 + sChip);
   const float rowTop = ImGui::GetCursorScreenPos().y;
   const float barRoom = availW - rightW - (tok::view2d_header_ratio * tok::space_2 + 1.0f);   // one bar divider before the right cluster
   // A bar wider than its room is clipped at a chip edge-free boundary and a "..." chip opens the whole bar.
   static float sBarW = 0.0f;
   const bool overflow = sBarW > barRoom;
   const float barX = ImGui::GetCursorScreenPos().x;
   if (overflow)
   {
      const float room = std::max(0.0f, barRoom - chipW(L("More..##v2dmore")) - tok::space_1);
      float clipW = 0.0f;   // the last whole group that fits; none fits: the bar is all in More..
      for (float c : sBarCutsPrev)
         if (c <= room)
            clipW = std::max(clipW, c);
      ImGui::BeginChild("##v2dbarclip", ImVec2(std::max(1.0f, clipW), sRowH), ImGuiChildFlags_None,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
      const ImGuiID before = ImGui::GetItemID();
      sBarCuts.clear();
      sBarCutting = true;
      sBarCutX0 = barX;
      DrawContextBar(doc);
      sBarCutting = false;
      sBarCutsPrev.swap(sBarCuts);
      sBarW = ImGui::GetItemID() != before ? ImGui::GetItemRectMax().x - barX : 0.0f;   // an empty bar (Pick) is 0 wide, not the last item's edge
      EndChildSafe();
      FormParts::Inline(0.0f, tok::space_1);
      if (TextChip(L("More..##v2dmore"), false, T("The rest of the bar")))
         ImGui::OpenPopup("##v2dbarmore");
      // The popover holds only what the clipped bar left out, never a second copy of the whole bar: the same bar,
      // drawn shifted left past the groups already shown (and the divider after them) and clipped to the rest.
      // It hangs under the chip, right edges aligned, so it never covers the bar or the canvas's top-left.
      const ImVec2 moreMx = ImGui::GetItemRectMax();
      const float skip = clipW > 0.0f ? clipW + tok::view2d_header_ratio * tok::space_2 + tok::view2d_spacer_w : 0.0f;
      const float restW = std::max(1.0f, sBarW - skip);
      ImGui::SetNextWindowPos(ImVec2(moreMx.x, moreMx.y + tok::space_1), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
      if (MenuParts::BeginPopup("##v2dbarmore"))
      {
         const ImVec2 o = ImGui::GetCursorScreenPos();
         ImGui::PushClipRect(o, ImVec2(o.x + restW, o.y + sRowH), true);   // the shown part stays out of reach too
         ImGui::SetCursorScreenPos(ImVec2(o.x - skip, o.y));
         DrawContextBar(doc);
         ImGui::PopClipRect();
         ImGui::SetCursorScreenPos(o);
         Ui::Claim(ImVec2(restW, sRowH));
#ifdef IMGUI_ENABLE_TEST_ENGINE
         View2DMoreProbe& bp = View2DMoreProbes()["##barmore"];
         bp.frame = ImGui::GetFrameCount();
         bp.open = true;
         bp.winPos = ImGui::GetCurrentWindow()->Pos;
         bp.winW = ImGui::GetCurrentWindow()->Size.x;
         bp.contentW = ImGui::GetCurrentWindow()->ContentSize.x;
         bp.restW = restW;
         bp.barW = sBarW;
         bp.barBottom = rowTop + sRowH;
#endif
         MenuParts::EndPopup();
      }
      BarDivider();   // the clipped bar ends in "More.."; a divider, not a loose gap, sets the right cluster apart
   }
   else
   {
      const ImGuiID before = ImGui::GetItemID();
      sBarCuts.clear();
      sBarCutting = true;
      sBarCutX0 = barX;
      DrawContextBar(doc);
      sBarCutting = false;
      sBarCutsPrev.swap(sBarCuts);
      sBarW = ImGui::GetItemID() != before ? ImGui::GetItemRectMax().x - barX : 0.0f;   // an empty bar (Pick) is 0 wide, not the last item's edge
   }
   FormParts::Inline();
   ImGui::SetCursorScreenPos(ImVec2(std::max(ImGui::GetCursorScreenPos().x, ImGui::GetWindowPos().x + startX + availW - rightW), rowTop));
   if (doc->panelOnly)
   {
      if (ActionButton::Draw(convertL, ImVec2(chipW(convertL), sRowH)))
         sPending.what = Pending::Convert;
      if (ImGui::IsItemHovered())
         HelpTip("%s", T("Put this document on the canvas"));
      FormParts::Inline(0.0f, tok::space_1);
   }
   Ui::BeginDisabled(gOfflineRender.active);
   if (ActionButton::Draw(renderL, ImVec2(chipW(renderL), sRowH)))
      ImGui::OpenPopup("##v2drendermenu");
   Ui::EndDisabled();
   if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      HelpTip("%s", Sc(T("Render an image (F12) or the animation (Ctrl+F12)")));
   if (MenuParts::BeginPopup("##v2drendermenu"))
   {
      if (MenuParts::Item(T("Image"), Keymap::Text(Keymap::Act::V2RenderImage)))
         sPending.what = Pending::RenderImage;
      if (MenuParts::Item(T("Animation"), Keymap::Text(Keymap::Act::V2RenderAnim)))
         sPending.what = Pending::RenderAnim;
      MenuParts::EndPopup();
   }
   FormParts::Inline(0.0f, tok::space_1);
   if (IconChip("##v2dside", IconsInfinite::Layers, sSideOpen, T("Layers and properties"))) sSideOpen = !sSideOpen;
   FormParts::Inline(0.0f, tok::space_1);
   if (IconChip("##v2ddockfill", IconsInfinite::PopOut, gView2DDock == 4, ViewDockFillTip())) ViewDockToggleFill(2);
}

// The bottom row: zoom out / in, the zoom itself (click it to type one), Fit and 1:1, then the document facts.

void DrawStatus(Scene2DNode* doc)
{
   const Scene2DNode::Document& d = doc->Doc();
   auto next = []() { FormParts::Inline(0.0f, tok::space_1); };
   float row0Y = 0.0f;
   const ImVec2 mid((sViewMn.x + sViewMx.x) * 0.5f, (sViewMn.y + sViewMx.y) * 0.5f);
   if (ZoomChip("##v2dzout", false, Sc(T("Zoom out (Ctrl+-)"))))
      ZoomAt(doc, 0.8f, mid);
   row0Y = ImGui::GetItemRectMin().y;   // every later item and the text share this chip's top edge
   next();
   float pct = sZoom * 100.0f;
   ImGui::SetNextItemWidth(kWellS);
   FieldWell::PushStyle();
   Ui::PushFramePad(ImVec2(tok::space_2, (sRowH - ImGui::GetFontSize()) * 0.5f));
   const bool zoomTyped = FieldWell::InputFloat("##v2dzoompct", &pct, "%.0f%%", ImGuiInputTextFlags_EnterReturnsTrue);
   ImGui::PopStyleVar();
   if (zoomTyped)
      ZoomAt(doc, std::clamp(pct, 1.0f, kZoomMax * 100.0f) / 100.0f / sZoom, mid);
   FieldWell::PopStyle();
   if (ImGui::IsItemHovered())
      HelpTip("%s", T("Zoom - type a percentage"));
   next();
   if (ZoomChip("##v2dzin", true, Sc(T("Zoom in (Ctrl++)"))))
      ZoomAt(doc, 1.25f, mid);
   next();
   if (TextChip(L("Fit##v2dstfit"), false, Sc(T("Fit on screen (Ctrl+0)"))))
      FitView(doc);
   next();
   if (TextChip("1:1##v2dst11", false, Sc(T("Actual pixels (Ctrl+1)"))))
   {
      sZoom = 1.0f;
      sPan = ImVec2(0, 0);
   }
   FormParts::Inline(0.0f, tok::space_3);
   char buf[200];
   if (sMouseIn)
      std::snprintf(buf, sizeof(buf), "%d x %d   %s, %s   %s", d.w, d.h, UiFmt::F0(sMouseDoc.x).c, UiFmt::F0(sMouseDoc.y).c, UiFmt::Ms(doc->CookMs()).c);
   else
      std::snprintf(buf, sizeof(buf), "%d x %d   %s", d.w, d.h, UiFmt::Ms(doc->CookMs()).c);
   CentredText(row0Y, buf);
}

// ---- layers list ------------------------------------------------------

void DrawThumb(ImDrawList* dl, Scene2DNode* doc, const Layer& l, ImVec2 p, ImVec2 sz)
{
   // ui-content-begin: 2D canvas: the layer's picture
   dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y), tok::U32(tok::backdrop_base, app::IsThemeLight()), tok::radius_cell);
   // ui-content-end
   if (l.kind == Kind::Group)
   {
      glyph::Draw(dl, ImVec2(p.x + sz.x * 0.5f, p.y + sz.y * 0.5f), tok::icon_control, ImGui::GetColorU32(ImGuiCol_Text), IconsInfinite::Folder);
      return;
   }
   if (l.kind == Kind::Adjust)
   {
      glyph::Draw(dl, ImVec2(p.x + sz.x * 0.5f, p.y + sz.y * 0.5f), tok::icon_control, ImGui::GetColorU32(ImGuiCol_Text), IconsInfinite::ShadeSolid);
      return;
   }
   if (l.kind == Kind::Fill)
   {
      const ImU32 ca = ImGui::GetColorU32(ImVec4(l.colorA[0], l.colorA[1], l.colorA[2], 1.0f));
      const ImU32 cb = ImGui::GetColorU32(ImVec4(l.colorB[0], l.colorB[1], l.colorB[2], 1.0f));
      if (l.fillType == 0)
         // ui-content-begin: 2D canvas: the layer's picture
         dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y), ca, tok::radius_cell);
         // ui-content-end
      else
         dl->AddRectFilledMultiColor(p, ImVec2(p.x + sz.x, p.y + sz.y), ca, ca, cb, cb);
      return;
   }
   if (l.kind == Kind::Paint)
   {
      DrawChecker(dl, p, ImVec2(p.x + sz.x, p.y + sz.y));
      const unsigned ptex = doc->PaintTexture(l.id);
      const float pw = (float)std::max(1, l.pw), ph = (float)std::max(1, l.ph);
      // Cropped to what the layer holds (Affinity, Procreate): a small cut-out fills the thumbnail instead of
      // sitting as a speck in a document-sized square. A little margin keeps its edge off the frame.
      float r[4];
      ContentRect(doc, l, r);
      const float m = std::max(r[2] - r[0], r[3] - r[1]) * tok::view2d_m_ratio;
      r[0] = std::max(0.0f, r[0] - m), r[1] = std::max(0.0f, r[1] - m);
      r[2] = std::min(pw, r[2] + m), r[3] = std::min(ph, r[3] + m);
      const float cw = std::max(1.0f, r[2] - r[0]), ch = std::max(1.0f, r[3] - r[1]);
      const float k = std::min(sz.x / cw, sz.y / ch);
      const ImVec2 c(p.x + sz.x * 0.5f, p.y + sz.y * 0.5f), h(cw * k * 0.5f, ch * k * 0.5f);
      if (ptex != 0)
         Thumb::Add(dl, (ImTextureID)(intptr_t)ptex, ImVec2(c.x - h.x, c.y - h.y), ImVec2(c.x + h.x, c.y + h.y),
                      ImVec2(r[0] / pw, 1.0f - r[1] / ph), ImVec2(r[2] / pw, 1.0f - r[3] / ph));
      return;
   }
   if (l.kind == Kind::Vector || l.kind == Kind::Text)
   {
      DrawChecker(dl, p, ImVec2(p.x + sz.x, p.y + sz.y));
      const unsigned vtex = doc->VectorTexture(l.id);
      float vw = 1, vh = 1;
      doc->LayerBox(l, vw, vh);
      const float k = std::min(sz.x / std::max(1.0f, vw), sz.y / std::max(1.0f, vh));
      const ImVec2 c(p.x + sz.x * 0.5f, p.y + sz.y * 0.5f), h(vw * k * 0.5f, vh * k * 0.5f);
      if (vtex != 0)
         Thumb::Add(dl, (ImTextureID)(intptr_t)vtex, ImVec2(c.x - h.x, c.y - h.y), ImVec2(c.x + h.x, c.y + h.y), ImVec2(0, 1), ImVec2(1, 0));
      return;
   }
   INode* src = doc->Source(l);
   const unsigned tex = src != nullptr ? src->GetOutputTexture() : 0;
   if (tex == 0)
   {
      // ui-content-begin: 2D canvas: the layer's picture
      dl->AddLine(p, ImVec2(p.x + sz.x, p.y + sz.y), tok::U32(tok::record));
      // ui-content-end
      return;
   }
   const float sw = (float)std::max(1, src->GetOutputWidth()), sh = (float)std::max(1, src->GetOutputHeight());
   const float k = std::min(sz.x / sw, sz.y / sh);
   const ImVec2 c(p.x + sz.x * 0.5f, p.y + sz.y * 0.5f), h(sw * k * 0.5f, sh * k * 0.5f);
   Thumb::Add(dl, (ImTextureID)(intptr_t)tex, ImVec2(c.x - h.x, c.y - h.y), ImVec2(c.x + h.x, c.y + h.y), ImVec2(0, 1), ImVec2(1, 0));
}

[[maybe_unused]] int CountRows(Scene2DNode* doc, int parent)
   {
      int n = 0;
      for (int id : doc->ChildrenOf(parent))
         if (const Layer* l = doc->FindLayer(id))
            n += 1 + (l->kind == Kind::Group && l->open ? CountRows(doc, id) : 0);
      return n;
   }

// Select > Find Layers / Isolate Layers: a row shows when it matches (its name holds the find text, it is one of

// the isolated layers), or when a layer inside it does.

bool RowShown(Scene2DNode* doc, const Layer& l)
{
   const bool finding = sLayerFindOn && sLayerFind[0] != 0;
   if (sIsolated.empty() && !finding)
      return true;
   bool self = sIsolated.empty() || std::find(sIsolated.begin(), sIsolated.end(), l.id) != sIsolated.end();
   if (self && finding)
   {
      std::string name = LayerName(l), want = sLayerFind;
      for (char& ch : name) ch = (char)std::tolower((unsigned char)ch);
      for (char& ch : want) ch = (char)std::tolower((unsigned char)ch);
      self = name.find(want) != std::string::npos;
   }
   if (self)
      return true;
   for (int kid : doc->ChildrenOf(l.id))
      if (const Layer* k = doc->FindLayer(kid); k != nullptr && RowShown(doc, *k))
         return true;
   return false;
}

// The one menu for a layer: right-click it on the canvas (the layer under the cursor) or on its row in the Layers

// list (owner review 2026-11-28: one menu per thing, in the 3D View's shape). Twelve rows at most: Rename, the

// clipboard rows, the families as submenus, Delete last. A row that does not fit this layer is greyed, never left

// out, so the menu reads the same on every layer.

void LayerMenu(Scene2DNode* doc, Layer* l)
{
   const int id = l->id;
   const bool adj = l->kind == Kind::Adjust, grp = l->kind == Kind::Group;
   const bool paint = l->kind == Kind::Paint, text = l->kind == Kind::Text, vec = l->kind == Kind::Vector;
   const bool node = l->kind == Kind::Node, fill = l->kind == Kind::Fill;
   const bool pic = !adj;   // a picture: merges, effects and output apply; an adjustment is a setting
   const bool masked = !grp;   // a group takes no pixel mask of its own
   if (MenuParts::Item(T("Rename"), Keymap::Text(Keymap::Act::V2Rename)))
   {
      sRename = id;
      std::snprintf(sRenameBuf, sizeof(sRenameBuf), "%s", LayerName(*l).c_str());
   }
   MenuParts::Separator();
   if (MenuParts::Item(T("Cut"), Keymap::Text(Keymap::Act::V2Cut))) sPending.what = Pending::Cut;
   if (MenuParts::Item(T("Copy"), Keymap::Text(Keymap::Act::V2Copy))) sPending.what = Pending::Copy;
   if (MenuParts::Item(T("Paste"), Keymap::Text(Keymap::Act::V2Paste), false, CanPaste())) sPending.what = Pending::Paste;
   if (MenuParts::Item(grp ? T("Duplicate Group") : adj ? T("Duplicate Adjustment") : T("Duplicate Layer"), Keymap::Text(Keymap::Act::V2DuplicateLayer)))
      sPending.what = Pending::Duplicate;
   MenuParts::Separator();
   // Edit: the layer's own editor, the copies of what it holds, and the pixel edits.
   if (MenuParts::SubMenu(T("Edit")))
   {
      if (text)
      {
         if (MenuParts::Item(T("Edit Text"), nullptr, false, sSel.size() == 1)) BeginTextEdit(doc, id);
      }
      else if (vec)
      {
         if (MenuParts::Item(T("Edit Vector Points (A)"), nullptr, sTool == kNode))
         {
            sTool = kNode;
            sVecTarget = 0;
            if (sItem < 0 && !l->shapes.empty())
            {
               sItem = (int)l->shapes.size() - 1;
               sItemLayer = id;
            }
         }
      }
      else if (adj)
      {
         const std::string key = "v2dadj/" + std::to_string(sDocUid) + "/" + std::to_string(id);
         if (MenuParts::Item(T("All Settings"), nullptr, SettingsWindow::IsOpen(key)))
            SettingsWindow::Toggle(key);
      }
      else if (fill)
      {
         if (MenuParts::Item(T("Edit Fill...")))
         {
            sTab = 1;
            sSideOpen = true;
         }
      }
      if (MenuParts::Item(T("Layer Effects & Styles..."), nullptr, false, pic))
      {
         sTab = 1;
         sSideOpen = true;
      }
      MenuParts::Separator();
      if (MenuParts::Item(T("Copy Merged"), Keymap::Text(Keymap::Act::V2CopyMerged), false, pic)) sPending.what = Pending::CopyMerged;
      if (MenuParts::Item(T("Copy Effects"), nullptr, false, pic && !l->effects.empty())) CopyLayerEffects(*l);
      if (MenuParts::Item(T("Paste Effects"), nullptr, false, pic && HasCopiedEffects())) PasteLayerEffects(doc, id);
      if (MenuParts::SubMenu(T("Duplicate To")))
      {
         // Photoshop's Duplicate Layer > Destination: another open document, or a new one.
         const GraphNode* self = DocGraphNode();
         for (GraphNode& gn : gNodes)
            if (&gn != self && dynamic_cast<Scene2DNode*>(gn.node.get()) != nullptr)
               if (MenuParts::Item((DocLabel(&gn) + "##v2ddupto" + std::to_string(gn.uid)).c_str()))
               {
                  sPending.what = Pending::DupToDoc;
                  sPending.uid = gn.uid;
               }
         MenuParts::Separator();
         if (MenuParts::Item(T("New Document")))
         {
            sPending.what = Pending::DupToDoc;
            sPending.uid = 0;
         }
         MenuParts::EndMenu();
      }
      MenuParts::Separator();
      if (MenuParts::Item(T("Select Layer Pixels"), nullptr, false, !fill && !adj)) SelectLayerPixels(doc, id, Scene2DNode::kSelNew);
      if (MenuParts::Item(T("Fill..."), Keymap::Text(Keymap::Act::V2Fill), false, doc->HasSelection() || paint)) sFillAsk = true;
      // Offset by half with wrap: the tile's edges meet in the middle, where a seam shows and can be painted out.
      if (MenuParts::Item(T("Offset Half, Wrapped"), nullptr, false, paint))
      {
         PushUndoCheckpoint("Offset layer");
         doc->OffsetPixels(id, l->pw / 2, l->ph / 2, true);
      }
      if (MenuParts::Item(T("Upscale 2x"), nullptr, false, pic && !grp))
      {
         PushUndoCheckpoint("Upscale 2x");
         if (doc->UpscaleLayer2x(id) > 0)
            Touch();
      }
      if (MenuParts::Item(T("Colorize"), nullptr, false, pic && !grp))
      {
         PushUndoCheckpoint("Colorize");
         if (doc->ColorizeLayer(id) > 0)
            Touch();
      }
      Shape* pk = vec ? PickedItem(doc) : nullptr;
      if (MenuParts::SubMenu(T("Deform Shape"), pk != nullptr && pk->type != Shape::kSvg))
      {
         if (MenuParts::Item(T("Subdivide Path"))) { PushUndoCheckpoint("Subdivide path"); Scene2DNode::SubdividePath(*pk); sTool = kNode; Touch(); }
         if (MenuParts::Item(T("Simplify Path"), nullptr, false, pk->type == Shape::kPath)) { PushUndoCheckpoint("Simplify path"); Scene2DNode::SimplifyShape(*pk, 1.0f); sTool = kNode; Touch(); }
         if (MenuParts::Item(T("Wave"))) { PushUndoCheckpoint("Wave deform"); Scene2DNode::DeformShape(*pk, 0, 18.0f, 2.0f); sTool = kNode; Touch(); }
         if (MenuParts::Item(T("Roughen"))) { PushUndoCheckpoint("Roughen deform"); Scene2DNode::DeformShape(*pk, 1, 10.0f, 2.0f); sTool = kNode; Touch(); }
         if (MenuParts::Item(T("Twist"))) { PushUndoCheckpoint("Twist deform"); Scene2DNode::DeformShape(*pk, 2, 24.0f, 1.5f); sTool = kNode; Touch(); }
         if (MenuParts::Item(T("Bulge"))) { PushUndoCheckpoint("Bulge deform"); Scene2DNode::DeformShape(*pk, 3, 28.0f, 1.0f); sTool = kNode; Touch(); }
         MenuParts::EndMenu();
      }
      if (MenuParts::Item(T("Reset Distort"), nullptr, false, l->warpOn))
      {
         PushUndoCheckpoint("Reset distort");
         l->warpOn = false;
         std::fill(l->warp, l->warp + 8, 0.0f);
         Touch();
      }
      TypeMenu(doc);
      MenuParts::Separator();
      MenuParts::Check(T("Add \"copy\" to Copies"), &Scene2DNode::sCopySuffix);
      MenuParts::Check(T("Default Masks on Fill Layers"), &Scene2DNode::sDefaultFillMasks);
      MenuParts::EndMenu();
   }
   TransformSubMenu(doc);
   // Arrange: where the layer sits (stack, alignment) and what it is grouped, clipped or linked with.
   if (MenuParts::SubMenu(T("Arrange")))
   {
      if (MenuParts::Item(T("Bring to Front"), Keymap::Text(Keymap::Act::V2BringToFront), false, CanRestack(doc, 3))) Restack(doc, 3);
      if (MenuParts::Item(T("Bring Forward"), Keymap::Text(Keymap::Act::V2BringForward), false, CanRestack(doc, 1))) Restack(doc, 1);
      if (MenuParts::Item(T("Send Backward"), Keymap::Text(Keymap::Act::V2SendBackward), false, CanRestack(doc, 0))) Restack(doc, 0);
      if (MenuParts::Item(T("Send to Back"), Keymap::Text(Keymap::Act::V2SendToBack), false, CanRestack(doc, 2))) Restack(doc, 2);
      if (MenuParts::Item(T("Reverse"), nullptr, false, sSel.size() > 1))
      {
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint("Reverse layers");
         if (!doc->ReverseLayers(sSel))
            RollbackUndoTo(undo0);
         Touch();
      }
      MenuParts::Separator();
      AlignSubMenus(doc);
      CombineShapesSubMenu(doc);
      MenuParts::Separator();
      if (MenuParts::Item(T("Group Layers"), Keymap::Text(Keymap::Act::V2Group))) sPending.what = Pending::Group;
      if (MenuParts::Item(T("Group from Layers..."), nullptr, false, !sSel.empty())) sGroupAsk = true;
      if (MenuParts::Item(T("Ungroup"), Keymap::Text(Keymap::Act::V2Ungroup), false, grp)) sPending.what = Pending::Ungroup;
      if (MenuParts::Item(l->clip ? T("Release Clipping Mask") : T("Create Clipping Mask"), Keymap::Text(Keymap::Act::V2ClipMask)))
      {
         PushUndoCheckpoint("Clipping mask");
         l->clip = !l->clip;
         Touch();
      }
      LinkItems(doc);
      MenuParts::EndMenu();
   }
   // Mask: pixel and vector masks, one family.
   if (MenuParts::SubMenu(T("Mask"), masked))
   {
      if (MenuParts::Item(T("Add Layer Mask"), nullptr, false, !l->HasPixelMask()))
         sPending.what = doc->HasSelection() ? Pending::MaskFromSel : Pending::AddMask;
      if (MenuParts::Item(T("Mask from Selection"), nullptr, false, doc->HasSelection())) sPending.what = Pending::MaskFromSel;
      if (MenuParts::Item(T("Hide Selection"), nullptr, false, doc->HasSelection() && !l->HasPixelMask())) sPending.what = Pending::HideSel;
      if (MenuParts::Item(T("Mask from Transparency"), nullptr, false, paint)) sPending.what = Pending::MaskFromAlpha;
      if (MenuParts::Item(T("Mask All Objects"), nullptr, false, !doc->AiSelectWaiting())) sPending.what = Pending::MaskObjects;
      if (MenuParts::Item(T("Delete Layer Mask"), nullptr, false, l->HasPixelMask())) sPending.what = Pending::RemoveMask;
      MenuParts::Separator();
      if (MenuParts::Item(T("Add Vector Mask"), nullptr, false, !l->hasVMask)) sPending.what = Pending::AddVMask;
      if (MenuParts::Item(T("Edit Vector Mask"), nullptr, l->hasVMask && sVecTarget == 1 && Active(doc) == l, l->hasVMask))
      {
         sEditMask = sEditFxMask = false;
         sVecTarget = 1;
         sItem = l->vmask.empty() ? -1 : (int)l->vmask.size() - 1;
         sItemLayer = id;
         if (!VectorTool(sTool))
            sTool = l->vmask.empty() ? kPen : kNode;
      }
      if (MenuParts::Item(T("Invert Vector Mask"), nullptr, l->vmaskInvert, l->hasVMask))
      {
         PushUndoCheckpoint("Invert vector mask");
         l->vmaskInvert = !l->vmaskInvert;
         Touch();
      }
      if (MenuParts::Item(T("Delete Vector Mask"), nullptr, false, l->hasVMask)) sPending.what = Pending::RemoveVMask;
      MenuParts::EndMenu();
   }
   // Merge: Photoshop's merges, the picture as it looks into one pixel layer.
   if (MenuParts::SubMenu(T("Merge")))
   {
      if (sSel.size() > 1 ? MenuParts::Item(T("Merge Layers"), Keymap::Text(Keymap::Act::V2MergeDown))
                          : MenuParts::Item(T("Merge Down"), Keymap::Text(Keymap::Act::V2MergeDown), false, LayerUnder(doc, id) != 0))
         sPending.what = Pending::MergeDown;
      const Layer* under = doc->FindLayer(LayerUnder(doc, id));
      if (MenuParts::Item(T("Apply to Layer Below"), nullptr, false, adj && sSel.size() <= 1 && under != nullptr && under->kind == Kind::Paint))
         ApplyAdjustmentBelow(doc, id);
      if (MenuParts::SubMenu(T("Match Color"), paint && sSel.size() <= 1))
      {
         GraphNode* self = DocGraphNode();
         for (GraphNode& gn : gNodes)
            if (auto* other = dynamic_cast<Scene2DNode*>(gn.node.get()); other != nullptr && &gn != self)
               if (MenuParts::Item((std::string("Document ") + std::to_string(gn.index)).c_str()))
                  MatchColorFrom(doc, id, other);
         if (MenuParts::Item(T("Neutralize")))
            MatchColorFrom(doc, id, nullptr, 0.0f, true);
         MenuParts::EndMenu();
      }
      MenuParts::Separator();
      if (MenuParts::Item(T("Merge Visible"), Keymap::Text(Keymap::Act::V2MergeVisible), false, pic)) sPending.what = Pending::MergeVisible;
      if (MenuParts::Item(T("Stamp Visible"), Keymap::Text(Keymap::Act::V2StampVisible), false, pic)) sPending.what = Pending::StampVisible;
      // A group flattens alone: its layers become one pixel layer, every other layer and group stays as it is.
      if (MenuParts::Item(T("Flatten Group"), nullptr, false, grp)) sPending.what = Pending::FlattenGroup;
      if (MenuParts::Item(T("Flatten Image"), nullptr, false, pic)) sPending.what = Pending::Flatten;
      MenuParts::EndMenu();
   }
   // Convert: the layer into another kind, a node, or a file.
   if (MenuParts::SubMenu(T("Convert")))
   {
      const bool canRaster = text || vec || (node && !l->HasSkin());
      if (MenuParts::Item(T("Rasterize Layer"), nullptr, false, canRaster))
      {
         if (node) (void)EnsurePixels(doc); else RasterizeLayer(doc, id);
      }
      Shape* pk = vec ? PickedItem(doc) : nullptr;
      if (MenuParts::Item(T("Convert Shape to Path"), nullptr, false, pk != nullptr && pk->type != Shape::kPath && pk->type != Shape::kSvg))
      {
         PushUndoCheckpoint("Convert to path");
         Scene2DNode::ShapeToPath(*pk);
         sTool = kNode;
         Touch();
      }
      if (MenuParts::Item(T("Convert to Shapes"), nullptr, false, text)) sPending.what = Pending::ToShapes;
      if (MenuParts::Item(T("Trace to Vector..."), nullptr, false, pic && !grp)) sTraceAsk = true;
      if (MenuParts::Item(T("Extract Text to Type Layer"), nullptr, false, pic && !grp))
      {
         PushUndoCheckpoint("Extract Text");
         if (doc->ExtractTextLayers(false, id) > 0)
            Touch();
      }
      if (MenuParts::Item(T("Photo to Line Art"), nullptr, false, pic && !grp))
      {
         PushUndoCheckpoint("Photo to Line Art");
         if (doc->LineArtLayer(id) > 0)
            Touch();
      }
      MenuParts::Separator();
      if (MenuParts::Item(T("Convert to Draw Node"), nullptr, false, paint && sSel.size() == 1)) sPending.what = Pending::ToDraw;
      if (MenuParts::Item(T("Convert to Sketch Node"), nullptr, false, vec)) sPending.what = Pending::ToSketch;
      if (MenuParts::Item(T("Convert to Text Node"), nullptr, false, text)) sPending.what = Pending::ToText;
      if (node)
      {
         NodeChoiceMenu(T("Replace with"), doc, Pending::ReplaceNode, l->uid);
         CanvasLink::PickMenuItem(PickSpec(true));
      }
      else if (MenuParts::SubMenu(T("Replace with"), false))
         MenuParts::EndMenu();
      if (MenuParts::Item(T("Layer as Output"), nullptr, l->output, pic)) sPending.what = Pending::LayerOutput;
      if (MenuParts::Item(T("Effect on Below"), nullptr, l->below, pic && doc->CanTakeBelow(*l))) sPending.what = Pending::LayerBelow;
      MenuParts::Separator();
      ExportLayerMenu(doc, id);
      MenuParts::EndMenu();
   }
   MenuParts::Separator();
   if (MenuParts::Item(grp ? T("Delete Group") : adj ? T("Delete Adjustment") : T("Delete Layer"), "Delete"))
      sPending.what = Pending::Delete;
}

void DrawLayerRows(Scene2DNode* doc, int parent, int depth, float w)
   {
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
         sEyeDrag = -1;
      std::vector<int> kids = doc->ChildrenOf(parent);
      ImGuiIO& io = ImGui::GetIO();
      for (int k = (int)kids.size() - 1; k >= 0; k--)
      {
         Layer* l = doc->FindLayer(kids[k]);
         if (l == nullptr || !RowShown(doc, *l))
            continue;
         const int id = l->id;
         ImGui::PushID(id);
         const float rowH = kRowH;
         const ImVec2 p = ImGui::GetCursorScreenPos();
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const bool sel = Selected(id);
         if (sel)
            LayerParts::RowFill(dl, p, ImVec2(p.x + w, p.y + rowH), Active(doc) == l);
         if (l->label > 0 && l->label < 8)
            LayerParts::LabelStripe(dl, p, rowH, kLabelCol[l->label]);
         // Eye: Alt-click shows only this one.
         ImGui::SetCursorScreenPos(ImVec2(p.x + tok::space_1, p.y + (rowH - tok::view2d_layer_rows_gap) * 0.5f));
         // A press flips the eye; dragging on down the column sets every eye it crosses the same way (Photoshop).
         UiInteract::Hit("##eye", ImVec2(tok::view2d_layer_rows_hit_x, tok::view2d_layer_rows_hit_y));
         if (ImGui::IsItemActivated())
         {
            if (io.KeyAlt)
               doc->soloLayer = doc->soloLayer == id ? 0 : id;
            else
            {
               SetLayerVisible(doc, l, !l->visible, l->visible ? "Hide layer" : "Show layer");
               sEyeDrag = l->visible ? 1 : 0;
               Touch();
            }
         }
         else if (sEyeDrag >= 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                  ImGui::IsMouseHoveringRect(ImVec2(p.x + tok::space_1, p.y), ImVec2(p.x + tok::view2d_layer_rows_x_md, p.y + rowH)) && l->visible != (sEyeDrag == 1))
         {
            SetLayerVisible(doc, l, sEyeDrag == 1, nullptr);   // the same step as the press that began the drag
            Touch();
         }
         glyph::Draw(dl, ImVec2(p.x + tok::view2d_layer_rows_x_sm, p.y + rowH * 0.5f), tok::icon_control,
                     ImGui::GetColorU32(l->visible ? ImGuiCol_Text : ImGuiCol_TextDisabled), l->visible ? IconsInfinite::Eye : IconsInfinite::EyeOff);
         float x = p.x + tok::space_5 + depth * tok::view2d_canvas_scale;
         if (l->kind == Kind::Group)
         {
            ImGui::SetCursorScreenPos(ImVec2(x, p.y + (rowH - tok::view2d_open_inset) * 0.5f));
            if (UiInteract::Hit("##open", ImVec2(tok::view2d_ui_interact_x, tok::view2d_ui_interact_y)))
            {
               l->open = !l->open;
               Touch();
            }
            const ImVec2 c(x + tok::space_1_5, p.y + rowH * 0.5f);
            LayerParts::Disclosure(dl, c, l->open);
         }
         x += tok::view2d_x;
         if (l->clip)
         {
            // The bent arrow that points down at the layer it is clipped to.
            LayerParts::ClipArrow(dl, x, p.y, rowH);
            x += tok::view2d_layer_rows_x_xs;
         }
         // Photoshop's pair: picture thumb, then pixel / vector mask thumbs. Click one to target it; Shift-click toggles it.
         const bool hasMask = l->kind != Kind::Group && l->HasPixelMask();
         const bool hasVMask = l->kind != Kind::Group && l->hasVMask;
         const bool aimMask = hasMask && sEditMask && Active(doc) == l;
         const bool aimVMask = hasVMask && sVecTarget == 1 && Active(doc) == l;
         const ImVec2 tsz(tok::view2d_layer_rows_x, rowH - tok::space_1);
         DrawThumb(dl, doc, *l, ImVec2(x, p.y + tok::space_0_5), tsz);
         if ((io.KeySuper || io.KeyCtrl) && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsWindowHovered() &&
             ImGui::IsMouseHoveringRect(ImVec2(x, p.y + tok::space_0_5), ImVec2(x + tsz.x, p.y + tok::space_0_5 + tsz.y)) &&
             l->kind != Kind::Fill && l->kind != Kind::Adjust)
            SelectLayerPixels(doc, id, io.KeyShift ? Scene2DNode::kSelAdd : io.KeyAlt ? Scene2DNode::kSelSub : Scene2DNode::kSelNew);
         if (l->kind == Kind::Adjust)
         {
            // An adjustment layer's thumbnail opens its settings window (Photoshop's Properties for that layer).
            ImGui::SetCursorScreenPos(ImVec2(x, p.y + tok::space_0_5));
            if (UiInteract::Hit("##athumb", tsz))
            {
               SelectOnly(id);
               SettingsWindow::Toggle("v2dadj/" + std::to_string(sDocUid) + "/" + std::to_string(id));
            }
            if (ImGui::IsItemHovered())
               HelpTip("%s", T("Click for its settings"));
         }
         if (hasMask || hasVMask)
         {
            ImGui::SetCursorScreenPos(ImVec2(x, p.y + tok::space_0_5));
            if (UiInteract::Hit("##pthumb", tsz))
            {
               SelectOnly(id);
               sEditMask = sEditFxMask = false;
               sVecTarget = 0;
            }
            if (!aimMask && !aimVMask && Active(doc) == l)
               LayerParts::TargetRing(dl, ImVec2(x - tok::space_0_25, p.y + tok::space_0_25), ImVec2(x + tsz.x + tok::space_0_25, p.y + tok::space_0_75 + tsz.y));
         }
         auto drawMaskThumb = [&](const char* hitId, ImVec2 m0, ImVec2 m1, unsigned texId, const char* fallbackGlyph,
                                  float mw, float mh, bool enabled, bool active) -> bool {
            LayerParts::MaskWell(dl, m0, m1);
            const float k = std::min(tsz.x / std::max(1.0f, mw), tsz.y / std::max(1.0f, mh));
            const ImVec2 c(m0.x + tsz.x * 0.5f, m0.y + tsz.y * 0.5f), h(mw * k * 0.5f, mh * k * 0.5f);
            if (texId != 0)
               Thumb::Add(dl, (ImTextureID)(intptr_t)texId, ImVec2(c.x - h.x, c.y - h.y), ImVec2(c.x + h.x, c.y + h.y), ImVec2(0, 1), ImVec2(1, 0));
            else if (fallbackGlyph != nullptr)
               glyph::Draw(dl, c, tok::icon_control, ImGui::GetColorU32(ImGuiCol_TextDisabled), fallbackGlyph);
            if (!enabled)
               LayerParts::MaskOff(dl, m0, m1);
            if (active)
               LayerParts::TargetRing(dl, ImVec2(m0.x - tok::space_0_25, m0.y - tok::space_0_25), ImVec2(m1.x + tok::space_0_25, m1.y + tok::space_0_25));
            ImGui::SetCursorScreenPos(m0);
            return UiInteract::Hit(hitId, tsz);
         };
         if (hasMask)
         {
            x += tsz.x + tok::space_1;
            const ImVec2 m0(x, p.y + tok::space_0_5), m1(x + tsz.x, p.y + tok::view2d_m1_inset + tsz.y);
            if (drawMaskThumb("##mthumb", m0, m1, doc->PixelMaskTexture(id), nullptr, (float)std::max(1, l->mw), (float)std::max(1, l->mh), l->pmaskOn, aimMask))
            {
               if (io.KeySuper || io.KeyCtrl)
               {
                  // Cmd-click loads the mask as the selection (Shift adds, Alt subtracts).
                  SelStep("Load mask as selection");
                  doc->SelectMaskPixels(id, io.KeyShift ? Scene2DNode::kSelAdd : io.KeyAlt ? Scene2DNode::kSelSub : Scene2DNode::kSelNew);
               }
               else if (io.KeyShift)
               {
                  PushUndoCheckpoint(l->pmaskOn ? "Turn mask off" : "Turn mask on");
                  l->pmaskOn = !l->pmaskOn;
                  Touch();
               }
               else
               {
                  SelectOnly(id);
                  sEditMask = true;
                  sEditFxMask = false;
                  sVecTarget = 0;
               }
            }
            if (ImGui::IsItemHovered())
               Tip::Show("%s", T("Layer mask: click to paint it, Shift-click to turn it off"));
            // The mask thumbnail has its own menu: only what acts on the mask.
            if (MenuParts::ContextClicked() || MenuParts::TestOpen("##maskmenu"))
               ImGui::OpenPopup("##maskmenu");
            if (MenuParts::BeginPopup("##maskmenu"))
            {
               if (!Selected(id))
                  SelectOnly(id);
               if (MenuParts::Item(T("Paint Mask"), nullptr, aimMask))
               {
                  sEditMask = true;
                  sEditFxMask = false;
               }
               if (MenuParts::Item(l->pmaskOn ? T("Disable Mask") : T("Enable Mask"), nullptr))
               {
                  PushUndoCheckpoint(l->pmaskOn ? "Turn mask off" : "Turn mask on");
                  l->pmaskOn = !l->pmaskOn;
                  Touch();
               }
               MenuParts::Separator();
               if (MenuParts::Item(T("Mask to Selection"), nullptr))
               {
                  SelStep("Load mask as selection");
                  doc->SelectMaskPixels(id, Scene2DNode::kSelNew);
               }
               if (MenuParts::Item(T("Mask from Selection"), nullptr, false, doc->HasSelection())) sPending.what = Pending::MaskFromSel;
               if (MenuParts::Item(T("Invert Mask"), Keymap::Text(Keymap::Act::V2InvertMask))) sPending.what = Pending::InvertMask;
               if (MenuParts::Item(T("Show Mask Overlay"), Keymap::Text(Keymap::Act::V2MaskView), sMaskView == id))
                  sMaskView = sMaskView == id ? 0 : id;
               MenuParts::Separator();
               if (MenuParts::Item(T("Apply Mask"), nullptr, false, l->kind == Kind::Paint)) sPending.what = Pending::ApplyMask;
               if (MenuParts::Item(T("Delete Mask"), nullptr)) sPending.what = Pending::RemoveMask;
               MenuParts::EndPopup();
            }
         }
         if (hasVMask)
         {
            x += tsz.x + tok::space_1;
            const ImVec2 m0(x, p.y + tok::space_0_5), m1(x + tsz.x, p.y + tok::view2d_m1_inset + tsz.y);
            float bw = 1.0f, bh = 1.0f;
            doc->LayerBox(*l, bw, bh);
            if (drawMaskThumb("##vmthumb", m0, m1, doc->VectorMaskTexture(id), IconsInfinite::PenTool, bw, bh, l->vmaskOn, aimVMask))
            {
               if (io.KeyShift)
               {
                  PushUndoCheckpoint(l->vmaskOn ? "Turn vector mask off" : "Turn vector mask on");
                  l->vmaskOn = !l->vmaskOn;
                  Touch();
               }
               else
               {
                  SelectOnly(id);
                  sEditMask = sEditFxMask = false;
                  sVecTarget = 1;
                  sItem = l->vmask.empty() ? -1 : (int)l->vmask.size() - 1;
                  sItemLayer = id;
                  if (!VectorTool(sTool))
                     sTool = l->vmask.empty() ? kPen : kNode;
               }
            }
            if (ImGui::IsItemHovered())
               Tip::Show("%s", T("Vector mask: click to draw or edit, Shift-click to turn it off"));
            if (MenuParts::ContextClicked() || MenuParts::TestOpen("##vmaskmenu"))
               ImGui::OpenPopup("##vmaskmenu");
            if (MenuParts::BeginPopup("##vmaskmenu"))
            {
               if (!Selected(id))
                  SelectOnly(id);
               if (MenuParts::Item(T("Edit Vector Mask"), nullptr, aimVMask))
               {
                  sEditMask = sEditFxMask = false;
                  sVecTarget = 1;
                  sItem = l->vmask.empty() ? -1 : (int)l->vmask.size() - 1;
                  sItemLayer = id;
                  if (!VectorTool(sTool))
                     sTool = l->vmask.empty() ? kPen : kNode;
               }
               if (MenuParts::Item(l->vmaskOn ? T("Disable Vector Mask") : T("Enable Vector Mask"), nullptr))
               {
                  PushUndoCheckpoint(l->vmaskOn ? "Turn vector mask off" : "Turn vector mask on");
                  l->vmaskOn = !l->vmaskOn;
                  Touch();
               }
               if (MenuParts::Item(T("Invert Vector Mask"), nullptr, l->vmaskInvert))
               {
                  PushUndoCheckpoint("Invert vector mask");
                  l->vmaskInvert = !l->vmaskInvert;
                  Touch();
               }
               MenuParts::Separator();
               if (MenuParts::Item(T("Delete Vector Mask"), nullptr)) sPending.what = Pending::RemoveVMask;
               MenuParts::EndPopup();
            }
         }
         x += tok::view2d_layer_rows_x_xl;
         ImGui::SetCursorScreenPos(ImVec2(x, p.y + (rowH - ImGui::GetFrameHeight()) * 0.5f));
         if (sRename == id)
         {
            ImGui::SetNextItemWidth(std::max(tok::text_min_w, p.x + w - x - tok::space_5));
            if (ImGui::IsWindowAppearing() || !ImGui::IsAnyItemActive())
               UiInteract::FocusHere();
            const bool done = FieldWell::InputText("##rename", sRenameBuf, sizeof(sRenameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
            if (done || ImGui::IsItemDeactivated())
            {
               if (PanelKit::Renamed(l->name, LayerName(*l), sRenameBuf, sizeof(sRenameBuf)))
               {
                  PushUndoCheckpoint("Rename layer");
                  l->name = sRenameBuf;
                  Touch();
               }
               sRename = 0;
            }
         }
         else
         {
            const std::string full = LayerName(*l);
            const std::string name = app::TruncateWithEllipsis(full, std::max(16.0f, p.x + w - x - tok::space_5));
            const bool missing = l->kind == Kind::Node && doc->Source(*l) == nullptr;
            ImGui::AlignTextToFramePadding();
            if (missing)
               ImGui::TextDisabled("%s", name.c_str());
            else
               ImGui::TextUnformatted(name.c_str());
         }
         if (l->lock != 0)
            glyph::Draw(dl, ImVec2(p.x + w - tok::space_3, p.y + rowH * 0.5f), tok::icon_control, ImGui::GetColorU32(ImGuiCol_TextDisabled), IconsInfinite::Lock);
         // The row itself: select, rename, drag to restack.
         ImGui::SetCursorScreenPos(ImVec2(x, p.y));
         ImGui::SetNextItemAllowOverlap();
         UiInteract::Hit("##row", ImVec2(std::max(1.0f, p.x + w - x), rowH));
         if (ImGui::IsItemClicked())
         {
            if (io.KeyShift || io.KeyCtrl || io.KeySuper)
               ToggleSel(id);
            else
               SelectOnly(id);
         }
         if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
         {
            sRename = id;
            std::snprintf(sRenameBuf, sizeof(sRenameBuf), "%s", LayerName(*l).c_str());
         }
         ReorderDrag::Source("V2D_LAYER", &id, sizeof(int), LayerName(*l).c_str());
         if (ImGui::BeginDragDropTarget())
         {
            const float t = (io.MousePos.y - p.y) / rowH;
            const ImGuiPayload* peek = ImGui::GetDragDropPayload();
            const int peekId = (peek != nullptr && peek->IsDataType("V2D_LAYER") && peek->DataSize == sizeof(int)) ? *(const int*)peek->Data : 0;
            const Layer* peekLayer = peekId != 0 ? doc->FindLayer(peekId) : nullptr;
            const bool clipDrop = peekLayer != nullptr && peekLayer->kind == Kind::Adjust && peekId != id &&
                                  l->kind != Kind::Group && l->kind != Kind::Adjust && t > 0.25f && t < 0.75f;
            const bool into = !clipDrop && l->kind == Kind::Group && t > 0.3f && t < 0.7f;
            const bool below = !into && !clipDrop && t >= 0.5f;
            if (peekId != 0)
            {
               // The app's one reorder mark (ReorderDrag): a box when it goes into a group or clips, else the bar.
               if (clipDrop || into)
                  ReorderDrag::Box(p, ImVec2(p.x + w, p.y + rowH));
               else
                  ReorderDrag::Bar(ImVec2(p.x + tok::space_0_5, below ? p.y + rowH : p.y), ImVec2(p.x + w - tok::space_0_5, below ? p.y + rowH : p.y));
               if (clipDrop)
                  Tip::Show(T("Clip to %s"), LayerName(*l).c_str());
            }
            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("V2D_LAYER", ImGuiDragDropFlags_AcceptNoDrawDefaultRect))
            {
               const int moving = *(const int*)pl->Data;
               if (io.KeyAlt && !(into && doc->IsInside(id, moving)))
               {
                  // Alt-drop copies: the duplicate lands where the drop says, the original stays (Photoshop).
                  PushUndoCheckpoint("Duplicate layer");
                  const int dup = doc->Duplicate(moving);
                  if (dup != 0 && dup != id)
                  {
                     doc->MoveLayer(dup, id, clipDrop ? false : below, into);
                     if (Layer* dl2 = doc->FindLayer(dup))
                        dl2->clip = clipDrop;
                     SelectOnly(dup);
                     Touch();
                  }
               }
               else if (moving != id && !doc->IsInside(id, moving))
               {
                  PushUndoCheckpoint(clipDrop ? "Clip adjustment to layer" : "Move layer");
                  doc->MoveLayer(moving, id, clipDrop ? false : below, into);
                  if (Layer* ml = doc->FindLayer(moving))
                  {
                     if (clipDrop)
                        ml->clip = true;
                     else if (ml->kind == Kind::Adjust && (below || into))
                        ml->clip = false;
                  }
                  Touch();
               }
            }
            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("V2D_FX"))
               if (pl->DataSize == (int)(2 * sizeof(int)))
                  TransferFx(doc, ((const int*)pl->Data)[0], id, ((const int*)pl->Data)[1], io.KeyAlt);
            ImGui::EndDragDropTarget();
         }
         // The whole row opens the menu: eye, fold arrow and thumbnail included.
         if (MenuParts::RightPressed() && ImGui::IsWindowHovered() &&
             ImGui::IsMouseHoveringRect(p, ImVec2(p.x + w, p.y + rowH)) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
            ImGui::OpenPopup("##rowmenu");
         else if (MenuParts::TestOpen("##rowmenu"))   // self-test: the top row, as a right-click on it would
            ImGui::OpenPopup("##rowmenu");
         if (MenuParts::BeginPopup("##rowmenu"))
         {
            if (!Selected(id))
               SelectOnly(id);
            LayerMenu(doc, l);
            MenuParts::EndPopup();
         }
         ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rowH + 1.0f));
         Ui::Settle();
         const bool open = l->kind == Kind::Group && l->open;
         ImGui::PopID();
         if (open)
            DrawLayerRows(doc, id, depth + 1, w);
      }
   }

// The menu's names and the mode each one sets (a group's Pass Through is -1). The old Overlay / Soft / Hard Light

// only show on a layer that already uses one; Contrast Invert sits after Erase, as in Affinity.

std::vector<std::string> BlendNames(int current, bool group, std::vector<int>* modes)
{
   std::vector<std::string> names;
   std::vector<int> ids;
   if (group)
   {
      names.push_back(T("Pass Through"));
      ids.push_back(Scene2DNode::kPassThrough);
   }
   const std::vector<std::string>& all = BlendModes::NamesFor(current);
   for (int i = 0; i < (int)all.size(); i++)
   {
      names.push_back(T(all[i].c_str()));
      ids.push_back(i);
   }
   if (!group)
   {
      names.push_back(T(BlendModes::Names()[BlendModes::kContrastInvertMode].c_str()));
      ids.push_back(BlendModes::kContrastInvertMode);
   }
   if (modes != nullptr)
      *modes = std::move(ids);
   return names;
}

void DrawLayersCard(Scene2DNode* doc, float w, float listH)
   {
      Layer* a = Active(doc);
      // Blend, opacity and fill sit over the list, where the eye already is. Always there, greyed with nothing picked,
      // so the panel never jumps when the selection empties.
      {
         static Layer sNone;
         const bool none = a == nullptr;
         if (none)
         {
            sNone = Layer();
            a = &sNone;
         }
         Ui::BeginDisabled(none);
         const bool group = a->kind == Kind::Group;
         std::vector<int> modes;
         std::vector<std::string> names = BlendNames(a->blend, group, &modes);
         // Blend + Opacity, then Fill + Lock: chip-high wells so they share the chips' rows, both rows flush to w.
         Ui::PushFramePad(ImVec2(tok::space_2, (sChip - ImGui::GetFontSize()) * 0.5f));
         Ui::PushItemGap(ImVec2(ImGui::GetStyle().ItemSpacing.x, PanelKit::RowGap()));
         const float half = (w - tok::space_1) * 0.5f;
         ImGui::SetNextItemWidth(half);
         const int shown = std::max(0, (int)(std::find(modes.begin(), modes.end(), a->blend) - modes.begin()) % (int)modes.size());
         if (MenuParts::BeginCombo("##v2dblend", names[shown].c_str()))
         {
            for (int i = 0; i < (int)names.size(); i++)
               if (MenuParts::Choice(names[i].c_str(), i == shown) && i != shown)
               {
                  PushUndoCheckpoint("Blend mode");
                  a->blend = modes[i];
                  Touch();
               }
            MenuParts::EndCombo();
         }
         FormParts::Inline(0.0f, tok::space_1);
         ImGui::SetNextItemWidth(w - half - tok::space_1);
         float pct = a->opacity * tok::view2d_pct_ratio;
         ModNext(*a, Scene2DNode::kLfOpacity);
         ModBegin();
         if (FieldWell::Slider("##v2dopacity", &pct, 0.0f, params::view2d::pct_hi, "Opacity %.0f%%"))
         {
            a->opacity = pct / tok::view2d_v2drsize_scale;
            Touch();
         }
         ModEnd();
         UndoOnActivate("Opacity");
         const float lockW = ImGui::CalcTextSize(T("Lock")).x + tok::view2d_lock_w_ratio * (tok::space_1 + sChip);
         ImGui::SetNextItemWidth(std::max(kWellM, w - lockW - tok::space_1));
         float fillPct = a->fill * 100.0f;
         ModNext(*a, Scene2DNode::kLfFill);
         ModBegin();
         if (FieldWell::Slider("##v2dfill", &fillPct, params::view2d::fill_pct_lo, params::view2d::fill_pct_hi, "Fill %.0f%%"))
         {
            a->fill = fillPct / 100.0f;
            Touch();
         }
         ModEnd();
         UndoOnActivate("Fill");
         // Lock row, Photoshop's four icons: transparent pixels, image pixels, position, all.
         struct { unsigned bit; const char* id; const char* glyph; const char* tip; } kLocks[4] = {
            { Scene2DNode::kLockAlpha, "##lk0", IconsInfinite::GridDots, "Lock transparent pixels" },
            { Scene2DNode::kLockPixels, "##lk1", IconsInfinite::Brush, "Lock image pixels" },
            { Scene2DNode::kLockPosition, "##lk2", IconsInfinite::ToolMove, "Lock position" },
            { Scene2DNode::kLockAll, "##lk3", IconsInfinite::Lock, "Lock all" },
         };
         FormParts::Inline(0.0f, tok::space_1);
         const float lockTop = ImGui::GetCursorScreenPos().y;
         CentredText(lockTop, T("Lock"), true, sChip);   // the lock chips' centre line, not the tool bar's
         for (auto& lk : kLocks)
         {
            FormParts::Inline(0.0f, tok::space_1);
            const bool heldOff = ToggledLock(a->lock, lk.bit) == a->lock;   // transparency under a pixel lock
            Ui::BeginDisabled(heldOff);
            const bool hit = IconChip(lk.id, lk.glyph, (a->lock & lk.bit) != 0, T(lk.tip));
            Ui::EndDisabled();
            if (hit)
            {
               const unsigned next = ToggledLock(a->lock, lk.bit);
               if (next != a->lock)
               {
                  PushUndoCheckpoint("Lock layer");
                  a->lock = next;
                  Touch();
               }
            }
         }
         ImGui::PopStyleVar(2);
         Ui::EndDisabled();
         if (none)
            a = nullptr;
      }
      // The one layer strip, over the list: new pixel / vector / fill-or-adjustment / node layer, then mask, group,
      // duplicate, delete (Photoshop's strip, kept in one place).
      if (IconChip("##v2dnl", IconsInfinite::Plus, false, T("New pixel layer")))
         sPending.what = Pending::AddPaint;
      FormParts::Inline(0.0f, tok::space_1);
      if (IconChip("##v2dqvec", IconsInfinite::PenTool, false, T("New vector layer")))
         sPending.what = Pending::AddVector;
      FormParts::Inline(0.0f, tok::space_1);
      if (IconChip("##v2dqadj", IconsInfinite::ShadeSolid, false, T("New fill or adjustment layer")))
         ImGui::OpenPopup("##v2dqadjpop");
      if (MenuParts::BeginPopup("##v2dqadjpop"))
      {
         if (MenuParts::Item(T("Fill Layer"), nullptr, false, true))
            sPending.what = Pending::AddFill;
         MenuParts::Separator();
         for (int t = 0; t < Scene2DNode::kAdjCount; t++)
            if (MenuParts::Item(T(Scene2DNode::AdjName(t)), nullptr, false, true))
            {
               sPending.what = Pending::AddAdjust;
               sPending.arg = t;
            }
         MenuParts::EndPopup();
      }
      FormParts::Inline(0.0f, tok::space_1);
      if (IconChip("##v2dnewnode", IconsInfinite::Pointer, PickModeNow() == 1, T("Add a node from the canvas as a layer")))
         ImGui::OpenPopup("##v2dnodepop");
      if (MenuParts::BeginPopup("##v2dnodepop"))
      {
         CanvasLink::PickMenuItem(PickSpec(false));
         MenuParts::Separator();
         bool any = false;
         for (GraphNode& gn : gNodes)
         {
            if (gn.node.get() == doc || !View2DCanAdd(gn) || WouldCreateDocCycle(doc, gn.node.get()))
               continue;
            any = true;
            const std::string name = gn.typeName + " " + std::to_string(gn.index) + "##n" + std::to_string(gn.uid);
            if (MenuParts::Item(name.c_str(), nullptr, false))
            {
               sPending.what = Pending::AddNode;
               sPending.uid = gn.uid;
            }
         }
         if (!any)
            ImGui::TextDisabled("%s", T("No fitting nodes"));
         MenuParts::EndPopup();
      }
      FormParts::Inline(0.0f, tok::space_1);
      const bool canQMask = a != nullptr && a->kind != Kind::Group;
      Ui::BeginDisabled(!canQMask);
      if (IconChip("##v2dqmsk", IconsInfinite::Mask, a != nullptr && (a->HasPixelMask() || a->hasVMask || a->maskUid != 0),
                   T("Add a layer mask, from the selection when there is one (Shift-click: vector mask)")))
      {
         if (ImGui::GetIO().KeyShift)
            sPending.what = Pending::AddVMask;
         else
            sPending.what = doc->HasSelection() ? Pending::MaskFromSel : Pending::AddMask;
      }
      Ui::EndDisabled();
      FormParts::Inline(0.0f, tok::space_1);
      Ui::BeginDisabled(sSel.empty());
      if (IconChip("##v2dqgrp", IconsInfinite::Folder, false, Sc(T("Group (Ctrl+G)"))))
         sPending.what = Pending::Group;
      FormParts::Inline(0.0f, tok::space_1);
      if (IconChip("##v2dqdup", IconsInfinite::Copy, false, Sc(T("Duplicate (Ctrl+J)"))))
         sPending.what = Pending::Duplicate;
      FormParts::Inline(0.0f, tok::space_1);
      if (IconChip("##v2ddl", IconsInfinite::Trash, false, T("Delete layer")))
         sPending.what = Pending::Delete;
      Ui::EndDisabled();
      // The blend / opacity / lock rows and the strip above already took their height: the list gets what is left.
      listH = std::max(tok::view2d_layers_card_ratio * (kRowH + 1.0f), std::min(listH, Ui::AvailH() - tok::space_0_5));
      ImGui::BeginChild("##v2dlayers", ImVec2(w, listH), ImGuiChildFlags_None);
      const float rowsW = Ui::AvailW();
      if (doc->Layers().empty())
         CentredText(ImGui::GetCursorScreenPos().y, T("No layers"));
      if (sLayerFindOn || !sIsolated.empty())
      {
         if (sLayerFindOn)
         {
            ImGui::SetNextItemWidth(rowsW - ImGui::CalcTextSize(T("Done")).x - tok::space_4);
            FieldWell::InputText("##v2dlayerfind", sLayerFind, sizeof sLayerFind, 0);
            FormParts::Inline(0.0f, tok::space_1);
         }
         if (TextChip(L("Done##v2dlayerfinddone"), false, T("Show every layer again")))
         {
            sLayerFindOn = false;
            sLayerFind[0] = 0;
            sIsolated.clear();
         }
      }
      DrawLayerRows(doc, 0, 0, rowsW);
      // Dropping below the last row puts a layer at the bottom of the document.
      Ui::Claim(ImVec2(rowsW, std::max(tok::view2d_layers_card_min, Ui::AvailH())));
      if (ImGui::BeginDragDropTarget())
      {
         if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("V2D_LAYER"))
         {
            std::vector<int> top = doc->ChildrenOf(0);
            const int moving = *(const int*)pl->Data;
            if (!top.empty() && top.front() != moving)
            {
               PushUndoCheckpoint("Move layer");
               doc->MoveLayer(moving, top.front(), true);
            }
         }
         ImGui::EndDragDropTarget();
      }
      EndChildSafe();
   }

// A layer property card's header by the card rule (3D and 2D alike): optional on box, the name, the gear at the

// right end. The name and the gear open the card's settings window. Returns the header's left top.

ImVec2 GearHeader(const std::string& base, const char* title, bool* on, const std::string& winKey)
{
   SectionCard::Begin();
   const float rowY = ImGui::GetCursorPosY();
   if (on != nullptr)
   {
      Ui::CentreInRow centred(ImGui::GetFrameHeight(), CheckBox::Size());
      bool v = *on;
      if (CheckBox::Box((base + "on").c_str(), &v))
      {
         PushUndoCheckpoint("Edit layer");
         *on = v;
         Touch();
      }
      FormParts::Inline(0.0f, tok::space_2);
   }
   // No window key: the card has nothing more to show right now, so it is a plain title with no gear.
   const ImVec2 np = CardTitle(base + "name", title, on == nullptr || *on, winKey.empty() ? 0 : 1, winKey,
                               winKey.empty() ? nullptr : T("Click for all settings"));
   if (winKey.empty())
      return np;
   FormParts::Inline(0.0f, tok::space_2);
   if (HeaderIcon((base + "set").c_str(), IconsInfinite::Sliders, SettingsWindow::IsOpen(winKey), T("All settings"), rowY))
      SettingsWindow::Toggle(winKey);
   return np;
}

// part 0: the layer's own settings and mask; part 1: where it sits (transform, 3D, crop).

void DrawLayerTab(Scene2DNode* doc, int part)
{
   Layer* l = Active(doc);
   if (l == nullptr)
   {
      CentredText(ImGui::GetCursorScreenPos().y, T("No layer selected"));
      return;
   }
   if (part == 1 && (l->kind == Kind::Group || l->kind == Kind::Fill || l->kind == Kind::Adjust))
   {
      CentredText(ImGui::GetCursorScreenPos().y, T("Nothing to transform"));
      return;
   }
   if (part == 0)
   {
   // Layer: a node layer's source in place (what the layer shows); the rest, with Blend If, in the window.
   GearCard("layer", T("Layer"), nullptr, [&]() {
      if (l->kind == Kind::Node)
      {
         FieldLabel(T("Source"));
         CanvasLink::Field("##v2dsrc", l->uid, PickSpec(true), false, sFieldW);
      }
   }, [&]() {
      if (l->kind == Kind::Node)
      {
         int fit = l->fit;
         if (ComboRow(T("Fit"), &fit, { T("None"), T("Fit"), T("Fill"), T("Stretch") }))
            l->fit = fit;   // the picture stays where it is: only how its box is sized changes
         int sampling = l->nearest ? 1 : 0;
         if (ComboRow(T("Sampling"), &sampling, { T("Smooth"), T("Nearest") }))
            l->nearest = sampling == 1;
      }
      int label = l->label;
      if (ComboRow(T("Label"), &label, { T("None"), T("Red"), T("Orange"), T("Yellow"), T("Green"), T("Blue"), T("Violet"), T("Grey") }))
         l->label = label;
      BoolRow(T("Clip to layer below"), &l->clip);
      SliderRow(T("Gamma"), &l->blendGamma, params::view2d::blend_gamma_lo, params::view2d::blend_gamma_hi, "%.2f");
      if (l->kind == Kind::Vector || l->kind == Kind::Text || l->kind == Kind::Node)
         ComboRow(T("Antialias"), &l->aaMode, { T("Default"), T("On"), T("Off") });
      {
         bool inExport = !l->noExport;
         if (BoolRow(T("In export"), &inExport))
            l->noExport = !inExport;
      }
      if (l->kind == Kind::Group && l->blend == Scene2DNode::kPassThrough)
         BoolRow(T("Sort 3D with outside"), &l->collapse);
      if (l->kind != Kind::Adjust)
      {
         // Blend If (grey), Photoshop's sliders: one grey ramp per row, four handles on it - black, black to,
         // white from, white. The inner two split off the outer two (drag a handle off its pair for a soft range).
         Divider::Rule();
         for (int side = 0; side < 2; side++)
         {
            float* b = side == 0 ? l->bifT : l->bifU;
            ImGui::PushID(side);
            FieldLabel(side == 0 ? T("Blend If this") : T("Blend If under"), ImGui::GetFrameHeight() + ImGui::GetTextLineHeight());   // the ramp's height
            if (BlendIfRamp("##bif", b, sFieldW))
               Touch();
            ImGui::PopID();
         }
      }
   });
   if (l->kind == Kind::Paint)
   {
      GearCard("relief", T("Relief"), &l->relief, []() {}, [&]() {
         ComboRow(T("Material"), &l->reliefMat, { T("Plasticine"), T("Metal"), T("Chrome"), T("Ink stipple") });
         SliderRow(T("Light"), &l->reliefLight, params::view2d::relief_light_lo, params::view2d::relief_light_hi, "%.0f°");
         SliderRow(T("Light height"), &l->reliefElev, params::view2d::relief_elev_lo, params::view2d::relief_elev_hi, "%.0f°");
         SliderRow(T("Depth"), &l->reliefDepth, params::view2d::relief_depth_lo, params::view2d::relief_depth_hi, "%.1f px");
      });
   }
   if (l->kind == Kind::Fill)
   {
      // Fill: the type in place; colour, gradient, noise and placement in the window.
      GearCard("fill", T("Fill"), nullptr, [&]() {
         int type = l->fillType;
         if (ComboRow(T("Type"), &type, { T("Solid"), T("Linear"), T("Radial"), T("Reflected"), T("Diamond"), T("Conical"), T("Bitmap") }))
            l->fillType = type;
      }, [&]() {
         const int type = l->fillType;
         if (type == 6)
         {
            const std::string shown = l->fillImage.empty() ? std::string(T("Choose image")) : l->fillImage.substr(l->fillImage.find_last_of("/\\") + 1);
            FieldLabel(T("Image"));
            if (ActionButton::Draw((shown + "##v2dfillimg").c_str(), ImVec2(sFieldW, 0.0f), ActionButton::Kind::Plain))
            {
               const std::string path = AskOpenImage();
               if (!path.empty())
               {
                  PushUndoCheckpoint("Fill image");
                  l->fillImage = path;
                  Touch();
               }
            }
         }
         else if (type == 0)
         {
            ColorRow(T("Colour"), l->colorA);
            SliderRow(T("Alpha"), &l->colorA[3], 0.0f, 1.0f, "%.2f");
         }
         else if (GradientRows("##v2dfillgrad", l->stops, l->colorA, l->colorB))
         {
            // The ends stay in colour A and B, which the rest of the layer (and older readers) know.
            std::copy(l->stops.front().c, l->stops.front().c + 4, l->colorA);
            std::copy(l->stops.back().c, l->stops.back().c + 4, l->colorB);
         }
         SliderRow(T("Noise"), &l->fillNoise, 0.0f, 1.0f, "%.2f");
         if (type == 1 || type == 3 || type == 4 || type == 5)
         {
            ModNext(*l, Scene2DNode::kLfFillAngle);
            SliderRow(T("Angle"), &l->fillAngle, params::view2d::fill_angle_lo, params::view2d::fill_angle_hi, "%.0f°");
         }
         if (type >= 1 && type <= 5)
         {
            // Gradient Fill's Scale and Offset (Photoshop): the span along the angle, and the centre's move.
            SliderRow(T("Scale"), &l->fillScale, params::view2d::fill_scale_lo, params::view2d::fill_scale_hi, "%.2f");
            SliderRow(T("Offset X"), &l->fillOff[0], params::view2d::fill_offset_lo, params::view2d::fill_offset_hi, "%.2f");
            SliderRow(T("Offset Y"), &l->fillOff[1], params::view2d::fill_offset_lo, params::view2d::fill_offset_hi, "%.2f");
         }
      });
   }
   if (l->kind == Kind::Adjust)
   {
      // Adjustment: type and amount in place; drive, extras and colour mapping in the layer's own adjustment
      // window (the same one the Colour tab's gear opens, drawn by DrawAdjustWindows).
      const std::string winKey = "v2dadj/" + std::to_string(sDocUid) + "/" + std::to_string(l->id);
      GearHeader("##v2dgcadj", T("Adjustment"), nullptr, winKey);
      std::vector<std::string> names;
      for (int t = 0; t < Scene2DNode::kAdjCount; t++)
         names.push_back(T(Scene2DNode::AdjName(t)));
      int type = l->adjType;
      if (ComboRow(T("Type"), &type, names))
      {
         l->adjType = type;
         l->adjAmt = l->adjTo = Scene2DNode::AdjDefault(type);
         Scene2DNode::StartColours(*l);
      }
      if (l->adjType != Scene2DNode::kAdjGradientMap)
      {
         float lo = 0, hi = 1;
         Scene2DNode::AdjRange(l->adjType, lo, hi);
         ModNext(*l, Scene2DNode::kLfAdjust);
         SliderRow(T(AdjAmountLabel(l->adjType)), &l->adjAmt, lo, hi, AdjFmt(l->adjType));
      }
   }
   if (l->kind == Kind::Text)
   {
      // Text: the words in place; character, lines, paragraph and warp each in their card's window.
      GearCard("text", T("Text"), nullptr, [&]() {
         static char buf[4096];
         std::snprintf(buf, sizeof(buf), "%s", l->text.c_str());
         FieldWell::PushStyle();
         if (FieldWell::InputTextMultiline("##v2dtexttab", buf, sizeof(buf), ImVec2(-1.0f, ImGui::GetTextLineHeight() * tok::view2d_layer_tab_ratio)))
         {
            l->text = buf;
            Touch();
         }
         FieldWell::PopStyle();
         UndoOnActivate("Edit text");
      }, [&]() {
         // A selection in the on-canvas editor: the character controls show its first run and set the selection only
         // (they work on a stand-in that is folded back into the runs below).
         const bool selRuns = sTextEdit == l->id && sTextSelA < sTextSelB && sTextSelB <= l->text.size();
         static Layer sRunProxy;
         Scene2DNode::RunStyle runShown;
         if (selRuns)
         {
            const std::vector<Scene2DNode::TextRun> runs = Scene2DNode::CharRuns(*l);
            runShown = runs[Scene2DNode::RunAt(runs, sTextSelA)].st;
            sRunProxy = Layer();
            sRunProxy.kind = Kind::Text;
            Scene2DNode::SetSummary(sRunProxy, runShown);
         }
         Layer* tl = selRuns ? &sRunProxy : l;
         {
            auto undo = []() { PushUndoCheckpoint("Text style"); };
            auto next = []() { FormParts::Inline(0.0f, tok::space_1); };
            FieldLabel(T("Font"));
            if (FontPicker("##v2dtabfont", tl->font, sFieldW, undo))
               Touch();
            // Four chips each, filling the field column so both rows end where the wells above and below do.
            const float chipW = PanelKit::StripW(sFieldW, tok::view2d_chip_w_strip_w_n, 0);
            FieldLabel(T("Style"), sRowH);
            if (TextStyleChips(&tl->bold, &tl->italic, &tl->underline, &l->caps, undo, next, chipW))
               Touch();
            FieldLabel(T("Align"), sChip);
            static const char* kGlyphs[3] = { IconsInfinite::TextLeft, IconsInfinite::TextCenter, IconsInfinite::TextRight };
            static const char* kTips[3] = { "Left align text", "Centre text", "Right align text" };
            for (int i = 0; i < 4; i++)
            {
               if (i > 0)
                  next();
               const std::string id = std::string("##v2dtabal") + std::to_string(i);
               const float w = PanelKit::StripW(sFieldW, tok::view2d_chip_w_strip_w_n, i);
               if ((i < 3 ? IconChip(id.c_str(), kGlyphs[i], l->align == i, T(kTips[i]), w) : JustifyChip(id.c_str(), l->align == i, w)) &&
                   l->align != i)
               {
                  undo();
                  l->align = i;
                  Touch();
               }
            }
         }
         {
            Pairs g;
            ModNext(*l, Scene2DNode::kLfFontSize);
            SliderRow(T("Size"), &tl->fontSize, params::view2d::font_size_lo, params::view2d::font_size_hi, "%.0f px");
            ModNext(*l, Scene2DNode::kLfLeading);
            SliderRow(T("Leading"), &l->leading, params::view2d::leading_lo, params::view2d::leading_hi, "%.2f");
            ModNext(*l, Scene2DNode::kLfTracking);
            SliderRow(T("Tracking"), &tl->tracking, params::view2d::tracking_lo, params::view2d::tracking_hi, "%.0f");
         }
         ColorRow(T("Colour"), tl->textC);
         if (selRuns)
         {
            Scene2DNode::RunStyle now = Scene2DNode::SummaryOf(sRunProxy);
            now.charStyle = runShown.charStyle;
            if (now != runShown)
            {
               const Scene2DNode::StyleAttrs set = Scene2DNode::DiffAttrs(Scene2DNode::CharAttrsOf(now), Scene2DNode::CharAttrsOf(runShown));
               Scene2DNode::StyleRange(*l, sTextSelA, sTextSelB, [&](Scene2DNode::RunStyle& r) { Scene2DNode::ApplyCharAttrs(r, set); });
               Touch();
            }
         }
         DragRow(T("Box width"), &l->boxW, 1.0f, "%.0f px", params::view2d::box_w_lo, params::view2d::box_w_hi);
         {
            // OpenType language tag (e.g. tr, nl, sr-Latn); empty = none.
            char buf[24];
            std::snprintf(buf, sizeof buf, "%s", l->lang.c_str());
            FieldLabel(T("Language"));
            ImGui::SetNextItemWidth(sFieldW);
            FieldWell::PushStyle();
            if (FieldWell::InputText("##v2dtlang", buf, sizeof buf, ImGuiInputTextFlags_CharsNoBlank))
            {
               l->lang = buf;
               Touch();
            }
            FieldWell::PopStyle();
            UndoOnActivate("Text language");
         }
         BoolRow(T("Kerning"), &l->kerning);
         ComboRow(T("Position"), &l->script, { T("Normal"), T("Superscript"), T("Subscript") });
         SliderRow(T("Baseline"), &l->baseShift, params::view2d::base_shift_lo, params::view2d::base_shift_hi, "%.0f px");
         {
            Pairs g;
            SliderRow(T("Width"), &l->textSX, params::view2d::text_sx_lo, params::view2d::text_sx_hi, "%.2f\xC3\x97");
            SliderRow(T("Height"), &l->textSY, params::view2d::text_sy_lo, params::view2d::text_sy_hi, "%.2f\xC3\x97");
         }
         FieldLabel("");
         if (TextChip(L("Convert to shapes##v2dtoshapes"), false, T("Outlines as a vector layer"), sFieldW))
            sPending.what = Pending::ToShapes;
      });
      GearCard("textlines", T("Lines"), nullptr, []() {}, [&]() {
         // Character: lines, band, position and stretch.
         if (l->underline)
         {
            BoolRow(T("Underline colour"), &l->ulOwn);
            if (l->ulOwn)
               ColorRow(T("Underline"), l->ulC);
         }
         BoolRow(T("Strike"), &l->strike);
         if (l->strike)
         {
            BoolRow(T("Strike colour"), &l->stOwn);
            if (l->stOwn)
               ColorRow(T("Strike line"), l->stC);
         }
         BoolRow(T("Outline"), &l->outline);
         if (l->outline)
         {
            SliderRow(T("Outline width"), &l->outlineW, params::view2d::outline_w_lo, params::view2d::outline_w_hi, "%.1f px");
            ColorRow(T("Outline colour"), l->outlineC);
         }
         BoolRow(T("Highlight"), &l->highlight);
         if (l->highlight)
            ColorRow(T("Band"), l->highlightC);
      });
      GearCard("textpara", T("Paragraph"), nullptr, []() {}, [&]() {
         // Paragraph: a new line starts one.
         {
            Pairs g;
            SliderRow(T("Indent left"), &l->indentL, params::view2d::indent_l_lo, params::view2d::indent_l_hi, "%.0f px");
            SliderRow(T("Indent right"), &l->indentR, params::view2d::indent_r_lo, params::view2d::indent_r_hi, "%.0f px");
         }
         SliderRow(T("First line"), &l->indentFirst, params::view2d::indent_first_lo, params::view2d::indent_first_hi, "%.0f px");
         {
            Pairs g;
            SliderRow(T("Above"), &l->spaceBefore, params::view2d::space_before_lo, params::view2d::space_before_hi, "%.0f px");
            SliderRow(T("Below"), &l->spaceAfter, params::view2d::space_after_lo, params::view2d::space_after_hi, "%.0f px");
         }
         {
            Pairs g;
            BoolRow(T("No break"), &l->noBreak);
            BoolRow(T("Optical align"), &l->optical);
         }
         SliderRow(T("Offset X"), &l->offsetX, params::view2d::offset_x_lo, params::view2d::offset_x_hi, "%.0f px");
         // Orientation, type on / in a path, Warp Text.
         if (l->typeMode == 0)
            BoolRow(T("Vertical"), &l->vertical);
         if (l->typeMode != 0)
         {
            if (l->typeMode == 1)
            {
               SliderRow(T("Start"), &l->pathOffset, params::view2d::path_offset_lo, params::view2d::path_offset_hi, "%.2f");
               BoolRow(T("Flip"), &l->pathFlip);
            }
            if (ActionButton::Draw((std::string(T("Release Path")) + "##v2dtrel").c_str(), ImVec2(-1.0f, 0.0f), ActionButton::Kind::Plain))
            {
               PushUndoCheckpoint("Release type path");
               doc->ReleaseTypePath(l->id);
               Touch();
            }
         }
      });
      {
         std::vector<std::string> styles;
         // Warp Text has no cylinder (the last style); it is a paint layer's Warp Style only.
         for (int i = 0; i < Scene2DNode::kWarpStyleCount - 1; i++)
            styles.push_back(T(Scene2DNode::WarpStyleName(i)));
         GearCard("textwarp", T("Warp"), nullptr, [&]() { ComboRow(T("Style"), &l->warpStyle, styles); }, [&]() {
            BoolRow(T("Vertical warp"), &l->warpVert);
            SliderRow(T("Bend"), &l->warpBend, params::view2d::warp_bend_lo, params::view2d::warp_bend_hi, "%.0f%%");
            SliderRow(T("Horizontal"), &l->warpH, params::view2d::warp_bend_lo, params::view2d::warp_bend_hi, "%.0f%%");
            SliderRow(T("Vertical distortion"), &l->warpV, params::view2d::warp_bend_lo, params::view2d::warp_bend_hi, "%.0f%%");
         }, l->warpStyle != 0);
      }
      GearCard("parastyles", T("Paragraph Styles"), nullptr, []() {}, [&]() { TypeStyleList(doc, l, true); });
      GearCard("charstyles", T("Character Styles"), nullptr, []() {}, [&]() { TypeStyleList(doc, l, false); });
   }
   if (l->kind == Kind::Vector)
   {
      SectionCard::Begin(T("Vector"));
      ImGui::TextDisabled("%d %s", (int)l->shapes.size(), T("items"));
      if (TextChip(L("Edit points (A)##v2dvecedit"), sTool == kNode && sVecTarget == 0, T("Direct-select and bend points")))
      {
         sTool = kNode;
         sVecTarget = 0;
         if (sItem < 0 && !l->shapes.empty())
         {
            sItem = (int)l->shapes.size() - 1;
            sItemLayer = l->id;
         }
      }
      if (Shape* pk = PickedItem(doc); pk != nullptr && pk->type != Shape::kSvg)
      {
         if (pk->type != Shape::kPath)
         {
            FormParts::Inline(0.0f, tok::space_1);
            if (TextChip(L("To Path##v2dvtopath"), false, T("Convert to editable Bezier anchors")))
            {
               PushUndoCheckpoint("Convert to path");
               Scene2DNode::ShapeToPath(*pk);
               sTool = kNode;
               Touch();
            }
         }
         FormParts::Inline(0.0f, tok::space_1);
         if (TextChip(L("Subdivide##v2dvsub"), false, T("Double curve points")))
         {
            PushUndoCheckpoint("Subdivide path");
            Scene2DNode::SubdividePath(*pk);
            sTool = kNode;
            Touch();
         }
         if (TextChip(L("Wave##v2dvdeform0"), false, T("Wave deform")))
         {
            PushUndoCheckpoint("Wave deform");
            Scene2DNode::DeformShape(*pk, 0, 18.0f, 2.0f);
            sTool = kNode;
            Touch();
         }
         FormParts::Inline(0.0f, tok::space_1);
         if (TextChip(L("Roughen##v2dvdeform1"), false, T("Roughen edges")))
         {
            PushUndoCheckpoint("Roughen deform");
            Scene2DNode::DeformShape(*pk, 1, 10.0f, 2.0f);
            sTool = kNode;
            Touch();
         }
         FormParts::Inline(0.0f, tok::space_1);
         if (TextChip(L("Twist##v2dvdeform2"), false, T("Twist around centre")))
         {
            PushUndoCheckpoint("Twist deform");
            Scene2DNode::DeformShape(*pk, 2, 24.0f, 1.5f);
            sTool = kNode;
            Touch();
         }
         FormParts::Inline(0.0f, tok::space_1);
         if (TextChip(L("Bulge##v2dvdeform3"), false, T("Bulge outward")))
         {
            PushUndoCheckpoint("Bulge deform");
            Scene2DNode::DeformShape(*pk, 3, 28.0f, 1.0f);
            sTool = kNode;
            Touch();
         }
      }
   }
   }
   if (part == 1)
   {
      SectionCard::Begin(T("Transform"));
      {
         float* const pos[2] = { &l->x, &l->y };
         const char* const fmts[2] = { "X %.0f", "Y %.0f" };
         const int mf[2] = { Scene2DNode::kLfX, Scene2DNode::kLfY };
         DragMulti(T("Position"), pos, fmts, params::view2d::position_speed, params::view2d::position_lo, params::view2d::position_hi, params::view2d::position_def, l, mf);
      }
      float bw = 1, bh = 1;
      doc->LayerBox(*l, bw, bh);
      float wpx = bw * l->sx, hpx = bh * l->sy;
      {
         float* const size[2] = { &wpx, &hpx };
         const char* const fmts[2] = { "W %.0f", "H %.0f" };
         const int c = DragMulti(T("Size"), size, fmts, params::view2d::size_speed, 1.0f);
         if (c & 1)
            l->sx = bw > 0 ? wpx / bw : 1.0f;
         if (c & 2)
            l->sy = bh > 0 ? hpx / bh : 1.0f;
      }
      {
         // Scale in percent, as Photoshop's options bar: typed, dragged, or locked to one ratio.
         float pct[2] = { l->sx * 100.0f, l->sy * 100.0f };
         float* const pp[2] = { &pct[0], &pct[1] };
         const char* const pf[2] = { "W %.1f%%", "H %.1f%%" };
         const int mf[2] = { Scene2DNode::kLfScaleX, Scene2DNode::kLfScaleY };
         const int c = DragMulti(T("Scale"), pp, pf, params::view2d::scale_speed, params::view2d::scale_lo, params::view2d::scale_hi, params::view2d::scale_def, l, mf);
         if (c != 0)
         {
            if (sLockScale)
            {
               const float k = (c & 1) ? pct[0] / std::max(0.1f, l->sx * 100.0f) : pct[1] / std::max(0.1f, l->sy * 100.0f);
               l->sx *= k;
               l->sy *= k;
            }
            else
            {
               if (c & 1) l->sx = pct[0] / 100.0f;
               if (c & 2) l->sy = pct[1] / 100.0f;
            }
         }
         BoolRow(T("Keep proportions"), &sLockScale);
      }
      // 3D: the layer is a card the comp camera sees; Z pushes it away, X / Y / Z rotate it.
      BoolRow(T("3D"), &l->is3d);
      if (l->is3d)
      {
         ModNext(*l, Scene2DNode::kLfZ);
         DragRow(T("Depth"), &l->z, 1.0f, "Z %.0f");
         float* const rot[3] = { &l->rx, &l->ry, &l->angle };
         const char* const fmts[3] = { "X %.0f°", "Y %.0f°", "Z %.0f°" };
         const int mf[3] = { Scene2DNode::kLfRotX, Scene2DNode::kLfRotY, Scene2DNode::kLfAngle };
         DragMulti(T("Rotate"), rot, fmts, params::view2d::rotate_speed, params::view2d::rotate_lo, params::view2d::rotate_hi, params::view2d::rotate_def, l, mf);
         float* const ori[3] = { &l->orient[0], &l->orient[1], &l->orient[2] };
         DragMulti(T("Orient"), ori, fmts, params::view2d::orient_speed, params::view2d::orient_lo, params::view2d::orient_hi, params::view2d::orient_def);
         DragRow(T("Anchor depth"), &l->az, 1.0f, "%.0f px");
      }
      else
      {
         ModNext(*l, Scene2DNode::kLfAngle);
         {
            Pairs g;
            DragRow(T("Angle"), &l->angle, params::view2d::angle_speed, "%.1f°", params::view2d::angle_lo, params::view2d::angle_hi);
            DragRow(T("Shear"), &l->shear, params::view2d::shear_speed, "%.1f°", params::view2d::shear_lo, params::view2d::shear_hi);
         }
      }
      int anchor = (int)std::lround(l->ay * 2.0f) * 3 + (int)std::lround(l->ax * 2.0f);
      if (AnchorRow(T("Anchor"), &anchor))
      {
         // Moving the anchor keeps the picture still: the position follows it.
         PushUndoCheckpoint("Anchor");
         float m[6], ox, oy;
         const float nax = (anchor % 3) * 0.5f, nay = (anchor / 3) * 0.5f;
         doc->LayerMatrix(*l, m);
         Apply(m, nax * bw, nay * bh, ox, oy);
         l->ax = nax;
         l->ay = nay;
         l->x = ox;
         l->y = oy;
         Touch();
      }
      {
         Pairs g;
         BoolRow(T("Flip horizontal"), &l->flipX);
         BoolRow(T("Flip vertical"), &l->flipY);
      }
      if (TextChip(L("Reset##v2dreset"), false, T("Back to the document centre, scale 1, no rotation")))
      {
         PushUndoCheckpoint("Reset transform");
         l->x = doc->Doc().w * 0.5f;
         l->y = doc->Doc().h * 0.5f;
         l->sx = l->sy = 1.0f;
         l->angle = 0.0f;
         l->z = l->rx = l->ry = 0.0f;
         l->ax = l->ay = 0.5f;
         l->flipX = l->flipY = false;
         l->shear = 0.0f;
         Touch();
      }

      GearCard("crop", T("Crop"), &l->cropOn, []() {}, [&]() {
         Pairs g;
         DragRow(T("Left"), &l->crop[0], 1.0f, "%.0f px", 0.0f, bw);
         DragRow(T("Right"), &l->crop[2], 1.0f, "%.0f px", 0.0f, bw);
         DragRow(T("Top"), &l->crop[1], 1.0f, "%.0f px", 0.0f, bh);
         DragRow(T("Bottom"), &l->crop[3], 1.0f, "%.0f px", 0.0f, bh);
      });
   }
   if (part == 0 && doc->CanSurfacePaint(l->id))
   {
      GearCard("surface", T("Paint on surface"), &sSurfacePaint, []() {}, [&]() {
         if (!l->HasSkin())
            ComboRow(T("Skin"), &sSkinSide, { "512", "1024", "2048", "4096" });
         else
         {
            const std::string sk = std::to_string(l->pw) + " px";
            ImGui::TextUnformatted(sk.c_str());
         }
         const char* const axis[3] = { "X##v2dsmx", "Y##v2dsmy", "Z##v2dsmz" };
         ImGui::TextUnformatted(T("Mirror"));
         for (int i = 0; i < 3; i++)
         {
            FormParts::Inline();
            if (TextChip(axis[i], (l->skinMirror >> i & 1) != 0, T("Mirror strokes across the object")))
            {
               PushUndoCheckpoint("Surface mirror");
               l->skinMirror ^= 1 << i;
               Touch();
            }
         }
         if (l->HasSkin() && TextChip(L("Clear paint##v2dskc"), false, T("Remove all paint from the surface")))
         {
            PushUndoCheckpoint("Clear surface paint");
            doc->ClearSkin(l->id);
            Touch();
         }
      });
   }
   if (part == 0)
   {
      // Mask: the paint / edit switches in place (they change what the tools do); the rest in the window.
      GearCard("mask", T("Mask"), nullptr, [&]() {
         bool chip = false;
         if (l->HasPixelMask())
         {
            if (TextChip(L("Paint mask##v2dpm"), sEditMask, T("The brush paints the mask")))
               sEditMask = !sEditMask;
            chip = true;
         }
         if (l->hasVMask)
         {
            if (chip)
               FormParts::Inline(0.0f, tok::space_1);
            if (TextChip(L("Edit mask##v2dvm"), sVecTarget == 1, T("Pen, shape and node tools edit the mask")))
            {
               sVecTarget = sVecTarget == 1 ? 0 : 1;
               sItem = l->vmask.empty() ? -1 : (int)l->vmask.size() - 1;
               sItemLayer = l->id;
               if (sVecTarget == 1 && !VectorTool(sTool))
                  sTool = l->vmask.empty() ? kPen : kNode;
            }
         }
      }, [&]() {
         if (l->HasPixelMask())
         {
            BoolRow(T("Layer mask"), &l->pmaskOn);
            FieldLabel("");
            if (TextChip(L("Delete layer mask##v2dpmdel"), false, T("Delete the layer mask"), sFieldW))
               sPending.what = Pending::RemoveMask;
         }
         if (l->kind == Kind::Vector)
         {
            // A soft shape: the fill's own Feather and Density; strokes stay crisp (Photoshop's Properties > Masks).
            SliderRow(T("Fill feather"), &l->shapeFeather, params::view2d::fill_pct_lo, params::view2d::vmask_feather_hi, "%.0f");
            SliderRow(T("Fill density"), &l->shapeDensity, 0.0f, 1.0f, "%.2f");
         }
         if (l->hasVMask)
         {
            BoolRow(T("Vector mask"), &l->vmaskOn);
            BoolRow(T("Invert"), &l->vmaskInvert);
            SliderRow(T("Feather"), &l->vmaskFeather, params::view2d::fill_pct_lo, params::view2d::vmask_feather_hi, "%.0f");
            SliderRow(T("Density"), &l->vmaskDensity, 0.0f, 1.0f, "%.2f");
            FieldLabel("");
            if (TextChip(L("Delete vector mask##v2dvmdel"), false, T("Delete the vector mask"), sFieldW))
               sPending.what = Pending::RemoveVMask;
         }
         NodeRow(T("Node"), &l->maskUid, true, "mask" + std::to_string(l->id));
         if (l->maskUid != 0)
         {
            ImGui::PushID("nodemask");
            BoolRow(T("Enabled"), &l->maskOn);
            BoolRow(T("Invert"), &l->maskInvert);
            int ch = l->maskChannel;
            if (ComboRow(T("From"), &ch, { T("Luminance"), T("Alpha") }))
               l->maskChannel = ch;
            ModNext(*l, Scene2DNode::kLfMaskDensity);
            SliderRow(T("Density"), &l->maskDensity, 0.0f, 1.0f, "%.2f");
            ImGui::PopID();
         }
      });
   }
}
} // namespace app::v2d
