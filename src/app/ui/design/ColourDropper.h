// ColourDropper: the colour picker's eyedropper. One pick at a time, owned by the picker that started it (an ImGui id).
//
// System mode: where the OS has a screen sampler (macOS NSColorSampler, Windows' own cover and loupe in PlatformWin,
// the Linux desktop portal's PickColor) the pick goes there, so any pixel on any screen can be picked.
// Window mode: the fallback, and the only mode in headless runs. The pointer becomes a loupe over Infinite's own
// window; the app underneath sees no pointer, click or Esc until the pick ends. Pixels come straight from the frame
// as rendered (read back before the loupe is drawn), so canvases, viewports, node previews and chrome all pick.
//
// A picked colour is handed back through Take(), inside the picker's own frame, so the caller's change and undo
// handling sees an ordinary edit. Esc or a right click cancels in either mode.
#pragma once
#include "imgui.h"

namespace ColourDropper
{
   // Starts a pick for `owner`. A pick already running for another owner is cancelled first.
   void Begin(ImGuiID owner);
   void Cancel();
   bool Active();
   bool ActiveFor(ImGuiID owner);
   // True once, with `rgb` set, when a pick for `owner` has finished with a colour.
   bool Take(ImGuiID owner, float* rgb);

   // Frame hooks: around ImGui::NewFrame (input filtering, the loupe) and just before ImGui::Render (cursor).
   void BeforeNewFrame();
   void AfterNewFrame();
   void BeforeRender();

   // Tests: false keeps every pick in window mode (headless runs always are). Default true.
   void SetSystemSampler(bool on);
   // Tests: the screen rect of the last eyedropper button drawn (x, y, w, h).
   void NoteButtonRect(ImVec2 min, ImVec2 max);
   ImVec4 ButtonRect();
}
