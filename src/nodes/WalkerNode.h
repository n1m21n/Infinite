#pragma once

#include <memory>
#include <string>
#include <vector>

#include "Geometry3DNodes.h"
#include "core/Walker.h"

// A figure that walks because its muscles pull (core/Walker.h). Nothing here is
// a recording or a cycle: slope, stairs and shoves change the walk as they
// happen. The legs and the trunk are simulated; arms and flesh follow them.
class WalkerNode : public INode, public IGeometrySource
{
public:
   static INode* Create() { return new WalkerNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override { return bypassed ? 0 : mRevision; }
   Mat4 GetModelMatrix() const override;
   Material GetMaterial() const override;
   unsigned long long MaterialRevision() const override;

   void Restart();
   double Elapsed() const { return mBody ? mBody->Time() : 0.0; }
   Walker::Report Result() const { return mBody ? Walker::Body(*mBody).Result() : Walker::Report(); }
   const Walker::Body* Body() const { return mBody.get(); }

   float slope = 0.0f;               // degrees, uphill positive
   float stairs = 0.0f;              // rise of a step, metres; 0 is no stairs
   int stairCount = 8;
   float push = 0.0f;                // newtons, forward positive, for a tenth of a second
   float pushEvery = 3.0f;           // seconds
   float speed = 1.0f;               // of time
   bool stay = true;                 // the ground moves instead of the figure

   bool showMuscles = true;
   bool showGround = true;
   float skin[3] = { 0.80f, 0.74f, 0.68f };
   float muscle[3] = { 0.86f, 0.16f, 0.10f };
   float ground[3] = { 0.30f, 0.31f, 0.33f };
   float bulge = 1.0f;
   float roughness = 0.55f;

   float size = 1.0f;
   float turn = 0.0f;                // degrees
   float posX = 0.0f, posY = 0.0f, posZ = 0.0f;

   void VisitParams(ParamVisitor& v) override
   {
      v.Float("slope", slope); v.Float("stairs", stairs); v.Int("stairCount", stairCount);
      v.Float("push", push); v.Float("pushEvery", pushEvery); v.Float("speed", speed); v.Bool("stay", stay);
      v.Bool("showMuscles", showMuscles); v.Bool("showGround", showGround);
      v.Color("skin", skin); v.Color("muscle", muscle); v.Color("ground", ground);
      v.Float("bulge", bulge); v.Float("roughness", roughness);
      v.Float("size", size); v.Float("turn", turn);
      v.Float("posX", posX); v.Float("posY", posY); v.Float("posZ", posZ);
   }

private:
   Walker::Ground Land() const;
   void Start();
   void Skin();

   std::unique_ptr<Walker::Body> mBody;
   Mesh mMesh;
   unsigned long long mRevision = 0;
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;
   std::vector<float> mShown;
   float mStartedOn[3] = {};
   double mLastBeats = -1.0, mAccumulator = 0.0, mNextPush = 0.0, mDownFor = 0.0;
   int mLastCookFrame = -1;
};
