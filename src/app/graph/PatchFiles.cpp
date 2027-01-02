// Patch file watching, unsaved-changes guard (moved verbatim from main.cpp).
#include "core/SelfUpdate.h"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <thread>
#include "app/AppShared.h"
#include "app/graph/PendingNames.h"
#include "core/GlContext.h"
#include "core/GestureRecorder.h"
#include "core/MediaCollect.h"
#include "core/Notices.h"
#include "platform/AppPaths.h"
#include "plugin/engine/PluginView.h"

#if defined(__linux__)
// From GLFW's glfw3native.h (X11 Window is an XID, an unsigned long), declared here so this file
// does not pull in Xlib's macros. Built in: CMakeLists.txt sets GLFW_BUILD_X11 on Linux.
extern "C" unsigned long glfwGetX11Window(GLFWwindow* window);
#endif

namespace app
{
   // An output index GraphNode::OutputPinId() can encode without running into the
   // next node's pin block. A patch file is outside input, so links past it are dropped.
   static bool IsValidOutputIndex(int output) { return output >= 0 && output < GraphNode::kStride - GraphNode::kOutputBase; }

   // Resolves a bundled asset shipped next to the app (fonts, icon fonts) from
   // the *executable's own location*, not the process's working directory.
   //
   // This matters because of two different launch contexts that disagree about
   // cwd: a Finder/LaunchServices launch on macOS leaves cwd at
   // Contents/Resources (Cocoa's doing), but the run-infinite-hygiene harness
   // (and any other direct exec, e.g. from a terminal or a debugger) invokes
   // the binary directly with whatever cwd the caller happened to have - it is
   // never Resources there. Resolving relative to argv[0]/getcwd would work by
   // accident in one context and silently fail in the other. Platform::
   // ExecutablePath() (Platform.mm's _NSGetExecutablePath /
   // PlatformWin.cpp's GetModuleFileNameW / PlatformLinux.cpp's /proc/self/exe)
   // is the one source of truth for "where is my own binary" across platforms
   // and doesn't depend on cwd at all.
   //
   // `relPath` is relative to the Resources directory: macOS ships assets at
   // Contents/Resources/<relPath> (MACOSX_PACKAGE_LOCATION "Resources/..." in
   // CMakeLists.txt, the same convention the app icons already use); Windows
   // and Linux have no bundle, so CMake's post-build step copies the same assets
   // to Resources/<relPath> next to the Infinite binary. Returns an empty string
   // if the executable path can't be resolved or the file isn't there, so callers
   // can fall through to their own fallback chain.
   std::string BundledResourcePath(const char* relPath)
   {
      const std::string exe = Platform::ExecutablePath();
      if (exe.empty())
         return {};
      // Platform::ExecutablePath is UTF-8 on every platform; u8path reads it as
      // such (a plain path(std::string) on Windows would use the ANSI code page
      // and miss Resources\ under a non-ASCII user or install folder).
      std::filesystem::path exeDir = std::filesystem::u8path(exe).parent_path();
#if defined(__APPLE__)
      // exe is at Contents/MacOS/Infinite -> Resources is a sibling of MacOS.
      std::filesystem::path resourceDir = exeDir.parent_path() / "Resources";
#else
      // No bundle on Windows/Linux: Resources sits next to Infinite binary.
      std::filesystem::path resourceDir = exeDir / "Resources";
#endif
      std::filesystem::path full = resourceDir / relPath;
      std::error_code ec;
      if (!std::filesystem::exists(full, ec))
         return {};
      return full.u8string(); // UTF-8 back out, same convention as ExecutablePath
   }


   void SetWindowIcon(GLFWwindow* window)
   {
      if (!window) return;
#if defined(_WIN32)
      Platform::SetWindowIconFromResource(window);
#elif !defined(__APPLE__)
      const std::string iconPath = BundledResourcePath("icons/icon_1024.png");
      if (iconPath.empty()) return;

      // The single STB_IMAGE_IMPLEMENTATION in this target (EnvironmentNode.cpp)
      // is compiled with STBI_NO_STDIO, so the path-based stbi_load does not
      // exist to link against - read the file and decode from memory, the same
      // way MediaDecodePortable does.
      //
      // Plain std::ifstream, not the house OpenIfstreamUtf8: this branch is
      // Linux-only (Windows takes SetWindowIconFromResource above, macOS takes
      // neither), and on Linux a path is already UTF-8 bytes so there is
      // nothing to convert. Reaching for the portable helper here would mean
      // including platform/common/PathOpen.h, which pulls WinCommon.h and so
      // <windows.h> into main.cpp - and wingdi.h declares a FUNCTION named
      // Polyline, which hides core/Mesh.h's global `struct Polyline` and breaks
      // every MeshOps declaration that takes one. main.cpp includes no Windows
      // headers at all today; keep it that way.
      std::ifstream iconFile(AppPaths::FsPath(iconPath), std::ios::binary | std::ios::ate);
      if (!iconFile) return;
      const std::streamoff iconSize = iconFile.tellg();
      if (iconSize <= 0) return;
      std::vector<unsigned char> iconBytes((size_t)iconSize);
      iconFile.seekg(0, std::ios::beg);
      if (!iconFile.read(reinterpret_cast<char*>(iconBytes.data()), iconSize)) return;

      int w = 0, h = 0, channels = 0;
      unsigned char* pixels =
         stbi_load_from_memory(iconBytes.data(), (int)iconBytes.size(), &w, &h, &channels, 4);
      if (pixels)
      {
         GLFWimage img;
         img.width = w;
         img.height = h;
         img.pixels = pixels;
         glfwSetWindowIcon(window, 1, &img);
         stbi_image_free(pixels);
      }
#endif
   }
   constexpr const char* kPatchExtension = ".inf";


   namespace
   {
      // Linux runs the patch dialogs (Save, Save with media, Open, and a patch picked for the show
      // set) on a worker thread. The picker blocks until the user answers, and on the main thread
      // that stalled the whole window: GNOME then offers "Force Quit" (Ubuntu 26.04, 2.1.0: "freezes
      // when saving"), and a picker that opened behind the window looked like a hang. macOS and
      // Windows dialogs keep the app's event loop running themselves, so they stay synchronous.
#if defined(__linux__)
      constexpr bool kPatchDialogOnWorker = true;
#else
      constexpr bool kPatchDialogOnWorker = false;
#endif
      enum class PatchDialogKind
      {
         Save, // Save / Save As / Save with media
         Open  // Open, and any other "pick a patch file"
      };

      struct PatchDialogJob
      {
         PatchDialogKind kind = PatchDialogKind::Save;
         std::atomic<bool> done { false };
         std::string path;         // written by the worker before `done`
         bool unavailable = false; // written by the worker before `done`: no dialog could open at all
         std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now(); // main thread only
         bool hinted = false;      // main thread only
         std::function<void(const std::string& path, bool unavailable)> answered; // main thread only
      };
      // Shared with a detached worker: quitting while the picker is open must not wait on it.
      std::shared_ptr<PatchDialogJob> gPatchDialogJob;

      constexpr const char* kSaveDialogNoticeKey = "patch.savedialog";

      // The fallback helpers (zenity / kdialog) can still open behind this window on some desktops.
      // Once the picker has been up a while, or when the user asks for it again, say where it is
      // rather than leave them wondering why nothing happened.
      void HintPatchDialogOpen(PatchDialogJob& job)
      {
         job.hinted = true;
         if (job.kind == PatchDialogKind::Save)
            Notices::Post(Notices::Level::Info, kSaveDialogNoticeKey, "The save window is open",
                          "Choose where to save in it. If you can't see it, it may be behind the Infinite window.");
         else
            Notices::Post(Notices::Level::Info, kSaveDialogNoticeKey, "The open window is open",
                          "Choose a patch in it. If you can't see it, it may be behind the Infinite window.");
      }

      // The picker opens attached to this window (xdg-desktop-portal parent handle). Infinite runs
      // on X11 (XWayland on a Wayland desktop) unless INFINITE_WAYLAND is set; a Wayland window
      // has no handle we can hand over without xdg-foreign, so it gets none.
      void NoteSaveDialogParent()
      {
#if defined(__linux__)
         std::string handle;
         GLFWwindow* window = CurrentGlWindow(); // the main window on the main thread
         if (window && glfwGetPlatform() == GLFW_PLATFORM_X11)
         {
            if (const unsigned long xid = glfwGetX11Window(window))
            {
               char buf[32];
               std::snprintf(buf, sizeof buf, "x11:%lx", xid);
               handle = buf;
            }
         }
         Platform::SetDialogParentWindow(handle);
#endif
      }

      void ReportSaveDialogUnavailable()
      {
         gPatchStatus = std::string(T("Save failed: ")) + "no file dialog could open";
         Notices::Post(Notices::Level::Error, "patch.save", "Couldn't open the save window",
                       "Nothing was saved and your patch is still open. Infinite tried the desktop's file chooser, zenity or "
                       "kdialog, and its own file browser, and none of them could open. The log file says why.");
      }

      void ReportOpenDialogUnavailable()
      {
         gPatchStatus = std::string(T("Open failed: ")) + "no file dialog could open";
         Notices::Post(Notices::Level::Error, "patch.open", "Couldn't open the file window",
                       "Nothing was opened and your patch is unchanged. Infinite tried the desktop's file chooser, zenity or "
                       "kdialog, and its own file browser, and none of them could open. The log file says why.");
      }

      std::string SuggestedPatchName()
      {
         std::string suggested = std::string("Untitled") + kPatchExtension;
         if (!gPatchPath.empty())
         {
            const size_t slash = gPatchPath.find_last_of("/\\");
            suggested = (slash == std::string::npos) ? gPatchPath : gPatchPath.substr(slash + 1);
         }
         return suggested;
      }

      // The dialog does not force an extension, and a patch without one is
      // awkward to find again. Either extension counts as already-suffixed
      // so a .inf patch saved on macOS does not become "name.inf.infinite"
      // when re-saved on Windows.
      std::string WithPatchExtension(std::string path)
      {
         if (!HasExtension(path, std::vector<std::string> { "inf", "infinite" }))
            path += kPatchExtension;
         return path;
      }
   }

   // Startup: every file dialog (not only Save) opens attached to the main window. Call on the main
   // thread with the main window's context current.
   void NoteDialogParentWindow() { NoteSaveDialogParent(); }

   namespace
   {
      // Asks with `ask` (a blocking dialog): on Linux on a worker, so the window stays live while the
      // picker is up, elsewhere right here. `answered` then runs on the main thread (from
      // PollPatchDialog on Linux) with the chosen path, or "" for a cancel; `unavailable` is true when
      // no dialog could open at all. One patch dialog at a time: asking again while one is open
      // says where it is instead of opening a second.
      void RunPatchDialog(PatchDialogKind kind, std::function<std::string(bool& unavailable)> ask,
                          std::function<void(const std::string& path, bool unavailable)> answered)
      {
         if (gPatchDialogJob)
         {
            HintPatchDialogOpen(*gPatchDialogJob);
            return;
         }
         NoteSaveDialogParent();
         if (!kPatchDialogOnWorker)
         {
            bool unavailable = false;
            const std::string path = ask(unavailable);
            answered(path, path.empty() && unavailable);
            return;
         }
         auto job = std::make_shared<PatchDialogJob>();
         job->kind = kind;
         job->answered = std::move(answered);
         gPatchDialogJob = job;
         Platform::HoldHostEnvironment(true);
         std::thread([job, ask = std::move(ask)]() {
            bool unavailable = false;
            job->path = ask(unavailable);
            job->unavailable = job->path.empty() && unavailable;
            job->done.store(true, std::memory_order_release);
         }).detach();
      }

      std::string AskSavePatch(const std::string& suggested, bool& unavailable)
      {
         std::string path = Platform::SavePatchDialog(suggested);
         unavailable = path.empty() && Platform::SavePatchDialogUnavailable();
         return path;
      }

      std::string AskOpenPatch(bool& unavailable)
      {
         std::string path = Platform::OpenPatchDialog();
         unavailable = path.empty() && Platform::LastDialogUnavailable(); // same thread as the dialog
         return path;
      }
   }

   bool SaveDialogPending() { return gPatchDialogJob != nullptr && gPatchDialogJob->kind == PatchDialogKind::Save; }

   bool PatchDialogPending() { return gPatchDialogJob != nullptr; }

   // Once a frame: a patch dialog answered on the worker is acted on here, on the main thread.
   void PollPatchDialog()
   {
      if (!gPatchDialogJob)
         return;
      if (!gPatchDialogJob->done.load(std::memory_order_acquire))
      {
         if (!gPatchDialogJob->hinted && std::chrono::steady_clock::now() - gPatchDialogJob->started > std::chrono::seconds(4))
            HintPatchDialogOpen(*gPatchDialogJob);
         return;
      }
      const std::shared_ptr<PatchDialogJob> job = std::move(gPatchDialogJob);
      gPatchDialogJob.reset();
      Platform::HoldHostEnvironment(false);
      Notices::Dismiss(kSaveDialogNoticeKey);
      if (job->answered)
         job->answered(job->path, job->unavailable);
   }

   void SavePatchInteractive(bool forceDialog)
   {
      if (!gPatchPath.empty() && !forceDialog)
      {
         if (!PatchDialogPending())
            SavePatchTo(gPatchPath);
         return;
      }
      RunPatchDialog(
         PatchDialogKind::Save, [suggested = SuggestedPatchName()](bool& unavailable) { return AskSavePatch(suggested, unavailable); },
         [](const std::string& path, bool unavailable) {
            if (!path.empty())
               SavePatchTo(WithPatchExtension(path));
            else if (unavailable)
               ReportSaveDialogUnavailable();
            // else: cancelled
         });
   }

   void OpenPatchInteractive()
   {
      RunPatchDialog(PatchDialogKind::Open, AskOpenPatch, [](const std::string& path, bool unavailable) {
         if (!path.empty())
            GuardUnsavedChanges([path]() { LoadPatchFrom(path); });
         else if (unavailable)
            ReportOpenDialogUnavailable();
      });
   }

   void ChoosePatchFile(std::function<void(const std::string& path)> chosen)
   {
      RunPatchDialog(PatchDialogKind::Open, AskOpenPatch, [chosen = std::move(chosen)](const std::string& path, bool unavailable) {
         if (!path.empty())
            chosen(path);
         else if (unavailable)
            ReportOpenDialogUnavailable();
      });
   }

   // Save with media: asks where, copies every file the patch reads into "<name> media"
   // next to it, writes the patch with those paths relative, then opens the saved copy
   // so later edits and saves belong to the movable one (the live nodes are repointed in
   // place; nothing is reloaded).
   bool SavePatchWithMediaTo(const std::string& path, std::string& report)
   {
      const size_t slash = path.find_last_of("/\\");
      if (slash == std::string::npos)
      {
         report = "no folder in the path";
         return false;
      }
      const std::string patchDir = path.substr(0, slash);
      Patch::Data data = BuildPatchData();
      const Patch::Data before = data; // the live (absolute) values, to find what Plan rewrote
      const std::vector<MediaCollect::Item> items = MediaCollect::Plan(data, MediaCollect::MediaDirFor(path));
      int copied = 0, duplicates = 0, missing = 0;
      std::string error;
      if (!MediaCollect::CopyAll(items, patchDir, copied, error))
      {
         report = "copying " + error;
         return false;
      }
      for (const MediaCollect::Item& item : items)
      {
         duplicates += item.state == MediaCollect::State::Duplicate ? 1 : 0;
         missing += item.state == MediaCollect::State::Missing ? 1 : 0;
      }
      if (!Patch::Write(path, data, error))
      {
         report = error;
         return false;
      }
      // The patch on disk is now the movable copy. Point the live nodes at the copied files too, in
      // place, so the session keeps its undo history, routing mode and view (re-opening the file
      // would reset all three) and a later plain Save keeps writing the paths relative.
      {
         Patch::Data live = data; // still relative
         MediaCollect::ResolveRelative(live, patchDir);
         for (size_t n = 0; n < data.nodes.size() && n < before.nodes.size() && n < live.nodes.size(); n++)
         {
            std::vector<std::pair<std::string, std::string>> changed;
            for (size_t k = 0; k < live.nodes[n].params.size() && k < before.nodes[n].params.size(); k++)
               if (live.nodes[n].params[k].second != before.nodes[n].params[k].second)
                  changed.push_back(live.nodes[n].params[k]);
            if (changed.empty())
               continue;
            if (GraphNode* gn = FindNodeByIndex(data.nodes[n].index))
            {
               Patch::LoadParams(gn->node.get(), changed);
               ReloadDerivedState(gn->node.get());
            }
         }
      }
      gPatchPath = path;
      gPatchDirty = false;
      NotePatchFileStamp(path);
      Patch::NoteRecent(path);
      report = std::to_string(copied) + (copied == 1 ? " file copied" : " files copied");
      if (duplicates > 0)
         report += ", " + std::to_string(duplicates) + " used twice";
      if (missing > 0)
         report += ", " + std::to_string(missing) + " missing (left as they were)";
      return true;
   }

   void SavePatchWithMediaInteractive()
   {
      RunPatchDialog(
         PatchDialogKind::Save, [suggested = SuggestedPatchName()](bool& unavailable) { return AskSavePatch(suggested, unavailable); },
         [](const std::string& chosen, bool unavailable) {
            if (chosen.empty())
            {
               if (unavailable)
                  ReportSaveDialogUnavailable();
               return; // cancelled
            }
            const std::string path = WithPatchExtension(chosen);
            std::string report;
            if (!SavePatchWithMediaTo(path, report))
            {
               gPatchStatus = std::string(T("Save failed: ")) + report;
               Notices::Post(Notices::Level::Error, "patch.savemedia", "Couldn't save with media",
                             report + ". Your patch is still open and unchanged.");
               return;
            }
            gPatchStatus = "Saved with media: " + report;
            Notices::Post(Notices::Level::Info, "patch.savemedia", "Saved with media", report + ".", "Reveal",
                          [path]() { Platform::RevealInFileManager(path); });
         });
   }
 // banner is up: the file changed while the canvas had unsaved edits

   PatchFileStamp ReadPatchFileStamp(const std::string& path)
   {
      PatchFileStamp st;
      std::error_code ec;
      const std::filesystem::path fp = std::filesystem::u8path(path);
      const auto t = std::filesystem::last_write_time(fp, ec);
      if (ec)
         return st;
      const auto sz = std::filesystem::file_size(fp, ec);
      if (ec)
         return st;
      st.valid = true;
      st.mtime = (long long)t.time_since_epoch().count();
      st.size = (unsigned long long)sz;
      return st;
   }


   void NotePatchFileStamp(const std::string& path)
   {
      gPatchWatchPath = path;
      gPatchStamp = ReadPatchFileStamp(path);
      gPatchChangedOnDisk = false;
   }


   void ClearPatchWatch()
   {
      gPatchWatchPath.clear();
      gPatchStamp = PatchFileStamp();
      gPatchChangedOnDisk = false;
   }



   // A key's ParamRef.paramIndex on this node instance. The per-type join (gParamJoin) was probed on a
   // default-state node, so it is wrong for any node whose body registers a different set of controls
   // in another state; the live registration is the truth. Matches the control by the address of the
   // member it edits (ParamRef.srcAddr against the address VisitParams hands out for the key), falling
   // back to the join when the control is not drawn right now (a hidden control keeps a stable
   // ordinal, see FixedParamOrdinal).
   namespace
   {
      class KeyAddrFinder : public ParamVisitor
      {
      public:
         explicit KeyAddrFinder(const std::string& k) : key(k) {}
         const void* addr = nullptr;
         void Float(const char* n, float& v) override { if (key == n) addr = &v; }
         void Int(const char* n, int& v) override { if (key == n) addr = &v; }
         void Bool(const char* n, bool& v) override { if (key == n) addr = &v; }
         void Text(const char*, std::string&) override {}
         void Color(const char*, float*) override {}
      private:
         std::string key;
      };

      class AddrKeyFinder : public ParamVisitor
      {
      public:
         explicit AddrKeyFinder(const void* a) : target(a) {}
         std::string key;
         void Float(const char* n, float& v) override { if (&v == target) key = n; }
         void Int(const char* n, int& v) override { if (&v == target) key = n; }
         void Bool(const char* n, bool& v) override { if (&v == target) key = n; }
         void Text(const char* n, std::string& v) override { if (&v == target) key = n; }
         void Color(const char* n, float rgb[3]) override { if (rgb == target) key = n; }
      private:
         const void* target;
      };

      struct DefaultParamMap
      {
         std::unordered_map<std::string, float> floats;
         std::unordered_map<std::string, int> ints;
         std::unordered_map<std::string, bool> bools;
         std::unordered_map<std::string, std::string> texts;
         std::unordered_map<std::string, std::array<float, 3>> colors;

         bool Has(const std::string& k) const
         {
            return floats.count(k) || ints.count(k) || bools.count(k) || texts.count(k) || colors.count(k);
         }
      };

      class DefaultCollector : public ParamVisitor
      {
      public:
         explicit DefaultCollector(DefaultParamMap& m) : map(m) {}
         void Float(const char* n, float& v) override { map.floats[n] = v; }
         void Int(const char* n, int& v) override { map.ints[n] = v; }
         void Bool(const char* n, bool& v) override { map.bools[n] = v; }
         void Text(const char* n, std::string& v) override { map.texts[n] = v; }
         void Color(const char* n, float rgb[3]) override { map.colors[n] = { rgb[0], rgb[1], rgb[2] }; }
      private:
         DefaultParamMap& map;
      };

      class SingleKeyResetter : public ParamVisitor
      {
      public:
         SingleKeyResetter(const std::string& k, const DefaultParamMap& m) : key(k), map(m) {}
         bool applied = false;
         const void* appliedAddr = nullptr;
         float appliedFloat = 0.0f;
         bool hasFloatValue = false;

         void Float(const char* n, float& v) override
         {
            if (key == n)
               if (auto it = map.floats.find(n); it != map.floats.end())
               {
                  v = it->second;
                  applied = true;
                  appliedAddr = &v;
                  appliedFloat = v;
                  hasFloatValue = true;
               }
         }
         void Int(const char* n, int& v) override
         {
            if (key == n)
               if (auto it = map.ints.find(n); it != map.ints.end())
               {
                  v = it->second;
                  applied = true;
                  appliedAddr = &v;
                  appliedFloat = (float)v;
                  hasFloatValue = true;
               }
         }
         void Bool(const char* n, bool& v) override
         {
            if (key == n)
               if (auto it = map.bools.find(n); it != map.bools.end())
               {
                  v = it->second;
                  applied = true;
                  appliedAddr = &v;
                  appliedFloat = v ? 1.0f : 0.0f;
                  hasFloatValue = true;
               }
         }
         void Text(const char* n, std::string& v) override
         {
            if (key == n)
               if (auto it = map.texts.find(n); it != map.texts.end())
               {
                  v = it->second;
                  applied = true;
               }
         }
         void Color(const char* n, float rgb[3]) override
         {
            if (key == n)
               if (auto it = map.colors.find(n); it != map.colors.end())
               {
                  rgb[0] = it->second[0];
                  rgb[1] = it->second[1];
                  rgb[2] = it->second[2];
                  applied = true;
               }
         }
      private:
         std::string key;
         const DefaultParamMap& map;
      };

      const DefaultParamMap* DefaultParamsForType(const std::string& typeName)
      {
         static std::unordered_map<std::string, DefaultParamMap> sCache;
         if (auto it = sCache.find(typeName); it != sCache.end())
            return &it->second;
         std::unique_ptr<INode> probe(NodeFactory::Instance().MakeNode(typeName));
         if (!probe)
            return nullptr;
         DefaultParamMap map;
         DefaultCollector col(map);
         probe->VisitParams(col);
         auto [inserted, _] = sCache.emplace(typeName, std::move(map));
         return &inserted->second;
      }

      std::string VisitKeyForParam(const GraphNode& gn, int paramIndex)
      {
         const ParamRef* ref = nullptr;
         for (const ParamRef& r : Modulation::Instance().FrameParams())
            if (r.nodeIndex == gn.index && r.paramIndex == paramIndex)
            {
               ref = &r;
               break;
            }
         if (ref != nullptr && ref->srcAddr != nullptr && gn.node != nullptr)
         {
            AddrKeyFinder finder(ref->srcAddr);
            gn.node->VisitParams(finder);
            if (!finder.key.empty())
               return finder.key;
         }
         if (ref != nullptr && !ref->key.empty())
            return ref->key;
         auto j = gParamJoin.find(gn.typeName);
         if (j != gParamJoin.end())
            for (const auto& kv : j->second.paramOfKey)
               if (kv.second == paramIndex)
                  return kv.first;
         return std::string();
      }
   }

   int ParamIndexOfKeyOnNode(const GraphNode& gn, const std::string& key)
   {
      if (gn.node != nullptr)
      {
         KeyAddrFinder f(key);
         gn.node->VisitParams(f);
         if (f.addr != nullptr)
            for (const ParamRef& r : Modulation::Instance().FrameParams())
               if (r.nodeIndex == gn.index && r.srcAddr == f.addr)
                  return r.paramIndex;
      }
      auto j = gParamJoin.find(gn.typeName);
      if (j == gParamJoin.end())
         return -1;
      auto k = j->second.paramOfKey.find(key);
      return k == j->second.paramOfKey.end() ? -1 : k->second;
   }

   std::vector<std::string> ModulatableKeysOfType(const std::string& typeName)
   {
      std::vector<std::string> keys;
      auto j = gParamJoin.find(typeName);
      if (j != gParamJoin.end())
         for (const auto& kv : j->second.paramOfKey)
            keys.push_back(kv.first);
      return keys;
   }

   bool CanResetParam(int nodeIndex, int paramIndex)
   {
      GraphNode* gn = FindNodeByIndex(nodeIndex);
      if (gn == nullptr || !gn->node)
         return false;
      Modulation& mod = Modulation::Instance();
      GestureRecorder& rec = GestureRecorder::Instance();
      const bool modulated = mod.IsModulated(nodeIndex, paramIndex);
      const bool hasExpr = !modulated && mod.HasExpression(nodeIndex, paramIndex);
      const bool hasPlayback = !modulated && !hasExpr && rec.Playbacks().count({ nodeIndex, paramIndex }) > 0;
      if (hasExpr || hasPlayback)
         return false;
      const std::string key = VisitKeyForParam(*gn, paramIndex);
      if (key.empty())
         return false;
      const DefaultParamMap* defaults = DefaultParamsForType(gn->typeName);
      return defaults != nullptr && defaults->Has(key);
   }

   bool ResetParamKeyToDefault(GraphNode& gn, const std::string& key, bool pushUndo)
   {
      if (!gn.node || key.empty())
         return false;
      const DefaultParamMap* defaults = DefaultParamsForType(gn.typeName);
      if (defaults == nullptr)
         return false;
      std::string resolvedKey = key;
      if (!defaults->Has(resolvedKey) && resolvedKey.size() > 2 && resolvedKey[1] == ' ')
      {
         const std::string stripped = resolvedKey.substr(2);
         if (defaults->Has(stripped))
            resolvedKey = stripped;
      }
      if (!defaults->Has(resolvedKey))
         return false;
      if (pushUndo)
         PushUndoCheckpoint();
      SingleKeyResetter resetter(resolvedKey, *defaults);
      gn.node->VisitParams(resetter);
      if (!resetter.applied)
         return false;
      if (resetter.hasFloatValue)
      {
         for (const ParamRef& r : Modulation::Instance().FrameParams())
            if (r.nodeIndex == gn.index && r.srcAddr == resetter.appliedAddr && r.value != nullptr && r.value != r.srcAddr)
               *r.value = resetter.appliedFloat;
      }
      gPatchDirty = true;
      return true;
   }

   bool ResetParamToDefault(int nodeIndex, int paramIndex, bool pushUndo)
   {
      if (!CanResetParam(nodeIndex, paramIndex))
         return false;
      GraphNode* gn = FindNodeByIndex(nodeIndex);
      if (gn == nullptr)
         return false;
      const std::string key = VisitKeyForParam(*gn, paramIndex);
      return ResetParamKeyToDefault(*gn, key, pushUndo);
   }

   std::vector<PendingName>& PendingNames()
   {
      static std::vector<PendingName> names;
      return names;
   }

   // Resolves the keyed bindings a load had to postpone (see PendingKeyed). Runs once a frame; waits for
   // every destination node to have registered its controls (a node only does that by drawing).
   void PollPendingKeyed()
   {
      if (!gPendingKeyed.active)
         return;
      PendingKeyed& pk = gPendingKeyed;
      // The controls registered on the frame of the load are the previous patch's: a node with the same
      // number there would take the binding and lose it. Let the new nodes draw once first.
      if (pk.waited == 0)
      {
         pk.waited = 1;
         return;
      }
      auto drawn = [&](int savedIndex)
      {
         auto it = pk.remap.find(savedIndex);
         if (it == pk.remap.end())
            return true; // the node never loaded: nothing to wait for
         for (const ParamRef& r : Modulation::Instance().FrameParams())
            if (r.nodeIndex == it->second)
               return true;
         return false;
      };
      bool ready = true;
      for (const Patch::ModRecord& m : pk.mods)
         ready = ready && drawn(m.dstIndex);
      for (const Patch::ExprRecord& e : pk.exprs)
         ready = ready && drawn(e.dstIndex);
      for (const PendingName& n : PendingNames())
         ready = ready && drawn(n.node);
      if (!ready && ++pk.waited < 60)
         return;
      PendingKeyed work = std::move(pk);
      pk = PendingKeyed();
      JoinLiveTier1();
      gHeadlessProbeAll = false;
      int applied = 0;
      std::string missed;
      auto liveOf = [&](int saved) -> GraphNode*
      {
         auto it = work.remap.find(saved);
         return it == work.remap.end() ? nullptr : FindNodeByIndex(it->second);
      };
      auto paramOf = [&](const GraphNode& gn, const std::string& key) -> int
      {
         return ParamIndexOfKeyOnNode(gn, key);
      };
      for (const PendingName& n : PendingNames())
      {
         GraphNode* gn = liveOf(n.node);
         if (gn == nullptr)
            continue;
         const auto place = [&n](const std::vector<std::string>& options)
         {
            const auto same = [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); };
            for (size_t i = 0; i < options.size(); i++)
               if (options[i].size() == n.word.size() && std::equal(n.word.begin(), n.word.end(), options[i].begin(), same))
                  return (int)i;
            return -1;
         };
         // Which menu belongs to the key is not always known on a live node. Then every menu of the node that has the
         // word must have it at the same place.
         int at = place(gParamJoin[gn->typeName].optionsOfKey[n.key.substr(2)]);
         bool clear = true;
         if (at < 0)
            for (const ParamRef& r : Modulation::Instance().FrameParams())
            {
               const ParamRef* known = r.nodeIndex == gn->index ? Modulation::Instance().KnownParam(gn->index, r.paramIndex) : nullptr;
               if (const int i = known != nullptr ? place(known->enumOptions) : -1; i >= 0)
                  clear = clear && (at < 0 || at == i), at = i;
            }
         if (at < 0 || !clear)
         {
            missed += (missed.empty() ? "" : ", ") + gn->typeName + "." + n.key.substr(2) + " " + n.word;
            continue;
         }
         Patch::LoadParams(gn->node.get(), { { n.key, std::to_string(at) } });
         applied++;
      }
      PendingNames().clear();
      for (const Patch::ModRecord& m : work.mods)
      {
         GraphNode* dst = liveOf(m.dstIndex);
         GraphNode* src = liveOf(m.srcIndex);
         if (dst == nullptr || src == nullptr || !IsValidOutputIndex(m.srcOutput))
            continue;
         const int p = paramOf(*dst, m.dstKey);
         if (p < 0)
         {
            missed += (missed.empty() ? "" : ", ") + dst->typeName + "." + m.dstKey;
            continue;
         }
         Modulation::Source source;
         source.nodeIndex = src->index;
         source.outputIndex = m.srcOutput;
         source.polarity = m.polarity;
         source.depth = m.depth;
         source.centre = m.centre;
         source.lo = m.lo;
         source.hi = m.hi;
         source.hasRange = m.hasRange;
         source.enabled = m.enabled;
         source.curve = m.curve;
         Modulation::Instance().RestoreLink(dst->index, p, source);
         applied++;
      }
      for (const Patch::ExprRecord& e : work.exprs)
      {
         GraphNode* dst = liveOf(e.dstIndex);
         if (dst == nullptr)
            continue;
         const int p = paramOf(*dst, e.dstKey);
         if (p < 0)
         {
            missed += (missed.empty() ? "" : ", ") + dst->typeName + "." + e.dstKey;
            continue;
         }
         Modulation::Instance().SetExpression(dst->index, p, e.text);
         if (std::abs(e.curve) > 0.0001f)
            Modulation::Instance().SetExpressionCurve(dst->index, p, e.curve);
         applied++;
      }
      gPatchStatus = std::to_string(applied) + " binding(s) and choices by name attached" +
                     (missed.empty() ? std::string() : "; not found: " + missed);
   }


   void PollPatchFileWatch(bool force) // force: the self-test has no window clock
   {
      if (gPatchWatchPath.empty() || (!force && HeadlessJobActive()))
         return;
      if (!force)
      {
         const double now = glfwGetTime();
         if (now < gPatchWatchNextPoll)
            return;
         gPatchWatchNextPoll = now + 1.0;
      }
      const PatchFileStamp cur = ReadPatchFileStamp(gPatchWatchPath);
      if (!cur.valid || cur == gPatchStamp)
         return; // gone or unchanged (a deleted file keeps the canvas as is)
      if (gPatchDirty)
      {
         gPatchStamp = cur; // remember it so the banner is raised once per change
         gPatchChangedOnDisk = true;
         return;
      }
      if (!LoadPatchFromImpl(gPatchWatchPath, true))
         gPatchStamp = cur; // a half-written or invalid file: wait for the next change, keep the canvas
   }


   void RestartToUpdate(GLFWwindow* window)
   {
      GuardUnsavedChanges([window]()
      {
         TerminalGuardQuit([window]()
         {
            std::string error;
            if (SelfUpdate::LaunchHelper(true, error))
               glfwSetWindowShouldClose(window, GLFW_TRUE);
            else
               Notices::Post(Notices::Level::Warning, "update", "Could not update", error);
         });
      });
   }


   // The single gate every action that would discard the current patch
   // (New, Open, Open Recent, drag-drop, close/quit) should route through:
   // runs `action` immediately if the patch has no unsaved changes,
   // otherwise defers it behind the "Unsaved Changes" modal (Save / Don't
   // Save / Cancel) and runs it only once the user resolves that prompt
   // with something other than Cancel. Dev-harness exits
   // (INFINITE_EXITAFTER, selftest modes, screenshot mode) call
   // glfwSetWindowShouldClose directly and deliberately skip this - a
   // scripted run should never block on a modal nobody can see.
   void GuardUnsavedChanges(std::function<void()> action)
   {
      if (!gPatchDirty)
      {
         action();
         return;
      }
      gPendingUnsavedAction = std::move(action);
      gShowUnsavedChangesModal = true;
   }


   // The single gate every real close path (Quit menu, Cmd+Q, red button)
   // routes through.
   void RequestClose(GLFWwindow* window)
   {
      // GLFW already set shouldClose before invoking the close callback
      // that leads here (see _glfwInputWindowCloseRequest) - undo that so
      // the app stays open until we know whether it's safe to close.
      glfwSetWindowShouldClose(window, GLFW_FALSE);
      // Plugin engine: the host owns this process's lifetime, so closing (or quitting from) the
      // popped-out window puts Infinite back into the plugin view.
      if (Platform::PluginModeActive())
      {
         PluginView::RequestPopped(false);
         return;
      }
      GuardUnsavedChanges([window]() { TerminalGuardQuit([window]() { glfwSetWindowShouldClose(window, GLFW_TRUE); }); });
   }
}
