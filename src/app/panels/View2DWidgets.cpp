// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/ui/design/components/FieldWell.h"
#include "app/panels/View2DInternal.h"
#include "app/ui/design/components/LayerParts.h"
#include "app/ui/design/UiScope.h"

namespace app::v2d
{
// ---- widgets ---------------------------------------------------------

bool IconChip(const char* id, const char* glyphStr, bool on, const char* tip, float w)
{
   return PanelKit::IconChip(id, glyphStr, on, tip, w > 0.0f ? w : sChip, sChip);
}

// Card headers (effects, styles, adjustment layers): on box, fold arrow + name, then action icons. Every mark is

// drawn to one size, the on box's, and centred on the header row's middle; the actions are frameless (a well on

// hover only), so the on box is the one box in the row.

float HeaderMark() { return CheckBox::Size(); }

float InkFit(ImVec2 c, const char* g, float ink)
{
   ImVec2 a, b;
   glyph::InkBox(c, 16.0f, g, a, b);
   const float m = std::max(b.x - a.x, b.y - a.y);
   return m > 1.0f ? std::round(16.0f * ink / m) : 16.0f;
}

// One header action at the row's height; returns the click.

bool HeaderIcon(const char* id, const char* g, bool lit, const char* tip, float rowY)
{
   const float fh = ImGui::GetFrameHeight();
   ImGui::SetCursorPosY(rowY);
   const bool clicked = UiInteract::Hit(id, ImVec2(fh, fh));
   const bool hov = ImGui::IsItemHovered();
   if (hov && tip != nullptr)
      HelpTip("%s", tip);
   const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
   ImDrawList* dl = ImGui::GetWindowDrawList();
   if (hov || ImGui::IsItemActive())
      LayerParts::HeaderWash(dl, mn, mx, ImGui::IsItemActive());
   const ImVec2 c((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f);
   const float ink = std::round(HeaderMark() * 0.72f);   // a little under the on box, as the 3D View's gear
   const float gs = InkFit(c, g, ink);
   const ImU32 col = lit ? ImGui::GetColorU32(app::AccentEmphasisSelected())
                         : ImGui::GetColorU32(ImGuiCol_Text, tok::view2d_header_icon_color_alpha_mul);
   glyph::Draw(dl, c, gs, col, g);
   ImVec2 imn, imx;
   glyph::InkBox(c, gs, g, imn, imx);
   UiAudit::NoteInk(1, imn, imx, ink, tip, g);
   return clicked;
}

bool ZoomChip(const char* id, bool plus, const char* tip)
{
   return IconChip(id, plus ? IconsInfinite::Zoom : IconsInfinite::ZoomOut, false, tip);
}

// Dimmed text centred on a tile row that starts at rowTop. Drawn, not laid out as Text: ImGui shifts Text by the

// line's frame-padding baseline offset, which put labels ~6 pt under the chips' centre line.

void CentredText(float rowTop, const char* text, bool dim, float rowH)
{
   if (rowH <= 0.0f)
      rowH = sRowH;
   const ImVec2 p = ImGui::GetCursorScreenPos();
   const ImVec2 sz = ImGui::CalcTextSize(text);
   const float px = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.y); // device-pixel snap, as ActionButton
   const ImVec2 tp(p.x, std::round((rowTop + (rowH - sz.y) * 0.5f) * px) / px);
   LayerParts::BarText(ImGui::GetWindowDrawList(), tp, dim ? LayerParts::Ink::Dim : LayerParts::Ink::Text, text);
   UiAudit::NoteInk(2, tp, ImVec2(tp.x + sz.x, tp.y + sz.y), 0.0f, text);
   ImGui::SetCursorScreenPos(ImVec2(p.x, rowTop));
   Ui::Claim(ImVec2(sz.x, rowH));
}

bool TextChip(const char* label, bool on, const char* tip, float w)
{
   return PanelKit::TextChip(label, on, tip, w, sRowH);
}

// rowH > 0: centred on a row of chips that tall (chips are not frames, so frame padding would sit it high).

void FieldLabel(const char* text, float rowH)
{
   if (PanelKit::Fit().on)
   {
      // In a settings window a label row spans the form: it ends the grid row and asks for its label and a field.
      PanelKit::GridScope::EndRow();
      PanelKit::NoteRow(sLabelW + tok::floating_field_min_w);
   }
   const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
   const char* end = ImGui::FindRenderedTextEnd(text);   // "Width##img" shows as "Width"
   // Longer than the label column: an ellipsis and the whole label in a tip, never text under the field.
   const std::string full(text, end);
   const std::string shown = app::TruncateWithEllipsis(full, sLabelW - ImGui::GetCursorPosX() - tok::space_1);
   if (rowH > 0.0f)
   {
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const ImVec2 sz = ImGui::CalcTextSize(shown.c_str());
      const float px = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.y);
      const ImVec2 tp(p.x, std::round((p.y + (rowH - sz.y) * 0.5f) * px) / px);
      LayerParts::BarText(ImGui::GetWindowDrawList(), tp, LayerParts::Ink::Label, shown.c_str());
      UiAudit::NoteInk(3, tp, ImVec2(tp.x + sz.x, tp.y + sz.y), 0.0f, full.c_str());
      Ui::Claim(ImVec2(sz.x, rowH));
   }
   else
   {
      ImGui::AlignTextToFramePadding();
      ImGui::TextColored(ImVec4(t.x, t.y, t.z, tok::alpha_label), "%s", shown.c_str());
      UiAudit::NoteInk(3, ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), 0.0f, full.c_str());
   }
   if (shown != full && ImGui::IsItemHovered())
      HelpTip("%s", full.c_str());
   FormParts::Inline(sLabelW);
}

const char* RowSlot(const char* label, const char* fmt)
{
   const float cw = PanelKit::NextCell();
   if (cw > 0.0f)
   {
      PanelKit::NoteCell(PanelKit::InWellNaturalW(label, fmt));
      ImGui::SetNextItemWidth(cw);
      sCellFmt = PanelKit::InWellFormat(label, fmt != nullptr ? fmt : "", cw);
      return sCellFmt.c_str();
   }
   FieldLabel(label);
   ImGui::SetNextItemWidth(sFieldW);
   return fmt;
}

// Shortcut text in the platform's words: Cmd on macOS, Ctrl elsewhere.

const char* Sc(const char* s)
{
#ifdef __APPLE__
   static std::string buf[8];
   static int next = 0;
   std::string& b = buf[next++ & 7];
   b = s;
   for (size_t at = b.find("Ctrl"); at != std::string::npos; at = b.find("Ctrl", at))
      b.replace(at, 4, "Cmd");
   return b.c_str();
#else
   return s;
#endif
}

void UndoOnActivate(const char* what)
{
   // The model only reaches the saved text at the end of the frame, so the
   // checkpoint taken now still holds the value from before the press.
   if (ImGui::IsItemActivated())
      PushUndoCheckpoint(what);
}

void ModNext(const Layer& l, int field) { sModNext = { l.id, field, false, -1 }; }

// A fixed param of the open document (the brush): no layer, a set index.

void ModNextParam(int slot) { sModNext = { -1, 0, false, slot }; }

int DocNodeIndex()
{
   GraphNode* g = sDocUid != 0 ? FindNodeByUid(sDocUid) : nullptr;
   return g != nullptr ? g->index : -1;
}

bool LayerFieldDriven(Scene2DNode* doc, int layer, int field, int fixed)
{
   const int ni = DocNodeIndex();
   const int slot = fixed >= 0 ? (ni >= 0 ? fixed : -1) : doc != nullptr && ni >= 0 ? doc->SlotFor(layer, field, false) : -1;
   return slot >= 0 && (Modulation::Instance().IsModulated(ni, slot) || Modulation::Instance().HasExpression(ni, slot));
}

void ModBegin()
{
   if (sModNext.field < 0)
      return;
   sModNext.driven = LayerFieldDriven(FindDoc(), sModNext.layer, sModNext.field, sModNext.slot);
   if (sModNext.driven)
      Ui::BeginDisabled();
}

void ModEnd()
{
   if (sModNext.field < 0)
      return;
   if (sModNext.driven)
      Ui::EndDisabled();
   // Modulation lives on the Graph Canvas (the Scene 2D node); the 2D View only shows that a field is driven.
   // A click on a driven field jumps to its node.
   if (sModNext.driven && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
   {
      Tip::Show("%s", T("Driven on canvas"));
      if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
         if (const int ni = DocNodeIndex(); ni >= 0)
         {
            gRequestSelectNodeIndex = ni;
            gRequestFitViewNodeIndex = ni;
         }
   }
   sModNext = {};
}

bool DragRow(const char* label, float* v, float speed, const char* fmt, float lo, float hi)   // ui-audit-ok: sentinel (declaration default, an unbounded drag)
{
   fmt = RowSlot(label, fmt);
   FieldWell::PushStyle();
   const std::string wid = FormParts::Id(label);
   const ImGuiID gid = ImGui::GetID(wid.c_str());
   // Hover the box and just type a digit: the number field opens with that first character in it.
   {
      static ImGuiID sTypeId = 0;
      static ImWchar sTypeCh = 0;
      const ImVec2 mn = ImGui::GetCursorScreenPos(), mx(mn.x + ImGui::CalcItemWidth(), mn.y + ImGui::GetFrameHeight());
      const bool editing = ImGui::TempInputIsActive(gid);
      if (editing && sTypeId == gid && sTypeCh != 0)
      {
         ImGui::GetIO().AddInputCharacter(sTypeCh);
         sTypeId = 0;
         sTypeCh = 0;
      }
      else if (!editing && ImGui::GetCurrentContext()->ActiveId == 0 && ImGui::IsMouseHoveringRect(mn, mx) &&
               ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
      {
         for (const ImWchar c : ImGui::GetIO().InputQueueCharacters)
            if ((c >= '0' && c <= '9') || c == '-' || c == '.')
            {
               sTypeId = gid;
               sTypeCh = c;
               ImGuiContext& g = *ImGui::GetCurrentContext();
               g.NavNextActivateId = gid;
               g.NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
               break;
            }
      }
   }
   ModBegin();
   // AlwaysClamp: a typed number obeys the range too, not only a drag (Shear 99999 stayed in the layer otherwise).
   const bool changed = FieldWell::Drag<float>(wid.c_str(), v, speed, lo, hi, fmt, ImGuiSliderFlags_AlwaysClamp);
   ModEnd();
   FieldWell::PopStyle();
   UndoOnActivate();
   if (changed)
      Touch();
   return changed;
}

// Two or three numbers on one row ("Position  X 120  Y 80"); returns a bit per field that changed.

// `bar`: on a tool bar, where the form's label column (an absolute x) would put the wells over the chips before

// them: the label sits inline on the bar's centre line and each well is as wide as its widest number.

int DragMulti(const char* label, float* const* v, const char* const* fmts, int n, float speed, float lo, float hi,   // ui-audit-ok: sentinel (declaration default, an unbounded drag)
                 const Layer* modLayer, const int* modFields, bool bar)
   {
      if (bar)
      {
         CentredText(ImGui::GetCursorScreenPos().y, label, false);
         FormParts::Inline(0.0f, tok::space_1);
      }
      else
         FieldLabel(label);
      int changed = 0;
      FieldWell::PushStyle();
      ImGui::PushID(label);
      for (int i = 0; i < n; i++)
      {
         if (i > 0)
            FormParts::Inline(0.0f, tok::space_1);
         ImGui::PushID(i);
         if (bar)
         {
            char wide[64];
            std::snprintf(wide, sizeof wide, fmts[i], hi);
            ImGui::SetNextItemWidth(std::max(kWellS, ImGui::CalcTextSize(wide).x + tok::view2d_fit_ratio * tok::space_2));
         }
         else
            ImGui::SetNextItemWidth(PanelKit::StripW(sFieldW, n, i));   // whole-pixel cells that end on the column edge
         if (modLayer != nullptr && modFields != nullptr && modFields[i] >= 0)
            ModNext(*modLayer, modFields[i]);
         ModBegin();
         if (FieldWell::Drag<float>("##v", v[i], speed, lo, hi, fmts[i], ImGuiSliderFlags_AlwaysClamp))
            changed |= 1 << i;
         ModEnd();
         UndoOnActivate();
         ImGui::PopID();
      }
      ImGui::PopID();
      FieldWell::PopStyle();
      if (changed)
         Touch();
      return changed;
   }

   // ui-content-begin: 2D canvas: the document and its on-canvas guides, handles and cursors

// Blend If's grey ramp (Photoshop's sliders): four handles kept in order - black, black to, white from, white.

// Each pair starts as one handle: dragging it moves the pair together; Option (Alt) splits it, and a split half

// then moves alone (drag it back onto its partner, or right-click it, to join them). The cut part of the ramp is veiled and the

// soft range fades, so the row shows what passes. The values read under the ends; double-click resets.

bool BlendIfRamp(const char* id, float* b, float width)
{
   static int sHeld = -1;        // handle held (0..3); with sPair, the pair it leads
   static bool sPair = false;    // dragging a joined pair as one
   static float sGrabDx = 0.0f;  // pointer to handle, so a grab never jumps
   static ImGuiID sHeldId = 0;
   const float fh = ImGui::GetFrameHeight();
   const float lineH = ImGui::GetTextLineHeight();
   const ImVec2 p = ImGui::GetCursorScreenPos();
   const float w = std::max(fh * tok::view2d_blend_if_ramp_ratio, width);
   const float hw = std::round(fh * 0.32f);              // handle half width: the hit and the drawn triangle
   const float h = fh + lineH;                            // ramp + handles, then the values line
   UiInteract::Hit(id, ImVec2(w, h));
   const ImGuiID me = ImGui::GetItemID();
   const float x0 = p.x + hw, x1 = p.x + w - hw;
   const float barT = p.y + tok::space_1, barB = p.y + fh * 0.55f;
   const float triB = p.y + fh;
   auto xOf = [&](float v) { return x0 + std::clamp(v, 0.0f, 1.0f) * (x1 - x0); };
   auto vOf = [&](float x) { return std::clamp((x - x0) / std::max(1.0f, x1 - x0), 0.0f, 1.0f); };
   auto joined = [&](int pair) { return std::fabs(b[pair * 2] - b[pair * 2 + 1]) < 0.5f / 255.0f; };
   const ImGuiIO& io = ImGui::GetIO();
   const bool active = ImGui::IsItemActive() && sHeldId == me;
   bool changed = false;

   // The handle under the pointer (hover and grab): the nearest within reach; a split pair's shared spot picks
   // the half on the pointer's side.
   int under = -1;
   if (ImGui::IsItemHovered() || ImGui::IsItemActivated())
   {
      float best = hw + tok::space_1;
      for (int k = 0; k < 4; k++)
      {
         const float d = std::fabs(io.MousePos.x - xOf(b[k]));
         const bool sideOk = (k == 1 || k == 3) == (io.MousePos.x > xOf(b[k]));
         if (d < best - 0.01f || (std::fabs(d - best) < 0.5f && sideOk))
         {
            best = d;
            under = k;
         }
      }
   }
   if (ImGui::IsItemActivated())
   {
      sHeldId = me;
      sHeld = under;
      sPair = false;
      if (under >= 0)
      {
         const int pair = under / 2;
         sPair = joined(pair) && !io.KeyAlt;
         if (sPair)
            sHeld = pair * 2;
         sGrabDx = io.MousePos.x - xOf(b[sHeld]);
         PushUndoCheckpoint("Blend If");
      }
   }
   if (active && sHeld >= 0)
   {
      const float v = std::round(vOf(io.MousePos.x - sGrabDx) * 255.0f) / 255.0f;
      if (sPair)
      {
         const int k0 = sHeld, k1 = sHeld + 1;
         const float lo = k0 == 0 ? 0.0f : b[k0 - 1], hi = k1 == 3 ? 1.0f : b[k1 + 1];
         const float nv = std::clamp(v, lo, hi);
         if (nv != b[k0] || nv != b[k1])
         {
            b[k0] = b[k1] = nv;
            changed = true;
         }
      }
      else
      {
         const float lo = sHeld == 0 ? 0.0f : b[sHeld - 1], hi = sHeld == 3 ? 1.0f : b[sHeld + 1];
         const float nv = std::clamp(v, lo, hi);
         if (nv != b[sHeld])
         {
            b[sHeld] = nv;
            changed = true;
         }
      }
   }
   if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
   {
      PushUndoCheckpoint("Blend If");
      b[0] = b[1] = 0.0f;
      b[2] = b[3] = 1.0f;
      changed = true;
   }
   // Right-click a handle takes away what it added: a split half folds back onto its partner (the outer one
   // stays), a joined pair goes back to its end (black to 0, white to 255).
   if (ImGui::IsItemHovered() && under >= 0 && MenuParts::RightPressed())
   {
      const int pair = under / 2, outer = pair == 0 ? 0 : 3, inner = pair == 0 ? 1 : 2;
      PushUndoCheckpoint("Blend If");
      if (!joined(pair))
         b[inner] = b[outer];
      else
         b[outer] = b[inner] = pair == 0 ? 0.0f : 1.0f;
      changed = true;
   }
   if ((ImGui::IsItemHovered() && under >= 0) || (active && sHeld >= 0))
   {
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
      if (!active)
         HelpTip("%s", T("Drag to move; Option-drag splits; right-click removes the split"));
   }

   ImDrawList* dl = ImGui::GetWindowDrawList();
   const float rr = tok::radius_control * 0.5f;
   dl->AddRectFilledMultiColor(ImVec2(x0, barT), ImVec2(x1, barB), tok::U32(tok::view2d_fill_shade_xs), tok::U32(tok::view2d_fill_shade_lg),
                               tok::U32(tok::view2d_fill_shade_lg), tok::U32(tok::view2d_fill_shade_xs));
   // What does not pass: veiled outside the outer handles, fading across the soft ranges.
   const ImU32 veil = ImGui::GetColorU32(ImGuiCol_WindowBg, tok::view2d_veil_color_alpha_mul), clear = ImGui::GetColorU32(ImGuiCol_WindowBg, 0.0f);
   if (xOf(b[0]) > x0)
      dl->AddRectFilled(ImVec2(x0, barT), ImVec2(xOf(b[0]), barB), veil);
   if (xOf(b[1]) > xOf(b[0]))
      dl->AddRectFilledMultiColor(ImVec2(xOf(b[0]), barT), ImVec2(xOf(b[1]), barB), veil, clear, clear, veil);
   if (xOf(b[3]) > xOf(b[2]))
      dl->AddRectFilledMultiColor(ImVec2(xOf(b[2]), barT), ImVec2(xOf(b[3]), barB), clear, veil, veil, clear);
   if (xOf(b[3]) < x1)
      dl->AddRectFilled(ImVec2(xOf(b[3]), barT), ImVec2(x1, barB), veil);
   dl->AddRect(ImVec2(x0, barT), ImVec2(x1, barB), FormParts::EdgeCol(), rr);

   // Handles: a joined pair is one triangle; a split pair is two halves, each pointing at its own spot.
   const ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text, tok::view2d_ink_color_alpha_mul_lg), lit = ImGui::GetColorU32(app::AccentEmphasisSelected());
   for (int pair = 0; pair < 2; pair++)
   {
      const ImU32 fill = pair == 0 ? tok::U32(tok::view2d_fill_shade_sm) : tok::U32(tok::view2d_fill_shade_md);
      for (int half = 0; half < 2; half++)
      {
         const int k = pair * 2 + half;
         if (joined(pair) && half == 1)
            break;
         const float x = xOf(b[k]);
         const bool on = (active && (sHeld == k || (sPair && sHeld == pair * 2))) || (!active && under == k) ||
                         (!active && joined(pair) && under / 2 == pair && under >= 0);
         ImVec2 t0(x, barB), t1(x - hw, triB), t2(x + hw, triB);
         if (!joined(pair))
         {
            // The half on the side away from its partner: black's "to" and white's outer point outwards.
            const bool right = half == 1;
            t1 = right ? ImVec2(x, triB) : ImVec2(x - hw, triB);
            t2 = right ? ImVec2(x + hw, triB) : ImVec2(x, triB);
         }
         dl->AddTriangleFilled(t0, t1, t2, fill);
         dl->AddTriangle(t0, t1, t2, on ? lit : ink, on ? tok::view2d_blend_if_ramp_stroke : 1.0f);
      }
   }

   // The values under the ends, compact: one number for a joined pair, "a / b" for a split one.
   auto val = [&](int pair) {
      char buf[24];
      const int a = (int)std::lround(b[pair * 2] * 255.0f), c = (int)std::lround(b[pair * 2 + 1] * 255.0f);
      if (a == c)
         snprintf(buf, sizeof buf, "%d", a);
      else
         snprintf(buf, sizeof buf, "%d / %d", a, c);
      return std::string(buf);
   };
   const ImU32 dim = ImGui::GetColorU32(ImGuiCol_TextDisabled);
   const std::string lv = val(0), rv = val(1);
   dl->AddText(ImVec2(x0 - hw * 0.5f, triB), dim, lv.c_str());
   dl->AddText(ImVec2(x1 + hw * 0.5f - ImGui::CalcTextSize(rv.c_str()).x, triB), dim, rv.c_str());

   if (ImGui::IsItemDeactivated())
   {
      // A half dropped onto its partner joins them again.
      if (sHeld >= 0 && !sPair)
      {
         const int pair = sHeld / 2;
         if (std::fabs(xOf(b[pair * 2]) - xOf(b[pair * 2 + 1])) < hw * 0.5f && !joined(pair))
         {
            b[pair * 2] = b[pair * 2 + 1] = b[sHeld];
            changed = true;
         }
      }
      sHeld = -1;
      sPair = false;
   }
   return changed;
}

   // ui-content-end

bool SliderRow(const char* label, float* v, float lo, float hi, const char* fmt)
{
   fmt = RowSlot(label, fmt);
   ModBegin();
   const bool changed = FieldWell::Slider(FormParts::Id(label).c_str(), v, lo, hi, fmt);
   ModEnd();
   UndoOnActivate();
   if (changed)
      Touch();
   return changed;
}

// An adjustment's key (AdjExtras): an adjustment layer's id, or 100000 + layer id * 64 + effect index.

void KeySource(int key, int& id, int& effect)
{
   id = key;
   effect = -1;
   if (key >= 100000)
   {
      id = (key - 100000) / 64;
      effect = (key - 100000) % 64;
   }
}

const std::vector<float>& DocHistogram(Scene2DNode* doc, int key)
{
   static const std::vector<float> kEmpty;
   if (doc == nullptr)
      return kEmpty;
   if (sHistDoc != sDocUid)
   {
      sHistCache.clear();
      sHistDoc = sDocUid;
   }
   if (sHistCache.size() > tok::view2d_doc_histogram_limit)
      sHistCache.clear();
   HistEntry& e = sHistCache[key];
   const double now = ImGui::GetTime();
   const uint64_t rev = doc->TextureRevision();
   // Never trigger a GPU readback while the user is actively dragging a curve or slider; refresh only when
   // the cache is cold or the document actually changed and at least 0.5 s have elapsed.
   const bool cold = e.at < 0.0;
   const bool stale = !ImGui::IsAnyItemActive() && rev != e.rev && (now - e.at > 0.5);
   if (cold || stale)
   {
      e.at = now;
      e.rev = rev;
      int id = 0, eff = -1;
      KeySource(key, id, eff);
      if (!doc->Histogram(id, e.bins, 64, eff))
         e.bins.clear();
   }
   return e.bins;
}

void HistogramUnder(ImDrawList* dl, ImVec2 p0, ImVec2 p1, const std::vector<float>& bins)
{
   const int n = (int)bins.size();
   const ImU32 col = ImGui::GetColorU32(ImGuiCol_Border, tok::view2d_histogram_under_color_alpha_mul);
   for (int i = 0; i < n; i++)
   {
      const float x0 = p0.x + (p1.x - p0.x) * i / n, x1 = p0.x + (p1.x - p0.x) * (i + 1) / n;
      // ui-content-begin: 2D canvas: the picture's histogram
      dl->AddRectFilled(ImVec2(x0, p1.y - (p1.y - p0.y) * bins[i]), ImVec2(x1, p1.y), col);
      // ui-content-end
   }
}

ImU32 CurveChannelColor(int channel, float alpha)
{
   if (channel == 1) return ImGui::ColorConvertFloat4ToU32(ImVec4(
      ImGui::ColorConvertU32ToFloat4(tok::U32(tok::label_red)).x,
      ImGui::ColorConvertU32ToFloat4(tok::U32(tok::label_red)).y,
      ImGui::ColorConvertU32ToFloat4(tok::U32(tok::label_red)).z, alpha));
   if (channel == 2) return ImGui::ColorConvertFloat4ToU32(ImVec4(
      ImGui::ColorConvertU32ToFloat4(tok::U32(tok::label_green)).x,
      ImGui::ColorConvertU32ToFloat4(tok::U32(tok::label_green)).y,
      ImGui::ColorConvertU32ToFloat4(tok::U32(tok::label_green)).z, alpha));
   if (channel == 3) return ImGui::ColorConvertFloat4ToU32(ImVec4(
      ImGui::ColorConvertU32ToFloat4(tok::U32(tok::label_blue)).x,
      ImGui::ColorConvertU32ToFloat4(tok::U32(tok::label_blue)).y,
      ImGui::ColorConvertU32ToFloat4(tok::U32(tok::label_blue)).z, alpha));
   return ImGui::GetColorU32(ImGuiCol_Text, alpha);
}

   // ui-content-begin: 2D canvas: the document and its on-canvas guides, handles and cursors

void CurveEditor(std::vector<float>& c, int key, const std::vector<float>* hist, int channel,
                    const std::vector<float>* const* otherCh)
   {
      CurveGraph::Opts o;
      o.sample = [](const std::vector<float>& pts, float* out, int n) { Scene2DNode::CurveLut(pts, out, n); };
      o.col = CurveChannelColor(channel, 1.0f);
      o.hist = hist;
      for (int ch = 0; otherCh != nullptr && ch < 3; ch++)
         if (ch + 1 != channel)
            o.ghosts.push_back({ otherCh[ch], CurveChannelColor(ch + 1, tok::view2d_curve_channel_color_alpha) });
      ImGui::PushID((int)(sDocUid & 0x7fffffff));
      if (CurveGraph::Draw((std::string("##curve") + std::to_string(key)).c_str(), c, o))
         Touch();
      ImGui::PopID();
   }

   // ui-content-end

const char* AdjAmountLabel(int t)
{
   using S = Scene2DNode;
   // The slider's own meaning where it is the value itself; "Amount" only where it mixes the look in.
   switch (t)
   {
   case S::kAdjLevels: return "Gamma";
   case S::kAdjPhotoFilter: return "Density";
   case S::kAdjShadowsHighlights: return "Radius";
   case S::kAdjPixelate: case S::kAdjHalftone: return "Size";
   case S::kAdjDither: case S::kAdjPosterize: return "Levels";
   case S::kAdjThreshold: return "Level";
   case S::kAdjBrightness: return "Brightness";
   case S::kAdjContrast: return "Contrast";
   case S::kAdjHue: return "Shift";
   case S::kAdjSaturation: return "Saturation";
   case S::kAdjExposure: return "Exposure";
   case S::kAdjVibrance: return "Vibrance";
   case S::kAdjNoise: return "Amount";
   case S::kAdjTexture: return "Strength";
   case S::kAdjLensBlur: return "Radius";
   default: return "Amount";
   }
}

bool IntRow(const char* label, int* v)
{
   FieldLabel(label);
   ImGui::SetNextItemWidth(sFieldW);
   const bool changed = FieldWell::InputInt(FormParts::Id(label).c_str(), v);
   return changed;
}

bool ComboRow(const char* label, int* v, const std::vector<std::string>& names, int offset)
{
   FieldLabel(label);
   ImGui::SetNextItemWidth(sFieldW);
   const int shown = std::clamp(*v - offset, 0, (int)names.size() - 1);
   bool changed = false;
   if (MenuParts::BeginCombo(FormParts::Id(label).c_str(), names[shown].c_str()))
   {
      for (int i = 0; i < (int)names.size(); i++)
         if (MenuParts::Choice(names[i].c_str(), i == shown) && i != shown)
         {
            PushUndoCheckpoint(kUndo);
            *v = i + offset;
            changed = true;
         }
      MenuParts::EndCombo();
   }
   if (changed)
      Touch();
   return changed;
}

bool BoolRow(const char* label, bool* v)
{
   bool on = *v;
   if (!FormParts::Check(label, &on))
      return false;
   PushUndoCheckpoint(kUndo);
   *v = on;
   Touch();
   return true;
}

bool ColorRow(const char* label, float* rgb)
{
   FieldLabel(label);
   const bool changed = FormParts::ColorDot(FormParts::Id(label).c_str(), rgb, 15.0f, ImGui::GetFrameHeight());
   // One undo step per second of dragging in one row; another row always starts its own step.
   static double sLast = -1.0;
   static ImGuiID sLastRow = 0;
   const ImGuiID row = ImGui::GetID(label);
   if (changed && (row != sLastRow || ImGui::GetTime() - sLast > tok::motion_s_undo_merge))
      PushUndoCheckpoint(kUndo);
   if (changed)
   {
      sLast = ImGui::GetTime();
      sLastRow = row;
      Touch();
   }
   return changed;
}

bool GradientRows(const char* id, std::vector<Scene2DNode::GradStop>& owner, const float a[4], const float b[4])
{
   using G = Scene2DNode::GradStop;
   bool changed = false;
   // Edited on a copy, so a gradient nobody touched keeps no stops of its own.
   std::vector<G> st = owner;
   if (st.size() < tok::view2d_gradient_rows_limit)
   {
      G s0, s1;
      std::copy(a, a + 4, s0.c);
      std::copy(b, b + 4, s1.c);
      s1.t = 1.0f;
      st = { s0, s1 };
   }
   ImGui::PushID(id);
   const ImGuiID key = ImGui::GetID("bar");
   int& pick = sStopPick[key];
   pick = std::clamp(pick, 0, (int)st.size() - 1);
   FieldLabel(T("Gradient"));
   const float w = sFieldW, h = tok::view2d_h, mk = tok::view2d_mk;
   const ImVec2 p0 = ImGui::GetCursorScreenPos();
   UiInteract::Hit("##bar", ImVec2(w, h + mk + tok::space_1));
   ImDrawList* dl = ImGui::GetWindowDrawList();
   auto u32 = [](const float c[4]) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c[0], c[1], c[2], 1.0f)); };
   const float fx0 = p0.x, fx1 = p0.x + w;
   // ui-content-begin: 2D canvas: the user's gradient
   dl->AddRectFilled(p0, ImVec2(fx0 + w * st.front().t, p0.y + h), u32(st.front().c));
   for (size_t i = 1; i < st.size(); i++)
   {
      const float x0 = fx0 + w * st[i - 1].t, x1 = fx0 + w * st[i].t;
      dl->AddRectFilledMultiColor(ImVec2(x0, p0.y), ImVec2(x1, p0.y + h), u32(st[i - 1].c), u32(st[i].c), u32(st[i].c),
                                  u32(st[i - 1].c));
   }
   dl->AddRectFilled(ImVec2(fx0 + w * st.back().t, p0.y), ImVec2(fx1, p0.y + h), u32(st.back().c));
   dl->AddRect(p0, ImVec2(fx1, p0.y + h), ImGui::GetColorU32(ImGuiCol_Border));
   // ui-content-end
   for (int i = 0; i < (int)st.size(); i++)
   {
      const float x = fx0 + w * st[(size_t)i].t, y = p0.y + h + 1.0f;
      // ui-content-begin: 2D canvas: the user's gradient
      dl->AddTriangleFilled(ImVec2(x, y), ImVec2(x - mk * tok::view2d_gradient_rows_ratio, y + mk), ImVec2(x + mk * tok::view2d_gradient_rows_ratio, y + mk), u32(st[(size_t)i].c));
      dl->AddTriangle(ImVec2(x, y), ImVec2(x - mk * tok::view2d_gradient_rows_ratio, y + mk), ImVec2(x + mk * tok::view2d_gradient_rows_ratio, y + mk),
                      ImGui::GetColorU32(i == pick ? ImGuiCol_Text : ImGuiCol_Border), i == pick ? tok::view2d_gradient_rows_stroke : 1.0f);
      // ui-content-end
   }
   const ImVec2 m = ImGui::GetIO().MousePos;
   const float mt = std::clamp((m.x - fx0) / w, 0.0f, 1.0f);
   auto nearest = [&]() {
      int best = -1;
      float bd = 6.0f;
      for (int i = 0; i < (int)st.size(); i++)
      {
         const float d = std::fabs(fx0 + w * st[(size_t)i].t - m.x);
         if (d < bd) { bd = d; best = i; }
      }
      return best;
   };
   if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
   {
      PushUndoCheckpoint(kUndo);
      int hit = nearest();
      if (hit < 0 && (int)st.size() < Scene2DNode::kMaxStops)
      {
         G g;
         g.t = mt;
         Scene2DNode::GradAt(st, a, b, mt, g.c);
         st.push_back(g);
         hit = (int)st.size() - 1;
         changed = true;
      }
      if (hit >= 0)
      {
         sStopDrag = hit;
         sStopDragId = key;
         pick = hit;
      }
   }
   if (MenuParts::ContextClicked() && st.size() > tok::view2d_gradient_rows_limit)
   {
      const int hit = nearest();
      if (hit >= 0)
      {
         PushUndoCheckpoint(kUndo);
         st.erase(st.begin() + hit);
         pick = 0;
         changed = true;
      }
   }
   if (sStopDragId == key && sStopDrag >= 0 && sStopDrag < (int)st.size())
   {
      if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
      {
         if (st[(size_t)sStopDrag].t != mt)
         {
            st[(size_t)sStopDrag].t = mt;
            changed = true;
         }
      }
      else
      {
         // Released well below the bar: the stop goes (Photoshop's drag-off).
         if (m.y > p0.y + h + mk + 24.0f && st.size() > tok::view2d_gradient_rows_limit)
         {
            st.erase(st.begin() + sStopDrag);
            changed = true;
         }
         sStopDrag = -1;
         sStopDragId = 0;
      }
   }
   // Keep the picked stop picked while the list re-sorts.
   G picked = st[(size_t)std::clamp(pick, 0, (int)st.size() - 1)];
   const bool dragging = sStopDragId == key && sStopDrag >= 0;
   Scene2DNode::SortStops(st);
   for (int i = 0; i < (int)st.size(); i++)
      if (st[(size_t)i] == picked)
      {
         if (dragging && sStopDrag == pick)
            sStopDrag = i;
         pick = i;
         break;
      }
   G& g = st[(size_t)pick];
   changed |= ColorRow(T("Stop"), g.c);
   changed |= SliderRow(T("Stop alpha"), &g.c[3], 0.0f, 1.0f, "%.2f");
   float loc = g.t * 100.0f;
   if (SliderRow(T("Location"), &loc, params::view2d::loc_lo, params::view2d::loc_hi, "%.0f%%"))
   {
      g.t = loc / 100.0f;
      changed = true;
   }
   ImGui::PopID();
   if (changed)
   {
      Scene2DNode::SortStops(st);
      owner = st;
      Touch();
   }
   return changed;
}

int& AdjChannel(int key) { return sAdjChMap[key]; }

// The colour an adjustment's eyedropper reads: the picture under that adjustment (Photoshop samples the input, so a

// second pick on the same spot lands on the same point), an N x N average. False off the document.

bool PickUnderAdj(Scene2DNode* doc, int key, float x, float y, float rgb[3], int size)
{
   int id = 0, eff = -1;
   KeySource(key, id, eff);
   std::vector<uint8_t> px;
   if (doc == nullptr || !doc->PictureUnder(id, eff, 0, px))
      return false;
   const int W = doc->Doc().w, H = doc->Doc().h, cx = (int)std::floor(x), cy = (int)std::floor(y);
   if (px.size() != (size_t)W * H * params::view2d::rgba_bytes || cx < 0 || cy < 0 || cx >= W || cy >= H)
      return false;
   const int r = std::max(0, size / params::view2d::sample_half);
   double sum[3] = { 0, 0, 0 };
   int n = 0;
   for (int yy = std::max(0, cy - r); yy <= std::min(H - 1, cy + r); yy++)
      for (int xx = std::max(0, cx - r); xx <= std::min(W - 1, cx + r); xx++)
      {
         const uint8_t* p = &px[((size_t)yy * W + xx) * 4];
         for (int c = 0; c < 3; c++)
            sum[c] += p[c] / 255.0;
         n++;
      }
   for (int c = 0; c < 3; c++)
      rgb[c] = (float)(sum[c] / std::max(1, n));
   return n > 0;
}

// The y of a curve at x, and the point at x (added when none is near).

float CurveAt(const std::vector<float>& c, float x)
{
   float lut[256];
   Scene2DNode::CurveLut(c, lut, 256);
   return lut[std::clamp((int)(x * 255.0f + 0.5f), 0, 255)];
}

int CurvePointAt(std::vector<float>& c, float x)
{
   const int n = (int)c.size() / tok::view2d_n_ratio;
   for (int i = 0; i < n; i++)
      if (std::fabs(c[(size_t)i * 2] - x) < 0.03f)  // ui-audit-ok: model (curve point pick tolerance, in curve units 0-1)
         return i;
   if (n >= 16)
      return -1;
   const float y = CurveAt(c, x);
   int at = 1;
   while (at < n - 1 && c[(size_t)at * 2] < x)
      at++;
   c.insert(c.begin() + at * 2, { x, y });
   return at;
}

bool NodeRow(const char* label, uint64_t* uid, bool allowNone, const std::string& key)
{
   FieldLabel(label);
   CanvasLink::Spec spec;
   spec.owner = "v2d.row." + key;
   spec.kind = T("picture node");
   const uint64_t docUid = sDocUid;
   spec.accepts = [docUid](const GraphNode& gn)
   {
      const GraphNode* dgn = FindNodeByUid(docUid);
      const auto* doc = dgn != nullptr ? dynamic_cast<const Scene2DNode*>(dgn->node.get()) : nullptr;
      return gn.uid != docUid && View2DCanAdd(gn) && !WouldCreateDocCycle(doc, gn.node.get());
   };
   spec.onPicked = [key](uint64_t u) { sRowPick = { key, u, true }; };
   CanvasLink::Field(FormParts::Id(label).c_str(), *uid, spec, allowNone, sFieldW);
   if (!sRowPick.has || sRowPick.key != key)
      return false;
   sRowPick.has = false;
   if (sRowPick.uid == *uid)
      return false;
   PushUndoCheckpoint(kUndo);
   *uid = sRowPick.uid;
   Touch();
   return true;
}

// 3x3 anchor picker (row major from top left).

bool AnchorRow(const char* label, int* anchor)
{
   // The label sits on the grid's centre line, as every other label sits on its field's.
   const float cell = tok::view2d_cell;
   const ImVec2 row = ImGui::GetCursorScreenPos();
   ImGui::SetCursorScreenPos(ImVec2(row.x, row.y + std::round((cell * tok::view2d_anchor_row_ratio - ImGui::GetFrameHeight()) * 0.5f)));
   FieldLabel(label);
   ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, row.y));
   ImDrawList* dl = ImGui::GetWindowDrawList();
   bool changed = false;
   const ImVec2 p = ImGui::GetCursorScreenPos();
   UiInteract::Hit(FormParts::Id(label).c_str(), ImVec2(cell * tok::view2d_anchor_row_ratio, cell * tok::view2d_anchor_row_ratio));
   if (*anchor == 4)
      UiAudit::NoteOn();   // the grid's centre cell is the chosen one: a click there rightly changes nothing
   if (ImGui::IsItemClicked())
   {
      const ImVec2 m = ImGui::GetIO().MousePos;
      const int cx = std::clamp((int)((m.x - p.x) / cell), 0, tok::view2d_cx_hi), cy = std::clamp((int)((m.y - p.y) / cell), 0, tok::view2d_cx_hi);
      *anchor = cy * tok::view2d_anchor_ratio + cx;
      changed = true;
   }
   for (int i = 0; i < 9; i++)
   {
      const ImVec2 c(p.x + (i % tok::view2d_anchor_row_period + tok::view2d_anchor_row_inset) * cell, p.y + (i / tok::view2d_anchor_row_scale + tok::view2d_anchor_row_inset) * cell);
      LayerParts::AnchorDot(dl, c, i == *anchor);
   }
   return changed;
}

// ---- render ----------------------------------------------------------

OutputNode* FindOutput()
{
   GraphNode* self = DocGraphNode();
   if (self == nullptr)
      return nullptr;
   for (GraphNode& gn : gNodes)
      if (auto* o = dynamic_cast<OutputNode*>(gn.node.get()))
         if (o->Input().GetSource() == self->node.get())
            return o;
   return nullptr;
}

OutputNode* EnsureOutputImpl()
{
   if (OutputNode* found = FindOutput())
      return found;
   GraphNode* self = DocGraphNode();
   if (self == nullptr)
      return nullptr;
   const int selfIndex = self->index;
   const ImVec2 at = NodePos(*self);
   GraphNode* spawned = SpawnNode("Output", "Utility", at.x + 320.0f, at.y);
   std::string error;
   if (spawned == nullptr)
      return nullptr;
   auto* out = dynamic_cast<OutputNode*>(spawned->node.get());
   return ConnectNodes(selfIndex, 0, spawned->index, 0, error) ? out : nullptr;
}

bool EndsWith(const std::string& text, const char* tail)
{
   const size_t n = std::strlen(tail);
   return text.size() >= n && text.compare(text.size() - n, n, tail) == 0;
}

// A file the user is asked for. An agent names it in its call instead; without one nothing opens and it is told so.
static bool AgentFile(std::string& path)
{
   if (!sAgentFile.on)
      return false;
   sAgentFile.asked = true;
   path = sAgentFile.path;
   return true;
}

std::string AskSaveFile(const std::string& name, const std::string& ext)
{
   std::string path;
   return AgentFile(path) ? path : Platform::SaveLayeredDialog(name, ext);
}

std::string AskSaveRender(const std::string& name, bool video)
{
   std::string path;
   return AgentFile(path) ? path : Platform::SaveRenderDialog(name, video);
}

std::string AskOpenImage()
{
   std::string path;
   return AgentFile(path) ? path : Platform::OpenImageDialog();
}

std::vector<std::string> AskOpenFiles(const char* title, const std::vector<std::string>& exts)
{
   std::string path;
   if (!AgentFile(path))
      return Platform::OpenFilesDialog(title, exts);
   return path.empty() ? std::vector<std::string>() : std::vector<std::string>{ path };
}

bool AuditNoDialog()
{
#ifdef IMGUI_ENABLE_TEST_ENGINE
   if (getenv("INFINITE_UIAUDIT_VIEW2D") != nullptr)
   {
      sAuditDialogs++;
      return true;
   }
#endif
   return false;
}

void RenderImage()
{
   if (gOfflineRender.active || AuditNoDialog())
      return;
   const std::string path = AskSaveRender(sImageFormat == 1 ? "infinite_2d.jpg" : "infinite_2d.png", false);
   if (path.empty())
      return;
   if (OutputNode* out = EnsureOutputImpl())
   {
      out->exportImagePath = path;
      out->imageFormat = EndsWith(path, ".jpg") || EndsWith(path, ".jpeg") ? 1 : 0;
      sStillPath = path;
   }
}

void RenderAnimation(Scene2DNode* doc)
{
   if (gOfflineRender.active || AuditNoDialog())
      return;
   const std::string path = AskSaveRender(sVideoFormat == 1 ? "infinite_2d.mov" : "infinite_2d.mp4", true);
   if (path.empty())
      return;
   if (OutputNode* out = EnsureOutputImpl())
   {
      out->recordVideoPath = path;
      out->videoFormat = EndsWith(path, ".mov") ? 1 : 0;
      out->offlineDurationSeconds = std::max(1, (int)std::lround(doc->Doc().seconds));
      out->offlineFps = std::max(1, (int)std::lround(doc->Doc().fps));
      sLastRender = path;
      StartOfflineRenderSession(out);
   }
}

void PumpStill()
{
   OutputNode* out = sStillPath.empty() ? nullptr : FindOutput();
   if (out == nullptr || out->GetOutputWidth() <= 0)
      return;
   // Layers left out of export: draw the document once without them for the file.
   Scene2DNode* doc = FindDoc();
   bool hide = false;
   if (doc != nullptr)
      for (const Layer& l : doc->Layers())
         hide = hide || l.noExport;
   if (hide)
   {
      static int ef = tok::view2d_ef;
      Scene2DNode::sExport = true;
      doc->CookIfNeeded(++ef);
      out->CookIfNeeded(ef);
   }
   ExportImage(out, sStillPath, std::clamp(out->jpegQuality, 1, 100));
   Scene2DNode::sExport = false;
   sLastRender = sStillPath;
   sStillPath.clear();
}

// A selection edit is an undo step: the selection is saved in the document text.

void SelStep(const char* label)
{
   PushUndoCheckpoint(label);
   Touch();
}

// Delete and the fill keys. how: 0 clear, 1 foreground, 2 background, 3.. the Fill dialog's choice.

// Inside the selection when there is one, else the whole layer.

bool ClearOrFill(Scene2DNode* doc, int how, float opacity)
{
   if (doc->quickMask || PaintRefused(doc))
      return false;
   // The filter mask targeted: Clear hides the effects in the selection (black), a fill lays the colour's grey.
   if (const Layer* fa = Active(doc); sEditFxMask && fa != nullptr && fa->HasFilterMask())
   {
      const float* c = how == 1 ? sFg : how == 2 ? sBg : nullptr;
      const float g = how == 0 || how == 3 ? 0.0f : how == 4 ? 1.0f : c != nullptr ? (c[0] + c[1] + c[2]) / 3.0f : 0.5f;
      const size_t undo0 = gUndoStack.size();
      PushUndoCheckpoint(how == 0 ? "Clear" : "Fill");
      const bool ok = doc->FillFilterMask(fa->id, g);
      if (!ok)
         RollbackUndoTo(undo0);
      Touch();
      return ok;
   }
   if (how == 0)
      TargetSelection(doc);
   const Layer* a = Active(doc);
   // Delete on a live layer (node, text, vector) hides the selected area with a mask: the layer stays editable.
   if (how == 0 && a != nullptr && a->kind != Kind::Paint && a->kind != Kind::Group && SelectionActsOnPixels(doc))
   {
      PushUndoCheckpoint("Clear");
      // The selection as the mask, inverted: past the canvas the layer stays shown.
      if (doc->MaskFromSelection(a->id))
         doc->InvertPixelMask(a->id);
      Touch();
      return true;
   }
   if (how == 0 && (a == nullptr || a->kind != Kind::Paint))
      return false;
   PushUndoCheckpoint(how == 0 ? "Clear" : "Fill");
   int target = 0;
   const int id = PaintTarget(doc, target, how != 0);
   if (id <= 0 || target != 0)
      return false;
   static const float kBlack[3] = { 0, 0, 0 }, kWhite[3] = { 1, 1, 1 }, kGrey[3] = { 0.5f, 0.5f, 0.5f };
   const float* c = how == 1 ? sFg : how == 2 ? sBg : how == 3 ? kBlack : how == 4 ? kWhite : kGrey;
   const bool ok = how == 0 ? doc->ClearPixels(id) : doc->FillPixels(id, c, opacity);
   Touch();
   return ok;
}

// Copy / Cut / Ctrl+J with a pixel selection on a paint layer: a new paint layer holding only the selected

// pixels (Photoshop's Layer via Copy / Layer via Cut). Returns its id, 0 when the selection does not apply.

// A pixel selection with no layer picked acts on the topmost visible pixel layer (Affinity always has one picked):

// drawing a marquee, lasso or wand selection over a photo and pressing Copy copies those pixels.

void PickPixelLayerForSelection(Scene2DNode* doc)
{
   if (!sSel.empty() || !doc->HasSelection() || doc->quickMask)
      return;
   TargetSelection(doc);
}

// A selection copies pixels from any layer that draws them; the live layer itself is never flattened (matrix: Copy).

bool SelectionActsOnPixels(Scene2DNode* doc)
{
   PickPixelLayerForSelection(doc);
   const Layer* a = Active(doc);
   return a != nullptr && (a->kind == Kind::Paint || a->kind == Kind::Node || a->kind == Kind::Text || a->kind == Kind::Vector) &&
          doc->HasSelection() && !doc->quickMask;
}

// The selected pixels of the active layer as a new paint layer above it, same group (Layer via Copy / Cut).

// A text, vector or node layer stays live: its copy is rasterised, and a cut hides the area with a mask instead of

// destroying the layer.

int SelectionToLayer(Scene2DNode* doc, bool cut)
{
   if (!SelectionActsOnPixels(doc))
      return 0;
   const int src = Active(doc)->id;
   const Kind kind = Active(doc)->kind;
   int nid = 0;
   if (kind == Kind::Paint)
      nid = doc->Duplicate(src);
   else if (kind == Kind::Node)
   {
      // A duplicate of the node layer, drawn into pixels in its place.
      static int sCopyFrame = 1 << 22;
      const int dup = doc->Duplicate(src);
      nid = dup > 0 ? doc->RasterizeNodeLayer(dup, ++sCopyFrame) : 0;
      if (nid == 0 && dup > 0)
         doc->RemoveLayer(dup, false);
   }
   else
   {
      nid = doc->Duplicate(src);
      if (nid > 0 && !doc->RasterizeLayer(nid))
      {
         doc->RemoveLayer(nid, false);
         nid = 0;
      }
   }
   if (nid <= 0)
      return 0;
   if (Layer* n = doc->FindLayer(nid))
   {
      n->lock = 0;
      n->maskUid = 0;
   }
   doc->InvertSelection();
   doc->ClearPixels(nid);
   doc->InvertSelection();
   if (cut)
   {
      if (kind == Kind::Paint)
         doc->ClearPixels(src);
      else
      {
         // The cut area hidden on the live layer: a mask that shows everything but the selection.
         if (doc->MaskFromSelection(src))
            doc->InvertPixelMask(src);
      }
   }
   return nid;
}

bool CanLift(Scene2DNode* doc)
{
   if (sFloat.id != 0 || sSel.size() != 1 || !SelectionActsOnPixels(doc))
      return false;
   const Layer* a = Active(doc);
   return a != nullptr && a->kind == Kind::Paint && !a->is3d && Movable(doc, *a) &&
          (LockOf(doc, *a) & (Scene2DNode::kLockPixels | Scene2DNode::kLockAll)) == 0;
}

// Call after the action's undo checkpoint. False: nothing lifted, the action takes whole layers.

bool LiftSelection(Scene2DNode* doc)
{
   if (!CanLift(doc))
      return false;
   const Layer* a = Active(doc);
   Float f;
   f.src = a->id;
   f.tiles = a->tiles;
   f.sel = doc->SelectionPixels();
   // A transparency lock does not stop the pixels floating (PhotoCraft locked_for_float): the cut is let
   // through it, then the locks go back as they were.
   std::vector<std::pair<int, unsigned>> held;
   for (int id = a->id, guard = 0; id != 0 && guard < 64; guard++)
   {
      Layer* l = doc->FindLayer(id);
      if (l == nullptr)
         break;
      held.emplace_back(id, l->lock);
      l->lock &= ~(unsigned)Scene2DNode::kLockAlpha;
      id = l->parent;
   }
   f.id = SelectionToLayer(doc, true);
   for (const auto& [id, lock] : held)
      if (Layer* l = doc->FindLayer(id))
         l->lock = lock;
   if (f.id == 0)
      return false;
   f.at = *doc->FindLayer(f.id);
   f.docUid = sDocUid;
   sFloat = std::move(f);
   SelectOnly(sFloat.id);
   return true;
}

void DropFloat(Scene2DNode* doc)
{
   if (sFloat.id == 0)
      return;
   const Float f = std::move(sFloat);
   sFloat = Float();
   const Layer* fl = doc->FindLayer(f.id);
   Layer* sl = doc->FindLayer(f.src);
   if (fl == nullptr || sl == nullptr)
      return;
   float m0[6], m1[6];
   doc->LayerMatrix(f.at, m0);
   doc->LayerMatrix(*fl, m1);
   bool moved = fl->warpOn != f.at.warpOn;
   for (int k = 0; k < 6; k++)
      moved |= std::fabs(m0[k] - m1[k]) > 1e-4f;
   for (int k = 0; k < 8 && fl->warpOn; k++)
      moved |= fl->warp[k] != f.at.warp[k];
   if (!moved)
   {
      sl->tiles = f.tiles;
      doc->RemoveLayer(f.id, false);
      doc->Commit();
   }
   else
   {
      const Layer after = *fl;
      static int sDropFrame = 1 << 23;
      if (doc->StampLayerInto(f.id, f.src, ++sDropFrame))
         doc->CarrySelection(f.sel, f.at, after);
   }
   if (doc->FindLayer(f.src) != nullptr)
      SelectOnly(f.src);
   Touch();
}

bool FreeTransformOn(Scene2DNode* doc) { return sFreeT.doc != nullptr && sFreeT.doc == doc; }

void BeginFreeTransform(Scene2DNode* doc)
{
   sFreeT = FreeTransform();
   const size_t undo0 = gUndoStack.size();
   const bool lift = CanLift(doc);
   if (lift)
   {
      PushUndoCheckpoint("Free transform");
      if (!LiftSelection(doc))
      {
         RollbackUndoTo(undo0);
         return;
      }
   }
   for (int id : MovingIds(doc))
      if (const Layer* l = doc->FindLayer(id))
         sFreeT.before.push_back(*l);
   if (sFreeT.before.empty())
   {
      DropFloat(doc);
      if (lift)
         RollbackUndoTo(undo0);
      return;
   }
   sFreeT.doc = doc;
   sFreeT.undo0 = undo0;
   sFreeT.prevTool = sTool;
   sFreeMode = kFreeAny;
   if (!lift)
      PushUndoCheckpoint("Free transform");
   sTool = kMove;
}

void EndFreeTransform(Scene2DNode* doc, bool keep)
{
   if (!FreeTransformOn(doc))
   {
      sFreeT = FreeTransform();
      return;
   }
   if (!keep)
   {
      for (const Layer& b : sFreeT.before)
         if (Layer* l = doc->FindLayer(b.id))
            *l = b;
      DropFloat(doc);   // back where it was lifted: the layer gets its own pixels back
      if (sFreeT.undo0 != (size_t)-1)
         RollbackUndoTo(sFreeT.undo0);
      Touch();
   }
   else
      DropFloat(doc);
   sTool = sFreeT.prevTool;
   sFreeMode = kFreeAny;
   sFreeT = FreeTransform();
}

bool CancelOp(Scene2DNode* doc)
{
   const int k = sOp.kind;
   const bool layers = k == 1 || k == 2 || k == 3 || k == 16 || k == 18 || k == 20 || k == 21;
   if (layers)
   {
      for (const Layer& b : sOp.before)
         if (Layer* l = doc->FindLayer(b.id))
            *l = b;
      if (Layer* l = doc->FindLayer(sOp.l0.id))
         if (std::none_of(sOp.before.begin(), sOp.before.end(), [&](const Layer& b) { return b.id == l->id; }))
            *l = sOp.l0;
      if (sOp.undo0 != (size_t)-1)
         RollbackUndoTo(sOp.undo0);
      Touch();
   }
   else if (k == 5)
   {
      std::copy(sOp.cropWas, sOp.cropWas + 4, sCrop);
      std::copy(std::begin(sOp.quadWas), std::end(sOp.quadWas), sCropQuad);
   }
   else if (k == 19)
      sZoom = sOp.zoom0, sPan = sOp.pan0;
   else if (k == 22)
      sViewAngle = sOp.angle0, sPan = sOp.pan0;
   else if (k != 8 && k != 9 && k != 10 && k != 17)
      return false;
   sOp = Op();
   sSnapX.clear();
   sSnapY.clear();
   return true;
}

// A crop box under 2 px on a side is no box (a click without a drag); a Perspective quad must be convex.

bool CropBoxOk()
{
   if (sCropPersp)
   {
      int w = 0, h = 0;
      return Scene2DNode::PerspectiveCropSize(CropQuadF(), 0, 0, 0, 0, w, h);
   }
   return std::fabs(sCrop[2] - sCrop[0]) >= 2.0f && std::fabs(sCrop[3] - sCrop[1]) >= 2.0f;
}

bool RowDupHovered() { return ImGui::GetFrameCount() - sRowDupFrame <= 1; }

// Over the last item: marks the frame and returns true when Shift+D (the 2D duplicate key) went down.

bool RowDupPressed()
{
   if (!ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) || ImGui::GetIO().WantTextInput)
      return false;
   sRowDupFrame = ImGui::GetFrameCount();
   return Keymap::Pressed(Keymap::Act::V2DuplicateLayerD);
}

// Layer edits work from the layer list as well as the canvas: delete, copy, cut, paste, duplicate, group,

// clip, restack and select all.

void HandleLayerKeys(Scene2DNode* doc, bool cmd, bool shift, bool alt, bool onCanvas)
{
   // Chords come from the Keymap's 2D View rows (the menus show the same rows), against this view's own
   // modifier flags (cmd folds in the self-test switch).
   using Keymap::Act;
   auto on = [&](Act a) { return Keymap::PressedWith(a, cmd, shift, alt); };
   const bool del = Keymap::KeyPressed(Act::Delete) || Keymap::KeyPressed(Act::DeleteAlt);
   if (on(Act::V2FillWindow))
   {
      ViewDockToggleFill(2);
      return;
   }
   if (on(Act::V2Fill))
      sFillAsk = true;
   // Alt+Backspace fills with the foreground, Cmd/Ctrl+Backspace with the background (inside the selection when
   // there is one); Delete with a selection clears the pixels inside it and keeps the layer.
   if ((alt || cmd) && del)
      ClearOrFill(doc, alt ? 1 : 2);
   else if (del)
   {
      if (SelectionActsOnPixels(doc))
         ClearOrFill(doc, 0);
      else
         sPending.what = Pending::Delete;
   }
   if (on(Act::V2DuplicateLayer) || (on(Act::V2DuplicateLayerD) && !RowDupHovered()))
      sPending.what = Pending::Duplicate;
   if (on(Act::V2Rename))
   {
      if (Layer* active = Active(doc))
      {
         sRename = active->id;
         std::snprintf(sRenameBuf, sizeof(sRenameBuf), "%s", LayerName(*active).c_str());
      }
      else
      {
         PushUndoCheckpoint("Rulers");
         doc->Doc().rulers = !doc->Doc().rulers;
         Touch();
      }
   }
   if (on(Act::V2MergeDown)) sPending.what = Pending::MergeDown;
   if (on(Act::V2MergeVisible)) sPending.what = Pending::MergeVisible;
   if (on(Act::V2StampDown)) sPending.what = Pending::StampDown;
   if (on(Act::V2StampVisible)) sPending.what = Pending::StampVisible;
   if (on(Act::V2CopyMerged)) sPending.what = Pending::CopyMerged;
   if (on(Act::V2LayerViaCut) && SelectionActsOnPixels(doc))
   {
      PushUndoCheckpoint("Layer via cut");
      if (const int nid = SelectionToLayer(doc, true))
         SelectOnly(nid);
   }
   if (on(Act::V2Copy)) sPending.what = Pending::Copy;
   if (on(Act::V2Cut)) sPending.what = Pending::Cut;
   if (on(Act::V2Paste)) sPending.what = Pending::Paste;
   if (on(Act::V2Group)) sPending.what = Pending::Group;
   if (on(Act::V2Ungroup)) sPending.what = Pending::Ungroup;
   if (on(Act::V2ClipMask))
      if (Layer* a = Active(doc))
      {
         PushUndoCheckpoint("Clipping mask");
         a->clip = !a->clip;
         Touch();
      }
   if (on(Act::V2SendBackward)) Restack(doc, 0);
   if (on(Act::V2SendToBack)) Restack(doc, 2);
   if (on(Act::V2BringForward)) Restack(doc, 1);
   if (on(Act::V2BringToFront)) Restack(doc, 3);
   // Cmd+Shift+. / , step a type layer's size (2 px; with Alt, 10 px).
   const bool bigger = on(Act::V2TypeBigger);
   if (bigger || on(Act::V2TypeSmaller))
      if (Layer* a = Active(doc); a != nullptr && a->kind == Kind::Text)
      {
         const float step = params::view2d::type_size_step * (alt ? params::view2d::type_size_more : 1.0f);
         PushUndoCheckpoint("Type size");
         doc->StepTypeSize(a->id, std::string::npos, std::string::npos, bigger ? step : -step);
         Touch();
      }
   const bool all = on(Act::V2SelectAll);
   if (all && onCanvas && PixelTool(sTool))
   {
      SelStep("Select all");
      doc->SelectAll();
   }
   else if (all)
   {
      sSel.clear();
      for (const Layer& l : doc->Layers())
         if (l.parent == 0)
            sSel.push_back(l.id);
   }
}

// The document's own shortcuts: rendering, the view's fit and turn, and its switches.
void HandleDocKeys(Scene2DNode* doc, bool cmd, bool shift, bool alt)
{
   using Keymap::Act;
   auto on = [&](Act a) { return Keymap::PressedWith(a, cmd, shift, alt); };
   if (on(Act::V2RenderImage))
      sPending.what = Pending::RenderImage;
   if (on(Act::V2RenderAnim))
      sPending.what = Pending::RenderAnim;
   if (on(Act::V2ResetRotation))
      TurnViewAbout(doc, -sViewAngle, ImVec2((sViewMn.x + sViewMx.x) * 0.5f, (sViewMn.y + sViewMx.y) * 0.5f));
   else if (on(Act::V2Fit))
      FitView(doc);
   if (on(Act::V2ActualPixels)) { sZoom = 1.0f; sPan = ImVec2(0, 0); }
   Scene2DNode::Document& d = doc->Doc();
   // The view switches are saved with the document, so each is an undo step like the same switch in the Document tab.
   auto flip = [&](bool& v, const char* label)
   {
      PushUndoCheckpoint(label);
      v = !v;
      Touch();
   };
   if (on(Act::V2Grid)) flip(d.grid, "Grid");
   if (on(Act::V2Rulers)) flip(d.rulers, "Rulers");
   if (on(Act::V2Guides)) flip(d.guidesOn, "Guides");
   if (on(Act::V2Snap)) flip(d.snap, "Snap");
}

void HandleKeys(Scene2DNode* doc, bool hovered)
{
   const ImGuiIO& io = ImGui::GetIO();
   if (sSpringKey != ImGuiKey_None && !ImGui::IsKeyDown(sSpringKey) && sOp.kind == 0)
   {
      if (ImGui::GetTime() - sSpringT > tok::motion_s_spring)
         sTool = sSpringPrev;
      sSpringKey = ImGuiKey_None;
   }
   if ((!hovered && (!sPanelHovered || ImGui::IsAnyItemActive())) || ImGui::GetIO().WantTextInput)
      return;
   gView2DClaimedKeys = true;
   const bool cmd = io.KeyCtrl || io.KeySuper || gView2DTestCmd;
   const bool shift = io.KeyShift, alt = io.KeyAlt;
   auto key = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); };
   auto rep = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, true); };
   if (!hovered)
   {
      HandleLayerKeys(doc, cmd, shift, alt, false);
      return;
   }
   // Plain letters only: Shift+letter belongs to the app (Shift+R Piano Roll, Shift+E Curve Editor, Shift+J Drums).
   if (!cmd && !alt && !shift)
   {
      const int toolWas = sTool;
      struct Spring { int was; ~Spring() {
         if (sTool == was)
            return;
         for (int k = ImGuiKey_A; k <= ImGuiKey_Z; k++)
            if (ImGui::IsKeyPressed((ImGuiKey)k, false))
            {
               sSpringKey = (ImGuiKey)k;
               sSpringPrev = was;
               sSpringT = ImGui::GetTime();
            }
      } } spring{ toolWas };
      if (key(ImGuiKey_V)) sTool = kMove;
      if (key(ImGuiKey_C)) sTool = kCrop;
      if (key(ImGuiKey_H)) sTool = kHand;
      if (key(ImGuiKey_Z)) sTool = kZoom;
      // A key pressed again steps through the tools that share it (Photoshop's Shift-cycling, without Shift).
      auto cycle = [](std::initializer_list<int> ts) {
         const int* b = ts.begin();
         for (size_t i = 0; i < ts.size(); i++)
            if (b[i] == sTool) { sTool = b[(i + 1) % ts.size()]; return; }
         sTool = *b;
      };
      if (key(ImGuiKey_B)) cycle({ kBrush, kMixer, kColourReplace });
      if (key(ImGuiKey_E)) cycle({ kEraser, kBgErase, kFloodErase });
      if (key(ImGuiKey_G)) cycle({ kFill, kGradient });
      if (key(ImGuiKey_S)) cycle({ kClone, kPatternStamp, kUndoBrush });
      if (key(ImGuiKey_J)) cycle({ kHeal, kBlemish, kPatch, kCAMove, kInpaint, kRedEye });
      if (sTool == kInpaint && !sRemoveQueue.empty() && (key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter)))
         RunRemove(doc);
      if (key(ImGuiKey_R)) cycle({ kBlur, kSharpen, kMedian });
      if (key(ImGuiKey_O)) cycle({ kDodge, kBurn, kSponge });
      if (key(ImGuiKey_I)) cycle({ kPick, kStylePick, kMeasure });
      if (key(ImGuiKey_M)) sTool = kMarquee;
      if (key(ImGuiKey_L)) sTool = kLasso;
      if (key(ImGuiKey_W)) cycle({ kWand, kSelBrush, kObjectSel });
      if (key(ImGuiKey_P)) sTool = kPen;
      if (key(ImGuiKey_A)) sTool = kNode;
      if (key(ImGuiKey_U)) sTool = kShape;
      if (key(ImGuiKey_T)) sTool = kText;
      if (key(ImGuiKey_Comma)) StepPreset(-1);
      if (key(ImGuiKey_Period)) StepPreset(1);
   }
   using Keymap::Act;
   auto on = [&](Act a) { return Keymap::PressedWith(a, cmd, shift, alt); };
   if (Keymap::Cancel(false) && sOp.kind != 0 && CancelOp(doc))
      return;
   if (sFreeT.doc != nullptr && (sFreeT.doc != doc || sTool != kMove))
   {
      const int chosen = sTool;   // picking another tool keeps what was done and stays on that tool
      EndFreeTransform(sFreeT.doc == doc ? doc : nullptr, true);
      sTool = chosen;
   }
   if (FreeTransformOn(doc) && sOp.kind == 0)
   {
      if (key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter))
      {
         EndFreeTransform(doc, true);
         return;
      }
      if (key(ImGuiKey_Escape))
      {
         EndFreeTransform(doc, false);
         return;
      }
   }
   if (sCam.doc != nullptr && (sCam.doc != doc || sTool != kCAMove))
      CamEnd(sCam.doc == doc);   // another tool keeps the held drop; another document drops it
   if (sCam.doc == doc && sOp.kind == 0)
   {
      if (key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter))
      {
         CamEnd(true);
         return;
      }
      if (key(ImGuiKey_Escape))
      {
         CamEnd(false);
         return;
      }
   }
   if (on(Act::V2FreeTransform))
   {
      if (FreeTransformOn(doc))
         EndFreeTransform(doc, true);
      else
         BeginFreeTransform(doc);
      return;
   }
   if (HandleVectorKeys(doc))
      return;
   HandlePixelKeys(doc, cmd, shift);
   HandleDocKeys(doc, cmd, shift, alt);
   const ImVec2 mid((sViewMn.x + sViewMx.x) * 0.5f, (sViewMn.y + sViewMx.y) * 0.5f);
   if (cmd && (rep(ImGuiKey_Equal) || rep(ImGuiKey_KeypadAdd))) ZoomAt(doc, 1.25f, mid);
   if (cmd && (rep(ImGuiKey_Minus) || rep(ImGuiKey_KeypadSubtract))) ZoomAt(doc, 0.8f, mid);
   if (sTool == kCrop && sCropOn)
   {
      if ((key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter)) && CropBoxOk())
      {
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint("Crop document");
         if (!ApplyCrop(doc))
         {
            RollbackUndoTo(undo0);
            return;
         }
         sCropOn = false;
         sTool = kMove;
         sNeedFit = true;
      }
      if (key(ImGuiKey_Escape))
      {
         sCropOn = false;
         sTool = kMove;
      }
      return;
   }
   if (key(ImGuiKey_Escape) && sOp.kind == 0 && sPoly.empty() && !PixelTool(sTool))
   {
      if (sSel.empty() && gView2DDock == 4)
         ViewDockToggleFill(2);   // Esc with nothing to drop leaves Fill
      sSel.clear();
   }
   HandleLayerKeys(doc, cmd, shift, alt, true);
   const float step = shift ? 10.0f : 1.0f;
   if (!cmd && !alt && sTool == kMove)
      if (Layer* a = Active(doc))
      {
         // Digits set the layer's opacity (1 = 10% ... 0 = 100%), as in Photoshop's Move tool.
         static const ImGuiKey kDigits[10] = { ImGuiKey_1, ImGuiKey_2, ImGuiKey_3, ImGuiKey_4, ImGuiKey_5,
                                               ImGuiKey_6, ImGuiKey_7, ImGuiKey_8, ImGuiKey_9, ImGuiKey_0 };
         for (int i = 0; i < 10; i++)
            if (key(kDigits[i]) && (LockOf(doc, *a) & Scene2DNode::kLockAll) == 0)
            {
               PushUndoCheckpoint("Layer opacity");
               a->opacity = (i + 1) / tok::view2d_opacity_ratio;
               Touch();
            }
      }
   if (!cmd && sTool == kMove)
   {
      if (rep(ImGuiKey_LeftArrow)) Nudge(doc, -step, 0);
      if (rep(ImGuiKey_RightArrow)) Nudge(doc, step, 0);
      if (rep(ImGuiKey_UpArrow)) Nudge(doc, 0, -step);
      if (rep(ImGuiKey_DownArrow)) Nudge(doc, 0, step);
   }
   // A selection tool's arrows move the outline only (Photoshop), past the canvas edge too.
   int ex0 = 0, ey0 = 0, ex1 = 0, ey1 = 0;
   if (!cmd && (sTool == kMarquee || sTool == kLasso) && doc->SelectionExtent(ex0, ey0, ex1, ey1))
   {
      const float nx = rep(ImGuiKey_LeftArrow) ? -step : rep(ImGuiKey_RightArrow) ? step : 0.0f;
      const float ny = rep(ImGuiKey_UpArrow) ? -step : rep(ImGuiKey_DownArrow) ? step : 0.0f;
      if (nx != 0.0f || ny != 0.0f)
      {
         SelStep("Nudge selection outline");
         doc->ShiftSelection(nx, ny);
      }
   }
}

// ---- snapping --------------------------------------------------------

// Offsets that bring one of `edges` onto a target (document edges and centre,

// guides, other layers' edges and centres), or 0. Lines found go to sSnapX/Y.

float SnapAxis(Scene2DNode* doc, int axis, const float edges[3], const std::vector<int>& moving)
{
   const Scene2DNode::Document& d = doc->Doc();
   std::vector<float> targets = { 0.0f, (axis == 0 ? d.w : d.h) * 0.5f, (float)(axis == 0 ? d.w : d.h) };
   if (d.guidesOn)
      for (float g : axis == 0 ? d.guidesX : d.guidesY)
         targets.push_back(g);
   for (const Layer& l : doc->Layers())
   {
      // Every layer with a box of its own: photos, paint, text, shapes and nodes alike (fills and adjustments
      // cover the page, whose edges are already targets; a group's children are listed themselves).
      if (l.kind == Kind::Group || l.kind == Kind::Fill || l.kind == Kind::Adjust || !doc->Shown(l) ||
          std::find(moving.begin(), moving.end(), l.id) != moving.end())
         continue;
      float lo[2], hi[2];
      if (!doc->Bounds(l.id, lo, hi))
         continue;
      targets.push_back(lo[axis]);
      targets.push_back((lo[axis] + hi[axis]) * 0.5f);
      targets.push_back(hi[axis]);
   }
   const float reach = kSnapPx / sZoom;
   float best = reach + 1.0f, offset = 0.0f;
   for (float t : targets)
      for (int e = 0; e < 3; e++)
         if (std::fabs(t - edges[e]) < std::fabs(best))
         {
            best = t - edges[e];
            offset = best;
         }
   if (std::fabs(best) > reach)
      return 0.0f;
   std::vector<float>& lines = axis == 0 ? sSnapX : sSnapY;
   for (float t : targets)
      for (int e = 0; e < 3; e++)
         if (std::fabs(t - (edges[e] + offset)) < 0.01f)
            lines.push_back(t);
   return offset;
}
} // namespace app::v2d
