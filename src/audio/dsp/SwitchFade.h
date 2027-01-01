#pragma once

#include <algorithm>

// A discrete selector (a mode, a stage count, a filter type) changes what the
// numbers in a kernel mean, so applying it between two samples steps the
// output. SwitchFade takes the wet signal down, reports the one sample where
// the new choice takes over (the kernel clears or snaps its state there), and
// brings it back up. At rest Gain() is exactly 1.
struct SwitchFade
{
   static constexpr float kFadeSeconds = 0.004f; // each way

   void Prepare(double sampleRate) { mStep = (float)(1.0 / std::max(1.0, kFadeSeconds * sampleRate)); }
   // The next Tick takes its target as it is, with no fade.
   void Reset()
   {
      mPrimed = false;
      mPending = false;
      mGain = 1.0f;
   }

   // Audio thread, once per sample, before the sample is processed. True on
   // the sample where Active() changes.
   bool Tick(int target)
   {
      if (!mPrimed)
      {
         mPrimed = true;
         mActive = target;
         return false;
      }
      if (target != mActive)
         mPending = true;
      if (mPending)
      {
         mGain -= mStep;
         if (mGain > 0.0f)
            return false;
         mGain = 0.0f;
         mPending = false;
         const bool changed = mActive != target;
         mActive = target;
         return changed;
      }
      if (mGain < 1.0f)
         mGain = std::min(1.0f, mGain + mStep);
      return false;
   }

   int Active() const { return mActive; }
   bool Primed() const { return mPrimed; }
   float Gain() const { return mGain; }
   bool Fading() const { return mPending; }

private:
   int mActive = 0;
   float mGain = 1.0f;
   float mStep = 1.0f / 192.0f;
   bool mPrimed = false;
   bool mPending = false;
};
