#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "FaceMeshTopology.h"
#include "Geometry3DNodes.h"
#include "TrackNodeBase.h"

namespace Tracking { class FaceTracker; }

// --- Face Track ---------------------------------------------------------
// Tracking pack, face. One face from an image/video wire: head position and turn, eyes, brows, mouth, smile
// and where the eyes look, plus a live 468-vertex 3D face mesh (output `kMesh`) and 478-point cloud.
// "left" and "right" are the sides of the preview, so with `mirror` on they match what you see in a mirror.
class FaceTrackNode : public TrackNodeBase, public IGeometrySource
{
public:
   enum Output
   {
      kPresent = 0,
      kHeadX, kHeadY,
      kYaw,     // turn: looking to the left of the preview = 0, right = 1
      kPitch,   // nod: looking down = 0, up = 1
      kRoll,    // head tilt
      kEyeL, kEyeR,   // eye open: closed = 0
      kBrow,    // brows raised
      kMouth,   // mouth open
      kSmile,
      kGazeX, kGazeY,   // where the eyes look inside the head
      kOutputCount,
      kMesh = kOutputCount
   };

   static INode* Create() { return new FaceTrackNode(); }

   FaceTrackNode();
   ~FaceTrackNode() override;

   int OutputCount() const override { return kOutputCount + 1; }
   const char* OutputLabel(int index) const override;
   IModulator* ModulatorOutput(int index) override
   {
      return index == kMesh ? nullptr : TrackNodeBase::ModulatorOutput(index);
   }
   bool IsGeometryOutputIndex(int index) const override { return index == kMesh; }

   void CookIfNeeded(int frameId) override;

   // IGeometrySource
   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override;
   Mat4 GetModelMatrix() const override { return Mat4::Identity(); }
   Material GetMaterial() const override { return Material(); }
   unsigned int GetSurfaceTexture() override
   {
      return (!bypassed && uvMode == 1) ? Input().Texture() : 0;
   }
   unsigned long long SurfaceTextureRevision() const override
   {
      return (!bypassed && uvMode == 1) ? const_cast<FaceTrackNode*>(this)->Input().Revision() : 0;
   }
   const std::vector<Particle>* GetPointCloud() override;
   unsigned long long PointCloudRevision() override;
   float PointBaseSize() const override { return 0.02f; }

   const std::vector<std::pair<int, int>>& OverlayLines() const override;
   bool OverlayKeyPoint(int i) const override;

   static const std::vector<std::string>& OutputModeNames();
   static const std::vector<std::string>& UvModeNames();
   static const std::vector<std::string>& RegionMaskNames();

   int outputMode = 0;  // 0 = mesh, 1 = points
   int uvMode = 1;      // 0 = Canonical UVs, 1 = Live Camera UV projection
   int regionMask = 0;  // 0 = All, 1 = Lips, 2 = Eyes, 3 = Brows, 4 = Contour

   void VisitParams(ParamVisitor& v) override
   {
      TrackNodeBase::VisitParams(v);
      v.Int("outputMode", outputMode);
      v.Int("uvMode", uvMode);
      v.Int("regionMask", regionMask);
   }

protected:
   bool OpenTracker(Tracking::OrtRuntime& rt, const std::string& dir, std::string& err) override;
   void CloseTracker() override;
   bool Infer(const Frame& f, float* vals, std::vector<float>& overlay, bool& found, std::string& err) override;
   bool SmoothOutput(int i) const override { return i != 0 && i != kMesh; }

private:
   void SyncMesh();

   std::unique_ptr<Tracking::FaceTracker> mTracker;

   // Blink-hold state for gaze (worker thread only).
   float mHeldGazeX = 0.5f;
   float mHeldGazeY = 0.5f;
   bool mHaveHeldGaze = false;

   // Latest 478 landmarks published by the worker thread for 3D mesh/cloud construction.
   struct LandmarkFrame
   {
      bool valid = false;
      int w = 0;
      int h = 0;
      float lm[FaceMeshTopology::kTotalLandmarkCount][3] = {};
      uint64_t seq = 0;
   };
   mutable std::mutex mLmMu;
   LandmarkFrame mLatestLm;

   // Render-thread cached geometry.
   Mesh mMesh;
   std::vector<Particle> mPoints;
   unsigned long long mMeshRev = 0;
   unsigned long long mPointCloudRev = 0;
   uint64_t mBuiltSeq = 0;
   int mBuiltUvMode = -1;
   int mBuiltRegionMask = -1;
   bool mBuiltMirror = true;
   bool mBuiltValid = false;
};
