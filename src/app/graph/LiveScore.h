// The live score: one bar of what was played (notes), heard (the real output) and seen (the picture), each part
// rated 0..100 against a stated range, and their mean. It measures health and change, not taste.
// The parameters and why: docs/plans/live-coding/SCORE.md. Pure functions; Live.cpp gathers the input.
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace app::live::score
{
   struct Note
   {
      std::string voice;       // the node that played it
      double beat = 0.0;       // from the start of the bar
      double length = 0.0;     // beats; 0: still held at the bar's end
      int pitch = 60;
      float velocity = 1.0f;
   };

   struct Frame
   {
      double beat = 0.0;       // from the start of the bar
      std::vector<unsigned char> rgba;
   };

   struct Part
   {
      std::string name;        // "level"
      double value = 0.0;      // the measurement
      std::string unit;
      int points = 0;          // 0..100
      std::string word;        // "good", "too quiet"
   };

   struct Bar
   {
      int number = 0;
      double startBeat = 0.0;
      std::string notes, chords;                         // "lead: C4@1 E4@1.5"; "Am | F"
      std::vector<std::pair<std::string, double>> measures; // every number, by name, for before/after
      std::vector<Part> parts;
      int points = -1;                                   // mean of the parts; -1: nothing to rate
      std::vector<std::pair<int, int>> shape;            // the (slot, pitch) onsets, for repetition
      int sameBars = 0;                                  // bars in a row with the same notes

      double Measure(const char* name, double fallback = 0.0) const;
      bool Has(const char* name) const;
   };

   struct Input
   {
      double beatsPerBar = 4.0, sampleRate = 0.0;
      std::vector<Note> notes;
      std::vector<float> left, right;   // the bar's audio
      std::vector<Frame> frames;        // small pictures through the bar
      int width = 0, height = 0;
      const Bar* previous = nullptr;
   };

   Bar Rate(const Input& in);
   // The bar in plain words, a few short lines.
   std::string Text(const Bar& b);

   // What an edit was meant to do ("brighter", "busier"...). False when the word is not known.
   bool Known(const std::string& want);
   std::string Wants();                 // the known words
   // "brighter: yes (centre 900 -> 1500 Hz)". `met` says whether it moved that way by more than noise.
   std::string Judge(const std::string& want, const Bar& before, const Bar& after, bool& met);
}
