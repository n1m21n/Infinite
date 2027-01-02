#pragma once
// A loudness outline of each instrument's own output, for the live screen's lanes: the peak in every
// 1/32 beat. Written on the audio threads (one writer a part), read on the main thread; no locks, no allocation.
#include "audio/LiveTap.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

class AudioNode;

namespace PartTap
{
   constexpr int kParts = 32;
   constexpr int kSlotsPerBeat = 32;
   constexpr int kSlots = kSlotsPerBeat * 64;   // beats kept
   constexpr int kQueues = 4;

   struct Part
   {
      std::atomic<const AudioNode*> node { nullptr };
      std::atomic<const void*> queues[kQueues];   // the note queues it plays from
      std::atomic<int64_t> at[kSlots];            // which slot of the song each entry holds
      std::atomic<float> peak[kSlots];
      // The part's sound itself, for an agent to hear one layer alone. Made on the main thread the first time one
      // is needed and kept; `since` is where this node's sound starts in it.
      std::atomic<LiveTap*> ring { nullptr };
      std::atomic<uint64_t> since { 0 };
      std::atomic<float> level { 0.0f };          // loudest sample sent on since the main thread last took it
   };

   inline Part gParts[kParts];

   inline void Put(Part& p, int64_t slot, float peak)
   {
      if (slot < 0)
         return;
      const int i = (int)(slot % kSlots);
      if (p.at[i].load(std::memory_order_relaxed) != slot)
      {
         p.peak[i].store(0.0f, std::memory_order_relaxed);
         p.at[i].store(slot, std::memory_order_relaxed);
      }
      if (peak > p.peak[i].load(std::memory_order_relaxed))
         p.peak[i].store(peak, std::memory_order_relaxed);
   }

   inline void Write(int part, const float* l, const float* r, int frames, double beat, double beatsPerSample)
   {
      if (part < 0 || part >= kParts || beatsPerSample <= 0.0)
         return;
      Part& p = gParts[part];
      int64_t slot = (int64_t)std::floor(beat * kSlotsPerBeat);
      float top = 0.0f;
      for (int i = 0; i < frames; i++)
      {
         const int64_t now = (int64_t)std::floor((beat + i * beatsPerSample) * kSlotsPerBeat);
         if (now != slot)
         {
            Put(p, slot, top);
            slot = now, top = 0.0f;
         }
         top = std::max(top, std::max(std::fabs(l[i]), std::fabs(r[i])));
      }
      Put(p, slot, top);
   }

   // The peak at a slot of the song, or 0.
   inline float Read(int part, int64_t slot)
   {
      if (slot < 0)
         return 0.0f;
      const Part& p = gParts[part];
      const int i = (int)(slot % kSlots);
      return p.at[i].load(std::memory_order_relaxed) == slot ? p.peak[i].load(std::memory_order_relaxed) : 0.0f;
   }
}
