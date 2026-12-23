// Which mouse button pans a node canvas.
//
// imgui-node-editor has one navigate button, so the canvas flips it per gesture from the press that began it.
//
//   Mac (trackpad):   a left drag that starts on empty canvas pans, as it always has; Shift drags a selection box.
//   Windows / Linux:  a mouse has three buttons, so each does one job. Left drag on empty canvas draws a selection
//                     box (Shift or Ctrl adds to the selection), middle drag pans from anywhere, right drag pans too.
//   Every platform:   Ctrl + middle drag zooms (ui/CanvasZoom.h), for a mouse with no wheel or a pen tablet whose
//                     barrel button sends the middle button. It never pans while it zooms.
//
// Pure logic, no ImGui, so the table of gestures is checked on its own (tests/platform/canvas_mouse_test.cpp).
#pragma once

namespace CanvasMouse
{
#ifdef __APPLE__
   constexpr bool kLeftDragPans = true;
#else
   constexpr bool kLeftDragPans = false;
#endif

   // ImGui mouse button indices the node editor takes for NavigateButtonIndex.
   constexpr int kLeft = 0, kRight = 1, kMiddle = 2;

   struct State
   {
      bool panLeft = false;     // a left press began on empty canvas and is still held
      bool panMiddle = false;   // a middle press began over the canvas and is still held
      bool zoomMiddle = false;  // a Ctrl + middle press began over the canvas and is still held
   };

   struct Input
   {
      bool leftPressedOnEmpty = false;   // the left button went down this frame on empty canvas, no Shift/Ctrl held
      bool leftDown = false;
      bool middlePressedOnCanvas = false;   // the middle button went down this frame over the canvas (not a floating window)
      bool middleDown = false;
      bool ctrlHeld = false;   // the physical Ctrl key, read at the middle press
   };

   // The button the node editor should navigate with this frame. `leftDragPans` is kLeftDragPans in the app; the
   // check passes both values so every platform's table is covered on one machine.
   inline int NavigateButton(State& s, const Input& in, bool leftDragPans)
   {
      // Ctrl + middle drag zooms on every platform; while it is held nothing pans (right only pans when it is down).
      if (in.middlePressedOnCanvas && in.ctrlHeld)
         s.zoomMiddle = true;
      if (!in.middleDown)
         s.zoomMiddle = false;
      if (s.zoomMiddle)
      {
         s.panLeft = false;
         s.panMiddle = false;
         return kRight;
      }
      if (leftDragPans)
      {
         if (in.leftPressedOnEmpty)
            s.panLeft = true;
         if (!in.leftDown)
            s.panLeft = false;
         s.panMiddle = false;
         return s.panLeft ? kLeft : kRight;
      }
      s.panLeft = false;
      if (in.middlePressedOnCanvas)
         s.panMiddle = true;
      if (!in.middleDown)
         s.panMiddle = false;
      return s.panMiddle ? kMiddle : kRight;
   }
}
