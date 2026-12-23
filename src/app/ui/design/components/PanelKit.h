// PanelKit: the parts every rail panel shares (internal/plans/ui-system/density.md). One anatomy (pages, toolbar,
// tool settings, content, inspector) and the UI system sheet's sizes (control_h rows, row_gap between), pairs of short
// settings on one row. Panels call these instead of keeping private copies, so a size changes in one place.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include "app/AppCommon.h"
#include "app/AppShared.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiDensity.h"
#include "app/ui/design/components/ActionButton.h"
#include "app/ui/design/components/CheckBox.h"
#include "app/ui/design/components/MenuParts.h"
#include <vector>
#include "app/selftest/UiAudit.h"

namespace PanelKit
{
   using app::HelpTip;

   // ---- tokens (panels only; nodes keep their own sizes)
   // Sizes at the current density (UiDensity): one control tall, the row gap between.
   inline float Chip() { return UiDensity::M().row; }     // every chip and button
   inline float Row() { return UiDensity::M().row; }      // a settings row: wells, sliders, checks
   inline float RowGap() { return UiDensity::M().gap; }   // between rows
   constexpr float kSection = tok::section_gap;  // before a section header

   // The frame padding that makes an ImGui frame Row() tall at the current font.
   inline float FramePadY() { return std::max(1.0f, (Row() - ImGui::GetFontSize()) * 0.5f); }

   // ---- chips

   // An icon chip, w x h (0 = square Chip()). The glyph is scaled to the icon set's ink (0.9 of the em, what most glyphs draw at), so a bar
   // of icons reads as one size. `tip` is also the audit's name for it.
   inline bool IconChip(const char* id, const char* glyphStr, bool on, const char* tip, float w = 0.0f, float h = 0.0f,
                        ActionButton::Kind kind = ActionButton::Kind::Plain)
   {
      if (h <= 0.0f)
         h = Chip();
      if (w <= 0.0f)
         w = h;
      ActionButton::Scoped() = on ? ActionButton::Kind::Selected : ActionButton::Kind::Plain;
      const bool clicked = ActionButton::Draw(id, ImVec2(w, h), kind);
      ActionButton::Scoped() = ActionButton::Kind::Plain;
      if (tip != nullptr && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
         HelpTip("%s", tip);
      if (glyphStr == nullptr)
         return clicked;
      const ImVec2 bmin = ImGui::GetItemRectMin(), bmax = ImGui::GetItemRectMax();
      const ImVec2 gc((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f);
      // One icon size per chip size: 0.72 of the chip, capped at the control icon, so a compact strip's glyphs do
      // not fill their chips edge to edge (16 in an 18 chip read as oversized).
      const float roleGs = std::min(tok::icon_control, std::round(h * tok::icon_chip_ratio));
      const float gs = glyph::FitSize(gc, roleGs, glyphStr);
      glyph::Draw(ImGui::GetWindowDrawList(), gc, gs, on ? tok::Role(tok::col::ink_white) : ImGui::GetColorU32(ImGuiCol_Text), glyphStr);
#ifdef IMGUI_ENABLE_TEST_ENGINE
      ImVec2 imn, imx;
      glyph::InkBox(gc, gs, glyphStr, imn, imx);
      UiAudit::NoteInk(1, imn, imx, roleGs, tip, glyphStr);
#endif
      return clicked;
   }

   // A text chip, sized to its label (w = 0) or to a cell.
   inline bool TextChip(const char* label, bool on, const char* tip, float w = 0.0f, float h = 0.0f,
                        ActionButton::Kind kind = ActionButton::Kind::Plain)
   {
      if (h <= 0.0f)
         h = Chip();
      if (w <= 0.0f)
         w = ImGui::CalcTextSize(label, ImGui::FindRenderedTextEnd(label)).x + tok::panel_w_ratio * tok::space_2;
      ActionButton::Scoped() = on ? ActionButton::Kind::Selected : ActionButton::Kind::Plain;
      const bool clicked = ActionButton::Draw(label, ImVec2(w, h), kind);
      ActionButton::Scoped() = ActionButton::Kind::Plain;
      if (tip != nullptr && ImGui::IsItemHovered())
         HelpTip("%s", tip);
      return clicked;
   }

   // The toolbar chips every editor panel shares (Timeline grammar: 3D View, Sample Studio, Piano Roll, Curve
   // Editor). Icon chip one control tall and wide; `green` is the Go kind. Text chip sized to its label plus a
   // space_3 inset each side.
   inline bool ToolChip(const char* id, const char* glyphStr, bool on, const char* tip, bool green = false)
   {
      return IconChip(id, glyphStr, on, tip, tok::control_h, Chip(), green ? ActionButton::Kind::Go : ActionButton::Kind::Plain);
   }
   inline float ToolTextW(const char* label) { return ImGui::CalcTextSize(label, ImGui::FindRenderedTextEnd(label)).x + 2.0f * tok::space_3; }
   inline bool ToolTextChip(const char* label, bool on = false, ActionButton::Kind kind = ActionButton::Kind::Plain)
   {
      ActionButton::Scoped() = on ? ActionButton::Kind::Selected : ActionButton::Kind::Plain;
      const bool clicked = ActionButton::Draw(label, ImVec2(ToolTextW(label), Chip()), kind);
      ActionButton::Scoped() = ActionButton::Kind::Plain;
      return clicked;
   }

   // Width of each of n chips that together fill `total`, `gap` apart.
   inline float CellW(float total, int n, float gap = tok::space_1) { return std::floor((total - (n - 1) * gap) / (float)n); }

   // Width of chip i of n that together fill `total` exactly: the rounding spreads one pixel at a time, so no chip
   // is more than 1 px off its neighbours and the strip still ends flush.
   inline float StripW(float total, int n, int i, float gap = tok::space_1)
   {
      const float span = total - (n - 1) * gap;
      return std::round(span * (i + 1) / (float)n) - std::round(span * i / (float)n);
   }

   // ---- sections

   // Set by the UI audit's crawl: every folding section draws open (nothing is stored), so the audit sees the rows
   // a closed section hides. Every fold header in a panel reads it.
   inline bool& AuditOpenAll()
   {
      static bool b = false;
      return b;
   }
   // The audit's user-view shots: every fold draws at its default, whatever earlier pokes left stored.
   inline bool& AuditAsUser()
   {
      static bool b = false;
      return b;
   }

   // A folding section header, remembered per text. Returns whether the section is open. The only fold in the app
   // (ratchet ctl_tree_folds): no TreePop after it. `first` skips the gap above (the first row of a card or body);
   // `tint` colours the title (a warning section), 0 keeps the text colour.
   // Every fold's open state, by its text (the audit reads it: a fold click is a change even while it opens all).
   inline std::map<std::string, bool>& FoldStates()
   {
      static std::map<std::string, bool> m;
      return m;
   }

   inline bool FoldHeader(const char* text, bool first = false, bool startOpen = true, ImU32 tint = 0)
   {
      std::map<std::string, bool>& sOpen = FoldStates();
      if (!first)
         ImGui::Dummy(ImVec2(0.0f, kSection - RowGap() * tok::panel_fold_header_ratio));
      auto it = sOpen.find(text);
      bool open = it != sOpen.end() && !AuditAsUser() ? it->second : startOpen;
      ImGui::PushID(text);
      const float h = ImGui::GetTextLineHeight() + tok::space_0_5;
      const ImVec2 p = ImGui::GetCursorScreenPos();
      if (ImGui::InvisibleButton("##sec", ImVec2(std::max(1.0f, ImGui::GetContentRegionAvail().x), h)))
         open = !open;
      const bool hov = ImGui::IsItemHovered();
      ImGui::PopID();
      if (!AuditAsUser())
         sOpen[text] = open;
      open = open || AuditOpenAll();
      const ImU32 col = tint != 0 ? (hov ? tint : tok::ScaleAlpha(tint, tok::alpha_text_quiet))
                                  : ImGui::GetColorU32(hov ? ImGuiCol_Text : ImGuiCol_TextDisabled);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 c(p.x + tok::fold_arrow_x, p.y + h * 0.5f);
      if (open)
         dl->AddTriangleFilled(ImVec2(c.x - tok::space_1, c.y - tok::space_0_5), ImVec2(c.x + tok::space_1, c.y - tok::space_0_5), ImVec2(c.x, c.y + tok::space_0_75), col);
      else
         dl->AddTriangleFilled(ImVec2(c.x - tok::space_0_5, c.y - tok::space_1), ImVec2(c.x + tok::space_0_75, c.y), ImVec2(c.x - tok::space_0_5, c.y + tok::space_1), col);
      dl->AddText(ImVec2(p.x + tok::space_4, p.y + 1.0f), col, text, ImGui::FindRenderedTextEnd(text));
      return open;
   }

   // ---- form grid: short settings side by side, label inside the well

   // While a Grid is alive, rows that support it (a panel's slider / drag / check rows) skip their label column,
   // take one cell of `total` width and carry their label inside the well ("Size  24 px"). Cells wrap every
   // `cols`. Rows that do not support it draw as usual.
   struct GridState
   {
      int cols = 0;
      int at = 0;
      float total = 0.0f;
      float rowY = 0.0f;   // where the current grid row starts, so every cell in it starts at the same height
      int count = 0;       // cells placed (EndRow skips columns, not cells): an adaptive grid's item count
   };
   inline GridState& Grid() { static GridState g; return g; }

   // ---- adaptive form: a floating window's layout (SettingsWindow turns it on for its body)
   //
   // No column count or width is written at a call site. Each cell says how wide it needs to be (its label and
   // value at their longest); a grid's columns come from the window's width and how many cells it holds; the window
   // fits that content until the user resizes it, then the columns follow the new width. Measured one frame late
   // (ImGui draws before it knows), which the window's first, hidden frame absorbs.
   struct FitState
   {
      bool on = false;
      ImGuiID window = 0;
      float cell = 0.0f;      // last frame's widest cell in this window: every grid in it shares one column width
      float cellNow = 0.0f;   // this frame's, gathered as cells draw
      float wantW = 0.0f;     // this frame's content width wanted: grids at their ideal columns, full rows
      int scope = 0;          // grids opened so far this frame (each grid's memory key)
   };
   inline FitState& Fit() { static FitState f; return f; }
   inline std::map<ImGuiID, int>& FitCounts() { static std::map<ImGuiID, int> m; return m; }

   // One cell's own width, so the form can fit it.
   inline void NoteCell(float w)
   {
      if (Fit().on)
         Fit().cellNow = std::max(Fit().cellNow, w);
   }
   // A row that spans the form (a label column and its field, a list, a button): the form is at least this wide.
   inline void NoteRow(float w)
   {
      if (Fit().on)
         Fit().wantW = std::max(Fit().wantW, w);
   }
   inline float FitCell() { return std::max(Fit().cell, tok::floating_cell_min_w); }
   // Columns for n cells of `cell` width in `avail`: as many as fit, never more than there are cells.
   inline int FitCols(int n, float cell, float avail)
   {
      const int fit = (int)std::floor((avail + tok::space_1) / (cell + tok::space_1));
      return std::clamp(fit, 1, std::max(1, n));
   }
   // The columns a fitted window opens with: about rows_target rows each, at most max_cols, never more than n.
   inline int IdealCols(int n)
   {
      const int byRows = (int)std::ceil((float)n / tok::floating_rows_target);
      return std::clamp(byRows, 1, std::max(1, std::min(n, (int)tok::floating_max_cols)));
   }

   struct GridScope
   {
      GridState keep;
      ImGuiID fitId = 0;   // set: an adaptive grid inside a fitted form
      float x0 = 0.0f;
      GridScope(int cols, float total)
      {
         keep = Grid();
         Grid() = { cols, 0, total, 0.0f, 0 };
      }
      // An adaptive grid: columns from the form's cell width, the room left on the row and last frame's cell count.
      struct Adaptive {};
      explicit GridScope(Adaptive)
      {
         keep = Grid();
         FitState& f = Fit();
         fitId = ImHashData(&f.scope, sizeof f.scope, f.window);
         f.scope++;
         x0 = ImGui::GetCursorPosX();
         const float avail = std::max(1.0f, ImGui::GetContentRegionAvail().x);
         const auto it = FitCounts().find(fitId);
         const int n = it != FitCounts().end() ? it->second : 1;
         Grid() = { FitCols(n, FitCell(), avail), 0, avail, 0.0f, 0 };
      }
      // The outer grid resumes on a fresh row: the next cell after this block never lands beside its last row.
      ~GridScope()
      {
         if (fitId != 0)
         {
            const int n = Grid().count;
            if (n > 0)   // a folded section keeps the count it had open, so it unfolds at its width
            {
               FitCounts()[fitId] = n;
               const int c = IdealCols(n);
               NoteRow(x0 + c * FitCell() + (c - 1) * tok::space_1);
            }
         }
         if (keep.cols > 0 && keep.at % keep.cols != 0)
            keep.at += keep.cols - keep.at % keep.cols;
         Grid() = keep;
      }
      // Ends the current row early, so the next cell starts at the left (a full-width row comes next).
      static void EndRow()
      {
         GridState& g = Grid();
         if (g.cols > 0 && g.at % g.cols != 0)
            g.at += g.cols - g.at % g.cols;
      }
   };

   // Places the next cell (SameLine after the first in a row) and returns its width; 0 when no grid is active.
   inline float NextCell()
   {
      GridState& g = Grid();
      if (g.cols <= 0)
         return 0.0f;
      const int col = g.at % g.cols;
      if (col != 0)
      {
         // SameLine returns to the last item's line, which a centred check box has nudged down; go back to the row's top.
         ImGui::SameLine(0.0f, tok::space_1);
         ImGui::SetCursorPosY(g.rowY);
      }
      else
         g.rowY = ImGui::GetCursorPosY();
      g.at++;
      g.count++;
      const float w = CellW(g.total, g.cols);
      // The last column takes what rounding left, so a grid row ends exactly where a plain row does.
      return col == g.cols - 1 ? g.total - (g.cols - 1) * (w + tok::space_1) : w;
   }

   // "Label " + fmt, with any % in the label doubled so the format still reads. With a cell width, a label that would
   // push the value past the well ends in an ellipsis (room measured with the format at 0 and a sign).
   inline std::string InWellFormat(const char* label, const char* fmt, float cellW = 0.0f)
   {
      std::string s;
      std::string fitted;
      const char* end = ImGui::FindRenderedTextEnd(label);
      if (cellW > 0.0f)
      {
         // An int format takes an int, a float format a double: find the conversion first.
         bool isInt = false;
         for (const char* c = std::strchr(fmt, '%'); c != nullptr && *c; c++)
            if (std::strchr("diuxX", *c) != nullptr) { isInt = true; break; }
            else if (std::strchr("fFeEgG", *c) != nullptr) break;
         char sample[64];
         if (isInt)
            snprintf(sample, sizeof sample, fmt, 0);
         else
            snprintf(sample, sizeof sample, fmt, -0.0);
         std::string probe = std::string("-") + sample;
         for (char& c : probe)
            if (c >= '1' && c <= '9')
               c = '0';
         const float room = cellW - tok::panel_room_ratio * tok::space_2 - ImGui::CalcTextSize(probe.c_str()).x - ImGui::CalcTextSize(" ").x;
         fitted = app::TruncateWithEllipsis(std::string(label, end), std::max(0.0f, room));
         label = fitted.c_str();
         end = label + fitted.size();
      }
      for (const char* c = label; c < end; c++)
      {
         s += *c;
         if (*c == '%')
            s += '%';
      }
      // A cell is narrow: one space, and no " px" unit (the label already says what it is).
      s += ' ';
      std::string f = fmt;
      const size_t px = f.rfind(" px");
      if (px != std::string::npos && px + tok::panel_in_well_format_gap == f.size())
         f.erase(px);
      s += f;
      return s;
   }

   // The width a cell needs to show "Label value" whole: the label, a space, the format at its widest digits, the
   // well's padding. An adaptive form sizes its cells from it.
   inline float InWellNaturalW(const char* label, const char* fmt)
   {
      const std::string s = InWellFormat(label, fmt != nullptr ? fmt : "");
      char sample[96];
      bool isInt = false;
      for (const char* c = std::strchr(s.c_str(), '%'); c != nullptr && *c; c++)
         if (std::strchr("diuxX", *c) != nullptr) { isInt = true; break; }
         else if (std::strchr("fFeEgG", *c) != nullptr) break;
      if (isInt)
         snprintf(sample, sizeof sample, s.c_str(), 888);
      else
         snprintf(sample, sizeof sample, s.c_str(), -88.88);
      return ImGui::CalcTextSize(sample).x + tok::panel_room_ratio * tok::space_2 + tok::space_2;
   }

   // ---- check grid

   // Several on/off settings as one block: columns sized to the widest label (1..maxCols, as many as fit the width),
   // each cell a box and its label, the whole cell one hit. Returns the index clicked, -1 for none; the caller flips
   // it after its own undo step. Use it for any run of checks (overlays, stamp fields, X/Y/Z) instead of one check
   // per row or hand-placed boxes on one line.
   inline int CheckGrid(const char* id, const char* const* labels, const bool* values, int n, int maxCols = 3)
   {
      if (n <= 0)
         return -1;
      const float box = CheckBox::Size(), gapIn = tok::space_2, gapCol = tok::space_3, rowH = Row(), gapRow = RowGap();
      float widest = 0.0f;
      for (int i = 0; i < n; i++)
         widest = std::max(widest, ImGui::CalcTextSize(labels[i], ImGui::FindRenderedTextEnd(labels[i])).x);
      const float avail = std::max(1.0f, ImGui::GetContentRegionAvail().x);
      const float cellMin = box + gapIn + widest;
      const int cols = std::clamp((int)std::floor((avail + gapCol) / (cellMin + gapCol)), 1, std::min(maxCols, n));
      const float cellW = std::floor((avail - gapCol * (cols - 1)) / (float)cols);
      const int rows = (n + cols - 1) / cols;
      const ImVec2 o = ImGui::GetCursorScreenPos();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      int hit = -1;
      ImGui::PushID(id);
      for (int i = 0; i < n; i++)
      {
         // Column-major: a column reads top to bottom, as a list does.
         const int col = i / rows, row = i % rows;
         const ImVec2 p(o.x + col * (cellW + gapCol), o.y + row * (rowH + gapRow));
         ImGui::SetCursorScreenPos(p);
         ImGui::PushID(i);
         const bool clicked = ImGui::InvisibleButton((std::string(labels[i]) + "##cell").c_str(), ImVec2(cellW, rowH));
         const bool hovered = ImGui::IsItemHovered();
         const ImGuiID iid = ImGui::GetItemID();
         UiAudit::NoteKind("gridcheck", labels[i]);   // a checkbox already in a grid
         ImGui::PopID();
         if (clicked)
            hit = i;
         const bool on = values[i] != clicked;   // drawn as it will be, so the tick starts this frame
         const float hv = UiAnim::Hover(iid, hovered, tok::motion_hover_in, tok::motion_hover_out);
         const float onv = UiAnim::Hover(iid ^ 0x5bd1e995u, on, tok::motion_on, tok::motion_off);  // ui-audit-ok: hash salt for the hover anim id
         CheckBox::Draw(dl, ImVec2(p.x, std::round(p.y + (rowH - box) * 0.5f)), onv, hv);
         const char* end = ImGui::FindRenderedTextEnd(labels[i]);
         const ImVec2 tp(p.x + box + gapIn, std::round(p.y + (rowH - ImGui::GetFontSize()) * 0.5f));
         const ImVec2 tmax(p.x + cellW, p.y + rowH);
         dl->PushClipRect(tp, tmax, true);
         dl->AddText(tp, ImGui::GetColorU32(ImVec4(t.x, t.y, t.z, hovered ? tok::alpha_text_hover : tok::alpha_label)), labels[i], end);
         dl->PopClipRect();
         const float tw = ImGui::CalcTextSize(labels[i], end).x;
         UiAudit::NoteInk(4, tp, ImVec2(tp.x + tw, tp.y + ImGui::GetFontSize()), 0.0f, labels[i]);
         if (hovered && tp.x + tw > tmax.x)
            HelpTip("%s", std::string(labels[i], end).c_str());
      }
      ImGui::PopID();
      ImGui::SetCursorScreenPos(o);
      ImGui::Dummy(ImVec2(avail, rows * rowH + (rows - tok::panel_check_grid_inset) * gapRow));
      return hit;
   }

   // ---- toolbar chips, pickers, undo (one definition each; were copied per panel)

   // The scoped chip kind for a run of toolbar items: on is Selected, or Go (green) for a running state.
   inline void PushToolbarChip(bool on, bool green = false)
   {
      ActionButton::Scoped() = !on ? ActionButton::Kind::Plain : green ? ActionButton::Kind::Go : ActionButton::Kind::Selected;
   }
   inline void PopToolbarChip() { ActionButton::Scoped() = ActionButton::Kind::Plain; }

   // A dropdown face: the value clipped inside a Chip()-tall chip of width w. bmin/bmax give the chip's rect.
   inline bool PickerFace(const char* id, const char* value, float w, const char* tip, ImVec2& bmin, ImVec2& bmax)
   {
      const bool clicked = ActionButton::Draw(id, ImVec2(w, Chip()));
      if (tip != nullptr && ImGui::IsItemHovered())
         HelpTip("%s", tip);
      bmin = ImGui::GetItemRectMin();
      bmax = ImGui::GetItemRectMax();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const float cy = (bmin.y + bmax.y) * 0.5f;
      dl->PushClipRect(bmin, ImVec2(bmax.x - tok::space_2, bmax.y), true);
      dl->AddText(ImVec2(bmin.x + tok::space_3, cy - ImGui::GetFontSize() * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), value);
      dl->PopClipRect();
      return clicked;
   }

   // The list under a picker face, at least the face's width, list_min_w..list_max_w wide.
   inline bool BeginPickerMenu(const char* id, ImVec2 bmin, ImVec2 bmax, float w)
   {
      ImGui::SetNextWindowPos(ImVec2(bmin.x, bmax.y + tok::space_1));
      ImGui::SetNextWindowSizeConstraints(ImVec2(std::max(tok::list_min_w, w), 0.0f), ImVec2(tok::list_max_w, MenuParts::ListMaxH()));
      return MenuParts::BeginPopup(id);
   }

   // A dropdown of width w over `count` items (already in the UI language). Returns true when the pick changed.
   inline bool Picker(const char* id, const char* const* items, int count, int& cur, float w, const char* tip = nullptr)
   {
      ImVec2 bmin, bmax;
      if (PickerFace(id, count > 0 ? items[std::clamp(cur, 0, count - 1)] : "", w, tip, bmin, bmax))
         ImGui::OpenPopup(id);
      bool changed = false;
      if (BeginPickerMenu(id, bmin, bmax, w))
      {
         for (int i = 0; i < count; i++)
            if (MenuParts::Choice(items[i], i == cur) && i != cur)
            {
               cur = i;
               changed = true;
            }
         MenuParts::EndPopup();
      }
      return changed;
   }
   // The same over English item names, translated for display.
   inline bool Picker(const char* id, const std::vector<std::string>& items, int& cur, float w, const char* tip = nullptr)
   {
      std::vector<const char*> shown;
      shown.reserve(items.size());
      for (const std::string& s : items)
         shown.push_back(I18n::T(s.c_str()));
      return Picker(id, shown.data(), (int)shown.size(), cur, w, tip);
   }

   // Did a rename box change the name? `stored` is the saved name, `autoName` what the box was seeded with while
   // nothing is saved (cut to the box's `cap`). Closing the box untouched must not freeze that automatic name.
   inline bool Renamed(const std::string& stored, const std::string& autoName, const char* typed, size_t cap)
   {
      return stored != typed && !(stored.empty() && autoName.compare(0, cap - 1, typed) == 0);
   }

   // One undo step per drag, and none for a click that changes nothing. Call right after the control, with the value
   // it had before the control ran; the step is recorded on the first frame the value differs.
   template <typename V> inline void UndoOnChange(V* v, V before, const char* what = nullptr)
   {
      static ImGuiID sId = 0;
      static V sFrom{};
      const ImGuiID id = ImGui::GetItemID();
      if (ImGui::IsItemActivated())
      {
         sId = id;
         sFrom = before;
      }
      if (sId == 0 || sId != id)
         return;
      if (*v != sFrom)
      {
         const V now = *v;
         *v = sFrom;
         app::PushUndoCheckpoint(what);
         *v = now;
         sId = 0;
      }
      else if (!ImGui::IsItemActive())
         sId = 0;
   }

   // A toggle that has already flipped *v: records the undo step with the value it had before.
   inline void UndoOnToggle(bool* v, const char* what)
   {
      *v = !*v;
      app::PushUndoCheckpoint(what);
      *v = !*v;
   }
}
