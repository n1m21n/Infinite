// Which mouse button pans a node canvas (src/app/ui/CanvasMouse.h), without a window.
//   g++ -std=c++17 -I src tests/platform/canvas_mouse_test.cpp -o canvas_mouse_test && ./canvas_mouse_test

#include "app/ui/CanvasMouse.h"
#include "app/ui/CanvasZoom.h"

#include <cmath>

#include <cstdio>
#include <initializer_list>

using namespace CanvasMouse;

static int gFailures = 0;
#define CHECK(cond)                                                              \
   do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++gFailures; } } while (0)

int main()
{
   // Mouse (Windows, Linux): left never pans, middle pans for as long as it is held, right pans.
   {
      State s;
      Input in;
      CHECK(NavigateButton(s, in, false) == kRight);                 // idle: right pans, as before
      in.leftPressedOnEmpty = true; in.leftDown = true;
      CHECK(NavigateButton(s, in, false) == kRight);                 // left press on empty canvas: box select, no pan
      in.leftPressedOnEmpty = false;
      CHECK(NavigateButton(s, in, false) == kRight);                 // left held
      in.leftDown = false;
      CHECK(NavigateButton(s, in, false) == kRight);
      in.middlePressedOnCanvas = true; in.middleDown = true;
      CHECK(NavigateButton(s, in, false) == kMiddle);                // middle press: middle pans
      in.middlePressedOnCanvas = false;
      CHECK(NavigateButton(s, in, false) == kMiddle);                // still held through the drag
      in.middleDown = false;
      CHECK(NavigateButton(s, in, false) == kRight);                 // released: back to right
      in.middlePressedOnCanvas = false; in.middleDown = true;        // middle held from a press that began on a floating window
      CHECK(NavigateButton(s, in, false) == kRight);
   }
   // Mac trackpad: exactly the old behaviour. A left press on empty canvas pans until it is released; no middle pan.
   {
      State s;
      Input in;
      CHECK(NavigateButton(s, in, true) == kRight);
      in.leftPressedOnEmpty = true; in.leftDown = true;
      CHECK(NavigateButton(s, in, true) == kLeft);
      in.leftPressedOnEmpty = false;
      CHECK(NavigateButton(s, in, true) == kLeft);
      in.leftDown = false;
      CHECK(NavigateButton(s, in, true) == kRight);
      in.leftDown = true;                                            // held on a node (the press did not start on empty canvas)
      CHECK(NavigateButton(s, in, true) == kRight);
      in.leftDown = false;
      in.middlePressedOnCanvas = true; in.middleDown = true;
      CHECK(NavigateButton(s, in, true) == kRight);
   }
   // Ctrl + middle drag zooms on every platform and never pans, for as long as the middle button is held.
   for (bool leftPans : { false, true })
   {
      State s;
      Input in;
      in.middlePressedOnCanvas = true; in.middleDown = true; in.ctrlHeld = true;
      CHECK(NavigateButton(s, in, leftPans) == kRight);
      CHECK(s.zoomMiddle && !s.panMiddle);
      in.middlePressedOnCanvas = false; in.ctrlHeld = false;            // Ctrl let go mid-drag: still zooming
      CHECK(NavigateButton(s, in, leftPans) == kRight);
      CHECK(s.zoomMiddle);
      in.middleDown = false;
      NavigateButton(s, in, leftPans);
      CHECK(!s.zoomMiddle);
   }
   // Zoom about a point: the canvas point under the pivot stays put.
   {
      using namespace CanvasZoom;
      View v; v.scrollX = 40.0f; v.scrollY = -25.0f; v.zoom = 0.8f;
      const float px = 300.0f, py = 120.0f;
      const float cx = (px + v.scrollX) / v.zoom, cy = (py + v.scrollY) / v.zoom;   // canvas point under the pivot
      const View in = Step(v, px, py, 1, 1.25f, 0.1f, 8.0f);
      CHECK(std::fabs(in.zoom - 1.0f) < 1e-5f);
      CHECK(std::fabs(cx * in.zoom - in.scrollX - px) < 1e-3f);
      CHECK(std::fabs(cy * in.zoom - in.scrollY - py) < 1e-3f);
      const View back = Step(in, px, py, -1, 1.25f, 0.1f, 8.0f);
      CHECK(std::fabs(back.zoom - v.zoom) < 1e-5f);
      CHECK(std::fabs(back.scrollX - v.scrollX) < 1e-3f && std::fabs(back.scrollY - v.scrollY) < 1e-3f);
      CHECK(Step(v, px, py, 50, 1.25f, 0.1f, 8.0f).zoom == 8.0f);      // clamped
      CHECK(Step(v, px, py, -50, 1.25f, 0.1f, 8.0f).zoom == 0.1f);
      const View up = Drag(v, px, py, 0.0f, -100.0f, 0.007f, 0.1f, 8.0f);   // dragging up zooms in
      const View right = Drag(v, px, py, 100.0f, 0.0f, 0.007f, 0.1f, 8.0f); // dragging right zooms in the same
      const View down = Drag(v, px, py, 0.0f, 100.0f, 0.007f, 0.1f, 8.0f);
      CHECK(up.zoom > v.zoom && std::fabs(up.zoom - right.zoom) < 1e-5f && down.zoom < v.zoom);
      CHECK(std::fabs(cx * up.zoom - up.scrollX - px) < 1e-3f);
   }
   if (gFailures == 0)
      std::printf("canvas_mouse_test: OK\n");
   return gFailures == 0 ? 0 : 1;
}
