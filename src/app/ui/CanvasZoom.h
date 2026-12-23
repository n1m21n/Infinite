// Zooming a node canvas about a point, for the keys (+ and -) and for Ctrl + middle-drag.
//
// The node editor draws a canvas point c at  screen = canvasTopLeft + c * zoom - scroll , so keeping the point
// under `pivot` still while the zoom changes is one line of algebra. The wheel keeps the editor's own smooth zoom;
// these two gestures set the view directly (ed::SetViewZoom / ed::SetViewScroll before ed::Begin).
//
// Pure logic, no ImGui, so it is checked on its own (tests/platform/canvas_mouse_test.cpp).
#pragma once

#include <cmath>

namespace CanvasZoom
{
   struct View
   {
      float scrollX = 0.0f, scrollY = 0.0f;
      float zoom = 1.0f;
   };

   inline float Clamp(float z, float minZoom, float maxZoom)
   {
      return z < minZoom ? minZoom : (z > maxZoom ? maxZoom : z);
   }

   // The view at `newZoom` that keeps the canvas point under (pivotX, pivotY) where it is. The pivot is measured
   // from the canvas's top-left corner, in screen pixels.
   inline View About(const View& v, float pivotX, float pivotY, float newZoom)
   {
      View out = v;
      if (v.zoom <= 0.0f || newZoom <= 0.0f)
         return out;
      const float k = newZoom / v.zoom;
      out.zoom = newZoom;
      out.scrollX = (pivotX + v.scrollX) * k - pivotX;
      out.scrollY = (pivotY + v.scrollY) * k - pivotY;
      return out;
   }

   // Key steps: +1 per zoom-in press, -1 per zoom-out press, `stepFactor` per step (1.25 = 25% closer).
   inline View Step(const View& v, float pivotX, float pivotY, int steps, float stepFactor, float minZoom, float maxZoom)
   {
      const float z = Clamp(v.zoom * std::pow(stepFactor, static_cast<float>(steps)), minZoom, maxZoom);
      return About(v, pivotX, pivotY, z);
   }

   // A drag measured from where it began: right or up zooms in, left or down zooms out, so a pen or a mouse can
   // use whichever direction feels natural. `perPixel` is the log-zoom per pixel (0.007 doubles in about 100 px).
   inline View Drag(const View& start, float pivotX, float pivotY, float dx, float dy, float perPixel, float minZoom,
                    float maxZoom)
   {
      const float z = Clamp(start.zoom * std::exp((dx - dy) * perPixel), minZoom, maxZoom);
      return About(start, pivotX, pivotY, z);
   }
}
