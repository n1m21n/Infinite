#include "Render3DPathTrace.h"
#include "GLUtil.h"
#include "Render3DShared.h"
#include "field/MaterialRegistry.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "BenchReport.h"
#include "Render3DGrain.h"
#include "ColorSpace.h"
#include "Render3DSheen.h"

static const int kPtMaxLights = 8; // the GL path tracer keeps its 8-light shader (row 5.6 lifts raster, live, settle)
#include "Render3DTonemap.h"
#include "gl3.h"

namespace
{
   constexpr float kPi = 3.14159265358979323846f;

   const char* kVert330 =
      "#version 330 core\n"
      "layout(location = 0) in vec2 aPos;\n"
      "layout(location = 1) in vec2 aUv;\n"
      "out vec2 vUv;\n"
      "void main() {\n"
      "   vUv = aUv;\n"
      "   gl_Position = vec4(aPos, 0.0, 1.0);\n"
      "}\n";

   // Fragment shader for progressive path tracing (1 sample per pass into
   // ping-pong RGBA32F accumulation buffer).
   const char* kTraceFrag330 =
      "#version 330 core\n"
      "in vec2 vUv;\n"
      "out vec4 fragColor;\n"
      "\n"
      "uniform sampler2D uPrevAccum;\n"
      "uniform samplerBuffer uTlasNodes;\n"
      "uniform samplerBuffer uTlasInstances;\n"
      "uniform samplerBuffer uBlasNodes;\n"
      "uniform samplerBuffer uBlasTris;\n"
      "uniform samplerBuffer uBlasNormals;\n"
      "uniform samplerBuffer uMaterials;\n"
      "uniform samplerBuffer uBlasUvs;\n"
      "uniform sampler2D uAtlas;\n"
      // Field material programs (row 1.4): UploadScene splices their library here (MaterialRegistry.h).
      "//@FLD_MAT_LIB@\n"
      "#ifndef FLD_MAT_ANY\n"
      "#define FLD_MAT_ANY 0\n"
      "#endif\n"
      "#if FLD_MAT_ANY\n"
      "vec4 fldImg(int slot, vec2 uv) { return vec4(0.5, 0.5, 0.5, 1.0); }\n" // this tracer's atlas holds no field images
      "#endif\n"
      "uniform float uFldTime;\n"
      "uniform int uGrainDebug;\n"
      "\n"
      "uniform int uSampleIndex;\n"
      "uniform int uMaxBounces;\n"
      "uniform int uHasTlas;\n"
      "uniform vec2 uResolution;\n"
      "\n"
      "uniform vec3 uCamEye;\n"
      "uniform vec3 uCamForward;\n"
      "uniform vec3 uCamRight;\n"
      "uniform vec3 uCamUp;\n"
      "uniform float uTanHalfFovY;\n"
      "uniform float uAspect;\n"
      "uniform float uOrthoHalfH;\n"   // > 0: orthographic, the view's half height
      "uniform vec3 uWorldColor;\n"
      // The world a ray that leaves the scene sees: 0 the uniform colour, 1 Render 3D's sky/horizon/ground
      // gradient, 2 an equirect HDRI (Environment node), rotated about Y like Render 3D's dirToEquirect.
      "uniform int uEnvMode;\n"
      "uniform sampler2D uEnvMap;\n"
      "uniform float uEnvRotation;\n"
      "uniform float uEnvIntensity;\n"
      "uniform vec3 uEnvSky;\n"
      "uniform vec3 uEnvHorizon;\n"
      "uniform vec3 uEnvGround;\n"
      // 0: a camera ray that misses shows the background colour instead of the world (coverage 0).
      "uniform int uEnvAsBg;\n"
      "\n"
      "uniform int uLightCount;\n"
      "uniform int uLightType[8];\n"
      "uniform vec3 uLightPos[8];\n"
      "uniform vec3 uLightAim[8];\n"
      "uniform vec3 uLightColor[8];\n"
      "uniform vec2 uLightArea[8];\n"
      "uniform vec3 uLightSpot[8];\n" // x = cosOuter (negative: Square), y = smoothW, z = cutoff
      R3D_SPOT_SRC
      "uniform vec3 uLightTerms[8];\n" // x = diffuse, y = specular, z = falloff k (raster's lightFalloff)
      // A thin lens: radius in world units, focus distance along the view, aperture (blades, turn, ratio).
      "uniform float uLensRadius;\n"
      "uniform float uFocusDist;\n"
      "uniform vec3 uBokeh;\n"
      // Probe mode (raster's probe grid): x = probe, y = direction; the ray starts at the probe.
      "uniform int uProbeMode;\n"
      "uniform vec3 uProbeLo;\n"
      "uniform vec3 uProbeStep;\n"
      "uniform ivec3 uProbeDims;\n"
      "\n"
      "const float PI = 3.14159265358979323846;\n"
      "\n"
      "uint pcgHash(inout uint state) {\n"
      "   uint prev = state;\n"
      "   state = prev * 747796405u + 2891336453u;\n"
      "   uint word = ((prev >> ((prev >> 28u) + 4u)) ^ prev) * 277803737u;\n"
      "   return (word >> 22u) ^ word;\n"
      "}\n"
      "\n"
      "float rand(inout uint state) {\n"
      "   return float(pcgHash(state) >> 8u) * (1.0 / 16777216.0);\n"
      "}\n"
      "\n"
      "// Raster's lightFalloff: k >= 0 soft, k < 0 hard inverse square (k = -1 is physical).\n"
      "float lightFalloff(float dist2, float k) {\n"
      "   if (k >= 0.0) return 1.0 / (1.0 + dist2 * k);\n"
      "   return 1.0 / max(dist2 * -k, 1e-4);\n"
      "}\n"
      "\n"
      "vec3 safeInvDir(vec3 d) {\n"
      "   vec3 s = vec3(d.x >= 0.0 ? 1e-20 : -1e-20,\n"
      "                 d.y >= 0.0 ? 1e-20 : -1e-20,\n"
      "                 d.z >= 0.0 ? 1e-20 : -1e-20);\n"
      "   return 1.0 / mix(s, d, greaterThan(abs(d), vec3(1e-20)));\n"
      "}\n"
      "\n"
      "bool intersectAabb(vec3 minB, vec3 maxB, vec3 o, vec3 invD, float tMin, float tMax, out float outNear) {\n"
      "   const float eps = 1e-5;\n"
      "   vec3 b0 = (minB - vec3(eps) - o) * invD;\n"
      "   vec3 b1 = (maxB + vec3(eps) - o) * invD;\n"
      "   vec3 nearV = min(b0, b1);\n"
      "   vec3 farV = max(b0, b1);\n"
      "   float t0 = max(max(tMin, nearV.x), max(nearV.y, nearV.z));\n"
      "   float t1 = min(min(tMax, farV.x), min(farV.y, farV.z));\n"
      "   outNear = t0;\n"
      "   return t0 <= t1;\n"
      "}\n"
      "\n"
      "bool intersectTri(vec3 o, vec3 d, float tMin, float tMax, vec3 v0, vec3 e1, vec3 e2,\n"
      "                  out float outT, out float outU, out float outV) {\n"
      "   vec3 h = cross(d, e2);\n"
      "   float det = dot(e1, h);\n"
      "   if (abs(det) < 1e-8) return false;\n"
      "   float invDet = 1.0 / det;\n"
      "   vec3 s = o - v0;\n"
      "   float u = dot(s, h) * invDet;\n"
      "   if (u < 0.0 || u > 1.0) return false;\n"
      "   vec3 q = cross(s, e1);\n"
      "   float v = dot(d, q) * invDet;\n"
      "   if (v < 0.0 || u + v > 1.0) return false;\n"
      "   float t = dot(e2, q) * invDet;\n"
      "   if (t <= tMin || t >= tMax) return false;\n"
      "   outT = t;\n"
      "   outU = u;\n"
      "   outV = v;\n"
      "   return true;\n"
      "}\n"
      "\n"
      "//@GRAIN@\n"
      "\n"
      "struct HitInfo {\n"
      "   float t;\n"
      "   int triSlot;\n"
      "   int instIdx;\n"
      "   int matId;\n"
      "   float u;\n"
      "   float v;\n"
      "   int grain;\n"
      "};\n"
      "\n"
      "void intersectBlas(vec3 o, vec3 d, float tMin, int blasNodeBase, int blasTriBase, int instIdx, int instMatId,\n"
      "                   inout HitInfo hit) {\n"
      "   vec3 invD = safeInvDir(d);\n"
      "   vec4 root0 = texelFetch(uBlasNodes, blasNodeBase * 2 + 0);\n"
      "   vec4 root1 = texelFetch(uBlasNodes, blasNodeBase * 2 + 1);\n"
      "   float rootNear = 0.0;\n"
      "   if (!intersectAabb(root0.xyz, root1.xyz, o, invD, tMin, hit.t, rootNear))\n"
      "      return;\n"
      "\n"
      "   int stack[32];\n"
      "   int top = 0;\n"
      "   int cur = blasNodeBase;\n"
      "   for (int iter = 0; iter < 512; iter++) {\n"
      "      vec4 n0 = texelFetch(uBlasNodes, cur * 2 + 0);\n"
      "      vec4 n1 = texelFetch(uBlasNodes, cur * 2 + 1);\n"
      "      int w0 = floatBitsToInt(n0.w);\n"
      "      int w1 = floatBitsToInt(n1.w);\n"
      "      if (w1 > 0) {\n"
      "         for (int k = 0; k < w1; k++) {\n"
      "            int triSlot = blasTriBase + w0 + k;\n"
      "            vec4 t0 = texelFetch(uBlasTris, triSlot * 3 + 0);\n"
      "            vec4 t1 = texelFetch(uBlasTris, triSlot * 3 + 1);\n"
      "            vec4 t2 = texelFetch(uBlasTris, triSlot * 3 + 2);\n"
      "            float t, u, v;\n"
      "            if (intersectTri(o, d, tMin, hit.t, t0.xyz, t1.xyz, t2.xyz, t, u, v)) {\n"
      "               hit.t = t;\n"
      "               hit.triSlot = triSlot;\n"
      "               hit.instIdx = instIdx;\n"
      "               hit.matId = (instMatId >= 0) ? instMatId : floatBitsToInt(t2.w);\n"
      "               hit.u = u;\n"
      "               hit.v = v;\n"
      "               hit.grain = 0;\n"
      "            }\n"
      "         }\n"
      "         if (top == 0) break;\n"
      "         cur = stack[--top];\n"
      "      } else {\n"
      "         int leftIdx = blasNodeBase + w0;\n"
      "         int rightIdx = blasNodeBase - w1;\n"
      "         vec4 l0 = texelFetch(uBlasNodes, leftIdx * 2 + 0);\n"
      "         vec4 l1 = texelFetch(uBlasNodes, leftIdx * 2 + 1);\n"
      "         vec4 r0 = texelFetch(uBlasNodes, rightIdx * 2 + 0);\n"
      "         vec4 r1 = texelFetch(uBlasNodes, rightIdx * 2 + 1);\n"
      "         float tNearL = 0.0, tNearR = 0.0;\n"
      "         bool hitL = intersectAabb(l0.xyz, l1.xyz, o, invD, tMin, hit.t, tNearL);\n"
      "         bool hitR = intersectAabb(r0.xyz, r1.xyz, o, invD, tMin, hit.t, tNearR);\n"
      "         if (hitL && hitR) {\n"
      "            if (tNearL <= tNearR) {\n"
      "               if (top < 32) stack[top++] = rightIdx;\n"
      "               cur = leftIdx;\n"
      "            } else {\n"
      "               if (top < 32) stack[top++] = leftIdx;\n"
      "               cur = rightIdx;\n"
      "            }\n"
      "         } else if (hitL) {\n"
      "            cur = leftIdx;\n"
      "         } else if (hitR) {\n"
      "            cur = rightIdx;\n"
      "         } else {\n"
      "            if (top == 0) break;\n"
      "            cur = stack[--top];\n"
      "         }\n"
      "      }\n"
      "   }\n"
      "}\n"
      "\n"
      "bool occludedBlas(vec3 o, vec3 d, float tMin, float tMax, int blasNodeBase, int blasTriBase) {\n"
      "   vec3 invD = safeInvDir(d);\n"
      "   vec4 root0 = texelFetch(uBlasNodes, blasNodeBase * 2 + 0);\n"
      "   vec4 root1 = texelFetch(uBlasNodes, blasNodeBase * 2 + 1);\n"
      "   float rootNear = 0.0;\n"
      "   if (!intersectAabb(root0.xyz, root1.xyz, o, invD, tMin, tMax, rootNear))\n"
      "      return false;\n"
      "\n"
      "   int stack[32];\n"
      "   int top = 0;\n"
      "   int cur = blasNodeBase;\n"
      "   for (int iter = 0; iter < 512; iter++) {\n"
      "      vec4 n0 = texelFetch(uBlasNodes, cur * 2 + 0);\n"
      "      vec4 n1 = texelFetch(uBlasNodes, cur * 2 + 1);\n"
      "      int w0 = floatBitsToInt(n0.w);\n"
      "      int w1 = floatBitsToInt(n1.w);\n"
      "      if (w1 > 0) {\n"
      "         for (int k = 0; k < w1; k++) {\n"
      "            int triSlot = blasTriBase + w0 + k;\n"
      "            vec4 t0 = texelFetch(uBlasTris, triSlot * 3 + 0);\n"
      "            vec4 t1 = texelFetch(uBlasTris, triSlot * 3 + 1);\n"
      "            vec4 t2 = texelFetch(uBlasTris, triSlot * 3 + 2);\n"
      "            float t, u, v;\n"
      "            if (intersectTri(o, d, tMin, tMax, t0.xyz, t1.xyz, t2.xyz, t, u, v))\n"
      "               return true;\n"
      "         }\n"
      "         if (top == 0) break;\n"
      "         cur = stack[--top];\n"
      "      } else {\n"
      "         int leftIdx = blasNodeBase + w0;\n"
      "         int rightIdx = blasNodeBase - w1;\n"
      "         vec4 l0 = texelFetch(uBlasNodes, leftIdx * 2 + 0);\n"
      "         vec4 l1 = texelFetch(uBlasNodes, leftIdx * 2 + 1);\n"
      "         vec4 r0 = texelFetch(uBlasNodes, rightIdx * 2 + 0);\n"
      "         vec4 r1 = texelFetch(uBlasNodes, rightIdx * 2 + 1);\n"
      "         float tNearL = 0.0, tNearR = 0.0;\n"
      "         bool hitL = intersectAabb(l0.xyz, l1.xyz, o, invD, tMin, tMax, tNearL);\n"
      "         bool hitR = intersectAabb(r0.xyz, r1.xyz, o, invD, tMin, tMax, tNearR);\n"
      "         if (hitL && hitR) {\n"
      "            if (tNearL <= tNearR) {\n"
      "               if (top < 32) stack[top++] = rightIdx;\n"
      "               cur = leftIdx;\n"
      "            } else {\n"
      "               if (top < 32) stack[top++] = leftIdx;\n"
      "               cur = rightIdx;\n"
      "            }\n"
      "         } else if (hitL) {\n"
      "            cur = leftIdx;\n"
      "         } else if (hitR) {\n"
      "            cur = rightIdx;\n"
      "         } else {\n"
      "            if (top == 0) break;\n"
      "            cur = stack[--top];\n"
      "         }\n"
      "      }\n"
      "   }\n"
      "   return false;\n"
      "}\n"
      "\n"
      "HitInfo traceClosest(vec3 worldO, vec3 worldD, float tMin, float tMax) {\n"
      "   HitInfo hit;\n"
      "   hit.t = tMax;\n"
      "   hit.triSlot = -1;\n"
      "   hit.instIdx = -1;\n"
      "   hit.matId = 0;\n"
      "   hit.u = 0.0;\n"
      "   hit.v = 0.0;\n"
      "   hit.grain = 0;\n"
      "   if (uHasTlas == 0) return hit;\n"
      "\n"
      "   vec3 invD = safeInvDir(worldD);\n"
      "   vec4 root0 = texelFetch(uTlasNodes, 0);\n"
      "   vec4 root1 = texelFetch(uTlasNodes, 1);\n"
      "   float rootNear = 0.0;\n"
      "   if (!intersectAabb(root0.xyz, root1.xyz, worldO, invD, tMin, hit.t, rootNear))\n"
      "      return hit;\n"
      "\n"
      "   int stack[32];\n"
      "   int top = 0;\n"
      "   int cur = 0;\n"
      "   for (int iter = 0; iter < 256; iter++) {\n"
      "      vec4 n0 = texelFetch(uTlasNodes, cur * 2 + 0);\n"
      "      vec4 n1 = texelFetch(uTlasNodes, cur * 2 + 1);\n"
      "      int w0 = floatBitsToInt(n0.w);\n"
      "      int w1 = floatBitsToInt(n1.w);\n"
      "      if (w1 > 0) {\n"
      "         int instIdx = w0;\n"
      "         vec4 m0 = texelFetch(uTlasInstances, instIdx * 4 + 0);\n"
      "         vec4 m1 = texelFetch(uTlasInstances, instIdx * 4 + 1);\n"
      "         vec4 m2 = texelFetch(uTlasInstances, instIdx * 4 + 2);\n"
      "         vec4 meta = texelFetch(uTlasInstances, instIdx * 4 + 3);\n"
      "         vec3 localO = vec3(dot(m0.xyz, worldO) + m0.w,\n"
      "                            dot(m1.xyz, worldO) + m1.w,\n"
      "                            dot(m2.xyz, worldO) + m2.w);\n"
      "         vec3 localD = vec3(dot(m0.xyz, worldD),\n"
      "                            dot(m1.xyz, worldD),\n"
      "                            dot(m2.xyz, worldD));\n"
      "         int blasNodeBase = floatBitsToInt(meta.x);\n"
      "         int blasTriBase = floatBitsToInt(meta.y);\n"
      "         int instMatId = floatBitsToInt(meta.z);\n"
      // The grain body's BLAS is only its bounding box (for the TLAS); the surface itself is marched.
      "         if (uGrainMat >= 0 && instMatId == uGrainMat) {\n"
      "            float len = length(localD);\n"
      "            float tg;\n"
      "            if (gTrace(localO, localD / len, tMin * len, hit.t * len, tg)) {\n"
      "               hit.t = tg / len;\n"
      "               hit.triSlot = blasTriBase;\n"
      "               hit.instIdx = instIdx;\n"
      "               hit.matId = instMatId;\n"
      "               hit.u = 0.0;\n"
      "               hit.v = 0.0;\n"
      "               hit.grain = 1;\n"
      "            }\n"
      "         } else\n"
      "            intersectBlas(localO, localD, tMin, blasNodeBase, blasTriBase, instIdx, instMatId, hit);\n"
      "         if (top == 0) break;\n"
      "         cur = stack[--top];\n"
      "      } else {\n"
      "         int leftIdx = w0;\n"
      "         int rightIdx = -w1;\n"
      "         vec4 l0 = texelFetch(uTlasNodes, leftIdx * 2 + 0);\n"
      "         vec4 l1 = texelFetch(uTlasNodes, leftIdx * 2 + 1);\n"
      "         vec4 r0 = texelFetch(uTlasNodes, rightIdx * 2 + 0);\n"
      "         vec4 r1 = texelFetch(uTlasNodes, rightIdx * 2 + 1);\n"
      "         float tNearL = 0.0, tNearR = 0.0;\n"
      "         bool hitL = intersectAabb(l0.xyz, l1.xyz, worldO, invD, tMin, hit.t, tNearL);\n"
      "         bool hitR = intersectAabb(r0.xyz, r1.xyz, worldO, invD, tMin, hit.t, tNearR);\n"
      "         if (hitL && hitR) {\n"
      "            if (tNearL <= tNearR) {\n"
      "               if (top < 32) stack[top++] = rightIdx;\n"
      "               cur = leftIdx;\n"
      "            } else {\n"
      "               if (top < 32) stack[top++] = leftIdx;\n"
      "               cur = rightIdx;\n"
      "            }\n"
      "         } else if (hitL) {\n"
      "            cur = leftIdx;\n"
      "         } else if (hitR) {\n"
      "            cur = rightIdx;\n"
      "         } else {\n"
      "            if (top == 0) break;\n"
      "            cur = stack[--top];\n"
      "         }\n"
      "      }\n"
      "   }\n"
      "   return hit;\n"
      "}\n"
      "\n"
      "bool occludedScene(vec3 worldO, vec3 worldD, float tMin, float tMax) {\n"
      "   if (uHasTlas == 0) return false;\n"
      "   vec3 invD = safeInvDir(worldD);\n"
      "   vec4 root0 = texelFetch(uTlasNodes, 0);\n"
      "   vec4 root1 = texelFetch(uTlasNodes, 1);\n"
      "   float rootNear = 0.0;\n"
      "   if (!intersectAabb(root0.xyz, root1.xyz, worldO, invD, tMin, tMax, rootNear))\n"
      "      return false;\n"
      "\n"
      "   int stack[32];\n"
      "   int top = 0;\n"
      "   int cur = 0;\n"
      "   for (int iter = 0; iter < 256; iter++) {\n"
      "      vec4 n0 = texelFetch(uTlasNodes, cur * 2 + 0);\n"
      "      vec4 n1 = texelFetch(uTlasNodes, cur * 2 + 1);\n"
      "      int w0 = floatBitsToInt(n0.w);\n"
      "      int w1 = floatBitsToInt(n1.w);\n"
      "      if (w1 > 0) {\n"
      "         int instIdx = w0;\n"
      "         vec4 m0 = texelFetch(uTlasInstances, instIdx * 4 + 0);\n"
      "         vec4 m1 = texelFetch(uTlasInstances, instIdx * 4 + 1);\n"
      "         vec4 m2 = texelFetch(uTlasInstances, instIdx * 4 + 2);\n"
      "         vec4 meta = texelFetch(uTlasInstances, instIdx * 4 + 3);\n"
      "         vec3 localO = vec3(dot(m0.xyz, worldO) + m0.w,\n"
      "                            dot(m1.xyz, worldO) + m1.w,\n"
      "                            dot(m2.xyz, worldO) + m2.w);\n"
      "         vec3 localD = vec3(dot(m0.xyz, worldD),\n"
      "                            dot(m1.xyz, worldD),\n"
      "                            dot(m2.xyz, worldD));\n"
      "         int blasNodeBase = floatBitsToInt(meta.x);\n"
      "         int blasTriBase = floatBitsToInt(meta.y);\n"
      "         int occMat = floatBitsToInt(meta.z);\n"
      "         bool noShadow = occMat >= 0 && (int(texelFetch(uMaterials, occMat * 24 + 10).w) & 1) != 0;\n"
      "         if (!noShadow && uGrainMat >= 0 && occMat == uGrainMat) {\n"
      "            float len = length(localD);\n"
      "            float tg;\n"
      "            if (gTrace(localO, localD / len, tMin * len, tMax * len, tg))\n"
      "               return true;\n"
      "         } else if (!noShadow && occludedBlas(localO, localD, tMin, tMax, blasNodeBase, blasTriBase))\n"
      "            return true;\n"
      "         if (top == 0) break;\n"
      "         cur = stack[--top];\n"
      "      } else {\n"
      "         int leftIdx = w0;\n"
      "         int rightIdx = -w1;\n"
      "         vec4 l0 = texelFetch(uTlasNodes, leftIdx * 2 + 0);\n"
      "         vec4 l1 = texelFetch(uTlasNodes, leftIdx * 2 + 1);\n"
      "         vec4 r0 = texelFetch(uTlasNodes, rightIdx * 2 + 0);\n"
      "         vec4 r1 = texelFetch(uTlasNodes, rightIdx * 2 + 1);\n"
      "         float tNearL = 0.0, tNearR = 0.0;\n"
      "         bool hitL = intersectAabb(l0.xyz, l1.xyz, worldO, invD, tMin, tMax, tNearL);\n"
      "         bool hitR = intersectAabb(r0.xyz, r1.xyz, worldO, invD, tMin, tMax, tNearR);\n"
      "         if (hitL && hitR) {\n"
      "            if (tNearL <= tNearR) {\n"
      "               if (top < 32) stack[top++] = rightIdx;\n"
      "               cur = leftIdx;\n"
      "            } else {\n"
      "               if (top < 32) stack[top++] = leftIdx;\n"
      "               cur = rightIdx;\n"
      "            }\n"
      "         } else if (hitL) {\n"
      "            cur = leftIdx;\n"
      "         } else if (hitR) {\n"
      "            cur = rightIdx;\n"
      "         } else {\n"
      "            if (top == 0) break;\n"
      "            cur = stack[--top];\n"
      "         }\n"
      "      }\n"
      "   }\n"
      "   return false;\n"
      "}\n"
      "\n"
      "void buildOrthonormalBasis(vec3 n, out vec3 t, out vec3 b) {\n"
      "   float signZ = n.z >= 0.0 ? 1.0 : -1.0;\n"
      "   float a = -1.0 / (signZ + n.z);\n"
      "   float d = n.x * n.y * a;\n"
      "   t = vec3(1.0 + signZ * n.x * n.x * a, signZ * d, -signZ * n.x);\n"
      "   b = vec3(d, signZ + n.y * n.y * a, -n.y);\n"
      "}\n"
      "\n"
      "vec3 sampleCosineHemisphere(vec2 u, vec3 n) {\n"
      "   float phi = 2.0 * PI * u.x;\n"
      "   float cosTheta = sqrt(max(0.0, 1.0 - u.y));\n"
      "   float sinTheta = sqrt(max(0.0, u.y));\n"
      "   vec3 t, b;\n"
      "   buildOrthonormalBasis(n, t, b);\n"
      "   return normalize(t * (cos(phi) * sinTheta) + b * (sin(phi) * sinTheta) + n * cosTheta);\n"
      "}\n"
      "\n"
      "vec3 sampleGGX(vec2 u, vec3 n, float alpha) {\n"
      "   float phi = 2.0 * PI * u.x;\n"
      "   float cosTheta2 = (1.0 - u.y) / max(1.0 + (alpha * alpha - 1.0) * u.y, 1e-7);\n"
      "   float cosTheta = sqrt(clamp(cosTheta2, 0.0, 1.0));\n"
      "   float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));\n"
      "   vec3 t, b;\n"
      "   buildOrthonormalBasis(n, t, b);\n"
      "   return normalize(t * (cos(phi) * sinTheta) + b * (sin(phi) * sinTheta) + n * cosTheta);\n"
      "}\n"
      "\n"
      "// A surface as Render 3D's Material describes it (linear colours).\n"
      "struct Surf {\n"
      "   vec3 base; float metal; float rough;\n"
      "   vec3 f0; float cc; float ccRough;\n"
      "   float sh; float shRough; vec3 shCol;\n"
      "   float trans; float tRough; float ior;\n"
      "};\n"
      "\n"
      R3D_SHEEN_GLSL
      "float schlick5(float c) {\n"
      "   float m = clamp(1.0 - c, 0.0, 1.0);\n"
      "   float m2 = m * m;\n"
      "   return m2 * m2 * m;\n"
      "}\n"
      "\n"
      "float ggxD(float nDotH, float alpha) {\n"
      "   float a2 = alpha * alpha;\n"
      "   float d = nDotH * nDotH * (a2 - 1.0) + 1.0;\n"
      "   return a2 / max(PI * d * d, 1e-7);\n"
      "}\n"
      "\n"
      "float ggxVis(float nDotV, float nDotL, float alpha) {\n"
      "   float a2 = alpha * alpha;\n"
      "   float gV = nDotL * sqrt(a2 + (1.0 - a2) * nDotV * nDotV);\n"
      "   float gL = nDotV * sqrt(a2 + (1.0 - a2) * nDotL * nDotL);\n"
      "   return 0.5 / max(gV + gL, 1e-7);\n"
      "}\n"
      "\n"
      "float smithG1(float nDotX, float alpha) {\n"
      "   float a2 = alpha * alpha;\n"
      "   return 2.0 * nDotX / max(nDotX + sqrt(a2 + (1.0 - a2) * nDotX * nDotX), 1e-7);\n"
      "}\n"
      "\n"
      "// How often each opaque lobe is sampled: x base specular, y diffuse and sheen, z clear coat.\n"
      "vec3 lobeProbs(Surf s, float nDotV) {\n"
      "   float fw = schlick5(nDotV);\n"
      "   float coat = s.cc * (0.04 + 0.96 * fw);\n"
      "   float f0s = max(s.f0.r, max(s.f0.g, s.f0.b));\n"
      "   float fV = f0s + (1.0 - f0s) * fw;\n"
      "   float spec = (1.0 - coat) * mix(fV, 1.0, s.metal);\n"
      "   float diff = (1.0 - coat) * (1.0 - s.metal) * (1.0 - fV) + s.sh * 0.25;\n"
      "   spec = max(spec, 0.05 * (spec + diff + coat));\n"
      "   return vec3(spec, diff, coat) / max(spec + diff + coat, 1e-6);\n"
      "}\n"
      "\n"
      "// The opaque layers, f_r(V, L) * cosThetaL, and the pdf of sampling L by lobeProbs.\n"
      "// The clear coat sits on top: what it reflects at this view never reaches the layers below.\n"
      "vec3 evalOpaqueTerms(vec3 N, vec3 V, vec3 L, Surf s, vec2 w, out float outPdf);\n"
      "vec3 evalOpaque(vec3 N, vec3 V, vec3 L, Surf s, out float outPdf) {\n"
      "   return evalOpaqueTerms(N, V, L, s, vec2(1.0), outPdf);\n"
      "}\n"
      "\n"
      "// w: a light's diffuse and specular terms, as raster scales the two halves.\n"
      "vec3 evalOpaqueTerms(vec3 N, vec3 V, vec3 L, Surf s, vec2 w, out float outPdf) {\n"
      "   float nDotL = dot(N, L);\n"
      "   if (nDotL <= 1e-6) {\n"
      "      outPdf = 0.0;\n"
      "      return vec3(0.0);\n"
      "   }\n"
      "   float nDotV = max(dot(N, V), 1e-4);\n"
      "   vec3 H = normalize(V + L);\n"
      "   float nDotH = max(dot(N, H), 0.0);\n"
      "   float vDotH = max(dot(V, H), 1e-4);\n"
      "\n"
      "   float alpha = max(0.002, s.rough * s.rough);\n"
      "   float D = ggxD(nDotH, alpha);\n"
      "   vec3 F = s.f0 + (vec3(1.0) - s.f0) * schlick5(vDotH);\n"
      "   float ccAtten = 1.0 - s.cc * (0.04 + 0.96 * schlick5(nDotV));\n"
      // The sheen layer sits over the base and takes its directional albedo out of it, as Cycles'
      // layering does (Render3DSheen.h: Cycles' measured sheen albedo).
      "   if (s.sh > 0.0) ccAtten *= 1.0 - clamp(s.sh * max(s.shCol.r, max(s.shCol.g, s.shCol.b)) * sheenE(nDotV, s.shRough), 0.0, 1.0);\n"
      "   vec3 f = (D * ggxVis(nDotV, nDotL, alpha) * F * w.y + (vec3(1.0) - F) * (1.0 - s.metal) * s.base * (1.0 / PI) * w.x) * ccAtten;\n"
      "\n"
      "   float ccAlpha = max(0.002, s.ccRough * s.ccRough);\n"
      "   float Dc = 0.0;\n"
      "   if (s.cc > 0.0) {\n"
      "      Dc = ggxD(nDotH, ccAlpha);\n"
      "      f += vec3(Dc * ggxVis(nDotV, nDotL, ccAlpha) * (0.04 + 0.96 * schlick5(vDotH)) * s.cc * w.y);\n"
      "   }\n"
      "   // Sheen: Cycles' microfiber lobe (Render3DSheen.h).\n"
      "   if (s.sh > 0.0) f += s.shCol * (s.sh * w.y * sheenLtc(nDotL, nDotV, dot(L, V), s.shRough));\n"
      "\n"
      "   vec3 p = lobeProbs(s, nDotV);\n"
      "   float toL = nDotH / max(4.0 * vDotH, 1e-6);\n"
      "   outPdf = p.x * D * toL + p.y * nDotL * (1.0 / PI) + p.z * Dc * toL;\n"
      "   return f * nDotL;\n"
      "}\n"
      "\n"
      "// Exact dielectric Fresnel; eta = n(incident side) / n(far side).\n"
      "float fresnelDielectric(float cosI, float eta) {\n"
      "   float sin2T = eta * eta * max(0.0, 1.0 - cosI * cosI);\n"
      "   if (sin2T >= 1.0)\n"
      "      return 1.0;\n"
      "   float cosT = sqrt(1.0 - sin2T);\n"
      "   float rs = (eta * cosI - cosT) / (eta * cosI + cosT);\n"
      "   float rp = (cosI - eta * cosT) / (cosI + eta * cosT);\n"
      "   return 0.5 * (rs * rs + rp * rp);\n"
      "}\n"
      "// Texture maps, all in one atlas: rect is the map's place in it (xy, wh), w = 0 for none.\n"
      "vec2 wrapUv(vec2 uv, int wrap) {\n"
      "   if (wrap == 1) return fract(uv);\n"
      "   if (wrap == 2) return 1.0 - abs(mod(uv, 2.0) - 1.0);\n"
      "   return clamp(uv, 0.0, 1.0);\n"
      "}\n"
      "\n"
      "vec4 atlasTap(vec4 rect, vec2 uv, int wrap) {\n"
      "   vec2 hp = 0.5 / max(rect.zw * vec2(textureSize(uAtlas, 0)), vec2(1.0));\n"
      "   return textureLod(uAtlas, rect.xy + clamp(wrapUv(uv, wrap), hp, 1.0 - hp) * rect.zw, 0.0);\n"
      "}\n"
      "\n"
      "vec3 mapRotate(vec3 p, vec3 r) {\n"
      "   float cx = cos(r.x), sx = sin(r.x);\n"
      "   float cy = cos(r.y), sy = sin(r.y);\n"
      "   float cz = cos(r.z), sz = sin(r.z);\n"
      "   p = vec3(p.x, cx * p.y - sx * p.z, sx * p.y + cx * p.z);\n"
      "   p = vec3(cy * p.x + sy * p.z, p.y, -sy * p.x + cy * p.z);\n"
      "   p = vec3(cz * p.x - sz * p.y, sz * p.x + cz * p.y, p.z);\n"
      "   return p;\n"
      "}\n"
      "\n"
      "vec3 srgbToLinear(vec3 c) {\n"
      "   return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));\n"
      "}\n"
      "vec3 envRadiance(vec3 d) {\n"
      "   if (uEnvMode == 2) {\n"
      "      float phi = atan(d.z, d.x) + uEnvRotation;\n"
      "      float theta = acos(clamp(d.y, -1.0, 1.0));\n"
      "      return textureLod(uEnvMap, vec2(phi / (2.0 * PI) + 0.5, theta / PI), 0.0).rgb * uEnvIntensity;\n"
      "   }\n"
      "   if (uEnvMode == 1) {\n"
      "      float t = clamp(d.y * 0.5 + 0.5, 0.0, 1.0);\n"
      "      vec3 lower = mix(uEnvGround, uEnvHorizon, smoothstep(0.0, 0.5, t));\n"
      "      return mix(lower, uEnvSky, smoothstep(0.5, 1.0, t)) * uEnvIntensity;\n"
      "   }\n"
      "   return uWorldColor;\n"
      "}\n"
      "\n"
      "void areaBasis(vec3 fwd, out vec3 rgt, out vec3 upv) {\n"
      "   rgt = cross(vec3(0.0, 1.0, 0.0), fwd);\n"
      "   rgt = (dot(rgt, rgt) < 1e-4) ? vec3(1.0, 0.0, 0.0) : normalize(rgt);\n"
      "   upv = cross(fwd, rgt);\n"
      "}\n"
      "\n"
      "void main() {\n"
      "   uvec2 pix = uvec2(gl_FragCoord.xy);\n"
      "   uint pixRng = (pix.x * 1973u + pix.y * 9277u + 89173u) | 1u;\n"
      "   pcgHash(pixRng);\n"
      "   vec2 pixRotA = vec2(rand(pixRng), rand(pixRng));\n"
      "   vec2 pixRotB = vec2(rand(pixRng), rand(pixRng));\n"
      "   uint rng = (pix.x * 1973u + pix.y * 9277u + uint(uSampleIndex) * 26699u + 911u) | 1u;\n"
      "   pcgHash(rng);\n"
      "\n"
      "   vec2 jitter = vec2(rand(rng), rand(rng));\n"
      "   vec2 uv = (floor(gl_FragCoord.xy) + jitter) / uResolution;\n"
      "   vec2 ndc = uv * 2.0 - 1.0;\n"
      "   vec3 rayOrigin = uCamEye;\n"
      "   vec3 rayDir = normalize(uCamForward + ndc.x * uAspect * uTanHalfFovY * uCamRight + ndc.y * uTanHalfFovY * uCamUp);\n"
      "   if (uOrthoHalfH > 0.0) {\n"
      "      rayOrigin = uCamEye + (ndc.x * uAspect * uCamRight + ndc.y * uCamUp) * uOrthoHalfH;\n"
      "      rayDir = uCamForward;\n"
      "   }\n"
      "   if (uLensRadius > 0.0 && uOrthoHalfH <= 0.0) {\n"
      "      // A point on the aperture, round or a polygon of uBokeh.x blades with corners at uBokeh.y,\n"
      "      // stretched by uBokeh.z the way Render 3D's bokeh is; the ray still meets the focus plane.\n"
      "      vec3 focusPt = rayOrigin + rayDir * (uFocusDist / max(dot(rayDir, uCamForward), 1e-4));\n"
      "      vec2 lu = vec2(rand(rng), rand(rng));\n"
      "      vec2 off;\n"
      "      if (uBokeh.x >= 3.0) {\n"
      "         float seg = 2.0 * PI / uBokeh.x;\n"
      "         float a0 = uBokeh.y + floor(rand(rng) * uBokeh.x) * seg;\n"
      "         off = sqrt(lu.x) * mix(vec2(cos(a0), sin(a0)), vec2(cos(a0 + seg), sin(a0 + seg)), lu.y);\n"
      "      } else {\n"
      "         off = sqrt(lu.x) * vec2(cos(2.0 * PI * lu.y), sin(2.0 * PI * lu.y));\n"
      "      }\n"
      "      off *= uBokeh.z >= 1.0 ? vec2(1.0 / uBokeh.z, 1.0) : vec2(1.0, uBokeh.z);\n"
      "      rayOrigin += (off.x * uCamRight + off.y * uCamUp) * uLensRadius;\n"
      "      rayDir = normalize(focusPt - rayOrigin);\n"
      "   }\n"
      // GRAINTEST: the first hit's distance through the pixel centre, nothing else.
      "   if (uGrainDebug == 1) {\n"
      "      vec2 c = gl_FragCoord.xy / uResolution * 2.0 - 1.0;\n"
      "      vec3 cd = normalize(uCamForward + c.x * uAspect * uTanHalfFovY * uCamRight + c.y * uTanHalfFovY * uCamUp);\n"
      "      HitInfo dh = traceClosest(uCamEye, cd, 1e-4, 1e30);\n"
      "      fragColor = vec4(dh.triSlot < 0 ? -1.0 : dh.t, float(dh.grain), 0.0, 1.0);\n"
      "      return;\n"
      "   }\n"
      "   float coverage = 1.0;\n"
      "   float probeBack = 0.0;\n"
      "   float probeT = 1000.0;\n"
      "   if (uProbeMode == 1) {\n"
      "      int pi = int(pix.x), di = int(pix.y);\n"
      "      ivec3 c = ivec3(pi % uProbeDims.x, (pi / uProbeDims.x) % uProbeDims.y, pi / (uProbeDims.x * uProbeDims.y));\n"
      "      rayOrigin = uProbeLo + vec3(c) * uProbeStep;\n"
      // A golden spiral over the sphere, each direction jittered inside its own cell (the CPU
      // folds the result with the cell centres).
      "      float nd = uResolution.y;\n"
      "      float zc = 1.0 - 2.0 * (float(di) + 0.5) / nd;\n"
      "      float z = clamp(zc + (rand(rng) - 0.5) * 2.0 / nd, -1.0, 1.0);\n"
      "      float ph = 2.39996323 * (float(di) + 0.5) + (rand(rng) - 0.5) * sqrt(12.566 / nd) / max(sqrt(max(1.0 - zc * zc, 0.0)), 0.1);\n"
      "      rayDir = vec3(sqrt(max(1.0 - z * z, 0.0)) * vec2(cos(ph), sin(ph)), z);\n"
      "   }\n"
      "\n"
      "   vec3 radiance = vec3(0.0);\n"
      "   vec3 throughput = vec3(1.0);\n"
      "   float prevPdfBsdf = 0.0;\n"
      "\n"
      "   int maxB = clamp(uMaxBounces, 1, 16);\n"
      "   int passes = 0;\n"
      "   int rayKind = 0;   // what made this ray: 0 camera, 1 diffuse, 2 glossy, 3 transmission\n"
      "   for (int bounce = 0; bounce < maxB; bounce++) {\n"
      "      HitInfo hit = traceClosest(rayOrigin, rayDir, 1e-4, 1e30);\n"
      "\n"
      "      // MIS evaluation when an indirect BSDF ray intersects an area light.\n"
      "      if (bounce > 0 && prevPdfBsdf != 0.0) {\n"
      "         for (int li = 0; li < 8; li++) {\n"
      "            if (li >= uLightCount) break;\n"
      "            if (uLightType[li] != 5) continue;\n"
      "            vec3 lp = uLightPos[li];\n"
      "            vec3 fwd = uLightAim[li];\n"
      "            float cosLight = dot(fwd, -rayDir);\n"
      "            if (cosLight > 1e-5) {\n"
      "               float tLight = dot(lp - rayOrigin, fwd) / dot(rayDir, fwd);\n"
      "               if (tLight > 1e-4 && tLight < hit.t) {\n"
      "                  vec3 rgt, upv;\n"
      "                  areaBasis(fwd, rgt, upv);\n"
      "                  vec2 sz = uLightArea[li];\n"
      "                  vec3 rel = (rayOrigin + rayDir * tLight) - lp;\n"
      "                  if (abs(dot(rel, rgt)) <= 0.5 * sz.x && abs(dot(rel, upv)) <= 0.5 * sz.y) {\n"
      "                     float area = max(sz.x * sz.y, 1e-6);\n"
      "                     float pdfLight = (tLight * tLight) / (area * cosLight);\n"
      "                     float wMis = prevPdfBsdf < 0.0 ? 1.0 : (prevPdfBsdf * prevPdfBsdf) / max(prevPdfBsdf * prevPdfBsdf + pdfLight * pdfLight, 1e-12);\n"
      "                     vec3 contrib = throughput * (uLightColor[li] / area) * wMis;\n"
      "                     radiance += min(contrib, vec3(10.0));\n"
      "                  }\n"
      "               }\n"
      "            }\n"
      "         }\n"
      "      }\n"
      "\n"
      "      if (hit.triSlot < 0) {\n"
      "         if (bounce == 0 && uEnvAsBg == 0 && uProbeMode == 0) { coverage = 0.0; break; }\n"
      "         vec3 envContrib = throughput * envRadiance(rayDir);\n"
      "         radiance += (bounce > 0) ? min(envContrib, vec3(10.0)) : envContrib;\n"
      "         break;\n"
      "      }\n"
      "\n"
      "      vec3 hitPos = rayOrigin + rayDir * hit.t;\n"
      "\n"
      "      vec4 t1 = texelFetch(uBlasTris, hit.triSlot * 3 + 1);\n"
      "      vec4 t2 = texelFetch(uBlasTris, hit.triSlot * 3 + 2);\n"
      "      vec3 n0 = texelFetch(uBlasNormals, hit.triSlot * 3 + 0).xyz;\n"
      "      vec3 n1 = texelFetch(uBlasNormals, hit.triSlot * 3 + 1).xyz;\n"
      "      vec3 n2 = texelFetch(uBlasNormals, hit.triSlot * 3 + 2).xyz;\n"
      "      vec3 localN = (1.0 - hit.u - hit.v) * n0 + hit.u * n1 + hit.v * n2;\n"
      "      vec3 localNg = cross(t1.xyz, t2.xyz);\n"
      "\n"
      "      vec4 m0 = texelFetch(uTlasInstances, hit.instIdx * 4 + 0);\n"
      "      vec4 m1 = texelFetch(uTlasInstances, hit.instIdx * 4 + 1);\n"
      "      vec4 m2 = texelFetch(uTlasInstances, hit.instIdx * 4 + 2);\n"
      // A grain hit: its own normal from the field, and a self-hit offset in step with the grain size.
      "      vec3 gP = vec3(0.0);\n"
      "      float gM = 0.0;\n"
      "      float eps = 1e-4;\n"
      "      if (hit.grain == 1) {\n"
      "         gP = vec3(dot(m0.xyz, hitPos) + m0.w, dot(m1.xyz, hitPos) + m1.w, dot(m2.xyz, hitPos) + m2.w);\n"
      "         vec3 gg = gGradient(gP);\n"
      "         if (dot(gg, gg) < 1e-20) gg = -vec3(dot(m0.xyz, rayDir), dot(m1.xyz, rayDir), dot(m2.xyz, rayDir));\n"
      "         localNg = gg;\n"
      "         localN = gg;\n"
      "         gM = gEval(gP).y;\n"
      "         eps = max(1e-4, uGA.x * 0.04 / max(length(m0.xyz), 1e-6));\n"
      "      }\n"
      "      vec3 Ng = normalize(m0.xyz * localNg.x + m1.xyz * localNg.y + m2.xyz * localNg.z);\n"
      "      vec3 N = normalize(m0.xyz * localN.x + m1.xyz * localN.y + m2.xyz * localN.z);\n"
      "      bool entering = dot(Ng, -rayDir) >= 0.0;\n"
      "      if (bounce == 0) { probeT = min(hit.t, 1000.0); if (!entering) probeBack = 1.0; }\n"
      "      if (!entering) {\n"
      "         Ng = -Ng;\n"
      "         N = -N;\n"
      "      }\n"
      "      if (dot(N, -rayDir) <= 1e-4)\n"
      "         N = Ng;\n"
      "\n"
      "      int mb = hit.matId * 24;\n"
      // Ray visibility: a bounce of a kind the item hides from passes straight through it.
      "      if (rayKind > 0 && passes < 16 && ((int(texelFetch(uMaterials, mb + 10).w) >> rayKind) & 1) != 0) {\n"
      "         passes++;\n"
      "         rayOrigin = hit.t * rayDir + rayOrigin + rayDir * eps;\n"
      "         bounce--;\n"
      "         continue;\n"
      "      }\n"
      "      vec4 mt0 = texelFetch(uMaterials, mb + 0);\n"
      "      vec4 mt1 = texelFetch(uMaterials, mb + 1);\n"
      "      vec4 mt2 = texelFetch(uMaterials, mb + 2);\n"
      "      vec4 mt3 = texelFetch(uMaterials, mb + 3);\n"
      "      vec4 mt4 = texelFetch(uMaterials, mb + 4);\n"
      "      Surf s;\n"
      "      s.base = max(mt0.rgb, vec3(0.0));\n"
      "      s.metal = clamp(mt0.a, 0.0, 1.0);\n"
      "      s.rough = clamp(mt1.r, 0.045, 1.0);\n"
      "      vec3 emission = max(mt1.gba, vec3(0.0));\n"
      "      s.ior = max(mt2.x, 1.0001);\n"
      "      float iorF0 = (s.ior - 1.0) / (s.ior + 1.0);\n"
      "      s.f0 = mix(vec3(clamp(iorF0 * iorF0 * 2.0 * mt2.y, 0.0, 1.0)), s.base, s.metal);\n"
      "      s.trans = clamp(mt2.z, 0.0, 1.0) * (1.0 - s.metal);\n"
      "      s.tRough = clamp(mt2.w, 0.0, 1.0);\n"
      "      s.cc = clamp(mt3.x, 0.0, 1.0);\n"
      "      s.ccRough = clamp(mt3.y, 0.02, 1.0);\n"
      "      s.sh = max(mt3.z, 0.0);\n"
      "      s.shRough = clamp(mt3.w, 0.0, 1.0);\n"
      "      s.shCol = max(mt4.rgb, vec3(0.0));\n"
      "      float alpha = mt4.w;\n"
      "      vec4 mt6 = texelFetch(uMaterials, mb + 6);\n"
      "      if (mt6.w > 0.0) {\n"
      "         // Render 3D's computeMapUv: the mesh UV, or its generated / object position, scaled,\n"
      "         // turned and moved, then for a position the face the normal points along.\n"
      "         vec4 mt5 = texelFetch(uMaterials, mb + 5);\n"
      "         int wrap = int(mt5.y + 0.5);\n"
      "         vec4 t0 = texelFetch(uBlasTris, hit.triSlot * 3 + 0);\n"
      "         vec4 uvA = texelFetch(uBlasUvs, hit.triSlot * 2 + 0);\n"
      "         vec4 uvB = texelFetch(uBlasUvs, hit.triSlot * 2 + 1);\n"
      "         float bw = 1.0 - hit.u - hit.v;\n"
      "         vec3 mapBase;\n"
      "         int space = int(mt5.x + 0.5);\n"
      "         if (hit.grain == 1 && space == 0) space = 2;\n"   // the grains have no UVs
      "         if (space == 0) {\n"
      "            mapBase = vec3(bw * uvA.xy + hit.u * uvA.zw + hit.v * uvB.xy, 0.0);\n"
      "         } else {\n"
      "            vec3 lp = hit.grain == 1 ? gP : t0.xyz + hit.u * t1.xyz + hit.v * t2.xyz;\n"
      "            if (space == 1) {\n"
      "               vec3 lo = texelFetch(uMaterials, mb + 9).xyz;\n"
      "               mapBase = (lp - lo) / max(texelFetch(uMaterials, mb + 10).xyz - lo, vec3(1e-5));\n"
      "            } else {\n"
      "               mapBase = lp;\n"
      "            }\n"
      "         }\n"
      "         mapBase = mapRotate(mapBase * mt6.xyz, texelFetch(uMaterials, mb + 7).xyz) + texelFetch(uMaterials, mb + 8).xyz;\n"
      "         vec2 mapUv = mapBase.xy;\n"
      "         if (space != 0) {\n"
      "            vec3 an = abs(N);\n"
      "            mapUv = (an.x >= an.y && an.x >= an.z) ? mapBase.yz : (an.y >= an.x && an.y >= an.z) ? mapBase.xz : mapBase.xy;\n"
      "         }\n"
      "\n"
      "         vec4 r;\n"
      "         r = texelFetch(uMaterials, mb + 11);\n"
      "         if (r.z > 0.0) s.base *= srgbToLinear(atlasTap(r, mapUv, wrap).rgb);\n"
      "         r = texelFetch(uMaterials, mb + 12);\n"
      "         if (r.z > 0.0) s.rough = clamp(s.rough * atlasTap(r, mapUv, wrap).r, 0.045, 1.0);\n"
      "         r = texelFetch(uMaterials, mb + 13);\n"
      "         if (r.z > 0.0) s.metal = clamp(s.metal * atlasTap(r, mapUv, wrap).r, 0.0, 1.0);\n"
      "         r = texelFetch(uMaterials, mb + 15);\n"
      "         if (r.z > 0.0) emission *= srgbToLinear(atlasTap(r, mapUv, wrap).rgb);\n"
      "         r = texelFetch(uMaterials, mb + 16);\n"
      "         if (r.z > 0.0) s.cc *= atlasTap(r, mapUv, wrap).r;\n"
      "         r = texelFetch(uMaterials, mb + 17);\n"
      "         if (r.z > 0.0) s.sh *= atlasTap(r, mapUv, wrap).r;\n"
      "         r = texelFetch(uMaterials, mb + 18);\n"
      "         s.trans = clamp(mt2.z * (r.z > 0.0 ? atlasTap(r, mapUv, wrap).r : 1.0), 0.0, 1.0) * (1.0 - s.metal);\n"
      "         s.f0 = mix(vec3(clamp(iorF0 * iorF0 * 2.0 * mt2.y, 0.0, 1.0)), s.base, s.metal);\n"
      "         r = texelFetch(uMaterials, mb + 11);\n"
      "         if (r.z > 0.0 && texelFetch(uMaterials, mb + 8).w > 0.5) alpha *= atlasTap(r, mapUv, wrap).a;\n"
      "         r = texelFetch(uMaterials, mb + 19);\n"
      "         if (r.z > 0.0) alpha *= atlasTap(r, mapUv, wrap).r;\n"
      "\n"
      "         // Normal map: the tangent frame from the triangle's own UV edges, carried to world\n"
      "         // space like the normal (exact for rotation and even scale).\n"
      "         r = texelFetch(uMaterials, mb + 14);\n"
      "         if (r.z > 0.0 && space == 0) {\n"
      "            vec2 d1 = uvA.zw - uvA.xy, d2 = uvB.xy - uvA.xy;\n"
      "            float det = d1.x * d2.y - d1.y * d2.x;\n"
      "            if (abs(det) > 1e-12) {\n"
      "               vec3 lt = (t1.xyz * d2.y - t2.xyz * d1.y) / det;\n"
      "               vec3 lb = (t2.xyz * d1.x - t1.xyz * d2.x) / det;\n"
      "               vec3 T = m0.xyz * lt.x + m1.xyz * lt.y + m2.xyz * lt.z;\n"
      "               vec3 B = m0.xyz * lb.x + m1.xyz * lb.y + m2.xyz * lb.z;\n"
      "               T = T - N * dot(N, T);\n"
      "               if (dot(T, T) > 1e-12) {\n"
      "                  T = normalize(T);\n"
      "                  vec3 Bo = cross(N, T) * (dot(cross(N, T), B) < 0.0 ? -1.0 : 1.0);\n"
      "                  vec3 tn;\n"
      "                  if (mt5.w > 0.5) {\n"
      "                     vec2 px = 1.0 / max(r.zw * vec2(textureSize(uAtlas, 0)), vec2(1.0));\n"
      "                     const vec3 lum = vec3(0.2126, 0.7152, 0.0722);\n"
      "                     float hl = dot(atlasTap(r, mapUv - vec2(px.x, 0.0), wrap).rgb, lum);\n"
      "                     float hr = dot(atlasTap(r, mapUv + vec2(px.x, 0.0), wrap).rgb, lum);\n"
      "                     float hd = dot(atlasTap(r, mapUv - vec2(0.0, px.y), wrap).rgb, lum);\n"
      "                     float hu = dot(atlasTap(r, mapUv + vec2(0.0, px.y), wrap).rgb, lum);\n"
      "                     tn = normalize(vec3((hl - hr) * 2.0, (hd - hu) * 2.0, 1.0));\n"
      "                  } else {\n"
      "                     tn = atlasTap(r, mapUv, wrap).rgb * 2.0 - 1.0;\n"
      "                  }\n"
      "                  tn.xy *= mt5.z;\n"
      "                  vec3 Nm = normalize(T * tn.x + Bo * tn.y + N * tn.z);\n"
      "                  if (dot(Nm, -rayDir) > 1e-4)\n"
      "                     N = Nm;\n"
      "               }\n"
      "            }\n"
      "         }\n"
      "      }\n"
      // Field material program (row 1.4), as Render 3D's raster: after the maps, it replaces what it writes, at the
      // hit's local position, shading normal and mesh uv. Its tangent normal goes through the triangle's uv frame;
      // its height needs screen derivatives, so the tracer leaves it out.
      "#if FLD_MAT_ANY\n"
      "      float fldId = texelFetch(uMaterials, mb + 9).w;\n"
      "      if (fldId > 0.5) {\n"
      "         vec4 ft0 = texelFetch(uBlasTris, hit.triSlot * 3 + 0);\n"
      "         vec4 fuA = texelFetch(uBlasUvs, hit.triSlot * 2 + 0);\n"
      "         vec4 fuB = texelFetch(uBlasUvs, hit.triSlot * 2 + 1);\n"
      "         float fw = 1.0 - hit.u - hit.v;\n"
      "         vec3 fP = ft0.xyz + hit.u * t1.xyz + hit.v * t2.xyz;\n"
      "         vec2 fUV = fw * fuA.xy + hit.u * fuA.zw + hit.v * fuB.xy;\n"
      "         if (hit.grain == 1) { fP = gP; fUV = gP.xz; fuA = vec4(0.0); fuB = vec4(0.0); }\n"
      "         float transIn = s.metal < 1.0 ? s.trans / (1.0 - s.metal) : clamp(mt2.z, 0.0, 1.0);\n"
      "         FldMat o;\n"
      "         o.base = s.base; o.roughness = s.rough; o.metallic = s.metal; o.normal = vec3(0.0, 0.0, 1.0); o.height = 0.0;\n"
      "         o.emission = emission; o.opacity = alpha; o.mask = 1.0;\n"
      "         o.prm0 = texelFetch(uMaterials, mb + 20); o.prm1 = texelFetch(uMaterials, mb + 21);\n"
      "         o.prm2 = texelFetch(uMaterials, mb + 22); o.prm3 = texelFetch(uMaterials, mb + 23);\n"
      "         fldMatDispatch(int(fldId + 0.5), o, fP, N, fUV, uFldTime, hitPos, -rayDir, vec4(0.0), vec4(0.0));\n"
      "         s.base = max(o.base, vec3(0.0));\n"
      "         s.rough = clamp(o.roughness, 0.045, 1.0);\n"
      "         s.metal = clamp(o.metallic, 0.0, 1.0);\n"
      "         s.trans = transIn * (1.0 - s.metal);\n"
      "         s.f0 = mix(vec3(clamp(iorF0 * iorF0 * 2.0 * mt2.y, 0.0, 1.0)), s.base, s.metal);\n"
      "         emission = max(o.emission, vec3(0.0));\n"
      "         alpha = o.mask < 0.5 ? 0.0 : o.opacity;\n"
      "         if (o.normal.x != 0.0 || o.normal.y != 0.0) {\n"
      "            vec2 d1 = fuA.zw - fuA.xy, d2 = fuB.xy - fuA.xy;\n"
      "            float det = d1.x * d2.y - d1.y * d2.x;\n"
      "            if (abs(det) > 1e-12) {\n"
      "               vec3 lt = (t1.xyz * d2.y - t2.xyz * d1.y) / det;\n"
      "               vec3 lb = (t2.xyz * d1.x - t1.xyz * d2.x) / det;\n"
      "               vec3 T = m0.xyz * lt.x + m1.xyz * lt.y + m2.xyz * lt.z;\n"
      "               vec3 B = m0.xyz * lb.x + m1.xyz * lb.y + m2.xyz * lb.z;\n"
      "               T = T - N * dot(N, T);\n"
      "               if (dot(T, T) > 1e-12) {\n"
      "                  T = normalize(T);\n"
      "                  vec3 Bo = cross(N, T) * (dot(cross(N, T), B) < 0.0 ? -1.0 : 1.0);\n"
      "                  vec3 Nm = normalize(T * o.normal.x + Bo * o.normal.y + N * o.normal.z);\n"
      "                  if (dot(Nm, -rayDir) > 1e-4) N = Nm;\n"
      "               }\n"
      "            }\n"
      "         }\n"
      "      }\n"
      "#endif\n"
      // See-through as raster blends: pass on with chance 1 - alpha (always under the cutoff),
      // without spending a bounce, up to 16 layers.
      // The loose grains' own look: colour, roughness and grain to grain differences, by how loose it is.
      "      if (hit.grain == 1) {\n"
      "         float w = gM * uGColor.a;\n"
      "         s.base = mix(s.base, uGColor.rgb, w);\n"
      "         s.metal *= 1.0 - w;\n"
      "         s.rough = clamp(mix(s.rough, uGLook.y, w), 0.045, 1.0);\n"
      "         float sp = clamp(gNoise(gP * (0.8 * kGKappa / uGA.x) + uGOff.zxy + vec3(11.0, 3.0, 29.0)), -2.0, 2.0);\n"
      "         s.base = clamp(s.base * (1.0 + 0.45 * uGLook.x * gM * sp), vec3(0.0), vec3(1.0));\n"
      "         s.trans *= 1.0 - w;\n"
      "         s.f0 = mix(vec3(clamp(iorF0 * iorF0 * 2.0 * mt2.y, 0.0, 1.0)), s.base, s.metal);\n"
      "      }\n"
      "      float cut = texelFetch(uMaterials, mb + 7).w;\n"
      "      if (alpha < 1.0 && passes < 16 && ((cut > 0.0 && alpha < cut) || rand(rng) >= alpha)) {\n"
      "         passes++;\n"
      "         rayOrigin = hitPos + rayDir * (eps - 1e-4);\n"
      "         bounce--;\n"
      "         continue;\n"
      "      }\n"
      "      float opaqueW = 1.0 - s.trans;\n"
      "      radiance += throughput * emission;\n"
      "\n"
      "      vec3 V = -rayDir;\n"
      "      vec3 shadowOrigin = hitPos + Ng * eps;\n"
      "\n"
      "      // Next-Event Estimation (NEE) across scene lights.\n"
      "      for (int li = 0; li < 8; li++) {\n"
      "         if (li >= uLightCount || opaqueW <= 0.0) break;\n"
      "         int ltype = uLightType[li];\n"
      "         float cutoff = uLightSpot[li].z;\n"
      // Ambient: raster's flat term, base x (1 - metal) x colour x diffuse, no shadow.
      "         if (ltype == 3) {\n"
      "            vec3 contrib = throughput * s.base * (1.0 - s.metal) * opaqueW * uLightColor[li] * uLightTerms[li].x;\n"
      "            radiance += (bounce > 0) ? min(contrib, vec3(10.0)) : contrib;\n"
      "            continue;\n"
      "         }\n"
      "         if (ltype == 5) {\n"
      "            vec3 lp = uLightPos[li];\n"
      "            vec3 fwd = uLightAim[li];\n"
      "            vec3 rgt, upv;\n"
      "            areaBasis(fwd, rgt, upv);\n"
      "            vec2 sz = uLightArea[li];\n"
      "            vec2 xi = (bounce == 0) ? (fract(pixRotA + float(uSampleIndex) * vec2(0.754877666, 0.569840291)) - 0.5) : vec2(rand(rng) - 0.5, rand(rng) - 0.5);\n"
      "            vec3 lightPt = lp + rgt * (xi.x * sz.x) + upv * (xi.y * sz.y);\n"
      "            vec3 toLight = lightPt - hitPos;\n"
      "            float dist2 = max(dot(toLight, toLight), 1e-6);\n"
      "            float dist = sqrt(dist2);\n"
      "            if (cutoff > 0.0 && dist > cutoff) continue;\n"
      "            vec3 L = toLight / dist;\n"
      "            float cosLight = dot(fwd, -L);\n"
      "            if (cosLight > 1e-5 && dot(N, L) > 1e-5 && dot(Ng, L) > 0.0) {\n"
      "               if (!occludedScene(shadowOrigin, L, 1e-4, dist - 2e-4)) {\n"
      "                  float area = max(sz.x * sz.y, 1e-6);\n"
      "                  float pdfLight = dist2 / (area * cosLight);\n"
      "                  float pdfBsdf = 0.0;\n"
      "                  vec3 bsdfCos = evalOpaqueTerms(N, V, L, s, uLightTerms[li].xy, pdfBsdf) * opaqueW;\n"
      "                  pdfBsdf *= opaqueW;\n"
      "                  float wMis = (pdfLight * pdfLight) / max(pdfLight * pdfLight + pdfBsdf * pdfBsdf, 1e-12);\n"
      "                  vec3 contrib = throughput * bsdfCos * uLightColor[li] * (cosLight * lightFalloff(dist2, uLightTerms[li].z)) * wMis;\n"
      "                  radiance += (bounce > 0) ? min(contrib, vec3(10.0)) : contrib;\n"
      "               }\n"
      "            }\n"
      "         } else if (ltype == 1 || ltype == 4) {\n"
      "            vec3 toLight = uLightPos[li] - hitPos;\n"
      "            float dist2 = max(dot(toLight, toLight), 1e-6);\n"
      "            float dist = sqrt(dist2);\n"
      "            if (cutoff > 0.0 && dist > cutoff) continue;\n"
      "            vec3 L = toLight / dist;\n"
      "            if (dot(N, L) > 1e-5 && dot(Ng, L) > 0.0) {\n"
      "               float atten = lightFalloff(dist2, uLightTerms[li].z);\n"
      "               if (ltype == 4) {\n"
      "                  float cosCur = spotCos(-L, uLightAim[li], uLightSpot[li].x);\n"
      "                  float cosOuter = abs(uLightSpot[li].x);\n"
      "                  float smoothW = uLightSpot[li].y;\n"
      "                  float spotAtten = cosCur > cosOuter ? cosCur : 0.0;\n"
      "                  if (smoothW > 0.0) spotAtten *= smoothstep(0.0, smoothW, cosCur - cosOuter);\n"
      "                  atten *= spotAtten;\n"
      "               }\n"
      "               if (atten > 0.0 && !occludedScene(shadowOrigin, L, 1e-4, dist - 2e-4)) {\n"
      "                  float pdfBsdf = 0.0;\n"
      "                  vec3 bsdfCos = evalOpaqueTerms(N, V, L, s, uLightTerms[li].xy, pdfBsdf) * opaqueW;\n"
      "                  pdfBsdf *= opaqueW;\n"
      "                  vec3 contrib = throughput * bsdfCos * uLightColor[li] * atten;\n"
      "                  radiance += (bounce > 0) ? min(contrib, vec3(10.0)) : contrib;\n"
      "               }\n"
      "            }\n"
      "         } else if (ltype == 0 || ltype == 2) {\n"
      "            vec3 L = normalize(uLightPos[li]);\n"
      "            if (dot(N, L) > 1e-5 && dot(Ng, L) > 0.0) {\n"
      "               if (!occludedScene(shadowOrigin, L, 1e-4, 1e30)) {\n"
      "                  float pdfBsdf = 0.0;\n"
      "                  vec3 bsdfCos = evalOpaqueTerms(N, V, L, s, uLightTerms[li].xy, pdfBsdf) * opaqueW;\n"
      "                  pdfBsdf *= opaqueW;\n"
      "                  vec3 contrib = throughput * bsdfCos * uLightColor[li];\n"
      "                  radiance += (bounce > 0) ? min(contrib, vec3(10.0)) : contrib;\n"
      "               }\n"
      "            }\n"
      "         }\n"
      "      }\n"
      "\n"
      "      // Sample the next bounce: glass by its share, else one of the opaque lobes.\n"
      "      vec2 uBsdf = (bounce == 0) ? fract(pixRotB + float(uSampleIndex) * vec2(0.569840291, 0.754877666)) : vec2(rand(rng), rand(rng));\n"
      "      vec3 L;\n"
      "      if (s.trans > 0.0 && rand(rng) < s.trans) {\n"
      "         // A GGX microfacet, then reflect or refract by the exact Fresnel; the weight is\n"
      "         // Walter et al.'s for a microfacet drawn from D * nDotH. Transmission takes the base colour.\n"
      "         float ta = max(0.002, s.tRough * s.tRough);\n"
      "         vec3 Hm = sampleGGX(uBsdf, N, ta);\n"
      "         float cosI = dot(V, Hm);\n"
      "         if (cosI <= 1e-5)\n"
      "            break;\n"
      "         float eta = entering ? 1.0 / s.ior : s.ior;\n"
      "         if (rand(rng) < fresnelDielectric(cosI, eta)) {\n"
      "            rayKind = 2;\n"
      "            L = reflect(-V, Hm);\n"
      "            if (dot(Ng, L) <= 0.0)\n"
      "               break;\n"
      "         } else {\n"
      "            rayKind = 3;\n"
      "            L = refract(-V, Hm, eta);\n"
      "            if (dot(Ng, L) >= 0.0)\n"
      "               break;\n"
      "            throughput *= s.base;\n"
      "         }\n"
      "         float nDotV = max(abs(dot(N, V)), 1e-4);\n"
      "         float nDotL = max(abs(dot(N, L)), 1e-4);\n"
      "         float nDotH = max(dot(N, Hm), 1e-4);\n"
      "         throughput *= min(cosI * smithG1(nDotV, ta) * smithG1(nDotL, ta) / (nDotV * nDotH), 4.0);\n"
      "         prevPdfBsdf = -1.0;\n"
      "      } else {\n"
      "         float alpha = max(0.002, s.rough * s.rough);\n"
      "         vec3 p = lobeProbs(s, max(dot(N, V), 1e-4));\n"
      "         float pick = rand(rng);\n"
      "         rayKind = (pick >= p.x && pick < p.x + p.y) ? 1 : 2;\n"
      "         if (pick < p.x)\n"
      "            L = reflect(-V, sampleGGX(uBsdf, N, alpha));\n"
      "         else if (pick < p.x + p.y)\n"
      "            L = sampleCosineHemisphere(uBsdf, N);\n"
      "         else\n"
      "            L = reflect(-V, sampleGGX(uBsdf, N, max(0.002, s.ccRough * s.ccRough)));\n"
      "         if (dot(N, L) <= 1e-5 || dot(Ng, L) <= 0.0)\n"
      "            break;\n"
      "\n"
      "         float pdfBsdf = 0.0;\n"
      "         vec3 bsdfCos = evalOpaque(N, V, L, s, pdfBsdf);\n"
      "         if (pdfBsdf <= 1e-6)\n"
      "            break;\n"
      "         throughput *= bsdfCos / pdfBsdf;\n"
      "         prevPdfBsdf = pdfBsdf * opaqueW;\n"
      "      }\n"
      "      // Russian roulette after bounce 2.\n"
      "      if (bounce >= 2) {\n"
      "         float pSurvive = clamp(max(throughput.r, max(throughput.g, throughput.b)), 0.05, 0.95);\n"
      "         if (rand(rng) > pSurvive)\n"
      "            break;\n"
      "         throughput /= pSurvive;\n"
      "      }\n"
      "\n"
      "      rayOrigin = hitPos + (dot(L, Ng) > 0.0 ? Ng : -Ng) * eps;\n"
      "      rayDir = L;\n"
      "   }\n"
      "\n"
      "   if (any(isnan(radiance)) || any(isinf(radiance)))\n"
      "      radiance = vec3(0.0);\n"
      "\n"
      // Alpha keeps the share of samples that hit something (or the world shown as background).
      // Probe alpha packs the first hit: 1e5 when it is a back face, plus its distance (1000 = the world).
      "   if (uProbeMode == 1) coverage = probeBack * 1e5 + probeT;\n"
      "   if (uSampleIndex <= 0) {\n"
      "      fragColor = vec4(radiance, coverage);\n"
      "   } else {\n"
      "      vec4 prev = texelFetch(uPrevAccum, ivec2(gl_FragCoord.xy), 0);\n"
      "      fragColor = mix(prev, vec4(radiance, coverage), 1.0 / float(uSampleIndex + 1));\n"
      "   }\n"
      "}\n";

   // Display resolve shader: applies exposure, tonemap, and the exact IEC
   // 61966-2-1 linear-to-sRGB curve used by Geometry3DNodes.cpp.
   const char* kDisplayFrag330 =
      "#version 330 core\n"
      "in vec2 vUv;\n"
      "out vec4 fragColor;\n"
      "\n"
      "uniform sampler2D uAccum;\n"
      "uniform float uExposure;\n"
      "uniform int uTonemap;\n"
      "uniform vec3 uBgColor;\n"   // sRGB, shown as is where no sample hit, like Render 3D's clear colour
      "uniform float uBgOpacity;\n"
      "\n"
      R3D_SRGB_SRC
      "\n"
      R3D_TONEMAP_SRC
      "\n"
      "vec3 toneDisplay(vec3 c) {\n"
      "   return toneMap(c, uTonemap);\n"
      "}\n"
      "\n"
      "void main() {\n"
      "   vec4 acc = texelFetch(uAccum, ivec2(gl_FragCoord.xy), 0);\n"
      "   float cov = clamp(acc.a, 0.0, 1.0);\n"
      "   vec3 lin = acc.rgb / max(cov, 1e-4);\n"
      "   vec3 srgb = clamp(toSrgb(toneDisplay(lin * uExposure)), 0.0, 1.0);\n"
      "   fragColor = vec4(mix(uBgColor, srgb, cov), mix(uBgOpacity, 1.0, cov));\n"
      "}\n";

   unsigned int CompileStage330(GLenum stage, const char* src)
   {
      unsigned int sh = glCreateShader(stage);
      glShaderSource(sh, 1, &src, nullptr);
      glCompileShader(sh);
      GLint ok = 0;
      glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
      if (ok)
         return sh;
      char log[2048];
      glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
      std::fprintf(stderr, "Render3DPathTrace shader compile error:\n%s\n", log);
      glDeleteShader(sh);
      return 0;
   }

   unsigned int CompileProgram330(const char* fragSrc)
   {
      const unsigned int vs = CompileStage330(GL_VERTEX_SHADER, kVert330);
      if (vs == 0)
         return 0;
      const unsigned int fs = CompileStage330(GL_FRAGMENT_SHADER, fragSrc);
      if (fs == 0)
      {
         glDeleteShader(vs);
         return 0;
      }
      const unsigned int prog = glCreateProgram();
      glBindAttribLocation(prog, 0, "aPos");
      glBindAttribLocation(prog, 1, "aUv");
      glAttachShader(prog, vs);
      glAttachShader(prog, fs);
      glLinkProgram(prog);
      GLUtil::ForgetUniformLocations();
      glDeleteShader(vs);
      glDeleteShader(fs);
      GLint linked = 0;
      glGetProgramiv(prog, GL_LINK_STATUS, &linked);
      if (!linked)
      {
         char log[2048];
         glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
         std::fprintf(stderr, "Render3DPathTrace link error:\n%s\n", log);
         glDeleteProgram(prog);
         return 0;
      }
      return prog;
   }
}

Render3DPathTrace::PtMaterial Render3DPathTrace::PtMaterial::FromLinear(
   float r, float g, float b, float rough, float metal, float emR, float emG, float emB)
{
   PtMaterial m;
   m.baseColor[0] = r;
   m.baseColor[1] = g;
   m.baseColor[2] = b;
   m.roughness = rough;
   m.metallic = metal;
   m.emission[0] = emR;
   m.emission[1] = emG;
   m.emission[2] = emB;
   return m;
}

Render3DPathTrace::PtMaterial Render3DPathTrace::PtMaterial::FromMaterial(const Material& mat)
{
   PtMaterial m;
   for (int k = 0; k < 3; k++)
   {
      m.baseColor[k] = ColorSpace::SrgbToLinear(std::max(0.0f, mat.color[k]));
      m.emission[k] = ColorSpace::SrgbToLinear(std::max(0.0f, mat.emissionColor[k])) * std::max(0.0f, mat.emission);
   }
   m.metallic = std::clamp(mat.metallic, 0.0f, 1.0f);
   m.roughness = std::clamp(mat.roughness, 0.045f, 1.0f);
   m.ior = std::max(1.0001f, mat.ior);
   m.fieldProgram = mat.fieldProgram;
   std::memcpy(m.fieldParams, mat.fieldParams, sizeof(m.fieldParams));
   m.specular = std::max(0.0f, mat.specular);
   m.transmission = std::clamp(mat.transmission, 0.0f, 1.0f);
   m.transmissionRoughness = std::clamp(mat.transmissionRoughness, 0.0f, 1.0f);
   m.clearcoat = std::clamp(mat.clearcoat, 0.0f, 1.0f);
   m.clearcoatRoughness = std::clamp(mat.clearcoatRoughness, 0.02f, 1.0f);
   m.sheen = std::max(0.0f, mat.sheen);
   m.sheenRoughness = std::clamp(mat.sheenRoughness, 0.0f, 1.0f);
   for (int k = 0; k < 3; k++)
      m.sheenColor[k] = ColorSpace::SrgbToLinear(std::max(0.0f, mat.sheenColor[k]));
   m.opacity = std::clamp(mat.opacity, 0.0f, 1.0f);
   m.alphaCutoff = std::clamp(mat.alphaCutoff, 0.0f, 1.0f);
   m.textureAlpha = mat.textureAlpha ? 1 : 0;
   return m;
}

Render3DPathTrace::PtLight Render3DPathTrace::PtLight::FromRigLight(const Render3DNode::RigLight& rl)
{
   PtLight l;
   l.type = rl.type;
   std::memcpy(l.posOrDir, rl.vec, sizeof(l.posOrDir));
   std::memcpy(l.aim, rl.aim, sizeof(l.aim));
   l.areaW = std::max(0.001f, rl.areaW);
   l.areaH = std::max(0.001f, rl.areaH);
   const float cosOuter = std::cos(rl.spotAngle * kPi / 180.0f);
   l.spotCosOuter = rl.spotAngle < 0.0f ? -cosOuter : cosOuter;   // negative: Square
   l.spotSmoothW = (1.0f - cosOuter) * rl.spotPenumbra;
   l.cutoff = rl.cutoff;

   // RigLight::intensity follows Geometry3DNodes.cpp's conventions:
   // - Point/Spot/Area with hard inverse-square falloff (lightFalloff = 4 / d^2)
   //   multiply intensity by 4 in the forward shader.
   // - Sun/Directional use intensity directly as irradiance (W/m^2).
   const float scale = (rl.type == 1 || rl.type == 4 || rl.type == 5) ? (4.0f * rl.intensity) : rl.intensity;
   for (int k = 0; k < 3; k++)
      l.color[k] = ColorSpace::SrgbToLinear(std::max(0.0f, rl.color[k])) * scale;
   return l;
}

Render3DPathTrace::PtLight Render3DPathTrace::PtLight::FromLightNode(const LightNode& n)
{
   Render3DNode::RigLight rl;
   rl.From(n);
   n.ComputeVector(rl.vec);
   if (n.type == 4 || n.type == 5)
   {
      const float len = std::sqrt(rl.vec[0] * rl.vec[0] + rl.vec[1] * rl.vec[1] + rl.vec[2] * rl.vec[2]);
      if (len > 1e-6f)
      {
         rl.aim[0] = -rl.vec[0] / len;
         rl.aim[1] = -rl.vec[1] / len;
         rl.aim[2] = -rl.vec[2] / len;
      }
   }
   return FromRigLight(rl);
}

Render3DPathTrace::PtLight Render3DPathTrace::PtLight::AreaWatts(
   const float pos[3], const float aimDir[3], float width, float height, float powerWatts, const float linearRgb[3])
{
   PtLight l;
   l.type = 5;
   std::memcpy(l.posOrDir, pos, sizeof(l.posOrDir));
   float ax = aimDir[0], ay = aimDir[1], az = aimDir[2];
   const float len = std::sqrt(ax * ax + ay * ay + az * az);
   if (len > 1e-6f) { ax /= len; ay /= len; az /= len; }
   else { ax = 0.0f; ay = -1.0f; az = 0.0f; }
   l.aim[0] = ax; l.aim[1] = ay; l.aim[2] = az;
   l.areaW = std::max(0.001f, width);
   l.areaH = std::max(0.001f, height);
   // Cycles normalized area light of power P Watts has L_e * A = P / pi.
   const float fluxOverPi = powerWatts / kPi;
   for (int k = 0; k < 3; k++)
      l.color[k] = (linearRgb ? linearRgb[k] : 1.0f) * fluxOverPi;
   return l;
}

Render3DPathTrace::PtLight Render3DPathTrace::PtLight::PointWatts(
   const float pos[3], float powerWatts, const float linearRgb[3])
{
   PtLight l;
   l.type = 1;
   std::memcpy(l.posOrDir, pos, sizeof(l.posOrDir));
   const float intensitySr = powerWatts / (4.0f * kPi);
   for (int k = 0; k < 3; k++)
      l.color[k] = (linearRgb ? linearRgb[k] : 1.0f) * intensitySr;
   return l;
}

Render3DPathTrace::~Render3DPathTrace()
{
   Release();
}

void Render3DPathTrace::DestroyBufferTex(BufferTex& bt)
{
   if (bt.tex != 0)
   {
      glDeleteTextures(1, &bt.tex);
      bt.tex = 0;
   }
   if (bt.vbo != 0)
   {
      Bench::GpuMem::ReleaseBuffer(bt.vbo);
      glDeleteBuffers(1, &bt.vbo);
      bt.vbo = 0;
   }
   bt.floatCount = 0;
}

void Render3DPathTrace::UploadBufferTex(BufferTex& bt, const std::vector<float>& data, const char* label)
{
   static const float kFallback[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   const float* ptr = data.empty() ? kFallback : data.data();
   const size_t floats = data.empty() ? 4u : data.size();
   const size_t bytes = floats * sizeof(float);

   if (bt.vbo == 0)
      glGenBuffers(1, &bt.vbo);
   glBindBuffer(GL_TEXTURE_BUFFER, bt.vbo);
   glBufferData(GL_TEXTURE_BUFFER, (GLsizeiptr)bytes, ptr, GL_STATIC_DRAW);
   glBindBuffer(GL_TEXTURE_BUFFER, 0);
   Bench::GpuMem::RecordBuffer(bt.vbo, Bench::GpuMemCategory::MeshBuffers, bytes, label);

   if (bt.tex == 0)
      glGenTextures(1, &bt.tex);
   glBindTexture(GL_TEXTURE_BUFFER, bt.tex);
   glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, bt.vbo);
   glBindTexture(GL_TEXTURE_BUFFER, 0);
   bt.floatCount = floats;
}

void Render3DPathTrace::Release()
{
   if (mGrainSdfTex != 0)
      glDeleteTextures(1, &mGrainSdfTex);
   if (mGrainNoiseTex != 0)
      glDeleteTextures(1, &mGrainNoiseTex);
   mGrainSdfTex = mGrainNoiseTex = 0;
   mGrainSdfKey = 0;
   mGrain.material = -1;
   DestroyBufferTex(mTlasNodesBuf);
   DestroyBufferTex(mTlasInstBuf);
   DestroyBufferTex(mBlasNodesBuf);
   DestroyBufferTex(mBlasTrisBuf);
   DestroyBufferTex(mBlasNormalsBuf);
   DestroyBufferTex(mMaterialsBuf);
   DestroyBufferTex(mBlasUvsBuf);
   GLUtil::DestroyFbo(mAtlas);
   if (mAtlasReadFbo != 0)
   {
      glDeleteFramebuffers(1, &mAtlasReadFbo);
      mAtlasReadFbo = 0;
   }

   GLUtil::DestroyFbo(mAccum[0]);
   GLUtil::DestroyFbo(mAccum[1]);
   GLUtil::DestroyFbo(mDisplay);

   if (mProgTrace != 0)
   {
      glDeleteProgram(mProgTrace);
      mProgTrace = 0;
   }
   if (mProgDisplay != 0)
   {
      glDeleteProgram(mProgDisplay);
      mProgDisplay = 0;
   }
   mShadersTried = false;
   mSceneUploaded = false;
   mSampleIndex = 0;
}

unsigned int Render3DPathTrace::CompileTrace()
{
   std::string base = kTraceFrag330;
   base.insert(base.find("//@GRAIN@"), kPtGrainGlsl);
   if (mFldGlsl.empty())
      return CompileProgram330(base.c_str());
   std::string src = base;
   const size_t at = src.find("//@FLD_MAT_LIB@");
   if (at != std::string::npos) src.insert(at, mFldGlsl);
   unsigned int prog = CompileProgram330(src.c_str());
   if (prog == 0 && !mFldIds.empty()) // row 1.5: mark the programs that fail alone, trace the rest
   {
      Field::IsolateFailingPrograms(mFldIds, Field::MaterialLang::Glsl, [&base](const std::string& one) -> std::string {
         std::string s1 = base;
         const size_t a1 = s1.find("//@FLD_MAT_LIB@");
         if (a1 != std::string::npos) s1.insert(a1, one);
         const unsigned int p1 = CompileProgram330(s1.c_str());
         if (p1 != 0) { glDeleteProgram(p1); return std::string(); }
         return "GLSL: does not compile in the GL path tracer";
      });
      mFldGlsl = Field::BuildMaterialLibrary(mFldIds, Field::MaterialLang::Glsl, mFldKey);
      src = base;
      const size_t a2 = src.find("//@FLD_MAT_LIB@");
      if (a2 != std::string::npos) src.insert(a2, mFldGlsl);
      prog = mFldGlsl.empty() ? 0u : CompileProgram330(src.c_str());
   }
   if (prog == 0) // a library that does not build here: trace with the knobs rather than not at all
   {
      mFldGlsl.clear();
      prog = CompileProgram330(base.c_str());
   }
   return prog;
}

bool Render3DPathTrace::EnsureShaders()
{
   if (mShadersTried)
      return mProgTrace != 0 && mProgDisplay != 0;
   mShadersTried = true;
   mProgTrace = CompileTrace();
   mProgDisplay = CompileProgram330(kDisplayFrag330);
   return mProgTrace != 0 && mProgDisplay != 0;
}

bool Render3DPathTrace::EnsureTargets(int w, int h)
{
   if (w <= 0 || h <= 0)
      return false;
   if (mWidth != w || mHeight != h)
   {
      mWidth = w;
      mHeight = h;
      mSampleIndex = 0;
      mAccumReadIdx = 0;
      mStripY = 0;
      mStripRows = 0;
   }
   return GLUtil::EnsureFbo(mAccum[0], w, h, GL_RGBA32F, "PtAccum0") &&
          GLUtil::EnsureFbo(mAccum[1], w, h, GL_RGBA32F, "PtAccum1") &&
          GLUtil::EnsureFbo(mDisplay, w, h, GL_RGBA8, "PtDisplay");
}

void Render3DPathTrace::BuildAtlas(const std::vector<PtMaterial>& materials, std::vector<float>& rects)
{
   rects.assign(materials.size() * PtMaterial::kMapSlots * 4, 0.0f);
   struct Entry
   {
      unsigned int tex = 0;
      int w = 0, h = 0;   // source size
      int aw = 0, ah = 0; // size in the atlas
      int x = 0, y = 0;
   };
   std::vector<Entry> entries;
   for (const PtMaterial& m : materials)
      for (unsigned int tex : m.maps)
      {
         if (tex == 0 || std::any_of(entries.begin(), entries.end(), [&](const Entry& e) { return e.tex == tex; }))
            continue;
         Entry e;
         e.tex = tex;
         glBindTexture(GL_TEXTURE_2D, tex);
         glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &e.w);
         glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &e.h);
         if (e.w > 0 && e.h > 0)
            entries.push_back(e);
      }
   glBindTexture(GL_TEXTURE_2D, 0);
   if (entries.empty())
   {
      GLUtil::EnsureFbo(mAtlas, 1, 1, GL_RGBA8, "PtAtlas");   // a real texture for the sampler
      return;
   }

   // Shelf packing, tallest first, into the smallest square up to 4096 that holds every map at
   // up to 2048 px a side; when they don't fit, every map halves and it tries again.
   std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.h > b.h; });
   int side = 0;
   for (int cap = 2048; cap >= 16 && side == 0; cap /= 2)
      for (int s = 256; s <= 4096 && side == 0; s *= 2)
      {
         int x = 0, y = 0, shelf = 0;
         bool fits = true;
         for (Entry& e : entries)
         {
            const float k = std::min(1.0f, (float)cap / (float)std::max(e.w, e.h));
            e.aw = std::max(1, (int)(e.w * k));
            e.ah = std::max(1, (int)(e.h * k));
            if (x + e.aw > s)
            {
               x = 0;
               y += shelf;
               shelf = 0;
            }
            if (e.aw > s || y + e.ah > s)
            {
               fits = false;
               break;
            }
            e.x = x;
            e.y = y;
            x += e.aw;
            shelf = std::max(shelf, e.ah);
         }
         if (fits)
            side = s;
      }
   if (side == 0 || !GLUtil::EnsureFbo(mAtlas, side, side, GL_RGBA8, "PtAtlas"))
      return;

   GLint prevRead = 0, prevDraw = 0;
   glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevRead);
   glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDraw);
   const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
   glDisable(GL_SCISSOR_TEST);
   if (mAtlasReadFbo == 0)
      glGenFramebuffers(1, &mAtlasReadFbo);
   glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mAtlas.fbo);
   glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
   glClear(GL_COLOR_BUFFER_BIT);
   glBindFramebuffer(GL_READ_FRAMEBUFFER, mAtlasReadFbo);
   for (const Entry& e : entries)
   {
      glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, e.tex, 0);
      if (glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
         glBlitFramebuffer(0, 0, e.w, e.h, e.x, e.y, e.x + e.aw, e.y + e.ah, GL_COLOR_BUFFER_BIT, GL_LINEAR);
   }
   glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
   glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)prevRead);
   glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDraw);
   if (scissor)
      glEnable(GL_SCISSOR_TEST);
   glBindTexture(GL_TEXTURE_2D, mAtlas.tex);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
   glBindTexture(GL_TEXTURE_2D, 0);

   for (size_t i = 0; i < materials.size(); i++)
      for (int k = 0; k < PtMaterial::kMapSlots; k++)
         for (const Entry& e : entries)
            if (e.tex == materials[i].maps[k])
            {
               float* r = &rects[(i * PtMaterial::kMapSlots + k) * 4];
               r[0] = (float)e.x / side;
               r[1] = (float)e.y / side;
               r[2] = (float)e.aw / side;
               r[3] = (float)e.ah / side;
            }
}

bool Render3DPathTrace::UploadScene(const std::vector<Mesh>& meshes,
                                    const std::vector<Bvh::Instance>& instances,
                                    const std::vector<PtMaterial>& materials)
{
   std::vector<Bvh::Blas> blases(meshes.size());
   std::vector<int> blasNodeOffset(meshes.size(), 0);
   std::vector<int> blasTriOffset(meshes.size(), 0);

   std::vector<float> allBlasNodes;
   std::vector<float> allBlasTris;
   std::vector<float> allBlasNormals;
   std::vector<float> allBlasUvs;

   for (size_t m = 0; m < meshes.size(); m++)
   {
      const Mesh& mesh = meshes[m];
      blases[m].Build(mesh, 0);
      blasNodeOffset[m] = (int)(allBlasNodes.size() / 8);
      blasTriOffset[m] = (int)(allBlasTris.size() / 12);

      allBlasNodes.insert(allBlasNodes.end(), blases[m].nodeTexels.begin(), blases[m].nodeTexels.end());
      allBlasTris.insert(allBlasTris.end(), blases[m].triTexels.begin(), blases[m].triTexels.end());

      const int triCount = blases[m].TriCount();
      for (int i = 0; i < triCount; i++)
      {
         const int origTri = Bvh::FloatAsInt(blases[m].triTexels[(size_t)i * 12 + 3]);
         const Vertex& v0 = mesh.vertices[mesh.indices[(size_t)origTri * 3 + 0]];
         const Vertex& v1 = mesh.vertices[mesh.indices[(size_t)origTri * 3 + 1]];
         const Vertex& v2 = mesh.vertices[mesh.indices[(size_t)origTri * 3 + 2]];

         float fnx = 0.0f, fny = 1.0f, fnz = 0.0f;
         {
            const float e1x = v1.px - v0.px, e1y = v1.py - v0.py, e1z = v1.pz - v0.pz;
            const float e2x = v2.px - v0.px, e2y = v2.py - v0.py, e2z = v2.pz - v0.pz;
            fnx = e1y * e2z - e1z * e2y;
            fny = e1z * e2x - e1x * e2z;
            fnz = e1x * e2y - e1y * e2x;
            const float len = std::sqrt(fnx * fnx + fny * fny + fnz * fnz);
            if (len > 1e-8f) { fnx /= len; fny /= len; fnz /= len; }
         }

         auto pushNormal = [&](const Vertex& v)
         {
            const float nlen2 = v.nx * v.nx + v.ny * v.ny + v.nz * v.nz;
            if (nlen2 > 1e-6f)
            {
               allBlasNormals.push_back(v.nx);
               allBlasNormals.push_back(v.ny);
               allBlasNormals.push_back(v.nz);
               allBlasNormals.push_back(0.0f);
            }
            else
            {
               allBlasNormals.push_back(fnx);
               allBlasNormals.push_back(fny);
               allBlasNormals.push_back(fnz);
               allBlasNormals.push_back(0.0f);
            }
         };
         pushNormal(v0);
         pushNormal(v1);
         pushNormal(v2);
         const float uvs[8] = { v0.u, v0.v, v1.u, v1.v, v2.u, v2.v, 0.0f, 0.0f };
         allBlasUvs.insert(allBlasUvs.end(), uvs, uvs + 8);
      }
   }

   Bvh::Tlas tlas;
   tlas.Build(instances, blases);

   // Pack 4 vec4 texels (16 floats) per instance:
   //   0..2: row-major 3x4 world-to-local invTransform
   //   3:    (IntAsFloat(blasNodeBase), IntAsFloat(blasTriBase), IntAsFloat(materialId), 0)
   std::vector<float> instTexels(tlas.instances.size() * 16, 0.0f);
   for (size_t i = 0; i < tlas.instances.size(); i++)
   {
      const Bvh::Instance& inst = tlas.instances[i];
      float* dst = &instTexels[i * 16];
      std::memcpy(dst, inst.invTransform, 12 * sizeof(float));
      const int bIdx = (inst.blasIndex >= 0 && inst.blasIndex < (int)meshes.size()) ? inst.blasIndex : 0;
      const int nodeBase = (bIdx < (int)blasNodeOffset.size() ? blasNodeOffset[(size_t)bIdx] : 0) + inst.blasRootIndex;
      const int triBase = bIdx < (int)blasTriOffset.size() ? blasTriOffset[(size_t)bIdx] : 0;
      dst[12] = Bvh::IntAsFloat(nodeBase);
      dst[13] = Bvh::IntAsFloat(triBase);
      dst[14] = Bvh::IntAsFloat(inst.materialId);
      dst[15] = 0.0f;
   }

   // 20 texels per material: base + metallic; roughness + emission; ior, specular, transmission,
   // its roughness; clear coat, its roughness, sheen, its roughness; sheen colour; then the maps:
   // (space, wrap, normal strength, bump); (scale, any map); rotate; translate; box lo; box hi;
   // and the nine map rects in the atlas. Opacity, alpha cutoff and texture alpha ride in the spare w slots.
   std::vector<PtMaterial> mats = materials;
   if (mats.empty())
      mats.push_back(PtMaterial());
   std::vector<float> rects;
   BuildAtlas(mats, rects);
   constexpr size_t kMatFloats = 24 * 4;   // texels 20..23: the field program's live knobs (row 3.4)
   std::vector<float> matTexels(mats.size() * kMatFloats, 0.0f);
   for (size_t i = 0; i < mats.size(); i++)
   {
      const PtMaterial& m = mats[i];
      float anyMap = 0.0f;
      for (int k = 0; k < PtMaterial::kMapSlots; k++)
         anyMap = std::max(anyMap, rects[(i * PtMaterial::kMapSlots + k) * 4 + 2] > 0.0f ? 1.0f : 0.0f);
      const float t[44] = { m.baseColor[0], m.baseColor[1], m.baseColor[2], m.metallic,
                            m.roughness, m.emission[0], m.emission[1], m.emission[2],
                            m.ior, m.specular, m.transmission, m.transmissionRoughness,
                            m.clearcoat, m.clearcoatRoughness, m.sheen, m.sheenRoughness,
                            m.sheenColor[0], m.sheenColor[1], m.sheenColor[2], m.opacity,
                            (float)m.mapSpace, (float)m.wrap, m.normalStrength, (float)m.normalBump,
                            m.mapScale[0], m.mapScale[1], m.mapScale[2], anyMap,
                            m.mapRotate[0], m.mapRotate[1], m.mapRotate[2], m.alphaCutoff,
                            m.mapTranslate[0], m.mapTranslate[1], m.mapTranslate[2], (float)m.textureAlpha,
                            m.objLo[0], m.objLo[1], m.objLo[2], (float)m.fieldProgram,
                            m.objHi[0], m.objHi[1], m.objHi[2], (float)m.rayHide };
      float* dst = &matTexels[i * kMatFloats];
      std::memcpy(dst, t, sizeof(t));
      std::memcpy(dst + 44, &rects[i * PtMaterial::kMapSlots * 4], PtMaterial::kMapSlots * 4 * sizeof(float));
      std::memcpy(dst + 80, m.fieldParams, sizeof(m.fieldParams));
   }

   UploadBufferTex(mTlasNodesBuf, tlas.nodeTexels, "PtTlasNodes");
   UploadBufferTex(mTlasInstBuf, instTexels, "PtTlasInstances");
   UploadBufferTex(mBlasNodesBuf, allBlasNodes, "PtBlasNodes");
   UploadBufferTex(mBlasTrisBuf, allBlasTris, "PtBlasTris");
   UploadBufferTex(mBlasNormalsBuf, allBlasNormals, "PtBlasNormals");
   UploadBufferTex(mMaterialsBuf, matTexels, "PtMaterials");
   {
      std::vector<int> ids;
      for (const PtMaterial& m : materials)
         if (m.fieldProgram != 0) ids.push_back(m.fieldProgram);
      unsigned long long key = 0;
      std::string lib = Field::BuildMaterialLibrary(ids, Field::MaterialLang::Glsl, key);
      if (key != mFldKey)
      {
         mFldKey = key;
         mFldIds = ids;
         mFldGlsl = std::move(lib);
         if (mShadersTried)
         {
            if (mProgTrace != 0) glDeleteProgram(mProgTrace);
            mProgTrace = CompileTrace();
         }
      }
   }
   if (allBlasUvs.empty())
      allBlasUvs.assign(8, 0.0f);
   UploadBufferTex(mBlasUvsBuf, allBlasUvs, "PtBlasUvs");

   mSceneUploaded = !tlas.Empty();
   ResetAccumulation();
   return true;
}

namespace
{
   unsigned int UploadVolume(unsigned int tex, int nx, int ny, int nz, const float* data, GLint wrap)
   {
      if (tex == 0)
         glGenTextures(1, &tex);
      GLint prev = 0;
      glGetIntegerv(GL_TEXTURE_BINDING_3D, &prev);
      glBindTexture(GL_TEXTURE_3D, tex);
      glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, wrap);
      glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, wrap);
      glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, wrap);
      glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
      glTexImage3D(GL_TEXTURE_3D, 0, GL_R32F, nx, ny, nz, 0, GL_RED, GL_FLOAT, data);
      glBindTexture(GL_TEXTURE_3D, (GLuint)prev);
      return tex;
   }
}

const Grain::Noise& Render3DPathTrace::GrainNoise()
{
   static const Grain::Noise noise = []() {
      Grain::Noise n;
      n.Build(1);
      return n;
   }();
   return noise;
}

void Render3DPathTrace::SetGrain(const PtGrain& grain, const Grain::Distance* sdf)
{
   mGrain = grain;
   if (grain.material < 0 || sdf == nullptr || sdf->data.empty())
   {
      mGrain.material = -1;
      return;
   }
   if (mGrainNoiseTex == 0)
      mGrainNoiseTex = UploadVolume(0, Grain::kNoiseSide, Grain::kNoiseSide, Grain::kNoiseSide,
                                    GrainNoise().data.data(), GL_REPEAT);
   if (mGrainSdfTex == 0 || mGrainSdfKey != grain.sdfKey)
   {
      mGrainSdfTex = UploadVolume(mGrainSdfTex, sdf->nx, sdf->ny, sdf->nz, sdf->data.data(), GL_CLAMP_TO_EDGE);
      mGrainSdfKey = grain.sdfKey;
   }
   for (int a = 0; a < 3; a++)
      mGrainSdfLo[a] = sdf->lo[a];
   mGrainSdfDims[0] = (float)sdf->nx;
   mGrainSdfDims[1] = (float)sdf->ny;
   mGrainSdfDims[2] = (float)sdf->nz;
   mGrainSdfH = sdf->h;
}

bool Render3DPathTrace::DebugGrainDepth(int width, int height, std::vector<float>& outTGrain)
{
   mGrainDebug = true;
   ResetAccumulation();
   const bool ok = StepSamples(width, height, 1, false);
   mGrainDebug = false;
   if (!ok)
      return false;
   std::vector<float> raw((size_t)width * height * 4u);
   GLint prevFbo = 0;
   glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
   glBindFramebuffer(GL_FRAMEBUFFER, mAccum[mAccumReadIdx].fbo);
   glPixelStorei(GL_PACK_ALIGNMENT, 1);
   glReadPixels(0, 0, width, height, GL_RGBA, GL_FLOAT, raw.data());
   glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
   outTGrain.resize((size_t)width * height * 2u);
   for (size_t i = 0; i < (size_t)width * height; i++)
   {
      outTGrain[i * 2] = raw[i * 4];
      outTGrain[i * 2 + 1] = raw[i * 4 + 1];
   }
   ResetAccumulation();
   return true;
}

void Render3DPathTrace::SetLights(const std::vector<PtLight>& lights)
{
   mLights = lights;
   if ((int)mLights.size() > kPtMaxLights)
      mLights.resize((size_t)kPtMaxLights);
   ResetAccumulation();
}

void Render3DPathTrace::SetWorldColorLinear(float r, float g, float b)
{
   mWorldColor[0] = r;
   mWorldColor[1] = g;
   mWorldColor[2] = b;
   mEnvTex = 0;
   mEnvGradient = false;
   ResetAccumulation();
}

void Render3DPathTrace::SetCameraLookAt(const float eye[3], const float target[3], const float up[3],
                                        float fovDegrees, float aspect)
{
   std::memcpy(mCamEye, eye, sizeof(mCamEye));
   float fx = target[0] - eye[0];
   float fy = target[1] - eye[1];
   float fz = target[2] - eye[2];
   const float flen = std::sqrt(fx * fx + fy * fy + fz * fz);
   if (flen > 1e-6f) { fx /= flen; fy /= flen; fz /= flen; }
   else { fx = 0.0f; fy = 0.0f; fz = -1.0f; }

   float rx = fy * up[2] - fz * up[1];
   float ry = fz * up[0] - fx * up[2];
   float rz = fx * up[1] - fy * up[0];
   const float rlen = std::sqrt(rx * rx + ry * ry + rz * rz);
   if (rlen > 1e-6f) { rx /= rlen; ry /= rlen; rz /= rlen; }
   else { rx = 1.0f; ry = 0.0f; rz = 0.0f; }

   const float ux = ry * fz - rz * fy;
   const float uy = rz * fx - rx * fz;
   const float uz = rx * fy - ry * fx;

   mCamForward[0] = fx; mCamForward[1] = fy; mCamForward[2] = fz;
   mCamRight[0] = rx;   mCamRight[1] = ry;   mCamRight[2] = rz;
   mCamUp[0] = ux;      mCamUp[1] = uy;      mCamUp[2] = uz;

   mAspect = std::max(1e-3f, aspect);
   mTanHalfFovY = std::tan(fovDegrees * 0.5f * kPi / 180.0f);
   mOrthoHalfH = 0.0f;
   ResetAccumulation();
}

void Render3DPathTrace::SetCameraBasis(const float eye[3], const float right[3], const float up[3],
                                       const float forward[3], float tanHalfFovY, float aspect, float orthoHalfH)
{
   std::memcpy(mCamEye, eye, sizeof(mCamEye));
   std::memcpy(mCamRight, right, sizeof(mCamRight));
   std::memcpy(mCamUp, up, sizeof(mCamUp));
   std::memcpy(mCamForward, forward, sizeof(mCamForward));
   mTanHalfFovY = tanHalfFovY;
   mAspect = std::max(1e-3f, aspect);
   mOrthoHalfH = std::max(0.0f, orthoHalfH);
   ResetAccumulation();
}

void Render3DPathTrace::SetEnvironment(unsigned int equirectTex, float rotationRad, float intensity,
                                       const float skyLin[3], const float horizonLin[3], const float groundLin[3])
{
   mEnvTex = equirectTex;
   mEnvGradient = true;
   mEnvRotation = rotationRad;
   mEnvIntensity = intensity;
   std::memcpy(mEnvSky, skyLin, sizeof(mEnvSky));
   std::memcpy(mEnvHorizon, horizonLin, sizeof(mEnvHorizon));
   std::memcpy(mEnvGround, groundLin, sizeof(mEnvGround));
   ResetAccumulation();
}

void Render3DPathTrace::SetBackground(bool worldAsBackground, const float srgb[3], float opacity)
{
   mEnvAsBg = worldAsBackground;
   std::memcpy(mBgColor, srgb, sizeof(mBgColor));
   mBgOpacity = opacity;
}

void Render3DPathTrace::SetLens(float radius, float focusDistance, int blades, float rotationRad, float ratio)
{
   mLensRadius = std::max(0.0f, radius);
   mFocusDist = std::max(1e-3f, focusDistance);
   mBokeh[0] = blades >= 3 ? (float)std::min(blades, 16) : 0.0f;
   mBokeh[1] = rotationRad;
   mBokeh[2] = std::clamp(ratio, 0.01f, 2.0f);
}

void Render3DPathTrace::SetCameraFromNode(const CameraNode& cam, float aspect)
{
   float eye[3];
   cam.ComputeEye(eye);
   const float target[3] = { cam.targetX, cam.targetY, cam.targetZ };
   const float rollRad = cam.roll * kPi / 180.0f;
   const float up[3] = { std::sin(rollRad), std::cos(rollRad), 0.0f };
   SetCameraLookAt(eye, target, up, cam.fov, aspect);
}

void Render3DPathTrace::ResetAccumulation()
{
   mSampleIndex = 0;
   mAccumReadIdx = 0;
   mStripY = 0;
}

bool Render3DPathTrace::StepSamples(int width, int height, int numSamples, bool resolveDisplay, int y0, int rows)
{
   if (numSamples <= 0)
      return true;
   if (!EnsureShaders() || !EnsureTargets(width, height))
      return false;

   const int lightCount = std::min((int)mLights.size(), (int)kPtMaxLights);
   int lTypes[kPtMaxLights] = {};
   float lPos[kPtMaxLights * 3] = {};
   float lAim[kPtMaxLights * 3] = {};
   float lCol[kPtMaxLights * 3] = {};
   float lArea[kPtMaxLights * 2] = {};
   float lSpot[kPtMaxLights * 3] = {};
   float lTerms[kPtMaxLights * 3] = {};
   for (int i = 0; i < lightCount; i++)
   {
      const PtLight& l = mLights[(size_t)i];
      lTypes[i] = l.type;
      std::memcpy(&lPos[i * 3], l.posOrDir, 3 * sizeof(float));
      std::memcpy(&lAim[i * 3], l.aim, 3 * sizeof(float));
      std::memcpy(&lCol[i * 3], l.color, 3 * sizeof(float));
      lArea[i * 2 + 0] = l.areaW;
      lArea[i * 2 + 1] = l.areaH;
      lSpot[i * 3 + 0] = l.spotCosOuter;
      lSpot[i * 3 + 1] = l.spotSmoothW;
      lSpot[i * 3 + 2] = l.cutoff;
      lTerms[i * 3 + 0] = l.diffuse;
      lTerms[i * 3 + 1] = l.specular;
      lTerms[i * 3 + 2] = l.falloff;
   }

   // A strip (rows < height) traces only rows y0.. into the other target and copies them back, so
   // the read target keeps the whole running mean; the sample counts once its last strip is in.
   const bool strip = rows > 0 && rows < height;
   if (strip)
   {
      glEnable(GL_SCISSOR_TEST);
      glScissor(0, y0, width, rows);
   }
   for (int s = 0; s < numSamples; s++)
   {
      const int writeIdx = (mAccumReadIdx + 1) & 1;
      const unsigned int prevTex = mAccum[mAccumReadIdx].tex;
      const int curSample = mSampleIndex;

      GLUtil::RunShaderPass(mAccum[writeIdx], mProgTrace, [&]()
      {
         glActiveTexture(GL_TEXTURE0);
         glBindTexture(GL_TEXTURE_2D, prevTex);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgTrace, "uPrevAccum"), 0);

         auto bindBuf = [&](int unit, unsigned int tex, const char* name)
         {
            glActiveTexture(GL_TEXTURE0 + unit);
            glBindTexture(GL_TEXTURE_BUFFER, tex);
            glUniform1i(GLUtil::UniformLoc(mProgTrace, name), unit);
         };
         bindBuf(1, mTlasNodesBuf.tex, "uTlasNodes");
         bindBuf(2, mTlasInstBuf.tex, "uTlasInstances");
         bindBuf(3, mBlasNodesBuf.tex, "uBlasNodes");
         bindBuf(4, mBlasTrisBuf.tex, "uBlasTris");
         bindBuf(5, mBlasNormalsBuf.tex, "uBlasNormals");
         bindBuf(6, mMaterialsBuf.tex, "uMaterials");
         bindBuf(8, mBlasUvsBuf.tex, "uBlasUvs");
         // The grain body (Crumble): units 10 and 11.
         const bool grain = mGrain.material >= 0 && mGrainSdfTex != 0 && mGrainNoiseTex != 0;
         glUniform1i(INFINITE_UNIFORM_LOC(mProgTrace, "uGrainMat"), grain ? mGrain.material : -1);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgTrace, "uGrainDebug"), mGrainDebug ? 1 : 0);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgTrace, "uGrainSdf"), 10);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgTrace, "uGrainNoise"), 11);
         if (grain)
         {
            glActiveTexture(GL_TEXTURE10);
            glBindTexture(GL_TEXTURE_3D, mGrainSdfTex);
            glActiveTexture(GL_TEXTURE11);
            glBindTexture(GL_TEXTURE_3D, mGrainNoiseTex);
            const Grain::Field& f = mGrain.field;
            glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uGSdfLo"), 1, mGrainSdfLo);
            glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uGSdfDims"), 1, mGrainSdfDims);
            glUniform1f(INFINITE_UNIFORM_LOC(mProgTrace, "uGSdfH"), mGrainSdfH);
            glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uGBoundsLo"), 1, mGrain.lo);
            glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uGBoundsHi"), 1, mGrain.hi);
            glUniform4f(INFINITE_UNIFORM_LOC(mProgTrace, "uGA"), f.ell, f.sigRough, f.sigLoose, f.thin);
            glUniform4f(INFINITE_UNIFORM_LOC(mProgTrace, "uGB"), f.fine, f.fall, f.start, f.width);
            glUniform4f(INFINITE_UNIFORM_LOC(mProgTrace, "uGC"), f.patch, (float)f.radial, f.maxGrad, f.thickness);
            glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uGCentre"), 1, f.centre);
            glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uGDir"), 1, f.dir);
            glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uGOff"), 1, f.off);
            glUniform4f(INFINITE_UNIFORM_LOC(mProgTrace, "uGColor"), mGrain.color[0], mGrain.color[1], mGrain.color[2], mGrain.tint);
            glUniform2f(INFINITE_UNIFORM_LOC(mProgTrace, "uGLook"), mGrain.speckle, mGrain.roughness);
         }
         glActiveTexture(GL_TEXTURE9);
         glBindTexture(GL_TEXTURE_2D, mAtlas.tex);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgTrace, "uAtlas"), 9);

         glUniform1i(INFINITE_UNIFORM_LOC(mProgTrace, "uSampleIndex"), curSample);
         glUniform1f(INFINITE_UNIFORM_LOC(mProgTrace, "uFldTime"), mFldTime);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgTrace, "uMaxBounces"), maxBounces);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgTrace, "uHasTlas"), mSceneUploaded ? 1 : 0);
         glUniform2f(INFINITE_UNIFORM_LOC(mProgTrace, "uResolution"), (float)width, (float)height);

         glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uCamEye"), 1, mCamEye);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uCamForward"), 1, mCamForward);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uCamRight"), 1, mCamRight);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uCamUp"), 1, mCamUp);
         glUniform1f(INFINITE_UNIFORM_LOC(mProgTrace, "uTanHalfFovY"), mTanHalfFovY);
         glUniform1f(INFINITE_UNIFORM_LOC(mProgTrace, "uAspect"), mAspect);
         glUniform1f(INFINITE_UNIFORM_LOC(mProgTrace, "uOrthoHalfH"), mOrthoHalfH);
         glUniform1f(INFINITE_UNIFORM_LOC(mProgTrace, "uLensRadius"), mLensRadius);
         glUniform1f(INFINITE_UNIFORM_LOC(mProgTrace, "uFocusDist"), mFocusDist);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uBokeh"), 1, mBokeh);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgTrace, "uProbeMode"), mProbeMode ? 1 : 0);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uProbeLo"), 1, mProbeLo);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uProbeStep"), 1, mProbeStep);
         glUniform3iv(INFINITE_UNIFORM_LOC(mProgTrace, "uProbeDims"), 1, mProbeDims);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uWorldColor"), 1, mWorldColor);
         glActiveTexture(GL_TEXTURE7);
         glBindTexture(GL_TEXTURE_2D, mEnvTex);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgTrace, "uEnvMap"), 7);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgTrace, "uEnvMode"), mEnvTex != 0 ? 2 : mEnvGradient ? 1 : 0);
         glUniform1f(INFINITE_UNIFORM_LOC(mProgTrace, "uEnvRotation"), mEnvRotation);
         glUniform1f(INFINITE_UNIFORM_LOC(mProgTrace, "uEnvIntensity"), mEnvIntensity);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uEnvSky"), 1, mEnvSky);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uEnvHorizon"), 1, mEnvHorizon);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uEnvGround"), 1, mEnvGround);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgTrace, "uEnvAsBg"), mEnvAsBg ? 1 : 0);

         glUniform1i(INFINITE_UNIFORM_LOC(mProgTrace, "uLightCount"), lightCount);
         if (lightCount > 0)
         {
            glUniform1iv(INFINITE_UNIFORM_LOC(mProgTrace, "uLightType"), lightCount, lTypes);
            glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uLightPos"), lightCount, lPos);
            glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uLightAim"), lightCount, lAim);
            glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uLightColor"), lightCount, lCol);
            glUniform2fv(INFINITE_UNIFORM_LOC(mProgTrace, "uLightArea"), lightCount, lArea);
            glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uLightSpot"), lightCount, lSpot);
            glUniform3fv(INFINITE_UNIFORM_LOC(mProgTrace, "uLightTerms"), lightCount, lTerms);
         }
      });

      if (strip)
      {
         GLint prevRead = 0, prevDraw = 0;
         glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevRead);
         glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDraw);
         glBindFramebuffer(GL_READ_FRAMEBUFFER, mAccum[writeIdx].fbo);
         glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mAccum[mAccumReadIdx].fbo);
         glBlitFramebuffer(0, y0, width, y0 + rows, 0, y0, width, y0 + rows, GL_COLOR_BUFFER_BIT, GL_NEAREST);
         glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)prevRead);
         glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevDraw);
         if (y0 + rows >= height)
            mSampleIndex++;
         continue;
      }
      mAccumReadIdx = writeIdx;
      mSampleIndex++;
   }
   if (strip)
      glDisable(GL_SCISSOR_TEST);

   glActiveTexture(GL_TEXTURE11);
   glBindTexture(GL_TEXTURE_3D, 0);
   glActiveTexture(GL_TEXTURE10);
   glBindTexture(GL_TEXTURE_3D, 0);
   glActiveTexture(GL_TEXTURE9);
   glBindTexture(GL_TEXTURE_2D, 0);
   glActiveTexture(GL_TEXTURE8);
   glBindTexture(GL_TEXTURE_BUFFER, 0);
   glActiveTexture(GL_TEXTURE7);
   glBindTexture(GL_TEXTURE_2D, 0);
   for (int u = 6; u >= 1; u--)
   {
      glActiveTexture(GL_TEXTURE0 + u);
      glBindTexture(GL_TEXTURE_BUFFER, 0);
   }
   glActiveTexture(GL_TEXTURE0);
   glBindTexture(GL_TEXTURE_2D, 0);

   if (resolveDisplay)
      ResolveDisplay();
   return true;
}

int Render3DPathTrace::StepFrame(int width, int height, int targetSpp)
{
   if (targetSpp > 0 && mSampleIndex >= targetSpp)
      return 0;
   if (!EnsureShaders() || !EnsureTargets(width, height))
      return 0;
   // Strips as tall as the last ones' speed says fit in the budget; each is waited on, so the
   // GPU work a frame queues stays near frameBudgetMs however heavy the scene.
   if (mStripRows <= 0)
      mStripRows = std::max(8, height / 16);
   const auto tStart = std::chrono::steady_clock::now();
   const int maxSamples = std::max(1, sampleBudgetPerFrame);
   const int startSample = mSampleIndex;
   int traced = 0;
   while (targetSpp <= 0 || mSampleIndex < targetSpp)
   {
      const int rows = std::min(mStripRows, height - mStripY);
      const auto t0 = std::chrono::steady_clock::now();
      if (!StepSamples(width, height, 1, false, mStripY, rows))
         break;
      glFinish();
      const auto t1 = std::chrono::steady_clock::now();
      traced += rows;
      mStripY += rows;
      if (mStripY >= height)
         mStripY = 0;
      const double stripMs = std::max(0.05, std::chrono::duration<double, std::milli>(t1 - t0).count());
      const double rowsPerMs = (double)rows / stripMs;
      mStripRows = std::clamp((int)(rowsPerMs * frameBudgetMs * 0.8), 8, height);
      const double elapsedMs = std::chrono::duration<double, std::milli>(t1 - tStart).count();
      if (mSampleIndex - startSample >= maxSamples || elapsedMs + (double)mStripRows / rowsPerMs > frameBudgetMs)
         break;
   }
   if (traced > 0)
      ResolveDisplay();
   return traced > 0 ? 1 : 0;
}

bool Render3DPathTrace::RenderToSpp(int width, int height, int totalSpp)
{
   ResetAccumulation();
   return StepSamples(width, height, std::max(1, totalSpp), true);
}

void Render3DPathTrace::ResolveDisplay()
{
   if (mProgDisplay == 0 || mDisplay.fbo == 0)
      return;
   const unsigned int accumTex = mAccum[mAccumReadIdx].tex;
   GLUtil::RunShaderPass(mDisplay, mProgDisplay, [&]()
   {
      glActiveTexture(GL_TEXTURE0);
      glBindTexture(GL_TEXTURE_2D, accumTex);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgDisplay, "uAccum"), 0);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgDisplay, "uExposure"), exposure);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgDisplay, "uTonemap"), tonemap);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgDisplay, "uBgColor"), 1, mBgColor);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgDisplay, "uBgOpacity"), mBgOpacity);
   });
   glActiveTexture(GL_TEXTURE0);
   glBindTexture(GL_TEXTURE_2D, 0);
}

bool Render3DPathTrace::ReadDisplayRGBA8(std::vector<unsigned char>& outRgba, int& outW, int& outH) const
{
   if (mDisplay.fbo == 0 || mWidth <= 0 || mHeight <= 0)
      return false;
   outW = mWidth;
   outH = mHeight;
   std::vector<unsigned char> raw((size_t)mWidth * (size_t)mHeight * 4u);

   GLint prevFbo = 0;
   glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
   glBindFramebuffer(GL_FRAMEBUFFER, mDisplay.fbo);
   glPixelStorei(GL_PACK_ALIGNMENT, 1);
   glReadPixels(0, 0, mWidth, mHeight, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
   glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);

   // Flip bottom-to-top OpenGL readback into top-to-bottom image order.
   outRgba.resize(raw.size());
   const size_t rowBytes = (size_t)mWidth * 4u;
   for (int y = 0; y < mHeight; y++)
   {
      std::memcpy(&outRgba[(size_t)y * rowBytes],
                  &raw[(size_t)(mHeight - 1 - y) * rowBytes],
                  rowBytes);
   }
   return true;
}

bool Render3DPathTrace::TraceProbes(const float lo[3], const float step[3], const int dims[3], int dirs, int spp,
                                    std::vector<float>& out)
{
   const int count = dims[0] * dims[1] * dims[2];
   if (count <= 0 || dirs <= 0 || !mSceneUploaded)
      return false;
   mProbeMode = true;
   std::memcpy(mProbeLo, lo, sizeof(mProbeLo));
   std::memcpy(mProbeStep, step, sizeof(mProbeStep));
   std::memcpy(mProbeDims, dims, sizeof(mProbeDims));
   ResetAccumulation();
   const bool ok = StepSamples(count, dirs, std::max(1, spp), false);
   mProbeMode = false;
   if (!ok)
      return false;
   out.assign((size_t)count * (size_t)dirs * 4u, 0.0f);
   GLint prevFbo = 0;
   glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
   glBindFramebuffer(GL_FRAMEBUFFER, mAccum[mAccumReadIdx].fbo);
   glPixelStorei(GL_PACK_ALIGNMENT, 1);
   glReadPixels(0, 0, count, dirs, GL_RGBA, GL_FLOAT, out.data());
   glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
   return true;
}

bool Render3DPathTrace::ReadLinearRGBA32F(std::vector<float>& outRgba, int& outW, int& outH) const
{
   const GLUtil::Fbo& acc = mAccum[mAccumReadIdx];
   if (acc.fbo == 0 || mWidth <= 0 || mHeight <= 0)
      return false;
   outW = mWidth;
   outH = mHeight;
   std::vector<float> raw((size_t)mWidth * (size_t)mHeight * 4u);

   GLint prevFbo = 0;
   glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
   glBindFramebuffer(GL_FRAMEBUFFER, acc.fbo);
   glPixelStorei(GL_PACK_ALIGNMENT, 1);
   glReadPixels(0, 0, mWidth, mHeight, GL_RGBA, GL_FLOAT, raw.data());
   glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);

   outRgba.resize(raw.size());
   const size_t rowFloats = (size_t)mWidth * 4u;
   for (int y = 0; y < mHeight; y++)
   {
      std::memcpy(&outRgba[(size_t)y * rowFloats],
                  &raw[(size_t)(mHeight - 1 - y) * rowFloats],
                  rowFloats * sizeof(float));
   }
   return true;
}
