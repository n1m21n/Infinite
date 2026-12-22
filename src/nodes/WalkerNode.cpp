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
   constexpr float kBehind = 3.0f, kBefore = 5.0f, kHalfPath = 0.6f, kGrain = 0.05f;

   float Linear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }

   struct Spot { float x, y; };

   // One slice of a body part, square to its bone: how far it reaches to the
   // front, the back and the sides, and how hard the muscle there pulls.
   struct Slice { float at, front, back, side, pullFront, pullBack; };

   struct Painter
   {
      Mesh& mesh;
      float skin[3], muscle[3];
      bool show;

      // Skin over the slices, from `from` along the unit direction `d`; the
      // front is a quarter turn ahead of it.
      void Limb(Spot from, Spot d, float z, const std::vector<Slice>& slices)
      {
         const Spot ahead = { -d.y, d.x };
         const unsigned int base = (unsigned int)mesh.vertices.size();
         for (const Slice& s : slices)
            for (int k = 0; k < kAround; k++)
            {
               const float a = 2.0f * kPi * k / kAround, c = std::cos(a), w = std::sin(a);
               const float out = c * (c > 0 ? s.front : s.back);
               Vertex v;
               v.px = from.x + d.x * s.at + ahead.x * out;
               v.py = from.y + d.y * s.at + ahead.y * out;
               v.pz = z + w * s.side;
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

   Spot Down(double angle) { return { (float)std::sin(angle), (float)-std::cos(angle) }; }
   Spot Along(Spot from, Spot d, float far) { return { from.x + d.x * far, from.y + d.y * far }; }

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
   mBody = std::make_unique<Walker::Body>(Walker::Person(), Land());
   mStartedOn[0] = slope, mStartedOn[1] = stairs, mStartedOn[2] = (float)stairCount;
   mAccumulator = mDownFor = 0.0;
   mNextPush = pushEvery;
}

void WalkerNode::Restart()
{
   mBody.reset();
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
   if (!mBody || mLastBeats < 0.0 || beats < mLastBeats || mStartedOn[0] != slope || mStartedOn[1] != stairs || mStartedOn[2] != (float)stairCount)
      Start();
   else
      mAccumulator += std::min((beats - mLastBeats) * 60.0 / std::max(1.0, (double)tr.Tempo()), kMaxCatchUp) * std::max(0.0f, speed);
   mLastBeats = beats;

   while (mAccumulator >= Walker::kStep)
   {
      mAccumulator -= Walker::kStep;
      if (mBody->Fallen())
      {
         if ((mDownFor += Walker::kStep) < kLies)
            continue;
         Start();
         break;
      }
      if (push != 0.0f && pushEvery > 0.0f && mBody->Time() >= mNextPush)
      {
         mBody->Shove(push, kShove);
         mNextPush = mBody->Time() + pushEvery;
      }
      mBody->Step();
   }

   std::vector<float> look = { (float)mBody->Time(), stay ? 1.0f : 0.0f, showMuscles ? 1.0f : 0.0f, showGround ? 1.0f : 0.0f, bulge, slope, stairs, (float)stairCount };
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
   const Pose p = mBody->Now();
   const Walker::Ground land = Land();
   mMesh.vertices.clear();
   mMesh.indices.clear();
   mMesh.vertexColor.clear();

   // Staying in place, the figure keeps its height above the ground's own rise.
   double home = 0.0, rise = 0.0;
   if (stay)
   {
      home = p.x;
      const double past = std::max(0.0, p.x - land.from);
      rise = land.steps > 0 ? std::min(past / land.stepRun, (double)land.steps) * land.stepRise : past * land.slope;
   }
   const Spot hip = { (float)(p.x - home), (float)(p.y - rise) };

   Painter paint{ mMesh, {}, {}, showMuscles };
   for (int k = 0; k < 3; k++)
      paint.skin[k] = Linear(skin[k]), paint.muscle[k] = Linear(muscle[k]);

   float glute = 0.0f;
   for (int l = 0; l < 2; l++)
   {
      const float z = l == 0 ? kHipWide : -kHipWide;
      const double* on = p.active[l];
      auto pull = [&](int m) { return (float)on[m]; };
      auto swell = [&](int m) { return 1.0f + 0.35f * bulge * (float)on[m]; };
      glute = std::max(glute, pull(GLU));

      const Spot thigh = Down(p.leg[l][kThigh]), shank = Down(p.leg[l][kShank]), foot = Down(p.leg[l][kFoot]);
      const Spot knee = Along(hip, thigh, 0.5f), ankle = Along(knee, shank, 0.5f);
      paint.Limb(hip, thigh, z, Fill({ { -0.09f, 0.0f, 0.0f, 0.0f, pull(HFL), pull(GLU) },
                                       { -0.04f, 0.075f, 0.085f * swell(GLU), 0.075f, pull(HFL), pull(GLU) },
                                       { 0.06f, 0.088f * swell(HFL), 0.105f * swell(GLU), 0.09f, pull(HFL), pull(GLU) },
                                       { 0.20f, 0.088f * swell(VAS), 0.078f * swell(HAM), 0.082f, pull(VAS), pull(HAM) },
                                       { 0.34f, 0.070f * swell(VAS), 0.060f * swell(HAM), 0.064f, pull(VAS), pull(HAM) },
                                       { 0.44f, 0.055f, 0.048f, 0.052f, 0.3f * pull(VAS), 0.3f * pull(HAM) },
                                       { 0.51f, 0.056f, 0.044f, 0.050f, 0.0f, 0.0f },
                                       { 0.56f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f } }, 34));
      const float calf = std::max(pull(SOL), pull(GAS));
      paint.Limb(knee, shank, z, Fill({ { -0.05f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
                                        { 0.0f, 0.050f, 0.044f, 0.048f, 0.0f, 0.0f },
                                        { 0.13f, 0.046f * swell(TA), 0.074f * (1.0f + 0.35f * bulge * calf), 0.056f, pull(TA), calf },
                                        { 0.26f, 0.038f * swell(TA), 0.054f * (1.0f + 0.2f * bulge * calf), 0.044f, pull(TA), calf },
                                        { 0.40f, 0.030f, 0.032f, 0.030f, 0.3f * pull(TA), 0.4f * calf },
                                        { 0.48f, 0.034f, 0.040f, 0.034f, 0.0f, 0.0f },
                                        { 0.53f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f } }, 30));
      // The foot lies along its own bone, the sole a fixed way under the ankle.
      paint.Limb(ankle, foot, z, Fill({ { -0.075f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
                                        { -0.045f, 0.012f, kAnkle, 0.032f, 0.0f, 0.0f },
                                        { 0.01f, 0.030f, kAnkle, 0.036f, 0.0f, 0.0f },
                                        { 0.08f, 0.002f, kAnkle, 0.042f, 0.0f, 0.0f },
                                        { 0.15f, -0.026f, kAnkle, 0.046f, 0.0f, 0.0f },
                                        { 0.20f, -0.036f, kAnkle, 0.038f, 0.0f, 0.0f },
                                        { 0.225f, -0.05f, 0.052f, 0.0f, 0.0f, 0.0f } }, 24));
   }

   const Spot up = { (float)std::sin(p.lean), (float)std::cos(p.lean) };
   // Upwards the front is on the other side of the bone.
   paint.Limb(hip, up, 0.0f, Fill({ { -0.10f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
                                    { -0.03f, 0.10f * (1.0f + 0.15f * bulge * glute), 0.095f, 0.155f, 0.7f * glute, 0.0f },
                                    { 0.06f, 0.095f, 0.095f, 0.165f, 0.2f * glute, 0.0f },
                                    { 0.18f, 0.080f, 0.090f, 0.135f, 0.0f, 0.0f },
                                    { 0.34f, 0.105f, 0.105f, 0.165f, 0.0f, 0.0f },
                                    { 0.46f, 0.090f, 0.085f, 0.185f, 0.0f, 0.0f },
                                    { 0.52f, 0.055f, 0.050f, 0.110f, 0.0f, 0.0f },
                                    { 0.555f, 0.050f, 0.050f, 0.055f, 0.0f, 0.0f },
                                    { 0.63f, 0.050f, 0.050f, 0.050f, 0.0f, 0.0f } }, 40));
   paint.Limb(Along(hip, up, 0.60f), up, 0.0f, Fill({ { -0.02f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
                                                      { 0.03f, 0.055f, 0.085f, 0.055f, 0.0f, 0.0f },
                                                      { 0.12f, 0.092f, 0.095f, 0.075f, 0.0f, 0.0f },
                                                      { 0.19f, 0.082f, 0.080f, 0.068f, 0.0f, 0.0f },
                                                      { 0.245f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f } }, 24));

   const Spot shoulder = Along(hip, up, 0.46f);
   for (int l = 0; l < 2; l++)
   {
      // Not simulated: each arm swings with the leg across from it.
      const double swing = 0.75 * p.leg[1 - l][kThigh] - 0.12;
      const float z = l == 0 ? kShoulderWide : -kShoulderWide;
      const Spot arm = Down(swing), fore = Down(swing + 0.30 + 0.35 * std::max(0.0, swing));
      const Spot elbow = Along(shoulder, arm, 0.29f);
      paint.Limb(shoulder, arm, z, Fill({ { -0.055f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
                                          { 0.01f, 0.055f, 0.055f, 0.048f, 0.0f, 0.0f },
                                          { 0.13f, 0.046f, 0.044f, 0.040f, 0.0f, 0.0f },
                                          { 0.27f, 0.034f, 0.036f, 0.034f, 0.0f, 0.0f },
                                          { 0.32f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f } }, 22));
      paint.Limb(elbow, fore, z, Fill({ { -0.035f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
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
      // A path with the very shape the feet stand on; each riser gets its own two edges.
      std::vector<Spot> edge;
      const double a = std::floor((p.x - kBehind) / kGrain) * kGrain;
      for (double x = a; x <= p.x + kBefore; x += kGrain)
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
            for (const float z : { -kHalfPath, kHalfPath })
            {
               Vertex v;
               v.px = q.x, v.py = q.y, v.pz = z;
               v.nx = -dy / l, v.ny = dx / l, v.nz = 0.0f;
               v.u = q.x + (float)home, v.v = z;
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
