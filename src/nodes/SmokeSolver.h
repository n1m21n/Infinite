#pragma once

#include "nodes/SimCompute.h"
#include "nodes/SimCollide.h"
#include "nodes/SimWind.h"

#include <vector>

// Smoke and fire on a 3D grid (PLAN_SIM_10X step 6): speeds on the cell faces,
// sharp (MacCormack) transport, and a multigrid solve that keeps the air from
// squeezing together. One cell holds smoke, heat, fuel and flame.
class SmokeSolver
{
public:
   struct Settings
   {
      float lo[3] = { -1, -1, -1 };      // the box's lowest corner, world units
      float size[3] = { 2, 3, 2 };
      int detail = 96;                   // cells along the longest side
      bool floor = true;                 // the bottom is closed; every other side is open
      float emit[3] = { 0, -0.8f, 0 };
      float radius = 0.25f;
      float smoke = 1, heat = 1, fuel = 0, speed = 0.5f;   // what the emitter gives, a second
      float buoyancy = 3, weight = 0.3f, swirl = 0.4f, turbulence = 0.5f;
      float fade = 0.2f, cooling = 0.6f, burn = 2.0f, expansion = 0.5f, soot = 0.5f;
      const std::vector<simshared::WindField>* fields = nullptr;
      // Only for the picture.
      float light[3] = { 0.5f, 0.8f, 0.3f };
      float density = 8.0f;
   };

   SmokeSolver();
   // World-space triangles (9 floats) and unit normals; empty for none.
   void SetCollider(const std::vector<float>& tris, const std::vector<float>& normals);
   void SetEmitter(const std::vector<float>& tris, const std::vector<float>& normals);
   void Reset() { mFresh = true; }
   // `steps` steps of `dt`; `time` is the clock before the first. False if the kernels failed.
   bool Run(int steps, float dt, float time, const Settings& s);
   // Smoke, flame, light reaching the cell, glow of the fire around it: 4 floats a cell for the picture.
   bool Look(const Settings& s);

   int Nx() const { return mN[0]; }
   int Ny() const { return mN[1]; }
   int Nz() const { return mN[2]; }
   float Cell() const { return mH; }
   const float* Picture() const { return mPack.As<float>(); }
   const float* Fields() const { return mS[0].As<float>(); }
   size_t Cells() const { return (size_t)mN[0] * mN[1] * mN[2]; }
   // The largest leftover squeeze after the last step, relative to the fastest air (a check).
   float Leak() const;

private:
   struct Level { int n[3]; simc::Buffer kind, p, rhs, r; };
   bool EnsureGrid(const Settings& s);

   int mN[3] = { 0, 0, 0 };
   float mH = 0.0f, mLo[3] = { 0, 0, 0 };
   bool mFloor = true, mFresh = true;
   std::vector<Level> mLevels;
   simc::Buffer mVel[3], mCentre, mS[3], mCurl, mPush, mEmitMask, mGlow[2], mPack, mFieldBuf;
   simc::Buffer mEmpty;
   SimCollider mCollider, mEmitter;
};
