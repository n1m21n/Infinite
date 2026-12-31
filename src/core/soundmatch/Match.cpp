// The knob search and the outer loop of SoundMatch.h.
#include "SoundMatch.h"

#include "platform/AppPaths.h"
#include <filesystem>

#include "core/field/BackendRegister.h"
#include "core/field/SampleRuntime.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>

namespace SoundMatch
{
namespace
{
   bool Stopped(const std::atomic<bool>* cancel) { return cancel != nullptr && cancel->load(); }

   std::string Num(double v)
   {
      char b[32];
      std::snprintf(b, sizeof b, "%.5g", v);
      return b;
   }

   // Small fixed generator, so a run repeats bit for bit on every platform.
   struct Random
   {
      uint32_t s;
      double Uniform()
      {
         s ^= s << 13;
         s ^= s >> 17;
         s ^= s << 5;
         return (s >> 8) * (1.0 / 16777216.0);
      }
      double Normal()
      {
         const double a = std::max(1e-9, Uniform()), b = Uniform();
         return std::sqrt(-2.0 * std::log(a)) * std::cos(6.283185307179586 * b);
      }
   };

   // Where a knob sits, 0..1. Frequencies, times and drives move by ratio.
   struct Scale
   {
      double lo, hi;
      bool log, wraps;

      explicit Scale(const Knob& k)
         : lo(k.lo), hi(k.hi), log(k.lo > 0.0 && k.hi / k.lo >= 10.0), wraps(k.name.find("phase") != std::string::npos)
      {
      }
      double Value(double u) const { return log ? lo * std::pow(hi / lo, u) : lo + u * (hi - lo); }
      double Unit(double v) const
      {
         if (!(hi > lo))
            return 0.0;
         v = std::clamp(v, lo, hi);
         return log ? std::log(v / lo) / std::log(hi / lo) : (v - lo) / (hi - lo);
      }
      double Keep(double u) const { return wraps ? u - std::floor(u) : std::clamp(u, 0.0, 1.0); }
   };
}

// ------------------------------------------------------------------ kernel
struct Kernel::Impl
{
   Field::SampleProgram program;
   std::vector<Knob> knobs;
};

Kernel::Kernel() : mImpl(new Impl) {}
Kernel::~Kernel() = default;

bool Kernel::Compile(const std::string& code, std::string& error)
{
   mImpl->program = Field::SampleProgram{};
   mImpl->knobs.clear();
   Field::FieldError err;
   if (!Field::CompileSampleProgram(code, nullptr, mImpl->program, err, false, /*noiseHost*/ true))
   {
      error = "line " + std::to_string(err.span.line) + ": " + err.message;
      if (!err.hint.empty())
         error += " (" + err.hint + ")";
      return false;
   }
   if (!mImpl->program.declaredInputs.empty())
   {
      error = "an effect can only use `in`; extra audio inputs are not allowed here";
      return false;
   }
   for (const Field::SampleParamSlot& p : mImpl->program.params)
      mImpl->knobs.push_back({ p.name, p.defaultValue, p.minValue, p.maxValue });
   return true;
}

const std::vector<Knob>& Kernel::Knobs() const { return mImpl->knobs; }

bool Kernel::Render(const Clip& in, const std::vector<double>& values, Clip& out) const
{
   const Field::SampleProgram& prog = mImpl->program;
   float params[Field::kSampleMaxParams] = {};
   for (size_t i = 0; i < values.size() && i < prog.params.size(); i++)
      params[i] = (float)values[i];

   out.sampleRate = in.sampleRate;
   out.l.assign(in.Frames(), 0.0f);
   out.r.assign(in.Frames(), 0.0f);
   const bool mono = in.Mono();
   std::vector<float> delay, table, dsp;
   for (int ch = 0; ch < (mono ? 1 : 2); ch++)
   {
      const std::vector<float>& x = ch == 0 ? in.l : in.r;
      std::vector<float>& y = ch == 0 ? out.l : out.r;
      float regs[Field::kSampleMaxRegs] = {};
      float cur[Field::kSampleMaxStateCells] = {}, next[Field::kSampleMaxStateCells] = {};
      for (size_t i = 0; i < prog.state.size(); i++)
         cur[i] = next[i] = prog.state[i].initialValue;
      delay.assign(Field::kSampleMaxDelayCells, 0.0f);
      table.assign(Field::kSampleMaxTableCells, 0.0f);
      for (const Field::SampleTable& t : prog.tables)
         std::fill(table.begin() + t.bufferOffset, table.begin() + t.bufferOffset + t.length, t.initialValue);
      dsp.assign(Field::kSampleMaxDspFloats, 0.0f);
      int cursors[Field::kSampleMaxDelayLines] = {};

      Field::SampleRuntimeInput rin;
      uint32_t rng = Field::kSampleNoiseSeed;
      rin.rng = &rng;
      rin.sr = (float)in.sampleRate;
      rin.paramVals = params;
      rin.stateCur = cur;
      rin.stateNext = next;
      rin.delayBuf = delay.data();
      rin.delayCursors = cursors;
      rin.tableBuf = table.data();
      rin.dspState = dsp.data();
      const size_t stateBytes = prog.state.size() * sizeof(float);
      for (int i = 0; i < in.Frames(); i++)
      {
         rin.in = x[i];
         rin.n = (float)i;
         float v = Field::RunSampleProgram(prog, rin, regs);
         std::memcpy(cur, next, stateBytes);
         if (!std::isfinite(v))
            return false;
         y[i] = std::clamp(v, -4.0f, 4.0f); // the node's own output clamp
      }
   }
   if (mono)
      out.r = out.l;
   return true;
}

// ------------------------------------------------------------------ search
FitResult Fit(const Kernel& kernel, const Target& target, int budget, unsigned seed, const std::atomic<bool>* cancel)
{
   const std::vector<Knob>& knobs = kernel.Knobs();
   const int n = (int)knobs.size();
   std::vector<Scale> scales(knobs.begin(), knobs.end());
   FitResult r;
   r.knobs = knobs;

   std::vector<double> values(n);
   Clip audio;
   auto score = [&](const std::vector<double>& u, Errors& e)
   {
      for (int i = 0; i < n; i++)
         values[i] = scales[i].Value(u[i]);
      r.tries++;
      if (!kernel.Render(target.Dry(), values, audio))
      {
         e = Errors{ 1e9, 1e9, 1e9, 1e9 };
         return;
      }
      e = target.Compare(audio);
   };

   std::vector<double> best(n);
   for (int i = 0; i < n; i++)
      best[i] = scales[i].Unit(knobs[i].value);
   score(best, r.best);
   r.start = r.best;
   r.audio = audio;
   auto take = [&](const std::vector<double>& u)
   {
      Errors e;
      score(u, e);
      if (!(e.total < r.best.total - 1e-4))
         return false;
      r.best = e;
      r.audio = audio;
      best = u;
      return true;
   };

   // Stage 1: one knob at a time, coarse to fine, about 60 % of the tries.
   const int coarse = (budget * 3) / 5;
   for (double step : { 0.28, 0.14, 0.06, 0.025, 0.01 })
   {
      bool improved = true;
      for (int pass = 0; pass < 2 && improved; pass++)
      {
         improved = false;
         for (int d = 0; d < n && r.tries < coarse && !Stopped(cancel); d++)
            for (double dir : { 1.0, -1.0 })
            {
               std::vector<double> u = best;
               u[d] = scales[d].Keep(u[d] + dir * step);
               if (std::fabs(u[d] - best[d]) < 1e-9 || r.tries >= coarse)
                  continue;
               if (take(u))
               {
                  improved = true;
                  break;
               }
            }
      }
   }

   // Stage 2: 1+1 evolution. Mostly two or three knobs at once (they are
   // often coupled, like drive and level), every third move all of them.
   Random rng{ seed * 2654435761u + 1u };
   double sigma = 0.1;
   int wins = 0, window = 0;
   for (int it = 0; n > 0 && r.tries < budget && !Stopped(cancel); it++)
   {
      std::vector<double> u = best;
      if (n > 3 && it % 3 != 2)
      {
         const int k = 2 + it % 2;
         for (int j = 0; j < k; j++)
         {
            const int d = std::min(n - 1, (int)(rng.Uniform() * n));
            u[d] = scales[d].Keep(u[d] + rng.Normal() * sigma * 1.3);
         }
      }
      else
         for (int d = 0; d < n; d++)
            u[d] = scales[d].Keep(u[d] + rng.Normal() * sigma);
      wins += take(u) ? 1 : 0;
      if (++window == 10)
      {
         sigma = wins > 2 ? std::min(0.25, sigma * 1.3) : std::max(0.004, sigma * 0.75);
         wins = window = 0;
      }
   }

   for (int i = 0; i < n; i++)
   {
      r.knobs[i].value = std::clamp(scales[i].Value(best[i]), knobs[i].lo, knobs[i].hi);
      if (!scales[i].wraps && (best[i] <= 0.01 || best[i] >= 0.99))
         r.atLimit.push_back(knobs[i].name + " = " + Num(r.knobs[i].value) +
                             (best[i] <= 0.01 ? " (at its minimum)" : " (at its maximum)"));
   }
   return r;
}

std::string WithDefaults(const std::string& code, const std::vector<Knob>& knobs)
{
   std::string out;
   size_t at = 0;
   while (at < code.size())
   {
      size_t end = code.find('\n', at);
      if (end == std::string::npos)
         end = code.size();
      std::string line = code.substr(at, end - at);
      const size_t first = line.find_first_not_of(" \t");
      const size_t eq = line.find('=');
      if (first != std::string::npos && line.compare(first, 6, "param ") == 0 && eq != std::string::npos)
      {
         size_t b = eq;
         while (b > 0 && line[b - 1] == ' ')
            b--;
         size_t a = b;
         while (a > 0 && (std::isalnum((unsigned char)line[a - 1]) || line[a - 1] == '_'))
            a--;
         const std::string name = line.substr(a, b - a);
         size_t v = eq + 1;
         while (v < line.size() && line[v] == ' ')
            v++;
         size_t w = v;
         while (w < line.size() && line[w] != ' ' && line[w] != '[')
            w++;
         for (const Knob& k : knobs)
            if (k.name == name && w > v)
            {
               std::string value = Num(k.value);
               if (value.find('.') == std::string::npos && value.find('e') == std::string::npos)
                  value += ".0";
               line = line.substr(0, v) + value + line.substr(w);
               break;
            }
      }
      out += line;
      if (end < code.size())
         out += '\n';
      at = end + 1;
   }
   return out;
}

// -------------------------------------------------------- built-in structures
namespace
{
   struct Structure
   {
      std::string name, code;
   };

   std::string P(const char* name, double value, double lo, double hi)
   {
      auto f = [](double v)
      {
         std::string s = Num(v);
         if (s.find('.') == std::string::npos && s.find('e') == std::string::npos)
            s += ".0";
         return s;
      };
      return std::string("param float ") + name + " = " + f(std::clamp(value, lo, hi)) + " [" + f(lo) + ", " + f(hi) + "]\n";
   }

   // Used when there is no agent: structures for the common cases, their knobs
   // started from the probes. Ordered by how well the probes point at them.
   std::vector<Structure> Structures(const Probes& p)
   {
      const double gain = std::pow(10.0, p.levelDb / 20.0);
      const double lp = p.highCutHz > 0 ? p.highCutHz : 18000.0;
      const double hp = p.lowCutHz > 0 ? p.lowCutHz : 20.0;
      double q = 0.707;
      for (const Peak& k : p.resonances)
         if (k.db > 0 && p.highCutHz > 0 && std::fabs(std::log2(k.hz / p.highCutHz)) < 1.0)
            q = std::pow(10.0, k.db / 20.0);
      std::vector<Structure> list;

      if (!p.echoes.empty())
      {
         // The first echo, and the repeat at twice its time for the feedback.
         const Echo first = p.echoes.front();
         double feedback = 0.35;
         for (const Echo& e : p.echoes)
            if (std::fabs(e.ms - 2.0 * first.ms) < 0.03 * first.ms)
               feedback = std::fabs(e.level / first.level);
         list.push_back({ "echo",
            P("time", first.ms / 1000.0, 0.02, 1.3) + P("feedback", feedback, 0.0, 0.95) +
            P("damp", 6000.0, 300.0, 20000.0) + P("wet", std::fabs(first.level), 0.0, 1.5) + P("dry", 1.0, 0.0, 1.5) +
            "state float fb = 0\n\n"
            "tap = allpass(in + fb * feedback, time * sr, 0.0, 65000)\n"
            "echo = onepole(tap, damp)\n"
            "fb = echo\n"
            "out = in * dry + echo * wet\n" });
      }
      if (!p.modWhere.empty())
      {
         const double depth = 1.0 - std::pow(10.0, -p.modDepthDb / 20.0);
         // Two forms: a tone filter left wide open still dulls the top, so it
         // is only there for effects that need it.
         const std::string knobs = P("rate", p.modRateHz, 0.2, 15.0) + P("depth", depth, 0.0, 1.0) +
                                   P("phase", p.modPhase, 0.0, 1.0) +
                                   P("level", gain / std::max(0.2, 1.0 - 0.5 * depth), 0.1, 4.0);
         const std::string lfo = "state float ph = 0\n\n"
                                 "ph = ph + rate / sr\n"
                                 "ph = ph - floor(ph)\n"
                                 "amp = 1.0 - depth * (0.5 + 0.5 * sin(6.283185 * (ph + phase)))\n";
         list.push_back({ "tremolo", knobs + lfo + "out = in * amp * level\n" });
         list.push_back({ "tremolo with tone",
                          knobs + P("tone", lp, 200.0, 20000.0) + lfo + "out = svf_lp(in, tone, 0.707) * amp * level\n" });
         list.push_back({ "chorus",
            P("rate", p.modRateHz, 0.05, 8.0) + P("depth_ms", 3.0, 0.1, 12.0) + P("delay_ms", 12.0, 1.0, 35.0) +
            P("mix", 0.5, 0.0, 1.0) + P("phase", 0.0, 0.0, 1.0) + P("level", gain, 0.1, 4.0) +
            "state float ph = 0\n\n"
            "ph = ph + rate / sr\n"
            "ph = ph - floor(ph)\n"
            "d = (delay_ms + depth_ms * sin(6.283185 * (ph + phase))) * 0.001 * sr\n"
            "moved = allpass(in, d, 0.0)\n"
            "out = (in * (1.0 - mix) + moved * mix) * level\n" });
      }
      if (p.compressionKnown && p.compressionDb > 2.0)
         list.push_back({ "compressor",
            P("threshold_db", -20.0, -50.0, 0.0) + P("ratio", 4.0, 1.0, 20.0) + P("attack_ms", 8.0, 0.5, 100.0) +
            P("release_ms", 120.0, 10.0, 800.0) + P("makeup_db", p.levelDb + 3.0, -12.0, 30.0) +
            "state float env = 0\n\n"
            "x = abs(in)\n"
            "k = if(x > env, exp(-1000.0 / (attack_ms * sr)), exp(-1000.0 / (release_ms * sr)))\n"
            "env = x + (env - x) * k\n"
            "over = max(8.685890 * log(env + 0.000001) - threshold_db, 0.0)\n"
            "out = in * pow(10.0, (makeup_db - over * (1.0 - 1.0 / ratio)) / 20.0)\n" });
      list.push_back({ "filter into drive",
         P("lowpass", lp, 100.0, 20000.0) + P("resonance", q, 0.3, 12.0) + P("highpass", hp, 20.0, 4000.0) +
         P("drive", 1.0, 0.1, 30.0) + P("level", gain, 0.05, 8.0) +
         "\n"
         "x = svf_hp(in, highpass, 0.707)\n"
         "x = svf_lp(x, lowpass, resonance)\n"
         "out = adaa_tanh(x * drive) / drive * level\n" });
      list.push_back({ "drive into filter",
         P("drive", 2.0, 0.1, 30.0) + P("lowpass", lp, 100.0, 20000.0) + P("resonance", q, 0.3, 12.0) +
         P("highpass", hp, 20.0, 4000.0) + P("level", gain, 0.05, 8.0) +
         "\n"
         "x = adaa_tanh(in * drive) / drive\n"
         "x = svf_hp(x, highpass, 0.707)\n"
         "out = svf_lp(x, lowpass, resonance) * level\n" });
      if (!p.resonances.empty())
      {
         const Peak a = p.resonances[0];
         const Peak b = p.resonances.size() > 1 ? p.resonances[1] : Peak{ 3000.0, 0.0 };
         list.push_back({ "two-band eq",
            P("low_hz", a.hz, 40.0, 16000.0) + P("low_db", a.db, -18.0, 18.0) + P("low_q", 2.0, 0.3, 12.0) +
            P("high_hz", b.hz, 40.0, 16000.0) + P("high_db", b.db, -18.0, 18.0) + P("high_q", 2.0, 0.3, 12.0) +
            P("level", gain, 0.05, 8.0) +
            "\n"
            "x = in + (pow(10.0, low_db / 20.0) - 1.0) * svf_bp(in, low_hz, low_q) / low_q\n"
            "x = x + (pow(10.0, high_db / 20.0) - 1.0) * svf_bp(x, high_hz, high_q) / high_q\n"
            "out = x * level\n" });
      }
      return list;
   }

   std::string Residuals(const Probes& want, const Probes& got)
   {
      std::string out = "Measured on your fitted result (compare with the target's measurements above):\n";
      out += Describe(got);
      out += "Level per octave, your result minus target (dB):";
      for (int b = 0; b < 10; b++)
         if (want.bandValid[b])
            out += " " + Num(std::round(want.bandHz[b])) + "Hz " + Num(std::round((got.bandDb[b] - want.bandDb[b]) * 10.0) / 10.0);
      out += "\n";
      return out;
   }
}

std::string CodeBlock(const std::string& reply)
{
   const size_t open = reply.find("```");
   if (open == std::string::npos)
      return "";
   const size_t start = reply.find('\n', open);
   if (start == std::string::npos)
      return "";
   const size_t close = reply.find("\n```", start);
   if (close == std::string::npos)
      return "";
   return reply.substr(start + 1, close - start);
}

std::string AgentPrompt(const Probes& p)
{
   return
      "You are recreating an unknown audio effect as an Infinite \"Field Effect\" kernel. Do not run any tool or "
      "command and do not read files: everything you need is below. Reply with a short note and exactly one fenced "
      "code block holding the whole kernel.\n\n"
      "The kernel runs once per sample on each channel separately: read `in`, assign `out`. `sr` is the sample "
      "rate. A search will tune your knobs, so declare every unknown quantity as a knob with a sensible start and "
      "range, one per line: `param float name = 0.5 [0.0, 1.0]` (ranges whose max is 10x their positive min are "
      "searched by ratio; a name containing `phase` wraps).\n"
      "Memory: `state float x = 0` keeps a value to the next sample.\n"
      "Functions: sin cos tan tanh sqrt abs floor ceil fract exp log pow min max clamp round sign step atan2 "
      "smoothstep mix(a,b,t) if(cond,a,b), operators + - * / % and comparisons.\n"
      "Filters (each call keeps its own state): svf_lp(x, hz, q) svf_hp(x, hz, q) svf_bp(x, hz, q) "
      "(bandpass peak gain = q), onepole(x, hz), dcblock(x), adaa_tanh(x) (anti-aliased tanh).\n"
      "Delay: allpass(x, delaySamples, g) is a Schroeder allpass with a fractional, modulatable delay (up to 4096 "
      "samples); with g = 0.0 it is a plain delay. allpass(x, delaySamples, g, maxSamples) reserves a longer line "
      "(all lines together at most 65000). For feedback, keep the value in a state and add it to the next input.\n"
      "Noise: rand() is white noise from 0 to 1 (use rand() * 2.0 - 1.0 for a signal around zero), a new value "
      "every sample. Shape it with the filters and an exp(-n / sr * rate) envelope.\n"
      "Reserved names: in out sr n freq gate beat noteOn notePitch noteVel noteNum. No `for` over samples, no "
      "arrays needed, no `;`. Comments start with //.\n\n"
      "Example (a tremolo):\n```\nparam float rate = 4.0 [0.2, 15.0]\nparam float depth = 0.5 [0.0, 1.0]\n"
      "param float phase = 0.0 [0.0, 1.0]\nstate float ph = 0\nph = ph + rate / sr\nph = ph - floor(ph)\n"
      "out = in * (1.0 - depth * (0.5 + 0.5 * sin(6.283185 * (ph + phase))))\n```\n\n"
      "Measurements of the effect (clean sound against processed sound):\n" + Describe(p) +
      "\nKeep it small (about 3 to 8 knobs) and add only stages the measurements support. Start each knob at your "
      "best estimate from the numbers above.";
}

Result Match(const Clip& dryIn, const Clip& wetIn, const Options& options)
{
   Result res;
   auto say = [&](const std::string& s)
   {
      if (options.progress)
         options.progress(s);
   };
   if (dryIn.Frames() == 0 || wetIn.Frames() == 0 || !(dryIn.sampleRate > 0))
   {
      res.error = "both sounds are needed";
      return res;
   }

   // One rate, one length (the processed file's, so tails are kept).
   const double sr = dryIn.sampleRate;
   Clip dry = dryIn, wet = Resample(wetIn, sr);
   const int frames = std::min(wet.Frames(), (int)(kMaxSeconds * sr));
   for (Clip* c : { &dry, &wet })
   {
      c->l.resize(frames, 0.0f);
      c->r.resize(frames, 0.0f);
   }
   if (frames < 4096)
   {
      res.error = "the processed sound is too short";
      return res;
   }

   say("measuring");
   res.probes = Measure(dry, wet);
   const Target target(dry, wet);
   res.dry = dry;
   res.target = wet;
   res.before = target.Compare(dry);
   res.residualBeforeDb = ResidualDb(wet, dry);
   res.after = Errors{ 1e18, 0, 0, 0 };

   auto record = [&](const std::string& source, const std::string& code, const FitResult& f)
   {
      Round round;
      round.source = source;
      round.code = WithDefaults(code, f.knobs);
      round.errors = f.best;
      round.tries = f.tries;
      round.atLimit = f.atLimit;
      res.rounds.push_back(round);
      say(source + ": error " + Num(f.best.total));
      if (f.best.total < res.after.total)
      {
         res.after = f.best;
         res.code = round.code;
         res.source = source;
         res.knobs = f.knobs;
         res.audio = f.audio;
         res.ok = true;
      }
   };
   auto fit = [&](const std::string& source, const std::string& code, Kernel& kernel)
   {
      FitResult f = Fit(kernel, target, options.budget, options.seed + (unsigned)res.rounds.size(), options.cancel);
      record(source, code, f);
      return f;
   };
   auto fail = [&](const std::string& source, const std::string& code, const std::string& error)
   {
      Round round;
      round.source = source;
      round.code = code;
      round.error = error;
      res.rounds.push_back(round);
      say(source + ": " + error);
   };

   if (!options.agent)
   {
      // Every structure the measurements suggest, each fitted on its own thread.
      std::vector<Structure> list = Structures(res.probes);
      std::vector<Kernel> kernels(list.size());
      std::vector<std::string> errors(list.size());
      std::vector<FitResult> fits(list.size());
      std::vector<std::thread> workers;
      for (size_t i = 0; i < list.size(); i++)
      {
         say("trying built-in " + list[i].name);
         if (kernels[i].Compile(list[i].code, errors[i]))
            workers.emplace_back([&, i] { fits[i] = Fit(kernels[i], target, options.budget, options.seed + (unsigned)i, options.cancel); });
      }
      for (std::thread& t : workers)
         t.join();
      for (size_t i = 0; i < list.size(); i++)
         if (errors[i].empty())
            record("built-in: " + list[i].name, list[i].code, fits[i]);
         else
            fail("built-in: " + list[i].name, list[i].code, errors[i]);
   }
   else
   {
      std::string prompt = AgentPrompt(res.probes), conversation;
      for (int round = 1; round <= options.rounds && !Stopped(options.cancel); round++)
      {
         const std::string source = "agent round " + std::to_string(round);
         Kernel kernel;
         std::string code, error;
         // One repair turn when the reply does not compile.
         for (int attempt = 0; attempt < 2; attempt++)
         {
            say(source + ": asking the agent");
            std::string reply;
            conversation += (conversation.empty() ? "" : "\n\n") + prompt;
            if (!options.agent(prompt, conversation, reply, error))
            {
               code.clear();
               break;
            }
            conversation += "\n\nYour reply:\n" + reply;
            code = CodeBlock(reply);
            if (code.empty())
               error = "the reply had no fenced code block";
            else if (kernel.Compile(code, error))
            {
               error.clear();
               break;
            }
            prompt = "That kernel did not compile: " + error + "\nReply with the whole corrected kernel in one fenced block.";
         }
         if (!error.empty())
         {
            fail(source, code, error);
            break;
         }
         say(source + ": tuning " + std::to_string(kernel.Knobs().size()) + " knobs");
         const FitResult f = fit(source, code, kernel);
         if (f.best.total < 0.8)
            break;
         std::string limits;
         for (const std::string& l : f.atLimit)
            limits += "  " + l + "\n";
         prompt = "The search tuned your knobs (" + std::to_string(f.tries) + " tries). Error against the target: total " +
                  Num(f.best.total) + " (STFT " + Num(f.best.stft) + " dB, average spectrum " + Num(f.best.spectrum) +
                  " dB, movement " + Num(f.best.movement) + "); doing nothing scores " + Num(res.before.total) + ".\n" +
                  "Fitted kernel:\n```\n" + WithDefaults(code, f.knobs) + "```\n" +
                  (limits.empty() ? std::string("No knob hit the end of its range.\n") : "Knobs at the end of their range:\n" + limits) +
                  Residuals(res.probes, Measure(dry, f.audio)) +
                  "Fix the structure (missing or wrong stages, order, ranges that were too narrow) and reply with the whole kernel.";
      }
      if (!res.ok && res.error.empty() && !res.rounds.empty())
         res.error = res.rounds.back().error;
   }

   if (Stopped(options.cancel))
      say("stopped");
   if (res.ok)
      res.residualAfterDb = ResidualDb(wet, res.audio);
   else if (res.error.empty())
      res.error = "nothing could be fitted";
   return res;
}

std::string PatchText(const std::string& dryPath, const std::string& code)
{
   auto escape = [](const std::string& s)
   {
      std::string out;
      for (char c : s)
         if (c == '\\')
            out += "\\\\";
         else if (c == '\n')
            out += "\\n";
         else if (c != '\r')
            out += c;
      return out;
   };
   return "infinite-patch 1\n"
          "# Written by Sound to Patch: the Field Effect holds the matched code.\n"
          "node 1 Modulators Audio File\n  id clean\n  pos 60 120\n  s path " + escape(dryPath) + "\n  b loop 1\nend\n"
          "node 2 AudioEffects Field Effect\n  id match\n  pos 420 120\n  s code " + escape(code) + "\nend\n"
          "node 3 Utility Audio Out\n  id out\n  pos 780 120\nend\n"
          "aud match 0 clean\n"
          "aud out 0 match\n";
}

bool SaveResult(const std::string& dir, const std::string& dryPath, const Result& result, std::string& error)
{
   std::error_code ec;
   std::filesystem::create_directories(AppPaths::FsPath(dir), ec);
   const auto save = [&](const char* name, const std::string& text)
   { return AppPaths::WriteFileAtomic(dir + "/" + name, text, error); };
   const std::filesystem::path dry = std::filesystem::absolute(AppPaths::FsPath(dryPath), ec);
   return WriteWav(dir + "/clean.wav", result.dry, error) && WriteWav(dir + "/target.wav", result.target, error) &&
          WriteWav(dir + "/result.wav", result.audio, error) && save("effect.field", result.code) &&
          save("match.inf", PatchText(ec ? dryPath : dry.u8string(), result.code));
}
}
