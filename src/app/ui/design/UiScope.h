// UiScope: layout as named parts, not cursor arithmetic (ui-formalisation Block B, owner sign-off 2026-11-24).
// A panel says what it wants - a gap from the space ladder, the next control on the same row, a form row, a part
// that claims its own drawn size - and never places the cursor or picks a gap number itself. Every gap is a
// `Ui::Space` step (tokens.json base.space), so no call site can pass a float. IDs are untouched: these parts only
// move the cursor, they push no ID.
//
// Pixel rule: each part does exactly what the raw ImGui call it replaces did (same call, same value), so a
// migration is visually a no-op; tools/design/layout_migrate.py only rewrites a call when the value matches a step.
//
//   Ui::Spacer(Ui::Space::S2);              // vertical gap            (was Dummy(ImVec2(0, tok::space_2)))
//   Ui::SameRow();                          // next item on this row, the style's gap   (was SameLine())
//   Ui::SameRow(Ui::Space::S1);             // ... with a ladder gap    (was SameLine(0, tok::space_1))
//   { Ui::Row row(Ui::Space::S1); A(); row.Next(); B(); }   // a row of items
//   { Ui::Stack stack(Ui::Space::S1); ... } // rows below each other with a ladder gap (ItemSpacing.y)
//   Ui::FillNext();                         // next control fills the row  (was SetNextItemWidth(avail.x))
//   Ui::Claim(size);                        // a custom-drawn part claims its rect (was Dummy(size))
//   Ui::AlignRight(w); { Ui::Aside a(top, w); ... }   // pinned right column / right block beside a left block
//   { Ui::FormGrid grid; Ui::FormRow(L("Gain")); control(); }   // label column + control (in FormParts.h)
#pragma once
#include "imgui.h"
#include "imgui_internal.h"
#include "app/ui/design/Tokens.gen.h"
#include <cstdint>

namespace Ui
{
   // Style pushes by job (one-kit B2). Each is exactly the ImGui push it replaces, so a migration is a visual no-op;
   // the caller pops with ImGui::PopStyleColor / PopStyleVar as before. One place per job means a later look change
   // (one text-tone ladder, one padding ladder) lands here, not in 70 surfaces.
   inline void PushTextTone(const ImVec4& c) { ImGui::PushStyleColor(ImGuiCol_Text, c); }       // tinted text
   inline void PushTextTone(ImU32 c) { ImGui::PushStyleColor(ImGuiCol_Text, c); }
   inline void PushDisabledTone(const ImVec4& c) { ImGui::PushStyleColor(ImGuiCol_TextDisabled, c); }
   inline void PushDisabledTone(ImU32 c) { ImGui::PushStyleColor(ImGuiCol_TextDisabled, c); }
   inline void PushChildBg(const ImVec4& c) { ImGui::PushStyleColor(ImGuiCol_ChildBg, c); }
   inline void PushWindowBg(const ImVec4& c) { ImGui::PushStyleColor(ImGuiCol_WindowBg, c); }
   inline void PushPopupBg(const ImVec4& c) { ImGui::PushStyleColor(ImGuiCol_PopupBg, c); }
   inline void PushFrameFill(const ImVec4& c) { ImGui::PushStyleColor(ImGuiCol_FrameBg, c); }
   inline void PushFrameFill(ImU32 c) { ImGui::PushStyleColor(ImGuiCol_FrameBg, c); }
   inline void PushBorderTone(const ImVec4& c) { ImGui::PushStyleColor(ImGuiCol_Border, c); }
   inline void PushBorderTone(ImU32 c) { ImGui::PushStyleColor(ImGuiCol_Border, c); }
   inline void PushBorderShadowTone(const ImVec4& c) { ImGui::PushStyleColor(ImGuiCol_BorderShadow, c); }
   inline void PushNavCursorTone(const ImVec4& c) { ImGui::PushStyleColor(ImGuiCol_NavCursor, c); }
   inline void PushCheckMarkTone(const ImVec4& c) { ImGui::PushStyleColor(ImGuiCol_CheckMark, c); }
   inline void PushTextInputTones(ImU32 selBg, ImU32 cursor)
   {
      ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, selBg);
      ImGui::PushStyleColor(ImGuiCol_InputTextCursor, cursor);
   }
   inline void PushHeaderTones(ImU32 base, ImU32 hov, ImU32 act)
   {
      ImGui::PushStyleColor(ImGuiCol_HeaderHovered, hov);
      ImGui::PushStyleColor(ImGuiCol_HeaderActive, act);
      ImGui::PushStyleColor(ImGuiCol_Header, base);
   }
   inline void PushButtonFill(ImU32 c) { ImGui::PushStyleColor(ImGuiCol_Button, c); }
   inline void PushFrameTones(const ImVec4& bg, const ImVec4& hov, const ImVec4& act)
   {
      ImGui::PushStyleColor(ImGuiCol_FrameBg, bg);
      ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, hov);
      ImGui::PushStyleColor(ImGuiCol_FrameBgActive, act);
   }
   inline void PushButtonTones(const ImVec4& bg, const ImVec4& hov, const ImVec4& act)
   {
      ImGui::PushStyleColor(ImGuiCol_Button, bg);
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hov);
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, act);
   }
   inline void PushTableTones(const ImVec4& borderLight, const ImVec4& borderStrong, const ImVec4& headerBg)
   {
      ImGui::PushStyleColor(ImGuiCol_TableBorderLight, borderLight);
      ImGui::PushStyleColor(ImGuiCol_TableBorderStrong, borderStrong);
      ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, headerBg);
   }
   inline void PushWindowPad(const ImVec2& p) { ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, p); }   // window / child / popup inset
   inline void PushWindowBorder(float w) { ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, w); }      // window / popup edge
   inline void PushWindowRounding(float r) { ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, r); }      // window / popup corners
   inline void PushPopupBorder(float w) { ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, w); }        // popup border edge
   inline void PushFramePad(const ImVec2& p) { ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, p); }     // control face inset
   inline void PushCellPad(const ImVec2& p) { ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, p); }       // table cell inset
   inline void PushItemGap(const ImVec2& g) { ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, g); }       // gap between items
   inline void PushFrameBorder(float w) { ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, w); }       // control face edge
   inline void PushFrameRounding(float r) { ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, r); }       // control face corners
   inline void PushAlpha(float a) { ImGui::PushStyleVar(ImGuiStyleVar_Alpha, a); }                        // dimmed / faded subtree

   // The one disabled state (one-kit B4): every greyed-out control goes through here, so the disabled look is set
   // in one place. Same nesting rules as ImGui's pair; Disabled is the scoped form.
   inline void BeginDisabled(bool disabled = true) { ImGui::BeginDisabled(disabled); }
   inline void EndDisabled() { ImGui::EndDisabled(); }
   struct Disabled
   {
      explicit Disabled(bool disabled = true) { ImGui::BeginDisabled(disabled); }
      ~Disabled() { ImGui::EndDisabled(); }
      Disabled(const Disabled&) = delete;
      Disabled& operator=(const Disabled&) = delete;
   };

   // The space ladder, by name: S2 is tok::space_2 (8 px), S0_5 is tok::space_0_5. One step per tokens.json entry;
   // the static_asserts below keep the two in lockstep.
   enum class Space : uint8_t { None, S0_25, S0_5, S0_75, S1, S1_25, S1_5, S2, S2_5, S3, S3_5, S4, S5 };

   constexpr float Px(Space s)
   {
      switch (s)
      {
      case Space::None: return 0.0f;
      case Space::S0_25: return tok::space_0_25;
      case Space::S0_5: return tok::space_0_5;
      case Space::S0_75: return tok::space_0_75;
      case Space::S1: return tok::space_1;
      case Space::S1_25: return tok::space_1_25;
      case Space::S1_5: return tok::space_1_5;
      case Space::S2: return tok::space_2;
      case Space::S2_5: return tok::space_2_5;
      case Space::S3: return tok::space_3;
      case Space::S3_5: return tok::space_3_5;
      case Space::S4: return tok::space_4;
      case Space::S5: return tok::space_5;
      }
      return 0.0f;
   }
   static_assert(Px(Space::S0_25) < Px(Space::S0_5) && Px(Space::S0_5) < Px(Space::S0_75) && Px(Space::S0_75) < Px(Space::S1) &&
                 Px(Space::S1) < Px(Space::S1_25) && Px(Space::S1_25) < Px(Space::S1_5) && Px(Space::S1_5) < Px(Space::S2) &&
                 Px(Space::S2) < Px(Space::S2_5) && Px(Space::S2_5) < Px(Space::S3) && Px(Space::S3) < Px(Space::S3_5) &&
                 Px(Space::S3_5) < Px(Space::S4) && Px(Space::S4) < Px(Space::S5),
                 "the space ladder is ordered; a new step goes into Space in order");

   // A vertical gap of one ladder step below the last item.
   inline void Spacer(Space s) { ImGui::Dummy(ImVec2(0.0f, Px(s))); }

   // The next item goes on the same row: after the style's item gap, or after a ladder step.
   inline void SameRow() { ImGui::SameLine(); }
   inline void SameRow(Space gap) { ImGui::SameLine(0.0f, Px(gap)); }

   // A row of items: Next() before every item after the first. RowAlign::Top starts every item on the row's top
   // (the cursor's Y when the row was made): a mixed row of chips, pickers and text buttons otherwise drifts by the
   // text-baseline offset ImGui carries between SameLine items. Next(gap) takes this one gap instead of the row's.
   enum class RowAlign : uint8_t { Flow, Top };
   struct Row
   {
      explicit Row(Space gap, RowAlign align = RowAlign::Flow)
         : gap(gap), styled(false), pinTop(align == RowAlign::Top), top(pinTop ? ImGui::GetCursorPosY() : 0.0f) {}
      Row() : gap(Space::None), styled(true), pinTop(false), top(0.0f) {}
      void Next() const
      {
         styled ? SameRow() : SameRow(gap);
         Pin();
      }
      void Next(Space g) const
      {
         SameRow(g);
         Pin();
      }
      void Pin() const
      {
         if (pinTop)
            ImGui::SetCursorPosY(top);
      }
      Space gap;
      bool styled;
      bool pinTop;
      float top;
   };

   // Items below each other with a ladder gap between rows (the style's ItemSpacing.y while the scope lives).
   struct Stack
   {
      explicit Stack(Space gap)
      {
         ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, Px(gap)));
      }
      ~Stack() { ImGui::PopStyleVar(); }
      Stack(const Stack&) = delete;
      Stack& operator=(const Stack&) = delete;
   };

   // Width queries for parts that size themselves to the row (no placement).
   inline float AvailW() { return ImGui::GetContentRegionAvail().x; }
   inline float AvailH() { return ImGui::GetContentRegionAvail().y; }
   inline ImVec2 Avail() { return ImGui::GetContentRegionAvail(); }

   // The next control fills what is left of the row.
   inline void FillNext() { ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x); }

   // The next control fills the row but leaves `trailingW` for the parts drawn after it (their own sizes).
   inline void FillNextLeaving(float trailingW) { ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - trailingW); }

   // The next item on this line sits so that an item `itemW` wide ends at the content edge (a right-aligned number,
   // a trailing button). A pinned column does not move when the text before it changes width.
   inline void AlignRight(float itemW) { ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - itemW); }

   // A block `w` wide at the content's right edge, top-aligned with `top` (a GetCursorPosY() taken before the left
   // block was drawn). When the scope ends the cursor continues below whichever block is taller.
   struct Aside
   {
      Aside(float top, float w) : leftEnd(ImGui::GetCursorPosY())
      {
         ImGui::SetCursorPos(ImVec2(ImGui::GetWindowContentRegionMax().x - w, top));
      }
      ~Aside() { ImGui::SetCursorPosY(leftEnd > ImGui::GetCursorPosY() ? leftEnd : ImGui::GetCursorPosY()); }
      Aside(const Aside&) = delete;
      Aside& operator=(const Aside&) = delete;
      float leftEnd;
   };

   // A part drawn by hand (draw list) claims its rect so layout flows past it. Its size is the part's own, not a gap.
   inline void Claim(const ImVec2& size) { ImGui::Dummy(size); }

   // Ends a row whose cursor was moved by hand (a zero-size item), so the next item starts on a fresh line.
   inline void Settle() { ImGui::Dummy(ImVec2(0.0f, 0.0f)); }

   // The next item, `itemW` wide, sits centred in the `inW` that starts at the cursor (never left of the cursor).
   inline void CentreNext(float itemW, float inW)
   {
      const float d = (inW - itemW) * 0.5f;
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (d > 0.0f ? d : 0.0f));
   }

   // The next item sits `offset` right of the cursor: a centring offset the caller already worked out (a node's
   // WideNodeCentreOffset); never left of the cursor.
   inline void CentreNext(float offset)
   {
      if (offset > 0.0f)
         ImGui::SetCursorPosX(ImGui::GetCursorPosX() + offset);
   }

   // The next item sits right under the last one, without the style's item gap / with one more item gap.
   inline void JoinBelow() { ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y); }
   inline void ExtraItemGap() { ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ImGui::GetStyle().ItemSpacing.y); }
   // Half an item gap down (whole px): a list's first row then starts where its box, which reaches half the gap
   // above it, stays inside the list.
   inline void HalfItemGap() { ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (float)(int)(ImGui::GetStyle().ItemSpacing.y * 0.5f)); }

   // The next item starts at window-local `x` (a right column), or right after what is before it if that reaches
   // further, so a long name pushes the column instead of running under it.
   inline void ColumnAt(float x)
   {
      const float cx = ImGui::GetCursorPosX();
      ImGui::SetCursorPosX(cx > x ? cx : x);
   }

   // A part placed by hand over the one before it (a card floating at the foot of a viewport). When the scope ends the
   // cursor and the row state are as they were before it, so a SameRow after it lines up with the part it floats over,
   // not with the float (the 3D View's Properties panel sat beside the Adjust Last card, 2026-12-12).
   struct Floating
   {
      explicit Floating(const ImVec2& at)
      {
         const ImGuiWindowTempData& dc = ImGui::GetCurrentWindow()->DC;
         cursor = dc.CursorPos;
         prevLine = dc.CursorPosPrevLine;
         currSize = dc.CurrLineSize;
         prevSize = dc.PrevLineSize;
         currBase = dc.CurrLineTextBaseOffset;
         prevBase = dc.PrevLineTextBaseOffset;
         sameLine = dc.IsSameLine;
         setPos = dc.IsSetPos;
         ImGui::SetCursorScreenPos(at);
      }
      ~Floating()
      {
         ImGuiWindowTempData& dc = ImGui::GetCurrentWindow()->DC;
         dc.CursorPos = cursor;
         dc.CursorPosPrevLine = prevLine;
         dc.CurrLineSize = currSize;
         dc.PrevLineSize = prevSize;
         dc.CurrLineTextBaseOffset = currBase;
         dc.PrevLineTextBaseOffset = prevBase;
         dc.IsSameLine = sameLine;
         dc.IsSetPos = setPos;
      }
      Floating(const Floating&) = delete;
      Floating& operator=(const Floating&) = delete;
      ImVec2 cursor, prevLine, currSize, prevSize;
      float currBase = 0.0f, prevBase = 0.0f;
      bool sameLine = false, setPos = false;
   };

   // Lines under a row's label column: everything in the scope starts `by` further right (a list row's purpose and
   // status lines under its name, past the check box).
   struct Indented
   {
      float by;
      explicit Indented(float w) : by(w) { ImGui::Indent(by); }
      ~Indented() { ImGui::Unindent(by); }
      Indented(const Indented&) = delete;
      Indented& operator=(const Indented&) = delete;
   };

   // A control `itemH` tall, centred in a row `rowH` tall (a check box beside frame-height parts). When the scope
   // ends the cursor's Y goes back to the row's top, so the next part on the row lines up with the row.
   struct CentreInRow
   {
      CentreInRow(float rowH, float itemH) : rowY(ImGui::GetCursorPosY())
      {
         ImGui::SetCursorPosY(rowY + (rowH - itemH) * 0.5f);
      }
      ~CentreInRow() { ImGui::SetCursorPosY(rowY); }
      CentreInRow(const CentreInRow&) = delete;
      CentreInRow& operator=(const CentreInRow&) = delete;
      float rowY;
   };

}
