// MenuParts: rows for the File / Edit / Menu popups. Every row is tok::row_h tall (kRow) with a rounded
// wash inset 4 pt from the popup edge and text inset 8 pt from the wash; separators are a hairline in a
// 8 pt gap. ImGui still lays out and activates the rows (shortcut column, arrows, keyboard nav); only the
// fill is ours, so hover reads the same as the top bar tiles.
#pragma once
#include <algorithm>
#include <cfloat>
#include <cstring>
#include <string>
#include <vector>
#include "app/ui/design/components/CheckBox.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiAnim.h"
#include "app/AppShared.h"
#include "app/selftest/UiAudit.h"
#include "imgui.h"
#include "imgui_internal.h"

namespace MenuParts
{
   constexpr float kInset = tok::space_1;   // wash distance from the popup edge
   constexpr float kTextInset = tok::space_2; // text distance from the wash edge
   constexpr float kRow = tok::row_h;           // row pitch of every menu / dropdown / list popup
   constexpr float kPadY = kInset + tok::space_1;     // popup padding: the row wash starts 4 pt above its text
   constexpr int kMaxListRows = 12;           // a dropdown list shows at most this many rows, then scrolls

   // Height of a dropdown list that shows `rows` rows (padding included).
   inline float ListMaxH(int rows = kMaxListRows) { return kRow * rows + tok::menu_list_max_h_ratio * kPadY; }

   // Popups are chrome, not canvas content: constant on-screen size at any canvas zoom (infinite-design-system).

   // Pushed around a BeginMenu / BeginPopup call: the popup's padding is read when it opens.
   inline void PushPopupPad()
   {
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(kInset + kTextInset, kPadY));
   }

   // Inside a popup body, after BeginMenu returned true: row pitch 24, ImGui's own fills hidden.
   inline void BeginContent()
   {
      ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, kRow - ImGui::GetTextLineHeight()));
      ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
      // No keyboard-nav box: a search field focused on open turns ImGui's nav cursor on, and it framed menu rows
      // (and submenu rows) in the accent. The row wash is the one hover mark.
      ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
   }

   inline void EndContent()
   {
      ImGui::PopStyleColor(4);
      ImGui::PopStyleVar();
   }

   inline void Wash(bool hot, bool down, bool open, ImGuiWindow* w = nullptr)
   {
      const ImGuiID id = ImGui::GetItemID();
      const float hv = UiAnim::Hover(id, hot || open, tok::motion_hover_in, tok::motion_hover_out);
      if (hv <= 0.001f)
         return;
      if (w == nullptr)
         w = ImGui::GetCurrentWindow();
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      const float a = (down ? tok::alpha_fill_press : (open ? tok::alpha_fill_hover : tok::alpha_row_hover)) * hv;
      w->DrawList->AddRectFilled(ImVec2(w->Pos.x + kInset, ImGui::GetItemRectMin().y + 1.0f),
                                 ImVec2(w->Pos.x + w->Size.x - kInset, ImGui::GetItemRectMax().y - 1.0f),
                                 ImGui::GetColorU32(ImVec4(t.x, t.y, t.z, a)), tok::radius_control);
   }

   // A shortcut ends flush with the row's right text inset, mirroring the label's left inset; ImGui still sizes
   // the popup for it. A checked row keeps ImGui's own column so the check never lands on the shortcut.
   // Self-test probe (MenuAliveTests.cpp, dev builds): every row drawn inside a MenuParts popup, with the popup's id,
   // its submenu depth and its rect, so a test can open each submenu and click each item.
#ifdef IMGUI_ENABLE_TEST_ENGINE
   struct ProbeRow
   {
      std::string root, label, hint;
      int depth = 0;
      bool sub = false, enabled = true, checked = false;
      ImVec2 mn, mx;
      int frame = 0;
   };
   inline std::vector<ProbeRow>& ProbeRows() { static std::vector<ProbeRow> v; return v; }
   inline std::string& ProbeRoot() { static std::string s; return s; }
   inline int ProbeDepth(ImGuiWindow* w)
   {
      int d = 0;
      for (; w != nullptr && (w->Flags & ImGuiWindowFlags_ChildMenu); w = w->ParentWindow)
         d++;
      return d;
   }
   inline void ProbeNote(const char* label, bool sub, bool enabled, ImGuiWindow* w, bool checked = false, const char* hint = nullptr)
   {
      if (ProbeRoot().empty())
         return;
      auto& v = ProbeRows();
      const int f = ImGui::GetFrameCount();
      if (!v.empty() && v.back().frame != f)
         v.erase(std::remove_if(v.begin(), v.end(), [f](const ProbeRow& r) { return r.frame < f - 1; }), v.end());
      v.push_back({ ProbeRoot(), label, hint != nullptr ? hint : "", ProbeDepth(w), sub, enabled, checked, ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), f });
   }
   // MENUALIVETEST asks for one right-click menu by its popup id. The panel's open site calls TestOpen(id) next to
   // its own right-click check; true (once) means: pick the first fitting target, as a right-click on it would,
   // and open the menu. Compiled out of shipped builds.
   inline std::string& TestOpenWant() { static std::string s; return s; }
   inline bool TestOpen(const char* id)
   {
      if (TestOpenWant().empty() || TestOpenWant() != id)
         return false;
      TestOpenWant().clear();
      return true;
   }
#else
   inline void ProbeNote(const char*, bool, bool, ImGuiWindow*, bool = false, const char* = nullptr) {}
   inline bool TestOpen(const char*) { return false; }
#endif

   // An agent's walk through a menu: the same menu functions run with nothing drawn, either listing every row or
   // pressing one of them (by its path, "Layer > Merge Visible"), so a command does exactly what a click does.
   // Works outside a frame: while `on`, no row function here touches ImGui.
   struct AgentRow
   {
      std::string path, shortcut;
      bool enabled = true, checked = false, sub = false;
   };
   struct AgentWalk
   {
      bool on = false, pressed = false;
      std::string want;                 // empty: list only
      std::vector<std::string> path;
      std::vector<AgentRow> rows;
   };
   inline AgentWalk& Agent() { static AgentWalk a; return a; }
   inline std::string AgentPath(const char* label)
   {
      const char* end = std::strstr(label, "##");
      std::string s;
      for (const std::string& p : Agent().path)
         s += p + " > ";
      return s + (end != nullptr ? std::string(label, end) : std::string(label));
   }
   inline bool AgentItem(const char* label, const char* shortcut, bool checked, bool enabled)
   {
      AgentWalk& a = Agent();
      const std::string path = AgentPath(label);
      a.rows.push_back({ path, shortcut != nullptr ? shortcut : "", enabled, checked, false });
      if (a.pressed || !enabled || a.want.empty() || a.want != path)
         return false;
      a.pressed = true;
      return true;
   }
   inline bool AgentSubMenu(const char* label, bool enabled)
   {
      AgentWalk& a = Agent();
      const std::string path = AgentPath(label);
      if (!enabled)
         a.rows.push_back({ path, "", false, false, true });
      if (!enabled || (!a.want.empty() && a.want.rfind(path + " > ", 0) != 0))
         return false;
      const char* end = std::strstr(label, "##");
      a.path.push_back(end != nullptr ? std::string(label, end) : std::string(label));
      return true;
   }

   inline bool Item(const char* label, const char* shortcut = nullptr, bool selected = false, bool enabled = true)
   {
      if (Agent().on)
         return AgentItem(label, shortcut, selected, enabled);
      const bool ours = shortcut != nullptr && shortcut[0] != 0 && !selected;
      ImVec4 dim = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
      if (ours)
         ImGui::PushStyleColor(ImGuiCol_TextDisabled, ImVec4(0, 0, 0, 0));
      const bool r = ImGui::MenuItem(label, shortcut, selected, enabled);
      if (ours)
      {
         ImGui::PopStyleColor();
         ImGuiWindow* w = ImGui::GetCurrentWindow();
         const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
         const float sw = ImGui::CalcTextSize(shortcut).x;
         if (!enabled)
            dim.w *= ImGui::GetStyle().DisabledAlpha;
         w->DrawList->AddText(ImVec2(std::floor(w->Pos.x + w->Size.x - kInset - kTextInset - sw), std::floor((mn.y + mx.y - ImGui::GetTextLineHeight()) * 0.5f)),
                              ImGui::GetColorU32(dim), shortcut);
      }
      Wash(enabled && ImGui::IsItemHovered(), enabled && ImGui::IsItemActive(), false);
      ProbeNote(label, false, enabled, ImGui::GetCurrentWindow(), selected, shortcut);
      return r;
   }

   // A destructive row (Delete Node / Group / Note): error-red label and a red hover, so the one action that loses work
   // reads as different from its neighbours (HIG danger style).
   // Greyed (enabled = false) when there is nothing to delete: the row stays, as every row does.
   inline bool DangerItem(const char* label, const char* shortcut = nullptr, bool enabled = true)
   {
      if (Agent().on)
         return AgentItem(label, shortcut, false, enabled);
      ImGui::PushStyleColor(ImGuiCol_Text, tok::RoleV4(tok::col::text_err));
      ImGui::PushStyleColor(ImGuiCol_HeaderHovered, tok::RoleV4(tok::col::state_err, tok::menu_danger_hover_alpha));
      ImGui::PushStyleColor(ImGuiCol_HeaderActive, tok::RoleV4(tok::col::state_err, tok::menu_danger_press_alpha));
      const bool r = Item(label, shortcut, false, enabled);
      ImGui::PopStyleColor(3);
      return r;
   }

   // A row that still works but is not suggested here (a node that takes no input from the dragged cable): muted ink.
   inline bool QuietItem(const char* label, const char* shortcut, bool quiet)
   {
      if (Agent().on)
         return AgentItem(label, shortcut, false, true);
      if (quiet)
         ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
      const bool r = Item(label, shortcut);
      if (quiet)
         ImGui::PopStyleColor();
      return r;
   }

   // Toggle row: the app checkbox at the left edge, label after it; the menu stays open.
   // shortcut (optional): the chord, drawn at the right edge in the same place as Item's, and counted in the row's
   // width so the label and the chord never overlap.
   inline bool Check(const char* label, bool* v, const char* shortcut = nullptr)
   {
      if (Agent().on)
      {
         const bool hit = AgentItem(label, nullptr, *v, true);
         if (hit)
            *v = !*v;
         return hit;
      }
      const float boxW = CheckBox::Size() + tok::space_2;
      const bool hasKey = shortcut != nullptr && shortcut[0] != 0;
      const float keyW = hasKey ? ImGui::CalcTextSize(shortcut).x + tok::space_4 + kTextInset : 0.0f;
      const float rowW = std::max(ImGui::GetContentRegionAvail().x, ImGui::CalcTextSize(label, nullptr, true).x + boxW + tok::space_4 + keyW);
      const std::string id = std::string("##chk") + label;
      const bool r = ImGui::Selectable(id.c_str(), false, ImGuiSelectableFlags_DontClosePopups, ImVec2(rowW, 0));
      if (r)
         *v = !*v;
      const ImGuiID gid = ImGui::GetItemID();
      Wash(ImGui::IsItemHovered(), ImGui::IsItemActive(), false);
      ImGuiWindow* w = ImGui::GetCurrentWindow();
      const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
      const float hv = UiAnim::Hover(gid, ImGui::IsItemHovered(), tok::motion_hover_in, tok::motion_hover_out);
      const float onv = UiAnim::Hover(gid ^ 0x5bd1e995u, *v, tok::motion_on, tok::motion_off);  // ui-audit-ok: hash salt for the hover anim id
      CheckBox::Draw(w->DrawList, ImVec2(mn.x, std::floor((mn.y + mx.y - CheckBox::Size()) * 0.5f)), onv, hv);
      const char* end = std::strstr(label, "##");
      w->DrawList->AddText(ImVec2(mn.x + boxW, std::floor((mn.y + mx.y - ImGui::GetTextLineHeight()) * 0.5f)),
                           ImGui::GetColorU32(ImGuiCol_Text), label, end);
      if (hasKey)
      {
         const float sw = ImGui::CalcTextSize(shortcut).x;
         w->DrawList->AddText(ImVec2(std::floor(w->Pos.x + w->Size.x - kInset - kTextInset - sw), std::floor((mn.y + mx.y - ImGui::GetTextLineHeight()) * 0.5f)),
                              ImGui::GetColorU32(ImGuiCol_TextDisabled), shortcut);
      }
      return r;
   }

   // Dropdown-list row: same 24 pt row and wash as a menu item; the current choice reads in the accent colour.
   inline bool Choice(const char* label, bool selected)
   {
      if (Agent().on)
         return AgentItem(label, nullptr, selected, true);
      if (selected)
         ImGui::PushStyleColor(ImGuiCol_Text, app::AccentEmphasisSelected());
      const bool r = ImGui::Selectable(label, false);
      if (selected)
         ImGui::PopStyleColor();
      Wash(ImGui::IsItemHovered(), ImGui::IsItemActive(), false);
      return r;
   }

   inline bool SubMenu(const char* label, bool enabled = true)
   {
      if (Agent().on)
         return AgentSubMenu(label, enabled);
      ImGuiWindow* parent = ImGui::GetCurrentWindow();
      PushPopupPad();
      const bool open = ImGui::BeginMenu(label, enabled);
      ImGui::PopStyleVar();
      // Item rect is the parent row. An open submenu has become the current window, so the wash goes to the parent's draw list.
      Wash(enabled && (open || ImGui::IsItemHovered()), false, open, parent);
      ProbeNote(label, true, enabled, parent);
      return open;
   }

   // The submenu row muted like QuietItem when nothing inside it is suggested.
   // Closes a SubMenu / QuietSubMenu that returned true.
   inline void EndMenu()
   {
      if (!Agent().on)
         ImGui::EndMenu();
      else if (!Agent().path.empty())
         Agent().path.pop_back();
   }

   // A line of plain text in a menu ("No fitting nodes").
   inline void Note(const char* text)
   {
      if (!Agent().on)
         ImGui::TextDisabled("%s", text);
   }

   // Keeps rows with the same name apart.
   inline void PushID(int id) { if (!Agent().on) ImGui::PushID(id); }
   inline void PopID() { if (!Agent().on) ImGui::PopID(); }

   inline bool QuietSubMenu(const char* label, bool quiet)
   {
      if (Agent().on)
         return AgentSubMenu(label, true);
      if (quiet)
         ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
      const bool open = SubMenu(label);
      if (quiet)
         ImGui::PopStyleColor();
      return open;
   }

   inline void Separator()
   {
      if (Agent().on)
         return;
      ImGuiWindow* w = ImGui::GetCurrentWindow();
      const float y = ImGui::GetCursorScreenPos().y - (kRow - ImGui::GetTextLineHeight()) * 0.5f + tok::space_1;
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      w->DrawList->AddLine(ImVec2(w->Pos.x + kInset + kTextInset, std::floor(y)),
                           ImVec2(w->Pos.x + w->Size.x - kInset - kTextInset, std::floor(y)),
                           ImGui::GetColorU32(ImVec4(t.x, t.y, t.z, tok::alpha_fill_press)), tok::stroke_rule);
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() + tok::space_2);
   }

   // Popups opened from the canvas / panels: same padding, row pitch and wash as the menu bar's popups.
   inline bool BeginPopup(const char* id, ImGuiWindowFlags flags = 0)
   {
      PushPopupPad();
      const bool open = ImGui::BeginPopup(id, flags);
      ImGui::PopStyleVar();
      if (open)
      {
#ifdef IMGUI_ENABLE_TEST_ENGINE
         ProbeRoot() = id;
#endif
         BeginContent();
      }
      return open;
   }

   // Context menus (owner 2026-11-24): the right click that opens one. On the last item, or anywhere this frame
   // (a canvas or a custom hit area tests its own rect, then opens its popup with BeginPopup).
   inline bool ContextClicked() { return ImGui::IsItemClicked(ImGuiMouseButton_Right); }
   inline bool RightPressed() { return ImGui::IsMouseClicked(ImGuiMouseButton_Right); }

   inline bool BeginContextItem(const char* id, ImGuiPopupFlags flags = ImGuiPopupFlags_MouseButtonRight)
   {
#ifdef IMGUI_ENABLE_TEST_ENGINE
      // MENUALIVETEST opens a right-click menu by its id: the first item that draws it takes the open.
      if (id != nullptr && TestOpen(id))
         ImGui::OpenPopup(id);
#endif
      PushPopupPad();
      const bool open = ImGui::BeginPopupContextItem(id, flags);
      ImGui::PopStyleVar();
      if (open)
      {
#ifdef IMGUI_ENABLE_TEST_ENGINE
         ProbeRoot() = id != nullptr ? id : "";
#endif
         BeginContent();
      }
      return open;
   }

   inline bool BeginContextWindow(const char* id, ImGuiPopupFlags flags)
   {
#ifdef IMGUI_ENABLE_TEST_ENGINE
      // MENUALIVETEST opens a right-click menu by its id: the first item that draws it takes the open.
      if (id != nullptr && TestOpen(id))
         ImGui::OpenPopup(id);
#endif
      PushPopupPad();
      const bool open = ImGui::BeginPopupContextWindow(id, flags);
      ImGui::PopStyleVar();
      if (open)
      {
#ifdef IMGUI_ENABLE_TEST_ENGINE
         ProbeRoot() = id != nullptr ? id : "";
#endif
         BeginContent();
      }
      return open;
   }

   // A popup whose id is built at run time ("##v2deffmenu" + layer id) names its rows by the literal root instead,
   // so MENUALIVETEST finds it under one name. Call right after a true BeginPopup.
   inline void ProbeName(const char* root)
   {
#ifdef IMGUI_ENABLE_TEST_ENGINE
      ProbeRoot() = root;
#else
      (void)root;
#endif
   }

   inline void EndPopup()
   {
#ifdef IMGUI_ENABLE_TEST_ENGINE
      ProbeRoot().clear();
#endif
      EndContent();
      ImGui::EndPopup();
   }

   // A combo whose list is a menu: same padding, row pitch and wash. Pair a true result with EndCombo().
   inline bool BeginCombo(const char* id, const char* preview, ImGuiComboFlags flags = 0)
   {
      if (!(GImGui->NextWindowData.HasFlags & ImGuiNextWindowDataFlags_HasSizeConstraint))
         ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, ListMaxH()));
      PushPopupPad();
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(tok::space_3, ImGui::GetStyle().FramePadding.y));
      const bool open = ImGui::BeginCombo(id, preview, flags | ImGuiComboFlags_NoArrowButton); // field well + value, never a chevron
      ImGui::PopStyleVar(2);
      // ImGui's combo registers no label: name it for journeys (the audit's own dropdown pokes stay as they were).
      if (!open)
         UiAudit::NoteName(id);
      if (open)
         BeginContent();
      return open;
   }

   inline void EndCombo()
   {
      EndContent();
      ImGui::EndCombo();
   }
}
