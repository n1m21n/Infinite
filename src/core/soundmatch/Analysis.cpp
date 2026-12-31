// Audio files, the loss and the probes of SoundMatch.h.
#include "SoundMatch.h"

#include "platform/AppPaths.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <cstdlib>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace SoundMatch
{
namespace
{
   constexpr double kPi = 3.14159265358979323846;
   using Cpx = std::complex<double>;

   double Db(double power) { return 10.0 * std::log10(power + 1e-20); }

   // Iterative radix-2, size a power of two. Twiddles built once per size.
   class Fft
   {
   public:
      explicit Fft(size_t n) : mN(n), mTw(n / 2)
      {
         for (size_t i = 0; i < n / 2; i++)
         {
            const double a = -2.0 * kPi * (double)i / (double)n;
            mTw[i] = Cpx(std::cos(a), std::sin(a));
         }
      }
      void Run(std::vector<Cpx>& x, bool inverse = false) const
      {
         const size_t n = mN;
         for (size_t i = 1, j = 0; i < n; i++)
         {
            size_t bit = n >> 1;
            for (; j & bit; bit >>= 1)
               j ^= bit;
            j ^= bit;
            if (i < j)
               std::swap(x[i], x[j]);
         }
         for (size_t len = 2; len <= n; len <<= 1)
         {
            const size_t half = len >> 1, stride = n / len;
            for (size_t i = 0; i < n; i += len)
               for (size_t k = 0; k < half; k++)
               {
                  const Cpx w = inverse ? std::conj(mTw[k * stride]) : mTw[k * stride];
                  const Cpx b = x[i + k + half];
                  const Cpx v(b.real() * w.real() - b.imag() * w.imag(), b.real() * w.imag() + b.imag() * w.real());
                  x[i + k + half] = x[i + k] - v;
                  x[i + k] += v;
               }
         }
         if (inverse)
            for (Cpx& c : x)
               c /= (double)n;
      }

   private:
      size_t mN;
      std::vector<Cpx> mTw;
   };

   // The loss runs thousands of times a search, so its FFT is single precision
   // with split arrays, and takes two real frames at once.
   class PairFft
   {
   public:
      explicit PairFft(int n) : mN(n), mRev(n), mCos(n), mSin(n)
      {
         int bits = 0;
         while ((1 << bits) < n)
            bits++;
         for (int i = 0; i < n; i++)
         {
            int r = 0;
            for (int b = 0; b < bits; b++)
               r |= ((i >> b) & 1) << (bits - 1 - b);
            mRev[i] = r;
         }
         // Twiddles of the stage with `half` butterflies start at index half.
         for (int half = 1; half < n; half <<= 1)
            for (int k = 0; k < half; k++)
            {
               mCos[half + k] = (float)std::cos(-kPi * k / half);
               mSin[half + k] = (float)std::sin(-kPi * k / half);
            }
      }
      // Power spectra (bins 1..n/2) of two windowed real frames.
      void Power(const float* a, const float* b, const float* win, float* re, float* im, float* pa, float* pb) const
      {
         for (int i = 0; i < mN; i++)
         {
            re[mRev[i]] = a[i] * win[i];
            im[mRev[i]] = b[i] * win[i];
         }
         for (int half = 1; half < mN; half <<= 1)
            for (int i = 0; i < mN; i += 2 * half)
               for (int k = 0; k < half; k++)
               {
                  const float c = mCos[half + k], s = mSin[half + k];
                  const float br = re[i + k + half] * c - im[i + k + half] * s;
                  const float bi = re[i + k + half] * s + im[i + k + half] * c;
                  re[i + k + half] = re[i + k] - br;
                  im[i + k + half] = im[i + k] - bi;
                  re[i + k] += br;
                  im[i + k] += bi;
               }
         for (int k = 1; k <= mN / 2; k++)
         {
            const float xr = re[k], xi = im[k], yr = re[mN - k], yi = im[mN - k];
            pa[k - 1] = 0.25f * ((xr + yr) * (xr + yr) + (xi - yi) * (xi - yi));
            pb[k - 1] = 0.25f * ((xi + yi) * (xi + yi) + (xr - yr) * (xr - yr));
         }
      }

   private:
      int mN;
      std::vector<int> mRev;
      std::vector<float> mCos, mSin;
   };

   std::vector<double> Hann(int n)
   {
      std::vector<double> w(n);
      for (int i = 0; i < n; i++)
         w[i] = 0.5 - 0.5 * std::cos(2.0 * kPi * i / n);
      return w;
   }

   std::vector<float> FloatHann(int n)
   {
      const std::vector<double> w = Hann(n);
      return std::vector<float>(w.begin(), w.end());
   }

   std::vector<float> Mid(const Clip& c)
   {
      std::vector<float> m(c.l.size());
      for (size_t i = 0; i < m.size(); i++)
         m[i] = 0.5f * (c.l[i] + c.r[i]);
      return m;
   }

   double Power(const float* x, int n)
   {
      double s = 0.0;
      for (int i = 0; i < n; i++)
         s += (double)x[i] * x[i];
      return n > 0 ? s / n : 0.0;
   }

   // ------------------------------------------------------------- the loss
   constexpr float kFloorDb = -70.0f, kAudibleDb = -60.0f;

   struct Spectrogram
   {
      std::vector<float> db;      // frames * bins
      std::vector<float> average; // bins, long-term
   };

   // 0 dB = a full-scale sine.
   Spectrogram Stft(const std::vector<float>& x, int size, const std::vector<float>& win, const PairFft& fft)
   {
      const int hop = size / 2, bins = size / 2;
      const int frames = std::max(0, ((int)x.size() - size) / hop + 1);
      Spectrogram s;
      s.db.resize((size_t)frames * bins);
      std::vector<double> power(bins, 0.0);
      std::vector<float> re(size), im(size), pa(bins), pb(bins);
      const float scale = 16.0f / ((float)size * size);
      for (int f = 0; f < frames; f += 2)
      {
         const int g = std::min(f + 1, frames - 1);
         fft.Power(x.data() + (size_t)f * hop, x.data() + (size_t)g * hop, win.data(), re.data(), im.data(), pa.data(), pb.data());
         for (int j = f; j <= g; j++)
         {
            const float* p = j == f ? pa.data() : pb.data();
            float* db = s.db.data() + (size_t)j * bins;
            for (int k = 0; k < bins; k++)
            {
               const float v = p[k] * scale;
               power[k] += v;
               db[k] = std::max(kFloorDb, 10.0f * std::log10(v + 1e-20f));
            }
         }
      }
      s.average.resize(bins);
      for (int k = 0; k < bins; k++)
         s.average[k] = std::max(kFloorDb, (float)Db(power[k] / std::max(1, frames)));
      return s;
   }

   double MeanDbGap(const std::vector<float>& a, const std::vector<float>& b)
   {
      double sum = 0.0;
      long long count = 0;
      for (size_t i = 0; i < a.size() && i < b.size(); i++)
         if (a[i] > kAudibleDb || b[i] > kAudibleDb)
         {
            sum += std::fabs((double)a[i] - b[i]);
            count++;
         }
      return count > 0 ? sum / (double)count : 0.0;
   }

   // Level per 10 ms frame, in dB.
   std::vector<double> Envelope(const std::vector<float>& x, int hop)
   {
      std::vector<double> e(x.size() / std::max(1, hop));
      for (size_t i = 0; i < e.size(); i++)
         e[i] = Db(Power(x.data() + i * hop, hop));
      return e;
   }

   // Gain (wet over dry) in dB per 10 ms frame, only where the dry sound is
   // playing and not just ringing on from something louder.
   struct Series
   {
      std::vector<double> t, v;
   };

   Series GainSeries(const std::vector<double>& dryDb, const std::vector<double>& wetDb, double hopSeconds)
   {
      Series s;
      for (size_t i = 0; i < dryDb.size() && i < wetDb.size(); i++)
      {
         if (dryDb[i] < -45.0)
            continue;
         double recent = dryDb[i];
         for (size_t j = i > 30 ? i - 30 : 0; j < i; j++)
            recent = std::max(recent, dryDb[j]);
         if (dryDb[i] < recent - 12.0)
            continue;
         s.t.push_back(((double)i + 0.5) * hopSeconds);
         s.v.push_back(std::clamp(wetDb[i] - dryDb[i], -40.0, 40.0));
      }
      return s;
   }

   // Least-squares c + a cos + b sin at one rate, over the frames that exist.
   struct Sine
   {
      double a = 0.0, b = 0.0, explained = 0.0, amplitude = 0.0;
   };

   Sine FitSine(const Series& s, double hz)
   {
      const size_t n = s.v.size();
      double sc = 0, ss = 0, scc = 0, sss = 0, scs = 0, sv = 0, svc = 0, svs = 0, svv = 0;
      // cos and sin of 2*pi*hz*t, rotated frame to frame where t is evenly spaced.
      for (size_t i = 0; i < n; i++)
      {
         const double w = 2.0 * kPi * hz * s.t[i], c = std::cos(w), d = std::sin(w), v = s.v[i];
         sc += c; ss += d; scc += c * c; sss += d * d; scs += c * d;
         sv += v; svc += v * c; svs += v * d; svv += v * v;
      }
      Sine out;
      if (n < 8)
         return out;
      const double inv = 1.0 / (double)n;
      const double cc = scc - sc * sc * inv, dd = sss - ss * ss * inv, cd = scs - sc * ss * inv;
      const double vc = svc - sv * sc * inv, vd = svs - sv * ss * inv, vv = svv - sv * sv * inv;
      const double det = cc * dd - cd * cd;
      if (det < 1e-9 || vv < 1e-9)
         return out;
      out.a = (vc * dd - vd * cd) / det;
      out.b = (vd * cc - vc * cd) / det;
      out.explained = std::clamp((out.a * vc + out.b * vd) / vv, 0.0, 1.0);
      out.amplitude = std::sqrt(out.a * out.a + out.b * out.b);
      return out;
   }

   std::vector<double> MovementSpectrum(const Series& s)
   {
      std::vector<double> v;
      for (double hz = 0.5; hz <= 12.0001; hz += 0.25)
         v.push_back(FitSine(s, hz).amplitude);
      return v;
   }
}

// ------------------------------------------------------------------- files
bool ReadWav(const std::string& path, Clip& out, std::string& error)
{
   std::ifstream f(AppPaths::FsPath(path), std::ios::binary);
   if (!f)
   {
      error = "cannot open " + path;
      return false;
   }
   const std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
   auto u16 = [&](size_t at) { uint16_t v; std::memcpy(&v, data.data() + at, 2); return v; };
   auto u32 = [&](size_t at) { uint32_t v; std::memcpy(&v, data.data() + at, 4); return v; };
   if (data.size() < 44 || data.compare(0, 4, "RIFF") != 0 || data.compare(8, 4, "WAVE") != 0)
   {
      error = path + " is not a WAV file";
      return false;
   }
   uint16_t format = 0, channels = 0, bits = 0;
   uint32_t rate = 0;
   size_t at = 12;
   while (at + 8 <= data.size())
   {
      const std::string id = data.substr(at, 4);
      const size_t size = u32(at + 4);
      const size_t body = at + 8;
      if (id == "fmt " && size >= 16 && body + 16 <= data.size())
      {
         format = u16(body);
         channels = u16(body + 2);
         rate = u32(body + 4);
         bits = u16(body + 14);
         if (format == 0xFFFE && size >= 40 && body + 26 <= data.size())
            format = u16(body + 24);
      }
      else if (id == "data")
      {
         const size_t bytes = std::min(size, data.size() - body);
         const int width = bits / 8;
         if (channels < 1 || rate == 0 || !((format == 1 && (width == 2 || width == 3 || width == 4)) ||
                                            (format == 3 && width == 4)))
         {
            error = path + ": only PCM 16/24/32 and float WAV are read";
            return false;
         }
         const size_t frames = bytes / ((size_t)width * channels);
         out.sampleRate = rate;
         out.l.resize(frames);
         out.r.resize(frames);
         for (size_t i = 0; i < frames; i++)
            for (int c = 0; c < 2; c++)
            {
               const size_t p = body + (i * channels + std::min(c, channels - 1)) * width;
               float v = 0.0f;
               if (format == 3)
                  std::memcpy(&v, data.data() + p, 4);
               else
               {
                  int32_t s = 0;
                  std::memcpy(reinterpret_cast<char*>(&s) + (4 - width), data.data() + p, width);
                  v = (float)(s / 2147483648.0);
               }
               (c == 0 ? out.l : out.r)[i] = std::isfinite(v) ? v : 0.0f;
            }
         return true;
      }
      at = body + size + (size & 1);
   }
   error = path + " has no sound data";
   return false;
}

bool WriteWav(const std::string& path, const Clip& clip, std::string& error)
{
   std::ofstream f(AppPaths::FsPath(path), std::ios::binary | std::ios::trunc);
   auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
   auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
   const uint32_t bytes = (uint32_t)clip.Frames() * 8u;
   f.write("RIFF", 4);
   u32(36 + bytes);
   f.write("WAVEfmt ", 8);
   u32(16);
   u16(3);
   u16(2);
   u32((uint32_t)std::llround(clip.sampleRate));
   u32((uint32_t)std::llround(clip.sampleRate) * 8u);
   u16(8);
   u16(32);
   f.write("data", 4);
   u32(bytes);
   for (int i = 0; i < clip.Frames(); i++)
   {
      f.write(reinterpret_cast<const char*>(&clip.l[i]), 4);
      f.write(reinterpret_cast<const char*>(&clip.r[i]), 4);
   }
   if (!f)
   {
      error = "cannot write " + path;
      return false;
   }
   return true;
}

Clip Resample(const Clip& in, double sampleRate)
{
   if (std::fabs(in.sampleRate - sampleRate) < 0.5 || in.Frames() == 0 || sampleRate <= 0.0)
      return in;
   const double step = in.sampleRate / sampleRate;
   const double cutoff = std::min(1.0, 1.0 / step);
   const int frames = (int)((double)in.Frames() / step);
   Clip out;
   out.sampleRate = sampleRate;
   out.l.assign(frames, 0.0f);
   out.r.assign(frames, 0.0f);
   const int reach = (int)std::ceil(16.0 / cutoff);
   for (int i = 0; i < frames; i++)
   {
      const double at = i * step;
      const int centre = (int)at;
      double l = 0.0, r = 0.0;
      for (int k = std::max(0, centre - reach); k <= std::min(in.Frames() - 1, centre + reach); k++)
      {
         const double x = (k - at) * cutoff;
         if (std::fabs(x) >= 16.0)
            continue;
         const double sinc = std::fabs(x) < 1e-9 ? 1.0 : std::sin(kPi * x) / (kPi * x);
         const double w = sinc * cutoff * (0.5 + 0.5 * std::cos(kPi * x / 16.0));
         l += w * in.l[k];
         r += w * in.r[k];
      }
      out.l[i] = (float)l;
      out.r[i] = (float)r;
   }
   return out;
}

// -------------------------------------------------------------------- loss
struct Target::Impl
{
   static constexpr int kSizes[2] = { 512, 2048 };

   Clip dry, wet;
   std::vector<float> win[2] = { FloatHann(kSizes[0]), FloatHann(kSizes[1]) };
   PairFft fft[2] = { PairFft(kSizes[0]), PairFft(kSizes[1]) };
   Spectrogram spec[2][2]; // [channel][size]
   int channels = 1;
   int hop = 480;
   std::vector<double> dryEnv, movement;
};

constexpr int Target::Impl::kSizes[2];

Target::Target(const Clip& dry, const Clip& wet) : mImpl(new Impl)
{
   Impl& m = *mImpl;
   m.dry = dry;
   m.wet = wet;
   m.channels = dry.Mono() && wet.Mono() ? 1 : 2;
   for (int c = 0; c < m.channels; c++)
      for (int s = 0; s < 2; s++)
         m.spec[c][s] = Stft(c == 0 ? wet.l : wet.r, Impl::kSizes[s], m.win[s], m.fft[s]);
   m.hop = std::max(1, (int)std::lround(dry.sampleRate * 0.01));
   m.dryEnv = Envelope(Mid(dry), m.hop);
   m.movement = MovementSpectrum(GainSeries(m.dryEnv, Envelope(Mid(wet), m.hop), m.hop / dry.sampleRate));
}

Target::~Target() = default;
const Clip& Target::Dry() const { return mImpl->dry; }
const Clip& Target::Wet() const { return mImpl->wet; }

Errors Target::Compare(const Clip& candidate) const
{
   const Impl& m = *mImpl;
   Errors e;
   for (int c = 0; c < m.channels; c++)
      for (int s = 0; s < 2; s++)
      {
         const Spectrogram got = Stft(c == 0 ? candidate.l : candidate.r, Impl::kSizes[s], m.win[s], m.fft[s]);
         e.stft += MeanDbGap(got.db, m.spec[c][s].db) / (2.0 * m.channels);
         if (s == 1)
            e.spectrum += MeanDbGap(got.average, m.spec[c][s].average) / m.channels;
      }
   const std::vector<double> mv = MovementSpectrum(
      GainSeries(m.dryEnv, Envelope(Mid(candidate), m.hop), m.hop / m.dry.sampleRate));
   for (size_t i = 0; i < mv.size(); i++)
      e.movement += std::fabs(mv[i] - m.movement[i]) / (double)mv.size();
   e.total = e.stft + 0.45 * e.spectrum + 0.35 * e.movement;
   return e;
}

double ResidualDb(const Clip& wet, const Clip& candidate)
{
   double err = 0.0, ref = 1e-20;
   for (int i = 0; i < wet.Frames() && i < candidate.Frames(); i++)
   {
      const double a = (double)wet.l[i] - candidate.l[i], b = (double)wet.r[i] - candidate.r[i];
      err += a * a + b * b;
      ref += (double)wet.l[i] * wet.l[i] + (double)wet.r[i] * wet.r[i];
   }
   return Db(err / ref);
}

// ------------------------------------------------------------------ probes
namespace
{
   struct Welch
   {
      static constexpr int kSize = 4096;
      std::vector<double> xx, yy;
      std::vector<Cpx> xy;
   };

   Welch Cross(const std::vector<float>& x, const std::vector<float>& y)
   {
      const int n = Welch::kSize, hop = n / 4;
      const std::vector<double> win = Hann(n);
      const Fft fft(n);
      Welch w;
      w.xx.assign(n / 2, 0.0);
      w.yy.assign(n / 2, 0.0);
      w.xy.assign(n / 2, Cpx());
      std::vector<Cpx> a(n), b(n);
      for (size_t at = 0; at + n <= x.size(); at += hop)
      {
         for (int i = 0; i < n; i++)
         {
            a[i] = x[at + i] * win[i];
            b[i] = y[at + i] * win[i];
         }
         fft.Run(a);
         fft.Run(b);
         for (int k = 0; k < n / 2; k++)
         {
            w.xx[k] += std::norm(a[k]);
            w.yy[k] += std::norm(b[k]);
            w.xy[k] += std::conj(a[k]) * b[k];
         }
      }
      return w;
   }

   // Wet-over-dry level in sixth-octave steps from 40 Hz, where the dry sound
   // has anything to measure.
   void TransferCurve(const Welch& w, double sr, std::vector<double>& hz, std::vector<double>& db)
   {
      double loudest = 0.0;
      for (double v : w.xx)
         loudest = std::max(loudest, v);
      for (double f = 40.0; f < std::min(18000.0, sr * 0.45); f *= std::pow(2.0, 1.0 / 6.0))
      {
         const int lo = std::max(1, (int)std::floor(f * std::pow(2.0, -1.0 / 12.0) / sr * Welch::kSize));
         const int hi = std::min((int)w.xx.size() - 1, std::max(lo, (int)std::ceil(f * std::pow(2.0, 1.0 / 12.0) / sr * Welch::kSize)));
         double x = 0.0, y = 0.0;
         for (int k = lo; k <= hi; k++)
         {
            x += w.xx[k];
            y += w.yy[k];
         }
         if (x / (hi - lo + 1) < loudest * 1e-6)
            continue;
         hz.push_back(f);
         db.push_back(Db(y / x));
      }
   }

   void MeasureSpectrum(const Clip& dry, const Clip& wet, Probes& p)
   {
      const Welch w = Cross(Mid(dry), Mid(wet));
      const double sr = dry.sampleRate;
      for (int b = 0; b < 10; b++)
      {
         p.bandHz[b] = 31.25 * std::pow(2.0, b);
         const int lo = std::max(1, (int)(p.bandHz[b] / std::sqrt(2.0) / sr * Welch::kSize));
         const int hi = std::min(Welch::kSize / 2 - 1, (int)(p.bandHz[b] * std::sqrt(2.0) / sr * Welch::kSize));
         double x = 0.0, y = 0.0, total = 0.0;
         for (int k = lo; k <= hi; k++)
         {
            x += w.xx[k];
            y += w.yy[k];
         }
         for (double v : w.xx)
            total += v;
         p.bandValid[b] = hi > lo && x > total * 1e-6;
         p.bandDb[b] = p.bandValid[b] ? Db(y / x) : 0.0;
      }

      double num = 0.0, den = 0.0;
      for (int k = (int)(200.0 / sr * Welch::kSize); k < (int)(4000.0 / sr * Welch::kSize); k++)
      {
         const double c = std::norm(w.xy[k]) / (w.xx[k] * w.yy[k] + 1e-20);
         num += c * w.xx[k];
         den += w.xx[k];
      }
      p.coherence = den > 0.0 ? num / den : 1.0;

      std::vector<double> hz, db;
      TransferCurve(w, sr, hz, db);
      const int n = (int)db.size();
      if (n < 12)
         return;

      // The passband level: the upper quarter of the curve.
      std::vector<double> sorted = db;
      std::sort(sorted.begin(), sorted.end());
      const double pass = sorted[(size_t)(n * 3) / 4];
      auto smooth = [&](int i) { return (db[std::max(0, i - 1)] + db[i] + db[std::min(n - 1, i + 1)]) / 3.0; };
      if (smooth(n - 1) < pass - 4.0)
      {
         int i = n - 1;
         while (i > 0 && smooth(i) < pass - 3.0)
            i--;
         p.highCutHz = hz[i];
      }
      if (smooth(0) < pass - 4.0)
      {
         int i = 0;
         while (i < n - 1 && smooth(i) < pass - 3.0)
            i++;
         p.lowCutHz = hz[i];
      }

      // Bumps and dips against the trend an octave either side.
      for (int i = 2; i < n - 2; i++)
      {
         std::vector<double> near(db.begin() + std::max(0, i - 7), db.begin() + std::min(n, i + 8));
         std::sort(near.begin(), near.end());
         const double rel = db[i] - near[near.size() / 2];
         const bool top = rel > 3.0 && db[i] >= db[i - 1] && db[i] >= db[i + 1] && db[i] >= db[i - 2] && db[i] >= db[i + 2];
         const bool dip = rel < -3.0 && db[i] <= db[i - 1] && db[i] <= db[i + 1] && db[i] <= db[i - 2] && db[i] <= db[i + 2];
         if (top || dip)
            p.resonances.push_back({ hz[i], rel });
      }
      std::sort(p.resonances.begin(), p.resonances.end(),
                [](const Peak& a, const Peak& b) { return std::fabs(a.db) > std::fabs(b.db); });
      if (p.resonances.size() > 4)
         p.resonances.resize(4);
   }

   void MeasureDynamics(const Clip& dry, const Clip& wet, Probes& p)
   {
      const std::vector<float> d = Mid(dry), w = Mid(wet);
      const int size = std::max(64, (int)(dry.sampleRate * 0.02));
      struct Frame { double dryDb, gainDb, tiltDb; };
      std::vector<Frame> frames;
      std::vector<double> recent;
      for (size_t at = 0; at + size <= d.size(); at += size)
      {
         const double dp = Power(d.data() + at, size), wp = Power(w.data() + at, size);
         const double dd = Db(dp);
         double top = dd;
         for (size_t j = recent.size() > 15 ? recent.size() - 15 : 0; j < recent.size(); j++)
            top = std::max(top, recent[j]);
         recent.push_back(dd);
         if (dd < -55.0 || dd < top - 6.0)
            continue;
         // High end against the whole, by first difference: extra harmonics raise it.
         double dh = 0.0, wh = 0.0;
         for (size_t i = at + 1; i < at + size; i++)
         {
            dh += (double)(d[i] - d[i - 1]) * (d[i] - d[i - 1]);
            wh += (double)(w[i] - w[i - 1]) * (w[i] - w[i - 1]);
         }
         frames.push_back({ dd, Db(wp) - dd, (Db(wh / size) - Db(wp)) - (Db(dh / size) - dd) });
      }
      if (frames.size() < 12)
         return;
      std::sort(frames.begin(), frames.end(), [](const Frame& a, const Frame& b) { return a.dryDb < b.dryDb; });
      const size_t q = frames.size() / 4;
      double quiet = 0, loud = 0, quietGain = 0, loudGain = 0, quietTilt = 0, loudTilt = 0;
      for (size_t i = 0; i < q; i++)
      {
         const Frame& a = frames[i];
         const Frame& b = frames[frames.size() - 1 - i];
         quiet += a.dryDb / q;
         loud += b.dryDb / q;
         quietGain += a.gainDb / q;
         loudGain += b.gainDb / q;
         quietTilt += a.tiltDb / q;
         loudTilt += b.tiltDb / q;
      }
      p.compressionKnown = loud - quiet > 8.0;
      if (p.compressionKnown)
      {
         p.compressionDb = quietGain - loudGain;
         p.harmonicShiftDb = loudTilt - quietTilt;
      }
   }

   std::vector<float> OnePoleBand(const std::vector<float>& x, double sr, double hz, bool high)
   {
      const double a = std::exp(-2.0 * kPi * hz / sr);
      std::vector<float> out(x.size());
      double z = 0.0, z2 = 0.0;
      for (size_t i = 0; i < x.size(); i++)
      {
         z = x[i] + (z - x[i]) * a;
         z2 = z + (z2 - z) * a;
         out[i] = (float)(high ? x[i] - z2 : z2);
      }
      return out;
   }

   void MeasureMovement(const Clip& dry, const Clip& wet, Probes& p)
   {
      const std::vector<float> d = Mid(dry), w = Mid(wet);
      const double sr = dry.sampleRate;
      const int hop = std::max(1, (int)std::lround(sr * 0.01));
      const struct { const char* name; double hz; bool high; } bands[3] = { { "all", 0, false }, { "low", 400, false }, { "high", 2000, true } };
      for (const auto& band : bands)
      {
         const std::vector<float> bd = band.hz > 0 ? OnePoleBand(d, sr, band.hz, band.high) : d;
         const std::vector<float> bw = band.hz > 0 ? OnePoleBand(w, sr, band.hz, band.high) : w;
         const Series s = GainSeries(Envelope(bd, hop), Envelope(bw, hop), hop / sr);
         if (s.v.size() < 100)
            continue;
         Sine best;
         double bestHz = 0.0;
         for (double hz = 0.3; hz <= 14.0; hz += 0.02)
         {
            const Sine f = FitSine(s, hz);
            if (f.explained > best.explained)
            {
               best = f;
               bestHz = hz;
            }
         }
         // Whole band first; a split band must be clearly steadier to replace it.
         if (best.explained > 0.2 && 2.0 * best.amplitude > 1.0 && best.explained > p.modExplained + 0.1)
         {
            p.modRateHz = bestHz;
            p.modDepthDb = 2.0 * best.amplitude;
            p.modExplained = best.explained;
            p.modWhere = band.name;
            // As a phase in turns for gain = 1 - depth * (0.5 + 0.5 sin(2 pi (rate t + phase))).
            double turns = std::atan2(-best.a, -best.b) / (2.0 * kPi);
            p.modPhase = turns - std::floor(turns);
         }
      }
   }

   // The impulse response by regularised deconvolution: what a unit click
   // would have come out as, if the effect were linear and still.
   std::vector<float> Impulse(const std::vector<float>& x, const std::vector<float>& y)
   {
      size_t n = 1;
      while (n < x.size() + 4096)
         n <<= 1;
      const Fft fft(n);
      std::vector<Cpx> a(n), b(n);
      for (size_t i = 0; i < x.size(); i++)
      {
         a[i] = x[i];
         b[i] = y[i];
      }
      fft.Run(a);
      fft.Run(b);
      double mean = 0.0;
      for (const Cpx& c : a)
         mean += std::norm(c) / n;
      for (size_t i = 0; i < n; i++)
         a[i] = b[i] * std::conj(a[i]) / (std::norm(a[i]) + 1e-3 * mean + 1e-20);
      fft.Run(a, true);
      std::vector<float> h(n);
      for (size_t i = 0; i < n; i++)
         h[i] = (float)a[i].real();
      return h;
   }

   void MeasureTime(const Clip& dry, const Clip& wet, Probes& p)
   {
      const double sr = dry.sampleRate;
      const std::vector<float> h = Impulse(Mid(dry), Mid(wet));
      const int length = std::min((int)h.size() / 2, (int)(1.5 * sr));
      const int win = std::max(8, (int)(sr * 0.0007));
      // Energy in a short window around each sample.
      std::vector<double> e(length, 0.0);
      double run = 0.0;
      for (int i = 0; i < length; i++)
      {
         run += (double)h[i] * h[i];
         if (i >= win)
            run -= (double)h[i - win] * h[i - win];
         e[std::max(0, i - win / 2)] = std::sqrt(std::max(0.0, run));
      }
      const int directEnd = std::min(length, (int)(0.03 * sr));
      int directAt = 0;
      for (int i = 0; i < directEnd; i++)
         if (std::fabs(h[i]) > std::fabs(h[directAt]))
            directAt = i;
      const double direct = e[directAt] + 1e-12;
      if (directAt > (int)(0.002 * sr))
         p.latencyMs = 1000.0 * directAt / sr;

      std::vector<double> sorted(e.begin() + directEnd, e.end());
      std::sort(sorted.begin(), sorted.end());
      const double floor = sorted.empty() ? 0.0 : sorted[sorted.size() / 2];
      const int apart = (int)(0.008 * sr);
      std::vector<Echo> found;
      for (int i = directEnd; i < length - apart; i++)
      {
         if (e[i] < std::max(0.08 * direct, 6.0 * floor))
            continue;
         bool top = true;
         for (int j = std::max(0, i - apart); j < i + apart && top; j++)
            top = e[j] <= e[i];
         if (!top)
            continue;
         int at = i;
         for (int j = std::max(0, i - win); j < std::min(length, i + win); j++)
            if (std::fabs(h[j]) > std::fabs(h[at]))
               at = j;
         const double sign = (h[at] >= 0) == (h[directAt] >= 0) ? 1.0 : -1.0;
         found.push_back({ 1000.0 * (at - directAt) / sr, sign * e[i] / direct });
         i += apart;
      }
      std::sort(found.begin(), found.end(), [](const Echo& a, const Echo& b) { return std::fabs(a.level) > std::fabs(b.level); });
      if (found.size() > 4)
         found.resize(4);
      std::sort(found.begin(), found.end(), [](const Echo& a, const Echo& b) { return a.ms < b.ms; });
      p.echoes = found;

      // Energy of the tail, 30 ms on, away from the echoes, and how fast it falls.
      double tail = 0.0, head = 0.0;
      int filled = 0, looked = 0;
      for (int i = 0; i < length; i++)
      {
         const double v = (double)h[i] * h[i];
         bool echo = false;
         for (const Echo& x : p.echoes)
            echo = echo || std::fabs(1000.0 * (i - directAt) / sr - x.ms) < 6.0;
         if (i < directAt + directEnd)
            head += v;
         else if (!echo)
         {
            tail += v;
            if (i < (int)(0.4 * sr))
            {
               looked++;
               filled += e[i] > 0.02 * direct ? 1 : 0;
            }
         }
      }
      p.diffuseTail = tail > 0.1 * head && looked > 0 && filled > looked / 2;

      // Schroeder backward integration down to -30 dB, doubled to 60.
      double total = 0.0;
      for (int i = directAt; i < length; i++)
         total += (double)h[i] * h[i];
      double left = total;
      for (int i = directAt; i < length && total > 0.0; i++)
      {
         left -= (double)h[i] * h[i];
         if (left < total * 1e-3)
         {
            const double seconds = 2.0 * (i - directAt) / sr;
            p.decaySeconds = seconds > 0.06 ? seconds : 0.0;
            break;
         }
      }
   }

   double Width(const Clip& c)
   {
      double mid = 0.0, side = 0.0;
      for (int i = 0; i < c.Frames(); i++)
      {
         const double m = 0.5 * (c.l[i] + c.r[i]), s = 0.5 * (c.l[i] - c.r[i]);
         mid += m * m;
         side += s * s;
      }
      return std::max(-120.0, Db(side / (mid + 1e-20)));
   }

   void Levels(const Clip& c, double& rmsDb, double& crestDb)
   {
      const std::vector<float> m = Mid(c);
      double peak = 1e-9;
      for (float v : m)
         peak = std::max(peak, (double)std::fabs(v));
      rmsDb = Db(Power(m.data(), (int)m.size()));
      crestDb = 20.0 * std::log10(peak) - rmsDb;
   }
}

Probes Measure(const Clip& dry, const Clip& wet)
{
   Probes p;
   p.seconds = dry.Frames() / dry.sampleRate;
   double dryRms = 0.0, wetRms = 0.0;
   Levels(dry, dryRms, p.crestDryDb);
   Levels(wet, wetRms, p.crestWetDb);
   p.levelDb = wetRms - dryRms;
   MeasureSpectrum(dry, wet, p);
   MeasureDynamics(dry, wet, p);
   MeasureMovement(dry, wet, p);
   MeasureTime(dry, wet, p);
   p.widthDryDb = Width(dry);
   p.widthWetDb = Width(wet);

   if (dryRms < -60.0)
      p.warnings.push_back("The clean sound is almost silent, so nothing can be measured from it.");
   if (wetRms < -60.0)
      p.warnings.push_back("The processed sound is almost silent.");
   if (p.diffuseTail)
      p.warnings.push_back("There is a dense tail (reverb). Deep reverbs are matched poorly.");
   if (p.widthWetDb > -30.0 && p.widthWetDb > p.widthDryDb + 6.0)
      p.warnings.push_back("The effect adds stereo width. A Field Effect runs the same code on both channels, so the width will be missing.");
   if (p.latencyMs > 0.0)
      p.warnings.push_back("The processed sound starts late. If that is plugin latency, line the two files up first.");
   if (p.seconds < 2.0)
      p.warnings.push_back("Less than 2 seconds of sound: echoes, tremolo rate and compression are unreliable.");
   return p;
}

std::string Describe(const Probes& p)
{
   std::string out;
   char line[256];
   auto add = [&](const char* text) { out += text; out += '\n'; };
   std::snprintf(line, sizeof line, "length %.2f s, level change %+.1f dB, crest factor %.1f -> %.1f dB",
                 p.seconds, p.levelDb, p.crestDryDb, p.crestWetDb);
   add(line);
   out += "level change per octave band (dB):";
   for (int b = 0; b < 10; b++)
      if (p.bandValid[b])
      {
         std::snprintf(line, sizeof line, " %.0fHz %+.1f", p.bandHz[b], p.bandDb[b]);
         out += line;
      }
   out += '\n';
   if (p.lowCutHz > 0)
   {
      std::snprintf(line, sizeof line, "low end falls below about %.0f Hz (-3 dB)", p.lowCutHz);
      add(line);
   }
   if (p.highCutHz > 0)
   {
      std::snprintf(line, sizeof line, "high end falls above about %.0f Hz (-3 dB)", p.highCutHz);
      add(line);
   }
   for (const Peak& k : p.resonances)
   {
      std::snprintf(line, sizeof line, "%s at %.0f Hz, %+.1f dB against its surroundings", k.db > 0 ? "resonance" : "notch", k.hz, k.db);
      add(line);
   }
   if (p.compressionKnown)
      std::snprintf(line, sizeof line, "quiet to loud: %+.1f dB less gain when loud, %+.1f dB more high end when loud", p.compressionDb, p.harmonicShiftDb);
   else
      std::snprintf(line, sizeof line, "quiet to loud: not measurable (the clean sound does not vary enough)");
   add(line);
   std::snprintf(line, sizeof line, "linear match 200 Hz-4 kHz (coherence): %.2f", p.coherence);
   add(line);
   if (!p.modWhere.empty())
      std::snprintf(line, sizeof line, "steady movement: %.2f Hz, %.1f dB peak to peak (%s band, explains %.0f%% of the gain changes, phase %.2f turns)",
                    p.modRateHz, p.modDepthDb, p.modWhere.c_str(), 100.0 * p.modExplained, p.modPhase);
   else
      std::snprintf(line, sizeof line, "steady movement (tremolo/chorus): none found in level");
   add(line);
   if (p.echoes.empty())
      add("echoes: none found");
   for (const Echo& e : p.echoes)
   {
      std::snprintf(line, sizeof line, "echo at %.1f ms, %.2f of the direct sound", e.ms, e.level);
      add(line);
   }
   std::snprintf(line, sizeof line, "tail: %s%.2f s to fall 60 dB", p.diffuseTail ? "dense, " : "", p.decaySeconds);
   add(line);
   std::snprintf(line, sizeof line, "stereo width (side/mid): %.0f -> %.0f dB", p.widthDryDb, p.widthWetDb);
   add(line);
   for (const std::string& w : p.warnings)
      add(("warning: " + w).c_str());
   return out;
}

// ----------------------------------------------------------------- compare
namespace
{
   std::string Fixed(double v, int decimals)
   {
      char b[48];
      std::snprintf(b, sizeof b, "%.*f", decimals, v);
      return b;
   }

   std::string HzText(double hz)
   {
      return hz >= 1000.0 ? Fixed(hz / 1000.0, hz >= 10000.0 ? 0 : 1) + " kHz" : Fixed(hz, 0) + " Hz";
   }

   // What one sound is like on its own.
   struct Portrait
   {
      double rmsDb = -200.0, peakDb = -200.0;
      double band[10] = {}; // energy per octave from 31 Hz, dB
      double brightnessHz = 0.0, pitchHz = 0.0;
      std::vector<double> notes; // pitch after each onset, 0 = none
      std::vector<double> env;    // dB per 10 ms
      std::vector<double> onsets; // seconds
      double start = 0.0, end = 0.0, attackMs = 0.0, fallMs = 0.0;
      double movementHz = 0.0, movementDb = 0.0;
   };

   double PitchOf(const std::vector<float>& x, double sr)
   {
      const int n = 4096, m = 8192, hop = (int)(0.05 * sr);
      const int lowLag = std::max(2, (int)(sr / 2000.0)), highLag = std::min(n / 2, (int)(sr / 30.0));
      const Fft fft(m);
      std::vector<Cpx> a(m);
      std::vector<double> found, energy(n + 1);
      for (size_t at = 0; at + n <= x.size(); at += (size_t)std::max(1, hop))
      {
         if (Db(Power(x.data() + at, n)) < -50.0)
            continue;
         for (int i = 0; i < m; i++)
            a[i] = i < n ? Cpx(x[at + i], 0.0) : Cpx();
         fft.Run(a);
         for (int i = 0; i < m; i++)
            a[i] = Cpx(std::norm(a[i]), 0.0);
         fft.Run(a, true);
         energy[0] = 0.0;
         for (int i = 0; i < n; i++)
            energy[i + 1] = energy[i] + (double)x[at + i] * x[at + i];
         const auto clarity = [&](int lag)
         {
            const double norm = std::sqrt(energy[n - lag] * (energy[n] - energy[lag]));
            return norm > 1e-12 ? a[lag].real() / a[0].real() * energy[n] / norm : 0.0;
         };
         // The first lag that is nearly as good as the best one, so a period is not read as two.
         std::vector<double> c(highLag + 2, 0.0);
         double top = 0.0;
         bool dipped = false;
         for (int lag = lowLag; lag <= highLag; lag++)
         {
            c[lag] = clarity(lag);
            dipped = dipped || c[lag] < 0.5;
            if (dipped)
               top = std::max(top, c[lag]);
         }
         if (top < 0.8)
            continue;
         dipped = false;
         for (int lag = lowLag; lag < highLag; lag++)
         {
            dipped = dipped || c[lag] < 0.5;
            if (dipped && c[lag] >= 0.93 * top && c[lag] >= c[lag - 1] && c[lag] >= c[lag + 1])
            {
               const double d = c[lag - 1] - 2.0 * c[lag] + c[lag + 1];
               const double shift = std::fabs(d) > 1e-9 ? 0.5 * (c[lag - 1] - c[lag + 1]) / d : 0.0;
               found.push_back(sr / (lag + shift));
               break;
            }
         }
      }
      if (found.empty())
         return 0.0;
      std::sort(found.begin(), found.end());
      return found[found.size() / 2];
   }

   Portrait Look(const Clip& c)
   {
      Portrait p;
      const std::vector<float> x = Mid(c);
      const double sr = c.sampleRate;
      const int hop = std::max(1, (int)std::lround(sr * 0.01));
      double peak = 1e-10;
      for (float v : x)
         peak = std::max(peak, (double)std::fabs(v));
      p.peakDb = 20.0 * std::log10(peak);
      p.env = Envelope(x, hop);

      // Level while it is playing, so silence does not count.
      double sum = 0.0;
      int playing = 0;
      for (double db : p.env)
         if (db > -60.0)
            sum += std::pow(10.0, db / 10.0), playing++;
      p.rmsDb = playing > 0 ? Db(sum / playing) : -200.0;

      const Welch w = Cross(x, x);
      double weighted = 0.0, total = 1e-30;
      for (int k = 1; k < (int)w.xx.size(); k++)
      {
         const double hz = k * sr / Welch::kSize;
         weighted += hz * w.xx[k];
         total += w.xx[k];
      }
      p.brightnessHz = weighted / total;
      for (int b = 0; b < 10; b++)
      {
         const double centre = 31.25 * std::pow(2.0, b);
         double e = 1e-30;
         for (int k = std::max(1, (int)(centre / std::sqrt(2.0) / sr * Welch::kSize));
              k < std::min((int)w.xx.size(), (int)(centre * std::sqrt(2.0) / sr * Welch::kSize) + 1); k++)
            e += w.xx[k];
         p.band[b] = Db(e);
      }
      p.pitchHz = PitchOf(x, sr);

      const int frames = (int)p.env.size();
      double loudest = -200.0;
      for (double db : p.env)
         loudest = std::max(loudest, db);
      const double floor = std::max(-60.0, loudest - 45.0);
      int first = -1, last = -1;
      for (int i = 0; i < frames; i++)
         if (p.env[i] > floor)
         {
            if (first < 0)
               first = i;
            last = i;
         }
      if (first < 0)
         return p;
      p.start = first * 0.01;
      p.end = (last + 1) * 0.01;
      // A new note or hit: 8 dB up on the last few frames.
      for (int i = first; i <= last; i++)
      {
         double before = i == 0 ? -200.0 : 0.0;
         if (i > 0)
         {
            before = p.env[i - 1];
            for (int j = std::max(0, i - 4); j < i; j++)
               before = std::min(before, p.env[j]);
         }
         if (p.env[i] > std::max(floor, loudest - 30.0) && p.env[i] - before > 8.0 &&
             (p.onsets.empty() || i * 0.01 - p.onsets.back() > 0.08))
            p.onsets.push_back(i * 0.01);
      }
      for (size_t i = 0; i < p.onsets.size() && i < 32; i++)
      {
         const size_t a = (size_t)(p.onsets[i] * sr);
         const size_t b = std::min(x.size(), (size_t)((i + 1 < p.onsets.size() ? p.onsets[i + 1] : p.end) * sr));
         p.notes.push_back(b > a ? PitchOf(std::vector<float>(x.begin() + a, x.begin() + b), sr) : 0.0);
      }
      // The first note's rise to its peak, and its fall of 20 dB.
      const int from = p.onsets.empty() ? first : (int)std::lround(p.onsets.front() * 100.0);
      const int until = p.onsets.size() > 1 ? (int)std::lround(p.onsets[1] * 100.0) : last + 1;
      int top = from;
      for (int i = from; i < std::min(until, frames); i++)
         if (p.env[i] > p.env[top])
            top = i;
      int near = from;
      while (near < top && p.env[near] < p.env[top] - 1.0)
         near++;
      p.attackMs = (near - from) * 10.0;
      int down = top;
      while (down < std::min(until, frames) - 1 && p.env[down] > p.env[top] - 20.0)
         down++;
      p.fallMs = (down - top) * 10.0;

      // A regular wobble in level.
      Series s;
      for (int i = first; i <= last; i++)
      {
         double mean = 0.0;
         int count = 0;
         for (int j = std::max(first, i - 50); j <= std::min(last, i + 50); j++)
            mean += std::max(-60.0, p.env[j]), count++;
         s.t.push_back(i * 0.01);
         s.v.push_back(std::max(-60.0, p.env[i]) - mean / count);
      }
      double best = 0.0;
      for (double hz = 1.0; hz <= 12.0001; hz += 0.1)
      {
         const Sine f = FitSine(s, hz);
         if (f.explained > best)
         {
            best = f.explained;
            p.movementHz = hz;
            p.movementDb = 2.0 * f.amplitude;
         }
      }
      if (best < 0.25 || p.movementDb < 2.0)
         p.movementHz = p.movementDb = 0.0;
      return p;
   }
}

namespace
{
   // The differences bigger than the usual thresholds times `k`.
   void Differences(const Clip& a, const Clip& b, const Portrait& want, const Portrait& got, double k,
                    std::vector<Difference>& out)
   {
      const auto add = [&](const char* what, double weight, const std::string& text) { out.push_back({ what, text, weight }); };
      const double level = got.rmsDb - want.rmsDb;
      if (std::fabs(level) > 1.5 * k)
         add("loudness", std::fabs(level) / 2.0,
             std::string("Yours is ") + Fixed(std::fabs(level), 1) + " dB " + (level < 0 ? "quieter." : "louder.") +
                " Change the output level by " + (level < 0 ? "+" : "-") + Fixed(std::fabs(level), 1) + " dB.");
      if (got.peakDb > -0.1)
         add("loudness", 3.0, "Yours reaches full scale and may be clipping.");

      // Tone: the balance between octaves, with the overall level taken out.
      double wantTop = -300.0, gotTop = -300.0;
      for (int i = 0; i < 10; i++)
         wantTop = std::max(wantTop, want.band[i]), gotTop = std::max(gotTop, got.band[i]);
      double gap[10];
      for (int i = 0; i < 10; i++)
      {
         const double w = std::max(-48.0, want.band[i] - wantTop), g = std::max(-48.0, got.band[i] - gotTop);
         gap[i] = g - w;
      }
      double middle[10];
      int counted = 0;
      for (int i = 0; i < 10; i++)
         if (want.band[i] - wantTop > -36.0 || got.band[i] - gotTop > -36.0)
            middle[counted++] = gap[i];
      std::sort(middle, middle + counted);
      const double offset = counted > 0 ? middle[counted / 2] : 0.0;
      for (int i = 0; i < 10;)
      {
         const double d = gap[i] - offset;
         if (std::fabs(d) <= 4.0 * k || (want.band[i] - wantTop < -36.0 && got.band[i] - gotTop < -36.0))
         {
            i++;
            continue;
         }
         int j = i;
         double total = 0.0;
         while (j < 10 && (gap[j] - offset) * d > 0 && std::fabs(gap[j] - offset) > 4.0 * k)
            total += gap[j++] - offset;
         const double mean = total / (j - i);
         const double lo = 31.25 * std::pow(2.0, i) / std::sqrt(2.0), hi = 31.25 * std::pow(2.0, j - 1) * std::sqrt(2.0);
         add("tone", std::fabs(mean) / 4.0 * std::sqrt((double)(j - i)),
             std::string(mean > 0 ? "Too much" : "Too little") + " from " + HzText(lo) + " to " + HzText(hi) + " (" +
                (std::fabs(mean) > 30.0 ? std::string("over 30 dB") : (mean > 0 ? "+" : "") + Fixed(mean, 0) + " dB") + ").");
         i = j;
      }
      if (std::fabs(std::log2((got.brightnessHz + 1.0) / (want.brightnessHz + 1.0))) > 0.33 * k)
         add("tone", std::fabs(std::log2(got.brightnessHz / std::max(1.0, want.brightnessHz))),
             std::string("Yours is ") + (got.brightnessHz > want.brightnessHz ? "brighter" : "darker") + ": its centre is " +
                HzText(got.brightnessHz) + ", the reference's " + HzText(want.brightnessHz) + ".");

      const bool melody = want.notes.size() >= 3;
      if (melody)
      {
         std::string wanted, mine;
         int off = 0;
         for (size_t i = 0; i < want.notes.size(); i++)
         {
            const double w = want.notes[i], g = i < got.notes.size() ? got.notes[i] : 0.0;
            wanted += (i ? ", " : "") + (w > 0.0 ? Fixed(w, 0) : std::string("-"));
            mine += (i ? ", " : "") + (g > 0.0 ? Fixed(g, 0) : std::string("-"));
            off += w > 0.0 && (g <= 0.0 || std::fabs(12.0 * std::log2(g / w)) > std::max(0.3, k)) ? 1 : 0;
         }
         if (off > 0)
            add("pitch", 3.0 + off / 4.0, std::to_string(off) + " notes are off. Pitch of each note in Hz should be " + wanted +
                                               "; yours is " + mine + ".");
      }
      else if (want.pitchHz > 0.0 && got.pitchHz > 0.0)
      {
         const double st = 12.0 * std::log2(got.pitchHz / want.pitchHz);
         if (std::fabs(st) > 0.3 * k)
            add("pitch", 3.0 + std::fabs(st) / 6.0,
                "Pitch is " + HzText(got.pitchHz) + " and should be " + HzText(want.pitchHz) + " (" + (st > 0 ? "down " : "up ") +
                   Fixed(std::fabs(st), 1) + " semitones).");
      }
      else if (want.pitchHz > 0.0)
         add("pitch", 2.0, "The reference has a clear pitch of " + HzText(want.pitchHz) + "; yours has none (noise, or several notes).");
      else if (got.pitchHz > 0.0)
         add("pitch", 1.0, "Yours has a clear pitch of " + HzText(got.pitchHz) + "; the reference has none (noise, or several notes).");

      if (std::fabs(got.start - want.start) > 0.03)
         add("timing", 2.0 + std::fabs(got.start - want.start),
             "Yours starts " + Fixed(std::fabs(got.start - want.start) * 1000.0, 0) + " ms " +
                (got.start > want.start ? "late." : "early."));
      if (got.onsets.size() != want.onsets.size())
      {
         std::string at;
         for (size_t i = 0; i < want.onsets.size() && i < 16; i++)
            at += (i ? ", " : "") + Fixed(want.onsets[i], 2);
         add("timing", 2.5, "The reference has " + std::to_string(want.onsets.size()) + " notes or hits (at " + at +
                                " s); yours has " + std::to_string(got.onsets.size()) + ".");
      }
      else
         for (size_t i = 0; i < want.onsets.size(); i++)
            if (std::fabs(got.onsets[i] - want.onsets[i]) > 0.03)
            {
               add("timing", 2.0, "Note " + std::to_string(i + 1) + " is at " + Fixed(got.onsets[i], 2) + " s and should be at " +
                                      Fixed(want.onsets[i], 2) + " s.");
               break;
            }
      const double wantLength = want.end - want.start, gotLength = got.end - got.start;
      if (std::fabs(gotLength - wantLength) > k * std::max(0.08, 0.15 * wantLength))
         add("timing", 1.5 + std::fabs(std::log2((gotLength + 0.05) / (wantLength + 0.05))),
             "Yours sounds for " + Fixed(gotLength, 2) + " s, the reference for " + Fixed(wantLength, 2) + " s.");

      const auto uneven = [k](double x, double y) { return std::fabs(x - y) > k * std::max(20.0, 0.35 * std::max(x, y)); };
      if (uneven(got.attackMs, want.attackMs))
         add("shape", 1.5, "Attack is " + Fixed(got.attackMs, 0) + " ms and should be " + Fixed(want.attackMs, 0) + " ms.");
      if (want.movementHz <= 0.0 && uneven(got.fallMs, want.fallMs))
         add("shape", 1.5, "The first note takes " + Fixed(got.fallMs, 0) + " ms to fall 20 dB; the reference takes " +
                               Fixed(want.fallMs, 0) + " ms.");

      // Where in time the level differs most, with the overall difference taken out.
      const int parts = 8, per = (int)want.env.size() / parts;
      int worst = -1;
      double worstDb = 6.0 * k;
      for (int s = 0; s < parts && per > 0; s++)
      {
         double x = 0.0, y = 0.0;
         for (int i = s * per; i < (s + 1) * per; i++)
         {
            x += std::max(-60.0, want.env[i]);
            y += std::max(-60.0, got.env[i]);
         }
         const double d = (y - x) / per - level;
         if (std::fabs(d) > std::fabs(worstDb))
            worst = s, worstDb = d;
      }
      if (worst >= 0)
         add("shape", std::fabs(worstDb) / 8.0,
             "Between " + Fixed(worst * per * 0.01, 1) + " and " + Fixed((worst + 1) * per * 0.01, 1) + " s yours is " +
                Fixed(std::fabs(worstDb), 0) + " dB " + (worstDb > 0 ? "louder" : "quieter") + " than the rest would suggest.");

      if (melody || got.notes.size() >= 3)
         ;
      else if (want.movementHz > 0.0 && got.movementHz <= 0.0)
         add("movement", 1.5, "The level wobbles at " + Fixed(want.movementHz, 1) + " Hz (" + Fixed(want.movementDb, 0) +
                                  " dB) in the reference and not in yours.");
      else if (got.movementHz > 0.0 && want.movementHz <= 0.0)
         add("movement", 1.0, "Yours wobbles at " + Fixed(got.movementHz, 1) + " Hz; the reference does not.");
      else if (want.movementHz > 0.0 &&
               (std::fabs(got.movementHz - want.movementHz) > 0.3 * k || std::fabs(got.movementDb - want.movementDb) > 3.0 * k))
         add("movement", 1.2, "Wobble is " + Fixed(got.movementHz, 1) + " Hz, " + Fixed(got.movementDb, 0) + " dB; it should be " +
                                  Fixed(want.movementHz, 1) + " Hz, " + Fixed(want.movementDb, 0) + " dB.");

      const double wantWidth = Width(a), gotWidth = Width(b);
      if (std::max(wantWidth, gotWidth) > -30.0 && std::fabs(wantWidth - gotWidth) > 6.0)
         add("width", 1.0, std::string("Yours is ") + (gotWidth > wantWidth ? "wider" : "narrower") + " in stereo.");
   }
}

std::vector<Partial> Partials(const Clip& sound, int most)
{
   constexpr int n = 8192, hop = 1024, half = n / 2;
   std::vector<float> x = Mid(sound);
   const double sr = sound.sampleRate;
   if (x.empty() || sr <= 0.0)
      return {};
   x.resize(std::min(x.size(), (size_t)(kMaxSeconds * sr)));
   x.resize(x.size() + n, 0.0f);
   const std::vector<double> win = Hann(n);
   const Fft fft(n);
   std::vector<std::vector<float>> frames;
   std::vector<Cpx> a(n);
   for (size_t at = 0; at + n <= x.size(); at += hop)
   {
      for (int i = 0; i < n; i++)
         a[i] = Cpx(x[at + i] * win[i], 0.0);
      fft.Run(a);
      std::vector<float> db(half);
      for (int k = 0; k < half; k++)
         db[k] = (float)Db(std::norm(a[k]) * 16.0 / ((double)n * n));
      frames.push_back(std::move(db));
   }
   // Peaks of each bin's loudest moment, so a short partial is not averaged away.
   std::vector<float> top(half, -200.0f);
   for (const std::vector<float>& f : frames)
      for (int k = 0; k < half; k++)
         top[k] = std::max(top[k], f[k]);
   const float loudest = *std::max_element(top.begin(), top.end());
   std::vector<Partial> found;
   for (int k = 4; k < half - 4; k++)
   {
      if (top[k] < loudest - 50.0f || top[k] < -90.0f)
         continue;
      bool peak = true;
      for (int j = -3; j <= 3 && peak; j++)
         peak = top[k] >= top[k + j];
      if (!peak)
         continue;
      const double d = top[k - 1] - 2.0 * top[k] + top[k + 1];
      const double shift = std::fabs(d) > 1e-9 ? 0.5 * (top[k - 1] - top[k + 1]) / d : 0.0;
      Partial p;
      p.hz = (k + shift) * sr / n;
      p.db = top[k];
      size_t from = 0;
      for (size_t i = 1; i < frames.size(); i++)
         if (frames[i][k] > frames[from][k])
            from = i;
      p.fall = -1.0;
      for (size_t i = from + 1; i + n / hop < frames.size(); i++)
         if (frames[i][k] < frames[from][k] - 20.0f)
         {
            p.fall = (double)(i - from) * hop / sr;
            break;
         }
      found.push_back(p);
   }
   std::sort(found.begin(), found.end(), [](const Partial& a, const Partial& b) { return a.db > b.db; });
   if ((int)found.size() > most)
      found.resize(std::max(0, most));
   std::sort(found.begin(), found.end(), [](const Partial& a, const Partial& b) { return a.hz < b.hz; });
   return found;
}

Comparison CompareSounds(const Clip& reference, const Clip& yours)
{
   Clip a = reference, b = Resample(yours, reference.sampleRate);
   const int frames = std::min((int)(kMaxSeconds * a.sampleRate), std::max(a.Frames(), b.Frames()));
   for (Clip* c : { &a, &b })
   {
      c->l.resize(frames, 0.0f);
      c->r.resize(frames, 0.0f);
   }

   Comparison out;
   out.error = Target(a, a).Compare(b).total;

   const Portrait want = Look(a), got = Look(b);
   if (want.rmsDb < -60.0)
      out.differences.push_back({ "loudness", "The reference is almost silent.", 100.0 });
   if (got.rmsDb < -60.0)
   {
      out.differences.push_back({ "loudness", "Yours is silent. Check that something plays and is connected to Audio Out.", 100.0 });
      return out;
   }
   Differences(a, b, want, got, 1.0, out.differences);
   // Close but not there: say the smaller things too.
   if (out.differences.empty() && out.error > 1.0)
      Differences(a, b, want, got, 0.3, out.differences);
   std::stable_sort(out.differences.begin(), out.differences.end(),
                    [](const Difference& x, const Difference& y) { return x.weight > y.weight; });
   return out;
}

bool KeepRound(const std::string& dir, const Clip& reference, const Clip& yours, const std::string& patch, double error,
               int limit, LoopState& state, std::string& failure)
{
   std::error_code ec;
   std::filesystem::create_directories(AppPaths::FsPath(dir), ec);
   // The reference is told apart by its length and energy.
   double energy = 0.0;
   for (float v : reference.l)
      energy += (double)v * v;
   const std::string key = std::to_string(reference.Frames()) + " " + Fixed(energy, 3);

   std::vector<double> past;
   std::string log;
   {
      std::ifstream in(AppPaths::FsPath(dir + "/rounds.txt"));
      std::string line;
      if (std::getline(in, line) && line == key)
         while (std::getline(in, line))
         {
            past.push_back(std::atof(line.c_str()));
            log += line + "\n";
         }
   }
   state = LoopState();
   state.limit = std::max(1, limit);
   state.round = (int)past.size() + 1;
   state.error = error;
   past.push_back(error);
   state.first = past.front();
   state.best = past.front();
   state.bestRound = 1;
   for (size_t i = 1; i < past.size(); i++)
      if (past[i] < state.best)
         state.best = past[i], state.bestRound = (int)i + 1;
   state.improved = state.bestRound == state.round;

   // The last three rounds together must beat the best before them by 2%.
   bool stuck = false;
   if (past.size() > 3)
   {
      const double before = *std::min_element(past.begin(), past.end() - 3);
      stuck = *std::min_element(past.end() - 3, past.end()) > before * 0.98;
   }
   if (state.best < 0.5)
      state.why = "it is very close";
   else if (state.round >= state.limit)
      state.why = "the round limit is reached";
   else if (stuck)
      state.why = "three rounds in a row did not improve it";
   state.stop = !state.why.empty();

   if (state.round == 1 && !(WriteWav(dir + "/reference.wav", reference, failure) && WriteWav(dir + "/first.wav", yours, failure)))
      return false;
   if (state.improved)
   {
      if (!WriteWav(dir + "/best.wav", yours, failure))
         return false;
      if (!patch.empty())
      {
         std::filesystem::copy_file(AppPaths::FsPath(patch), AppPaths::FsPath(dir + "/best.inf"),
                                    std::filesystem::copy_options::overwrite_existing, ec);
         if (ec)
            return failure = "could not keep the patch in " + dir, false;
      }
   }
   return AppPaths::WriteFileAtomic(dir + "/rounds.txt", key + "\n" + log + Fixed(error, 4) + "\n", failure);
}
}
