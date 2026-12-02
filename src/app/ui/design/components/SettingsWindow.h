// SettingsWindow: every setting of one thing (an adjustment, an effect, a layer style, a tool) in a small floating
// window, opened from that thing's gear. A card or bar keeps its one or two everyday controls; the rest live here.
// It is a floating window like the app's others: it stays open while you work on the canvas, moves by its title,
// and closes with its own close button, Esc while it has focus, or the gear again. One window per key; open state is
// kept for the session. Any panel can use it (the 2D View's Look cards and tool bars today).
#pragma once
#include <algorithm>
#include <map>
#include <string>
#include "app/AppShared.h"
#include "app/ui/design/Tokens.gen.h"
#include "app/ui/design/UiDensity.h"
#include "app/ui/design/components/FloatingWindow.h"
#include "app/ui/design/components/PanelKit.h"

namespace SettingsWindow
{
   inline std::map<std::string, bool>& Opens()
   {
      static std::map<std::string, bool> m;
      return m;
   }
   inline bool IsOpen(const std::string& key)
   {
      const auto it = Opens().find(key);
      return it != Opens().end() && it->second;
   }
   inline void Toggle(const std::string& key)
   {
      bool& o = Opens()[key];
      o = !o;
   }
   inline void Close(const std::string& key) { Opens().erase(key); }
   inline void CloseAll() { Opens().clear(); }

   // Frames after opening in which the window may still move up to fit (its height is fitted over the first frames).
   constexpr int kSettleFrames = 3;

   // The compact strip (tokens.json "compact"): the width a settings form uses outside a window (a popover's rows).
   inline float Width() { return UiDensity::kPopoverW; }

   // Per window: what its body measured last frame (PanelKit's adaptive form), and whether the user has sized it.
   struct Fit
   {
      float wantW = 0.0f;     // content width its grids and rows asked for
      float cell = 0.0f;      // its widest cell
      bool user = false;      // resized by hand: keep that size, columns follow it
      bool scrollY = false;   // taller than the screen allows: the scrollbar takes width
      int frame = -10;        // last frame it was drawn (a gap = opened again: fit again)
      ImVec2 pos{ 0, 0 }, size{ 0, 0 };   // its rect last frame (self-tests)
      float fitW = 0.0f, contentW = 0.0f; // the width it was given and the widest thing in it (self-tests)
   };
   inline std::map<std::string, Fit>& Fits()
   {
      static std::map<std::string, Fit> m;
      return m;
   }

   // Draws the window for `key` while it is open. `title` is shown in its title bar. `at` is where it first appears,
   // as the top-right corner (it opens to the left of the panel it came from); later it stays where it was moved.
   // Returns whether the body ran.
   //
   // `anchorTop` (>= 0) is the top edge of the bar chip it opens from, and `at.y` is just below that chip: the window
   // then never covers the chip. It opens below when it fits there, otherwise wholly above, and when neither side is
   // tall enough it takes the taller one and scrolls.
   // The window is sized by its content, never by a constant: the body's grids (PanelKit's adaptive form) and rows
   // report what they need, and the window takes that width and its content's height (capped, then it scrolls).
   // Dragging its edge makes the size the user's: the grids then pick their columns from the new width. One body
   // per key per frame: a bar drawn twice (the 2D bar's overflow strip) still shows one window.
   template <class F> bool Draw(const std::string& key, const char* title, ImVec2 at, F&& body, float anchorTop = -1.0f)
   {
      const auto it = Opens().find(key);
      if (it == Opens().end() || !it->second)
         return false;
      Fit& s = Fits()[key];
      const int frame = ImGui::GetFrameCount();
      if (s.frame == frame)
         return false;
      if (s.frame < frame - 1)
         s.user = false;   // opened again: it fits its content again
      s.frame = frame;
      bool open = true;
      const ImGuiViewport* vp = ImGui::GetMainViewport();
      const ImGuiStyle& st = ImGui::GetStyle();
      // wantW is a right edge inside the window (it already holds the left padding): add the right padding only.
      const float padR = st.WindowPadding.x + (s.scrollY ? st.ScrollbarSize : 0.0f);
      const float padX = st.WindowPadding.x + padR;
      const char* titleEnd = ImGui::FindRenderedTextEnd(title);
      const float titleW = ImGui::CalcTextSize(title, titleEnd).x + ImGui::GetFrameHeight() + 2.0f * st.FramePadding.x + st.ItemInnerSpacing.x;
      const float fitW = std::min(vp->WorkSize.x, std::max(std::max(s.wantW, st.WindowPadding.x + tok::floating_content_min_w) + padR, titleW + 2.0f * st.WindowPadding.x));
      const float minW = std::min(fitW, std::max(titleW + 2.0f * st.WindowPadding.x, std::max(s.cell, tok::floating_cell_min_w) + padX));
      FloatingWindow::Spec spec;
      spec.center = false;
      spec.pos = ImVec2(std::max(vp->WorkPos.x + fitW, at.x), at.y);
      spec.pivot = ImVec2(1.0f, 0.0f);
      spec.placeCond = ImGuiCond_Appearing;
      spec.minSize = ImVec2(minW, tok::window_min_h);
      spec.maxSize = ImVec2(vp->WorkSize.x, vp->WorkSize.y * tok::floating_max_h);
      spec.flags = ImGuiWindowFlags_NoSavedSettings;
      const float below = vp->WorkPos.y + vp->WorkSize.y - at.y;
      const float above = anchorTop - tok::space_1 - vp->WorkPos.y;
      if (anchorTop >= 0.0f && !s.user)
         spec.maxSize.y = std::min(spec.maxSize.y, std::max(spec.minSize.y, std::max(below, above)));
      if (!s.user)
         ImGui::SetNextWindowSize(ImVec2(fitW, 0.0f), ImGuiCond_Always);   // 0 tall: its content's height
      spec.pad = false;   // the compact strip: the body sizes itself from the style's own window padding
      const std::string id = std::string(title) + "###setwin" + key;
      bool ran = false;
      if (FloatingWindow::Begin(id.c_str(), &open, spec))
      {
         // It opens at the header's height, so a card low on the screen (the 2D View docked at the bottom) would put
         // its last rows off the screen. Until the fitted height settles, it moves up to stay whole (never above the
         // work area); after that it stays where it is, or where it was dragged.
         static std::map<std::string, int> settle;
         int& left = settle[key];
         if (ImGui::IsWindowAppearing())
            left = kSettleFrames;
         if (left > 0)
         {
            left--;
            const float bottom = vp->WorkPos.y + vp->WorkSize.y;
            const ImVec2 p = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
            if (anchorTop >= 0.0f)
            {
               const float y = sz.y <= below || below >= above ? at.y : anchorTop - tok::space_1 - sz.y;
               ImGui::SetWindowPos(ImVec2(p.x, std::max(vp->WorkPos.y, y)));
            }
            else if (p.y + sz.y > bottom)
               ImGui::SetWindowPos(ImVec2(p.x, std::max(vp->WorkPos.y, bottom - sz.y)));
         }
         ImGuiWindow* w = ImGui::GetCurrentWindow();
         const ImGuiID act = ImGui::GetActiveID();
         if (act != 0)
         {
            for (int c = 0; c < 4; c++)
               if (act == ImGui::GetWindowResizeCornerID(w, c))
                  s.user = true;
            for (ImGuiDir d : { ImGuiDir_Left, ImGuiDir_Right, ImGuiDir_Up, ImGuiDir_Down })
               if (act == ImGui::GetWindowResizeBorderID(w, d))
                  s.user = true;
         }
         s.scrollY = w->ScrollbarY;
         const PanelKit::FitState keep = PanelKit::Fit();
         PanelKit::Fit() = PanelKit::FitState{ true, w->ID, s.cell, 0.0f, 0.0f, 0 };
         body();
         if (PanelKit::Fit().cellNow > 0.0f)
            s.cell = PanelKit::Fit().cellNow;
         s.wantW = PanelKit::Fit().wantW;
         PanelKit::Fit() = keep;
         s.pos = w->Pos;
         s.size = w->Size;
         s.fitW = fitW;
         s.contentW = w->ContentSizeIdeal.x;
         ran = true;
      }
      FloatingWindow::End();
      if (!open)
         Opens()[key] = false;
      return ran;
   }
}
