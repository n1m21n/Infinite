#pragma once

#include <memory>
#include <string>
#include <vector>

#include "core/INode.h"
#include "core/NoteCable.h"

class AudioMembraneNode;

// Physically modelled percussive membrane and tuned-shell node.
// Models circular drumheads (exact Bessel J_{m,n} zeros), air-loaded kettle
// drums (timpani), syahi-loaded harmonic drums (tabla dayan), tuned steel
// tonefields (handpan / hang with 1:2:3 harmonic triplet and Gu Helmholtz
// cavity), and pitch-bending bass membranes (bayan / talking drum).
// Radial strike `position` weights each mode by |J_m(j_{m,n} * r)|; hard
// hits add nonlinear tension pitch glide. Note-driven, 8 voices.
class MembraneNode : public INode, public IAudioSource
{
public:
   static constexpr int kMaxVoices = 8;

   enum Instrument
   {
      kTom = 0,
      kTimpani,
      kTabla,
      kHandpan,
      kBayan,
      kInstrumentCount
   };
   static const std::vector<std::string>& InstrumentNames();

   static INode* Create() { return new MembraneNode(); }
   MembraneNode();
   ~MembraneNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   AudioNode* GetAudioNode() override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }

   bool SweepSpectralSignature() const override { return true; }
   int SweepMeasureBlocks() const override { return 16; }

   int ActiveVoices() const;

   int instrument = kTom;
   float position = 0.35f; // 0..0.95 radial strike: center (0) -> rim (0.95)
   float tension = 0.35f;  // 0..1 nonlinear tension pitch-glide on hard hits
   float tone = 0.5f;      // 0..1 mallet/hand hardness & HF brilliance
   float decay = 0.85f;    // 0.05..8.0 s fundamental T60
   float damp = 0.5f;      // 0..1 upper-mode damping slope
   float body = 0.45f;     // 0..1 coupled kettle / shell / Gu Helmholtz cavity
   float volume = 0.8f;    // 0..1 output level

   NoteCable noteInput;

private:
   std::unique_ptr<AudioMembraneNode> mAudioNode;
   int mLastCookFrame = -1;
};
