// Priority #5 self-test (INFINITE_AUDIODAEMONTEST=1):
//   (1) MR-STFT loss sanity: identical signal gives loss ~0, shifted low-pass
//       cutoff gives strictly positive loss proportional to distance.
//   (2) Closed-loop timbre-matching convergence: render a target buffer from a
//       patch with hidden params (Audio Filter freq=1800 Hz, Drive drive=18 dB),
//       reset to a poor initial guess (freq=300 Hz, drive=2 dB), optimize for
//       35 iterations in-process via OfflineGraph + MR-STFT, verify
//       best_loss < initial_loss * 0.25.
//   (3) Mix-target convergence: optimize Audio Filter freq + Audio Gain gainDb
//       to hit target spectral_centroid_hz and integrated_lufs, verify strong
//       convergence.
//   (4) Patch-text override preservation helper updates target params cleanly.
#include "app/AppShared.h"
#include "app/AudioDaemon.h"
#include "audio/AudioOptimizer.h"
#include "core/AudioSummary.h"
#include "core/HeadlessJob.h"
#include "core/Patch.h"
#include "core/PatchSchema.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace
{
   void MakeSawSignal(std::vector<float>& L, std::vector<float>& R, int frames, double sr, double freqHz)
   {
      L.assign((size_t)frames, 0.0f);
      R.assign((size_t)frames, 0.0f);
      double ph = 0.0;
      const double inc = freqHz / sr;
      for (int i = 0; i < frames; i++)
      {
         const float s = (float)((2.0 * ph - 1.0) * 0.35);
         L[(size_t)i] = s;
         R[(size_t)i] = s;
         ph += inc;
         if (ph >= 1.0)
            ph -= 1.0;
      }
   }

   void ApplyOnePoleLp(const std::vector<float>& in, std::vector<float>& out, double sr, double cutoffHz)
   {
      out.assign(in.size(), 0.0f);
      const double a = std::exp(-2.0 * M_PI * cutoffHz / sr);
      double y = 0.0;
      for (size_t i = 0; i < in.size(); i++)
      {
         y = (1.0 - a) * (double)in[i] + a * y;
         out[i] = (float)y;
      }
   }

   std::string MakeFilterDrivePatchText(double freqHz, double driveDb, double gainDb = 0.0)
   {
      char buf[1024];
      std::snprintf(buf, sizeof(buf),
         "infinite-patch 1\n"
         "node 1 Synths Oscillator\n"
         "  id osc\n"
         "  f frequency 110\n"
         "  i waveform 2\n"
         "end\n"
         "node 2 AudioEffects Audio Filter\n"
         "  id flt\n"
         "  i type 1\n"
         "  f freq %.6g\n"
         "  f q 1.2\n"
         "  f mix 1\n"
         "end\n"
         "node 3 AudioEffects Drive\n"
         "  id drv\n"
         "  f drive %.6g\n"
         "  f output %.6g\n"
         "  f mix 1\n"
         "end\n"
         "node 4 Utility Audio Out\n"
         "  id out\n"
         "end\n"
         "aud flt 0 osc\n"
         "aud drv 0 flt\n"
         "aud out 0 drv\n",
         freqHz, driveDb, gainDb);
      return buf;
   }

   AudioSummary::Result Summarize(const std::vector<float>& L, const std::vector<float>& R, double sr)
   {
      AudioSummary::Analyzer an(sr, false);
      const int total = (int)std::min(L.size(), R.size());
      for (int pos = 0; pos < total; pos += 1024)
         an.Push(L.data() + pos, R.data() + pos, std::min(1024, total - pos));
      return an.Finish();
   }
}

namespace app
{
int RunAudioDaemonTest()
{
   static constexpr double kSr = 48000.0;
   bool allOk = true;
   auto checkTrue = [&](const char* name, bool ok, const std::string& detail = {}) {
      std::printf("  [%s] %s%s%s\n", ok ? "OK" : "FAIL", name, detail.empty() ? "" : ": ", detail.c_str());
      allOk &= ok;
   };

   std::printf("AUDIODAEMONTEST: starting (Priority #5)\n");

   // ------------------------------------------------------------------ 1
   // MR-STFT loss sanity
   {
      const int frames = 24000; // 0.5 s
      std::vector<float> dryL, dryR, lp1800, lp900, lp250;
      MakeSawSignal(dryL, dryR, frames, kSr, 110.0);
      ApplyOnePoleLp(dryL, lp1800, kSr, 1800.0);
      ApplyOnePoleLp(dryL, lp900, kSr, 900.0);
      ApplyOnePoleLp(dryL, lp250, kSr, 250.0);

      const double lossSame = AudioOptimizer::MrStftLoss(lp1800.data(), lp1800.data(), frames,
                                                         lp1800.data(), lp1800.data(), frames, kSr);
      const double lossNear = AudioOptimizer::MrStftLoss(lp900.data(), lp900.data(), frames,
                                                         lp1800.data(), lp1800.data(), frames, kSr);
      const double lossFar = AudioOptimizer::MrStftLoss(lp250.data(), lp250.data(), frames,
                                                        lp1800.data(), lp1800.data(), frames, kSr);

      checkTrue("1a MR-STFT identical signal ~ 0", lossSame < 1e-6, "loss=" + std::to_string(lossSame));
      checkTrue("1b MR-STFT shifted cutoff > 0", lossNear > 0.05, "loss=" + std::to_string(lossNear));
      checkTrue("1c MR-STFT monotonic with cutoff distance", lossFar > lossNear,
                "near=" + std::to_string(lossNear) + " far=" + std::to_string(lossFar));
   }

   // ------------------------------------------------------------------ 2
   // Closed-loop timbre-matching convergence (Audio Filter freq + Drive drive)
   {
      const std::string targetText = MakeFilterDrivePatchText(1800.0, 18.0, 0.0);
      const std::string initText = MakeFilterDrivePatchText(300.0, 2.0, 0.0);

      Patch::Data targetPatch, basePatch;
      std::string err;
      bool parsed = Patch::ReadText(targetText, targetPatch, err) &&
                    Patch::ReadText(initText, basePatch, err);
      if (parsed)
      {
         PatchSchema::Env env;
         env.schema = [](const std::string&) -> const PatchSchema::TypeSchema* { return nullptr; };
         std::vector<Headless::Issue> errs1, errs2;
         PatchSchema::Resolve(targetPatch, env, errs1);
         PatchSchema::Resolve(basePatch, env, errs2);
         if (!errs1.empty() || !errs2.empty())
         {
            parsed = false;
            err = !errs1.empty() ? errs1.front().message : errs2.front().message;
         }
      }
      checkTrue("2a parsed target and init patches", parsed, err);

      if (parsed)
      {
         const double dur = 0.5;
         std::vector<float> tgtL, tgtR;
         const bool okTgt = RenderPatchOffline(targetPatch, "", kSr, 0.0, dur, 0.0, tgtL, tgtR, err);
         checkTrue("2b rendered target patch offline", okTgt && !tgtL.empty(), err);

         if (okTgt)
         {
            const AudioSummary::Result tgtSum = Summarize(tgtL, tgtR, kSr);
            checkTrue("2c target patch produces audible audio", tgtSum.silenceRatio < 0.5,
                      "lufs=" + std::to_string(tgtSum.integratedLufs) +
                      " silence=" + std::to_string(tgtSum.silenceRatio));

            std::vector<AudioOptimizer::KnobSpec> knobs(2);
            knobs[0].node = 2; knobs[0].nodeRef = "2"; knobs[0].param = "freq";
            knobs[0].lo = 80.0; knobs[0].hi = 8000.0; knobs[0].init = 300.0;
            knobs[1].node = 3; knobs[1].nodeRef = "3"; knobs[1].param = "drive";
            knobs[1].lo = 0.0; knobs[1].hi = 36.0; knobs[1].init = 2.0;

            std::vector<float> candL, candR;
            auto evalFn = [&](const std::vector<double>& vals) -> double {
               Patch::Data cand = basePatch;
               std::vector<DaemonKnobOverride> ovs = {
                  { 2, "2", "freq", vals[0] },
                  { 3, "3", "drive", vals[1] }
               };
               std::string e;
               if (!ApplyDaemonOverrides(cand, ovs, e))
                  return 1000.0;
               if (!RenderPatchOffline(cand, "", kSr, 0.0, dur, 0.0, candL, candR, e))
                  return 1000.0;
               return AudioOptimizer::MrStftLoss(candL.data(), candR.data(), (int)candL.size(),
                                                 tgtL.data(), tgtR.data(), (int)tgtL.size(), kSr);
            };

            const AudioOptimizer::OptimizeResult opt = AudioOptimizer::OptimizeBlackBox(knobs, 35, evalFn);
            char detail[256];
            std::snprintf(detail, sizeof(detail),
                          "init=%.4f best=%.4f ratio=%.4f evals=%d freq=%.1fHz drive=%.2fdB",
                          opt.initialLoss, opt.bestLoss, opt.improvementRatio, opt.evaluations,
                          opt.bestValues[0], opt.bestValues[1]);
            checkTrue("2d timbre optimizer converges (< 0.25x initial loss)",
                      opt.initialLoss > 0.05 && opt.bestLoss < opt.initialLoss * 0.25, detail);

            // ---------------------------------------------------------- 3
            // Mix-target convergence (spectral_centroid_hz + integrated_lufs)
            // Target is computed from basePatch at (freq=2400 Hz, output=-8 dB)
            // so both metrics are strictly reachable by optimizing freq & output.
            AudioOptimizer::MetricTarget mt;
            {
               Patch::Data mixTgtPatch = basePatch;
               std::vector<DaemonKnobOverride> mixTgtOvs = {
                  { 2, "2", "freq", 2400.0 },
                  { 3, "3", "output", -8.0 }
               };
               std::vector<float> mtL, mtR;
               std::string mtErr;
               if (ApplyDaemonOverrides(mixTgtPatch, mixTgtOvs, mtErr) &&
                   RenderPatchOffline(mixTgtPatch, "", kSr, 0.0, dur, 0.0, mtL, mtR, mtErr))
               {
                  const AudioSummary::Result mtSum = Summarize(mtL, mtR, kSr);
                  mt.spectralCentroidHz = mtSum.spectralCentroidHz;
                  mt.integratedLufs = mtSum.integratedLufs;
               }
            }

            std::vector<AudioOptimizer::KnobSpec> mixKnobs(2);
            mixKnobs[0].node = 2; mixKnobs[0].nodeRef = "2"; mixKnobs[0].param = "freq";
            mixKnobs[0].lo = 150.0; mixKnobs[0].hi = 8000.0; mixKnobs[0].init = 300.0;
            mixKnobs[1].node = 3; mixKnobs[1].nodeRef = "3"; mixKnobs[1].param = "output";
            mixKnobs[1].lo = -24.0; mixKnobs[1].hi = 12.0; mixKnobs[1].init = -18.0;

            auto mixEvalFn = [&](const std::vector<double>& vals) -> double {
               Patch::Data cand = basePatch;
               std::vector<DaemonKnobOverride> ovs = {
                  { 2, "2", "freq", vals[0] },
                  { 3, "3", "output", vals[1] }
               };
               std::string e;
               if (!ApplyDaemonOverrides(cand, ovs, e))
                  return 1000.0;
               if (!RenderPatchOffline(cand, "", kSr, 0.0, dur, 0.0, candL, candR, e))
                  return 1000.0;
               const AudioSummary::Result s = Summarize(candL, candR, kSr);
               return AudioOptimizer::MetricTargetLoss(s, mt);
            };

            const AudioOptimizer::OptimizeResult mixOpt = AudioOptimizer::OptimizeBlackBox(mixKnobs, 35, mixEvalFn);
            char mixDetail[256];
            std::snprintf(mixDetail, sizeof(mixDetail),
                          "tgtCent=%.1fHz init=%.4f best=%.4f ratio=%.4f evals=%d freq=%.1fHz out=%.2fdB",
                          mt.spectralCentroidHz, mixOpt.initialLoss, mixOpt.bestLoss, mixOpt.improvementRatio,
                          mixOpt.evaluations, mixOpt.bestValues[0], mixOpt.bestValues[1]);
            checkTrue("3a mix-target optimizer converges (< 0.25x initial loss)",
                      mixOpt.initialLoss > 0.1 && mixOpt.bestLoss < mixOpt.initialLoss * 0.25, mixDetail);

            // ---------------------------------------------------------- 4
            // Patch text override writer preserves comments/structure and updates target param
            const std::vector<DaemonKnobOverride> bestOvs = {
               { 2, "2", "freq", opt.bestValues[0] },
               { 3, "3", "drive", opt.bestValues[1] }
            };
            const std::string patched = ApplyOverridesToPatchText(initText, basePatch, bestOvs);
            Patch::Data reloaded;
            const bool reloadOk = Patch::ReadText(patched, reloaded, err);
            bool foundFreq = false;
            for (const auto& nr : reloaded.nodes)
               if (nr.index == 2)
                  for (const auto& kv : nr.params)
                     if (kv.first == "freq" || kv.first == "f freq")
                        foundFreq = std::fabs(std::strtod(kv.second.c_str(), nullptr) - opt.bestValues[0]) < 1e-3;
            checkTrue("4a out_patch text updater round-trips winning knobs", reloadOk && foundFreq, err);
         }
      }
   }

   std::printf("AUDIODAEMONTEST: %s\n", allOk ? "PASS" : "FAIL");
   return allOk ? 0 : 1;
}
} // namespace app
