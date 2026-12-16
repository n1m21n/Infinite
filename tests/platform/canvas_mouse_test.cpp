// Which mouse button pans a node canvas (src/app/ui/CanvasMouse.h), without a window.
//   g++ -std=c++17 -I src tests/platform/canvas_mouse_test.cpp -o canvas_mouse_test && ./canvas_mouse_test

#include "app/ui/CanvasMouse.h"

#include <cstdio>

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
   if (gFailures == 0)
      std::printf("canvas_mouse_test: OK\n");
   return gFailures == 0 ? 0 : 1;
}
