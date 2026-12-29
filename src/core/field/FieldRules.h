#pragma once

#include <algorithm>
#include <cmath>

// What Field's operators and functions do where plain arithmetic has no answer. One copy for every place that works a
// kernel out on the processor (numbers, sound, points, graph kernels), and the text of the same rules for the graphics
// card, so that a line means the same number as a sound, a pixel and a point (docs/research/one-meaning).
//
//   x / 0, mod(x, 0)               0
//   sqrt(x), x < 0                 0
//   log(x), x < 1e-9               log(1e-9)
//   pow(x, p), x < 0, p not whole  0
//   pow(0, p), p < 0               0, as 1 / 0
//   exp and pow, too big           held at kMost, so that single precision never meets infinity
//   atan2(0, 0)                    0, and a zero has no sign
//   clamp(x, lo, hi), lo > hi      hi
//   normalize of nothing           nothing
//   mod(x, m)                      the sign of x, as C's fmod
//
// The number place (expressions on a control) says so with an error instead, where it always has.
namespace Field::Rule
{
   constexpr double kLeast = 1e-9;
   constexpr double kMostPower = 80.0;       // e^80 is 5.5e34; single precision ends at 3.4e38
   constexpr double kMost = 5.5406223843935098e34;

   template <typename T> inline T Plain(T x) { return x == T(0) ? T(0) : x; }   // no minus zero
   template <typename T> inline T Div(T a, T b) { return b != T(0) ? a / b : T(0); }
   template <typename T> inline T Mod(T a, T b) { return b != T(0) ? std::fmod(a, b) : T(0); }
   template <typename T> inline T Sqrt(T x) { return x > T(0) ? std::sqrt(x) : T(0); }
   template <typename T> inline T Log(T x) { return std::log(x > T(kLeast) ? x : T(kLeast)); }
   template <typename T> inline T Exp(T x) { return std::exp(x < T(kMostPower) ? x : T(kMostPower)); }
   template <typename T> inline bool NoPower(T x, T p) { return (x == T(0) && p < T(0)) || (x < T(0) && p != std::floor(p)); }
   template <typename T> inline T Pow(T x, T p)
   {
      if (NoPower(x, p))
         return T(0);
      const T r = std::pow(x, p);
      return r > T(kMost) ? T(kMost) : r < -T(kMost) ? -T(kMost) : r;
   }
   template <typename T> inline T Atan2(T y, T x) { return std::atan2(Plain(y), Plain(x)); }
   template <typename T> inline T Clamp(T x, T lo, T hi) { return std::min(std::max(x, lo), hi); }
   template <typename T> inline T Round(T x) { return std::floor(x + T(0.5)); }
   template <typename T> inline T Sign(T x) { return x > T(0) ? T(1) : x < T(0) ? T(-1) : T(0); }
   template <typename T> inline T Step(T edge, T x) { return x < edge ? T(0) : T(1); }
   template <typename T> inline T SmoothStep(T e0, T e1, T x)
   {
      if (e0 == e1)
         return Step(e0, x);
      const T u = Clamp((x - e0) / (e1 - e0), T(0), T(1));
      return u * u * (T(3) - T(2) * u);
   }

   // The rules a shader needs on top of its own functions, for one number. FIELD_RULES_VEC writes the vector ones.
   constexpr const char* kGlsl =
      "float fld_div(float a, float b) { return b != 0.0 ? a / b : 0.0; }\n"
      "float fld_mod(float x, float y) { return y != 0.0 ? x - y * trunc(x / y) : 0.0; }\n"
      "float fld_sqrt(float x) { return sqrt(max(x, 0.0)); }\n"
      "float fld_log(float x) { return log(max(x, 1e-9)); }\n"
      "float fld_exp(float x) { return exp(min(x, 80.0)); }\n"
      "float fld_pow(float b, float e) {\n"
      "   if (b > 0.0) return min(pow(b, e), 5.54e34);\n"
      "   if (b == 0.0) return e == 0.0 ? 1.0 : 0.0;\n"
      "   if (e != trunc(e)) return 0.0;\n"
      "   float r = min(pow(-b, e), 5.54e34);\n"
      "   return e - 2.0 * trunc(e / 2.0) == 0.0 ? r : -r;\n"
      "}\n"
      "float fld_atan2(float y, float x) { return y == 0.0 ? (x < 0.0 ? 3.14159265 : 0.0) : atan(y, x); }\n"
      "float fld_normalize(float x) { return sign(x); }\n";
}
