// Scroll wheel and right click from a trackpad or pen (src/app/ui/PointerEmulation.h), without a window.
//   g++ -std=c++17 -I src tests/platform/pointer_emulation_test.cpp -o pe_test && ./pe_test

#include "app/ui/PointerEmulation.h"

#include <cstdio>
#include <vector>

using namespace PointerEmulation;

static int gFailures = 0;
#define CHECK(cond)                                                              \
   do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++gFailures; } } while (0)

// Distinct codes standing in for ImGuiKey values.
enum { kAltL = 10, kAltR = 11, kModAlt = 12, kShiftL = 20, kShiftR = 21, kModShift = 22, kMenu = 30, kF10 = 31, kA = 40 };

static Keys MakeKeys()
{
   Keys k;
   k.alt[0] = kAltL; k.alt[1] = kAltR; k.alt[2] = kModAlt;
   k.shift[0] = kShiftL; k.shift[1] = kShiftR; k.shift[2] = kModShift;
   k.menu = kMenu; k.f10 = kF10;
   return k;
}

static Event Key(int key, bool down) { Event e; e.type = Type::Key; e.key = key; e.down = down; e.src = 1; return e; }
static Event Btn(int b, bool down) { Event e; e.type = Type::Button; e.button = b; e.down = down; e.src = 1; return e; }
static Event Pos(float x, float y) { Event e; e.type = Type::Pos; e.x = x; e.y = y; e.src = 1; return e; }
static Event Text() { Event e; e.type = Type::Other; e.src = 7; return e; }

static std::vector<Event> Run(State& s, const Config& c, std::vector<Event> in)
{
   std::vector<Event> out;
   Process(s, c, MakeKeys(), in, out);
   return out;
}

static int Count(const std::vector<Event>& v, Type t) { int n = 0; for (auto& e : v) n += e.type == t; return n; }
static float WheelY(const std::vector<Event>& v) { float w = 0; for (auto& e : v) if (e.type == Type::Wheel) w += e.wheelY; return w; }
static float WheelX(const std::vector<Event>& v) { float w = 0; for (auto& e : v) if (e.type == Type::Wheel) w += e.wheelX; return w; }
static bool HasButton(const std::vector<Event>& v, int b, bool down) { for (auto& e : v) if (e.type == Type::Button && e.button == b && e.down == down) return true; return false; }
static bool HasKey(const std::vector<Event>& v, int k, bool down) { for (auto& e : v) if (e.type == Type::Key && e.key == k && e.down == down) return true; return false; }

int main()
{
   Config on; on.emulate = true;
   Config off; off.emulate = false;

   // Off: Alt + left stays Alt + left, everything passes through untouched.
   {
      State s;
      auto out = Run(s, off, { Pos(100, 100), Key(kModAlt, true), Key(kAltL, true), Btn(kLeft, true), Pos(120, 120), Btn(kLeft, false), Text() });
      CHECK(out.size() == 7);
      for (auto& e : out) CHECK(e.src >= 0);
      CHECK(!HasButton(out, kMiddle, true));
   }

   // Alt + left drag stays an Alt + left drag (the Piano Roll's Generate range, the Curve Editor's snap bypass).
   {
      State s;
      auto out = Run(s, on, { Pos(100, 100), Key(kModAlt, true), Key(kAltL, true), Btn(kLeft, true), Pos(130, 140), Btn(kLeft, false) });
      CHECK(out.size() == 6);
      for (auto& e : out) CHECK(e.src >= 0);
      CHECK(!HasButton(out, kMiddle, true));
   }

   // Alt released mid wheel drag: nothing to give back.
   {
      State s;
      Run(s, on, { Pos(0, 0), Key(kModAlt, true), Key(kAltL, true), Btn(kRight, true) });
      auto out = Run(s, on, { Key(kAltL, false), Key(kModAlt, false) });
      CHECK(out.empty());                             // the app already saw Alt go up
      out = Run(s, on, { Pos(0, -30), Btn(kRight, false) });
      CHECK(WheelY(out) == 1.0f);
      CHECK(!HasKey(out, kModAlt, true));
   }

   // Plain left click (no Alt) is untouched even with emulation on.
   {
      State s;
      auto out = Run(s, on, { Pos(5, 5), Btn(kLeft, true), Btn(kLeft, false) });
      CHECK(HasButton(out, kLeft, true) && HasButton(out, kLeft, false));
      CHECK(!HasButton(out, kMiddle, true));
   }

   // Alt + right drag up is wheel up, one notch per 24 px, the pointer held at the press.
   {
      State s;
      Run(s, on, { Pos(200, 300), Key(kModAlt, true), Key(kAltL, true) });
      auto out = Run(s, on, { Btn(kRight, true) });
      CHECK(!HasButton(out, kRight, true));           // no context menu yet
      out = Run(s, on, { Pos(201, 290), Pos(202, 276), Pos(202, 252) });
      CHECK(Count(out, Type::Pos) == 0);              // the app's pointer stays put
      CHECK(WheelY(out) == 2.0f);                     // 48 px up = two notches up
      CHECK(WheelX(out) == 0.0f);
      out = Run(s, on, { Pos(202, 300) });
      CHECK(WheelY(out) == -2.0f);                    // back down
      out = Run(s, on, { Btn(kRight, false) });
      CHECK(!HasButton(out, kRight, true));           // a drag, not a click
      CHECK(Count(out, Type::Pos) == 1);              // the real pointer is handed back
      CHECK(HasKey(out, kModAlt, true));
   }

   // Alt + right drag sideways is horizontal wheel; drag right is wheel right (negative WheelX).
   {
      State s;
      Run(s, on, { Pos(0, 0), Key(kModAlt, true), Btn(kRight, true) });
      auto out = Run(s, on, { Pos(30, 2), Pos(50, 3) });
      CHECK(WheelX(out) == -2.0f);
      CHECK(WheelY(out) == 0.0f);
      Run(s, on, { Btn(kRight, false) });
   }

   // Alt + right click with no movement is still a right click.
   {
      State s;
      Run(s, on, { Pos(10, 10), Key(kModAlt, true) });
      Run(s, on, { Btn(kRight, true) });
      auto out = Run(s, on, { Pos(11, 11), Btn(kRight, false) });
      CHECK(HasButton(out, kRight, true) && HasButton(out, kRight, false));
      CHECK(Count(out, Type::Wheel) == 0);
   }

   // Menu key is a right click at the pointer, with emulation off too; the key itself is not passed on.
   {
      State s;
      auto out = Run(s, off, { Key(kMenu, true) });
      CHECK(HasButton(out, kRight, true));
      CHECK(!HasKey(out, kMenu, true));
      out = Run(s, off, { Key(kMenu, false) });
      CHECK(HasButton(out, kRight, false));
   }

   // Shift + F10 is a right click without Shift; plain F10 passes through.
   {
      State s;
      Run(s, off, { Key(kModShift, true), Key(kShiftL, true) });
      auto out = Run(s, off, { Key(kF10, true) });
      CHECK(HasKey(out, kShiftL, false) && HasKey(out, kModShift, false));
      CHECK(HasButton(out, kRight, true));
      out = Run(s, off, { Key(kF10, false) });
      CHECK(HasButton(out, kRight, false));
      CHECK(HasKey(out, kModShift, true));
      Run(s, off, { Key(kShiftL, false), Key(kModShift, false) });
      out = Run(s, off, { Key(kF10, true), Key(kF10, false) });
      CHECK(HasKey(out, kF10, true) && HasKey(out, kF10, false));
      CHECK(!HasButton(out, kRight, true));
   }

   // Ordinary keys and other events are passed through with their source index.
   {
      State s;
      auto out = Run(s, on, { Key(kA, true), Text(), Key(kA, false) });
      CHECK(out.size() == 3 && out[1].src == 7);
   }

   if (gFailures == 0)
      std::printf("pointer emulation: all checks passed\n");
   return gFailures == 0 ? 0 : 1;
}
