#pragma once

#include "nodes/SimParticles.h"

// Water and thicker liquids: particles carry the liquid and its spin (APIC), a
// grid keeps it from squeezing together.
class LiquidSolver : public SimParticles
{
public:
   // `thickness`: viscosity, square world units a second.
   bool Run(int steps, float dt, float time, const Settings& s, float thickness);
   // Leftover squeeze in the liquid after the last step, relative to its fastest face (a check).
   float Leak() const;

private:
   bool Buffers(size_t limit) override;
   void Cleared() override;
   void Born(size_t i) override;
   void Moved(size_t to, size_t from) override;

   simc::Buffer mSpin[3], mSum, mInCell, mKind, mVel[3], mP, mRhs;
};
