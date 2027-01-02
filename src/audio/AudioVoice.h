#pragma once

#include <cmath>
#include <cstdint>
#include <vector>

// Fixed-voice-count polyphony: an ADSR envelope per voice, plus a
// round-robin/oldest-steal allocator on top. Both classes are written as if
// NoteOn/NoteOff/Process run on the real-time audio thread (P3 will call
// them that way once MIDI is wired to an audio-backed INode) - no
// allocation, no locks, no unbounded loops in any of the per-call paths.
// The allocator's own storage is sized once at construction (main thread),
// never resized afterward.
class Envelope
{
public:
   void SetSampleRate(double sr)
   {
      mSampleRate = sr > 0.0 ? sr : 44100.0;
      mSoftCoef = 1.0f - (float)std::exp(-1.0 / (kSoftSec * mSampleRate));
   }

   // Rounds the corners of the straight segments (a short one-pole on the
   // output), so a 0 ms attack or release and the turn into the decay do not
   // click. Off by default: an amp envelope turns it on unless its node's
   // "snap" is set.
   void SetSoft(bool soft)
   {
      if (soft && !mSoft)
         mOut = mLevel;
      mSoft = soft;
   }

   void SetADSR(float attackMs, float decayMs, float sustainLevel, float releaseMs)
   {
      mSustainLevel = sustainLevel < 0.0f ? 0.0f : (sustainLevel > 1.0f ? 1.0f : sustainLevel);
      mAttackInc = SegmentInc(attackMs);
      mDecayInc = SegmentInc(decayMs, 1.0f - mSustainLevel);
      mReleaseMs = releaseMs;
   }

   void NoteOn()
   {
      mStage = Stage::Attack;
   }

   // Forces the level back to silence. Deliberately NOT folded into NoteOn():
   // a retrigger that keeps mLevel is what makes legato and same-note replay
   // click-free, so this is only for the caller that genuinely needs the new
   // note to start from zero - a stolen voice, whose oscillator phase and
   // filter state are about to be reset out from under a still-loud level.
   void ResetLevel()
   {
      mLevel = 0.0f;
      mOut = 0.0f;
   }

   void NoteOff()
   {
      if (mStage != Stage::Idle)
      {
         mReleaseInc = SegmentInc(mReleaseMs, mLevel);
         mStage = Stage::Release;
      }
   }

   float Process()
   {
      switch (mStage)
      {
         case Stage::Idle:
            mLevel = 0.0f;
            break;

         case Stage::Attack:
            mLevel += mAttackInc;
            if (mLevel >= 1.0f)
            {
               mLevel = 1.0f;
               mStage = Stage::Decay;
            }
            break;

         case Stage::Decay:
            mLevel -= mDecayInc;
            if (mLevel <= mSustainLevel)
            {
               mLevel = mSustainLevel;
               mStage = Stage::Sustain;
            }
            break;

         case Stage::Sustain:
            mLevel = mSustainLevel;
            break;

         case Stage::Release:
            mLevel -= mReleaseInc;
            if (mLevel <= 0.0f)
            {
               mLevel = 0.0f;
               mStage = Stage::Idle;
            }
            break;
      }
      if (!mSoft)
         return mLevel;
      mOut += (mLevel - mOut) * mSoftCoef;
      if (mStage == Stage::Idle && mOut < 1.0e-4f)
         mOut = 0.0f;
      return mOut;
   }

   bool IsActive() const { return mStage != Stage::Idle || (mSoft && mOut > 0.0f); }
   float Level() const { return mLevel; }

private:
   enum class Stage
   {
      Idle,
      Attack,
      Decay,
      Sustain,
      Release
   };

   // Linear per-sample increment to cross a distance of `span` (default:
   // the full 0..1 range) over durationMs at the current sample rate.
   float SegmentInc(float durationMs, float span = 1.0f) const
   {
      const float samples = durationMs * 0.001f * (float)mSampleRate;
      return samples > 0.0f ? span / samples : span;
   }

   static constexpr double kSoftSec = 0.0015;

   double mSampleRate = 44100.0;
   bool mSoft = false;
   float mSoftCoef = 1.0f;
   float mOut = 0.0f; // the rounded level, while mSoft
   Stage mStage = Stage::Idle;
   float mLevel = 0.0f;
   float mAttackInc = 1.0f;
   float mDecayInc = 1.0f;
   float mReleaseInc = 1.0f;
   float mSustainLevel = 1.0f;
   float mReleaseMs = 0.0f;
};

class VoiceAllocator
{
public:
   explicit VoiceAllocator(int maxVoices);

   void SetSampleRate(double sr);
   void SetADSR(float attackMs, float decayMs, float sustainLevel, float releaseMs);

   // Returns the voice index used (steals the oldest active voice if every
   // voice is already busy).
   int NoteOn(int midiNote, float velocity, int voiceId);

   // Releases the envelope of whichever voice currently holds voiceId (a
   // no-op if no voice holds it). Does not free the slot immediately - the
   // envelope's release stage does that once IsActive() goes false.
   void NoteOff(int voiceId);

   // Restricts NoteOn() to the first n voices (1..NumVoices()). For a node that
   // only renders its first n voices: a note allocated past n would never have
   // its envelope advanced, so it would sound silent and never free its slot.
   void SetActiveLimit(int n)
   {
      mLimit = n < 1 ? 1 : (n > (int)mVoices.size() ? (int)mVoices.size() : n);
   }

   int NumVoices() const { return (int)mVoices.size(); }
   int NoteAt(int voiceIndex) const { return mVoices[voiceIndex].note; }
   float VelocityAt(int voiceIndex) const { return mVoices[voiceIndex].velocity; }
   Envelope& EnvelopeAt(int voiceIndex) { return mVoices[voiceIndex].envelope; }
   bool IsVoiceActive(int voiceIndex) const { return mVoices[voiceIndex].envelope.IsActive(); }

private:
   struct Voice
   {
      int note = -1;
      int voiceId = 0;
      float velocity = 0.0f;
      uint64_t age = 0; // higher = more recently triggered
      Envelope envelope;
   };

   std::vector<Voice> mVoices;
   int mRoundRobinCursor = 0;
   int mLimit = 0; // 0 = all voices (until SetActiveLimit is called)
   uint64_t mNextAge = 1;
};
