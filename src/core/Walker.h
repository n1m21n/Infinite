#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

// A walking figure moved by muscles alone, seen from the side.
//
// Seven rigid bones (trunk, and thigh, shank and foot twice) hang from the
// hip. Fourteen muscles pull on them, each a contractile fibre in series with
// a spring-like tendon. What switches a muscle on is a handful of delayed
// reflexes: its own force, its own length, how hard the foot presses, how the
// trunk leans. No recorded motion, no joint targets.
//
// Own code from published descriptions: the muscle model and reflex layout
// follow Geyer and Herr, "A muscle-reflex model that encodes principles of
// legged mechanics...", IEEE TNSRE 18(3), 2010, whose tables are the starting
// point the search in tools/walker begins from. Foot placement by hip offset
// and speed is the idea of Yin, Loken and van de Panne, SIMBICON, 2007.
//
// Everything is a fixed step in double precision on one thread, so a run
// repeats bit for bit on the same build.
namespace Walker
{
   enum Muscle { SOL = 0, TA, GAS, VAS, HAM, GLU, HFL, kMuscles };
   enum Bone { kThigh = 0, kShank, kFoot, kLegBones };
   constexpr double kStep = 0.0005;         // seconds
   constexpr double kGravity = 9.81;

   const char* MuscleName(int m);

   // Every number of the controller, in one row so a search can move them all.
   enum Gain
   {
      gSOL = 0, gGAS, gVAS, gHAM, gGLU,     // force feeding itself
      gTA, oTA, iTA,                        // shin: length gain, length it starts at, held off by SOL
      gHFL, oHFL, gHFLHAM, oHFLHAM, kLean,  // hip flexor in swing
      kKnee, oKnee,                         // lets go of the knee before it locks
      kP, kD, trunk, kHam,                  // trunk upright, through the standing hip
      dS, kOther,                           // handing over to the other leg
      pFoot, vFoot, hipP, hipD,             // where the swinging leg aims
      late,                                 // share of the swing after which it aims
      kLift,                                // knee drawn up in early swing
      s0Thigh, s0Shank, s0OtherThigh, s0OtherShank, s0Speed,   // how it starts
      kGains
   };
   struct GainInfo { const char* name; double start, lo, hi; };
   const GainInfo& Info(int gain);
   using Gains = std::array<double, kGains>;
   Gains StartGains();

   // A set for each kind of ground. The walker feels the ground just ahead and
   // mixes them, the way a person leans and lifts differently uphill.
   enum Footing { kFlat = 0, kUp, kDown, kStairs, kFootings };
   const char* FootingName(int f);
   struct Skill { std::array<Gains, kFootings> on; };
   Skill Everywhere(const Gains& gains);
   const Skill& Person();                   // found by tools/walker: walks flat, 10 degrees up and down, stairs
   constexpr double kSteep = 0.17632698;    // rise over run at which the slope sets apply in full: 10 degrees
   constexpr double kStair = 0.10;          // and the stair set, metres a step

   // Real ground: the heights of whatever lies around the feet, cut from triangles
   // on a small square that follows the figure. Highest surface it could step on;
   // anything overhead is left out.
   struct Field
   {
      static constexpr int kSide = 144;
      static constexpr double kCell = 0.035;
      static constexpr double kNothing = -2.0;   // under the middle: a hole or an edge to fall over
      double x0 = 0, z0 = 0;                // the first cell's place
      std::vector<float> h;                 // kSide x kSide, x first
      double Height(double x, double z) const;
      double MidX() const { return x0 + 0.5 * kCell * (kSide - 1); }
      double MidZ() const { return z0 + 0.5 * kCell * (kSide - 1); }
      // Nine numbers a triangle, metres, y up. `feet` is the height it stands at.
      static std::shared_ptr<const Field> Cut(const std::vector<float>& tris, double x, double z, double feet);
   };

   // The ground: a height for each x, made of a slope and steps; or, with a
   // field, a height for each x and z. Only the 3D walker reads a field.
   struct Ground
   {
      std::shared_ptr<const Field> field;
      double slope = 0.0;                   // rise over run
      double from = 2.0;                    // where slope and steps begin
      double stepRise = 0.0, stepRun = 0.35;
      int steps = 0;
      double Height(double x) const;
      double Slope(double x) const;
      double Height(double x, double z) const { return field ? field->Height(x, z) : Height(x); }
      double Rise(double x) const;          // the tallest riser within a stride ahead
   };

   struct Push { double at = -1.0, lasts = 0.1, force = 0.0; };   // on the trunk, newtons forward

   // One moment of the figure. Angles are of each bone from straight down,
   // forward positive; the trunk's is its lean.
   struct Pose
   {
      double x = 0, y = 0, lean = 0;
      double leg[2][kLegBones] = {};
      double active[2][kMuscles] = {};
      bool down[2] = {};
   };

   struct Report
   {
      double lasted = 0;                    // seconds before it fell, or the whole run
      bool fell = false;
      double distance = 0, speed = 0;       // speed after the first second
      double steps = 0;
      double slide = 0;                     // metres a foot moved while carrying weight, in all
      double effort = 0;                    // metabolic stand-in: activation squared x muscle mass, over time
      double jointMin[3] = {}, jointMax[3] = {};   // hip, knee, ankle, degrees
      double limits = 0;                    // work done against the joint stops
      double sway = 0;                      // degrees the trunk varies by
      double uneven = 0;                    // left against right step length, share
      std::uint64_t print = 0;              // a fingerprint of the whole run
   };

   class Body
   {
   public:
      Body(const Skill& skill, const Ground& ground, const Push& push = {});
      void Step();
      void Shove(double force, double seconds) { mPush = { mTime, seconds, force }; }   // from now
      Pose Now() const;
      bool Down(int leg) const { return mDown[leg]; }
      double Time() const { return mTime; }
      bool Fallen() const { return mFallen; }
      const Report& Result() { Finish(); return mReport; }

   private:
      struct Fibre { double act = 0.01, length = 1.0, force = 0.0; };   // length and force as shares of best and strongest
      struct Contact { bool on = false; double anchor = 0.0; };
      struct Sense
      {
         double force[2][kMuscles], length[2][kMuscles];
         double knee[2], kneeRate[2], load[2], lean, leanRate;
      };
      void Angles(int leg, double angle[3], double rate[3]) const;
      void Muscles(double torque[2][3]);
      void Reflexes(double drive[2][kMuscles]);
      const Sense& Ago(int steps) const;
      void Finish();

      void Feel();

      Skill mSkill;
      Gains mG;
      double mFelt[kFootings] = { 1, 0, 0, 0 };
      Ground mGround;
      Push mPush;
      double mQ[9] = {}, mV[9] = {};        // hip x, y, lean, then thigh, shank, foot of each leg
      Fibre mFibre[2][kMuscles];
      Contact mContact[2][2];
      double mLoad[2] = {};                 // share of body weight on each foot
      bool mDown[2] = {};
      double mOffAt[2] = {}, mLandAt[2] = {}, mLeanAtOff[2] = {}, mLastSwing[2] = { 0.4, 0.4 };
      std::vector<Sense> mPast;
      int mTick = 0;
      double mTime = 0.0;
      bool mFallen = false;

      Report mReport;
      double mStartX = 0, mLeanSum = 0, mLeanSq = 0, mLastFootX = 0, mStepSum[2] = {};
      int mStepCount[2] = {};
   };

   Report Run(const Skill& skill, const Ground& ground, double seconds, const Push& push = {});
}
