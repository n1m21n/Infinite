#pragma once

// A struck round plate with a shallow dome and a free rim, for cymbals and gongs.
//
// Marguerre's form of the von Karman equations (the textbook shallow-shell equations) on the unit
// disc, with the deflection w and the dome height z = mu (1 - r^2) both in thicknesses:
//
//    w_tt + kappa^2 lap^2 w = kappa^2 c L(w + z, F) + force - loss,   c = 12 (1 - nu^2)
//    lap^2 F = -L(w / 2 + z, w),   L(a, b) = a_rr D(b) + b_rr D(a) - 2 (a_t / r)_r (b_t / r)_r,
//    D(a) = a_r / r + a_tt / r^2
//
// w is a sum of the shell's own modes (built from the free plate's Bessel modes), F of the clamped
// plate's modes. With eta_k = <F shape k, L(w / 2 + z, w)> / zeta_k^2 the stretching energy is
// kappa^2 c / 2 * sum eta_k^2, eta_k = b_k.q + N_k(q), N_k quadratic. b_k.q is the dome's linear
// stiffness, which goes into the mode frequencies and is stepped exactly; the rest is stepped
// explicitly. The dome makes the ring-shaped modes climb and adds a quadratic coupling, which a
// flat plate does not have.
//
// Setup allocates and is not for the audio thread; Tune, Hit and Step do not allocate.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define DOME_SSE 1
#elif defined(__ARM_NEON) || defined(_M_ARM64)
#include <arm_neon.h>
#define DOME_NEON 1
#endif

namespace DomeDsp
{
// Four floats at once.
#if DOME_SSE
using V4 = __m128;
inline V4 Load(const float* p) { return _mm_loadu_ps(p); }
inline void Store(float* p, V4 v) { _mm_storeu_ps(p, v); }
inline V4 All(float v) { return _mm_set1_ps(v); }
inline V4 Mad(V4 sum, V4 a, V4 b) { return _mm_add_ps(sum, _mm_mul_ps(a, b)); }
#elif DOME_NEON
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

constexpr int kMaxModes = 160; // mode numbers fit a byte
constexpr int kRadial = 4; // stress shapes per angular order, one vector
constexpr int kMaxGroups = 128; // two per angular order of the stress: cosine, sine
constexpr double kPi = 3.14159265358979323846;
constexpr double kNu = 0.33;

// ---- Bessel functions (std::cyl_bessel_* is not in every standard library)

// J_0 .. J_top at x, by downward recurrence.
inline void BesselJ(double x, int top, double* out)
{
   const int start = 2 * ((std::max(top, (int)x) + 24) / 2);
   double above = 0.0, here = 1e-280, sum = 0.0;
   for (int n = start; n >= 1; n--)
   {
      const double below = 2.0 * n / x * here - above;
      above = here;
      here = below;
      if (n - 1 <= top)
         out[n - 1] = here;
      if ((n - 1) % 2 == 0)
         sum += (n - 1 == 0 ? 1.0 : 2.0) * here;
      if (std::fabs(here) > 1e250)
      {
         here *= 1e-250, above *= 1e-250, sum *= 1e-250;
         for (int m = n - 1; m <= top; m++)
            out[m] *= 1e-250;
      }
   }
   for (int n = 0; n <= top; n++)
      out[n] /= sum;
}

inline double BesselI(int n, double x)
{
   double term = 1.0;
   for (int k = 1; k <= n; k++)
      term *= 0.5 * x / k;
   double sum = term;
   for (int k = 1; k < 400; k++)
   {
      term *= 0.25 * x * x / (k * (double)(n + k));
      sum += term;
      if (term < sum * 1e-17)
         break;
   }
   return sum;
}

// J_n(x) or I_n(x) and its first three derivatives in x, from the neighbouring orders.
inline void Bessel(int n, double x, bool modified, double* d)
{
   double j[128];
   if (!modified)
      BesselJ(x, n + 3, j);
   double g[7]; // orders n - 3 .. n + 3
   for (int i = 0; i < 7; i++)
   {
      const int m = n - 3 + i, a = m < 0 ? -m : m;
      g[i] = modified ? BesselI(a, x) : ((m < 0 && (a & 1)) ? -j[a] : j[a]);
   }
   d[0] = g[3];
   const double s = modified ? 1.0 : -1.0; // C_n' = (C_{n-1} +- C_{n+1}) / 2
   for (int order = 1; order <= 3; order++)
   {
      double h[7] = {};
      for (int i = order; i < 7 - order; i++)
         h[i] = 0.5 * (g[i - 1] + s * g[i + 1]);
      std::memcpy(g, h, sizeof(g));
      d[order] = g[3];
   }
}

template<class F>
std::vector<double> Roots(F f, double lo, double hi)
{
   std::vector<double> out;
   const double step = 0.05;
   double a = lo, fa = f(a);
   for (double b = lo + step; b < hi; b += step)
   {
      const double fb = f(b);
      if ((fa < 0.0) != (fb < 0.0))
      {
         double x0 = a, x1 = b, f0 = fa;
         for (int i = 0; i < 50; i++)
         {
            const double m = 0.5 * (x0 + x1), fm = f(m);
            if ((f0 < 0.0) != (fm < 0.0))
               x1 = m;
            else
               x0 = m, f0 = fm;
         }
         out.push_back(0.5 * (x0 + x1));
      }
      a = b, fa = fb;
   }
   return out;
}

// Free rim: bending moment and Kirchhoff shear at r = 1 of J_n(l r) or I_n(l r).
inline void FreeRim(int n, double l, bool modified, double& moment, double& shear)
{
   double d[4];
   Bessel(n, l, modified, d);
   const double r0 = d[0], r1 = d[1] * l, r2 = d[2] * l * l, r3 = d[3] * l * l * l, nn = (double)n * n;
   moment = r2 + kNu * (r1 - nn * r0);
   shear = r3 + r2 - r1 - nn * r1 + 2.0 * nn * r0 - (1.0 - kNu) * nn * (r1 - r0);
}

struct Radial
{
   double lambda = 0.0, mix = 0.0, norm = 1.0; // R(r) = (J_n(lambda r) + mix I_n(lambda r)) / norm
};

// R, R', R'' at r.
inline void Eval(int n, const Radial& m, double r, double* out)
{
   double j[4], i[4];
   Bessel(n, m.lambda * r, false, j);
   Bessel(n, m.lambda * r, true, i);
   double scale = 1.0 / m.norm;
   for (int d = 0; d < 3; d++)
   {
      out[d] = (j[d] + m.mix * i[d]) * scale;
      scale *= m.lambda;
   }
}

// The hardest hit one step a sample carries without blowing up, from sweeping pitch, rate and dome
// (`plate dome-check`): about 11 at 100 Hz and 48 kHz, falling steeply with pitch.
inline double MaxStableForce(double baseHz, double sampleRate) { return 11.0 * std::pow(sampleRate / (baseHz * 480.0), 2.5); }

// ---- what the Cymbal node's knobs mean (shared with tools/plate, so a fit carries over)
constexpr int kNodeModes = 80;
constexpr double kNodePrune = 0.02;
constexpr double kNodeDomeMost = 20.0;   // the dome knob's top, in thicknesses
constexpr double kMaxBaseHz = 600.0;
constexpr float kAirCorner = 1.3f;        // the air roll-off's corner, in lowest-mode frequencies
constexpr float kPickLr = 0.82f, kPickLa = 1.0f, kPickRr = 0.65f, kPickRa = 2.6f;
constexpr float kStrikeAngle = 0.3f;
// The node's level. A hard stick peaks several times higher than a soft mallet, so the level gives
// way with hardness to keep the hardest hits under the output's ceiling.
inline float NodeLevel(float hardness) { return 9.0f / (1.0f + 2.5f * hardness * hardness); }
inline float StrikeRadius(float position) { return 0.12f + 0.83f * position; }

struct Strike
{
   float force = 1.0f; // how hard
   float ms = 1.0f;    // contact time
};

// The strike force a full-velocity hit reaches. Around 1 the plate starts to bend.
inline float MaxForce(float crash) { return 0.2f * std::pow(150.0f, crash); }

// Level matching across `crash`: the plate's peak grows with force, then flattens as it breaks up.
inline float OutputGain(float maxForce) { return 0.7f * std::pow(1.0f + maxForce / 6.0f, 0.6f) / (9.0f * maxForce); }

inline Strike NodeStrike(float hardness, float crash, float velocity)
{
   Strike s;
   s.force = MaxForce(crash) * (0.03f + 0.97f * velocity * velocity);
   s.ms = 4.0f * std::pow(0.04f, hardness) * (1.3f - 0.6f * velocity);
   return s;
}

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

// A mode above this share of the sample rate is not stepped.
constexpr double kMaxModeRate = 0.2;

struct Config
{
   double sampleRate = 48000.0;
   double dome = 4.0;  // the dome's height, in thicknesses
   int modes = 100;    // the lowest shell modes, up to kMaxModes
   double prune = 0.0; // drop couplings smaller than this share of the largest
};

// The tables for one dome: shell modes, stress shapes and their couplings. Built off the audio
// thread, then only read.
struct Shell
{
   static constexpr int kQuad = 72;    // radial quadrature points
   static constexpr int kTable = 96;   // radial points for strike and pickup shapes
   static constexpr int kAngles = 128; // enough to integrate the angular products exactly

   // Two radial shapes, A of angular order a and B of order b <= a, each with its cosine and sine
   // mode (`modes` where it has none). Their products reach only the stress orders a + b and a - b.
   struct Quad
   {
      uint8_t ac, as, bc, bs;
   };

   // A run of quads with the same two stress orders, so their sums stay in registers.
   struct Block
   {
      uint8_t sum, dif; // the stress group of the cosine; the sine's follows it
      uint16_t count;
   };

   int modes = 0, groups = 0;
   double lambda2[kMaxModes] = {}; // mode frequency over kappa
   int order[kMaxModes] = {}, sine[kMaxModes] = {};
   std::vector<float> table;   // [mode][kTable] radial shape
   struct Lin { uint8_t group, mode; };
   std::vector<Lin> lin;
   std::vector<float> linear;  // b, kRadial values per entry of lin
   std::vector<Quad> quads;
   std::vector<Block> blocks;
   std::vector<float> h;       // per quad: kRadial values to order a + b, then to a - b
   size_t Couplings() const { return quads.size(); }

   void Build(const Config& c)
   {
      // Gauss-Legendre points on [0, 1].
      double r[kQuad], wr[kQuad];
      for (int i = 0; i < kQuad; i++)
      {
         double x = std::cos(kPi * (i + 0.75) / (kQuad + 0.5)), dp = 0.0;
         for (int it = 0; it < 60; it++)
         {
            double p0 = 1.0, p1 = x;
            for (int n = 2; n <= kQuad; n++)
            {
               const double p2 = ((2 * n - 1) * x * p1 - (n - 1) * p0) / n;
               p0 = p1, p1 = p2;
            }
            dp = kQuad * (x * p1 - p0) / (x * x - 1.0);
            const double dx = p1 / dp;
            x -= dx;
            if (std::fabs(dx) < 1e-15)
               break;
         }
         r[i] = 0.5 * (x + 1.0);
         wr[i] = 0.5 * 2.0 / ((1.0 - x * x) * dp * dp) * r[i]; // measure r dr
      }

      struct Shape
      {
         int n, sine;
         double om2;
         std::vector<double> v, d2, dd, tw; // R, R'', R'/r - n^2 R/r^2, (R/r)', at the points
         std::vector<double> at;            // R at the table points
      };
      const double stiff = 12.0 * (1.0 - kNu * kNu);
      // The plate modes the shell modes are made of, and stress shapes enough for its stiffness.
      const double lmax = 5.0 + std::sqrt((double)c.modes) * 2.0, zmax = lmax + 30.0;
      std::vector<Shape> shapes;
      std::vector<std::vector<Radial>> clamped;
      auto normalise = [&](int n, Radial& m)
      {
         double sum = 0.0;
         for (int i = 0; i < kQuad; i++)
         {
            double v[3];
            Eval(n, m, r[i], v);
            sum += wr[i] * v[0] * v[0];
         }
         m.norm = std::sqrt(sum * (n == 0 ? 2.0 * kPi : kPi));
      };
      auto stress = [&](int n, int atLeast)
      {
         auto det = [n](double z)
         {
            double j[4], i[4];
            Bessel(n, z, false, j);
            Bessel(n, z, true, i);
            return (j[0] * i[1] - j[1] * i[0]) / i[0];
         };
         std::vector<Radial> out;
         for (double z : Roots(det, std::max(0.5, (double)n), std::max(zmax, n + 3.0 * atLeast + 12.0)))
         {
            double j[4], i[4];
            Bessel(n, z, false, j);
            Bessel(n, z, true, i);
            Radial m { z, -j[0] / i[0], 1.0 };
            normalise(n, m);
            out.push_back(m);
         }
         return out;
      };

      int nmax = 0;
      for (int n = 0; n < 48; n++)
      {
         auto det = [n](double l)
         {
            double mj, vj, mi, vi;
            FreeRim(n, l, false, mj, vj);
            FreeRim(n, l, true, mi, vi);
            return (mj * vi - mi * vj) / BesselI(n, l);
         };
         const std::vector<double> ls = Roots(det, std::max(1.5, (double)n * 0.9), lmax);
         if (ls.empty())
         {
            if (n > 3)
               break;
            continue;
         }
         nmax = n;
         std::vector<Radial> plate;
         for (double l : ls)
         {
            double mj, vj, mi, vi;
            FreeRim(n, l, false, mj, vj);
            FreeRim(n, l, true, mi, vi);
            Radial m { l, -mj / mi, 1.0 };
            normalise(n, m);
            plate.push_back(m);
         }
         const std::vector<Radial> st = stress(n, kRadial);
         const int size = (int)plate.size(), ns = (int)st.size();
         // Plate modes at the points.
         std::vector<double> pv((size_t)size * kQuad * 3);
         for (int m = 0; m < size; m++)
            for (int i = 0; i < kQuad; i++)
               Eval(n, plate[m], r[i], &pv[((size_t)m * kQuad + i) * 3]);
         // b = <F shape, L(z, plate mode)> / zeta^2 = -2 mu <F shape, lap mode> / zeta^2.
         std::vector<double> b((size_t)ns * size);
         for (int k = 0; k < ns; k++)
            for (int i = 0; i < kQuad; i++)
            {
               double s[3];
               Eval(n, st[k], r[i], s);
               for (int m = 0; m < size; m++)
               {
                  const double* v = &pv[((size_t)m * kQuad + i) * 3];
                  const double lap = v[2] + v[1] / r[i] - (double)n * n * v[0] / (r[i] * r[i]);
                  b[(size_t)k * size + m] += -2.0 * c.dome * wr[i] * s[0] * lap * (n == 0 ? 2.0 * kPi : kPi) / (st[k].lambda * st[k].lambda);
               }
            }
         // The shell's modes of this order: eigenvectors of lambda^4 + c b^T b (Jacobi rotations).
         std::vector<double> a((size_t)size * size, 0.0), vec((size_t)size * size, 0.0);
         for (int i = 0; i < size; i++)
         {
            vec[(size_t)i * size + i] = 1.0;
            for (int j = 0; j < size; j++)
            {
               double sum = i == j ? std::pow(plate[i].lambda, 4) : 0.0;
               for (int k = 0; k < ns; k++)
                  sum += stiff * b[(size_t)k * size + i] * b[(size_t)k * size + j];
               a[(size_t)i * size + j] = sum;
            }
         }
         for (int sweep = 0; sweep < 30; sweep++)
            for (int p = 0; p < size; p++)
               for (int q = p + 1; q < size; q++)
               {
                  const double apq = a[(size_t)p * size + q];
                  if (std::fabs(apq) < 1e-9)
                     continue;
                  const double th = 0.5 * std::atan2(2.0 * apq, a[(size_t)q * size + q] - a[(size_t)p * size + p]);
                  const double co = std::cos(th), si = std::sin(th);
                  for (int k = 0; k < size; k++)
                  {
                     const double x = a[(size_t)k * size + p], y = a[(size_t)k * size + q];
                     a[(size_t)k * size + p] = co * x - si * y, a[(size_t)k * size + q] = si * x + co * y;
                  }
                  for (int k = 0; k < size; k++)
                  {
                     const double x = a[(size_t)p * size + k], y = a[(size_t)q * size + k];
                     a[(size_t)p * size + k] = co * x - si * y, a[(size_t)q * size + k] = si * x + co * y;
                     const double u = vec[(size_t)k * size + p], v = vec[(size_t)k * size + q];
                     vec[(size_t)k * size + p] = co * u - si * v, vec[(size_t)k * size + q] = si * u + co * v;
                  }
               }
         for (int e = 0; e < size; e++)
         {
            Shape s;
            s.n = n, s.sine = 0;
            s.om2 = std::sqrt(std::max(0.0, a[(size_t)e * size + e]));
            s.v.assign(kQuad, 0.0), s.d2 = s.dd = s.tw = s.v, s.at.assign(kTable, 0.0);
            for (int m = 0; m < size; m++)
            {
               const double co = vec[(size_t)m * size + e];
               for (int i = 0; i < kQuad; i++)
               {
                  const double* v = &pv[((size_t)m * kQuad + i) * 3];
                  s.v[i] += co * v[0];
                  s.d2[i] += co * v[2];
                  s.dd[i] += co * (v[1] / r[i] - (double)n * n * v[0] / (r[i] * r[i]));
                  s.tw[i] += co * (v[1] / r[i] - v[0] / (r[i] * r[i]));
               }
               for (int i = 0; i < kTable; i++)
               {
                  double v[3];
                  Eval(n, plate[m], std::max(1e-3, i / (kTable - 1.0)), v);
                  s.at[i] += co * v[0];
               }
            }
            shapes.push_back(s);
            if (n > 0)
               shapes.push_back(s), shapes.back().sine = 1;
         }
      }

      // The lowest shell modes, kept in (order, parity) blocks.
      std::stable_sort(shapes.begin(), shapes.end(), [](const Shape& x, const Shape& y) { return x.om2 < y.om2; });
      modes = std::min({ c.modes, (int)shapes.size(), kMaxModes });
      shapes.resize(modes);
      std::stable_sort(shapes.begin(), shapes.end(),
                       [](const Shape& x, const Shape& y) { return x.n != y.n ? x.n < y.n : x.sine < y.sine; });
      nmax = 0;
      for (int p = 0; p < modes; p++)
      {
         lambda2[p] = shapes[p].om2;
         order[p] = shapes[p].n;
         sine[p] = shapes[p].sine;
         nmax = std::max(nmax, shapes[p].n);
      }
      table.assign((size_t)modes * kTable, 0.0f);
      for (int p = 0; p < modes; p++)
         for (int i = 0; i < kTable; i++)
            table[(size_t)p * kTable + i] = (float)shapes[p].at[i];

      // Stress shapes: kRadial for every angular order the products can reach, cosine and sine.
      struct Group
      {
         std::vector<double> v[kRadial];
         double zeta[kRadial];
      };
      std::vector<Group> st;
      for (int n = 0; n <= 2 * nmax && 2 * (n + 1) <= kMaxGroups; n++)
      {
         std::vector<Radial> rad = stress(n, kRadial);
         if ((int)rad.size() < kRadial)
            break;
         Group g;
         for (int k = 0; k < kRadial; k++)
         {
            g.zeta[k] = rad[k].lambda;
            g.v[k].resize(kQuad);
            for (int i = 0; i < kQuad; i++)
            {
               double v[3];
               Eval(n, rad[k], r[i], v);
               g.v[k][i] = v[0];
            }
         }
         st.push_back(g);
      }
      const int orders = (int)st.size();
      groups = 2 * orders;

      linear.clear(), lin.clear();
      for (int p = 0; p < modes; p++)
      {
         if (order[p] >= orders)
            continue;
         const Group& g = st[order[p]];
         lin.push_back({ (uint8_t)(2 * order[p] + sine[p]), (uint8_t)p });
         for (int k = 0; k < kRadial; k++)
         {
            double sum = 0.0;
            for (int i = 0; i < kQuad; i++)
               sum += wr[i] * g.v[k][i] * (shapes[p].d2[i] + shapes[p].dd[i]);
            linear.push_back((float)(-2.0 * c.dome * sum * (order[p] == 0 ? 2.0 * kPi : kPi) / (g.zeta[k] * g.zeta[k])));
         }
      }

      // The radial shapes (one per cosine and sine pair), in rising order.
      struct Slot
      {
         int n, cosine, sine, shape;
      };
      std::vector<Slot> slots;
      for (int p = 0; p < modes; p++)
      {
         Slot* found = nullptr;
         for (Slot& x : slots)
            if (x.n == order[p] && std::fabs(shapes[x.shape].om2 - shapes[p].om2) < 1e-9)
               found = &x;
         if (!found)
            slots.push_back({ order[p], modes, modes, p }), found = &slots.back();
         (sine[p] ? found->sine : found->cosine) = p;
      }
      std::stable_sort(slots.begin(), slots.end(), [](const Slot& x, const Slot& y) { return x.n < y.n; });

      struct Entry
      {
         Quad q;
         uint8_t sum, dif;
         float h[2 * kRadial];
         double most;
      };
      std::vector<Entry> all;
      double largest = 0.0;
      for (size_t a = 0; a < slots.size(); a++)
         for (size_t b = 0; b <= a; b++)
         {
            const Slot &x = slots[a], &y = slots[b];
            const int m[2] = { x.n + y.n, x.n - y.n };
            const Shape &p = shapes[x.shape], &q = shapes[y.shape];
            Entry e { { (uint8_t)x.cosine, (uint8_t)x.sine, (uint8_t)y.cosine, (uint8_t)y.sine }, 0, 0, {}, 0.0 };
            for (int side = 0; side < 2; side++)
            {
               // An order past the stress shapes goes to the sine of order 0, which is always zero.
               const bool have = m[side] < orders;
               (side ? e.dif : e.sum) = (uint8_t)(have ? 2 * m[side] : 0);
               if (!have)
                  continue;
               const Group& g = st[m[side]];
               const double sign = side ? -2.0 : 2.0;
               for (int k = 0; k < kRadial; k++)
               {
                  double sum = 0.0;
                  for (int i = 0; i < kQuad; i++)
                     sum += wr[i] * g.v[k][i] *
                            (p.d2[i] * q.dd[i] + q.d2[i] * p.dd[i] + sign * x.n * y.n * p.tw[i] * q.tw[i]);
                  // A shape with itself is counted once, so its half goes in here.
                  const double v = 0.5 * sum * (m[side] == 0 ? 2.0 * kPi : kPi) / (g.zeta[k] * g.zeta[k]) * (a == b ? 0.5 : 1.0);
                  e.h[side * kRadial + k] = (float)v;
                  e.most = std::max(e.most, std::fabs(v));
               }
            }
            largest = std::max(largest, e.most);
            all.push_back(e);
         }
      std::stable_sort(all.begin(), all.end(),
                       [](const Entry& x, const Entry& y) { return x.sum != y.sum ? x.sum < y.sum : x.dif < y.dif; });
      quads.clear(), blocks.clear(), h.clear();
      for (const Entry& e : all)
         if (e.most >= c.prune * largest && e.most > 1e-7)
         {
            if (blocks.empty() || blocks.back().sum != e.sum || blocks.back().dif != e.dif)
               blocks.push_back({ e.sum, e.dif, 0 });
            blocks.back().count++;
            quads.push_back(e.q);
            h.insert(h.end(), e.h, e.h + 2 * kRadial);
         }
   }

   // Mode shapes at a point of the disc, r in 0..1, angle in radians.
   void At(float* out, float r, float angle) const
   {
      const float x = std::clamp(r, 0.0f, 1.0f) * (kTable - 1);
      const int i = std::min((int)x, kTable - 2);
      const float f = x - i;
      for (int p = 0; p < modes; p++)
      {
         const float* t = &table[(size_t)p * kTable + i];
         out[p] = (t[0] + f * (t[1] - t[0])) * (float)std::cos(order[p] * (double)angle - (sine[p] ? kPi / 2.0 : 0.0));
      }
   }
};

class Dome
{
public:
   // `shell` must outlive the dome.
   void Setup(const Shell* shell, double sampleRate)
   {
      mShell = shell;
      mRate = sampleRate;
      mLowest = 1e30;
      for (int p = 0; p < shell->modes; p++)
         mLowest = std::min(mLowest, shell->lambda2[p]);
      Tune(100.0, 6.0, 1.2, 20000.0);
      Reset();
   }

   // `baseHz` is the lowest mode. Cheap enough for the audio thread, also while ringing.
   void Tune(double baseHz, double t60Low, double t60High, double topHz)
   {
      mBase = baseHz;
      mKappa = 2.0 * kPi * baseHz / mLowest;
      const double top = std::min(topHz, 0.45 * mRate), k = 1.0 / mRate;
      const double sLow = 6.9078 / std::max(0.02, t60Low), sHigh = 6.9078 / std::max(0.02, t60High);
      for (int p = 0; p < mShell->modes; p++)
      {
         const double w = mKappa * mShell->lambda2[p];
         const bool on = w <= 2.0 * kPi * std::min(top, kMaxModeRate * mRate);
         const double sig = sLow + (sHigh - sLow) * std::min(1.0, w / (2.0 * kPi * top));
         const double r = on ? std::exp(-sig * k) : 0.0;
         const double wd = std::sqrt(std::max(0.0, w * w - sig * sig));
         mOn[p] = on ? 1.0f : 0.0f;
         mA1[p] = on ? (float)(2.0 * r * std::cos(wd * k)) : 0.0f;
         mA2[p] = (float)(r * r);
         mStep[p] = on ? (float)(k * k * 0.5 * (1.0 + r * r)) : 0.0f;
         mCos[p] = (float)std::cos(w * k);
         const double s = std::sin(w * k);
         mWeight[p] = on && s > 1e-6 ? (float)(w * w * k * k / (2.0 * s * s)) : 0.0f;
         if (!on)
            mQ[p] = mQPrev[p] = mStrikeShape[p] = 0.0f;
      }
   }

   void Reset()
   {
      std::memset(mQ, 0, sizeof(mQ));
      std::memset(mQPrev, 0, sizeof(mQPrev));
      mStrikeLeft = mStrikePos = mSinceLook = mGuarded = 0;
      mAllowed = 0.0;
      std::memset(mG, 0, sizeof(mG));
      mQuiet = true;
   }

   bool Quiet() const { return mQuiet; }
   double Energy() const { return mEnergy; } // of the last step, before it moved
   int Guarded() const { return mGuarded; } // times the energy guard has had to act

   // `force` around 1 starts to bend the pitch; `x`, `angle` are where.
   void Hit(double force, double ms, float x, float angle)
   {
      mQuiet = false;
      mStrikeLen = std::max(2, (int)(ms * 0.001 * mRate));
      mStrikeLeft = mStrikeLen;
      mStrikePos = 0;
      const double w1 = 2.0 * kPi * mBase;
      const double most = MaxStableForce(mBase, mRate);
      mStrikeForce = (float)(std::min(force, most) * w1 * w1 * (0.001 * mRate) / (0.5 * mStrikeLen));
      mShell->At(mStrikeShape, x, angle);
      for (int p = 0; p < mShell->modes; p++)
         mStrikeShape[p] *= mOn[p];
   }

   void Pickup(float* shape, float x, float angle) const { mShell->At(shape, x, angle); }

   void Step(const float* pickL, const float* pickR, float& left, float& right)
   {
      left = right = 0.0f;
      if (mQuiet)
         return;
      const int n = mShell->modes;
      // Every sample: a force held over two blows up on a hard hit.
      const double stretch = Gradient(); // fills mG with the force, returns its energy

      double e = stretch * mKappa * mKappa / (mRate * mRate);
      for (int p = 0; p < n; p++)
         e += mWeight[p] * ((double)mQ[p] * mQ[p] + (double)mQPrev[p] * mQPrev[p] - 2.0 * mCos[p] * (double)mQ[p] * mQPrev[p]);

      mEnergy = e;

      float force = 0.0f;
      if (mStrikeLeft > 0)
      {
         force = mStrikeForce * 0.5f * (1.0f - (float)std::cos(2.0 * kPi * (mStrikePos + 0.5) / mStrikeLen));
         mStrikePos++;
         mStrikeLeft--;
         mAllowed = e;
      }
      else if (e > 2.0 * mAllowed && e > 1e-12)
      {
         // The explicit step gained energy it should not have: take it back out.
         const float scale = (float)std::sqrt(mAllowed / e);
         for (int p = 0; p < n; p++)
            mQ[p] *= scale, mQPrev[p] *= scale;
         mGuarded++;
      }
      else
         mAllowed = std::min(mAllowed, std::max(e, mAllowed * 0.999));

      float l = 0.0f, r = 0.0f;
      const float k2 = (float)(mKappa * mKappa);
      for (int p = 0; p < n; p++)
      {
         const float next = mA1[p] * mQ[p] - mA2[p] * mQPrev[p] + mStep[p] * (force * mStrikeShape[p] - k2 * mG[p]);
         const float vel = next - mQPrev[p];
         l += vel * pickL[p];
         r += vel * pickR[p];
         mQPrev[p] = mQ[p];
         mQ[p] = next;
      }
      const float scale = (float)(0.5 * mRate / (2.0 * kPi * mBase));
      left = l * scale;
      right = r * scale;
      if (!std::isfinite(left) || !std::isfinite(right))
      {
         Reset();
         left = right = 0.0f;
         return;
      }
      if (++mSinceLook >= 512)
      {
         mSinceLook = 0;
         float most = 0.0f;
         for (int p = 0; p < n; p++)
            most = std::max(most, std::fabs(mQ[p]) + std::fabs(mQ[p] - mQPrev[p]) * 100.0f);
         if (mStrikeLeft == 0 && most < 1e-7f)
            Reset();
      }
   }

private:
   static V4 Mul(V4 a, V4 b) { return Mad(All(0.0f), a, b); }
   static void Add(float* to, V4 v)
   {
      float t[kRadial];
      Store(t, v);
      for (int i = 0; i < kRadial; i++)
         to[i] += t[i];
   }

   // out = { sum of a, of b, of c, of d }.
   static void Sums(float* out, V4 a, V4 b, V4 c, V4 d)
   {
#if DOME_SSE
      _MM_TRANSPOSE4_PS(a, b, c, d);
      _mm_store_ps(out, _mm_add_ps(_mm_add_ps(a, b), _mm_add_ps(c, d)));
#elif DOME_NEON && (defined(__aarch64__) || defined(_M_ARM64))
      vst1q_f32(out, vpaddq_f32(vpaddq_f32(a, b), vpaddq_f32(c, d)));
#else
      const V4 all[4] = { a, b, c, d };
      for (int i = 0; i < 4; i++)
      {
         float t[kRadial];
         Store(t, all[i]);
         out[i] = t[0] + t[1] + t[2] + t[3];
      }
#endif
   }

   // The force of the stretching beyond the dome's linear part, and that part of the energy.
   double Gradient()
   {
      const Shell& s = *mShell;
      const int groups = s.groups, n = s.modes;
      alignas(16) float nl[kMaxGroups][kRadial], lin[kMaxGroups][kRadial], e[kMaxGroups][kRadial];
      std::memset(nl, 0, sizeof(float) * kRadial * (size_t)groups);
      mQ[n] = 0.0f; // stands in for a mode that is not there

      const float* h = s.h.data();
      const Shell::Quad* x = s.quads.data();
      for (const Shell::Block& k : s.blocks)
      {
         V4 sc = All(0.0f), dc = All(0.0f), ss = All(0.0f), ds = All(0.0f); // sum and dif, cosine and sine
         for (int i = 0; i < k.count; i++, x++, h += 2 * kRadial)
         {
            const float ac = mQ[x->ac], as = mQ[x->as], bc = mQ[x->bc], bs = mQ[x->bs];
            const V4 up = Load(h), down = Load(h + kRadial);
            sc = Mad(sc, All(ac * bc - as * bs), up);
            dc = Mad(dc, All(ac * bc + as * bs), down);
            ss = Mad(ss, All(ac * bs + as * bc), up);
            ds = Mad(ds, All(as * bc - ac * bs), down);
         }
         // One at a time: the two orders can be the same one.
         Add(nl[k.sum], sc);
         Add(nl[k.dif], dc);
         Add(nl[k.sum + 1], ss);
         Add(nl[k.dif + 1], ds);
      }
      std::memset(nl[1], 0, sizeof(nl[1])); // the sine of order 0 is nothing

      std::memset(lin, 0, sizeof(float) * kRadial * (size_t)groups);
      const float* b = s.linear.data();
      for (const Shell::Lin& x : s.lin)
      {
         Store(lin[x.group], Mad(Load(lin[x.group]), All(mQ[x.mode]), Load(b)));
         b += kRadial;
      }
      constexpr float c = (float)(12.0 * (1.0 - kNu * kNu));
      double energy = 0.0;
      for (int i = 0; i < groups; i++)
         for (int k = 0; k < kRadial; k++)
         {
            e[i][k] = i == 1 ? 0.0f : c * (lin[i][k] + nl[i][k]);
            energy += 0.5 * c * nl[i][k] * (2.0 * lin[i][k] + nl[i][k]);
         }

      std::memset(mG, 0, sizeof(float) * (size_t)(n + 1));
      h = s.h.data();
      x = s.quads.data();
      for (const Shell::Block& k : s.blocks)
      {
         const V4 sc = Load(e[k.sum]), dc = Load(e[k.dif]), ss = Load(e[k.sum + 1]), ds = Load(e[k.dif + 1]);
         for (int i = 0; i < k.count; i++, x++, h += 2 * kRadial)
         {
            const V4 up = Load(h), down = Load(h + kRadial);
            alignas(16) float t[4];
            Sums(t, Mul(up, sc), Mul(up, ss), Mul(down, dc), Mul(down, ds));
            const float pc = t[0], ps = t[1], mc = t[2], ms = t[3];
            const float ac = mQ[x->ac], as = mQ[x->as], bc = mQ[x->bc], bs = mQ[x->bs];
            mG[x->ac] += (pc + mc) * bc + (ps - ms) * bs;
            mG[x->as] += (mc - pc) * bs + (ps + ms) * bc;
            mG[x->bc] += (pc + mc) * ac + (ps + ms) * as;
            mG[x->bs] += (mc - pc) * as + (ps - ms) * ac;
         }
      }
      b = s.linear.data();
      for (const Shell::Lin& x : s.lin)
      {
         mG[x.mode] += c * (nl[x.group][0] * b[0] + nl[x.group][1] * b[1] + nl[x.group][2] * b[2] + nl[x.group][3] * b[3]);
         b += kRadial;
      }
      return energy;
   }

   const Shell* mShell = nullptr;
   double mRate = 48000.0, mBase = 100.0, mKappa = 1.0, mLowest = 1.0, mAllowed = 0.0, mEnergy = 0.0;
   bool mQuiet = true;
   int mSinceLook = 0, mStrikeLeft = 0, mStrikePos = 0, mStrikeLen = 2, mGuarded = 0;
   float mStrikeForce = 0.0f;
   float mQ[kMaxModes + 1] = {}, mQPrev[kMaxModes] = {}, mG[kMaxModes + 1] = {}, mStrikeShape[kMaxModes] = {};
   float mOn[kMaxModes] = {}, mA1[kMaxModes] = {}, mA2[kMaxModes] = {}, mStep[kMaxModes] = {};
   float mCos[kMaxModes] = {}, mWeight[kMaxModes] = {};
};
} // namespace DomeDsp
