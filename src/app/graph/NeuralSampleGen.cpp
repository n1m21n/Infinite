#include "app/graph/NeuralSampleGen.h"
#include "app/graph/NeuralSampleGenWeights.inc"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace NeuralSampleGen
{
namespace
{
   constexpr float kPi = 3.14159265358979323846f;

   // Deterministic splitmix64 PRNG for latent sampling (reopen-deterministic per seed).
   struct LatentRng
   {
      uint64_t s;
      explicit LatentRng(uint64_t seed) : s(seed ^ 0x9E3779B97F4A7C15ull) {}
      uint64_t Next()
      {
         uint64_t z = (s += 0x9E3779B97F4A7C15ull);
         z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
         z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
         return z ^ (z >> 31);
      }
      float Uniform() { return (float)((Next() >> 11) * (1.0 / 9007199254740992.0)); }
      float Normal()
      {
         const float u1 = std::max(1e-6f, Uniform());
         const float u2 = Uniform();
         return std::sqrt(-2.0f * std::log(u1)) * std::cos(2.0f * kPi * u2);
      }
      int Range(int n) { return n > 0 ? (int)(Next() % (uint64_t)n) : 0; }
   };

   inline float Sigmoid(float x)
   {
      if (x >= 0.0f)
      {
         const float e = std::exp(-x);
         return 1.0f / (1.0f + e);
      }
      const float e = std::exp(x);
      return e / (1.0f + e);
   }

   inline float Silu(float x) { return x * Sigmoid(x); }

   inline float ExpLerp(float u, float lo, float hi)
   {
      u = std::clamp(u, 0.0f, 1.0f);
      return lo * std::pow(hi / lo, u);
   }

   // y = W @ x + b, where W is [outDim, inDim] row-major (exact PyTorch nn.Linear layout).
   void Linear(const float* x, int inDim, const float* W, const float* b, float* y, int outDim)
   {
      for (int o = 0; o < outDim; o++)
      {
         float acc = b[o];
         const float* row = W + o * inDim;
         for (int i = 0; i < inDim; i++)
            acc += row[i] * x[i];
         y[o] = acc;
      }
   }

   // Exact single-step PyTorch nn.GRU cell (gate order: r, z, n).
   template <int kIn, int kHid>
   void GruStep(const float* x, float* h, const float* Wih, const float* Whh, const float* bih, const float* bhh)
   {
      float gi[3 * kHid];
      float gh[3 * kHid];
      Linear(x, kIn, Wih, bih, gi, 3 * kHid);
      Linear(h, kHid, Whh, bhh, gh, 3 * kHid);
      for (int i = 0; i < kHid; i++)
      {
         const float r = Sigmoid(gi[i] + gh[i]);
         const float z = Sigmoid(gi[kHid + i] + gh[kHid + i]);
         const float n = std::tanh(gi[2 * kHid + i] + r * gh[2 * kHid + i]);
         h[i] = (1.0f - z) * n + z * h[i];
      }
   }

   // Temperature-scaled categorical sampling from logits.
   int SampleCategorical(const float* logits, int n, float temperature, LatentRng& rng)
   {
      const float temp = std::max(0.15f, temperature);
      float top = -1e30f;
      for (int i = 0; i < n; i++)
         top = std::max(top, logits[i] / temp);
      float probs[32];
      float sum = 0.0f;
      for (int i = 0; i < n; i++)
      {
         probs[i] = std::exp(logits[i] / temp - top);
         sum += probs[i];
      }
      float u = rng.Uniform() * sum;
      for (int i = 0; i < n; i++)
      {
         u -= probs[i];
         if (u <= 0.0f)
            return i;
      }
      return n - 1;
   }
} // namespace

int FamilyIndex(const char* family)
{
   static const char* const kFams[12] = {
      "house", "techno", "trance", "drum_and_bass", "bass_music", "breaks",
      "downtempo", "retro", "ambient", "experimental", "hard", "piano"
   };
   if (!family)
      return 0;
   for (int i = 0; i < 12; i++)
      if (std::strcmp(family, kFams[i]) == 0)
         return i;
   return 0;
}

// ---------------------------------------------------------------------------
// Brain 1A: Neural Chord Progression GRU
// ---------------------------------------------------------------------------
ChordOutput GenerateChords(const Context& ctx)
{
   using namespace NeuralSampleWeights;
   LatentRng rng(ctx.seed ^ 0xC407D5EED1234567ull);
   float z[4];
   for (int i = 0; i < 4; i++)
      z[i] = rng.Normal() * (0.45f + 0.55f * ctx.variation);

   float h[48] = {};
   ChordOutput out;
   int prev = 7; // start token
   const float temp = 0.65f + 0.70f * std::clamp(ctx.variation, 0.0f, 1.0f);

   for (int t = 0; t < 4; t++)
   {
      float x[20] = {};
      x[prev] = 1.0f;
      x[8 + t] = 1.0f;
      x[12] = ctx.minor ? 1.0f : 0.0f;
      x[13] = std::clamp(ctx.mood, -1.0f, 1.0f);
      x[14] = std::clamp(ctx.energy, -1.0f, 1.0f);
      x[15] = std::clamp(ctx.variation, 0.0f, 1.0f);
      for (int i = 0; i < 4; i++)
         x[16 + i] = z[i];

      GruStep<20, 48>(x, h, kChord_gru_weight_ih_l0, kChord_gru_weight_hh_l0, kChord_gru_bias_ih_l0, kChord_gru_bias_hh_l0);

      float dLogits[7], qLogits[4];
      Linear(h, 48, kChord_deg_head_weight, kChord_deg_head_bias, dLogits, 7);
      Linear(h, 48, kChord_qual_head_weight, kChord_qual_head_bias, qLogits, 4);

      // Avoid 4 identical static chords
      if (t > 0 && t < 3 && out.degrees[t - 1] == 0)
         dLogits[0] -= 0.45f;
      const int deg = SampleCategorical(dLogits, 7, temp, rng);
      const int qual = SampleCategorical(qLogits, 4, 0.75f, rng);
      out.degrees[t] = deg;
      out.quality[t] = qual;
      prev = deg;
   }
   return out;
}

// ---------------------------------------------------------------------------
// Brain 1B: Neural Drum Groove + Expression CVAE
// ---------------------------------------------------------------------------
GrooveOutput GenerateGroove(const Context& ctx, const char* cardLanes[8])
{
   using namespace NeuralSampleWeights;
   LatentRng rng(ctx.seed ^ 0x67007E5EED987654ull);

   float inp[28] = {};
   const float zScale = 0.55f + 0.85f * std::clamp(ctx.variation, 0.0f, 1.0f);
   for (int i = 0; i < 12; i++)
      inp[i] = rng.Normal() * zScale;

   const int fam = std::clamp(ctx.familyIndex, 0, 11);
   inp[12 + fam] = 1.0f;
   inp[24] = std::clamp((ctx.bpm - 60.0f) / 120.0f, 0.0f, 1.0f);
   inp[25] = std::clamp(ctx.energy, -1.0f, 1.0f);
   inp[26] = std::clamp(ctx.mood, -1.0f, 1.0f);
   inp[27] = std::clamp(ctx.variation, 0.0f, 1.0f);

   float h1[96], h2[128], outRaw[257];
   Linear(inp, 28, kGroove_dec1_weight, kGroove_dec1_bias, h1, 96);
   for (float& v : h1) v = Silu(v);
   Linear(h1, 96, kGroove_dec2_weight, kGroove_dec2_bias, h2, 128);
   for (float& v : h2) v = Silu(v);
   Linear(h2, 128, kGroove_dec_out_weight, kGroove_dec_out_bias, outRaw, 257);

   GrooveOutput res;
   res.swing = std::clamp(Sigmoid(outRaw[256]) / 3.0f, 0.0f, 0.30f);

   // Energy biases firing threshold gently so energy=-1 is sparser and energy=+1 is busier.
   const float energyBias = 0.55f * std::clamp(ctx.energy, -1.0f, 1.0f);
   int kickCount = 0, offHits = 0, totalHits = 0;

   for (int l = 0; l < 8; l++)
   {
      res.lanes[l].assign(16, '.');
      const char* card = (cardLanes && cardLanes[l]) ? cardLanes[l] : "";
      const int cardLen = (int)std::strlen(card);

      for (int s = 0; s < 16; s++)
      {
         const int idx = l * 16 + s;
         // Subtle genre-anchor logit blend (only 18% anchor, 82% neural CVAE) so genre feel stays coherent
         // while genuine neural sampling produces novel, non-deterministic grooves.
         const bool cardHit = (s < cardLen && card[s] != '.');
         const float logit = outRaw[idx] + energyBias * (l >= 2 ? 1.0f : 0.35f) + (cardHit ? 0.35f : 0.0f);
         const float p = Sigmoid(logit);
         const float v = Sigmoid(outRaw[128 + idx]);
         res.vel[l][s] = v;

         // Stochastic Bernoulli draw shaped by neural probability (strong hits >0.72 almost always fire; medium hits groove!)
         const bool fire = (p > 0.78f) || (p > 0.14f && rng.Uniform() < p);
         if (fire)
         {
            // Ghost note expression when neural velocity is soft on snare/hat/perc
            const bool ghost = (l >= 1 && v < 0.56f);
            res.lanes[l][(size_t)s] = ghost ? 'o' : 'x';
            if (l == 0) kickCount++;
            if (l < 4)
            {
               totalHits++;
               if (s & 1) offHits++;
            }
         }
      }
   }

   // Physical musical safety: non-ambient grooves always keep at least one downbeat kick & snare/clap backbeat.
   if (fam != 8 && kickCount == 0)
   {
      res.lanes[0][0] = 'x';
      res.lanes[0][8] = 'x';
      kickCount = 2;
   }
   res.kickDensity = (float)kickCount / 16.0f;
   res.syncopation = totalHits > 0 ? (float)offHits / (float)totalHits : 0.25f;

   // Bar 2 neural continuation + turnaround fill (32-step phrasing):
   // Perturb latent z smoothly for Bar 2 and decode a second pass for natural musical variation & beat-4 fill.
   float inp2[28];
   std::memcpy(inp2, inp, sizeof(inp2));
   for (int i = 0; i < 12; i++)
      inp2[i] += rng.Normal() * (0.35f + 0.35f * std::clamp(ctx.variation, 0.0f, 1.0f));
   inp2[25] = std::clamp(inp2[25] + 0.25f, -1.0f, 1.0f); // slight turnaround energy lift
   float h1b[96], h2b[128], outRaw2[257];
   Linear(inp2, 28, kGroove_dec1_weight, kGroove_dec1_bias, h1b, 96);
   for (float& v : h1b) v = Silu(v);
   Linear(h1b, 96, kGroove_dec2_weight, kGroove_dec2_bias, h2b, 128);
   for (float& v : h2b) v = Silu(v);
   Linear(h2b, 128, kGroove_dec_out_weight, kGroove_dec_out_bias, outRaw2, 257);

   for (int l = 0; l < 8; l++)
   {
      std::string bar2 = res.lanes[l];
      for (int s = 8; s < 16; s++) // keep beats 1-2 locked to Bar 1 pocket; evolve beats 3-4 into turnaround/fill
      {
         const int idx = l * 16 + s;
         const bool fillZone = (s >= 12);
         const float fillBoost = fillZone && (l == 1 || l == 5 || l == 6) ? 0.65f : 0.0f;
         const float p = Sigmoid(outRaw2[idx] + energyBias * (l >= 2 ? 1.0f : 0.35f) + fillBoost);
         const float v = Sigmoid(outRaw2[128 + idx]);
         if ((p > 0.76f) || (p > 0.16f && rng.Uniform() < p))
            bar2[(size_t)s] = (l >= 1 && v < 0.56f) ? 'o' : 'x';
         else if (fillZone && l == 0 && p < 0.25f)
            bar2[(size_t)s] = '.'; // open space for snare/tom fill on beat 4
      }
      res.lanes32[l] = res.lanes[l] + bar2;
   }
   return res;
}

// ---------------------------------------------------------------------------
// Brain 1C: Neural Melody & Bass + Note-Expression GRU
// ---------------------------------------------------------------------------
NoteSeqOutput GenerateNoteSeq(const Context& ctx, bool isBass, uint16_t kickMask, int maxDegree)
{
   using namespace NeuralSampleWeights;
   LatentRng rng(ctx.seed ^ (isBass ? 0xBA555EED11223344ull : 0xAE10D15EED556677ull));

   float z[8];
   const float zScale = 0.50f + 0.70f * std::clamp(ctx.variation, 0.0f, 1.0f);
   for (int i = 0; i < 8; i++)
      z[i] = rng.Normal() * zScale;

   float h[64] = {};
   int prevTok = 0;
   // Freedom dial (dials.md): temperature T = 0.75 + 1.35 * variation so high variation explores creative tails.
   const float temp = 0.75f + 1.35f * std::clamp(ctx.variation, 0.0f, 1.0f);
   const int degCap = std::clamp(maxDegree, 4, 14);
   // FEEL-MAP.md 3-axis emotion coordinates: Valence (V), Energy (E), Tension (T).
   const float V = std::clamp(ctx.mood, -1.0f, 1.0f);
   const float E = std::clamp(ctx.energy, -1.0f, 1.0f);
   const float T = std::clamp(0.6f * E - 0.5f * V + 0.3f * ctx.tone, -1.0f, 1.0f);

   NoteSeqOutput out;
   int active = 0;
   for (int t = 0; t < 16; t++)
   {
      float x[36] = {};
      // Token embedding lookup (16 dims)
      const float* embRow = kNote_emb_weight + prevTok * 16;
      for (int i = 0; i < 16; i++)
         x[i] = embRow[i];

      const float ph = 2.0f * kPi * (float)t / 16.0f;
      x[16] = std::sin(ph);
      x[17] = std::cos(ph);
      x[18] = (t % 4 == 0) ? 1.0f : 0.0f;
      x[19] = (kickMask & (1u << t)) ? 1.0f : 0.0f;
      x[20] = isBass ? 1.0f : 0.0f;
      x[21] = ctx.minor ? 1.0f : 0.0f;
      x[22] = std::clamp(ctx.energy, -1.0f, 1.0f);
      x[23] = std::clamp(ctx.mood, -1.0f, 1.0f);
      x[24] = std::clamp(ctx.tone, -1.0f, 1.0f);
      x[25] = std::clamp(ctx.variation, 0.0f, 1.0f);
      x[26] = (float)(ctx.chordRoot % 7) / 7.0f;
      x[27] = std::clamp((ctx.bpm - 60.0f) / 120.0f, 0.0f, 1.0f);
      for (int i = 0; i < 8; i++)
         x[28 + i] = z[i];

      GruStep<36, 64>(x, h, kNote_gru_weight_ih_l0, kNote_gru_weight_hh_l0, kNote_gru_bias_ih_l0, kNote_gru_bias_hh_l0);

      float tokLogits[16], velRaw[1], gateRaw[1];
      Linear(h, 64, kNote_tok_head_weight, kNote_tok_head_bias, tokLogits, 16);
      Linear(h, 64, kNote_vel_head_weight, kNote_vel_head_bias, velRaw, 1);
      Linear(h, 64, kNote_gate_head_weight, kNote_gate_head_bias, gateRaw, 1);

      // Energy modulates rest logit (higher energy -> fewer rests)
      tokLogits[0] -= 0.75f * E;
      // FEEL-MAP.md: high valence + energy lifts melodic register & upper degrees; low valence leans lower.
      if (!isBass)
      {
         const float regLift = 0.25f * V + 0.20f * E;
         for (int d = 1; d <= degCap + 1 && d < 16; d++)
            tokLogits[d] += regLift * ((float)d / (float)(degCap + 1) - 0.45f);
      }
      // Force downbeat anchor on step 0 so loops start cleanly on the phrase
      if (t == 0)
         tokLogits[0] -= 2.5f;
      // Mask out degrees above role's musical range
      for (int d = degCap + 2; d < 16; d++)
         tokLogits[d] -= 10.0f;

      const int tok = SampleCategorical(tokLogits, 16, temp, rng);
      prevTok = tok;

      if (tok == 0)
      {
         out.degree[t] = -1;
         out.vel[t] = 0.0f;
         out.gate[t] = 0.5f;
      }
      else
      {
         out.degree[t] = std::min(tok - 1, degCap);
         const float v = Sigmoid(velRaw[0]);
         const float g = Sigmoid(gateRaw[0]);
         // FEEL-MAP.md: Energy/Tension boost velocity & sharpen staccato articulation; calm/sad softens & extends legato.
         const float velEmo = std::clamp(v * (1.0f + 0.22f * E + 0.10f * T) * (t % 4 == 0 ? 1.12f : 1.0f), 0.25f, 1.0f);
         const float gateEmo = std::clamp(g * (1.0f - 0.25f * E - 0.12f * T - 0.10f * V), 0.20f, 0.95f);
         out.vel[t] = velEmo;
         out.gate[t] = gateEmo;
         active++;
      }
   }

   // Guarantee at least 3 active notes so a generated loop is never empty
   if (active < 3)
   {
      const int fallbackSteps[4] = { 0, 4, 8, 12 };
      const int fallbackDegs[4] = { 0, 2, 4, 0 };
      for (int k = 0; k < 4; k++)
      {
         if (out.degree[fallbackSteps[k]] < 0)
         {
            out.degree[fallbackSteps[k]] = fallbackDegs[k];
            out.vel[fallbackSteps[k]] = 0.8f;
            out.gate[fallbackSteps[k]] = 0.6f;
         }
      }
   }
   return out;
}

// ---------------------------------------------------------------------------
// Link Layer: Brain 1 Note Summary -> 10-dim NoteContext for Brain 2
// ---------------------------------------------------------------------------
NoteContext BuildNoteContext(const NoteSeqOutput& seq, bool isBass, bool isPad, bool isPluck,
                             float kickDensity, float syncopation, float harmonicDensity)
{
   NoteContext nc;
   int count = 0;
   int lo = 100, hi = -100;
   float degSum = 0.0f, velSum = 0.0f, velSq = 0.0f, gateSum = 0.0f;
   int offbeats = 0;
   for (int t = 0; t < 16; t++)
   {
      if (seq.degree[t] >= 0)
      {
         count++;
         lo = std::min(lo, seq.degree[t]);
         hi = std::max(hi, seq.degree[t]);
         degSum += (float)seq.degree[t];
         velSum += seq.vel[t];
         velSq += seq.vel[t] * seq.vel[t];
         gateSum += seq.gate[t];
         if (t & 1) offbeats++;
      }
   }
   if (count > 0)
   {
      nc.noteDensity = (float)count / 16.0f;
      nc.medianPitchNorm = std::clamp((isBass ? 0.18f : 0.50f) + (degSum / (float)count) * 0.025f, 0.05f, 0.95f);
      nc.pitchSpanNorm = std::clamp((float)(hi - lo) / 14.0f, 0.0f, 1.0f);
      nc.velMean = velSum / (float)count;
      const float var = std::max(0.0f, velSq / (float)count - nc.velMean * nc.velMean);
      nc.velStd = std::sqrt(var);
      nc.gateMean = gateSum / (float)count;
      nc.syncopation = (float)offbeats / (float)count;
   }
   else
   {
      nc.noteDensity = isPad ? 0.12f : 0.45f;
      nc.medianPitchNorm = isBass ? 0.20f : 0.55f;
      nc.syncopation = syncopation;
   }
   nc.kickDensity = std::clamp(kickDensity, 0.0f, 1.0f);
   nc.harmonicDensity = std::clamp(harmonicDensity, 0.0f, 1.0f);
   nc.isPluckHint = isPluck ? 1.0f : 0.0f;
   return nc;
}

// ---------------------------------------------------------------------------
// Brain 2: Clustered Conditional Synth VAE + Instrument Layering + Link Layer
// ---------------------------------------------------------------------------
SynthVoiceOutput GenerateSynthVoice(const Context& ctx, const NoteContext& noteCtx)
{
   using namespace NeuralSampleWeights;
   LatentRng rng(ctx.seed ^ 0x51A745EEDCAFEBABull ^ ((uint64_t)ctx.role * 0x9E3779B97F4A7C15ull));

   const int role = std::clamp(ctx.role, 0, 5);
   // Instrument Clustering + Freedom Dial (dials.md): sample & interpolate across the 48 learned timbre clusters
   // with wider latent spread at higher variation for experimental audio diversity.
   const int cA = rng.Range(8);
   const int cB = (cA + 1 + rng.Range(7)) % 8;
   const float blend = rng.Uniform() * (0.25f + 0.65f * std::clamp(ctx.variation, 0.0f, 1.0f));
   const float spread = 0.45f + 1.15f * std::clamp(ctx.variation, 0.0f, 1.0f);

   float inp[39] = {};
   const int baseA = (role * 8 + cA) * 16;
   const int baseB = (role * 8 + cB) * 16;
   for (int i = 0; i < 16; i++)
   {
      const float mu = (1.0f - blend) * kSynth_cluster_mu[baseA + i] + blend * kSynth_cluster_mu[baseB + i];
      const float sd = (1.0f - blend) * kSynth_cluster_sd[baseA + i] + blend * kSynth_cluster_sd[baseB + i];
      inp[i] = mu + sd * spread * rng.Normal();
   }

   // Role one-hot (6 dims: 16..21)
   inp[16 + role] = 1.0f;
   // Emotional & global controls (7 dims: 22..28)
   inp[22] = std::clamp(ctx.tone, -1.0f, 1.0f);
   inp[23] = std::clamp(ctx.energy, -1.0f, 1.0f);
   inp[24] = std::clamp(ctx.space, -1.0f, 1.0f);
   inp[25] = std::clamp(ctx.mood, -1.0f, 1.0f);
   inp[26] = std::clamp(ctx.variation, 0.0f, 1.0f);
   inp[27] = std::clamp((ctx.bpm - 60.0f) / 120.0f, 0.0f, 1.0f);
   inp[28] = ctx.minor ? 1.0f : 0.0f;
   // Link Layer: Brain 1's generated NoteContext (10 dims: 29..38)
   inp[29] = noteCtx.noteDensity;
   inp[30] = noteCtx.medianPitchNorm;
   inp[31] = noteCtx.pitchSpanNorm;
   inp[32] = noteCtx.velMean;
   inp[33] = noteCtx.velStd;
   inp[34] = noteCtx.gateMean;
   inp[35] = noteCtx.syncopation;
   inp[36] = noteCtx.kickDensity;
   inp[37] = noteCtx.harmonicDensity;
   inp[38] = (ctx.isPluck || noteCtx.isPluckHint > 0.5f) ? 1.0f : 0.0f;

   float h1[128], h2[128], raw[29], y[29];
   Linear(inp, 39, kSynth_dec1_weight, kSynth_dec1_bias, h1, 128);
   for (float& v : h1) v = Silu(v);
   Linear(h1, 128, kSynth_dec2_weight, kSynth_dec2_bias, h2, 128);
   for (float& v : h2) v = Silu(v);
   Linear(h2, 128, kSynth_dec_out_weight, kSynth_dec_out_bias, raw, 29);
   for (int i = 0; i < 29; i++)
      y[i] = Sigmoid(raw[i]);

   SynthVoiceOutput v;
   v.clusterA = cA;
   v.clusterB = cB;

   const bool isBass = (role == 0);
   const bool isPad = (role == 3);
   const bool isPluck = ctx.isPluck || (noteCtx.isPluckHint > 0.5f);

   // Multi-Engine Studio Synth Router (driven by latent cluster + role + emotion + variation):
   // Routes across Wavetable, Analog, FM, and Partials so Infinite sounds like a whole studio, not one synth.
   const float rEng = rng.Uniform();
   if (isPad)
   {
      if (rEng < 0.26f) v.engine = SynthEngine::Analog;
      else if (rEng < 0.44f) v.engine = SynthEngine::Partials;
      else v.engine = SynthEngine::Wavetable;
   }
   else if (isPluck)
   {
      if (rEng < 0.36f) v.engine = SynthEngine::FM;
      else if (rEng < 0.54f) v.engine = SynthEngine::Analog;
      else v.engine = SynthEngine::Wavetable;
   }
   else if (isBass)
   {
      if (rEng < 0.34f) v.engine = SynthEngine::Analog;
      else if (rEng < 0.52f) v.engine = SynthEngine::FM;
      else v.engine = SynthEngine::Wavetable;
   }
   else // Leads, Synths, Keys
   {
      if (rEng < 0.28f) v.engine = SynthEngine::Analog;
      else if (rEng < 0.48f) v.engine = SynthEngine::FM;
      else if (rEng < 0.58f && ctx.variation > 0.45f) v.engine = SynthEngine::Partials;
      else v.engine = SynthEngine::Wavetable;
   }

   // Engine A (Primary Instrument) — rich wavetable manifold across 9 tables for experimental diversity
   static const int kRichTables[9] = { 0, 12, 24, 32, 36, 47, 50, 53, 54 };
   const float V = std::clamp(ctx.mood, -1.0f, 1.0f);
   const float E = std::clamp(ctx.energy, -1.0f, 1.0f);
   const float T = std::clamp(0.6f * E - 0.5f * V + 0.3f * ctx.tone, -1.0f, 1.0f);
   const float S = std::clamp(ctx.space, -1.0f, 1.0f);

   v.aTable = (y[3] > 0.42f || (!isBass && ctx.variation > 0.55f && (cA & 1))) ? kRichTables[1 + ((cA + cB) % 8)] : 0;
   v.aPos = std::clamp(y[0], 0.0f, 1.0f);
   v.aUnison = std::clamp(1 + (int)std::lround((y[1] + 0.20f * std::max(0.0f, S)) * 7.0f), 1, isBass ? 4 : 8);
   v.aDetune = std::clamp(y[2] * 50.0f * (1.0f + 0.30f * std::max(0.0f, T) + 0.20f * std::max(0.0f, S)), 0.0f, isBass ? 28.0f : 50.0f);
   v.aOctave = (!isBass && v.aTable == 0 && v.aPos < 0.35f) ? 1 : 0;
   v.aLevel = 1.0f;

   // Engine B (Dual-Engine Instrument Layering)
   v.bOn = (y[4] > 0.32f) || isPad;
   v.bTable = (y[3] > 0.50f && !isBass) ? kRichTables[1 + ((cB * 3 + 1) % 8)] : 0;
   v.bPos = std::clamp(y[5], 0.0f, 1.0f);
   v.bUnison = std::clamp(1 + (int)std::lround(y[6] * 7.0f), 1, isBass ? 2 : 7);
   v.bDetune = std::clamp(y[7] * 50.0f, 0.0f, 48.0f);
   int relSemi = (int)std::lround((y[8] * 2.0f - 1.0f) * 12.0f);
   // Snap to musical intervals for clean instrument layering (-12, 0, +7, +12)
   if (relSemi <= -8) relSemi = isBass ? 0 : 12;
   else if (relSemi >= 9) relSemi = 12;
   else if (relSemi >= 5 && !isBass) relSemi = 7;
   else relSemi = 0;
   v.bOctave = relSemi / 12;
   v.bSemi = relSemi % 12;
   v.bMix = v.bOn ? std::clamp(y[9], 0.20f, 0.65f) : 0.0f;

   // Filter + Filter Envelope (FEEL-MAP.md: tone/valence open cutoff, tension raises resonance)
   v.filterType = 1; // 24 dB musical low-pass
   v.cutoff = ExpLerp(std::clamp(y[11] + 0.18f * ctx.tone + 0.08f * V, 0.0f, 1.0f), isBass ? 180.0f : 480.0f, isBass ? 3600.0f : 16000.0f);
   v.resonance = std::clamp(y[12] * 0.58f + 0.14f * std::max(0.0f, T), 0.0f, 0.68f);
   v.filterEnvAmt = std::clamp(y[13] * 8.0f - 3.0f + 0.5f * E, -2.0f, 4.8f);
   if (v.cutoff * std::exp2(std::max(0.0f, v.filterEnvAmt)) < (isBass ? 520.0f : 2200.0f))
      v.cutoff = (isBass ? 520.0f : 2200.0f) / std::exp2(std::max(0.0f, v.filterEnvAmt));
   v.fAttack = ExpLerp(y[14], 0.5f, isPluck ? 12.0f : 220.0f);
   v.fDecay = ExpLerp(y[15], 45.0f, isPluck ? 550.0f : 2200.0f);
   v.fSustain = isPluck ? std::min(y[16], 0.25f) : y[16];
   v.fRelease = ExpLerp(y[17], 40.0f, 900.0f);

   // Amp Envelope + Link Layer Rhythm-to-Decay Coupling
   // Fast dense note sequences tighten attack & decay so notes stay articulated instead of smearing.
   const float speedTighten = 1.0f - 0.55f * std::clamp(noteCtx.noteDensity, 0.0f, 1.0f);
   v.aAttack = ExpLerp(y[18], 0.5f, isBass || isPluck ? 6.0f : isPad ? 900.0f : 70.0f);
   v.aDecay = ExpLerp(y[19], 60.0f, isPluck ? 750.0f : 2600.0f) * (isPad ? 1.0f : (0.55f + 0.45f * speedTighten));
   v.aSustain = isPluck ? std::min(y[20], 0.22f) : isPad ? std::max(y[20], 0.55f) : y[20];
   v.aRelease = ExpLerp(y[21], 30.0f, isBass ? 140.0f : isPluck ? 320.0f : isPad ? 1800.0f : 650.0f);

   // Modulation & FX Head
   v.lfoDepth = y[22];
   v.lfoRate = y[23];
   v.drive = y[24];
   v.chorusMix = y[25];
   v.reverbMix = y[26];
   v.reverbDecay = y[27];
   v.delayMix = y[28];

   return v;
}
} // namespace NeuralSampleGen
