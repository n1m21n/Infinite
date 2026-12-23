// Page menu self-test (INFINITE_PAGEMENUTEST). Every paged panel (Drums, Mixer, Piano Roll, Curve, Field Patcher,
// Performance) shares one page strip (PagePicker). Through real mouse and key events this test, per panel:
//   a) right-clicks a chip and reads the menu: open, exactly Rename | Duplicate | Colour > | Move Left | Move Right |
//      --- | Delete Page, in that order;
//   b) runs Rename, Colour, Move Left, Move Right, Duplicate, Delete (and middle-click Close where the panel closes
//      pages), checks each result, then Undo (and Redo);
//   c) saves the patch, loads it back, and checks page order and colour came back.
// It also checks Cmd+R starts a rename on each strip and that the Piano Roll inspector colour undoes.
// Then it opens each 2D View More.. popover and checks it is one compact column (no wider than kPopoverW), and
// right-clicks free space and a control in each docked panel: one dock menu shape, never over a control.
// INFINITE_PAGEMENUSHOT=<dir>: one full-window shot per panel with the page menu open.
// Plan: internal/plans/ui-system/panel-consistency-final-prompt.md (Step 2).
#include "app/AppShared.h"
#include "app/panels/CurveEditorPanel.h"
#include "app/ui/design/UiDensity.h"
#include "app/ui/design/components/PagePicker.h"
#include "app/ui/design/components/SettingsWindow.h"
#include "app/selftest/UiAudit.h"
#include "imgui_internal.h"
#include "nodes/FormulaNode.h"
#include "nodes/ProjectionNode.h"
#include "nodes/TextNode.h"
#include "nodes/AudioNodes.h"

#include <GLFW/glfw3.h>
#include "imgui_impl_glfw.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <functional>
#include <string>
#include <vector>

namespace app
{
extern bool gCurveEditorOpen;
extern bool gFieldPatcherOpen;
extern std::string gShotNowPath;
extern int gShotNowRect[4];
int View2DAuditStateCount();
std::string View2DAuditState(int i);

#ifdef IMGUI_ENABLE_TEST_ENGINE
namespace
{
   bool sOk = true;
   void Check(const std::string& label, bool pass)
   {
      printf("  [%s] %s\n", pass ? "pass" : "FAIL", label.c_str());
      fflush(stdout);
      if (!pass)
         sOk = false;
   }

   struct PanelCase
   {
      const char* name;
      const char* strip;
      bool* open;
      bool undo;     // page edits are undoable (Field Patcher pages are session-only)
      bool close;    // middle-click closes a page
      bool saves;    // pages are in the patch
      const char* addItem; // + opens a menu: the row that adds a page
   };

   // One step runs each frame until it returns true; then the script waits `wait` frames. A step that never
   // finishes fails after kTimeout frames and the script moves on.
   struct Step
   {
      std::string what;
      std::function<bool()> fn;
      int wait = 1;
      int timeout = 120; // kTimeout; a scan over a panel takes longer
   };
   constexpr int kTimeout = 120;
   std::vector<Step> sSteps;
   size_t sAt = 0;
   int sNextFrame = 0, sStepFrom = -1;
   ImVec2 sMouse(-1.0f, -1.0f);
   int sPanel = -1;
   std::vector<PanelCase> sCases;
   std::string sTmp;

   void Do(const std::string& what, std::function<void()> fn, int wait = 1)
   {
      sSteps.push_back({ what, [fn] { fn(); return true; }, wait });
   }
   void Until(const std::string& what, std::function<bool()> pred, int wait = 1, int timeout = kTimeout)
   {
      sSteps.push_back({ what, std::move(pred), wait, timeout });
   }

   const PanelCase& Cur() { return sCases[sPanel]; }

   const PagePicker::Probe* P()
   {
      auto& m = PagePicker::Probes();
      auto it = m.find(Cur().strip);
      if (it == m.end() || it->second.frame < ImGui::GetFrameCount() - 2)
         return nullptr;
      return &it->second;
   }
   std::vector<std::string> Names()
   {
      std::vector<std::string> v;
      if (const PagePicker::Probe* p = P())
         for (const auto& e : p->entries)
            v.push_back(e.name);
      return v;
   }
   int Count()
   {
      const PagePicker::Probe* p = P();
      return p != nullptr ? (int)p->entries.size() : -1;
   }
   std::string Join(const std::vector<std::string>& v)
   {
      std::string s;
      for (size_t i = 0; i < v.size(); i++)
         s += (i ? ", " : "") + v[i];
      return "[" + s + "]";
   }
   ImVec2 Mid(ImVec2 a, ImVec2 b) { return ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f); }

   // Moves the pointer to `where` (once it resolves), then presses and releases `button` there.
   void Click(const std::string& what, std::function<bool(ImVec2&)> where, int button = 0)
   {
      Until(what + ": find", [where] { ImVec2 p; if (!where(p)) return false; sMouse = p; return true; }, 2);
      Do(what + ": press", [button] { ImGui::GetIO().AddMouseButtonEvent(button, true); }, 1);
      Do(what + ": release", [button] { ImGui::GetIO().AddMouseButtonEvent(button, false); }, 3);
   }
   std::function<bool(ImVec2&)> Chip(int i)
   {
      return [i](ImVec2& p) {
         const PagePicker::Probe* pr = P();
         if (pr == nullptr || i >= (int)pr->chipMn.size() || pr->chipMx[i].x <= pr->chipMn[i].x)
            return false;
         p = Mid(pr->chipMn[i], pr->chipMx[i]);
         return true;
      };
   }
   std::function<bool(ImVec2&)> Row(const char* label)
   {
      const std::string want = label;
      return [want](ImVec2& p) {
         const PagePicker::Probe* pr = P();
         if (pr == nullptr || !pr->menuOpen)
            return false;
         for (const auto& r : pr->rows)
            if (r.label == want && r.mx.x > r.mn.x)
            {
               p = Mid(r.mn, r.mx);
               return true;
            }
         return false;
      };
   }
   void Key(ImGuiKey k)
   {
      Do("key down", [k] { ImGui::GetIO().AddKeyEvent(k, true); }, 1);
      Do("key up", [k] { ImGui::GetIO().AddKeyEvent(k, false); }, 2);
   }
   void OpenMenu(int chip)
   {
      Click(std::string(Cur().name) + ": right-click chip " + std::to_string(chip), Chip(chip), 1);
      Until(std::string(Cur().name) + ": menu opens on chip " + std::to_string(chip), [chip] {
         const PagePicker::Probe* p = P();
         return p != nullptr && p->menuOpen && p->menuFor == chip && !p->rows.empty();
      });
   }
   void Expect(const std::string& what, std::function<bool()> pred)
   {
      // Waits for the panel to catch up; the check fails (with what it saw) if it never does.
      sSteps.push_back({ what, [=] {
                           if (!pred())
                              return false;
                           Check(std::string(Cur().name) + ": " + what, true);
                           return true;
                        }, 1 });
      sSteps.back().what = std::string("EXPECT|") + what;
   }

   void Rename(int chip, const std::string& to)
   {
      OpenMenu(chip);
      Click("Rename row", Row("Rename"));
      Until("rename field takes keys", [] { return ImGui::GetIO().WantTextInput; }, 2);
      Do("type", [to] { ImGui::GetIO().AddInputCharactersUTF8(to.c_str()); }, 2);
      Key(ImGuiKey_Enter);
      Expect("Rename chip " + std::to_string(chip) + " to " + to, [chip, to] { auto n = Names(); return chip < (int)n.size() && n[chip] == to; });
   }
   void UndoRedo(const std::string& what, std::function<bool()> undone, std::function<bool()> redone)
   {
      if (!Cur().undo)
         return;
      Do("undo", [] { Undo(); }, 3);
      Expect("Undo " + what, undone);
      Do("redo", [] { Redo(); }, 3);
      Expect("Redo " + what, redone);
   }
   bool NamesAre(std::vector<std::string> want) { return Names() == want; }

   void ScriptPanel(int k)
   {
      sPanel = k; // the names below are built now; the step sets it again when the script reaches this panel
      Do("pick panel", [k] { sPanel = k; }, 0);
      Do("set up", [] {
         NewPatch();
         gDrumPanelOpen = gMixerPanelOpen = gPianoRollOpen = gCurveEditorOpen = gFieldPatcherOpen = gPerfPanelOpen = false;
         gView2DOpen = gView3DOpen = gArrangePanelOpen = gSampleStudioOpen = false;
         *Cur().open = true;
         SpawnNode("Delay", "AudioEffects", -400.0f, 0.0f); // a patch with no nodes is refused on load
         if (Cur().open == &gDrumPanelOpen)
         {
            SpawnNode("Drum Sequencer", "Synths", 0.0f, 0.0f);
            SpawnNode("Drum Sequencer", "Synths", 0.0f, 300.0f);
         }
         if (Cur().open == &gMixerPanelOpen)
         {
            MixerPanelAddPage();
            MixerPanelAddPage();
         }
      }, 6);
      Until("strip drawn", [] { return P() != nullptr; }, 1);
      // Two pages through +, however many the panel starts with.
      for (int t = 0; t < 2; t++)
      {
         Until("seed check", [] { return P() != nullptr; }, 0);
         Click("+ (seed)", [](ImVec2& p) {
            const PagePicker::Probe* pr = P();
            if (pr == nullptr)
               return false;
            p = pr->entries.size() >= 2 ? ImVec2(-1.0f, -1.0f) : Mid(pr->addMn, pr->addMx);
            return true;
         });
         if (Cur().addItem != nullptr)
         {
            const std::string item = Cur().addItem;
            Click("add menu row", [item](ImVec2& p) {
               ImVec2 mn, mx;
               if (Count() >= 2 || !UiAudit::FindItem(item.c_str(), nullptr, 0, &mn, &mx))
               {
                  p = ImVec2(-1.0f, -1.0f); // nothing to add: click off everything
                  return true;
               }
               p = Mid(mn, mx);
               return true;
            });
         }
      }
      Expect("two pages to work on", [] { return Count() >= 2; });

      // a) The menu: open, seven rows in order.
      OpenMenu(0);
      Do("shot", [] {
         if (const char* dir = getenv("INFINITE_PAGEMENUSHOT"))
         {
            gShotNowPath = std::string(dir) + "/pagemenu_" + (Cur().strip + 2) + ".png";
            gShotNowRect[0] = gShotNowRect[1] = 0;
            gShotNowRect[2] = gShotNowRect[3] = 1 << 20;
         }
      }, 2);
      Do("read menu", [] {
         const PagePicker::Probe* p = P();
         std::vector<std::string> rows;
         if (p != nullptr)
            for (const auto& r : p->rows)
               rows.push_back(r.label);
         const std::vector<std::string> want = { "Rename", "Duplicate", "Colour >", "Move Left", "Move Right", "---", "Delete Page" };
         Check(std::string(Cur().name) + ": menu rows " + Join(rows), rows == want);
         const bool leftGrey = p != nullptr && p->rows.size() == 7 && !p->rows[3].enabled && p->rows[4].enabled;
         Check(std::string(Cur().name) + ": Move Left greyed (shown) on the first chip", leftGrey);
#ifdef __APPLE__
         const char* key = "Cmd+R";
#else
         const char* key = "Ctrl+R";
#endif
         Check(std::string(Cur().name) + ": Rename shows " + key + " on the current page",
               p != nullptr && !p->rows.empty() && (p->menuFor != p->current || p->rows[0].key == key));
      }, 1);
      Do("close menu", [] { ImGui::ClosePopupsExceptModals(); }, 2);
      Until("menu closed", [] { const PagePicker::Probe* p = P(); return p != nullptr && !p->menuOpen; }, 1);

      // Cmd+R over the strip starts a rename on the current page (Enter keeps the name).
      Until("pointer on the current chip", [] {
         const PagePicker::Probe* p = P();
         ImVec2 at;
         if (p == nullptr || !Chip(std::max(0, p->current))(at))
            return false;
         sMouse = at;
         return true;
      }, 3);
      Do("mod down", [] { ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true); }, 1);
      Key(ImGuiKey_R);
      Do("mod up", [] { ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false); }, 1);
      Expect("Cmd+R starts a rename", [] { const PagePicker::Probe* p = P(); return p != nullptr && p->renaming >= 0 && p->renaming == p->current; });
      Key(ImGuiKey_Enter);
      Until("rename ends", [] { const PagePicker::Probe* p = P(); return p != nullptr && p->renaming < 0; }, 2);

      // Piano Roll: the page colour set from the inspector undoes in one step.
      if (Cur().open == &gPianoRollOpen)
      {
         static unsigned int sColour = 0;
         static bool sChanged = false;
         Click("settings chip opens the inspector", [](ImVec2& p) { ImVec2 a, b; if (!UiAudit::FindItem("##pianoSettings", nullptr, 0, &a, &b)) return false; p = Mid(a, b); return true; });
         Do("colour before", [] { const PagePicker::Probe* p = P(); sColour = p != nullptr && p->current >= 0 ? p->entries[p->current].color : 0; }, 0);
         Click("inspector colour dot", [](ImVec2& p) { ImVec2 a, b; if (!UiAudit::FindItem("##pageColour", nullptr, 0, &a, &b)) return false; p = Mid(a, b); return true; });
         Click("picker square", [](ImVec2& p) { ImVec2 a, b; if (!UiAudit::FindItem("sv", nullptr, 0, &a, &b)) return false; p = ImVec2(a.x + (b.x - a.x) * 0.7f, a.y + (b.y - a.y) * 0.3f); return true; });
         Do("close picker", [] { ImGui::ClosePopupsExceptModals(); sMouse = ImVec2(-1.0f, -1.0f); }, 4);
         Expect("inspector colour changes the page", [] {
            const PagePicker::Probe* p = P();
            sChanged = p != nullptr && p->current >= 0 && p->entries[p->current].color != sColour;
            return sChanged;
         });
         Until("gesture ends", [] { return !gArrangeGestureOpen; }, 2);
         Do("undo", [] { if (sChanged) Undo(); }, 3); // only a real change: Undo would take back a page otherwise
         Expect("Undo inspector colour", [] { const PagePicker::Probe* p = P(); return sChanged && p != nullptr && p->current >= 0 && p->entries[p->current].color == sColour; });
         Click("settings chip closes the inspector", [](ImVec2& p) { ImVec2 a, b; if (!UiAudit::FindItem("##pianoSettings", nullptr, 0, &a, &b)) return false; p = Mid(a, b); return true; });
      }

      // b) Each row, then Undo / Redo.
      Rename(0, "PgA");
      Rename(1, "PgB");
      UndoRedo("rename", [] { auto n = Names(); return n.size() >= 2 && n[1] != "PgB"; }, [] { return NamesAre({ "PgA", "PgB" }); });

      OpenMenu(0);
      Until("hover Colour", [] { ImVec2 p; if (!Row("Colour >")(p)) return false; sMouse = p; return true; }, 4);
      Until("colour row opens", [] { const PagePicker::Probe* p = P(); return p != nullptr && p->colourOpen && p->swatchMn.size() == 8; }, 1);
      Do("to the swatch", [] {
         const PagePicker::Probe* p = P();
         // Across, then down: a straight line from the row to the third swatch can cross the next row and close the submenu.
         if (p != nullptr && p->swatchMn.size() == 8)
            sMouse = ImVec2(p->swatchMn[0].x + 2.0f, sMouse.y);
      }, 2);
      Click("third swatch", [](ImVec2& p) {
         const PagePicker::Probe* pr = P();
         if (pr == nullptr || pr->swatchMn.size() != 8)
            return false;
         p = Mid(pr->swatchMn[2], pr->swatchMx[2]);
         return true;
      });
      const unsigned int kYellow = 0xE8C547;
      Expect("Colour chip 0", [=] { const PagePicker::Probe* p = P(); return p != nullptr && !p->entries.empty() && p->entries[0].color == kYellow; });
      UndoRedo("colour", [] { const PagePicker::Probe* p = P(); return p != nullptr && !p->entries.empty() && p->entries[0].color == 0; },
               [=] { const PagePicker::Probe* p = P(); return p != nullptr && !p->entries.empty() && p->entries[0].color == kYellow; });

      OpenMenu(0);
      Click("Move Right row", Row("Move Right"));
      Expect("Move Right chip 0", [] { return NamesAre({ "PgB", "PgA" }); });
      UndoRedo("move right", [] { return NamesAre({ "PgA", "PgB" }); }, [] { return NamesAre({ "PgB", "PgA" }); });
      OpenMenu(1);
      Click("Move Left row", Row("Move Left"));
      Expect("Move Left chip 1", [] { return NamesAre({ "PgA", "PgB" }); });
      UndoRedo("move left", [] { return NamesAre({ "PgB", "PgA" }); }, [] { return NamesAre({ "PgA", "PgB" }); });
      // Leave the pages out of their first order, coloured, for the save below.
      OpenMenu(0);
      Click("Move Right row (for save)", Row("Move Right"));
      Expect("pages reordered for save", [] { return NamesAre({ "PgB", "PgA" }); });

      OpenMenu(0);
      Click("Duplicate row", Row("Duplicate"));
      Expect("Duplicate chip 0", [] { return Count() == 3; });
      if (Cur().undo)
      {
         Do("undo", [] { Undo(); }, 3);
         Expect("Undo duplicate", [] { return Count() == 2 && NamesAre({ "PgB", "PgA" }); });
      }
      // Delete the last chip; with Undo it comes back.
      static int sBefore = 0;
      Do("count before delete", [] { sBefore = Count(); }, 0);
      Click("open menu on last chip", [](ImVec2& p) { return Chip(std::max(0, Count() - 1))(p); }, 1);
      Until("menu opens on last chip", [] { const PagePicker::Probe* p = P(); return p != nullptr && p->menuOpen && p->menuFor == Count() - 1; });
      Click("Delete Page row", Row("Delete Page"));
      Expect("Delete Page", [] { return Count() == sBefore - 1; });
      if (Cur().undo)
      {
         Do("undo", [] { Undo(); }, 3);
         Expect("Undo delete", [] { return Count() == sBefore; });
      }

      // c) Save and load: order and colour come back.
      if (Cur().saves)
      {
         static std::vector<PagePicker::Entry> sSaved;
         Do("save", [] {
            const PagePicker::Probe* p = P();
            sSaved = p != nullptr ? p->entries : std::vector<PagePicker::Entry>();
            Check(std::string(Cur().name) + ": patch saves", SavePatchTo(sTmp));
         }, 2);
         Do("new patch", [] { NewPatch(); }, 3);
         Do("new patch clears", [] {
            const PagePicker::Probe* p = P();
            bool same = p != nullptr && p->entries.size() == sSaved.size();
            for (size_t i = 0; same && i < sSaved.size(); i++)
               same = p->entries[i].name == sSaved[i].name && p->entries[i].color == sSaved[i].color;
            Check(std::string(Cur().name) + ": New Patch clears the pages (now " + Join(Names()) + ")", !same);
         }, 1);
         Do("load", [] { Check(std::string(Cur().name) + ": patch loads", LoadPatchFrom(sTmp)); *Cur().open = true; }, 6);
         Expect("page order and colour survive save and load", [] {
            const PagePicker::Probe* p = P();
            if (p == nullptr || p->entries.size() != sSaved.size())
               return false;
            for (size_t i = 0; i < sSaved.size(); i++)
               if (p->entries[i].name != sSaved[i].name || p->entries[i].color != sSaved[i].color)
                  return false;
            return true;
         });
         Do("print pages", [] {
            auto fmt = [](const std::vector<PagePicker::Entry>& v) {
               std::string s;
               char b[32];
               for (const auto& e : v)
               {
                  std::snprintf(b, sizeof b, "#%06X", e.color);
                  s += (s.empty() ? "" : ", ") + e.name + b;
               }
               return "[" + s + "]";
            };
            const PagePicker::Probe* p = P();
            printf("    saved %s, loaded %s\n", fmt(sSaved).c_str(), p != nullptr ? fmt(p->entries).c_str() : "(no strip)");
         }, 1);
      }

      // Middle-click closes a page (a view action: the page's node stays).
      if (Cur().close)
      {
         Do("count before close", [] { sBefore = Count(); }, 0);
         Click("middle-click chip 0", Chip(0), 2);
         Expect("Middle-click Close", [] { return Count() == sBefore - 1; });
      }
      Do("panel done", [] { printf("  -- %s done\n", Cur().name); }, 1);
   }

   // Dock menus (fix groups A and F): a right-click on free space in each docked panel opens one menu with a
   // "Dock Position" submenu and a "Close <Panel>" row; a right-click on a control in the panel never opens it.
   struct DockCase
   {
      const char* name;
      const char* card; // the docked card's child window id
      bool* open;
      const char* close;          // the Close row; "A|B" when the label follows the panel's face
      const char* item = nullptr; // the control to right-click (its label); null: any control found by scanning
   };
   bool FindAny(const std::string& labels)
   {
      ImVec2 a, b;
      size_t from = 0;
      while (from <= labels.size())
      {
         const size_t bar = labels.find('|', from);
         const std::string one = labels.substr(from, bar == std::string::npos ? std::string::npos : bar - from);
         if (UiAudit::FindItem(one.c_str(), nullptr, 0, &a, &b))
            return true;
         if (bar == std::string::npos)
            break;
         from = bar + 1;
      }
      return false;
   }
   ImGuiWindow* CardWindow(const char* card)
   {
      ImGuiWindow* best = nullptr;
      for (ImGuiWindow* w : GImGui->Windows)
         if (w->WasActive && std::strstr(w->Name, card) != nullptr && (best == nullptr || std::strlen(w->Name) < std::strlen(best->Name)))
            best = w;
      return best;
   }
   bool OverCard(const char* card)
   {
      const ImGuiWindow* h = GImGui->HoveredWindow;
      return h != nullptr && std::strstr(h->Name, card) != nullptr;
   }
   bool DockMenuShown()
   {
      ImVec2 a, b;
      return UiAudit::FindItem("Dock Position", nullptr, 0, &a, &b);
   }
   // Walks points over the card (its header band first) until one is free space (`wantItem` false) or a control
   // (`wantItem` true), right-clicks it, and hands the result to `judge`; `judge` returns true when it is done.
   struct Scan
   {
      std::vector<ImVec2> pts;
      size_t i = 0;
      int sub = 0, wakeAt = 0, tries = 0;
   };
   void ScanClick(const DockCase& dc, bool wantItem, std::function<bool(Scan&)> judge, std::string what)
   {
      auto st = std::make_shared<Scan>();
      Until(what, [=] {
         const int f = ImGui::GetFrameCount();
         if (st->pts.empty())
         {
            const ImGuiWindow* w = CardWindow(dc.card);
            if (w == nullptr)
               return false;
            const ImVec2 o = w->Pos, sz = w->Size;
            ImVec2 a, b;
            if (wantItem && dc.item != nullptr)
            {
               if (!UiAudit::FindItem(dc.item, dc.card, 0, &a, &b))
                  return false;
               st->pts.push_back(Mid(a, b));
            }
            else
            {
               for (float y = 4.0f; y < std::min(40.0f, sz.y - 4.0f); y += 6.0f)
                  for (float x = 8.0f; x < sz.x - 8.0f; x += 18.0f)
                     st->pts.push_back(ImVec2(o.x + x, o.y + y));
               for (float y = 48.0f; y < sz.y - 8.0f; y += 36.0f)
                  for (float x = 12.0f; x < sz.x - 8.0f; x += 36.0f)
                     st->pts.push_back(ImVec2(o.x + x, o.y + y));
            }
         }
         if (f < st->wakeAt)
            return false;
         switch (st->sub)
         {
            case 0:
               if (st->i >= st->pts.size() || st->tries > 12)
               {
                  if (wantItem && st->tries == 0)
                     printf("  [skip] %s: %s (no control in the empty panel)\n", dc.name, what.c_str());
                  else
                     Check(std::string(dc.name) + ": " + what + " (no spot found)", false);
                  return true;
               }
               sMouse = st->pts[st->i];
               st->sub = 1;
               st->wakeAt = f + 2;
               return false;
            case 1:
            {
               const bool item = GImGui->HoveredId != 0 || GImGui->HoveredIdPreviousFrame != 0;
               if (OverCard(dc.card) && item == wantItem && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
               {
                  ImGui::GetIO().AddMouseButtonEvent(1, true);
                  st->sub = 2;
                  st->wakeAt = f + 1;
               }
               else
               {
                  if (dc.item != nullptr && wantItem)
                     printf("    %s: %s at (%.0f, %.0f) not taken: over %s, hovered id %08X\n", dc.name, dc.item, sMouse.x, sMouse.y,
                            GImGui->HoveredWindow != nullptr ? GImGui->HoveredWindow->Name : "(none)", GImGui->HoveredId);
                  st->i++;
                  st->sub = 0;
               }
               return false;
            }
            case 2:
               ImGui::GetIO().AddMouseButtonEvent(1, false);
               st->sub = 3;
               st->wakeAt = f + 4;
               return false;
            default:
            {
               const bool done = judge(*st);
               ImGui::ClosePopupsExceptModals();
               st->tries++;
               st->i += 3;
               st->sub = 0;
               st->wakeAt = f + 3;
               return done;
            }
         }
      }, 2, 4000);
   }
   void ScriptDock(const DockCase& dc)
   {
      bool* open = dc.open;
      Do(std::string(dc.name) + ": dock set up", [open] {
         NewPatch();
         gDrumPanelOpen = gMixerPanelOpen = gPianoRollOpen = gCurveEditorOpen = gFieldPatcherOpen = gPerfPanelOpen = false;
         gView2DOpen = gView3DOpen = gArrangePanelOpen = gSampleStudioOpen = gModMatrixOpen = gViewportPanelOpen = gTerminalOpen = false;
         *open = true;
         if (open == &gTerminalOpen)
            gTerminalFace = 1; // the tabs face, whatever the profile's face is
      }, 8);
      const std::string name = dc.name, close = dc.close;
      ScanClick(dc, false, [name, close](Scan&) {
         if (!DockMenuShown())
            return false; // this free spot is outside the panel's menu band: try another
         Check(name + ": free-space right-click opens Dock Position > | " + close, FindAny(close));
         return true;
      }, "dock menu on free space");
      const std::string on = dc.item != nullptr ? std::string("a ") + dc.item + " control" : "a control";
      ScanClick(dc, true, [name, on](Scan&) {
         Check(name + ": right-click on " + on + " opens no dock menu", !DockMenuShown());
         return true;
      }, "no dock menu over a control");
      Do(std::string(dc.name) + ": dock done", [open] { *open = false; sMouse = ImVec2(-1.0f, -1.0f); }, 2);
   }

   // The 2D View's More.. settings windows: each sized by its content and placed under its bar.
   std::vector<std::string> sMoreDone;
   void ScriptMore()
   {
      Do("2D set up", [] {
         NewPatch();
         gDrumPanelOpen = gMixerPanelOpen = gPianoRollOpen = gCurveEditorOpen = gFieldPatcherOpen = gPerfPanelOpen = false;
         gView2DOpen = true;
      }, 4);
      static int sState = 0;
      static std::string sOpenId;
      Until("2D: walk the tool states", [] {
         // Find the next tool state whose bar shows a More.. chip not yet checked.
         static int sSetAt = -1;
         if (sSetAt >= 0 && ImGui::GetFrameCount() < sSetAt + 4)
            return false;
         if (sSetAt >= 0)
         {
            for (auto& [id, pr] : View2DMoreProbes())
               if (pr.frame >= ImGui::GetFrameCount() - 2 && std::find(sMoreDone.begin(), sMoreDone.end(), id) == sMoreDone.end())
               {
                  sOpenId = id;
                  sMouse = Mid(pr.chipMn, pr.chipMx);
                  sSetAt = -1;
                  return true;
               }
         }
         for (; sState < View2DAuditStateCount(); sState++)
         {
            const std::string name = View2DAuditState(sState);
            if (name.rfind("tool ", 0) == 0)
            {
               sState++;
               sSetAt = ImGui::GetFrameCount();
               return false;
            }
         }
         sOpenId.clear();
         return true;
      }, 2);
      Do("2D: press", [] { if (!sOpenId.empty()) ImGui::GetIO().AddMouseButtonEvent(0, true); }, 1);
      Do("2D: release", [] { if (!sOpenId.empty()) ImGui::GetIO().AddMouseButtonEvent(0, false); }, 6);
      Do("2D: shot", [] {
         // INFINITE_PAGEMENUSHOT=dir: the whole window with this settings window open (after shots for review).
         if (const char* dir = getenv("INFINITE_PAGEMENUSHOT"); dir != nullptr && !sOpenId.empty())
         {
            std::string name = sOpenId;
            for (char& c : name)
               if (c == '#')
                  c = '_';
            gShotNowPath = std::string(dir) + "/more" + name + ".png";
            gShotNowRect[0] = gShotNowRect[1] = 0;
            gShotNowRect[2] = gShotNowRect[3] = 1 << 20;
         }
      }, 2);
      Do("2D: read", [] {
         if (sOpenId.empty())
            return;
         const View2DMoreProbe& pr = View2DMoreProbes()[sOpenId];
         const float pad = 2.0f * ImGui::GetStyle().WindowPadding.x;
         const ImGuiViewport* vp = ImGui::GetMainViewport();
         char buf[320];
         // Sized by its content (the shared adaptive form): as wide as it asked for, everything inside that width,
         // on screen, and below the bar it came from - or wholly above it when there is no room below - never over it.
         const bool fits = pr.open && std::fabs(pr.winW - pr.fitW) <= 1.0f && pr.contentW <= pr.winW - pad + 1.0f;
         const bool onScreen = pr.winPos.x >= vp->WorkPos.x - 1.0f && pr.winPos.x + pr.winW <= vp->WorkPos.x + vp->WorkSize.x + 1.0f;
         const bool clear = pr.winPos.y >= pr.barBottom - 0.5f || (pr.winH > 0.0f && pr.winPos.y + pr.winH <= pr.chipMn.y + 0.5f);
         std::snprintf(buf, sizeof buf, "2D More.. %s fits its content clear of the bar (window %.0f, asked %.0f, content %.0f, top %.0f, height %.0f, bar %.0f)",
                       sOpenId.c_str(), pr.winW, pr.fitW, pr.contentW, pr.winPos.y, pr.winH, pr.barBottom);
         Check(buf, fits && onScreen && clear);
         sMoreDone.push_back(sOpenId);
      }, 1);
      Do("2D: close", [] { SettingsWindow::CloseAll(); }, 2);
   }
}

void RunPageMenuTest(int frameId, GLFWwindow* window)
{
   static bool sBuilt = false;
   ImGuiIO& io = ImGui::GetIO();
   if (!sBuilt)
   {
      if (frameId < 4)
         return;
      sBuilt = true;
      io.ConfigInputTrickleEventQueue = false;
      GImGui->TestEngineHookItems = true;
      const char* tmp = getenv("TMPDIR");
      sTmp = std::string(tmp != nullptr ? tmp : "/tmp") + "/infinite_pagemenu.inf";
      sCases = {
         { "Drums", "##drumPage", &gDrumPanelOpen, true, false, true, nullptr },
         { "Mixer", "##mixerPage", &gMixerPanelOpen, true, false, true, nullptr },
         { "Piano Roll", "##pianoPage", &gPianoRollOpen, true, false, true, nullptr },
         { "Curve", "##cePages", &gCurveEditorOpen, true, true, true, nullptr },
         { "Field Patcher", "##fpPages", &gFieldPatcherOpen, false, true, false, "Empty page" },
         { "Performance", "##perfPages", &gPerfPanelOpen, true, false, true, nullptr },
      };
      if (const char* only = getenv("INFINITE_PAGEMENUONLY"))
      {
         std::vector<PanelCase> keep;
         for (const auto& c : sCases)
            if (std::string(only).find(c.name) != std::string::npos)
               keep.push_back(c);
         sCases = keep;
      }
      for (int k = 0; k < (int)sCases.size(); k++)
         ScriptPanel(k);
      if (getenv("INFINITE_PAGEMENUONLY") == nullptr)
         for (int i = 0; i < 3; i++)
            ScriptMore();
      const char* only = getenv("INFINITE_PAGEMENUONLY");
      if (only == nullptr || std::string(only).find("Dock") != std::string::npos)
      {
         static const DockCase kDocks[] = {
            { "Mixer", "##mixerpanelcontent", &gMixerPanelOpen, "Close Mixer" },
            { "Mod Matrix", "##modmatrixpanelcontent", &gModMatrixOpen, "Close Mod Matrix" },
            { "Viewport", "##viewportpanelcontent", &gViewportPanelOpen, "Close Viewport" },
            { "Sample Studio", "##studiopanelcontent", &gSampleStudioOpen, "Close Sample Studio" },
            { "Terminal", "##terminalcontent", &gTerminalOpen, "Close Terminal|Close Chat", "##tab" },
            { "2D View", "##view2dcontent", &gView2DOpen, "Close 2D View" },
            { "3D View", "##view3dcontent", &gView3DOpen, "Close 3D View" },
            { "Timeline", "##arrangepanelinnercontent", &gArrangePanelOpen, "Close Timeline" },
         };
         for (const DockCase& dc : kDocks)
            ScriptDock(dc);
      }
      sNextFrame = frameId;
   }

   // The pointer is ours every frame (the real cursor would win otherwise).
   GImGui->TestEngineHookItems = true;
   io.AddMousePosEvent(sMouse.x, sMouse.y);
   if (sMouse.x >= 0.0f)
      glfwSetCursorPos(window, (double)(sMouse.x * ImGui_ImplGlfw_GetPointScale()), (double)(sMouse.y * ImGui_ImplGlfw_GetPointScale()));

   if (sAt >= sSteps.size())
   {
      if (sAt == sSteps.size())
      {
         printf("PAGEMENUTEST %s\n", sOk ? "OK" : "FAIL");
         fflush(stdout);
         sAt++;
         glfwSetWindowShouldClose(window, GLFW_TRUE);
      }
      return;
   }
   if (frameId < sNextFrame)
      return;
   Step& st = sSteps[sAt];
   if (sStepFrom < 0)
      sStepFrom = frameId;
   if (st.fn())
   {
      sAt++;
      sNextFrame = frameId + st.wait;
      sStepFrom = -1;
      return;
   }
   if (frameId - sStepFrom > st.timeout)
   {
      const bool expect = st.what.rfind("EXPECT|", 0) == 0;
      const std::string what = expect ? st.what.substr(7) : st.what;
      Check(std::string(sPanel >= 0 && sPanel < (int)sCases.size() ? sCases[sPanel].name : "?") + ": " + what + " (timed out; pages " + Join(Names()) + ")",
            false);
      sAt++;
      sNextFrame = frameId + 1;
      sStepFrom = -1;
   }
}

// Panels after a restart (INFINITE_PANELRESTARTTEST=write, then =read with the same HOME). Runs without
// INFINITE_EXITAFTER, so both runs use the real workspace file and the real save-on-change path: the write run never
// calls the save itself.
void RunPanelRestartTest(int frameId, GLFWwindow* window)
{
   const char* mode = getenv("INFINITE_PANELRESTARTTEST");
   static int sStage = 0;
   static double sAt = 0.0;
   static bool sOk = true;
   const auto check = [](const char* what, bool ok) {
      printf("PANELRESTARTTEST %s: %s\n", ok ? "pass" : "FAIL", what);
      sOk = sOk && ok;
   };
   const auto finish = [&] {
      printf("PANELRESTARTTEST %s %s\n", mode, sOk ? "OK" : "FAIL");
      fflush(stdout);
      sStage = 99;
      glfwSetWindowShouldClose(window, GLFW_TRUE);
   };
   if (frameId < 6 || sStage == 99)
      return;
   const double now = ImGui::GetTime();
   const auto about = [](float a, float b) { return std::fabs(a - b) < 1.0f; };
   if (std::string(mode) == "read")
   {
      check("the Timeline comes back open at its height", gArrangePanelOpen && about(gArrangePanelHeight, 260.0f));
      check("the Session comes back open at its height", gSessionPanelOpen && about(gSessionPanelHeight, 220.0f));
      check("a panel changed on its own comes back", gCurveEditorOpen && about(gCurveEditorHeight, 230.0f));
      finish();
      return;
   }
   if (sStage == 0)
   {
      gArrangePanelOpen = true;
      gArrangePanelHeight = 260.0f;
      gSessionPanelOpen = true;
      gSessionPanelHeight = 220.0f;
      sAt = now;
      sStage = 1;
   }
   else if (sStage == 1 && now - sAt > 3.0)
   {
      // Nothing but this panel changes now: it has to be noticed by itself.
      gCurveEditorOpen = true;
      gCurveEditorHeight = 230.0f;
      sAt = now;
      sStage = 2;
   }
   else if (sStage == 2 && now - sAt > 3.0)
      finish();
}

// Panel controls (INFINITE_PANELCONTROLTEST), through real mouse events.
//  Code editor windows: the text under an open editor changes (undo, a preset, the agent); Apply must keep the
//  node's new text, never write the editor's old copy back, and long code is not cut.
//  Mixer panel: one undo step per edit, none for a click that changes nothing; Alt-click S clears every solo and
//  one undo brings them back.
bool SampleStudioTestSlicedTake();
size_t SampleStudioTestUndoDepth();

void RunPanelControlTest(int frameId, GLFWwindow* window)
{
   static FormulaNode* sNode = nullptr;
   static std::string sOld, sNew;
   static int sMixer = -1;
   static size_t sDepth = 0;
   static bool sBuilt = false;
   ImGuiIO& io = ImGui::GetIO();
   const auto find = [](const char* label, const char* win) {
      return [label, win](ImVec2& p) {
         ImVec2 a, b;
         if (!UiAudit::FindItem(label, win, 0, &a, &b))
            return false;
         p = Mid(a, b);
         return true;
      };
   };
   const auto mixer = []() -> MixerNode* {
      GraphNode* gn = FindNodeByIndex(sMixer);
      return gn != nullptr ? static_cast<MixerNode*>(gn->node.get()) : nullptr;
   };
   if (!sBuilt)
   {
      if (frameId < 4)
         return;
      sBuilt = true;
      io.ConfigInputTrickleEventQueue = false;
      NewPatch();
      GraphNode* gn = SpawnNode("Formula", "Source", 40.0f, 40.0f);
      sNode = gn != nullptr ? static_cast<FormulaNode*>(gn->node.get()) : nullptr;
      Check("a Formula node spawns", sNode != nullptr);
      if (sNode == nullptr)
         return;
      sOld = sNode->formula;
      // Longer than the 8 KB the editor used to hold.
      sNew = sOld + "\n//" + std::string(12000, 'x') + "\n";
      gFormulaEditor = sNode;
      gFormulaEditorOpen = true;
      sNextFrame = frameId + 6;
      Do("change the code under the editor", [] { sNode->formula = sNew; }, 4);
      Click("Apply", find("Apply", "Formula editor"));
      Do("read", [] {
         Check("Apply keeps the code the node changed to", sNode->formula == sNew);
         Check("code past 8 KB survives Apply", sNode->formula.size() == sNew.size());
         gFormulaEditorOpen = false;
      });

      Do("mixer: build", [] {
         NewPatch();
         const int a = SpawnNode("Delay", "AudioEffects", 0.0f, 0.0f)->index;
         sMixer = SpawnNode("Mixer", "Utility", 300.0f, 0.0f)->index;
         std::string err;
         ConnectNodes(a, 0, sMixer, 0, err);
         gMixerPanelOpen = true;
         gMixerPanelDock = 0;
         gMixerPanelHeight = 520.0f;
      }, 10);
      Do("mixer: depth", [] { sDepth = gUndoStack.size(); });
      Click("mixer: click the fader", find("##fader", "##mixerpanel"));
      Do("mixer: read click", [] { Check("a click on a fader that moves nothing adds no undo step", gUndoStack.size() == sDepth); }, 30);
      Click("mixer: solo", find("##s", "##mixerpanel"));
      Do("mixer: read solo", [mixer] {
         Check("S solos the strip, one undo step", mixer()->solo[0] && gUndoStack.size() == sDepth + 1);
         sDepth = gUndoStack.size();
         ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, true);
      }, 3);
      Click("mixer: Alt-click solo", find("##s", "##mixerpanel"));
      Do("mixer: read Alt-click", [mixer] {
         ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, false);
         Check("Alt-click S clears the solos, one undo step", !mixer()->solo[0] && gUndoStack.size() == sDepth + 1);
         Undo();
      }, 5);
      Do("mixer: read undo", [mixer] { Check("undo brings the solo back", mixer() != nullptr && mixer()->solo[0]); });

      // Clip Settings: typing a name is one edit, so one undo step, not one per key.
      static uint64_t sClip = 0;
      Do("clip: build", [] {
         NewPatch();
         gMixerPanelOpen = false;
         const uint64_t lane = Arrange::AddLane(gArrange, Arrange::kLaneAudio);
         Arrange::Clip c;
         c.length = Arrange::kPPQ * 4;
         c.name = "one";
         Arrange::PlaceOverwrite(gArrange, lane, c, &sClip);
         gArrangePanelOpen = true;
      }, 10);
      // A frame or more after the panel first draws the new patch, which drops any selection.
      Do("clip: select", [] {
         gArrangeSel = { sClip };
         gArrangeSelAnchor = sClip;
         gArrangeClipSettingsPanelOpen = true;
         gArrangeSettingsPanelTarget = sClip;
      }, 15);
      Click("clip: click the name", find("##clipinspname", "##arrangeclipsettings_child"));
      // One key a frame, as a hand types.
      Do("clip: type t", [] { sDepth = gUndoStack.size(); ImGui::GetIO().AddInputCharactersUTF8("t"); }, 3);
      Do("clip: type w", [] { ImGui::GetIO().AddInputCharactersUTF8("w"); }, 3);
      Do("clip: type o", [] { ImGui::GetIO().AddInputCharactersUTF8("o"); }, 3);
      Do("clip: Enter", [] { ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true); }, 3);
      Do("clip: read", [] {
         ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
         const Arrange::Clip* c = Arrange::FindClip(gArrange, sClip);
         Check("typing a clip name changes it", c != nullptr && c->name != "one");
         Check("typing a clip name is one undo step", gUndoStack.size() == sDepth + 1);
         Undo();
      }, 5);
      Do("clip: read undo", [] {
         const Arrange::Clip* c = Arrange::FindClip(gArrange, sClip);
         Check("one undo brings the old clip name back", c != nullptr && c->name == "one");
      });

      // Node knobs and sliders: a click that moves nothing adds no undo step, and a click that jumps a slider is
      // one step that undo takes back.
      static int sDelay = -1, sProj = -1;
      static float sWas = 0.0f;
      const auto onCanvas = [](const char* label, float along) {
         return [label, along](ImVec2& p) {
            ImVec2 a, b;
            if (!UiAudit::FindItem(label, "", 0, &a, &b))
               return false;
            ed::EditorContext* prev = ed::GetCurrentEditor(); // the frame may be using it
            ed::SetCurrentEditor(gEditor);
            p = ed::CanvasToScreen(ImVec2(a.x + (b.x - a.x) * along, (a.y + b.y) * 0.5f));
            ed::SetCurrentEditor(prev);
            return true;
         };
      };
      static const auto width = []() -> float {
         GraphNode* gn = FindNodeByIndex(sProj); // Undo rebuilds the graph, so look it up each time
         return gn != nullptr ? static_cast<ProjectionNode*>(gn->node.get())->width : -1.0f;
      };
      Do("canvas: build", [] {
         NewPatch();
         gMixerPanelOpen = gSampleStudioOpen = gArrangePanelOpen = false;
         sDelay = SpawnNode("Delay", "AudioEffects", 40.0f, 40.0f)->index;
         GraphNode* gn = SpawnNode("Projection", "Utility", 420.0f, 40.0f);
         sProj = gn != nullptr ? gn->index : -1;
         if (gn != nullptr)
         {
            static_cast<ProjectionNode*>(gn->node.get())->matchInput = false; // shows the width and height sliders
            gn->showParams = true;
         }
         Check("the canvas nodes spawn", sDelay >= 0 && sProj >= 0);
      }, 30);
      Do("canvas: depth", [] { sDepth = gUndoStack.size(); });
      Click("canvas: click a knob", onCanvas("feedback", 0.5f));
      Do("canvas: read knob", [] { Check("a click on a knob adds no undo step", gUndoStack.size() == sDepth); }, 30);
      Do("canvas: depth 2", [] { sDepth = gUndoStack.size(); sWas = width(); });
      Click("canvas: click the slider track", onCanvas("##as_width", 0.85f));
      Do("canvas: read slider", [] {
         Check("a click on the track moves the slider", width() != sWas);
         Check("and is one undo step", gUndoStack.size() == sDepth + 1);
         Undo();
      }, 10);
      Do("canvas: read slider undo", [] { Check("undo brings the old value back", std::fabs(width() - sWas) < 0.5f); });

      // A module's text field: typing a word is one undo step, not one per key.
      static const auto textOf = []() -> std::string {
         for (GraphNode& gn : gNodes)
            if (gn.typeName == "Text")
               return static_cast<TextNode*>(gn.node.get())->text;
         return "?";
      };
      static std::string sText;
      Do("text: build", [] {
         NewPatch();
         GraphNode* gn = SpawnNode("Text", "Source", 40.0f, 40.0f);
         if (gn != nullptr)
            gn->showParams = true;
         Check("a Text node spawns", gn != nullptr);
      }, 20);
      Click("text: click the field", onCanvas("##text", 0.5f));
      Do("text: type a", [] { sDepth = gUndoStack.size(); sText = textOf(); ImGui::GetIO().AddInputCharactersUTF8("a"); }, 3);
      Do("text: type b", [] { ImGui::GetIO().AddInputCharactersUTF8("b"); }, 3);
      Do("text: type c", [] { ImGui::GetIO().AddInputCharactersUTF8("c"); }, 3);
      Do("text: Enter", [] { ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true); }, 3);
      Do("text: read", [] {
         ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
         Check("typing changes the text", textOf() != sText);
         Check("typing a word in a text field is one undo step", gUndoStack.size() == sDepth + 1);
         Undo();
      }, 10);
      Do("text: read undo", [] { Check("one undo brings the old text back", textOf() == sText); });

      // X deletes selected cables on the canvas, never while the Performance Matrix has the keys.
      static size_t sLinks = 0;
      static int sLink = -1;
      Do("perf: build", [] {
         NewPatch();
         const int a = SpawnNode("Delay", "AudioEffects", 40.0f, 40.0f)->index;
         const int b = SpawnNode("Delay", "AudioEffects", 440.0f, 40.0f)->index;
         std::string err;
         ConnectNodes(a, 0, b, 0, err);
         gPerfPanelOpen = true;
         gPerfPanelDock = 0;
         gPerfEditMode = true;
      }, 20);
      // The panel claims the keys on a click, as a hand does it.
      Click("perf: click the panel", [](ImVec2& p) {
         if (gPerfPanelRectMax.x <= gPerfPanelRectMin.x)
            return false;
         p = ImVec2((gPerfPanelRectMin.x + gPerfPanelRectMax.x) * 0.5f, gPerfPanelRectMax.y - 8.0f);
         return true;
      });
      Do("perf: select the cable", [] {
         sLinks = gLinks.size();
         Check("a cable is patched", sLinks > 0);
         sLink = sLinks > 0 ? gLinks.front().id : -1;
         ed::EditorContext* prev = ed::GetCurrentEditor();
         ed::SetCurrentEditor(gEditor);
         ed::SelectLink(ed::LinkId(sLink));
         ed::SetCurrentEditor(prev);
      }, 10);
      Do("perf: X", [] { ImGui::GetIO().AddKeyEvent(ImGuiKey_X, true); }, 3);
      Do("perf: X up", [] { ImGui::GetIO().AddKeyEvent(ImGuiKey_X, false); }, 10);
      Do("perf: read", [] {
         Check("X leaves the cable while the Performance Matrix has the keys", gLinks.size() == sLinks);
         gPerfPanelOpen = false;
         gPerfEditMode = false;
      }, 10);

      // Sample Studio: the same for a slice name, against the Studio's own undo.
      Do("studio: open", [] {
         NewPatch();
         gArrangePanelOpen = false;
         gArrangeClipSettingsPanelOpen = false;
         gSampleStudioOpen = true;
         gSampleStudioDock = 0;
         gSampleStudioHeight = 600.0f;
      }, 10);
      sSteps.push_back({ "studio: cut a take", [] { return SampleStudioTestSlicedTake(); }, 15, 600 });
      Click("studio: click the slice name", find("##sliceName", ""));
      Do("studio: type t", [] { sDepth = SampleStudioTestUndoDepth(); ImGui::GetIO().AddInputCharactersUTF8("t"); }, 3);
      Do("studio: type w", [] { ImGui::GetIO().AddInputCharactersUTF8("w"); }, 3);
      Do("studio: type o", [] { ImGui::GetIO().AddInputCharactersUTF8("o"); }, 3);
      Do("studio: Enter", [] { ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true); }, 3);
      Do("studio: read", [] {
         ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
         Check("typing a slice name is one undo step", SampleStudioTestUndoDepth() == sDepth + 1);
      });
   }

   GImGui->TestEngineHookItems = true;
   io.AddMousePosEvent(sMouse.x, sMouse.y);
   if (sMouse.x >= 0.0f)
      glfwSetCursorPos(window, (double)(sMouse.x * ImGui_ImplGlfw_GetPointScale()), (double)(sMouse.y * ImGui_ImplGlfw_GetPointScale()));

   if (sAt >= sSteps.size())
   {
      if (sAt == sSteps.size())
      {
         printf("PANELCONTROLTEST %s\n", sOk && sAt > 0 ? "OK" : "FAIL");
         fflush(stdout);
         sAt++;
         glfwSetWindowShouldClose(window, GLFW_TRUE);
      }
      return;
   }
   if (frameId < sNextFrame)
      return;
   Step& st = sSteps[sAt];
   if (sStepFrom < 0)
      sStepFrom = frameId;
   const bool done = st.fn();
   if (!done && frameId - sStepFrom <= st.timeout)
      return;
   if (!done)
      Check(st.what + " (timed out)", false);
   sAt++;
   sNextFrame = frameId + (done ? st.wait : 1);
   sStepFrom = -1;
}
#else
void RunPanelRestartTest(int, GLFWwindow*)
{
   printf("PANELRESTARTTEST SKIP (needs the ImGui test engine hooks)\n");
}

void RunPanelControlTest(int, GLFWwindow*)
{
   printf("PANELCONTROLTEST SKIP (needs the ImGui test engine hooks)\n");
}
void RunPageMenuTest(int, GLFWwindow*)
{
   printf("PAGEMENUTEST SKIP (dev-only: needs a Debug build; the ImGui test engine is compiled out of release)\n");
}
#endif
}
