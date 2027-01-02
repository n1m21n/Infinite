#include "ShapeResonatorKernel.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "audio/AudioBuffer.h"
#include "audio/DspMath.h"
#include "audio/dsp/SimdF4.h"
#include "nodes/AudioEffectNode.h"
#include "nodes/Geometry3DNodes.h"

namespace
{
   inline float HorizontalSum(VoiceSimd::F4 v)
   {
#if defined(INFINITE_F4_NEON)
      return vaddvq_f32(v.v);
#elif defined(INFINITE_F4_SSE)
      __m128 shuf = _mm_shuffle_ps(v.v, v.v, _MM_SHUFFLE(2, 3, 0, 1));
      __m128 sums = _mm_add_ps(v.v, shuf);
      shuf = _mm_movehl_ps(shuf, sums);
      return _mm_cvtss_f32(_mm_add_ss(sums, shuf));
#else
      return (v.v[0] + v.v[1]) + (v.v[2] + v.v[3]);
#endif
   }

   inline VoiceSimd::F4 MulAdd(VoiceSimd::F4 a, VoiceSimd::F4 b, VoiceSimd::F4 c)
   {
#if defined(INFINITE_F4_NEON)
      return VoiceSimd::F4(vfmaq_f32(c.v, a.v, b.v));
#else
      return a * b + c;
#endif
   }

   inline VoiceSimd::F4 NegMulAdd(VoiceSimd::F4 a, VoiceSimd::F4 b, VoiceSimd::F4 c)
   {
#if defined(INFINITE_F4_NEON)
      return VoiceSimd::F4(vfmsq_f32(c.v, a.v, b.v));
#else
      return c - a * b;
#endif
   }

   // Plate shown until a geometry is cabled: a 1.5 x 1 rectangle. Not a square -
   // a square's modes come in degenerate pairs, which the solver may return as
   // any mix of the pair, so its mode shapes would depend on solver noise.
   void BuildDefaultPlate(std::vector<float>& pos, std::vector<uint32_t>& idx)
   {
      const int nx = 30, ny = 20;
      for (int j = 0; j <= ny; j++)
         for (int i = 0; i <= nx; i++)
         {
            pos.push_back(1.5f * (float)i / nx);
            pos.push_back((float)j / ny);
            pos.push_back(0.0f);
         }
      for (int j = 0; j < ny; j++)
         for (int i = 0; i < nx; i++)
         {
            const uint32_t v = (uint32_t)(j * (nx + 1) + i);
            idx.insert(idx.end(), { v, v + 1, v + nx + 2, v, v + nx + 2, v + nx + 1 });
         }
   }
}

ShapeResonatorKernel::ShapeResonatorKernel() = default;

ShapeResonatorKernel::~ShapeResonatorKernel()
{
   if (mWorker.joinable())
      mWorker.join();
}

void ShapeResonatorKernel::PrepareToPlay(double sampleRate, int)
{
   mSampleRate = sampleRate;
   Reset();
}

void ShapeResonatorKernel::Reset()
{
   for (int c = 0; c < kMaxChannels; c++)
      for (int m = 0; m < kMaxModes; m++)
         mRe[c][m] = mIm[c][m] = 0.0f;
}

void ShapeResonatorKernel::StartSolve(Kind kind, bool closed, std::vector<float> positions, std::vector<uint32_t> indices)
{
   mJobDone.store(false, std::memory_order_relaxed);
   mJobRunning = true;
   mLastSolveStart = std::chrono::steady_clock::now();
   auto solve = [this, kind, closed, p = std::move(positions), i = std::move(indices)]() {
      const int nv = (int)(p.size() / 3);
      switch (kind)
      {
         case Kind::kCloud:
            mJobResult = MeshModalSolver::SolveCloud(p.data(), nv, kMaxModes);
            break;
         case Kind::kCurve:
            mJobResult = MeshModalSolver::SolveCurve(p.data(), nv, closed, kMaxModes);
            break;
         default:
            mJobResult = MeshModalSolver::Solve(p.data(), nv, i.data(), (int)i.size(), kMaxModes);
            break;
      }
      mJobDone.store(true, std::memory_order_release);
   };
#ifdef __EMSCRIPTEN__
   solve(); // the website build has no threads: solve inline
#else
   mWorker = std::thread(std::move(solve));
#endif
}

void ShapeResonatorKernel::CollectSolve()
{
   if (!mJobRunning || !mJobDone.load(std::memory_order_acquire))
      return;
   if (mWorker.joinable())
      mWorker.join();
   mJobRunning = false;
   if (mJobResult.valid)
   {
      mModes = mJobResult;
      mSolvedGeo = mJobGeo;
      mSolvedRev = mJobRev;
   }
   else
   {
      // Unusable input (empty, degenerate, NaN): fall silent rather than keep ringing the previous shape, and
      // remember the revision so we do not retry every cook.
      mModes = MeshModalSolver::Modes();
      mSolvedGeo = mJobGeo;
      mSolvedRev = mJobRev;
   }
}

void ShapeResonatorKernel::Publish(const Coeffs& c)
{
   mBuf[mWriteIdx] = c;
   mWriteIdx = mMailbox.exchange(mWriteIdx | 4, std::memory_order_acq_rel) & 3;
}

void ShapeResonatorKernel::PushParams(const AudioEffectNode& node, double sampleRate)
{
   mSampleRate = sampleRate;
   CollectSolve();

   IGeometrySource* geo = node.geometry;
   const void* geoKey = geo;
   unsigned long long rev = 0ull;
   if (geo)
      rev = geo->MeshRevision() * 1000003ull ^ geo->PointCloudRevision() * 998244353ull ^ geo->CurveStamp();
   const bool stale = !mHaveRequest || geoKey != mSolvedGeo || rev != mSolvedRev;
   const bool alreadyQueued = mJobRunning && geoKey == mJobGeo && rev == mJobRev;
   // A new source (or the first solve) goes straight away; only a revision change on the source we already
   // solved waits out the throttle.
   const bool sameSource = mHaveRequest && geoKey == mSolvedGeo;
   const bool throttled = sameSource &&
      std::chrono::steady_clock::now() - mLastSolveStart < std::chrono::milliseconds(400);
   if (stale && !mJobRunning && !alreadyQueued && !throttled)
   {
      std::vector<float> pos;
      std::vector<uint32_t> idx;
      Kind kind = Kind::kMesh;
      bool closed = false;
      if (geo)
      {
         const Mesh& mesh = geo->GetMesh();
         const std::vector<Particle>* cloud = geo->GetPointCloud();
         const Polyline* curve = geo->GetCurve();
         if (!mesh.indices.empty())
         {
            pos.reserve(mesh.vertices.size() * 3);
            for (const Vertex& v : mesh.vertices)
               pos.insert(pos.end(), { v.px, v.py, v.pz });
            idx.assign(mesh.indices.begin(), mesh.indices.end());
         }
         else if (cloud && !cloud->empty())
         {
            kind = Kind::kCloud;
            for (const Particle& pt : *cloud)
               if (pt.alive)
                  pos.insert(pos.end(), { pt.px, pt.py, pt.pz });
         }
         else if (curve && !curve->Empty())
         {
            kind = Kind::kCurve;
            closed = curve->closed;
            pos = curve->points;
         }
         else if (!mesh.vertices.empty())
         {
            kind = Kind::kCloud; // vertices with no faces (Points to Vertices)
            for (const Vertex& v : mesh.vertices)
               pos.insert(pos.end(), { v.px, v.py, v.pz });
         }
      }
      else
         BuildDefaultPlate(pos, idx);
      mHaveRequest = true;
      mJobGeo = geoKey;
      mJobRev = rev;
      StartSolve(kind, closed, std::move(pos), std::move(idx));
   }

   // Turn modes + params into resonator coefficients (main thread, cheap).
   const float tune = std::clamp(node.Param("tune"), 20.0f, 2000.0f);
   const float decay = std::clamp(node.Param("decay"), 0.02f, 20.0f);
   const float damping = std::clamp(node.Param("damping"), 0.0f, 1.0f);
   const float pos = std::clamp(node.Param("pos"), 0.0f, 1.0f);
   const int wantModes = std::clamp((int)std::lround(node.Param("modes")), 1, kMaxModes);

   Coeffs c;
   mFreqCount = 0;
   if (mModes.valid && mModes.count > 0)
   {
      const float lambda0 = mModes.lambda[0];
      const float nyq = (float)(0.45 * sampleRate);
      const float posExact = pos * (float)(MeshModalSolver::kPickPoints - 1);
      const int pickIn0 = std::clamp((int)std::floor(posExact), 0, MeshModalSolver::kPickPoints - 1);
      const int pickIn1 = std::min(pickIn0 + 1, MeshModalSolver::kPickPoints - 1);
      const float pickFrac = posExact - (float)pickIn0;
      const int pickOut0 = MeshModalSolver::kPickPoints - 1 - pickIn0;
      const int pickOut1 = MeshModalSolver::kPickPoints - 1 - pickIn1;
      const float rateRef = std::sqrt(48000.0f / (float)sampleRate);
      float norm = 0.0f;
      for (int i = 0; i < std::min(wantModes, mModes.count); i++)
      {
         const float f = tune * std::sqrt(mModes.lambda[i] / lambda0);
         if (f >= nyq)
            break;
         const float w = 6.28318530718f * f / (float)sampleRate;
         const float t60 = decay * std::pow(tune / f, damping * 1.5f);
         const float r = std::exp(-6.9078f / (t60 * (float)sampleRate));
         const int k = c.n++;
         c.c[k] = r * std::cos(w);
         c.s[k] = r * std::sin(w);
         // The impulse response is bIn r^(n+1) sin((n+1) w), whose sum of h^2
         // is about bIn^2 / (4 (1-r)); 2 sqrt(1-r) makes it unity white-noise
         // power gain per mode. So every mode answers a
         // broadband hit equally (no 1/f tilt), a hit carries the same energy
         // whatever the decay (longer decay = quieter but longer ring), and with
         // unit-RMS shapes and sum(gOut^2) = 1 broadband in ~= broadband out.
         // Referenced to 48 kHz: real input has a fixed spectral density, not a
         // fixed per-sample power, so without rateRef a mode would ring 3 dB
         // louder each time the rate doubles.
         const float shapeIn = mModes.shape[i][pickIn0] + pickFrac * (mModes.shape[i][pickIn1] - mModes.shape[i][pickIn0]);
         const float shapeOut = mModes.shape[i][pickOut0] + pickFrac * (mModes.shape[i][pickOut1] - mModes.shape[i][pickOut0]);
         c.bIn[k] = 2.0f * std::sqrt(1.0f - r) * rateRef * shapeIn;
         c.gOut[k] = shapeOut;
         mFreqs[k] = f;
         norm += c.gOut[k] * c.gOut[k];
      }
      mFreqCount = c.n;
      if (c.n > 0)
      {
         const float g = 1.0f / std::sqrt(std::max(norm, 1e-6f));
         for (int k = 0; k < c.n; k++)
            c.gOut[k] *= g;
      }
   }
   Publish(c);
}

int ShapeResonatorKernel::ModeFrequencies(float* out, int maxCount) const
{
   const int n = std::min(mFreqCount, maxCount);
   for (int i = 0; i < n; i++)
      out[i] = mFreqs[i];
   return n;
}

void ShapeResonatorKernel::ProcessBlock(const AudioBuffer& in, const AudioBuffer*, AudioBuffer& out)
{
   if (mMailbox.load(std::memory_order_relaxed) & 4)
   {
      mReadIdx = mMailbox.exchange(mReadIdx, std::memory_order_acq_rel) & 3;
      mTarget = mBuf[mReadIdx];
      if (mCur.n == 0)
         mCur = mTarget; // nothing ringing yet: start at the target, no glide
   }

   // Glide the live coefficients toward the target with a ~20 ms one-pole,
   // ramped per sample inside the block, so a tune/pos sweep or a new mesh
   // never steps. With the coupled form a moving tune bends a ringing mode's
   // pitch without rescaling it; a per-block step (the old 0.35 per block)
   // still read as a +15..19 dB transient in FXAUDIT's click test.
   const int numFrames = out.numFrames;
   if (numFrames <= 0)
      return;

   const float k = 1.0f - std::exp(-(float)numFrames / (0.02f * (float)mSampleRate));
   const Coeffs from = mCur;
   const int n = std::max(mCur.n, mTarget.n);
   if (n == 0)
   {
      for (int ch = 0; ch < out.numChannels; ch++)
         std::memset(out.channels[ch], 0, (size_t)numFrames * sizeof(float));
      return;
   }

   const float invFrames = 1.0f / (float)numFrames;
   alignas(16) float curBIn[kMaxModes], curC[kMaxModes], curS[kMaxModes], curGOut[kMaxModes];
   alignas(16) float stepBIn[kMaxModes], stepC[kMaxModes], stepS[kMaxModes], stepGOut[kMaxModes];

   bool steady = true;
   for (int m = 0; m < n; m++)
   {
      const bool tIn = m < mTarget.n;
      const float tb = tIn ? mTarget.bIn[m] : 0.0f;
      const float tc = tIn ? mTarget.c[m] : mCur.c[m];
      const float ts = tIn ? mTarget.s[m] : mCur.s[m];
      const float tg = tIn ? mTarget.gOut[m] : 0.0f;
      float fb, fc, fs, fg;
      if (m >= from.n)
      {
         // A mode joining: at its pitch from the start, fading in.
         mCur.c[m] = tc;
         mCur.s[m] = ts;
         mCur.bIn[m] = mCur.gOut[m] = 0.0f;
         fb = 0.0f;
         fc = tc;
         fs = ts;
         fg = 0.0f;
      }
      else
      {
         fb = from.bIn[m];
         fc = from.c[m];
         fs = from.s[m];
         fg = from.gOut[m];
      }
      mCur.bIn[m] += (tb - mCur.bIn[m]) * k;
      // A chord between two points of the circle is inside it, so the glide
      // only ever damps slightly: always stable.
      mCur.c[m] += (tc - mCur.c[m]) * k;
      mCur.s[m] += (ts - mCur.s[m]) * k;
      mCur.gOut[m] += (tg - mCur.gOut[m]) * k;

      curBIn[m] = fb;
      curC[m] = fc;
      curS[m] = fs;
      curGOut[m] = fg;

      const float sb = (mCur.bIn[m] - fb) * invFrames;
      const float sc = (mCur.c[m] - fc) * invFrames;
      const float ss = (mCur.s[m] - fs) * invFrames;
      const float sg = (mCur.gOut[m] - fg) * invFrames;
      stepBIn[m] = sb;
      stepC[m] = sc;
      stepS[m] = ss;
      stepGOut[m] = sg;
      if (sb != 0.0f || sc != 0.0f || ss != 0.0f || sg != 0.0f)
         steady = false;
   }
   mCur.n = n;

   const int padded = (n + 3) & ~3;
   for (int m = n; m < padded; m++)
   {
      curBIn[m] = 0.0f;
      curC[m] = 1.0f;
      curS[m] = 0.0f;
      curGOut[m] = 0.0f;
      stepBIn[m] = 0.0f;
      stepC[m] = 0.0f;
      stepS[m] = 0.0f;
      stepGOut[m] = 0.0f;
   }

   using VoiceSimd::F4;
   const int channels = std::min(in.numChannels, kMaxChannels);

   // Fast stereo path: sample-outer, mode-inner 4-wide SIMD sharing coefficients
   // across L and R, keeping 8 independent mode chains in flight and doing one
   // horizontal reduction per sample.
   if (out.numChannels == 2 && channels == 2)
   {
      const float* xL = in.channels[0];
      const float* xR = in.channels[1];
      float* yL = out.channels[0];
      float* yR = out.channels[1];
      float* reL = mRe[0];
      float* imL = mIm[0];
      float* reR = mRe[1];
      float* imR = mIm[1];

      if (steady)
      {
         for (int idx = 0; idx < numFrames; idx++)
         {
            const F4 vxL(xL[idx]);
            const F4 vxR(xR[idx]);
            F4 accL(0.0f);
            F4 accR(0.0f);

            for (int m = 0; m < padded; m += 4)
            {
               const F4 bIn  = F4::Load(curBIn + m);
               const F4 c    = F4::Load(curC + m);
               const F4 s    = F4::Load(curS + m);
               const F4 gOut = F4::Load(curGOut + m);

               F4 rL = F4::Load(reL + m);
               F4 iL = F4::Load(imL + m);
               const F4 tL = MulAdd(bIn, vxL, rL);
               rL = NegMulAdd(s, iL, c * tL);
               iL = MulAdd(c, iL, s * tL);
               accL = MulAdd(gOut, iL, accL);
               rL.Store(reL + m);
               iL.Store(imL + m);

               F4 rR = F4::Load(reR + m);
               F4 iR = F4::Load(imR + m);
               const F4 tR = MulAdd(bIn, vxR, rR);
               rR = NegMulAdd(s, iR, c * tR);
               iR = MulAdd(c, iR, s * tR);
               accR = MulAdd(gOut, iR, accR);
               rR.Store(reR + m);
               iR.Store(imR + m);
            }

            yL[idx] = DspMath::SoftCeiling(HorizontalSum(accL));
            yR[idx] = DspMath::SoftCeiling(HorizontalSum(accR));
         }
      }
      else
      {
         for (int idx = 0; idx < numFrames; idx++)
         {
            const F4 vxL(xL[idx]);
            const F4 vxR(xR[idx]);
            F4 accL(0.0f);
            F4 accR(0.0f);

            for (int m = 0; m < padded; m += 4)
            {
               const F4 bIn  = F4::Load(curBIn + m)  + F4::Load(stepBIn + m);
               const F4 c    = F4::Load(curC + m)    + F4::Load(stepC + m);
               const F4 s    = F4::Load(curS + m)    + F4::Load(stepS + m);
               const F4 gOut = F4::Load(curGOut + m) + F4::Load(stepGOut + m);
               bIn.Store(curBIn + m);
               c.Store(curC + m);
               s.Store(curS + m);
               gOut.Store(curGOut + m);

               F4 rL = F4::Load(reL + m);
               F4 iL = F4::Load(imL + m);
               const F4 tL = MulAdd(bIn, vxL, rL);
               rL = NegMulAdd(s, iL, c * tL);
               iL = MulAdd(c, iL, s * tL);
               accL = MulAdd(gOut, iL, accL);
               rL.Store(reL + m);
               iL.Store(imL + m);

               F4 rR = F4::Load(reR + m);
               F4 iR = F4::Load(imR + m);
               const F4 tR = MulAdd(bIn, vxR, rR);
               rR = NegMulAdd(s, iR, c * tR);
               iR = MulAdd(c, iR, s * tR);
               accR = MulAdd(gOut, iR, accR);
               rR.Store(reR + m);
               iR.Store(imR + m);
            }

            yL[idx] = DspMath::SoftCeiling(HorizontalSum(accL));
            yR[idx] = DspMath::SoftCeiling(HorizontalSum(accR));
         }
      }
   }
   else
   {
      for (int ch = 0; ch < out.numChannels; ch++)
      {
         const int src = std::min(ch, channels - 1);
         const float* x = in.channels[src];
         float* y = out.channels[ch];
         const int cs = std::min(ch, kMaxChannels - 1);
         float* re = mRe[cs];
         float* im = mIm[cs];

         if (steady)
         {
            for (int idx = 0; idx < numFrames; idx++)
            {
               const F4 vx(x[idx]);
               F4 acc(0.0f);

               for (int m = 0; m < padded; m += 4)
               {
                  const F4 bIn  = F4::Load(curBIn + m);
                  const F4 c    = F4::Load(curC + m);
                  const F4 s    = F4::Load(curS + m);
                  const F4 gOut = F4::Load(curGOut + m);

                  F4 r = F4::Load(re + m);
                  F4 i = F4::Load(im + m);
                  const F4 t = MulAdd(bIn, vx, r);
                  r = NegMulAdd(s, i, c * t);
                  i = MulAdd(c, i, s * t);
                  acc = MulAdd(gOut, i, acc);
                  r.Store(re + m);
                  i.Store(im + m);
               }

               y[idx] = DspMath::SoftCeiling(HorizontalSum(acc));
            }
         }
         else
         {
            alignas(16) float chBIn[kMaxModes], chC[kMaxModes], chS[kMaxModes], chGOut[kMaxModes];
            std::memcpy(chBIn, curBIn, (size_t)padded * sizeof(float));
            std::memcpy(chC, curC, (size_t)padded * sizeof(float));
            std::memcpy(chS, curS, (size_t)padded * sizeof(float));
            std::memcpy(chGOut, curGOut, (size_t)padded * sizeof(float));

            for (int idx = 0; idx < numFrames; idx++)
            {
               const F4 vx(x[idx]);
               F4 acc(0.0f);

               for (int m = 0; m < padded; m += 4)
               {
                  const F4 bIn  = F4::Load(chBIn + m)  + F4::Load(stepBIn + m);
                  const F4 c    = F4::Load(chC + m)    + F4::Load(stepC + m);
                  const F4 s    = F4::Load(chS + m)    + F4::Load(stepS + m);
                  const F4 gOut = F4::Load(chGOut + m) + F4::Load(stepGOut + m);
                  bIn.Store(chBIn + m);
                  c.Store(chC + m);
                  s.Store(chS + m);
                  gOut.Store(chGOut + m);

                  F4 r = F4::Load(re + m);
                  F4 i = F4::Load(im + m);
                  const F4 t = MulAdd(bIn, vx, r);
                  r = NegMulAdd(s, i, c * t);
                  i = MulAdd(c, i, s * t);
                  acc = MulAdd(gOut, i, acc);
                  r.Store(re + m);
                  i.Store(im + m);
               }

               y[idx] = DspMath::SoftCeiling(HorizontalSum(acc));
            }
         }
      }
   }

   // Drop trailing modes that have faded out after the mode count fell.
   while (mCur.n > mTarget.n && mCur.gOut[mCur.n - 1] * mCur.gOut[mCur.n - 1] < 1e-10f)
   {
      mCur.n--;
      for (int c = 0; c < kMaxChannels; c++)
         mRe[c][mCur.n] = mIm[c][mCur.n] = 0.0f;
   }
}
