#include "AudioSummary.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

#include "core/ContactSheet.h"
#include "core/Provenance.h"
#include "platform/AppPaths.h"
#include "stb_image_write.h"

namespace AudioSummary
{
   namespace
   {
      const double kPi = 3.14159265358979323846;
      const double kNaN = std::numeric_limits<double>::quiet_NaN();

      constexpr int kFftLog2 = 12;
      constexpr int kFftSize = 1 << kFftLog2; // 85 ms at 48 kHz
      constexpr int kHop = kFftSize / 4;
      constexpr int kSpecBins = kFftSize / 2 + 1;

      constexpr int kOversample = 4;
      constexpr int kPhaseTaps = 12;

      constexpr int kDiagSpecBins = 128;
      constexpr int kMaxSpecCols = 1024;
      constexpr int kDiagScopeSize = 256;
      constexpr int kMaxWaveBuckets = 1024;
      constexpr double kSpecFloorDb = -80.0;
      constexpr double kSpecCeilDb = 0.0;
      constexpr double kLowEndCutoffHz = 200.0;

      struct Biquad
      {
         double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
         double z1 = 0.0, z2 = 0.0;
         double Run(double x)
         {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
         }
      };

      // BS.1770 K-weighting, re-derived for any sample rate from the analog
      // prototypes behind the standard's 48 kHz coefficient table: a +4 dB
      // high shelf at 1682 Hz followed by a 38 Hz high-pass.
      void KWeighting(double fs, Biquad& shelf, Biquad& highpass)
      {
         {
            const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
            const double K = std::tan(kPi * f0 / fs);
            const double Vh = std::pow(10.0, G / 20.0);
            const double Vb = std::pow(Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;
            shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
            shelf.b1 = 2.0 * (K * K - Vh) / a0;
            shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
            shelf.a1 = 2.0 * (K * K - 1.0) / a0;
            shelf.a2 = (1.0 - K / Q + K * K) / a0;
         }
         {
            const double f0 = 38.13547087602444, Q = 0.5003270373238773;
            const double K = std::tan(kPi * f0 / fs);
            const double a0 = 1.0 + K / Q + K * K;
            highpass.b0 = 1.0;
            highpass.b1 = -2.0;
            highpass.b2 = 1.0;
            highpass.a1 = 2.0 * (K * K - 1.0) / a0;
            highpass.a2 = (1.0 - K / Q + K * K) / a0;
         }
      }

      // 2nd-order Butterworth low-pass (RBJ cookbook) for low-end phase correlation.
      void Lowpass2nd(double fs, double f0, Biquad& lp)
      {
         const double fc = std::clamp(f0, 10.0, fs * 0.45);
         const double w0 = 2.0 * kPi * fc / fs;
         const double cosw0 = std::cos(w0);
         const double sinw0 = std::sin(w0);
         const double Q = 0.7071067811865476;
         const double alpha = sinw0 / (2.0 * Q);
         const double a0 = 1.0 + alpha;
         lp.b0 = ((1.0 - cosw0) * 0.5) / a0;
         lp.b1 = (1.0 - cosw0) / a0;
         lp.b2 = ((1.0 - cosw0) * 0.5) / a0;
         lp.a1 = (-2.0 * cosw0) / a0;
         lp.a2 = (1.0 - alpha) / a0;
      }

      double BesselI0(double x)
      {
         double sum = 1.0, term = 1.0;
         for (int k = 1; k < 40; k++)
         {
            term *= (x / (2.0 * k)) * (x / (2.0 * k));
            sum += term;
         }
         return sum;
      }

      // In-place radix-2 FFT, double precision. Runs a few thousand times
      // per minute of audio, offline - no need for anything faster.
      void Fft(double* re, double* im, int log2N, const std::vector<double>& cosT, const std::vector<double>& sinT)
      {
         const int n = 1 << log2N;
         for (int i = 1, j = 0; i < n; i++)
         {
            int bit = n >> 1;
            for (; j & bit; bit >>= 1)
               j ^= bit;
            j ^= bit;
            if (i < j)
            {
               std::swap(re[i], re[j]);
               std::swap(im[i], im[j]);
            }
         }
         for (int len = 2; len <= n; len <<= 1)
         {
            const int step = n / len;
            for (int i = 0; i < n; i += len)
               for (int k = 0; k < len / 2; k++)
               {
                  const double wr = cosT[(size_t)k * step], wi = sinT[(size_t)k * step];
                  const int a = i + k, b = i + k + len / 2;
                  const double tr = re[b] * wr - im[b] * wi;
                  const double ti = re[b] * wi + im[b] * wr;
                  re[b] = re[a] - tr;
                  im[b] = im[a] - ti;
                  re[a] += tr;
                  im[a] += ti;
               }
         }
      }

      double Lufs(double weightedMeanSquare)
      {
         return weightedMeanSquare > 1e-12 ? -0.691 + 10.0 * std::log10(weightedMeanSquare) : kNaN;
      }

      std::string Num(double v, const char* fmt = "%.2f")
      {
         if (!std::isfinite(v))
            return "null";
         char buf[48];
         std::snprintf(buf, sizeof(buf), fmt, v);
         // "-0.00" reads as a sign error to anything diffing two summaries.
         double back = 0.0;
         if (std::sscanf(buf, "%lf", &back) == 1 && back == 0.0)
            return "0";
         return buf;
      }

      double BandMeanPower(const std::vector<double>& binPower, long long specFrames, double df, double e0, double e1)
      {
         if (specFrames <= 0 || e1 <= e0)
            return 0.0;
         double p = 0.0;
         const int k0 = std::max(0, (int)std::floor(e0 / df - 0.5));
         const int k1 = std::min(kSpecBins - 1, (int)std::ceil(e1 / df + 0.5));
         for (int k = k0; k <= k1; k++)
         {
            const double b0 = ((double)k - 0.5) * df, b1 = ((double)k + 0.5) * df;
            const double overlap = std::min(b1, e1) - std::max(b0, e0);
            if (overlap > 0.0)
               p += binPower[(size_t)k] * overlap / df;
         }
         return p / (double)specFrames;
      }

      // =====================================================================
      // Pure-CPU Drawing Primitives & Compact 5x7 Bitmap Font (Diagnostic PNG)
      // =====================================================================
      struct Rgb
      {
         uint8_t r, g, b;
      };

      Rgb LerpRgb(Rgb a, Rgb b, double t)
      {
         t = std::clamp(t, 0.0, 1.0);
         return {
            (uint8_t)std::lround(a.r + (b.r - a.r) * t),
            (uint8_t)std::lround(a.g + (b.g - a.g) * t),
            (uint8_t)std::lround(a.b + (b.b - a.b) * t),
         };
      }

      // Perceptual inferno/magma-like colormap for spectrogram magnitude.
      Rgb InfernoColor(double t)
      {
         t = std::clamp(t, 0.0, 1.0);
         static const double stops[6] = { 0.0, 0.20, 0.40, 0.62, 0.82, 1.0 };
         static const Rgb colors[6] = {
            { 10, 11, 20 },
            { 42, 16, 86 },
            { 122, 26, 112 },
            { 198, 58, 76 },
            { 242, 134, 42 },
            { 252, 246, 176 },
         };
         for (int i = 0; i < 5; i++)
         {
            if (t <= stops[i + 1])
               return LerpRgb(colors[i], colors[i + 1], (t - stops[i]) / (stops[i + 1] - stops[i]));
         }
         return colors[5];
      }

      struct Canvas
      {
         int w = 0, h = 0;
         std::vector<uint8_t> rgba;

         Canvas(int width, int height, Rgb bg)
            : w(width), h(height), rgba((size_t)width * (size_t)height * 4)
         {
            for (size_t i = 0; i < rgba.size(); i += 4)
            {
               rgba[i + 0] = bg.r;
               rgba[i + 1] = bg.g;
               rgba[i + 2] = bg.b;
               rgba[i + 3] = 255;
            }
         }

         void Put(int x, int y, Rgb c)
         {
            if (x < 0 || y < 0 || x >= w || y >= h)
               return;
            uint8_t* p = rgba.data() + ((size_t)y * (size_t)w + (size_t)x) * 4;
            p[0] = c.r;
            p[1] = c.g;
            p[2] = c.b;
         }

         void Blend(int x, int y, Rgb c, double alpha)
         {
            if (x < 0 || y < 0 || x >= w || y >= h || alpha <= 0.0)
               return;
            alpha = std::clamp(alpha, 0.0, 1.0);
            uint8_t* p = rgba.data() + ((size_t)y * (size_t)w + (size_t)x) * 4;
            p[0] = (uint8_t)std::lround(p[0] * (1.0 - alpha) + c.r * alpha);
            p[1] = (uint8_t)std::lround(p[1] * (1.0 - alpha) + c.g * alpha);
            p[2] = (uint8_t)std::lround(p[2] * (1.0 - alpha) + c.b * alpha);
         }

         void FillRect(int x0, int y0, int rw, int rh, Rgb c, double alpha = 1.0)
         {
            for (int y = std::max(0, y0); y < std::min(h, y0 + rh); y++)
               for (int x = std::max(0, x0); x < std::min(w, x0 + rw); x++)
               {
                  if (alpha >= 1.0)
                     Put(x, y, c);
                  else
                     Blend(x, y, c, alpha);
               }
         }

         void StrokeRect(int x0, int y0, int rw, int rh, Rgb c)
         {
            for (int x = x0; x < x0 + rw; x++)
            {
               Put(x, y0, c);
               Put(x, y0 + rh - 1, c);
            }
            for (int y = y0; y < y0 + rh; y++)
            {
               Put(x0, y, c);
               Put(x0 + rw - 1, y, c);
            }
         }

         void HLine(int x0, int x1, int y, Rgb c, double alpha = 1.0, bool dashed = false)
         {
            if (x0 > x1)
               std::swap(x0, x1);
            for (int x = x0; x <= x1; x++)
               if (!dashed || ((x - x0) / 3) % 2 == 0)
                  Blend(x, y, c, alpha);
         }

         void VLine(int x, int y0, int y1, Rgb c, double alpha = 1.0, bool dashed = false)
         {
            if (y0 > y1)
               std::swap(y0, y1);
            for (int y = y0; y <= y1; y++)
               if (!dashed || ((y - y0) / 3) % 2 == 0)
                  Blend(x, y, c, alpha);
         }

         void Line(int x0, int y0, int x1, int y1, Rgb c, double alpha = 1.0, int thickness = 1)
         {
            const int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
            const int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
            int err = dx + dy;
            while (true)
            {
               if (thickness <= 1)
                  Blend(x0, y0, c, alpha);
               else
                  for (int oy = 0; oy < thickness; oy++)
                     for (int ox = 0; ox < thickness; ox++)
                        Blend(x0 + ox, y0 + oy, c, alpha);
               if (x0 == x1 && y0 == y1)
                  break;
               const int e2 = 2 * err;
               if (e2 >= dy)
               {
                  err += dy;
                  x0 += sx;
               }
               if (e2 <= dx)
               {
                  err += dx;
                  y0 += sy;
               }
            }
         }

         void Circle(int cx, int cy, int r, Rgb c, double alpha = 1.0)
         {
            const int steps = std::max(64, r * 8);
            for (int i = 0; i < steps; i++)
            {
               const double a = 2.0 * kPi * (double)i / (double)steps;
               const int x = (int)std::lround(cx + r * std::cos(a));
               const int y = (int)std::lround(cy + r * std::sin(a));
               Blend(x, y, c, alpha);
            }
         }

         static const uint8_t* Glyph5x7(char ch)
         {
            const char c = (char)std::toupper((unsigned char)ch);
            static const uint8_t kBlank[7] = { 0, 0, 0, 0, 0, 0, 0 };
            static const uint8_t kDigits[10][7] = {
               { 0x0e, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0e }, // 0
               { 0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e }, // 1
               { 0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f }, // 2
               { 0x1f, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0e }, // 3
               { 0x02, 0x06, 0x0a, 0x12, 0x1f, 0x02, 0x02 }, // 4
               { 0x1f, 0x10, 0x1e, 0x01, 0x01, 0x11, 0x0e }, // 5
               { 0x06, 0x08, 0x10, 0x1e, 0x11, 0x11, 0x0e }, // 6
               { 0x1f, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 }, // 7
               { 0x0e, 0x11, 0x11, 0x0e, 0x11, 0x11, 0x0e }, // 8
               { 0x0e, 0x11, 0x11, 0x0f, 0x01, 0x02, 0x0c }, // 9
            };
            static const uint8_t kAlpha[26][7] = {
               { 0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11 }, // A
               { 0x1e, 0x11, 0x11, 0x1e, 0x11, 0x11, 0x1e }, // B
               { 0x0e, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0e }, // C
               { 0x1c, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1c }, // D
               { 0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x1f }, // E
               { 0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x10 }, // F
               { 0x0e, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0f }, // G
               { 0x11, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11 }, // H
               { 0x0e, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0e }, // I
               { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0c }, // J
               { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 }, // K
               { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f }, // L
               { 0x11, 0x1b, 0x15, 0x15, 0x11, 0x11, 0x11 }, // M
               { 0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11 }, // N
               { 0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e }, // O
               { 0x1e, 0x11, 0x11, 0x1e, 0x10, 0x10, 0x10 }, // P
               { 0x0e, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0d }, // Q
               { 0x1e, 0x11, 0x11, 0x1e, 0x14, 0x12, 0x11 }, // R
               { 0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e }, // S
               { 0x1f, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 }, // T
               { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e }, // U
               { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0a, 0x04 }, // V
               { 0x11, 0x11, 0x11, 0x15, 0x15, 0x1b, 0x11 }, // W
               { 0x11, 0x11, 0x0a, 0x04, 0x0a, 0x11, 0x11 }, // X
               { 0x11, 0x11, 0x0a, 0x04, 0x04, 0x04, 0x04 }, // Y
               { 0x1f, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1f }, // Z
            };
            static const uint8_t kDot[7] = { 0, 0, 0, 0, 0, 0x0c, 0x0c };
            static const uint8_t kComma[7] = { 0, 0, 0, 0, 0x0c, 0x04, 0x08 };
            static const uint8_t kColon[7] = { 0, 0x0c, 0x0c, 0, 0x0c, 0x0c, 0 };
            static const uint8_t kMinus[7] = { 0, 0, 0, 0x1f, 0, 0, 0 };
            static const uint8_t kPlus[7] = { 0, 0x04, 0x04, 0x1f, 0x04, 0x04, 0 };
            static const uint8_t kSlash[7] = { 0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10 };
            static const uint8_t kPct[7] = { 0x19, 0x19, 0x02, 0x04, 0x08, 0x13, 0x13 };
            static const uint8_t kUnder[7] = { 0, 0, 0, 0, 0, 0, 0x1f };
            static const uint8_t kLParen[7] = { 0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02 };
            static const uint8_t kRParen[7] = { 0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08 };
            static const uint8_t kLt[7] = { 0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02 };
            static const uint8_t kGt[7] = { 0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08 };
            static const uint8_t kEq[7] = { 0, 0, 0x1f, 0, 0x1f, 0, 0 };
            static const uint8_t kPipe[7] = { 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 };
            static const uint8_t kBang[7] = { 0x04, 0x04, 0x04, 0x04, 0x04, 0, 0x04 };
            if (c >= '0' && c <= '9')
               return kDigits[c - '0'];
            if (c >= 'A' && c <= 'Z')
               return kAlpha[c - 'A'];
            switch (c)
            {
            case '.': return kDot;
            case ',': return kComma;
            case ':': return kColon;
            case '-': return kMinus;
            case '+': return kPlus;
            case '/': return kSlash;
            case '%': return kPct;
            case '_': return kUnder;
            case '(': return kLParen;
            case ')': return kRParen;
            case '<': return kLt;
            case '>': return kGt;
            case '=': return kEq;
            case '|': return kPipe;
            case '!': return kBang;
            default: return kBlank;
            }
         }

         void Text(int x, int y, const std::string& str, Rgb c, int scale = 1, double alpha = 1.0)
         {
            const int adv = 6 * scale;
            for (size_t i = 0; i < str.size(); i++)
            {
               const uint8_t* g = Glyph5x7(str[i]);
               for (int gy = 0; gy < 7; gy++)
                  for (int gx = 0; gx < 5; gx++)
                     if (g[gy] & (0x10 >> gx))
                        for (int sy = 0; sy < scale; sy++)
                           for (int sx = 0; sx < scale; sx++)
                              Blend(x + (int)i * adv + gx * scale + sx, y + gy * scale + sy, c, alpha);
            }
         }

         static int TextWidth(const std::string& str, int scale = 1)
         {
            return str.empty() ? 0 : (int)str.size() * 6 * scale - scale;
         }

         void TextRight(int rightX, int y, const std::string& str, Rgb c, int scale = 1, double alpha = 1.0)
         {
            Text(rightX - TextWidth(str, scale), y, str, c, scale, alpha);
         }
      };

      std::string FmtDbOrDash(double v, const char* fmt = "%.1f")
      {
         if (!std::isfinite(v))
            return "--";
         char buf[32];
         std::snprintf(buf, sizeof(buf), fmt, v);
         if (std::strcmp(buf, "-0.0") == 0 || std::strcmp(buf, "-0.00") == 0)
            return "0.0";
         return buf;
      }

      std::string FmtTime(double sec)
      {
         char buf[32];
         if (sec >= 100.0)
            std::snprintf(buf, sizeof(buf), "%.0fS", sec);
         else if (sec >= 10.0)
            std::snprintf(buf, sizeof(buf), "%.1fS", sec);
         else
            std::snprintf(buf, sizeof(buf), "%.2fS", sec);
         return buf;
      }

      std::string FmtFreq(double hz)
      {
         char buf[32];
         if (hz >= 1000.0)
         {
            const double k = hz / 1000.0;
            if (std::abs(k - std::round(k)) < 0.05)
               std::snprintf(buf, sizeof(buf), "%.0fK", k);
            else
               std::snprintf(buf, sizeof(buf), "%.1fK", k);
         }
         else
            std::snprintf(buf, sizeof(buf), "%.0f", hz);
         return buf;
      }

      struct WaveBucket
      {
         float minV = 0.0f;
         float maxV = 0.0f;
         bool clipped = false;
      };
   }

   struct Analyzer::State
   {
      double fs = 48000.0;
      long long frames = 0;
      bool captureDiag = false;

      // Per channel
      Biquad shelf[2], highpass[2], lowCorrLp[2];
      double sum[2] = { 0.0, 0.0 };
      double sumSq[2] = { 0.0, 0.0 };
      double sumLR = 0.0;
      double sumLowSq[2] = { 0.0, 0.0 };
      double sumLowLR = 0.0;
      double peak = 0.0;
      double truePeak = 0.0;
      long long clipped = 0;
      long long nonFinite = 0;

      // 100 ms sub-blocks: K-weighted mean square summed over channels (the
      // gating blocks are four of these) and the louder channel's raw mean
      // square (silence ratio).
      int subLen = 4800;
      int subCount = 0;
      double subK = 0.0;
      double subRaw[2] = { 0.0, 0.0 };
      std::vector<double> subKs;
      std::vector<double> subRaws;
      double totalK = 0.0;

      // True peak: polyphase windowed-sinc interpolator, 12 taps per phase.
      double taps[kOversample][kPhaseTaps];
      double hist[2][kPhaseTaps] = {};
      int histPos = 0;

      // Spectrum and flux: Hann frames of kFftSize every kHop samples.
      std::vector<double> window, cosT, sinT;
      std::vector<float> ring[2]; // last kFftSize samples per channel
      int ringPos = 0;
      int sinceHop = 0;
      long long ringFilled = 0;
      double windowPower = 0.0;
      std::vector<double> binPower; // accumulated, mean of L and R
      long long specFrames = 0;
      std::vector<double> prevLogMag;
      std::vector<float> flux;
      std::vector<double> re, im, framePower;

      // Optional Audio Vision capture buffers (allocated only when captureDiag == true)
      std::vector<std::pair<int, int>> diagBinRanges; // [k0, k1] per log bin
      std::vector<uint8_t> specCols;                  // cols * kDiagSpecBins, quantized [-80..0 dBFS]
      std::vector<uint8_t> specPending;               // pending column when downsampling
      int specColsCount = 0;
      int specStride = 1;
      int specPendingCount = 0;

      std::vector<uint32_t> scopeHist; // kDiagScopeSize * kDiagScopeSize density grid

      std::vector<WaveBucket> waveBuckets;
      WaveBucket wavePending;
      long long wavePendingFrames = 0;
      long long waveBucketFrames = 1;

      std::vector<double> onsetTimesSec;
      std::vector<double> shortTermLufs; // 400 ms sliding every 100 ms (computed in Finish)

      void CommitSpecColumn(const uint8_t* col)
      {
         if (specStride == 1)
         {
            specCols.insert(specCols.end(), col, col + kDiagSpecBins);
            specColsCount++;
         }
         else
         {
            for (int b = 0; b < kDiagSpecBins; b++)
               specPending[(size_t)b] = std::max(specPending[(size_t)b], col[b]);
            if (++specPendingCount >= specStride)
            {
               specCols.insert(specCols.end(), specPending.begin(), specPending.end());
               std::fill(specPending.begin(), specPending.end(), (uint8_t)0);
               specPendingCount = 0;
               specColsCount++;
            }
         }
         if (specColsCount >= kMaxSpecCols)
         {
            const int half = specColsCount / 2;
            for (int c = 0; c < half; c++)
            {
               uint8_t* dst = specCols.data() + (size_t)c * kDiagSpecBins;
               const uint8_t* a = specCols.data() + (size_t)(c * 2) * kDiagSpecBins;
               const uint8_t* b = specCols.data() + (size_t)(c * 2 + 1) * kDiagSpecBins;
               for (int k = 0; k < kDiagSpecBins; k++)
                  dst[k] = std::max(a[k], b[k]);
            }
            specCols.resize((size_t)half * kDiagSpecBins);
            specColsCount = half;
            specStride *= 2;
         }
      }

      void PushWaveSample(double l, double r, bool clipped)
      {
         const float lo = (float)std::min(l, r);
         const float hi = (float)std::max(l, r);
         if (wavePendingFrames == 0)
         {
            wavePending.minV = lo;
            wavePending.maxV = hi;
            wavePending.clipped = clipped;
         }
         else
         {
            wavePending.minV = std::min(wavePending.minV, lo);
            wavePending.maxV = std::max(wavePending.maxV, hi);
            wavePending.clipped = wavePending.clipped || clipped;
         }
         if (++wavePendingFrames >= waveBucketFrames)
         {
            waveBuckets.push_back(wavePending);
            wavePendingFrames = 0;
            wavePending = {};
            if ((int)waveBuckets.size() >= kMaxWaveBuckets)
            {
               const size_t half = waveBuckets.size() / 2;
               for (size_t i = 0; i < half; i++)
               {
                  const WaveBucket& a = waveBuckets[i * 2];
                  const WaveBucket& b = waveBuckets[i * 2 + 1];
                  waveBuckets[i] = { std::min(a.minV, b.minV), std::max(a.maxV, b.maxV), a.clipped || b.clipped };
               }
               waveBuckets.resize(half);
               waveBucketFrames *= 2;
            }
         }
      }

      void SpectrumFrame()
      {
         std::fill(framePower.begin(), framePower.end(), 0.0);
         for (int ch = 0; ch < 2; ch++)
         {
            for (int i = 0; i < kFftSize; i++)
            {
               re[i] = (double)ring[ch][(size_t)((ringPos + i) & (kFftSize - 1))] * window[i];
               im[i] = 0.0;
            }
            Fft(re.data(), im.data(), kFftLog2, cosT, sinT);
            for (int k = 0; k < kSpecBins; k++)
               framePower[k] += 0.5 * (re[k] * re[k] + im[k] * im[k]);
         }
         // Scaled so the bins of a sine of amplitude A sum to A^2 / 2.
         const double scale = 2.0 / ((double)kFftSize * windowPower);
         double f = 0.0;
         for (int k = 0; k < kSpecBins; k++)
         {
            const double p = framePower[k] * scale;
            framePower[k] = p;
            binPower[k] += p;
            const double logMag = std::log1p(1000.0 * std::sqrt(p));
            if (logMag > prevLogMag[k])
               f += logMag - prevLogMag[k];
            prevLogMag[k] = logMag;
         }
         flux.push_back((float)(f / (double)kSpecBins));
         specFrames++;

         if (captureDiag)
         {
            uint8_t col[kDiagSpecBins];
            for (int b = 0; b < kDiagSpecBins; b++)
            {
               const int k0 = diagBinRanges[(size_t)b].first;
               const int k1 = diagBinRanges[(size_t)b].second;
               double pMax = 0.0;
               for (int k = k0; k <= k1; k++)
                  pMax = std::max(pMax, framePower[(size_t)k]);
               const double db = pMax > 1e-12 ? 10.0 * std::log10(pMax) : -120.0;
               const double norm = std::clamp((db - kSpecFloorDb) / (kSpecCeilDb - kSpecFloorDb), 0.0, 1.0);
               col[b] = (uint8_t)std::lround(norm * 255.0);
            }
            CommitSpecColumn(col);
         }
      }
   };

   Analyzer::Analyzer(double sampleRate, bool captureDiagnostic)
      : mState(new State())
   {
      State& s = *mState;
      s.fs = sampleRate > 0.0 ? sampleRate : 48000.0;
      s.captureDiag = captureDiagnostic;
      for (int ch = 0; ch < 2; ch++)
      {
         KWeighting(s.fs, s.shelf[ch], s.highpass[ch]);
         Lowpass2nd(s.fs, kLowEndCutoffHz, s.lowCorrLp[ch]);
      }
      s.subLen = std::max(1, (int)std::llround(s.fs * 0.1));

      // Kaiser-windowed sinc, cutoff at the original Nyquist, centred between
      // taps so all four phases land between samples (the sample itself is
      // already covered by the sample peak).
      const int total = kOversample * kPhaseTaps;
      const double centre = (double)(total - 1) * 0.5, beta = 8.0;
      for (int p = 0; p < kOversample; p++)
      {
         double gain = 0.0;
         for (int k = 0; k < kPhaseTaps; k++)
         {
            const int n = kOversample * k + p;
            const double x = ((double)n - centre) / (double)kOversample;
            const double sinc = std::abs(x) < 1e-12 ? 1.0 : std::sin(kPi * x) / (kPi * x);
            const double r = ((double)n - centre) / centre;
            const double w = BesselI0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / BesselI0(beta);
            s.taps[p][k] = sinc * w;
            gain += s.taps[p][k];
         }
         for (int k = 0; k < kPhaseTaps; k++)
            s.taps[p][k] /= gain;
      }

      s.window.resize(kFftSize);
      for (int i = 0; i < kFftSize; i++)
      {
         s.window[i] = 0.5 * (1.0 - std::cos(2.0 * kPi * (double)i / (double)kFftSize));
         s.windowPower += s.window[i] * s.window[i];
      }
      s.cosT.resize(kFftSize / 2);
      s.sinT.resize(kFftSize / 2);
      for (int i = 0; i < kFftSize / 2; i++)
      {
         s.cosT[i] = std::cos(-2.0 * kPi * (double)i / (double)kFftSize);
         s.sinT[i] = std::sin(-2.0 * kPi * (double)i / (double)kFftSize);
      }
      s.ring[0].assign(kFftSize, 0.0f);
      s.ring[1].assign(kFftSize, 0.0f);
      s.binPower.assign(kSpecBins, 0.0);
      s.prevLogMag.assign(kSpecBins, 0.0);
      s.framePower.assign(kSpecBins, 0.0);
      s.re.assign(kFftSize, 0.0);
      s.im.assign(kFftSize, 0.0);

      if (s.captureDiag)
      {
         const double nyquist = s.fs * 0.5;
         const double lo = 20.0, hi = std::min(20000.0, nyquist);
         const double df = s.fs / (double)kFftSize;
         s.diagBinRanges.resize(kDiagSpecBins);
         for (int b = 0; b < kDiagSpecBins; b++)
         {
            const double e0 = lo * std::pow(hi / lo, (double)b / (double)kDiagSpecBins);
            const double e1 = lo * std::pow(hi / lo, (double)(b + 1) / (double)kDiagSpecBins);
            int k0 = std::clamp((int)std::floor(e0 / df), 1, kSpecBins - 1);
            int k1 = std::clamp((int)std::ceil(e1 / df), k0, kSpecBins - 1);
            s.diagBinRanges[(size_t)b] = { k0, k1 };
         }
         s.specCols.reserve(256 * kDiagSpecBins);
         s.specPending.assign(kDiagSpecBins, 0);
         s.scopeHist.assign((size_t)kDiagScopeSize * kDiagScopeSize, 0u);
         s.waveBuckets.reserve(kMaxWaveBuckets);
         s.waveBucketFrames = std::max(1LL, (long long)std::llround(s.fs * 0.005)); // ~5 ms initial buckets
      }
   }

   Analyzer::~Analyzer()
   {
      delete mState;
   }

   void Analyzer::Push(const float* left, const float* right, int frames)
   {
      State& s = *mState;
      constexpr double kInvSqrt2 = 0.7071067811865475;
      for (int i = 0; i < frames; i++)
      {
         double x[2] = { (double)left[i], (double)right[i] };
         // A NaN fails every max() and sticks in the K-weighting filters, so
         // it would hide as a quiet peak and null loudness. Count it, then
         // analyse the frame as silence.
         if (!std::isfinite(x[0]) || !std::isfinite(x[1]))
         {
            s.nonFinite++;
            for (double& v : x)
               if (!std::isfinite(v))
                  v = 0.0;
         }
         bool clip = false;
         double low[2] = { 0.0, 0.0 };
         for (int ch = 0; ch < 2; ch++)
         {
            const double v = x[ch];
            const double a = std::abs(v);
            s.sum[ch] += v;
            s.sumSq[ch] += v * v;
            s.subRaw[ch] += v * v;
            s.peak = std::max(s.peak, a);
            clip = clip || a >= 1.0;

            low[ch] = s.lowCorrLp[ch].Run(v);
            s.sumLowSq[ch] += low[ch] * low[ch];

            const double k = s.highpass[ch].Run(s.shelf[ch].Run(v));
            s.subK += k * k;

            s.hist[ch][s.histPos] = v;
            for (int p = 0; p < kOversample; p++)
            {
               double y = 0.0;
               for (int t = 0; t < kPhaseTaps; t++)
                  y += s.taps[p][t] * s.hist[ch][(s.histPos - t + kPhaseTaps) % kPhaseTaps];
               s.truePeak = std::max(s.truePeak, std::abs(y));
            }
            s.ring[ch][(size_t)s.ringPos] = (float)v;
         }
         s.histPos = (s.histPos + 1) % kPhaseTaps;
         s.ringPos = (s.ringPos + 1) & (kFftSize - 1);
         s.sumLR += x[0] * x[1];
         s.sumLowLR += low[0] * low[1];
         if (clip)
            s.clipped++;
         s.frames++;

         if (s.captureDiag)
         {
            // Broadcast goniometer axes: L up-left, R up-right, mono vertical (+1), anti-phase horizontal (-1).
            const double gx = std::clamp((x[1] - x[0]) * kInvSqrt2, -1.0, 1.0);
            const double gy = std::clamp((x[0] + x[1]) * kInvSqrt2, -1.0, 1.0);
            const int px = std::clamp((int)std::lround((gx * 0.5 + 0.5) * (kDiagScopeSize - 1)), 0, kDiagScopeSize - 1);
            const int py = std::clamp((int)std::lround((0.5 - gy * 0.5) * (kDiagScopeSize - 1)), 0, kDiagScopeSize - 1);
            s.scopeHist[(size_t)py * kDiagScopeSize + (size_t)px]++;
            s.PushWaveSample(x[0], x[1], clip);
         }

         if (++s.subCount == s.subLen)
         {
            s.subKs.push_back(s.subK / (double)s.subLen);
            s.subRaws.push_back(std::max(s.subRaw[0], s.subRaw[1]) / (double)s.subLen);
            s.totalK += s.subK;
            s.subK = 0.0;
            s.subRaw[0] = s.subRaw[1] = 0.0;
            s.subCount = 0;
         }

         s.ringFilled++;
         if (++s.sinceHop >= kHop && s.ringFilled >= kFftSize)
         {
            s.sinceHop = 0;
            s.SpectrumFrame();
         }
      }
   }

   Result Analyzer::Finish()
   {
      State& s = *mState;
      Result r;
      r.sampleRate = s.fs;
      r.frames = s.frames;
      r.seconds = (double)s.frames / s.fs;
      r.integratedLufs = kNaN;
      r.correlation = kNaN;
      r.lowEndCorrelation = kNaN;
      r.crestFactorDb = kNaN;
      r.spectralCentroidHz = kNaN;
      r.spectralTiltDbPerOct = kNaN;
      r.spectralFlatness = kNaN;
      r.highFreqAliasingRatioDb = kNaN;
      r.mixBands = { kNaN, kNaN, kNaN, kNaN, kNaN, kNaN };
      r.bpmEstimate = kNaN;
      if (s.frames == 0)
      {
         r.silenceRatio = 1.0;
         r.diagnostics.push_back("silence");
         return r;
      }

      if (s.captureDiag && s.specPendingCount > 0)
      {
         s.specCols.insert(s.specCols.end(), s.specPending.begin(), s.specPending.end());
         s.specPendingCount = 0;
         s.specColsCount++;
      }
      if (s.captureDiag && s.wavePendingFrames > 0)
      {
         s.waveBuckets.push_back(s.wavePending);
         s.wavePendingFrames = 0;
      }

      const double n = (double)s.frames;
      for (int ch = 0; ch < 2; ch++)
      {
         r.rms[ch] = std::sqrt(s.sumSq[ch] / n);
         r.dcOffset[ch] = s.sum[ch] / n;
      }
      r.samplePeak = s.peak;
      r.truePeak = std::max(s.truePeak, s.peak);
      r.clippedFrames = s.clipped;
      r.nonFiniteFrames = s.nonFinite;
      r.clippedPercent = 100.0 * (double)s.clipped / n;
      if (s.sumSq[0] > 1e-18 && s.sumSq[1] > 1e-18)
         r.correlation = std::clamp(s.sumLR / std::sqrt(s.sumSq[0] * s.sumSq[1]), -1.0, 1.0);
      if (s.sumLowSq[0] > 1e-18 && s.sumLowSq[1] > 1e-18)
         r.lowEndCorrelation = std::clamp(s.sumLowLR / std::sqrt(s.sumLowSq[0] * s.sumLowSq[1]), -1.0, 1.0);

      const double maxRms = std::max(r.rms[0], r.rms[1]);
      if (maxRms > 1e-12 && r.samplePeak > 1e-12)
         r.crestFactorDb = 20.0 * std::log10(r.samplePeak / maxRms);

      // A signal shorter than one 100 ms block still gets an answer, from
      // whatever arrived.
      if (s.subKs.empty() && s.subCount > 0)
      {
         s.subKs.push_back(s.subK / (double)s.subCount);
         s.subRaws.push_back(std::max(s.subRaw[0], s.subRaw[1]) / (double)s.subCount);
      }

      // Integrated loudness: 400 ms blocks at 75 % overlap, absolute gate at
      // -70 LUFS, then a relative gate 10 LU under the mean of what is left.
      {
         std::vector<double> blocks;
         if (s.subKs.size() >= 4)
            for (size_t j = 0; j + 4 <= s.subKs.size(); j++)
               blocks.push_back(0.25 * (s.subKs[j] + s.subKs[j + 1] + s.subKs[j + 2] + s.subKs[j + 3]));
         else
         {
            double m = 0.0;
            for (double v : s.subKs)
               m += v;
            blocks.push_back(m / (double)s.subKs.size());
         }
         if (s.captureDiag)
         {
            s.shortTermLufs.clear();
            s.shortTermLufs.reserve(blocks.size());
            for (double z : blocks)
               s.shortTermLufs.push_back(Lufs(z));
         }
         const double absGate = std::pow(10.0, (-70.0 + 0.691) / 10.0);
         double sum = 0.0;
         int count = 0;
         for (double z : blocks)
            if (z > absGate)
            {
               sum += z;
               count++;
            }
         if (count > 0)
         {
            const double relGate = (sum / (double)count) * 0.1;
            double gated = 0.0;
            int gatedCount = 0;
            for (double z : blocks)
               if (z > absGate && z > relGate)
               {
                  gated += z;
                  gatedCount++;
               }
            if (gatedCount > 0)
               r.integratedLufs = Lufs(gated / (double)gatedCount);
         }
      }

      for (size_t sec = 0; sec * 10 < s.subKs.size(); sec++)
      {
         double m = 0.0;
         int c = 0;
         for (size_t j = sec * 10; j < std::min(s.subKs.size(), sec * 10 + 10); j++, c++)
            m += s.subKs[j];
         r.loudnessPerSecond.push_back(Lufs(m / (double)c));
      }

      {
         int silent = 0;
         for (double v : s.subRaws)
            if (v < 1e-6) // -60 dBFS RMS
               silent++;
         r.silenceRatio = (double)silent / (double)s.subRaws.size();
      }

      // Anything shorter than one FFT frame: analyse what is in the ring,
      // zero-padded.
      if (s.specFrames == 0)
         s.SpectrumFrame();

      const double nyquist = s.fs * 0.5;
      const double lo = 20.0, hi = std::min(20000.0, nyquist);
      const double df = s.fs / (double)kFftSize;
      double best = 1e-24; // nothing louder than this: no loudest band
      r.loudestBand = -1;
      for (int b = 0; b < kBands; b++)
      {
         const double e0 = lo * std::pow(hi / lo, (double)b / (double)kBands);
         const double e1 = lo * std::pow(hi / lo, (double)(b + 1) / (double)kBands);
         r.bandHz[b] = std::sqrt(e0 * e1);
         r.bandPower[b] = BandMeanPower(s.binPower, s.specFrames, df, e0, e1);
         if (r.bandPower[b] > best)
         {
            best = r.bandPower[b];
            r.loudestBand = b;
         }
      }

      // Spectral centroid (energy-weighted mean frequency) and spectral flatness
      // (Wiener entropy: geometric mean / arithmetic mean of bin power) over [20 Hz, min(20 kHz, Nyquist)].
      {
         double weightedFreqSum = 0.0;
         double powerSum = 0.0;
         double logPowerSum = 0.0;
         int binCount = 0;
         for (int k = 1; k < kSpecBins; k++)
         {
            const double freq = (double)k * df;
            if (freq < lo || freq > hi)
               continue;
            const double p = s.binPower[(size_t)k] / (double)s.specFrames;
            weightedFreqSum += freq * p;
            powerSum += p;
            logPowerSum += std::log(std::max(p, 1e-24));
            binCount++;
         }
         if (powerSum > 1e-24 && binCount > 0)
         {
            r.spectralCentroidHz = weightedFreqSum / powerSum;
            const double geoMean = std::exp(logPowerSum / (double)binCount);
            const double arithMean = powerSum / (double)binCount;
            r.spectralFlatness = std::clamp(geoMean / arithMean, 0.0, 1.0);
         }
      }

      // Spectral tilt: linear regression slope (dB/octave) across the 32 log-spaced bands
      // within 80 dB of the loudest band (excluding window sidelobes/noise floor).
      // Requires >= 3 active bands so a single pure sine reports null instead of a sidelobe slope.
      {
         const double peakBandPower = r.loudestBand >= 0 ? r.bandPower[r.loudestBand] : 0.0;
         const double tiltFloor = std::max(1e-24, peakBandPower * 1e-8);
         double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
         int valid = 0;
         for (int b = 0; b < kBands; b++)
         {
            if (r.bandPower[b] <= tiltFloor)
               continue;
            const double x = std::log2(r.bandHz[b] / 1000.0);
            const double y = 10.0 * std::log10(r.bandPower[b]);
            sx += x;
            sy += y;
            sxx += x * x;
            sxy += x * y;
            valid++;
         }
         if (valid >= 3)
         {
            const double denom = (double)valid * sxx - sx * sx;
            if (std::abs(denom) > 1e-18)
               r.spectralTiltDbPerOct = ((double)valid * sxy - sx * sy) / denom;
         }
      }

      // High-frequency / aliasing ratio: energy >15 kHz relative to 500 Hz..4 kHz in dB.
      if (nyquist > 15000.0)
      {
         const double hiE = BandMeanPower(s.binPower, s.specFrames, df, 15000.0, nyquist);
         const double midE = BandMeanPower(s.binPower, s.specFrames, df, 500.0, 4000.0);
         if (midE > 1e-24)
            r.highFreqAliasingRatioDb = std::max(-120.0, 10.0 * std::log10(std::max(hiE, 1e-24) / midE));
      }

      // 6 named perceptual bands in dB relative to overall RMS power.
      const double rmsPower = 0.5 * (r.rms[0] * r.rms[0] + r.rms[1] * r.rms[1]);
      if (rmsPower > 1e-24)
      {
         auto bandDb = [&](double f0, double f1) -> double
         {
            if (f0 >= nyquist)
               return kNaN;
            const double p = BandMeanPower(s.binPower, s.specFrames, df, f0, std::min(f1, nyquist));
            return std::max(-120.0, 10.0 * std::log10(std::max(p, 1e-24) / rmsPower));
         };
         r.mixBands.sub = bandDb(20.0, 60.0);
         r.mixBands.low = bandDb(60.0, 250.0);
         r.mixBands.lowMid = bandDb(250.0, 500.0);
         r.mixBands.mid = bandDb(500.0, 2000.0);
         r.mixBands.highMid = bandDb(2000.0, 6000.0);
         r.mixBands.air = bandDb(6000.0, 20000.0);
      }

      // Actionable perceptual diagnostics flags.
      {
         const bool isSilent = !std::isfinite(r.integratedLufs);
         if (r.nonFiniteFrames > 0)
            r.diagnostics.push_back("non_finite");
         if (r.clippedFrames > 0)
            r.diagnostics.push_back("clipping");
         if (std::max(std::abs(r.dcOffset[0]), std::abs(r.dcOffset[1])) > 0.01)
            r.diagnostics.push_back("dc_offset");
         if (isSilent)
         {
            r.diagnostics.push_back("silence");
         }
         else
         {
            const double totalEnergy = s.sumSq[0] + s.sumSq[1];
            const double lowEnergyRatio = totalEnergy > 1e-18 ? (s.sumLowSq[0] + s.sumLowSq[1]) / totalEnergy : 0.0;
            if (std::isfinite(r.lowEndCorrelation) && r.lowEndCorrelation < 0.5 && lowEnergyRatio > 0.05)
               r.diagnostics.push_back("low_end_phase_cancel");
            if (std::isfinite(r.correlation) && r.correlation < 0.0)
               r.diagnostics.push_back("phase_cancel");
            if (std::isfinite(r.crestFactorDb) && r.crestFactorDb < 4.5)
               r.diagnostics.push_back("over_compressed");
            if (std::isfinite(r.mixBands.highMid) && r.mixBands.highMid > -3.0 &&
                std::isfinite(r.mixBands.mid) && (r.mixBands.highMid - r.mixBands.mid) > 4.0)
               r.diagnostics.push_back("harsh_high_mids");
            if (std::isfinite(r.mixBands.lowMid) && r.mixBands.lowMid > -3.0 &&
                std::isfinite(r.mixBands.mid) && (r.mixBands.lowMid - r.mixBands.mid) > 4.0)
               r.diagnostics.push_back("muddy_low_mids");
            if (std::isfinite(r.highFreqAliasingRatioDb) && r.highFreqAliasingRatioDb > -10.0)
               r.diagnostics.push_back("excess_high_freq_energy");
            if (std::isfinite(Db(r.truePeak)) && Db(r.truePeak) > 0.0 && r.clippedFrames == 0)
               r.diagnostics.push_back("intersample_overs");
         }
      }

      // Onsets: peaks of the spectral flux that stand clear of their
      // neighbourhood. The floor is relative to the biggest jump in the
      // signal, so a steady tone or noise bed reports its start and nothing
      // after it.
      {
         const std::vector<float>& f = s.flux;
         const int count = (int)f.size();
         float peak = 0.0f;
         for (float v : f)
            peak = std::max(peak, v);
         const float floor = std::max(1e-4f, 0.1f * peak);
         const double frameRate = s.fs / (double)kHop;
         const int reach = std::max(1, (int)std::lround(0.06 * frameRate)); // +-60 ms: local maximum
         const int span = std::max(2, (int)std::lround(0.2 * frameRate));   // +-200 ms: local mean
         int last = -1000000;
         s.onsetTimesSec.clear();
         for (int t = 0; t < count; t++)
         {
            if (f[t] < floor)
               continue;
            bool isPeak = true;
            for (int u = std::max(0, t - reach); u <= std::min(count - 1, t + reach); u++)
               if (f[u] > f[t] || (f[u] == f[t] && u < t))
                  isPeak = false;
            if (!isPeak)
               continue;
            double mean = 0.0;
            int c = 0;
            for (int u = std::max(0, t - span); u <= std::min(count - 1, t + span); u++, c++)
               mean += f[u];
            mean /= (double)c;
            if ((double)f[t] < 1.5 * mean || t - last <= reach)
               continue;
            r.onsetCount++;
            if (s.captureDiag)
               s.onsetTimesSec.push_back(std::clamp((double)(t * kHop + kFftSize / 2) / s.fs, 0.0, r.seconds));
            last = t;
         }

         // Tempo: the lag at which the flux best repeats itself, searched
         // over 50..220 BPM with a mild preference for the middle of the
         // range (a 120 BPM pattern repeats just as well at 60 and 240).
         if (r.onsetCount >= 4 && count > 8)
         {
            double mean = 0.0;
            for (float v : f)
               mean += v;
            mean /= (double)count;
            auto ac = [&](int lag)
            {
               double a = 0.0;
               for (int t = 0; t + lag < count; t++)
                  a += ((double)f[t] - mean) * ((double)f[t + lag] - mean);
               return a / (double)std::max(1, count - lag);
            };
            const double ac0 = ac(0);
            const int lagMin = std::max(1, (int)std::floor(frameRate * 60.0 / 220.0));
            const int lagMax = std::min(count / 2, (int)std::ceil(frameRate * 60.0 / 50.0));
            double bestScore = 0.0;
            int bestLag = 0;
            std::vector<double> acs((size_t)std::max(0, lagMax + 2), 0.0);
            for (int lag = std::max(1, lagMin - 1); lag <= lagMax + 1 && lag < count; lag++)
               acs[(size_t)lag] = ac(lag);
            for (int lag = lagMin; lag <= lagMax; lag++)
            {
               const double a = acs[(size_t)lag];
               if (a <= acs[(size_t)lag - 1] || a < acs[(size_t)lag + 1])
                  continue; // not a local maximum
               const double bpm = 60.0 * frameRate / (double)lag;
               const double octaves = std::log2(bpm / 120.0);
               const double score = a * std::exp(-0.5 * octaves * octaves / (0.9 * 0.9));
               if (score > bestScore)
               {
                  bestScore = score;
                  bestLag = lag;
               }
            }
            if (bestLag > 0 && ac0 > 0.0)
            {
               // Parabola through the peak and its neighbours: the flux is
               // sampled every ~21 ms, far coarser than a tempo needs.
               const double y0 = acs[(size_t)bestLag - 1], y1 = acs[(size_t)bestLag], y2 = acs[(size_t)bestLag + 1];
               const double denom = y0 - 2.0 * y1 + y2;
               const double shift = std::abs(denom) > 1e-18 ? std::clamp(0.5 * (y0 - y2) / denom, -0.5, 0.5) : 0.0;
               r.bpmConfidence = std::clamp(y1 / ac0, 0.0, 1.0);
               if (r.bpmConfidence >= 0.1)
                  r.bpmEstimate = 60.0 * frameRate / ((double)bestLag + shift);
            }
         }
      }
      return r;
   }

   bool Analyzer::RenderDiagnosticRgba(const Result& r, int& outWidth, int& outHeight,
                                       std::vector<uint8_t>& outRgba) const
   {
      const State& s = *mState;
      if (!s.captureDiag)
         return false;

      constexpr int W = kDiagWidth;
      constexpr int H = kDiagHeight;

      const Rgb kBg = { 12, 14, 20 };
      const Rgb kPanel = { 17, 21, 30 };
      const Rgb kBorder = { 42, 50, 68 };
      const Rgb kGrid = { 56, 68, 92 };
      const Rgb kText = { 226, 232, 244 };
      const Rgb kMuted = { 134, 148, 174 };
      const Rgb kGreen = { 46, 213, 115 };
      const Rgb kAmber = { 255, 165, 2 };
      const Rgb kRed = { 255, 71, 87 };
      const Rgb kCyan = { 62, 212, 214 };
      const Rgb kWaveFill = { 42, 92, 146 };
      const Rgb kWaveEdge = { 98, 180, 242 };

      Canvas cv(W, H, kBg);

      // -----------------------------------------------------------------
      // Header bar (y: 0..32)
      // -----------------------------------------------------------------
      cv.FillRect(0, 0, W, 32, { 16, 20, 28 });
      cv.HLine(0, W - 1, 32, kBorder);

      char hdr[192];
      std::snprintf(hdr, sizeof(hdr), "LUFS %s  TP %s  CREST %sDB  CENT %sHZ  TILT %sDB/O  FLAT %s",
                    FmtDbOrDash(r.integratedLufs).c_str(),
                    FmtDbOrDash(Db(r.truePeak)).c_str(),
                    FmtDbOrDash(r.crestFactorDb).c_str(),
                    FmtDbOrDash(r.spectralCentroidHz, "%.0f").c_str(),
                    FmtDbOrDash(r.spectralTiltDbPerOct).c_str(),
                    FmtDbOrDash(r.spectralFlatness, "%.2f").c_str());
      cv.Text(16, 12, hdr, kText, 1);

      // Right-aligned status badge
      {
         const bool clean = r.diagnostics.empty();
         const bool critical = std::find(r.diagnostics.begin(), r.diagnostics.end(), "clipping") != r.diagnostics.end() ||
                               std::find(r.diagnostics.begin(), r.diagnostics.end(), "low_end_phase_cancel") != r.diagnostics.end() ||
                               std::find(r.diagnostics.begin(), r.diagnostics.end(), "phase_cancel") != r.diagnostics.end() ||
                               std::find(r.diagnostics.begin(), r.diagnostics.end(), "non_finite") != r.diagnostics.end();
         const Rgb badgeCol = clean ? kGreen : (critical ? kRed : kAmber);
         char badgeTxt[48];
         if (clean)
            std::snprintf(badgeTxt, sizeof(badgeTxt), "CLEAN");
         else
            std::snprintf(badgeTxt, sizeof(badgeTxt), "%zu FLAG%s", r.diagnostics.size(), r.diagnostics.size() == 1 ? "" : "S");
         const int bw = Canvas::TextWidth(badgeTxt, 1) + 16;
         cv.FillRect(W - 16 - bw, 7, bw, 18, badgeCol, 0.20);
         cv.StrokeRect(W - 16 - bw, 7, bw, 18, badgeCol);
         cv.Text(W - 16 - bw + 8, 12, badgeTxt, badgeCol, 1);
      }

      // -----------------------------------------------------------------
      // Top Panel: Time x Log-Frequency Spectrogram
      // -----------------------------------------------------------------
      {
         const int fx = 16, fy = 40, fw = 992, fh = 310;
         cv.FillRect(fx, fy, fw, fh, kPanel);
         cv.StrokeRect(fx, fy, fw, fh, kBorder);
         cv.Text(fx + 10, fy + 6, "SPECTROGRAM  (20 HZ - 20 KHZ, LOG)", kMuted, 1);

         const int px = 58, py = 60, pw = 898, ph = 266;
         cv.FillRect(px, py, pw, ph, InfernoColor(0.0));

         const double nyquist = s.fs * 0.5;
         const double lo = 20.0, hi = std::min(20000.0, nyquist);
         const double logRatio = std::log(hi / lo);

         if (s.specColsCount > 0)
         {
            for (int x = 0; x < pw; x++)
            {
               const int c0 = (int)((long long)x * s.specColsCount / pw);
               const int c1 = std::max(c0 + 1, (int)((long long)(x + 1) * s.specColsCount / pw));
               for (int y = 0; y < ph; y++)
               {
                  // Top row = highest frequency bin
                  const int bin = std::clamp((int)((long long)(ph - 1 - y) * kDiagSpecBins / ph), 0, kDiagSpecBins - 1);
                  uint8_t v = 0;
                  for (int c = c0; c < c1 && c < s.specColsCount; c++)
                     v = std::max(v, s.specCols[(size_t)c * kDiagSpecBins + (size_t)bin]);
                  cv.Put(px + x, py + y, InfernoColor((double)v / 255.0));
               }
            }
         }

         // Horizontal log-frequency grid lines & labels
         const double gridFreqs[] = { 20.0, 50.0, 100.0, 250.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 };
         for (double fq : gridFreqs)
         {
            if (fq < lo || fq > hi)
               continue;
            const double norm = std::log(fq / lo) / logRatio;
            const int gy = py + ph - 1 - (int)std::lround(norm * (ph - 1));
            const bool major = (fq == 100.0 || fq == 1000.0 || fq == 10000.0);
            cv.HLine(px, px + pw - 1, gy, major ? Rgb{ 180, 198, 224 } : Rgb{ 120, 136, 164 }, major ? 0.35 : 0.16, true);
            cv.TextRight(px - 6, gy - 3, FmtFreq(fq), major ? kText : kMuted, 1);
         }

         // Subtle onset ticks along top edge of spectrogram
         if (r.seconds > 0.0)
         {
            for (double t : s.onsetTimesSec)
            {
               const int ox = px + std::clamp((int)std::lround((t / r.seconds) * (pw - 1)), 0, pw - 1);
               cv.VLine(ox, py, py + 6, kAmber, 0.85);
            }
         }

         // Vertical time grid lines & bottom labels
         const int ticks = 6;
         for (int i = 0; i <= ticks; i++)
         {
            const double frac = (double)i / (double)ticks;
            const int tx = px + (int)std::lround(frac * (pw - 1));
            if (i > 0 && i < ticks)
               cv.VLine(tx, py, py + ph - 1, { 120, 136, 164 }, 0.14, true);
            cv.VLine(tx, py + ph, py + ph + 3, kMuted, 0.7);
            const std::string lbl = FmtTime(r.seconds * frac);
            const int lx = i == 0 ? tx : (i == ticks ? tx - Canvas::TextWidth(lbl, 1) : tx - Canvas::TextWidth(lbl, 1) / 2);
            cv.Text(lx, py + ph + 6, lbl, kMuted, 1);
         }
         cv.StrokeRect(px, py, pw, ph, kBorder);

         // Colorbar legend (-80 to 0 dBFS)
         const int cx = 966, cy = py, cw = 12, ch = ph;
         for (int y = 0; y < ch; y++)
         {
            const double norm = 1.0 - (double)y / (double)std::max(1, ch - 1);
            cv.FillRect(cx, cy + y, cw, 1, InfernoColor(norm));
         }
         cv.StrokeRect(cx, cy, cw, ch, kBorder);
         for (int db = 0; db >= -80; db -= 20)
         {
            const double norm = ((double)db - kSpecFloorDb) / (kSpecCeilDb - kSpecFloorDb);
            const int ly = cy + ch - 1 - (int)std::lround(norm * (ch - 1));
            char b[16];
            std::snprintf(b, sizeof(b), "%d", db);
            cv.Text(cx + cw + 5, std::clamp(ly - 3, cy, cy + ch - 7), b, kMuted, 1);
         }
      }

      // -----------------------------------------------------------------
      // Bottom-Left Panel: Stereo Phase Vectorscope & Correlation Bars
      // -----------------------------------------------------------------
      {
         const int fx = 16, fy = 362, fw = 328, fh = 262;
         cv.FillRect(fx, fy, fw, fh, kPanel);
         cv.StrokeRect(fx, fy, fw, fh, kBorder);
         cv.Text(fx + 10, fy + 7, "PHASE VECTORSCOPE", kMuted, 1);
         cv.TextRight(fx + fw - 10, fy + 7, "0 DBFS", kMuted, 1);

         const int ss = 176;
         const int sx = fx + (fw - ss) / 2;
         const int sy = fy + 24;
         const int scx = sx + ss / 2;
         const int scy = sy + ss / 2;
         const int rad = ss / 2 - 4;
         cv.FillRect(sx, sy, ss, ss, { 10, 13, 19 });

         // Guides: circle, diamond, M (+1), S (-1), L/R diagonals
         cv.Circle(scx, scy, rad, kGrid, 0.45);
         cv.Circle(scx, scy, rad / 2, kGrid, 0.25);
         cv.Line(scx, scy - rad, scx + rad, scy, kGrid, 0.35);
         cv.Line(scx + rad, scy, scx, scy + rad, kGrid, 0.35);
         cv.Line(scx, scy + rad, scx - rad, scy, kGrid, 0.35);
         cv.Line(scx - rad, scy, scx, scy - rad, kGrid, 0.35);
         cv.VLine(scx, sy + 2, sy + ss - 3, kGreen, 0.30, true);
         cv.HLine(sx + 2, sx + ss - 3, scy, kRed, 0.30, true);
         const int diag = (int)std::lround(rad * 0.70710678);
         cv.Line(scx - diag, scy - diag, scx + diag, scy + diag, kGrid, 0.35);
         cv.Line(scx + diag, scy - diag, scx - diag, scy + diag, kGrid, 0.35);

         // Density plot (max-pool from 256x256 to keep 1px lines crisp)
         uint32_t maxCount = 0;
         for (uint32_t v : s.scopeHist)
            maxCount = std::max(maxCount, v);
         if (maxCount > 0)
         {
            const double denom = std::log1p((double)maxCount);
            for (int y = 0; y < ss; y++)
            {
               const int gy0 = (int)((long long)y * kDiagScopeSize / ss);
               const int gy1 = std::max(gy0 + 1, (int)((long long)(y + 1) * kDiagScopeSize / ss));
               for (int x = 0; x < ss; x++)
               {
                  const int gx0 = (int)((long long)x * kDiagScopeSize / ss);
                  const int gx1 = std::max(gx0 + 1, (int)((long long)(x + 1) * kDiagScopeSize / ss));
                  uint32_t c = 0;
                  for (int gy = gy0; gy < gy1 && gy < kDiagScopeSize; gy++)
                     for (int gx = gx0; gx < gx1 && gx < kDiagScopeSize; gx++)
                        c = std::max(c, s.scopeHist[(size_t)gy * kDiagScopeSize + (size_t)gx]);
                  if (c == 0)
                     continue;
                  const double t = std::pow(std::log1p((double)c) / denom, 0.65);
                  const Rgb glow = t < 0.7
                                      ? LerpRgb({ 22, 130, 146 }, kCyan, t / 0.7)
                                      : LerpRgb(kCyan, { 236, 255, 252 }, (t - 0.7) / 0.3);
                  cv.Blend(sx + x, sy + y, glow, 0.25 + 0.75 * t);
               }
            }
         }
         cv.StrokeRect(sx, sy, ss, ss, kBorder);
         cv.Text(sx + 6, sy + 5, "L", kMuted, 1);
         cv.TextRight(sx + ss - 6, sy + 5, "R", kMuted, 1);
         cv.Text(scx - 3, sy + 5, "+", kGreen, 1);
         cv.TextRight(sx + ss - 5, scy - 9, "-", kRed, 1);
         cv.Text(sx + 5, scy - 9, "-", kRed, 1);

         // Correlation bars: ALL & LOW (<200 Hz)
         auto drawCorrBar = [&](int by, const char* label, double corr, bool warnLow)
         {
            const int bx = fx + 46;
            const int bw = 216;
            const int bh = 12;
            cv.Text(fx + 12, by + 2, label, kMuted, 1);
            // Gradient bar background (-1 red -> 0 amber -> +1 green)
            for (int i = 0; i < bw; i++)
            {
               const double f = (double)i / (double)(bw - 1);
               const Rgb g = f < 0.5 ? LerpRgb(kRed, kAmber, f * 2.0) : LerpRgb(kAmber, kGreen, (f - 0.5) * 2.0);
               cv.FillRect(bx + i, by, 1, bh, g, 0.22);
            }
            cv.StrokeRect(bx, by, bw, bh, kBorder);
            cv.VLine(bx + bw / 2, by, by + bh - 1, kMuted, 0.6);

            if (std::isfinite(corr))
            {
               const double f = std::clamp((corr + 1.0) * 0.5, 0.0, 1.0);
               const int mx = bx + (int)std::lround(f * (bw - 1));
               const int center = bx + bw / 2;
               const Rgb fillCol = corr < 0.0 ? kRed : (warnLow && corr < 0.5 ? kAmber : kGreen);
               const int x0 = std::min(mx, center), x1 = std::max(mx, center);
               cv.FillRect(x0, by + 2, std::max(1, x1 - x0 + 1), bh - 4, fillCol, 0.85);
               cv.VLine(mx, by - 1, by + bh, kText, 1.0);
            }
            char val[16];
            if (std::isfinite(corr))
               std::snprintf(val, sizeof(val), "%+.2f", corr);
            else
               std::snprintf(val, sizeof(val), "  --");
            const Rgb txtCol = !std::isfinite(corr) ? kMuted
                               : corr < 0.0 ? kRed
                               : (warnLow && corr < 0.5 ? kAmber : kGreen);
            cv.Text(bx + bw + 8, by + 2, val, txtCol, 1);
         };

         drawCorrBar(fy + 210, "ALL", r.correlation, false);
         drawCorrBar(fy + 232, "LOW", r.lowEndCorrelation, true);
         cv.Text(fx + 46, fy + 249, "-1", kMuted, 1);
         cv.Text(fx + 46 + 106, fy + 249, "0", kMuted, 1);
         cv.Text(fx + 46 + 205, fy + 249, "+1", kMuted, 1);
      }

      // -----------------------------------------------------------------
      // Bottom-Right Panel: Waveform Envelope + Short-Term LUFS + Onsets
      // -----------------------------------------------------------------
      {
         const int fx = 358, fy = 362, fw = 650, fh = 262;
         cv.FillRect(fx, fy, fw, fh, kPanel);
         cv.StrokeRect(fx, fy, fw, fh, kBorder);
         cv.Text(fx + 10, fy + 7, "WAVEFORM / SHORT-TERM LUFS / ONSETS", kMuted, 1);

         char meta[96];
         if (std::isfinite(r.bpmEstimate))
            std::snprintf(meta, sizeof(meta), "ONSETS %d  BPM %.0f (%.0f%%)", r.onsetCount, r.bpmEstimate, r.bpmConfidence * 100.0);
         else
            std::snprintf(meta, sizeof(meta), "ONSETS %d  BPM --", r.onsetCount);
         cv.TextRight(fx + fw - 10, fy + 7, meta, kText, 1);

         const int wx = fx + 14, wy = fy + 26, ww = 594, wh = 196;
         cv.FillRect(wx, wy, ww, wh, { 10, 13, 19 });

         const int midY = wy + wh / 2;
         cv.HLine(wx, wx + ww - 1, midY, kGrid, 0.55);
         cv.HLine(wx, wx + ww - 1, wy + wh / 4, kGrid, 0.25, true);
         cv.HLine(wx, wx + ww - 1, wy + (wh * 3) / 4, kGrid, 0.25, true);

         // Waveform envelope bars
         const int nBuckets = (int)s.waveBuckets.size();
         if (nBuckets > 0)
         {
            for (int x = 0; x < ww; x++)
            {
               const int b0 = (int)((long long)x * nBuckets / ww);
               const int b1 = std::max(b0 + 1, (int)((long long)(x + 1) * nBuckets / ww));
               float mn = 1.0f, mx = -1.0f;
               bool clip = false;
               for (int b = b0; b < b1 && b < nBuckets; b++)
               {
                  mn = std::min(mn, s.waveBuckets[(size_t)b].minV);
                  mx = std::max(mx, s.waveBuckets[(size_t)b].maxV);
                  clip = clip || s.waveBuckets[(size_t)b].clipped;
               }
               mn = std::clamp(mn, -1.0f, 1.0f);
               mx = std::clamp(mx, -1.0f, 1.0f);
               const int yTop = wy + (int)std::lround((1.0 - (double)mx) * 0.5 * (wh - 1));
               const int yBot = wy + (int)std::lround((1.0 - (double)mn) * 0.5 * (wh - 1));
               const Rgb fill = clip ? kRed : kWaveFill;
               const Rgb edge = clip ? kRed : kWaveEdge;
               cv.VLine(wx + x, yTop, yBot, fill, clip ? 0.90 : 0.72);
               cv.Put(wx + x, yTop, edge);
               cv.Put(wx + x, yBot, edge);
            }
         }

         // Onset markers (amber vertical lines + top tick)
         if (r.seconds > 0.0)
         {
            for (double t : s.onsetTimesSec)
            {
               const int ox = wx + std::clamp((int)std::lround((t / r.seconds) * (ww - 1)), 0, ww - 1);
               cv.VLine(ox, wy, wy + wh - 1, kAmber, 0.35);
               cv.FillRect(ox - 1, wy, 3, 5, kAmber, 0.95);
            }
         }

         // Short-term LUFS curve (-60..0 LUFS mapped across plot height)
         const double lufsMin = -60.0, lufsMax = 0.0;
         if (s.shortTermLufs.size() >= 2)
         {
            int prevX = -1, prevY = -1;
            const size_t nL = s.shortTermLufs.size();
            for (size_t i = 0; i < nL; i++)
            {
               const double val = s.shortTermLufs[i];
               if (!std::isfinite(val))
               {
                  prevX = prevY = -1;
                  continue;
               }
               const double frac = (double)i / (double)(nL - 1);
               const double norm = std::clamp((val - lufsMin) / (lufsMax - lufsMin), 0.0, 1.0);
               const int lx = wx + (int)std::lround(frac * (ww - 1));
               const int ly = wy + wh - 1 - (int)std::lround(norm * (wh - 1));
               if (prevX >= 0)
                  cv.Line(prevX, prevY, lx, ly, kGreen, 0.95, 2);
               prevX = lx;
               prevY = ly;
            }
         }

         cv.StrokeRect(wx, wy, ww, wh, kBorder);

         // Right-axis LUFS labels
         const double lufsTicks[] = { 0.0, -14.0, -36.0, -60.0 };
         for (double lt : lufsTicks)
         {
            const double norm = (lt - lufsMin) / (lufsMax - lufsMin);
            const int ly = wy + wh - 1 - (int)std::lround(norm * (wh - 1));
            char b[16];
            std::snprintf(b, sizeof(b), "%.0f", lt);
            cv.Text(wx + ww + 5, std::clamp(ly - 3, wy, wy + wh - 7), b, kGreen, 1, 0.85);
         }

         // Time labels
         for (int i = 0; i <= 4; i++)
         {
            const double frac = (double)i / 4.0;
            const int tx = wx + (int)std::lround(frac * (ww - 1));
            const std::string lbl = FmtTime(r.seconds * frac);
            const int lx = i == 0 ? tx : (i == 4 ? tx - Canvas::TextWidth(lbl, 1) : tx - Canvas::TextWidth(lbl, 1) / 2);
            cv.Text(lx, wy + wh + 5, lbl, kMuted, 1);
         }

         // Footer: active diagnostics or 6-band mix summary
         if (!r.diagnostics.empty())
         {
            std::string flags = "FLAGS: ";
            for (size_t i = 0; i < r.diagnostics.size(); i++)
            {
               if (i > 0)
                  flags += "  ";
               flags += r.diagnostics[i];
            }
            if (flags.size() > 100)
               flags = flags.substr(0, 97) + "...";
            cv.Text(wx, fy + 244, flags, kAmber, 1);
         }
         else
         {
            char bands[160];
            std::snprintf(bands, sizeof(bands), "MIX(DB REL RMS)  SUB %s  LOW %s  LM %s  MID %s  HM %s  AIR %s",
                          FmtDbOrDash(r.mixBands.sub).c_str(),
                          FmtDbOrDash(r.mixBands.low).c_str(),
                          FmtDbOrDash(r.mixBands.lowMid).c_str(),
                          FmtDbOrDash(r.mixBands.mid).c_str(),
                          FmtDbOrDash(r.mixBands.highMid).c_str(),
                          FmtDbOrDash(r.mixBands.air).c_str());
            cv.Text(wx, fy + 244, bands, kMuted, 1);
         }
      }

      outWidth = W;
      outHeight = H;
      outRgba = std::move(cv.rgba);
      return true;
   }

   bool Analyzer::WriteDiagnosticPng(const std::string& path, const Result& r, std::string& error) const
   {
      int w = 0, h = 0;
      std::vector<uint8_t> rgba;
      if (!RenderDiagnosticRgba(r, w, h, rgba))
      {
         error = "diagnostic capture was not enabled for this analyzer";
         return false;
      }
      std::vector<uint8_t> png;
      const int ok = stbi_write_png_to_func(
         [](void* ctx, void* data, int size)
         {
            auto* bytes = static_cast<std::vector<uint8_t>*>(ctx);
            bytes->insert(bytes->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
         },
         &png, w, h, 4, rgba.data(), w * 4);
      if (!ok || png.empty())
      {
         error = "failed to encode diagnostic PNG for " + path;
         return false;
      }
      png = ContactSheet::TagSrgb(Provenance::StampPng(png.data(), png.size()));
      FILE* f = AppPaths::OpenFile(path, "wb");
      if (f == nullptr)
      {
         error = "could not create " + path;
         return false;
      }
      const bool wrote = std::fwrite(png.data(), 1, png.size(), f) == png.size();
      std::fclose(f);
      if (!wrote)
      {
         error = "short write on " + path;
         return false;
      }
      return true;
   }

   double Db(double linear)
   {
      return linear > 1e-12 ? 20.0 * std::log10(linear) : kNaN;
   }

   std::string ToJson(const Result& r, bool full)
   {
      std::string s = "{";
      s += "\"sample_rate\":" + Num(r.sampleRate, "%.0f");
      s += ",\"frames\":" + std::to_string(r.frames);
      s += ",\"seconds\":" + Num(r.seconds, "%.3f");
      s += ",\"integrated_lufs\":" + Num(r.integratedLufs);
      s += ",\"true_peak_dbtp\":" + Num(Db(r.truePeak));
      s += ",\"sample_peak_dbfs\":" + Num(Db(r.samplePeak));
      s += ",\"sample_peak\":" + Num(r.samplePeak, "%.6f");
      s += ",\"rms_dbfs\":[" + Num(Db(r.rms[0])) + "," + Num(Db(r.rms[1])) + "]";
      s += ",\"dc_offset\":[" + Num(r.dcOffset[0], "%.6f") + "," + Num(r.dcOffset[1], "%.6f") + "]";
      s += ",\"clipped_frames\":" + std::to_string(r.clippedFrames);
      s += ",\"clipped_percent\":" + Num(r.clippedPercent, "%.4f");
      s += ",\"non_finite_frames\":" + std::to_string(r.nonFiniteFrames);
      s += ",\"silence_ratio\":" + Num(r.silenceRatio, "%.4f");
      s += ",\"stereo_correlation\":" + Num(r.correlation, "%.3f");
      s += ",\"low_end_correlation\":" + Num(r.lowEndCorrelation, "%.3f");
      s += ",\"crest_factor_db\":" + Num(r.crestFactorDb);
      s += ",\"spectral_centroid_hz\":" + Num(r.spectralCentroidHz, "%.1f");
      s += ",\"spectral_tilt_db_per_oct\":" + Num(r.spectralTiltDbPerOct);
      s += ",\"spectral_flatness\":" + Num(r.spectralFlatness, "%.4f");
      s += ",\"high_freq_aliasing_ratio_db\":" + Num(r.highFreqAliasingRatioDb);
      s += ",\"mix_bands_db\":{\"sub\":" + Num(r.mixBands.sub) +
           ",\"low\":" + Num(r.mixBands.low) +
           ",\"low_mid\":" + Num(r.mixBands.lowMid) +
           ",\"mid\":" + Num(r.mixBands.mid) +
           ",\"high_mid\":" + Num(r.mixBands.highMid) +
           ",\"air\":" + Num(r.mixBands.air) + "}";
      s += ",\"diagnostics\":[";
      for (size_t i = 0; i < r.diagnostics.size(); i++)
         s += (i ? ",\"" : "\"") + r.diagnostics[i] + "\"";
      s += "]";
      s += ",\"onset_count_estimate\":" + std::to_string(r.onsetCount);
      s += ",\"bpm_estimate\":" + Num(r.bpmEstimate, "%.1f");
      s += ",\"bpm_confidence\":" + Num(r.bpmConfidence, "%.2f");
      s += ",\"loudest_band_hz\":" + Num(r.loudestBand >= 0 ? r.bandHz[r.loudestBand] : kNaN, "%.0f");
      if (full)
      {
         s += ",\"spectrum\":{\"band_hz\":[";
         for (int b = 0; b < kBands; b++)
            s += (b ? "," : "") + Num(r.bandHz[b], "%.1f");
         s += "],\"mean_db\":[";
         for (int b = 0; b < kBands; b++)
            s += (b ? "," : "") + Num(r.bandPower[b] > 1e-24 ? 10.0 * std::log10(r.bandPower[b]) : kNaN);
         s += "]}";
         s += ",\"loudness_per_second\":[";
         for (size_t i = 0; i < r.loudnessPerSecond.size(); i++)
            s += (i ? "," : "") + Num(r.loudnessPerSecond[i]);
         s += "]";
      }
      s += "}";
      return s;
   }

   bool SelfTest(std::string& report)
   {
      bool allOk = true;
      auto check = [&](const char* name, bool ok, double got)
      {
         char line[160];
         std::snprintf(line, sizeof(line), "[%s] %s (%.3f)\n", ok ? "pass" : "FAIL", name, got);
         report += line;
         allOk = allOk && ok;
      };
      auto hasDiag = [](const Result& r, const char* flag)
      {
         return std::find(r.diagnostics.begin(), r.diagnostics.end(), flag) != r.diagnostics.end();
      };
      auto run = [](double fs, const std::vector<float>& l, const std::vector<float>& r)
      {
         Analyzer a(fs);
         // Odd block size on purpose: nothing may depend on the caller's blocks.
         for (size_t pos = 0; pos < l.size(); pos += 509)
            a.Push(l.data() + pos, r.data() + pos, (int)std::min<size_t>(509, l.size() - pos));
         return a.Finish();
      };

      for (double fs : { 48000.0, 44100.0 })
      {
         // 1 kHz at -20 dBFS peak on both channels: -23 dB RMS per channel,
         // +3 dB for two channels, K-weighting is ~0 dB at 1 kHz.
         std::vector<float> x((size_t)(fs * 5.0));
         for (size_t i = 0; i < x.size(); i++)
            x[i] = 0.1f * (float)std::sin(2.0 * kPi * 1000.0 * (double)i / fs);
         const Result r = run(fs, x, x);
         check("sine: -20 LUFS", std::abs(r.integratedLufs + 20.0) < 0.1, r.integratedLufs);
         check("sine: true peak -20 dBTP", std::abs(Db(r.truePeak) + 20.0) < 0.1, Db(r.truePeak));
         check("sine: rms -23 dBFS", std::abs(Db(r.rms[0]) + 23.01) < 0.05, Db(r.rms[0]));
         const int loud = std::max(0, r.loudestBand);
         check("sine: 1 kHz is the loudest band", r.loudestBand >= 0 && r.bandHz[loud] > 890.0 && r.bandHz[loud] < 1120.0,
               r.bandHz[loud]);
         check("sine: band reads -23 dB", std::abs(10.0 * std::log10(r.bandPower[loud]) + 23.01) < 0.5,
               10.0 * std::log10(r.bandPower[loud]));
         check("sine: correlation 1", r.correlation > 0.999, r.correlation);
         check("sine: no clipping", r.clippedFrames == 0, (double)r.clippedFrames);
         check("sine: no silence", r.silenceRatio == 0.0, r.silenceRatio);
         check("sine: no dc", std::abs(r.dcOffset[0]) < 1e-4, r.dcOffset[0]);
         check("sine: five seconds of loudness", r.loudnessPerSecond.size() == 5 &&
                                                    std::abs(r.loudnessPerSecond[2] + 20.0) < 0.1,
               (double)r.loudnessPerSecond.size());
         check("sine: at most its own start as an onset", r.onsetCount <= 1, (double)r.onsetCount);
         // Perceptual metrics on pure 1 kHz sine
         check("sine: crest factor ~3.01 dB", std::abs(r.crestFactorDb - 3.01) < 0.15, r.crestFactorDb);
         check("sine: centroid ~1 kHz", std::abs(r.spectralCentroidHz - 1000.0) < 30.0, r.spectralCentroidHz);
         check("sine: low spectral flatness", r.spectralFlatness < 0.05, r.spectralFlatness);
         check("sine: mix band mid ~0 dB rel RMS", std::abs(r.mixBands.mid) < 1.0, r.mixBands.mid);
         check("sine: low HF aliasing ratio", r.highFreqAliasingRatioDb < -60.0, r.highFreqAliasingRatioDb);
         check("sine: tilt is null for pure tone", !std::isfinite(r.spectralTiltDbPerOct), 0.0);
         check("sine: no false low_end_phase_cancel", !hasDiag(r, "low_end_phase_cancel"), 0.0);
         check("sine: flags over_compressed (<4.5 dB crest)", hasDiag(r, "over_compressed"), r.crestFactorDb);
      }

      {
         // Inverted-polarity 80 Hz sine: triggers lowEndCorrelation < -0.9 and low_end_phase_cancel.
         const double fs = 48000.0;
         std::vector<float> l((size_t)(fs * 2.0)), rr(l.size());
         for (size_t i = 0; i < l.size(); i++)
         {
            const float v = 0.5f * (float)std::sin(2.0 * kPi * 80.0 * (double)i / fs);
            l[i] = v;
            rr[i] = -v;
         }
         const Result r = run(fs, l, rr);
         check("inv80: lowEndCorrelation < -0.9", r.lowEndCorrelation < -0.9, r.lowEndCorrelation);
         check("inv80: flags low_end_phase_cancel", hasDiag(r, "low_end_phase_cancel"), r.lowEndCorrelation);
         check("inv80: centroid ~80 Hz", std::abs(r.spectralCentroidHz - 80.0) < 25.0, r.spectralCentroidHz);
         check("inv80: mix band low ~0 dB rel RMS", std::abs(r.mixBands.low) < 1.0, r.mixBands.low);
      }

      {
         // White noise: high flatness, ~+3 dB/oct log-band tilt, excess HF energy.
         const double fs = 48000.0;
         std::vector<float> l((size_t)(fs * 4.0)), rr(l.size());
         unsigned seed = 98765u;
         for (size_t i = 0; i < l.size(); i++)
         {
            seed = seed * 1664525u + 1013904223u;
            const float n = ((float)((seed >> 8) & 0xffff) / 32768.0f - 1.0f) * 0.35f;
            l[i] = n;
            rr[i] = n;
         }
         const Result r = run(fs, l, rr);
         check("noise: high spectral flatness", r.spectralFlatness > 0.7, r.spectralFlatness);
         check("noise: tilt ~+3 dB/oct", std::abs(r.spectralTiltDbPerOct - 3.0) < 0.8, r.spectralTiltDbPerOct);
         check("noise: excess HF energy ratio > -10 dB", r.highFreqAliasingRatioDb > -10.0, r.highFreqAliasingRatioDb);
         check("noise: flags excess_high_freq_energy", hasDiag(r, "excess_high_freq_energy"), r.highFreqAliasingRatioDb);
         check("noise: crest factor ~4.77 dB (uniform)", std::abs(r.crestFactorDb - 4.77) < 0.3, r.crestFactorDb);
      }

      {
         // fs/4 at 45 degrees: every sample sits at 0.707 of the real peak.
         const double fs = 48000.0;
         std::vector<float> x((size_t)fs);
         for (size_t i = 0; i < x.size(); i++)
            x[i] = (float)std::sin(kPi * 0.5 * (double)i + kPi * 0.25);
         const Result r = run(fs, x, x);
         check("inter-sample peak: sample peak -3 dBFS", std::abs(Db(r.samplePeak) + 3.01) < 0.05, Db(r.samplePeak));
         check("inter-sample peak: true peak ~0 dBTP", std::abs(Db(r.truePeak)) < 0.3, Db(r.truePeak));
      }

      {
         // A NaN burst in a quiet sine: counted, and the rest still measured.
         const double fs = 48000.0;
         std::vector<float> x((size_t)(fs * 3.0));
         for (size_t i = 0; i < x.size(); i++)
            x[i] = (float)(0.1 * std::sin(2.0 * kPi * 440.0 * (double)i / fs));
         for (size_t i = 1000; i < 1100; i++)
            x[i] = std::numeric_limits<float>::quiet_NaN();
         x[1100] = std::numeric_limits<float>::infinity();
         const Result r = run(fs, x, x);
         check("nan: non-finite frames counted", r.nonFiniteFrames == 101, (double)r.nonFiniteFrames);
         check("nan: sample peak is the sine's", std::abs(r.samplePeak - 0.1) < 1e-3, r.samplePeak);
         check("nan: loudness still measured", std::isfinite(r.integratedLufs) && r.loudnessPerSecond.size() == 3 &&
                                                   std::isfinite(r.loudnessPerSecond[2]),
               r.integratedLufs);
         check("nan: flags non_finite", hasDiag(r, "non_finite"), (double)r.nonFiniteFrames);
         check("sine: no non-finite frames", run(fs, std::vector<float>(1000, 0.5f), std::vector<float>(1000, 0.5f)).nonFiniteFrames == 0, 0.0);
      }

      {
         // Silence, then a clipped, offset, out-of-phase second half.
         const double fs = 48000.0;
         std::vector<float> l((size_t)(fs * 2.0), 0.0f), rr(l.size(), 0.0f);
         for (size_t i = l.size() / 2; i < l.size(); i++)
         {
            const double v = 1.5 * std::sin(2.0 * kPi * 220.0 * (double)i / fs);
            l[i] = (float)v + 0.05f;
            rr[i] = (float)-v + 0.05f;
         }
         const Result r = run(fs, l, rr);
         check("clip: over full scale is counted", r.clippedPercent > 20.0 && r.clippedPercent < 30.0, r.clippedPercent);
         check("clip: sample peak ~+3.8 dBFS", r.samplePeak > 1.5, r.samplePeak);
         check("clip: half silent", std::abs(r.silenceRatio - 0.5) < 0.06, r.silenceRatio);
         check("clip: correlation < -0.99", r.correlation < -0.99, r.correlation);
         check("clip: flags clipping", hasDiag(r, "clipping"), (double)r.clippedFrames);
         check("clip: flags dc_offset", hasDiag(r, "dc_offset"), r.dcOffset[0]);
         check("clip: flags phase_cancel", hasDiag(r, "phase_cancel"), r.correlation);
      }

      {
         const double fs = 48000.0;
         std::vector<float> x((size_t)(fs * 1.0), 0.0f);
         const Result r = run(fs, x, x);
         check("silence: no loudness", !std::isfinite(r.integratedLufs), 0.0);
         check("silence: ratio 1", r.silenceRatio == 1.0, r.silenceRatio);
         check("silence: no loudest band", r.loudestBand < 0, (double)r.loudestBand);
         check("silence: flags silence", hasDiag(r, "silence"), 0.0);
         check("silence: json says null", ToJson(r, true).find("\"integrated_lufs\":null") != std::string::npos, 0.0);
      }

      {
         // 120 BPM: a 10 ms noise burst every half second for ten seconds.
         const double fs = 48000.0;
         std::vector<float> x((size_t)(fs * 10.0), 0.0f);
         unsigned seed = 12345u;
         for (int beat = 0; beat < 20; beat++)
            for (int i = 0; i < 480; i++)
            {
               seed = seed * 1664525u + 1013904223u;
               const float noise = (float)((seed >> 8) & 0xffff) / 32768.0f - 1.0f;
               x[(size_t)(beat * 24000 + 2400 + i)] = 0.5f * noise * (1.0f - (float)i / 480.0f);
            }
         Analyzer a(fs, true);
         for (size_t pos = 0; pos < x.size(); pos += 509)
            a.Push(x.data() + pos, x.data() + pos, (int)std::min<size_t>(509, x.size() - pos));
         const Result r = a.Finish();
         check("clicks: twenty onsets", r.onsetCount >= 19 && r.onsetCount <= 21, (double)r.onsetCount);
         check("clicks: 120 bpm", std::abs(r.bpmEstimate - 120.0) < 2.0, r.bpmEstimate);

         int w = 0, h = 0;
         std::vector<uint8_t> rgba;
         const bool rendered = a.RenderDiagnosticRgba(r, w, h, rgba);
         int brightPixels = 0;
         for (size_t i = 0; i + 3 < rgba.size(); i += 4)
            if ((int)rgba[i] + (int)rgba[i + 1] + (int)rgba[i + 2] > 180)
               brightPixels++;
         check("diag: rendered 1024x640 RGBA with content",
               rendered && w == kDiagWidth && h == kDiagHeight && rgba.size() == (size_t)w * h * 4 && brightPixels > 5000,
               (double)brightPixels);
      }
      return allOk;
   }
}
