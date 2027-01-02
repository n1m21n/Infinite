#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>
#include <vector>

#include "IEffectKernel.h"
#include "SwitchFade.h"
#include "audio/DspMath.h"
#include "audio/MeterRing.h"
#include "audio/MusicTime.h"
#include "audio/ParamMailbox.h"
#include "audio/dsp/FilterModels.h"
#include "audio/dsp/MinPhaseOversampler.h"
#include "core/Transport.h"

// Audio Filter's kernel: up to 4 bands in series, each one of 12 types.
// docs/plans/audio/P3c-P3a2-design.md §1.1:
//   - LP/HP slopes (12/24/36 dB) are cascaded 12 dB DspMath::TptSvf stages,
//     per Vadim Zavalishin's "The Art of VA Filter Design" (already the
//     primitive DspMath.h implements it from).
//   - BP/Notch/Low Shelf/High Shelf/Peak/All-pass are single-stage
//     DspMath::Biquad, per Robert Bristow-Johnson's Audio EQ Cookbook (again,
//     already what DspMath::Biquad implements).
// Both primitives already live in this tree's DspMath.h from an earlier
// session; this kernel is the first thing to drive them from a real node.
namespace AudioFilterDsp
{
   enum FilterType
   {
      kLP12 = 0, kLP24, kLP36,
      kHP12, kHP24, kHP36,
      kBP, kNotch, kLowShelf, kHighShelf, kPeak, kAllpass,
      kCombPos, kCombNeg,
      kLadder, kMs20, kDiode, // analogue models, FilterModels.h (v0.6 2.25)
      kNumFilterTypes
   };

   inline const char* const* TypeNames()
   {
      static const char* const kNames[kNumFilterTypes] = {
         "lp 12", "lp 24", "lp 36",
         "hp 12", "hp 24", "hp 36",
         "bp", "notch", "low shelf", "high shelf", "peak", "all-pass",
         "comb +", "comb -",
         "ladder", "ms-20", "diode"
      };
      return kNames;
   }

   inline const char* TypeName(int type)
   {
      return (type >= 0 && type < kNumFilterTypes) ? TypeNames()[type] : TypeNames()[kLP24];
   }

   inline const std::vector<std::string>& TypeList()
   {
      static std::vector<std::string> list;
      if (list.empty())
         for (int i = 0; i < kNumFilterTypes; i++)
            list.push_back(TypeNames()[i]);
      return list;
   }

   // Cascaded 12 dB/octave SVF stages: 1, 2 or 3. 0 for the biquad types,
   // which are always a single stage - the render path branches on this, not
   // on the type directly, matching SynthModes::FilterStages' reasoning.
   inline int SvfStageCount(int type)
   {
      switch (type)
      {
         case kLP12: case kHP12: return 1;
         case kLP24: case kHP24: return 2;
         case kLP36: case kHP36: return 3;
         default: return 0;
      }
   }

   inline bool IsSvf(int type) { return SvfStageCount(type) > 0; }

   // Damping k (= 1/Q) of stage `stage` of a `stages`-deep SVF cascade. The
   // stages are the Butterworth pole pairs of the whole 12/24/36 dB slope,
   // so at q 0.707 every slope is -3 dB at the cutoff (the same Q on every
   // stage put LP24 at -6 dB, LP36 at -9 dB). Only the last, highest-Q pair
   // takes the resonance, scaled so the cascade's gain at the cutoff is q
   // for every slope (the product of the Butterworth Qs is 0.707) - the same
   // peak a 12 dB filter has, where q on each stage squared or cubed it.
   inline float SvfStageK(int stages, int stage, float q)
   {
      static constexpr float kButterworthQ[3][3] = {
         { 0.70710678f, 0.0f, 0.0f },
         { 0.54119610f, 1.30656296f, 0.0f },
         { 0.51763809f, 0.70710678f, 1.93185165f },
      };
      stages = std::clamp(stages, 1, 3);
      stage = std::clamp(stage, 0, stages - 1);
      float stageQ = kButterworthQ[stages - 1][stage];
      if (stage == stages - 1)
         stageQ *= std::max(0.01f, q) / 0.70710678f;
      return 1.0f / std::max(0.01f, stageQ);
   }
   inline bool IsHighpass(int type) { return type == kHP12 || type == kHP24 || type == kHP36; }
   inline bool UsesGain(int type) { return type == kLowShelf || type == kHighShelf || type == kPeak; }
   inline bool IsComb(int type) { return type == kCombPos || type == kCombNeg; }
   inline bool CombIsNegative(int type) { return type == kCombNeg; }

   // The analogue models: FilterModels::Model for one of them, else -1.
   inline int ModelOf(int type)
   {
      switch (type)
      {
         case kLadder: return FilterModels::kModelLadder;
         case kMs20: return FilterModels::kModelMs20;
         case kDiode: return FilterModels::kModelDiode;
         default: return -1;
      }
   }
   inline bool IsModel(int type) { return ModelOf(type) >= 0; }

   // q onto a model's resonance: the default 0.707 is none, q 10 is the
   // self-oscillation threshold, and the top of the knob sings (1.1, the
   // same ceiling Analog's resonance knob reaches).
   inline float ModelResonance(float q) { return std::clamp((q - 0.70710678f) / (10.0f - 0.70710678f), 0.0f, 1.1f); }

   // The models run at twice the device rate (MinPhaseOversampler), so their
   // tanh stages and self-oscillation near the top keep clear of Nyquist.
   constexpr int kModelOversample = 2;
   // Configures a scratch Biquad for one of the non-SVF types. Shared by the
   // kernel's main-thread coefficient push and by MagnitudeDb below, so the
   // two can never compute a different filter for the same params.
   inline void ConfigureBiquad(DspMath::Biquad& bq, int type, double freq, double q, double gainDb,
                               double sampleRate)
   {
      switch (type)
      {
         case kBP: bq.SetBandpass(freq, q, sampleRate); break;
         case kNotch: bq.SetNotch(freq, q, sampleRate); break;
         case kLowShelf: bq.SetLowShelf(freq, q, gainDb, sampleRate); break;
         case kHighShelf: bq.SetHighShelf(freq, q, gainDb, sampleRate); break;
         case kPeak: bq.SetPeaking(freq, q, gainDb, sampleRate); break;
         case kAllpass: bq.SetAllpass(freq, q, sampleRate); break;
         default: bq.SetAllpass(freq, q, sampleRate); break;
      }
   }

   // Magnitude response, in dB, of one band at `evalHz`, evaluated from the
   // transfer function of a *scratch* instance of the same primitive the
   // kernel uses, never the live AudioNode (per audio-node-ui-system.md
   // §3f/§3). Used by both the response-curve visualizer (main.cpp) and the
   // DSP test fixture, so there is exactly one definition of "the analytic
   // response" to compare the running kernel against.
   //
   // Both primitives are linear and time-invariant, so this is the settled
   // steady-state gain a sine at evalHz sees - what this function used to
   // measure by running up to 8000 samples of a sine through the scratch
   // instance per point. That simulation cost up to ~15 ms per 160-point
   // curve and, with modulated filters on the canvas, was the whole of B3's
   // slow-frame tail (docs/plans/perf/README.md, Block 2).
   //   TptSvf: the bilinear transform of the analog SVF with prewarped g, so
   //   on the unit circle s = j*tan(pi*f/fs)/g and one stage is
   //   LP 1/(1 - W^2 + j*k*W), HP W^2/(same), W = tan(pi*evalHz/fs)/g.
   //   Biquad: H(z) = (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2) at
   //   z = e^(j*w), from the scratch instance's own coefficients.
   inline float MagnitudeDb(int type, float freqHz, float q, float gainDb, float evalHz, double sampleRate,
                            bool oldSound = false)
   {
      if (evalHz <= 0.0f || sampleRate <= 0.0)
         return 0.0f;

      if (IsComb(type) && !oldSound)
      {
         int whole = 2;
         float a = 0.0f;
         DspMath::CombFilter::TunedDelay(freqHz, CombIsNegative(type), sampleRate, whole, a);
         const double g = (CombIsNegative(type) ? -1.0 : 1.0) * DspMath::CombFeedbackFromQ(q);
         const std::complex<double> z1 = std::polar(1.0, -2.0 * M_PI * (double)evalHz / sampleRate);
         const std::complex<double> ap = ((double)a + z1) / (1.0 + (double)a * z1);
         const double denom = std::norm(1.0 - g * ap * std::pow(z1, whole));
         return (float)(-10.0 * log10(std::max(1e-9, denom)));
      }
      if (IsComb(type))
      {
         return DspMath::CombMagnitudeDb(freqHz, DspMath::CombFeedbackFromQ(q), CombIsNegative(type),
                                          evalHz, sampleRate);
      }

      double magSq = 1.0;
      if (IsModel(type))
      {
         // The small-signal response; the oversampler is flat below 20 kHz.
         const int model = ModelOf(type);
         const double osRate = sampleRate * kModelOversample;
         const float g = FilterModels::CutoffToG(model, freqHz, osRate, 0.45f * (float)sampleRate);
         const float res = ModelResonance(q);
         const double W = tan(M_PI * std::min((double)evalHz, 0.4999 * osRate) / osRate) /
                          std::max(1e-12, (double)g);
         const double makeup = FilterModels::MakeupGain(model, res);
         magSq = std::norm(FilterModels::LinearResponse(model, W, FilterModels::KFromResonance(model, res))) *
                 makeup * makeup;
      }
      else if (IsSvf(type))
      {
         DspMath::TptSvf svf;
         svf.SetSampleRate(sampleRate);
         svf.SetCutoff(freqHz, q);
         const double w = tan(M_PI * std::min((double)evalHz, 0.4999 * sampleRate) / (double)svf.sampleRate) /
                          std::max(1e-12, (double)svf.g);
         const int stages = SvfStageCount(type);
         for (int s = 0; s < stages; s++)
         {
            const double re = 1.0 - w * w, im = (double)SvfStageK(stages, s, q) * w;
            double stageSq = 1.0 / std::max(1e-300, re * re + im * im);
            if (IsHighpass(type))
               stageSq *= w * w * w * w;
            magSq *= stageSq;
         }
      }
      else
      {
         DspMath::Biquad bq;
         ConfigureBiquad(bq, type, freqHz, q, gainDb, sampleRate);
         const double w = 2.0 * M_PI * (double)evalHz / sampleRate;
         const double c1 = cos(w), s1 = sin(w), c2 = cos(2.0 * w), s2 = sin(2.0 * w);
         const double nr = bq.b0 + bq.b1 * c1 + bq.b2 * c2, ni = -(bq.b1 * s1 + bq.b2 * s2);
         const double dr = 1.0 + bq.a1 * c1 + bq.a2 * c2, di = -(bq.a1 * s1 + bq.a2 * s2);
         magSq = (nr * nr + ni * ni) / std::max(1e-300, dr * dr + di * di);
      }
      return (float)(10.0 * log10(std::max(1e-18, magSq)));
   }
}

// AudioEffectNode's kernel for the Audio Filter node: one filter, one type.
// See IEffectKernel.h for the PushParams/ProcessBlock split this obeys.
class AudioFilterKernel : public IEffectKernel
{
public:
   static constexpr int kMaxChannels = 8;
   static constexpr int kStages = 3;
   static constexpr int kCoeffsPerStage = 5; // b0,b1,b2,a1,a2 (SVF only uses slots 0,1 as g,k)
   static constexpr int kOutputGainSlot = kStages * kCoeffsPerStage;
   // Raw freq/Q/gain are pushed too (not just the precomputed coeffs above) so
   // ProcessBlock can recompute coefficients per-sample when the envelope
   // knob is in use - the fast path (envAmount == 0) still just applies the
   // precomputed coeffs and never touches these.
   static constexpr int kFreqSlot = kOutputGainSlot + 1;
   static constexpr int kQSlot = kFreqSlot + 1;
   static constexpr int kGainSlot = kQSlot + 1;
   static constexpr int kEnvAmountSlot = kGainSlot + 1;
   // Free-Hz rate for the internal LFO (§"envAmount" above) - only read while
   // `sync` is off, same free-Hz-vs-tempo-synced split as Chorus/Flanger/
   // Phaser/Tremolo's own `rate` slot.
   static constexpr int kRateSlot = kEnvAmountSlot + 1;
   // Input gain into the analogue models (1 + 15 drive), undone after them
   // so the small-signal level stays where the response curve draws it.
   static constexpr int kDriveSlot = kRateSlot + 1;

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate;
      mMailbox.PrepareToPlay(sampleRate);
      for (auto& stage : mSvf)
         for (auto& svf : stage)
            svf.SetSampleRate(sampleRate);
      mOversampler.Prepare(AudioFilterDsp::kModelOversample, sampleRate);
      mSwitch.Prepare(sampleRate);
      Reset();
   }

   void ResetFilterState()
   {
      for (auto& stage : mSvf)
         for (auto& svf : stage)
            svf.Reset();
      for (auto& bq : mBiquad)
         bq.Reset();
      for (auto& comb : mComb)
         comb.Reset();
      for (auto& m : mModels)
         m.Reset();
      mOversampler.Reset();
   }

   void Reset() override
   {
      ResetFilterState();
      mSwitch.Reset();
      mLfoPhase = 0.0;
      mBiquadFreqSlew = 1000.0f;
      mEnvPrimed = false;
      mLastSvfType = -1;
      mLastBqType = -1;
   }

   void PushParams(const AudioEffectNode& node, double sampleRate) override;

   bool SupportsAudioRateMod() const override { return true; }
   bool SupportsMultichannel() const override { return true; }

   void ProcessBlock(const AudioBuffer& in, const AudioBuffer* sidechain, AudioBuffer& out) override
   {
      ProcessBlockWithMod(in, sidechain, out, AudioMod::BlockView());
   }

   void ProcessBlockWithMod(const AudioBuffer& in, const AudioBuffer* /*sidechain*/, AudioBuffer& out,
                            const AudioMod::BlockView& mod) override
   {
      const int numChannels = std::min({ in.numChannels, out.numChannels, kMaxChannels });
      const bool oldSound = mOldSound.load(std::memory_order_relaxed) != 0;
      const bool sync = mSync.load(std::memory_order_relaxed) != 0;
      const int rateDiv = mRateDiv.load(std::memory_order_relaxed);
      float lastLfoOut = 0.0f;
      const float envCoef = expf(-1.0f / (float)(mSampleRate * 0.02));
      const float slewCoef = expf(-1.0f / (float)(mSampleRate * 0.005));
      const float maxFreqHz = (float)mSampleRate * 0.48f;

      const float* freqModBuf = mod.Active() ? mod.BufferFor(mFreqParam.load(std::memory_order_relaxed)) : nullptr;
      const float* qModBuf = mod.Active() ? mod.BufferFor(mQParam.load(std::memory_order_relaxed)) : nullptr;
      const float* gainModBuf = mod.Active() ? mod.BufferFor(mGainParam.load(std::memory_order_relaxed)) : nullptr;
      const float* outGainModBuf = mod.Active() ? mod.BufferFor(mOutGainParam.load(std::memory_order_relaxed)) : nullptr;
      const float* envAmtModBuf = mod.Active() ? mod.BufferFor(mEnvAmountParam.load(std::memory_order_relaxed)) : nullptr;
      const float* rateModBuf = mod.Active() ? mod.BufferFor(mRateParam.load(std::memory_order_relaxed)) : nullptr;
      const float* driveModBuf = mod.Active() ? mod.BufferFor(mDriveParam.load(std::memory_order_relaxed)) : nullptr;
      const bool hasFilterMod = (freqModBuf != nullptr || qModBuf != nullptr || gainModBuf != nullptr);

      for (int i = 0; i < out.numFrames; i++)
      {
         float envAmount;
         if (envAmtModBuf != nullptr)
         {
            envAmount = std::clamp(envAmtModBuf[i], -1.0f, 1.0f);
            mEnvSmooth = envAmount;
            mEnvPrimed = true;
         }
         else
         {
            // envAmount is octaves of sweep (x4), so the mailbox's 5 ms ramp
            // moved the cutoff up to 3.2 octaves in 5 ms on a 30% -> 70% knob
            // step: a +17 dB transient (F13). A 20 ms glide on the depth alone,
            // primed to the knob on the first sample so a loaded patch does not
            // sweep in.
            const float envTarget = mMailbox.SmoothedValue(kEnvAmountSlot);
            if (!mEnvPrimed)
            {
               mEnvSmooth = envTarget;
               mEnvPrimed = true;
            }
            mEnvSmooth = envTarget + envCoef * (mEnvSmooth - envTarget);
            envAmount = mEnvSmooth;
         }
         const bool envActive = std::fabs(envAmount) > 1.0e-4f;

         // The internal sweep LFO always advances, active or not, so
         // re-engaging `env` later resumes from a live phase instead of a
         // phase frozen at whatever it last was.
         float rateHz;
         if (sync)
         {
            const double bpm = std::max(1.0, (double)Transport::Instance().Tempo());
            rateHz = (float)MusicTime::HzForRateDivision((MusicTime::RateDivision)rateDiv, bpm);
         }
         else
         {
            rateHz = std::max(0.0f, rateModBuf != nullptr ? rateModBuf[i] : mMailbox.SmoothedValue(kRateSlot));
         }
         mLfoPhase += (double)rateHz / mSampleRate;
         if (mLfoPhase >= 1.0)
            mLfoPhase -= floor(mLfoPhase);
         const float lfoOut = DspMath::FastSinCycles((float)mLfoPhase);
         lastLfoOut = lfoOut;

         const float outGainDb = outGainModBuf != nullptr ? outGainModBuf[i] : mMailbox.SmoothedValue(kOutputGainSlot);
         const float outputGain = mOutGainCache.Get(outGainDb);

         // The coefficient slots mean something different for each type (an
         // SVF's g and k, a biquad's b0..a2), so a new type read with the old
         // numbers ran away to 1e38. They are read first and the type second
         // (PushParams stores the type first), and while the old type fades
         // out its last coefficients are held.
         // Comb and the analogue models do not use the slots.
         const bool readSlots = !mSwitch.Primed() || (!AudioFilterDsp::IsComb(mSwitch.Active()) &&
                                                      !AudioFilterDsp::IsModel(mSwitch.Active()));
         float fast[kStages][kCoeffsPerStage] = {};
         if (readSlots)
            for (int s = 0; s < kStages; s++)
               for (int c = 0; c < kCoeffsPerStage; c++)
                  fast[s][c] = mMailbox.SmoothedValue(s * kCoeffsPerStage + c);
         const int target = mType.load(std::memory_order_acquire);
         if (mSwitch.Tick(target))
         {
            ResetFilterState();
            for (int s = 0; s < kStages; s++)
               for (int c = 0; c < kCoeffsPerStage; c++)
               {
                  mMailbox.SnapToTarget(s * kCoeffsPerStage + c);
                  fast[s][c] = mMailbox.SmoothedValue(s * kCoeffsPerStage + c);
               }
         }
         const int type = mSwitch.Active();
         const bool held = type != target;
         if (!held && (readSlots || (!AudioFilterDsp::IsComb(type) && !AudioFilterDsp::IsModel(type))))
            std::copy(&fast[0][0], &fast[0][0] + kStages * kCoeffsPerStage, &mHeld[0][0]);
         const float gain = outputGain * mSwitch.Gain();

         // Comb has no biquad/SVF coefficients to precompute - it's a delay
         // line with feedback, so it always reads its raw freq/Q slots
         // itself and skips the coeffs block below entirely.
         if (AudioFilterDsp::IsComb(type))
         {
            const float freq = freqModBuf != nullptr ? freqModBuf[i] : mMailbox.SmoothedValue(kFreqSlot);
            const float q = std::clamp(qModBuf != nullptr ? qModBuf[i] : mMailbox.SmoothedValue(kQSlot), 0.1f, 18.0f);
            float freqMod = std::clamp(freq, 20.0f, maxFreqHz);
            if (envActive)
            {
               const float totalOctaves = envAmount * lfoOut * 4.0f;
               freqMod = std::clamp(freqMod * powf(2.0f, totalOctaves), 20.0f, maxFreqHz);
            }
            const bool negative = AudioFilterDsp::CombIsNegative(type);
            // Tuned to a fraction of a sample only while the pitch rests. Under
            // the LFO or a modulator it is the whole-sample comb: the fraction
            // means nothing there, and its filter ticks at each sample boundary.
            const bool whole = oldSound || envActive || freqModBuf != nullptr;
            const float fbAmount = DspMath::CombFeedbackFromQ(q);
            for (int ch = 0; ch < numChannels; ch++)
            {
               const float s = in.channels[ch][i] + 1.0e-20f;
               if (whole)
               {
                  mComb[ch].SetParams(freqMod, fbAmount, negative, mSampleRate);
                  out.channels[ch][i] = mComb[ch].Process(s) * gain;
               }
               else
               {
                  mComb[ch].SetParamsTuned(freqMod, fbAmount, negative, mSampleRate);
                  out.channels[ch][i] = mComb[ch].ProcessTuned(s) * gain;
               }
            }
            continue;
         }

         // The analogue models solve their own coefficients from g and k each
         // sample, at the oversampled rate.
         if (AudioFilterDsp::IsModel(type))
         {
            const int model = AudioFilterDsp::ModelOf(type);
            const float freq = freqModBuf != nullptr ? freqModBuf[i] : mMailbox.SmoothedValue(kFreqSlot);
            const float q = std::clamp(qModBuf != nullptr ? qModBuf[i] : mMailbox.SmoothedValue(kQSlot), 0.1f, 18.0f);
            const float res = AudioFilterDsp::ModelResonance(q);
            float freqMod = std::clamp(freq, 20.0f, maxFreqHz);
            if (envActive)
               freqMod = std::clamp(freqMod * powf(2.0f, envAmount * lfoOut * 4.0f), 20.0f, maxFreqHz);
            const float g = FilterModels::CutoffToG(model, freqMod, mSampleRate * AudioFilterDsp::kModelOversample,
                                                    maxFreqHz);
            const float k = FilterModels::KFromResonance(model, res);
            const float driveVal = driveModBuf != nullptr ? driveModBuf[i] : mMailbox.SmoothedValue(kDriveSlot);
            const float inGain = 1.0f + 15.0f * std::clamp(driveVal, 0.0f, 1.0f);
            const float outGain = gain * FilterModels::MakeupGain(model, res) / inGain;
            for (int ch = 0; ch < numChannels; ch++)
            {
               float os[AudioFilterDsp::kModelOversample];
               mOversampler.Up(ch, (in.channels[ch][i] + 1.0e-20f) * inGain, os);
               for (float& v : os)
                  v = mModels[ch].Process(model, v, g, k);
               out.channels[ch][i] = mOversampler.Down(ch, os) * outGain;
            }
            continue;
         }

         float coeffs[kStages][kCoeffsPerStage];
         if (!envActive && !hasFilterMod)
         {
            // Fast path: precomputed, smoothed coefficients from PushParams -
            // unchanged behaviour for every unmodulated patch.
            std::copy(&mHeld[0][0], &mHeld[0][0] + kStages * kCoeffsPerStage, &coeffs[0][0]);
            mBiquadFreqSlew = mMailbox.SmoothedValue(kFreqSlot);
         }
         else
         {
            // Audio-thread coefficient update: consumes per-sample AudioMod
            // control buffers (true audio-rate FM / snappy envelopes) and/or
            // the internal sweep LFO, with coefficient hoisting when settled.
            const float freq = freqModBuf != nullptr ? freqModBuf[i] : mMailbox.SmoothedValue(kFreqSlot);
            const float q = std::clamp(qModBuf != nullptr ? qModBuf[i] : mMailbox.SmoothedValue(kQSlot), 0.1f, 18.0f);
            const float gainDb = gainModBuf != nullptr ? gainModBuf[i] : mMailbox.SmoothedValue(kGainSlot);
            const float totalOctaves = envActive ? envAmount * lfoOut * 4.0f : 0.0f;
            const float freqMod = std::clamp(
               envActive ? freq * powf(2.0f, totalOctaves) : freq, 20.0f, maxFreqHz);

            if (AudioFilterDsp::IsSvf(type))
            {
               const int stages = AudioFilterDsp::SvfStageCount(type);
               if (type != mLastSvfType || freqMod != mLastSvfFreq || q != mLastSvfQ)
               {
                  mLastSvfType = type;
                  mLastSvfFreq = freqMod;
                  mLastSvfQ = q;
                  mLastSvfG = tanf((float)M_PI * freqMod / (float)mSampleRate);
                  for (int s = 0; s < stages; s++)
                     mLastSvfK[s] = AudioFilterDsp::SvfStageK(stages, s, q);
               }
               for (int s = 0; s < stages; s++)
               {
                  coeffs[s][0] = mLastSvfG;
                  coeffs[s][1] = mLastSvfK[s];
               }
            }
            else
            {
               // Under direct audio-rate modulation (AudioMod), follow the
               // per-sample cutoff directly without a 5 ms slew so fast FM
               // and snappy pluck envelopes stay sharp. For the internal LFO
               // alone, keep the existing 5 ms slew.
               float bqFreq;
               if (freqModBuf != nullptr)
               {
                  bqFreq = freqMod;
                  mBiquadFreqSlew = freqMod;
               }
               else
               {
                  mBiquadFreqSlew = freqMod + slewCoef * (mBiquadFreqSlew - freqMod);
                  bqFreq = std::clamp(mBiquadFreqSlew, 20.0f, maxFreqHz);
               }

               if (type != mLastBqType || bqFreq != mLastBqFreq || q != mLastBqQ || gainDb != mLastBqGain)
               {
                  mLastBqType = type;
                  mLastBqFreq = bqFreq;
                  mLastBqQ = q;
                  mLastBqGain = gainDb;
                  DspMath::Biquad bq;
                  AudioFilterDsp::ConfigureBiquad(bq, type, bqFreq, q, gainDb, mSampleRate);
                  mLastBqCoeffs[0] = bq.b0;
                  mLastBqCoeffs[1] = bq.b1;
                  mLastBqCoeffs[2] = bq.b2;
                  mLastBqCoeffs[3] = bq.a1;
                  mLastBqCoeffs[4] = bq.a2;
               }
               for (int c = 0; c < kCoeffsPerStage; c++)
                  coeffs[0][c] = mLastBqCoeffs[c];
            }
         }

         for (int ch = 0; ch < numChannels; ch++)
         {
            // Tiny bias away from exact zero before the recursive stages -
            // the resonant ring-down that would otherwise decay toward a true
            // zero and hit denormal territory (§0.5's per-kernel guard,
            // alongside the engine's own FTZ/DAZ).
            float s = in.channels[ch][i] + 1.0e-20f;

            if (AudioFilterDsp::IsSvf(type))
            {
               const int stages = AudioFilterDsp::SvfStageCount(type);
               const bool hp = AudioFilterDsp::IsHighpass(type);
               for (int st = 0; st < stages; st++)
               {
                  DspMath::TptSvf& svf = mSvf[st][ch];
                  svf.g = coeffs[st][0];
                  svf.k = coeffs[st][1];
                  DspMath::TptSvf::Outputs o = svf.Process(s);
                  s = hp ? o.high : o.low;
               }
            }
            else
            {
               DspMath::Biquad& bq = mBiquad[ch];
               bq.b0 = coeffs[0][0];
               bq.b1 = coeffs[0][1];
               bq.b2 = coeffs[0][2];
               bq.a1 = coeffs[0][3];
               bq.a2 = coeffs[0][4];
               s = bq.Process(s);
            }

            out.channels[ch][i] = s * gain;
         }
      }

      // Publish once per block, not once per sample: mLfoMeter previously
      // wrote every sample (44.1k+/sec), which fills the 4096-entry
      // MeterRing in well under a second while DrawAudioFilterVisualizer's
      // ExtraMeterValue readback only drains up to kMaxExtraMeterValues (4)
      // entries per UI frame (~240/sec at 60fps). Once full, MeterRing::Write
      // silently drops samples until the reader makes room, so the initial
      // ~4096-sample backlog - itself only ~93ms of real audio time - took
      // the UI ~17 seconds of frames to page through, during which
      // consecutive entries were microseconds apart and the yellow sweep
      // overlay read as frozen. That read as "doesn't animate until I nudge
      // a knob," but a knob nudge did nothing to it directly; the backlog
      // was just still draining. Writing once per block (same discipline
      // DynamicsKernel's mGrMeter already uses for its GR-bar dot) keeps the
      // ring shallow so the UI reads a near-current value every frame.
      mLfoMeter.Write(&lastLfoOut, 1);
   }

   // The models' oversampler round trip; every other type has none.
   int LatencySamples() const override
   {
      return AudioFilterDsp::IsModel(mType.load(std::memory_order_relaxed)) ? mOversampler.Latency() : 0;
   }
   int MaxLatencySamples() const override { return mOversampler.Latency(); }

   // Kernel-published LFO output (-1..1), read by DrawAudioFilterVisualizer
   // via AudioEffectNode::ExtraMeterValue(0) so the response curve can
   // animate the live sweep in sync with the audio-thread LFO - same
   // MeterRing discipline DynamicsKernel uses for its GR-bar readout, not a
   // new cross-thread mechanism.
   MeterRing* ExtraMeter() override { return &mLfoMeter; }

private:
   ParamMailbox mMailbox;
   DspMath::DbLinCache mOutGainCache; // output gain dB -> linear: powf only when the knob moves
   double mSampleRate = 44100.0;

   std::atomic<int> mType {};
   std::atomic<int> mOldSound { 0 };
   SwitchFade mSwitch; // the filter type running now
   float mHeld[kStages][kCoeffsPerStage] = {}; // its last precomputed coefficients
   std::atomic<int> mSync {};
   std::atomic<int> mRateDiv { MusicTime::kQuarter };
   // EffectDef param indices (resolved in PushParams for AudioMod lookup).
   std::atomic<int> mFreqParam { -1 };
   std::atomic<int> mQParam { -1 };
   std::atomic<int> mGainParam { -1 };
   std::atomic<int> mOutGainParam { -1 };
   std::atomic<int> mEnvAmountParam { -1 };
   std::atomic<int> mRateParam { -1 };
   std::atomic<int> mDriveParam { -1 };
   // Audio-thread coefficient caches (hoist trig when settled).
   int mLastSvfType = -1;
   float mLastSvfFreq = 0.0f;
   float mLastSvfQ = 0.0f;
   float mLastSvfG = 0.0f;
   float mLastSvfK[kStages] = {};
   int mLastBqType = -1;
   float mLastBqFreq = 0.0f;
   float mLastBqQ = 0.0f;
   float mLastBqGain = 0.0f;
   float mLastBqCoeffs[kCoeffsPerStage] = {};

   DspMath::TptSvf mSvf[kStages][kMaxChannels];
   DspMath::Biquad mBiquad[kMaxChannels];
   DspMath::CombFilter mComb[kMaxChannels];
   FilterModels::Bank<float> mModels[kMaxChannels];
   MinPhaseOversampler mOversampler;
   // Free-running sweep LFO phase, 0..1 - see the `envAmount`/kRateSlot
   // comments above.
   double mLfoPhase = 0.0;
   MeterRing mLfoMeter;
   // Slew-limits the cutoff feeding the biquad branch under modulation - see
   // ProcessBlock's comment at the biquad recompute for why.
   float mBiquadFreqSlew = 1000.0f;
   float mEnvSmooth = 0.0f; // envAmount after its 20 ms glide (ProcessBlock)
   bool mEnvPrimed = false;
};
