#pragma once
// A copy of the notes that reach instruments, for the live score (docs/plans/live-coding/SCORE.md). Written on the
// audio threads as NoteEventQueue::Push runs: lock-free, no allocation. Read on the main thread.
#include <atomic>
#include <cstdint>

namespace NoteTap
{
   constexpr uint64_t kSlots = 4096;

   struct Slot
   {
      std::atomic<uint64_t> seq { 0 };   // 1 + the event's number, set last
      std::atomic<const void*> queue { nullptr };
      std::atomic<double> beat { 0.0 };
      std::atomic<int> note { 0 }, voice { 0 };
      std::atomic<float> velocity { 0.0f };
      std::atomic<bool> on { false };
   };

   inline Slot gSlots[kSlots];
   inline std::atomic<uint64_t> gCount { 0 };
   // The block being processed, set by the engine before its nodes run.
   inline std::atomic<double> gBlockBeat { 0.0 }, gBeatsPerSample { 0.0 };

   inline void SetBlock(double beat, double beatsPerSample)
   {
      gBlockBeat.store(beat, std::memory_order_relaxed);
      gBeatsPerSample.store(beatsPerSample, std::memory_order_relaxed);
   }

   inline void Record(const void* queue, int note, float velocity, bool on, int frameOffset, int voice)
   {
      const uint64_t n = gCount.fetch_add(1, std::memory_order_relaxed);
      Slot& s = gSlots[n % kSlots];
      s.seq.store(0, std::memory_order_relaxed);
      s.queue.store(queue, std::memory_order_relaxed);
      s.beat.store(gBlockBeat.load(std::memory_order_relaxed) + frameOffset * gBeatsPerSample.load(std::memory_order_relaxed), std::memory_order_relaxed);
      s.note.store(note, std::memory_order_relaxed);
      s.velocity.store(velocity, std::memory_order_relaxed);
      s.on.store(on, std::memory_order_relaxed);
      s.voice.store(voice, std::memory_order_relaxed);
      s.seq.store(n + 1, std::memory_order_release);
   }
}
