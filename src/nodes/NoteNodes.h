#pragma once

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "core/INode.h"
#include "core/Modulation.h"
#include "core/NoteCable.h"

// The note-transport nodes. Both follow the same two-object rule every audio
// node already does (see docs/plans/audio/README.md): the INode owns an
// AudioNode-derived class that runs on the real-time thread, talked to only
// through param pushes - CookIfNeeded does no DSP.
class AudioMidiNotesNode;
class AudioNoteToCVNode;
class AudioNoteFilterNode;
class AudioSemitoneShiftNode;
class AudioPitchBendNode;
class AudioVelocityCurveNode;
class AudioGateNode;
class AudioHumanizerNode;
class AudioQuantizerNode;
class AudioGlideNode;
class AudioNoteEchoNode;
class AudioNoteRouterNode;
class AudioNoteMergeNode;
class AudioNoteSwitcherNode;
class AudioArpeggiatorNode;
class AudioNoteSequencerNode;
class AudioRandomNoteGeneratorNode;
class AudioChorderNode;
class AudioNoteCapturerNode;
class AudioBouncingBallsNode;
class AudioStrumNode;
class AudioNoteStackNode;
class AudioKeyboardNode;

// The system's note source: live MIDI in, turned into NoteEvents on the note
// cable. Replaces the P3a Note Sequencer, whose fixed one-pitch step grid was
// only ever a way to prove the note transport before there was real MIDI to
// drive it.
//
// It reads Platform's lock-free note ring (see Platform.h's "live note
// stream") from ProcessBlock rather than polling MidiChannelLastNote from the
// main thread, because a synth needs every note-off in order - a sampled
// "current note" loses the ones that arrive between two frames and leaves
// voices stuck on.
//
// Timing: Platform's ring carries no sample timestamps, so every event in a
// block is stamped frameOffset 0. That quantises incoming MIDI to the audio
// block boundary (~10 ms at 512 frames), which is the same resolution CoreMIDI
// delivery into a non-timestamped host gives anyway; sample-accurate MIDI
// would need the packet's own MIDITimeStamp carried through the ring and
// converted against the device's clock, which is a separate piece of work.
class MidiNotesNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new MidiNotesNode(); }
   MidiNotesNode();
   ~MidiNotesNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;
   bool IsHardwareDriven() const override { return true; }
   // Runs every block even unpatched, like KeyboardNode: Learn and the inline
   // keyboard only work inside ProcessBlock, and a freshly spawned node has no
   // cable yet.
   bool RequiresAudioProcessing() const override { return true; }

   AudioNode* GetAudioNode() override;

   // Starts the shared CoreMIDI engine (see Platform::MidiStart), same call
   // MidiCCNode/MidiTriggerNode's "MIDI Learn" makes. There is nothing to
   // learn here - channel is a param, not a binding - so this just flips the
   // engine on; kept as a bool return to surface a device-open failure.
   bool StartListening();

   int channel = -1;             // -1 = omni, else 0-15
   // Input device by name ("" = every input). Ids change per session, names
   // do not, so the name is what saves. An unplugged device falls back to
   // every input (DeviceMissing tells the body to say so).
   std::string deviceName;
   unsigned int ResolvedDevice() const;
   bool DeviceMissing() const;
   // Learn: the next key played on any input sets device and channel.
   void BeginLearn();
   void CancelLearn();
   bool IsLearning() const { return mLearning; }
   void PollLearn();   // main thread, once per frame while learning
   int transpose = 0;            // semitones applied to every incoming note
   float velocityScale = 1.0f;   // 0..2, applied before the note leaves this node
   bool useGlobalScale = false;  // snap incoming notes to Transport's key/scale
   bool mpe = false;             // MPE: each note follows its own member channel's pitch bend
   float mpeBendRange = 48.0f;   // semitones of member-channel bend at full deflection

   // Main-thread view of what is currently held, for the inline keyboard.
   // Published by the audio thread as two atomics rather than 128 flags.
   void HeldKeys(bool out[128]) const;
   int HeldCount() const;
   int LastNote() const;   // -1 if nothing has played yet

private:
   std::unique_ptr<AudioMidiNotesNode> mAudioNode;
   int mLastCookFrame = -1;
   bool mMpeRegistered = false; // counted in Platform::MidiMpeEnabledCount
   bool mLearning = false;
   unsigned long long mLearnCursor = 0;
};

// A note source that needs no hardware at all: an on-screen piano you click
// or drag, and a QWERTY typing-keyboard mapping (Logic/GarageBand's "Musical
// Typing" layout - two keyboard rows, each shaped like an octave of a real
// piano) for playing without a mouse. Where MIDI Notes reads Platform's
// hardware note ring, this owns a private single-producer ring the UI thread
// (clicks and key edges, both read on the main thread) writes and its own
// AudioNode drains in ProcessBlock - see AudioKeyboardNode in NoteNodes.cpp.
// Single producer by construction (only ever the main thread), so unlike
// Platform's ring this needs no mutex.
class KeyboardNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new KeyboardNode(); }
   KeyboardNode();
   ~KeyboardNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;
   // Runs every block even unconnected, same reasoning as MidiNotesNode: the
   // on-screen keyboard is meant to show what you just played before this
   // node is patched into anything.
   bool RequiresAudioProcessing() const override { return true; }
   bool IsLiveInput() const override { return true; } // played by a person; silent headless

   AudioNode* GetAudioNode() override;

   int baseOctave = 3;               // -1..8; note/12-1 convention, so 3 = C3 under 'Z'
   int transpose = 0;                // semitones applied to every note this node plays
   float velocityScale = 1.0f;       // 0..2, applied to every note this node plays
   bool computerKeyboardEnabled = true;
   bool useGlobalScale = false;      // snap transposed output to global scale

   // Main thread only: called once per frame from DrawKeyboardBody with the
   // current physical/click state of every note this node can address, so it
   // can diff against last frame and push exactly one on/off pair per edge
   // into the audio node's ring.
   void SetKeyState(int note, bool down);
   // A key held by the agent API (note.play): the body's per-frame update leaves it down until it is let go.
   void SetApiKey(int note, bool down)
   {
      if (note < 0 || note > 127)
         return;
      mApiKey[note] = down;
      SetKeyState(note, down);
   }

   // Main-thread view of what is currently held, for the inline keyboard -
   // same shape as MidiNotesNode's, published by the audio thread as two
   // atomics rather than 128 flags.
   void HeldKeys(bool out[128]) const;
   int LastNote() const;   // -1 if nothing has played yet

   // Main-thread-only, owned by DrawKeyboardBody: the note currently held by
   // mouse click/drag, -1 if none. Public because the UI needs to track it
   // across frames the same way it owns baseOctave/computerKeyboardEnabled.
   int mMouseNote = -1;
   // Same ownership: the note each typing key (kTypingKeys order) is holding, note + 1, 0 = up. A key releases the
   // note it pressed, so an octave change (-/= or the knob) under a held key cannot leave the old note stuck on.
   int mTypedNotes[40] = {};

private:
   std::unique_ptr<AudioKeyboardNode> mAudioNode;
   int mLastCookFrame = -1;
   bool mApiKey[128] = {};
   bool mKeyDown[128] = {};   // main-thread-only edge detection for SetKeyState
   int mSoundingNote[128] = {};   // per-key: the transposed pitch its note-on used, so a
                                  // transpose change mid-hold still note-offs the right voice
};

// Note pitch -> normalized modulation value, so a note stream can drive a
// synth param (cutoff, warp, pan, ...) the same way an LFO does. Unlike
// Envelope (ModulatorNodes.h), this doesn't gate on note-on/off - it's a
// pitch tracker, not an amplitude stage - so the CV holds the last played
// note's pitch rather than falling back toward 0 on release; that's the
// useful behaviour for "modulate a filter by which note is playing".
class NoteToCVNode : public INode, public IModulator
{
public:
   static INode* Create() { return new NoteToCVNode(); }
   NoteToCVNode();
   ~NoteToCVNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   AudioNode* AudioNodeForNotePorts() override;

   // IModulator - normalized 0..1, (lastNote - rangeLow) / (rangeHigh - rangeLow).
   float Value01() override;

   int rangeLow = 0;    // MIDI note mapped to output 0.0
   int rangeHigh = 127; // MIDI note mapped to output 1.0
   float glideMs = 20.0f; // one-pole smoothing time toward a newly played note
   NoteCable noteInput;

   int LastNote() const; // -1 if nothing has played yet

private:
   std::unique_ptr<AudioNoteToCVNode> mAudioNode;
   int mLastCookFrame = -1;
};

class AudioVelocityToCVNode;

// Note velocity -> normalized modulation value, so how hard a note is played
// (0..1, straight from the note-on's velocity) can drive any synth param.
// The sibling of Note to CV, which tracks pitch instead. With `hold` on, the
// CV keeps the last note's velocity through release; off, it falls to 0 when
// that note ends (a per-note "how loud was this" gate * velocity).
class VelocityToCVNode : public INode, public IModulator
{
public:
   static INode* Create() { return new VelocityToCVNode(); }
   VelocityToCVNode();
   ~VelocityToCVNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   AudioNode* AudioNodeForNotePorts() override;

   float Value01() override;

   float rangeLow = 0.0f;  // velocity mapped to output 0.0
   float rangeHigh = 1.0f; // velocity mapped to output 1.0
   NoteCable noteInput;

   float LastVelocity() const; // 0 if nothing has played yet

private:
   std::unique_ptr<AudioVelocityToCVNode> mAudioNode;
   int mLastCookFrame = -1;
};

// A gate on a note's pitch: snap-to-scale, pass-if-in-range, pass-if-lucky -
// see README.md §3's Notes table ("All four are gates on a note's pitch").
// Forwards note-on/off pairs it lets through unchanged in timing; a note-on
// that fails the gate has its matching note-off dropped too (tracked per
// input note number on the audio thread), so a rejected note can never leave
// a downstream voice stuck on.
class NoteFilterNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new NoteFilterNode(); }
   NoteFilterNode();
   ~NoteFilterNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   INode* BypassSource() override { return noteInput.GetSource(); }
   AudioNode* GetAudioNode() override;

   // MusicTime::ScaleType; kChromatic (every pitch class in the table) makes
   // the scale gate a no-op, which is the "off" state - no separate enable
   // flag needed.
   int scale = 13; // MusicTime::kChromatic
   int root = 0;   // 0 = C .. 11 = B
   int rangeLow = 0;
   int rangeHigh = 127;
   float chance = 100.0f; // percent
   bool useGlobalScale = false;
   NoteCable noteInput;

   // Main-thread readout for the visualizer - last note this node was asked
   // to gate, and whether it passed. -1 if nothing has arrived yet.
   int LastNoteIn() const;
   bool LastPassed() const;

private:
   std::unique_ptr<AudioNoteFilterNode> mAudioNode;
   int mLastCookFrame = -1;
};

// ---------------------------------------------------------------------------
// The eight nodes below are the note-modification surface: transpose,
// velocity curve, timing/velocity humanise, gate, quantize, glide, and pitch
// bend, one concern per node - each small enough to be one or two knobs,
// standing in a chain wherever only one of these is needed.

// A single semitone offset applied to every note that passes through,
// applied at note-on and remembered per input voice so the matching note-off
// lands on the same output pitch even if the knob moves while the note is
// held. This is a deliberate, quantised transpose - octave/key changes, not
// a performance gesture - which is why it's still the wrong shape for a
// live bend even though NoteEvent now carries a continuous bendSemitones
// channel (see PitchBendNode below, which uses that field instead): this
// class only ever re-pitches notes as they attack, and adding a bendUpdate
// re-emission path to it would just reinvent Pitch Bend under another name.
class NoteTransposeNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new NoteTransposeNode(); }
   NoteTransposeNode();
   ~NoteTransposeNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   INode* BypassSource() override { return noteInput.GetSource(); }
   AudioNode* GetAudioNode() override;

   int semitones = 0; // -48..48
   bool useGlobalScale = false; // snap transposed output to global scale
   NoteCable noteInput;

   int LastNoteOut() const;

private:
   std::unique_ptr<AudioSemitoneShiftNode> mAudioNode;
   int mLastCookFrame = -1;
};

// A hand-driven bend, patched inline in the note chain like Note Transpose -
// NoteEvent (audio/NoteEvent.h) now carries a continuous `bendSemitones`
// field plus a `bendUpdate` re-emission flag, exactly so this node can slide
// a note that's already sounding rather than only snap a new one to a
// different pitch at attack (which is all AudioSemitoneShiftNode-style
// nodes, or the old IModulator-only version of this node, could ever do).
//
// Every note-on gets the current knob value added into its bendSemitones
// (additive with whatever an upstream Pitch Bend already added, so multiple
// instances stack); every block where the knob has actually moved, this node
// re-emits a bendUpdate for each note it currently has held, carrying that
// note's original voiceId forward so downstream nodes and the synth can
// re-target the same voice without a new note-on. `bendSemitones` is stored
// and drawn in real semitones (not the usual 0..1), matching every other
// audio node whose knob has real physical units. Default range +/-2 st
// matches the standard MIDI wheel.
class PitchBendNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new PitchBendNode(); }
   PitchBendNode();
   ~PitchBendNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   INode* BypassSource() override { return noteInput.GetSource(); }
   AudioNode* GetAudioNode() override;

   static constexpr float kRange = 2.0f; // +/-2 st, the standard wheel range

   float bendSemitones = 0.0f; // -2..2
   NoteCable noteInput;

private:
   std::unique_ptr<AudioPitchBendNode> mAudioNode;
   int mLastCookFrame = -1;
};

// pow(velocity, curve) on every note-on; note-off passes through unchanged.
// curve < 1 boosts soft hits, curve > 1 favours hard ones, 1 = linear/off.
class VelocityCurveNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new VelocityCurveNode(); }
   VelocityCurveNode();
   ~VelocityCurveNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   INode* BypassSource() override { return noteInput.GetSource(); }
   AudioNode* GetAudioNode() override;

   float curve = 1.0f; // 0.25..4, exponent; 1 = linear/unchanged
   NoteCable noteInput;

   float LastVelocityIn() const;
   float LastVelocityOut() const;

private:
   std::unique_ptr<AudioVelocityCurveNode> mAudioNode;
   int mLastCookFrame = -1;
};

// gateHoldMs == 0 passes note-off through unchanged (default, i.e. off). > 0
// ignores the real note-off and instead schedules an internal one that many
// ms after the note-on - fixed note duration regardless of how long the key
// was actually held.
class GateNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new GateNode(); }
   GateNode();
   ~GateNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   INode* BypassSource() override { return noteInput.GetSource(); }
   AudioNode* GetAudioNode() override;

   float holdMs = 0.0f; // 0..3000, 0 = passthrough note-off
   NoteCable noteInput;

private:
   std::unique_ptr<AudioGateNode> mAudioNode;
   int mLastCookFrame = -1;
};

// Random jitter on note-on timing and velocity - two knobs, both 0 = off.
class HumanizerNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new HumanizerNode(); }
   HumanizerNode();
   ~HumanizerNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   INode* BypassSource() override { return noteInput.GetSource(); }
   AudioNode* GetAudioNode() override;

   float timingMs = 0.0f; // 0..100, random jitter on note-on timing
   float velocityPct = 0.0f; // 0..100, random jitter on velocity
   NoteCable noteInput;

private:
   std::unique_ptr<AudioHumanizerNode> mAudioNode;
   int mLastCookFrame = -1;
};

// Snaps note-on timing forward to the nearest grid line at `div` - never
// earlier than the note actually arrived. div 0 = off.
class QuantizerNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new QuantizerNode(); }
   QuantizerNode();
   ~QuantizerNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   INode* BypassSource() override { return noteInput.GetSource(); }
   AudioNode* GetAudioNode() override;

   int div = 0; // 0 = off, else index into MusicTime::QuantizeGridList()
   NoteCable noteInput;

private:
   std::unique_ptr<AudioQuantizerNode> mAudioNode;
   int mLastCookFrame = -1;
};

// A fast chromatic run from the previously played note into each new one -
// NoteEvent carries no continuous pitch, so this approximates portamento as
// a glissando (a burst of very short intermediate notes) rather than a true
// pitch ramp. 0 = off (immediate note-on, no run).
class GlideNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new GlideNode(); }
   GlideNode();
   ~GlideNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   INode* BypassSource() override { return noteInput.GetSource(); }
   AudioNode* GetAudioNode() override;

   float glideMs = 0.0f; // 0..2000
   NoteCable noteInput;

private:
   std::unique_ptr<AudioGlideNode> mAudioNode;
   int mLastCookFrame = -1;
};

// A free-running sine LFO exposed as a modulator, not a note processor -
// NoteEvent has no continuous pitch channel for a real per-note vibrato to
// ride on (see NoteToCVNode's class comment), so this is the practical
// substitute: wire its output into a synth's own pitch/fine/detune knob
// (anything ModKnob's modulation pin accepts) for the same audible wobble.
// One knob: rate in Hz. Output is bipolar sine rescaled to 0..1, matching
// every other modulator's Value01() contract.
class VibratoNode : public INode, public IModulator
{
public:
   static INode* Create() { return new VibratoNode(); }
   VibratoNode();
   ~VibratoNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   float Value01() override;

   float rateHz = 5.0f; // 0.5..12
};

// Generates new notes over time from an incoming one - genuinely distinct
// from the single-purpose editors above (Note Transpose, Velocity Curve, and
// the rest), which only ever edit an event that's already there. Every
// incoming event (on and off alike) is echoed `repeats` times, each tap
// further apart than the last, with velocity decaying and pitch optionally
// shifting per repeat - the same shape as Ableton's Max for Live "Note Echo"
// device (Sync/Delay Time, Pitch, Delay-as-velocity, Input Thru/Mute).
// Spacing follows the same rateMode split as every other tempo-aware
// generator in this file (Arpeggiator, Note Sequencer, ...): synced to a
// beat division by default, or a free millisecond time. The original event
// passes through unchanged first (repeat 0) unless muteDry swallows it, in
// which case only the delayed copies are heard.
class NoteEchoNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new NoteEchoNode(); }
   NoteEchoNode();
   ~NoteEchoNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   INode* BypassSource() override { return noteInput.GetSource(); }
   AudioNode* GetAudioNode() override;

   // rateMode defaults to free (1), matching every patch saved before this
   // field existed - its default rateSeconds (0.15s = the old fixed 150ms)
   // reproduces the old behaviour until the user opts into Synced.
   int rateMode = 1;               // 0 = synced (rateBeats), 1 = free (rateSeconds)
   float rateBeats = 0.25f;        // beats per tap, synced mode (default 1/16)
   float rateSeconds = 0.15f;      // 0.02..2, free mode
   // A patch or remote set can store any int; the audio side clamps to these.
   // The repeat-id map keys voiceId * 16 + repeat, so more than 15 repeats
   // made two voices share keys and a note-off released the wrong voice.
   static constexpr int kMaxRepeats = 8;
   static constexpr int kMaxTransposePerRepeat = 12;
   static_assert(kMaxRepeats < 16, "repeat ids are keyed voiceId * 16 + repeat");
   int repeats = 3;                // 1..kMaxRepeats
   float decay = 60.0f;            // 0..100 percent, velocity multiplier per repeat
   int transposePerRepeat = 0;     // -12..12 semitones, applied cumulatively per repeat
   bool muteDry = false;           // true = swallow the original event, only repeats sound
   NoteCable noteInput;

   int PendingCount() const; // main-thread readout for the visualizer

private:
   std::unique_ptr<AudioNoteEchoNode> mAudioNode;
   int mLastCookFrame = -1;
};

// The system's only note fan-out point (audio-graph-semantics.md §1: "Note
// Router (1->4) for notes"). One note input, four note outputs, each a
// distinct NoteCable output slot (see NoteCable::GetOutputSlot()) - unlike
// every other note node, whose single implicit output is always slot 0.
//
// A note-on's routed destination(s) are remembered per input note number so
// its matching note-off always replays to the same output(s), regardless of
// mode changes or RNG state in between - the same stuck-note guard Note
// Filter and Note Transpose already use.
class NoteRouterNode : public INode, public INoteSource
{
public:
   enum Mode { kRoundRobin, kRandom, kProbability, kChain };

   static INode* Create() { return new NoteRouterNode(); }
   NoteRouterNode();
   ~NoteRouterNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   INode* BypassSource() override { return noteInput.GetSource(); }
   AudioNode* GetAudioNode() override;

   // Four distinct note outputs - see GraphNode::kOutputBase/OutputPinId.
   int OutputCount() const override { return 4; }
   const char* OutputLabel(int index) const override;

   int mode = kRoundRobin;
   float probability = 50.0f; // 0..100, kProbability mode only
   NoteCable noteInput;

   int LastRoutedMask() const; // main-thread readout for the visualizer, bit i = output i

private:
   std::unique_ptr<AudioNoteRouterNode> mAudioNode;
   int mLastCookFrame = -1;
};

// The system's only note fan-in point: up to four note inputs merged into
// one output stream, in timestamp order. Each input's notes stay independent
// voices (matched by NoteEvent::voiceId, never by MIDI pitch - see
// VoiceAllocator::NoteOff), so two inputs firing the same pitch at once
// become two overlapping voices rather than a collision. No priority logic
// (highest/lowest/last) lives here - that's NoteStackNode's job.
class NoteMergeNode : public INode, public INoteSource
{
public:
   static constexpr int kSlots = 4;

   static INode* Create() { return new NoteMergeNode(); }
   NoteMergeNode();
   ~NoteMergeNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override
   {
      return (slot >= 0 && slot < kSlots) ? &noteInputs[slot] : nullptr;
   }
   const char* InputLabel(int slot) const override;
   AudioNode* GetAudioNode() override;

   NoteCable noteInputs[kSlots];

private:
   std::unique_ptr<AudioNoteMergeNode> mAudioNode;
   int mLastCookFrame = -1;
};

// Cycles between up to four connected note inputs on a fixed interval
// (beats or seconds) or manually - the note-cable counterpart of SwitcherNode
// (2D) and Switcher3DNode (3D). When the active slot changes, new note-ons
// come exclusively from the new slot, while notes held on the old slot have
// their note-offs passed through when they naturally release.
class NoteSwitcherNode : public INode, public INoteSource
{
public:
   static constexpr int kSlots = 4;

   static INode* Create() { return new NoteSwitcherNode(); }
   NoteSwitcherNode();
   ~NoteSwitcherNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override
   {
      return (slot >= 0 && slot < kSlots) ? &noteInputs[slot] : nullptr;
   }
   const char* InputLabel(int slot) const override;
   AudioNode* GetAudioNode() override;

   int ActiveSlot() const;

   NoteCable noteInputs[kSlots];

   int rateMode = 0;          // 0 = Synced, 1 = Free
   float rateBeats = 4.0f;    // note division in beats when synced
   float rateSeconds = 1.0f;  // interval in seconds when free
   bool manual = false;
   int manualSlot = 0;        // 0..kSlots-1

private:
   std::unique_ptr<AudioNoteSwitcherNode> mAudioNode;
   int mLastCookFrame = -1;
};

// Holds whatever notes are currently down and re-plays them one at a time,
// tempo-synced (README.md §3: "up/down/updown/random/as-played, octaves,
// rate"). The incoming note-on/off pairs only ever change *which notes are
// held* - the arpeggiator's own output notes are a separate, self-timed
// sequence built from that held set, the same "notes in, different notes
// out, on its own clock" shape Note Sequencer's generator has.
class ArpeggiatorNode : public INode, public INoteSource
{
public:
   enum Mode { kUp, kDown, kUpDown, kDownUp, kConverge, kDiverge, kRandom, kAsPlayed,
               kRepeat2, kRepeat4, kJoin, kSpread, kJoinSpread, kStairsUp, kStairsDown };

   static constexpr int kGateSteps = 8;

   static INode* Create() { return new ArpeggiatorNode(); }
   static const std::vector<std::string>& PresetNames();
   ArpeggiatorNode();
   ~ArpeggiatorNode() override;
   void ApplyPreset(int index);

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   INode* BypassSource() override { return noteInput.GetSource(); }
   AudioNode* GetAudioNode() override;

   int mode = kUp;
   int octaves = 1;         // 1..4
   int rateMode = 0;        // 0 = synced (rateBeats, a note-division), 1 = free (rateSeconds)
   float rateBeats = 0.25f; // beats per step, synced mode - a beat is a quarter note
   float rateSeconds = 0.2f; // seconds per step, free mode
   float gatePercent = 80.0f; // 0..100, percent of the step the note stays on
   int stepGates = 0xFF;      // bit i = step i enabled; all on by default
   bool useGlobalScale = false;
   bool followChords = false; // follow the song's chord progression (audio/SongChords.h)
   // Steps land on their own sample (1) or at the start of the block that
   // crossed them (0: patches saved before the step-timing fix, set by
   // BeforeLoadParams). Not a control.
   int stepTiming = 1;
   void BeforeLoadParams() override { stepTiming = 0; }

   // UI-only: which preset the dropdown last showed as selected. Not visited
   // by VisitParams - the preset is an action that writes the real params
   // above, and those are already serialized; a persisted `preset` int would
   // be inert for AUDIOPARAMSWEEPTEST's Check B (see new-audio-node prompt).
   int mLastPresetUiIndex = 0;

   NoteCable noteInput;

   int HeldCount() const;      // main-thread readouts for the visualizer
   int CurrentNote() const;    // -1 if nothing is currently sounding
   int CurrentGridStep() const; // -1 if nothing is currently held (playhead parked)

   // Quantized restart: `level` is the restart button's level (mouse held or
   // CV high); a rising edge starts the pattern over on the Transport launch
   // grid (the next step / at once with none). Not saved: a loaded patch
   // starts on the transport grid.
   void SetRestartLevel(bool level);
   void RequestRestart();
   bool RestartArmed() const; // a restart is waiting for its grid line
   int RestartPresses() const { return mRestartPresses; }

private:
   std::unique_ptr<AudioArpeggiatorNode> mAudioNode;
   bool mRestartLevel = false;
   long long mRestartLevelStamp = 0; // ms of the last SetRestartLevel call (a culled button stops calling it)
   int mRestartPresses = 0;
   int mLastCookFrame = -1;
};

// A self-driving step sequencer (README.md §3, arity table: no note input,
// generates its own stream). Up to 16 steps, each an independent (note,
// velocity, enabled) triple edited as a vertical bar - drag sets pitch,
// the thin strip below sets velocity, the dot toggles the step on/off.
// `steps` controls how many of the 16 loop before wrapping, the same
// "length vs. fixed slot count" split Pattern (the modulator step sequencer)
// already uses.
class NoteSequencerNode : public INode, public INoteSource
{
public:
   static constexpr int kMaxSteps = 16;

   static INode* Create() { return new NoteSequencerNode(); }
   NoteSequencerNode();
   ~NoteSequencerNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   AudioNode* GetAudioNode() override;

   int steps = 8; // 1..kMaxSteps
   int rateMode = 0;          // 0 = synced (rateBeats), 1 = free (rateSeconds)
   float rateBeats = 0.25f;   // beats per step, synced mode
   float rateSeconds = 0.2f;  // seconds per step, free mode
   float gatePercent = 70.0f; // 0..100, percent of the step the note stays on
   bool useGlobalScale = false;
   // Steps land on their own sample (1) or at the start of the block that
   // crossed them (0: patches saved before the step-timing fix, set by
   // BeforeLoadParams). Not a control.
   int stepTiming = 1;
   void BeforeLoadParams() override { stepTiming = 0; }

   int stepNote[kMaxSteps];
   float stepVelocity[kMaxSteps];
   bool stepEnabled[kMaxSteps];

   int CurrentStep() const; // main-thread readout for the visualizer, -1 if stopped

   // Quantized restart: `level` is the restart button's level (mouse held or
   // CV high); a rising edge starts the pattern over on the Transport launch
   // grid (the next step / at once with none). Not saved: a loaded patch
   // starts on the transport grid.
   void SetRestartLevel(bool level);
   void RequestRestart();
   bool RestartArmed() const; // a restart is waiting for its grid line
   int RestartPresses() const { return mRestartPresses; }

private:
   std::unique_ptr<AudioNoteSequencerNode> mAudioNode;
   bool mRestartLevel = false;
   long long mRestartLevelStamp = 0; // ms of the last SetRestartLevel call (a culled button stops calling it)
   int mRestartPresses = 0;
   int mLastCookFrame = -1;
};

// A self-driving generative note source: a bounded random walk, not
// independent-per-step randomness - each new note is the previous note plus
// a small random offset (clamped to range, snapped to scale), so the line
// wanders instead of jumping around. That carried-forward previous-note
// state is "memory of previous note" (as opposed to Note Sequencer, whose
// steps are fixed data with no algorithm behind them). Step timing is beats,
// so it follows the transport the same way every other beat-synced node
// does; a bar's time signature is just "how many of these steps make a bar"
// at the rate chosen.
class RandomNoteGeneratorNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new RandomNoteGeneratorNode(); }
   RandomNoteGeneratorNode();
   ~RandomNoteGeneratorNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   AudioNode* GetAudioNode() override;

   int rangeLow = 48;
   int rangeHigh = 72;
   int scale = 13; // MusicTime::kChromatic
   int root = 0;
   int rateMode = 0;         // 0 = synced (rateBeats), 1 = free (rateSeconds)
   float rateBeats = 0.25f;
   float rateSeconds = 0.2f;
   int maxStep = 4; // semitones, max wander per step
   bool useGlobalScale = true; // follow Transport key/scale by default
   bool followChords = false; // follow the song's chord progression (audio/SongChords.h)
   float groove = 0.0f; // 0..1 swing amount: delays every odd step by groove * 0.5 * rateBeats (MPC-style swing)
   // 1 = the swing delay is honoured past the block it starts in; 0 = capped at one block (patches saved before
   // the fix, set by BeforeLoadParams). Not a control.
   int swingMode = 1;
   // Steps land on their own sample (1) or at the start of the block that
   // crossed them (0: patches saved before the step-timing fix, set by
   // BeforeLoadParams). Not a control.
   int stepTiming = 1;
   void BeforeLoadParams() override
   {
      swingMode = 0;
      stepTiming = 0;
   }

   int LastNote() const; // main-thread readout for the visualizer

private:
   std::unique_ptr<AudioRandomNoteGeneratorNode> mAudioNode;
   int mLastCookFrame = -1;
};

// A self-driving generative chord engine (README.md §3's Maze row: "scaled
// degrees, chord count, groove, strum, upper harmonics, humanise timing +
// velocity"). Picks its own chord roots by algorithm - a random scale degree
// every step, stacked in thirds (tertian chord-building over the chosen
// scale via MusicTime::DegreeToNote). Formerly two nodes (Maze and a
// grid-based Chorder); consolidated into one under the Chorder name.
class ChorderNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new ChorderNode(); }
   ChorderNode();
   ~ChorderNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   AudioNode* GetAudioNode() override;

   int scale = 0;   // MusicTime::kMajor
   int root = 0;
   int chordSize = 3;          // 2..6 stacked scale-degree thirds
   float rateBeats = 1.0f;     // groove - beats per chord
   float strumMs = 15.0f;      // 0..200, spacing between each chord tone's onset
   float humanizeTimingMs = 10.0f;
   float humanizeVelocity = 15.0f;
   float upperHarmonics = 20.0f; // 0..100 percent chance of an extra note an octave above
   bool useGlobalScale = true; // follow Transport key/scale by default
   bool followChords = false; // follow the song's chord progression (audio/SongChords.h)
   // Steps land on their own sample (1) or at the start of the block that
   // crossed them (0: patches saved before the step-timing fix, set by
   // BeforeLoadParams). Not a control.
   int stepTiming = 1;
   void BeforeLoadParams() override { stepTiming = 0; }

   // Progression mode: instead of a random functional-harmony walk, each rate
   // step plays the chord its cell names. The cell is the transport's step
   // index mod progSteps, so it stays on the bar after a seek or loop wrap.
   // progDegree is a 0-based scale degree, or -1 = hold the chord before it
   // (it keeps sounding); progType is NoteTheory::ChordType (0 = chord knob).
   enum Mode { kRandom = 0, kProgression = 1 };
   static constexpr int kProgCells = 8;
   int mode = kRandom;
   int progSteps = 4;
   int progDegree[kProgCells] = { 0, 4, 5, 3, 0, 4, 5, 3 };
   int progType[kProgCells] = {};
   // Copies NoteTheory::Progressions()[index] into the cells, sets rate to
   // one bar and switches to progression mode.
   void ApplyProgression(int index);
   int MatchingProgression() const; // index of the preset the cells equal, or -1

   // In progression mode "mode" is the only thing that makes the cells
   // audible; see INode's SweepPrerequisitesFor comment.
   std::vector<SweepParamPrereq> SweepPrerequisitesFor(const std::string& paramName) const override
   {
      if (paramName == "progSteps" || paramName.rfind("progDeg", 0) == 0 || paramName.rfind("progType", 0) == 0)
         return { { "mode", (float)kProgression } };
      return {};
   }

   int LastChordSize() const; // main-thread readout for the visualizer
   int CurrentProgCell() const; // cell playing now in progression mode, -1 otherwise

private:
   std::unique_ptr<AudioChorderNode> mAudioNode;
   int mLastCookFrame = -1;
};

// Layers up to eight transposed copies on top of every incoming note - input-
// driven and key-agnostic, unlike Chorder above (a self-clocked generator).
// The dry note always passes through unchanged; each of the eight voices is
// an independent semitone offset with its own enable switch, added on top of
// it, not instead of it. The set of voices actually sounding for a given
// input note is captured at note-on and replayed verbatim at note-off, so
// toggling a voice mid-note never stray-releases or strands a pitch.
class NoteStackNode : public INode, public INoteSource
{
public:
   static constexpr int kVoices = 8;

   static INode* Create() { return new NoteStackNode(); }
   NoteStackNode();
   ~NoteStackNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   INode* BypassSource() override { return noteInput.GetSource(); }
   AudioNode* GetAudioNode() override;

   // Each semitoneN only reaches the outbox when enabledN is on (see
   // ProcessBlock's `if (!ens[v]) continue;`) - every voice starts disabled,
   // so probing semitoneN in isolation from the node's spawn defaults is a
   // structural no-op. See INode's SweepPrerequisitesFor comment.
   std::vector<SweepParamPrereq> SweepPrerequisitesFor(const std::string& paramName) const override
   {
      for (int i = 0; i < kVoices; i++)
      {
         if (paramName == ("semi" + std::to_string(i)))
            return { { "enabled" + std::to_string(i), 1.0f } };
      }
      return {};
   }

   int  semitones[kVoices] = { 12, 7, 5, 3, -3, -5, -7, -12 };
   bool enabled[kVoices]   = { false, false, false, false, false, false, false, false };
   bool useGlobalScale = false;
   NoteCable noteInput;

   int LastStackSize() const; // main-thread readout: notes emitted for the last note-on

private:
   std::unique_ptr<AudioNoteStackNode> mAudioNode;
   int mLastCookFrame = -1;
};

// Single-knob note strumming processor: spreads simultaneous notes in a chord
// across time by strumMs per voice (ascending pitch order), while preserving
// original note gate lengths.
class NoteStrumNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new NoteStrumNode(); }
   NoteStrumNode();
   ~NoteStrumNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   INode* BypassSource() override { return noteInput.GetSource(); }
   AudioNode* GetAudioNode() override;

   float strumMs = 25.0f; // 0..200 ms
   NoteCable noteInput;

   int LastStrumCount() const;

private:
   std::unique_ptr<AudioStrumNode> mAudioNode;
   int mLastCookFrame = -1;
};

// A MIDI capturer/recorder/player with looping - records whatever note
// stream feeds it (tempo-relative timing, so it loops in sync regardless of
// BPM changes), then plays it back layered on top of the live input, which
// always passes through unchanged. Follows DrawNode's own record/play
// transport exactly (StartRecording/StopRecording/PlayRecording/
// StopPlayback) - the only real difference is this one's record/playback
// loop runs on the audio thread, since its data is notes, not pixels.
//
// The take is part of the patch (the `take` param), so undo, a copy, a saved
// patch and a DAW project all carry it. The audio thread owns the live take;
// this side mirrors it when asked (SyncTake) and hands a loaded one over as a
// whole. Every take has an id: a snapshot made during a take never cuts the
// take short when an undo of something else puts that snapshot back.
class NoteCapturerNode : public INode, public INoteSource
{
public:
   static constexpr int kMaxEvents = 16384; // note-ons and note-offs; the body says when a take is full

   struct Event
   {
      int note = 0;
      float velocity = 0.0f;
      bool isNoteOn = false;
      double beat = 0.0;
      int voiceId = 0;
   };
   struct Take
   {
      uint32_t id = 0; // 0 = nothing recorded
      double lengthBeats = 1.0;
      bool playing = false;
      double playPhase = 0.0; // the beat, within one length, that a playing lap starts on
      std::vector<Event> events;
   };

   static INode* Create() { return new NoteCapturerNode(); }
   NoteCapturerNode();
   ~NoteCapturerNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;
   bool LoadsTextInPlace() const override { return true; }

   NoteCable* NoteInputSlot(int slot) override { return slot == 0 ? &noteInput : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "notes" : nullptr; }
   INode* BypassSource() override { return noteInput.GetSource(); }
   AudioNode* GetAudioNode() override;

   bool loop = true;
   bool useGlobalScale = false; // snaps replayed notes to Transport key/scale on playback only - recording is unaffected
   NoteCable noteInput;

   void StartRecording();
   void StopRecording();
   void StartPlayback();
   void StopPlayback();
   void ClearRecording();

   bool IsRecording() const;
   bool IsPlaying() const;
   double RecordedLengthBeats() const;
   int RecordedCount() const;
   bool TakeFull() const { return RecordedCount() >= kMaxEvents; }
   double Playhead01() const; // 0..1 position within the loop, for the visualizer
   // The take as it stands, up to the last block the audio thread ran.
   const Take& CurrentTake();
   // Puts `take` in place of the held one (and stops a recording in progress).
   void SetTake(Take take);
   static std::string EncodeTake(const Take& take);
   static bool DecodeTake(const std::string& text, Take& out);

   // Main-thread readout for the keyboard visualizer: notes currently
   // sounding, whether from the live passthrough or the playback layer.
   void HeldKeys(bool out[128]) const;

private:
   void SyncTake();
   std::unique_ptr<AudioNoteCapturerNode> mAudioNode;
   int mLastCookFrame = -1;
   Take mTake;               // mirror of the audio thread's take
   uint32_t mTakeSeen = 0;   // its revision when mirrored
   std::string mTakeText;    // mTake encoded, for the patch
   bool mTakeTextStale = true;
};

// Balls bouncing inside a shape, emitting a note whenever one hits the wall.
// The physics runs on the audio thread (fixed-size ball array, no
// allocation), the same reason every other generator in this file ticks its
// clock there rather than on CookIfNeeded - a note's timing has to come from
// the same clock the rest of the note graph runs on. The main thread only
// ever reads a published snapshot of the ball positions to draw them; it
// never touches the simulation state.
class BouncingBallsNode : public INode, public INoteSource
{
public:
   enum Shape { kCircle, kSquare, kTriangle };
   static constexpr int kMaxBalls = 12;
   static constexpr float kBound = 0.9f; // shape's half-extent / radius, normalized -1..1 space

   static INode* Create() { return new BouncingBallsNode(); }
   BouncingBallsNode();
   ~BouncingBallsNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   AudioNode* GetAudioNode() override;

   int shape = kCircle;
   int numBalls = 4;    // 1..kMaxBalls
   float ballSize = 0.06f;  // 0.02..0.15, normalized to the shape's -1..1 space
   float ballSpeed = 0.6f;  // 0.05..2.0, units/sec in that same normalized space
   int rangeLow = 48;
   int rangeHigh = 84;
   int scale = 0;
   int root = 0;
   bool useGlobalScale = true;

   // Main-thread readouts for the visualizer: positions of the first
   // `numBalls` balls, normalized to the shape's -1..1 space, plus a
   // 0..1 flash level per ball that snaps to 1 on a wall hit and decays.
   int BallPositions(float outX[kMaxBalls], float outY[kMaxBalls], float outFlash[kMaxBalls]) const;

private:
   std::unique_ptr<AudioBouncingBallsNode> mAudioNode;
   int mLastCookFrame = -1;
};

class AudioMidiFileNode;
namespace MidiFile { struct Song; }

// Plays a Standard MIDI File as a note source: the file's notes land on the
// transport's beat timeline (the file's own tempo is ignored, the project bpm
// rules), so it follows play / stop / seek like every other beat-synced note
// node. Transpose shifts every note, position moves the playhead within the
// file, loop repeats the file (rounded up to a whole bar) forever.
class MidiFileNode : public INode, public INoteSource
{
public:
   static INode* Create() { return new MidiFileNode(); }
   MidiFileNode();
   ~MidiFileNode() override;

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;
   void VisitParams(ParamVisitor& v) override;

   AudioNode* GetAudioNode() override;

   std::string path;
   int transpose = 0;   // semitones
   float position = 0.0f; // 0..1 across the file: where playback starts (and jumps to when moved)
   bool loop = true;
   float velocity = 1.0f; // scales every note's velocity
   float speed = 1.0f;    // 1 = project bpm; the file's own tempo is ignored
   bool useGlobalScale = false; // snap played notes (after transpose) to Transport key/scale; drums never snap

   bool LoadFile(const std::string& filePath);
   const MidiFile::Song* GetSong() const { return mSong; }
   const std::string& Status() const { return mStatus; }
   // Loop length in beats (the file rounded up to a whole 4/4 bar), >= 4.
   double LoopBeats() const;
   // Main-thread readout of the playhead inside the file, in beats, -1 when stopped.
   double PlayheadBeats() const;

   // Quantized restart: `level` is the restart button's level (mouse held or
   // CV high); a rising edge starts the pattern over on the Transport launch
   // grid (the next step / at once with none). Not saved: a loaded patch
   // starts on the transport grid.
   void SetRestartLevel(bool level);
   void RequestRestart();
   bool RestartArmed() const; // a restart is waiting for its grid line
   int RestartPresses() const { return mRestartPresses; }

private:
   std::unique_ptr<AudioMidiFileNode> mAudioNode;
   bool mRestartLevel = false;
   long long mRestartLevelStamp = 0; // ms of the last SetRestartLevel call (a culled button stops calling it)
   int mRestartPresses = 0;
   std::vector<std::unique_ptr<MidiFile::Song>> mSongs; // every loaded song stays alive: the audio thread may still hold the old pointer
   const MidiFile::Song* mSong = nullptr;
   std::string mLoadedPath;
   std::string mStatus;
   int mLastCookFrame = -1;
};
