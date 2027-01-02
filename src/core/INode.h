#pragma once

#include <string>
#include <vector>

#include "core/NodeIssue.h"

// The base interface every Infinite node implements. An image node renders into
// a GL texture that downstream nodes read through GetOutputTexture(); audio,
// note, geometry and modulator capabilities are layered on through the mix-ins
// and slot accessors below. Cooking is pull-based and memoized per frame, so a
// node feeding several consumers renders once per frame, not once per consumer.
class IModulator;
class IGeometrySource;
class AudioNode;
class AudioCable;
class NoteCable;

// Mix-in for a node whose output is real-time audio (owns an AudioNode - see
// the two-object rule in docs/plans/audio/README.md). Lets audio-consuming
// dispatch (IsInputSlotCompatible, the topology builder, ...) find "is this
// an audio source" generically via dynamic_cast<IAudioSource*>, the same way
// IGeometrySource already lets geometry dispatch avoid a per-node-type
// dynamic_cast chain.
class IAudioSource
{
public:
   virtual ~IAudioSource() {}
   virtual AudioNode* GetAudioNode() = 0;

   // True for a source whose signal comes from outside the process entirely
   // (Audio In: a live mic/line-in tap) rather than from its own params
   // (Wavetable, Gain's passthrough of an upstream cable). AUDIOPARAMSWEEPTEST
   // uses this to know a param can't be shown to reach the audio thread by
   // rendering a block headless - there's no hardware to capture from - the
   // same reason a note source with no note-input pin (MIDI Notes) is
   // unobservable there. Default false: the overwhelming majority of audio
   // sources generate their own signal and are perfectly testable this way.
   virtual bool IsHardwareDriven() const { return false; }

   // True if `index` (an INode::OutputCount() output index) is this node's
   // audio-buffer output. Every existing IAudioSource has exactly one output
   // and it is the audio one, hence the default of true regardless of index.
   // VideoSourceNode is the first node with both an image output and an
   // audio output on the same INode, so the audio-consuming dispatch sites
   // (IsInputSlotCompatible et al., which currently ask "is this node an
   // IAudioSource" with no notion of which pin was dragged) need this to
   // avoid treating the node's image output as an audio source too - see
   // main.cpp's `srcIsAudioNode` call sites.
   virtual bool IsAudioOutputIndex(int /*index*/) const { return true; }
   virtual int AudioOutputSlotForPin(int /*pinIndex*/) const { return 0; }
};

// Mix-in for a node that produces or forwards note events (Note Sequencer;
// later MIDI In, Arpeggiator, Note Filter/Modify/Echo). Mirrors
// IAudioSource exactly, for exactly the same reason: it lets note-consuming
// dispatch (IsInputSlotCompatible, the three srcIsNoteSource call sites in
// main.cpp) find "is this a note source" generically via
// dynamic_cast<INoteSource*>, rather than a per-node-type chain that a new
// note node type could be added without updating. GetAudioNode() (not a
// GetNoteNode() of its own) is deliberate - the note-producing/consuming
// audio-thread object is still an AudioNode, just one that also overrides
// the note ports declared on AudioNode itself (NoteOutbox/SetNoteInbox);
// see docs/plans/audio/P3a-notes-prompt.md.
class INoteSource
{
public:
   virtual ~INoteSource() {}
   virtual AudioNode* GetAudioNode() = 0;
};

// Visits a node's saveable parameters.
//
// One declaration serves both directions: saving walks the fields and writes
// them, loading walks the same fields and fills them in. Writing separate save
// and load functions per node would mean two lists that have to agree, and the
// moment someone adds a parameter to one and not the other, patches quietly
// load with the wrong value.
//
// Names are stable keys in the patch file, so renaming one silently drops that
// parameter from existing patches - change the name only when the meaning
// genuinely changes.
class ParamVisitor
{
public:
   virtual ~ParamVisitor() {}
   virtual void Float(const char* name, float& value) = 0;
   virtual void Int(const char* name, int& value) = 0;
   virtual void Bool(const char* name, bool& value) = 0;
   virtual void Text(const char* name, std::string& value) = 0;
   virtual void Color(const char* name, float rgb[3]) = 0;
};

// Zero is reserved as "nothing produced yet", so the first real stamp is 1.
// Analogous to NextMeshRevision() (Mesh.h) on the geometry side; kept as an
// inline function-local static rather than a Mesh.cpp-style free function
// since INode has no matching .cpp to define one in.
inline unsigned long long NextTextureRevision()
{
   static unsigned long long sCounter = 0;
   return ++sCounter;
}

// Bumped once by each node that does real re-render work this frame (a
// cache hit does not bump it) - FilterNode's RunShaderPass, Render3DNode's
// draw passes, and so on. main.cpp compares this frame-over-frame to detect
// a fully idle patch (no node did new work) and log it, the same way a
// static Blender viewport eventually settles into "not re-rendering".
inline unsigned long long& NodeWorkCounter()
{
   static unsigned long long counter = 0;
   return counter;
}

// Flattens everything a node's VisitParams exposes into one comparable list,
// for source nodes that skip a cook when nothing changed (NoiseNode,
// ShapeNode - the FilterNode::Signature idea without a hand-kept field list).
// Modulation writes straight into the same fields before the cook loop, so a
// modulated param reads as changed here. Floats compare with ==, so a NaN
// never matches and just keeps the node cooking.
class ParamSnapshot : public ParamVisitor
{
public:
   std::vector<float> values;
   std::vector<std::string> texts;

   void Float(const char*, float& v) override { values.push_back(v); }
   void Int(const char*, int& v) override { values.push_back((float)v); }
   void Bool(const char*, bool& v) override { values.push_back(v ? 1.0f : 0.0f); }
   void Text(const char*, std::string& v) override { texts.push_back(v); }
   void Color(const char*, float rgb[3]) override { values.insert(values.end(), rgb, rgb + 3); }

   bool operator==(const ParamSnapshot& o) const { return values == o.values && texts == o.texts; }
   bool operator!=(const ParamSnapshot& o) const { return !(*this == o); }
};

class INode
{
public:
   virtual ~INode() {}

   virtual unsigned int GetOutputTexture() = 0;
   virtual int GetOutputWidth() const = 0;
   virtual int GetOutputHeight() const = 0;

   // Indexed overload for a node with more than one *image* output (build
   // step 11, §5.3 - Phase 1's only such node is FieldPixelNode's aux state
   // texture). Additive: the default falls back to the single-output getter
   // for index 0 and returns 0 for anything else, so every existing
   // single-output node needs no change at all. ImageCable::Pull() calls
   // this one; the 0-arg GetOutputTexture() above stays the primary API
   // every other call site already uses.
   virtual unsigned int GetOutputTexture(int index) { return index == 0 ? GetOutputTexture() : 0; }

   // Ensure this node has produced its output for the given frame (memoized).
   // Nodes with inputs should pull their inputs' CookIfNeeded() before rendering themselves.
   virtual void CookIfNeeded(int frameId) = 0;

   // Revision stamp for this node's current output texture: changes only when
   // the pixels actually change, mirroring IGeometrySource::MeshRevision() on
   // the mesh side. A node that tracks this for real lets downstream FilterNode
   // caches skip re-rendering when nothing upstream moved. The default hands
   // back a fresh value on every call - i.e. "always changed" - so any node
   // that doesn't override this stays exactly as conservative (and correct)
   // as the no-caching behavior that predates this mechanism.
   virtual unsigned long long TextureRevision() const { return NextTextureRevision(); }

   // Most nodes emit a single output. Modulators that carry more than one value
   // (an XY pad, say) report a higher count and hand back a different modulator
   // per index; see ModulatorForOutput in Modulation.h.
   virtual int OutputCount() const { return 1; }
   virtual const char* OutputLabel(int /*index*/) const { return "out"; }

   // Nodes that emit several control values return a distinct modulator per
   // output index. Returning null falls back to the node itself for output 0,
   // which is what every single-output modulator wants.
   virtual IModulator* ModulatorOutput(int /*index*/) { return nullptr; }

   // --- bypass -------------------------------------------------------------
   // A bypassed node is skipped entirely: anything pulling from it is handed
   // whatever its own pass-through input produces instead. Nodes with an image
   // input return that input's source here; sources return null, so bypassing
   // one simply removes it from the chain.
   bool bypassed = false;
   virtual INode* BypassSource() { return nullptr; }

   // --- group power --------------------------------------------------------
   // True while this node sits in a group that is switched off (written
   // every frame by GroupPowerUpdate). Unlike bypass nothing passes through: a
   // cable reading it gets no picture (black) and it is not cooked.
   bool blockOff = false;
   bool blockSeen = false;   // GroupPowerUpdate has met this node (a new one starts at its group's level)

   // The node's current problem, if any (missing file, plugin that would not load, compile error, no input
   // device). Polled while the node is drawn, so it must be cheap and must not touch the disk or the GPU.
   virtual NodeIssue Issue() const { return {}; }
   // The raw compile error of a node that runs code written in the patch (every Field node, Formula's GLSL,
   // Equation's formula), or empty when that code compiles. The headless CLI reports it as E_FIELD_COMPILE
   // (`s code`) or E_FORMULA_COMPILE (`s formula`) in --validate, --explain, --frame and --render, so the
   // check and the render name the same cause. Cheap: a stored string, no compile.
   virtual std::string CodeError() const { return {}; }
   // What the badge's click does for Fix::Relink: ask for a replacement file. Returns true if the node changed.
   virtual bool Relink() { return false; }

   // Label shown next to an input pin. Defaults to A, B, C... in the editor.
   virtual const char* InputLabel(int /*slot*/) const { return nullptr; }

   // Declare every parameter that should survive a save/load round trip.
   // A node that does not override this saves its connections and position but
   // none of its settings.
   virtual void VisitParams(ParamVisitor& /*visitor*/) {}

   // Undo and Redo keep the running node when they can and put the old values into it (PatchLoad.cpp): numbers always,
   // the way a hand on the knob would. A changed text (a file path, code, a document) makes the node anew instead,
   // unless the node says here that its VisitParams takes a new text on a running node, dropping what no longer holds.
   virtual bool LoadsTextInPlace() const { return false; }

   // Called on a node spawned from a saved patch, just before its saved
   // params are applied. A node sets here any param whose ABSENCE from a
   // patch means "saved before this existed" (e.g. FilterNode's Linear
   // light goes off), so old patches keep their look while a node made
   // fresh from the picker gets the new default.
   virtual void BeforeLoadParams() {}
   // The same for a key first saved by rev 3 files (Patch::kRevision).
   virtual void BeforeLoadRev3() {}
   // The same for rev 4 files.
   virtual void BeforeLoadRev4() {}
   // The same for rev 5 files.
   virtual void BeforeLoadRev5() {}

   // Address of the pointer field backing geometry input `slot`, or nullptr if
   // this node has no geometry input there. Lets connect/disconnect/rebuild be
   // generic instead of a per-class dynamic_cast chain: a caller that wants to
   // wire slot N just does `*node->GeometryInputSlot(N) = source` instead of
   // knowing which of `input`/`pointSource`/`inputs[N]`/... to reach for.
   virtual IGeometrySource** GeometryInputSlot(int /*slot*/) { return nullptr; }

   // Same idea as GeometryInputSlot, but for modulator input pins (see MathNode).
   virtual IModulator** ModulatorInputSlot(int /*slot*/) { return nullptr; }
   virtual int ModulatorInputCount() const { return 0; }

   // Same idea as GeometryInputSlot, but for audio/note input pins. Unlike
   // GeometryInputSlot (address of a raw pointer field), these hand back the
   // AudioCable/NoteCable object itself, since AudioCable/NoteCable aren't
   // raw pointer types - matching how CableFor hands back an ImageCable*.
   virtual AudioCable* AudioInputSlot(int /*slot*/) { return nullptr; }
   virtual NoteCable* NoteInputSlot(int /*slot*/) { return nullptr; }

   // Address of this node's underlying AudioNode, for wiring note ports
   // only - distinct from IAudioSource::GetAudioNode(), which additionally
   // means "this node participates in the audio *buffer* DAG" (makes it a
   // valid cable-connectable audio source as far as IsInputSlotCompatible
   // et al are concerned). A node that owns an AudioNode purely to step
   // note-driven state on the real-time thread, but whose output is not an
   // audio buffer (Envelope: its output is a modulator value, read via
   // IModulator::Value01()), overrides this instead - it lets the topology
   // builder (main.cpp's RebuildAudioTopology) find its AudioNode to call
   // PrepareToPlay/ProcessBlock/SetNoteInbox on, without also making it
   // wireable as an audio source. Every IAudioSource already satisfies the
   // same need through its own GetAudioNode(); the topology builder checks
   // that first and only falls back to this for the note-only types that
   // need it.
   virtual AudioNode* AudioNodeForNotePorts() { return nullptr; }

   // A bypassed node normally drops out of the audio topology. A node that holds state in the
   // outside world (MIDI Out's sounding notes) overrides this to stay in it: the topology then
   // tells its audio half about the bypass through AudioNode::SetBypassed, and that half
   // releases what it holds and goes quiet instead of vanishing mid-note.
   virtual bool KeepsAudioHalfWhenBypassed() const { return false; }

   // A node that must be processed every block even when nothing downstream
   // pulls it - e.g. a Sampler that is currently capturing its audio input.
   // Without this, a node with no path to an Audio Out and no note input
   // never gets an AudioTopologyEntry, so ProcessBlock never runs and it
   // can't do work that only happens inside ProcessBlock (like recording).
   virtual bool RequiresAudioProcessing() const { return false; }

   // True for a node whose output comes from outside the process entirely -
   // a live camera, MIDI controller, or Syphon/Spout receiver - and so can't
   // be pre-synthesized for an Offline Render take (main.cpp's
   // FindHardwareDrivenNode). Distinct from IAudioSource::IsHardwareDriven
   // above (which exists for the headless audio-param sweep and predates
   // this one): this virtual lives on INode itself so non-audio hardware
   // sources (camera, MIDI, Syphon In) can answer it too, without pulling in
   // IAudioSource. A node satisfying both (Audio In) overrides this one
   // function to answer both, since the signatures match exactly.
   virtual bool IsHardwareDriven() const { return false; }

   // Declarations for `--describe` (hardware_driven's two neighbours); neither refuses a render.
   // Live input: the output comes from a person or the network at play time (on-screen Keyboard,
   // OSC Receive) and is silent or still in a headless render. Hardware-driven sources are live too.
   // A File > New Synth starts with a Keyboard, so it must not refuse Render Now the way MIDI In does.
   virtual bool IsLiveInput() const { return IsHardwareDriven(); }
   // Machine-dependent: the output needs something installed on this machine (a VST3/AU plugin,
   // the tracking pack), so the same patch renders differently elsewhere.
   virtual bool IsMachineDependent() const { return false; }
   // Reads a learned profile or MovementStats on disk; headless runs without one.
   virtual bool IsProfileDependent() const { return false; }

   // A param whose audible effect only shows up when another param sits at a
   // specific value (unison-spread params like "detune"/"stereoWidth" are a
   // no-op while "unison" == 1) needs that other param set first, or a sweep
   // that probes it from a fresh node's own defaults will false-FAIL it.
   // EffectDefs.h's EffectParamDef::prerequisites gives table-driven
   // AudioEffectNode instances this escape hatch already; a hand-rolled node
   // (a real C++ class, not an EffectDefs.cpp row) has no table entry for
   // FindEffectParamDef to find, so it overrides this instead. Return one
   // entry per prerequisite that must hold for `paramName` to be observable
   // in isolation.
   struct SweepParamPrereq
   {
      std::string paramName;
      float value = 0.0f;
   };
   virtual std::vector<SweepParamPrereq> SweepPrerequisitesFor(const std::string& /*paramName*/) const { return {}; }

   // AUDIOPARAMSWEEPTEST: called once on each freshly built rig, before any param is probed. A node
   // whose audio side is silent until it holds state that is not a param (a learned model, a loaded
   // sample) seeds that state here, so the sweep can observe its params at all.
   virtual void SweepPrepare() {}
   // True when the node only acts as the transport clock advances (a step/onset scheduler). The
   // sweep then runs the transport from beat 0 for that rig, so probes see more than the first block.
   virtual bool SweepNeedsClock() const { return false; }
   // Blocks the sweep measures over (default 1). A node whose params only show up across a pattern, a
   // loop wrap or a stretch window (Drum Sequencer steps, Audio File loop) asks for a longer window; the
   // signature is then the sum of per-block RMS and the max peak, or the band energies below.
   virtual int SweepMeasureBlocks() const { return 1; }
   // True when peak/RMS cannot see the node's params (pitch/stretch/window changes move spectrum, not
   // level). The measured window is then reduced to log band energies at fixed frequencies.
   virtual bool SweepSpectralSignature() const { return false; }
   // Runs once per rig after the optional param alteration and its cook (paramName is the param being
   // probed), on the control and the altered rig alike. For params that act on an edge (transport play/pause) rather than a steady value; the
   // node does its own CookIfNeeded(frameId++) calls so both rigs go through the same edge.
   virtual void SweepPostAlter(const std::string& /*paramName*/, int& /*frameId*/) {}
};
