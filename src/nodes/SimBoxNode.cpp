#include "nodes/SimBoxNode.h"

#include <algorithm>
#include <cmath>

#include "Transport.h"

namespace
{
   constexpr double kStep = 1.0 / 60.0;
   constexpr double kMaxCatchUp = 0.25;
   constexpr int kLiveSteps = 2;   // a box too big for real time runs slow instead of freezing the window
}

const std::vector<std::string>& SimBoxNode::ShowNames()
{
   static const std::vector<std::string> kNames = { "Surface", "Points" };
   return kNames;
}

SimParticles::Settings SimBoxNode::Settings() const
{
   SimParticles::Settings s;
   const float size[3] = { std::max(0.1f, sizeX), std::max(0.1f, sizeY), std::max(0.1f, sizeZ) };
   const float pos[3] = { posX, posY, posZ };
   for (int k = 0; k < 3; k++)
   {
      s.size[k] = size[k];
      s.lo[k] = pos[k] - size[k] * 0.5f;
   }
   s.detail = detail;
   s.walls = walls;
   s.limit = limit;
   s.pool = pool;
   s.pour = pour;
   s.emit[0] = emitX; s.emit[1] = emitY; s.emit[2] = emitZ;
   s.radius = std::max(0.0f, radius);
   s.push[0] = pushX; s.push[1] = pushY; s.push[2] = pushZ;
   s.gravity[0] = 0.0f; s.gravity[1] = -gravity; s.gravity[2] = 0.0f;
   s.substeps = substeps;
   s.fields = &mFields;
   return s;
}

const Mesh& SimBoxNode::GetMesh()
{
   static const Mesh kEmpty;
   return bypassed || show != kSurface ? kEmpty : mMesh;
}

bool SimBoxNode::Step(int count)
{
   const bool ok = Advance(count, (float)kStep, (float)mElapsed, Settings());
   mElapsed += kStep * count;
   return ok;
}

bool SimBoxNode::Skin()
{
   SimParticles& sim = Solver();
   if (!sim.Prepare(Settings()))
      return false;
   mMesh.vertices.clear();
   mMesh.indices.clear();
   mPoints.clear();
   if (show == kSurface)
   {
      SimSurface::Settings look;
      for (int k = 0; k < 3; k++)
      {
         look.lo[k] = sim.Corner()[k];
         look.n[k] = sim.Cells()[k];
      }
      look.cell = sim.Cell();
      look.fine = std::clamp(fine, 1, 3);
      look.radius = std::max(0.2f, skin);
      look.smooth = std::clamp(smooth, 0, 20);
      look.flat = walls;
      if (sim.Count() > 0 && !mSurface.Build(sim.Positions(), sim.Count(), look, mMesh))
         return false;
   }
   else
   {
      const auto* pos = sim.Positions().As<simshared::float4>();
      const auto* vel = sim.Speeds().As<simshared::float4>();
      const float h = sim.Cell();
      const float* lo = sim.Corner();
      mPoints.resize(sim.Count());
      for (size_t i = 0; i < mPoints.size(); i++)
      {
         Particle& p = mPoints[i];
         p.px = lo[0] + pos[i].x * h; p.py = lo[1] + pos[i].y * h; p.pz = lo[2] + pos[i].z * h;
         p.vx = vel[i].x * h; p.vy = vel[i].y * h; p.vz = vel[i].z * h;
         p.scale = 1.0f;   // times PointBaseSize
         if (mShades > 0.0f)
         {
            unsigned int mix = (unsigned int)i * 2654435761u;
            mix ^= mix >> 15;
            p.r = p.g = p.b = 1.0f - mShades * (float)(mix & 1023u) / 1023.0f;
         }
      }
   }
   mRevision = NextMeshRevision();
   return true;
}

void SimBoxNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   if (bypassed)
      return;
   for (IGeometrySource* source : { emitter, collider, walker })
      if (auto* node = dynamic_cast<INode*>(source))
         node->CookIfNeeded(frameId);
   SimForces::Collect(windSource, frameId, mFields);
   SimParticles& sim = Solver();
   const float cell = sim.Cell();
   sim.Prepare(Settings());   // the collider's margin follows the cell size
   if (mEmitMesh.Refresh(emitter))
   {
      sim.SetEmitter(mEmitMesh.Tris(), mEmitMesh.Normals());
      if (mElapsed == 0.0)
         sim.Reset();
   }
   if (mSolidMesh.Refresh(collider) || cell != sim.Cell())
      sim.SetCollider(mSolidMesh.Tris(), mSolidMesh.Normals());

   Transport& tr = Transport::Instance();
   const double beats = tr.Beats();
   if (mLastBeats < 0.0 || beats < mLastBeats)
      Restart();
   else
   {
      const double dt = (beats - mLastBeats) * 60.0 / std::max(1.0, (double)tr.Tempo());
      mAccumulator += std::min(dt, kMaxCatchUp) * std::max(0.0f, speed);
   }
   mLastBeats = beats;
   int count = (int)(mAccumulator / kStep + 1e-6);
   mAccumulator -= count * kStep;
   if (!tr.IsOfflineMode())
      count = std::min(count, kLiveSteps);
   if (count > 0)
   {
      Step(count);
      if (auto* figure = dynamic_cast<ISimLimbs*>(walker))
         sim.InteractLimbs(figure, Density(), Buoyant(), gravity, (float)(count * kStep));
   }
   std::vector<float> look = { (float)detail, sizeX, sizeY, sizeZ, posX, posY, posZ, (float)walls, (float)limit, (float)show,
                               (float)fine, skin, (float)smooth, grain, (float)mElapsed };
   if (mElapsed == 0.0)   // still at the start: what fills the box can change too
      look.insert(look.end(), { pool, emitX, emitY, emitZ, radius, (float)mEmitMesh.Tris().size() });
   if (count > 0 || look != mShownLook)
   {
      if (mElapsed == 0.0)
         sim.Reset();
      if (Skin())
         mShownLook = look;
   }
}
