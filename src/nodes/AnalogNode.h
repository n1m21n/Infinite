#pragma once

#include <memory>
#include <string>
#include <vector>

#include "audio/SynthModes.h"
#include "audio/VoiceMod.h"
#include "core/AudioCable.h"
#include "core/INode.h"
#include "core/NoteCable.h"

class AudioAnalogNode;

enum AnalogFilterType
{
   kAFilterOff = 0,
   kAFilterLadder,   // ZDF nonlinear Moog ladder (FilterModels::Ladder)
   kAFilterSvfLP12,  // 12 dB SVF Lowpass
   kAFilterSvfLP24,  // 24 dB SVF Lowpass
   kAFilterSvfLP36,  // 36 dB SVF Lowpass
   kAFilterSvfHP12,  // 12 dB SVF Highpass
   kAFilterSvfHP24,  // 24 dB SVF Highpass
   kAFilterSvfHP36,  // 36 dB SVF Highpass
   kAFilterSvfBP12,  // 12 dB SVF Bandpass
   kAFilterSvfBP24,  // 24 dB SVF Bandpass
   kAFilterSvfNotch12, // 12 dB SVF Notch
   kAFilterSvfNotch24, // 24 dB SVF Notch
   kAFilterMs20,     // MS-20 style Sallen-Key (FilterModels::Ms20), v0.6 2.25
   kAFilterDiode,    // diode ladder (FilterModels::Diode), v0.6 2.25
   kNumAFilterTypes
};

enum AnalogWaveform
{
   kAWaveSaw = 0,
   kAWaveSquare,
   kAWaveTriangle,
   kAWaveSine,
   kNumAWaveforms
};

inline const std::vector<std::string>& AnalogWaveformList()
{
   static const std::vector<std::string> kList = { "saw", "square", "triangle", "sine" };
   return kList;
}

inline const std::vector<std::string>& AnalogFilterTypeList()
{
   static const std::vector<std::string> kList = {
      "off",
      "ladder lp",
      SynthModes::FilterName(SynthModes::kFilterLP12),
      SynthModes::FilterName(SynthModes::kFilterLP24),
      SynthModes::FilterName(SynthModes::kFilterLP36),
      SynthModes::FilterName(SynthModes::kFilterHP12),
      SynthModes::FilterName(SynthModes::kFilterHP24),
      SynthModes::FilterName(SynthModes::kFilterHP36),
      SynthModes::FilterName(SynthModes::kFilterBP12),
      SynthModes::FilterName(SynthModes::kFilterBP24),
      SynthModes::FilterName(SynthModes::kFilterNotch12),
      SynthModes::FilterName(SynthModes::kFilterNotch24),
      "ms-20 lp",
      "diode lp"
   };
   return kList;
}

struct AnalogSynthParams
{
   float volume = 0.8f;
   float freq = 220.0f;
   float glide = 0.0f;
   float pitchBend = 0.0f;

   float fine1 = 0.0f;      // cents: -50..+50
   float semi1 = 0.0f;      // semitones: -24..+24
   float oct1 = 0.0f;       // octaves: -3..+3

   float fine2 = 0.0f;      // cents: -50..+50
   float semi2 = 0.0f;      // semitones: -24..+24
   float oct2 = 0.0f;       // octaves: -3..+3

   float pw1 = 0.5f;
   float osc1Vol = 1.0f;
   float osc2Vol = 1.0f;
   float voices = 1.0f;
   float spread = 0.2f;
   float fm = 0.0f;         // 0..1 FM depth osc 2 -> osc 1

   float detune = 10.0f;    // cents: 0..100 unison detune
   float oscMix = 0.5f;     // 50% default
   float sub = 0.0f;
   float noise = 0.0f;

   float cutoff = 12000.0f;
   float resonance = 0.0f;
   float drive = 0.0f;
   float keyTrack = 0.0f;

   float attack = 5.0f;     // ms
   float decay = 300.0f;    // ms
   float sustain = 0.75f;   // 0..1
   float release = 250.0f;  // ms

   int wave1 = kAWaveSaw;
   int wave2 = kAWaveSaw;
   int filterType = kAFilterLadder;
   bool sync = false;
   bool analog = true;
   bool snap = false; // amp envelope keeps its hard corners
};

class AnalogNode : public INode, public IAudioSource, public VoiceMod::IVoiceModTarget
{
public:
   static constexpr int kMaxVoices = 8;
   static constexpr int kMaxUnison = 7;

   static INode* Create() { return new AnalogNode(); }
   AnalogNode();
   ~AnalogNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   AudioNode* GetAudioNode() override;

   AudioCable* AudioInputSlot(int /*slot*/) override { return nullptr; }
   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override
   {
      return slot == 0 ? "notes" : nullptr;
   }

   int ReadScope(float* out, int capacity);
   int ActiveVoices() const;
   double DebugMailboxSampleRate() const;

   // Per-voice modulation (audio/VoiceMod.h): the oscillator, mixer, filter
   // and envelope params each voice evaluates for itself.
   int VoiceParamFor(const float* member) const override;
   void PublishVoicePlan(const VoiceMod::Plan& plan) override;
   float DebugVoiceSource(int voice, int source) const;
   // Tests: routes in the last plan published, source 0's modulator uid; -1 before any.
   int DebugPublishedRoutes() const { return mPublishedRoutes; }
   uint64_t DebugPublishedSourceId() const { return mPublishedSourceId; }

   // 26 smoothed floats
   float volume = 0.8f;
   float freq = 220.0f;
   float glide = 0.0f;
   float pitchBend = 0.0f;
   float fine1 = 0.0f;
   float semi1 = 0.0f;
   float oct1 = 0.0f;
   float fine2 = 0.0f;
   float semi2 = 0.0f;
   float oct2 = 0.0f;
   float pw1 = 0.5f;
   float osc1Vol = 1.0f;
   float osc2Vol = 1.0f;
   float voices = 1.0f;
   float spread = 0.2f;
   float fm = 0.0f;
   float detune = 10.0f;
   float oscMix = 0.5f;
   float sub = 0.0f;
   float noise = 0.0f;
   float cutoff = 12000.0f;
   float resonance = 0.0f;
   float drive = 0.0f;
   float keyTrack = 0.0f;
   float attack = 5.0f;     // ms
   float decay = 300.0f;    // ms
   float sustain = 0.75f;   // 0..1
   float release = 250.0f;  // ms

   // Discrete settings
   int wave1 = kAWaveSaw;
   int wave2 = kAWaveSaw;
   int filterType = kAFilterLadder;
   bool sync = false;
   bool analog = true;
   bool snap = false;

   void BeforeLoadRev5() override { snap = true; }

   NoteCable noteInput;

private:
   std::unique_ptr<AudioAnalogNode> mAudioNode;
   int mLastCookFrame = -1;
   int mPublishedRoutes = -1;
   uint64_t mPublishedSourceId = 0;
};
