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

// ============================================================================
// Exact Float64 radix-2 FFT for N = 65536 (golden spectral aliasing oracle)
// ============================================================================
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

// Exact Aliasing-to-Signal Ratio (dB) on a periodic single-tone test signal
// aligned to prime FFT bin `fundBin` (N = 65536, fs = 48000 Hz, audible band <= 20 kHz).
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
   // Mark DC (0..4) and all true harmonics k * fundBin < N/2 (with +/- 3 Hann mainlobe)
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

// ============================================================================
// 4-point Gauss-Legendre composite ADAA2 (half the quadrature points of GL8)
// ============================================================================
struct SerialAdaa2GL4
{
   static constexpr double kGL4X[4] = {
      0.06943184420297371, 0.33000947820757187, 0.66999052179242813, 0.93056815579702629
   };
   static constexpr double kGL4W[4] = {
      0.17392742256872693, 0.32607257743127307, 0.32607257743127307, 0.17392742256872693
   };

   double prevX = 0.0, prevI1 = 0.0;
   bool primed = false;

   void Reset() { primed = false; }

   float Process(float xIn, const SaturatorDsp::Curve* c, int stages, double loX, double hiX)
   {
      const double x = (double)xIn;
      const double gx = SaturatorDsp::EvalSerial(c, stages, x);
      if (!primed)
      {
         prevX = x;
         prevI1 = 0.5 * gx;
         primed = true;
         return (float)gx;
      }
      const double a = prevX;
      const double ga = SaturatorDsp::EvalSerial(c, stages, a);
      const double dx = x - a;
      double I0 = 0.0, I1 = 0.0;
      if (std::fabs(dx) < 1.0e-12 || std::fabs(gx - ga) < 1.0e-6)
      {
         const double gm = 0.5 * (ga + gx);
         I0 = gm;
         I1 = 0.5 * gm;
      }
      else
      {
         double uA = (loX - a) / dx;
         double uB = (hiX - a) / dx;
         if (uA > uB) std::swap(uA, uB);
         const double uLo = std::clamp(uA, 0.0, 1.0);
         const double uHi = std::clamp(uB, 0.0, 1.0);
         if (uLo > 0.0) { I0 += ga * uLo; I1 += 0.5 * ga * uLo * uLo; }
         if (uHi > uLo)
         {
            auto integratePanel = [&](double pLo, double pHi) {
               const double pw = pHi - pLo;
               if (pw <= 0.0) return;
               for (int j = 0; j < 4; j++)
               {
                  const double u = pLo + kGL4X[j] * pw;
                  const double w = kGL4W[j] * pw;
                  const double g = SaturatorDsp::EvalSerial(c, stages, a + u * dx);
                  I0 += g * w;
                  I1 += g * u * w;
               }
            };
            const double uZero = -a / dx;
            if (uZero > uLo && uZero < uHi)
            {
               integratePanel(uLo, uZero);
               integratePanel(uZero, uHi);
            }
            else
            {
               const double mid = 0.5 * (uLo + uHi);
               integratePanel(uLo, mid);
               integratePanel(mid, uHi);
            }
         }
         if (uHi < 1.0) { I0 += gx * (1.0 - uHi); I1 += 0.5 * gx * (1.0 - uHi * uHi); }
      }
      const double y = prevI1 + (I0 - I1);
      prevX = x;
      prevI1 = I1;
      return (float)y;
   }
};

static const char* ModelName(int m)
{
   static const char* kN[] = { "off", "tube", "tape", "diode", "fold", "rectify", "crush" };
   return (m >= 0 && m <= 6) ? kN[m] : "off";
}

// Run a single-stage curve at (osFactor, useAdaa) on input `in`
static void RunSingleStage(int osFactor, bool useAdaa, const SaturatorDsp::Curve& c,
                           const std::vector<float>& in, std::vector<float>& out, double sr, double& nsPerSmp)
{
   const int n = (int)in.size();
   out.resize(n);
   MinPhaseOversampler os;
   if (osFactor > 1) os.Prepare(osFactor, sr);
   SaturatorDsp::Adaa adaa;
   float buf[8];

   auto t0 = Clock::now();
   if (osFactor == 1)
   {
      if (useAdaa)
         for (int i = 0; i < n; i++) out[i] = adaa.Process(in[i], c);
      else
         for (int i = 0; i < n; i++) out[i] = (float)c.Value((double)in[i]);
   }
   else
   {
      for (int i = 0; i < n; i++)
      {
         os.Up(0, in[i], buf);
         if (useAdaa)
            for (int k = 0; k < osFactor; k++) buf[k] = adaa.Process(buf[k], c);
         else
            for (int k = 0; k < osFactor; k++) buf[k] = (float)c.Value((double)buf[k]);
         out[i] = os.Down(0, buf);
      }
   }
   nsPerSmp = NsPerSample(t0, Clock::now(), n);
}

// Run a 3-stage serial chain with method: 0=ADAA1, 1=GL8, 2=GL4
static void RunSerial3(int osFactor, int method, const SaturatorDsp::Curve c[3],
                       const std::vector<float>& in, std::vector<float>& out, double sr, double& nsPerSmp)
{
   const int n = (int)in.size();
   out.resize(n);
   MinPhaseOversampler os;
   if (osFactor > 1) os.Prepare(osFactor, sr);
   SaturatorDsp::Adaa adaa[3];
   SaturatorDsp::SerialAdaa2 gl8;
   SerialAdaa2GL4 gl4;
   double loX = -16.0, hiX = 16.0;
   if (method > 0) SaturatorDsp::SerialActiveBounds(c, 3, loX, hiX);
   float buf[8];

   auto t0 = Clock::now();
   for (int i = 0; i < n; i++)
   {
      if (osFactor == 1) buf[0] = in[i];
      else os.Up(0, in[i], buf);

      for (int k = 0; k < osFactor; k++)
      {
         if (method == 0)
         {
            float v = buf[k];
            for (int s = 0; s < 3; s++)
               if (c[s].model != SaturatorDsp::kOff) v = adaa[s].Process(v, c[s]);
            buf[k] = v;
         }
         else if (method == 1)
            buf[k] = gl8.Process(buf[k], c, 3, loX, hiX);
         else
            buf[k] = gl4.Process(buf[k], c, 3, loX, hiX);
      }
      out[i] = (osFactor == 1) ? buf[0] : os.Down(0, buf);
   }
   nsPerSmp = NsPerSample(t0, Clock::now(), n);
}

int main(int argc, char** argv)
{
   const std::string outDir = (argc > 1) ? argv[1] : ".";
   constexpr double kSR = 48000.0;
   constexpr int N = 65536 + 4096;
   constexpr int kBinLo = 1703; // ~1247.3 Hz (prime)
   constexpr int kBinHi = 5717; // ~4187.3 Hz (prime)

   std::vector<float> sineLo(N), sineHi(N), out(N);
   for (int i = 0; i < N; i++)
   {
      sineLo[i] = (float)(0.8 * std::sin(2.0 * M_PI * (double)kBinLo * (double)i / 65536.0));
      sineHi[i] = (float)(0.8 * std::sin(2.0 * M_PI * (double)kBinHi * (double)i / 65536.0));
   }

   // =========================================================================
   // Phase 0: Full single-stage Pareto grid (6 curves x 4 drives x 4 OS x 2 methods)
   // =========================================================================
   {
      std::ofstream f(outDir + "/phase0-pareto.csv");
      f << "model,amount,os,method,asr_1247_db,asr_4187_db,worst_asr_db,ns_per_sample\n";
      const float amounts[4] = { 0.25f, 0.50f, 0.75f, 1.00f };
      const int osFactors[4] = { 1, 2, 4, 8 };

      printf("=== PHASE 0: Single-Stage Pareto Summary (4187 Hz worst-case ASR dB / ns/smp) ===\n");
      for (int m = 1; m < SaturatorDsp::kNumModels; m++)
      {
         for (float amt : amounts)
         {
            SaturatorDsp::Curve c(m, amt);
            for (int osf : osFactors)
            {
               for (int useAdaa = 0; useAdaa <= 1; useAdaa++)
               {
                  double nsLo = 0.0, nsHi = 0.0;
                  RunSingleStage(osf, useAdaa != 0, c, sineLo, out, kSR, nsLo);
                  const double asrLo = MeasureAsrDb(out, kBinLo, kSR);
                  RunSingleStage(osf, useAdaa != 0, c, sineHi, out, kSR, nsHi);
                  const double asrHi = MeasureAsrDb(out, kBinHi, kSR);
                  const double worst = std::max(asrLo, asrHi);
                  const double ns = 0.5 * (nsLo + nsHi);
                  f << ModelName(m) << "," << amt << "," << osf << ","
                    << (useAdaa ? "ADAA1" : "Raw") << ","
                    << asrLo << "," << asrHi << "," << worst << "," << ns << "\n";
               }
            }
         }
      }
      f.close();
   }

   // =========================================================================
   // Phase 1: High-gain 3-stage monotonic serial chains (H1 test!)
   // =========================================================================
   {
      std::ofstream f(outDir + "/phase1-serial-gl.csv");
      f << "chain,amount,total_gain_db,os,method,asr_1247_db,asr_4187_db,worst_asr_db,ns_per_sample\n";

      struct ChainDef { const char* name; int m[3]; };
      const ChainDef chains[] = {
         { "tube3",        { SaturatorDsp::kTube,  SaturatorDsp::kTube,  SaturatorDsp::kTube  } },
         { "tape3",        { SaturatorDsp::kTape,  SaturatorDsp::kTape,  SaturatorDsp::kTape  } },
         { "diode3",       { SaturatorDsp::kDiode, SaturatorDsp::kDiode, SaturatorDsp::kDiode } },
         { "tube_tape_dio",{ SaturatorDsp::kTube,  SaturatorDsp::kTape,  SaturatorDsp::kDiode } },
      };
      const float amounts[3] = { 0.50f, 0.75f, 1.00f };
      struct Cfg { int os; int method; const char* label; };
      const Cfg cfgs[] = {
         { 8, 0, "8x_ADAA1" },
         { 8, 1, "8x_GL8"   },
         { 8, 2, "8x_GL4"   },
         { 4, 1, "4x_GL8"   },
         { 4, 2, "4x_GL4"   },
         { 2, 1, "2x_GL8"   },
         { 2, 2, "2x_GL4"   },
      };

      printf("\n=== PHASE 1: High-Gain 3-Stage Serial Chains (H1) ===\n");
      printf("%-14s %4s | %-10s | %9s %9s | %8s\n", "Chain", "Amt", "Config", "ASR_1247", "ASR_4187", "ns/smp");
      printf("------------------------------------------------------------------\n");
      for (const auto& ch : chains)
      {
         for (float amt : amounts)
         {
            SaturatorDsp::Curve c[3] = {
               SaturatorDsp::Curve(ch.m[0], amt),
               SaturatorDsp::Curve(ch.m[1], amt),
               SaturatorDsp::Curve(ch.m[2], amt)
            };
            const double totDb = 3.0 * 36.0 * amt;
            for (const auto& cfg : cfgs)
            {
               double nsLo = 0.0, nsHi = 0.0;
               RunSerial3(cfg.os, cfg.method, c, sineLo, out, kSR, nsLo);
               const double asrLo = MeasureAsrDb(out, kBinLo, kSR);
               RunSerial3(cfg.os, cfg.method, c, sineHi, out, kSR, nsHi);
               const double asrHi = MeasureAsrDb(out, kBinHi, kSR);
               const double worst = std::max(asrLo, asrHi);
               const double ns = 0.5 * (nsLo + nsHi);
               f << ch.name << "," << amt << "," << totDb << "," << cfg.os << "," << cfg.label << ","
                 << asrLo << "," << asrHi << "," << worst << "," << ns << "\n";
               if (amt == 1.0f || std::strcmp(ch.name, "tube_tape_dio") == 0)
               {
                  printf("%-14s %4.2f | %-10s | %8.1f  %8.1f  | %7.1f\n",
                         ch.name, amt, cfg.label, asrLo, asrHi, ns);
               }
            }
         }
      }
      f.close();
   }

   return 0;
}
