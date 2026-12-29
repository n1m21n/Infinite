// INFINITE_AUDIOSTRESSTEST: every audio module in a real patch, through the real topology and
// engine (ProcessOffline, no device): play, a tail cut by bypass, bypass off/on, group power
// off/on, transport stop and seek, sample-rate change and extreme params. Each step is checked
// for steps in the waveform, NaN/inf, denormals, DC, a module that stays silent and a note that
// stays on.
//
//   source (sine) -> module audio pins,  MIDI Notes -> module note pin,  module -> Audio Out
//
// INFINITE_AUDIOSTRESS_ONLY=<module name> runs one module.
#include "app/AppShared.h"
#include "audio/AudioNode.h"

#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <thread>

namespace app
{
namespace
{
   constexpr int kBlock = 256;
   constexpr double kRate = 48000.0;
   constexpr int kChord[] = { 57, 64 };

   struct StressTake
   {
      std::vector<float> l, r;
      long long bad = 0;       // NaN or inf
      long long denormal = 0;
      size_t Mark() const { return l.size(); }
      float Peak(size_t from, size_t to) const
      {
         float p = 0.0f;
         for (size_t i = from; i < to && i < l.size(); i++)
            p = std::max({ p, std::fabs(l[i]), std::fabs(r[i]) });
         return p;
      }
      float Rms(size_t from, size_t to) const
      {
         double s = 0.0;
         size_t n = 0;
         for (size_t i = from; i < to && i < l.size(); i++, n++)
            s += 0.5 * ((double)l[i] * l[i] + (double)r[i] * r[i]);
         return n ? (float)std::sqrt(s / (double)n) : 0.0f;
      }
      float Dc(size_t from, size_t to) const
      {
         double a = 0.0, b = 0.0;
         size_t n = 0;
         for (size_t i = from; i < to && i < l.size(); i++, n++)
         {
            a += l[i];
            b += r[i];
         }
         return n ? (float)(std::max(std::fabs(a), std::fabs(b)) / (double)n) : 0.0f;
      }
      // Largest sample-to-sample step, and where.
      float Step(size_t from, size_t to, size_t* where = nullptr) const
      {
         float p = 0.0f;
         for (size_t i = std::max<size_t>(from, 1); i < to && i < l.size(); i++)
         {
            const float s = std::max(std::fabs(l[i] - l[i - 1]), std::fabs(r[i] - r[i - 1]));
            if (s > p)
            {
               p = s;
               if (where)
                  *where = i;
            }
         }
         return p;
      }
   };

   struct StressRig
   {
      int module = -1, source = -1, notes = -1, out = -1;
      int frame = 100000;
      double clock = 0.0;
      bool movesClock = false;
      StressTake take;

      void Render(double seconds)
      {
         const double sr = gHeadlessAudioRate > 0.0 ? gHeadlessAudioRate : kRate;
         float bufL[kBlock], bufR[kBlock];
         float* chans[2] = { bufL, bufR };
         AudioBuffer buf;
         buf.channels = chans;
         buf.numChannels = 2;
         buf.numFrames = kBlock;
         const long long blocks = std::max(1LL, (long long)(seconds * sr / kBlock));
         for (long long b = 0; b < blocks; b++)
         {
            frame++;
            // A render moves the clock with its frames; a node that follows it (Brain Source) is silent on a still one.
            if (movesClock)
            {
               clock += (double)kBlock / sr;
               Transport::Instance().SetOfflineVideoTime(clock);
            }
            for (GraphNode& gn : gNodes)
               if (gn.node && !gn.node->blockOff && !gn.node->bypassed) // as the frame loop cooks
                  gn.node->CookIfNeeded(frame);
            AudioEngine::Instance().ProcessOffline(buf);
            for (int i = 0; i < kBlock; i++)
            {
               for (float v : { bufL[i], bufR[i] })
               {
                  if (!std::isfinite(v))
                     take.bad++;
                  else if (v != 0.0f && std::fabs(v) < FLT_MIN)
                     take.denormal++;
               }
               take.l.push_back(std::isfinite(bufL[i]) ? bufL[i] : 0.0f);
               take.r.push_back(std::isfinite(bufR[i]) ? bufR[i] : 0.0f);
            }
         }
      }

      // Lets async work (file load, impulse build) land without rendering much.
      void Settle()
      {
         for (int i = 0; i < 25; i++)
         {
            frame++;
            for (GraphNode& gn : gNodes)
               if (gn.node && !gn.node->bypassed)
                  gn.node->CookIfNeeded(frame);
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
         }
      }

      std::function<void()> rearm; // restarts a module whose sample plays once per trigger

      void Notes(bool on)
      {
         if (on && rearm)
            rearm();
         if (notes < 0)
            return;
         for (int note : kChord)
         {
            const unsigned char msg[3] = { (unsigned char)(on ? 0x90 : 0x80), (unsigned char)note,
                                           (unsigned char)(on ? 100 : 0) };
            Platform::MidiInjectBytes(msg, 3, 0);
         }
      }
   };

   INode* NodeAt(int index)
   {
      GraphNode* gn = index >= 0 ? FindNodeByIndex(index) : nullptr;
      return gn ? gn->node.get() : nullptr;
   }

   // Saved params, so the extreme-value pass can put them back.
   struct StressSnapshot : ParamVisitor
   {
      std::vector<float> f;
      std::vector<int> i;
      std::vector<char> b;
      void Float(const char*, float& v) override { f.push_back(v); }
      void Int(const char*, int& v) override { i.push_back(v); }
      void Bool(const char*, bool& v) override { b.push_back(v); }
      void Text(const char*, std::string&) override {}
      void Color(const char*, float[3]) override {}
   };

   struct StressWrite : ParamVisitor
   {
      const StressSnapshot* from = nullptr; // null: write the extreme value
      float fx = 0.0f;
      int ix = 0;
      size_t fi = 0, ii = 0, bi = 0;
      void Float(const char*, float& v) override { v = from ? from->f[fi++] : fx; }
      void Int(const char*, int& v) override { v = from ? from->i[ii++] : ix; }
      void Bool(const char*, bool& v) override { v = from ? from->b[bi++] != 0 : ix > 0; }
      void Text(const char*, std::string&) override {}
      void Color(const char*, float[3]) override {}
   };

   struct StressFiles : ParamVisitor
   {
      std::string path;
      void Float(const char*, float&) override {}
      void Int(const char*, int&) override {}
      void Bool(const char*, bool&) override {}
      void Text(const char* name, std::string& v) override
      {
         const std::string n = name;
         if (v.empty() && (n == "file" || n == "filePath" || n == "path" || n == "sample" || n == "samplePath"))
            v = path;
      }
      void Color(const char*, float[3]) override {}
   };

   std::string WriteTestWav()
   {
      const std::string path = (std::filesystem::temp_directory_path() / "infinite_audiostress.wav").string();
      const int frames = (int)kRate * 2;
      FILE* f = fopen(path.c_str(), "wb");
      if (!f)
         return path;
      auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
      auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
      fwrite("RIFF", 1, 4, f);
      u32(36 + frames * 2);
      fwrite("WAVEfmt ", 1, 8, f);
      u32(16); u16(1); u16(1); u32((uint32_t)kRate); u32((uint32_t)kRate * 2); u16(2); u16(16);
      fwrite("data", 1, 4, f);
      u32(frames * 2);
      for (int i = 0; i < frames; i++)
         u16((uint16_t)(int16_t)(9000.0 * std::sin(2.0 * 3.14159265358979 * 220.0 * i / kRate)));
      fclose(f);
      return path;
   }
}

bool RunAudioStressTest()
{
   const std::vector<AudioSweepCandidate> candidates =
      DiscoverAudioSweepCandidates([](const AudioNodeShape& s) { return s.isAudioSource; });
   const char* only = getenv("INFINITE_AUDIOSTRESS_ONLY");
   const std::string wav = WriteTestWav();
   int fails = 0, checks = 0;

   for (const AudioSweepCandidate& cand : candidates)
   {
      if (only != nullptr && cand.name != only)
         continue;

      gHeadlessAudioRate = kRate;
      Transport::Instance().SetOfflineMode(true, kRate);
      Transport::Instance().SetLoop(false, 0.0, 0.0);
      Transport::Instance().Seek(0.0);
      Transport::Instance().SetPlaying(true);

      StressRig rig;
      auto spawn = [&](const std::string& name, const std::string& category, float x, float y) {
         GraphNode* gn = SpawnNode(name, category, x, y);
         return gn ? gn->index : -1;
      };
      rig.module = spawn(cand.name, cand.category, 400.0f, 0.0f);
      rig.movesClock = cand.name == "Brain Source";
      rig.out = spawn("Audio Out", "Utility", 900.0f, 0.0f);
      if (rig.module < 0 || rig.out < 0)
         continue;
      if (cand.shape.audioInputSlots > 0)
         rig.source = spawn("Oscillator", NodeFactory::Instance().CategoryOf("Oscillator"), 0.0f, 0.0f);
      if (cand.shape.noteInputSlots > 0)
         rig.notes = spawn("MIDI Notes", NodeFactory::Instance().CategoryOf("MIDI Notes"), 0.0f, 400.0f);

      INode* module = NodeAt(rig.module);
      float sourceRms = 0.0f;
      if (auto* osc = dynamic_cast<OscillatorNode*>(NodeAt(rig.source)))
      {
         osc->waveform = OscillatorNode::kSine;
         // Off the modules' own 220 Hz defaults: a Ring Mod at the source's pitch is all DC.
         osc->frequency = 331.0f;
         static_cast<AudioOutputNode*>(NodeAt(rig.out))->input.Connect(osc);
         RebuildAudioTopology();
         rig.Settle();
         rig.Render(0.3);
         sourceRms = rig.take.Rms(rig.take.Mark() - (size_t)(0.1 * kRate), rig.take.Mark());
         for (int slot = 0; slot < cand.shape.audioInputSlots; slot++)
            if (AudioCable* c = module->AudioInputSlot(slot))
            {
               c->Connect(osc);
               break;
            }
      }
      if (rig.notes >= 0)
         if (NoteCable* c = module->NoteInputSlot(cand.shape.firstNoteInputSlot))
            c->Connect(NodeAt(rig.notes));
      static_cast<AudioOutputNode*>(NodeAt(rig.out))->input.Connect(module);
      // Not the reverb: the test tone as a room response rings at the tone's pitch and nowhere else.
      if (cand.name != "Convolution Reverb")
      {
         StressFiles files;
         files.path = wav;
         module->VisitParams(files);
      }
      RebuildAudioTopology();
      // Players and samplers are silent until they hold audio: the param sweep's test material.
      module->SweepPrepare();
      // Their 1 s test tone plays once from a preview trigger, so each retrigger arms it again.
      if (cand.name == "Slicer" || cand.name == "Molder")
         rig.rearm = [module] { module->SweepPrepare(); };
      rig.Settle();

      auto check = [&](const char* what, bool ok, const char* fmt, double a, double b) {
         checks++;
         fails += ok ? 0 : 1;
         char detail[160];
         snprintf(detail, sizeof(detail), fmt, a, b);
         printf("AUDIOSTRESS %-24s %-22s %s  %s\n", cand.name.c_str(), what, ok ? "OK" : "FAIL", detail);
         fflush(stdout);
      };
      const auto sr = [] { return gHeadlessAudioRate; };
      const auto now = [&] { return rig.take.Mark(); };
      const auto back = [&](double seconds) {
         const size_t n = (size_t)(seconds * sr());
         return rig.take.Mark() > n ? rig.take.Mark() - n : 0;
      };

      // ---- play
      rig.Notes(true);
      rig.Render(1.0);
      const float level = rig.take.Rms(back(0.5), now());
      const float steady = rig.take.Step(back(0.5), now());
      const bool audible = level > 1.0e-3f;
      printf("AUDIOSTRESS %-24s level %.4f step %.4f%s\n", cand.name.c_str(), level, steady,
             audible ? "" : "  SILENT (not checked for stuck silence)");
      check("play dc", rig.take.Dc(back(0.5), now()) <= 0.02f, "dc %.4f (rms %.4f)", rig.take.Dc(back(0.5), now()), level);

      // With nothing wired into its picture input it plays its built-in terrain.
      if (cand.name == "Wave Terrain")
         check("plays unwired", audible, "rms %.4f (step %.4f)", level, steady);

      // A switch is clean when it steps no further than the signal itself does.
      const auto stepLimit = [&](float other) { return 2.5f * std::max(steady, other) + 0.02f; };
      // Brain Source is fed by a wall-clock thread, which a render this fast leaves behind.
      const bool wallClock = cand.name == "Brain Source";
      const auto comesBack = [&](const char* what) {
         if (!audible || wallClock)
            return;
         const float got = rig.take.Rms(back(0.4), now());
         check(what, got > 0.1f * level, "rms %.4f was %.4f", got, level);
      };

      // ---- bypass off/on, three times so the cut lands on different phases
      {
         float worst = 0.0f, other = 0.0f;
         for (int k = 0; k < 3; k++)
         {
            rig.Render(0.11 + 0.0037 * k);
            size_t at = now();
            NodeAt(rig.module)->bypassed = true;
            RebuildAudioTopology();
            rig.Render(0.2);
            worst = std::max(worst, rig.take.Step(at, now()));
            other = std::max(other, rig.take.Step(back(0.08), now()));
            at = now();
            NodeAt(rig.module)->bypassed = false;
            RebuildAudioTopology();
            rig.Render(0.3);
            worst = std::max(worst, rig.take.Step(at, now()));
         }
         check("bypass click", worst <= stepLimit(other), "step %.4f limit %.4f", worst, stepLimit(other));
         // Bypassed, the module is its input, or silence when it has none to pass.
         NodeAt(rig.module)->bypassed = true;
         RebuildAudioTopology();
         rig.Render(0.3);
         const bool passes = rig.source >= 0 && NodeAt(rig.module)->BypassSource() == NodeAt(rig.source);
         const float want = passes ? sourceRms : 0.0f;
         const float got = rig.take.Rms(back(0.1), now());
         check("bypass passthrough", std::fabs(got - want) <= 0.05f * sourceRms + 1.0e-4f, "rms %.4f want %.4f", got,
               want);
         NodeAt(rig.module)->bypassed = false;
         RebuildAudioTopology();
         // Retrigger: a module with no input was released by the bypass.
         rig.Notes(false);
         rig.Render(0.1);
         rig.Notes(true);
         rig.Render(0.8);
         comesBack("after bypass");
      }

      // ---- bypass while only the tail rings (the source is off)
      if (rig.source >= 0)
      {
         AudioNode* src = AudioNodeOfAny(NodeAt(rig.source));
         src->blockFadeSeconds.store(0.01f);
         src->blockGainTarget.store(0.0f);
         rig.Render(0.06);
         const float ringing = rig.take.Step(back(0.02), now());
         const size_t at = now();
         NodeAt(rig.module)->bypassed = true;
         RebuildAudioTopology();
         rig.Render(0.2);
         size_t where = at;
         const float cut = rig.take.Step(at, now(), &where);
         if (cut > stepLimit(ringing))
            printf("AUDIOSTRESS %-24s tail cut click %.0f ms in\n", cand.name.c_str(), 1000.0 * (where - at) / sr());
         check("tail cut click", cut <= stepLimit(ringing), "step %.4f limit %.4f", cut, stepLimit(ringing));
         NodeAt(rig.module)->bypassed = false;
         RebuildAudioTopology();
         src->blockGainTarget.store(1.0f);
         rig.Notes(false);
         rig.Render(0.1);
         rig.Notes(true);
         rig.Render(0.8);
         comesBack("after tail cut");
      }

      // ---- group power off/on (what GroupPowerUpdate asks of the audio half)
      {
         AudioNode* an = AudioNodeOfAny(NodeAt(rig.module));
         an->blockFadeSeconds.store(0.1f);
         size_t at = now();
         an->blockGainTarget.store(0.0f);
         rig.Render(0.3);
         float worst = rig.take.Step(at, now());
         check("group off silent", rig.take.Peak(back(0.1), now()) <= 1.0e-6f, "peak %.6f%.0f",
               rig.take.Peak(back(0.1), now()), 0.0);
         at = now();
         an->blockGainTarget.store(1.0f);
         rig.Render(0.3);
         worst = std::max(worst, rig.take.Step(at, now()));
         check("group click", worst <= stepLimit(0.0f), "step %.4f limit %.4f", worst, stepLimit(0.0f));
         rig.Notes(false);
         rig.Render(0.1);
         rig.Notes(true);
         rig.Render(0.8);
         comesBack("after group");
      }

      // ---- transport stop, seek, play
      {
         const size_t at = now();
         Transport::Instance().SetPlaying(false);
         rig.Render(0.3);
         Transport::Instance().Seek(7.3);
         rig.Render(0.1);
         Transport::Instance().SetPlaying(true);
         rig.Render(0.3);
         Transport::Instance().Seek(0.4);
         rig.Render(0.3);
         size_t where = at;
         const float worst = rig.take.Step(at, now(), &where);
         if (worst > stepLimit(0.0f))
            printf("AUDIOSTRESS %-24s transport click %.0f ms in\n", cand.name.c_str(), 1000.0 * (where - at) / sr());
         check("transport click", worst <= stepLimit(0.0f), "step %.4f limit %.4f", worst, stepLimit(0.0f));
         rig.Notes(false);
         rig.Render(0.1);
         rig.Notes(true);
         rig.Render(0.8);
         comesBack("after transport");
      }

      // ---- note off: every voice lets go
      if (rig.notes >= 0 && rig.source < 0 && audible)
      {
         rig.Notes(false);
         rig.Render(8.0);
         check("stuck note", rig.take.Rms(back(0.5), now()) <= 0.02f * level, "rms %.5f played %.4f",
               rig.take.Rms(back(0.5), now()), level);
         // A note released while the module is bypassed must not be there when it returns.
         rig.Notes(true);
         rig.Render(0.3);
         NodeAt(rig.module)->bypassed = true;
         RebuildAudioTopology();
         rig.Render(0.2);
         rig.Notes(false);
         rig.Render(0.2);
         NodeAt(rig.module)->bypassed = false;
         RebuildAudioTopology();
         rig.Render(8.0);
         check("stuck after bypass", rig.take.Rms(back(0.5), now()) <= 0.02f * level, "rms %.5f played %.4f",
               rig.take.Rms(back(0.5), now()), level);
      }
      rig.Notes(true);

      // ---- sample-rate change
      for (double rate : { 96000.0, 44100.0, kRate })
      {
         gHeadlessAudioRate = rate;
         Transport::Instance().SetOfflineMode(true, rate);
         RebuildAudioTopology();
         rig.Settle();
         rig.Notes(false);
         rig.Render(0.05);
         rig.Notes(true);
         rig.Render(1.0);
         char what[32];
         snprintf(what, sizeof(what), "rate %.0f", rate);
         const float got = rig.take.Rms(back(0.5), now());
         check(what, (!audible || got > 0.1f * level) && rig.take.Dc(back(0.5), now()) <= 0.02f, "rms %.4f was %.4f",
               got, level);
      }

      // ---- extreme params, then back
      {
         StressSnapshot saved;
         NodeAt(rig.module)->VisitParams(saved);
         const long long badBefore = rig.take.bad;
         float peak = 0.0f;
         const struct { float f; int i; } extremes[] = { { -1.0e9f, -1000000000 }, { 1.0e9f, 1000000000 },
                                                         { 0.0f, 0 } };
         for (const auto& e : extremes)
         {
            StressWrite w;
            w.fx = e.f;
            w.ix = e.i;
            NodeAt(rig.module)->VisitParams(w);
            const size_t at = now();
            rig.Render(0.05);
            rig.Notes(false);
            rig.Render(0.05);
            rig.Notes(true);
            rig.Render(0.6);
            peak = std::max(peak, rig.take.Peak(at, now()));
         }
         // 64 (+36 dB): clamped-but-extreme settings may be loud; a runaway is far past this.
         check("extreme params", rig.take.bad == badBefore && peak <= 64.0f, "peak %.2f bad %.0f", peak,
               (double)(rig.take.bad - badBefore));
         StressWrite restore;
         restore.from = &saved;
         NodeAt(rig.module)->VisitParams(restore);
         RebuildAudioTopology();
         rig.Settle();
         rig.Notes(false);
         rig.Render(0.3);
         rig.Notes(true);
         rig.Render(0.8); // one-shot samples in the rig last 1 s
         comesBack("after extremes");
      }

      check("finite", rig.take.bad == 0, "nan/inf samples %.0f", (double)rig.take.bad, 0.0);
      check("denormal", rig.take.denormal <= 64, "subnormal samples %.0f", (double)rig.take.denormal, 0.0);

      rig.Notes(false);
      for (int index : { rig.out, rig.module, rig.source, rig.notes })
         if (index >= 0)
            RemoveNodeByIndex(index);
      RebuildAudioTopology();
   }

   gHeadlessAudioRate = kRate;
   printf("AUDIO STRESS %s  (%d of %d checks failed, %zu modules)\n", fails == 0 ? "OK" : "FAIL", fails, checks,
          candidates.size());
   fflush(stdout);
   return fails == 0;
}

} // namespace app
