// INFINITE_PHYSMODELTEST: the physically modelled instruments (Piano, String, Wind, Membrane, Metallic) stay in tune,
// speak at every setting, stop when let go, sound the same at every sample rate, and start on their own sample.
// Each check is a fault that was found by measuring the instruments on 2026-12-26.
#include "app/AppShared.h"
#include "nodes/CymbalNode.h"
#include "nodes/MembraneNode.h"
#include "nodes/MetallicNode.h"
#include "nodes/PianoNode.h"
#include "nodes/StringNode.h"
#include "nodes/WindNode.h"

namespace app
{
namespace
{
   struct PhysEvent
   {
      double at = 0.0;
      int note = 60;
      float velocity = 0.8f; // 0 = note-off
      int voice = 1;
      float bend = 0.0f;
      bool bendUpdate = false;
   };

   // Plays the events through the node's own audio path and returns the left channel.
   std::vector<float> PlayPhys(INode& node, double sr, double seconds, const std::vector<PhysEvent>& events, int block = 256)
   {
      auto* source = dynamic_cast<IAudioSource*>(&node);
      AudioNode* audio = source->GetAudioNode();
      NoteEventQueue inbox;
      audio->SetNoteInbox(&inbox, inbox.RegisterConsumer());
      static int sFrame = 0;
      node.CookIfNeeded(++sFrame); // a node cooks once per frame: a new one each time picks up changed controls
      audio->PrepareToPlay(sr, block);
      std::vector<float> l((size_t)block), r((size_t)block);
      float* ch[2] = { l.data(), r.data() };
      AudioBuffer buf;
      buf.channels = ch;
      buf.numChannels = 2;
      buf.numFrames = block;
      // Let the smoothed knobs land first, as they have by the time anyone plays.
      for (int k = 0; k < (int)(0.1 * sr / block) + 1; k++)
         audio->ProcessBlock(nullptr, 0, buf);
      const int total = (int)(seconds * sr);
      std::vector<float> out((size_t)total);
      size_t next = 0;
      for (int pos = 0; pos < total; pos += block)
      {
         for (; next < events.size() && (int)std::lround(events[next].at * sr) < pos + block; next++)
         {
            const PhysEvent& e = events[next];
            NoteEvent ev;
            ev.note = e.note;
            ev.velocity = e.velocity;
            ev.isNoteOn = !e.bendUpdate && e.velocity > 0.0f;
            ev.voiceId = e.voice;
            ev.bendSemitones = e.bend;
            ev.bendUpdate = e.bendUpdate;
            ev.frameOffset = std::max(0, (int)std::lround(e.at * sr) - pos);
            inbox.Push(ev);
         }
         audio->ProcessBlock(nullptr, 0, buf);
         for (int i = 0; i < block && pos + i < total; i++)
            out[(size_t)(pos + i)] = l[(size_t)i];
      }
      audio->SetNoteInbox(nullptr, -1);
      return out;
   }

   double PhysNoteHz(int note) { return 440.0 * std::exp2((note - 69) / 12.0); }

   // RMS in dB between two times.
   double PhysLevel(const std::vector<float>& x, double sr, double from, double to)
   {
      const size_t a = (size_t)(from * sr), b = std::min(x.size(), (size_t)(to * sr));
      double s = 0.0;
      for (size_t i = a; i < b; i++)
         s += (double)x[i] * x[i];
      return 10.0 * std::log10(std::max(1e-24, s / (double)std::max<size_t>(1, b - a)));
   }

   double PhysAmp(const std::vector<float>& x, double sr, double hz, size_t from, size_t to)
   {
      double re = 0.0, im = 0.0;
      const double n = (double)(to - from);
      for (size_t i = from; i < to; i++)
      {
         const double w = 0.5 - 0.5 * std::cos(2.0 * M_PI * (double)(i - from) / n);
         const double ph = 2.0 * M_PI * hz * (double)i / sr;
         re += w * x[i] * std::cos(ph);
         im += w * x[i] * std::sin(ph);
      }
      return std::sqrt(re * re + im * im) / n;
   }

   // How far the partial nearest `hz` sits from it, in cents.
   double PhysCents(const std::vector<float>& x, double sr, double hz, double from, double to)
   {
      const size_t a = (size_t)(from * sr), b = std::min(x.size(), (size_t)(to * sr));
      double best = 0.0, bestA = -1.0;
      for (int c = -90; c <= 90; c += 3)
      {
         const double v = PhysAmp(x, sr, hz * std::exp2(c / 1200.0), a, b);
         if (v > bestA)
         {
            bestA = v;
            best = c;
         }
      }
      double lo = best - 3.0, hi = best + 3.0;
      for (int it = 0; it < 14; it++)
      {
         const double m1 = lo + (hi - lo) / 3.0, m2 = hi - (hi - lo) / 3.0;
         if (PhysAmp(x, sr, hz * std::exp2(m1 / 1200.0), a, b) < PhysAmp(x, sr, hz * std::exp2(m2 / 1200.0), a, b))
            lo = m1;
         else
            hi = m2;
      }
      return 0.5 * (lo + hi);
   }

   // 1 = the sound repeats exactly once per period of the note; two pitches at once fall well short.
   double PhysSteadiness(const std::vector<float>& x, double sr, double hz, double from)
   {
      const size_t a = (size_t)(from * sr);
      const int len = 8192;
      double best = 0.0;
      for (int lag = (int)(0.96 * sr / hz); lag <= (int)(1.04 * sr / hz) + 1; lag++)
      {
         double xy = 0.0, xx = 0.0, yy = 0.0;
         for (int i = 0; i < len; i++)
         {
            const double p = x[a + (size_t)i], q = x[a + (size_t)(i + lag)];
            xy += p * q;
            xx += p * p;
            yy += q * q;
         }
         best = std::max(best, xy / std::sqrt(std::max(1e-24, xx * yy)));
      }
      return best;
   }
}

bool RunPhysModelFixture()
{
   bool ok = true;
   auto report = [&](bool good, const char* format, auto... values) {
      char line[256];
      snprintf(line, sizeof(line), format, values...);
      printf("PHYSMODELTEST %s  %s\n", line, good ? "OK" : "FAIL");
      ok = ok && good;
   };
   const double sr = 48000.0;
   const PhysEvent c4{ 0.0, 60 };

   // 1. In tune over each instrument's own range, at 48 and 96 kHz.
   for (int inst = 0; inst < WindNode::kInstrumentCount; inst++)
   {
      static const int kRange[WindNode::kInstrumentCount][3] = { { 50, 66, 86 }, { 49, 62, 78 }, { 60, 76, 94 }, { 36, 58, 82 } };
      double worst = 0.0, unsteady = 1.0;
      for (double rate : { 48000.0, 96000.0 })
         for (int note : kRange[inst])
         {
            WindNode n;
            n.instrument = inst;
            n.noise = 0.0f;
            const std::vector<float> y = PlayPhys(n, rate, 1.0, { { 0.0, note } });
            const double c = PhysCents(y, rate, PhysNoteHz(note), 0.5, 1.0);
            worst = std::fabs(c) > std::fabs(worst) ? c : worst;
            unsteady = std::min(unsteady, PhysSteadiness(y, rate, PhysNoteHz(note), 0.5));
         }
      report(std::fabs(worst) <= 7.0 && unsteady >= 0.93, "wind %s: worst %+.1f c (<= 7), repeats each period %.3f (>= 0.93)",
             WindNode::InstrumentNames()[(size_t)inst].c_str(), worst, unsteady);
   }
   {
      double worst = 0.0;
      for (double rate : { 48000.0, 192000.0 })
         for (int note : { 28, 48, 84 })
         {
            MetallicNode n;
            n.drive = 0.0f;
            const double m = PhysCents(PlayPhys(n, rate, 1.0, { { 0.0, note } }), rate, PhysNoteHz(note), 0.4, 1.0);
            MembraneNode d;
            d.tension = 0.0f;
            d.decay = 3.0f;
            const double t = PhysCents(PlayPhys(d, rate, 1.0, { { 0.0, note } }), rate, PhysNoteHz(note), 0.4, 1.0);
            PianoNode p;
            p.detune = 0.0f;
            const double g = PhysCents(PlayPhys(p, rate, 1.0, { { 0.0, note } }), rate, PhysNoteHz(note), 0.4, 1.0);
            worst = std::max({ worst, std::fabs(m), std::fabs(t), std::fabs(g) });
         }
      report(worst <= 2.0, "metallic, membrane and piano at 48 and 192 kHz: worst %.1f c (<= 2)", worst);
   }

   // 2. No setting makes a note vanish.
   {
      PianoNode p;
      p.tone = 1.0f;
      const double piano = PhysLevel(PlayPhys(p, sr, 0.5, { c4 }), sr, 0.0, 0.5);
      report(piano > -45.0, "piano with tone at 1: %.1f dB (> -45)", piano);

      WindNode w;
      const double mid = PhysLevel(PlayPhys(w, sr, 0.8, { c4 }), sr, 0.4, 0.8);
      w.tone = 1.0f;
      const double bright = PhysLevel(PlayPhys(w, sr, 0.8, { c4 }), sr, 0.4, 0.8);
      report(std::fabs(bright - mid) <= 3.0, "clarinet with tone at 1: %+.1f dB against 0.5 (within 3)", bright - mid);

      double softest = 0.0;
      for (int inst = 0; inst < WindNode::kInstrumentCount; inst++)
      {
         WindNode s;
         s.instrument = inst;
         s.breath = 0.2f;
         softest = std::min(softest, PhysLevel(PlayPhys(s, sr, 0.8, { { 0.0, 64, 0.1f } }), sr, 0.4, 0.8));
      }
      report(softest > -40.0, "a soft key at a low breath on every wind: quietest %.1f dB (> -40)", softest);

      double weakest = 0.0;
      for (float pressure : { 0.5f, 0.9f, 1.0f })
         for (float position : { 0.05f, 0.13f, 0.5f })
            for (int note : { 40, 76 })
            {
               StringNode s;
               s.exciter = StringNode::kBow;
               s.pressure = pressure;
               s.position = position;
               s.body = 0.0f;
               weakest = std::min(weakest, PhysLevel(PlayPhys(s, sr, 1.2, { { 0.0, note } }), sr, 0.7, 1.2));
            }
      report(weakest > -45.0, "bow from middling to full pressure: weakest %.1f dB (> -45)", weakest);

      // A strike is no longer than the note's period, so the top of the keyboard still sounds.
      StringNode s;
      s.exciter = StringNode::kStrike;
      s.body = 0.0f;
      const double top = PhysLevel(PlayPhys(s, sr, 0.3, { { 0.0, 96 } }), sr, 0.0, 0.3) - PhysLevel(PlayPhys(s, sr, 0.3, { c4 }), sr, 0.0, 0.3);
      MembraneNode d;
      d.instrument = MembraneNode::kHandpan;
      const double pan = PhysLevel(PlayPhys(d, sr, 0.3, { { 0.0, 91 } }), sr, 0.0, 0.3) - PhysLevel(PlayPhys(d, sr, 0.3, { c4 }), sr, 0.0, 0.3);
      report(top > -14.0 && pan > -14.0, "high strikes against C4: string %+.1f dB, handpan %+.1f dB (> -14)", top, pan);
   }

   // 3. What is let go stops, and nothing feeds itself.
   {
      WindNode w;
      w.instrument = WindNode::kFlute;
      const std::vector<float> y = PlayPhys(w, sr, 6.0, { { 0.0, 72 }, { 0.4, 72, 0.0f } });
      const double tail = PhysLevel(y, sr, 5.0, 6.0);
      report(tail < -120.0, "flute 5 s after its key is let go: %.1f dB (< -120)", tail);

      PianoNode p;
      p.decay = 1.0f;
      p.detune = 0.0f;
      const std::vector<float> z = PlayPhys(p, sr, 10.0, { { 0.0, 28, 0.9f, 1 }, { 0.0, 29, 0.9f, 2, -1.0f } });
      const double grow = PhysLevel(z, sr, 9.0, 10.0) - PhysLevel(z, sr, 2.0, 3.0);
      report(grow < -1.0, "two piano strings on one pitch, held at full decay: %+.1f dB from 2 to 9 s (< -1)", grow);

      MembraneNode d;
      d.instrument = MembraneNode::kTabla;
      d.decay = 1.0f;
      const std::vector<float> b = PlayPhys(d, sr, 3.0, { { 0.0, 96, 1.0f, 5 }, { 0.01, 96, 0.0f, 5, 12.0f, true } });
      const double held = PhysLevel(b, sr, 2.5, 3.0);
      report(held < -95.0 && d.ActiveVoices() == 0, "drum bent past the top of the band: %.1f dB left, %d voices (< -95, 0)", held, d.ActiveVoices());
   }

   // 4. One loudness at every sample rate.
   {
      double worst = 0.0;
      for (int which = 0; which < 5; which++)
      {
         double level[2];
         for (int k = 0; k < 2; k++)
         {
            const double rate = k == 0 ? 48000.0 : 192000.0;
            std::unique_ptr<INode> n;
            if (which <= 1)
            {
               auto s = std::make_unique<StringNode>();
               s->exciter = which == 0 ? StringNode::kPluck : StringNode::kStrike;
               s->hardness = 0.5f;
               s->body = 0.5f;
               n = std::move(s);
            }
            else if (which == 2)
               n = std::make_unique<PianoNode>();
            else if (which == 3)
               n = std::make_unique<MembraneNode>();
            else
               n = std::make_unique<MetallicNode>();
            level[k] = PhysLevel(PlayPhys(*n, rate, 0.5, { { 0.0, 48 } }), rate, 0.0, 0.5);
         }
         worst = std::max(worst, std::fabs(level[1] - level[0]));
      }
      report(worst <= 2.5, "192 kHz against 48 kHz: loudness moves %.1f dB at most (<= 2.5)", worst);
   }

   // 5. Metallic starts on the note's own sample and follows a bend.
   {
      MetallicNode n;
      const std::vector<float> y = PlayPhys(n, sr, 0.3, { { 0.1, 60 } }, 2048);
      size_t first = 0;
      while (first < y.size() && std::fabs(y[first]) < 1e-5f)
         first++;
      const double ms = 1000.0 * (double)first / sr;
      report(std::fabs(ms - 100.0) <= 1.0, "metallic note at 100 ms in a 2048-sample block starts at %.1f ms (within 1)", ms);
      n.decay = 6.0f;
      const std::vector<float> z = PlayPhys(n, sr, 1.2, { c4, { 0.3, 60, 0.0f, 1, 2.0f, true } });
      const double c = PhysCents(z, sr, PhysNoteHz(62), 0.6, 1.2);
      report(std::fabs(c) <= 2.0, "metallic bent up a tone: %+.1f c from it (<= 2)", c);
   }

   // 6. Taking a ringing voice for a new note does not click.
   {
      MembraneNode d;
      d.instrument = MembraneNode::kHandpan;
      d.decay = 8.0f;
      std::vector<PhysEvent> events;
      for (int k = 0; k < MembraneNode::kMaxVoices; k++)
         events.push_back({ 0.02 * k, 40 + 3 * k, 0.9f, k + 1 });
      events.push_back({ 1.0, 90, 0.01f, 99 });
      const std::vector<float> y = PlayPhys(d, sr, 1.1, events);
      double step = 0.0;
      for (size_t i = (size_t)sr - 8; i < (size_t)sr + 64; i++)
         step = std::max(step, (double)std::fabs(y[i] - 3.0f * y[i - 1] + 3.0f * y[i - 2] - y[i - 3]));
      report(step < 0.004, "ninth handpan note over eight ringing: step %.5f (< 0.004)", step);
   }

   // 7. Cymbal: the note sets the size, soft hits ring clean, hard hits throw energy upward.
   {
      auto bright = [](const std::vector<float>& y, double rate, double from, double to)
      {
         // How fast the wave moves for its size: rises with the share of high frequencies.
         double d = 0.0, e = 0.0;
         for (size_t i = (size_t)(from * rate) + 1; i < (size_t)(to * rate) && i < y.size(); i++)
         {
            d += std::pow((double)y[i] - y[i - 1], 2);
            e += std::pow((double)y[i], 2);
         }
         return e > 0.0 ? std::sqrt(d / e) : 0.0;
      };
      CymbalNode n;
      n.crash = 0.8f;
      const std::vector<float> soft = PlayPhys(n, sr, 1.0, { { 0.0, 48, 0.15f } });
      CymbalNode h;
      h.crash = 0.8f;
      const std::vector<float> hard = PlayPhys(h, sr, 1.0, { { 0.0, 48, 1.0f } });
      const double up = bright(hard, sr, 0.05, 0.4) / std::max(1e-9, bright(soft, sr, 0.05, 0.4));
      report(up > 2.0, "cymbal hard hit against soft: %.1f times brighter (> 2)", up);
      const double soft_dB = PhysLevel(soft, sr, 0.0, 0.5), hard_dB = PhysLevel(hard, sr, 0.0, 0.5);
      report(soft_dB > -50.0 && hard_dB > soft_dB + 6.0 && hard_dB < 0.0, "cymbal levels soft %.1f, hard %.1f dB", soft_dB, hard_dB);
      CymbalNode t;
      t.crash = 0.1f;
      const std::vector<float> ring = PlayPhys(t, sr, 1.5, { { 0.0, 48, 0.3f } });
      const double cents = PhysCents(ring, sr, PhysNoteHz(48), 0.3, 1.3);
      report(std::fabs(cents) <= 5.0, "cymbal lowest mode sits on the note: %+.1f c (<= 5)", cents);
      CymbalNode q;
      q.decay = 0.3f;
      const std::vector<float> gone = PlayPhys(q, sr, 4.0, { { 0.0, 60 } });
      const double tail = PhysLevel(gone, sr, 3.0, 4.0);
      report(tail < -120.0 && !q.Ringing(), "cymbal rings out and stops: %.1f dB (< -120)", tail);
      double worst = 0.0;
      CymbalNode a, b;
      worst = std::fabs(PhysLevel(PlayPhys(a, 48000.0, 0.5, { { 0.0, 48 } }), 48000.0, 0.0, 0.5) -
                        PhysLevel(PlayPhys(b, 96000.0, 0.5, { { 0.0, 48 } }), 96000.0, 0.0, 0.5));
      report(worst <= 2.5, "cymbal at 96 kHz against 48 kHz: %.1f dB apart (<= 2.5)", worst);
   }

   printf("PHYSMODELTEST %s\n", ok ? "OK" : "FAIL");
   return ok;
}
}
