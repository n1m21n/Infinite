#pragma once

#include <memory>
#include <string>
#include <vector>

#include "Geometry3DNodes.h"
#include "core/Walker3.h"
#include "core/WalkerRise.h"

// A figure that walks because its muscles pull (core/Walker.h). Nothing here is
// a recording or a cycle: slope, stairs and shoves change the walk as they
// happen. The legs and the trunk are simulated; arms and flesh follow them.
// `sideways` swaps the flat walker for the one that also balances sideways and
// turns (core/Walker3.h).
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
   double Elapsed() const { return mBefore + mRose + (mRise ? 0.0 : Walked()); }
   double Walked() const { return mBody3 ? mBody3->Time() : mBody ? mBody->Time() : 0.0; }

   float slope = 0.0f;               // degrees, uphill positive
   float stairs = 0.0f;              // rise of a step, metres; 0 is no stairs
   int stairCount = 8;
   float push = 0.0f;                // newtons, forward positive, for a tenth of a second
   float pushEvery = 3.0f;           // seconds
   float speed = 1.0f;               // of time
   bool onBeat = false;              // time bends a little so that feet land on the beat
   bool sideways = false;            // balances to the sides too, and can turn
   float heading = 0.0f;             // degrees to the right; needs `sideways`
   float pace = 1.25f;               // metres a second; needs `sideways`
   float mood = 0.0f;                // -1 slumped, 1 proud; needs `sideways`
   bool getUp = false;               // rises where it fell and walks on, instead of starting anew; needs `sideways`
   float pushSide = 0.0f;            // newtons to the right, with the push; needs `sideways`
   bool stay = true;                 // the ground moves instead of the figure

   int body = 0;                     // how it is drawn: simple limbs, or one skin at three grains
   static const std::vector<std::string>& BodyNames();
   float hands = 0.3f;               // 0 open, 1 fists. This and what follows need a one-skin body
   float mouth = 0.0f;               // how far open
   float gazeX = 0.0f, gazeY = 0.0f; // degrees to the right and up
   bool blink = true;
   float breath = 1.0f;
   float iris[3] = { 0.33f, 0.22f, 0.13f };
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
      v.Bool("onBeat", onBeat); v.Bool("sideways", sideways); v.Bool("getUp", getUp); v.Float("heading", heading); v.Float("pushSide", pushSide);
      v.Int("body", body); v.Float("pace", pace); v.Float("mood", mood);
      v.Float("hands", hands); v.Float("mouth", mouth); v.Float("gazeX", gazeX); v.Float("gazeY", gazeY);
      v.Bool("blink", blink); v.Float("breath", breath); v.Color("iris", iris);
      v.Bool("showMuscles", showMuscles); v.Bool("showGround", showGround);
      v.Color("skin", skin); v.Color("muscle", muscle); v.Color("ground", ground);
      v.Float("bulge", bulge); v.Float("roughness", roughness);
      v.Float("size", size); v.Float("turn", turn);
      v.Float("posX", posX); v.Float("posY", posY); v.Float("posZ", posZ);
   }

private:
   Walker::Ground Land() const;
   struct Stance;                    // what the drawing needs of either walker
   void Start();
   void Skin();
   void OneSkin(const Stance& stance, const Walker::Vec3& hips);
   bool Fallen() const { return mBody3 ? mBody3->Fallen() : mBody->Fallen(); }
   Stance Stand() const;
   void Landed(double beats, double tempo);
   double Weight() const;            // how much slower time runs for its size

   std::unique_ptr<Walker::Body> mBody;      // one of the two
   std::unique_ptr<Walker::Body3> mBody3;
   std::unique_ptr<Walker::Rise3> mRise;     // while it is down and getting up
   double mRose = 0.0, mBefore = 0.0;        // seconds: into that, and before the walk it is on
   float mHeadedFor = 0.0f;
   double mStyle[2] = {}, mStyledAt = 0.0;   // the speed and mood it walks in now
   double mPace = 1.0, mStepTook = 0.0, mLastLanding = -1.0;   // onBeat: how fast time runs, and the length of a step
   bool mWasDown[2] = {};
   Mesh mMesh;
   unsigned long long mRevision = 0;
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;
   std::vector<float> mShown;
   float mStartedOn[4] = {};
   double mLastBeats = -1.0, mAccumulator = 0.0, mNextPush = 0.0, mDownFor = 0.0;
   int mLastCookFrame = -1;
};
