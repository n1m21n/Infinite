#include "FaceTracker.h"

#include "TrackUtil.h"

#include <algorithm>
#include <cmath>

namespace Tracking
{
   static constexpr int kDet = 128;
   static constexpr int kLm = 256;
   static constexpr int kPoints = 478;

   namespace
   {
      struct CanonicalLandmark
      {
         int index;
         float x, y, z;   // meters in head-local frame (+X right, +Y down, +Z away from camera)
         float w;         // Procrustes weight (higher on rigid bony features)
      };

      // Rigid/semi-rigid anatomical subset of MediaPipe's 468 canonical face mesh (meters).
      // Mobile regions (lips, eyelids, lower jaw) are excluded or down-weighted so expressions
      // do not corrupt head pose.
      constexpr CanonicalLandmark kCanonical[] = {
         {10,   0.000f, -0.090f,  0.018f, 0.5f}, // top forehead
         {151,  0.000f, -0.068f,  0.004f, 0.8f}, // mid forehead
         {9,    0.000f, -0.044f, -0.006f, 1.5f}, // glabella
         {107, -0.018f, -0.046f, -0.005f, 0.5f}, // right inner brow
         {336,  0.018f, -0.046f, -0.005f, 0.5f}, // left inner brow
         {168,  0.000f, -0.030f, -0.008f, 2.0f}, // nasion
         {6,    0.000f, -0.020f, -0.014f, 2.0f}, // upper nose bridge
         {197,  0.000f, -0.008f, -0.022f, 2.0f}, // mid nose bridge
         {195,  0.000f,  0.002f, -0.028f, 1.8f}, // lower nose bridge
         {5,    0.000f,  0.010f, -0.034f, 1.5f}, // nose ridge
         {4,    0.000f,  0.018f, -0.040f, 1.5f}, // nose tip
         {1,    0.000f,  0.022f, -0.038f, 1.2f}, // nose apex
         {2,    0.000f,  0.032f, -0.020f, 1.2f}, // subnasale
         {98,  -0.016f,  0.024f, -0.016f, 1.0f}, // right nostril wing
         {327,  0.016f,  0.024f, -0.016f, 1.0f}, // left nostril wing
         {33,  -0.047f, -0.025f,  0.008f, 2.0f}, // right outer eye corner
         {133, -0.018f, -0.024f, -0.002f, 2.0f}, // right inner eye corner
         {362,  0.018f, -0.024f, -0.002f, 2.0f}, // left inner eye corner
         {263,  0.047f, -0.025f,  0.008f, 2.0f}, // left outer eye corner
         {50,  -0.042f,  0.012f,  0.004f, 1.0f}, // right malar cheek
         {280,  0.042f,  0.012f,  0.004f, 1.0f}, // left malar cheek
         {234, -0.071f, -0.008f,  0.056f, 1.2f}, // right tragus/ear
         {454,  0.071f, -0.008f,  0.056f, 1.2f}, // left tragus/ear
         {127, -0.066f, -0.038f,  0.038f, 0.8f}, // right temple
         {356,  0.066f, -0.038f,  0.038f, 0.8f}, // left temple
         {93,  -0.064f,  0.022f,  0.045f, 0.5f}, // right lower cheek
         {323,  0.064f,  0.022f,  0.045f, 0.5f}, // left lower cheek
         {152,  0.000f,  0.090f,  0.005f, 0.3f}, // chin
      };
      constexpr int kCanonicalCount = (int)(sizeof(kCanonical) / sizeof(kCanonical[0]));

      // One-Euro filter step with derivative normalized by `scale` for resolution/distance invariance.
      template <typename State>
      float EuroStepScaled(float x, State& st, float dt, float scale, float minCutoff, float beta)
      {
         if (!st.init)
         {
            st.x = x;
            st.dx = 0.f;
            st.init = true;
            return x;
         }
         auto alpha = [dt](float cutoff)
         {
            const float tau = 1.f / (2.f * kPi * cutoff);
            return 1.f / (1.f + tau / dt);
         };
         const float invScale = 1.f / std::max(1e-4f, scale);
         const float dxNorm = ((x - st.x) / dt) * invScale;
         st.dx += alpha(1.f) * (dxNorm - st.dx);
         const float cutoff = minCutoff + beta * std::fabs(st.dx);
         st.x += alpha(cutoff) * (x - st.x);
         return st.x;
      }

      // Largest eigenvector of a 4x4 symmetric matrix via Jacobi rotations (for Horn's Procrustes).
      void MaxEigenvector4x4(float A[4][4], float q[4])
      {
         float V[4][4] = {
            {1.f, 0.f, 0.f, 0.f},
            {0.f, 1.f, 0.f, 0.f},
            {0.f, 0.f, 1.f, 0.f},
            {0.f, 0.f, 0.f, 1.f}
         };
         for (int iter = 0; iter < 20; ++iter)
         {
            int p = 0, r = 1;
            float maxOff = 0.f;
            for (int i = 0; i < 4; ++i)
               for (int j = i + 1; j < 4; ++j)
                  if (std::fabs(A[i][j]) > maxOff) { maxOff = std::fabs(A[i][j]); p = i; r = j; }
            if (maxOff < 1e-10f) break;

            const float app = A[p][p], arr = A[r][r], apr = A[p][r];
            const float tau = (arr - app) / (2.f * apr);
            const float t = (tau >= 0.f) ? (1.f / (tau + std::sqrt(1.f + tau * tau)))
                                         : (-1.f / (-tau + std::sqrt(1.f + tau * tau)));
            const float c = 1.f / std::sqrt(1.f + t * t);
            const float s = t * c;

            A[p][p] = app - t * apr;
            A[r][r] = arr + t * apr;
            A[p][r] = A[r][p] = 0.f;
            for (int k = 0; k < 4; ++k)
            {
               if (k != p && k != r)
               {
                  const float akp = A[k][p], akr = A[k][r];
                  A[k][p] = A[p][k] = c * akp - s * akr;
                  A[k][r] = A[r][k] = s * akp + c * akr;
               }
               const float vkp = V[k][p], vkr = V[k][r];
               V[k][p] = c * vkp - s * vkr;
               V[k][r] = s * vkp + c * vkr;
            }
         }

         int best = 0;
         for (int i = 1; i < 4; ++i)
            if (A[i][i] > A[best][best]) best = i;
         float norm = 0.f;
         for (int k = 0; k < 4; ++k) { q[k] = V[k][best]; norm += q[k] * q[k]; }
         norm = std::sqrt(std::max(1e-12f, norm));
         for (int k = 0; k < 4; ++k) q[k] /= norm;
      }

      // Weighted Procrustes (Horn's unit-quaternion method): finds R in SO(3), uniform scale s,
      // and translation t minimizing sum_i w_i || Q_i - (s * R * P_i + t) ||^2.
      bool WeightedProcrustes(const float (*P)[3], const float (*Q)[3], const float* W, int n,
                              float R[3][3], float& outScale, float outT[3])
      {
         float wSum = 0.f;
         float pMean[3] = {}, qMean[3] = {};
         for (int i = 0; i < n; ++i)
         {
            const float w = W[i];
            wSum += w;
            for (int j = 0; j < 3; ++j) { pMean[j] += w * P[i][j]; qMean[j] += w * Q[i][j]; }
         }
         if (wSum <= 1e-6f) return false;
         for (int j = 0; j < 3; ++j) { pMean[j] /= wSum; qMean[j] /= wSum; }

         float S[3][3] = {};
         float pVar = 0.f;
         for (int i = 0; i < n; ++i)
         {
            const float w = W[i];
            const float px = P[i][0] - pMean[0], py = P[i][1] - pMean[1], pz = P[i][2] - pMean[2];
            const float qx = Q[i][0] - qMean[0], qy = Q[i][1] - qMean[1], qz = Q[i][2] - qMean[2];
            pVar += w * (px * px + py * py + pz * pz);
            S[0][0] += w * px * qx; S[0][1] += w * px * qy; S[0][2] += w * px * qz;
            S[1][0] += w * py * qx; S[1][1] += w * py * qy; S[1][2] += w * py * qz;
            S[2][0] += w * pz * qx; S[2][1] += w * pz * qy; S[2][2] += w * pz * qz;
         }
         if (pVar <= 1e-8f) return false;

         float N[4][4] = {
            { S[0][0] + S[1][1] + S[2][2], S[1][2] - S[2][1],             S[2][0] - S[0][2],             S[0][1] - S[1][0] },
            { S[1][2] - S[2][1],           S[0][0] - S[1][1] - S[2][2],   S[0][1] + S[1][0],             S[2][0] + S[0][2] },
            { S[2][0] - S[0][2],           S[0][1] + S[1][0],            -S[0][0] + S[1][1] - S[2][2],   S[1][2] + S[2][1] },
            { S[0][1] - S[1][0],           S[2][0] + S[0][2],             S[1][2] + S[2][1],            -S[0][0] - S[1][1] + S[2][2] }
         };
         float q[4];
         MaxEigenvector4x4(N, q);

         const float qw = q[0], qx = q[1], qy = q[2], qz = q[3];
         R[0][0] = 1.f - 2.f * (qy * qy + qz * qz);
         R[0][1] = 2.f * (qx * qy - qw * qz);
         R[0][2] = 2.f * (qx * qz + qw * qy);
         R[1][0] = 2.f * (qx * qy + qw * qz);
         R[1][1] = 1.f - 2.f * (qx * qx + qz * qz);
         R[1][2] = 2.f * (qy * qz - qw * qx);
         R[2][0] = 2.f * (qx * qz - qw * qy);
         R[2][1] = 2.f * (qy * qz + qw * qx);
         R[2][2] = 1.f - 2.f * (qx * qx + qy * qy);

         float cross = 0.f;
         for (int i = 0; i < n; ++i)
         {
            const float px = P[i][0] - pMean[0], py = P[i][1] - pMean[1], pz = P[i][2] - pMean[2];
            const float qx = Q[i][0] - qMean[0], qy = Q[i][1] - qMean[1], qz = Q[i][2] - qMean[2];
            const float rpx = R[0][0] * px + R[0][1] * py + R[0][2] * pz;
            const float rpy = R[1][0] * px + R[1][1] * py + R[1][2] * pz;
            const float rpz = R[2][0] * px + R[2][1] * py + R[2][2] * pz;
            cross += W[i] * (qx * rpx + qy * rpy + qz * rpz);
         }
         outScale = cross / pVar;
         for (int j = 0; j < 3; ++j)
            outT[j] = qMean[j] - outScale * (R[j][0] * pMean[0] + R[j][1] * pMean[1] + R[j][2] * pMean[2]);
         return true;
      }

      void EstimateHeadPose(const float lm[kPoints][3], int w, int h, float roiSize, FaceResult& out)
      {
         if (w <= 0 || h <= 0 || roiSize <= 1e-3f) return;

         constexpr float kFovYRad = 63.0f * (kPi / 180.0f);
         const float f = 0.5f * (float)h / std::tan(kFovYRad * 0.5f);
         const float cx = (float)w * 0.5f, cy = (float)h * 0.5f;
         const float zScale = roiSize / (float)kLm;

         float P[kCanonicalCount][3];
         float Q[kCanonicalCount][3];
         float W[kCanonicalCount];
         for (int i = 0; i < kCanonicalCount; ++i)
         {
            const int idx = kCanonical[i].index;
            P[i][0] = kCanonical[i].x;
            P[i][1] = kCanonical[i].y;
            P[i][2] = kCanonical[i].z;
            Q[i][0] = lm[idx][0] - cx;
            Q[i][1] = lm[idx][1] - cy;
            Q[i][2] = lm[idx][2] * zScale;
            W[i] = kCanonical[i].w;
         }

         float R[3][3] = {}, scale = 1.f, T[3] = {};
         if (!WeightedProcrustes(P, Q, W, kCanonicalCount, R, scale, T) || scale <= 1e-3f)
            return;

         // Initial metric depth from weak-perspective scale (pixels/meter), then refine with
         // 2 perspective-correction iterations in metric camera space.
         float tz = std::clamp(f / scale, 0.05f, 20.0f);
         for (int iter = 0; iter < 2; ++iter)
         {
            for (int i = 0; i < kCanonicalCount; ++i)
            {
               const int idx = kCanonical[i].index;
               const float zi = std::max(0.02f, tz + (lm[idx][2] * zScale) / scale);
               Q[i][0] = ((lm[idx][0] - cx) / f) * zi;
               Q[i][1] = ((lm[idx][1] - cy) / f) * zi;
               Q[i][2] = zi;
            }
            float iterScale = 1.f;
            if (!WeightedProcrustes(P, Q, W, kCanonicalCount, R, iterScale, T))
               return;
            tz = std::clamp(T[2], 0.05f, 20.0f);
         }

         // Extract Euler angles for R = R_y(-yaw) * R_x(-pitch) * R_z(roll).
         const float pitchRad = std::asin(std::clamp(R[1][2], -1.f, 1.f));
         const float cosPitch = std::cos(pitchRad);
         const float yawRad = std::atan2(-R[0][2], R[2][2]);
         const float rollRad = (std::fabs(cosPitch) > 1e-4f) ? std::atan2(R[1][0], R[1][1]) : 0.f;

         out.hasPose = true;
         out.poseYaw = yawRad * (180.f / kPi);
         out.posePitch = pitchRad * (180.f / kPi);
         out.poseRoll = rollRad * (180.f / kPi);
         out.poseTx = T[0];
         out.poseTy = T[1];
         out.poseTz = T[2];
      }
   }

   void FaceTracker::ResetFilters()
   {
      for (int i = 0; i < kPoints; ++i)
         for (int j = 0; j < 3; ++j)
            m_lmEuro[i][j] = EuroState{};
      for (int i = 0; i < 4; ++i)
         m_roiEuro[i] = EuroState{};
      m_hasLastTime = false;
   }

   void FaceTracker::Reset()
   {
      m_haveRoi = false;
      ResetFilters();
   }

   bool FaceTracker::Open(OrtRuntime& rt, const std::string& packDir, bool preferGpu, std::string& err)
   {
      Close();
      m_rt = &rt;
      m_det = rt.OpenModel(packDir + "/models/face_detector.onnx", false, m_gpuDet, err);
      if (!m_det) return false;
      m_lm = rt.OpenModel(packDir + "/models/face_landmarks_detector.onnx", preferGpu, m_gpuLm, err);
      if (!m_lm) { Close(); return false; }
      BuildSsdAnchors(kDet, m_anchors);
      Reset();
      return true;
   }

   void FaceTracker::Close()
   {
      if (m_rt) { m_rt->CloseModel(m_det); m_rt->CloseModel(m_lm); }
      m_det = m_lm = nullptr;
      m_rt = nullptr;
      Reset();
   }

   bool FaceTracker::Process(const unsigned char* rgb, int w, int h, FaceResult& out, std::string& err)
   {
      out = FaceResult{};
      if (!m_det || !m_lm) { err = "not open"; return false; }

      const auto now = std::chrono::steady_clock::now();
      float dt = 1.f / 30.f;
      if (m_hasLastTime)
         dt = std::clamp(std::chrono::duration<float>(now - m_lastTime).count(), 1e-3f, 0.25f);
      m_lastTime = now;
      m_hasLastTime = true;

      std::vector<float> in;
      std::vector<OrtRuntime::Tensor> t;
      std::vector<std::string> names;

      if (!m_haveRoi)
      {
         ResetFilters();
         m_lastTime = now;
         m_hasLastTime = true;

         float sc, padX, padY;
         Letterbox(rgb, w, h, kDet, in, sc, padX, padY);
         if (!m_rt->Run(m_det, in.data(), {1, kDet, kDet, 3}, t, names, err)) return false;
         const OrtRuntime::Tensor* boxes = nullptr;
         const OrtRuntime::Tensor* scores = nullptr;
         for (auto& x : t)
         {
            if (x.shape.size() == 3 && x.shape[2] == 16) boxes = &x;
            else if (x.shape.size() == 3 && x.shape[2] == 1) scores = &x;
         }
         if (!boxes || !scores || (size_t)boxes->shape[1] != m_anchors.size() / 2) { err = "unexpected face detector outputs"; return false; }
         int best = -1;
         float bestS = 0.5f;
         const int na = (int)boxes->shape[1];
         for (int i = 0; i < na; ++i)
         {
            const float s = Sigmoid(scores->data[i]);
            if (s > bestS) { bestS = s; best = i; }
         }
         if (best < 0) return true;  // no face
         const float* r = &boxes->data[(size_t)best * 16];
         const float ax = m_anchors[best * 2], ay = m_anchors[best * 2 + 1];
         auto toX = [&](float v) { return (v * kDet - padX) / sc; };
         auto toY = [&](float v) { return (v * kDet - padY) / sc; };
         const float cx = toX(r[0] / kDet + ax), cy = toY(r[1] / kDet + ay);
         const float bw = r[2] / sc, bh = r[3] / sc;
         // keypoints 0 and 1 are the eyes: the line between them sets the rotation
         const float ex0 = toX(r[4] / kDet + ax), ey0 = toY(r[5] / kDet + ay);
         const float ex1 = toX(r[6] / kDet + ax), ey1 = toY(r[7] / kDet + ay);
         m_roi[0] = cx; m_roi[1] = cy;
         m_roi[2] = std::max(bw, bh) * 1.5f;
         m_roi[3] = NormalizeAngle(-std::atan2(-(ey1 - ey0), ex1 - ex0));
         for (int i = 0; i < 4; ++i)
            m_roiEuro[i] = EuroState{m_roi[i], 0.f, true};
         out.redetected = true;
         out.score = bestS;
      }

      in.assign((size_t)kLm * kLm * 3, 0.f);
      CropRoi(rgb, w, h, m_roi, kLm, in.data());
      if (!m_rt->Run(m_lm, in.data(), {1, kLm, kLm, 3}, t, names, err)) return false;
      const OrtRuntime::Tensor *lm = nullptr, *flag = nullptr;
      for (size_t i = 0; i < t.size(); ++i)
      {
         if (t[i].data.size() == (size_t)kPoints * 3) lm = &t[i];
         else if (names[i] == "Identity_1" && t[i].data.size() == 1) flag = &t[i];
      }
      if (!lm || !flag) { err = "unexpected face landmark outputs"; return false; }
      const float presence = Sigmoid(flag->data[0]);
      if (!out.redetected) out.score = presence;
      if (presence < 0.5f) { Reset(); return true; }

      const float c = std::cos(m_roi[3]), s = std::sin(m_roi[3]);
      for (int i = 0; i < kPoints; ++i)
      {
         const float dx = (lm->data[i * 3] / kLm - 0.5f) * m_roi[2];
         const float dy = (lm->data[i * 3 + 1] / kLm - 0.5f) * m_roi[2];
         out.lm[i][0] = m_roi[0] + c * dx - s * dy;
         out.lm[i][1] = m_roi[1] + s * dx + c * dy;
         out.lm[i][2] = lm->data[i * 3 + 2];
      }

      // 3D One-Euro smoothing on all 478 landmarks, with velocity normalized by inter-ocular
      // distance (landmarks 33..263) in image pixels (x, y) and crop pixels (z).
      const float iodImg = std::max(1.f, std::hypot(out.lm[263][0] - out.lm[33][0], out.lm[263][1] - out.lm[33][1]));
      const float iodCrop = std::max(1.f, iodImg * ((float)kLm / std::max(1.f, m_roi[2])));
      constexpr float kLmMinCutoff = 1.5f;
      constexpr float kLmBeta = 4.0f;
      for (int i = 0; i < kPoints; ++i)
      {
         out.lm[i][0] = EuroStepScaled(out.lm[i][0], m_lmEuro[i][0], dt, iodImg, kLmMinCutoff, kLmBeta);
         out.lm[i][1] = EuroStepScaled(out.lm[i][1], m_lmEuro[i][1], dt, iodImg, kLmMinCutoff, kLmBeta);
         out.lm[i][2] = EuroStepScaled(out.lm[i][2], m_lmEuro[i][2], dt, iodCrop, kLmMinCutoff, kLmBeta);
      }
      out.found = true;

      // Metric 6-DoF head pose via weighted Procrustes against canonical 3D face landmarks.
      EstimateHeadPose(out.lm, w, h, m_roi[2], out);

      // Next ROI: rotation from the outer eye corners (33, 263), size from the landmark box in that frame,
      // smoothed with One-Euro to eliminate crop-feedback jitter.
      const float rot = NormalizeAngle(-std::atan2(-(out.lm[263][1] - out.lm[33][1]), out.lm[263][0] - out.lm[33][0]));
      const float rc = std::cos(rot), rs = std::sin(rot);
      float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
      for (int i = 0; i < 468; ++i)
      {
         const float rx = rc * out.lm[i][0] + rs * out.lm[i][1];
         const float ry = -rs * out.lm[i][0] + rc * out.lm[i][1];
         minX = std::min(minX, rx); maxX = std::max(maxX, rx);
         minY = std::min(minY, ry); maxY = std::max(maxY, ry);
      }
      const float mx = (minX + maxX) * 0.5f, my = (minY + maxY) * 0.5f;
      const float rawCx = rc * mx - rs * my;
      const float rawCy = rs * mx + rc * my;
      const float rawSize = std::max(maxX - minX, maxY - minY) * 1.5f;
      const float roiScale = std::max(1.f, rawSize);
      constexpr float kRoiMinCutoff = 2.0f;
      constexpr float kRoiBeta = 4.0f;
      m_roi[0] = EuroStepScaled(rawCx, m_roiEuro[0], dt, roiScale, kRoiMinCutoff, kRoiBeta);
      m_roi[1] = EuroStepScaled(rawCy, m_roiEuro[1], dt, roiScale, kRoiMinCutoff, kRoiBeta);
      m_roi[2] = EuroStepScaled(rawSize, m_roiEuro[2], dt, roiScale, kRoiMinCutoff, kRoiBeta);
      const float unwrappedRot = m_roiEuro[3].init
         ? (m_roiEuro[3].x + NormalizeAngle(rot - m_roiEuro[3].x))
         : rot;
      m_roi[3] = NormalizeAngle(EuroStepScaled(unwrappedRot, m_roiEuro[3], dt, 1.f, kRoiMinCutoff, kRoiBeta));
      m_haveRoi = true;
      return true;
   }
}
