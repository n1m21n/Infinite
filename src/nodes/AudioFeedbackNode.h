#pragma once

#include <memory>

#include "core/AudioCable.h"
#include "core/INode.h"

class AudioFeedbackRuntime;

// --- Audio Feedback ---------------------------------------------------------
// Cycle-breaking 1-block delay node for graph-level audio feedback loops
// (e.g. Mixer -> Delay -> Pitch Shifter -> Audio Filter -> Audio Feedback -> Mixer).
//
// Two-phase execution (zero allocation, lock-free, real-time safe):
//   Phase 1 (ProcessBlock): outputs the buffer latched from block N-1 after
//     applying gain [0.0..1.2], 1-pole damping lowpass [200..20000 Hz],
//     DspMath::DcBlocker, and optional FastTanh safety soft-clipper.
//   Phase 2 (LatchFeedback): called by AudioEngine::RunTopology /
//     OfflineGraph::Render after every node in the block has finished writing
//     its output, latching the upstream buffer for block N+1.
//
// Topology builders (RebuildAudioTopology, OfflineGraph), cycle checks
// (WouldCreateAudioCycle), and headless --validate (PatchSchema) all treat
// edges targeting Audio Feedback's input as cycle-breaking back-edges.
class AudioFeedbackNode : public INode, public IAudioSource
{
public:
   static constexpr float kMinGain = 0.0f;
   static constexpr float kMaxGain = 1.2f;
   static constexpr float kMinDampingHz = 200.0f;
   static constexpr float kMaxDampingHz = 20000.0f;

   static INode* Create() { return new AudioFeedbackNode(); }
   AudioFeedbackNode();
   ~AudioFeedbackNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   // Do not expose BypassSource through a feedback node: walking it could
   // re-enter the cycle it is supposed to break.
   AudioNode* GetAudioNode() override;
   AudioCable* AudioInputSlot(int slot) override { return slot == 0 ? &input : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "audio" : nullptr; }

   // Peak output level (0..1+) for the inline meter / status readout.
   float Level() const { return mLevel; }

   float gain = 0.5f;         // linear feedback multiplier [0.0, 1.2]
   float damping = 8000.0f;   // 1-pole lowpass cutoff in Hz [200, 20000]
   bool safetyLimit = true;   // soft-clip (FastTanh) + non-finite guard

   AudioCable input;

private:
   std::unique_ptr<AudioFeedbackRuntime> mAudioNode;
   int mLastCookFrame = -1;
   float mLevel = 0.0f;
};
