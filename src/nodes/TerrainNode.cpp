#include "TerrainNode.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "GLUtil.h"
#include "SimThreads.h"
#include "Transport.h"

namespace
{
   constexpr int kDraftShare = 4;
   constexpr float kGrey = 4.0f;            // degrees over which one ground gives way to the next
   constexpr float kSnowSoft = 0.025f;      // the same for the snow line, as a share of the height
   constexpr float kSnowClings = 0.35f;     // how much higher the line sits on a wall than on a shelf
   constexpr float kSnowHolds = 55.0f;      // steeper than this, snow slides off
   constexpr float kQuarter = 90.0f;
   constexpr size_t kVertices = 16384;

   float Smooth(float a, float b, float x)
   {
      const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
      return t * t * (3.0f - 2.0f * t);
   }
   // Mesh colours are linear; the pickers are not.
   float Linear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
}

const std::vector<std::string>& TerrainNode::ShapeNames()
{
   static const std::vector<std::string> kNames = { "mountains", "hills", "island" };
   return kNames;
}

const std::vector<std::string>& TerrainNode::MaskNames()
{
   static const std::vector<std::string> kNames = { "none", "height", "slope", "rivers", "soil" };
   return kNames;
}

const char* TerrainNode::OutputLabel(int index) const
{
   static const char* kLabels[1 + kMapCount] = { "out", "height", "slope", "rivers", "soil" };
   return index >= 0 && index <= kMapCount ? kLabels[index] : "";
}

TerrainNode::~TerrainNode()
{
   for (unsigned int& t : mTex)
      if (t != 0)
         glDeleteTextures(1, &t);
}

const std::vector<float>& TerrainNode::MapOf(int map) const
{
   return map == kHeight ? mLand.height : map == kSlope ? mLand.slope : map == kFlow ? mLand.flow : mLand.soil;
}

Terrain::Settings TerrainNode::Wanted() const
{
   Terrain::Settings s;
   s.shape = shape; s.seed = seed; s.detail = detail;
   s.size = size; s.height = height; s.scale = scale;
   s.rough = rough; s.warp = warp; s.erosion = erosion;
   s.steepest = steepest; s.settle = settle; s.gullies = gullies;
   return s;
}

void TerrainNode::Rebuild()
{
   Terrain::Settings want = Wanted();
   // Held by the hand, or changing frame after frame: the small map. The full
   // one follows as soon as it rests. An export always gets the full one.
   if (!Transport::Instance().IsOfflineMode() && !mLand.height.empty())
   {
      const bool moving = !(want == mBuilt) && mBuilt.detail == want.detail && mCook - mChangedAt <= 1;
      if (dragging || moving)
      {
         want.detail = std::max(want.detail / kDraftShare, 64);
         if (!(want == mBuilt))
            mChangedAt = mCook;
      }
      else if (mBuilt.detail != detail && mCook == mChangedAt)
         return;
   }
   if (mLand.height.empty() || !(want == mBuilt))
   {
      const auto start = std::chrono::steady_clock::now();
      Terrain::Build(want, mLand);
      mBuildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
      mBuilt = want;
      mChangedAt = mCook;
      mLandRevision = NextTextureRevision();
      Terrain::ToMesh(mLand, std::max(1, simplify), mMesh);
      Dress();
      return;
   }
   const std::array<float, 18> dress = { (float)simplify, (float)mask, paint ? 1.0f : 0.0f, rockFrom, snowFrom,
                                         grass[0], grass[1], grass[2], rock[0], rock[1], rock[2],
                                         soil[0], soil[1], soil[2], snow[0], snow[1], snow[2], 0.0f };
   if (dress != mDressed)
   {
      if (dress[0] != mDressed[0])
         Terrain::ToMesh(mLand, std::max(1, simplify), mMesh);
      Dress();
   }
}

// Colours and mask, point by point; the shape stays as it is.
void TerrainNode::Dress()
{
   mDressed = { (float)simplify, (float)mask, paint ? 1.0f : 0.0f, rockFrom, snowFrom,
                grass[0], grass[1], grass[2], rock[0], rock[1], rock[2],
                soil[0], soil[1], soil[2], snow[0], snow[1], snow[2], 0.0f };
   mMeshRevision = NextMeshRevision();
   const size_t count = mMesh.vertices.size();
   mMesh.vertexColor.resize(paint ? count * 3 : 0);
   mMesh.vertexMask.resize(mask > 0 ? count : 0);
   if (count == 0 || (!paint && mask <= 0))
      return;
   const int n = mLand.n, step = std::clamp(simplify, 1, n - 1), m = (n - 1) / step + 1;
   const float tall = std::max(height, 1e-6f);
   float c[4][3];
   for (int k = 0; k < 3; k++)
      c[0][k] = Linear(grass[k]), c[1][k] = Linear(soil[k]), c[2][k] = Linear(rock[k]), c[3][k] = Linear(snow[k]);
   const std::vector<float>* carried = mask > 0 ? &MapOf(std::min(mask - 1, (int)kSoil)) : nullptr;
   SimThreads::ParallelFor(count, kVertices, [&](size_t from, size_t to) {
      for (size_t i = from; i < to; i++)
      {
         const size_t p = (i / m) * step * n + (i % m) * step;
         if (carried != nullptr)
            mMesh.vertexMask[i] = (*carried)[p] / (mask == 1 + kHeight ? tall : 1.0f);
         if (!paint)
            continue;
         const float deg = mLand.slope[p] * kQuarter, up = mLand.height[p] / tall;
         const float line = snowFrom + kSnowClings * (deg - rockFrom) / 90.0f;
         const float w[3] = { Smooth(0.15f, 0.6f, mLand.soil[p]), Smooth(rockFrom - kGrey, rockFrom + kGrey, deg),
                              snowFrom >= 1.0f ? 0.0f
                                               : Smooth(line - kSnowSoft, line + kSnowSoft, up) * (1.0f - Smooth(kSnowHolds - kGrey, kSnowHolds + kGrey, deg)) };
         float* out = &mMesh.vertexColor[i * 3];
         for (int k = 0; k < 3; k++)
         {
            float v = c[0][k];
            for (int g = 0; g < 3; g++)
               v += (c[g + 1][k] - v) * w[g];
            out[k] = v;
         }
      }
   });
}

const Mesh& TerrainNode::GetMesh()
{
   if (bypassed)
   {
      static const Mesh kEmptyMesh;
      return kEmptyMesh;
   }
   Rebuild();
   return mMesh;
}

unsigned long long TerrainNode::MeshRevision()
{
   if (bypassed)
      return 0;
   Rebuild();
   return mMeshRevision;
}

Mat4 TerrainNode::GetModelMatrix() const
{
   return Mat4::Translation(posX, posY, posZ);
}

Material TerrainNode::GetMaterial() const
{
   Material m;
   for (int k = 0; k < 3; k++)
      m.color[k] = paint ? 1.0f : grass[k];
   m.metallic = 0.0f;
   m.roughness = roughness;
   return m;
}

unsigned long long TerrainNode::MaterialRevision() const
{
   return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
}

unsigned int TerrainNode::GetOutputTexture(int index)
{
   const int map = index - 1;
   if (map < 0 || map >= kMapCount || mLand.n < 2)
      return 0;
   if (mTex[map] != 0 && mTexRevision[map] == mLandRevision)
      return mTex[map];
   const std::vector<float>& from = MapOf(map);
   const float share = map == kHeight ? 1.0f / std::max(height, 1e-6f) : 1.0f;
   std::vector<float> pixels(from.size() * 4);
   for (size_t i = 0; i < from.size(); i++)
   {
      const float v = from[i] * share;
      pixels[i * 4] = pixels[i * 4 + 1] = pixels[i * 4 + 2] = v;
      pixels[i * 4 + 3] = 1.0f;
   }
   if (mTex[map] == 0)
      glGenTextures(1, &mTex[map]);
   GLint was = 0;
   glGetIntegerv(GL_TEXTURE_BINDING_2D, &was);
   glBindTexture(GL_TEXTURE_2D, mTex[map]);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, mLand.n, mLand.n, 0, GL_RGBA, GL_FLOAT, pixels.data());
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
   glBindTexture(GL_TEXTURE_2D, (GLuint)was);
   mTexRevision[map] = mLandRevision;
   return mTex[map];
}

void TerrainNode::CookIfNeeded(int frameId)
{
   if (mCook == frameId && !mLand.height.empty())
      return;
   mCook = frameId;
   Rebuild();
}
