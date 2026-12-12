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
#include <cmath>
#include <cstring>
#include <functional>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "app/AppShared.h"
#include "core/BenchReport.h"
#include "nodes/Scene2DNode.h"
#include "core/INode.h"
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

// ---- Effect-stack bench (INFINITE_VIEW2DFXBENCH=<W>x<H>, default 1920x1080) ------------------------------------
// A layer carrying a stack of 1, 3, 5 and 8 effects (Naman's stack first: Gaussian Blur, White Balance, Dither,
// Oil Paint, Crystallize; then Hue/Saturation, Facet, Vibrance) over a background layer, each count timed with the
// effect cache off (how it was) and on. Median ms of one composite, GPU finished, for:
//   other       a layer under it changes every frame (playback, an animated node layer)
//   drag_last   the last effect's control dragged
//   drag_first  the first effect's control dragged
//   move        the layer with the effects moved (its stack has to rerun either way)
// Also checks the picture with the cache on matches the one drawn with it off (max channel difference).
// Prints one BENCH_JSON row (bench "B2DFX"); exits 1 when the pictures differ or nothing drew.
namespace
{
   struct NudgeFirstFloat : ParamVisitor
   {
      float scale = 1.0f;
      bool done = false;
      void Float(const char* name, float& v) override
      {
         if (done || std::strcmp(name, "linear") == 0)
            return;
         v *= scale;
         done = true;
      }
      void Int(const char*, int&) override {}
      void Bool(const char*, bool&) override {}
      void Text(const char*, std::string&) override {}
      void Color(const char*, float*) override {}
   };

   double MaxDiff(const std::vector<float>& a, const std::vector<float>& b)
   {
      if (a.size() != b.size() || a.empty())
         return 1e9;
      double m = 0.0;
      for (size_t i = 0; i < a.size(); i++)
         m = std::max(m, (double)std::fabs(a[i] - b[i]));
      return m;
   }

   std::vector<float> ReadOut(Scene2DNode& n)
   {
      const int w = n.GetOutputWidth(), h = n.GetOutputHeight();
      std::vector<float> px((size_t)w * h * 4);
      glBindTexture(GL_TEXTURE_2D, n.GetOutputTexture());
      glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, px.data());
      glBindTexture(GL_TEXTURE_2D, 0);
      return px;
   }
}

namespace app
{
int RunView2DFxBench(const char* spec)
{
   int W = 1920, H = 1080;
   if (spec != nullptr && spec[0] != '\0' && spec[0] != '1')
      if (sscanf(spec, "%dx%d", &W, &H) != 2)
         printf("B2DFX: spec \"%s\" is not WxH; using what parsed\n", spec);
   W = std::clamp(W, 64, 8192);
   H = std::clamp(H, 64, 8192);
   int frame = 0;
   bool ok = true;

   // The eight effects, in stack order: node filters by factory name, native adjustments by type.
   struct Spec { const char* node; int native; const char* label; };
   const Spec kSpecs[8] = {
      { "gaussianblur", -1, "Gaussian Blur" },  { nullptr, Scene2DNode::kAdjWhiteBalance, "White Balance" },
      { nullptr, Scene2DNode::kAdjDither, "Dither" }, { "oil paint", -1, "Oil Paint" },
      { "crystallize", -1, "Crystallize" },     { nullptr, Scene2DNode::kAdjHue, "Hue/Saturation" },
      { "facet", -1, "Facet" },                 { nullptr, Scene2DNode::kAdjVibrance, "Vibrance" } };

   Scene2DNode pic;
   pic.Layers();
   pic.Doc().w = W;
   pic.Doc().h = H;
   pic.Doc().background = 0;
   pic.Commit();
   const int below = pic.AddFileLayer(0, "below", 0, 0, W, H, LayerPixels(3, W, H));
   const int fx = pic.AddFileLayer(0, "effects", W / 8, H / 8, W * 3 / 4, H * 3 / 4, LayerPixels(11, W * 3 / 4, H * 3 / 4));
   pic.Commit();

   std::vector<int> spawned;
   std::vector<INode*> nodes(8, nullptr);
   std::vector<Scene2DNode::Effect> effects;
   for (int i = 0; i < 8; i++)
   {
      Scene2DNode::Effect e;
      e.entry = kSpecs[i].label;
      if (kSpecs[i].node != nullptr)
      {
         GraphNode* gn = SpawnNode(kSpecs[i].node, "Effects", 0.0f, 1400.0f + 120.0f * (float)i);
         if (gn == nullptr)
         {
            printf("B2DFX: could not spawn %s\n", kSpecs[i].node);
            ok = false;
            continue;
         }
         e.uid = gn->uid;
         nodes[(size_t)i] = gn->node.get();
         spawned.push_back(gn->index);
      }
      else
      {
         e.adjType = kSpecs[i].native;
         e.adjAmt = Scene2DNode::AdjDefault(e.adjType);
         e.adjP = Scene2DNode::AdjParamDefault(e.adjType);
         if (e.adjType == Scene2DNode::kAdjWhiteBalance && !e.adjP.empty())
            e.adjP[0] = 0.3f;   // warmer, so it does something
      }
      effects.push_back(e);
   }

   // One scenario's median composite time over `runs` frames, `change(k)` applied before each.
   auto timeIt = [&](const std::function<void(int)>& change, int runs = 9) -> double
   {
      std::vector<double> ms;
      for (int k = 0; k < runs + 2; k++)
      {
         change(k);
         auto t = Clock::now();
         Cook(pic, frame);
         const double d = MsSince(t);
         if (k >= 2)
            ms.push_back(d);   // two warm-up frames: shaders built, caches filled
      }
      std::sort(ms.begin(), ms.end());
      return ms[ms.size() / 2];
   };
   auto nudge = [&](size_t i, int k)
   {
      Scene2DNode::Layer* l = pic.FindLayer(fx);
      if (l == nullptr || i >= l->effects.size())
         return;
      Scene2DNode::Effect& e = l->effects[i];
      if (e.uid != 0)
      {
         if (INode* node = nodes[i])
         {
            NudgeFirstFloat v;
            v.scale = k % 2 == 0 ? 1.15f : 1.0f / 1.15f;
            node->VisitParams(v);
         }
      }
      else
      {
         e.adjAmt += k % 2 == 0 ? 0.05f : -0.05f;
         pic.Commit();
      }
   };

   nlohmann::json counts = nlohmann::json::object();
   double worstDiff = 0.0;
   for (int count : { 1, 3, 5, 8 })
   {
      if (Scene2DNode::Layer* l = pic.FindLayer(fx))
         l->effects.assign(effects.begin(), effects.begin() + std::min<size_t>((size_t)count, effects.size()));
      pic.Commit();
      HideEffectNodes(pic);
      nlohmann::json arms = nlohmann::json::object();
      for (bool cacheOn : { false, true })
      {
         Scene2DNode::sEffCache = cacheOn;
         Cook(pic, frame);
         const unsigned long long runs0 = pic.mEffRuns;
         nlohmann::json row;
         row["other"] = timeIt([&](int k)
         {
            if (Scene2DNode::Layer* b = pic.FindLayer(below))
               b->opacity = k % 2 == 0 ? 0.9f : 1.0f;
            pic.Commit();
         });
         row["drag_last"] = timeIt([&](int k) { nudge((size_t)count - 1, k); });
         row["drag_first"] = timeIt([&](int k) { nudge(0, k); });
         row["move"] = timeIt([&](int k)
         {
            if (Scene2DNode::Layer* l = pic.FindLayer(fx))
               l->x += k % 2 == 0 ? 4.0f : -4.0f;
            pic.Commit();
         });
         row["effects_run"] = (double)(pic.mEffRuns - runs0);
         arms[cacheOn ? "cache_on" : "cache_off"] = row;
      }
      // Same state, drawn fresh with the cache off and kept with it on (after a drag, so the pivot path is used).
      nudge((size_t)count - 1, 0);
      Scene2DNode::sEffCache = true;
      Cook(pic, frame);
      if (Scene2DNode::Layer* b = pic.FindLayer(below))
         b->opacity = 0.8f;
      pic.Commit();
      Cook(pic, frame);
      const std::vector<float> kept = ReadOut(pic);
      Scene2DNode::sEffCache = false;
      if (Scene2DNode::Layer* b = pic.FindLayer(below))
         b->opacity = 0.81f;
      pic.Commit();
      Cook(pic, frame);
      if (Scene2DNode::Layer* b = pic.FindLayer(below))
         b->opacity = 0.8f;
      pic.Commit();
      Cook(pic, frame);
      const std::vector<float> fresh = ReadOut(pic);
      const double diff = MaxDiff(kept, fresh);
      worstDiff = std::max(worstDiff, diff);
      arms["max_diff"] = diff;
      counts[std::to_string(count)] = arms;
      printf("B2DFX %d effects: other %.1f -> %.1f ms, drag_last %.1f -> %.1f ms, drag_first %.1f -> %.1f ms, move %.1f -> %.1f ms, diff %.5f\n",
             count, (double)arms["cache_off"]["other"], (double)arms["cache_on"]["other"],
             (double)arms["cache_off"]["drag_last"], (double)arms["cache_on"]["drag_last"],
             (double)arms["cache_off"]["drag_first"], (double)arms["cache_on"]["drag_first"],
             (double)arms["cache_off"]["move"], (double)arms["cache_on"]["move"], diff);
   }
   Scene2DNode::sEffCache = true;
   ok = ok && pic.GetOutputTexture() != 0 && worstDiff <= 1.0 / 255.0;

   std::sort(spawned.begin(), spawned.end(), std::greater<int>());
   for (int idx : spawned)
      RemoveNodeByIndex(idx);

   nlohmann::json j;
   j["bench"] = "B2DFX";
   j["variant"] = "w=" + std::to_string(W) + ",h=" + std::to_string(H);
   j["counts"] = counts;
   j["max_diff"] = worstDiff;
   j["ok"] = ok;
   printf("BENCH_JSON %s\n", j.dump().c_str());
   fflush(stdout);
   return ok ? 0 : 1;
}
}   // namespace app
