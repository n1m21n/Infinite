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
      std::vector<std::string> verdicts; // one a want, once a whole bar has played after it (the agent's, never drawn)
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

   // The lanes of the live screen: each instrument's sound against the beat, and what is coming.
   struct Blip
   {
      double beat = 0.0, length = 0.0;
      int pitch = 60;
   };
   struct Lane
   {
      std::string name;             // the node's id if it has one, else its title
      std::string from;             // what sends it notes
      bool changing = false;        // the waiting or latest edit reaches it
      std::vector<float> peaks;     // 0..1, a column each from `from` to now
      std::vector<float> again;     // from now on: the bar before, which is what plays if nothing changes
      std::vector<Blip> notes;
   };
   struct Lanes
   {
      double from = 0.0, now = 0.0, to = 0.0, beatsPerBar = 4.0;
      int columns = 0;              // across from..to
      double change = -1.0;         // beat a waiting edit lands on; -1: none in sight
      std::string changeSays;
      std::vector<Lane> lanes;
   };
   Lanes ReadLanes();

   // What makes up the picture, for the small layer list on the screen: a 2D or 3D scene's layers (top first),
   // else the sources that feed the Output.
   struct PictureLayer
   {
      std::string name;
      bool changing = false;
   };
   struct PictureLayers
   {
      std::vector<PictureLayer> layers;
      std::string alsoChanging;     // a node the edit reaches that is none of them ("blur"), or ""
   };
   PictureLayers ReadPictureLayers();

   // Recording what is playing to the Desktop: the master sound, the Output's picture, or both. The person's
   // button only; the screen's own text and buttons are never in the file. LiveRecord.cpp.
   enum class Take { Sound, Picture, Both };
   bool StartTake(Take what);
   void StopTake();
   void TickRecording();
   void FinishTakes();   // quitting: close an open take so the file plays
   bool Recording();
   double RecordedSeconds();
   const std::string& TakeNote();   // "Saved to the Desktop: ...", or why not; "" until there is one
   double TakeNoteAt();             // app time it was said

   void DrawScreen();                        // LiveScreen.cpp
}
