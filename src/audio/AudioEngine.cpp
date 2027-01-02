#include "audio/PartTap.h"
#include "AudioEngine.h"
#include "RtScope.h"
#include <cstdlib>
#include <thread>
#include <unordered_map>

#include <algorithm>
#include <chrono>
#include <cmath>

#include "core/Transport.h"
#include "platform/Platform.h"


namespace
{
   double NowMs()
   {
      using namespace std::chrono;
      return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
   }

   // Callback-gap heuristic: a wall-clock gap between successive Process()
   // entries past this multiple of the block period. Reported as
   // CallbackGapCount() for information only - it is NOT an xrun (the OS
   // can deliver a callback late and still meet the device deadline from
   // its own buffering), so it never feeds XrunCount(). Real xruns are the
   // deadline and OS counters; see AudioEngine.h's XrunCounts.
   constexpr double kXrunGapMultiplier = 1.5;

   // One-pole smoothing for the load readout - RunTopology's per-block cost
   // is noisy (cache effects, scheduler jitter), and the HUD wants a number
   // that doesn't flicker every 10ms.
   constexpr double kLoadSmoothing = 0.2;

   // How long IsAlive() will tolerate silence from a "should be running"
   // engine before calling it dead. Must clear comfortably past any real
   // block period (even the largest, 4096 frames @ 44.1kHz, is ~93ms) with
   // margin for scheduler jitter and the polling interval itself (main.cpp
   // polls once a frame, not continuously), while staying short enough that
   // a genuinely stuck engine is caught in a fraction of a second rather
   // than sitting silent for a while first.
   constexpr double kDeadEngineMs = 750.0;
}

AudioEngine& AudioEngine::Instance()
{
   static AudioEngine sInstance;
   return sInstance;
}

AudioEngine::AudioEngine()
{
   // One-time wiring of the scratch channel-pointer tables into the scratch
   // storage arrays - see AudioEngine.h's comment on why these are plain
   // members now instead of `static thread_local` locals lazily inited on
   // first RunTopology call.
   for (int i = 0; i < kAudioMaxNodeInputs; i++)
      for (int ch = 0; ch < kAudioMaxChannels; ch++)
         mCompScratchChannels[i][ch] = mCompScratch[i][ch];
   for (int ch = 0; ch < kAudioMaxChannels; ch++)
      mTerminalScratchChannels[ch] = mTerminalScratch[ch];
}

bool AudioEngine::Start(std::string& outError)
{
   double sampleRate = 0.0;
   // Raised BEFORE the device opens: the first callback can fire before
   // AudioDeviceOpen returns, and SetTopology's retire drain must never treat
   // that window as "no audio thread exists".
   mDeviceOpen.store(true, std::memory_order_release);
   const Platform::AudioDeviceOverride* host = Platform::AudioDeviceOverrideRef();
   const bool opened = host ? host->open(&AudioEngine::RenderThunk, this, sampleRate, outError)
                            : Platform::AudioDeviceOpen(&AudioEngine::RenderThunk, this, sampleRate, outError,
                                                        mRequestedDeviceId, mRequestedSampleRate, mRequestedBufferFrames);
   if (!opened)
   {
      mDeviceOpen.store(false, std::memory_order_release);
      return false;
   }
   mSampleRate.store(sampleRate, std::memory_order_release);
   mStartedAtMs.store(NowMs(), std::memory_order_release);
   mPreviewPlayer.PrepareToPlay(sampleRate);
   Transport::Instance().NotifyAudioEngineStarted(sampleRate);
   return true;
}

void AudioEngine::Stop()
{
   // QUITSTALLTEST (v0.6 2.36): a device that never finishes closing; the quit watchdog must still end the process.
   static const bool sStall = getenv("INFINITE_QUITSTALLTEST") != nullptr;
   if (sStall)
      std::this_thread::sleep_for(std::chrono::seconds(30));
   if (const Platform::AudioDeviceOverride* host = Platform::AudioDeviceOverrideRef())
      host->close();
   else
      Platform::AudioDeviceClose();
   mSampleRate.store(0.0, std::memory_order_relaxed);
   // AudioDeviceClose has returned, so no callback can still hold a list.
   mDeviceOpen.store(false, std::memory_order_release);
   if (Tail* tail = mTail.exchange(nullptr, std::memory_order_acq_rel))
      delete tail->list;
   mTailArmed = false;
   DrainRetired();
   std::fill(std::begin(mTerminalRamps), std::end(mTerminalRamps), TerminalRamp());

   // Reset xrun-detection state here, on Stop(), not on the next Start():
   // Platform::AudioDeviceClose() has already returned, so Process() cannot
   // be mid-callback racing this write - "not running" starts exactly here.
   // mLastCallbackMs back to its -1.0 "no previous callback" sentinel means
   // the first callback after the next Start() has nothing stale to compare
   // its gap against, so a restart can no longer trip kXrunGapMultiplier on
   // its own (bug 3's false-positive xrun on restart). The counters reset to
   // 0 alongside it, a deliberate choice, not an oversight: the status-bar
   // readout (main.cpp:17521-17548-ish, "xruns=N") exists to answer "did
   // *this run* introduce dropouts", which only a per-run counter can answer
   // - a cumulative-since-process-start count can't distinguish "this
   // restart is clean" from "an earlier run had one and nobody's looked
   // since". If that ever needs to become "since the app launched" instead,
   // this reset is the one place to remove, not something to leave debatable
   // at every call site. All three counters reset together so XrunCount()
   // and its parts always describe the same run.
   mLastCallbackMs.store(-1.0, std::memory_order_relaxed);
   mXrunDeadline.store(0, std::memory_order_relaxed);
   mXrunOs.store(0, std::memory_order_relaxed);
   mCallbackGaps.store(0, std::memory_order_relaxed);

   Transport::Instance().NotifyAudioEngineStopped();
}

AudioEngine::TerminalRamp* AudioEngine::FindTerminalRamp(uint64_t key)
{
   TerminalRamp* oldest = &mTerminalRamps[0];
   for (TerminalRamp& r : mTerminalRamps)
   {
      if (r.key == key)
      {
         r.used = ++mRampClock;
         return &r;
      }
      if (r.used < oldest->used)
         oldest = &r;
   }
   *oldest = TerminalRamp();
   oldest->key = key;
   oldest->used = ++mRampClock;
   return oldest;
}

void AudioEngine::PlayRampTails(AudioBuffer& deviceBuffer, int numFrames)
{
   if (mRunningTail)
      return;
   const double sr = mSampleRate.load(std::memory_order_relaxed);
   const int rampSamples = std::max(1, (int)(0.005 * (sr > 0.0 ? sr : Transport::Instance().AudioSampleRate())));
   const int channels = std::min(deviceBuffer.numChannels, 2);
   for (TerminalRamp& r : mTerminalRamps)
   {
      // Ran last block and not this one: the lane is gone from the topology.
      if (r.key != 0 && r.block + 1 == mBlockSerial && (r.lastOut[0] != 0.0f || r.lastOut[1] != 0.0f))
      {
         r.tailFrom[0] = r.lastOut[0];
         r.tailFrom[1] = r.lastOut[1];
         r.tail = rampSamples;
         r.lastOut[0] = r.lastOut[1] = r.level = 0.0f;
         r.clipId = 0;
      }
      for (int i = 0; i < numFrames && r.tail > 0; i++)
      {
         const float f = (float)--r.tail / (float)rampSamples;
         for (int ch = 0; ch < channels; ch++)
            deviceBuffer.channels[ch][i] += r.tailFrom[ch] * f;
      }
   }
}

void AudioEngine::SetTopology(AudioTopology topology)
{
   mOutputLatencySamples.store(topology.outputLatencySamples, std::memory_order_relaxed);
   ProcessList* fresh = new ProcessList();
   fresh->topology = std::move(topology);
   fresh->buffers.resize(fresh->topology.numBuffers);
   for (PooledBuffer& b : fresh->buffers) // main thread only - never inside Process()
      b.Allocate();
   fresh->generation = mPublishedGeneration.fetch_add(1, std::memory_order_relaxed) + 1;
   BuildSchedule(*fresh);
   EnsureWorkers();

   // A show-set switch keeps the outgoing list as the tail. Published
   // before mCurrent, so a block that sees `fresh` also sees the tail.
   ProcessList* outgoing = mCurrent.load(std::memory_order_acquire);
   bool tailed = false;
   if (mTailArmed && outgoing != nullptr && mTail.load(std::memory_order_acquire) == nullptr &&
       mDeviceOpen.load(std::memory_order_acquire))
   {
      // One slot, reused: a block that loaded the pointer just before
      // PollTail cleared it only reads `done` (true) and skips it, and the
      // slot is not refilled until the next switch, seconds later.
      Tail* tail = &mTailSlot;
      tail->list = outgoing;
      tail->fadePos = 0;
      tail->inPos = 0;
      tail->switched = false;
      tail->lastBlockStart = -1.0;
      tail->done.store(false, std::memory_order_relaxed);
      tail->switchBeat = mArmSwitchBeat;
      tail->fadeFrames = std::max(1, mArmFadeFrames);
      mSwitchLanded.store(false, std::memory_order_relaxed);
      mTail.store(tail, std::memory_order_release);
      tailed = true;
   }
   mTailArmed = false;

   ProcessList* old = mCurrent.exchange(fresh, std::memory_order_acq_rel);
   if (old != nullptr && !(tailed && old == outgoing))
      mRetiring.push_back(old);
   DrainRetired();
}

void AudioEngine::ArmTail(double switchBeat, int fadeFrames)
{
   if (!mDeviceOpen.load(std::memory_order_acquire))
      return;
   mTailArmed = true;
   mArmSwitchBeat = switchBeat;
   mArmFadeFrames = fadeFrames;
}

void AudioEngine::DisarmTail() { mTailArmed = false; }

// Main thread: a tail the audio thread has finished with goes the way of any
// superseded list (freed once a newer generation completes, which it now
// can, since Process stops holding CompletedGeneration back).
void AudioEngine::PollTail()
{
   Tail* tail = mTail.load(std::memory_order_acquire);
   if (tail == nullptr || !tail->done.load(std::memory_order_acquire))
      return;
   mTail.store(nullptr, std::memory_order_release);
   mRetiring.push_back(tail->list);
   tail->list = nullptr;
}

// The parallel schedule for one ProcessList (main thread). Two entries are
// ordered when they share a resource the serial loop would order them on: an
// audio buffer one writes and the other reads, or a note queue one fills and
// the other drains. The edge always points the way `order` already runs, so a
// parallel block computes exactly what the serial one does. Everything else
// (Transport reads, each node's own state) is per node.
void AudioEngine::BuildSchedule(ProcessList& list)
{
   std::vector<AudioTopologyEntry>& order = list.topology.order;
   const int n = (int)order.size();
   list.runOrder.clear();
   list.depCount.assign((size_t)n, 0);
   list.succStart.assign((size_t)n + 1, 0);
   list.succ.clear();
   list.pending.reset(n > 0 ? new std::atomic<int>[(size_t)n] : nullptr);
   list.width = 1;
   if (n <= 1)
   {
      for (int i = 0; i < n; i++)
         list.runOrder.push_back(i);
      return;
   }

   std::unordered_map<int, int> bufferWriter;
   std::unordered_map<const NoteEventQueue*, int> queueWriter;
   std::unordered_map<const AudioNode*, int> entryOf;
   for (int j = 0; j < n; j++)
   {
      const AudioTopologyEntry& e = order[j];
      entryOf.emplace(e.node, j);
      const int numOuts = std::clamp(e.numOutputs, 1, kAudioMaxNodeOutputs);
      for (int o = 0; o < numOuts; o++)
      {
         int idx = e.outputBufferIndices[o];
         if (idx < 0 && o == 0)
            idx = e.outputBufferIndex;
         if (idx >= 0)
            bufferWriter.emplace(idx, j);
      }
      if (e.node != nullptr)
         for (int slot = 0; slot < 8; slot++)
            if (NoteEventQueue* q = e.node->NoteOutbox(slot))
               queueWriter.emplace(q, j);
   }

   std::vector<std::vector<int>> deps((size_t)n);
   auto link = [&](int a, int b) {
      if (a == b || a < 0 || b < 0)
         return;
      const int lo = std::min(a, b), hi = std::max(a, b);
      deps[(size_t)hi].push_back(lo);
   };
   for (int j = 0; j < n; j++)
   {
      const AudioTopologyEntry& e = order[j];
      for (int i = 0; i < e.numInputs; i++)
      {
         auto it = bufferWriter.find(e.inputBufferIndices[i]);
         if (e.inputBufferIndices[i] >= 0 && it != bufferWriter.end())
            link(it->second, j);
      }
   }
   for (const NoteWire& wire : list.topology.noteWires)
   {
      if (wire.inbox == nullptr || wire.consumer == nullptr)
         continue;
      auto c = entryOf.find(wire.consumer);
      auto w = queueWriter.find(wire.inbox);
      if (c != entryOf.end() && w != queueWriter.end())
         link(w->second, c->second);
   }

   // Level = one past the deepest dependency; sorted by level, entries of a
   // level stay in `order`'s order.
   std::vector<int> level((size_t)n, 0);
   int maxLevel = 0;
   for (int j = 0; j < n; j++)
   {
      std::vector<int>& d = deps[(size_t)j];
      std::sort(d.begin(), d.end());
      d.erase(std::unique(d.begin(), d.end()), d.end());
      for (int k : d)
         level[(size_t)j] = std::max(level[(size_t)j], level[(size_t)k] + 1);
      maxLevel = std::max(maxLevel, level[(size_t)j]);
   }
   std::vector<int> perLevel((size_t)maxLevel + 1, 0);
   for (int j = 0; j < n; j++)
      perLevel[(size_t)level[(size_t)j]]++;
   for (int c : perLevel)
      list.width = std::max(list.width, c);

   list.runOrder.resize((size_t)n);
   for (int j = 0; j < n; j++)
      list.runOrder[(size_t)j] = j;
   std::stable_sort(list.runOrder.begin(), list.runOrder.end(),
                    [&](int a, int b) { return level[(size_t)a] < level[(size_t)b]; });
   std::vector<int> posOf((size_t)n, 0);
   for (int p = 0; p < n; p++)
      posOf[(size_t)list.runOrder[(size_t)p]] = p;

   std::vector<std::vector<int>> succ((size_t)n);
   for (int j = 0; j < n; j++)
   {
      list.depCount[(size_t)posOf[(size_t)j]] = (int)deps[(size_t)j].size();
      for (int k : deps[(size_t)j])
         succ[(size_t)posOf[(size_t)k]].push_back(posOf[(size_t)j]);
   }
   for (int p = 0; p < n; p++)
   {
      list.succStart[(size_t)p] = (int)list.succ.size();
      list.succ.insert(list.succ.end(), succ[(size_t)p].begin(), succ[(size_t)p].end());
   }
   list.succStart[(size_t)n] = (int)list.succ.size();
}

void AudioEngine::SetAudioThreads(int threads)
{
   mThreadSetting.store(std::max(0, threads), std::memory_order_relaxed);
}

int AudioEngine::WantedThreads() const
{
   int want = mThreadEnv > 0 ? mThreadEnv : mThreadSetting.load(std::memory_order_relaxed);
   static const int kHardware = (int)std::thread::hardware_concurrency(); // a sysctl; not per block
   if (want == 0)
      want = kHardware;
   return std::clamp(want, 1, 16);
}

int AudioEngine::AudioThreadsInUse() const
{
   return std::min(WantedThreads(), mPool.NumWorkers() + 1);
}

// Main thread. The pool is started once, at full size, from the first
// SetTopology - before any list the audio thread could run in parallel is
// published - and never resized: fewer threads (or one) is the audio thread
// waking fewer workers, so no thread is ever torn down under a block.
void AudioEngine::EnsureWorkers()
{
   if (mThreadEnv == -1)
   {
      const char* env = std::getenv("INFINITE_AUDIO_THREADS");
      const int v = env != nullptr ? std::atoi(env) : 0;
      mThreadEnv = v > 0 ? v : -2; // unset, 0 or junk: the setting decides
   }
   if (mPool.NumWorkers() > 0)
      return;
   const int hw = std::clamp((int)std::thread::hardware_concurrency(), 1, 16);
   const int workers = (mThreadEnv > 0 ? std::min(mThreadEnv, 16) : hw) - 1;
   if (workers <= 0)
      return;
   while ((int)mWorkerScratch.size() < workers)
   {
      std::unique_ptr<WorkerScratch> ws(new WorkerScratch());
      for (int i = 0; i < kAudioMaxNodeInputs; i++)
         for (int ch = 0; ch < kAudioMaxChannels; ch++)
            ws->compChannels[i][ch] = ws->comp[i][ch];
      mWorkerScratch.push_back(std::move(ws));
   }
   mPool.Start(workers, &AudioEngine::WorkerThunk, this);
}

// A superseded ProcessList is only freed once the audio thread has COMPLETED a
// RunTopology pass over a strictly newer generation (callbacks are serial, so
// that pass started after every pass that could still hold `list`), or when no
// device is open at all (offline renders run on this thread). The old rule -
// "delete the list retired one SetTopology ago" - assumed at least one audio
// callback between two publishes; two rebuilds inside one block period (paste
// followed by the clone's decode finishing, or per-frame rebuilds during a
// drag with a large buffer size) freed the list mid-ProcessBlock and crashed
// writing into a nulled channel pointer.
void AudioEngine::DrainRetired()
{
   const bool deviceOpen = mDeviceOpen.load(std::memory_order_acquire);
   const uint64_t completed = mCompletedGeneration.load(std::memory_order_acquire);
   size_t keep = 0;
   for (size_t i = 0; i < mRetiring.size(); i++)
   {
      ProcessList* list = mRetiring[i];
      if (!deviceOpen || completed > list->generation)
         delete list;
      else
         mRetiring[keep++] = list;
   }
   mRetiring.resize(keep);
}

double AudioEngine::SampleRate() const
{
   return mSampleRate.load(std::memory_order_relaxed);
}

uint64_t AudioEngine::XrunCount() const
{
   return Xruns().Total();
}

uint64_t AudioEngine::XrunDeadlineCount() const
{
   return mXrunDeadline.load(std::memory_order_relaxed);
}

uint64_t AudioEngine::XrunOsCount() const
{
   return mXrunOs.load(std::memory_order_relaxed);
}

uint64_t AudioEngine::CallbackGapCount() const
{
   return mCallbackGaps.load(std::memory_order_relaxed);
}

void AudioEngine::AccumulateCheckWindow(float peak, double sumSq, uint64_t samples, uint64_t nonFinite, uint64_t over)
{
   // Audio thread only: the single writer of every mCheck* accumulator. A reset asked for on the main
   // thread lands here, at a block boundary, so a window never mixes halves of two blocks.
   const uint32_t req = mCheckResetReq.load(std::memory_order_acquire);
   if (req != mCheckResetAck.load(std::memory_order_relaxed))
   {
      mCheckPeak.store(0.0f, std::memory_order_relaxed);
      mCheckSumSq.store(0.0, std::memory_order_relaxed);
      mCheckSamples.store(0, std::memory_order_relaxed);
      mCheckNonFinite.store(0, std::memory_order_relaxed);
      mCheckOver.store(0, std::memory_order_relaxed);
      mCheckResetAck.store(req, std::memory_order_release);
   }
   if (peak > mCheckPeak.load(std::memory_order_relaxed))
      mCheckPeak.store(peak, std::memory_order_relaxed);
   mCheckSumSq.store(mCheckSumSq.load(std::memory_order_relaxed) + sumSq, std::memory_order_relaxed);
   mCheckSamples.store(mCheckSamples.load(std::memory_order_relaxed) + samples, std::memory_order_relaxed);
   mCheckNonFinite.store(mCheckNonFinite.load(std::memory_order_relaxed) + nonFinite, std::memory_order_relaxed);
   mCheckOver.store(mCheckOver.load(std::memory_order_relaxed) + over, std::memory_order_relaxed);
}

void AudioEngine::ResetCheckWindow()
{
   mCheckResetReq.fetch_add(1, std::memory_order_acq_rel);
}

AudioEngine::CheckWindow AudioEngine::ReadCheckWindow() const
{
   CheckWindow w;
   w.resetLanded = mCheckResetAck.load(std::memory_order_acquire) == mCheckResetReq.load(std::memory_order_acquire);
   w.peak = mCheckPeak.load(std::memory_order_relaxed);
   const uint64_t n = mCheckSamples.load(std::memory_order_relaxed);
   w.samples = n;
   w.rms = n > 0 ? (float)std::sqrt(mCheckSumSq.load(std::memory_order_relaxed) / (double)n) : 0.0f;
   w.nonFinite = mCheckNonFinite.load(std::memory_order_relaxed);
   w.over = mCheckOver.load(std::memory_order_relaxed);
   return w;
}

uint64_t AudioEngine::MasterOverSamples() const
{
   return mMasterOvers.load(std::memory_order_relaxed);
}

float AudioEngine::MasterOverPeak() const
{
   return mMasterOverPeak.load(std::memory_order_relaxed);
}

float AudioEngine::MasterOverPeakHold() const
{
   return mMasterOverPeakHold.load(std::memory_order_relaxed);
}

void AudioEngine::ResetMasterOverPeakHold()
{
   mMasterOverPeakHold.store(0.0f, std::memory_order_relaxed);
}

void AudioEngine::NoteMasterOvers(const AudioBuffer& buffer)
{
   uint64_t overs = 0;
   float peak = 0.0f;
   for (int ch = 0; ch < buffer.numChannels; ch++)
   {
      const float* x = buffer.channels[ch];
      for (int i = 0; i < buffer.numFrames; i++)
      {
         const float a = std::fabs(x[i]);
         peak = std::max(peak, a);
         overs += a > 1.0f ? 1 : 0;
      }
   }
   if (overs > 0)
   {
      mMasterOvers.fetch_add(overs, std::memory_order_relaxed);
      mMasterOverPeak.store(peak, std::memory_order_relaxed);
      if (peak > mMasterOverPeakHold.load(std::memory_order_relaxed))
         mMasterOverPeakHold.store(peak, std::memory_order_relaxed);
   }
}

AudioEngine::XrunCounts AudioEngine::Xruns() const
{
   XrunCounts c;
   c.deadline = mXrunDeadline.load(std::memory_order_relaxed);
   c.os = mXrunOs.load(std::memory_order_relaxed);
   c.gaps = mCallbackGaps.load(std::memory_order_relaxed);
   return c;
}

void AudioEngine::NotifyProcessorOverload()
{
   // The device's own report. Deadline misses are counted separately in
   // Process(); the two overlap when our render ran long, but each also
   // catches what the other can't (an OS-side overload with a fast render,
   // or a slow render the device happened to absorb), so both count.
   mXrunOs.fetch_add(1, std::memory_order_relaxed);
}

// Trampoline for Platform.mm's kAudioDeviceProcessorOverload listener - see
// its own comment on why it can't just #include AudioEngine.h and call the
// method directly (AudioBuffer.h name collision with CoreAudioTypes.h).
extern "C" void AudioEngine_NotifyProcessorOverload(void* engineInstance)
{
   static_cast<AudioEngine*>(engineInstance)->NotifyProcessorOverload();
}

double AudioEngine::LastBlockLoad() const
{
   return mLastBlockLoad.load(std::memory_order_relaxed);
}

bool AudioEngine::IsAlive() const
{
   const double sampleRate = mSampleRate.load(std::memory_order_relaxed);
   if (sampleRate <= 0.0)
      return true; // not supposed to be running at all - "off", not "dead"

   const double lastMs = mLastCallbackMs.load(std::memory_order_relaxed);
   const double baselineMs = (lastMs >= 0.0) ? lastMs : mStartedAtMs.load(std::memory_order_relaxed);
   if (baselineMs < 0.0)
      return true; // Start() hasn't actually run yet by this reading - nothing to judge
   return (NowMs() - baselineMs) < kDeadEngineMs;
}

void AudioEngine::PumpMainThread()
{
   // No DSP here by design - see the two-object rule. Real drain/push of
   // per-node MeterRing/ParamMailbox instances happens once P3 wires actual
   // audio-backed INodes through this call.

   // Bookkeeping, not DSP: frees whatever preview buffer the audio thread
   // retired (superseded by a newer Play(), or Stop()'s buffer once a new
   // one lands) rather than leaving it to leak.
   mPreviewPlayer.DrainRetired();
   mStudioLoop.DrainRetired();
   PollTail();
   DrainRetired();
}

void AudioEngine::PumpNoteNodesWithoutDevice()
{
   const double nowMs = NowMs();
   const double lastMs = mPumpLastMs;
   mPumpLastMs = nowMs;
   if (mDeviceOpen.load(std::memory_order_acquire) || Transport::Instance().IsOfflineMode())
   {
      mPumpFrames = 0.0;
      return;
   }
   ProcessList* list = mCurrent.load(std::memory_order_acquire);
   if (list == nullptr || lastMs < 0.0)
      return;

   // No device means no callback thread, so this thread owns the list and its
   // pooled buffers outright for the duration of the call - including this
   // generation's note wiring, which RebuildAudioTopology only described.
   // Idempotent per generation (see ApplyNoteWiringIfNew's guard), so this
   // costs nothing on the ticks that aren't the first one after a rebuild.
   ApplyNoteWiringIfNew(list);

   constexpr double kPumpRate = 48000.0;
   constexpr int kPumpBlock = 256;
   const double dtSeconds = std::min(0.1, std::max(0.0, (nowMs - lastMs) * 0.001));
   mPumpFrames += dtSeconds * kPumpRate;
   const int blocks = std::min(32, (int)(mPumpFrames / kPumpBlock));
   mPumpFrames -= (double)blocks * kPumpBlock;
   if (blocks <= 0)
      return;

   bool prepared = false;
   for (AudioTopologyEntry& entry : list->topology.order)
   {
      if (!entry.noteOnly || entry.node->preparedForSampleRate == kPumpRate)
         continue;
      entry.node->PrepareToPlay(kPumpRate, kPumpBlock);
      entry.node->NoteOutboxesRestarted();
      entry.node->preparedForSampleRate = kPumpRate;
      prepared = true;
   }
   (void)prepared;

   for (int b = 0; b < blocks; b++)
   {
      for (AudioTopologyEntry& entry : list->topology.order)
      {
         if (!entry.noteOnly)
            continue;
         const AudioBuffer* inputPtrs[kAudioMaxNodeInputs] = {};
         const int numOuts = std::clamp(entry.numOutputs, 1, kAudioMaxNodeOutputs);
         AudioBuffer outputViews[kAudioMaxNodeOutputs];
         AudioBuffer* outputPtrs[kAudioMaxNodeOutputs];
         for (int o = 0; o < numOuts; o++)
         {
            int outIdx = entry.outputBufferIndices[o];
            if (outIdx < 0 && o == 0 && entry.outputBufferIndex >= 0)
               outIdx = entry.outputBufferIndex;
            if (outIdx >= 0 && outIdx < list->topology.numBuffers)
            {
               outputViews[o] = list->buffers[outIdx].View(kPumpBlock, 2);
               outputPtrs[o] = &outputViews[o];
            }
            else
               outputPtrs[o] = nullptr;
         }
         entry.node->ProcessBlockMulti(inputPtrs, std::min(entry.numInputs, kAudioMaxNodeInputs), outputPtrs, numOuts);
         entry.node->FinishNoteDrain();
      }
   }

   // Consumers that need a device (synths) never drain their cursors here;
   // don't let them back the ring up for the ones that do.
   for (AudioTopologyEntry& entry : list->topology.order)
   {
      if (!entry.noteOnly)
         continue;
      for (int slot = 0; slot < 8; slot++)
         if (NoteEventQueue* q = entry.node->NoteOutbox(slot))
            q->TrimLaggingConsumers(NoteEventQueue::kCapacity / 2);
   }
}

void AudioEngine::ApplyNoteWiringIfNew(ProcessList* list)
{
   if (list == nullptr)
      return;
   if (mAppliedNoteGeneration.load(std::memory_order_relaxed) == list->generation)
      return;

   AudioTopology& topo = list->topology;

   // One pass per outbox: decide every one of this generation's cursors'
   // starting heads, THEN adopt them all in a single AdoptConsumers() call -
   // never interleaved, since AdoptConsumers overwrites the very cursor
   // table the carry-over reads below depend on.
   for (const NoteOutboxPlan& plan : topo.noteOutboxes)
   {
      NoteEventQueue* queue = plan.queue;
      if (queue == nullptr)
         continue;
      const int count = std::min(plan.consumerCount, NoteEventQueue::kMaxConsumers);
      const size_t tail = queue->Tail();

      size_t heads[NoteEventQueue::kMaxConsumers];
      for (int i = 0; i < count; i++)
         heads[i] = tail; // default: a freshly wired consumer sees only new events

      for (const NoteWire& wire : topo.noteWires)
      {
         if (wire.inbox != queue || wire.cursor < 0 || wire.cursor >= count)
            continue;
         AudioNode* consumer = wire.consumer;
         if (consumer == nullptr || wire.slot < 0 || wire.slot >= AudioNode::kMaxNoteSlots)
            continue;
         // Carry over only if this consumer's slot is ALREADY running this
         // exact producer - keyed on what it last actually applied
         // (AudioNode::appliedInbox/appliedCursor), not on the previous
         // topology's described wiring, so a skipped generation (two
         // SetTopology publishes inside one block) still carries over
         // correctly.
         if (consumer->appliedInbox[wire.slot] == wire.inbox && consumer->appliedCursor[wire.slot] >= 0)
            heads[wire.cursor] = queue->CursorHead(consumer->appliedCursor[wire.slot]);
      }

      queue->AdoptConsumers(count, heads);
      bool feedsSound = false;
      for (const NoteWire& wire : topo.noteWires)
         if (wire.inbox == queue && wire.consumer != nullptr && wire.consumer->NoteOutbox() == nullptr)
            feedsSound = true;
      queue->SetFeedsSound(feedsSound);
   }

   // The parts the live screen draws: whatever the person pinned, then whatever makes sound from nothing but
   // notes or itself, plain nodes first so note makers (which have no sound) do not use up the lanes.
   int part = 0;
   for (int pass = 0; pass < 3; pass++)
      for (AudioTopologyEntry& entry : topo.order)
      {
         if (entry.node == nullptr || (entry.pinned ? pass != 0 : pass != (entry.node->NoteOutbox() != nullptr ? 2 : 1)))
            continue;
         entry.partSlot = -1;
         bool fed = entry.noteOnly;
         for (int i = 0; i < entry.numInputs; i++)
            fed = fed || entry.inputBufferIndices[i] >= 0;
         if ((fed && !entry.pinned) || part >= PartTap::kParts)
            continue;
         entry.partSlot = part++;
         PartTap::Part& p = PartTap::gParts[entry.partSlot];
         if (p.node.exchange(entry.node, std::memory_order_relaxed) != entry.node)
         {
            for (std::atomic<int64_t>& at : p.at)
               at.store(-1, std::memory_order_relaxed);
            if (const LiveTap* ring = p.ring.load(std::memory_order_acquire))
               p.since.store(ring->Written(), std::memory_order_relaxed);
         }
         int queues = 0;
         for (const NoteWire& wire : topo.noteWires)
            if (wire.consumer == entry.node && wire.inbox != nullptr && !wire.muted && queues < PartTap::kQueues)
               p.queues[queues++].store(wire.inbox, std::memory_order_relaxed);
         for (; queues < PartTap::kQueues; queues++)
            p.queues[queues].store(nullptr, std::memory_order_relaxed);
      }
   for (; part < PartTap::kParts; part++)
      PartTap::gParts[part].node.store(nullptr, std::memory_order_relaxed);

   // Every wire, including unconnected ones (inbox == nullptr, cursor == -1)
   // - ApplyNoteInbox forwards those through exactly like a connected one, so
   // a slot disconnected this generation gets cleared rather than left
   // holding a stale pointer from a producer that may no longer even be in
   // `order`.
   for (const NoteWire& wire : topo.noteWires)
   {
      if (wire.consumer != nullptr)
         wire.consumer->ApplyNoteInbox(wire.slot, wire.inbox, wire.cursor, wire.muted);
   }

   mAppliedNoteGeneration.store(list->generation, std::memory_order_relaxed);
}

void AudioEngine::ApplyNoteWiringIfNoDevice()
{
   // With a device open, the audio thread applies its own generation's
   // wiring from inside RunTopology - calling this here too would race it
   // for nothing (ApplyNoteWiringIfNew's generation guard makes a second
   // call harmless, but there is no reason to pay for it, and the whole
   // point of this function is to be safe ONLY in the no-device case).
   if (mDeviceOpen.load(std::memory_order_acquire))
      return;
   ApplyNoteWiringIfNew(mCurrent.load(std::memory_order_acquire));
}

void AudioEngine::ApplyMonitor(AudioBuffer& buffer)
{
   const float gainTo = mMonitorDim.load(std::memory_order_relaxed) ? 0.1f : 1.0f; // -20 dB
   const float widthTo = mMonitorMono.load(std::memory_order_relaxed) ? 0.0f : 1.0f;
   const float gain0 = mMonitorGain, width0 = mMonitorWidth;
   mMonitorGain = gainTo;
   mMonitorWidth = widthTo;
   if (gain0 == 1.0f && gainTo == 1.0f && width0 == 1.0f && widthTo == 1.0f)
      return;
   const int n = buffer.numFrames;
   if (n <= 0 || buffer.numChannels <= 0)
      return;
   // One linear ramp per block from last block's values, so a toggle never steps.
   const float step = 1.0f / (float)n;
   if (buffer.numChannels >= 2)
   {
      float* l = buffer.channels[0];
      float* r = buffer.channels[1];
      for (int i = 0; i < n; i++)
      {
         const float t = (float)(i + 1) * step;
         const float g = gain0 + (gainTo - gain0) * t;
         const float w = width0 + (widthTo - width0) * t;
         const float mid = 0.5f * (l[i] + r[i]), side = 0.5f * (l[i] - r[i]) * w;
         l[i] = (mid + side) * g;
         r[i] = (mid - side) * g;
      }
      for (int ch = 2; ch < buffer.numChannels; ch++)
         for (int i = 0; i < n; i++)
            buffer.channels[ch][i] *= gain0 + (gainTo - gain0) * (float)(i + 1) * step;
   }
   else
   {
      float* x = buffer.channels[0];
      for (int i = 0; i < n; i++)
         x[i] *= gain0 + (gainTo - gain0) * (float)(i + 1) * step;
   }
}

void AudioEngine::ProcessOffline(AudioBuffer& buffer)
{
   INFINITE_RT_SCOPE();
   // Render as the device callback does, then give the caller its FP mode back.
   const uint64_t callerFp = AudioWorkerPool::ReadFpControl();
   AudioWorkerPool::FlushDenormalsToZero();
   Transport::Instance().BeginOfflineAudioBlock(buffer.numFrames);
   ProcessList* list = mCurrent.load(std::memory_order_acquire);
   BeginCaptureSum(buffer.numFrames);
   RunTopology(list, buffer);
   EndCaptureSum(buffer.numFrames);
   NoteMasterOvers(buffer);
   Transport::Instance().EndOfflineAudioBlock();
   AudioWorkerPool::WriteFpControl(callerFp);
}

void AudioEngine::RunTopology(ProcessList* list, AudioBuffer& deviceBuffer, double* outStageMs)
{
   if (outStageMs != nullptr)
   {
      for (int s = 0; s < kAudioStageCount; s++)
         outStageMs[s] = 0.0;
   }
   // Apply this generation's note wiring, on THIS thread, before anything
   // below cooks a single node - covers both the real device callback and
   // ProcessOffline. See ApplyNoteWiringIfNew's comment for why this,
   // rather than RebuildAudioTopology, is what actually mutates cursors/
   // inboxes now.
   if (!mRunningTail)
      ApplyNoteWiringIfNew(list); // a show-set tail keeps the wiring it already applied

   // Truncate to the pool's fixed capacity rather than overrun a pooled
   // buffer - see the kAudioMax* comment in AudioEngine.h. Silences the
   // buffer in full first so a truncated tail never carries stale/garbage
   // samples out to the device.
   for (int ch = 0; ch < deviceBuffer.numChannels; ch++)
      for (int i = 0; i < deviceBuffer.numFrames; i++)
         deviceBuffer.channels[ch][i] = 0.0f;

   // Note: gated on `order` being empty, not `terminalBufferIndices` - a
   // note-only chain (a generator feeding a Note Capturer/Router/etc with no
   // Audio Out anywhere downstream) has entries in `order` but never adds a
   // terminal, and still needs ProcessBlock called every callback so its
   // beat-synced generators actually free-run instead of sitting frozen
   // until some unrelated Audio-Out-reaching chain also exists.
   if (!mRunningTail)
      mBlockSerial++;
   if (list == nullptr || list->topology.order.empty())
   {
      PlayRampTails(deviceBuffer, deviceBuffer.numFrames);
      return;
   }

   const int numFrames = std::min(deviceBuffer.numFrames, kAudioMaxBlockFrames);
   const int numChannels = std::min(deviceBuffer.numChannels, kAudioMaxChannels);

   // Arrangement Timeline retrigger: seek each clip's own node BEFORE it
   // cooks this block. The per-terminal envelope loop further down only
   // gates/fades whatever the node already wrote to its output buffer this
   // block - it never touches the node's playback position - so a retrigger
   // has to land here, ahead of the `order` cook loop below, or it would
   // always be one block late.
   //
   // A window's onset only ever needs to fire once: the very first block
   // whose [blockStartBeat, blockEndBeat) span contains its startBeat. Once
   // blockStartBeat has advanced past it, the same check is naturally false
   // on every later block for that window - no separate "already fired" flag
   // needed. A loop wrap or a fresh Play from inside the window's own start
   // revisits that same span and correctly retriggers again.
   double runSampleRate = mSampleRate.load(std::memory_order_relaxed);
   if (runSampleRate <= 0.0 && Transport::Instance().IsOfflineMode())
      runSampleRate = Transport::Instance().AudioSampleRate();
   if (runSampleRate > 0.0 && Transport::Instance().IsPlaying())
   {
      const double bpm = (double)Transport::Instance().BlockTempo();
      const double beatsPerSample = bpm / (60.0 * runSampleRate);
      const double blockStartBeat = Transport::Instance().BlockStartBeats();
      const double blockEndBeat = blockStartBeat + (double)numFrames * beatsPerSample;

      // A genuine discontinuity - a scrub, a seek, a loop wrap, or a fresh
      // Play landing mid-clip - as opposed to this block simply continuing
      // where the last one left off. Half a sample's worth of beats of
      // slack absorbs float error in the beat math; the sentinel initial
      // value (see mLastBlockEndBeat's own comment) makes the very first
      // block after Play count as a discontinuity too, so a Sample under
      // the playhead at Play-time still snaps to its exact position instead
      // of free-running from wherever its node last left off.
      const bool discontinuity = std::abs(blockStartBeat - mLastBlockEndBeat) > beatsPerSample * 0.5;
      mLastBlockEndBeat = blockEndBeat;

      for (AudioTerminal& terminal : list->topology.terminalBufferIndices)
      {
         if (terminal.numWindows <= 0 || terminal.windowOffset < 0 || terminal.sourceNode == nullptr)
            continue;
         const ClipWindow* windows = list->topology.clipWindows.data() + terminal.windowOffset;
         int cursor = std::clamp(terminal.windowCursor, 0, terminal.numWindows - 1);
         while (cursor > 0 && blockStartBeat < windows[cursor].startBeat)
            cursor--;
         while (cursor < terminal.numWindows && windows[cursor].startBeat < blockEndBeat)
         {
            // No RequestRetrigger() here any more, and deliberately so. This
            // used to fire for a window with retrigger set that was NOT a
            // dropped Sample - a condition that became unsatisfiable once
            // RebuildAudioTopology started gating `w.retrigger` on
            // `c.sampleDropped` (the two conditions are each other's
            // negation), so it had been dead for every clip in every patch.
            // The position lock below now covers both cases with one rule, and
            // covers them better: an onset-only seek can only land a clip on a
            // block boundary, while the lock states the exact source second
            // that belongs at this block's first frame, every block. The one
            // node type that implements RequestRetrigger
            // (AudioFilePlayerAudioNode, behind both Audio File and Sampler)
            // implements SetClipSamplePosition too, so nothing lost a trigger
            // it was actually receiving.
            cursor++;
         }
         // Clamped, not stored raw: the walk above exits at `numWindows` once
         // the playhead passes the last clip, and the render pass below treats
         // an out-of-range cursor as "start over at 0" - which would then cost
         // a full forward walk of the lane every block for the rest of the
         // timeline, exactly the O(1) property this cursor exists to provide.
         terminal.windowCursor = std::clamp(cursor, 0, terminal.numWindows - 1);

         // Per-clip pitch (Audio Clip and Audio Sample alike): pushed to the
         // terminal's own sourceNode every block the playhead is inside a
         // window, so a node shared by several clips plays each one at its
         // own pitch instead of one clip's edit bleeding into every other
         // clip that happens to share its source. Block-granular - if this
         // block spans a window boundary the whole block still renders at the
         // window active at its start, one block's worth of a stale pitch at
         // worst. A block with no window covering its start (a gap, or the
         // playhead outside every clip) pushes nothing, leaving whatever the
         // node's own canvas pitch cook last set - inaudible either way since
         // nothing plays there.
         //
         // Pushed for every window, Sample or not. It used to skip a dropped
         // Sample on the grounds that the position lock below carries pitch
         // itself - true for the file player, but Sampler and the wavetable
         // synth override SetClipPitchOverride and do NOT implement
         // SetClipSamplePosition, so a Sample clip whose source was a Sampler
         // got its pitch from neither path and the control did nothing at all.
         // The engine cannot tell which of the two a given node consumes, so it
         // offers both; the file player's clip path reads the lock's pitch and
         // ignores this mailbox push for those blocks, which is harmless.
         int pitchCursor = std::clamp(terminal.windowCursor, 0, terminal.numWindows - 1);
         while (pitchCursor > 0 && blockStartBeat < windows[pitchCursor].startBeat)
            pitchCursor--;
         while (pitchCursor + 1 < terminal.numWindows && blockStartBeat >= windows[pitchCursor].endBeat)
            pitchCursor++;
         if (blockStartBeat >= windows[pitchCursor].startBeat && blockStartBeat < windows[pitchCursor].endBeat)
            terminal.sourceNode->SetClipPitchOverride(windows[pitchCursor].pitch);

         // Clip position lock, for EVERY audio clip - not just a dropped
         // Sample. Every block a window overlaps (not just blocks that start
         // inside it - a clip starting mid-block gets a negative source
         // position and so lands sample-accurately), the node is told exactly
         // which source second belongs at this block's first frame. Nothing is
         // inferred from the node's own free-running position, so the audio
         // cannot drift from the box, the waveform, or the transport.
         //
         // This used to be gated on sampleDropped, which left a real hole: a
         // clip whose source node was assigned by hand in the inspector rather
         // than created by dropping a file is not "dropped", so it got neither
         // the retrigger above (gated on sampleDropped from the other side) nor
         // this lock. Its node just free-ran from wherever its own canvas cook
         // had left it, which meant a hard seek into such a clip played the
         // wrong part of the file, and playing the same clip twice gave two
         // different results. One rule for every clip closes that.
         //
         // What stays Sample-only is the source-time MAPPING, not the lock:
         // sourceOffsetSeconds (a trim or split moves it, for any clip) is
         // passed through for all of them, while sampleBpm/syncToTempo are
         // zero for a non-Sample, so effBpm falls back to the live tempo and
         // sourcePerSecond to 1.0 - native speed, clip-relative. A source that
         // cannot be positioned (any synth, Audio In) ignores the call: the
         // base SetClipSamplePosition is a no-op and only the file player
         // overrides it.
         int sampleCursor = std::clamp(terminal.windowCursor, 0, terminal.numWindows - 1);
         while (sampleCursor > 0 && blockStartBeat < windows[sampleCursor].startBeat)
            sampleCursor--;
         while (sampleCursor + 1 < terminal.numWindows && blockStartBeat >= windows[sampleCursor].endBeat)
            sampleCursor++;
         const ClipWindow& sw = windows[sampleCursor];
         if (sw.startBeat < blockEndBeat && sw.endBeat > blockStartBeat)
         {
            const double effBpm = (sw.syncToTempo && sw.sampleBpm > 0.0f) ? (double)sw.sampleBpm : bpm;
            const double clipSpeed = (double)sw.speed;
            const double sourceSeconds = (double)sw.sourceOffsetSeconds +
               (blockStartBeat - sw.startBeat) * 60.0 / std::max(1.0, effBpm) * clipSpeed;
            const double sourcePerSecond = bpm / std::max(1.0, effBpm) * clipSpeed;
            terminal.sourceNode->SetClipSamplePosition(sourceSeconds, sourcePerSecond, sw.pitch, discontinuity);
         }
      }
   }

   // PDC scratch: a delayed-copy landing spot per input pin, reused node to
   // node on one thread (a pin's delayed copy is consumed by its node's
   // ProcessBlock before that thread runs the next entry). The audio thread
   // uses mCompScratchChannels; each worker has its own (WorkerScratch).
   // Only touched for a pin whose CompensationDelay::IsActive() is true.
   //
   // Serial when one thread is wanted or nothing could run side by side;
   // otherwise the entries are claimed one at a time, in schedule order, by
   // the audio thread and every worker - see RunClaims.
   const int threads = list->width > 1 ? std::min(WantedThreads(), mPool.NumWorkers() + 1) : 1;
   const int count = (int)list->runOrder.size();
   if (threads <= 1 || count != (int)list->topology.order.size() || count > 0xFFFF)
   {
      for (AudioTopologyEntry& entry : list->topology.order)
         RunEntry(entry, list, numFrames, numChannels, mCompScratchChannels, outStageMs);
   }
   else
   {
      for (int p = 0; p < count; p++)
         list->pending[p].store(list->depCount[p], std::memory_order_relaxed);
      for (int w = 0; w < threads - 1; w++)
         for (int st = 0; st < kAudioStageCount; st++)
            mWorkerScratch[w]->stageMs[st] = 0.0;
      mJob.list = list;
      mJob.numFrames = numFrames;
      mJob.numChannels = numChannels;
      mJob.timed = outStageMs != nullptr;
      mJob.stageMs = outStageMs;
      mJob.fpControl = AudioWorkerPool::ReadFpControl();
      mDone.store(0, std::memory_order_relaxed);
      const uint32_t seq = ++mBlockSeq;
      mClaim.store(((uint64_t)seq << 32) | ((uint64_t)count << 16), std::memory_order_release);
      mPool.Wake(std::min(threads, list->width) - 1);
      RunClaims(seq, 0);
      while (mDone.load(std::memory_order_acquire) < count)
         AudioWorkerPool::Relax();
      // Close the block: a worker that wakes from here on finds nothing.
      mClaim.store(((uint64_t)seq << 32) | ((uint64_t)count << 16) | (uint64_t)count, std::memory_order_release);
      if (outStageMs != nullptr)
         for (int w = 0; w < threads - 1; w++)
            for (int st = 0; st < kAudioStageCount; st++)
               outStageMs[st] += mWorkerScratch[w]->stageMs[st];
   }

   // Phase 2 (Audio Feedback): after every node in the block has finished
   // writing its output buffer (serial or parallel), latch each feedback node's
   // upstream buffer for playback on the next block. Zero alloc, lock-free.
   for (int fbIdx : list->topology.feedbackEntries)
   {
      if (fbIdx < 0 || fbIdx >= (int)list->topology.order.size())
         continue;
      AudioTopologyEntry& entry = list->topology.order[(size_t)fbIdx];
      if (entry.node == nullptr)
         continue;
      if (entry.node->BlockSilent())
      {
         entry.node->LatchFeedback(nullptr, numFrames, numChannels);
         continue;
      }
      const int fbBufIdx = entry.feedbackInputBufferIndex;
      if (fbBufIdx >= 0 && fbBufIdx < list->topology.numBuffers)
      {
         const int fbCh = (fbBufIdx < (int)list->topology.bufferChannels.size())
                             ? std::clamp(list->topology.bufferChannels[(size_t)fbBufIdx], 1, kAudioMaxChannels)
                             : numChannels;
         AudioBuffer src = list->buffers[(size_t)fbBufIdx].View(numFrames, fbCh);
         entry.node->LatchFeedback(&src, numFrames, fbCh);
      }
      else
      {
         entry.node->LatchFeedback(nullptr, numFrames, numChannels);
      }
   }

   // Scratch interleave buffer for capture rings, and the terminal-summation
   // PDC scratch (one shared landing spot, reused terminal to terminal since
   // each is summed into deviceBuffer - and captured - immediately, before
   // the next terminal's turn - never two terminals' delayed copies needed
   // live at once): mInterleaveScratch/mTerminalScratch/
   // mTerminalScratchChannels are plain AudioEngine members now, wired up
   // once in the constructor - see the PDC scratch comment above.
   for (AudioTerminal& terminal : list->topology.terminalBufferIndices)
   {
      const int srcCh = (terminal.bufferIndex >= 0 && terminal.bufferIndex < (int)list->topology.bufferChannels.size())
                           ? std::clamp(list->topology.bufferChannels[(size_t)terminal.bufferIndex], 1, kAudioMaxChannels)
                           : numChannels;
      AudioBuffer src = list->buffers[terminal.bufferIndex].View(numFrames, srcCh);
      // Prefer the capture ring's own persistent compensation (survives
      // across topology rebuilds) over the terminal's own value, which is
      // rebuilt from scratch every generation - see AudioCaptureRing's and
      // AudioTerminal's comments. A Timeline Strict clip terminal has no
      // ring at all, so it falls back to its own (rebuild-transient) one.
      CompensationDelay& terminalComp = terminal.capture != nullptr
                                           ? terminal.capture->compensation
                                           : (terminal.externalCompensation != nullptr ? *terminal.externalCompensation
                                                                                       : terminal.compensation);
      if (terminalComp.IsActive())
      {
         AudioBuffer delayed;
         delayed.channels = mTerminalScratchChannels;
         delayed.numChannels = srcCh;
         delayed.numFrames = numFrames;
         terminalComp.ProcessBlock(src, delayed);
         src = delayed;
      }
      const float gain = terminal.gain;

      // Arrangement Timeline clip scheduling: a per-sample envelope in BEATS
      // on top of the flat gain above. The terminal carries every window of
      // its lane, so nothing here depends on which clip happens to be under
      // the playhead when the topology was built - that dependency is exactly
      // what made a second clip of the same node silent.
      //
      // The beat axis is derived from the block's own start rather than read
      // per sample: AdvanceAudioClock(numFrames) runs before RunTopology in
      // the same callback, so Beats() is already the position at the END of
      // this block and the block started numFrames earlier.
      // mEnvScratch is a plain AudioEngine member (see the PDC scratch
      // comment above) - was `static thread_local` here.
      //
      // Per-frame clip pan (see ClipWindow::panL/R): varies with which
      // window is under the playhead, unlike the terminal's own lane pan,
      // which is flat across the whole block - so it needs its own
      // per-frame scratch (mPanLScratch/mPanRScratch, also plain members)
      // alongside mEnvScratch rather than folding into the constant chGain
      // the no-window path below still uses.
      double runSampleRate = mSampleRate.load(std::memory_order_relaxed);
      if (runSampleRate <= 0.0 && Transport::Instance().IsOfflineMode())
         runSampleRate = Transport::Instance().AudioSampleRate();

      const bool isTimelineClip = terminal.numWindows > 0 && terminal.windowOffset >= 0;
      if (isTimelineClip && runSampleRate > 0.0)
      {
         const ClipWindow* windows = list->topology.clipWindows.data() + terminal.windowOffset;
         const int numWindows = terminal.numWindows;
         const float laneGain = terminal.laneGain;

         // Paused in Timeline mode is silence, DAW-style: the nodes keep
         // processing (they are seeds in `order` either way), but nothing
         // reaches the device. Without this a paused playhead sitting inside
         // a clip would drone. An offline render is never paused - the take
         // forces the transport to play for its whole duration - so this
         // needs no offline carve-out.
         const bool playing = Transport::Instance().IsPlaying();

         const double bpm = (double)Transport::Instance().BlockTempo();
         const double beatsPerSample = bpm / (60.0 * runSampleRate);
         // Not Beats() - numFrames*rate: on the block that crosses a loop end
         // the wrap has already moved Beats() back to the loop start, and that
         // subtraction would put the whole block on the new lap's axis - the
         // last few ms before the loop point would be zeroed out instead of
         // played. Transport captures the real start before advancing.
         const double blockStartBeat = Transport::Instance().BlockStartBeats();

         // 2 ms, expressed in beats at the current tempo. Applied at every
         // window edge that is NOT abutted by the neighbouring window, on top
         // of whatever user fade the clip carries. A hard edge on a running
         // oscillator is a step discontinuity and clicks; 2 ms is short
         // enough to still read as an instant onset.
         const double declickBeats = 0.002 * bpm / 60.0;

         // A lane or clip edit republishes the topology and pause or stop cuts the schedule:
         // either would step the output, so gain and pan ramp from where they were.
         TerminalRamp* ramp = terminal.rampKey != 0 && !mRunningTail ? FindTerminalRamp(terminal.rampKey) : nullptr;
         const int rampSamples = std::max(1, (int)(0.005 * runSampleRate));
         // False after a seek or a loop wrap, where the new position's level applies at once.
         const bool continues = ramp != nullptr && std::fabs(blockStartBeat - ramp->nextBeat) < 2.0 * beatsPerSample;

         int cursor = terminal.windowCursor;
         if (cursor < 0 || cursor >= numWindows)
            cursor = 0;
         // A seek or a loop wrap moves the position backwards; walk the
         // cursor back rather than searching, since the common case is
         // "still in the same window as last block".
         while (cursor > 0 && blockStartBeat < windows[cursor].startBeat)
            cursor--;

         for (int i = 0; i < numFrames; i++)
         {
            const double beat = blockStartBeat + (double)i * beatsPerSample;
            while (cursor + 1 < numWindows && beat >= windows[cursor].endBeat)
               cursor++;
            const ClipWindow& w = windows[cursor];
            if (!playing && ramp != nullptr && ramp->level > 0.0f)
            {
               if (ramp->fadeStep <= 0.0f)
                  ramp->fadeStep = ramp->level / (float)rampSamples;
               ramp->level = std::max(0.0f, ramp->level - ramp->fadeStep);
               ramp->clipId = 0; // resuming starts at full level, as before
               mEnvScratch[i] = ramp->level;
               mPanLScratch[i] = ramp->cur[1];
               mPanRScratch[i] = ramp->cur[2];
               continue;
            }
            if (!playing || beat < w.startBeat || beat >= w.endBeat)
            {
               mEnvScratch[i] = 0.0f;
               mPanLScratch[i] = 1.0f;
               mPanRScratch[i] = 1.0f;
               // An edit took away the clip that was sounding: fade it out.
               if (ramp != nullptr && i == 0 && playing && ramp->generation != list->generation &&
                   (ramp->lastOut[0] != 0.0f || ramp->lastOut[1] != 0.0f))
               {
                  ramp->tailFrom[0] = ramp->lastOut[0];
                  ramp->tailFrom[1] = ramp->lastOut[1];
                  ramp->tail = rampSamples;
               }
               if (ramp != nullptr)
               {
                  ramp->level = 0.0f;
                  ramp->clipId = 0;
               }
               // A playing head that has left every window has also left the
               // bucket in progress - flush it here, or a clip followed by a
               // gap never publishes its last bucket and keeps a flat notch
               // at its right edge. Not when stopped: a stopped playhead's
               // bucket is half-measured (see below).
               if (playing && terminal.peakClipId != 0)
               {
                  if (terminal.peakBucket >= 0 && !mRunningTail)
                     mClipPeaks.Write({ terminal.peakClipId, terminal.peakShape, terminal.peakBucket,
                                        terminal.peakMin, terminal.peakMax });
                  terminal.peakClipId = 0;
                  terminal.peakBucket = -1;
               }
               continue;
            }
            float mix[3] = { w.gain * laneGain, w.panL, w.panR };
            if (ramp != nullptr)
            {
               if (ramp->clipId != w.clipId || (i == 0 && !continues))
               {
                  ramp->clipId = w.clipId;
                  for (int k = 0; k < 3; k++)
                     ramp->cur[k] = ramp->target[k] = mix[k];
                  ramp->left = 0;
               }
               else if (mix[0] != ramp->target[0] || mix[1] != ramp->target[1] || mix[2] != ramp->target[2])
               {
                  for (int k = 0; k < 3; k++)
                  {
                     ramp->target[k] = mix[k];
                     ramp->step[k] = (mix[k] - ramp->cur[k]) / (float)rampSamples;
                  }
                  ramp->left = rampSamples;
               }
               if (ramp->left > 0)
               {
                  ramp->left--;
                  for (int k = 0; k < 3; k++)
                     ramp->cur[k] = ramp->left == 0 ? ramp->target[k] : ramp->cur[k] + ramp->step[k];
               }
               for (int k = 0; k < 3; k++)
                  mix[k] = ramp->cur[k];
            }
            double env = (double)mix[0];
            const double sinceStart = beat - w.startBeat;
            const double untilEnd = w.endBeat - beat;
            if (w.fadeInBeats > 0.0 && sinceStart < w.fadeInBeats)
               env *= sinceStart / w.fadeInBeats;
            if (w.fadeOutBeats > 0.0 && untilEnd < w.fadeOutBeats)
               env *= untilEnd / w.fadeOutBeats;
            if (declickBeats > 0.0)
            {
               if (!w.abutsPrev && sinceStart < declickBeats)
                  env *= sinceStart / declickBeats;
               if (!w.abutsNext && untilEnd < declickBeats)
                  env *= untilEnd / declickBeats;
            }
            mEnvScratch[i] = (float)(env < 0.0 ? 0.0 : env);
            mPanLScratch[i] = mix[1];
            mPanRScratch[i] = mix[2];
            if (ramp != nullptr)
            {
               ramp->level = mEnvScratch[i];
               ramp->fadeStep = 0.0f;
            }

            // Live waveform bucket (WP8). Measured on the clip's own
            // material BEFORE the envelope and both gains, so editing a
            // fade, a clip gain or a lane gain does not invalidate what has
            // already been drawn - only the four fields that change what
            // material the clip holds do (the panel clears on those).
            const int bucket = (int)((beat - w.startBeat) * kClipPeakBucketsPerBeat);
            if (bucket != terminal.peakBucket || w.clipId != terminal.peakClipId)
            {
               // Only complete buckets are published: the one in progress is
               // flushed when the playhead crosses out of it, which is also
               // why a stopped playhead leaves its last bucket unfilled.
               if (terminal.peakBucket >= 0 && terminal.peakClipId != 0 && !mRunningTail)
                  mClipPeaks.Write({ terminal.peakClipId, terminal.peakShape, terminal.peakBucket,
                                     terminal.peakMin, terminal.peakMax });
               terminal.peakClipId = w.clipId;
               terminal.peakShape = w.shape;
               terminal.peakBucket = bucket;
               terminal.peakMin = 0.0f;
               terminal.peakMax = 0.0f;
            }
            for (int ch = 0; ch < srcCh; ch++)
            {
               const float v = src.channels[ch][i];
               if (v < terminal.peakMin) terminal.peakMin = v;
               if (v > terminal.peakMax) terminal.peakMax = v;
            }
         }
         terminal.windowCursor = cursor;
         if (ramp != nullptr)
         {
            ramp->block = mBlockSerial;
            ramp->generation = list->generation;
            ramp->lastOut[0] = ramp->lastOut[1] = 0.0f; // the mix below sets them
         }
         if (ramp != nullptr)
            ramp->nextBeat = blockStartBeat + (playing ? (double)numFrames * beatsPerSample : 0.0);

         if (numChannels >= 2)
         {
            for (int i = 0; i < numFrames; i++)
            {
               const float env = mEnvScratch[i];
               if (env <= 0.0f)
                  continue;
               const float pL = mPanLScratch[i];
               const float pR = mPanRScratch[i];
               float inL = src.channels[0][i];
               float inR = srcCh > 1 ? src.channels[1][i] : inL;
               if (srcCh > numChannels)
               {
                  // Multichannel polyphonic bus: sum all lanes equally to L/R
                  // so no voice is dropped or hard-panned.
                  float sum = 0.0f;
                  for (int vc = 0; vc < srcCh; vc++)
                     sum += src.channels[vc][i];
                  inL = inR = sum;
               }

               float outL = inL * pL;
               float outR = inR * pR;
               if (pL > 1.0f && pR < 1.0f)
               {
                  const float fold = (1.0f - pR);
                  outL = (inL + inR * fold * 0.5f) * (pL / (1.0f + fold * 0.5f));
               }
               else if (pR > 1.0f && pL < 1.0f)
               {
                  const float fold = (1.0f - pL);
                  outR = (inR + inL * fold * 0.5f) * (pR / (1.0f + fold * 0.5f));
               }

               deviceBuffer.channels[0][i] += outL * gain * env;
               deviceBuffer.channels[1][i] += outR * gain * env;
               if (ramp != nullptr && i == numFrames - 1)
               {
                  ramp->lastOut[0] = outL * gain * env;
                  ramp->lastOut[1] = outR * gain * env;
               }
            }
            for (int ch = 2; ch < numChannels; ch++)
            {
               for (int i = 0; i < numFrames; i++)
                  deviceBuffer.channels[ch][i] += src.channels[ch][i] * gain * mEnvScratch[i];
            }
         }
         else
         {
            for (int ch = 0; ch < numChannels; ch++)
            {
               for (int i = 0; i < numFrames; i++)
                  deviceBuffer.channels[ch][i] += src.channels[ch][i] * gain * mEnvScratch[i];
               if (ramp != nullptr && ch < 2)
                  ramp->lastOut[ch] = src.channels[ch][numFrames - 1] * gain * mEnvScratch[numFrames - 1];
            }
         }
      }
      else if (terminal.numWindows > 0)
      {
         // A timeline terminal with no usable sample rate cannot place its
         // windows, and a terminal whose entire purpose is being gated must
         // fail to silence, not to unity gain - the flat-gain path below
         // would ignore the schedule, the disabled flag and the pause.
         // Unreachable today (a device callback always has a rate, and
         // ProcessOffline has Transport::AudioSampleRate()).
      }
      else if (terminal.mixToDevice)
      {
         if (srcCh > numChannels)
         {
            // Multichannel polyphonic bus -> stereo/mono device: sum all lanes
            // evenly so every voice reaches the output without drops or bias.
            for (int i = 0; i < numFrames; i++)
            {
               float sum = 0.0f;
               for (int vc = 0; vc < srcCh; vc++)
                  sum += src.channels[vc][i];
               const float v = sum * gain;
               for (int ch = 0; ch < numChannels; ch++)
                  deviceBuffer.channels[ch][i] += v;
            }
         }
         else
         {
            for (int ch = 0; ch < numChannels; ch++)
               for (int i = 0; i < numFrames; i++)
                  deviceBuffer.channels[ch][i] += src.channels[std::min(ch, srcCh - 1)][i] * gain;
         }
      }

      const bool joinsSum = terminal.capture != nullptr && terminal.capture->joinSum.load(std::memory_order_relaxed) &&
                            mSumTarget.load(std::memory_order_acquire) != nullptr;
      if (terminal.capture != nullptr && (joinsSum || terminal.capture->enabled.load(std::memory_order_relaxed)))
      {
         // Always interleaved stereo for the WAV writer, regardless of the
         // topology's actual channel count - mono sources duplicate to both
         // channels, anything wider than stereo is summed down to it.
         // mInterleaveScratch is a fixed kAudioMaxBlockFrames*2 member (see
         // the PDC scratch comment above) - numFrames is already clamped to
         // kAudioMaxBlockFrames at the top of this function, so it always
         // fits; no resize() (the allocation this replaced) needed.
         for (int i = 0; i < numFrames; i++)
         {
            const float env = isTimelineClip ? mEnvScratch[i] : 1.0f;
            float l, r;
            if (srcCh > 2)
            {
               float sum = 0.0f;
               for (int vc = 0; vc < srcCh; vc++)
                  sum += src.channels[vc][i];
               l = r = sum * gain * env;
            }
            else
            {
               l = src.channels[0][i] * gain * env;
               r = srcCh > 1 ? src.channels[1][i] * gain * env : l;
            }
            mInterleaveScratch[(size_t)i * 2 + 0] = l;
            mInterleaveScratch[(size_t)i * 2 + 1] = r;
         }
         if (joinsSum)
         {
            for (int i = 0; i < numFrames * 2; i++)
               mSumScratch[i] += mInterleaveScratch[i];
         }
         else
            terminal.capture->Write(mInterleaveScratch, numFrames * 2);
      }
   }
   PlayRampTails(deviceBuffer, numFrames);
}

void AudioEngine::BeginCaptureSum(int numFrames)
{
   if (mSumTarget.load(std::memory_order_acquire) == nullptr)
      return;
   const int n = std::min(numFrames, kAudioMaxBlockFrames);
   for (int i = 0; i < n * 2; i++)
      mSumScratch[i] = 0.0f;
}

void AudioEngine::EndCaptureSum(int numFrames)
{
   AudioCaptureRing* target = mSumTarget.load(std::memory_order_acquire);
   if (target == nullptr || !target->enabled.load(std::memory_order_relaxed))
      return;
   target->Write(mSumScratch, std::min(numFrames, kAudioMaxBlockFrames) * 2);
}

// One block of a show-set switch: the tail list into scratch, the new list
// into the device buffer, then the two mixed - the tail at full level and
// the new list silent until the switch beat, then the new list in over 5 ms
// and the tail out over its fade (equal power, cos).
void AudioEngine::RunTail(Tail& tail, ProcessList* list, AudioBuffer& deviceBuffer, double* stageMs)
{
   const int numFrames = std::min(deviceBuffer.numFrames, kAudioMaxBlockFrames);
   const int numChannels = std::min(deviceBuffer.numChannels, kAudioMaxChannels);
   for (int ch = 0; ch < numChannels; ch++)
      mTailScratchChannels[ch] = mTailScratch[ch];
   AudioBuffer tailBuffer;
   tailBuffer.channels = mTailScratchChannels;
   tailBuffer.numChannels = numChannels;
   tailBuffer.numFrames = numFrames;

   // The tail's blocks continue the same transport, so it must not count as
   // the discontinuity detector's "previous block" for the new list.
   const double keepLastEnd = mLastBlockEndBeat;
   mRunningTail = true;
   RunTopology(tail.list, tailBuffer, nullptr);
   mRunningTail = false;
   mLastBlockEndBeat = keepLastEnd;
   RunTopology(list, deviceBuffer, stageMs);

   // Where in this block the switch lands.
   int switchAt = numFrames;
   const double sr = mSampleRate.load(std::memory_order_relaxed);
   Transport& transport = Transport::Instance();
   const double blockStart = transport.BlockStartBeats();
   const double beatsPerSample = sr > 0.0 ? (double)transport.BlockTempo() / (60.0 * sr) : 0.0;
   // A loop or seek that jumps back before the switch beat would never reach
   // it: switch now rather than hold the old patch forever.
   const bool jumpedBack = tail.lastBlockStart >= 0.0 && blockStart < tail.lastBlockStart;
   tail.lastBlockStart = blockStart;
   if (tail.switched)
      switchAt = 0;
   else if (tail.switchBeat < 0.0 || !transport.IsPlaying() || beatsPerSample <= 0.0 || blockStart >= tail.switchBeat ||
            jumpedBack)
      switchAt = 0;
   else
   {
      const double into = std::ceil((tail.switchBeat - blockStart) / beatsPerSample);
      if (into < (double)numFrames)
         switchAt = std::max(0, (int)into);
   }
   if (!tail.switched && switchAt < numFrames)
   {
      tail.switched = true;
      mLastSwitchBeat.store(blockStart + (double)switchAt * beatsPerSample, std::memory_order_relaxed);
      mSwitchLanded.store(true, std::memory_order_release);
   }

   const int inFrames = std::max(1, (int)(0.005 * (sr > 0.0 ? sr : 48000.0)));
   for (int i = 0; i < numFrames; i++)
   {
      float gNew = 0.0f, gTail = 1.0f;
      if (i >= switchAt)
      {
         gNew = tail.inPos >= inFrames ? 1.0f : (float)tail.inPos / (float)inFrames;
         tail.inPos++;
         const float x = std::min(1.0f, (float)tail.fadePos / (float)tail.fadeFrames);
         gTail = x >= 1.0f ? 0.0f : std::cos(1.5707964f * x);
         tail.fadePos++;
      }
      for (int ch = 0; ch < numChannels; ch++)
         deviceBuffer.channels[ch][i] = deviceBuffer.channels[ch][i] * gNew + mTailScratch[ch][i] * gTail;
   }
   if (tail.switched && tail.fadePos >= tail.fadeFrames && tail.inPos >= inFrames)
      tail.done.store(true, std::memory_order_release);
}

void AudioEngine::RunEntry(AudioTopologyEntry& entry, ProcessList* list, int numFrames, int numChannels,
                           float* (*compChannels)[kAudioMaxChannels], double* stageMs)
{
   const auto& bufChans = list->topology.bufferChannels;
   auto bufCh = [&](int idx) -> int {
      if (idx >= 0 && idx < (int)bufChans.size())
         return std::clamp(bufChans[(size_t)idx], 1, kAudioMaxChannels);
      return numChannels;
   };
   AudioBuffer inputViews[kAudioMaxNodeInputs];
   const AudioBuffer* inputPtrs[kAudioMaxNodeInputs];
   for (int i = 0; i < entry.numInputs; i++)
   {
      const int idx = entry.inputBufferIndices[i];
      if (idx < 0)
      {
         inputPtrs[i] = nullptr;
      }
      else if (entry.node->inputCompensation[i].IsActive())
      {
         const int inCh = bufCh(idx);
         AudioBuffer src = list->buffers[idx].View(numFrames, inCh);
         AudioBuffer delayed;
         delayed.channels = compChannels[i];
         delayed.numChannels = inCh;
         delayed.numFrames = numFrames;
         entry.node->inputCompensation[i].ProcessBlock(src, delayed);
         inputViews[i] = delayed;
         inputPtrs[i] = &inputViews[i];
      }
      else
      {
         inputViews[i] = list->buffers[idx].View(numFrames, bufCh(idx));
         inputPtrs[i] = &inputViews[i];
      }
   }
   const AudioBuffer* dry = (entry.bypassInput >= 0 && entry.bypassInput < entry.numInputs) ? inputPtrs[entry.bypassInput] : nullptr;
   // A just-reset module's inputs ramp in (AudioNode::inputGain). The pass-through stays unscaled.
   AudioBuffer rampViews[kAudioMaxNodeInputs];
   if (entry.node->inputGain < 1.0f && !entry.node->BypassSettled() && !entry.node->BlockSilent())
   {
      const double sr = mSampleRate.load(std::memory_order_relaxed);
      const float step = (float)(1.0 / (AudioNode::kBypassFadeSeconds * (sr > 0.0 ? sr : 48000.0)));
      const float from = entry.node->inputGain;
      for (int i = 0; i < entry.numInputs; i++)
      {
         const AudioBuffer* in = inputPtrs[i];
         // A delay-compensated pass-through pin already lives in compChannels: leave it.
         if (in == nullptr || (in == dry && entry.node->inputCompensation[i].IsActive()))
            continue;
         rampViews[i].channels = compChannels[i];
         rampViews[i].numChannels = in->numChannels;
         rampViews[i].numFrames = numFrames;
         for (int ch = 0; ch < in->numChannels; ch++)
         {
            float g = from;
            for (int f = 0; f < numFrames; f++)
            {
               g = g + step < 1.0f ? g + step : 1.0f;
               compChannels[i][ch][f] = in->channels[ch][f] * g;
            }
         }
         inputPtrs[i] = &rampViews[i];
      }
      entry.node->inputGain = from + step * (float)numFrames < 1.0f ? from + step * (float)numFrames : 1.0f;
   }
   const int numOuts = std::clamp(entry.numOutputs, 1, kAudioMaxNodeOutputs);
   AudioBuffer outputViews[kAudioMaxNodeOutputs];
   AudioBuffer* outputPtrs[kAudioMaxNodeOutputs];
   for (int o = 0; o < numOuts; o++)
   {
      int outIdx = entry.outputBufferIndices[o];
      if (outIdx < 0 && o == 0 && entry.outputBufferIndex >= 0)
         outIdx = entry.outputBufferIndex;
      if (outIdx >= 0 && outIdx < list->topology.numBuffers)
      {
         outputViews[o] = list->buffers[outIdx].View(numFrames, bufCh(outIdx));
         outputPtrs[o] = &outputViews[o];
      }
      else
      {
         outputPtrs[o] = nullptr;
      }
   }
   // Faded out by a switched-off group: silence, and no work. Its note
   // inputs still keep up (SkipNoteInput), or it would hold its producer's
   // ring for every other consumer and replay the backlog when switched on.
   if (entry.node->BlockSilent())
   {
      entry.node->SkipNoteInput();
      for (int o = 0; o < numOuts; o++)
         if (outputPtrs[o] != nullptr)
            for (int ch = 0; ch < outputPtrs[o]->numChannels; ch++)
               std::fill(outputPtrs[o]->channels[ch], outputPtrs[o]->channels[ch] + numFrames, 0.0f);
      return;
   }
   if (entry.node->BypassSettled())
   {
      // Bypassed and faded across: the module does no work.
      entry.node->SkipNoteInput();
   }
   else if (stageMs != nullptr)
   {
      const double t0 = NowMs();
      entry.node->ProcessBlockMulti(inputPtrs, entry.numInputs, outputPtrs, numOuts);
      const double t1 = NowMs();
      const int sId = (entry.stageId >= 0 && entry.stageId < kAudioStageCount) ? entry.stageId : (int)kAudioStageOther;
      stageMs[sId] += (t1 - t0);
      if (mNodeCostOn.load(std::memory_order_relaxed))
      {
         const float prev = entry.node->costMs.load(std::memory_order_relaxed);
         entry.node->costMs.store(prev + 0.05f * ((float)(t1 - t0) - prev), std::memory_order_relaxed);
      }
   }
   else
   {
      entry.node->ProcessBlockMulti(inputPtrs, entry.numInputs, outputPtrs, numOuts);
   }
   entry.node->FinishNoteDrain();
   entry.node->ApplyBypass(dry, outputPtrs, numOuts, numFrames, mSampleRate.load(std::memory_order_relaxed));
   entry.node->ApplyBlockGain(outputPtrs, numOuts, numFrames, mSampleRate.load(std::memory_order_relaxed));
   if (entry.partSlot >= 0 && mOfflineTaps == nullptr && outputPtrs[0] != nullptr)
   {
      const AudioBuffer& o = *outputPtrs[0];
      const float* right = o.numChannels > 1 ? o.channels[1] : o.channels[0];
      PartTap::Write(entry.partSlot, o.channels[0], right, numFrames,
                     NoteTap::gBlockBeat.load(std::memory_order_relaxed), NoteTap::gBeatsPerSample.load(std::memory_order_relaxed));
      if (LiveTap* ring = PartTap::gParts[entry.partSlot].ring.load(std::memory_order_acquire))
         ring->Write(o.channels[0], right, numFrames, NoteTap::gBlockBeat.load(std::memory_order_relaxed));
   }
   if (entry.node == mTappedNode.load(std::memory_order_relaxed) && mOfflineTaps == nullptr && outputPtrs[0] != nullptr)
   {
      const AudioBuffer& o = *outputPtrs[0];
      mNodeTap.Write(o.channels[0], o.numChannels > 1 ? o.channels[1] : o.channels[0], numFrames,
                     NoteTap::gBlockBeat.load(std::memory_order_relaxed));
   }
   if (mOfflineTaps == nullptr)
      for (const std::atomic<const AudioNode*>& quiet : mSilenced)
         if (quiet.load(std::memory_order_relaxed) == entry.node)
         {
            for (int o = 0; o < numOuts; o++)
               if (outputPtrs[o] != nullptr)
                  for (int ch = 0; ch < outputPtrs[o]->numChannels; ch++)
                     std::fill(outputPtrs[o]->channels[ch], outputPtrs[o]->channels[ch] + numFrames, 0.0f);
            break;
         }
   // A take of the layer (above) is before the fader, as on a desk; what is heard and metered is after it.
   if (mOfflineTaps == nullptr)
   {
      entry.node->ApplyMix(outputPtrs, numOuts, numFrames);
      if (entry.partSlot >= 0 && outputPtrs[0] != nullptr)
      {
         const AudioBuffer& o = *outputPtrs[0];
         float top = 0.0f;
         for (int ch = 0; ch < o.numChannels; ch++)
            for (int i = 0; i < numFrames; i++)
               top = std::max(top, std::fabs(o.channels[ch][i]));
         std::atomic<float>& level = PartTap::gParts[entry.partSlot].level;
         if (top > level.load(std::memory_order_relaxed))
            level.store(top, std::memory_order_relaxed);
      }
   }
   if (MeterRing* scope = entry.node->scopeRing.load(std::memory_order_acquire))
   {
      const int o = entry.node->scopeOutput.load(std::memory_order_relaxed);
      if (o >= 0 && o < numOuts && outputPtrs[o] != nullptr)
         entry.node->TapScope(*scope, *outputPtrs[o], numFrames);
   }
   if (mOfflineTaps != nullptr)
      for (OfflineTap& tap : *mOfflineTaps)
      {
         if (tap.node != entry.node || tap.output < 0 || tap.output >= numOuts || outputPtrs[tap.output] == nullptr)
            continue;
         const AudioBuffer& o = *outputPtrs[tap.output];
         const float* l = o.channels[0];
         const float* r = o.numChannels > 1 ? o.channels[1] : o.channels[0];
         tap.left.insert(tap.left.end(), l, l + numFrames);
         tap.right.insert(tap.right.end(), r, r + numFrames);
      }
}

// One thread's share of a parallel block: claim the next schedule position,
// wait for whatever it depends on (always an earlier position, so already
// claimed by a running thread - no deadlock, whoever is slow), run it,
// release its successors. Returns when every position is claimed or the
// block is over (a worker that wakes late sees another block's seq).
void AudioEngine::RunClaims(uint32_t seq, int worker)
{
   uint64_t c = mClaim.load(std::memory_order_acquire);
   bool fpSet = worker == 0;
   for (;;)
   {
      if ((uint32_t)(c >> 32) != seq || (c & 0xFFFF) >= ((c >> 16) & 0xFFFF))
         return;
      if (!mClaim.compare_exchange_weak(c, c + 1, std::memory_order_acq_rel, std::memory_order_acquire))
         continue;
      const int p = (int)(c & 0xFFFF);
      ProcessList* list = mJob.list;
      if (!fpSet)
      {
         if (AudioWorkerPool::ReadFpControl() != mJob.fpControl)
            AudioWorkerPool::WriteFpControl(mJob.fpControl);
         fpSet = true;
      }
      while (list->pending[p].load(std::memory_order_acquire) > 0)
         AudioWorkerPool::Relax();
      WorkerScratch* ws = worker > 0 ? mWorkerScratch[worker - 1].get() : nullptr;
      double* stageMs = nullptr;
      if (mJob.timed)
         stageMs = ws != nullptr ? ws->stageMs : mJob.stageMs;
      RunEntry(list->topology.order[list->runOrder[p]], list, mJob.numFrames, mJob.numChannels,
               ws != nullptr ? ws->compChannels : mCompScratchChannels, stageMs);
      for (int i = list->succStart[p]; i < list->succStart[p + 1]; i++)
         list->pending[list->succ[i]].fetch_sub(1, std::memory_order_acq_rel);
      mDone.fetch_add(1, std::memory_order_release);
      c = mClaim.load(std::memory_order_acquire);
   }
}

void AudioEngine::WorkerThunk(void* ctx, int worker)
{
   INFINITE_RT_SCOPE();
   AudioEngine* self = static_cast<AudioEngine*>(ctx);
   self->RunClaims((uint32_t)(self->mClaim.load(std::memory_order_acquire) >> 32), worker);
}

void AudioEngine::RenderThunk(float** buffers, int numChannels, int numFrames, void* userData)
{
   static_cast<AudioEngine*>(userData)->Process(buffers, numChannels, numFrames);
}

void AudioEngine::ProcessForTest(float** buffers, int numChannels, int numFrames, double sampleRate)
{
   if (mDeviceOpen.load(std::memory_order_acquire))
      return;
   const double was = mSampleRate.exchange(sampleRate, std::memory_order_relaxed);
   mLastCallbackMs.store(-1.0, std::memory_order_relaxed);
   Process(buffers, numChannels, numFrames);
   mSampleRate.store(was, std::memory_order_relaxed);
}

void AudioEngine::Process(float** buffers, int numChannels, int numFrames)
{
   AudioWorkerPool::FlushDenormalsToZero();
   INFINITE_RT_SCOPE();

   const double sampleRate = mSampleRate.load(std::memory_order_acquire);
   if (sampleRate > 0.0 && mNodeCostOn.load(std::memory_order_relaxed))
      mBlockBudgetMs.store((float)(1000.0 * numFrames / sampleRate), std::memory_order_relaxed);
   // Only arm and check callback-gap timing once Start() has published the
   // negotiated sample rate: a callback firing during AudioDeviceOpen() before
   // mSampleRate > 0 would otherwise stamp mLastCallbackMs early and cause the
   // first post-Start callback to measure the setup window as a false gap.
   if (sampleRate > 0.0)
   {
      const double nowMs = NowMs();
      const double lastMs = mLastCallbackMs.load(std::memory_order_relaxed);
      if (lastMs >= 0.0)
      {
         const double expectedGapMs = 1000.0 * (double)numFrames / sampleRate;
         const double actualGapMs = nowMs - lastMs;
         if (actualGapMs > expectedGapMs * kXrunGapMultiplier)
            mCallbackGaps.fetch_add(1, std::memory_order_relaxed);
      }
      mLastCallbackMs.store(nowMs, std::memory_order_relaxed);
   }

   AudioBuffer buffer;
   buffer.channels = buffers;
   buffer.numChannels = numChannels;
   buffer.numFrames = numFrames;

   double stageMs[kAudioStageCount] = { 0.0 };
   const double topologyStartMs = NowMs();
   ProcessList* list = mCurrent.load(std::memory_order_acquire);
   Tail* tail = mTail.load(std::memory_order_acquire);
   if (tail != nullptr && (tail->done.load(std::memory_order_relaxed) || tail->list == list))
      tail = nullptr; // finished, or published but not yet swapped in

   // One callback is one block, except where it crosses the loop end: it is cut there, so the
   // wrap, and every note and clip on either side of it, lands on its own sample.
   float* segmentChannels[kAudioMaxChannels];
   const int segmentChannelCount = std::min(numChannels, kAudioMaxChannels);
   for (int done = 0; done < numFrames;)
   {
      Transport& transport = Transport::Instance();
      const int frames = transport.BlockFrames(numFrames - done);
      for (int ch = 0; ch < segmentChannelCount; ch++)
         segmentChannels[ch] = buffers[ch] + done;
      AudioBuffer segment;
      segment.channels = segmentChannels;
      segment.numChannels = segmentChannelCount;
      segment.numFrames = frames;

      transport.AdvanceAudioClock(frames);
      double segmentStageMs[kAudioStageCount] = { 0.0 };
      NoteTap::SetBlock(transport.BlockStartBeats(),
                        sampleRate > 0.0 ? (double)transport.BlockTempo() / 60.0 / sampleRate : 0.0);
      BeginCaptureSum(frames);
      if (tail != nullptr)
         RunTail(*tail, list, segment, segmentStageMs);
      else
         RunTopology(list, segment, segmentStageMs);
      EndCaptureSum(frames);
      for (int i = 0; i < kAudioStageCount; i++)
         stageMs[i] += segmentStageMs[i];

      const double beatsPerSample =
         sampleRate > 0.0 ? std::max(1.0, (double)transport.BlockTempo()) / 60.0 / sampleRate : 0.0;
      mStudioLoop.ProcessBlock(segment, transport.IsPlaying(), transport.BlockStartBeats(), beatsPerSample);
      // The metronome sits after the graph: it is not a node, so it never reaches an Audio Out
      // recording. BlockStartBeats() is the block's first sample.
      if (mMetronomeOn.load(std::memory_order_relaxed) && transport.IsPlaying() && sampleRate > 0.0)
      {
         const double samplesPerBeat = sampleRate * 60.0 / std::max(1.0, (double)transport.BlockTempo());
         mMetronome.RenderAdd(segmentChannels, std::min(numChannels, 2), frames, transport.BlockStartBeats(),
                              samplesPerBeat, transport.BeatsPerBar(), sampleRate,
                              mMetronomeVolume.load(std::memory_order_relaxed),
                              mMetronomeAccent.load(std::memory_order_relaxed));
      }
      else
         mMetronome.Reset();
      done += frames;
   }
   // Published after RunTopology fully returns, so a main-thread reader never
   // observes this generation as "completed" while entry.node->ProcessBlock
   // calls against `list`'s (possibly about-to-be-retired) nodes are still
   // in flight - see CompletedGeneration()'s doc comment. A tail still
   // playing holds it at the tail's generation: its nodes are retired on
   // the main thread but this thread is still running them.
   if (tail != nullptr && !tail->done.load(std::memory_order_relaxed))
      mCompletedGeneration.store(tail->list->generation, std::memory_order_release);
   else if (list != nullptr)
      mCompletedGeneration.store(list->generation, std::memory_order_release);
   {
      float peak = 0.0f;
      double sumSq = 0.0;
      uint64_t nonFinite = 0, over = 0;
      const int checkChannels = std::min(numChannels, 2);
      for (int ch = 0; ch < checkChannels; ch++)
         for (int i = 0; i < numFrames; i++)
         {
            const float a = std::fabs(buffers[ch][i]);
            peak = std::max(peak, a);
            if (!(a <= 1e30f)) // NaN or inf: std::max above skips a NaN, this does not
               nonFinite++;
            else
            {
               sumSq += (double)a * (double)a;
               if (a > 1.0f)
                  over++;
            }
         }
      AccumulateCheckWindow(peak, sumSq, (uint64_t)numFrames * (uint64_t)std::max(checkChannels, 1), nonFinite, over);
      if (checkChannels > 0)
         mLiveTap.Write(buffers[0], buffers[checkChannels - 1], numFrames, Transport::Instance().Beats());
      if (peak < mBlockPeakFloor.load(std::memory_order_relaxed))
         mBlockPeakFloor.store(peak, std::memory_order_relaxed);
      if (peak > mBlockPeakCeil.load(std::memory_order_relaxed))
         mBlockPeakCeil.store(peak, std::memory_order_relaxed);
   }
   // Deliberately after RunTopology, not part of it: the preview is not in
   // the node topology at all, so it stays audible (and unaffected by
   // bypass/the transport) across a topology swap, and even with nothing
   // patched to an Audio Out.
   mPreviewPlayer.ProcessBlock(buffer);
   // Last touch on the device buffer: every capture ring was written inside RunTopology, before this.
   ApplyMonitor(buffer);
   const double topologyMs = NowMs() - topologyStartMs;
   NoteMasterOvers(buffer);

   if (sampleRate > 0.0)
   {
      const double expectedGapMs = 1000.0 * (double)numFrames / sampleRate;
      const double instantLoad = expectedGapMs > 0.0 ? topologyMs / expectedGapMs : 0.0;
      // Deadline miss: this block's render used the whole period, so the
      // device was handed it late. Same measurement as the cb_load meter.
      if (expectedGapMs > 0.0 && topologyMs >= expectedGapMs)
         mXrunDeadline.fetch_add(1, std::memory_order_relaxed);
      const double prevLoad = mLastBlockLoad.load(std::memory_order_relaxed);
      mLastBlockLoad.store(prevLoad + kLoadSmoothing * (instantLoad - prevLoad), std::memory_order_relaxed);
      mRawLoadHistory.Push((float)instantLoad);
      if (expectedGapMs > 0.0)
      {
         for (int s = 0; s < kAudioStageCount; s++)
            mStageLoadHistory[s].Push((float)(stageMs[s] / expectedGapMs));
      }
   }
}
