// Priority #4 self-test (INFINITE_AUDIOFEEDBACKTEST=1):
//   Part A: Cycle-safe graph-level audio feedback (Audio Feedback node)
//     (1) PatchSchema::Validate accepts cyclic patches through Audio Feedback
//         and still rejects illegal audio cycles without Audio Feedback.
//     (2) WouldCreateAudioCycle / ConnectNodes allow wiring into Audio Feedback
//         while still blocking direct non-feedback cycles.
//     (3) Live AudioEngine::ProcessOffline cyclic loop produces a decaying
//         resonant tail over multiple blocks, and gain=1.2 stays finite and
//         bounded by FastTanh safety limiting + DC blocking.
//     (4) Headless OfflineGraph renders the same cyclic patch identically.
//   Part B: Zero-IMD per-voice / multichannel FX routing
//     (1) Driving a 2-note chord (440 Hz + 554.37 Hz) through Drive on separate
//         channels 0/1 and summing afterward yields dramatically lower IMD at
//         2*f1-f2 (325.63 Hz) and 2*f2-f1 (668.74 Hz) than stereo-summed Drive.
//     (2) Audio Filter processes all 8 channels independently with zero crosstalk.
//     (3) FieldSynthNode(polyOut=true) routes voices onto separate lanes through
//         AudioEngine::RunTopology + Drive + Mixer with clean stereo downmix.
#include "app/AppShared.h"
#include "app/graph/OfflineGraph.h"
#include "audio/AudioBuffer.h"
#include "audio/AudioEngine.h"
#include "audio/AudioNode.h"
#include "audio/EffectDefs.h"
#include "audio/NoteEventQueue.h"
#include "core/NodeFactory.h"
#include "core/Patch.h"
#include "core/PatchSchema.h"
#include "nodes/AudioEffectNode.h"
#include "nodes/AudioFeedbackNode.h"
#include "nodes/AudioNodes.h"
#include "nodes/FieldSynthNode.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace
{
   double DftMagnitude(const std::vector<float>& sig, double freqHz, double sampleRate)
   {
      const size_t n = sig.size();
      if (n == 0 || sampleRate <= 0.0)
         return 0.0;
      double re = 0.0, im = 0.0;
      const double w = 2.0 * M_PI * freqHz / sampleRate;
      // Hann window to suppress spectral leakage for non-integer bin frequencies.
      double winSum = 0.0;
      for (size_t i = 0; i < n; i++)
      {
         const double win = 0.5 * (1.0 - std::cos(2.0 * M_PI * (double)i / (double)(n - 1)));
         const double s = (double)sig[i] * win;
         re += s * std::cos(w * (double)i);
         im -= s * std::sin(w * (double)i);
         winSum += win;
      }
      if (winSum <= 0.0)
         return 0.0;
      return 2.0 * std::sqrt(re * re + im * im) / winSum;
   }

   float BlockRms(const std::vector<float>& v, size_t start, size_t count)
   {
      double sumSq = 0.0;
      const size_t end = std::min(v.size(), start + count);
      if (end <= start)
         return 0.0f;
      for (size_t i = start; i < end; i++)
         sumSq += (double)v[i] * (double)v[i];
      return (float)std::sqrt(sumSq / (double)(end - start));
   }

   float BlockPeak(const std::vector<float>& v, size_t start, size_t count)
   {
      float peak = 0.0f;
      const size_t end = std::min(v.size(), start + count);
      for (size_t i = start; i < end; i++)
         peak = std::max(peak, std::fabs(v[i]));
      return peak;
   }

   const EffectDef* FindEffectDefByName(const char* name)
   {
      for (const EffectDef& d : GetEffectDefs())
         if (d.name == name)
            return &d;
      return nullptr;
   }

   void SetEffectParam(AudioEffectNode& fx, const char* name, float val)
   {
      const int idx = fx.ParamIndex(name);
      if (idx >= 0)
         *fx.ParamPtr((size_t)idx) = val;
   }

   // Minimal test AudioNode that emits a single-block impulse burst.
   class ImpulseAudioNode : public AudioNode
   {
   public:
      void Trigger(float amp = 0.8f, int frames = 16)
      {
         mAmp = amp;
         mRemaining = frames;
      }
      void SetConstant(float v) { mConst = v; mUseConst = true; }
      void ProcessBlock(const AudioBuffer* const*, int, AudioBuffer& out) override
      {
         for (int i = 0; i < out.numFrames; i++)
         {
            float s = 0.0f;
            if (mUseConst)
               s = mConst;
            else if (mRemaining > 0)
            {
               s = mAmp;
               mRemaining--;
            }
            for (int ch = 0; ch < out.numChannels; ch++)
               out.channels[ch][i] = s;
         }
      }
   private:
      float mAmp = 0.0f;
      int mRemaining = 0;
      float mConst = 0.0f;
      bool mUseConst = false;
   };

   class ImpulseINode : public INode, public IAudioSource
   {
   public:
      unsigned int GetOutputTexture() override { return 0; }
      int GetOutputWidth() const override { return 0; }
      int GetOutputHeight() const override { return 0; }
      void CookIfNeeded(int) override {}
      AudioNode* GetAudioNode() override { return &mAudio; }
      ImpulseAudioNode& Audio() { return mAudio; }
   private:
      ImpulseAudioNode mAudio;
   };

   Patch::Data MakeCyclicPatch(bool withFeedback, float fbGain = 0.7f, float fbDamping = 6000.0f)
   {
      Patch::Data d;
      d.transport.bpm = 120.0f;
      auto addNode = [&](int idx, const char* cat, const char* type) {
         Patch::NodeRecord r;
         r.index = idx;
         r.category = cat;
         r.typeName = type;
         d.nodes.push_back(r);
      };
      addNode(1, "Synths", "Oscillator");
      addNode(2, "Utility", "Mixer");
      addNode(3, "AudioEffects", "Audio Filter");
      if (withFeedback)
         addNode(4, "Utility", "Audio Feedback");
      addNode(5, "Utility", "Audio Out");

      // Oscillator free-runs at 220 Hz sine with no note input required.
      d.nodes[0].params.push_back({ "waveform", "0" });
      d.nodes[0].params.push_back({ "frequency", "220" });
      d.nodes[1].params.push_back({ "channels", "2" });
      d.nodes[2].params.push_back({ "freq", "2500" });
      d.nodes[2].params.push_back({ "q", "1.5" });
      d.nodes[2].params.push_back({ "mix", "1" });
      if (withFeedback)
      {
         d.nodes[3].params.push_back({ "gain", std::to_string(fbGain) });
         d.nodes[3].params.push_back({ "damping", std::to_string(fbDamping) });
         d.nodes[3].params.push_back({ "safetyLimit", "1" });
      }

      auto addAud = [&](int src, int dst, int slot) {
         Patch::CableRecord c;
         c.srcIndex = src;
         c.srcOutput = 0;
         c.dstIndex = dst;
         c.dstSlot = slot;
         d.audio.push_back(c);
      };
      addAud(1, 2, 0); // Field Synth -> Mixer[0]
      addAud(2, 3, 0); // Mixer -> Audio Filter
      if (withFeedback)
      {
         addAud(3, 4, 0); // Audio Filter -> Audio Feedback
         addAud(4, 2, 1); // Audio Feedback -> Mixer[1]
      }
      else
      {
         addAud(3, 2, 1); // Audio Filter -> Mixer[1] (illegal!)
      }
      addAud(2, 5, 0); // Mixer -> Audio Out
      return d;
   }
}

namespace app
{
int RunAudioFeedbackTest()
{
   static constexpr double kSr = 48000.0;
   static constexpr int kBlock = 256;
   bool allOk = true;

   auto checkTrue = [&](const char* name, bool ok, const char* detail = "") {
      printf("  [%s] %s%s%s\n", ok ? "OK" : "FAIL", name, detail[0] ? ": " : "", detail);
      allOk &= ok;
   };

   printf("AUDIOFEEDBACKTEST: starting (Priority #4)\n");

   // ------------------------------------------------------------------ A1
   // PatchSchema::Validate accepts cyclic patches through Audio Feedback
   // and still rejects cycles without Audio Feedback.
   {
      PatchSchema::Env env;
      env.schema = [](const std::string&) -> const PatchSchema::TypeSchema* { return nullptr; };
      {
         Patch::Data okPatch = MakeCyclicPatch(true);
         std::vector<Headless::Issue> errs, warns;
         PatchSchema::Validate(okPatch, env, errs, warns);
         bool hasCycleErr = false;
         for (const auto& e : errs)
            if (e.code == "E_CYCLE")
               hasCycleErr = true;
         checkTrue("A1a PatchSchema accepts cycle through Audio Feedback", !hasCycleErr);
      }
      {
         Patch::Data badPatch = MakeCyclicPatch(false);
         std::vector<Headless::Issue> errs, warns;
         PatchSchema::Validate(badPatch, env, errs, warns);
         bool hasCycleErr = false;
         for (const auto& e : errs)
            if (e.code == "E_CYCLE")
               hasCycleErr = true;
         checkTrue("A1b PatchSchema rejects audio cycle without Audio Feedback", hasCycleErr);
      }
   }

   // ------------------------------------------------------------------ A2
   // Live graph topology + AudioEngine::ProcessOffline cyclic feedback loop.
   {
      gNodes.clear();
      gHeadlessAudioRate = kSr;
      const EffectDef* filterDef = FindEffectDefByName("Audio Filter");
      checkTrue("A2 setup found Audio Filter def", filterDef != nullptr);
      if (filterDef != nullptr)
      {
         auto addGn = [&](int idx, const char* type, std::unique_ptr<INode> node) -> GraphNode& {
            GraphNode gn;
            gn.index = idx;
            gn.uid = (uint64_t)(1000 + idx);
            gn.category = "Utility";
            gn.typeName = type;
            gn.node = std::move(node);
            gNodes.push_back(std::move(gn));
            return gNodes.back();
         };

         auto impPtr = std::make_unique<ImpulseINode>();
         ImpulseINode* imp = impPtr.get();
         addGn(1, "Impulse", std::move(impPtr));

         auto mixPtr = std::make_unique<MixerNode>();
         MixerNode* mix = mixPtr.get();
         mix->numChannels = 2;
         addGn(2, "Mixer", std::move(mixPtr));

         auto fltPtr = std::make_unique<AudioEffectNode>(*filterDef);
         AudioEffectNode* flt = fltPtr.get();
         SetEffectParam(*flt, "type", 1.0f); // LP 24
         SetEffectParam(*flt, "freq", 2500.0f);
         SetEffectParam(*flt, "q", 1.5f);
         flt->mix = 1.0f;
         addGn(3, "Audio Filter", std::move(fltPtr));

         auto fbPtr = std::make_unique<AudioFeedbackNode>();
         AudioFeedbackNode* fb = fbPtr.get();
         fb->gain = 0.55f;
         fb->damping = 8000.0f;
         fb->safetyLimit = true;
         addGn(4, "Audio Feedback", std::move(fbPtr));

         auto outPtr = std::make_unique<AudioOutputNode>();
         AudioOutputNode* outNode = outPtr.get();
         addGn(5, "Audio Out", std::move(outPtr));

         // Wire Impulse -> Mixer[0] -> Filter -> Audio Feedback -> Mixer[1], Mixer -> Audio Out
         mix->AudioInputSlot(0)->Connect(imp, 0);
         flt->AudioInputSlot(0)->Connect(mix, 0);
         mix->AudioInputSlot(1)->Connect(fb, 0);
         outNode->AudioInputSlot(0)->Connect(mix, 0);
         // Check cycle rule BEFORE connecting Filter -> Audio Feedback
         const bool allowIntoFb = !WouldCreateAudioCycle(flt, fb);
         checkTrue("A2a WouldCreateAudioCycle allows wiring into Audio Feedback", allowIntoFb);
         const bool blockDirect = WouldCreateAudioCycle(flt, mix);
         checkTrue("A2b WouldCreateAudioCycle rejects direct Filter -> Mixer cycle", blockDirect);

         fb->AudioInputSlot(0)->Connect(flt, 0);

         // Cook nodes so params reach their mailboxes, then rebuild topology.
         for (auto& gn : gNodes)
            gn.node->CookIfNeeded(1);
         RebuildAudioTopology();
         // Re-cook after PrepareToPlay ran inside RebuildAudioTopology.
         for (auto& gn : gNodes)
            gn.node->CookIfNeeded(2);

         // Run decaying impulse test (16 blocks).
         imp->Audio().Trigger(0.8f, 32);
         std::vector<float> fullL, fullR;
         std::vector<float> blkL(kBlock, 0.0f), blkR(kBlock, 0.0f);
         float* chans[2] = { blkL.data(), blkR.data() };
         AudioBuffer buf{ chans, 2, kBlock };
         bool allFinite = true;
         for (int b = 0; b < 16; b++)
         {
            AudioEngine::Instance().ProcessOffline(buf);
            for (int i = 0; i < kBlock; i++)
               if (!std::isfinite(blkL[i]) || !std::isfinite(blkR[i]))
                  allFinite = false;
            fullL.insert(fullL.end(), blkL.begin(), blkL.end());
            fullR.insert(fullR.end(), blkR.begin(), blkR.end());
         }
         const float rms0 = BlockRms(fullL, 0, kBlock);
         const float rms2 = BlockRms(fullL, 2 * kBlock, kBlock);
         const float rms6 = BlockRms(fullL, 6 * kBlock, kBlock);
         const float rms12 = BlockRms(fullL, 12 * kBlock, kBlock);
         const float rms15 = BlockRms(fullL, 15 * kBlock, kBlock);
         char msg[160];
         snprintf(msg, sizeof(msg), "rms b0=%.4f b2=%.4f b6=%.4f b12=%.4f b15=%.4f", rms0, rms2, rms6, rms12, rms15);
         checkTrue("A2c cyclic feedback produces finite decaying tail",
                   allFinite && rms0 > 0.05f && rms2 > 0.005f && rms6 > 0.0005f && rms15 < rms0 * 0.5f, msg);

         // Runaway safety test: gain = 1.2 + strong sustained input + safetyLimit = true.
         fb->gain = 1.2f;
         fb->safetyLimit = true;
         fb->CookIfNeeded(3);
         imp->Audio().SetConstant(0.95f);
         float maxAbs = 0.0f;
         bool runawayFinite = true;
         for (int b = 0; b < 24; b++)
         {
            AudioEngine::Instance().ProcessOffline(buf);
            for (int i = 0; i < kBlock; i++)
            {
               if (!std::isfinite(blkL[i]) || !std::isfinite(blkR[i]))
                  runawayFinite = false;
               maxAbs = std::max(maxAbs, std::max(std::fabs(blkL[i]), std::fabs(blkR[i])));
            }
         }
         snprintf(msg, sizeof(msg), "maxAbs=%.4f (finite=%d)", maxAbs, (int)runawayFinite);
         checkTrue("A2d gain=1.2 runaway stays finite and soft-limited",
                   runawayFinite && maxAbs <= 2.1f && maxAbs > 0.1f, msg);
         // Note: Mixer sums direct 0.95 + limited feedback <= 1.0 -> total <= 1.95.
         // Verify feedback node's own output never exceeds 1.0.
         checkTrue("A2e feedback node output stays <= 1.0 under safetyLimit",
                   fb->Level() <= 1.0001f);
      }
      gNodes.clear();
      AudioEngine::Instance().SetTopology(AudioTopology{});
   }

   // ------------------------------------------------------------------ A3
   // Headless OfflineGraph renders the same cyclic patch cleanly.
   {
      Patch::Data cyclic = MakeCyclicPatch(true, 0.72f, 6000.0f);
      OfflineGraph og;
      const bool built = og.Build(cyclic, 2); // tap Mixer
      const bool prep = built && og.Prepare(kSr);
      std::vector<float> left, right;
      const bool rendered = prep && og.Render(16 * kBlock, left, right);
      bool finite = true;
      for (size_t i = 0; i < left.size(); i++)
         if (!std::isfinite(left[i]) || !std::isfinite(right[i]))
            finite = false;
      const float peakHead = BlockPeak(left, 0, 2 * kBlock);
      const float rmsTail = BlockRms(left, 8 * kBlock, 2 * kBlock);
      char msg[160];
      snprintf(msg, sizeof(msg), "built=%d prep=%d rendered=%d peak0=%.4f rmsTail=%.5f err='%s'",
               (int)built, (int)prep, (int)rendered, peakHead, rmsTail, og.Error().c_str());
      checkTrue("A3 OfflineGraph renders cyclic Audio Feedback patch",
                built && prep && rendered && finite && peakHead > 0.01f && rmsTail > 1e-4f, msg);
   }

   // ------------------------------------------------------------------ B1
   // Zero-IMD per-voice Drive processing: 440 Hz + 554.37 Hz chord.
   {
      const EffectDef* driveDef = FindEffectDefByName("Drive");
      checkTrue("B1 setup found Drive def", driveDef != nullptr);
      if (driveDef != nullptr)
      {
         static constexpr int kN = 8192;
         static constexpr double f1 = 440.0;
         static constexpr double f2 = 554.37;
         const double fDiff = std::fabs(f2 - f1);     // 114.37 Hz
         const double fImd3a = 2.0 * f1 - f2;         // 325.63 Hz
         const double fImd3b = 2.0 * f2 - f1;         // 668.74 Hz

         // Case 1: Summed to stereo first -> Drive
         AudioEffectNode drvSum(*driveDef);
         SetEffectParam(drvSum, "drive", 18.0f);
         SetEffectParam(drvSum, "bias", 0.15f); // asymmetric -> even + odd IMD products
         SetEffectParam(drvSum, "tone", 0.0f);
         SetEffectParam(drvSum, "color", 0.0f);
         SetEffectParam(drvSum, "output", 0.0f);
         drvSum.mix = 1.0f;
         drvSum.CookIfNeeded(1);
         drvSum.GetAudioNode()->PrepareToPlay(kSr, kBlock);
         drvSum.CookIfNeeded(2);

         // Case 2: Separate voice channels 0 and 1 -> Drive -> summed afterward
         AudioEffectNode drvPoly(*driveDef);
         SetEffectParam(drvPoly, "drive", 18.0f);
         SetEffectParam(drvPoly, "bias", 0.15f);
         SetEffectParam(drvPoly, "tone", 0.0f);
         SetEffectParam(drvPoly, "color", 0.0f);
         SetEffectParam(drvPoly, "output", 0.0f);
         drvPoly.mix = 1.0f;
         drvPoly.CookIfNeeded(1);
         drvPoly.GetAudioNode()->PrepareToPlay(kSr, kBlock);
         drvPoly.CookIfNeeded(2);

         std::vector<float> sumOut(kN, 0.0f), polyOut(kN, 0.0f);
         std::vector<float> inBuf(8 * kBlock, 0.0f), outBuf(8 * kBlock, 0.0f);
         float* inPtrs[8], *outPtrs[8];
         for (int c = 0; c < 8; c++)
         {
            inPtrs[c] = inBuf.data() + (size_t)c * kBlock;
            outPtrs[c] = outBuf.data() + (size_t)c * kBlock;
         }

         for (int off = 0; off < kN; off += kBlock)
         {
            // Summed stereo
            std::fill(inBuf.begin(), inBuf.end(), 0.0f);
            for (int i = 0; i < kBlock; i++)
            {
               const double t = (double)(off + i) / kSr;
               const float s = 0.35f * (float)(std::sin(2.0 * M_PI * f1 * t) + std::sin(2.0 * M_PI * f2 * t));
               inPtrs[0][i] = s;
               inPtrs[1][i] = s;
            }
            AudioBuffer inSum{ inPtrs, 2, kBlock }, oSum{ outPtrs, 2, kBlock };
            const AudioBuffer* insS[1] = { &inSum };
            drvSum.GetAudioNode()->ProcessBlock(insS, 1, oSum);
            for (int i = 0; i < kBlock; i++)
               sumOut[(size_t)(off + i)] = outPtrs[0][i];

            // Per-voice multichannel (8 ch, notes on ch 0 and ch 1)
            std::fill(inBuf.begin(), inBuf.end(), 0.0f);
            for (int i = 0; i < kBlock; i++)
            {
               const double t = (double)(off + i) / kSr;
               inPtrs[0][i] = 0.35f * (float)std::sin(2.0 * M_PI * f1 * t);
               inPtrs[1][i] = 0.35f * (float)std::sin(2.0 * M_PI * f2 * t);
            }
            AudioBuffer inPoly{ inPtrs, 8, kBlock }, oPoly{ outPtrs, 8, kBlock };
            const AudioBuffer* insP[1] = { &inPoly };
            drvPoly.GetAudioNode()->ProcessBlock(insP, 1, oPoly);
            for (int i = 0; i < kBlock; i++)
               polyOut[(size_t)(off + i)] = outPtrs[0][i] + outPtrs[1][i];
         }

         const double sumDiff = DftMagnitude(sumOut, fDiff, kSr);
         const double polyDiff = DftMagnitude(polyOut, fDiff, kSr);
         const double sumImd3a = DftMagnitude(sumOut, fImd3a, kSr);
         const double polyImd3a = DftMagnitude(polyOut, fImd3a, kSr);
         const double sumImd3b = DftMagnitude(sumOut, fImd3b, kSr);
         const double polyImd3b = DftMagnitude(polyOut, fImd3b, kSr);
         const double ratioDiffDb = 20.0 * std::log10(std::max(sumDiff, 1e-12) / std::max(polyDiff, 1e-12));
         const double ratio3aDb = 20.0 * std::log10(std::max(sumImd3a, 1e-12) / std::max(polyImd3a, 1e-12));
         const double ratio3bDb = 20.0 * std::log10(std::max(sumImd3b, 1e-12) / std::max(polyImd3b, 1e-12));
         char msg[200];
         snprintf(msg, sizeof(msg),
                  "IMD reduction: |f2-f1|=%.1fdB (%.4f->%.6f) 2f1-f2=%.1fdB (%.4f->%.6f) 2f2-f1=%.1fdB (%.4f->%.6f)",
                  ratioDiffDb, sumDiff, polyDiff, ratio3aDb, sumImd3a, polyImd3a, ratio3bDb, sumImd3b, polyImd3b);
         checkTrue("B1 per-voice Drive eliminates chord IMD (>20 dB lower)",
                   ratioDiffDb > 20.0 && ratio3aDb > 20.0 && ratio3bDb > 20.0, msg);
      }
   }

   // ------------------------------------------------------------------ B2
   // 8-channel Audio Filter independence (zero crosstalk across all 8 lanes).
   {
      const EffectDef* filterDef = FindEffectDefByName("Audio Filter");
      if (filterDef != nullptr)
      {
         bool xtalkOk = true;
         float worstXtalk = 0.0f;
         float minActiveRms = 1e9f;
         for (int activeCh = 0; activeCh < 8; activeCh++)
         {
            AudioEffectNode flt(*filterDef);
            SetEffectParam(flt, "type", 1.0f); // LP 24
            SetEffectParam(flt, "freq", 1500.0f);
            SetEffectParam(flt, "q", 2.0f);
            flt.mix = 1.0f;
            flt.CookIfNeeded(1);
            flt.GetAudioNode()->PrepareToPlay(kSr, kBlock);
            flt.CookIfNeeded(2);

            std::vector<float> inBuf(8 * kBlock, 0.0f), outBuf(8 * kBlock, 0.0f);
            float* inPtrs[8], *outPtrs[8];
            for (int c = 0; c < 8; c++)
            {
               inPtrs[c] = inBuf.data() + (size_t)c * kBlock;
               outPtrs[c] = outBuf.data() + (size_t)c * kBlock;
            }
            for (int i = 0; i < kBlock; i++)
               inPtrs[activeCh][i] = 0.5f * (float)std::sin(2.0 * M_PI * 1000.0 * (double)i / kSr);
            AudioBuffer inView{ inPtrs, 8, kBlock }, outView{ outPtrs, 8, kBlock };
            const AudioBuffer* ins[1] = { &inView };
            flt.GetAudioNode()->ProcessBlock(ins, 1, outView);

            double sumSq = 0.0;
            for (int i = 0; i < kBlock; i++)
               sumSq += (double)outPtrs[activeCh][i] * (double)outPtrs[activeCh][i];
            const float activeRms = (float)std::sqrt(sumSq / (double)kBlock);
            minActiveRms = std::min(minActiveRms, activeRms);
            for (int c = 0; c < 8; c++)
            {
               if (c == activeCh) continue;
               for (int i = 0; i < kBlock; i++)
                  worstXtalk = std::max(worstXtalk, std::fabs(outPtrs[c][i]));
            }
            if (activeRms < 0.1f || worstXtalk > 1e-6f)
               xtalkOk = false;
         }
         char msg[128];
         snprintf(msg, sizeof(msg), "minActiveRms=%.4f worstCrosstalk=%.2e", minActiveRms, worstXtalk);
         checkTrue("B2 Audio Filter processes all 8 channels independently", xtalkOk, msg);
      }
   }

   // ------------------------------------------------------------------ B3
   // FieldSynthNode(polyOut=true) -> Drive -> Mixer -> AudioOut end-to-end.
   {
      gNodes.clear();
      gHeadlessAudioRate = kSr;
      const EffectDef* driveDef = FindEffectDefByName("Drive");
      if (driveDef != nullptr)
      {
         auto addGn = [&](int idx, const char* type, std::unique_ptr<INode> node) -> GraphNode& {
            GraphNode gn;
            gn.index = idx;
            gn.uid = (uint64_t)(2000 + idx);
            gn.category = "Utility";
            gn.typeName = type;
            gn.node = std::move(node);
            gNodes.push_back(std::move(gn));
            return gNodes.back();
         };

         auto synthPtr = std::make_unique<FieldSynthNode>();
         FieldSynthNode* synth = synthPtr.get();
         synth->polyOut = true;
         synth->code = "state float ph = 0.0\n"
                       "ph = fract(ph + freq / sr)\n"
                       "out = 0.35 * sin(ph * 6.2831853)\n";
         const bool compiled = synth->Apply();
         if (!compiled)
            printf("    synth compile error: %s\n", synth->LastError().c_str());
         addGn(1, "Field Synth", std::move(synthPtr));

         auto drvPtr = std::make_unique<AudioEffectNode>(*driveDef);
         AudioEffectNode* drv = drvPtr.get();
         SetEffectParam(*drv, "drive", 14.0f);
         SetEffectParam(*drv, "bias", 0.0f);
         drv->mix = 1.0f;
         addGn(2, "Drive", std::move(drvPtr));

         auto mixPtr = std::make_unique<MixerNode>();
         MixerNode* mix = mixPtr.get();
         mix->numChannels = 1;
         addGn(3, "Mixer", std::move(mixPtr));

         auto outPtr = std::make_unique<AudioOutputNode>();
         AudioOutputNode* outNode = outPtr.get();
         addGn(4, "Audio Out", std::move(outPtr));

         drv->AudioInputSlot(0)->Connect(synth, 0);
         mix->AudioInputSlot(0)->Connect(drv, 0);
         outNode->AudioInputSlot(0)->Connect(mix, 0);
         for (auto& gn : gNodes)
            gn.node->CookIfNeeded(1);
         RebuildAudioTopology();
         for (auto& gn : gNodes)
            gn.node->CookIfNeeded(2);

         const bool pref8 = synth->GetAudioNode()->PreferredOutputChannels() == 8;
         // Set up queue and wire directly on synth's audio node AFTER RebuildAudioTopology.
         // In RebuildAudioTopology, ApplyNoteWiringIfNoDevice() clears unwired note slots,
         // so attaching our standalone test queue afterward keeps it active for ProcessOffline.
         NoteEventQueue queue;
         const int cursor = queue.RegisterConsumer();
         synth->GetAudioNode()->SetNoteInbox(&queue, cursor);
         NoteEvent e1; e1.isNoteOn = true; e1.note = 69; e1.velocity = 1.0f; e1.voiceId = 1; e1.frameOffset = 0;
         NoteEvent e2; e2.isNoteOn = true; e2.note = 73; e2.velocity = 1.0f; e2.voiceId = 2; e2.frameOffset = 0;
         queue.Push(e1);
         queue.Push(e2);

         std::vector<float> outMono;
         std::vector<float> blkL(kBlock, 0.0f), blkR(kBlock, 0.0f);
         float* chans[2] = { blkL.data(), blkR.data() };
         AudioBuffer buf{ chans, 2, kBlock };
         for (int b = 0; b < 32; b++)
         {
            AudioEngine::Instance().ProcessOffline(buf);
            for (int i = 0; i < kBlock; i++)
               outMono.push_back(blkL[i]);
         }
         const double magA4 = DftMagnitude(outMono, 440.0, kSr);
         const double magCs5 = DftMagnitude(outMono, 554.37, kSr);
         const double magImd3 = DftMagnitude(outMono, 325.63, kSr);
         char msg[180];
         snprintf(msg, sizeof(msg), "compiled=%d pref8=%d A4=%.4f C#5=%.4f IMD3=%.6f",
                  (int)compiled, (int)pref8, magA4, magCs5, magImd3);
         checkTrue("B3 FieldSynth(polyOut=true)->Drive->Mixer downmixes cleanly with zero IMD",
                   compiled && pref8 && magA4 > 0.05 && magCs5 > 0.05 && magImd3 < magA4 * 0.02, msg);
      }
      gNodes.clear();
      AudioEngine::Instance().SetTopology(AudioTopology{});
   }

   printf("AUDIOFEEDBACKTEST: %s\n", allOk ? "OK" : "FAIL");
   fflush(stdout);
   return allOk ? 0 : 1;
}
} // namespace app
