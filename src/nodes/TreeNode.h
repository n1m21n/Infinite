#pragma once

#include <string>
#include <vector>

#include "Geometry3DNodes.h"
#include "GeometryOpNodes.h"
#include "core/Tree.h"

// One half of a tree, wood or leaves, as a shape of its own with its own
// material. The two leave a node together as a group, through one pin.
class TreePart : public IGeometrySource
{
public:
   Mesh mesh;
   std::vector<Mesh> far;
   Material material;
   Mat4 place = Mat4::Identity();

   void Changed() { mRevision = NextMeshRevision(); }

   const Mesh& GetMesh() override { return mesh; }
   unsigned long long MeshRevision() override { return mRevision; }
   const std::vector<Mesh>* FarMeshes() override { return far.empty() ? nullptr : &far; }
   Mat4 GetModelMatrix() const override { return place; }
   Material GetMaterial() const override { return material; }
   unsigned long long MaterialRevision() const override { return ComputeContentRevision(material, mMaterialRevision, mLastMaterialHash); }

   static Material Bark(const float color[3], float roughness);
   // `through` is the share of the light that comes out on the far side.
   static Material Leaves(const float color[3], float through);

private:
   unsigned long long mRevision = 0;
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;
};

// A tree grown toward the light (core/Tree.h). Branches reach for free space,
// each is as thick as what it carries, and the leaves are real leaves, so
// light shines through them without any cut-out picture.
class TreeNode : public INode, public IGeometrySource
{
public:
   static const std::vector<std::string>& SpeciesNames();

   static INode* Create() { return new TreeNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override;
   Mat4 GetModelMatrix() const override { return Mat4::Identity(); }
   Material GetMaterial() const override { return Material(); }
   int GroupChildCount() const override { return bypassed ? 0 : mLeaves.mesh.indices.empty() ? 1 : 2; }
   IGeometrySource* GroupChild(int index) const override
   {
      return bypassed ? nullptr : index == 0 ? const_cast<TreePart*>(&mWood) : index == 1 ? const_cast<TreePart*>(&mLeaves) : nullptr;
   }

   int LeafCount() const { return mLeafCount; }
   size_t TriangleCount() const { return (mWood.mesh.indices.size() + mLeaves.mesh.indices.size()) / 3; }

   int species = Tree::kOak;
   int seed = 1;
   float height = 2.0f;
   float spread = 1.0f;
   float density = 0.5f;
   float gnarl = 0.3f;
   float bare = 0.25f;               // share of the trunk without branches
   float leaves = 1.0f;
   float leafSize = 1.0f;
   int sides = 12;

   float bark[3] = { 0.36f, 0.29f, 0.23f };
   float leaf[3] = { 0.33f, 0.46f, 0.16f };
   float through = 0.45f;
   float roughness = 0.9f;

   float posX = 0.0f, posY = 0.0f, posZ = 0.0f;
   float turn = 0.0f;

   void VisitParams(ParamVisitor& v) override
   {
      v.Int("species", species); v.Int("seed", seed);
      v.Float("height", height); v.Float("spread", spread); v.Float("density", density);
      v.Float("gnarl", gnarl); v.Float("bare", bare);
      v.Float("leaves", leaves); v.Float("leafSize", leafSize); v.Int("sides", sides);
      v.Color("bark", bark); v.Color("leaf", leaf); v.Float("through", through); v.Float("roughness", roughness);
      v.Float("posX", posX); v.Float("posY", posY); v.Float("posZ", posZ); v.Float("turn", turn);
   }

private:
   void Rebuild();

   Tree::Settings mBuilt;
   TreePart mWood, mLeaves;
   int mLeafCount = 0;
   Mesh mBaked;
   unsigned long long mSignature = 0, mRevision = 0;
};
