#include "platform/PluginCrashGuard.h"
#include "AudioPluginNode.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <thread>

#include "audio/AudioEngine.h"
#include "audio/AudioNode.h"
#include "core/Transport.h"

namespace
{
   // 0xB0 7B/78 - All Notes Off / All Sound Off, channel 0 (every event this
   // bridge sends is channel 0 - see the pitch-bend comment below on why MPE
   // was not adopted). Fire-and-forget on the AU side, but a plugin's MIDI
   // input has one producer: call it from the audio half, or from the main
   // thread only once the handle is unpublished and WaitForAudioIdle returned.
   // Infinite's clock at the start of this block, for the plugin's tempo
   // sync / arp / sequencer. Atomics only, so audio-thread safe. Position is
   // BlockStartBeats (the same axis RunTopology uses), not Beats(), which the
   // clock owner has already advanced past this block.
   Platform::PluginTransport HostTransport()
   {
      const Transport& tr = Transport::Instance();
      Platform::PluginTransport t;
      t.tempo = (double)tr.BlockTempo();
      t.beats = tr.BlockStartBeats();
      const double bpb = tr.BeatsPerBar();
      t.barStartBeats = std::floor(t.beats / bpb + 1e-9) * bpb;
      t.timeSigNumerator = tr.TimeSigNumerator();
      t.timeSigDenominator = tr.TimeSigDenominator();
      t.playing = tr.IsPlaying();
      t.loopActive = tr.LoopEnabled() && !tr.LoopSuspended();
      t.loopStartBeats = tr.LoopStartBeats();
      t.loopEndBeats = tr.LoopEndBeats();
      return t;
   }

   void FlushPluginNotes(Platform::PluginHandle* handle)
   {
      if (handle == nullptr)
         return;
      const unsigned char allNotesOff[3] = { 0xB0, 0x7B, 0x00 };
      const unsigned char allSoundOff[3] = { 0xB0, 0x78, 0x00 };
      Platform::PluginScheduleMIDIEvent(handle, 0, allNotesOff, 3);
      Platform::PluginScheduleMIDIEvent(handle, 0, allSoundOff, 3);
   }
}

// ---------------------------------------------------------------- audio half
//
// Deliberately tiny. Read the atomic handle once, then either pass audio
// through (nothing loaded, or bypassed - a plugin node that hasn't finished
// loading must not mute the chain it sits in) or call the plugin's cached
// render block. That is the entire audio-thread surface of this feature:
// no Objective-C, no ARC, no allocation, no lock, no mailbox.
class AudioPluginAudioNode : public AudioNode
{
public:
   void PrepareToPlay(double sampleRate, int maxBlockSize) override
   {
      // Recorded, not acted on. The plugin's own allocateRenderResources is
      // main-thread work (and can block), so AudioPluginNode::CookIfNeeded
      // does it - reading AudioEngine's rate directly - and only publishes the
      // handle once it has been prepared at that rate.
      mSampleRate.store(sampleRate, std::memory_order_relaxed);
      mMaxBlockSize.store(maxBlockSize, std::memory_order_relaxed);
   }

   void ProcessBlock(const AudioBuffer* const* inputs, int numInputs, AudioBuffer& output) override
   {
      const AudioBuffer* in = (numInputs > 0) ? inputs[0] : nullptr;
      // Count this block as a user of whatever handle it loads, for the whole
      // block: the MIDI sends below (RPN, flush, notes) touch the plugin
      // before PluginRender ever runs, and Platform::PluginRender's own
      // inRender flag only covers the render call. The increment comes
      // before the load (both seq_cst) so the main thread's "unpublish, then
      // wait for zero users" is airtight - see WaitForAudioIdle.
      AudioUserScope userScope(mUsers);
      Platform::PluginHandle* handle = mHandle.load(std::memory_order_seq_cst);
      const bool bypassed = mBypass.load(std::memory_order_relaxed);

      // A fresh handle (new plugin published, or handle gone to nullptr) means
      // whatever voice/bend-range state was tracked against the previous one
      // is meaningless - and, for a live handle, the plugin's own pitch-bend
      // range is unknown until we widen it. See SendPitchBend's comment on why
      // this widening is unverified against a real instrument AU.
      if (handle != mLastSeenHandle)
      {
         mActiveVoiceCount = 0;
         mLastStartedVoiceId = 0;
         mWasBypassed = false;
         if (handle != nullptr)
            SendPitchBendRangeRpn(handle);
         mLastSeenHandle = handle;
      }

      if (mFlushRequested.exchange(false, std::memory_order_acq_rel))
      {
         if (handle != nullptr)
            FlushPluginNotes(handle);
         mActiveVoiceCount = 0;
         mLastStartedVoiceId = 0;
      }

      // Bypass never touches the handle, so a voice held at the moment of the
      // toggle would otherwise sustain in the plugin for as long as bypass
      // stays on - flush on the rising edge only, once, not every block.
      if (bypassed && !mWasBypassed && handle != nullptr)
      {
         FlushPluginNotes(handle);
         mActiveVoiceCount = 0;
         mLastStartedVoiceId = 0;
      }
      mWasBypassed = bypassed;

      // Notes go through the note queue, not ParamMailbox - see the class
      // comment's mapped-params exception, which is unrelated to this. Drained
      // unconditionally, even with no handle or while bypassed: the producer
      // keeps pushing regardless, and NoteEventQueue's overflow policy
      // force-overwrites real events once the ring fills (see
      // NoteEventQueue.h) - so leaving this undrained for as long as a plugin
      // takes to load, or stays bypassed, corrupts the queue and dumps a
      // stuck-note backlog into the very next live block.
      if (mNoteInbox != nullptr)
      {
         const bool deliver = (handle != nullptr && !bypassed);
         NoteEvent evts[64];
         int numEvts = 0;
         while ((numEvts = mNoteInbox->Pop(mNoteCursor, evts, 64)) > 0)
         {
            if (deliver)
               for (int i = 0; i < numEvts; i++)
                  DeliverNoteEvent(handle, evts[i], output.numFrames);
         }
      }

      if (handle == nullptr || bypassed)
      {
         PassThrough(in, output);
         return;
      }

      const float* inChannels[kAudioMaxChannels] = {};
      int inCount = 0;
      if (in != nullptr && in->channels != nullptr && in->numFrames > 0)
      {
         inCount = std::min(in->numChannels, (int)kAudioMaxChannels);
         for (int ch = 0; ch < inCount; ch++)
            inChannels[ch] = in->channels[ch];
      }

      // The sidechain cable's buffer, when the node prepared the plugin with
      // its sidechain bus on. The platform layer ignores it otherwise.
      const float* scChannels[kAudioMaxChannels] = {};
      int scCount = 0;
      const int scSlot = mSidechainSlot.load(std::memory_order_relaxed);
      if (scSlot > 0 && scSlot < numInputs && inputs[scSlot] != nullptr && inputs[scSlot]->channels != nullptr &&
          inputs[scSlot]->numFrames > 0)
      {
         scCount = std::min(inputs[scSlot]->numChannels, (int)kAudioMaxChannels);
         for (int ch = 0; ch < scCount; ch++)
            scChannels[ch] = inputs[scSlot]->channels[ch];
      }

      const Platform::PluginTransport transport = HostTransport();
      Platform::PluginRender(handle, inCount > 0 ? inChannels : nullptr, inCount, output.channels,
                             output.numChannels, output.numFrames, &transport, scCount > 0 ? scChannels : nullptr,
                             scCount);
   }

   // Deliberately no Reset() override: AudioNode::Reset means "clear DSP
   // state", and dropping the published plugin handle there would silently
   // unload the plugin. The plugin's own state is the plugin's business. (If
   // a Reset() override is ever added, it must flush notes exactly like the
   // sites above and must NOT touch mHandle - say so here again if you do.)

   // A note-consuming node's inbox, wired by RebuildAudioTopology's note pass
   // (main.cpp) - see AudioNode::SetNoteInbox's comment. nullptr (the
   // default) when the note pin is unconnected or this plugin doesn't accept
   // notes at all; ProcessBlock just skips the drain in that case.
   //
   // A transition from a real inbox to nullptr means the note cable was just
   // disconnected (or the graph is tearing this node's note input down) -
   // whatever the old inbox's producer left held in the plugin would
   // otherwise sustain forever, since nothing will ever deliver its note-off
   // once the inbox pointer is gone. Flushed by the audio half at the top of
   // its next block (the same way the bypass rising edge is); this call, from
   // the main thread (RebuildAudioTopology), only raises the request.
   void SetNoteInbox(NoteEventQueue* inbox, int cursor) override
   {
      // Only a request here: the flush itself and the voice bookkeeping are
      // audio-thread work (single MIDI producer), done at the top of the
      // next ProcessBlock.
      if (inbox == nullptr && mNoteInbox != nullptr)
         mFlushRequested.store(true, std::memory_order_release);
      mNoteInbox = inbox;
      mNoteCursor = cursor;
   }

   // Main thread only: RebuildAudioTopology's PDC pass reads whatever the
   // currently published handle last reported (Platform::PluginConfigure/
   // PluginVST3Configure cache it on the handle itself at prepare time - see
   // PluginHandleInternal.h's latencySamples). 0 with nothing published yet,
   // same as a plugin that genuinely reports none - the topology builder
   // doesn't need to tell those apart.
   int LatencySamples() const override
   {
      Platform::PluginHandle* handle = mHandle.load(std::memory_order_acquire);
      return handle != nullptr ? Platform::PluginLatencySamples(handle) : 0;
   }

   // Main thread only. seq_cst, paired with AudioUserScope's seq_cst
   // increment in ProcessBlock: once this has stored a handle that differs
   // from the one a block loaded, WaitForAudioIdle() sees that block's user
   // count or the block sees the new handle - never neither.
   void SetHandle(Platform::PluginHandle* handle) { mHandle.store(handle, std::memory_order_seq_cst); }

   // Main thread only. Call AFTER SetHandle() has unpublished a handle and
   // BEFORE destroying, re-preparing or sending MIDI into it: waits until no
   // audio block that began before the unpublish is still running. Bounded -
   // a plugin that hangs inside its own render must not hang the UI too.
   // Returns false on timeout, and the caller must then leak the handle
   // rather than free memory the stuck render still reads.
   bool WaitForAudioIdle(int timeoutMs)
   {
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
      while (mUsers.load(std::memory_order_seq_cst) != 0)
      {
         if (std::chrono::steady_clock::now() >= deadline)
            return false;
         std::this_thread::sleep_for(std::chrono::microseconds(200));
      }
      return true;
   }
   void SetBypass(bool bypass) { mBypass.store(bypass, std::memory_order_relaxed); }
   void SetSidechainSlot(int slot) { mSidechainSlot.store(slot, std::memory_order_relaxed); }
   double SampleRate() const { return mSampleRate.load(std::memory_order_relaxed); }
   int MaxBlockSize() const { return mMaxBlockSize.load(std::memory_order_relaxed); }

private:
   // NoteEvent's bend (NoteEvent.h) is per-voice; MIDI pitch bend (0xE0) is
   // per-channel. Full correctness would need MPE (one channel per voice),
   // but that requires the plugin to be switched into MPE mode, which is off
   // by default in both Serum and Vital - silently wrong for anyone who
   // hasn't enabled it. Rounding bend into the note number at note-on and
   // dropping continuous updates was the other alternative, but that throws
   // away the one feature bendSemitones exists for.
   //
   // So: channel-0 pitch bend reflecting whichever voice most recently
   // started, only while exactly one voice is held; with two or more voices
   // held, the wheel is pinned to centre rather than smearing one voice's
   // bend across a chord. Correct for the mono lead/bass case bend is
   // actually used for, honestly wrong-but-inaudible (centred, not smeared)
   // everywhere else.
   void DeliverNoteEvent(Platform::PluginHandle* handle, const NoteEvent& evt, int numFrames)
   {
      const int frameOffset = std::clamp(evt.frameOffset, 0, std::max(0, numFrames - 1));

      if (evt.bendUpdate)
      {
         if (mActiveVoiceCount == 1 && evt.voiceId == mLastStartedVoiceId)
            SendPitchBend(handle, evt.bendSemitones, frameOffset);
         else
            SendPitchBend(handle, 0.0f, frameOffset);
         return;
      }

      const unsigned char note = (unsigned char)std::clamp(evt.note, 0, 127);
      if (evt.isNoteOn)
      {
         // A velocity that rounds to 0 is not a quiet note-on: 0x90 note 0 is
         // the standard running-status spelling of a note-OFF (see
         // Platform.mm's incoming-MIDI parser, which already relies on this
         // exact convention), so every synth including Serum/Vital reads it as
         // one and kills the voice instead of starting it quietly.
         const unsigned char velocity =
            (unsigned char)std::clamp((int)std::lround(evt.velocity * 127.0f), 1, 127);
         const unsigned char bytes[3] = { 0x90, note, velocity };
         Platform::PluginScheduleMIDIEvent(handle, frameOffset, bytes, 3);
         AddActiveVoice(evt.voiceId);
      }
      else
      {
         const unsigned char bytes[3] = { 0x80, note, 0 };
         Platform::PluginScheduleMIDIEvent(handle, frameOffset, bytes, 3);
         RemoveActiveVoice(evt.voiceId);
      }
   }

   // Widens the plugin's pitch-bend range via RPN 0 (channel 0) once per live
   // handle, so bendSemitones isn't crushed into MIDI's default +/-2
   // semitones. NOT verified against a real instrument AU that this bridge
   // widens correctly - Serum/Vital were not available to test against in
   // this environment. If a given plugin ignores RPN 0, its range stays at
   // the MIDI default while SendPitchBend below still encodes against
   // kPitchBendRangeSemitones: the audible bend will be proportionally wrong
   // (too wide) but still bounded to a single wheel excursion, never
   // uncontrolled - the same tradeoff the fix prompt's item 2 called out.
   static void SendPitchBendRangeRpn(Platform::PluginHandle* handle)
   {
      const unsigned char rpnMsb[3] = { 0xB0, 0x65, 0x00 };
      const unsigned char rpnLsb[3] = { 0xB0, 0x64, 0x00 };
      const unsigned char dataMsb[3] = { 0xB0, 0x06, (unsigned char)(int)kPitchBendRangeSemitones };
      const unsigned char dataLsb[3] = { 0xB0, 0x26, 0x00 };
      Platform::PluginScheduleMIDIEvent(handle, 0, rpnMsb, 3);
      Platform::PluginScheduleMIDIEvent(handle, 0, rpnLsb, 3);
      Platform::PluginScheduleMIDIEvent(handle, 0, dataMsb, 3);
      Platform::PluginScheduleMIDIEvent(handle, 0, dataLsb, 3);
   }

   static void SendPitchBend(Platform::PluginHandle* handle, float semitones, int frameOffset)
   {
      const float clamped = std::clamp(semitones, -kPitchBendRangeSemitones, kPitchBendRangeSemitones);
      int pb14 = (int)std::lround(8192.0f + (clamped / kPitchBendRangeSemitones) * 8191.0f);
      pb14 = std::clamp(pb14, 0, 16383);
      const unsigned char lsb = (unsigned char)(pb14 & 0x7F);
      const unsigned char msb = (unsigned char)((pb14 >> 7) & 0x7F);
      const unsigned char bytes[3] = { 0xE0, lsb, msb };
      Platform::PluginScheduleMIDIEvent(handle, frameOffset, bytes, 3);
   }

   void AddActiveVoice(int voiceId)
   {
      if (mActiveVoiceCount < kMaxTrackedVoices)
         mActiveVoiceIds[mActiveVoiceCount++] = voiceId;
      mLastStartedVoiceId = voiceId;
   }

   void RemoveActiveVoice(int voiceId)
   {
      for (int i = 0; i < mActiveVoiceCount; i++)
      {
         if (mActiveVoiceIds[i] == voiceId)
         {
            mActiveVoiceIds[i] = mActiveVoiceIds[mActiveVoiceCount - 1];
            mActiveVoiceCount--;
            return;
         }
      }
   }

   static void PassThrough(const AudioBuffer* in, AudioBuffer& output)
   {
      for (int ch = 0; ch < output.numChannels; ch++)
      {
         float* dst = output.channels[ch];
         if (dst == nullptr)
            continue;
         const float* src = nullptr;
         if (in != nullptr && in->channels != nullptr && in->numChannels > 0)
            src = in->channels[ch < in->numChannels ? ch : in->numChannels - 1];
         if (src != nullptr)
         {
            const int frames = std::min(output.numFrames, in->numFrames);
            for (int i = 0; i < frames; i++)
               dst[i] = src[i];
            for (int i = frames; i < output.numFrames; i++)
               dst[i] = 0.0f;
         }
         else
         {
            for (int i = 0; i < output.numFrames; i++)
               dst[i] = 0.0f;
         }
      }
   }

   // Number of ProcessBlock calls currently running (0 or 1 in practice; a
   // counter so a second caller could never be missed).
   struct AudioUserScope
   {
      explicit AudioUserScope(std::atomic<int>& n) : mN(n) { mN.fetch_add(1, std::memory_order_seq_cst); }
      ~AudioUserScope() { mN.fetch_sub(1, std::memory_order_seq_cst); }
      AudioUserScope(const AudioUserScope&) = delete;
      AudioUserScope& operator=(const AudioUserScope&) = delete;
      std::atomic<int>& mN;
   };
   std::atomic<int> mUsers { 0 };
   std::atomic<bool> mFlushRequested { false }; // SetNoteInbox -> next ProcessBlock
   std::atomic<Platform::PluginHandle*> mHandle { nullptr };
   std::atomic<bool> mBypass { false };
   std::atomic<int> mSidechainSlot { -1 }; // input slot of the sidechain cable, -1 when unpatched
   NoteEventQueue* mNoteInbox = nullptr; // set by SetNoteInbox; see its comment
   int mNoteCursor = -1; // set by SetNoteInbox alongside mNoteInbox
   std::atomic<double> mSampleRate { 0.0 };
   std::atomic<int> mMaxBlockSize { 0 };

   // Audio-thread-only note-bridge state (see DeliverNoteEvent / SetNoteInbox
   // / ProcessBlock's bypass-edge handling). Nothing here is touched from the
   // main thread except via SetNoteInbox, which already shared this
   // synchronization discipline with mNoteInbox before this change.
   static constexpr float kPitchBendRangeSemitones = 24.0f;
   static constexpr int kMaxTrackedVoices = 32;
   int mActiveVoiceIds[kMaxTrackedVoices] = {};
   int mActiveVoiceCount = 0;
   int mLastStartedVoiceId = 0;
   Platform::PluginHandle* mLastSeenHandle = nullptr;
   bool mWasBypassed = false;
};

// ----------------------------------------------------------------- main half

AudioPluginNode::AudioPluginNode() = default;

AudioPluginNode::~AudioPluginNode()
{
   // Unpublish first, then tear down. DestroyHandle waits until the audio half
   // is out of the plugin - render and the MIDI sends before it - so the
   // window between the store below and the destroy is closed.
   if (mAudioNode)
      mAudioNode->SetHandle(nullptr);
   DestroyAllHandles();
}

AudioNode* AudioPluginNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioPluginAudioNode>();
   return mAudioNode.get();
}

int AudioPluginNode::LatencySamples() const
{
   return mAudioNode ? mAudioNode->LatencySamples() : 0;
}

void AudioPluginNode::DestroyAllHandles()
{
   // mHandle is either the same object as mLive (published and ready) or a
   // still-loading instance that was never published, so it is compared
   // against the *pre-clear* values - clearing mLive first and then testing
   // mHandle != mLive would double-destroy the common case.
   Platform::PluginHandle* live = mLive;
   Platform::PluginHandle* retired = mRetired;
   Platform::PluginHandle* pending = mHandle;
   mLive = nullptr;
   mRetired = nullptr;
   mHandle = nullptr;

   if (retired != nullptr && retired != live)
      DestroyHandle(retired);
   if (live != nullptr)
      DestroyHandle(live);
   if (pending != nullptr && pending != live && pending != retired)
      DestroyHandle(pending);
}

void AudioPluginNode::DestroyHandle(Platform::PluginHandle* handle)
{
   if (handle == nullptr)
      return;
   // Every caller has already unpublished `handle` (or it is a generation
   // that was). A block that loaded it before that may still be inside the
   // plugin - MIDI sends included, which Platform::PluginDestroy's inRender
   // spin does not see. A render stuck for 2 s is a hung plugin: leaking its
   // handle is the only choice that cannot crash.
   if (mAudioNode && !mAudioNode->WaitForAudioIdle(kAudioIdleTimeoutMs))
   {
      std::fprintf(stderr, "AudioPluginNode: audio thread still inside plugin '%s' after %d ms; leaking its handle\n",
                   pluginName.c_str(), kAudioIdleTimeoutMs);
      return;
   }
   Platform::PluginDestroy(handle);
}

void AudioPluginNode::PublishHandle(Platform::PluginHandle* handle)
{
   // Re-publishing the handle that is already live (a re-prepare at a new
   // rate) retires nothing. The retire shuffle below would otherwise make
   // mRetired and mLive the same object, and the *next* re-prepare would
   // destroy the live plugin while publishing it.
   if (handle == mLive)
   {
      if (!mAudioNode)
         mAudioNode = std::make_unique<AudioPluginAudioNode>();
      mAudioNode->SetHandle(handle);
      return;
   }
   // One-generation retire, exactly as AudioEngine::SetTopology does it: the
   // generation before last is provably unreachable from any callback that
   // could still be running, so it is safe to destroy here; the one being
   // displaced is only retired.
   if (mRetired != nullptr)
   {
      DestroyHandle(mRetired);
      mRetired = nullptr;
   }
   mRetired = mLive;
   mLive = handle;
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioPluginAudioNode>();
   mAudioNode->SetHandle(handle);
}

void AudioPluginNode::LoadPlugin(const Platform::PluginDesc& desc)
{
   // A different plugin's parameter addresses mean nothing to this one, so the
   // whole mapping list goes with it rather than silently re-pointing at
   // whatever happens to share an address.
   for (int i = 0; i < kMaxMappedParams; i++)
   {
      mappings[i] = Mapping();
      mLastPushedValid[i] = false;
   }
   mAvailableParams.clear();
   mPluginState.clear();
   mPendingStateRestore = false;
   SetConfiguring(false);

   pluginFormat = desc.format;
   pluginId = desc.identifier;
   pluginName = desc.name;
   mAcceptsNotes = desc.acceptsNotes;
   if (!mAcceptsNotes)
      noteInput.Disconnect();
   // A different plugin: whether it has a sidechain is unknown until it is
   // ready (CookIfNeeded). The same plugin reloading keeps the saved answer.
   if (!mReloading)
   {
      mHasSidechain = false;
      sidechainInput.Disconnect();
   }
   mPreparedSidechain = false;

   // Unpublish before creating: the previous plugin must stop being reachable
   // from the audio thread the moment the user asks for a different one, not
   // whenever the new one finishes loading.
   if (mAudioNode)
      mAudioNode->SetHandle(nullptr);
   // A note the outgoing plugin is holding would otherwise sustain forever -
   // nothing will ever deliver its note-off once mLive is unpublished. Sent
   // only once the audio thread has left the plugin: a plugin's MIDI input
   // has a single producer (the audio half), so this thread must not be a
   // second one while a block can still be running.
   if (mLive != nullptr && (!mAudioNode || mAudioNode->WaitForAudioIdle(kAudioIdleTimeoutMs)))
      FlushPluginNotes(mLive);
   if (mRetired != nullptr)
   {
      DestroyHandle(mRetired);
      mRetired = nullptr;
   }
   mRetired = mLive;
   mLive = nullptr;
   if (mHandle != nullptr && mHandle != mRetired)
      DestroyHandle(mHandle);

   mReady = false;
   mLoadFailed = false;
   mPreparedRate = 0.0;
   mPreparedBlock = 0;
   mStatus = "loading " + desc.name + "...";

   // Inside Infinite's own VST3/AU plugin the DAW hosts the other plugins: loading one here
   // would nest hosts (and their editors) inside the engine process. The node keeps its
   // identity, mappings and state, so the patch still opens in the app as it was.
   if (Platform::PluginModeActive())
   {
      mHandle = nullptr;
      mLoadFailed = true;
      mStatus = "not available inside the Infinite plugin; put it in the DAW instead";
      return;
   }

   // A plugin that took the app down in an earlier run (see PluginCrashGuard).
   Platform::PluginDesc create = desc;
   create.outOfProcess = false;
   mIsolated = false;
   mDiedIsolated = false;
   if (PluginCrashGuard::CrashedBefore(desc.identifier))
   {
      if (desc.format == "au")
      {
         // macOS can host an Audio Unit in its own process.
         create.outOfProcess = true;
         mIsolated = true;
      }
      else if (mReloading)
      {
         // No such service for VST3. A patch must open without crashing
         // again, so the plugin stays out; its identity, mappings and saved
         // state stay in the node (ReloadFromIdentity puts them back).
         mHandle = nullptr;
         mLoadFailed = true;
         mStatus = "it crashed Infinite the last time it ran, so it was left unloaded. Pick it again in the plugin list to retry";
         return;
      }
      else
         PluginCrashGuard::Forget(desc.identifier); // picked by hand: that is the retry
   }

   const double rate = AudioEngine::Instance().SampleRate();
   mHandle = Platform::PluginCreate(create, rate, kAudioMaxBlockFrames);
}

void AudioPluginNode::ReloadFromIdentity()
{
   if (pluginId.empty())
      return;

   Platform::PluginDesc desc;
   desc.format = pluginFormat.empty() ? std::string("au") : pluginFormat;
   desc.identifier = pluginId;
   desc.name = pluginName;
   // Restored from the just-loaded VisitParams (see its v.Bool call) rather
   // than re-derived - LoadPlugin below assigns mAcceptsNotes straight from
   // this, so leaving it default-false here would silently drop the note pin
   // off a reloaded instrument/music-effect patch.
   desc.acceptsNotes = mAcceptsNotes;

   // Keep the restored mapping list and fullState - unlike LoadPlugin, this is
   // the *same* plugin coming back, so its addresses still mean what they did.
   const std::string savedState = mPluginState;
   Mapping saved[kMaxMappedParams];
   for (int i = 0; i < kMaxMappedParams; i++)
      saved[i] = mappings[i];

   mReloading = true; // keep the saved sidechain pin and its cable
   LoadPlugin(desc);
   mReloading = false;

   for (int i = 0; i < kMaxMappedParams; i++)
      mappings[i] = saved[i];
   mPluginState = savedState;
   mPendingStateRestore = !savedState.empty();
}

void AudioPluginNode::Unload()
{
   // Same reasoning as LoadPlugin's flush: a note held in the plugin at
   // unload time would otherwise never get its note-off.
   if (mAudioNode)
      mAudioNode->SetHandle(nullptr);
   if (mLive != nullptr && (!mAudioNode || mAudioNode->WaitForAudioIdle(kAudioIdleTimeoutMs)))
      FlushPluginNotes(mLive);
   SetConfiguring(false);
   DestroyAllHandles();
   pluginFormat.clear();
   pluginId.clear();
   pluginName.clear();
   mAcceptsNotes = false;
   noteInput.Disconnect();
   mHasSidechain = false;
   sidechainInput.Disconnect();
   mPluginState.clear();
   mPendingStateRestore = false;
   mAvailableParams.clear();
   mReady = false;
   mIsolated = false;
   mDiedIsolated = false;
   mLoadFailed = false;
   mStatus = "no plugin";
   for (int i = 0; i < kMaxMappedParams; i++)
   {
      mappings[i] = Mapping();
      mLastPushedValid[i] = false;
   }
}

void AudioPluginNode::ToggleEditor()
{
   if (mHandle == nullptr || !mReady)
      return;
   if (Platform::PluginEditorIsOpen(mHandle))
   {
      Platform::PluginCloseEditor(mHandle);
      return;
   }
   std::string error;
   if (!Platform::PluginOpenEditor(mHandle, error))
      mStatus = "editor: " + error;
}

bool AudioPluginNode::EditorIsOpen() const
{
   return mHandle != nullptr && Platform::PluginEditorIsOpen(mHandle);
}

void AudioPluginNode::SetConfiguring(bool on)
{
   if (mConfiguring == on)
      return;
   mConfiguring = on;
   if (mHandle == nullptr)
      return;
   if (on)
      Platform::PluginBeginLearn(mHandle);
   else
      Platform::PluginEndLearn(mHandle);
}

void AudioPluginNode::RefreshAvailableParams()
{
   mAvailableParams.clear();
   if (mHandle == nullptr || !mReady)
      return;
   const int count = Platform::PluginParameterCount(mHandle);
   mAvailableParams.reserve((size_t)count);
   for (int i = 0; i < count; i++)
   {
      Platform::PluginParamInfo info;
      if (Platform::PluginParameterInfo(mHandle, i, info))
         mAvailableParams.push_back(std::move(info));
   }
}

int AudioPluginNode::MapParameter(unsigned long long address)
{
   if (mHandle == nullptr || !mReady)
      return -1;

   for (int i = 0; i < kMaxMappedParams; i++)
      if (mappings[i].assigned && mappings[i].address == address)
         return i; // already mapped - touching it again isn't a second slot

   Platform::PluginParamInfo info;
   if (!Platform::PluginParameterInfoByAddress(mHandle, address, info))
      return -1;

   for (int i = 0; i < kMaxMappedParams; i++)
   {
      if (mappings[i].assigned)
         continue;
      mappings[i].assigned = true;
      mappings[i].address = info.address;
      mappings[i].displayName = info.displayName;
      mappings[i].minValue = info.minValue;
      mappings[i].maxValue = info.maxValue;
      float current = info.defaultValue;
      Platform::PluginGetParameter(mHandle, address, current);
      mappings[i].value = std::clamp(current, info.minValue, info.maxValue);
      mLastPushed[i] = mappings[i].value;
      mLastPushedValid[i] = true;
      return i;
   }
   return -1;
}

void AudioPluginNode::UnmapSlot(int slot)
{
   if (slot < 0 || slot >= kMaxMappedParams)
      return;
   // Cleared in place, never erased: see Mapping's comment on why slots are
   // positional.
   mappings[slot] = Mapping();
   mLastPushedValid[slot] = false;
}

int AudioPluginNode::HighestAssignedSlot() const
{
   for (int i = kMaxMappedParams - 1; i >= 0; i--)
      if (mappings[i].assigned)
         return i;
   return -1;
}

int AudioPluginNode::AssignedCount() const
{
   int n = 0;
   for (int i = 0; i < kMaxMappedParams; i++)
      if (mappings[i].assigned)
         n++;
   return n;
}

void AudioPluginNode::CookIfNeeded(int frameId)
{
   if (frameId == mLastCookFrame)
      return;
   mLastCookFrame = frameId;
   mCookCounter++;

   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioPluginAudioNode>();
   mAudioNode->SetBypass(bypass);

   if (mHandle == nullptr)
      return;

   // 1. Finish an in-flight instantiation. Polling is what keeps the app
   //    responsive while a slow out-of-process AUv3 comes up.
   if (!mReady && !mLoadFailed)
   {
      std::string error;
      const Platform::PluginLoadState state = Platform::PluginPoll(mHandle, error);
      if (state == Platform::PluginLoadState::Pending)
         return;
      if (state == Platform::PluginLoadState::Failed)
      {
         mLoadFailed = true;
         mStatus = error.empty() ? std::string("failed to load") : error;
         return;
      }
      mReady = true;
      mStatus = pluginName;
      mHasSidechain = Platform::PluginSidechainChannels(mHandle) > 0;
      if (!mHasSidechain)
         sidechainInput.Disconnect();
      RefreshAvailableParams();
      if (mConfiguring)
         Platform::PluginBeginLearn(mHandle);
   }

   if (mLoadFailed)
      return;

   // An isolated plugin that crashed again took only its own process with it.
   // The platform layer reports that as Failed; the node goes silent and
   // carries the reason as its issue badge.
   if (mIsolated && (mCookCounter & 7) == 0)
   {
      std::string error;
      if (Platform::PluginPoll(mHandle, error) == Platform::PluginLoadState::Failed)
      {
         mAudioNode->SetHandle(nullptr);
         mReady = false;
         mLoadFailed = true;
         mDiedIsolated = true;
         mStatus = error.empty() ? std::string("it stopped responding") : error;
         return;
      }
   }

   // 2. Prepare at the device's real rate, and re-prepare if it changed
   //    (device swap, sleep/wake). Unpublish across the re-prepare: the
   //    plugin's render resources are torn down and rebuilt inside it.
   // The engine's rate when there is a device, otherwise whatever the topology
   // builder handed the audio half in PrepareToPlay. Both are the same number
   // in the running app; taking either means the node still prepares and
   // publishes under a headless harness that drives PrepareToPlay directly
   // without opening a device (INFINITE_PLUGINSCANTEST does exactly that).
   double rate = AudioEngine::Instance().SampleRate();
   if (rate <= 0.0)
      rate = mAudioNode->SampleRate();
   // The sidechain bus is on only while a cable feeds it (see
   // Platform::PluginSetSidechainEnabled); patching or unpatching it is a
   // re-prepare like a rate change.
   const bool wantSidechain = mHasSidechain && sidechainInput.IsConnected();
   mAudioNode->SetSidechainSlot(wantSidechain ? SidechainSlot() : -1);
   if (rate > 0.0 &&
       (rate != mPreparedRate || mPreparedBlock != kAudioMaxBlockFrames || wantSidechain != mPreparedSidechain))
   {
      // A note held across this unpublish window would otherwise sustain
      // forever - the re-prepare below tears down and rebuilds the plugin's
      // render resources, but its held-note state goes with it either way.
      mAudioNode->SetHandle(nullptr);
      // PluginPrepare tears the plugin's render resources down and rebuilds
      // them. A block that loaded this handle before the unpublish must be
      // out of it first (its MIDI sends are not covered by the plugin's own
      // in-render flag). Not idle yet: stay unpublished, nothing is marked
      // prepared, so the next cook retries.
      if (!mAudioNode->WaitForAudioIdle(kAudioIdleTimeoutMs))
         return;
      FlushPluginNotes(mHandle);
      std::string error;
      Platform::PluginSetSidechainEnabled(mHandle, wantSidechain);
      if (!Platform::PluginPrepare(mHandle, rate, kAudioMaxBlockFrames, error))
      {
         mLoadFailed = true;
         mStatus = error.empty() ? std::string("prepare failed") : error;
         return;
      }
      mPreparedRate = rate;
      mPreparedBlock = kAudioMaxBlockFrames;
      mPreparedSidechain = wantSidechain;

      // 3. A restored patch's plugin state is applied here, once, after the
      //    plugin is fully prepared - fullState invalidates render resources,
      //    so applying it earlier would be undone by the prepare above.
      if (mPendingStateRestore)
      {
         Platform::PluginRestoreState(mHandle, mPluginState);
         mPendingStateRestore = false;
         RefreshAvailableParams();
         for (int i = 0; i < kMaxMappedParams; i++)
            mLastPushedValid[i] = false; // force a push of every saved value
      }

      PublishHandle(mHandle);
   }

   // 4. Learn: an address the plugin's own editor reported while configure is
   //    on. The observer stored it from an arbitrary thread; this is the only
   //    place it is read.
   if (mConfiguring)
   {
      unsigned long long learned = 0;
      if (Platform::PluginPollLearned(mHandle, learned))
         MapParameter(learned);
   }

   // 5. Push mapped values the user (or a modulator, or an expression) moved
   //    this frame. Straight to the plugin, not through ParamMailbox - see the
   //    class comment.
   for (int i = 0; i < kMaxMappedParams; i++)
   {
      if (!mappings[i].assigned)
         continue;
      const float v = std::clamp(mappings[i].value, mappings[i].minValue, mappings[i].maxValue);
      if (mLastPushedValid[i] && v == mLastPushed[i])
         continue;
      Platform::PluginSetParameter(mHandle, mappings[i].address, v);
      mLastPushed[i] = v;
      mLastPushedValid[i] = true;
   }

   // 6. Read back, so turning a knob in the plugin's own window moves this
   //    node's slider. Rate-limited to two slots per frame rather than all 32:
   //    CookIfNeeded's budget is microseconds, and a mapped control catching up
   //    within a few frames is imperceptible. Gated on the editor actually
   //    being open: with it closed nothing can change the plugin's values
   //    behind the node's back (the read-back exists solely to catch the user
   //    turning a knob in the plugin's own window), so the poll - an XPC round
   //    trip per call for an out-of-process AUv3 - is pure cost otherwise.
   if ((mCookCounter & 1) == 0 && Platform::PluginEditorIsOpen(mHandle))
   {
      for (int probe = 0; probe < 2; probe++)
      {
         mReadbackCursor = (mReadbackCursor + 1) % kMaxMappedParams;
         const int i = mReadbackCursor;
         if (!mappings[i].assigned)
            continue;
         float current = mappings[i].value;
         if (!Platform::PluginGetParameter(mHandle, mappings[i].address, current))
            continue;
         // Only adopt the plugin's value when it disagrees with what we last
         // pushed - otherwise a slider the user is mid-drag on would fight the
         // read-back for a frame every time.
         if (mLastPushedValid[i] && current != mLastPushed[i])
         {
            mappings[i].value = std::clamp(current, mappings[i].minValue, mappings[i].maxValue);
            mLastPushed[i] = mappings[i].value;
         }
      }
   }
}

void AudioPluginNode::VisitParams(ParamVisitor& v)
{
   // Refreshing the plugin's own state here, inside VisitParams, is what makes
   // it save-current rather than save-stale. The direction of the visit isn't
   // observable, but it doesn't need to be: on a save the handle is live and
   // this captures the plugin's real state; on a load (or paste into a fresh
   // node) there is no handle yet and this is a no-op, leaving mPluginState
   // free to be filled in by v.Text below.
   if (mHandle != nullptr && mReady)
      Platform::PluginSaveState(mHandle, mPluginState);

   v.Text("plugin_format", pluginFormat);
   v.Text("plugin_id", pluginId);
   v.Text("plugin_name", pluginName);
   v.Bool("plugin_accepts_notes", mAcceptsNotes);
   v.Bool("plugin_sidechain", mHasSidechain);
   v.Text("plugin_state", mPluginState);
   v.Bool("bypass", bypass);

   // Only the slots up to the highest assigned one are written, with the count
   // first so the load side knows how many to read back. Trailing empty slots
   // carry no information and 32 x 6 unconditional keys per node would bloat
   // every patch that has a plugin in it.
   mMapSlotsParam = HighestAssignedSlot() + 1;
   v.Int("map_slots", mMapSlotsParam);
   const int slotCount = std::clamp(mMapSlotsParam, 0, kMaxMappedParams);

   char name[32];
   for (int i = 0; i < slotCount; i++)
   {
      snprintf(name, sizeof(name), "map%d_assigned", i);
      v.Bool(name, mappings[i].assigned);
      // The address is a 64-bit AUParameterAddress and ParamVisitor has no
      // 64-bit type (INode.h), so it round-trips as a decimal string rather
      // than being silently narrowed through Int or Float.
      snprintf(name, sizeof(name), "map%d_addr", i);
      std::string addr = std::to_string(mappings[i].address);
      v.Text(name, addr);
      mappings[i].address = strtoull(addr.c_str(), nullptr, 10);
      snprintf(name, sizeof(name), "map%d_name", i);
      v.Text(name, mappings[i].displayName);
      snprintf(name, sizeof(name), "map%d_min", i);
      v.Float(name, mappings[i].minValue);
      snprintf(name, sizeof(name), "map%d_max", i);
      v.Float(name, mappings[i].maxValue);
      snprintf(name, sizeof(name), "map%d_value", i);
      v.Float(name, mappings[i].value);
   }
}
