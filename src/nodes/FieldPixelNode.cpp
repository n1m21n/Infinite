#include "FieldPixelNode.h"
#include "core/bci/BciTypes.h"
#include "core/field/FieldRandom.h"
#include "core/field/FieldRules.h"
#include "field/MaterialRegistry.h"
#include "field/FieldLex.h"
#include "field/FieldParse.h"
#include "Transport.h"
#include "Geometry3DNodes.h"
#include "UtilityNodes.h"
#include <algorithm>
#include "gl3.h"
#include <cmath>

namespace
{
   // FieldIR.cpp hoists a line only if every call in it is in this function: add to both or to neither.
   double EvalPrologueNode(const Field::IRNodePtr& node, double t, double dt, int frame,
                           const Field::ParamTable& params,
                           const std::unordered_map<std::string, double>& env)
   {
      if (!node) return 0.0;
      switch (node->kind)
      {
         case Field::IRKind::Literal:
            return node->numberValue;
         case Field::IRKind::Variable:
         {
            if (node->varName == "t") return t;
            if (node->varName == "dt") return dt;
            if (node->varName == "frame") return (double)frame;
            for (const auto& p : params.Params())
            {
               if (p.isDeclared && p.name == node->varName)
                  return (double)p.value;
            }
            if (node->varName.rfind("brain.", 0) == 0)
               return (double)Bci::ReadBrainGlobal(node->varName);
            auto it = env.find(node->varName);
            if (it != env.end()) return it->second;
            return 0.0;
         }
         case Field::IRKind::Unary:
         {
            double a = EvalPrologueNode(node->children[0], t, dt, frame, params, env);
            if (node->op == "-") return -a;
            if (node->op == "!") return a == 0.0 ? 1.0 : 0.0;
            return a;
         }
         case Field::IRKind::Binary:
         {
            double a = EvalPrologueNode(node->children[0], t, dt, frame, params, env);
            double b = EvalPrologueNode(node->children[1], t, dt, frame, params, env);
            if (node->op == "+") return a + b;
            if (node->op == "-") return a - b;
            if (node->op == "*") return a * b;
            if (node->op == "/") return b != 0.0 ? a / b : 0.0;
            if (node->op == "%") return b != 0.0 ? std::fmod(a, b) : 0.0;
            if (node->op == "^") return Field::Rule::Pow(a, b);
            if (node->op == "<") return a < b ? 1.0 : 0.0;
            if (node->op == "<=") return a <= b ? 1.0 : 0.0;
            if (node->op == ">") return a > b ? 1.0 : 0.0;
            if (node->op == ">=") return a >= b ? 1.0 : 0.0;
            if (node->op == "==") return a == b ? 1.0 : 0.0;
            if (node->op == "!=") return a != b ? 1.0 : 0.0;
            if (node->op == "&&") return (a != 0.0 && b != 0.0) ? 1.0 : 0.0;
            if (node->op == "||") return (a != 0.0 || b != 0.0) ? 1.0 : 0.0;
            return 0.0;
         }
         case Field::IRKind::Call:
         {
            std::vector<double> args;
            for (const auto& c : node->children)
               args.push_back(EvalPrologueNode(c, t, dt, frame, params, env));
            const std::string& fn = node->callee;
            if (fn == "sin" && !args.empty()) return std::sin(args[0]);
            if (fn == "cos" && !args.empty()) return std::cos(args[0]);
            if (fn == "tan" && !args.empty()) return std::tan(args[0]);
            if (fn == "abs" && !args.empty()) return std::abs(args[0]);
            if (fn == "floor" && !args.empty()) return std::floor(args[0]);
            if (fn == "ceil" && !args.empty()) return std::ceil(args[0]);
            if (fn == "round" && !args.empty()) return std::floor(args[0] + 0.5);
            if (fn == "sign" && !args.empty()) return args[0] > 0.0 ? 1.0 : (args[0] < 0.0 ? -1.0 : 0.0);
            if (fn == "sqrt" && !args.empty()) return Field::Rule::Sqrt(args[0]);
            if (fn == "exp" && !args.empty()) return Field::Rule::Exp(args[0]);
            if (fn == "log" && !args.empty()) return Field::Rule::Log(args[0]);
            if (fn == "min" && args.size() >= 2) return std::min(args[0], args[1]);
            if (fn == "max" && args.size() >= 2) return std::max(args[0], args[1]);
            if (fn == "mod" && args.size() >= 2) return args[1] != 0.0 ? std::fmod(args[0], args[1]) : 0.0;
            if (fn == "pow" && args.size() >= 2) return Field::Rule::Pow(args[0], args[1]);
            if (fn == "clamp" && args.size() >= 3) return std::min(std::max(args[0], args[1]), args[2]);
            if (fn == "lerp" && args.size() >= 3) return args[0] + (args[1] - args[0]) * args[2];
            if (fn == "mix" && args.size() >= 3) return args[0] + (args[1] - args[0]) * args[2];
            if (fn == "if" && args.size() >= 3) return args[0] != 0.0 ? args[1] : args[2];
            if (fn == "rand" || fn == "noise" || fn == "sh")
            {
               // one argument is the speed, two are the range; then speed and seed, as in FieldVM.cpp
               const size_t n = args.size();
               const double lo = n >= 2 ? args[0] : 0.0, hi = n >= 2 ? args[1] : 1.0;
               const double speed = n == 1 ? args[0] : n >= 3 ? args[2] : 1.0, seed = n >= 4 ? args[3] : 0.0;
               return fn == "sh" ? Field::Sh(lo, hi, speed, seed, t) : Field::Rand(lo, hi, speed, seed, t);
            }
            return 0.0;
         }
         default:
            return 0.0;
      }
   }
}

const std::vector<FieldPixelNode::Preset>& FieldPixelNode::Presets()
{
   static const std::vector<Preset> kPresets = {
      { "Default (UV Gradient)", "col = vec3(uv.x, uv.y, 0.5);" },
      { "Film Grain (Formula)",
        "# Organic luminance-weighted film grain overlay.\n"
        "input pixel image img;\n"
        "param float amount = 0.22 [0.0, 1.0];\n"
        "param float size = 1.5 [1.0, 8.0];\n"
        "param float speed = 0.0 [0.0, 24.0];\n"
        "cell = floor(vec2(uv.x * res.x, uv.y * res.y) / max(size, 1.0));\n"
        "zt = floor(t * speed);\n"
        "n1 = white(vec3(cell + vec2(zt * 37.0, 0.0), 1.0));\n"
        "n2 = white(vec3(cell + vec2(17.0, 29.0 + zt * 53.0), 2.0));\n"
        "g = (n1 + n2 - 1.0) * 0.75;\n"
        "lum = dot(img.rgb, vec3(0.2126, 0.7152, 0.0722));\n"
        "weight = 1.0 - pow(abs(lum * 2.0 - 1.0), 1.6);\n"
        "col = clamp(img.rgb + g * amount * (0.35 + 0.65 * weight), 0.0, 1.0);\n"
        "alpha = img.a;" },
      { "Perlin fBm Texture (Formula)",
        "# Multi-octave Perlin fractal noise texture.\n"
        "param float scale = 6.0 [1.0, 32.0];\n"
        "param float octaves = 5.0 [1.0, 8.0];\n"
        "param float speed = 0.2 [0.0, 3.0];\n"
        "param float contrast = 1.2 [0.2, 3.0];\n"
        "p = vec2(uv.x * aspect, uv.y) * scale;\n"
        "n = fbm(vec3(p, t * speed), octaves, 2.0, 0.5) * 0.5 + 0.5;\n"
        "v = clamp((n - 0.5) * contrast + 0.5, 0.0, 1.0);\n"
        "col = vec3(v);" },
      { "Voronoi Caustics (Formula)",
        "# Cellular F2-F1 ridges for stone cracks or water caustics.\n"
        "param float scale = 8.0 [1.0, 32.0];\n"
        "param float speed = 0.4 [0.0, 3.0];\n"
        "param float sharpness = 3.0 [0.5, 12.0];\n"
        "p = vec2(uv.x * aspect, uv.y) * scale;\n"
        "vr = voronoi3(vec3(p, t * speed));\n"
        "edge = clamp(1.0 - (vr.y - vr.x) * sharpness, 0.0, 1.0);\n"
        "col = vec3(pow(edge, 2.0));" },
      { "Domain Warp (Formula)",
        "# Warps the input image with 3D gradient noise.\n"
        "input pixel image img;\n"
        "param float scale = 5.0 [1.0, 24.0];\n"
        "param float strength = 0.04 [0.0, 0.25];\n"
        "param float speed = 0.3 [0.0, 3.0];\n"
        "p = vec2(uv.x * aspect, uv.y) * scale;\n"
        "dx = noise3(vec3(p, t * speed));\n"
        "dy = noise3(vec3(p + vec2(31.7, 17.3), t * speed));\n"
        "c = img(uv + vec2(dx / max(aspect, 0.01), dy) * strength);\n"
        "col = c.rgb;\n"
        "alpha = c.a;" },
      { "Halftone Dots (Formula)",
        "# Aspect-corrected procedural dot screen.\n"
        "input pixel image img;\n"
        "param float cells = 48.0 [8.0, 160.0];\n"
        "param float softness = 0.12 [0.01, 0.4];\n"
        "p = vec2(uv.x * aspect, uv.y) * cells;\n"
        "f = fract(p) - 0.5;\n"
        "lum = dot(img.rgb, vec3(0.2126, 0.7152, 0.0722));\n"
        "r = sqrt(clamp(1.0 - lum, 0.0, 1.0)) * 0.65;\n"
        "d = smoothstep(r - softness, r + softness, length(f));\n"
        "col = vec3(d);\n"
        "alpha = img.a;" },
      { "Levels",
        "input pixel image img;\n"
        "param float inBlack = 0.0 [0.0, 1.0];\n"
        "param float inWhite = 1.0 [0.0, 1.0];\n"
        "param float gamma = 1.0 [0.1, 4.0];\n"
        "param float outBlack = 0.0 [0.0, 1.0];\n"
        "param float outWhite = 1.0 [0.0, 1.0];\n"
        "c = clamp((img.rgb - inBlack) / max(inWhite - inBlack, 0.0001), 0.0, 1.0);\n"
        "col = outBlack + pow(c, 1.0 / max(gamma, 0.0001)) * (outWhite - outBlack);\n"
        "alpha = img.a;" },
      { "Scanlines / Interlace",
        "input pixel image img;\n"
        "param float lines = 2.0 [1.0, 16.0];\n"
        "param float depth = 0.5 [0.0, 1.0];\n"
        "param float rollSpeed = 0.0 [-10.0, 10.0];\n"
        "stripe = 0.5 + 0.5 * cos((uv.y * res.y + t * rollSpeed) * 3.14159265 / max(lines, 1.0));\n"
        "col = img.rgb * (1.0 - depth * stripe);\n"
        "alpha = img.a;" },
      { "Lens Dirt + Flare",
        "# Procedural dirt and ghost discs; no extra image pin required.\n"
        "input pixel image img;\n"
        "param float dirtAmount = 0.25 [0.0, 1.0];\n"
        "param float flareX = 0.75 [0.0, 1.0];\n"
        "param float flareY = 0.7 [0.0, 1.0];\n"
        "param float flareStrength = 0.3 [0.0, 2.0];\n"
        "param float ghosts = 4.0 [1.0, 8.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "fpos = vec2((flareX - 0.5) * aspect, flareY - 0.5);\n"
        "lum = dot(img.rgb, vec3(0.2126, 0.7152, 0.0722));\n"
        "dirt = pow(0.5 + 0.5 * sin(p.x * 43.0 + sin(p.y * 27.0)) * cos(p.y * 39.0), 4.0);\n"
        "flare = 0.0;\n"
        "centre = fpos * 1.000000;\n"
        "disc = 1.0 - smoothstep(0.017500, 0.035000, length(p - centre));\n"
        "flare += disc * step(0.5, ghosts) / 1.0;\n"
        "centre = fpos * 0.650000;\n"
        "disc = 1.0 - smoothstep(0.023500, 0.047000, length(p - centre));\n"
        "flare += disc * step(1.5, ghosts) / 2.0;\n"
        "centre = fpos * 0.300000;\n"
        "disc = 1.0 - smoothstep(0.029500, 0.059000, length(p - centre));\n"
        "flare += disc * step(2.5, ghosts) / 3.0;\n"
        "centre = fpos * -0.050000;\n"
        "disc = 1.0 - smoothstep(0.035500, 0.071000, length(p - centre));\n"
        "flare += disc * step(3.5, ghosts) / 4.0;\n"
        "centre = fpos * -0.400000;\n"
        "disc = 1.0 - smoothstep(0.041500, 0.083000, length(p - centre));\n"
        "flare += disc * step(4.5, ghosts) / 5.0;\n"
        "centre = fpos * -0.750000;\n"
        "disc = 1.0 - smoothstep(0.047500, 0.095000, length(p - centre));\n"
        "flare += disc * step(5.5, ghosts) / 6.0;\n"
        "centre = fpos * -1.100000;\n"
        "disc = 1.0 - smoothstep(0.053500, 0.107000, length(p - centre));\n"
        "flare += disc * step(6.5, ghosts) / 7.0;\n"
        "centre = fpos * -1.450000;\n"
        "disc = 1.0 - smoothstep(0.059500, 0.119000, length(p - centre));\n"
        "flare += disc * step(7.5, ghosts) / 8.0;\n"
        "col = img.rgb + dirtAmount * dirt * lum + flareStrength * flare * vec3(1.0, 0.7, 0.4);\n"
        "alpha = img.a;" },
      { "Polar Coords",
        "# mode: 0 = to polar, 1 = from polar. Twist is measured in turns.\n"
        "input pixel image img;\n"
        "param float mode = 0.0 [0.0, 1.0];\n"
        "param float twist = 0.0 [-2.0, 2.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "radius = length(p);\n"
        "toPolar = vec2(fract(atan2(p.y, p.x + 0.000001) / 6.2831853 + 0.5 + twist * radius), radius * 2.0);\n"
        "angle = (uv.x - 0.5 - twist * uv.y * 0.5) * 6.2831853;\n"
        "fromPolar = vec2(cos(angle) * uv.y * 0.5 / aspect, sin(angle) * uv.y * 0.5) + 0.5;\n"
        "c = img(mix(toPolar, fromPolar, step(0.5, mode)));\n"
        "col = c.rgb;\n"
        "alpha = c.a;" },
      { "Chromatic Aberration",
        "# radial: 0 = horizontal linear split, 1 = radial split.\n"
        "input pixel image img;\n"
        "param float amount = 0.01 [0.0, 0.1];\n"
        "param float radial = 1.0 [0.0, 1.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "dir = mix(vec2(1.0, 0.0), p, radial);\n"
        "offset = vec2(dir.x / aspect, dir.y) * amount;\n"
        "r = img(uv + offset);\n"
        "g = img(uv);\n"
        "b = img(uv - offset);\n"
        "col = vec3(r.r, g.g, b.b);\n"
        "alpha = g.a;" },
      { "Zoom Blur",
        "# Editable 16-tap counterpart to the Effects radialblur node.\n"
        "input pixel image img;\n"
        "param float amount = 0.2 [0.0, 1.0];\n"
        "param float centreX = 0.5 [0.0, 1.0];\n"
        "param float centreY = 0.5 [0.0, 1.0];\n"
        "centre = vec2(centreX, centreY);\n"
        "p = vec2((uv.x - centre.x) * aspect, uv.y - centre.y);\n"
        "dir = vec2(p.x / aspect, p.y);\n"
        "sum = vec4(0.0);\n"
        "s = img(uv - dir * amount * 0.00000000);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 1.00000000;\n"
        "s = img(uv - dir * amount * 0.06666667);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.96666667;\n"
        "s = img(uv - dir * amount * 0.13333333);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.93333333;\n"
        "s = img(uv - dir * amount * 0.20000000);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.90000000;\n"
        "s = img(uv - dir * amount * 0.26666667);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.86666667;\n"
        "s = img(uv - dir * amount * 0.33333333);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.83333333;\n"
        "s = img(uv - dir * amount * 0.40000000);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.80000000;\n"
        "s = img(uv - dir * amount * 0.46666667);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.76666667;\n"
        "s = img(uv - dir * amount * 0.53333333);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.73333333;\n"
        "s = img(uv - dir * amount * 0.60000000);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.70000000;\n"
        "s = img(uv - dir * amount * 0.66666667);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.66666667;\n"
        "s = img(uv - dir * amount * 0.73333333);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.63333333;\n"
        "s = img(uv - dir * amount * 0.80000000);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.60000000;\n"
        "s = img(uv - dir * amount * 0.86666667);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.56666667;\n"
        "s = img(uv - dir * amount * 0.93333333);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.53333333;\n"
        "s = img(uv - dir * amount * 1.00000000);\n"
        "sum += vec4(s.rgb * s.a, s.a) * 0.50000000;\n"
        "col = sum.rgb / max(sum.a, 0.0001);\n"
        "alpha = sum.a / 12.0;" },
      { "Color Gradient",
        "param float angle = 45.0 [0.0, 360.0];\n"
        "param float speed = 0.5 [0.0, 5.0];\n"
        "rad = angle * 0.01745329;\n"
        "dir = vec2(cos(rad), sin(rad));\n"
        "d = dot(uv - 0.5, dir) + 0.5 + sin(t * speed) * 0.1;\n"
        "col = mix(vec3(0.1, 0.2, 0.8), vec3(1.0, 0.4, 0.2), clamp(d, 0.0, 1.0));" },
      { "Noise Texture",
        "param float scale = 12.0 [2.0, 40.0];\n"
        "param float speed = 1.0 [0.0, 4.0];\n"
        // Aspect-corrected so the noise cells stay isotropic instead of
        // stretching on a non-square width/height.
        "p = vec2(uv.x * aspect, uv.y) * scale;\n"
        "n1 = sin(p.x + t * speed) * cos(p.y - t * speed * 0.7);\n"
        "n2 = sin(p.x * 2.1 - t * speed * 1.2) * cos(p.y * 1.9 + t * speed);\n"
        "val = 0.5 + 0.25 * (n1 + n2);\n"
        "col = vec3(val * 0.9, val * 0.7, val * 1.1);" },
      { "Organic Blobs / Metaballs",
        "param float speed = 1.2 [0.1, 5.0];\n"
        "param float size = 0.16 [0.05, 0.3];\n"
        // Aspect-corrected so the blobs stay round instead of stretching
        // into ellipses on a non-square width/height.
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "b1 = vec2(0.28 * cos(t * speed), 0.28 * sin(t * speed * 0.8));\n"
        "b2 = vec2(0.24 * cos(t * speed * 1.3 + 2.0), 0.24 * sin(t * speed * 1.1 + 1.0));\n"
        "b3 = vec2(0.26 * sin(t * speed * 0.7 + 4.0), 0.26 * cos(t * speed * 0.9 + 3.0));\n"
        // Classic inverse-square metaball energy field: each blob
        // contributes r^2/(dist^2+eps), and the iso-surface sits at fld==1,
        // which is exactly where two blobs' influence circles overlap and
        // merge - a 1/dist falloff (the old formula) drops off too fast to
        // ever blend two blobs into one shape, so it always looked like
        // separate plain circles instead of blobby metaballs.
        "r2 = size * size;\n"
        "d1 = dot(p - b1, p - b1) + 0.0008;\n"
        "d2 = dot(p - b2, p - b2) + 0.0008;\n"
        "d3 = dot(p - b3, p - b3) + 0.0008;\n"
        "fld = r2 / d1 + r2 / d2 + r2 / d3;\n"
        "iso = smoothstep(0.85, 1.15, fld);\n"
        "col = vec3(iso * 0.2, iso * 0.8, iso * 0.9);" },
      { "Radial Rings / Waves",
        "param float freq = 24.0 [2.0, 60.0];\n"
        "param float speed = 3.0 [0.1, 10.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "d = length(p);\n"
        "wave = sin(d * freq - t * speed);\n"
        "col = vec3(0.5 + 0.5 * wave, 0.4 + 0.3 * cos(d * freq * 0.5), 0.8 + 0.2 * wave);" },
      { "Modulo Grid",
        "param float scale = 8.0 [1.0, 32.0];\n"
        // Aspect-corrected so grid cells stay square instead of stretching
        // on a non-square width/height.
        "p = vec2(uv.x * aspect, uv.y) * scale;\n"
        "grid = fmod(p, 1.0);\n"
        "col = vec3(grid.x, grid.y, 0.0);" },
      { "Chladni Nodal Pattern",
        "param float m = 3.0 [1.0, 10.0];\n"
        "param float n = 5.0 [1.0, 10.0];\n"
        // Aspect-corrected so the nodal pattern stays isotropic instead of
        // stretching on a non-square width/height.
        "p = vec2(uv.x * aspect, uv.y) * 3.14159265;\n"
        "val = cos(n * p.x) * cos(m * p.y) - cos(m * p.x) * cos(n * p.y);\n"
        "line = 1.0 - smoothstep(0.0, 0.08, abs(val));\n"
        "col = vec3(line, line * 0.85, line * 0.6);" },
      { "Sound-Colored Field",
        "param float speed = 1.5 [0.1, 6.0];\n"
        "param float saturation = 0.8 [0.0, 1.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "d = length(p);\n"
        "angle = atan2(p.y, p.x);\n"
        "hue = fract(angle / 6.283185 + t * 0.1 * speed);\n"
        "r = clamp(abs(fract(hue + 1.0) * 6.0 - 3.0) - 1.0, 0.0, 1.0);\n"
        "g = clamp(abs(fract(hue + 0.6666) * 6.0 - 3.0) - 1.0, 0.0, 1.0);\n"
        "b = clamp(abs(fract(hue + 0.3333) * 6.0 - 3.0) - 1.0, 0.0, 1.0);\n"
        "rgb = mix(vec3(1.0), vec3(r, g, b), saturation);\n"
        "col = rgb * (0.6 + 0.4 * sin(d * 20.0 - t * speed));" },
      { "Kinetic Moire Ripples",
        "param float freq = 18.0 [2.0, 60.0];\n"
        "param float speed = 2.5 [0.1, 10.0];\n"
        "param float rings = 8.0 [1.0, 20.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "c1 = vec2(-0.15, 0.0);\n"
        "c2 = vec2(0.15, 0.0);\n"
        "p1 = length(p - c1);\n"
        "p2 = length(p - c2);\n"
        "w1 = sin(p1 * freq * rings - t * speed);\n"
        "w2 = sin(p2 * freq * rings + t * speed);\n"
        "val = 0.5 + 0.25 * (w1 + w2);\n"
        "col = vec3(val, val * 0.7, 1.0 - val);" },
      // --- Build step 22 (OPEN-C): kernels that read their neighbours. ---
      // These are the first presets that could not have been written before
      // an offset read existed, because their whole behaviour is a pixel
      // asking what the pixels beside it are doing.
      { "Reaction Diffusion (Gray-Scott)",
        "param float feed = 0.055 [0.01, 0.09];\n"
        "param float kill = 0.062 [0.03, 0.075];\n"
        "param float dA = 1.0 [0.0, 1.0];\n"
        "param float dB = 0.5 [0.0, 1.0];\n"
        "param float seed = 0.06 [0.0, 0.5];\n"
        // [wrap] makes the pattern tile seamlessly across the edges; swap it
        // for [clamp] and it piles up against the border instead. Two
        // different pictures, which is why the mode is per-cell.
        "state float A = 1 [wrap];\n"
        "state float B = 0 [wrap];\n"
        "d = 1.0 / res;\n"
        "lapA = A(uv + vec2(d.x, 0.0)) + A(uv - vec2(d.x, 0.0)) + A(uv + vec2(0.0, d.y)) + A(uv - vec2(0.0, d.y)) - 4.0 * A;\n"
        "lapB = B(uv + vec2(d.x, 0.0)) + B(uv - vec2(d.x, 0.0)) + B(uv + vec2(0.0, d.y)) + B(uv - vec2(0.0, d.y)) - 4.0 * B;\n"
        "r = A * B * B;\n"
        // B has to come from somewhere: with B = 0 everywhere the system sits
        // on a fixed point and never starts. `age` is 0 only on the first cook
        // after a clear or a transport reset, so this is a one-shot seed - a
        // scatter of B that the reaction then grows into coral. Turn the
        // transport back to the start and it re-seeds and grows again.
        "h = fract(sin(dot(uv, vec2(12.9898, 78.233))) * 43758.5453);\n"
        "first = 1.0 - step(0.5, age);\n"
        "inject = first * step(1.0 - seed, h);\n"
        // An explicit diffusion step is only stable while dA * step * 8 <= 2,
        // so the textbook listing's step of 1.0 at dA = 1.0 sits exactly on
        // the boundary and rings into a checkerboard instead of settling into
        // a pattern. 0.2 is comfortably inside the bound and only changes how
        // fast the pattern grows, not which pattern it is.
        "step = 0.2;\n"
        "A = clamp(A + step * (dA * lapA - r + feed * (1.0 - A)), 0.0, 1.0);\n"
        "B = clamp(B + step * (dB * lapB + r - (kill + feed) * B) + inject, 0.0, 1.0);\n"
        "col = vec3(B * 1.7, B * 0.9 + 0.04, 1.0 - B * 1.3);" },
      { "Advected Smoke / Vortex",
        "param float speed = 0.5 [0.0, 3.0];\n"
        "param float swirl = 2.5 [0.0, 10.0];\n"
        "param float decay = 0.99 [0.9, 1.0];\n"
        "param float amount = 0.6 [0.0, 1.0];\n"
        "state float D = 0 [clamp];\n"
        "q = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        // A curl-shaped flow field: the velocity is perpendicular to the
        // radius, twisted by distance, so the density winds into vortices.
        "ang = atan2(q.y, q.x) + swirl * length(q) + 1.5707963;\n"
        "flow = vec2(cos(ang), sin(ang)) * speed * 0.004;\n"
        // Reading the cell UPSTREAM of the flow is the advection step - the
        // one read a current-pixel-only state cell cannot express.
        "e = vec2(0.22 * cos(t * 0.7), 0.22 * sin(t * 0.9));\n"
        "emit = 1.0 - smoothstep(0.0, 0.05, length(q - e));\n"
        "D = clamp(D(uv - flow) * decay + emit * amount, 0.0, 1.0);\n"
        "col = vec3(D * 1.3, D * 0.55 + 0.02, 0.9 - D * 0.7);" },
      { "Liquid Marble (Domain Warp)",
        "param float speed = 0.8 [0.1, 4.0];\n"
        "param float scale = 4.5 [1.0, 15.0];\n"
        "param float warp = 1.6 [0.2, 4.0];\n"
        "p = vec2(uv.x * aspect, uv.y) * scale;\n"
        "q = vec2(sin(p.x + t * speed), cos(p.y + t * speed * 0.8));\n"
        "r = vec2(sin(p.y + q.x * warp + t * speed * 0.6), cos(p.x + q.y * warp - t * speed * 0.7));\n"
        "f = sin(p.x + r.x * warp) * cos(p.y + r.y * warp);\n"
        "v = 0.5 + 0.5 * f;\n"
        "col = vec3(0.5 + 0.5 * cos(6.283185 * (v + 0.0)), 0.5 + 0.5 * cos(6.283185 * (v + 0.33)), 0.5 + 0.5 * cos(6.283185 * (v + 0.67)));" },
      { "Quasicrystal Kaleidoscope",
        "param float scale = 20.0 [4.0, 60.0];\n"
        "param float speed = 1.0 [0.1, 5.0];\n"
        "param float contrast = 2.5 [1.0, 6.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * scale;\n"
        "w1 = cos(p.x + t * speed);\n"
        "w2 = cos(p.x * 0.8090 + p.y * 0.5878 - t * speed * 0.9);\n"
        "w3 = cos(p.x * 0.3090 + p.y * 0.9511 + t * speed * 0.8);\n"
        "w4 = cos(-p.x * 0.3090 + p.y * 0.9511 - t * speed * 0.7);\n"
        "w5 = cos(-p.x * 0.8090 + p.y * 0.5878 + t * speed * 0.6);\n"
        "v = (w1 + w2 + w3 + w4 + w5) / 5.0;\n"
        "bands = 0.5 + 0.5 * sin(v * 3.14159 * contrast);\n"
        "col = vec3(bands * 0.9, bands * 0.5 + 0.3 * sin(t + v * 4.0), 1.0 - bands * 0.6);" },
      { "Voronoi Cells",
        "param float scale = 6.0 [1.0, 24.0];\n"
        "param float jitter = 0.9 [0.0, 1.0];\n"
        "param float speed = 0.6 [0.0, 3.0];\n"
        "p = vec2(uv.x * aspect, uv.y) * scale;\n"
        "g = floor(p - 0.5);\n"
        "q1 = g;\n"
        "h1 = fract(sin(dot(q1, vec2(127.1, 311.7))) * 43758.5453);\n"
        "f1 = q1 + vec2(0.5 + jitter * 0.45 * sin(t * speed + 6.2832 * h1), 0.5 + jitter * 0.45 * cos(t * speed * 1.31 + 6.2832 * fract(h1 * 17.13)));\n"
        "d1 = length(f1 - p);\n"
        "q2 = g + vec2(1.0, 0.0);\n"
        "h2 = fract(sin(dot(q2, vec2(127.1, 311.7))) * 43758.5453);\n"
        "f2 = q2 + vec2(0.5 + jitter * 0.45 * sin(t * speed + 6.2832 * h2), 0.5 + jitter * 0.45 * cos(t * speed * 1.31 + 6.2832 * fract(h2 * 17.13)));\n"
        "d2 = length(f2 - p);\n"
        "q3 = g + vec2(0.0, 1.0);\n"
        "h3 = fract(sin(dot(q3, vec2(127.1, 311.7))) * 43758.5453);\n"
        "f3 = q3 + vec2(0.5 + jitter * 0.45 * sin(t * speed + 6.2832 * h3), 0.5 + jitter * 0.45 * cos(t * speed * 1.31 + 6.2832 * fract(h3 * 17.13)));\n"
        "d3 = length(f3 - p);\n"
        "q4 = g + vec2(1.0, 1.0);\n"
        "h4 = fract(sin(dot(q4, vec2(127.1, 311.7))) * 43758.5453);\n"
        "f4 = q4 + vec2(0.5 + jitter * 0.45 * sin(t * speed + 6.2832 * h4), 0.5 + jitter * 0.45 * cos(t * speed * 1.31 + 6.2832 * fract(h4 * 17.13)));\n"
        "d4 = length(f4 - p);\n"
        "best = if(d2 < d1, h2, h1);\n"
        "bd = min(d1, d2);\n"
        "best = if(d3 < bd, h3, best);\n"
        "bd = min(bd, d3);\n"
        "best = if(d4 < bd, h4, best);\n"
        "bd = min(bd, d4);\n"
        "core = 1.0 - smoothstep(0.0, 0.55, bd);\n"
        "cell = vec3(0.5 + 0.5 * sin(6.2832 * best), 0.5 + 0.5 * sin(6.2832 * best + 2.094), 0.5 + 0.5 * sin(6.2832 * best + 4.188));\n"
        "col = cell * (0.28 + 0.72 * core);" },
      { "Halftone Dither",
        "param float cellSize = 24.0 [6.0, 60.0];\n"
        "param float contrast = 1.4 [0.5, 3.0];\n"
        "p = vec2(uv.x * aspect, uv.y) * cellSize;\n"
        "cell = floor(p);\n"
        "f = fract(p) - 0.5;\n"
        "# screens a built-in diagonal gradient\n"
        "tone = (cell.x + 0.5) / (cellSize * aspect) * 0.7 + (cell.y + 0.5) / cellSize * 0.3;\n"
        "lum = clamp((tone - 0.5) * contrast + 0.5, 0.0, 1.0);\n"
        "jitter = fract(sin(dot(cell, vec2(12.9898, 78.233))) * 43758.5453) * 0.15;\n"
        "radius = sqrt(clamp(lum + jitter, 0.0, 1.0)) * 0.5;\n"
        "edge = length(f) - radius;\n"
        "dotMask = 1.0 - smoothstep(0.0, 0.03, edge);\n"
        "col = vec3(dotMask);" },
      { "Hashed Flow-Field Streaklines",
        "param float cellScale = 6.0 [2.0, 16.0];\n"
        "param float density = 40.0 [10.0, 100.0];\n"
        "param float speed = 1.2 [0.0, 4.0];\n"
        "param float drift = 0.05 [0.0, 0.3];\n"
        "p = vec2(uv.x * aspect, uv.y);\n"
        "cell = floor(p * cellScale);\n"
        "hash = fract(sin(dot(cell, vec2(91.7, 57.3))) * 43758.5453);\n"
        "ang = hash * 6.283185 + t * drift;\n"
        "flowDir = vec2(cos(ang), sin(ang));\n"
        "along = dot(p, flowDir);\n"
        "streak = 0.5 + 0.5 * sin(along * density - t * speed);\n"
        "col = vec3(streak * 0.85, streak * 0.55 + 0.1, 1.0 - streak * 0.6);" },
      { "Eye",
        "param float pupilSize = 0.10 [0.05, 0.18];\n"
        "param float irisSize = 0.24 [0.15, 0.32];\n"
        "param float lidClose = 0.0 [0.0, 1.0];\n"
        "param float irisFiberFreq = 24.0 [8.0, 48.0];\n"
        "param float highlightSize = 0.035 [0.01, 0.07];\n"
        "param float lashLength = 0.12 [0.05, 0.2];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "angle = atan2(p.y, p.x);\n"
        "rad = length(p);\n"
        "col = vec3(0.85, 0.68, 0.58);\n"
        "eyeW = 0.34;\n"
        "eyeH = 0.20;\n"
        "norm = clamp(p.x / eyeW, -1.0, 1.0);\n"
        "archTop = eyeH * (1.0 - norm * norm);\n"
        "archBot = eyeH * 0.8 * (1.0 - norm * norm);\n"
        "topLid = archTop * (1.0 - 0.92 * lidClose);\n"
        "botLid = archBot * (1.0 - 0.15 * lidClose);\n"
        "eyeOpen = smoothstep(-botLid - 0.01, -botLid + 0.01, p.y) * (1.0 - smoothstep(topLid - 0.01, topLid + 0.01, p.y)) * step(abs(p.x), eyeW);\n"
        "col = mix(col, vec3(0.95, 0.94, 0.9), eyeOpen);\n"
        "irisMask = (1.0 - smoothstep(irisSize, irisSize + 0.008, rad)) * eyeOpen;\n"
        "fiber = 0.5 + 0.5 * sin(angle * irisFiberFreq + rad * 10.0);\n"
        "irisBase = mix(vec3(0.25, 0.5, 0.35), vec3(0.15, 0.35, 0.25), fiber);\n"
        "irisShade = smoothstep(0.0, irisSize, rad);\n"
        "irisColor = mix(vec3(0.05, 0.15, 0.1), irisBase, irisShade);\n"
        "col = mix(col, irisColor, irisMask);\n"
        "pupilMask = (1.0 - smoothstep(pupilSize, pupilSize + 0.006, rad)) * eyeOpen;\n"
        "col = mix(col, vec3(0.02, 0.02, 0.03), pupilMask);\n"
        "specD = length(p - vec2(-pupilSize * 0.5, pupilSize * 0.5));\n"
        "specMask = (1.0 - smoothstep(0.0, highlightSize, specD)) * eyeOpen;\n"
        "col = mix(col, vec3(1.0), specMask);\n"
        "spec2D = length(p - vec2(irisSize * 0.3, -irisSize * 0.25));\n"
        "spec2Mask = (1.0 - smoothstep(0.0, highlightSize * 0.4, spec2D)) * irisMask;\n"
        "col = mix(col, vec3(1.0), spec2Mask * 0.6);\n"
        "topCrease = (1.0 - smoothstep(0.0, 0.01, abs(p.y - topLid))) * step(abs(p.x), eyeW);\n"
        "botCrease = (1.0 - smoothstep(0.0, 0.01, abs(p.y + botLid))) * step(abs(p.x), eyeW);\n"
        "col = mix(col, vec3(0.3, 0.18, 0.15), topCrease * 0.6);\n"
        "col = mix(col, vec3(0.3, 0.18, 0.15), botCrease * 0.4);\n"
        "lashRoot1 = vec2(0.30, 0.03);\n"
        "lashDir1 = vec2(cos(0.35), sin(0.35));\n"
        "lp1 = p - lashRoot1;\n"
        "along1 = lp1.x * lashDir1.x + lp1.y * lashDir1.y;\n"
        "perp1 = -lp1.x * lashDir1.y + lp1.y * lashDir1.x;\n"
        "lash1 = (1.0 - smoothstep(0.0, 0.004, abs(perp1))) * smoothstep(0.0, 0.01, along1) * (1.0 - smoothstep(lashLength - 0.01, lashLength, along1));\n"
        "col = mix(col, vec3(0.08, 0.05, 0.05), lash1);\n"
        "lashRoot2 = vec2(0.20, 0.08);\n"
        "lashDir2 = vec2(cos(0.55), sin(0.55));\n"
        "lp2 = p - lashRoot2;\n"
        "along2 = lp2.x * lashDir2.x + lp2.y * lashDir2.y;\n"
        "perp2 = -lp2.x * lashDir2.y + lp2.y * lashDir2.x;\n"
        "lash2 = (1.0 - smoothstep(0.0, 0.004, abs(perp2))) * smoothstep(0.0, 0.01, along2) * (1.0 - smoothstep(lashLength - 0.01, lashLength, along2));\n"
        "col = mix(col, vec3(0.08, 0.05, 0.05), lash2);\n"
        "lashRoot3 = vec2(0.08, 0.10);\n"
        "lashDir3 = vec2(cos(0.75), sin(0.75));\n"
        "lp3 = p - lashRoot3;\n"
        "along3 = lp3.x * lashDir3.x + lp3.y * lashDir3.y;\n"
        "perp3 = -lp3.x * lashDir3.y + lp3.y * lashDir3.x;\n"
        "lash3 = (1.0 - smoothstep(0.0, 0.004, abs(perp3))) * smoothstep(0.0, 0.01, along3) * (1.0 - smoothstep(lashLength - 0.01, lashLength, along3));\n"
        "col = mix(col, vec3(0.08, 0.05, 0.05), lash3);" },
      { "Sunset / Landscape",
        "param float horizonY = 0.42 [0.25, 0.55];\n"
        "param float sunY = 0.14 [-0.05, 0.35];\n"
        "param float sunSize = 0.07 [0.03, 0.15];\n"
        "param float ridgeFreq = 3.0 [1.0, 8.0];\n"
        "param float hazeAmount = 0.5 [0.0, 1.0];\n"
        "param float reflectAmount = 0.35 [0.0, 1.0];\n"
        "param float fogDensity = 0.5 [0.0, 1.0];\n"
        "skyGrad = smoothstep(horizonY, 1.0, uv.y);\n"
        "skyColor = mix(vec3(1.0, 0.7, 0.45), vec3(0.05, 0.08, 0.25), skyGrad);\n"
        "col = skyColor;\n"
        "sunPos = vec2(0.5, horizonY + sunY);\n"
        "sunD = vec2((uv.x - sunPos.x) * aspect, uv.y - sunPos.y);\n"
        "sunDist = length(sunD);\n"
        "sunGlowMask = 1.0 - smoothstep(sunSize, sunSize * 3.0, sunDist);\n"
        "sunDiskMask = 1.0 - smoothstep(sunSize, sunSize + 0.01, sunDist);\n"
        "col = mix(col, vec3(1.0, 0.85, 0.6), sunGlowMask * 0.5);\n"
        "col = mix(col, vec3(1.0, 0.95, 0.8), sunDiskMask);\n"
        "p = vec2(uv.x * aspect, uv.y);\n"
        "layer3Height = horizonY * 0.65 + 0.09 * abs(sin(p.x * ridgeFreq * 0.6 + 0.7)) + 0.035 * abs(sin(p.x * ridgeFreq * 1.7 + 2.1));\n"
        "mask3 = 1.0 - smoothstep(layer3Height - 0.004, layer3Height + 0.004, uv.y);\n"
        "layer3Color = mix(vec3(0.55, 0.62, 0.72), skyColor, hazeAmount * 0.7);\n"
        "col = mix(col, layer3Color, mask3);\n"
        "layer2Height = horizonY * 0.50 + 0.13 * abs(sin(p.x * ridgeFreq * 1.1 + 2.4)) + 0.05 * abs(sin(p.x * ridgeFreq * 2.6 + 0.9));\n"
        "mask2 = 1.0 - smoothstep(layer2Height - 0.004, layer2Height + 0.004, uv.y);\n"
        "layer2Color = mix(vec3(0.32, 0.4, 0.5), skyColor, hazeAmount * 0.35);\n"
        "col = mix(col, layer2Color, mask2);\n"
        "layer1Height = horizonY * 0.34 + 0.16 * abs(sin(p.x * ridgeFreq * 1.6 + 4.1)) + 0.06 * abs(sin(p.x * ridgeFreq * 3.3 + 1.6));\n"
        "mask1 = 1.0 - smoothstep(layer1Height - 0.004, layer1Height + 0.004, uv.y);\n"
        "layer1Color = vec3(0.10, 0.13, 0.18);\n"
        "col = mix(col, layer1Color, mask1);\n"
        "groundMask = 1.0 - smoothstep(horizonY - 0.01, horizonY + 0.01, uv.y);\n"
        "waterBase = vec3(0.08, 0.12, 0.2);\n"
        "col = mix(col, waterBase, groundMask);\n"
        "reflPos = vec2(0.5, horizonY - sunY);\n"
        "reflD = vec2((uv.x - reflPos.x) * aspect, (uv.y - reflPos.y) * 0.35);\n"
        "reflDist = length(reflD);\n"
        "reflGlow = (1.0 - smoothstep(sunSize * 0.5, sunSize * 2.5, reflDist)) * groundMask;\n"
        "col = mix(col, vec3(1.0, 0.85, 0.6), reflGlow * reflectAmount);\n"
        "fog = smoothstep(horizonY - 0.15, horizonY, uv.y) * groundMask;\n"
        "col = mix(col, vec3(0.6, 0.65, 0.7), fog * fogDensity * 0.5);" },
      { "Cat",
        "param float size = 0.30 [0.15, 0.45];\n"
        "param float earSize = 0.15 [0.05, 0.3];\n"
        "param float squint = 0.8 [0.0, 1.0];\n"
        "param float stripes = 0.4 [0.0, 1.0];\n"
        "param float warmth = 0.0 [-0.3, 0.3];\n"
        "param float shine = 0.35 [0.0, 1.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "rad = length(p);\n"
        "lp = vec2(abs(p.x) - size * 0.62, p.y - size * 0.60);\n"
        "earH = earSize * 1.7;\n"
        "earW = earSize * 0.95;\n"
        "taper = clamp(lp.y / max(earH, 0.0001), 0.0, 1.0);\n"
        "edgeX = earW * (1.0 - taper);\n"
        "earSide = 1.0 - smoothstep(edgeX - 0.004, edgeX + 0.004, abs(lp.x));\n"
        "earTop = 1.0 - smoothstep(earH - 0.01, earH + 0.01, lp.y);\n"
        "earBot = smoothstep(-0.02, 0.01, lp.y);\n"
        "earMask = earSide * earTop * earBot;\n"
        "ilp = lp - vec2(0.0, earH * 0.12);\n"
        "iearH = earH * 0.6;\n"
        "iearW = earW * 0.5;\n"
        "itaper = clamp(ilp.y / max(iearH, 0.0001), 0.0, 1.0);\n"
        "iedgeX = iearW * (1.0 - itaper);\n"
        "innerSide = 1.0 - smoothstep(iedgeX - 0.003, iedgeX + 0.003, abs(ilp.x));\n"
        "innerTop = 1.0 - smoothstep(iearH - 0.01, iearH + 0.01, ilp.y);\n"
        "innerBot = smoothstep(-0.01, 0.01, ilp.y);\n"
        "innerEarMask = innerSide * innerTop * innerBot * earMask;\n"
        "headMask = 1.0 - smoothstep(size - 0.01, size + 0.01, rad);\n"
        "stripePattern = 0.5 + 0.5 * sin(p.y * 26.0 + p.x * 6.0);\n"
        "stripeMask = stripes * clamp(stripePattern - 0.55, 0.0, 1.0) * 2.2 * headMask * smoothstep(-0.05, size * 0.5, p.y);\n"
        "ep = vec2(abs(p.x) - size * 0.36, p.y - size * 0.08);\n"
        "eyeR = size * 0.11;\n"
        "roundEye = 1.0 - smoothstep(eyeR - 0.006, eyeR + 0.006, length(ep));\n"
        "pupil = 1.0 - smoothstep(eyeR * 0.45 - 0.004, eyeR * 0.45 + 0.004, length(ep));\n"
        "ex = ep.x / max(eyeR * 1.4, 0.0001);\n"
        "arcY = eyeR * 0.9 * (1.0 - ex * ex);\n"
        "arcDist = abs(ep.y - arcY);\n"
        "arcEye = (1.0 - smoothstep(0.010, 0.014, arcDist)) * (1.0 - smoothstep(eyeR * 1.4 - 0.01, eyeR * 1.4 + 0.01, abs(ep.x)));\n"
        "eyeMask = mix(roundEye, arcEye, squint);\n"
        "pupilMask = pupil * (1.0 - squint);\n"
        "noseCenter = p - vec2(0.0, -size * 0.08);\n"
        "noseMask = 1.0 - smoothstep(size * 0.05 - 0.006, size * 0.05 + 0.006, length(noseCenter));\n"
        "mp = vec2(abs(p.x) - size * 0.10, p.y + size * 0.16);\n"
        "mx = mp.x / max(size * 0.22, 0.0001);\n"
        "mouthY = -size * 0.07 * (1.0 - mx * mx);\n"
        "mouthDist = abs(mp.y - mouthY);\n"
        "mouthMask = (1.0 - smoothstep(0.006, 0.010, mouthDist)) * (1.0 - smoothstep(size * 0.22 - 0.01, size * 0.22 + 0.01, abs(mp.x)));\n"
        "wDir1 = vec2(cos(0.12), sin(0.12));\n"
        "wp1 = vec2(abs(p.x) - size * 0.34, p.y + size * 0.02);\n"
        "wAlong1 = wp1.x * wDir1.x + wp1.y * wDir1.y;\n"
        "wPerp1 = -wp1.x * wDir1.y + wp1.y * wDir1.x;\n"
        "whisker1 = (1.0 - smoothstep(0.0025, 0.004, abs(wPerp1))) * smoothstep(0.0, 0.02, wAlong1) * (1.0 - smoothstep(size * 0.55, size * 0.6, wAlong1));\n"
        "wDir2 = vec2(cos(-0.10), sin(-0.10));\n"
        "wp2 = vec2(abs(p.x) - size * 0.34, p.y + size * 0.09);\n"
        "wAlong2 = wp2.x * wDir2.x + wp2.y * wDir2.y;\n"
        "wPerp2 = -wp2.x * wDir2.y + wp2.y * wDir2.x;\n"
        "whisker2 = (1.0 - smoothstep(0.0025, 0.004, abs(wPerp2))) * smoothstep(0.0, 0.02, wAlong2) * (1.0 - smoothstep(size * 0.55, size * 0.6, wAlong2));\n"
        "whiskerMask = clamp(whisker1 + whisker2, 0.0, 1.0);\n"
        "furBase = mix(vec3(0.62 + warmth, 0.40, 0.20), vec3(0.90, 0.58, 0.30), clamp(1.0 - rad / max(size, 0.0001), 0.0, 1.0));\n"
        "furShaded = mix(furBase, furBase * 0.55, stripeMask);\n"
        "lightVec = p - vec2(-size * 0.32, size * 0.30);\n"
        "highlight = shine * (1.0 - smoothstep(0.0, size * 0.6, length(lightVec)));\n"
        "furFinal = mix(furShaded, vec3(1.0, 0.95, 0.85), highlight * 0.4);\n"
        "col = mix(col, furFinal, headMask);\n"
        "col = mix(col, furFinal, earMask);\n"
        "col = mix(col, vec3(0.85, 0.45, 0.50), innerEarMask);\n"
        "col = mix(col, vec3(0.05, 0.05, 0.05), eyeMask);\n"
        "col = mix(col, vec3(0.02, 0.02, 0.02), pupilMask);\n"
        "col = mix(col, vec3(0.85, 0.35, 0.40), noseMask);\n"
        "col = mix(col, vec3(0.10, 0.08, 0.08), mouthMask);\n"
        "col = mix(col, vec3(0.95, 0.95, 0.95), whiskerMask);" },
      { "Robot",
        "param float headW = 0.34 [0.22, 0.46];\n"
        "param float headH = 0.40 [0.26, 0.52];\n"
        "param float eyeSize = 0.09 [0.05, 0.14];\n"
        "param float eyeGlow = 1.2 [0.4, 2.5];\n"
        "param float scanSpeed = 2.0 [0.0, 8.0];\n"
        "param float panelTint = 0.5 [0.0, 1.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "col = vec3(0.07, 0.08, 0.10);\n"
        "headX = 1.0 - smoothstep(headW - 0.015, headW + 0.015, abs(p.x));\n"
        "headY = 1.0 - smoothstep(headH - 0.015, headH + 0.015, abs(p.y));\n"
        "head = headX * headY;\n"
        "col = mix(col, vec3(0.72, 0.76, 0.80), head);\n"
        "panelH = (1.0 - smoothstep(0.0, 0.004, abs(p.y - headH * 0.18))) * head;\n"
        "col = mix(col, vec3(0.5, 0.54, 0.58), panelH * panelTint);\n"
        "panelV = (1.0 - smoothstep(0.0, 0.004, abs(p.x))) * head;\n"
        "col = mix(col, vec3(0.5, 0.54, 0.58), panelV * panelTint * 0.6);\n"
        "eyeL = p - vec2(-0.14, 0.05);\n"
        "eyeR = p - vec2(0.14, 0.05);\n"
        "dL = length(eyeL);\n"
        "dR = length(eyeR);\n"
        "housingL = 1.0 - smoothstep(eyeSize, eyeSize + 0.02, dL);\n"
        "housingR = 1.0 - smoothstep(eyeSize, eyeSize + 0.02, dR);\n"
        "col = mix(col, vec3(0.06, 0.06, 0.08), housingL);\n"
        "col = mix(col, vec3(0.06, 0.06, 0.08), housingR);\n"
        "lensL = 1.0 - smoothstep(eyeSize * 0.62, eyeSize * 0.62 + 0.012, dL);\n"
        "lensR = 1.0 - smoothstep(eyeSize * 0.62, eyeSize * 0.62 + 0.012, dR);\n"
        "lensColor = vec3(0.2, 0.85, 1.0) * eyeGlow;\n"
        "col = mix(col, lensColor, lensL);\n"
        "col = mix(col, lensColor, lensR);\n"
        "scanL = 0.5 + 0.5 * sin(eyeL.y * 40.0 - t * scanSpeed);\n"
        "scanR = 0.5 + 0.5 * sin(eyeR.y * 40.0 - t * scanSpeed);\n"
        "scanMaskL = lensL * smoothstep(0.82, 1.0, scanL);\n"
        "scanMaskR = lensR * smoothstep(0.82, 1.0, scanR);\n"
        "col = mix(col, vec3(1.0), scanMaskL * 0.5);\n"
        "col = mix(col, vec3(1.0), scanMaskR * 0.5);\n"
        "specL = length(eyeL - vec2(-eyeSize * 0.35, eyeSize * 0.35));\n"
        "specR = length(eyeR - vec2(-eyeSize * 0.35, eyeSize * 0.35));\n"
        "specMaskL = (1.0 - smoothstep(0.0, eyeSize * 0.18, specL)) * lensL;\n"
        "specMaskR = (1.0 - smoothstep(0.0, eyeSize * 0.18, specR)) * lensR;\n"
        "col = mix(col, vec3(1.0), specMaskL);\n"
        "col = mix(col, vec3(1.0), specMaskR);\n"
        "mouthW = 0.15;\n"
        "mouthH = 0.085;\n"
        "mouthY = -0.20;\n"
        "mouthX = 1.0 - smoothstep(mouthW - 0.006, mouthW + 0.006, abs(p.x));\n"
        "mouthYm = 1.0 - smoothstep(mouthH - 0.006, mouthH + 0.006, abs(p.y - mouthY));\n"
        "mouthHousing = mouthX * mouthYm;\n"
        "col = mix(col, vec3(0.04, 0.04, 0.05), mouthHousing);\n"
        "bar1 = mouthHousing * (1.0 - smoothstep(0.0, 0.006, abs(p.y - mouthY - 0.05)));\n"
        "bar2 = mouthHousing * (1.0 - smoothstep(0.0, 0.006, abs(p.y - mouthY - 0.017)));\n"
        "bar3 = mouthHousing * (1.0 - smoothstep(0.0, 0.006, abs(p.y - mouthY + 0.017)));\n"
        "bar4 = mouthHousing * (1.0 - smoothstep(0.0, 0.006, abs(p.y - mouthY + 0.05)));\n"
        "col = mix(col, vec3(0.45, 0.5, 0.55), bar1);\n"
        "col = mix(col, vec3(0.45, 0.5, 0.55), bar2);\n"
        "col = mix(col, vec3(0.45, 0.5, 0.55), bar3);\n"
        "col = mix(col, vec3(0.45, 0.5, 0.55), bar4);\n"
        "antennaTop = min(headH + 0.12, 0.46);\n"
        "antennaStem = (1.0 - smoothstep(0.0, 0.006, abs(p.x))) * smoothstep(headH - 0.01, headH + 0.01, p.y) * (1.0 - smoothstep(antennaTop - 0.01, antennaTop + 0.01, p.y));\n"
        "col = mix(col, vec3(0.55, 0.6, 0.65), antennaStem);\n"
        "tipD = length(p - vec2(0.0, antennaTop));\n"
        "tipMask = 1.0 - smoothstep(0.02, 0.032, tipD);\n"
        "tipTint = vec3(1.0, 0.3, 0.3);\n"
        "tipGlow = tipTint * (0.6 + 0.4 * sin(t * scanSpeed * 1.5));\n"
        "col = mix(col, tipGlow, tipMask);" },
      { "Nebula / Galaxy",
        "param float cloudScale = 3.0 [1.0, 8.0];\n"
        "param float swirl = 2.0 [0.0, 6.0];\n"
        "param float speed = 0.3 [0.0, 2.0];\n"
        "param float coreGlow = 1.0 [0.2, 2.5];\n"
        "param float colorShift = 0.0 [0.0, 1.0];\n"
        "param float starDensity = 40.0 [10.0, 120.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "rad = length(p);\n"
        "angle = atan2(p.y, p.x);\n"
        "swirlAngle = angle + swirl * rad * 2.0 - t * speed * 0.5;\n"
        "sp = vec2(cos(swirlAngle), sin(swirlAngle)) * rad;\n"
        "freqA = cloudScale;\n"
        "cA = sin(sp.x * freqA + t * speed) * cos(sp.y * freqA * 1.3 - t * speed * 0.7);\n"
        "rB = vec2(sp.x * cos(0.65) - sp.y * sin(0.65), sp.x * sin(0.65) + sp.y * cos(0.65));\n"
        "cB = sin(rB.x * freqA * 2.1 + t * speed * 1.4) * cos(rB.y * freqA * 1.7 - t * speed * 0.9);\n"
        "rC = vec2(sp.x * cos(1.15) - sp.y * sin(1.15), sp.x * sin(1.15) + sp.y * cos(1.15));\n"
        "cC = sin(rC.x * freqA * 3.7 + t * speed * 0.6) * cos(rC.y * freqA * 2.9 + t * speed * 1.1);\n"
        "turb = (cA + 0.6 * cB + 0.35 * cC) / 1.95;\n"
        "cloudVal = 0.5 + 0.5 * turb;\n"
        "huey = cloudVal + colorShift;\n"
        "cloudColor = vec3(0.5 + 0.5 * cos(6.283185 * (huey + 0.0)), 0.5 + 0.5 * cos(6.283185 * (huey + 0.33)), 0.5 + 0.5 * cos(6.283185 * (huey + 0.67)));\n"
        "cloudColor = cloudColor * vec3(0.7, 0.5, 1.0);\n"
        "col = cloudColor * (0.35 + 0.5 * cloudVal);\n"
        "core = coreGlow * (0.15 / (rad * rad + 0.01));\n"
        "glowTint = vec3(1.0, 0.9, 0.75);\n"
        "col = col + glowTint * core * 0.15;\n"
        "starP = vec2(uv.x * aspect, uv.y) * starDensity;\n"
        "starCell = floor(starP);\n"
        "starF = fract(starP) - 0.5;\n"
        "starHash = fract(sin(dot(starCell, vec2(12.9898, 78.233))) * 43758.5453);\n"
        "starHash2 = fract(sin(dot(starCell, vec2(39.346, 11.135))) * 53758.5453);\n"
        "starOffset = vec2(starHash - 0.5, starHash2 - 0.5) * 0.7;\n"
        "starDist = length(starF - starOffset);\n"
        "starPresence = smoothstep(0.94, 1.0, starHash2);\n"
        "twinkle = 0.5 + 0.5 * sin(t * 3.0 + starHash * 30.0);\n"
        "starDot = (1.0 - smoothstep(0.0, 0.12, starDist)) * starPresence * (0.5 + 0.5 * twinkle);\n"
        "col = col + vec3(1.0) * starDot;" },
      { "Bioluminescent Jellyfish",
        "param float pulseSpeed = 1.6 [0.5, 4.0];\n"
        "param float tentacles = 8.0 [4.0, 16.0];\n"
        "param float glow = 1.2 [0.2, 3.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "pulse = sin(t * pulseSpeed) * 0.06;\n"
        "bellP = p - vec2(0.0, 0.1);\n"
        "bellD = length(vec2(bellP.x * 1.3, bellP.y * (1.0 + pulse)));\n"
        "bellMask = smoothstep(0.24, 0.22, bellD) * step(-0.05, bellP.y);\n"
        "rim = (smoothstep(0.23, 0.20, bellD) - smoothstep(0.20, 0.16, bellD)) * step(-0.05, bellP.y);\n"
        "tentX = p.x + sin(p.y * 14.0 + t * pulseSpeed * 1.5) * 0.035 * (0.1 - p.y);\n"
        "tentWave = sin(tentX * tentacles * 20.0) * step(p.y, 0.08) * step(-0.45, p.y);\n"
        "tentMask = smoothstep(0.85, 0.98, tentWave) * (1.0 - smoothstep(-0.45, 0.3, p.y)) * (1.0 - smoothstep(0.15, 0.19, abs(p.x)));\n"
        "deepBlue = vec3(0.02, 0.04, 0.1);\n"
        "neonCyan = vec3(0.1, 0.85, 0.95);\n"
        "magenta = vec3(0.9, 0.2, 0.8);\n"
        "jellyCol = mix(neonCyan, magenta, bellD * 3.5) * glow;\n"
        "col = deepBlue + jellyCol * (bellMask * 0.6 + rim * 0.9 + tentMask * 0.85);" },
      { "Nautilus Golden Spiral",
        "param float turns = 4.0 [1.0, 8.0];\n"
        "param float expansion = 0.306 [0.1, 0.6];\n"
        "param float iridSpeed = 1.0 [0.0, 4.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "r = length(p);\n"
        "theta = atan2(p.y, p.x);\n"
        "spiralCoord = (log(max(r, 0.001)) / expansion - theta) / 6.2831853;\n"
        "# a whole number of arms, so the two sides of the atan2 wrap meet\n"
        "chamber = fract(spiralCoord * max(1.0, floor(turns * expansion + 0.5)));\n"
        "chamberEdge = smoothstep(0.0, 0.08, chamber) * smoothstep(1.0, 0.92, chamber);\n"
        "irid = 0.5 + 0.5 * sin(chamber * 12.0 + t * iridSpeed + theta);\n"
        "shellCol = vec3(0.85 + 0.15 * irid, 0.65 + 0.25 * sin(chamber * 6.28), 0.45 + 0.4 * irid);\n"
        "col = shellCol * chamberEdge * smoothstep(0.02, 0.06, r) * smoothstep(0.55, 0.48, r);" },
      { "Physarum Slime Mold",
        "param float density = 12.0 [4.0, 30.0];\n"
        "param float pulseSpeed = 2.0 [0.2, 5.0];\n"
        "param float glow = 1.4 [0.2, 3.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "r = length(p);\n"
        "v1 = sin(p.x * density + sin(p.y * density * 0.8 + t * 0.5));\n"
        "v2 = cos(p.y * density + cos(p.x * density * 0.8 - t * 0.4));\n"
        "veins = abs(v1 * v2);\n"
        "branch = 1.0 - smoothstep(0.0, 0.12, veins);\n"
        "pulse = sin(r * 25.0 - t * pulseSpeed) * 0.5 + 0.5;\n"
        "slimeYellow = vec3(0.85, 0.95, 0.15) * glow;\n"
        "col = slimeYellow * branch * (0.6 + 0.4 * pulse) + vec3(0.01, 0.03, 0.01);" },
      { "Ferrofluid Spikes",
        "param float spikes = 10.0 [4.0, 20.0];\n"
        "param float spikeLen = 0.18 [0.05, 0.4];\n"
        "param float sharpness = 8.0 [2.0, 20.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "r = length(p);\n"
        "theta = atan2(p.y, p.x);\n"
        "spikeMod = pow(abs(sin(theta * (spikes * 0.5))), sharpness) * spikeLen;\n"
        "bodyR = 0.22 + spikeMod;\n"
        "iso = smoothstep(bodyR + 0.015, bodyR - 0.015, r);\n"
        "spec = pow(max(0.0, 1.0 - abs(r - bodyR * 0.7) * 5.0), 3.0);\n"
        "darkFluid = vec3(0.05, 0.06, 0.08);\n"
        "highlight = vec3(0.8, 0.85, 0.95) * spec;\n"
        "col = mix(vec3(0.12, 0.13, 0.15), darkFluid + highlight, iso);" },
      { "Super-Formula Floral Mandala",
        "param float petals = 6.0 [3.0, 16.0];\n"
        "param float speed = 0.8 [0.0, 3.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "r = length(p);\n"
        "theta = atan2(p.y, p.x) + t * speed * 0.3;\n"
        "petalR = 0.25 + 0.12 * cos(theta * petals) + 0.06 * cos(theta * petals * 2.0 - t * speed);\n"
        "ring = abs(r - petalR);\n"
        "mandala = smoothstep(0.025, 0.005, ring);\n"
        "core = smoothstep(0.06, 0.02, r);\n"
        "hue = theta / 6.2831853 + t * 0.1;\n"
        "mandalaCol = vec3(0.5 + 0.5 * sin(hue * 6.28), 0.5 + 0.5 * sin(hue * 6.28 + 2.1), 0.5 + 0.5 * sin(hue * 6.28 + 4.2));\n"
        "col = mandalaCol * (mandala + core);" },
      { "Cybernetic Skull Hologram",
        "param float scanSpeed = 3.0 [0.5, 8.0];\n"
        "param float glow = 1.3 [0.3, 3.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "craniumD = length(vec2(p.x * 1.15, (p.y - 0.06) * 1.0));\n"
        "cranium = smoothstep(0.24, 0.22, craniumD);\n"
        "jaw = step(abs(p.x), 0.12) * step(-0.25, p.y) * step(p.y, -0.05);\n"
        "skullBase = max(cranium, jaw);\n"
        "eyeL = length(p - vec2(-0.08, 0.02));\n"
        "eyeR = length(p - vec2(0.08, 0.02));\n"
        "eyes = smoothstep(0.05, 0.038, min(eyeL, eyeR));\n"
        "noseD = length(vec2(p.x * 1.8, p.y + 0.05));\n"
        "nose = smoothstep(0.035, 0.025, noseD);\n"
        "teeth = step(abs(p.x), 0.09) * step(-0.22, p.y) * step(p.y, -0.16) * (0.5 + 0.5 * sin(p.x * 140.0));\n"
        "skullShape = clamp(skullBase - eyes - nose - teeth * 0.6, 0.0, 1.0);\n"
        "scan = 0.75 + 0.25 * sin(p.y * 180.0 + t * scanSpeed);\n"
        "holoCyan = vec3(0.1, 0.95, 0.85) * glow;\n"
        "col = holoCyan * skullShape * scan + eyes * vec3(1.0, 0.2, 0.2) * 1.5;" },
      { "Retro Synthwave Grid",
        "param float speed = 1.5 [0.1, 5.0];\n"
        "param float sunSize = 0.28 [0.1, 0.5];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "isSky = step(0.0, p.y);\n"
        "sunD = length(p - vec2(0.0, 0.12));\n"
        "sunStripe = step(0.35, fract(p.y * 30.0));\n"
        "sunMask = (1.0 - smoothstep(sunSize - 0.01, sunSize, sunD)) * isSky * (if(p.y < 0.12, sunStripe, 1.0));\n"
        "sunCol = mix(vec3(1.0, 0.85, 0.1), vec3(1.0, 0.15, 0.5), clamp((0.12 - p.y) * 4.0, 0.0, 1.0));\n"
        "groundP = vec2(p.x / max(-p.y, 0.005), 1.0 / max(-p.y, 0.005) + t * speed);\n"
        "gridX = 1.0 - smoothstep(0.0, 0.08, abs(fract(groundP.x * 2.0) - 0.5));\n"
        "gridY = 1.0 - smoothstep(0.0, 0.08, abs(fract(groundP.y * 0.8) - 0.5));\n"
        "grid = max(gridX, gridY) * (1.0 - isSky) * smoothstep(0.0, 0.15, -p.y);\n"
        "gridCol = vec3(0.0, 0.9, 1.0);\n"
        "skyGradient = mix(vec3(0.08, 0.02, 0.15), vec3(0.35, 0.05, 0.3), clamp(p.y * 2.0, 0.0, 1.0));\n"
        "col = mix(skyGradient, sunCol, sunMask) + gridCol * grid;" },
      { "Japanese Great Wave",
        "param float waveHeight = 0.25 [0.05, 0.6];\n"
        "param float speed = 1.2 [0.1, 4.0];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "waveY = sin(p.x * 5.0 - t * speed) * waveHeight + sin(p.x * 12.0 + t * speed * 0.7) * 0.06 - 0.05;\n"
        "foam = sin(p.x * 35.0 - t * speed * 2.0) * 0.03;\n"
        "isWater = step(p.y, waveY);\n"
        "isFoam = step(p.y, waveY + foam) * (1.0 - isWater);\n"
        "deepIndigo = vec3(0.06, 0.18, 0.38);\n"
        "cerulean = vec3(0.2, 0.55, 0.75);\n"
        "whiteFoam = vec3(0.95, 0.98, 1.0);\n"
        "waterCol = mix(deepIndigo, cerulean, clamp((p.y + 0.5) / 0.8, 0.0, 1.0));\n"
        "skyCream = vec3(0.92, 0.90, 0.82);\n"
        "col = mix(skyCream, waterCol, isWater) + whiteFoam * isFoam;" },
      // --- Wave 3: cellular automata. Both are one scalar state cell read
      // at neighbouring pixels, so the cell size is one output pixel. ---
      { "Game of Life",
        "param float every = 4.0 [1.0, 30.0];\n"
        "param float seed = 0.3 [0.05, 0.6];\n"
        "state float L = 0 [wrap];\n"
        "d = 1.0 / res;\n"
        "n = L(uv + vec2(d.x, 0.0)) + L(uv - vec2(d.x, 0.0)) + L(uv + vec2(0.0, d.y)) + L(uv - vec2(0.0, d.y))"
        " + L(uv + d) + L(uv - d) + L(uv + vec2(d.x, -d.y)) + L(uv + vec2(-d.x, d.y));\n"
        "h = fract(sin(dot(uv, vec2(12.9898, 78.233))) * 43758.5453);\n"
        "first = 1.0 - step(0.5, age);\n"
        // Born on 3, survives on 2 or 3. Neighbour counts are exact integers
        // in the float cell, so the +-0.5 windows are safe.
        "born = step(2.5, n) * (1.0 - step(3.5, n));\n"
        "live = step(1.5, n) * (1.0 - step(3.5, n));\n"
        "next = mix(born, live, L);\n"
        // Advance only every `every` frames so the generations stay readable.
        "tick = 1.0 - step(0.5 / every, fract(frame / every));\n"
        "L = mix(L, next, tick);\n"
        "L = mix(L, step(1.0 - seed, h), first);\n"
        "col = vec3(L) * vec3(0.9, 1.0, 0.8) + (1.0 - L) * vec3(0.02, 0.03, 0.06);" },
      { "Smooth Life (Lenia-lite)",
        "param float mu = 0.22 [0.05, 0.4];\n"
        "param float sigma = 0.06 [0.005, 0.15];\n"
        "param float rate = 0.1 [0.01, 0.4];\n"
        "param float radius = 8.0 [2.0, 14.0];\n"
        "param float seed = 0.6 [0.1, 1.0];\n"
        "state float A = 0 [wrap];\n"
        "d = 1.0 / res;\n"
        // 16-tap ring kernel: two rings of 8 at 0.5r and r, averaged. A cheap
        // stand-in for Lenia's smooth ring so it stays inside the fetch budget.
        "r1 = radius * 0.5;\n"
        "r2 = radius;\n"
        "k = vec2(0.7071, 0.7071);\n"
        "u = A(uv + vec2(r1, 0.0) * d) + A(uv - vec2(r1, 0.0) * d) + A(uv + vec2(0.0, r1) * d) + A(uv - vec2(0.0, r1) * d)"
        " + A(uv + k * r1 * d) + A(uv - k * r1 * d) + A(uv + vec2(k.x, -k.y) * r1 * d) + A(uv + vec2(-k.x, k.y) * r1 * d)"
        " + A(uv + vec2(r2, 0.0) * d) + A(uv - vec2(r2, 0.0) * d) + A(uv + vec2(0.0, r2) * d) + A(uv - vec2(0.0, r2) * d)"
        " + A(uv + k * r2 * d) + A(uv - k * r2 * d) + A(uv + vec2(k.x, -k.y) * r2 * d) + A(uv + vec2(-k.x, k.y) * r2 * d);\n"
        "u = u / 16.0;\n"
        // Gaussian growth: positive near mu, negative elsewhere.
        "g = 2.0 * exp(-((u - mu) * (u - mu)) / (2.0 * sigma * sigma)) - 1.0;\n"
        // Seed with soft blobs (low-frequency waves), not per-pixel noise:
        // noise averages to a flat field under the ring kernel and never organises.
        "h = 0.5 + 0.5 * sin(uv.x * 40.0 + 3.0 * sin(uv.y * 23.0)) * sin(uv.y * 37.0 + 2.0 * sin(uv.x * 29.0));\n"
        "first = 1.0 - step(0.5, age);\n"
        "A = clamp(A + rate * g, 0.0, 1.0);\n"
        "A = mix(A, h * h * seed, first);\n"
        "col = vec3(A * 1.4, A * A * 2.0 + 0.03, 0.3 + A * 0.6);" },
      { "Spiral Feedback Illusion",
        "param float speed = 1.0 [0.0, 5.0];\n"
        "param float freq = 10.0 [1.0, 30.0];\n"
        "param float arms = 5.0 [1.0, 12.0];\n"
        "param float warp = 1.0 [0.0, 3.0];\n"
        "param float rate = 0.9 [0.5, 0.999];\n"
        "state float A = 0 [wrap];\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "d = length(p);\n"
        "ang = atan2(p.y, p.x);\n"
        "spiral = sin(ang * arms + d * freq - t * speed);\n"
        "fresh = step(0.0, spiral);\n"
        // Reading the state cell offset along its own spiral arm (rather than
        // straight back at itself) is what makes the pattern feed back into a
        // rotating hypnotic spiral instead of a static black/white pinwheel.
        "prev = A(uv + p * warp * 0.05);\n"
        "A = clamp(fresh * 0.5 + prev * rate, 0.0, 1.0);\n"
        "bw = step(0.5, A);\n"
        "col = vec3(bw);" },
      // 1 stateful box (real physics: wall bounce + collision against the
      // other 8) plus 8 analytic Lissajous boxes. Pixel state tops out at 4
      // scalar floats total in this build (posX/posY/velX/velY), so every
      // additional "object" has to be a closed-form function of t instead of
      // its own state cell - see field-pixel-presets SKILL.md S6.
      { "Bouncing Boxes Collision",
        "param float speed = 1.0 [0.1, 3.0];\n"
        "param float boxSize = 0.05 [0.02, 0.1];\n"
        "state float posX = 0.15;\n"
        "state float posY = 0.1;\n"
        "state float velX = 0.35;\n"
        "state float velY = 0.28;\n"
        "pos = vec2(posX, posY);\n"
        "vel = vec2(velX, velY);\n"
        "s = boxSize;\n"
        "boundX = 0.5 * aspect - s;\n"
        "boundY = 0.5 - s;\n"
        "hitWallX = step(boundX, abs(pos.x + vel.x * dt * speed));\n"
        "hitWallY = step(boundY, abs(pos.y + vel.y * dt * speed));\n"
        "vel = vec2(vel.x * (1.0 - 2.0 * hitWallX), vel.y * (1.0 - 2.0 * hitWallY));\n"
        "cA = vec2(0.3 * sin(t * 0.9), 0.22 * cos(t * 1.3));\n"
        "cB = vec2(0.28 * cos(t * 0.7 + 1.0), 0.24 * sin(t * 1.1 + 2.0));\n"
        "cC = vec2(0.25 * sin(t * 1.4 + 3.0), 0.3 * cos(t * 0.6 + 1.5));\n"
        "cD = vec2(0.32 * cos(t * 0.5 + 2.5), 0.18 * sin(t * 1.6 + 0.5));\n"
        "cE = vec2(0.2 * sin(t * 1.1 + 4.0), 0.28 * cos(t * 0.8 + 3.5));\n"
        "cF = vec2(0.3 * cos(t * 1.3 + 1.7), 0.2 * sin(t * 0.9 + 2.9));\n"
        "cG = vec2(0.22 * sin(t * 0.8 + 0.3), 0.26 * cos(t * 1.5 + 1.2));\n"
        "cH = vec2(0.27 * cos(t * 1.0 + 3.3), 0.22 * sin(t * 1.2 + 0.8));\n"
        "hitA = step(abs(pos.x - cA.x), 2.0 * s) * step(abs(pos.y - cA.y), 2.0 * s);\n"
        "hitB = step(abs(pos.x - cB.x), 2.0 * s) * step(abs(pos.y - cB.y), 2.0 * s);\n"
        "hitC = step(abs(pos.x - cC.x), 2.0 * s) * step(abs(pos.y - cC.y), 2.0 * s);\n"
        "hitD = step(abs(pos.x - cD.x), 2.0 * s) * step(abs(pos.y - cD.y), 2.0 * s);\n"
        "hitE = step(abs(pos.x - cE.x), 2.0 * s) * step(abs(pos.y - cE.y), 2.0 * s);\n"
        "hitF = step(abs(pos.x - cF.x), 2.0 * s) * step(abs(pos.y - cF.y), 2.0 * s);\n"
        "hitG = step(abs(pos.x - cG.x), 2.0 * s) * step(abs(pos.y - cG.y), 2.0 * s);\n"
        "hitH = step(abs(pos.x - cH.x), 2.0 * s) * step(abs(pos.y - cH.y), 2.0 * s);\n"
        "sumHit = hitA + hitB + hitC + hitD + hitE + hitF + hitG + hitH;\n"
        "anyHit = step(0.5, sumHit);\n"
        "vel = vel * (1.0 - 2.0 * anyHit);\n"
        "pos = pos + vel * dt * speed;\n"
        "posX = pos.x;\n"
        "posY = pos.y;\n"
        "velX = vel.x;\n"
        "velY = vel.y;\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);\n"
        "box0 = step(max(abs(p.x - pos.x), abs(p.y - pos.y)), s);\n"
        "boxA = step(max(abs(p.x - cA.x), abs(p.y - cA.y)), s);\n"
        "boxB = step(max(abs(p.x - cB.x), abs(p.y - cB.y)), s);\n"
        "boxC = step(max(abs(p.x - cC.x), abs(p.y - cC.y)), s);\n"
        "boxD = step(max(abs(p.x - cD.x), abs(p.y - cD.y)), s);\n"
        "boxE = step(max(abs(p.x - cE.x), abs(p.y - cE.y)), s);\n"
        "boxF = step(max(abs(p.x - cF.x), abs(p.y - cF.y)), s);\n"
        "boxG = step(max(abs(p.x - cG.x), abs(p.y - cG.y)), s);\n"
        "boxH = step(max(abs(p.x - cH.x), abs(p.y - cH.y)), s);\n"
        "mask = clamp(box0 + boxA + boxB + boxC + boxD + boxE + boxF + boxG + boxH, 0.0, 1.0);\n"
        "bg = vec3(0.03, 0.03, 0.06);\n"
        "fg = vec3(0.95 - 0.5 * anyHit, 0.55 + 0.4 * anyHit, 0.85);\n"
        "col = mix(bg, fg, mask);" },
      { "Organic Liquid Warp",
        "param float scale = 3.0 [0.5, 8.0];\n"
        "param float speed = 0.5 [0.05, 2.0];\n"
        "param float warp = 1.5 [0.2, 4.0];\n"
        "param float hue = 0.0 [0.0, 1.0];\n"
        "p = vec2(uv.x * aspect, uv.y) * scale;\n"
        // Three rounds of domain warping (each round feeds the previous
        // round's warped coordinate back into the next) is what turns plain
        // sine ripples into liquid-looking flow instead of a static grid.
        "w1 = vec2(sin(p.y * 1.3 + t * speed), cos(p.x * 1.1 - t * speed * 0.8));\n"
        "p1 = p + w1 * warp;\n"
        "w2 = vec2(sin(p1.y * 1.7 - t * speed * 0.6), cos(p1.x * 1.5 + t * speed * 0.9));\n"
        "p2 = p1 + w2 * warp * 0.6;\n"
        "w3 = vec2(sin(p2.y * 2.1 + t * speed * 1.1), cos(p2.x * 1.9 - t * speed * 0.7));\n"
        "p3 = p2 + w3 * warp * 0.35;\n"
        "field1 = sin(p3.x * 1.3 + p3.y * 0.7);\n"
        "field2 = cos(p3.x * 0.6 - p3.y * 1.4 + t * speed * 0.3);\n"
        "liquid = field1 * 0.6 + field2 * 0.4;\n"
        "pc = liquid * 0.5 + 0.5 + hue;\n"
        // Inigo Quilez cosine palette: base + amp * cos(2pi * (freq * pc + phase)).
        "colA = vec3(0.5, 0.45, 0.55);\n"
        "colB = vec3(0.45, 0.4, 0.5);\n"
        "colC = vec3(1.0, 0.9, 0.7);\n"
        "colD = vec3(0.1, 0.35, 0.55);\n"
        "base = colA + colB * cos(6.283185 * (colC * pc + colD));\n"
        "highlight = pow(clamp(liquid - 0.6, 0.0, 1.0) * 2.5, 3.0);\n"
        "col = base + vec3(highlight);" }
   };
   return kPresets;
}

const std::vector<std::string>& FieldPixelNode::PresetNames()
{
   static std::vector<std::string> kNames;
   if (kNames.empty())
   {
      for (const auto& p : Presets())
         kNames.push_back(p.name);
      for (const auto& p : MaterialPresets())
         kNames.push_back(std::string("Material: ") + p.name);
   }
   return kNames;
}

const std::vector<FieldPixelNode::Preset>& FieldPixelNode::MaterialPresets()
{
   static const std::vector<Preset> kRecipes = {
#define FLD_RECIPE(name, code) { name, code },
#include "FieldMaterialRecipes.h"
#undef FLD_RECIPE
   };
   return kRecipes;
}

void FieldPixelNode::LoadPreset(int index)
{
   const auto& p = Presets();
   const auto& m = MaterialPresets();
   if (index >= 0 && index < (int)p.size())
   {
      code = p[index].code;
      domain = 0;
      if (Apply())
         mParamTable.ResetDeclaredToDefaults(); // a preset starts at its own declared values
   }
   else if (index >= (int)p.size() && index < (int)(p.size() + m.size()))
   {
      code = m[index - p.size()].code;
      domain = 1;
      if (Apply())
         mParamTable.ResetDeclaredToDefaults(); // a preset starts at its own declared values
   }
}

Field::DeviceFile FieldPixelNode::ToDeviceFile() const
{
   Field::DeviceFile device;
   device.domain = "pixel";
   device.code = code;
   for (const auto& p : mParamTable.Params())
   {
      if (p.isDeclared)
         device.params[p.name] = p.value;
   }
   device.nodeSettings["width"] = (double)width;
   device.nodeSettings["height"] = (double)height;
   device.nodeSettings["animate"] = animate ? 1.0 : 0.0;
   return device;
}

void FieldPixelNode::LoadDeviceFile(const Field::DeviceFile& device)
{
   code = device.code;
   auto itW = device.nodeSettings.find("width");
   if (itW != device.nodeSettings.end())
      width = (float)itW->second;
   auto itH = device.nodeSettings.find("height");
   if (itH != device.nodeSettings.end())
      height = (float)itH->second;
   auto itA = device.nodeSettings.find("animate");
   if (itA != device.nodeSettings.end())
      animate = itA->second != 0.0;
   if (Apply())
      mParamTable.ResetDeclaredToDefaults(); // params the file omits start at their defaults
   for (const auto& kv : device.params)
   {
      Field::ParamEntry* p = mParamTable.Find(kv.first);
      if (p != nullptr)
         p->value = kv.second;
   }
}

FieldPixelNode::FieldPixelNode()
{
   code = Presets()[0].code;
}

struct FieldPixelNode::MatPreview
{
   GeometryNode sphere;
   MaterialNode mat;
   Render3DNode render;
};

FieldPixelNode::~FieldPixelNode()
{
   if (mProgram != 0)
   {
      glDeleteProgram(mProgram);
      mProgram = 0;
   }
}

// The ping-pong pair holds STATE, not picture. A state kernel renders its
// colour into mOut on a second pass, so `col` means the same thing whether or
// not the kernel declares state cells.
unsigned int FieldPixelNode::GetOutputTexture()
{
   if (domain == 1)
      return mPreview ? mPreview->render.GetOutputTexture() : 0;
   return GLUtil::FboTexture(mOut);
}
unsigned int FieldPixelNode::GetOutputTexture(int index)
{
   if (index == 1 && exposeAuxTexture && !mIR.declaredStates.empty())
      return mState.CurrentOutputTexture();
   return index == 0 ? GetOutputTexture() : 0;
}
int FieldPixelNode::GetOutputWidth() const { return domain == 1 ? (mPreview ? mPreview->render.GetOutputWidth() : 0) : mOut.w; }
int FieldPixelNode::GetOutputHeight() const { return domain == 1 ? (mPreview ? mPreview->render.GetOutputHeight() : 0) : mOut.h; }

const std::vector<std::string>& FieldPixelNode::DomainNames()
{
   static const std::vector<std::string> kNames = { "Image", "Material" };
   return kNames;
}

// Row 3.4: the first 16 params are live (MaterialParams, carried per material to the shader), so moving them keeps
// the id and the shaders; params past 16 are baked, and a new value there is a new id.
std::string FieldPixelNode::LastError() const
{
   if (!mLastError.empty() || domain != 1 || mMatId == 0)
      return mLastError;
   return Field::MaterialProgramError(mMatId);
}

void FieldPixelNode::MaterialParams(float out[16]) const
{
   for (int i = 0; i < 16; i++) out[i] = 0.0f;
   const size_t n = std::min(mIR.declaredParams.size(), (size_t)Field::kMaterialLiveParams);
   for (size_t i = 0; i < n; i++)
   {
      const auto& p = mIR.declaredParams[i];
      const Field::ParamEntry* e = mParamTable.Find(p.name);
      out[i] = e ? e->value : (float)p.defaultValue;
   }
}

int FieldPixelNode::MaterialProgramId() const
{
   return (domain == 1 && Field::MaterialProgramError(mMatId).empty()) ? mMatId : 0;
}

void FieldPixelNode::RefreshMaterialProgram()
{
   std::vector<float> values;
   values.reserve(mIR.declaredParams.size());
   for (const auto& p : mIR.declaredParams)
   {
      const Field::ParamEntry* e = mParamTable.Find(p.name);
      values.push_back(e ? e->value : (float)p.defaultValue);
   }
   if (mMatTried && values == mMatValues)
      return;
   mMatTried = true;
   std::string err;
   const int id = Field::RegisterMaterialProgram(code, values, err);
   mMatValues = values;
   mMatId = id;
   if (id == 0)
      mLastError = err;
   else
      mLastError.clear();
}

bool FieldPixelNode::Apply()
{
   pinRefusal.clear();
   std::vector<Field::Token> tokens;
   Field::FieldError lexErr;
   if (!Field::Lex(code, tokens, lexErr))
   {
      mLastError = "line " + std::to_string(lexErr.span.line) + ", col " + std::to_string(lexErr.span.col) + ": " + lexErr.message;
      return false;
   }

   Field::AstNodePtr ast;
   Field::FieldError parseErr;
   if (!Field::ParseProgram(tokens, ast, parseErr))
   {
      mLastError = "line " + std::to_string(parseErr.span.line) + ", col " + std::to_string(parseErr.span.col) + ": " + parseErr.message;
      return false;
   }

   Field::PixelIRProgram ir;
   Field::FieldError irErr;
   const Field::PixelProgramKind kind = domain == 1 ? Field::PixelProgramKind::Material : Field::PixelProgramKind::Image;
   if (!Field::LowerPixelProgramToIR(ast, ir, irErr, kind))
   {
      mLastError = "line " + std::to_string(irErr.span.line) + ", col " + std::to_string(irErr.span.col) + ": " + irErr.message;
      mMatId = 0;
      mMatApplied = false;
      return false;
   }

   // Material domain (row 1.3): no picture of its own. The program is compiled into the Render 3D shaders through
   // Field::RegisterMaterialProgram; the GL image program is dropped so nothing renders here.
   if (domain == 1)
   {
      if (mProgram != 0)
      {
         glDeleteProgram(mProgram);
         mProgram = 0;
      }
      mIR = std::move(ir);
      mEmitResult = Field::GlslEmitResult();
      mParamTable.Reconcile(mIR.declaredParams, mNodeIndex, mNotice);
      mMatApplied = true;
      mMatId = 0;
      mMatTried = false;
      mLastError.clear();
      RefreshMaterialProgram();
      return mMatId != 0;
   }
   mMatApplied = false;
   mMatId = 0;

   // Emit and compile against LOCALS. Keeping the last working program means
   // keeping the IR and uniform table that describe it too: if mIR were swapped
   // here and the compile then failed, the old program would keep running while
   // every uniform location read -1 (so params and hoisted values froze) and
   // GetOutputTexture() could flip between mOut and the state bank.
   Field::GlslEmitResult emit = Field::EmitGlsl(ir);
   if (!emit.error.empty())
   {
      mLastError = emit.error;
      return false;
   }

   std::string compileErr;
   unsigned int program = GLUtil::CompileProgram(emit.source.c_str(), &compileErr);
   if (program == 0)
   {
      mLastError = compileErr;
      return false;
   }

   // Dynamic pins, Phase 2b (build step 13, §5.1): reconcile the declared
   // output/input pin tables against this compile's LOCAL `ir` (not yet
   // swapped into mIR) - a refusal here must leave mIR/mProgram untouched,
   // same "keep last working program" discipline as a GLSL compile error
   // above. Must run before the mProgram/mIR commit below.
   {
      std::vector<Field::DeclaredPin> declOut, declIn;
      for (const auto& d : ir.declaredOutputs)
         declOut.push_back({ d.name, d.typeName, Field::DomainToString(d.domain), true });
      for (const auto& d : ir.declaredInputs)
         declIn.push_back({ d.name, d.typeName, Field::DomainToString(d.domain), false });

      std::string pinNotice, pinRefusalMsg;
      bool outOk = Field::ReconcileFieldPins(mOutputPins, declOut, mNodeIndex, NativeOutputCount(), pinNotice, pinRefusalMsg);
      bool inOk = outOk && Field::ReconcileFieldPins(mInputPins, declIn, mNodeIndex, /*nativeCount=*/1, pinNotice, pinRefusalMsg);
      if (!outOk || !inOk)
      {
         glDeleteProgram(program);
         mLastError = pinRefusalMsg;
         pinRefusal = pinRefusalMsg;
         return false;
      }
      if (!pinNotice.empty())
         mNotice = pinNotice;
   }

   if (mProgram != 0)
      glDeleteProgram(mProgram);
   mProgram = program;
   mIR = std::move(ir);
   mEmitResult = std::move(emit);
   mParamTable.Reconcile(mIR.declaredParams, mNodeIndex, mNotice);
   mLastError.clear();

   // Cache uniform locations once
   mLocRes = glGetUniformLocation(mProgram, "fld_res");
   mLocT = glGetUniformLocation(mProgram, "fld_t");
   mLocDt = glGetUniformLocation(mProgram, "fld_dt");
   mLocFrame = glGetUniformLocation(mProgram, "fld_frame");
   mLocAge = glGetUniformLocation(mProgram, "fld_age");
   mLocSrcTex = glGetUniformLocation(mProgram, "fld_srcTex");
   mLocSrcAlpha = glGetUniformLocation(mProgram, "fld_srcAlpha");
   mLocOutMode = glGetUniformLocation(mProgram, "fld_outMode");
   mLocStateBank0 = glGetUniformLocation(mProgram, "fld_s_bank0");

   mUniformLocs.clear();
   for (auto& slot : mEmitResult.uniforms)
   {
      slot.location = glGetUniformLocation(mProgram, slot.name.c_str());
      mUniformLocs.push_back(slot.location);
   }

   return true;
}

static unsigned int GetDefaultBlackTexture()
{
   static unsigned int sBlackTex = 0;
   if (sBlackTex == 0)
   {
      glGenTextures(1, &sBlackTex);
      glBindTexture(GL_TEXTURE_2D, sBlackTex);
      unsigned char black[4] = { 0, 0, 0, 0 };
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, black);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      glBindTexture(GL_TEXTURE_2D, 0);
   }
   return sBlackTex;
}

// What a kernel reads as `frame`. An offline run of the open piece numbers its frames from a round number up
// (OfflineRun::Step): only the count since its start may show, or the same second would differ from one run to the next.
static int KernelFrame(int frameId)
{
   constexpr int kOffline = 1 << 29, kInRun = (1 << 16) - 1;
   return frameId >= kOffline ? frameId & kInRun : frameId;
}

void FieldPixelNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;

   if (domain == 1)
   {
      if (!mMatApplied && mLastError.empty())
         Apply();
      else if (mMatApplied)
         RefreshMaterialProgram();
      if (MaterialProgramId() != 0)
      {
         if (!mPreview)
         {
            mPreview = std::make_unique<MatPreview>();
            const auto& names = GeometryNode::ShapeNames();
            for (size_t i = 0; i < names.size(); i++)
               if (names[i] == "Sphere")
                  mPreview->sphere.shape = (int)i;
            mPreview->mat.input = &mPreview->sphere;
            mPreview->mat.FieldInput().Connect(this);
            Render3DNode& r = mPreview->render;
            r.geometry[0] = &mPreview->mat;
            r.width = r.height = 384.0f;
            r.envAsBackground = false;
            r.bgOpacity = 0.0f;
            r.camAzimuth = 0.0f;
            r.camElevation = 15.0f;
            r.camDistance = 2.6f;
         }
         mPreview->render.CookIfNeeded(frameId);
      }
      return;
   }
   if (mMatApplied) // switched back to Image without an Apply
   {
      mMatApplied = false;
      mMatId = 0;
      Apply();
   }
   if (mProgram == 0 && mLastError.empty())
      Apply();
   if (mProgram == 0)
      return;

   // Transport reset check
   unsigned long long currentEpoch = Transport::Instance().ResetEpoch();
   if (currentEpoch != mLastResetEpoch)
   {
      mState.Reset();
      mLastEvalT = -1.0f;   // the time since the last frame means nothing across a jump
      mLastResetEpoch = currentEpoch;
   }

   const int w = GLUtil::TargetSide(width, 4);
   const int h = GLUtil::TargetSide(height, 4);

   const float clock = animate ? (float)Transport::Instance().Seconds() : 0.0f;
   const float dt = (mLastEvalT >= 0.0f) ? (float)(clock - mLastEvalT) : (1.0f / 60.0f);
   mLastEvalT = clock;

   // Evaluate hoisted prologue values on CPU
   std::unordered_map<std::string, double> env;
   std::vector<float> hoistedValues(mIR.prologue.size(), 0.0f);
   for (size_t i = 0; i < mIR.prologue.size(); i++)
   {
      const auto& stmt = mIR.prologue[i];
      if (stmt->rvalueExpr)
      {
         double val = EvalPrologueNode(stmt->rvalueExpr, (double)clock, (double)dt, KernelFrame(frameId), mParamTable, env);
         env[stmt->assignTarget] = val;
         hoistedValues[i] = (float)val;
      }
   }

   // A declared `input pixel image` pin (bound to fld_srcTex/`src` by
   // GlslBackend - see EmitNode's Variable case) reads whatever is patched
   // into DeclaredImageInput(0). No pin, no connection, or a source that
   // isn't cooked yet all fall back to the same black/alpha-0 texture an
   // unconnected pin always read.
   unsigned int srcTex = GetDefaultBlackTexture();
   float srcAlpha = 0.0f;
   if (DeclaredImageInputCount() > 0)
   {
      ImageCable* input = DeclaredImageInput(0);
      if (input && input->IsConnected())
      {
         unsigned int tex = input->Pull(frameId);
         if (tex != 0)
         {
            srcTex = tex;
            srcAlpha = 1.0f;
         }
      }
   }

   auto setupUniforms = [this, w, h, clock, dt, frameId, srcTex, srcAlpha, &hoistedValues]()
   {
      if (mLocRes >= 0) glUniform2f(mLocRes, (float)w, (float)h);
      if (mLocT >= 0) glUniform1f(mLocT, clock);
      if (mLocDt >= 0) glUniform1f(mLocDt, dt);
      if (mLocFrame >= 0) glUniform1i(mLocFrame, KernelFrame(frameId));
      if (mLocAge >= 0) glUniform1f(mLocAge, mStateAge);

      // Input image texture unit 1 (unit 0 is reserved for state ping-pong)
      glActiveTexture(GL_TEXTURE1);
      glBindTexture(GL_TEXTURE_2D, srcTex);
      if (mLocSrcTex >= 0) glUniform1i(mLocSrcTex, 1);
      if (mLocSrcAlpha >= 0) glUniform1f(mLocSrcAlpha, srcAlpha);

      // Set hoisted and param uniforms
      for (size_t i = 0; i < mEmitResult.uniforms.size(); i++)
      {
         const auto& slot = mEmitResult.uniforms[i];
         int loc = slot.location;
         if (loc < 0) continue;

         if (slot.hoistedIndex >= 0 && slot.hoistedIndex < (int)hoistedValues.size())
         {
            glUniform1f(loc, hoistedValues[slot.hoistedIndex]);
         }
         else if (slot.paramIndex >= 0)
         {
            // slot.paramIndex is this compile's own declaration order (an
            // index into GlslBackend's local program.declaredParams), NOT a
            // position in mParamTable - mParamTable is a persistent, name-
            // keyed table that accumulates entries across every preset ever
            // loaded into this node instance (Reconcile only appends/renames,
            // never reorders or removes), so the two indices only happened to
            // line up for a node's very first compile. Look up by name - the
            // same stable key the UI sliders and Reconcile both use - instead
            // of trusting positional alignment between two unrelated arrays.
            if (const Field::ParamEntry* p = mParamTable.Find(slot.varName))
               glUniform1f(loc, p->value);
         }
         else if (slot.varName.rfind("brain.", 0) == 0)
         {
            glUniform1f(loc, Bci::ReadBrainGlobal(slot.varName));
         }
      }

      glActiveTexture(GL_TEXTURE0);
   };

   if (!GLUtil::EnsureFbo(mOut, w, h, GL_RGBA16F))
      return;

   if (mIR.declaredStates.empty())
   {
      GLUtil::RunShaderPass(mOut, mProgram, setupUniforms);
      return;
   }

   // Build step 22 (OPEN-C): a kernel that reads its neighbours is a
   // simulation and integrates for minutes, so its cells go to RGBA32F. A
   // kernel that only reads its own pixel back (trails, feedback) stays on
   // the 16F bank at half the memory.
   mState.Resize(w, h, mEmitResult.usesOffsetReads);
   if (mState.NeedsClear())
   {
      float initVals[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      for (size_t i = 0; i < mIR.declaredStates.size() && i < 4; i++)
      {
         if (!mIR.declaredStates[i].initialValues.empty())
            initVals[i] = mIR.declaredStates[i].initialValues[0];
      }
      mState.ClearBoth(initVals);
      mStateAge = 0.0f;
   }

   // Two passes over the same kernel, both reading the PRE-SWAP state texture
   // so they cannot disagree, because RunShaderPass binds one colour
   // attachment and the kernel has two things to write.
   //   pass 0 -> the ping-pong write target, cells packed into RGBA
   //   pass 1 -> mOut, `col` as the node's visible output
   auto runPass = [&](GLUtil::Fbo& dst, int outMode)
   {
      GLUtil::RunShaderPass(dst, mProgram, [this, &setupUniforms, outMode]()
      {
         mState.BindReadUnits(mProgram, mLocStateBank0);
         setupUniforms();
         if (mLocOutMode >= 0) glUniform1i(mLocOutMode, outMode);
      });
   };

   runPass(mState.WriteFbo(), 0);
   runPass(mOut, 1);

   // Both passes of THIS cook see the same age, so a seed written by the
   // state pass is the same one the display pass shows.
   mStateAge += 1.0f;

   mState.Swap(); // exactly once, after both passes
}
