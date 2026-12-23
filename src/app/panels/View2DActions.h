#pragma once

#include <string>

#include "json.hpp"

namespace app
{
   // Every row of the 2D View's menus and every one of its shortcuts, by the name on screen. Nothing is drawn: the menu
   // functions themselves run (MenuParts::AgentWalk), so a row added to a menu is in both of these from then on.
   bool View2DActions(const nlohmann::json& p, nlohmann::json& r, std::string& error);
   // Presses one row or shortcut. `layers` picks what it acts on and puts the user's own selection back afterwards;
   // one call is one undo step.
   bool View2DAct(const nlohmann::json& p, nlohmann::json& r, std::string& error);
   bool View2DTool(const nlohmann::json& params, nlohmann::json& result, std::string& error);
}
