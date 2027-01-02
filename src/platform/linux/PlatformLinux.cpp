#include "platform/Platform.h"
#include "platform/AppPaths.h"
#include "platform/common/SingleInstance.h"
#include "platform/common/SubjectMaskOnnx.h"
#include "platform/linux/HostEnvironmentLinux.h"
#include "platform/linux/FileDialogLinux.h"
#include "platform/linux/PortalFileChooserLinux.h"
#include "platform/linux/PortalColorPickerLinux.h"
#include "tinyfiledialogs.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <climits>
#include <cstdint>
#include <algorithm>
#include <dlfcn.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/file.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>

extern char** environ;

namespace
{
   bool IsHeadlessOrExitAfter()
   {
      if (std::getenv("INFINITE_EXITAFTER") != nullptr)
         return true;
      const char* disp = std::getenv("DISPLAY");
      const char* wayland = std::getenv("WAYLAND_DISPLAY");
      if ((!disp || disp[0] == '\0') && (!wayland || wayland[0] == '\0'))
         return true;
      return false;
   }

   bool CheckExecutableOnPath(const char* exe)
   {
      const char* pathEnv = std::getenv("PATH");
      if (!pathEnv) return false;
      std::string pathStr = pathEnv;
      size_t start = 0;
      while (start < pathStr.size())
      {
         size_t colon = pathStr.find(':', start);
         std::string dir = (colon == std::string::npos) ? pathStr.substr(start) : pathStr.substr(start, colon - start);
         if (!dir.empty())
         {
            std::string full = dir + "/" + exe;
            if (access(full.c_str(), X_OK) == 0)
               return true;
         }
         if (colon == std::string::npos) break;
         start = colon + 1;
      }
      return false;
   }

   bool sDialogBackendChecked = false;
   bool sDialogBackendPresent = false;

   // A graphical helper, by tinyfiledialogs' own choice. Checking PATH ourselves disagreed with it:
   // yad counted here but tinyfiledialogs cannot drive yad, so it opened a terminal dialog instead.
   void EnsureDialogBackendChecked()
   {
      if (sDialogBackendChecked) return;
      sDialogBackendChecked = true;
      sDialogBackendPresent = Platform::LinuxDialog::HelperIsGraphical();
      if (!sDialogBackendPresent)
      {
         Platform::AppendLogLine(std::string("[WARNING] No graphical dialog helper (zenity, kdialog, qarma, matedialog) found; file dialogs "
                                 "rely on the desktop's file chooser portal") +
                                 (Platform::LinuxDialog::OwnPickerEnabled() ? ", then Infinite's own file browser" : "") +
                                 " (helper: " + Platform::LinuxDialog::HelperName() + ").");
      }
   }

   std::string AppendExtensionIfMissing(const std::string& path, const char* ext)
   {
      if (path.empty() || !ext || ext[0] == '\0')
         return path;
      std::string dotExt = (ext[0] == '.') ? std::string(ext) : (std::string(".") + ext);
      if (path.size() >= dotExt.size())
      {
         const std::string end = path.substr(path.size() - dotExt.size());
         if (strcasecmp(end.c_str(), dotExt.c_str()) == 0)
            return path;
      }
      return path + dotExt;
   }

   // Last folder a file dialog used. Dialogs start here (or in $HOME) so the
   // helper never receives an empty or bare-name default, which zenity/kdialog
   // turn into a bogus folder (issue #78).
   std::string& LastDialogDir()
   {
      static std::string dir;
      return dir;
   }

   std::string DialogStartDir()
   {
      namespace fs = std::filesystem;
      std::error_code ec;
      const std::string& last = LastDialogDir();
      if (!last.empty() && fs::is_directory(last, ec))
         return last;
      const char* home = std::getenv("HOME");
      if (home && home[0] != '\0' && fs::is_directory(home, ec))
         return home;
      return "/";
   }

   void RememberDialogDir(const std::string& chosen)
   {
      if (chosen.empty()) return;
      namespace fs = std::filesystem;
      std::error_code ec;
      fs::path p(chosen);
      fs::path dir = fs::is_directory(p, ec) ? p : p.parent_path();
      if (!dir.empty() && fs::is_directory(dir, ec))
         LastDialogDir() = dir.string();
   }

   // Save dialogs: absolute path = start folder + suggested file name.
   std::string SaveStart(const std::string& name)
   {
      if (!name.empty() && name[0] == '/') return name;
      return DialogStartDir() + "/" + name;
   }

   // Platform::SetDialogParentWindow: set on the main thread, read by the dialog's worker.
   std::mutex& DialogParentMutex()
   {
      static std::mutex m;
      return m;
   }
   std::string& DialogParentHandle()
   {
      static std::string handle;
      return handle;
   }
   std::atomic<bool> sSavePatchDialogUnavailable { false };
}

namespace Platform
{
   namespace LinuxDialog
   {
      namespace
      {
         thread_local bool tUnavailable = false;

         // tinyfiledialogs' backends that open a real window. Anything else ("dialog" and
         // "whiptail" in a terminal window, "basicinput" on stdin) is a text dialog.
         bool IsGraphicalHelper(const std::string& name)
         {
            for (const char* ok : { "zenity", "zenity3", "kdialog", "qarma", "matedialog", "xdialog", "tkinter" })
               if (name == ok)
                  return true;
            return false;
         }

         std::string QueryHelper(Kind kind)
         {
            ScopedHostEnvironment hostEnv;
            tinyfd_response[0] = '\0';
            const char* const any[] = { "*" };
            switch (kind)
            {
               case Kind::Save:
                  tinyfd_saveFileDialog("tinyfd_query", "", 0, any, nullptr);
                  break;
               case Kind::Folder:
                  tinyfd_selectFolderDialog("tinyfd_query", nullptr);
                  break;
               default:
                  tinyfd_openFileDialog("tinyfd_query", "", 0, any, nullptr, kind == Kind::OpenMany ? 1 : 0);
                  break;
            }
            return std::string(tinyfd_response);
         }

         const char* KindName(Kind kind)
         {
            switch (kind)
            {
               case Kind::Save: return "save";
               case Kind::Folder: return "folder";
               case Kind::OpenMany: return "open (several)";
               default: return "open";
            }
         }

         // Infinite's own file browser (FileDialogLinux.h, step 3).
         struct OwnPicker
         {
            std::atomic<bool> enabled { false };
            std::string exe;
            bool hadLibPath = false;
            std::string libPath;
         };
         OwnPicker& Own()
         {
            static OwnPicker own;
            return own;
         }

         enum class OwnResult
         {
            Chosen,
            Cancelled,
            Failed
         };

         // Starts `<exe> --file-picker <kind> <title> <start> <filter name> [patterns] --parent <handle>`
         // and reads the chosen paths from its stdout. Blocks until it exits, like zenity.
         OwnResult RunOwnPicker(const Spec& spec, const std::string& start, const std::string& parent, std::vector<std::string>& out,
                                std::string& why)
         {
            const OwnPicker& own = Own();
            std::vector<std::string> args { own.exe, "--file-picker" };
            args.push_back(spec.kind == Kind::Save ? "save" : spec.kind == Kind::OpenMany ? "many" : spec.kind == Kind::Folder ? "folder" : "open");
            args.push_back(spec.title);
            args.push_back(start);
            args.push_back(spec.filterName);
            for (const std::string& p : spec.patterns)
               args.push_back(p);
            if (!parent.empty())
            {
               args.push_back("--parent");
               args.push_back(parent);
            }
            std::vector<char*> argv;
            for (std::string& a : args)
               argv.push_back(const_cast<char*>(a.c_str()));
            argv.push_back(nullptr);

            // The caller's environment, except the library path: the dialog guard has swapped an
            // AppImage's bundled libraries out of it for host tools, and this is not a host tool.
            std::vector<std::string> env;
            for (char** e = environ; e != nullptr && *e != nullptr; ++e)
               if (std::strncmp(*e, "LD_LIBRARY_PATH=", 16) != 0)
                  env.emplace_back(*e);
            if (own.hadLibPath)
               env.push_back("LD_LIBRARY_PATH=" + own.libPath);
            std::vector<char*> envp;
            for (std::string& e : env)
               envp.push_back(const_cast<char*>(e.c_str()));
            envp.push_back(nullptr);

            int pipeFd[2] = { -1, -1 };
            if (pipe(pipeFd) != 0)
            {
               why = "no pipe";
               return OwnResult::Failed;
            }
            posix_spawn_file_actions_t actions;
            posix_spawn_file_actions_init(&actions);
            posix_spawn_file_actions_adddup2(&actions, pipeFd[1], STDOUT_FILENO);
            posix_spawn_file_actions_addclose(&actions, pipeFd[0]);
            posix_spawn_file_actions_addclose(&actions, pipeFd[1]);
            pid_t pid = 0;
            const int err = posix_spawn(&pid, own.exe.c_str(), &actions, nullptr, argv.data(), envp.data());
            posix_spawn_file_actions_destroy(&actions);
            close(pipeFd[1]);
            std::string text;
            if (err == 0)
            {
               char buf[4096];
               ssize_t n;
               while ((n = read(pipeFd[0], buf, sizeof buf)) > 0 || (n < 0 && errno == EINTR))
                  if (n > 0)
                     text.append(buf, (size_t)n);
            }
            close(pipeFd[0]);
            if (err != 0)
            {
               why = std::string("couldn't start ") + own.exe + ": " + std::strerror(err);
               return OwnResult::Failed;
            }
            int status = 0;
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
            {
            }
            if (!WIFEXITED(status))
            {
               why = "the file browser stopped unexpectedly";
               return OwnResult::Failed;
            }
            if (WEXITSTATUS(status) == 1)
               return OwnResult::Cancelled;
            if (WEXITSTATUS(status) != 0)
            {
               why = "the file browser couldn't open a window";
               return OwnResult::Failed;
            }
            for (size_t at = 0; at < text.size();)
            {
               const size_t nl = text.find('\n', at);
               const std::string line = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
               if (!line.empty() && line[0] == '/')
                  out.push_back(line);
               if (nl == std::string::npos)
                  break;
               at = nl + 1;
            }
            if (out.empty())
               return OwnResult::Cancelled;
            if (spec.kind != Kind::OpenMany)
               out.resize(1);
            return OwnResult::Chosen;
         }

         // "a|b|c" from tinyfiledialogs' multiple-selection answer.
         std::vector<std::string> SplitBars(const std::string& all)
         {
            std::vector<std::string> out;
            for (size_t at = 0; at <= all.size();)
            {
               const size_t bar = all.find('|', at);
               const std::string one = all.substr(at, bar == std::string::npos ? std::string::npos : bar - at);
               if (!one.empty())
                  out.push_back(one);
               if (bar == std::string::npos)
                  break;
               at = bar + 1;
            }
            return out;
         }
      }

      std::string HelperName() { return QueryHelper(Kind::Save); }

      bool HelperIsGraphical() { return IsGraphicalHelper(HelperName()); }

      bool Unavailable() { return tUnavailable; }

      void EnableOwnPicker()
      {
         OwnPicker& own = Own();
         if (own.enabled.load())
            return;
         own.exe = ExecutablePath();
         if (const char* lib = std::getenv("LD_LIBRARY_PATH"))
         {
            own.hadLibPath = true;
            own.libPath = lib;
         }
         own.enabled.store(!own.exe.empty());
      }

      bool OwnPickerEnabled() { return Own().enabled.load(); }

      std::vector<std::string> Run(const Spec& spec)
      {
         tUnavailable = false;
         std::vector<std::string> out;
         if (IsHeadlessOrExitAfter())
            return out;
         ScopedHostEnvironment hostEnv;
         namespace fs = std::filesystem;
         std::error_code ec;

         // Where the dialog starts: a folder, plus a file name for saves.
         std::string folder, name;
         if (spec.kind == Kind::Save)
         {
            const std::string full = SaveStart(spec.start);
            const size_t slash = full.find_last_of('/');
            folder = slash == std::string::npos ? DialogStartDir() : (slash == 0 ? std::string("/") : full.substr(0, slash));
            name = slash == std::string::npos ? full : full.substr(slash + 1);
         }
         else
         {
            folder = (!spec.start.empty() && fs::is_directory(spec.start, ec)) ? spec.start : DialogStartDir();
            while (folder.size() > 1 && folder.back() == '/')
               folder.pop_back();
         }

         std::string parent;
         {
            std::lock_guard<std::mutex> lock(DialogParentMutex());
            parent = DialogParentHandle();
         }
         const char* forced = std::getenv("INFINITE_FILE_DIALOG");
         const bool ownOnly = forced != nullptr && std::strcmp(forced, "infinite") == 0 && OwnPickerEnabled();

         // 1. The desktop's picker, attached to Infinite's window.
         if (!ownOnly)
         {
            Portal::Request req;
            req.parentWindow = parent;
            req.mode = spec.kind == Kind::Save ? Portal::Mode::Save
                     : spec.kind == Kind::OpenMany ? Portal::Mode::OpenMany
                     : spec.kind == Kind::Folder ? Portal::Mode::Folder
                     : Portal::Mode::Open;
            req.title = spec.title;
            req.folder = folder;
            req.name = name;
            req.filterName = spec.filterName;
            req.patterns = spec.patterns;
            std::string why;
            switch (Portal::Choose(req, out, why))
            {
               case Portal::Outcome::Chosen:
                  if (spec.kind == Kind::Folder && !out.empty() && !fs::is_directory(out[0], ec))
                     out[0] = fs::path(out[0]).parent_path().string(); // a portal without directory mode
                  if (!out.empty())
                     RememberDialogDir(out[0]);
                  return out;
               case Portal::Outcome::Cancelled:
                  out.clear();
                  return out;
               case Portal::Outcome::Unavailable:
                  out.clear();
                  AppendLogLine(std::string("[INFO] ") + KindName(spec.kind) + " dialog: no file chooser portal (" + why + ").");
                  break;
            }
         }

         // 2. A graphical helper, only when tinyfiledialogs will really use one.
         const std::string helper = ownOnly ? std::string() : QueryHelper(spec.kind);
         if (!IsGraphicalHelper(helper))
         {
            // 3. Infinite's own file browser.
            if (OwnPickerEnabled())
            {
               if (!ownOnly)
                  AppendLogLine(std::string("[INFO] ") + KindName(spec.kind) + " dialog: no graphical helper (tinyfiledialogs would use '" +
                                (helper.empty() ? std::string("nothing") : helper) + "'), so Infinite's own file browser opens.");
               const std::string start = spec.kind == Kind::Save ? (folder == "/" ? folder + name : folder + "/" + name) : folder;
               std::string why;
               switch (RunOwnPicker(spec, start, parent, out, why))
               {
                  case OwnResult::Chosen:
                     RememberDialogDir(out[0]);
                     return out;
                  case OwnResult::Cancelled:
                     out.clear();
                     return out;
                  case OwnResult::Failed:
                     out.clear();
                     AppendLogLine(std::string("[WARNING] ") + KindName(spec.kind) + " dialog: Infinite's file browser didn't open (" + why + ").");
                     break;
               }
            }
            else
               AppendLogLine(std::string("[WARNING] ") + KindName(spec.kind) + " dialog: no graphical helper (tinyfiledialogs would use '" +
                             (helper.empty() ? std::string("nothing") : helper) + "'), so no dialog opened.");
            tUnavailable = true;
            return out;
         }
         std::vector<const char*> pats;
         for (const std::string& p : spec.patterns)
            pats.push_back(p.c_str());
         const char* filterName = spec.filterName.empty() ? nullptr : spec.filterName.c_str();
         const char* res = nullptr;
         switch (spec.kind)
         {
            case Kind::Save:
               res = tinyfd_saveFileDialog(spec.title.c_str(), (folder == "/" ? folder + name : folder + "/" + name).c_str(),
                                           (int)pats.size(), pats.empty() ? nullptr : pats.data(), filterName);
               break;
            case Kind::Folder:
               res = tinyfd_selectFolderDialog(spec.title.c_str(), folder.c_str());
               break;
            default:
               res = tinyfd_openFileDialog(spec.title.c_str(), (folder == "/" ? folder : folder + "/").c_str(), (int)pats.size(),
                                           pats.empty() ? nullptr : pats.data(), filterName, spec.kind == Kind::OpenMany ? 1 : 0);
               break;
         }
         if (res == nullptr || res[0] == '\0')
            return out;
         if (spec.kind == Kind::OpenMany)
            out = SplitBars(res);
         else
            out.push_back(res);
         if (!out.empty())
            RememberDialogDir(out[0]);
         return out;
      }

      std::string RunOne(const Spec& spec)
      {
         const std::vector<std::string> paths = Run(spec);
         return paths.empty() ? std::string() : paths[0];
      }
   }
}

namespace Platform
{
   std::vector<std::string> PreferredLanguages()
   {
      // POSIX precedence: LANGUAGE (colon list, only honoured when the locale is not C), then
      // LC_ALL, LC_MESSAGES, LANG. "de_DE.UTF-8@euro" -> "de-DE"; "C"/"POSIX" carry no language.
      std::vector<std::string> out;
      auto addTag = [&out](std::string tag) {
         const size_t cut = tag.find_first_of(".@");
         if (cut != std::string::npos)
            tag.erase(cut);
         if (tag.empty() || tag == "C" || tag == "POSIX")
            return;
         for (char& c : tag)
            if (c == '_')
               c = '-';
         out.push_back(tag);
      };
      if (const char* langs = std::getenv("LANGUAGE"))
      {
         std::string all(langs);
         size_t start = 0;
         while (start <= all.size())
         {
            const size_t colon = all.find(':', start);
            addTag(all.substr(start, colon == std::string::npos ? std::string::npos : colon - start));
            if (colon == std::string::npos)
               break;
            start = colon + 1;
         }
      }
      for (const char* var : { "LC_ALL", "LC_MESSAGES", "LANG" })
         if (const char* v = std::getenv(var))
            if (v[0] != '\0')
            {
               addTag(v);
               break;
            }
      return out;
   }

   bool HasGuiDialogHelper()
   {
      EnsureDialogBackendChecked();
      return sDialogBackendPresent;
   }

   void PreventAppNap()
   {
      // No App Nap mechanism on Linux that affects GLFW.
   }

   namespace
   {
      // Projector pacing clock (see Platform.h). GLX/EGL/Wayland offer no
      // portable per-display vblank wait, so this is a steady timer at the
      // display's rate: the right cadence, not locked to scanout phase.
      struct DisplayRefreshClock
      {
         std::chrono::steady_clock::time_point last{};
         bool haveLast = false;
      };
      DisplayRefreshClock gRefreshClock;
   }

   bool WaitForDisplayRefresh(int /*x*/, int /*y*/, double refreshHz, int intervals)
   {
      using Clock = std::chrono::steady_clock;
      if (refreshHz <= 0.0 || intervals < 1)
         return false;
      DisplayRefreshClock& clock = gRefreshClock;
      const auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / refreshHz));
      const Clock::time_point now = Clock::now();
      if (!clock.haveLast)
      {
         clock.last = now;
         clock.haveLast = true;
      }
      Clock::time_point target = clock.last + period * intervals;
      if (now >= target) // late: next tick on the same phase grid
         target = clock.last + period * ((now - clock.last) / period + 1);
      const auto slack = target - Clock::now();
      if (slack > std::chrono::milliseconds(2))
         std::this_thread::sleep_for(slack - std::chrono::milliseconds(1));
      while (Clock::now() < target)
         std::this_thread::yield();
      clock.last = target;
      return true;
   }

   void StopDisplayRefreshClock()
   {
      gRefreshClock.haveLast = false;
   }

   double PollTrackpadMagnificationDelta()
   {
      // GLFW does not expose trackpad magnification gestures on X11/Wayland.
      return 0.0;
   }


   double PollTrackpadRotationDelta()
   {
      // GLFW does not expose trackpad rotate gestures on X11/Wayland.
      return 0.0;
   }

   double ProcessRssMb()
   {
      // /proc/self/status's VmRSS line is already in kB and needs no root
      // access, unlike /proc/self/smaps_rollup on some hardened kernels.
      std::ifstream in("/proc/self/status");
      if (!in.is_open())
         return -1.0;
      std::string line;
      while (std::getline(in, line))
      {
         if (line.rfind("VmRSS:", 0) != 0)
            continue;
         const long kb = std::strtol(line.c_str() + 6, nullptr, 10);
         return kb > 0 ? (double)kb / 1024.0 : -1.0;
      }
      return -1.0;
   }

   double ProcessFootprintMb()
   {
      // Resident plus swapped out, so pages pushed to swap under pressure
      // still count. Both lines are in kB in /proc/self/status.
      std::ifstream in("/proc/self/status");
      if (!in.is_open())
         return -1.0;
      long rssKb = -1;
      long swapKb = 0;
      std::string line;
      while (std::getline(in, line))
      {
         if (line.rfind("VmRSS:", 0) == 0)
            rssKb = std::strtol(line.c_str() + 6, nullptr, 10);
         else if (line.rfind("VmSwap:", 0) == 0)
            swapKb = std::strtol(line.c_str() + 7, nullptr, 10);
      }
      return rssKb > 0 ? (double)(rssKb + swapKb) / 1024.0 : -1.0;
   }

   std::string HwModelString()
   {
      // Populated by firmware/DMI on most desktops and laptops; world-
      // readable, no root needed. Absent in some VMs/containers, hence the
      // fallback rather than treating a miss as an error.
      std::ifstream in("/sys/devices/virtual/dmi/id/product_name");
      if (!in.is_open())
         return "unknown";
      std::string model;
      std::getline(in, model);
      while (!model.empty() && (model.back() == '\n' || model.back() == '\r' || model.back() == ' '))
         model.pop_back();
      return model.empty() ? "unknown" : model;
   }

   void AppendLogLine(const std::string& line)
   {
      std::fprintf(stderr, "%s\n", line.c_str());
      std::string dir = AppPaths::AppSupportDir();
      if (!dir.empty())
      {
         std::string logFile = dir + "/log.txt";
         FILE* f = std::fopen(logFile.c_str(), "a");
         if (f != nullptr)
         {
            std::fprintf(f, "%s\n", line.c_str());
            std::fclose(f);
         }
      }
   }

   void RevealLogs()
   {
      const std::string dir = AppPaths::AppSupportDir();
      if (dir.empty())
         return;
      const std::string file = dir + "/log.txt";
      if (FILE* f = std::fopen(file.c_str(), "a"))
         std::fclose(f);
      RevealInFileManager(file);
   }

   bool GpuPreferenceSupported() { return false; }
   int GpuPreference() { return 0; }
   void SetGpuPreference(int) {}
   PenSample PenNowSample(GLFWwindow*) { return {}; }
   float PenPressure(GLFWwindow*) { return -1.0f; }

   void ShowFatalError(const std::string& title, const std::string& message)
   {
      std::fprintf(stderr, "[FATAL] %s: %s\n", title.c_str(), message.c_str());
      AppendLogLine(std::string("[FATAL] ") + title + ": " + message);

      if (!IsHeadlessOrExitAfter())
      {
         ScopedHostEnvironment hostEnv;
         tinyfd_messageBox(title.c_str(), message.c_str(), "ok", "error", 1);
      }
   }

   bool LocalTime(std::time_t time, std::tm* outTm)
   {
      if (outTm == nullptr)
         return false;
      return localtime_r(&time, outTm) != nullptr;
   }

   std::string OpenImageDialog()
   {
      return LinuxDialog::RunOne({ LinuxDialog::Kind::Open, "Choose Image", "", "Image files",
                                   { "*.png", "*.jpg", "*.jpeg", "*.gif", "*.bmp", "*.tif", "*.tiff",
                                     "*.tga", "*.webp", "*.hdr", "*.pic", "*.ppm", "*.pgm" } });
   }

   std::string OpenHdrDialog()
   {
      return LinuxDialog::RunOne({ LinuxDialog::Kind::Open, "Choose HDR Environment", "", "HDR images (*.hdr, *.exr)", { "*.hdr", "*.exr" } });
   }

   std::string OpenIesDialog()
   {
      return LinuxDialog::RunOne({ LinuxDialog::Kind::Open, "Choose IES profile", "", "IES profiles (*.ies)", { "*.ies" } });
   }

   std::string OpenModelDialog()
   {
      return LinuxDialog::RunOne({ LinuxDialog::Kind::Open, "Choose Model", "", "3D models (*.obj, *.ply, *.stl, *.step)", { "*.obj", "*.ply", "*.stl", "*.stp", "*.step", "*.STP", "*.STEP" } });
   }

   std::string OpenPatchDialog()
   {
      return LinuxDialog::RunOne({ LinuxDialog::Kind::Open, "Open Patch", "", "Infinite patches (*.inf, *.infinite)", { "*.inf", "*.infinite" } });
   }

   void HoldHostEnvironment(bool hold)
   {
      static std::unique_ptr<ScopedHostEnvironment> sHeld;
      if (hold && !sHeld)
         sHeld = std::make_unique<ScopedHostEnvironment>();
      else if (!hold)
         sHeld.reset();
   }

   void SetDialogParentWindow(const std::string& handle)
   {
      std::lock_guard<std::mutex> lock(DialogParentMutex());
      DialogParentHandle() = handle;
   }

   bool SavePatchDialogUnavailable() { return sSavePatchDialogUnavailable.load(); }

   bool LastDialogUnavailable() { return LinuxDialog::Unavailable(); }

   std::string SavePatchDialog(const std::string& suggestedName)
   {
      sSavePatchDialogUnavailable = false;
      if (IsHeadlessOrExitAfter()) return "";
      std::string defaultPath = suggestedName.empty() ? "Untitled.inf" : suggestedName;
      defaultPath = AppendExtensionIfMissing(defaultPath, ".inf");
      // The desktop's picker comes first, attached to Infinite's window: zenity / kdialog get no
      // activation token, so GNOME stacks them just behind the focused window (Infinite) and nobody
      // sees them: 2.1.0 "Save As freezes", 2.2.0 "Save As does not save".
      const std::string res = LinuxDialog::RunOne({ LinuxDialog::Kind::Save, "Save Patch", defaultPath, "Infinite patch (*.inf)", { "*.inf" } });
      if (res.empty())
      {
         sSavePatchDialogUnavailable = LinuxDialog::Unavailable();
         return "";
      }
      return AppendExtensionIfMissing(res, ".inf");
   }

   std::string OpenDeviceDialog()
   {
      return LinuxDialog::RunOne({ LinuxDialog::Kind::Open, "Open Device", "", "Field device (*.field, *.infdev)", { "*.field", "*.infdev" } });
   }

   std::string OpenExtensionPackDialog()
   {
      return LinuxDialog::RunOne({ LinuxDialog::Kind::Open, "Install Extension Pack", "", "Extension pack (*.infpack, *.zip)", { "*.infpack", "*.zip" } });
   }

   std::string OpenShowSetDialog()
   {
      return LinuxDialog::RunOne({ LinuxDialog::Kind::Open, "Open Show Set", "", "Show set (*.infshow)", { "*.infshow" } });
   }

   std::string SaveShowSetDialog(const std::string& suggestedName)
   {
      std::string defaultPath = suggestedName.empty() ? "Untitled.infshow" : suggestedName;
      defaultPath = AppendExtensionIfMissing(defaultPath, ".infshow");
      const std::string res = LinuxDialog::RunOne({ LinuxDialog::Kind::Save, "Save Show Set", defaultPath, "Show set (*.infshow)", { "*.infshow" } });
      return res.empty() ? res : AppendExtensionIfMissing(res, ".infshow");
   }

   std::string SaveWavDialog(const std::string& suggestedName)
   {
      const std::string defaultPath = AppendExtensionIfMissing(suggestedName.empty() ? "sample.wav" : suggestedName, ".wav");
      const std::string res = LinuxDialog::RunOne({ LinuxDialog::Kind::Save, "Export wav", defaultPath, "Wave file (*.wav)", { "*.wav" } });
      return res.empty() ? res : AppendExtensionIfMissing(res, ".wav");
   }

   std::string SaveLayeredDialog(const std::string& suggestedName, const std::string& ext)
   {
      const bool ora = ext == "ora";
      const std::string dotExt = "." + ext;
      const std::string defaultPath = AppendExtensionIfMissing(suggestedName, dotExt.c_str());
      const std::string res = LinuxDialog::RunOne({ LinuxDialog::Kind::Save, ora ? "Export ORA" : "Export PSD", defaultPath,
                                                    ora ? "OpenRaster (*.ora)" : "Photoshop (*.psd)", { ora ? "*.ora" : "*.psd" } });
      return res.empty() ? res : AppendExtensionIfMissing(res, dotExt.c_str());
   }

   // The colour picker's eyedropper: the desktop's own picker through the Screenshot portal, on a worker because the
   // call blocks until the person picks. The job is shared with the worker so a quit mid-pick never waits on it.
   namespace
   {
      struct ScreenPickJob
      {
         std::atomic<bool> done { false };
         std::atomic<bool> cancel { false };
         Portal::Outcome outcome = Portal::Outcome::Unavailable; // written by the worker before `done`
         float rgb[3] = { 0.0f, 0.0f, 0.0f };                   // written by the worker before `done`
         std::string why;                                        // written by the worker before `done`
      };
      std::shared_ptr<ScreenPickJob> gScreenPickJob; // main thread only
   }

   bool ScreenPickBegin()
   {
      if (gScreenPickJob)
         return true;
      if (IsHeadlessOrExitAfter())
         return false;
      std::string parent;
      {
         std::lock_guard<std::mutex> lock(DialogParentMutex());
         parent = DialogParentHandle();
      }
      auto job = std::make_shared<ScreenPickJob>();
      gScreenPickJob = job;
      std::thread([job, parent]() {
         job->outcome = Portal::PickColor(parent, job->cancel, job->rgb, job->why);
         job->done.store(true);
      }).detach();
      return true;
   }

   ScreenPick ScreenPickPoll(float rgb[3])
   {
      if (!gScreenPickJob)
         return ScreenPick::Idle;
      if (!gScreenPickJob->done.load())
         return ScreenPick::Picking;
      const std::shared_ptr<ScreenPickJob> job = std::move(gScreenPickJob);
      gScreenPickJob.reset();
      switch (job->outcome)
      {
         case Portal::Outcome::Chosen:
            std::copy(job->rgb, job->rgb + 3, rgb);
            return ScreenPick::Picked;
         case Portal::Outcome::Cancelled:
            return ScreenPick::Cancelled;
         default:
            AppendLogLine("[INFO] Eyedropper: no screen colour portal (" + job->why + "), picking inside the window.");
            return ScreenPick::Unavailable;
      }
   }

   void ScreenPickCancel()
   {
      if (!gScreenPickJob)
         return;
      gScreenPickJob->cancel.store(true);
      gScreenPickJob.reset(); // the worker holds its own reference and closes the desktop's picker
   }

   std::string SaveRenderDialog(const std::string& suggestedName, bool video)
   {
      const std::string path = LinuxDialog::RunOne({ LinuxDialog::Kind::Save, video ? "Render Animation" : "Render Image", suggestedName,
                                                     video ? "Video (*.mp4, *.mov)" : "Image (*.png, *.jpg)",
                                                     video ? std::vector<std::string> { "*.mp4", "*.mov" } : std::vector<std::string> { "*.png", "*.jpg" } });
      if (path.empty())
         return path;
      const size_t dot = path.rfind('.');
      const std::string ext = dot == std::string::npos ? std::string() : path.substr(dot);
      const bool known = video ? (ext == ".mp4" || ext == ".mov") : (ext == ".png" || ext == ".jpg" || ext == ".jpeg");
      return known ? path : path + (video ? ".mp4" : ".png");
   }

   std::string SaveDeviceDialog(const std::string& suggestedName)
   {
      std::string defaultPath = suggestedName.empty() ? "Untitled.field" : suggestedName;
      defaultPath = AppendExtensionIfMissing(defaultPath, ".field");
      const std::string res = LinuxDialog::RunOne({ LinuxDialog::Kind::Save, "Save Device", defaultPath, "Field device (*.field)", { "*.field" } });
      return res.empty() ? res : AppendExtensionIfMissing(res, ".field");
   }

   std::string OpenFolderDialog(const char* title, const std::string& initialDir)
   {
      return LinuxDialog::RunOne({ LinuxDialog::Kind::Folder, title ? title : "Select Folder", initialDir, "", {} });
   }

   void OpenExternalUrl(const std::string& url)
   {
      if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0)
         return;

      ScopedHostEnvironment hostEnv;

      pid_t pid;
      char* argv[] = {
         const_cast<char*>("xdg-open"),
         const_cast<char*>(url.c_str()),
         nullptr
      };
      if (posix_spawnp(&pid, "xdg-open", nullptr, nullptr, argv, environ) == 0)
      {
         int status = 0;
         waitpid(pid, &status, WNOHANG);
      }
   }

   std::string UriEncodePath(const std::string& path)
   {
      static const char* hex = "0123456789ABCDEF";
      std::string out;
      out.reserve(path.size());
      for (unsigned char c : path)
      {
         if (isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~')
            out += (char)c;
         else
         {
            out += '%';
            out += hex[(c >> 4) & 0xF];
            out += hex[c & 0xF];
         }
      }
      return out;
   }

   namespace
   {
      // Everything a clipboard tool prints, or empty when it is missing or fails.
      std::vector<unsigned char> ReadClipboardTool(const char* wayland, const char* x11)
      {
         ScopedHostEnvironment hostEnv;
         const bool onWayland = std::getenv("WAYLAND_DISPLAY") != nullptr && CheckExecutableOnPath("wl-paste");
         const char* cmd = onWayland ? wayland : (CheckExecutableOnPath("xclip") ? x11 : nullptr);
         std::vector<unsigned char> out;
         if (cmd == nullptr)
            return out;
         if (FILE* f = popen(cmd, "r"))
         {
            unsigned char buf[65536];
            size_t n;
            while ((n = fread(buf, 1, sizeof buf, f)) > 0)
               out.insert(out.end(), buf, buf + n);
            if (pclose(f) != 0)
               out.clear();
         }
         return out;
      }
   }

   std::vector<std::string> ClipboardFiles()
   {
      std::vector<std::string> out;
      const std::vector<unsigned char> raw = ReadClipboardTool("wl-paste --no-newline --type text/uri-list 2>/dev/null",
                                                               "xclip -selection clipboard -t text/uri-list -o 2>/dev/null");
      std::string line;
      auto take = [&]() {
         while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
         if (line.rfind("file://", 0) == 0)
         {
            std::string path;
            for (size_t i = 7; i < line.size(); i++)
            {
               if (line[i] == '%' && i + 2 < line.size() && std::isxdigit((unsigned char)line[i + 1]) && std::isxdigit((unsigned char)line[i + 2]))
               {
                  path += (char)std::stoi(line.substr(i + 1, 2), nullptr, 16);
                  i += 2;
               }
               else
                  path += line[i];
            }
            if (!path.empty() && path[0] == '/')
               out.push_back(path);
         }
         line.clear();
      };
      for (unsigned char c : raw)
         if (c == '\n')
            take();
         else
            line += (char)c;
      take();
      return out;
   }

   bool ClipboardImage(std::vector<unsigned char>& outPng, std::vector<unsigned char>& outRgba, int& outW, int& outH)
   {
      outRgba.clear(), outW = outH = 0;
      outPng = ReadClipboardTool("wl-paste --type image/png 2>/dev/null", "xclip -selection clipboard -t image/png -o 2>/dev/null");
      static const unsigned char kSig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
      if (outPng.size() < 8 || !std::equal(kSig, kSig + 8, outPng.begin()))
         outPng.clear();
      return !outPng.empty();
   }

   // wl-paste and xclip have no change counter; the 2D View compares the picture's bytes instead.
   uint64_t ClipboardChangeCount() { return 0; }

   bool SetClipboardImage(const std::vector<unsigned char>& png, const std::vector<unsigned char>& rgba, int w, int h)
   {
      (void)rgba, (void)w, (void)h;
      if (png.empty())
         return false;
      ScopedHostEnvironment hostEnv;
      const bool onWayland = std::getenv("WAYLAND_DISPLAY") != nullptr && CheckExecutableOnPath("wl-copy");
      const char* cmd = onWayland ? "wl-copy --type image/png 2>/dev/null"
                                  : (CheckExecutableOnPath("xclip") ? "xclip -selection clipboard -t image/png -i 2>/dev/null" : nullptr);
      if (cmd == nullptr)
         return false;
      FILE* f = popen(cmd, "w");
      if (f == nullptr)
         return false;
      const bool wrote = fwrite(png.data(), 1, png.size(), f) == png.size();
      return pclose(f) == 0 && wrote;
   }

   void RevealInFileManager(const std::string& path)
   {
      if (path.empty())
         return;
      struct stat st;
      if (stat(path.c_str(), &st) != 0)
         return;

      ScopedHostEnvironment hostEnv;

      const std::string uri = "file://" + UriEncodePath(path);

      // org.freedesktop.FileManager1.ShowItems is the D-Bus method GNOME
      // Files, Nautilus, Dolphin and most other Linux file managers
      // implement to select a file in its folder - the equivalent of
      // macOS's activateFileViewerSelectingURLs and Windows's
      // "explorer /select,". Spawn gdbus (ships with GLib, present on any
      // GNOME/KDE desktop) rather than linking libdbus directly.
      bool revealed = false;
      if (CheckExecutableOnPath("gdbus"))
      {
         const std::string uriArray = "['" + uri + "']";
         pid_t pid;
         char* argv[] = {
            const_cast<char*>("gdbus"),
            const_cast<char*>("call"),
            const_cast<char*>("--session"),
            const_cast<char*>("--dest"),
            const_cast<char*>("org.freedesktop.FileManager1"),
            const_cast<char*>("--object-path"),
            const_cast<char*>("/org/freedesktop/FileManager1"),
            const_cast<char*>("--method"),
            const_cast<char*>("org.freedesktop.FileManager1.ShowItems"),
            const_cast<char*>(uriArray.c_str()),
            const_cast<char*>(""),
            nullptr
         };
         if (posix_spawnp(&pid, "gdbus", nullptr, nullptr, argv, environ) == 0)
         {
            int status = 0;
            revealed = (waitpid(pid, &status, 0) == pid) && WIFEXITED(status) && WEXITSTATUS(status) == 0;
         }
      }

      if (revealed)
         return;

      // Fall back to opening the containing folder with xdg-open, the same
      // helper OpenExternalUrl uses - no selection, but the file is at
      // least visible rather than never opened at all. Never hand the file
      // itself to xdg-open here: a reveal must not open or execute it.
      const std::string parent = AppPaths::FsPath(path).parent_path().u8string();
      const std::string parentDir = parent.empty() ? "." : parent;
      pid_t pid;
      char* argv[] = {
         const_cast<char*>("xdg-open"),
         const_cast<char*>(parentDir.c_str()),
         nullptr
      };
      if (posix_spawnp(&pid, "xdg-open", nullptr, nullptr, argv, environ) == 0)
      {
         int status = 0;
         waitpid(pid, &status, WNOHANG);
      }
   }

   void OpenMediaInDefaultApp(const std::string& path)
   {
      if (!IsPlayableMediaPath(path))
         return;
      struct stat st;
      if (stat(path.c_str(), &st) != 0)
         return;
      ScopedHostEnvironment hostEnv;
      pid_t pid;
      char* argv[] = { const_cast<char*>("xdg-open"), const_cast<char*>(path.c_str()), nullptr };
      if (posix_spawnp(&pid, "xdg-open", nullptr, nullptr, argv, environ) == 0)
      {
         int status = 0;
         waitpid(pid, &status, WNOHANG);
      }
   }

   // ---- patch opener --------------------------------------------------------
   // The AppImage carries infinite.desktop + the MIME type inside itself, but nothing installs them, so out of the
   // box double-click opens nothing (or a copy an AppImage integrator registered earlier).

   static const char* kPatchMime = "application/x-infinite-patch";
   static const char* kOpenerDesktop = "infinite-patch.desktop";

   static std::string DataHome()
   {
      const char* x = std::getenv("XDG_DATA_HOME");
      return (x != nullptr && x[0] == '/') ? std::string(x) : AppPaths::HomeDir() + "/.local/share";
   }

   static bool RunHostTool(std::vector<std::string> args, std::string* out = nullptr)
   {
      ScopedHostEnvironment hostEnv;
      int pipeFd[2] = { -1, -1 };
      if (out != nullptr && pipe(pipeFd) != 0)
         return false;
      posix_spawn_file_actions_t actions;
      posix_spawn_file_actions_init(&actions);
      if (out != nullptr)
      {
         posix_spawn_file_actions_adddup2(&actions, pipeFd[1], STDOUT_FILENO);
         posix_spawn_file_actions_addclose(&actions, pipeFd[0]);
      }
      std::vector<char*> argv;
      for (std::string& a : args)
         argv.push_back(const_cast<char*>(a.c_str()));
      argv.push_back(nullptr);
      pid_t pid;
      const bool spawned = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ) == 0;
      posix_spawn_file_actions_destroy(&actions);
      if (out != nullptr)
      {
         close(pipeFd[1]);
         char buf[512];
         ssize_t n;
         while (spawned && (n = read(pipeFd[0], buf, sizeof(buf))) > 0)
            out->append(buf, (size_t)n);
         close(pipeFd[0]);
      }
      int status = 0;
      return spawned && waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
   }

   // First Exec= token of a desktop entry, quotes and the %-codes dropped.
   static std::string DesktopExec(const std::string& desktopId)
   {
      std::vector<std::string> dirs { DataHome() };
      const char* sys = std::getenv("XDG_DATA_DIRS");
      std::string rest = (sys != nullptr && sys[0] != '\0') ? sys : "/usr/local/share:/usr/share";
      for (size_t start = 0; start <= rest.size();)
      {
         const size_t colon = rest.find(':', start);
         dirs.push_back(rest.substr(start, colon == std::string::npos ? std::string::npos : colon - start));
         if (colon == std::string::npos)
            break;
         start = colon + 1;
      }
      for (const std::string& dir : dirs)
      {
         std::ifstream f(dir + "/applications/" + desktopId);
         std::string line;
         while (f.good() && std::getline(f, line))
         {
            if (line.rfind("Exec=", 0) != 0)
               continue;
            // Two escape levels, undone in order: the file format's (\\ is one backslash), then Exec's quoting.
            std::string v, token;
            for (size_t i = 5; i < line.size(); ++i)
               v += (line[i] == '\\' && i + 1 < line.size() && line[i + 1] == '\\') ? line[i++] : line[i];
            bool quoted = false;
            for (size_t i = 0; i < v.size(); ++i)
            {
               const char c = v[i];
               if (c == '"') { quoted = !quoted; continue; }
               if (c == '\\' && i + 1 < v.size()) { token += v[++i]; continue; }
               if (c == ' ' && !quoted) { if (!token.empty()) break; continue; }
               token += c;
            }
            return token;
         }
      }
      return {};
   }

   bool QueryPatchOpener(PatchOpener& out)
   {
      out = PatchOpener();
      const char* appImage = std::getenv("APPIMAGE");
      out.self = (appImage != nullptr && appImage[0] == '/') ? std::string(appImage) : ExecutablePath();
      if (out.self.empty())
         return false;
      // The AppImage's own mount point vanishes when it exits; only $APPIMAGE (the file itself) is a stable path.
      out.selfTemporary = out.self.rfind("/tmp/.mount_", 0) == 0;
      std::string id;
      if (!RunHostTool({ "xdg-mime", "query", "default", kPatchMime }, &id))
         return false;
      while (!id.empty() && (id.back() == '\n' || id.back() == ' '))
         id.pop_back();
      if (id.empty())
         return true;   // nothing registered
      out.opener = DesktopExec(id);
      if (out.opener.empty())
         out.opener = id;
      const std::string name = AppPaths::FsPath(out.opener).filename().u8string();
      std::string lower = name + " " + id;
      std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return (char)std::tolower(c); });
      out.isSelf = out.opener == out.self;
      out.otherApp = lower.find("infinite") == std::string::npos;
      // AppImages are named Infinite-0.5.0-x86_64.AppImage; nothing else carries a version to read.
      for (size_t i = name.find('-'); i != std::string::npos; i = name.find('-', i + 1))
         if (i + 1 < name.size() && std::isdigit((unsigned char)name[i + 1]))
         {
            const size_t end = name.find_first_not_of("0123456789.", i + 1);
            out.version = name.substr(i + 1, end == std::string::npos ? std::string::npos : end - (i + 1));
            break;
         }
      return true;
   }

   bool MakeThisCopyPatchOpener(const PatchOpener& current, std::string& outError)
   {
      outError.clear();
      if (current.self.empty() || current.selfTemporary)
      {
         outError = "This copy has no stable path. Run the .AppImage file itself.";
         return false;
      }
      const std::string data = DataHome();
      std::error_code ec;
      std::filesystem::create_directories(data + "/mime/packages", ec);
      std::filesystem::create_directories(data + "/applications", ec);
      std::ofstream(data + "/mime/packages/infinite.xml")
         << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<mime-info xmlns=\"http://www.freedesktop.org/standards/shared-mime-info\">\n"
            "  <mime-type type=\"" << kPatchMime << "\">\n"
            "    <comment>Infinite patch</comment>\n"
            "    <glob pattern=\"*.infinite\"/>\n"
            "    <glob pattern=\"*.inf\"/>\n"
            "  </mime-type>\n"
            "</mime-info>\n";
      // Exec quoting: inside "...", escape " ` $ \ with a backslash, and the file format doubles every backslash.
      std::string exec;
      for (char c : current.self)
      {
         if (c == '"' || c == '`' || c == '$' || c == '\\')
            exec += "\\\\";
         exec += c;
      }
      {
         std::ofstream f(data + "/applications/" + kOpenerDesktop);
         f << "[Desktop Entry]\nType=Application\nName=Infinite\nComment=Opens Infinite patches\n"
           << "Exec=\"" << exec << "\" %f\nIcon=infinite\nTerminal=false\nNoDisplay=true\n"
           << "MimeType=" << kPatchMime << ";\n";
         if (!f.good())
         {
            outError = "Could not write " + data + "/applications/" + kOpenerDesktop;
            return false;
         }
      }
      RunHostTool({ "update-mime-database", data + "/mime" });          // optional: absent on minimal systems
      RunHostTool({ "update-desktop-database", data + "/applications" });
      if (!RunHostTool({ "xdg-mime", "default", kOpenerDesktop, kPatchMime }))
      {
         outError = "xdg-mime is missing or refused (install xdg-utils).";
         return false;
      }
      PatchOpener after;
      if (!QueryPatchOpener(after) || !after.isSelf)
      {
         outError = "The desktop still opens patches with " + (after.opener.empty() ? std::string("nothing") : after.opener) + ".";
         return false;
      }
      return true;
   }

   // ---- in-place update -----------------------------------------------------

   static std::string sStagedUpdate;   // <dir>/.Infinite-update.AppImage, set by PrepareSelfUpdate

   static std::string SelfAppImage()
   {
      const char* a = std::getenv("APPIMAGE");
      return (a != nullptr && a[0] == '/') ? std::string(a) : std::string();
   }

   void CancelSelfUpdate(bool) {}   // staging here is one file copy, no tool to stop

   bool LockSelfUpdate()
   {
      static int fd = -1;
      if (fd >= 0)
         return true;
      const std::string dir = AppPaths::AppSupportDir();
      AppPaths::EnsureDir(dir);
      const int f = open((dir + "/update.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0644);
      if (f < 0 || flock(f, LOCK_EX | LOCK_NB) != 0)
      {
         if (f >= 0)
            close(f);
         return false;
      }
      fd = f;
      return true;
   }

   bool CanApplyUpdateOnQuit() { return true; }   // one rename; a running AppImage keeps its own file

   bool CanSelfUpdate(std::string& whyNot)
   {
      whyNot.clear();
      const std::string self = SelfAppImage();
      if (self.empty())
         whyNot = "Only the AppImage updates itself.";
      else if (access(AppPaths::FsPath(self).parent_path().u8string().c_str(), W_OK) != 0 || access(self.c_str(), W_OK) != 0)
         whyNot = "This account can't write to the folder Infinite is in.";
      return whyNot.empty();
   }

   bool PrepareSelfUpdate(const std::string& payload, const std::string& version, std::string& outError)
   {
      (void)version;   // an AppImage carries no readable version; the caller has already matched the release's SHA-256
      outError.clear();
      sStagedUpdate.clear();
      if (!CanSelfUpdate(outError))
         return false;
      // ELF with the AppImage type-2 magic ("AI\2" at offset 8): refuses an HTML error page or a truncated file.
      unsigned char head[11] = {};
      {
         std::ifstream f(payload, std::ios::binary);
         f.read(reinterpret_cast<char*>(head), sizeof(head));
         if (!f || std::memcmp(head, "\x7f" "ELF", 4) != 0 || std::memcmp(head + 8, "AI\x02", 3) != 0)
         {
            outError = "The download is not an AppImage.";
            return false;
         }
      }
      const std::string self = SelfAppImage();
      const std::string staged = (AppPaths::FsPath(self).parent_path() / ".Infinite-update.AppImage").u8string();
      std::error_code ec;
      std::filesystem::remove(staged, ec);
      // Copied (not moved) so it lands on this copy's own filesystem and the final swap is one rename.
      if (!std::filesystem::copy_file(payload, staged, ec) || chmod(staged.c_str(), 0755) != 0)
      {
         std::filesystem::remove(staged, ec);
         outError = "Could not copy the new version next to this one.";
         return false;
      }
      sStagedUpdate = staged;
      return true;
   }

   bool LaunchSelfUpdateHelper(bool relaunch, std::string& outError)
   {
      outError.clear();
      if (sStagedUpdate.empty())
      {
         outError = "No update is ready.";
         return false;
      }
      // Waits for this process, then one rename: the running AppImage's inode stays alive until it exits, and a
      // failed rename leaves this copy untouched. Detached (own session) so it outlives us.
      std::vector<std::string> args { "/bin/sh", "-c",
         "pid=$1; self=$2; staged=$3; relaunch=$4\n"
         "while kill -0 \"$pid\" 2>/dev/null; do sleep 0.2; done\n"
         "mv -f \"$staged\" \"$self\" || exit 1\n"
         "[ \"$relaunch\" = 1 ] && \"$self\" >/dev/null 2>&1 &\n"
         "exit 0\n",
         "infinite-update", std::to_string((int)getpid()), SelfAppImage(), sStagedUpdate, relaunch ? "1" : "0" };
      std::vector<char*> argv;
      for (std::string& a : args)
         argv.push_back(const_cast<char*>(a.c_str()));
      argv.push_back(nullptr);
      ScopedHostEnvironment hostEnv;   // the new copy must not inherit this AppImage's mount paths
      posix_spawnattr_t attr;
      posix_spawnattr_init(&attr);
      posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID);
      pid_t pid;
      const bool spawned = posix_spawn(&pid, argv[0], nullptr, &attr, argv.data(), environ) == 0;
      posix_spawnattr_destroy(&attr);
      if (!spawned)
      {
         outError = "Could not start the update helper.";
         return false;
      }
      return true;
   }

   // libcurl C API subset needed for HttpGet
   typedef void CURL;
   typedef int CURLcode;
   typedef int CURLoption;
   typedef int CURLINFO;

   constexpr CURLcode CURLE_OK = 0;
   constexpr CURLoption CURLOPT_URL = 10002;
   constexpr CURLoption CURLOPT_USERAGENT = 10018;
   constexpr CURLoption CURLOPT_WRITEFUNCTION = 20011;
   constexpr CURLoption CURLOPT_WRITEDATA = 10001;
   constexpr CURLoption CURLOPT_TIMEOUT = 13;
   constexpr CURLoption CURLOPT_FOLLOWLOCATION = 52;
   constexpr CURLoption CURLOPT_FAILONERROR = 45;
   constexpr CURLoption CURLOPT_NOSIGNAL = 99;
   constexpr CURLoption CURLOPT_POST = 47;
   constexpr CURLoption CURLOPT_POSTFIELDS = 10015;
   constexpr CURLoption CURLOPT_POSTFIELDSIZE = 60;
   constexpr CURLoption CURLOPT_HTTPHEADER = 10023;
   constexpr CURLINFO CURLINFO_RESPONSE_CODE = 0x200000 + 2;

   struct CurlApi
   {
      void* handle = nullptr;
      CURL* (*easy_init)(void) = nullptr;
      CURLcode (*easy_setopt)(CURL*, CURLoption, ...) = nullptr;
      CURLcode (*easy_perform)(CURL*) = nullptr;
      void (*easy_cleanup)(CURL*) = nullptr;
      CURLcode (*easy_getinfo)(CURL*, CURLINFO, ...) = nullptr;
      const char* (*easy_strerror)(CURLcode) = nullptr;
      struct curl_slist* (*slist_append)(struct curl_slist*, const char*) = nullptr;
      void (*slist_free_all)(struct curl_slist*) = nullptr;

      bool Load()
      {
         if (handle) return true;
         const char* const libs[] = { "libcurl.so.4", "libcurl.so.3", "libcurl.so" };
         for (const char* lib : libs)
         {
            handle = dlopen(lib, RTLD_LAZY | RTLD_LOCAL);
            if (handle) break;
         }
         if (!handle) return false;

         easy_init = (CURL* (*)(void))dlsym(handle, "curl_easy_init");
         easy_setopt = (CURLcode (*)(CURL*, CURLoption, ...))dlsym(handle, "curl_easy_setopt");
         easy_perform = (CURLcode (*)(CURL*))dlsym(handle, "curl_easy_perform");
         easy_cleanup = (void (*)(CURL*))dlsym(handle, "curl_easy_cleanup");
         easy_getinfo = (CURLcode (*)(CURL*, CURLINFO, ...))dlsym(handle, "curl_easy_getinfo");
         easy_strerror = (const char* (*)(CURLcode))dlsym(handle, "curl_easy_strerror");
         slist_append = (struct curl_slist* (*)(struct curl_slist*, const char*))dlsym(handle, "curl_slist_append");
         slist_free_all = (void (*)(struct curl_slist*))dlsym(handle, "curl_slist_free_all");

         if (!easy_init || !easy_setopt || !easy_perform || !easy_cleanup || !easy_getinfo)
         {
            dlclose(handle);
            handle = nullptr;
            return false;
         }
         return true;
      }
   };

   static size_t CurlWriteCallback(char* ptr, size_t size, size_t nmemb, void* userdata)
   {
      auto* body = static_cast<std::string*>(userdata);
      constexpr size_t kMaxBodyBytes = 1 * 1024 * 1024;
      size_t total = size * nmemb;
      if (body->size() + total > kMaxBodyBytes)
      {
         size_t canTake = (body->size() < kMaxBodyBytes) ? (kMaxBodyBytes - body->size()) : 0;
         body->append(ptr, canTake);
         return 0; // abort transfer by returning different size
      }
      body->append(ptr, total);
      return total;
   }

   bool HttpGet(const std::string& url, const std::string& userAgent,
                std::string& outBody, std::string& outError,
                int timeoutSeconds)
   {
      outBody.clear();
      outError.clear();

      if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0)
      {
         outError = "url must be http(s)";
         return false;
      }

      static CurlApi curl;
      if (!curl.Load())
      {
         outError = "libcurl could not be loaded via dlopen";
         return false;
      }

      CURL* ch = curl.easy_init();
      if (!ch)
      {
         outError = "curl_easy_init failed";
         return false;
      }

      curl.easy_setopt(ch, CURLOPT_URL, url.c_str());
      curl.easy_setopt(ch, CURLOPT_USERAGENT, userAgent.c_str());
      curl.easy_setopt(ch, CURLOPT_WRITEFUNCTION, CurlWriteCallback);
      curl.easy_setopt(ch, CURLOPT_WRITEDATA, &outBody);
      curl.easy_setopt(ch, CURLOPT_TIMEOUT, (long)timeoutSeconds);
      curl.easy_setopt(ch, CURLOPT_FOLLOWLOCATION, 1L);
      curl.easy_setopt(ch, CURLOPT_NOSIGNAL, 1L);

      CURLcode res = curl.easy_perform(ch);

      long statusCode = 0;
      curl.easy_getinfo(ch, CURLINFO_RESPONSE_CODE, &statusCode);
      curl.easy_cleanup(ch);

      if (res != CURLE_OK)
      {
         outBody.clear();
         const char* errStr = curl.easy_strerror ? curl.easy_strerror(res) : nullptr;
         outError = errStr ? errStr : ("curl error " + std::to_string(res));
         return false;
      }

      if (statusCode < 200 || statusCode >= 300)
      {
         outBody.clear();
         outError = "http status " + std::to_string(statusCode);
         return false;
      }

      return true;
   }

   struct CurlDownloadCtx
   {
      FILE* file = nullptr;
      const Platform::HttpProgress* progress = nullptr;
      bool cancelled = false;
   };

   static size_t CurlFileWrite(char* ptr, size_t size, size_t nmemb, void* userdata)
   {
      auto* ctx = static_cast<CurlDownloadCtx*>(userdata);
      return fwrite(ptr, size, nmemb, ctx->file) == nmemb ? size * nmemb : 0;
   }

   static int CurlXferInfo(void* userdata, long long dltotal, long long dlnow, long long, long long)
   {
      auto* ctx = static_cast<CurlDownloadCtx*>(userdata);
      if (ctx->progress && *ctx->progress && !(*ctx->progress)((uint64_t)dlnow, (uint64_t)dltotal))
      {
         ctx->cancelled = true;
         return 1; // non-zero aborts the transfer
      }
      return 0;
   }

   bool HttpDownload(const std::string& url, const std::string& userAgent,
                     const std::string& destPath, const HttpProgress& progress,
                     std::string& outError, int timeoutSeconds)
   {
      outError.clear();
      if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0)
      {
         outError = "url must be http(s)";
         return false;
      }
      static CurlApi curl;
      if (!curl.Load())
      {
         outError = "libcurl could not be loaded via dlopen";
         return false;
      }
      CURL* ch = curl.easy_init();
      if (!ch)
      {
         outError = "curl_easy_init failed";
         return false;
      }
      CurlDownloadCtx ctx;
      ctx.file = fopen(destPath.c_str(), "wb");
      ctx.progress = &progress;
      if (!ctx.file)
      {
         curl.easy_cleanup(ch);
         outError = "cannot write the download";
         return false;
      }
      constexpr CURLoption kNoProgress = 43;
      constexpr CURLoption kXferInfoFn = 20219;
      constexpr CURLoption kXferInfoData = 10057;
      curl.easy_setopt(ch, CURLOPT_URL, url.c_str());
      curl.easy_setopt(ch, CURLOPT_USERAGENT, userAgent.c_str());
      curl.easy_setopt(ch, CURLOPT_WRITEFUNCTION, CurlFileWrite);
      curl.easy_setopt(ch, CURLOPT_WRITEDATA, &ctx);
      curl.easy_setopt(ch, kNoProgress, 0L);
      curl.easy_setopt(ch, kXferInfoFn, CurlXferInfo);
      curl.easy_setopt(ch, kXferInfoData, &ctx);
      curl.easy_setopt(ch, CURLOPT_TIMEOUT, (long)timeoutSeconds);
      curl.easy_setopt(ch, CURLOPT_FOLLOWLOCATION, 1L);
      curl.easy_setopt(ch, CURLOPT_FAILONERROR, 1L);
      curl.easy_setopt(ch, CURLOPT_NOSIGNAL, 1L);
      CURLcode res = curl.easy_perform(ch);
      long statusCode = 0;
      curl.easy_getinfo(ch, CURLINFO_RESPONSE_CODE, &statusCode);
      curl.easy_cleanup(ch);
      const bool closed = fclose(ctx.file) == 0;
      if (res != CURLE_OK || !closed)
      {
         remove(destPath.c_str());
         if (ctx.cancelled)
            outError = "cancelled";
         else
         {
            const char* errStr = curl.easy_strerror ? curl.easy_strerror(res) : nullptr;
            outError = res != CURLE_OK ? (errStr ? errStr : ("curl error " + std::to_string(res)))
                                       : "cannot write the download";
         }
         return false;
      }
      // Same contract as the other platforms: one final report, cancel honoured.
      std::error_code sizeEc;
      const uint64_t finalSize = (uint64_t)std::filesystem::file_size(destPath, sizeEc);
      if (progress && !progress(finalSize, finalSize))
      {
         remove(destPath.c_str());
         outError = "cancelled";
         return false;
      }
      return true;
   }

   void InitDocumentHandlingPreGlfw()
   {
   }

   void InitDocumentHandlingPostGlfw()
   {
   }

   bool ForwardOpenToRunningInstance(const std::string& patchPath)
   {
      const std::string dir = AppPaths::AppSupportDir();
      if (dir.empty())
         return true;
      if (SingleInstance::BecomePrimary(dir))
         return true;
      // Someone else holds the lock. With no path there is nothing to hand over;
      // run as a second instance, as before.
      if (patchPath.empty())
         return true;
      return !SingleInstance::Forward(dir, patchPath);
   }

   bool PollPendingOpenFile(std::string& outPath)
   {
      static auto sLast = std::chrono::steady_clock::time_point();
      const auto now = std::chrono::steady_clock::now();
      if (now - sLast < std::chrono::milliseconds(250))
         return false;
      sLast = now;
      static const std::string sDir = AppPaths::AppSupportDir();
      return !sDir.empty() && SingleInstance::Poll(sDir, outPath);
   }

   std::string ExecutablePath()
   {
      char buf[PATH_MAX];
      ssize_t len = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
      if (len > 0)
      {
         buf[len] = '\0';
         return std::string(buf);
      }
      return "";
   }

   std::string ScannerExecutablePath()
   {
      const std::string exe = ExecutablePath();
      const std::string dir = AppPaths::FsPath(exe).parent_path().u8string();
      return (dir.empty() ? std::string(".") : dir) + "/infinite-vst3-scanner";
   }

   void SuppressAppUIForHeadlessProcess()
   {
   }

   void AllowPluginEngineWindows()
   {
      // Nothing to change: an X11/Wayland client shows windows as soon as GLFW maps them.
   }

   void AttachConsoleForHeadless()
   {
   }

   std::string MattingModelPath()
   {
      const std::string exe = ExecutablePath();
      const std::filesystem::path dir = AppPaths::FsPath(exe).parent_path();
      if (dir.empty())
         return {};
      return (dir / "assets/models/u2netp.onnx").u8string();
   }

   bool SubjectMask(const std::vector<unsigned char>& inputRgba, int width, int height,
                    MattingMode mode, std::vector<unsigned char>& outAlpha,
                    std::string& outError)
   {
      return OrtMatting::SubjectMask(MattingModelPath(), inputRgba, width, height, mode, outAlpha, outError);
   }

   std::string MattingBackend()
   {
      return OrtMatting::MattingBackend();
   }

   const std::vector<std::string>& MattingModeNames()
   {
      return OrtMatting::MattingModeNames();
   }

   namespace
   {
      struct CurlStreamCtx
      {
         CURL* ch = nullptr;
         CurlApi* curl = nullptr;
         const HttpStreamChunk* onChunk = nullptr;
         std::string* errorBody = nullptr;
         int status = 0;
         bool aborted = false;
      };

      size_t CurlStreamWrite(char* ptr, size_t size, size_t nmemb, void* userdata)
      {
         auto* ctx = static_cast<CurlStreamCtx*>(userdata);
         const size_t total = size * nmemb;
         if (ctx->status == 0 && ctx->curl && ctx->curl->easy_getinfo)
         {
            long code = 0;
            ctx->curl->easy_getinfo(ctx->ch, CURLINFO_RESPONSE_CODE, &code);
            ctx->status = (int)code;
         }
         if (ctx->status >= 200 && ctx->status < 300)
         {
            if (ctx->onChunk && *ctx->onChunk)
            {
               if (!(*ctx->onChunk)(std::string(ptr, total)))
               {
                  ctx->aborted = true;
                  return 0;
               }
            }
         }
         else if (ctx->errorBody && ctx->errorBody->size() < 65536)
         {
            const size_t take = std::min(total, 65536 - ctx->errorBody->size());
            ctx->errorBody->append(ptr, take);
         }
         return total;
      }

      std::string SecretFallbackPath(const std::string& account)
      {
         const char* home = getenv("HOME");
         std::string dir = (home && *home) ? (std::string(home) + "/.config/infinite/secrets") : "/tmp/infinite-secrets";
         std::string safe = account;
         for (char& c : safe)
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
               c = '_';
         return dir + "/" + safe;
      }
   }

   bool HttpPostStream(const std::string& url, const std::string& jsonBody,
                       const std::string& bearerToken, const HttpStreamChunk& onChunk,
                       int& outStatus, std::string& outErrorBody,
                       std::string& outError, int timeoutSeconds)
   {
      outStatus = 0;
      outErrorBody.clear();
      outError.clear();
      if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0)
      {
         outError = "url must be http(s)";
         return false;
      }

      static CurlApi curl;
      if (!curl.Load())
      {
         outError = "libcurl could not be loaded via dlopen";
         return false;
      }
      CURL* ch = curl.easy_init();
      if (!ch)
      {
         outError = "curl_easy_init failed";
         return false;
      }

      struct curl_slist* headers = nullptr;
      if (curl.slist_append)
      {
         headers = curl.slist_append(headers, "Content-Type: application/json");
         headers = curl.slist_append(headers, "Accept: text/event-stream");
         if (!bearerToken.empty())
            headers = curl.slist_append(headers, ("Authorization: Bearer " + bearerToken).c_str());
      }

      CurlStreamCtx ctx;
      ctx.ch = ch;
      ctx.curl = &curl;
      ctx.onChunk = &onChunk;
      ctx.errorBody = &outErrorBody;

      curl.easy_setopt(ch, CURLOPT_URL, url.c_str());
      curl.easy_setopt(ch, CURLOPT_POST, 1L);
      curl.easy_setopt(ch, CURLOPT_POSTFIELDS, jsonBody.c_str());
      curl.easy_setopt(ch, CURLOPT_POSTFIELDSIZE, (long)jsonBody.size());
      if (headers)
         curl.easy_setopt(ch, CURLOPT_HTTPHEADER, headers);
      curl.easy_setopt(ch, CURLOPT_WRITEFUNCTION, CurlStreamWrite);
      curl.easy_setopt(ch, CURLOPT_WRITEDATA, &ctx);
      curl.easy_setopt(ch, CURLOPT_TIMEOUT, (long)timeoutSeconds);
      curl.easy_setopt(ch, CURLOPT_NOSIGNAL, 1L);

      CURLcode res = curl.easy_perform(ch);
      long code = 0;
      curl.easy_getinfo(ch, CURLINFO_RESPONSE_CODE, &code);
      outStatus = (int)code;
      if (headers && curl.slist_free_all)
         curl.slist_free_all(headers);
      curl.easy_cleanup(ch);

      if (ctx.aborted)
      {
         outError = "cancelled";
         return false;
      }
      if (res != CURLE_OK)
      {
         const char* errStr = curl.easy_strerror ? curl.easy_strerror(res) : nullptr;
         outError = errStr ? errStr : ("curl error " + std::to_string(res));
         return false;
      }
      if (outStatus < 200 || outStatus >= 300)
      {
         outError = "http status " + std::to_string(outStatus);
         return false;
      }
      return true;
   }

   bool SecretStore(const std::string& account, const std::string& secret)
   {
      if (account.empty())
         return false;
      const std::string path = SecretFallbackPath(account);
      std::error_code ec;
      std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
      FILE* f = fopen(path.c_str(), "wb");
      if (!f)
         return false;
      fwrite(secret.data(), 1, secret.size(), f);
      fclose(f);
      chmod(path.c_str(), 0600);
      return true;
   }

   bool SecretLoad(const std::string& account, std::string& outSecret)
   {
      outSecret.clear();
      if (account.empty())
         return false;
      const std::string path = SecretFallbackPath(account);
      FILE* f = fopen(path.c_str(), "rb");
      if (!f)
         return false;
      char buf[4096];
      size_t n = 0;
      while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
         outSecret.append(buf, n);
      fclose(f);
      return true;
   }

   bool SecretClear(const std::string& account)
   {
      if (account.empty())
         return false;
      std::error_code ec;
      std::filesystem::remove(SecretFallbackPath(account), ec);
      return true;
   }
}
