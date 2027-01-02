// Standalone Phase 1 research benchmark for Spectral Field (H1, H2, H3).
// Links directly against production src/audio/dsp/SpectralFieldEngine.cpp and src/core/field/*.
//
// Usage:
//   spectral_phase1_bench <stems_wav48_dir> <out_data_dir> [out_audio_dir]
#include "audio/dsp/SpectralFieldEngine.h"
#include "core/field/BackendRegister.h"
#include "core/field/SampleProgram.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#if defined(__APPLE__)
#include <malloc/malloc.h>
#endif

namespace fs = std::filesystem;

// BCI globals are unused in spectral benchmarks; stubbed for standalone harness linking.
namespace Bci
{
   float ReadBrainGlobal(int) { return 0.0f; }
   int FindBrainGlobalId(const std::string&) { return -1; }
}

namespace
{
   constexpr double kSr = 48000.0;
   constexpr int kBlock = 512;
   constexpr double kPi = 3.14159265358979323846;

   struct Lcg
   {
      uint32_t s = 12345u;
      float Next()
      {
         s = s * 1664525u + 1013904223u;
         return (float)((s >> 8) * (1.0 / 16777216.0)) * 2.0f - 1.0f;
      }
   };

   // Minimal PCM float32 mono WAV reader (matches ffmpeg -ac 1 -ar 48000 -c:a pcm_f32le).
   bool ReadWavF32(const std::string& path, std::vector<float>& out)
   {
      std::ifstream f(path, std::ios::binary);
      if (!f) return false;
      char riff[12];
      f.read(riff, 12);
      if (std::memcmp(riff, "RIFF", 4) != 0 || std::memcmp(riff + 8, "WAVE", 4) != 0) return false;
      while (f)
      {
         char id[4];
         uint32_t sz = 0;
         f.read(id, 4);
         f.read(reinterpret_cast<char*>(&sz), 4);
         if (!f) break;
         if (std::memcmp(id, "data", 4) == 0)
         {
            out.resize(sz / 4);
            f.read(reinterpret_cast<char*>(out.data()), sz);
            return true;
         }
         f.seekg(sz, std::ios::cur);
      }
      return false;
   }

   bool WriteWavF32(const std::string& path, const std::vector<float>& x, int sr = 48000)
   {
      std::ofstream f(path, std::ios::binary);
      if (!f) return false;
      uint32_t dataSz = (uint32_t)(x.size() * 4);
      uint32_t riffSz = 36 + dataSz;
      uint16_t audioFmt = 3; // IEEE float
      uint16_t ch = 1;
      uint32_t sampleRate = (uint32_t)sr;
      uint32_t byteRate = sampleRate * 4;
      uint16_t blockAlign = 4;
      uint16_t bits = 32;
      uint32_t fmtSz = 16;
      f.write("RIFF", 4);
      f.write(reinterpret_cast<const char*>(&riffSz), 4);
      f.write("WAVEfmt ", 8);
      f.write(reinterpret_cast<const char*>(&fmtSz), 4);
      f.write(reinterpret_cast<const char*>(&audioFmt), 2);
      f.write(reinterpret_cast<const char*>(&ch), 2);
      f.write(reinterpret_cast<const char*>(&sampleRate), 4);
      f.write(reinterpret_cast<const char*>(&byteRate), 4);
      f.write(reinterpret_cast<const char*>(&blockAlign), 2);
      f.write(reinterpret_cast<const char*>(&bits), 2);
      f.write("data", 4);
      f.write(reinterpret_cast<const char*>(&dataSz), 4);
      f.write(reinterpret_cast<const char*>(x.data()), dataSz);
      return true;
   }

   bool CompileKernel(const std::string& code, Field::SampleProgram& prog, std::vector<float>& params)
   {
      Field::FieldError err;
      if (!Field::CompileSpectralProgram(code, nullptr, prog, err))
      {
         std::fprintf(stderr, "Compile failed: %s\nCode:\n%s\n", err.message.c_str(), code.c_str());
         return false;
      }
      params.resize(prog.params.size());
      for (size_t i = 0; i < prog.params.size(); i++)
         params[i] = prog.params[i].defaultValue;
      return true;
   }

   std::vector<float> RunMono(SpectralFieldEngine& eng, const Field::SampleProgram& prog,
                              const std::vector<float>& params, const std::vector<float>& in)
   {
      eng.Reset();
      const size_t n = in.size();
      const int lat = eng.Latency();
      std::vector<float> out(n, 0.0f);
      const float* p = params.empty() ? nullptr : params.data();
      for (size_t i = 0; i < n + (size_t)lat; i++)
      {
         const float x = (i < n) ? in[i] : 0.0f;
         const float y = eng.Process(0, x, 0.0f, &prog, p);
         if (i >= (size_t)lat)
            out[i - (size_t)lat] = y;
      }
      return out;
   }

   double ComputeSnrDb(const std::vector<float>& ref, const std::vector<float>& out, size_t start, size_t end)
   {
      double sig = 0.0, err = 0.0;
      for (size_t i = start; i < end; i++)
      {
         const double r = ref[i];
         const double d = (double)out[i] - r;
         sig += r * r;
         err += d * d;
      }
      if (sig <= 0.0) return 0.0;
      if (err <= 1e-30) return 300.0;
      return 10.0 * std::log10(sig / err);
   }

   void Radix2Fft(std::vector<std::complex<double>>& a)
   {
      const size_t n = a.size();
      for (size_t i = 1, j = 0; i < n; i++)
      {
         size_t bit = n >> 1;
         for (; j & bit; bit >>= 1) j ^= bit;
         j ^= bit;
         if (i < j) std::swap(a[i], a[j]);
      }
      for (size_t len = 2; len <= n; len <<= 1)
      {
         const double ang = -2.0 * kPi / (double)len;
         const std::complex<double> wl(std::cos(ang), std::sin(ang));
         for (size_t i = 0; i < n; i += len)
         {
            std::complex<double> w(1.0, 0.0);
            for (size_t k = 0; k < len / 2; k++)
            {
               const std::complex<double> u = a[i + k];
               const std::complex<double> v = a[i + k + len / 2] * w;
               a[i + k] = u + v;
               a[i + k + len / 2] = u - v;
               w *= wl;
            }
         }
      }
   }

   // Half-wave rectified STFT spectral flux (Hann 1024, hop 256).
   std::vector<double> SpectralFlux(const std::vector<float>& x)
   {
      constexpr size_t N = 1024;
      constexpr size_t H = 256;
      constexpr size_t B = N / 2 + 1;
      std::vector<double> win(N);
      for (size_t i = 0; i < N; i++)
         win[i] = 0.5 - 0.5 * std::cos(2.0 * kPi * (double)i / (double)N);
      std::vector<double> prevMag(B, 0.0), flux;
      std::vector<std::complex<double>> buf(N);
      bool first = true;
      for (size_t off = 0; off + N <= x.size(); off += H)
      {
         for (size_t i = 0; i < N; i++)
            buf[i] = { (double)x[off + i] * win[i], 0.0 };
         Radix2Fft(buf);
         double f = 0.0;
         for (size_t k = 0; k < B; k++)
         {
            const double m = std::abs(buf[k]);
            if (!first && m > prevMag[k]) f += (m - prevMag[k]);
            prevMag[k] = m;
         }
         if (!first) flux.push_back(f);
         first = false;
      }
      return flux;
   }

   double PearsonR(const std::vector<double>& a, const std::vector<double>& b)
   {
      const size_t n = std::min(a.size(), b.size());
      if (n < 2) return 0.0;
      double ma = 0.0, mb = 0.0;
      for (size_t i = 0; i < n; i++) { ma += a[i]; mb += b[i]; }
      ma /= (double)n; mb /= (double)n;
      double num = 0.0, da = 0.0, db = 0.0;
      for (size_t i = 0; i < n; i++)
      {
         const double xa = a[i] - ma, xb = b[i] - mb;
         num += xa * xb; da += xa * xa; db += xb * xb;
      }
      const double den = std::sqrt(da * db);
      return den > 1e-30 ? num / den : 0.0;
   }

   struct KernelSpec
   {
      std::string group;
      std::string name;
      std::string code;
   };
}

int main(int argc, char** argv)
{
   if (argc < 3)
   {
      std::fprintf(stderr, "Usage: %s <stems_wav48_dir> <out_data_dir> [out_audio_dir]\n", argv[0]);
      return 1;
   }
   const std::string stemsDir = argv[1];
   const std::string dataDir = argv[2];
   const std::string audioDir = (argc >= 4) ? argv[3] : "";
   fs::create_directories(dataDir);
   if (!audioDir.empty()) fs::create_directories(audioDir);

   SpectralFieldEngine eng;
   eng.Prepare(kSr);

   Field::SampleProgram progVoc, progRaw, progOct;
   std::vector<float> pVoc, pRaw, pOct;
   if (!CompileKernel("mag = mag\n", progVoc, pVoc)) return 2;
   if (!CompileKernel("mag = mag\nphase = phase\n", progRaw, pRaw)) return 2;
   if (!CompileKernel("mag = mag.at(bin / 2)\nfreq = freq.at(bin / 2) * 2\n", progOct, pOct)) return 2;

   // =========================================================================
   // H1a: Full synthetic grid (5 FFT sizes x 3 signals x 2 modes)
   // =========================================================================
   {
      std::ofstream csv(dataDir + "/h1-synthetic-grid.csv");
      csv << "fft_size,signal,mode,snr_db,error_db,pass_95db\n";
      const int kSigLen = 48000;
      std::vector<float> sSine(kSigLen), sNoise(kSigLen);
      Lcg rng;
      for (int i = 0; i < kSigLen; i++)
      {
         sSine[i] = 0.5f * (float)std::sin(2.0 * kPi * 440.0 * i / kSr);
         sNoise[i] = 0.5f * rng.Next();
      }

      for (int log2 = SpectralFieldEngine::kMinLog2; log2 <= SpectralFieldEngine::kMaxLog2; log2++)
      {
         const int N = 1 << log2;
         eng.SetSizeLog2(log2);
         eng.SetPhaseLocking(true);
         std::vector<float> sImp(kSigLen, 0.0f);
         sImp[(size_t)(2 * N)] = 1.0f;

         struct SigCase { const char* name; const std::vector<float>* sig; };
         SigCase cases[] = { { "sine", &sSine }, { "noise", &sNoise }, { "impulse", &sImp } };
         for (const auto& sc : cases)
         {
            for (int m = 0; m < 2; m++)
            {
               const char* modeName = (m == 0) ? "vocoder" : "raw";
               const auto& prog = (m == 0) ? progVoc : progRaw;
               const auto& par = (m == 0) ? pVoc : pRaw;
               auto out = RunMono(eng, prog, par, *sc.sig);
               const double snr = ComputeSnrDb(*sc.sig, out, (size_t)N, (size_t)(kSigLen - N));
               csv << N << "," << sc.name << "," << modeName << ","
                   << std::fixed << snr << "," << (-snr) << "," << (snr >= 95.0 ? 1 : 0) << "\n";
            }
         }
      }
      std::printf("[H1a] Wrote %s/h1-synthetic-grid.csv (30 rows)\n", dataDir.c_str());
   }

   // Discover external EBU SQAM stems sorted by filename
   std::vector<fs::path> stemPaths;
   for (const auto& entry : fs::directory_iterator(stemsDir))
      if (entry.path().extension() == ".wav")
         stemPaths.push_back(entry.path());
   std::sort(stemPaths.begin(), stemPaths.end());

   // =========================================================================
   // H1b: External dry stems (16 EBU SQAM stems x 5 FFT sizes x 2 modes)
   // =========================================================================
   {
      std::ofstream csv(dataDir + "/h1-external-stems.csv");
      csv << "stem,fft_size,mode,snr_db,error_db,pass_95db\n";
      for (const auto& sp : stemPaths)
      {
         std::vector<float> sig;
         if (!ReadWavF32(sp.string(), sig)) { std::fprintf(stderr, "Failed reading %s\n", sp.c_str()); return 3; }
         const std::string name = sp.stem().string();
         for (int log2 = SpectralFieldEngine::kMinLog2; log2 <= SpectralFieldEngine::kMaxLog2; log2++)
         {
            const int N = 1 << log2;
            eng.SetSizeLog2(log2);
            eng.SetPhaseLocking(true);
            for (int m = 0; m < 2; m++)
            {
               const char* modeName = (m == 0) ? "vocoder" : "raw";
               const auto& prog = (m == 0) ? progVoc : progRaw;
               const auto& par = (m == 0) ? pVoc : pRaw;
               auto out = RunMono(eng, prog, par, sig);
               const double snr = ComputeSnrDb(sig, out, (size_t)N, sig.size() - (size_t)N);
               csv << name << "," << N << "," << modeName << ","
                   << std::fixed << snr << "," << (-snr) << "," << (snr >= 95.0 ? 1 : 0) << "\n";
            }
         }
      }
      std::printf("[H1b] Wrote %s/h1-external-stems.csv (%zu stems x 10)\n", dataDir.c_str(), stemPaths.size());
   }

   // =========================================================================
   // H2: Zero-alloc + Stereo CPU (8 shipped + 12 held-out spectral kernels)
   // =========================================================================
   {
      std::vector<KernelSpec> kernels = {
         // 8 shipped presets
         { "shipped", "Low-pass", "param float cutoff = 2000 [80, 18000]\nmag = if(freq < cutoff, mag, 0)\n" },
         { "shipped", "Gate", "param float thresh = 0.02 [0, 0.25]\nmag = if(mag > thresh, mag, 0)\n" },
         { "shipped", "Freeze", "param float hold = 0 [0, 1]\nstate float m = 0\nstate float f = 0\nm = if(hold > 0.5, m, mag)\nf = if(hold > 0.5, f, freq)\nmag = m\nfreq = f\n" },
         { "shipped", "Octave up", "mag = mag.at(bin / 2)\nfreq = freq.at(bin / 2) * 2\n" },
         { "shipped", "Freq shift", "param float shift = 200 [-2000, 2000]\nk = bin - shift / binhz\nmag = mag.at(k)\nfreq = freq.at(k) + shift\n" },
         { "shipped", "Flip", "k = bins - 1 - bin\nmag = mag.at(k)\nfreq = sr / 2 - freq.at(k)\n" },
         { "shipped", "Robot / whisper", "param float whisper = 0 [0, 1]\nphase = if(whisper > 0.5, rand() * 6.2831853, 0)\n" },
         { "shipped", "Cross-synth", "input bin audio B\nphase = B.phase\n" },
         // 12 held-out community-style spectral Field kernels
         { "heldout", "H01 Spectral Tilt EQ", "param float tilt = 0.5 [-1, 1]\nmag = mag * pow(max(freq, 20) / 1000, tilt)\n" },
         { "heldout", "H02 Spectral Comb", "param float spacing = 12 [2, 64]\nmag = mag * (0.5 + 0.5 * cos(6.2831853 * bin / spacing))\n" },
         { "heldout", "H03 Bin-Blur 5-tap", "mag = (mag.at(bin - 2) + mag.at(bin - 1) + mag + mag.at(bin + 1) + mag.at(bin + 2)) * 0.2\n" },
         { "heldout", "H04 Harmonic Exciter", "mag = mag + 0.35 * mag.at(bin / 2) + 0.15 * mag.at(bin / 3)\n" },
         { "heldout", "H05 Formant Warp", "param float warp = 1.25 [0.5, 2.0]\nk = bin / warp\nmag = mag.at(k)\nfreq = freq.at(k) * warp\n" },
         { "heldout", "H06 Spectral Compressor", "param float thr = 0.05 [0.005, 0.5]\nmag = if(mag > thr, thr + (mag - thr) * 0.25, mag)\n" },
         { "heldout", "H07 Spectral Delay", "param float fb = 0.65 [0, 0.95]\nstate float d = 0\nd = mag + fb * d\nmag = d\n" },
         { "heldout", "H08 Phase Scramble", "param float amt = 0.5 [0, 1]\nphase = phase + amt * (rand() - 0.5) * 6.2831853\n" },
         { "heldout", "H09 Octave Down", "mag = mag.at(bin * 2)\nfreq = freq.at(bin * 2) * 0.5\n" },
         { "heldout", "H10 Spectral Chorus", "k = bin + sin(bin * 0.1) * 1.5\nmag = 0.5 * (mag + mag.at(k))\n" },
         { "heldout", "H11 Dual Bandpass", "m1 = exp(-pow((freq - 800) / 250, 2))\nm2 = exp(-pow((freq - 3200) / 500, 2))\nmag = mag * max(m1, m2)\n" },
         { "heldout", "H12 Gate + Tilt + Blur", "m = (mag.at(bin - 1) + mag + mag.at(bin + 1)) * 0.3333\nmag = if(m > 0.01, m * pow(max(freq, 40) / 1000, 0.3), 0)\n" },
      };

      std::ofstream csv(dataDir + "/h2-heldout-cpu.csv");
      csv << "group,kernel,fft_size,allocs_200blk,median_us_per_512blk,cpu_pct_budget,pass_alloc,pass_cpu_25pct\n";

      // Stereo 512-sample noise block
      std::vector<float> blkL(kBlock), blkR(kBlock), blkB(kBlock);
      Lcg rng;
      for (int i = 0; i < kBlock; i++) { blkL[i] = 0.4f * rng.Next(); blkR[i] = 0.4f * rng.Next(); blkB[i] = 0.3f * rng.Next(); }

      for (const auto& ks : kernels)
      {
         Field::SampleProgram prog;
         std::vector<float> par;
         if (!CompileKernel(ks.code, prog, par)) return 4;
         const float* p = par.empty() ? nullptr : par.data();

         for (int log2 : { 11, 13 }) // 2048, 8192
         {
            const int N = 1 << log2;
            eng.SetSizeLog2(log2);
            eng.SetPhaseLocking(true);
            eng.Reset();

            // Warmup 20 stereo blocks
            volatile float sink = 0.0f;
            for (int b = 0; b < 20; b++)
               for (int i = 0; i < kBlock; i++)
               {
                  sink += eng.Process(0, blkL[i], blkB[i], &prog, p);
                  sink += eng.Process(1, blkR[i], blkB[i], &prog, p);
               }

            // Allocation check over 200 stereo blocks
            size_t allocDelta = 0;
#if defined(__APPLE__)
            malloc_statistics_t st0{}, st1{};
            malloc_zone_statistics(malloc_default_zone(), &st0);
#endif
            for (int b = 0; b < 200; b++)
               for (int i = 0; i < kBlock; i++)
               {
                  sink += eng.Process(0, blkL[i], blkB[i], &prog, p);
                  sink += eng.Process(1, blkR[i], blkB[i], &prog, p);
               }
#if defined(__APPLE__)
            malloc_zone_statistics(malloc_default_zone(), &st1);
            allocDelta = (st1.blocks_in_use > st0.blocks_in_use) ? (st1.blocks_in_use - st0.blocks_in_use) : 0;
#endif
            // Timing: median of 5 runs of 200 stereo blocks
            std::vector<double> usRuns;
            for (int r = 0; r < 5; r++)
            {
               auto t0 = std::chrono::steady_clock::now();
               for (int b = 0; b < 200; b++)
                  for (int i = 0; i < kBlock; i++)
                  {
                     sink += eng.Process(0, blkL[i], blkB[i], &prog, p);
                     sink += eng.Process(1, blkR[i], blkB[i], &prog, p);
                  }
               auto t1 = std::chrono::steady_clock::now();
               double us = std::chrono::duration<double, std::micro>(t1 - t0).count() / 200.0;
               usRuns.push_back(us);
            }
            (void)sink;
            std::sort(usRuns.begin(), usRuns.end());
            const double medUs = usRuns[2];
            const double budgetUs = 1000000.0 * (double)kBlock / kSr; // 10666.67 us
            const double pct = 100.0 * medUs / budgetUs;

            csv << ks.group << ",\"" << ks.name << "\"," << N << "," << allocDelta << ","
                << std::fixed << medUs << "," << pct << ","
                << (allocDelta == 0 ? 1 : 0) << "," << (pct < 25.0 ? 1 : 0) << "\n";
         }
      }
      std::printf("[H2] Wrote %s/h2-heldout-cpu.csv (%zu kernels x 2 sizes)\n", dataDir.c_str(), kernels.size());
   }

   // =========================================================================
   // H3: Identity phase-locking ablation on 16 external stems (Octave up, N=2048)
   // =========================================================================
   {
      std::ofstream csv(dataDir + "/h3-phase-locking.csv");
      csv << "stem,fft_size,flux_r_locked,flux_r_raw,diff_locked_minus_raw\n";
      eng.SetSizeLog2(11); // 2048
      for (const auto& sp : stemPaths)
      {
         std::vector<float> sig;
         if (!ReadWavF32(sp.string(), sig)) return 5;
         const std::string name = sp.stem().string();

         eng.SetPhaseLocking(true);
         auto outLocked = RunMono(eng, progOct, pOct, sig);

         eng.SetPhaseLocking(false);
         auto outRaw = RunMono(eng, progOct, pOct, sig);

         if (!audioDir.empty() && (name == "27_castanets" || name == "28_side_drum" || name == "40_harpsichord"))
         {
            WriteWavF32(audioDir + "/" + name + "_oct_locked.wav", outLocked);
            WriteWavF32(audioDir + "/" + name + "_oct_raw.wav", outRaw);
         }

         auto fDry = SpectralFlux(sig);
         auto fLock = SpectralFlux(outLocked);
         auto fRaw = SpectralFlux(outRaw);
         const double rLock = PearsonR(fDry, fLock);
         const double rRaw = PearsonR(fDry, fRaw);
         csv << name << ",2048," << std::fixed << rLock << "," << rRaw << "," << (rLock - rRaw) << "\n";
      }
      std::printf("[H3] Wrote %s/h3-phase-locking.csv (%zu stems)\n", dataDir.c_str(), stemPaths.size());
   }

   return 0;
}
