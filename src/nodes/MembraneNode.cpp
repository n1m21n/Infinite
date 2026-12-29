#include "MembraneNode.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

#include "audio/AudioBuffer.h"
#include "audio/AudioNode.h"
#include "audio/DspMath.h"
#include "audio/NoteEventQueue.h"
#include "audio/ParamMailbox.h"

namespace
{
   enum SmoothedParam
   {
      kParamPosition = 0,
      kParamTension,
      kParamTone,
      kParamDecay,
      kParamDamp,
      kParamBody,
      kParamVolume,
   };

   constexpr int kModes = 14;
   constexpr double kTwoPi = 6.28318530717958647692;
   constexpr int kChunk = 16; // update pitch-glide rotating phasors every 16 samples (~0.33 ms @ 48 kHz)

   // Cylindrical Bessel function J_m(x) by power series (converges rapidly for x <= 14).
   double BesselJ(int m, double x)
   {
      double fact = 1.0;
      for (int i = 2; i <= m; i++)
         fact *= (double)i;
      const double halfX = 0.5 * x;
      double term = std::pow(halfX, m) / fact;
      double sum = term;
      const double negSq = -(halfX * halfX);
      for (int k = 1; k < 64; k++)
      {
         term *= negSq / ((double)k * (double)(k + m));
         sum += term;
         if (std::fabs(term) < 1e-12 * (std::fabs(sum) + 1e-30))
            break;
      }
      return sum;
   }

   struct ModeSpec
   {
      float ratio;   // f / f0
      float gain;    // nominal excitation weight before radial J_m factor
      float dampMul; // relative damping multiplier
      int m;         // nodal diameters (for J_m(j_{m,n} * r) radial weighting)
      float jmn;     // Bessel zero used for radial node pattern
      float split;   // fractional doublet split for shimmering shells (handpan/timpani)
   };

   // Exact circular membrane Bessel zeros j_{m,n}/j_{0,1} (Rayleigh 1894; Fletcher & Rossing ch. 3).
   constexpr ModeSpec kTomModes[kModes] = {
      { 1.0000f, 1.00f, 1.00f, 0,  2.4048f, 0.0000f },
      { 1.5933f, 0.82f, 1.25f, 1,  3.8317f, 0.0012f },
      { 2.1355f, 0.66f, 1.55f, 2,  5.1356f, 0.0014f },
      { 2.2954f, 0.56f, 1.70f, 0,  5.5201f, 0.0000f },
      { 2.6531f, 0.50f, 1.95f, 3,  6.3802f, 0.0016f },
      { 2.9173f, 0.42f, 2.15f, 1,  7.0156f, 0.0015f },
      { 3.1555f, 0.36f, 2.35f, 4,  7.5883f, 0.0018f },
      { 3.5001f, 0.30f, 2.60f, 2,  8.4172f, 0.0016f },
      { 3.5985f, 0.24f, 2.75f, 0,  8.6537f, 0.0000f },
      { 3.6475f, 0.22f, 2.85f, 5,  8.7715f, 0.0018f },
      { 4.0589f, 0.18f, 3.15f, 3,  9.7610f, 0.0015f },
      { 4.2304f, 0.14f, 3.35f, 1, 10.1735f, 0.0014f },
      { 4.6010f, 0.11f, 3.65f, 4, 11.0647f, 0.0016f },
      { 4.8319f, 0.09f, 3.85f, 2, 11.6198f, 0.0015f },
   };

   // Air-loaded timpani kettle drum (Christian, Davis & Tubis 1984; Rossing 1982):
   // preferred (m,1) modes align near 1.00 : 1.50 : 1.98 : 2.44 : 2.91 : 3.38 (2:3:4:5:6:7),
   // with damped (0,1) below at 0.67*f0 and (0,2) kettle-coupling overtone.
   constexpr ModeSpec kTimpaniModes[kModes] = {
      { 1.0000f, 1.00f, 1.00f, 1,  3.8317f, 0.0009f }, // (1,1) perceived pitch
      { 0.6670f, 0.32f, 2.20f, 0,  2.4048f, 0.0000f }, // (0,1) strongly damped by kettle air
      { 1.5000f, 0.78f, 1.15f, 2,  5.1356f, 0.0010f }, // (2,1)
      { 1.9800f, 0.60f, 1.40f, 3,  6.3802f, 0.0011f }, // (3,1)
      { 2.4400f, 0.44f, 1.70f, 4,  7.5883f, 0.0012f }, // (4,1)
      { 2.9100f, 0.30f, 2.05f, 5,  8.7715f, 0.0012f }, // (5,1)
      { 3.3800f, 0.20f, 2.45f, 6,  9.9361f, 0.0013f }, // (6,1)
      { 3.8500f, 0.13f, 2.85f, 7, 11.0864f, 0.0013f }, // (7,1)
      { 1.4400f, 0.18f, 2.60f, 0,  5.5201f, 0.0000f }, // (0,2) heavily damped
      { 1.8300f, 0.16f, 2.40f, 1,  7.0156f, 0.0010f }, // (1,2)
      { 2.2000f, 0.12f, 2.75f, 2,  8.4172f, 0.0012f }, // (2,2)
      { 2.5500f, 0.09f, 3.10f, 3,  9.7610f, 0.0013f }, // (3,2)
      { 2.8900f, 0.06f, 3.45f, 4, 11.0647f, 0.0014f }, // (4,2)
      { 4.3200f, 0.06f, 3.55f, 8, 12.2251f, 0.0014f }, // (8,1)
   };

   // Syahi-loaded tabla dayan (Raman 1934; HAL-04102160 2023):
   // central paste aligns modes into harmonic series 1 : 2 : 3 : 4 : 5 with paired degeneracies.
   constexpr ModeSpec kTablaModes[kModes] = {
      { 1.0000f, 1.00f, 1.00f, 0,  2.4048f, 0.0000f }, // (0,1) tuned tonic
      { 2.0000f, 0.85f, 1.15f, 1,  3.8317f, 0.0008f }, // (1,1) octave
      { 2.0020f, 0.40f, 1.25f, 1,  3.8317f, 0.0000f }, // (1,1) orthogonal partner
      { 3.0000f, 0.65f, 1.45f, 2,  5.1356f, 0.0009f }, // (2,1) twelfth
      { 3.0060f, 0.42f, 1.65f, 0,  5.5201f, 0.0000f }, // (0,2)
      { 4.0000f, 0.44f, 1.95f, 3,  6.3802f, 0.0010f }, // (3,1) double octave
      { 4.0100f, 0.28f, 2.20f, 1,  7.0156f, 0.0000f }, // (1,2)
      { 5.0100f, 0.26f, 2.65f, 4,  7.5883f, 0.0011f }, // (4,1)
      { 5.0250f, 0.16f, 2.95f, 2,  8.4172f, 0.0000f }, // (2,2)
      { 6.0200f, 0.14f, 3.40f, 5,  8.7715f, 0.0012f },
      { 7.0400f, 0.08f, 3.95f, 3,  9.7610f, 0.0010f },
      { 8.0600f, 0.05f, 4.45f, 4, 11.0647f, 0.0010f },
      { 0.5000f, 0.06f, 3.20f, 0,  2.4048f, 0.0000f }, // shell sub-thump
      { 9.1000f, 0.03f, 5.10f, 5, 11.6198f, 0.0012f },
   };

   // Tuned nitrided-steel handpan / hang tonefield (Rossing et al. 2007; Angliss 2018; Sonores 2024):
   // hammered dimple aligns (0,1):(1,1a):(1,1b) to 1 : 2 : 3 with subtle beating and Gu air mode.
   constexpr ModeSpec kHandpanModes[kModes] = {
      { 1.0000f, 1.00f, 1.00f, 0,  2.4048f, 0.0000f }, // fundamental
      { 1.0022f, 0.36f, 1.05f, 0,  2.4048f, 0.0000f }, // slow singing shimmer (~0.6 Hz @ C4)
      { 2.0000f, 0.72f, 1.35f, 1,  3.8317f, 0.0000f }, // octave (1,1a)
      { 2.0030f, 0.28f, 1.45f, 1,  3.8317f, 0.0000f }, // coupled neighbour beat
      { 3.0000f, 0.46f, 1.75f, 2,  5.1356f, 0.0000f }, // compound fifth (1,1b)
      { 3.0040f, 0.16f, 1.90f, 2,  5.1356f, 0.0000f },
      { 4.0800f, 0.18f, 2.65f, 0,  5.5201f, 0.0000f }, // shoulder overtone
      { 4.8200f, 0.12f, 3.20f, 3,  6.3802f, 0.0000f },
      { 5.6500f, 0.08f, 3.90f, 1,  7.0156f, 0.0000f },
      { 6.7200f, 0.05f, 4.60f, 4,  7.5883f, 0.0000f },
      { 7.9500f, 0.03f, 5.40f, 2,  8.4172f, 0.0000f },
      { 0.5000f, 0.22f, 1.50f, 0,  2.4048f, 0.0000f }, // sympathetic Gu octave-below glow
      { 9.2000f, 0.015f, 6.2f, 3,  9.7610f, 0.0000f },
      { 10.700f, 0.008f, 7.0f, 0, 11.6198f, 0.0000f },
   };

   // Bayan / talking drum: bass loaded membrane with deeper nonlinear pitch bend.
   constexpr ModeSpec kBayanModes[kModes] = {
      { 1.0000f, 1.00f, 1.00f, 0,  2.4048f, 0.0000f },
      { 1.6200f, 0.72f, 1.40f, 1,  3.8317f, 0.0010f },
      { 2.1100f, 0.48f, 1.85f, 2,  5.1356f, 0.0012f },
      { 2.3400f, 0.42f, 2.00f, 0,  5.5201f, 0.0000f },
      { 2.8400f, 0.30f, 2.45f, 3,  6.3802f, 0.0012f },
      { 3.1200f, 0.22f, 2.80f, 1,  7.0156f, 0.0010f },
      { 3.5600f, 0.16f, 3.20f, 4,  7.5883f, 0.0012f },
      { 4.0200f, 0.11f, 3.60f, 2,  8.4172f, 0.0010f },
      { 4.4800f, 0.08f, 4.05f, 0,  8.6537f, 0.0000f },
      { 4.9200f, 0.05f, 4.50f, 5,  8.7715f, 0.0012f },
      { 5.4500f, 0.03f, 5.00f, 3,  9.7610f, 0.0012f },
      { 6.0200f, 0.02f, 5.50f, 1, 10.1735f, 0.0010f },
      { 6.6200f, 0.01f, 6.00f, 4, 11.0647f, 0.0012f },
      { 7.2000f, 0.008f, 6.5f, 2, 11.6198f, 0.0012f },
   };

   struct InstrumentSpec
   {
      const ModeSpec* modes;
      float bendSemis;    // max nonlinear pitch stretch on full-velocity strike at tension=1
      float bendTauMs;    // relaxation time constant of the tension glide
      float cavityRatio;  // Helmholtz air-cavity frequency relative to f0
      float cavityQ;      // air-cavity resonance Q
      float malletMs;     // base strike pulse length at tone=0.5
      float noiseAmt;     // skin/hand slap transient noise share
      float gain;         // output trim matching Synth nodes
      bool radialWeight;  // true for circular membrane Bessel weighting
   };

   constexpr InstrumentSpec kSpecs[MembraneNode::kInstrumentCount] = {
      { kTomModes,     4.5f, 48.0f, 0.92f, 5.5f, 2.6f, 0.30f, 0.55f, true  }, // tom
      { kTimpaniModes, 2.0f, 70.0f, 0.68f, 7.5f, 4.2f, 0.16f, 0.58f, true  }, // timpani
      { kTablaModes,   2.8f, 42.0f, 0.98f, 6.5f, 1.8f, 0.24f, 0.55f, true  }, // tabla
      { kHandpanModes, 0.2f, 25.0f, 0.50f, 9.5f, 3.0f, 0.10f, 0.52f, false }, // handpan
      { kBayanModes,   7.5f, 95.0f, 0.80f, 7.0f, 3.8f, 0.18f, 0.58f, true  }, // bayan
   };

   struct ModeState
   {
      float re = 0.0f, im = 0.0f;
      float c = 1.0f, s = 0.0f;
      float bIn = 0.0f;
      float gIn = 0.0f; // how hard this strike drives the mode (position, tone, velocity)
      float ratio = 1.0f;
      float dampMul = 1.0f;
      float panL = 0.707f, panR = 0.707f;
   };

   struct MembraneVoice
   {
      bool active = false;
      int note = -1;
      int voiceId = 0;
      int inst = MembraneNode::kTom;
      float velocity = 0.0f;
      float bend = 0.0f;
      float f0 = 130.8f;
      float bendEnv = 0.0f;   // 1 at strike, decays exponentially
      float bendDecay = 0.99f;
      float bendPeakSemis = 0.0f;
      float excEnv = 0.0f;
      float excDecay = 0.99f;
      int pulsePos = 0, pulseLen = 0;
      float pulseAmp = 0.0f;
      float noiseHp = 0.0f;
      float level = 0.0f;
      float lastL = 0.0f, lastR = 0.0f; // the last output sample, for the steal fade
      uint64_t age = 0;
      int chunkLeft = 0;

      // Per-voice Helmholtz kettle / Gu cavity 2-pole bandpass.
      float cavB0 = 0.0f, cavA1 = 0.0f, cavA2 = 0.0f;
      float cavX1 = 0.0f, cavX2 = 0.0f, cavY1 = 0.0f, cavY2 = 0.0f;

      ModeState modes[kModes];

      void Clear()
      {
         for (auto& m : modes)
         {
            m.re = m.im = 0.0f;
            m.gIn = 0.0f;
         }
         cavX1 = cavX2 = cavY1 = cavY2 = 0.0f;
         bendEnv = excEnv = noiseHp = level = lastL = lastR = 0.0f;
         pulsePos = pulseLen = 0;
      }
   };
}

const std::vector<std::string>& MembraneNode::InstrumentNames()
{
   static const std::vector<std::string> kNames = { "tom", "timpani", "tabla", "handpan", "bayan" };
   return kNames;
}

// ------------------------------------------------------------- audio thread
class AudioMembraneNode : public AudioNode
{
public:
   static constexpr int kMaxVoices = MembraneNode::kMaxVoices;

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
      mMailbox.PrepareToPlay(mSampleRate);
      mDcL.SetSampleRate(mSampleRate);
      mDcR.SetSampleRate(mSampleRate);
      mStealL.SetSampleRate(mSampleRate);
      mStealR.SetSampleRate(mSampleRate);
      mNoiseClockInc = (float)(48000.0 / mSampleRate);
      Reset();
   }

   void Reset() override
   {
      for (auto& v : mVoices)
         v.active = false;
      mDcL.Reset();
      mDcR.Reset();
      mStealL.Reset();
      mStealR.Reset();
      mNoisePhase = 0.0f;
      mNoisePrev = mNoiseCur = 0.0f;
      mNextAge = 1;
   }

   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override
   {
      mNoteInbox = inbox;
      mNoteCursor = cursor;
   }

   void SetClipPitchOverride(float semitones) override { mClipPitch.store(semitones, std::memory_order_relaxed); }

   int ActiveVoices() const { return mActiveVoiceCount.load(std::memory_order_relaxed); }

   void PushParams(const MembraneNode& n)
   {
      mMailbox.Push(kParamPosition, n.position);
      mMailbox.Push(kParamTension, n.tension);
      mMailbox.Push(kParamTone, n.tone);
      mMailbox.Push(kParamDecay, n.decay);
      mMailbox.Push(kParamDamp, n.damp);
      mMailbox.Push(kParamBody, n.body);
      mMailbox.Push(kParamVolume, n.volume);
      mPosition.store(std::clamp(n.position, 0.0f, 0.95f), std::memory_order_relaxed);
      mTension.store(std::clamp(n.tension, 0.0f, 1.0f), std::memory_order_relaxed);
      mTone.store(std::clamp(n.tone, 0.0f, 1.0f), std::memory_order_relaxed);
      mDecay.store(std::clamp(n.decay, 0.05f, 8.0f), std::memory_order_relaxed);
      mDamp.store(std::clamp(n.damp, 0.0f, 1.0f), std::memory_order_relaxed);
      mInstrument.store(std::clamp(n.instrument, 0, (int)MembraneNode::kInstrumentCount - 1), std::memory_order_relaxed);
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      if (output.numChannels <= 0 || output.numFrames <= 0)
         return;
      float* outL = output.channels[0];
      float* outR = (output.numChannels > 1 && output.channels[1]) ? output.channels[1] : nullptr;
      for (int ch = 2; ch < output.numChannels; ch++)
         if (output.channels[ch])
            std::fill_n(output.channels[ch], output.numFrames, 0.0f);

      NoteEvent evts[64];
      const int numEvts = mNoteInbox ? mNoteInbox->Pop(mNoteCursor, evts, 64) : 0;
      int nextEvt = 0;

      const int inst = mInstrument.load(std::memory_order_relaxed);
      const float clipPitch = mClipPitch.load(std::memory_order_relaxed);

      for (int i = 0; i < output.numFrames; i++)
      {
         while (nextEvt < numEvts && evts[nextEvt].frameOffset <= i)
            HandleEvent(evts[nextEvt++], inst);

         const float position = std::clamp(mMailbox.SmoothedValue(kParamPosition), 0.0f, 0.95f);
         const float tension = std::clamp(mMailbox.SmoothedValue(kParamTension), 0.0f, 1.0f);
         const float tone = std::clamp(mMailbox.SmoothedValue(kParamTone), 0.0f, 1.0f);
         const float decay = std::clamp(mMailbox.SmoothedValue(kParamDecay), 0.05f, 8.0f);
         const float damp = std::clamp(mMailbox.SmoothedValue(kParamDamp), 0.0f, 1.0f);
         const float body = std::clamp(mMailbox.SmoothedValue(kParamBody), 0.0f, 1.0f);
         const float volume = mMailbox.SmoothedValue(kParamVolume);

         // SR-invariant mallet/hand noise clock at 48 kHz.
         mNoisePhase += mNoiseClockInc;
         while (mNoisePhase >= 1.0f)
         {
            mNoisePhase -= 1.0f;
            mNoisePrev = mNoiseCur;
            mNoiseCur = mNoise.Next();
         }
         const float nz = mNoisePrev + (mNoiseCur - mNoisePrev) * mNoisePhase;

         float sumL = mStealL.Next(), sumR = mStealR.Next();
         for (auto& v : mVoices)
         {
            if (!v.active)
               continue;
            if (v.chunkLeft <= 0)
            {
               UpdatePoles(v, clipPitch, decay, damp);
               v.chunkLeft = kChunk;
            }
            v.chunkLeft--;
            float vl = 0.0f, vr = 0.0f;
            RenderVoice(v, nz, position, tension, tone, body, vl, vr);
            v.lastL = vl;
            v.lastR = vr;
            sumL += vl;
            sumR += vr;
         }

         float yL = mDcL.Process(DspMath::SoftCeiling(sumL)) * volume;
         float yR = mDcR.Process(DspMath::SoftCeiling(sumR)) * volume;
         if (!std::isfinite(yL) || !std::isfinite(yR))
         {
            yL = yR = 0.0f;
            Reset();
         }
         outL[i] = std::clamp(yL, -4.0f, 4.0f);
         if (outR)
            outR[i] = std::clamp(yR, -4.0f, 4.0f);
      }
      while (nextEvt < numEvts)
         HandleEvent(evts[nextEvt++], inst);

      int count = 0;
      for (const auto& v : mVoices)
         count += v.active ? 1 : 0;
      mActiveVoiceCount.store(count, std::memory_order_relaxed);
   }

private:
   void UpdatePoles(MembraneVoice& v, float clipPitch, float decay, float damp)
   {
      const double sr = mSampleRate;
      const double maxHz = std::min(0.45 * sr, 19845.0);
      const double glideSemis = (double)v.bendPeakSemis * (double)v.bendEnv;
      const double fBase = 440.0 * std::exp2(((double)v.note - 69.0 + (double)v.bend + (double)clipPitch + glideSemis) / 12.0);
      v.f0 = (float)std::clamp(fBase, 20.0, maxHz * 0.5);
      for (int m = 0; m < kModes; m++)
      {
         ModeState& ms = v.modes[m];
         const double f = (double)v.f0 * (double)ms.ratio;
         if (f >= maxHz || f < 16.0)
         {
            // Out of band: drop what it holds. Left at c = 1 a mode that a bend pushed over the line froze where it
            // was, and its voice held that offset for good.
            ms.bIn = 0.0f;
            ms.c = 0.0f;
            ms.s = 0.0f;
            continue;
         }
         // Upper modes decay faster with damp knob & material dampMul; anchor mode (ratio==1) tracks exact decay.
         const double octAbove = std::log2(std::max(1.0, (double)ms.ratio));
         const double dampExp = std::pow(1.0 + octAbove, 0.4 + 1.6 * (double)damp) * (0.65 + 0.35 * (double)ms.dampMul);
         const double t60 = (m == 0) ? (double)decay : std::max(0.012, (double)decay / std::max(1.0, dampExp));
         const double r = std::exp(-6.90775527898 / (t60 * sr));
         const double w = kTwoPi * f / sr;
         ms.c = (float)(r * std::cos(w));
         ms.s = (float)(r * std::sin(w));
         // Impulse-peak normalization: sin(w) cancels the coupled-form 1/sin(w)
         // peak gain so mode amplitude stays invariant across pitch, decay, and SR.
         ms.bIn = (float)std::sin(w);
      }
   }

   void SetupCavity(MembraneVoice& v, const InstrumentSpec& spec, double f0)
   {
      const double sr = mSampleRate;
      const double fc = std::clamp(f0 * (double)spec.cavityRatio, 35.0, std::min(1200.0, 0.42 * sr));
      const double w = kTwoPi * fc / sr;
      const double alpha = std::sin(w) / (2.0 * (double)spec.cavityQ);
      const double a0 = 1.0 + alpha;
      v.cavB0 = (float)(alpha / a0);
      v.cavA1 = (float)(-2.0 * std::cos(w) / a0);
      v.cavA2 = (float)((1.0 - alpha) / a0);
   }

   void RenderVoice(MembraneVoice& v, float nz, float /*position*/, float /*tension*/, float tone, float body, float& outL, float& outR)
   {
      const InstrumentSpec& spec = kSpecs[v.inst];

      float exc = 0.0f;
      if (v.pulsePos < v.pulseLen)
      {
         const float ph = ((float)v.pulsePos + 0.5f) / (float)v.pulseLen;
         exc += v.pulseAmp * (0.5f - 0.5f * std::cos((float)kTwoPi * ph));
         v.pulsePos++;
      }
      if (v.excEnv > 1e-4f)
      {
         // High-passed skin/hand slap noise transient shaped by tone & velocity.
         const float pole = 0.85f - 0.45f * tone;
         v.noiseHp = DspMath::FlushDenormal(pole * v.noiseHp + (1.0f - pole) * nz);
         const float hp = nz - v.noiseHp;
         exc += hp * v.excEnv * spec.noiseAmt * (0.4f + 1.2f * tone);
         v.excEnv *= v.excDecay;
      }

      v.bendEnv = DspMath::FlushDenormal(v.bendEnv * v.bendDecay);

      float mL = 0.0f, mR = 0.0f;
      for (int m = 0; m < kModes; m++)
      {
         ModeState& ms = v.modes[m];
         const float t = ms.re + ms.bIn * ms.gIn * exc;
         const float nre = ms.c * t - ms.s * ms.im;
         const float nim = ms.s * t + ms.c * ms.im;
         ms.re = DspMath::FlushDenormal(nre);
         ms.im = DspMath::FlushDenormal(nim);
         mL += nim * ms.panL;
         mR += nim * ms.panR;
      }

      // Coupled Helmholtz kettle / shell / Gu air cavity fed by membrane sum.
      const float mono = 0.5f * (mL + mR);
      const float cav = DspMath::FlushDenormal(v.cavB0 * (mono - v.cavX2) - v.cavA1 * v.cavY1 - v.cavA2 * v.cavY2);
      v.cavX2 = v.cavX1;
      v.cavX1 = mono;
      v.cavY2 = v.cavY1;
      v.cavY1 = cav;

      const float wet = cav * 1.4f;
      outL = (mL + (wet - mL) * (0.45f * body)) * spec.gain;
      outR = (mR + (wet - mR) * (0.45f * body)) * spec.gain;

      v.level = std::max(std::max(std::fabs(outL), std::fabs(outR)), v.level * 0.9995f);
      if (v.pulsePos >= v.pulseLen && v.excEnv <= 1e-4f && v.level < 1e-5f)
         v.active = false;
   }

   void HandleEvent(const NoteEvent& e, int inst)
   {
      if (e.bendUpdate)
      {
         for (auto& v : mVoices)
            if (v.active && v.voiceId == e.voiceId)
               v.bend = e.bendSemitones;
         return;
      }
      if (e.isNoteOn && e.velocity > 0.0f)
         NoteOn(e, inst);
   }

   void NoteOn(const NoteEvent& e, int inst)
   {
      // Re-striking the same pitch adds energy to the ringing head (natural rolls/flams).
      int slot = -1;
      for (int k = 0; k < kMaxVoices && slot < 0; k++)
         if (mVoices[k].active && mVoices[k].note == e.note && mVoices[k].inst == inst)
            slot = k;
      const bool same = slot >= 0;
      for (int k = 0; k < kMaxVoices && slot < 0; k++)
         if (!mVoices[k].active)
            slot = k;
      if (slot < 0)
      {
         uint64_t oldest = UINT64_MAX;
         for (int k = 0; k < kMaxVoices; k++)
            if (mVoices[k].age < oldest)
            {
               oldest = mVoices[k].age;
               slot = k;
            }
      }
      MembraneVoice& v = mVoices[slot];
      if (!same)
      {
         if (v.active)
         {
            mStealL.Take(v.lastL);
            mStealR.Take(v.lastR);
         }
         v.Clear();
      }

      const double sr = mSampleRate;
      const float position = mPosition.load(std::memory_order_relaxed);
      const float tension = mTension.load(std::memory_order_relaxed);
      const float tone = mTone.load(std::memory_order_relaxed);
      const float decay = mDecay.load(std::memory_order_relaxed);
      const float damp = mDamp.load(std::memory_order_relaxed);

      v.active = true;
      v.note = std::clamp(e.note, 0, 127);
      v.voiceId = e.voiceId;
      v.inst = inst;
      v.velocity = std::clamp(e.velocity, 0.0f, 1.0f);
      v.bend = e.bendSemitones;
      v.age = mNextAge++;

      const InstrumentSpec& spec = kSpecs[inst];
      const double f0 = std::clamp(440.0 * std::exp2(((double)v.note - 69.0 + (double)v.bend) / 12.0), 20.0, sr * 0.25);

      // Radial Bessel weighting |J_m(j_{m,n} * r)| for circular membranes;
      // gentle tone-dependent overtone emphasis for handpan hammered tonefields.
      double normSq = 0.0;
      for (int m = 0; m < kModes; m++)
      {
         const ModeSpec& ms = spec.modes[m];
         ModeState& st = v.modes[m];
         st.ratio = ms.ratio * (1.0f + (m % 2 == 1 ? ms.split : -ms.split));
         st.dampMul = ms.dampMul;
         float wRad = 1.0f;
         if (spec.radialWeight)
         {
            // Map position 0..0.95 -> normalized radius r in 0..0.92; keep a tiny floor only on m==0 mode 0 so center stays audible.
            const double rNorm = (double)position * 0.92;
            wRad = (float)std::fabs(BesselJ(ms.m, (double)ms.jmn * rNorm));
            if (m == 0 && wRad < 0.08f)
               wRad = 0.08f;
         }
         else
         {
            // Handpan: striking off-center brings out the octave (2x) and compound fifth (3x).
            if (ms.ratio >= 1.8f && ms.ratio < 2.5f)
               wRad = 0.55f + 0.75f * position;
            else if (ms.ratio >= 2.5f)
               wRad = 0.25f + 1.15f * position;
         }
         // Velocity + tone brightness tilt for upper partials.
         const float velTilt = std::pow(std::max(1.0f, ms.ratio), -0.45f * (1.0f - tone) + 0.25f * (v.velocity - 0.5f));
         // The weight goes in with the strike, not on the output: a roll on a ringing head must not re-scale what is
         // already sounding (it clicked whenever velocity or position changed between two strikes).
         st.gIn = ms.gain * wRad * velTilt;
         normSq += (double)st.gIn * (double)st.gIn;

         const float pan = (m == 0 || ms.m == 0) ? 0.0f : ((m % 2 == 1 ? 1.0f : -1.0f) * 0.35f * ((float)m / (float)kModes));
         DspMath::EqualPowerPan(pan, st.panL, st.panR);
      }
      const float invNorm = normSq > 1e-6 ? (float)(1.0 / std::sqrt(normSq)) : 0.0f;
      for (int m = 0; m < kModes; m++)
         v.modes[m].gIn *= invNorm;

      // Nonlinear tension pitch stretch: proportional to tension * velocity^2.
      v.bendPeakSemis = spec.bendSemis * tension * (0.15f + 0.85f * v.velocity * v.velocity);
      v.bendEnv = 1.0f;
      v.bendDecay = (float)std::exp(-1.0 / (spec.bendTauMs * 0.001 * sr));

      // Exciter pulse: harder mallet / louder strike produces a shorter, brighter pulse.
      const double durMs = (double)spec.malletMs * (1.55 - 0.95 * (double)tone) * (1.15 - 0.45 * (double)v.velocity);
      const double pulseMs = std::clamp(durMs, 0.35, 12.0);
      v.pulseLen = std::max(2, (int)std::lround(sr * pulseMs * 0.001));
      v.pulsePos = 0;
      // pulseLen * bIn (=sin(w)) is independent of sr, so dividing by pulse duration
      // in seconds (via sr/48000 / pulseLen) keeps strike energy identical at every rate.
      v.pulseAmp = 2.6f * v.velocity * (float)(sr / 48000.0) / ((float)v.pulseLen * 0.025f);
      // Never longer than the note's own period: a longer blow cancels itself, and the notes from about C6 up fell 20 to
      // 30 dB, by a different amount at every sample rate. Cut short and not made harder, the top stays level.
      v.pulseLen = std::max(2, std::min(v.pulseLen, (int)std::lround(sr / f0)));
      v.excEnv = v.velocity;
      v.excDecay = (float)std::exp(-1.0 / (std::max(1.5, durMs * 2.2) * 0.001 * sr));

      SetupCavity(v, spec, f0);
      UpdatePoles(v, mClipPitch.load(std::memory_order_relaxed), decay, damp);
      v.chunkLeft = kChunk;
      v.level = std::max(v.level, 1e-3f);
   }

   double mSampleRate = 48000.0;
   MembraneVoice mVoices[kMaxVoices];
   uint64_t mNextAge = 1;
   DspMath::WhiteNoise mNoise;
   float mNoisePhase = 0.0f, mNoiseClockInc = 1.0f, mNoisePrev = 0.0f, mNoiseCur = 0.0f;
   DspMath::DcBlocker mDcL, mDcR;
   DspMath::StealFade mStealL, mStealR;

   ParamMailbox mMailbox;
   NoteEventQueue* mNoteInbox = nullptr;
   int mNoteCursor = -1;

   std::atomic<float> mPosition{ 0.35f };
   std::atomic<float> mTension{ 0.35f };
   std::atomic<float> mTone{ 0.5f };
   std::atomic<float> mDecay{ 0.85f };
   std::atomic<float> mDamp{ 0.5f };
   std::atomic<int> mInstrument{ MembraneNode::kTom };
   std::atomic<float> mClipPitch{ 0.0f };
   std::atomic<int> mActiveVoiceCount{ 0 };
};

// -------------------------------------------------------------- main thread
MembraneNode::MembraneNode() = default;
MembraneNode::~MembraneNode() = default;

AudioNode* MembraneNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioMembraneNode>();
   return mAudioNode.get();
}

int MembraneNode::ActiveVoices() const
{
   return mAudioNode ? mAudioNode->ActiveVoices() : 0;
}

void MembraneNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioMembraneNode>();
   mAudioNode->PushParams(*this);
}

void MembraneNode::VisitParams(ParamVisitor& v)
{
   v.Int("instrument", instrument);
   v.Float("position", position);
   v.Float("tension", tension);
   v.Float("tone", tone);
   v.Float("decay", decay);
   v.Float("damp", damp);
   v.Float("body", body);
   v.Float("volume", volume);
}
