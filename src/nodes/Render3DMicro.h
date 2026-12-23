#pragma once

// Material's micro-surface: moulded plastic, brushed metal, foam, rubber and skin as solid detail in the object's own
// space, in millimetres, worked out where a ray lands. One source for Metal and GLSL (vec3 is float3 there).
//
// It is solid, not a picture: nothing is unwrapped, tiled or blended from three sides, and the same speck of the
// object always gets the same grain, however the camera moves.
//
// microSurface returns the slope of the surface (xyz: dh / dx in object axes, height and position in the same unit) and,
// in w, the slope variance of the detail a pixel can no longer hold. Each layer of detail fades out between three pixels
// and one pixel wide, and what fades goes into w: the caller adds it to the lobe, so a part seen from far keeps the
// sheen its grain gives it, and nothing flickers as the camera comes closer.
//   mm    - position in the object, millimetres            size - width of the main feature, mm
//   px    - what one pixel covers at the hit, mm            k    - strength, 1 = a slope of about 0.35
//   kind  - 1 moulded plastic, 2 brushed metal (along the object's x), 3 foam, 4 rubber, 5 skin
#define R3D_MICRO_SRC \
   /* measured over 400k points */ \
   "uint microHash(ivec3 p, uint k) {\n" \
   "   uint h = uint(p.x) * 0x8da6b343u + uint(p.y) * 0xd8163841u + uint(p.z) * 0xcb1ab31fu + k * 0x9e3779b9u;\n" \
   "   h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16; return h;\n" \
   "}\n" \
   "float microCorner(ivec3 p, uint k) { return float(microHash(p, k) >> 8) * (2.0 / 16777215.0) - 1.0; }\n" \
   /* Slope of value noise of cell 1 with a quintic blend: the noise has no kinks, so neither has a highlight. */ \
   "vec3 microNoise(vec3 q, uint k) {\n" \
   "   vec3 c = floor(q), f = q - c; ivec3 i = ivec3(c);\n" \
   "   vec3 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0), d = 30.0 * f * f * (f * (f - 2.0) + 1.0);\n" \
   "   float a0 = microCorner(i, k), a1 = microCorner(i + ivec3(1, 0, 0), k), a2 = microCorner(i + ivec3(0, 1, 0), k), a3 = microCorner(i + ivec3(1, 1, 0), k);\n" \
   "   float a4 = microCorner(i + ivec3(0, 0, 1), k), a5 = microCorner(i + ivec3(1, 0, 1), k), a6 = microCorner(i + ivec3(0, 1, 1), k), a7 = microCorner(i + ivec3(1, 1, 1), k);\n" \
   "   vec2 y0 = mix(vec2(a0, a4), vec2(a2, a6), u.y), y1 = mix(vec2(a1, a5), vec2(a3, a7), u.y);\n" \
   "   vec2 z = mix(y0, y1, u.x), dy = mix(vec2(a2 - a0, a6 - a4), vec2(a3 - a1, a7 - a5), u.x);\n" \
   "   vec2 dx = y1 - y0;\n" \
   "   return d * vec3(mix(dx.x, dx.y, u.z), mix(dy.x, dy.y, u.z), z.y - z.x);\n" \
   "}\n" \
   /* The nearest jittered points: 8 cells are enough because a point stays within a quarter of its cell's middle. */ \
   "vec3 microPoint(ivec3 c, uint k) {\n" \
   "   uint h = microHash(c, k);\n" \
   "   return vec3(c) + 0.5 + (vec3(float(h & 1023u), float((h >> 10) & 1023u), float((h >> 20) & 1023u)) / 1023.0 - 0.5) * 0.5;\n" \
   "}\n" \
   /* Round pits that overlap here and there. */ \
   "vec3 microPits(vec3 q, uint k) {\n" \
   "   ivec3 b = ivec3(floor(q - 0.5)); vec3 g = vec3(0.0);\n" \
   "   for (int i = 0; i < 8; i++) {\n" \
   "      vec3 v = q - microPoint(b + ivec3(i & 1, (i >> 1) & 1, i >> 2), k);\n" \
   "      float t = 1.0 - dot(v, v) * (1.0 / 0.5625);\n" /* radius 0.75 */ \
   "      if (t > 0.0) g += t * t * v;\n" \
   "   }\n" \
   "   return g;\n" \
   "}\n" \
   /* Fine creases where two cells meet, flat between them. */ \
   "vec3 microCreases(vec3 q, uint k) {\n" \
   "   ivec3 b = ivec3(floor(q - 0.5)); float d1 = 9.0, d2 = 9.0; vec3 v1 = vec3(0.0), v2 = vec3(0.0);\n" \
   "   for (int i = 0; i < 8; i++) {\n" \
   "      vec3 v = q - microPoint(b + ivec3(i & 1, (i >> 1) & 1, i >> 2), k); float d = dot(v, v);\n" \
   "      if (d < d1) { d2 = d1; v2 = v1; d1 = d; v1 = v; } else if (d < d2) { d2 = d; v2 = v; }\n" \
   "   }\n" \
   "   d1 = sqrt(max(d1, 1e-8)); d2 = sqrt(max(d2, 1e-8));\n" \
   "   float t = 1.0 - (d2 - d1) * 3.0;\n" \
   "   return t > 0.0 ? t * t * (v2 / d2 - v1 / d1) : vec3(0.0);\n" \
   "}\n" \
   /* What is left of a layer whose features are `w` mm wide. */ \
   "float microKeep(float px, float w) { return 1.0 - smoothstep(0.33, 1.0, px / max(w, 1e-6)); }\n" \
   /* Turned so no layer lines up with a flat face of the part or with the layer before it. */ \
   "vec3 microTurn(vec3 p) { return vec3(0.36 * p.x + 0.48 * p.y - 0.8 * p.z, -0.8 * p.x + 0.6 * p.y, 0.48 * p.x + 0.64 * p.y + 0.6 * p.z); }\n" \
   "vec3 microBack(vec3 p) { return vec3(0.36 * p.x - 0.8 * p.y + 0.48 * p.z, 0.48 * p.x + 0.6 * p.y + 0.64 * p.z, -0.8 * p.x + 0.6 * p.z); }\n" \
   /* Each layer is scaled to a slope of 1 along a surface (rms) by the constant beside it: 0.926 noise, 8.57 pits, 1.655 creases, 1.31 lines. */ \
   "vec4 microSurface(int kind, vec3 mm, float size, float k, float px) {\n" \
   "   size = max(size, 1e-3); k *= 0.35;\n" \
   "   vec3 q = microTurn(mm / size), g = vec3(0.0); float lost = 0.0, w, a;\n" \
   "   if (kind == 2) {\n" \
   "      vec3 s = mm / size;\n" /* hairlines: cells 40 and 90 times as long as wide */ \
   "      a = 0.8; w = microKeep(px, size); g += a * w * 1.31 * microNoise(vec3(s.x / 40.0, s.y, s.z) + 17.3, 1u); lost += a * a * (1.0 - w * w);\n" \
   "      a = 0.6; w = microKeep(px, size * 0.4); g += a * w * 1.31 * microNoise(vec3(s.x / 36.0, s.y * 2.5, s.z * 2.5) + 5.1, 2u); lost += a * a * (1.0 - w * w);\n" \
   "      g.x = 0.0;\n" /* the slope along a line is under a fortieth of the slope across it */ \
   "      return vec4(g * k, lost * k * k);\n" \
   "   }\n" \
   "   if (kind == 3) {\n" \
   "      a = 0.92; w = microKeep(px, size); g += a * w * 8.57 * microPits(q, 3u); lost += a * a * (1.0 - w * w);\n" \
   "      a = 0.39; w = microKeep(px, size * 0.3); g += a * w * 0.926 * microNoise(q * 3.3, 4u); lost += a * a * (1.0 - w * w);\n" \
   "   } else if (kind == 4) {\n" \
   "      a = 0.45; w = microKeep(px, size); g += a * w * 0.926 * microNoise(q, 5u); lost += a * a * (1.0 - w * w);\n" \
   "      a = 0.89; w = microKeep(px, size * 0.25); g += a * w * 0.926 * microNoise(microTurn(q) * 4.0, 6u); lost += a * a * (1.0 - w * w);\n" \
   "   } else if (kind == 5) {\n" \
   "      a = 0.85; w = microKeep(px, size * 0.5); g += a * w * 1.655 * microCreases(q, 7u); lost += a * a * (1.0 - w * w);\n" \
   "      a = 0.45; w = microKeep(px, size * 0.2); g += a * w * 1.655 * microCreases(q * 2.6 + 3.7, 8u); lost += a * a * (1.0 - w * w);\n" \
   "      a = 0.27; w = microKeep(px, size * 0.17); g += a * w * 0.926 * microNoise(q * 6.1, 9u); lost += a * a * (1.0 - w * w);\n" \
   "   } else {\n" \
   "      a = 0.72; w = microKeep(px, size); g += a * w * 0.926 * microNoise(q, 10u); lost += a * a * (1.0 - w * w);\n" \
   "      a = 0.55; w = microKeep(px, size * 0.45); g += a * w * 0.926 * microNoise(microTurn(q) * 2.2, 11u); lost += a * a * (1.0 - w * w);\n" \
   "      a = 0.42; w = microKeep(px, size * 0.2); g += a * w * 0.926 * microNoise(q * 5.0 + 9.4, 12u); lost += a * a * (1.0 - w * w);\n" \
   "   }\n" \
   "   return vec4(microBack(g) * k, lost * k * k);\n" \
   "}\n" \
   /* The normal and the roughness (GGX alpha is its square) with the micro-surface on them. c0..c2: the columns of the */ \
   /* normal matrix, which hold the object's axes in the world over its scale; lp: the hit in the object, scene units */ \
   /* (metres); px: a pixel at the hit, scene units; side: -1 when the back of a face is shaded. Returns n, rough. */ \
   "vec4 microApply(vec3 n, float rough, int kind, float size, float k, vec3 c0, vec3 c1, vec3 c2, vec3 lp, float px, float side) {\n" \
   "   vec3 inv = max(vec3(length(c0), length(c1), length(c2)), vec3(1e-12));\n" \
   "   vec4 m = microSurface(kind, lp / inv * 1000.0, size, k, px * 1000.0);\n" \
   "   vec3 g = (c0 / inv.x * m.x + c1 / inv.y * m.y + c2 / inv.z * m.z) * side;\n" \
   "   float a = rough * rough;\n" \
   "   return vec4(normalize(n - (g - n * dot(g, n))), sqrt(sqrt(min(a * a + m.w, 1.0))));\n" \
   "}\n"

// Rounded edges at render time: the normal at a hit becomes the mean normal of the object's surface within the edge
// radius, so a sharp edge catches a highlight as a machined one does. The surface nearby is found with short rays
// through a disk, from the face's own direction half the time and from the sides the rest (Cycles' Bevel node,
// Apache-2.0, is the reference for the idea; the estimator here is its own).
//   bevelDisk: a point of the disk of radius 1, density (2 / pi) (1 - r^2).
//   bevelWeight: how much a surface point counts, over how likely the three directions together were to find it.
#define R3D_BEVEL_SRC \
   "vec2 bevelDisk(float a, float b) { float r = sqrt(max(1.0 - sqrt(max(1.0 - a, 0.0)), 0.0)); return r * vec2(cos(6.2831853 * b), sin(6.2831853 * b)); }\n" \
   "float bevelWeight(vec3 v, vec3 nq, vec3 n, vec3 t, vec3 b) {\n" /* v: point - hit, in radii */ \
   "   float r2 = dot(v, v); if (r2 >= 1.0) return 0.0;\n" \
   "   vec3 h = vec3(dot(v, n), dot(v, t), dot(v, b)), c = abs(vec3(dot(nq, n), dot(nq, t), dot(nq, b)));\n" \
   "   vec3 k = max(vec3(1.0 - r2) + h * h, vec3(0.0));\n" \
   "   return (1.0 - r2) / max(0.5 * k.x * c.x + 0.25 * k.y * c.y + 0.25 * k.z * c.z, 1e-4);\n" \
   "}\n"
