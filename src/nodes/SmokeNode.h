#pragma once

#include "GLUtil.h"
#include "ImageCable.h"
#include "nodes/Geometry3DNodes.h"
#include "nodes/SimForces.h"
#include "nodes/SimMesh.h"
#include "nodes/SmokeSolver.h"

// Simulated smoke and fire, drawn over a picture. Smoke, heat and fuel leave a
// ball (or the mesh on the emitter pin), rise, burn and swirl through a box of
// air, and flow around the collider mesh. With a Render 3D on the image pin the
// smoke sits in that scene: its camera, and its solid objects in front.
class SmokeNode : public INode
{
public:
   static INode* Create() { return new SmokeNode(); }
   ~SmokeNode() override;

   unsigned int GetOutputTexture() override { return GLUtil::FboTexture(mOut); }
   int GetOutputWidth() const override { return mOut.w; }
   int GetOutputHeight() const override { return mOut.h; }
   void CookIfNeeded(int frameId) override;

   ImageCable& Input() { return mInput; }
   INode* BypassSource() override { return mInput.GetSource(); }
   IGeometrySource* emitter = nullptr;
   IGeometrySource* collider = nullptr;
   IGeometrySource* windSource = nullptr;
   IGeometrySource** GeometryInputSlot(int slot) override
   {
      return slot == 1 ? &emitter : slot == 2 ? &collider : slot == 3 ? &windSource : nullptr;
   }
   const char* InputLabel(int slot) const override
   {
      return slot == 0 ? "image" : slot == 1 ? "emitter" : slot == 2 ? "collider" : "wind";
   }
   void Restart() { mSolver.Reset(); mLastBeats = -1.0; mAccumulator = 0.0; mElapsed = 0.0; }
   SmokeSolver& Solver() { return mSolver; }
   // Steps the simulation by whole steps, without the clock (tests).
   bool Step(int steps);

   int detail = 96;
   float sizeX = 2.0f, sizeY = 3.0f, sizeZ = 2.0f;
   float posX = 0.0f, posY = 0.5f, posZ = 0.0f;       // middle of the box
   bool floor = true;
   float emitX = 0.0f, emitY = -0.75f, emitZ = 0.0f, radius = 0.2f;
   float smoke = 3.0f, heat = 4.0f, fuel = 0.0f, push = 0.5f;
   float buoyancy = 1.5f, weight = 0.1f, swirl = 0.4f, turbulence = 0.6f;
   float fade = 0.15f, cooling = 0.8f, burn = 3.0f, expansion = 0.4f, soot = 0.5f;
   float speed = 1.0f;
   float density = 8.0f;
   float color[3] = { 0.75f, 0.76f, 0.8f };
   float lightColor[3] = { 1.0f, 0.97f, 0.92f };
   float lightAzimuth = 51.5662f, lightElevation = 51.5662f, lightIntensity = 1.4f, ambient = 0.25f;
   float fireColor[3] = { 1.0f, 0.42f, 0.1f };
   float fireBright = 3.0f, fireGlow = 1.0f;
   int steps = 96, renderSteps = 256;
   float camAzimuth = 34.3775f, camElevation = 10.0f, camDistance = 5.0f, fov = 45.0f;

   void VisitParams(ParamVisitor& v) override
   {
      v.Int("detail", detail);
      v.Float("sizeX", sizeX); v.Float("sizeY", sizeY); v.Float("sizeZ", sizeZ);
      v.Float("posX", posX); v.Float("posY", posY); v.Float("posZ", posZ); v.Bool("floor", floor);
      v.Float("emitX", emitX); v.Float("emitY", emitY); v.Float("emitZ", emitZ); v.Float("radius", radius);
      v.Float("smoke", smoke); v.Float("heat", heat); v.Float("fuel", fuel); v.Float("push", push);
      v.Float("buoyancy", buoyancy); v.Float("weight", weight); v.Float("swirl", swirl); v.Float("turbulence", turbulence);
      v.Float("fade", fade); v.Float("cooling", cooling); v.Float("burn", burn); v.Float("expansion", expansion); v.Float("soot", soot);
      v.Float("speed", speed); v.Float("density", density);
      v.Color("color", color); v.Color("lightColor", lightColor);
      v.Float("lightAzimuth", lightAzimuth); v.Float("lightElevation", lightElevation);
      v.Float("lightIntensity", lightIntensity); v.Float("ambient", ambient);
      v.Color("fireColor", fireColor); v.Float("fireBright", fireBright); v.Float("fireGlow", fireGlow);
      v.Int("steps", steps); v.Int("renderSteps", renderSteps);
      v.Float("camAzimuth", camAzimuth); v.Float("camElevation", camElevation);
      v.Float("camDistance", camDistance); v.Float("fov", fov);
   }

private:
   SmokeSolver::Settings Settings() const;
   void Upload();
   void Draw(unsigned int srcTex);

   ImageCable mInput;
   GLUtil::Fbo mOut;
   SmokeSolver mSolver;
   SimMesh mEmitMesh, mSolidMesh;
   std::vector<simshared::WindField> mFields;
   unsigned int mProg = 0, mGrid = 0;
   int mGridSize[3] = { 0, 0, 0 };
   bool mShaderTried = false, mHasLook = false;
   int mLastCookFrame = -1;
   double mLastBeats = -1.0, mAccumulator = 0.0, mElapsed = 0.0;
};
