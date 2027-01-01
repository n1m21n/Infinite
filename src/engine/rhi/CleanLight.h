#pragma once
// The AI cleaner's shared part (Rhi.h, PathTraceClean): the Open Image Denoise session a renderer keeps between frames
// and the passes around it that run on the CPU. Plain C++, so Metal and Vulkan clean a picture the same way.
//
// Every CPU pass is cut into bands of rows on a few threads, and gives the same bits on any number of them.

#include "engine/rhi/Oidn.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace rhi
{
   namespace clean
   {
      // fn(first row, one past the last) over bands of 0..h, one band per thread.
      template <class F>
      void Rows(int h, const F& fn)
      {
         static const int sMost = [] {
            const char* e = std::getenv("INFINITE_ENGINE_CLEAN_THREADS"); // A/B: 1 = as before
            return e ? std::max(1, std::atoi(e)) : std::clamp((int)std::thread::hardware_concurrency(), 1, 8);
         }();
         const int n = std::min(sMost, std::max(1, h / 32));
         std::vector<std::thread> more;
         for (int t = 1; t < n; t++)
            more.emplace_back([&fn, h, n, t] { fn((int)((int64_t)h * t / n), (int)((int64_t)h * (t + 1) / n)); });
         fn(0, (int)((int64_t)h / n));
         for (std::thread& t : more) t.join();
      }

      // Sums to means over the samples that hit: colour c, albedo a (its alpha: the summed squared luminance), normal n,
      // all RGBA float. raw / var, when not null: the RGB before cleaning and the noise of its mean, luminance squared.
      inline void Means(float* c, float* a, float* n, float* raw, float* var, int w, int h)
      {
         Rows(h, [&](int y0, int y1) {
            for (size_t p = (size_t)y0 * w, end = (size_t)y1 * w; p < end; p++)
            {
               const size_t i = p * 4;
               const float k = c[i + 3] > 0.0f ? 1.0f / c[i + 3] : 0.0f;
               for (int j = 0; j < 3; j++) { c[i + j] *= k; a[i + j] = std::clamp(a[i + j] * k, 0.0f, 1.0f); n[i + j] *= k; }
               if (!raw) continue;
               const float hits = c[i + 3], m = 0.2126f * c[i] + 0.7152f * c[i + 1] + 0.0722f * c[i + 2];
               for (int j = 0; j < 3; j++) raw[p * 3 + j] = c[i + j];
               var[p] = hits > 1.5f ? std::max(a[i + 3] * k - m * m, 0.0f) / (hits - 1.0f) : m * m; // hardly covered: its noise is not known, so it is not taken for detail
            }
         });
      }

      // One lucky path can leave a lone bright pixel that Mix would take for detail. A channel brighter than all but one
      // of its eight neighbours is brought down to them, if the pixel's own noise can explain it; a hair or an edge has two.
      inline void DropSpecks(float* raw, const float* var, int w, int h)
      {
         struct Fix { size_t i; float c[3]; };
         std::vector<std::vector<Fix>> all((size_t)std::max(h, 1)); // by row: found first, then written
         Rows(h, [&](int y0, int y1) {
            for (int y = std::max(y0, 1); y < std::min(y1, h - 1); y++)
               for (int x = 1; x < w - 1; x++)
               {
                  const size_t i = (size_t)y * w + x;
                  const float* p = raw + i * 3;
                  Fix f{ i, { p[0], p[1], p[2] } };
                  bool cut = false;
                  for (int j = 0; j < 3; j++)
                  {
                     float a = 0.0f, b = 0.0f; // the brightest neighbour and the next
                     for (int dy = -1; dy <= 1; dy++)
                        for (int dx = -1; dx <= 1; dx++)
                        {
                           if (!dx && !dy) continue;
                           const float v = raw[(size_t)((std::ptrdiff_t)i + dy * w + dx) * 3 + j];
                           if (v > a) { b = a; a = v; } else if (v > b) b = v;
                        }
                     if (p[j] > b) { f.c[j] = b; cut = true; }
                  }
                  if (!cut) continue;
                  const float d = 0.2126f * (p[0] - f.c[0]) + 0.7152f * (p[1] - f.c[1]) + 0.0722f * (p[2] - f.c[2]);
                  if (d * d < 9.0f * var[i]) all[(size_t)y].push_back(f);
               }
         });
         for (const auto& row : all)
            for (const Fix& f : row)
               for (int j = 0; j < 3; j++) raw[f.i * 3 + j] = f.c[j];
      }

      // The cleaner also wipes real detail (fur, grain in a material), and more samples do not bring it back. Where raw and
      // cleaned differ by more than the measured noise explains, the rest is that lost detail: the two are mixed to the
      // least expected error, over 7x7 pixels. c: cleaned RGBA; raw: RGB before; var: noise of raw's mean, as luminance
      // squared (used up here). dist: w * h floats of room.
      inline void Mix(float* c, const float* raw, float* var, std::vector<float>& dist, int w, int h)
      {
         constexpr int R = 3, N = 2 * R + 1;
         auto lum = [](const float* p) { return 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]; };
         dist.resize((size_t)w * h);
         Rows(h, [&](int y0, int y1) {
            for (size_t i = (size_t)y0 * w, end = (size_t)y1 * w; i < end; i++)
            {
               const float lc = lum(c + i * 4), d = lum(raw + i * 3) - lc, k = 1.0f / (lc * lc + 1e-4f); // relative: a lamp does not outvote its surroundings
               dist[i] = d * d * k; var[i] = 1.3f * var[i] * k; // 1.3: measured, a little doubt keeps grain out
            }
         });
         Rows(h, [&](int y0, int y1) {
            std::vector<float> sumD(w), sumV(w);
            for (int y = y0; y < y1; y++)
            {
               std::fill(sumD.begin(), sumD.end(), 0.0f); std::fill(sumV.begin(), sumV.end(), 0.0f);
               for (int k = 0; k < N; k++) // in the order of row % N, so the sums round alike whatever the band
               {
                  int r = y - R + ((k - (y - R)) % N + N) % N;
                  if (r < 0 || r >= h) continue;
                  const float* d = &dist[(size_t)r * w]; const float* v = var + (size_t)r * w;
                  for (int x = 0; x < w; x++) { sumD[x] += d[x]; sumV[x] += v[x]; }
               }
               for (int x = 0; x < w; x++)
               {
                  float D = 0.0f, V = 0.0f;
                  for (int k = std::max(0, x - R); k <= std::min(w - 1, x + R); k++) { D += sumD[k]; V += sumV[k]; }
                  const float lost = std::max(D - V, 0.0f), mix = lost > 0.0f ? lost / (lost + V) : 0.0f;
                  const size_t i = (size_t)y * w + x;
                  for (int j = 0; j < 3; j++) c[i * 4 + j] += (raw[i * 3 + j] - c[i * 4 + j]) * mix;
               }
            }
         });
      }
   }

   // The cleaner, kept between frames. The recipe measured best on the reference scenes: normals and colours cleaned
   // first, then the light with them as exact guides. In place, in tiles (250 MB): full HD in one piece takes 4.5 GB.
   // The device and its compiled programs stay for the renderer's life; the three filters and the pictures bound to
   // them stay while the size does, unless Rest() is told the memory is needed.
   class CleanSession
   {
   public:
      // type: Open Image Denoise's device number (1 CPU, 5 Metal). wrap(device, k): its buffer for picture k (0 colour,
      // 1 albedo, 2 normal; RGBA float rows), asked again whenever Rest or a new size let the last ones go.
      CleanSession() = default;
      CleanSession(CleanSession&& o) noexcept { *this = std::move(o); }
      CleanSession& operator=(CleanSession&& o) noexcept
      {
         std::swap(mLib, o.mLib); std::swap(mDev, o.mDev); std::swap(mW, o.mW); std::swap(mH, o.mH);
         for (int k = 0; k < 3; k++) { std::swap(mF[k], o.mF[k]); std::swap(mB[k], o.mB[k]); }
         return *this;
      }
      ~CleanSession() { Drop(); if (mDev) mLib->ReleaseDevice(mDev); }
      bool Open(const Oidn* o, int type, std::string& why)
      {
         if (mDev) return true;
         mLib = o;
         mDev = o->NewDevice(type);
         if (!mDev) { why = type == 5 ? "no Metal cleaner on this Mac" : "the cleaner has no device here"; return false; }
         o->CommitDevice(mDev);
         return Good(why);
      }
      bool Bound(size_t w, size_t h) const { return mF[2] && mW == w && mH == h; }
      template <class Wrap>
      bool Bind(size_t w, size_t h, const Wrap& wrap, std::string& why)
      {
         Drop();
         for (int k = 0; k < 3; k++)
            if (!(mB[k] = wrap(mDev, k))) { why = "the cleaner could not start"; Good(why); Drop(); return false; }
         auto filter = [&](int at, int pic, const char* name, bool guided) {
            Oidn::H f = mF[at] = mLib->NewFilter(mDev, "RT");
            auto image = [&](const char* as, int k) { mLib->SetFilterImage(f, as, mB[k], 3 /* FLOAT3 */, w, h, 0, 16, w * 16); };
            image(name, pic); image("output", pic);
            if (guided) { image("albedo", 1); image("normal", 2); mLib->SetFilterBool(f, "hdr", true); mLib->SetFilterBool(f, "cleanAux", true); }
            mLib->SetFilterInt(f, "maxMemoryMB", 250);
            mLib->CommitFilter(f);
         };
         filter(0, 1, "albedo", false); filter(1, 2, "normal", false); filter(2, 0, "color", true);
         mW = w; mH = h;
         if (Good(why)) return true;
         Drop();
         return false;
      }
      bool Run(std::string& why)
      {
         for (Oidn::H f : mF) mLib->ExecuteFilter(f);
         return Good(why);
      }
      // Lets the filters and pictures go; the device stays, so the next frame does not compile anything again.
      void Rest() { Drop(); }

   private:
      bool Good(std::string& why)
      {
         const char* msg = nullptr;
         if (!mLib->GetDeviceError(mDev, &msg)) return true;
         why = msg ? msg : "the cleaner could not start";
         return false;
      }
      void Drop()
      {
         for (Oidn::H& f : mF) if (f) { mLib->ReleaseFilter(f); f = nullptr; }
         for (Oidn::H& b : mB) if (b) { mLib->ReleaseBuffer(b); b = nullptr; }
         mW = mH = 0;
      }
      const Oidn* mLib = nullptr;
      Oidn::H mDev = nullptr, mF[3] = {}, mB[3] = {};
      size_t mW = 0, mH = 0;
   };
}
