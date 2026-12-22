#include "nodes/WindFieldNode.h"

#include "core/Transport.h"

#include <algorithm>
#include <cmath>
#include <cstring>

const std::vector<std::string>& WindFieldNode::AxisNames()
{
   static const std::vector<std::string> kNames = { "x", "y", "z" };
   return kNames;
}

Material WindFieldNode::GetMaterial() const
{
   Material m;
   m.color[0] = 0.55f; m.color[1] = 0.8f; m.color[2] = 0.95f;
   m.roughness = 0.6f;
   return m;
}

simshared::WindField WindFieldNode::Field() const
{
   using namespace simshared;
   float3 d(dirX, dirY, dirZ);
   const float len = length(d);
   d = len > 1e-5f ? d * (strength / len) : float3(0.0f);
   WindField f;
   f.push = float4(d.x, d.y, d.z, std::max(0.0f, gusts));
   f.centre = float4(posX, posY, posZ, std::max(0.0f, radius));
   f.axis = float4(vortexAxis == kAxisX ? 1.0f : 0.0f, vortexAxis == kAxisY ? 1.0f : 0.0f, vortexAxis == kAxisZ ? 1.0f : 0.0f, vortex);
   f.noise = float4(std::max(0.0f, turbulence), 1.0f / std::max(0.05f, swirlSize), drift, std::max(0.0f, gustRate));
   f.more = float4(pull, std::floor(std::fabs(seed) * 100.0f), 0.0f, 0.0f);
   return f;
}

void WindFieldNode::AppendWind(std::vector<simshared::WindField>& out, int depth)
{
   if (!bypassed && out.size() < (size_t)SimForces::kMaxFields)
      out.push_back(Field());
   if (depth < SimForces::kMaxFields)
      if (auto* next = dynamic_cast<IWindSource*>(more))
         next->AppendWind(out, depth + 1);
}

const Mesh& WindFieldNode::GetMesh()
{
   static const Mesh kEmpty;
   return bypassed ? kEmpty : mMesh;
}

void WindFieldNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   if (auto* upstream = dynamic_cast<INode*>(more))
      upstream->CookIfNeeded(frameId);
   if (bypassed)
      return;

   using namespace simshared;
   std::vector<WindField> fields;
   AppendWind(fields, 0);
   const float bpm = std::max(1.0f, Transport::Instance().Tempo());
   const double seconds = Transport::Instance().Beats() * 60.0 / (double)bpm;
   unsigned long long stamp = SimForces::Hash(fields);
   unsigned long long bits = 0;
   std::memcpy(&bits, &seconds, sizeof bits);
   stamp ^= bits * 0x9E3779B97F4A7C15ULL;
   if (mRevision != 0 && stamp == mShown)
      return;
   mShown = stamp;

   // A 5 x 5 x 5 block of thin arrows, longer where the wind is stronger.
   constexpr int kSide = 5;
   const float reach = radius > 0.0f ? radius : 1.5f;
   const float gap = 2.0f * reach / (float)kSide;
   const WindUse use = SimForces::Use(fields, seconds);
   mMesh.vertices.clear();
   mMesh.indices.clear();
   for (int i = 0; i < kSide * kSide * kSide; i++)
   {
      const float3 at = float3(posX, posY, posZ) + float3((float)(i % kSide) - 2.0f, (float)(i / kSide % kSide) - 2.0f, (float)(i / (kSide * kSide)) - 2.0f) * gap;
      const float3 push = windAt(fields.data(), use, at);
      const float size = length(push);
      if (size < 1e-3f)
         continue;
      const float3 way = push / size;
      const float3 other = std::fabs(way.y) < 0.9f ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
      float3 sideA = cross(way, other);
      sideA = sideA / length(sideA);
      const float3 sideB = cross(way, sideA);
      const float len = gap * 0.9f * size / (size + 4.0f) + gap * 0.05f;
      const float wide = gap * 0.045f;
      const float3 tip = at + way * (len * 0.5f);
      const float3 tail = at - way * (len * 0.5f);
      const unsigned int base = (unsigned int)mMesh.vertices.size();
      for (int k = 0; k < 4; k++)
      {
         const float3 out = k == 0 ? sideA : k == 1 ? sideB : k == 2 ? sideA * -1.0f : sideB * -1.0f;
         Vertex v;
         v.nx = out.x; v.ny = out.y; v.nz = out.z;
         const float3 p = tail + out * wide;
         v.px = p.x; v.py = p.y; v.pz = p.z;
         mMesh.vertices.push_back(v);
      }
      Vertex point;
      point.px = tip.x; point.py = tip.y; point.pz = tip.z;
      point.nx = way.x; point.ny = way.y; point.nz = way.z;
      mMesh.vertices.push_back(point);
      for (unsigned int k = 0; k < 4; k++)
      {
         const unsigned int next = (k + 1) % 4;
         mMesh.indices.insert(mMesh.indices.end(), { base + k, base + next, base + 4 });
      }
      mMesh.indices.insert(mMesh.indices.end(), { base, base + 2, base + 1, base, base + 3, base + 2 });
   }
   mRevision = NextMeshRevision();
}
