#pragma once

#include "nodes/Geometry3DNodes.h"
#include "nodes/SimForces.h"

// Wind for the simulations: a steady push with gusts, drifting swirls, a
// vortex and a pull, everywhere or inside a radius. Wire it into the "wind"
// pin of Cloth, Particle System, Smoke, Liquid or Granular. Its own mesh is a
// block of arrows showing which way the air moves.
class WindFieldNode : public INode, public IGeometrySource, public IWindSource
{
public:
   enum Axis { kAxisX = 0, kAxisY, kAxisZ, kAxisCount };
   static INode* Create() { return new WindFieldNode(); }
   static const std::vector<std::string>& AxisNames();

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override { return bypassed ? 0 : mRevision; }
   Mat4 GetModelMatrix() const override { return Mat4::Identity(); }
   Material GetMaterial() const override;
   unsigned long long MaterialRevision() const override
   {
      return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
   }
   void AppendWind(std::vector<simshared::WindField>& out, int depth) override;

   IGeometrySource* more = nullptr;   // another Wind Field, added to this one
   IGeometrySource** GeometryInputSlot(int slot) override { return slot == 0 ? &more : nullptr; }
   const char* InputLabel(int) const override { return "wind"; }

   float dirX = 1.0f, dirY = 0.0f, dirZ = 0.0f;
   float strength = 4.0f;
   float gusts = 0.4f;
   float gustRate = 0.7f;
   float turbulence = 1.5f;
   float swirlSize = 1.2f;
   float drift = 1.0f;
   float vortex = 0.0f;
   int vortexAxis = kAxisY;
   float pull = 0.0f;
   float posX = 0.0f, posY = 0.0f, posZ = 0.0f;
   float radius = 0.0f;   // 0: everywhere
   float seed = 0.0f;

   void VisitParams(ParamVisitor& v) override
   {
      v.Float("dirX", dirX); v.Float("dirY", dirY); v.Float("dirZ", dirZ);
      v.Float("strength", strength); v.Float("gusts", gusts); v.Float("gustRate", gustRate);
      v.Float("turbulence", turbulence); v.Float("swirlSize", swirlSize); v.Float("drift", drift);
      v.Float("vortex", vortex); v.Int("vortexAxis", vortexAxis); v.Float("pull", pull);
      v.Float("posX", posX); v.Float("posY", posY); v.Float("posZ", posZ);
      v.Float("radius", radius); v.Float("seed", seed);
   }

private:
   simshared::WindField Field() const;
   Mesh mMesh;
   unsigned long long mRevision = 0;
   unsigned long long mShown = 0;
   int mLastCookFrame = -1;
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;
};
