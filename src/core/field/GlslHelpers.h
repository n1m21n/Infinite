#pragma once

#include "FieldRules.h"
#include <string>
#include <utility>

namespace Field
{
   // kFieldHelperPrelude is emitted into every generated shader.
   // Matches Expression.cpp semantics rather than GLSL defaults.
   constexpr const char* kFieldHelperPrelude =
      "// ---- helper prelude (always emitted) ----\n"
      "float fld_clamp(float x, float a, float b) { return min(max(x, a), b); }\n"
      "vec2  fld_clamp(vec2 x, vec2 a, vec2 b) { return min(max(x, a), b); }\n"
      "vec3  fld_clamp(vec3 x, vec3 a, vec3 b) { return min(max(x, a), b); }\n"
      "vec4  fld_clamp(vec4 x, vec4 a, vec4 b) { return min(max(x, a), b); }\n"
      "float fld_lerp(float a, float b, float t) { return a + (b - a) * t; }\n"
      "vec2  fld_lerp(vec2 a, vec2 b, vec2 t) { return a + (b - a) * t; }\n"
      "vec3  fld_lerp(vec3 a, vec3 b, vec3 t) { return a + (b - a) * t; }\n"
      "vec4  fld_lerp(vec4 a, vec4 b, vec4 t) { return a + (b - a) * t; }\n"
      "float fld_smoothstep(float e0, float e1, float x) {\n"
      "   if (e0 == e1) return (x < e0) ? 0.0 : 1.0;\n"
      "   float u = fld_clamp((x - e0) / (e1 - e0), 0.0, 1.0);\n"
      "   return u * u * (3.0 - 2.0 * u);\n"
      "}\n"
      "vec2 fld_smoothstep(vec2 e0, vec2 e1, vec2 x) {\n"
      "   vec2 u = fld_clamp((x - e0) / mix(e1 - e0, vec2(1.0), equal(e0, e1)), vec2(0.0), vec2(1.0));\n"
      "   vec2 h = u * u * (vec2(3.0) - vec2(2.0) * u);\n"
      "   return mix(h, mix(vec2(1.0), vec2(0.0), lessThan(x, e0)), equal(e0, e1));\n"
      "}\n"
      "vec3 fld_smoothstep(vec3 e0, vec3 e1, vec3 x) {\n"
      "   vec3 u = fld_clamp((x - e0) / mix(e1 - e0, vec3(1.0), equal(e0, e1)), vec3(0.0), vec3(1.0));\n"
      "   vec3 h = u * u * (vec3(3.0) - vec3(2.0) * u);\n"
      "   return mix(h, mix(vec3(1.0), vec3(0.0), lessThan(x, e0)), equal(e0, e1));\n"
      "}\n"
      "vec4 fld_smoothstep(vec4 e0, vec4 e1, vec4 x) {\n"
      "   vec4 u = fld_clamp((x - e0) / mix(e1 - e0, vec4(1.0), equal(e0, e1)), vec4(0.0), vec4(1.0));\n"
      "   vec4 h = u * u * (vec4(3.0) - vec4(2.0) * u);\n"
      "   return mix(h, mix(vec4(1.0), vec4(0.0), lessThan(x, e0)), equal(e0, e1));\n"
      "}\n";

   // Rule::kGlsl and the same functions for vec2, vec3 and vec4, one number at a time.
   inline std::string GlslRules()
   {
      std::string out = Rule::kGlsl;
      const std::pair<const char*, int> fns[] = { { "fld_div", 2 }, { "fld_mod", 2 }, { "fld_sqrt", 1 }, { "fld_log", 1 },
                                                  { "fld_exp", 1 }, { "fld_pow", 2 }, { "fld_atan2", 2 } };
      for (int n = 2; n <= 4; n++)
      {
         const std::string t = "vec" + std::to_string(n);
         for (const auto& [name, args] : fns)
         {
            out += t + " " + name + "(" + t + " a" + (args == 2 ? ", " + t + " b" : "") + ") { return " + t + "(";
            for (int c = 0; c < n; c++)
            {
               const std::string at = std::string(".") + "xyzw"[c];
               out += (c ? ", " : "") + std::string(name) + "(a" + at + (args == 2 ? ", b" + at : "") + ")";
            }
            out += "); }\n";
         }
         out += t + " fld_normalize(" + t + " a) { float l = length(a); return l > 1e-20 ? a / l : " + t + "(0.0); }\n";
      }
      return out;
   }
}
