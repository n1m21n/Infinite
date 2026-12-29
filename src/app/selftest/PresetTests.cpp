// INFINITE_FACTORYPRESETTEST: the factory preset table (core/FactoryPresets).
//
// For every node type in the table:
//   COUNT    at least 8 presets, names unique
//   KEYS     every key a preset sets is a key the node saves
//   APPLY    after Apply the node saves back the preset's values
//   DISTINCT no two presets of a type save the same params
//   AUDIBLE  synths: a held note 60 through a real NoteEventQueue is finite and
//            over -60 dBFS RMS in its first 0.6 s
//            effects: 2 s of noise bursts comes out finite, over -60 dBFS, and
//            not equal to the input
//            notes: a held chord over 8 beats puts out note-ons, and no two
//            presets of a type put out the same notes
//            LFO, Random: the value moves over 16 beats
// Picture presets are rendered by INFINITE_PICTUREPRESETTEST (it needs GL).
// Headless (runs before glfwInit).
#include <sstream>
#include "app/AppShared.h"
#include "audio/AudioBuffer.h"
#include "audio/NoteEventQueue.h"
#include "core/Modulation.h"
#include "core/Transport.h"
#include "core/FactoryPresets.h"
#include "nodes/AudioEffectNode.h"

#include <chrono>
#include <cmath>
#include <set>
#include <thread>

namespace app
{
namespace
{
   constexpr int kBlock = 256;
   constexpr double kRate = 48000.0;
   constexpr double kAudibleDbfs = -60.0;

   using Params = std::vector<std::pair<std::string, std::string>>;

   const std::string* Find(const Params& p, const std::string& key)
   {
      for (const auto& kv : p)
         if (kv.first.size() > 2 && kv.first.compare(2, std::string::npos, key) == 0) // "f cutoff"
            return &kv.second;
      return nullptr;
   }

   bool SameValue(const std::string& a, const std::string& b)
   {
      if (a == b)
         return true;
      // A colour: compare each number.
      if (a.find(' ') != std::string::npos || b.find(' ') != std::string::npos)
      {
         std::istringstream ia(a), ib(b);
         std::string ta, tb;
         while (ia >> ta)
            if (!(ib >> tb) || !SameValue(ta, tb))
               return false;
         return !(ib >> tb);
      }
      char* ea = nullptr;
      char* eb = nullptr;
      const double da = strtod(a.c_str(), &ea);
      const double db = strtod(b.c_str(), &eb);
      if (ea == a.c_str() || eb == b.c_str())
         return false;
      return std::fabs(da - db) <= 1e-4 * std::max(1.0, std::fabs(db));
   }

   double Dbfs(double sumSq, size_t n) { return 10.0 * std::log10(std::max(1e-30, sumSq / (double)std::max<size_t>(1, n))); }

   struct Render
   {
      bool finite = true;
      double db = -300.0;
      bool differs = false;
   };

   Render RenderSynth(INode* node, AudioNode* audio)
   {
      Render out;
      NoteEventQueue queue;
      int frame = 1;
      audio->PrepareToPlay(kRate, kBlock);
      node->CookIfNeeded(frame++);
      const int cursor = queue.RegisterConsumer();
      int slot = 0;
      for (int i = 0; i < 8; i++)
         if (node->NoteInputSlot(i) != nullptr)
         {
            slot = i;
            break;
         }
      audio->SetNoteInbox(slot, &queue, cursor);
      NoteEvent e;
      e.note = 60;
      e.velocity = 1.0f;
      e.isNoteOn = true;
      e.voiceId = NextVoiceId();
      queue.Push(e);
      std::vector<float> l(kBlock), r(kBlock);
      float* ch[2] = { l.data(), r.data() };
      AudioBuffer buf;
      buf.channels = ch;
      buf.numChannels = 2;
      buf.numFrames = kBlock;
      double sum = 0.0;
      size_t n = 0;
      const int frames = (int)(kRate * 0.6);
      for (int done = 0; done < frames; done += kBlock)
      {
         node->CookIfNeeded(frame++);
         audio->ProcessBlock(nullptr, 0, buf);
         for (int i = 0; i < kBlock; i++)
         {
            if (!std::isfinite(l[(size_t)i]) || !std::isfinite(r[(size_t)i]))
               out.finite = false;
            sum += 0.5 * ((double)l[(size_t)i] * l[(size_t)i] + (double)r[(size_t)i] * r[(size_t)i]);
            n++;
         }
      }
      out.db = Dbfs(sum, n);
      out.differs = true;
      return out;
   }

   void StartTransport()
   {
      Transport& t = Transport::Instance();
      t.SetOfflineMode(false);
      t.SetLoop(false, 0.0, 4.0);
      t.SetPlaying(false);
      t.SetTempo(120.0f);
      t.Seek(0.0);
      t.NotifyAudioEngineStarted(kRate);
      t.SetPlaying(true);
   }

   void StopTransport()
   {
      Transport::Instance().SetPlaying(false);
      Transport::Instance().NotifyAudioEngineStopped();
   }

   // Every note-on a note node puts out over 8 beats at 120 bpm. A C major chord is held for
   // beats 0-1, 2-3 and 4-8, so pass-through nodes (echo, humanize) and held-note ones (arp) both speak.
   std::string RenderNotes(INode* node, int& noteOns)
   {
      noteOns = 0;
      std::string signature;
      int frame = 1;
      node->CookIfNeeded(frame++);
      INoteSource* src = dynamic_cast<INoteSource*>(node);
      AudioNode* audio = src->GetAudioNode();
      NoteEventQueue in;
      audio->PrepareToPlay(kRate, kBlock);
      for (int s = 0; s < 8; s++)
         if (node->NoteInputSlot(s) != nullptr)
         {
            audio->SetNoteInbox(s, &in, in.RegisterConsumer());
            break;
         }
      NoteEventQueue* out = audio->NoteOutbox();
      if (out == nullptr)
         return signature;
      const int cursor = out->RegisterConsumer();
      const double beat = kRate * 0.5;
      const double edges[] = { 0.0, 1.0, 2.0, 3.0, 4.0, 8.0 };
      const bool edgeOn[] = { true, false, true, false, true, false };
      int voices[3] = {};
      int edge = 0;
      std::vector<float> l(kBlock), r(kBlock);
      float* ch[2] = { l.data(), r.data() };
      AudioBuffer buf { ch, 2, kBlock };
      StartTransport();
      for (long long pos = 0; pos < (long long)(beat * 8.5); pos += kBlock)
      {
         while (edge < 6 && pos >= (long long)(edges[edge] * beat))
         {
            const int chord[3] = { 67, 60, 64 }; // out of pitch order, so "as played" differs from "up"
            for (int k = 0; k < 3; k++)
            {
               NoteEvent e;
               e.note = chord[k];
               e.velocity = 0.8f;
               e.isNoteOn = edgeOn[edge];
               if (e.isNoteOn)
                  voices[k] = NextVoiceId();
               e.voiceId = voices[k];
               in.Push(e);
            }
            edge++;
         }
         Transport::Instance().AdvanceAudioClock(kBlock);
         node->CookIfNeeded(frame++);
         audio->ProcessBlock(nullptr, 0, buf);
         NoteEvent got[64];
         int n;
         while ((n = out->Pop(cursor, got, 64)) > 0)
            for (int i = 0; i < n; i++)
               if (got[i].isNoteOn && !got[i].bendUpdate)
               {
                  noteOns++;
                  signature += std::to_string(pos + got[i].frameOffset) + ":" + std::to_string(got[i].note) + ":" +
                               std::to_string((int)std::lround(got[i].velocity * 1000.0f)) + " ";
               }
      }
      StopTransport();
      return signature;
   }

   // How far a modulator's value travels over 16 beats.
   float Travel(INode* node, IModulator* mod)
   {
      float lo = 1.0e9f, hi = -1.0e9f;
      int frame = 1;
      StartTransport();
      for (long long pos = 0; pos < (long long)(kRate * 8.0); pos += kBlock)
      {
         Transport::Instance().AdvanceAudioClock(kBlock);
         node->CookIfNeeded(frame++);
         const float v = mod->Value01();
         lo = std::min(lo, v);
         hi = std::max(hi, v);
      }
      StopTransport();
      return std::isfinite(hi - lo) && lo >= -0.001f && hi <= 1.001f ? hi - lo : -1.0f;
   }

   Render RenderEffect(INode* node, AudioNode* audio)
   {
      Render out;
      int frame = 1;
      audio->PrepareToPlay(kRate, kBlock);
      node->CookIfNeeded(frame++);
      if (AudioEffectNode* fx = dynamic_cast<AudioEffectNode*>(node))
         for (int t = 0; t < 400 && fx->KernelPreparing(); t++)
         {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            node->CookIfNeeded(frame++);
         }
      float il[kBlock], ir[kBlock], ol[kBlock], orr[kBlock];
      uint32_t seedR = 0x7654321u; // the right channel is its own noise, so width controls have a side signal
      float* iCh[2] = { il, ir };
      float* oCh[2] = { ol, orr };
      uint32_t seed = 0x1234567u;
      double sum = 0.0, diff = 0.0;
      size_t n = 0;
      const int frames = (int)(kRate * 2.0);
      for (int done = 0; done < frames; done += kBlock)
      {
         for (int i = 0; i < kBlock; i++)
         {
            // 125 ms of -6 dBFS noise every 500 ms: level for the dynamics
            // presets, gaps for the delay and reverb tails.
            const int pos = (done + i) % (int)(kRate * 0.5);
            seed = seed * 1664525u + 1013904223u;
            const float noise = ((float)(seed >> 8) / 8388608.0f - 1.0f) * 0.5f;
            seedR = seedR * 1664525u + 1013904223u;
            const float noiseR = ((float)(seedR >> 8) / 8388608.0f - 1.0f) * 0.5f;
            const bool burst = pos < (int)(kRate * 0.125);
            il[i] = burst ? noise : 0.0f;
            ir[i] = burst ? noiseR : 0.0f;
         }
         AudioBuffer in { iCh, 2, kBlock };
         AudioBuffer o { oCh, 2, kBlock };
         const AudioBuffer* ins[1] = { &in };
         node->CookIfNeeded(frame++);
         audio->ProcessBlock(ins, 1, o);
         for (int i = 0; i < kBlock; i++)
         {
            if (!std::isfinite(ol[i]) || !std::isfinite(orr[i]))
               out.finite = false;
            sum += 0.5 * ((double)ol[i] * ol[i] + (double)orr[i] * orr[i]);
            diff += ((double)ol[i] - il[i]) * ((double)ol[i] - il[i]);
            n++;
         }
      }
      out.db = Dbfs(sum, n);
      out.differs = Dbfs(diff, n) > -80.0;
      return out;
   }
}

bool RunFactoryPresetTest()
{
   int failures = 0;
   int total = 0;
   auto fail = [&](const std::string& type, const std::string& preset, const std::string& what) {
      printf("  [FAIL] %s / %s: %s\n", type.c_str(), preset.c_str(), what.c_str());
      failures++;
   };

   for (const std::string& type : FactoryPresets::Types())
   {
      const std::vector<FactoryPresets::Preset>& list = *FactoryPresets::For(type);
      std::unique_ptr<INode> probe(NodeFactory::Instance().MakeNode(type));
      if (!probe)
      {
         fail(type, "-", "no such node type");
         continue;
      }
      const bool isSynth = NodeFactory::Instance().CategoryOf(type) == "Synths";
      Params defaults;
      Patch::SaveParams(probe.get(), defaults);
      if (list.size() < 8)
         fail(type, "-", "fewer than 8 presets");

      std::set<std::string> names;
      std::set<std::string> phrases;
      std::vector<Params> saved;
      double quietest = 0.0;
      for (int i = 0; i < (int)list.size(); i++)
      {
         const FactoryPresets::Preset& p = list[(size_t)i];
         total++;
         if (!names.insert(p.name).second)
            fail(type, p.name, "duplicate name");
         for (const auto& kv : p.values)
            if (Find(defaults, kv.first) == nullptr)
               fail(type, p.name, "unknown key " + kv.first);

         std::unique_ptr<INode> node(NodeFactory::Instance().MakeNode(type));
         if (!FactoryPresets::Apply(node.get(), type, i))
         {
            fail(type, p.name, "Apply refused");
            continue;
         }
         Params after;
         Patch::SaveParams(node.get(), after);
         for (const auto& kv : p.values)
         {
            const std::string* got = Find(after, kv.first);
            if (got == nullptr || !SameValue(*got, kv.second))
               fail(type, p.name, kv.first + " reads back " + (got ? *got : std::string("(missing)")) + ", want " + kv.second);
         }
         for (size_t k = 0; k < saved.size(); k++)
            if (saved[k] == after)
               fail(type, p.name, "same params as " + list[k].name);
         saved.push_back(after);

         IAudioSource* src = dynamic_cast<IAudioSource*>(node.get());
         AudioNode* audio = src != nullptr ? src->GetAudioNode() : nullptr;
         if (src == nullptr && dynamic_cast<INoteSource*>(node.get()) != nullptr)
         {
            int noteOns = 0;
            const std::string phrase = RenderNotes(node.get(), noteOns);
            if (noteOns == 0)
               fail(type, p.name, "no notes out");
            else if (!phrases.insert(phrase).second)
               fail(type, p.name, "plays the same notes as another preset");
            continue;
         }
         if (src == nullptr && (type == "LFO" || type == "Random"))
         {
            const float travel = Travel(node.get(), dynamic_cast<IModulator*>(node.get()));
            if (travel < 0.01f)
               fail(type, p.name, "value does not move in 0..1 (travel " + std::to_string(travel) + ")");
            continue;
         }
         if (src == nullptr)
            continue;   // a picture, 3D or envelope preset: the read-back above is the check
         if (audio == nullptr)
         {
            fail(type, p.name, "no audio node");
            continue;
         }
         const Render r = isSynth ? RenderSynth(node.get(), audio) : RenderEffect(node.get(), audio);
         quietest = std::min(quietest, r.db);
         if (!r.finite)
            fail(type, p.name, "non-finite output");
         if (r.db < kAudibleDbfs)
            fail(type, p.name, "silent (" + std::to_string(r.db) + " dBFS)");
         if (!r.differs)
            fail(type, p.name, "output equals input");
      }
      if (dynamic_cast<IAudioSource*>(probe.get()) != nullptr)
         printf("  %-11s %2d presets, quietest %.1f dBFS\n", type.c_str(), (int)list.size(), quietest);
      else
         printf("  %-11s %2d presets\n", type.c_str(), (int)list.size());
   }

   printf("FACTORY PRESET TEST (%d presets, %d types): %s\n", total, (int)FactoryPresets::Types().size(),
          failures == 0 ? "OK" : "FAIL");
   return failures == 0;
}
}
