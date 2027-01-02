#pragma once

#include <memory>

#include "audio/SynthModes.h"
#include "audio/VoiceMod.h"
#include "core/AudioCable.h"
#include "core/INode.h"
#include "core/NoteCable.h"

class AudioWavetableNode;

// The synth source. Replaces the P2 Oscillator entirely: two independent
// wavetable engines, each with its own tuning, unison stack, amplitude ADSR
// and pitch ADSR, mixed by one A/B control.
//
// Why two engines and not one with a second node cabled in: the two things a
// wavetable patch is built out of are a layer pair (a body and a top, detuned
// against each other) and an envelope pair shaping them differently over
// time. Both of those are *per engine* and both are useless if the engines
// can't share a note allocation - two separate nodes would each allocate
// their own voices from the same note stream and drift apart under voice
// stealing. So the pair lives in one node, over one voice allocator.
//
// Free-running vs note-driven is the same rule the Oscillator had (see
// AudioWavetableNode::ProcessBlock): with no note cable the node runs one
// permanently-open voice at `frequency` and both amplitude envelopes are
// bypassed, so the node makes sound the moment it is patched to an output.
// Connect a note cable and it becomes polyphonic and envelope-gated.
struct WavetableEngine
{
   // Tier 1 - what the engine is.
   int table = 0;           // index into the Wavetable bank
   float position = 0.0f;   // 0..1, morph across the table's frames
   float volume = 0.8f;     // 0..1
   float pan = 0.0f;        // -1..1

   // Unison stack.
   int unison = 1;          // 1..kMaxUnison detuned copies
   float detune = 12.0f;    // cents, total spread across the stack
   float stereoWidth = 0.4f;// 0..1, how far the stack fans across the field

   // Tuning.
   int octave = 0;          // +/- 4
   int semi = 0;            // +/- 12
   float fine = 0.0f;       // +/- 50 cents

   // Phase.
   float phase = 0.0f;      // 0..1 static start offset
   float phaseRandomize = 0.0f; // 0..1, spreads the unison stack's start phase

   // Shaping. One mode selector plus one depth, rather than a knob per
   // algorithm: the modes are alternatives, never combined, and fifteen
   // permanently-zero knobs is what a mode list exists to avoid. `warpRatio`
   // is only read by the modes SynthModes::WarpUsesRatio names.
   int warpMode = SynthModes::kWarpOff;
   float warpAmount = 0.0f; // 0..1 depth of whichever warp is selected
   float warpRatio = 1.0f;  // cross-mod operator / sync ratio, 0.25..16

   // Filter, per engine (see SynthModes::FilterType for why slope is part of
   // the type). Cutoff is offset by the filter envelope in octaves.
   int filterType = SynthModes::kFilterOff;
   float cutoff = 12000.0f;    // Hz
   float resonance = 0.15f;    // 0..1, mapped onto Q by the render path

   // Amplitude envelope (note-driven mode only).
   float ampAttack = 4.0f;      // ms
   float ampDecay = 300.0f;     // ms
   float ampSustain = 0.75f;    // 0..1
   float ampRelease = 260.0f;   // ms

   // Pitch envelope: `pitchAmount` semitones of offset, shaped by its own ADSR.
   float pitchAmount = 0.0f;    // -48..48 semitones at full envelope
   float pitchAttack = 0.0f;    // ms
   float pitchDecay = 120.0f;   // ms
   float pitchSustain = 0.0f;   // 0..1
   float pitchRelease = 120.0f; // ms

   // Filter envelope: `filterAmount` octaves of cutoff offset at full
   // envelope. Octaves rather than Hz because a fixed Hz sweep is a different
   // musical distance at every cutoff setting - 2000 Hz of movement is most of
   // the spectrum from 200 Hz and barely audible from 12 kHz.
   float filterAmount = 0.0f;    // -8..8 octaves
   float filterAttack = 4.0f;    // ms
   float filterDecay = 400.0f;   // ms
   float filterSustain = 0.4f;   // 0..1
   float filterRelease = 300.0f; // ms

   bool on = true;

   // Holds every float to its knob's range. A patch file, OSC or RPC set
   // stores any finite float and the knobs bind only the UI; volume reaches
   // the output unclamped (B-K-033). Wavetable and Oscillator call it after
   // loading.
   void ClampToRange();
};

// The parameter surface AudioWavetableNode renders from, decoupled from
// which INode supplied it - Wavetable fills both engines, Oscillator fills
// one and leaves engines[1].on false. Lets both nodes share one voice
// allocator and one DSP path instead of forking it.
struct WavetableSynthParams
{
   WavetableEngine engines[2];
   float mix = 0.0f;
   float volume = 0.8f;
   float frequency = 220.0f;
   float glide = 0.0f;
   float pitchBend = 0.0f;
   float fmDepth = 0.0f;
   int fmMode = 0; // 0: Phase Modulation, 1: Linear Through-Zero FM
   bool snap = false; // amp envelopes keep their hard corners
};

class WavetableNode : public INode, public IAudioSource, public VoiceMod::IVoiceModTarget
{
public:
   static constexpr int kEngines = 2;
   static constexpr int kMaxUnison = 8;
   static constexpr int kMaxVoices = 8;

   static INode* Create() { return new WavetableNode(); }
   WavetableNode();
   ~WavetableNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   AudioNode* GetAudioNode() override;

   // Test-only observability: the sample rate AudioWavetableNode's own
   // ParamMailbox was last PrepareToPlay'd with. Used by
   // INFINITE_AUDIOLIFECYCLETEST to confirm a topology rebuild after
   // AudioEngine::Start() actually reaches this node's mailbox with the
   // device's negotiated rate, not whatever the node was constructed with.
   double DebugMailboxSampleRate() const;

   // Test-only observability: fmMode is a plain atomic on the audio node
   // (mode switches don't need the smoothed ParamMailbox), so it can't be
   // read back through DebugMailboxSampleRate's mailbox path - this mirrors
   // that accessor for the atomic instead.
   int DebugFmMode() const;

   // Per-voice modulation (audio/VoiceMod.h): the engine params each voice
   // evaluates for itself, plus mix and FM depth.
   int VoiceParamFor(const float* member) const override;
   void PublishVoicePlan(const VoiceMod::Plan& plan) override;
   float DebugVoiceSource(int voice, int source) const;

   AudioCable* AudioInputSlot(int slot) override { return slot == 1 ? &fmInput : nullptr; }
   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override
   {
      if (slot == 0) return "notes";
      if (slot == 1) return "fm in";
      return nullptr;
   }

   // Decimated output trace for the inline scope; drains the audio node's
   // MeterRing on the main thread. Returns the count written.
   int ReadScope(float* out, int capacity);

   // How many voices are sounding right now, published once per block by the
   // audio thread - drives the readout strip's voice count.
   int ActiveVoices() const;

   WavetableEngine engines[kEngines];

   float mix = 0.0f;         // 0 = engine A only, 1 = engine B only
   float volume = 0.8f;      // master
   float frequency = 220.0f; // free-running pitch (ignored when note-driven)
   float glide = 0.0f;       // portamento, seconds

   // Continuous pitch offset in semitones, applied every sample to every
   // currently-sounding voice (both engines, free-running or note-driven) -
   // unlike octave/semi/fine above, this is read fresh every block rather
   // than latched per voice at note-on, so it actually bends notes that are
   // already playing. This is the manual/global bend, independent of a
   // Pitch Bend node upstream in the note chain (see NoteNodes.h): that
   // node's live bend rides in on each note's own NoteEvent::bendSemitones
   // field instead (per-voice, see AudioWavetableNode::Voice::bend in the
   // .cpp) and adds additively with this knob rather than through it.
   // Drawn as a ModKnob so any other modulator can still be wired in for a
   // hardware-style bend with nothing patched into the note chain. Default
   // range +/-2 st matches the standard MIDI wheel range.
   float pitchBend = 0.0f;   // -2..2 semitones
   float fmDepth = 0.0f;     // audio-rate FM / PM modulation depth
   int fmMode = 0;           // 0 = Phase Modulation, 1 = Linear Through-Zero FM
   bool snap = false;        // amp envelopes keep their hard corners

   void BeforeLoadRev5() override { snap = true; }

   NoteCable noteInput;
   AudioCable fmInput;

   // UI-only scope cache - not a saved param, not touched by VisitParams.
   static constexpr int kScopeCacheCapacity = 128;
   float scopeCache[kScopeCacheCapacity] = {};
   int scopeCacheCount = 0;
   double scopeCacheTime = -1.0;

private:
   std::unique_ptr<AudioWavetableNode> mAudioNode;
   int mLastCookFrame = -1;
};
