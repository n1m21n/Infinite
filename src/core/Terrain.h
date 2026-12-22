#pragma once

#include "core/Mesh.h"

#include <vector>

// Land that water shaped. A coarse map is raised and cut by its own rivers,
// then refined one size at a time: each finer map gets the next band of noise
// and is cut again, so big valleys come from the coarse maps and side streams
// from the fine ones. Water always finds a way out: no cell is a dead pit.
//
// Own code. Sources: river cutting solved downstream-first (Braun and Willett
// 2013, "A very efficient O(n), implicit and parallel method to solve the
// stream power equation"), filling hollows from the edge inwards (Barnes,
// Lehman and Mulla 2014, "Priority-flood").
namespace Terrain
{
   enum Shape { kMountains = 0, kHills, kIsland, kShapeCount };

   struct Settings
   {
      int shape = kMountains;
      int seed = 1;
      int detail = 512;        // points along one side
      float size = 10.0f;
      float height = 2.0f;
      float scale = 2.5f;      // mountains across the map
      float rough = 0.5f;      // how strong each finer band of noise is
      float warp = 0.35f;
      float erosion = 0.5f;    // how deep rivers cut
      float steepest = 50.0f;  // degrees; steeper ground slides
      float settle = 0.3f;     // how much of the cut soil stays in the valleys
      float gullies = 0.3f;    // fine grooves down the slopes

      bool operator==(const Settings& o) const;
   };

   // One value per point, row by row, x fastest. All but `height` are 0 to 1.
   struct Land
   {
      int n = 0;
      float size = 0.0f;
      std::vector<float> height, slope, flow, soil;
   };

   void Build(const Settings& s, Land& out);

   // Points lower than all their neighbours, edges aside.
   size_t Pits(const Land& land);
   // Meeting points of two real streams, those draining at least `share` of the map.
   size_t Forks(const Land& land, float share);

   // The land as a grid, `step` points between vertices, middle at the origin.
   void ToMesh(const Land& land, int step, Mesh& out);
}
