#pragma once

#include <memory>
#include <string>
#include <vector>

#include "TreeNode.h"
#include "core/Forest.h"

class TerrainNode;

// A wood that decides for itself where its trees stand (core/Forest.h): on
// soil that holds, below the tree line, out of the river and out of each
// other's shade. A few trees of each species are grown and then drawn many
// times, each copy turned, scaled and tinted on its own.
class ForestNode : public INode, public IGeometrySource
{
public:
   static constexpr int kKinds = 3;
   static constexpr int kShapesMost = 16;

   static INode* Create() { return new ForestNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override;
   Mat4 GetModelMatrix() const override { return Mat4::Identity(); }
   Material GetMaterial() const override { return Material(); }
   int GroupChildCount() const override { return bypassed ? 0 : (int)mDrawn.size(); }
   IGeometrySource* GroupChild(int index) const override
   {
      return !bypassed && index >= 0 && index < (int)mDrawn.size() ? mDrawn[(size_t)index] : nullptr;
   }
   const std::string& CookWarning() const override { return mWarning; }

   IGeometrySource* ground = nullptr;
   IGeometrySource** GeometryInputSlot(int slot) override { return slot == 0 ? &ground : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "terrain" : nullptr; }

   int TreeCount() const { return (int)mPlants.size(); }
   size_t TriangleCount() const { return mTriangles; }
   double BuildMs() const { return mBuildMs; }
   const std::vector<Forest::Plant>& Plants() const { return mPlants; }

   int seed = 1;
   int count = 1600;
   float size = 0.5f;                // height of a grown tree
   float area = 10.0f;               // across, when no terrain is wired in
   float age = 0.6f;
   float clump = 0.5f;
   float mix = 0.35f;
   float steepest = 38.0f;
   float treeline = 0.8f;
   bool oak = true, pine = true, birch = true;

   int shapes = 6;                   // different trees grown per species
   float detail = 0.35f;             // leaves and twigs per tree
   float gnarl = 0.3f;

   float bark[3] = { 0.36f, 0.29f, 0.23f };
   float oakLeaf[3] = { 0.33f, 0.46f, 0.16f };
   float pineLeaf[3] = { 0.17f, 0.32f, 0.16f };
   float birchLeaf[3] = { 0.47f, 0.56f, 0.20f };
   float vary = 0.4f;                // how far trees differ in colour
   float through = 0.45f;

   void VisitParams(ParamVisitor& v) override
   {
      v.Int("seed", seed); v.Int("count", count); v.Float("size", size); v.Float("area", area);
      v.Float("age", age); v.Float("clump", clump); v.Float("mix", mix);
      v.Float("steepest", steepest); v.Float("treeline", treeline);
      v.Bool("oak", oak); v.Bool("pine", pine); v.Bool("birch", birch);
      v.Int("shapes", shapes); v.Float("detail", detail); v.Float("gnarl", gnarl);
      v.Color("bark", bark); v.Color("oakLeaf", oakLeaf); v.Color("pineLeaf", pineLeaf); v.Color("birchLeaf", birchLeaf);
      v.Float("vary", vary); v.Float("through", through);
   }

private:
   // One grown tree and all its copies.
   struct Stock
   {
      TreePart part[2];                  // wood, leaves
      InstanceOnPointsNode copies[2];
      float tall = 1.0f;
   };
   void Rebuild();
   void Grow(int kinds, int each);
   void Plant(const Mat4& place);
   static TerrainNode* FindTerrain(IGeometrySource* source);

   std::vector<std::unique_ptr<Stock>> mStock;   // by kind, then shape
   std::vector<IGeometrySource*> mDrawn;
   std::vector<Forest::Plant> mPlants;
   std::vector<int> mKinds;                      // the species switched on
   std::vector<float> mGrownFor, mPlantedFor;
   std::string mWarning;
   size_t mTriangles = 0;
   double mBuildMs = 0.0;
   Mesh mBaked;
   unsigned long long mSignature = 0, mRevision = 0;
   int mLastCookFrame = -1;
};
