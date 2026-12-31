#pragma once

// The grain surface inside Render 3D's GL path tracer: core/GrainSurface.cpp's Eval() and Trace()
// line for line in GLSL. Spliced into the trace shader at //@GRAIN@ (a second literal, so MSVC's
// string length limit is not reached). The GRAINTEST selftest compares the two hit by hit.

static const char* kPtGrainGlsl = R"GLSL(
uniform int uGrainMat;            // material id of the grain body, -1 none
uniform sampler3D uGrainSdf;      // mean distance, local units
uniform sampler3D uGrainNoise;    // periodic unit variance noise
uniform vec3 uGSdfLo;
uniform vec3 uGSdfDims;
uniform float uGSdfH;
uniform vec3 uGBoundsLo;
uniform vec3 uGBoundsHi;
uniform vec4 uGA;                 // ell, sigRough, sigLoose, thin
uniform vec4 uGB;                 // fine, fall, start, width
uniform vec4 uGC;                 // patch, radial, maxGrad, thickness
uniform vec3 uGCentre;
uniform vec3 uGDir;
uniform vec3 uGOff;
uniform vec4 uGColor;             // linear grain colour, tint
uniform vec2 uGLook;              // speckle, grain roughness

const float kGClamp = 3.5;
const float kGKappa = 3.0;
const float kGBeta = 0.5;

float gSdf(vec3 p) {
   vec3 g = (p - uGSdfLo) / uGSdfH;
   vec3 c = clamp(g, vec3(0.0), uGSdfDims - 1.0);
   vec3 e = (g - c) * uGSdfH;
   float v = textureLod(uGrainSdf, (c + 0.5) / uGSdfDims, 0.0).r;
   float o2 = dot(e, e);
   return o2 > 0.0 ? sqrt(v * v + o2) : v;
}

float gNoise(vec3 q) {
   return textureLod(uGrainNoise, (q + 0.5) / 128.0, 0.0).r;
}

float gUnit(vec3 q) {
   vec3 r = vec3(dot(vec3(0.36, 0.48, -0.80), q), dot(vec3(-0.80, 0.60, 0.0), q), dot(vec3(0.48, 0.64, 0.60), q))
            + vec3(37.3, 11.9, 71.7);
   return (gNoise(q) + gNoise(r)) * 0.70710678;
}

float gMask(vec3 p) {
   vec3 u = p - uGCentre;
   float s = uGC.y == 0.0 ? dot(u, uGDir) : uGC.y * length(u);
   if (uGC.x > 0.0) {
      float q = kGKappa / max(uGC.x * 2.0, 1e-6);
      s += uGC.x * gNoise(u * q + vec3(uGOff.y + 53.0, uGOff.z, uGOff.x));
   }
   float t = clamp((s - uGB.z) / max(uGB.w, 1e-9), 0.0, 1.0);
   return t * t * (3.0 - 2.0 * t);
}

// x: f (< 0 solid), y: m (0 whole .. 1 loose), z: sigma
vec3 gEval(vec3 p) {
   float m = gMask(p);
   float sig = uGA.y + (uGA.z - uGA.y) * m;
   float mu = gSdf(vec3(p.x, p.y + uGB.y * m * m, p.z));
   float loose = uGA.w * sig + kGBeta * max(mu, 0.0);
   float g = mu + (loose - mu) * m;
   if (sig <= 0.0)
      return vec3(g, m, sig);
   float k = kGKappa / uGA.x;
   vec3 x = p * k + uGOff;
   float n = gUnit(x);
   float a = uGB.x * m;
   if (a > 0.0)
      n = sqrt(1.0 - a) * n + sqrt(a) * gUnit(2.0 * x + vec3(19.0, 47.0, 5.0));
   return vec3(g - sig * clamp(n, -kGClamp, kGClamp), m, sig);
}

// First crossing of the surface along the unit ray o + t d between tMin and tMax.
bool gTrace(vec3 o, vec3 d, float tMin, float tMax, out float tHit) {
   tHit = 0.0;
   vec3 inv = 1.0 / mix(vec3(1e-20), d, greaterThan(abs(d), vec3(1e-20)));
   vec3 b0 = (uGBoundsLo - o) * inv;
   vec3 b1 = (uGBoundsHi - o) * inv;
   vec3 nv = min(b0, b1), fv = max(b0, b1);
   float t = max(tMin, max(nv.x, max(nv.y, nv.z)));
   float t1 = min(tMax, min(fv.x, min(fv.y, fv.z)));
   if (!(t < t1))
      return false;

   float ell = uGA.x;
   float band = max(uGA.y, uGA.z) * kGClamp / kGBeta;
   float ellFine = uGB.x > 0.0 ? ell * 0.5 : ell;
   float hMin = ellFine * 0.2;
   float hMax = ell;
   float dMask = 1.5 / uGB.w * (1.0 + (uGC.x > 0.0 ? uGC.z * 0.5 : 0.0));
   float dMu = 1.0 + (uGB.y > 0.0 ? uGB.y * 3.0 / uGB.w : 0.0);
   float dSig = (uGA.z - uGA.y) * dMask;
   float dG = dMu + dMask * min(uGC.w + uGA.w * uGA.z, uGB.w);
   float dN = uGC.z / ellFine;

   bool solid = false, started = false;
   float prev = t;
   float a = 0.0, b = 0.0;
   bool found = false;
   for (int i = 0; i < 1500; i++) {
      if (t > t1)
         break;
      vec3 p = o + d * t;
      float sag = 0.0;
      if (uGB.y > 0.0) {
         float m0 = gMask(p);
         sag = uGB.y * m0 * m0;
      }
      float far = gSdf(vec3(p.x, p.y + sag, p.z)) - band;
      if (far > ell * 0.5) {
         if (started && solid) { a = prev; b = t; found = true; break; }
         started = true;
         solid = false;
         prev = t;
         t += far / dMu;
         continue;
      }
      vec3 s = gEval(p);
      bool here = s.x < 0.0;
      if (!started) {
         started = true;
         solid = here;
      } else if (here != solid) {
         a = prev;
         b = t;
         found = true;
         break;
      }
      prev = t;
      float L = dG + min(uGA.z, s.z + dSig * hMax) * dN + dSig * (kGClamp + uGA.w);
      t += clamp(abs(s.x) / L, hMin, hMax);
   }
   if (!found)
      return false;
   for (int i = 0; i < 8; i++) {
      float c = 0.5 * (a + b);
      if ((gEval(o + d * c).x < 0.0) == solid)
         a = c;
      else
         b = c;
   }
   tHit = 0.5 * (a + b);
   return true;
}

vec3 gGradient(vec3 p) {
   float e = max(uGA.x / kGKappa * 0.5, 1e-5);
   return vec3(gEval(p + vec3(e, 0.0, 0.0)).x - gEval(p - vec3(e, 0.0, 0.0)).x,
               gEval(p + vec3(0.0, e, 0.0)).x - gEval(p - vec3(0.0, e, 0.0)).x,
               gEval(p + vec3(0.0, 0.0, e)).x - gEval(p - vec3(0.0, 0.0, e)).x);
}
)GLSL";
