#pragma once

#include <memory>
#include <string>
#include <vector>

#include "core/AudioCable.h"
#include "core/INode.h"
#include "audio/AudioMod.h"
#include "audio/EffectDefs.h"

class AudioEffectRuntime; // AudioNode subclass, defined in AudioEffectNode.cpp
class ShapeTune;

// One class serves every entry in the EffectDefs table (Audio Filter today;
// Dynamics/Delay/Reverb/Drive/Stereo/Pitch Time later) - exactly the way
// FilterNode serves every FilterDef (core/FilterDefs.h/FilterNode.h). See
// docs/plans/audio/P3c-P3a2-design.md §0.4.
//
// What is genuinely table-driven here: a param's declaration, its
// VisitParams save/load key, and its push to the runtime all walk the *same*
// EffectDef::params list (VisitParams below, and AudioEffectRuntime::
// PushParams in the .cpp), so the "declared it for the UI but forgot to wire
// it into the mailbox" bug class - the one AUDIOPARAMSWEEPTEST exists to
// catch - cannot happen: there is exactly one list.
//
// What is deliberately NOT table-driven: which controls land in Tier 1 vs
// Tier 2, and how a dynamic selection (Audio Filter's Tier 1 follows
// whichever band is selected) maps onto them. The design doc gives the
// visualizers this same carve-out for the same reason - heterogeneity, not
// oversight, since a frequency-response curve, a goniometer and a transfer
// curve share nothing. This node's body stays a per-effect Draw*Body
// function, exactly like every other audio node in this tree (GainNode,
// MixerNode and WavetableNode all hand-write their own body despite sharing
// the BeginAudioBody/AudioKnobRow/BeginAudioSection grammar) - see
// audio-node-ui-system.md.
class AudioEffectNode : public INode, public IAudioSource, public AudioMod::IAudioModTarget
{
public:
   static INode* CreateFor(const EffectDef& def) { return new AudioEffectNode(def); }

   explicit AudioEffectNode(const EffectDef& def);
   ~AudioEffectNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   // Main thread only. Shape Resonator's "tune shape" search (ShapeTune.h): started from its body, stepped by cooking.
   void StartShapeTune();
   const ShapeTune* ShapeTuning() const { return mShapeTune.get(); }
   void VisitParams(ParamVisitor& v) override;
   // A patch saved before Patch rev 4 keeps the sound it was made with.
   void BeforeLoadRev4() override { oldSound = mDef.hasOldSound; }
   bool OldSound() const { return oldSound; }

   INode* BypassSource() override { return input.GetSource(); }
   AudioNode* GetAudioNode() override;
   // Slot 1 (sidechain) only exists for an EffectDef with hasSidechain set
   // (Dynamics) - every other effect's contiguous-slot count stops at 1, the
   // same generic mechanism CollectAudioChain (main.cpp) already walks for
   // every node's input pins.
   AudioCable* AudioInputSlot(int slot) override
   {
      if (slot == 0)
         return &input;
      if (slot == 1 && mDef.hasSidechain)
         return &sidechainInput;
      return nullptr;
   }
   // Slot 1 doubles as the geometry pin for an effect with hasGeometryInput
   // (Shape Resonator); a def never sets both it and hasSidechain.
   IGeometrySource** GeometryInputSlot(int slot) override
   {
      return (slot == 1 && mDef.hasGeometryInput) ? &geometry : nullptr;
   }
   const char* InputLabel(int slot) const override
   {
      if (slot == 0)
         return "audio";
      if (slot == 1 && mDef.hasGeometryInput)
         return "shape";
      if (slot == 1 && mDef.hasSidechain)
         return mDef.sidechainLabel;
      return nullptr;
   }

   const EffectDef& Def() const { return mDef; }

   // Index-based, mirroring FilterNode::ParamPtr - the table (mDef.params) is
   // shared across every AudioEffectNode of this kind, so an index into it is
   // the stable handle UI code binds ModKnob/AudioSlider to directly.
   float* ParamPtr(size_t index) { return &mParamValues[index]; }
   float Param(size_t index) const { return mParamValues[index]; }
   // -1 if `name` isn't in this effect's table. A linear search over a
   // couple dozen entries, fine at UI/CookIfNeeded rates; not called from the
   // audio thread.
   int ParamIndex(const char* name) const;
   float* ParamPtr(const char* name)
   {
      const int i = ParamIndex(name);
      return i >= 0 ? &mParamValues[i] : nullptr;
   }
   float Param(const char* name) const
   {
      const int i = ParamIndex(name);
      return i >= 0 ? mParamValues[i] : 0.0f;
   }

   // Universal per §0.5: every effect has a dry/wet mix. A dedicated field
   // rather than a table row, so the rule is enforced by construction (every
   // AudioEffectNode has one) rather than left to each EffectDef to remember
   // to declare - the same reasoning kAudioNarrowWidth exists for.
   float mix = 1.0f;
   // Saved only for an EffectDef with hasOldSound. No control: set by loading
   // an older patch, and saved again so it stays that way.
   bool oldSound = false;

   float Level() const { return mLevel; }
   int LatencySamples() const;
   // Main thread only. Post-mix mono samples for a live spectrum trace (EQ's
   // visualizer is the only caller today) - returns 0 if the audio node
   // hasn't been created yet (no CookIfNeeded call landed before this draw).
   int ReadSpectrumSamples(float* out, int maxCount);
   // Main thread only. Shape Resonator: frequencies (Hz) of the modes now
   // ringing; *solving is set while a mesh solve is still running. 0 for any
   // other effect.
   int ReadModeFrequencies(float* out, int maxCount, bool* solving = nullptr);
   // Main thread only. Convolution Reverb: the impulse response now sounding
   // as peak levels in dB over *seconds; 0 before the first one is built or
   // for any other effect. *building is set while a new one is being made,
   // *usingFile when it came from filePath, and *fileError (may be null)
   // points at why a set file could not be used, or at an empty string.
   int ReadImpulseEnvelope(float* outDb, int maxCount, float* seconds, bool* building = nullptr,
                           bool* usingFile = nullptr, const std::string** fileError = nullptr);
   // AudioMod::IAudioModTarget: routes audio-thread-capable modulators straight
   // into AudioEffectRuntime's lock-free PlanBox, bypassing ParamMailbox's 60 Hz step.
   int AudioModParamFor(const float* member) const override;
   void PublishAudioModPlan(const AudioMod::Plan& plan) override;
   bool SupportsKernelAudioMod() const;

   // Main thread only. See IEffectKernel::Preparing.
   bool KernelPreparing() const;
   // Kernel-published extra meter values beyond AudioEffectRuntime's own
   // generic post-mix peak - Dynamics publishes {instantaneous input dB,
   // gain-reduction dB} for its transfer-curve visualizer's operating-point
   // dot and GR bar. 0 for any index a kernel doesn't publish. See
   // IEffectKernel::ExtraMeter.
   static constexpr int kMaxExtraMeterValues = 4;
   float ExtraMeterValue(int index) const
   {
      return (index >= 0 && index < kMaxExtraMeterValues) ? mExtraMeterValues[index] : 0.0f;
   }

   AudioCable input;
   IGeometrySource* geometry = nullptr; // only wired when mDef.hasGeometryInput
   AudioCable sidechainInput; // only wired to a pin when mDef.hasSidechain
   std::string filePath; // only saved and read when mDef.hasFile

private:
   const EffectDef& mDef;
   std::vector<float> mParamValues;
   std::shared_ptr<ShapeTune> mShapeTune;
   std::unique_ptr<AudioEffectRuntime> mAudioNode;
   int mLastCookFrame = -1;
   float mLevel = 0.0f;
   float mExtraMeterValues[kMaxExtraMeterValues] = {};
};
