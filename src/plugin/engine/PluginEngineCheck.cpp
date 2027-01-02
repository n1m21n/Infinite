// plugin_engine_check: drives the real Infinite binary in plugin engine mode through the shell's
// side of the protocol (PluginIpc::ShellSide), the way the VST3/AU shell will (step 1.4).
//
//   plugin_engine_check <Infinite binary> <tests/plugin dir>
//
// Checks: FX pass-through (Audio In -> Audio Out returns the input, delayed by L), instrument
// (host MIDI -> Analog makes sound only after the note), the same offline render twice, one
// transport jump seen when the host relocates, and a clean quit. Prints PASS/FAIL per check;
// exit code 0 only when all pass.
#include "plugin/engine/HostAudio.h"
#include <algorithm>
#if defined(__APPLE__)
#include <libproc.h>
#include <sys/resource.h>
#endif
#include "plugin/ipc/PluginFrames.h"
#include "plugin/ipc/PluginIpc.h"
#include "platform/common/Ipc.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace
{
   constexpr double kRate = 48000.0;
   constexpr uint32_t kBlock = 512;
   int gFails = 0;
   bool gNoGpu = false; // --no-gpu: a machine that cannot open an editor (hosted CI runners)

   double FootprintMb(int64_t pid)
   {
#if defined(__APPLE__)
      rusage_info_v2 ri {};
      if (proc_pid_rusage((int)pid, RUSAGE_INFO_V2, (rusage_info_t*)&ri) == 0)
         return (double)ri.ri_phys_footprint / (1024.0 * 1024.0);
#elif defined(__linux__)
      // Proportional set size plus swap: shared libraries are split between the processes that map
      // them, so the figures of several engines add up.
      std::ifstream f("/proc/" + std::to_string((long long)pid) + "/smaps_rollup");
      std::string key;
      double kb = 0.0, value = 0.0;
      bool any = false;
      while (f >> key)
      {
         if ((key == "Pss:" || key == "SwapPss:") && (f >> value))
         {
            kb += value;
            any = true;
         }
      }
      if (any)
         return kb / 1024.0;
#endif
      (void)pid;
      return -1.0;
   }

   void Check(bool ok, const char* what, const std::string& detail = std::string())
   {
      std::printf("%s  %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
      std::fflush(stdout);
      if (!ok)
         gFails++;
   }

   struct Engine
   {
      PluginIpc::ShellSide shell;
      Ipc::Child child;
      std::string statsPath;

      // state: start the way the shell opens a saved DAW project, on this patch text (--state).
      bool Start(const std::string& exe, const std::string& patch, bool fx, std::string& err, const std::string* state = nullptr)
      {
         if (!shell.Create(kRate, kBlock))
         {
            err = "shm create failed";
            return false;
         }
         static int sEngine = 0;
         statsPath = "/tmp/plugin_engine_stats_" + std::to_string((long long)Ipc::SelfPid()) + "_" +
                     std::to_string(sEngine++) + ".txt";
         std::remove(statsPath.c_str());
#if defined(_WIN32)
         _putenv_s("INFINITE_PLUGIN_STATS", statsPath.c_str());
#else
         setenv("INFINITE_PLUGIN_STATS", statsPath.c_str(), 1);
#endif
         std::vector<std::string> args { "--plugin-engine", shell.Name(), std::to_string((long long)Ipc::SelfPid()) };
         if (fx)
            args.push_back("--fx");
         if (state)
            args.push_back("--state");
         args.push_back(patch);
         if (!Ipc::Spawn(exe, args, &child))
         {
            err = "spawn failed";
            return false;
         }
         if (!shell.WaitAttached(30000, &child))
         {
            err = "engine never attached";
            return false;
         }
         if (state)
            shell.Messages().Send(PluginEngine::kMsgSetState, 1, state->data(), state->size(), 5000);
         PluginIpc::Message m;
         const auto t0 = std::chrono::steady_clock::now();
         while (std::chrono::steady_clock::now() - t0 < std::chrono::seconds(60))
         {
            if (shell.Messages().Receive(&m, 200) && m.type == PluginEngine::kMsgReady)
            {
               if (!m.data.empty())
               {
                  err = "engine audio: " + std::string(m.data.begin(), m.data.end());
                  return false;
               }
               return true;
            }
            if (!Ipc::ChildAlive(child))
            {
               err = "engine exited during start";
               return false;
            }
         }
         err = "no ready message";
         return false;
      }

      // Returns "blocks N jumps M" from the stats file, after a clean quit.
      bool Quit(uint64_t* jumps)
      {
         shell.RequestQuit();
         const bool exited = Ipc::ChildWait(&child, 10000);
         if (!exited)
            Ipc::ChildKill(&child);
         std::ifstream f(statsPath);
         std::string word;
         unsigned long long blocks = 0, j = 0;
         if (f >> word >> blocks >> word >> j)
            *jumps = j;
         std::ifstream again(statsPath);
         std::string line;
         std::getline(again, line);
         std::printf("      engine stats: %s\n", line.c_str());
         std::remove(statsPath.c_str());
         return exited;
      }
   };

   // Runs `blocks` offline host blocks. in: main stereo input (may be empty). events: per block.
   struct HostRun
   {
      std::vector<float> outL, outR;
   };

   PluginIpc::Transport HostTransport(uint32_t block, uint32_t jumpAt)
   {
      PluginIpc::Transport t;
      t.tempo = 120.0;
      t.flags = PluginIpc::kPlaying | PluginIpc::kTempoValid | PluginIpc::kPpqValid;
      const double beatsPerBlock = kBlock * (t.tempo / 60.0) / kRate;
      t.ppq = block < jumpAt ? block * beatsPerBlock : 64.0 + (block - jumpAt) * beatsPerBlock;
      return t;
   }

   bool RunBlocks(Engine& e, uint32_t blocks, const std::vector<float>* in,
                  const std::vector<std::vector<PluginIpc::Event>>& events, uint32_t jumpAt, HostRun* run,
                  uint32_t flags = PluginIpc::kOffline)
   {
      std::vector<float> l(kBlock), r(kBlock), il(kBlock), ir(kBlock);
      for (uint32_t b = 0; b < blocks; b++)
      {
         if (in)
            for (uint32_t i = 0; i < kBlock; i++)
               il[i] = ir[i] = (*in)[b * kBlock + i];
         const float* ins[4] = { il.data(), ir.data(), nullptr, nullptr };
         float* outs[2] = { l.data(), r.data() };
         PluginIpc::ProcessArgs a;
         a.in = ins;
         a.numIn = 2;
         a.out = outs;
         a.numOut = 2;
         a.frames = kBlock;
         a.flags = flags;
         a.transport = HostTransport(b, jumpAt);
         if (b < events.size() && !events[b].empty())
         {
            a.events = events[b].data();
            a.numEvents = (uint32_t)events[b].size();
         }
         if (e.shell.Process(a) != PluginIpc::Result::Ok)
            return false;
         run->outL.insert(run->outL.end(), l.begin(), l.end());
         run->outR.insert(run->outR.end(), r.begin(), r.end());
      }
      return true;
   }

   double Rms(const std::vector<float>& x, size_t from, size_t to)
   {
      double s = 0.0;
      to = std::min(to, x.size());
      if (to <= from)
         return 0.0;
      for (size_t i = from; i < to; i++)
         s += (double)x[i] * x[i];
      return std::sqrt(s / (double)(to - from));
   }

   PluginIpc::Event Note(uint8_t status, uint8_t note, uint8_t vel, uint32_t offset)
   {
      PluginIpc::Event ev {};
      ev.offset = offset;
      ev.status = status;
      ev.data1 = note;
      ev.data2 = vel;
      ev.value = NAN;
      ev.noteId = -1;
      return ev;
   }

   void CheckFx(const std::string& exe, const std::string& dir)
   {
      Engine e;
      std::string err;
      if (!e.Start(exe, dir + "/fx-passthrough.inf", true, err))
      {
         Check(false, "fx: engine starts", err);
         Ipc::ChildKill(&e.child);
         return;
      }
      Check(true, "fx: engine starts");
      const uint32_t blocks = 200;
      std::vector<float> in(blocks * kBlock);
      for (size_t i = 0; i < in.size(); i++)
         in[i] = 0.5f * (float)std::sin(2.0 * 3.14159265358979323846 * 440.0 * (double)i / kRate);
      HostRun run;
      const bool ok = RunBlocks(e, blocks, &in, {}, ~0u, &run);
      Check(ok, "fx: offline blocks complete");
      // Output frame t is the engine's frame t - L (L = block). Compare the second half.
      double maxErr = 0.0, peak = 0.0;
      for (size_t t = blocks * kBlock / 2; t < run.outL.size(); t++)
      {
         maxErr = std::max(maxErr, (double)std::fabs(run.outL[t] - in[t - kBlock]));
         maxErr = std::max(maxErr, (double)std::fabs(run.outR[t] - in[t - kBlock]));
         peak = std::max(peak, (double)std::fabs(run.outL[t]));
      }
      char d[128];
      std::snprintf(d, sizeof(d), "max error %.2e, peak %.3f (input 0.500)", maxErr, peak);
      Check(maxErr < 1e-3, "fx: Audio In -> Audio Out returns the host input, delayed by L", d);
      uint64_t jumps = 0;
      Check(e.Quit(&jumps), "fx: quits cleanly on request");
   }

   bool InstrumentRun(const std::string& exe, const std::string& dir, HostRun* run, uint64_t* jumps, std::string& err)
   {
      Engine e;
      if (!e.Start(exe, dir + "/instrument.inf", false, err))
      {
         Ipc::ChildKill(&e.child);
         return false;
      }
      std::vector<std::vector<PluginIpc::Event>> ev(300);
      ev[20].push_back(Note(0x90, 60, 100, 100));
      ev[120].push_back(Note(0x80, 60, 0, 37));
      if (!RunBlocks(e, 300, nullptr, ev, 200, run))
      {
         err = "offline blocks failed";
         Ipc::ChildKill(&e.child);
         return false;
      }
      if (!e.Quit(jumps))
      {
         err = "did not quit";
         return false;
      }
      return true;
   }

   void CheckInstrument(const std::string& exe, const std::string& dir)
   {
      HostRun a, b;
      uint64_t jumpsA = 0, jumpsB = 0;
      std::string err;
      const bool okA = InstrumentRun(exe, dir, &a, &jumpsA, err);
      Check(okA, "instrument: engine runs 300 offline blocks and quits", err);
      if (!okA)
         return;
      // Note on in host block 20 at offset 100 -> output stream frame 21*512 + 100 - L... = engine
      // frame 20*512+96 (32-sample grid), heard at output frame +L.
      const size_t onAt = 20 * kBlock + 96 + kBlock;
      const double before = Rms(a.outL, 0, onAt);
      const double during = Rms(a.outL, onAt + 256, 120 * kBlock);
      size_t first = 0;
      for (size_t i = 0; i < a.outL.size(); i++)
         if (std::fabs(a.outL[i]) > 1e-4f)
         {
            first = i;
            break;
         }
      char d[160];
      std::snprintf(d, sizeof(d), "rms before %.2e, after %.3f, first sound at frame %zu (note grid frame %zu)", before, during, first, onAt);
      Check(before < 1e-5 && during > 1e-3, "instrument: host note-on drives MIDI Notes -> Analog", d);
      Check(first >= onAt && first < onAt + 64, "instrument: note lands on its 32-sample grid point", d);
      std::snprintf(d, sizeof(d), "jumps %llu", (unsigned long long)jumpsA);
      Check(jumpsA == 1, "transport: one jump when the host relocates (block 200)", d);

      const bool okB = InstrumentRun(exe, dir, &b, &jumpsB, err);
      Check(okB, "repeat: second engine run", err);
      if (!okB)
         return;
      double maxDiff = 0.0;
      for (size_t i = 0; i < std::min(a.outL.size(), b.outL.size()); i++)
         maxDiff = std::max(maxDiff, (double)std::fabs(a.outL[i] - b.outL[i]));
      const double ra = Rms(a.outL, 0, a.outL.size()), rb = Rms(b.outL, 0, b.outL.size());
      std::snprintf(d, sizeof(d), "max sample diff %.2e, rms %.4f vs %.4f", maxDiff, ra, rb);
      Check(ra > 0.0 && std::fabs(ra - rb) / ra < 0.01, "repeat: same offline render twice gives the same sound", d);
   }

   void SetEnv(const char* name, const char* value) // null: unset
   {
#if defined(_WIN32)
      _putenv_s(name, value ? value : "");
#else
      if (value)
         setenv(name, value, 1);
      else
         unsetenv(name);
#endif
   }

   // The editor as the shell sees it: asks for a view and reads the engine's frames.
   struct View
   {
      Ipc::SharedMemory region;
      bool noGraphics = false;

      ~View() { Ipc::SharedMemoryClose(&region); }

      void Ask(Engine& e, bool open)
      {
         PluginFrames::ViewState v;
         v.open = open ? 1 : 0;
         v.width = 900;
         v.height = 600;
         if (!open)
            Ipc::SharedMemoryClose(&region);
         e.shell.Messages().Send(PluginFrames::kMsgView, 0, &v, sizeof v, 1000);
      }

      // Waits for `frames` new frames. False on timeout, or when the engine says it has no graphics.
      bool WaitFrames(Engine& e, uint64_t frames, int timeoutMs)
      {
         const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
         uint64_t first = 0;
         bool counting = false;
         while (std::chrono::steady_clock::now() < until && Ipc::ChildAlive(e.child))
         {
            PluginIpc::Message m;
            if (e.shell.Messages().Receive(&m, 20))
            {
               if (m.type == PluginFrames::kMsgNoGraphics)
               {
                  noGraphics = true;
                  return false;
               }
               if (m.type == PluginFrames::kMsgFrames && m.data.size() >= sizeof(PluginFrames::FramesInfo))
               {
                  PluginFrames::FramesInfo info;
                  std::memcpy(&info, m.data.data(), sizeof info);
                  Ipc::SharedMemoryClose(&region);
                  Ipc::SharedMemoryOpen(info.name, (size_t)info.bytes, &region);
                  counting = false;
               }
            }
            if (region.data == nullptr)
               continue;
            const auto* h = static_cast<const PluginFrames::Header*>(region.data);
            const uint64_t n = h->published.load(std::memory_order_acquire);
            if (!counting)
            {
               first = n;
               counting = true;
            }
            if (n >= first + frames)
               return true;
         }
         return false;
      }

      // The newest frame is a drawn one, not a single flat colour.
      bool Drawn()
      {
         if (region.data == nullptr)
            return false;
         auto* h = static_cast<PluginFrames::Header*>(region.data);
         uint32_t front = 2;
         if (!PluginFrames::Acquire(h, &front))
            return false;
         const PluginFrames::BufferInfo info = h->info[front];
         const uint8_t* px = PluginFrames::Buffer(h, front);
         for (size_t i = 4; i < (size_t)info.stride * info.height; i += 4)
            if (std::memcmp(px + i, px, 3) != 0)
               return true;
         return false;
      }
   };

   // The patch the engine says it holds (kMsgGetState), empty on timeout.
   std::string State(Engine& e)
   {
      e.shell.Messages().Send(PluginEngine::kMsgGetState, 7, nullptr, 0, 1000);
      PluginIpc::Message m;
      const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
      while (std::chrono::steady_clock::now() < until)
         if (e.shell.Messages().Receive(&m, 100) && m.type == PluginEngine::kMsgState && m.id == 7)
            return std::string(m.data.begin(), m.data.end());
      return std::string();
   }

   // Loudness of one held note, played now.
   double NoteRms(Engine& e)
   {
      std::vector<std::vector<PluginIpc::Event>> ev(40);
      ev[1].push_back(Note(0x90, 60, 100, 0));
      ev[30].push_back(Note(0x80, 60, 0, 0));
      HostRun run;
      if (!RunBlocks(e, 40, nullptr, ev, ~0u, &run))
         return -1.0;
      return Rms(run.outL, 0, run.outL.size());
   }

   PluginIpc::Event Cc(uint8_t controller, uint8_t value)
   {
      return Note(0xB0, controller, value, 0);
   }

   // Patches/S3-closed.inf under a held note: each of the three ways a host reaches a closed patch
   // mutes its gain and gives it back. Offline as a bounce, or paced like playback.
   void CheckAutomation(Engine& e, const std::string& label, bool realtime)
   {
      constexpr uint32_t kSeg = 100; // blocks, about a second; the second half is measured
      struct Step
      {
         int slot;      // host slot to set, -1 none
         float value;
         int cc;        // CC 7 value, -1 none
      };
      // The first step sets nothing: the patch's own values sound, as in a project with no automation.
      const Step steps[] = { { -1, 0, -1 }, { 0, 0.0f, -1 }, { 0, 1.0f, -1 }, { 1, 0.0f, -1 }, { 1, 60.0f / 72.0f, -1 }, { -1, 0, 127 }, { -1, 0, 0 } };
      double db[7];
      bool ran = true;
      for (int i = 0; i < 7 && ran; i++)
      {
         std::vector<float> l(kBlock), r(kBlock), all;
         for (uint32_t b = 0; b < kSeg && ran; b++)
         {
            std::vector<PluginIpc::Event> ev;
            PluginIpc::ParamPoint point {};
            if (b == 0 && i == 0)
               ev.push_back(Note(0x90, 60, 100, 0));
            if (b == 0 && steps[i].cc >= 0)
               ev.push_back(Cc(7, (uint8_t)steps[i].cc));
            if (i == 6 && b == kSeg - 1)
               ev.push_back(Note(0x80, 60, 0, 0));
            float* outs[2] = { l.data(), r.data() };
            PluginIpc::ProcessArgs a;
            a.out = outs;
            a.numOut = 2;
            a.frames = kBlock;
            a.flags = realtime ? 0 : PluginIpc::kOffline;
            a.transport = HostTransport(i * kSeg + b, ~0u);
            a.events = ev.empty() ? nullptr : ev.data();
            a.numEvents = (uint32_t)ev.size();
            if (b == 0 && steps[i].slot >= 0)
            {
               point.slot = (uint16_t)steps[i].slot;
               point.value = steps[i].value;
               a.params = &point;
               a.numParams = 1;
            }
            const auto result = e.shell.Process(a);
            // Playback: a late block is the host's silence, not a failure of this check.
            ran = result == PluginIpc::Result::Ok || (realtime && result == PluginIpc::Result::Late);
            if (b >= kSeg / 2 && result == PluginIpc::Result::Ok)
               all.insert(all.end(), l.begin(), l.end());
            if (realtime)
               std::this_thread::sleep_for(std::chrono::microseconds((int64_t)(1e6 * kBlock / kRate)));
         }
         db[i] = 20.0 * std::log10(std::max(Rms(all, 0, all.size()), 1e-9));
      }
      // Back to the level before that control muted it. The knob's range is curved, so the value sent
      // for it lands a few dB above the patch's 0 dB.
      const double before[3] = { db[0], db[2], db[4] }, slack[3] = { 3.0, 6.0, 3.0 };
      char d[200];
      std::snprintf(d, sizeof d, "%.1f dB", ran ? db[0] : -999.0);
      Check(ran && db[0] > -40.0, (label + ": a note sounds").c_str(), d);
      const char* names[3] = { "a Macro", "an automated knob", "host MIDI CC" };
      for (int k = 0; k < 3; k++)
      {
         const double muted = ran ? db[1 + 2 * k] : 0.0, back = ran ? db[2 + 2 * k] : -999.0;
         std::snprintf(d, sizeof d, "muted %.1f dB, back %.1f dB", muted, back);
         Check(ran && muted < before[k] - 30.0 && std::fabs(back - before[k]) < slack[k],
               (label + ": host automation through " + names[k] + " changes the sound").c_str(), d);
      }
      // Leave the note released and the tail gone for whatever runs next.
      HostRun tail;
      RunBlocks(e, 100, nullptr, {}, ~0u, &tail);
   }

   // Loads a project into a running engine, as a host restoring it does.
   bool Restore(Engine& e, const std::string& text)
   {
      e.shell.Messages().Send(PluginEngine::kMsgSetState, 3, text.data(), text.size(), 1000);
      PluginIpc::Message m;
      const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
      while (std::chrono::steady_clock::now() < until)
         if (e.shell.Messages().Receive(&m, 100) && m.type == PluginEngine::kMsgStateLoaded && m.id == 3)
            return m.data.empty();
      return false;
   }

   // A patch where MIDI CC is the only thing the host moves (no Macro, no automated knob, so nothing
   // else makes a bounce wait for the main thread). Its first CC ever is 0.
   void CheckCcAlone(const std::string& exe, const std::string& dir)
   {
      for (const bool realtime : { false, true })
      {
         Engine e;
         std::string err;
         const std::string label = std::string("MIDI CC alone, never opened, ") + (realtime ? "playback" : "bounce");
         if (!e.Start(exe, dir + "/patches/S2-cc.inf", true, err))
         {
            Check(false, (label + ": engine starts").c_str(), err);
            Ipc::ChildKill(&e.child);
            return;
         }
         std::vector<float> in(kBlock * 100);
         for (size_t i = 0; i < in.size(); i++)
            in[i] = 0.5f * (float)std::sin(0.05 * (double)i);
         const int values[3] = { 0, 127, 0 };
         double db[3] = { -999.0, -999.0, -999.0 };
         bool ran = true;
         for (int k = 0; k < 3 && ran; k++)
         {
            std::vector<std::vector<PluginIpc::Event>> ev(1);
            ev[0].push_back(Cc(7, (uint8_t)values[k]));
            HostRun run;
            if (realtime) // the main thread needs the time playback would give it
               std::this_thread::sleep_for(std::chrono::milliseconds(300));
            ran = RunBlocks(e, 100, &in, ev, ~0u, &run);
            db[k] = 20.0 * std::log10(std::max(Rms(run.outL, run.outL.size() / 2, run.outL.size()), 1e-9));
         }
         char d[120];
         std::snprintf(d, sizeof d, "CC 0: %.1f dB, CC 127: %.1f dB, CC 0: %.1f dB", db[0], db[1], db[2]);
         Check(ran && db[0] > db[1] + 30.0 && std::fabs(db[2] - db[0]) < 3.0, (label + ": changes the sound").c_str(), d);
         uint64_t jumps = 0;
         Check(e.Quit(&jumps), (label + ": quits cleanly").c_str());
      }
   }

   // A closed plugin keeps playing and follows the host: never opened, opened and closed again, and
   // with a saved project restored while closed.
   void CheckClosedAutomation(const std::string& exe, const std::string& dir)
   {
      const std::string patch = dir + "/patches/S3-closed.inf";
      std::string err, saved;
      uint64_t jumps = 0;
      {
         Engine e;
         if (!e.Start(exe, patch, false, err))
         {
            Check(false, "closed: engine starts", err);
            Ipc::ChildKill(&e.child);
            return;
         }
         CheckAutomation(e, "never opened, bounce", false);
         CheckAutomation(e, "never opened, playback", true);
         saved = State(e);
         Check(e.Quit(&jumps), "closed: quits cleanly");
      }
      {
         Engine e;
         if (!e.Start(exe, dir + "/instrument.inf", false, err))
         {
            Check(false, "closed: second engine starts", err);
            Ipc::ChildKill(&e.child);
            return;
         }
         // The project replaces a running patch, window never opened.
         Check(!saved.empty() && Restore(e, saved), "closed: a saved project restores into a running engine");
         CheckAutomation(e, "restored, never opened", false);
         if (gNoGpu)
            std::printf("SKIP  the opened-then-closed cases: --no-gpu\n");
         else
         {
            View view;
            view.Ask(e, true);
            Check(view.WaitFrames(e, 20, 30000), "closed: the window opens");
            view.Ask(e, false);
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            CheckAutomation(e, "opened then closed, bounce", false);
            CheckAutomation(e, "opened then closed, playback", true);
            Check(Restore(e, saved), "closed: it restores again after the window closed");
            CheckAutomation(e, "restored after the window closed", false);
         }
         Check(e.Quit(&jumps), "closed: that one quits cleanly");
      }
      {
         // Opening a DAW project: the engine starts on the saved state, window never opened.
         Engine e;
         if (!e.Start(exe, dir + "/instrument.inf", false, err, &saved))
         {
            Check(false, "closed: engine starts on a saved project", err);
            Ipc::ChildKill(&e.child);
            return;
         }
         CheckAutomation(e, "project opened", false);
         Check(e.Quit(&jumps), "closed: that one too quits cleanly");
      }
   }

   // Closed engines start without graphics (app/PluginGraphics.h): the editor must still open, close
   // and open again, and a project with pictures must load into an engine that has none yet.
   void CheckEditor(const std::string& exe, const std::string& dir)
   {
      std::string err;
      const std::string pictures = dir + "/../../assets/templates/first-image.inf";
      {
         Engine e;
         if (!e.Start(exe, dir + "/instrument.inf", false, err))
         {
            Check(false, "editor: engine starts", err);
            Ipc::ChildKill(&e.child);
            return;
         }
         const std::string before = State(e);
         Check(!before.empty(), "editor: closed engine answers with its patch");
         View view;
         const auto t0 = std::chrono::steady_clock::now();
         view.Ask(e, true);
         const bool opened = view.WaitFrames(e, 1, 30000);
         char d[64];
         std::snprintf(d, sizeof d, "first frame after %.0f ms",
                       std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
         Check(opened, "editor: opens", d);
         Check(opened && view.WaitFrames(e, 20, 20000) && view.Drawn(), "editor: draws");
         Check(NoteRms(e) > 1e-3, "editor: the instrument plays with the editor open");
         view.Ask(e, false);
         std::this_thread::sleep_for(std::chrono::milliseconds(300));
         Check(NoteRms(e) > 1e-3, "editor: the instrument plays after it closes");
         view.Ask(e, true);
         Check(view.WaitFrames(e, 10, 20000) && view.Drawn(), "editor: reopens and draws");
         Check(State(e) == before, "editor: opening it leaves the patch as it was");
         uint64_t jumps = 0;
         Check(e.Quit(&jumps), "editor: quits cleanly");
      }
      {
         std::ifstream f(pictures);
         const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
         Engine e;
         if (text.empty() || !e.Start(exe, dir + "/instrument.inf", false, err))
         {
            Check(false, "pictures: engine starts", text.empty() ? "no " + pictures : err);
            Ipc::ChildKill(&e.child);
            return;
         }
         // The host restores a project with pictures into an engine that has never had graphics.
         e.shell.Messages().Send(PluginEngine::kMsgSetState, 9, text.data(), text.size(), 1000);
         PluginIpc::Message m;
         bool loaded = false;
         const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
         while (std::chrono::steady_clock::now() < until && !loaded)
            loaded = e.shell.Messages().Receive(&m, 100) && m.type == PluginEngine::kMsgStateLoaded;
         Check(loaded && m.data.empty(), "pictures: a picture project loads into a closed engine",
               loaded ? std::string(m.data.begin(), m.data.end()) : std::string("no reply"));
         const std::string saved = State(e);
         Check(saved.find("Layer Stack") != std::string::npos, "pictures: and saves back with its picture nodes");
         View view;
         view.Ask(e, true);
         Check(view.WaitFrames(e, 20, 30000) && view.Drawn(), "pictures: the editor draws it");
         uint64_t jumps = 0;
         Check(e.Quit(&jumps), "pictures: quits cleanly");
      }
      {
         Engine e;
         if (!e.Start(exe, pictures, false, err))
         {
            Check(false, "pictures: engine starts on a picture patch", err);
            Ipc::ChildKill(&e.child);
            return;
         }
         Check(State(e).find("Layer Stack") != std::string::npos, "pictures: an engine started on a picture patch holds it");
         View view;
         view.Ask(e, true);
         Check(view.WaitFrames(e, 20, 30000) && view.Drawn(), "pictures: and its editor draws");
         uint64_t jumps = 0;
         Check(e.Quit(&jumps), "pictures: that one quits cleanly");
      }
      {
         // The same offline render with graphics made at start, as before this engine went without.
         HostRun lazy, eager;
         uint64_t jumps = 0;
         const bool a = InstrumentRun(exe, dir, &lazy, &jumps, err);
         SetEnv("INFINITE_PLUGIN_EAGER_GL", "1");
         const bool b = InstrumentRun(exe, dir, &eager, &jumps, err);
         SetEnv("INFINITE_PLUGIN_EAGER_GL", nullptr);
         double maxDiff = 1.0;
         if (a && b && lazy.outL.size() == eager.outL.size())
         {
            maxDiff = 0.0;
            for (size_t i = 0; i < lazy.outL.size(); i++)
               maxDiff = std::max({ maxDiff, (double)std::fabs(lazy.outL[i] - eager.outL[i]),
                                    (double)std::fabs(lazy.outR[i] - eager.outR[i]) });
         }
         char d[64];
         std::snprintf(d, sizeof d, "max sample diff %.2e", maxDiff);
         Check(maxDiff == 0.0, "bounce: offline output matches a start with graphics", d);
      }
#if defined(__linux__)
      {
         // A display that cannot be opened: the closed engine runs, and only the editor says so.
         const char* had = std::getenv("DISPLAY");
         const std::string display = had ? had : "";
         SetEnv("DISPLAY", ":977");
         Engine e;
         const bool started = e.Start(exe, dir + "/instrument.inf", false, err);
         SetEnv("DISPLAY", had ? display.c_str() : nullptr);
         Check(started, "no display: the closed engine still starts", err);
         if (!started)
         {
            Ipc::ChildKill(&e.child);
            return;
         }
         View view;
         view.Ask(e, true);
         view.WaitFrames(e, 1, 15000);
         char d[32];
         Check(view.noGraphics, "no display: opening the editor reports no graphics");
         const double rms = NoteRms(e);
         std::snprintf(d, sizeof d, "rms %.4f", rms);
         Check(rms > 1e-3, "no display: and the instrument still plays", d);
         uint64_t jumps = 0;
         Check(e.Quit(&jumps), "no display: quits cleanly");
      }
#endif
   }

   // --idle N [COUNT]: COUNT instrument engines with no editor open, started one after another and
   // then fed real-time-paced host blocks for N seconds. Prints each engine's time to ready and the
   // memory of all of them once a second (macOS: physical footprint, what Activity Monitor shows;
   // Linux: proportional set size): the cost a DAW project pays (vst-au 2.7, M-9).
   int RunIdle(const std::string& exe, const std::string& dir, int seconds, int count)
   {
      std::vector<std::unique_ptr<Engine>> engines;
      std::string err;
      const auto killAll = [&]()
      {
         for (auto& e : engines)
            Ipc::ChildKill(&e->child);
      };
      double readySum = 0.0, readyMax = 0.0;
      const auto tAll = std::chrono::steady_clock::now();
      for (int i = 0; i < count; i++)
      {
         engines.push_back(std::make_unique<Engine>());
         const auto tStart = std::chrono::steady_clock::now();
         if (!engines.back()->Start(exe, dir + "/instrument.inf", false, err))
         {
            std::printf("IDLE FAIL engine %d start: %s\n", i, err.c_str());
            killAll();
            return 1;
         }
         const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
         readySum += ms;
         readyMax = std::max(readyMax, ms);
         std::printf("IDLE engine=%d ready_ms=%.0f\n", i, ms);
      }
      const double allMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tAll).count();
      const auto blockDur = std::chrono::duration<double>((double)kBlock / kRate);
      const uint32_t total = (uint32_t)(seconds * kRate / kBlock);
      const uint32_t perSec = (uint32_t)(kRate / kBlock);
      double last = 0.0;
      HostRun scratch;
      auto next = std::chrono::steady_clock::now();
      for (uint32_t b = 0; b < total; b++)
      {
         for (auto& e : engines)
         {
            if (!RunBlocks(*e, 1, nullptr, {}, ~0u, &scratch, 0u))
            {
               std::printf("IDLE FAIL block %u\n", b);
               killAll();
               return 1;
            }
            scratch.outL.clear();
            scratch.outR.clear();
         }
         if (b % perSec == perSec - 1)
         {
            last = 0.0;
            for (auto& e : engines)
               last += FootprintMb(e->child.pid);
            std::printf("IDLE t=%us total_mb=%.1f\n", (b + 1) / perSec, last);
            std::fflush(stdout);
         }
         next += std::chrono::duration_cast<std::chrono::steady_clock::duration>(blockDur);
         std::this_thread::sleep_until(next);
      }
      bool quit = true;
      for (auto& e : engines)
      {
         uint64_t jumps = 0;
         quit = e->Quit(&jumps) && quit;
      }
      std::printf("IDLE %s count=%d ready_ms_mean=%.0f ready_ms_max=%.0f all_ready_ms=%.0f total_mb=%.1f per_engine_mb=%.1f\n",
                  quit ? "OK" : "FAIL(quit)", count, readySum / count, readyMax, allMs, last, last / count);
      return quit ? 0 : 1;
   }
}

int main(int argc, char** argv)
{
   if (argc < 3)
   {
      std::fprintf(stderr, "usage: plugin_engine_check <Infinite binary> <tests/plugin dir> [--idle SECONDS [COUNT]]\n");
      return 2;
   }
   const std::string exe = argv[1], dir = argv[2];
   if (argc >= 5 && std::string(argv[3]) == "--idle")
      return RunIdle(exe, dir, std::max(1, std::atoi(argv[4])), argc >= 6 ? std::max(1, std::atoi(argv[5])) : 1);
   CheckFx(exe, dir);
   CheckInstrument(exe, dir);
   if (argc >= 4 && std::string(argv[3]) == "--no-gpu")
      gNoGpu = true;
   if (gNoGpu)
      std::printf("SKIP  the editor and picture project checks: --no-gpu\n");
   else
      CheckEditor(exe, dir);
   CheckClosedAutomation(exe, dir);
   CheckCcAlone(exe, dir);
   std::printf("%s (%d failed)\n", gFails == 0 ? "ALL PASS" : "FAILURES", gFails);
   return gFails == 0 ? 0 : 1;
}
