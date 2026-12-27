// keep_host_check (Linux): a stand-in DAW for "delete the plugin, undo the delete". It loads
// "Infinite Instrument.vst3" against the real engine, plays notes into a Note Capturer and records them, paints on a
// Draw node, asks for the plugin's state (what a DAW keeps), destroys the instance, and gives the state to a new one.
// The take and the painting must come back, and the take must be heard. A second round deletes during the recording.
//
//   cmake -S src/plugin/shell -B build-plugin -DINFINITE_LICENSE_TEST_KEY=ON && cmake --build build-plugin
//   INFINITE_PLUGIN_ENGINE=<Infinite binary> xvfb-run -a build-plugin/bin/Release/keep_host_check \
//       "build-plugin/VST3/Release/Infinite Instrument.vst3" tests/plugin/patches/K1-take.inf
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"

#include "monocypher/monocypher-ed25519.h"
#include "miniz.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace
{
   Vst::HostApplication gHost;
   constexpr double kRate = 48000.0;
   constexpr int32 kBlock = 512;
   int gFails = 0;

   void Check(bool ok, const char* what, const std::string& detail = std::string())
   {
      std::printf("%s  %s  %s\n", ok ? "PASS" : "FAIL", what, detail.c_str());
      std::fflush(stdout);
      gFails += ok ? 0 : 1;
   }

   struct LicenseFixture
   {
      std::string dir;
      uint8_t secret[64] = {}, pub[32] = {};

      static std::string B64Url(const std::string& in)
      {
         static const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
         std::string out;
         uint32_t acc = 0;
         int bits = 0;
         for (unsigned char c : in)
         {
            acc = (acc << 8) | c;
            bits += 8;
            while (bits >= 6)
            {
               bits -= 6;
               out += a[(acc >> bits) & 63];
            }
         }
         if (bits > 0)
            out += a[(acc << (6 - bits)) & 63];
         return out;
      }

      std::string Key(const std::string& id, int major, int v = 1) const
      {
         const std::string payload = "{\"v\":" + std::to_string(v) + ",\"id\":\"" + id +
                                     "\",\"email\":\"check@example.com\",\"txn\":\"txn_check\",\"seats\":1,\"major\":" +
                                     std::to_string(major) + ",\"iat\":1762560000}";
         const std::string signedPart = "INF1." + B64Url(payload);
         uint8_t sig[64];
         crypto_ed25519_sign(sig, secret, reinterpret_cast<const uint8_t*>(signedPart.data()), signedPart.size());
         return signedPart + "." + B64Url(std::string(reinterpret_cast<const char*>(sig), 64));
      }

      static void Write(const std::string& path, const std::string& text)
      {
         std::ofstream f(path, std::ios::binary | std::ios::trunc);
         f << text;
      }
      void WriteKey(const std::string& key) const { Write(dir + "/license.inflic", key + "\n"); }
      void RemoveKey() const { std::remove((dir + "/license.inflic").c_str()); }
      std::string StoredKey() const
      {
         std::ifstream f(dir + "/license.inflic");
         std::string line;
         std::getline(f, line);
         return line;
      }
      // A fresh refund list: the engine does not fetch one.
      void WriteRevoked(const std::string& idsJson, int64_t fetched) const
      {
         Write(dir + "/license-revoked.json", "{\"revoked\":[" + idsJson + "],\"fetched\":" + std::to_string(fetched) + "}");
      }

      void Setup()
      {
         char tmpl[] = "/tmp/infinite-license-check-XXXXXX";
         dir = mkdtemp(tmpl) ? tmpl : "/tmp/infinite-license-check";
         uint8_t seed[32];
         for (int i = 0; i < 32; i++)
            seed[i] = uint8_t(0xA5 ^ (i * 7));
         crypto_ed25519_key_pair(secret, pub, seed);
         char hex[65];
         for (int i = 0; i < 32; i++)
            std::snprintf(hex + 2 * i, 3, "%02x", pub[i]);
         setenv("INFINITE_LICENSE_DIR", dir.c_str(), 1);
         setenv("INFINITE_LICENSE_PUBKEY", hex, 1);
         WriteKey(Key("INF-CHEC-K234", 1));
         WriteRevoked("", int64_t(std::time(nullptr)));
      }
      ~LicenseFixture()
      {
         if (!dir.empty())
         {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
         }
      }
   };
   LicenseFixture gLicense;

   // One plugin instance as a DAW drives it: realtime blocks on the clock.
   struct Instance
   {
      IPtr<IComponent> comp;
      IPtr<IAudioProcessor> proc;
      int64_t t = 0;

      bool Open(const VST3::Hosting::Module::Ptr& mod)
      {
         for (auto& ci : mod->getFactory().classInfos())
            if (ci.category() == kVstAudioEffectClass)
               comp = mod->getFactory().createInstance<IComponent>(ci.ID());
         if (!comp || comp->initialize(&gHost) != kResultOk)
            return false;
         proc = FUnknownPtr<IAudioProcessor>(comp.get());
         return proc != nullptr;
      }
      bool Activate()
      {
         ProcessSetup setup { kRealtime, kSample32, kBlock, kRate };
         if (proc->setupProcessing(setup) != kResultOk)
            return false;
         comp->activateBus(kAudio, kOutput, 0, true);
         comp->activateBus(kEvent, kInput, 0, true);
         if (comp->setActive(true) != kResultOk)
            return false;
         proc->setProcessing(true);
         return true;
      }
      // Deleted in the DAW.
      void Delete()
      {
         proc->setProcessing(false);
         comp->setActive(false);
         comp->terminate();
         proc = nullptr;
         comp = nullptr;
      }

      // Plays `seconds`; with `notes`, a note every quarter second held for half of that. Returns the loudest sample.
      double Play(double seconds, bool notes = false)
      {
         std::vector<float> l(kBlock), r(kBlock);
         float* outs[2] = { l.data(), r.data() };
         AudioBusBuffers ob;
         ob.numChannels = 2;
         ob.channelBuffers32 = outs;
         EventList events(16);
         ParameterChanges params(1);
         ProcessContext ctx {};
         ProcessData d {};
         d.processMode = kRealtime;
         d.symbolicSampleSize = kSample32;
         d.numOutputs = 1;
         d.outputs = &ob;
         d.inputEvents = &events;
         d.inputParameterChanges = &params;
         d.processContext = &ctx;
         const int64_t beat = int64_t(kRate / 4), from = t, end = t + int64_t(seconds * kRate);
         double peak = 0.0;
         auto next = std::chrono::steady_clock::now();
         while (t < end)
         {
            events.clear();
            for (int32 i = 0; notes && i < kBlock; i++)
            {
               const int64_t at = (t + i - from) % beat, n = (t + i - from) / beat;
               if (at != 0 && at != beat / 2)
                  continue;
               Event e {};
               e.sampleOffset = i;
               e.type = at == 0 ? Event::kNoteOnEvent : Event::kNoteOffEvent;
               if (at == 0)
               {
                  e.noteOn.pitch = int16(60 + n % 8);
                  e.noteOn.velocity = 0.8f;
                  e.noteOn.noteId = -1;
               }
               else
               {
                  e.noteOff.pitch = int16(60 + n % 8);
                  e.noteOff.noteId = -1;
               }
               events.addEvent(e);
            }
            ctx.state = ProcessContext::kPlaying | ProcessContext::kTempoValid | ProcessContext::kProjectTimeMusicValid;
            ctx.sampleRate = kRate;
            ctx.tempo = 120.0;
            ctx.projectTimeSamples = t;
            ctx.projectTimeMusic = double(t) / kRate * 2.0;
            d.numSamples = kBlock;
            proc->process(d);
            for (int32 i = 0; i < kBlock; i++)
               peak = std::max(peak, double(std::fabs(l[size_t(i)])));
            t += kBlock;
            next += std::chrono::nanoseconds(int64_t(1e9 * kBlock / kRate));
            std::this_thread::sleep_until(next);
         }
         return peak;
      }

      std::string State()
      {
         MemoryStream ms;
         if (comp->getState(&ms) != kResultOk)
            return {};
         return std::string(ms.getData(), size_t(ms.getSize()));
      }
      bool Restore(const std::string& blob)
      {
         MemoryStream ms(const_cast<char*>(blob.data()), TSize(blob.size()));
         ms.seek(0, IBStream::kIBSeekSet, nullptr);
         return comp->setState(&ms) == kResultOk;
      }
   };

   // The patch inside a state: "INFS", header length, header, patch length, packed length, deflated patch.
   std::string PatchIn(const std::string& b)
   {
      auto u32 = [&](size_t p) { uint32_t v; std::memcpy(&v, b.data() + p, 4); return v; };
      if (b.size() < 16 || u32(0) != 0x53464E49 || 16 + size_t(u32(4)) > b.size())
         return {};
      const size_t h = u32(4);
      mz_ulong n = u32(8 + h);
      std::string out(n, '\0');
      if (mz_uncompress(reinterpret_cast<unsigned char*>(out.data()), &n,
                        reinterpret_cast<const unsigned char*>(b.data() + 16 + h), u32(12 + h)) != MZ_OK)
         return {};
      out.resize(n);
      return out;
   }

   // The lines that hold the work: a Note Capturer's take and a painting's pixels.
   std::string Lines(const std::string& patch, const char* prefix)
   {
      std::istringstream in(patch);
      std::string line, out;
      while (std::getline(in, line))
      {
         const size_t at = line.find_first_not_of(' ');
         if (at != std::string::npos && line.compare(at, std::strlen(prefix), prefix) == 0)
            out += line.substr(at) + "\n";
      }
      return out;
   }
   int Notes(const std::string& take) { return int(std::count(take.begin(), take.end(), ';')); }

   void Touch(const std::string& path) { std::ofstream f(path); f << "x"; }

   void Round(const VST3::Hosting::Module::Ptr& mod, const std::string& patch, const std::string& dir, bool duringRecording)
   {
      const char* tag = duringRecording ? "deleted while recording" : "deleted after recording";
      std::error_code ec;
      std::filesystem::remove(dir + "/record", ec);
      std::filesystem::remove(dir + "/stop", ec);
      setenv("INFINITE_PLUGIN_PATCH", patch.c_str(), 1);
      setenv("INFINITE_KEEPTEST_PLUGIN", dir.c_str(), 1);

      Instance a;
      if (!a.Open(mod) || !a.Activate())
      {
         Check(false, tag, "the plugin did not start");
         return;
      }
      a.Play(6.0); // the engine comes up
      Touch(dir + "/record");
      a.Play(0.5);
      a.Play(2.0, true);
      if (!duringRecording)
      {
         Touch(dir + "/stop");
         // The engine acts on it at its next tick, which is slow on a first start with the editor closed.
         double waited = 0.0;
         for (; waited < 20.0; waited += 0.5)
         {
            a.Play(0.5);
            const std::string take = Lines(PatchIn(a.State()), "s take ");
            char id[16];
            int plays = 0;
            double beats = 0.0;
            if (std::sscanf(take.c_str(), "s take v1 %15s %lf %d", id, &beats, &plays) == 3 && plays == 1)
               break;
         }
         std::printf("      playing after %.1f s\n", waited + 0.5);
      }
      const auto asked = std::chrono::steady_clock::now();
      const std::string blob = a.State();
      std::printf("      getState %.1f ms, %zu bytes\n",
                  std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - asked).count(), blob.size());
      const std::string before = PatchIn(blob);
      a.Delete();

      const std::string take = Lines(before, "s take "), canvas = Lines(before, "s canvas ");
      Check(Notes(take) >= 8, "the state holds the recorded notes", std::string(tag) + ": " + std::to_string(Notes(take)) + " note events");
      Check(canvas.size() > 20 && canvas.find("s canvas ") == 0, "the state holds the painting", std::string(tag) + ": " + std::to_string(canvas.size()) + " bytes, state " + std::to_string(blob.size()) + " bytes");

      // Undo of the delete: a new instance from the state alone.
      unsetenv("INFINITE_PLUGIN_PATCH");
      unsetenv("INFINITE_KEEPTEST_PLUGIN");
      Instance b;
      if (!b.Open(mod) || !b.Restore(blob) || !b.Activate())
      {
         Check(false, tag, "the restored plugin did not start");
         return;
      }
      b.Play(6.0);
      const std::string after = PatchIn(b.State());
      if (const char* dump = std::getenv("KEEPHOST_DUMP"))
      {
         std::ofstream(std::string(dump) + (duringRecording ? "/2" : "/1") + "before.inf") << before;
         std::ofstream(std::string(dump) + (duringRecording ? "/2" : "/1") + "after.inf") << after;
      }
      Check(Lines(after, "s take ") == take, "delete, undo: the same take", std::string(tag) + ": " + std::to_string(Notes(Lines(after, "s take "))) + " of " + std::to_string(Notes(take)));
      Check(Lines(after, "s canvas ") == canvas, "delete, undo: the same painting", tag);
      if (!duringRecording)
      {
         const double peak = b.Play(3.0);
         char d[64];
         std::snprintf(d, sizeof d, "%s: peak %.3f", tag, peak);
         Check(peak > 0.01, "delete, undo: the take is heard with no notes coming in", d);
      }
      b.Delete();
   }
}

int main(int argc, char** argv)
{
   if (argc < 3 || !std::getenv("INFINITE_PLUGIN_ENGINE"))
   {
      std::fprintf(stderr, "usage: INFINITE_PLUGIN_ENGINE=<Infinite> %s <Instrument.vst3> <K1-take.inf>\n", argv[0]);
      return 2;
   }
   gLicense.Setup();
   std::string err;
   auto mod = VST3::Hosting::Module::create(std::filesystem::absolute(argv[1]).string(), err);
   if (!mod)
   {
      std::fprintf(stderr, "cannot load %s: %s\n", argv[1], err.c_str());
      return 2;
   }
   const std::string patch = std::filesystem::absolute(argv[2]).string();
   Round(mod, patch, gLicense.dir, false);
   Round(mod, patch, gLicense.dir, true);
   std::printf("KEEPHOST %s (%d failed)\n", gFails == 0 ? "ALL PASS" : "FAILURES", gFails);
   return gFails == 0 ? 0 : 1;
}
