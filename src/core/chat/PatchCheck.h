#pragma once
// The chat's look at its own work: after an agent's turn, is what it changed silent, clipping, broken,
// black or wired to nothing? This file only decides what is worth checking and reads the results; the
// panel runs the app headless on a copy of the patch, so the live window and its sound are not touched.
#include "json.hpp"

#include <string>
#include <vector>

namespace chat
{
   struct CheckProblem
   {
      std::string code;  // W_SILENT, W_CLIPPING, W_NONFINITE, W_BLACK_FRAME, W_UNCONNECTED, E_NO_AUDIO, W_OUTPUT_EMPTY, E_*COMPILE*
      std::string text;  // plain words, shown to the user and sent to the agent
   };

   // A headless run that takes longer than this is given up on.
   inline constexpr double kCheckRunSeconds = 45.0;

   struct CheckPlan
   {
      bool sound = false;                  // render some audio offline and measure it
      bool picture = false;                // render one frame and look at it
      std::vector<CheckProblem> problems;  // found in the patch text alone
   };

   struct CheckInput
   {
      std::string before, after;  // patch text when the turn began, and now
      std::string ask;            // the user's message: what they asked for is not a fault
      bool liveSound = false;     // a source a person or a device plays: silence offline means nothing
      bool livePicture = false;   // a camera or a feed in: black offline means nothing
   };

   // Only what this turn's changes can have broken is looked at.
   CheckPlan PlanCheck(const CheckInput& in);

   // The problems in one headless run's status JSON. `sound` says which of the two runs it was.
   std::vector<CheckProblem> ReadCheckStatus(const nlohmann::json& status, const CheckInput& in, bool sound);

   std::string CheckLines(const std::vector<CheckProblem>& problems);   // one "- ..." line each
   std::string RepairPrompt(const std::vector<CheckProblem>& problems);
}
