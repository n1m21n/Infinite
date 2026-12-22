#pragma once

#include <vector>

#include "Terrain.h"

// Where plants stand. Seeds fall everywhere, and the ground and the neighbours
// decide who lives: roots need soil, shade kills, and a tree that overtops
// another takes its light. Thinning by size after Yoda 1963; competition for
// light by crown overlap after Makowski and others 2019. Own code.
//
// The same settings on the same land always give the same forest.
namespace Forest
{
   struct Settings
   {
      int seed = 1;
      int count = 1600;       // how many to end up with, if the land can feed them
      bool on[3] = { true, true, true };   // oak, pine, birch, each with its own taste in ground
      float age = 0.6f;       // 0 a young thicket, 1 old trees far apart
      float mix = 0.35f;      // how far species mingle, 0 is pure stands
      float clump = 0.5f;     // clearings and groves
      float steepest = 38.0f; // degrees nothing holds on beyond
      float treeline = 0.8f;  // share of the height nothing grows above
      float size = 0.5f;      // height of a grown tree
   };

   struct Plant
   {
      float p[3];
      float up[3];      // the ground's normal
      float turn;       // radians
      float size;       // height
      float tint;       // 0..1
      int kind;
      int shape;        // which of a species' grown trees to use, a free number
   };

   // `land` may be empty, which is flat ground `side` across.
   void Sow(const Settings& s, const Terrain::Land& land, float side, float tall, std::vector<Plant>& out);
}
