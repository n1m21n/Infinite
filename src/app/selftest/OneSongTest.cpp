// INFINITE_ONESONGTEST: the generators that share the patch's chord progression and phrase
// length. The real nodes, driven block by block on a transport tick, with their note output read
// back: notes fit the bar's chord, phrases resolve and fill, off changes nothing, and the
// progression survives save and load.
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "audio/AudioBuffer.h"
#include "audio/AudioNode.h"
#include "audio/NoteEventQueue.h"
#include "audio/SongChords.h"
#include "core/INode.h"
#include "core/NodeFactory.h"
#include "core/Patch.h"
#include "core/Transport.h"
#include "nodes/NoteNodes.h"
#include "nodes/PredictiveNotesNode.h"
#include "nodes/PredictiveRhythmNode.h"

namespace
{
   struct Hit
   {
      double beat;
      int note;
      float velocity;
   };

   // C major, I V vi IV.
   const int kDegrees[4] = { 0, 4, 5, 3 };
   const int kTypes[4] = { 0, 0, 0, 0 };

   void SetSong(bool chords)
   {
      Transport& tr = Transport::Instance();
      tr.SetKey(0);
      tr.SetScale(0);
      tr.SetSongChords(chords ? 4 : 0, kDegrees, kTypes);
   }

   // The note-ons of `beats` beats of `node`, from the top.
   std::vector<Hit> Play(INode& node, double beats)
   {
      const int frames = 256;
      std::vector<float> left(frames), right(frames);
      float* chans[2] = { left.data(), right.data() };
      AudioBuffer out;
      out.channels = chans;
      out.numChannels = 2;
      out.numFrames = frames;

      Transport& tr = Transport::Instance();
      tr.SetTempo(120.0f);
      tr.SetPlaying(true);
      tr.Seek(0.0);
      AudioNode* audio = dynamic_cast<INoteSource&>(node).GetAudioNode();
      node.CookIfNeeded(1);
      audio->PrepareToPlay(48000.0, frames);
      NoteEventQueue* box = audio->NoteOutbox();
      const int cursor = box->RegisterConsumer();
      std::vector<Hit> hits;
      while (true)
      {
         tr.Tick((float)frames / 48000.0f);
         const double start = tr.BlockStartBeats();
         if (start >= beats)
            break;
         audio->ProcessBlock(nullptr, 0, out);
         NoteEvent events[64];
         const int n = box->Pop(cursor, events, 64);
         for (int i = 0; i < n; i++)
            if (events[i].isNoteOn)
               hits.push_back({ start + events[i].frameOffset * 2.0 / 48000.0, events[i].note, events[i].velocity });
      }
      tr.SetPlaying(false);
      return hits;
   }

   // Whether `note` belongs to the chord of the bar holding `beat`.
   bool InChord(int note, double beat)
   {
      int degree = 0, type = 0, root = 0;
      if (!Transport::Instance().SongChordAt(beat, degree, type))
         return false;
      return (SongChords::Mask(0, 0, degree, type, root) & (1u << (note % 12))) != 0;
   }

   int gFailed = 0;
   void Check(bool ok, const char* what, int got)
   {
      std::printf("ONESONGTEST %s (%d) %s\n", what, got, ok ? "OK" : "FAIL");
      gFailed += ok ? 0 : 1;
   }

   template <class T>
   std::unique_ptr<T> Make()
   {
      return std::make_unique<T>();
   }
}

bool RunOneSongTest()
{
   gFailed = 0;

   // 1. The Chorder plays the song's chords, not its own.
   {
      SetSong(true);
      auto n = Make<ChorderNode>();
      n->followChords = true;
      n->rateBeats = 1.0f;
      n->strumMs = n->humanizeTimingMs = n->upperHarmonics = 0.0f;
      const std::vector<Hit> hits = Play(*n, 16.0);
      int wrong = 0;
      for (const Hit& h : hits)
         wrong += InChord(h.note, h.beat + 0.01) ? 0 : 1;
      Check(hits.size() >= 30, "chorder plays", (int)hits.size());
      Check(wrong == 0, "chorder notes outside the bar's chord", wrong);
   }

   // 2. The random generator lands on chord tones on the beat, and a low bar start takes the root.
   {
      SetSong(true);
      auto n = Make<RandomNoteGeneratorNode>();
      n->followChords = true;
      n->rangeLow = 36;
      n->rangeHigh = 47;
      n->rateBeats = 0.5f;
      const std::vector<Hit> hits = Play(*n, 32.0);
      int wrong = 0, wrongRoot = 0, bars = 0;
      for (const Hit& h : hits)
      {
         const double nearest = std::round(h.beat);
         if (std::fabs(h.beat - nearest) > 0.02)
            continue;
         wrong += InChord(h.note, nearest) ? 0 : 1;
         if (std::fmod(nearest, 4.0) == 0.0)
         {
            int degree = 0, type = 0, root = 0;
            Transport::Instance().SongChordAt(nearest, degree, type);
            SongChords::Mask(0, 0, degree, type, root);
            wrongRoot += h.note % 12 == root ? 0 : 1;
            bars++;
         }
      }
      Check(bars >= 7, "bass bar starts heard", bars);
      Check(wrong == 0, "on-beat notes outside the chord", wrong);
      Check(wrongRoot == 0, "bar starts that are not the root", wrongRoot);
   }

   // 3. The arpeggiator with nothing wired in arpeggiates the song.
   {
      SetSong(true);
      auto n = Make<ArpeggiatorNode>();
      n->followChords = true;
      n->rateBeats = 0.25f;
      const std::vector<Hit> hits = Play(*n, 16.0);
      int wrong = 0;
      for (const Hit& h : hits)
         wrong += InChord(h.note, h.beat + 0.01) ? 0 : 1;
      Check(hits.size() >= 60, "arpeggio plays with no input", (int)hits.size());
      Check(wrong == 0, "arpeggio notes outside the chord", wrong);
   }

   // 4. Off is off: with following off, a progression changes no note.
   {
      std::vector<Hit> runs[2];
      for (int i = 0; i < 2; i++)
      {
         SetSong(i == 1);
         auto n = Make<RandomNoteGeneratorNode>();
         runs[i] = Play(*n, 16.0);
      }
      int differ = runs[0].size() == runs[1].size() ? 0 : 1;
      for (size_t i = 0; i < runs[0].size() && differ == 0; i++)
         differ += runs[0][i].note == runs[1][i].note && runs[0][i].velocity == runs[1][i].velocity ? 0 : 1;
      Check(differ == 0 && !runs[0].empty(), "not following: notes changed by a progression", differ);
   }

   // 5. Predictive Notes in phrases: one key note on each phrase's last beat, nothing after it.
   {
      SetSong(false);
      auto n = Make<PredictiveNotesNode>();
      n->SweepPrepare();
      n->phraseBars = 4;
      n->stray = 0.5f;
      const std::vector<Hit> hits = Play(*n, 64.0);
      int endings = 0, extra = 0, early = 0, late = 0;
      float earlySum = 0.0f, lateSum = 0.0f;
      for (const Hit& h : hits)
      {
         const double into = std::fmod(h.beat + 1e-3, 16.0);
         if (into >= 15.0)
         {
            if (std::fabs(into - 15.0) < 0.02 && h.note % 12 == 0)
               endings++;
            else
               extra++;
         }
         else if (into < 4.0)
         {
            early++;
            earlySum += h.velocity;
         }
         else if (into >= 8.0 && into < 12.0)
         {
            late++;
            lateSum += h.velocity;
         }
      }
      Check(endings == 4, "phrases that end on the key note", endings);
      Check(extra == 0, "other notes in a phrase's last beat", extra);
      Check(early > 0 && late > 0 && lateSum / late > earlySum / early, "third bar louder than the first",
            late > 0 && early > 0 ? (int)(100.0f * (lateSum / late) / (earlySum / early)) : 0);
   }

   // 6. Predictive Rhythm fills into the turn.
   {
      int inFill[2] = { 0, 0 };
      for (int i = 0; i < 2; i++)
      {
         SetSong(false);
         auto n = Make<PredictiveRhythmNode>();
         n->SweepPrepare();
         n->stray = 0.0f;
         n->phraseBars = i == 0 ? 0 : 4;
         for (const Hit& h : Play(*n, 64.0))
            inFill[i] += std::fmod(h.beat + 1e-3, 16.0) >= 15.0 ? 1 : 0;
      }
      Check(inFill[1] >= inFill[0] + 12, "extra hits in the last beat of four phrases", inFill[1] - inFill[0]);
   }

   // 7. Saved and loaded, and absent from a patch that has none.
   {
      Patch::Data data;
      std::string text, error;
      Patch::WriteText(data, text);
      Check(text.find("songchords") == std::string::npos, "no line without a progression", 0);
      data.transport.chordSteps = 4;
      for (int i = 0; i < 4; i++)
         data.transport.chordDegree[i] = kDegrees[i];
      data.transport.chordDegree[1] = -1;
      data.transport.chordType[2] = 1;
      Patch::WriteText(data, text);
      Patch::Data back;
      Patch::ReadText(text, back, error); // refuses a patch with no nodes, after reading every line
      Check(back.transport.chordSteps == 4 && back.transport.chordDegree[1] == -1 &&
               back.transport.chordDegree[3] == 3 && back.transport.chordType[2] == 1,
            "progression survives save and load", back.transport.chordSteps);
   }

   SetSong(false);
   std::printf("ONESONGTEST %s\n", gFailed == 0 ? "ALL OK" : "FAILED");
   return gFailed == 0;
}
