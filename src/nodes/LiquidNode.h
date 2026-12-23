#pragma once

#include "nodes/LiquidSolver.h"
#include "nodes/SimBoxNode.h"

// Simulated water and thicker liquids in a box: a body dropped or poured from a
// ball or a mesh, a pool to fall into, a collider to flow around, wind.
class LiquidNode : public SimBoxNode
{
public:
   static INode* Create() { return new LiquidNode(); }
   LiquidNode()
   {
      pool = 0.2f;
      color[0] = 0.75f; color[1] = 0.92f; color[2] = 1.0f;
      roughness = 0.02f;
   }
   SimParticles& Solver() override { return mSolver; }
   float Leak() const { return mSolver.Leak(); }
   Material GetMaterial() const override
   {
      Material m;
      for (int k = 0; k < 3; k++) m.color[k] = color[k];
      m.metallic = 0.0f;
      m.roughness = roughness;
      m.transmission = clear;
      m.ior = ior;
      return m;
   }

   float thickness = 0.0f;
   float clear = 0.95f;
   float ior = 1.33f;

   void VisitParams(ParamVisitor& v) override
   {
      SimBoxNode::VisitParams(v);
      v.Float("thickness", thickness); v.Float("clear", clear); v.Float("ior", ior);
   }

protected:
   float Density() const override { return 1000.0f; }
   bool Buoyant() const override { return true; }
   bool Advance(int count, float dt, float time, const SimParticles::Settings& s) override
   {
      return mSolver.Run(count, dt, time, s, thickness);
   }

private:
   LiquidSolver mSolver;
};
