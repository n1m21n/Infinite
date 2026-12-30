#pragma once
// Sound to patch, outer loop: one turn with the agent the user already uses in the chat
// (Claude Code, ChatGPT/Codex, Gemini/Antigravity, or their own OpenAI-compatible server).
#include "SoundMatch.h"

#include <string>

namespace SoundMatch
{
   struct Route
   {
      std::string agent;     // a CliSetup agent id, "custom" or "field-coder"
      std::string name;      // as the user reads it
      std::string problem;   // why it cannot be used; "" = usable
   };

   // The agent `wanted` names; "" = the one chosen in Settings, else the first one installed.
   Route PickAgent(const std::string& wanted);

   // Any sound file the app can open (wav, aiff, mp3, flac, m4a...).
   bool LoadSound(const std::string& path, Clip& out, std::string& error);

   // Blocking; call from a worker thread or the command line. `cancel` ends the turn.
   Agent RouteAgent(const Route& route, const std::atomic<bool>* cancel = nullptr);
}
