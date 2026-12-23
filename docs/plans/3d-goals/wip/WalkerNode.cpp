#include "WalkerNode.h"

#include <algorithm>
#include <cmath>

#include "Transport.h"

namespace
{
   constexpr double kMaxCatchUp = 0.25;
   constexpr double kShove = 0.1;           // seconds a push lasts
   constexpr double kLies = 1.0;            // seconds it stays down before it starts again
   constexpr int kAround = 20;              // points around a limb
   constexpr float kPi = 3.14159265f;
   constexpr float kHipWide = 0.095f, kShoulderWide = 0.20f;
   constexpr float kAnkle = 0.06f;          // sole to ankle
   constexpr float kBehind = 3.0f, kBefore = 5.0f, kHalfPath = 0.6f, kHalfField = 4.0f, kGrain = 0.05f;
   constexpr double kTurnRate = 30.0;       // degrees a second, as it was trained

   float Linear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }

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

struct WalkerNode::Stance
{
   Vec3 at;                              // the hips, on the ground's own coordinates
   Vec3 hip[2], knee[2], ankle[2];       // from there
   Part leg[2][3], trunk;                // thigh, shank, foot
   double swing[2] = {};                 // each thigh forward of the trunk's plumb line, radians
   double active[2][Walker::kMuscles] = {};
};

WalkerNode::Stance WalkerNode::Stand() const
{
   using namespace Walker;
   Stance s;
   if (mBody3)
   {
      const Pose3 p = mBody3->Now();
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
         std::copy(p.active[l], p.active[l] + kMuscles, s.active[l]);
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
   if (stairs > 0.0f)
   {
      g.stepRise = stairs;
      g.steps = std::max(1, stairCount);
   }
   else
      g.slope = std::tan(slope * kPi / 180.0f);
   return g;
}

void WalkerNode::Start()
{
   mBody.reset();
   mBody3.reset();
   if (sideways)
      mBody3 = std::make_unique<Walker::Body3>(Walker::Person3(), Land());
   else
      mBody = std::make_unique<Walker::Body>(Walker::Person(), Land());
   mHeadedFor = 0.0f;
   mPace = 1.0, mStepTook = 0.0, mLastLanding = -1.0;
   mWasDown[0] = mWasDown[1] = false;
   mStartedOn[0] = slope, mStartedOn[1] = stairs, mStartedOn[2] = (float)stairCount, mStartedOn[3] = sideways ? 1.0f : 0.0f;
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
      const double shown = mStepTook / std::max(1e-3, (double)speed) * std::sqrt(std::max(0.05f, size));
      const double beat = 60.0 / std::max(1.0, tempo);
      const double span = std::exp2(std::round(std::log2(shown / beat)));       // beats a step takes
      const double off = beats / span - std::round(beats / span);              // late, as a share of a step
      mPace = std::clamp(shown / (span * beat) * (1.0 + 0.5 * off), 0.6, 1.6);
   }
   mLastLanding = now;
}

void WalkerNode::Restart()
{
   mBody.reset();
   mBody3.reset();
   mLastBeats = -1.0;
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
   if ((!mBody && !mBody3) || mLastBeats < 0.0 || beats < mLastBeats || mStartedOn[0] != slope || mStartedOn[1] != stairs || mStartedOn[2] != (float)stairCount || mStartedOn[3] != (sideways ? 1.0f : 0.0f))
      Start();
   else
      mAccumulator += std::min((beats - mLastBeats) * 60.0 / std::max(1.0, (double)tr.Tempo()), kMaxCatchUp) * std::max(0.0f, speed) / std::sqrt(std::max(0.05f, size)) * (onBeat ? mPace : 1.0);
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
      if (Fallen())
      {
         if ((mDownFor += Walker::kStep) < kLies)
            continue;
         Start();
         break;
      }
      const bool shove = (push != 0.0f || (sideways && pushSide != 0.0f)) && pushEvery > 0.0f && Elapsed() >= mNextPush;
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
      if (heading != mHeadedFor)
      {
         mBody3->Head(heading * kPi / 180.0, std::max(0.1, std::fabs(heading - mHeadedFor) / kTurnRate));
         mHeadedFor = heading;
      }
      mBody3->Step();
   }

   std::vector<float> look = { (float)Elapsed(), sideways ? 1.0f : 0.0f, stay ? 1.0f : 0.0f, showMuscles ? 1.0f : 0.0f, showGround ? 1.0f : 0.0f, bulge, slope, stairs, (float)stairCount };
   for (const float* c : { skin, muscle, ground })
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
   if (stay)
   {
      home = p.at.x, aside = p.at.z;
      const double past = std::max(0.0, p.at.x - land.from);
      rise = land.steps > 0 ? std::min(past / land.stepRun, (double)land.steps) * land.stepRise : past * land.slope;
   }
   const Vec3 hips = { p.at.x - home, p.at.y - rise, p.at.z - aside };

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
      if (!sideways)
         return Flat(Down(angle));
      const Vec3 front = t.ahead * -1.0;
      return Part{ front * std::sin(angle) + up * -std::cos(angle), front * std::cos(angle) + up * std::sin(angle), t.side };
   };
   for (int l = 0; l < 2; l++)
   {
      // Not simulated: each arm swings with the leg across from it.
      const double swing = 0.75 * p.swing[1 - l] - 0.12;
      const Vec3 shoulder = hips + up * 0.46 + p.trunk.side * (p.hip[l].z * p.trunk.side.z + p.hip[l].x * p.trunk.side.x > 0.0 ? kShoulderWide : -kShoulderWide);
      const Part arm = hang(swing), fore = hang(swing + 0.30 + 0.35 * std::max(0.0, swing));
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

   if (showGround)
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

const Mesh& WalkerNode::GetMesh()
{
   static const Mesh kEmpty;
   return bypassed ? kEmpty : mMesh;
}

Mat4 WalkerNode::GetModelMatrix() const
{
   return Mat4::Multiply(Mat4::Translation(posX, posY, posZ), Mat4::Multiply(Mat4::RotationY(turn * kPi / 180.0f), Mat4::Scale(size, size, size)));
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
