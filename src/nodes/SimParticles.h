#pragma once

#include "nodes/SimCollide.h"
#include "nodes/SimCompute.h"
#include "nodes/SimLimbs.h"
#include "nodes/SimWind.h"

#include <vector>

// A box of particles for the solvers that carry matter by particles (Liquid,
// Granular): filling it, pouring into it, its collider and its source. Works in
// cells from the box's corner, eight particles to a full cell.
class SimParticles
{
public:
   struct Settings
   {
      float lo[3] = { -1, -1, -1 };
      float size[3] = { 2, 2, 2 };
      int detail = 64;                 // cells along the longest side
      bool walls = true;               // closed box; else only the floor holds and the rest runs off
      int limit = 400000;              // most particles
      float pool = 0.0f;               // part of the box filled at the start
      bool pour = false;               // the source keeps giving; else it is one body at the start
      float emit[3] = { 0, 0.5f, 0 };
      float radius = 0.3f;             // 0: no source
      float push[3] = { 0, 0, 0 };     // the source's speed
      float gravity[3] = { 0, -9.81f, 0 };
      int substeps = 2;
      const std::vector<simshared::WindField>* fields = nullptr;
   };

   virtual ~SimParticles() = default;
   void SetCollider(const std::vector<float>& tris, const std::vector<float>& normals);
   void SetEmitter(const std::vector<float>& tris, const std::vector<float>& normals);
   void Reset() { mFresh = true; }
   // Fills the box if it is fresh, without moving anything.
   bool Prepare(const Settings& s);
   // Two-way contact between live particles and a walking figure's limbs (capsule push + optional Archimedes buoyancy/drag).
   void InteractLimbs(ISimLimbs* figure, float density, bool buoyant, float gravity, float dt);

   size_t Count() const { return mCount; }
   const simc::Buffer& Positions() const { return mPos; }    // float4: cells from the corner, w 1
   const simc::Buffer& Speeds() const { return mSpeed; }     // float4: cells a second
   const int* Cells() const { return mN; }
   float Cell() const { return mH; }
   const float* Corner() const { return mLo; }

protected:
   // The solver's own buffers, for `limit` particles and the current grid.
   virtual bool Buffers(size_t limit) = 0;
   virtual void Cleared() {}                       // the box was emptied
   virtual void Born(size_t i) = 0;                // particle i is new
   virtual void Moved(size_t to, size_t from) = 0; // particle `from` now sits at `to`
   // Collider and source cells, then whatever the source gives this step.
   void Feed(const Settings& s);
   simshared::WindUse Wind(const Settings& s);
   void DropLost();
   size_t GridCells() const { return (size_t)mN[0] * mN[1] * mN[2]; }

   int mN[3] = { 0, 0, 0 };
   float mH = 0.0f, mLo[3] = { 0, 0, 0 };
   size_t mCount = 0;
   simc::Buffer mPos, mSpeed, mSolid, mFieldBuf, mEmpty;
   SimCollider mCollider;

private:
   bool Ensure(const Settings& s);
   void Shapes(const Settings& s);
   void Add(const Settings& s, bool start);

   bool mFresh = true;
   size_t mLimit = 0;
   unsigned int mBorn = 0;
   std::vector<unsigned char> mSource, mHave;   // cells the source covers; particles in each cell
   std::vector<float> mLimbHits, mLimbVx, mLimbVy, mLimbVz;
   SimCollider mEmitter;
};
