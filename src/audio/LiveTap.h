#pragma once
// The last few seconds of what the app actually played, for `live.hear` (docs/plans/live-coding/README.md).
// The audio thread writes after the master, never waits and never allocates; the main thread copies. Samples are
// relaxed atomics, so a read racing a write is defined, and Read drops anything overwritten while it copied.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <vector>

class LiveTap
{
public:
   static constexpr size_t kFrames = 1u << 20;   // about 21 s at 48 kHz; half of it is readable, well clear of the writer

   LiveTap() : mLeft(kFrames), mRight(kFrames) {}

   // Audio thread only. `beat` is the transport position at the end of this block.
   void Write(const float* left, const float* right, int frames, double beat)
   {
      uint64_t at = mWritten.load(std::memory_order_relaxed);
      for (int i = 0; i < frames; i++, at++)
      {
         mLeft[at % kFrames].store(left[i], std::memory_order_relaxed);
         mRight[at % kFrames].store(right[i], std::memory_order_relaxed);
      }
      mBeat.store(beat, std::memory_order_relaxed);
      mWritten.store(at, std::memory_order_release);
   }

   uint64_t Written() const { return mWritten.load(std::memory_order_acquire); }
   double EndBeat() const { return mBeat.load(std::memory_order_relaxed); }

   // The newest `frames` (fewer if fewer were played). Returns the index of the first one copied.
   uint64_t Read(size_t frames, std::vector<float>& left, std::vector<float>& right) const
   {
      const uint64_t end = Written();
      const uint64_t n = std::min<uint64_t>({ end, frames, kFrames / 2 });
      left.resize((size_t)n);
      right.resize((size_t)n);
      for (uint64_t i = 0; i < n; i++)
      {
         left[(size_t)i] = mLeft[(end - n + i) % kFrames].load(std::memory_order_relaxed);
         right[(size_t)i] = mRight[(end - n + i) % kFrames].load(std::memory_order_relaxed);
      }
      return end - n;
   }

   // Everything from `from` on (a recording reads it piece by piece). Returns the index of the first frame
   // copied, later than `from` if the reader fell so far behind that some was overwritten.
   uint64_t ReadFrom(uint64_t from, std::vector<float>& left, std::vector<float>& right) const
   {
      const uint64_t end = Written();
      const uint64_t start = std::max(std::min(from, end), end > kFrames / 2 ? end - kFrames / 2 : 0);
      left.resize((size_t)(end - start));
      right.resize((size_t)(end - start));
      for (uint64_t i = start; i < end; i++)
      {
         left[(size_t)(i - start)] = mLeft[i % kFrames].load(std::memory_order_relaxed);
         right[(size_t)(i - start)] = mRight[i % kFrames].load(std::memory_order_relaxed);
      }
      return start;
   }

private:
   std::vector<std::atomic<float>> mLeft, mRight;
   std::atomic<uint64_t> mWritten { 0 };
   std::atomic<double> mBeat { 0.0 };
};
