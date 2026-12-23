#include "Figure.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace Figure
{
namespace
{
   constexpr float kSole = -1.08f;
   constexpr float kGrain[3] = { 0.014f, 0.010f, 0.0075f };
   constexpr float kHeadGrown = 1.7f, kHandGrown = 2.2f;       // drawn larger while the net is laid, for finer points there
   constexpr int kNear = 12, kHeld = 4;                        // muscles and bones a point listens to
   constexpr float kEye = 0.0125f;

   Vec operator+(const Vec& a, const Vec& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
   Vec operator-(const Vec& a, const Vec& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
   Vec operator*(const Vec& a, float k) { return { a.x * k, a.y * k, a.z * k }; }
   float Dot(const Vec& a, const Vec& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
   Vec Cross(const Vec& a, const Vec& b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
   float Length(const Vec& a) { return std::sqrt(Dot(a, a)); }
   Vec Unit(const Vec& a) { const float l = Length(a); return l > 1e-12f ? a * (1.0f / l) : Vec{ 0, 1, 0 }; }
   float Clamp(float x, float lo, float hi) { return std::min(hi, std::max(lo, x)); }
   Vec Turned(const float m[9], const Vec& v)
   {
      return { m[0] * v.x + m[1] * v.y + m[2] * v.z, m[3] * v.x + m[4] * v.y + m[5] * v.z, m[6] * v.x + m[7] * v.y + m[8] * v.z };
   }
   Vec TurnedBack(const float m[9], const Vec& v)
   {
      return { m[0] * v.x + m[3] * v.y + m[6] * v.z, m[1] * v.x + m[4] * v.y + m[7] * v.z, m[2] * v.x + m[5] * v.y + m[8] * v.z };
   }

   // ---- the body plan: written for the right side, standing straight
   enum Kind { kAdd, kCut, kFloor };
   struct Rod
   {
      int a, b;                 // bones its ends sit on: middle bones, or kMiddle + limb
      Vec from, to;
      float thick, thin;        // radius at each end
      float belly = 0.0f;       // more in the middle
      float wide = 1.0f;        // across, against its depth
      float melt = 0.03f;       // how softly it joins the rest
      int muscle = kCalm;
      float swell = 0.0f;       // share of its radius it gains at full pull
      bool both = true;         // on either side
      Kind kind = kAdd;
   };
   constexpr int L(int limb) { return kMiddle + limb; }
   enum { HFL, GLU, VAS, HAM, GAS, SOL, TA, HAB, HAD, RF, BFSH };           // as in Walker.h and Walker3.h; checked in WalkerNode.cpp

   std::vector<Rod> Plan()
   {
      std::vector<Rod> r = {
         // trunk
         { kHips, kHips, { -0.012f, -0.015f, -0.06f }, { -0.012f, -0.015f, 0.06f }, 0.092f, 0.092f, 0, 1, 0.05f, kCalm, 0, false },
         { kHips, kChest, { 0.008f, 0.02f, 0 }, { 0.010f, 0.24f, 0 }, 0.088f, 0.092f, 0, 1.36f, 0.05f, kCalm, 0, false },
         { kChest, kChest, { 0.0f, 0.24f, 0 }, { -0.018f, 0.40f, 0 }, 0.102f, 0.080f, 0.006f, 1.40f, 0.05f, kCalm, 0, false },
         { kHips, kChest, { -0.070f, 0.02f, 0.036f }, { -0.082f, 0.32f, 0.042f }, 0.030f, 0.030f, 0, 1, 0.03f },
         { kChest, kHips, { 0.078f, 0.29f, 0.032f }, { 0.070f, 0.00f, 0.030f }, 0.028f, 0.028f, 0, 1, 0.03f },
         { kChest, L(kArm), { 0.066f, 0.345f, 0.050f }, { 0.018f, 0.385f, 0.175f }, 0.044f, 0.026f, 0.004f, 1, 0.03f },
         { kChest, L(kArm), { -0.040f, 0.23f, 0.095f }, { -0.018f, 0.375f, 0.170f }, 0.048f, 0.028f, 0.004f, 1, 0.035f },
         { kChest, kChest, { -0.030f, 0.455f, 0.03f }, { -0.012f, 0.462f, 0.165f }, 0.036f, 0.030f, 0, 1, 0.04f },
         { kChest, kHead, { -0.030f, 0.45f, 0.055f }, { -0.026f, 0.60f, 0.018f }, 0.034f, 0.032f, 0, 1, 0.04f },
         { kChest, kHead, { -0.012f, 0.45f, 0 }, { -0.002f, 0.64f, 0 }, 0.050f, 0.048f, 0, 1, 0.03f, kCalm, 0, false },
         // leg
         { kHips, L(kThigh), { -0.058f, 0.005f, 0.062f }, { -0.040f, -0.17f, 0.105f }, 0.080f, 0.056f, 0, 1, 0.035f, GLU, 0.14f },
         { kHips, L(kThigh), { 0.035f, 0.01f, 0.085f }, { 0.030f, -0.20f, 0.100f }, 0.058f, 0.062f, 0, 1, 0.05f, HFL, 0.08f },
         { kHips, L(kThigh), { -0.015f, 0.05f, 0.105f }, { -0.005f, -0.12f, 0.125f }, 0.048f, 0.046f, 0, 1, 0.05f, HAB, 0.12f },
         { L(kThigh), L(kThigh), { 0.024f, -0.13f, 0.112f }, { 0.020f, -0.41f, 0.104f }, 0.058f, 0.040f, 0.012f, 1, 0.03f, VAS, 0.18f },
         { L(kThigh), L(kThigh), { 0.026f, -0.31f, 0.078f }, { 0.020f, -0.44f, 0.074f }, 0.030f, 0.027f, 0.004f, 1, 0.025f, VAS, 0.20f },
         { kHips, L(kKnee), { 0.052f, -0.03f, 0.098f }, { 0.040f, -0.44f, 0.096f }, 0.026f, 0.018f, 0.018f, 1, 0.03f, RF, 0.20f },
         { L(kThigh), L(kShank), { -0.038f, -0.13f, 0.096f }, { -0.024f, -0.53f, 0.110f }, 0.052f, 0.014f, 0.012f, 1, 0.03f, HAM, 0.18f },
         { L(kThigh), L(kShank), { -0.030f, -0.20f, 0.080f }, { -0.022f, -0.53f, 0.076f }, 0.042f, 0.013f, 0.010f, 1, 0.03f, BFSH, 0.18f },
         { kHips, L(kThigh), { 0.0f, -0.045f, 0.040f }, { 0.004f, -0.34f, 0.074f }, 0.050f, 0.034f, 0.006f, 1, 0.03f, HAD, 0.10f },
         { L(kKnee), L(kKnee), { 0.002f, -0.485f, 0.095f }, { 0.002f, -0.515f, 0.095f }, 0.046f, 0.044f, 0, 1.04f, 0.03f },
         { L(kKnee), L(kKnee), { 0.040f, -0.485f, 0.095f }, { 0.036f, -0.515f, 0.095f }, 0.019f, 0.014f, 0, 1.2f, 0.016f },
         { L(kShank), L(kShank), { -0.030f, -0.55f, 0.077f }, { -0.036f, -0.72f, 0.082f }, 0.030f, 0.026f, 0.012f, 1, 0.022f, GAS, 0.22f },
         { L(kShank), L(kShank), { -0.028f, -0.55f, 0.113f }, { -0.034f, -0.70f, 0.110f }, 0.030f, 0.026f, 0.010f, 1, 0.022f, GAS, 0.22f },
         { L(kShank), L(kFoot), { -0.024f, -0.66f, 0.096f }, { -0.050f, -1.00f, 0.095f }, 0.040f, 0.012f, 0, 1, 0.03f, SOL, 0.12f },
         { L(kShank), L(kShank), { 0.010f, -0.53f, 0.100f }, { 0.008f, -0.80f, 0.100f }, 0.036f, 0.026f, 0.003f, 1, 0.03f, TA, 0.14f },
         { L(kShank), L(kShank), { 0.006f, -0.78f, 0.096f }, { -0.002f, -0.985f, 0.095f }, 0.028f, 0.027f, 0, 1.1f, 0.025f },
         // foot
         { L(kFoot), L(kFoot), { -0.044f, -1.043f, 0.095f }, { -0.030f, -1.040f, 0.095f }, 0.034f, 0.034f, 0, 0.95f, 0.03f },
         { L(kFoot), L(kFoot), { -0.004f, -1.012f, 0.094f }, { 0.120f, -1.058f, 0.090f }, 0.034f, 0.020f, 0, 1.25f, 0.03f },
         { L(kFoot), L(kFoot), { 0.118f, -1.060f, 0.068f }, { 0.098f, -1.060f, 0.122f }, 0.022f, 0.020f, 0, 1, 0.022f },
         { L(kFoot), L(kFoot), { 0.130f, -1.063f, 0.070f }, { 0.186f, -1.067f, 0.072f }, 0.017f, 0.0135f, 0, 1, 0.008f },
         { L(kFoot), L(kFoot), { 0.130f, -1.066f, 0.090f }, { 0.182f, -1.069f, 0.093f }, 0.013f, 0.010f, 0, 1, 0.006f },
         { L(kFoot), L(kFoot), { 0.124f, -1.066f, 0.105f }, { 0.170f, -1.069f, 0.110f }, 0.012f, 0.0095f, 0, 1, 0.006f },
         { L(kFoot), L(kFoot), { 0.114f, -1.066f, 0.118f }, { 0.154f, -1.069f, 0.125f }, 0.012f, 0.009f, 0, 1, 0.006f },
         { L(kFoot), L(kFoot), { 0.100f, -1.066f, 0.129f }, { 0.134f, -1.069f, 0.138f }, 0.012f, 0.009f, 0, 1, 0.006f },
         { L(kFoot), L(kFoot), { 0, kSole, 0.095f }, { 0, kSole, 0.095f }, 0, 0, 0, 1, 0.004f, kCalm, 0, true, kFloor },
         // arm
         { L(kArm), L(kArm), { 0.0f, 0.445f, 0.190f }, { 0.0f, 0.33f, 0.212f }, 0.050f, 0.024f, 0.004f, 1, 0.03f },
         { L(kArm), L(kFore), { 0.018f, 0.37f, 0.200f }, { 0.008f, 0.145f, 0.200f }, 0.024f, 0.013f, 0.013f, 1, 0.02f, kBiceps, 0.30f },
         { L(kArm), L(kArm), { -0.018f, 0.40f, 0.204f }, { -0.012f, 0.20f, 0.200f }, 0.029f, 0.024f, 0.007f, 1, 0.02f, kTriceps, 0.22f },
         { L(kElbow), L(kElbow), { -0.004f, 0.172f, 0.187f }, { -0.004f, 0.172f, 0.213f }, 0.027f, 0.027f, 0, 1, 0.02f },
         { L(kFore), L(kFore), { 0.004f, 0.145f, 0.204f }, { 0.0f, -0.04f, 0.200f }, 0.034f, 0.023f, 0.006f, 1.08f, 0.02f },
         { L(kFore), L(kHand), { 0.0f, -0.03f, 0.200f }, { 0.0f, -0.10f, 0.200f }, 0.024f, 0.022f, 0, 0.80f, 0.02f },
         // hand: the palm faces the thigh
         { L(kHand), L(kHand), { 0.004f, -0.115f, 0.200f }, { 0.002f, -0.165f, 0.200f }, 0.033f, 0.038f, 0, 0.42f, 0.012f },
         { L(kHand), L(kFinger), { 0.018f, -0.105f, 0.196f }, { 0.036f, -0.135f, 0.188f }, 0.014f, 0.012f, 0.002f, 1, 0.012f },
         // head
         { kHead, kHead, { -0.018f, 0.758f, 0 }, { 0.012f, 0.765f, 0 }, 0.086f, 0.084f, 0, 0.86f, 0.03f, kCalm, 0, false },
         { kHead, kHead, { 0.030f, 0.725f, 0 }, { 0.038f, 0.660f, 0 }, 0.062f, 0.042f, 0, 0.92f, 0.03f, kCalm, 0, false },
         { kJaw, kJaw, { 0.058f, 0.628f, 0 }, { 0.040f, 0.640f, 0 }, 0.025f, 0.034f, 0, 1.1f, 0.02f, kCalm, 0, false },
         { kJaw, kJaw, { -0.004f, 0.668f, 0.046f }, { 0.050f, 0.630f, 0.012f }, 0.018f, 0.020f, 0, 1, 0.02f },
         { kHead, kHead, { 0.066f, 0.690f, 0.036f }, { 0.030f, 0.700f, 0.054f }, 0.017f, 0.014f, 0, 1, 0.018f },
         { kHead, kHead, { 0.084f, 0.738f, 0.008f }, { 0.066f, 0.741f, 0.044f }, 0.012f, 0.010f, 0, 1, 0.014f },
         { kHead, kHead, { 0.0905f, 0.716f, 0.031f }, { 0.086f, 0.716f, 0.036f }, 0.0125f, 0.0125f, 0, 1.25f, 0.010f, kCalm, 0, true, kCut },
         { kHead, kHead, { 0.090f, 0.728f, 0 }, { 0.110f, 0.690f, 0 }, 0.0065f, 0.0100f, 0, 1, 0.010f, kCalm, 0, false },
         { kHead, kHead, { 0.101f, 0.685f, 0.010f }, { 0.095f, 0.685f, 0.012f }, 0.0072f, 0.0060f, 0, 1, 0.006f },
         { kHead, kHead, { 0.0975f, 0.6625f, 0.003f }, { 0.084f, 0.6585f, 0.023f }, 0.0062f, 0.0035f, 0, 1, 0.006f },
         { kJaw, kJaw, { 0.0955f, 0.6500f, 0.0f }, { 0.083f, 0.6545f, 0.021f }, 0.0072f, 0.0036f, 0, 1, 0.006f },
         { kHead, kHead, { -0.006f, 0.728f, 0.079f }, { -0.002f, 0.690f, 0.072f }, 0.020f, 0.011f, 0, 0.32f, 0.006f },
         { kHead, kHead, { 0.002f, 0.716f, 0.088f }, { 0.002f, 0.706f, 0.086f }, 0.0085f, 0.0065f, 0, 1, 0.005f, kCalm, 0, true, kCut },
      };
      // Fingers: thumb, then first to little.
      const struct { Vec root, middle, tip; float thick; } finger[5] = {
         { { 0.036f, -0.135f, 0.188f }, { 0.050f, -0.162f, 0.182f }, { 0.056f, -0.188f, 0.180f }, 0.0105f },
         { { 0.030f, -0.180f, 0.200f }, { 0.032f, -0.218f, 0.199f }, { 0.033f, -0.255f, 0.197f }, 0.0088f },
         { { 0.010f, -0.184f, 0.200f }, { 0.011f, -0.226f, 0.199f }, { 0.011f, -0.268f, 0.197f }, 0.0090f },
         { { -0.010f, -0.182f, 0.200f }, { -0.011f, -0.221f, 0.199f }, { -0.012f, -0.258f, 0.197f }, 0.0085f },
         { { -0.028f, -0.174f, 0.200f }, { -0.031f, -0.203f, 0.199f }, { -0.033f, -0.232f, 0.197f }, 0.0075f },
      };
      for (int f = 0; f < 5; f++)
      {
         const int near = L(kFinger + 2 * f), far = near + 1;
         r.push_back({ near, near, finger[f].root, finger[f].middle, finger[f].thick * 1.08f, finger[f].thick, 0, 1, 0.006f });
         r.push_back({ far, far, finger[f].middle, finger[f].tip, finger[f].thick, finger[f].thick * 0.80f, 0, 1, 0.004f });
      }
      // Both sides, each bone by its own number.
      std::vector<Rod> all;
      auto place = [](int bone, int side) { return bone < kMiddle ? bone : Of((Side)side, bone - kMiddle); };
      for (const Kind kind : { kAdd, kCut, kFloor })
         for (const Rod& one : r)
            if (one.kind == kind)
               for (int side = one.both ? 0 : 1; side < 2; side++)
               {
                  Rod q = one;
                  q.a = place(one.a, side), q.b = place(one.b, side);
                  if (side == kLeft)
                     q.from.z = -q.from.z, q.to.z = -q.to.z;
                  q.muscle += side * kMuscles;
                  all.push_back(q);
               }
      return all;
   }
   const std::vector<Rod>& Rods()
   {
      static const std::vector<Rod> kRods = Plan();
      return kRods;
   }

   int Above(int bone)
   {
      if (bone < kMiddle)
         return bone == kHips ? -1 : bone == kJaw ? kHead : bone - 1;
      const int limb = (bone - kMiddle) % kLimbs, first = bone - limb;
      switch (limb)
      {
         case kThigh: return kHips;
         case kKnee: case kShank: return first + kThigh;
         case kFoot: return first + kShank;
         case kArm: return kChest;
         case kElbow: case kFore: return first + kArm;
         case kHand: return first + kFore;
         default: return (limb - kFinger) % 2 ? bone - 1 : first + kHand;
      }
   }

   // ---- a rod in a pose
   struct Posed
   {
      Vec from, along, across;
      float over, thick, slope, belly, wide, tight, melt;
      Kind kind;
   };
   float Off(const Posed& r, const Vec& p)
   {
      const Vec q = p - r.from;
      if (r.kind == kFloor)
         return -Dot(q, r.along);
      const float t = Clamp(Dot(q, r.along) * r.over, 0.0f, 1.0f);
      Vec o = q - r.along * t;
      if (r.wide != 1.0f)
         o = o + r.across * (Dot(o, r.across) * (1.0f / r.wide - 1.0f));
      return (Length(o) - (r.thick + r.slope * t + r.belly * 4.0f * t * (1.0f - t))) * r.tight;
   }
   float Join(float f, float d, const Posed& r)
   {
      if (r.kind != kAdd)
         f = -f, d = r.kind == kCut ? d : -d;
      const float h = std::max(r.melt - std::fabs(f - d), 0.0f);
      const float m = std::min(f, d) - h * h * 0.25f / std::max(r.melt, 1e-6f);
      return r.kind == kAdd ? m : -m;
   }
   Vec At(const Place& p, int bone, const Vec& rest) { return p.at + Turned(p.turn, (rest - Rest(bone)) * p.scale); }

   std::vector<Posed> Flex(const Pose& pose, const State& state)
   {
      const std::vector<Rod>& rods = Rods();
      std::vector<Posed> out(rods.size());
      for (size_t i = 0; i < rods.size(); i++)
      {
         const Rod& r = rods[i];
         Posed& o = out[i];
         const float scale = 0.5f * (pose[r.a].scale + pose[r.b].scale);
         o.kind = r.kind;
         o.from = At(pose[r.a], r.a, r.from);
         o.melt = r.melt * scale;
         o.across = Turned(pose[r.a].turn, { 0, 0, 1 });
         if (r.kind == kFloor)
         {
            o.along = Turned(pose[r.a].turn, { 0, 1, 0 });
            o.across = {}, o.over = o.thick = o.slope = o.belly = 0, o.wide = o.tight = 1;
            continue;
         }
         o.along = At(pose[r.b], r.b, r.to) - o.from;
         const float now = Length(o.along), was = Length(r.to - r.from) * scale;
         o.over = now > 1e-6f ? 1.0f / (now * now) : 0.0f;
         // Shorter means thicker, and so does pulling.
         const float full = (r.a != r.b && was > 1e-4f ? Clamp(std::sqrt(was / std::max(now, 1e-4f)), 0.85f, 1.25f) : 1.0f)
                            * (1.0f + state.bulge * r.swell * state.active[r.muscle / kMuscles][r.muscle % kMuscles]);
         const float held = r.a != r.b ? 1.0f + 0.5f * (full - 1.0f) : 1.0f;      // ends grow less than the middle
         o.thick = r.thick * scale * held;
         o.slope = (r.thin - r.thick) * scale * held;
         o.belly = (r.belly + 0.5f * (r.thick + r.thin) * (full - held)) * scale;
         o.wide = r.wide;
         o.tight = std::min(1.0f, r.wide);
      }
      return out;
   }

   // ---- the net
   struct Bound
   {
      Skin skin;
      struct Held { short bone[kHeld]; float share[kHeld]; Vec local[kHeld]; Vec facing[kHeld]; };
      struct Near { short rod[kNear]; short count = 0; float off = 0; float loose = 0; float pull[2] = {}; short muscle[2] = {}; };
      std::vector<Held> held;
      std::vector<Near> near;
      std::vector<unsigned int> start, beside;                 // neighbours of each point
   };

   void Slices(int n, const std::function<void(int, int)>& work);

   Pose Spread()
   {
      Pose p = Standing();
      float m[9];
      for (int side = 0; side < 2; side++)
      {
         const float out = side == kLeft ? 1.0f : -1.0f;       // about x: the right leg swings to +z
         About(m, { 1, 0, 0 }, out * 0.16f);
         Turn(p, Of((Side)side, kThigh), m);
         About(m, { 1, 0, 0 }, out * 0.62f);
         Turn(p, Of((Side)side, kArm), m);
         for (int limb = kHand; limb < kLimbs; limb++)
         {
            Place& q = p[Of((Side)side, limb)];
            const Place& hand = p[Of((Side)side, kHand)];
            q.at = hand.at + (q.at - hand.at) * (limb == kHand ? 1.0f : kHandGrown);
            q.scale = kHandGrown;
         }
      }
      p[kHead].scale = p[kJaw].scale = kHeadGrown;
      p[kJaw].at = p[kHead].at + (p[kJaw].at - p[kHead].at) * kHeadGrown;
      return p;
   }

   std::unique_ptr<Bound> Grow(float grain)
   {
      auto made = std::make_unique<Bound>();
      Bound& b = *made;
      const Pose pose = Spread();
      const std::vector<Posed> rods = Flex(pose, State{ {}, 0.0f });
      const int many = (int)rods.size();
      Vec lo = { 1e9f, 1e9f, 1e9f }, hi = { -1e9f, -1e9f, -1e9f };
      for (const Posed& r : rods)
         if (r.kind == kAdd)
            for (const Vec& e : { r.from, r.from + r.along })
            {
               const float w = (r.thick + std::max(0.0f, r.slope) + r.belly) * std::max(1.0f, r.wide) + r.melt + 3 * grain;
               lo = { std::min(lo.x, e.x - w), std::min(lo.y, e.y - w), std::min(lo.z, e.z - w) };
               hi = { std::max(hi.x, e.x + w), std::max(hi.y, e.y + w), std::max(hi.z, e.z + w) };
            }
      const int nx = (int)((hi.x - lo.x) / grain) + 2, ny = (int)((hi.y - lo.y) / grain) + 2, nz = (int)((hi.z - lo.z) / grain) + 2;
      auto at = [&](int x, int y, int z) { return (size_t)x + (size_t)nx * ((size_t)y + (size_t)ny * z); };
      auto spot = [&](float x, float y, float z) { return Vec{ lo.x + x * grain, lo.y + y * grain, lo.z + z * grain }; };
      std::vector<float> f((size_t)nx * ny * nz, 1.0f);

      // Blocks far from every rod stay empty.
      constexpr int kBlock = 8;
      const int bz = (nz + kBlock - 1) / kBlock;
      Slices(bz, [&](int first, int last) {
         std::vector<int> close;
         for (int k = first; k < last; k++)
            for (int j = 0; j < ny; j += kBlock)
               for (int i = 0; i < nx; i += kBlock)
               {
                  const Vec middle = spot(i + 3.5f, j + 3.5f, k * kBlock + 3.5f);
                  close.clear();
                  bool any = false;
                  for (int r = 0; r < many; r++)
                     if (rods[r].kind != kAdd || Off(rods[r], middle) < 6.3f * grain + 0.09f)
                        close.push_back(r), any |= rods[r].kind == kAdd;
                  if (!any)
                     continue;
                  for (int z = k * kBlock; z < std::min(nz, (k + 1) * kBlock); z++)
                     for (int y = j; y < std::min(ny, j + kBlock); y++)
                        for (int x = i; x < std::min(nx, i + kBlock); x++)
                        {
                           const Vec p = spot((float)x, (float)y, (float)z);
                           float v = 1.0f;
                           for (const int r : close)
                              if (rods[r].kind != kFloor || (std::fabs(p.x - rods[r].from.x) < 0.3f && p.y - rods[r].from.y < 0.06f && p.y - rods[r].from.y > -0.1f && p.z * rods[r].from.z > 0))
                                 v = Join(v, Off(rods[r], p), rods[r]);
                           f[at(x, y, z)] = v;
                        }
               }
      });

      // One point in each cell the surface crosses, a square over each crossed edge.
      std::vector<int> number(f.size(), -1);
      std::vector<Vec>& pts = b.skin.bind;
      for (int z = 0; z + 1 < nz; z++)
         for (int y = 0; y + 1 < ny; y++)
            for (int x = 0; x + 1 < nx; x++)
            {
               float v[8];
               int in = 0;
               for (int c = 0; c < 8; c++)
                  v[c] = f[at(x + (c & 1), y + ((c >> 1) & 1), z + (c >> 2))], in += v[c] < 0;
               if (in == 0 || in == 8)
                  continue;
               Vec sum;
               int count = 0;
               for (int c = 0; c < 8; c++)
                  for (const int bit : { 1, 2, 4 })
                     if (!(c & bit) && (v[c] < 0) != (v[c | bit] < 0))
                     {
                        const float t = v[c] / (v[c] - v[c | bit]);
                        sum = sum + Vec{ (float)(c & 1) + (bit == 1 ? t : 0), (float)((c >> 1) & 1) + (bit == 2 ? t : 0), (float)(c >> 2) + (bit == 4 ? t : 0) };
                        count++;
                     }
               number[at(x, y, z)] = (int)pts.size();
               pts.push_back(spot(x + sum.x / count, y + sum.y / count, z + sum.z / count));
            }
      std::vector<unsigned int>& tri = b.skin.triangles;
      const int step[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
      for (int z = 1; z + 1 < nz; z++)
         for (int y = 1; y + 1 < ny; y++)
            for (int x = 1; x + 1 < nx; x++)
               for (int a = 0; a < 3; a++)
               {
                  const float here = f[at(x, y, z)], there = f[at(x + step[a][0], y + step[a][1], z + step[a][2])];
                  if ((here < 0) == (there < 0))
                     continue;
                  const int *u = step[(a + 1) % 3], *w = step[(a + 2) % 3];
                  auto cell = [&](int i, int j) { return number[at(x - i * u[0] - j * w[0], y - i * u[1] - j * w[1], z - i * u[2] - j * w[2])]; };
                  const int q[4] = { cell(1, 1), cell(0, 1), cell(0, 0), cell(1, 0) };
                  if (q[0] < 0 || q[1] < 0 || q[2] < 0 || q[3] < 0)
                     continue;
                  const int order[2][6] = { { 0, 1, 2, 0, 2, 3 }, { 0, 2, 1, 0, 3, 2 } };
                  for (const int k : order[here < 0 ? 0 : 1])
                     tri.push_back((unsigned int)q[k]);
               }
      const int n = (int)pts.size();
      b.skin.eyes = n;

      // Who is beside whom.
      std::vector<std::vector<unsigned int>> beside(n);
      for (size_t i = 0; i < tri.size(); i += 3)
         for (int e = 0; e < 3; e++)
         {
            const unsigned int p = tri[i + e], q = tri[i + (e + 1) % 3];
            if (std::find(beside[p].begin(), beside[p].end(), q) == beside[p].end())
               beside[p].push_back(q);
            if (std::find(beside[q].begin(), beside[q].end(), p) == beside[q].end())
               beside[q].push_back(p);
         }
      b.start.assign(1, 0);
      for (const auto& s : beside)
      {
         b.beside.insert(b.beside.end(), s.begin(), s.end());
         b.start.push_back((unsigned int)b.beside.size());
      }

      // Even the net out, then put every point back on the shape.
      auto field = [&](const Vec& p) {
         float v = 1.0f;
         for (const Posed& r : rods)
            if (r.kind != kFloor || (p.y - r.from.y < 0.06f && p.z * r.from.z > 0))
               v = Join(v, Off(r, p), r);
         return v;
      };
      std::vector<Vec> normal(n), next(n);
      for (int round = 0; round < 4; round++)
      {
         Slices(n, [&](int first, int last) {
            for (int i = first; i < last; i++)
            {
               Vec mean;
               for (unsigned int k = b.start[i]; k < b.start[i + 1]; k++)
                  mean = mean + pts[b.beside[k]];
               mean = mean * (1.0f / std::max(1u, b.start[i + 1] - b.start[i]));
               Vec p = round < 3 ? pts[i] + (mean - pts[i]) * 0.5f : pts[i];
               for (int k = 0; k < 3; k++)
               {
                  const float e = 0.0006f;
                  const Vec g = Vec{ field(p + Vec{ e, 0, 0 }) - field(p - Vec{ e, 0, 0 }), field(p + Vec{ 0, e, 0 }) - field(p - Vec{ 0, e, 0 }),
                                     field(p + Vec{ 0, 0, e }) - field(p - Vec{ 0, 0, e }) } * (0.5f / e);
                  const float steep = std::max(0.2f, Dot(g, g));
                  p = p - g * Clamp(field(p) / steep, -grain, grain);
                  normal[i] = Unit(g);
               }
               next[i] = p;
            }
         });
         pts.swap(next);
      }

      // Which rods a point feels, and through them which bones carry it.
      b.near.resize(n);
      std::vector<float> share((size_t)n * kBones, 0.0f), spare;
      Slices(n, [&](int first, int last) {
         std::vector<std::pair<float, int>> order;
         for (int i = first; i < last; i++)
         {
            Bound::Near& o = b.near[i];
            const Vec& p = pts[i];
            order.clear();
            for (int r = 0; r < many; r++)
            {
               const float d = Off(rods[r], p);
               if (rods[r].kind == kFloor ? std::fabs(d) < 0.03f && Length(p - rods[r].from) < 0.35f && p.z * rods[r].from.z > 0
                                          : d < rods[r].melt + 0.004f + (rods[r].kind == kAdd ? 0.012f : 0.0f))
                  order.push_back({ rods[r].kind == kAdd ? d : d - 1.0f, r });
            }
            std::sort(order.begin(), order.end());
            if (order.size() > kNear)
               order.resize(kNear);
            std::sort(order.begin(), order.end(), [](const auto& x, const auto& y) { return x.second < y.second; });
            float strongest[2] = {};
            float sum = 0.0f;
            for (const auto& [d, r] : order)
            {
               o.rod[o.count++] = (short)r;
               const Rod& rod = Rods()[r];
               if (rod.kind != kAdd)
                  continue;
               const float w = std::exp(-std::max(0.0f, d) / std::max(0.003f, 0.35f * rods[r].melt));
               const float t = Clamp(Dot(p - rods[r].from, rods[r].along) * rods[r].over, 0.0f, 1.0f);
               const float s = t * t * (3.0f - 2.0f * t);
               share[(size_t)i * kBones + rod.a] += w * (1.0f - s);
               share[(size_t)i * kBones + rod.b] += w * s;
               sum += w;
               if (rod.swell > 0.0f)
               {
                  const int slot = w > strongest[0] ? 0 : w > strongest[1] ? 1 : -1;
                  if (slot == 0)
                     strongest[1] = strongest[0], o.muscle[1] = o.muscle[0], strongest[0] = w, o.muscle[0] = (short)rod.muscle;
                  else if (slot == 1)
                     strongest[1] = w, o.muscle[1] = (short)rod.muscle;
               }
            }
            for (int k = 0; k < 2; k++)
               o.pull[k] = sum > 0 ? std::min(1.0f, 1.4f * strongest[k] / sum) : 0.0f;
            float v = 1.0f;
            for (int k = 0; k < o.count; k++)
               v = Join(v, Off(rods[o.rod[k]], p), rods[o.rod[k]]);
            o.off = v;
            for (int k = 0; k < kBones; k++)
               share[(size_t)i * kBones + k] /= std::max(sum, 1e-9f);
         }
      });
      // Shares fade into one another over about two centimetres.
      const int rounds = std::max(3, (int)std::lround(std::pow(0.020f / grain, 2.0f) * 2.0f));
      spare.resize(share.size());
      for (int round = 0; round < rounds; round++)
      {
         Slices(n, [&](int first, int last) {
            for (int i = first; i < last; i++)
            {
               const unsigned int s = b.start[i], e = b.start[i + 1];
               const float part = 0.6f / std::max(1u, e - s);
               for (int k = 0; k < kBones; k++)
               {
                  float v = 0.0f;
                  for (unsigned int q = s; q < e; q++)
                     v += share[(size_t)b.beside[q] * kBones + k];
                  spare[(size_t)i * kBones + k] = share[(size_t)i * kBones + k] * 0.4f + v * part;
               }
            }
         });
         share.swap(spare);
      }
      b.held.resize(n);
      auto hold = [&](Bound::Held& h, const Vec& p, const Vec& out) {
         for (int k = 0; k < kHeld; k++)
         {
            const Place& q = pose[h.bone[k]];
            h.local[k] = TurnedBack(q.turn, p - q.at) * (1.0f / q.scale);
            h.facing[k] = TurnedBack(q.turn, out);
         }
      };
      for (int i = 0; i < n; i++)
      {
         Bound::Held& h = b.held[i];
         int order[kBones];
         for (int k = 0; k < kBones; k++)
            order[k] = k;
         const float* s = &share[(size_t)i * kBones];
         std::partial_sort(order, order + kHeld, order + kBones, [&](int x, int y) { return s[x] > s[y]; });
         float sum = 0.0f;
         for (int k = 0; k < kHeld; k++)
            h.bone[k] = (short)order[k], h.share[k] = s[order[k]], sum += h.share[k];
         for (int k = 0; k < kHeld; k++)
            h.share[k] /= std::max(sum, 1e-9f);
         hold(h, pts[i], normal[i]);
         // One bone alone moves its points rightly; only shared ones need putting back.
         b.near[i].loose = Clamp((1.0f - h.share[0]) * 8.0f, 0.0f, 1.0f);
      }

      // Two eyeballs.
      constexpr int kAround = 20, kDown = 12;
      for (int side = 0; side < 2; side++)
      {
         const Vec centre = At(pose[kHead], kHead, { 0.0765f, 0.716f, side == kLeft ? -0.031f : 0.031f });
         const unsigned int base = (unsigned int)pts.size();
         for (int j = 0; j <= kDown; j++)
            for (int i = 0; i < kAround; i++)
            {
               const float down = 3.14159265f * j / kDown, round = 6.2831853f * i / kAround;
               const Vec d = { std::cos(down), std::sin(down) * std::cos(round), std::sin(down) * std::sin(round) };
               pts.push_back(centre + d * (kEye * kHeadGrown));
               Bound::Held h;
               for (int k = 0; k < kHeld; k++)
                  h.bone[k] = kHead, h.share[k] = k == 0 ? 1.0f : 0.0f;
               hold(h, pts.back(), d);
               b.held.push_back(h);
               b.near.push_back({});
            }
         for (int j = 0; j < kDown; j++)
            for (int i = 0; i < kAround; i++)
            {
               const unsigned int p = base + j * kAround + i, q = base + j * kAround + (i + 1) % kAround;
               for (const unsigned int k : { p, q, p + kAround, q, q + kAround, p + kAround })
                  tri.push_back(k);
            }
      }
      return made;
   }

   void Slices(int n, const std::function<void(int, int)>& work)
   {
      const int threads = std::max(1, std::min(6, (int)std::thread::hardware_concurrency() - 2));
      std::vector<std::thread> pool;
      for (int t = 0; t < threads; t++)
         pool.emplace_back([&, t] { work((int)((long long)n * t / threads), (int)((long long)n * (t + 1) / threads)); });
      for (std::thread& t : pool)
         t.join();
   }

   const Bound& Kept(int detail)
   {
      static std::unique_ptr<Bound> kept[3];
      static std::mutex lock;
      detail = std::min(2, std::max(0, detail));
      const std::lock_guard<std::mutex> hold(lock);
      if (!kept[detail])
         kept[detail] = Grow(kGrain[detail]);
      return *kept[detail];
   }
}

Vec Rest(int bone)
{
   static const Vec kMid[kMiddle] = { { 0, 0, 0 }, { 0, 0.16f, 0 }, { -0.010f, 0.585f, 0 }, { 0.0f, 0.680f, 0 } };
   static const Vec kLimb[kLimbs] = {
      { 0, 0, 0.095f }, { 0, -0.5f, 0.095f }, { 0, -0.5f, 0.095f }, { 0, -1.0f, 0.095f },
      { 0, 0.44f, 0.190f }, { 0, 0.17f, 0.200f }, { 0, 0.17f, 0.200f }, { 0, -0.09f, 0.200f },
      { 0.022f, -0.110f, 0.194f }, { 0.050f, -0.162f, 0.182f }, { 0.030f, -0.176f, 0.200f }, { 0.032f, -0.218f, 0.199f },
      { 0.010f, -0.180f, 0.200f }, { 0.011f, -0.226f, 0.199f }, { -0.010f, -0.178f, 0.200f }, { -0.011f, -0.221f, 0.199f },
      { -0.028f, -0.170f, 0.200f }, { -0.031f, -0.203f, 0.199f } };
   if (bone < kMiddle)
      return kMid[bone];
   Vec v = kLimb[(bone - kMiddle) % kLimbs];
   if (bone < kMiddle + kLimbs)
      v.z = -v.z;
   return v;
}

Pose Standing()
{
   Pose p;
   for (int b = 0; b < kBones; b++)
      p[b].at = Rest(b);
   return p;
}

void About(float m[9], const Vec& a, float angle)
{
   const float c = std::cos(angle), s = std::sin(angle), k = 1.0f - c;
   const float out[9] = { c + a.x * a.x * k, a.x * a.y * k - a.z * s, a.x * a.z * k + a.y * s,
                          a.y * a.x * k + a.z * s, c + a.y * a.y * k, a.y * a.z * k - a.x * s,
                          a.z * a.x * k - a.y * s, a.z * a.y * k + a.x * s, c + a.z * a.z * k };
   std::copy(out, out + 9, m);
}

void Turn(Pose& pose, int bone, const float turn[9])
{
   const Vec about = pose[bone].at;
   for (int b = 0; b < kBones; b++)
   {
      int up = b;
      while (up >= 0 && up != bone)
         up = Above(up);
      if (up < 0)
         continue;
      Place& p = pose[b];
      p.at = about + Turned(turn, p.at - about);
      float out[9];
      for (int i = 0; i < 3; i++)
         for (int j = 0; j < 3; j++)
            out[i * 3 + j] = turn[i * 3] * p.turn[j] + turn[i * 3 + 1] * p.turn[3 + j] + turn[i * 3 + 2] * p.turn[6 + j];
      std::copy(out, out + 9, p.turn);
   }
}

const Skin& Grown(int detail) { return Kept(detail).skin; }

void Lay(int detail, const Pose& pose, const State& state, std::vector<Point>& out, std::vector<float>* glow)
{
   const Bound& b = Kept(detail);
   const std::vector<Posed> rods = Flex(pose, state);
   const int n = (int)b.skin.bind.size(), skin = b.skin.eyes;
   out.resize(n);
   if (glow)
      glow->assign(n, 0.0f);
   Slices(n, [&](int first, int last) {
      for (int i = first; i < last; i++)
      {
         const Bound::Held& h = b.held[i];
         Vec p, up;
         for (int k = 0; k < kHeld; k++)
         {
            if (h.share[k] <= 0.0f)
               continue;
            const Place& q = pose[h.bone[k]];
            p = p + (q.at + Turned(q.turn, h.local[k] * q.scale)) * h.share[k];
            up = up + Turned(q.turn, h.facing[k]) * h.share[k];
         }
         up = Unit(up);
         const Bound::Near& o = b.near[i];
         if (o.count > 0)
         {
            for (int round = 0; round < 3; round++)
            {
               float v = 1.0f;
               for (int k = 0; k < o.count; k++)
                  v = Join(v, Off(rods[o.rod[k]], p), rods[o.rod[k]]);
               p = p - up * Clamp(v, -0.012f, 0.012f);
            }
            if (glow)
               for (int k = 0; k < 2; k++)
                  (*glow)[i] += o.pull[k] * state.active[o.muscle[k] / kMuscles][o.muscle[k] % kMuscles];
         }
         out[i] = { p, up };
      }
   });
   // Two passes of evening out where bones share the skin, then normals off the net itself.
   std::vector<Vec> spare(skin);
   for (int round = 0; round < 2; round++)
   {
      Slices(skin, [&](int first, int last) {
         for (int i = first; i < last; i++)
         {
            Vec mean;
            const unsigned int s = b.start[i], e = b.start[i + 1];
            for (unsigned int k = s; k < e; k++)
               mean = mean + out[b.beside[k]].at;
            mean = mean * (1.0f / std::max(1u, e - s));
            spare[i] = out[i].at + (mean - out[i].at) * (0.5f * b.near[i].loose);
         }
      });
      for (int i = 0; i < skin; i++)
         out[i].at = spare[i];
   }
   std::vector<Vec> sum(skin);
   const std::vector<unsigned int>& tri = b.skin.triangles;
   for (size_t i = 0; i < tri.size() && tri[i] < (unsigned int)skin; i += 3)
   {
      const Vec c = Cross(out[tri[i + 1]].at - out[tri[i]].at, out[tri[i + 2]].at - out[tri[i]].at);
      for (int k = 0; k < 3; k++)
         sum[tri[i + k]] = sum[tri[i + k]] + c;
   }
   for (int i = 0; i < skin; i++)
      out[i].normal = Unit(sum[i]);
}
}
