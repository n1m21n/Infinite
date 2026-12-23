#include "nodes/SmokeNode.h"

#include "gl3.h"
#include <algorithm>
#include <cmath>

#include "Transport.h"

namespace
{
   constexpr double kStep = 1.0 / 60.0;
   constexpr double kMaxCatchUp = 0.25;
   constexpr int kLiveSteps = 4;   // a grid too big for real time runs slow instead of freezing the window

   // The grid holds smoke, flame, light reaching the cell, and the fire's glow.
   const char* kSmokeFrag =
      "#version 150\n"
      "in vec2 vUv;\n"
      "out vec4 fragColor;\n"
      "uniform sampler2D uSrc, uDepth;\n"
      "uniform sampler3D uGrid;\n"
      "uniform int uHasSrc, uHasDepth, uOrtho, uSteps, uHasGrid;\n"
      "uniform vec3 uEye, uRight, uUp, uFwd, uLo, uSize;\n"
      "uniform float uTanY, uAspectX, uOrthoHalf, uNear, uFar;\n"
      "uniform float uDensity, uAmbient, uFireBright, uFireGlow;\n"
      "uniform vec3 uColor, uLight, uFire;\n"
      "void main() {\n"
      "   vec4 src = uHasSrc != 0 ? texture(uSrc, vUv) : vec4(0.0, 0.0, 0.0, 1.0);\n"
      "   fragColor = src;\n"
      "   if (uHasGrid == 0) return;\n"
      "   vec2 ndc = vUv * 2.0 - 1.0;\n"
      "   vec3 ro = uEye, dir = uFwd;\n"
      "   if (uOrtho != 0) ro += uRight * ndc.x * uOrthoHalf * uAspectX + uUp * ndc.y * uOrthoHalf;\n"
      "   else dir += uRight * ndc.x * uTanY * uAspectX + uUp * ndc.y * uTanY;\n"
      "   float dlen = length(dir);\n"
      "   vec3 rd = dir / dlen;\n"
      "   rd += vec3(lessThan(abs(rd), vec3(1e-6))) * 1e-6;\n"
      "   vec3 a = (uLo - ro) / rd, b = (uLo + uSize - ro) / rd;\n"
      "   vec3 n = min(a, b), f = max(a, b);\n"
      "   float t0 = max(0.0, max(n.x, max(n.y, n.z))), t1 = min(f.x, min(f.y, f.z));\n"
      "   if (uHasDepth != 0) {\n"
      "      float d = texture(uDepth, vUv).r;\n"
      "      if (d < 0.99999) {\n"
      "         float zv = uOrtho != 0 ? uNear + d * (uFar - uNear) : 2.0 * uNear * uFar / (uFar + uNear - (d * 2.0 - 1.0) * (uFar - uNear));\n"
      "         t1 = min(t1, uOrtho != 0 ? zv : zv * dlen);\n"
      "      }\n"
      "   }\n"
      "   if (t1 <= t0) return;\n"
      "   float dt = length(uSize) / float(uSteps);\n"
      "   float jit = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
      "   float T = 1.0;\n"
      "   vec3 L = vec3(0.0);\n"
      "   for (float t = t0 + dt * jit; t < t1; t += dt) {\n"
      "      vec4 g = texture(uGrid, (ro + rd * t - uLo) / uSize);\n"
      "      float k = g.x * uDensity + g.y * 0.6;\n"
      "      if (k < 0.002) continue;\n"
      "      float stepT = exp(-k * dt);\n"
      "      vec3 smoke = uColor * (uLight * g.z + vec3(uAmbient) + uFire * g.w * uFireGlow * 2.0);\n"
      "      float hot = clamp(g.y, 0.0, 2.0);\n"
      "      vec3 fire = mix(uFire * vec3(1.0, 0.45, 0.3), mix(uFire, vec3(1.0), 0.45), clamp(hot, 0.0, 1.0)) * hot * hot * uFireBright;\n"
      "      float part = g.x * uDensity / k;\n"
      "      L += T * (1.0 - stepT) * smoke * part + T * fire * dt * 4.0;\n"
      "      T *= stepT;\n"
      "      if (T < 0.005) break;\n"
      "   }\n"
      "   fragColor = vec4(src.rgb * T + L, 1.0 - T * (1.0 - src.a));\n"
      "}\n";

   void F1(unsigned int p, const char* name, float v) { glUniform1f(glGetUniformLocation(p, name), v); }
   void I1(unsigned int p, const char* name, int v) { glUniform1i(glGetUniformLocation(p, name), v); }
   void F3(unsigned int p, const char* name, float a, float b, float c) { glUniform3f(glGetUniformLocation(p, name), a, b, c); }
}

SmokeNode::~SmokeNode()
{
   GLUtil::DestroyFbo(mOut);
   if (mProg != 0)
      glDeleteProgram(mProg);
   if (mGrid != 0)
      glDeleteTextures(1, &mGrid);
}

SmokeSolver::Settings SmokeNode::Settings() const
{
   SmokeSolver::Settings s;
   const float size[3] = { std::max(0.1f, sizeX), std::max(0.1f, sizeY), std::max(0.1f, sizeZ) };
   const float pos[3] = { posX, posY, posZ };
   for (int k = 0; k < 3; k++)
   {
      s.size[k] = size[k];
      s.lo[k] = pos[k] - size[k] * 0.5f;
   }
   s.detail = detail;
   s.floor = floor;
   s.emit[0] = emitX; s.emit[1] = emitY; s.emit[2] = emitZ;
   s.radius = radius;
   s.smoke = std::max(0.0f, smoke); s.heat = heat; s.fuel = std::max(0.0f, fuel); s.speed = push;
   s.buoyancy = buoyancy; s.weight = weight; s.swirl = std::max(0.0f, swirl); s.turbulence = std::max(0.0f, turbulence);
   s.fade = fade; s.cooling = cooling; s.burn = burn; s.expansion = std::max(0.0f, expansion); s.soot = std::max(0.0f, soot);
   s.fields = &mFields;
   const float az = lightAzimuth * 3.14159265f / 180.0f, el = lightElevation * 3.14159265f / 180.0f;
   s.light[0] = std::cos(el) * std::cos(az); s.light[1] = std::sin(el); s.light[2] = std::cos(el) * std::sin(az);
   s.density = density;
   return s;
}

bool SmokeNode::Step(int count)
{
   const bool ok = mSolver.Run(count, (float)kStep, (float)mElapsed, Settings());
   mElapsed += kStep * count;
   return ok;
}

void SmokeNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   const unsigned int srcTex = mInput.Pull(frameId);
   if (bypassed)
      return;
   for (IGeometrySource* source : { emitter, collider })
      if (auto* node = dynamic_cast<INode*>(source))
         node->CookIfNeeded(frameId);
   SimForces::Collect(windSource, frameId, mFields);
   if (mEmitMesh.Refresh(emitter))
      mSolver.SetEmitter(mEmitMesh.Tris(), mEmitMesh.Normals());
   if (mSolidMesh.Refresh(collider))
      mSolver.SetCollider(mSolidMesh.Tris(), mSolidMesh.Normals());

   Transport& tr = Transport::Instance();
   const double beats = tr.Beats();
   if (mLastBeats < 0.0 || beats < mLastBeats)
   {
      Restart();
      mHasLook = false;
   }
   else
   {
      const double dt = (beats - mLastBeats) * 60.0 / std::max(1.0, (double)tr.Tempo());
      mAccumulator += std::min(dt, kMaxCatchUp) * std::max(0.0f, speed);
   }
   mLastBeats = beats;
   int count = (int)(mAccumulator / kStep + 1e-6);
   mAccumulator -= count * kStep;
   if (!tr.IsOfflineMode())
      count = std::min(count, kLiveSteps);
   if (count > 0)
      Step(count);
   if (mSolver.Look(Settings()))
      Upload();
   else
      mHasLook = false;
   Draw(srcTex);
}

void SmokeNode::Upload()
{
   const int n[3] = { mSolver.Nx(), mSolver.Ny(), mSolver.Nz() };
   if (mGrid == 0)
      glGenTextures(1, &mGrid);
   GLint align = 4, row = 0;
   glGetIntegerv(GL_UNPACK_ALIGNMENT, &align);
   glGetIntegerv(GL_UNPACK_ROW_LENGTH, &row);
   glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
   glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
   glBindTexture(GL_TEXTURE_3D, mGrid);
   if (n[0] != mGridSize[0] || n[1] != mGridSize[1] || n[2] != mGridSize[2])
   {
      glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA16F, n[0], n[1], n[2], 0, GL_RGBA, GL_FLOAT, mSolver.Picture());
      for (GLenum wrap : { GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R })
         glTexParameteri(GL_TEXTURE_3D, wrap, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      for (int k = 0; k < 3; k++) mGridSize[k] = n[k];
   }
   else
      glTexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, 0, n[0], n[1], n[2], GL_RGBA, GL_FLOAT, mSolver.Picture());
   glBindTexture(GL_TEXTURE_3D, 0);
   glPixelStorei(GL_UNPACK_ALIGNMENT, align);
   glPixelStorei(GL_UNPACK_ROW_LENGTH, row);
   mHasLook = true;
}

void SmokeNode::Draw(unsigned int srcTex)
{
   if (!mShaderTried)
   {
      mShaderTried = true;
      mProg = GLUtil::CompileProgram(kSmokeFrag);
   }
   const int w = srcTex ? std::max(16, mInput.Width()) : 1024;
   const int h = srcTex ? std::max(16, mInput.Height()) : 576;
   if (mProg == 0 || !GLUtil::EnsureFbo(mOut, w, h, GL_RGBA16F, "Smoke"))
      return;
   Mat4 view, proj;
   float eye[3] = { 0, 0, 0 };
   unsigned int depthTex = 0;
   bool scene = false;
   if (auto* render = dynamic_cast<Render3DNode*>(mInput.GetSource()))
   {
      render->RequestDepth();
      const Render3DNode::SceneCamera& cam = render->LastCamera();
      if (cam.valid)
      {
         view = cam.view;
         proj = cam.proj;
         for (int k = 0; k < 3; k++) eye[k] = cam.eye[k];
         scene = true;
         if (render->DepthValid())
            depthTex = render->DepthTexture();
      }
   }
   if (!scene)
   {
      const float az = camAzimuth * 3.14159265f / 180.0f, el = camElevation * 3.14159265f / 180.0f;
      const float target[3] = { posX, posY, posZ }, up[3] = { 0.0f, 1.0f, 0.0f };
      eye[0] = posX + camDistance * std::cos(el) * std::cos(az);
      eye[1] = posY + camDistance * std::sin(el);
      eye[2] = posZ + camDistance * std::cos(el) * std::sin(az);
      view = Mat4::LookAt(eye, target, up);
      proj = Mat4::Perspective(std::clamp(fov, 5.0f, 150.0f) * 3.14159265f / 180.0f, (float)w / (float)h, 0.05f, 100.0f);
   }
   const bool ortho = proj.m[11] == 0.0f;
   const float range = -2.0f / proj.m[10], sum = 2.0f * proj.m[14] / proj.m[10];
   const float nearZ = ortho ? (sum - range) * 0.5f : proj.m[14] / (proj.m[10] - 1.0f);
   const float farZ = ortho ? nearZ + range : proj.m[14] / (proj.m[10] + 1.0f);
   const SmokeSolver::Settings s = Settings();
   const float cell = mSolver.Cell();

   GLUtil::RunShaderPass(mOut, mProg, [&]()
   {
      const unsigned int p = mProg;
      glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, srcTex); I1(p, "uSrc", 0);
      glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, depthTex); I1(p, "uDepth", 1);
      glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_3D, mGrid); I1(p, "uGrid", 2);
      I1(p, "uHasSrc", srcTex != 0); I1(p, "uHasDepth", depthTex != 0); I1(p, "uHasGrid", mHasLook);
      F3(p, "uEye", eye[0], eye[1], eye[2]);
      F3(p, "uRight", view.m[0], view.m[4], view.m[8]);
      F3(p, "uUp", view.m[1], view.m[5], view.m[9]);
      F3(p, "uFwd", -view.m[2], -view.m[6], -view.m[10]);
      F1(p, "uTanY", ortho ? 0.0f : 1.0f / proj.m[5]);
      F1(p, "uOrthoHalf", ortho ? 1.0f / proj.m[5] : 0.0f);
      F1(p, "uAspectX", proj.m[5] / proj.m[0]);
      F1(p, "uNear", nearZ); F1(p, "uFar", farZ); I1(p, "uOrtho", ortho);
      F3(p, "uLo", s.lo[0], s.lo[1], s.lo[2]);
      F3(p, "uSize", cell * mSolver.Nx(), cell * mSolver.Ny(), cell * mSolver.Nz());
      F1(p, "uDensity", std::max(0.0f, density));
      F1(p, "uAmbient", std::max(0.0f, ambient));
      F3(p, "uColor", color[0], color[1], color[2]);
      const float li = std::max(0.0f, lightIntensity);
      F3(p, "uLight", lightColor[0] * li, lightColor[1] * li, lightColor[2] * li);
      F3(p, "uFire", fireColor[0], fireColor[1], fireColor[2]);
      F1(p, "uFireBright", std::max(0.0f, fireBright)); F1(p, "uFireGlow", std::max(0.0f, fireGlow));
      I1(p, "uSteps", std::clamp(Transport::Instance().IsOfflineMode() ? renderSteps : steps, 8, 1024));
   });
   glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_3D, 0);
   glActiveTexture(GL_TEXTURE0);
}
