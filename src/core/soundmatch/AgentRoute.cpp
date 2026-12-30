#include "AgentRoute.h"

#include "platform/AppPaths.h"
#include "core/CliSetup.h"
#include "core/chat/AgentAuth.h"
#include "core/chat/AgentRun.h"
#include "core/chat/OpenAIAgent.h"
#include "platform/Platform.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <random>
#include <thread>

namespace SoundMatch
{
   namespace
   {
      constexpr int kTimeoutSeconds = 300;
      // Windows gives cmd.exe 8191 characters for the whole command line.
      constexpr size_t kMaxArgument = 7000;

      std::string NewSessionId()
      {
         std::random_device rd;
         const char* hex = "0123456789abcdef";
         std::string id = "xxxxxxxx-xxxx-4xxx-8xxx-xxxxxxxxxxxx";
         for (char& c : id)
            if (c == 'x')
               c = hex[rd() & 15];
         return id;
      }

      bool CliKind(const std::string& id, chat::AgentKind& kind)
      {
         if (id == "claude")
            kind = chat::AgentKind::Claude;
         else if (id == "codex")
            kind = chat::AgentKind::Codex;
         else if (id == "antigravity")
            kind = chat::AgentKind::Antigravity;
         else
            return false;
         return true;
      }

      // Every turn is a new session, so it has to carry what came before. The first prompt (the Field
      // rules and the measurements) and this turn's feedback (which holds the last kernel) are enough.
      std::string Standalone(const std::string& prompt, const std::string& conversation, std::string& first)
      {
         if (first.empty() || conversation == prompt)
         {
            first = prompt;
            return prompt;
         }
         std::string out = first + "\n\nAn earlier answer of yours was tried. ";
         const size_t at = conversation.rfind("\n\nYour reply:\n");
         if (at != std::string::npos && prompt.find("```") == std::string::npos)
         {
            // A compile error: the kernel it is about is in the last reply.
            const std::string reply = CodeBlock(conversation.substr(at));
            if (!reply.empty())
               out += "It was:\n```\n" + reply + "```\n";
         }
         out += prompt;
         if (out.size() > kMaxArgument)
            out = first + "\n\n" + prompt;
         return out;
      }

      struct Turn
      {
         std::string text, failure;
         bool failed = false, ended = false;

         void Take(const std::vector<chat::AgentEvent>& events)
         {
            for (const chat::AgentEvent& e : events)
            {
               if (e.kind == chat::AgentEvent::Kind::Text)
                  text += (text.empty() ? "" : "\n") + e.text;
               else if (e.kind == chat::AgentEvent::Kind::End)
               {
                  ended = true;
                  if (e.error)
                     failed = true, failure = e.text;
               }
            }
         }
      };

      bool Finish(const Turn& turn, const std::string& agentName, const std::string& log, std::string& reply,
                  std::string& error)
      {
         if (!turn.text.empty() && !turn.failed)
         {
            reply = turn.text;
            return true;
         }
         const std::string raw = !turn.failure.empty() ? turn.failure : log;
         const std::string plain = chat::Explain(agentName, raw).text;
         error = !plain.empty() ? plain : !raw.empty() ? raw.substr(0, 400) : agentName + " gave no reply";
         return false;
      }
   }

   Route PickAgent(const std::string& wanted)
   {
      Route r;
      const std::string chosen = CliSetup::Prefs().agent;
      r.agent = wanted.empty() ? chosen : wanted;
      if (r.agent == "custom" || r.agent == "field-coder")
      {
         r.name = r.agent == "custom" ? "your own model server" : "Field Coder";
         if (r.agent == "field-coder")
            r.problem = "Field Coder is started from the chat; pick it there first, or use another agent";
         return r;
      }
      const CliSetup::Agent* a = CliSetup::FindAgent(r.agent);
      if ((a == nullptr || !CliSetup::AgentInstalledHere(*a)) && wanted.empty())
         for (const CliSetup::Agent& other : CliSetup::Agents())
            if (CliSetup::AgentInstalledHere(other))
            {
               a = &other;
               r.agent = other.id;
               break;
            }
      chat::AgentKind kind;
      if (a == nullptr || !CliKind(r.agent, kind))
      {
         r.name = r.agent;
         r.problem = "no agent called \"" + r.agent + "\"; use claude, codex, antigravity or custom";
         return r;
      }
      r.name = a->name;
      if (!CliSetup::AgentInstalledHere(*a))
         r.problem = r.name + " is not installed; set an agent up in Settings, Agents";
      return r;
   }

   bool LoadSound(const std::string& path, Clip& out, std::string& error)
   {
      Platform::SampleBuffer buf;
      if (!Platform::DecodeAudioFileToBuffer(path, buf, error))
      {
         if (error.empty())
            error = "could not read " + path;
         return false;
      }
      if (buf.numFrames <= 0 || buf.channels <= 0 || buf.sampleRate <= 0)
         return error = path + " has no sound in it", false;
      out.sampleRate = buf.sampleRate;
      out.l.assign(buf.channelData.begin(), buf.channelData.begin() + buf.numFrames);
      const size_t right = buf.channels > 1 ? (size_t)buf.numFrames : 0;
      out.r.assign(buf.channelData.begin() + right, buf.channelData.begin() + right + buf.numFrames);
      return true;
   }

   Agent RouteAgent(const Route& route, const std::atomic<bool>* cancel)
   {
      auto first = std::make_shared<std::string>();
      return [route, cancel, first](const std::string& prompt, const std::string& conversation, std::string& reply,
                                    std::string& error) -> bool
      {
         if (!route.problem.empty())
         {
            error = route.problem;
            return false;
         }
         const std::string ask = Standalone(prompt, conversation, *first);
         const auto start = std::chrono::steady_clock::now();
         const auto stopped = [&] { return cancel != nullptr && cancel->load(); };
         const auto late = [&]
         { return std::chrono::steady_clock::now() - start > std::chrono::seconds(kTimeoutSeconds); };
         Turn turn;

         if (route.agent == "custom")
         {
            const auto& prefs = CliSetup::Prefs();
            chat::OpenAIAgentRun::Options o;
            o.baseUrl = prefs.customBaseUrl;
            o.model = prefs.customModel;
            Platform::SecretLoad("custom_agent_api_key", o.apiKey);
            o.systemPrompt = "You write Field audio kernels. Answer with text and code only; no tools.";
            o.userPrompt = ask;
            o.maxSteps = 4;
            auto run = chat::OpenAIAgentRun::Start(o);
            std::vector<chat::AgentEvent> events;
            const auto refuse = [](const std::string&, const nlohmann::json&, nlohmann::json&, std::string& why)
            {
               why = "no tools in this task: reply with the kernel in a fenced code block";
               return false;
            };
            while (!run->Done() && !stopped() && !late())
            {
               run->Poll(events, refuse);
               std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            run->Poll(events, refuse);
            const bool finished = run->Done();
            run->Stop();
            turn.Take(events);
            // The run's own thread holds a reference; releasing last from there would join itself.
            while (run.use_count() > 1)
               std::this_thread::sleep_for(std::chrono::milliseconds(10));
            if (stopped())
               return error = "stopped", false;
            if (!finished)
               return error = route.name + " did not answer within 5 minutes", false;
            return Finish(turn, route.name, "", reply, error);
         }

         chat::AgentRun::Options o;
         CliKind(route.agent, o.kind);
         chat::TurnOptions options;  // no extra folders, commands or file access
         const auto model = CliSetup::Prefs().models.find(route.agent);
         if (model != CliSetup::Prefs().models.end())
            options.model = model->second;
         o.argv = chat::AgentArgs(o.kind, ask, NewSessionId(), false, {}, options);
         // An empty folder: the agent has nothing to read and nothing to change.
         std::error_code ec;
         const std::filesystem::path dir = std::filesystem::temp_directory_path(ec) / "infinite-soundmatch";
         std::filesystem::create_directories(dir, ec);
         o.cwd = dir.u8string();
         auto run = chat::AgentRun::Start(o);
         std::vector<chat::AgentEvent> events;
         while (!run->Done() && !stopped() && !late())
         {
            run->Poll(events);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
         }
         run->Poll(events);
         const bool finished = run->Done();
         const std::string log = run->Log();
         run->Stop();
         turn.Take(events);
         if (stopped())
            return error = "stopped", false;
         if (!finished && !turn.ended)
            return error = route.name + " did not answer within 5 minutes", false;
         return Finish(turn, route.name, log, reply, error);
      };
   }
}
