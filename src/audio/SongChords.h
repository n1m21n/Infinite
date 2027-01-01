#pragma once

#include <cmath>

#include "audio/MusicTime.h"
#include "audio/NoteTheory.h"
#include "core/Transport.h"

// The patch's chord progression (Transport holds it, next to the key and scale), as the note
// generators follow it. Audio thread safe.
namespace SongChords
{
   // The chord's pitch classes as a 12-bit mask, and its root's pitch class.
   inline unsigned Mask(int key, int scale, int degree, int type, int& rootPc)
   {
      int offsets[8];
      const int n = NoteTheory::ChordTypeOffsets(type, 3, offsets);
      unsigned mask = 0;
      rootPc = MusicTime::DegreeToNote(degree, 4, key, scale) % 12;
      for (int i = 0; i < n; i++)
         mask |= 1u << (MusicTime::DegreeToNote(degree + offsets[i], 4, key, scale) % 12);
      return mask;
   }

   // A generated note, moved to fit the song's chord: on a beat it becomes the nearest chord tone
   // (a low note on a bar's first beat takes the chord's root, as a bass does); between beats it
   // only has to be in the scale, so passing notes stay (unless `chordOnly`, as an arpeggio
   // wants). Unchanged with no progression set.
   inline int Follow(int note, double beats, int lo, int hi, bool chordOnly = false)
   {
      const Transport& tr = Transport::Instance();
      int degree = 0, type = 0;
      if (!tr.SongChordAt(beats, degree, type))
         return note;
      const float metric = NoteTheory::MetricStrength(beats, tr.BeatsPerBar());
      if (metric < 0.6f && !chordOnly)
         return MusicTime::SnapToScaleInRange(note, tr.Key(), tr.Scale(), lo, hi);
      int rootPc = 0;
      unsigned mask = Mask(tr.Key(), tr.Scale(), degree, type, rootPc);
      if (metric >= 1.0f && note < 48)
         mask = 1u << rootPc;
      for (int d = 0; d < 12; d++)
         for (const int n : { note - d, note + d })
            if (n >= lo && n <= hi && n >= 0 && n <= 127 && (mask & (1u << (n % 12))))
               return n;
      return note; // the range holds no chord tone
   }
}
