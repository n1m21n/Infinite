#pragma once

#include "Walker.h"

// The walking figure in three dimensions: it balances sideways and turns.
//
// Seven rigid bones, five turns a leg (hip out, hip forward, hip twist, knee,
// ankle) and 22 muscles. What moves it forward are the reflexes of the flat
// walker; on top come the ones that keep the pelvis level over the standing
// leg, place the swinging foot sideways, and turn the pelvis over the planted
// foot. The eleven muscles a leg and the split into these reflexes follow
// Song and Geyer, "A neural circuitry that emphasizes spinal feedback
// generates diverse behaviours of human locomotion", J. Physiology 593, 2015;
// own code and own numbers, found by tools/walker/tune3.cpp.
//
// x is forward at the start, y up, z to the figure's right. Fixed step, one
// thread: a run repeats bit for bit on the same build.
namespace Walker
{
   enum Muscle3 { HAB = kMuscles, HAD, RF, BFSH, kMuscles3 };
   const char* Muscle3Name(int m);

   // The flat walker's numbers first, then these.
   enum More
   {
      gHab = kGains,          // abductor holds the pelvis up, share of the weight carried
      rollP, rollD,           // pelvis level, through the standing hip
      aOut, aSpeed, aAway,    // where the swinging leg aims sideways: rest, by sideways speed, by distance from the standing foot
      outP, outD,             // how it gets there
      gRF, gBF,               // knee: slowed as it folds, folded early in the swing
      twistP, twistD,         // pelvis towards the heading, over the planted foot
      twistLead,              // swinging foot points this much of the way there
      bank,                   // leans into a turn
      s0Out, s0Side,          // how it starts
      riseKnee, riseHip,      // extra early knee fold and hip lift per metre of ground rise ahead of the foot
      riseReach, riseLean,    // reach angle and trunk lean adjustments (deg) per metre of rise ahead
      kGains3
   };
   const GainInfo& Info3(int gain);
   using Gains3 = std::array<double, kGains3>;
   Gains3 StartGains3(const Gains& flat);

   struct Skill3 { std::array<Gains3, kFootings> on; };
   Skill3 Everywhere3(const Gains3& gains);
   const Skill3& Person3();
   // The same person at another speed (metres a second) and in another mood: -1
   // slumped, 1 proud. Blends walks that were each tuned on level ground; on
   // slopes and stairs it stays Person3.
   struct Style { double speed, mood; Gains3 on; };
   const std::vector<Style>& Styles();
   constexpr double kOwnSpeed = 1.25;
   Skill3 Styled(double speed, double mood);

   // A turn: the heading moves to `angle` (radians, to the right) between two times.
   struct Turn { double at = 1e9, takes = 3.0, angle = 0.0, from = 0.0; };
   struct Push3 { double at = -1.0, lasts = 0.1, forward = 0.0, side = 0.0; };

   struct Vec3 { double x = 0, y = 0, z = 0; };
   struct Pose3
   {
      Vec3 hips;                                 // middle of the pelvis
      double turn[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };   // of the trunk: rows, world from body
      Vec3 hip[2], knee[2], ankle[2], toe[2];    // left, right
      double joint[2][5] = {};                   // out, forward, twist, knee, ankle
      double bone[2][3][9] = {};                 // thigh, shank, foot: rows, world from bone
      double active[2][kMuscles3] = {};
      bool down[2] = {};
      double heading = 0;
   };

   struct Report3 : Report
   {
      double heading = 0;                        // where it faces at the end, radians to the right
      double aside = 0;                          // metres off the line it was asked to walk, on average
      double roll = 0;                           // degrees the pelvis rocks by
      double facing = 0;                         // average error of the heading, radians
      double lean = 0;                           // degrees the trunk leans forward by, on average
   };

   // Where a walk begins, radians to the right, and how: its speed as a share of
   // the usual, both thighs further forward, the front leg further out (radians).
   struct Spot3 { double x = 0, z = 0, heading = 0, pace = 1, thighs = 0, reach = 0; };
   struct Motion3 { Vec3 speed; double leanRate = 0; };            // of the hips; radians a second, forward

   class Body3
   {
   public:
      Body3(const Skill3& skill, const Ground& ground, const Push3& push = {}, const Turn& turn = {});
      Body3(const Skill3& skill, const Ground& ground, const Spot3& at);
      void Step();
      void Shove(double forward, double side, double seconds) { mPush = { mTime, seconds, forward, side }; }
      void Bump(double x, double y, double z) { mOwed[0] += x, mOwed[1] += y, mOwed[2] += z; }   // newton seconds, felt at the hips over the next hundredths of a second
      void Learn(const Skill3& skill) { mSkill = skill; }      // from the next step on
      void Stand(const Ground& ground) { mGround = ground; }   // the same ground seen from further on, or ground that moved
      void Head(double angle, double takes) { mTurn = { mTime, takes, angle, mWant }; }   // radians to the right, from now on
      Pose3 Now() const;
      Motion3 Going() const { return { { mV[0], mV[1], mV[2] }, mLeanRate }; }
      bool Down(int leg) const { return mDown[leg]; }
      double Time() const { return mTime; }
      bool Fallen() const { return mFallen; }
      const Report3& Result() { Finish(); return mReport; }

   private:
      static constexpr int kFree = 16;           // hips' place, its turning, five joints a leg
      static constexpr int kPoints = 4;          // of the sole
      struct Fibre { double act = 0.01, length = 1.0, force = 0.0; };
      struct Contact { bool on = false; double anchor[3] = {}; };
      struct Sense
      {
         double force[2][kMuscles3], length[2][kMuscles3];
         double knee[2], kneeRate[2], load[2], lean, leanRate, roll, rollRate;
      };
      struct Leg { double axis[5][3], from[5][3], turn[3][9], knee[3], ankle[3]; };
      void Shape(Leg leg[2]) const;
      void Lean();
      void Feel();
      void Reflexes(double drive[2][kMuscles3], double twist[2]);
      void Muscles(double torque[2][5]);
      const Sense& Ago(int steps) const;
      void Finish();

      Skill3 mSkill;
      Gains3 mG;
      double mFelt[kFootings] = { 1, 0, 0, 0 };
      Ground mGround;
      Push3 mPush;
      double mOwed[3] = {};
      Turn mTurn;
      double mAt[3] = {}, mTurned[4] = { 1, 0, 0, 0 };   // place and turn (w, x, y, z)
      double mRot[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
      double mJoint[2][5] = {};
      double mV[kFree] = {};
      double mLean = 0, mLeanRate = 0, mRoll = 0, mRollRate = 0, mHeading = 0, mHeadingRate = 0, mWant = 0, mWantRate = 0;
      double mForward = 0, mSide = 0;            // speed along and across the heading
      double mAnkle[2][3] = {};
      Fibre mFibre[2][kMuscles3];
      Contact mContact[2][kPoints];
      double mLoad[2] = {};
      bool mDown[2] = {};
      double mOffAt[2] = {}, mLandAt[2] = {}, mLeanAtOff[2] = {}, mLastSwing[2] = { 0.4, 0.4 };
      std::vector<Sense> mPast;
      int mTick = 0;
      double mTime = 0.0;
      bool mFallen = false;

      Report3 mReport;
      double mStartAlong = 0, mAlong = 0, mAcross = 0, mLeanSum = 0, mLeanSq = 0, mRollSq = 0, mAsideSum = 0, mFacingSum = 0;
      double mStepSum[2] = {}, mLastFoot = 0;
      int mStepCount[2] = {};
   };

   Report3 Run3(const Skill3& skill, const Ground& ground, double seconds, const Push3& push = {}, const Turn& turn = {});
}
