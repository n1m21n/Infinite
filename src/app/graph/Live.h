#pragma once
// Live coding on a running patch: what is playing (ears and eyes), edits that land on the beat, and the way back.
// Design: docs/plans/live-coding/README.md. Main thread only.
#include "app/graph/LiveScore.h"

#include "json.hpp"

#include <cstdint>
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

   // One list of what changed while the screen was live: the agent's edits and what the person did by hand.
   struct LogEntry
   {
      int id = 0;
      double beat = 0.0;
      bool person = false;
      std::string layer, what;
      uint64_t uid = 0;
      bool undoable = false;             // it changed the patch, so going back can take it back
      bool undone = false;
      // How it is taken back: the values it replaced, or (a change of the patch's shape) the undo depth before it.
      struct Was
      {
         uint64_t uid = 0;
         std::string name, value;
      };
      std::vector<Was> was;
      unsigned long long depth = 0;
      bool structural = false;
      int edit = -1;                     // the agent's edit it is, or -1
   };
   const std::vector<LogEntry>& Changes();  // oldest first
   int Note(LogEntry change);               // adds one; returns its id
   void Noted(uint64_t uid, const std::string& what);   // something the person did that changes no patch value
   // Puts the patch back as it was just after change `id` (0: before the first): everything newer is taken back.
   // The agent may not take back the person's changes.
   bool GoBack(int id, bool person, std::string& said);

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
      uint64_t uid = 0;             // its node
      int shade = 0;                // which layer colour is its own
      bool held = false;            // the person's: the agent's edits to it are refused
      bool muted = false;           // muted, or left out by another layer's solo
      bool changing = false;        // the waiting or latest edit reaches it
      std::vector<float> peaks;     // 0..1, a column each from `from` to now
      std::vector<float> again;     // from now on: the bar before, which is what plays if nothing changes
      std::vector<Blip> notes;
      float level = 0.0f;           // what it is sending now, 0..1 (more is clipping), falling gently
      bool clipped = false;         // it reached full in the last moments
      bool input = false;           // a microphone or line input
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
      uint64_t uid = 0;             // its node; 0: a layer with none (paint, text)
      bool held = false;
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
   bool StartTake(Take what, uint64_t layer = 0);   // layer: record only that node's sound
   void StopTake();
   void TickRecording();
   void FinishTakes();   // quitting: close an open take so the file plays
   bool Recording();
   double RecordedSeconds();
   const std::string& TakeNote();   // "Saved to the Desktop: ...", or why not; "" until there is one
   double TakeNoteAt();             // app time it was said

   // ---- the person's side of the screen (LivePerson.cpp) ----

   // The screen's basic settings, kept with the app's.
   struct Settings
   {
      int size = 1;                 // of a layer: 0 small, 1 medium, 2 large
      bool notes = true, sound = true;
      int barsBack = 2;             // of history
      bool names = true;            // the list of names on the picture
      bool change = true, senses = true, code = true;
      int fps = 30;                 // of a recorded movie
      bool layers = false;          // with a picture: show the layers instead
      int take = 2;                 // what Record takes: 0 sound, 1 picture, 2 both
   };
   Settings& Prefs();
   std::string SavePrefs();
   void LoadPrefs(const std::string& text);

   bool Pinned(uint64_t uid);        // on the screen as a layer because the person put it there
   void SetPinned(uint64_t uid, bool on);
   bool Hidden(uint64_t uid);
   void SetHidden(uint64_t uid, bool on);
   int HiddenCount();
   void ShowAllLayers();

   // Mute and solo of the layers, as on a mixing desk: what is heard, not what the patch holds.
   bool Muted(uint64_t uid);
   void SetMuted(uint64_t uid, bool on);
   bool Soloed(uint64_t uid);
   void SetSoloed(uint64_t uid, bool on);
   uint64_t RecordingLayer();        // the one layer being recorded, 0: none

   // The person's mix, beside mute and solo: it changes what is heard, never the patch. Gone on leaving.
   struct Mix
   {
      float volume = kUnity;        // fader position 0..1; kUnity is 0 dB, the top about +6
      float pan = 0.0f;             // -1 left .. 1 right
      static constexpr float kUnity = 0.8f;
   };
   Mix LayerMix(uint64_t uid);
   void SetLayerMix(uint64_t uid, Mix mix);
   float VolumeDb(float position);                // -inf as -120
   float MasterLevel(bool& clipped);              // the whole mix, now

   // A knob the person turned is theirs alone; the agent keeps the rest of the layer.
   void HoldKnob(uint64_t uid, const std::string& name);
   void ReleaseKnob(uint64_t uid, const std::string& name);
   bool KnobHeld(uint64_t uid, const std::string& name);

   // Records the microphone into a loop that plays back in time, as its own layer.
   bool LoopTake(uint64_t mic, std::string& error);

   void ShowChat(bool on);          // the chat beside the Live screen
   bool ChatShown();
   bool DrawingChat();              // the Live screen is the one drawing the chat right now

   // The person holds a node: the agent's changes to it are refused, everything else stays the agent's.
   bool Held(uint64_t uid);
   void SetHeld(uint64_t uid, bool on);
   bool Refused(const std::string& method, const nlohmann::json& params, std::string& error);
   bool PersonBack(std::string& said);   // Go back, by the person: their holds do not stop it
   struct Acting                     // while one is alive, the change being made is the person's
   {
      Acting();
      ~Acting();
   };

   struct Control
   {
      std::string key, label, kind;  // "float", "int", "bool", "enum"
      std::vector<std::string> options;
      float value = 0.0f, min = 0.0f, max = 1.0f;
      bool driven = false;          // modulated or an expression: shown, not dragged
   };
   struct LayerInfo
   {
      bool exists = false, sound = false, input = false;
      std::string name, code;       // code: "" when the node has none
      std::string fault;            // why its code does not run, "" when it does
      std::vector<Control> controls;
      std::vector<std::string> inputs;   // an Audio In's choices
      int chosen = 0;
   };
   LayerInfo Inspect(uint64_t uid);
   bool PersonSet(uint64_t uid, const std::string& name, const std::string& value, std::string& error, bool undoStep = true);
   void PersonChooseInput(uint64_t uid, int choice, bool noted = true);
   inline constexpr const char* kInputChoice = "input";   // a LogEntry::Was that is an Audio In's choice
   std::string ShortValue(const std::string& text);      // a number to four places
   LogEntry* LastChange();
   void OpenInPatch(uint64_t uid);
   struct Source
   {
      uint64_t uid = 0;
      std::string name, type;
   };
   std::vector<Source> SoundSources();   // every node that makes audio
   uint64_t AddInput(std::string& error);   // a microphone or line input, pinned; its uid
   std::string NodeName(uint64_t uid);

   // The screen's panels (LivePanels.cpp): an opened layer is a strip along the bottom, Settings and Add sound
   // are small popups over the bar.
   enum class Side { None, Settings, Add, History, Layer };
   Side SideShown();
   void ShowSide(Side side);
   void OpenLayer(uint64_t uid);
   uint64_t OpenedLayer();
   void DrawDock(float x, float y, float w, float h);         // the opened layer
   void DrawPopup(float x, float bottom, float maxHeight);    // Settings, Add sound or History, standing on `bottom`
   float PopupWidth(Side side);

   // A layer's buttons, in one row from (x, y): mute, solo, record, yours. Returns the width they take.
   float DrawLayerButtons(float x, float y, uint64_t uid, bool sound);
   float DrawLoopButton(float x, float y, uint64_t uid);   // a microphone's: a take that comes back as a layer
   void DrawScreen();                        // LiveScreen.cpp
}
