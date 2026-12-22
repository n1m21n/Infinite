#pragma once

#include "nodes/SimCompute.h"
#include "nodes/SimCollide.h"
#include "nodes/SimWind.h"

#include <vector>

// The fast cloth (PLAN_SIM_10X step 6): many small steps with one pass over
// the links in each, on the graphics chip. It works in the same units as
// ClothNode's own solver and reads and writes the same state (a position and
// the position one full step earlier), so the two can swap mid-run.
class ClothSolver
{
public:
   struct Link { unsigned int a, b; float rest, pad; };
   struct Settings
   {
      int substeps = 6;
      float stretch = 0.9f, bend = 0.0f, damping = 0.02f, invMass = 1.0f, pull = 0.0f;
      float gravity[3] = { 0, 0, 0 }, wind[3] = { 0, 0, 0 }, turbulence = 0.0f;
      bool ground = false;
      float groundHeight = 0.0f, bounce = 0.0f, friction = 0.5f;
      float gap = 0.0f, reach = 0.0f, colliderFriction = 0.5f;
      const std::vector<simshared::WindField>* fields = nullptr;
      float place[4] = { 0, 0, 0, 1 };   // sim space to world, for the fields
   };

   // `links` of each set sorted by colour, `starts` the runs (one more than colours).
   void SetSheet(const std::vector<float>& rest, const std::vector<unsigned char>& pinned,
                 const std::vector<Link>* links, const std::vector<unsigned int>* starts,
                 const std::vector<unsigned int>& trianglePoints,
                 const std::vector<unsigned int>& pointTriStart, const std::vector<unsigned int>& pointTris);
   // 9 floats a triangle and its unit normal; empty for none.
   void SetCollider(const std::vector<float>& tris, const std::vector<float>& normals, float reach, float gap);
   // `steps` fixed steps of `dt`; `elapsed` is the clock before the first. False if the kernels failed.
   bool Run(std::vector<float>& pos, std::vector<float>& prev, std::vector<float>& normals, int steps, float dt,
            float elapsed, const Settings& s);

private:
   size_t mPoints = 0;
   std::vector<unsigned int> mStarts[2];
   simc::Buffer mPos, mPrev, mRest, mLinks[2], mTriPoints, mPointTriStart, mPointTris, mNormals, mFields;
   std::vector<unsigned char> mPinned;
   SimCollider mCollider;
};
