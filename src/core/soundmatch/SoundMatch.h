#pragma once

// Sound to patch: given a clean sound and the same sound through an effect,
// write the effect as a Field Effect kernel with its knobs tuned to match.
//
// The method follows InvDSP (arXiv 2612.38842; MIT reference at
// github.com/zmk5566/InvDSP): measure the pair with probes, have someone
// propose a structure with a range per knob, tune the knobs by gradient-free
// search against a multi-resolution STFT plus modulation loss, feed back what
// is still wrong, repeat. No code is taken from it, no model is trained.
//
// Nothing here depends on the app: tools/soundmatch builds it on its own.
// Nothing here runs on the audio thread.

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace SoundMatch
{
   struct Clip
   {
      std::vector<float> l, r; // same length; a mono file has r == l
      double sampleRate = 48000.0;

      int Frames() const { return (int)l.size(); }
      bool Mono() const { return l == r; }
   };

   // WAV only (PCM 16/24/32 or float). The app decodes other formats itself.
   bool ReadWav(const std::string& path, Clip& out, std::string& error);
   bool WriteWav(const std::string& path, const Clip& clip, std::string& error); // 32-bit float
   Clip Resample(const Clip& in, double sampleRate);

   // ---------------------------------------------------------------- loss
   struct Errors
   {
      double total = 0.0;    // stft + 0.45 * spectrum + 0.35 * movement
      double stft = 0.0;     // mean |dB| over two STFT resolutions
      double spectrum = 0.0; // mean |dB| of the long-term average spectrum
      double movement = 0.0; // mean |dB| between the gain-movement spectra, 0.5-12 Hz
   };

   // Everything about the target that the loss needs, worked out once.
   class Target
   {
   public:
      Target(const Clip& dry, const Clip& wet);
      ~Target();
      Errors Compare(const Clip& candidate) const; // candidate as long as dry/wet
      const Clip& Dry() const;
      const Clip& Wet() const;

   private:
      struct Impl;
      std::unique_ptr<Impl> mImpl;
   };

   // Energy of (wet - candidate) over energy of wet, in dB. 0 dB = no better
   // than silence, more negative is closer. Sensitive to phase and timing.
   double ResidualDb(const Clip& wet, const Clip& candidate);

   // -------------------------------------------------------------- compare
   // Any two sounds, not only the same performance: what differs, in words an
   // agent or a person can act on.
   struct Difference
   {
      std::string what; // "loudness", "tone", "pitch", "timing", "shape", "movement", "width"
      std::string text;
      double weight = 0.0; // larger first
   };

   // One steady tone inside a sound: what an additive or modal patch needs.
   struct Partial
   {
      double hz = 0.0;
      double db = 0.0;   // its loudest, 0 = a full-scale sine
      double fall = 0.0; // seconds from there to 20 dB down; -1 = still within 20 dB at the end
   };

   // The strongest partials, lowest first. Noise gives a few meaningless ones.
   std::vector<Partial> Partials(const Clip& sound, int most = 24);

   struct Comparison
   {
      double error = 0.0; // the matcher's loss; 0 = identical
      std::vector<Difference> differences;
   };

   // `yours` is resampled to the reference's rate; the shorter one is padded with silence.
   Comparison CompareSounds(const Clip& reference, const Clip& yours);

   // One try in a compare-and-adjust loop, kept in a folder.
   struct LoopState
   {
      int round = 0, bestRound = 0, limit = 0;
      double error = 0.0, best = 0.0, first = 0.0;
      bool improved = false, stop = false;
      std::string why; // why to stop; "" = go on
   };

   // Writes reference.wav, first.wav, best.wav (and best.inf when `patch` is
   // given) and adds a line to rounds.txt. A different reference in the same
   // folder starts again.
   bool KeepRound(const std::string& dir, const Clip& reference, const Clip& yours, const std::string& patch,
                  double error, int limit, LoopState& state, std::string& failure);

   // --------------------------------------------------------------- probes
   struct Peak
   {
      double hz = 0.0, db = 0.0; // db above (below) the surrounding trend
   };

   struct Echo
   {
      double ms = 0.0, level = 0.0; // level relative to the direct sound, signed
   };

   struct Probes
   {
      double seconds = 0.0;
      double levelDb = 0.0; // wet RMS minus dry RMS
      double bandHz[10] = {};
      double bandDb[10] = {}; // wet minus dry per octave band
      bool bandValid[10] = {};
      std::vector<Peak> resonances;
      double lowCutHz = 0.0;  // 0 = no low cut seen
      double highCutHz = 0.0; // 0 = no high cut seen
      double compressionDb = 0.0; // gain of quiet passages minus gain of loud ones
      bool compressionKnown = false;
      double crestDryDb = 0.0, crestWetDb = 0.0;
      double harmonicShiftDb = 0.0; // extra high end on loud frames against quiet ones
      double coherence = 1.0;       // 200 Hz - 4 kHz; low = not a static linear filter
      double modRateHz = 0.0, modDepthDb = 0.0, modExplained = 0.0, modPhase = 0.0;
      std::string modWhere; // "all", "low" or "high"; empty = no steady movement
      std::vector<Echo> echoes;
      double decaySeconds = 0.0; // time for the tail to fall 60 dB; 0 = none seen
      bool diffuseTail = false;  // a dense tail: reverb, which this matches poorly
      double widthDryDb = -120.0, widthWetDb = -120.0; // side over mid
      double latencyMs = 0.0;
      std::vector<std::string> warnings;
   };

   Probes Measure(const Clip& dry, const Clip& wet);
   std::string Describe(const Probes& p);

   // ------------------------------------------------------------------ fit
   struct Knob
   {
      std::string name;
      double value = 0.0, lo = 0.0, hi = 1.0;
   };

   // A compiled Field Effect kernel, rendered the way the node renders it.
   class Kernel
   {
   public:
      Kernel();
      ~Kernel();
      bool Compile(const std::string& code, std::string& error);
      const std::vector<Knob>& Knobs() const; // value = the declared default
      // False when the kernel produced NaN or infinity.
      bool Render(const Clip& in, const std::vector<double>& values, Clip& out) const;

   private:
      struct Impl;
      std::unique_ptr<Impl> mImpl;
   };

   struct FitResult
   {
      std::vector<Knob> knobs; // at their fitted values
      Errors start, best;
      int tries = 0;
      std::vector<std::string> atLimit; // "drive = 30 (at its maximum)"
      Clip audio;
   };

   // Coordinate pattern search, then a sparse 1+1 evolution search.
   FitResult Fit(const Kernel& kernel, const Target& target, int budget, unsigned seed,
                 const std::atomic<bool>* cancel = nullptr);

   // `code` with each `param` default replaced by the fitted value.
   std::string WithDefaults(const std::string& code, const std::vector<Knob>& knobs);

   // --------------------------------------------------------------- match
   // One turn with whatever writes the structure. `conversation` is every
   // prompt and reply so far joined up, for agents with no session of their
   // own; `prompt` is just this turn's.
   using Agent = std::function<bool(const std::string& prompt, const std::string& conversation,
                                    std::string& reply, std::string& error)>;

   struct Options
   {
      Agent agent;      // none = try the built-in structures
      int rounds = 3;   // agent rounds
      int budget = 180; // knob tries per round
      unsigned seed = 1;
      const std::atomic<bool>* cancel = nullptr;
      std::function<void(const std::string&)> progress;
   };

   struct Round
   {
      std::string source; // "agent round 1", "built-in: echo"
      std::string code;   // with fitted defaults
      std::string error;  // compile error or agent failure; no fit then
      Errors errors;
      int tries = 0;
      std::vector<std::string> atLimit;
   };

   struct Result
   {
      bool ok = false;
      std::string error;
      std::string code;
      std::string source;
      Errors before, after; // dry against target, result against target
      double residualBeforeDb = 0.0, residualAfterDb = 0.0;
      std::vector<Knob> knobs;
      std::vector<Round> rounds;
      Probes probes;
      Clip dry, target, audio; // as analysed: same rate and length
   };

   Result Match(const Clip& dry, const Clip& wet, const Options& options);

   // The analysed length: files longer than this are cut.
   constexpr double kMaxSeconds = 12.0;

   // A patch: Audio File (the clean sound) -> Field Effect (the result) -> Audio Out.
   std::string PatchText(const std::string& dryPath, const std::string& code);

   // result.wav, clean.wav, target.wav (as analysed), effect.field and match.inf in `dir`.
   bool SaveResult(const std::string& dir, const std::string& dryPath, const Result& result, std::string& error);

   // The first fenced code block of a reply; "" when there is none.
   std::string CodeBlock(const std::string& reply);
   std::string AgentPrompt(const Probes& p);
}
