#include "NoteNodes.h"
#include "audio/SongChords.h"

#include <algorithm>
#include <chrono>
#include <atomic>
#include <cassert>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <unordered_map>

#include "audio/AudioBuffer.h"
#include "audio/AudioNode.h"
#include "audio/AudioVoice.h"
#include "audio/DspMath.h"
#include "audio/MidiFile.h"
#include "audio/MusicTime.h"
#include "audio/NoteTheory.h"
#include "audio/NoteEventQueue.h"
#include "audio/SampleSlot.h"
#include "core/Transport.h"
#include "platform/Platform.h"

namespace
{
   // A length in samples from params (hold ms, gate %, step rate, swing) as an
   // offset from now. A plain (uint64_t) cast is undefined for a negative
   // length (lengthSteps 0 - 0.15), NaN, or a product of two large params, so
   // those saturate to 0 or ~2^62 (a note-off that never arrives in practice).
   inline uint64_t SampleCount(double samples)
   {
      return samples > 0.0 ? (uint64_t)std::min(samples, 4.0e18) : 0;
   }
   // A patch file is outside input and its ints load unchecked. Keep a loaded
   // key inside the tables the bodies and the audio thread index: root wraps to
   // its pitch class, and an unknown scale plays as major, the same fallback
   // MusicTime::ScaleTable uses.
   void SanitizeLoadedKey(int& root, int& scale)
   {
      root = ((root % 12) + 12) % 12;
      if (scale < 0 || scale >= MusicTime::kNumScaleTypes)
         scale = MusicTime::kMajor;
   }

   void SanitizeLoadedRange(int& lo, int& hi)
   {
      lo = std::clamp(lo, 0, 127);
      hi = std::clamp(hi, 0, 127);
   }

   // Held-key bitmap helpers: 128 MIDI notes as two 64-bit words, published
   // by the audio thread and read by the UI. Two relaxed atomic loads is a
   // cheaper and far simpler cross-thread surface than 128 flags or a ring,
   // and a keyboard display that is one block stale is indistinguishable
   // from a live one.
   inline void SetKeyBit(std::atomic<uint64_t>* words, int note, bool on)
   {
      if (note < 0 || note > 127)
         return;
      const int w = note >> 6;
      const uint64_t bit = 1ull << (note & 63);
      uint64_t cur = words[w].load(std::memory_order_relaxed);
      words[w].store(on ? (cur | bit) : (cur & ~bit), std::memory_order_relaxed);
   }

   // Small fixed-capacity NoteEvent::voiceId -> Value map, real-time-safe (no
   // allocation, linear scan bounded by Capacity - fine at the handful of
   // concurrent voices any of these nodes actually carry). Consumers that
   // used to key per-note bookkeeping with `T x[128]` can't do that for
   // voiceId: unlike a MIDI note, it isn't bounded 0-127, it only grows.
   template <typename Value, int Capacity>
   class VoiceIdMap
   {
   public:
      Value* Find(int voiceId)
      {
         for (auto& e : mEntries)
            if (e.used && e.voiceId == voiceId)
               return &e.value;
         return nullptr;
      }

      // Returns the existing entry for voiceId, or a freshly value-initialized
      // one. If the table is somehow full of *other* voiceIds (shouldn't
      // happen given bounded per-block event counts), overwrites slot 0
      // rather than silently dropping the voice.
      Value& GetOrInsert(int voiceId)
      {
         if (Value* v = Find(voiceId))
            return *v;
         for (auto& e : mEntries)
         {
            if (!e.used)
            {
               e.used = true;
               e.voiceId = voiceId;
               e.value = Value {};
               return e.value;
            }
         }
         mEntries[0] = Entry { true, voiceId, Value {} };
         return mEntries[0].value;
      }

      void Erase(int voiceId)
      {
         for (auto& e : mEntries)
         {
            if (e.used && e.voiceId == voiceId)
            {
               e.used = false;
               return;
            }
         }
      }

      void Clear()
      {
         for (auto& e : mEntries)
            e.used = false;
      }

      // fn(int voiceId, Value& value) -> bool; returning true erases the
      // entry once fn returns (safe to do from inside fn - this only flips
      // a flag on the current slot, no other entries move).
      template <typename Fn>
      void ForEach(Fn&& fn)
      {
         for (auto& e : mEntries)
         {
            if (e.used && fn(e.voiceId, e.value))
               e.used = false;
         }
      }

   private:
      struct Entry
      {
         bool used = false;
         int voiceId = 0;
         Value value {};
      };
      Entry mEntries[Capacity];
   };

   // The step clock shared by Arpeggiator, Note Sequencer, Random Note Gen and
   // Chorder: which step boundaries (multiples of stepBeats) fall inside this
   // audio block, and on which frame.
   //
   // AdvanceAudioClock has already run when a node's ProcessBlock does, so
   // Beats() is the block's end. Polling it (sampleAccurate false, patches
   // saved before the fix) fires a boundary anywhere in the block at frame 0:
   // up to one block early. Sample-accurate mode walks the block's own beat
   // span from BlockStartBeats() (as MIDI File and MIDI Out do) and splits it
   // at the loop end on the lap block, so the step at the loop start lands on
   // the wrap frame. The span after a seek, a start or a tempo jump fires the
   // step under the playhead at the span's first frame, as polling did. While
   // the transport is stopped nothing fires.
   struct StepTick
   {
      long long step;
      int frame;
   };

   class StepClock
   {
   public:
      static constexpr int kMaxTicks = 64;

      void Reset()
      {
         mLastStep = -1;
         mExpectedBeat = -1.0;
      }

      long long LastStep() const { return mLastStep; }

      int Ticks(double stepBeats, double bpm, double sampleRate, int numFrames, bool sampleAccurate, StepTick* out)
      {
         const Transport& tr = Transport::Instance();
         if (!tr.IsPlaying())
         {
            // Stopped: nothing fires, and nothing counts as played, so Play after Return to Start
            // plays the step under the playhead instead of having spent it on the stopped seek.
            Reset();
            return 0;
         }
         if (!sampleAccurate || sampleRate <= 0.0 || numFrames <= 0)
         {
            mExpectedBeat = -1.0;
            const long long step = (long long)std::floor(tr.Beats() / stepBeats);
            if (step == mLastStep)
               return 0;
            mLastStep = step;
            out[0] = { step, 0 };
            return 1;
         }

         const double beatsPerFrame = std::max(1.0, bpm) / (60.0 * sampleRate);
         const double b0 = tr.BlockStartBeats();
         const double b1 = b0 + (double)numFrames * beatsPerFrame;
         int count = 0;
         auto span = [&](double from, double to, int frame0, bool jumped)
         {
            if (jumped)
            {
               const long long step = (long long)std::floor(from / stepBeats + 1e-9);
               if (step != mLastStep && count < kMaxTicks)
               {
                  mLastStep = step;
                  out[count++] = { step, frame0 };
               }
            }
            for (long long k = (long long)std::ceil(from / stepBeats - 1e-9); (double)k * stepBeats < to - 1e-9; k++)
            {
               if (k == mLastStep)
                  continue;
               if (count >= kMaxTicks)
                  break;
               const int frame = frame0 + (int)std::lround(((double)k * stepBeats - from) / beatsPerFrame);
               mLastStep = k;
               out[count++] = { k, std::clamp(frame, 0, numFrames - 1) };
            }
         };

         // Half a frame of slack: BlockStartBeats() is the transport's own
         // sum, the expectation is ours.
         const bool jumped = mExpectedBeat < 0.0 || std::fabs(b0 - mExpectedBeat) > beatsPerFrame * 0.5;
         const double from = jumped ? b0 : mExpectedBeat;
         const double loopStart = tr.LoopStartBeats(), loopEnd = tr.LoopEndBeats();
         if (tr.LoopEnabled() && !tr.LoopSuspended() && loopEnd > loopStart && b0 < loopEnd && b1 >= loopEnd)
         {
            const int wrapFrame = std::clamp((int)std::ceil((loopEnd - b0) / beatsPerFrame - 1e-6), 0, numFrames - 1);
            span(from, loopEnd, 0, jumped);
            const double after = loopStart + std::fmod(b1 - loopStart, loopEnd - loopStart);
            if ((loopEnd - b0) / beatsPerFrame > (double)numFrames - 1.0)
               mExpectedBeat = -1.0; // the wrap is the next block's first frame: it fires there
            else
            {
               span(loopStart, after, wrapFrame, true);
               mExpectedBeat = after;
            }
         }
         else
         {
            span(from, b1, 0, jumped);
            mExpectedBeat = b1;
         }
         return count;
      }

   private:
      long long mLastStep = -1;
      double mExpectedBeat = -1.0;
   };

   // Quantized restart (Note Sequencer, Arpeggiator, MIDI File; after Ricardo
   // Palmieri's Turbo fork): a press starts the pattern again from its top on
   // the Transport launch grid (MusicTime::LaunchQuantize, the rule the
   // Switchers' manual slot already follows), or at the next step / at once
   // when the grid is "none" or the transport is stopped. The main thread only
   // counts presses; the audio thread owns the wait.
   class RestartLatch
   {
   public:
      // Main thread.
      void Request() { mRequests.fetch_add(1, std::memory_order_relaxed); }
      bool Armed() const { return mArmed.load(std::memory_order_relaxed); }

      // Audio thread, once per block before any Due(): picks up a new press
      // and aims it at the first grid line at or after `beats`. A second press
      // while one waits re-aims it from here.
      void Poll(double beats, bool playing)
      {
         const unsigned r = mRequests.load(std::memory_order_relaxed);
         if (r == mSeen)
            return;
         mSeen = r;
         mQ = playing ? Transport::Instance().LaunchQuantize() : (int)MusicTime::kLaunchNone;
         mGrid = MusicTime::LaunchQuantizeBeats(mQ);
         mTarget = MusicTime::NextLaunchBeat(beats, mQ);
         mPending = true;
         mArmed.store(true, std::memory_order_relaxed);
      }

      // Audio thread: true once, at the first point (a step tick, a block
      // start) at transport beat `beat` that is on or past the line. A seek
      // back by more than a grid step re-aims at the next line from there.
      bool Due(double beat)
      {
         if (!mPending)
            return false;
         if (mGrid > 0.0)
         {
            if (beat < mTarget - mGrid - 1e-9)
               mTarget = MusicTime::NextLaunchBeat(beat, mQ);
            if (beat < mTarget - 1e-9)
               return false;
         }
         mPending = false;
         mArmed.store(false, std::memory_order_relaxed);
         return true;
      }

      // Audio thread: the transport line this restart waits for, or -1 when
      // it lands on the next point whatever its beat.
      double TargetBeat() const { return mPending && mGrid > 0.0 ? mTarget : -1.0; }

      // Audio thread: drop a waiting press (and any not yet seen).
      void Cancel()
      {
         mSeen = mRequests.load(std::memory_order_relaxed);
         mPending = false;
         mArmed.store(false, std::memory_order_relaxed);
      }

   private:
      std::atomic<unsigned> mRequests { 0 };
      std::atomic<bool> mArmed { false };
      unsigned mSeen = 0;
      bool mPending = false;
      int mQ = 0;
      double mGrid = 0.0;
      double mTarget = 0.0;
   };
}

// The Restart glyph reports its held level once per drawn frame. A node that is
// culled (scrolled away, panel closed) while the button is held stops reporting,
// so a release goes unseen and the stored level stays high: the next press would
// then never look like a rising edge. A level older than this counts as released.
static bool RestartRisingEdge(bool level, bool& stored, long long& stampMs)
{
   const long long now = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now().time_since_epoch()).count();
   if (stored && now - stampMs > 250)
      stored = false;
   const bool rising = level && !stored;
   stored = level;
   stampMs = now;
   return rising;
}

// ------------------------------------------------------------------ MIDI Notes
class AudioMidiNotesNode : public AudioNode
{
public:
   void PrepareToPlay(double /*sampleRate*/, int /*maxBlockSize*/) override
   {
      // Start at the live end of the stream: a topology rebuild shouldn't
      // replay every note played since the app launched.
      mCursor = Platform::MidiNoteStreamPosition();
      for (int k = 0; k < 128; k++)
      {
         mVoiceLive[k] = false;
         mLastBend[k] = 0.0f;
         mLastPressure[k] = 0.0f;
         mLastSlide[k] = 0.0f;
      }
      mHeld[0].store(0, std::memory_order_relaxed);
      mHeld[1].store(0, std::memory_order_relaxed);
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& /*output*/) override
   {
      const int channelFilter = mChannel.load(std::memory_order_relaxed);
      const int transpose = mTranspose.load(std::memory_order_relaxed);
      const float velScale = mVelocityScale.load(std::memory_order_relaxed);
      const bool mpe = mMpe.load(std::memory_order_relaxed);
      const float mpeRange = mMpeRange.load(std::memory_order_relaxed);

      // Bounded: at most 64 messages per block, the same cap every note
      // consumer in the system uses on its Pop.
      Platform::MidiNoteMessage msgs[64];
      const int n = Platform::MidiReadNotesSince(mCursor, msgs, 64);

      const unsigned int deviceFilter = mDevice.load(std::memory_order_relaxed);
      for (int i = 0; i < n; i++)
      {
         // Inside a plugin every note comes from the host (device 0), whatever the patch was
         // bound to in the app.
         if (deviceFilter != 0 && !Platform::PluginModeActive() && (unsigned int)msgs[i].device != deviceFilter)
            continue;
         if (channelFilter >= 0 && msgs[i].channel != channelFilter)
            continue;
         int note = msgs[i].note + transpose;
         if (note < 0 || note > 127)
            continue;

         if (mUseGlobalScale.load(std::memory_order_relaxed))
            note = std::clamp(MusicTime::SnapToScale(note, Transport::Instance().Key(), Transport::Instance().Scale(), MusicTime::kSnapNearest), 0, 127);

         NoteEvent e;
         e.note = note;
         e.velocity = std::clamp(msgs[i].velocity01 * velScale, 0.0f, 1.0f);
         e.isNoteOn = msgs[i].isNoteOn;
         // See MidiNotesNode's header comment: Platform's ring carries no
         // sample timestamp, so everything lands at the block boundary.
         e.frameOffset = 0;
         e.source = this;
         if (e.isNoteOn)
         {
            e.voiceId = NextVoiceId();
            mActiveVoiceId[msgs[i].note] = e.voiceId;
            mMappedNote[msgs[i].note] = note;
            // MPE: the member channel's bend was sent before the note-on, so
            // the voice must start at it, not at zero and jump on the next
            // bend message.
            mVoiceChannel[msgs[i].note] = (signed char)msgs[i].channel;
            mVoiceLive[msgs[i].note] = true;
            if (mpe)
            {
               mLastBend[msgs[i].note] = MpeBend(msgs[i].channel, mpeRange);
               e.bendSemitones = mLastBend[msgs[i].note];
               // Pressure and slide likewise arrive before the note-on (2.15).
               mLastPressure[msgs[i].note] = Platform::MidiChannelPressure(msgs[i].channel);
               mLastSlide[msgs[i].note] = Platform::MidiChannelSlide(msgs[i].channel);
               e.pressure = mLastPressure[msgs[i].note];
               e.slide = mLastSlide[msgs[i].note];
               e.hasExpression = true;
            }
         }
         else
         {
            e.voiceId = mActiveVoiceId[msgs[i].note];
            e.note = mMappedNote[msgs[i].note];
            mVoiceLive[msgs[i].note] = false;
         }
         mOutbox.Push(e);

         SetKeyBit(mHeld, note, e.isNoteOn);
         if (e.isNoteOn)
            mLastNote.store(note, std::memory_order_relaxed);
      }

      // MPE: each held note follows its own member channel's pitch bend,
      // pressure and slide. One bendUpdate per note whose bend moved by more
      // than a hundredth of a semitone, or whose pressure or slide moved by
      // more than one 7-bit step, so a streaming controller does not flood
      // the chain.
      if (mpe)
      {
         for (int k = 0; k < 128; k++)
         {
            if (!mVoiceLive[k])
               continue;
            const float bend = MpeBend(mVoiceChannel[k], mpeRange);
            const float pressure = Platform::MidiChannelPressure(mVoiceChannel[k]);
            const float slide = Platform::MidiChannelSlide(mVoiceChannel[k]);
            if (std::fabs(bend - mLastBend[k]) < 0.01f && std::fabs(pressure - mLastPressure[k]) < 0.004f
                && std::fabs(slide - mLastSlide[k]) < 0.004f)
               continue;
            mLastBend[k] = bend;
            mLastPressure[k] = pressure;
            mLastSlide[k] = slide;
            mOutbox.Push(ExpressionUpdate(k));
         }
      }
      else
      {
         // Switching MPE off mid-note must not leave a voice bent or pressed.
         for (int k = 0; k < 128; k++)
         {
            if (!mVoiceLive[k] || (mLastBend[k] == 0.0f && mLastPressure[k] == 0.0f && mLastSlide[k] == 0.0f))
               continue;
            mLastBend[k] = 0.0f;
            mLastPressure[k] = 0.0f;
            mLastSlide[k] = 0.0f;
            mOutbox.Push(ExpressionUpdate(k));
         }
      }
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }

   // Main thread only.
   void PushParams(const MidiNotesNode& n)
   {
      mChannel.store(n.channel, std::memory_order_relaxed);
      mDevice.store(n.ResolvedDevice(), std::memory_order_relaxed);
      mTranspose.store(n.transpose, std::memory_order_relaxed);
      mVelocityScale.store(n.velocityScale, std::memory_order_relaxed);
      mUseGlobalScale.store(n.useGlobalScale, std::memory_order_relaxed);
      mMpe.store(n.mpe, std::memory_order_relaxed);
      mMpeRange.store(std::clamp(n.mpeBendRange, 1.0f, 96.0f), std::memory_order_relaxed);
   }

   uint64_t HeldWord(int w) const { return mHeld[w].load(std::memory_order_relaxed); }
   int LastNote() const { return mLastNote.load(std::memory_order_relaxed); }

private:
   // Semitones for a note on `channel`: its member channel's bend over the
   // member range, plus the master channel's bend over the standard +-2. A
   // note on the master channel itself (a non-MPE keyboard) gets the master
   // bend alone, so turning MPE on never breaks an ordinary controller.
   static float MpeBend(int channel, float memberRange)
   {
      const float master = Platform::MidiChannelBend(0) * 2.0f;
      if (!Platform::MidiIsMpeMemberChannel(channel))
         return master;
      return Platform::MidiChannelBend(channel) * memberRange + master;
   }

   NoteEvent ExpressionUpdate(int key) const
   {
      NoteEvent u;
      u.note = mMappedNote[key];
      u.isNoteOn = false;
      u.bendUpdate = true;
      u.bendSemitones = mLastBend[key];
      u.pressure = mLastPressure[key];
      u.slide = mLastSlide[key];
      u.hasExpression = true;
      u.voiceId = mActiveVoiceId[key];
      u.source = this;
      return u;
   }

   NoteEventQueue mOutbox;
   unsigned long long mCursor = 0;
   int mActiveVoiceId[128] = {};
   int mMappedNote[128] = {};
   signed char mVoiceChannel[128] = {};
   bool mVoiceLive[128] = {};
   float mLastBend[128] = {};
   float mLastPressure[128] = {};
   float mLastSlide[128] = {};
   std::atomic<bool> mMpe { false };
   std::atomic<float> mMpeRange { 48.0f };

   std::atomic<uint64_t> mHeld[2] { { 0 }, { 0 } };
   std::atomic<int> mLastNote { -1 };
   std::atomic<int> mChannel { -1 };
   std::atomic<unsigned int> mDevice { 0 };   // 0 = every input
   std::atomic<int> mTranspose { 0 };
   std::atomic<float> mVelocityScale { 1.0f };
   std::atomic<bool> mUseGlobalScale { false };
};

MidiNotesNode::MidiNotesNode() = default;
MidiNotesNode::~MidiNotesNode()
{
   if (mMpeRegistered)
      Platform::MidiMpeEnabledCount().fetch_sub(1, std::memory_order_relaxed);
}

unsigned int MidiNotesNode::ResolvedDevice() const
{
   if (deviceName.empty())
      return 0;
   for (const auto& src : Platform::MidiListSources())
      if (src.name == deviceName)
         return (unsigned int)src.id;
   return 0;   // unplugged: fall back to every input, the body says so
}

bool MidiNotesNode::DeviceMissing() const
{
   return !deviceName.empty() && ResolvedDevice() == 0;
}

void MidiNotesNode::BeginLearn()
{
   mLearning = true;
   // Own cursor on the note stream, read from the main thread: Learn must not
   // depend on the audio thread running this node (an unpatched one may not).
   mLearnCursor = Platform::MidiNoteStreamPosition();
}

void MidiNotesNode::CancelLearn()
{
   mLearning = false;
}

void MidiNotesNode::PollLearn()
{
   if (!mLearning)
      return;
   Platform::MidiNoteMessage msgs[64];
   const int n = Platform::MidiReadNotesSince(mLearnCursor, msgs, 64);
   for (int i = 0; i < n; i++)
   {
      if (!msgs[i].isNoteOn)
         continue;
      deviceName = Platform::MidiDeviceName(msgs[i].device);
      channel = msgs[i].channel;
      mLearning = false;
      return;
   }
}

bool MidiNotesNode::StartListening()
{
   std::string error;
   return Platform::MidiStart(error);
}

void MidiNotesNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioMidiNotesNode>();
   PollLearn();
   mAudioNode->PushParams(*this);
   // The MIDI backends only keep the note-pressure / note-slide virtual
   // controllers while some node wants MPE, so ordinary CC learn is untouched.
   if (mpe != mMpeRegistered)
   {
      Platform::MidiMpeEnabledCount().fetch_add(mpe ? 1 : -1, std::memory_order_relaxed);
      mMpeRegistered = mpe;
   }
}

void MidiNotesNode::VisitParams(ParamVisitor& v)
{
   v.Int("channel", channel);
   v.Text("device", deviceName);
   v.Int("transpose", transpose);
   v.Float("velocityScale", velocityScale);
   v.Bool("useGlobalScale", useGlobalScale);
   v.Bool("mpe", mpe);
   v.Float("mpeBendRange", mpeBendRange);
}

AudioNode* MidiNotesNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioMidiNotesNode>();
   return mAudioNode.get();
}

void MidiNotesNode::HeldKeys(bool out[128]) const
{
   const uint64_t w0 = mAudioNode ? mAudioNode->HeldWord(0) : 0;
   const uint64_t w1 = mAudioNode ? mAudioNode->HeldWord(1) : 0;
   for (int i = 0; i < 64; i++)
   {
      out[i] = (w0 >> i) & 1ull;
      out[i + 64] = (w1 >> i) & 1ull;
   }
}

int MidiNotesNode::HeldCount() const
{
   if (!mAudioNode)
      return 0;
   int count = 0;
   for (int w = 0; w < 2; w++)
   {
      uint64_t bits = mAudioNode->HeldWord(w);
      while (bits)
      {
         bits &= bits - 1;
         count++;
      }
   }
   return count;
}

int MidiNotesNode::LastNote() const
{
   return mAudioNode ? mAudioNode->LastNote() : -1;
}

// ------------------------------------------------------------------ Keyboard
class AudioKeyboardNode : public AudioNode
{
public:
   void PrepareToPlay(double /*sampleRate*/, int /*maxBlockSize*/) override
   {
      mHeld[0].store(0, std::memory_order_relaxed);
      mHeld[1].store(0, std::memory_order_relaxed);
      mRingHead.store(0, std::memory_order_relaxed);
      mRingTail.store(0, std::memory_order_relaxed);
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& /*output*/) override
   {
      // Single-producer (the UI thread, via PushKey) / single-consumer (this),
      // so a plain relaxed-load/release-store pair is safe with no mutex -
      // unlike Platform's hardware MIDI ring, nothing else ever writes here.
      unsigned head = mRingHead.load(std::memory_order_relaxed);
      const unsigned tail = mRingTail.load(std::memory_order_acquire);
      while (head != tail)
      {
         const KeyEvent& e = mRing[head];
         NoteEvent ev;
         ev.note = e.note;
         ev.velocity = e.velocity;
         ev.isNoteOn = e.isNoteOn;
         ev.frameOffset = 0;
         ev.source = this;
         if (e.isNoteOn)
         {
            ev.voiceId = NextVoiceId();
            mActiveVoiceId[e.note] = ev.voiceId;
         }
         else
         {
            ev.voiceId = mActiveVoiceId[e.note];
         }
         mOutbox.Push(ev);
         SetKeyBit(mHeld, e.note, e.isNoteOn);
         if (e.isNoteOn)
            mLastNote.store(e.note, std::memory_order_relaxed);
         head = (head + 1) % kRingCapacity;
      }
      mRingHead.store(head, std::memory_order_release);
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }

   // Main thread only (the producer side of the ring).
   void PushKey(int note, float velocity01, bool isNoteOn)
   {
      const unsigned t = mRingTail.load(std::memory_order_relaxed);
      const unsigned next = (t + 1) % kRingCapacity;
      // Full: drop it. At most a couple of key edges per frame can ever be
      // pending against a 128-entry ring drained every audio block.
      if (next == mRingHead.load(std::memory_order_acquire))
         return;
      mRing[t] = { note, velocity01, isNoteOn };
      mRingTail.store(next, std::memory_order_release);
   }

   uint64_t HeldWord(int w) const { return mHeld[w].load(std::memory_order_relaxed); }
   int LastNote() const { return mLastNote.load(std::memory_order_relaxed); }

private:
   struct KeyEvent
   {
      int note;
      float velocity;
      bool isNoteOn;
   };
   static constexpr int kRingCapacity = 128;
   KeyEvent mRing[kRingCapacity];
   std::atomic<unsigned> mRingHead { 0 };   // consumer-owned (audio thread)
   std::atomic<unsigned> mRingTail { 0 };   // producer-owned (main thread)

   NoteEventQueue mOutbox;
   int mActiveVoiceId[128] = {};
   std::atomic<uint64_t> mHeld[2] { { 0 }, { 0 } };
   std::atomic<int> mLastNote { -1 };
};

KeyboardNode::KeyboardNode() = default;
KeyboardNode::~KeyboardNode() = default;

void KeyboardNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioKeyboardNode>();
}

void KeyboardNode::VisitParams(ParamVisitor& v)
{
   v.Int("baseOctave", baseOctave);
   v.Int("transpose", transpose);
   v.Float("velocityScale", velocityScale);
   v.Bool("computerKeyboardEnabled", computerKeyboardEnabled);
   v.Bool("useGlobalScale", useGlobalScale);
   // Loaded unchecked; the key math is (baseOctave + 1) * 12 + key + transpose.
   baseOctave = std::clamp(baseOctave, -1, 8);
   transpose = std::clamp(transpose, -127, 127);
}

AudioNode* KeyboardNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioKeyboardNode>();
   return mAudioNode.get();
}

void KeyboardNode::SetKeyState(int note, bool down)
{
   if (note >= 0 && note <= 127)
      down = down || mApiKey[note];
   if (note < 0 || note > 127 || mKeyDown[note] == down)
      return;
   mKeyDown[note] = down;
   if (!mAudioNode)
      return;
   const float velocity = std::clamp(0.9f * velocityScale, 0.0f, 1.0f);
   if (down)
   {
      // Transpose is captured at note-on so a knob move mid-hold can't send
      // this key's note-off to a different pitch than the one it started.
      int sounding = note + transpose;
      if (useGlobalScale)
         sounding = MusicTime::SnapToScale(sounding, Transport::Instance().Key(), Transport::Instance().Scale(), MusicTime::kSnapNearest);
      sounding = std::clamp(sounding, 0, 127);
      mSoundingNote[note] = sounding;
      mAudioNode->PushKey(sounding, velocity, true);
   }
   else
   {
      mAudioNode->PushKey(mSoundingNote[note], velocity, false);
   }
}

void KeyboardNode::HeldKeys(bool out[128]) const
{
   const uint64_t w0 = mAudioNode ? mAudioNode->HeldWord(0) : 0;
   const uint64_t w1 = mAudioNode ? mAudioNode->HeldWord(1) : 0;
   for (int i = 0; i < 64; i++)
   {
      out[i] = (w0 >> i) & 1ull;
      out[i + 64] = (w1 >> i) & 1ull;
   }
}

int KeyboardNode::LastNote() const
{
   return mAudioNode ? mAudioNode->LastNote() : -1;
}

// ---------------------------------------------------------------- Note to CV
class AudioNoteToCVNode : public AudioNode
{
public:
   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate;
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      const int numFrames = output.numFrames;
      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;
      // Only note-on moves the target - note-off is ignored entirely so the
      // CV holds the last played pitch instead of falling back toward 0 on
      // release (see the class comment on NoteToCVNode).
      for (int i = 0; i < n; i++)
         if (evts[i].isNoteOn)
            mLastNote.store(evts[i].note, std::memory_order_relaxed);

      const int rangeLow = mRangeLow.load(std::memory_order_relaxed);
      const int rangeHigh = std::max(rangeLow + 1, mRangeHigh.load(std::memory_order_relaxed));
      const int lastNote = mLastNote.load(std::memory_order_relaxed);
      const float target =
         lastNote < 0 ? 0.0f : std::clamp((float)(lastNote - rangeLow) / (float)(rangeHigh - rangeLow), 0.0f, 1.0f);

      const float glideMs = std::max(0.0f, mGlideMs.load(std::memory_order_relaxed));
      // One-pole time-constant coefficient, recomputed per block (glideMs
      // changes rarely, at knob-turn rate - not worth per-sample recompute).
      const float coef = glideMs > 0.0f ? expf(-1.0f / (float)(mSampleRate * 0.001 * glideMs)) : 0.0f;

      float level = mLevel.load(std::memory_order_relaxed);
      for (int i = 0; i < numFrames; i++)
         level = target + coef * (level - target);
      mLevel.store(level, std::memory_order_relaxed);
   }

   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   // Main thread only.
   void PushParams(const NoteToCVNode& n)
   {
      mRangeLow.store(n.rangeLow, std::memory_order_relaxed);
      mRangeHigh.store(n.rangeHigh, std::memory_order_relaxed);
      mGlideMs.store(n.glideMs, std::memory_order_relaxed);
   }

   float Level() const { return mLevel.load(std::memory_order_relaxed); }
   int LastNote() const { return mLastNote.load(std::memory_order_relaxed); }

private:
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   double mSampleRate = 44100.0;
   std::atomic<float> mLevel { 0.0f };
   std::atomic<int> mLastNote { -1 };
   std::atomic<int> mRangeLow { 0 };
   std::atomic<int> mRangeHigh { 127 };
   std::atomic<float> mGlideMs { 20.0f };
};

NoteToCVNode::NoteToCVNode() = default;
NoteToCVNode::~NoteToCVNode() = default;

void NoteToCVNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteToCVNode>();
   mAudioNode->PushParams(*this);
}

void NoteToCVNode::VisitParams(ParamVisitor& v)
{
   v.Int("rangeLow", rangeLow);
   v.Int("rangeHigh", rangeHigh);
   v.Float("glideMs", glideMs);
}

AudioNode* NoteToCVNode::AudioNodeForNotePorts()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteToCVNode>();
   return mAudioNode.get();
}

float NoteToCVNode::Value01()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteToCVNode>();
   return mAudioNode->Level();
}

int NoteToCVNode::LastNote() const
{
   return mAudioNode ? mAudioNode->LastNote() : -1;
}

// ---------------------------------------------------------------- Velocity to CV
class AudioVelocityToCVNode : public AudioNode
{
public:
   void PrepareToPlay(double /*sampleRate*/, int /*maxBlockSize*/) override {}

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& /*output*/) override
   {
      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;
      float target = mTarget.load(std::memory_order_relaxed);
      const float rLow = mRangeLow.load(std::memory_order_relaxed);
      const float rHigh = mRangeHigh.load(std::memory_order_relaxed);
      const float span = rHigh - rLow;
      for (int i = 0; i < n; i++)
      {
         if (evts[i].bendUpdate)
            continue;
         if (evts[i].isNoteOn)
         {
            const float rawVel = std::clamp(evts[i].velocity, 0.0f, 1.0f);
            target = (std::fabs(span) > 1e-4f) ? std::clamp((rawVel - rLow) / span, 0.0f, 1.0f) : 0.0f;
         }
      }
      mTarget.store(target, std::memory_order_relaxed);
      mLevel.store(target, std::memory_order_relaxed);
   }

   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   // Main thread only.
   void PushParams(const VelocityToCVNode& n)
   {
      mRangeLow.store(n.rangeLow, std::memory_order_relaxed);
      mRangeHigh.store(n.rangeHigh, std::memory_order_relaxed);
   }

   float Level() const { return mLevel.load(std::memory_order_relaxed); }

private:
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   std::atomic<float> mLevel { 0.0f };
   std::atomic<float> mTarget { 0.0f };
   std::atomic<float> mRangeLow { 0.0f };
   std::atomic<float> mRangeHigh { 1.0f };
};

VelocityToCVNode::VelocityToCVNode() = default;
VelocityToCVNode::~VelocityToCVNode() = default;

void VelocityToCVNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioVelocityToCVNode>();
   mAudioNode->PushParams(*this);
}

void VelocityToCVNode::VisitParams(ParamVisitor& v)
{
   v.Float("rangeLow", rangeLow);
   v.Float("rangeHigh", rangeHigh);
}

AudioNode* VelocityToCVNode::AudioNodeForNotePorts()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioVelocityToCVNode>();
   return mAudioNode.get();
}

float VelocityToCVNode::Value01()
{
   return LastVelocity();
}

float VelocityToCVNode::LastVelocity() const
{
   return mAudioNode ? std::clamp(mAudioNode->Level(), 0.0f, 1.0f) : 0.0f;
}

// ---------------------------------------------------------------- Note Filter
class AudioNoteFilterNode : public AudioNode
{
public:
   void PrepareToPlay(double /*sampleRate*/, int /*maxBlockSize*/) override
   {
      mPassingAs.Clear();
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& /*output*/) override
   {
      const bool useGlobal = mUseGlobalScale.load(std::memory_order_relaxed);
      const int scale = useGlobal ? Transport::Instance().Scale() : mScale.load(std::memory_order_relaxed);
      const int root = useGlobal ? Transport::Instance().Key() : mRoot.load(std::memory_order_relaxed);
      const int rangeLow = mRangeLow.load(std::memory_order_relaxed);
      const int rangeHigh = mRangeHigh.load(std::memory_order_relaxed);
      const float chance = mChance.load(std::memory_order_relaxed);

      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;

      for (int i = 0; i < n; i++)
      {
         const NoteEvent& in = evts[i];
         if (in.note < 0 || in.note > 127)
            continue;

         if (in.isNoteOn)
         {
            const int snapped = MusicTime::SnapToScale(in.note, root, scale, MusicTime::kSnapNearest);
            const bool inRange = snapped >= rangeLow && snapped <= rangeHigh;
            const bool luckyRoll = chance >= 100.0f || mRng.Next() * 50.0f + 50.0f <= chance;
            const bool pass = inRange && luckyRoll && snapped >= 0 && snapped <= 127;

            mLastNoteIn.store(in.note, std::memory_order_relaxed);
            mLastPassed.store(pass, std::memory_order_relaxed);

            if (pass)
            {
               mPassingAs.GetOrInsert(in.voiceId) = snapped;
               NoteEvent out = in;
               out.note = snapped;
               out.voiceId = in.voiceId;
               out.source = this;
               mOutbox.Push(out);
            }
            else
            {
               mPassingAs.Erase(in.voiceId);
            }
         }
         else if (in.bendUpdate)
         {
            if (int* mapped = mPassingAs.Find(in.voiceId))
            {
               NoteEvent out = in;
               out.note = *mapped;
               out.voiceId = in.voiceId;
               out.source = this;
               mOutbox.Push(out);
            }
         }
         else
         {
            if (int* mapped = mPassingAs.Find(in.voiceId))
            {
               NoteEvent out = in;
               out.note = *mapped;
               out.voiceId = in.voiceId;
               out.source = this;
               mOutbox.Push(out);
               mPassingAs.Erase(in.voiceId);
            }
         }
      }
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   // Main thread only.
   void PushParams(const NoteFilterNode& n)
   {
      mScale.store(n.scale, std::memory_order_relaxed);
      mRoot.store(n.root, std::memory_order_relaxed);
      mRangeLow.store(n.rangeLow, std::memory_order_relaxed);
      mRangeHigh.store(n.rangeHigh, std::memory_order_relaxed);
      mChance.store(n.chance, std::memory_order_relaxed);
      mUseGlobalScale.store(n.useGlobalScale, std::memory_order_relaxed);
   }

   int LastNoteIn() const { return mLastNoteIn.load(std::memory_order_relaxed); }
   bool LastPassed() const { return mLastPassed.load(std::memory_order_relaxed); }

private:
   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   VoiceIdMap<int, 128> mPassingAs;
   DspMath::WhiteNoise mRng;

   std::atomic<int> mScale { 13 };
   std::atomic<int> mRoot { 0 };
   std::atomic<int> mRangeLow { 0 };
   std::atomic<int> mRangeHigh { 127 };
   std::atomic<float> mChance { 100.0f };
   std::atomic<bool> mUseGlobalScale { false };
   std::atomic<int> mLastNoteIn { -1 };
   std::atomic<bool> mLastPassed { false };
};

NoteFilterNode::NoteFilterNode() = default;
NoteFilterNode::~NoteFilterNode() = default;

void NoteFilterNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteFilterNode>();
   mAudioNode->PushParams(*this);
}

void NoteFilterNode::VisitParams(ParamVisitor& v)
{
   v.Int("scale", scale);
   v.Int("root", root);
   v.Int("rangeLow", rangeLow);
   v.Int("rangeHigh", rangeHigh);
   v.Float("chance", chance);
   v.Bool("useGlobalScale", useGlobalScale);
   SanitizeLoadedKey(root, scale);
   SanitizeLoadedRange(rangeLow, rangeHigh);
}

AudioNode* NoteFilterNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteFilterNode>();
   return mAudioNode.get();
}

int NoteFilterNode::LastNoteIn() const
{
   return mAudioNode ? mAudioNode->LastNoteIn() : -1;
}

bool NoteFilterNode::LastPassed() const
{
   return mAudioNode ? mAudioNode->LastPassed() : false;
}

// ------------------------------------------------------------- Note editors
// The eight nodes below are the note-modification surface, one concern per
// node - see the class comments on their declarations in NoteNodes.h. A
// small shared helper for the four that need to delay a note-on into a
// future block (Gate's internal note-off, Humanizer/Quantizer's delayed
// onset, Glide's glissando steps) - a single Pending-slot mechanism pulled
// out since four separate nodes need it rather than one.
namespace
{
   struct DeferredNote
   {
      bool active = false;
      int note = 0;
      float velocity = 0.0f;
      bool isNoteOn = false;
      uint64_t targetSample = 0;
      int voiceId = 0;
      float bendSemitones = 0.0f; // the input note-on's bend, carried through the delay
   };

   template <int N>
   struct DeferredNoteQueue
   {
      DeferredNote slots[N];

      DeferredNote* FreeSlot()
      {
         for (auto& s : slots)
            if (!s.active)
               return &s;
         return nullptr;
      }

      // Emits, and clears, every slot whose target sample falls inside
      // [samplePos, samplePos + numFrames).
      void FireDue(uint64_t samplePos, int numFrames, NoteEventQueue& outbox, const void* source)
      {
         for (auto& s : slots)
         {
            if (!s.active)
               continue;
            if (s.targetSample >= samplePos && s.targetSample < samplePos + (uint64_t)numFrames)
            {
               NoteEvent out;
               out.note = s.note;
               out.velocity = s.velocity;
               out.isNoteOn = s.isNoteOn;
               out.frameOffset = (int)(s.targetSample - samplePos);
               out.bendSemitones = s.bendSemitones;
               out.source = source;
               out.voiceId = s.voiceId;
               outbox.Push(out);
               s.active = false;
            }
         }
      }
   };
}

// ---- Transpose / Pitch Bend: shared semitone-shift DSP ----
class AudioSemitoneShiftNode : public AudioNode
{
public:
   void PrepareToPlay(double /*sampleRate*/, int /*maxBlockSize*/) override
   {
      mOutNote.Clear();
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& /*output*/) override
   {
      const int semi = mSemitones.load(std::memory_order_relaxed);
      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;

      for (int i = 0; i < n; i++)
      {
         const NoteEvent& in = evts[i];
         if (in.note < 0 || in.note > 127)
            continue;

         NoteEvent out;
         out.frameOffset = in.frameOffset;
         out.source = this;
         out.voiceId = in.voiceId;

         if (in.isNoteOn)
         {
            int outNote = in.note + semi;
            if (mUseGlobalScale.load(std::memory_order_relaxed))
               outNote = MusicTime::SnapToScale(outNote, Transport::Instance().Key(), Transport::Instance().Scale(), MusicTime::kSnapNearest);
            outNote = std::clamp(outNote, 0, 127);
            mOutNote.GetOrInsert(in.voiceId) = outNote;
            out.note = outNote;
            out.velocity = in.velocity;
            out.isNoteOn = true;
            out.bendSemitones = in.bendSemitones;
            mOutbox.Push(out);
            mLastNoteOut.store(outNote, std::memory_order_relaxed);
         }
         else if (in.bendUpdate)
         {
            int* outNote = mOutNote.Find(in.voiceId);
            if (outNote == nullptr)
               continue;
            out.note = *outNote;
            out.velocity = in.velocity;
            out.isNoteOn = false;
            out.bendUpdate = true;
            out.bendSemitones = in.bendSemitones;
            mOutbox.Push(out);
         }
         else
         {
            int* outNote = mOutNote.Find(in.voiceId);
            if (outNote == nullptr)
               continue;
            out.note = *outNote;
            out.velocity = in.velocity;
            out.isNoteOn = false;
            mOutbox.Push(out);
            mOutNote.Erase(in.voiceId);
         }
      }
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   void PushParams(const NoteTransposeNode& n)
   {
      mSemitones.store(n.semitones, std::memory_order_relaxed);
      mUseGlobalScale.store(n.useGlobalScale, std::memory_order_relaxed);
   }
   int LastNoteOut() const { return mLastNoteOut.load(std::memory_order_relaxed); }

private:
   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   VoiceIdMap<int, 128> mOutNote;
   std::atomic<int> mSemitones { 0 };
   std::atomic<bool> mUseGlobalScale { false };
   std::atomic<int> mLastNoteOut { -1 };
};

NoteTransposeNode::NoteTransposeNode() = default;
NoteTransposeNode::~NoteTransposeNode() = default;

void NoteTransposeNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioSemitoneShiftNode>();
   mAudioNode->PushParams(*this);
}

void NoteTransposeNode::VisitParams(ParamVisitor& v)
{
   v.Int("semitones", semitones);
   v.Bool("useGlobalScale", useGlobalScale);
}

AudioNode* NoteTransposeNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioSemitoneShiftNode>();
   return mAudioNode.get();
}

int NoteTransposeNode::LastNoteOut() const
{
   return mAudioNode ? mAudioNode->LastNoteOut() : -1;
}

// ---- Pitch Bend ----
// A note-chain effect, not just a passthrough-with-offset like
// AudioSemitoneShiftNode above: it has to keep tracking every note it has
// forwarded for as long as that note is held (keyed by voiceId, same as
// every other stuck-note guard in this file), so a knob move mid-hold can
// re-emit a bendUpdate for it. `mHeld` also remembers the *upstream* bend
// each held note arrived with (its bendSemitones at note-on, or whatever an
// upstream Pitch Bend last re-based it to via its own bendUpdate) so this
// node's own contribution stays correctly additive no matter how many Pitch
// Bend nodes are stacked in the chain.
class AudioPitchBendNode : public AudioNode
{
public:
   void PrepareToPlay(double /*sampleRate*/, int /*maxBlockSize*/) override
   {
      mHeld.Clear();
      // Seed "last emitted" from the current knob value so the first block
      // after a (re)start doesn't immediately fire a spurious bendUpdate for
      // a note that only just attacked in that same block.
      mLastEmittedBend = mBend.load(std::memory_order_relaxed);
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& /*output*/) override
   {
      const float bend = mBend.load(std::memory_order_relaxed);

      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;

      for (int i = 0; i < n; i++)
      {
         const NoteEvent& in = evts[i];
         if (in.note < 0 || in.note > 127)
            continue;

         if (in.isNoteOn)
         {
            HeldNote& held = mHeld.GetOrInsert(in.voiceId);
            held.note = in.note;
            held.upstreamBend = in.bendSemitones;

            NoteEvent out = in;
            out.bendSemitones = in.bendSemitones + bend;
            out.source = this;
            mOutbox.Push(out);
         }
         else if (in.bendUpdate)
         {
            // An upstream Pitch Bend re-bent a note this node is also
            // holding - re-base against its new value and re-forward, but
            // only if we're actually still tracking this voice as held.
            HeldNote* held = mHeld.Find(in.voiceId);
            if (held == nullptr)
               continue;
            held->upstreamBend = in.bendSemitones;

            NoteEvent out = in;
            out.note = held->note;
            out.bendSemitones = in.bendSemitones + bend;
            out.bendUpdate = true;
            out.isNoteOn = false;
            out.source = this;
            mOutbox.Push(out);
         }
         else
         {
            NoteEvent out = in;
            out.source = this;
            mOutbox.Push(out);
            mHeld.Erase(in.voiceId);
         }
      }

      // The knob itself moved this block - slide every note currently held,
      // whether it attacked before or after the last time we did this. This
      // is what lets Pitch Bend slide a note that's already sounding, the
      // one thing a note-on-time-only transpose can never do.
      if (bend != mLastEmittedBend)
      {
         mHeld.ForEach([&](int voiceId, HeldNote& held) -> bool
         {
            NoteEvent out;
            out.note = held.note;
            out.velocity = 0.0f;
            out.isNoteOn = false;
            out.frameOffset = 0;
            out.bendUpdate = true;
            out.bendSemitones = held.upstreamBend + bend;
            out.source = this;
            out.voiceId = voiceId;
            mOutbox.Push(out);
            return false; // still held - don't erase
         });
         mLastEmittedBend = bend;
      }
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   void SetBend(float b) { mBend.store(b, std::memory_order_relaxed); }

private:
   struct HeldNote
   {
      int note = -1;
      float upstreamBend = 0.0f;
   };

   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   VoiceIdMap<HeldNote, 128> mHeld;
   float mLastEmittedBend = 0.0f; // audio-thread-only, not shared with the knob atomic

   std::atomic<float> mBend { 0.0f };
};

PitchBendNode::PitchBendNode() = default;
PitchBendNode::~PitchBendNode() = default;

void PitchBendNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioPitchBendNode>();
   mAudioNode->SetBend(bendSemitones);
}

void PitchBendNode::VisitParams(ParamVisitor& v) { v.Float("bendSemitones", bendSemitones); }

AudioNode* PitchBendNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioPitchBendNode>();
   return mAudioNode.get();
}

// ---- Velocity Curve ----
class AudioVelocityCurveNode : public AudioNode
{
public:
   void PrepareToPlay(double /*sampleRate*/, int /*maxBlockSize*/) override {}

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& /*output*/) override
   {
      const float curve = mCurve.load(std::memory_order_relaxed);
      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;

      for (int i = 0; i < n; i++)
      {
         NoteEvent out = evts[i];
         out.source = this;
         if (out.isNoteOn)
         {
            const float vIn = std::clamp(out.velocity, 0.0f, 1.0f);
            const float vOut = std::pow(vIn, curve);
            mLastVelocityIn.store(vIn, std::memory_order_relaxed);
            mLastVelocityOut.store(vOut, std::memory_order_relaxed);
            out.velocity = vOut;
         }
         mOutbox.Push(out);
      }
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   void SetCurve(float c) { mCurve.store(c, std::memory_order_relaxed); }
   float LastVelocityIn() const { return mLastVelocityIn.load(std::memory_order_relaxed); }
   float LastVelocityOut() const { return mLastVelocityOut.load(std::memory_order_relaxed); }

private:
   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   std::atomic<float> mCurve { 1.0f };
   std::atomic<float> mLastVelocityIn { 0.0f };
   std::atomic<float> mLastVelocityOut { 0.0f };
};

VelocityCurveNode::VelocityCurveNode() = default;
VelocityCurveNode::~VelocityCurveNode() = default;

void VelocityCurveNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioVelocityCurveNode>();
   mAudioNode->SetCurve(curve);
}

void VelocityCurveNode::VisitParams(ParamVisitor& v)
{
   v.Float("curve", curve);
   // The knob's range. A patch's curve of -1 sent 1/velocity downstream
   // (inf for velocity 0); a remote set stores any finite float.
   curve = std::clamp(curve, 0.25f, 4.0f);
}

AudioNode* VelocityCurveNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioVelocityCurveNode>();
   return mAudioNode.get();
}

float VelocityCurveNode::LastVelocityIn() const
{
   return mAudioNode ? mAudioNode->LastVelocityIn() : 0.0f;
}

float VelocityCurveNode::LastVelocityOut() const
{
   return mAudioNode ? mAudioNode->LastVelocityOut() : 0.0f;
}

// ---- Gate ----
class AudioGateNode : public AudioNode
{
public:
   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate;
      mSamplePos = 0;
      mGateState.Clear();
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      const int numFrames = output.numFrames;
      const float holdMs = mHoldMs.load(std::memory_order_relaxed);
      const double holdSamples = holdMs * 0.001 * mSampleRate;

      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;

      for (int i = 0; i < n; i++)
      {
         const NoteEvent& in = evts[i];
         if (in.note < 0 || in.note > 127)
            continue;

         if (in.isNoteOn)
         {
            NoteEvent out = in;
            out.source = this;
            mOutbox.Push(out);

            GateState& state = mGateState.GetOrInsert(in.voiceId);
            state.note = in.note;
            if (holdMs > 0.0f)
            {
               state.suppressOff = true;
               state.scheduledActive = true;
               state.scheduledTarget = mSamplePos + (uint64_t)in.frameOffset + SampleCount(holdSamples);
            }
            else
            {
               state.suppressOff = false;
               state.scheduledActive = false;
            }
         }
         else if (in.bendUpdate)
         {
            // The note is still conceptually sounding even while its real
            // note-off is being suppressed for a scheduled internal hold -
            // forward unconditionally, ahead of (not through) the
            // suppressOff check below, and don't touch mGateState at all.
            NoteEvent out = in;
            out.source = this;
            mOutbox.Push(out);
         }
         else
         {
            GateState* state = mGateState.Find(in.voiceId);
            if (state == nullptr)
               continue; // the hold already closed this voice - a second note-off would be an orphan downstream
            if (state->suppressOff)
               continue; // the scheduled internal note-off will close this voice
            NoteEvent out = in;
            out.source = this;
            mOutbox.Push(out);
            mGateState.Erase(in.voiceId);
         }
      }

      mGateState.ForEach([&](int voiceId, GateState& state) -> bool
      {
         if (!state.scheduledActive)
            return false;
         if (state.scheduledTarget >= mSamplePos && state.scheduledTarget < mSamplePos + (uint64_t)numFrames)
         {
            NoteEvent out;
            out.note = state.note;
            out.velocity = 0.0f;
            out.isNoteOn = false;
            out.frameOffset = (int)(state.scheduledTarget - mSamplePos);
            out.source = this;
            out.voiceId = voiceId;
            mOutbox.Push(out);
            return true; // erase - voice fully closed
         }
         return false;
      });

      mSamplePos += (uint64_t)numFrames;
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   void SetHoldMs(float ms) { mHoldMs.store(ms, std::memory_order_relaxed); }

private:
   struct GateState
   {
      int note = -1;
      bool suppressOff = false;
      bool scheduledActive = false;
      uint64_t scheduledTarget = 0;
   };

   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   double mSampleRate = 48000.0;
   uint64_t mSamplePos = 0;
   VoiceIdMap<GateState, 128> mGateState;
   std::atomic<float> mHoldMs { 0.0f };
};

GateNode::GateNode() = default;
GateNode::~GateNode() = default;

void GateNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioGateNode>();
   mAudioNode->SetHoldMs(holdMs);
}

void GateNode::VisitParams(ParamVisitor& v) { v.Float("holdMs", holdMs); }

AudioNode* GateNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioGateNode>();
   return mAudioNode.get();
}

// ---- Humanizer ----
class AudioHumanizerNode : public AudioNode
{
public:
   static constexpr int kMaxPending = 32;

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate;
      mSamplePos = 0;
      mOutNote.Clear();
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      const int numFrames = output.numFrames;
      const float timingMs = mTimingMs.load(std::memory_order_relaxed);
      const float velocityPct = mVelocityPct.load(std::memory_order_relaxed);

      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;

      for (int i = 0; i < n; i++)
      {
         const NoteEvent& in = evts[i];
         if (in.note < 0 || in.note > 127)
            continue;

         if (in.isNoteOn)
         {
            float v = std::clamp(in.velocity, 0.0f, 1.0f);
            v += mRng.Next() * (velocityPct / 100.0f) * 0.5f;
            v = std::clamp(v, 0.0f, 1.0f);

            int offset = in.frameOffset;
            if (timingMs > 0.0f)
            {
               // The clamp below keeps the note in this block anyway; bounding
               // first keeps a huge timing value from overflowing the cast.
               const int jitterSamples = (int)std::clamp(mRng.Next() * timingMs * 0.001 * mSampleRate,
                                                         -(double)numFrames, (double)numFrames);
               offset = std::clamp(offset + jitterSamples, 0, std::max(0, numFrames - 1));
            }
            const uint64_t onsetAbs = mSamplePos + (uint64_t)offset;
            mOutNote.GetOrInsert(in.voiceId) = in.note; // no pitch change - just bookkeeping for the matching note-off

            if (onsetAbs < mSamplePos + (uint64_t)numFrames)
            {
               NoteEvent out;
               out.note = in.note;
               out.velocity = v;
               out.isNoteOn = true;
               out.frameOffset = (int)(onsetAbs - mSamplePos);
               out.bendSemitones = in.bendSemitones;
               out.source = this;
               out.voiceId = in.voiceId;
               mOutbox.Push(out);
            }
            else if (DeferredNote* slot = mPending.FreeSlot())
            {
               slot->active = true;
               slot->note = in.note;
               slot->velocity = v;
               slot->isNoteOn = true;
               slot->targetSample = onsetAbs;
               slot->voiceId = in.voiceId;
               slot->bendSemitones = in.bendSemitones;
            }
         }
         else if (in.bendUpdate)
         {
            // No remapping here (Humanizer doesn't touch pitch) - just check
            // this voice is still one we're tracking, then forward as-is.
            if (mOutNote.Find(in.voiceId) == nullptr)
               continue;
            NoteEvent out = in;
            out.source = this;
            mOutbox.Push(out);
         }
         else
         {
            if (mOutNote.Find(in.voiceId) == nullptr)
               continue;
            NoteEvent out = in;
            out.source = this;
            out.voiceId = in.voiceId;
            mOutbox.Push(out);
            mOutNote.Erase(in.voiceId);
         }
      }

      mPending.FireDue(mSamplePos, numFrames, mOutbox, this);
      mSamplePos += (uint64_t)numFrames;
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   void SetParams(float timingMs, float velocityPct)
   {
      mTimingMs.store(timingMs, std::memory_order_relaxed);
      mVelocityPct.store(velocityPct, std::memory_order_relaxed);
   }

private:
   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   double mSampleRate = 48000.0;
   uint64_t mSamplePos = 0;
   DspMath::WhiteNoise mRng;
   VoiceIdMap<int, 128> mOutNote;
   DeferredNoteQueue<kMaxPending> mPending;
   std::atomic<float> mTimingMs { 0.0f };
   std::atomic<float> mVelocityPct { 0.0f };
};

HumanizerNode::HumanizerNode() = default;
HumanizerNode::~HumanizerNode() = default;

void HumanizerNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioHumanizerNode>();
   mAudioNode->SetParams(timingMs, velocityPct);
}

void HumanizerNode::VisitParams(ParamVisitor& v)
{
   v.Float("timingMs", timingMs);
   v.Float("velocityPct", velocityPct);
}

AudioNode* HumanizerNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioHumanizerNode>();
   return mAudioNode.get();
}

// ---- Quantizer ----
class AudioQuantizerNode : public AudioNode
{
public:
   static constexpr int kMaxPending = 32;

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate;
      mSamplePos = 0;
      mOutNote.Clear();
      mShift.Clear();
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      const int numFrames = output.numFrames;
      const int div = std::clamp(mDiv.load(std::memory_order_relaxed), 0, (int)MusicTime::kNumRateDivisions);
      const double bpm = (double)Transport::Instance().BlockTempo();
      const double samplesPerBeat = mSampleRate * 60.0 / std::max(1.0, bpm);

      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;

      for (int i = 0; i < n; i++)
      {
         const NoteEvent& in = evts[i];
         if (in.note < 0 || in.note > 127)
            continue;

         if (in.isNoteOn)
         {
            uint64_t onsetAbs = mSamplePos + (uint64_t)in.frameOffset;
            if (div > 0)
            {
               const double gridSamples = std::max(1.0, MusicTime::QuantizeGridBeats(div) * samplesPerBeat);
               onsetAbs = SampleCount(std::ceil((double)onsetAbs / gridSamples) * gridSamples);
            }
            mOutNote.GetOrInsert(in.voiceId) = in.note;
            mShift.GetOrInsert(in.voiceId) = onsetAbs - (mSamplePos + (uint64_t)in.frameOffset);

            if (onsetAbs < mSamplePos + (uint64_t)numFrames)
            {
               NoteEvent out;
               out.note = in.note;
               out.velocity = in.velocity;
               out.isNoteOn = true;
               out.frameOffset = (int)(onsetAbs - mSamplePos);
               out.bendSemitones = in.bendSemitones;
               out.source = this;
               out.voiceId = in.voiceId;
               mOutbox.Push(out);
            }
            else if (DeferredNote* slot = mPending.FreeSlot())
            {
               slot->active = true;
               slot->note = in.note;
               slot->velocity = in.velocity;
               slot->isNoteOn = true;
               slot->targetSample = onsetAbs;
               slot->voiceId = in.voiceId;
               slot->bendSemitones = in.bendSemitones;
            }
         }
         else if (in.bendUpdate)
         {
            // No remapping here (Quantizer doesn't touch pitch) - just check
            // this voice is still one we're tracking, then forward as-is.
            if (mOutNote.Find(in.voiceId) == nullptr)
               continue;
            NoteEvent out = in;
            out.source = this;
            mOutbox.Push(out);
         }
         else
         {
            if (mOutNote.Find(in.voiceId) == nullptr)
               continue;
            // The note-off moves by the same amount as its note-on, so a note
            // held across a grid line keeps its length and never reaches the
            // consumer before the on it closes.
            uint64_t shift = 0;
            if (const uint64_t* sh = mShift.Find(in.voiceId))
               shift = *sh;
            const uint64_t offAbs = mSamplePos + (uint64_t)in.frameOffset + shift;
            NoteEvent out = in;
            out.source = this;
            out.voiceId = in.voiceId;
            if (offAbs < mSamplePos + (uint64_t)numFrames)
            {
               out.frameOffset = (int)(offAbs - mSamplePos);
               mOutbox.Push(out);
            }
            else if (DeferredNote* slot = mPending.FreeSlot())
            {
               slot->active = true;
               slot->note = in.note;
               slot->velocity = 0.0f;
               slot->isNoteOn = false;
               slot->targetSample = offAbs;
               slot->voiceId = in.voiceId;
               slot->bendSemitones = 0.0f;
            }
            else
               mOutbox.Push(out); // pending queue saturated: close now rather than leave the note stuck
            mOutNote.Erase(in.voiceId);
            mShift.Erase(in.voiceId);
         }
      }

      mPending.FireDue(mSamplePos, numFrames, mOutbox, this);
      mSamplePos += (uint64_t)numFrames;
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   void SetDiv(int d) { mDiv.store(d, std::memory_order_relaxed); }

private:
   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   double mSampleRate = 48000.0;
   uint64_t mSamplePos = 0;
   VoiceIdMap<int, 128> mOutNote;
   VoiceIdMap<uint64_t, 128> mShift; // samples each held voice's note-on was moved onto the grid
   DeferredNoteQueue<kMaxPending> mPending;
   std::atomic<int> mDiv { 0 };
};

QuantizerNode::QuantizerNode() = default;
QuantizerNode::~QuantizerNode() = default;

void QuantizerNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioQuantizerNode>();
   mAudioNode->SetDiv(div);
}

void QuantizerNode::VisitParams(ParamVisitor& v) { v.Int("div", div); }

AudioNode* QuantizerNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioQuantizerNode>();
   return mAudioNode.get();
}

// ---- Glide ----
class AudioGlideNode : public AudioNode
{
public:
   static constexpr int kMaxPending = 64; // up to 16 glide steps x 2 events + headroom

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate;
      mSamplePos = 0;
      mLastOutNote = -1;
      mOutNote.Clear();
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      const int numFrames = output.numFrames;
      const float glideMs = std::max(0.0f, mGlideMs.load(std::memory_order_relaxed));

      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;

      for (int i = 0; i < n; i++)
      {
         const NoteEvent& in = evts[i];
         if (in.note < 0 || in.note > 127)
            continue;

         if (in.isNoteOn)
         {
            uint64_t onsetAbs = mSamplePos + (uint64_t)in.frameOffset;

            if (glideMs > 0.0f && mLastOutNote >= 0 && mLastOutNote != in.note)
            {
               const int steps = std::clamp(std::abs(in.note - mLastOutNote), 1, 16);
               const int dir = in.note > mLastOutNote ? 1 : -1;
               const double stepSamples = std::max(1.0, (glideMs * 0.001 * mSampleRate) / (double)steps);
               const uint64_t stepBase = onsetAbs;
               for (int k = 0; k < steps - 1; k++)
               {
                  const int stepNote = std::clamp(mLastOutNote + dir * (k + 1), 0, 127);
                  const uint64_t onSample = stepBase + SampleCount((double)k * stepSamples);
                  const uint64_t offSample = stepBase + SampleCount((double)(k + 1) * stepSamples);
                  const int stepVoiceId = NextVoiceId();
                  if (DeferredNote* on = mPending.FreeSlot())
                  {
                     on->active = true;
                     on->note = stepNote;
                     on->velocity = in.velocity;
                     on->isNoteOn = true;
                     on->targetSample = onSample;
                     on->voiceId = stepVoiceId;
                  }
                  if (DeferredNote* off = mPending.FreeSlot())
                  {
                     off->active = true;
                     off->note = stepNote;
                     off->velocity = 0.0f;
                     off->isNoteOn = false;
                     off->targetSample = offSample;
                     off->voiceId = stepVoiceId;
                  }
               }
               onsetAbs = stepBase + SampleCount((double)(steps - 1) * stepSamples);
            }

            mLastOutNote = in.note;
            mOutNote.GetOrInsert(in.voiceId) = in.note;

            if (onsetAbs < mSamplePos + (uint64_t)numFrames)
            {
               NoteEvent out;
               out.note = in.note;
               out.velocity = in.velocity;
               out.isNoteOn = true;
               out.frameOffset = (int)(onsetAbs - mSamplePos);
               out.bendSemitones = in.bendSemitones;
               out.source = this;
               out.voiceId = in.voiceId;
               mOutbox.Push(out);
            }
            else if (DeferredNote* on = mPending.FreeSlot())
            {
               on->active = true;
               on->note = in.note;
               on->velocity = in.velocity;
               on->isNoteOn = true;
               on->targetSample = onsetAbs;
               on->voiceId = in.voiceId;
               on->bendSemitones = in.bendSemitones;
            }
         }
         else if (in.bendUpdate)
         {
            // No remapping here (Glide's glissando steps are a separate
            // synthetic voice - this is still about the real input note) -
            // just check we're still tracking this voice, then forward.
            if (mOutNote.Find(in.voiceId) == nullptr)
               continue;
            NoteEvent out = in;
            out.source = this;
            mOutbox.Push(out);
         }
         else
         {
            if (mOutNote.Find(in.voiceId) == nullptr)
               continue;
            NoteEvent out = in;
            out.source = this;
            out.voiceId = in.voiceId;
            mOutbox.Push(out);
            mOutNote.Erase(in.voiceId);
         }
      }

      mPending.FireDue(mSamplePos, numFrames, mOutbox, this);
      mSamplePos += (uint64_t)numFrames;
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   void SetGlideMs(float ms) { mGlideMs.store(ms, std::memory_order_relaxed); }

private:
   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   double mSampleRate = 48000.0;
   uint64_t mSamplePos = 0;
   VoiceIdMap<int, 128> mOutNote;
   int mLastOutNote = -1;
   DeferredNoteQueue<kMaxPending> mPending;
   std::atomic<float> mGlideMs { 0.0f };
};

GlideNode::GlideNode() = default;
GlideNode::~GlideNode() = default;

void GlideNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioGlideNode>();
   mAudioNode->SetGlideMs(glideMs);
}

void GlideNode::VisitParams(ParamVisitor& v) { v.Float("glideMs", glideMs); }

AudioNode* GlideNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioGlideNode>();
   return mAudioNode.get();
}

// ---- Vibrato ----
// No AudioNode/two-object pair here, deliberately - like LFONode
// (ModulatorNodes.cpp), a pin-less modulator's ProcessBlock would never get
// ticked (nothing in the audio graph calls it; only downstream consumers
// sample Value01()), so this computes straight off Transport::Seconds() on
// whichever thread reads it, the same way LFONode reads Transport::Beats().
VibratoNode::VibratoNode() = default;
VibratoNode::~VibratoNode() = default;

void VibratoNode::CookIfNeeded(int /*frameId*/) {}

void VibratoNode::VisitParams(ParamVisitor& v) { v.Float("rateHz", rateHz); }

float VibratoNode::Value01()
{
   const double seconds = Transport::Instance().Seconds();
   const double hz = (double)std::max(0.01f, rateHz);
   const double phase = std::fmod(seconds * hz, 1.0);
   return (float)(0.5 + 0.5 * std::sin(phase * 2.0 * M_PI));
}

// ------------------------------------------------------------------ Note Echo
class AudioNoteEchoNode : public AudioNode
{
public:
   static constexpr int kMaxPending = 128;

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate;
      mSamplePos = 0;
      for (int i = 0; i < kMaxPending; i++)
         mPending[i].active = false;
      mRepeatIds.Clear();
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      const int numFrames = output.numFrames;
      const int rateMode = mRateMode.load(std::memory_order_relaxed);
      const float rateBeatsP = std::max(0.015625f, mRateBeats.load(std::memory_order_relaxed));
      const float rateSecondsP = std::max(0.01f, mRateSeconds.load(std::memory_order_relaxed));
      const int repeats = mRepeats.load(std::memory_order_relaxed);
      const float decay = mDecay.load(std::memory_order_relaxed) / 100.0f;
      const int transposeStep = mTransposeStep.load(std::memory_order_relaxed);
      const bool muteDry = mMuteDry.load(std::memory_order_relaxed);
      const double bpm = std::max(1.0, (double)Transport::Instance().BlockTempo());
      const double delayMs = rateMode == 0 ? (double)rateBeatsP * 60000.0 / bpm : (double)rateSecondsP * 1000.0;
      const double delaySamples = delayMs * 0.001 * mSampleRate;

      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;

      for (int i = 0; i < n; i++)
      {
         const NoteEvent& in = evts[i];

         // Repeat 0: dry passthrough, unchanged - unless muted (Ableton's
         // Note Echo "Input: Mute"), in which case neither its note-on nor
         // its note-off is ever emitted, so nothing is left dangling.
         if (!muteDry)
         {
            NoteEvent dry = in;
            dry.source = this;
            mOutbox.Push(dry);
         }

         for (int k = 1; k <= repeats; k++)
         {
            // Each repeat is its own voice: sharing the source's id would let the dry
            // note-off (or another repeat's) release the wrong voice downstream.
            const int key = in.voiceId * 16 + k;
            int repeatId = 0;
            if (in.isNoteOn)
            {
               repeatId = NextVoiceId();
            }
            else
            {
               int* found = mRepeatIds.Find(key);
               if (found == nullptr)
                  continue; // its note-on was dropped (saturated): nothing to release
               repeatId = *found;
            }
            Pending* slot = FreeSlot();
            if (slot == nullptr)
               break; // saturated - drop remaining repeats, nothing is left stuck
            if (in.isNoteOn)
               mRepeatIds.GetOrInsert(key) = repeatId;
            slot->active = true;
            slot->note = std::clamp(in.note + transposeStep * k, 0, 127);
            slot->velocity = in.isNoteOn ? std::clamp(in.velocity * std::pow(decay, (float)k), 0.0f, 1.0f)
                                          : in.velocity;
            slot->isNoteOn = in.isNoteOn;
            slot->voiceId = repeatId;
            slot->idKey = in.isNoteOn ? 0 : key; // a note-off frees its id once emitted
            slot->targetSample = mSamplePos + (uint64_t)in.frameOffset + SampleCount(delaySamples * k);
         }
      }

      int activeCount = 0;
      for (int i = 0; i < kMaxPending; i++)
      {
         Pending& p = mPending[i];
         if (!p.active)
            continue;
         if (p.targetSample >= mSamplePos && p.targetSample < mSamplePos + (uint64_t)numFrames)
         {
            NoteEvent out;
            out.note = p.note;
            out.velocity = p.velocity;
            out.isNoteOn = p.isNoteOn;
            out.frameOffset = (int)(p.targetSample - mSamplePos);
            out.source = this;
            out.voiceId = p.voiceId;
            mOutbox.Push(out);
            if (p.idKey != 0)
               mRepeatIds.Erase(p.idKey);
            p.active = false;
         }
         else
         {
            activeCount++;
         }
      }
      mPendingCount.store(activeCount, std::memory_order_relaxed);

      mSamplePos += (uint64_t)numFrames;
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   // Main thread only.
   void PushParams(const NoteEchoNode& n)
   {
      mRateMode.store(n.rateMode, std::memory_order_relaxed);
      mRateBeats.store(n.rateBeats, std::memory_order_relaxed);
      mRateSeconds.store(n.rateSeconds, std::memory_order_relaxed);
      mRepeats.store(std::clamp(n.repeats, 1, NoteEchoNode::kMaxRepeats), std::memory_order_relaxed);
      mDecay.store(n.decay, std::memory_order_relaxed);
      mTransposeStep.store(std::clamp(n.transposePerRepeat, -NoteEchoNode::kMaxTransposePerRepeat,
                                      NoteEchoNode::kMaxTransposePerRepeat), std::memory_order_relaxed);
      mMuteDry.store(n.muteDry, std::memory_order_relaxed);
   }

   int PendingCount() const { return mPendingCount.load(std::memory_order_relaxed); }

private:
   struct Pending
   {
      bool active = false;
      int note = 0;
      float velocity = 0.0f;
      bool isNoteOn = false;
      int voiceId = 0;
      int idKey = 0; // mRepeatIds key to erase when this note-off is emitted (0 = none)
      uint64_t targetSample = 0;
   };

   Pending* FreeSlot()
   {
      for (int i = 0; i < kMaxPending; i++)
         if (!mPending[i].active)
            return &mPending[i];
      return nullptr;
   }

   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   double mSampleRate = 48000.0;
   uint64_t mSamplePos = 0;
   Pending mPending[kMaxPending];
   VoiceIdMap<int, 128> mRepeatIds; // source voiceId * 16 + repeat -> the repeat's own voiceId

   std::atomic<int> mRateMode { 1 };
   std::atomic<float> mRateBeats { 0.25f };
   std::atomic<float> mRateSeconds { 0.15f };
   std::atomic<int> mRepeats { 3 };
   std::atomic<float> mDecay { 60.0f };
   std::atomic<int> mTransposeStep { 0 };
   std::atomic<bool> mMuteDry { false };
   std::atomic<int> mPendingCount { 0 };
};

NoteEchoNode::NoteEchoNode() = default;
NoteEchoNode::~NoteEchoNode() = default;

void NoteEchoNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteEchoNode>();
   mAudioNode->PushParams(*this);
}

void NoteEchoNode::VisitParams(ParamVisitor& v)
{
   v.Int("rateMode", rateMode);
   v.Float("rateBeats", rateBeats);
   v.Float("rateSeconds", rateSeconds);
   v.Int("repeats", repeats);
   v.Float("decay", decay);
   v.Int("transposePerRepeat", transposePerRepeat);
   v.Bool("muteDry", muteDry);
   repeats = std::clamp(repeats, 1, kMaxRepeats);
   transposePerRepeat = std::clamp(transposePerRepeat, -kMaxTransposePerRepeat, kMaxTransposePerRepeat);
}

AudioNode* NoteEchoNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteEchoNode>();
   return mAudioNode.get();
}

int NoteEchoNode::PendingCount() const
{
   return mAudioNode ? mAudioNode->PendingCount() : 0;
}

// ---------------------------------------------------------------- Note Router
class AudioNoteRouterNode : public AudioNode
{
public:
   void PrepareToPlay(double /*sampleRate*/, int /*maxBlockSize*/) override
   {
      mNextIndex = 0;
      mLastRoutedNote = -1;
      mRoutedMask.Clear();
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& /*output*/) override
   {
      const int mode = mMode.load(std::memory_order_relaxed);
      const float probability = mProbability.load(std::memory_order_relaxed);

      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;

      for (int i = 0; i < n; i++)
      {
         const NoteEvent& in = evts[i];
         if (in.note < 0 || in.note > 127)
            continue;

         if (in.isNoteOn)
         {
            int mask = 0;
            switch (mode)
            {
            case NoteRouterNode::kRoundRobin:
               mask = 1 << mNextIndex;
               mNextIndex = (mNextIndex + 1) % 4;
               break;
            case NoteRouterNode::kRandom:
               mask = 1 << std::clamp((int)((mRng.Next() * 0.5f + 0.5f) * 4.0f), 0, 3);
               break;
            case NoteRouterNode::kProbability:
               for (int o = 0; o < 4; o++)
                  if ((mRng.Next() * 0.5f + 0.5f) * 100.0f < probability)
                     mask |= (1 << o);
               if (mask == 0)
                  mask = 1; // never silently drop a note - fall back to output 0
               break;
            case NoteRouterNode::kChain:
            default:
               if (in.note != mLastRoutedNote)
                  mNextIndex = (mNextIndex + 1) % 4;
               mask = 1 << mNextIndex;
               break;
            }

            mRoutedMask.GetOrInsert(in.voiceId) = (uint8_t)mask;
            mLastRoutedNote = in.note;
            mLastMask.store(mask, std::memory_order_relaxed);

            for (int o = 0; o < 4; o++)
            {
               if ((mask & (1 << o)) == 0)
                  continue;
               NoteEvent out = in;
               out.source = this;
               mOutbox[o].Push(out);
            }
         }
         else if (in.bendUpdate)
         {
            // Re-send to the same output channel(s) the note-on was routed
            // to - Router doesn't remap pitch, so the note number is
            // unchanged - and don't clear mRoutedMask; a note that was never
            // routed (dropped in kProbability mode) has nothing to re-send.
            const uint8_t* maskPtr = mRoutedMask.Find(in.voiceId);
            if (maskPtr == nullptr || *maskPtr == 0)
               continue;
            const int mask = *maskPtr;
            for (int o = 0; o < 4; o++)
            {
               if ((mask & (1 << o)) == 0)
                  continue;
               NoteEvent out = in;
               out.source = this;
               mOutbox[o].Push(out);
            }
         }
         else
         {
            const uint8_t* maskPtr = mRoutedMask.Find(in.voiceId);
            if (maskPtr == nullptr || *maskPtr == 0)
               continue;
            const int mask = *maskPtr;
            for (int o = 0; o < 4; o++)
            {
               if ((mask & (1 << o)) == 0)
                  continue;
               NoteEvent out = in;
               out.source = this;
               mOutbox[o].Push(out);
            }
            mRoutedMask.Erase(in.voiceId);
         }
      }
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox[0]; }
   NoteEventQueue* NoteOutbox(int outputSlot) override
   {
      return &mOutbox[std::clamp(outputSlot, 0, 3)];
   }
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   // Main thread only.
   void PushParams(const NoteRouterNode& n)
   {
      mMode.store(n.mode, std::memory_order_relaxed);
      mProbability.store(n.probability, std::memory_order_relaxed);
   }

   int LastMask() const { return mLastMask.load(std::memory_order_relaxed); }

private:
   NoteEventQueue mOutbox[4];
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   DspMath::WhiteNoise mRng;

   int mNextIndex = 0;
   int mLastRoutedNote = -1;
   VoiceIdMap<uint8_t, 128> mRoutedMask;

   std::atomic<int> mMode { NoteRouterNode::kRoundRobin };
   std::atomic<float> mProbability { 50.0f };
   std::atomic<int> mLastMask { 0 };
};

NoteRouterNode::NoteRouterNode() = default;
NoteRouterNode::~NoteRouterNode() = default;

void NoteRouterNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteRouterNode>();
   mAudioNode->PushParams(*this);
}

void NoteRouterNode::VisitParams(ParamVisitor& v)
{
   v.Int("mode", mode);
   v.Float("probability", probability);
}

AudioNode* NoteRouterNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteRouterNode>();
   return mAudioNode.get();
}

const char* NoteRouterNode::OutputLabel(int index) const
{
   static const char* kLabels[4] = { "1", "2", "3", "4" };
   return kLabels[std::clamp(index, 0, 3)];
}

int NoteRouterNode::LastRoutedMask() const
{
   return mAudioNode ? mAudioNode->LastMask() : 0;
}

// ------------------------------------------------------------------- Merge
// The system's only note fan-in point: up to kSlots inboxes, merged into one
// outbox in timestamp order. voiceId is passed through byte-for-byte (never
// regenerated - see VoiceAllocator::NoteOff), so identical pitches arriving
// from different inputs at once become independent overlapping voices, not a
// collision. source is rewritten to `this` on every forwarded event, same
// convention as every other node in this file.
class AudioNoteMergeNode : public AudioNode
{
public:
   static constexpr int kSlots = NoteMergeNode::kSlots;

   void PrepareToPlay(double /*sampleRate*/, int /*maxBlockSize*/) override {}

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& /*output*/) override
   {
      // kSlots * 64 == NoteEventQueue::kCapacity, so the worst case (all
      // slots fully saturated in one block) fits without overflow.
      NoteEvent all[kSlots * 64];
      int total = 0;

      for (int s = 0; s < kSlots; s++)
      {
         if (mInbox[s] == nullptr)
            continue;
         NoteEvent evts[64];
         const int n = mInbox[s]->Pop(mCursor[s], evts, 64);
         for (int i = 0; i < n && total < kSlots * 64; i++)
            all[total++] = evts[i];
      }

      std::stable_sort(all, all + total, [](const NoteEvent& a, const NoteEvent& b)
      {
         return a.frameOffset < b.frameOffset;
      });

      for (int i = 0; i < total; i++)
      {
         NoteEvent out = all[i];
         out.source = this;
         mOutbox.Push(out);
      }
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }

   void SetNoteInbox(int inputSlot, NoteEventQueue* inbox, int cursor) override
   {
      if (inputSlot >= 0 && inputSlot < kSlots)
      {
         mInbox[inputSlot] = inbox;
         mCursor[inputSlot] = cursor;
      }
   }

private:
   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox[kSlots] = {};
   int mCursor[kSlots] = { -1, -1, -1, -1 };
};

NoteMergeNode::NoteMergeNode() = default;
NoteMergeNode::~NoteMergeNode() = default;

void NoteMergeNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteMergeNode>();
}

void NoteMergeNode::VisitParams(ParamVisitor& /*v*/)
{
   // No editable params - only the note-input cables.
}

AudioNode* NoteMergeNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteMergeNode>();
   return mAudioNode.get();
}

const char* NoteMergeNode::InputLabel(int slot) const
{
   static const char* kLabels[kSlots] = { "1", "2", "3", "4" };
   return (slot >= 0 && slot < kSlots) ? kLabels[slot] : nullptr;
}

// ---------------------------------------------------------------- Switcher
class AudioNoteSwitcherNode : public AudioNode
{
public:
   static constexpr int kSlots = NoteSwitcherNode::kSlots;

   struct VoiceInfo
   {
      uint8_t slot = 0;
      int note = 0;
   };

   void PrepareToPlay(double /*sampleRate*/, int /*maxBlockSize*/) override
   {
      mSourceSlot.Clear();
      mActiveSlotReadout.store(-1, std::memory_order_relaxed);
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& /*output*/) override
   {
      // 1. Compute active connected slot from clock or manualSlot
      int connected[kSlots];
      int count = 0;
      for (int i = 0; i < kSlots; i++)
      {
         if (mInbox[i] != nullptr)
            connected[count++] = i;
      }

      int activeSlot = -1;
      if (count > 0)
      {
         const bool manual = mManual.load(std::memory_order_relaxed);
         const int manualSlot = mManualSlot.load(std::memory_order_relaxed);
         if (manual || count == 1)
         {
            const Transport& tr = Transport::Instance();
            const int pick = manual ? mLaunchedSlot.Resolve(std::clamp(manualSlot, 0, kSlots - 1), tr.BlockStartBeats(), tr.IsPlaying(), tr.LaunchQuantize()) : connected[0];
            activeSlot = (mInbox[pick] != nullptr) ? pick : connected[0];
         }
         else
         {
            const int rateMode = mRateMode.load(std::memory_order_relaxed);
            if (rateMode == 0)
            {
               const float rateBeats = std::max(0.01f, mRateBeats.load(std::memory_order_relaxed));
               const double clock = Transport::Instance().Beats();
               const double pos = clock / (double)rateBeats;
               const long long index = (long long)std::floor(pos);
               activeSlot = connected[(int)(((index % count) + count) % count)];
            }
            else
            {
               const float rateSeconds = std::max(0.01f, mRateSeconds.load(std::memory_order_relaxed));
               const double clock = Transport::Instance().Seconds();
               const double pos = clock / (double)rateSeconds;
               const long long index = (long long)std::floor(pos);
               activeSlot = connected[(int)(((index % count) + count) % count)];
            }
         }
      }
      mActiveSlotReadout.store(activeSlot, std::memory_order_relaxed);

      // 2. Pop events from all 4 inboxes
      struct TaggedEvent
      {
         NoteEvent event;
         uint8_t slot;
      };
      TaggedEvent all[kSlots * 64];
      int total = 0;

      for (int s = 0; s < kSlots; s++)
      {
         if (mInbox[s] == nullptr)
            continue;
         NoteEvent evts[64];
         const int n = mInbox[s]->Pop(mCursor[s], evts, 64);
         for (int i = 0; i < n && total < kSlots * 64; i++)
         {
            all[total].event = evts[i];
            all[total].slot = (uint8_t)s;
            total++;
         }
      }

      std::stable_sort(all, all + total, [](const TaggedEvent& a, const TaggedEvent& b)
      {
         return a.event.frameOffset < b.event.frameOffset;
      });

      // 3-5. Forward note-ons from active slot, note-offs/bends from registered voices
      for (int i = 0; i < total; i++)
      {
         const NoteEvent& e = all[i].event;
         const uint8_t slot = all[i].slot;

         if (e.isNoteOn)
         {
            if ((int)slot == activeSlot)
            {
               mSourceSlot.GetOrInsert(e.voiceId) = { slot, e.note };
               NoteEvent out = e;
               out.source = this;
               mOutbox.Push(out);
            }
         }
         else
         {
            if (mSourceSlot.Find(e.voiceId) != nullptr)
            {
               NoteEvent out = e;
               out.source = this;
               mOutbox.Push(out);
               if (!e.bendUpdate)
                  mSourceSlot.Erase(e.voiceId);
            }
         }
      }

      // 6. Orphan flush: if slot for a sounding voice became disconnected, emit note-off and erase
      mSourceSlot.ForEach([this](int voiceId, VoiceInfo& v) -> bool
      {
         if (v.slot >= kSlots || mInbox[v.slot] == nullptr)
         {
            NoteEvent off;
            off.note = v.note;
            off.velocity = 0.0f;
            off.isNoteOn = false;
            off.frameOffset = 0;
            off.source = this;
            off.voiceId = voiceId;
            mOutbox.Push(off);
            return true;
         }
         return false;
      });
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }

   void SetNoteInbox(int inputSlot, NoteEventQueue* inbox, int cursor) override
   {
      if (inputSlot >= 0 && inputSlot < kSlots)
      {
         mInbox[inputSlot] = inbox;
         mCursor[inputSlot] = cursor;
      }
   }

   void PushParams(int rateMode, float rateBeats, float rateSeconds, bool manual, int manualSlot)
   {
      mRateMode.store(rateMode, std::memory_order_relaxed);
      mRateBeats.store(rateBeats, std::memory_order_relaxed);
      mRateSeconds.store(rateSeconds, std::memory_order_relaxed);
      mManual.store(manual, std::memory_order_relaxed);
      mManualSlot.store(manualSlot, std::memory_order_relaxed);
   }

   int ActiveSlot() const { return mActiveSlotReadout.load(std::memory_order_relaxed); }

private:
   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox[kSlots] = {};
   int mCursor[kSlots] = { -1, -1, -1, -1 };
   VoiceIdMap<VoiceInfo, 128> mSourceSlot;

   std::atomic<int> mActiveSlotReadout { -1 };
   std::atomic<int> mRateMode { 0 };
   std::atomic<float> mRateBeats { 4.0f };
   std::atomic<float> mRateSeconds { 1.0f };
   std::atomic<bool> mManual { false };
   std::atomic<int> mManualSlot { 0 };
   MusicTime::LaunchedInt mLaunchedSlot; // audio thread only
};

NoteSwitcherNode::NoteSwitcherNode() = default;
NoteSwitcherNode::~NoteSwitcherNode() = default;

void NoteSwitcherNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteSwitcherNode>();
   mAudioNode->PushParams(rateMode, rateBeats, rateSeconds, manual, manualSlot);
}

void NoteSwitcherNode::VisitParams(ParamVisitor& v)
{
   v.Int("rateMode", rateMode);
   v.Float("rateBeats", rateBeats);
   v.Float("rateSeconds", rateSeconds);
   v.Bool("manual", manual);
   v.Int("manualSlot", manualSlot);
}

AudioNode* NoteSwitcherNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteSwitcherNode>();
   return mAudioNode.get();
}

const char* NoteSwitcherNode::InputLabel(int slot) const
{
   static const char* kLabels[kSlots] = { "1", "2", "3", "4" };
   return (slot >= 0 && slot < kSlots) ? kLabels[slot] : nullptr;
}

int NoteSwitcherNode::ActiveSlot() const
{
   return mAudioNode ? mAudioNode->ActiveSlot() : -1;
}

// ---------------------------------------------------------------- Arpeggiator
class AudioArpeggiatorNode : public AudioNode
{
public:
   static constexpr int kMaxHeld = 16;
   static constexpr int kMaxExpanded = kMaxHeld * 4 * 4; // held notes x up to 4 octaves x up to 4x (repeat x4 / stairs)

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate;
      mSamplePos = 0;
      mHeldCount = 0;
      mClock.Reset();
      mStepCounter = 0;
      mGridStep = 0;
      mCurrentOutNote = -1;
      mCurrentOutVoiceId = 0;
      mPendingOffActive = false;
      mRestart.Cancel(); // a rebuild/reset drops a waiting press
      mGridStepReadout.store(-1, std::memory_order_relaxed);
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      const int numFrames = output.numFrames;
      const int mode = mMode.load(std::memory_order_relaxed);
      const int octaves = std::clamp(mOctaves.load(std::memory_order_relaxed), 1, 4);
      const int rateMode = mRateMode.load(std::memory_order_relaxed);
      const float rateBeatsP = std::max(0.015625f, mRateBeats.load(std::memory_order_relaxed));
      const float rateSecondsP = std::max(0.01f, mRateSeconds.load(std::memory_order_relaxed));
      const float gatePercent = std::clamp(mGatePercent.load(std::memory_order_relaxed), 1.0f, 100.0f);
      const double bpm = (double)Transport::Instance().BlockTempo();
      // Free (seconds) mode is expressed as an equivalent beat count at the
      // current tempo, so it can reuse the same beats-based step clock every
      // other generator in this file uses - tempo-independent by construction
      // since samplesPerBeat and this both scale with bpm and cancel out.
      const double rateBeats = std::max(0.001, rateMode == 1 ? (double)rateSecondsP * bpm / 60.0 : (double)rateBeatsP);

      // Held-note bookkeeping from the incoming stream - this is the only
      // thing incoming events affect. The arp's own output is timed
      // separately, below.
      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;
      for (int i = 0; i < n; i++)
      {
         const NoteEvent& e = evts[i];
         if (e.note < 0 || e.note > 127)
            continue;
         if (e.isNoteOn)
         {
            bool found = false;
            for (int h = 0; h < mHeldCount; h++)
               if (mHeld[h].note == e.note) { mHeld[h].velocity = e.velocity; mHeld[h].voiceId = e.voiceId; found = true; break; }
            if (!found && mHeldCount < kMaxHeld)
               mHeld[mHeldCount++] = { e.note, e.velocity, e.voiceId };
         }
         else
         {
            // Match by voiceId, not note: a legato replay or doubled chord
            // note at the same pitch reuses this pitch's held slot (see the
            // note-on branch above), so a stale note-off from the note-on it
            // actually displaced must not be allowed to release the slot
            // that now belongs to a newer voice.
            for (int h = 0; h < mHeldCount; h++)
            {
               if (mHeld[h].voiceId == e.voiceId)
               {
                  for (int k = h; k < mHeldCount - 1; k++)
                     mHeld[k] = mHeld[k + 1];
                  mHeldCount--;
                  break;
               }
            }
         }
      }
      mHeldCountReadout.store(mHeldCount, std::memory_order_relaxed);

      // Fire a previously-scheduled gate-off before considering a new step,
      // so two output notes are never sounding at once.
      auto flushOff = [&](uint64_t before)
      {
         if (!mPendingOffActive || mPendingOffSample >= before)
            return;
         NoteEvent off;
         off.note = mCurrentOutNote;
         off.velocity = 0.0f;
         off.isNoteOn = false;
         const int offset = (mPendingOffSample > mSamplePos) ? (int)(mPendingOffSample - mSamplePos) : 0;
         off.frameOffset = std::clamp(offset, 0, numFrames - 1);
         off.source = this;
         off.voiceId = mCurrentOutVoiceId;
         mOutbox.Push(off);
         mPendingOffActive = false;
         mCurrentOutNote = -1;
      };

      const bool accurate = mStepTiming.load(std::memory_order_relaxed) != 0;
      if (!accurate)
         flushOff(mSamplePos + (uint64_t)numFrames);
      // A press only means something while the transport runs: a stopped
      // transport never reaches the grid line, so the press must not stay
      // armed and fire at some later play.
      const bool restartPlaying = Transport::Instance().IsPlaying();
      if (restartPlaying)
         mRestart.Poll(Transport::Instance().BlockStartBeats(), true);
      else
         mRestart.Cancel();
      StepTick ticks[StepClock::kMaxTicks];
      const int nTicks = mClock.Ticks(rateBeats, bpm, mSampleRate, numFrames, accurate, ticks);
      for (int t = 0; t < nTicks; t++)
      {
         const int frame = ticks[t].frame;
         flushOff(mSamplePos + (uint64_t)frame + 1);
         // The launch grid is the Transport's (beats), whatever the rate mode:
         // a tick's transport beat is step * rateBeats in sample-accurate mode
         // (rateBeats is the seconds rate at this tempo in free mode) and the
         // block start in block-start mode.
         if (mRestart.Due(accurate ? (double)ticks[t].step * rateBeats : Transport::Instance().BlockStartBeats()))
         {
            // The pattern and the gate grid both start over on this tick.
            mStepCounter = 0;
            mGridStep = 0;
         }

         // The grid-gate clock advances on every step tick, unconditionally -
         // including when nothing is held and when the step is gated off.
         // mStepCounter (below) stays a distinct counter that only advances
         // while notes are actually being selected, i.e. the note-*selection*
         // index; this one is purely the gate grid's own position.
         const int gridStep = (int)(mGridStep % (uint64_t)ArpeggiatorNode::kGateSteps);
         mGridStep++;
         const bool gated = ((mStepGates.load(std::memory_order_relaxed) >> gridStep) & 1) != 0;

         // Following the song with nothing held, it arpeggiates the bar's chord itself.
         const bool follow = mFollowChords.load(std::memory_order_relaxed);
         const double stepBeats = accurate ? (double)ticks[t].step * rateBeats : Transport::Instance().BlockStartBeats();
         int chordDegree = 0, chordType = 0;
         const bool ownChord = follow && mHeldCount == 0 && restartPlaying &&
                               Transport::Instance().SongChordAt(stepBeats, chordDegree, chordType);
         if (ownChord)
            HoldChord(chordDegree, chordType);

         if (mHeldCount > 0)
         {
            mGridStepReadout.store(gridStep, std::memory_order_relaxed);

            int seqNote[kMaxExpanded];
            float seqVel[kMaxExpanded];
            const int seqLen = BuildSequence(mode, octaves, seqNote, seqVel);

            if (seqLen > 0)
            {
               int idx = 0;
               if (mode == ArpeggiatorNode::kRandom)
               {
                  idx = std::clamp((int)((mRng.Next() * 0.5f + 0.5f) * (float)seqLen), 0, seqLen - 1);
               }
               else if ((mode == ArpeggiatorNode::kUpDown || mode == ArpeggiatorNode::kDownUp) && seqLen > 1)
               {
                  const int pingpongLen = 2 * (seqLen - 1);
                  const int p = (int)(mStepCounter % (uint64_t)pingpongLen);
                  idx = (p < seqLen) ? p : (pingpongLen - p);
               }
               else
               {
                  idx = (int)(mStepCounter % (uint64_t)seqLen);
               }
               // Advances on a gated-off step too, so muting a step punches a
               // hole in the pattern rather than time-shifting the notes
               // after it (matches Ableton's/Elektron's step-mute behaviour).
               mStepCounter++;

               // Close any still-sounding note first (gate >= 100% case, or
               // the previous step's note when this one is gated off).
               if (mCurrentOutNote >= 0)
               {
                  NoteEvent off;
                  off.note = mCurrentOutNote;
                  off.velocity = 0.0f;
                  off.isNoteOn = false;
                  off.frameOffset = frame;
                  off.source = this;
                  off.voiceId = mCurrentOutVoiceId;
                  mOutbox.Push(off);
                  mPendingOffActive = false;
               }

               if (gated)
               {
                  int outNote = seqNote[idx];
                  if (mUseGlobalScale.load(std::memory_order_relaxed))
                     outNote = std::clamp(MusicTime::SnapToScale(outNote, Transport::Instance().Key(),
                                                                  Transport::Instance().Scale(), MusicTime::kSnapNearest),
                                          0, 127);
                  else if (follow)
                     outNote = SongChords::Follow(outNote, stepBeats, 0, 127, true);
                  NoteEvent on;
                  on.note = outNote;
                  on.velocity = seqVel[idx];
                  on.isNoteOn = true;
                  on.frameOffset = frame;
                  on.source = this;
                  on.voiceId = NextVoiceId();
                  mOutbox.Push(on);
                  mCurrentOutNote = on.note;
                  mCurrentOutVoiceId = on.voiceId;
                  mCurrentOutNoteReadout.store(on.note, std::memory_order_relaxed);

                  const double samplesPerBeat = mSampleRate * 60.0 / std::max(1.0, bpm);
                  const double stepSamples = rateBeats * samplesPerBeat;
                  const double gateSamples = stepSamples * (double)gatePercent / 100.0;
                  mPendingOffSample = mSamplePos + (uint64_t)frame + SampleCount(gateSamples);
                  mPendingOffActive = true;
               }
               else
               {
                  mCurrentOutNote = -1;
                  mCurrentOutNoteReadout.store(-1, std::memory_order_relaxed);
               }
            }
         }
         if (ownChord)
            mHeldCount = 0; // borrowed for this step only
         if (mHeldCount == 0 && !ownChord)
         {
            mGridStepReadout.store(-1, std::memory_order_relaxed);
            if (mCurrentOutNote >= 0)
            {
               // Nothing held any more - close whatever was still sounding.
               NoteEvent off;
               off.note = mCurrentOutNote;
               off.velocity = 0.0f;
               off.isNoteOn = false;
               off.frameOffset = frame;
               off.source = this;
               off.voiceId = mCurrentOutVoiceId;
               mOutbox.Push(off);
               mCurrentOutNote = -1;
               mCurrentOutNoteReadout.store(-1, std::memory_order_relaxed);
               mPendingOffActive = false;
            }
         }
      }
      if (accurate)
         flushOff(mSamplePos + (uint64_t)numFrames);

      mSamplePos += (uint64_t)numFrames;
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   // Main thread only.
   void PushParams(const ArpeggiatorNode& n)
   {
      mMode.store(n.mode, std::memory_order_relaxed);
      mOctaves.store(n.octaves, std::memory_order_relaxed);
      mRateMode.store(n.rateMode, std::memory_order_relaxed);
      mRateBeats.store(n.rateBeats, std::memory_order_relaxed);
      mRateSeconds.store(n.rateSeconds, std::memory_order_relaxed);
      mGatePercent.store(n.gatePercent, std::memory_order_relaxed);
      mStepGates.store(n.stepGates, std::memory_order_relaxed);
      mUseGlobalScale.store(n.useGlobalScale, std::memory_order_relaxed);
      mFollowChords.store(n.followChords, std::memory_order_relaxed);
      mStepTiming.store(n.stepTiming, std::memory_order_relaxed);
   }

   int HeldCount() const { return mHeldCountReadout.load(std::memory_order_relaxed); }
   int CurrentNote() const { return mCurrentOutNoteReadout.load(std::memory_order_relaxed); }
   int CurrentGridStep() const { return mGridStepReadout.load(std::memory_order_relaxed); }
   void RequestRestart() { mRestart.Request(); }
   bool RestartArmed() const { return mRestart.Armed(); }

private:
   struct HeldNote
   {
      int note = 0;
      float velocity = 0.0f;
      int voiceId = 0;
   };

   // The song's chord as three held notes around middle C.
   void HoldChord(int degree, int type)
   {
      const Transport& tr = Transport::Instance();
      int offsets[8];
      const int n = std::min(NoteTheory::ChordTypeOffsets(type, 3, offsets), (int)kMaxHeld);
      for (int i = 0; i < n; i++)
         mHeld[i] = { std::clamp(MusicTime::DegreeToNote(degree + offsets[i], 4, tr.Key(), tr.Scale()), 0, 127), 0.8f, 0 };
      mHeldCount = n;
   }

   int BuildSequence(int mode, int octaves, int outNote[kMaxExpanded], float outVel[kMaxExpanded])
   {
      struct Pair { int note; float vel; };
      Pair tmp[kMaxExpanded];
      int n = 0;
      for (int o = 0; o < octaves; o++)
      {
         for (int i = 0; i < mHeldCount; i++)
         {
            if (n >= kMaxExpanded)
               break;
            tmp[n].note = std::clamp(mHeld[i].note + 12 * o, 0, 127);
            tmp[n].vel = mHeld[i].velocity;
            n++;
         }
      }

      if (mode != ArpeggiatorNode::kAsPlayed && mode != ArpeggiatorNode::kRandom)
      {
         std::sort(tmp, tmp + n, [](const Pair& a, const Pair& b) { return a.note < b.note; });
         if (mode == ArpeggiatorNode::kDown || mode == ArpeggiatorNode::kDownUp || mode == ArpeggiatorNode::kStairsDown)
            std::reverse(tmp, tmp + n);
         else if (mode == ArpeggiatorNode::kConverge)
         {
            // Outside-in: lowest, highest, 2nd-lowest, 2nd-highest, ...
            Pair rearr[kMaxExpanded];
            int lo = 0, hi = n - 1, w = 0;
            while (lo <= hi)
            {
               rearr[w++] = tmp[lo++];
               if (lo <= hi)
                  rearr[w++] = tmp[hi--];
            }
            std::copy(rearr, rearr + n, tmp);
         }
         else if (mode == ArpeggiatorNode::kDiverge)
         {
            // Inside-out: from the middle, alternating outward.
            Pair rearr[kMaxExpanded];
            int w = 0, lo, hi;
            const int mid = n / 2;
            if (n % 2 == 1)
            {
               rearr[w++] = tmp[mid];
               lo = mid - 1;
               hi = mid + 1;
            }
            else
            {
               lo = mid - 1;
               hi = mid;
            }
            while (lo >= 0 || hi < n)
            {
               if (lo >= 0)
                  rearr[w++] = tmp[lo--];
               if (hi < n)
                  rearr[w++] = tmp[hi++];
            }
            std::copy(rearr, rearr + n, tmp);
         }
      }

      // At this point tmp[0..n) is the base sequence Up/Down/Converge/
      // Diverge/Random/As Played already use - ascending (or descending, or
      // outside-in/inside-out reordered) pitch, octave-outer. That base *is*
      // "spread" (C3 D3 E3, C4 D4 E4), so Spread needs no branch of its own.
      // The remaining new modes reshape this base sequence further.
      if (mode == ArpeggiatorNode::kJoin || mode == ArpeggiatorNode::kJoinSpread)
      {
         // Octave-interleaved (C3 C4, D3 D4, E3 E4): sort the held notes
         // (pre-octave-expansion) ascending, then walk octaves inner per note.
         // Join/Spread alternates between this ordering and the base
         // (spread) ordering above once per full cycle through the pattern.
         const bool useJoinOrdering = (mode == ArpeggiatorNode::kJoin) || n <= 0 ||
                                       (((mStepCounter / (uint64_t)n) % 2) == 0);
         if (useJoinOrdering)
         {
            Pair heldSorted[kMaxHeld];
            const int hn = std::min(mHeldCount, kMaxHeld);
            for (int i = 0; i < hn; i++)
               heldSorted[i] = { mHeld[i].note, mHeld[i].velocity };
            std::sort(heldSorted, heldSorted + hn, [](const Pair& a, const Pair& b) { return a.note < b.note; });

            int w = 0;
            for (int i = 0; i < hn; i++)
            {
               for (int o = 0; o < octaves; o++)
               {
                  if (w >= kMaxExpanded)
                     break;
                  tmp[w].note = std::clamp(heldSorted[i].note + 12 * o, 0, 127);
                  tmp[w].vel = heldSorted[i].vel;
                  w++;
               }
            }
            n = w;
         }
      }
      else if (mode == ArpeggiatorNode::kRepeat2 || mode == ArpeggiatorNode::kRepeat4)
      {
         // Pitch-sorted ascending, each entry emitted 2 / 4 times consecutively.
         const int reps = (mode == ArpeggiatorNode::kRepeat4) ? 4 : 2;
         Pair rearr[kMaxExpanded];
         int w = 0;
         for (int i = 0; i < n && w < kMaxExpanded; i++)
            for (int r = 0; r < reps && w < kMaxExpanded; r++)
               rearr[w++] = tmp[i];
         std::copy(rearr, rearr + w, tmp);
         n = w;
      }
      else if (mode == ArpeggiatorNode::kStairsUp || mode == ArpeggiatorNode::kStairsDown)
      {
         // Two-forward walking pairs, wrapping: for C-E-G -> C E, E G, G C.
         // (base sequence is already descending for StairsDown, above.)
         Pair rearr[kMaxExpanded];
         int w = 0;
         if (n > 0)
         {
            for (int i = 0; i < n && w + 1 < kMaxExpanded; i++)
            {
               rearr[w++] = tmp[i];
               rearr[w++] = tmp[(i + 1) % n];
            }
         }
         std::copy(rearr, rearr + w, tmp);
         n = w;
      }

      for (int i = 0; i < n; i++)
      {
         outNote[i] = tmp[i].note;
         outVel[i] = tmp[i].vel;
      }
      return n;
   }

   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   double mSampleRate = 48000.0;
   uint64_t mSamplePos = 0;
   DspMath::WhiteNoise mRng;

   HeldNote mHeld[kMaxHeld];
   int mHeldCount = 0;

   StepClock mClock;
   RestartLatch mRestart;
   uint64_t mStepCounter = 0;
   uint64_t mGridStep = 0;
   int mCurrentOutNote = -1;
   int mCurrentOutVoiceId = 0;
   bool mPendingOffActive = false;
   uint64_t mPendingOffSample = 0;

   std::atomic<int> mMode { ArpeggiatorNode::kUp };
   std::atomic<int> mOctaves { 1 };
   std::atomic<int> mRateMode { 0 };
   std::atomic<float> mRateBeats { 0.25f };
   std::atomic<float> mRateSeconds { 0.2f };
   std::atomic<float> mGatePercent { 80.0f };
   std::atomic<int> mStepGates { 0xFF };
   std::atomic<bool> mFollowChords { false };
   std::atomic<bool> mUseGlobalScale { false };
   std::atomic<int> mStepTiming { 1 };
   std::atomic<int> mHeldCountReadout { 0 };
   std::atomic<int> mCurrentOutNoteReadout { -1 };
   std::atomic<int> mGridStepReadout { -1 };
};

ArpeggiatorNode::ArpeggiatorNode() = default;
ArpeggiatorNode::~ArpeggiatorNode() = default;

void ArpeggiatorNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioArpeggiatorNode>();
   mAudioNode->PushParams(*this);
}

void ArpeggiatorNode::VisitParams(ParamVisitor& v)
{
   v.Int("mode", mode);
   v.Int("octaves", octaves);
   v.Int("rateMode", rateMode);
   v.Float("rateBeats", rateBeats);
   v.Float("rateSeconds", rateSeconds);
   v.Float("gatePercent", gatePercent);
   v.Int("stepGates", stepGates);
   v.Bool("useGlobalScale", useGlobalScale);
   v.Bool("followChords", followChords);
   v.Int("stepTiming", stepTiming); // not a control: 0 = block-start step timing (saved before the fix)
}

AudioNode* ArpeggiatorNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioArpeggiatorNode>();
   return mAudioNode.get();
}

void ArpeggiatorNode::SetRestartLevel(bool level)
{
   const bool rising = RestartRisingEdge(level, mRestartLevel, mRestartLevelStamp);
   if (rising)
      RequestRestart();
}

void ArpeggiatorNode::RequestRestart()
{
   mRestartPresses++;
   GetAudioNode();
   mAudioNode->RequestRestart();
}

bool ArpeggiatorNode::RestartArmed() const
{
   return mAudioNode && mAudioNode->RestartArmed();
}

int ArpeggiatorNode::HeldCount() const
{
   return mAudioNode ? mAudioNode->HeldCount() : 0;
}

int ArpeggiatorNode::CurrentNote() const
{
   return mAudioNode ? mAudioNode->CurrentNote() : -1;
}

int ArpeggiatorNode::CurrentGridStep() const
{
   return mAudioNode ? mAudioNode->CurrentGridStep() : -1;
}

const std::vector<std::string>& ArpeggiatorNode::PresetNames()
{
   static const std::vector<std::string> kNames = { "Classic Up", "Trance Gate", "Pedal Stairs",
                                                     "Chord Spread", "Broken Random", "Wide Converge",
                                                     "Octave Join" };
   return kNames;
}

void ArpeggiatorNode::ApplyPreset(int index)
{
   // Each preset sets a complete state (mode, octaves, rate, gate, step
   // gates) rather than layering on whatever was already dialed in.
   mode = kUp;
   octaves = 1;
   rateMode = 0;
   rateBeats = 0.25f; // 1/16
   gatePercent = 80.0f;
   stepGates = 0xFF;

   switch (index)
   {
      case 0: // Classic Up
         break;
      case 1: // Trance Gate
         octaves = 2;
         gatePercent = 40.0f;
         stepGates = 0b10111011;
         break;
      case 2: // Pedal Stairs
         mode = kStairsUp;
         rateBeats = 0.5f; // 1/8
         break;
      case 3: // Chord Spread
         mode = kSpread;
         octaves = 3;
         rateBeats = 0.5f; // 1/8
         gatePercent = 95.0f;
         break;
      case 4: // Broken Random
         mode = kRandom;
         octaves = 2;
         stepGates = 0b11011010;
         break;
      case 5: // Wide Converge
         mode = kConverge;
         octaves = 2;
         rateBeats = 0.5f; // 1/8
         break;
      case 6: // Octave Join
         mode = kJoin;
         octaves = 2;
         gatePercent = 70.0f;
         break;
      default:
         break;
   }
}

// ------------------------------------------------------------- Note Sequencer
class AudioNoteSequencerNode : public AudioNode
{
public:
   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate;
      mSamplePos = 0;
      mClock.Reset();
      mCurrentOutNote = -1;
      mCurrentOutVoiceId = 0;
      mPendingOffActive = false;
      mStepOffset = 0;
      mRestart.Cancel();
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      const int numFrames = output.numFrames;
      // Play starts the pattern on the transport grid again: a restart's
      // offset lasts until the transport stops (or is reset).
      const unsigned long long epoch = Transport::Instance().ResetEpoch();
      if (epoch != mEpoch)
      {
         mStepOffset = 0;
         mRestart.Cancel();
      }
      mEpoch = epoch;
      if (Transport::Instance().IsPlaying())
         mRestart.Poll(Transport::Instance().BlockStartBeats(), true);
      else
         mRestart.Cancel(); // a stopped transport never reaches the grid line
      const int steps = std::clamp(mSteps.load(std::memory_order_relaxed), 1, NoteSequencerNode::kMaxSteps);
      const int rateMode = mRateMode.load(std::memory_order_relaxed);
      const float rateBeatsP = std::max(0.015625f, mRateBeats.load(std::memory_order_relaxed));
      const float rateSecondsP = std::max(0.01f, mRateSeconds.load(std::memory_order_relaxed));
      const float gatePercent = std::clamp(mGatePercent.load(std::memory_order_relaxed), 1.0f, 100.0f);
      const double bpm = (double)Transport::Instance().BlockTempo();
      const double rateBeats = std::max(0.001, rateMode == 1 ? (double)rateSecondsP * bpm / 60.0 : (double)rateBeatsP);

      auto flushOff = [&](uint64_t before)
      {
         if (!mPendingOffActive || mPendingOffSample >= before)
            return;
         NoteEvent off;
         off.note = mCurrentOutNote;
         off.velocity = 0.0f;
         off.isNoteOn = false;
         const int offset = (mPendingOffSample > mSamplePos) ? (int)(mPendingOffSample - mSamplePos) : 0;
         off.frameOffset = std::clamp(offset, 0, numFrames - 1);
         off.source = this;
         off.voiceId = mCurrentOutVoiceId;
         mOutbox.Push(off);
         mPendingOffActive = false;
         mCurrentOutNote = -1;
      };

      const bool accurate = mStepTiming.load(std::memory_order_relaxed) != 0;
      if (!accurate)
         flushOff(mSamplePos + (uint64_t)numFrames);
      StepTick ticks[StepClock::kMaxTicks];
      const int nTicks = mClock.Ticks(rateBeats, bpm, mSampleRate, numFrames, accurate, ticks);
      for (int t = 0; t < nTicks; t++)
      {
         const long long step = ticks[t].step;
         const int frame = ticks[t].frame;
         flushOff(mSamplePos + (uint64_t)frame + 1);
         if (mRestart.Due(accurate ? (double)step * rateBeats : Transport::Instance().BlockStartBeats()))
            mStepOffset = step; // this tick plays step 1
         const long long rel = step - mStepOffset;
         const int idx = (int)(((rel % steps) + steps) % steps);
         mCurrentStepReadout.store(idx, std::memory_order_relaxed);

         if (mEnabled[idx].load(std::memory_order_relaxed))
         {
            if (mCurrentOutNote >= 0)
            {
               NoteEvent off;
               off.note = mCurrentOutNote;
               off.velocity = 0.0f;
               off.isNoteOn = false;
               off.frameOffset = frame;
               off.source = this;
               off.voiceId = mCurrentOutVoiceId;
               mOutbox.Push(off);
               mPendingOffActive = false;
            }

            NoteEvent on;
            int outNote = mNote[idx].load(std::memory_order_relaxed);
            if (mUseGlobalScale.load(std::memory_order_relaxed))
               outNote = MusicTime::SnapToScale(outNote, Transport::Instance().Key(), Transport::Instance().Scale(), MusicTime::kSnapNearest);
            on.note = std::clamp(outNote, 0, 127);
            on.velocity = std::clamp(mVelocity[idx].load(std::memory_order_relaxed), 0.0f, 1.0f);
            on.isNoteOn = true;
            on.frameOffset = frame;
            on.source = this;
            on.voiceId = NextVoiceId();
            mOutbox.Push(on);
            mCurrentOutNote = on.note;
            mCurrentOutVoiceId = on.voiceId;

            const double samplesPerBeat = mSampleRate * 60.0 / std::max(1.0, bpm);
            const double stepSamples = rateBeats * samplesPerBeat;
            const double gateSamples = stepSamples * (double)gatePercent / 100.0;
            mPendingOffSample = mSamplePos + (uint64_t)frame + SampleCount(gateSamples);
            mPendingOffActive = true;
         }
      }
      if (accurate)
         flushOff(mSamplePos + (uint64_t)numFrames);

      mSamplePos += (uint64_t)numFrames;
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }

   // Main thread only.
   void PushParams(const NoteSequencerNode& n)
   {
      mSteps.store(n.steps, std::memory_order_relaxed);
      mRateMode.store(n.rateMode, std::memory_order_relaxed);
      mRateBeats.store(n.rateBeats, std::memory_order_relaxed);
      mRateSeconds.store(n.rateSeconds, std::memory_order_relaxed);
      mGatePercent.store(n.gatePercent, std::memory_order_relaxed);
      mUseGlobalScale.store(n.useGlobalScale, std::memory_order_relaxed);
      mStepTiming.store(n.stepTiming, std::memory_order_relaxed);
      for (int i = 0; i < NoteSequencerNode::kMaxSteps; i++)
      {
         mNote[i].store(n.stepNote[i], std::memory_order_relaxed);
         mVelocity[i].store(n.stepVelocity[i], std::memory_order_relaxed);
         mEnabled[i].store(n.stepEnabled[i], std::memory_order_relaxed);
      }
   }

   int CurrentStep() const { return mCurrentStepReadout.load(std::memory_order_relaxed); }
   void RequestRestart() { mRestart.Request(); }
   bool RestartArmed() const { return mRestart.Armed(); }

private:
   NoteEventQueue mOutbox;
   double mSampleRate = 48000.0;
   uint64_t mSamplePos = 0;

   StepClock mClock;
   RestartLatch mRestart;
   long long mStepOffset = 0; // audio thread: the step that plays step 1
   unsigned long long mEpoch = 0;
   int mCurrentOutNote = -1;
   int mCurrentOutVoiceId = 0;
   bool mPendingOffActive = false;
   uint64_t mPendingOffSample = 0;

   std::atomic<int> mSteps { 8 };
   std::atomic<int> mRateMode { 0 };
   std::atomic<float> mRateBeats { 0.25f };
   std::atomic<float> mRateSeconds { 0.2f };
   std::atomic<float> mGatePercent { 70.0f };
   std::atomic<bool> mUseGlobalScale { false };
   std::atomic<int> mStepTiming { 1 };
   std::atomic<int> mNote[NoteSequencerNode::kMaxSteps] = {};
   std::atomic<float> mVelocity[NoteSequencerNode::kMaxSteps] = {};
   std::atomic<bool> mEnabled[NoteSequencerNode::kMaxSteps] = {};
   std::atomic<int> mCurrentStepReadout { -1 };
};

NoteSequencerNode::NoteSequencerNode()
{
   for (int i = 0; i < kMaxSteps; i++)
   {
      stepNote[i] = 60;
      stepVelocity[i] = 0.8f;
      stepEnabled[i] = true;
   }
}
NoteSequencerNode::~NoteSequencerNode() = default;

void NoteSequencerNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteSequencerNode>();
   mAudioNode->PushParams(*this);
}

void NoteSequencerNode::VisitParams(ParamVisitor& v)
{
   v.Int("steps", steps);
   v.Int("rateMode", rateMode);
   v.Float("rateBeats", rateBeats);
   v.Float("rateSeconds", rateSeconds);
   v.Float("gatePercent", gatePercent);
   v.Bool("useGlobalScale", useGlobalScale);
   for (int i = 0; i < kMaxSteps; i++)
   {
      char key[16];
      snprintf(key, sizeof(key), "note%d", i);
      v.Int(key, stepNote[i]);
      snprintf(key, sizeof(key), "vel%d", i);
      v.Float(key, stepVelocity[i]);
      snprintf(key, sizeof(key), "en%d", i);
      v.Bool(key, stepEnabled[i]);
   }
   v.Int("stepTiming", stepTiming); // not a control: 0 = block-start step timing (saved before the fix)
}

AudioNode* NoteSequencerNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteSequencerNode>();
   return mAudioNode.get();
}

void NoteSequencerNode::SetRestartLevel(bool level)
{
   const bool rising = RestartRisingEdge(level, mRestartLevel, mRestartLevelStamp);
   if (rising)
      RequestRestart();
}

void NoteSequencerNode::RequestRestart()
{
   mRestartPresses++;
   GetAudioNode();
   mAudioNode->RequestRestart();
}

bool NoteSequencerNode::RestartArmed() const
{
   return mAudioNode && mAudioNode->RestartArmed();
}

int NoteSequencerNode::CurrentStep() const
{
   return mAudioNode ? mAudioNode->CurrentStep() : -1;
}

// ------------------------------------------------------- Random Note Generator
class AudioRandomNoteGeneratorNode : public AudioNode
{
public:
   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate;
      mSamplePos = 0;
      mClock.Reset();
      mCurrentOutNote = -1;
      mCurrentOutVoiceId = 0;
      mPendingOffActive = false;
      mSwingOnActive = false;
      mPrevNote = -1;
      mMelody = NoteTheory::MelodyState();
      mRng = DspMath::WhiteNoise(); // same seed every (re)start: an offline pass must not inherit live blocks' draws
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      const int numFrames = output.numFrames;
      const int rangeLow = mRangeLow.load(std::memory_order_relaxed);
      const int rangeHigh = std::max(rangeLow, mRangeHigh.load(std::memory_order_relaxed));
      const bool useGlobal = mUseGlobalScale.load(std::memory_order_relaxed);
      const int scale = useGlobal ? Transport::Instance().Scale() : mScale.load(std::memory_order_relaxed);
      const int root = useGlobal ? Transport::Instance().Key() : mRoot.load(std::memory_order_relaxed);
      const int rateMode = mRateMode.load(std::memory_order_relaxed);
      const float rateBeatsP = std::max(0.015625f, mRateBeats.load(std::memory_order_relaxed));
      const float rateSecondsP = std::max(0.01f, mRateSeconds.load(std::memory_order_relaxed));
      const int maxStep = std::max(1, mMaxStep.load(std::memory_order_relaxed));
      const float groove = std::clamp(mGroove.load(std::memory_order_relaxed), 0.0f, 1.0f);
      const double bpm = (double)Transport::Instance().BlockTempo();
      const double rateBeats = std::max(0.001, rateMode == 1 ? (double)rateSecondsP * bpm / 60.0 : (double)rateBeatsP);

      // A swung note-on that lands after its step's frame (a later block, or
      // later in this one), then a gate-off that is due.
      auto flush = [&](uint64_t before)
      {
         if (mSwingOnActive && mSwingOnSample < before)
         {
            NoteEvent on;
            on.note = mSwingOnNote;
            on.velocity = mSwingOnVelocity;
            on.isNoteOn = true;
            on.frameOffset = (mSwingOnSample > mSamplePos) ? (int)(mSwingOnSample - mSamplePos) : 0;
            on.source = this;
            on.voiceId = mCurrentOutVoiceId;
            mOutbox.Push(on);
            mSwingOnActive = false;
         }
         if (mPendingOffActive && mPendingOffSample < before)
         {
            NoteEvent off;
            off.note = mCurrentOutNote;
            off.velocity = 0.0f;
            off.isNoteOn = false;
            const int offset = (mPendingOffSample > mSamplePos) ? (int)(mPendingOffSample - mSamplePos) : 0;
            off.frameOffset = std::clamp(offset, 0, numFrames - 1);
            off.source = this;
            off.voiceId = mCurrentOutVoiceId;
            mOutbox.Push(off);
            mPendingOffActive = false;
            mCurrentOutNote = -1;
         }
      };

      const bool accurate = mStepTiming.load(std::memory_order_relaxed) != 0;
      if (!accurate)
         flush(mSamplePos + (uint64_t)numFrames);
      StepTick ticks[StepClock::kMaxTicks];
      const int nTicks = mClock.Ticks(rateBeats, bpm, mSampleRate, numFrames, accurate, ticks);
      for (int t = 0; t < nTicks; t++)
      {
         const long long step = ticks[t].step;
         const int frame = ticks[t].frame;
         flush(mSamplePos + (uint64_t)frame + 1);

         // Constrained melodic walk (proximity, gap fill, tonal stability, centre pull, phrase
         // cadence) over the in-scale notes of the range - see NoteTheory::PickMelodyNote.
         int scaleNotes[NoteTheory::kMaxScaleNotes];
         const int nScaleNotes = NoteTheory::CollectScaleNotes(root, scale, rangeLow, rangeHigh, scaleNotes,
                                                               NoteTheory::kMaxScaleNotes);
         const double stepBeatPos = (double)step * rateBeats;
         const float metric = NoteTheory::MetricStrength(stepBeatPos, Transport::Instance().BeatsPerBar());
         const float u01 = mRng.Next() * 0.5f + 0.5f;
         int note = NoteTheory::PickMelodyNote(mMelody, scaleNotes, nScaleNotes, root, maxStep, metric, u01);
         if (note < 0)
            note = MusicTime::SnapToScaleInRange((rangeLow + rangeHigh) / 2, root, scale, rangeLow, rangeHigh);
         if (mFollowChords.load(std::memory_order_relaxed))
         {
            note = SongChords::Follow(note, stepBeatPos, rangeLow, rangeHigh);
            mMelody.prevNote = note; // the walk carries on from what was played
         }
         mPrevNote = note;
         mLastNoteReadout.store(note, std::memory_order_relaxed);

         if (mCurrentOutNote >= 0)
         {
            NoteEvent off;
            off.note = mCurrentOutNote;
            off.velocity = 0.0f;
            off.isNoteOn = false;
            off.frameOffset = frame;
            off.source = this;
            off.voiceId = mCurrentOutVoiceId;
            mOutbox.Push(off);
            mPendingOffActive = false;
         }

         // Swing: every odd-numbered step is delayed by groove * 0.5 * rateBeats
         // (standard MPC-style swing). groove == 0 => swingSamples == 0 => bit-
         // identical to the pre-groove behaviour. groove is clamped to 1.0 and
         // the scale factor is 0.5 * rateBeats, so a swung note-on can never
         // reach (let alone cross) the next step's boundary at rateBeats.
         const double samplesPerBeat = mSampleRate * 60.0 / std::max(1.0, bpm);
         const double stepSamples = rateBeats * samplesPerBeat;
         const bool isOddStep = (step & 1) != 0;
         const double swingSamplesD = isOddStep ? (double)groove * 0.5 * rateBeats * samplesPerBeat : 0.0;
         assert(swingSamplesD < stepSamples); // never allowed to cross the next step boundary
         // stepTiming 1: the swung note-on waits as pending state and goes out
         // on its own sample, in time order with the gate-offs. stepTiming 0
         // (patches saved before the step-timing fix) found the boundary at
         // frame 0, so the delay was the note-on's frameOffset in this block;
         // swingMode 0 (saved before the swing fix) caps it to this block,
         // 1 defers it to its sample.
         const bool deferSwing = accurate ? swingSamplesD > 0.0
                                          : mSwingMode.load(std::memory_order_relaxed) != 0 && swingSamplesD >= (double)numFrames;
         const int swingFrame = accurate ? frame : std::clamp((int)std::lround(swingSamplesD), 0, numFrames - 1);

         NoteEvent on;
         on.note = note;
         // Accent the bar line and the beat, keep a little random spread on top.
         on.velocity = std::clamp(0.55f + 0.25f * metric + (mRng.Next() * 0.5f + 0.5f) * 0.15f, 0.05f, 1.0f);
         on.isNoteOn = true;
         on.frameOffset = swingFrame;
         on.source = this;
         on.voiceId = NextVoiceId();
         if (deferSwing)
         {
            mSwingOnActive = true;
            mSwingOnSample = mSamplePos + (uint64_t)frame + SampleCount(std::round(swingSamplesD));
            mSwingOnNote = on.note;
            mSwingOnVelocity = on.velocity;
         }
         else
            mOutbox.Push(on);
         mCurrentOutNote = note;
         mCurrentOutVoiceId = on.voiceId;

         // The note-off must swing with its note-on, or a swung note either
         // overlaps the next step's note-on or overshoots past it. Gate it at
         // 70% of whatever time remains *after* the swung onset, not 70% of
         // the full step - that keeps the off strictly before the next
         // boundary for any groove in [0, 1].
         const double availableSamples = stepSamples - swingSamplesD;
         mPendingOffSample = mSamplePos + (uint64_t)frame + SampleCount(std::round(swingSamplesD)) + SampleCount(availableSamples * 0.7);
         mPendingOffActive = true;
      }
      if (accurate)
         flush(mSamplePos + (uint64_t)numFrames);

      mSamplePos += (uint64_t)numFrames;
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }

   // Main thread only.
   void PushParams(const RandomNoteGeneratorNode& n)
   {
      mRangeLow.store(n.rangeLow, std::memory_order_relaxed);
      mRangeHigh.store(n.rangeHigh, std::memory_order_relaxed);
      mScale.store(n.scale, std::memory_order_relaxed);
      mRoot.store(n.root, std::memory_order_relaxed);
      mRateMode.store(n.rateMode, std::memory_order_relaxed);
      mRateBeats.store(n.rateBeats, std::memory_order_relaxed);
      mRateSeconds.store(n.rateSeconds, std::memory_order_relaxed);
      mMaxStep.store(n.maxStep, std::memory_order_relaxed);
      mUseGlobalScale.store(n.useGlobalScale, std::memory_order_relaxed);
      mFollowChords.store(n.followChords, std::memory_order_relaxed);
      mGroove.store(n.groove, std::memory_order_relaxed);
      mSwingMode.store(n.swingMode, std::memory_order_relaxed);
      mStepTiming.store(n.stepTiming, std::memory_order_relaxed);
   }

   int LastNote() const { return mLastNoteReadout.load(std::memory_order_relaxed); }

private:
   std::atomic<bool> mFollowChords { false };
   NoteEventQueue mOutbox;
   double mSampleRate = 48000.0;
   uint64_t mSamplePos = 0;
   DspMath::WhiteNoise mRng;

   StepClock mClock;
   int mCurrentOutNote = -1;
   int mCurrentOutVoiceId = 0;
   int mPrevNote = -1;
   NoteTheory::MelodyState mMelody;
   bool mPendingOffActive = false;
   uint64_t mPendingOffSample = 0;
   bool mSwingOnActive = false;
   uint64_t mSwingOnSample = 0;
   int mSwingOnNote = 0;
   float mSwingOnVelocity = 0.0f;

   std::atomic<int> mSwingMode { 1 };
   std::atomic<int> mStepTiming { 1 };
   std::atomic<int> mRangeLow { 48 };
   std::atomic<int> mRangeHigh { 72 };
   std::atomic<int> mScale { 13 };
   std::atomic<int> mRoot { 0 };
   std::atomic<int> mRateMode { 0 };
   std::atomic<float> mRateBeats { 0.25f };
   std::atomic<float> mRateSeconds { 0.2f };
   std::atomic<int> mMaxStep { 4 };
   std::atomic<bool> mUseGlobalScale { true };
   std::atomic<float> mGroove { 0.0f };
   std::atomic<int> mLastNoteReadout { -1 };
};

RandomNoteGeneratorNode::RandomNoteGeneratorNode() = default;
RandomNoteGeneratorNode::~RandomNoteGeneratorNode() = default;

void RandomNoteGeneratorNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioRandomNoteGeneratorNode>();
   mAudioNode->PushParams(*this);
}

void RandomNoteGeneratorNode::VisitParams(ParamVisitor& v)
{
   v.Int("rangeLow", rangeLow);
   v.Int("rangeHigh", rangeHigh);
   v.Int("scale", scale);
   v.Int("root", root);
   v.Int("rateMode", rateMode);
   v.Float("rateBeats", rateBeats);
   v.Float("rateSeconds", rateSeconds);
   v.Int("maxStep", maxStep);
   v.Bool("useGlobalScale", useGlobalScale);
   v.Bool("followChords", followChords);
   v.Float("groove", groove); // appended after existing params - save-compat
   v.Int("swingMode", swingMode);
   v.Int("stepTiming", stepTiming); // not a control: 0 = block-start step timing (saved before the fix)
   SanitizeLoadedKey(root, scale);
   SanitizeLoadedRange(rangeLow, rangeHigh);
}

AudioNode* RandomNoteGeneratorNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioRandomNoteGeneratorNode>();
   return mAudioNode.get();
}

int RandomNoteGeneratorNode::LastNote() const
{
   return mAudioNode ? mAudioNode->LastNote() : -1;
}

// ----------------------------------------------------------------- Chorder
class AudioChorderNode : public AudioNode
{
public:
   static constexpr int kMaxPending = 128;
   static constexpr int kMaxChordNotes = 7; // 6 stacked tones + 1 upper harmonic

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate;
      mSamplePos = 0;
      mClock.Reset();
      mPrevDegree = 0;
      mPrevVoicingN = 0;
      mStrumDown = true;
      mPrevTickStep = LLONG_MIN;
      mHoldUntilStep = LLONG_MIN;
      mCurrentCell.store(-1, std::memory_order_relaxed);
      // A rebuild must not strand a sounding chord: every pending note-off whose
      // note-on already went out is sent now, then the queue is cleared.
      for (int i = 0; i < kMaxPending; i++)
      {
         const Pending& off = mPending[i];
         if (!off.active || off.isNoteOn)
            continue;
         bool onStillPending = false;
         for (int j = 0; j < kMaxPending; j++)
            onStillPending = onStillPending || (mPending[j].active && mPending[j].isNoteOn && mPending[j].voiceId == off.voiceId);
         if (onStillPending)
            continue;
         NoteEvent out;
         out.note = off.note;
         out.velocity = 0.0f;
         out.isNoteOn = false;
         out.frameOffset = 0;
         out.source = this;
         out.voiceId = off.voiceId;
         mOutbox.Push(out);
      }
      for (int i = 0; i < kMaxPending; i++)
         mPending[i].active = false;
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      const int numFrames = output.numFrames;
      const bool useGlobal = mUseGlobalScale.load(std::memory_order_relaxed);
      const int scale = useGlobal ? Transport::Instance().Scale() : mScale.load(std::memory_order_relaxed);
      const int root = useGlobal ? Transport::Instance().Key() : mRoot.load(std::memory_order_relaxed);
      const int chordSize = std::clamp(mChordSize.load(std::memory_order_relaxed), 2, 6);
      const float rateBeats = std::max(0.015625f, mRateBeats.load(std::memory_order_relaxed));
      const float strumMs = std::max(0.0f, mStrumMs.load(std::memory_order_relaxed));
      const float humanizeMs = std::max(0.0f, mHumanizeTimingMs.load(std::memory_order_relaxed));
      const float humanizeVel = std::max(0.0f, mHumanizeVelocity.load(std::memory_order_relaxed));
      const float upperHarmonics = std::clamp(mUpperHarmonics.load(std::memory_order_relaxed), 0.0f, 100.0f);
      const bool progression = mMode.load(std::memory_order_relaxed) == ChorderNode::kProgression;
      const int progSteps = std::clamp(mProgSteps.load(std::memory_order_relaxed), 1, (int)ChorderNode::kProgCells);
      int cellDegree[ChorderNode::kProgCells], cellType[ChorderNode::kProgCells];
      for (int c = 0; c < ChorderNode::kProgCells; c++)
      {
         cellDegree[c] = mProgDegree[c].load(std::memory_order_relaxed);
         cellType[c] = mProgType[c].load(std::memory_order_relaxed);
      }
      if (!progression)
         mCurrentCell.store(-1, std::memory_order_relaxed);

      const bool accurate = mStepTiming.load(std::memory_order_relaxed) != 0;
      StepTick ticks[StepClock::kMaxTicks];
      const int nTicks = mClock.Ticks((double)rateBeats, (double)Transport::Instance().BlockTempo(), mSampleRate, numFrames,
                                      accurate, ticks);
      for (int t = 0; t < nTicks; t++)
      {
         const int frame = ticks[t].frame;
         const long long step = ticks[t].step;
         const bool continuous = step == mPrevTickStep + 1;
         mPrevTickStep = step;

         const int degreeCount = std::max(1, MusicTime::ScaleTable(scale).count);
         int rootDegree = 0;
         int offsets[kMaxChordNotes];
         int toneCount = 0;
         long long lengthSteps = 1; // rate steps this chord lasts (a progression's held cells add to it)
         int songDegree = 0, songType = 0;
         if (mFollowChords.load(std::memory_order_relaxed) &&
             Transport::Instance().SongChordAt((double)step * (double)rateBeats, songDegree, songType))
         {
            mCurrentCell.store(-1, std::memory_order_relaxed);
            rootDegree = songDegree;
            toneCount = NoteTheory::ChordTypeOffsets(songType, chordSize, offsets);
         }
         else if (progression)
         {
            const int cell = (int)(((step % progSteps) + progSteps) % progSteps);
            mCurrentCell.store(cell, std::memory_order_relaxed);
            // A held cell sounds the chord before it: nothing new while that chord still rings,
            // but a jump into the hold (seek, loop wrap, start) plays it for what is left.
            if (cellDegree[cell] < 0 && continuous && step < mHoldUntilStep)
               continue;
            int from = cell;
            for (int back = 0; back < progSteps && cellDegree[from] < 0; back++)
               from = (from + progSteps - 1) % progSteps;
            if (cellDegree[from] < 0)
               continue; // every cell holds: nothing to play
            while (lengthSteps < progSteps && cellDegree[(cell + lengthSteps) % progSteps] < 0)
               lengthSteps++;
            mHoldUntilStep = step + lengthSteps;
            rootDegree = std::clamp(cellDegree[from], 0, 11);
            toneCount = NoteTheory::ChordTypeOffsets(cellType[from], chordSize, offsets);
         }
         else
         {
            // Root by functional-harmony transition (I->IV/V, V->I ...), not a uniform draw.
            rootDegree = NoteTheory::NextChordDegree(mPrevDegree, degreeCount, mRng.Next() * 0.5f + 0.5f);
            toneCount = NoteTheory::ChordTypeOffsets(NoteTheory::kChordAuto, chordSize, offsets);
         }
         mPrevDegree = rootDegree;
         const double bpm = (double)Transport::Instance().BlockTempo();
         const double samplesPerBeat = mSampleRate * 60.0 / std::max(1.0, bpm);
         const double strumSamples = strumMs * 0.001 * mSampleRate;
         // Held, then a clean release before the next chord.
         const double gateSamples = ((double)lengthSteps - 0.15) * (double)rateBeats * samplesPerBeat;

         // Voice-led: the inversion and octave nearest the previous chord, so the top line moves
         // by step instead of jumping to a new root position every time.
         int notes[kMaxChordNotes];
         int n = NoteTheory::VoiceDegrees(offsets, toneCount, rootDegree, root, scale, mPrevVoicing, mPrevVoicingN, notes);
         for (int i = 0; i < n; i++)
            mPrevVoicing[i] = notes[i];
         mPrevVoicingN = n;
         if (n < kMaxChordNotes && (mRng.Next() * 0.5f + 0.5f) * 100.0f < upperHarmonics)
         {
            // Double a chord tone an octave above the top note's reach, never a duplicate pitch.
            const int pick = notes[(int)((mRng.Next() * 0.5f + 0.5f) * (float)n) % std::max(1, n)] + 12;
            bool dup = pick > 127;
            for (int i = 0; i < n; i++)
               dup = dup || notes[i] == pick;
            if (!dup)
               notes[n++] = pick;
         }
         // Insertion sort: n <= kMaxChordNotes, and std::sort trips gcc -Warray-bounds here.
         for (int i = 1; i < n; i++)
            for (int j = i; j > 0 && notes[j - 1] > notes[j]; j--)
               std::swap(notes[j - 1], notes[j]);
         mLastChordSizeReadout.store(n, std::memory_order_relaxed);

         // Alternate down- and up-strums, like a hand on a guitar or keys.
         const bool down = mStrumDown;
         mStrumDown = !mStrumDown;

         for (int i = 0; i < n; i++)
         {
            const double jitter = humanizeMs > 0.0f ? (double)(mRng.Next() * humanizeMs * 0.001 * mSampleRate) : 0.0;
            const int order = down ? i : n - 1 - i;
            const uint64_t onset = mSamplePos + (uint64_t)frame + (uint64_t)std::max(0.0, (double)order * strumSamples + jitter);
            float vel = (i == n - 1) ? 0.8f : 0.72f; // the top voice sings slightly
            if (humanizeVel > 0.0f)
               vel = std::clamp(vel + mRng.Next() * (humanizeVel / 100.0f) * 0.5f, 0.05f, 1.0f);

            // Both slots or neither: a note-on without its note-off would hang.
            Pending* on = FreeSlot();
            if (!on)
               continue;
            on->active = true; // reserve it so FreeSlot() hands out a different one
            Pending* off = FreeSlot();
            if (!off)
            {
               on->active = false;
               continue;
            }
            const int noteVoiceId = NextVoiceId();
            on->note = notes[i];
            on->velocity = vel;
            on->isNoteOn = true;
            on->voiceId = noteVoiceId;
            on->targetSample = onset;
            off->active = true;
            off->note = notes[i];
            off->velocity = 0.0f;
            off->isNoteOn = false;
            off->voiceId = noteVoiceId;
            off->targetSample = onset + SampleCount(gateSamples);
         }
      }

      for (int i = 0; i < kMaxPending; i++)
      {
         Pending& p = mPending[i];
         if (!p.active)
            continue;
         if (p.targetSample >= mSamplePos && p.targetSample < mSamplePos + (uint64_t)numFrames)
         {
            NoteEvent out;
            out.note = p.note;
            out.velocity = p.velocity;
            out.isNoteOn = p.isNoteOn;
            out.frameOffset = (int)(p.targetSample - mSamplePos);
            out.source = this;
            out.voiceId = p.voiceId;
            mOutbox.Push(out);
            p.active = false;
         }
      }

      mSamplePos += (uint64_t)numFrames;
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }

   // Main thread only.
   void PushParams(const ChorderNode& n)
   {
      mScale.store(n.scale, std::memory_order_relaxed);
      mRoot.store(n.root, std::memory_order_relaxed);
      mChordSize.store(n.chordSize, std::memory_order_relaxed);
      mRateBeats.store(n.rateBeats, std::memory_order_relaxed);
      mStrumMs.store(n.strumMs, std::memory_order_relaxed);
      mHumanizeTimingMs.store(n.humanizeTimingMs, std::memory_order_relaxed);
      mHumanizeVelocity.store(n.humanizeVelocity, std::memory_order_relaxed);
      mUpperHarmonics.store(n.upperHarmonics, std::memory_order_relaxed);
      mUseGlobalScale.store(n.useGlobalScale, std::memory_order_relaxed);
      mFollowChords.store(n.followChords, std::memory_order_relaxed);
      mStepTiming.store(n.stepTiming, std::memory_order_relaxed);
      mMode.store(n.mode, std::memory_order_relaxed);
      mProgSteps.store(n.progSteps, std::memory_order_relaxed);
      for (int c = 0; c < ChorderNode::kProgCells; c++)
      {
         mProgDegree[c].store(n.progDegree[c], std::memory_order_relaxed);
         mProgType[c].store(n.progType[c], std::memory_order_relaxed);
      }
   }

   int LastChordSize() const { return mLastChordSizeReadout.load(std::memory_order_relaxed); }
   int CurrentCell() const { return mCurrentCell.load(std::memory_order_relaxed); }

private:
   std::atomic<bool> mFollowChords { false };
   struct Pending
   {
      bool active = false;
      int note = 0;
      float velocity = 0.0f;
      bool isNoteOn = false;
      int voiceId = 0;
      uint64_t targetSample = 0;
   };

   Pending* FreeSlot()
   {
      for (int i = 0; i < kMaxPending; i++)
         if (!mPending[i].active)
            return &mPending[i];
      return nullptr;
   }

   NoteEventQueue mOutbox;
   double mSampleRate = 48000.0;
   uint64_t mSamplePos = 0;
   DspMath::WhiteNoise mRng;
   StepClock mClock;
   Pending mPending[kMaxPending];
   int mPrevDegree = 0;
   int mPrevVoicing[NoteTheory::kMaxVoicing] = {};
   int mPrevVoicingN = 0;
   bool mStrumDown = true;
   long long mPrevTickStep = LLONG_MIN;
   long long mHoldUntilStep = LLONG_MIN; // first step after the progression chord now sounding

   std::atomic<int> mMode { ChorderNode::kRandom };
   std::atomic<int> mProgSteps { 4 };
   std::atomic<int> mProgDegree[ChorderNode::kProgCells] = {};
   std::atomic<int> mProgType[ChorderNode::kProgCells] = {};
   std::atomic<int> mCurrentCell { -1 };
   std::atomic<int> mScale { 0 };
   std::atomic<int> mRoot { 0 };
   std::atomic<int> mChordSize { 3 };
   std::atomic<float> mRateBeats { 1.0f };
   std::atomic<float> mStrumMs { 15.0f };
   std::atomic<float> mHumanizeTimingMs { 10.0f };
   std::atomic<float> mHumanizeVelocity { 15.0f };
   std::atomic<float> mUpperHarmonics { 20.0f };
   std::atomic<bool> mUseGlobalScale { true };
   std::atomic<int> mStepTiming { 1 };
   std::atomic<int> mLastChordSizeReadout { 0 };
};

ChorderNode::ChorderNode() = default;
ChorderNode::~ChorderNode() = default;

void ChorderNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioChorderNode>();
   mAudioNode->PushParams(*this);
}

void ChorderNode::VisitParams(ParamVisitor& v)
{
   v.Int("scale", scale);
   v.Int("root", root);
   v.Int("chordSize", chordSize);
   v.Float("rateBeats", rateBeats);
   v.Float("strumMs", strumMs);
   v.Float("humanizeTimingMs", humanizeTimingMs);
   v.Float("humanizeVelocity", humanizeVelocity);
   v.Float("upperHarmonics", upperHarmonics);
   v.Bool("useGlobalScale", useGlobalScale);
   v.Bool("followChords", followChords);
   v.Int("stepTiming", stepTiming); // not a control: 0 = block-start step timing (saved before the fix)
   v.Int("mode", mode);
   v.Int("progSteps", progSteps);
   for (int c = 0; c < kProgCells; c++)
   {
      v.Int(("progDeg" + std::to_string(c)).c_str(), progDegree[c]);
      v.Int(("progType" + std::to_string(c)).c_str(), progType[c]);
   }
   SanitizeLoadedKey(root, scale);
   chordSize = std::clamp(chordSize, 2, 6);
   // Not clamped: patches saved before progression mode can hold other numbers here, and they played the walk.
   if (mode != kProgression)
      mode = kRandom;
   progSteps = std::clamp(progSteps, 1, kProgCells);
   for (int c = 0; c < kProgCells; c++)
   {
      progDegree[c] = std::clamp(progDegree[c], -1, 11);
      progType[c] = std::clamp(progType[c], 0, NoteTheory::kNumChordTypes - 1);
   }
}

void ChorderNode::ApplyProgression(int index)
{
   int count = 0;
   const NoteTheory::Progression* list = NoteTheory::Progressions(count);
   if (index < 0 || index >= count)
      return;
   const NoteTheory::Progression& p = list[index];
   progSteps = std::clamp(p.steps, 1, kProgCells);
   for (int c = 0; c < kProgCells; c++)
   {
      progDegree[c] = c < p.steps ? p.degrees[c] : 0;
      progType[c] = c < p.steps ? p.types[c] : 0;
   }
   rateBeats = (float)MusicTime::BeatsFor(MusicTime::k1Bar);
   mode = kProgression;
}

int ChorderNode::MatchingProgression() const
{
   int count = 0;
   const NoteTheory::Progression* list = NoteTheory::Progressions(count);
   for (int i = 0; i < count; i++)
   {
      bool same = list[i].steps == progSteps;
      for (int c = 0; same && c < progSteps; c++)
         same = list[i].degrees[c] == progDegree[c] && list[i].types[c] == progType[c];
      if (same)
         return i;
   }
   return -1;
}

int ChorderNode::CurrentProgCell() const
{
   return mAudioNode ? mAudioNode->CurrentCell() : -1;
}

AudioNode* ChorderNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioChorderNode>();
   return mAudioNode.get();
}

int ChorderNode::LastChordSize() const
{
   return mAudioNode ? mAudioNode->LastChordSize() : 0;
}

// -------------------------------------------------------------- Note Stack
class AudioNoteStackNode : public AudioNode
{
public:
   static constexpr int kVoices = NoteStackNode::kVoices;

   void PrepareToPlay(double /*sampleRate*/, int /*maxBlockSize*/) override
   {
      mVoiceState.Clear();
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& /*output*/) override
   {
      int semis[kVoices];
      bool ens[kVoices];
      for (int i = 0; i < kVoices; i++)
      {
         semis[i] = mSemitones[i].load(std::memory_order_relaxed);
         ens[i] = mEnabled[i].load(std::memory_order_relaxed);
      }

      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;

      for (int i = 0; i < n; i++)
      {
         const NoteEvent& in = evts[i];

         if (in.bendUpdate)
         {
            // Not a note-on/off - a live pitch-bend update for an already-
            // sounding voice. Forward it to the dry copy and to every voice
            // this input note is currently driving, matched by the voiceId
            // captured at note-on; never touch mVoiceState here.
            NoteEvent dry = in;
            dry.source = this;
            mOutbox.Push(dry);

            StackVoice* sv = mVoiceState.Find(in.voiceId);
            if (sv != nullptr)
            {
               for (int k = 0; k < sv->extraCount; k++)
               {
                  NoteEvent out;
                  out.note = sv->extraNote[k];
                  out.velocity = in.velocity;
                  out.isNoteOn = false;
                  out.bendUpdate = true;
                  out.bendSemitones = in.bendSemitones;
                  out.frameOffset = in.frameOffset;
                  out.source = this;
                  out.voiceId = sv->extraVoiceId[k];
                  mOutbox.Push(out);
               }
            }
            continue;
         }

         if (in.note < 0 || in.note > 127)
            continue;

         if (in.isNoteOn)
         {
            // Dry note: always passes through unchanged, on its own voiceId.
            NoteEvent dry = in;
            dry.source = this;
            mOutbox.Push(dry);

            // Capture the enabled set now; the note-off replays exactly
            // these pitches/voiceIds regardless of what the knobs do later.
            StackVoice& sv = mVoiceState.GetOrInsert(in.voiceId);
            sv.extraCount = 0;

            int seen[kVoices + 1];
            int seenCount = 0;
            seen[seenCount++] = in.note; // dedupe against the dry pitch too

            for (int v = 0; v < kVoices; v++)
            {
               if (!ens[v])
                  continue;
               int target = in.note + semis[v];
               if (mUseGlobalScale.load(std::memory_order_relaxed))
                  target = MusicTime::SnapToScale(target, Transport::Instance().Key(), Transport::Instance().Scale(), MusicTime::kSnapNearest);
               if (target < 0 || target > 127)
                  continue; // out of range - dropped, not folded

               bool dup = false;
               for (int s = 0; s < seenCount; s++)
               {
                  if (seen[s] == target)
                  {
                     dup = true;
                     break;
                  }
               }
               if (dup)
                  continue;
               seen[seenCount++] = target;

               const int newVoiceId = NextVoiceId();
               NoteEvent out;
               out.note = target;
               out.velocity = in.velocity;
               out.isNoteOn = true;
               out.frameOffset = in.frameOffset;
               out.bendSemitones = in.bendSemitones;
               out.source = this;
               out.voiceId = newVoiceId;
               mOutbox.Push(out);

               sv.extraNote[sv.extraCount] = (int8_t)target;
               sv.extraVoiceId[sv.extraCount] = newVoiceId;
               sv.extraCount++;
            }

            mLastStackSize.store(1 + sv.extraCount, std::memory_order_relaxed);
         }
         else
         {
            // Dry note-off: same passthrough shape as the note-on.
            NoteEvent dry = in;
            dry.source = this;
            mOutbox.Push(dry);

            StackVoice* sv = mVoiceState.Find(in.voiceId);
            if (sv != nullptr)
            {
               for (int k = 0; k < sv->extraCount; k++)
               {
                  NoteEvent out;
                  out.note = sv->extraNote[k];
                  out.velocity = in.velocity;
                  out.isNoteOn = false;
                  out.frameOffset = in.frameOffset;
                  out.source = this;
                  out.voiceId = sv->extraVoiceId[k];
                  mOutbox.Push(out);
               }
               mVoiceState.Erase(in.voiceId);
            }
         }
      }
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   // Main thread only.
   void PushParams(const NoteStackNode& n)
   {
      for (int i = 0; i < kVoices; i++)
      {
         mSemitones[i].store(n.semitones[i], std::memory_order_relaxed);
         mEnabled[i].store(n.enabled[i], std::memory_order_relaxed);
      }
      mUseGlobalScale.store(n.useGlobalScale, std::memory_order_relaxed);
   }

   int LastStackSize() const { return mLastStackSize.load(std::memory_order_relaxed); }

private:
   struct StackVoice
   {
      int8_t extraCount = 0;
      int8_t extraNote[kVoices] = { -1, -1, -1, -1, -1, -1, -1, -1 };
      int extraVoiceId[kVoices] = { 0, 0, 0, 0, 0, 0, 0, 0 };
   };

   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   VoiceIdMap<StackVoice, 128> mVoiceState;

   std::atomic<int> mSemitones[kVoices] = {};
   std::atomic<bool> mEnabled[kVoices] = {};
   std::atomic<bool> mUseGlobalScale { false };
   std::atomic<int> mLastStackSize { 0 };
};

NoteStackNode::NoteStackNode() = default;
NoteStackNode::~NoteStackNode() = default;

void NoteStackNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteStackNode>();
   mAudioNode->PushParams(*this);
}

void NoteStackNode::VisitParams(ParamVisitor& v)
{
   char key[24];
   for (int i = 0; i < kVoices; i++)
   {
      snprintf(key, sizeof(key), "semi%d", i);
      v.Int(key, semitones[i]);
      snprintf(key, sizeof(key), "enabled%d", i);
      v.Bool(key, enabled[i]);
   }
   v.Bool("useGlobalScale", useGlobalScale);
}

AudioNode* NoteStackNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteStackNode>();
   return mAudioNode.get();
}

int NoteStackNode::LastStackSize() const
{
   return mAudioNode ? mAudioNode->LastStackSize() : 0;
}

// ---------------------------------------------------------------- Note Strum
class AudioStrumNode : public AudioNode
{
public:
   struct DelayedEvent
   {
      NoteEvent evt;
      int64_t targetSample = 0;
   };

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
      mCurrentSample = 0;
      mDelayedCount = 0;
      mAppliedDelayPerVoice.Clear();
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      const int numFrames = output.numFrames;
      const double sampleRate = mSampleRate > 0.0 ? mSampleRate : 44100.0;
      const float strumMs = std::max(0.0f, mStrumMs.load(std::memory_order_relaxed));
      const double strumFrames = (double)strumMs * 0.001 * sampleRate;

      const int64_t blockStartSample = mCurrentSample;
      const int64_t blockEndSample = blockStartSample + numFrames;

      NoteEvent inEvents[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, inEvents, 64) : 0;

      NoteEvent noteOns[64];
      int numNoteOns = 0;
      NoteEvent others[64];
      int numOthers = 0;

      for (int i = 0; i < n; i++)
      {
         if (inEvents[i].isNoteOn)
         {
            if (numNoteOns < 64)
               noteOns[numNoteOns++] = inEvents[i];
         }
         else
         {
            if (numOthers < 64)
               others[numOthers++] = inEvents[i];
         }
      }

      if (numNoteOns > 0)
         mLastStrumCount.store(numNoteOns, std::memory_order_relaxed);

      std::sort(noteOns, noteOns + numNoteOns, [](const NoteEvent& a, const NoteEvent& b) {
         return a.note < b.note;
      });

      for (int i = 0; i < numNoteOns; i++)
      {
         const int64_t delayOffset = (int64_t)std::round((double)i * strumFrames);
         mAppliedDelayPerVoice.GetOrInsert(noteOns[i].voiceId) = delayOffset;

         const int64_t targetSample = blockStartSample + noteOns[i].frameOffset + delayOffset;
         if (targetSample < blockEndSample)
         {
            NoteEvent out = noteOns[i];
            out.frameOffset = (int)std::clamp(targetSample - blockStartSample, (int64_t)0, (int64_t)(numFrames - 1));
            out.source = this;
            mOutbox.Push(out);
         }
         else
         {
            if (mDelayedCount < kMaxDelayed)
            {
               mDelayed[mDelayedCount++] = { noteOns[i], targetSample };
            }
         }
      }

      for (int i = 0; i < numOthers; i++)
      {
         int64_t delayOffset = 0;
         if (int64_t* d = mAppliedDelayPerVoice.Find(others[i].voiceId))
         {
            delayOffset = *d;
            if (!others[i].bendUpdate)
               mAppliedDelayPerVoice.Erase(others[i].voiceId);
         }

         const int64_t targetSample = blockStartSample + others[i].frameOffset + delayOffset;
         if (targetSample < blockEndSample)
         {
            NoteEvent out = others[i];
            out.frameOffset = (int)std::clamp(targetSample - blockStartSample, (int64_t)0, (int64_t)(numFrames - 1));
            out.source = this;
            mOutbox.Push(out);
         }
         else
         {
            if (mDelayedCount < kMaxDelayed)
            {
               mDelayed[mDelayedCount++] = { others[i], targetSample };
            }
         }
      }

      int writeIdx = 0;
      for (int i = 0; i < mDelayedCount; i++)
      {
         if (mDelayed[i].targetSample < blockEndSample)
         {
            NoteEvent out = mDelayed[i].evt;
            out.frameOffset = (int)std::clamp(mDelayed[i].targetSample - blockStartSample, (int64_t)0, (int64_t)(numFrames - 1));
            out.source = this;
            mOutbox.Push(out);
         }
         else
         {
            mDelayed[writeIdx++] = mDelayed[i];
         }
      }
      mDelayedCount = writeIdx;

      mCurrentSample += numFrames;
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   void PushParams(const NoteStrumNode& n)
   {
      mStrumMs.store(n.strumMs, std::memory_order_relaxed);
   }

   int LastStrumCount() const { return mLastStrumCount.load(std::memory_order_relaxed); }

private:
   static constexpr int kMaxDelayed = 128;
   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;
   double mSampleRate = 44100.0;
   int64_t mCurrentSample = 0;

   DelayedEvent mDelayed[kMaxDelayed];
   int mDelayedCount = 0;
   VoiceIdMap<int64_t, 128> mAppliedDelayPerVoice;

   std::atomic<float> mStrumMs { 25.0f };
   std::atomic<int> mLastStrumCount { 0 };
};

NoteStrumNode::NoteStrumNode() = default;
NoteStrumNode::~NoteStrumNode() = default;

void NoteStrumNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioStrumNode>();
   mAudioNode->PushParams(*this);
}

void NoteStrumNode::VisitParams(ParamVisitor& v)
{
   v.Float("strumMs", strumMs);
}

AudioNode* NoteStrumNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioStrumNode>();
   return mAudioNode.get();
}

int NoteStrumNode::LastStrumCount() const
{
   return mAudioNode ? mAudioNode->LastStrumCount() : 0;
}

// -------------------------------------------------------------- Note Capturer
class AudioNoteCapturerNode : public AudioNode
{
public:
   using RecEvt = NoteCapturerNode::Event;
   using Take = NoteCapturerNode::Take;
   enum Command { kNone, kStartRecord, kStopRecord, kStartPlay, kStopPlay, kClear };

   void PrepareToPlay(double /*sampleRate*/, int /*maxBlockSize*/) override
   {
      // Touches neither the take nor whether it records or plays: both run on
      // the beat clock, and a new sample rate must not end a take. What was
      // sounding is forgotten - every consumer restarts here too.
      mSounding.Clear();
      mHeldBits[0].store(0, std::memory_order_relaxed);
      mHeldBits[1].store(0, std::memory_order_relaxed);
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& /*output*/) override
   {
      const bool loop = mLoop.load(std::memory_order_relaxed);
      const double beats = Transport::Instance().Beats();

      if (mIncoming.SwapIn())
         AdoptTake(*mIncoming.Active(), beats);

      int head = mCommandHead.load(std::memory_order_relaxed);
      while (head != mCommandTail.load(std::memory_order_acquire))
      {
         const PostedCommand c = mCommands[head];
         head = (head + 1) % kCommandSlots;
         mCommandHead.store(head, std::memory_order_release);
         RunCommand(c, beats);
      }

      NoteEvent evts[64];
      const int n = (mInbox != nullptr) ? mInbox->Pop(mNoteCursor, evts, 64) : 0;
      for (int i = 0; i < n; i++)
      {
         const NoteEvent& e = evts[i];
         // Live monitor: input always passes straight through.
         NoteEvent thru = e;
         thru.source = this;
         mOutbox.Push(thru);
         if (e.note >= 0 && e.note <= 127)
            SetKeyBit(mHeldBits, e.note, e.isNoteOn);

         const int count = mRecordedCount.load(std::memory_order_relaxed);
         if (mRecording && e.note >= 0 && e.note <= 127 && count < NoteCapturerNode::kMaxEvents)
         {
            mRecorded[count] = { e.note, e.velocity, e.isNoteOn, beats - mRecordStartBeat, e.voiceId };
            mRecordedCount.store(count + 1, std::memory_order_release);
            TakeChanged();
         }
      }

      if (mPlaying)
      {
         const int count = mRecordedCount.load(std::memory_order_relaxed);
         const double loopLen = std::max(0.03125, mRecordedLengthBeats);
         double playhead = beats - mPlayStartBeat;
         if (loop && (playhead < 0.0 || playhead >= 2.0 * loopLen))
         {
            // The song position jumped (a DAW's loop, a seek): carry on in phase from here.
            ForceOffAllSounding();
            StartPlayingAt(beats, mPlayStartBeat);
            playhead = beats - mPlayStartBeat;
         }
         if (playhead >= loopLen)
         {
            if (loop)
            {
               mPlayStartBeat += loopLen;
               mPlayIndex = 0;
               ForceOffAllSounding();
               playhead = beats - mPlayStartBeat;
            }
            else
            {
               SetPlaying(false);
               ForceOffAllSounding();
            }
         }

         if (mPlaying)
         {
            const bool useGlobalScale = mUseGlobalScale.load(std::memory_order_relaxed);
            while (mPlayIndex < count && mRecorded[mPlayIndex].beat <= playhead)
            {
               const RecEvt& r = mRecorded[mPlayIndex];
               NoteEvent out;
               out.velocity = r.velocity;
               out.isNoteOn = r.isNoteOn;
               out.frameOffset = 0;
               out.source = this;
               out.voiceId = r.voiceId;

               // Snap on note-on only; remember the snapped pitch so the
               // matching note-off releases the same pitch, even if the
               // transport key/scale changes mid-playback (otherwise the
               // note-off would target a different pitch than what's
               // actually sounding and leave a hung note).
               int note = r.note;
               if (r.isNoteOn)
               {
                  if (useGlobalScale)
                     note = MusicTime::SnapToScale(note, Transport::Instance().Key(), Transport::Instance().Scale(), MusicTime::kSnapNearest);
                  note = std::clamp(note, 0, 127);
               }
               else
               {
                  const int* sounding = mSounding.Find(r.voiceId);
                  if (sounding != nullptr)
                     note = *sounding;
               }
               out.note = note;
               mOutbox.Push(out);
               if (note >= 0 && note <= 127)
               {
                  if (r.isNoteOn)
                     mSounding.GetOrInsert(r.voiceId) = note;
                  else
                     mSounding.Erase(r.voiceId);
                  SetKeyBit(mHeldBits, note, r.isNoteOn);
               }
               mPlayIndex++;
            }
         }
         mPlayheadReadout.store((float)(playhead / loopLen), std::memory_order_relaxed);
      }

      mRecordingReadout.store(mRecording, std::memory_order_relaxed);
      mPlayingReadout.store(mPlaying, std::memory_order_relaxed);
      mRecordedLengthReadout.store((float)(mRecording ? (beats - mRecordStartBeat) : mRecordedLengthBeats),
                                   std::memory_order_relaxed);
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override { mInbox = inbox; mNoteCursor = cursor; }

   // Main thread only.
   void PushParams(const NoteCapturerNode& n)
   {
      mLoop.store(n.loop, std::memory_order_relaxed);
      mUseGlobalScale.store(n.useGlobalScale, std::memory_order_relaxed);
      mIncoming.DrainRetired();
   }
   void SendCommand(Command c, uint32_t takeId = 0)
   {
      const int tail = mCommandTail.load(std::memory_order_relaxed);
      const int next = (tail + 1) % kCommandSlots;
      if (next == mCommandHead.load(std::memory_order_acquire))
         return; // no audio thread has run for a whole ring of presses
      mCommands[tail] = { c, takeId };
      mCommandTail.store(next, std::memory_order_release);
   }
   void PushTake(const Take& take)
   {
      mPushedTakes++;
      auto* t = new IncomingTake();
      t->take = take;
      t->serial = mPushedTakes;
      mIncoming.Push(t);
   }
   // The last pushed take has reached the audio thread, so its own state is the newer one.
   bool TakeArrived() const { return mArrivedTake.load(std::memory_order_acquire) == mPushedTakes; }
   uint32_t TakeRevision() const { return mTakeRevision.load(std::memory_order_acquire); }
   // Copies the live take. The events below the count never change within a
   // take, so only a take that started over meanwhile makes it try again.
   uint32_t CopyTake(Take& out) const
   {
      uint32_t rev = 0;
      for (int attempt = 0; attempt < 8; attempt++)
      {
         rev = mTakeRevision.load(std::memory_order_acquire);
         const uint32_t id = mTakeId.load(std::memory_order_acquire);
         const int count = std::min(mRecordedCount.load(std::memory_order_acquire), NoteCapturerNode::kMaxEvents);
         out.events.assign(mRecorded.begin(), mRecorded.begin() + count);
         out.lengthBeats = mRecordingReadout.load(std::memory_order_relaxed)
                              ? std::max((double)mRecordedLengthReadout.load(std::memory_order_relaxed), count > 0 ? out.events.back().beat : 0.0)
                              : mLengthShared.load(std::memory_order_relaxed);
         out.playPhase = mPhaseShared.load(std::memory_order_relaxed);
         out.playing = mPlayingShared.load(std::memory_order_relaxed);
         out.id = id;
         if (mTakeId.load(std::memory_order_acquire) == id)
            break;
      }
      return rev;
   }

   bool IsRecording() const { return mRecordingReadout.load(std::memory_order_relaxed); }
   bool IsPlaying() const { return mPlayingReadout.load(std::memory_order_relaxed); }
   double RecordedLengthBeats() const { return (double)mRecordedLengthReadout.load(std::memory_order_relaxed); }
   int RecordedCount() const { return mRecordedCount.load(std::memory_order_acquire); }
   double Playhead01() const { return (double)mPlayheadReadout.load(std::memory_order_relaxed); }

private:
   struct PostedCommand
   {
      Command command = kNone;
      uint32_t takeId = 0;
   };
   struct IncomingTake
   {
      Take take;
      uint32_t serial = 0;
   };
   static constexpr int kCommandSlots = 16;

   void TakeChanged() { mTakeRevision.fetch_add(1, std::memory_order_acq_rel); }
   void SetPlaying(bool on)
   {
      mPlaying = on;
      mPlayingShared.store(on, std::memory_order_relaxed);
      TakeChanged();
   }
   // Plays the loop whose laps start at `anchor` (any lap), from where it is at `beats`. What already started in
   // this lap stays silent rather than sounding all at once.
   void StartPlayingAt(double beats, double anchor)
   {
      const double loopLen = std::max(0.03125, mRecordedLengthBeats);
      mPlayStartBeat = anchor + std::floor((beats - anchor) / loopLen) * loopLen;
      const double playhead = beats - mPlayStartBeat;
      const int count = mRecordedCount.load(std::memory_order_relaxed);
      mPlayIndex = 0;
      while (mPlayIndex < count && mRecorded[mPlayIndex].beat < playhead)
         mPlayIndex++;
   }
   // The id goes through 0 so that a copy being made on the main thread sees it move and starts over.
   void SwitchTake(uint32_t id, int count, const RecEvt* events = nullptr)
   {
      mTakeId.store(0, std::memory_order_release);
      mRecordedCount.store(0, std::memory_order_release);
      std::copy(events, events + count, mRecorded.begin());
      mRecordedCount.store(count, std::memory_order_release);
      mTakeId.store(id, std::memory_order_release);
   }
   void SetLength(double beats)
   {
      mRecordedLengthBeats = std::max(0.03125, beats);
      mLengthShared.store(mRecordedLengthBeats, std::memory_order_relaxed);
   }

   void RunCommand(const PostedCommand& c, double beats)
   {
      switch (c.command)
      {
      case kStartRecord:
         ForceOffAllSounding();
         SwitchTake(c.takeId, 0);
         mRecording = true;
         mRecordStartBeat = beats;
         SetPlaying(false);
         break;
      case kStopRecord:
         if (!mRecording)
            break;
         mRecording = false;
         SetLength(beats - mRecordStartBeat);
         TakeChanged();
         break;
      case kStartPlay:
         if (mRecordedCount.load(std::memory_order_relaxed) > 0)
         {
            if (mRecording)
            {
               mRecording = false;
               SetLength(beats - mRecordStartBeat);
            }
            mPlayStartBeat = beats;
            mPlayIndex = 0;
            const double loopLen = std::max(0.03125, mRecordedLengthBeats);
            mPhaseShared.store(beats - std::floor(beats / loopLen) * loopLen, std::memory_order_relaxed);
            SetPlaying(true);
         }
         break;
      case kStopPlay:
         SetPlaying(false);
         ForceOffAllSounding();
         break;
      case kClear:
         SwitchTake(0, 0);
         mRecording = false;
         SetLength(1.0);
         SetPlaying(false);
         ForceOffAllSounding();
         break;
      default:
         break;
      }
   }

   void AdoptTake(const IncomingTake& in, double beats)
   {
      ForceOffAllSounding();
      const int count = std::min((int)in.take.events.size(), NoteCapturerNode::kMaxEvents);
      SwitchTake(in.take.id, count, in.take.events.data());
      mRecording = false;
      SetLength(in.take.lengthBeats);
      mPhaseShared.store(in.take.playPhase, std::memory_order_relaxed);
      if (in.take.playing && count > 0)
         StartPlayingAt(beats, in.take.playPhase);
      SetPlaying(in.take.playing && count > 0);
      mRecordingReadout.store(false, std::memory_order_relaxed);
      mPlayingReadout.store(mPlaying, std::memory_order_relaxed);
      mRecordedLengthReadout.store((float)mRecordedLengthBeats, std::memory_order_relaxed);
      mArrivedTake.store(in.serial, std::memory_order_release);
   }

   void ForceOffAllSounding()
   {
      mSounding.ForEach([&](int voiceId, int& note) -> bool
      {
         NoteEvent off;
         off.note = note;
         off.velocity = 0.0f;
         off.isNoteOn = false;
         off.frameOffset = 0;
         off.source = this;
         off.voiceId = voiceId;
         mOutbox.Push(off);
         SetKeyBit(mHeldBits, note, false);
         return true; // erase - fully released
      });
   }

   NoteEventQueue mOutbox;
   NoteEventQueue* mInbox = nullptr;
   int mNoteCursor = -1;

   // Sized once here, so recording never allocates on the audio thread.
   std::vector<RecEvt> mRecorded = std::vector<RecEvt>((size_t)NoteCapturerNode::kMaxEvents);
   std::atomic<int> mRecordedCount { 0 };
   std::atomic<uint32_t> mTakeId { 0 };
   std::atomic<uint32_t> mTakeRevision { 0 };
   bool mRecording = false;
   bool mPlaying = false;
   double mRecordStartBeat = 0.0;
   double mRecordedLengthBeats = 1.0;
   double mPlayStartBeat = 0.0;
   int mPlayIndex = 0;
   VoiceIdMap<int, 128> mSounding; // voiceId -> note, for ones currently sounding during playback
   std::atomic<uint64_t> mHeldBits[2] { { 0 }, { 0 } };

   SampleSlotT<IncomingTake> mIncoming; // a take loaded or undone back, main thread to audio thread
   uint32_t mPushedTakes = 0;           // main thread only
   std::atomic<uint32_t> mArrivedTake { 0 };

   PostedCommand mCommands[kCommandSlots];
   std::atomic<int> mCommandHead { 0 }, mCommandTail { 0 };
   std::atomic<bool> mLoop { true };
   std::atomic<bool> mUseGlobalScale { false };
   std::atomic<bool> mRecordingReadout { false };
   std::atomic<bool> mPlayingReadout { false };
   std::atomic<bool> mPlayingShared { false };
   std::atomic<double> mLengthShared { 1.0 };
   std::atomic<double> mPhaseShared { 0.0 };
   std::atomic<float> mRecordedLengthReadout { 1.0f };
   std::atomic<float> mPlayheadReadout { 0.0f };

public:
   uint64_t HeldWord(int w) const { return mHeldBits[w].load(std::memory_order_relaxed); }
};

NoteCapturerNode::NoteCapturerNode() = default;
NoteCapturerNode::~NoteCapturerNode() = default;

void NoteCapturerNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   GetAudioNode();
   mAudioNode->PushParams(*this);
}

void NoteCapturerNode::VisitParams(ParamVisitor& v)
{
   v.Bool("loop", loop);
   v.Bool("useGlobalScale", useGlobalScale);

   SyncTake();
   if (mTakeTextStale)
   {
      mTakeText = EncodeTake(mTake);
      mTakeTextStale = false;
   }
   std::string text = mTakeText;
   v.Text("take", text);
   if (text == mTakeText)
      return;
   Take saved;
   if (!DecodeTake(text, saved))
      return;
   // A snapshot taken during this same take holds a part of it; the take here has all of it.
   if (saved.id != 0 && saved.id == mTake.id && saved.events.size() <= mTake.events.size())
      return;
   SetTake(std::move(saved));
}

// "v1 <id> <length> <plays> <phase>;note,velocity,on,beat,voice;..." with voices numbered from 0 in order of
// appearance, so the same take always reads the same. Empty: no take.
std::string NoteCapturerNode::EncodeTake(const Take& take)
{
   if (take.id == 0 && take.events.empty())
      return std::string();
   char buf[160];
   snprintf(buf, sizeof(buf), "v1 %08x %.12g %d %.12g", take.id, take.lengthBeats, take.playing ? 1 : 0, take.playPhase);
   std::string out = buf;
   out.reserve(out.size() + take.events.size() * 32);
   std::unordered_map<int, int> voices;
   for (const Event& e : take.events)
   {
      const int voice = voices.emplace(e.voiceId, (int)voices.size()).first->second;
      snprintf(buf, sizeof(buf), ";%d,%.9g,%d,%.12g,%d", e.note, (double)e.velocity, e.isNoteOn ? 1 : 0, e.beat, voice);
      out += buf;
   }
   return out;
}

bool NoteCapturerNode::DecodeTake(const std::string& text, Take& out)
{
   out = Take();
   if (text.empty())
      return true;
   unsigned int id = 0;
   int playing = 0;
   if (sscanf(text.c_str(), "v1 %x %lf %d %lf", &id, &out.lengthBeats, &playing, &out.playPhase) != 4)
      return false;
   if (!std::isfinite(out.lengthBeats) || !std::isfinite(out.playPhase))
      return false;
   out.lengthBeats = std::max(0.03125, out.lengthBeats);
   out.id = id;
   out.playing = playing != 0;
   double lastBeat = 0.0;
   // Read number by number: sscanf measures the whole rest of the text on every call, which a long take makes slow.
   const char* at = std::strchr(text.c_str(), ';');
   while (at != nullptr && *at == ';' && (int)out.events.size() < kMaxEvents)
   {
      double field[5] = {};
      int read = 0;
      at++;
      for (; read < 5; read++)
      {
         char* end = nullptr;
         field[read] = std::strtod(at, &end);
         if (end == at || !std::isfinite(field[read]))
            break;
         at = end;
         if (*at == ',')
            at++;
      }
      if (read < 5)
      {
         at = std::strchr(at, ';'); // a damaged event is left out, the rest is kept
         continue;
      }
      if (*at != ';')
         at = std::strchr(at, ';');
      if (field[0] < 0.0 || field[0] > 127.0 || std::fabs(field[4]) > 1e9)
         continue;
      Event e;
      e.note = (int)field[0];
      e.velocity = (float)field[1];
      e.isNoteOn = field[2] != 0.0;
      e.beat = lastBeat = std::max(lastBeat, field[3]); // the player walks them in order
      e.voiceId = (int)field[4];
      out.events.push_back(e);
   }
   return true;
}

void NoteCapturerNode::SyncTake()
{
   if (!mAudioNode || !mAudioNode->TakeArrived() || (mAudioNode->TakeRevision() == mTakeSeen && !mAudioNode->IsRecording()))
      return;
   mTakeSeen = mAudioNode->CopyTake(mTake);
   mTakeTextStale = true;
}

const NoteCapturerNode::Take& NoteCapturerNode::CurrentTake()
{
   SyncTake();
   return mTake;
}

void NoteCapturerNode::SetTake(Take take)
{
   // The ids must not meet those of notes sounding now, or a note-off here would end a note played elsewhere.
   std::unordered_map<int, int> fresh;
   for (Event& e : take.events)
   {
      auto it = fresh.find(e.voiceId);
      if (it == fresh.end())
         it = fresh.emplace(e.voiceId, NextVoiceId()).first;
      e.voiceId = it->second;
   }
   mTake = std::move(take);
   mTakeTextStale = true;
   GetAudioNode();
   mAudioNode->PushTake(mTake);
}

AudioNode* NoteCapturerNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioNoteCapturerNode>();
   return mAudioNode.get();
}

void NoteCapturerNode::StartRecording()
{
   GetAudioNode();
   static std::random_device sSeed;
   uint32_t id = 0;
   while (id == 0)
      id = (uint32_t)sSeed();
   mAudioNode->SendCommand(AudioNoteCapturerNode::kStartRecord, id);
}

void NoteCapturerNode::StopRecording()
{
   GetAudioNode();
   mAudioNode->SendCommand(AudioNoteCapturerNode::kStopRecord);
}

void NoteCapturerNode::StartPlayback()
{
   GetAudioNode();
   mAudioNode->SendCommand(AudioNoteCapturerNode::kStartPlay);
}

void NoteCapturerNode::StopPlayback()
{
   GetAudioNode();
   mAudioNode->SendCommand(AudioNoteCapturerNode::kStopPlay);
}

void NoteCapturerNode::ClearRecording()
{
   GetAudioNode();
   mAudioNode->SendCommand(AudioNoteCapturerNode::kClear);
}

bool NoteCapturerNode::IsRecording() const
{
   return mAudioNode && mAudioNode->TakeArrived() && mAudioNode->IsRecording();
}

bool NoteCapturerNode::IsPlaying() const
{
   return mAudioNode && mAudioNode->TakeArrived() ? mAudioNode->IsPlaying() : mTake.playing;
}

double NoteCapturerNode::RecordedLengthBeats() const
{
   return mAudioNode && mAudioNode->TakeArrived() ? mAudioNode->RecordedLengthBeats() : mTake.lengthBeats;
}

int NoteCapturerNode::RecordedCount() const
{
   return mAudioNode && mAudioNode->TakeArrived() ? mAudioNode->RecordedCount() : (int)mTake.events.size();
}

double NoteCapturerNode::Playhead01() const
{
   return mAudioNode ? mAudioNode->Playhead01() : 0.0;
}

void NoteCapturerNode::HeldKeys(bool out[128]) const
{
   const uint64_t w0 = mAudioNode ? mAudioNode->HeldWord(0) : 0;
   const uint64_t w1 = mAudioNode ? mAudioNode->HeldWord(1) : 0;
   for (int i = 0; i < 64; i++)
   {
      out[i] = (w0 >> i) & 1ull;
      out[i + 64] = (w1 >> i) & 1ull;
   }
}

// ------------------------------------------------------------- Bouncing Balls
class AudioBouncingBallsNode : public AudioNode
{
public:
   static constexpr float kBound = BouncingBallsNode::kBound;
   static constexpr int kMaxPending = 64;

   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate;
      mSamplePos = 0;
      mRng = DspMath::WhiteNoise(); // same start every (re)start, as the balls: an offline pass must not inherit live draws
      for (int i = 0; i < BouncingBallsNode::kMaxBalls; i++)
         mInitialized[i] = false;
      for (int i = 0; i < kMaxPending; i++)
         mPending[i].active = false;
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      const int numFrames = output.numFrames;
      const int shape = mShape.load(std::memory_order_relaxed);
      const int numBalls = std::clamp(mNumBalls.load(std::memory_order_relaxed), 1, BouncingBallsNode::kMaxBalls);
      const float ballSize = std::clamp(mBallSize.load(std::memory_order_relaxed), 0.01f, 0.3f);
      const float ballSpeed = std::max(0.0f, mBallSpeed.load(std::memory_order_relaxed));
      const int rangeLow = mRangeLow.load(std::memory_order_relaxed);
      const int rangeHigh = std::max(rangeLow, mRangeHigh.load(std::memory_order_relaxed));
      const double dt = (double)numFrames / mSampleRate;

      for (int i = 0; i < numBalls; i++)
      {
         if (!mInitialized[i])
         {
            const float angle = mRng.Next() * 3.14159265f;
            mX[i] = mRng.Next() * kBound * 0.4f;
            mY[i] = mRng.Next() * kBound * 0.4f;
            mVX[i] = std::cos(angle);
            mVY[i] = std::sin(angle);
            mInitialized[i] = true;
         }

         const float speed = std::sqrt(mVX[i] * mVX[i] + mVY[i] * mVY[i]);
         if (speed > 0.0001f)
         {
            mVX[i] /= speed;
            mVY[i] /= speed;
         }
         mX[i] += mVX[i] * ballSpeed * (float)dt;
         mY[i] += mVY[i] * ballSpeed * (float)dt;

         bool collided = false;
         if (shape == BouncingBallsNode::kSquare)
         {
            if (mX[i] + ballSize > kBound) { mVX[i] = -std::fabs(mVX[i]); mX[i] = kBound - ballSize; collided = true; }
            if (mX[i] - ballSize < -kBound) { mVX[i] = std::fabs(mVX[i]); mX[i] = -kBound + ballSize; collided = true; }
            if (mY[i] + ballSize > kBound) { mVY[i] = -std::fabs(mVY[i]); mY[i] = kBound - ballSize; collided = true; }
            if (mY[i] - ballSize < -kBound) { mVY[i] = std::fabs(mVY[i]); mY[i] = -kBound + ballSize; collided = true; }
         }
         else if (shape == BouncingBallsNode::kTriangle)
         {
            // Equilateral triangle inscribed in radius kBound, point up.
            static const float kVx[3] = { 0.0f, -0.8660254f * kBound, 0.8660254f * kBound };
            static const float kVy[3] = { kBound, -0.5f * kBound, -0.5f * kBound };
            for (int e = 0; e < 3 && !collided; e++)
            {
               const int e2 = (e + 1) % 3;
               const float ex = kVx[e2] - kVx[e], ey = kVy[e2] - kVy[e];
               float nx = ey, ny = -ex;
               const float nlen = std::sqrt(nx * nx + ny * ny);
               if (nlen < 0.0001f)
                  continue;
               nx /= nlen;
               ny /= nlen;
               // Outward normal points away from the centroid (origin).
               if (nx * (0.0f - kVx[e]) + ny * (0.0f - kVy[e]) > 0.0f) { nx = -nx; ny = -ny; }
               const float signedDist = nx * (mX[i] - kVx[e]) + ny * (mY[i] - kVy[e]);
               if (signedDist + ballSize > 0.0f)
               {
                  const float dot = mVX[i] * nx + mVY[i] * ny;
                  mVX[i] -= 2.0f * dot * nx;
                  mVY[i] -= 2.0f * dot * ny;
                  const float pen = signedDist + ballSize;
                  mX[i] -= nx * pen;
                  mY[i] -= ny * pen;
                  collided = true;
               }
            }
         }
         else // kCircle
         {
            const float dist = std::sqrt(mX[i] * mX[i] + mY[i] * mY[i]);
            if (dist + ballSize > kBound && dist > 0.0001f)
            {
               const float nx = mX[i] / dist, ny = mY[i] / dist;
               const float dot = mVX[i] * nx + mVY[i] * ny;
               mVX[i] -= 2.0f * dot * nx;
               mVY[i] -= 2.0f * dot * ny;
               const float pen = dist + ballSize - kBound;
               mX[i] -= nx * pen;
               mY[i] -= ny * pen;
               collided = true;
            }
         }

         if (collided)
         {
            const int span = std::max(0, rangeHigh - rangeLow);
            int rawNote = rangeLow + (int)((mRng.Next() * 0.5f + 0.5f) * (float)(span + 1));
            const bool useGlobal = mUseGlobalScale.load(std::memory_order_relaxed);
            const int scale = useGlobal ? Transport::Instance().Scale() : mScale.load(std::memory_order_relaxed);
            const int root = useGlobal ? Transport::Instance().Key() : mRoot.load(std::memory_order_relaxed);
            const int note = MusicTime::SnapToScaleInRange(rawNote, root, scale, rangeLow, rangeHigh);

            const int noteVoiceId = NextVoiceId();
            if (Pending* on = FreeSlot())
            {
               on->active = true;
               on->note = std::clamp(note, 0, 127);
               on->velocity = 0.6f + (mRng.Next() * 0.5f + 0.5f) * 0.3f;
               on->isNoteOn = true;
               on->voiceId = noteVoiceId;
               on->targetSample = mSamplePos;
            }
            if (Pending* off = FreeSlot())
            {
               off->active = true;
               off->note = std::clamp(note, 0, 127);
               off->velocity = 0.0f;
               off->isNoteOn = false;
               off->voiceId = noteVoiceId;
               off->targetSample = mSamplePos + (uint64_t)(0.15 * mSampleRate);
            }
         }

         // Flash level: snaps to 1 on collision, decays over ~250ms so the
         // UI can briefly recolor a ball that just hit the wall.
         if (collided)
            mFlash[i] = 1.0f;
         else
            mFlash[i] = std::max(0.0f, mFlash[i] - (float)(dt / 0.25));
         mFlashReadout[i].store(mFlash[i], std::memory_order_relaxed);

         mXReadout[i].store(mX[i], std::memory_order_relaxed);
         mYReadout[i].store(mY[i], std::memory_order_relaxed);
      }

      for (int i = 0; i < kMaxPending; i++)
      {
         Pending& p = mPending[i];
         if (!p.active)
            continue;
         if (p.targetSample >= mSamplePos && p.targetSample < mSamplePos + (uint64_t)numFrames)
         {
            NoteEvent out;
            out.note = p.note;
            out.velocity = p.velocity;
            out.isNoteOn = p.isNoteOn;
            out.frameOffset = (int)(p.targetSample - mSamplePos);
            out.source = this;
            out.voiceId = p.voiceId;
            mOutbox.Push(out);
            p.active = false;
         }
      }

      mSamplePos += (uint64_t)numFrames;
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }

   // Main thread only.
   void PushParams(const BouncingBallsNode& n)
   {
      mShape.store(n.shape, std::memory_order_relaxed);
      mNumBalls.store(n.numBalls, std::memory_order_relaxed);
      mBallSize.store(n.ballSize, std::memory_order_relaxed);
      mBallSpeed.store(n.ballSpeed, std::memory_order_relaxed);
      mRangeLow.store(n.rangeLow, std::memory_order_relaxed);
      mRangeHigh.store(n.rangeHigh, std::memory_order_relaxed);
      mScale.store(n.scale, std::memory_order_relaxed);
      mRoot.store(n.root, std::memory_order_relaxed);
      mUseGlobalScale.store(n.useGlobalScale, std::memory_order_relaxed);
   }

   int BallPositions(float outX[BouncingBallsNode::kMaxBalls], float outY[BouncingBallsNode::kMaxBalls],
                     float outFlash[BouncingBallsNode::kMaxBalls]) const
   {
      const int numBalls = std::clamp(mNumBalls.load(std::memory_order_relaxed), 1, BouncingBallsNode::kMaxBalls);
      for (int i = 0; i < numBalls; i++)
      {
         outX[i] = mXReadout[i].load(std::memory_order_relaxed);
         outY[i] = mYReadout[i].load(std::memory_order_relaxed);
         outFlash[i] = mFlashReadout[i].load(std::memory_order_relaxed);
      }
      return numBalls;
   }

private:
   struct Pending
   {
      bool active = false;
      int note = 0;
      float velocity = 0.0f;
      bool isNoteOn = false;
      int voiceId = 0;
      uint64_t targetSample = 0;
   };

   Pending* FreeSlot()
   {
      for (int i = 0; i < kMaxPending; i++)
         if (!mPending[i].active)
            return &mPending[i];
      return nullptr;
   }

   NoteEventQueue mOutbox;
   double mSampleRate = 48000.0;
   uint64_t mSamplePos = 0;
   DspMath::WhiteNoise mRng;
   Pending mPending[kMaxPending];

   bool mInitialized[BouncingBallsNode::kMaxBalls] = {};
   float mX[BouncingBallsNode::kMaxBalls] = {};
   float mY[BouncingBallsNode::kMaxBalls] = {};
   float mVX[BouncingBallsNode::kMaxBalls] = {};
   float mVY[BouncingBallsNode::kMaxBalls] = {};
   std::atomic<float> mXReadout[BouncingBallsNode::kMaxBalls] = {};
   std::atomic<float> mYReadout[BouncingBallsNode::kMaxBalls] = {};
   float mFlash[BouncingBallsNode::kMaxBalls] = {};
   std::atomic<float> mFlashReadout[BouncingBallsNode::kMaxBalls] = {};

   std::atomic<int> mShape { BouncingBallsNode::kCircle };
   std::atomic<int> mNumBalls { 4 };
   std::atomic<float> mBallSize { 0.06f };
   std::atomic<float> mBallSpeed { 0.6f };
   std::atomic<int> mRangeLow { 48 };
   std::atomic<int> mRangeHigh { 84 };
   std::atomic<int> mScale { 0 };
   std::atomic<int> mRoot { 0 };
   std::atomic<bool> mUseGlobalScale { true };
};

BouncingBallsNode::BouncingBallsNode() = default;
BouncingBallsNode::~BouncingBallsNode() = default;

void BouncingBallsNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioBouncingBallsNode>();
   mAudioNode->PushParams(*this);
}

void BouncingBallsNode::VisitParams(ParamVisitor& v)
{
   v.Int("shape", shape);
   v.Int("numBalls", numBalls);
   v.Float("ballSize", ballSize);
   ballSize = std::clamp(ballSize, 0.01f, 0.3f); // the sim's range; 1e9 overflowed the drawn radius (B-K-039)
   v.Float("ballSpeed", ballSpeed);
   v.Int("rangeLow", rangeLow);
   v.Int("rangeHigh", rangeHigh);
   v.Int("scale", scale);
   v.Int("root", root);
   v.Bool("useGlobalScale", useGlobalScale);
}

AudioNode* BouncingBallsNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioBouncingBallsNode>();
   return mAudioNode.get();
}

int BouncingBallsNode::BallPositions(float outX[kMaxBalls], float outY[kMaxBalls], float outFlash[kMaxBalls]) const
{
   return mAudioNode ? mAudioNode->BallPositions(outX, outY, outFlash) : 0;
}

// ------------------------------------------------------------------ MIDI File
class AudioMidiFileNode : public AudioNode
{
public:
   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mSampleRate = sampleRate;
      mHeldCount = 0;
      mLastTransport = -1.0;
      mRestart.Cancel();
   }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& output) override
   {
      const int numFrames = output.numFrames;
      const MidiFile::Song* song = mSong.load(std::memory_order_acquire);
      if (!song || !Transport::Instance().IsPlaying())
      {
         ReleaseAll(0);
         mLastTransport = -1.0;
         mPlayhead.store(-1.0, std::memory_order_relaxed);
         mRestart.Cancel(); // Play starts the file from `position` anyway
         return;
      }

      const double speed = std::clamp((double)mSpeed.load(std::memory_order_relaxed), 0.05, 8.0);
      // Speed 1 is the project bpm; the file's own tempo never matters, it is just notes on a beat grid.
      // Ends at the transport's loop end, so an event sitting on it is not played.
      const double dTransport = std::max(0.0, Transport::Instance().BlockEndBeats(numFrames) - Transport::Instance().BlockStartBeats());
      const double dBeats = dTransport * speed;                                  // file beats this block
      const bool loop = mLoop.load(std::memory_order_relaxed);
      const double len = std::max(4.0, (double)mLoopBeats.load(std::memory_order_relaxed));
      const int transpose = mTranspose.load(std::memory_order_relaxed);
      const float velScale = mVelocity.load(std::memory_order_relaxed);
      const bool snap = mUseGlobalScale.load(std::memory_order_relaxed);
      auto beatOf = [](const MidiFile::Event& e) { return e.beat; };

      // The node keeps its own playhead. It starts at `position` (0 = file start, 1 = file end) whenever the
      // transport starts, seeks or loops back, and whenever the position knob moves; otherwise it runs on.
      const double tStart = Transport::Instance().BlockStartBeats(); // the clock was advanced before the graph ran
      const float position = std::clamp(mPosition.load(std::memory_order_relaxed), 0.0f, 1.0f);
      const bool jumped = mLastTransport < 0.0 || tStart < mLastTransport - 1e-6 ||
                          tStart > mLastTransport + dTransport * 4.0 + 0.05 || std::fabs(position - mLastPosition) > 1e-6f;
      mLastTransport = tStart + dTransport;
      mLastPosition = position;
      if (jumped)
      {
         ReleaseAll(0);
         mPlay = (double)position * len;
      }

      // A restart starts the file over from `position` at the frame of its
      // grid line in this block (frame 0 with no grid).
      mRestart.Poll(tStart, true);
      int split = -1;
      if (mRestart.Due(tStart))
         split = 0;
      else
      {
         const double line = mRestart.TargetBeat();
         if (line >= 0.0 && line < tStart + dTransport - 1e-9 && mRestart.Due(line))
            split = std::clamp((int)std::lround((line - tStart) / dTransport * (double)numFrames), 0, numFrames - 1);
      }

      // Plays file beats [from, from + span) over frames [f0, f0 + nf) and
      // returns where the file is after them.
      const auto& ev = song->events;
      auto play = [&](double from, double span, int f0, int nf) -> double
      {
         const double to = from + span;
         if (nf <= 0 || span <= 0.0)
            return loop ? std::fmod(to, len) : to;
         auto frameOf = [&](double b) { return std::clamp(f0 + (int)((b - from) / span * (double)nf), f0, f0 + nf - 1); };
         const long long k0 = loop ? (long long)std::floor(from / len) : 0;
         const long long k1 = loop ? (long long)std::floor(to / len) : 0;
         for (long long k = k0; k <= k1; k++)
         {
            const double base = loop ? (double)k * len : 0.0;
            // The file wrapped inside this span: whatever is still held must not ring into the restart.
            if (k > k0)
               ReleaseAll(frameOf(base));
            const double lo = std::max(0.0, from - base);
            const double hi = loop ? std::min(len, to - base) : to;
            auto it = std::lower_bound(ev.begin(), ev.end(), lo, [&](const MidiFile::Event& e, double b) { return beatOf(e) < b; });
            for (; it != ev.end() && beatOf(*it) < hi; ++it)
            {
               const int offset = frameOf(base + beatOf(*it));
               if (it->on)
               {
                  NoteEvent on;
                  // General MIDI percussion (channel 10) is a drum map, not pitch: transposing it would change the instrument.
                  on.note = std::clamp((int)it->note + (it->channel == 9 ? 0 : transpose), 0, 127);
                  // Snapped on the on only: Held keeps the pitch played, so the off matches it whatever the key does.
                  if (snap && it->channel != 9)
                     on.note = std::clamp(MusicTime::SnapToScale(on.note, Transport::Instance().Key(), Transport::Instance().Scale(),
                                                                 MusicTime::kSnapNearest), 0, 127);
                  on.velocity = std::clamp((float)it->velocity / 127.0f * velScale, 0.0f, 1.0f);
                  on.isNoteOn = true;
                  on.frameOffset = offset;
                  on.source = this;
                  on.voiceId = NextVoiceId();
                  if (mHeldCount < kMaxHeld)
                  {
                     mHeld[mHeldCount++] = { it->note, it->track, (uint8_t)on.note, on.voiceId };
                     mOutbox.Push(on);
                  }
               }
               else
               {
                  for (int i = 0; i < mHeldCount; i++)
                     if (mHeld[i].note == it->note && mHeld[i].track == it->track)
                     {
                        PushOff(mHeld[i], offset);
                        mHeld[i] = mHeld[--mHeldCount];
                        break;
                     }
               }
            }
         }
         return loop ? std::fmod(to, len) : to;
      };

      if (split < 0)
      {
         mPlayhead.store(mPlay, std::memory_order_relaxed);
         mPlay = play(mPlay, dBeats, 0, numFrames);
      }
      else
      {
         const double head = dBeats * (double)split / (double)numFrames;
         play(mPlay, head, 0, split);
         ReleaseAll(split);
         mPlay = (double)position * len;
         mPlayhead.store(mPlay, std::memory_order_relaxed);
         mPlay = play(mPlay, dBeats - head, split, numFrames - split);
      }
   }

   NoteEventQueue* NoteOutbox() override { return &mOutbox; }

   // Main thread only.
   void PushParams(const MidiFileNode& n, const MidiFile::Song* song)
   {
      mTranspose.store(n.transpose, std::memory_order_relaxed);
      mPosition.store(n.position, std::memory_order_relaxed);
      mLoop.store(n.loop, std::memory_order_relaxed);
      mSpeed.store(n.speed, std::memory_order_relaxed);
      mVelocity.store(n.velocity, std::memory_order_relaxed);
      mUseGlobalScale.store(n.useGlobalScale, std::memory_order_relaxed);
      mLoopBeats.store((float)n.LoopBeats(), std::memory_order_relaxed);
      mSong.store(song, std::memory_order_release);
   }
   double Playhead() const { return mPlayhead.load(std::memory_order_relaxed); }
   void RequestRestart() { mRestart.Request(); }
   bool RestartArmed() const { return mRestart.Armed(); }

private:
   static constexpr int kMaxHeld = 64;
   struct Held { uint8_t note, track, outNote; int voiceId; };

   void PushOff(const Held& h, int offset)
   {
      NoteEvent off;
      off.note = h.outNote;
      off.velocity = 0.0f;
      off.isNoteOn = false;
      off.frameOffset = offset;
      off.source = this;
      off.voiceId = h.voiceId;
      mOutbox.Push(off);
   }
   void ReleaseAll(int offset)
   {
      for (int i = 0; i < mHeldCount; i++)
         PushOff(mHeld[i], offset);
      mHeldCount = 0;
   }

   NoteEventQueue mOutbox;
   double mSampleRate = 48000.0;
   double mLastTransport = -1.0;
   float mLastPosition = 0.0f;
   double mPlay = 0.0; // file position in beats
   RestartLatch mRestart;
   Held mHeld[kMaxHeld] = {};
   int mHeldCount = 0;
   std::atomic<const MidiFile::Song*> mSong { nullptr };
   std::atomic<int> mTranspose { 0 };
   std::atomic<float> mPosition { 0.0f };
   std::atomic<bool> mLoop { true };
   std::atomic<float> mSpeed { 1.0f };
   std::atomic<float> mVelocity { 1.0f };
   std::atomic<bool> mUseGlobalScale { false };
   std::atomic<float> mLoopBeats { 4.0f };
   std::atomic<double> mPlayhead { -1.0 };
};

MidiFileNode::MidiFileNode() = default;
MidiFileNode::~MidiFileNode() = default;

bool MidiFileNode::LoadFile(const std::string& filePath)
{
   auto song = std::make_unique<MidiFile::Song>();
   std::string err;
   mLoadedPath = filePath;
   if (!MidiFile::Load(filePath, *song, err))
   {
      mStatus = err;
      return false;
   }
   path = filePath;
   mSong = song.get();
   mSongs.push_back(std::move(song));
   mStatus.clear();
   return true;
}

double MidiFileNode::LoopBeats() const
{
   if (!mSong)
      return 4.0;
   return std::max(4.0, std::ceil(mSong->lengthBeats / 4.0 - 1e-9) * 4.0);
}

double MidiFileNode::PlayheadBeats() const
{
   return mAudioNode ? mAudioNode->Playhead() : -1.0;
}

void MidiFileNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioMidiFileNode>();
   // A path set by a patch load (or by the file picker) is read here, once per change.
   if (path != mLoadedPath)
   {
      if (path.empty())
      {
         mSong = nullptr;
         mLoadedPath.clear();
         mStatus.clear();
      }
      else
      {
         const std::string want = path;
         if (!LoadFile(want))
            path = want; // keep the path so the patch round-trips even when the file is missing
      }
   }
   mAudioNode->PushParams(*this, mSong);
}

void MidiFileNode::VisitParams(ParamVisitor& v)
{
   v.Text("path", path);
   v.Int("transpose", transpose);
   v.Float("position", position);
   v.Bool("loop", loop);
   v.Float("velocity", velocity);
   v.Float("speed", speed);
   v.Bool("useGlobalScale", useGlobalScale);
}

AudioNode* MidiFileNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioMidiFileNode>();
   return mAudioNode.get();
}

void MidiFileNode::SetRestartLevel(bool level)
{
   const bool rising = RestartRisingEdge(level, mRestartLevel, mRestartLevelStamp);
   if (rising)
      RequestRestart();
}

void MidiFileNode::RequestRestart()
{
   mRestartPresses++;
   GetAudioNode();
   mAudioNode->RequestRestart();
}

bool MidiFileNode::RestartArmed() const
{
   return mAudioNode && mAudioNode->RestartArmed();
}
