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
