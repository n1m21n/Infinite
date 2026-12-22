#pragma once

#include "nodes/SimParticles.h"

// Sand and snow: particles that remember how far they are squashed, and a grid
// they push on each other through (MLS-MPM). Sand slides on itself past its
// friction angle and never pulls; snow packs hard when pressed and crumbles
// when stretched.
class GranularSolver : public SimParticles
{
public:
   enum Kind { kSand = 0, kSnow };
   struct Matter
   {
      int kind = kSand;
      float stiffness = 8.0f;    // how fast a push travels, world units a second
      float friction = 35.0f;    // sand: degrees a pile holds
      float cohesion = 0.0f;     // sand: how damp it is
      float harden = 10.0f;      // snow: how much firmer it gets when packed
      float wallFriction = 0.5f;
   };
   bool Run(int steps, float dt, float time, const Settings& s, const Matter& m);

private:
   bool Buffers(size_t limit) override;
   void Born(size_t i) override;
   void Moved(size_t to, size_t from) override;

   simc::Buffer mSpin[3], mShape[2];   // the shape is the symmetric stretch: xx yy zz + kept volume, xy xz yz
   simc::Buffer mSum, mVel;
};
