#include "nodes/SimCollide.h"

#include <algorithm>
#include <cmath>

using namespace simshared;

namespace
{
   simc::Program gProgram{ kColliderSource };
   simc::Kernel kClear = SIM_KERNEL_N(gProgram, colliderClear, 16384);
   simc::Kernel kSeed = SIM_KERNEL_N(gProgram, colliderSeed, 64);
   simc::Kernel kSpread = SIM_KERNEL_N(gProgram, colliderSpread, 1024);
}

SimCollider::SimCollider()
{
   mTris.Ensure(64);
   mTri[0].Ensure(16);
   mDist.Ensure(16);
}

void SimCollider::Build(const std::vector<float>& tris, const std::vector<float>& normals, float gap, float reach, int cells)
{
   const size_t count = tris.size() / 9;
   mP = ColliderP();
   if (count == 0 || !mTris.Ensure(count * 64))
      return;
   float4* out = mTris.As<float4>();
   float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
   for (size_t t = 0; t < count; t++)
   {
      for (int v = 0; v < 3; v++)
      {
         const float* p = &tris[t * 9 + v * 3];
         out[t * 4 + v] = float4(p[0], p[1], p[2], 0.0f);
         for (int k = 0; k < 3; k++)
         {
            lo[k] = std::min(lo[k], p[k]);
            hi[k] = std::max(hi[k], p[k]);
         }
      }
      out[t * 4 + 3] = float4(normals[t * 3], normals[t * 3 + 1], normals[t * 3 + 2], 0.0f);
   }
   const float longest = std::max(hi[0] - lo[0], std::max(hi[1] - lo[1], hi[2] - lo[2]));
   const float cell = std::max(1e-5f, longest / (float)cells);
   // A flat or open mesh still catches what sits `reach` behind it, so the margin covers that too.
   const float margin = std::min(std::max(gap, reach), longest * 0.5f + gap) + cell * 2.0f;
   int size[3];
   for (int k = 0; k < 3; k++)
      size[k] = std::min(160, (int)std::ceil((hi[k] - lo[k] + margin * 2.0f) / cell) + 2);
   const size_t nodes = (size_t)size[0] * (size_t)size[1] * (size_t)size[2];
   if (!mSeed.Ensure(nodes * 4) || !mTri[0].Ensure(nodes * 4) || !mTri[1].Ensure(nodes * 4) || !mDist.Ensure(nodes * 4))
      return;
   ColliderP p;
   p.lo = float4(lo[0] - margin, lo[1] - margin, lo[2] - margin, cell);
   p.size = int4(size[0], size[1], size[2], (int)count);
   simc::Batch batch;
   batch.Run(kClear, nodes, { mSeed, mTri[0] });
   for (int pass = 0; pass < 2; pass++)
   {
      p.step = pass;
      batch.Run(kSeed, count, { mTris, mSeed, mTri[0], p });
   }
   int at = 0;
   for (int step : { 8, 4, 2, 1, 1, 1 })
   {
      p.step = step;
      batch.Run(kSpread, nodes, { mTris, mTri[at], mTri[1 - at], mDist, p });
      at = 1 - at;
   }
   batch.Commit();
   if (batch.Wait())
      mP = p;
}
