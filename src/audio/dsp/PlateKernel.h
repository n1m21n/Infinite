#pragma once

// A struck thin plate with large deflections (Foppl-von Karman), for cymbals and gongs.
//
// Rectangular, simply supported, area 1. Deflection w is scaled by sqrt(6(1-nu^2)) / thickness,
// so the two equations carry one constant, kappa (which sets the pitch):
//
//    w_tt + kappa^2 lap^2 w = kappa^2 L(w, F) + force - loss
//    lap^2 F = -L(w, w),      L(a, b) = a_xx b_yy + a_yy b_xx - 2 a_xy b_xy
//
// w is a sum of sine modes and F of cosine modes (zero normal slope of F and of lap F at the
// edges, as in Zheleznov and Bilbao, arXiv 2608.06139, CC BY 3.0). The products are formed on a
// midpoint grid and projected back (pseudospectral). The nonlinear energy is kappa^2 / 4 * |lap F|^2 >= 0, and the force is the
// exact gradient of that discrete energy. Time stepping keeps psi = sqrt(2 V) as its own variable
// (scalar auxiliary variable), which makes each step an explicit rank-one solve with a conserved,
// non-negative discrete energy. A correction along the velocity stops psi drifting from sqrt(2 V).
// The linear part of each mode is stepped exactly.
//
// Plain C++: no allocation, no locks, so it can run on the audio thread.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define PLATE_SSE 1
#elif defined(__ARM_NEON) || defined(_M_ARM64)
#include <arm_neon.h>
#define PLATE_NEON 1
#endif

namespace PlateDsp
{
#if PLATE_SSE
using V4 = __m128;
inline V4 Load(const float* p) { return _mm_loadu_ps(p); }
inline void Store(float* p, V4 v) { _mm_storeu_ps(p, v); }
inline V4 All(float v) { return _mm_set1_ps(v); }
inline V4 Mad(V4 sum, V4 a, V4 b) { return _mm_add_ps(sum, _mm_mul_ps(a, b)); }
#elif PLATE_NEON
using V4 = float32x4_t;
inline V4 Load(const float* p) { return vld1q_f32(p); }
inline void Store(float* p, V4 v) { vst1q_f32(p, v); }
inline V4 All(float v) { return vdupq_n_f32(v); }
inline V4 Mad(V4 sum, V4 a, V4 b) { return vmlaq_f32(sum, a, b); }
#else
struct V4 { float v[4]; };
inline V4 Load(const float* p) { return { { p[0], p[1], p[2], p[3] } }; }
inline void Store(float* p, V4 a) { std::memcpy(p, a.v, sizeof(a.v)); }
inline V4 All(float x) { return { { x, x, x, x } }; }
inline V4 Mad(V4 s, V4 a, V4 b)
{
   for (int i = 0; i < 4; i++)
      s.v[i] += a.v[i] * b.v[i];
   return s;
}
#endif

// out[r][c] = sum over k < n of a[r][k] * b[k][c], for r < rows and c < cols (a multiple of 4).
// The strides are in floats; aStep and bStride can skip every other term.
inline void Mul(float* out, int outStride, const float* a, int aStride, int aStep, const float* b, int bStride, int n, int rows,
                int cols)
{
   int r = 0;
   for (; r + 4 <= rows; r += 4)
   {
      const float* a0 = a + r * aStride;
      int c = 0;
      for (; c + 8 <= cols; c += 8)
      {
         V4 s00 = All(0), s01 = All(0), s10 = All(0), s11 = All(0), s20 = All(0), s21 = All(0), s30 = All(0), s31 = All(0);
         for (int k = 0; k < n; k++)
         {
            const V4 b0 = Load(b + k * bStride + c), b1 = Load(b + k * bStride + c + 4);
            V4 w = All(a0[k * aStep]);
            s00 = Mad(s00, w, b0), s01 = Mad(s01, w, b1);
            w = All(a0[aStride + k * aStep]);
            s10 = Mad(s10, w, b0), s11 = Mad(s11, w, b1);
            w = All(a0[2 * aStride + k * aStep]);
            s20 = Mad(s20, w, b0), s21 = Mad(s21, w, b1);
            w = All(a0[3 * aStride + k * aStep]);
            s30 = Mad(s30, w, b0), s31 = Mad(s31, w, b1);
         }
         float* o = out + r * outStride + c;
         Store(o, s00), Store(o + 4, s01);
         Store(o + outStride, s10), Store(o + outStride + 4, s11);
         Store(o + 2 * outStride, s20), Store(o + 2 * outStride + 4, s21);
         Store(o + 3 * outStride, s30), Store(o + 3 * outStride + 4, s31);
      }
      if (c < cols)
      {
         V4 s0 = All(0), s1 = All(0), s2 = All(0), s3 = All(0);
         for (int k = 0; k < n; k++)
         {
            const V4 b0 = Load(b + k * bStride + c);
            s0 = Mad(s0, All(a0[k * aStep]), b0);
            s1 = Mad(s1, All(a0[aStride + k * aStep]), b0);
            s2 = Mad(s2, All(a0[2 * aStride + k * aStep]), b0);
            s3 = Mad(s3, All(a0[3 * aStride + k * aStep]), b0);
         }
         float* o = out + r * outStride + c;
         Store(o, s0), Store(o + outStride, s1), Store(o + 2 * outStride, s2), Store(o + 3 * outStride, s3);
      }
   }
   for (; r < rows; r++)
      for (int c = 0; c < cols; c += 4)
      {
         V4 s0 = All(0);
         for (int k = 0; k < n; k++)
            s0 = Mad(s0, All(a[r * aStride + k * aStep]), Load(b + k * bStride + c));
         Store(out + r * outStride + c, s0);
      }
}

constexpr int kMaxSide = 24;                             // modes along one side
constexpr int kMaxGrid = 40;                             // grid points along one side
constexpr int kMaxModes = kMaxSide * kMaxSide;
constexpr int kRow = kMaxSide + 4;                       // the stress field has one more shape a side
constexpr int kMaxStress = kRow * kRow;

struct Config
{
   double sampleRate = 48000.0;
   double baseHz = 90.0;       // the lowest mode
   double aspect = 1.37;       // long side / short side
   double topHz = 12000.0;     // no mode above this
   int maxModes = 120;         // the lowest modes, up to this many
   double t60Low = 6.0;        // seconds for a low mode to fall 60 dB
   double t60High = 1.2;       // ...and for a mode at topHz
};

struct Strike
{
   float force = 1.0f;     // how hard: the nonlinearity starts to matter around 1
   float ms = 1.0f;        // contact time
   float x = 0.31f, y = 0.23f; // where, as a fraction of each side
};

// ---- what the Cymbal node's knobs mean (shared with tools/plate, so a fit carries over)

constexpr int kNodeModes = 120; // about a third of one core on a 2.1 GHz x86; see tools/plate
constexpr float kPickLx = 0.57f, kPickLy = 0.64f, kPickRx = 0.71f, kPickRy = 0.38f;

// The strike force a full-velocity hit reaches. Around 1 the plate starts to bend.
inline float MaxForce(float crash) { return 0.2f * std::pow(150.0f, crash); }

// Level matching across `crash`: the plate's peak grows with force, then flattens as it breaks up.
inline float OutputGain(float maxForce) { return 0.7f * std::pow(1.0f + maxForce / 6.0f, 0.6f) / (9.0f * maxForce); }

inline Strike NodeStrike(float position, float hardness, float crash, float velocity)
{
   Strike s;
   s.force = MaxForce(crash) * (0.03f + 0.97f * velocity * velocity);
   s.ms = 4.0f * std::pow(0.04f, hardness) * (1.3f - 0.6f * velocity);
   s.x = 0.5f - 0.42f * position;
   s.y = 0.5f - 0.37f * position;
   return s;
}

// What one step a sample can resolve. A mode above kMaxModeRate of the sample rate, or a hit harder
// than MaxResolvedForce, leaves the plate stuck in a sample-to-sample zigzag: the energy stays in but
// is no longer heard. Both limits come from sweeping pitch and strength (`plate check`), and
// hold for a lowest mode up to kMaxBaseHz.
constexpr double kMaxBaseHz = 600.0;
constexpr double kMaxModeRate = 0.2;
inline double MaxResolvedForce(double baseHz, double sampleRate) { return 2.5 * std::pow(0.01 * sampleRate / baseHz, 1.5); }

constexpr float kRadiationCorner = 2.5f; // the air roll-off's corner, in lowest-mode frequencies

inline float NodeT60High(float decay, float damp) { return decay * 0.7f * std::pow(0.05f, damp); }

// How a disc sends its motion into the air: far less of the low modes than of the high ones.
// Two one-pole high-passes at a corner that follows the plate's pitch.
struct Radiation
{
   float a = 0.0f, x1 = 0.0f, y1 = 0.0f, y2 = 0.0f;
   void Tune(double cornerHz, double sampleRate) { a = (float)std::exp(-6.283185307179586 * std::min(cornerHz, 0.4 * sampleRate) / sampleRate); }
   void Reset() { x1 = y1 = y2 = 0.0f; }
   float Process(float x)
   {
      const float one = a * (y1 + x - x1);
      const float two = a * (y2 + one - y1);
      x1 = x;
      y1 = std::fabs(one) < 1e-20f ? 0.0f : one;
      y2 = std::fabs(two) < 1e-20f ? 0.0f : two;
      return y2;
   }
};

class Plate
{
   using Grid = float[kMaxGrid][kMaxGrid];

public:
   // Builds the tables. Not for the audio thread.
   void Setup(const Config& c)
   {
      mCfg = c;
      const double a = std::sqrt(std::max(1.0, c.aspect)), b = 1.0 / a;
      const double pi = 3.14159265358979323846;
      mA = a;
      mB = b;
      // The lowest maxModes eigenvalues (all of them if fewer).
      double limit = sq(kMaxSide * pi / a) + sq(kMaxSide * pi / b);
      const int want = std::max(1, std::min(c.maxModes, kMaxModes));
      auto count = [&](double lim)
      {
         int n = 0;
         for (int i = 1; i <= kMaxSide; i++)
            for (int j = 1; j <= kMaxSide; j++)
               n += sq(i * pi / a) + sq(j * pi / b) <= lim;
         return n;
      };
      if (count(limit) > want)
      {
         double lo = sq(pi / a) + sq(pi / b), hi = limit;
         for (int it = 0; it < 60; it++)
         {
            const double mid = 0.5 * (lo + hi);
            (count(mid) > want ? hi : lo) = mid;
         }
         limit = lo;
      }
      mLimit = limit;
      mMx = mMy = 1;
      mModes = 0;
      for (int i = 1; i <= kMaxSide; i++)
         for (int j = 1; j <= kMaxSide; j++)
            if (sq(i * pi / a) + sq(j * pi / b) <= limit)
            {
               mMx = std::max(mMx, i);
               mMy = std::max(mMy, j);
               mModes++;
            }
      // Three sine factors: a midpoint grid of more than 1.5 M points integrates them exactly.
      mNx = std::min(kMaxGrid, (mMx * 3 / 2 + 2 + 3) & ~3);
      mNy = std::min(kMaxGrid, (mMy * 3 / 2 + 2 + 3) & ~3);
      mStride = (mMy + 3) & ~3;

      // Both ways round: [mode][point] and [point][mode]. Unused modes of a side are zero.
      mFStride = (mMy + 1 + 3) & ~3;
      for (int m = 0; m < kRow; m++)
         for (int i = 0; i < kMaxGrid; i++)
         {
            const bool liveX = m < mMx && i < mNx, liveY = m < mMy && i < mNy;
            const double kx = (m + 1) * pi / a, ky = (m + 1) * pi / b;
            const double x = (i + 0.5) / mNx * a, y = (i + 0.5) / mNy * b;
            mSx[m][i] = mSxT[i][m] = liveX ? (float)(std::sqrt(2.0 / a) * std::sin(kx * x)) : 0.0f;
            mCx[m][i] = mCxT[i][m] = liveX ? (float)(std::sqrt(2.0 / a) * kx * std::cos(kx * x)) : 0.0f;
            mSy[m][i] = mSyT[i][m] = liveY ? (float)(std::sqrt(2.0 / b) * std::sin(ky * y)) : 0.0f;
            mCy[m][i] = mCyT[i][m] = liveY ? (float)(std::sqrt(2.0 / b) * ky * std::cos(ky * y)) : 0.0f;
            const double norm = m == 0 ? std::sqrt(0.5) : 1.0;
            const double fx = m <= mMx && i < mNx ? std::sqrt(2.0 / a) * norm * std::cos(m * pi / a * x) : 0.0;
            const double fy = m <= mMy && i < mNy ? std::sqrt(2.0 / b) * norm * std::cos(m * pi / b * y) : 0.0;
            mFx[m][i] = mFxT[i][m] = (float)fx;
            mFy[m][i] = mFyT[i][m] = (float)fy;
         }
      for (int m = 0; m <= mMx; m++)
         for (int n = 0; n < mFStride; n++)
         {
            const double lam = sq(m * pi / a) + sq(n * pi / b);
            mInvStress[m * mFStride + n] = n <= mMy && (m || n) ? (float)(1.0 / (lam * lam)) : 0.0f;
         }
      for (int m = 0; m < mMx; m++)
         for (int n = 0; n < mStride; n++)
         {
            const int id = m * mStride + n;
            const double lx = sq((m + 1) * pi / a), ly = sq((n + 1) * pi / b), lam = lx + ly;
            mLx[id] = (float)lx;
            mLy[id] = (float)ly;
            mInside[id] = n < mMy && lam <= mLimit;
         }
      Tune(c.baseHz, c.t60Low, c.t60High);
      Reset();
   }

   // Pitch and decay. Cheap enough for the audio thread, also while the plate rings.
   void Tune(double baseHz, double t60Low, double t60High)
   {
      const double pi = 3.14159265358979323846;
      mCfg.baseHz = baseHz;
      mCfg.t60Low = t60Low;
      mCfg.t60High = t60High;
      mKappa = 2.0 * pi * baseHz / (sq(pi / mA) + sq(pi / mB));
      const double top = std::min(mCfg.topHz, 0.45 * mCfg.sampleRate);
      const double k = 1.0 / mCfg.sampleRate;
      const double sLow = 6.9078 / std::max(0.02, t60Low), sHigh = 6.9078 / std::max(0.02, t60High);
      for (int i = 0; i < mMx * mStride; i++)
      {
         const double w = mKappa * (double)(mLx[i] + mLy[i]);
         const bool on = mInside[i] && w <= 2.0 * pi * std::min(top, kMaxModeRate * mCfg.sampleRate);
         const double sig = sLow + (sHigh - sLow) * std::min(1.0, w / (2.0 * pi * top));
         const double r = on ? std::exp(-sig * k) : 0.0;
         const double wd = std::sqrt(std::max(0.0, w * w - sig * sig));
         mOn[i] = on ? 1.0f : 0.0f;
         mA1[i] = on ? (float)(2.0 * r * std::cos(wd * k)) : 0.0f;
         mA2[i] = (float)(r * r);
         mStep[i] = (float)(k * k * 0.5 * (1.0 + r * r));
         if (!on)
            mQ[i] = mQPrev[i] = mStrikeShape[i] = 0.0f;
      }
      mK = k;
   }

   void Reset()
   {
      std::memset(mQ, 0, sizeof(mQ));
      std::memset(mQPrev, 0, sizeof(mQPrev));
      mPsi = 0.0;
      mDrift = 0.0;
      mStrikeLeft = 0;
      mStrikePos = 0;
      mQuiet = true;
      mSinceLook = 0;
   }

   // Nothing left ringing: Step costs nothing until the next hit.
   bool Quiet() const { return mQuiet; }

   void Hit(const Strike& s)
   {
      const double pi = 3.14159265358979323846;
      mQuiet = false;
      mStrikeLen = std::max(2, (int)(s.ms * 0.001 * mCfg.sampleRate));
      mStrikeLeft = mStrikeLen;
      mStrikePos = 0;
      // Scaled by the pitch, so the same force bends and breaks a high plate as much as a low one.
      const double w11 = 2.0 * pi * mCfg.baseHz;
      mStrikeForce = (float)(std::min((double)s.force, MaxResolvedForce(mCfg.baseHz, mCfg.sampleRate)) * w11 * w11 * kForceScale * (0.001 * mCfg.sampleRate) / (0.5 * mStrikeLen));
      Shape(mStrikeShape, s.x, s.y);
   }

   // Where the output is heard. Two of these give stereo.
   void Pickup(float* shape, float x, float y) const { Shape(shape, x, y); }

   // One sample: returns the surface velocity at each pickup.
   void Step(const float* pickL, const float* pickR, float& left, float& right)
   {
      left = right = 0.0f;
      if (mQuiet)
         return;
      const int total = mMx * mStride;
      const bool linear = mLinear;
      double v2 = 0.0;
      if (!linear)
         v2 = Gradient(); // fills mG with dV/dq, returns 2 V

      const double root = std::sqrt(v2 + 1e-12);
      // g = grad V / sqrt(2V), plus a push along the signs of the velocity that brings psi back to
      // sqrt(2V).
      double sum = 0.0;
      for (int i = 0; i < total; i++)
         sum += std::fabs((double)mQ[i] - mQPrev[i]);
      const double gain = linear ? 0.0 : 1.0 / root;
      const double fix = (!linear && sum > 1e-12) ? kDriftRate * mK * (root - mPsi) / sum : 0.0;
      mDrift = linear ? 0.0 : (mPsi - root) / (root + 1e-9);

      float force = 0.0f;
      if (mStrikeLeft > 0)
      {
         force = mStrikeForce * 0.5f * (1.0f - (float)std::cos(2.0 * 3.14159265358979323846 * (mStrikePos + 0.5) / mStrikeLen));
         mStrikePos++;
         mStrikeLeft--;
      }

      double gr = 0.0, gq = 0.0, gg = 0.0;
      for (int i = 0; i < total; i++)
      {
         const float v = mQ[i] - mQPrev[i];
         const float g = (float)(mG[i] * gain + (v > 0.0f ? fix : v < 0.0f ? -fix : 0.0)) * mOn[i];
         mG[i] = g;
         const float r = mA1[i] * mQ[i] - mA2[i] * mQPrev[i] + mStep[i] * force * mStrikeShape[i];
         mNext[i] = r;
         gr += (double)g * r;
         gq += (double)g * mQPrev[i];
         gg += (double)mStep[i] * g * g;
      }
      const double held = mPsi - 0.25 * gq;
      const double beta = (gr - gg * held) / (1.0 + 0.25 * gg);
      const float push = (float)(held + 0.25 * beta); // (psi_new + psi_old) / 2
      float l = 0.0f, r = 0.0f;
      for (int i = 0; i < total; i++)
      {
         const float next = mNext[i] - mStep[i] * mG[i] * push;
         const float vel = next - mQPrev[i];
         l += vel * pickL[i];
         r += vel * pickR[i];
         mQPrev[i] = mQ[i];
         mQ[i] = next;
      }
      mPsi = 2.0 * push - mPsi;
      const float scale = (float)(0.5 / (mK * 2.0 * 3.14159265358979323846 * mCfg.baseHz));
      left = l * scale;
      right = r * scale;
      // Once it has rung down (about -120 dB), stop, which also keeps denormals out.
      if (++mSinceLook >= 512)
      {
         mSinceLook = 0;
         float most = 0.0f;
         for (int i = 0; i < total; i++)
            most = std::max(most, std::fabs(mQ[i]) + std::fabs(mQ[i] - mQPrev[i]) * 100.0f);
         if (mStrikeLeft == 0 && most < 1e-7f)
            Reset();
      }
   }

   // Discrete energy of the lossless scheme (times k^2). Constant after the strike when t60 is huge.
   double Energy() const
   {
      double e = mK * mK * mPsi * mPsi;
      for (int i = 0; i < mMx * mStride; i++)
      {
         if (mOn[i] == 0.0f)
            continue;
         const double d = mQ[i] - mQPrev[i];
         e += d * d + (2.0 - mA1[i]) * (double)mQ[i] * mQPrev[i];
      }
      return e;
   }

   void SetLinear(bool on) { mLinear = on; }
   double Drift() const { return mDrift; }
   int Modes() const { return mModes; }
   int SideX() const { return mMx; }
   int SideY() const { return mMy; }
   int GridX() const { return mNx; }
   int GridY() const { return mNy; }
   double HighestHz() const
   {
      double hi = 0.0;
      for (int i = 0; i < mMx * mStride; i++)
         if (mOn[i] != 0.0f)
            hi = std::max(hi, mKappa * (double)(mLx[i] + mLy[i]) / 6.283185307179586);
      return hi;
   }

private:
   static double sq(double v) { return v * v; }
   static constexpr double kForceScale = 1.0;
   static constexpr double kDriftRate = 1000.0; // per second

   void Shape(float* out, float x, float y) const
   {
      const double pi = 3.14159265358979323846;
      for (int m = 0; m < mMx; m++)
         for (int n = 0; n < mStride; n++)
         {
            const int id = m * mStride + n;
            out[id] = mOn[id] != 0.0f ? (float)(2.0 * std::sin((m + 1) * pi * x) * std::sin((n + 1) * pi * y)) : 0.0f;
         }
   }

   // The sine and cosine shapes are even or odd about the middle of a side, turn and turn about,
   // so each pass works on half the points and mirrors the rest. Grids are stored [y][x].

   // grid[j][i] = sum_m sum_n coef[m][n] * X_m(x_i) * Y_n(y_j)
   void ToGrid(const float* coef, const float (*xT)[kRow], const float (*yT)[kRow], bool cosine, Grid grid, int mx, int my,
               int stride)
   {
      const int hx = mNx / 2, hy = mNy / 2;
      const float sign = cosine ? -1.0f : 1.0f;
      float even[kMaxGrid / 2][kRow], odd[kMaxGrid / 2][kRow], tr[kRow][kMaxGrid];
      Mul(even[0], kRow, xT[0], kRow, 2, coef, 2 * stride, (mx + 1) / 2, hx, stride);
      Mul(odd[0], kRow, xT[0] + 1, kRow, 2, coef + stride, 2 * stride, mx / 2, hx, stride);
      for (int i = 0; i < hx; i++)
         for (int n = 0; n < stride; n++)
         {
            tr[n][i] = even[i][n] + odd[i][n];
            tr[n][mNx - 1 - i] = sign * (even[i][n] - odd[i][n]);
         }
      float ev[kMaxGrid / 2][kMaxGrid], od[kMaxGrid / 2][kMaxGrid];
      Mul(ev[0], kMaxGrid, yT[0], kRow, 2, tr[0], 2 * kMaxGrid, (my + 1) / 2, hy, mNx);
      Mul(od[0], kMaxGrid, yT[0] + 1, kRow, 2, tr[1], 2 * kMaxGrid, my / 2, hy, mNx);
      for (int j = 0; j < hy; j++)
         for (int i = 0; i < mNx; i++)
         {
            grid[j][i] = ev[j][i] + od[j][i];
            grid[mNy - 1 - j][i] = sign * (ev[j][i] - od[j][i]);
         }
   }

   // coef[m][n] = sum_i sum_j grid[j][i] * X_m(x_i) * Y_n(y_j)   (the transpose of ToGrid)
   void FromGrid(const Grid grid, const float (*x)[kMaxGrid], const float (*y)[kMaxGrid], bool cosine, float* coef, int mx, int my,
                 int stride)
   {
      const int hx = mNx / 2, hy = mNy / 2;
      const float sign = cosine ? -1.0f : 1.0f;
      float sum[kMaxGrid / 2][kMaxGrid], dif[kMaxGrid / 2][kMaxGrid], r[kRow][kMaxGrid];
      for (int j = 0; j < hy; j++)
         for (int i = 0; i < mNx; i++)
         {
            const float a = grid[j][i], b = sign * grid[mNy - 1 - j][i];
            sum[j][i] = a + b;
            dif[j][i] = a - b;
         }
      for (int n = my; n < stride; n++)
         std::memset(r[n], 0, sizeof(float) * mNx);
      Mul(r[0], 2 * kMaxGrid, y[0], 2 * kMaxGrid, 1, sum[0], kMaxGrid, hy, (my + 1) / 2, mNx);
      Mul(r[1], 2 * kMaxGrid, y[1], 2 * kMaxGrid, 1, dif[0], kMaxGrid, hy, my / 2, mNx);
      float sum2[kMaxGrid / 2][kRow], dif2[kMaxGrid / 2][kRow];
      for (int i = 0; i < hx; i++)
         for (int n = 0; n < stride; n++)
         {
            const float a = r[n][i], b = sign * r[n][mNx - 1 - i];
            sum2[i][n] = a + b;
            dif2[i][n] = a - b;
         }
      Mul(coef, 2 * stride, x[0], 2 * kMaxGrid, 1, sum2[0], kRow, hx, (mx + 1) / 2, stride);
      Mul(coef + stride, 2 * stride, x[1], 2 * kMaxGrid, 1, dif2[0], kRow, hx, mx / 2, stride);
   }

   double Gradient()
   {
      const int total = mMx * mStride, stress = (mMx + 1) * mFStride;
      const float weight = (float)(1.0 / (mNx * mNy)); // area 1
      auto to = [&](const float* c, const float (*xT)[kRow], const float (*yT)[kRow], bool cosine, Grid g)
      { ToGrid(c, xT, yT, cosine, g, mMx, mMy, mStride); };
      auto from = [&](const Grid g, const float (*x)[kMaxGrid], const float (*y)[kMaxGrid], bool cosine)
      { FromGrid(g, x, y, cosine, mTmp, mMx, mMy, mStride); };

      for (int i = 0; i < total; i++)
         mTmp[i] = -mQ[i] * mLx[i];
      to(mTmp, mSxT, mSyT, false, mWxx);
      for (int i = 0; i < total; i++)
         mTmp[i] = -mQ[i] * mLy[i];
      to(mTmp, mSxT, mSyT, false, mWyy);
      to(mQ, mCxT, mCyT, true, mWxy);

      for (int i = 0; i < mNy; i++)
         for (int j = 0; j < mNx; j++)
            mH[i][j] = 2.0f * (mWxx[i][j] * mWyy[i][j] - mWxy[i][j] * mWxy[i][j]) * weight;
      FromGrid(mH, mFx, mFy, false, mF, mMx + 1, mMy + 1, mFStride); // L(w, w) in the stress shapes
      double energy = 0.0;
      const float k2 = (float)(mKappa * mKappa);
      for (int i = 0; i < stress; i++)
      {
         const float p = -mF[i] * mInvStress[i]; // F
         energy += -(double)p * mF[i];
         mF[i] = p;
      }
      ToGrid(mF, mFxT, mFyT, false, mH, mMx + 1, mMy + 1, mFStride);
      for (int i = 0; i < mNy; i++)
         for (int j = 0; j < mNx; j++)
         {
            const float f = mH[i][j] * weight * -k2;
            mWxx[i][j] *= f;
            mWyy[i][j] *= f;
            mWxy[i][j] *= -2.0f * f;
         }
      from(mWxx, mSx, mSy, false);
      for (int i = 0; i < total; i++)
         mG[i] = -mTmp[i] * mLy[i];
      from(mWyy, mSx, mSy, false);
      for (int i = 0; i < total; i++)
         mG[i] -= mTmp[i] * mLx[i];
      from(mWxy, mCx, mCy, true);
      for (int i = 0; i < total; i++)
         mG[i] += mTmp[i];
      return 0.5 * mKappa * mKappa * energy; // 2 V
   }

   Config mCfg;
   double mA = 1.0, mB = 1.0, mKappa = 1.0, mK = 1.0 / 48000.0, mPsi = 0.0, mDrift = 0.0;
   int mMx = 1, mMy = 1, mNx = 4, mNy = 4, mStride = 4, mFStride = 4, mModes = 0;
   bool mLinear = false, mQuiet = true;
   bool mInside[kMaxModes] = {};
   double mLimit = 0.0;
   int mSinceLook = 0;
   int mStrikeLeft = 0, mStrikePos = 0, mStrikeLen = 2;
   float mStrikeForce = 0.0f;

   float mQ[kMaxModes] = {}, mQPrev[kMaxModes] = {}, mNext[kMaxModes] = {}, mG[kMaxModes] = {}, mTmp[kMaxModes] = {};
   float mStrikeShape[kMaxModes] = {};
   float mOn[kMaxModes] = {}, mA1[kMaxModes] = {}, mA2[kMaxModes] = {}, mStep[kMaxModes] = {};
   float mLx[kMaxModes] = {}, mLy[kMaxModes] = {};
   float mF[kMaxStress] = {}, mInvStress[kMaxStress] = {};
   float mSx[kRow][kMaxGrid] = {}, mCx[kRow][kMaxGrid] = {}, mFx[kRow][kMaxGrid] = {};
   float mSy[kRow][kMaxGrid] = {}, mCy[kRow][kMaxGrid] = {}, mFy[kRow][kMaxGrid] = {};
   float mSxT[kMaxGrid][kRow] = {}, mCxT[kMaxGrid][kRow] = {}, mFxT[kMaxGrid][kRow] = {};
   float mSyT[kMaxGrid][kRow] = {}, mCyT[kMaxGrid][kRow] = {}, mFyT[kMaxGrid][kRow] = {};
   Grid mWxx = {}, mWyy = {}, mWxy = {}, mH = {};
};
} // namespace PlateDsp
