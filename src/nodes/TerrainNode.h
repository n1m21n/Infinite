#pragma once

#include <array>
#include <string>
#include <vector>

#include "Geometry3DNodes.h"
#include "core/Terrain.h"

// Land shaped by its own rivers (core/Terrain.h), coloured by what would lie
// there: rock where it is steep, soil where water dropped it, grass on the
// rest, snow above a line. The maps behind that come out as pictures, so
// anything downstream can follow the slope, the rivers or the soil.
class TerrainNode : public INode, public IGeometrySource
{
public:
   enum Map { kHeight = 0, kSlope, kFlow, kSoil, kMapCount };
   static const std::vector<std::string>& ShapeNames();
   static const std::vector<std::string>& MaskNames();

   static INode* Create() { return new TerrainNode(); }
   ~TerrainNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   unsigned int GetOutputTexture(int index) override;
   int GetOutputWidth() const override { return mLand.n; }
   int GetOutputHeight() const override { return mLand.n; }
   int OutputCount() const override { return 1 + kMapCount; }
   const char* OutputLabel(int index) const override;
   unsigned long long TextureRevision() const override { return mLandRevision; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override;
   Mat4 GetModelMatrix() const override;
   Material GetMaterial() const override;
   unsigned long long MaterialRevision() const override;

   // The land itself, for anything that stands on it.
   const Terrain::Land& Land() { Rebuild(); return mLand; }
   double BuildMs() const { return mBuildMs; }

   int shape = Terrain::kMountains;
   int seed = 1;
   int detail = 512;                 // points along one side
   float size = 10.0f;
   float height = 2.0f;
   float scale = 2.5f;
   float rough = 0.5f;
   float warp = 0.35f;
   float erosion = 0.5f;
   float steepest = 50.0f;
   float settle = 0.3f;
   float gullies = 0.3f;
   int simplify = 1;                 // points of the land per vertex of the mesh
   int mask = 0;                     // what the mesh carries as its mask

   bool paint = true;
   float grass[3] = { 0.20f, 0.27f, 0.11f };
   float rock[3] = { 0.34f, 0.31f, 0.28f };
   float soil[3] = { 0.42f, 0.35f, 0.25f };
   float snow[3] = { 0.92f, 0.94f, 0.97f };
   float rockFrom = 32.0f;           // degrees where grass gives way to rock
   float snowFrom = 0.75f;           // share of the height; 1 is none

   float posX = 0.0f, posY = 0.0f, posZ = 0.0f;
   float roughness = 0.92f;

   // Set by the node's card while a control is held: a quarter-size map, whose
   // big forms are the same, keeps up with the hand.
   bool dragging = false;

   void VisitParams(ParamVisitor& v) override
   {
      v.Int("shape", shape); v.Int("seed", seed); v.Int("detail", detail);
      v.Float("size", size); v.Float("height", height); v.Float("scale", scale);
      v.Float("rough", rough); v.Float("warp", warp); v.Float("erosion", erosion);
      v.Float("steepest", steepest); v.Float("settle", settle); v.Float("gullies", gullies);
      v.Int("simplify", simplify); v.Int("mask", mask);
      v.Bool("paint", paint);
      v.Color("grass", grass); v.Color("rock", rock); v.Color("soil", soil); v.Color("snow", snow);
      v.Float("rockFrom", rockFrom); v.Float("snowFrom", snowFrom);
      v.Float("posX", posX); v.Float("posY", posY); v.Float("posZ", posZ);
      v.Float("roughness", roughness);
   }

private:
   Terrain::Settings Wanted() const;
   void Rebuild();
   void Dress();
   const std::vector<float>& MapOf(int map) const;

   Terrain::Land mLand;
   Terrain::Settings mBuilt;
   Mesh mMesh;
   unsigned long long mLandRevision = 0, mMeshRevision = 0;
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;
   std::array<float, 18> mDressed{};
   double mBuildMs = 0.0;
   int mCook = 0, mChangedAt = -2;

   unsigned int mTex[kMapCount] = {};
   unsigned long long mTexRevision[kMapCount] = {};
};
