#include "WindNode.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "audio/AudioBuffer.h"
#include "audio/AudioNode.h"
#include "audio/DspMath.h"
#include "audio/dsp/SwitchFade.h"
#include "audio/NoteEventQueue.h"
#include "audio/ParamMailbox.h"

namespace
{
   enum SmoothedParam
   {
      kParamBreath = 0,
      kParamTone,
      kParamNoise,
      kParamVibrato,
      kParamVolume,
   };

   // Two delay lines per voice (bore, and the flute's jet or the sax's
   // second bore section), long enough for a brass C0 at 192 kHz.
   constexpr int kBufSize = 32768;
   constexpr int kBufMask = kBufSize - 1;
   // Delays and the lip resonator are re-solved this often (0.7 ms at 48 kHz).
   constexpr int kChunk = 32;

   // Per instrument. Pressure: blowing pressure at breath 0 and its range up
   // to breath 1 (each excitation has its own threshold of oscillation).
   // Loop: the bore's round trip in periods of the note (a reed on a
   // cylinder sounds at twice its round trip; the flute's jet and brass lips
   // lock to the second loop mode). Gain: output level, matched so the four
   // sit together. Trimmed by tools/universe/wind_proto.py and wind_tune.py.
   struct InstrumentSpec
   {
      float pressureMin, pressureRange;
      float loop;
      float gain;
      float speak; // least pressure that sets it sounding; 0 = it always does
   };
   constexpr InstrumentSpec kSpecs[WindNode::kInstrumentCount] = {
      { 0.60f, 0.40f, 0.5f, 0.83f, 0.62f },    // clarinet
      { 0.68f, 0.22f, 1.0f, 1.0f, 0.61f },     // sax
      { 0.88f, 0.32f, 1.9930f, 0.85f, 0.79f }, // flute: loop centered for jR=0.31; gain matched for embouchure h2
      { 0.40f, 0.45f, 2.054f, 2.3f, 0.0f },    // brass
   };
   // Output trim: an ff 4-note chord at volume 0.8 peaks under -1 dBFS (it hard-clipped at +7).
   constexpr float kHeadroom = 0.35f;
   constexpr float kSaxReedPos = 0.4f;  // reed's share of the conical bore
   constexpr float kJetRatio = 0.31f;    // flute: jet delay over bore delay (off 3rd-harmonic lock boundary)
   constexpr float kTongueAmount = 0.4f; // onset overshoot of the breath pressure
   constexpr double kTongueMs = 40.0;    // its decay time constant
   // Brass lip resonator: a constant Q (so its bandwidth follows the note) and
   // a fixed DC gain, so the valve neither saturates open on low notes nor
   // stays shut on high ones. The lip sits exactly on the bore's mode (this
   // tuning times half the 2.054 loop is 1), which is where the two lock, a little
   // sharp of both: that is the note. With the lip lower they sounded side by side,
   // 8% apart: a growl on every note.
   constexpr double kLipQ = 25.0;
   constexpr double kLipDcGain = 3.0;
   constexpr double kLipTune = 0.9737;
   constexpr float kFluteJetAsym = 0.18f; // subtle jet asymmetry prevents 3rd-harmonic overblow lock
   constexpr float kFluteEven = 1.15f;    // open-embouchure labium quadratic radiation restores 2nd harmonic (Fletcher 1975)
   constexpr float kBrassSteep = 0.85f;   // pressure-dependent wave steepening at ff (Hirschberg 1996)

   // What the jet and the lips still pull the pitch by once the loop is solved, in cents of loop length, fitted so that
   // breath 0.6 lands on the note every six keys from C1 to C7 (the same at every sample rate). That leaves the breath's
   // own bend as the only thing that moves a note.
   constexpr int kPullKeys = 13;
   constexpr float kFlutePull[kPullKeys] = { -1.8f, -8.4f, -15.1f, -20.1f, -16.0f, -13.2f, -10.7f, -8.8f, -7.4f, -6.2f, -5.2f, -4.5f, -4.4f };
   constexpr float kBrassPull[kPullKeys] = { 9.5f, 11.0f, 9.4f, 5.2f, 2.3f, 0.4f, -0.6f, -1.2f, -1.3f, -1.1f, -0.3f, 0.9f, 2.9f };

   double PullCents(const float* table, double note)
   {
      const double x = std::clamp((note - 24.0) / 6.0, 0.0, (double)(kPullKeys - 1));
      const int i = std::min((int)x, kPullKeys - 2);
      return table[i] + (table[i + 1] - table[i]) * (x - i);
   }

   // Phase delay in samples of the one-pole lowpass (1 - a) / (1 - a z^-1)
   // at w radians per sample.
   double OnePoleDelay(double a, double w)
   {
      return std::atan2(a * std::sin(w), 1.0 - a * std::cos(w)) / w;
   }

   // Phase advance in samples of the loop's DC guard (1 - z^-1) / (1 - R z^-1) at w.
   double DcGuardAdvance(double R, double w)
   {
      const double num = std::atan2(std::sin(w), 1.0 - std::cos(w));
      const double den = std::atan2(R * std::sin(w), 1.0 - R * std::cos(w));
      return (num - den) / w;
   }

   struct WindVoice
   {
      bool active = false;
      bool held = false;
      int note = -1;
      int voiceId = 0;
      int instrument = WindNode::kClarinet;
      float velocity = 0.0f;
      float bend = 0.0f;
      uint64_t age = 0;
      int chunkLeft = 0;

      float bore[kBufSize];
      float aux[kBufSize]; // flute: the jet; sax: the bore past the reed
      int w = 0;
      float d0 = 100.0f, d1 = 30.0f; // bore and aux delays, samples (fractional)

      float env = 0.0f;   // breath envelope 0..1
      float lp = 0.0f;    // bell loss state
      float outLp = 0.0f; // radiated bell/tone filter state
      float outPole = 0.0f;
      float poleCap = 1.0f; // most bell loss this note can take and still sound
      float chiffLp = 0.0f; // flute embouchure noise HP helper
      float dcIn = 0.0f, dcOut = 0.0f;
      // Brass lip: two-pole resonator at the note's frequency.
      float lipA1 = 0.0f, lipA2 = 0.0f, lipG = 0.0f, lipX1 = 0.0f, lipY1 = 0.0f, lipY2 = 0.0f;
      float level = 0.0f; // decaying peak of the output, to free the voice
      float last = 0.0f;  // the last output sample, for the steal fade
      float velNow = 0.0f; // velocity, gliding over 5 ms when a sounding note is tongued again
      float tongue = 0.0f; // onset pressure overshoot, 1 at note-on, decays

      void Clear()
      {
         std::memset(bore, 0, sizeof(bore));
         std::memset(aux, 0, sizeof(aux));
         w = 0;
         env = lp = outLp = chiffLp = dcIn = dcOut = 0.0f;
         lipX1 = lipY1 = lipY2 = 0.0f;
         level = last = 0.0f;
      }
   };

   // 3rd-order Lagrange interpolated read `d` samples behind the write head
   // (Valimaki 1995): avoids linear interpolation's pitch/vibrato-dependent HF loss
   // with zero recursive state transients when delay moves.
   inline float ReadDelay(const float* buf, int w, float d)
   {
      const float pos = (float)w - d;
      const float fl = std::floor(pos);
      const int i = (int)fl;
      const float mu = pos - fl;
      const float s0 = buf[(i - 1) & kBufMask];
      const float s1 = buf[i & kBufMask];
      const float s2 = buf[(i + 1) & kBufMask];
      const float s3 = buf[(i + 2) & kBufMask];
      const float c0 = -mu * (mu - 1.0f) * (mu - 2.0f) * (1.0f / 6.0f);
      const float c1 = (mu + 1.0f) * (mu - 1.0f) * (mu - 2.0f) * 0.5f;
      const float c2 = -(mu + 1.0f) * mu * (mu - 2.0f) * 0.5f;
      const float c3 = (mu + 1.0f) * mu * (mu - 1.0f) * (1.0f / 6.0f);
      return c0 * s0 + c1 * s1 + c2 * s2 + c3 * s3;
   }
}

const std::vector<std::string>& WindNode::InstrumentNames()
{
   static const std::vector<std::string> kNames = { "clarinet", "sax", "flute", "brass" };
   return kNames;
}

// ------------------------------------------------------------- audio thread
class AudioWindNode : public AudioNode
{
public:
   static constexpr int kMaxVoices = WindNode::kMaxVoices;

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSwitch.Prepare(sampleRate);
      mSwitch.Reset();
      mSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
      mMailbox.PrepareToPlay(mSampleRate);
      mDc.SetSampleRate(mSampleRate);
      mHighpass.SetHighpass(60.0, 0.707, mSampleRate);
      mLoopDcR = (float)std::exp(-2.0 * M_PI * 20.0 / mSampleRate);
      mVelGlide = (float)(1.0 - std::exp(-1.0 / (0.005 * mSampleRate)));
      mSteal.SetSampleRate(mSampleRate);
      mTongueDecay = (float)std::exp(-1.0 / (kTongueMs * 0.001 * mSampleRate));
      Reset();
   }

   void Reset() override
   {
      for (auto& v : mVoices)
         v.active = false;
      mDc.Reset();
      mHighpass.Reset();
      mSteal.Reset();
      mNextAge = 1;
      mVibPhase = 0.0;
   }

   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override
   {
      mNoteInbox = inbox;
      mNoteCursor = cursor;
   }

   void SetClipPitchOverride(float semitones) override { mClipPitch.store(semitones, std::memory_order_relaxed); }

   int ActiveVoices() const { return mActiveVoiceCount.load(std::memory_order_relaxed); }

   // Lets go of every held voice at the next block that has one sounding
   // (the param sweep's way to hear release while it holds its note).
   void ReleaseAll() { mReleaseAll.store(true, std::memory_order_relaxed); }

   void PushParams(const WindNode& n)
   {
      mMailbox.Push(kParamBreath, n.breath);
      mMailbox.Push(kParamTone, n.tone);
      mMailbox.Push(kParamNoise, n.noise);
      mMailbox.Push(kParamVibrato, n.vibrato);
      mMailbox.Push(kParamVolume, n.volume);
      mAttack.store(n.attack, std::memory_order_relaxed);
      mRelease.store(n.release, std::memory_order_relaxed);
      mInstrument.store(std::clamp(n.instrument, 0, (int)WindNode::kInstrumentCount - 1), std::memory_order_relaxed);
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

      if (mReleaseAll.load(std::memory_order_relaxed))
      {
         bool any = false;
         for (auto& v : mVoices)
         {
            any = any || v.active;
            v.held = false;
         }
         if (any)
            mReleaseAll.store(false, std::memory_order_relaxed);
      }

      NoteEvent evts[64];
      const int numEvts = mNoteInbox ? mNoteInbox->Pop(mNoteCursor, evts, 64) : 0;
      int nextEvt = 0;

      const float sr = (float)mSampleRate;
      const float attackStep = 1.0f / (std::max(1.0f, mAttack.load(std::memory_order_relaxed)) * 0.001f * sr);
      const float releaseStep = 1.0f / (std::max(1.0f, mRelease.load(std::memory_order_relaxed)) * 0.001f * sr);
      const float clipPitch = mClipPitch.load(std::memory_order_relaxed);
      // A different instrument reads the same bore as something else, so a
      // change under a sounding note is faded across.
      const int wanted = mInstrument.load(std::memory_order_relaxed);
      int inst = mSwitch.Primed() ? mSwitch.Active() : wanted;
      const double vibInc = 2.0 * M_PI * 5.5 / mSampleRate;

      for (int i = 0; i < output.numFrames; i++)
      {
         if (mSwitch.Tick(wanted))
         {
            inst = mSwitch.Active();
            // Held notes are blown again from an empty bore: one instrument's
            // standing wave rings hard through another's.
            for (auto& v : mVoices)
            {
               v.Clear();
               v.instrument = inst;
               v.chunkLeft = 0;
               v.level = 1e-3f;
               v.tongue = 1.0f;
            }
         }
         const InstrumentSpec& spec = kSpecs[inst];
         while (nextEvt < numEvts && evts[nextEvt].frameOffset <= i)
            HandleEvent(evts[nextEvt++], inst);

         const float breath = std::clamp(mMailbox.SmoothedValue(kParamBreath), 0.0f, 1.0f);
         const float tone = std::clamp(mMailbox.SmoothedValue(kParamTone), 0.0f, 1.0f);
         const float noiseAmt = std::clamp(mMailbox.SmoothedValue(kParamNoise), 0.0f, 1.0f);
         const float vib = std::clamp(mMailbox.SmoothedValue(kParamVibrato), 0.0f, 1.0f);
         const float volume = mMailbox.SmoothedValue(kParamVolume);
         // Bell loss: a one-pole lowpass in the loop, darker as tone falls;
         // the pole is set for 44.1 kHz and scaled so it sounds the same at
         // every rate.
         const float pole = std::pow(0.75f - 0.6f * tone, 44100.0f / sr);
         mVibPhase += vibInc;
         if (mVibPhase > 2.0 * M_PI)
            mVibPhase -= 2.0 * M_PI;
         const float vibMod = 0.12f * vib * (float)std::sin(mVibPhase);

         float dry = mSteal.Next();
         for (auto& v : mVoices)
         {
            if (!v.active)
               continue;
            if (v.chunkLeft <= 0)
            {
               Retune(v, inst, clipPitch, pole, tone);
               v.chunkLeft = kChunk;
            }
            v.chunkLeft--;
            v.env = v.held ? std::min(1.0f, v.env + attackStep) : std::max(0.0f, v.env - releaseStep);
            // The tongue's release puts a short pressure overshoot on the
            // onset, which is where a played note's attack is heard.
            v.tongue *= mTongueDecay;
            // A reed or a jet under its threshold makes no note at all, so a soft key at a low breath was silent. Blow it
            // just hard enough to speak and play it quieter instead.
            v.velNow += (v.velocity - v.velNow) * mVelGlide;
            const float blown = (spec.pressureMin + spec.pressureRange * breath) * (0.7f + 0.3f * v.velNow);
            const float under = blown < spec.speak ? blown / spec.speak : 1.0f;
            float p = v.env * std::max(blown, spec.speak) * (1.0f + kTongueAmount * v.tongue);
            const float nz = mNoise.Next();
            p += p * (0.2f * noiseAmt * nz + vibMod);
            const float out = Tick(v, inst, p, std::min(pole, v.poleCap), tone, noiseAmt, nz) * spec.gain * (under * under * under);
            v.last = out;
            v.level = std::max(std::fabs(out), v.level * 0.9995f);
            if (!v.held && v.env <= 0.0f && v.level < 1e-5f)
               v.active = false;
            dry += out;
         }

         // Radiation from the bell passes the highs and not the lowest
         // rumble of the breath; then the usual DC guard.
         float y = mDc.Process(mHighpass.Process(dry)) * kHeadroom * volume * mSwitch.Gain();
         if (!std::isfinite(y))
         {
            y = 0.0f;
            for (auto& v : mVoices)
               v.active = false;
            mHighpass.Reset();
            mDc.Reset();
         }
         y = std::clamp(y, -4.0f, 4.0f);
         outL[i] = y;
         if (outR)
            outR[i] = y;
      }
      while (nextEvt < numEvts)
         HandleEvent(evts[nextEvt++], inst);

      int count = 0;
      for (const auto& v : mVoices)
         count += v.active ? 1 : 0;
      mActiveVoiceCount.store(count, std::memory_order_relaxed);
   }

private:
   // Solves the delays for the voice's current pitch: the loop (bore delay +
   // the bell loss's phase delay at the fundamental) equals `loop` periods.
   void Retune(WindVoice& v, int inst, float clipPitch, float pole, float tone)
   {
      const double sr = mSampleRate;
      double f = 440.0 * std::exp2(((double)v.note - 69.0 + (double)v.bend + (double)clipPitch) / 12.0);
      const double loopPeriods = kSpecs[inst].loop;
      f = std::clamp(f, sr * loopPeriods / (double)(kBufSize - 64), sr / 6.0);
      const double P = sr / f;
      const double w = 2.0 * M_PI * f / sr;
      // The bell's loss takes more from a high note. Past about 1 dB a trip the reed cannot make it up, so with tone
      // all the way down the clarinet stopped at C#6: hold the loss there for the notes above.
      v.poleCap = 1.0f;
      if (inst == WindNode::kClarinet)
      {
         constexpr double keep = 0.90 * 0.90;
         const double b = 1.0 - keep * std::cos(w);
         v.poleCap = (float)((b - std::sqrt(std::max(0.0, b * b - (1.0 - keep) * (1.0 - keep)))) / (1.0 - keep));
      }
      const double lossDelay = OnePoleDelay(std::min(pole, v.poleCap), w);
      // The flute's and the brass's loops hold a 20 Hz DC guard. Its phase advance is nothing up high and a twentieth
      // of a period at C2, which played low notes up to 80 cents sharp until the delay made up for it.
      const bool dcGuard = inst == WindNode::kFlute || inst == WindNode::kBrass;
      const double dcAdvance = dcGuard ? DcGuardAdvance(mLoopDcR, w) : 0.0;
      const double key = 69.0 + 12.0 * std::log2(f / 440.0);
      const double pull = dcGuard ? PullCents(inst == WindNode::kFlute ? kFlutePull : kBrassPull, key) : 0.0;
      const double loop = std::max(4.0, loopPeriods * P * std::exp2(pull / 1200.0) - lossDelay + dcAdvance);
      if (inst == WindNode::kSax)
      {
         v.d1 = (float)std::max(2.0, loop * kSaxReedPos);
         v.d0 = (float)std::max(2.0, loop - (double)v.d1);
      }
      else if (inst == WindNode::kFlute)
      {
         v.d1 = (float)std::max(2.0, loop * kJetRatio / (1.0 + kJetRatio));
         v.d0 = (float)std::max(2.0, loop - (double)v.d1);
      }
      else
         v.d0 = (float)loop;
      if (inst == WindNode::kBrass)
      {
         const double wl = w * kLipTune;
         const double r = std::exp(-wl / (2.0 * kLipQ));
         v.lipA1 = (float)(-2.0 * r * std::cos(wl));
         v.lipA2 = (float)(r * r);
         v.lipG = (float)(kLipDcGain * (1.0 + v.lipA1 + v.lipA2));
      }
      // Radiated output lowpass tracks pitch and tone so tone works musically
      // across the entire keyboard on all four instruments.
      const double fcMul = (inst == WindNode::kFlute) ? (1.6 + 6.0 * (double)tone)
                                                      : (2.2 + 12.0 * (double)tone);
      const double fc = std::min(0.42 * sr, f * fcMul);
      v.outPole = (float)std::exp(-2.0 * M_PI * fc / sr);
   }

   // C1 soft clamp to [-1, 1]: exact linear inside [-0.95, 0.95] so the reed
   // keeps full self-oscillation gain while smoothing the clamp corner.
   inline float SoftReed(float x)
   {
      if (x >= 1.05f) return 1.0f;
      if (x <= -1.05f) return -1.0f;
      const float a = std::fabs(x);
      if (a <= 0.95f) return x;
      const float t = (a - 0.95f) * 10.0f; // 0..1
      const float s = 0.95f + 0.05f * (2.0f * t - t * t);
      return x >= 0.0f ? s : -s;
   }

   float Tick(WindVoice& v, int inst, float p, float pole, float tone, float noiseAmt, float nz)
   {
      const float boreOut = ReadDelay(v.bore, v.w, v.d0);
      float out = 0.0f;
      switch (inst)
      {
      case WindNode::kClarinet:
      {
         // Reed (Smith's reed table with C1 soft saturation): avoids C0 corners
         // while preserving the exact 0.7 equilibrium reflection gain.
         v.lp = (1.0f - pole) * boreOut + pole * v.lp;
         const float diff = -0.95f * v.lp - p;
         const float r = SoftReed(0.7f - 0.3f * diff);
         const float mouth = p + diff * r;
         v.bore[v.w] = mouth;
         v.aux[v.w] = 0.0f;
         // Radiated bell blend: more bell warmth at low tone, more presence at high tone. Both parts are the wave at the
         // bell, before and after its loss. Blending in the reed's end instead, half a period away and so upside down,
         // cancelled the note: tone turned the clarinet down, to silence at 1.
         out = v.lp + tone * (boreOut - v.lp) * 0.5f;
         break;
      }
      case WindNode::kSax:
      {
         // A conical bore as two sections either side of the reed, both
         // ends inverting, so every harmonic sounds (Scavone 1997).
         const float auxOut = ReadDelay(v.aux, v.w, v.d1);
         v.lp = (1.0f - pole) * boreOut + pole * v.lp;
         const float bell = -0.95f * v.lp;
         const float mouth = bell - auxOut;
         const float diff = p - mouth;
         const float r = SoftReed(0.7f + 0.3f * diff);
         v.aux[v.w] = bell;
         v.bore[v.w] = p - diff * r - bell;
         // Radiate from the conical bell instead of the reed junction (eliminates the 2/5 comb null at h5).
         out = v.lp;
         break;
      }
      case WindNode::kFlute:
      {
         // Air jet: slightly asymmetric cubic jet table stabilizes the fundamental
         // (eliminating the A4 3rd-harmonic overblow lock); open-embouchure labium
         // radiation restores the flute's even harmonics (DC removed by mHighpass/mDc).
         v.lp = (1.0f - pole) * boreOut + pole * v.lp;
         float back = -v.lp;
         const float dc = back - v.dcIn + mLoopDcR * v.dcOut;
         v.dcIn = back;
         v.dcOut = DspMath::FlushDenormal(dc);
         back = v.dcOut;
         const float jetOut = ReadDelay(v.aux, v.w, v.d1);
         v.chiffLp = DspMath::FlushDenormal(0.65f * v.chiffLp + 0.35f * nz);
         const float chiff = (nz - v.chiffLp) * (0.04f + 0.14f * v.tongue) * noiseAmt * v.env;
         v.aux[v.w] = p - 0.5f * back + chiff;
         // No breath, no jet: at rest the jet and the bore gave back 5% more than they took each trip, so the flute
         // swelled up by itself seconds after the key was let go, and never stopped.
         const float air = 0.8f + 0.3f * std::min(1.0f, 5.0f * v.env);
         const float jet = std::tanh(air * (jetOut * (jetOut * jetOut - 1.0f) + kFluteJetAsym * jetOut * jetOut));
         v.bore[v.w] = jet + 0.5f * back;
         out = 0.3f * (v.lp + kFluteEven * v.lp * v.lp);
         break;
      }
      default:
      {
         // Lips: a valve whose opening follows a resonator at the note,
         // driven by the pressure across it (Cook's swinging door), with
         // bell loss in the loop and pressure-dependent wave steepening at ff
         // (Hirschberg 1996).
         v.lp = (1.0f - pole) * boreOut + pole * v.lp;
         const float mouth = 0.3f * p;
         const float boreP = 0.85f * v.lp;
         // Driven by the last sample's pressure: the resonator then turns the phase by exactly a quarter at its
         // peak at every sample rate. Driven by this one it runs a sample early, and high notes went sharp.
         float lip = v.lipG * v.lipX1 - v.lipA1 * v.lipY1 - v.lipA2 * v.lipY2;
         v.lipX1 = mouth - boreP;
         lip = DspMath::FlushDenormal(lip);
         v.lipY2 = v.lipY1;
         v.lipY1 = lip;
         const float open = std::min(1.0f, lip * lip);
         const float x = open * mouth + (1.0f - open) * boreP;
         const float dc = x - v.dcIn + mLoopDcR * v.dcOut;
         v.dcIn = x;
         v.dcOut = DspMath::FlushDenormal(dc);
         v.bore[v.w] = v.dcOut;
         const float steep = boreOut + kBrassSteep * p * boreOut * std::fabs(boreOut);
         out = std::tanh(1.1f * (v.lp + tone * (steep - v.lp)));
         break;
      }
      }
      v.outLp = DspMath::FlushDenormal((1.0f - v.outPole) * out + v.outPole * v.outLp);
      v.bore[v.w] = DspMath::FlushDenormal(v.bore[v.w]);
      v.aux[v.w] = DspMath::FlushDenormal(v.aux[v.w]);
      v.w = (v.w + 1) & kBufMask;
      return v.outLp;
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
      {
         NoteOn(e, inst);
         return;
      }
      for (auto& v : mVoices)
         if (v.active && v.held && v.note == e.note && (v.voiceId == e.voiceId || e.voiceId == 0))
            v.held = false;
   }

   void NoteOn(const NoteEvent& e, int inst)
   {
      // Same note keeps its sounding bore (a re-tongue); else a free voice;
      // else the oldest, cleared.
      int slot = -1;
      for (int k = 0; k < kMaxVoices && slot < 0; k++)
         if (mVoices[k].active && mVoices[k].note == e.note)
            slot = k;
      const bool sameNote = slot >= 0;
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
      WindVoice& v = mVoices[slot];
      const bool fresh = !sameNote || v.instrument != inst;
      if (fresh)
      {
         if (v.active)
            mSteal.Take(v.last);
         v.Clear();
      }
      v.instrument = inst;
      v.active = true;
      v.held = true;
      v.note = e.note;
      v.voiceId = e.voiceId;
      v.velocity = std::clamp(e.velocity, 0.0f, 1.0f);
      if (fresh)
         v.velNow = v.velocity;
      v.bend = e.bendSemitones;
      v.age = mNextAge++;
      v.chunkLeft = 0;
      v.level = std::max(v.level, 1e-3f);
      v.tongue = 1.0f;
   }

   double mSampleRate = 44100.0;
   WindVoice mVoices[kMaxVoices];
   uint64_t mNextAge = 1;
   DspMath::Biquad mHighpass;
   DspMath::DcBlocker mDc;
   DspMath::WhiteNoise mNoise;
   double mVibPhase = 0.0;
   float mLoopDcR = 0.997f;
   float mTongueDecay = 0.9995f;
   float mVelGlide = 0.004f;
   DspMath::StealFade mSteal;
   SwitchFade mSwitch;

   ParamMailbox mMailbox;
   NoteEventQueue* mNoteInbox = nullptr;
   int mNoteCursor = -1;

   std::atomic<float> mAttack{ 30.0f };
   std::atomic<float> mRelease{ 80.0f };
   std::atomic<int> mInstrument{ WindNode::kClarinet };
   std::atomic<float> mClipPitch{ 0.0f };
   std::atomic<int> mActiveVoiceCount{ 0 };
   std::atomic<bool> mReleaseAll{ false };
};

// -------------------------------------------------------------- main thread
WindNode::WindNode() = default;
WindNode::~WindNode() = default;

AudioNode* WindNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioWindNode>();
   return mAudioNode.get();
}

int WindNode::ActiveVoices() const
{
   return mAudioNode ? mAudioNode->ActiveVoices() : 0;
}

void WindNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioWindNode>();
   mAudioNode->PushParams(*this);
}

void WindNode::SweepPostAlter(const std::string& paramName, int& /*frameId*/)
{
   if (paramName == "release" && mAudioNode)
      mAudioNode->ReleaseAll();
}

void WindNode::VisitParams(ParamVisitor& v)
{
   v.Int("instrument", instrument);
   v.Float("breath", breath);
   v.Float("tone", tone);
   v.Float("noise", noise);
   v.Float("vibrato", vibrato);
   v.Float("attack", attack);
   v.Float("release", release);
   v.Float("volume", volume);
}
