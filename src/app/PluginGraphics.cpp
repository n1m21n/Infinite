#include "app/PluginGraphics.h"
#include "core/NodeFactory.h"

#include <algorithm>
#include <initializer_list>
#include <string>

namespace app
{
   namespace
   {
      bool gDormant = false;

      bool OneOf(const std::string& name, std::initializer_list<const char*> names)
      {
         return std::any_of(names.begin(), names.end(), [&](const char* n) { return name == n; });
      }

      // A list of what is safe, not of what draws: a new node type needs graphics until it is added here.
      bool RunsWithoutGraphics(const std::string& type)
      {
         const std::string category = NodeFactory::Instance().CategoryOf(type);
         if (category == "Notes" || category == "AudioEffects" || category == "Macros")
            return true;
         if (category == "Synths") // these two read and show a picture
            return !OneOf(type, { "Spectral Synth", "Wave Terrain" });
         if (category == "Utility")
            return OneOf(type, { "Audio Out", "Audio In", "Gain", "Mixer", "Audio Meter", "Splitter", "Spatial Mixer",
                                 "Blend Audio", "Audio Feedback", "MIDI Out", "OSC Send", "OSC Receive" });
         if (category == "Modulators") // not the ones that read pictures, cameras or geometry
            return OneOf(type, { "LFO", "Random", "Field Modulator", "Pattern", "Math", "Compare", "Logic Gate",
                                 "Range to Range", "Smoothing", "Invert", "Mod Depth", "Mod Curve", "MSEG",
                                 "Voice Spread", "Note Expression", "CV to Pitch", "MIDI CC", "MIDI Trigger",
                                 "Constant", "Null Modulator", "Audio File", "Audio Analyze", "Vibrato", "Envelope",
                                 "Note to CV", "Velocity to CV", "CV Recorder", "Audio to CV" });
         if (category == "Prediction")
            return OneOf(type, { "Predictive Notes", "Predictive Rhythm", "Predictive Velocity", "Predictive Quantize" });
         if (category == "Compositing")
            return OneOf(type, { "Comment", "Group" });
         return false;
      }
   }

   bool GraphicsDormant() { return gDormant; }
   void SetGraphicsDormant(bool dormant) { gDormant = dormant; }

   bool PatchNeedsGraphics(const Patch::Data& data)
   {
      return std::any_of(data.nodes.begin(), data.nodes.end(),
                         [](const Patch::NodeRecord& n) { return !RunsWithoutGraphics(n.typeName); });
   }
}
