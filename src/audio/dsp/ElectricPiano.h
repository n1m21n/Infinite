#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#define EP_SIMD_NEON 1
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define EP_SIMD_SSE2 1
#endif

#include "Oversampler.h"
#include "audio/DspMath.h"

// Rhodes and Wurlitzer: a hammer on a steel bar, read by a nonlinear pickup.
// Both bars move as near-sinusoids; the pickup makes the timbre (Pfeifle &
// Muenster 2017: "the primary mechanical exciters are secondary"). So the
// model is small on the mechanical side and exact on the transducer:
//
//   hammer  Hunt-Crossley contact, F = k u^1.5 (1 + lambda du/dt), coupled to
//           the bar: a harder blow is shorter, so it reaches higher modes.
//   bar     four modes of the bar's tip (complex one-poles).
//           Rhodes (an asymmetric tuning fork, Falaize & Helie 2017): the tine,
//           the tone bar just beside it, the tine's first overtone (cantilever
//           6.27, raised to 7 by the tuning spring's mass at the tip) and the
//           tone bar's own (free bar, 2.76), louder up the keyboard. Overtones
//           die fast; the fundamental's Q is Shear 2011's measured table.
//           Wurlitzer: one mode dominates (Pfeifle 2017), so the overtones are
//           the cantilever's own and small.
//   pickup  Rhodes: Faraday, V = -d/dt flux. The flux at the tine's tip is a
//           bell in position, B ~ dz / |r|^3 (Pfeifle 2017), gap 1.5 mm and
//           0.5 mm off axis (Falaize & Helie's "ideal" voicing). Centred, it
//           doubles the pitch; off centre, soft notes are near sine and loud
//           ones bark (Shear 2011, Fig. 2.4).
//           Wurlitzer: i = u0 dC/dt. The capacitance peaks with the reed at
//           rest and falls differently on each side, the reed being
//           non-symmetric (Pfeifle & Muenster 2017, Fig. 9).
//           Differencing the flux or charge per sample is the exact integral
//           of dF/dx dx/dt over that sample, so the pickup is its own
//           first-order antiderivative antialiasing.
//   amp     shared by every note: a high-pass, an asymmetric soft clip (the
//           Wurlitzer's preamp barks; a Rhodes preamp barely does), a speaker
//           (body), and the tremolo. Voiced, not measured.
//
// Everything before the speaker runs at 2x. Up to 16 notes at four modes each
// cost less than one voice of the waveguide piano.
namespace ElectricPiano
{
   enum Model
   {
      kRhodes = 1,
      kWurlitzer = 2,
   };

   struct Knobs
   {
      float hardness = 0.5f, tone = 0.5f, decay = 0.5f, detune = 0.3f, bell = 0.5f, release = 250.0f;
      float clipSemis = 0.0f;
   };

   class Engine
   {
   public:
      static constexpr int kMaxVoices = 16;

      void Prepare(double sampleRate)
      {
         mSr = sampleRate;
         mOs = 2.0 * sampleRate;
         mDown.Prepare(2, 32);
         SetModel(mModel);
         Reset();
      }

      void Reset()
      {
         for (auto& v : mVoices)
            v.active = false;
         mDown.Reset();
         mHp = mHpIn = 0.0f;
         for (auto& b : mCab)
            b.x1 = b.x2 = b.y1 = b.y2 = 0.0f;
         mLfo = 0.0;
         mNextAge = 1;
      }

      void SetModel(int model)
      {
         mModel = model == kWurlitzer ? kWurlitzer : kRhodes;
         const bool w = mModel == kWurlitzer;
         mHpR = (float)std::exp(-2.0 * M_PI * (w ? 90.0 : 40.0) / mSr);
         mPreDrive = w ? 1.6f : 0.5f;
         mPreBias = w ? 0.25f : 0.08f;
         mPreRest = std::tanh(mPreBias);
         mOutGain = w ? 1.6f : 0.65f;
         mLfoInc = 2.0 * M_PI * (w ? 5.63 : 4.8) / mSr;
         mCab[0] = Biquad::HighPass(w ? 100.0 : 75.0, 0.8, mSr);
         mCab[1] = Biquad::Peak(w ? 1200.0 : 2600.0, 1.0, w ? 5.0 : 2.5, mSr);
         mCab[2] = Biquad::LowPass(w ? 4500.0 : 6000.0, 0.8, mSr);
      }

      void SetKnobs(const Knobs& k) { mK = k; }

      void NoteOn(int note, float velocity, int voiceId, float bend)
      {
         int slot = -1;
         for (int k = 0; k < kMaxVoices && slot < 0; k++)
            if (mVoices[k].active && mVoices[k].note == note)
               slot = k;
         const bool sameNote = slot >= 0;
         for (int k = 0; k < kMaxVoices && slot < 0; k++)
            if (!mVoices[k].active)
               slot = k;
         if (slot < 0)
         {
            float quietest = 1e30f;
            uint64_t oldest = UINT64_MAX;
            for (int k = 0; k < kMaxVoices; k++)
               if (mVoices[k].held ? false : mVoices[k].level < quietest)
               {
                  quietest = mVoices[k].level;
                  slot = k;
               }
            for (int k = 0; k < kMaxVoices && slot < 0; k++)
               if (mVoices[k].age < oldest)
                  oldest = mVoices[k].age;
            for (int k = 0; k < kMaxVoices && slot < 0; k++)
               if (mVoices[k].age == oldest)
                  slot = k;
         }
         Voice& v = mVoices[slot];
         if (!sameNote)
         {
            for (int m = 0; m < kModes; m++)
               v.re[m] = v.im[m] = 0.0;
            v.y = 0.0;
            v.level = 0.0f;
         }
         v.active = v.held = true;
         v.note = std::clamp(note, 0, 127);
         v.voiceId = voiceId;
         v.velocity = std::clamp(velocity, 0.0f, 1.0f);
         v.bend = bend;
         v.age = mNextAge++;
         Retune(v);
         double yRead = 0.0;
         for (int m = 0; m < kModes; m++)
            yRead += v.read[m] * v.im[m];
         v.yPrev = yRead;
         v.pPrevValid = false;
         Strike(v);
      }

      void NoteOff(int note, int voiceId)
      {
         for (auto& v : mVoices)
            if (v.active && v.held && v.note == note && (v.voiceId == voiceId || voiceId == 0))
            {
               v.held = false;
               v.chunkLeft = 0;
            }
      }

      void Bend(int voiceId, float semitones)
      {
         for (auto& v : mVoices)
            if (v.active && v.voiceId == voiceId)
               v.bend = semitones;
      }

      void ReleaseAll()
      {
         for (auto& v : mVoices)
            v.held = false;
      }

      void RestrikeAll()
      {
         for (auto& v : mVoices)
            if (v.active)
               Strike(v);
      }

      // One base-rate sample. body 0 the amp's direct out .. 1 its speaker.
      void Tick(float body, float tremolo, float& outL, float& outR)
      {
         float os[2];
         os[0] = Preamp(VoicesTick());
         os[1] = Preamp(VoicesTick());
         const float x = mDown.Down(0, os);
         mHp = DspMath::FlushDenormal(x - mHpIn + mHpR * mHp);
         mHpIn = x;
         float cab = mHp;
         for (auto& b : mCab)
            cab = b.Process(cab);
         const float o = ((1.0f - body) * mHp + body * cab) * mOutGain;

         mLfo += mLfoInc;
         if (mLfo > 2.0 * M_PI)
            mLfo -= 2.0 * M_PI;
         const float s = (float)std::sin(mLfo);
         if (mModel == kWurlitzer)
         {
            // Amplitude only: the 200A's LDR pulls the preamp's gain down.
            const float g = 1.0f - tremolo * 0.5f * (1.0f + s);
            outL = outR = o * g;
         }
         else
         {
            // The Suitcase's stereo vibrato is a pan: as one side falls the other rises.
            outL = o * (1.0f - tremolo * 0.5f * (1.0f + s));
            outR = o * (1.0f - tremolo * 0.5f * (1.0f - s));
         }
      }

      int ActiveVoices() const
      {
         int count = 0;
         for (const auto& v : mVoices)
            count += v.active ? 1 : 0;
         return count;
      }

   private:
      static constexpr int kChunk = 64;
      static constexpr int kModes = 4;
      static constexpr int kHammerSub = 4; // Bank 2003: sub-step Hunt-Crossley contact ODE for SR invariance

      struct Biquad
      {
         float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;

         float Process(float x)
         {
            const float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1;
            x1 = x;
            y2 = y1;
            y1 = DspMath::FlushDenormal(y);
            return y;
         }

         // RBJ cookbook.
         static Biquad Make(double b0, double b1, double b2, double a0, double a1, double a2)
         {
            Biquad q;
            q.b0 = (float)(b0 / a0);
            q.b1 = (float)(b1 / a0);
            q.b2 = (float)(b2 / a0);
            q.a1 = (float)(a1 / a0);
            q.a2 = (float)(a2 / a0);
            return q;
         }
         static Biquad LowPass(double f, double Q, double sr)
         {
            const double w = 2.0 * M_PI * std::min(f, 0.45 * sr) / sr, c = std::cos(w), al = std::sin(w) / (2.0 * Q);
            return Make((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
         }
         static Biquad HighPass(double f, double Q, double sr)
         {
            const double w = 2.0 * M_PI * f / sr, c = std::cos(w), al = std::sin(w) / (2.0 * Q);
            return Make((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
         }
         static Biquad Peak(double f, double Q, double db, double sr)
         {
            const double A = std::pow(10.0, db / 40.0), w = 2.0 * M_PI * f / sr, c = std::cos(w), al = std::sin(w) / (2.0 * Q);
            return Make(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
         }
      };

      struct Voice
      {
         bool active = false, held = false;
         int note = -1, voiceId = 0;
         float velocity = 0.0f, bend = 0.0f, level = 0.0f;
         uint64_t age = 0;
         int chunkLeft = 0;
         // SoA 4-mode bar state for 2-wide double SIMD (2 pairs = all 4 modes)
         alignas(16) double re[kModes] = {};
         alignas(16) double im[kModes] = {};
         alignas(16) double c[kModes] = { 1, 1, 1, 1 };
         alignas(16) double s[kModes] = {};
         alignas(16) double cSub[kModes] = { 1, 1, 1, 1 };
         alignas(16) double sSub[kModes] = {};
         alignas(16) double w[kModes] = { 1, 1, 1, 1 };
         alignas(16) double drive[kModes] = {};
         alignas(16) double read[kModes] = {};
         double y = 0.0, yPrev = 0.0; // y: hammer-point displacement; yPrev: previous pickup displacement
         double pPrev = 0.0;
         float pPrevTone = -1.0f;
         bool pPrevValid = false;
         // Hammer.
         bool contact = false, struck = true;
         double yh = 0.0, vh = 0.0, k = 0.0, lambda = 0.0, mass = 1.5;
      };

      static double Lerp(double a, double b, double t) { return a + (b - a) * t; }

      double NoteHz(const Voice& v) const
      {
         const double f = 440.0 * std::exp2(((double)v.note - 69.0 + (double)v.bend + (double)mK.clipSemis) / 12.0);
         return std::clamp(f, 16.0, mSr / 8.0);
      }

      // T60 of the fundamental in seconds. Rhodes: Shear 2011's Q of a Mark I
      // (Eb2 949, Eb3 731, Eb4 1520, Eb5 2175, Eb6 1761), tau = Q / (pi f).
      // Wurlitzer: a reed loses more, voiced by ear; held to 8 s at the bottom.
      double FundamentalT60(const Voice& v, double f) const
      {
         double q;
         if (mModel == kWurlitzer)
            q = 350.0 * std::sqrt(f / 261.6);
         else
         {
            static const double kQ[] = { 949.0, 731.0, 1520.0, 2175.0, 1761.0 };
            const double oct = std::clamp((v.note - 39) / 12.0, 0.0, 3.999);
            const int i = (int)oct;
            q = Lerp(kQ[i], kQ[i + 1], oct - i);
         }
         double t = 6.9078 * q / (M_PI * f);
         if (mModel == kWurlitzer)
            t = std::min(t, 8.0);
         return t * std::exp2(4.0 * ((double)mK.decay - 0.5));
      }

      void Retune(Voice& v)
      {
         const double f0 = NoteHz(v);
         const double t0 = FundamentalT60(v, f0);
         const bool w = mModel == kWurlitzer;
         const double up = std::clamp((v.note - 48) / 48.0, 0.0, 1.0);
         // Mistuning the fork's two prongs loses Q (Shear 2011): detune trades sustain for beating.
         const double det = (double)mK.detune;
         const double bell = (double)mK.bell;
         const double hz[kModes] = { f0, f0 * (1.0 + 0.006 * det), f0 * (w ? 6.27 : 7.0), f0 * (w ? 17.55 : 2.756) };
         const double t60[kModes] = { t0 / (1.0 + 2.0 * det), t0 / (1.0 + 2.0 * det),
                                      (w ? 0.15 : 0.4) * std::sqrt(261.6 / f0), (w ? 0.06 : 0.25) * std::sqrt(261.6 / f0) };
         // Separate mechanical hammer coupling (fixed at the bell=0.5 point) from pickup readout
         // so raising `bell` brightens the tine/reed chime instead of choking the hammer and
         // suppressing fundamental Faraday bark.
         const double drive[kModes] = { 1.0, w ? 0.2 : 0.3, w ? 0.4 : 1.0, w ? 0.25 : Lerp(0.1, 0.4, up) };
         const double read[kModes] = { 1.0, w ? 0.2 : 0.3, bell * (w ? 1.6 : 2.0), bell * (w ? 0.5 : Lerp(0.2, 0.8, up)) };
         const double damper = 0.001 * std::max(10.0, (double)mK.release);
         const double mOsSub = mOs * (double)kHammerSub;
         for (int m = 0; m < kModes; m++)
         {
            double t = t60[m];
            if (!v.held)
               t = std::min(t, damper);
            const double r = std::exp(-6.9078 / (t * mOs));
            const double th = 2.0 * M_PI * hz[m] / mOs;
            v.c[m] = r * std::cos(th);
            v.s[m] = r * std::sin(th);
            const double rSub = std::exp(-6.9078 / (t * mOsSub));
            const double thSub = 2.0 * M_PI * hz[m] / mOsSub;
            v.cSub[m] = rSub * std::cos(thSub);
            v.sSub[m] = rSub * std::sin(thSub);
            v.w[m] = 2.0 * M_PI * hz[m];
            const bool active = hz[m] < 0.45 * mOs;
            v.drive[m] = active ? drive[m] : 0.0;
            v.read[m] = active ? read[m] : 0.0;
            if (!active)
               v.re[m] = v.im[m] = 0.0;
         }
         v.chunkLeft = kChunk;
      }

      // Contact time from the note: short against the period, as the tip is
      // graded harder up the keyboard; hardness halves or doubles it. The
      // lower floor tracks high tines (C6..C7) instead of clamping contact near
      // a full period (which choked treble energy and amplified Euler SR drift).
      void Strike(Voice& v)
      {
         const double f0 = NoteHz(v);
         const bool w = mModel == kWurlitzer;
         const double tc = std::clamp((w ? 0.35 : 0.26) / f0, w ? 0.00012 : 0.00010, w ? 0.005 : 0.003)
                           * std::exp2(1.0 - 2.0 * (double)mK.hardness);
         // Displacement in mm: a tine or reed takes the blow's momentum, so it swings v / w,
         // falling with pitch, to a limit in the bass.
         const double swing = (w ? 2.2 : 2.0) * std::pow(261.6 / f0, 0.9);
         const double Y = std::min(2.4, swing) * (0.1 + 0.9 * std::pow((double)v.velocity, 1.5));
         const double v0 = 2.0 * M_PI * f0 * Y;
         const double vRef = 2.0 * M_PI * f0 * std::min(2.4, swing) * 0.65;
         const double mu = v.mass / (1.0 + v.mass);
         const double kLin = mu * (M_PI / tc) * (M_PI / tc);
         v.k = kLin / std::sqrt(std::max(1e-6, vRef * tc / M_PI));
         v.lambda = 0.6 / std::max(1e-6, vRef);
         v.yh = v.y;
         v.vh = v0;
         v.contact = false;
         v.struck = false;
      }

      // Position in mm -> the pickup's flux (Rhodes) or capacitance (Wurlitzer),
      // using hoisted tone scale `scale` = (w ? 1.2 : 1.5) * exp2(1 - 2 * tone).
      inline double PickupWithScale(double y, double scale, double invScale) const
      {
         if (mModel == kWurlitzer)
         {
            const double s = y * invScale + 0.45;
            const double e = s * (1.0 + 0.35 * s / std::sqrt(1.0 + s * s));
            return scale / (1.0 + e * e);
         }
         const double s = y * invScale + (1.0 / 3.0);
         const double r2 = 1.0 + s * s;
         return scale / (r2 * std::sqrt(r2));
      }

      float VoicesTick()
      {
         const double dt = 1.0 / mOs;
         const double dtSub = dt / (double)kHammerSub;
         const double outScale = mOs / (2.0 * M_PI * 261.6);
         const float curTone = mK.tone;
         const double pickupScale = (mModel == kWurlitzer ? 1.2 : 1.5) * std::exp2(1.0 - 2.0 * (double)curTone);
         const double invPickupScale = 1.0 / pickupScale;
         float sum = 0.0f;
         for (auto& v : mVoices)
         {
            if (!v.active)
               continue;
            if (v.chunkLeft-- <= 0)
               Retune(v);

            double yRead = 0.0;
            if (!v.struck)
            {
               for (int s = 0; s < kHammerSub; s++)
               {
                  double force = 0.0;
                  if (!v.struck)
                  {
                     const double u = v.yh - v.y;
                     if (u > 0.0)
                     {
                        v.contact = true;
                        double dv = v.vh;
                        for (int m = 0; m < kModes; m++)
                           dv -= v.drive[m] * v.re[m] * v.w[m];
                        force = std::max(0.0, v.k * u * std::sqrt(u) * (1.0 + v.lambda * dv));
                     }
                     else if (v.contact)
                        v.struck = true; // off the bar: it never comes back
                     v.vh -= force / v.mass * dtSub;
                     v.yh += v.vh * dtSub;
                  }
                  double yMech = 0.0;
                  for (int m = 0; m < kModes; m++)
                  {
                     const double re = v.cSub[m] * v.re[m] - v.sSub[m] * v.im[m] + force * v.drive[m] * dtSub / v.w[m];
                     v.im[m] = v.sSub[m] * v.re[m] + v.cSub[m] * v.im[m];
                     v.re[m] = re;
                     yMech += v.drive[m] * v.im[m];
                  }
                  v.y = yMech;
               }
               for (int m = 0; m < kModes; m++)
                  yRead += v.read[m] * v.im[m];
            }
            else
            {
#if defined(EP_SIMD_NEON)
               float64x2_t accRead = vdupq_n_f64(0.0);
               for (int m = 0; m < kModes; m += 2)
               {
                  const float64x2_t re = vld1q_f64(v.re + m);
                  const float64x2_t im = vld1q_f64(v.im + m);
                  const float64x2_t c = vld1q_f64(v.c + m);
                  const float64x2_t s = vld1q_f64(v.s + m);
                  const float64x2_t nRe = vfmsq_f64(vmulq_f64(c, re), s, im);
                  const float64x2_t nIm = vfmaq_f64(vmulq_f64(s, re), c, im);
                  vst1q_f64(v.re + m, nRe);
                  vst1q_f64(v.im + m, nIm);
                  accRead = vfmaq_f64(accRead, vld1q_f64(v.read + m), nIm);
               }
               yRead = vaddvq_f64(accRead);
#elif defined(EP_SIMD_SSE2)
               __m128d accRead = _mm_setzero_pd();
               for (int m = 0; m < kModes; m += 2)
               {
                  const __m128d re = _mm_load_pd(v.re + m);
                  const __m128d im = _mm_load_pd(v.im + m);
                  const __m128d c = _mm_load_pd(v.c + m);
                  const __m128d s = _mm_load_pd(v.s + m);
                  const __m128d nRe = _mm_sub_pd(_mm_mul_pd(c, re), _mm_mul_pd(s, im));
                  const __m128d nIm = _mm_add_pd(_mm_mul_pd(s, re), _mm_mul_pd(c, im));
                  _mm_store_pd(v.re + m, nRe);
                  _mm_store_pd(v.im + m, nIm);
                  accRead = _mm_add_pd(accRead, _mm_mul_pd(_mm_load_pd(v.read + m), nIm));
               }
               alignas(16) double tmpR[2];
               _mm_store_pd(tmpR, accRead);
               yRead = tmpR[0] + tmpR[1];
#else
               for (int m = 0; m < kModes; m++)
               {
                  const double nRe = v.c[m] * v.re[m] - v.s[m] * v.im[m];
                  const double nIm = v.s[m] * v.re[m] + v.c[m] * v.im[m];
                  v.re[m] = nRe;
                  v.im[m] = nIm;
                  yRead += v.read[m] * nIm;
               }
#endif
            }

            // Cache previous pickup flux unless `tone` changed (preserves click-free tone sweeps).
            const double p = PickupWithScale(yRead, pickupScale, invPickupScale);
            const double pOld = (v.pPrevValid && v.pPrevTone == curTone)
                                   ? v.pPrev
                                   : PickupWithScale(v.yPrev, pickupScale, invPickupScale);
            const float out = (float)((p - pOld) * outScale);
            v.yPrev = yRead;
            v.pPrev = p;
            v.pPrevTone = curTone;
            v.pPrevValid = true;
            v.level = std::max(std::fabs(out), v.level * 0.9998f);
            if (v.struck && v.level < 1e-6f)
               v.active = false;
            sum += out;
         }
         return sum;
      }

      float Preamp(float x) const
      {
         const float d = x * mPreDrive + mPreBias;
         return (std::tanh(d) - mPreRest) / mPreDrive;
      }

      double mSr = 48000.0, mOs = 96000.0;
      int mModel = kRhodes;
      Knobs mK;
      Voice mVoices[kMaxVoices];
      uint64_t mNextAge = 1;
      Oversampler mDown;
      Biquad mCab[3];
      float mHp = 0.0f, mHpIn = 0.0f, mHpR = 0.99f;
      float mPreDrive = 1.0f, mPreBias = 0.0f, mPreRest = 0.0f, mOutGain = 1.0f;
      double mLfo = 0.0, mLfoInc = 0.0;
   };
}
