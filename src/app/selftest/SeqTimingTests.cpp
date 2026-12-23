// INFINITE_SEQTIMINGTEST: do notes land on their own sample? Headless, no device, no window.
//
// Real note nodes run against the real Transport, advanced the way AudioEngine::Process
// advances it (same Transport::BlockFrames segmentation), and every note's sample position
// is compared with the position computed from the beat grid. Covers several sample rates,
// block sizes and tempos, loop points, tempo changes, stop/start/seek, and the engine's own
// block path (metronome clicks) across a loop. Tolerance 1 sample.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "arrange/ArrangeModel.h"
#include "arrange/NoteSchedule.h"
#include "audio/AudioBuffer.h"
#include "audio/AudioEngine.h"
#include "audio/AudioNode.h"
#include "audio/NoteEventQueue.h"
#include "core/Transport.h"
#include "nodes/NoteNodes.h"
#include "nodes/PianoRollNode.h"

namespace
{
   int gFails = 0;
   int gChecks = 0;

   void Check(bool ok, const std::string& what)
   {
      gChecks++;
      if (ok)
         return;
      gFails++;
      if (gFails <= 40)
         printf("SEQTIMINGTEST FAIL %s\n", what.c_str());
   }

   struct Got
   {
      long long sample;
      int note;
      bool on;
      int voice;
   };

   // One note node on the engine's clock. A "callback" is `block` frames; the engine may cut
   // it into shorter pieces (loop wrap), and so does this.
   struct Rig
   {
      AudioNode* node = nullptr;
      int cursor = -1;
      double sr = 48000.0;
      int block = 512;
      long long pos = 0;
      std::vector<Got> got;
      std::vector<float> scratch;

      Rig(AudioNode* n, double rate, int blockSize, double bpm) : node(n), sr(rate), block(blockSize)
      {
         Transport& tr = Transport::Instance();
         tr.NotifyAudioEngineStopped();
         tr.SetPlaying(false);
         tr.SetLoop(false, 0.0, 0.0);
         tr.SetTempo((float)bpm);
         tr.Seek(0.0);
         tr.NotifyAudioEngineStarted(sr);
         node->PrepareToPlay(sr, blockSize);
         cursor = node->NoteOutbox()->RegisterConsumer();
         scratch.assign((size_t)std::max(blockSize, 1), 0.0f);
         tr.SetPlaying(true);
      }
      ~Rig()
      {
         Transport& tr = Transport::Instance();
         tr.SetPlaying(false);
         tr.SetLoop(false, 0.0, 0.0);
         tr.NotifyAudioEngineStopped();
      }

      void Segment(int frames)
      {
         float* ch[1] = { scratch.data() };
         AudioBuffer buf;
         buf.channels = ch;
         buf.numChannels = 1;
         buf.numFrames = frames;
         node->ProcessBlock(nullptr, 0, buf);
         NoteEvent ev[64];
         int n;
         while ((n = node->NoteOutbox()->Pop(cursor, ev, 64)) > 0)
         {
            for (int i = 0; i < n; i++)
               if (!ev[i].bendUpdate)
                  got.push_back({ pos + ev[i].frameOffset, ev[i].note, ev[i].isNoteOn, ev[i].voiceId });
            if (n < 64)
               break;
         }
         pos += frames;
      }
      void Callback()
      {
         Transport& tr = Transport::Instance();
         for (int done = 0; done < block;)
         {
            const int n = tr.BlockFrames(block - done);
            tr.AdvanceAudioClock(n);
            Segment(n);
            done += n;
         }
      }
      void RunUntil(long long sample)
      {
         while (pos < sample)
            Callback();
      }
   };

   struct Want
   {
      long long sample;
      int note;
      bool on;
   };

   // Every wanted event once, within 1 sample, and nothing else before `until`.
   void Compare(const std::vector<Got>& got, std::vector<Want> want, long long until, const std::string& label)
   {
      std::vector<bool> used(got.size(), false);
      int missing = 0, late = 0;
      std::string first;
      for (const Want& w : want)
      {
         if (w.sample >= until - 2)
            continue;
         int best = -1;
         long long bestD = 1LL << 60;
         for (size_t i = 0; i < got.size(); i++)
            if (!used[i] && got[i].note == w.note && got[i].on == w.on && std::llabs(got[i].sample - w.sample) < bestD)
            {
               best = (int)i;
               bestD = std::llabs(got[i].sample - w.sample);
            }
         if (best < 0 || bestD > 4096)
         {
            missing++;
            if (first.empty())
               first = "missing " + std::string(w.on ? "on " : "off ") + std::to_string(w.note) + " @" + std::to_string(w.sample);
            continue;
         }
         used[(size_t)best] = true;
         if (bestD > 1)
         {
            late++;
            if (first.empty())
               first = std::string(w.on ? "on " : "off ") + std::to_string(w.note) + " wanted @" + std::to_string(w.sample) +
                       " got @" + std::to_string(got[(size_t)best].sample);
         }
      }
      int extra = 0;
      for (size_t i = 0; i < got.size(); i++)
         if (!used[i] && got[i].sample < until - 2)
         {
            extra++;
            if (first.empty())
               first = std::string("extra ") + (got[i].on ? "on " : "off ") + std::to_string(got[i].note) + " @" +
                       std::to_string(got[i].sample);
         }
      Check(missing == 0 && late == 0 && extra == 0,
            label + ": missing " + std::to_string(missing) + ", off-time " + std::to_string(late) + ", extra " +
               std::to_string(extra) + " (" + first + ")");
   }

   // Notes still open once everything has been read: a voice that would hang.
   int Stuck(const std::vector<Got>& got)
   {
      std::map<int, int> open;
      for (const Got& g : got)
         open[g.voice] += g.on ? 1 : -1;
      int stuck = 0;
      for (const auto& v : open)
         if (v.second > 0)
            stuck++;
      return stuck;
   }

   struct Note
   {
      double on, off;
      int pitch;
   };

   std::unique_ptr<Arrange::NoteSchedule> Schedule(const std::vector<Note>& notes)
   {
      auto s = std::make_unique<Arrange::NoteSchedule>();
      uint32_t key = 1;
      for (const Note& n : notes)
      {
         Arrange::SchedNote out;
         out.on = n.on;
         out.off = n.off;
         out.pitch = (uint8_t)n.pitch;
         out.key = key++;
         s->notes.push_back(out);
      }
      return s;
   }

   // Inside [0, 4): on the loop start, between blocks, on the loop end; 67 sits at beat 4 (outside a
   // 4-beat loop) and must never be heard while looping.
   const std::vector<Note> kPhrase = { { 0.0, 0.25, 60 },  { 0.5, 0.75, 61 }, { 1.0, 1.5, 62 }, { 4.0 / 3.0, 1.6, 63 },
                                       { 2.0, 2.125, 64 }, { 2.75, 3.0, 65 }, { 3.5, 4.0, 66 }, { 4.0, 4.5, 67 } };

   void PianoRollCase(double sr, int block, double bpm, bool loop, double loopStart, double loopEnd)
   {
      PianoRollNode node;
      node.SetSchedule(Schedule(kPhrase));
      node.CookIfNeeded(1);
      Rig rig(node.GetAudioNode(), sr, block, bpm);
      Transport& tr = Transport::Instance();
      if (loop)
      {
         tr.SetLoop(true, loopStart, loopEnd);
         tr.SeekBeats(loopStart);
      }
      const double spb = sr * 60.0 / bpm;
      const int laps = loop ? 40 : 1;
      const double span = loop ? loopEnd - loopStart : 5.0;
      const double origin = loop ? loopStart : 0.0;
      const long long total = (long long)std::llround((double)laps * span * spb);
      rig.RunUntil(total + block);
      std::vector<Want> want;
      for (int k = 0; k < laps; k++)
         for (const Note& n : kPhrase)
         {
            if (loop && (n.on < loopStart - 1e-9 || n.on >= loopEnd - 1e-9))
               continue;
            const double on = (double)k * span + n.on - origin;
            const double off = (double)k * span + (loop ? std::min(n.off, loopEnd) : n.off) - origin;
            want.push_back({ (long long)std::floor(on * spb + 1e-6), n.pitch, true });
            want.push_back({ (long long)std::floor(off * spb + 1e-6), n.pitch, false });
         }
      char label[160];
      snprintf(label, sizeof(label), "piano roll sr %.0f block %d bpm %.1f loop %s [%.0f,%.0f)", sr, block, bpm, loop ? "on" : "off",
               loopStart, loopEnd);
      Compare(rig.got, want, total, label);
   }

   void TempoChange()
   {
      PianoRollNode node;
      std::vector<Note> notes;
      for (int i = 0; i < 64; i++)
         notes.push_back({ i * 0.5, i * 0.5 + 0.25, 40 + (i % 40) });
      node.SetSchedule(Schedule(notes));
      node.CookIfNeeded(1);
      const double sr = 48000.0;
      const int block = 512;
      Rig rig(node.GetAudioNode(), sr, block, 120.0);
      Transport& tr = Transport::Instance();
      // Two tempo changes, each at a block boundary: beat of sample n is piecewise linear.
      struct Span
      {
         long long sample;
         double beat, bpm;
      };
      std::vector<Span> spans { { 0, 0.0, 120.0 } };
      auto change = [&](double bpm) {
         const Span& s = spans.back();
         const double beat = s.beat + (double)(rig.pos - s.sample) * s.bpm / (60.0 * sr);
         tr.SetTempo((float)bpm);
         spans.push_back({ rig.pos, beat, bpm });
      };
      rig.RunUntil((long long)(sr * 2.0));
      change(174.0);
      rig.RunUntil((long long)(sr * 5.0));
      change(73.5);
      rig.RunUntil((long long)(sr * 9.0));
      auto sampleOf = [&](double beat) {
         const Span* s = &spans[0];
         for (const Span& c : spans)
            if (c.beat <= beat + 1e-9)
               s = &c;
         return s->sample + (long long)std::floor((beat - s->beat) * 60.0 / s->bpm * sr + 1e-6);
      };
      std::vector<Want> want;
      for (const Note& n : notes)
      {
         want.push_back({ sampleOf(n.on), n.pitch, true });
         want.push_back({ sampleOf(n.off), n.pitch, false });
      }
      Compare(rig.got, want, rig.pos, "piano roll across tempo changes");
   }

   // The UI thread stages a new tempo after the audio thread advanced the clock and before the
   // node runs. The block still belongs to the old tempo: a held note must not be cut.
   void TempoRace()
   {
      PianoRollNode node;
      node.SetSchedule(Schedule({ { 0.0, 16.0, 60 } }));
      node.CookIfNeeded(1);
      Rig rig(node.GetAudioNode(), 48000.0, 512, 120.0);
      Transport& tr = Transport::Instance();
      for (int i = 0; i < 40; i++)
         rig.Callback();
      for (int i = 0; i < 40; i++)
      {
         tr.AdvanceAudioClock(512);
         tr.SetTempo(i % 2 ? 90.0f : 180.0f);
         rig.Segment(512);
      }
      int ons = 0, offs = 0;
      for (const Got& g : rig.got)
         (g.on ? ons : offs)++;
      Check(ons == 1 && offs == 0, "tempo change mid-block cut a held note: ons " + std::to_string(ons) + " offs " + std::to_string(offs));
   }

   void StopStartSeek(double sr, int block)
   {
      PianoRollNode node;
      node.SetSchedule(Schedule({ { 0.0, 3.0, 60 }, { 1.0, 3.0, 64 }, { 2.0, 2.5, 67 } }));
      node.CookIfNeeded(1);
      Rig rig(node.GetAudioNode(), sr, block, 120.0);
      Transport& tr = Transport::Instance();
      const double spb = sr * 0.5;
      const std::string tag = " sr " + std::to_string((int)sr) + " block " + std::to_string(block);

      rig.RunUntil((long long)(1.5 * spb));
      const long long stopAt = rig.pos;
      tr.SetPlaying(false);
      rig.Callback();
      int offs = 0;
      long long lastOff = -1;
      for (const Got& g : rig.got)
         if (!g.on)
         {
            offs++;
            lastOff = g.sample;
         }
      Check(offs == 2 && lastOff == stopAt, "stop releases held notes on its first block" + tag);
      Check(Stuck(rig.got) == 0, "stop leaves nothing stuck" + tag);

      tr.SeekBeats(0.0);
      tr.SetPlaying(true);
      rig.got.clear();
      const long long start = rig.pos;
      rig.RunUntil(start + (long long)(1.5 * spb));
      Check(!rig.got.empty() && rig.got.front().on && rig.got.front().note == 60 && rig.got.front().sample == start,
            "start plays the note at beat 0 on the first sample" + tag);

      // Seek back while 60 and 64 sound: both released, 60 struck again at once.
      rig.got.clear();
      const long long seekAt = rig.pos;
      tr.SeekBeats(0.0);
      rig.Callback();
      int released = 0, struck = 0;
      for (const Got& g : rig.got)
         if (g.sample == seekAt)
            (g.on ? struck : released)++;
      Check(released == 2 && struck == 1, "seek releases held notes and restarts: released " + std::to_string(released) +
                                             " struck " + std::to_string(struck) + tag);
      tr.SetPlaying(false);
      rig.Callback();
   }

   // Note Sequencer: eight 1/16 steps through a 2-beat loop.
   void SequencerLoop(double sr, int block, double bpm)
   {
      std::unique_ptr<INode> owner(NoteSequencerNode::Create());
      auto* seq = static_cast<NoteSequencerNode*>(owner.get());
      seq->steps = 8;
      seq->rateMode = 0;
      seq->rateBeats = 0.25f;
      seq->gatePercent = 50.0f;
      for (int i = 0; i < 8; i++)
      {
         seq->stepNote[i] = 60 + i;
         seq->stepEnabled[i] = true;
      }
      seq->CookIfNeeded(1);
      Rig rig(seq->GetAudioNode(), sr, block, bpm);
      Transport::Instance().SetLoop(true, 0.0, 2.0);
      const double spb = sr * 60.0 / bpm;
      const long long total = (long long)std::llround(2.0 * 40 * spb);
      rig.RunUntil(total + block);
      std::vector<Want> want;
      for (int k = 0; k < 40 * 8; k++)
         want.push_back({ (long long)std::llround(k * 0.25 * spb), 60 + (k % 8), true });
      std::vector<Got> ons;
      for (const Got& g : rig.got)
         if (g.on)
            ons.push_back(g);
      char label[128];
      snprintf(label, sizeof(label), "note sequencer loop sr %.0f block %d bpm %.1f", sr, block, bpm);
      Compare(ons, want, total, label);
      Transport::Instance().SetPlaying(false);
      for (int i = 0; i < (int)(sr / block) + 2; i++)
         rig.Callback();
      Check(Stuck(rig.got) == 0, std::string("stuck after stop: ") + label);
   }

   // The engine's own block path: metronome clicks through a 2-beat loop.
   void EngineLoopClicks(double sr, int block, double bpm)
   {
      AudioEngine& engine = AudioEngine::Instance();
      Transport& tr = Transport::Instance();
      tr.NotifyAudioEngineStopped();
      tr.SetPlaying(false);
      tr.SetTempo((float)bpm);
      tr.Seek(0.0);
      tr.NotifyAudioEngineStarted(sr);
      tr.SetLoop(true, 0.0, 2.0);
      tr.SetPlaying(true);
      engine.SetMetronome(true, 1.0f, false);
      std::vector<float> l((size_t)block), r((size_t)block);
      float* ch[2] = { l.data(), r.data() };
      const double spb = sr * 60.0 / bpm;
      const long long total = (long long)(spb * 2.0 * 12);
      std::vector<long long> onsets;
      long long pos = 0, lastLoud = -100000;
      while (pos < total)
      {
         std::fill(l.begin(), l.end(), 0.0f);
         std::fill(r.begin(), r.end(), 0.0f);
         engine.ProcessForTest(ch, 2, block, sr);
         for (int i = 0; i < block; i++)
            if (std::fabs(l[(size_t)i]) > 1e-3f)
            {
               // The click lasts 60 ms; a new onset follows at least that much quiet or the sine's restart.
               if (pos + i - lastLoud > (long long)(0.1 * sr))
                  onsets.push_back(pos + i);
               lastLoud = pos + i;
            }
         pos += block;
      }
      engine.SetMetronome(false, 1.0f, false);
      tr.SetPlaying(false);
      tr.SetLoop(false, 0.0, 0.0);
      tr.NotifyAudioEngineStopped();
      int bad = 0;
      std::string first;
      const int beats = 24;
      while (!onsets.empty() && onsets.back() >= total - 2) // the click on the last lap's edge
         onsets.pop_back();
      for (int k = 0; k < beats; k++)
      {
         // The first audible sample is one after the onset (a sine starts at zero).
         const long long want = (long long)std::llround(k * spb) + 1;
         bool found = false;
         for (long long o : onsets)
            found = found || std::llabs(o - want) <= 2;
         if (!found && bad++ == 0)
            first = "beat " + std::to_string(k) + " wanted @" + std::to_string(want);
      }
      char label[128];
      snprintf(label, sizeof(label), "engine loop clicks sr %.0f block %d bpm %.1f: ", sr, block, bpm);
      Check(bad == 0 && (int)onsets.size() == beats,
            label + std::to_string(bad) + " off-time, " + std::to_string(onsets.size()) + " onsets for " + std::to_string(beats) +
               " beats " + first);
   }
}

namespace app
{
// An Arrange lane edit republishes the whole topology. Muting, soloing or turning a lane
// down while it plays must ramp, not step; the same for pause, stop and resume.
struct ConstantNode : public AudioNode
{
   void ProcessBlock(const AudioBuffer* const*, int, AudioBuffer& out) override
   {
      for (int ch = 0; ch < out.numChannels; ch++)
         std::fill(out.channels[ch], out.channels[ch] + out.numFrames, 0.5f);
   }
};

void LaneEditClicks(double sr, int block)
{
   struct Settings { float lane = 1.0f, clip = 1.0f, panL = 1.0f, panR = 1.0f; };
   ConstantNode node;
   AudioEngine& engine = AudioEngine::Instance();
   Transport& tr = Transport::Instance();
   auto publish = [&](const Settings& s, bool withLane = true, double clipEnd = 1000.0) {
      AudioTopology t;
      AudioTopologyEntry e;
      e.node = &node;
      e.outputBufferIndices[0] = e.outputBufferIndex = 0;
      t.order.push_back(e);
      t.numBuffers = 1;
      ClipWindow w;
      w.clipId = 1;
      w.endBeat = clipEnd;
      w.gain = s.clip;
      w.panL = s.panL;
      w.panR = s.panR;
      t.clipWindows.push_back(w);
      AudioTerminal term;
      term.bufferIndex = 0;
      term.rampKey = 7;
      term.laneGain = s.lane;
      term.windowOffset = 0;
      term.numWindows = 1;
      if (withLane)
         t.terminalBufferIndices.push_back(term);
      engine.SetTopology(std::move(t));
   };
   struct Edit { const char* name; Settings to; float wantL, wantR; };
   const Edit edits[] = {
      { "mute or solo", { 0.0f, 1.0f, 1.0f, 1.0f }, 0.0f, 0.0f },
      { "track volume", { 0.25f, 1.0f, 1.0f, 1.0f }, 0.125f, 0.125f },
      { "track pan", { 1.0f, 1.0f, 1.4142135f, 0.0f }, -1.0f, 0.0f },
      { "clip gain", { 1.0f, 0.1f, 1.0f, 1.0f }, 0.05f, 0.05f },
      { "pause", {}, 0.0f, 0.0f },
      { "track disabled or deleted", {}, 0.0f, 0.0f },
      { "clip disabled or deleted", {}, 0.0f, 0.0f },
   };
   for (const Edit& edit : edits)
   {
      const bool pause = std::string(edit.name) == "pause";
      tr.NotifyAudioEngineStopped();
      tr.SetPlaying(false);
      tr.SetLoop(false, 0.0, 0.0);
      tr.SetTempo(120.0f);
      tr.Seek(0.0);
      tr.NotifyAudioEngineStarted(sr);
      publish(Settings());
      tr.SetPlaying(true);
      std::vector<float> l((size_t)block), r((size_t)block);
      float* ch[2] = { l.data(), r.data() };
      float lastL = 0.0f, lastR = 0.0f, step = 0.0f;
      const int before = (int)(0.05 * sr / block) + 1, after = (int)(0.05 * sr / block) + 1;
      for (int b = 0; b < before + after; b++)
      {
         if (b == before)
         {
            if (pause)
               tr.SetPlaying(false);
            else if (std::string(edit.name) == "track disabled or deleted")
               publish(Settings(), false);
            else if (std::string(edit.name) == "clip disabled or deleted")
               publish(Settings(), true, 0.01); // the clip under the playhead is gone, the lane stays
            else
               publish(edit.to);
         }
         std::fill(l.begin(), l.end(), 0.0f);
         std::fill(r.begin(), r.end(), 0.0f);
         engine.ProcessForTest(ch, 2, block, sr);
         for (int i = 0; i < block; i++)
         {
            // Skip the first 10 ms: the clip's own onset.
            if (b * block + i > (int)(0.01 * sr))
               step = std::max({ step, std::fabs(l[(size_t)i] - lastL), std::fabs(r[(size_t)i] - lastR) });
            lastL = l[(size_t)i];
            lastR = r[(size_t)i];
         }
      }
      char what[160];
      snprintf(what, sizeof(what), "%s at %.0f/%d: largest sample step %.4f", edit.name, sr, block, step);
      if (sr == 48000.0 && block == 512)
         printf("SEQTIMINGTEST %s\n", what);
      Check(step < 0.01f, what);
      const bool panned = edit.wantL < 0.0f;
      Check(panned ? (std::fabs(lastR) < 1e-4f && lastL > 0.4f)
                   : (std::fabs(lastL - edit.wantL) < 1e-4f && std::fabs(lastR - edit.wantR) < 1e-4f),
            std::string(edit.name) + " reaches its new level");
   }
   tr.SetPlaying(false);
   tr.NotifyAudioEngineStopped();
   engine.SetTopology(AudioTopology{});
}

bool RunSeqTimingTest()
{
   setvbuf(stdout, nullptr, _IONBF, 0);
   gFails = gChecks = 0;
   const double rates[] = { 44100.0, 48000.0, 96000.0 };
   const int blocks[] = { 64, 512, 1024 };
   const double tempos[] = { 60.0, 120.0, 137.5, 200.0 };
   for (double sr : rates)
      for (int block : blocks)
      {
         for (double bpm : tempos)
         {
            PianoRollCase(sr, block, bpm, false, 0.0, 0.0);
            PianoRollCase(sr, block, bpm, true, 0.0, 4.0);
            PianoRollCase(sr, block, bpm, true, 1.0, 3.0);
            SequencerLoop(sr, block, bpm);
         }
         StopStartSeek(sr, block);
         EngineLoopClicks(sr, block, 137.5);
         LaneEditClicks(sr, block);
      }
   TempoChange();
   TempoRace();
   printf("SEQTIMINGTEST %s (%d checks, %d failed)\n", gFails == 0 ? "OK" : "FAIL", gChecks, gFails);
   return gFails == 0;
}
}
