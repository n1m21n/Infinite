#include "Bvh.h"

#include <algorithm>
#include <cmath>

namespace Bvh
{
namespace
{
   struct Bounds3
   {
      float lo[3] = { 1e30f, 1e30f, 1e30f };
      float hi[3] = { -1e30f, -1e30f, -1e30f };

      inline void Expand(const float p[3])
      {
         lo[0] = std::min(lo[0], p[0]);
         lo[1] = std::min(lo[1], p[1]);
         lo[2] = std::min(lo[2], p[2]);
         hi[0] = std::max(hi[0], p[0]);
         hi[1] = std::max(hi[1], p[1]);
         hi[2] = std::max(hi[2], p[2]);
      }

      inline void Expand(const Bounds3& b)
      {
         lo[0] = std::min(lo[0], b.lo[0]);
         lo[1] = std::min(lo[1], b.lo[1]);
         lo[2] = std::min(lo[2], b.lo[2]);
         hi[0] = std::max(hi[0], b.hi[0]);
         hi[1] = std::max(hi[1], b.hi[1]);
         hi[2] = std::max(hi[2], b.hi[2]);
      }

      inline float Area() const
      {
         const float dx = std::max(0.0f, hi[0] - lo[0]);
         const float dy = std::max(0.0f, hi[1] - lo[1]);
         const float dz = std::max(0.0f, hi[2] - lo[2]);
         return 2.0f * (dx * dy + dy * dz + dz * dx);
      }
   };

   struct PrimBuildInfo
   {
      Bounds3 bounds;
      float centroid[3] = { 0.0f, 0.0f, 0.0f };
      int index = 0;
   };

   struct RaySlab
   {
      float invD[3];
      float oLo[3];
      float oHi[3];

      inline void Init(const float o[3], const float d[3])
      {
         constexpr float eps = 1e-5f;
         for (int a = 0; a < 3; a++)
         {
            const float da = std::fabs(d[a]) > 1e-20f ? d[a] : (d[a] >= 0.0f ? 1e-20f : -1e-20f);
            const float inv = 1.0f / da;
            invD[a] = inv;
            oLo[a] = (o[a] + eps) * inv;
            oHi[a] = (o[a] - eps) * inv;
         }
      }
   };

   inline bool IntersectAabb(const float minB[3], const float maxB[3],
                             const RaySlab& slab, float tMin, float tMax, float& outNear)
   {
      const float x0 = minB[0] * slab.invD[0] - slab.oLo[0];
      const float x1 = maxB[0] * slab.invD[0] - slab.oHi[0];
      float t0 = std::max(tMin, std::min(x0, x1));
      float t1 = std::min(tMax, std::max(x0, x1));

      const float y0 = minB[1] * slab.invD[1] - slab.oLo[1];
      const float y1 = maxB[1] * slab.invD[1] - slab.oHi[1];
      t0 = std::max(t0, std::min(y0, y1));
      t1 = std::min(t1, std::max(y0, y1));

      const float z0 = minB[2] * slab.invD[2] - slab.oLo[2];
      const float z1 = maxB[2] * slab.invD[2] - slab.oHi[2];
      t0 = std::max(t0, std::min(z0, z1));
      t1 = std::min(t1, std::max(z0, z1));

      outNear = t0;
      return t0 <= t1;
   }

   struct StackEntry
   {
      int idx;
      float tNear;
   };

   int BuildSahRecursive(PrimBuildInfo* __restrict prims, int start, int end,
                         const Bounds3& nodeBounds, const Bounds3& centBounds,
                         int maxLeafPrims, float costTrav, float costIsect,
                         std::vector<float>& nodeTexels)
   {
      const int nodeIdx = (int)(nodeTexels.size() / 8);
      nodeTexels.resize(nodeTexels.size() + 8);

      const int count = end - start;
      if (count <= maxLeafPrims)
      {
         float* dst = &nodeTexels[(size_t)nodeIdx * 8];
         dst[0] = nodeBounds.lo[0];
         dst[1] = nodeBounds.lo[1];
         dst[2] = nodeBounds.lo[2];
         dst[3] = IntAsFloat(start);
         dst[4] = nodeBounds.hi[0];
         dst[5] = nodeBounds.hi[1];
         dst[6] = nodeBounds.hi[2];
         dst[7] = IntAsFloat(count);
         return nodeIdx;
      }

      int bestAxis = -1;
      int bestBin = -1;
      float bestCost = (float)count * costIsect;

      // Single-pass fused 3-axis SAH binning (3x less memory traffic than per-axis scans).
      const float ext0 = centBounds.hi[0] - centBounds.lo[0];
      const float ext1 = centBounds.hi[1] - centBounds.lo[1];
      const float ext2 = centBounds.hi[2] - centBounds.lo[2];
      const bool validAxis[3] = { ext0 > 1e-7f, ext1 > 1e-7f, ext2 > 1e-7f };
      if (validAxis[0] || validAxis[1] || validAxis[2])
      {
         Bounds3 binBounds[3][Blas::kBins];
         int binCount[3][Blas::kBins] = {};
         const float scale[3] = {
            validAxis[0] ? (float)Blas::kBins / ext0 : 0.0f,
            validAxis[1] ? (float)Blas::kBins / ext1 : 0.0f,
            validAxis[2] ? (float)Blas::kBins / ext2 : 0.0f
         };
         const float base[3] = { centBounds.lo[0], centBounds.lo[1], centBounds.lo[2] };

         for (int i = start; i < end; i++)
         {
            const PrimBuildInfo& p = prims[i];
            if (validAxis[0])
            {
               int b = (int)((p.centroid[0] - base[0]) * scale[0]);
               b = b < 0 ? 0 : (b >= Blas::kBins ? Blas::kBins - 1 : b);
               binCount[0][b]++;
               binBounds[0][b].Expand(p.bounds);
            }
            if (validAxis[1])
            {
               int b = (int)((p.centroid[1] - base[1]) * scale[1]);
               b = b < 0 ? 0 : (b >= Blas::kBins ? Blas::kBins - 1 : b);
               binCount[1][b]++;
               binBounds[1][b].Expand(p.bounds);
            }
            if (validAxis[2])
            {
               int b = (int)((p.centroid[2] - base[2]) * scale[2]);
               b = b < 0 ? 0 : (b >= Blas::kBins ? Blas::kBins - 1 : b);
               binCount[2][b]++;
               binBounds[2][b].Expand(p.bounds);
            }
         }

         const float costScale = costIsect / std::max(nodeBounds.Area(), 1e-20f);
         for (int axis = 0; axis < 3; axis++)
         {
            if (!validAxis[axis])
               continue;

            float leftArea[Blas::kBins - 1];
            int leftN[Blas::kBins - 1];
            Bounds3 curL;
            int sumL = 0;
            for (int b = 0; b < Blas::kBins - 1; b++)
            {
               sumL += binCount[axis][b];
               if (binCount[axis][b] > 0)
                  curL.Expand(binBounds[axis][b]);
               leftN[b] = sumL;
               leftArea[b] = curL.Area();
            }

            Bounds3 curR;
            int sumR = 0;
            for (int b = Blas::kBins - 1; b > 0; b--)
            {
               sumR += binCount[axis][b];
               if (binCount[axis][b] > 0)
                  curR.Expand(binBounds[axis][b]);
               const int ln = leftN[b - 1];
               if (ln == 0 || sumR == 0)
                  continue;
               const float cost = costTrav + (leftArea[b - 1] * (float)ln + curR.Area() * (float)sumR) * costScale;
               if (cost < bestCost || bestAxis < 0)
               {
                  bestCost = cost;
                  bestAxis = axis;
                  bestBin = b - 1;
               }
            }
         }
      }

      int mid = (start + end) / 2;
      Bounds3 leftBounds, leftCent, rightBounds, rightCent;
      if (bestAxis >= 0)
      {
         const float extent = centBounds.hi[bestAxis] - centBounds.lo[bestAxis];
         const float scale = (float)Blas::kBins / extent;
         const float base = centBounds.lo[bestAxis];
         int i = start;
         int j = end - 1;
         while (i <= j)
         {
            int b = (int)((prims[i].centroid[bestAxis] - base) * scale);
            b = b < 0 ? 0 : (b >= Blas::kBins ? Blas::kBins - 1 : b);
            if (b <= bestBin)
            {
               leftBounds.Expand(prims[i].bounds);
               leftCent.Expand(prims[i].centroid);
               i++;
            }
            else
            {
               rightBounds.Expand(prims[i].bounds);
               rightCent.Expand(prims[i].centroid);
               std::swap(prims[i], prims[j]);
               j--;
            }
         }
         mid = i;
         if (mid == start || mid == end)
         {
            mid = (start + end) / 2;
            leftBounds = Bounds3(); leftCent = Bounds3();
            rightBounds = Bounds3(); rightCent = Bounds3();
            for (int k = start; k < mid; k++) { leftBounds.Expand(prims[k].bounds); leftCent.Expand(prims[k].centroid); }
            for (int k = mid; k < end; k++) { rightBounds.Expand(prims[k].bounds); rightCent.Expand(prims[k].centroid); }
         }
      }
      else
      {
         for (int k = start; k < mid; k++) { leftBounds.Expand(prims[k].bounds); leftCent.Expand(prims[k].centroid); }
         for (int k = mid; k < end; k++) { rightBounds.Expand(prims[k].bounds); rightCent.Expand(prims[k].centroid); }
      }

      const int leftChild = BuildSahRecursive(prims, start, mid, leftBounds, leftCent, maxLeafPrims, costTrav, costIsect, nodeTexels);
      const int rightChild = BuildSahRecursive(prims, mid, end, rightBounds, rightCent, maxLeafPrims, costTrav, costIsect, nodeTexels);

      float* dst = &nodeTexels[(size_t)nodeIdx * 8];
      dst[0] = nodeBounds.lo[0];
      dst[1] = nodeBounds.lo[1];
      dst[2] = nodeBounds.lo[2];
      dst[3] = IntAsFloat(leftChild);
      dst[4] = nodeBounds.hi[0];
      dst[5] = nodeBounds.hi[1];
      dst[6] = nodeBounds.hi[2];
      dst[7] = IntAsFloat(-rightChild);
      return nodeIdx;
   }
}

void Blas::Build(const Mesh& mesh, int materialId)
{
   nodeTexels.clear();
   triTexels.clear();

   const int numTris = (int)(mesh.indices.size() / 3);
   if (numTris <= 0 || mesh.vertices.empty())
      return;

   std::vector<PrimBuildInfo> prims((size_t)numTris);
   Bounds3 rootBounds, rootCent;
   for (int t = 0; t < numTris; t++)
   {
      const Vertex& v0 = mesh.vertices[mesh.indices[(size_t)t * 3 + 0]];
      const Vertex& v1 = mesh.vertices[mesh.indices[(size_t)t * 3 + 1]];
      const Vertex& v2 = mesh.vertices[mesh.indices[(size_t)t * 3 + 2]];

      PrimBuildInfo& info = prims[(size_t)t];
      info.index = t;
      info.bounds.lo[0] = std::min({ v0.px, v1.px, v2.px });
      info.bounds.lo[1] = std::min({ v0.py, v1.py, v2.py });
      info.bounds.lo[2] = std::min({ v0.pz, v1.pz, v2.pz });
      info.bounds.hi[0] = std::max({ v0.px, v1.px, v2.px });
      info.bounds.hi[1] = std::max({ v0.py, v1.py, v2.py });
      info.bounds.hi[2] = std::max({ v0.pz, v1.pz, v2.pz });
      info.centroid[0] = (v0.px + v1.px + v2.px) * (1.0f / 3.0f);
      info.centroid[1] = (v0.py + v1.py + v2.py) * (1.0f / 3.0f);
      info.centroid[2] = (v0.pz + v1.pz + v2.pz) * (1.0f / 3.0f);
      rootBounds.Expand(info.bounds);
      rootCent.Expand(info.centroid);
   }

   nodeTexels.reserve((size_t)numTris * 2 * 8);
   BuildSahRecursive(prims.data(), 0, numTris, rootBounds, rootCent, kMaxLeafPrims, kCostTrav, kCostIsect, nodeTexels);

   triTexels.resize((size_t)numTris * 12);
   for (int i = 0; i < numTris; i++)
   {
      const int t = prims[(size_t)i].index;
      const Vertex& v0 = mesh.vertices[mesh.indices[(size_t)t * 3 + 0]];
      const Vertex& v1 = mesh.vertices[mesh.indices[(size_t)t * 3 + 1]];
      const Vertex& v2 = mesh.vertices[mesh.indices[(size_t)t * 3 + 2]];
      float* dst = &triTexels[(size_t)i * 12];
      dst[0] = v0.px;
      dst[1] = v0.py;
      dst[2] = v0.pz;
      dst[3] = IntAsFloat(t);

      dst[4] = v1.px - v0.px;
      dst[5] = v1.py - v0.py;
      dst[6] = v1.pz - v0.pz;
      dst[7] = IntAsFloat(0);

      dst[8] = v2.px - v0.px;
      dst[9] = v2.py - v0.py;
      dst[10] = v2.pz - v0.pz;
      dst[11] = IntAsFloat(materialId);
   }
}

void Blas::Refit(const Mesh& deformedMesh)
{
   const int numTris = TriCount();
   if (numTris <= 0 || (int)(deformedMesh.indices.size() / 3) < numTris)
      return;

   for (int i = 0; i < numTris; i++)
   {
      float* dst = &triTexels[(size_t)i * 12];
      const int t = FloatAsInt(dst[3]);
      const Vertex& v0 = deformedMesh.vertices[deformedMesh.indices[(size_t)t * 3 + 0]];
      const Vertex& v1 = deformedMesh.vertices[deformedMesh.indices[(size_t)t * 3 + 1]];
      const Vertex& v2 = deformedMesh.vertices[deformedMesh.indices[(size_t)t * 3 + 2]];

      dst[0] = v0.px;
      dst[1] = v0.py;
      dst[2] = v0.pz;

      dst[4] = v1.px - v0.px;
      dst[5] = v1.py - v0.py;
      dst[6] = v1.pz - v0.pz;

      dst[8] = v2.px - v0.px;
      dst[9] = v2.py - v0.py;
      dst[10] = v2.pz - v0.pz;
   }

   // Pre-order numbering guarantees parent index < child index, so a reverse
   // linear scan visits every child before its parent.
   const int numNodes = NodeCount();
   for (int n = numNodes - 1; n >= 0; n--)
   {
      float* node = &nodeTexels[(size_t)n * 8];
      const int32_t w0 = FloatAsInt(node[3]);
      const int32_t w1 = FloatAsInt(node[7]);
      if (w1 > 0)
      {
         Bounds3 b;
         for (int k = 0; k < w1; k++)
         {
            const float* tri = &triTexels[(size_t)(w0 + k) * 12];
            const float p0[3] = { tri[0], tri[1], tri[2] };
            const float p1[3] = { tri[0] + tri[4], tri[1] + tri[5], tri[2] + tri[6] };
            const float p2[3] = { tri[0] + tri[8], tri[1] + tri[9], tri[2] + tri[10] };
            b.Expand(p0);
            b.Expand(p1);
            b.Expand(p2);
         }
         node[0] = b.lo[0]; node[1] = b.lo[1]; node[2] = b.lo[2];
         node[4] = b.hi[0]; node[5] = b.hi[1]; node[6] = b.hi[2];
      }
      else
      {
         const float* left = &nodeTexels[(size_t)w0 * 8];
         const float* right = &nodeTexels[(size_t)(-w1) * 8];
         node[0] = std::min(left[0], right[0]);
         node[1] = std::min(left[1], right[1]);
         node[2] = std::min(left[2], right[2]);
         node[4] = std::max(left[4], right[4]);
         node[5] = std::max(left[5], right[5]);
         node[6] = std::max(left[6], right[6]);
      }
   }
}

Hit Blas::Intersect(const Ray& ray) const
{
   Hit hit;
   if (Empty())
      return hit;

   hit.t = ray.tMax;
   RaySlab slab;
   slab.Init(ray.o, ray.d);

   const float* nodes = nodeTexels.data();
   const float* tris = triTexels.data();

   float rootNear = 0.0f;
   if (!IntersectAabb(&nodes[0], &nodes[4], slab, ray.tMin, hit.t, rootNear))
      return hit;

   StackEntry stack[64];
   int top = 0;
   int cur = 0;

   for (;;)
   {
      const float* node = &nodes[(size_t)cur * 8];
      const int32_t w0 = FloatAsInt(node[3]);
      const int32_t w1 = FloatAsInt(node[7]);

      if (w1 > 0)
      {
         for (int k = 0; k < w1; k++)
         {
            const float* tri = &tris[(size_t)(w0 + k) * 12];
            float t, u, v;
            if (IntersectTriangle(ray.o, ray.d, ray.tMin, hit.t, &tri[0], &tri[4], &tri[8], t, u, v))
            {
               hit.t = t;
               hit.triIndex = FloatAsInt(tri[3]);
               hit.materialId = FloatAsInt(tri[11]);
               hit.u = u;
               hit.v = v;
            }
         }
         bool popped = false;
         while (top > 0)
         {
            const StackEntry e = stack[--top];
            if (e.tNear < hit.t)
            {
               cur = e.idx;
               popped = true;
               break;
            }
         }
         if (!popped)
            break;
      }
      else
      {
         const int leftIdx = w0;
         const int rightIdx = -w1;
         const float* leftNode = &nodes[(size_t)leftIdx * 8];
         const float* rightNode = &nodes[(size_t)rightIdx * 8];

         float tNearL = 0.0f, tNearR = 0.0f;
         const bool hitL = IntersectAabb(&leftNode[0], &leftNode[4], slab, ray.tMin, hit.t, tNearL);
         const bool hitR = IntersectAabb(&rightNode[0], &rightNode[4], slab, ray.tMin, hit.t, tNearR);

         if (hitL && hitR)
         {
            if (tNearL <= tNearR)
            {
               stack[top++] = { rightIdx, tNearR };
               cur = leftIdx;
            }
            else
            {
               stack[top++] = { leftIdx, tNearL };
               cur = rightIdx;
            }
         }
         else if (hitL)
         {
            cur = leftIdx;
         }
         else if (hitR)
         {
            cur = rightIdx;
         }
         else
         {
            bool popped = false;
            while (top > 0)
            {
               const StackEntry e = stack[--top];
               if (e.tNear < hit.t)
               {
                  cur = e.idx;
                  popped = true;
                  break;
               }
            }
            if (!popped)
               break;
         }
      }
   }

   if (!hit.Valid())
      hit.t = 1e30f;
   return hit;
}

void Tlas::Build(const std::vector<Instance>& inInstances, const std::vector<const Blas*>& blases)
{
   nodeTexels.clear();
   instances = inInstances;
   const int numInst = (int)instances.size();
   if (numInst <= 0)
      return;

   std::vector<PrimBuildInfo> prims;
   prims.reserve((size_t)numInst);

   for (int i = 0; i < numInst; i++)
   {
      Instance& inst = instances[(size_t)i];
      if (inst.blasIndex < 0 || inst.blasIndex >= (int)blases.size())
         continue;
      const Blas* blas = blases[(size_t)inst.blasIndex];
      if (blas == nullptr || blas->Empty())
         continue;

      // Compute world-to-local 3x4 affine inverse in double precision so
      // non-uniform scale + rotation does not lose precision in cofactor products.
      double a[16];
      for (int k = 0; k < 16; k++)
         a[k] = (double)inst.transform.m[k];
      double inv[16];
      inv[0] = a[5]*a[10]*a[15] - a[5]*a[11]*a[14] - a[9]*a[6]*a[15] + a[9]*a[7]*a[14] + a[13]*a[6]*a[11] - a[13]*a[7]*a[10];
      inv[4] = -a[4]*a[10]*a[15] + a[4]*a[11]*a[14] + a[8]*a[6]*a[15] - a[8]*a[7]*a[14] - a[12]*a[6]*a[11] + a[12]*a[7]*a[10];
      inv[8] = a[4]*a[9]*a[15] - a[4]*a[11]*a[13] - a[8]*a[5]*a[15] + a[8]*a[7]*a[13] + a[12]*a[5]*a[11] - a[12]*a[7]*a[9];
      inv[12] = -a[4]*a[9]*a[14] + a[4]*a[10]*a[13] + a[8]*a[5]*a[14] - a[8]*a[6]*a[13] - a[12]*a[5]*a[10] + a[12]*a[6]*a[9];
      inv[1] = -a[1]*a[10]*a[15] + a[1]*a[11]*a[14] + a[9]*a[2]*a[15] - a[9]*a[3]*a[14] - a[13]*a[2]*a[11] + a[13]*a[3]*a[10];
      inv[5] = a[0]*a[10]*a[15] - a[0]*a[11]*a[14] - a[8]*a[2]*a[15] + a[8]*a[3]*a[14] + a[12]*a[2]*a[11] - a[12]*a[3]*a[10];
      inv[9] = -a[0]*a[9]*a[15] + a[0]*a[11]*a[13] + a[8]*a[1]*a[15] - a[8]*a[3]*a[13] - a[12]*a[1]*a[11] + a[12]*a[3]*a[9];
      inv[13] = a[0]*a[9]*a[14] - a[0]*a[10]*a[13] - a[8]*a[1]*a[14] + a[8]*a[2]*a[13] + a[12]*a[1]*a[10] - a[12]*a[2]*a[9];
      inv[2] = a[1]*a[6]*a[15] - a[1]*a[7]*a[14] - a[5]*a[2]*a[15] + a[5]*a[3]*a[14] + a[13]*a[2]*a[7] - a[13]*a[3]*a[6];
      inv[6] = -a[0]*a[6]*a[15] + a[0]*a[7]*a[14] + a[4]*a[2]*a[15] - a[4]*a[3]*a[14] - a[12]*a[2]*a[7] + a[12]*a[3]*a[6];
      inv[10] = a[0]*a[5]*a[15] - a[0]*a[7]*a[13] - a[4]*a[1]*a[15] + a[4]*a[3]*a[13] + a[12]*a[1]*a[7] - a[12]*a[3]*a[5];
      inv[14] = -a[0]*a[5]*a[14] + a[0]*a[6]*a[13] + a[4]*a[1]*a[14] - a[4]*a[2]*a[13] - a[12]*a[1]*a[6] + a[12]*a[2]*a[5];
      const double det = a[0]*inv[0] + a[1]*inv[4] + a[2]*inv[8] + a[3]*inv[12];
      const double invDet = std::fabs(det) > 1e-18 ? 1.0 / det : 0.0;
      for (int row = 0; row < 3; row++)
         for (int col = 0; col < 4; col++)
            inst.invTransform[row * 4 + col] = (float)(inv[col * 4 + row] * invDet);

      const float* root = blas->nodeTexels.data();
      const float lo[3] = { root[0], root[1], root[2] };
      const float hi[3] = { root[4], root[5], root[6] };

      Bounds3 wb;
      for (int mask = 0; mask < 8; mask++)
      {
         const float lx = (mask & 1) ? hi[0] : lo[0];
         const float ly = (mask & 2) ? hi[1] : lo[1];
         const float lz = (mask & 4) ? hi[2] : lo[2];
         const float* m = inst.transform.m;
         const float wx = m[0] * lx + m[4] * ly + m[8] * lz + m[12];
         const float wy = m[1] * lx + m[5] * ly + m[9] * lz + m[13];
         const float wz = m[2] * lx + m[6] * ly + m[10] * lz + m[14];
         const float wp[3] = { wx, wy, wz };
         wb.Expand(wp);
      }

      for (int k = 0; k < 3; k++)
      {
         inst.worldMin[k] = wb.lo[k];
         inst.worldMax[k] = wb.hi[k];
      }

      PrimBuildInfo info;
      info.index = i;
      info.bounds = wb;
      for (int k = 0; k < 3; k++)
         info.centroid[k] = 0.5f * (wb.lo[k] + wb.hi[k]);
      prims.push_back(info);
   }

   if (prims.empty())
      return;

   nodeTexels.reserve(prims.size() * 2 * 8);
   Bounds3 rootBounds, rootCent;
   for (const auto& p : prims)
   {
      rootBounds.Expand(p.bounds);
      rootCent.Expand(p.centroid);
   }
   // Each TLAS leaf holds 1 instance so w0 can be rewritten directly to its
   // original instance index without permuting `instances`.
   BuildSahRecursive(prims.data(), 0, (int)prims.size(), rootBounds, rootCent, 1, kCostTrav, kCostIsect, nodeTexels);

   const int numNodes = NodeCount();
   for (int n = 0; n < numNodes; n++)
   {
      float* node = &nodeTexels[(size_t)n * 8];
      const int32_t w0 = FloatAsInt(node[3]);
      const int32_t w1 = FloatAsInt(node[7]);
      if (w1 > 0)
         node[3] = IntAsFloat(prims[(size_t)w0].index);
   }
}

void Tlas::Build(const std::vector<Instance>& inInstances, const std::vector<Blas>& blases)
{
   std::vector<const Blas*> ptrs(blases.size());
   for (size_t i = 0; i < blases.size(); i++)
      ptrs[i] = &blases[i];
   Build(inInstances, ptrs);
}

namespace
{
   template <typename GetBlas>
   Hit TlasIntersectImpl(const Tlas& tlas, const Ray& ray, GetBlas&& getBlas)
   {
      Hit hit;
      if (tlas.Empty())
         return hit;

      hit.t = ray.tMax;
      RaySlab slab;
      slab.Init(ray.o, ray.d);

      const float* nodes = tlas.nodeTexels.data();
      float rootNear = 0.0f;
      if (!IntersectAabb(&nodes[0], &nodes[4], slab, ray.tMin, hit.t, rootNear))
         return hit;

      StackEntry stack[64];
      int top = 0;
      int cur = 0;

      for (;;)
      {
         const float* node = &nodes[(size_t)cur * 8];
         const int32_t w0 = FloatAsInt(node[3]);
         const int32_t w1 = FloatAsInt(node[7]);

         if (w1 > 0)
         {
            const int instIdx = w0;
            const Instance& inst = tlas.instances[(size_t)instIdx];
            const Blas* blas = getBlas(inst.blasIndex);
            if (blas != nullptr)
            {
               const float* m = inst.invTransform;
               Ray localRay;
               localRay.o[0] = m[0] * ray.o[0] + m[1] * ray.o[1] + m[2] * ray.o[2] + m[3];
               localRay.o[1] = m[4] * ray.o[0] + m[5] * ray.o[1] + m[6] * ray.o[2] + m[7];
               localRay.o[2] = m[8] * ray.o[0] + m[9] * ray.o[1] + m[10] * ray.o[2] + m[11];

               localRay.d[0] = m[0] * ray.d[0] + m[1] * ray.d[1] + m[2] * ray.d[2];
               localRay.d[1] = m[4] * ray.d[0] + m[5] * ray.d[1] + m[6] * ray.d[2];
               localRay.d[2] = m[8] * ray.d[0] + m[9] * ray.d[1] + m[10] * ray.d[2];

               localRay.tMin = ray.tMin;
               localRay.tMax = hit.t;

               const Hit localHit = blas->Intersect(localRay);
               if (localHit.Valid() && localHit.t < hit.t)
               {
                  hit = localHit;
                  hit.instanceIndex = instIdx;
                  if (inst.materialId >= 0)
                     hit.materialId = inst.materialId;
               }
            }
            bool popped = false;
            while (top > 0)
            {
               const StackEntry e = stack[--top];
               if (e.tNear < hit.t)
               {
                  cur = e.idx;
                  popped = true;
                  break;
               }
            }
            if (!popped)
               break;
         }
         else
         {
            const int leftIdx = w0;
            const int rightIdx = -w1;
            const float* leftNode = &nodes[(size_t)leftIdx * 8];
            const float* rightNode = &nodes[(size_t)rightIdx * 8];

            float tNearL = 0.0f, tNearR = 0.0f;
            const bool hitL = IntersectAabb(&leftNode[0], &leftNode[4], slab, ray.tMin, hit.t, tNearL);
            const bool hitR = IntersectAabb(&rightNode[0], &rightNode[4], slab, ray.tMin, hit.t, tNearR);

            if (hitL && hitR)
            {
               if (tNearL <= tNearR)
               {
                  stack[top++] = { rightIdx, tNearR };
                  cur = leftIdx;
               }
               else
               {
                  stack[top++] = { leftIdx, tNearL };
                  cur = rightIdx;
               }
            }
            else if (hitL)
            {
               cur = leftIdx;
            }
            else if (hitR)
            {
               cur = rightIdx;
            }
            else
            {
               bool popped = false;
               while (top > 0)
               {
                  const StackEntry e = stack[--top];
                  if (e.tNear < hit.t)
                  {
                     cur = e.idx;
                     popped = true;
                     break;
                  }
               }
               if (!popped)
                  break;
            }
         }
      }

      if (!hit.Valid())
         hit.t = 1e30f;
      return hit;
   }
}

Hit Tlas::Intersect(const Ray& ray, const std::vector<const Blas*>& blases) const
{
   return TlasIntersectImpl(*this, ray, [&](int idx) -> const Blas* { return blases[(size_t)idx]; });
}

Hit Tlas::Intersect(const Ray& ray, const std::vector<Blas>& blases) const
{
   return TlasIntersectImpl(*this, ray, [&](int idx) -> const Blas* { return &blases[(size_t)idx]; });
}
}
