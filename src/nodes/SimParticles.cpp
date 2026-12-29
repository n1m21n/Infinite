#include "nodes/SimParticles.h"

#include <algorithm>
#include <cmath>

using namespace simshared;

namespace
{
   bool InsideMesh(const SimCollider& c, float x, float y, float z)
   {
      const ColliderP& g = c.Params();
      const int i = (int)std::floor((x - g.lo.x) / g.lo.w + 0.5f);
      const int j = (int)std::floor((y - g.lo.y) / g.lo.w + 0.5f);
      const int k = (int)std::floor((z - g.lo.z) / g.lo.w + 0.5f);
      return i >= 0 && j >= 0 && k >= 0 && i < g.size.x && j < g.size.y && k < g.size.z &&
             c.GridDist().As<float>()[i + g.size.x * (j + g.size.y * k)] < 0.0f;
   }
}

void SimParticles::SetCollider(const std::vector<float>& tris, const std::vector<float>& normals)
{
   mCollider = SimCollider();
   if (!tris.empty())
      mCollider.Build(tris, normals, std::max(0.01f, mH), std::max(0.05f, 4.0f * mH), 96);
}

void SimParticles::SetEmitter(const std::vector<float>& tris, const std::vector<float>& normals)
{
   mEmitter = SimCollider();
   if (!tris.empty())
      mEmitter.Build(tris, normals, 0.0f, 0.02f, 96);
}

bool SimParticles::Ensure(const Settings& s)
{
   const float longest = std::max({ 0.1f, s.size[0], s.size[1], s.size[2] });
   const float h = longest / (float)std::clamp(s.detail, 8, 192);
   int n[3];
   for (int k = 0; k < 3; k++)
      n[k] = std::max(4, (int)std::lround(std::max(0.1f, s.size[k]) / h));
   const size_t limit = (size_t)std::clamp(s.limit, 1000, 4000000);
   if (n[0] != mN[0] || n[1] != mN[1] || n[2] != mN[2] || limit != mLimit || h != mH)
      mFresh = true;
   for (int k = 0; k < 3; k++)
   {
      mN[k] = n[k];
      mLo[k] = s.lo[k];   // moving the box carries what is in it along
   }
   mH = h;
   mLimit = limit;
   return mPos.Ensure(limit * 16) && mSpeed.Ensure(limit * 16) && mSolid.Ensure(GridCells() * 4) &&
          mFieldBuf.Ensure(8 * sizeof(WindField)) && mEmpty.Ensure(64) && Buffers(limit);
}

// Which cells the collider fills and the source covers. Both may move every frame.
void SimParticles::Shapes(const Settings& s)
{
   const size_t cells = GridCells();
   mSource.assign(cells, 0);
   unsigned int* solid = mSolid.As<unsigned int>();
   std::fill_n(solid, cells, 0u);
   const bool meshSource = mEmitter.Active();
   const float r2 = s.radius * s.radius;
   size_t at = 0;
   for (int z = 0; z < mN[2]; z++)
      for (int y = 0; y < mN[1]; y++)
         for (int x = 0; x < mN[0]; x++, at++)
         {
            const float wx = mLo[0] + ((float)x + 0.5f) * mH, wy = mLo[1] + ((float)y + 0.5f) * mH, wz = mLo[2] + ((float)z + 0.5f) * mH;
            if (mCollider.Active() && InsideMesh(mCollider, wx, wy, wz))
               solid[at] = 1u;
            else if (meshSource)
               mSource[at] = InsideMesh(mEmitter, wx, wy, wz);
            else
            {
               const float dx = wx - s.emit[0], dy = wy - s.emit[1], dz = wz - s.emit[2];
               mSource[at] = s.radius > 0.0f && dx * dx + dy * dy + dz * dz < r2;
            }
         }
}

// Eight particles a cell, one in each eighth of it, nudged off the lattice.
void SimParticles::Add(const Settings& s, bool start)
{
   const unsigned int* solid = mSolid.As<unsigned int>();
   mHave.assign(GridCells(), 0);
   if (!start)
      for (size_t i = 0; i < mCount; i++)
      {
         const float4& p = mPos.As<float4>()[i];
         unsigned char& have = mHave[(size_t)clamp((int)p.x, 0, mN[0] - 1) + (size_t)mN[0] * ((size_t)clamp((int)p.y, 0, mN[1] - 1) + (size_t)mN[1] * (size_t)clamp((int)p.z, 0, mN[2] - 1))];
         have = (unsigned char)std::min(8, have + 1);
      }
   const float pool = start ? std::clamp(s.pool, 0.0f, 1.0f) * (float)mN[1] : 0.0f;
   size_t at = 0;
   for (int z = 0; z < mN[2]; z++)
      for (int y = 0; y < mN[1]; y++)
         for (int x = 0; x < mN[0]; x++, at++)
         {
            const bool given = mSource[at] != 0;
            if (solid[at] != 0 || (!given && (float)y >= pool))
               continue;
            for (int i = mHave[at]; i < 8 && mCount < mLimit; i++)
            {
               const unsigned int r = windHash(x, y, z, 8u * mBorn + (unsigned int)i);
               const float py = (float)y + 0.25f + 0.5f * (float)((i >> 1) & 1) + ((float)((r >> 10) & 1023) / 1023.0f - 0.5f) * 0.3f;
               if (!given && py > pool)
                  continue;
               mPos.As<float4>()[mCount] = float4((float)x + 0.25f + 0.5f * (float)(i & 1) + ((float)(r & 1023) / 1023.0f - 0.5f) * 0.3f, py,
                                                  (float)z + 0.25f + 0.5f * (float)(i >> 2) + ((float)((r >> 20) & 1023) / 1023.0f - 0.5f) * 0.3f, 1.0f);
               mSpeed.As<float4>()[mCount] = given ? float4(s.push[0] / mH, s.push[1] / mH, s.push[2] / mH, 0.0f) : float4(0.0f);
               Born(mCount++);
            }
         }
   mBorn++;
}

void SimParticles::DropLost()
{
   float4* pos = mPos.As<float4>();
   for (size_t i = 0; i < mCount;)
   {
      if (pos[i].w > 0.0f)
      {
         i++;
         continue;
      }
      mCount--;
      pos[i] = pos[mCount];
      mSpeed.As<float4>()[i] = mSpeed.As<float4>()[mCount];
      Moved(i, mCount);
   }
}

bool SimParticles::Prepare(const Settings& s)
{
   if (!Ensure(s))
      return false;
   if (!mFresh)
      return true;
   mFresh = false;
   mCount = 0;
   mBorn = 0;
   Cleared();
   Shapes(s);
   Add(s, true);
   return true;
}

void SimParticles::Feed(const Settings& s)
{
   Shapes(s);
   if (s.pour)
      Add(s, false);
}

WindUse SimParticles::Wind(const Settings& s)
{
   WindUse use;
   use.place = float4(0, 0, 0, 1);
   use.count = s.fields ? (int)std::min<size_t>(8, s.fields->size()) : 0;
   use.time = use.pad0 = use.pad1 = 0.0f;
   if (use.count > 0)
      mFieldBuf.Copy(s.fields->data(), (size_t)use.count * sizeof(WindField));
   return use;
}

void SimParticles::InteractLimbs(ISimLimbs* figure, float density, bool buoyant, float gravity, float dt)
{
   if (figure == nullptr || mCount == 0 || mH <= 0.0f || dt <= 0.0f)
      return;
   const std::vector<ISimLimbs::Limb>& limbs = figure->Limbs();
   if (limbs.empty())
      return;

   float4* pos = mPos.As<float4>();
   float4* vel = mSpeed.As<float4>();
   const float h = mH;
   const float invH = 1.0f / h;
   const float partVol = h * h * h * 0.125f;          // 8 particles per full cell
   const float partMass = density * partVol;
   const float pad = 0.15f * h;
   const float shell = 0.5f * h;
   const float topX = (float)mN[0] - 0.02f, topY = (float)mN[1] - 0.02f, topZ = (float)mN[2] - 0.02f;

   float imp[3] = { 0.0f, 0.0f, 0.0f };

   // Compute a tight AABB over all limbs in cell space to skip particles far away cheaply.
   float boxMin[3] = { 1e30f, 1e30f, 1e30f }, boxMax[3] = { -1e30f, -1e30f, -1e30f };
   for (const ISimLimbs::Limb& l : limbs)
   {
      const float margin = l.r + shell;
      for (int k = 0; k < 3; k++)
      {
         boxMin[k] = std::min({ boxMin[k], (l.a[k] - margin - mLo[k]) * invH, (l.b[k] - margin - mLo[k]) * invH });
         boxMax[k] = std::max({ boxMax[k], (l.a[k] + margin - mLo[k]) * invH, (l.b[k] + margin - mLo[k]) * invH });
      }
   }
   if (boxMax[0] < 0.0f || boxMax[1] < 0.0f || boxMax[2] < 0.0f || boxMin[0] > topX || boxMin[1] > topY || boxMin[2] > topZ)
      return;

   mLimbHits.assign(limbs.size(), 0.0f);
   mLimbVx.assign(limbs.size(), 0.0f);
   mLimbVy.assign(limbs.size(), 0.0f);
   mLimbVz.assign(limbs.size(), 0.0f);
   auto& limbHits = mLimbHits;
   auto& limbVx = mLimbVx;
   auto& limbVy = mLimbVy;
   auto& limbVz = mLimbVz;

   for (size_t i = 0; i < mCount; i++)
   {
      float4& pc = pos[i];
      if (!(pc.w > 0.0f))
         continue;
      if (pc.x < boxMin[0] || pc.x > boxMax[0] || pc.y < boxMin[1] || pc.y > boxMax[1] || pc.z < boxMin[2] || pc.z > boxMax[2])
         continue;
      const float px = mLo[0] + pc.x * h, py = mLo[1] + pc.y * h, pz = mLo[2] + pc.z * h;
      float4& vc = vel[i];
      const float vox = vc.x * h, voy = vc.y * h, voz = vc.z * h;
      float nvx = vox, nvy = voy, nvz = voz;
      bool moved = false;

      for (size_t li = 0; li < limbs.size(); li++)
      {
         const ISimLimbs::Limb& l = limbs[li];
         const float abx = l.b[0] - l.a[0], aby = l.b[1] - l.a[1], abz = l.b[2] - l.a[2];
         const float ab2 = abx * abx + aby * aby + abz * abz;
         float t = ab2 > 1e-8f ? ((px - l.a[0]) * abx + (py - l.a[1]) * aby + (pz - l.a[2]) * abz) / ab2 : 0.0f;
         t = std::clamp(t, 0.0f, 1.0f);
         const float cx = l.a[0] + abx * t, cy = l.a[1] + aby * t, cz = l.a[2] + abz * t;
         const float dx = px - cx, dy = py - cy, dz = pz - cz;
         const float dist2 = dx * dx + dy * dy + dz * dz;
         const float reach = l.r + pad;
         const float outer = l.r + shell;
         if (dist2 >= outer * outer)
            continue;
         if (buoyant)
         {
            limbHits[li] += 1.0f;
            limbVx[li] += vox; limbVy[li] += voy; limbVz[li] += voz;
         }
         if (dist2 >= reach * reach)
            continue;
         const float dist = std::sqrt(dist2);
         const float nx = dist > 1e-6f ? dx / dist : 0.0f;
         const float ny = dist > 1e-6f ? dy / dist : 1.0f;
         const float nz = dist > 1e-6f ? dz / dist : 0.0f;
         const float push = reach - dist;
         pc.x = std::clamp(pc.x + nx * push * invH, 0.02f, topX);
         pc.y = std::clamp(pc.y + ny * push * invH, 0.02f, topY);
         pc.z = std::clamp(pc.z + nz * push * invH, 0.02f, topZ);
         const float lvx = l.va[0] + (l.vb[0] - l.va[0]) * t;
         const float lvy = l.va[1] + (l.vb[1] - l.va[1]) * t;
         const float lvz = l.va[2] + (l.vb[2] - l.va[2]) * t;
         const float rvx = nvx - lvx, rvy = nvy - lvy, rvz = nvz - lvz;
         const float vn = rvx * nx + rvy * ny + rvz * nz;
         if (vn < 0.0f)
         {
            // Push particle out at limb speed with slight bounce, drag tangential slip a little.
            const float bounce = buoyant ? 1.15f : 1.0f;
            const float tx = rvx - nx * vn, ty = rvy - ny * vn, tz = rvz - nz * vn;
            const float drag = buoyant ? 0.08f : 0.25f;
            nvx -= nx * (vn * bounce) + tx * drag;
            nvy -= ny * (vn * bounce) + ty * drag;
            nvz -= nz * (vn * bounce) + tz * drag;
            moved = true;
         }
      }
      if (moved)
      {
         imp[0] -= partMass * (nvx - vox);
         imp[1] -= partMass * (nvy - voy);
         imp[2] -= partMass * (nvz - voz);
         vc.x = nvx * invH; vc.y = nvy * invH; vc.z = nvz * invH;
      }
   }

   if (buoyant)
   {
      for (size_t li = 0; li < limbs.size(); li++)
      {
         if (limbHits[li] <= 0.0f)
            continue;
         const ISimLimbs::Limb& l = limbs[li];
         const float len = std::sqrt((l.b[0] - l.a[0]) * (l.b[0] - l.a[0]) + (l.b[1] - l.a[1]) * (l.b[1] - l.a[1]) + (l.b[2] - l.a[2]) * (l.b[2] - l.a[2]));
         const float limbVol = 3.14159265f * l.r * l.r * len;
         const float subVol = std::min(limbVol, limbHits[li] * partVol);
         const float frac = limbVol > 1e-6f ? subVol / limbVol : 0.0f;
         // Archimedes buoyancy: upward force equal to weight of displaced fluid.
         imp[1] += density * subVol * gravity * dt;
         // Hydrodynamic drag: 0.5 * rho * Cd * A_sub * |v_rel| * v_rel.
         const float wvx = limbVx[li] / limbHits[li], wvy = limbVy[li] / limbHits[li], wvz = limbVz[li] / limbHits[li];
         const float lvx = 0.5f * (l.va[0] + l.vb[0]), lvy = 0.5f * (l.va[1] + l.vb[1]), lvz = 0.5f * (l.va[2] + l.vb[2]);
         const float rx = wvx - lvx, ry = wvy - lvy, rz = wvz - lvz;
         const float rlen = std::min(12.0f, std::sqrt(rx * rx + ry * ry + rz * rz));
         const float projArea = 2.0f * l.r * len * frac;
         const float dragK = 0.5f * density * 0.9f * projArea * rlen * dt;
         imp[0] += rx * dragK;
         imp[1] += ry * dragK;
         imp[2] += rz * dragK;
      }
   }

   // Cap total impulse per cook step so extreme sim settings cannot destabilize the walker.
   const float maxImp = 400.0f * dt;
   for (int k = 0; k < 3; k++)
      imp[k] = std::clamp(imp[k], -maxImp, maxImp);
   if (imp[0] != 0.0f || imp[1] != 0.0f || imp[2] != 0.0f)
      figure->Bumped(imp);
}
