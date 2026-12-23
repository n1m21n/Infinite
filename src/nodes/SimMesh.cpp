#include "nodes/SimMesh.h"

#include <cmath>

#include "nodes/GeometryOpNodes.h"

bool SimMesh::Refresh(IGeometrySource* source)
{
   const Mat4 model = source ? source->GetModelMatrix() : Mat4::Identity();
   const unsigned long long revision = source ? source->MeshRevision() : 0;
   if (mSource == (const void*)source && mRevision == revision && mModel == model)
      return false;
   mSource = source;
   mRevision = revision;
   mModel = model;
   mTris.clear();
   mNormals.clear();
   if (source == nullptr)
      return true;
   Mesh local;
   if (InstanceOnPointsNode* instancer = FindInstancer(source))
      local = MeshOps::RealizeInstances(source->GetMesh(), ResolveInstanceTransforms(source, instancer), source->GetInstanceGroupMatrix(), &instancer->InstanceColors(), 256);
   else
      local = source->GetMesh();
   if (local.Empty())
      return true;
   const Mesh m = MeshOps::Transform(local, model);
   for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
   {
      float tri[9];
      for (int i = 0; i < 3; i++)
      {
         const Vertex& v = m.vertices[m.indices[t + (size_t)i]];
         tri[i * 3] = v.px; tri[i * 3 + 1] = v.py; tri[i * 3 + 2] = v.pz;
      }
      const float a[3] = { tri[3] - tri[0], tri[4] - tri[1], tri[5] - tri[2] };
      const float b[3] = { tri[6] - tri[0], tri[7] - tri[1], tri[8] - tri[2] };
      float n[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
      const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
      if (len < 1e-12f)
         continue;
      for (float& k : n) k /= len;
      mTris.insert(mTris.end(), tri, tri + 9);
      mNormals.insert(mNormals.end(), n, n + 3);
   }
   return true;
}
