#include "Walker3.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Walker
{
   namespace
   {
      constexpr double kPi = 3.14159265358979323846;
      constexpr double Rad(double d) { return d * kPi / 180.0; }

      // The same adult, 80 kg and 1.8 m, now with a width.
      constexpr double kTrunkMass = 53.5, kTrunkCom = 0.35;
      constexpr double kTrunkTurn[3] = { 4.0, 1.0, 3.0 };          // about forward, up, right
      constexpr double kMass[3] = { 8.5, 3.5, 1.25 };
      constexpr double kTurn[3][3] = { { 0.15, 0.03, 0.15 }, { 0.05, 0.01, 0.05 }, { 0.002, 0.005, 0.005 } };
      constexpr double kLong[2] = { 0.5, 0.5 }, kCom[2] = { 0.2, 0.2 }, kFootCom = 0.03;
      constexpr double kHipOut = 0.10;
      constexpr double kSole = 0.06, kSoleAt[4][2] = { { -0.05, -0.03 }, { -0.05, 0.03 }, { 0.15, -0.05 }, { 0.15, 0.05 } };
      constexpr double kWeight = (kTrunkMass + 2 * (kMass[0] + kMass[1] + kMass[2])) * kGravity;

      constexpr double kGroundStiff = 40750.0, kGroundDamp = 750.0, kGrip = 0.9;
      constexpr double kGripStiff = 20000.0, kGripDamp = 300.0, kSoft = 0.002, kTrip = 0.03;
      constexpr double kShortest = 0.12, kLowest = 0.68;
      constexpr double kLimitStiff = 150.0, kLimitDamp = 3.0, kJointDamp = 0.3;
      // Hip out, hip forward, hip twist, knee, ankle, in the anatomist's degrees of Angles below.
      constexpr double kLimit[5][2] = { { -20, 40 }, { 60, 230 }, { -40, 40 }, { 45, 176 }, { 70, 132 } };
      constexpr double kTwistStiff = 60.0, kTwistDamp = 3.0, kTwistMost = 40.0;   // the short rotators, as a soft spring

      struct Kind
      {
         const char* name;
         double strongest, fastest, best, slack;
         double arm[4], top[4], ref[4], pennate;    // hip forward, knee, ankle, hip out
         int delay;
      };
      constexpr int kFar = 40, kMid = 20, kNear = 10;
      const Kind kKind[kMuscles3] = {
         { "SOL", 4000, 6, 0.04, 0.26, { 0, 0, 0.05, 0 }, { 0, 0, 110, 0 }, { 0, 0, 80, 0 }, 0.5, kFar },
         { "TA", 800, 12, 0.06, 0.24, { 0, 0, -0.04, 0 }, { 0, 0, 80, 0 }, { 0, 0, 110, 0 }, 0.7, kFar },
         { "GAS", 1500, 12, 0.05, 0.40, { 0, -0.05, 0.05, 0 }, { 0, 140, 110, 0 }, { 0, 165, 80, 0 }, 0.7, kFar },
         { "VAS", 6000, 12, 0.08, 0.23, { 0, 0.06, 0, 0 }, { 0, 165, 0, 0 }, { 0, 125, 0, 0 }, 0.7, kMid },
         { "HAM", 3000, 12, 0.10, 0.31, { 0.08, -0.05, 0, 0 }, { 0, 180, 0, 0 }, { 155, 180, 0, 0 }, 0.7, kMid },
         { "GLU", 1500, 12, 0.11, 0.13, { 0.10, 0, 0, 0 }, { 0, 0, 0, 0 }, { 150, 0, 0, 0 }, 0.5, kNear },
         { "HFL", 2000, 12, 0.11, 0.10, { -0.10, 0, 0, 0 }, { 0, 0, 0, 0 }, { 180, 0, 0, 0 }, 0.5, kNear },
         { "HAB", 3000, 12, 0.09, 0.07, { 0, 0, 0, 0.06 }, { 0, 0, 0, 0 }, { 0, 0, 0, -10 }, 0.7, kNear },
         { "HAD", 4500, 12, 0.10, 0.18, { 0, 0, 0, -0.03 }, { 0, 0, 0, 0 }, { 0, 0, 0, 15 }, 1.0, kNear },
         { "RF", 1200, 12, 0.08, 0.35, { -0.08, 0.06, 0, 0 }, { 0, 165, 0, 0 }, { 170, 125, 0, 0 }, 0.5, kMid },
         { "BFSH", 350, 12, 0.12, 0.10, { 0, -0.04, 0, 0 }, { 0, 0, 0, 0 }, { 0, 160, 0, 0 }, 0.7, kMid },
      };
      constexpr double kWidth = 0.56, kEccentric = 1.5, kCurve = 5.0, kTendon = 0.04, kSwitch = 0.01, kRest = 0.01;
      constexpr double kDensity = 1060.0, kStress = 250000.0;
      constexpr double kAhead = 0.7, kFeelTime = 0.25;
      // On real ground: a ledge is this high, and a foot this far inside a side is pushed back out.
      constexpr double kLedge = 0.03, kSideways = 0.12;
      constexpr double kSubtalar = 0.26;          // radians the sole tilts sideways under the ankle: 15 degrees
      constexpr int kFeelEvery = 20;

      const GainInfo kMore[kGains3 - kGains] = {
         { "abductor", 0.25, 0, 1.5 }, { "roll p", 2.0, 0, 10 }, { "roll d", 0.3, 0, 2 },
         { "out", 3.0, -8, 15 }, { "out speed", 14.0, 0, 50 }, { "out away", 20.0, -40, 120 },
         { "out p", 2.0, 0, 8 }, { "out d", 0.1, 0, 1 },
         { "rf", 0.02, 0, 0.5 }, { "bfsh", 0.2, 0, 1 },
         { "twist p", 60, 0, 300 }, { "twist d", 8, 0, 40 }, { "twist lead", 1.0, 0, 2.5 },
         { "bank", 2.0, -5, 15 },
         { "out 0", 2.0, -5, 10 }, { "side 0", 0.1, -0.4, 0.5 },
         { "rise knee", 0.0, 0, 15 }, { "rise hip", 0.0, 0, 15 },
         { "rise reach", 0.0, -60, 60 }, { "rise lean", 0.0, -40, 40 },
      };

      double Clamp(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
      double Up(double v) { return v > 0 ? v : 0; }
      double Wrap(double a) { return std::remainder(a, 2.0 * kPi); }
      double Dot(const double a[3], const double b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
      void Cross(const double a[3], const double b[3], double o[3])
      {
         const double x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
         o[0] = x, o[1] = y, o[2] = z;
      }
      void Place(const double m[9], double x, double y, double z, double o[3])
      {
         for (int i = 0; i < 3; i++)
            o[i] = m[3 * i] * x + m[3 * i + 1] * y + m[3 * i + 2] * z;
      }
      // m times a turn about its own axis 0, 1 or 2.
      void Spin(const double m[9], int axis, double by, double o[9])
      {
         const double c = std::cos(by), s = std::sin(by);
         const int a = (axis + 1) % 3, b = (axis + 2) % 3;
         for (int i = 0; i < 3; i++)
         {
            const double p = m[3 * i + a], q = m[3 * i + b], k = m[3 * i + axis];
            o[3 * i + axis] = k, o[3 * i + a] = c * p + s * q, o[3 * i + b] = c * q - s * p;
         }
      }
      void FromQuat(const double q[4], double m[9])
      {
         const double w = q[0], x = q[1], y = q[2], z = q[3];
         m[0] = 1 - 2 * (y * y + z * z), m[1] = 2 * (x * y - w * z), m[2] = 2 * (x * z + w * y);
         m[3] = 2 * (x * y + w * z), m[4] = 1 - 2 * (x * x + z * z), m[5] = 2 * (y * z - w * x);
         m[6] = 2 * (x * z - w * y), m[7] = 2 * (y * z + w * x), m[8] = 1 - 2 * (x * x + y * y);
      }

      double Path(const Kind& k, const double angle[4], double arm[4])
      {
         double length = k.slack + k.best;
         for (int j = 0; j < 4; j++)
         {
            arm[j] = 0.0;
            if (k.arm[j] == 0.0)
               continue;
            if (k.top[j] == 0.0)
            {
               arm[j] = k.arm[j];
               length -= k.pennate * k.arm[j] * (angle[j] - Rad(k.ref[j]));
            }
            else
            {
               arm[j] = k.arm[j] * std::cos(angle[j] - Rad(k.top[j]));
               length -= k.pennate * k.arm[j] * (std::sin(angle[j] - Rad(k.top[j])) - std::sin(Rad(k.ref[j] - k.top[j])));
            }
         }
         return length;
      }
      // As an anatomist counts: 180 is a straight hip and knee, 90 a flat foot, 0 a hip neither in nor out.
      void Angles(const double q[5], double angle[4])
      {
         angle[0] = kPi - q[1], angle[1] = kPi + q[3], angle[2] = 0.5 * kPi - q[4], angle[3] = q[0];
      }
      double Side(int leg) { return leg == 0 ? -1.0 : 1.0; }
   }

   const char* Muscle3Name(int m) { return kKind[m].name; }
   const GainInfo& Info3(int gain) { return gain < kGains ? Info(gain) : kMore[gain - kGains]; }
   Gains3 StartGains3(const Gains& flat)
   {
      Gains3 g;
      for (int i = 0; i < kGains3; i++)
         g[i] = i < kGains ? flat[i] : kMore[i - kGains].start;
      return g;
   }
   const std::vector<Style>& Styles()
   {
      static const std::vector<Style> kStyles = {
#include "core/Walker3Styles.gen.h"
      };
      return kStyles;
   }

   Skill3 Styled(double speed, double mood)
   {
      Skill3 out = Person3();
      const Style* side = nullptr;
      bool any = false;
      for (const Style& s : Styles())
      {
         any = any || s.mood == 0.0;
         if (s.mood * mood > 0.0)
            side = &s;
      }
      if (!any)
         return out;
      const auto at = [&](double v, int i) {
         const Style *a = nullptr, *b = nullptr;
         for (const Style& s : Styles())
            if (s.mood == 0.0)
            {
               if (s.speed <= v && (!a || s.speed > a->speed)) a = &s;
               if (s.speed >= v && (!b || s.speed < b->speed)) b = &s;
            }
         a = a ? a : b, b = b ? b : a;
         const double t = b->speed > a->speed ? (v - a->speed) / (b->speed - a->speed) : 0.0;
         return a->on[i] + (b->on[i] - a->on[i]) * t;
      };
      // A mood only stays on its feet near the speed it was tuned at; it fades out from there.
      constexpr double kMoodMost = 0.5, kMoodFull = 0.10, kMoodGone = 0.30;
      const double held = side ? kMoodMost * Clamp((kMoodGone - std::fabs(speed - side->speed)) / (kMoodGone - kMoodFull), 0.0, 1.0) : 0.0;
      for (int i = 0; i < kGains3; i++)
      {
         out.on[kFlat][i] = at(speed, i);
         // A mood is what tuning it changed, over the same speed without it.
         if (side)
            out.on[kFlat][i] += held * std::min(1.0, std::fabs(mood)) * (side->on[i] - at(side->speed, i));
      }
      return out;
   }

   const Skill3& Person3()
   {
      static const Skill3 kPerson = {{{
#include "core/Walker3Skill.gen.h"
      }}};
      return kPerson;
   }

   Skill3 Everywhere3(const Gains3& gains)
   {
      Skill3 s;
      s.on.fill(gains);
      return s;
   }

   Body3::Body3(const Skill3& skill, const Ground& ground, const Push3& push, const Turn& turn)
      : mSkill(skill), mG(skill.on[kFlat]), mGround(ground), mPush(push), mTurn(turn)
   {
      const double lean = Rad(mG[trunk]);
      mTurned[0] = std::cos(0.5 * lean), mTurned[3] = -std::sin(0.5 * lean);
      FromQuat(mTurned, mRot);
      const double start[2][2] = { { mG[s0Thigh], mG[s0Shank] }, { mG[s0OtherThigh], mG[s0OtherShank] } };
      for (int l = 0; l < 2; l++)
      {
         const double thigh = Rad(start[l][0]), shank = std::min(Rad(start[l][1]), thigh - Rad(5));
         mJoint[l][0] = Rad(mG[s0Out]);
         mJoint[l][1] = thigh + lean;
         mJoint[l][3] = shank - thigh;
      }
      Leg leg[2];
      Shape(leg);
      double low = 1e9;
      for (int l = 0; l < 2; l++)
         for (const auto& p : kSoleAt)
         {
            double d[3];
            Place(leg[l].turn[2], p[0], -kSole, p[1], d);
            low = std::min(low, leg[l].ankle[1] + d[1]);
         }
      mAt[1] = -low;
      mV[0] = mG[s0Speed];
      mV[2] = -mG[s0Side];                       // the left leg starts out in front: towards it
      Shape(leg);
      for (int l = 0; l < 2; l++)
      {
         double angle[4], arm[4];
         Angles(mJoint[l], angle);
         for (int m = 0; m < kMuscles3; m++)
            mFibre[l][m].length = Clamp((Path(kKind[m], angle, arm) - kKind[m].slack) / kKind[m].best, 0.5, 1.5);
         for (int i = 0; i < 3; i++)
            mAnkle[l][i] = leg[l].ankle[i];
      }
      Lean();
      mPast.assign(kFar + 1, Sense{});
      for (Sense& s : mPast)
      {
         s.lean = mLean;
         for (int l = 0; l < 2; l++)
            for (int m = 0; m < kMuscles3; m++)
               s.length[l][m] = mFibre[l][m].length;
      }
      for (int j = 0; j < 3; j++)
         mReport.jointMin[j] = 1e9, mReport.jointMax[j] = -1e9;
      mReport.print = 1469598103934665603ull;
   }

   Body3::Body3(const Skill3& skill, const Ground& ground, const Spot3& at)
      : Body3(skill, ground)
   {
      const double c = std::cos(at.heading), s = std::sin(at.heading);
      const double y = -std::sin(0.5 * at.heading), w = std::cos(0.5 * at.heading), z = mTurned[3], q = mTurned[0];
      mTurned[0] = w * q, mTurned[1] = y * z, mTurned[2] = y * q, mTurned[3] = w * z;
      FromQuat(mTurned, mRot);
      const double ahead = mV[0] * at.pace, side = mV[2];
      for (int l = 0; l < 2; l++)
         mJoint[l][1] += at.thighs + (l == 0 ? at.reach : 0.0);
      mJoint[0][3] -= at.reach;
      mV[0] = c * ahead - s * side, mV[2] = s * ahead + c * side;
      mTurn.angle = mTurn.from = mHeading = at.heading;
      mAt[0] = at.x, mAt[2] = at.z;
      for (int i = 0; i < (int)(2.0 * kFeelTime / (kFeelEvery * kStep)); i++)
         Feel();                                 // it knows what it stands on
      Leg leg[2];
      Shape(leg);
      double low = 1e9;
      for (int l = 0; l < 2; l++)
         for (const auto& p : kSoleAt)
         {
            double d[3];
            Place(leg[l].turn[2], p[0], -kSole, p[1], d);
            low = std::min(low, leg[l].ankle[1] + d[1] - mGround.Height(leg[l].ankle[0] + d[0], leg[l].ankle[2] + d[2]));
         }
      mAt[1] -= low;
      Shape(leg);
      for (int l = 0; l < 2; l++)
         for (int i = 0; i < 3; i++)
            mAnkle[l][i] = leg[l].ankle[i];
      Lean();
   }

   void Body3::Shape(Leg leg[2]) const
   {
      for (int l = 0; l < 2; l++)
      {
         Leg& g = leg[l];
         const double s = Side(l);
         const double* q = mJoint[l];
         double hip[3], a[9], b[9], d[3];
         Place(mRot, 0, 0, s * kHipOut, hip);
         for (int i = 0; i < 3; i++)
            hip[i] += mAt[i], g.axis[0][i] = -s * mRot[3 * i];
         Spin(mRot, 0, -s * q[0], a);
         for (int i = 0; i < 3; i++)
            g.axis[1][i] = a[3 * i + 2];
         Spin(a, 2, q[1], b);
         for (int i = 0; i < 3; i++)
            g.axis[2][i] = -s * b[3 * i + 1];
         Spin(b, 1, -s * q[2], g.turn[0]);
         Place(g.turn[0], 0, -kLong[0], 0, d);
         for (int i = 0; i < 3; i++)
            g.knee[i] = hip[i] + d[i], g.axis[3][i] = g.axis[4][i] = g.turn[0][3 * i + 2];
         Spin(g.turn[0], 2, q[3], g.turn[1]);
         Place(g.turn[1], 0, -kLong[1], 0, d);
         for (int i = 0; i < 3; i++)
            g.ankle[i] = g.knee[i] + d[i];
         Spin(g.turn[1], 2, q[4], g.turn[2]);
         for (int i = 0; i < 3; i++)
         {
            g.from[0][i] = g.from[1][i] = g.from[2][i] = hip[i];
            g.from[3][i] = g.knee[i], g.from[4][i] = g.ankle[i];
         }
      }
   }

   // How the trunk stands, seen along the way it faces.
   void Body3::Lean()
   {
      const double face = std::atan2(mRot[6], mRot[0]);
      mHeading += Wrap(face - mHeading);
      const double c = std::cos(face), s = std::sin(face), up[3] = { mRot[1], mRot[4], mRot[7] };
      mLean = std::atan2(up[0] * c + up[2] * s, up[1]);
      mRoll = std::atan2(-up[0] * s + up[2] * c, up[1]);
      mLeanRate = -(-mV[3] * s + mV[5] * c);
      mRollRate = mV[3] * c + mV[5] * s;
      mHeadingRate = -mV[4];
      mForward = mV[0] * c + mV[2] * s;
      mSide = -mV[0] * s + mV[2] * c;
      const double share = Clamp((mTime - mTurn.at) / mTurn.takes, 0.0, 1.0);
      mWant = mTurn.from + share * (mTurn.angle - mTurn.from);
      mWantRate = share > 0.0 && share < 1.0 ? (mTurn.angle - mTurn.from) / mTurn.takes : 0.0;
   }

   void Body3::Feel()
   {
      const double to = std::cos(mHeading), ahead = mAt[0] + kAhead * to;
      double want[kFootings] = {};
      double slope;
      if (mGround.field)
      {
         // Edges are what a stride meets within two cells; the slope is the rest.
         const double out = std::sin(mHeading), here = mGround.Height(mAt[0], mAt[2]);
         double edge = 0.0, before = here;
         for (double d = 2.0 * Field::kCell; d <= kAhead; d += 2.0 * Field::kCell)
         {
            const double y = mGround.Height(mAt[0] + d * to, mAt[2] + d * out);
            edge = std::max(edge, y - before);
            before = y;
         }
         slope = (before - here) / kAhead;
         want[kStairs] = Clamp((edge - kLedge) / (kStair - kLedge), 0.0, 1.0);
      }
      else
      {
         want[kStairs] = Clamp(mGround.Rise(std::min(mAt[0], ahead)) / kStair, 0.0, 1.0) * std::fabs(to);
         slope = mGround.steps > 0 ? 0.0 : (mGround.Height(ahead) - mGround.Height(mAt[0])) / kAhead;
      }
      want[slope > 0 ? kUp : kDown] = Clamp(std::fabs(slope) / kSteep, 0.0, 1.0) * (1.0 - want[kStairs]);
      want[kFlat] = 1.0 - want[kUp] - want[kDown] - want[kStairs];
      bool moved = false;
      for (int f = 0; f < kFootings; f++)
      {
         const double step = (want[f] - mFelt[f]) * (kFeelEvery * kStep / kFeelTime);
         moved |= step != 0.0;
         mFelt[f] += step;
      }
      if (!moved)
         return;
      for (int i = 0; i < kGains3; i++)
      {
         mG[i] = 0.0;
         for (int f = 0; f < kFootings; f++)
            mG[i] += mFelt[f] * mSkill.on[f][i];
      }
   }

   const Body3::Sense& Body3::Ago(int steps) const
   {
      const int n = (int)mPast.size();
      return mPast[((mTick - steps) % n + n) % n];
   }

   void Body3::Reflexes(double drive[2][kMuscles3], double twist[2])
   {
      const Sense &nearBy = Ago(kNear), &mid = Ago(kMid), &farOff = Ago(kFar);
      const double off = Clamp(Wrap(mWant - mHeading), -Rad(60), Rad(60));
      const bool useRise = mG[riseKnee] != 0.0 || mG[riseHip] != 0.0 || mG[riseReach] != 0.0 || mG[riseLean] != 0.0;
      const double c = std::cos(mHeading), s = std::sin(mHeading);
      double riseLeg[2] = { 0.0, 0.0 }, riseMax = 0.0;
      if (useRise)
      {
         for (int l = 0; l < 2; l++)
         {
            const int o = 1 - l;
            const double side = Side(l);
            const double h0 = mGround.Height(mAnkle[o][0], mAnkle[o][2]);
            const double latX = -s * side * kHipOut, latZ = c * side * kHipOut;
            double rMax = 0.0;
            for (double d : { 0.25, 0.45, 0.65 })
               rMax = std::max(rMax, mGround.Height(mAt[0] + c * d + latX, mAt[2] + s * d + latZ) - h0);
            riseLeg[l] = Clamp(rMax, -0.25, 0.25);
            riseMax = std::max(riseMax, riseLeg[l]);
         }
      }
      const double tip = mG[kP] * (nearBy.lean - Rad(mG[trunk] + mG[riseLean] * riseMax)) + mG[kD] * nearBy.leanRate;
      const double rock = mG[rollP] * (nearBy.roll - Rad(mG[bank]) * mWantRate) + mG[rollD] * nearBy.rollRate;
      for (int l = 0; l < 2; l++)
      {
         const int o = 1 - l;
         const double side = Side(l);
         double* u = drive[l];
         for (int m = 0; m < kMuscles3; m++)
            u[m] = kRest;
         const double shin = mG[gTA] * Up(farOff.length[l][TA] - mG[oTA]);
         const double* q = mJoint[l];
         const double* w = mV + 6 + 5 * l;
         if (nearBy.load[l] > 0.0)
         {
            const double carry = std::min(1.0, mG[kOther] * nearBy.load[l]);
            const bool leaving = nearBy.load[o] > 0.0 && mLandAt[o] > mLandAt[l];
            u[SOL] += mG[gSOL] * farOff.force[l][SOL];
            u[TA] += Up(shin - mG[iTA] * farOff.force[l][SOL]);
            u[GAS] += mG[gGAS] * farOff.force[l][GAS];
            u[VAS] += mG[gVAS] * mid.force[l][VAS];
            if (mid.knee[l] > Rad(mG[oKnee]) && mid.kneeRate[l] > 0)
               u[VAS] -= mG[kKnee] * (mid.knee[l] - Rad(mG[oKnee]));
            u[HAM] += Up(mG[kHam] * tip) * carry;
            u[GLU] += Up(tip) * carry;
            u[HFL] += Up(-tip) * carry;
            if (leaving)
            {
               u[VAS] -= mG[kOther] * nearBy.load[o];
               u[HFL] += mG[dS];
               u[GLU] -= mG[dS];
               u[BFSH] += mG[gBF];
            }
            // The pelvis would drop to the side with no leg under it.
            const double away = -side * rock;
            u[HAB] += mG[gHab] * nearBy.load[l] + Up(away) * carry;
            u[HAD] += Up(-away) * carry;
            // A pull outwards on a planted leg turns the pelvis the other way.
            twist[l] = -side * carry * (mG[twistP] * off + mG[twistD] * (mWantRate - mHeadingRate));
         }
         else
         {
            u[TA] += shin;
            u[HFL] += mG[kLean] * (mLeanAtOff[l] - Rad(mG[trunk])) + mG[gHFL] * Up(nearBy.length[l][HFL] - mG[oHFL])
                      - mG[gHFLHAM] * Up(mid.length[l][HAM] - mG[oHFLHAM]);
            u[HAM] += mG[gHAM] * mid.force[l][HAM];
            u[GLU] += mG[gGLU] * nearBy.force[l][GLU];
            u[RF] += mG[gRF] * Up(-mid.kneeRate[l]);
            const double share = (mTime - mOffAt[l]) / mLastSwing[l];
            if (share < mG[late])
            {
               const double early = 1.0 - share / std::max(mG[late], 1e-3);
               u[HAM] += mG[kLift] * early * (mid.knee[l] > Rad(120) ? 1.0 : 0.0);
               u[BFSH] += (mG[gBF] + Up(mG[riseKnee] * riseLeg[l])) * early;
               u[HFL] += Up(mG[riseHip] * riseLeg[l]) * early;
            }
            else
            {
               const double thigh = q[1] - mLean, shank = thigh + q[3];
               const double reach = std::atan2(kLong[0] * std::sin(thigh) + kLong[1] * std::sin(shank),
                                               kLong[0] * std::cos(thigh) + kLong[1] * std::cos(shank));
               const double want = Rad(mG[pFoot] + mG[vFoot] * (mForward - 1.25) + mG[riseReach] * riseLeg[l]);
               const double pull = mG[hipP] * (want - reach) - mG[hipD] * (w[1] - mLeanRate);
               u[HFL] += Up(pull);
               u[GLU] += Up(-pull);
               u[HAM] += Up(-pull);
            }
            // Sideways it aims all through the swing: further out the faster the body
            // drifts that way and the further it already is from the standing foot.
            const double away = side * (-(mAt[0] - mAnkle[o][0]) * s + (mAt[2] - mAnkle[o][2]) * c);
            const double want = Rad(mG[aOut] + mG[aSpeed] * side * mSide + mG[aAway] * (away - kHipOut));
            const double pull = mG[outP] * (want - (q[0] - side * mRoll)) - mG[outD] * (w[0] - side * mRollRate);
            u[HAB] += Up(pull);
            u[HAD] += Up(-pull);
            twist[l] = kTwistStiff * (Clamp(side * mG[twistLead] * off, -Rad(30), Rad(30)) - q[2]);
         }
         twist[l] = Clamp(twist[l] - kTwistDamp * w[2], -kTwistMost, kTwistMost);
         for (int m = 0; m < kMuscles3; m++)
            u[m] = Clamp(u[m], kRest, 1.0);
      }
   }

   // Torques on the five turns of each leg, along each turn.
   void Body3::Muscles(double torque[2][5])
   {
      double drive[2][kMuscles3], twist[2];
      Reflexes(drive, twist);
      Sense& now = mPast[mTick % (int)mPast.size()];
      double spent = 0.0;
      for (int l = 0; l < 2; l++)
      {
         const double* q = mJoint[l];
         const double* w = mV + 6 + 5 * l;
         double angle[4], arm[4], pull[4] = {};
         Angles(q, angle);
         for (int m = 0; m < kMuscles3; m++)
         {
            const Kind& k = kKind[m];
            Fibre& f = mFibre[l][m];
            f.act += (drive[l][m] - f.act) * (kStep / kSwitch);
            const double whole = Path(k, angle, arm);
            const double stretch = (whole - f.length * k.best - k.slack) / k.slack / kTendon;
            f.force = stretch > 0 ? stretch * stretch : 0.0;
            const double off = std::fabs(f.length - 1.0) / kWidth;
            const double curve = std::exp(-2.995732273553991 * off * off * off);
            const double taut = f.length > 1.0 ? (f.length - 1.0) / kWidth : 0.0;
            const double squash = f.length < 1.0 - kWidth ? (1.0 - kWidth - f.length) / (0.5 * kWidth) : 0.0;
            const double ratio = Clamp((f.force + squash * squash) / std::max(f.act * curve + taut * taut, 1e-4), 0.0, kEccentric);
            double speed;
            if (ratio <= 1.0)
               speed = -k.fastest * (1.0 - ratio) / (1.0 + kCurve * ratio);
            else
            {
               const double g = (kEccentric - ratio) / (kEccentric - 1.0);
               speed = k.fastest * (1.0 - g) / (1.0 + 7.56 * kCurve * g);
            }
            f.length = std::max(0.2, f.length + speed * kStep);
            for (int j = 0; j < 4; j++)
               pull[j] += f.force * k.strongest * arm[j];
            now.force[l][m] = f.force;
            now.length[l][m] = f.length;
            spent += f.act * f.act * k.strongest / kStress * k.best * kDensity;
         }
         now.knee[l] = angle[1];
         now.kneeRate[l] = w[3];
         now.load[l] = mLoad[l];
         torque[l][0] = pull[3];
         torque[l][1] = -pull[0];
         torque[l][2] = twist[l];
         torque[l][3] = pull[1];
         torque[l][4] = -pull[2];
         const double seen[5] = { angle[3], angle[0], q[2], angle[1], angle[2] }, sign[5] = { 1, -1, 1, 1, -1 };
         for (int j = 0; j < 5; j++)
         {
            const int shown = j == 1 ? 0 : j == 3 ? 1 : j == 4 ? 2 : -1;
            if (shown >= 0 && mTime > 1.0)
            {
               mReport.jointMin[shown] = std::min(mReport.jointMin[shown], seen[j] * 180.0 / kPi);
               mReport.jointMax[shown] = std::max(mReport.jointMax[shown], seen[j] * 180.0 / kPi);
            }
            double stop = -kJointDamp * w[j];
            const double under = Rad(kLimit[j][0]) - seen[j], over = seen[j] - Rad(kLimit[j][1]);
            if (under > 0 || over > 0)
            {
               const double push = sign[j] * (under > 0 ? under : -over) * kLimitStiff - kLimitDamp * w[j];
               stop += push;
               mReport.limits += std::fabs(push * w[j]) * kStep;
            }
            torque[l][j] += stop;
         }
      }
      now.lean = mLean, now.leanRate = mLeanRate;
      now.roll = mRoll, now.rollRate = mRollRate;
      mReport.effort += spent * kStep;
   }

   void Body3::Step()
   {
      if (mFallen)
         return;
      if (mTick % kFeelEvery == 0)
         Feel();
      double torque[2][5];
      Muscles(torque);
      Leg leg[2];
      Shape(leg);

      // Unknowns: legs first (5 and 5), then the hips' place and turning, so the
      // two legs never fill in each other's part of the matrix.
      double M[kFree][kFree] = {}, rhs[kFree] = {};
      constexpr int kHip = 10;
      auto bone = [&](int l, int joints, const double middle[3], const double turn[9], double mass, const double inertia[3],
                      const double spin[3], const double angular[3], const double linear[3]) {
         double lin[kFree][3], ang[kFree][3];
         int which[kFree], n = 0;
         for (int j = 0; j < joints; j++)
         {
            double r[3];
            for (int i = 0; i < 3; i++)
               r[i] = middle[i] - leg[l].from[j][i], ang[n][i] = leg[l].axis[j][i];
            Cross(leg[l].axis[j], r, lin[n]);
            which[n++] = 5 * l + j;
         }
         const double r[3] = { middle[0] - mAt[0], middle[1] - mAt[1], middle[2] - mAt[2] };
         for (int k = 0; k < 6; k++)
         {
            const double e[3] = { k % 3 == 0 ? 1.0 : 0.0, k % 3 == 1 ? 1.0 : 0.0, k % 3 == 2 ? 1.0 : 0.0 };
            if (k < 3)
               for (int i = 0; i < 3; i++)
                  lin[n][i] = e[i], ang[n][i] = 0;
            else
            {
               Cross(e, r, lin[n]);
               for (int i = 0; i < 3; i++)
                  ang[n][i] = e[i];
            }
            which[n++] = kHip + k;
         }
         double I[3][3];
         for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++)
               I[i][j] = turn[3 * i] * inertia[0] * turn[3 * j] + turn[3 * i + 1] * inertia[1] * turn[3 * j + 1] + turn[3 * i + 2] * inertia[2] * turn[3 * j + 2];
         double Iw[3], Ia[3], gyro[3];
         for (int i = 0; i < 3; i++)
            Iw[i] = Dot(I[i], spin), Ia[i] = Dot(I[i], angular);
         Cross(spin, Iw, gyro);
         const double f[3] = { -mass * linear[0], -mass * (linear[1] + kGravity), -mass * linear[2] };
         const double t[3] = { -Ia[0] - gyro[0], -Ia[1] - gyro[1], -Ia[2] - gyro[2] };
         for (int a = 0; a < n; a++)
         {
            rhs[which[a]] += Dot(lin[a], f) + Dot(ang[a], t);
            const double Ij[3] = { Dot(I[0], ang[a]), Dot(I[1], ang[a]), Dot(I[2], ang[a]) };
            for (int b = 0; b <= a; b++)
               M[which[a]][which[b]] += mass * Dot(lin[a], lin[b]) + Dot(Ij, ang[b]);
         }
      };

      const double* spin0 = mV + 3;
      {
         double r[3], middle[3], t[3], linear[3];
         const double none[3] = {};
         Place(mRot, 0, kTrunkCom, 0, r);
         for (int i = 0; i < 3; i++)
            middle[i] = mAt[i] + r[i];
         Cross(spin0, r, t);
         Cross(spin0, t, linear);
         bone(0, 0, middle, mRot, kTrunkMass, kTrunkTurn, spin0, none, linear);
         if (mPush.at >= 0 && mTime >= mPush.at && mTime < mPush.at + mPush.lasts)
         {
            const double c = std::cos(mHeading), s = std::sin(mHeading);
            const double f[3] = { mPush.forward * c - mPush.side * s, 0, mPush.forward * s + mPush.side * c };
            double about[3];
            Cross(r, f, about);
            for (int i = 0; i < 3; i++)
               rhs[kHip + i] += f[i], rhs[kHip + 3 + i] += about[i];
         }
         constexpr double kFelt = 0.02;       // seconds a bump is spread over
         for (int i = 0; i < 3; i++)
         {
            rhs[kHip + i] += mOwed[i] / kFelt;
            mOwed[i] -= mOwed[i] * std::min(1.0, kStep / kFelt);
         }
      }
      for (int l = 0; l < 2; l++)
      {
         const Leg& g = leg[l];
         const double* w = mV + 6 + 5 * l;
         double spin[3] = { spin0[0], spin0[1], spin0[2] }, angular[3] = {}, linear[3], speed[3];
         auto swing = [&](const double r[3], double acc[3], double vel[3]) {
            double t[3], u[3], v[3];
            Cross(angular, r, t);
            Cross(spin, r, u);
            Cross(spin, u, v);
            for (int i = 0; i < 3; i++)
               acc[i] += t[i] + v[i], vel[i] += u[i];
         };
         auto joint = [&](int j) {
            double t[3];
            Cross(spin, g.axis[j], t);
            for (int i = 0; i < 3; i++)
               angular[i] += t[i] * w[j], spin[i] += g.axis[j][i] * w[j];
            rhs[5 * l + j] += torque[l][j];
         };
         auto carry = [&](const double from[3], const double to[3]) {
            const double r[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
            swing(r, linear, speed);
         };
         for (int i = 0; i < 3; i++)
            linear[i] = 0, speed[i] = mV[i];
         carry(mAt, g.from[0]);
         joint(0), joint(1), joint(2);
         auto weigh = [&](int b, const double from[3], double x, double y) {
            double r[3], middle[3], acc[3] = { linear[0], linear[1], linear[2] }, vel[3] = {};
            Place(g.turn[b], x, y, 0, r);
            for (int i = 0; i < 3; i++)
               middle[i] = from[i] + r[i];
            swing(r, acc, vel);
            bone(l, 3 + b, middle, g.turn[b], kMass[b], kTurn[b], spin, angular, acc);
         };
         weigh(0, g.from[0], 0, -kCom[0]);
         carry(g.from[0], g.knee);
         joint(3);
         weigh(1, g.knee, 0, -kCom[1]);
         carry(g.knee, g.ankle);
         joint(4);
         weigh(2, g.ankle, kFootCom, 0);

         // The joint under the ankle gives way sideways, so the sole lies on ground that tilts across it.
         double give = 0.0;
         if (mGround.field)
         {
            const double* t = g.turn[2];
            const double flat = std::hypot(t[2], t[8]), cx = t[2] / flat, cz = t[8] / flat, w = kSoleAt[3][1];
            const double x = g.ankle[0] + 0.05 * t[0], z = g.ankle[2] + 0.05 * t[6];
            const double tilt = std::atan((mGround.Height(x + w * cx, z + w * cz) - mGround.Height(x - w * cx, z - w * cz)) / (2.0 * w));
            give = std::tan(Clamp(tilt - std::atan2(t[5], flat), -kSubtalar, kSubtalar));
         }
         mLoad[l] = 0.0;
         for (int e = 0; e < kPoints; e++)
         {
            double r[3], p[3], v[3] = { speed[0], speed[1], speed[2] }, none[3] = {};
            Place(g.turn[2], kSoleAt[e][0], -kSole + give * kSoleAt[e][1], kSoleAt[e][1], r);
            for (int i = 0; i < 3; i++)
               p[i] = g.ankle[i] + r[i];
            Contact& touch = mContact[l][e];
            double deep = mGround.Height(p[0], p[2]) - p[1];
            if (deep <= 0.0)
            {
               touch.on = false;
               continue;
            }
            swing(r, none, v);
            double normal[3] = { 0, 1, 0 };
            bool wall = false;
            if (mGround.field)
            {
               constexpr double e = 0.5 * Field::kCell;
               const double gx = (mGround.Height(p[0] + e, p[2]) - mGround.Height(p[0] - e, p[2])) / (2.0 * e);
               const double gz = (mGround.Height(p[0], p[2] + e) - mGround.Height(p[0], p[2] - e)) / (2.0 * e);
               // Deep at first touch: it came in through a side, and goes back out the nearest way.
               double out = kSideways;
               if (!touch.on && deep > kTrip)
                  for (int k = 0; k < 8; k++)
                  {
                     const double dx = std::cos(k * kPi / 4), dz = std::sin(k * kPi / 4);
                     for (double d = 0.25 * Field::kCell; d < out; d += 0.25 * Field::kCell)
                        if (mGround.Height(p[0] + d * dx, p[2] + d * dz) <= p[1])
                        {
                           out = d, wall = true;
                           normal[0] = dx, normal[1] = 0, normal[2] = dz;
                           break;
                        }
                  }
               if (wall)
                  deep = out;
               else
               {
                  const double one = 1.0 / std::sqrt(1.0 + gx * gx + gz * gz);
                  normal[0] = -gx * one, normal[1] = one, normal[2] = -gz * one;
                  deep = std::min(deep * one, kTrip);
               }
            }
            else if (mGround.steps > 0 && !touch.on && deep > kTrip)
            {
               wall = true;
               deep = p[0] - (mGround.from + std::floor((p[0] - mGround.from) / mGround.stepRun) * mGround.stepRun);
               normal[0] = -1, normal[1] = 0;
            }
            else if (const double tilt = mGround.Slope(p[0]); tilt != 0.0)
            {
               const double one = 1.0 / std::sqrt(1.0 + tilt * tilt);
               normal[0] = -tilt * one, normal[1] = one;
               deep *= one;
            }
            auto add = [&](const double dir[3], double force, double drag) {
               double J[kFree] = {}, about[3];
               for (int j = 0; j < 5; j++)
               {
                  const double q[3] = { p[0] - g.from[j][0], p[1] - g.from[j][1], p[2] - g.from[j][2] };
                  Cross(q, dir, about);
                  J[5 * l + j] = Dot(g.axis[j], about);
               }
               const double q[3] = { p[0] - mAt[0], p[1] - mAt[1], p[2] - mAt[2] };
               Cross(q, dir, about);
               for (int i = 0; i < 3; i++)
                  J[kHip + i] = dir[i], J[kHip + 3 + i] = about[i];
               const double h = drag * kStep;
               for (int a = 0; a < kFree; a++)
               {
                  if (J[a] == 0.0)
                     continue;
                  rhs[a] += J[a] * force;
                  for (int b = 0; b <= a; b++)
                     M[a][b] += h * J[a] * J[b];
               }
            };
            const double drag = kGroundDamp * std::min(1.0, deep / kSoft) + kStep * kGroundStiff;
            const double force = kGroundStiff * deep - drag * Dot(v, normal);
            if (force <= 0.0)
               continue;
            add(normal, force, drag);
            if (wall)
               continue;
            mLoad[l] += force / kWeight;
            if (!touch.on)
            {
               touch.on = true;
               for (int i = 0; i < 3; i++)
                  touch.anchor[i] = p[i];
            }
            double across[2][3] = { { normal[1], -normal[0], 0 }, { 0, 0, 1 } };
            if (normal[2] != 0.0)
            {
               const double one = 1.0 / std::hypot(normal[0], normal[1]);
               across[0][0] *= one, across[0][1] *= one;
               Cross(across[0], normal, across[1]);
            }
            const double hold = kGripDamp + kStep * kGripStiff;
            double grip[2], slip[2];
            for (int k = 0; k < 2; k++)
            {
               const double d[3] = { p[0] - touch.anchor[0], p[1] - touch.anchor[1], p[2] - touch.anchor[2] };
               slip[k] = Dot(v, across[k]);
               grip[k] = -kGripStiff * Dot(d, across[k]) - hold * slip[k];
            }
            const double size = std::hypot(grip[0], grip[1]), most = kGrip * force;
            const bool slides = size > most;
            for (int k = 0; k < 2; k++)
               add(across[k], slides ? grip[k] * most / size : grip[k], slides ? 0.0 : hold);
            if (slides)
            {
               for (int i = 0; i < 3; i++)
                  touch.anchor[i] = p[i] + (grip[0] * across[0][i] + grip[1] * across[1][i]) * most / size / kGripStiff;
               if (mTime > 1.0)
                  mReport.slide += 0.5 * std::hypot(slip[0], slip[1]) * kStep;
            }
         }
      }

      // Cholesky in place, the lower half only; the block between the legs stays empty.
      for (int j = 0; j < kFree; j++)
      {
         const int first = j < 5 ? 0 : j < kHip ? 5 : 0;
         double d = M[j][j];
         for (int k = first; k < j; k++)
            d -= M[j][k] * M[j][k];
         d = std::sqrt(d);
         M[j][j] = d;
         for (int i = j + 1; i < kFree; i++)
         {
            if (j < 5 && i >= 5 && i < kHip)
               continue;
            double v = M[i][j];
            for (int k = first; k < j; k++)
               v -= M[i][k] * M[j][k];
            M[i][j] = v / d;
         }
      }
      for (int i = 0; i < kFree; i++)
      {
         for (int k = 0; k < i; k++)
            rhs[i] -= M[i][k] * rhs[k];
         rhs[i] /= M[i][i];
      }
      for (int i = kFree - 1; i >= 0; i--)
      {
         for (int k = i + 1; k < kFree; k++)
            rhs[i] -= M[k][i] * rhs[k];
         rhs[i] /= M[i][i];
      }
      for (int i = 0; i < 6; i++)
         mV[i] += rhs[kHip + i] * kStep;
      for (int i = 0; i < 10; i++)
         mV[6 + i] += rhs[i] * kStep;
      const double was[2] = { mAt[0], mAt[2] };
      for (int i = 0; i < 3; i++)
         mAt[i] += mV[i] * kStep;
      {
         const double h = 0.5 * kStep, x = mV[3] * h, y = mV[4] * h, z = mV[5] * h, *q = mTurned;
         double n[4] = { q[0] - x * q[1] - y * q[2] - z * q[3], q[1] + x * q[0] + y * q[3] - z * q[2],
                         q[2] + y * q[0] + z * q[1] - x * q[3], q[3] + z * q[0] + x * q[2] - y * q[1] };
         const double one = 1.0 / std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2] + n[3] * n[3]);
         for (int i = 0; i < 4; i++)
            mTurned[i] = n[i] * one;
         FromQuat(mTurned, mRot);
      }
      for (int l = 0; l < 2; l++)
         for (int j = 0; j < 5; j++)
            mJoint[l][j] += mV[6 + 5 * l + j] * kStep;

      mTick++;
      mTime = mTick * kStep;
      Lean();
      const double wc = std::cos(mWant), ws = std::sin(mWant), dx = mAt[0] - was[0], dz = mAt[2] - was[1];
      mAlong += dx * wc + dz * ws;
      mAcross += -dx * ws + dz * wc;
      for (int l = 0; l < 2; l++)
      {
         const bool down = mLoad[l] > 0.0;
         for (int i = 0; i < 3; i++)
            mAnkle[l][i] = leg[l].ankle[i];
         if (down && !mDown[l] && mTime - mOffAt[l] > kShortest)
         {
            mLastSwing[l] = mTime - mOffAt[l];
            mLandAt[l] = mTime;
            const double foot = mAlong + (mAnkle[l][0] - mAt[0]) * wc + (mAnkle[l][2] - mAt[2]) * ws;
            if (mTime > 1.0)
            {
               mReport.steps++;
               mStepSum[l] += foot - mLastFoot;
               mStepCount[l]++;
            }
            mLastFoot = foot;
         }
         if (!down && mDown[l])
         {
            mOffAt[l] = mTime;
            mLeanAtOff[l] = mLean;
         }
         mDown[l] = down;
      }
      std::uint64_t bits;
      const double mark = mAt[0] + mAt[1] * 3.0 + mAt[2] * 5.0 + mV[7] * 7.0;
      std::memcpy(&bits, &mark, sizeof bits);
      mReport.print = (mReport.print ^ bits) * 1099511628211ull;

      if (mTime <= 1.0)
         mStartAlong = mAlong;
      mLeanSum += mLean, mLeanSq += mLean * mLean, mRollSq += mRoll * mRoll;
      mAsideSum += std::fabs(mAcross);
      mFacingSum += std::fabs(Wrap(mWant - mHeading));
      if (!(mAt[1] - mGround.Height(mAt[0], mAt[2]) > kLowest) || std::fabs(mLean) > Rad(60) || std::fabs(mRoll) > Rad(50) || !(std::fabs(mForward) < 20.0))
         mFallen = true;
   }

   Pose3 Body3::Now() const
   {
      Leg leg[2];
      Shape(leg);
      Pose3 p;
      p.hips = { mAt[0], mAt[1], mAt[2] };
      std::copy(mRot, mRot + 9, p.turn);
      for (int l = 0; l < 2; l++)
      {
         double toe[3];
         Place(leg[l].turn[2], kSoleAt[2][0], 0, 0, toe);
         p.hip[l] = { leg[l].from[0][0], leg[l].from[0][1], leg[l].from[0][2] };
         p.knee[l] = { leg[l].knee[0], leg[l].knee[1], leg[l].knee[2] };
         p.ankle[l] = { leg[l].ankle[0], leg[l].ankle[1], leg[l].ankle[2] };
         p.toe[l] = { leg[l].ankle[0] + toe[0], leg[l].ankle[1] + toe[1], leg[l].ankle[2] + toe[2] };
         std::copy(mJoint[l], mJoint[l] + 5, p.joint[l]);
         for (int b = 0; b < 3; b++)
            std::copy(leg[l].turn[b], leg[l].turn[b] + 9, p.bone[l][b]);
         for (int m = 0; m < kMuscles3; m++)
            p.active[l][m] = mFibre[l][m].act;
         p.down[l] = mDown[l];
      }
      p.heading = mHeading;
      return p;
   }

   void Body3::Finish()
   {
      Report3& r = mReport;
      r.lasted = mTime;
      r.fell = mFallen;
      r.distance = mAlong;
      const double span = mTime - 1.0;
      r.speed = span > 0.0 ? (mAlong - mStartAlong) / span : 0.0;
      if (mTick > 0)
      {
         r.sway = std::sqrt(std::max(0.0, mLeanSq / mTick - (mLeanSum / mTick) * (mLeanSum / mTick))) * 180.0 / kPi;
         r.roll = std::sqrt(mRollSq / mTick) * 180.0 / kPi;
         r.aside = mAsideSum / mTick;
         r.facing = mFacingSum / mTick;
         r.lean = mLeanSum / mTick * 180.0 / kPi;
      }
      r.heading = mHeading;
      if (mStepCount[0] > 0 && mStepCount[1] > 0)
      {
         const double a = mStepSum[0] / mStepCount[0], b = mStepSum[1] / mStepCount[1];
         r.uneven = std::fabs(a - b) / std::max(0.05, 0.5 * std::fabs(a + b));
      }
   }

   Report3 Run3(const Skill3& skill, const Ground& ground, double seconds, const Push3& push, const Turn& turn)
   {
      Body3 body(skill, ground, push, turn);
      for (int i = 0, n = (int)(seconds / kStep); i < n && !body.Fallen(); i++)
         body.Step();
      return body.Result();
   }
}
