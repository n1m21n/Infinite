#include "app/graph/ApiRegistry.h"
#include "InfiniteCli.h"
#include "InfiniteMcp.h"
#include "InfiniteScript.h"

#include "AISkillContent.h"
#include "AgentDocs.h"
#include "Extensions.h"
#include "core/chat/FileFinder.h"
#include "core/chat/NodeFinder.h"
#include "core/soundmatch/AgentRoute.h"
#include "core/NodeFactory.h"
#include "Patch.h"
#include "PatchReach.h"
#include "PatchLayout.h"
#include "TermDocs.h"
#include "core/sketch/Sketch3DPresets.h"
#include "core/sketch/SketchPresets.h"
#include "json.hpp"
#include "nodes/FieldElementNode.h"
#include "nodes/FieldPixelNode.h"
#include "nodes/FieldPrimitiveNode.h"
#include "nodes/FieldSynthNode.h"
#include "nodes/FormulaNode.h"
#include "platform/AppPaths.h"
#include "platform/NetCompat.h"
#include "platform/Platform.h"
#include "platform/common/ProcessTree.h"
#include "RemoteControl.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace app
{
   std::string BundledResourcePath(const char* relPath);
}

namespace app
{
   void RegisterNodes();
   bool IsUnreleasedNode(const std::string& name);
}

namespace InfiniteCli
{
namespace
{
   using json = nlohmann::json;
   using Args = std::vector<std::string>;

   constexpr int kExitFail = 1;
   constexpr int kExitUsage = 2;
   constexpr int kExitNoApp = 7;
   constexpr int kDefaultPort = 7777;

   struct Failure
   {
      std::string message;
      int code = kExitFail;
   };

   [[noreturn]] void Fail(const std::string& message, int code = kExitFail)
   {
      throw Failure{ message, code };
   }

   std::string ReadFile(const std::string& path)
   {
      std::ifstream in(AppPaths::FsPath(path), std::ios::binary);
      if (!in)
         Fail("cannot read " + path);
      std::stringstream text;
      text << in.rdbuf();
      return text.str();
   }

   void WriteFile(const std::string& path, const std::string& text)
   {
      std::ofstream out(AppPaths::FsPath(path), std::ios::binary);
      if (!out)
         Fail("cannot write " + path);
      out << text;
   }

   bool IsPatchFile(const std::string& arg)
   {
      return arg.size() > 4 && arg.compare(arg.size() - 4, 4, ".inf") == 0;
   }

   void Print(const json& value)
   {
      if (value.is_string())
         printf("%s\n", value.get<std::string>().c_str());
      else
         printf("%s\n", value.dump().c_str());
   }

   // Removes `--name value` from args. False when absent.
   bool TakeOption(Args& args, const std::string& name, std::string& value)
   {
      for (size_t i = 0; i + 1 < args.size(); i++)
         if (args[i] == name)
         {
            value = args[i + 1];
            args.erase(args.begin() + (std::ptrdiff_t)i, args.begin() + (std::ptrdiff_t)i + 2);
            return true;
         }
      return false;
   }

   bool TakeFlag(Args& args, const std::string& name)
   {
      const auto it = std::find(args.begin(), args.end(), name);
      if (it == args.end())
         return false;
      args.erase(it);
      return true;
   }

   // ---- This binary's headless flags --------------------------------------------------------

   struct Run
   {
      int code = 0;
      std::string out;
   };

   std::string SelfPath()
   {
      std::string exe = Platform::ExecutablePath();
#if defined(_WIN32)
      // The console front door, so the child's output and exit code reach us.
      if (const size_t dot = exe.find_last_of('.'); dot != std::string::npos)
         exe = exe.substr(0, dot) + ".com";
#endif
      return exe;
   }

   // Runs `exe` with `args`. capture false lets its output through.
   Run RunProgram(const std::string& exe, const Args& args, bool capture)
   {
      Run result;
      fflush(stdout);
#if defined(_WIN32)
      std::string line = "\"" + exe + "\"";
      for (const std::string& arg : args)
      {
         line += " \"";
         for (char c : arg)
            line += c == '"' ? std::string("\\\"") : std::string(1, c);
         line += "\"";
      }
      FILE* pipe = _wpopen(AppPaths::FsPath("\"" + line + "\"").c_str(), L"r");
      if (pipe == nullptr)
         Fail("cannot start " + exe);
      char chunk[4096];
      size_t got;
      while ((got = fread(chunk, 1, sizeof chunk, pipe)) > 0)
      {
         if (capture)
            result.out.append(chunk, got);
         else
            fwrite(chunk, 1, got, stdout);
      }
      result.code = _pclose(pipe);
#else
      int fds[2] = { -1, -1 };
      if (capture && pipe(fds) != 0)
         Fail("cannot open a pipe");
      const pid_t child = fork();
      if (child < 0)
         Fail("cannot start " + exe);
      if (child == 0)
      {
         if (capture)
         {
            dup2(fds[1], 1);
            close(fds[0]);
            close(fds[1]);
         }
         std::vector<char*> argv;
         argv.push_back(const_cast<char*>(exe.c_str()));
         for (const std::string& arg : args)
            argv.push_back(const_cast<char*>(arg.c_str()));
         argv.push_back(nullptr);
         execv(exe.c_str(), argv.data());
         _exit(127);
      }
      if (capture)
      {
         close(fds[1]);
         char chunk[4096];
         ssize_t got;
         while ((got = read(fds[0], chunk, sizeof chunk)) > 0)
            result.out.append(chunk, (size_t)got);
         close(fds[0]);
      }
      int status = 0;
      waitpid(child, &status, 0);
      result.code = WIFEXITED(status) ? WEXITSTATUS(status) : kExitFail;
#endif
      return result;
   }

   // Runs this binary with `args`. capture false lets its output through.
   Run RunSelf(const Args& args, bool capture)
   {
      return RunProgram(SelfPath(), args, capture);
   }

   int PassThrough(const Args& args)
   {
      return RunSelf(args, false).code;
   }

   // The headless result: the last line printed is one JSON object.
   json LastJson(const std::string& out)
   {
      size_t end = out.find_last_not_of("\r\n");
      if (end == std::string::npos)
         return json::object();
      const size_t start = out.find_last_of('\n', end);
      const std::string line = out.substr(start == std::string::npos ? 0 : start + 1, end - (start == std::string::npos ? 0 : start + 1) + 1);
      return json::parse(line, nullptr, false);
   }

   // ---- The running app ---------------------------------------------------------------------

   class Live
   {
   public:
      // The app this process belongs to, from the files each running app leaves in InstancesDir:
      // the one INFINITE_SESSION names, else the one whose Terminal is an ancestor of this process,
      // else the only one running. An app too old to leave a file is reached on the default port.
      bool FindInstance(int& port, std::string& token, bool namedOnly = false)
      {
         struct Instance
         {
            int port = 0;
            std::string token;
            bool window = true; // false: a warm session with no window (`infinite serve`)
         };
         std::map<long, Instance> live;
         std::error_code ec;
         for (const auto& entry : std::filesystem::directory_iterator(AppPaths::FsPath(RemoteControl::InstancesDir()), ec))
         {
            std::ifstream in(entry.path());
            const json j = json::parse(in, nullptr, false);
            const long pid = j.is_object() ? j.value("pid", 0L) : 0L;
            if (!ProcessTree::Alive(pid))
            {
               std::filesystem::remove(entry.path(), ec); // left by an app that crashed
               continue;
            }
            live[pid] = { j.value("port", 0), j.value("token", std::string()), !j.contains("session") };
         }
         const auto pick = [&](long pid) {
            port = live[pid].port;
            token = live[pid].token;
            return true;
         };
         if (const char* session = getenv("INFINITE_SESSION"); session != nullptr && live.count(atol(session)) != 0)
            return pick(atol(session));
         if (namedOnly)
            return false;
         // A session is picked by name, or when nothing else is open.
         if (std::any_of(live.begin(), live.end(), [](const auto& l) { return l.second.window; }))
            for (auto it = live.begin(); it != live.end();)
               it = it->second.window ? std::next(it) : live.erase(it);
         for (long pid = ProcessTree::ParentPid(ProcessTree::Self()), depth = 0; pid > 1 && depth < 64; pid = ProcessTree::ParentPid(pid), depth++)
            if (live.count(pid) != 0)
               return pick(pid);
         if (live.size() == 1)
            return pick(live.begin()->first);
         if (live.size() > 1)
         {
            std::string list;
            for (const auto& [pid, instance] : live)
               list += (list.empty() ? "" : ", ") + std::string("pid ") + std::to_string(pid);
            Fail(std::to_string(live.size()) + " Infinite windows are open (" + list +
                    ") and this shell is not inside any of their Terminals. Run it from the Terminal of the window you mean, "
                    "or set INFINITE_SESSION=<pid>",
                 kExitNoApp);
         }
         port = kDefaultPort;
         std::ifstream in(AppPaths::FsPath(AppPaths::AppSupportDir() + "/control_token"));
         std::getline(in, token);
         return !token.empty();
      }

      // False when no app answers. Never fails hard: a headless route may still apply. The one hard failure is
      // several apps open with nothing to say which one is meant: guessing would edit the wrong patch.
      bool Connect()
      {
         if (mFd >= 0)
            return true;
         int port = 0;
         std::string token;
         bool guessed = false; // nothing said an Infinite listens there
         const char* envPort = getenv("INFINITE_CONTROL_PORT");
         const char* envToken = getenv("INFINITE_CONTROL_TOKEN");
         if (FindInstance(port, token, true))
            ;
         else if (envPort != nullptr && envToken != nullptr)
         {
            port = atoi(envPort);
            token = envToken;
         }
         else if (!FindInstance(port, token))
            return false;
         else
            guessed = port == kDefaultPort;
         if (token.empty() || port <= 0)
            return false;
         const int fd = (int)socket(AF_INET, SOCK_STREAM, 0);
         if (fd < 0)
            return false;
         sockaddr_in addr{};
         addr.sin_family = AF_INET;
         addr.sin_port = htons((uint16_t)port);
         addr.sin_addr.s_addr = inet_addr("127.0.0.1");
         if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0)
         {
            NetCompat::NetClose(fd);
            return false;
         }
         if (guessed && !SpeaksOurs(fd))
         {
            NetCompat::NetClose(fd);
            return false;
         }
         mFd = fd;
         mToken = token;
         return true;
      }

      json Call(const std::string& method, const json& params = json::object(), int attempt = 0)
      {
         if (!Connect())
            Fail("no running Infinite answered. Open the app, or give a patch file for the headless route", kExitNoApp);
         const std::string line = json{ { "jsonrpc", "2.0" }, { "id", ++mNextId }, { "method", method },
                                        { "params", params }, { "token", mToken } }.dump() + "\n";
         if (NetCompat::NetSend(mFd, line.data(), line.size(), 0) < 0)
            Lost();
         size_t newline;
         char chunk[65536];
         while ((newline = mBuffer.find('\n')) == std::string::npos)
         {
            const NetSsize got = NetCompat::NetRecv(mFd, chunk, sizeof chunk, 0);
            if (got <= 0)
               Lost();
            mBuffer.append(chunk, (size_t)got);
         }
         const json reply = json::parse(mBuffer.substr(0, newline));
         mBuffer.erase(0, newline + 1);
         if (reply.contains("error"))
         {
            const std::string message = reply["error"].value("message", std::string("the app refused the call"));
            if (attempt < 10 && message.find("retry on the next frame") != std::string::npos)
            {
               std::this_thread::sleep_for(std::chrono::milliseconds(50));
               return Call(method, params, attempt + 1);
            }
            Fail(message);
         }
         return reply.value("result", json::object());
      }

   private:
      // Other programs use the default port too. A line of JSON gets a line of JSON back from Infinite;
      // a web server answers with something else. No token is sent until that is known.
      static bool SpeaksOurs(int fd)
      {
#if defined(_WIN32)
         const DWORD wait = 1500;
#else
         const timeval wait{ 1, 500000 };
#endif
         setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&wait), sizeof wait);
         const std::string line = "{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"ping\",\"params\":{}}\n";
         if (NetCompat::NetSend(fd, line.data(), line.size(), 0) < 0)
            return false;
         std::string answer;
         char c;
         while (answer.size() < 65536 && NetCompat::NetRecv(fd, &c, 1, 0) == 1 && c != '\n')
            answer += c;
#if defined(_WIN32)
         const DWORD forever = 0;
#else
         const timeval forever{ 0, 0 };
#endif
         setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&forever), sizeof forever);
         return json::parse(answer, nullptr, false).is_object();
      }

      // The next call starts over with a fresh connection.
      [[noreturn]] void Lost()
      {
         NetCompat::NetClose(mFd);
         mFd = -1;
         mBuffer.clear();
         Fail("the app closed the connection");
      }

      int mFd = -1;
      int mNextId = 0;
      std::string mToken, mBuffer;
   };

   Live gLive;

   // One call that answers instead of ending the process: what a script or the tool server needs.
   bool TryCall(const std::string& method, const json& params, json& result, std::string& error)
   {
      try
      {
         result = gLive.Call(method, params);
         return true;
      }
      catch (const Failure& f) { error = f.message; }
      catch (const std::exception& e) { error = e.what(); }
      return false;
   }

   // A session of our own (`infinite serve`), for when no window is open or a patch file was named. It ends with this
   // process. Its input is closed, or it would eat what is meant for us.
   class OwnSession
   {
   public:
      ~OwnSession()
      {
         if (!mStarted)
            return;
         json r;
         std::string e;
         TryCall("quit", json::object(), r, e);
      }

      void Start(const std::string& patch)
      {
         Args run{ "--edit" };
         if (!patch.empty())
            run.push_back(patch);
         for (const char* a : { "--serve", "--idle", "1440" })
            run.push_back(a);
         const std::string exe = SelfPath();
#if defined(_WIN32)
         std::string line = "\"" + exe + "\"";
         for (const std::string& a : run)
            line += " \"" + a + "\"";
         FILE* out = _wpopen(AppPaths::FsPath("\"" + line + " <nul\"").c_str(), L"r");
#else
         int fds[2] = { -1, -1 };
         if (pipe(fds) != 0)
            Fail("cannot open a pipe");
         const pid_t child = fork();
         if (child == 0)
         {
            if (FILE* none = fopen("/dev/null", "r"))
               dup2(fileno(none), 0);
            dup2(fds[1], 1);
            close(fds[0]);
            close(fds[1]);
            std::vector<char*> argv{ const_cast<char*>(exe.c_str()) };
            for (const std::string& a : run)
               argv.push_back(const_cast<char*>(a.c_str()));
            argv.push_back(nullptr);
            execv(exe.c_str(), argv.data());
            _exit(127);
         }
         close(fds[1]);
         FILE* out = child < 0 ? nullptr : fdopen(fds[0], "r");
#endif
         if (out == nullptr)
            Fail("cannot start a session");
         std::string text;
         for (int c; (c = fgetc(out)) != EOF;)
         {
            if (c != '\n')
            {
               text += (char)c;
               continue;
            }
            const json hello = json::parse(text, nullptr, false);
            text.clear();
            if (!hello.is_object() || !hello.contains("session"))
               continue;
            const std::string pid = std::to_string(hello["session"].get<long>());
#if defined(_WIN32)
            _putenv_s("INFINITE_SESSION", pid.c_str());
#else
            setenv("INFINITE_SESSION", pid.c_str(), 1);
#endif
            mStarted = true;
            // Whatever it prints later is read and dropped, so it never blocks on a full pipe.
            std::thread([out] { char drop[4096]; while (fread(drop, 1, sizeof drop, out) > 0) {} }).detach();
            return;
         }
         Fail("the session did not start");
      }

   private:
      bool mStarted = false;
   };

   // A node by index, `selected`, or its title or type when exactly one node has it.
   int NodeRef(const std::string& ref)
   {
      if (!ref.empty() && std::all_of(ref.begin(), ref.end(), [](char c) { return c >= '0' && c <= '9'; }))
         return atoi(ref.c_str());
      if (ref == "selected" || ref == "sel")
      {
         const json nodes = gLive.Call("selection")["nodes"];
         if (nodes.empty())
            Fail("no node is selected");
         return nodes[0].value("index", -1);
      }
      std::vector<int> hits;
      const json nodes = gLive.Call("list_nodes")["nodes"];
      for (const json& n : nodes)
         if (n.value("title", std::string()) == ref)
            hits.push_back(n.value("index", -1));
      if (hits.empty())
         for (const json& n : nodes)
            if (n.value("type", std::string()) == ref)
               hits.push_back(n.value("index", -1));
      if (hits.size() == 1)
         return hits[0];
      Fail(hits.empty() ? "no node named '" + ref + "'" : "'" + ref + "' matches " + std::to_string(hits.size()) + " nodes; use the index");
   }

   // "4" or "4:1": a node and a pin number.
   void SplitPin(const std::string& text, std::string& node, int& pin, int fallback)
   {
      const size_t colon = text.rfind(':');
      node = colon == std::string::npos ? text : text.substr(0, colon);
      pin = colon == std::string::npos ? fallback : atoi(text.c_str() + colon + 1);
   }

   // ---- Code ---------------------------------------------------------------------------------

   enum class Output { Picture, Sound, Geometry, Notes };

   struct Language
   {
      const char* kind;      // `code new` and --type
      const char* type;      // node type
      const char* category;  // node category
      const char* key;       // the text control holding the code
      const char* extension;
      Output output;
      bool gpuOnly;          // compiles only with a GL context, so a check must draw a frame
      const char* starter;
   };

   const Language kLanguages[] = {
      { "field-pixel", "FieldPixel", "Source", "code", ".field", Output::Picture, false,
        "# Field Pixel: runs once per pixel. uv is 0..1, col is the output colour.\nparam float speed = 0.5 [0, 4]\ncol = vec3(uv.x, uv.y, 0.5 + 0.5 * sin(t * speed * 6.28))\n" },
      { "field-synth", "Field Synth", "Synths", "code", ".synth.field", Output::Sound, false,
        "# Field Synth: runs once per sample. out is the audio output.\nparam float pitch = 220 [20, 2000]\nstate float phase = 0\nphase = fract(phase + pitch / sr)\nout = sin(phase * 6.28318) * 0.3\n" },
      { "field-modifier", "Field Modifier", "3D", "code", ".modifier.field", Output::Geometry, false,
        "# Field Modifier: runs once per point. P is the position.\nparam float amount = 0.2 [0, 1]\nP.y += sin(P.x * 4 + t) * amount\n" },
      { "field-primitive", "Field Primitive", "3D", "code", ".primitive.field", Output::Geometry, false, "" },
      { "sketch", "Sketch", "Source", "code", ".sketch.js", Output::Picture, false,
        "// Sketch: draw(t) runs each frame. Every param() is a knob you can modulate.\nparam(\"size\", 240, 10, 600);\n\nfunction draw(t) {\n  background(0.04);\n  fill(hsl(t * 0.1, 0.7, 0.6));\n  noStroke();\n  circle(width / 2, height / 2, size * (1 + 0.2 * Math.sin(t * 2)));\n}\n" },
      { "sketch3d", "Sketch 3D", "3D", "code", ".sketch3d.js", Output::Geometry, false,
        "// Sketch 3D: draw(t) builds a mesh. Feed the node into Render 3D to see it.\nparam(\"count\", 12, 1, 48);\n\nfunction draw(t) {\n  for (let i = 0; i < count; i++) {\n    push();\n    rotateY(TAU * i / count + t * 0.3);\n    translate(1.2, 0, 0);\n    fill(hsl(i / count, 0.7, 0.6));\n    box(0.25);\n    pop();\n  }\n}\n" },
      { "shadertoy", "Shadertoy", "Source", "stImage", ".glsl", Output::Picture, true,
        "// Shadertoy: the Image pass. iTime, iResolution, iChannel0-3 come from the preamble.\nuniform float speed; // 0..4 = 1\n\nvoid mainImage(out vec4 fragColor, in vec2 fragCoord) {\n  vec2 uv = fragCoord / iResolution.xy;\n  fragColor = vec4(uv, 0.5 + 0.5 * sin(iTime * speed), 1.0);\n}\n" },
      { "formula", "Formula", "Source", "formula", ".formula", Output::Picture, true, "" },
      { "equation", "Equation Synth", "Synths", "formula", ".equation", Output::Sound, false, "" },
   };

   const Language* LanguageByKind(const std::string& kind)
   {
      for (const Language& l : kLanguages)
         if (kind == l.kind)
            return &l;
      return nullptr;
   }

   const Language* LanguageByType(const std::string& type)
   {
      for (const Language& l : kLanguages)
         if (type == l.type)
            return &l;
      return nullptr;
   }

   const Language& LanguageOf(const std::string& path, const std::string& forced)
   {
      if (!forced.empty())
      {
         if (const Language* l = LanguageByKind(forced))
            return *l;
         Fail("unknown code kind '" + forced + "'; see `infinite code kinds`", kExitUsage);
      }
      // The longest match wins, so a.sketch3d.js is not read as plain JS.
      const Language* best = nullptr;
      for (const Language& l : kLanguages)
      {
         const std::string ext = l.extension;
         if (path.size() >= ext.size() && path.compare(path.size() - ext.size(), ext.size(), ext) == 0 &&
             (best == nullptr || ext.size() > std::string(best->extension).size()))
            best = &l;
      }
      if (best == nullptr)
         Fail("cannot tell the language of " + path + "; add --type <kind>", kExitUsage);
      return *best;
   }

   std::string Escape(const std::string& value)
   {
      std::string clean;
      for (char c : value)
      {
         if (c == '\\')
            clean += "\\\\";
         else if (c == '\n')
            clean += "\\n";
         else if (c != '\r')
            clean += c;
      }
      return clean;
   }

   std::string TempPath(const std::string& name)
   {
      std::error_code ec;
      const auto dir = std::filesystem::temp_directory_path(ec) / "infinite-cli";
      std::filesystem::create_directories(dir, ec);
#if defined(_WIN32)
      const int pid = _getpid();
#else
      const int pid = getpid();
#endif
      return (dir / (std::to_string(pid) + "-" + name)).u8string();
   }

   // A one-node patch around the code, so a check runs the same compile as the app.
   std::string WrapInPatch(const Language& l, const std::string& code, const std::string& passKey)
   {
      return "infinite-patch 1\nnode 1 " + std::string(l.category) + " " + l.type + "\n  s " +
             (passKey.empty() ? std::string(l.key) : passKey) + " " + Escape(code) + "\nend\n";
   }

   json IssueShape(const json& issue)
   {
      const std::string message = issue.value("message", std::string());
      json out = { { "code", issue.value("code", std::string()) }, { "message", message }, { "hint", issue.value("hint", std::string()) } };
      std::smatch m;
      static const std::regex kAt("(?:line |:)(\\d+)(?::(\\d+))?");
      if (std::regex_search(message, m, kAt))
      {
         out["line"] = atoi(m[1].str().c_str());
         out["col"] = m[2].matched ? atoi(m[2].str().c_str()) : 0;
      }
      else
      {
         out["line"] = 0;
         out["col"] = 0;
      }
      return out;
   }

   json CheckCode(const Language& l, const std::string& code, const std::string& passKey, bool look)
   {
      const std::string patch = TempPath("check.inf");
      const std::string png = TempPath("check.png");
      WriteFile(patch, WrapInPatch(l, code, passKey));
      json result = { { "ok", true }, { "language", l.kind }, { "errors", json::array() } };

      const auto absorb = [&](const Run& run)
      {
         const json reply = LastJson(run.out);
         if (run.code != 0 || !reply.value("ok", false))
         {
            result["ok"] = false;
            if (reply.is_object() && reply.contains("errors"))
               for (const json& issue : reply["errors"])
                  if (issue.value("code", std::string()).rfind("E_", 0) == 0 || result["errors"].empty())
                     result["errors"].push_back(IssueShape(issue));
         }
         return reply;
      };

      absorb(RunSelf({ "--validate", patch, "--lenient" }, true));
      if (result["ok"].get<bool>() && (l.gpuOnly || look) && l.output == Output::Picture)
      {
         const json reply = absorb(RunSelf({ "--frame", patch, "0.5", png, "--node", "1" }, true));
         if (reply.is_object() && reply.contains("frame_stats"))
            result["frame_stats"] = reply["frame_stats"];
         if (look && result["ok"].get<bool>())
            result["file"] = png;
      }
      std::error_code ec;
      std::filesystem::remove(AppPaths::FsPath(patch), ec);
      return result;
   }

   std::string PassKey(const std::string& pass)
   {
      static const std::map<std::string, std::string> keys = {
         { "image", "stImage" }, { "bufa", "stBufA" }, { "bufb", "stBufB" }, { "bufc", "stBufC" }, { "bufd", "stBufD" }, { "common", "stCommon" }
      };
      if (pass.empty())
         return std::string();
      const auto it = keys.find(pass);
      if (it == keys.end())
         Fail("unknown pass '" + pass + "' (image, bufa, bufb, bufc, bufd, common)", kExitUsage);
      return it->second;
   }

   struct Example
   {
      std::string name, code;
   };

   template <typename Node>
   void AddPresets(std::vector<Example>& out)
   {
      for (const auto& p : Node::Presets())
         out.push_back({ p.name, p.code });
   }

   std::vector<Example> Examples(const std::string& kind)
   {
      std::vector<Example> out;
      int n = 0;
      if (kind == "sketch")
      {
         const SketchPresets::Entry* e = SketchPresets::All(n);
         for (int i = 0; i < n; i++)
            out.push_back({ e[i].name, e[i].code });
      }
      else if (kind == "sketch3d")
      {
         const Sketch3DPresets::Entry* e = Sketch3DPresets::All(n);
         for (int i = 0; i < n; i++)
            out.push_back({ e[i].name, e[i].code });
      }
      else if (kind == "field-pixel")
         AddPresets<FieldPixelNode>(out);
      else if (kind == "field-synth")
         AddPresets<FieldSynthNode>(out);
      else if (kind == "field-modifier")
         AddPresets<FieldElementNode>(out);
      else if (kind == "field-primitive")
         AddPresets<FieldPrimitiveNode>(out);
      else if (kind == "formula")
         AddPresets<FormulaNode>(out);
      return out;
   }

   // The `s <key>` line of one node in patch text, escaped. Empty when absent.
   std::string PatchNodeCode(const std::string& patch, int index, const std::string& key)
   {
      std::istringstream in(patch);
      std::string line;
      bool inNode = false;
      const std::string head = "node " + std::to_string(index) + " ";
      while (std::getline(in, line))
      {
         const size_t first = line.find_first_not_of(" \t");
         const std::string body = first == std::string::npos ? std::string() : line.substr(first);
         if (body.rfind("node ", 0) == 0)
            inNode = body.rfind(head, 0) == 0;
         else if (inNode && body.rfind("s " + key + " ", 0) == 0)
            return body.substr(key.size() + 3);
      }
      return std::string();
   }

   std::string Unescape(const std::string& raw)
   {
      std::string out;
      for (size_t i = 0; i < raw.size(); i++)
      {
         if (raw[i] == '\\' && i + 1 < raw.size() && (raw[i + 1] == 'n' || raw[i + 1] == '\\'))
            out += raw[++i] == 'n' ? '\n' : '\\';
         else
            out += raw[i];
      }
      return out;
   }

   bool ReplacePatchNodeCode(std::string& patch, int index, const std::string& key, const std::string& code)
   {
      std::istringstream in(patch);
      std::string line, out;
      bool inNode = false, done = false;
      const std::string head = "node " + std::to_string(index) + " ";
      while (std::getline(in, line))
      {
         const size_t first = line.find_first_not_of(" \t");
         const std::string body = first == std::string::npos ? std::string() : line.substr(first);
         if (body.rfind("node ", 0) == 0)
            inNode = body.rfind(head, 0) == 0;
         if (inNode && !done && body == "end")
         {
            out += "  s " + key + " " + Escape(code) + "\n";
            done = true;
         }
         else if (inNode && !done && body.rfind("s " + key + " ", 0) == 0)
         {
            line = line.substr(0, first) + "s " + key + " " + Escape(code);
            done = true;
         }
         out += line + "\n";
      }
      if (done)
         patch = out;
      return done;
   }

   // The language of a live node, by its type.
   const Language& LiveLanguage(int index)
   {
      const json nodes = gLive.Call("list_nodes")["nodes"];
      for (const json& n : nodes)
         if (n.value("index", -1) == index)
         {
            if (const Language* l = LanguageByType(n.value("type", std::string())))
               return *l;
            Fail(n.value("type", std::string()) + " holds no code");
         }
      Fail("no node " + std::to_string(index));
   }

   // ---- Field Coder task cards (docs/plans/field-coder Block 3) ----------------------------------

   void SetEnvVar(const char* name, const std::string& value)
   {
#if defined(_WIN32)
      _putenv_s(name, value.c_str());
#else
      setenv(name, value.c_str(), 1);
#endif
   }

   // How to start the local executor, as a command line. In order: INFINITE_FIELD_CODER; the Field Coder
   // extension pack (Settings > Extensions: its own Python and llama-server, runtime.json says where); then,
   // for development, `field-coder` on PATH or the tools/field-coder/field-coder of the source tree this binary
   // was built in. Empty when none exists. A pack run also gets FIELD_CODER_HOME and INFINITE_BIN.
   std::vector<std::string> FieldCoderCommand()
   {
      std::error_code ec;
      if (const char* env = getenv("INFINITE_FIELD_CODER"); env != nullptr && *env != 0)
         return std::filesystem::exists(AppPaths::FsPath(env), ec) ? std::vector<std::string> { env } : std::vector<std::string>();
      if (const std::string pack = Extensions::PackDir("field-coder"); !pack.empty())
      {
         std::ifstream in(AppPaths::FsPath(pack + "/runtime.json"), std::ios::binary);
         std::stringstream text;
         text << in.rdbuf();
         const json runtime = json::parse(text.str(), nullptr, false);
         if (runtime.is_object())
         {
            const std::string python = pack + "/" + runtime.value("python", std::string());
            const std::string entry = pack + "/" + runtime.value("entry", std::string());
            if (std::filesystem::is_regular_file(AppPaths::FsPath(python), ec) &&
                std::filesystem::is_regular_file(AppPaths::FsPath(entry), ec))
            {
               SetEnvVar("FIELD_CODER_HOME", pack);
               SetEnvVar("INFINITE_BIN", SelfPath());
               return { python, "-I", entry }; // -I: the user's PYTHONHOME/PYTHONPATH must not reach the pack's Python
            }
         }
      }
#if !defined(_WIN32)
      if (const char* path = getenv("PATH"))
      {
         std::stringstream dirs(path);
         std::string dir;
         while (std::getline(dirs, dir, ':'))
            if (!dir.empty() && std::filesystem::exists(AppPaths::FsPath(dir + "/field-coder"), ec))
               return { dir + "/field-coder" };
      }
      for (std::filesystem::path at = AppPaths::FsPath(SelfPath()).parent_path(); !at.empty() && at != at.root_path(); at = at.parent_path())
      {
         const std::filesystem::path launcher = at / "tools" / "field-coder" / "field-coder";
         if (std::filesystem::exists(launcher, ec))
            return { launcher.u8string() };
      }
#endif
      return {};
   }

   // A typed hand-back from this side of the card call, in the shape field-coder prints.
   json CardHandback(const std::string& code, const std::string& reason)
   {
      return { { "ok", false }, { "handback", code }, { "reason", reason }, { "last_output", "" }, { "errors", json::array() } };
   }

   // `infinite code card <card.json|-> [--apply]`: one small edit to the local model. It fills the
   // target from the open window (the node's code, or the patch for a propose card), and prints a
   // checked edit or a typed hand-back. --apply puts a passing code edit into the target node.
   int CardVerb(Args args, bool apply)
   {
      if (args.empty())
         Fail("usage: infinite code card <card.json|-> [--apply]", kExitUsage);
      std::string text;
      if (args[0] == "-")
      {
         std::stringstream in;
         in << std::cin.rdbuf();
         text = in.str();
      }
      else
         text = ReadFile(args[0]);
      json card = json::parse(text, nullptr, false);
      if (!card.is_object())
      {
         Print(CardHandback("E_CARD", "the card is not a JSON object"));
         return 2;
      }
      if (!card.contains("target") || !card["target"].is_object())
         card["target"] = json::object();
      json& target = card["target"];
      const std::string kind = card.value("kind", std::string());
      int index = -1;
      std::string key;
      if (target.contains("node") && kind != "propose" && kind != "inf")
      {
         const json ref = target["node"];
         index = ref.is_number_integer() ? ref.get<int>() : NodeRef(ref.is_string() ? ref.get<std::string>() : std::string());
         const Language& l = LiveLanguage(index);
         key = l.key;
         if (kind.empty())
            card["kind"] = l.kind;
         if (!target.contains("code"))
         {
            const json params = gLive.Call("get_params", { { "index", index } });
            if (params.contains("s " + key))
               target["code"] = Unescape(params["s " + key].get<std::string>());
         }
      }
      if (kind == "propose" && !target.contains("patch"))
         target["patch"] = gLive.Call("patch_text").value("text", std::string());
      if (apply && (kind == "propose" || kind == "inf"))
         Fail("--apply takes code cards; a " + kind + " card returns calls or a patch for you to apply", kExitUsage);
      if (apply && index < 0)
         Fail("--apply needs target.node, the node to put the code in", kExitUsage);

      std::vector<std::string> command = FieldCoderCommand();
      if (command.empty())
      {
         Print(CardHandback("E_UNAVAILABLE", "Field Coder is not installed; add it in Settings > Extensions"));
         return 4;
      }
      const std::string cardFile = TempPath("card.json");
      WriteFile(cardFile, card.dump());
      const std::string exe = command[0];
      Args launchArgs(command.begin() + 1, command.end());
      launchArgs.push_back("card");
      launchArgs.push_back(cardFile);
      const Run run = RunProgram(exe, launchArgs, true);
      std::error_code ec;
      std::filesystem::remove(AppPaths::FsPath(cardFile), ec);
      json result = LastJson(run.out);
      if (!result.is_object() || !result.contains("ok"))
      {
         Print(CardHandback("E_UNAVAILABLE", "field-coder exited " + std::to_string(run.code) + " without a result"));
         return 4;
      }
      if (apply && result.value("ok", false))
      {
         gLive.Call("set_param", { { "index", index }, { "name", key }, { "value", result.value("output", std::string()) } });
         result["applied"] = { { "node", index }, { "key", key } };
      }
      Print(result);
      return result.value("ok", false) ? 0 : (result.value("handback", std::string()) == "E_CARD" ? 2 : 4);
   }

   int CodeVerb(Args args)
   {
      if (args.empty())
         Fail("usage: infinite code kinds|new|check|push|pull|watch|errors|docs|examples|card", kExitUsage);
      const std::string verb = args[0];
      args.erase(args.begin());
      if (verb == "card")
      {
         const bool apply = TakeFlag(args, "--apply");
         return CardVerb(args, apply);
      }
      std::string forced, node, patch, pass;
      TakeOption(args, "--type", forced);
      TakeOption(args, "--node", node);
      TakeOption(args, "--patch", patch);
      TakeOption(args, "--pass", pass);
      const bool look = TakeFlag(args, "--look");
      const std::string passKey = PassKey(pass);

      if (verb == "kinds")
      {
         json kinds = json::array();
         for (const Language& l : kLanguages)
            kinds.push_back({ { "kind", l.kind }, { "node", l.type }, { "extension", l.extension } });
         Print(kinds);
         return 0;
      }
      if (verb == "new")
      {
         if (args.empty())
            Fail("usage: infinite code new <kind> [file]", kExitUsage);
         const Language* l = LanguageByKind(args[0]);
         if (l == nullptr)
            Fail("unknown code kind '" + args[0] + "'; see `infinite code kinds`", kExitUsage);
         std::string starter = l->starter;
         if (starter.empty())
         {
            const std::vector<Example> found = Examples(l->kind);
            if (found.empty())
               Fail(std::string("no starter for ") + l->kind);
            starter = found[0].code;
         }
         if (args.size() < 2)
         {
            fputs(starter.c_str(), stdout);
            return 0;
         }
         if (std::filesystem::exists(AppPaths::FsPath(args[1])))
            Fail(args[1] + " already exists");
         WriteFile(args[1], starter);
         Print(json{ { "file", args[1] }, { "kind", l->kind } });
         return 0;
      }
      if (verb == "check")
      {
         if (args.empty())
            Fail("usage: infinite code check <file> [--type kind] [--look] [--pass name]", kExitUsage);
         const json result = CheckCode(LanguageOf(args[0], forced), ReadFile(args[0]), passKey, look);
         Print(result);
         return result["ok"].get<bool>() ? 0 : 3;
      }
      if (verb == "docs")
      {
         const std::string language = args.empty() ? std::string() : args[0];
         if (language == "field")
            fputs(AISkillContent::kFieldLanguageMarkdown, stdout);
         else if (language == "expressions" || language == "expr")
            fputs(AISkillContent::kExpressionGlobalsMarkdown, stdout);
         else if (language == "sketch")
            fputs(TermDocs::kSketch, stdout);
         else if (language == "sketch3d")
            fputs(TermDocs::kSketch3D, stdout);
         else if (language == "glsl" || language == "shadertoy")
            fputs(TermDocs::kGlsl, stdout);
         else if (language == "patch")
            fputs(AISkillContent::kPatchAuthoringMarkdown, stdout);
         else
            Fail("usage: infinite code docs field|sketch|sketch3d|glsl|expressions|patch", kExitUsage);
         return 0;
      }
      if (verb == "examples")
      {
         if (args.empty())
            Fail("usage: infinite code examples <kind> [name]", kExitUsage);
         const std::vector<Example> found = Examples(args[0]);
         if (found.empty())
            Fail("no examples for '" + args[0] + "'");
         if (args.size() == 1)
         {
            for (const Example& e : found)
               printf("%s\n", e.name.c_str());
            return 0;
         }
         for (const Example& e : found)
            if (e.name == args[1])
            {
               fputs(e.code.c_str(), stdout);
               return 0;
            }
         Fail("no example '" + args[1] + "'");
      }
      if (verb == "errors")
      {
         if (!args.empty() && IsPatchFile(args[0]))
            return PassThrough({ "--validate", args[0], "--lenient" });
         Print(gLive.Call("code_errors"));
         return 0;
      }
      if (verb == "pull")
      {
         const std::string ref = !node.empty() ? node : !args.empty() ? args[0] : std::string("selected");
         const std::string file = args.size() >= (node.empty() ? 2u : 1u) ? args[node.empty() ? 1 : 0] : std::string();
         std::string code;
         std::string extension;
         if (!patch.empty())
         {
            const std::string text = ReadFile(patch);
            const int index = atoi(ref.c_str());
            for (const Language& l : kLanguages)
            {
               const std::string raw = PatchNodeCode(text, index, passKey.empty() ? l.key : passKey);
               if (!raw.empty())
               {
                  code = Unescape(raw);
                  extension = l.extension;
                  break;
               }
            }
            if (extension.empty())
               Fail("node " + ref + " of " + patch + " holds no code");
         }
         else
         {
            const int index = NodeRef(ref);
            const Language& l = LiveLanguage(index);
            const json params = gLive.Call("get_params", { { "index", index } });
            const std::string key = "s " + (passKey.empty() ? std::string(l.key) : passKey);
            if (!params.contains(key))
               Fail("node " + std::to_string(index) + " has no " + key);
            code = Unescape(params[key].get<std::string>());
            extension = l.extension;
         }
         if (file.empty())
            fputs(code.c_str(), stdout);
         else
         {
            WriteFile(file, code);
            Print(json{ { "file", file }, { "extension", extension } });
         }
         return 0;
      }
      if (verb == "push" || verb == "watch")
      {
         if (args.empty())
            Fail("usage: infinite code " + verb + " <file> --node <node> [--patch p.inf] [--pass name]", kExitUsage);
         const std::string file = args[0];
         const Language& l = LanguageOf(file, forced);
         const std::string key = passKey.empty() ? std::string(l.key) : passKey;
         const auto send = [&]() -> json
         {
            const std::string code = ReadFile(file);
            json result = CheckCode(l, code, passKey, false);
            if (!result["ok"].get<bool>())
            {
               result["pushed"] = false;
               return result;
            }
            if (!patch.empty())
            {
               std::string text = ReadFile(patch);
               if (!ReplacePatchNodeCode(text, atoi(node.c_str()), key, code))
                  Fail("no node " + node + " in " + patch);
               WriteFile(patch, text);
            }
            else
               gLive.Call("set_param", { { "index", NodeRef(node.empty() ? "selected" : node) }, { "name", key }, { "value", code } });
            result["pushed"] = true;
            return result;
         };
         if (verb == "push")
         {
            const json result = send();
            Print(result);
            return result["ok"].get<bool>() ? 0 : 3;
         }
         std::error_code ec;
         auto seen = std::filesystem::file_time_type::min();
         for (;;)
         {
            const auto now = std::filesystem::last_write_time(AppPaths::FsPath(file), ec);
            if (!ec && now != seen)
            {
               seen = now;
               Print(send());
               fflush(stdout);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
         }
      }
      Fail("unknown code verb '" + verb + "'", kExitUsage);
   }

   // ---- Patches ------------------------------------------------------------------------------

   std::vector<std::vector<std::string>> Recipes()
   {
      std::vector<std::vector<std::string>> out;
      std::istringstream in(ReadFile(app::BundledResourcePath("templates/index.txt")));
      std::string line;
      while (std::getline(in, line))
      {
         if (line.empty() || line[0] == '#')
            continue;
         std::vector<std::string> fields;
         std::istringstream cols(line);
         std::string field;
         while (std::getline(cols, field, '|'))
            fields.push_back(field);
         if (fields.size() >= 4)
            out.push_back(fields);
      }
      return out;
   }

   int PatchCheck(Args args)
   {
      std::string want;
      TakeOption(args, "--want", want);
      // No file, or --reset: the open window. What propose cannot know - does the patch reach an output,
      // sound since the last edit, stay free of NaN and clipping.
      if (args.empty() || (args.size() == 1 && args[0] == "--reset"))
      {
         const json reply = gLive.Call("check", { { "reset", !args.empty() } });
         Print(reply);
         return reply.value("ok", false) ? 0 : 1;
      }
      const std::string file = args[0];
      json result = { { "ok", false }, { "file", file }, { "stages", json::array() } };
      const auto stage = [&](const std::string& name, bool ok, json detail) -> bool
      {
         detail["stage"] = name;
         detail["ok"] = ok;
         result["stages"].push_back(detail);
         return ok;
      };
      const auto finish = [&](bool ok)
      {
         result["ok"] = ok;
         Print(result);
         return ok ? 0 : 3;
      };

      const Run validate = RunSelf({ "--validate", file, "--for-render" }, true);
      const json report = LastJson(validate.out);
      json loads = json::object();
      if (report.is_object())
         for (const char* key : { "errors", "warnings" })
            if (report.contains(key))
               loads[key] = report[key];
      if (!stage("loads", validate.code == 0, loads))
         return finish(false);

      const std::string canon = TempPath("canon.inf");
      RunSelf({ "--canonicalize", file, canon }, true);
      const json dead = PatchReach::UnreachableNodes(ReadFile(canon));
      std::error_code ec;
      std::filesystem::remove(AppPaths::FsPath(canon), ec);
      if (!stage("reachable", dead.empty(), { { "unreachable", dead } }))
         return finish(false);

      const bool wantPicture = want.find("moving-picture") != std::string::npos;
      const std::string dir = TempPath("frames");
      std::filesystem::create_directories(AppPaths::FsPath(dir), ec);
      const std::string sheet = dir + "/sheet.png";
      const Run frames = RunSelf({ "--frame", file, "0,1,2,3", dir + "/", "--contact-sheet", sheet }, true);
      const json frameReport = LastJson(frames.out);
      json picture = { { "contact_sheet", sheet } };
      bool pictureOk = frames.code == 0;
      if (frameReport.is_object() && frameReport.contains("frame_stats"))
      {
         picture["frame_stats"] = frameReport["frame_stats"];
         std::set<std::string> distinct;
         if (frameReport.contains("files"))
            for (const json& f : frameReport["files"])
               if (f.is_string() && f.get<std::string>() != sheet)
                  distinct.insert(ReadFile(f.get<std::string>()));
         picture["distinct_frames"] = distinct.size();
         if (wantPicture && distinct.size() < 2)
            pictureOk = false;
      }
      if (frames.code != 0 && frameReport.is_object() && frameReport.contains("errors"))
         picture["errors"] = frameReport["errors"];
      if (!stage("picture", pictureOk, picture))
         return finish(false);

      const bool wantSound = want.find("sound") != std::string::npos;
      const std::string summary = TempPath("audio.json");
      const Run audio = RunSelf({ "--audio-summary", file, summary, "--duration", "4" }, true);
      const json audioReport = LastJson(audio.out);
      json sound = audioReport.is_object() && audioReport.contains("audio_summary") ? json{ { "audio_summary", audioReport["audio_summary"] } } : json::object();
      bool soundOk = audio.code == 0 || !wantSound;
      if (wantSound && sound.contains("audio_summary"))
      {
         const json& s = sound["audio_summary"];
         if (s.value("silent", false) || s.value("clipping", false))
            soundOk = false;
      }
      return finish(stage("sound", soundOk, sound));
   }

   int PatchVerb(Args args)
   {
      if (args.empty())
         Fail("usage: infinite patch recipes|new|check|layout|apply", kExitUsage);
      const std::string verb = args[0];
      args.erase(args.begin());
      if (verb == "recipes")
      {
         for (const auto& r : Recipes())
            printf("%-20s %s: %s\n", r[0].c_str(), r[2].c_str(), r[3].c_str());
         return 0;
      }
      if (verb == "new")
      {
         std::string recipe = "first-image";
         TakeOption(args, "--recipe", recipe);
         if (args.empty())
            Fail("usage: infinite patch new --recipe <name> out.inf", kExitUsage);
         const std::string source = app::BundledResourcePath(("templates/" + recipe + ".inf").c_str());
         if (!std::filesystem::exists(AppPaths::FsPath(source)))
            Fail("no recipe '" + recipe + "'; see `infinite patch recipes`");
         if (std::filesystem::exists(AppPaths::FsPath(args[0])))
            Fail(args[0] + " already exists");
         WriteFile(args[0], ReadFile(source));
         Print(json{ { "file", args[0] }, { "recipe", recipe } });
         return 0;
      }
      if (verb == "check")
         return PatchCheck(args);
      if (verb == "layout")
      {
         if (args.empty())
            Fail("usage: infinite patch layout <file.inf> [out.inf]", kExitUsage);
         const std::string canon = TempPath("layout.inf");
         const Run run = RunSelf({ "--canonicalize", args[0], canon, "--keep-ids" }, true);
         if (run.code != 0)
         {
            fputs(run.out.c_str(), stdout);
            return run.code;
         }
         Patch::Data data;
         std::string error;
         if (!Patch::ReadText(ReadFile(canon), data, error))
            Fail(error);
         for (Patch::NodeRecord& n : data.nodes)
            n.hasPos = false;
         PatchLayout::Apply(data);
         std::string text;
         if (!Patch::WriteText(data, text))
            Fail("could not write the patch");
         WriteFile(args.size() > 1 ? args[1] : args[0], text);
         std::error_code ec;
         std::filesystem::remove(AppPaths::FsPath(canon), ec);
         Print(json{ { "file", args.size() > 1 ? args[1] : args[0] }, { "nodes", data.nodes.size() } });
         return 0;
      }
      if (verb == "apply")
      {
         if (args.empty())
            Fail("usage: infinite patch apply <file.inf>", kExitUsage);
         Print(gLive.Call("load_patch_text", { { "text", ReadFile(args[0]) } }));
         return 0;
      }
      Fail("unknown patch verb '" + verb + "'", kExitUsage);
   }

   // ---- The rest ------------------------------------------------------------------------------

   const char* kHelp = R"(infinite: drive Infinite from a terminal. Live when the app answers, headless given a .inf file.

Look     look [node]  graph [p.inf]  explain [p.inf]  params <node> [--full]  selection  status  nodes  describe <type>
Edit     add <type> [x y]  remove <node>  connect <src[:out]> <dst[:slot]>  disconnect <dst[:slot]>
         set <node> <key> <value>  reset <node> <key>  mod <src[:out]> <dst> <key> [lo hi]  mod clear <dst> <key>  mod curve <dst> <key> <-1..1>
         expr <node> <key> <text>  bypass <node> [on|off]  batch <file|->  undo [any]  redo
         place <node> <x> <y> [z]  camera [key=value]...  light [node=<n>] [key=value]...
         select <node>...|all|none  focus <node>  copy  paste  duplicate  group  ungroup  view3d-add <node>...  view2d-add <node>...
         view2d layers|fields|'<json call or [calls]>'|-   (one gated batch, one undo step)
Patch    new [synth|effect|3d]  recent  open <p.inf>  save [p.inf]  import <file>... [into <node>]  files <words>  reveal <file>  validate <p.inf>  canonicalize <in> <out>  apply <p.inf>
Play     play  stop  rewind  seek <seconds>  tempo <bpm>
Timeline timeline [track|clip|marker|group|loop|snap|render] ...  (times in beats, key=value sets fields)
         session scene|launch|stop|add|insert|send|sceneset|slot ...
         notes get|add|set|delete|move|quantize|transform|export <clip>  notes generate <type> [key=value]  perf ...
Sound    sound-to-patch <clean> <effected> [--agent claude|codex|antigravity|custom|none] [--out <folder>] [--rounds 1-3]
         (write the effect as Field code from the same sound before and after it; deep reverbs are weak)
         compare <reference> <yours|p.inf|p.field> [--keep <folder>] [--seconds n] [--rounds n] [--tune] [--partials] [--in <sound>] [--out <wav>] [--json]
         (what differs between two sounds; with --keep, one round of adjust-and-compare: keeps the best, says when to
         stop; --tune first searches the knobs of a Field code file and writes the best values into it)
Make     studio generate <part> [bars=n]  studio status|export [path=]|node <type>|get|set
Nodes    node <node> rename <name>, params|viewport on|off, panel, window [close|fullscreen|transparent|display <n>], timeline|session [video|audio], preset <name>
         library list|add|remove|refresh samples|media [folder]
See      shot <node> [out.png]  frame [p.inf] <t> <out.png>  render <p.inf> <out.mp4>  audio <p.inf> <out.json>
Code     code kinds|new|check|push|pull|watch|errors|docs|examples  code card <card.json|-> [--apply]
Generate patch recipes|new|check|layout|apply
App      panel [name|settings/<place>] [open|close] [bottom|right|left|top]  settings [key [value]]|devices|midi|apply|updates|reset|logs|gpu [n]|global [name [expr]]|extension <file>
         show list|next|prev|go <n>|lock|panic|check|add|remove <n>|clear|open|save|fade <ms>|quantize <n>|launch <n>
         view fit|params on|off|clearcards|metronome [on|off]  quit
API      api [area|command|words]  api where <command|node>  api recipes [name]  api --all   (works with no app open)
         <command> [key=value ...|json]  why <node>  capabilities  serve [p.inf] [--idle <minutes>] [--replay <log>]
         mcp [p.inf]   (the tool server for agents)   script <file.js|-> [--on p.inf [--save out.inf]] [--seconds N] [--dry-run]
Learn    context  attention  guide  docs [topic [name]]  find <words>  version
Watch    watch
Terminal term open|list|read|send|run

<node> is an index, `selected`, or a title or type that only one node has.
)";

   // `infinite sound-to-patch`: the whole match from a terminal (src/core/soundmatch).
   int SoundToPatch(const Args& args)
   {
      const char* usage = "usage: infinite sound-to-patch <clean> <effected> [--agent claude|codex|antigravity|custom|none] "
                          "[--out <folder>] [--rounds 1-3]";
      std::vector<std::string> files;
      std::string agent, out;
      SoundMatch::Options options;
      for (size_t i = 0; i < args.size(); i++)
      {
         const std::string& a = args[i];
         if ((a == "--agent" || a == "--out" || a == "--rounds") && i + 1 < args.size())
         {
            const std::string& v = args[++i];
            if (a == "--agent")
               agent = v;
            else if (a == "--out")
               out = v;
            else
               options.rounds = std::clamp(atoi(v.c_str()), 1, 3);
         }
         else if (a.rfind("--", 0) == 0)
            Fail(usage, kExitUsage);
         else
            files.push_back(a);
      }
      if (files.size() != 2)
         Fail(usage, kExitUsage);
      SoundMatch::Clip dry, wet;
      std::string error;
      if (!SoundMatch::LoadSound(files[0], dry, error) || !SoundMatch::LoadSound(files[1], wet, error))
         Fail(error);
      if (out.empty())
      {
         const std::filesystem::path w = AppPaths::FsPath(files[1]);
         out = (w.parent_path() / (w.stem().u8string() + " match")).u8string();
      }
      if (agent != "none")
      {
         const SoundMatch::Route route = SoundMatch::PickAgent(agent);
         if (route.problem.empty())
         {
            printf("agent: %s (it uses your own account or key)\n", route.name.c_str());
            options.agent = SoundMatch::RouteAgent(route);
         }
         else if (!agent.empty())
            Fail(route.problem);
         else
            printf("no agent is set up; trying the built-in effect shapes only\n");
      }
      options.progress = [](const std::string& line)
      {
         printf("  %s\n", line.c_str());
         fflush(stdout);
      };
      const SoundMatch::Result r = SoundMatch::Match(dry, wet, options);
      for (const SoundMatch::Round& round : r.rounds)
         if (round.error.empty())
            printf("%-28s error %.2f (%d tries)\n", round.source.c_str(), round.errors.total, round.tries);
         else
            printf("%-28s %s\n", round.source.c_str(), round.error.c_str());
      if (!r.ok)
         Fail("no match: " + r.error);
      printf("error against the effected sound (0 = identical): %.2f before, %.2f after (%s)\n", r.before.total,
             r.after.total, r.source.c_str());
      for (const std::string& w : r.probes.warnings)
         printf("note: %s\n", w.c_str());
      if (!SoundMatch::SaveResult(out, files[0], r, error))
         Fail(error);
      printf("wrote %s: match.inf (open it), effect.field, result.wav, target.wav, clean.wav\n", out.c_str());
      return 0;
   }

   // `infinite compare`: what differs between a reference sound and yours (a file, or a patch rendered here).
   int CompareVerb(const Args& args)
   {
      const char* usage = "usage: infinite compare <reference> <yours|patch.inf|code.field> [--keep <folder>] [--seconds n] "
                          "[--rounds n] [--tune [--budget n]] [--partials] [--in <sound>] [--out <wav>] [--json]";
      std::vector<std::string> files;
      std::string keep, inFile, outFile;
      double seconds = 0.0;
      int rounds = 8, budget = 600;
      bool asJson = false, tune = false, partials = false;
      for (size_t i = 0; i < args.size(); i++)
      {
         const std::string& a = args[i];
         if (a == "--json")
            asJson = true;
         else if (a == "--partials")
            partials = true;
         else if (a == "--in" && i + 1 < args.size())
            inFile = args[++i];
         else if (a == "--out" && i + 1 < args.size())
            outFile = args[++i];
         else if (a == "--tune")
            tune = true;
         else if ((a == "--keep" || a == "--seconds" || a == "--rounds" || a == "--budget") && i + 1 < args.size())
         {
            const std::string& v = args[++i];
            if (a == "--keep")
               keep = v;
            else if (a == "--budget")
               budget = std::clamp(atoi(v.c_str()), 10, 20000);
            else if (a == "--seconds")
               seconds = atof(v.c_str());
            else
               rounds = std::clamp(atoi(v.c_str()), 1, 40);
         }
         else if (a.rfind("--", 0) == 0)
            Fail(usage, kExitUsage);
         else
            files.push_back(a);
      }
      if (files.size() != 2)
         Fail(usage, kExitUsage);
      SoundMatch::Clip want, got;
      std::string error;
      if (!SoundMatch::LoadSound(files[0], want, error))
         Fail(error);
      std::string patch, sound = files[1];
      const bool code = files[1].size() > 6 && files[1].compare(files[1].size() - 6, 6, ".field") == 0;
      if ((tune || !inFile.empty()) && !code)
         Fail("--tune and --in need a Field code file (.field)", kExitUsage);
      if (code)
      {
         // The code alone, run the way a Field Effect node runs it. Its input is --in (the stage before it in a
         // chain) or the reference. No app, so fast.
         SoundMatch::Clip input = want;
         if (!inFile.empty())
         {
            if (!SoundMatch::LoadSound(inFile, input, error))
               Fail(error);
            input = SoundMatch::Resample(input, want.sampleRate);
            input.l.resize(want.l.size(), 0.0f);
            input.r.resize(want.r.size(), 0.0f);
         }
         std::string text;
         std::ifstream in(AppPaths::FsPath(files[1]));
         if (!in)
            Fail("could not read " + files[1]);
         text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
         SoundMatch::Kernel kernel;
         if (!kernel.Compile(text, error))
            Fail(files[1] + " does not compile: " + error);
         std::vector<double> values;
         for (const SoundMatch::Knob& k : kernel.Knobs())
            values.push_back(k.value);
         if (tune && !values.empty())
         {
            const SoundMatch::Target target(input, want);
            // Three searches, each from the best so far with its own random steps.
            for (unsigned seed = 1; seed <= 3; seed++)
            {
               const SoundMatch::FitResult fit = SoundMatch::Fit(kernel, target, budget / 3, seed);
               text = SoundMatch::WithDefaults(text, fit.knobs);
               for (size_t i = 0; i < values.size(); i++)
                  values[i] = fit.knobs[i].value;
               if (!kernel.Compile(text, error))
                  Fail("tuning broke the code: " + error);
            }
            if (!AppPaths::WriteFileAtomic(files[1], text, error))
               Fail(error);
         }
         if (!kernel.Render(input, values, got))
            Fail(files[1] + " makes a sound that is not finite");
      }
      else if (IsPatchFile(files[1]))
      {
         patch = files[1];
         sound = TempPath("compare.wav");
         const std::string report = TempPath("compare.json");
         const double length = seconds > 0.0 ? seconds : want.Frames() / want.sampleRate;
         std::error_code ec;
         std::filesystem::remove(AppPaths::FsPath(sound), ec);
         const Run run = RunSelf({ "--audio-summary", patch, report, "--wav", sound, "--duration",
                                   std::to_string(std::clamp(length, 0.1, SoundMatch::kMaxSeconds)) },
                                 true);
         if (run.code != 0 || !std::filesystem::exists(AppPaths::FsPath(sound), ec))
            Fail("could not render " + patch + ": " + LastJson(run.out).value("errors", json::array()).dump());
      }
      if (!code && !SoundMatch::LoadSound(sound, got, error))
         Fail(error);
      if (!outFile.empty() && !SoundMatch::WriteWav(outFile, got, error))
         Fail(error);
      const SoundMatch::Comparison c = SoundMatch::CompareSounds(want, got);
      SoundMatch::LoopState state;
      if (!keep.empty() && !SoundMatch::KeepRound(keep, want, got, patch, c.error, rounds, state, error))
         Fail(error);
      if (asJson)
      {
         json out = { { "error", c.error }, { "differences", json::array() } };
         for (const SoundMatch::Difference& d : c.differences)
            out["differences"].push_back({ { "what", d.what }, { "text", d.text } });
         if (!keep.empty())
            out["loop"] = { { "round", state.round }, { "first", state.first }, { "best", state.best },
                            { "best_round", state.bestRound }, { "improved", state.improved }, { "stop", state.stop },
                            { "why", state.why } };
         if (partials)
            for (const SoundMatch::Partial& p : SoundMatch::Partials(want))
               out["reference_partials"].push_back({ { "hz", p.hz }, { "db", p.db }, { "fall_s", p.fall } });
         printf("%s\n", out.dump().c_str());
         return 0;
      }
      if (partials)
      {
         printf("reference partials (Hz, loudest dB, seconds to fall 20 dB; -1 = it does not):\n");
         for (const SoundMatch::Partial& p : SoundMatch::Partials(want))
            printf("  %8.1f %6.1f %5.2f\n", p.hz, p.db, p.fall);
      }
      printf("error %.2f (0 = identical)\n", c.error);
      if (c.differences.empty())
         printf("  nothing stands out\n");
      for (const SoundMatch::Difference& d : c.differences)
         printf("  %-9s %s\n", d.what.c_str(), d.text.c_str());
      if (!keep.empty())
      {
         printf("round %d: %s. Best %.2f (round %d), first %.2f.\n", state.round,
                state.improved ? "new best, kept" : "not better than the best", state.best, state.bestRound, state.first);
         if (state.stop)
            printf("stop: %s. The best version is in %s.\n", state.why.c_str(), keep.c_str());
         else
            printf("change the patch for the largest difference above, then compare again.\n");
      }
      return 0;
   }

   // `infinite docs`: every manual and table an agent needs, by topic, so it never answers from memory.
   int Docs(const Args& args)
   {
      static const char* kTopics = R"(Topics (infinite docs <topic>):
  shortcuts      every keyboard shortcut on this system (needs the app open)
  panels         the panels, which are open, and the verb that opens each
  ui [part]      every panel, menu, column, button and dropdown, and what each does (part: a word of a heading, e.g. timeline)
  nodes [name]   the Node Field Guide: every node's card, or one node's card, help text and controls
  field          the Field manual (language, domains, nodes)
  headless       the headless guide: render, check and drive Infinite without the window
  connections    what can be cabled into what
  patch-format   the .inf file format
  geometry       geometry domains (points, prims, instances, attributes)
  sketch | sketch3d | glsl | expressions | patch   the code languages (same as `code docs`)
  map            which command answers which question, attention, buttons
  view2d         the 2D View agent surface: look, paint, paths, selections, masks, effects, undo
  visual | sound | film   craft: styles, composition, colour, type, genres, sound design, camera, sync
Validators: `infinite code check <file>` for Field (.field), Sketch (.sketch.js), Sketch 3D
(.sketch3d.js, three.js style), GLSL (.glsl), Formula and Equation; `infinite patch check <p.inf>`
for patches; `infinite code errors` for the open window.
)";
      const std::string topic = args.empty() ? std::string() : args[0];
      const std::string name = args.size() > 1 ? args[1] : std::string();
      if (topic.empty())
         fputs(kTopics, stdout);
      else if (topic == "shortcuts")
      {
         if (!gLive.Connect())
            Fail("the shortcut table comes from the running app; open Infinite first");
         fputs(gLive.Call("shortcuts")["text"].get<std::string>().c_str(), stdout);
      }
      else if (topic == "panels")
      {
         fputs(R"(viewport      the output picture; nodes' viewport cards dock here
modmatrix     modulation matrix: every source -> destination binding and its depth
perf          performance surface: macros, triggers and faders for playing live
mixer         hardware mixing desk: strips, sends, inserts, groups and master
timeline      clips on lanes for arranging a piece in time
session       clip launcher for playing clips live
samplestudio  record, generate, slice and shape samples, then drop the result on the canvas
pianoroll     notes of the selected note clip or pattern
drums         hardware step sequencer for Drum Sequencer nodes
view3d        3D View: arranges 3D outputs, camera and lights, before Render 3D
view2d        2D View: layered 2D compositing, paint, vector shapes and text (Scene 2D)
curveeditor   draw, record and assign MSEG curves to any knob
fieldpatcher  Field Patcher: visual node-box editor for writing Field programs
terminal      this Terminal and the agent chat
library       Node Library: browse and add nodes, presets and samples
showset       show set: patches to step through in a live set
history       undo history
settings      settings window
templates     starter patches
help          node help
shortcuts     shortcut list
Open, close or dock one: `infinite panel <name> open|close [bottom|right|left|top|fill]` (`fill` for view2d, view3d).
Settings opens at a page or section: `infinite panel settings/<place>`, a chat button `open:settings/<place>`.
Places: appearance theme node-colors cable-colors cards display backdrop canvas grid minimap cables audio devices
midi general autosave performance movement-log learning diagnostics updates field globals extensions plugins agents
terminal daw-plugin daw-sync 3d-view.
)", stdout);
         if (gLive.Connect())
            Print(gLive.Call("panel"));
      }
      else if (topic == "nodes")
      {
         const std::string all = AgentDocs::kNodeGuide;
         if (name.empty())
            fputs(all.c_str(), stdout);
         else
         {
            // One node, by card name or type: its card, in-app help text and controls (card-less nodes too).
            const std::string doc = chat::NodeDoc(name, all);
            if (doc.empty())
               Fail("no node called '" + name + "'; `infinite find <words>` finds one by what it does, `infinite nodes` lists every type");
            fputs(doc.c_str(), stdout);
         }
      }
      else if (topic == "ui")
      {
         const std::string all = AgentDocs::kUiGuide;
         if (name.empty())
            fputs(all.c_str(), stdout);
         else
         {
            // The sections whose heading names that part ("timeline", "matrix", "right-click").
            std::string want = name, out;
            std::transform(want.begin(), want.end(), want.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            // The rail's own names for panels whose manual section is titled otherwise.
            std::vector<std::string> wants = { want };
            static const std::pair<const char*, std::vector<const char*>> kAlias[] = {
               { "timeline", { "arrangement", "tracks" } }, { "clip", { "tracks" } }, { "mod matrix", { "modulation" } },
               { "matrix", { "modulation" } }, { "session", { "sound panels" } }, { "studio", { "sound panels" } },
               { "piano", { "sound panels" } }, { "terminal", { "command line" } }, { "chat", { "command line" } },
               { "agent", { "command line" } }, { "menu", { "menus", "right-click" } }, { "3d", { "3d view" } },
               { "view3d", { "3d view" } }, { "2d", { "2d view" } }, { "view2d", { "2d view" } },
               { "drum", { "drums" } }, { "drums", { "drums" } }, { "mixer", { "mixer" } },
               { "fieldpatcher", { "field patcher" } }, { "patcher", { "field patcher" } },
               { "curveeditor", { "curve editor" } }, { "curve", { "curve editor" } }, { "mseg", { "curve editor" } } };
            for (const auto& [from, to] : kAlias)
               if (want == from || (want.size() > 3 && std::string(from).find(want) == 0))
                  wants.insert(wants.end(), to.begin(), to.end());
            size_t at = 0;
            while ((at = all.find("\n## ", at)) != std::string::npos)
            {
               const size_t end = all.find("\n## ", at + 1);
               const std::string sec = all.substr(at + 1, end == std::string::npos ? std::string::npos : end - at - 1);
               std::string head = sec.substr(0, sec.find('\n'));
               std::transform(head.begin(), head.end(), head.begin(), [](unsigned char c) { return (char)std::tolower(c); });
               if (std::any_of(wants.begin(), wants.end(), [&](const std::string& w) { return head.find(w) != std::string::npos; }))
                  out += sec + "\n";
               at = end == std::string::npos ? all.size() : end;
            }
            if (out.empty())
               Fail("no part of the app called '" + name + "'; `infinite docs ui` has every panel");
            fputs(out.c_str(), stdout);
         }
      }
      else if (topic == "field")
         fputs(AgentDocs::kFieldManual, stdout);
      else if (topic == "headless")
         fputs(AgentDocs::kHeadlessGuide, stdout);
      else if (topic == "connections")
         fputs(AgentDocs::kConnectionRules, stdout);
      else if (topic == "patch-format")
         fputs(AgentDocs::kPatchFormat, stdout);
      else if (topic == "geometry")
         fputs(AgentDocs::kGeometryDomains, stdout);
      else if (topic == "view2d")
         fputs(TermDocs::kView2D, stdout);
      else if (topic == "map")
         fputs(AgentDocs::kSkillMap, stdout);
      else if (topic == "visual")
         fputs(AgentDocs::kSkillVisualCraft, stdout);
      else if (topic == "sound")
         fputs(AgentDocs::kSkillSoundCraft, stdout);
      else if (topic == "film")
         fputs(AgentDocs::kSkillFilmCraft, stdout);
      else if (topic == "sketch" || topic == "sketch3d" || topic == "glsl" || topic == "shadertoy" || topic == "expressions" || topic == "expr" || topic == "patch")
         return CodeVerb({ "docs", topic });
      else
      {
         fputs(kTopics, stderr);
         return kExitUsage;
      }
      return 0;
   }

   int Context()
   {
      json brief = json::object();
      if (gLive.Connect())
      {
         brief["app"] = gLive.Call("status");
         brief["target"] = "This is the open window the user is looking at. Edit it live with these verbs; do not write a new .inf unless asked.";
         brief["selection"] = gLive.Call("selection")["nodes"];
         // What the user points at: selected nodes, the control under the mouse, the one last touched,
         // the Tab-focused one and the open panels.
         brief["attention"] = gLive.Call("attention");
         brief["nodes"] = gLive.Call("list_nodes")["nodes"];
         brief["codeErrors"] = gLive.Call("code_errors")["errors"];
      }
      else
         brief["app"] = "not running; every verb that takes a .inf file still works";
      Print(brief);
      fputs(R"(
Loop: patch new, edit the .inf, patch check, fix, patch layout, patch apply.
Code loop: code new, edit, code check, code watch --node <n>, shot <n>.
Example, "add a blur after the noise and make it softer" (noise is node 1 and feeds node 2):
  infinite find blur               the type to add, in brackets
  infinite describe gaussianblur   its keys and input slots
  infinite add gaussianblur        prints the new node's index, say 3
  infinite connect 1 3:0
  infinite connect 3 2:0
  infinite set 3 uRadius 6
Facts come from `describe <type>`, `docs <topic>` and `code docs <language>`, never from memory.
`docs` lists the manuals: shortcuts, panels, ui, nodes, field, headless, connections, patch-format, geometry,
map, and the visual, sound and film crafts.
`infinite` with no verb lists every verb; `infinite guide` prints the patch authoring guide.
)", stdout);
      return 0;
   }

   int Watch()
   {
      json last;
      for (;;)
      {
         json now = { { "status", gLive.Call("status") }, { "selection", gLive.Call("selection")["nodes"] }, { "nodes", gLive.Call("list_nodes")["nodes"] } };
         now["status"].erase("seconds");
         now["status"].erase("beats");
         if (now != last)
         {
            for (auto it = now.begin(); it != now.end(); ++it)
               if (last.is_null() || last[it.key()] != it.value())
                  Print(json{ { "changed", it.key() }, { "value", it.value() } });
            fflush(stdout);
            last = now;
         }
         std::this_thread::sleep_for(std::chrono::milliseconds(300));
      }
   }

   int TermVerb(Args args)
   {
      if (args.empty())
         Fail("usage: infinite term open|list|read|send|run", kExitUsage);
      const std::string verb = args[0];
      args.erase(args.begin());
      std::string tabText, timeoutText = "60";
      TakeOption(args, "--tab", tabText);
      TakeOption(args, "--timeout", timeoutText);
      json params = json::object();
      if (!tabText.empty())
         params["tab"] = atoi(tabText.c_str());
      if (verb == "open")
      {
         Print(gLive.Call("term_open"));
         return 0;
      }
      if (verb == "list")
      {
         Print(gLive.Call("term_list"));
         return 0;
      }
      if (verb == "read")
      {
         Print(gLive.Call("term_read", params));
         return 0;
      }
      if (args.empty())
         Fail("usage: infinite term " + verb + " <text> [--tab n]", kExitUsage);
      if (verb == "send")
      {
         params["text"] = args[0];
         Print(gLive.Call("term_send", params));
         return 0;
      }
      if (verb == "run")
      {
         if (const char* own = getenv("INFINITE_TERM_TAB"); own != nullptr && (tabText.empty() || tabText == own))
            Fail("term run from inside a tab needs --tab <another tab>");
         // The exit code travels as the same OSC 133 mark a shell integration would send.
         params["text"] = args[0] + "; printf '\\033]133;D;%s\\007' $?\n";
         gLive.Call("term_send", params);
         params.erase("text");
         const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(atoi(timeoutText.c_str()));
         std::this_thread::sleep_for(std::chrono::milliseconds(300));
         json read = gLive.Call("term_read", params);
         while (read.value("busy", false) && std::chrono::steady_clock::now() < end)
         {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            read = gLive.Call("term_read", params);
         }
         std::this_thread::sleep_for(std::chrono::milliseconds(100));
         const bool timedOut = read.value("busy", false);
         read = gLive.Call("term_read", params);
         read["timedOut"] = timedOut;
         Print(read);
         return timedOut ? kExitFail : read.value("exitCode", 0);
      }
      Fail("unknown term verb '" + verb + "'", kExitUsage);
   }

   json ParamValue(const std::string& text)
   {
      return json(text);
   }

   int Add(const Args& args)
   {
      if (args.empty())
         Fail("usage: infinite add <type> [x y]", kExitUsage);
      const json categories = gLive.Call("list_node_types");
      const json& table = categories.contains("categories") ? categories["categories"] : categories;
      std::string category;
      for (auto it = table.begin(); it != table.end(); ++it)
         if (it->is_array() && std::find(it->begin(), it->end(), json(args[0])) != it->end())
            category = it.key();
      if (category.empty())
         Fail("no node type '" + args[0] + "'; see `infinite nodes`");
      json params = { { "typeName", args[0] }, { "category", category } };
      if (args.size() >= 3)
      {
         params["x"] = atof(args[1].c_str());
         params["y"] = atof(args[2].c_str());
      }
      Print(gLive.Call("create_node", params));
      return 0;
   }

   int Disconnect(const Args& args)
   {
      if (args.empty())
         Fail("usage: infinite disconnect <dst[:slot]>", kExitUsage);
      std::string nodeText;
      int slot = 0;
      SplitPin(args[0], nodeText, slot, 0);
      const int dst = NodeRef(nodeText);
      const json links = gLive.Call("get_graph")["links"];
      for (const json& link : links)
         if (link.value("dstIndex", -1) == dst && link.value("dstSlot", -1) == slot)
         {
            Print(gLive.Call("disconnect", { { "linkId", link.value("id", -1) } }));
            return 0;
         }
      Fail("no cable into " + args[0]);
   }

   int Dispatch(Args args)
   {
      if (args.empty() || args[0] == "help" || args[0] == "--help" || args[0] == "-h")
      {
         fputs(kHelp, stdout);
         return 0;
      }
      const std::string verb = args[0];
      args.erase(args.begin());
      const auto need = [&](size_t n, const char* usage)
      {
         if (args.size() < n)
            Fail(std::string("usage: infinite ") + usage, kExitUsage);
      };
      const auto call = [&](const std::string& method, const json& params = json::object())
      {
         Print(gLive.Call(method, params));
         return 0;
      };
      const auto transport = [&](const char* action, json params = json::object())
      {
         params["action"] = action;
         return call("transport", params);
      };

      if (verb == "--version" || verb == "version")
         return PassThrough({ "--version" });

      // The command table: read here, so it answers with no app open.
      if (verb == "api")
      {
         json result;
         std::string error;
         bool ok = true;
         const auto ask = [&](const char* name, const json& params) { app::api::Dispatch(name, params, result, error, ok); };
         std::string words;
         for (const std::string& a : args)
            words += (words.empty() ? "" : " ") + a;
         const std::string first = args.empty() ? std::string() : args[0], rest = args.size() < 2 ? std::string() : words.substr(first.size() + 1);
         const auto& all = app::api::Commands();
         if (args.empty())
            ask("api", json::object());
         else if (first == "where")
            ask("api.where", { { "name", rest } });
         else if (first == "recipes")
            ask("api.recipes", rest.empty() ? json::object() : json{ { "name", rest } });
         else if (first == "--all")
            ask("api", { { "full", true } });
         else if (args.size() == 1 && app::api::Find(first) != nullptr)
            ask("api.help", { { "name", first } });
         else if (args.size() == 1 && std::any_of(all.begin(), all.end(), [&](const app::api::Command& c) { return c.area == first; }))
            ask("api", { { "area", first } });
         else
            ask("api.search", { { "text", words } });
         if (!ok || !error.empty())
            Fail(error);
         Print(result);
         return 0;
      }
      // An Infinite that stays open with no window and answers every command, until `quit` or 30 idle minutes.
      if (verb == "serve")
      {
         Args run{ "--edit" };
         run.insert(run.end(), args.begin(), args.end());
         run.push_back("--serve");
         return PassThrough(run);
      }
      // The tool server for agents, over stdin and stdout.
      if (verb == "mcp")
      {
         OwnSession own;
         const std::string patch = args.empty() ? std::string() : args[0];
         bool ready = false;
         return InfiniteMcp::Run([&](const std::string& method, const json& params, json& result, std::string& error)
         {
            // Started by the first call that needs the app, so listing the tools costs nothing.
            if (!ready)
            {
               try
               {
                  if (!patch.empty() || !gLive.Connect())
                     own.Start(patch);
                  ready = true;
               }
               catch (const Failure& f)
               {
                  error = f.message;
                  return false;
               }
            }
            return TryCall(method, params, result, error);
         });
      }
      // JavaScript over every command, as one undo step.
      if (verb == "script")
      {
         const bool dry = TakeFlag(args, "--dry-run");
         std::string seconds = "60", on, save;
         TakeOption(args, "--seconds", seconds);
         TakeOption(args, "--on", on);
         TakeOption(args, "--save", save);
         need(1, "script <file.js | -> [--on patch.inf [--save out.inf]] [--seconds N] [--dry-run]");
         std::string code;
         if (args[0] == "-")
            code.assign(std::istreambuf_iterator<char>(std::cin), {});
         else
            code = ReadFile(args[0]);
         OwnSession own;
         // With no window open it runs on an empty patch of its own.
         if (!on.empty() || !gLive.Connect())
            own.Start(on);
         InfiniteScript::Outcome o;
         std::string note;
         InfiniteScript::AsOneStep("script", TryCall, [&](const InfiniteScript::Caller& step)
         {
            o = InfiniteScript::Run(code, step, std::max(1.0, atof(seconds.c_str())));
            return o.ok;
         }, !dry, note);
         fputs(o.log.c_str(), stdout);
         if (!note.empty())
            fprintf(stderr, "%s\n", note.c_str());
         if (!o.ok)
            Fail(o.error);
         if (!o.value.is_null())
            Print(o.value);
         if (!save.empty() && !dry)
            return call("save_patch", { { "path", std::filesystem::absolute(AppPaths::FsPath(save)).string() } });
         return 0;
      }
      // Any command of the table by its own name: infinite mesh.read node=a what=summary, or with JSON.
      if (verb == "call" || (verb.find('.') != std::string::npos && app::api::Find(verb) != nullptr) || verb == "why" || verb == "capabilities")
      {
         std::string method = verb;
         if (verb == "call")
         {
            need(1, "call <command> [json | key=value ...]");
            method = args[0];
            args.erase(args.begin());
         }
         json p = json::object();
         if (args.size() == 1 && !args[0].empty() && args[0][0] == '{')
         {
            p = json::parse(args[0], nullptr, false);
            if (!p.is_object())
               Fail("that is not a JSON object", kExitUsage);
         }
         else
         {
            const app::api::Command* c = app::api::Find(method);
            size_t plain = 0;
            for (const std::string& a : args)
            {
               size_t eq = 0;
               while (eq < a.size() && (std::isalnum((unsigned char)a[eq]) || a[eq] == '_'))
                  eq++;
               std::string key = a.substr(0, eq), value = eq < a.size() ? a.substr(eq + 1) : std::string();
               const app::api::Arg* arg = nullptr;
               const bool named = eq > 0 && eq < a.size() && a[eq] == '=';
               if (!named) // a word on its own fills the arguments in order
               {
                  if (c == nullptr || plain >= c->parsed.size())
                     Fail("usage: infinite " + method + " [json | key=value ...]   (infinite api " + method + ")", kExitUsage);
                  key = c->parsed[plain++].name, value = a;
               }
               if (c != nullptr)
                  for (const auto& known : c->parsed)
                     if (known.name == key)
                        arg = &known;
               const json parsed = json::parse(value, nullptr, false);
               p[key] = parsed.is_discarded() || (arg != nullptr && arg->type == "text") ? json(value) : parsed;
            }
         }
         return call(method, p);
      }

      // Look
      if (verb == "graph" || verb == "explain")
      {
         if (!args.empty() && IsPatchFile(args[0]))
            return PassThrough({ "--explain", args[0], "--json" });
         if (verb == "graph")
            return call("get_graph");
         Print(gLive.Call("explain")["text"]);
         return 0;
      }
      if (verb == "params")
      {
         need(1, "params <node> [--full]");
         return call("get_params", { { "index", NodeRef(args[0]) }, { "full", args.size() > 1 && args[1] == "--full" } });
      }
      if (verb == "selection")
         return call("selection");
      if (verb == "status")
         return call("status");
      if (verb == "nodes")
      {
         app::RegisterNodes();
         json table = json::object();
         for (const std::string& category : NodeFactory::Instance().GetCategories())
         {
            json names = json::array();
            for (const std::string& name : NodeFactory::Instance().GetNodesInCategory(category))
               if (!app::IsUnreleasedNode(name))
                  names.push_back(name);
            table[category] = names;
         }
         Print(table);
         return 0;
      }
      if (verb == "describe")
      {
         need(1, "describe <type>");
         return PassThrough({ "--describe", args[0] });
      }

      // Edit
      if (verb == "add")
         return Add(args);
      if (verb == "remove")
      {
         need(1, "remove <node>");
         return call("delete_node", { { "index", NodeRef(args[0]) } });
      }
      if (verb == "connect")
      {
         need(2, "connect <src[:output]> <dst[:slot]>");
         std::string src, dst;
         int output = 0, slot = 0;
         SplitPin(args[0], src, output, 0);
         SplitPin(args[1], dst, slot, 0);
         return call("connect", { { "srcIndex", NodeRef(src) }, { "srcOutput", output }, { "dstIndex", NodeRef(dst) }, { "dstSlot", slot } });
      }
      if (verb == "disconnect")
         return Disconnect(args);
      if (verb == "set")
      {
         need(3, "set <node> <key> <value>");
         return call("set_param", { { "index", NodeRef(args[0]) }, { "name", args[1] }, { "value", ParamValue(args[2]) } });
      }
      if (verb == "reset")
      {
         need(2, "reset <node> <key>");
         return call("reset_param", { { "index", NodeRef(args[0]) }, { "key", args[1] } });
      }
      if (verb == "mod")
      {
         if (!args.empty() && args[0] == "clear")
         {
            need(3, "mod clear <dst> <key>");
            return call("unbind_mod", { { "index", NodeRef(args[1]) }, { "key", args[2] } });
         }
         if (!args.empty() && args[0] == "curve")
         {
            need(4, "mod curve <dst> <key> <-1..1>");
            return call("mod_curve", { { "index", NodeRef(args[1]) }, { "key", args[2] }, { "curve", atof(args[3].c_str()) } });
         }
         need(3, "mod <src[:output]> <dst> <key> [lo hi]");
         std::string src;
         int output = 0;
         SplitPin(args[0], src, output, 0);
         json params = { { "src", NodeRef(src) }, { "output", output }, { "dst", NodeRef(args[1]) }, { "key", args[2] } };
         if (args.size() >= 5)
         {
            params["lo"] = atof(args[3].c_str());
            params["hi"] = atof(args[4].c_str());
         }
         return call("bind_mod", params);
      }
      if (verb == "expr")
      {
         need(3, "expr <node> <key> <text>");
         return call("set_expr", { { "index", NodeRef(args[0]) }, { "key", args[1] }, { "text", args[2] } });
      }
      if (verb == "bypass")
      {
         need(1, "bypass <node> [on|off]");
         return call("set_bypass", { { "index", NodeRef(args[0]) }, { "bypassed", args.size() < 2 || args[1] != "off" } });
      }
      // The verbs shared by the graph, the 2D View and 3D (ai-engine C2); the app resolves the node names.
      if (verb == "look")
         return call("look", args.empty() ? json::object() : json { { "node", args[0] } });
      if (verb == "place")
      {
         need(3, "place <node> <x> <y> [z]   (x y: a spot on the canvas; x y z: a 3D object's position)");
         json p = { { "node", args[0] } };
         if (args.size() >= 4)
            p["at"] = json::array({ atof(args[1].c_str()), atof(args[2].c_str()), atof(args[3].c_str()) });
         else
            p["x"] = atof(args[1].c_str()), p["y"] = atof(args[2].c_str());
         return call("place", p);
      }
      if (verb == "camera" || verb == "light")
      {
         // key=value words set the camera's or light's controls; node=<n> picks an existing light.
         json p = json::object();
         for (const std::string& a : args)
         {
            const size_t eq = a.find('=');
            if (eq == std::string::npos || eq == 0)
               Fail("usage: infinite " + verb + " [node=<n>] [key=value]...  (e.g. azimuth=30 intensity=2)", kExitUsage);
            const std::string key = a.substr(0, eq), value = a.substr(eq + 1);
            char* end = nullptr;
            const double number = strtod(value.c_str(), &end);
            p[key] = !value.empty() && *end == 0 && key != "node" ? json(number) : json(value);
         }
         return call(verb, p);
      }
      if (verb == "batch")
      {
         need(1, "batch <file|->");
         std::string text;
         if (args[0] == "-")
         {
            std::stringstream in;
            in << std::cin.rdbuf();
            text = in.str();
         }
         else
            text = ReadFile(args[0]);
         const json calls = json::parse(text, nullptr, false);
         if (!calls.is_array())
            Fail("batch wants a JSON array of {method, params}");
         return call("batch", { { "calls", calls } });
      }
      if (verb == "undo") // the agent's own last step; `undo any` also takes back one made by hand
         return call(verb, args.size() > 0 && args[0] == "any" ? json { { "any", true } } : json::object());
      if (verb == "redo")
         return call(verb);

      if (verb == "select")
      {
         need(1, "select <node>... | select all | select none");
         json nodes = json::array();
         if (args[0] != "all" && args[0] != "none")
            for (const std::string& node : args)
               nodes.push_back(NodeRef(node));
         return call("select", { { "all", args[0] == "all" }, { "nodes", nodes } });
      }
      if (verb == "focus")
      {
         need(1, "focus <node>");
         return call("focus", { { "index", NodeRef(args[0]) } });
      }
      if (verb == "view3d-add")
      {
         need(1, "view3d-add <node>...");
         json nodes = json::array();
         for (const std::string& node : args)
            nodes.push_back(NodeRef(node));
         return call("edit", { { "action", "view3d-add" }, { "nodes", nodes } });
      }
      if (verb == "view2d-add")
      {
         need(1, "view2d-add <node>...");
         json nodes = json::array();
         for (const std::string& node : args)
            nodes.push_back(NodeRef(node));
         return call("edit", { { "action", "view2d-add" }, { "nodes", nodes } });
      }
      if (verb == "view2d")
      {
         // layers | fields | look [layer] [max] | undo | redo | <json call or {op:apply, calls:[...]}> | - (the JSON on stdin)
         need(1, "view2d layers | fields | look [layer] [max] | undo | redo | '<json>' | -");
         if (args[0] == "layers" || args[0] == "fields" || args[0] == "undo" || args[0] == "redo")
            return call("view2d", { { "op", args[0] } });
         if (args[0] == "look")
         {
            json p = { { "op", "look" } };
            if (args.size() > 1)
               p["layer"] = std::atoi(args[1].c_str());
            if (args.size() > 2)
               p["max"] = std::atoi(args[2].c_str());
            return call("view2d", p);
         }
         std::string text = args[0];
         if (text == "-")
         {
            std::stringstream in;
            in << std::cin.rdbuf();
            text = in.str();
         }
         json p = json::parse(text, nullptr, false);
         if (p.is_array())
            p = { { "op", "apply" }, { "calls", p } };
         if (!p.is_object())
            Fail("view2d wants a JSON call {op, ...} or an array of calls");
         return call("view2d", p);
      }
      if (verb == "copy" || verb == "paste" || verb == "duplicate" || verb == "group" || verb == "ungroup")
         return call("edit", { { "action", verb } });

      // The app itself
      if (verb == "panel")
      {
         json params = json::object();
         for (const std::string& word : args)
         {
            if (word == "open" || word == "close")
               params["open"] = word == "open";
            else if (word == "bottom" || word == "right" || word == "left" || word == "top" || word == "fill")
               params["dock"] = word;
            else
               params["name"] = word;
         }
         return call("panel", params);
      }
      if (verb == "settings")
      {
         if (!args.empty() && (args[0] == "apply" || args[0] == "devices" || args[0] == "midi" || args[0] == "updates" || args[0] == "reset" || args[0] == "logs"))
            return call("settings", { { "action", args[0] } });
         if (!args.empty() && args[0] == "gpu")
            return call("settings", args.size() > 1 ? json{ { "action", "gpu" }, { "value", atoi(args[1].c_str()) } } : json{ { "action", "gpu" } });
         if (!args.empty() && args[0] == "extension")
         {
            need(2, "settings extension <file>");
            return call("settings", { { "action", "extension" }, { "path", std::filesystem::absolute(AppPaths::FsPath(args[1])).u8string() } });
         }
         if (!args.empty() && args[0] == "global")
         {
            json params = { { "action", "global" } };
            if (args.size() > 1)
               params["name"] = args[1];
            if (args.size() > 2)
               params["expr"] = args[2];
            return call("settings", params);
         }
         json params = json::object();
         if (!args.empty())
            params["key"] = args[0];
         if (args.size() > 1)
         {
            params["value"] = json::parse(args[1], nullptr, false);
            if (params["value"].is_discarded())
               params["value"] = args[1];
         }
         return call("settings", params);
      }
      if (verb == "show")
      {
         if (args.size() > 1 && (args[0] == "launch" || args[0] == "quantize" || args[0] == "fade"))
            return call("launch_quantize", { { "what", args[0] }, { "value", atof(args[1].c_str()) } });
         json params = { { "action", args.empty() ? "list" : args[0] } };
         if (args.size() > 1)
         {
            if (args[1] == "on" || args[1] == "off")
               params["on"] = args[1] == "on";
            else if (args[0] == "go" || args[0] == "remove")
               params["index"] = atoi(args[1].c_str());
            else
               params["path"] = std::filesystem::absolute(AppPaths::FsPath(args[1])).u8string();
         }
         return call("show", params);
      }
      if (verb == "view")
      {
         need(1, "view fit | view params on|off | view clearcards | view metronome [on|off]");
         if (args[0] == "fit")
            return call("fit_view");
         json params = { { "action", args[0] } };
         if (args.size() > 1 && args[0] == "params")
            params["show"] = args[1] == "on";
         else if (args.size() > 1)
            params["on"] = args[1] == "on";
         return call("view", params);
      }

      if (verb == "node" && args.size() >= 2)
      {
         json rest = json::array();
         for (size_t i = 2; i < args.size(); i++)
            rest.push_back(args[i]);
         return call("node", { { "index", NodeRef(args[0]) }, { "action", args[1] }, { "args", rest } });
      }
      if (verb == "library")
      {
         json rest = json::array();
         for (size_t i = 1; i < args.size(); i++)
            rest.push_back(args[i]);
         return call("library", { { "action", args.empty() ? std::string() : args[0] }, { "args", rest } });
      }
      if (verb == "timeline" || verb == "session" || verb == "notes" || verb == "perf" || verb == "studio")
      {
         // Words go through as they are; key=value words become fields.
         const bool nouns = verb == "timeline" || verb == "session";
         json params = json::object();
         json fields = json::object();
         json words = json::array();
         size_t at = 0;
         if (nouns && at < args.size())
            params["noun"] = args[at++];
         if (verb != "session" && at < args.size())
            params["action"] = args[at++];
         for (; at < args.size(); at++)
         {
            const size_t eq = args[at].find('=');
            if (eq == std::string::npos || eq == 0)
            {
               words.push_back(args[at]);
               continue;
            }
            json value = json::parse(args[at].substr(eq + 1), nullptr, false);
            fields[args[at].substr(0, eq)] = value.is_discarded() ? json(args[at].substr(eq + 1)) : value;
         }
         params["args"] = words;
         params["fields"] = fields;
         return call(verb, params);
      }

      // Patch
      if (verb == "new")
      {
         if (!args.empty())
            return call("spawn", { { "what", args[0] } });
         return call("new_patch");
      }
      if (verb == "recent")
         return call("recent");
      if (verb == "files")
      {
         // The user's own files by name, for `import`: the usual folders, newest first.
         need(1, "files <words> [audio|image|video|model|midi|patch]");
         std::string ask, kind;
         for (const std::string& w : args)
            if (w == "audio" || w == "image" || w == "video" || w == "model" || w == "midi" || w == "patch")
               kind = w;
            else
               ask += (ask.empty() ? "" : " ") + w;
         const std::string home = AppPaths::HomeDir();
         std::vector<std::string> roots = { std::filesystem::current_path().u8string() };
         for (const char* sub : { "Desktop", "Downloads", "Music", "Documents", "Pictures", "Movies", "Videos" })
            roots.push_back(home + "/" + sub);
         json out = json::array();
         for (const chat::FileHit& h : chat::FindFiles(ask, roots, kind))
            out.push_back({ { "path", h.path }, { "kind", h.kind } });
         if (out.empty())
            Fail("no " + (kind.empty() ? std::string("media") : kind) + " file named like '" + ask +
                 "' in Desktop, Downloads, Music, Documents, Pictures or Movies; ask the user where it is");
         Print(json{ { "files", out } });
         return 0;
      }
      if (verb == "reveal")
      {
         need(1, "reveal <file>");
         return call("reveal", { { "path", std::filesystem::absolute(AppPaths::FsPath(args[0])).u8string() } });
      }
      if (verb == "quit")
         return call("quit");
      if (verb == "open")
      {
         need(1, "open <file.inf>");
         return call("load_patch", { { "path", std::filesystem::absolute(AppPaths::FsPath(args[0])).u8string() } });
      }
      if (verb == "import")
      {
         // Files from this computer into the patch, as a Finder drop would: `into <node>` loads them into that node.
         need(1, "import <file>... [into <node>]");
         json paths = json::array();
         json params = json::object();
         for (size_t i = 0; i < args.size(); i++)
         {
            if (args[i] == "into" && i + 1 < args.size())
               params["index"] = NodeRef(args[++i]);
            else
               paths.push_back(std::filesystem::absolute(AppPaths::FsPath(args[i])).u8string());
         }
         params["paths"] = paths;
         return call("import", params);
      }
      if (verb == "save")
         return call("save_patch", args.empty() ? json::object() : json{ { "path", std::filesystem::absolute(AppPaths::FsPath(args[0])).u8string() } });
      if (verb == "validate")
      {
         need(1, "validate <file.inf>");
         Args flags = { "--validate" };
         flags.insert(flags.end(), args.begin(), args.end());
         return PassThrough(flags);
      }
      if (verb == "canonicalize")
      {
         need(2, "canonicalize <in.inf> <out.inf>");
         return PassThrough({ "--canonicalize", args[0], args[1] });
      }
      if (verb == "apply")
         return PatchVerb({ "apply", args.empty() ? std::string() : args[0] });

      // Play
      if (verb == "play" || verb == "stop" || verb == "rewind")
         return transport(verb.c_str());
      if (verb == "seek")
      {
         need(1, "seek <seconds>");
         return transport("seek", { { "seconds", atof(args[0].c_str()) } });
      }
      if (verb == "tempo")
      {
         need(1, "tempo <bpm>");
         return transport("tempo", { { "bpm", atof(args[0].c_str()) } });
      }
      // See and hear
      if (verb == "shot")
      {
         need(1, "shot <node> [out.png]");
         const std::string path = args.size() > 1 ? std::filesystem::absolute(AppPaths::FsPath(args[1])).u8string() : TempPath("shot.png");
         return call("screenshot_node", { { "index", NodeRef(args[0]) }, { "path", path } });
      }
      if (verb == "frame")
      {
         if (!args.empty() && IsPatchFile(args[0]))
         {
            need(3, "frame <file.inf> <times> <out.png>");
            Args flags = { "--frame" };
            flags.insert(flags.end(), args.begin(), args.end());
            return PassThrough(flags);
         }
         need(1, "frame <out.png>");
         return call("render_frame", { { "path", std::filesystem::absolute(AppPaths::FsPath(args.back())).u8string() } });
      }
      if (verb == "render" || verb == "audio")
      {
         need(2, verb == "render" ? "render <file.inf> <out.mp4> [options]" : "audio <file.inf> <out.json> [options]");
         Args flags = { verb == "render" ? "--render" : "--audio-summary" };
         flags.insert(flags.end(), args.begin(), args.end());
         return PassThrough(flags);
      }

      if (verb == "code")
         return CodeVerb(args);
      if (verb == "patch")
         return PatchVerb(args);
      if (verb == "compare")
         return CompareVerb(args);
      if (verb == "sound-to-patch")
         return SoundToPatch(args);
      if (verb == "context")
         return Context();
      if (verb == "docs")
         return Docs(args);
      if (verb == "find")
      {
         // Nodes for a plain-words ask, from every node card: pick from these, not from memory.
         std::string ask;
         for (const std::string& w : args)
            ask += (ask.empty() ? "" : " ") + w;
         if (ask.empty())
            Fail("usage: infinite find <what you want, in plain words>", kExitUsage);
         const std::vector<chat::NodeHit> hits = chat::FindNodes(ask, AgentDocs::kNodeGuide);
         if (hits.empty())
            Fail("no node card matches '" + ask + "'; try other words, or `infinite docs nodes`");
         for (const chat::NodeHit& h : hits)
         {
            if (app::IsUnreleasedNode(h.type.empty() ? h.name : h.type))
               continue;
            // The type to `add` goes in brackets when the card is named another way ("Wavetable Synth [Wavetable]").
            std::string name = h.name;
            if (!h.type.empty() && h.type != h.name)
               name += " [" + h.type + "]";
            printf("%-22s %s.%s%s\n", name.c_str(), h.kind.c_str(), h.purpose.empty() ? "" : " ", h.purpose.c_str());
         }
         printf("Add by the bracketed type when shown. How to use one (card, help, recipe): `infinite docs nodes <name>`. Params: `infinite describe <type>`.\n");
         return 0;
      }
      if (verb == "attention")
         return call("attention");
      if (verb == "guide")
      {
         fputs(kHelp, stdout);
         fputs(AISkillContent::kPatchAuthoringMarkdown, stdout);
         return 0;
      }
      if (verb == "watch")
         return Watch();
      if (verb == "term")
         return TermVerb(args);
      Fail("unknown verb '" + verb + "'; `infinite` lists them", kExitUsage);
   }
}

int Run(int argc, char** argv)
{
#if defined(_WIN32)
   Platform::AttachConsoleForHeadless();
#endif
   try
   {
      return Dispatch(Args(argv, argv + argc));
   }
   catch (const Failure& failure)
   {
      fprintf(stderr, "infinite: %s\n", failure.message.c_str());
      return failure.code;
   }
   catch (const std::exception& e)
   {
      fprintf(stderr, "infinite: %s\n", e.what());
      return kExitFail;
   }
}
}
