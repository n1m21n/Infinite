#pragma once

#include <vector>

#include "nodes/Geometry3DNodes.h"

// A mesh on a simulation's emitter or collider pin as world-space triangles,
// gathered again only when the mesh or its transform changes.
class SimMesh
{
public:
   // True when the triangles changed (also when the pin was just emptied).
   bool Refresh(IGeometrySource* source);
   const std::vector<float>& Tris() const { return mTris; }         // 9 floats a triangle
   const std::vector<float>& Normals() const { return mNormals; }   // 3 floats a triangle, unit length

private:
   std::vector<float> mTris, mNormals;
   const void* mSource = nullptr;
   unsigned long long mRevision = 0;
   Mat4 mModel = Mat4::Identity();
};
