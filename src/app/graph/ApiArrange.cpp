// The Piano Roll's own controls: its tool, zoom, record input and settings column, a MIDI file dropped on a page and
// the note menu's Duplicate. Notes themselves are read and written by `notes`, clips and tracks by `timeline`.
#include "app/graph/ApiRegistry.h"

#include "app/AppShared.h"
#include "nodes/DrumSequencerNode.h"
#include "nodes/NoteNodes.h"
#include "nodes/PianoRollNode.h"
#include "app/panels/CurveEditorPanel.h"
#include "platform/Platform.h"

namespace app::api
{
   namespace
   {
      bool PianoRoll(const json& p, json& out, std::string& error)
      {
         const std::string what = p.value("do", std::string());
         const std::string value = p.value("value", std::string());
         if (what == "tool")
         {
            if (!PianoRollSetTool(value))
            {
               error = "value is select, draw, erase, blade, mute or hand";
               return false;
            }
            gPianoRollOpen = true;
         }
         else if (what == "zoom")
         {
            gPianoRollOpen = true;
            if (!PianoRollZoom(value))
            {
               error = "value is in, out or fit";
               return false;
            }
            out["pixels_per_tick"] = PianoRollZoomNow();
         }
         else if (what == "settings")
         {
            gPianoRollOpen = true;
            PianoRollShowSettings(value != "off");
         }
         else if (what == "input")
         {
            // "all", or the name of a connected MIDI controller.
            std::string midiErr;
            Platform::MidiStart(midiErr);
            unsigned int id = 0;
            std::string names;
            for (const Platform::MidiSource& m : Platform::MidiListSources())
            {
               names += (names.empty() ? "" : ", ") + m.name;
               if (m.name == value)
                  id = m.id;
            }
            if (value != "all" && id == 0)
            {
               error = "no MIDI controller '" + value + "'; connected: " + (names.empty() ? "none" : names);
               return false;
            }
            PianoRollSetRecordInput(id);
            out["input"] = value;
         }
         else if (what == "import")
         {
            const int notes = PianoRollImportMidi((uint64_t)p.value("track", 0), p.value("path", std::string()), p.value("beat", 0.0), error);
            if (notes == 0)
               return false;
            gPianoRollOpen = true;
            out["notes"] = notes;
         }
         else if (what == "duplicate")
         {
            std::vector<uint32_t> ids;
            for (const json& n : p.value("notes", json::array()))
               ids.push_back(n.get<uint32_t>());
            const int count = PianoRollDuplicateNotes((uint64_t)p.value("clip", 0), ids);
            if (count == 0)
            {
               error = "clip is a MIDI clip with notes; notes are their ids (notes get lists them)";
               return false;
            }
            out["notes"] = count;
         }
         return true;
      }

      bool CurveEditCommand(const json& p, json& out, std::string& error)
      {
         const GraphNode* gn = FindNodeByIndex(p.value("node", 0));
         if (gn == nullptr)
         {
            error = "unknown node";
            return false;
         }
         return CurveEditorRun(gn->uid, p.value("do", std::string("get")), p, out, error);
      }

      // What clicking a key or a drum lane does.
      bool NotePlay(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = FindNodeByIndex(p.value("node", 0));
         const int pitch = p.value("pitch", 60);
         const float velocity = (float)std::clamp(p.value("velocity", 100), 1, 127) / 127.0f;
         const bool on = p.value("on", true);
         if (gn == nullptr)
         {
            error = "unknown node";
            return false;
         }
         if (auto* keys = dynamic_cast<KeyboardNode*>(gn->node.get()))
            keys->SetApiKey(pitch, on);
         else if (auto* roll = dynamic_cast<PianoRollNode*>(gn->node.get()))
            roll->Audition(pitch, velocity, on);
         else if (auto* drums = dynamic_cast<DrumSequencerNode*>(gn->node.get()))
         {
            if (on)
               drums->Audition(std::clamp(pitch, 0, 127), velocity);
         }
         else
         {
            error = "note.play wants a Keyboard, Piano Roll or Drum Sequencer node";
            return false;
         }
         out = { { "pitch", pitch }, { "on", on } };
         return true;
      }
   }

   void DeclareArrange()
   {
      Command c;
      c.name = "pianoroll";
      c.area = "timeline";
      c.about = "The Piano Roll: its tool, zoom (in, out, fit), record input, settings column; import a .mid onto a track; duplicate notes";
      c.args = "do:tool|zoom|settings|input|import|duplicate! value:text track:int clip:int notes:list path:text beat:number";
      c.returns = "what changed";
      c.example = R"({"do":"tool","value":"blade"})";
      c.edits = true;
      c.run = PianoRoll;
      Declare(c);

      Command note;
      note.name = "note.play";
      note.area = "instruments";
      note.about = "Play a note now on a Keyboard or Piano Roll node (on:false lets it go), or hit a Drum Sequencer lane (pitch = lane)";
      note.args = "node:node! pitch:int[0,127]! velocity:int[1,127] on:bool";
      note.returns = "pitch, on";
      note.example = R"({"node":"synth","pitch":60})";
      note.edits = false;
      note.run = NotePlay;
      Declare(note);

      Command curve;
      curve.name = "curve.edit";
      curve.area = "modulation";
      curve.about = "Edit an MSEG curve as the Curve Editor does: draw, line, erase, bend, stamp a ready shape, interpolation, handles, "
                    "reverse, invert, mirror, simplify, smooth, copy, paste, move points";
      curve.args = "node:node! do:tool|view|interp|handles|quantise|copy|paste|delete|draw|line|erase|bend|add|move|stamp|save|get|reverse|invert|mirror|simplify|humanize|fill|normalise|smooth! value:text points:any stroke:list at:any from:any to:any segment:int amount:number dx:number dy:number "
                   "sx:number sy:number on:bool seed:int pulses:int steps:int";
      curve.returns = "points: [x, y, interpolation]";
      curve.example = R"({"node":1,"do":"stamp","value":"Sine"})";
      curve.edits = true;
      curve.run = CurveEditCommand;
      Declare(curve);
   }
}
