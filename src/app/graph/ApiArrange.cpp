// The Piano Roll's own controls: its tool, zoom, record input and settings column, a MIDI file dropped on a page and
// the note menu's Duplicate. Notes themselves are read and written by `notes`, clips and tracks by `timeline`.
#include "app/graph/ApiRegistry.h"

#include "app/AppShared.h"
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
   }
}
