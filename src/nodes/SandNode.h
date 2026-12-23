#pragma once

#include <algorithm>

#include "nodes/GranularSolver.h"
#include "nodes/SimBoxNode.h"

// Simulated sand and snow in a box: heaps, slides, footprints, drifts, from a
// ball or a mesh, onto a collider, blown by wind.
class SandNode : public SimBoxNode
{
public:
   static INode* Create() { return new SandNode(); }
   static const std::vector<std::string>& KindNames()
   {
      static const std::vector<std::string> kNames = { "Sand", "Snow" };
      return kNames;
   }
   static const float* KindColor(int kind)
   {
      static const float kColors[2][3] = { { 0.86f, 0.68f, 0.43f }, { 0.93f, 0.95f, 0.98f } };
      return kColors[kind == GranularSolver::kSnow ? 1 : 0];
   }
   SandNode()
   {
      substeps = 8;
      show = kPoints;
      mShades = 0.45f;
      std::copy_n(KindColor(kind), 3, color);
      roughness = 0.9f;
   }
   SimParticles& Solver() override { return mSolver; }
   Material GetMaterial() const override
   {
      Material m;
      for (int k = 0; k < 3; k++) m.color[k] = color[k];
      m.metallic = 0.0f;
      m.roughness = roughness;
      return m;
   }

   int kind = GranularSolver::kSand;
   float stiffness = 8.0f;
   float friction = 35.0f;
   float damp = 0.0f;
   float harden = 10.0f;
   float wallFriction = 0.5f;

   void VisitParams(ParamVisitor& v) override
   {
      SimBoxNode::VisitParams(v);
      v.Int("kind", kind); v.Float("stiffness", stiffness); v.Float("friction", friction);
      v.Float("damp", damp); v.Float("harden", harden); v.Float("wallFriction", wallFriction);
   }

protected:
   float Density() const override { return kind == GranularSolver::kSnow ? 400.0f : 1600.0f; }
   bool Advance(int count, float dt, float time, const SimParticles::Settings& s) override
   {
      GranularSolver::Matter m;
      m.kind = kind; m.stiffness = stiffness; m.friction = friction;
      m.cohesion = damp; m.harden = harden; m.wallFriction = wallFriction;
      return mSolver.Run(count, dt, time, s, m);
   }

private:
   GranularSolver mSolver;
};
