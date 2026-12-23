#pragma once

#include <vector>

// A figure that moves on its own and can be bumped into: a set of limbs in the world, each a thick line, with a weight
// behind them. A simulation that touches one pushes against it and hands the opposite push back, so both feel it.
class ISimLimbs
{
public:
   struct Limb
   {
      float a[3], b[3];     // its ends, world
      float va[3], vb[3];   // how fast they move, units a second
      float r;              // its thickness, as a radius
   };
   virtual ~ISimLimbs() = default;
   virtual const std::vector<Limb>& Limbs() = 0;
   virtual float LimbsWeight() const = 0;                    // kilograms
   virtual void Bumped(const float impulse[3]) = 0;          // world, kilograms times units a second
};
