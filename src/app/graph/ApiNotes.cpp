// What was learned the hard way about a command or a node: limits, and mistakes that cost somebody time. Shown by
// `api.help` and `describe` next to the thing they are about, so nobody has to find out again.
#include "app/graph/ApiRegistry.h"

#include <map>

namespace app::api
{
   std::vector<std::string> Notes(const std::string& about)
   {
      static const std::multimap<std::string, std::string> notes = {
         { "add", "The answer's `index` is the node's id and stays the same while others come and go." },
         { "connect", "In a batch, \"$0.index\" stands for the index the first call answered with." },
         { "set", "A control is known once its node has been drawn. The CLI and the tool server wait for that; a raw call "
                  "gets \"retry on the next frame\"." },
         { "mod", "`lo` and `hi` are values of the control, not fractions." },
         { "batch", "One undo step for the whole list." },
         { "load_patch", "Replaces the open patch. Send it alone, not inside a list of changes." },
         { "scene.look", "Looks from a camera of its own; the patch's Camera is left as it is." },
         { "view2d.act", "Takes the menu row's words as view2d.actions lists them. Rows that open a file dialog need `file`." },
         { "why.slow", "The first frames after a change include building shaders. Ask for more frames before trusting it." },

         { "Cube", "Has shape controls only. To move, turn or scale it, put a Transform after it." },
         { "Rigid Bodies", "This is the type's full name; \"Rigid Body\" is not one." },
         { "Audio Out", "Nothing is heard without one, and it is the node `verify` listens to." },
         { "Render 3D", "engine 2 is the live graphics-chip engine and 3 also settles to a clean picture; 1 is the old, slow one." },
         { "Render 3D", "Draws at most 256 separate objects. For more, use Instance on Points or Forest, which counts as one." },
         { "Light", "To match Blender, set falloff to -1; Blender's watts are then intensity times 4 pi. Colours here are "
                    "sRGB, Blender's are linear." },
         { "Terrain", "Doubling the resolution takes about four times as long, and it is made again after every change." },
         { "Walker", "The 3D balance holds on flat ground, slopes to 10 degrees and side pushes. It can fall on 10 cm stairs "
                     "and after a 100 N push from behind." },
         { "Walker", "Pace, mood and getting up need \"3D balance\" on. The face and hands need one of the skin bodies." },
         { "Field Effect", "A kernel here has no `t` or `pi`. Work with `x` and state." },
         { "FieldPixel", "Statements end in semicolons, and `pi` is known in frame expressions only." },
      };
      std::vector<std::string> out;
      const auto range = notes.equal_range(about);
      for (auto it = range.first; it != range.second; ++it)
         out.push_back(it->second);
      return out;
   }
}
