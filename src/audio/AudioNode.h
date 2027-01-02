#pragma once

#include "AudioBuffer.h"
#include "CompensationDelay.h"
#include "MeterRing.h"
#include "NoteEventQueue.h"

#include <atomic>
#include <cstdint>

// Count of Arrangement Timeline Sample re-seeks caused by drift (the node's
// own cursor disagreeing with the timeline by more than its tolerance) rather
// than by a transport jump or a fresh window. Continuous playback must leave
// it at zero; a non-zero delta means a rate mismatch the re-seek is papering
// over. Read by the INFINITE_ARRANGESAMPLETEST fixture.
inline std::atomic<uint64_t> gClipSampleDriftReseeks { 0 };

// Audio-thread interface. ProcessBlock runs on the real-time render thread
// and must obey the standard real-time-safety constraints (Bencina,
// "Real-time audio programming 101" -
// docs/plans/optimization/research-implementation-map.md 1.1):
// no allocation, no locks with unbounded wait, no syscalls, no unbounded
// loops, no dynamic_cast, no std::function/map/string, no GL/ImGui/file
// I/O, no printf.
//
// Reads its input buffer(s) - one per declared input pin, in pin order,
// already fully computed by upstream nodes this block - and writes its own
// output buffer. `inputs[i]` is null when pin i's cable is unconnected; treat
// that as silence, don't skip the write. Never mutates an input buffer and
// never touches any buffer but the ones passed to this call - this replaced
// the old "read + overwrite one shared buffer" contract because that model
// aliases whenever a node has more than one consumer or a node has more than
// one input; see docs/plans/audio/audio-graph-semantics.md §3.
class AudioNode
{
public:
   virtual ~AudioNode()
   {
      delete noteDrain.load(std::memory_order_relaxed);
      delete scopeRing.load(std::memory_order_relaxed);
   }
   virtual void PrepareToPlay(double sampleRate, int maxBlockSize) {}

   // Main thread only. Sample rate this node was last PrepareToPlay'd at, or
   // -1.0 if never. Owned and updated entirely by the RebuildAudioTopology
   // call site (main.cpp) - not touched by PrepareToPlay itself or by any
   // subclass - so it survives exactly as long as this AudioNode instance
   // does and needs no separate lifetime bookkeeping (no global map keyed by
   // pointer that could alias a freed-and-reused address).
   //
   // Exists so a topology rebuild that simply re-includes an already-running
   // node (same sample rate) can skip calling PrepareToPlay on it again.
   // RebuildAudioTopology fires on every cable connect/disconnect and every
   // Arrangement Timeline active-clip change - far more often than "this
   // node just started running" - and nearly every DSP kernel's
   // PrepareToPlay unconditionally calls Reset(), zeroing filter/delay/
   // reverb/compressor state. Doing that to a node that is already live and
   // reachable to an Audio Out produced an audible click/pop on every one of
   // those triggers (cable connect while already routed, spacebar play/
   // pause, timeline scrub) - silent only when nothing was actually wired to
   // an Audio Out, since then the reset state had nowhere audible to reach.
   // A genuine sample-rate change (device switch) still compares unequal and
   // forces a real PrepareToPlay/Reset, which is correct - buffers sized for
   // the old rate are invalid at the new one.
   double preparedForSampleRate = -1.0;

   // Smoothed ProcessBlock time in ms, written by the audio thread only while AudioEngine::SetNodeCostMeasure(true)
   // (the canvas Cook times overlay); read by the main thread.
   std::atomic<float> costMs { 0.0f };

   // ---- output scope ----
   // A folded group's waveform: one peak per kScopeDecimation frames of one output. The main thread makes the
   // ring the first time a box asks for it; until then the audio thread does nothing here.
   static constexpr int kScopeDecimation = 512;
   std::atomic<MeterRing*> scopeRing { nullptr };
   std::atomic<int> scopeOutput { 0 };
   float scopePeak = 0.0f;   // audio thread only
   int scopeFrames = 0;      // audio thread only

   // Audio thread only.
   void TapScope(MeterRing& ring, const AudioBuffer& out, int numFrames)
   {
      for (int i = 0; i < numFrames; i++)
      {
         for (int ch = 0; ch < out.numChannels; ch++)
         {
            const float v = out.channels[ch][i] < 0.0f ? -out.channels[ch][i] : out.channels[ch][i];
            if (v > scopePeak)
               scopePeak = v;
         }
         if (++scopeFrames >= kScopeDecimation)
         {
            ring.Write(&scopePeak, 1);
            scopePeak = 0.0f;
            scopeFrames = 0;
         }
      }
   }

   // ---- group power ----
   // A group switched off fades this node's outputs to silence over
   // blockFadeSeconds (both written by the main thread), so the switch never
   // clicks; once silent the engine stops running the node until the block
   // comes back on, when it fades in the same way.
   std::atomic<float> blockGainTarget { 1.0f };
   std::atomic<float> blockFadeSeconds { 0.01f };
   std::atomic<bool> blockSnap { false };   // jump straight to the target (a node the patch just made)
   float blockGain = 1.0f;   // audio thread only

   // Bypass switch. An audio module stays in the topology when bypassed and the engine
   // crossfades its output into its pass-through input (or silence, for a generator) over
   // kBypassFadeSeconds, so a delay or reverb tail never stops on a step. Once across, the
   // module is not run and is Reset(), so switching it back on starts clean.
   // Written by RebuildAudioTopology (main thread).
   static constexpr double kBypassFadeSeconds = 0.03;
   std::atomic<bool> bypassTarget { false };
   float bypassGain = 0.0f;   // audio thread only: 0 = processed, 1 = bypassed
   int bypassWarmup = 0;      // audio thread only: frames to run unheard before fading back in
   bool bypassSeen = false;   // audio thread only: a new module starts at its switch
   // Audio thread only. A module that was just reset gets its inputs ramped in, or a delay
   // line would echo the hard start back as a click one delay time later.
   float inputGain = 1.0f;
   void StartClean()
   {
      Reset();
      inputGain = 0.0f;
   }

   // A bypassed module passes its input straight through, so it adds no latency.
   int ActiveLatencySamples() const { return bypassTarget.load(std::memory_order_relaxed) ? 0 : LatencySamples(); }

   // Audio thread, before processing: true once the module is bypassed and faded across.
   bool BypassSettled()
   {
      const bool off = bypassTarget.load(std::memory_order_relaxed);
      if (!bypassSeen)
      {
         bypassSeen = true;
         bypassGain = off ? 1.0f : 0.0f;
         inputGain = off ? 0.0f : 1.0f;
      }
      return off && bypassGain >= 1.0f;
   }

   // Audio thread, after processing (or instead of it, once settled). `dry` is the
   // pass-through input, null when the module has none.
   void ApplyBypass(const AudioBuffer* dry, AudioBuffer* const* outputs, int numOutputs, int numFrames, double sampleRate)
   {
      const float target = bypassTarget.load(std::memory_order_relaxed) ? 1.0f : 0.0f;
      if (bypassGain == 0.0f && target == 0.0f)
      {
         bypassWarmup = 0;
         return;
      }
      const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
      const float step = (float)(1.0 / (kBypassFadeSeconds * sr));
      // Coming back on: the kernel was reset, so its first LatencySamples() are silent.
      if (target == 0.0f && bypassGain >= 1.0f && bypassWarmup == 0)
         bypassWarmup = LatencySamples() + 1;
      const float before = bypassGain;
      float g = bypassGain;
      for (int i = 0; i < numFrames; i++)
      {
         if (target > 0.0f)
            g = g + step < 1.0f ? g + step : 1.0f;
         else if (bypassWarmup > 1)
            bypassWarmup--;
         else
            g = g - step > 0.0f ? g - step : 0.0f;
         for (int o = 0; o < numOutputs; o++)
         {
            if (outputs[o] == nullptr)
               continue;
            for (int ch = 0; ch < outputs[o]->numChannels; ch++)
            {
               const float d = (dry != nullptr && dry->numChannels > 0)
                                  ? dry->channels[ch < dry->numChannels ? ch : 0][i] : 0.0f;
               float& v = outputs[o]->channels[ch][i];
               v = g >= 1.0f ? d : v + (d - v) * g;
            }
         }
      }
      bypassGain = g;
      if (g >= 1.0f && before < 1.0f)
      {
         bypassWarmup = 0;
         StartClean();
      }
   }

   // Audio thread, before processing: true once the node's block is off and its fade is done.
   bool BlockSilent()
   {
      if (blockSnap.load(std::memory_order_relaxed) && blockSnap.exchange(false, std::memory_order_acquire))
         blockGain = blockGainTarget.load(std::memory_order_relaxed);
      return blockGain <= 0.0f && blockGainTarget.load(std::memory_order_relaxed) <= 0.0f;
   }

   void ApplyBlockGain(AudioBuffer* const* outputs, int numOutputs, int numFrames, double sampleRate)
   {
      if (blockSnap.load(std::memory_order_relaxed) && blockSnap.exchange(false, std::memory_order_acquire))
         blockGain = blockGainTarget.load(std::memory_order_relaxed);
      const float target = blockGainTarget.load(std::memory_order_relaxed);
      if (blockGain == target && target >= 1.0f)
         return;
      const double fadeFrames = (double)blockFadeSeconds.load(std::memory_order_relaxed) * (sampleRate > 0.0 ? sampleRate : 48000.0);
      const float step = 1.0f / (float)(fadeFrames > 1.0 ? fadeFrames : 1.0);
      float g = blockGain;
      for (int i = 0; i < numFrames; i++)
      {
         g = g < target ? (g + step < target ? g + step : target) : (g - step > target ? g - step : target);
         for (int o = 0; o < numOutputs; o++)
         {
            if (outputs[o] == nullptr || i >= outputs[o]->numFrames)
               continue;
            for (int ch = 0; ch < outputs[o]->numChannels; ch++)
               outputs[o]->channels[ch][i] *= g;
         }
      }
      // Faded out: drop the tail, so switching back on does not splice old audio onto new.
      const bool wentSilent = blockGain > 0.0f && g <= 0.0f;
      blockGain = g;
      if (wentSilent)
         StartClean();
   }

   // The Live screen's fader and pan for a layer: the person's mix, not a value of the patch. Set by the main
   // thread, applied to what this node sends on, ramped over the block. Both 1: nothing is done.
   std::atomic<float> mixLeft { 1.0f }, mixRight { 1.0f };
   float mixNowLeft = 1.0f, mixNowRight = 1.0f;   // audio thread
   void ApplyMix(AudioBuffer* const* outputs, int numOutputs, int numFrames)
   {
      const float l = mixLeft.load(std::memory_order_relaxed), r = mixRight.load(std::memory_order_relaxed);
      if (l == 1.0f && r == 1.0f && mixNowLeft == 1.0f && mixNowRight == 1.0f)
         return;
      for (int o = 0; o < numOutputs; o++)
      {
         if (outputs[o] == nullptr || numFrames <= 0)
            continue;
         for (int ch = 0; ch < outputs[o]->numChannels; ch++)
         {
            const float to = ch == 1 ? r : l, from = ch == 1 ? mixNowRight : mixNowLeft;
            const float step = (to - from) / (float)numFrames;
            for (int i = 0; i < numFrames; i++)
               outputs[o]->channels[ch][i] *= from + step * (float)(i + 1);
         }
      }
      mixNowLeft = l, mixNowRight = r;
   }

   // Must match kAudioMaxNodeInputs (AudioEngine.h) - a static_assert there
   // checks it. Can't reference that constant directly: AudioEngine.h is the
   // one that includes AudioNode.h, not the other way around.
   static constexpr int kMaxInputPins = 32;

   // Main thread only (RebuildAudioTopology, main.cpp). Plugin/effect delay
   // compensation (PDC) state for each of this node's input pins, one
   // CompensationDelay per pin - see CompensationDelay's own comment for why
   // this has to live here, on the persistent AudioNode, rather than inside
   // the AudioTopologyEntry that main.cpp rebuilds from scratch every
   // generation: a fresh, empty CompensationDelay has no "previous state" for
   // Prepare()'s now-idempotent check to compare against, so persistence only
   // works if the SAME object is reused rebuild to rebuild. Same ownership
   // rationale as preparedForSampleRate just above.
   CompensationDelay inputCompensation[kMaxInputPins];
   virtual int AudioOutputCount() const { return 1; }
   virtual void ProcessBlock(const AudioBuffer* const* inputs, int numInputs, AudioBuffer& output) = 0;
   virtual void ProcessBlockMulti(const AudioBuffer* const* inputs, int numInputs,
                                  AudioBuffer* const* outputs, int numOutputs)
   {
      if (numOutputs > 0 && outputs[0] != nullptr)
         ProcessBlock(inputs, numInputs, *outputs[0]);
      for (int i = 1; i < numOutputs; i++)
      {
         if (outputs[i] != nullptr)
         {
            for (int ch = 0; ch < outputs[i]->numChannels; ch++)
               std::fill(outputs[i]->channels[ch], outputs[i]->channels[ch] + outputs[i]->numFrames, 0.0f);
         }
      }
   }
   virtual void Reset() {}

   // Main thread, from the topology rebuild, only for nodes whose INode returns true from
   // KeepsAudioHalfWhenBypassed. Called on every rebuild with the current flag.
   virtual void SetBypassed(bool /*bypassed*/) {}

   // Arrangement Timeline retrigger (main.cpp's RunTopology lookahead pass):
   // requests that this node seek its own playback position back to the
   // start the next time it cooks, without otherwise disturbing its
   // configuration. Called from the audio thread, immediately before the
   // node's own ProcessBlockMulti for that same block - so it must be a
   // lock-free, same-thread-safe request (an atomic flag consumed at the top
   // of ProcessBlock, the way AudioFilePlayerAudioNode::RequestRestart()
   // already works), never a blocking or allocating operation. No-op by
   // default: only node types with their own internal playback position
   // (a sample player, a phase-based generator) need to override it, and a
   // node with none is unaffected by a clip asking to retrigger it.
   virtual void RequestRetrigger() {}

   // Arrangement Timeline per-clip pitch (main.cpp's RunTopology lookahead
   // pass, same call site as RequestRetrigger): overrides the semitone shift
   // this node reads for its *next* cook only, so a node shared by several
   // Audio Clip/Audio Sample windows plays each one at its own pitch instead
   // of one clip's edit changing what every other clip using the same node
   // sounds like. Same audio-thread-safety contract as RequestRetrigger() - a
   // same-thread request consumed at the top of the node's own cook, never
   // blocking or allocating. No-op by default; only a node with its own
   // pitch/varispeed control (a sample player) needs to override it.
   virtual void SetClipPitchOverride(float semitones) { (void)semitones; }

   // Arrangement Timeline Audio Sample position lock (RunTopology, called
   // every block a Sample window overlaps, immediately before this node's own
   // ProcessBlockMulti on the audio thread). `sourceSeconds` is the position
   // in the source file that belongs at this block's FIRST frame - negative
   // when the clip starts later inside the block, beyond the file's end when
   // the box outlasts the audio - and `sourcePerSecond` is how many source
   // seconds elapse per real second (1 unsynced, projectTempo / sampleBpm
   // synced). `force` marks a transport discontinuity (seek, scrub, loop
   // wrap, Play). Pitch is passed alongside rather than through
   // SetClipPitchOverride so a time-preserving implementation can fold it
   // into its stretch ratio. A block with no call runs the node's normal
   // (canvas) playback. No-op by default; only a sample player overrides it.
   virtual void SetClipSamplePosition(double sourceSeconds, double sourcePerSecond, float pitchSemitones, bool force)
   {
      (void)sourceSeconds; (void)sourcePerSecond; (void)pitchSemitones; (void)force;
   }

   // Samples of latency this node's own processing adds (lookahead,
   // oversampling, a hosted plugin's reported latency, ...) at whatever rate
   // it was last PrepareToPlay'd at. 0 (the default) for the overwhelming
   // majority of nodes, which add none. Main thread only - read once per
   // RebuildAudioTopology (main.cpp) to compute each branch's cumulative
   // latency for plugin/effect delay compensation (PDC); never called from
   // ProcessBlock or any other audio-thread path. See AudioEffectRuntime's
   // and AudioPluginAudioNode's overrides.
   virtual int LatencySamples() const { return 0; }

   // True for cycle-breaking audio feedback nodes (Audio Feedback). Topology
   // builders, cycle checks, and --validate treat edges into this node's input
   // as 1-block-delayed back-edges instead of rejecting them as cycles.
   virtual bool IsFeedbackNode() const { return false; }

   // Two-phase feedback latch: invoked at the end of a block after every node
   // in topological order has written its outputs for block N, storing the
   // upstream buffer for playback on block N+1. Zero allocation, lock-free.
   virtual void LatchFeedback(const AudioBuffer* input, int numFrames, int numChannels)
   {
      (void)input; (void)numFrames; (void)numChannels;
   }

   // Preferred channel count this node's output buffer should carry (2 = stereo
   // default; up to kAudioMaxChannels = 8 for per-voice polyphonic FX buses).
   virtual int PreferredOutputChannels() const { return 2; }

   // True when this node processes independent multichannel lanes (up to 8) and
   // should preserve its upstream buffer's channel count instead of downmixing.
   virtual bool SupportsMultichannel() const { return false; }

   // --- note ports (P3a) ---------------------------------------------------
   // Optional; the overwhelming majority of AudioNode subclasses carry no
   // note data and use neither. See docs/plans/audio/P3a-notes-prompt.md
   // "What to build" §1 for the design this implements: rather than a
   // second run-loop or a global note bus, a note-producing node owns its
   // own outbox queue and a note-consuming node is handed a pointer to
   // whichever outbox its note cable resolves to - the topology builder
   // (main.cpp's RebuildAudioTopology) wires that pointer once per rebuild,
   // the same cadence AudioEngine::SetTopology already publishes at. Both
   // sides read/write the queue from inside ProcessBlock, on the audio
   // thread, so this needs no extra synchronisation beyond the queue's own.
   //
   // A node that PRODUCES or forwards note events (Note Sequencer, and any
   // future serial note processor) overrides NoteOutbox() to return a
   // pointer to its own NoteEventQueue member, allocated at construction -
   // never on the audio thread mid-block.
   virtual NoteEventQueue* NoteOutbox() { return nullptr; }

   // Same, for a node with more than one note output (Note Router - see
   // NoteCable::GetOutputSlot()). Defaults to the single-outbox case so every
   // other producer is unaffected.
   virtual NoteEventQueue* NoteOutbox(int /*outputSlot*/) { return NoteOutbox(); }

   // Call right after PrepareToPlay. A note source's PrepareToPlay forgets the
   // note it was holding without sending its note-off; this tells every
   // consumer of its outboxes to release what it still has open from it.
   static constexpr int kMaxNoteOutSlots = 4; // Note Router's 1->4 is the widest
   void NoteOutboxesRestarted()
   {
      NoteEventQueue* seen[kMaxNoteOutSlots] = {};
      for (int slot = 0; slot < kMaxNoteOutSlots; slot++)
      {
         NoteEventQueue* q = NoteOutbox(slot);
         if (q == nullptr)
            continue;
         bool dup = false;
         for (int k = 0; k < slot; k++)
            dup = dup || seen[k] == q;
         seen[slot] = q;
         if (!dup)
            q->ProducerRestarted();
      }
   }

   // A node that CONSUMES note events (Oscillator's note input, Wavetable's,
   // ...) overrides SetNoteInbox(), called once by the topology builder with
   // a pointer to its upstream producer's outbox plus the cursor id that
   // outbox's NoteEventQueue::RegisterConsumer() assigned this consumer, or
   // nullptr/-1 if this node's note pin isn't connected this generation. The
   // outbox can be shared by several consumers (one note source fanned out
   // to multiple synths) - each gets its own cursor so one consumer draining
   // events can never starve another; consumers must pop with
   // `inbox->Pop(cursor, ...)`, never the cursor-less form. The pointer is
   // valid for the lifetime of the topology generation it was set under -
   // AudioEngine's existing one-generation-retire discipline (see
   // AudioEngine.h) already guarantees the producer outlives any in-flight
   // callback using it.
   virtual void SetNoteInbox(NoteEventQueue* inbox, int cursor) { (void)inbox; (void)cursor; }

   // Slot-aware inbox setter for a note consumer with more than one note
   // input (currently only Note Merge, which overrides this). Every other
   // consumer exposes exactly ONE note pin, so whichever slot the topology
   // builder calls with is that pin - forward unconditionally, never
   // `if (inputSlot == 0)`.
   //
   // The slot number is NOT always 0: a node whose slot 0 is an audio input
   // puts its note pin at slot 1 (AudioPluginNode, WaveTerrainNode,
   // ImageSpectralSynthNode). Gating this forward on slot 0 silently dropped
   // their inbox - the override was never called, mNoteInbox stayed nullptr,
   // and the node was mute no matter what was wired into it. That is exactly
   // how VST3/AU instruments lost their note input; do not reintroduce it.
   //
   // Forwarding every slot is safe because the builder only calls this for
   // slots where NoteInputSlot(slot) is non-null (see RebuildAudioTopology's
   // note pass in main.cpp) - a node never sees a slot it doesn't expose.
   virtual void SetNoteInbox(int inputSlot, NoteEventQueue* inbox, int cursor)
   {
      (void)inputSlot;
      SetNoteInbox(inbox, cursor);
   }

   // Upper bound on how many note-input slots any AudioNode exposes - mirrors
   // main.cpp's own kMaxNoteSlots (NoteMergeNode's 4-way fan-in is the
   // widest today). Defined here, not in main.cpp, so appliedInbox/
   // appliedCursor below can be fixed-size arrays and AudioEngine's
   // note-wiring apply pass can size against the same constant without a
   // main.cpp include; main.cpp's own kMaxNoteSlots is just this value.
   static constexpr int kMaxNoteSlots = 4;

   // Owning-thread-only (see AudioEngine::ApplyNoteWiringIfNew): the wiring
   // this node is ACTUALLY running right now, as of the last ApplyNoteInbox()
   // call - as opposed to what RebuildAudioTopology last *described* into
   // AudioTopology::noteWires, which can be a generation or more ahead of
   // what the audio thread has caught up to applying. ApplyNoteWiringIfNew
   // reads this to decide whether a rewired consumer should carry its read
   // cursor over (same producer/slot, just a new cursor id) or start fresh
   // at the producer's current tail (nothing here yet, or a different
   // producer). nullptr/-1 = "nothing applied to this slot yet", matching an
   // unconnected pin.
   NoteEventQueue* appliedInbox[kMaxNoteSlots] = {};
   int appliedCursor[kMaxNoteSlots] = { -1, -1, -1, -1 };
   NoteHeld noteHeld[kMaxNoteSlots];

   // Owning-thread-only (same rule as appliedInbox above - called only from
   // AudioEngine::ApplyNoteWiringIfNew, never from RebuildAudioTopology
   // directly any more). Records the wiring this node is now running, then
   // forwards to the ordinary slot-aware virtual so subclasses get the exact
   // same SetNoteInbox(slot, inbox, cursor) callback they always have -
   // ApplyNoteInbox is purely the bookkeeping RebuildAudioTopology's direct
   // mutation used to skip.
   // `muted`: the module is bypassed but its note cable is connected. It stays note-driven on
   // the empty drain queue; with no inbox at all a synth free-runs.
   void ApplyNoteInbox(int slot, NoteEventQueue* inbox, int cursor, bool muted = false)
   {
      if (slot < 0 || slot >= kMaxNoteSlots)
         return;
      // A different source (or none): every note the old one left open gets
      // its note-off on this slot's next Pop - see NoteHeld.
      if (appliedInbox[slot] != nullptr && appliedInbox[slot] != inbox)
         noteHeld[slot].SourceChanged();
      // A newly read source starts caught up with its restarts; the same
      // source keeps the count it had, so a restart between generations
      // still releases (NoteEventQueue::Pop).
      if (inbox != nullptr && appliedInbox[slot] != inbox)
         noteHeld[slot].restartEpoch = inbox->RestartEpoch();
      if (inbox != nullptr)
         inbox->SetCursorTracker(cursor, &noteHeld[slot]);
      appliedInbox[slot] = inbox;
      appliedCursor[slot] = cursor;
      noteDraining[slot] = false;
      noteMuted[slot] = muted;
      // No source left (the producer was deleted or the cable pulled) but
      // note-offs still owed: read them from the empty drain queue for a block,
      // then FinishNoteDrain drops the slot to nullptr, so a synth that free-runs
      // without a note input behaves exactly as before.
      NoteEventQueue* drain = noteDrain.load(std::memory_order_acquire);
      if (inbox == nullptr && drain != nullptr && (muted || noteHeld[slot].numPending > 0))
      {
         drain->SetCursorTracker(slot, &noteHeld[slot]);
         noteDraining[slot] = true;
         noteDrainingAny = true;
         SetNoteInbox(slot, drain, slot);
         return;
      }
      SetNoteInbox(slot, inbox, cursor);
   }

   // Owning-thread-only, after this node's block: a draining slot whose
   // note-offs have all been read goes back to no inbox.
   void FinishNoteDrain()
   {
      if (!noteDrainingAny)
         return;
      noteDrainingAny = false;
      for (int slot = 0; slot < kMaxNoteSlots; slot++)
      {
         if (!noteDraining[slot] || noteMuted[slot])
            continue;
         if (noteHeld[slot].numPending > 0)
         {
            noteDrainingAny = true;
            continue;
         }
         noteDraining[slot] = false;
         SetNoteInbox(slot, nullptr, -1);
      }
   }

   // Audio thread, for a block this node is not run (its group is switched
   // off and faded out, AudioEngine's BlockSilent skip): keep every note
   // slot caught up with its producer without playing anything - see
   // NoteEventQueue::Skip. A draining slot reads the node's own empty queue
   // and is left alone; its owed note-offs wait in NoteHeld.
   void SkipNoteInput()
   {
      for (int slot = 0; slot < kMaxNoteSlots; slot++)
         if (!noteDraining[slot] && appliedInbox[slot] != nullptr)
            appliedInbox[slot]->Skip(appliedCursor[slot]);
   }

   // Main thread, from the topology build, before the generation that can
   // first need it is published: the empty queue FinishNoteDrain's slots read.
   // Set once and kept for the node's life.
   void EnsureNoteDrain()
   {
      if (noteDrain.load(std::memory_order_relaxed) != nullptr)
         return;
      auto* q = new NoteEventQueue();
      for (int i = 0; i < kMaxNoteSlots; i++)
         q->RegisterConsumer();
      noteDrain.store(q, std::memory_order_release);
   }

private:
   std::atomic<NoteEventQueue*> noteDrain { nullptr };
   bool noteDraining[kMaxNoteSlots] = {};
   bool noteMuted[kMaxNoteSlots] = {};
   bool noteDrainingAny = false;
};
