#include "Walker.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Walker
{
   namespace
   {
      constexpr double kPi = 3.14159265358979323846;
      constexpr double Rad(double d) { return d * kPi / 180.0; }

      // An adult of 80 kg and 1.8 m.
      constexpr double kTrunkMass = 53.5, kTrunkCom = 0.35, kTrunkTurn = 3.0;
      constexpr double kMass[3] = { 8.5, 3.5, 1.25 }, kTurn[3] = { 0.15, 0.05, 0.005 };
      constexpr double kLong[2] = { 0.5, 0.5 }, kCom[2] = { 0.2, 0.2 };   // from the joint above
      constexpr double kFootCom = 0.03, kHeel = -0.05, kBall = 0.15, kSole = 0.06;
      constexpr double kWeight = (kTrunkMass + 2 * (kMass[0] + kMass[1] + kMass[2])) * kGravity;

      constexpr double kGroundStiff = 81500.0, kGroundDamp = 1500.0, kGrip = 0.9;
      constexpr double kGripStiff = 40000.0, kGripDamp = 600.0;
      constexpr double kSoft = 0.002;                 // metres over which the floor's damping comes in
      constexpr double kTrip = 0.03;                  // deeper than this at first touch is a riser, not a tread
      constexpr double kShortest = 0.12;              // seconds a foot must be off for its landing to count
      constexpr double kLowest = 0.68;                // hip height under which it has fallen
      constexpr double kLimit[3][2] = { { 60, 230 }, { 45, 176 }, { 70, 132 } };   // hip, knee, ankle, degrees
      constexpr double kLimitStiff = 150.0, kLimitDamp = 3.0, kJointDamp = 0.3;

      struct Kind
      {
         const char* name;
         double strongest, fastest, best, slack;     // N, best lengths per second, m, m
         // Where it pulls: arm in m, the angle of the longest arm (0: constant arm),
         // the angle its length is measured from, fibre angle factor; hip, knee, ankle.
         double arm[3], top[3], ref[3], pennate;
         int delay;                                   // steps to the spine and back
      };
      constexpr int kFar = 40, kMid = 20, kNear = 10;
      // Arms are positive where the pull opens the joint (extends hip and knee, points the toe).
      const Kind kKind[kMuscles] = {
         { "SOL", 4000, 6, 0.04, 0.26, { 0, 0, 0.05 }, { 0, 0, 110 }, { 0, 0, 80 }, 0.5, kFar },
         { "TA", 800, 12, 0.06, 0.24, { 0, 0, -0.04 }, { 0, 0, 80 }, { 0, 0, 110 }, 0.7, kFar },
         { "GAS", 1500, 12, 0.05, 0.40, { 0, -0.05, 0.05 }, { 0, 140, 110 }, { 0, 165, 80 }, 0.7, kFar },
         { "VAS", 6000, 12, 0.08, 0.23, { 0, 0.06, 0 }, { 0, 165, 0 }, { 0, 125, 0 }, 0.7, kMid },
         { "HAM", 3000, 12, 0.10, 0.31, { 0.08, -0.05, 0 }, { 0, 180, 0 }, { 155, 180, 0 }, 0.7, kMid },
         { "GLU", 1500, 12, 0.11, 0.13, { 0.10, 0, 0 }, { 0, 0, 0 }, { 150, 0, 0 }, 0.5, kNear },
         { "HFL", 2000, 12, 0.11, 0.10, { -0.10, 0, 0 }, { 0, 0, 0 }, { 180, 0, 0 }, 0.5, kNear },
      };
      constexpr double kWidth = 0.56, kEccentric = 1.5, kCurve = 5.0, kTendon = 0.04, kSwitch = 0.01;
      constexpr double kAhead = 0.7, kFeelTime = 0.25; // metres seen ahead, seconds to settle into other ground
      constexpr int kFeelEvery = 20;                  // steps
      constexpr double kRest = 0.01;                  // a muscle is never fully off
      constexpr double kDensity = 1060.0, kStress = 250000.0;   // kg/m3, N/m2

      const GainInfo kInfo[kGains] = {
         { "sol", 1.2, 0, 4 }, { "gas", 1.1, 0, 4 }, { "vas", 1.15, 0, 4 }, { "ham", 0.65, 0, 3 }, { "glu", 0.4, 0, 3 },
         { "ta", 1.1, 0, 5 }, { "ta from", 0.71, 0.3, 1.2 }, { "ta by sol", 0.3, 0, 2 },
         { "hfl", 0.35, 0, 3 }, { "hfl from", 0.6, 0.2, 1.2 }, { "hfl by ham", 4.0, 0, 12 }, { "ham from", 0.85, 0.5, 1.4 },
         { "lean swing", 1.15, 0, 5 },
         { "knee", 2.0, 0, 8 }, { "knee from", 170, 140, 178 },
         { "trunk p", 1.91, 0, 8 }, { "trunk d", 0.2, 0, 1.5 }, { "trunk lean", 6.0, -5, 20 }, { "trunk ham", 0.68, 0, 2 },
         { "hand over", 0.25, 0, 1 }, { "other leg", 1.2, 0, 3 },
         { "aim", 20.0, 0, 45 }, { "aim speed", 8.0, 0, 40 }, { "hip p", 0.5, 0, 6 }, { "hip d", 0.05, 0, 1 },
         { "aim late", 0.45, 0, 1 },
         { "knee lift", 0.1, 0, 1 },
         { "thigh 0", 22, -30, 45 }, { "shank 0", 8, -50, 40 }, { "thigh other 0", -8, -40, 45 }, { "shank other 0", -38, -90, 20 },
         { "speed 0", 1.3, 0.5, 2 },
      };

      double Clamp(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
      double Up(double v) { return v > 0 ? v : 0; }

      // Tendon and fibre length for the joint angles; the arm of each joint now.
      double Path(const Kind& k, const double angle[3], double arm[3])
      {
         double length = k.slack + k.best;
         for (int j = 0; j < 3; j++)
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

      double TendonForce(double stretch)
      {
         const double e = stretch / kTendon;
         return e > 0 ? e * e : 0.0;
      }
   }

   const char* MuscleName(int m) { return kKind[m].name; }
   const GainInfo& Info(int gain) { return kInfo[gain]; }
   Gains StartGains()
   {
      Gains g;
      for (int i = 0; i < kGains; i++)
         g[i] = kInfo[i].start;
      return g;
   }

   const char* FootingName(int f)
   {
      const char* names[kFootings] = { "flat", "up", "down", "stairs" };
      return names[f];
   }
   Skill Everywhere(const Gains& gains)
   {
      Skill s;
      s.on.fill(gains);
      return s;
   }

   const Skill& Person()
   {
      static const Skill kPerson = {{{
#include "core/WalkerSkill.gen.h"
      }}};
      return kPerson;
   }

   double Ground::Height(double x) const
   {
      if (x <= from)
         return 0.0;
      if (steps > 0)
         return stepRise * std::min(steps, 1 + (int)((x - from) / stepRun));
      return slope * (x - from);
   }

   double Field::Height(double x, double z) const
   {
      const double u = Clamp((x - x0) / kCell, 0.0, kSide - 1.001), v = Clamp((z - z0) / kCell, 0.0, kSide - 1.001);
      const int i = (int)u, j = (int)v;
      const double s = u - i, t = v - j;
      const float* at = h.data() + j * kSide + i;
      return (1 - t) * ((1 - s) * at[0] + s * at[1]) + t * ((1 - s) * at[kSide] + s * at[kSide + 1]);
   }

   std::shared_ptr<const Field> Field::Cut(const std::vector<float>& tris, double x, double z, double feet)
   {
      constexpr double kStepUp = 0.55;           // what it could climb onto right here; further off, a metre up for each metre away
      constexpr float kEmpty = -1e9f;
      auto f = std::make_shared<Field>();
      f->x0 = x - 0.5 * kCell * (kSide - 1), f->z0 = z - 0.5 * kCell * (kSide - 1);
      f->h.assign((size_t)kSide * kSide, kEmpty);
      for (size_t k = 0; k + 8 < tris.size(); k += 9)
      {
         const float* p = &tris[k];
         const double ax = (p[0] - f->x0) / kCell, az = (p[2] - f->z0) / kCell, bx = (p[3] - f->x0) / kCell, bz = (p[5] - f->z0) / kCell,
                      cx = (p[6] - f->x0) / kCell, cz = (p[8] - f->z0) / kCell;
         const double lowX = std::min({ ax, bx, cx }), highX = std::max({ ax, bx, cx }), lowZ = std::min({ az, bz, cz }), highZ = std::max({ az, bz, cz });
         if (!(highX >= 0.0 && highZ >= 0.0 && lowX <= kSide - 1 && lowZ <= kSide - 1))
            continue;
         const double area = (bx - ax) * (cz - az) - (cx - ax) * (bz - az);
         if (std::fabs(area) < 1e-9)
            continue;                            // seen edge on from above
         for (int j = std::max(0, (int)std::ceil(lowZ)); j <= std::min(kSide - 1, (int)std::floor(highZ)); j++)
            for (int i = std::max(0, (int)std::ceil(lowX)); i <= std::min(kSide - 1, (int)std::floor(highX)); i++)
            {
               const double b = ((i - ax) * (cz - az) - (cx - ax) * (j - az)) / area, c = ((bx - ax) * (j - az) - (i - ax) * (bz - az)) / area;
               if (b < -1e-6 || c < -1e-6 || b + c > 1.0 + 1e-6)
                  continue;
               const double y = p[1] + b * (p[4] - p[1]) + c * (p[7] - p[1]);
               const double away = std::hypot(f->x0 + i * kCell - x, f->z0 + j * kCell - z);
               float& top = f->h[(size_t)j * kSide + i];
               if (y <= feet + kStepUp + away && y > top)
                  top = (float)y;
            }
      }
      for (float& y : f->h)
         y = std::max(y, (float)(feet + kNothing));
      return f;
   }

   double Ground::Rise(double x) const
   {
      if (steps <= 0 || x + kAhead < from || x > from + (steps - 1) * stepRun)
         return 0.0;
      return std::fabs(stepRise);
   }
   double Ground::Slope(double x) const { return steps > 0 || x <= from ? 0.0 : slope; }

   Body::Body(const Skill& skill, const Ground& ground, const Push& push) : mSkill(skill), mG(skill.on[kFlat]), mGround(ground), mPush(push)
   {
      mQ[2] = Rad(mG[trunk]);
      const double start[2][2] = { { mG[s0Thigh], mG[s0Shank] }, { mG[s0OtherThigh], mG[s0OtherShank] } };
      double low = 1e9;
      for (int l = 0; l < 2; l++)
      {
         double* a = mQ + 3 + 3 * l;
         a[kThigh] = Rad(start[l][0]);
         a[kShank] = std::min(Rad(start[l][1]), a[kThigh] - Rad(5));
         a[kFoot] = a[kShank] + Rad(90);
         const double ankle = -kLong[0] * std::cos(a[0]) - kLong[1] * std::cos(a[1]);
         for (double along : { kHeel, kBall })
            low = std::min(low, ankle - along * std::cos(a[2]) - kSole * std::sin(a[2]));
      }
      mQ[1] = -low;
      mV[0] = mG[s0Speed];
      for (int l = 0; l < 2; l++)
      {
         double angle[3], rate[3], arm[3];
         Angles(l, angle, rate);
         for (int m = 0; m < kMuscles; m++)
         {
            const Kind& k = kKind[m];
            mFibre[l][m].length = Clamp((Path(k, angle, arm) - k.slack) / k.best, 0.5, 1.5);
         }
      }
      mPast.assign(kFar + 1, Sense{});
      for (Sense& s : mPast)
      {
         s.lean = mQ[2];
         for (int l = 0; l < 2; l++)
            for (int m = 0; m < kMuscles; m++)
               s.length[l][m] = mFibre[l][m].length;
      }
      for (int j = 0; j < 3; j++)
         mReport.jointMin[j] = 1e9, mReport.jointMax[j] = -1e9;
      mReport.print = 1469598103934665603ull;
   }

   // Hip, knee and ankle as an anatomist counts them: 180 is straight for hip and knee, 90 a flat foot.
   void Body::Angles(int leg, double angle[3], double rate[3]) const
   {
      const double* a = mQ + 3 + 3 * leg;
      const double* w = mV + 3 + 3 * leg;
      angle[0] = kPi - a[0] - mQ[2];
      angle[1] = kPi - a[0] + a[1];
      angle[2] = kPi - a[2] + a[1];
      rate[0] = -w[0] - mV[2];
      rate[1] = -w[0] + w[1];
      rate[2] = -w[2] + w[1];
   }

   void Body::Feel()
   {
      double want[kFootings] = {};
      want[kStairs] = Clamp(mGround.Rise(mQ[0]) / kStair, 0.0, 1.0);
      const double slope = mGround.steps > 0 ? 0.0 : (mGround.Height(mQ[0] + kAhead) - mGround.Height(mQ[0])) / kAhead;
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
      for (int i = 0; i < kGains; i++)
      {
         mG[i] = 0.0;
         for (int f = 0; f < kFootings; f++)
            mG[i] += mFelt[f] * mSkill.on[f][i];
      }
   }

   const Body::Sense& Body::Ago(int steps) const
   {
      const int n = (int)mPast.size();
      return mPast[((mTick - steps) % n + n) % n];
   }

   void Body::Reflexes(double drive[2][kMuscles])
   {
      const Sense &nearBy = Ago(kNear), &mid = Ago(kMid), &farOff = Ago(kFar);
      for (int l = 0; l < 2; l++)
      {
         const int o = 1 - l;
         double* u = drive[l];
         const double tip = mG[kP] * (nearBy.lean - Rad(mG[trunk])) + mG[kD] * nearBy.leanRate;
         for (int m = 0; m < kMuscles; m++)
            u[m] = kRest;
         const double shin = mG[gTA] * Up(farOff.length[l][TA] - mG[oTA]);
         if (nearBy.load[l] > 0.0)
         {
            const double carry = std::min(1.0, mG[kOther] * nearBy.load[l]);
            const bool leaving = nearBy.load[o] > 0.0 && mLandAt[o] > mLandAt[l];   // the other foot has taken over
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
            }
         }
         else
         {
            u[TA] += shin;
            u[HFL] += mG[kLean] * (mLeanAtOff[l] - Rad(mG[trunk])) + mG[gHFL] * Up(nearBy.length[l][HFL] - mG[oHFL])
                      - mG[gHFLHAM] * Up(mid.length[l][HAM] - mG[oHFLHAM]);
            u[HAM] += mG[gHAM] * mid.force[l][HAM];
            u[GLU] += mG[gGLU] * nearBy.force[l][GLU];
            const double share = (mTime - mOffAt[l]) / mLastSwing[l];
            if (share < mG[late])
               u[HAM] += mG[kLift] * (1.0 - share / std::max(mG[late], 1e-3)) * (mid.knee[l] > Rad(120) ? 1.0 : 0.0);
            else
            {
               // Later in the swing the leg heads for a spot set by how fast the body travels.
               const double* a = mQ + 3 + 3 * l;
               const double reach = std::atan2(kLong[0] * std::sin(a[0]) + kLong[1] * std::sin(a[1]),
                                               kLong[0] * std::cos(a[0]) + kLong[1] * std::cos(a[1]));
               const double want = Rad(mG[pFoot] + mG[vFoot] * (mV[0] - 1.25));
               const double pull = mG[hipP] * (want - reach) - mG[hipD] * mV[3 + 3 * l];
               u[HFL] += Up(pull);
               u[GLU] += Up(-pull);
               u[HAM] += Up(-pull);
            }
         }
         for (int m = 0; m < kMuscles; m++)
            u[m] = Clamp(u[m], kRest, 1.0);
      }
   }

   void Body::Muscles(double torque[2][3])
   {
      double drive[2][kMuscles];
      Reflexes(drive);
      Sense& now = mPast[mTick % (int)mPast.size()];
      double spent = 0.0;
      for (int l = 0; l < 2; l++)
      {
         double angle[3], rate[3], arm[3];
         Angles(l, angle, rate);
         torque[l][0] = torque[l][1] = torque[l][2] = 0.0;
         for (int m = 0; m < kMuscles; m++)
         {
            const Kind& k = kKind[m];
            Fibre& f = mFibre[l][m];
            f.act += (drive[l][m] - f.act) * (kStep / kSwitch);
            const double whole = Path(k, angle, arm);
            const double tendon = (whole - f.length * k.best - k.slack) / k.slack;
            f.force = TendonForce(tendon);
            // What speed must the fibre have to carry exactly what the tendon pulls?
            const double off = std::fabs(f.length - 1.0) / kWidth;
            const double curve = std::exp(std::log(0.05) * off * off * off);
            const double taut = f.length > 1.0 ? (f.length - 1.0) / kWidth : 0.0;
            const double squash = f.length < 1.0 - kWidth ? (1.0 - kWidth - f.length) / (0.5 * kWidth) : 0.0;
            const double can = f.act * curve + taut * taut;
            const double ratio = Clamp((f.force + squash * squash) / std::max(can, 1e-4), 0.0, kEccentric);
            double speed;
            if (ratio <= 1.0)
               speed = -k.fastest * (1.0 - ratio) / (1.0 + kCurve * ratio);
            else
            {
               const double g = (kEccentric - ratio) / (kEccentric - 1.0);
               speed = k.fastest * (1.0 - g) / (1.0 + 7.56 * kCurve * g);
            }
            f.length = std::max(0.2, f.length + speed * kStep);
            for (int j = 0; j < 3; j++)
               torque[l][j] += f.force * k.strongest * arm[j];
            now.force[l][m] = f.force;
            now.length[l][m] = f.length;
            spent += f.act * f.act * k.strongest / kStress * k.best * kDensity;
         }
         now.knee[l] = angle[1];
         now.kneeRate[l] = rate[1];
         now.load[l] = mLoad[l];
         for (int j = 0; j < 3; j++)
         {
            const double deg = angle[j] * 180.0 / kPi;
            if (mTime > 1.0)
            {
               mReport.jointMin[j] = std::min(mReport.jointMin[j], deg);
               mReport.jointMax[j] = std::max(mReport.jointMax[j], deg);
            }
            double stop = -kJointDamp * rate[j];
            const double under = Rad(kLimit[j][0]) - angle[j], over = angle[j] - Rad(kLimit[j][1]);
            if (under > 0 || over > 0)
            {
               const double push = (under > 0 ? under : -over) * kLimitStiff - kLimitDamp * rate[j];
               stop += push;
               mReport.limits += std::fabs(push * rate[j]) * kStep;
            }
            torque[l][j] += stop;
         }
      }
      now.lean = mQ[2];
      now.leanRate = mV[2];
      mReport.effort += spent * kStep;
   }

   void Body::Step()
   {
      if (mFallen)
         return;
      if (mTick % kFeelEvery == 0)
         Feel();
      double torque[2][3];
      Muscles(torque);

      // One 3x3 block a leg, one number for the trunk, joined only through the
      // hip's x and y: solved from the legs inward.
      double base[2][2] = {}, push[2] = {};
      const double total = kWeight / kGravity;
      base[0][0] = base[1][1] = total;
      push[1] = -kWeight;

      double cross[2][3][2], block[2][3][3], rhs[2][3];
      for (int l = 0; l < 2; l++)
      {
         const double* a = mQ + 3 + 3 * l;
         const double* w = mV + 3 + 3 * l;
         const double u[3][2] = { { std::sin(a[0]), -std::cos(a[0]) }, { std::sin(a[1]), -std::cos(a[1]) }, { std::sin(a[2]), -std::cos(a[2]) } };
         const double d[3][2] = { { std::cos(a[0]), std::sin(a[0]) }, { std::cos(a[1]), std::sin(a[1]) }, { std::cos(a[2]), std::sin(a[2]) } };
         // Reach of each angle to each bone's middle.
         const double c[3][3] = { { kCom[0], 0, 0 }, { kLong[0], kCom[1], 0 }, { kLong[0], kLong[1], kFootCom } };
         for (int i = 0; i < 3; i++)
         {
            rhs[l][i] = 0;
            cross[l][i][0] = cross[l][i][1] = 0;
            for (int j = 0; j < 3; j++)
               block[l][i][j] = i == j ? kTurn[i] : 0.0;
         }
         for (int b = 0; b < 3; b++)
         {
            double ax = 0, ay = 0;             // what the bone's middle does if nothing accelerates
            for (int i = 0; i <= b; i++)
               ax -= c[b][i] * u[i][0] * w[i] * w[i], ay -= c[b][i] * u[i][1] * w[i] * w[i];
            push[0] -= kMass[b] * ax;
            push[1] -= kMass[b] * ay;
            for (int i = 0; i <= b; i++)
            {
               const double mx = kMass[b] * c[b][i] * d[i][0], my = kMass[b] * c[b][i] * d[i][1];
               cross[l][i][0] += mx;
               cross[l][i][1] += my;
               rhs[l][i] -= mx * ax + my * (ay + kGravity);
               for (int j = 0; j <= b; j++)
                  block[l][i][j] += mx * c[b][j] * d[j][0] + my * c[b][j] * d[j][1];
            }
         }
         // Torques: positive opens the joint.
         rhs[l][kThigh] += -torque[l][0] - torque[l][1];
         rhs[l][kShank] += torque[l][1] + torque[l][2];
         rhs[l][kFoot] += -torque[l][2];

         // The two ends of the sole. Damping and stiffness enter the matrix as
         // well (the force at the end of the step), so a hard floor needs no smaller step.
         const double ankle[2] = { mQ[0] + kLong[0] * u[0][0] + kLong[1] * u[1][0], mQ[1] + kLong[0] * u[0][1] + kLong[1] * u[1][1] };
         mLoad[l] = 0.0;
         for (int e = 0; e < 2; e++)
         {
            const double along = e == 0 ? kHeel : kBall;
            const double p[2] = { ankle[0] + along * u[2][0] - kSole * d[2][0], ankle[1] + along * u[2][1] - kSole * d[2][1] };
            const double turn[2] = { along * d[2][0] + kSole * u[2][0], along * d[2][1] + kSole * u[2][1] };
            Contact& touch = mContact[l][e];
            double normal[2] = { 0, 1 }, deep = mGround.Height(p[0]) - p[1];
            bool wall = false;
            if (deep <= 0.0)
            {
               touch.on = false;
               continue;
            }
            if (mGround.steps > 0 && !touch.on && deep > kTrip)
            {
               // The toe has run into a riser: it is pushed back, not lifted onto the step.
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
            const double side[2] = { normal[1], -normal[0] };
            const double v[2] = { mV[0] + kLong[0] * d[0][0] * w[0] + kLong[1] * d[1][0] * w[1] + turn[0] * w[2],
                                  mV[1] + kLong[0] * d[0][1] * w[0] + kLong[1] * d[1][1] * w[1] + turn[1] * w[2] };
            const double out = v[0] * normal[0] + v[1] * normal[1], slip = v[0] * side[0] + v[1] * side[1];
            // Pushes with this much, and this much less for each metre a second of leaving.
            auto add = [&](const double dir[2], double force, double drag) {
               const double j[3] = { kLong[0] * (d[0][0] * dir[0] + d[0][1] * dir[1]), kLong[1] * (d[1][0] * dir[0] + d[1][1] * dir[1]),
                                     turn[0] * dir[0] + turn[1] * dir[1] };
               const double g = drag * kStep;
               for (int x = 0; x < 2; x++)
               {
                  push[x] += dir[x] * force;
                  for (int y = 0; y < 2; y++)
                     base[x][y] += g * dir[x] * dir[y];
               }
               for (int i = 0; i < 3; i++)
               {
                  rhs[l][i] += j[i] * force;
                  cross[l][i][0] += g * j[i] * dir[0];
                  cross[l][i][1] += g * j[i] * dir[1];
                  for (int k = 0; k < 3; k++)
                     block[l][i][k] += g * j[i] * j[k];
               }
            };
            const double drag = kGroundDamp * std::min(1.0, deep / kSoft) + kStep * kGroundStiff;
            const double force = kGroundStiff * deep - drag * out;
            if (force <= 0.0)
               continue;
            add(normal, force, drag);
            if (wall)
               continue;
            mLoad[l] += force / kWeight;
            const double at = p[0] * side[0] + p[1] * side[1];
            if (!touch.on)
               touch.on = true, touch.anchor = at;
            const double hold = kGripDamp + kStep * kGripStiff;
            const double grip = -kGripStiff * (at - touch.anchor) - hold * slip;
            if (std::fabs(grip) <= kGrip * force)
               add(side, grip, hold);
            else
            {
               const double most = grip > 0 ? kGrip * force : -kGrip * force;
               add(side, most, 0.0);
               touch.anchor = at + most / kGripStiff;
               if (mTime > 1.0)
                  mReport.slide += std::fabs(slip) * kStep;
            }
         }
      }

      // The trunk leans about the hip.
      const double tc = std::cos(mQ[2]), ts = std::sin(mQ[2]), arm[2] = { kTrunkCom * tc, -kTrunkCom * ts };
      const double turnTrunk = kTrunkTurn + kTrunkMass * kTrunkCom * kTrunkCom;
      const double shove = mPush.at >= 0 && mTime >= mPush.at && mTime < mPush.at + mPush.lasts ? mPush.force : 0.0;
      push[0] += kTrunkMass * kTrunkCom * ts * mV[2] * mV[2] + shove;
      push[1] += kTrunkMass * kTrunkCom * tc * mV[2] * mV[2];
      const double trunkRhs = kTrunkMass * kGravity * kTrunkCom * ts - torque[0][0] - torque[1][0] + shove * arm[0];
      const double tm[2] = { kTrunkMass * arm[0], kTrunkMass * arm[1] };
      for (int x = 0; x < 2; x++)
      {
         push[x] -= tm[x] * trunkRhs / turnTrunk;
         for (int y = 0; y < 2; y++)
            base[x][y] -= tm[x] * tm[y] / turnTrunk;
      }
      double free[2][3], follow[2][3][2];
      for (int l = 0; l < 2; l++)
      {
         // Cholesky of the leg's block.
         double (&b)[3][3] = block[l];
         const double l00 = std::sqrt(b[0][0]), l10 = b[1][0] / l00, l20 = b[2][0] / l00;
         const double l11 = std::sqrt(b[1][1] - l10 * l10), l21 = (b[2][1] - l20 * l10) / l11;
         const double l22 = std::sqrt(b[2][2] - l20 * l20 - l21 * l21);
         auto solve = [&](double r0, double r1, double r2, double x[3]) {
            const double y0 = r0 / l00, y1 = (r1 - l10 * y0) / l11, y2 = (r2 - l20 * y0 - l21 * y1) / l22;
            x[2] = y2 / l22;
            x[1] = (y1 - l21 * x[2]) / l11;
            x[0] = (y0 - l10 * x[1] - l20 * x[2]) / l00;
         };
         solve(rhs[l][0], rhs[l][1], rhs[l][2], free[l]);
         for (int x = 0; x < 2; x++)
         {
            double f[3];
            solve(cross[l][0][x], cross[l][1][x], cross[l][2][x], f);
            for (int i = 0; i < 3; i++)
               follow[l][i][x] = f[i];
         }
         for (int x = 0; x < 2; x++)
            for (int i = 0; i < 3; i++)
            {
               push[x] -= cross[l][i][x] * free[l][i];
               for (int y = 0; y < 2; y++)
                  base[x][y] -= cross[l][i][x] * follow[l][i][y];
            }
      }
      const double det = base[0][0] * base[1][1] - base[0][1] * base[1][0];
      const double ax = (push[0] * base[1][1] - push[1] * base[0][1]) / det;
      const double ay = (push[1] * base[0][0] - push[0] * base[1][0]) / det;
      mV[0] += ax * kStep;
      mV[1] += ay * kStep;
      mV[2] += (trunkRhs - tm[0] * ax - tm[1] * ay) / turnTrunk * kStep;
      for (int l = 0; l < 2; l++)
         for (int i = 0; i < 3; i++)
            mV[3 + 3 * l + i] += (free[l][i] - follow[l][i][0] * ax - follow[l][i][1] * ay) * kStep;
      for (int i = 0; i < 9; i++)
         mQ[i] += mV[i] * kStep;

      mTick++;
      mTime = mTick * kStep;
      for (int l = 0; l < 2; l++)
      {
         const bool down = mLoad[l] > 0.0;
         // A foot that chatters as it lands is one landing.
         if (down && !mDown[l] && mTime - mOffAt[l] > kShortest)
         {
            mLastSwing[l] = mTime - mOffAt[l];
            mLandAt[l] = mTime;
            const double foot = mQ[0] + kLong[0] * std::sin(mQ[3 + 3 * l]) + kLong[1] * std::sin(mQ[4 + 3 * l]);
            if (mTime > 1.0)
            {
               mReport.steps++;
               mStepSum[l] += foot - mLastFootX;
               mStepCount[l]++;
            }
            mLastFootX = foot;
         }
         if (!down && mDown[l])
         {
            mOffAt[l] = mTime;
            mLeanAtOff[l] = mQ[2];
         }
         mDown[l] = down;
      }
      std::uint64_t bits;
      const double mark = mQ[0] + mQ[1] * 3.0 + mV[4] * 7.0;
      std::memcpy(&bits, &mark, sizeof bits);
      mReport.print = (mReport.print ^ bits) * 1099511628211ull;

      if (mTime <= 1.0)
         mStartX = mQ[0];
      mLeanSum += mQ[2];
      mLeanSq += mQ[2] * mQ[2];
      if (!(mQ[1] - mGround.Height(mQ[0]) > kLowest) || std::fabs(mQ[2]) > Rad(60) || !(std::fabs(mV[0]) < 20.0))
         mFallen = true;
   }

   Pose Body::Now() const
   {
      Pose p;
      p.x = mQ[0], p.y = mQ[1], p.lean = mQ[2];
      for (int l = 0; l < 2; l++)
      {
         for (int b = 0; b < kLegBones; b++)
            p.leg[l][b] = mQ[3 + 3 * l + b];
         for (int m = 0; m < kMuscles; m++)
            p.active[l][m] = mFibre[l][m].act;
         p.down[l] = mDown[l];
      }
      return p;
   }

   void Body::Finish()
   {
      Report& r = mReport;
      r.lasted = mTime;
      r.fell = mFallen;
      r.distance = mQ[0];
      const double span = mTime - 1.0;
      r.speed = span > 0.0 ? (mQ[0] - mStartX) / span : 0.0;
      if (mTick > 0)
         r.sway = std::sqrt(std::max(0.0, mLeanSq / mTick - (mLeanSum / mTick) * (mLeanSum / mTick))) * 180.0 / kPi;
      if (mStepCount[0] > 0 && mStepCount[1] > 0)
      {
         const double a = mStepSum[0] / mStepCount[0], b = mStepSum[1] / mStepCount[1];
         r.uneven = std::fabs(a - b) / std::max(0.05, 0.5 * std::fabs(a + b));
      }
   }

   Report Run(const Skill& skill, const Ground& ground, double seconds, const Push& push)
   {
      Body body(skill, ground, push);
      for (int i = 0, n = (int)(seconds / kStep); i < n && !body.Fallen(); i++)
         body.Step();
      return body.Result();
   }
}
