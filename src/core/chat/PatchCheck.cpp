#include "PatchCheck.h"

#include "core/PatchReach.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <sstream>

namespace chat
{
   namespace
   {
      struct Node
      {
         std::string type, body;     // body: everything that changes what the node does, and what feeds it
         std::vector<int> feeders;
      };

      std::map<int, Node> Parse(const std::string& text)
      {
         std::map<int, Node> nodes;
         std::istringstream in(text);
         std::string line;
         int at = -1;
         while (std::getline(in, line))
         {
            std::istringstream words(line);
            std::string tag;
            words >> tag;
            if (tag == "node")
            {
               std::string category, type;
               words >> at >> category;
               std::getline(words, type);
               type.erase(0, type.find_first_not_of(' '));
               while (!type.empty() && (type.back() == '\r' || type.back() == ' '))
                  type.pop_back();
               nodes[at].type = type;
               nodes[at].body += type + "\n";
            }
            else if (tag == "end")
               at = -1;
            else if (at >= 0)
            {
               // Moving or folding a node changes nothing it does; of the flags only bypass does.
               if (tag == "pos" || tag == "uid" || tag == "id")
                  continue;
               if (tag == "flags")
               {
                  int shown = 0, bypass = 0;
                  words >> shown >> bypass;
                  nodes[at].body += "bypass " + std::to_string(bypass) + "\n";
                  continue;
               }
               nodes[at].body += line + "\n";
            }
            else if (tag == "cable" || tag == "geo" || tag == "aud" || tag == "note" || tag == "mod")
            {
               int dst = -1, slot = 0, src = -1;
               words >> dst >> slot >> src;
               const auto it = nodes.find(dst);
               if (it != nodes.end())
               {
                  it->second.body += line + "\n";
                  it->second.feeders.push_back(src);
               }
            }
         }
         return nodes;
      }

      bool Feeds(const std::map<int, Node>& nodes, const std::string& sinkType, const std::set<int>& changed)
      {
         std::vector<int> open;
         for (const auto& [index, n] : nodes)
            if (n.type == sinkType)
               open.push_back(index);
         std::set<int> seen;
         while (!open.empty())
         {
            const int index = open.back();
            open.pop_back();
            if (!seen.insert(index).second)
               continue;
            if (changed.count(index) > 0)
               return true;
            const auto it = nodes.find(index);
            if (it != nodes.end())
               open.insert(open.end(), it->second.feeders.begin(), it->second.feeders.end());
         }
         return false;
      }

      // A node that sends the patch somewhere besides Output and Audio Out.
      bool OtherSink(const std::string& type)
      {
         const auto ends = [&](const char* tail)
         {
            const std::string t = tail;
            return type.size() >= t.size() && type.compare(type.size() - t.size(), t.size(), t) == 0;
         };
         return ends(" Out") ? type != "Audio Out" : ends(" Send") || type == "Projection";
      }

      // Whole words or phrases the user typed, whatever their case.
      bool Asked(const std::string& ask, std::initializer_list<const char*> phrases)
      {
         std::string words = " ";
         for (const char c : ask)
            words += std::isalnum((unsigned char)c) || c == '\'' ? (char)std::tolower((unsigned char)c) : ' ';
         words += " ";
         for (const char* p : phrases)
            if (words.find(std::string(" ") + p + " ") != std::string::npos)
               return true;
         return false;
      }
   }

   CheckPlan PlanCheck(const CheckInput& in)
   {
      CheckPlan plan;
      const std::map<int, Node> before = Parse(in.before), after = Parse(in.after);
      std::set<int> changed, added;
      for (const auto& [index, n] : after)
      {
         const auto old = before.find(index);
         if (old == before.end() || old->second.type != n.type)
            added.insert(index);
         if (old == before.end() || old->second.body != n.body)
            changed.insert(index);
      }
      if (changed.empty())
         return plan;
      plan.sound = Feeds(after, "Audio Out", changed);
      plan.picture = !in.livePicture && Feeds(after, "Output", changed);

      // Nothing the turn added is connected to anything that plays or shows it.
      const bool elsewhere = std::any_of(after.begin(), after.end(), [](const auto& kv) { return OtherSink(kv.second.type); });
      if (!elsewhere && !Asked(in.ask, { "disconnect", "disconnected", "unplug", "unconnected", "don't connect", "do not connect", "don't wire", "unwired" }))
      {
         std::set<int> loose;
         for (const auto& n : PatchReach::UnreachableNodes(in.after))
            loose.insert(n.value("node", -1));
         int signal = 0, unreached = 0;
         for (const int index : added)
         {
            const std::string& type = after.at(index).type;
            if (type == "Comment" || type == "Output" || type == "Audio Out")
               continue;
            signal++;
            unreached += loose.count(index) > 0 ? 1 : 0;
         }
         if (signal > 0 && signal == unreached)
            plan.problems.push_back({ "W_UNCONNECTED", "Nothing new is connected to an Output or Audio Out, so it does nothing." });
      }
      return plan;
   }

   std::vector<CheckProblem> ReadCheckStatus(const nlohmann::json& status, const CheckInput& in, bool sound)
   {
      std::vector<CheckProblem> found;
      if (!status.is_object())
         return found;
      const auto add = [&](const std::string& code, const std::string& text)
      {
         for (const CheckProblem& p : found)
            if (p.code == code)
               return;
         found.push_back({ code, text });
      };
      for (const char* list : { "errors", "warnings" })
      {
         const auto it = status.find(list);
         if (it == status.end() || !it->is_array())
            continue;
         for (const auto& issue : *it)
         {
            if (!issue.is_object())
               continue;
            const std::string code = issue.value("code", std::string());
            if (code.rfind("E_", 0) == 0 && code.find("COMPILE") != std::string::npos)
               add(code, "A node's code does not compile: " + issue.value("message", std::string()));
            else if (sound && code == "W_NONFINITE")
               add(code, "The sound has broken values (NaN or infinity).");
            else if (sound && code == "W_CLIPPING" && !Asked(in.ask, { "clip", "clipping" }))
               add(code, "The sound clips: it goes past full scale.");
            else if (sound && code == "W_SILENT" && !in.liveSound &&
                     !Asked(in.ask, { "silent", "silence", "mute", "muted", "no sound", "no audio" }))
               add(code, "The sound is silent.");
            // Nothing plugged into the sink at all: the render refuses before it can call it silent or black.
            else if (sound && code == "E_NO_AUDIO" && !Asked(in.ask, { "silent", "silence", "mute", "muted", "no sound", "no audio", "disconnect", "unplug" }))
               add(code, "Nothing reaches Audio Out, so there is no sound.");
            else if (!sound && code == "W_OUTPUT_EMPTY" && !Asked(in.ask, { "black", "blank", "no picture", "disconnect", "unplug" }))
               add(code, "Nothing is connected to the Output, so the picture is blank.");
            else if (!sound && code == "W_BLACK_FRAME" && !Asked(in.ask, { "black", "blank", "no picture" }))
               add(code, "The picture is completely black.");
         }
      }
      return found;
   }

   std::string CheckLines(const std::vector<CheckProblem>& problems)
   {
      std::string out;
      for (const CheckProblem& p : problems)
         out += (out.empty() ? "" : "\n") + std::string("- ") + p.text;
      return out;
   }

   std::string RepairPrompt(const std::vector<CheckProblem>& problems)
   {
      return "Infinite checked the patch after your changes and found:\n" + CheckLines(problems) +
             "\nFix this in the open window, then say in one or two sentences what you changed. "
             "If any of it is what the user asked for (for example a deliberately silent or picture-less patch), leave that as it is and say so.";
   }
}
