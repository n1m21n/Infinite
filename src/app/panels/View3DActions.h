#pragma once

#include <string>

#include "json.hpp"

namespace app
{
   // One 3D View action by name, on the same code its menus and keys run. `p` may name the scene (`scene`)
   // and the items to act on (`items`, ids or names, the last one active); without items it acts on what
   // is selected in the view, and with them the user's own selection is put back afterwards.
   // The scene drawn from any side into a texture (0 with an error), leaving the view and the camera alone.
   unsigned int View3DLook(const nlohmann::json& p, int w, int h, std::string& error);
   bool View3DAct(const std::string& action, const nlohmann::json& p, nlohmann::json& r, std::string& error);
}
