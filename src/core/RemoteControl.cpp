#include "RemoteControl.h"

#include "platform/NetCompat.h"

#include <cstdlib>
#include <deque>
#include <fstream>
#include <future>
#include <condition_variable>
#include <chrono>
#include <mutex>
#include <random>
#include <sstream>
#include <sys/stat.h>
#include <thread>
#include "platform/AppPaths.h"
#include "platform/common/ProcessTree.h"

#include <filesystem>

using json = nlohmann::json;

namespace RemoteControl
{
   namespace
   {
      struct PendingCommand
      {
         std::string method;
         json params;
         std::string token;
         std::promise<json> response; // JSON-RPC "result" or throws-carried error, see below
      };

      std::mutex gQueueMutex;
      std::condition_variable gQueueSignal;
      std::deque<PendingCommand*> gQueue;
      PendingCommand* gServing = nullptr;   // main thread: the command being answered, kept while it waits
      bool gWaits = false;

      std::string gToken;
      bool gStarted = false;
      int gPort = 0;

      std::string SettingsDir()
      {
         return AppPaths::AppSupportDir(); // creates if missing
      }

      std::string GenerateToken()
      {
         static const char kHex[] = "0123456789abcdef";
         std::random_device rd;
         std::mt19937_64 gen(rd());
         std::uniform_int_distribution<int> dist(0, 15);
         std::string token;
         token.reserve(32);
         for (int i = 0; i < 32; ++i)
            token += kHex[dist(gen)];
         return token;
      }

      void WriteTokenFile(const std::string& token)
      {
         const std::string dir = SettingsDir();
         if (dir.empty())
            return;
         std::ofstream file(AppPaths::FsPath(dir + "/control_token"));
         file << token;
      }

      std::string gInstanceFile;

      void RemoveInstanceFile()
      {
         std::error_code ec;
         if (!gInstanceFile.empty())
            std::filesystem::remove(AppPaths::FsPath(gInstanceFile), ec);
      }

      // One file per running app, so `infinite` can reach the app whose Terminal started it when the
      // port and token in the environment were lost, instead of whichever app holds the default port.
      void WriteInstanceFile(int port, const std::string& token, const std::string* session = nullptr)
      {
         const std::string dir = InstancesDir();
         if (dir.empty())
            return;
         std::error_code ec;
         std::filesystem::create_directories(AppPaths::FsPath(dir), ec);
         gInstanceFile = dir + "/" + std::to_string(ProcessTree::Self()) + ".json";
         std::ofstream file(AppPaths::FsPath(gInstanceFile));
         json j{ { "pid", ProcessTree::Self() }, { "port", port }, { "token", token } };
         if (session != nullptr)
            j["session"] = *session;
         file << j.dump();
         file.close();
         std::atexit(RemoveInstanceFile);
      }

      // Handles one client connection to completion (reads/replies until the
      // socket closes or a fatal error).
      void ServeConnection(int fd, const Handler* handlerHolder)
      {
         (void)handlerHolder;
         std::string buffer;
         char chunk[4096];
         for (;;)
         {
            NetSsize n = NetCompat::NetRecv(fd, chunk, sizeof(chunk), 0);
            if (n <= 0)
               break; // closed or error

            buffer.append(chunk, static_cast<size_t>(n));

            size_t newlinePos;
            while ((newlinePos = buffer.find('\n')) != std::string::npos)
            {
               std::string line = buffer.substr(0, newlinePos);
               buffer.erase(0, newlinePos + 1);
               if (line.empty())
                  continue;

               json request;
               json id = nullptr;
               json responseEnvelope;
               try
               {
                  request = json::parse(line);
                  id = request.value("id", json(nullptr));

                  auto* cmd = new PendingCommand();
                  cmd->method = request.value("method", std::string());
                  cmd->params = request.value("params", json::object());
                  cmd->token = request.value("token", std::string());

                  std::future<json> fut = cmd->response.get_future();
                  {
                     std::lock_guard<std::mutex> lock(gQueueMutex);
                     gQueue.push_back(cmd);
                  }
                  gQueueSignal.notify_all();
                  json result = fut.get(); // main thread fulfils this once per frame

                  responseEnvelope = { {"jsonrpc", "2.0"}, {"id", id} };
                  if (result.contains("__error__"))
                     responseEnvelope["error"] = { {"code", -32000}, {"message", result["__error__"]} };
                  else
                     responseEnvelope["result"] = result;
               }
               catch (const std::exception& e)
               {
                  responseEnvelope = { {"jsonrpc", "2.0"}, {"id", id},
                                       {"error", { {"code", -32700}, {"message", e.what()} } } };
               }

               std::string out = responseEnvelope.dump();
               out += "\n";
               NetCompat::NetSend(fd, out.data(), out.size(), 0);
            }
         }
         NetCompat::NetClose(fd);
      }

      // Binds the requested port, or the next free one, so a second running app gets a server of its own.
      int BindListener(int port, int& boundPort)
      {
         const int tries = port == 0 ? 1 : 10;
         for (int i = 0; i < tries; i++)
         {
            int listenFd = socket(AF_INET, SOCK_STREAM, 0);
            if (listenFd < 0)
               return -1;

            int yes = 1;
            NetCompat::NetSetSockOpt(listenFd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(static_cast<uint16_t>(port + i));
            addr.sin_addr.s_addr = inet_addr("127.0.0.1"); // loopback only - never 0.0.0.0

            if (bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 && listen(listenFd, 4) == 0)
            {
               socklen_t size = sizeof(addr);
               getsockname(listenFd, reinterpret_cast<sockaddr*>(&addr), &size);
               boundPort = ntohs(addr.sin_port);
               return listenFd;
            }
            NetCompat::NetClose(listenFd);
         }
         return -1;
      }

      void AcceptLoop(int listenFd)
      {
         for (;;)
         {
            int clientFd = accept(listenFd, nullptr, nullptr);
            if (clientFd < 0)
               continue;
            // Each client gets its own thread: the MCP server holds its connection
            // open, and a terminal's `infinite` must not wait behind it.
            std::thread(ServeConnection, clientFd, nullptr).detach();
         }
      }
   }

   void Start(int port)
   {
      if (gStarted)
         return;
      gStarted = true;

      gToken = GenerateToken();
      int boundPort = 0;
      const int listenFd = BindListener(port, boundPort);
      if (listenFd < 0)
         return;
      gPort = boundPort;
      // The token file belongs to the app on the requested port: a second app must not lock
      // out the MCP client of the first. Its own terminals get the token through the environment.
      if (boundPort == port || port == 0)
         WriteTokenFile(gToken);
      WriteInstanceFile(boundPort, gToken);

      std::thread(AcceptLoop, listenFd).detach();
   }

   void StartSession(const std::string& patch)
   {
      if (gStarted)
         return;
      gStarted = true;
      gToken = GenerateToken();
      const int listenFd = BindListener(0, gPort);
      if (listenFd < 0)
      {
         gPort = 0;
         return;
      }
      WriteInstanceFile(gPort, gToken, &patch);
      std::thread(AcceptLoop, listenFd).detach();
   }

   bool WaitPending(int milliseconds)
   {
      if (gServing != nullptr)
         return true;
      std::unique_lock<std::mutex> lock(gQueueMutex);
      return gQueueSignal.wait_for(lock, std::chrono::milliseconds(milliseconds), [] { return !gQueue.empty(); });
   }

   std::string InstancesDir()
   {
      const std::string dir = AppPaths::AppSupportDir();
      return dir.empty() ? dir : dir + "/instances";
   }

   int Port()
   {
      return gPort;
   }

   const std::string& Token()
   {
      return gToken;
   }

   bool MayWait(const std::string& method) { return gServing != nullptr && gServing->method == method; }
   void Wait() { gWaits = true; }

   void DrainPending(const Handler& handler)
   {
      std::deque<PendingCommand*> batch;
      if (gServing != nullptr)
         batch.push_back(gServing);   // it asked for another frame: nobody goes before it
      else
      {
         std::lock_guard<std::mutex> lock(gQueueMutex);
         batch.swap(gQueue);
      }

      for (size_t i = 0; i < batch.size(); i++)
      {
         PendingCommand* cmd = batch[i];
         if (cmd->token != gToken)
         {
            json err;
            err["__error__"] = "invalid or missing auth token";
            cmd->response.set_value(err);
         }
         else
         {
            std::string error;
            json out;
            bool ok = false;
            // A wrongly typed field (a string where a list is expected) threw out of the handler and ended the app.
            gServing = cmd;
            gWaits = false;
            try { ok = handler(cmd->method, cmd->params, out, error); }
            catch (const std::exception& e) { error = std::string("bad request: ") + e.what(); gWaits = false; }
            if (gWaits)
            {
               std::lock_guard<std::mutex> lock(gQueueMutex);
               gQueue.insert(gQueue.begin(), batch.begin() + (std::ptrdiff_t)i + 1, batch.end());
               return;
            }
            gServing = nullptr;
            if (ok)
            {
               cmd->response.set_value(out);
            }
            else
            {
               json err;
               err["__error__"] = error.empty() ? std::string("unknown error") : error;
               cmd->response.set_value(err);
            }
         }
         delete cmd;
      }
   }
}
