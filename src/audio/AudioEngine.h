#pragma once

#include <atomic>
#include <memory>
#include <cstdint>
#include <string>
#include <vector>

#include "AudioBuffer.h"
#include "AudioCaptureRing.h"
#include "LiveTap.h"
#include "ClipPeakRing.h"
#include "AudioNode.h"
#include "AudioWorkerPool.h"
#include "CompensationDelay.h"
#include "Metronome.h"
#include "SamplePreviewPlayer.h"
#include "StudioLoopPlayer.h"
#include "../core/BenchReport.h"

// Ceilings shared by the topology builder (main.cpp's RebuildAudioTopology)
// and the engine's buffer pool. kAudioMaxNodeInputs is Mixer's 32-in ceiling
// (docs/plans/audio/audio-graph-semantics.md §2); kAudioMaxBlockFrames/
// kAudioMaxChannels bound the fixed-capacity pooled buffers so allocation
// happens only when a topology is built (main thread), never inside a real
// device callback - generous enough that no real block size/channel count
// should ever exceed them. A block that somehow does gets truncated to the
// cap rather than overrunning a pooled buffer - see AudioEngine::RunTopology.
constexpr int kAudioMaxNodeInputs = 32;
constexpr int kAudioMaxNodeOutputs = 12;
constexpr int kAudioMaxBlockFrames = 4096;
constexpr int kAudioMaxChannels = 8;

enum AudioStageId : int
{
   kAudioStageSynths = 0,
   kAudioStageFilter,
   kAudioStageShaper,
   kAudioStageDelay,
   kAudioStageReverb,
   kAudioStageDynamics,
   kAudioStageMixer,
   kAudioStageOther,
   kAudioStageCount
};

inline const char* AudioStageName(int stageId)
{
   static const char* kNames[] = {
      "synths",
      "filter",
      "shaper",
      "delay",
      "reverb",
      "dynamics",
      "mixer",
      "other"
   };
   if (stageId >= 0 && stageId < kAudioStageCount)
      return kNames[stageId];
   return "other";
}

// One node's place in a topological ordering: which pooled buffer(s) it
// reads (by index into the owning AudioTopology's buffer pool; -1 = that pin
// is unconnected, read as silence) and which pooled buffer it writes its own
// output into. See docs/plans/audio/audio-graph-semantics.md §3.
struct AudioTopologyEntry
{
   AudioTopologyEntry()
   {
      for (int& i : inputBufferIndices)
         i = -1;
   }
   AudioNode* node = nullptr;
   int inputBufferIndices[kAudioMaxNodeInputs];
   int numInputs = 0;
   int outputBufferIndices[kAudioMaxNodeOutputs] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
   int numOutputs = 1;
   int outputBufferIndex = -1; // primary output buffer (mirrors outputBufferIndices[0] for backwards compatibility)
   // For cycle-breaking Audio Feedback nodes: pooled buffer index latched at
   // the end of each block for playback on the next block (-1 for normal nodes).
   // Kept separate from inputBufferIndices so BuildSchedule and PDC treat the
   // back-edge as broken (1-block latency).
   int feedbackInputBufferIndex = -1;
   // A note producer/processor/consumer that needs no device to do its job
   // (Random Note, Sequencer, Note to CV, ...). PumpNoteNodesWithoutDevice runs
   // just these while no audio device is open.
   bool noteOnly = false;
   int stageId = kAudioStageOther;
   // The input pin a bypassed module passes through (AudioNode::ApplyBypass), -1 for none.
   int bypassInput = -1;
   int partSlot = -1; // its lane in PartTap, set on the audio thread with the note wiring
   bool pinned = false;   // the person put it on the live screen: it gets a lane whatever feeds it

   // Plugin/effect delay compensation (PDC): per input pin, the pin's source
   // branch needs a CompensationDelay so every pin merging into this node
   // arrives sample-aligned - RebuildAudioTopology (main.cpp) computes each
   // branch's cumulative latency and, for a multi-input node whose connected
   // pins carry different cumulative latencies, prepares the shallower pins'
   // delay to make up the difference; a pin whose branch is already the
   // slowest (or the node has only one connected pin) gets an inactive
   // (0-sample, unallocated) one. RunTopology applies these before handing
   // the node its inputs - see its comment.
   //
   // Lives on `node` itself (AudioNode::inputCompensation), NOT as a value
   // here: `order` is rebuilt from scratch every RebuildAudioTopology call,
   // so a CompensationDelay stored directly in this struct would lose its
   // in-flight ring contents (and the audio passing through it would click)
   // on every single rebuild, even when the delay amount never changed. See
   // AudioNode::inputCompensation's comment.
};

static_assert(AudioNode::kMaxInputPins == kAudioMaxNodeInputs,
              "AudioNode::inputCompensation must have one slot per AudioTopologyEntry input pin");

// One arrangement clip's slot in musical time, as the audio thread sees it.
// Beats, not seconds: a tempo change must not move a clip's onset, and
// Transport::Beats() is the one position both the UI and the audio callback
// agree on (see Transport's tempo-staging comment). Allocated on the main
// thread into AudioTopology::clipWindows and published with the topology, so
// the audio thread never allocates and never frees - the array dies with the
// ProcessList through the mRetiring/DrainRetired path.
struct ClipWindow
{
   // Which clip this window belongs to, so the audio thread can label the
   // waveform buckets it measures (WP8). Never dereferenced - it is an id,
   // and the model it indexes lives on the main thread.
   uint64_t clipId     = 0;
   // Hash of the clip fields the waveform cache is keyed on (src, output,
   // start, length), carried through to every ClipPeak this window produces
   // so the main thread can reject buckets measured under a stale shape.
   uint64_t shape      = 0;
   double startBeat    = 0.0;
   double endBeat      = 0.0;   // exclusive
   double fadeInBeats  = 0.0;
   double fadeOutBeats = 0.0;
   float  gain         = 1.0f;  // clip gain, linear (lane gain is on the terminal)
   // Clip pan, as per-channel gains (Mixer's equal-power law, unity - both
   // 1.0 - at centre), multiplied with the terminal's own lanePanL/R at
   // apply time. Channels past the second are left alone. A sample-dropped
   // audio clip's own `pan` field (Arrange::Clip::pan); every other clip
   // stays at the default (no additional pan beyond the lane's).
   float  panL         = 1.0f;
   float  panR         = 1.0f;
   // True when the previous / next window on the same terminal abuts this one
   // exactly. An abutting edge is not a discontinuity - the same node's output
   // runs straight through it - so the declick ramp is skipped there, which is
   // what keeps two adjacent clips of one node sounding like one take instead
   // of dipping every boundary.
   bool   abutsPrev    = false;
   bool   abutsNext    = false;
   bool   retrigger    = true;
   // Semitones, for any Audio Clip or Audio Sample window (Video windows leave
   // this at 0). Pushed to the terminal's sourceNode every block this window
   // is active (see RunTopology) rather than written onto the node itself:
   // the node can be shared by several clips, and a node member would make
   // one clip's pitch edit audible on all of them.
   float  pitch        = 0.0f;
   // True only for an Audio Sample window (Arrange::Clip::sampleDropped) -
   // mirrors the model field so RunTopology's exact-seek lookahead can gate
   // on it without touching the model from the audio thread. A live Audio
   // Clip window leaves this false: it stays onset-only retrigger, ramping
   // up like a real instrument the way the user expects "only clips are
   // supposed to be live" to mean.
   bool   sampleDropped = false;
   // Audio-Sample-only (0 / false for every other window). The source is a
   // pure function of the timeline, recomputed every block from the CURRENT
   // project tempo (tempo edits do not rebuild the topology):
   //   source seconds at beat b = sourceOffsetSeconds + (b - startBeat) * 60 / effBpm
   //   effBpm = syncToTempo ? sampleBpm : projectTempo
   // i.e. a synced Sample time-stretches by projectTempo / sampleBpm, an
   // unsynced one plays at native speed. See RunTopology and
   // AudioNode::SetClipSamplePosition. The arrange panel's static waveform
   // uses the same formula (ArrangeSampleSourceBpm in main.cpp).
   float  sampleBpm    = 0.0f;
   float  origBpm      = 0.0f;  // detected tempo, display only - never read by the audio thread
   bool   syncToTempo  = false;
   // Where in the source this window's box begins (a split/trimmed Sample).
   float  sourceOffsetSeconds = 0.0f;
   // The clip's speed, signed: source seconds per timeline second, negative
   // when the clip plays backwards. Multiplies both the source position and
   // the rate handed to the source node. 1 = unchanged.
   float  speed = 1.0f;
};

// One connected Audio Out: the pooled buffer its source writes into, and
// (unconditionally) that Audio Out's own capture ring - RunTopology writes
// into it whenever the ring's own `enabled` flag is set, so starting/
// stopping a recording needs no topology rebuild.
struct AudioTerminal
{
   int bufferIndex = -1;
   AudioCaptureRing* capture = nullptr;

   // Linear gain applied when this terminal is summed into the device
   // buffer - 1.0 for every ordinary canvas Audio Out. Arrangement
   // Timeline's Timeline Strict mode is the one producer of terminals with
   // gain != 1.0, one per active clip, carrying that clip's own gainDb.
   float gain = 1.0f;

   // False when an earlier canvas terminal already sums this same pooled
   // buffer into the device (one source wired to both an Audio Out and an
   // Output, or to two Audio Outs). The device mix counts a source once; this
   // terminal still writes its own capture ring, so a recording is unchanged.
   bool mixToDevice = true;

   // A live-monitoring Audio Out: skipped by terminal-level delay compensation, so it is neither
   // delayed to match a slower terminal nor counted when finding the slowest one.
   bool live = false;

   // Arrangement Timeline clip scheduling. `numWindows > 0` marks this as a
   // timeline terminal: [windowOffset, windowOffset + numWindows) indexes
   // AudioTopology::clipWindows, sorted by startBeat and non-overlapping (one
   // terminal is one lane, and WP1's model invariant forbids overlap on a
   // lane). RunTopology walks them with `windowCursor` rather than searching,
   // so a block costs O(1) amortized no matter how long the arrangement is.
   //
   // This replaced a single fadeClipStart/Length pair rebuilt at every clip
   // boundary: carrying the WHOLE lane's windows is what lets one rebuild
   // cover the entire arrangement, so a second clip of the same node is no
   // longer silent and an onset no longer waits for a UI frame.
   int   windowOffset = -1;
   int   numWindows   = 0;
   // The clip's own source node (main.cpp's RebuildAudioTopology resolves it
   // from srcUid the same way it resolves `bufferIndex` above), so
   // RunTopology's retrigger lookahead can call RequestRetrigger() on the
   // right instance before it cooks. Null for a canvas Audio Out terminal -
   // only Arrangement Timeline terminals (numWindows > 0) ever set it.
   AudioNode* sourceNode = nullptr;
   // Names the timeline lane's terminal across topology rebuilds (0 = none), so RunTopology
   // can ramp its gain and pan from where the previous generation left them.
   uint64_t rampKey = 0;
   float laneGain     = 1.0f;   // the lane's own gain, multiplied with each window's
                                // (0 for a muted / solo-silenced lane: still scheduled,
                                // so its live waveform keeps drawing)
   // The lane's pan, as per-channel gains (Mixer's equal-power law, unity at
   // centre). Channels past the second are left alone.
   float lanePanL     = 1.0f;
   float lanePanR     = 1.0f;
   // Audio-thread scratch, not configuration: the index of the window the
   // last block left off at. Monotonic forward, reset to 0 whenever the
   // position moves backwards (a seek or a loop wrap).
   mutable int windowCursor = 0;

   // Same PDC role as AudioNode::inputCompensation, one level up: when more
   // than one Audio Out (or one Audio Out among several) feeds the device
   // buffer with different cumulative latency, each terminal but the
   // slowest gets a compensating delay so RunTopology's unconditional sum
   // lands every terminal sample-aligned. Inactive for the common case of
   // one terminal, or several with equal (usually zero) latency.
   //
   // Only actually used when both `capture` and `externalCompensation` are
   // null - a value here is rebuilt fresh every generation and would click on
   // every rebuild if it were the one driving a long-lived terminal.
   CompensationDelay compensation;

   // A main-thread-owned CompensationDelay that outlives this generation, for
   // terminals that have no AudioCaptureRing to hang one off. Timeline clip
   // terminals use it: their PDC state has to survive a rebuild (an edit on an
   // unrelated lane rebuilds everything), and the owning map in main.cpp only
   // drops an entry once CompletedGeneration() has passed the generation that
   // stopped referencing it. Null for every canvas terminal.
   CompensationDelay* externalCompensation = nullptr;

   // Audio-thread scratch for the live waveform (WP8), not configuration:
   // the bucket currently being accumulated and its running min/max. Flushed
   // into AudioEngine::ClipPeaks() when the playhead crosses into the next
   // bucket, so a bucket is only ever published once it is complete.
   mutable uint64_t peakClipId = 0;
   mutable uint64_t peakShape  = 0;
   mutable int      peakBucket = -1;
   mutable float    peakMin    = 0.0f;
   mutable float    peakMax    = 0.0f;
};

// Marks every canvas terminal whose pooled buffer an earlier canvas terminal
// already sums into the device, so the device mix counts a source once. Call
// after the terminal list is complete; capture rings are unaffected.
inline void MarkDuplicateDeviceTerminals(std::vector<AudioTerminal>& terminals)
{
   for (size_t i = 0; i < terminals.size(); i++)
   {
      terminals[i].mixToDevice = true;
      if (terminals[i].numWindows > 0)
         continue;
      for (size_t k = 0; k < i; k++)
         if (terminals[k].numWindows == 0 && terminals[k].mixToDevice && terminals[k].bufferIndex == terminals[i].bufferIndex)
         {
            terminals[i].mixToDevice = false;
            break;
         }
   }
}

// A full audio-thread topology: nodes in a valid topological order (sources
// before consumers - AudioEngine::Process relies on this, it does not sort),
// plus which pooled buffers get summed into the device's own output each
// block (one per connected Audio Out node). Built on the main thread by
// walking the editor graph's audio cables; consumed only by
// AudioEngine::Process/ProcessOffline via RunTopology.
// One note producer's outbox as this generation's topology sees it: how many
// consumers are wired to it, so AudioEngine::ApplyNoteWiringIfNew knows how
// many cursor ids to adopt on it. Described by RebuildAudioTopology (main.cpp),
// applied by AudioEngine on whichever thread owns the ProcessList - see
// NoteWire below and AudioNode::ApplyNoteInbox's comment for why this is a
// description, not a mutation, at build time.
struct NoteOutboxPlan
{
   NoteEventQueue* queue = nullptr;
   int consumerCount = 0;
};

// One note-consuming slot's wiring, as described by RebuildAudioTopology:
// `consumer` should end up with `inbox`/`cursor` applied to `slot` once
// AudioEngine::ApplyNoteWiringIfNew runs. inbox == nullptr / cursor == -1
// means an unconnected slot - main.cpp pushes one of these for EVERY slot a
// node exposes, connected or not, so a slot that was wired last generation
// and got disconnected still gets a call this generation that clears it;
// see RebuildAudioTopology's note-pass comment for the stale-pointer bug
// that rule prevents.
struct NoteWire
{
   AudioNode* consumer = nullptr;
   int slot = 0;
   NoteEventQueue* inbox = nullptr;
   int cursor = -1;
   bool muted = false; // bypassed consumer with a connected cable, see ApplyNoteInbox
};

struct AudioTopology
{
   std::vector<AudioTopologyEntry> order;
   std::vector<AudioTerminal> terminalBufferIndices;
   // Backing store for every timeline terminal's window range. One flat array
   // rather than a vector per terminal so the whole schedule is a single
   // allocation, and so terminals index into it (an index survives this
   // vector being moved into the ProcessList; a pointer taken while it was
   // still being filled would not).
   std::vector<ClipWindow> clipWindows;
   int numBuffers = 0; // buffer indices used across `order` span [0, numBuffers)
   // Optional per-buffer channel count when any node emits >2 channels (e.g.
   // FieldSynth polyOut). Empty for standard stereo graphs (zero overhead).
   std::vector<int> bufferChannels;
   // Indices into `order` of cycle-breaking feedback nodes latched in Phase 2
   // at the end of every RunTopology call. Empty when no feedback nodes exist.
   std::vector<int> feedbackEntries;
   // Latency of the summed output after PDC: every non-live terminal lands
   // this many samples behind its source. An offline render drops this many
   // leading samples so a bounce through a latent node starts on time.
   int outputLatencySamples = 0;

   // Note-port wiring, DESCRIBED here by RebuildAudioTopology (main.cpp) and
   // APPLIED by AudioEngine::ApplyNoteWiringIfNew - never mutated directly by
   // the topology builder any more. See "Note cursors are rewired on live
   // nodes while the audio thread runs them" (the stuck-note race this
   // replaced): RebuildAudioTopology runs on the main thread while the audio
   // callback can still be executing the PREVIOUS ProcessList over the SAME
   // AudioNode objects, so main.cpp must never call ResetConsumers/
   // RegisterConsumer/SetNoteInbox on a live node directly - only whichever
   // thread actually owns a given ProcessList generation may mutate the
   // nodes (and the NoteEventQueues) that generation reaches.
   std::vector<NoteOutboxPlan> noteOutboxes;
   std::vector<NoteWire> noteWires;
};

// Owns the audio device connection and runs a DAG of AudioNodes, each over
// its own pooled output buffer, per block. See
// docs/plans/audio/audio-graph-semantics.md §3.
class AudioEngine
{
public:
   static AudioEngine& Instance();

   bool Start(std::string& outError);
   void Stop();

   // Main thread only, before Start(): device/rate/buffer to request from
   // Platform::AudioDeviceOpen. 0 / 0.0 mean "system default" / "device's
   // current setting" - see Platform::AudioDeviceOpen's doc comment.
   void SetRequestedDevice(uint32_t deviceId) { mRequestedDeviceId = deviceId; }
   void SetRequestedSampleRate(double sampleRate) { mRequestedSampleRate = sampleRate; }
   void SetRequestedBufferFrames(int frames) { mRequestedBufferFrames = frames; }

   // Main thread only. Allocates this generation's pooled output buffers
   // (fixed-capacity, kAudioMaxChannels x kAudioMaxBlockFrames each - no
   // audio-thread allocation) and atomically publishes the topology; the
   // previous generation (nodes' pointers AND its buffer pool) is retired
   // (not freed) until the NEXT call to SetTopology, guaranteeing the audio
   // thread has finished any in-flight callback against it before it's
   // deleted - a topology swap happens at user-interaction rate (patching
   // cables), not per block, so this one-generation grace window is cheap
   // and sufficient.
   void SetTopology(AudioTopology topology);
   // Show-set switch (v0.6 2.35), main thread. The next SetTopology keeps
   // the list playing now as a tail instead of retiring it: the tail plays
   // on at full level and the new list stays silent until `switchBeat`
   // (the transport's beat; < 0 = the next block, and a stopped transport
   // switches at once), then the new list sounds within 5 ms and the tail
   // fades out over `fadeFrames` (equal power). Ignored with no device
   // open. While a tail plays, CompletedGeneration() holds at its
   // generation so the nodes it runs are not freed under it.
   void ArmTail(double switchBeat, int fadeFrames);
   void DisarmTail();
   bool TailActive() const { return mTail.load(std::memory_order_acquire) != nullptr || mTailArmed; }
   // The beat the last show-set switch actually sounded on (-1 = none yet).
   double LastSwitchBeat() const { return mLastSwitchBeat.load(std::memory_order_relaxed); }
   bool SwitchLanded() const { return mSwitchLanded.load(std::memory_order_acquire); }
   // Test probe: the quietest block peak since the reset (device output).
   void ResetBlockPeakFloor()
   {
      mBlockPeakFloor.store(1e9f, std::memory_order_relaxed);
      mBlockPeakCeil.store(0.0f, std::memory_order_relaxed);
   }
   // Test probe: the loudest block peak since the same reset (panic must leave 0).
   float BlockPeakCeil() const { return mBlockPeakCeil.load(std::memory_order_relaxed); }
   float BlockPeakFloor() const { return mBlockPeakFloor.load(std::memory_order_relaxed); }

   // outputLatencySamples of the last published topology (main thread).
   int OutputLatencySamples() const { return mOutputLatencySamples.load(std::memory_order_relaxed); }

   double SampleRate() const;

   // Audio threads for the graph (v0.6 2.24): 0 = Auto (one per core), 1 =
   // the audio thread alone, N = exactly N. Independent branches (tracks,
   // the synths under a Mixer) then run in parallel; the output is
   // bit-identical to one thread. INFINITE_AUDIO_THREADS=N overrides the
   // setting. Main thread; applies from the next published topology.
   void SetAudioThreads(int threads);
   // Threads the next block will run on (1 = serial).
   int AudioThreadsInUse() const;

   // Per-node ProcessBlock timing for the Cook times overlay. Off: the audio thread does nothing extra.
   void SetNodeCostMeasure(bool on) { mNodeCostOn.store(on, std::memory_order_relaxed); }
   // The time one callback block has to finish in (frames / rate), ms; 0 before the first callback.
   float BlockBudgetMs() const { return mBlockBudgetMs.load(std::memory_order_relaxed); }

   // Xruns, split by where the evidence comes from. XrunCount() is the one
   // number to gate on: deadline misses + OS-reported overloads. Callback
   // gaps are the old wall-clock heuristic, kept for information only - a
   // late callback is not by itself a dropout, so it is never counted as one.
   //  - deadline: blocks whose RunTopology + preview took >= the block period
   //    (the same topologyMs the cb_load meter uses). Identical on all three
   //    platforms.
   //  - os: the device said it under-ran. macOS: kAudioDeviceProcessorOverload.
   //    Windows: WASAPI padding already 0 when a buffer is about to be
   //    written. Linux: miniaudio reports nothing, so this stays 0 there.
   //  - gaps: wall-clock gap between callbacks > kXrunGapMultiplier x period.
   // All four are per engine run: Stop() resets them together.
   struct XrunCounts
   {
      uint64_t deadline = 0;
      uint64_t os = 0;
      uint64_t gaps = 0;
      uint64_t Total() const { return deadline + os; }
   };
   uint64_t XrunCount() const;
   uint64_t XrunDeadlineCount() const;
   uint64_t XrunOsCount() const;
   uint64_t CallbackGapCount() const;
   XrunCounts Xruns() const;

   // Master output over full scale (|sample| > 1.0), which the device and every
   // integer file format hard-clip. Counted on each finished block, live
   // (after the preview and metronome) and offline. MasterOverPeak() is the
   // largest sample of the most recent block that went over;
   // MasterOverPeakHold() is the largest since ResetMasterOverPeakHold()
   // (a render resets it at its start, so its notice names the worst peak
   // of the take, not the last one).
   uint64_t MasterOverSamples() const;
   // Outcome window for the agent's `check`: device output since the last ResetCheckWindow (main thread).
   // The reset lands on the audio thread at its next block; resetLanded says whether it has yet.
   struct CheckWindow
   {
      bool resetLanded = false;
      float peak = 0.0f;
      float rms = 0.0f;
      uint64_t samples = 0; // channel samples counted (frames x up to 2 channels)
      uint64_t nonFinite = 0;
      uint64_t over = 0; // samples above full scale
   };
   void ResetCheckWindow();

   // What was actually played, the last seconds of it.
   const LiveTap& Live() const { return mLiveTap; }
   // One node's own output, kept whole, for the live screen to record a single layer.
   // One node's own output, for recording a single layer.
   const LiveTap& Tapped() const { return mNodeTap; }
   void SetTapped(const AudioNode* node) { mTappedNode.store(node, std::memory_order_relaxed); }
   // The live screen's mute and solo: these nodes send silence on. Their own picture and recording stay.
   static constexpr int kSilenced = 32;
   void SetSilenced(const AudioNode* const* nodes, int count)
   {
      for (int i = 0; i < kSilenced; i++)
         mSilenced[i].store(i < count ? nodes[i] : nullptr, std::memory_order_relaxed);
   }
   CheckWindow ReadCheckWindow() const;
   float MasterOverPeak() const;
   float MasterOverPeakHold() const;
   void ResetMasterOverPeakHold();

   // Called by the platform audio backend when the device itself reports an
   // overload/underrun (macOS kAudioDeviceProcessorOverload listener, Windows
   // render loop). Bumps the "os" counter only. May land on an arbitrary
   // OS-managed thread, so this must stay atomic-only: no locks, no
   // allocation, nothing that touches main.cpp UI state.
   void NotifyProcessorOverload();

   // True unless the engine believes it should be producing audio
   // (SampleRate() > 0) but no render callback has actually landed recently
   // enough to justify that belief. Deliberately not the same signal as the
   // xrun heuristic in Process(): that one compares the wall-clock gap
   // BETWEEN two successive callbacks, so a dead engine - which produces
   // ZERO further callbacks - gives it nothing to compare and it stays
   // silent forever. This instead compares "now" against the last callback
   // (or Start(), before the first one has arrived) from the outside, on
   // whatever thread polls it - see
   // docs/plans/optimization/prompts/02-device-change-and-wake-recovery.md.
   bool IsAlive() const;

   // Fraction of the block's real-time deadline spent inside RunTopology on
   // the last callback (1.0 == used the entire budget before the next block
   // is due). Smoothed with a one-pole filter on the audio thread so the
   // main-thread HUD reads a stable number rather than a spiky per-block one.
   double LastBlockLoad() const;

   // Raw (unsmoothed) per-block load-fraction history, for the INFINITE_BENCH
   // suite's cb_load p50/p99/max (see BenchReport.h) - LastBlockLoad()'s
   // one-pole smoothing is right for a HUD readout but hides exactly the
   // spikes a percentile is meant to catch. Always collecting (every
   // Process() call pushes one atomic store) rather than gated behind a
   // bench flag - the cost is one relaxed atomic store per block, same order
   // as the existing xrun/load-fraction bookkeeping right next to it, so
   // there is nothing to save by making it conditional.
   Bench::AudioLoadRing& RawLoadHistory() { return mRawLoadHistory; }
   Bench::AudioLoadRing& StageLoadHistory(int stageId)
   {
      if (stageId >= 0 && stageId < kAudioStageCount)
         return mStageLoadHistory[stageId];
      return mStageLoadHistory[kAudioStageOther];
   }
   void ResetStageLoadHistory()
   {
      for (auto& r : mStageLoadHistory)
         r.Reset();
   }

   // Main thread only: drains MeterRing, pushes any pending ParamMailbox
   // writes queued by node UI this frame. Does no DSP - see the two-object
   // rule in the plan doc. Real INode integration (calling this from
   // CookIfNeeded) is P3's job; the DSPTEST harness calls it directly.
   void PumpMainThread();

   // Main thread, once a frame. While no audio device is open (Start Audio is
   // off) nothing calls ProcessBlock, so note generators and note-driven
   // modulators would sit frozen. This runs only the topology's note-only
   // nodes, in order, in small blocks against the wall-clock-driven transport,
   // so notes and the CV they drive behave the same with audio off. A no-op
   // whenever a device (or an offline render) owns the graph.
   void PumpNoteNodesWithoutDevice();

   // Main thread only, and only meaningful while no audio device is open
   // (mDeviceOpen false): applies the note wiring the topology just
   // published to the actual AudioNode objects immediately, on this thread,
   // rather than waiting for the next PumpNoteNodesWithoutDevice() tick or a
   // device callback that will never come. Safe specifically BECAUSE no
   // device is open - with nothing else able to touch these nodes or their
   // NoteEventQueues, the main thread owns the current ProcessList outright,
   // same as PumpNoteNodesWithoutDevice's own note-pump loop already
   // assumes. A no-op while a device IS open: that path's whole point is to
   // let the audio thread apply its own wiring inside RunTopology instead of
   // racing it from here - see ApplyNoteWiringIfNew's comment. Called from
   // RebuildAudioTopology (main.cpp) right after SetTopology(), so a
   // device-less caller that immediately drives a just-wired node's
   // ProcessBlock by hand (several self-test fixtures do exactly this) sees
   // the same synchronous wiring the old direct-mutation code gave them.
   void ApplyNoteWiringIfNoDevice();

   // Headless entry point for INFINITE_DSPTEST: runs the current topology
   // over a caller-owned scratch buffer without touching the real device.
   void ProcessOffline(AudioBuffer& buffer);

   // Tests only, with no device open: one device callback of `numFrames` at `sampleRate`,
   // through the same code the real callback runs.
   void ProcessForTest(float** buffers, int numChannels, int numFrames, double sampleRate);

   // Headless --stems (R471 7.5): while set, RunTopology copies the named node's
   // output `output` into `left`/`right` right after that node processes, so the
   // stem is the node's own signal rather than whatever the master mix made of
   // it. Main thread only and only with no device open (the offline take owns the
   // ProcessList); null in every live path, where it costs one pointer test.
   struct OfflineTap
   {
      const AudioNode* node = nullptr;
      int output = 0;
      std::vector<float> left, right;
   };
   void SetOfflineTaps(std::vector<OfflineTap>* taps) { mOfflineTaps = taps; }

   // The Samples search panel's audition player (see
   // local-prompts/05-sample-preview-in-search-panel.md). Lives here, not in
   // the node topology, so it is unaffected by the graph, bypass, or the
   // transport, and survives a topology rebuild mid-preview - see Process()
   // mixing it in after RunTopology.
   SamplePreviewPlayer& Preview() { return mPreviewPlayer; }
   // The Sample studio's take on the transport (StudioLoopPlayer.h), mixed in right after the preview.
   StudioLoopPlayer& StudioLoop() { return mStudioLoop; }

   // Monitor stage (Mixer panel D7): mono check and dim -20 dB on what the device plays, and nothing
   // else. It runs on the device buffer after the graph, so no Audio Out capture, take or offline
   // render ever carries it. Main thread sets, audio thread reads.
   void SetMonitor(bool mono, bool dim)
   {
      mMonitorMono.store(mono, std::memory_order_relaxed);
      mMonitorDim.store(dim, std::memory_order_relaxed);
   }
   bool MonitorMono() const { return mMonitorMono.load(std::memory_order_relaxed); }
   bool MonitorDim() const { return mMonitorDim.load(std::memory_order_relaxed); }
   // Called by Process() once per device block; public so a test can run it on an offline block.
   void ApplyMonitor(AudioBuffer& buffer);

   // Capture sum (Mixer panel "All pages", G8): every capture ring with joinSum set is summed into one
   // block, written to `target` (when its `enabled` is on) once per block, before the monitor stage.
   // nullptr ends it. Main thread sets joinSum on the rings first.
   void SetCaptureSum(AudioCaptureRing* target) { mSumTarget.store(target, std::memory_order_release); }

   // The metronome: mixed into the device output after the graph and the
   // preview, only while the transport plays. Main thread sets, audio thread
   // reads; relaxed atomics because the three values are independent.
   void SetMetronome(bool enabled, float volume, bool accent)
   {
      mMetronomeVolume.store(volume, std::memory_order_relaxed);
      mMetronomeAccent.store(accent, std::memory_order_relaxed);
      mMetronomeOn.store(enabled, std::memory_order_relaxed);
   }

   // Live arrangement-clip waveform buckets, written by the audio thread in
   // RunTopology's timeline branch and drained on the main thread by the
   // arrangement panel. Present whether or not a device is open: an offline
   // take fills it through ProcessOffline exactly the same way.
   ClipPeakRing& ClipPeaks() { return mClipPeaks; }

   // Main thread only. The generation number that will be attached to the
   // NEXT SetTopology() call - i.e. the generation of whatever topology is
   // mCurrent right now. A node being retired from the graph (main.cpp's
   // gRetiredNodes) can still be referenced by mCurrent up until the
   // following RebuildAudioTopology()/SetTopology() publishes a topology that
   // excludes it, so callers must read this BEFORE that publish and treat the
   // result as "the last generation that might still reach this node".
   uint64_t CurrentGeneration() const { return mPublishedGeneration.load(std::memory_order_relaxed); }

   // Main thread only. The generation number of the last topology the audio
   // thread has fully finished a RunTopology() pass over. A retired node
   // recorded against generation G is only safe to actually destroy once this
   // returns > G - that's the audio thread's own confirmation that it has
   // moved on to a topology built after the node was removed from gNodes, not
   // a guess based on how much wall-clock time has passed. See gRetiredNodes'
   // drain in main.cpp for why a one-video-frame heuristic isn't enough here
   // (unlike the GL-texture retirement it shares a mechanism with).
   uint64_t CompletedGeneration() const { return mCompletedGeneration.load(std::memory_order_relaxed); }

private:
   // Definition (initializing mCompScratchChannels/mTerminalScratchChannels)
   // is at the bottom of this class, next to the scratch members it wires up.
   AudioEngine();

   static void RenderThunk(float** buffers, int numChannels, int numFrames, void* userData);
   void Process(float** buffers, int numChannels, int numFrames);

   // One pooled output buffer: fixed-capacity storage, sliced to a block's
   // actual frame/channel count (always <= the caps above) via View().
   // Channel pointers are computed once at Allocate() and stay stable for
   // the buffer's whole lifetime - safe to hand out AudioBuffer views built
   // from them at any point after.
   struct PooledBuffer
   {
      std::vector<float> storage;
      float* channelPtr[kAudioMaxChannels] = {};

      void Allocate()
      {
         storage.assign((size_t)kAudioMaxChannels * (size_t)kAudioMaxBlockFrames, 0.0f);
         for (int ch = 0; ch < kAudioMaxChannels; ch++)
            channelPtr[ch] = storage.data() + (size_t)ch * (size_t)kAudioMaxBlockFrames;
      }

      AudioBuffer View(int numFrames, int numChannels)
      {
         AudioBuffer b;
         b.channels = channelPtr;
         b.numChannels = numChannels;
         b.numFrames = numFrames;
         return b;
      }
   };

   struct ProcessList
   {
      AudioTopology topology;
      std::vector<PooledBuffer> buffers;
      uint64_t generation = 0;

      // Parallel schedule, built on the main thread by BuildSchedule().
      // `runOrder` lists `topology.order` indices with every entry after the
      // entries it depends on (audio buffers and note queues it shares with
      // an earlier entry, in either direction, so a parallel run touches
      // nothing the serial order would not). Positions index the rest.
      std::vector<int> runOrder;
      std::vector<int> depCount;   // per position: entries it waits for
      std::vector<int> succStart;  // per position + 1: range into `succ`
      std::vector<int> succ;       // positions to release when one finishes
      std::unique_ptr<std::atomic<int>[]> pending; // per position, per block
      int width = 1;               // most entries any one level can run at once
   };
   static void BuildSchedule(ProcessList& list);
   std::atomic<ProcessList*> mCurrent { nullptr };
   // Superseded lists awaiting the audio thread's confirmation - see
   // DrainRetired(). Main thread only.
   std::vector<ProcessList*> mRetiring;
   std::atomic<bool> mDeviceOpen { false };
   std::atomic<int> mOutputLatencySamples { 0 };
   double mPumpFrames = 0.0;   // main thread: fractional frames owed to the device-less note pump
   double mPumpLastMs = -1.0;
   void DrainRetired();

   // The show-set tail (ArmTail). Filled and cleared by the main thread;
   // the audio thread reads it after mCurrent and only sets `done` and its
   // own counters. `list` is never in mRetiring while it is here.
   struct Tail
   {
      ProcessList* list = nullptr;
      double switchBeat = -1.0;
      int fadeFrames = 0;
      int fadePos = 0;     // audio thread
      int inPos = 0;       // audio thread: the new list's 5 ms ramp-in
      bool switched = false; // audio thread
      double lastBlockStart = -1.0; // audio thread: a jump back (loop, seek) switches at once
      std::atomic<bool> done { false };
   };
   Tail mTailSlot;
   std::atomic<Tail*> mTail { nullptr };
   bool mTailArmed = false;      // main thread
   double mArmSwitchBeat = -1.0; // main thread
   int mArmFadeFrames = 0;       // main thread
   void PollTail();              // main thread: retire a finished tail
   void RunTail(Tail& tail, ProcessList* list, AudioBuffer& deviceBuffer, double* stageMs);
   bool mRunningTail = false;    // audio thread: RunTopology over the tail
   std::atomic<double> mLastSwitchBeat { -1.0 };
   std::atomic<bool> mSwitchLanded { false };
   std::atomic<float> mBlockPeakFloor { 1e9f };
   std::atomic<float> mBlockPeakCeil { 0.0f };
   void AccumulateCheckWindow(float peak, double sumSq, uint64_t samples, uint64_t nonFinite, uint64_t over);
   LiveTap mLiveTap;
   LiveTap mNodeTap;
   std::atomic<const AudioNode*> mTappedNode { nullptr };
   std::atomic<const AudioNode*> mSilenced[kSilenced] {};
   std::atomic<uint32_t> mCheckResetReq { 0 }, mCheckResetAck { 0 };
   std::atomic<float> mCheckPeak { 0.0f };
   std::atomic<double> mCheckSumSq { 0.0 };
   std::atomic<uint64_t> mCheckSamples { 0 }, mCheckNonFinite { 0 }, mCheckOver { 0 };
   float mTailScratch[kAudioMaxChannels][kAudioMaxBlockFrames] = {};
   float* mTailScratchChannels[kAudioMaxChannels] = {};

   // Bumped once per SetTopology() call (main thread only) - see
   // CurrentGeneration(). Started at 0 so the first published topology is
   // generation 1 and 0 can mean "before anything was ever published".
   std::atomic<uint64_t> mPublishedGeneration { 0 };
   // Written by Process() (real audio thread only) right after it finishes
   // RunTopology() over `list` - see CompletedGeneration().
   std::atomic<uint64_t> mCompletedGeneration { 0 };

   // Shared by Process() (real device callback) and ProcessOffline() (tests):
   // walks `list`'s topology in order, handing each node its declared input
   // buffers and its own output buffer, then sums the terminal buffers into
   // `deviceBuffer`. A null `list` (nothing published yet) or a topology with
   // no terminals (no audio reaches an Audio Out) just silences deviceBuffer.
   void RunTopology(ProcessList* list, AudioBuffer& deviceBuffer, double* outStageMs = nullptr);

   // Applies `list`'s note wiring (AudioTopology::noteOutboxes/noteWires) to
   // the actual AudioNode/NoteEventQueue objects it reaches, once per
   // generation - the real fix for the stuck-note race described on
   // AudioTopology::noteOutboxes: RebuildAudioTopology (main.cpp) only ever
   // DESCRIBES this generation's wiring into the topology; this is what
   // actually mutates cursors/inboxes, and it only ever runs on whichever
   // thread currently owns `list` (called from the top of RunTopology - so
   // the real audio callback thread and ProcessOffline's caller thread both
   // apply their own generation's wiring themselves - and from
   // PumpNoteNodesWithoutDevice, which owns `list` just as exclusively while
   // no device is open).
   //
   // mAppliedNoteGeneration is the guard: `list->generation` is compared
   // against it up front, and nothing here runs again for a generation
   // already applied - so calling this every block (RunTopology does) costs
   // one atomic load per block, not a bookkeeping pass per block.
   //
   // Per outbox: read every OLD head from what each consumer last actually
   // applied (AudioNode::appliedInbox/appliedCursor, not the previous
   // topology's wiring - two SetTopology publishes inside one block period
   // skip a generation entirely, and the carry-over must still be correct)
   // BEFORE calling NoteEventQueue::AdoptConsumers on that queue, since
   // AdoptConsumers overwrites the very cursor table those old heads are
   // read from. A consumer whose applied inbox/slot doesn't match the new
   // wire (never wired, or wired to a different producer) starts fresh at
   // the queue's current tail - a freshly wired consumer seeing only new
   // events, same as RegisterConsumer() always gave it.
   void ApplyNoteWiringIfNew(ProcessList* list);

   // Main thread (ApplyNoteWiringIfNoDevice) or the single thread that owns
   // the current ProcessList (ApplyNoteWiringIfNew's callers) - never both at
   // once, since ApplyNoteWiringIfNoDevice only runs while mDeviceOpen is
   // false and ApplyNoteWiringIfNew's audio-thread callers only run while it
   // is true. The generation last fully applied - see ApplyNoteWiringIfNew's
   // comment.
   std::atomic<uint64_t> mAppliedNoteGeneration { 0 };

   // Audio-thread-only (RunTopology never runs concurrently with itself):
   // the beat the previous block ended on, so this block can tell a genuine
   // discontinuity (a timeline scrub/seek, a loop wrap, a fresh Play landing
   // mid-clip) apart from ordinary continuous playback - see RunTopology's
   // exact-seek lookahead. Sentinel -1e18 means "no previous block yet",
   // which is itself treated as a discontinuity so the very first block
   // after Play still snaps a Sample to its exact position.
   double mLastBlockEndBeat = -1e18;

   std::atomic<double> mSampleRate { 0.0 };
   std::atomic<uint64_t> mXrunDeadline { 0 };
   std::atomic<uint64_t> mXrunOs { 0 };
   std::atomic<uint64_t> mCallbackGaps { 0 };
   std::atomic<uint64_t> mMasterOvers { 0 };
   std::atomic<float> mMasterOverPeak { 0.0f };
   std::atomic<float> mMasterOverPeakHold { 0.0f };
   void NoteMasterOvers(const AudioBuffer& buffer);
   std::atomic<double> mLastCallbackMs { -1.0 };
   std::atomic<double> mLastBlockLoad { 0.0 };
   std::atomic<bool> mNodeCostOn { false };
   std::atomic<float> mBlockBudgetMs { 0.0f };
   Bench::AudioLoadRing mRawLoadHistory;
   std::array<Bench::AudioLoadRing, kAudioStageCount> mStageLoadHistory;
   // Set in Start(), read by IsAlive() as the "no callback yet" baseline -
   // without this, an engine that fails to ever produce a first callback
   // (mLastCallbackMs staying at its -1.0 sentinel forever) would read as
   // permanently alive instead of dead.
   std::atomic<double> mStartedAtMs { -1.0 };

   uint32_t mRequestedDeviceId = 0;
   double mRequestedSampleRate = 0.0;
   int mRequestedBufferFrames = 0;
   ClipPeakRing mClipPeaks;

   SamplePreviewPlayer mPreviewPlayer;
   StudioLoopPlayer mStudioLoop;

   std::atomic<bool> mMonitorMono { false }, mMonitorDim { false };
   std::atomic<AudioCaptureRing*> mSumTarget { nullptr };
   float mSumScratch[kAudioMaxBlockFrames * 2] = {};
   void BeginCaptureSum(int numFrames);
   void EndCaptureSum(int numFrames);
   float mMonitorGain = 1.0f, mMonitorWidth = 1.0f; // audio thread only: last block's end values
   std::atomic<bool> mMetronomeOn { false };
   std::atomic<float> mMetronomeVolume { 0.5f };
   std::atomic<bool> mMetronomeAccent { true };
   MetronomeClick mMetronome; // audio thread only

   // RunTopology scratch, all fixed-size and all plain AudioEngine members
   // rather than `static thread_local` locals - see the "Allocation on the
   // audio thread" fix this replaced. A `thread_local` here is allocated
   // lazily by dyld on first access PER THREAD, so the first callback on
   // every new CoreAudio IO thread (i.e. every device open/reopen) malloced
   // ~1.7 MB on the real-time thread the moment it touched these. As plain
   // members they're allocated once, with the AudioEngine singleton itself,
   // long before any callback exists. Safe as ordinary (non-thread_local,
   // non-atomic) members because RunTopology never runs concurrently with
   // itself (same comment as mLastBlockEndBeat above) - exactly the property
   // thread_local was leaning on already, just without the per-thread
   // lazy-init cost.
   //
   // PDC scratch: a delayed-copy landing spot per input pin, reused node to
   // node - see RunTopology's own comment at its point of use.
   float mCompScratch[kAudioMaxNodeInputs][kAudioMaxChannels][kAudioMaxBlockFrames];
   float* mCompScratchChannels[kAudioMaxNodeInputs][kAudioMaxChannels];
   // Terminal-summation PDC scratch: one shared landing spot, reused terminal
   // to terminal.
   float mTerminalScratch[kAudioMaxChannels][kAudioMaxBlockFrames];
   float* mTerminalScratchChannels[kAudioMaxChannels];
   // Arrangement Timeline per-sample envelope/pan scratch - see RunTopology's
   // own comment at its point of use.
   // Where each timeline terminal's gain and pan were left, keyed by AudioTerminal::rampKey,
   // so a lane or clip edit, pause or stop ramps over 5 ms instead of stepping. Audio thread only.
   struct TerminalRamp
   {
      uint64_t key = 0, clipId = 0, used = 0;
      double nextBeat = 0.0;                                // where the next block should start
      float cur[3] = {}, target[3] = {}, step[3] = {};      // gain, pan L, pan R
      int left = 0;                                         // samples left of the ramp
      float level = 0.0f, fadeStep = 0.0f;                  // the envelope last applied; the pause fade
      uint64_t block = 0, generation = 0;                   // the last RunTopology and list that ran it
      float lastOut[2] = {}, tailFrom[2] = {};              // what it last added to the device
      int tail = 0;                                         // samples left of the fade from tailFrom
   };
   static constexpr int kTerminalRamps = 256;
   TerminalRamp mTerminalRamps[kTerminalRamps];
   uint64_t mRampClock = 0, mBlockSerial = 0;
   // Fades out what a removed terminal or clip was last playing (disable, delete).
   void PlayRampTails(AudioBuffer& deviceBuffer, int numFrames);
   TerminalRamp* FindTerminalRamp(uint64_t key);
   float mEnvScratch[kAudioMaxBlockFrames];
   float mPanLScratch[kAudioMaxBlockFrames];
   float mPanRScratch[kAudioMaxBlockFrames];
   // Interleaved-stereo landing spot for AudioCaptureRing::Write() - fixed at
   // the block-frame cap x 2 channels rather than a std::vector that used to
   // get resize()d inside RunTopology the first time a capture ring was
   // enabled and whenever the block size grew, which is exactly the
   // allocate-on-the-audio-thread bug this replaces.
   float mInterleaveScratch[kAudioMaxBlockFrames * 2];

   // mCompScratchChannels/mTerminalScratchChannels point into the arrays
   // above - set up once, in the constructor (declared at the top of this
   // private section), rather than through the old
   // `static thread_local ... Inited` lazy-init flags (which existed only to
   // solve the per-thread-lazy-allocation problem these members no longer
   // have).
   std::vector<OfflineTap>* mOfflineTaps = nullptr;

   // ---- multicore graph (v0.6 2.24) ----
   // One worker's landing spots: what mCompScratch* and the stage timers are
   // for the audio thread. Worker w uses mWorkerScratch[w - 1].
   struct WorkerScratch
   {
      float comp[kAudioMaxNodeInputs][kAudioMaxChannels][kAudioMaxBlockFrames];
      float* compChannels[kAudioMaxNodeInputs][kAudioMaxChannels];
      double stageMs[kAudioStageCount];
   };
   // What every thread needs to run one entry of the current block. Written
   // by the audio thread before it opens the claim counter, read only after
   // a successful claim, so no thread sees a half-written job.
   struct GraphJob
   {
      ProcessList* list = nullptr;
      int numFrames = 0;
      int numChannels = 0;
      bool timed = false;
      double* stageMs = nullptr; // the audio thread's own timers
      uint64_t fpControl = 0;
   };
   void EnsureWorkers(); // main thread
   int WantedThreads() const;
   static void WorkerThunk(void* ctx, int worker);
   void RunClaims(uint32_t seq, int worker);
   void RunEntry(AudioTopologyEntry& entry, ProcessList* list, int numFrames, int numChannels,
                 float* (*compChannels)[kAudioMaxChannels], double* stageMs);

   AudioWorkerPool mPool;
   std::vector<std::unique_ptr<WorkerScratch>> mWorkerScratch;
   std::atomic<int> mThreadSetting { 0 };
   int mThreadEnv = -1; // INFINITE_AUDIO_THREADS, read once
   GraphJob mJob;
   uint32_t mBlockSeq = 0; // audio thread
   // seq (high 32 bits) | count (bits 16..31) | next position (low 16 bits)
   std::atomic<uint64_t> mClaim { 0 };
   std::atomic<int> mDone { 0 };
};
