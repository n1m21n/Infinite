#pragma once

#include <algorithm>
#include <cmath>

// Parametric binaural object renderer for one mono source -> stereo ears.
//
// Interim stage of docs/plans/spatial (Block A): the cues are derived from a
// spherical-head model (Woodworth ITD, Rayleigh-style head shadow as a
// one-pole low-pass, a pinna high cut for sources behind, a mild elevation
// lift, 1/r distance + air absorption). A measured SOFA HRTF replaces
// ComputeTarget()'s mapping later; the smoothing, delay line and block API stay.
//
// Audio-thread safe: fixed-size state, no allocation, no locks. All coordinate
// conventions: azimuth 0 = front, +90 = right, 180 = back (degrees);
// elevation +90 = straight up; distance in metres.
namespace Binaural
{
   constexpr float kHeadRadius = 0.0875f; // m
   constexpr float kSpeedOfSound = 343.0f;
   constexpr int kDelayLen = 256;          // power of two, > max ITD in samples at 192 kHz (~0.7 ms = 135)

   struct EarTarget
   {
      float delaySamples = 0.0f;
      float gain = 1.0f;
      float headCutoff = 20000.0f; // head-shadow / air low-pass
   };

   struct Target
   {
      EarTarget ear[2];
      float backCut = 0.0f; // 0..1 pinna high-cut amount (sources behind)
      float lift = 0.0f;    // elevation lift amount (-1..1)
   };

   inline Target ComputeTarget(float azDeg, float elDeg, float distM, double sr)
   {
      const float d2r = 0.017453292519943295f;
      const float az = azDeg * d2r, el = elDeg * d2r;
      const float dist = std::max(distM, 0.1f);

      // Lateral angle: 0 on the median plane, +-pi/2 at the interaural axis.
      const float s = std::clamp(std::sin(az) * std::cos(el), -1.0f, 1.0f);
      const float lat = std::asin(s);
      const float absLat = std::fabs(lat);

      // Woodworth: ITD = (a / c) * (theta + sin theta).
      const float itd = (kHeadRadius / kSpeedOfSound) * (absLat + std::sin(absLat));

      Target t;
      const float shadow = std::sin(absLat);        // 0 front/back, 1 at the side
      const float airCut = 20000.0f / (1.0f + 0.12f * std::max(dist - 1.0f, 0.0f));
      const float distGain = 1.0f / std::max(dist, 1.0f);

      // Index 0 = left ear, 1 = right ear. Positive lat -> source on the right.
      for (int e = 0; e < 2; e++)
      {
         const bool near = (e == 1) ? (lat >= 0.0f) : (lat <= 0.0f);
         EarTarget& et = t.ear[e];
         et.delaySamples = near ? 0.0f : itd * (float)sr;
         // Far ear: head shadow darkens and attenuates; near ear gets a slight
         // bright boost (head reflection) so the pair spans ~10 dB at the side.
         et.gain = distGain * (near ? (1.0f + 0.2f * shadow) : (1.0f - 0.3f * shadow));
         const float shadowCut = near ? 20000.0f : 20000.0f * std::pow(0.1f, shadow); // ~1.6 kHz at 90 deg
         et.headCutoff = std::min(shadowCut, airCut);
      }
      t.backCut = std::clamp(-std::cos(az) * std::cos(el), 0.0f, 1.0f);
      t.lift = std::sin(el);
      return t;
   }

   class Voice
   {
   public:
      void Prepare(double sampleRate)
      {
         mSr = sampleRate;
         mInvSr = (float)(1.0 / sampleRate);
         mMaxFc = (float)(sampleRate * 0.45);
         // ~8 ms glide on every derived cue; continuous in derived space so
         // azimuth wrap (179 -> -179) never sweeps through the opposite side.
         mGlide = 1.0f - std::exp(-1.0f / (0.008f * (float)sampleRate));
         mLp3k = OnePoleCoeffExact(3000.0f);
         mLp5k = OnePoleCoeffExact(5000.0f);
         Reset();
         mCur = Target();
         mHaveCur = false;
      }

      void Reset()
      {
         for (float& v : mDelay) v = 0.0f;
         mWrite = 0;
         for (int e = 0; e < 2; e++)
         {
            mHead[e] = mBack[e] = mElev[e] = 0.0f;
            mHeadCoeff[e] = 0.0f;
            mTargetHeadCoeff[e] = 0.0f;
         }
         mHaveCur = false;
         mGliding = false;
      }

      void SetTarget(const Target& t)
      {
         mTarget = t;
         mTargetHeadCoeff[0] = OnePoleCoeffExact(t.ear[0].headCutoff);
         mTargetHeadCoeff[1] = OnePoleCoeffExact(t.ear[1].headCutoff);
         if (!mHaveCur)
         {
            mCur = t;
            mHeadCoeff[0] = mTargetHeadCoeff[0];
            mHeadCoeff[1] = mTargetHeadCoeff[1];
            mHaveCur = true;
            mGliding = false;
         }
         else
         {
            mGliding = true;
         }
      }

      // Renders one sample of mono input into the two ears (added to outL/outR).
      inline void Process(float in, float& outL, float& outR)
      {
         if (mGliding)
            Glide();
         mDelay[mWrite & (kDelayLen - 1)] = in;

         const float backKeep = 1.0f - 0.55f * mCur.backCut;
         const float backAdd = 0.90f * mCur.backCut;
         const float liftHalf = 0.5f * mCur.lift;

         // Left ear (e = 0)
         {
            const EarTarget& et = mCur.ear[0];
            const float x = ReadDelayed(et.delaySamples);
            mHead[0] += mHeadCoeff[0] * (x - mHead[0]);
            float y = mHead[0];
            mBack[0] += mLp3k * (y - mBack[0]);
            y = y * backKeep + mBack[0] * backAdd;
            mElev[0] += mLp5k * (y - mElev[0]);
            y = y + liftHalf * (y - mElev[0]);
            outL += y * et.gain;
         }
         // Right ear (e = 1)
         {
            const EarTarget& et = mCur.ear[1];
            const float x = ReadDelayed(et.delaySamples);
            mHead[1] += mHeadCoeff[1] * (x - mHead[1]);
            float y = mHead[1];
            mBack[1] += mLp3k * (y - mBack[1]);
            y = y * backKeep + mBack[1] * backAdd;
            mElev[1] += mLp5k * (y - mElev[1]);
            y = y + liftHalf * (y - mElev[1]);
            outR += y * et.gain;
         }
         mWrite++;
      }

   private:
      float OnePoleCoeffExact(float fc) const
      {
         const float f = std::clamp(fc, 20.0f, mMaxFc);
         return 1.0f - std::exp(-6.283185307f * f * mInvSr);
      }

      void Glide()
      {
         const float g = mGlide;
         mCur.ear[0].delaySamples += g * (mTarget.ear[0].delaySamples - mCur.ear[0].delaySamples);
         mCur.ear[0].gain += g * (mTarget.ear[0].gain - mCur.ear[0].gain);
         mHeadCoeff[0] += g * (mTargetHeadCoeff[0] - mHeadCoeff[0]);
         mCur.ear[1].delaySamples += g * (mTarget.ear[1].delaySamples - mCur.ear[1].delaySamples);
         mCur.ear[1].gain += g * (mTarget.ear[1].gain - mCur.ear[1].gain);
         mHeadCoeff[1] += g * (mTargetHeadCoeff[1] - mHeadCoeff[1]);
         mCur.backCut += g * (mTarget.backCut - mCur.backCut);
         mCur.lift += g * (mTarget.lift - mCur.lift);

         if ((mWrite & 63u) == 0u)
         {
            float maxDiff = std::max(std::fabs(mTarget.backCut - mCur.backCut),
                                     std::fabs(mTarget.lift - mCur.lift));
            for (int e = 0; e < 2; e++)
            {
               maxDiff = std::max(maxDiff, std::fabs(mTarget.ear[e].delaySamples - mCur.ear[e].delaySamples));
               maxDiff = std::max(maxDiff, std::fabs(mTarget.ear[e].gain - mCur.ear[e].gain));
               maxDiff = std::max(maxDiff, std::fabs(mTargetHeadCoeff[e] - mHeadCoeff[e]));
            }
            if (maxDiff < 1e-6f)
            {
               mCur = mTarget;
               mHeadCoeff[0] = mTargetHeadCoeff[0];
               mHeadCoeff[1] = mTargetHeadCoeff[1];
               mGliding = false;
            }
         }
      }

      // Linear-interpolated read, `delay` samples behind the newest sample.
      inline float ReadDelayed(float delay) const
      {
         const float d = std::clamp(delay, 0.0f, (float)(kDelayLen - 2));
         const int di = (int)d;
         const float fr = d - (float)di;
         const float a = mDelay[(mWrite - di) & (kDelayLen - 1)];
         const float b = mDelay[(mWrite - di - 1) & (kDelayLen - 1)];
         return a + fr * (b - a);
      }

      double mSr = 48000.0;
      float mInvSr = 1.0f / 48000.0f;
      float mMaxFc = 21600.0f;
      float mGlide = 0.002f, mLp3k = 0.3f, mLp5k = 0.4f;
      float mDelay[kDelayLen] = {};
      unsigned mWrite = 0;
      float mHead[2] = {}, mBack[2] = {}, mElev[2] = {};
      float mHeadCoeff[2] = { 0.0f, 0.0f };
      float mTargetHeadCoeff[2] = { 0.0f, 0.0f };
      Target mCur, mTarget;
      bool mHaveCur = false;
      bool mGliding = false;
   };
}
