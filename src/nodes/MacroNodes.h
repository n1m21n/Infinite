#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "INode.h"
#include "Modulation.h"
#include "TakeText.h"

// A hand-driven knob exposed as a modulator. One macro can feed any number of
// parameters at once - each destination maps the macro's 0..1 into its own
// range, so a single knob can sweep a blur radius, an opacity and a hue shift
// together without them needing to share units.
class MacroKnobNode : public INode, public IModulator
{
public:
   static INode* Create() { return new MacroKnobNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int) override {}

   float Value01() override;

   float value = 0.5f;
   std::string label = "Macro";
   int hostSlot = 0; // plugin host parameter slot 1..32, 0 = none (README vst-au 8.2)

   void VisitParams(ParamVisitor& v) override
   {
      v.Float("value", value); v.Text("label", label); v.Int("hostSlot", hostSlot);
   }
};

// A macro XY pad: two independent normalised outputs (X and Y) from one
// control surface, with the same record / play / loop path behaviour as the
// resynth pad so a gesture can be performed once and replayed in time.
class MacroXYNode : public INode, public IModulator
{
public:
   static INode* Create() { return new MacroXYNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   // Output 0 is X, output 1 is Y.
   int OutputCount() const override { return 2; }
   const char* OutputLabel(int index) const override { return index == 0 ? "x" : "y"; }

   float Value01() override; // X
   IModulator* YOutput() { return &mYOutput; }
   IModulator* ModulatorOutput(int index) override
   {
      return index == 1 ? static_cast<IModulator*>(&mYOutput) : static_cast<IModulator*>(this);
   }

   struct PadPoint
   {
      float x = 0.5f;
      float y = 0.5f;
      double beat = 0.0;
   };

   void StartRecording();
   void StopRecording();
   void PlayPath();
   void StopPath();
   void ClearPath();
   bool IsRecordingPath() const { return mRecording; }
   bool IsPlayingPath() const { return mPlaying; }
   const std::vector<PadPoint>& Path() const { return mPath; }

   float padX = 0.5f;
   float padY = 0.5f;
   bool loopPath = true;
   float speed = 1.0f;
   int hostSlot = 0;  // X axis host slot 1..32, 0 = none
   int hostSlotY = 0; // Y axis host slot

   void VisitParams(ParamVisitor& v) override
   {
      v.Float("padX", padX); v.Float("padY", padY);
      v.Bool("loopPath", loopPath); v.Float("speed", speed);
      v.Int("hostSlot", hostSlot); v.Int("hostSlotY", hostSlotY);
      const bool wasPlaying = mPlaying;
      v.Bool("playPath", mPlaying);
      const std::string running = EncodePath(mPath);
      std::string encoded = running;
      v.Text("path", encoded);
      if (encoded != running && !TakeText::RunningTakeHolds(mRecording, running, encoded))
      {
         mPath = DecodePath(encoded);
         mRecording = false;
      }
      mPlaying = mPlaying && !mRecording && mPath.size() >= 2;
      if (mPlaying && !wasPlaying)
         RestartPath();
   }
   bool LoadsTextInPlace() const override { return true; }

private:
   static std::string EncodePath(const std::vector<PadPoint>& path);
   static std::vector<PadPoint> DecodePath(const std::string& s);
   // Adapter so the Y axis can be handed out as its own IModulator without a
   // second node.
   struct YAxis : public IModulator
   {
      MacroXYNode* owner = nullptr;
      float Value01() override { return owner ? owner->padY : 0.0f; }
   };

   void UpdatePath();
   void RestartPath(); // the lap starts on the beat it is on now

   YAxis mYOutput;
   std::vector<PadPoint> mPath;
   bool mRecording = false;
   bool mPlaying = false;
   double mStartBeat = 0.0;
   int mLastCookFrame = -1;

public:
   MacroXYNode() { mYOutput.owner = this; }
};

// A fader / slider exposed as a modulator.
class MacroSliderNode : public INode, public IModulator
{
public:
   static INode* Create() { return new MacroSliderNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int) override {}

   float Value01() override { return std::clamp(value, 0.0f, 1.0f); }

   float value = 0.5f;
   std::string label = "Slider";
   int hostSlot = 0;

   void VisitParams(ParamVisitor& v) override
   {
      v.Float("value", value); v.Text("label", label); v.Int("hostSlot", hostSlot);
   }
};

// A bipolar center-detent knob (-1 to +1) exposed as a modulator.
// Value01() normalises to 0..1 where 0.5 is center (0.0).
class MacroBipolarKnobNode : public INode, public IModulator
{
public:
   static INode* Create() { return new MacroBipolarKnobNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int) override {}

   float Value01() override { return std::clamp((value + 1.0f) * 0.5f, 0.0f, 1.0f); }
   float ValueBipolar() const { return value; }

   float value = 0.0f; // -1.0f .. +1.0f (center 0.0)
   std::string label = "Pan/Detent";
   int hostSlot = 0;

   void VisitParams(ParamVisitor& v) override
   {
      v.Float("value", value); v.Text("label", label); v.Int("hostSlot", hostSlot);
   }
};

// A latching ON/OFF toggle switch exposed as a modulator (0.0 or 1.0).
class MacroToggleNode : public INode, public IModulator
{
public:
   static INode* Create() { return new MacroToggleNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int) override {}

   float Value01() override { return state ? 1.0f : 0.0f; }

   bool state = false;
   std::string label = "Toggle";
   int hostSlot = 0;

   void VisitParams(ParamVisitor& v) override
   {
      v.Bool("state", state); v.Text("label", label); v.Int("hostSlot", hostSlot);
   }
};

// A momentary trigger / bang pad exposed as a modulator (1.0 on press, 0.0 on release).
class MacroTriggerNode : public INode, public IModulator
{
public:
   static INode* Create() { return new MacroTriggerNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int) override {}

   float Value01() override { return pressed ? 1.0f : 0.0f; }

   bool pressed = false;
   bool justTriggered = false;
   float flash = 0.0f;
   std::string label = "Trigger";
   int hostSlot = 0;

   void Trigger()
   {
      pressed = true;
      justTriggered = true;
      flash = 1.0f;
   }

   void VisitParams(ParamVisitor& v) override
   {
      v.Bool("pressed", pressed); v.Text("label", label); v.Int("hostSlot", hostSlot);
   }
};

// A digital number box with drag scrubbing and direct typing.
class MacroNumBoxNode : public INode, public IModulator
{
public:
   static INode* Create() { return new MacroNumBoxNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int) override {}

   float Value01() override
   {
      return (maxVal > minVal) ? std::clamp((value - minVal) / (maxVal - minVal), 0.0f, 1.0f) : 0.0f;
   }

   float value = 0.0f;
   float minVal = 0.0f;
   float maxVal = 100.0f;
   float step = 1.0f;
   std::string label = "NumBox";
   int hostSlot = 0;

   void VisitParams(ParamVisitor& v) override
   {
      v.Float("value", value); v.Float("minVal", minVal);
      v.Float("maxVal", maxVal); v.Float("step", step);
      v.Text("label", label); v.Int("hostSlot", hostSlot);
   }
};

// A radio / multi-choice selector emitting discrete or normalised index steps.
class MacroRadioSelectorNode : public INode, public IModulator
{
public:
   static INode* Create() { return new MacroRadioSelectorNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int) override {}

   float Value01() override
   {
      return count > 1 ? std::clamp((float)selected / (float)(count - 1), 0.0f, 1.0f) : 0.0f;
   }

   int selected = 0;
   int count = 8;
   std::string label = "Selector";
   int hostSlot = 0;

   void VisitParams(ParamVisitor& v) override
   {
      v.Int("selected", selected); v.Int("count", count);
      v.Text("label", label); v.Int("hostSlot", hostSlot);
   }
};

// A transport-aware 8-step gate rhythmic sequencer modulator.
class MacroStepGateNode : public INode, public IModulator
{
public:
   static INode* Create() { return new MacroStepGateNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int) override {}

   float Value01() override;
   int CurrentStep() const { return mCurrentStep; }

   uint8_t pattern = 0b10011001; // default 8-step rhythm pattern
   float rateBeats = 0.25f;      // 16th note steps (4 per beat)
   std::string label = "Step Gate";
   int hostSlot = 0;

   void VisitParams(ParamVisitor& v) override
   {
      int patInt = (int)pattern;
      v.Int("pattern", patInt);
      pattern = (uint8_t)patInt;
      v.Float("rateBeats", rateBeats);
      v.Text("label", label); v.Int("hostSlot", hostSlot);
   }

private:
   int mCurrentStep = 0;
};
