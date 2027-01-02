#include "MetallicNode.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

#include "audio/AudioBuffer.h"
#include "audio/AudioNode.h"
#include "audio/AudioVoice.h"
#include "audio/DspMath.h"
#include "audio/MeterRing.h"
#include "audio/NoteEventQueue.h"
#include "audio/ParamMailbox.h"
#include "audio/dsp/MetallicResonator.h"
#include "audio/dsp/SwitchFade.h"

namespace
{
   enum SmoothedParam
   {
      kParamFrequency = 0,
      kParamTransient,
      kParamDecay,
      kParamStiffness,
      kParamCutoff,
      kParamResonance,
      kParamDrive,
      kParamWidth,
      kParamVolume,
      kParamGlide,
      kParamFine,
      kNumSmoothedParams
   };

   inline float MidiNoteToHz(int midiNote, float fineCents = 0.0f)
   {
      return 440.0f * powf(2.0f, (float)(midiNote - 69 + fineCents * 0.01f) / 12.0f);
   }
}

// ---------------------------------------------------------------------------
// AudioMetallicNode (Audio-thread real-time DSP processor)
// ---------------------------------------------------------------------------
class AudioMetallicNode : public AudioNode
{
public:
   static constexpr int kMaxVoices = MetallicNode::kMaxVoices;

   AudioMetallicNode()
   {
      for (int v = 0; v < kMaxVoices; v++)
      {
         mVoices[v].Reset();
      }
   }

   ~AudioMetallicNode() override = default;

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSwitch.Prepare(sampleRate);
      mSwitch.Reset();
      mSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
      mMailbox.PrepareToPlay(mSampleRate);
      mStealL.SetSampleRate(mSampleRate);
      mStealR.SetSampleRate(mSampleRate);
      for (int stage = 0; stage < SynthModes::kMaxFilterStages; stage++)
      {
         mFilterL[stage].SetSampleRate(mSampleRate);
         mFilterR[stage].SetSampleRate(mSampleRate);
      }
      Reset();
   }

   void Reset() override
   {
      for (int v = 0; v < kMaxVoices; v++)
         mVoices[v].Reset();
      for (int stage = 0; stage < SynthModes::kMaxFilterStages; stage++)
      {
         mFilterL[stage].Reset();
         mFilterR[stage].Reset();
      }
      mCombL.Reset();
      mCombR.Reset();
      mStealL.Reset();
      mStealR.Reset();
      mNextAge = 1;
      mFreeRunTriggerTimer = 0;
      mLastNoteHz = 0.0f;
      mHasLastNote = false;
   }

   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override
   {
      mNoteInbox = inbox;
      mNoteCursor = cursor;
   }

   MeterRing& ScopeRing() { return mScopeRing; }
   int ActiveVoices() const { return mActiveVoiceCount.load(std::memory_order_relaxed); }

   void PushParams(const MetallicNode& node, bool manualTrigger)
   {
      mMailbox.Push(kParamFrequency, node.frequency);
      mMailbox.Push(kParamTransient, node.transient);
      mMailbox.Push(kParamDecay, node.decay);
      mMailbox.Push(kParamStiffness, node.stiffness);
      mMailbox.Push(kParamCutoff, node.filterCutoff);
      mMailbox.Push(kParamResonance, node.filterResonance);
      mMailbox.Push(kParamDrive, node.drive);
      mMailbox.Push(kParamWidth, node.width);
      mMailbox.Push(kParamVolume, node.volume);
      mMailbox.Push(kParamGlide, node.glide);
      mMailbox.Push(kParamFine, node.fine);

      mMaterial.store(node.material, std::memory_order_relaxed);
      mOctave.store(node.octave, std::memory_order_relaxed);
      mSemi.store(node.semi, std::memory_order_relaxed);
      mFilterType.store(node.filterType, std::memory_order_relaxed);
      if (manualTrigger)
         mManualStrikeTrigger.store(1, std::memory_order_release);
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      if (output.numChannels <= 0 || output.numFrames <= 0)
         return;

      for (int ch = 0; ch < output.numChannels; ch++)
      {
         if (output.channels[ch])
            std::fill_n(output.channels[ch], output.numFrames, 0.0f);
      }

      float* outL = output.channels[0];
      float* outR = (output.numChannels > 1 && output.channels[1]) ? output.channels[1] : outL;

      const int currentMaterial = mMaterial.load(std::memory_order_relaxed);
      const int currentOctave = mOctave.load(std::memory_order_relaxed);
      const int currentSemi = mSemi.load(std::memory_order_relaxed);
      // A filter type changed under a ringing note is faded across.
      const int wantedFilterType = mFilterType.load(std::memory_order_relaxed);
      int currentFilterType = mSwitch.Primed() ? mSwitch.Active() : wantedFilterType;
      bool manualStrikePending = mManualStrikeTrigger.exchange(0, std::memory_order_acq_rel) != 0;

      const float tuningSemis = (float)(currentOctave * 12 + currentSemi);

      // The block is walked in fixed control-rate chunks. ParamMailbox smoothers
      // advance by exactly one sample per SmoothedValue() call, so reading them
      // once per block would stretch their 5 ms time constant to 5 ms * blockSize
      // (~2.5 s at 512 frames) - which is what made every knob move sound like a
      // multi-second sweep. Advancing them `chunk` times per chunk keeps the
      // smoothing honest while still recomputing voice coefficients only at
      // control rate.
      // Notes land on their own sample: a chunk ends where the next one starts. They used to all start at the top of
      // the block, up to 10 ms early at 512 frames.
      NoteEvent evts[64];
      const int numEvts = mNoteInbox ? mNoteInbox->Pop(mNoteCursor, evts, 64) : 0;
      int nextEvt = 0;
      int frame = 0;
      while (frame < output.numFrames)
      {
         int chunk = std::min(kControlChunk, output.numFrames - frame);
         for (int e = nextEvt; e < numEvts; e++)
            if (evts[e].frameOffset > frame)
            {
               chunk = std::min(chunk, evts[e].frameOffset - frame);
               break;
            }

         float transientVal = 0.0f;
         float decayVal = 0.0f;
         float stiffnessVal = 0.0f;
         float widthVal = 0.0f;
         float fineVal = 0.0f;
         float glideSec = 0.0f;
         float baseFreq = 0.0f;
         for (int s = 0; s < chunk; s++)
         {
            transientVal = mMailbox.SmoothedValue(kParamTransient);
            decayVal = mMailbox.SmoothedValue(kParamDecay);
            stiffnessVal = mMailbox.SmoothedValue(kParamStiffness);
            widthVal = mMailbox.SmoothedValue(kParamWidth);
            fineVal = mMailbox.SmoothedValue(kParamFine);
            glideSec = mMailbox.SmoothedValue(kParamGlide);
            baseFreq = mMailbox.SmoothedValue(kParamFrequency);
         }

         if (mNoteInbox != nullptr)
         {
            // The last chunk also takes anything stamped past the end of the block.
            const bool lastChunk = frame + chunk >= output.numFrames;
            while (nextEvt < numEvts && (evts[nextEvt].frameOffset <= frame || (lastChunk && evts[nextEvt].frameOffset >= output.numFrames)))
            {
               const auto& event = evts[nextEvt++];
               if (event.bendUpdate)
               {
                  // A bend is not a note-off: it retunes the voice below, where the pitch is worked out.
                  for (int v = 0; v < kMaxVoices; v++)
                     if (mVoices[v].active && mVoices[v].voiceId == event.voiceId)
                        mVoices[v].bend = event.bendSemitones;
               }
               else if (event.isNoteOn && event.velocity > 0.0f)
               {
                  const float noteHz = MidiNoteToHz(event.note, fineVal) * powf(2.0f, (tuningSemis + event.bendSemitones) / 12.0f);
                  const int voiceIdx = AllocateVoice();
                  mVoices[voiceIdx].age = mNextAge++;
                  const float startPitch = (mHasLastNote && glideSec > 0.001f) ? mLastNoteHz : noteHz;
                  mVoices[voiceIdx].Trigger(event.note, event.velocity, event.voiceId, noteHz,
                                            transientVal, decayVal, stiffnessVal,
                                            currentMaterial, widthVal, mSampleRate, startPitch);
                  mVoices[voiceIdx].bend = event.bendSemitones;
                  mLastNoteHz = noteHz;
                  mHasLastNote = true;
               }
               else
               {
                  for (int v = 0; v < kMaxVoices; v++)
                  {
                     if (mVoices[v].active && (mVoices[v].voiceId == event.voiceId || mVoices[v].midiNote == event.note))
                        // A struck metal bar doesn't stop ringing when the mallet
                        // lifts - damp toward silence over (at least) the decay
                        // knob's own time instead of the old fixed 0.4s, which
                        // made every note-off collapse a long decay to ~0.3s.
                        mVoices[v].Release(mSampleRate, std::max(0.4f, decayVal));
                  }
               }
            }

            if (manualStrikePending)
            {
               manualStrikePending = false;
               const float noteHz = MidiNoteToHz(60, fineVal) * powf(2.0f, tuningSemis / 12.0f);
               const int voiceIdx = AllocateVoice();
               mVoices[voiceIdx].age = mNextAge++;
               const float startPitch = (mHasLastNote && glideSec > 0.001f) ? mLastNoteHz : noteHz;
               mVoices[voiceIdx].Trigger(60, 0.85f, -1, noteHz,
                                         transientVal, decayVal, stiffnessVal,
                                         currentMaterial, widthVal, mSampleRate, startPitch);
               mLastNoteHz = noteHz;
               mHasLastNote = true;
            }

            // Retune held voices at control rate. Transient is deliberately not
            // consulted here - a knob move must never restrike a sounding voice.
            for (int v = 0; v < kMaxVoices; v++)
            {
               if (!mVoices[v].active || mVoices[v].midiNote < 0)
                  continue;
               const float targetHz = MidiNoteToHz(mVoices[v].midiNote, fineVal) * powf(2.0f, (tuningSemis + mVoices[v].bend) / 12.0f);
               const float glidedHz = mVoices[v].GlideTo(targetHz, glideSec, chunk, mSampleRate);
               mVoices[v].UpdateAcoustics(glidedHz, decayVal, stiffnessVal, currentMaterial, widthVal, mSampleRate);
            }
         }
         else
         {
            // Free-running unpatched note mode
            const float tuningMult = powf(2.0f, (tuningSemis + fineVal * 0.01f) / 12.0f);
            const float freeRunHz = std::clamp(baseFreq * tuningMult, 20.0f, 8000.0f);

            mFreeRunTriggerTimer -= chunk;
            if (manualStrikePending || mFreeRunTriggerTimer <= 0)
            {
               manualStrikePending = false;
               const int voiceIdx = AllocateVoice();
               mVoices[voiceIdx].age = mNextAge++;
               mVoices[voiceIdx].Trigger(60, 0.85f, 0, freeRunHz,
                                         transientVal, decayVal, stiffnessVal,
                                         currentMaterial, widthVal, mSampleRate);

               // Upper bound tracks the decay knob (was capped at 5s) so a
               // long tail isn't cut off by the next free-running strike.
               const float intervalSec = std::clamp(decayVal * 1.2f, 1.5f, 20.0f);
               mFreeRunTriggerTimer = (int)(intervalSec * (float)mSampleRate);
            }

            for (int v = 0; v < kMaxVoices; v++)
            {
               if (!mVoices[v].active)
                  continue;
               const float glidedHz = mVoices[v].GlideTo(freeRunHz, glideSec, chunk, mSampleRate);
               mVoices[v].UpdateAcoustics(glidedHz, decayVal, stiffnessVal, currentMaterial, widthVal, mSampleRate);
            }
         }

         // Render this control chunk
         for (int i = frame; i < frame + chunk; i++)
         {
            const float cutoffHz = std::clamp(mMailbox.SmoothedValue(kParamCutoff), 20.0f, (float)mSampleRate * 0.48f);
            const float resQ = std::clamp(0.5f + mMailbox.SmoothedValue(kParamResonance) * 8.0f, 0.5f, 10.0f);
            const float driveAmount = mMailbox.SmoothedValue(kParamDrive);
            const float masterVol = mMailbox.SmoothedValue(kParamVolume);

            for (int stage = 0; stage < SynthModes::kMaxFilterStages; stage++)
            {
               mFilterL[stage].SetCutoff(cutoffHz, resQ);
               mFilterR[stage].SetCutoff(cutoffHz, resQ);
            }

            if (mSwitch.Tick(wantedFilterType))
               currentFilterType = mSwitch.Active();

            float sL = mStealL.Next();
            float sR = mStealR.Next();

            for (int v = 0; v < kMaxVoices; v++)
            {
               if (mVoices[v].active)
               {
                  mVoices[v].Process(sL, sR);
               }
            }

            // Soft body saturation
            if (driveAmount > 0.001f)
            {
               const float driveGain = 1.0f + driveAmount * 2.5f;
               sL = DspMath::FastTanh(sL * driveGain);
               sR = DspMath::FastTanh(sR * driveGain);
            }

            // Master Shaping Filter
            const int synthFilterType = MetallicDsp::FilterModeToSynthType(currentFilterType);
            if (SynthModes::IsCombFilter(synthFilterType))
            {
               // resQ above is already the SmoothedValue(kParamResonance) read
               // for this sample, remapped 0..1 -> 0.5..10.0 Q - recovering the
               // raw 0..1 here instead of calling SmoothedValue() again, which
               // would double-advance that smoother's one-sample-per-call state.
               const float rawResonance = std::clamp((resQ - 0.5f) / 8.0f, 0.0f, 1.0f);
               const bool negative = SynthModes::CombIsNegative(synthFilterType);
               const float combFb = DspMath::CombFeedbackFromResonance(rawResonance);
               mCombL.SetParams(cutoffHz, combFb, negative, mSampleRate);
               mCombR.SetParams(cutoffHz, combFb, negative, mSampleRate);
               sL = mCombL.Process(sL);
               sR = mCombR.Process(sR);
            }
            const int stages = SynthModes::IsCombFilter(synthFilterType) ? 0 : SynthModes::FilterStages(synthFilterType);
            if (stages > 0)
            {
               const int shape = SynthModes::FilterShapeOf(synthFilterType);
               float* chans[2] = { &sL, &sR };
               DspMath::TptSvf* filters[2] = { mFilterL, mFilterR };
               for (int ch = 0; ch < 2; ch++)
               {
                  float x = *chans[ch];
                  for (int stage = 0; stage < stages; stage++)
                  {
                     const auto out = filters[ch][stage].Process(x);
                     switch (shape)
                     {
                     case SynthModes::kShapeHigh:  x = out.high;  break;
                     case SynthModes::kShapeBand:  x = out.band;  break;
                     case SynthModes::kShapeNotch: x = out.notch; break;
                     default:                      x = out.low;  break;
                     }
                  }
                  *chans[ch] = x;
               }
            }

            sL *= masterVol * mSwitch.Gain();
            sR *= masterVol * mSwitch.Gain();
            if (!std::isfinite(sL)) sL = 0.0f;
            if (!std::isfinite(sR)) sR = 0.0f;

            outL[i] = std::clamp(sL, -4.0f, 4.0f);
            if (outR != outL)
               outR[i] = std::clamp(sR, -4.0f, 4.0f);

            // Decimated mono sum to scope ring
            if ((i & 7) == 0)
            {
               const float s = 0.5f * (outL[i] + outR[i]);
               mScopeRing.Write(&s, 1);
            }
         }

         frame += chunk;
      }

      // Voice count publication
      int activeCount = 0;
      for (int v = 0; v < kMaxVoices; v++)
      {
         if (mVoices[v].active)
            activeCount++;
      }
      mActiveVoiceCount.store(activeCount, std::memory_order_relaxed);
   }

private:
   int AllocateVoice()
   {
      for (int v = 0; v < kMaxVoices; v++)
      {
         if (!mVoices[v].active)
            return v;
      }
      int oldestIdx = 0;
      uint64_t oldestAge = UINT64_MAX;
      for (int v = 0; v < kMaxVoices; v++)
      {
         if (mVoices[v].age < oldestAge)
         {
            oldestAge = mVoices[v].age;
            oldestIdx = v;
         }
      }
      mStealL.Take(mVoices[oldestIdx].lastL);
      mStealR.Take(mVoices[oldestIdx].lastR);
      return oldestIdx;
   }

   // Control-rate subdivision: voice coefficients are recomputed at most this
   // often, independent of the host's block size.
   static constexpr int kControlChunk = 32;

   double mSampleRate = 44100.0;
   MetallicDsp::MetallicVoice mVoices[kMaxVoices];
   uint64_t mNextAge = 1;
   int mFreeRunTriggerTimer = 0;
   float mLastNoteHz = 0.0f;
   bool mHasLastNote = false;

   ParamMailbox mMailbox;
   NoteEventQueue* mNoteInbox = nullptr;
   int mNoteCursor = -1;
   MeterRing mScopeRing;

   DspMath::TptSvf mFilterL[SynthModes::kMaxFilterStages];
   DspMath::TptSvf mFilterR[SynthModes::kMaxFilterStages];
   DspMath::CombFilter mCombL;
   DspMath::CombFilter mCombR;
   DspMath::StealFade mStealL, mStealR;

   std::atomic<int> mMaterial{ MetallicDsp::kSteel };
   std::atomic<int> mOctave{ 0 };
   std::atomic<int> mSemi{ 0 };
   std::atomic<int> mFilterType{ MetallicDsp::kFilterLP24 };
   SwitchFade mSwitch;
   std::atomic<int> mManualStrikeTrigger{ 0 };
   std::atomic<int> mActiveVoiceCount{ 0 };
};

// ---------------------------------------------------------------------------
// MetallicNode (Main thread node model & parameter management)
// ---------------------------------------------------------------------------
MetallicNode::MetallicNode()
{
   SetMaterialPreset(MetallicDsp::kSteel);
}

MetallicNode::~MetallicNode() = default;

void MetallicNode::SetMaterialPreset(int preset)
{
   material = std::clamp(preset, 0, (int)MetallicDsp::kNumMaterials - 1);
   auto prof = MetallicDsp::GetMaterialProfile(material);
   stiffness = prof.defaultStiffness;
   decay = prof.defaultDecay;
   transient = prof.strikeHardness * 0.8f;
}

void MetallicNode::TriggerStrike()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioMetallicNode>();
   mAudioNode->PushParams(*this, true);
}

void MetallicNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;

   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioMetallicNode>();

   mAudioNode->PushParams(*this, false);
}

AudioNode* MetallicNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioMetallicNode>();
   return mAudioNode.get();
}

int MetallicNode::ReadScope(float* out, int capacity)
{
   return mAudioNode ? mAudioNode->ScopeRing().Read(out, capacity) : 0;
}

int MetallicNode::ActiveVoices() const
{
   return mAudioNode ? mAudioNode->ActiveVoices() : 0;
}

void MetallicNode::VisitParams(ParamVisitor& v)
{
   v.Int("material", material);
   v.Float("transient", transient);
   v.Float("decay", decay);
   v.Float("stiffness", stiffness);
   v.Float("frequency", frequency);
   v.Int("octave", octave);
   v.Int("semi", semi);
   // Loaded unchecked: the body indexes OctaveNames/SemiNames with these and the
   // audio thread does note + octave * 12 + semi. Same range as the dropdowns.
   octave = std::clamp(octave, -4, 4);
   semi = std::clamp(semi, -12, 12);
   v.Float("fine", fine);
   v.Float("glide", glide);
   v.Int("filterType", filterType);
   v.Float("filterCutoff", filterCutoff);
   v.Float("filterResonance", filterResonance);
   v.Float("drive", drive);
   v.Float("width", width);
   v.Float("volume", volume);
}
