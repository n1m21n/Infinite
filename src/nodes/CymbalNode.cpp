#include "nodes/CymbalNode.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

#include "audio/AudioNode.h"
#include "audio/DspMath.h"
#include "audio/NoteEventQueue.h"
#include "audio/ParamMailbox.h"
#include "audio/dsp/DomeKernel.h"

namespace
{
enum
{
   kParamVolume = 0
};

// The dome knob moves in steps, and each step's tables are built once for the whole app, on the
// main thread, then only read.
constexpr int kDomeSteps = 21;

const DomeDsp::Shell* DomeFor(float dome)
{
   static std::mutex lock;
   static std::unique_ptr<DomeDsp::Shell> built[kDomeSteps];
   const int step = std::clamp((int)std::lround(dome * (kDomeSteps - 1)), 0, kDomeSteps - 1);
   const std::lock_guard<std::mutex> guard(lock);
   if (!built[step])
   {
      DomeDsp::Config c;
      c.dome = DomeDsp::kNodeDomeMost * step / (kDomeSteps - 1);
      c.modes = DomeDsp::kNodeModes;
      c.prune = DomeDsp::kNodePrune;
      built[step] = std::make_unique<DomeDsp::Shell>();
      built[step]->Build(c);
   }
   return built[step].get();
}
}

// ------------------------------------------------------------- audio thread
class AudioCymbalNode : public AudioNode
{
public:
   // Blocks can arrive before PrepareToPlay, so there is a plate from the start.
   AudioCymbalNode()
   {
      mShell.store(DomeFor(CymbalNode().dome), std::memory_order_release);
      UseShell();
   }

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
      mMailbox.PrepareToPlay(mSampleRate);
      mDcL.SetSampleRate(mSampleRate);
      mDcR.SetSampleRate(mSampleRate);
      mUsed = nullptr;
      UseShell();
      Reset();
   }

   void Reset() override
   {
      mPlate.Reset();
      mAirL.Reset();
      mAirR.Reset();
      mDcL.Reset();
      mDcR.Reset();
      mRinging.store(false, std::memory_order_relaxed);
   }

   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override
   {
      mNoteInbox = inbox;
      mNoteCursor = cursor;
   }

   void SetClipPitchOverride(float semitones) override { mClipPitch.store(semitones, std::memory_order_relaxed); }

   bool Ringing() const { return mRinging.load(std::memory_order_relaxed); }

   void PushParams(const CymbalNode& n)
   {
      mShell.store(DomeFor(std::clamp(n.dome, 0.0f, 1.0f)), std::memory_order_release);
      mMailbox.Push(kParamVolume, std::clamp(n.volume, 0.0f, 1.0f));
      mPosition.store(std::clamp(n.position, 0.0f, 1.0f), std::memory_order_relaxed);
      mHardness.store(std::clamp(n.hardness, 0.0f, 1.0f), std::memory_order_relaxed);
      mCrash.store(std::clamp(n.crash, 0.0f, 1.0f), std::memory_order_relaxed);
      mDecay.store(std::clamp(n.decay, 0.3f, 20.0f), std::memory_order_relaxed);
      mDamp.store(std::clamp(n.damp, 0.0f, 1.0f), std::memory_order_relaxed);
      mTune.store(std::clamp(n.tune, -24.0f, 24.0f), std::memory_order_relaxed);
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
      UseShell();
      Retune();

      for (int i = 0; i < output.numFrames; i++)
      {
         while (nextEvt < numEvts && evts[nextEvt].frameOffset <= i)
            HandleEvent(evts[nextEvt++]);
         float l = 0.0f, r = 0.0f;
         mPlate.Step(mPickL, mPickR, l, r);
         mGain += (mGainTarget - mGain) * 0.002f;
         const float volume = mMailbox.SmoothedValue(kParamVolume);
         float yL = DspMath::SoftCeiling(mDcL.Process(mAirL.Process(l) * mGain)) * volume;
         float yR = DspMath::SoftCeiling(mDcR.Process(mAirR.Process(r) * mGain)) * volume;
         if (!std::isfinite(yL) || !std::isfinite(yR))
         {
            yL = yR = 0.0f;
            Reset();
         }
         outL[i] = yL;
         if (outR)
            outR[i] = yR;
      }
      while (nextEvt < numEvts)
         HandleEvent(evts[nextEvt++]);
      mRinging.store(!mPlate.Quiet(), std::memory_order_relaxed);
   }

private:
   // Pitch, bend and decay reach a ringing plate once a block.
   void Retune()
   {
      const float semis = (float)(mNote - 69) + mBend + mClipPitch.load(std::memory_order_relaxed) + mTune.load(std::memory_order_relaxed);
      const float hz = std::clamp(440.0f * std::exp2(semis / 12.0f), 25.0f, (float)DomeDsp::kMaxBaseHz);
      const float decay = mDecay.load(std::memory_order_relaxed);
      const float damp = mDamp.load(std::memory_order_relaxed);
      if (hz == mTunedHz && decay == mTunedDecay && damp == mTunedDamp)
         return;
      mTunedHz = hz;
      mTunedDecay = decay;
      mTunedDamp = damp;
      mAirL.Tune(DomeDsp::kAirCorner * hz, mSampleRate);
      mAirR.Tune(DomeDsp::kAirCorner * hz, mSampleRate);
      mPlate.Tune(hz, decay, DomeDsp::NodeT60High(decay, damp), 20000.0);
   }

   // A new dome height is a new plate: what was ringing stops.
   void UseShell()
   {
      const DomeDsp::Shell* shell = mShell.load(std::memory_order_acquire);
      if (shell == mUsed || !shell)
         return;
      mUsed = shell;
      mPlate.Setup(shell, mSampleRate);
      mPlate.Pickup(mPickL, DomeDsp::kPickLr, DomeDsp::kPickLa);
      mPlate.Pickup(mPickR, DomeDsp::kPickRr, DomeDsp::kPickRa);
      mTunedHz = mTunedDecay = mTunedDamp = -1.0f;
   }

   void HandleEvent(const NoteEvent& e)
   {
      if (e.bendUpdate)
      {
         if (e.voiceId == mVoiceId)
         {
            mBend = e.bendSemitones;
            Retune();
         }
         return;
      }
      if (!e.isNoteOn || e.velocity <= 0.0f)
         return; // a struck plate rings on after its note
      mNote = std::clamp(e.note, 0, 127);
      mVoiceId = e.voiceId;
      mBend = e.bendSemitones;
      Retune();

      const float velocity = std::clamp(e.velocity, 0.0f, 1.0f);
      const float position = mPosition.load(std::memory_order_relaxed);
      const float hardness = mHardness.load(std::memory_order_relaxed);
      const float crash = mCrash.load(std::memory_order_relaxed);
      const DomeDsp::Strike s = DomeDsp::NodeStrike(hardness, crash, velocity);
      mGainTarget = DomeDsp::NodeLevel(hardness) * DomeDsp::OutputGain(DomeDsp::MaxForce(crash));
      if (mPlate.Quiet())
         mGain = mGainTarget;
      mPlate.Hit(s.force, s.ms, DomeDsp::StrikeRadius(position), DomeDsp::kStrikeAngle);
   }

   double mSampleRate = 48000.0;
   DomeDsp::Dome mPlate;
   const DomeDsp::Shell* mUsed = nullptr;
   std::atomic<const DomeDsp::Shell*> mShell{ nullptr };
   DomeDsp::Radiation mAirL, mAirR;
   float mPickL[DomeDsp::kMaxModes] = {}, mPickR[DomeDsp::kMaxModes] = {};
   DspMath::DcBlocker mDcL, mDcR;
   float mGain = 0.0f, mGainTarget = 0.0f;

   int mNote = 60, mVoiceId = 0;
   float mBend = 0.0f;
   float mTunedHz = -1.0f, mTunedDecay = -1.0f, mTunedDamp = -1.0f;

   ParamMailbox mMailbox;
   NoteEventQueue* mNoteInbox = nullptr;
   int mNoteCursor = -1;

   std::atomic<float> mPosition{ 0.6f };
   std::atomic<float> mHardness{ 0.55f };
   std::atomic<float> mCrash{ 0.55f };
   std::atomic<float> mDecay{ 6.0f };
   std::atomic<float> mDamp{ 0.4f };
   std::atomic<float> mTune{ 0.0f };
   std::atomic<float> mClipPitch{ 0.0f };
   std::atomic<bool> mRinging{ false };
};

// -------------------------------------------------------------- main thread
CymbalNode::CymbalNode() = default;
CymbalNode::~CymbalNode() = default;

AudioNode* CymbalNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioCymbalNode>();
   return mAudioNode.get();
}

bool CymbalNode::Ringing() const
{
   return mAudioNode && mAudioNode->Ringing();
}

void CymbalNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioCymbalNode>();
   mAudioNode->PushParams(*this);
}

void CymbalNode::VisitParams(ParamVisitor& v)
{
   v.Float("position", position);
   v.Float("hardness", hardness);
   v.Float("crash", crash);
   v.Float("dome", dome);
   v.Float("decay", decay);
   v.Float("damp", damp);
   v.Float("tune", tune);
   v.Float("volume", volume);
}
