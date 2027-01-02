#pragma once
// Live coding on a running patch: what is playing (ears and eyes), edits that land on the beat, and the way back.
// Design: docs/plans/live-coding/README.md. Main thread only.
#include "app/graph/LiveScore.h"

#include <string>
#include <vector>

namespace app::live
{
   // Once a frame: applies due edits, watches what they did, keeps the recent pictures.
   void Tick();

   struct Edit
   {
      int id = 0;
      std::string label;
      std::string node;                  // the node whose code or value changed, by title
      std::string before, after;         // that code or value
      double target = 0.0;               // beat it should land on
      double lateMs = 0.0;               // how late it was applied (negative: early, to be heard on the beat)
      double appliedBeat = -1.0;         // -1: still waiting
      std::string result;                // "" while waiting or being watched: "landed", "refused: ...", "taken back: ..."
      std::vector<std::string> wants;    // what it is meant to do ("brighter")
      std::vector<std::string> verdicts; // one a want, once a whole bar has played after it
      int wantsMet = 0;
   };

   const Edit* Waiting();                // the next one, or null
   const Edit* Latest();                 // the last one applied, or null
   double BeatsLeft(const Edit& e);

   bool Paused();
   void SetPaused(bool on);              // the person's; no command reaches it
   bool TakenOver();
   void SetTakenOver(bool on);
   bool Back(std::string& said);         // takes the last live edit back

   bool ScreenShown();
   void ShowScreen(bool on);

   struct Heard
   {
      bool any = false;
      float peakDb = -180.0f, rmsDb = -180.0f;
      std::vector<float> envelope;       // peak per slice, oldest first
   };
   Heard Listen(double seconds, int slices);

   // What the agent got the last time it listened and looked.
   struct Sensed
   {
      Heard heard;
      double heardAt = -1.0, sawAt = -1.0;   // app time; -1: not yet
      unsigned picture = 0;                  // a texture, top row first
      int width = 0, height = 0;
   };
   const Sensed& AgentSensed();

   const score::Bar* LastBar();              // the newest rated bar, or null

   void DrawScreen();                        // LiveScreen.cpp
}
