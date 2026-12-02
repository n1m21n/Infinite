// 2D heavy-document bench (INFINITE_VIEW2DBENCH=<W>x<H>,<layers>, default 4096x4096,20; 8192x8192,50 is the
// Photoshop-scale case, needs a 16 GB+ machine).
//
// Builds one Scene 2D document of <layers> pixel layers (every fifth one covers the
// whole canvas, the rest a quarter of it; each a gradient of its own with a noisy
// patch so the tile store cannot dedupe it away), then measures what a Photoshop /
// Affinity user feels on a heavy file:
//   build_ms          cutting every layer into tiles
//   first_cook_ms     the first full composite
//   recook_ms         median recomposite after one layer's opacity changes (5 runs)
//   undo_ms           back to the earlier save text, then composite
//   save_ms / load_ms the save text out, and a fresh node from it plus a composite
//   footprint_*_mb    OS-charged process memory at start, after build, after the first
//                     composite (one document) and at the end (two documents)
//   gpu_*_mb          GPU memory the tracker has recorded, with its breakdown
// It prints one BENCH_JSON row (bench "B2D") and exits 0, or 1 when a sanity check
// fails (no output texture, or the loaded copy has a different layer count).
// The RAM budget gate lives in scripts/bench/b2d_gate.py; timings are reported,
// gated only off CI (CI's software GL makes wall clock meaningless).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "app/AppShared.h"
#include "core/BenchReport.h"
#include "nodes/Scene2DNode.h"
#include "gl3.h"
#include "json.hpp"

namespace
{
   using Clock = std::chrono::steady_clock;
   double MsSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

   void Cook(Scene2DNode& n, int& frame)
   {
      n.CookIfNeeded(++frame);
      glFinish();
   }

   // A layer's pixels: a two-colour diagonal gradient seeded by its index, and a
   // 512px patch of hashed noise (incompressible, so its tiles are real).
   std::vector<uint8_t> LayerPixels(int index, int w, int h)
   {
      std::vector<uint8_t> px((size_t)w * h * 4);
      const int r0 = (index * 53) & 255, g0 = (index * 97) & 255, b0 = (index * 193) & 255;
      const int nx = (index * 211) % std::max(1, w - 512), ny = (index * 157) % std::max(1, h - 512);
      for (int y = 0; y < h; y++)
      {
         uint8_t* row = px.data() + (size_t)y * w * 4;
         for (int x = 0; x < w; x++)
         {
            const int t = (int)(((long long)(x + y) * 255) / (w + h));
            uint8_t* p = row + (size_t)x * 4;
            p[0] = (uint8_t)((r0 + t) & 255);
            p[1] = (uint8_t)((g0 + 255 - t) & 255);
            p[2] = (uint8_t)((b0 + t / 2) & 255);
            p[3] = 255;
            if (x >= nx && x < nx + 512 && y >= ny && y < ny + 512)
            {
               unsigned int s = (unsigned int)(x * 73856093u) ^ (unsigned int)(y * 19349663u) ^ (unsigned int)(index * 83492791u);
               s ^= s >> 13; s *= 0x5bd1e995u; s ^= s >> 15;
               p[0] = (uint8_t)s; p[1] = (uint8_t)(s >> 8); p[2] = (uint8_t)(s >> 16);
            }
         }
      }
      return px;
   }
}

namespace app
{
int RunView2DBench(const char* spec)
{
   int W = 4096, H = 4096, N = 20;
   if (spec != nullptr && spec[0] != '\0' && spec[0] != '1')
      if (sscanf(spec, "%dx%d,%d", &W, &H, &N) != 3)
         printf("B2D: spec \"%s\" is not WxH,layers; using what parsed\n", spec);
   W = std::clamp(W, 64, 32768);
   H = std::clamp(H, 64, 32768);
   N = std::clamp(N, 1, 1000);
   int frame = 0;
   bool ok = true;

   const double footStart = Bench::ProcessFootprintMb();
   Scene2DNode pic;
   pic.Layers();
   pic.Doc().w = W;
   pic.Doc().h = H;
   pic.Doc().background = 1;
   pic.Commit();

   auto t = Clock::now();
   for (int i = 0; i < N; i++)
   {
      const bool full = i % 5 == 0;
      const int lw = full ? W : W / 2, lh = full ? H : H / 2;
      const int lx = full ? 0 : (i * 389) % (W - lw + 1), ly = full ? 0 : (i * 277) % (H - lh + 1);
      const std::vector<uint8_t> px = LayerPixels(i, lw, lh);
      pic.AddFileLayer(0, "layer " + std::to_string(i + 1), lx, ly, lw, lh, px);
   }
   for (auto& l : pic.Layers())
      l.opacity = 0.85f;
   pic.Commit();
   const double buildMs = MsSince(t);
   const double footBuilt = Bench::ProcessFootprintMb();

   t = Clock::now();
   Cook(pic, frame);
   const double firstCookMs = MsSince(t);
   ok = ok && pic.GetOutputTexture() != 0;
   const double footCooked = Bench::ProcessFootprintMb();
   const double gpuCooked = Bench::GpuMem::GetTotalMb();
   const nlohmann::json gpuBreak = Bench::GpuMem::GetBreakdown().ToJson();
   const std::string before = pic.DocText();

   std::vector<double> recooks;
   for (int k = 0; k < 5; k++)
   {
      pic.Layers()[(size_t)(N / 2)].opacity = k % 2 == 0 ? 0.4f : 0.7f;
      pic.Commit();
      t = Clock::now();
      Cook(pic, frame);
      recooks.push_back(MsSince(t));
   }
   std::sort(recooks.begin(), recooks.end());
   const double recookMs = recooks[recooks.size() / 2];

   t = Clock::now();
   pic.SetDocText(before);
   pic.Layers();
   Cook(pic, frame);
   const double undoMs = MsSince(t);

   t = Clock::now();
   const std::string saved = pic.DocText();
   const double saveMs = MsSince(t);
   double loadMs = 0.0;
   {
      t = Clock::now();
      Scene2DNode copy;
      copy.SetDocText(saved);
      ok = ok && (int)copy.Layers().size() == N;
      Cook(copy, frame);
      loadMs = MsSince(t);
      ok = ok && copy.GetOutputTexture() != 0;
   }
   const double footEnd = Bench::ProcessFootprintMb();
   const double gpuMb = Bench::GpuMem::GetTotalMb();

   nlohmann::json j;
   j["bench"] = "B2D";
   j["variant"] = "w=" + std::to_string(W) + ",h=" + std::to_string(H) + ",layers=" + std::to_string(N);
   j["timings_ms"] = { { "build", buildMs }, { "first_cook", firstCookMs }, { "recook", recookMs },
                       { "undo", undoMs }, { "save", saveMs }, { "load", loadMs } };
   j["mem"] = { { "footprint_start_mb", footStart }, { "footprint_built_mb", footBuilt },
                { "footprint_cooked_mb", footCooked }, { "gpu_cooked_mb", gpuCooked }, { "gpu_cooked_breakdown", gpuBreak },
                { "footprint_mb", footEnd }, { "gpu_est_mb", gpuMb } };
   j["doc_text_kb"] = (double)saved.size() / 1024.0;
   j["ok"] = ok;
   printf("BENCH_JSON %s\n", j.dump().c_str());
   fflush(stdout);
   return ok ? 0 : 1;
}
}   // namespace app
