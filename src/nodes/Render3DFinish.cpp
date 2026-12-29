// Render 3D's film finish: glare, contrast, vignette and grain over the finished picture, whichever engine drew it.
//
// Brand colours are the reason it is written the way it is. Contrast, vignette and grain work on a pixel's brightest
// channel and then scale all three channels by the same factor in linear light, so hue and saturation stay where they
// were. Glare is the one step that mixes neighbouring light, as a lens does.
//
// Glare: the picture's light, highlights lifted back above white, taken down a half-size chain and up again with the
// widest levels leading, then mixed in so the picture's total light stays the same.
// Grain: value noise from an integer hash of the pixel cell and the frame's time, so the same moment has the same
// grain in every render, whichever frames are rendered beside it. Strongest in the mid tones.
// Half a code of noise is always added last: a soft studio backdrop would show bands otherwise.
#include "Geometry3DNodes.h"
#include "GLUtil.h"
#include "Render3DTonemap.h"
#include "Transport.h"

#include "gl3.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace
{
   const char* kHead =
      "#version 330 core\n"
      "in vec2 vUv;\n"
      "out vec4 fragColor;\n"
      R3D_SRGB_SRC
      "float peak(vec3 c) { return max(c.r, max(c.g, c.b)); }\n";

   // uFirst: read the encoded picture and lift what the tone map pressed under white; else a plain halving.
   const char* kGlareBody =
      "uniform sampler2D uSrc, uBelow;\n"
      "uniform vec2 uTexel;\n" // of uSrc going down, of uBelow going up
      "uniform int uStep;\n"   // 0 first, 1 down, 2 up
      "vec3 tap(vec2 o) {\n"
      "   vec4 t = texture(uSrc, vUv + o * uTexel);\n"
      "   if (uStep != 0) return t.rgb;\n"
      "   vec3 c = toLinear(t.rgb);\n"
      "   float p = min(peak(c), 1.0), p2 = p * p, p4 = p2 * p2;\n"
      "   return c * (1.0 + 3.0 * p4 * p4);\n"
      "}\n"
      "vec3 tent(float x, float y) { return texture(uBelow, vUv + vec2(x, y) * uTexel).rgb; }\n"
      "void main() {\n"
      "   if (uStep == 2) {\n"
      "      vec3 s = (tent(0.0, 0.0) * 4.0 + (tent(0.0, 1.0) + tent(-1.0, 0.0) + tent(1.0, 0.0) + tent(0.0, -1.0)) * 2.0\n"
      "             + tent(-1.0, 1.0) + tent(1.0, 1.0) + tent(-1.0, -1.0) + tent(1.0, -1.0)) / 16.0;\n"
      "      fragColor = vec4(mix(texture(uSrc, vUv).rgb, s, 0.8), 1.0);\n"
      "      return;\n"
      "   }\n"
      "   fragColor = vec4(tap(vec2(0.0)) * 0.25 + (tap(vec2(-1.0, -1.0)) + tap(vec2(1.0, -1.0)) + tap(vec2(-1.0, 1.0)) + tap(vec2(1.0, 1.0))) * 0.125\n"
      "             + (tap(vec2(-1.0, 0.0)) + tap(vec2(1.0, 0.0)) + tap(vec2(0.0, -1.0)) + tap(vec2(0.0, 1.0))) * 0.0625, 1.0);\n"
      "}\n";

   const char* kFinishBody =
      "uniform sampler2D uSrc, uGlareTex;\n"
      "uniform float uGlare, uContrast, uVignette, uGrain, uCell, uDither;\n"
      "uniform vec2 uSize;\n"
      "uniform uint uSeed;\n"
      "uint mixBits(uint h) { h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16; return h; }\n"
      "float white(ivec2 p, uint k) { return float(mixBits(uint(p.x) + mixBits(uint(p.y) + mixBits(uSeed + k)))) / 4294967295.0; }\n"
      // Two uniform draws make a triangle, close enough to a bell; mean 0, variance 1/6.
      "float bell(ivec2 p) { return white(p, 1u) + white(p, 2u) - 1.0; }\n"
      // Smooth noise at uCell pixels a grain, brought back to one strength at every size.
      "float grainAt(vec2 px) {\n"
      "   vec2 g = px / uCell, f = fract(g); ivec2 i = ivec2(floor(g));\n"
      "   if (uCell <= 1.0) return bell(ivec2(px)) * 2.45;\n"
      "   vec2 a = 1.0 - f;\n"
      "   float s = bell(i) * a.x * a.y + bell(i + ivec2(1, 0)) * f.x * a.y + bell(i + ivec2(0, 1)) * a.x * f.y + bell(i + ivec2(1, 1)) * f.x * f.y;\n"
      "   return s * 2.45 / sqrt((a.x * a.x + f.x * f.x) * (a.y * a.y + f.y * f.y));\n"
      "}\n"
      "float enc(float v) { return toSrgb(vec3(v)).r; }\n"
      "float dec(float v) { return toLinear(vec3(v)).r; }\n"
      "void main() {\n"
      "   vec4 t = texture(uSrc, vUv);\n"
      "   vec3 c = toLinear(t.rgb);\n"
      "   if (uGlare > 0.0) {\n"
      "      c = mix(c, texture(uGlareTex, vUv).rgb, 0.35 * uGlare);\n"
      "      c /= max(peak(c), 1.0);\n"
      "   }\n"
      "   if (uVignette > 0.0) {\n"
      "      vec2 d = (vUv - 0.5) * uSize; float r2 = dot(d, d) / dot(uSize * 0.5, uSize * 0.5);\n"
      "      float fall = 1.0 / (1.0 + r2); c *= mix(1.0, fall * fall, uVignette);\n"
      "   }\n"
      "   float p = peak(c);\n"
      "   if (p > 1e-6 && p <= 1.0 && uContrast != 1.0) {\n"
      "      float e = enc(p);\n"
      "      e = e < 0.5 ? 0.5 * pow(2.0 * e, uContrast) : 1.0 - 0.5 * pow(2.0 - 2.0 * e, uContrast);\n"
      "      float q = dec(e); c *= q / p; p = q;\n"
      "   }\n"
      "   vec2 px = floor(vUv * uSize);\n"
      "   if (uGrain > 0.0 && p > 1e-5 && p <= 1.0) {\n"
      "      float e = enc(p), k = 0.35 + 2.6 * e * (1.0 - e);\n"
      "      float q = dec(clamp(e + grainAt(px) * uGrain * 0.1 * k * min(1.0, e * 8.0), 0.0, 1.0));\n"
      "      c *= q / p;\n"
      "   }\n"
      "   vec3 o = toSrgb(c);\n"
      "   o += (white(ivec2(px), 3u) - 0.5) * uDither;\n"
      "   fragColor = vec4(max(o, vec3(0.0)), t.a);\n"
      "}\n";

   void Bind(unsigned int prog, int unit, unsigned int tex, const char* name)
   {
      glActiveTexture(GL_TEXTURE0 + unit);
      glBindTexture(GL_TEXTURE_2D, tex);
      glUniform1i(GLUtil::UniformLoc(prog, name), unit);
   }
}

void Render3DNode::ReleaseFinish()
{
   GLUtil::DestroyFbo(mFinish);
   for (unsigned int* p : { &mProgFinish, &mProgGlare })
      if (*p != 0) { glDeleteProgram(*p); *p = 0; }
   mFinished = false;
}

void Render3DNode::RunFinish()
{
   const bool was = mFinished;
   mFinished = false;
   if (!FinishActive())
   {
      if (mFinish.tex != 0)
         GLUtil::DestroyFbo(mFinish);
      if (was)
         mRevision = NextTextureRevision();
      return;
   }
   const unsigned int seed = (unsigned int)std::llround(std::max(0.0, Transport::Instance().Seconds()) * 960.0);
   const std::vector<float> with = { glare, contrast, vignette, grain, grainSize, grain > 0.0f ? (float)(seed & 0xffffffu) : 0.0f,
                                     grain > 0.0f ? (float)(seed >> 24) : 0.0f, floatOutput ? 1.0f : 0.0f };
   const unsigned int src = GetOutputTexture();
   const int w = GetOutputWidth(), h = GetOutputHeight();
   if (mProgFinish == 0)
      mProgFinish = GLUtil::CompileProgram((std::string(kHead) + kFinishBody).c_str());
   if (mProgGlare == 0)
      mProgGlare = GLUtil::CompileProgram((std::string(kHead) + kGlareBody).c_str());
   if (src == 0 || w <= 0 || h <= 0 || mProgFinish == 0 || mProgGlare == 0 ||
       (was && mFinishedOf == mRevision && mFinishedWith == with && mFinish.w == w && mFinish.h == h && (mFinished = true)) ||
       !GLUtil::EnsureFbo(mFinish, w, h, floatOutput ? GL_RGBA16F : GL_RGBA8, "Render3D_Finish"))
      return;

   static const bool prof = std::getenv("INFINITE_ENGINE_PROF") != nullptr;
   if (prof)
      glFinish();
   const auto began = std::chrono::steady_clock::now();
   const GLboolean wasDepth = glIsEnabled(GL_DEPTH_TEST), wasCull = glIsEnabled(GL_CULL_FACE);
   glDisable(GL_DEPTH_TEST);
   glDisable(GL_CULL_FACE);
   glDisable(GL_BLEND);

   unsigned int wide = src;
   if (glare > 0.0f)
   {
      int levels = 0, lw = w, lh = h;
      bool ok = true;
      while (ok && levels < kBloomLevels && std::min(lw, lh) >= 16)
      {
         lw = std::max(1, lw / 2);
         lh = std::max(1, lh / 2);
         ok = GLUtil::EnsureFbo(mBloomDown[levels], lw, lh, GL_RGBA16F, "Render3D_Bloom") &&
              GLUtil::EnsureFbo(mBloomUp[levels], lw, lh, GL_RGBA16F, "Render3D_Bloom");
         levels++;
      }
      auto pass = [&](GLUtil::Fbo& to, int step, unsigned int from, unsigned int below, int tw, int th) {
         GLUtil::RunShaderPass(to, mProgGlare, [&]() {
            Bind(mProgGlare, 0, from, "uSrc");
            Bind(mProgGlare, 1, below, "uBelow");
            glUniform1i(INFINITE_UNIFORM_LOC(mProgGlare, "uStep"), step);
            glUniform2f(INFINITE_UNIFORM_LOC(mProgGlare, "uTexel"), 1.0f / (float)tw, 1.0f / (float)th);
         });
      };
      if (ok && levels > 0)
      {
         for (int i = 0; i < levels; i++)
            i == 0 ? pass(mBloomDown[0], 0, src, src, w, h)
                   : pass(mBloomDown[i], 1, GLUtil::FboTexture(mBloomDown[i - 1]), src, mBloomDown[i - 1].w, mBloomDown[i - 1].h);
         const GLUtil::Fbo* below = &mBloomDown[levels - 1];
         for (int i = levels - 2; i >= 0; i--)
         {
            pass(mBloomUp[i], 2, GLUtil::FboTexture(mBloomDown[i]), GLUtil::FboTexture(*below), below->w, below->h);
            below = &mBloomUp[i];
         }
         wide = GLUtil::FboTexture(*below);
      }
   }

   GLUtil::RunShaderPass(mFinish, mProgFinish, [&]() {
      const unsigned int p = mProgFinish;
      Bind(p, 0, src, "uSrc");
      Bind(p, 1, wide, "uGlareTex");
      glUniform1f(INFINITE_UNIFORM_LOC(p, "uGlare"), wide != src ? std::clamp(glare, 0.0f, 1.0f) : 0.0f);
      glUniform1f(INFINITE_UNIFORM_LOC(p, "uContrast"), std::clamp(contrast, 0.1f, 8.0f));
      glUniform1f(INFINITE_UNIFORM_LOC(p, "uVignette"), std::clamp(vignette, 0.0f, 1.0f));
      glUniform1f(INFINITE_UNIFORM_LOC(p, "uGrain"), std::clamp(grain, 0.0f, 1.0f));
      glUniform1f(INFINITE_UNIFORM_LOC(p, "uCell"), std::max(1.0f, std::clamp(grainSize, 0.25f, 32.0f) * (float)std::min(w, h) / 1080.0f));
      glUniform1f(INFINITE_UNIFORM_LOC(p, "uDither"), floatOutput ? 0.0f : 1.0f / 255.0f);
      glUniform2f(INFINITE_UNIFORM_LOC(p, "uSize"), (float)w, (float)h);
      glUniform1ui(INFINITE_UNIFORM_LOC(p, "uSeed"), seed);
   });
   glActiveTexture(GL_TEXTURE0);
   if (wasDepth) glEnable(GL_DEPTH_TEST);
   if (wasCull) glEnable(GL_CULL_FACE);
   if (prof)
   {
      glFinish();
      std::fprintf(stderr, "ENGINE_PROF finish %dx%d ms=%.2f\n", w, h,
                   std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
   }
   mFinished = true;
   mFinishedWith = with;
   mFinishedOf = mRevision = NextTextureRevision();   // a still scene with new grain is a new picture downstream
}
