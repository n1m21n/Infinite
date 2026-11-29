// FormParts: the settings-form row grammar. Label in a fixed left column (dimmed), the control in a fixed right
// column; every control is a recessed well with the same chevron / accent-fill construction as the inspector.
// Signatures mirror the ImGui calls they replace (label first, "##" or "###" suffix tolerated), so a call site only
// changes its namespace.
#pragma once
#include <algorithm>
#include "app/ui/design/TokenColors.h"
#include <cstring>
#include <string>
#include <vector>
#include <optional>
#include "app/AppShared.h"
#include "app/ui/design/UiDensity.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/UiType.h"
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/components/CheckBox.h"
#include "app/ui/design/components/MenuParts.h"
#include "app/ui/design/components/ChipButton.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/ui/design/components/Switch.h"
#include "app/ui/design/components/SectionCard.h"
#include "app/ui/design/components/PanelKit.h"

namespace FormParts
{
   constexpr float kLabelW = tok::label_w_wide;
   constexpr float kControlW = tok::control_w;
   constexpr float kSliderW = kControlW;   // sliders, dropdowns and inputs share one width in Settings
   constexpr float kRowH = tok::control_h + tok::row_gap;   // a settings row: one control plus the row gap

   // A narrow side column (a panel's inspector) has no room for the Settings columns: inside a Narrow scope the
   // label column shrinks and every control fills the rest of the row.
   inline float gLabelW = kLabelW;
   inline bool gFill = false;
   struct Narrow
   {
      float savedW; bool savedFill;
      // labelW < 0: the label column at the current density (tok::label_w regular, SectionCard::LabelW() in a compact strip).
      explicit Narrow(float labelW = -1.0f) : savedW(gLabelW), savedFill(gFill)
      {
         gLabelW = labelW >= 0.0f ? labelW : UiDensity::IsCompact() ? SectionCard::LabelW() : tok::label_w;
         gFill = true;
      }
      ~Narrow() { gLabelW = savedW; gFill = savedFill; }
   };
   // The control width after Label(): the Settings column, or what is left of the row in a Narrow scope.
   inline float ControlW() { return gFill ? std::max(1.0f, ImGui::GetContentRegionAvail().x) : kControlW; }

   // The hairline edge every surface carries (same value the Library wells use).
   inline ImU32 EdgeCol()
   {
      return ImGui::GetColorU32(tok::Hairline(CategoryColors::IsThemeLight()));
   }

   // Round colour dot (same shape as the Clip Settings swatches); a click opens a picker. True when edited.
   inline bool ColorDot(const char* id, float* rgb, float d = tok::colour_dot, float rowH = 0.0f)
   {
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float h = std::max(d, rowH); // rowH: centre the dot on a form row
      const bool click = ImGui::InvisibleButton(id, ImVec2(d, h));
      UiAudit::NoteKind("colour", id);   // the audit opens and closes the picker; the picker itself is ImGui's
      const bool hov = ImGui::IsItemHovered();
      const ImVec2 c(p.x + d * 0.5f, p.y + h * 0.5f);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddCircleFilled(c, d * 0.5f - (hov ? 0.0f : 1.0f), ImGui::GetColorU32(ImVec4(rgb[0], rgb[1], rgb[2], 1.0f)), tok::form_color_dot_segments);   // 48 segments: the auto count facets a 9 px circle
      // Hairline ring: a black or near-background colour still reads as a swatch.
      dl->AddCircle(c, d * 0.5f - (hov ? 0.0f : 1.0f), ImGui::GetColorU32(ImGuiCol_Border), tok::form_color_dot_segments, 1.0f);
      if (click)
         ImGui::OpenPopup(id);
      bool changed = false;
      if (ImGui::BeginPopup(id))
      {
         changed = ImGui::ColorPicker3("##pick", rgb, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoSmallPreview);
         ImGui::EndPopup();
      }
      return changed;
   }

   inline std::string Visible(const char* label)
   {
      const char* k = std::strstr(label, "##");
      return k != nullptr ? std::string(label, k) : std::string(label);
   }

   // Dimmed label in the left column; the control follows on the same line at the label column's width.
   inline void Label(const char* label)
   {
      const std::string v = Visible(label);
      ImGui::AlignTextToFramePadding();
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(t.x, t.y, t.z, tok::alpha_label_form));
      ImGui::TextUnformatted(v.c_str());
      ImGui::PopStyleColor();
      ImGui::SameLine(gLabelW);
   }

   inline std::string Id(const char* label) { return std::string("##") + label; }

   // Settings deep links: the (translated) section title the next draw scrolls to, then clears.
   inline std::string gScrollToSection;

   inline void Section(const char* title)
   {
      if (!gScrollToSection.empty() && gScrollToSection == title)
      {
         ImGui::SetScrollHereY(0.0f);
         gScrollToSection.clear();
      }
      SectionCard::Begin(title);
   }


   // The one on/off row (owner 2026-11-24): box first, label right, on every surface. The label shares the row's
   // click. Inside a PanelKit::GridScope each check takes one cell. `asSwitch` draws a switch instead of a box
   // (immediate-effect settings); `id` replaces the default "##label" widget ID. Writes *v and returns true on a click;
   // undo is the caller's.
   inline bool Check(const char* label, bool* v, bool asSwitch = false, const char* id = nullptr)
   {
      const float cw = PanelKit::NextCell();
      const float x0 = ImGui::GetCursorPosX();
      const float rowY = ImGui::GetCursorPosY();
      ImGui::BeginGroup();   // box + label (+ cell) are one item: a caller's IsItemHovered() after the row means the row
      const float ctlH = asSwitch ? ::Switch::kH : CheckBox::Size();
      ImGui::SetCursorPosY(rowY + (ImGui::GetFrameHeight() - ctlH) * 0.5f);
      bool on = *v;
      const std::string wid = id != nullptr ? std::string(id) : Id(label);
      bool hit = asSwitch ? ::Switch::Box(wid.c_str(), &on) : CheckBox::Box(wid.c_str(), &on);
      const std::string shown = Visible(label);
      PanelKit::NoteCell(ctlH + tok::space_2 + ImGui::CalcTextSize(shown.c_str()).x + tok::space_2);   // an adaptive form fits it
      if (!shown.empty())
      {
         ImGui::SameLine(0.0f, tok::space_2);
         ImGui::SetCursorPosY(rowY);
         ImGui::AlignTextToFramePadding();
         const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
         ImGui::TextColored(ImVec4(t.x, t.y, t.z, tok::alpha_label), "%s", shown.c_str());
         UiAudit::NoteInk(4, ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), 0.0f, shown.c_str());
         if (ImGui::IsItemClicked())
         {
            on = !on;
            hit = true;
         }
      }
      if (cw > 0.0f)
      {
         ImGui::SameLine(0.0f, 0.0f);
         ImGui::Dummy(ImVec2(std::max(0.0f, x0 + cw - ImGui::GetCursorPosX()), tok::form_spacer_h));
      }
      ImGui::EndGroup();
      // The centred box starts the ImGui line low, which made check rows taller than the rest; end on the row pitch.
      if (cw <= 0.0f || PanelKit::Grid().at % std::max(1, PanelKit::Grid().cols) == 0)
         ImGui::SetCursorPosY(rowY + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y);
      if (hit)
         *v = on;
      return hit;
   }

   inline bool Checkbox(const char* label, bool* v) { return Check(label, v); }

   // Immediate-effect boolean in Settings and panels (C5): the same box-first row with a switch.
   inline bool Switch(const char* label, bool* v) { return Check(label, v, true); }

   // Every Settings dropdown face is the same width (kControlW). A value too long for it is cut with an ellipsis and
   // shows whole in a tooltip; the open list is free to grow to kListMaxW so every option reads in full.
   inline bool BeginCombo(const char* label, const char* preview, float listMinW = 0.0f)
   {
      constexpr float kListMaxW = tok::list_max_w;
      Label(label);
      const float controlW = ControlW();
      ImGui::SetNextItemWidth(controlW);
      FieldWell::PushStyle(ImGui::GetID(Id(label).c_str()) ^ 0x9e3779b9u);
      MenuParts::PushPopupPad();
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(tok::space_3, ImGui::GetStyle().FramePadding.y));
      std::string shown = preview;
      const float room = controlW - tok::form_room_ratio * tok::space_3;
      const bool cut = ImGui::CalcTextSize(preview).x > room;
      if (cut)
      {
         while (shown.size() > 1 && ImGui::CalcTextSize((shown + "...").c_str()).x > room)
         {
            size_t n = shown.size() - 1;
            while (n > 0 && (shown[n] & 0xC0) == 0x80)   // never split a UTF-8 sequence
               n--;
            shown.resize(n);
         }
         shown += "...";
      }
      ImGui::SetNextWindowSizeConstraints(ImVec2(std::max(controlW, listMinW), 0.0f), ImVec2(std::max(kListMaxW, listMinW), MenuParts::ListMaxH()));
      const bool open = ImGui::BeginCombo(Id(label).c_str(), shown.c_str(), ImGuiComboFlags_NoArrowButton);
      ImGui::PopStyleVar(2);
      FieldWell::PopStyle();
      if (open)
         MenuParts::BeginContent();
      else if (cut && ImGui::IsItemHovered())
         ImGui::SetTooltip("%s", preview);
      return open;
   }
   inline void EndCombo()
   {
      MenuParts::EndContent();
      ImGui::EndCombo();
   }

   // Unlabelled well combo for toolbars: `w` wide, items as a zero-separated list.
   inline bool BareCombo(const char* id, int* current, const char* const* arr, int n, float w)
   {
      std::vector<const char*> list(arr, arr + n);
      const char* cur = (*current >= 0 && *current < (int)list.size()) ? list[*current] : "";
      ImGui::SetNextItemWidth(w);
      FieldWell::PushStyle(ImGui::GetID(id) ^ 0x9e3779b9u);
      MenuParts::PushPopupPad();
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(tok::space_3, ImGui::GetStyle().FramePadding.y));
      ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, MenuParts::ListMaxH()));
      const bool open = ImGui::BeginCombo(id, cur, ImGuiComboFlags_NoArrowButton);
      ImGui::PopStyleVar(2);
      FieldWell::PopStyle();
      bool changed = false;
      if (open)
      {
         MenuParts::BeginContent();
         for (int i = 0; i < (int)list.size(); ++i)
            if (MenuParts::Choice(list[i], *current == i))
            {
               *current = i;
               changed = true;
            }
         MenuParts::EndContent();
         ImGui::EndCombo();
      }
      return changed;
   }

   // `items` is the zero-separated list ImGui::Combo takes.
   inline bool Combo(const char* label, int* current, const char* items)
   {
      std::vector<const char*> list;
      for (const char* it = items; *it != '\0'; it += std::strlen(it) + 1)
         list.push_back(it);
      const char* cur = (*current >= 0 && *current < (int)list.size()) ? list[*current] : "";
      bool changed = false;
      if (BeginCombo(label, cur))
      {
         for (int i = 0; i < (int)list.size(); ++i)
            if (MenuParts::Choice(list[i], *current == i))
            {
               *current = i;
               changed = true;
            }
         EndCombo();
      }
      return changed;
   }

   inline bool SliderFloat(const char* label, float* v, float lo, float hi, const char* fmt = UiFmt::Spec::F3, ImGuiSliderFlags fl = 0)
   {
      Label(label);
      ImGui::SetNextItemWidth(ControlW());
      return FieldWell::Slider(Id(label).c_str(), v, lo, hi, fmt, fl);
   }

   // A value with a unit: the readout comes from UiFmt (one rule per unit, unit word translated), so no slider
   // writes "%.0f px" itself. `decimals` is the step the value snaps to while dragging (0 = whole numbers).
   using UnitFn = UiFmt::Str (*)(double);
   inline void UnitReadout(char* out, size_t n, UnitFn unit, double v)
   {
      const UiFmt::Str s = UiFmt::Tr(unit(v));
      size_t o = 0;
      for (const char* c = s.c; *c && o + 2 < n; ++c)
      {
         if (*c == '%') out[o++] = '%';   // the readout is a format string to ImGui: a literal % is %%
         out[o++] = *c;
      }
      out[o] = 0;
   }
   inline bool SliderFloat(const char* label, float* v, float lo, float hi, UnitFn unit, int decimals, ImGuiSliderFlags fl = 0)
   {
      char fmt[48];
      UnitReadout(fmt, sizeof fmt, unit, *v);
      const bool r = SliderFloat(label, v, lo, hi, fmt, fl);
      if (r)
      {
         const float p = std::pow(10.0f, (float)decimals);
         *v = std::round(*v * p) / p;
      }
      return r;
   }

   inline bool SliderInt(const char* label, int* v, int lo, int hi, const char* fmt = "%d", ImGuiSliderFlags fl = 0)
   {
      Label(label);
      ImGui::SetNextItemWidth(ControlW());
      return FieldWell::Slider(Id(label).c_str(), v, lo, hi, fmt, fl);
   }

   // Action button: a chip, tok::control_h tall. A size's x is a width floor.
   inline bool Button(const char* label, ImVec2 size = ImVec2(0, 0))
   {
      return ChipButton::Draw(label, false, 0.0f, size.x);
   }

   // Frame tint for a tab bar so the tabs read as chips: quiet at rest, a text-tinted well when selected.
   // Window padding for form windows: cards reach SectionCard::kPad into it, so space_4 leaves an 8 pt margin.
   // Push before ImGui::Begin and PopWindowPad right after it: the window padding insets the content, and the
   // frame padding is what insets the title text (left edge on the content line, air above and below).
   // Places the next widget on the same row. A component so surfaces never call ImGui::SameLine directly.
   inline void Inline(float offset = 0.0f, float spacing = -1.0f) { ImGui::SameLine(offset, spacing); }

   // A scrolling child whose window padding is padX on the sides and zero above, so a card in it touches the top.
   inline void BeginChildPadX(const char* id, float padX)
   {
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padX, 0.0f));
      ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
      ImGui::PopStyleVar();
   }

   // titleInset moves the title text right of the content line (a window whose content is inset by a nav well).
   inline void PushWindowPad(float titleInset = 0.0f)
   {
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(tok::space_4, tok::space_4));
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(tok::space_4 + titleInset, tok::title_pad_y));
   }
   inline void PopWindowPad() { ImGui::PopStyleVar(2); }

   inline void PushTabStyle()
   {
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      ImGui::PushStyleColor(ImGuiCol_Tab, ImVec4(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_TabHovered, ImVec4(t.x, t.y, t.z, tok::alpha_tab_hover));
      ImGui::PushStyleColor(ImGuiCol_TabSelected, ImVec4(t.x, t.y, t.z, tok::alpha_tab_on));
      ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, ImVec4(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_TabDimmed, ImVec4(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected, ImVec4(t.x, t.y, t.z, tok::alpha_tab_on));
      ImGui::PushStyleColor(ImGuiCol_TabDimmedSelectedOverline, ImVec4(0, 0, 0, 0));
      ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, tok::radius_control);
      ImGui::PushStyleVar(ImGuiStyleVar_TabBarBorderSize, 0.0f);
      ImGui::PushStyleVar(ImGuiStyleVar_TabBarOverlineSize, 0.0f);
   }
   inline void PopTabStyle()
   {
      ImGui::PopStyleVar(3);
      ImGui::PopStyleColor(7);
   }

   // Hairline outline on a floating window; call just before ImGui::End().
   inline void WindowEdge(float rounding = tok::radius_container)
   {
      const ImVec2 p = ImGui::GetWindowPos(), z = ImGui::GetWindowSize();
      ImGui::GetWindowDrawList()->AddRect(ImVec2(p.x + tok::px_align, p.y + tok::px_align), ImVec2(p.x + z.x - tok::px_align, p.y + z.y - tok::px_align),
                                          EdgeCol(), rounding);
   }

   // Runs `draw` with the text colour set to `col` (a coloured line, or a hint drawn through RenderTextEllipsis).
   template <class Draw>
   inline void TintedText(ImU32 col, Draw&& draw)
   {
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(col));
      draw();
      ImGui::PopStyleColor();
   }

   // Muted section title for long reference text (no card): Body size, medium.
   // Bullet whose text wraps at the window edge (ImGui::BulletText never wraps, so long lines widen the page).
   inline void Bullet(const char* text)
   {
      ImGui::Bullet();
      ImGui::SameLine();
      ImGui::TextWrapped("%s", text);
   }

   inline void Heading(const char* text)
   {
      ImGui::Dummy(ImVec2(0.0f, tok::space_1));
      {
         UiType::Scope s(UiType::Size::Body, UiType::Weight::Medium);
         ImGui::TextDisabled("%s", text);
      }
      ImGui::Dummy(ImVec2(0.0f, tok::space_1 * 0.5f));
   }

   // Tables, collapsing headers and bullets in reference windows: hairline rules, quiet banding, rounded headers.
   inline void PushReferenceStyle(bool headerFill = true)
   {
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      const ImVec4 edge = tok::InkEdge(CategoryColors::IsThemeLight(), tok::alpha_rule_light, tok::alpha_rule_dark);
      ImGui::PushStyleColor(ImGuiCol_TableBorderStrong, edge);
      ImGui::PushStyleColor(ImGuiCol_TableBorderLight, edge);
      ImGui::PushStyleColor(ImGuiCol_TableRowBg, ImVec4(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, ImVec4(t.x, t.y, t.z, tok::alpha_band));
      ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, ImVec4(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(t.x, t.y, t.z, headerFill ? tok::alpha_fill_rest : 0.0f));   // off when a card is the surface
      ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(t.x, t.y, t.z, tok::alpha_header_hover));
      ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(t.x, t.y, t.z, tok::alpha_fill_press));
      ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, tok::radius_control);
   }
   inline void PopReferenceStyle()
   {
      ImGui::PopStyleVar();
      ImGui::PopStyleColor(8);
   }

   // Search / filter field in the well style.
   inline bool SearchInput(const char* id, const char* hint, char* buf, size_t cap, float w)
   {
      ImGui::SetNextItemWidth(w);
      FieldWell::PushStyle(ImGui::GetID(id) ^ 0x9e3779b9u);
      const bool r = ImGui::InputTextWithHint(id, hint, buf, cap);
      FieldWell::PopStyle();
      return r;
   }
}

// Block B layout scope for forms (UiScope.h holds the rest; this lives here so UiScope.h stays dependency-free).
namespace Ui
{
   // A settings form: the label column + control grammar of FormParts. `narrow` is the inspector strip's column
   // (FormParts::Narrow); the default keeps the Settings columns. Rows draw exactly as FormParts::Label did.
   struct FormGrid
   {
      explicit FormGrid(bool narrow = false)
      {
         if (narrow)
            scope.emplace();
      }
      FormGrid(const FormGrid&) = delete;
      FormGrid& operator=(const FormGrid&) = delete;

   private:
      std::optional<FormParts::Narrow> scope;
   };
   // One form row: the dimmed label in the label column; the control drawn next sits in the control column.
   inline void FormRow(const char* label) { FormParts::Label(label); }
   // A row with no label: the control starts in the control column.
   inline void FormSkipLabel() { ImGui::SetCursorPosX(FormParts::gLabelW); }
}
