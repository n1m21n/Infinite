#include "app/ui/ParamHelp.h"
#include "core/I18n.h"

#include <cctype>
#include <cstddef>
#include <cstring>

namespace ParamHelp
{
   namespace
   {
      // Families, by type name (a node's category string differs between the palette, presets and
      // tests, so it is not used here).
      const char* const kSynths[] = {
         "Analog", "Cymbal", "Drum Sequencer", "Equation Synth", "FM", "Field Synth", "Generate Samples", "Grain Molder",
         "Granular", "Looper", "MPC", "Membrane", "Metallic", "Molder", "Oscillator", "Partials", "PaulStretch", "Piano",
         "Sampler", "Slicer", "Spectral Synth", "String", "Wave Terrain", "Wavetable", "Wind",
      };
      const char* const kEffects[] = {
         "Audio Filter", "EQ", "Dynamics", "Limiter", "Delay", "Reverb", "Drive", "Saturator", "Stereo",
         "Pitch Shifter", "Chorus", "Flanger", "Phaser", "Bitcrush", "Transient Shaper", "Stutter", "Ring Mod",
         "Frequency Shifter", "Tremolo", "Formant Filter", "Wavetable Shaper", "Resonator Bank", "Cycle Shaper",
         "Spec Blur", "Key-Snap", "Spectrum Slide", "Shape Resonator", "Convolution Reverb",
      };
      const char* const kNoteModules[] = {
         "Arpeggiator", "Bouncing Balls", "Chorder", "Keyboard", "MIDI File", "MIDI Notes", "Note Echo",
         "Note Filter", "Note Router", "Note Sequencer", "Note Strum", "Piano Roll", "Quantizer",
         "Random Note Generator", "Velocity Curve", "Humanizer", "Note Capturer", "Note Stack", "Note Switcher",
         "Predictive Notes", "Predictive Rhythm",
      };
      const char* const kModulators[] = {
         "LFO", "Random", "MSEG", "Math", "Range to Range", "Smoothing", "Invert", "MIDI CC", "Note Expression",
         "Pattern", "Voice Spread", "CV Recorder", "CV to Pitch", "Note to CV", "Velocity to CV", "Audio to CV",
         "Mod Curve", "Mod Depth", "Compare",
      };
      const char* const kSoundUtilities[] = {
         "Gain", "Blend Audio", "Audio In", "Splitter", "Spatial Mixer", "Mixer", "Audio File",
      };

      template <size_t N>
      bool In(const char* const (&list)[N], const std::string& name)
      {
         for (const char* s : list)
            if (name == s)
               return true;
         return false;
      }

      struct Entry
      {
         const char* scope;  // '|'-separated: module type names, or @synth @fx @notes @mod @sound *
         const char* labels; // '|'-separated normalized labels
         const char* text;   // English translation key
      };

      // Short, plain and true for every module the scope reaches. A label that means different
      // things on different modules gets an entry per module rather than a vague shared one.
      const Entry kEntries[] = {
      { "@sound", "volume", I18N_KEY("How loud this module plays.") },
      { "@sound", "pan", I18N_KEY("Moves the sound to the left or right.") },
      { "@fx", "mix", I18N_KEY("How much of the effect you hear: 0 is the dry sound, 1 is only the effect.") },
      { "@sound", "output|level", I18N_KEY("Output level of this module.") },
      { "*", "seed", I18N_KEY("Changes the random pattern. The same seed always gives the same result.") },
      { "@synth", "unison|voices", I18N_KEY("How many copies of the sound play together. More copies sound thicker and wider.") },
      { "@synth", "detune", I18N_KEY("Pulls the copies slightly out of tune with each other for a thicker sound. Does nothing with one copy.") },
      { "@synth", "fine|finetune", I18N_KEY("Fine tuning in cents (100 cents is one semitone).") },
      { "@synth", "pitch", I18N_KEY("Moves the pitch up or down in semitones.") },
      { "@synth", "freq", I18N_KEY("The pitch it plays when no note cable is connected, in Hz.") },
      { "@synth", "glide", I18N_KEY("How long each note takes to slide to its pitch from the last note. 0 jumps straight there.") },
      { "@synth", "bend", I18N_KEY("How far pitch bend moves the pitch, in semitones.") },
      { "@synth", "filter|cutoff", I18N_KEY("Filter cutoff. Lower values remove more of the high end, so the sound gets darker.") },
      { "@synth", "reso|resonance", I18N_KEY("Resonance boosts the sound right at the filter cutoff, for a sharper, ringing tone.") },
      { "@synth", "drive", I18N_KEY("Pushes the sound into soft distortion for more grit.") },
      { "@synth", "phase", I18N_KEY("Where in its wave each note starts.") },
      { "@synth", "fm depth", I18N_KEY("How strongly the FM input bends this sound's pitch.") },
      { "@synth", "attack", I18N_KEY("How fast the sound rises when a note starts.") },
      { "@synth", "decay", I18N_KEY("How long the sound takes to fall away after it starts.") },
      { "@synth", "sustain", I18N_KEY("The level the sound holds while the note is held down.") },
      { "@synth", "release", I18N_KEY("How long the sound fades after you let go of the note.") },
      { "@synth", "amount", I18N_KEY("How strongly the envelope moves what it controls.") },
      { "@synth", "start", I18N_KEY("Where playback starts in the sample.") },
      { "@synth", "end", I18N_KEY("Where playback ends in the sample.") },
      { "Oscillator", "sync", I18N_KEY("Hard sync restarts the wave early, adding bright, tearing overtones. 1 is off.") },
      { "Wavetable", "position", I18N_KEY("Moves through the frames of the wavetable to change the tone.") },
      { "Wavetable", "warp", I18N_KEY("How strongly the chosen warp mode bends the waveform.") },
      { "Wavetable", "warp ratio", I18N_KEY("Pitch ratio of the second wave used by the sync and cross-modulation warp modes.") },
      { "Wavetable", "stereo width", I18N_KEY("Spreads the unison copies across left and right.") },
      { "Wavetable", "phase random", I18N_KEY("Starts each unison copy at a random point in its wave, for a looser sound.") },
      { "Wavetable", "mix a-b", I18N_KEY("Crossfades between engine A and engine B.") },
      { "Analog", "vol 1", I18N_KEY("Level of oscillator 1.") },
      { "Analog", "vol 2", I18N_KEY("Level of oscillator 2.") },
      { "Analog", "pw", I18N_KEY("Pulse width of oscillator 1: turns a square wave from hollow to thin and nasal.") },
      { "Analog", "voices", I18N_KEY("How many copies of oscillator 1 stack together. More copies sound thicker.") },
      { "Analog", "mix", I18N_KEY("Balance between oscillator 1 and oscillator 2.") },
      { "Analog", "sub", I18N_KEY("Level of the sub oscillator, one octave below.") },
      { "Analog", "noise", I18N_KEY("Adds white noise to the sound.") },
      { "Analog", "key track", I18N_KEY("How much the filter follows the note: higher notes open it more.") },
      { "Analog", "spread", I18N_KEY("Splits the stacked copies between left and right for a wider sound.") },
      { "Analog", "fm", I18N_KEY("How strongly oscillator 2 bends the pitch of oscillator 1 (FM).") },
      { "Metallic", "transient", I18N_KEY("How hard the metal is struck.") },
      { "Metallic", "decay", I18N_KEY("How long the metal keeps ringing.") },
      { "Metallic", "stiffness", I18N_KEY("Low sounds more like a string, high more like a bell.") },
      { "Metallic", "width", I18N_KEY("Stereo width of the sound.") },
      { "String", "hardness", I18N_KEY("How hard the pick or hammer is: soft and dull up to hard and bright.") },
      { "String", "position", I18N_KEY("Where along the string it is played. Changes which overtones ring.") },
      { "String", "tone", I18N_KEY("How bright the string stays as it rings.") },
      { "String", "decay", I18N_KEY("How long a held note keeps ringing.") },
      { "String", "stiffness", I18N_KEY("Stretches the upper overtones sharp, like a piano or a metal string.") },
      { "String", "body", I18N_KEY("Blends from the bare string into the resonance of its body.") },
      { "String", "pressure", I18N_KEY("How hard the bow presses on the string.") },
      { "Wind", "breath", I18N_KEY("How hard you blow: soft and dark up to loud and bright.") },
      { "Wind", "tone", I18N_KEY("How bright the instrument sounds.") },
      { "Wind", "noise", I18N_KEY("How much air you hear in the breath.") },
      { "Wind", "vibrato", I18N_KEY("A gentle wobble in the breath.") },
      { "Wind", "attack", I18N_KEY("How fast the breath comes in.") },
      { "Wind", "release", I18N_KEY("How fast the breath fades out.") },
      { "Piano", "hardness", I18N_KEY("How hard the hammer felt is: soft and round up to hard and bright.") },
      { "Piano", "decay", I18N_KEY("How long a held note sings.") },
      { "Piano", "tremolo", I18N_KEY("On the electric pianos, a wobble in volume or stereo position.") },
      { "Cymbal", "position", I18N_KEY("Where you strike: centre to edge. The edge wakes more of the plate.") },
      { "Cymbal", "hardness", I18N_KEY("What you strike with: a soft mallet up to a stick tip.") },
      { "Cymbal", "crash", I18N_KEY("How hard a full-velocity hit bends the metal: low rings, high glides in pitch and breaks into a crash.") },
      { "Cymbal", "tune", I18N_KEY("Semitones added to the note that strikes it.") },
      { "Cymbal", "dome", I18N_KEY("How high the plate is domed. A higher dome raises the ring-shaped tones. Changing it stops what is ringing.") },
      { "Cymbal", "decay", I18N_KEY("How long the low ring lasts.") },
      { "Cymbal", "damp", I18N_KEY("How much sooner the high shimmer dies than the low ring.") },
      { "Membrane", "position", I18N_KEY("Where across the head you strike: center to rim. Changes which drum modes ring.") },
      { "Membrane", "tension", I18N_KEY("How much a hard hit stretches the head sharp before settling back to pitch.") },
      { "Membrane", "tone", I18N_KEY("How hard the mallet or hand is: soft and warm up to sharp and bright.") },
      { "Membrane", "decay", I18N_KEY("How long the drumhead keeps ringing.") },
      { "Membrane", "damp", I18N_KEY("How quickly the upper overtones fade against the main pitch.") },
      { "Membrane", "body", I18N_KEY("Blends in the resonance of the kettle, shell, or air cavity.") },
      { "FM", "ratio", I18N_KEY("This operator's pitch as a multiple of the note's pitch.") },
      { "FM", "freq", I18N_KEY("This operator's frequency in Hz while fixed is on.") },
      { "FM", "level", I18N_KEY("For a carrier, how loud it is. For a modulator, how much it changes the sound it feeds.") },
      { "FM", "feedback", I18N_KEY("Lets operator 4 modulate itself, from a brighter sine to a buzz.") },
      { "Partials", "formant", I18N_KEY("Moves the vocal character up or down without changing the pitch.") },
      { "Partials", "partials", I18N_KEY("Thins the sound from the top. Fewer partials sound simpler.") },
      { "Partials", "morph", I18N_KEY("Crossfades, partial by partial, into the second sample.") },
      { "Partials", "speed", I18N_KEY("How fast it moves through the sample, without changing the pitch.") },
      { "Partials", "noise", I18N_KEY("Level of the noisy part that is left over after the analysis.") },
      { "Molder", "chaos", I18N_KEY("How far the next roll jumps from the last one.") },
      { "Molder", "tone", I18N_KEY("Balance between the pitched part and the noisy part.") },
      { "Molder", "air", I18N_KEY("Level of the steady hiss in the noisy part.") },
      { "Molder", "snap", I18N_KEY("Level of the attack clicks in the noisy part.") },
      { "Molder", "stretch", I18N_KEY("Spreads the overtones further apart or closer together.") },
      { "Molder", "time", I18N_KEY("Warps the timing of the attacks and decays.") },
      { "Grain Molder", "amount", I18N_KEY("0 keeps the grains in their original order. 1 sorts them fully.") },
      { "Sampler|Looper", "speed", I18N_KEY("Playback speed. The pitch moves with it, and below 0 plays backwards.") },
      { "Slicer", "speed", I18N_KEY("Playback speed. The pitch moves with it.") },
      { "Sampler", "position", I18N_KEY("Where in the sample each note starts, inside the start and end range.") },
      { "Sampler|Looper", "fade in", I18N_KEY("How long the sound takes to fade in.") },
      { "Sampler|Looper", "fade out", I18N_KEY("How long the sound takes to fade out.") },
      { "Slicer|Generate Samples", "sensitivity", I18N_KEY("How easily a new slice is found. Higher finds more slices.") },
      { "Slicer|Generate Samples", "count", I18N_KEY("How many slices to keep.") },
      { "Granular", "pos", I18N_KEY("Where in the sample the grains are taken from.") },
      { "Granular", "scan", I18N_KEY("Moves the grain position through the sample by itself. Below 0 goes backwards.") },
      { "Granular", "size", I18N_KEY("Length of each grain.") },
      { "Granular", "density", I18N_KEY("How many grains play each second.") },
      { "Granular", "spray", I18N_KEY("Random jitter in where each grain starts.") },
      { "Granular", "rnd size", I18N_KEY("Random variation in each grain's length.") },
      { "Granular", "rnd pitch", I18N_KEY("Random variation in each grain's pitch.") },
      { "Granular", "reverse", I18N_KEY("Chance that a grain plays backwards.") },
      { "Granular", "pan spread", I18N_KEY("Scatters the grains between left and right.") },
      { "Granular", "width", I18N_KEY("Stereo width of the grain cloud.") },
      { "Granular", "mix", I18N_KEY("Blends from the live input (0) to the grains (1).") },
      { "PaulStretch", "stretch", I18N_KEY("How many times longer the sound becomes.") },
      { "PaulStretch", "phase rand", I18N_KEY("1 gives a smooth texture. Lower values keep more of the original attacks.") },
      { "PaulStretch", "freq shift", I18N_KEY("Shifts every frequency by the same amount in Hz, which sounds metallic.") },
      { "Drum Sequencer", "transient", I18N_KEY("Below 0 softens the start of each hit, above 0 makes it punchier.") },
      { "Drum Sequencer", "swing", I18N_KEY("Delays every second step for a shuffled groove.") },
      { "Drum Sequencer|Note Sequencer", "steps", I18N_KEY("How many steps loop.") },
      { "Equation Synth", "a|b|c|d", I18N_KEY("Feeds this value straight into the equation, so turning it reshapes the wave.") },
      { "Wave Terrain", "centerx|centery", I18N_KEY("Moves the center of the path across the image, which changes the tone.") },
      { "Wave Terrain", "radiusx|radiusy", I18N_KEY("Size of the path across the image, which changes the tone.") },
      { "Wave Terrain", "rotation", I18N_KEY("Turns the path across the image.") },
      { "Spectral Synth", "minhz", I18N_KEY("Frequency of the bottom row of the image.") },
      { "Spectral Synth", "maxhz", I18N_KEY("Frequency of the top row of the image.") },
      { "Spectral Synth", "thresh", I18N_KEY("Parts of the image darker than this stay silent.") },
      { "Spectral Synth", "contrast", I18N_KEY("Pushes bright and dark parts of the image further apart.") },
      { "Spectral Synth", "pos", I18N_KEY("Moves the read position across the image by hand.") },
      { "@notes", "transpose", I18N_KEY("Shifts every note up or down in semitones.") },
      { "@notes", "vel", I18N_KEY("Changes how hard every note is played.") },
      { "Keyboard", "velocity", I18N_KEY("How hard the notes you play here are played.") },
      { "Keyboard", "octave", I18N_KEY("Moves the keyboard up or down by octaves.") },
      { "Arpeggiator|Note Sequencer", "gate", I18N_KEY("How much of each step the note sounds for.") },
      { "Arpeggiator", "octaves", I18N_KEY("How many octaves the pattern climbs through.") },
      { "Note Filter", "chance", I18N_KEY("Chance that each note gets through.") },
      { "Note Filter", "lo", I18N_KEY("Lowest note that gets through.") },
      { "Note Filter", "hi", I18N_KEY("Highest note that gets through.") },
      { "Random Note Generator", "lo", I18N_KEY("Lowest note it can play.") },
      { "Random Note Generator", "hi", I18N_KEY("Highest note it can play.") },
      { "Random Note Generator", "wander", I18N_KEY("Largest step in semitones from one note to the next.") },
      { "Note Strum|Chorder", "strum", I18N_KEY("Spaces out the notes of a chord so they start one after another.") },
      { "Chorder|Humanizer", "hu.time", I18N_KEY("Random timing change for each note, for a human feel.") },
      { "Chorder|Humanizer", "hu.vel", I18N_KEY("Random change in how hard each note is played, for a human feel.") },
      { "Chorder", "oct up", I18N_KEY("Chance that a chord gets an extra note an octave up.") },
      { "Chorder", "notes", I18N_KEY("How many notes stack into each chord.") },
      { "Chorder", "length", I18N_KEY("How many chords play before the progression loops.") },
      { "Chorder|Arpeggiator|Random Note Generator|Predictive Notes", "follow chords", I18N_KEY("Play inside the song's chords: chord tones on the beat, the scale between.") },
      { "Chorder|Arpeggiator|Random Note Generator|Predictive Notes", "song chords", I18N_KEY("One chord progression for the whole patch, a chord a bar. Every module that follows chords uses it.") },
      { "Predictive Notes|Predictive Rhythm", "phrase", I18N_KEY("Play in phrases of this many bars: each one builds, then fills or lands home before the next.") },
      { "Note Echo", "decay", I18N_KEY("How much quieter each repeat gets.") },
      { "Note Echo", "repeats", I18N_KEY("How many times each note repeats.") },
      { "@fx", "decay", I18N_KEY("How long the effect keeps ringing after the sound stops.") },
      { "@fx", "feedback", I18N_KEY("Sends the output back into the effect for a stronger result.") },
      { "@fx", "depth", I18N_KEY("How strong the movement is.") },
      { "@fx", "spread", I18N_KEY("Difference between left and right, for a wider sound.") },
      { "@fx", "width", I18N_KEY("Stereo width of the effect.") },
      { "Reverb|Convolution Reverb", "size", I18N_KEY("How big the space sounds.") },
      { "Reverb|Shape Resonator", "damping", I18N_KEY("How fast the high end fades in the tail. Higher sounds darker.") },
      { "Reverb", "predelay", I18N_KEY("A short gap before the reverb starts.") },
      { "Delay", "time", I18N_KEY("Time between the repeats.") },
      { "Delay", "feedback", I18N_KEY("How many repeats you hear. Past 100 it builds up on purpose.") },
      { "Delay|Drive", "tone", I18N_KEY("Tilts the sound darker (left) or brighter (right).") },
      { "Delay", "wow", I18N_KEY("Slow pitch drift, like old tape.") },
      { "Delay", "flutter", I18N_KEY("Fast pitch wobble, like old tape.") },
      { "Delay", "saturation", I18N_KEY("Each repeat gets rounder and a little quieter, like hot tape.") },
      { "Delay", "diffusion", I18N_KEY("Smears the repeats into a wash without changing their timing.") },
      { "Delay", "duck", I18N_KEY("Turns the repeats down while you play, so they don't cover the dry sound.") },
      { "Dynamics|Limiter", "threshold", I18N_KEY("Level where the sound starts being turned down.") },
      { "Dynamics", "ratio", I18N_KEY("How strongly sound above the threshold is turned down.") },
      { "Dynamics", "attack", I18N_KEY("How fast it reacts to loud sounds.") },
      { "Dynamics|Limiter", "release", I18N_KEY("How fast it lets go after the sound gets quieter.") },
      { "Dynamics", "makeup", I18N_KEY("Gain added after compression to bring the level back up.") },
      { "Limiter", "in gain", I18N_KEY("Level going into the limiter.") },
      { "Limiter", "out gain", I18N_KEY("Level coming out of the limiter.") },
      { "Drive", "drive", I18N_KEY("How hard the sound is pushed into distortion.") },
      { "Drive|Wavetable Shaper", "bias", I18N_KEY("Makes the distortion lopsided, which adds warmer overtones.") },
      { "Drive", "color", I18N_KEY("0 is warm and soft, 1 is harder and edgier.") },
      { "Saturator", "feedback", I18N_KEY("Loop gain in feedback routing. It colours the sound and never howls.") },
      { "Audio Filter", "freq", I18N_KEY("Cutoff frequency of the filter.") },
      { "Audio Filter|Formant Filter", "q", I18N_KEY("How sharp the filter is. Higher rings more around its frequency.") },
      { "Audio Filter", "gain", I18N_KEY("Boost or cut for the shelf and peak types.") },
      { "Audio Filter", "env", I18N_KEY("Sweeps the cutoff up and down on its own, in octaves.") },
      { "Stereo", "width", I18N_KEY("0 is mono, 1 leaves it as it is, 2 is extra wide.") },
      { "Stereo", "bass mono", I18N_KEY("Below this frequency the sound is made mono, which keeps the bass solid.") },
      { "Pitch Shifter", "pitch", I18N_KEY("Shifts the pitch in semitones.") },
      { "Pitch Shifter", "grain", I18N_KEY("Length of the pieces it shifts. Longer is smoother, shorter is tighter.") },
      { "Chorus|Flanger", "delay", I18N_KEY("Base delay time of the effect.") },
      { "Phaser", "cutoff", I18N_KEY("Where the sweep is centred.") },
      { "Bitcrush", "downsample", I18N_KEY("Lowers the sample rate for a gritty, aliased sound.") },
      { "Bitcrush", "bits", I18N_KEY("Fewer bits sound noisier and harsher.") },
      { "Transient Shaper", "attack", I18N_KEY("Boosts or softens the start of each hit.") },
      { "Transient Shaper", "sustain", I18N_KEY("Boosts or softens the tail of each hit.") },
      { "Stutter", "time", I18N_KEY("Length of the slice that repeats.") },
      { "Stutter", "steps", I18N_KEY("How many times it repeats.") },
      { "Ring Mod", "freq", I18N_KEY("Frequency of the wave the sound is multiplied by. Gives bell-like tones.") },
      { "Tremolo", "depth", I18N_KEY("How far the volume dips.") },
      { "Tremolo", "stereo", I18N_KEY("Offset between left and right. 180 moves the sound from side to side.") },
      { "Wavetable Shaper", "position", I18N_KEY("Picks which shaping curve in the table is used.") },
      { "Wavetable Shaper", "drive", I18N_KEY("How hard the sound is pushed into the curve.") },
      { "Wavetable Shaper", "stereo", I18N_KEY("Left and right read different curves.") },
      { "Wavetable Shaper", "smooth", I18N_KEY("Softens the curve for a darker sound.") },
      { "Resonator Bank", "scatter", I18N_KEY("Moves the resonators away from their even spacing.") },
      { "Resonator Bank", "damp", I18N_KEY("Makes the higher resonators die away faster.") },
      { "Cycle Shaper", "thresh", I18N_KEY("Quieter cycles fade back to the dry sound.") },
      { "Cycle Shaper", "smooth", I18N_KEY("Length of the edges. Only for the square and triangle shapes.") },
      { "Spec Blur", "blur", I18N_KEY("How long each frequency is smeared out, in ms.") },
      { "Spec Blur", "tilt", I18N_KEY("Blurs one end of the spectrum longer than the other.") },
      { "Spec Blur", "diffuse", I18N_KEY("Scrambles the phases for a softer, washier sound.") },
      { "Key-Snap", "snap", I18N_KEY("How strongly pitches are pulled to the scale.") },
      { "Key-Snap", "glide", I18N_KEY("How smoothly pitches slide to their new note.") },
      { "Spectrum Slide", "slide", I18N_KEY("Shifts the whole spectrum up or down.") },
      { "Convolution Reverb", "distance", I18N_KEY("How far away the sound seems.") },
      { "Gain", "gain", I18N_KEY("Turns the sound up or down.") },
      { "Audio In", "trim", I18N_KEY("Level of the incoming sound.") },
      { "Blend Audio", "blend", I18N_KEY("Crossfades from input A to input B.") },
      { "LFO|Random|MIDI CC|Pattern|Note Expression", "low", I18N_KEY("Lowest value the output reaches.") },
      { "LFO|Random|MIDI CC|Pattern|Note Expression", "high", I18N_KEY("Highest value the output reaches.") },
      { "LFO|Random|MSEG", "rate (hz)", I18N_KEY("How fast it runs, in cycles per second.") },
      { "LFO", "phase", I18N_KEY("Shifts where in its cycle the wave is.") },
      { "Random", "smooth", I18N_KEY("Smooths the jumps between one value and the next.") },
      { "@mod", "in (no cable)", I18N_KEY("Value used while nothing is plugged into this input.") },
      { "Range to Range", "in low", I18N_KEY("Input value that maps to out low.") },
      { "Range to Range", "in high", I18N_KEY("Input value that maps to out high.") },
      { "Range to Range", "out low", I18N_KEY("Output value when the input is at in low.") },
      { "Range to Range", "out high", I18N_KEY("Output value when the input is at in high.") },
      { "Math", "gain", I18N_KEY("Multiplies the result.") },
      { "Math", "offset", I18N_KEY("Adds to the result.") },
      { "CV to Pitch|Note to CV", "glide (ms)", I18N_KEY("How long the output takes to slide to a new value, in ms.") },
      };

      // How well one scope token fits: 4 exact module, 3 family, 2 any sound module, 1 every module.
      int TokenScore(const char* tok, size_t len, const std::string& typeName)
      {
         auto is = [&](const char* s) { return std::strlen(s) == len && std::strncmp(tok, s, len) == 0; };
         if (is("*"))
            return 1;
         if (is("@sound"))
            return (In(kSynths, typeName) || In(kEffects, typeName) || In(kNoteModules, typeName) ||
                    In(kSoundUtilities, typeName)) ? 2 : 0;
         if (is("@synth"))
            return In(kSynths, typeName) ? 3 : 0;
         if (is("@fx"))
            return In(kEffects, typeName) ? 3 : 0;
         if (is("@notes"))
            return In(kNoteModules, typeName) ? 3 : 0;
         if (is("@mod"))
            return In(kModulators, typeName) ? 3 : 0;
         return (typeName.size() == len && std::strncmp(tok, typeName.c_str(), len) == 0) ? 4 : 0;
      }

      // Best token score in a '|' list for scopes, or 1/0 for "is `want` one of these labels".
      int ListScore(const char* list, const std::string& typeName)
      {
         int best = 0;
         for (const char* p = list; *p != 0;)
         {
            const char* bar = std::strchr(p, '|');
            const size_t len = bar != nullptr ? (size_t)(bar - p) : std::strlen(p);
            const int s = TokenScore(p, len, typeName);
            best = s > best ? s : best;
            p += len + (bar != nullptr ? 1 : 0);
         }
         return best;
      }

      bool HasLabel(const char* list, const std::string& want)
      {
         for (const char* p = list; *p != 0;)
         {
            const char* bar = std::strchr(p, '|');
            const size_t len = bar != nullptr ? (size_t)(bar - p) : std::strlen(p);
            if (want.size() == len && std::strncmp(p, want.c_str(), len) == 0)
               return true;
            p += len + (bar != nullptr ? 1 : 0);
         }
         return false;
      }
   }

   std::string NormalizeLabel(const char* label)
   {
      if (label == nullptr)
         return std::string();
      const char* s = label;
      const char* e = nullptr;
      if (s[0] == '#' && s[1] == '#')
         s += 2; // "##mix": a hidden caption; the id is the name
      else
         e = std::strstr(s, "##");
      if (e == nullptr)
         e = s + std::strlen(s);
      std::string out;
      bool space = false;
      for (const char* c = s; c < e; ++c)
      {
         const unsigned char ch = (unsigned char)*c;
         if (std::isspace(ch))
         {
            space = !out.empty();
            continue;
         }
         if (space)
            out += ' ';
         space = false;
         out += (char)std::tolower(ch);
      }
      return out;
   }

   const char* Find(const std::string& typeName, const char* label)
   {
      const std::string want = NormalizeLabel(label);
      if (want.empty())
         return nullptr;
      const char* best = nullptr;
      int bestScore = 0;
      for (const Entry& e : kEntries)
      {
         if (!HasLabel(e.labels, want))
            continue;
         const int s = ListScore(e.scope, typeName);
         if (s > bestScore)
         {
            bestScore = s;
            best = e.text;
         }
      }
      return best;
   }

   bool IsKnownModule(const std::string& typeName)
   {
      return In(kSynths, typeName) || In(kEffects, typeName) || In(kNoteModules, typeName) ||
             In(kModulators, typeName) || In(kSoundUtilities, typeName);
   }

   int EntryCount() { return (int)(sizeof(kEntries) / sizeof(kEntries[0])); }
   const char* EntryScope(int i) { return kEntries[i].scope; }
   const char* EntryLabels(int i) { return kEntries[i].labels; }
   const char* EntryText(int i) { return kEntries[i].text; }
}
