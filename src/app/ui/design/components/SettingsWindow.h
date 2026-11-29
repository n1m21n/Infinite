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

   // The window's content width: the compact strip (tokens.json "compact").
   inline float Width() { return UiDensity::kPopoverW; }
   // `cols` strips side by side, one control gap apart (a long form laid out as a grid).
   inline float Width(int cols) { return UiDensity::kPopoverW * (float)cols + tok::space_1 * (float)(cols - 1); }

   // Draws the window for `key` while it is open. `title` is shown in its title bar. `at` is where it first appears,
   // as the top-right corner (it opens to the left of the panel it came from); later it stays where it was moved.
   // Returns whether the body ran.
   template <class F> bool Draw(const std::string& key, const char* title, ImVec2 at, F&& body, int cols = 1)
   {
      const auto it = Opens().find(key);
      if (it == Opens().end() || !it->second)
         return false;
      bool open = true;
      const ImGuiViewport* vp = ImGui::GetMainViewport();
      const float w = Width(std::max(1, cols));
      FloatingWindow::Spec spec;
      spec.center = false;
      spec.pos = ImVec2(std::max(vp->WorkPos.x + w, at.x), at.y);
      spec.pivot = ImVec2(1.0f, 0.0f);
      spec.placeCond = ImGuiCond_Appearing;
      // Resizes both ways like every floating window. The main Settings window's rule holds inside: controls keep one
      // fixed width whatever the window does (the body's rows are sized from Width(), never from the window), so a
      // wider window leaves room on the right instead of stretching rows. It opens at the strip's width and its
      // content's height (0 = fit once), then keeps whatever size it is dragged to (a long list scrolls).
      spec.minSize = ImVec2(w, tok::window_min_h);
      spec.maxSize = ImVec2(vp->WorkSize.x, vp->WorkSize.y);
      spec.flags = ImGuiWindowFlags_NoSavedSettings;
      ImGui::SetNextWindowSize(ImVec2(w, 0.0f), ImGuiCond_Appearing);
      spec.pad = false;   // the compact strip: MoreRows sizes its column from the style's own window padding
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
            if (p.y + sz.y > bottom)
               ImGui::SetWindowPos(ImVec2(p.x, std::max(vp->WorkPos.y, bottom - sz.y)));
         }
         body();
         ran = true;
      }
      FloatingWindow::End();
      if (!open)
         Opens()[key] = false;
      return ran;
   }
}
