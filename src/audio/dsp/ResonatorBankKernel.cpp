#include "ResonatorBankKernel.h"

#include "audio/dsp/SimdF4.h"
#include "nodes/AudioEffectNode.h"

#include <type_traits>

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

   template <int Groups, bool Analog>
   void ProcessSteadyImpl(int numFrames,
                          const float* in0, const float* in1,
                          float* out0, float* out1,
                          float* s1Mem, float* s2Mem,
                          const float* gMem, const float* kMem,
                          const float* panLMem, const float* panRMem,
                          float gainScale)
   {
      using VoiceSimd::F4;
      const F4 vOne(1.0f);
      const F4 vTwo(2.0f);

      F4 vs1[Groups], vs2[Groups], vg[Groups], va1[Groups], va2[Groups], vpanL[Groups], vpanR[Groups];
      for (int gr = 0; gr < Groups; gr++)
      {
         const int off = gr * 4;
         vs1[gr]   = F4::Load(s1Mem + off);
         vs2[gr]   = F4::Load(s2Mem + off);
         vg[gr]    = F4::Load(gMem + off);
         const F4 vk = F4::Load(kMem + off);
         va1[gr]   = vOne / (vOne + vg[gr] * (vg[gr] + vk));
         va2[gr]   = vg[gr] * va1[gr];
         vpanL[gr] = F4::Load(panLMem + off);
         vpanR[gr] = F4::Load(panRMem + off);
      }

      for (int i = 0; i < numFrames; i++)
      {
         const float x = in1 ? (in0[i] + in1[i]) * 0.5f : (in0 ? in0[i] : 0.0f);
         const F4 vx(x);
         F4 vSumL(0.0f), vSumR(0.0f);

         for (int gr = 0; gr < Groups; gr++)
         {
            const F4 band = va1[gr] * vs1[gr] + va2[gr] * (vx - vs2[gr]);
            const F4 low  = vs2[gr] + vg[gr] * band;
            vs1[gr] = vTwo * band - vs1[gr];
            vs2[gr] = vTwo * low  - vs2[gr];
            vSumL += band * vpanL[gr];
            vSumR += band * vpanR[gr];
         }

         float sumL = HorizontalSum(vSumL) * gainScale;
         float sumR = HorizontalSum(vSumR) * gainScale;

         if constexpr (Analog)
         {
            sumL = AnalogDsp::AsymTanh(sumL);
            sumR = AnalogDsp::AsymTanh(sumR);
         }
         else
         {
            sumL = DspMath::SoftCeiling(sumL);
            sumR = DspMath::SoftCeiling(sumR);
         }

         if (out0) out0[i] = DspMath::FlushDenormal(sumL);
         if (out1) out1[i] = DspMath::FlushDenormal(sumR);
      }

      for (int gr = 0; gr < Groups; gr++)
      {
         const int off = gr * 4;
         vs1[gr].Store(s1Mem + off);
         vs2[gr].Store(s2Mem + off);
      }
   }
}

void ResonatorBankKernel::PrepareToPlay(double sampleRate, int /*maxBlockSize*/)
{
   mSampleRate = sampleRate;

   uint32_t state = 0x853c49e6u;
   for (int i = 0; i < kMaxPoles; i++)
   {
      state ^= state << 13;
      state ^= state >> 17;
      state ^= state << 5;
      mScatterOffsets[i] = (float)(state & 0x00FFFFFFu) / 8388608.0f - 1.0f;
   }

   Reset();
}

void ResonatorBankKernel::Reset()
{
   std::memset(mS1, 0, sizeof(mS1));
   std::memset(mS2, 0, sizeof(mS2));
   mFirstBlock = true;
}

void ResonatorBankKernel::PushParams(const AudioEffectNode& node, double sampleRate)
{
   mSampleRate = sampleRate;

   const float rootFreq = std::clamp(node.Param("rootFreq"), 20.0f, 2000.0f);
   const int structure = std::clamp((int)std::round(node.Param("structure")), 0, 3);
   const int numPolesRequested = std::clamp((int)std::round(node.Param("poles")), 1, 16);
   const float decay = std::clamp(node.Param("decay"), 0.05f, 10.0f);
   const float scatter = std::clamp(node.Param("scatter"), 0.0f, 1.0f);
   const float spread = std::clamp(node.Param("spread"), 0.0f, 1.0f);
   const bool analog = node.Param("analog") > 0.5f;
   const float damp = std::clamp(node.Param("damp"), 0.0f, 1.0f);

   // If pole count increased, mark newly activated poles for audio-thread reset
   if (numPolesRequested > mLastPoles)
   {
      uint32_t mask = 0;
      for (int p = mLastPoles; p < numPolesRequested; p++)
         mask |= (1u << p);
      mResetMask.fetch_or(mask, std::memory_order_release);
   }
   mLastPoles = numPolesRequested;

   PoleData tempPoles[kMaxPoles];
   for (int i = 0; i < numPolesRequested; i++)
   {
      float f_i = rootFreq;
      switch (structure)
      {
         case 0: // Harmonic
            f_i = rootFreq * (float)(i + 1);
            break;
         case 1: // Odd
            f_i = rootFreq * (float)(2 * i + 1);
            break;
         case 2: // Chord
         {
            static const int kChordSet[6] = { 0, 7, 12, 16, 19, 24 };
            const int s_i = kChordSet[i % 6] + 12 * (i / 6);
            f_i = rootFreq * powf(2.0f, (float)s_i / 12.0f);
            break;
         }
         case 3: // Metallic
         default:
            f_i = rootFreq * (float)(i + 1) * sqrtf(1.0f + 0.001f * (float)((i + 1) * (i + 1)));
            break;
      }

      f_i *= 1.0f + scatter * mScatterOffsets[i] * 0.05f;
      f_i = std::clamp(f_i, 20.0f, (float)(0.45 * sampleRate));

      // damp: scale this partial's decay time down the further above the
      // root it sits, so a struck object's ring darkens as it dies out
      // instead of every partial ringing the same length. decay_i = decay *
      // (f_root/f_i)^damp - a partial at exactly f_root always keeps the
      // full decay (ratio == 1, exponent irrelevant), and every partial
      // above it decays faster as damp climbs toward 1, at a rate that
      // scales with how many octaves above root it sits rather than a fixed
      // per-partial-index amount, so it keys off the actual frequency ratio
      // (works the same for the Harmonic/Odd/Chord/Metallic structures,
      // whose partials aren't evenly spaced in index). At damp == 0 the
      // exponent is 0 so the ratio term is always 1 and decay_i == decay
      // exactly - bit-identical to before this param existed. Clamped to the
      // node's existing decay floor so high damp + many poles can't produce
      // a zero-length/unstable tail on the highest partials.
      const float freqRatio = std::min(rootFreq / f_i, 1.0f);
      const float decay_i = std::clamp(decay * powf(freqRatio, damp), 0.05f, decay);

      const float q_i = std::clamp(0.4547f * f_i * decay_i, 0.5f, 500.0f);

      const float pos = (numPolesRequested > 1)
         ? ((float)i / (float)(numPolesRequested - 1) - 0.5f) * spread + 0.5f
         : 0.5f;
      float panL = 0.707f, panR = 0.707f;
      DspMath::EqualPowerPan(pos * 2.0f - 1.0f, panL, panR);

      const float g_i = tanf((float)M_PI * f_i / (float)sampleRate);
      const float k_i = 1.0f / q_i;

      // Per-pole normalisation. DspMath::TptSvf's band output peaks at q_i
      // (its unity-peak bandpass is k*band), and with q_i ~ f_i * decay the
      // bank's upper partials rang hundreds of times louder than its root:
      // +8 dB on noise at the defaults, and a mono input leaning 4 dB right
      // because spread pans the high partials there. The band output's
      // white-noise power gain is about pi * f * q / fs, so
      // sqrt(48000 / (pi * f_i * q_i)) gives every pole the same energy -
      // per mode equal for noise, and a hit's energy independent of decay,
      // the same law as ShapeResonatorKernel's modes. Referenced to 48 kHz,
      // not the running rate, so a real signal (fixed spectral density)
      // comes out at the same level at 44.1, 48 or 96 kHz.
      const float norm_i = sqrtf(48000.0f / ((float)M_PI * f_i * q_i));

      tempPoles[i] = { g_i, k_i, panL * norm_i, panR * norm_i };
   }

   // Pole count: uncorrelated per-pole energies add in quadrature.
   const float gainScale = 1.0f / sqrtf((float)numPolesRequested);

   // Seqlock write
   mSeq.fetch_add(1, std::memory_order_release); // now odd
   memcpy(mPolesTarget, tempPoles, sizeof(tempPoles));
   mActivePolesTarget = numPolesRequested;
   mGainScaleTarget = gainScale;
   mAnalogTarget = analog ? 1 : 0;
   mSeq.fetch_add(1, std::memory_order_release); // now even
}

void ResonatorBankKernel::ProcessBlock(const AudioBuffer& in, const AudioBuffer* /*sidechain*/, AudioBuffer& out)
{
   if (out.numFrames <= 0)
      return;

   // Check if any newly activated poles need state reset
   const uint32_t resetMask = mResetMask.exchange(0, std::memory_order_acq_rel);
   if (resetMask != 0)
   {
      for (int p = 0; p < kMaxPoles; p++)
      {
         if (resetMask & (1u << p))
         {
            mS1[p] = 0.0f;
            mS2[p] = 0.0f;
         }
      }
   }

   // Seqlock read
   uint32_t s0, s1;
   PoleData localTargets[kMaxPoles];
   int localActivePoles = mCurrentActivePoles;
   float localGainScale = mCurrentGainScale;
   int localAnalog = mCurrentAnalog;

   do {
      s0 = mSeq.load(std::memory_order_acquire);
      if (s0 & 1u)
      {
         // Mid-write: keep last snapshot
         memcpy(localTargets, mLastSnapshot, sizeof(localTargets));
         break;
      }
      memcpy(localTargets, mPolesTarget, sizeof(localTargets));
      localActivePoles = mActivePolesTarget;
      localGainScale = mGainScaleTarget;
      localAnalog = mAnalogTarget;
      s1 = mSeq.load(std::memory_order_acquire);
   } while (s0 != s1);

   memcpy(mLastSnapshot, localTargets, sizeof(localTargets));
   mCurrentActivePoles = localActivePoles;
   mCurrentAnalog = localAnalog;

   // Handle initial block or jump straight to target on new poles
   if (mFirstBlock)
   {
      for (int p = 0; p < kMaxPoles; p++)
      {
         mCurG[p]    = localTargets[p].g;
         mCurK[p]    = localTargets[p].k;
         mCurPanL[p] = localTargets[p].panL;
         mCurPanR[p] = localTargets[p].panR;
      }
      mCurrentGainScale = localGainScale;
      mFirstBlock = false;
   }

   // If resetMask was set, snap newly activated poles directly
   if (resetMask != 0)
   {
      for (int p = 0; p < kMaxPoles; p++)
      {
         if (resetMask & (1u << p))
         {
            mCurG[p]    = localTargets[p].g;
            mCurK[p]    = localTargets[p].k;
            mCurPanL[p] = localTargets[p].panL;
            mCurPanR[p] = localTargets[p].panR;
         }
      }
   }

   const int numFrames = out.numFrames;
   const int active = std::clamp(localActivePoles, 0, kMaxPoles);
   const int groups = (active + 3) >> 2;
   const int padded = groups << 2;

   // Compute per-sample ramp step and detect steady-state blocks
   alignas(16) float stepG[kMaxPoles];
   alignas(16) float stepK[kMaxPoles];
   alignas(16) float stepPanL[kMaxPoles];
   alignas(16) float stepPanR[kMaxPoles];
   alignas(16) float panLBuf[kMaxPoles];
   alignas(16) float panRBuf[kMaxPoles];

   const float inv = 1.0f / (float)numFrames;
   const float gainStep = (localGainScale - mCurrentGainScale) * inv;
   bool steady = (gainStep == 0.0f);

   for (int p = 0; p < active; p++)
   {
      const float dg  = (localTargets[p].g    - mCurG[p])    * inv;
      const float dk  = (localTargets[p].k    - mCurK[p])    * inv;
      const float dpl = (localTargets[p].panL - mCurPanL[p]) * inv;
      const float dpr = (localTargets[p].panR - mCurPanR[p]) * inv;
      stepG[p]    = dg;
      stepK[p]    = dk;
      stepPanL[p] = dpl;
      stepPanR[p] = dpr;
      panLBuf[p]  = mCurPanL[p];
      panRBuf[p]  = mCurPanR[p];
      if (dg != 0.0f || dk != 0.0f || dpl != 0.0f || dpr != 0.0f)
         steady = false;
   }
   // Zero-pad trailing lanes in the last 4-wide group so inactive lanes contribute 0
   for (int p = active; p < padded; p++)
   {
      mCurG[p]    = 0.0f;
      mCurK[p]    = 1.0f;
      panLBuf[p]  = 0.0f;
      panRBuf[p]  = 0.0f;
      stepG[p]    = 0.0f;
      stepK[p]    = 0.0f;
      stepPanL[p] = 0.0f;
      stepPanR[p] = 0.0f;
   }

   for (int ch = 2; ch < out.numChannels; ch++)
      std::memset(out.channels[ch], 0, (size_t)numFrames * sizeof(float));

   const float* in0 = in.numChannels > 0 ? in.channels[0] : nullptr;
   const float* in1 = in.numChannels > 1 ? in.channels[1] : nullptr;
   float* out0 = out.numChannels > 0 ? out.channels[0] : nullptr;
   float* out1 = out.numChannels > 1 ? out.channels[1] : nullptr;

   const bool analog = (localAnalog != 0);

   if (steady)
   {
      const float gainScale = mCurrentGainScale;
      // A generic lambda rather than a template one: the project is C++17 and MSVC holds to it.
      auto dispatchSteady = [&](auto groupCount) {
         constexpr int G = decltype(groupCount)::value;
         if (analog)
            ProcessSteadyImpl<G, true>(numFrames, in0, in1, out0, out1, mS1, mS2, mCurG, mCurK, panLBuf, panRBuf, gainScale);
         else
            ProcessSteadyImpl<G, false>(numFrames, in0, in1, out0, out1, mS1, mS2, mCurG, mCurK, panLBuf, panRBuf, gainScale);
      };
      switch (groups)
      {
         case 1: dispatchSteady(std::integral_constant<int, 1>{}); break;
         case 2: dispatchSteady(std::integral_constant<int, 2>{}); break;
         case 3: dispatchSteady(std::integral_constant<int, 3>{}); break;
         case 4: dispatchSteady(std::integral_constant<int, 4>{}); break;
         default: break;
      }
      return;
   }

   // Ramping path: 4-wide SIMD parameter ramp + SVF per sample.
   using VoiceSimd::F4;
   constexpr int kMaxGroups = kMaxPoles / 4;
   const F4 vOne(1.0f);
   const F4 vTwo(2.0f);
   F4 vs1[kMaxGroups], vs2[kMaxGroups];
   F4 vg[kMaxGroups], vk[kMaxGroups], vpanL[kMaxGroups], vpanR[kMaxGroups];
   F4 vsg[kMaxGroups], vsk[kMaxGroups], vspl[kMaxGroups], vspr[kMaxGroups];
   for (int gr = 0; gr < groups; gr++)
   {
      const int off = gr * 4;
      vs1[gr]   = F4::Load(mS1 + off);
      vs2[gr]   = F4::Load(mS2 + off);
      vg[gr]    = F4::Load(mCurG + off);
      vk[gr]    = F4::Load(mCurK + off);
      vpanL[gr] = F4::Load(panLBuf + off);
      vpanR[gr] = F4::Load(panRBuf + off);
      vsg[gr]   = F4::Load(stepG + off);
      vsk[gr]   = F4::Load(stepK + off);
      vspl[gr]  = F4::Load(stepPanL + off);
      vspr[gr]  = F4::Load(stepPanR + off);
   }

   float gainScale = mCurrentGainScale;
   for (int i = 0; i < numFrames; i++)
   {
      const float x = in1 ? (in0[i] + in1[i]) * 0.5f : (in0 ? in0[i] : 0.0f);
      const F4 vx(x);
      F4 vSumL(0.0f), vSumR(0.0f);

      for (int gr = 0; gr < groups; gr++)
      {
         vg[gr]    += vsg[gr];
         vk[gr]    += vsk[gr];
         vpanL[gr] += vspl[gr];
         vpanR[gr] += vspr[gr];

         const F4 a1   = vOne / (vOne + vg[gr] * (vg[gr] + vk[gr]));
         const F4 a2   = vg[gr] * a1;
         const F4 band = a1 * vs1[gr] + a2 * (vx - vs2[gr]);
         const F4 low  = vs2[gr] + vg[gr] * band;
         vs1[gr] = vTwo * band - vs1[gr];
         vs2[gr] = vTwo * low  - vs2[gr];
         vSumL += band * vpanL[gr];
         vSumR += band * vpanR[gr];
      }

      gainScale += gainStep;
      float sumL = HorizontalSum(vSumL) * gainScale;
      float sumR = HorizontalSum(vSumR) * gainScale;

      if (analog)
      {
         sumL = AnalogDsp::AsymTanh(sumL);
         sumR = AnalogDsp::AsymTanh(sumR);
      }
      else
      {
         sumL = DspMath::SoftCeiling(sumL);
         sumR = DspMath::SoftCeiling(sumR);
      }

      if (out0) out0[i] = DspMath::FlushDenormal(sumL);
      if (out1) out1[i] = DspMath::FlushDenormal(sumR);
   }

   mCurrentGainScale = gainScale;
   for (int gr = 0; gr < groups; gr++)
   {
      const int off = gr * 4;
      vg[gr].Store(mCurG + off);
      vk[gr].Store(mCurK + off);
      vpanL[gr].Store(mCurPanL + off);
      vpanR[gr].Store(mCurPanR + off);
      vs1[gr].Store(mS1 + off);
      vs2[gr].Store(mS2 + off);
   }
}
