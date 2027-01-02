#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "audio/dsp/MinPhaseOversampler.h"
#include "audio/dsp/SaturatorKernel.h"

using Clock = std::chrono::steady_clock;
static double NsPerSample(Clock::time_point t0, Clock::time_point t1, int nSamples)
{
   return std::chrono::duration<double, std::nano>(t1 - t0).count() / (double)nSamples;
}

static void Fft64(std::vector<double>& re, std::vector<double>& im)
{
   const int n = (int)re.size();
   for (int i = 1, j = 0; i < n; i++)
   {
      int bit = n >> 1;
      for (; j & bit; bit >>= 1) j ^= bit;
      j ^= bit;
      if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
   }
   for (int len = 2; len <= n; len <<= 1)
   {
      const double ang = -2.0 * M_PI / (double)len;
      const double wRe = std::cos(ang), wIm = std::sin(ang);
      for (int i = 0; i < n; i += len)
      {
         double curRe = 1.0, curIm = 0.0;
         const int half = len >> 1;
         for (int k = 0; k < half; k++)
         {
            const double uRe = re[i + k], uIm = im[i + k];
            const double vRe = re[i + k + half] * curRe - im[i + k + half] * curIm;
            const double vIm = re[i + k + half] * curIm + im[i + k + half] * curRe;
            re[i + k] = uRe + vRe;
            im[i + k] = uIm + vIm;
            re[i + k + half] = uRe - vRe;
            im[i + k + half] = uIm - vIm;
            const double nextRe = curRe * wRe - curIm * wIm;
            curIm = curRe * wIm + curIm * wRe;
            curRe = nextRe;
         }
      }
   }
}

static double MeasureAsrDb(const std::vector<float>& y, int fundBin, double sr)
{
   constexpr int N = 65536;
   constexpr int kWarmup = 4096;
   std::vector<double> re(N), im(N, 0.0);
   for (int i = 0; i < N; i++)
   {
      const double w = 0.5 * (1.0 - std::cos(2.0 * M_PI * (double)i / (double)N));
      re[i] = (double)y[kWarmup + i] * w;
   }
   Fft64(re, im);

   const int maxBin = (int)(20000.0 * (double)N / sr);
   std::vector<uint8_t> isHarm(N / 2 + 1, 0);
   for (int b = 0; b <= 4; b++) isHarm[b] = 1;
   for (int h = 1; h * fundBin < N / 2; h++)
   {
      const int center = h * fundBin;
      for (int d = -3; d <= 3; d++)
      {
         const int b = center + d;
         if (b >= 0 && b <= N / 2) isHarm[b] = 1;
      }
   }
   double sigPow = 0.0, aliasPow = 0.0;
   for (int b = 5; b <= maxBin; b++)
   {
      const double p = re[b] * re[b] + im[b] * im[b];
      if (isHarm[b]) sigPow += p;
      else aliasPow += p;
   }
   if (sigPow <= 1e-30) return -140.0;
   return 10.0 * std::log10(std::max(aliasPow, 1e-30) / sigPow);
}

// Spectral magnitude deviation (dB) on 4096-pt Hann frames [20 Hz..18 kHz] vs reference
static double MeasureSpectralDiffDb(const std::vector<float>& y, const std::vector<float>& ref, double sr)
{
   constexpr int kFft = 4096;
   constexpr int kHop = 2048;
   constexpr int kWarmup = 4096;
   const int n = (int)y.size();
   const int maxBin = (int)(18000.0 * (double)kFft / sr);
   std::vector<double> r1(kFft), i1(kFft), r2(kFft), i2(kFft);
   double errPow = 0.0, refPow = 0.0;

   for (int start = kWarmup; start + kFft <= n; start += kHop)
   {
      for (int i = 0; i < kFft; i++)
      {
         const double w = 0.5 * (1.0 - std::cos(2.0 * M_PI * (double)i / (double)kFft));
         r1[i] = (double)y[start + i] * w;   i1[i] = 0.0;
         r2[i] = (double)ref[start + i] * w; i2[i] = 0.0;
      }
      Fft64(r1, i1);
      Fft64(r2, i2);
      for (int b = 2; b <= maxBin; b++)
      {
         const double m1 = std::hypot(r1[b], i1[b]);
         const double m2 = std::hypot(r2[b], i2[b]);
         const double d = m1 - m2;
         errPow += d * d;
         refPow += m2 * m2;
      }
   }
   if (refPow <= 1e-30) return -140.0;
   return 10.0 * std::log10(std::max(errPow, 1e-30) / refPow);
}

// Locked adaptive oversampling policy (from Phase C Pareto table)
static int SelectAdaptiveOs(int routing, const int models[3], const float amounts[3],
                            const SaturatorDsp::Curve c[3], double totalDrive)
{
   int active = 0;
   for (int s = 0; s < 3; s++)
      if (models[s] != SaturatorDsp::kOff) active++;
   if (active == 0)
      return 1;

   const bool useSerialAdaa2 =
      (routing == SaturatorDsp::kSerial || routing == SaturatorDsp::kFeedback) &&
      SaturatorDsp::CanUseSerialAdaa2(c, 3, totalDrive);
   if (useSerialAdaa2)
      return 4; // 4x + SerialAdaa2 (GL8) proven <= -75.8 dB up to 108 dB gain

   int req = 2;
   for (int s = 0; s < 3; s++)
   {
      const int m = models[s];
      const float a = amounts[s];
      int r = 1;
      switch (m)
      {
      case SaturatorDsp::kOff:     r = 1; break;
      case SaturatorDsp::kTube:    r = (a <= 0.30f) ? 2 : (a <= 0.75f ? 4 : 8); break;
      case SaturatorDsp::kTape:    r = (a <= 0.30f) ? 2 : (a <= 0.65f ? 4 : 8); break;
      case SaturatorDsp::kDiode:   r = (a <= 0.55f) ? 4 : 8; break;
      case SaturatorDsp::kFold:    r = (a <= 0.50f) ? 2 : (a <= 0.75f ? 4 : 8); break;
      case SaturatorDsp::kCrush:   r = (a <= 0.55f) ? 2 : 8; break;
      case SaturatorDsp::kRectify: r = 8; break;
      default:                     r = 8; break;
      }
      req = std::max(req, r);
   }
   // Cascaded ADAA1 stages compound bandwidth -> bump 1 step when >= 2 stages chain
   if ((routing == SaturatorDsp::kSerial || routing == SaturatorDsp::kMidSide || routing == SaturatorDsp::kFeedback) &&
       active >= 2 && req < 8)
   {
      req *= 2;
   }
   return req;
}

// Execute a full SaturatorKernel-equivalent 3-stage graph at chosen `osFactor` (1, 2, 4, or 8)
static void RunGraph(int osFactor, int routing, const int models[3], const float amounts[3], float fbAmt,
                     const std::vector<float>& inL, const std::vector<float>& inR,
                     std::vector<float>& outL, std::vector<float>& outR, double sr, double& nsPerFrame)
{
   const int n = (int)inL.size();
   outL.resize(n);
   outR.resize(n);

   SaturatorDsp::Curve c[3];
   double totalDrive = 1.0;
   int active = 0;
   for (int s = 0; s < 3; s++)
   {
      c[s] = SaturatorDsp::Curve(models[s], amounts[s]);
      if (models[s] != SaturatorDsp::kOff)
      {
         active++;
         if (models[s] != SaturatorDsp::kCrush) totalDrive *= c[s].gain;
      }
   }
   const float feedback = std::clamp(fbAmt, 0.0f, 0.95f) / (float)totalDrive;
   const bool useSerialAdaa2 =
      (routing == SaturatorDsp::kSerial || routing == SaturatorDsp::kFeedback) &&
      SaturatorDsp::CanUseSerialAdaa2(c, 3, totalDrive);
   double loX = -16.0, hiX = 16.0;
   if (useSerialAdaa2) SaturatorDsp::SerialActiveBounds(c, 3, loX, hiX);

   MinPhaseOversampler os;
   if (osFactor > 1) os.Prepare(osFactor, sr);
   const double osRate = sr * (double)osFactor;

   SaturatorDsp::Adaa adaa[3][2];
   SaturatorDsp::SerialAdaa2 ser[2];
   SaturatorDsp::Crossover lowSplit[2], highSplit[2];
   SaturatorDsp::Allpass lowAp[2];
   for (int ch = 0; ch < 2; ch++)
   {
      lowSplit[ch].Prepare(osRate, SaturatorDsp::kLowCrossoverHz);
      highSplit[ch].Prepare(osRate, SaturatorDsp::kHighCrossoverHz);
      lowAp[ch].Prepare(osRate, SaturatorDsp::kHighCrossoverHz);
   }
   const int fbDelay = std::max(1, (int)std::lround(SaturatorDsp::kFeedbackDelaySec * sr));
   const float fbCoef = (float)std::exp(-2.0 * M_PI * SaturatorDsp::kFeedbackLowpassHz / sr);
   std::vector<float> fbLine[2] = { std::vector<float>(fbDelay, 0.0f), std::vector<float>(fbDelay, 0.0f) };
   float fbState[2] = { 0.0f, 0.0f };
   int fbPos = 0;

   auto runStage = [&](int s, int slot, float x) -> float {
      if (c[s].model == SaturatorDsp::kOff) return x;
      return adaa[s][slot].Process(x, c[s]);
   };

   float buf[2][8];
   auto t0 = Clock::now();
   for (int i = 0; i < n; i++)
   {
      float x0 = inL[i], x1 = inR[i];
      if (routing == SaturatorDsp::kFeedback)
      {
         const float d0 = fbLine[0][fbPos], d1 = fbLine[1][fbPos];
         fbState[0] = d0 + fbCoef * (fbState[0] - d0);
         fbState[1] = d1 + fbCoef * (fbState[1] - d1);
         x0 += feedback * fbState[0];
         x1 += feedback * fbState[1];
      }
      if (osFactor == 1)
      {
         buf[0][0] = x0;
         buf[1][0] = x1;
      }
      else
      {
         os.Up(0, x0, buf[0]);
         os.Up(1, x1, buf[1]);
      }

      for (int k = 0; k < osFactor; k++)
      {
         if (routing == SaturatorDsp::kMidSide)
         {
            const float l = buf[0][k], r = buf[1][k];
            const float m = runStage(0, 0, 0.5f * (l + r));
            const float sd = runStage(1, 1, 0.5f * (l - r));
            buf[0][k] = runStage(2, 0, m + sd);
            buf[1][k] = runStage(2, 1, m - sd);
         }
         else
         {
            for (int ch = 0; ch < 2; ch++)
            {
               float& v = buf[ch][k];
               if (routing == SaturatorDsp::kParallel)
               {
                  if (active > 0)
                  {
                     float sum = 0.0f;
                     for (int s = 0; s < 3; s++)
                        if (c[s].model != SaturatorDsp::kOff) sum += runStage(s, ch, v);
                     v = sum / (float)active;
                  }
               }
               else if (routing == SaturatorDsp::kBands)
               {
                  float lo, rest, mid, hi;
                  lowSplit[ch].Split(v, lo, rest);
                  highSplit[ch].Split(rest, mid, hi);
                  lo = lowAp[ch].Process(lo);
                  v = runStage(0, ch, lo) + runStage(1, ch, mid) + runStage(2, ch, hi);
               }
               else if (useSerialAdaa2)
               {
                  v = ser[ch].Process(v, c, 3, loX, hiX);
               }
               else
               {
                  v = runStage(2, ch, runStage(1, ch, runStage(0, ch, v)));
               }
            }
         }
      }

      const float y0 = (osFactor == 1) ? buf[0][0] : os.Down(0, buf[0]);
      const float y1 = (osFactor == 1) ? buf[1][0] : os.Down(1, buf[1]);
      if (routing == SaturatorDsp::kFeedback)
      {
         fbLine[0][fbPos] = std::clamp(y0, -4.0f, 4.0f);
         fbLine[1][fbPos] = std::clamp(y1, -4.0f, 4.0f);
         fbPos = (fbPos + 1) % fbDelay;
      }
      outL[i] = y0;
      outR[i] = y1;
   }
   nsPerFrame = NsPerSample(t0, Clock::now(), n);
}

static const char* RoutingName(int r)
{
   static const char* kR[] = { "serial", "parallel", "mid-side", "3-band", "feedback" };
   return (r >= 0 && r < 5) ? kR[r] : "serial";
}

// Culturally diverse musical test signals (48 kHz)
static void MakeMusicalSignals(int N, double sr, std::vector<std::pair<std::string, std::vector<float>>>& sigs)
{
   // 1. Acid 303 resonant saw sweep (110 Hz with sweeping resonant harmonics)
   {
      std::vector<float> s(N, 0.0f);
      double ph = 0.0;
      for (int i = 0; i < N; i++)
      {
         double t = (double)i / sr;
         double f0 = 110.0 * (1.0 + 0.02 * std::sin(2.0 * M_PI * 3.0 * t));
         ph += f0 / sr;
         ph -= std::floor(ph);
         double cutoff = 400.0 + 6000.0 * (0.5 + 0.5 * std::sin(2.0 * M_PI * 0.8 * t));
         double v = 0.0;
         for (int h = 1; h <= 36; h++)
         {
            double fh = h * f0;
            if (fh > 16000.0) break;
            double d = (fh - cutoff) / (0.18 * cutoff);
            double res = 1.0 / (1.0 + d * d) * 1.8 + (fh < cutoff ? 1.0 : 0.05);
            v += (res / (double)h) * std::sin(2.0 * M_PI * h * ph);
         }
         s[i] = (float)(0.22 * v);
      }
      sigs.push_back({ "acid_303_sweep", std::move(s) });
   }
   // 2. Vocal formant harmonic complex (220 Hz + vibrato + 3 formants)
   {
      std::vector<float> s(N, 0.0f);
      double ph = 0.0;
      const double fC[3] = { 700.0, 1400.0, 2800.0 };
      const double fBw[3] = { 100.0, 160.0, 260.0 };
      for (int i = 0; i < N; i++)
      {
         double t = (double)i / sr;
         double f0 = 220.0 * (1.0 + 0.015 * std::sin(2.0 * M_PI * 5.4 * t));
         ph += f0 / sr;
         double v = 0.0;
         for (int h = 1; h <= 24; h++)
         {
            double fh = h * f0;
            double env = 0.0;
            for (int k = 0; k < 3; k++)
            {
               double d = (fh - fC[k]) / fBw[k];
               env += 1.0 / (1.0 + d * d);
            }
            v += env * std::sin(2.0 * M_PI * h * ph);
         }
         s[i] = (float)(0.18 * v);
      }
      sigs.push_back({ "vocal_formants", std::move(s) });
   }
   // 3. Tanpura / Sitar-style rich inharmonic Jivari drone (beating + bright overtones to 12 kHz)
   {
      std::vector<float> s(N, 0.0f);
      const double strings[4] = { 130.81, 196.00, 196.35, 261.63 }; // Pa-Sa-Sa-Sa with Jivari detune
      for (int i = 0; i < N; i++)
      {
         double t = (double)i / sr;
         double v = 0.0;
         for (int st = 0; st < 4; st++)
         {
            double pluckT = std::fmod(t + st * 0.34, 1.36);
            double env = std::exp(-1.2 * pluckT) * (1.0 - std::exp(-80.0 * pluckT));
            for (int h = 1; h <= 30; h++)
            {
               double fh = strings[st] * h * std::sqrt(1.0 + 0.00025 * h * h); // stiff string inharmonicity
               if (fh > 14000.0) break;
               double jivari = 0.5 + 0.5 * std::sin(2.0 * M_PI * (0.4 * h + 0.7) * pluckT);
               v += env * jivari / std::pow((double)h, 0.65) * std::sin(2.0 * M_PI * fh * t);
            }
         }
         s[i] = (float)(0.10 * v);
      }
      sigs.push_back({ "tanpura_jivari_drone", std::move(s) });
   }
   // 4. Tabla / Snare percussive transient (pitched membrane modes + sharp attack)
   {
      std::vector<float> s(N, 0.0f);
      const double modes[6] = { 1.0, 1.59, 2.14, 2.30, 2.92, 3.60 }; // circular membrane ratios
      uint32_t rng = 777u;
      for (int i = 0; i < N; i++)
      {
         double t = std::fmod((double)i / sr, 0.25);
         double v = 0.0;
         for (int m = 0; m < 6; m++)
         {
            double f = 190.0 * modes[m] * (1.0 + 0.15 * std::exp(-40.0 * t));
            v += std::exp(-(6.0 + 8.0 * m) * t) * std::sin(2.0 * M_PI * f * t) / (1.0 + 0.4 * m);
         }
         rng = rng * 1664525u + 1013904223u;
         double nz = ((double)(rng >> 8) / 16777216.0 - 0.5) * 2.0;
         v += 0.5 * std::exp(-180.0 * t) * nz;
         s[i] = (float)(0.30 * v);
      }
      sigs.push_back({ "tabla_transient", std::move(s) });
   }
   // 5. Polyphonic minor-9th chord (dense intermodulation)
   {
      std::vector<float> s(N, 0.0f);
      const double notes[5] = { 146.83, 220.00, 261.63, 329.63, 392.00 }; // Dm9
      for (int i = 0; i < N; i++)
      {
         double t = (double)i / sr;
         double v = 0.0;
         for (double f0 : notes)
            for (int h = 1; h <= 10; h++)
               v += (1.0 / (double)h) * std::sin(2.0 * M_PI * f0 * h * t);
         s[i] = (float)(0.10 * v);
      }
      sigs.push_back({ "poly_dm9_chord", std::move(s) });
   }
}

int main(int argc, char** argv)
{
   const std::string outDir = (argc > 1) ? argv[1] : ".";
   constexpr double kSR = 48000.0;
   constexpr int N = 65536 + 4096;
   constexpr int kBinHi = 5717; // 4187.3 Hz prime bin

   std::vector<float> sineL(N), sineR(N), baseL, baseR, adapL, adapR;
   for (int i = 0; i < N; i++)
   {
      sineL[i] = (float)(0.8 * std::sin(2.0 * M_PI * (double)kBinHi * (double)i / 65536.0));
      sineR[i] = (float)(0.7 * std::sin(2.0 * M_PI * (double)kBinHi * (double)i / 65536.0 + 0.7));
   }

   // =========================================================================
   // Blind set: 60 random unseen patches (seed = 20270102), scored ONCE!
   // =========================================================================
   uint32_t rng = 20270102u;
   auto rndU = [&]() { rng = rng * 1664525u + 1013904223u; return rng; };
   auto rndF = [&]() { return (float)(rndU() >> 8) / 16777216.0f; };

   std::ofstream f(outDir + "/phase2-heldout.csv");
   f << "patch_id,routing,m0,m1,m2,a0,a1,a2,fb,adap_os,base_asr_db,adap_asr_db,base_ns,adap_ns,speedup,pass_h2\n";

   int passCount = 0;
   double logSpeedupSum = 0.0;
   int osHist[9] = {};

   for (int p = 0; p < 60; p++)
   {
      const int routing = p % 5; // balanced across all 5 routings (12 each)
      int m[3];
      float a[3];
      for (int s = 0; s < 3; s++)
      {
         // ~35% chance stage is off (realistic patches often use 1-2 stages, sometimes 3)
         m[s] = (rndF() < 0.35f) ? SaturatorDsp::kOff : (1 + (int)(rndU() % 6));
         a[s] = 0.1f + 0.9f * rndF();
      }
      if (m[0] == 0 && m[1] == 0 && m[2] == 0) m[0] = 1 + (int)(rndU() % 6);
      const float fb = (routing == SaturatorDsp::kFeedback) ? (0.1f + 0.6f * rndF()) : 0.0f;

      SaturatorDsp::Curve c[3];
      double totalDrive = 1.0;
      for (int s = 0; s < 3; s++)
      {
         c[s] = SaturatorDsp::Curve(m[s], a[s]);
         if (m[s] != SaturatorDsp::kOff && m[s] != SaturatorDsp::kCrush) totalDrive *= c[s].gain;
      }
      const int adapOs = SelectAdaptiveOs(routing, m, a, c, totalDrive);
      osHist[adapOs]++;

      double baseNs = 0.0, adapNs = 0.0;
      RunGraph(8, routing, m, a, fb, sineL, sineR, baseL, baseR, kSR, baseNs);
      RunGraph(adapOs, routing, m, a, fb, sineL, sineR, adapL, adapR, kSR, adapNs);

      const double baseAsr = std::max(MeasureAsrDb(baseL, kBinHi, kSR), MeasureAsrDb(baseR, kBinHi, kSR));
      const double adapAsr = std::max(MeasureAsrDb(adapL, kBinHi, kSR), MeasureAsrDb(adapR, kBinHi, kSR));
      const bool pass = (adapAsr <= -70.0) || (adapAsr <= baseAsr + 3.0);
      if (pass) passCount++;
      const double spd = baseNs / std::max(adapNs, 1e-6);
      logSpeedupSum += std::log(spd);

      f << p << "," << RoutingName(routing) << "," << m[0] << "," << m[1] << "," << m[2] << ","
        << a[0] << "," << a[1] << "," << a[2] << "," << fb << "," << adapOs << ","
        << baseAsr << "," << adapAsr << "," << baseNs << "," << adapNs << "," << spd << "," << (pass ? 1 : 0) << "\n";
   }
   f.close();

   const double geomeanSpd = std::exp(logSpeedupSum / 60.0);
   const double cpuRedPct = (1.0 - 1.0 / geomeanSpd) * 100.0;
   printf("=== PHASE D: Blind 60-Patch Evaluation ===\n");
   printf("H2 Compliance: %d / 60 (%.1f%%) | OS hist: 1x=%d 2x=%d 4x=%d 8x=%d\n",
          passCount, 100.0 * passCount / 60.0, osHist[1], osHist[2], osHist[4], osHist[8]);
   printf("Geomean Speedup: %.2fx (CPU reduction: %.1f%%)\n\n", geomeanSpd, cpuRedPct);

   // =========================================================================
   // Culturally diverse musical corpus (5 signals x 3 representative presets)
   // =========================================================================
   std::vector<std::pair<std::string, std::vector<float>>> sigs;
   MakeMusicalSignals(N, kSR, sigs);
   struct MusPreset { const char* name; int routing; int m[3]; float a[3]; };
   const MusPreset mPresets[] = {
      { "WarmTubeTape_Serial", SaturatorDsp::kSerial,   { 1, 2, 0 }, { 0.65f, 0.55f, 0.0f } },
      { "HeavyDiode3_Serial",  SaturatorDsp::kSerial,   { 1, 2, 3 }, { 0.85f, 0.80f, 0.75f } },
      { "3Band_Color",         SaturatorDsp::kBands,    { 1, 2, 4 }, { 0.50f, 0.45f, 0.40f } },
   };
   std::ofstream fm(outDir + "/phase2-musical.csv");
   fm << "signal,preset,adap_os,spec_diff_vs_8x_db,base_ns,adap_ns,speedup\n";
   printf("=== PHASE D: Culturally Diverse Musical Corpus (vs 8x Baseline) ===\n");
   printf("%-22s %-20s | OS | Diff_dB | Base_ns Adap_ns | Spd\n", "Signal", "Preset");
   printf("-------------------------------------------------------------------------\n");
   for (const auto& sp : sigs)
   {
      for (const auto& mp : mPresets)
      {
         SaturatorDsp::Curve c[3];
         double td = 1.0;
         for (int s = 0; s < 3; s++)
         {
            c[s] = SaturatorDsp::Curve(mp.m[s], mp.a[s]);
            if (mp.m[s] != 0 && mp.m[s] != 6) td *= c[s].gain;
         }
         const int adapOs = SelectAdaptiveOs(mp.routing, mp.m, mp.a, c, td);
         double bNs = 0.0, aNs = 0.0;
         RunGraph(8, mp.routing, mp.m, mp.a, 0.0f, sp.second, sp.second, baseL, baseR, kSR, bNs);
         RunGraph(adapOs, mp.routing, mp.m, mp.a, 0.0f, sp.second, sp.second, adapL, adapR, kSR, aNs);
         const double diffDb = MeasureSpectralDiffDb(adapL, baseL, kSR);
         const double spd = bNs / std::max(aNs, 1e-6);
         fm << sp.first << "," << mp.name << "," << adapOs << "," << diffDb << "," << bNs << "," << aNs << "," << spd << "\n";
         printf("%-22s %-20s | %dx | %7.1f | %7.1f %7.1f | %.2fx\n",
                sp.first.c_str(), mp.name, adapOs, diffDb, bNs, aNs, spd);
      }
   }
   fm.close();
   return 0;
}
