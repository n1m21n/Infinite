// Scroll and right click for people who only have a trackpad or a pen.
//
// Infinite zooms and scrolls with the wheel. A laptop trackpad with broken scrolling, or a pen tablet, has no
// wheel. This rewrites the raw input queue once a frame, before ImGui reads it, so every panel gets ordinary wheel
// input without knowing where it came from:
//
//   Alt + right drag   is the scroll wheel. Drag up is wheel up (zoom in, scroll up), drag right is wheel right.
//                      The pointer stays where the drag began, so the zoom centres there. Ctrl and Shift pass
//                      through, so Ctrl+wheel and Shift+wheel gestures still work. Alt is held back from the
//                      app for the length of the drag. Alt + right click with no movement is still a right click.
//   Menu key, or Shift+F10   is a right click at the pointer, which opens whatever context menu is under it.
//                      This one is always on: it costs nothing and needs no setting.
//
// Every middle-button drag already has another way in (right drag or W A S D pans the canvas, Alt + left drag
// orbits the 3D View, the Hand tool pans the editors), and Alt + left drag already means something in the Piano
// Roll and the Curve Editor, so the middle button is not emulated.
//
// The Alt + right drag is off until the person turns on Settings > Canvas & Workspace > Pen & trackpad, because
// some window managers keep Alt+drag for themselves.
//
// Pure logic, no ImGui: the glue in StageFramePump.cpp turns ImGui's queued events into Event and back, so the
// gestures are checked on their own (tests/platform/pointer_emulation_test.cpp).
#pragma once

#include <cmath>
#include <vector>

namespace PointerEmulation
{
   enum class Type { Pos, Button, Wheel, Key, Other };

   constexpr int kLeft = 0, kRight = 1, kMiddle = 2;

   struct Event
   {
      Type type = Type::Other;
      int src = -1;               // index of the queued event this passes through unchanged; -1 when made here
      float x = 0.0f, y = 0.0f;   // Pos
      int button = 0;             // Button
      bool down = false;          // Button, Key
      float wheelX = 0.0f, wheelY = 0.0f;   // Wheel
      int key = 0;                // Key
   };

   // The key codes the glue passes in (ImGuiKey values in the app, anything distinct in the test).
   struct Keys
   {
      int alt[3] = { 0, 0, 0 };     // left Alt, right Alt, the Alt modifier
      int shift[3] = { 0, 0, 0 };   // left Shift, right Shift, the Shift modifier
      int menu = 0;
      int f10 = 0;
   };

   struct Config
   {
      bool emulate = false;        // Alt + right drag scrolls; the menu key works either way
      float pxPerNotch = 24.0f;    // drag distance for one wheel notch
      float clickSlop = 4.0f;      // an Alt + right press that moves less than this is a right click
   };

   // One modifier family (Alt or Shift): which of its keys are physically down, and whether the app has been told
   // they are up for the length of a gesture.
   struct ModGroup
   {
      bool held[3] = { false, false, false };
      bool masked = false;
      bool Any() const { return held[0] || held[1] || held[2]; }
   };

   enum class Mode { None, Wheel, MenuKey, ShiftF10 };

   struct State
   {
      ModGroup alt, shift;
      Mode mode = Mode::None;
      bool posValid = false;
      float curX = 0.0f, curY = 0.0f;       // the real pointer
      float pressX = 0.0f, pressY = 0.0f;   // where a wheel drag began (the pointer the app sees meanwhile)
      float accX = 0.0f, accY = 0.0f;       // drag distance not yet sent as a notch
      int axis = 0;                         // 0 undecided, 1 horizontal, 2 vertical
      bool moved = false;
   };

   namespace detail
   {
      inline int IndexIn(const int (&codes)[3], int key)
      {
         for (int i = 0; i < 3; ++i)
            if (codes[i] != 0 && codes[i] == key)
               return i;
         return -1;
      }

      inline Event KeyEv(int key, bool down)
      {
         Event e; e.type = Type::Key; e.key = key; e.down = down; return e;
      }
      inline Event ButtonEv(int button, bool down)
      {
         Event e; e.type = Type::Button; e.button = button; e.down = down; return e;
      }
      inline Event PosEv(float x, float y)
      {
         Event e; e.type = Type::Pos; e.x = x; e.y = y; return e;
      }
      inline Event WheelEv(float wx, float wy)
      {
         Event e; e.type = Type::Wheel; e.wheelX = wx; e.wheelY = wy; return e;
      }

      // Tell the app the family's held keys went up (the modifier last, the way a release arrives).
      inline void Mask(ModGroup& g, const int (&codes)[3], std::vector<Event>& out)
      {
         if (g.masked)
            return;
         g.masked = true;
         for (int i = 0; i < 3; ++i)
            if (g.held[i] && codes[i] != 0)
               out.push_back(KeyEv(codes[i], false));
      }

      // Give the app back whichever of the family's keys are still down (the modifier first).
      inline void Unmask(ModGroup& g, const int (&codes)[3], std::vector<Event>& out)
      {
         if (!g.masked)
            return;
         g.masked = false;
         for (int i = 2; i >= 0; --i)
            if (g.held[i] && codes[i] != 0)
               out.push_back(KeyEv(codes[i], true));
      }
   }

   // Rewrite one batch of new events. Events this does not touch keep their `src` so the glue copies them as they
   // were (text, focus, and anything outside a gesture).
   inline void Process(State& s, const Config& cfg, const Keys& k, const std::vector<Event>& in, std::vector<Event>& out)
   {
      using namespace detail;
      for (const Event& e : in)
      {
         switch (e.type)
         {
            case Type::Key:
            {
               const int ai = IndexIn(k.alt, e.key);
               const int si = IndexIn(k.shift, e.key);
               if (ai >= 0)
               {
                  s.alt.held[ai] = e.down;
                  if (!s.alt.masked)
                     out.push_back(e);
                  break;
               }
               if (si >= 0)
               {
                  s.shift.held[si] = e.down;
                  if (!s.shift.masked)
                     out.push_back(e);
                  break;
               }
               if (k.menu != 0 && e.key == k.menu)
               {
                  if (e.down && s.mode == Mode::None)
                  {
                     s.mode = Mode::MenuKey;
                     out.push_back(ButtonEv(kRight, true));
                  }
                  else if (!e.down && s.mode == Mode::MenuKey)
                  {
                     s.mode = Mode::None;
                     out.push_back(ButtonEv(kRight, false));
                  }
                  break;   // the key itself never reaches the app
               }
               if (k.f10 != 0 && e.key == k.f10)
               {
                  if (e.down && s.mode == Mode::None && s.shift.Any())
                  {
                     s.mode = Mode::ShiftF10;
                     Mask(s.shift, k.shift, out);   // a plain right click, not a Shift+right click
                     out.push_back(ButtonEv(kRight, true));
                     break;
                  }
                  if (!e.down && s.mode == Mode::ShiftF10)
                  {
                     s.mode = Mode::None;
                     out.push_back(ButtonEv(kRight, false));
                     Unmask(s.shift, k.shift, out);
                     break;
                  }
                  out.push_back(e);
                  break;
               }
               out.push_back(e);
               break;
            }

            case Type::Pos:
            {
               const float dx = s.posValid ? e.x - s.curX : 0.0f;
               const float dy = s.posValid ? e.y - s.curY : 0.0f;
               s.curX = e.x; s.curY = e.y; s.posValid = true;
               if (s.mode != Mode::Wheel)
               {
                  out.push_back(e);
                  break;
               }
               // A wheel drag: the app's pointer stays at the press; the motion becomes notches.
               s.accX += dx; s.accY += dy;
               if (s.axis == 0)
               {
                  const float mx = std::fabs(s.curX - s.pressX), my = std::fabs(s.curY - s.pressY);
                  if (mx >= cfg.clickSlop || my >= cfg.clickSlop)
                  {
                     s.moved = true;
                     s.axis = (mx > my) ? 1 : 2;
                  }
               }
               const float step = cfg.pxPerNotch > 1.0f ? cfg.pxPerNotch : 1.0f;
               if (s.axis == 1)
               {
                  s.accY = 0.0f;
                  while (std::fabs(s.accX) >= step)
                  {
                     const float dir = s.accX > 0.0f ? 1.0f : -1.0f;
                     out.push_back(WheelEv(-dir, 0.0f));   // drag right is wheel right (negative WheelX in ImGui)
                     s.accX -= dir * step;
                  }
               }
               else if (s.axis == 2)
               {
                  s.accX = 0.0f;
                  while (std::fabs(s.accY) >= step)
                  {
                     const float dir = s.accY > 0.0f ? 1.0f : -1.0f;
                     out.push_back(WheelEv(0.0f, -dir));   // drag up (negative y) is wheel up
                     s.accY -= dir * step;
                  }
               }
               break;
            }

            case Type::Button:
            {
               if (e.down && s.mode == Mode::None && cfg.emulate && s.alt.Any() && e.button == kRight)
               {
                  Mask(s.alt, k.alt, out);
                  s.mode = Mode::Wheel;
                  s.pressX = s.curX; s.pressY = s.curY;
                  s.accX = s.accY = 0.0f;
                  s.axis = 0;
                  s.moved = false;
                  break;
               }
               if (!e.down && s.mode == Mode::Wheel && e.button == kRight)
               {
                  s.mode = Mode::None;
                  if (!s.moved)
                  {
                     out.push_back(ButtonEv(kRight, true));   // Alt + right click, still a right click
                     out.push_back(ButtonEv(kRight, false));
                  }
                  else if (s.posValid)
                  {
                     out.push_back(PosEv(s.curX, s.curY));   // hand the real pointer back
                  }
                  Unmask(s.alt, k.alt, out);
                  break;
               }
               out.push_back(e);
               break;
            }

            default:
               out.push_back(e);
               break;
         }
      }
   }
}
