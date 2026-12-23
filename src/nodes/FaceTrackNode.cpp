#include "FaceTrackNode.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/tracking/FaceTracker.h"

namespace
{
   const char* kLabels[] = {
      "present", "head x", "head y", "yaw", "pitch", "roll",
      "eye L", "eye R", "brows", "mouth", "smile", "gaze x", "gaze y",
      "mesh"
   };

   float Clamp01(float v) { return std::min(1.f, std::max(0.f, v)); }

   // The face parts drawn in the preview, as runs of landmark indices (MediaPipe face mesh numbering).
   struct Run { std::vector<int> idx; bool closed; };
   const std::vector<Run>& Runs()
   {
      static const std::vector<Run> r = {
         {{10, 338, 297, 332, 284, 251, 389, 356, 454, 323, 361, 288, 397, 365, 379, 378, 400, 377, 152,
           148, 176, 149, 150, 136, 172, 58, 132, 93, 234, 127, 162, 21, 54, 103, 67, 109}, true},
         {{33, 246, 161, 160, 159, 158, 157, 173, 133, 155, 154, 153, 145, 144, 163, 7}, true},
         {{263, 466, 388, 387, 386, 385, 384, 398, 362, 382, 381, 380, 374, 373, 390, 249}, true},
         {{61, 185, 40, 39, 37, 0, 267, 269, 270, 409, 291, 375, 321, 405, 314, 17, 84, 181, 91, 146}, true},
         {{70, 63, 105, 66, 107}, false},
         {{336, 296, 334, 293, 300}, false},
         {{468}, false},
         {{473}, false},
      };
      return r;
   }

   const std::vector<int>& OverlayIndices()
   {
      static std::vector<int> all;
      if (all.empty())
         for (const Run& r : Runs()) all.insert(all.end(), r.idx.begin(), r.idx.end());
      return all;
   }

   uint8_t RegionForMaskParam(int regionMask)
   {
      switch (regionMask)
      {
         case 1: return FaceMeshTopology::kRegionLips;
         case 2: return FaceMeshTopology::kRegionEyes;
         case 3: return FaceMeshTopology::kRegionBrows;
         case 4: return FaceMeshTopology::kRegionContour;
         default: return FaceMeshTopology::kRegionOther;
      }
   }
}

FaceTrackNode::FaceTrackNode() = default;
FaceTrackNode::~FaceTrackNode() { StopWorker(); }

const char* FaceTrackNode::OutputLabel(int index) const
{
   return (index < 0 || index >= kOutputCount + 1) ? "out" : kLabels[index];
}

const std::vector<std::pair<int, int>>& FaceTrackNode::OverlayLines() const
{
   static std::vector<std::pair<int, int>> lines;
   if (lines.empty())
   {
      int base = 0;
      for (const Run& r : Runs())
      {
         const int n = (int)r.idx.size();
         for (int i = 0; i + 1 < n; i++) lines.emplace_back(base + i, base + i + 1);
         if (r.closed && n > 2) lines.emplace_back(base + n - 1, base);
         base += n;
      }
   }
   return lines;
}

bool FaceTrackNode::OverlayKeyPoint(int i) const
{
   return i >= (int)OverlayIndices().size() - 2;   // the two irises
}

bool FaceTrackNode::OpenTracker(Tracking::OrtRuntime& rt, const std::string& dir, std::string& err)
{
   mTracker = std::make_unique<Tracking::FaceTracker>();
   return mTracker->Open(rt, dir, true, err);
}

void FaceTrackNode::CloseTracker()
{
   if (mTracker) mTracker->Close();
   mTracker.reset();
   mHaveHeldGaze = false;
}

void FaceTrackNode::CookIfNeeded(int frameId)
{
   TrackNodeBase::CookIfNeeded(frameId);
   SyncMesh();
}

const Mesh& FaceTrackNode::GetMesh()
{
   if (bypassed) return EmptyMesh();
   SyncMesh();
   return mMesh;
}

unsigned long long FaceTrackNode::MeshRevision()
{
   if (bypassed) return 0;
   SyncMesh();
   return mMeshRev;
}

const std::vector<std::string>& FaceTrackNode::OutputModeNames()
{
   static const std::vector<std::string> kNames = { "mesh", "points" };
   return kNames;
}

const std::vector<std::string>& FaceTrackNode::UvModeNames()
{
   static const std::vector<std::string> kNames = { "canonical", "camera" };
   return kNames;
}

const std::vector<std::string>& FaceTrackNode::RegionMaskNames()
{
   static const std::vector<std::string> kNames = { "all", "lips", "eyes", "brows", "contour" };
   return kNames;
}

const std::vector<Particle>* FaceTrackNode::GetPointCloud()
{
   if (bypassed || outputMode == 0) return nullptr;
   SyncMesh();
   return mPoints.empty() ? nullptr : &mPoints;
}

unsigned long long FaceTrackNode::PointCloudRevision()
{
   if (bypassed || outputMode == 0) return 0;
   SyncMesh();
   return mPointCloudRev;
}

void FaceTrackNode::SyncMesh()
{
   LandmarkFrame snap;
   {
      std::lock_guard<std::mutex> lk(mLmMu);
      if (mLatestLm.seq == mBuiltSeq &&
          uvMode == mBuiltUvMode &&
          regionMask == mBuiltRegionMask &&
          mirror == mBuiltMirror &&
          mLatestLm.valid == mBuiltValid)
      {
         return;
      }
      snap = mLatestLm;
   }

   mBuiltSeq = snap.seq;
   mBuiltUvMode = uvMode;
   mBuiltRegionMask = regionMask;
   mBuiltMirror = mirror;
   mBuiltValid = snap.valid;

   if (!snap.valid || snap.w <= 0 || snap.h <= 0)
   {
      if (!mMesh.vertices.empty() || !mMesh.indices.empty())
      {
         mMesh = Mesh();
         mMeshRev = NextMeshRevision();
      }
      if (!mPoints.empty())
      {
         mPoints.clear();
         mPointCloudRev = NextMeshRevision();
      }
      return;
   }

   constexpr int kVerts = FaceMeshTopology::kVertexCount;
   constexpr int kTotal = FaceMeshTopology::kTotalLandmarkCount;
   constexpr int kTris = FaceMeshTopology::kTriangleCount;

   // Center on the 468 face mesh vertices and scale so face height (10..152) is ~1.5 units.
   float cx = 0.0f, cy = 0.0f, cz = 0.0f;
   for (int i = 0; i < kVerts; ++i)
   {
      cx += snap.lm[i][0];
      cy += snap.lm[i][1];
      cz += snap.lm[i][2];
   }
   cx /= (float)kVerts;
   cy /= (float)kVerts;
   cz /= (float)kVerts;

   const float faceH = std::max(1.0f, std::hypot(snap.lm[10][0] - snap.lm[152][0],
                                                 snap.lm[10][1] - snap.lm[152][1]));
   const float xyScale = 1.5f / faceH;
   const float zScale = 1.5f / 140.0f; // lm[i][2] is in 192px crop space; negative = closer to camera
   const float xSign = mirror ? -1.0f : 1.0f;

   mMesh.vertices.resize(kVerts);
   mMesh.vertexColor.resize(kVerts * 3);
   mMesh.vertexMask.resize(kVerts);
   mMesh.twoSided = true;

   const uint8_t targetRegion = RegionForMaskParam(regionMask);
   const float invW = 1.0f / (float)snap.w;
   const float invH = 1.0f / (float)snap.h;

   for (int i = 0; i < kVerts; ++i)
   {
      Vertex& v = mMesh.vertices[i];
      v.px = xSign * (snap.lm[i][0] - cx) * xyScale;
      v.py = -(snap.lm[i][1] - cy) * xyScale;
      v.pz = -(snap.lm[i][2] - cz) * zScale;
      v.nx = 0.0f;
      v.ny = 0.0f;
      v.nz = 0.0f;

      if (uvMode == 1)
      {
         v.u = snap.lm[i][0] * invW;
         v.v = 1.0f - snap.lm[i][1] * invH;
      }
      else
      {
         v.u = FaceMeshTopology::kCanonicalUVs[i * 2];
         v.v = FaceMeshTopology::kCanonicalUVs[i * 2 + 1];
      }

      const uint8_t reg = FaceMeshTopology::kVertexRegion[i];
      FaceMeshTopology::RegionColor(reg,
         mMesh.vertexColor[i * 3 + 0],
         mMesh.vertexColor[i * 3 + 1],
         mMesh.vertexColor[i * 3 + 2]);
      mMesh.vertexMask[i] = (targetRegion == FaceMeshTopology::kRegionOther || reg == targetRegion) ? 1.0f : 0.0f;
   }

   mMesh.indices.resize(kTris * 3);
   if (targetRegion == FaceMeshTopology::kRegionOther)
   {
      mMesh.faceMask.clear();
   }
   else
   {
      mMesh.faceMask.resize(kTris);
   }

   for (int t = 0; t < kTris; ++t)
   {
      const unsigned int a = FaceMeshTopology::kIndices[t * 3 + 0];
      const unsigned int b = FaceMeshTopology::kIndices[t * 3 + (mirror ? 2 : 1)];
      const unsigned int c = FaceMeshTopology::kIndices[t * 3 + (mirror ? 1 : 2)];
      mMesh.indices[t * 3 + 0] = a;
      mMesh.indices[t * 3 + 1] = b;
      mMesh.indices[t * 3 + 2] = c;

      if (targetRegion != FaceMeshTopology::kRegionOther)
         mMesh.faceMask[t] = (FaceMeshTopology::kFaceRegion[t] == targetRegion) ? 1 : 0;

      const Vertex& va = mMesh.vertices[a];
      const Vertex& vb = mMesh.vertices[b];
      const Vertex& vc = mMesh.vertices[c];
      const float ux = vb.px - va.px, uy = vb.py - va.py, uz = vb.pz - va.pz;
      const float vx = vc.px - va.px, vy = vc.py - va.py, vz = vc.pz - va.pz;
      const float nx = uy * vz - uz * vy;
      const float ny = uz * vx - ux * vz;
      const float nz = ux * vy - uy * vx;

      mMesh.vertices[a].nx += nx; mMesh.vertices[a].ny += ny; mMesh.vertices[a].nz += nz;
      mMesh.vertices[b].nx += nx; mMesh.vertices[b].ny += ny; mMesh.vertices[b].nz += nz;
      mMesh.vertices[c].nx += nx; mMesh.vertices[c].ny += ny; mMesh.vertices[c].nz += nz;
   }

   for (int i = 0; i < kVerts; ++i)
   {
      Vertex& v = mMesh.vertices[i];
      const float len = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
      if (len > 1e-8f)
      {
         v.nx /= len;
         v.ny /= len;
         v.nz /= len;
      }
      else
      {
         v.nx = 0.0f;
         v.ny = 0.0f;
         v.nz = 1.0f;
      }
   }

   mPoints.resize(kTotal);
   for (int i = 0; i < kTotal; ++i)
   {
      Particle& p = mPoints[i];
      p = Particle();
      if (i < kVerts)
      {
         const Vertex& v = mMesh.vertices[i];
         p.px = v.px; p.py = v.py; p.pz = v.pz;
         p.nx = v.nx; p.ny = v.ny; p.nz = v.nz;
         p.r = mMesh.vertexColor[i * 3 + 0];
         p.g = mMesh.vertexColor[i * 3 + 1];
         p.b = mMesh.vertexColor[i * 3 + 2];
      }
      else
      {
         p.px = xSign * (snap.lm[i][0] - cx) * xyScale;
         p.py = -(snap.lm[i][1] - cy) * xyScale;
         p.pz = -(snap.lm[i][2] - cz) * zScale;
         p.nx = 0.0f; p.ny = 0.0f; p.nz = 1.0f;
         FaceMeshTopology::RegionColor(FaceMeshTopology::kRegionEyes, p.r, p.g, p.b);
      }
      p.scale = 1.0f;
      p.hasColor = true;
   }

   mMeshRev = NextMeshRevision();
   mPointCloudRev = NextMeshRevision();
}

bool FaceTrackNode::Infer(const Frame& f, float* v, std::vector<float>& overlay, bool& found, std::string& err)
{
   Tracking::FaceResult r;
   if (!mTracker || !mTracker->Process(f.rgb.data(), f.w, f.h, r, err))
      return false;
   found = r.found;
   if (!found)
   {
      std::lock_guard<std::mutex> lk(mLmMu);
      if (mLatestLm.valid)
      {
         mLatestLm.valid = false;
         ++mLatestLm.seq;
      }
      return true;
   }

   {
      std::lock_guard<std::mutex> lk(mLmMu);
      mLatestLm.valid = true;
      mLatestLm.w = f.w;
      mLatestLm.h = f.h;
      std::memcpy(mLatestLm.lm, r.lm, sizeof(mLatestLm.lm));
      ++mLatestLm.seq;
   }

   const float W = (float)f.w, H = (float)f.h;
   auto X = [&](int i) { const float x = r.lm[i][0] / W; return mirror ? 1.f - x : x; };
   auto Y = [&](int i) { return 1.f - r.lm[i][1] / H; };
   auto dist = [&](int a, int b) { return std::hypot(r.lm[a][0] - r.lm[b][0], r.lm[a][1] - r.lm[b][1]); };

   for (int i : OverlayIndices())
   {
      overlay.push_back(r.lm[i][0] / W);
      overlay.push_back(r.lm[i][1] / H);
   }

   const float faceW = std::max(1e-3f, dist(234, 454));
   const float faceH = std::max(1e-3f, dist(10, 152));

   v[kHeadX] = X(1);
   v[kHeadY] = Y(1);

   // Turn and nod from where the nose tip sits between the cheeks and between forehead and chin, measured
   // along the face's own axes so a tilted head does not read as a turn.
   const float ux = (r.lm[454][0] - r.lm[234][0]) / faceW, uy = (r.lm[454][1] - r.lm[234][1]) / faceW;
   const float mx = (r.lm[454][0] + r.lm[234][0]) * 0.5f, my = (r.lm[454][1] + r.lm[234][1]) * 0.5f;
   const float turn = ((r.lm[1][0] - mx) * ux + (r.lm[1][1] - my) * uy) / faceW;   // + = nose toward image right
   v[kYaw] = Clamp01(0.5f + (mirror ? -turn : turn) * 1.4f);
   const float ax = (r.lm[152][0] - r.lm[10][0]) / faceH, ay = (r.lm[152][1] - r.lm[10][1]) / faceH;
   const float t = ((r.lm[1][0] - r.lm[10][0]) * ax + (r.lm[1][1] - r.lm[10][1]) * ay) / faceH;
   v[kPitch] = Clamp01(0.5f - (t - 0.58f) * 3.0f);
   float roll = std::atan2(r.lm[263][1] - r.lm[33][1], r.lm[263][0] - r.lm[33][0]);   // + = clockwise
   if (mirror) roll = -roll;
   v[kRoll] = Clamp01(0.5f + roll / 3.14159265f);

   // eyes: lid gap over eye width
   auto eyeOpen = [&](int up, int lo, int outer, int inner)
   {
      return Clamp01((dist(up, lo) / std::max(1e-3f, dist(outer, inner)) - 0.10f) / 0.20f);
   };
   const float eyeA = eyeOpen(159, 145, 33, 133);    // the eye on the preview-left when not mirrored
   const float eyeB = eyeOpen(386, 374, 263, 362);
   v[kEyeL] = mirror ? eyeB : eyeA;
   v[kEyeR] = mirror ? eyeA : eyeB;

   // brows: gap between brow and upper lid over eye width
   const float browA = (r.lm[159][1] - r.lm[105][1]) / std::max(1e-3f, dist(33, 133));
   const float browB = (r.lm[386][1] - r.lm[334][1]) / std::max(1e-3f, dist(263, 362));
   v[kBrow] = Clamp01(((browA + browB) * 0.5f - 0.35f) / 0.40f);

   const float mouthW = std::max(1e-3f, dist(61, 291));
   v[kMouth] = Clamp01(dist(13, 14) / mouthW / 0.6f);
   v[kSmile] = Clamp01((mouthW / faceW - 0.34f) / 0.14f);

   // gaze: iris position between the eye corners and between the lids, held steady during blinks
   if (std::min(eyeA, eyeB) < 0.2f && mHaveHeldGaze)
   {
      v[kGazeX] = mHeldGazeX;
      v[kGazeY] = mHeldGazeY;
   }
   else
   {
      auto along = [&](int iris, int from, int to)
      {
         const float dx = r.lm[to][0] - r.lm[from][0], dy = r.lm[to][1] - r.lm[from][1];
         const float len2 = std::max(1e-6f, dx * dx + dy * dy);
         return ((r.lm[iris][0] - r.lm[from][0]) * dx + (r.lm[iris][1] - r.lm[from][1]) * dy) / len2;
      };
      const float toRight = (along(468, 33, 133) + (1.f - along(473, 263, 362))) * 0.5f;   // 0.5 = centred
      const float gx = Clamp01(0.5f + (toRight - 0.5f) * 2.2f);
      const float gazeX = mirror ? 1.f - gx : gx;
      const float vert = ((r.lm[468][1] - r.lm[159][1]) / std::max(1e-3f, r.lm[145][1] - r.lm[159][1]) +
                          (r.lm[473][1] - r.lm[386][1]) / std::max(1e-3f, r.lm[374][1] - r.lm[386][1])) * 0.5f;
      const float gazeY = Clamp01(0.5f + (0.5f - vert) * 2.5f);
      v[kGazeX] = gazeX;
      v[kGazeY] = gazeY;
      mHeldGazeX = gazeX;
      mHeldGazeY = gazeY;
      mHaveHeldGaze = true;
   }
   return true;
}
