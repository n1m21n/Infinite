#pragma once

#include "Walker3.h"

#include <array>
#include <vector>

// What happens between a fall and the next walk: the figure goes down with the
// speed it had, lies a moment, gets up from its front or its back, and steps
// off into Body3's own first moment, on the spot where it is.
//
// This part is posed, not simulated: Body3 knows no ground under its hands,
// knees or back. The poses say where hips, ankles and hands are; two-bone
// geometry finds the rest, so what is planted stays planted.
namespace Walker
{
   struct Arms3
   {
      double swing[2] = {}, bend[2] = {};        // left, right: upper arm forward of the trunk's plumb line, elbow
      double own = 0;                            // 1 these, 0 the arms of a walk
   };

   class Rise3
   {
   public:
      Rise3(const Body3& fallen, const Skill3& skill, const Ground& ground);
      double Takes() const { return mAt.back(); }
      bool OnBack() const { return mBack; }
      Pose3 Now(double time) const;
      Arms3 Arms(double time) const;
      Spot3 Next() const { return mNext; }       // where the walk goes on

   private:
      // Hips, lean, then ankles (along, up, how the foot tips) and hands (along, up), left and right.
      enum Channel { hipX, hipY, leanTo, ankleX, ankleY = ankleX + 2, tip = ankleY + 2, handX = tip + 2, handY = handX + 2, kChannels = handY + 2 };
      using Key = std::array<double, kChannels>;
      Key Sample(double time) const;
      Key Seen(const Pose3& pose) const;         // a pose in this frame, hands left out
      void Joints(const Key& key, double joint[2][5]) const;
      void ArmsOf(const Key& key, Arms3& arms) const;

      Pose3 Posed(double time, double lift) const;
      double Floor(double along) const;          // the ground there, seen from mFrom

      Ground mGround;
      std::vector<double> mAt;                   // seconds, one a key
      std::vector<Key> mKeys, mIn, mOut;         // values, and how fast they arrive and leave
      Vec3 mFrom;                                // the frame: x along the heading, y up, from here
      double mHeading = 0, mAcross = 0;
      bool mBack = false;
      Spot3 mNext;
      double mOdd[2][5] = {}, mLast[2][5] = {};  // what the plane leaves out of the first and the last pose
      double mTurned[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
      double mActive[2][kMuscles3] = {};
   };
}
