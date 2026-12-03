// Twin-Brain Neural Sample Generator (Note/MIDI Model -> Link Layer -> Sound/Synth Model).
// Pure C++ float32 forward pass over PyTorch-trained weights (NeuralSampleGenWeights.inc).
// Runs identically in native desktop C++ and Emscripten WebAssembly (infinite_gen_wasm).
#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace NeuralSampleGen
{
   // Controls & musical context passed into both brains.
   struct Context
   {
      uint64_t seed = 1;
      int familyIndex = 0;   // 0..11 (house, techno, trance, dnb, bass_music, breaks, downtempo, retro, ambient, experimental, hard, piano)
      int role = 0;          // Synth role: 0 Bass, 1 Keys, 2 Lead, 3 Pad, 4 Sequence, 5 Pluck/Perc
      bool minor = true;
      float bpm = 120.0f;
      float tone = 0.0f;     // -1..+1 (dark .. bright)
      float energy = 0.0f;   // -1..+1 (calm .. driving)
      float space = 0.0f;    // -1..+1 (dry .. vast)
      float mood = 0.0f;     // -1..+1 (tense/sad .. euphoric/warm)
      float variation = 0.5f;// 0..1 (sampling temperature & latent spread)
      int chordRoot = 0;     // 0..6
      bool isPluck = false;
   };

   // Brain 1 output A: 4-bar harmonic progression + chord voicing qualities.
   struct ChordOutput
   {
      int degrees[4] = { 0, 5, 3, 4 };
      int quality[4] = { 0, 0, 0, 0 }; // 0 triad, 1 7th, 2 sus/add9, 3 open inversion
   };

   // Brain 1 output B: 8-lane x 32-step (2-bar) drum groove with turnaround fill, velocity/ghost expressions + swing.
   struct GrooveOutput
   {
      std::string lanes[8];   // 16-char Bar 1 strings ('x', 'o', '.')
      std::string lanes32[8]; // 32-char 2-bar strings (Bar 1 + neural Bar 2 turnaround/fill)
      float vel[8][16] = {};
      float swing = 0.0f;
      float kickDensity = 0.25f;
      float syncopation = 0.3f;
   };

   // Brain 1 output C: 16-step bass or melody sequence with learned note expressions (velocity & gate).
   struct NoteSeqOutput
   {
      int degree[16] = {};   // -1 = rest, else 0..14 scale degree
      float vel[16] = {};    // 0.25..1.0
      float gate[16] = {};   // 0.20..0.95
   };

   // The Link Layer: summary of Brain 1's generated MIDI/notes fed into Brain 2's Sound/Synth Model.
   struct NoteContext
   {
      float noteDensity = 0.5f;
      float medianPitchNorm = 0.5f;
      float pitchSpanNorm = 0.35f;
      float velMean = 0.75f;
      float velStd = 0.12f;
      float gateMean = 0.55f;
      float syncopation = 0.30f;
      float kickDensity = 0.25f;
      float harmonicDensity = 0.35f;
      float isPluckHint = 0.0f;
   };

   // Multi-engine studio synth routing target chosen by Brain 2.
   enum class SynthEngine
   {
      Wavetable = 0,
      Analog = 1,
      FM = 2,
      Partials = 3,
   };

   // Brain 2 output: continuous synth DSP parameters (Multi-engine + Layering + Filter + Envelopes + FX + Modulation).
   struct SynthVoiceOutput
   {
      SynthEngine engine = SynthEngine::Wavetable;
      int clusterA = 0;
      int clusterB = 0;

      // Engine A (primary instrument)
      int aTable = 0;
      float aPos = 0.667f;
      int aUnison = 3;
      float aDetune = 14.0f;
      int aOctave = 0;
      float aLevel = 1.0f;

      // Engine B (instrument layering: sub / octave / detuned harmonic / texture)
      bool bOn = true;
      int bTable = 0;
      float bPos = 0.5f;
      int bUnison = 2;
      float bDetune = 18.0f;
      int bOctave = 0;
      int bSemi = 0;
      float bMix = 0.4f;

      // Filter + Filter Envelope
      int filterType = 1; // 1 = LP
      float cutoff = 2400.0f;
      float resonance = 0.2f;
      float filterEnvAmt = 1.5f;
      float fAttack = 5.0f;
      float fDecay = 350.0f;
      float fSustain = 0.3f;
      float fRelease = 250.0f;

      // Amp Envelope (coupled to NoteContext via Link Layer)
      float aAttack = 5.0f;
      float aDecay = 500.0f;
      float aSustain = 0.6f;
      float aRelease = 250.0f;

      // Modulation & FX Head
      float lfoDepth = 0.15f;
      float lfoRate = 0.3f;
      float drive = 0.2f;
      float chorusMix = 0.2f;
      float reverbMix = 0.2f;
      float reverbDecay = 0.4f;
      float delayMix = 0.15f;
   };

   // Map a style family string ("house", "techno", ...) to 0..11.
   int FamilyIndex(const char* family);

   // Brain 1: Neural Chord Progression Generator (GRU).
   ChordOutput GenerateChords(const Context& ctx);

   // Brain 1: Neural Drum Groove + Expression Generator (CVAE).
   GrooveOutput GenerateGroove(const Context& ctx, const char* cardLanes[8]);

   // Brain 1: Neural Melody/Bass + Note Expression Generator (GRU).
   NoteSeqOutput GenerateNoteSeq(const Context& ctx, bool isBass, uint16_t kickMask, int maxDegree);

   // Link Layer: summarize generated notes + groove into the 10-dim NoteContext for Brain 2.
   NoteContext BuildNoteContext(const NoteSeqOutput& seq, bool isBass, bool isPad, bool isPluck,
                                float kickDensity, float syncopation, float harmonicDensity);

   // Brain 2: Clustered Conditional Synth VAE + Instrument Layering + Link Layer -> DSP & FX params.
   SynthVoiceOutput GenerateSynthVoice(const Context& ctx, const NoteContext& noteCtx);
} // namespace NeuralSampleGen
