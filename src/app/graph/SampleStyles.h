#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "app/graph/OfflineGraph.h"

// The music style cards (tools/catalog/styles_music.json), compiled into a
// patch the Generate Samples node renders. A port of tools/universe/styled.py
// build(): the same card fields mean the same thing, so a style sounds like
// itself in the app and in the corpus tools. Deterministic in the recipe, not
// bit-exact with the Python (its own random stream).
namespace SampleStyles
{
   struct Style
   {
      const char* id;
      const char* name;   // lowercase display name
      const char* family; // dropdown group
   };
   int Count();
   Style At(int i);
   int Find(const std::string& id); // -1 when unknown

   // Which part of the style a sample is: the whole mix, or one layer of it.
   // A part is drawn from the same seed as the full mix, so "drums" of a seed
   // is the drum layer of that seed's full loop (percussion and fx, which the
   // full mix may not have, are made from the card's own figures; pads and
   // plucks are the card's chords with the voice's envelope set for them).
   enum class Part
   {
      Full,       // "all": the whole mix
      Synths,     // bass and the motif line on the card's voices
      Pads,       // the chords held long on a slow-swelling voice
      Plucks,     // the chords arpeggiated on a short, plucked voice
      Percussion, // clap, toms, bell
      Drums,      // kick, snare, hats
      Bass,       // one bass line on a built bass voice
      Fx,         // risers, sweeps, impacts, textures
      Foley,      // taps, steps, knocks, drips, rustles
      Keys,       // chords struck on a piano, tine, organ or clav voice
      Leads,      // a single line on a lead voice
      Textures,   // drones, beds, grains: sound with no pulse
      Kicks,      // the kick lane alone, in a genre's pattern
      Snares,     // snare and clap
      Hats,       // closed and open hats
      Toms,       // toms and bell
      Strings,    // the String node: bowed chords held long, or plucked ones arpeggiated
      Winds,      // the Wind node: a single line on a clarinet, sax, flute or brass voice
      Piano,      // the Piano node: chords on a grand, upright or felt piano, or an electric (tine, reed)
      Count
   };
   const char* PartName(Part p); // lowercase: "all", "synths", ...

   struct Recipe
   {
      std::string style = "deep_house";
      uint32_t seed = 1;
      uint32_t noteSeed = 0;  // optional latent lock: 0 = follow seed; >0 = independent note/groove seed
      uint32_t soundSeed = 0; // optional latent lock: 0 = follow seed; >0 = independent synth/FX seed
      float variation = 0.5f; // 0 = node defaults, 1 = twice the corpus's spread
      int bars = 2;
      // <= 0: the card picks (its tempo band, a random root). Otherwise these.
      float bpm = 0.0f;
      int key = -1;
      int scale = -1; // MusicTime scale; < 0: the card picks
      Part part = Part::Full;
      // Lean the choices toward this machine's learned profiles (UserStyle):
      // key and scale, motif steps and rhythm, velocities, ghost notes. Off
      // for the website pool and the tests, which must not depend on a player.
      bool personal = false;
      // The dots, each -1..1; 0 everywhere is the sample as it always was.
      // The same seed with other dots is the same sample, shifted:
      //   tone   darker .. brighter     (synth filter cutoff, measured: cutoff moves brightness 92% of the time)
      //   energy calm .. driving        (tempo, note velocity, hat density, a little cutoff)
      //   space  dry, close .. wide     (envelope release, measured 89%; reverb and delay amount)
      //   mood   dark .. bright feeling (minor or major family scale, a little tempo and cutoff; a cue, not a guarantee)
      float tone = 0.0f, energy = 0.0f, space = 0.0f, mood = 0.0f;
      // How a part is played, for the Piano Roll's Generate (docs/plans/piano-roll/README.md §12.3).
      // Each < 0 means "the card picks": the draw is still made and then replaced, so the other
      // parts keep their draws and every existing sample compiles unchanged.
      int keysPlay = -1;   // Keys: 0 held chords, 1 comp, 2 arpeggio, 3 chords with a top line
      int chordSize = -1;  // Keys: 2..6 notes per chord
      int arpMode = -1;    // Keys arpeggio: an Arpeggiator mode
      int arpOctaves = -1; // Keys arpeggio: 1..4
      int bassRole = -1;   // Bass: 0 long, 1 rolling, 2 melodic, 3 funk, 4 wobble, 5 trap 808, 6 acid
   };

   struct Compiled
   {
      std::string patch;   // .inf text: the generated graph, readable as a patch
      int tap = 0;         // node index whose output is the sample
      float bpm = 120.0f;
      int root = 0;
      int scale = 0;
      std::vector<app::OfflineGraph::Motion> motions;
      // What the take drew, in order: "prog:<i>" and "line:<i>" (note bank rows), "voice:vital:<role>:<row>" and
      // "voice:designed:<voice>". A part whose voice is replaced lists both; the later one plays. For local learning.
      std::vector<std::string> picks;
      // Kit coherence (SampleCompat.inc): the held-out model's mean pair score of the kit the prior drew and of the kit
      // compat picked; -1 when no strong pair was live (the prior stands).
      float compatOld = -1.0f, compatNew = -1.0f;
      std::string error;   // non-empty: unknown style
   };
   Compiled Compile(const Recipe& r);
   // This machine's learned weights, "part|prog:3" -> weight (LearningLog). They lean a personal recipe's draws from the
   // note bank; null, or a recipe that is not personal, draws uniformly as always. Any thread.
   void SetPickWeights(std::shared_ptr<const std::map<std::string, double>> weights);

   // The part of a compiled graph that feeds `tap`: its nodes and wires, renumbered from 1, `newTap` its new index. A
   // style compiles every part of the arrangement (drums, chords, bass) and a take taps one, so the rest would only be
   // noise on a canvas. A ducker keyed from the drums is spliced out (it would drag the kit in through its key).
   std::string UpstreamOf(const std::string& patch, int tap, int& newTap);
   // Largest gap between the engine's kit-coherence score and compat_model.py's on the reference lanes (self-test).
   float CompatParityError();

   // The melody critic Generate Samples runs on its motifs, on a line of MIDI
   // notes: false when it fails the critic floor (too few notes, too wide,
   // too leapy, or unlikely against the corpus), else `score` is 0..1.
   bool JudgeMelody(const std::vector<int>& pitches, int root, int scale, float& score);

   // Every type a style can place as a synth, effect or note effect.
   std::vector<std::string> PoolTypes();
   // The smallest patch that sounds `type` at its defaults: a steady note
   // sequence into it (a synth), through it into a synth (a note effect), or
   // a synth through it (an effect). The worker self-test renders each.
   Compiled Probe(const std::string& type);
}
