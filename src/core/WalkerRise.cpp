#include "WalkerRise.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace Walker
{
   namespace
   {
      constexpr double kPi = 3.14159265358979323846;
      constexpr double kBone = 0.5, kHipOut = 0.10, kToe = 0.15, kSole = 0.06;       // Body3's own
      constexpr double kShoulder = 0.46, kUpper = 0.29, kFore = 0.36;  // to the palm
      constexpr double kFalls = 0.55, kSettles = 0.35;                 // seconds: to the ground; until the odd turns are gone
      constexpr double kCarry = 0.45;                                  // how much of the fall's time its speed still carries it
      constexpr double kLands = 1.8;                                   // it meets the ground faster than it fell on average
      constexpr double kElbowThick = 0.045, kKneeThick = 0.05, kSeat = 0.09;   // how thick it is there
      constexpr double kArmsBack = 0.5;                                // seconds before the end in which the arms rejoin the walk

      double Rad(double d) { return d * kPi / 180.0; }
      double Smooth(double t) { t = std::clamp(t, 0.0, 1.0); return t * t * (3.0 - 2.0 * t); }

      void Times(const double a[9], const double b[9], double o[9])
      {
         double r[9];
         for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++)
               r[3 * i + j] = a[3 * i] * b[j] + a[3 * i + 1] * b[3 + j] + a[3 * i + 2] * b[6 + j];
         std::copy(r, r + 9, o);
      }
      // `m` turned by `angle` about its own axis x, y or z.
      void Spun(const double m[9], int axis, double angle, double o[9])
      {
         const double c = std::cos(angle), s = std::sin(angle);
         const int a = (axis + 1) % 3, b = (axis + 2) % 3;
         double r[9] = {};
         r[4 * axis] = 1, r[4 * a] = c, r[4 * b] = c, r[3 * b + a] = s, r[3 * a + b] = -s;
         Times(m, r, o);
      }
      void Facing(double heading, double lean, double o[9])
      {
         const double none[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
         Spun(none, 1, -heading, o);
         Spun(o, 2, -lean, o);
      }
      Vec3 Go(const Vec3& at, const double m[9], double x, double y, double z)
      {
         return { at.x + m[0] * x + m[1] * y + m[2] * z, at.y + m[3] * x + m[4] * y + m[5] * z, at.z + m[6] * x + m[7] * y + m[8] * z };
      }
      // Part of a turn: the same axis, `share` of the angle.
      void Share(const double m[9], double share, double o[9])
      {
         const double c = std::clamp(0.5 * (m[0] + m[4] + m[8] - 1.0), -1.0, 1.0), angle = std::acos(c), s = std::sin(angle);
         const double none[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
         std::copy(none, none + 9, o);
         if (s < 1e-6)
            return;
         const double x = (m[7] - m[5]) / (2 * s), y = (m[2] - m[6]) / (2 * s), z = (m[3] - m[1]) / (2 * s);
         const double t = angle * share, k = std::cos(t), n = std::sin(t), v = 1 - k;
         const double r[9] = { k + x * x * v, x * y * v - z * n, x * z * v + y * n, x * y * v + z * n, k + y * y * v, y * z * v - x * n, x * z * v - y * n, y * z * v + x * n, k + z * z * v };
         std::copy(r, r + 9, o);
      }

      constexpr double kTried = 5.0;                                   // seconds a first step has to hold
      const double kWays[][3] = { { 1, 0, 0 }, { 1.2, 0, 0 }, { 0.6, 0.15, 0.15 }, { 0.8, -0.15, 0 }, { 1.2, 0, 0.15 }, { 0.6, 0.15, 0 }, { 1.2, -0.15, 0.15 }, { 1.4, 0, 0.15 },
                                  { 0.6, -0.15, 0.3 }, { 0.8, 0.15, 0.15 }, { 1.2, 0.3, 0 }, { 1, 0, 0.3 }, { 1.2, -0.15, 0.3 }, { 0.6, 0, 0.15 }, { 1.4, 0.3, 0.5 }, { 1, 0, 0.5 } };

      // One moment of getting up. Metres along the heading from where the hips
      // lie, and up from the ground under each point; degrees; seconds to get here.
      struct Moment { double takes, hipX, hipY, lean, ankleX[2], ankleY[2], tip[2], handX[2], handY[2]; };
      const Moment kFront[] = {
         { kFalls, 0.00, 0.12, 88, { -0.96, -0.96 }, { 0.15, 0.15 }, { -130, -130 }, { 0.42, 0.42 }, { 0.04, 0.04 } },
         { 0.60, 0.00, 0.12, 88, { -0.96, -0.96 }, { 0.15, 0.15 }, { -125, -125 }, { 0.40, 0.40 }, { 0.04, 0.04 } },
         { 0.65, -0.05, 0.42, 62, { -0.90, -0.90 }, { 0.10, 0.10 }, { -115, -115 }, { 0.40, 0.40 }, { 0.04, 0.04 } },   // on hands and knees
         { 0.38, 0.00, 0.54, 72, { -0.66, -0.30 }, { 0.10, 0.26 }, { -115, -60 }, { 0.41, 0.41 }, { 0.04, 0.04 } },     // the right knee comes through
         { 0.34, 0.00, 0.55, 70, { -0.59, 0.25 }, { 0.10, 0.06 }, { -105, 0 }, { 0.42, 0.42 }, { 0.04, 0.08 } },
         { 0.55, -0.08, 0.56, 18, { -0.59, 0.25 }, { 0.10, 0.06 }, { -80, 0 }, { 0.10, 0.36 }, { 0.44, 0.62 } },        // one knee, a hand on the other
         { 0.45, 0.12, 0.78, 34, { -0.42, 0.25 }, { 0.17, 0.06 }, { -55, 0 }, { 0.50, 0.40 }, { 0.60, 0.64 } },
         { 0.50, 0.22, 1.02, 5, { 0.14, 0.25 }, { 0.06, 0.06 }, { 0, 0 }, { 0.27, 0.30 }, { 0.87, 0.87 } } };
      const Moment kBack[] = {
         { kFalls, 0.00, 0.11, -88, { 0.95, 0.95 }, { 0.07, 0.07 }, { 60, 60 }, { 0.10, 0.10 }, { 0.05, 0.05 } },
         { 0.60, 0.00, 0.11, -88, { 0.95, 0.95 }, { 0.07, 0.07 }, { 60, 60 }, { 0.10, 0.10 }, { 0.05, 0.05 } },
         { 0.55, 0.00, 0.11, -78, { 0.54, 0.46 }, { 0.06, 0.06 }, { 0, 0 }, { 0.10, 0.10 }, { 0.05, 0.05 } },           // the feet come in
         { 0.60, 0.00, 0.11, -25, { 0.48, 0.40 }, { 0.06, 0.06 }, { 0, 0 }, { -0.35, -0.35 }, { 0.04, 0.04 } },         // sits, hands behind
         { 0.45, 0.02, 0.12, 25, { 0.40, 0.32 }, { 0.06, 0.06 }, { 0, 0 }, { 0.62, 0.62 }, { 0.50, 0.50 } },            // swings forward
         { 0.38, 0.22, 0.30, 52, { 0.40, 0.32 }, { 0.10, 0.10 }, { -20, -20 }, { 0.92, 0.88 }, { 0.50, 0.50 } },        // over its feet
         { 0.40, 0.28, 0.66, 40, { 0.40, 0.32 }, { 0.06, 0.06 }, { 0, 0 }, { 0.80, 0.76 }, { 0.62, 0.62 } },
         { 0.50, 0.34, 1.02, 4, { 0.40, 0.32 }, { 0.06, 0.06 }, { 0, 0 }, { 0.40, 0.42 }, { 0.87, 0.87 } } };
   }

   Rise3::Key Rise3::Seen(const Pose3& p) const
   {
      const double c = std::cos(mHeading), s = std::sin(mHeading);
      const auto along = [&](const Vec3& q) { return (q.x - mFrom.x) * c + (q.z - mFrom.z) * s; };
      Key k{};
      k[hipX] = along(p.hips), k[hipY] = p.hips.y - mFrom.y;
      k[leanTo] = std::atan2(p.turn[1] * c + p.turn[7] * s, p.turn[4]);
      for (int l = 0; l < 2; l++)
      {
         k[ankleX + l] = along(p.ankle[l]), k[ankleY + l] = p.ankle[l].y - mFrom.y;
         const double* f = p.bone[l][2];
         k[tip + l] = std::atan2(f[3], f[0] * c + f[6] * s);
      }
      return k;
   }

   // Two bones between two points: the angle of the first from the line, and the bend.
   static void TwoBones(double a, double b, double far, double& first, double& bend)
   {
      const double d = std::clamp(far, std::fabs(a - b) + 0.02, a + b - 1e-4);
      first = std::acos(std::clamp((a * a + d * d - b * b) / (2 * a * d), -1.0, 1.0));
      bend = kPi - std::acos(std::clamp((a * a + b * b - d * d) / (2 * a * b), -1.0, 1.0));
   }

   void Rise3::Joints(const Key& k, double joint[2][5]) const
   {
      for (int l = 0; l < 2; l++)
      {
         const double x = k[ankleX + l] - k[hipX], y = k[ankleY + l] - k[hipY];
         double first, bend;
         TwoBones(kBone, kBone, std::hypot(x, y), first, bend);
         // Straight down is 0, forward positive; the cut lies behind the body, where no leg goes.
         double line = std::atan2(x, -y);
         if (line < -0.75 * kPi)
            line += 2 * kPi;
         const double thigh = line + first, shank = thigh - bend;
         joint[l][0] = joint[l][2] = 0;
         joint[l][1] = thigh + k[leanTo];
         joint[l][3] = -bend;
         joint[l][4] = k[tip + l] - shank;
      }
   }

   void Rise3::ArmsOf(const Key& k, Arms3& arms) const
   {
      const double sx = k[hipX] + kShoulder * std::sin(k[leanTo]), sy = k[hipY] + kShoulder * std::cos(k[leanTo]);
      for (int l = 0; l < 2; l++)
      {
         const double x = k[handX + l] - sx, y = k[handY + l] - sy;
         double first, bend;
         TwoBones(kUpper, kFore, std::hypot(x, y), first, bend);
         // The elbow bends the other way from the knee.
         double swing = std::atan2(x, -y) - first + k[leanTo];
         while (swing > 1.25 * kPi) swing -= 2 * kPi;
         while (swing < -0.75 * kPi) swing += 2 * kPi;
         // An elbow does not go into the ground: it rests there and the forearm still points at the hand.
         const double least = Floor(sx) + kElbowThick, own = swing - k[leanTo];
         if (sy - kUpper * std::cos(own) < least)
         {
            const double flat = std::acos(std::clamp((sy - least) / kUpper, -1.0, 1.0)) * (std::sin(own) < 0.0 ? -1.0 : 1.0);
            const double ex = sx + kUpper * std::sin(flat), ey = sy - kUpper * std::cos(flat);
            const double fore = std::atan2(k[handX + l] - ex, ey - k[handY + l]);
            swing = flat + k[leanTo], bend = std::clamp(std::remainder(fore - flat, 2 * kPi), 0.0, 2.6);
         }
         arms.swing[l] = swing, arms.bend[l] = bend;
      }
   }

   double Rise3::Floor(double along) const { return mGround.Height(mFrom.x + std::cos(mHeading) * along - std::sin(mHeading) * mAcross, mFrom.z + std::sin(mHeading) * along + std::cos(mHeading) * mAcross); }

   Rise3::Rise3(const Body3& fallen, const Skill3& skill, const Ground& ground)
      : mGround(ground)
   {
      const Pose3 was = fallen.Now();
      const Motion3 going = fallen.Going();
      mHeading = was.heading;
      mFrom = { was.hips.x, 0.0, was.hips.z };
      const double c = std::cos(mHeading), s = std::sin(mHeading);
      const double forward = going.speed.x * c + going.speed.z * s, across = -going.speed.x * s + going.speed.z * c;
      const Key first = Seen(was);
      mBack = first[leanTo] + 0.3 * going.leanRate < 0.0;
      const double lies = forward * kFalls * kCarry + (mBack ? -0.25 : 0.25);     // it tips over its feet, the hips go that way
      mAcross = across * kFalls * kCarry;
      const double sideX = -s * mAcross, sideZ = c * mAcross;

      mKeys.push_back(first), mAt.push_back(0.0);
      const Moment* moments = mBack ? kBack : kFront;
      const int count = mBack ? (int)std::size(kBack) : (int)std::size(kFront);
      const double tilt = ground.field ? std::atan((Floor(lies + 0.3) - Floor(lies - 0.3)) / 0.6) : std::atan(ground.steps > 0 ? 0.0 : ground.Slope(mFrom.x + c * lies + sideX) * c);
      for (int i = 0; i < count; i++)
      {
         const Moment& m = moments[i];
         Key k{};
         k[hipX] = lies + m.hipX, k[hipY] = m.hipY + Floor(k[hipX]);
         k[leanTo] = Rad(m.lean) - tilt * std::fabs(std::sin(Rad(m.lean)));
         for (int l = 0; l < 2; l++)
         {
            k[ankleX + l] = lies + m.ankleX[l], k[ankleY + l] = m.ankleY[l] + Floor(k[ankleX + l]);
            k[tip + l] = Rad(m.tip[l]) + tilt;
            k[handX + l] = lies + m.handX[l], k[handY + l] = m.handY[l] + Floor(k[handX + l]);
         }
         mKeys.push_back(k), mAt.push_back(mAt.back() + m.takes);
      }

      // The walk takes over with its back foot, the right one, where that foot stands.
      // A few first steps are tried ahead of time and the first that holds is taken.
      const double stands = mKeys.back()[ankleX + 1];
      double best = -1.0;
      for (const auto& way : kWays)
      {
         Spot3 spot{ mFrom.x, mFrom.z, mHeading, way[0], way[1], way[2] };
         const double by = stands - Seen(Body3(skill, ground, spot).Now())[ankleX + 1];
         spot.x += c * by + sideX, spot.z += s * by + sideZ;
         Body3 trial(skill, ground, spot);
         while (!trial.Fallen() && trial.Time() < kTried)
            trial.Step();
         if (trial.Time() > best)
            best = trial.Time(), mNext = spot;
         if (!trial.Fallen())
            break;
      }
      const Body3 there(skill, ground, mNext);
      const Pose3 then = there.Now();
      const Motion3 off = there.Going();
      Key last = Seen(then);
      for (int l = 0; l < 2; l++)
         last[handX + l] = mKeys.back()[handX + l], last[handY + l] = mKeys.back()[handY + l];
      mKeys.push_back(last), mAt.push_back(mAt.back() + 0.50);
      // Where the hands were is not known: they start where the fall puts them, seen from the hips.
      for (int l = 0; l < 2; l++)
         mKeys[0][handX + l] = first[hipX] + 0.1, mKeys[0][handY + l] = first[hipY] - 0.1;

      // Tangents that never overshoot (Fritsch and Carlson), then the three that physics gives.
      const size_t n = mKeys.size();
      mIn.assign(n, Key{}), mOut.assign(n, Key{});
      for (int j = 0; j < kChannels; j++)
      {
         const auto rate = [&](size_t i) { return (mKeys[i + 1][j] - mKeys[i][j]) / (mAt[i + 1] - mAt[i]); };
         for (size_t i = 1; i + 1 < n; i++)
         {
            const double a = rate(i - 1), b = rate(i);
            mIn[i][j] = mOut[i][j] = a * b > 0.0 ? 2.0 * a * b / (a + b) : 0.0;
         }
         mOut[0][j] = std::clamp(rate(0), -3.0, 3.0);
      }
      const auto start = [&](int j, double v) {
         const double r = (mKeys[1][j] - mKeys[0][j]) / kFalls;
         mOut[0][j] = r > 0 ? std::clamp(v, -0.5 * r, 3 * r) : std::clamp(v, 3 * r, -0.5 * r);
      };
      start(hipX, forward), start(hipY, going.speed.y), start(leanTo, going.leanRate);
      for (const int j : { (int)hipY, (int)leanTo })
         mIn[1][j] = kLands * (mKeys[1][j] - mKeys[0][j]) / kFalls;
      mIn[n - 1][hipX] = off.speed.x * c + off.speed.z * s;

      // What does not fit the plane, at both ends.
      double plane[2][5], flat[9], back[9];
      Joints(mKeys[0], plane);
      for (int l = 0; l < 2; l++)
         for (int i = 0; i < 5; i++)
            mOdd[l][i] = std::remainder(was.joint[l][i] - plane[l][i], 2 * kPi);
      Joints(last, plane);
      for (int l = 0; l < 2; l++)
         for (int i = 0; i < 5; i++)
            mLast[l][i] = std::remainder(then.joint[l][i] - plane[l][i], 2 * kPi);
      Facing(mHeading, first[leanTo], flat);
      for (int i = 0; i < 3; i++)
         for (int j = 0; j < 3; j++)
            back[3 * i + j] = flat[3 * j + i];
      Times(back, was.turn, mTurned);
      std::copy(&was.active[0][0], &was.active[0][0] + 2 * kMuscles3, &mActive[0][0]);
   }

   Rise3::Key Rise3::Sample(double time) const
   {
      size_t i = 0;
      while (i + 2 < mAt.size() && time > mAt[i + 1])
         i++;
      const double h = mAt[i + 1] - mAt[i], t = std::clamp((time - mAt[i]) / h, 0.0, 1.0), u = 1 - t;
      Key k;
      for (int j = 0; j < kChannels; j++)
         k[j] = u * u * (1 + 2 * t) * mKeys[i][j] + t * t * (3 - 2 * t) * mKeys[i + 1][j] + h * t * u * (u * mOut[i][j] - t * mIn[i + 1][j]);
      return k;
   }

   // Whatever would go into the ground lifts the whole figure out of it.
   Pose3 Rise3::Now(double time) const
   {
      const Pose3 p = Posed(time, 0.0);
      double deep = 0.0;
      const auto under = [&](const Vec3& q, double thick) { deep = std::max(deep, mGround.Height(q.x, q.z) + thick - q.y); };
      under(p.hips, kSeat);
      for (int l = 0; l < 2; l++)
      {
         under(p.knee[l], kKneeThick);
         for (const double x : { -0.05, kToe })
            under(Go(p.ankle[l], p.bone[l][2], x, -kSole, 0), 0.0);
      }
      return Posed(time, deep * std::min(Smooth(time / 0.15), Smooth((Takes() - time) / 0.15)));
   }

   Pose3 Rise3::Posed(double time, double lift) const
   {
      const Key k = Sample(time);
      const double c = std::cos(mHeading), s = std::sin(mHeading);
      const double odd = 1.0 - Smooth(time / kSettles), last = Smooth((time - mAt[mAt.size() - 2]) / (mAt.back() - mAt[mAt.size() - 2]));
      const double aside = mAcross * Smooth(time / kFalls);
      Pose3 p;
      p.heading = mHeading;
      p.hips = { mFrom.x + c * k[hipX] - s * aside, mFrom.y + k[hipY] + lift, mFrom.z + s * k[hipX] + c * aside };
      double flat[9], share[9];
      Facing(mHeading, k[leanTo], flat);
      Share(mTurned, odd, share);
      Times(flat, share, p.turn);
      Joints(k, p.joint);
      for (int l = 0; l < 2; l++)
      {
         const double side = l == 0 ? -1.0 : 1.0;
         for (int i = 0; i < 5; i++)
            p.joint[l][i] += odd * mOdd[l][i] + last * mLast[l][i];
         const double* q = p.joint[l];
         double a[9];
         p.hip[l] = Go(p.hips, p.turn, 0, 0, side * kHipOut);
         Spun(p.turn, 0, -side * q[0], a);
         Spun(a, 2, q[1], a);
         Spun(a, 1, -side * q[2], p.bone[l][0]);
         p.knee[l] = Go(p.hip[l], p.bone[l][0], 0, -kBone, 0);
         Spun(p.bone[l][0], 2, q[3], p.bone[l][1]);
         p.ankle[l] = Go(p.knee[l], p.bone[l][1], 0, -kBone, 0);
         Spun(p.bone[l][1], 2, q[4], p.bone[l][2]);
         p.toe[l] = Go(p.ankle[l], p.bone[l][2], kToe, 0, 0);
         // The muscles let go, then the ones that lift the body light up as it rises.
         const double effort = std::clamp((k[hipY] - Sample(time - 0.1)[hipY]) * 4.0, 0.0, 0.7);
         for (int m = 0; m < kMuscles3; m++)
            p.active[l][m] = std::max(0.02, odd * mActive[l][m]);
         for (const int m : { (int)VAS, (int)GLU, (int)SOL })
            p.active[l][m] = std::max(p.active[l][m], effort);
      }
      return p;
   }

   Arms3 Rise3::Arms(double time) const
   {
      Arms3 a;
      ArmsOf(Sample(time), a);
      a.own = std::min(Smooth(time / kSettles), Smooth((Takes() - time) / kArmsBack));
      return a;
   }
}
