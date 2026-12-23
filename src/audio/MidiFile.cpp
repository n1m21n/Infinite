#include "MidiFile.h"

#include <algorithm>
#include <cstdio>
#include "platform/AppPaths.h"

namespace MidiFile
{
   namespace
   {
      struct Reader
      {
         const uint8_t* p;
         const uint8_t* end;
         bool ok = true;

         size_t Left() const { return (size_t)(end - p); }
         uint8_t U8()
         {
            if (p >= end) { ok = false; return 0; }
            return *p++;
         }
         uint32_t U16() { const uint32_t a = U8(); return (a << 8) | U8(); }
         uint32_t U32() { const uint32_t a = U16(); return (a << 16) | U16(); }
         uint32_t VarLen()
         {
            uint32_t v = 0;
            for (int i = 0; i < 4; i++)
            {
               const uint8_t b = U8();
               v = (v << 7) | (b & 0x7f);
               if (!(b & 0x80))
                  break;
            }
            return v;
         }
         void Skip(size_t n)
         {
            if (n > Left()) { p = end; ok = false; return; }
            p += n;
         }
      };

      struct RawEvent
      {
         uint64_t tick;
         uint8_t note, velocity, track, channel;
         bool on;
         uint8_t release;
      };

   }

   bool Parse(const uint8_t* data, size_t size, Song& out, std::string& error)
   {
      out = Song();
      // RMID files wrap the SMF in a RIFF chunk, and some exporters leave junk before the header:
      // start at the first "MThd".
      size_t start = size;
      for (size_t i = 0; i + 14 <= size; i++)
         if (data[i] == 'M' && data[i + 1] == 'T' && data[i + 2] == 'h' && data[i + 3] == 'd')
         {
            start = i;
            break;
         }
      if (start == size)
      {
         error = "not a MIDI file";
         return false;
      }
      data += start;
      size -= start;
      Reader r { data, data + size };
      r.Skip(4);
      const uint32_t headerLen = r.U32();
      const uint32_t format = r.U16();
      const uint32_t numTracks = r.U16();
      const uint32_t division = r.U16();
      if (headerLen < 6) { error = "bad MIDI header"; return false; }
      r.Skip(headerLen - 6);
      if (format > 2) { error = "unknown MIDI format"; return false; }
      // Format 2 is independent sequences; they are played as parallel tracks like format 1.
      const bool smpte = (division & 0x8000) != 0;
      double ticksPerBeat = (double)division;
      if (smpte)
      {
         const int fps = 256 - (int)(division >> 8); // high byte is the negated frame rate
         const int sub = (int)(division & 0xFF);
         if (fps <= 0 || sub <= 0) { error = "bad SMPTE division"; return false; }
         ticksPerBeat = (double)fps * (double)sub / 2.0; // 2 beats per second
      }
      else if (division == 0) { error = "bad MIDI division"; return false; }

      std::vector<RawEvent> raw;
      int noteTracks = 0;
      for (uint32_t t = 0; t < numTracks && r.Left() >= 8; t++)
      {
         const uint8_t* tag = r.p;
         r.Skip(4);
         const uint32_t len = r.U32();
         if (!r.ok) break;
         const size_t take = std::min<size_t>(len, r.Left());
         Reader tr { r.p, r.p + take };
         r.Skip(take);
         if (!(tag[0] == 'M' && tag[1] == 'T' && tag[2] == 'r' && tag[3] == 'k'))
            continue;

         const size_t before = raw.size();
         uint64_t tick = 0;
         uint8_t status = 0;
         const uint8_t trackIdx = (uint8_t)std::min(noteTracks, 255);
         while (tr.Left() > 0 && tr.ok)
         {
            tick += tr.VarLen();
            uint8_t b = tr.U8();
            if (!tr.ok)
               break;
            if (b == 0xFF)
            {
               const uint8_t type = tr.U8();
               const uint32_t mlen = tr.VarLen();
               tr.Skip(mlen);
               if (type == 0x2F)
                  break;
               continue;
            }
            if (b == 0xF0 || b == 0xF7)
            {
               tr.Skip(tr.VarLen());
               continue;
            }
            uint8_t d1;
            if (b & 0x80)
            {
               status = b;
               d1 = tr.U8();
            }
            else
               d1 = b; // running status
            const uint8_t kind = status & 0xF0;
            if (kind == 0xC0 || kind == 0xD0)
               continue;
            const uint8_t d2 = tr.U8();
            if (!tr.ok)
               break;
            if (kind == 0x90 || kind == 0x80)
            {
               const bool on = kind == 0x90 && d2 > 0;
               raw.push_back({ tick, (uint8_t)(d1 & 0x7f), on ? (uint8_t)(d2 & 0x7f) : (uint8_t)0, trackIdx, (uint8_t)(status & 0x0F), on,
                  kind == 0x80 ? (uint8_t)(d2 & 0x7f) : (uint8_t)64 });
            }
         }
         if (raw.size() > before)
            noteTracks++;
      }
      if (raw.empty())
      {
         error = "no notes in file";
         return false;
      }

      // Offs before ons at the same tick so a re-struck note releases first.
      std::stable_sort(raw.begin(), raw.end(), [](const RawEvent& a, const RawEvent& b) {
         if (a.tick != b.tick) return a.tick < b.tick;
         return !a.on && b.on;
      });
      out.events.reserve(raw.size() + 16);
      // Notes still sounding at the end of the file get an off there, so a missing note-off never sticks.
      std::vector<Event> open;
      for (const RawEvent& e : raw)
      {
         Event ev;
         ev.beat = (double)e.tick / ticksPerBeat;
         ev.note = e.note;
         ev.velocity = e.velocity;
         ev.track = e.track;
         ev.channel = e.channel;
         ev.on = e.on;
         ev.release = e.release;
         out.events.push_back(ev);
         out.lengthBeats = std::max(out.lengthBeats, ev.beat);
         if (e.on)
         {
            out.noteCount++;
            out.lowNote = std::min(out.lowNote, e.note);
            out.highNote = std::max(out.highNote, e.note);
            open.push_back(ev);
         }
         else
            for (size_t i = 0; i < open.size(); i++)
               if (open[i].note == e.note && open[i].track == e.track && open[i].channel == e.channel)
               {
                  open.erase(open.begin() + (long)i);
                  break;
               }
      }
      for (Event off : open)
      {
         off.on = false;
         off.velocity = 0;
         off.beat = out.lengthBeats;
         out.events.push_back(off);
      }
      out.trackCount = noteTracks;
      return true;
   }

   bool Load(const std::string& path, Song& out, std::string& error)
   {
      FILE* f = AppPaths::OpenFile(path, "rb");
      if (!f)
      {
         error = "cannot open file";
         return false;
      }
      std::vector<uint8_t> bytes;
      uint8_t buf[65536];
      size_t n;
      while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
      {
         bytes.insert(bytes.end(), buf, buf + n);
         if (bytes.size() > (64u << 20))
            break;
      }
      fclose(f);
      return Parse(bytes.data(), bytes.size(), out, error);
   }

   std::vector<uint8_t> Encode(const std::vector<Note>& notes, double bpm)
   {
      constexpr int kDiv = 960; // Arrange::kPPQ, so a clip's ticks survive the file
      struct Ev
      {
         uint32_t tick;
         uint8_t status, a, b;
      };
      std::vector<Ev> evs;
      for (const Note& n : notes)
      {
         const uint32_t on = (uint32_t)std::max(0.0, n.beat * kDiv + 0.5);
         const uint32_t off = std::max(on + 1, (uint32_t)std::max(0.0, (n.beat + n.length) * kDiv + 0.5));
         const uint8_t ch = (uint8_t)(n.channel & 15);
         evs.push_back({ on, (uint8_t)(0x90 | ch), (uint8_t)(n.pitch & 127), (uint8_t)std::clamp<int>(n.velocity, 1, 127) });
         evs.push_back({ off, (uint8_t)(0x80 | ch), (uint8_t)(n.pitch & 127), (uint8_t)(n.release & 127) });
      }
      // Note-offs before note-ons at the same tick, so a repeated pitch is not cut.
      std::stable_sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
         return x.tick != y.tick ? x.tick < y.tick : (x.status & 0xF0) < (y.status & 0xF0);
      });
      std::vector<uint8_t> trk;
      const auto varLen = [&](uint32_t v) {
         uint8_t tmp[5];
         int k = 0;
         tmp[k++] = (uint8_t)(v & 0x7F);
         while ((v >>= 7) != 0)
            tmp[k++] = (uint8_t)((v & 0x7F) | 0x80);
         while (k > 0)
            trk.push_back(tmp[--k]);
      };
      const uint32_t us = (uint32_t)(60000000.0 / std::clamp(bpm, 20.0, 999.0));
      varLen(0);
      trk.insert(trk.end(), { 0xFF, 0x51, 0x03, (uint8_t)(us >> 16), (uint8_t)(us >> 8), (uint8_t)us });
      uint32_t last = 0;
      for (const Ev& e : evs)
      {
         varLen(e.tick - last);
         last = e.tick;
         trk.insert(trk.end(), { e.status, e.a, e.b });
      }
      varLen(0);
      trk.insert(trk.end(), { 0xFF, 0x2F, 0x00 });
      std::vector<uint8_t> out = { 'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, (uint8_t)(kDiv >> 8), (uint8_t)kDiv, 'M', 'T', 'r', 'k' };
      const uint32_t len = (uint32_t)trk.size();
      out.insert(out.end(), { (uint8_t)(len >> 24), (uint8_t)(len >> 16), (uint8_t)(len >> 8), (uint8_t)len });
      out.insert(out.end(), trk.begin(), trk.end());
      return out;
   }

   bool Save(const std::string& path, const std::vector<Note>& notes, double bpm, std::string& error)
   {
      const std::vector<uint8_t> bytes = Encode(notes, bpm);
      FILE* f = AppPaths::OpenFile(path, "wb");
      if (!f)
      {
         error = "cannot write file";
         return false;
      }
      const bool ok = fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
      fclose(f);
      if (!ok)
         error = "cannot write file";
      return ok;
   }
}
