#include "ForestNode.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "SimThreads.h"
#include "TerrainNode.h"

namespace
{
   constexpr float kGrownAt = 8.0f;        // trees are grown at one height, and scaled
   constexpr int kFarSides = 6;            // of a branch: a forest is seen from further off than a tree
   constexpr float kStout = 0.12f;         // how far copies differ in girth
   constexpr float kLean = 0.12f;          // how much of the slope a trunk follows
   constexpr float kSink = 0.012f;         // of its height, so that no root shows on a slope
}

TerrainNode* ForestNode::FindTerrain(IGeometrySource* source)
{
   for (; source != nullptr; source = source->PassthroughSource())
      if (auto* terrain = dynamic_cast<TerrainNode*>(source))
         return terrain;
   return nullptr;
}

void ForestNode::Grow(int kinds, int each)
{
   mStock.clear();
   mStock.resize((size_t)kinds * each);
   SimThreads::ParallelFor(mStock.size(), 1, [&](size_t from, size_t to) {
      for (size_t i = from; i < to; i++)
      {
         Tree::Settings s;
         s.species = mKinds[i / each];
         s.seed = seed * 131 + (int)i * 17 + 1;
         s.height = kGrownAt;
         s.density = std::clamp(detail, 0.0f, 1.0f);
         // Fewer leaves, each larger, keep the crown as full.
         s.leafSize = 1.0f + 0.9f * (1.0f - s.density);
         s.gnarl = gnarl;
         s.sides = kFarSides;
         s.far = true;
         const float r = (float)((i * 37) % 11) / 10.0f;
         s.spread = 0.85f + 0.3f * r;
         s.bare = s.species == Tree::kPine ? 0.15f + 0.2f * r : 0.2f + 0.12f * r;
         Tree::Grown grown;
         Tree::Build(s, grown);
         auto stock = std::make_unique<Stock>();
         stock->tall = std::max(grown.tall, 1e-3f);
         stock->part[0].mesh = std::move(grown.wood);
         stock->part[1].mesh = std::move(grown.foliage);
         stock->part[0].far = std::move(grown.farWood);
         stock->part[1].far = std::move(grown.farFoliage);
         mStock[i] = std::move(stock);
      }
   });
   for (auto& stock : mStock)
      for (int k = 0; k < 2; k++)
      {
         stock->part[k].Changed();
         stock->copies[k].instanceShape = &stock->part[k];
      }
}

void ForestNode::Plant(const Mat4& place)
{
   const int each = (int)mStock.size() / std::max(1, (int)mKinds.size());
   std::vector<std::vector<Mat4>> where(mStock.size());
   std::vector<std::vector<float>> tint(mStock.size());
   for (const Forest::Plant& p : mPlants)
   {
      const size_t i = (size_t)p.kind * each + (size_t)(p.shape % each);
      const float s = p.size / mStock[i]->tall, girth = s * (1.0f + kStout * (2.0f * p.tint - 1.0f));
      Mat4 m = Mat4::Multiply(Mat4::RotationY(p.turn), Mat4::Scale(girth, s, girth));
      // Lean the way the slope falls.
      m = Mat4::Multiply(Mat4::RotationX(std::asin(std::clamp(p.up[2] * kLean, -1.0f, 1.0f))), m);
      m = Mat4::Multiply(Mat4::RotationZ(-std::asin(std::clamp(p.up[0] * kLean, -1.0f, 1.0f))), m);
      m = Mat4::Multiply(Mat4::Translation(p.p[0], p.p[1] - p.size * kSink, p.p[2]), m);
      where[i].push_back(Mat4::Multiply(place, m));
      // Lighter or darker, and warmer or cooler, apart from each other.
      const float light = 1.0f + vary * 0.6f * (p.tint - 0.5f), warm = vary * 0.5f * ((float)((p.shape * 29) % 101) / 100.0f - 0.5f);
      tint[i].push_back(light * (1.0f + warm));
      tint[i].push_back(light);
      tint[i].push_back(light * (1.0f - warm));
   }
   mDrawn.clear();
   mTriangles = 0;
   for (size_t i = 0; i < mStock.size(); i++)
   {
      if (where[i].empty())
         continue;
      for (int k = 0; k < 2; k++)
      {
         if (mStock[i]->part[k].mesh.indices.empty())
            continue;
         mTriangles += mStock[i]->part[k].mesh.indices.size() / 3 * where[i].size();
         mStock[i]->copies[k].SetCopies(where[i], tint[i]);
         mDrawn.push_back(&mStock[i]->copies[k]);
      }
   }
}

void ForestNode::Rebuild()
{
   const auto start = std::chrono::steady_clock::now();
   mKinds.clear();
   const bool on[kKinds] = { oak, pine, birch };
   for (int k = 0; k < kKinds; k++)
      if (on[k])
         mKinds.push_back(k);
   if (mKinds.empty())
      mKinds.push_back(Tree::kOak);

   const int each = std::clamp(shapes, 1, kShapesMost);
   const std::vector<float> grown = { (float)seed, (float)each, detail, gnarl, oak ? 1.0f : 0.0f, pine ? 1.0f : 0.0f, birch ? 1.0f : 0.0f };
   const bool regrow = grown != mGrownFor;
   if (regrow)
   {
      Grow((int)mKinds.size(), each);
      mGrownFor = grown;
   }

   TerrainNode* terrain = FindTerrain(ground);
   mWarning = ground != nullptr && terrain == nullptr ? "Forest stands on a Terrain; other shapes are ignored" : "";
   const Mat4 place = terrain != nullptr ? ground->GetModelMatrix() : Mat4::Identity();
   static const Terrain::Land kFlat;
   const Terrain::Land& land = terrain != nullptr ? terrain->Land() : kFlat;
   const unsigned long long landRevision = terrain != nullptr ? terrain->TextureRevision() : 0;
   std::vector<float> planted = { (float)seed, (float)count, size, area, age, clump, mix, steepest, treeline, vary,
                                  (float)(landRevision & 0xFFFFF), (float)((landRevision >> 20) & 0xFFFFF) };
   planted.insert(planted.end(), place.m, place.m + 16);
   if (regrow || planted != mPlantedFor)
   {
      Forest::Settings s;
      s.seed = seed; s.count = std::max(0, count); s.age = age; s.mix = mix; s.clump = clump;
      s.steepest = steepest; s.treeline = treeline; s.size = std::max(size, 1e-3f);
      s.on[0] = oak; s.on[1] = pine; s.on[2] = birch;
      Forest::Sow(s, land, area, terrain != nullptr ? terrain->height : 0.0f, mPlants);
      // From species to its place among those switched on.
      int slot[kKinds] = {};
      for (size_t k = 0; k < mKinds.size(); k++)
         slot[mKinds[k]] = (int)k;
      for (Forest::Plant& p : mPlants)
         p.kind = slot[p.kind];
      Plant(place);
      mPlantedFor = planted;
      mBuildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
   }

   const float* leaf[kKinds] = { oakLeaf, pineLeaf, birchLeaf };
   for (size_t i = 0; i < mStock.size(); i++)
   {
      mStock[i]->part[0].material = TreePart::Bark(bark, 0.9f);
      mStock[i]->part[1].material = TreePart::Leaves(leaf[mKinds[i / each]], through);
   }
}

void ForestNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   if (auto* upstream = dynamic_cast<INode*>(ground))
      upstream->CookIfNeeded(frameId);
   Rebuild();
}

const Mesh& ForestNode::GetMesh()
{
   static const Mesh kEmpty;
   if (bypassed)
      return kEmpty; // nothing to pass through, so nothing comes out
   MeshRevision();
   return mBaked;
}

unsigned long long ForestNode::MeshRevision()
{
   if (bypassed)
      return 0;
   if (mStock.empty())
      Rebuild();
   if (BakeGroupMesh(this, mSignature, mBaked) || mRevision == 0)
      mRevision = NextMeshRevision();
   return mRevision;
}
