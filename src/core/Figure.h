#pragma once

#include <array>
#include <vector>

// A human body as one skin, grown from its muscles. No scan, no model file:
// about ninety muscles, bones and pads, each a rounded, tapered rod between two
// bones, melt into one shape, and an even net of points is laid over it once.
//
// In motion every point first follows its bones, then slides along its normal
// until it lies on the posed muscles again. So a bent knee keeps its volume, and
// a muscle that shortens or pulls swells the skin over it by itself.
//
// x is forward, y up, z to the figure's right. Metres; the hips are the origin.
namespace Figure
{
   enum Side { kLeft, kRight };
   enum Bone { kHips, kChest, kHead, kJaw, kMiddle };                       // one of each
   enum Limb { kThigh, kKnee, kShank, kFoot, kArm, kElbow, kFore, kHand,    // one a side
               kFinger, kLimbs = kFinger + 10 };                            // thumb to little finger, two each
   constexpr int kBones = kMiddle + 2 * kLimbs;
   constexpr int Of(Side side, int limb) { return kMiddle + side * kLimbs + limb; }

   struct Vec { float x = 0, y = 0, z = 0; };
   struct Place
   {
      Vec at;                                                               // the joint it turns about
      float turn[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };                        // rows, world from bone
      float scale = 1.0f;
   };
   using Pose = std::array<Place, kBones>;

   // Where a joint lies when the figure stands straight with its arms down.
   Vec Rest(int bone);
   Pose Standing();
   // Turns `bone` and all that hangs from it about its joint; `turn` as in Place, world axes.
   void Turn(Pose& pose, int bone, const float turn[9]);
   void About(float out[9], const Vec& axis, float angle);                  // right-handed, unit axis

   // The muscles a figure can show, one set a side; the first eleven are the walker's.
   constexpr int kMuscles = 15;
   enum More { kBiceps = 11, kTriceps, kCalm, kMouth };                     // kMouth: how far the lips part
   struct State
   {
      float active[2][kMuscles] = {};
      float bulge = 1.0f;
      float gaze[2] = {};                                                   // radians to the right and up, from straight ahead
      float lids = 0.0f;                                                    // 1 is shut
   };
   // What `glow` says of the eyeballs' points, which have no muscle under them.
   constexpr float kWhite = -1.0f, kIris = -2.0f, kPupil = -3.0f, kLid = -4.0f, kInside = -5.0f, kLips = -6.0f;   // kInside: of the mouth

   struct Point { Vec at, normal; };
   struct Skin
   {
      std::vector<Vec> bind;
      std::vector<unsigned int> triangles;
      int eyes = 0;                                                         // points from here on are the two eyeballs
   };

   // The skin at one of three grains; grown at first use, then kept.
   const Skin& Grown(int detail);
   // Lays it over a pose. `glow` gets how hard the muscle under each point pulls, 0 to 1.
   void Lay(int detail, const Pose& pose, const State& state, std::vector<Point>& out, std::vector<float>* glow = nullptr);
}
