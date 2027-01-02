// Node help text tables, shortcuts and help windows (moved verbatim from main.cpp).
#include "app/ui/design/components/FloatingWindow.h"
#include "app/ui/design/components/ListRow.h"
#include "app/ui/design/components/PanelKit.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/components/SectionCard.h"
#include "app/AppShared.h"
#include "app/ui/design/components/FormParts.h"
#include "app/ui/design/UiScope.h"

// The Terminal's own keys (copy, paste, find, tabs, clear): Cmd on macOS, Ctrl+Shift elsewhere,
// so plain Ctrl still reaches the shell (TerminalPanel.cpp HandleKeyboard).
#if defined(__APPLE__)
   #define TERMKEY "Cmd"
#else
   #define TERMKEY "Ctrl+Shift"
#endif

namespace app
{
   // Translates a help-table text. "{mod}" in a key stands for the platform modifier (Cmd / Ctrl).
   const char* HelpT(const char* key)
   {
      const char* t = T(key);
      if (!strstr(t, "{mod}"))
         return t;
      static thread_local std::string ring[8];
      static thread_local int next = 0;
      std::string& b = ring[next++ & 7];
      b = t;
      for (size_t at; (at = b.find("{mod}")) != std::string::npos;)
         b.replace(at, 5, MODKEY);
      return b.c_str();
   }

   // Per-node "Help" popup text, keyed by the exact registered typeName (the
   // same string GraphNode::typeName holds - see REGISTER_NODE / FilterDef::name).
   // This is where usage notes, wiring conventions and gotchas live now, rather
   // than as permanent text drawn on the node body: a node you already know how
   // to use shouldn't have to carry its own manual around forever.
   const char* SpecificNodeHelpText(const std::string& typeName)
   {
      static const std::unordered_map<std::string, const char*> kText = {
         // ---------------- Source / Text ----------------
#if defined(_WIN32)
         { "Image Source", I18N_KEY("Loads a still image. Opens the native file picker and decodes anything Windows Imaging Component can read - PNG, JPEG, TIFF, BMP, GIF, HEIF and the camera RAW formats WIC has a codec for.") },
#elif defined(__linux__)
         { "Image Source", I18N_KEY("Loads a still image. Opens the native file picker and decodes PNG, JPEG, BMP, GIF, TGA and HDR. Platform image codecs vary on Linux, so HEIC and camera RAW are not decoded here - convert them first.") },
#else
         { "Image Source", I18N_KEY("Loads a still image. Opens the native file picker and decodes anything macOS can read - PNG, JPEG, TIFF, HEIC, RAW and more.") },
#endif
         { "Slideshow", I18N_KEY("Plays the supported images in one folder in alphabetical order. Hold and transition time follow the global transport; Native Size keeps source pixels 1:1, Best Fit stretches to fill, and Proportional Fit preserves aspect.") },
         { "VMPC", I18N_KEY("How to use: drop video clips onto the pads (or click an empty pad, or Load... / Folder... for the first 16 clips of a folder), wire the video out into an Output, then click a pad or send notes into the notes input - notes 36 to 51 play pads 1 to 16. A 16-pad video player laid out like the MPC: pad 1 is bottom-left, every tile shows a frame of its clip, its number and mode, and every pad has its own CV pin. A hit follows the pad's mode: one shot plays the clip's window once and a new hit restarts it; gate plays while held and fades out over fade out on release; loop toggles a looping playback. The picture is the most recently hit pad that is still playing; transition (cut, crossfade, dip to black over time) sets how it takes over from what was showing, and when it ends the previous playing pad comes back the same way. With nothing playing the picture goes to black, or holds its last frame when hold frame is on. Click selects a pad (right-click selects without playing); the rows below edit it: sync and rate (Synced latches a hit to the next grid line, a synced loop restarts on every division), start and end (the window, as a percentage of the clip), speed (negative plays backwards), opacity, mode, and fade in / fade out (ms). The filmstrip shows the selected clip with its window; hover it to read the time. The audio out carries the visible clips' own soundtracks when soundtrack is on, each at the weight its picture is shown with. Every param of every pad can be modulated; a cable stays on its own pad when you select another, and an orange dot marks a pad with a modulated param. Clip paths and pad settings are saved with the patch; the clips are re-opened on load. The idea comes from Ricardo Palmieri's Infinite-Turbo fork; this is a fresh implementation.") },
         { "Video", I18N_KEY("Plays a video file. Position follows the transport, so it pauses with everything else. Loop and speed (including reverse) are available. Also outputs the clip's own audio track, if it has one, on the same transport-driven clock as the picture (audioEnabled/volume).") },
         { "Noise", I18N_KEY("Procedural noise: value, fBm, ridged, Voronoi, Worley edges, white, plus gradient Perlin and Simplex (single and fBm) that are identical on every GPU. Domain warping, octaves and colour mapping included.") },
         { "Shape", I18N_KEY("The base 2D vector-primitive node - pick any of its 20 shapes from the dropdown, with fill, stroke, feather and background controls. Each shape also has its own directly-spawnable named node (Circle, Hexagon, Star, ...) that just starts on that shape.") },
         { "Draw", I18N_KEY("Paint straight onto the node preview. Six procedural brushes, eraser, spacing and jitter. Patch an image in to paint over it. Record, then draw - replaying redraws the stroke in time, and the canvas size follows the input when one is patched in. The painting and the recording are part of the patch, so undo and save keep them.") },
         { "Formula", I18N_KEY("A live GLSL shader. Pick a preset or press 'Edit GLSL...' to write your own; four knobs (uA-uD) are exposed for modulation.") },
         { "Shadertoy", I18N_KEY("Runs a shader pasted from shadertoy.com as it is: mainImage, buffers A-D and the Common tab. ch0-ch3 are the iChannel0-3 image pins; an unwired channel reads its buffer. A 'uniform float name; // lo..hi' line becomes a modulatable knob.") },
         { "Field Modifier", I18N_KEY("Runs a per-vertex Field kernel over geometry, modifying P, N, uv, Cd and custom attributes with rate-inferred execution. It also runs over point clouds (compiled to GLSL when the input has GPU points), where life is available as an attribute; the point presets include Limit to Box and Project onto Shape. Boxes opens it in the Field Patcher.") },
         { "Sketch 3D", I18N_KEY("Builds 3D geometry from a JavaScript sketch you write: draw(t) calls box, sphere, cylinder, cone, torus, tube and beginShape/vertex/endShape, moved with translate, rotate and scale (push/pop to nest). param(\"name\", default, lo, hi) makes a modulatable knob. Patch it into Render 3D or any geometry operator. A mistake shows its line number and the last working mesh stays. No file or network access.") },
         { "Field Primitive", I18N_KEY("Generates procedural 3D point geometry from scratch using a per-element Field kernel (Circle, Spiral, Grid Lattice, Fibonacci Sphere, Helix, Torus Knot). value turns it into a value source: no mesh, publish is its output. Boxes opens it in the Field Patcher.") },
         { "Field Effect", I18N_KEY("Runs a Field kernel once per audio sample, on the audio thread - write your own sample-domain audio effect. `in` is the audio input pin, `state` declares per-voice memory, `param` exposes a modulatable knob. `reduce.rms(in, loHz, hiHz)` publishes a band-limited RMS meter reading once per block.") },
         { "Spectral Field", I18N_KEY("Runs a Field kernel once per frequency bin: audio in, STFT, your kernel, inverse STFT, audio out. Read `bin`, `bins`, `binhz`, `hop`, `sr`; write `mag`, `phase` or `freq`. `mag.at(k)` reads another bin, `state` keeps per-bin memory, `input bin audio B` adds a second spectrum for cross-synthesis. Size trades time for frequency detail; latency is one Size.") },
         { "Field Graph", I18N_KEY("Runs a Field kernel once, at edit time, to build part of the graph itself - emit(\"Type Name\", k0, k1, ...) spawns a node and hands back a handle, connect()/set()/place() wire it up, set its params and position it. Press Regenerate to re-run: it diffs against what it built last time (by emit-site identity) instead of deleting and respawning, so hand-edits to params on the spawned nodes survive an unrelated Regenerate.") },
         { "Texture", I18N_KEY("Blender-standard procedural textures: Voronoi, Brick, Magic, Wave and Musgrave, each with its own parameter block.") },
         { "Ramp", I18N_KEY("Generates a gradient from scratch (no input) between up to 8 user-set colour stops, at a chosen angle, scale and offset. Gamma and dither smooth out visible banding.") },
         { "Text", I18N_KEY("Renders text using any font installed on the system, with size, colour, tracking, alignment and position.") },

         // ---------------- Effects (built-in, non-filter-table) ----------------
         { "Curves", I18N_KEY("Shadow / midtone / highlight lift plus an S-curve control, per RGB channel or all together. Drag points on the curve to bend it, click empty curve to add a point, right-click a point to remove it.") },

         // ---------------- Color ----------------
         { "Color Ramp", I18N_KEY("Recolors any 0-1 grayscale input through user-authored stops, up to 32 of them, with linear, constant, Oklab or OKLCh interpolation (the Oklab modes mix perceptually, so blue-to-yellow stays bright instead of going grey; OKLCh also keeps saturation by travelling around the hue wheel). Unlike Gradient Map, it has no shape of its own - the shape comes from upstream.") },
         { "Predictive Coloring", I18N_KEY("Learns what 'graded' footage looks like for you and grades incoming frames toward it. Press Learn on already-graded footage to build a target profile (or leave self normalize on to auto-level/contrast without one); mix blends the grade in. Wander makes the grade gently drift among looks the profile has actually seen instead of solving to the exact same answer every frame - 0 is the old fixed behavior, higher wanders more, scaled down automatically for a thin or low-confidence profile.") },

         // ---------------- Compositing ----------------
         { "Blend", I18N_KEY("Two inputs and 32 blend modes - the full Normal / Multiply / Screen / Overlay / Hue / Saturation / Colour / Luminosity set, plus Erase.") },
         { "Layer Stack", I18N_KEY("Four inputs stacked bottom-up: A is the base, D sits on top. Each layer has its own blend mode and opacity, and dragging a layer header reorders the whole layer.") },
         { "Scene 2D", I18N_KEY("The 2D View's document: node outputs, fills and groups stacked into one picture at the document's size. Right-click any node with a picture and choose Add to 2D View, then lay it out in the 2D View panel (Shift+2): V moves, C crops, H pans, Z zooms, B paints on a paint layer (pen pressure works), M, L and W select pixels; drag a handle to scale (Shift for free), drag outside a corner to rotate. Each layer has a blend mode, opacity, fill, lock, colour label, an optional node or painted pixel mask and clip to the layer below; a paint layer can be turned into a Draw node from its menu; groups pass through or isolate. P draws pen paths, U live shapes (rectangle, ellipse, polygon, star, line) with fill, stroke, dash and booleans, A edits points, T types point or box text; vector and text layers stay editable after reopen, take a vector mask, and turn into a Sketch or Text node from their menu. Drop an SVG on the 2D View to make it a vector layer. A layer only points at its node, so the node keeps animating and is never changed; a deleted node leaves its layer as source missing. F12 renders a picture and {mod}+F12 the animation, through an Output node.") },
         { "Switcher", I18N_KEY("Cycles between its connected inputs every N beats or seconds, with an optional crossfade. Can be pinned to one input with 'manual'.") },
         { "Fit", I18N_KEY("Resamples an input to a chosen resolution. Fit letterboxes, Fill crops, Stretch ignores aspect, Native passes through. Offset X/Y slides the result in output pixels (+ right, + up). Use it to make differently-sized sources composite predictably.") },
         { "Comment", I18N_KEY("A free-floating note on the canvas - has no image input or output, just text. Double-click to edit.") },
         { "Group", I18N_KEY("Created with {mod}+G on a selection, not spawned from the palette. Sizes itself automatically to fit its members - drag a node in to grow the box, drag one out to shrink it. Drag anywhere inside the box to move the whole group; right-click > Ungroup (or {mod}+U, {mod}+Shift+G) dissolves it, leaving members in place (or ungroup one member from its own context menu).") },
         { "Null", I18N_KEY("A pass-through node: its output is exactly its input, unchanged. Useful as a stable junction point to branch a cable to several destinations, or as a placeholder while rewiring.") },
         { "Viewport", I18N_KEY("Shows its input at actual pixel size in its own resizable window, separate from the small node preview - useful for judging detail without zooming the whole canvas.") },

         // ---------------- Modulators ----------------
         { "LFO", I18N_KEY("Sine, triangle, saw up/down, square and seeded sample-and-hold. Rate as a synced division, free beats or Hz; phase from the transport, free-running, or restarted by the trig input; plus phase and an output range.") },
         { "Random", I18N_KEY("A new random value every step, with adjustable smoothing between steps. The rate is synced to a note division, free beats or Hz. Seeded and deterministic, so rewinding replays the same sequence.") },
         { "Field Modulator", I18N_KEY("A modulator written in Field code: publish is its value, 0..1. Patch it in the Field Patcher, or start from Slow LFO, Triangle LFO, Pulse train or Skipping beat.") },
         { "Pattern", I18N_KEY("A 16-step sequencer: drag the bar grid (paint across bars by dragging horizontally), choose how many steps to use or fit them to the transport's time signature, and it loops through them one step every N beats. Optional glide between steps and a bipolar display mode.") },
         { "Math", I18N_KEY("Combines two modulators - add, subtract, multiply, divide, min, max, average, difference - with gain and offset. Unpatched inputs fall back to a constant, shown as an editable slider; a patched input just shows as 'patched'.") },
         { "Compare", I18N_KEY("Outputs 1 when the comparison holds, 0 otherwise - >, >=, <, <=, ==, != between two modulators, with a tolerance for the equality checks.") },
         { "Range to Range", I18N_KEY("Remaps one modulator's input range onto a different output range - patch in a 0..1 LFO and remap it to -2..2, for example.") },
         { "Smoothing", I18N_KEY("Smooths another modulator to damp jittery or steppy sources like Random or Pattern. Amount is a moving average whose response is the same at any frame rate (older patches keep the per-frame version); Time uses a time constant in seconds; Spring follows the input like a mass on a spring, with frequency and damping, and can overshoot.") },
         { "Envelope", I18N_KEY("Applies an ADSR contour to an incoming modulator instead of generating its own trigger: rising above threshold starts attack/decay/sustain, falling back below it starts release. Patch an LFO in and its swing gets shaped by the ADSR, retriggering once per LFO cycle. Output 'ADSR' is the envelope itself, 0 at rest up to 1 at the peak, with stage times exact at any frame rate. Output 'centred' (what older patches load with) collapses toward 0.5 as the level falls, so at level 0 the input has no say and at level 1 it passes through. Hold keeps the peak before decay; each curve bends its stage (positive falls fast first, like an analog envelope). With 'per voice' on and the ADSR output cabled straight into an Analog or Wavetable knob, every note runs its own envelope, gated by its own note-on and note-off.") },
         { "Mod Curve", I18N_KEY("Remaps a modulator through a draggable transfer curve - click empty space to add a point, drag to move it, right-click to remove it (or right-click empty space to reset to a straight line). The gridline marks 0.5, where a bipolar binding's 'no modulation' point lives, and the moving dot shows where the input currently sits on the curve. mix blends between the raw input and the curved output, so 0 is a true bypass.") },
         { "MSEG", I18N_KEY("A shape you draw, played over time. Click empty space to add a point, drag to move it, right-click to remove it; the small ring on a Bend segment bends it. time sets how one pass is counted (beats, a synced division, Hz, seconds or frames), speed scales it, and play repeats, plays once or ping-pongs; free run ignores the transport. The Curve Editor (Shift+E) edits the same points with pens, snap and quantise. With nothing patched to trig it follows the transport. A trig cable starts the shape on each rising edge: loop off plays it once and holds the last value; loop on repeats the part between loop start and loop end while trig stays high and plays on to the end when it drops. Loop start = loop end is a sustain point.") },
         { "Voice Spread", I18N_KEY("A different value for each note of a chord. Cable it into an Analog or Wavetable knob (cutoff, pan, detune, ...) and every note gets its own setting between low and high, by its place among the keys held when it started: linear spaces them evenly, golden ratio scatters them so each new note lands in the biggest gap, primes spaces them unevenly, alternate goes out from the middle, one side then the other. After count notes the pattern repeats. Into anything that is not a synth knob it gives the first note's value.") },
         { "Note Expression", I18N_KEY("Each note's own MPE pressure or slide. Turn on mpe on MIDI Notes, then cable this into an Analog or Wavetable knob (cutoff, volume, wavetable position, ...): every voice follows the pressure or slide (CC74) of the finger playing it, between low and high, smoothed over 5 ms so it never zippers. Into anything that is not a synth knob it follows the channel moved last.") },
         { "Drift", I18N_KEY("Learns where you leave each knob and how fast you move it, then keeps the knob going after you let go, settles it into your usual places and wanders between them at your pace. Speed scales the learned pace, Stray widens or narrows the wandering, Momentum is how long a release carries on, Link lets your live hand activity stir it: quiet knobs wake up while you play and settle when you stop. Shift-drag a driven knob to take over; the dot on the knob shows how much history backs it and the faint marks show where it is likely to go next. Freeze stores the learned profile in the patch.") },
         { "Moves", I18N_KEY("Your predictive macro faders: extracts the principal axes of your multi-knob gestures using PCA on deltas, letting a few macro faders drive many coupled parameters together in your style.") },
         { "Predictive Modulator", I18N_KEY("Wire a modulator in and press Learn: it passes the signal through while it listens, fits a small dynamical model (Dynamic Mode Decomposition) of its shape, then on Stop free-runs that model on its own - decoupled from the live cable - instead of replaying the exact recording. Rank sets how many delayed copies of the signal the fit is built from (2, 3, 4 or 8); the readout shows the fit's spectral radius, how close the learned pattern sits to the edge of instability.") },
         { "CV to Pitch", I18N_KEY("Quantizes a modulator to semitone steps over range low..high, shown as a large +/-N st readout. Still outputs 0..1 like any modulator - it just restricts where in 0..1 the value can land, so the span maps onto whole semitones. Scale/root snap to scale degrees instead of every semitone (chromatic = off); glide adds portamento between steps, passing through unquantized values in transit on purpose.") },
         { "Macro Knob", I18N_KEY("A single named slider (0-1, with a response curve and invert) meant to be patched out to several other sliders at once - one control that fans out to many parameters.") },
         { "Macro XY", I18N_KEY("A 2D pad exposing X and Y as two separate modulator outputs from one drag. The pad's path can be recorded, looped and replayed in time, like Resynthesize's orb.") },
         { "Path", I18N_KEY("Outputs a moving 3D point (X/Y/Z, each patchable separately) travelling around a built-in shape (circle, helix, spiral, lissajous, etc.) at a beat-synced speed, or along the points of a patched-in geometry/curve source instead.") },
         { "Screen Point", I18N_KEY("Where a point of a 3D object lands in the picture: x and y for Text's pos x and pos y, and visible for its opacity, so a label stays on a part as the camera or the part moves. Patch the object (or the model) into object and the Render 3D or 3D View into render. Offsets run along the object's own axes from its middle.") },
         { "Geometry Table", I18N_KEY("Samples up to 16 points off a patched geometry source and outputs each as its own X/Y/Z modulator, plus a centroid (cx/cy/cz) and spread aggregate that stay meaningful however the row count or point set changes. Vertex mode reads native vertices (or a point cloud's points, which always wins over its own billboard mesh); Scatter reads an area-weighted random sample instead; Contour walks the mesh's boundary/slice outline (or a patched curve) in order. Sort turns the table into something specific - by axis for a ramp bank, by angle for a phase-ordered ring, by distance from the centre. offset scrubs a read head across the sampled set without re-sampling, so it's the one control worth binding to an LFO. Fixed space maps world units through `extent` (how far the object may travel, not how big it is); Bounds self-scales to the sampled set's own bounding box, which means a rigid translation of the source produces no change - that's by design, not a bug.") },
         { "Constant", I18N_KEY("Outputs one fixed number - the simplest possible modulator, useful for feeding a Math input or a modulation slot that expects a cable rather than manual control.") },
         { "Null Modulator", I18N_KEY("Pass-through modulation node that accepts an incoming modulator and forwards it to its output. Useful for monitoring, signal routing, or placeholders.") },
         { "Palette", I18N_KEY("Samples colours from a reference image, loaded here or patched in - a patched cable overrides the loaded file, but the file is kept so unplugging falls back to it. Drag its 'out' onto the square dot beside any colour swatch to bind it - each new cable takes the next swatch, and clicking a bound swatch steps it. Its image output is a gradient of the palette.") },
         { "Audio File", I18N_KEY("Loads an audio file for playback and Audio Analyze to read. Keeps analysing even while muted - the 'audible' checkbox only controls monitoring.") },
         { "Hand Track", I18N_KEY("Tracks one hand from an image or camera wire and turns it into modulators: palm and fingertip position, pinch, open, roll and size, plus six gestures (fist, point, peace, thumbs up, ok, rock) that read 1 while you make them. A small preview shows what is tracked. Needs the Tracking pack (Settings > Extensions).") },
         { "Face Track", I18N_KEY("Tracks one face from an image or camera wire: head position, turn, nod and tilt, each eye open or closed, brows, mouth open, smile, and where the eyes look. A small preview shows what is tracked. Needs the Tracking pack (Settings > Extensions).") },
         { "Pose Track", I18N_KEY("Tracks one person's body from an image or camera wire: head, both wrists, how high each arm is raised, how far apart the wrists are, lean and distance. Keep the upper body in view. A small preview shows what is tracked. Needs the Tracking pack (Settings > Extensions).") },
         { "Image Analyze", I18N_KEY("Turns an image or video into control values and modulation channels. Supports UV point probes, ROI boxes, 22 math/color operations, custom algebraic formulas, and multiple modulation output taps.") },
          { "Audio Analyze", I18N_KEY("Extracts level, band and onset values from audio for modulation - patch any audio source into it (Audio In, Audio File, a Filter, a Mixer, an Oscillator) and every output can drive any slider in the graph. With nothing patched in it falls back to its own Start listening button, a live tap on the system's default input device. It passes its input straight through, so it can sit inline in a chain as well as hang off one as a tap. Outputs: level, low/mid/high, onset, and b1-b8, eight raw frequency bands running low to high.") },
         { "Plugin", I18N_KEY("Hosts a third-party Audio Unit effect. Drag one in from the Plugins panel (Rescan there indexes what is installed; the list is cached, so launching never rescans), or drop a .component bundle from Finder. \"open\" shows the plugin's own editor in a separate window. The sliders on the body are plugin parameters you chose to expose: turn \"configure\" on and touch a control in the plugin's own window and it appears here as a mapped row - or pick one from the dropdown, since not every plugin's editor tells the host what was touched. Each mapped row is a real param with its own modulation pin, so a Ramp or Envelope can drive it. Right-click a row to unmap it. With nothing loaded, or bypassed, audio passes through unchanged. A plugin with a sidechain input (most compressors and gates) gets a \"sidechain\" pin: patch the key signal there, and switch the plugin itself to its external sidechain.") },
         { "Oscillator", I18N_KEY("A synth oscillator with four classic waveforms (sine, triangle, saw, square), interactive amp envelope, unison, filter, hard sync, and fine/coarse tuning. With no note cable connected, it free-runs at a set frequency; connect a note cable and it becomes polyphonic and envelope-gated.") },
         { "Wavetable", I18N_KEY("Two independent wavetable engines with unison, filter, and pitch/filter/amp envelopes, mixed by an A/B control. With no note cable connected, it free-runs at a set frequency; connect a note cable and it becomes polyphonic and envelope-gated.") },
         { "Analog", I18N_KEY("A classic polyphonic virtual-analog synth voice with two analog-style oscillators (osc1 unison stack, osc2 tuning/detune/sync, sub osc one octave down, white noise, pre-filter drive stage, nonlinear ZDF filter (Moog ladder, MS-20, diode ladder or SVF), and amplitude ADSR across up to 8 voices). Detune reads as the stack's true total width in cents, distributed unevenly across the stack the way separately mistuned circuits sit. Spread is stereo width: it splits the stack across two independent drive/filter chains and places each voice card in the image, so the sides carry different oscillators rather than one panned copy.") },
         { "Partials", I18N_KEY("Playable resynthesis: a loaded sample is analysed once into tracked partials plus the noise they leave behind, then every note plays it back additively at the note's pitch. Transposing keeps the sample's formants where they were, so a voice an octave up still sounds like the same voice; formant moves them on purpose. partials thins the stack from the top, morph crossfades partial by partial into a second sample, speed walks through the sample faster or slower without changing pitch, noise sets the residual, and loop repeats the sample while the note is held. 8 voices, note-driven; analysis runs on a background thread.") },
         { "String", I18N_KEY("Physically modelled string: every note is a waveguide string tuned exactly to its pitch, on a shared wooden body. exciter plucks it, bows it (the bow keeps it sounding while the note is held) or strikes it with a felt hammer that gets brighter the harder you hit. position is where along the string it is excited, measured from the bridge (a quarter of the way in silences every 4th harmonic, as on a real string). tone sets how bright it stays as it rings, decay how long the note rings while held, stiffness stretches the upper partials sharp like a piano or a metal string, body blends from the bare string into the body's resonances (body type picks whose: a small box, or a guitar, harp, violin or cello body measured from recordings), and release is how fast the damper stops it after note-off. hardness is the pick (soft and dull to hard and bright); pressure is how hard the bow presses (light slips and sounds airy, heavy sticks and grits) and noise adds rosin noise to the bow. 8 voices, note-driven.") },
         { "Wind", I18N_KEY("Physically modelled wind instrument: every note is a bore blown by a clarinet reed, a sax reed on a conical bore, a flute's air jet or brass lips. breath is how hard you blow (soft and dark up to loud and bright; blow too softly and a reed will not speak), tone is how bright the bell lets it be, noise is the air in the breath, vibrato a 5.5 Hz swell in the breath, and attack and release how fast the breath comes and goes. 8 voices, note-driven.") },
         { "Membrane", I18N_KEY("Physically modelled percussive membrane and tuned steel shell: tom (exact Bessel drumhead modes), timpani (air-loaded kettle drum), tabla (syahi-loaded harmonic drum), handpan (1:2:3 hammered tonefield with Gu cavity shimmer) and bayan (pitch-bending bass drum). position moves the strike from center to rim using true radial mode shapes, tension bends the pitch up on hard strikes before relaxing, tone sets mallet or hand hardness, decay sets ring time, damp darkens upper modes faster, and body blends the coupled kettle or shell cavity. 8 voices, note-driven.") },
         { "Piano", I18N_KEY("Physically modelled piano. model picks a grand, a Rhodes or a Wurlitzer. On the electrics the hammer hits a steel tine or reed and the pickup makes the sound: play harder and it barks, pickup moves the bar closer, fork mistunes the tone bar (beating for sustain), bell is the short metallic overtones of the attack, speaker blends from the direct out into the amp, and tremolo is the Wurlitzer's vibrato or a Suitcase's stereo pan. On the grand, every note is a felt hammer striking one to three unison strings that stretch their upper partials sharp, as a real piano's do, on a soundboard. The harder you play the shorter the hammer touches the string and the brighter it gets. hardness is the felt (soft and round to hard and bright), tone how fast the upper partials die against the fundamental, decay how long a held note sings, detune how far apart the unison strings are (the slow beating and the two-stage decay of a real piano), stiffness how far the partials stretch (0 is perfectly harmonic), body blends from the bare strings into the soundboard, and release is how fast the dampers stop a note after note-off; the top octave and a half has no dampers and rings on. 16 voices, note-driven.") },
         { "FM", I18N_KEY("A 4-operator FM synth: four sine operators wired by one of 11 algorithms, from a 4>3>2>1 stack to four carriers side by side. Each operator follows the note at a ratio, or sits at a fixed frequency, and has its own level and ADSR; a carrier's level is how loud it is, a modulator's is how far it bends what it feeds. Feedback lets operator 4 modulate itself, from a brighter sine to a buzz. 8 voices, note-driven, rendered at 8x so high notes stay clean.") },
         { "Equation Synth", I18N_KEY("A synth defined by a live formula (y = f(x, a, b, c, d, t)) instead of a fixed waveform - knobs a-d feed the equation directly, so turning them reshapes the waveform itself rather than modulating a preset one.") },
         { "Sampler", I18N_KEY("A sample player: load a file (or drag one in from the Samples search panel), or record from the audio input pin. Click the waveform to audition from that point, or use the audition button - both preview this node on its own dedicated voice, independent of the transport and any note cable, and never cut off or get cut off by an incoming note. Drag the waveform's two edge handles to set the loop range (start/end). pitch/finetune are coarse/fine tuning, speed is a -2..2 varispeed control (negative plays backward), volume is the output level. loop/rev/p-p control what happens at the range edges: loop wraps or bounces (ping-pong) instead of stopping, reverse flips the base direction. fade in / fade out are lengths in ms applied at the start and end of every pass through the range (each loop lap, ping-pong leg or one-shot), so a loop dips at its seam instead of clicking; 3 ms each by default, 0 for a hard edge. Patches saved with the old loop xfade load with the defaults. With no note cable connected, it free-runs on the transport - starts the moment you hit space, stops when you stop it; connect a note cable and it becomes polyphonic instead, each note played back at the pitch offset from middle C. Spacebar always silences every voice this node is making.") },
         { "Generate Samples", I18N_KEY("Makes a sample instead of loading one. Pick a music style (deep house, dub techno, lofi beats and 31 more), a seed and a length of 1, 2, 4 or 8 bars, and press generate: a private patch built from that style - drums, bass, chords, a motif, each through its own synths and effects - renders a seamless loop on a background thread while the canvas keeps running. part picks the whole mix (all) or one layer of it from the same seed: synths (bass and the motif line), pads (the chords held on a slow-swelling voice), plucks (the chords arpeggiated on a short plucked voice), percussion (clap, toms, bell) or drums (kick, snare, hats). variation is how far each node strays from its defaults; the dice picks a new seed. follow transport makes the loop at the patch tempo, key and scale, card's own at the style's. The status line names what was made, its tempo, key and scale. Every loop comes out at -14 LUFS under a -1 dB true-peak ceiling; a seed that renders silent or broken is redrawn up to three times before the node says so. Changing a setting marks the sample stale until you generate again. The patch saves the recipe, not the audio, and renders it again when reopened; keep as file writes the loop to a wav, and from then on it is saved as that file. Playback is the sample player's: drag the waveform edges for start and end, pitch, gain and loop below it, and connect notes to play it from a keyboard.") },
         { "Slicer", I18N_KEY("Chops a sample into slices and maps them chromatically to the keyboard from MIDI note 36 upward - note 36 plays slice 1, 37 plays slice 2, and so on. A note past the last slice is silent; it does not wrap round to slice 1. Load a file (or drag one in from the Samples panel), or record from the audio input pin. slice by picks where the boundaries come from: onsets runs transient detection over the sample on a background thread, grid divides it arithmetically at the *global transport tempo* (there is no per-node bpm - change the tempo and the grid follows). sensitivity is the detection threshold and is the only control that re-runs the analysis; onsets just caps the result to the strongest N, and division/slice by recompute boundaries instantly. Click a slice band in the waveform to audition it, and in onsets mode drag any marker to move a boundary by hand - hand-edited markers are saved with the patch. Two separate controls decide how long a slice lasts: crossthrough sets whether playback may run PAST the slice's own next onset (off by default - each slice stops where the next begins), while decay shapes only the amplitude envelope, reading 'hold' at the top of its throw where the slice stays at full level. So: crossthrough off + hold is the classic tight chop; crossthrough off + a decay ends at whichever comes first; crossthrough on + hold plays through the rest of the sample; crossthrough on + a decay is a one-shot with a tail over the rest of the break. attack extends each slice's own fade-in from instant up to half a second.") },
         { "Molder", I18N_KEY("Analysis/genome resynthesis: decomposes a loaded or recorded sample into tracked harmonic partials plus a real residual waveform, then Roll mutates a parameter genome and re-renders a new sample from it - each roll walks further from the last, not from the original. Iterate feeds the last render back in as the new source and re-analyses it (progressively eating the sound); Reset returns fully to the originally loaded/recorded sample - generation 0 and the six shaping knobs (tone/air/snap/stretch/time/pitch) back to neutral, and the analysis itself restored, undoing any Iterate. chaos sets how far the next roll jumps; pitch offsets on top of the genome's own pitch walk; tone balances partials against residual; air/snap are the residual's steady-hiss and transient-attack levels; stretch scales inharmonicity together with harmonic spacing; time warps the attack/decay timing without changing the sample's length. This is a sound designer, not a playable instrument - it takes no note input, only a single self-triggered voice with start/end range, loop, reverse and ping-pong, the same transport as Sample Player. Analysis and rendering both run on a background thread, so rolling never stalls the UI. seed/gen/f0/harm in the readout are the exact genome (seed + generation count) and the analysed pitch - two integers are enough to reproduce any rolled sound exactly on reload.") },
         { "Grain Molder", I18N_KEY("Slices audio into overlapping grains, calculates per-grain metrics (Level, Brightness, Random), and rearranges them based on a continuous blend between original temporal position and metric rank. At amount 0 it is the clean identity passthrough; at 1 it is fully sorted into a swell or brightness contour. Rendering runs asynchronously on a worker thread.") },
         { "Drum Sequencer", I18N_KEY("An 8-lane, up-to-32-step drum machine: 8 lane cards (waveform + transient/decay/pitch/fine tune/volume/pan) above an 8-lane step grid that shows 16 steps at a time (the small 1-16 | 17-32 pill at the right of the line under it switches pages once steps goes past 16 - greyed out until then; a dot marks the page the playhead is on). Click a card's waveform to load its sample (a drag from the Samples panel or an OS file drop also work), or drag its edge handles to trim the playback range; x clears it, and the choke button cycles its choke group (0 = none - two lanes sharing a group cut each other off, the closed/open hi-hat case). In the grid, R randomises that lane's fill, M/S mute or solo it. Click a step to toggle it, drag vertically on a lit step to set its velocity, drag horizontally to paint a run of steps on/off. Between the lane cards and the grid, the groove picker holds a built-in library of 141 grooves in 10 categories: pick a category (jumps to its first groove) or a groove (the list is grouped and has a filter box), step through with < and >, and switch the groove's A verse / B bridge / C chorus part with the small A B C pill at the end of the row; picking replaces the pattern, rate, swing and step count in one undo step and fills any empty lane from the bundled kit (a lane you loaded yourself is never touched). The bottom rows are pattern-wide: rate/steps/swing/output, then four offsets (transient/decay/pitch/pan) composed on top of every lane's own value. Plays the moment it's patched, phase-locked to the transport - there's no note input, just its own Transport-derived sequence. run stops this node's own step firing without touching the transport; randomise seeds a musical kick/snare/hat starting pattern. A .mid file can become the pattern: drop it on the node, or keep .mid files in the My grooves folder (the last category in the groove picker, whose last row opens the folder). Its first two bars are placed on a 1/16 grid as 16 or 32 steps - General MIDI drum notes go to the matching lanes, and a melodic file gives its 8 lowest pitches to lanes 1-8 - at rate 1/16 with no swing, and the pattern takes the file's name. Each step also has a chance (how often it plays), a nudge (early or late, up to half a step) and a condition: Fill / !Fill follow the Drum panel's FILL button, 1st / !1st the first time round, and A:B plays on loop A of every B. Each lane can have its own length (polymeter), play its sample reversed, and run through a low-pass or high-pass filter with cutoff and resonance; these sit in the Drum panel (Shift+J).") },
         { "MPC", I18N_KEY("How to use: wire the out into Audio Out, drop audio files onto the pads (or click an empty pad, or Load... / Folder... for the first 16 files of a folder), then click a pad or send notes into the notes input - notes 36 to 51 play pads 1 to 16. A 16-pad sample player: pad 1 is bottom-left like a hardware MPC, every pad is a square tile showing its waveform, number and mode, and each pad has its own CV pin, so a MIDI CC / Note modulator or any gate can play it. Every pad is its own voice, so pads play together, and a click plays at once. A hit follows the pad's mode: one shot plays the whole sample and a new hit restarts it; gate plays while held (mouse down, CV high or note held) and stops on release; loop toggles a looping playback on each hit. Click selects a pad (right-click selects without playing); the rows below the pads edit the selected pad: sync and rate, fine tune (cents), pitch (semitones), speed (negative plays backwards), volume, pan, mode, and fade in / fade out (ms, at the start and end of every pass), defined as on the Sample Player. sync is per pad: Free (the default) plays a hit at once; Synced latches the hit and fires it on the next grid line of the transport at the chosen rate (1/4, 1/8, 1 bar ... the same divisions as every other node), sample-accurately; a hit on the line itself fires on it, with the transport stopped it fires at once, and in gate mode letting go before the line cancels the hit. In loop mode a synced pad re-triggers the sample on every division while it is on (one pass per division: a longer sample is cut at the line, a shorter one leaves a gap), and with the transport stopped it plays as a plain loop. The rate control is greyed while a pad is Free. Every param of every pad can be modulated at any time: a cable stays bound to its own pad when you select another pad, and an orange dot on a tile shows that pad has a modulated param. A tile shows the mode and, when synced, the rate. The node's audio out is the mix of all pads. Loaded sample paths and pad settings are saved with the patch; the audio is re-read on load.") },
         { "Looper", I18N_KEY("How to use: wire the sound to loop into the input and the out to Audio Out, press Rec (with the transport playing and sync on it waits for the next bar; pressed up to 200 ms late, the take still starts on the line just passed), and the take ends by itself after the take length, then loops; Play stops and restarts it, Dub layers what comes in over it, Clear empties it. The waveform shows the loop with a playhead and the beat grid, and the line under the title says what the looper is doing. Each button has a CV pin, so a footswitch or MIDI note can drive them (a rising edge presses). take sets the length: a musical division (1 bar by default), or free, where the next Rec press ends it. Pressing Dub while recording ends the take and goes straight into overdub. Undo steps back one layer at a time (the last take, overdub or Clear, up to 8 steps) and the loop keeps playing; pressed during an overdub it throws that layer away. Playback has the Sample Player's controls: finetune (cents), pitch (semitones), speed (negative plays backwards), volume, and fade in / fade out (ms) at the start and end of every pass. At exactly 1.00x the loop stays on the grid; at any other rate it plays in length / rate and DRIFTS against the transport, and Dub is paused while it does (layers are only written at the rate they were recorded). thru monitors the live input. Each take is always shifted by the audio interface's measured round-trip latency, so a loop played in time sits on the grid. The loop (up to 60 s) is saved as a WAV in your Recordings folder and comes back, stopped, when the patch is opened.") },
         { "Audio In",I18N_KEY("Captures the default input device (mic or line-in) as a live audio source for the effects graph - patch it into a Filter, Delay, Mixer or straight to Audio Out. Trim is a plain gain stage; the mic tap starts the first time this node cooks and macOS will prompt for microphone permission then, so it stays idle until it's actually in a patch. The capture runs on its own engine bound to the system default input, independently of whichever output device is selected, and the header line says why it isn't live when it isn't.") },
         { "Audio Filter", I18N_KEY("One filter, one of 17 types (LP/HP at 12/24/36 dB, BP, notch, shelves, peak, all-pass, comb, and ladder, MS-20 and diode models that sing at the top of Q). Drag the handle on the response curve to set frequency and gain, Shift-drag to set Q - the picture is the control.") },
         { "Audio Color Ramp", I18N_KEY("Splits incoming audio into up to 8 frequency bands - drag the dividers right on the spectrum display to resize them - and assigns each one a colour, VIBGYOR by default from low to high. With no image patched in it outputs the resulting gradient standalone; patch one into its optional image input and it grades that image by luminance through the same audio-reactive palette instead.") },
         { "EQ", I18N_KEY("Five fixed bands (low shelf, three peaks, high shelf by default), each switchable to any of low shelf/peak/high shelf/hp 12/lp 12 and independently on or off. Drag a band's dot on the curve to set its frequency and gain, Shift-drag to set Q, double-click the dot to bypass that band - the knob row below always follows whichever band you last touched.") },
         { "Dynamics", I18N_KEY("A compressor: style, threshold, ratio, attack, release, makeup, a peak/RMS detector switch, and a sidechain switch that feeds the detector from the second input pin instead of the main signal. Style picks the character: clean (exact, a 6 dB knee), bus (VCA glue: the release waits until the attack lets go, a 10 dB knee), opto (a light cell: slow to catch small peaks, a fast then slow release, an 18 dB knee) or FET (the detector hears the output, so it grabs fast, a 2 dB knee). Warm adds transformers either side and rolls the top off as the gain comes down. The graph shows the static transfer curve - input dB in, output dB out.") },
         { "Limiter", I18N_KEY("A brickwall limiter: nothing passes above threshold. In gain drives the signal into it, release sets how fast it lets go, out gain sets the final level, and the meter shows the gain reduction. Always fully wet.") },
         { "Delay", I18N_KEY("A fractional delay line: time (tempo-synced by default, or free ms with 'sync to tempo' off), tone (bipolar tilt on the repeats), feedback (past 100% on purpose for self-oscillation - the output is soft-clipped, not the feedback itself), pan, duck (sidechains the wet signal off the dry input) and a bounce switch that cross-feeds left/right instead of repeating in place. The tape switch puts a tape machine in the loop: wow (slow pitch drift), flutter (fast wobble), saturation (the repeats round off and lose a little level each pass, like a hot tape) and diffusion (the repeats smear into a wash without changing their timing), with the band-limit filters it always had.") },
         { "Reverb", I18N_KEY("An 8-line feedback delay network: size (room size), decay (RT60 in seconds), damping (darkens and speeds up the tail), predelay (gap before the reverb starts), width (stereo spread, full at 1 down to mono at 0) and mix. Algorithmic only - no convolution engine.") },
         { "Drive", I18N_KEY("A tanh saturator: drive (0-40dB into the shaper), bias (asymmetry - the difference between fuzzy and warm), tone (bipolar tilt after the shaper) and output trim. A DC blocker always runs since bias otherwise leaks a constant offset.") },
         { "Stereo", I18N_KEY("Mid/side width control: width scales the side signal (0 = mono, 1 = unchanged, 2 = exaggerated), pan balances the result, bass mono folds everything below a frequency back to mono so low end survives a mono system. The bar shows live L/R correlation.") },
         { "Pitch Shifter", I18N_KEY("A two-tap delay-line pitch shifter: pitch in semitones, grain size in ms (shorter grains track fast material better but sound more granular). No formant correction - octave shifts will chipmunk/deepen the timbre along with the pitch.") },
         { "Chorus", I18N_KEY("2 or 3 detuned voices of one modulated delay line, LFO depth/rate, spread offsets the right channel's LFO phase for width.") },
         { "Flanger", I18N_KEY("One short modulated delay line with feedback - the jet-swoosh comb filter. Feedback past zero flips the comb's polarity for a hollower sound; the right channel reads a quarter-cycle ahead of the left for width.") },
         { "Phaser", I18N_KEY("A cascade of allpass stages (order, 2-8) sweeping around cutoff at rate/depth - each pair of stages adds one more notch to the comb. Spread offsets the right channel's sweep phase for width.") },
         { "Bitcrush", I18N_KEY("Sample-rate reduction (rate, zero-order hold) and bit-depth quantization (bits) - the two classic lo-fi digital degradations, independent of each other.") },
         { "Transient Shaper", I18N_KEY("Boosts or cuts a signal's transient hits (attack) separately from its sustained body (sustain), via a fast/slow envelope-difference detector - no threshold or ratio to set, unlike a compressor.") },
         { "Stutter", I18N_KEY("Records the first `grain` fraction of each tempo-synced (or free-ms) cycle, then loops that captured slice for the rest of the cycle before recording fresh audio next cycle - a beat-repeat glitch effect.") },
         { "Ring Mod", I18N_KEY("Multiplies the input by an oscillator (freq, waveform) - true ring modulation, not amplitude modulation, so the original frequencies are replaced by sum/difference sidebands rather than just scaled.") },
         { "Frequency Shifter", I18N_KEY("A true single-sideband frequency shifter: moves every partial by the same number of Hz rather than multiplying frequencies (Pitch Shifter) or producing sum/difference pairs (Ring Mod) - destroying harmonic relationships for classic metallic and inharmonic textures, or rising/falling barber-pole spirals with feedback.") },
         { "Tremolo", I18N_KEY("A unipolar gain envelope traced by a sub-audio LFO (rate/sync, shape, stereo phase, depth) - amplitude modulation, not ring modulation (see Ring Mod above): the original frequencies pass through unchanged, only the level rises and falls.") },
         { "Formant Filter", I18N_KEY("Three parallel bandpass resonators tuned to a vowel's formants (F1/F2/F3), morphed continuously A-E-I-O-U by the vowel knob - a vocal-tract-shaped filter for any input, not just voice.") },
         { "Saturator", I18N_KEY("Three saturation stages, each with its own curve (tube, tape, diode, fold, rectify, crush) and amount (up to 36 dB of drive; crush goes from 16 bits down to 2). Routing wires them serial, parallel (averaged), mid-side (stage 1 on mid, 2 on side, 3 on left/right), 3-band (low/mid/high split at 250 Hz and 2.5 kHz) or feedback (serial, with the output fed back through a 1 ms delay; the feedback knob is the loop gain after the drive, so it colours the sound and never howls). Runs at 8x with anti-aliased curves.") },
         { "Wavetable Shaper", I18N_KEY("Uses a wavetable frame as a waveshaping transfer curve: the input sample's amplitude selects a phase into the table, the table's value there is the output. Drive past 0dB pushes the phase past the table's ends, where it wraps instead of clipping - true wavefolding, not distortion. Position morphs the curve across the table's 8 frames, smooth crosses to a lower-harmonic (darker) version of the same curve.") },
         { "Resonator Bank", I18N_KEY("Tuned bank of up to 16 parallel bandpass resonators excited by incoming audio. Four harmonic/tuning structures (Harmonic, Odd, Chord, Metallic) with decay (T60), scatter detune and stereo spread.") },
         { "Cycle Shaper", I18N_KEY("Replaces every wavecycle of the input with a clean geometric waveform (Sine, Square, Triangle) of the same period and peak amplitude. Timbre is rebuilt while pitch and rhythm survive. Latency is one wavecycle.") },
         { "Key-Snap", I18N_KEY("Moves every spectral peak of the sound to the nearest note of a scale, so chords and layered sources stay in key. Snap blends between untouched and fully in tune, glide sets how fast a peak slides to its new note, and global key follows the transport's key and scale. Latency is 42.7 ms (2048 samples).") },
         { "Convolution Reverb", I18N_KEY("A reverb whose room you design: shape (room, hall, chamber, tunnel), size, material (soft and dull to hard and bright), distance from the source, decay time and stereo spread. The node builds that room's impulse response in the background and the picture shows it. 'load file' uses a recorded impulse response instead (up to 10 s); the design controls then grey out. It adds no latency.") },
         { "Shape Resonator", I18N_KEY("Rings the vibration modes of the shape on the 'shape' pin, like striking that object. Tune sets the lowest mode's pitch; the other modes follow from the shape's geometry, so a flat plate sounds bell-like and a long bar nearly harmonic. Pos is where it is struck and heard from: a mode stays silent when struck on its node line. With no shape connected it rings a flat rectangular plate. Move the shape's vertices (an LFO on a Transform's scale, Twist's amount) and the ringing modes bend with it.") },
         { "Spectrum Slide", I18N_KEY("Morphs the sound into the one on the 'to' pin by sliding its spectral peaks toward the other's positions instead of cross-fading, so a 440 Hz tone becomes 880 Hz by passing through 660 Hz. Slide sets how far along the way; with nothing on 'to' it passes the sound through. Latency is 42.7 ms (2048 samples).") },
         { "Spec Blur", I18N_KEY("Streaming phase vocoder (N=2048, hop 512) that smears spectral magnitude in time. Transients dissolve into a harmonic cloud with tilt, phase diffusion and freeze. Latency is 42.7 ms (2048 samples); default mix is pinned at 1.0.") },
         { "MIDI Notes", I18N_KEY("Reads note events from a connected MIDI input device and outputs them as a note cable - the entry point for playing a synth or sampler from an external keyboard/controller. Turn on mpe for an MPE controller (Seaboard, Osmose, Linnstrument): each held note follows its own pitch bend. Pick the input device it listens to, or leave it on all inputs; Learn takes the device and channel from the next key you play.") },
#if defined(_WIN32)
         { "MIDI Out", I18N_KEY("Plays a hardware MIDI synth from a note cable. Pick the device and the channel (1-16); notes sent here do not reach Audio Out, so the synth makes its own sound. Four CC rows send a controller number and a modulatable value, only when it changes, so any LFO or macro can turn a knob on the synth. 'clock' makes Infinite the master clock (24 pulses per beat, with Start, Stop, Continue and song position) and switches itself off while Infinite follows an incoming clock. 'offset' shifts everything by -50 to +50 ms to line up with the synth's latency. Every note still held is released when you delete or bypass the node, change device, stop the transport or press panic. Windows cannot publish a virtual MIDI port: to reach another app, install loopMIDI, create a port, and pick it here. Timing is about 1 ms.") },
#elif defined(__linux__)
         { "MIDI Out", I18N_KEY("Plays a hardware MIDI synth from a note cable. Pick the device and the channel (1-16); notes sent here do not reach Audio Out, so the synth makes its own sound. Four CC rows send a controller number and a modulatable value, only when it changes, so any LFO or macro can turn a knob on the synth. 'clock' makes Infinite the master clock (24 pulses per beat, with Start, Stop, Continue and song position) and switches itself off while Infinite follows an incoming clock. 'offset' shifts everything by -50 to +50 ms to line up with the synth's latency. Every note still held is released when you delete or bypass the node, change device, stop the transport or press panic. Pick \"Infinite (virtual)\" to publish an ALSA port called Infinite that other apps can subscribe to (aconnect or the DAW's MIDI settings).") },
#else
         { "MIDI Out", I18N_KEY("Plays a hardware MIDI synth from a note cable. Pick the device and the channel (1-16); notes sent here do not reach Audio Out, so the synth makes its own sound. Four CC rows send a controller number and a modulatable value, only when it changes, so any LFO or macro can turn a knob on the synth. 'clock' makes Infinite the master clock (24 pulses per beat, with Start, Stop, Continue and song position) and switches itself off while Infinite follows an incoming clock. 'offset' shifts everything by -50 to +50 ms to line up with the synth's latency. Every note still held is released when you delete or bypass the node, change device, stop the transport or press panic. Pick \"Infinite (virtual)\" to publish a source called Infinite that DAWs and other apps list as a MIDI input.") },
#endif
         { "Keyboard", I18N_KEY("A hardware-free note source: click-and-drag the on-screen piano, or hover the node (or select it alone) and type on your laptop keyboard (Logic/GarageBand's Musical Typing layout - ZXCVBNM... is one octave, QWERTY... the octave above) to test a patch with no MIDI controller at all.") },
         { "Note Transpose", I18N_KEY("Shifts every incoming note's pitch by a fixed number of semitones.") },
         { "Pitch Bend", I18N_KEY("A hand-driven bend wheel, patched inline in the note chain like Note Transpose. Unlike a transpose (which can only re-pitch a note as it attacks), moving this knob slides every note currently held through it in real time - drag it while a chord rings and the chord bends, no need to route it onto a synth's own bend knob. Default range is +/-2 semitones, the standard wheel range.") },
         { "Velocity Curve", I18N_KEY("Reshapes incoming note velocity through a response curve (soft/linear/hard, or a custom curve) - the note-chain equivalent of a keybed velocity curve setting.") },
         { "Gate", I18N_KEY("Overrides how long a note sounds: holdMs schedules the note-off that many ms after note-on instead of passing the real one through, for a fixed duration regardless of how long the key was held. 0 = passthrough (off).") },
         { "Humanizer", I18N_KEY("Adds small random offsets to incoming note timing and velocity, so a mechanically even sequence sounds played by hand instead of quantized.") },
         { "Quantizer", I18N_KEY("Snaps incoming note-on timing forward to the nearest grid line, at a chosen note division.") },
         { "Glide", I18N_KEY("Plays a fast chromatic run between a note and the next one as an approximation of portamento (NoteEvent has no continuous pitch, so this is a glissando, not a true pitch ramp).") },
         { "Vibrato", I18N_KEY("An LFO wired straight to pitch. It is a modulator, not a note-chain node - it has no note input on purpose, because a free-running wobble has no single note to attach to. Patch its output onto a synth's pitch/bend mod dot (e.g. Wavetable's 'bend' knob).") },
         { "Note Filter", I18N_KEY("A gate on a note's pitch: scale snaps it to the nearest degree of the chosen scale/root, range drops anything outside lo..hi, and chance randomly drops the rest. A note that gets dropped has its note-off dropped with it, so nothing hangs.") },
         { "Predictive Notes", I18N_KEY("Wire a note chain in and press Learn: it listens (passing the notes through), learns the pitches, rhythm, lengths and velocities as a variable-order Markov model, then plays on its own in that style. Stray at the bottom replays the phrase, the middle plays in character, the top ignores the model and picks freely in range. The learned notes are saved with the patch.") },
         { "Predictive Quantize", I18N_KEY("A groove quantizer, not a grid one: wire a note chain in and it always listens to the actual spacing between your onsets while also correcting them in the same pass - no Learn/Stop, it just keeps adapting the more you play. The learned spacing profile is global: shared by every Predictive Quantize in every patch, and it keeps only your most recent onsets, so it tracks how you're playing now rather than an ever-growing history. Mix at 0 is untouched, mix at 1 snaps fully onto the nearest learned spacing. Unlike Quantizer's fixed grid, this follows however you actually played it, including swing or a template that isn't on a clean subdivision.") },
         { "Predictive Velocity", I18N_KEY("A learned dynamics curve, not a hand-picked one: wire a note chain in and it always listens to the velocities you play while also remapping them in the same pass - no Learn/Stop, it just keeps adapting the more you play. The learned curve is global: shared by every Predictive Velocity in every patch, and it keeps only your most recent notes, so it tracks how you're playing now rather than an ever-growing history. Mix at 0 is untouched, mix at 1 snaps fully onto the learned range, so your loudest playing maps to your own real loudest instead of a theoretical 127. Unlike Velocity Curve's one fixed shape, this follows your own dynamics.") },
         { "Predictive Rhythm", I18N_KEY("Wire any note source in and press Learn, same as Predictive Notes. It learns the rhythm, note lengths and velocity as its own habit, but learns pitch as an interval from a 'root' note instead of an absolute pitch - so what comes back out reads as a repeating pattern anchored on one note with occasional deviation (think C2 C2 C2 D3 C2 C2 C2), not a free melody. Root auto-detects to the most common note you played when Learn finishes; change it afterward with the dropdown to transpose the whole learned pattern without relearning.") },
         { "Note Echo", I18N_KEY("Repeats every incoming note event, delay ms apart, with velocity decaying and pitch shifting per repeat - a delay line for notes rather than audio. The original note always passes through first; the repeats are on top of it, not instead of it.") },
         { "Note Router", I18N_KEY("The system's only note fan-out point: one input, four distinct outputs. Round Robin cycles through them, Random picks one per note, Chain advances only when the pitch changes (a held note stays put), and Probability rolls each output independently - a note can end up on several outputs at once, or (rarely) none, in which case it falls back to output 1. A note's whole lifetime (on through off) always stays on the output(s) it started on.") },
         { "Note Merge", I18N_KEY("The system's only note fan-in point: up to four note inputs merged into one output stream, in timestamp order. Each input's notes stay independent voices matched by voice id, not pitch - so two inputs playing the same note at the same time sound as two overlapping voices, not a collision.") },
         { "Arpeggiator", I18N_KEY("Holds whatever notes are currently down and replays them one at a time on its own clock, either synced to tempo (a note division) or free-running in seconds. Up/Down/Up-Down/Down-Up/As Played order the held notes by pitch or by the order they were pressed; Converge alternates outside-in (lowest, highest, next-lowest...), Diverge alternates inside-out from the middle; Random picks one per step. Repeat x2/x4 fires each note 2 or 4 times in a row before advancing. Stairs Up/Down walks the pattern in overlapping two-note steps (C E, E G, G C...). Join and Spread only differ once octaves is above 1: Spread stacks the pattern octave-by-octave (C3 D3 E3, C4 D4 E4), Join interleaves each note's octaves together (C3 C4, D3 D4, E3 E4), and Join/Spread alternates between the two every full pass - at octaves = 1 all three play identically to Up. The 8-step gate grid below the readout is the primary control: click or drag across cells to mute individual steps without changing the note order (advancing past a muted step still moves the pattern forward, punching a rhythmic hole rather than skipping a note), and the lit cell tracks the currently-sounding step. Octaves stacks the pattern up to 4 octaves higher. Gate sets how much of each step the note actually sounds for before its off. Preset loads a complete starting point (mode, octaves, rate, gate and gate pattern) in one click.") },
         { "Note Sequencer", I18N_KEY("A self-playing step sequencer, up to 16 steps. Drag a bar's tall upper area to set that step's pitch, drag the thin strip below it to set velocity, click the strip to toggle the step on/off. Steps sets how many loop, rate is either synced to tempo (a note division) or free-running in seconds, gate is how much of each step the note actually sounds for.") },
         { "MIDI File", I18N_KEY("Plays a Standard MIDI File as a note source. Load a .mid (or drop one on the canvas) and it follows the transport: play, stop and seek move the playhead through the file, and the project tempo rules - the file's own tempo is ignored. transpose shifts every note, position (0 to 1 across the file) is where playback starts - it restarts from there whenever the transport starts or seeks, and jumps there when you move the knob. speed 1 follows the project bpm and scales it from there (the file's own tempo is ignored - it is just notes). vel scales every velocity, and loop repeats the file, rounded up to a whole 4/4 bar. Drum-channel (10) notes are never transposed. Format 0/1/2, SMPTE-timed (mapped at 2 beats per second) and RMID-wrapped files load; pitch bend and CCs are not played. The Global Scale button snaps every played note, after transpose, to the project key and scale; drum-channel notes never snap.") },
         { "Piano Roll", I18N_KEY("Plays the notes of the Piano Roll page linked to it - a MIDI lane in the Timeline, laid out in clips you draw, cut and loop like any other clip. It follows the transport, plays each clip as drawn (loops unrolled, chance rolled fresh on every play), and sends pitch bend, pressure and timbre curves along with the notes. transpose and vel act on everything the page plays; the notes input passes through and merges in (switch thru off to drop it). The Global Scale button snaps every played note to the project key and scale. A copy of the node starts unlinked, so one page never drives two nodes.") },
         { "Random Note Generator", I18N_KEY("A generative source that free-runs on its own clock (synced to tempo or free-running seconds) rather than only reacting to a knob edit: each new note is the previous one plus a small random step (wander sets the max semitones), clamped to lo..hi and snapped to the chosen scale - a bounded random walk, not independent-per-step randomness, so the line wanders rather than jumps around.") },
         { "Chorder", I18N_KEY("A self-playing generative chord engine. Every groove step it picks a random scale degree and stacks chord-sized thirds on top of it, in key. Strum spaces each chord tone's onset apart instead of firing them all at once; humanise timing and velocity add per-note randomness on top; notes sets how many notes stack into each chord, length how many chords a progression plays before it loops, and oct up is the chance a chord gets an extra note an octave above one of its tones. The chords dropdown picks how chords are chosen. random walks functional harmony on its own; a preset or custom plays the progression strip below, one chord per cell as a Roman numeral with its type (triad, 7, sus2 or sus4), where - holds the chord before; click a cell for the next chord and right-click for the previous. length sets how many cells play before the loop (random mode ignores it). With Global Scale on, scale and root follow the project key.") },
         { "Note Stack", I18N_KEY("Layers transposed copies of every incoming note on top of the original - eight independent semitone voices, each switched on or off on its own. The dry note always sounds; the enabled voices are added to it, not instead of it. The set of voices is captured when a note starts, so switching one off mid-note never leaves it hanging.") },
         { "Note Capturer", I18N_KEY("A MIDI recorder and looper. Record captures whatever plays into it (tempo-relative, so it stays in sync if the BPM changes); Play loops that phrase back on top of the live input, which always passes through regardless of transport state. Loop toggles whether playback repeats or stops after one pass. Quantize snaps every recorded onset to the nearest grid line the moment recording stops. A topology rebuild elsewhere in the patch (any cable connect/disconnect) no longer clears a take - only Clear does. The take is part of the patch: undo, a copy, a saved patch and a DAW project all bring it back.") },
         { "Bouncing Balls", I18N_KEY("Balls bounce around inside a shape and emit a random note in lo..hi range every time one hits the wall, flashing orange briefly on the hit. Shape swaps the boundary between circle, square and triangle; size and speed are the balls' own; balls sets how many are simulated at once.") },

         // ---------------- Feedback ----------------
         { "Feedback", I18N_KEY("Outputs the previous frame - a one-frame delay, not an effect. It only does something visible inside a loop: patch a downstream node's output back into a Feedback node's input, then use that Feedback output upstream, without the graph recursing. See Menu > Help > 'Using Feedback' for the full patch.") },
         { "Trails", I18N_KEY("A pre-wired feedback loop: decaying accumulation with drift, zoom, rotation and hue rotation. Reach for this before wiring a Feedback loop by hand.") },
         { "Optical Flow", I18N_KEY("How far each part of the picture moved since the last frame, as a vector per pixel (red and green carry x and y, in pixels of the input; blue is speed). Pyramidal Lucas-Kanade on the GPU. View Colour shows direction as hue and speed as brightness. Use it to push particles or displace a picture along the motion of a video.") },
         { "Time Machine", I18N_KEY("Shows each pixel from a different moment: it keeps the last frames and a grey map (the second input) says how far back every pixel looks, black is now and white is the oldest frame. A left-to-right ramp, the default with no map, gives a slit-scan. Length sets how many frames are kept (up to 60), Resolution how large they are stored (memory grows with it), Invert flips the map.") },
         { "Reaction Diffusion", I18N_KEY("Gray-Scott chemical simulation, six presets. Needs no input; patch one in and its luminance varies the feed rate so the pattern grows differently through light and dark.") },
         { "Fluid", I18N_KEY("A 2D fluid simulation that carries the input picture along as dye, so it smears, swirls and folds. Patch a motion image (Optical Flow) into force to push it, and a picture into obstacles: bright areas are solid. The stirrer (Orbit, Pulse, Spin) moves it with nothing patched. Resolution divides the simulation size; Reset clears it.") },
         { "Volume", I18N_KEY("Fog, smoke or a cloud drawn over a picture, from drifting noise that the wind moves. Fed by a Render 3D node it sits in that scene: it uses the render's camera and solid objects hide the haze behind them. Steps sets quality while you work; render steps is used when rendering offline.") },

         // ---------------- Mask ----------------
#if defined(_WIN32)
         { "Remove Background", I18N_KEY("On-device segmentation with no network access and no API key: Windows has no Vision equivalent, so a small model (u2netp) ships with the build and runs through ONNX Runtime on the DirectML GPU provider, falling back to CPU when DirectML does not register - the node's header line says which. Both Subject and Person modes use the same model. Segmentation is expensive, so the mask is computed on this interval rather than every frame.") },
#elif defined(__linux__)
         { "Remove Background", I18N_KEY("On-device segmentation with no network access and no API key: a small model (u2netp) ships with the build and runs through ONNX Runtime on the CPU provider. Both Subject and Person modes use the same model. Segmentation is expensive, and CPU inference more so, so raise the interval for video rather than computing a mask every frame.") },
#else
         { "Remove Background", I18N_KEY("On-device segmentation via the OS - no model download, no network, no key. Subject mode needs macOS 14, Person mode macOS 12. Segmentation is expensive, so the mask is computed on this interval rather than every frame; for video, raise the interval or use auto-refresh.") },
#endif

         // ---------------- Resynth ----------------
         { "Resynthesize", I18N_KEY("Each generation reads the previous one, so the image drifts away from the source. The XY pad blends four named mutation effects assigned to its corners - drag the orb to mix them. Randomise re-rolls which four effects sit in the corners, and the orb's path can be recorded, looped and replayed in time.") },
         { "Resynthesize 3D", I18N_KEY("The mesh equivalent of Resynthesize: each generation applies a weighted mix of geometry operators to the previous one, drifting the shape over time. 'step' advances one generation manually, 'auto step' runs it continuously, 'randomise' re-rolls the seed.") },

         // ---------------- Output ----------------
         { "Output", I18N_KEY("Terminal node. Shows the final image, exports a PNG, and records an H.264 .mov at a chosen frame rate. Recording captures the cooked output, so what you see is what is written.") },
#if defined(_WIN32)
         { "Syphon Out", I18N_KEY("Broadcasts video, 3D renders, or visual shaders to other Windows applications in real-time via Spout, zero-copy GPU texture sharing.") },
#elif !defined(__APPLE__)
         { "Syphon Out", I18N_KEY("Syphon/Spout texture sharing is not available on Linux.") },
#else
         { "Syphon Out", I18N_KEY("Broadcasts video, 3D renders, or visual shaders to other macOS applications in real-time via zero-copy GPU texture sharing.") },
#endif
         { "NDI Out", I18N_KEY("Publishes the connected image as a named NDI video source on the local network (OBS, vMix, Resolume, NDI Studio Monitor). Video only, no audio. Needs the free NDI runtime from ndi.video; without it the node says so and everything else works. NDI(R) is a registered trademark of Vizrt NDI AB.") },
         { "Projection", I18N_KEY("Warp, corner-pin and perspective-correct an image for projectors, flat walls, or curved screens, with built-in alignment test patterns and custom resolution target.") },

         // ---------------- OSC ----------------
         { "OSC Receive", I18N_KEY("Listens on a UDP port for Open Sound Control messages matching an address pattern, and reports the last received value as a modulator (remapped through low/high). Behaves like LFO/Random - patch its output onto any slider's modulation pin. To drive the patch itself from a script or controller instead - set, query or listen to any param, add, remove or connect nodes - send OSC to 127.0.0.1:9100 (/infinite/node/<index>/<param>); no node needed.") },
         { "OSC Send", I18N_KEY("Sends its patched modulator input as an Open Sound Control message (address + float) to a host:port over UDP, on change (past an epsilon) or at least every interval - the one node in the patch with no output of its own.") },

         // ---------------- 3D / geometry pipeline ----------------
         { "Geometry", I18N_KEY("The base 3D primitive node - pick any of its 24 shapes from the dropdown. Each shape also has its own directly-spawnable named node (Cube, Sphere, Torus, ...) that just starts on that shape.") },
         { "Text 3D", I18N_KEY("Extrudes text into a 3D mesh, with depth, bevel and letter tracking, using any font installed on the system.") },
         { "Tree", I18N_KEY("A tree grown toward the light: oak, pine or birch. Branches reach for free space and are as thick as what they carry; every leaf is a real leaf, so light shines through. Seed grows another tree, Density and Gnarl shape it, Leaves at 0 is winter.") },
         { "Forest", I18N_KEY("A forest that plants itself. Wire a Terrain in and trees stand where they could live: off cliffs, out of rivers, below the tree line and out of each other's shade. Age thins the wood into fewer, bigger trees; Clearings opens it up.") },
         { "Walker", I18N_KEY("A person who walks by muscle, with no recorded motion: fourteen leg muscles pull on the bones and reflexes switch them on. Slope tilts the ground, stair height puts stairs in the way, push shoves the figure every few seconds and it catches itself. Show muscles colours each one as it works. Stay in place moves the ground instead of the figure. If it falls it starts again. Wire a shape or a terrain into ground and it walks on that instead; it is steady on level and gently sloping ground and can fall on steps and rubble.") },
         { "Terrain", I18N_KEY("Land shaped by its own rivers: mountains, hills or an island. Seed picks another land, scale sets how many mountains fit, erosion how deep the rivers cut, steepest where slopes slide, settle how much soil stays in the valleys, gullies the fine grooves. Grass, soil, rock and snow are painted on by slope, water and height; the height, slope, rivers and soil maps also come out as pictures. Detail is points along one side: 512 for working, 1024 or more for a final render.") },
         { "Ocean", I18N_KEY("A simulated ocean surface mesh - Gerstner-style waves with amplitude, wavelength, steepness, choppiness, direction and octaves for layered swell.") },
         { "Material", I18N_KEY("Applies shading, colour, metallic/roughness/opacity and emission to a geometry input, plus an optional normal map input (its strength slider only appears once something is patched into it). Detail scale reads the normal map a second time at a finer scale, Detail strength sets its tilt: weave or pores over the large folds. Model Hair shades a Fur mesh's strands as fibres, coloured by melanin. Translucency passes light through to the far side: leaves, sails, paper. Layer lays a second Material over this one where Mask is white, by Layer mix: paint over metal, dirt over paint, up to four deep. Iridescence (0 to 1) is a thin-film colour shift, like a soap bubble or oil slick: IOR (1 to 3, 1.33 by default) and thickness (100 to 1000 nm) set the film. The path tracer ignores iridescence.") },
         { "Feedback 3D", I18N_KEY("A one-frame delay for geometry, so a chain can loop back on itself. Patch the start shape into seed and the end of the chain into loop: every frame it outputs what the loop made from the frame before - growth, drifting clouds, home-made particle sims. It restarts from the seed on a rewind, holds while the transport is paused, and resets if the loop blows up to infinity. Reset starts over from the seed; with nothing in loop it passes the seed through.") },
         { "Displacement", I18N_KEY("Moves a geometry's vertices, or a cloud's points, by a texture or by 3D noise. Texture: luminance pushes along the normals, or RGB moves in XYZ. Noise: Smooth, Fractal, Curl (swirling flow), Ridged or Cells, animated with the transport; on points it can tint or resize them instead of moving them.") },
         { "Mapping", I18N_KEY("Transforms the UV or 3D texture coordinates used by materials/textures downstream - translate, rotate and scale, independent of moving the geometry itself. Breakup hides tile repetition by shifting the tile per area.") },
         { "Shade Coord", I18N_KEY("A texture coordinate for the shading nodes: UV, Object, World, Generated (0 to 1 across the mesh's bounds), Normal, View or Reflection. Patch it into a Shade Mapping or a texture's vector input; the chain ends in a Material's field input.") },
         { "Shade Mapping", I18N_KEY("Translates, rotates (degrees, X then Y then Z) and scales a shading coordinate. Point moves the coordinate, Texture moves the pattern (the inverse), Vector skips the translate, Normal keeps unit length. With nothing patched in it uses Generated.") },
         { "Shade Checker", I18N_KEY("A 3D checker of two colours on the coordinate patched into vector (Generated when empty), times scale. Patch it into a Material's field input to drive the base colour; the Material's other knobs still apply. A Shade node wired into colour 1, colour 2 or scale takes over that knob.") },
         { "Shade Noise", I18N_KEY("Layered 3D noise on the coordinate patched into vector (Generated when empty), times scale. Detail adds octaves, roughness sets how strong each finer octave is, distortion warps the coordinate. Value is grey, Colour gives three different noises. Scale, roughness and distortion also take a wired Shade node. Patch it into a Material's field input.") },
         { "Shade Voronoi", I18N_KEY("3D cell noise on the coordinate patched into vector (Generated when empty), times scale. Distance to the nearest point, Second nearest, Edge (the gap between the two), Cell (one grey per cell) or Colour (one colour per cell). Scale also takes a wired Shade node. Patch it into a Material's field input.") },
         { "Shade Gradient", I18N_KEY("A grey ramp of the coordinate patched into vector (Generated when empty), times scale: Linear, Quadratic, Easing, Diagonal, Spherical, Quadratic Sphere, Radial, Wave (bands along x) or Magic (interfering waves). Patch it into a Material's field input.") },
         { "Shade Brick", I18N_KEY("Bricks in the x and y of the coordinate patched into vector (Generated when empty), times scale. Width and height size one brick, offset shifts every second row, mortar size is the gap, tint mixes each brick between colour 1 and colour 2 at random. The two colours, mortar colour and scale also take a wired Shade node. Patch it into a Material's field input.") },
         { "Shade Image", I18N_KEY("Any image cable as a texture on the surface. Flat reads it at the vector (UV when unwired); Box projects it from three sides and blends by the normal. Colour decodes sRGB, Data reads raw values. Up to four pictures per material.") },
         { "Shade Math", I18N_KEY("Blender's scalar maths on a, b and c: add to power, logs, rounding, modulo, trigonometry, compare and smooth min/max. Only the operands the operation reads are shown. Clamp limits the result to 0..1.") },
         { "Shade Vector Math", I18N_KEY("Per-component vector maths on a, b and c, plus cross, project, reflect, refract, dot, distance, length and normalize. Dot, distance and length give a grey value. Scale only shows for Scale and Refract.") },
         { "Shade Mix", I18N_KEY("Blends a to b by factor, as a float, a vector or a colour. Colour runs b through one of the 30 blend modes first. Clamp factor holds the factor to 0..1.") },
         { "Shade Ramp", I18N_KEY("A colour ramp of 2 to 8 stops read at the factor: Linear, Ease, Constant or B-Spline. Below the first stop and above the last the end colours hold.") },
         { "Shade Map Range", I18N_KEY("Remaps a value from the from range to the to range: Linear, Stepped (steps), Smoothstep or Smootherstep. Clamp limits the result to the to range.") },
         { "Shade Separate", I18N_KEY("Takes one channel of a vector or colour as a grey value: R, G, B (or X, Y, Z), or hue, saturation, value in HSV mode.") },
         { "Shade Combine", I18N_KEY("Builds a vector or colour from three values: RGB / XYZ, or hue, saturation, value in HSV mode. Patch a pin to drive that channel.") },
         { "Shade Curves", I18N_KEY("One curve through 2 to 8 points, applied to each channel of the patched colour and blended in by factor. The default (0,0) to (1,1) leaves the colour unchanged.") },
         { "Shade Bump", I18N_KEY("A height bends the normal by strength over distance; invert flips it; strength and distance also take a wired Shade node. Wire it into Material's normal pin.") },
         { "Shade Normal Map", I18N_KEY("A tangent-space normal map colour (Shade Image set to Data) as a normal for Material's normal pin. Strength scales the tilt, and takes a wired Shade node too.") },
         { "Shade Fresnel", I18N_KEY("Reflectance of a dielectric of this IOR by view angle: low face-on, rising to 1 at grazing angles.") },
         { "Shade Layer Weight", I18N_KEY("A blend weight by view angle, Fresnel or Facing. Blend sets how much of the surface is weighted.") },
         { "Shade Geometry", I18N_KEY("Position, normal, tangent, incoming, backfacing, curvature, cavity and per-object random, one per output. Curvature and cavity come from Mesh Wear: each mesh's vertices are scored for ridges, creases and occlusion, and that is only worked out when a material program reads them.") },
         { "Particle System", I18N_KEY("A particle emitter that simulates on the graphics card, up to about a million particles (the CPU fallback holds 200,000). Set the shape, rate, lifetime, launch speed, spread and direction, gravity, drag and turbulence, mass, time scale, and each particle's size and colour from birth to death, with a curve for each. Patch any geometry or points into the emit pin and turn on emit from input to be born on its surface or points instead of the shape; speed along normal launches along the surface, and copy source colour keeps the source's colour. A mesh on the collider pin is something to bounce off, still or moving, with the ground's bounce and friction. The output is points: patch it into Render 3D, Point Trails for comet tails, or the cloud pin of Instance on Points to stamp a shape on every particle.") },
         { "Wind Field", I18N_KEY("Wind for the simulations. Patch it into the wind pin of Cloth or Particle System: strength and direction give a steady push, gusts make it rise and fall, turbulence adds drifting swirls, vortex spins the air around an axis and pull draws it to the centre. Radius 0 blows everywhere; anything else keeps the wind inside that distance. Chain another Wind Field into its own pin to add them up. The arrows show which way the air moves.") },
         { "Liquid", I18N_KEY("Simulated water and thicker liquids in a box. A ball, or the mesh on the source pin, starts as liquid and falls; turn pour on to keep it coming, and raise pool to have something to fall into. It flows around the collider mesh and a Wind Field pushes it. Thickness takes it from water to honey. Wire it into Render 3D like any other shape. Detail sets how fine the liquid is: higher looks better and costs more.") },
         { "Sand", I18N_KEY("Simulated sand and snow in a box. A ball, or the mesh on the source pin, starts as grains and falls; turn pour on to keep it coming. Sand slides until it rests at the sand angle, and damp sand holds together. Snow packs hard where it is pressed and crumbles where it is pulled. The collider mesh stands in the way and a Wind Field blows it about. Show it as points, or as one surface.") },
         { "Smoke", I18N_KEY("Simulated smoke and fire, drawn over the picture on its image pin. Smoke and heat leave a ball, or the mesh on the emitter pin, then rise, swirl and fade inside a box of air; the collider mesh stands in the way and a Wind Field blows it about. Raise fuel to get flames. With a Render 3D on the image pin the smoke sits inside that scene, behind and in front of its objects. Detail sets how fine the air is: higher looks better and costs more.") },
         { "Cloth", I18N_KEY("A cloth simulation over an input mesh - stiffness, bending, iterations, damping, mass and shape retention, plus gravity, wind, optional ground collision and an optional collider mesh it drapes over. 'Reset' re-drops the cloth from its rest pose.") },
         { "L-System", I18N_KEY("Grows a plant or fractal from text. Type an axiom (the starting string) and rewrite rules such as X=F+[[X]-X]-F[-FX]+X;F=FF (separate rules with a semicolon), set the angle and the number of generations, and a 3D turtle draws it: F draws forward, f moves without drawing, + and - turn, & and ^ pitch, \\ and / roll, | turns around, [ and ] start and end a branch. Length and radius shrink on each branch by the scale controls. The result is a tube mesh and a curve a Path can follow, and the same text always grows the same shape.") },
         { "Rigid Bodies", I18N_KEY("Drops every separate piece of the input mesh as a rigid body - box, sphere or convex-hull collider - that falls, collides and stacks on a ground plane and optional walls. Mass, friction, bounce, damping, gravity, starting velocity and spin, and a timed kick. Patch a Walker into the walker pin and the two push each other: it knocks light pieces over and stumbles on heavy ones. The same patch plays back identically every time. 'Reset' drops them again.") },
         { "Join Geometry", I18N_KEY("Combines two or more geometry inputs into one. The boolean modes (Union, Difference, Intersection, etc, each also spawnable as its own named node) need closed, manifold solids to produce a clean result - open surfaces can give garbage.") },
         { "Metaballs", I18N_KEY("Builds an isosurface (blobby, merging spheres) from a point cloud source, or from a manually-placed set of balls when no cloud is patched in.") },
         { "Image to Points", I18N_KEY("Converts an image into a 3D point cloud - brightness/depth-source drives per-point depth, with density, threshold, point size and optional colour-from-image.") },
         { "Depth Projection", I18N_KEY("Unprojects a 2D depth map and optional color image into a 3D point cloud or triangulated surface mesh, supporting pinhole camera, planar, radial and cylindrical projections with depth curves and edge tearing.") },
         { "Curve", I18N_KEY("A generative parametric curve/tube (line, circle, spiral, helix and other presets) extruded into a mesh, with point count, smoothness, spread, height, twist and tube radius/taper controls.") },
         { "Mesh to Points", I18N_KEY("Samples the input mesh's vertices as a point cloud, for feeding Instance on Points, Metaballs, Displacement, Twist or Point Trails. Max points caps the count, point size sets how big each point draws, and weld seams counts a corner shared by several faces once.") },
         { "Mesh to Edges", I18N_KEY("Samples points along the input mesh's edges as a point cloud, for feeding Instance on Points or Metaballs.") },
         { "Mesh to Faces", I18N_KEY("Samples each face's centre point of the input mesh as a point cloud, for feeding Instance on Points or Metaballs.") },
         { "Instance on Points", I18N_KEY("Stamps a shape at every point, drawn in one instanced call. The points pin takes a mesh to sample (the Points, Edges or Faces sampler nodes), and shape is the geometry stamped at each point. The optional cloud pin takes a point cloud (Particle System, Image to Points, Mesh to Points, a Model 3D .ply) and replaces the sampling: every point gets a copy, coloured by the point, and a GPU cloud stays on the GPU. Shape is always needed; points is needed only when nothing is in cloud. Any node chained after this one operates on the shape being stamped, once, not on the realized scatter - except Transform, which moves the whole scatter as one rigid group.") },
         { "Wrap", I18N_KEY("Bends or conforms the source input onto the target input. Cylindrical rolls it around one axis at the target's radius with no distortion at all - letterforms, spacing and extrusion depth survive intact, which is what curves 3D text around a sphere or cylinder. Spherical adds the same bend the other way so long text also curves over the poles. Nearest Surface snaps every vertex to the closest point on the target instead: right for conforming a dense mesh to irregular geometry, but it squashes flat text. With a target connected the bend radius follows the target's size, so scaling the target moves the source with it - radius scale tunes it as a multiplier. With no target, radius sets the bend outright.") },
         { "Camera", I18N_KEY("A 3D viewpoint. Patch it into a Render 3D node's camera input to render from it instead of the default view.") },
         { "Light", I18N_KEY("A light source for the 3D scene. Render 3D takes up to 3 lights - patch more in and only the first 3 are used.") },
         { "HDRI", I18N_KEY("Loads an equirectangular .hdr or .exr image and patches into Render 3D's env input, replacing the fixed sky gradient with a real image for the background and for reflections/ambient light. Rotation turns the image around Y; intensity scales it independently of Render 3D's own env intensity. Reflections use the image's own mip chain scaled by roughness as a cheap stand-in for a proper blurred prefilter - very glossy metal will read a little softer than a full IBL renderer would give it. Use this node rather than Image Source for HDRIs - Image Source clamps to 8-bit sRGB, which throws away exactly the above-1.0 highlight range an HDRI needs.") },
         { "Render 3D", I18N_KEY("Rasterizes the geometry/camera/light/material graph into an image. Antialiasing is reduced automatically at large output sizes to stay within GPU limits. Scenes over ~2 million triangles get noticeably heavier to render. An HDRI node patched into the env input replaces the procedural sky gradient for background, reflections and ambient light. With hdr on (the default for a new node) light is kept above white until one tonemap at the end, so bloom glows only from what is truly bright; the background colour stays exact. Projection also offers Equirect 360 (2:1 for VR players; add 360 metadata with a tool such as Spatial Media Metadata Injector), Cubemap 3x2 and Fisheye dome (dome angle and tilt); these draw the scene six times, so they cost about six times a normal render, and they use the built-in camera. The path trace engine denoises its picture as it settles, with no setting of its own.") },
         { "Model 3D", I18N_KEY("Loads a 3D model file - obj, ply, stl, usd or usdz. A .ply with no faces (a scan, photogrammetry or a splat export) loads as a point cloud instead of a mesh, with its colours and normals: point size sets how big each point draws, and the points can go into Render 3D, the cloud pin of Instance on Points, or Displacement, Twist, Field Modifier and Point Trails.") },
         { "Null 3D", I18N_KEY("A pass-through node for geometry: its output is exactly its input mesh, unchanged. Useful as a stable junction point to branch geometry to several destinations.") },
         { "Group 3D", I18N_KEY("Carries up to eight geometry inputs through one pin into Render 3D (or into another Group 3D), so a scene is not limited to Render 3D's four geometry pins. Nothing is merged: each input keeps its own material, texture, mapping and transform. Anything else downstream, like Transform or Join Geometry, receives the inputs merged into one mesh, each placed where Render 3D would draw it; that merged copy keeps tints as vertex colour but not per-input materials.") },
         { "3D View", I18N_KEY("The final stage of a 3D patch. Right-click any 3D node and choose Add to 3D View to bring its output in, then arrange it in the 3D View panel (Shift+3): G move, R rotate, S scale, X Y Z to lock an axis, hold {mod} to snap. Arranging never changes the node, and whatever the node animates keeps playing through the placement: build and change things on the canvas, compose them here. Transparent until you set a world in its World tab. Keys are Blender's, including the 3D cursor (Shift+right-click), pivot (period), orientation (comma), local view (/) and keyframes (I). F12 renders a picture and {mod}+F12 the animation, through an Output node.") },
         { "Switcher 3D", I18N_KEY("Cycles between up to four connected geometry inputs every N beats or seconds, forwarding whichever one is active. Can be pinned to one input with 'manual'. Unlike the 2D Switcher, there is no crossfade - it always hard-cuts, since interpolating between two arbitrary meshes' topology isn't generally well-defined.") },

         // ---------------- Join Geometry boolean modes (also spawnable directly) ----------------
         { "Union", I18N_KEY("Boolean union: fuses two or more closed, manifold solids into one, keeping their combined outer surface.") },
         { "Intersect", I18N_KEY("Boolean intersection: keeps only the volume where all the closed, manifold input solids overlap.") },
         { "Difference", I18N_KEY("Boolean difference: subtracts every input after the first from the first, like a cookie cutter. Needs closed, manifold input.") },

         // ---------------- GeometryOp operators ----------------
         { "Transform", I18N_KEY("Moves, rotates and scales the input mesh by a fixed offset - the geometry equivalent of the 2D Transform effect.") },
         { "Array", I18N_KEY("Duplicates the input mesh in a line or radial ring. Count sets how many copies; radial mode spaces them by Radius, linear mode by Offset X/Y/Z; each copy can additionally rotate/scale a step further than the last.") },
         { "Bevel", I18N_KEY("Rounds or chamfers every sharp edge (angle above 'sharp angle'). 'width' is the bevel size, 'segments' 1 gives a flat chamfer and more give a smooth round. Result stays closed; width is limited by the shortest sharp edge.") },
         { "UV Project", I18N_KEY("Writes real UVs so a texture sticks to the mesh as it moves or deforms. Smart splits it into islands of faces facing the same way and packs them into the square; Cube, Cylinder and Sphere project from the bounds. Use a Mapping node set to UV, or none, to read them.") },
         { "Fur", I18N_KEY("Grows strands on the faces as thin ribbons: fur, fleece, grass or hair. Plug a curve into 'guide' and every strand takes its shape, for styled long hair. Comb leans the roots, gravity droops them, clump pulls tips together, curl twists them. Normals 'Tangent' is for a Hair material.") },
         { "Inset", I18N_KEY("Shrinks each face region inward by 'width' and raises it by 'depth' (negative sinks it), with a wall around it. Works on the Select marked faces, or on all faces with selection-only off.") },
         { "Decimate", I18N_KEY("Reduces triangle count while keeping the overall shape (quadric error edge collapse). 'keep' is the fraction of triangles to leave; 'lock border' holds open edges in place. UVs, colours and hard shading survive; very low settings stop when no safe collapse remains.") },
         { "Subdivide", I18N_KEY("Subdivision surface. Each level roughly quadruples the triangle count, so higher levels get expensive fast; Smooth controls how much it rounds corners.") },
         { "Solidify", I18N_KEY("Gives a flat or open surface real Thickness, turning it into a solid shell. 'keep original' also retains the source surface.") },
         { "Extrude", I18N_KEY("Extrudes every face of the input mesh along its own normal by Distance, with Inset shrinking each face first.") },
         { "Wireframe", I18N_KEY("Replaces solid faces with a wireframe tube running along each edge, at a chosen Thickness.") },
         { "Triangulate", I18N_KEY("Re-triangulates the mesh; Jitter randomizes how each face is split, for a more organic, less uniform look.") },
         { "Normals", I18N_KEY("Recomputes vertex normals - 'flat shade' gives hard per-face edges instead of smooth shading, 'flip' inverts which way every face points.") },
         { "Explode", I18N_KEY("Pushes each face outward from the mesh's centre along its own normal, by Amount, randomized per-face by Seed.") },
         { "Twist", I18N_KEY("Twists the mesh, or a cloud's points, around a chosen Axis by Angle - the further a point is along that axis, the more it rotates. On GPU points it runs on the GPU.") },
         { "Smooth", I18N_KEY("Iteratively averages each vertex toward its neighbours (a Laplacian smooth) - Iterations and Strength control how much it relaxes. On a low-poly mesh like a Cube there's no extra geometry between the corners to round out, so raise Pre-subdivide first to see rounded edges.") },
         { "Mirror", I18N_KEY("Mirrors the mesh across a plane perpendicular to a chosen Axis, at a given plane offset. 'keep original' keeps the source geometry too, 'weld seam' merges the two halves where they meet.") },
         { "Screw", I18N_KEY("Sweeps the input profile around an Axis in a helical path - Steps sets resolution, Turns the number of revolutions, Rise/turn the pitch, Radius offsets the sweep outward.") },
         { "Select", I18N_KEY("Marks a subset of faces - by index range, position along an axis, normal direction, random chance, or within a radius - for downstream ops (Delete Selected / Transform Selected / Extrude Selected) to act on. Invert flips the selection, 'add to selection' unions with whatever was already selected.") },
         { "Delete Selected", I18N_KEY("Deletes the faces marked by an upstream Select op - or, with 'keep selected instead', deletes everything else and keeps only the selection.") },
         { "Delete", I18N_KEY("Deletes the faces marked by an upstream Select op, or all faces with selection-only off. With 'keep selected instead' it keeps the selection and deletes the rest. After an Instance on Points it drops whole instances instead of faces.") },
         { "Transform Selected", I18N_KEY("Moves, rotates and scales only the faces marked by an upstream Select op, optionally sliding them along their own normals instead of a fixed direction.") },
         { "Extrude Selected", I18N_KEY("Extrudes only the faces marked by an upstream Select op along their own normals, by Distance, with Inset.") },

         // ---------------- Point distribution / vertex (3D) ----------------
         { "Distribute Points on Faces", I18N_KEY("Scatters points across the input mesh's surface, area-weighted so large faces get proportionally more - even coverage, unlike Mesh to Points, which walks the vertex list and therefore clumps wherever the topology does (a UV Sphere's poles). Density sets how many; 'method' chooses plain Random or Poisson (blue-noise, honouring Min Distance so no two points crowd together).") },
         { "Distribute Points in Grid", I18N_KEY("Generates a flat rectangular lattice of points from nothing - no geometry input. Count X/Y and Spacing X/Y set the grid, Jitter randomises each point off its cell centre. Ordering matches Image to Points exactly (row-major, cell-centre UV), so a grid and an Image to Points at the same counts line up point-for-point.") },
         { "Curve Ops", I18N_KEY("Curve in, curve out. Resample spaces points evenly along the length, Simplify drops points that barely change the shape (within 'tolerance'), Smooth relaxes corners while the ends stay put, Offset draws a parallel curve at a signed distance in the XY plane with round outer corners. The result can still drive a Path and shows as a thin tube.") },
         { "Edit Mesh", I18N_KEY("Holds Edit Mode edits made in the 3D View: press Open in 3D View, or select the item and press Tab. 1/2/3 pick points, edges or faces; G, R and S move, rotate and scale the selection; E extrudes, I insets, X deletes. The edits replay on the input, so they follow an upstream change that keeps the shape in place: raise a Cube's detail and a picked face stays the whole face, a moved point stays a smooth bump of the same reach. A selection with nothing near it is skipped and the node warns.") },
         { "Sculpt", I18N_KEY("Holds a sculpt painted in the 3D View: press Open in 3D View, or select the item and press Ctrl+Tab (or the brush chip). Amount blends it in, so an LFO or audio can drive it; level subdivides the input first. Chain Sculpt nodes to layer sculpts. Patch any 2D node into brush and each dab takes its shape: bright moves, dark holds. If the input's points change, the sculpt stops applying until they come back or it is cleared.") },
         { "Bake", I18N_KEY("Geometry in, image out: the mesh drawn in its own UV space. AO, curvature, position, normal or thickness, so the image can go through any 2D effect and back into a Material map. Sculpt bakes an upstream Sculpt node into a normal map for the unsculpted mesh: put Bake after the Sculpt, then feed the image to the Material's normal map on the mesh before it. Needs UVs (Model 3D, primitives, or UV Project). Bakes again when the mesh changes.") },
         { "Delaunay Mesh", I18N_KEY("Point cloud in (a mesh is flagged red and ignored; use Mesh to Points first), triangulated surface out. Use it to turn a scatter into a terrain or low-poly surface. Points are projected onto the chosen plane, joined into Delaunay triangles (no sliver-prone long edges), and lifted back to their real 3D positions, so a scatter with height becomes a terrain. 'max points' thins very large clouds.") },
         { "Voronoi Cells", I18N_KEY("Point cloud in (a mesh is flagged red and ignored), one polygon cell per point out, for cracked-glass, cell and fracture looks: every cell is the region closer to its point than to any other. Points on the outer hull have unbounded cells and are skipped. 'inset' pulls each cell toward its point to leave gaps between them.") },
         { "Points to Vertices", I18N_KEY("Point cloud in, mesh out: one vertex per point, with no edges or faces. This is the bridge that lets a cloud (Particle System, a Distribute node, Image to Points) re-enter the mesh operators that only know how to walk a Mesh. 'alive only' skips dead particles.") },
         { "Armature", I18N_KEY("Bends any geometry with a chain of bones along an axis or the path curve. Curl, twist and wave bend it; Open in 3D View enters Pose mode, where IK works on it too, and W paints the weights ([ ] size, Ctrl removes).") },
         { "Sweep", I18N_KEY("Carries a profile curve along a path curve to make a surface: pipes, rails, rims, cables, ribbons. Patch the shape into the first pin and the route into the second; with no profile it sweeps a round one, so a path alone gives a tube. The profile does not spin where the path bends. Start and End scale taper it, Twist turns it along the way, and Caps closes the ends of a closed profile on an open path. A closed profile on a closed path is a watertight ring.") },
         { "Revolve", I18N_KEY("Spins a profile curve around the X, Y or Z axis to make a surface of revolution: vases, bowls, rings, wine glasses, columns. Draw half the outline (a Curve works well) and set the axis it turns about. A closed profile turned all the way round is a solid; a part-turn is closed with flat caps when Caps is on; an open profile gives an open shell. Segments sets how smooth the turn is.") },
         { "Proximity Lines", I18N_KEY("Joins points that are closer than Radius with thin lines (plexus and constellation looks). Point cloud in, mesh of lines out. Max per point and Max lines keep a dense cloud from turning solid; each pair is drawn once, nearest first. Thickness is the line radius. Lines take their colour from the points when the points have colour.") },
         { "Point Trails", I18N_KEY("Draws where each point has been: points in, a mesh of tails out, so Particle System -> Point Trails -> Render 3D gives comet tails you can fly the camera through. Length is how many past positions each tail keeps; Sample every takes only every Nth frame, for longer tails at the same cost. Width is the head's thickness, Taper thins the tail and Fade darkens it. Colour comes from the points or a head-to-tail gradient. Match by Particle ID starts a new tail when a particle is reborn; Index follows each point whatever happens. Tails freeze while the input stops moving; Clear starts them over. It draws only the tails, not the points themselves: patch the source into Render 3D as well as into Point Trails to see both. It needs points that move (a Particle System, or a cloud you animate); a still cloud leaves no tails.") },
         { "Merge by Distance", I18N_KEY("Welds vertices closer together than Threshold into one - the cleanup pass that makes a scatter or conversion result usable, closing seams a conversion left behind. Pushed to a large radius it collapses the geometry outright, which is sometimes the point.") },
         { "Set Vertex Color", I18N_KEY("Writes per-element colour - vertex colours on a mesh, per-particle colour on a point cloud, whichever the input actually carries. 'source' picks where the colour comes from: a Flat colour, a two-colour Ramp, Random per element, a patched texture sampled at each element's UV, or a patched Palette node's swatches (offset steps which swatch starts the run). Nothing downstream has to know which - Render 3D reads whatever ended up there.") },

         // ---------------- Audio-reactive geometry / texture ----------------
         { "Audio Displacement", I18N_KEY("Deforms a geometry input using live audio patched into its second pin - five modes, each a different physical reading of the same signal: Normal Waveform pushes each vertex along its own normal by the oscilloscope trace, Spectral Bands maps the FFT across the X/U axis, Acoustic Ripples sends concentric waves out from the centre, Cymatics (Chladni) solves the standing-wave modal pattern for mode numbers m/n (the classic salt-on-a-plate figures), and Directional Axis pushes along a fixed local X/Y/Z. Attack/decay shape how fast the surface answers; Subdivide adds the resolution a displacement needs to be visible at all.") },
         { "Audio Ribbon", I18N_KEY("Turns audio into a 3D mesh in the most literal way available: the waveform extruded as a flat ribbon through space, Segments points wide, with width/height scale and its own transform. Smoothing damps the trace between frames so it reads as a surface rather than a flicker. Takes audio on its own pin - it is a geometry source, so it goes into Render 3D, not into Audio Out.") },
         { "Audio Texture", I18N_KEY("Renders incoming audio as an image, so every image node in the app becomes an audio visualiser: Waveform draws the oscilloscope trace, Spectrum the FFT magnitude across a chosen window size. gain scales the drawn amplitude, smoothing damps it between frames. Distinct from Audio Analyze, which produces numbers for modulation - this produces pixels.") },

         // ---------------- Audio routing (Utility) ----------------
         { "Audio Out", I18N_KEY("The terminal node for audio, the counterpart of Output for images: whatever is patched in is summed into the selected output device. It has no processing of its own and no output pin. Two cables into one Audio Out is refused on purpose - route them through a Mixer instead, which is the only node in the app that sums audio. With several Audio Outs, plugin delay is compensated between them so they land together; press live to opt this one out when you are playing through it and want the lowest delay.") },
         { "Mixer", I18N_KEY("The only node that sums audio - every other audio input pin takes exactly one cable, so any time two signals have to meet, they meet here. Four to eight slots, each with its own gain, pan, mute and solo, summed to one output. The Mixer panel (Shift+L) shows every Mixer that feeds an Audio Out as a console: inserts and sends per strip, right-click a strip name to group, ungroup or move it, and the master strip reads true peak and loudness (momentary, short-term, integrated; click the readout to reset). Render in the panel header records the console to a file: Live records what plays for a set length plus a tail, Fast renders the same take offline, quicker than real time. Fast can't render live inputs (camera, MIDI, audio in). Files are named from a template ({patch} {take} {date} {time}) and never overwrite.") },
         { "Spatial Mixer", I18N_KEY("Mixes audio in 3D for headphones and plays it straight to the output (no output pin; it also records its own WAV/FLAC, 16 or 24 bit, always facing front): each input is a dot around a head, and its angle, distance and height (scroll on a dot) change how it is heard. Drop a cable on the empty + pin to add a source; alt-drag a dot for its level; H pins a source in front of your head. Ears use a measured dummy-head set (MIT KEMAR) or a spherical-head model; a limiter holds -1 dB and the meter shows loudness. Head tracking (AirPods Pro/Max etc.) works on macOS 14+ only and turns the room with your head; elsewhere the head stays fixed.") },
         { "Splitter", I18N_KEY("The explicit fan-out point for audio: an ordinary audio output feeds exactly one destination, so sending one signal to several places needs this node. Its own output is the one exempt from that rule. In copy mode it is a plain copy. Set bands to 2, 3 or 4 and the pins become frequency bands, low to high, split by Linkwitz-Riley crossovers at split1-3; the bands add back up to the input with a flat response, so you can process each band on its own and mix them again.") },
         { "Gain", I18N_KEY("A single gain stage in dB, with a level meter - the simplest audio utility there is. Reach for it to trim a source before a Mixer, or to set up a clean level for something that has no output volume of its own.") },
         { "Blend Audio", I18N_KEY("A two-input crossfader: blend 0 is A only, 1 is B only, 0.5 an equal-power centre. Not a second place to sum two signals (that's Mixer) - it picks a point between them, and its blend knob has a modulation pin, so an LFO or Macro can sweep the crossfade.") },
         { "Audio Meter", I18N_KEY("A stereo level meter: separate L and R bars on a shared -60 to +3 dBFS scale, each showing RMS (solid) inside peak (faint), a peak-hold line, and the channel's highest peak as a number on top, which turns red once that channel has reached 0 dBFS. Audio passes through unchanged. It measures whatever its input is patched to even with its output left unconnected, so it can hang off any cable as a tap. Click the meter to clear the peak numbers, holds and clip.") },

         // ---------------- Synths ----------------
         { "Granular", I18N_KEY("A granular synthesizer: it dissects a loaded sample (or audio recorded through its own 'record in' pin) into micro-grains and re-emits them - grain length and density set the texture, position/scan set where in the sample the grain cloud reads from, and freeze pins it there. The four random controls (position spray, length, pitch, pan) plus reverse probability are what turn a sample into a cloud rather than a stutter. Drag the waveform's edge handles to trim start/end; the grain dots on the display are the live emission.") },
         { "PaulStretch", I18N_KEY("Extreme time-stretching - the PaulStretch algorithm, built for stretch factors where a few seconds becomes minutes of evolving ambient texture rather than a recognisable sample. Large-window FFT with phase randomisation is what keeps it smooth instead of stuttery: at phase randomisation 1 the result is pure texture, lower values keep more of the original's transient character. Also offers spectral pitch shift, frequency shift and unison detune. Load a file or record into its 'record in' pin.") },
         { "Spectral Synth", I18N_KEY("Image-to-sound additive resynthesis, in the MetaSynth tradition: any image, glyph, drawing or live video patched in is read as a spectrogram and rebuilt out of 64-256 sine partials. X is time (the scan axis), Y is frequency (linear or logarithmic, between min/max Hz), brightness is amplitude, and in Hue-Pan colour mode the hue becomes stereo position. The scan can sync to the transport at a note division, free-run at its own speed, or be scrubbed by hand with position - and with a note cable connected it transposes polyphonically.") },
         { "Wave Terrain", I18N_KEY("Wave terrain synthesis: an image patched in is read as a height field z = T(u,v), and the oscillator's waveform is whatever a closed orbit traced across that terrain reads back. Orbit type/centre/radius/ratio decide the path, so moving the orbit is a timbre control rather than a pitch one - and because the terrain is an ordinary image input, a Noise, Draw, Video or Reaction Diffusion node upstream reshapes the sound live. Each cycle is band-limited through a 10-level mip pyramid, so it stays alias-free however sharp the source image is.") },
         { "Metallic", I18N_KEY("A physical-modelling synth for struck and plucked metal - bells, gongs, bars, plates, chimes, tines and strings - via extended Karplus-Strong waveguides and inharmonic modal resonator banks. 'material' picks the model, transient how hard it is struck, decay how long it rings, stiffness how inharmonic the partials are (which is what separates a bell from a string). Polyphonic with a note cable connected, free-running at 'frequency' when unpatched.") },
         { "Field Notes", I18N_KEY("A note node whose body is a Field script. The script runs per sample against the transport beat; note(pitch, vel, len) inside an if sends a note out (len in beats, 0 holds as long as the incoming note). tick(div) fires on each beat division, deg(d) is a scale degree under Root/Scale, rand() is 0..1. Wire it into any synth or MIDI-out. publish scalar output adds a modulator pin carrying whatever publish holds. Boxes opens it in the Field Patcher.") },
         { "Field Synth", I18N_KEY("A polyphonic synthesizer whose voice is a Field kernel you write yourself, compiled to a sample-domain register machine - the note-driven counterpart of Field Effect. `state` declares per-voice memory, `param` exposes a modulatable knob, and the kernel runs once per sample per voice, on the audio thread. maxVoices caps the polyphony; presets are complete starting kernels.") },

         // ---------------- Macros ----------------
         // One family, one shape: a hand control whose only output is a
         // modulator, meant to be dragged onto other nodes' modulation pins.
         { "Macro Slider", I18N_KEY("A named fader exposed as a modulator - drag its output onto any slider's modulation pin to drive that parameter by hand. The plain 0..1 member of the Macro family; use Macro Knob when you want a response curve and invert as well.") },
         { "Macro Bipolar Knob", I18N_KEY("A centre-detent knob running -1 to +1, exposed as a modulator - the right control for anything that has a natural middle (pan, detune, tilt). Its 0..1 output puts the detent at exactly 0.5, which is also where a bipolar modulation binding reads as 'no modulation'.") },
         { "Macro Toggle", I18N_KEY("A latching on/off switch exposed as a modulator: output is exactly 0.0 or 1.0, nothing in between. Useful for driving a mode/enable parameter, or for gating another modulator through a Math node's multiply.") },
         { "Macro Trigger", I18N_KEY("A momentary pad: output is 1.0 while pressed and 0.0 the moment it is released, with a visible flash on the press. Reach for it to fire something that responds to an edge - a Feedback burst, an envelope, a Resynthesize step - rather than to hold a value.") },
         { "Macro NumBox", I18N_KEY("A number box with drag-to-scrub and direct typing, over a range and step you set yourself - for when the value matters as a number (a count, a Hz figure, a bar length) and a 0..1 slider would be the wrong instrument.") },
         { "Macro Radio Selector", I18N_KEY("A multiple-choice selector emitting one discrete step per option - the control to use for a dropdown-shaped parameter (a mode, a waveform, a preset index), where a continuous slider would land between valid values. 'count' sets how many options.") },
         { "Macro Step Gate", I18N_KEY("An 8-step gate that advances on the transport at rateBeats - a rhythm you draw rather than a curve. The output is the current step's on/off state, so it is the Macro family's answer to 'make this parameter pulse in time' without wiring an LFO and a Compare.") },

         // ---------------- MIDI / conversion modulators ----------------
         { "MIDI CC", I18N_KEY("Binds one physical control on a MIDI controller - a knob, fader or pad - and reports its position as a modulator. Press Learn and move the control; the node remembers that channel + controller number and polls only that binding. low/high remap the output range and invert flips it. Works with any class-compliant USB MIDI controller, since it only ever reads generic Control Change / Note On messages. You rarely need to add this node by hand: right-click any parameter, choose MIDI learn, and move a control - this node is created (or reused if that control already has one) and bound to the parameter over its full range. Only one MIDI learn runs at a time; starting another cancels the first, and Esc cancels.") },
         { "MIDI Trigger", I18N_KEY("The pad counterpart of MIDI CC: it fires a decaying 0..1 pulse whenever one specific MIDI note is hit, then sits at 0. A pad hit is an event rather than a position, so this spikes and decays over 'hold' seconds the way Audio Analyze's onset output does, instead of holding a live value. Velocity sensitivity scales the spike by how hard the pad was struck.") },
         { "Note to CV", I18N_KEY("Converts a note stream's pitch into a modulator, so which note is playing can drive any parameter - a filter cutoff, a warp amount, pan. It is a pitch tracker, not an envelope: it holds the last note's pitch on release rather than falling back toward 0 (that's Envelope's job). rangeLow/High set which note range maps onto the full 0..1 span, glide smooths the jump between notes.") },
         { "Velocity to CV", I18N_KEY("Converts how hard each note is played into a modulator (its 0..1 velocity), so touch can drive any parameter - brightness, pan, a filter opening on accents. It holds the last note's velocity through release. range low/high pick which velocities map onto the full 0..1 span (swap them to invert). The pitch counterpart is Note to CV.") },
         { "CV Recorder", I18N_KEY("Records any modulator patched into its input and plays it back. Press Rec to capture (live input passes through while recording), press Rec again to stop and it starts looping straight away. speed is the playback rate - 2x plays the take twice as fast - and low/high map the take onto an output range. Takes are timed in beats, so they follow the tempo and pause with the transport (up to 64 beats), and they are saved with the patch. With nothing patched in, it records its own in knob, so you can perform a gesture by hand.") },
         { "Audio to CV", I18N_KEY("Converts audio into a modulator through an amplitude follower - Peak or RMS detection with its own attack and release. The lightweight, single-output counterpart of Audio Analyze: reach for this when all you want is 'this parameter follows how loud that is', and for Audio Analyze when you want bands, onsets and a passthrough.") },
         { "Invert", I18N_KEY("Mirrors a modulator around the midpoint of a low/high window, so what was at the top of the range lands at the bottom. Deliberately not a flat 1-v, which is why it still does the right thing when fed something already outside 0..1 - an unclamped Math output, for instance.") },
         { "Mod Depth", I18N_KEY("Scales how much of a modulator's swing reaches its destination, without having to know anything about the destination. Because a modulation binding overrides the knob outright, 'depth' collapses the signal toward 0.5 rather than adding a fraction on top: at 0 the destination sits at its own mid-range and the modulator has no say, at 1 the source passes through unchanged. Negative depth inverts, so one knob covers how much and which direction.") },

         // ---------------- Notes ----------------
         { "Note Switcher", I18N_KEY("Cycles between up to four connected note inputs every N beats or seconds, or pins to one slot with 'manual' - the note-cable counterpart of Switcher (2D) and Switcher 3D. When the active slot changes, new note-ons come only from the new slot, while notes already held on the old one still get their note-offs passed through, so nothing hangs.") },
         { "Note Strum", I18N_KEY("Spreads the notes of a chord across time instead of firing them together - strumMs per voice, in ascending pitch order, with each note's original gate length preserved. One knob: at 0 it is a passthrough, and the further up it goes the more the chord reads as strummed rather than struck.") },

         // ---------------- Source / capture ----------------
#if defined(_WIN32)
         { "Video In", I18N_KEY("Captures a live camera as an image source - built-in, USB webcams and capture devices, through Media Foundation. 'mirror' flips it horizontally, which is usually what you want for a front-facing camera; 'resolution' picks the capture format. Windows will ask for camera permission the first time this node cooks, so it stays idle until it is actually in a patch.") },
#elif defined(__linux__)
         { "Video In", I18N_KEY("Captures a live camera as an image source via V4L2 - built-in, USB webcams and capture devices. 'mirror' flips it horizontally, which is usually what you want for a front-facing camera; 'resolution' picks the capture format. The device is opened the first time this node cooks, so it stays idle until it is actually in a patch.") },
#else
         { "Video In", I18N_KEY("Captures a live camera as an image source - the built-in camera, external USB webcams, and Continuity Camera (an iPhone used as a webcam). 'mirror' flips it horizontally, which is usually what you want for a front-facing camera; 'resolution' picks the capture format. macOS will prompt for camera permission the first time this node cooks, so it stays idle until it is actually in a patch.") },
#endif
#if defined(_WIN32)
         { "Syphon In", I18N_KEY("Receives real-time video from another Windows application over Spout2 - Resolume, OBS, TouchDesigner, MadMapper, Unreal, Unity - as a zero-copy shared GPU texture. Pick a sender from the list; it rescans periodically, so a sender that starts after this node does will appear.") },
#elif !defined(__APPLE__)
         { "Syphon In", I18N_KEY("Syphon/Spout texture sharing is not available on Linux, so this node has no sender to receive from and outputs a placeholder. Use Video In (V4L2) or a file source instead.") },
#else
         { "Syphon In", I18N_KEY("Receives real-time video from another macOS application over Syphon - Resolume, OBS, TouchDesigner, MadMapper, Unreal, Unity - as a zero-copy shared GPU texture (IOSurface). Pick a server from the list; it rescans periodically, so a server that starts after this node does will appear.") },
#endif
         { "NDI In", I18N_KEY("Receives any NDI video source on the network as an image - pick it from the list, which rescans in the background. Video only, no audio. Needs the free NDI runtime from ndi.video. NDI(R) is a registered trademark of Vizrt NDI AB.") },
         { "FieldPixel", I18N_KEY("Runs a Field kernel once per output pixel, on the GPU - write your own image generator or effect in Field instead of GLSL. `state` declares persistent per-pixel memory that survives to the next frame (which is what makes reaction-diffusion and trail effects expressible here), `param` exposes a modulatable knob, and extra input/output image pins can be declared by the kernel. width/height set the output resolution; presets are complete starting kernels.") },
         { "Sketch", I18N_KEY("Draws an image from a JavaScript sketch you write in the node - loops, arrays and recursion with a p5.js-style API (rect, circle, line, beginShape, push/pop, translate, rotate, text). param(\"name\", default, lo, hi) in the script becomes a knob you can modulate. A mistake shows its line number and the last working picture stays up. Drop an .svg on the canvas (or onto a Sketch) to animate it by id with svgSet, svgText, svgBox and svgDraw. No file or network access.") },
      };
      auto it = kText.find(typeName);
      return it != kText.end() ? it->second : nullptr;
   }


   // Every filter-table effect - see core/FilterDefs.cpp for the actual shader
   // each of these names drives. Keyed by the raw (lowercase, spaceless-ish)
   // FilterDef::name, which is what GraphNode::typeName actually holds for these.
   const char* FilterHelpText(const std::string& typeName)
   {
      static const std::unordered_map<std::string, const char*> kText = {
         { "gaussianblur", I18N_KEY("Blurs the image with a Gaussian-weighted kernel - a smooth, natural blur. Radius sets how far it samples; Quality Smooth samples every pixel for a cleaner result.") },
         { "boxblur", I18N_KEY("Blurs by averaging a flat square of neighbouring pixels - cheaper and blockier than Gaussian Blur. Radius sets the box size.") },
         { "motionblur", I18N_KEY("Smears the image along a straight line, like camera or subject motion. Angle sets the direction, Distance how far it smears.") },
         { "radialblur", I18N_KEY("Blurs outward from a centre point, like a zoom or spin blur. Amount sets the strength, Center X/Y the origin.") },
         { "unsharpmask", I18N_KEY("Unsharp mask: blurs a copy of the image and adds back the difference, exaggerating edges. Amount is the strength, Radius how wide an edge it reacts to.") },
         { "twirl", I18N_KEY("Rotates pixels increasingly the closer they are to a centre point, like a whirlpool. Angle is the twist amount, Radius how far it reaches.") },
         { "pinchpunch", I18N_KEY("Pulls pixels toward, or pushes them away from, a centre point. Amount above 1 punches outward, below 1 pinches inward.") },
         { "ripple", I18N_KEY("Displaces pixels outward from a centre in concentric waves. Amplitude is wave height, Wavelength the spacing, Phase animates it.") },
         { "pixelate", I18N_KEY("Chunks the image into flat colour blocks. Block Size sets how large each block is.") },
         { "addnoise", I18N_KEY("Adds random per-pixel grain, re-randomised every frame. Amount sets how strong it is.") },
         { "vignette", I18N_KEY("Darkens the image toward the edges, framing the centre. Radius and Softness shape the falloff, Center X/Y offsets it.") },
         { "transform", I18N_KEY("Translates, scales, rotates, and flips (horizontal/vertical) the whole image. Scale X/Y let you stretch non-uniformly on top of the overall Scale. Crop X/Y symmetrically crop the source in from each axis before the rest of the transform is applied.") },
         { "invert", I18N_KEY("Inverts every colour channel (alpha untouched) - a photographic negative. No parameters.") },
         { "posterize", I18N_KEY("Reduces the image to a fixed number of tonal Levels per channel, producing flat colour bands.") },
         { "dither", I18N_KEY("Reduces the image to a few Levels per channel like Posterize, but spreads the rounding error as a fixed pattern so gradients keep their tone instead of banding. Mode picks an ordered Bayer matrix (2, 4 or 8) or a noise pattern; Mix blends back toward the original.") },
         { "threshold", I18N_KEY("Converts to pure black or white based on luminance, split at Threshold.") },
         { "exposure", I18N_KEY("Multiplies brightness by powers of two, like a camera's exposure stop (compare Levels' linear/gamma remap).") },
         { "bloom", I18N_KEY("Isolates pixels above a brightness Threshold, blurs them outward by Radius, and adds the glow back at Intensity - classic HDR-style bloom.") },
         { "diffuseglow", I18N_KEY("Screens a blurred copy of the whole image back over itself, glowing everything rather than just bright spots (compare Bloom, which is threshold-based).") },
         { "glitch", I18N_KEY("Six glitch algorithms behind one 'kind' dropdown: Slice Shift (blocky RGB-split rows), RGB Shift, Scanlines, Blocks (jittered tiles), Wave, and Datamosh (sliced/shuffled rows with colour smear). Amount/Detail control strength/scale, Speed animates it, Seed reseeds the randomness.") },
         { "lensdistortion", I18N_KEY("Simulates a camera lens: Barrel bows the image in or out, Chromatic separates the colour channels' distortion for fringing, Zoom scales the result.") },
         { "displace", I18N_KEY("Offsets each pixel using a second patched-in image's red/green channels as a displacement map, or a built-in animated wave if nothing is patched. Map Scale tiles the map.") },
         { "liquify", I18N_KEY("Flows pixels around using animated Perlin-style noise, like a liquid warp. Scale sets the flow's feature size, Speed animates it.") },
         { "symmetry", I18N_KEY("Mirrors the image about the X axis, Y axis, or both, from a chosen centre point. Flip additionally reverses the whole image before mirroring.") },
         { "kaleidoscope", I18N_KEY("Slices the image into angular Segments around a centre and mirrors each one, kaleidoscope-style. Rotation spins the pattern, Zoom scales it.") },
         { "mirror tile", I18N_KEY("Tiles the image and alternately mirrors each tile so the edges line up seamlessly, unlike a plain repeat. Tiles sets how many repeats.") },
         { "crystallize", I18N_KEY("Breaks the image into crystal-like cells around randomly placed seeds; each cell takes the colour at its seed. Cell Size sets how big they are.") },
         { "facet", I18N_KEY("Groups similar neighbouring pixels into flat patches of one colour, so the image looks hand-painted with blocks. No settings.") },
         { "fragment", I18N_KEY("Averages four copies of the image offset up, down, left and right by Distance, giving a shaky double-exposure look.") },
         { "mezzotint", I18N_KEY("Turns each colour channel into full-on or full-off pixels against a random screen. Type picks dots, lines or strokes of different sizes.") },
         { "pointillize", I18N_KEY("Paints the image as round jittered dots of its own colour over the Background colour. Cell Size sets the dot spacing.") },
         { "diffuse", I18N_KEY("Swaps each pixel with a random neighbour within Radius, so edges look grainy. Darken Only and Lighten Only keep only swaps that darken or lighten.") },
         { "extrude", I18N_KEY("Cuts the image into Blocks or Pyramids lit from the top left, so it looks pushed out in 3D. Size sets the block width, Depth the side bevel.") },
         { "oil paint", I18N_KEY("Flattens the image into brush-like patches (Stylization sets their size), then lights the strokes' relief with Shine from Angle.") },
         { "tiles", I18N_KEY("Cuts the image into a grid of tiles, each nudged by a random Offset. Fill chooses what shows in the gaps: a colour, the inverse, the original or nothing.") },
         { "trace contour", I18N_KEY("Draws thin lines, per colour channel, where the brightness crosses Level. Edge picks the lower or upper side of the crossing.") },
         { "wind streaks", I18N_KEY("Streaks bright edges sideways like wind. Method: Wind (short), Blast (long) or Stagger (varies per row). Direction sets where the wind comes from.") },
         { "tilt shift", I18N_KEY("Keeps a band across the picture sharp and blurs outside it, like a tilt-shift lens. Center Y and Angle place the band, Focus and Transition size it.") },
         { "iris blur", I18N_KEY("Keeps an ellipse sharp and blurs outside it. Center and Radius place the ellipse; Feather sets how gently the blur starts.") },
         { "spin blur", I18N_KEY("Blurs in circles around a centre, like a spinning wheel. Angle sets how far it spins; Radius and Feather limit it to an ellipse.") },
         { "field blur", I18N_KEY("Two pins, A and B, each with its own blur amount; the blur blends between them across the picture.") },
         { "path blur", I18N_KEY("Motion blur along a curved path. Length and Angle set the stroke, Bend bows it.") },
         { "smart blur", I18N_KEY("Blurs only neighbours whose brightness is within Threshold, so edges stay crisp. Edge Only draws the edges in white on black; Edge Overlay draws them over the image.") },
         { "shape blur", I18N_KEY("A blur whose kernel is a shape (circle, hexagon, star, heart or square), like the bokeh of a lens. Radius sets its size.") },
         { "zigzag", I18N_KEY("Ripples the image outward from a centre. Style turns pixels around it, pushes them out, or both (pond ripples). Ridges sets how many rings.") },
         { "reduce noise", I18N_KEY("Smooths brightness noise only between similar pixels (Preserve Details keeps edges), averages away colour noise, then sharpens lightly.") },
         { "hsb hsl", I18N_KEY("Rewrites the image's RGB channels as hue, saturation and brightness (or lightness), or converts such channels back to RGB.") },
         { "fibers", I18N_KEY("Renders woven fibres between the Foreground and Background colours. Variance sets their spread, Strength their length, Seed the pattern.") },
         { "lens flare", I18N_KEY("Adds a camera flare at a point: a hot core, rays, a halo and ghosts toward the centre. Lens picks the flare style; Brightness its strength.") },
         { "relight", I18N_KEY("Relights a photo: its shading is read from a blur of its brightness and replaced by a lamp from Angle and Elevation. Ambient is the base light, Warmth tints the lamp, Softness sets the shading scale.") },
         { "lighting effects", I18N_KEY("Lights the image with a Point, Spot or Infinite light, reading its brightness as bumps. Gloss adds a shine, Ambience the base light.") },
         { "chroma key", I18N_KEY("Removes a chosen Key Colour (green/blue-screen style), matched in a brightness-independent colour space. Tolerance/Softness shape the edge, Spill Removal desaturates colour-cast fringes, 'show: Matte' previews the alpha instead of the keyed result.") },
         { "luma key", I18N_KEY("Keys out a brightness range (Low-High) instead of a colour, with Softness at the edges and Invert to flip which range is kept. 'show: Matte' previews the alpha.") },
         { "crop", I18N_KEY("Crops in from each edge (Left/Right/Top/Bottom). 'outside' chooses what happens to the cropped-away area: stays transparent, the kept region zooms to fill the frame, or gets replaced with a Fill colour.") },
         { "emboss", I18N_KEY("Turns edges into a relief/bump look by differencing the image against itself offset along Angle/Distance. 'style: Over colour' keeps the original colours and adds the emboss on top; 'Grey' replaces the image with a flat emboss.") },
         { "normal map", I18N_KEY("Derives a tangent-space normal map from the image's luminance treated as a height field, for use as a bump/normal input elsewhere. 'output' can show the raw Normals, the source Height, or the gradient's Slope instead.") },
         { "convolve", I18N_KEY("A user-editable 3x3 convolution kernel (k11-k33) - blur, sharpen, edge-detect and emboss are all just different numbers in this grid. Divisor and Bias adjust the result, Spread scales the sample distance, Mix blends with the original.") },
         { "lookup", I18N_KEY("Recolors using a second patched-in image as a 1D palette strip - this pixel's Luminance (or a chosen channel) indexes across it. Offset shifts the index, Mix blends with the original.") },
         { "halftone", I18N_KEY("Renders the image as a dot pattern like offset printing. Scale sets dot density, Angle rotates the dot grid, 'style: Colour' uses three angled CMY-style dot layers instead of one greyscale layer.") },
         { "edge sobel", I18N_KEY("Classic Sobel edge detection: outputs the gradient magnitude as greyscale edges. Invert flips black and white.") },
         { "edge outline", I18N_KEY("Detects edges via a luminance gradient and draws them as flat-Colour outlines at a chosen Thickness and Threshold, over the original image.") },
         { "lut", I18N_KEY("Grades the image through a second patched-in HALD/strip LUT image - an N x N-sliced colour cube encoded as a flat strip. LUT Size must match the LUT image's slice count, Mix blends with the original.") },
         { "gradientmap", I18N_KEY("Remaps luminance onto a two-colour gradient (Shadow to Highlight), Photoshop Gradient Map-style. Mix blends with the original colour.") },
         { "color adjustments", I18N_KEY("All-in-one grading chain: Brightness/Contrast, Levels, Colour Balance, HSL, Vibrance, Tone Shaper (lift/gamma/gain-style S-curve), Channel Mixer, then an optional Black & White stage - so a common grade doesn't need eight separate nodes wired in series.") },
         { "outerglow", I18N_KEY("Adds a soft glow of a chosen Colour around the image's alpha edge, blurred outward. Amount controls strength.") },
         { "coloroverlay", I18N_KEY("Flat-tints the image toward a chosen Colour at a given Opacity.") },
         { "dropshadow", I18N_KEY("Offsets a blurred copy of the image's alpha behind it as a shadow, in a chosen Colour, Offset X/Y and Opacity.") },

         // ---------------- Alpha / opacity operators ----------------
         // The one filter family that edits an existing alpha channel rather
         // than producing a new one (that's Chroma Key / Luma Key's job).
         { "show alpha", I18N_KEY("Shows the alpha channel as a greyscale image, fully opaque - white is solid, black is transparent. A viewer, not an edit: it replaces the colour so you can see the matte a key produced, and is usually the first thing to reach for when a composite is going wrong.") },
         { "opacity", I18N_KEY("Scales the whole image's existing alpha by Opacity - a uniform fade that keeps the colour untouched. Unlike Color Overlay, nothing is tinted; unlike a Blend's opacity, the transparency is baked into the image and travels with it down the chain.") },
         { "set alpha", I18N_KEY("Replaces the alpha channel outright with the luminance of a second patched-in image - hand-drawn mattes, a Shape, a Ramp, or another branch's 'show alpha' output. With nothing patched into the second input the image is forced fully opaque instead.") },
         { "alpha invert", I18N_KEY("Swaps transparent for solid and back (alpha = 1 - alpha), leaving the colour alone - the 'invert matte' switch a key would otherwise need a second node to get.") },
         { "alpha from luma", I18N_KEY("Derives a new alpha channel from the image's own brightness, so a black background becomes transparent with nothing to key against. 'invert' flips which end is solid, for a white-on-black source.") },
         { "alpha levels", I18N_KEY("The Levels remap applied to the alpha channel only: Low/High clamp and normalise the matte's range (choking a soft edge tighter or spreading it wider) and Gamma bends the falloff between them. The go-to cleanup pass after Chroma Key or Alpha from Luma.") },
         { "premultiply", I18N_KEY("Converts between premultiplied alpha (colour already scaled by its own alpha) and straight alpha. Only reach for this when something looks wrong at the edges: dark fringing on a composite usually means straight alpha needs premultiplying, bright halos the reverse.") },
      };
      auto it = kText.find(typeName);
      return it != kText.end() ? it->second : nullptr;
   }


   // The twenty 2D vector primitives spawned from ShapeNode::ShapeNames() (see
   // nodes/ShapeNode.cpp) - all one shader/class, told apart only by this text
   // since their on-node params are the shared fill/stroke/feather/background set.
   const char* ShapeHelpText(const std::string& typeName)
   {
      static const std::unordered_map<std::string, const char*> kText = {
         { "Circle", I18N_KEY("A filled/stroked circle - one of the Shape vector primitives, with size, feather, stroke and background controls.") },
         { "Ellipse", I18N_KEY("A filled/stroked ellipse - Aspect stretches it from a circle.") },
         { "Rectangle", I18N_KEY("A filled/stroked rectangle, with an optional corner radius.") },
         { "Rounded Rect", I18N_KEY("A rectangle with rounded corners - like Rectangle but with the corner radius exposed as its own control.") },
         { "Triangle", I18N_KEY("A filled/stroked equilateral-style triangle.") },
         { "Polygon", I18N_KEY("A regular polygon - Sides sets how many.") },
         { "Star", I18N_KEY("A star with adjustable point count (Sides) and Inner Ratio for how deep the points cut in.") },
         { "Ring", I18N_KEY("A donut / annulus - a circle with a hole; corner/thick controls the ring's thickness.") },
         { "Cross", I18N_KEY("A plus-sign / cross shape.") },
         { "Line", I18N_KEY("A straight stroked line, without a fill interior.") },
         { "Hexagon", I18N_KEY("A six-sided regular polygon (a Polygon preset with Sides fixed to 6).") },
         { "Heart", I18N_KEY("A heart-shaped outline.") },
         { "Arrow", I18N_KEY("An arrow shape - direction follows the Rotation control.") },
         { "Crescent", I18N_KEY("A crescent-moon shape - two overlapping circles subtracted from each other.") },
         { "Gear", I18N_KEY("A cogwheel silhouette - Sides sets tooth count.") },
         { "Superellipse", I18N_KEY("A 'squircle' - a shape between a rectangle and an ellipse, tunable via Inner Ratio.") },
         { "Pie", I18N_KEY("A circular wedge / pie-slice - Inner Ratio controls how much of the circle is cut away.") },
         { "Teardrop", I18N_KEY("A teardrop / droplet outline.") },
         { "Chevron", I18N_KEY("An angled bracket / chevron shape.") },
         { "Blob", I18N_KEY("An organic, wobbly rounded shape - randomised per Seed-like controls rather than a precise geometric primitive.") },
      };
      auto it = kText.find(typeName);
      return it != kText.end() ? it->second : nullptr;
   }


   // The twenty-four 3D primitives spawned from GeometryNode::ShapeNames() (see
   // nodes/Geometry3DNodes.cpp) - one class/shader, told apart by this text since
   // their on-node params are the shared sides/tube/material set from DrawGeometryParams.
   const char* Geometry3DHelpText(const std::string& typeName)
   {
      static const std::unordered_map<std::string, const char*> kText = {
         { "Plane", I18N_KEY("A flat subdivided plane - one of the Geometry 3D primitives.") },
         { "Cube", I18N_KEY("A subdivided cube/box.") },
         { "Sphere", I18N_KEY("A UV sphere - latitude/longitude subdivision.") },
         { "Icosphere", I18N_KEY("A sphere built from subdivided triangles (an icosahedron refined outward) - more even triangle distribution than a UV Sphere.") },
         { "Torus", I18N_KEY("A ring/donut solid - 'tube' sets the tube radius relative to the overall ring.") },
         { "Cylinder", I18N_KEY("A cylinder - Sides sets how many-sided (low values give a prism).") },
         { "Cone", I18N_KEY("A cone - Sides sets how many-sided.") },
         { "Torus Knot", I18N_KEY("A knotted torus - a tube swept along a (p,q) knot path rather than a plain circle.") },
         { "Capsule", I18N_KEY("A cylinder with hemispherical caps - 'tube' sets the cap/body radius.") },
         { "Tube", I18N_KEY("A hollow cylinder - 'tube' sets the wall's inner radius.") },
         { "Pyramid", I18N_KEY("A pyramid - Sides sets the base's side count (4 = classic square pyramid).") },
         { "Prism", I18N_KEY("A prism - an extruded polygon with Sides sides.") },
         { "Helix", I18N_KEY("A helical tube spiraling around an axis - 'tube' sets the tube's radius.") },
         { "Supershape", I18N_KEY("A superformula-based shape - 'depth', 'tooth depth' and 'hub hole' warp it into gear-like or organic silhouettes.") },
         { "Tetrahedron", I18N_KEY("A 4-faced platonic solid.") },
         { "Octahedron", I18N_KEY("An 8-faced platonic solid.") },
         { "Dodecahedron", I18N_KEY("A 12-faced platonic solid.") },
         { "Rounded Cube", I18N_KEY("A cube with rounded edges/corners - 'corner radius' sets how rounded.") },
         { "Mobius Strip", I18N_KEY("A one-sided, one-edge twisted strip - 'width' sets the strip's width.") },
         { "Klein Bottle", I18N_KEY("A non-orientable closed surface - the classic self-intersecting 'bottle with no inside or outside'.") },
         { "Gear 3D", I18N_KEY("A 3D cogwheel - 'depth' sets tooth depth, 'tooth depth'/'hub hole' shape the teeth and centre bore. Named with a '3D' suffix because the 2D Shape node already has its own 'Gear'.") },
         { "Star 3D", I18N_KEY("A 3D extruded star - 'depth' sets extrusion depth, 'inner ratio' how deep the points cut in. Named with a '3D' suffix because the 2D Shape node already has its own 'Star'.") },
         { "Disc", I18N_KEY("A flat filled circle/disc mesh (as opposed to Cylinder, which has height).") },
         { "Arrow 3D", I18N_KEY("A 3D arrow mesh - shaft plus arrowhead. Named with a '3D' suffix because the 2D Shape node already has its own 'Arrow'.") },
      };
      auto it = kText.find(typeName);
      return it != kText.end() ? it->second : nullptr;
   }


   const char* CategoryHelpText(const std::string& category)
   {
      if (category == "Source") return I18N_KEY("A source node - generates or loads an image with no image input of its own.");
      if (category == "Effects") return I18N_KEY("Transforms one image into another. Its parameters (and the shape of its name) describe what it changes; see Menu > Help > Module reference for the effect families.");
      if (category == "Compositing") return I18N_KEY("Combines images, or otherwise manages how they flow through the patch - including colour, mask, and feedback/loop nodes. See Menu > Help > Module reference for the full family.");
      if (category == "Modulators") return I18N_KEY("Produces a changing number over time, not an image. Patch its output onto the small dot beside any slider to drive that parameter.");
      if (category == "Shader") return I18N_KEY("A shading node - builds a surface per shading point, the way Blender's shader nodes do. Chain it into a Material's pins; the Material compiles the chain into one program for every Render 3D engine.");
      if (category == "3D") return I18N_KEY("Part of the 3D geometry/render pipeline - geometry and point-cloud nodes feed into Render 3D via a Camera and Lights. Right-click a 3D node and choose Add to 3D View to arrange it in the 3D View.");
      if (category == "Notes") return I18N_KEY("Part of the note chain - takes note events in on its 'notes' pin and passes them out, changed. Feed a synth (Wavetable, Sample Player) from the end of the chain.");
      if (category == "Synths") return I18N_KEY("A sound source - it produces audio rather than an image. With a note cable connected it plays polyphonically; with nothing patched into its note pin it free-runs at its own frequency. Route its output into an audio effect chain and on to Audio Out.");
      if (category == "AudioEffects") return I18N_KEY("Processes audio: one cable in, one cable out. Audio input pins take exactly one cable each - use a Mixer to sum signals and a Splitter to fan one out. See Menu > Help > Module reference for the effect families.");
      if (category == "Macros") return I18N_KEY("A hand control whose only output is a modulator. Drag its output onto the small dot beside any slider to drive that parameter by hand, or onto several at once to make this one control the whole gesture.");
      if (category == "Utility") return I18N_KEY("Utility node: audio routing, terminal/output nodes (shows, exports or records the final result), Syphon and OSC I/O.");
      return I18N_KEY("No additional notes for this node.");
   }


   const char* NodeHelpTextFor(const std::string& typeName, const std::string& category)
   {
      if (const char* specific = SpecificNodeHelpText(typeName))
         return specific;
      if (const char* filter = FilterHelpText(typeName))
         return filter;
      if (const char* shape = ShapeHelpText(typeName))
         return shape;
      if (const char* geo3d = Geometry3DHelpText(typeName))
         return geo3d;
      return CategoryHelpText(category);
   }

   const char* NodeHelpText(const GraphNode& gn)
   {
      return NodeHelpTextFor(gn.typeName, gn.category);
   }

   // Haystack for the node pickers. Node and category names stay English (D2); in another language
   // the help prose is searchable too, in both the English source and the translation, so "retraso"
   // and "delay" both find Delay. English keeps matching names only, so a query never hits prose.
   std::string NodeSearchHaystack(const std::string& typeName, const std::string& category)
   {
      // The shown name too: on Windows "Syphon In" is labelled "Spout In"
      // (DisplayName), and a search for "spout" has to find it.
      std::string hay = typeName + " " + DisplayName(typeName) + " " + category;
      // Features that live inside a node as a mode, found by what people call them.
      if (typeName == "Displacement")
         hay += " displacement noise noise displace";
      if (I18n::CurrentLanguage() != "en")
      {
         const char* key = NodeHelpTextFor(typeName, category);
         hay += " ";
         hay += key;
         hay += " ";
         hay += HelpT(key);
      }
      return hay;
   }


   void DrawSettingsWindow(bool* open);


   struct ShortcutEntry {
      const char* category;
      const char* action;
      const char* key;
      const char* description;
   };

   // One block per category, never split: the loop below opens a new card (and a table
   // with the id "tbl_<category>") each time the category changes, so a row placed away
   // from its siblings made a second card with a clashing table id.
   static const ShortcutEntry kShortcuts[] = {
      // Patch & File
      { I18N_KEY("File & Patch"), I18N_KEY("Settings..."), MODKEY "+0", I18N_KEY("Open appearance, canvas, audio, and performance settings") },
      { I18N_KEY("File & Patch"), I18N_KEY("New Patch"), MODKEY "+N", I18N_KEY("Create a new empty patch") },
      { I18N_KEY("File & Patch"), I18N_KEY("New Synth"), MODKEY "+Shift+N", I18N_KEY("Add a Keyboard, a synth and an Audio Out, wired and ready to play") },
      { I18N_KEY("File & Patch"), I18N_KEY("New Effect Chain"), "", I18N_KEY("Add an Audio File, Filter, Delay and Reverb into an Audio Out, ready for a sample") },
      { I18N_KEY("File & Patch"), I18N_KEY("New 3D Scene"), "", I18N_KEY("Add a Sphere, Camera and Light wired into a Render 3D") },
      { I18N_KEY("File & Patch"), I18N_KEY("Open Patch"), MODKEY "+O", I18N_KEY("Open an existing .inf patch file") },
      { I18N_KEY("File & Patch"), I18N_KEY("Save"), MODKEY "+S", I18N_KEY("Save current patch") },
      { I18N_KEY("File & Patch"), I18N_KEY("Save As..."), MODKEY "+Shift+S", I18N_KEY("Save patch to a new file") },

      // Edit & Canvas
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Undo"), MODKEY "+Z", I18N_KEY("Undo last graph action") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Redo"), MODKEY "+Shift+Z / " MODKEY "+Y", I18N_KEY("Redo last undone action") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Copy"), MODKEY "+C", I18N_KEY("Copy selected nodes and internal connections") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Paste"), MODKEY "+V", I18N_KEY("Paste copied nodes with automatic offset") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Duplicate"), MODKEY "+D / Shift+D", I18N_KEY("Duplicate selected nodes in-place. Canvas only - with the timeline focused, this duplicates clips instead") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Delete"), "Delete / Backspace / Shift+X", I18N_KEY("Delete selected nodes, groups, or links") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Delete Cable"), "X", I18N_KEY("Delete selected cable/link only") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Select All"), MODKEY "+A / Shift+A", I18N_KEY("Select all nodes on the canvas") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("UI Scale"), MODKEY "+= / " MODKEY "+-", I18N_KEY("Make the whole interface bigger or smaller in 0.1 steps (0.5x to 2x); same setting as Settings > UI Scale") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Walk Params"), "Tab / Shift+Tab", I18N_KEY("Click a node, then Tab loops through that node's parameters (Shift+Tab goes backwards). Digits type a value; Esc leaves") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Nudge Param"), "Left / Right", I18N_KEY("With a param focused by Tab: Left/Down lowers it, Right/Up raises it one step; Alt = x10") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Move Node"), "Up / Down / Left / Right", I18N_KEY("Click a node, then the arrow keys move it one grid step. With a param focused they nudge the value instead") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Next Node"), "Shift+Up / Down / Left / Right", I18N_KEY("Select the neighbouring node in that direction") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Zoom Into Node"), "Shift+Enter", I18N_KEY("Zoom the view into the selected node; Enter zooms back out to where you were") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Node Help"), "H (again to close)", I18N_KEY("Show the help for the selected node") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Bypass Selection"), "B", I18N_KEY("Toggle bypass (power off) on the selected nodes. Canvas only - with the timeline focused, B is the blade tool instead") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Group Selection"), MODKEY "+G", I18N_KEY("Wrap selected nodes in a group box") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Ungroup"), MODKEY "+U / " MODKEY "+Shift+G", I18N_KEY("Dissolve the selected group without deleting nodes") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Collapse / Expand Group"), "Shift+G", I18N_KEY("Fold the selected group into one box, or open it again") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Add Node"), "Shift+N", I18N_KEY("Open quick type-to-filter node picker") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Add Note / Comment"), "/", I18N_KEY("Drop a comment note under mouse pointer") },
      { I18N_KEY("Edit & Canvas"), I18N_KEY("Edit History"), "Shift+U", I18N_KEY("Toggle the docked list of edits; click one to jump to it") },

      // Canvas & View
      { I18N_KEY("Canvas & View"), I18N_KEY("Pan Canvas"), "Drag Canvas", I18N_KEY("Pan graph view") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Zoom"), "Scroll Wheel", I18N_KEY("Zoom in and out") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Zoom (keys)"), "= / Shift+= / - / Keypad + / Keypad -", I18N_KEY("With the pointer over the canvas, + or = zooms in and - zooms out, about the pointer. Not while the pointer is on a Keyboard module, which uses - and = for its octave") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Zoom (drag)"), "Ctrl + Middle Drag", I18N_KEY("Drag up or right to zoom in, down or left to zoom out, about where the drag began. For a mouse with no wheel, or a pen whose button sends the middle click") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Rubber-band Select"), "Shift + Drag", I18N_KEY("Select multiple nodes in box") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Toggle Params"), "Shift+H", I18N_KEY("Show / hide parameter knobs & sliders") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Viewport Panel"), "Shift+V", I18N_KEY("Toggle viewport panel (or dock selected nodes)") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Modulation Matrix"), "Shift+M", I18N_KEY("Toggle docked modulation matrix") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Performance Matrix"), "Shift+P", I18N_KEY("Toggle docked performance matrix") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Mixer"), "Shift+L", I18N_KEY("Toggle the Mixer panel") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Drums"), "Shift+J", I18N_KEY("Toggle the Drum panel") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Arrangement Timeline"), "Shift+T", I18N_KEY("Toggle docked arrangement timeline") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Fit View to Content"), "F / Shift+Y", I18N_KEY("Frame the whole patch in the canvas view") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Find"), MODKEY "+F", I18N_KEY("Find a node by title, type, comment text or param name. Up / Down step, Enter jumps to it, Esc closes") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Pan Canvas (keys)"), "W / A / S / D", I18N_KEY("Hold to pan the canvas up / left / down / right. Not while a hovered audio keyboard node is using the letters") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Preview Views"), "1 / 3 / 7 / 0", I18N_KEY("With the pointer over a 3D preview (node, viewport card, Render 3D): front, right, top, or the default view. Hold {mod} for back, left, bottom") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Context Menu"), "Menu / Shift+F10", I18N_KEY("Open the right-click menu of whatever is under the pointer, for a trackpad or pen without a right button") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Scroll (pen or trackpad)"), "Alt + Right Drag", I18N_KEY("With Settings > Canvas & Workspace > Scroll with Alt + right drag on: drag up or down to zoom and scroll like the wheel, left or right to scroll sideways") },
      { I18N_KEY("Canvas & View"), I18N_KEY("Pick on Canvas"), "Click a node", I18N_KEY("After a panel's Pick on Canvas, click the node it should use; the canvas dims the nodes it cannot take. Esc or right-click cancels") },
      // Transport & Audio
      { I18N_KEY("Transport & Audio"), I18N_KEY("Play / Pause"), "Space", I18N_KEY("Start / pause timeline and animations") },
      { I18N_KEY("Transport & Audio"), I18N_KEY("Next / Previous Show Patch"), "PageDown / PageUp", I18N_KEY("Switch to the next or previous patch of the show set, on its launch grid. Works in a projector window too") },
      { I18N_KEY("Transport & Audio"), I18N_KEY("Show Lock"), MODKEY "+Shift+L", I18N_KEY("Lock the canvas for a live show: no node drag, cable drag, delete or undo. Knobs, sliders and the keyboard keep working") },
      { I18N_KEY("Transport & Audio"), I18N_KEY("Panic"), MODKEY "+.", I18N_KEY("Silence everything now: notes off on every MIDI Out and plugin, the sound fades in 5 ms, the transport stops and each projector holds its last frame. Press again to resume") },
      { I18N_KEY("Transport & Audio"), I18N_KEY("Toggle Audio Engine"), "Shift+K", I18N_KEY("Start / stop audio device. Canvas only - with the timeline focused, Shift+K adds an audio track instead") },
      { I18N_KEY("Transport & Audio"), I18N_KEY("Play Notes"), "Z X C V / Q W E R", I18N_KEY("With the mouse over a Keyboard node (or it as the only selection) and its numpad box ticked, the letter rows play notes: the Z row the lower octave, the Q row the upper. Shift, Ctrl, Cmd or Alt plus a letter plays nothing") },
      { I18N_KEY("Transport & Audio"), I18N_KEY("Keyboard Octave"), "- / =", I18N_KEY("Step the octave of the Keyboard node you are over down or up (the same rule as Play Notes)") },

      // Performance Matrix - edit mode, panel clicked
      { I18N_KEY("Performance Matrix"), I18N_KEY("Copy / Cut / Paste Controls"), MODKEY "+C / " MODKEY "+X / " MODKEY "+V", I18N_KEY("In edit mode, with the panel clicked: copy or cut the selected controls, or paste them") },
      { I18N_KEY("Performance Matrix"), I18N_KEY("Duplicate Controls"), MODKEY "+D / Shift+D", I18N_KEY("Duplicate the selected controls") },
      { I18N_KEY("Performance Matrix"), I18N_KEY("Select All Controls"), MODKEY "+A", I18N_KEY("Select every control on the page") },
      { I18N_KEY("Performance Matrix"), I18N_KEY("Delete Controls"), "Delete / Backspace", I18N_KEY("Delete the selected controls; Esc clears the selection") },
      { I18N_KEY("Performance Matrix"), I18N_KEY("Rename Page"), MODKEY "+R", I18N_KEY("Rename the page") },

      // Sample Studio - every key but the panel toggle needs the pointer over the waveform
      { I18N_KEY("Sample Studio"), I18N_KEY("Sample Studio"), "Shift+W", I18N_KEY("Toggle the docked Sample Studio. Every other key in this section needs the pointer over its waveform") },
      { I18N_KEY("Sample Studio"), I18N_KEY("Sample Studio Record"), "R", I18N_KEY("Start or stop recording the chosen audio input into a new sample") },
      { I18N_KEY("Sample Studio"), I18N_KEY("Undo / Redo Studio Edit"), MODKEY "+Z / " MODKEY "+Shift+Z", I18N_KEY("Undo or redo the Studio's own edits; the patch's undo is not touched") },
      { I18N_KEY("Sample Studio"), I18N_KEY("Split / Join Slices"), MODKEY "+E / J", I18N_KEY("Cut a slice at the pointer (on the grid); join the selected slices") },
      { I18N_KEY("Sample Studio"), I18N_KEY("Copy / Cut / Paste Slices"), MODKEY "+C / " MODKEY "+X / " MODKEY "+V", I18N_KEY("Copy or cut the selected slices, or paste them") },
      { I18N_KEY("Sample Studio"), I18N_KEY("Select All Slices"), MODKEY "+A", I18N_KEY("Select every slice") },
      { I18N_KEY("Sample Studio"), I18N_KEY("Delete Slices"), "Delete / Backspace", I18N_KEY("Delete the selected slices") },
      { I18N_KEY("Sample Studio"), I18N_KEY("Studio Tools"), "A / B / H", I18N_KEY("Select, Blade and Hand (drag to pan); Esc also returns to Select") },
      { I18N_KEY("Sample Studio"), I18N_KEY("Zoom Sample Studio"), "= / - / Keypad + / Keypad - / F / Z", I18N_KEY("Zoom in, zoom out, fit the sample, zoom to the selection") },
      { I18N_KEY("Sample Studio"), I18N_KEY("Fit All"), "Shift+Z", I18N_KEY("Show the whole sample") },
      { I18N_KEY("Sample Studio"), I18N_KEY("Previous / Next Slice"), "Left / Right", I18N_KEY("Select the neighbouring slice; with Shift, stretch (Right) or compact (Left) the selected slices") },
      { I18N_KEY("Sample Studio"), I18N_KEY("Audition Slice"), "Q", I18N_KEY("Play the selected slice, or the one under the pointer") },
      { I18N_KEY("Sample Studio"), I18N_KEY("Mute / Solo Slice"), "M / S", I18N_KEY("Mute or solo the selected slices") },
      { I18N_KEY("Sample Studio"), I18N_KEY("Reverse Slice"), "V", I18N_KEY("Reverse the selected slices") },

      // Drums
      { I18N_KEY("Drums"), I18N_KEY("Play Pads"), "1-8", I18N_KEY("Play and select lanes 1-8 while the pointer is over the Drum panel (Shift = accent)") },
      { I18N_KEY("Drums"), I18N_KEY("Steps"), "Click / drag", I18N_KEY("Click a step on or off, drag to paint, drag up or down on a lit step for velocity") },
      { I18N_KEY("Drums"), I18N_KEY("Accent / Erase"), "Alt+click / right-drag", I18N_KEY("Alt-click toggles an accent (full velocity); right-drag erases steps") },
      { I18N_KEY("Drums"), I18N_KEY("Step Page"), "Shift+click", I18N_KEY("Shift-click a step to open it on the Step page: velocity, chance, nudge and condition") },
      { I18N_KEY("Drums"), I18N_KEY("Fill"), "Hold FILL", I18N_KEY("Hold FILL to play Fill steps and mute !Fill steps; Shift-click latches it") },
      { I18N_KEY("Drums"), I18N_KEY("Rename Page"), MODKEY "+R", I18N_KEY("Rename the page") },

      // Mixer
      { I18N_KEY("Mixer"), I18N_KEY("Rename Page"), MODKEY "+R", I18N_KEY("Rename the page") },
      { I18N_KEY("Mixer"), I18N_KEY("Clear Solos"), "Alt+click S", I18N_KEY("Clear every solo on the console") },

      // Piano Roll
      { I18N_KEY("Piano Roll"), I18N_KEY("Piano Roll Panel"), "Shift+R", I18N_KEY("Show or hide the docked Piano Roll") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Ruler"), "Click / Shift+drag", I18N_KEY("The same on the Timeline and the Piano Roll, and click or drag on the Sample Studio: click or drag places the playhead when you let go; Shift+drag carves the loop; drag a loop edge to move it; right-click drops the loop") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Generate Range"), "Alt+drag", I18N_KEY("Drag on the ruler with Alt held to mark the range Generate fills") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Piano Roll Tools"), "A / P / E / B / H", I18N_KEY("Select, Draw, Erase, Blade and Hand (drag to pan), the same keys as the Timeline and Sample Studio, while the pointer is over the Piano Roll (Esc also returns to Select). The tool dropdown holds them with the zoom. Every key in this section needs the pointer there") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Record MIDI"), "R", I18N_KEY("Start or stop recording notes from your MIDI controller while the transport plays (only when a MIDI device is connected)") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Mute Notes"), "0 / Keypad 0", I18N_KEY("Mute the selected notes, or the selected clips, or bring them back") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Copy / Cut / Paste Notes"), MODKEY "+C / " MODKEY "+X / " MODKEY "+V", I18N_KEY("Copy or cut the selected notes, or copy the selected clips; paste lays them right after the original") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Duplicate Notes"), MODKEY "+D / Shift+D", I18N_KEY("Lay the selected notes or clips again right after themselves") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Delete Notes"), "Delete / Backspace", I18N_KEY("Delete the selected notes or clips") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Split / Join Notes"), MODKEY "+E / " MODKEY "+J", I18N_KEY("Cut the selected notes at the playhead; join runs on one pitch into one note") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Select All Notes"), MODKEY "+A", I18N_KEY("Select every note of the clips being edited") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Rename Page"), MODKEY "+R", I18N_KEY("Rename the page") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Group / Ungroup Clips"), MODKEY "+G / " MODKEY "+Shift+G", I18N_KEY("Group the selected clips or dissolve their groups") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Generate"), "G", I18N_KEY("Open Generate for this page; with an Alt+drag range on the ruler it fills that range") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Quantise"), "Q / Shift+Q", I18N_KEY("Quantise the selection, or the clips being edited, to the grid; Shift+Q opens strength, swing and ends in the settings") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Transpose Notes"), "Up / Down", I18N_KEY("One semitone, or one scale degree with scale snap on; hold Shift for an octave") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Nudge Notes / Step Playhead"), "Left / Right", I18N_KEY("Move the selected notes one grid step; with nothing selected, step the playhead") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Zoom Piano Roll"), "= / - / F / Z", I18N_KEY("Zoom in, zoom out, fit the page, zoom to the selection") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Previous / Next Page"), "[ / ]", I18N_KEY("Switch to the neighbouring page") },
      { I18N_KEY("Piano Roll"), I18N_KEY("Loop"), MODKEY "+L / I / O", I18N_KEY("Loop the Alt+drag ruler range or the selected notes; set the loop start or end at the playhead") },

      // Field Patcher
      { I18N_KEY("Field Patcher"), I18N_KEY("Field Patcher Panel"), "Shift+F", I18N_KEY("Show or hide the docked Field Patcher; it opens the Field Notes, Field Primitive or Field Modifier node selected on the canvas") },
      { I18N_KEY("Field Patcher"), I18N_KEY("Add Box"), "Right-click / drag a wire to empty space", I18N_KEY("Search the boxes this page's node can run; a dropped wire connects the new box") },
      { I18N_KEY("Field Patcher"), I18N_KEY("Delete Box or Wire"), "Delete", I18N_KEY("Remove the selected boxes or wires; the code updates as one undo step") },
      { I18N_KEY("Field Patcher"), I18N_KEY("Restore Size"), "Esc", I18N_KEY("Return a maximised Field Patcher to its docked size") },
      { I18N_KEY("Field Patcher"), I18N_KEY("Copy / Cut / Paste Boxes"), MODKEY "+C / " MODKEY "+X / " MODKEY "+V", I18N_KEY("Copy or cut the selected boxes, or paste them") },
      { I18N_KEY("Field Patcher"), I18N_KEY("Duplicate Boxes"), MODKEY "+D", I18N_KEY("Duplicate the selected boxes") },
      { I18N_KEY("Field Patcher"), I18N_KEY("Select All Boxes"), MODKEY "+A", I18N_KEY("Select every box on the page") },
      { I18N_KEY("Field Patcher"), I18N_KEY("Fit Page"), "F / Shift+Y", I18N_KEY("Frame every box on the page") },
      { I18N_KEY("Field Patcher"), I18N_KEY("Rename Page"), MODKEY "+R", I18N_KEY("Rename the page") },

      // Curve Editor
      { I18N_KEY("Curve Editor"), I18N_KEY("Curve Editor Panel"), "Shift+E", I18N_KEY("Show or hide the docked Curve Editor; it opens the MSEG node selected on the canvas") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Curve Tools"), "A / H / P / D / L / S / B / E / T / M", I18N_KEY("Select, Hand, Pen, Draw, Line, Stamp, Bend, Eraser, Transform and Smooth, while the pointer is over the Curve Editor. Every key in this section needs the pointer there") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Navigate"), "Two-finger scroll", I18N_KEY("Up/down zooms time, left/right moves along it; Alt zooms the value") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Zoom Time"), "= / -", I18N_KEY("Zoom the time in or out around the middle of the view; H (Hand) drags to move along it") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Add Point"), "Double-click", I18N_KEY("Add a point; the Pen adds one on a single click and a drag pulls its handles") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Segment Curve"), "1 / 2 / 3 / 4 / 5", I18N_KEY("Constant, Linear, Bend, Bezier or Easing for the segments the selection starts (none selected: all)") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Handle Type"), "Shift+1 ... Shift+5", I18N_KEY("Auto Clamped, Auto, Vector, Aligned or Free handles for the selected points") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Snap"), "G / Alt", I18N_KEY("Toggle snap to the grid; hold Alt to drag past it, Ctrl to snap the value to eighths") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Quantise Points"), "Q", I18N_KEY("Move the selected points, or every point, onto the grid") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Properties"), "N", I18N_KEY("Show or hide the properties column; with Stamp, the next shape") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Fit Curve"), "F", I18N_KEY("Show the whole curve") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Zoom / Pan Curve"), "Scroll / Shift+Scroll", I18N_KEY("Zoom around the pointer, or pan; middle-drag also pans") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Zoom Value"), "Alt+Scroll", I18N_KEY("Zoom the value axis around the pointer") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Shapes"), "Shapes button", I18N_KEY("Replace the page with a shape, an easing or one of your saves; Mine saves this one") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Record"), "Record button", I18N_KEY("Record a take from a CC, a knob or the trig input into the page; Overwrite, Touch or Latch") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Mod / Motion"), "Header switch", I18N_KEY("Mod pages run on beats or Hz; Motion pages on seconds or frames at the export rate") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Motion group"), "+ in Motion", I18N_KEY("Position, Rotation or Scale make X, Y and Z pages bound to the selected node") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Select All Points"), MODKEY "+A", I18N_KEY("Select every point") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Copy / Paste Points"), MODKEY "+C / " MODKEY "+V", I18N_KEY("Copy the selected points, or paste the copied points at the time of the last selected point") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Delete Points"), "Delete / Backspace", I18N_KEY("Delete the selected points; the two ends stay") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Assign"), "Click a knob", I18N_KEY("After Assign, click a knob on the canvas to drive it with the curve; Shift keeps picking, Esc stops") },
      { I18N_KEY("Curve Editor"), I18N_KEY("Rename Page"), MODKEY "+R", I18N_KEY("Rename the page") },

      // Arrangement Timeline - these fire only while the timeline panel
      // owns the keyboard (click inside it) and no text field is active;
      // the canvas's own Cmd+C/V/D/G and Delete stand down meanwhile.
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Add Video Track"), "Shift+J", I18N_KEY("Add a new video track below the selected track. Every key in this section needs the timeline panel focused - click inside it first") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Add Audio Track"), "Shift+K", I18N_KEY("Add a new audio track below the selected track (Shift+K toggles the audio engine when the canvas has focus)") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Select All Clips"), MODKEY "+A / Shift+A", I18N_KEY("Select every clip on the timeline") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Timeline Tools"), "A / P / T / R / Z / H", I18N_KEY("Select, Pencil, Trim, Range, Zoom and Hand; press a tool's key again, or Esc, to go back to Select") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Copy / Cut / Paste Clips"), MODKEY "+C / " MODKEY "+X / " MODKEY "+V", I18N_KEY("Copy the selected clips, or cut them (copy, then delete); paste at the playhead on the last-clicked clip's lane") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Duplicate Clips"), MODKEY "+D / Shift+D", I18N_KEY("Copy the selected block right after itself (the same keys duplicate nodes when the canvas has focus)") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Split at Playhead"), MODKEY "+E", I18N_KEY("Cut every selected clip the playhead passes through") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Enable / Disable Clips"), "0 / Keypad 0", I18N_KEY("Mute the selected clips (they draw hatched) or bring them back") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Blade Tool"), "B", I18N_KEY("Toggle the blade: click a clip to cut it (and its group) at the mouse; Esc turns it off (B bypasses nodes when the canvas has focus)") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Rename"), MODKEY "+R", I18N_KEY("Rename selected track, group, clip, or multiple selected clips") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Group / Ungroup Clips"), MODKEY "+G / " MODKEY "+Shift+G", I18N_KEY("Group merges whole groups and loose clips into one; Ungroup dissolves every group touched") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Delete Clips"), "Delete / Backspace", I18N_KEY("Delete the selected clips") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Add Marker"), "M", I18N_KEY("Drop a marker at the playhead, on the snap grid") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Previous / Next Marker"), "Alt+Left / Right", I18N_KEY("Jump the playhead to the previous or next marker") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Nudge Clips / Step Playhead"), "Left / Right", I18N_KEY("Move the selected clips one grid step; with nothing selected, step the playhead") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Playhead to Start"), "Home", I18N_KEY("Move the playhead to the start of the timeline") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Playhead to End"), "End", I18N_KEY("Move the playhead to the end of the last clip") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Zoom Timeline"), MODKEY " + Scroll Wheel", I18N_KEY("Zoom around the mouse (trackpad pinch works too)") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Zoom Timeline In / Out"), "= / -", I18N_KEY("Zoom around the playhead (the view's centre when the playhead is off screen)") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Zoom Timeline to Fit"), "F", I18N_KEY("Show the whole arrangement, from the start to the end of the last clip") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Loop On / Off"), MODKEY "+L", I18N_KEY("Toggle the loop region") },
      { I18N_KEY("Arrangement Timeline"), I18N_KEY("Loop In / Out"), "I / O", I18N_KEY("Set the loop region's start or end at the playhead") },

      // Session
      { I18N_KEY("Session"), I18N_KEY("Session"), "Shift+S", I18N_KEY("Toggle the docked Session panel (clip launcher). Every key below needs the Session panel focused - click inside it first") },
      { I18N_KEY("Session"), I18N_KEY("Move Cell"), "Arrow keys", I18N_KEY("Move the cell cursor between tracks and scenes; a clip under it is selected") },
      { I18N_KEY("Session"), I18N_KEY("Launch / Stop"), "Click / Enter", I18N_KEY("Launch the clip; on a playing or waiting clip, stop it at the next quantize point. Enter on an empty cell adds a clip") },
      { I18N_KEY("Session"), I18N_KEY("Select Clip"), MODKEY "+Click", I18N_KEY("Select a clip without launching it, for copy and paste. A click on an empty cell selects it as the paste target") },
      { I18N_KEY("Session"), I18N_KEY("Select Scene"), "Click scene", I18N_KEY("Launch or stop the scene and select it: Delete removes it, the Duplicate shortcut copies it, Up / Down move the selection") },
      { I18N_KEY("Session"), I18N_KEY("Launch Scene"), "Shift+Enter", I18N_KEY("Launch every clip of the cursor's scene") },
      { I18N_KEY("Session"), I18N_KEY("Copy / Cut / Paste Clip"), MODKEY "+C / " MODKEY "+X / " MODKEY "+V", I18N_KEY("Copy or cut a slot (its launch settings come with it) and paste it on a track of the same kind") },
      { I18N_KEY("Session"), I18N_KEY("Duplicate Clip"), MODKEY "+D", I18N_KEY("Copy the clip into the next free cell below it") },
      { I18N_KEY("Session"), I18N_KEY("Clear Clip"), "Delete / Backspace", I18N_KEY("Empty the cell under the cursor") },
      { I18N_KEY("Session"), I18N_KEY("Rename Clip"), MODKEY "+R", I18N_KEY("Rename the clip under the cursor") },
      { I18N_KEY("Session"), I18N_KEY("Enable / Disable Clip"), "0 / Keypad 0", I18N_KEY("Mute the clip (it draws hatched) or bring it back") },
      { I18N_KEY("Session"), I18N_KEY("Add Scene"), MODKEY "+Shift+I", I18N_KEY("Add a scene row at the bottom") },
      { I18N_KEY("Session"), I18N_KEY("Stop All"), ".", I18N_KEY("Stop every playing clip at the next quantize point") },
      { I18N_KEY("Session"), I18N_KEY("Cancel"), "Esc", I18N_KEY("Abandon a click-to-assign on a clip, otherwise clear the selection") },

      // 2D View - every key but the panel toggle needs the pointer over the view
      { I18N_KEY("2D View"), I18N_KEY("2D View Panel"), "Shift+2", I18N_KEY("Show or hide the 2D View. Every other key in this section needs the pointer over the view") },
      { I18N_KEY("2D View"), I18N_KEY("Tools"), "V / C / H / Z", I18N_KEY("Move, Crop, Hand, Zoom; hold Space for the hand") },
      { I18N_KEY("2D View"), I18N_KEY("Paint Tools"), "B / E / G / I", I18N_KEY("Press again to cycle. B: Brush, Paint Mixer, Colour Replace. E: Eraser, Background Erase, Flood Erase. G: Fill, Gradient. I: Eyedropper, Style Picker, Measure. Alt-click picks a colour with the brush or fill") },
      { I18N_KEY("2D View"), I18N_KEY("Retouch Tools"), "S / J / R / O", I18N_KEY("Press again to cycle. S: Clone, Undo Brush. J: Heal, Blemish, Patch, Inpaint, Red Eye. R: Blur, Sharpen, Median. O: Dodge, Burn, Sponge") },
      { I18N_KEY("2D View"), I18N_KEY("Selection Tools"), "M / L / W", I18N_KEY("Marquee, Lasso; W cycles Magic Wand, Selection Brush, Object Selection. Shift adds, Alt subtracts. Enter closes a polygon lasso, Esc drops it") },
      { I18N_KEY("2D View"), I18N_KEY("Vector Tools"), "P / A / U / T", I18N_KEY("Pen, Node, Shape, Text. Pen: click the first point to close, Enter or Esc ends the path. Node: Alt-click makes a corner, Delete removes the shape") },
      { I18N_KEY("2D View"), I18N_KEY("Brush Size / Hardness"), "[ / ]", I18N_KEY("Smaller or larger brush; with Shift softer or harder") },
      { I18N_KEY("2D View"), I18N_KEY("Brush Opacity"), "1 ... 0", I18N_KEY("Brush opacity 10% to 100%. With the Move tool the digits set the active layer's opacity instead") },
      { I18N_KEY("2D View"), I18N_KEY("Straight Line"), "Shift+Click", I18N_KEY("Paint a straight line from the last point") },
      { I18N_KEY("2D View"), I18N_KEY("Colours"), "X / D", I18N_KEY("Swap the two colours, or reset them to black and white") },
      { I18N_KEY("2D View"), I18N_KEY("Quick Mask"), "Q", I18N_KEY("Paint the selection with the brush; press again to leave") },
      { I18N_KEY("2D View"), I18N_KEY("Show Mask Overlay"), "\\", I18N_KEY("Show the active layer's mask as a red overlay over the picture; press again to hide it") },
      { I18N_KEY("2D View"), I18N_KEY("Deselect / Invert"), MODKEY "+D / Shift+" MODKEY "+I", I18N_KEY("Drop the pixel selection, or invert it") },
      { I18N_KEY("2D View"), I18N_KEY("Fit / Actual Pixels"), MODKEY "+0 / " MODKEY "+1", I18N_KEY("Fit the document on screen, or show it at 100%") },
      { I18N_KEY("2D View"), I18N_KEY("Free Transform"), MODKEY "+T", I18N_KEY("Move, scale and turn the selected layers as one step; Enter keeps it, Esc puts them back") },
      { I18N_KEY("2D View"), I18N_KEY("Rotate View"), "Shift+Space+Drag / " MODKEY "+Shift+0", I18N_KEY("Turn the canvas, or turn it back upright") },
      { I18N_KEY("2D View"), I18N_KEY("Fill"), "Shift+F5 / Alt+Backspace / " MODKEY "+Backspace", I18N_KEY("Fill with a choice of colour, the foreground, or the background; inside the selection when there is one") },
      { I18N_KEY("2D View"), I18N_KEY("Zoom 2D View"), MODKEY "+= / " MODKEY "+- / = / Shift+= / -", I18N_KEY("Zoom in or out; the bare keys zoom at the pointer, and so do {mod} or Alt with the wheel, or Ctrl + middle drag (up or right zooms in)") },
      { I18N_KEY("2D View"), I18N_KEY("Nudge"), "Arrows / Shift+Arrows", I18N_KEY("Move the selection 1 or 10 pixels") },
      { I18N_KEY("2D View"), I18N_KEY("Duplicate Layer"), MODKEY "+J", I18N_KEY("Duplicate the active layer") },
      { I18N_KEY("2D View"), I18N_KEY("Merge Down"), MODKEY "+E", I18N_KEY("Merge the active layer into the one under it; with more selected, merge those") },
      { I18N_KEY("2D View"), I18N_KEY("Merge Visible"), MODKEY "+Shift+E", I18N_KEY("Merge every shown layer into one pixel layer; hidden layers stay") },
      { I18N_KEY("2D View"), I18N_KEY("Copy / Cut / Paste"), MODKEY "+C / " MODKEY "+X / " MODKEY "+V", I18N_KEY("Copy or cut the selected layers, or the selected pixels, or paste them") },
      { I18N_KEY("2D View"), I18N_KEY("Layer via Cut"), "Shift+" MODKEY "+J", I18N_KEY("Move the selected pixels to a new layer") },
      { I18N_KEY("2D View"), I18N_KEY("Fill the Window"), MODKEY "+Shift+F", I18N_KEY("Grow the 2D View to fill the window, or put it back") },
      { I18N_KEY("2D View"), I18N_KEY("Group / Ungroup"), MODKEY "+G / Shift+" MODKEY "+G", I18N_KEY("Group the selected layers, or dissolve the group") },
      { I18N_KEY("2D View"), I18N_KEY("Clipping Mask"), "Alt+" MODKEY "+G", I18N_KEY("Clip the active layer to the layer below") },
      { I18N_KEY("2D View"), I18N_KEY("Arrange Layer"), MODKEY "+[ / " MODKEY "+]", I18N_KEY("Move the layer down or up; with Shift to the bottom or top") },
      { I18N_KEY("2D View"), I18N_KEY("Delete Layer"), "Delete / Backspace", I18N_KEY("Take the selected layers out; the nodes stay on the canvas") },
      { I18N_KEY("2D View"), I18N_KEY("Select All"), MODKEY "+A", I18N_KEY("Select every top-level layer; with a paint or selection tool, every pixel") },
      { I18N_KEY("2D View"), I18N_KEY("Rulers / Grid / Guides"), MODKEY "+R / " MODKEY "+' / " MODKEY "+;", I18N_KEY("Show or hide them; drag from a ruler to pull a guide, drag it back to remove it") },
      { I18N_KEY("2D View"), I18N_KEY("Snap"), "Shift+" MODKEY "+;", I18N_KEY("Turn snapping on or off; hold {mod} while moving to flip it") },
      { I18N_KEY("2D View"), I18N_KEY("Apply / Cancel Crop"), "Enter / Esc", I18N_KEY("With the Crop tool") },
      { I18N_KEY("2D View"), I18N_KEY("Render Image / Animation"), "F12 / " MODKEY "+F12", I18N_KEY("Render the document through an Output node") },
      // 3D View - every key but the panel toggle needs the pointer over the view
      { I18N_KEY("3D View"), I18N_KEY("3D View Panel"), "Shift+3", I18N_KEY("Show or hide the 3D View. Every other key in this section needs the pointer over the view") },
      { I18N_KEY("3D View"), I18N_KEY("Add to the View"), "Shift+A", I18N_KEY("Add a node, a camera, a light, an HDRI or a new scene") },
      { I18N_KEY("3D View"), I18N_KEY("Move / Rotate / Scale"), "G / R / S", I18N_KEY("Move, rotate or scale the selection at once. X / Y / Z lock an axis (Shift for a plane), digits type an amount; click or Enter confirms, Esc or right-click cancels") },
      { I18N_KEY("3D View"), I18N_KEY("Tools"), "Shift+Space", I18N_KEY("Then W, G, R or S picks the Select, Move, Rotate or Scale tool") },
      { I18N_KEY("3D View"), I18N_KEY("Clear Transform"), "Alt+G / Alt+R / Alt+S", I18N_KEY("Reset the position, rotation or scale of the selection") },
      { I18N_KEY("3D View"), I18N_KEY("Select All / None"), "A / Alt+A", I18N_KEY("Select every shown item, or nothing") },
      { I18N_KEY("3D View"), I18N_KEY("Invert Selection"), MODKEY "+I", I18N_KEY("Select every shown item that is not selected") },
      { I18N_KEY("3D View"), I18N_KEY("Select More / Less"), MODKEY "+= / " MODKEY "+-", I18N_KEY("Grow the selection to the items it Follows or that Follow it, or shrink it back from its edge") },
      { I18N_KEY("3D View"), I18N_KEY("Select Parent / Child"), "[ / ]", I18N_KEY("Select what the selection Follows, or what Follows it; Shift keeps the selection") },
      { I18N_KEY("3D View"), I18N_KEY("Previous / Next Frame"), "Left / Right", I18N_KEY("Step the playhead one frame at the render frame rate") },
      { I18N_KEY("3D View"), I18N_KEY("Jump Back / Forward"), "Down / Up", I18N_KEY("Move the playhead by the jump set in Render > Frame Range") },
      { I18N_KEY("3D View"), I18N_KEY("Duplicate Linked"), "Alt+D", I18N_KEY("Copies that share the same node, so editing one changes all") },
      { I18N_KEY("3D View"), I18N_KEY("Select Menu"), "Alt+Click", I18N_KEY("Lists everything under the pointer to pick one") },
      { I18N_KEY("3D View"), I18N_KEY("Scene List: Expand / Collapse All"), "Shift+A", I18N_KEY("Opens or closes every follower under its item in the Scene list") },
      { I18N_KEY("3D View"), I18N_KEY("Scene List: Show Hierarchy"), "Home", I18N_KEY("Opens the whole tree and goes to the top") },
      { I18N_KEY("3D View"), I18N_KEY("Scene List: Open / Close One Level"), "Numpad + / -", I18N_KEY("Opens or closes one more level of the tree") },
      { I18N_KEY("3D View"), I18N_KEY("Scene List: Page Up / Down"), "Page Up / Down", I18N_KEY("Scrolls the Scene list a page") },
      { I18N_KEY("3D View"), I18N_KEY("Make Follow by Drag"), "Shift+Drag", I18N_KEY("Drop a Scene list row on another to make it follow that one") },
      { I18N_KEY("3D View"), I18N_KEY("Duplicate"), "Shift+D", I18N_KEY("Duplicate the selected items") },
      { I18N_KEY("3D View"), I18N_KEY("Remove"), "X / Delete / Backspace", I18N_KEY("Take the selected items out of the view; the nodes stay on the canvas") },
      { I18N_KEY("3D View"), I18N_KEY("Hide / Show"), "H / Shift+H / Alt+H", I18N_KEY("Hide the selection, hide everything else, show everything") },
      { I18N_KEY("3D View"), I18N_KEY("Group / Ungroup"), MODKEY "+G / " MODKEY "+Shift+G", I18N_KEY("Group the selected items, or dissolve the group") },
      { I18N_KEY("3D View"), I18N_KEY("Rename Item"), "F2", I18N_KEY("Rename the selected item") },
      { I18N_KEY("3D View"), I18N_KEY("Frame"), "F / Home", I18N_KEY("F (or Keypad .) frames the selection, everything when nothing is selected; Home frames everything, or resets the camera view's zoom and pan") },
      { I18N_KEY("3D View"), I18N_KEY("Pivot to 3D Cursor"), "Shift+Double-click", I18N_KEY("Double-click empty space with Shift held: the orbit pivot glides back to the 3D cursor (distance and angle stay); Shift + middle-drag pans it away") },
      { I18N_KEY("3D View"), I18N_KEY("Axis Views"), "1 / 3 / 7", I18N_KEY("Front, right, top; hold {mod} for back, left, bottom. 5 switches orthographic, 9 turns to the other side, 2 / 4 / 6 / 8 orbit in steps") },
      { I18N_KEY("3D View"), I18N_KEY("Camera View"), "0", I18N_KEY("Look through the scene camera. {mod}+0 makes the selected camera the scene camera; {mod}+Alt+0 moves the camera to the current view") },
      { I18N_KEY("3D View"), I18N_KEY("Shading"), "Z / Shift+Z", I18N_KEY("Cycle the shading; Shift+Z switches wireframe") },
      { I18N_KEY("3D View"), I18N_KEY("Zoom 3D View"), "= / - / Shift+B", I18N_KEY("Zoom in or out; Shift+B drags a box to zoom into") },
      { I18N_KEY("3D View"), I18N_KEY("Fly"), "Right-drag + W / A / S / D / Q / E", I18N_KEY("Hold the right button to look around and walk; Shift goes faster") },
      { I18N_KEY("3D View"), I18N_KEY("Snap"), "Shift+Tab", I18N_KEY("Turn snapping on or off; hold {mod} while moving to flip it") },
      { I18N_KEY("3D View"), I18N_KEY("Reset 3D Cursor"), "Shift+C", I18N_KEY("Put the 3D cursor back at the centre and frame everything") },
      { I18N_KEY("3D View"), I18N_KEY("Pivot / Orientation"), "Period / Comma", I18N_KEY("Open the pivot point or the transform orientation menu") },
      { I18N_KEY("3D View"), I18N_KEY("Local View"), "/", I18N_KEY("Show only the selection (Keypad / too); press again to show everything") },
      { I18N_KEY("3D View"), I18N_KEY("Sidebar"), "N", I18N_KEY("Show or hide the side panel") },
      { I18N_KEY("3D View"), I18N_KEY("Overlays"), "Ctrl+`", I18N_KEY("Show or hide the overlays (over the 3D View this key does not open the Terminal)") },
      { I18N_KEY("3D View"), I18N_KEY("X-ray / Overlays"), "Alt+Z / Shift+Alt+Z", I18N_KEY("See through surfaces in Solid; show or hide the overlays") },
      { I18N_KEY("3D View"), I18N_KEY("Follow / Clear Follow"), MODKEY "+P / Alt+P", I18N_KEY("The selected items follow the active one (Blender's parent), or stop following") },
      { I18N_KEY("3D View"), I18N_KEY("Copy Transforms"), MODKEY "+L", I18N_KEY("The selected items take the active item's location, rotation and scale") },
      { I18N_KEY("3D View"), I18N_KEY("Repeat Last"), "Shift+R", I18N_KEY("Apply the last move, turn or scale again to the selection") },
      { I18N_KEY("3D View"), I18N_KEY("Roll View"), "Shift+Keypad 4 / Shift+Keypad 6", I18N_KEY("Roll the view 15 degrees about the line of sight") },
      { I18N_KEY("3D View"), I18N_KEY("Proportional Editing"), "O", I18N_KEY("Moving one item pulls its neighbours, weaker with distance") },
      { I18N_KEY("3D View"), I18N_KEY("Edit Mode"), "Tab", I18N_KEY("On a mesh item: edit its points, edges and faces in an Edit Mesh node. Tab or Esc leaves") },
      { I18N_KEY("3D View"), I18N_KEY("Points / Edges / Faces"), "Keys 1 to 3", I18N_KEY("In Edit Mode: pick what a click selects. A selects all, Alt+A selects none") },
      { I18N_KEY("3D View"), I18N_KEY("Edit Operations"), "E / I / X", I18N_KEY("In Edit Mode: E extrudes, I insets, X or Delete deletes the selected faces. G, R and S move, turn and scale the selection") },
      { I18N_KEY("3D View"), I18N_KEY("Pose Mode"), "Ctrl+Tab", I18N_KEY("On a skinned Model 3D item: show its bones; click one to pick it. Ctrl+Tab or Esc leaves") },
      { I18N_KEY("3D View"), I18N_KEY("Sculpt Mode"), "Ctrl+Tab", I18N_KEY("On any other item: sculpt it with the brush. Ctrl+Tab or Esc leaves") },
      { I18N_KEY("3D View"), I18N_KEY("Fill the Window"), MODKEY "+Shift+F", I18N_KEY("Grow the 3D View to fill the window, or put it back") },
      { I18N_KEY("3D View"), I18N_KEY("Turn / Clear Bone"), "R / Alt+R", I18N_KEY("In Pose Mode: turn the picked bone about the view axis, or clear its turn. Turns are params on the Model 3D node") },
      { I18N_KEY("3D View"), I18N_KEY("Add / Clear IK"), "Shift+I / Alt+I", I18N_KEY("In Pose Mode: the picked bone reaches for the last other selected item (one more selected item is the pole), or clear the IK") },
      { I18N_KEY("3D View"), I18N_KEY("Weight Paint"), "W", I18N_KEY("In Pose Mode on an Armature: drag paints the picked bone's weight, Ctrl+drag removes it, [ and ] size the brush. Saved on the Armature node") },
      { I18N_KEY("3D View"), I18N_KEY("Copy / Paste / Duplicate Scene"), MODKEY "+C / " MODKEY "+V / " MODKEY "+D", I18N_KEY("Copy the whole scene, paste it as a new scene, or duplicate it") },
      { I18N_KEY("3D View"), I18N_KEY("Render"), "F12 / " MODKEY "+F12", I18N_KEY("Render a still from the scene camera, or render the camera for its set duration") },

      // Terminal (right rail). The app keys are Cmd on macOS, Ctrl+Shift elsewhere, so plain Ctrl reaches the shell.
      { I18N_KEY("Terminal"), I18N_KEY("Terminal"), "Ctrl+`", I18N_KEY("Open the Terminal in the right rail, move the keyboard to it, or close it. Physical Ctrl on every system") },
      { I18N_KEY("Terminal"), I18N_KEY("Copy / Paste"), TERMKEY "+C / " TERMKEY "+V", I18N_KEY("Copy the selected text, or paste into the shell") },
      { I18N_KEY("Terminal"), I18N_KEY("Find in Terminal"), TERMKEY "+F", I18N_KEY("Search the terminal's text") },
      { I18N_KEY("Terminal"), I18N_KEY("New / Close Tab"), TERMKEY "+T / " TERMKEY "+W", I18N_KEY("Open a new terminal tab, or close this one") },
      { I18N_KEY("Terminal"), I18N_KEY("Clear"), TERMKEY "+K", I18N_KEY("Clear the screen") },
      { I18N_KEY("Terminal"), I18N_KEY("Scroll Back"), "Shift+PageUp / PageDown", I18N_KEY("Scroll the terminal's history a page at a time") },

      // Chat (the Terminal's chat face).
      { I18N_KEY("Chat"), I18N_KEY("Send / New Line"), "Return / Shift+Return", I18N_KEY("Send the message, or start a new line") },
      { I18N_KEY("Chat"), I18N_KEY("Pick @ or /"), "Up / Down, Return", I18N_KEY("Move through the node or command list, then take the highlighted one. Esc closes it") },
      { I18N_KEY("Chat"), I18N_KEY("Attach from Clipboard"), MODKEY "+V", I18N_KEY("Paste copied files or a copied picture into the message; copied text still pastes as text") },
      { I18N_KEY("Chat"), I18N_KEY("Close Picture"), "Esc", I18N_KEY("Close a picture opened full size") },
      { I18N_KEY("Chat"), I18N_KEY("Copy / Clear Selection"), MODKEY "+C / Esc", I18N_KEY("Copy the selected words of a message, or drop the selection") },
   };

   // The table as plain text for the agents (`infinite docs shortcuts`), English, this OS's keys.
   std::string ShortcutsText()
   {
      std::string out;
      const char* lastCat = nullptr;
      for (const auto& s : kShortcuts)
      {
         if (lastCat == nullptr || strcmp(lastCat, s.category) != 0)
         {
            out += std::string(out.empty() ? "" : "\n") + "## " + s.category + "\n";
            lastCat = s.category;
         }
         out += std::string(s.key) + "  " + s.action + ": " + s.description + "\n";
      }
      return out;
   }

   void DrawShortcutsTableBody(const char* idPrefix)
   {
      FormParts::PushReferenceStyle();
      static char filterBuf[128] = "";
      char filterId[64];
      snprintf(filterId, sizeof(filterId), "##%sfilter", idPrefix);
      FormParts::SearchInput(filterId, "Filter shortcuts...", filterBuf, sizeof(filterBuf), 250.0f);
      Ui::SameRow();
      if (filterBuf[0] != '\0' && FormParts::Button(L("Clear")))
         filterBuf[0] = '\0';

      Ui::Claim(ImVec2(0.0f, SectionCard::kPad));   // the first card reaches kPad above its cursor
      std::string filter = filterBuf;
      for (char& c : filter)
         c = (char)tolower((unsigned char)c);

      const char* lastCat = nullptr;
      bool inTable = false;

      for (const auto& s : kShortcuts)
      {
         if (!filter.empty())
         {
            // Match the English and the translated text, so either language finds the row.
            std::string text = std::string(s.category) + " " + s.action + " " + s.key + " " + s.description
                             + " " + T(s.category) + " " + T(s.action) + " " + HelpT(s.description);
            for (char& c : text)
               c = (char)tolower((unsigned char)c);
            if (text.find(filter) == std::string::npos)
               continue;
         }

         if (lastCat == nullptr || strcmp(lastCat, s.category) != 0)
         {
            if (inTable)
            {
               ImGui::EndTable();
               ImGui::Spacing();
               inTable = false;
            }
            lastCat = s.category;
            SectionCard::Begin(T(s.category));
         }

         if (!inTable)
         {
            char tableId[96];
            snprintf(tableId, sizeof(tableId), "%stbl_%s", idPrefix, s.category);
            if (ListRow::BeginTable(tableId, tok::help_windows_shortcuts_table_body_begin_table_layout, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
            {
               ImGui::TableSetupColumn(T("Action"), ImGuiTableColumnFlags_WidthFixed, tok::help_windows_shortcuts_table_body_col_w);
               ImGui::TableSetupColumn(T("Shortcut"), ImGuiTableColumnFlags_WidthFixed, tok::help_windows_column_col_w);
               // Explicit weight: with SizingStretchProp and no weight, a hidden first frame gave the column a NaN weight
               // (0/0), which reached the window content size (UBSan float-to-int, NAVTEST).
               ImGui::TableSetupColumn(T("Description"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
               ImGui::TableHeadersRow();
               inTable = true;
            }
         }

         if (inTable)
         {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(T(s.action));

            ImGui::TableSetColumnIndex(1);
            // Pale sky-blue reads fine on the dark table row background but
            // washes out against light mode's light row background - branch
            // it the same way every other themed accent-text spot in the
            // app does rather than leave it a fixed dark-mode-only colour.
            Ui::PushTextTone(app::AccentEmphasisSelected());
            ImGui::TextUnformatted(s.key);
            ImGui::PopStyleColor();

            ImGui::TableSetColumnIndex(2);
            ImGui::TextWrapped("%s", HelpT(s.description));   // HelpT: "{mod}" -> Cmd / Ctrl
         }
      }

      if (inTable)
         ImGui::EndTable();

      FormParts::PopReferenceStyle();
   }

   void DrawShortcutsWindow(bool* open)
   {
      // Every other floating dialog (Settings, Field editor, colour picker)
      // goes through PushElevatedPanelStyle - this one didn't, which is why
      // it was the one window still carrying a different backdrop/border/
      // rounding than the rest of the "material above the canvas" family.
      // Centering on first appearance matches Settings for the same reason
      // (see DrawSettingsWindow).
      FloatingWindow::Spec spec;   // same 16 pt inset as Settings; cards reach 8 pt into it
      spec.size = ImVec2(tok::help_windows_shortcuts_window_x, tok::help_windows_shortcuts_window_y);
      spec.placeCond = ImGuiCond_Appearing;
      const bool shortcutsVisible = FloatingWindow::Begin("All Shortcuts", open, spec);
      if (!shortcutsVisible)
      {
         FloatingWindow::End();
         return;
      }

      SectionCard::BeginWindow();
      DrawShortcutsTableBody("win_");
      SectionCard::EndWindow();
      FormParts::WindowEdge();
      FloatingWindow::End();
   }


   void DrawHelpWindow(bool* open)
   {
      // Same fix as DrawShortcutsWindow: this dialog was the other one
      // outside the PushElevatedPanelStyle treatment every other floating
      // window (Settings, Field editor, colour picker, All Shortcuts) gets,
      // which is why it kept rendering with the wrong backdrop/border in
      // light mode instead of the theme's actual panel colour.
      FloatingWindow::Spec spec;   // same 16 pt inset as Settings
      spec.size = ImVec2(tok::help_windows_window_x, tok::help_windows_window_y);
      spec.placeCond = ImGuiCond_Appearing;
      const bool helpVisible = FloatingWindow::Begin("Infinite - help & module reference", open, spec);
      if (!helpVisible)
      {
         FloatingWindow::End();
         return;
      }

      SectionCard::BeginWindow();
      FormParts::PushReferenceStyle(/*headerFill=*/false);   // each section is a card; the header is its title
      SectionCard::Begin();
      if (PanelKit::FoldHeader(L("Getting started"), true, true))
      {
         ImGui::TextWrapped("%s", T("Infinite is a node graph. Every node renders an image and passes it down a cable to the next one. A typical patch reads left to right:"));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Source (image, video, shape, noise, formula) makes a picture."));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Effects and Color nodes change it."));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Compositing nodes combine several pictures into one."));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Output shows the result, exports a PNG, or records a video."));
         ImGui::Spacing();
         ImGui::TextWrapped("%s", T("Nothing enforces that order - any output can feed any input, including back into effects for feedback-style chains."));
      }

      SectionCard::Begin();
      if (PanelKit::FoldHeader(L("Controls"), true, true))
      {
         if (ListRow::BeginTable("controls", tok::help_windows_window_begin_table_layout, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg))
         {
            ImGui::TableSetupColumn(T("Action"));
            ImGui::TableSetupColumn(T("How"));
            ImGui::TableHeadersRow();
            struct Row { const char* a; const char* b; };
            static const Row rows[] = {
               { I18N_KEY("Add a node"), I18N_KEY("Right-click or double-click the canvas, then type to filter - or press Shift+N anywhere (Shift+N again closes it)") },
               { I18N_KEY("Note on the canvas"), I18N_KEY("Press / and start typing. Double-click an existing note to edit it.") },
               { I18N_KEY("Connect"), I18N_KEY("Drag from a node's 'out' dot to another node's input dot") },
               { I18N_KEY("Modulate a parameter"), I18N_KEY("Drag a modulator's 'out' onto the small dot beside any slider") },
               { I18N_KEY("Colour from a photo"), I18N_KEY("Add a Palette node, give it a reference image, then drag its 'out' onto the square dot beside any colour swatch. Each new cable takes the next swatch; click a bound swatch to step it.") },
               { I18N_KEY("Type an exact value"), I18N_KEY("Double-click a slider") },
               { I18N_KEY("Pan the canvas"), I18N_KEY("Drag empty canvas") },
               { I18N_KEY("Rubber-band select"), I18N_KEY("Shift + drag") },
               { I18N_KEY("Duplicate"), I18N_KEY("{mod}+C / {mod}+V, or Shift+D / {mod}+D to duplicate in place") },
               { I18N_KEY("Select several"), I18N_KEY("Shift + drag a box around them, or Shift-click (or Ctrl-click) each one to add it. Then move, duplicate or delete as a group.") },
               { I18N_KEY("Delete"), I18N_KEY("Select, then Delete, Backspace or Shift+X") },
               { I18N_KEY("Delete a cable"), I18N_KEY("Click the cable, then press X") },
               { I18N_KEY("Viewport panel"), I18N_KEY("Shift+V toggles panel (or docks/undocks selected nodes)") },
               { I18N_KEY("Hide / show params"), I18N_KEY("Shift+H - the selected nodes, or every node when nothing is selected") },
               { I18N_KEY("Modulation matrix"), I18N_KEY("Shift+M toggles the docked matrix of every active binding") },
               { I18N_KEY("Audio engine on / off"), I18N_KEY("Shift+K, same as the top bar's Start/Stop Audio") },
               { I18N_KEY("Arrangement timeline"), I18N_KEY("Shift+T toggles the docked timeline. Once it has focus its own keys take over - see 'Arrangement timeline' below, or Menu > Help > Shortcuts for the full list.") },
               { I18N_KEY("Zoom"), I18N_KEY("Scroll (speed is adjustable in the Menu)") },
               { I18N_KEY("Play / pause everything"), I18N_KEY("Play button in the top bar") },
            };
            for (const Row& r : rows)
            {
               ImGui::TableNextRow();
               ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(T(r.a));
               ImGui::TableSetColumnIndex(1); ImGui::TextWrapped("%s", HelpT(r.b));
            }
            ImGui::EndTable();
         }
      }

      SectionCard::Begin();
      if (PanelKit::FoldHeader(L("Transport and modulation"), true, true))
      {
         ImGui::TextWrapped("%s", T("The top bar holds a global clock: Play/Pause, Rewind and BPM. Everything time-based reads from it - modulators, video playback and animated shaders - so pausing freezes the whole patch and changing the tempo retimes all of it at once."));
         ImGui::Spacing();
         ImGui::TextWrapped("%s", T("Modulator rates are given in beats, not seconds. A rate of 4 means one cycle every four beats, so it stays in time when you change the BPM."));
         ImGui::Spacing();
         ImGui::TextWrapped("%s", T("Every slider has a small dot to its left. Patch a modulator into that dot and the slider turns amber and becomes read-only - the value is now being driven. Delete the cable to take manual control back."));
      }

      SectionCard::Begin();
      if (PanelKit::FoldHeader(L("Arrangement timeline"), true, true))
      {
         ImGui::TextWrapped("%s", T("Shift+T opens a timeline docked beside the canvas. It does not replace the patch - it schedules it. A track ('lane') is video or audio, and every clip on it points at a node that already exists in your graph; the clip decides WHEN that node is heard or seen, not what it does."));
         ImGui::Spacing();
         ImGui::TextWrapped("%s", T("To build an arrangement:"));
         ImGui::Indent();
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Shift+J adds a video track, Shift+K an audio track (with the timeline focused)."));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Drag an audio, video or image file straight onto a track - it spawns the right source node on the canvas and makes a clip for it in one step."));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Or drag empty track space to draw a clip, then assign a source node to it from the inspector."));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Double-click a clip, track or group header to open its inspector (double-click again to close it)."));
         ImGui::Unindent();
         ImGui::Spacing();
         ImGui::TextWrapped("%s", T("Positions are in bars and beats, never seconds, so the whole arrangement retimes with the top bar's BPM. Audio clips from a file can follow project tempo: switch Sync on in the inspector and the clip is time-stretched by tempo / sample BPM, live, as you change the tempo. Switch it off and the clip plays at its native speed instead."));
         ImGui::Spacing();
         ImGui::TextWrapped("%s", T("Video tracks composite back to front, each clip with its own blend mode, opacity and brightness/contrast/saturation grade. Audio clips carry gain, pan, pitch and fades, summed per track. A clip's waveform is drawn from what was actually played, so a clip you have not played yet shows a flat line until the playhead has crossed it once."));
         ImGui::Spacing();
         ImGui::TextWrapped("%s", T("Two clips on different tracks should not share one source node: there is one playback position per node, so they cannot be retriggered independently. The inspector warns you when that happens, with a Make Unique button that gives the clip its own copy of the node - same inputs, same modulations, its own position."));
         ImGui::Spacing();
         ImGui::TextWrapped("%s", T("Right-click a track or group header to render or export just that track or group; the full patch export is still in the top bar."));
      }

      SectionCard::Begin();
      if (PanelKit::FoldHeader(L("Groups"), true, true))
      {
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Select nodes and press Ctrl+G (Cmd+G on macOS) to group them. Drag a node into or out of the box to change what belongs to it."));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("The fold button in the header, or Shift+G, collapses the group into one box. Cables and modulation keep working, and the box shows the group's video and audio outputs."));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Put a Macro node in a group and cable it to a setting. It becomes a control on the folded box, so you can play the group without opening it."));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Right-click a group and choose Save Group... to keep it with its media, then add it to any patch from the add-node search or Edit > Saved Groups..., where you can also rename and delete it."));
      }

      SectionCard::Begin();
      if (PanelKit::FoldHeader(L("Using Feedback"), true, true))
      {
         ImGui::TextWrapped("%s", T("A Feedback node outputs what its input produced on the PREVIOUS frame. That one-frame delay is the whole point: it lets you wire a cycle without the graph chasing its own tail forever."));
         ImGui::Spacing();
         ImGui::TextWrapped("%s", T("Feedback on its own does nothing visible - it is a delay, not an effect. It only earns its keep inside a loop. The classic patch:"));
         ImGui::Indent();
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Shape (or any source)  ->  Blend input A"));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Feedback  ->  Blend input B"));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Blend  ->  transform  (scale 1.02, small rotation)"));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("transform  ->  back into Feedback's input   <- this closes the loop"));
         ImGui::Unindent();
         ImGui::Spacing();
         ImGui::TextWrapped("%s", T("Now every frame is the previous frame, nudged, with the source drawn over the top - which gives you infinite-zoom tunnels, echoes and growth. Set the Blend to Screen or Lighten and lower the opacity so the history fades rather than saturating."));
         ImGui::Spacing();
         ImGui::TextWrapped("%s", T("If you just want trails, use the Trails node instead - it is that same loop wrapped into one node, with decay, drift, zoom and rotation built in. Reaction Diffusion is the other pre-wired feedback node: it needs no input at all and simulates a chemical system frame over frame."));
      }

      SectionCard::Begin();
      if (PanelKit::FoldHeader(L("Module reference"), true, false))
      {
         struct Entry { const char* name; const char* text; };
         struct Group { const char* category; std::vector<Entry> entries; };
         static const std::vector<Group> groups = {
            { "Source", {
#if defined(_WIN32)
               { "Image Source", I18N_KEY("Loads a still image. Opens the native file picker and decodes anything Windows Imaging Component can read - PNG, JPEG, TIFF, BMP, GIF, HEIF and the camera RAW formats WIC has a codec for.") },
#elif defined(__linux__)
               { "Image Source", I18N_KEY("Loads a still image. Opens the native file picker and decodes PNG, JPEG, BMP, GIF, TGA and HDR. Platform image codecs vary on Linux, so HEIC and camera RAW are not decoded here - convert them first.") },
#else
               { "Image Source", I18N_KEY("Loads a still image. Opens the native file picker and decodes anything macOS can read - PNG, JPEG, TIFF, HEIC, RAW and more.") },
#endif
               { "VMPC", I18N_KEY("16-pad video player: per-pad mode (one shot / gate / loop), sync, start / end window, speed, opacity, fade in / out; cut, crossfade or dip between clips; pads playable by mouse, CV pin or note 36-51.") },
               { "Video", I18N_KEY("Plays a video file. Position follows the transport, so it pauses with everything else. Loop and speed (including reverse) are available. Also outputs the clip's own audio track, if it has one, on the same transport-driven clock as the picture (audioEnabled/volume).") },
               { "Shape", I18N_KEY("Twenty vector primitives - circle, ellipse, rectangle, rounded rect, triangle, polygon, star, ring, cross, line, hexagon, heart, arrow, crescent, gear, superellipse, pie, teardrop, chevron and blob - with fill, stroke, feather and background. Each one is also directly spawnable as its own named node.") },
               { "Noise", I18N_KEY("Procedural noise: value, fBm, ridged, Voronoi, Worley edges, white, plus gradient Perlin and Simplex (single and fBm) that are identical on every GPU. Domain warping, octaves and colour mapping included.") },
               { "Draw", I18N_KEY("Paint straight onto the node preview. Six procedural brushes, eraser, spacing and jitter. Patch an image in to paint over it. Strokes can be recorded and replayed as an animation.") },
               { "Formula", I18N_KEY("A live GLSL shader. Pick a preset or press 'Edit GLSL...' to write your own; four knobs (uA-uD) are exposed for modulation.") },
               { "Shadertoy", I18N_KEY("Runs a shader pasted from shadertoy.com as it is: mainImage, buffers A-D and the Common tab. ch0-ch3 are the iChannel0-3 image pins; an unwired channel reads its buffer. A 'uniform float name; // lo..hi' line becomes a modulatable knob.") },
               { "Texture", I18N_KEY("Blender-standard procedural textures: Voronoi, Brick, Magic, Wave and Musgrave, each with its own parameter block.") },
               { "Text", I18N_KEY("Renders text using any font installed on the system, with size, colour, tracking, alignment and position.") },
               { "Ramp", I18N_KEY("A linear, radial, angular or diamond gradient with its own stops - the usual starting point for a mask or a Gradient Map source.") },
               { "Slideshow", I18N_KEY("Steps through a folder of images on a beat interval, with an optional crossfade.") },
#if defined(_WIN32)
               { "Video In", I18N_KEY("Live camera or capture input through Media Foundation - pick a device and a resolution from the node. Frames arrive on the device's own clock, so this one source does not pause with the transport.") },
#elif defined(__linux__)
               { "Video In", I18N_KEY("Live camera or capture input through V4L2 (/dev/video*) - pick a device and a resolution from the node. Frames arrive on the device's own clock, so this one source does not pause with the transport.") },
#else
               { "Video In", I18N_KEY("Live camera or capture input through AVFoundation - pick a device and a resolution from the node. macOS asks for camera permission the first time. Frames arrive on the device's own clock, so this one source does not pause with the transport.") },
#endif
               { "Audio Texture", I18N_KEY("Turns live audio into an image - scrolling spectrogram, waveform or level field - so any image effect downstream becomes an audio visualiser.") },
               { "Field Pixel", I18N_KEY("An image generated by a Field kernel you write yourself: the per-pixel counterpart of Field Effect, compiled rather than interpreted.") },
               { "Sketch", I18N_KEY("An image drawn by a JavaScript sketch you write: the loop-and-recursion counterpart of Field Pixel. Its param() calls become modulatable knobs, and it can load and animate an SVG.") },
            } },
            { "3D", {
               { "Render 3D", I18N_KEY("Rasterizes the geometry / camera / light / material graph into an image, with shadow mapping, ambient occlusion and HDR environment reflections (patch an HDRI node into its env input to replace the procedural sky). Antialiasing steps down automatically at large output sizes to stay inside GPU limits.") },
               { "Camera & Light", I18N_KEY("Camera is a 3D viewpoint patched into Render 3D's camera input. Light is a scene light - Render 3D reads up to three, and ignores any beyond that.") },
               { "Primitives & Mesh", I18N_KEY("Geometry covers 24 primitives (plane, cube, sphere, icosphere, torus, cylinder, cone, torus knot, capsule, tube, pyramid, prism, helix, supershape, the platonic solids, rounded cube, Mobius strip, Klein bottle, gear, star, disc, arrow), each also spawnable by name. Plus Model 3D (obj, ply, stl, usd, usdz), Text 3D, Curve, Ocean and Metaballs.") },
               { "Sketch 3D", I18N_KEY("A mesh built by a JavaScript sketch you write: the loop-and-recursion counterpart of Field Primitive. Its param() calls become modulatable knobs, and the result patches into Render 3D like any other geometry.") },
               { "Procedural Operations", I18N_KEY("Transform, Array, Subdivide, Solidify, Extrude, Wireframe, Triangulate, Normals, Explode, Twist, Smooth, Mirror, Screw, Decimate, Bevel, Inset, UV Project and Fur - plus Sculpt, Edit Mesh, Select and the ops that act only on its marked faces (Delete / Transform / Extrude Selected), Join Geometry's booleans (Union, Intersect, Difference), Displacement, Wrap and Merge by Distance.") },
               { "Point Distribution & Instancing", I18N_KEY("Mesh to Points / Edges / Faces, Distribute Points on Faces (area-weighted, random or Poisson), Distribute Points in Grid, Image to Points, Points to Vertices, Set Vertex Color, and Instance on Points to stamp a shape at every point in one instanced call.") },
               { "Audio Displacement", I18N_KEY("Deforms 3D vertex geometries in real-time driven by live audio frequencies or RMS waveforms.") },
               { "Particle System & Cloth", I18N_KEY("Particle System is a 3D emitter with gravity, drag and turbulence. Cloth is a pinned position-based sheet with wind, an optional ground plane and an optional collider mesh.") },
               { "Material, Mapping & HDRI", I18N_KEY("Material is the shading block Render 3D reads per slot (base colour, metal/rough, emission, texture inputs). Mapping controls how a texture is projected onto the geometry. HDRI supplies the environment map for reflections and the background.") },
               { "Field Primitive & Field Modifier", I18N_KEY("Signed-distance geometry written as Field kernels and combined/warped by modifiers, then meshed - the procedural counterpart to the fixed primitives.") },
            } },
            { "Shader", {
               { "Shading nodes", I18N_KEY("Shade Coord, Mapping, Image, Noise, Voronoi, Gradient, Brick, Checker, Math, Vector Math, Mix, Ramp, Map Range, Separate, Combine, Curves, Bump, Normal Map, Fresnel, Layer Weight and Geometry build a surface per shading point, the way Blender's shader nodes do. Chain them into a Material's field, albedo, roughness, metallic, normal, emission or opacity pin; the Material compiles the chain into one program for every Render 3D engine.") },
            } },
            { "Compositing", {
               { "Transform", I18N_KEY("Translate, scale, rotate, flip horizontal and flip vertical.") },
               { "Blend", I18N_KEY("Two inputs and 32 blend modes - the full Normal / Multiply / Screen / Overlay / Hue / Saturation / Colour / Luminosity set, plus Erase.") },
               { "Layer Stack", I18N_KEY("Four inputs stacked bottom-up: A is the base, D sits on top. Each layer has its own blend mode and opacity, and dragging a layer header reorders the whole layer.") },
               { "Scene 2D", I18N_KEY("The 2D View's document: node outputs, fills and groups stacked into one picture at the document's size. Right-click any node with a picture and choose Add to 2D View, then lay it out in the 2D View panel (Shift+2): V moves, C crops, H pans, Z zooms, B paints on a paint layer (pen pressure works), M, L and W select pixels; drag a handle to scale (Shift for free), drag outside a corner to rotate. Each layer has a blend mode, opacity, fill, lock, colour label, an optional node or painted pixel mask and clip to the layer below; a paint layer can be turned into a Draw node from its menu; groups pass through or isolate. P draws pen paths, U live shapes (rectangle, ellipse, polygon, star, line) with fill, stroke, dash and booleans, A edits points, T types point or box text; vector and text layers stay editable after reopen, take a vector mask, and turn into a Sketch or Text node from their menu. Drop an SVG on the 2D View to make it a vector layer. A layer only points at its node, so the node keeps animating and is never changed; a deleted node leaves its layer as source missing. F12 renders a picture and {mod}+F12 the animation, through an Output node.") },
               { "Switcher", I18N_KEY("Cycles between its connected inputs every N beats or seconds, with an optional crossfade. Can be pinned to one input with 'manual'.") },
               { "Fit", I18N_KEY("Resamples an input to a chosen resolution. Fit letterboxes, Fill crops, Stretch ignores aspect, Native passes through. Offset X/Y slides the result in output pixels (+ right, + up). Use it to make differently-sized sources composite predictably.") },
               { "Drop Shadow / Outer Glow / Colour Overlay", I18N_KEY("Layer-effect style filters.") },
               { "Alpha operators", I18N_KEY("The one family that edits an existing alpha channel rather than making a new one: Show Alpha (view the matte), Opacity, Set Alpha (take alpha from a second image's luminance), Alpha Invert, Alpha from Luma, Alpha Levels (choke or spread a soft edge) and Premultiply / Unpremultiply.") },
               { "Basic", I18N_KEY("Exposure, invert, posterize and threshold. Brightness/contrast, levels, HSL, colour balance and channel mixer no longer exist as standalone nodes - they are all sections of Color Adjustments now.") },
               { "Curves", I18N_KEY("Per-channel spline curve editor - drag control points on Red/Green/Blue/Luminance, Photoshop Curves-style.") },
               { "LUT", I18N_KEY("Applies a lookup-table image patched into the second input.") },
               { "Gradient Map", I18N_KEY("Remaps luminance onto a two-colour gradient.") },
               { "Color Adjustments", I18N_KEY("All-in-one grading chain - brightness/contrast, levels, colour balance, HSL, vibrance, tone shaper, channel mixer and an optional black & white stage - so a common grade doesn't need eight nodes wired in series.") },
               { "Color Ramp", I18N_KEY("Recolors any 0-1 grayscale input through user-authored stops, up to 32 of them, with linear, constant, Oklab or OKLCh interpolation (the Oklab modes mix perceptually, so blue-to-yellow stays bright instead of going grey; OKLCh also keeps saturation by travelling around the hue wheel). Unlike Gradient Map, it has no shape of its own - the shape comes from upstream.") },
               { "Predictive Coloring", I18N_KEY("Learns what 'graded' footage looks like for you and grades incoming frames toward it. Press Learn on already-graded footage to build a target profile (or leave self normalize on to auto-level/contrast without one); mix blends the grade in. Wander makes the grade gently drift among looks the profile has actually seen instead of solving to the exact same answer every frame.") },
#if defined(_WIN32)
               { "Remove Background", I18N_KEY("On-device segmentation with no network access and no API key: Windows has no Vision equivalent, so a small model (u2netp) ships with the build and runs through ONNX Runtime on the DirectML GPU provider, falling back to CPU when DirectML does not register - the node's header line says which. Both Subject and Person modes use the same model. Segmentation is expensive, so the mask is computed on this interval rather than every frame.") },
#elif defined(__linux__)
               { "Remove Background", I18N_KEY("On-device segmentation with no network access and no API key: a small model (u2netp) ships with the build and runs through ONNX Runtime on the CPU provider. Both Subject and Person modes use the same model. Segmentation is expensive, and CPU inference more so, so raise the interval for video rather than computing a mask every frame.") },
#else
               { "Remove Background", I18N_KEY("On-device segmentation via Apple Vision - no model download, no network, no key. Subject mode (any salient foreground) needs macOS 14, Person mode macOS 12; the node says so when the OS is too old. Segmentation is expensive, so the mask is computed on this interval rather than every frame.") },
#endif
               { "Feedback", I18N_KEY("Outputs the previous frame. Nothing visible on its own - it is the delay that makes a loop legal. See 'Using Feedback' above.") },
               { "Trails", I18N_KEY("A pre-wired feedback loop: decaying accumulation with drift, zoom, rotation and hue rotation. Reach for this before wiring a loop by hand.") },
               { "Optical Flow", I18N_KEY("How far each part of the picture moved since the last frame, as a vector per pixel (red and green carry x and y, in pixels of the input; blue is speed). Pyramidal Lucas-Kanade on the GPU. View Colour shows direction as hue and speed as brightness. Use it to push particles or displace a picture along the motion of a video.") },
               { "Time Machine", I18N_KEY("Shows each pixel from a different moment: it keeps the last frames and a grey map (the second input) says how far back every pixel looks, black is now and white is the oldest frame. A left-to-right ramp, the default with no map, gives a slit-scan. Length sets how many frames are kept (up to 60), Resolution how large they are stored (memory grows with it), Invert flips the map.") },
               { "Reaction Diffusion", I18N_KEY("Gray-Scott chemical simulation, six presets. Needs no input; patch one in and its luminance varies the feed rate so the pattern grows differently through light and dark.") },
            } },
            { "Effects", {
               { "Blur family", I18N_KEY("Gaussian, box, motion (angle + distance) and radial (with a centre point).") },
               { "Bloom / Diffuse Glow", I18N_KEY("Bloom isolates pixels above a threshold and blooms them outward. Diffuse Glow screens a blurred copy back over the image.") },
               { "Sharpen", I18N_KEY("Unsharp mask - blurs a copy and adds back the difference.") },
               { "Distortion", I18N_KEY("Twirl, pinch/punch, ripple, lens distortion (with chromatic aberration), displace and liquify. Position-dependent effects have Centre X/Y.") },
               { "Glitch family", I18N_KEY("Five kinds: the original combined glitch, RGB shift, scanlines, blocks, wave and datamosh.") },
               { "Symmetry", I18N_KEY("Symmetry (mirror about X, Y or both), Kaleidoscope (segment count, rotation, zoom) and Mirror Tile.") },
               { "Stylise", I18N_KEY("Halftone (mono or CMY-style colour), Sobel edge detection and Edge Outline.") },
               { "Pixelate / Noise / Vignette", I18N_KEY("Block pixelation, additive grain and a vignette with its own centre.") },
               { "Resynthesize", I18N_KEY("Each generation reads the previous one, so the image drifts away from the source. The XY pad blends four named mutation effects assigned to its corners; Randomise re-rolls which four. The orb's path can be recorded, looped and replayed in time.") },
            } },
            { "Modulators", {
               { "LFO", I18N_KEY("Sine, triangle, saw up/down, square and seeded sample-and-hold. Rate as a synced division, free beats or Hz; phase from the transport, free-running, or restarted by the trig input; plus phase and an output range.") },
               { "Random", I18N_KEY("A new random value every step, with adjustable smoothing between steps. The rate is synced to a note division, free beats or Hz. Seeded and deterministic, so rewinding replays the same sequence.") },
               { "Field Modulator", I18N_KEY("A modulator written in Field code: publish is its value, 0..1. Patch it in the Field Patcher, or start from Slow LFO, Triangle LFO, Pulse train or Skipping beat.") },
               { "Pattern", I18N_KEY("A 16-step sequencer with a drag-paint bar grid. Choose how many steps to use, or fit them to the time signature, and it loops through them one step every N beats. Optional glide and bipolar display.") },
               { "Math", I18N_KEY("Combines two modulators - add, subtract, multiply, divide, min, max, average, difference - with gain and offset. Unpatched inputs fall back to a constant.") },
               { "Compare", I18N_KEY("Outputs 1 when the comparison holds, 0 otherwise.") },
               { "Range to Range", I18N_KEY("Remaps one modulator's input range onto a different output range.") },
               { "Smoothing", I18N_KEY("Damps another modulator. Amount is a simple moving average (the default); Time glides with a time constant; Spring overshoots and settles with a frequency and damping. All three are the same at any frame rate.") },
               { "CV Recorder", I18N_KEY("Records any patched modulator - hit Rec, then it loops the take back with adjustable speed and low/high range.") },
               { "Velocity to CV", I18N_KEY("Turns note velocity into a 0..1 modulator with an adjustable velocity range.") },
               { "Envelope", I18N_KEY("Shapes an incoming modulator with an AHDSR contour (curved stages), gated by it crossing threshold, or per voice by each note of the synth it drives.") },
               { "Invert", I18N_KEY("Mirrors a modulator around a low/high pivot. Defaults to 0..1 for a classic 1-v flip; set low/high to match an unclamped source to mirror it correctly.") },
               { "Mod Curve", I18N_KEY("Remaps a modulator through a draggable transfer curve - an S-curve, staircase, or exponential response, all things a slider can't express.") },
               { "MSEG", I18N_KEY("A drawn shape played over time: breakpoints with a bend per segment, tempo-synced, with a loop or sustain point and retrigger from the trig input.") },
               { "Voice Spread", I18N_KEY("A value per note of a chord, spread across low..high: linear, golden ratio, primes or alternate.") },
               { "Note Expression", I18N_KEY("Each note's own MPE pressure or slide, per voice into a synth knob.") },
               { "Predictive LFO", I18N_KEY("Learns where you leave a knob and how you move it, then continues, settles and wanders like you. Shift-drag a driven knob to correct it.") },
               { "Predictive Macro", I18N_KEY("Your predictive macro faders: few faders drive many parameters based on learned co-movement PCA.") },
               { "Predictive Modulator", I18N_KEY("Learns a small dynamical model of a single patched-in modulator, then free-runs it on its own once Learn stops.") },
            } },
            { "Macros", {
               { "Macro Controls", I18N_KEY("Macro Knob, Macro Slider, Macro Bipolar Knob, Macro XY, Macro Toggle, Macro Trigger, Macro NumBox, Macro Radio Selector, and Macro Step Gate - unified live performance controls surfaced in the Performance Matrix.") },
            } },
            { "Utility", {
               { "Output", I18N_KEY("Terminal node. Shows the final image, exports a PNG, and records an H.264 .mov at a chosen frame rate. Recording captures the cooked output, so what you see is what is written.") },
#if defined(_WIN32)
               { "Syphon Out", I18N_KEY("Broadcasts video, 3D renders, or visual shaders to other Windows applications in real-time via Spout, zero-copy GPU texture sharing.") },
#elif !defined(__APPLE__)
               { "Syphon Out", I18N_KEY("Syphon/Spout texture sharing is not available on Linux.") },
#else
               { "Syphon Out", I18N_KEY("Broadcasts video, 3D renders, or visual shaders to other macOS applications in real-time via zero-copy GPU texture sharing.") },
#endif
               { "NDI Out", I18N_KEY("Publishes the connected image as a named NDI video source on the local network (OBS, vMix, Resolume, NDI Studio Monitor). Video only, no audio. Needs the free NDI runtime from ndi.video; without it the node says so and everything else works. NDI(R) is a registered trademark of Vizrt NDI AB.") },
#if defined(_WIN32)
               { "Syphon In", I18N_KEY("Receives a video texture published by another Windows application over Spout, zero-copy on the GPU. Pick a publisher from the node's list.") },
#elif !defined(__APPLE__)
               { "Syphon In", I18N_KEY("Syphon/Spout texture sharing is not available on Linux, so this node has no sources to receive from.") },
#else
               { "Syphon In", I18N_KEY("Receives a video texture published by another macOS application over Syphon, zero-copy on the GPU. Pick a publisher from the node's list.") },
#endif
               { "NDI In", I18N_KEY("Receives any NDI video source on the network as an image - pick it from the list, which rescans in the background. Video only, no audio. Needs the free NDI runtime from ndi.video. NDI(R) is a registered trademark of Vizrt NDI AB.") },
               { "Audio In", I18N_KEY("Live input from an audio device - the input side of the same engine Audio Out feeds. Choose the device in Settings > Audio.") },
               { "Field Graph", I18N_KEY("Plots any Field kernel's output as a curve or surface, so you can see what a kernel does before patching it into Field Effect, Field Synth or Field Pixel.") },
               { "Projection", I18N_KEY("Warp, corner-pin and perspective-correct an image for projectors, flat walls, or curved screens, with built-in alignment test patterns and custom resolution target.") },
               { "OSC Receive", I18N_KEY("Listens on a UDP port for Open Sound Control messages matching an address pattern, and reports the last received value as a modulator (remapped through low/high). Behaves like LFO/Random - patch its output onto any slider's modulation pin. To drive the patch itself from a script or controller instead - set, query or listen to any param, add, remove or connect nodes - send OSC to 127.0.0.1:9100 (/infinite/node/<index>/<param>); no node needed.") },
               { "OSC Send", I18N_KEY("Sends its patched modulator input as an Open Sound Control message (address + float) to a host:port over UDP, on change (past an epsilon) or at least every interval - the one node in the patch with no output of its own.") },
               { "MIDI Out", I18N_KEY("Sends a note cable to a hardware or virtual MIDI device on one channel, so Infinite can play an external synth. Panic releases anything stuck.") },
               { "Audio Out, Gain, Mixer, Splitter, Blend Audio", I18N_KEY("The audio routing family. Audio Out is the terminal node. Every audio input pin takes exactly one cable, so Mixer is the only node that sums (4-8 slots, each with gain/pan/mute/solo) and Splitter is the only fan-out point (or, with bands set, a 2-4 band Linkwitz-Riley crossover whose bands sum flat). Gain is a single dB stage with a meter; Blend Audio is an equal-power crossfade between two inputs.") },
            } },
            { "Notes", {
               { "MIDI Notes", I18N_KEY("External hardware MIDI controller input, note record, and polyphonic voice dispatch. Note cables carry pitch/velocity/gate, not audio - they end at a synth.") },
               { "Keyboard", I18N_KEY("An interactive on-screen piano plus laptop-keyboard typing (Musical Typing layout) - the hardware-free way to play or test a patch.") },
               { "Arpeggiator", I18N_KEY("Tempo-synced arpeggiation patterns (Up, Down, Up/Down, Random, Chord, As-Played), octave span, and gate length.") },
               { "Quantizer & Chorder", I18N_KEY("Quantizer snaps incoming notes to a scale and mode (the standard modes through Chromatic). Chorder builds a chord from each single note it is given.") },
               { "Bouncing Balls", I18N_KEY("Physics-based gravity bounce note generator (up to 12 balls, with speed, size, and range controls) creating organic rhythmic polyrhythms as balls hit walls.") },
               { "Note Transpose, Pitch Bend, Velocity Curve", I18N_KEY("Pitch shifting, interval offset, pitch wheel modulation, and non-linear velocity mapping curves.") },
               { "Gate, Humanizer, Glide", I18N_KEY("Note gate length shaping, timing/velocity jitter humanization, and portamento glide.") },
               { "Predictive Notes, Predictive Quantize, Predictive Velocity", I18N_KEY("Predictive Notes learns a played phrase as a Markov model and plays on in that style. Predictive Quantize learns the actual spacing between your onsets and pulls future timing toward it - a groove template, not Quantizer's fixed grid. Predictive Velocity learns the shape of your own dynamic range and remaps future velocities onto it, instead of Velocity Curve's one fixed exponent.") },
               { "Predictive Rhythm", I18N_KEY("Single note input, same shape as Predictive Notes, but pitch is learned as an interval from a 'root' note rather than an absolute pitch. Root auto-detects to the most common learned note and is then a plain param - the pattern's relPitch is fixed by what was learned, but changing root after the fact transposes playback live without relearning, since resolution happens at play time against whatever root is currently selected.") },
               { "Note Stack", I18N_KEY("Polyphonic chord generator, harmony generator, and interval stacking.") },
            } },
            { "Synths", {
               { "Wavetable", I18N_KEY("Multi-voice polyphonic wavetable oscillator (up to 8 voices) with two independent A/B wavetable engines crossfaded against each other, wavetable position morphing, detuned unison, and integrated stereo spread.") },
               { "Analog", I18N_KEY("Virtual-analog polyphonic synth with dual oscillators, unevenly detuned unison stacking, osc hard sync, sub-oscillator, noise, pre-filter drive, nonlinear ZDF Moog ladder, MS-20, diode ladder and SVF filters, dual-path stereo spread, and amp ADSR.") },
               { "Partials", I18N_KEY("Playable resynthesis: a sample becomes tracked partials plus noise, played at any pitch with its formants kept, thinned, sped up or morphed into a second sample.") },
               { "String", I18N_KEY("Physically modelled string: pluck, bow or strike a waveguide string on a wooden body, always in tune; position, tone, decay and stiffness shape it.") },
               { "Wind", I18N_KEY("Physically modelled wind: clarinet, sax, flute or brass, blown by the note; breath, tone, noise and vibrato shape it.") },
               { "Piano", I18N_KEY("Physically modelled grand, Rhodes and Wurlitzer: hammers on stretched strings and a soundboard, or on a tine or reed read by its pickup through an amp; hardness, tone, decay and stiffness shape it.") },
               { "Membrane", I18N_KEY("Physically modelled drums and handpan: tom, timpani, tabla, handpan or bayan with radial strike position, nonlinear tension pitch glide and air cavity resonance.") },
               { "FM", I18N_KEY("4-operator FM synth: 11 algorithms, ratio or fixed frequency, a level and ADSR per operator, and feedback on operator 4.") },
               { "Sample Player", I18N_KEY("High-resolution multi-sample player with pitch tracking, root note detection, start/end trimming, loop crossfades, and one-shot playback.") },
               { "Generate Samples", I18N_KEY("A sample player that makes its own loop: a music style, a part (all, synths, pads, plucks, percussion, drums), a seed and a length render 1-8 bars on a background thread, loudness-matched, saved as a recipe and rendered again on reopen, or kept as a wav.") },
               { "Drum Sequencer", I18N_KEY("8-lane, up to 32-step pattern drum sequencer with a 141-groove library and bundled kit, individual sample slots, per-step velocity, swing, choke groups, per-lane mute/solo, decay envelopes, and .mid pattern import (drop a file or use the My grooves folder).") },
              { "MPC", I18N_KEY("16-pad sample player: per-pad mode (one shot / gate / loop), sync (free or quantised to a division), volume, pitch, pan, speed, fine tune, fade in / out; polyphonic; pads playable by mouse, CV pin or note 36-51.") },
                   { "Looper", I18N_KEY("Live audio looper: record, play, overdub and clear with tempo-synced take lengths and interface latency compensation.") },
               { "Slicer",I18N_KEY("Transient- or grid-sliced sample playback: chops a loaded sample into up to 64 slices and maps them chromatically from MIDI note 36, with draggable slice markers, a per-slice attack/decay pair, and a crossthrough toggle that lets a slice run past its own boundary.") },
               { "Equation Synth", I18N_KEY("Real-time bytebeat and mathematical expression synthesis evaluating user formulas with dynamic variables (t, x, y, inputs).") },
               { "Wave Terrain", I18N_KEY("2D terrain trajectory orbital synthesis - a moving point traces a path across a height-mapped surface to generate a waveform.") },
               { "Spectral Synth", I18N_KEY("Image-to-spectral additive resynthesis, MetaSynth-style: any image, drawing or live video patched in is read as a spectrogram and rebuilt from 64-256 sine partials - X is time, Y is frequency, brightness is amplitude, and hue can become stereo position.") },
               { "Granular", I18N_KEY("Granular synthesis over a loaded or recorded sample: grain length and density set the texture, position/scan and freeze set where the cloud reads from, and the random position/length/pitch/pan controls plus reverse probability are what make it a cloud rather than a stutter.") },
               { "Paul Stretch", I18N_KEY("Extreme time-stretching built for factors where seconds become minutes of evolving ambient texture, via large-window FFT with phase randomisation, plus spectral pitch shift, frequency shift and unison detune.") },
               { "Metallic", I18N_KEY("Physical modelling for struck and plucked metal - bells, gongs, bars, plates, chimes, tines, strings - via extended Karplus-Strong waveguides and inharmonic modal resonator banks.") },
               { "Oscillator", I18N_KEY("Four classic waveforms (sine, triangle, saw, square) with an interactive amp envelope, unison, filter, hard sync and fine/coarse tuning.") },
               { "Molder & Grain Molder", I18N_KEY("Molder decomposes a sample into tracked harmonic partials plus a real residual, then mutates a parameter genome and re-renders from it, each roll walking further from the last. Grain Molder rearranges grains along a blend between original position and a per-grain metric (level, brightness, random).") },
               { "Field Notes", I18N_KEY("A note node whose body is a Field script. The script runs per sample against the transport beat; note(pitch, vel, len) inside an if sends a note out (len in beats, 0 holds as long as the incoming note). tick(div) fires on each beat division, deg(d) is a scale degree under Root/Scale, rand() is 0..1. Wire it into any synth or MIDI-out. publish scalar output adds a modulator pin carrying whatever publish holds. Boxes opens it in the Field Patcher.") },
               { "Field Synth", I18N_KEY("A polyphonic synth whose voice is a Field kernel you write yourself, compiled to a sample-domain register machine - the note-driven counterpart of Field Effect.") },
            } },
            { "Audio Effects", {
               { "Audio Filter", I18N_KEY("Multi-mode filter: state-variable (LP12/24/36, HP), BP, Notch, Peak, comb, and driven ladder, MS-20 and diode models with self-oscillating resonance.") },
               { "Compressor", I18N_KEY("A compressor in four styles (clean, bus, opto, FET) with peak or RMS detection, threshold, ratio, attack, release, makeup and an external sidechain input, over a live static transfer curve. Limiter is its own separate node.") },
               { "Delay & Reverb", I18N_KEY("Tempo-synced ping-pong / stereo bounce delay, feedback filters, high-density Feedback Delay Network (FDN) reverberator with predelay and damping.") },
               { "Stutter & Glitch", I18N_KEY("Beat-synced buffer repeater, freeze, reverse playback, and granular slice retriggering.") },
               { "Wavetable Shaper", I18N_KEY("Non-linear transfer curve distortion, saturation drive, bias, and anti-aliased oversampled waveshaping.") },
               { "EQ", I18N_KEY("Five-band parametric equalizer - low shelf, three peaks and a high shelf by default, each switchable to shelf / peak / HP12 / LP12 and independently on or off - over an interactive frequency response display. Drag a band's dot for frequency and gain, Shift-drag for Q.") },
               { "Resonator Bank", I18N_KEY("Up to 16 parallel bandpass resonators forming a tuned modal filter bank, including a 'Metallic' tuning mode.") },
               { "Cycle Shaper", I18N_KEY("Single-cycle waveform distortion and crossfade shaper.") },
               { "Key-Snap", I18N_KEY("Snaps every spectral peak of the sound to the nearest note of a scale, polyphonically.") },
               { "Shape Resonator", I18N_KEY("Rings the vibration modes of a geometry input.") },
               { "Saturator", I18N_KEY("Three saturation stages (tube, tape, diode, fold, rectify, crush), wired serial, parallel, mid-side, 3-band or feedback.") },
               { "Convolution Reverb", I18N_KEY("Reverb from a room you design (shape, size, material, distance, decay, spread) or from a loaded impulse response file.") },
               { "Spectrum Slide", I18N_KEY("Morphs one sound into another by sliding spectral peaks instead of cross-fading.") },
               { "Spectral Blur & Frequency Shifter", I18N_KEY("FFT spectral domain phase smearing, freeze, and frequency SSB modulation.") },
               { "Field Effect", I18N_KEY("An audio effect whose DSP is a Field kernel you write in the node, compiled to a sample-domain register machine rather than interpreted. Field Synth is its note-driven sibling and Field Graph plots what a kernel does.") },
               { "Spectral Field", I18N_KEY("A spectral effect whose kernel you write in the node and which runs once per FFT bin: filters, freezes, pitch and frequency shifts, flips, robot and whisper voices, cross-synthesis.") },
#if defined(_WIN32)
               { "Plugin", I18N_KEY("Hosts third-party VST3 effects, with full state save/restore and parameter automation through mapped modulation pins. The plugin's own editor opens in its own native window. Audio Units are a macOS-only format and are not available here. A plugin with a sidechain input (most compressors and gates) gets a \"sidechain\" pin: patch the key signal there, and switch the plugin itself to its external sidechain.") },
#elif defined(__linux__)
               { "Plugin", I18N_KEY("Hosts third-party VST3 effects, with full state save/restore and parameter automation through mapped modulation pins. The plugin's own editor opens in its own X11 window. Audio Units are a macOS-only format and are not available here. A plugin with a sidechain input (most compressors and gates) gets a \"sidechain\" pin: patch the key signal there, and switch the plugin itself to its external sidechain.") },
#else
               { "Plugin", I18N_KEY("Hosts third-party Audio Unit and VST3 effects, with full state save/restore and parameter automation through mapped modulation pins. The plugin's own editor opens in its own native window. A plugin with a sidechain input (most compressors and gates) gets a \"sidechain\" pin: patch the key signal there, and switch the plugin itself to its external sidechain.") },
#endif
            } },
         };

         for (const Group& group : groups)
         {
            FormParts::Heading(group.category);
            for (const Entry& entry : group.entries)
            {
               ImGui::Bullet();
               ImGui::TextUnformatted(entry.name);
               ImGui::Indent();
               ImGui::PushTextWrapPos(0.0f);
               ImGui::TextDisabled("%s", HelpT(entry.text));
               ImGui::PopTextWrapPos();
               ImGui::Unindent();
            }
         }
      }

      SectionCard::Begin();
      if (PanelKit::FoldHeader(L("Tips"), true, false))
      {
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Put a Fit node before a Blend or Layer Stack when your sources are different sizes."));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Modulate a Switcher's 'every' with an LFO for irregular cutting."));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Chain a Math node off two LFOs at different rates to get slow drifting motion."));
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("A node's output can feed several inputs at once - it only renders once per frame."));
#if defined(_WIN32)
         ImGui::Bullet(); ImGui::TextWrapped(T("Settings and the last graph layout are stored in %%APPDATA%%\\Infinite."));
#elif defined(__linux__)
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Settings and the last graph layout are stored in $XDG_CONFIG_HOME/Infinite (~/.config/Infinite by default)."));
#else
         ImGui::Bullet(); ImGui::TextWrapped("%s", T("Settings and the last graph layout are stored in ~/Library/Application Support/Infinite."));
#endif
      }

      SectionCard::EndWindow();
      FormParts::PopReferenceStyle();
      FormParts::WindowEdge();
      FloatingWindow::End();
   }
}
