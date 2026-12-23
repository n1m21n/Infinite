#pragma once

#include <vector>

#include "Mesh.h"

// Grows a tree: branches reach for free space in the crown (space
// colonization, after Runions, Lane and Prusinkiewicz 2007), every branch is as
// thick as what it carries needs (the pipe model, Shinozaki 1964), and thin
// wood bears leaves. Own code, written from the papers.
//
// The same settings always grow the same tree.
namespace Tree
{
   enum Species { kOak = 0, kPine, kBirch, kSpeciesCount };

   struct Settings
   {
      int species = kOak;
      int seed = 1;
      float height = 8.0f;   // metres
      float spread = 1.0f;   // crown width, 1 is usual for the species
      float density = 0.5f;  // how finely the crown is branched
      float gnarl = 0.3f;    // how much branches wander
      float bare = 0.25f;    // share of the height below the crown
      float leaves = 1.0f;   // how many, 0 is winter
      float leafSize = 1.0f;
      int sides = 12;        // around the trunk; thinner wood gets fewer
      bool far = false;      // also make the lighter copies

      bool operator==(const Settings& o) const
      {
         return species == o.species && seed == o.seed && height == o.height && spread == o.spread && density == o.density &&
                gnarl == o.gnarl && bare == o.bare && leaves == o.leaves && leafSize == o.leafSize && sides == o.sides && far == o.far;
      }
   };

   // A point of the skeleton; its parent always comes before it.
   struct Joint
   {
      float p[3];
      int parent;
      int main = -1;         // the thickest child, which the branch goes on into
      float r = 0.0f;
   };

   // Lighter copies of a tree for where it stands far off. Each has a quarter of
   // the leaves of the one before, larger by as much, so the crown stays as full.
   constexpr int kFarLevels = 3;

   struct Grown
   {
      std::vector<Joint> joints;
      Mesh wood, foliage;    // vertexColor holds a shade around 1, to tint
      float tall = 0.0f;     // what it really reached
      float crown = 0.0f;    // widest distance from the trunk
      int leafCount = 0;
      std::vector<Mesh> farWood, farFoliage;   // kFarLevels each, or empty
   };

   void Build(const Settings& s, Grown& out);
}
