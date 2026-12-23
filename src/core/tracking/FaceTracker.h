#pragma once

#include "OrtRuntime.h"

#include <chrono>
#include <string>
#include <vector>

namespace Tracking
{
   struct FaceResult
   {
      bool found = false;
      float score = 0.f;
      float lm[478][3] = {};   // image pixels (x, y); z in landmark-crop pixels (468..477 are the two irises)
      bool redetected = false;

      // Metric 6-DoF head pose (right-handed camera space: +X right, +Y down, +Z forward/away)
      bool hasPose = false;
      float poseYaw = 0.f;     // degrees, + = looking toward image right
      float posePitch = 0.f;   // degrees, + = looking up
      float poseRoll = 0.f;    // degrees, + = tilting clockwise in image
      float poseTx = 0.f;      // meters, head center X in camera space
      float poseTy = 0.f;      // meters, head center Y in camera space
      float poseTz = 0.f;      // meters, head center depth Z in camera space (> 0)
   };

   // MediaPipe face pipeline on ONNX models: BlazeFace detector -> rotated ROI -> 478 landmarks. Later
   // frames take the ROI from the previous landmarks and skip the detector.
   class FaceTracker
   {
   public:
      bool Open(OrtRuntime& rt, const std::string& packDir, bool preferGpu, std::string& err);
      void Close();
      bool Process(const unsigned char* rgb, int w, int h, FaceResult& out, std::string& err);
      void Reset();

   private:
      struct EuroState
      {
         float x = 0.f;
         float dx = 0.f;
         bool init = false;
      };

      void ResetFilters();

      OrtRuntime* m_rt = nullptr;
      OrtModel* m_det = nullptr;
      OrtModel* m_lm = nullptr;
      bool m_gpuDet = false, m_gpuLm = false;
      bool m_haveRoi = false;
      float m_roi[4] = {};  // cx, cy, size, rot
      std::vector<float> m_anchors;

      EuroState m_lmEuro[478][3] = {};
      EuroState m_roiEuro[4] = {};
      std::chrono::steady_clock::time_point m_lastTime{};
      bool m_hasLastTime = false;
   };
}
