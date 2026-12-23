#pragma once

#include "nodes/Geometry3DNodes.h"
#include "nodes/SimForces.h"
#include "nodes/SimMesh.h"
#include "nodes/SimParticles.h"
#include "nodes/SimSurface.h"

// What Liquid and Sand share: the box, the source, the pins, the clock, and
// showing the particles as a skin or as points.
class SimBoxNode : public INode, public IGeometrySource
{
public:
   enum Show { kSurface = 0, kPoints, kShowCount };
   static const std::vector<std::string>& ShowNames();

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override { return bypassed || show != kSurface ? 0 : mRevision; }
   const std::vector<Particle>* GetPointCloud() override { return bypassed || show != kPoints ? nullptr : &mPoints; }
   unsigned long long PointCloudRevision() override { return bypassed || show != kPoints ? 0 : mRevision; }
   float PointBaseSize() const override
   {
      return std::max(1e-5f, grain * std::max({ sizeX, sizeY, sizeZ }) / (float)std::max(1, detail));
   }
   Mat4 GetModelMatrix() const override { return Mat4::Identity(); }
   unsigned long long MaterialRevision() const override
   {
      return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
   }

   IGeometrySource* emitter = nullptr;
   IGeometrySource* collider = nullptr;
   IGeometrySource* windSource = nullptr;
   IGeometrySource* walker = nullptr;
   IGeometrySource** GeometryInputSlot(int slot) override
   {
      return slot == 0 ? &emitter : slot == 1 ? &collider : slot == 2 ? &windSource : slot == 3 ? &walker : nullptr;
   }
   const char* InputLabel(int slot) const override
   {
      return slot == 0 ? "source" : slot == 1 ? "collider" : slot == 2 ? "wind" : "walker";
   }

   void Restart() { Solver().Reset(); mLastBeats = -1.0; mAccumulator = 0.0; mElapsed = 0.0; }
   // Steps the simulation by whole steps, without the clock (tests).
   bool Step(int count);
   // Rebuilds what is shown from the particles as they are now.
   bool Skin();
   virtual SimParticles& Solver() = 0;

   int detail = 64;
   float sizeX = 2.0f, sizeY = 2.0f, sizeZ = 2.0f;
   float posX = 0.0f, posY = 0.0f, posZ = 0.0f;   // middle of the box
   bool walls = true;
   int limit = 400000;
   float pool = 0.0f;
   bool pour = false;
   float emitX = 0.0f, emitY = 0.4f, emitZ = 0.0f, radius = 0.4f;
   float pushX = 0.0f, pushY = 0.0f, pushZ = 0.0f;
   float gravity = 9.81f;
   int substeps = 2;
   float speed = 1.0f;
   int show = kSurface;
   int fine = 1;
   float skin = 0.6f;
   int smooth = 3;
   float grain = 0.4f;   // point size, in cells
   float color[3] = { 1.0f, 1.0f, 1.0f };
   float roughness = 0.5f;

   void VisitParams(ParamVisitor& v) override
   {
      v.Int("detail", detail);
      v.Float("sizeX", sizeX); v.Float("sizeY", sizeY); v.Float("sizeZ", sizeZ);
      v.Float("posX", posX); v.Float("posY", posY); v.Float("posZ", posZ);
      v.Bool("walls", walls); v.Int("limit", limit); v.Float("pool", pool); v.Bool("pour", pour);
      v.Float("emitX", emitX); v.Float("emitY", emitY); v.Float("emitZ", emitZ); v.Float("radius", radius);
      v.Float("pushX", pushX); v.Float("pushY", pushY); v.Float("pushZ", pushZ);
      v.Float("gravity", gravity); v.Int("substeps", substeps); v.Float("speed", speed);
      v.Int("show", show); v.Int("fine", fine); v.Float("skin", skin); v.Int("smooth", smooth); v.Float("grain", grain);
      v.Color("color", color); v.Float("roughness", roughness);
   }

protected:
   float mShades = 0.0f;   // how much darker some points are than others
   virtual float Density() const { return 1000.0f; }
   virtual bool Buoyant() const { return false; }
   virtual bool Advance(int count, float dt, float time, const SimParticles::Settings& s) = 0;

private:
   SimParticles::Settings Settings() const;
   std::vector<simshared::WindField> mFields;
   SimMesh mEmitMesh, mSolidMesh;
   SimSurface mSurface;
   Mesh mMesh;
   std::vector<Particle> mPoints;
   std::vector<float> mShownLook;
   unsigned long long mRevision = 0;
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;
   int mLastCookFrame = -1;
   double mLastBeats = -1.0, mAccumulator = 0.0, mElapsed = 0.0;
};
