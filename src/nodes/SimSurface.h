#pragma once

#include "nodes/Geometry3DNodes.h"
#include "nodes/SimCompute.h"

// The skin around a simulation's particles as a mesh: the particles are blended
// into a distance grid on the graphics chip, smoothed, and cut out as an even
// net of quads (surface nets), shared by Liquid and Sand.
class SimSurface
{
public:
   struct Settings
   {
      float lo[3] = { 0, 0, 0 };   // the simulation box's lowest corner, world units
      float cell = 0.1f;           // one simulation cell, world units
      int n[3] = { 8, 8, 8 };      // simulation cells
      int fine = 1;                // skin cells per simulation cell
      float radius = 0.6f;         // how far the skin stands off a particle, in simulation cells
      int smooth = 3;              // smoothing passes
      bool flat = true;            // cut off flat at the box's sides
   };
   // `pos`: `count` float4, in simulation cells from the corner; w <= 0 is skipped.
   bool Build(const simc::Buffer& pos, size_t count, const Settings& s, Mesh& out);

private:
   void Net(const float* f, const int* m, const Settings& s, Mesh& out);
   simc::Buffer mSum, mField[2];
   std::vector<int> mIndex;
   std::vector<std::vector<Vertex>> mVerts;
   std::vector<std::vector<unsigned int>> mQuads;
   std::vector<unsigned int> mFirst;
};
