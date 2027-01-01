#pragma once

#include <memory>

#include "core/INode.h"
#include "core/NoteCable.h"

class AudioCymbalNode;

// Cymbals and gongs: one round domed plate with a free rim and large deflections
// (audio/dsp/DomeKernel.h). A note strikes it and sets its size (the lowest mode is the note's
// pitch). Soft hits ring,
// hard hits glide in pitch and throw energy up into a crash. One plate: a hit on a ringing
// plate adds to what is there, and a new pitch resizes it.
class CymbalNode : public INode, public IAudioSource
{
public:
   static INode* Create() { return new CymbalNode(); }
   CymbalNode();
   ~CymbalNode() override;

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

   bool Ringing() const;

   float position = 0.6f; // 0..1 strike point, centre to edge
   float hardness = 0.55f; // 0..1 soft mallet to stick tip
   float crash = 0.55f;   // 0..1 how far a full-velocity hit drives the plate into the nonlinear range
   float dome = 0.3f;     // 0..1 how high the plate is domed, in twenty-one steps
   float decay = 6.0f;    // 0.3..20 s, low modes fall 60 dB
   float damp = 0.4f;     // 0..1 how much faster the high modes die
   float tune = 0.0f;     // -24..24 semitones on top of the note
   float volume = 0.8f;   // 0..1

   NoteCable noteInput;

private:
   std::unique_ptr<AudioCymbalNode> mAudioNode;
   int mLastCookFrame = -1;
};
