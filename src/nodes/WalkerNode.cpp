#include "WalkerNode.h"

#include <algorithm>
#include <cmath>

#include "Transport.h"
#include "core/Figure.h"

namespace
{
   constexpr double kMaxCatchUp = 0.25;
   constexpr double kShove = 0.1;           // seconds a push lasts
   constexpr double kLies = 1.0;            // seconds it stays down before it starts again
   constexpr double kNeck = 0.6;             // radians the head bends to keep level
   constexpr int kAround = 20;              // points around a limb
   constexpr float kPi = 3.14159265f;
   constexpr float kHipWide = 0.095f, kShoulderWide = 0.20f;
   constexpr float kAnkle = 0.06f;          // sole to ankle
   constexpr float kBehind = 3.0f, kBefore = 5.0f, kHalfPath = 0.6f, kHalfField = 4.0f, kGrain = 0.05f;
   constexpr double kSeesFrom = 0.6;        // metres it walks before the ground around it is cut anew
   constexpr float kSole = 0.08f;           // sole to ankle of the one-skin body
   constexpr float kEyeWhite = 0.80f, kPupilBlack = 0.01f, kThroat = 0.05f;
   constexpr float kLipTone[3] = { 0.78f, 0.46f, 0.48f };        // lips against the skin around them
   constexpr double kStyleStep = 0.1, kStyleRate = 0.25;     // seconds, and how much of speed or mood it changes by in one
   constexpr double kJawOpen = 0.13, kCurl = 1.15;               // radians at full
   constexpr double kBreathEvery = 3.6, kBlinkEvery = 3.4, kBlinkTakes = 0.18, kGlanceEvery = 1.3;
   constexpr double kTurnRate = 30.0;       // degrees a second, as it was trained

   float Linear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }

   // The same number from 0 to 1 for the same moment, every time it plays.
   double Chance(long long moment, int which)
   {
      unsigned long long h = (unsigned long long)moment * 0x9E3779B97F4A7C15ull + (unsigned long long)which * 0xD1B54A32D192ED03ull;
      h = (h ^ (h >> 31)) * 0xBF58476D1CE4E5B9ull;
      return (double)((h ^ (h >> 29)) >> 11) / 9007199254740992.0;
   }

   struct Spot { float x, y; };
   using Walker::Vec3;
   Vec3 operator+(const Vec3& a, const Vec3& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
   Vec3 operator*(const Vec3& a, double k) { return { a.x * k, a.y * k, a.z * k }; }
   Vec3 Column(const double r[9], int c) { return { r[c], r[3 + c], r[6 + c] }; }

   // Where a part lies: along its bone, towards its front, and to the right.
   struct Part { Vec3 along, ahead, side = { 0, 0, 1 }; };
   Part Flat(Vec3 along) { return { along, { -along.y, along.x, 0 } }; }

   // One slice of a body part, square to its bone: how far it reaches to the
   // front, the back and the sides, and how hard the muscle there pulls.
   struct Slice { float at, front, back, side, pullFront, pullBack; };

   struct Painter
   {
      Mesh& mesh;
      float skin[3], muscle[3];
      bool show;

      // Skin over the slices, from `from` along the bone.
      void Limb(const Vec3& from, const Part& bone, const std::vector<Slice>& slices)
      {
         const unsigned int base = (unsigned int)mesh.vertices.size();
         for (const Slice& s : slices)
            for (int k = 0; k < kAround; k++)
            {
               const float a = 2.0f * kPi * k / kAround, c = std::cos(a), w = std::sin(a);
               const float out = c * (c > 0 ? s.front : s.back);
               Vertex v;
               const Vec3 p = from + bone.along * s.at + bone.ahead * out + bone.side * (w * s.side);
               v.px = (float)p.x;
               v.py = (float)p.y;
               v.pz = (float)p.z;
               v.u = (float)k / kAround;
               v.v = s.at;
               v.nx = v.ny = v.nz = 0.0f;
               mesh.vertices.push_back(v);
               const float pull = show ? std::clamp((c > 0 ? s.pullFront : s.pullBack) * std::fabs(c), 0.0f, 1.0f) : 0.0f;
               for (int i = 0; i < 3; i++)
                  mesh.vertexColor.push_back(skin[i] + (muscle[i] - skin[i]) * pull);
            }
         for (size_t s = 0; s + 1 < slices.size(); s++)
            for (int k = 0; k < kAround; k++)
            {
               const unsigned int a = base + (unsigned int)s * kAround + k, b = base + (unsigned int)s * kAround + (k + 1) % kAround;
               for (const unsigned int i : { a, b, a + kAround, b, b + kAround, a + kAround })
                  mesh.indices.push_back(i);
            }
      }
   };

   // Slices along a bone from a few measured ones, rounded off at both ends.
   std::vector<Slice> Fill(const std::vector<Slice>& key, int count)
   {
      std::vector<Slice> out;
      const float a = key.front().at, b = key.back().at;
      for (int i = 0; i <= count; i++)
      {
         const float at = a + (b - a) * (0.5f - 0.5f * std::cos(kPi * i / count));
         size_t j = 0;
         while (j + 2 < key.size() && at > key[j + 1].at)
            j++;
         const Slice &p = key[j], &q = key[j + 1];
         float t = std::clamp((at - p.at) / (q.at - p.at), 0.0f, 1.0f);
         t = t * t * (3.0f - 2.0f * t);
         auto mix = [&](float Slice::*m) { return p.*m + (q.*m - p.*m) * t; };
         out.push_back({ at, mix(&Slice::front), mix(&Slice::back), mix(&Slice::side), mix(&Slice::pullFront), mix(&Slice::pullBack) });
      }
      return out;
   }

   Vec3 Down(double angle) { return { std::sin(angle), -std::cos(angle), 0 }; }

   const Walker::Skill3& MixedSkill()
   {
      static const Walker::Skill3 kMixed = {{{
#include "core/Walker3Mixed.gen.h"
      }}};
      return kMixed;
   }

   void Normals(Mesh& m)
   {
      for (size_t i = 0; i + 2 < m.indices.size(); i += 3)
      {
         Vertex &a = m.vertices[m.indices[i]], &b = m.vertices[m.indices[i + 1]], &c = m.vertices[m.indices[i + 2]];
         const float ux = b.px - a.px, uy = b.py - a.py, uz = b.pz - a.pz, vx = c.px - a.px, vy = c.py - a.py, vz = c.pz - a.pz;
         const float n[3] = { uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx };
         for (Vertex* v : { &a, &b, &c })
            v->nx += n[0], v->ny += n[1], v->nz += n[2];
      }
      for (Vertex& v : m.vertices)
      {
         const float l = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
         if (l > 1e-12f)
            v.nx /= l, v.ny /= l, v.nz /= l;
         else
            v.ny = 1.0f;
      }
   }
}

static_assert(Walker::SOL == 0 && Walker::TA == 1 && Walker::GAS == 2 && Walker::VAS == 3 && Walker::HAM == 4 && Walker::GLU == 5 && Walker::HFL == 6 &&
              Walker::HAB == 7 && Walker::HAD == 8 && Walker::RF == 9 && Walker::BFSH == 10 && (int)Walker::kMuscles3 == (int)Figure::kBiceps, "Figure.cpp names the same muscles in the same order");

const std::vector<std::string>& WalkerNode::BodyNames()
{
   static const std::vector<std::string> kNames = { "simple", "light skin", "skin", "fine skin" };
   return kNames;
}

struct WalkerNode::Stance
{
   Vec3 at;                              // the hips, on the ground's own coordinates
   Vec3 hip[2], knee[2], ankle[2];       // from there
   Part leg[2][3], trunk;                // thigh, shank, foot
   double swing[2] = {};                 // each thigh forward of the trunk's plumb line, radians
   double active[2][Walker::kMuscles3] = {};
   Walker::Arms3 arms;
};

WalkerNode::Stance WalkerNode::Stand() const
{
   using namespace Walker;
   Stance s;
   if (mBody3)
   {
      const Pose3 p = mRise ? mRise->Now(mRose) : mBody3->Now();
      if (mRise)
         s.arms = mRise->Arms(mRose);
      s.at = p.hips;
      const auto from = [&](const Vec3& q) { return q + p.hips * -1.0; };
      const Vec3 front = Column(p.turn, 0), up = Column(p.turn, 1);
      s.trunk = { up, front * -1.0, Column(p.turn, 2) };
      for (int l = 0; l < 2; l++)
      {
         s.hip[l] = from(p.hip[l]), s.knee[l] = from(p.knee[l]), s.ankle[l] = from(p.ankle[l]);
         for (int b = 0; b < 2; b++)
            s.leg[l][b] = { Column(p.bone[l][b], 1) * -1.0, Column(p.bone[l][b], 0), Column(p.bone[l][b], 2) };
         s.leg[l][2] = { Column(p.bone[l][2], 0), Column(p.bone[l][2], 1), Column(p.bone[l][2], 2) };
         const Vec3 d = s.leg[l][0].along;
         s.swing[l] = std::atan2(d.x * front.x + d.y * front.y + d.z * front.z, -(d.x * up.x + d.y * up.y + d.z * up.z));
         std::copy(p.active[l], p.active[l] + kMuscles3, s.active[l]);
      }
      return s;
   }
   const Pose p = mBody->Now();
   s.at = { p.x, p.y, 0 };
   s.trunk = Flat({ std::sin(p.lean), std::cos(p.lean), 0 });
   for (int l = 0; l < 2; l++)
   {
      for (int b = 0; b < 3; b++)
         s.leg[l][b] = Flat(Down(p.leg[l][b]));
      s.hip[l] = { 0, 0, l == 0 ? kHipWide : -kHipWide };
      s.knee[l] = s.hip[l] + s.leg[l][0].along * 0.5;
      s.ankle[l] = s.knee[l] + s.leg[l][1].along * 0.5;
      s.swing[l] = p.leg[l][kThigh];
      std::copy(p.active[l], p.active[l] + kMuscles, s.active[l]);
   }
   return s;
}

Walker::Ground WalkerNode::Land() const
{
   Walker::Ground g;
   if (standsOn != nullptr)
   {
      g.field = mField;
      return g;
   }
   if (stairs > 0.0f)
   {
      g.stepRise = stairs;
      g.steps = std::max(1, stairCount);
   }
   else
      g.slope = std::tan(slope * kPi / 180.0f);
   return g;
}

// Starts on the floor nearest its own height, or on top of whatever is there when no floor is within a step of it, so
// a landscape can be wired in without working out how high it is at that spot.
void WalkerNode::FindFloor()
{
   constexpr float kNear = 0.55f;
   bool any = false, near = false;
   float best = 0.0f;
   for (size_t k = 0; k + 8 < mLandTris.size(); k += 9)
   {
      const float* p = &mLandTris[k];
      const float area = (p[3] - p[0]) * (p[8] - p[2]) - (p[6] - p[0]) * (p[5] - p[2]);
      if (std::fabs(area) < 1e-9f)
         continue;
      const float b = (-p[0] * (p[8] - p[2]) + (p[6] - p[0]) * p[2]) / area, c = (-(p[3] - p[0]) * p[2] + p[0] * (p[5] - p[2])) / area;
      if (b < 0.0f || c < 0.0f || b + c > 1.0f)
         continue;
      const float y = p[1] + b * (p[4] - p[1]) + c * (p[7] - p[1]) + mLift;   // over its own height, not over the last floor
      const bool close = std::fabs(y) <= kNear;
      if (!any || (close && !near) || (close == near && y > best))
         best = y;
      any = true, near = near || close;
   }
   const float to = any ? best : 0.0f;
   for (size_t i = 1; i < mLandTris.size(); i += 3)
      mLandTris[i] += mLift - to;
   mLift = to;
   mLandFrom = GetModelMatrix();
}

void WalkerNode::Start()
{
   mBody.reset();
   mBody3.reset();
   mRise.reset();
   mRose = mBefore = 0.0;
   if (standsOn != nullptr)
   {
      FindFloor();
      mField = Walker::Field::Cut(mLandTris, 0.0, 0.0, 0.0);
      mBody3 = std::make_unique<Walker::Body3>(anyGround ? MixedSkill() : Walker::Person3(), Land(), Walker::Spot3{});
   }
   else if (sideways)
      mBody3 = std::make_unique<Walker::Body3>(anyGround ? MixedSkill() : Walker::Person3(), Land());
   else
      mBody = std::make_unique<Walker::Body>(Walker::Person(), Land());
   mHeadedFor = 0.0f;
   mStyle[0] = Walker::kOwnSpeed, mStyle[1] = 0.0, mStyledAt = 0.0;
   mPace = 1.0, mStepTook = 0.0, mLastLanding = -1.0;
   mWasDown[0] = mWasDown[1] = false;
   mStartedOn[0] = slope, mStartedOn[1] = stairs, mStartedOn[2] = (float)stairCount, mStartedOn[3] = Aside() ? 1.0f : 0.0f, mStartedOn[4] = standsOn ? 1.0f : 0.0f;
   mStartedAny = anyGround;
   mAccumulator = mDownFor = 0.0;
   mNextPush = pushEvery;
}

// A foot came down. The walk keeps its own rhythm; time runs up to 1.4 times
// faster or slower so that a step lasts the nearest half, whole or double beat,
// and a little more or less while the feet are late or early.
void WalkerNode::Landed(double beats, double tempo)
{
   const double now = Elapsed();
   if (mLastLanding >= 0.0)
   {
      const double took = now - mLastLanding;
      if (took < 0.15 || took > 1.5)
      {
         mLastLanding = now;
         return;
      }
      mStepTook = mStepTook > 0.0 ? mStepTook + 0.3 * (took - mStepTook) : took;
      // The speed and the size already change how long a step lasts to the eye.
      const double shown = mStepTook / std::max(1e-3, (double)speed) * Weight();
      const double beat = 60.0 / std::max(1.0, tempo);
      const double span = std::exp2(std::round(std::log2(shown / beat)));       // beats a step takes
      const double off = beats / span - std::round(beats / span);              // late, as a share of a step
      mPace = std::clamp(shown / (span * beat) * (1.0 + 0.5 * off), 0.6, 1.6);
   }
   mLastLanding = now;
}

// A bigger body falls more slowly. Only the newer options use it: patches
// saved before them keep their own time.
double WalkerNode::Weight() const
{
   return Aside() || onBeat ? std::sqrt(std::max(0.05f, size)) : 1.0;
}

void WalkerNode::Restart()
{
   mBody.reset();
   mBody3.reset();
   mRise.reset();
   mLastBeats = -1.0;
}

void WalkerNode::Feel(int frameId)
{
   if (standsOn == nullptr)
   {
      if (mField)
      {
         mLandMesh.Refresh(nullptr);
         mField.reset(), mLandTris.clear(), mLandTris.shrink_to_fit();
         Restart();
      }
      return;
   }
   if (auto* node = dynamic_cast<INode*>(standsOn))
      node->CookIfNeeded(frameId);
   const Mat4 from = GetModelMatrix();
   const bool moved = mLandMesh.Refresh(standsOn) || !(from == mLandFrom) || !mField;
   if (moved)
   {
      mLandFrom = from;
      const std::vector<float>& t = mLandMesh.Tris();
      mLandTris.resize(t.size());
      const float a = turn * kPi / 180.0f, c = std::cos(a), s = std::sin(a), one = 1.0f / std::max(1e-3f, size);
      for (size_t i = 0; i + 2 < t.size(); i += 3)
      {
         const float x = t[i] - posX, y = t[i + 1] - posY, z = t[i + 2] - posZ;
         mLandTris[i] = (c * x - s * z) * one, mLandTris[i + 1] = y * one - mLift, mLandTris[i + 2] = (s * x + c * z) * one;
      }
   }
   if (!mBody3)
   {
      if (moved)
         mField = Walker::Field::Cut(mLandTris, 0.0, 0.0, 0.0);
      return;
   }
   const Walker::Pose3 p = mBody3->Now();
   if (!moved && std::hypot(p.hips.x - mField->MidX(), p.hips.z - mField->MidZ()) < kSeesFrom)
      return;
   mField = Walker::Field::Cut(mLandTris, p.hips.x, p.hips.z, std::min(p.ankle[0].y, p.ankle[1].y) - kAnkle);
   mBody3->Stand(Land());
}

float WalkerNode::LimbsWeight() const
{
   return 75.0f * size * size * size;
}

void WalkerNode::Bumped(const float j[3])
{
   if (!mBody3)
      return;
   // Into its own metres and turn; its weight there is always that of a person.
   const float a = turn * kPi / 180.0f, c = std::cos(a), s = std::sin(a), one = 75.0f / (LimbsWeight() * std::max(1e-3f, size));
   mBody3->Bump((c * j[0] - s * j[2]) * one, j[1] * one, (s * j[0] + c * j[2]) * one);
}

void WalkerNode::MoveLimbs(double seconds)
{
   constexpr float kFastest = 12.0f;           // a limb that moved faster was put somewhere else, not swung there
   using Walker::Vec3;
   const Stance s = Stand();
   const Vec3 at = Stays() ? Vec3{ 0, s.at.y, 0 } : s.at;
   const Mat4 to = GetModelMatrix();
   std::vector<Limb> now;
   const auto limb = [&](const Vec3& from, const Vec3& until, float r) {
      Limb l = {};
      int k = 0;
      for (const Vec3& p : { from, until })
      {
         const Vec3 q = at + p;
         float* out = k++ == 0 ? l.a : l.b;
         for (int i = 0; i < 3; i++)
            out[i] = to.m[i] * (float)q.x + to.m[4 + i] * (float)q.y + to.m[8 + i] * (float)q.z + to.m[12 + i];
      }
      l.r = r * size;
      now.push_back(l);
   };
   const Vec3 up = s.trunk.along;
   limb(up * 0.02, up * 0.46, 0.15f);          // hips to chest
   limb(up * 0.62, up * 0.78, 0.10f);          // head
   for (int l = 0; l < 2; l++)
   {
      limb(s.hip[l], s.knee[l], 0.075f);
      limb(s.knee[l], s.ankle[l], 0.055f);
      limb(s.ankle[l], s.ankle[l] + s.leg[l][2].along * 0.17, 0.045f);
   }
   if (now.size() == mLimbs.size() && seconds > 0.0)
      for (size_t i = 0; i < now.size(); i++)
         for (int k = 0; k < 3; k++)
         {
            const float va = (now[i].a[k] - mLimbs[i].a[k]) / (float)seconds, vb = (now[i].b[k] - mLimbs[i].b[k]) / (float)seconds;
            const float most = kFastest * std::max(1.0f, size);
            now[i].va[k] = std::fabs(va) < most ? va : 0.0f, now[i].vb[k] = std::fabs(vb) < most ? vb : 0.0f;
         }
   mLimbs = std::move(now);
}

void WalkerNode::Blow(double time)
{
   if (!mBody3 || mWindFields.empty())
      return;
   using namespace simshared;
   const Walker::Pose3 p = mBody3->Now();
   const Walker::Vec3 hips = Stays() ? Walker::Vec3{ 0, p.hips.y, 0 } : p.hips;
   const Mat4 to = GetModelMatrix();
   const float wx = to.m[0] * (float)hips.x + to.m[4] * (float)hips.y + to.m[8] * (float)hips.z + to.m[12];
   const float wy = to.m[1] * (float)hips.x + to.m[5] * (float)hips.y + to.m[9] * (float)hips.z + to.m[13];
   const float wz = to.m[2] * (float)hips.x + to.m[6] * (float)hips.y + to.m[10] * (float)hips.z + to.m[14];
   const WindUse use = SimForces::Use(mWindFields, time);
   const float3 wind = windAt(mWindFields.data(), use, float3(wx, wy + 0.35f * size, wz));
   const Walker::Vec3 lv = mBody3->Going().speed;
   const float a = turn * kPi / 180.0f, c = std::cos(a), s = std::sin(a);
   const float vx = (c * (float)lv.x + s * (float)lv.z) * size;
   const float vy = (float)lv.y * size;
   const float vz = (-s * (float)lv.x + c * (float)lv.z) * size;
   const float rx = wind.x - vx, ry = wind.y - vy, rz = wind.z - vz;
   const float speed = std::min(40.0f, std::sqrt(rx * rx + ry * ry + rz * rz));
   if (speed < 1e-3f)
      return;
   // Aerodynamic drag on an upright human body: 0.5 * rho_air * Cd * A * |v_rel| * v_rel.
   const float dragK = 0.5f * 1.225f * 0.7f * size * size * speed * (float)Walker::kStep;
   const float j[3] = { rx * dragK, ry * dragK, rz * dragK };
   Bumped(j);
}

void WalkerNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   if (bypassed)
      return;
   Transport& tr = Transport::Instance();
   const double beats = tr.Beats();
   Feel(frameId);
   SimForces::Collect(windSource, frameId, mWindFields);
   if ((!mBody && !mBody3) || mLastBeats < 0.0 || beats < mLastBeats || mStartedOn[0] != slope || mStartedOn[1] != stairs || mStartedOn[2] != (float)stairCount || mStartedOn[3] != (Aside() ? 1.0f : 0.0f) || mStartedOn[4] != (standsOn ? 1.0f : 0.0f) || mStartedAny != anyGround)
      Start();
   else
      mAccumulator += std::min((beats - mLastBeats) * 60.0 / std::max(1.0, (double)tr.Tempo()), kMaxCatchUp) * std::max(0.0f, speed) / Weight() * (onBeat ? mPace : 1.0);
   const double passed = mLastBeats >= 0.0 ? (beats - mLastBeats) * 60.0 / std::max(1.0, (double)tr.Tempo()) : 0.0;
   mLastBeats = beats;

   while (mAccumulator >= Walker::kStep)
   {
      for (int l = 0; l < 2; l++)
      {
         const bool down = mBody3 ? mBody3->Down(l) : mBody->Down(l);
         if (down && !mWasDown[l])
            Landed(beats, tr.Tempo());
         mWasDown[l] = down;
      }
      mAccumulator -= Walker::kStep;
      if (Fallen() && getUp && mBody3)
      {
         if (!mRise)
         {
            mBefore += Walked(), mRose = 0.0;
            mRise = std::make_unique<Walker::Rise3>(*mBody3, anyGround ? MixedSkill() : Walker::Styled(mStyle[0], mStyle[1]), Land());
         }
         if ((mRose += Walker::kStep) < mRise->Takes())
            continue;
         const Walker::Spot3 spot = mRise->Next();
         mBody3 = std::make_unique<Walker::Body3>(anyGround ? MixedSkill() : Walker::Styled(mStyle[0], mStyle[1]), Land(), spot);
         mBefore += mRise->Takes(), mRose = 0.0;
         mRise.reset();
         mHeadedFor = (float)(spot.heading * 180.0 / kPi);
         mLastLanding = -1.0;
         mNextPush = std::max(mNextPush, Elapsed() + pushEvery);
         continue;
      }
      if (Fallen())
      {
         if ((mDownFor += Walker::kStep) < kLies)
            continue;
         Start();
         break;
      }
      const bool shove = (push != 0.0f || (Aside() && pushSide != 0.0f)) && pushEvery > 0.0f && Elapsed() >= mNextPush;
      if (shove)
         mNextPush = Elapsed() + pushEvery;
      if (mBody)
      {
         if (shove)
            mBody->Shove(push, kShove);
         mBody->Step();
         continue;
      }
      if (shove)
         mBody3->Shove(push, pushSide, kShove);
      if (!mWindFields.empty())
         Blow(Elapsed());
      if (heading != mHeadedFor)
      {
         mBody3->Head(heading * kPi / 180.0, std::max(0.1, std::fabs(heading - mHeadedFor) / kTurnRate));
         mHeadedFor = heading;
      }
      if (!anyGround && Elapsed() >= mStyledAt)
      {
         mStyledAt = Elapsed() + kStyleStep;
         const double want[2] = { pace, mood }, most = kStyleRate * kStyleStep;
         double moved = 0.0;
         for (int k = 0; k < 2; k++)
         {
            const double by = std::clamp(want[k] - mStyle[k], -most, most);
            mStyle[k] += by, moved += std::fabs(by);
         }
         if (moved > 1e-6)
            mBody3->Learn(Walker::Styled(mStyle[0], mStyle[1]));
      }
      mBody3->Step();
   }

   MoveLimbs(passed);

   std::vector<float> look = { (float)Elapsed(), (float)body, hands, mouth, gazeX, gazeY, blink ? 1.0f : 0.0f, breath, sideways ? 1.0f : 0.0f, getUp ? 1.0f : 0.0f, stay ? 1.0f : 0.0f, showMuscles ? 1.0f : 0.0f, showGround ? 1.0f : 0.0f, bulge, slope, stairs, (float)stairCount };
   for (const float* c : { skin, muscle, ground, iris })
      look.insert(look.end(), c, c + 3);
   if (look != mShown)
   {
      mShown = look;
      Skin();
   }
}

void WalkerNode::Skin()
{
   using namespace Walker;
   const Stance p = Stand();
   const Walker::Ground land = Land();
   mMesh.vertices.clear();
   mMesh.indices.clear();
   mMesh.vertexColor.clear();

   // Staying in place, the figure keeps its height above the ground's own rise.
   double home = 0.0, aside = 0.0, rise = 0.0;
   if (Stays())
   {
      home = p.at.x, aside = p.at.z;
      const double past = std::max(0.0, p.at.x - land.from);
      rise = land.steps > 0 ? std::min(past / land.stepRun, (double)land.steps) * land.stepRise : past * land.slope;
   }
   const Vec3 hips = { p.at.x - home, p.at.y - rise, p.at.z - aside };

   if (body > 0)
      OneSkin(p, hips);
   else
   {
   Painter paint{ mMesh, {}, {}, showMuscles };
   for (int k = 0; k < 3; k++)
      paint.skin[k] = Linear(skin[k]), paint.muscle[k] = Linear(muscle[k]);

   float glute = 0.0f;
   for (int l = 0; l < 2; l++)
   {
      const double* on = p.active[l];
      auto pull = [&](int m) { return (float)on[m]; };
      auto swell = [&](int m) { return 1.0f + 0.35f * bulge * (float)on[m]; };
      glute = std::max(glute, pull(GLU));

      paint.Limb(hips + p.hip[l], p.leg[l][0], Fill({ { -0.09f, 0.0f, 0.0f, 0.0f, pull(HFL), pull(GLU) },
                                       { -0.04f, 0.075f, 0.085f * swell(GLU), 0.075f, pull(HFL), pull(GLU) },
                                       { 0.06f, 0.088f * swell(HFL), 0.105f * swell(GLU), 0.09f, pull(HFL), pull(GLU) },
                                       { 0.20f, 0.088f * swell(VAS), 0.078f * swell(HAM), 0.082f, pull(VAS), pull(HAM) },
                                       { 0.34f, 0.070f * swell(VAS), 0.060f * swell(HAM), 0.064f, pull(VAS), pull(HAM) },
                                       { 0.44f, 0.055f, 0.048f, 0.052f, 0.3f * pull(VAS), 0.3f * pull(HAM) },
                                       { 0.51f, 0.056f, 0.044f, 0.050f, 0.0f, 0.0f },
                                       { 0.56f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f } }, 34));
      const float calf = std::max(pull(SOL), pull(GAS));
      paint.Limb(hips + p.knee[l], p.leg[l][1], Fill({ { -0.05f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
                                        { 0.0f, 0.050f, 0.044f, 0.048f, 0.0f, 0.0f },
                                        { 0.13f, 0.046f * swell(TA), 0.074f * (1.0f + 0.35f * bulge * calf), 0.056f, pull(TA), calf },
                                        { 0.26f, 0.038f * swell(TA), 0.054f * (1.0f + 0.2f * bulge * calf), 0.044f, pull(TA), calf },
                                        { 0.40f, 0.030f, 0.032f, 0.030f, 0.3f * pull(TA), 0.4f * calf },
                                        { 0.48f, 0.034f, 0.040f, 0.034f, 0.0f, 0.0f },
                                        { 0.53f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f } }, 30));
      // The foot lies along its own bone, the sole a fixed way under the ankle.
      paint.Limb(hips + p.ankle[l], p.leg[l][2], Fill({ { -0.075f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
                                        { -0.045f, 0.012f, kAnkle, 0.032f, 0.0f, 0.0f },
                                        { 0.01f, 0.030f, kAnkle, 0.036f, 0.0f, 0.0f },
                                        { 0.08f, 0.002f, kAnkle, 0.042f, 0.0f, 0.0f },
                                        { 0.15f, -0.026f, kAnkle, 0.046f, 0.0f, 0.0f },
                                        { 0.20f, -0.036f, kAnkle, 0.038f, 0.0f, 0.0f },
                                        { 0.225f, -0.05f, 0.052f, 0.0f, 0.0f, 0.0f } }, 24));
   }

   const Vec3 up = p.trunk.along;
   // Upwards the front is on the other side of the bone.
   paint.Limb(hips, p.trunk, Fill({ { -0.10f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
                                    { -0.03f, 0.10f * (1.0f + 0.15f * bulge * glute), 0.095f, 0.155f, 0.7f * glute, 0.0f },
                                    { 0.06f, 0.095f, 0.095f, 0.165f, 0.2f * glute, 0.0f },
                                    { 0.18f, 0.080f, 0.090f, 0.135f, 0.0f, 0.0f },
                                    { 0.34f, 0.105f, 0.105f, 0.165f, 0.0f, 0.0f },
                                    { 0.46f, 0.090f, 0.085f, 0.185f, 0.0f, 0.0f },
                                    { 0.52f, 0.055f, 0.050f, 0.110f, 0.0f, 0.0f },
                                    { 0.555f, 0.050f, 0.050f, 0.055f, 0.0f, 0.0f },
                                    { 0.63f, 0.050f, 0.050f, 0.050f, 0.0f, 0.0f } }, 40));
   paint.Limb(hips + up * 0.60, p.trunk, Fill({ { -0.02f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
                                                      { 0.03f, 0.055f, 0.085f, 0.055f, 0.0f, 0.0f },
                                                      { 0.12f, 0.092f, 0.095f, 0.075f, 0.0f, 0.0f },
                                                      { 0.19f, 0.082f, 0.080f, 0.068f, 0.0f, 0.0f },
                                                      { 0.245f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f } }, 24));

   const auto hang = [&](double angle) {
      const Part& t = p.trunk;
      if (!Aside())
         return Flat(Down(angle));
      const Vec3 front = t.ahead * -1.0;
      return Part{ front * std::sin(angle) + up * -std::cos(angle), front * std::cos(angle) + up * std::sin(angle), t.side };
   };
   for (int l = 0; l < 2; l++)
   {
      // Not simulated: each arm swings with the leg across from it.
      const double swing = 0.75 * p.swing[1 - l] - 0.12;
      const Vec3 shoulder = hips + up * 0.46 + p.trunk.side * (p.hip[l].z * p.trunk.side.z + p.hip[l].x * p.trunk.side.x > 0.0 ? kShoulderWide : -kShoulderWide);
      const double own = p.arms.own, bent = 0.30 + 0.35 * std::max(0.0, swing);
      const double upper = swing + own * (p.arms.swing[l] - swing), lower = upper + bent + own * (p.arms.bend[l] - bent);
      const Part arm = hang(upper), fore = hang(lower);
      const Vec3 elbow = shoulder + arm.along * 0.29;
      paint.Limb(shoulder, arm, Fill({ { -0.055f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
                                          { 0.01f, 0.055f, 0.055f, 0.048f, 0.0f, 0.0f },
                                          { 0.13f, 0.046f, 0.044f, 0.040f, 0.0f, 0.0f },
                                          { 0.27f, 0.034f, 0.036f, 0.034f, 0.0f, 0.0f },
                                          { 0.32f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f } }, 22));
      paint.Limb(elbow, fore, Fill({ { -0.035f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
                                        { 0.0f, 0.034f, 0.036f, 0.034f, 0.0f, 0.0f },
                                        { 0.08f, 0.038f, 0.038f, 0.034f, 0.0f, 0.0f },
                                        { 0.23f, 0.024f, 0.024f, 0.021f, 0.0f, 0.0f },
                                        { 0.30f, 0.036f, 0.034f, 0.019f, 0.0f, 0.0f },
                                        { 0.40f, 0.024f, 0.022f, 0.015f, 0.0f, 0.0f },
                                        { 0.425f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f } }, 26));
   }

   Normals(mMesh);
   }

   if (showGround && standsOn == nullptr)
   {
      const float half = sideways ? kHalfField : kHalfPath, middle = (float)(p.at.z - aside);
      // A path with the very shape the feet stand on; each riser gets its own two edges.
      std::vector<Spot> edge;
      const double a = std::floor((p.at.x - (sideways ? kBefore : kBehind)) / kGrain) * kGrain;
      for (double x = a; x <= p.at.x + kBefore; x += kGrain)
      {
         const double h = land.Height(x);
         if (!edge.empty() && land.steps > 0 && std::fabs(h - (edge.back().y + rise)) > 1e-4)
         {
            double lo = x - kGrain, hi = x;
            for (int k = 0; k < 24; k++)
            {
               const double m = 0.5 * (lo + hi);
               (std::fabs(land.Height(m) - h) < 1e-4 ? hi : lo) = m;
            }
            edge.push_back({ (float)(hi - home), edge.back().y });
            edge.push_back({ (float)(hi - home), (float)(h - rise) });
         }
         edge.push_back({ (float)(x - home), (float)(h - rise) });
      }
      const float colour[3] = { Linear(ground[0]), Linear(ground[1]), Linear(ground[2]) };
      for (size_t i = 0; i + 1 < edge.size(); i++)
      {
         const Spot s = edge[i], e = edge[i + 1];
         const float dx = e.x - s.x, dy = e.y - s.y, l = std::sqrt(dx * dx + dy * dy);
         if (l < 1e-7f)
            continue;
         const unsigned int base = (unsigned int)mMesh.vertices.size();
         for (const Spot& q : { s, e })
            for (const float z : { middle - half, middle + half })
            {
               Vertex v;
               v.px = q.x, v.py = q.y, v.pz = z;
               v.nx = -dy / l, v.ny = dx / l, v.nz = 0.0f;
               v.u = q.x + (float)home, v.v = z + (float)aside;
               mMesh.vertices.push_back(v);
               mMesh.vertexColor.insert(mMesh.vertexColor.end(), colour, colour + 3);
            }
         for (const unsigned int k : { 0u, 1u, 2u, 1u, 3u, 2u })
            mMesh.indices.push_back(base + k);
      }
   }
   mRevision = NextMeshRevision();
}

// The walker's legs and trunk laid under one skin (core/Figure.h). The arms are
// not simulated: each swings with the leg across from it, and the chest turns
// a little against the hips, as it does in a walk.
void WalkerNode::OneSkin(const Stance& p, const Walker::Vec3& hips)
{
   using namespace Figure;
   const int detail = std::clamp(body, 1, 3) - 1;
   Figure::Pose pose = Standing();
   Figure::State state;
   state.bulge = bulge;
   const auto vec = [](const Vec3& v) { return Vec{ (float)v.x, (float)v.y, (float)v.z }; };
   const auto about = [&](int bone, const Vec& axis, double angle) {
      float m[9];
      About(m, axis, (float)angle);
      Turn(pose, bone, m);
   };
   // A bone's own axes, from where it lies: x to its front, y up it, z to its right.
   const auto lay = [](Place& at, const Vec3& front, const Vec3& up, const Vec3& side) {
      const float m[9] = { (float)front.x, (float)up.x, (float)side.x, (float)front.y, (float)up.y, (float)side.y, (float)front.z, (float)up.z, (float)side.z };
      std::copy(m, m + 9, at.turn);
   };
   const Vec3 up = p.trunk.along, front = p.trunk.ahead * -1.0, right = p.trunk.side;

   Place trunk;
   lay(trunk, front, up, right);
   Turn(pose, kHips, trunk.turn);
   const Vec middle{ (float)hips.x, (float)hips.y + (kSole - kAnkle), (float)hips.z };
   for (Place& b : pose)
      b.at = { b.at.x + middle.x, b.at.y + middle.y, b.at.z + middle.z };

   int leg[2] = { 0, 1 };                // the walker's leg on each side of the figure
   const auto aside = [&](int l) { return p.hip[l].x * right.x + p.hip[l].y * right.y + p.hip[l].z * right.z; };
   if (aside(0) > aside(1))
      std::swap(leg[0], leg[1]);
   const double twist = 0.12 * (p.swing[leg[kLeft]] - p.swing[leg[kRight]]);
   about(kChest, vec(up), twist);
   about(kHead, vec(up), -twist);
   about(kHead, vec(right), std::clamp(0.7 * std::asin(std::clamp(front.y * -1.0, -1.0, 1.0)), -kNeck, kNeck));

   const float ankleUp = kSole - kAnkle;
   for (const Side side : { kLeft, kRight })
   {
      const int l = leg[side];
      const auto from = [&](const Vec3& q) { return Vec{ (float)(hips.x + q.x), (float)(hips.y + q.y) + ankleUp, (float)(hips.z + q.z) }; };
      Place &thigh = pose[Of(side, kThigh)], &knee = pose[Of(side, kKnee)], &shank = pose[Of(side, kShank)], &foot = pose[Of(side, kFoot)];
      const Part *t = &p.leg[l][0], *s = &p.leg[l][1], *f = &p.leg[l][2];
      thigh.at = from(p.hip[l]), knee.at = shank.at = from(p.knee[l]), foot.at = from(p.ankle[l]);
      lay(thigh, t->ahead, t->along * -1.0, t->side);
      lay(shank, s->ahead, s->along * -1.0, s->side);
      lay(foot, f->along, f->ahead, f->side);
      // The kneecap lies halfway between the two.
      const auto unit = [](const Vec3& v) { return v * (1.0 / std::max(1e-6, std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z))); };
      lay(knee, unit(t->ahead + s->ahead), unit(t->along + s->along) * -1.0, unit(t->side + s->side));

      const double walk = 0.75 * p.swing[1 - l] - 0.12, bent = 0.30 + 0.35 * std::max(0.0, walk);
      const double swing = walk + p.arms.own * (p.arms.swing[l] - walk), bend = bent + p.arms.own * (p.arms.bend[l] - bent);
      const Vec hinge = vec(right);
      about(Of(side, kArm), vec(front), side == kRight ? -0.05 : 0.05);
      about(Of(side, kArm), hinge, swing);
      about(Of(side, kElbow), hinge, 0.5 * bend);
      about(Of(side, kFore), hinge, bend);
      for (int k = 2; k < 10; k++)       // the fingers hang half closed
         about(Of(side, kFinger + k), vec(front), side == kRight ? kCurl * hands : -kCurl * hands);
      for (int m = 0; m < Walker::kMuscles3; m++)
         state.active[side][m] = (float)p.active[l][m];
   }

   about(kJaw, vec(right), -kJawOpen * std::clamp(mouth, 0.0f, 1.0f));
   state.active[kLeft][kMouth] = state.active[kRight][kMouth] = std::clamp(mouth, 0.0f, 1.0f);
   const double now = Elapsed();
   // Breath comes faster while the legs work harder.
   double work = 0.0;
   for (const Side side : { kLeft, kRight })
      for (int m = 0; m < Walker::kMuscles3; m++)
         work += state.active[side][m] / (2.0 * Walker::kMuscles3);
   pose[kChest].scale = (float)(1.0 + breath * (0.008 + 0.02 * work) * std::sin(2.0 * kPi * now / kBreathEvery));
   if (blink)
   {
      const long long turnOf = (long long)std::floor(now / kBlinkEvery);
      const double since = now - (turnOf + 0.8 * Chance(turnOf, 0)) * kBlinkEvery;
      if (since > 0.0 && since < kBlinkTakes)
         state.lids = (float)std::sin(kPi * since / kBlinkTakes);
      // The eyes never rest quite still.
      const long long glance = (long long)std::floor(now / kGlanceEvery);
      state.gaze[0] = (float)(0.10 * (Chance(glance, 1) - 0.5)), state.gaze[1] = (float)(0.05 * (Chance(glance, 2) - 0.5));
   }
   state.gaze[0] += gazeX * kPi / 180.0f, state.gaze[1] += gazeY * kPi / 180.0f;

   std::vector<Figure::Point> points;
   std::vector<float> glow;
   Lay(detail, pose, state, points, &glow);
   const Figure::Skin& grown = Grown(detail);
   float plain[3], pulling[3], eyes[3];
   for (int k = 0; k < 3; k++)
      plain[k] = Linear(skin[k]), pulling[k] = Linear(muscle[k]), eyes[k] = Linear(iris[k]);
   mMesh.indices = grown.triangles;
   mMesh.vertices.resize(points.size());
   mMesh.vertexColor.resize(points.size() * 3);
   for (size_t i = 0; i < points.size(); i++)
   {
      Vertex& v = mMesh.vertices[i];
      const Figure::Point& q = points[i];
      v.px = q.at.x, v.py = q.at.y, v.pz = q.at.z;
      v.nx = q.normal.x, v.ny = q.normal.y, v.nz = q.normal.z;
      v.u = std::atan2(grown.bind[i].z, grown.bind[i].x) / (2.0f * kPi) + 0.5f;
      v.v = grown.bind[i].y;
      const float pull = showMuscles ? std::clamp(glow[i], 0.0f, 1.0f) : 0.0f;
      for (int k = 0; k < 3; k++)
         mMesh.vertexColor[i * 3 + k] = glow[i] == kWhite ? kEyeWhite : glow[i] == kIris ? eyes[k] : glow[i] == kPupil ? kPupilBlack : glow[i] == kInside ? (k == 0 ? kThroat : kPupilBlack) : glow[i] == kLips ? plain[k] * kLipTone[k] : plain[k] + (pulling[k] - plain[k]) * pull;
   }
}

const Mesh& WalkerNode::GetMesh()
{
   static const Mesh kEmpty;
   return bypassed ? kEmpty : mMesh;
}

Mat4 WalkerNode::GetModelMatrix() const
{
   return Mat4::Multiply(Mat4::Translation(posX, posY + (standsOn ? mLift * size : 0.0f), posZ), Mat4::Multiply(Mat4::RotationY(turn * kPi / 180.0f), Mat4::Scale(size, size, size)));
}

Material WalkerNode::GetMaterial() const
{
   Material m;
   m.color[0] = m.color[1] = m.color[2] = 1.0f;
   m.metallic = 0.0f;
   m.roughness = roughness;
   return m;
}

unsigned long long WalkerNode::MaterialRevision() const
{
   return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
}
