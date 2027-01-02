#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "app/graph/LearningLog.h"
#include "app/graph/Live.h"
#include "app/frame/FrameCtx.h"
#include "app/frame/FrameTests.h"
#include "core/SelfUpdate.h"
#include "core/CoverageFlush.h"
#include "core/InfiniteCli.h"
#include "app/FilePickerProcess.h"
#if defined(__linux__)
#include "platform/linux/FileDialogLinux.h"
#endif
#include "plugin/engine/HostAudio.h"
#include "plugin/engine/PluginView.h"
#include "app/PluginGraphics.h"

#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <string>

namespace app
{


}

using namespace app;

// --isolated (anywhere on the command line): the run sees a fresh, empty profile instead of the user's, so a
// headless render cannot depend on their theme, plugin index, recents or settings. Every profile path goes
// through AppPaths::HomeDir / XDG_CONFIG_HOME / APPDATA, so pointing those at a temp folder is the whole job.
static void ApplyIsolated(int& argc, char** argv)
{
   int w = 1;
   bool isolated = false;
   for (int r = 1; r < argc; ++r)
   {
      if (std::strcmp(argv[r], "--isolated") == 0)
         isolated = true;
      else
         argv[w++] = argv[r];
   }
   argc = w;
   argv[argc] = nullptr;
   if (!isolated)
      return;
   std::error_code ec;
   static std::filesystem::path sDir; // removed at exit: the profile lives only as long as the run
   const long long stamp = (long long)std::chrono::steady_clock::now().time_since_epoch().count();
   sDir = std::filesystem::temp_directory_path(ec) / ("infinite-isolated-" + std::to_string(stamp));
   std::filesystem::create_directories(sDir / "config", ec);
   std::atexit([] { std::error_code e; std::filesystem::remove_all(sDir, e); });
   const std::string home = sDir.string();
#if defined(_WIN32)
   _putenv_s("HOME", home.c_str());
   _putenv_s("USERPROFILE", home.c_str());
   _putenv_s("APPDATA", (home + "\\config").c_str());
   _putenv_s("LOCALAPPDATA", (home + "\\config").c_str());
#else
   setenv("HOME", home.c_str(), 1);
   setenv("XDG_CONFIG_HOME", (home + "/config").c_str(), 1);
#endif
}


namespace app { void KeepTestPluginTick(); } // selftest/KeepTests.cpp

int main(int argc, char** argv)
{
#if defined(_WIN32)
   // argv is in the ANSI code page; every path in the engine is UTF-8.
   static std::vector<std::string> utf8Args = Platform::CommandLineUtf8();
   static std::vector<char*> utf8Argv;
   if (!utf8Args.empty())
   {
      for (std::string& a : utf8Args)
         utf8Argv.push_back(a.data());
      utf8Argv.push_back(nullptr);
      argc = (int)utf8Args.size();
      argv = utf8Argv.data();
   }
#endif
   ApplyIsolated(argc, argv);
#if defined(__linux__)
   // File dialogs may start this executable as Infinite's own file browser (FileDialogLinux.h).
   Platform::LinuxDialog::EnableOwnPicker();
#endif
   // The Terminal's `infinite` command: answers before any window or GPU work.
   if (argc >= 2 && std::strcmp(argv[1], "--cli") == 0)
      return InfiniteCli::Run(argc - 2, argv + 2);
   // Infinite's own file browser, started by a Linux file dialog when the desktop has no other picker.
   if (argc >= 2 && std::strcmp(argv[1], "--file-picker") == 0)
      return app::RunFilePickerProcess(argc - 2, argv + 2);
   // Line-buffered stdout: a self-test that leaves the app open (INFINITE_NOTEFANOUTTEST, ...)
   // and is stopped by a timeout used to lose its whole report in the pipe buffer.
#if defined(_WIN32)
   setvbuf(stdout, nullptr, _IONBF, 0); // the MSVC CRT treats _IOLBF as full buffering
#else
   setvbuf(stdout, nullptr, _IOLBF, 0);
#endif
   FrameCtx fc;
   {
      const int rc = InitApp(fc, argc, argv);
      if (rc >= 0)
         return rc;
   }
   auto& window = fc.window;
   // Track graph identity so a closed DAW plugin editor runs the full UI pass
   // only during startup / after a patch load (to populate Modulation::FrameParams),
   // then skips all invisible ImGui/node-editor work while closed.
   size_t lastRegisteredNodes = (size_t)-1;
   const INode* lastRegisteredFirst = nullptr;
   const INode* lastRegisteredLast = nullptr;
   unsigned long long lastRegisteredGone = 0; // an undo can replace a node in the middle and keep the ends
   while (!glfwWindowShouldClose(window))
   {
      if (PluginEngine::QuitRequested())
         glfwSetWindowShouldClose(window, GLFW_TRUE);
      if (Platform::PluginModeActive())
      {
         // Any new, undone or redone step means the DAW's project has unsaved work. Empty stacks are a load, not an edit.
         static size_t sUndoSeen = 0, sRedoSeen = 0;
         static unsigned long long sDepthSeen = 0;
         if (gUndoStack.size() != sUndoSeen || gRedoStack.size() != sRedoSeen || HistoryCurrentDepth() != sDepthSeen)
         {
            sUndoSeen = gUndoStack.size();
            sRedoSeen = gRedoStack.size();
            sDepthSeen = HistoryCurrentDepth();
            if (sUndoSeen + sRedoSeen > 0)
               PluginEngine::NoteEdited();
         }
      }
      PluginEngine::MainFrameTick();
      if (Platform::PluginModeActive())
         app::KeepTestPluginTick();
      // The editor was opened for the first time: make the window and the OpenGL context now.
      if (app::GraphicsDormant() && PluginView::WantsWindow())
         app::PluginGraphicsBringUp(fc);
      DrawFramePump(fc);
      const INode* curFirst = gNodes.empty() ? nullptr : gNodes.front().node.get();
      const INode* curLast = gNodes.empty() ? nullptr : gNodes.back().node.get();
      const bool graphUnchanged = (gNodes.size() == lastRegisteredNodes &&
                                   curFirst == lastRegisteredFirst &&
                                   curLast == lastRegisteredLast && gNodesGone == lastRegisteredGone);
      const bool pluginClosedFast = Platform::PluginModeActive() &&
                                    (app::GraphicsDormant() || (!PluginView::Open() && !PluginView::Popped())) &&
                                    fc.frameId >= 3 && graphUnchanged;
      if (pluginClosedFast)
      {
         // Drawing is skipped, the patch is not: host automation lands on its Macros and
         // params (HostSlotsFrame), and modulation and expressions write this frame's values.
         // DrawFloating does this on a drawn frame; without it a closed editor ignored
         // automation until it was opened. FrameParams still holds the last drawn frame's
         // pointers (only DrawLayout clears it), and graphUnchanged keeps them alive.
         // Modulators first (MIDI CC, LFO, ...): their value moves in CookIfNeeded, and
         // ApplyModulationAndPalette reads it. Then the nodes with an audio-thread half: they
         // hand their params to it only in CookIfNeeded (Gain's PushParams), so an automated
         // value never reached the sound. Same set RebuildAudioTopology wires; picture nodes
         // nothing here pulls stay uncooked while hidden.
         auto cookWhere = [&](auto pick)
         {
            for (GraphNode& gn : gNodes)
            {
               INode* n = gn.node.get();
               if (!n->bypassed && !n->blockOff && pick(n))
                  n->CookIfNeeded(fc.frameId);
            }
         };
         cookWhere([](INode* n) { return dynamic_cast<IModulator*>(n) != nullptr; });
         ApplyModulationAndPalette(fc.frameId, true);
         cookWhere([](INode* n)
         {
            return dynamic_cast<IAudioSource*>(n) != nullptr || dynamic_cast<INoteSource*>(n) != nullptr ||
                   n->AudioNodeForNotePorts() != nullptr;
         });
         ImGui::EndFrame();
         DrawPresent(fc);
         continue;
      }
      lastRegisteredNodes = gNodes.size();
      lastRegisteredFirst = curFirst;
      lastRegisteredLast = curLast;
      lastRegisteredGone = gNodesGone;
      DrawMenuBar(fc);
      DrawLayout(fc);
      DrawDropHandling(fc);
      DrawFrameTestsA(fc);
      DrawBenchHarness(fc);
      DrawNodeBodies(fc);
      DrawLinks(fc);
      DrawKeyboard(fc);
      DrawPopupsA(fc);
      DrawPopupsB(fc);
      DrawSidePanels(fc);
      {
         const int rc = DrawFloating(fc);
         if (rc >= 0)
            return rc;
      }
      {
         const int rc = DrawTestsB(fc);
         if (rc >= 0)
            return rc;
      }
      DrawPresent(fc);
      fc.timerLinksGpu.reset();
      fc.timerLinks.reset();
      fc.timerNodeBodiesGpu.reset();
      fc.timerNodeBodies.reset();
   }

   // Every real close path (Quit menu, red button, Cmd+Q) routes through
   // RequestClose -> glfwSetWindowShouldClose, and every dev-harness exit
   // sets the same flag directly - so this fall-through is the single place
   // every one of them converges, and the only place a clean exit needs to
   // delete the marker. Same INFINITE_EXITAFTER carve-out as the startup
   // check: a harness run never created the real marker, so it must not
   // delete it either - see UsingAutosaveTestPaths.
   if (!IsHeadlessProcess())
   {
      const std::string marker = AutosaveMarkerPath();
      if (!marker.empty())
      {
         std::error_code ec;
         std::filesystem::remove(marker, ec);
      }
   }

   // Before the watchdog below: a movie left unfinished does not play at all.
   app::live::FinishTakes();

   // A teardown step that never returns (an audio driver, a plugin, a socket) must not keep a show machine
   // hanging: the process is gone 4 s after the window closes, whatever is still running.
   StartQuitWatchdog(4);
   // The learned profiles go first: a teardown step that stalls ends with the
   // watchdog's _Exit, and anything not yet saved by then is lost. They are
   // only ever changed on this thread, so the audio engine can still be running.
   SetQuitStep("save prediction profiles");
   // Headless renders never write the learned profiles; nor does a run with learning off or after Forget me.
   if (gHeadlessJob.mode == Headless::Mode::None && !Platform::PluginModeActive() && LearningLog::MaySaveProfiles())
   {
      if (ColorStats::Engine::Instance().HasLearnedData())
         ColorStats::Engine::Instance().Save(AppPaths::AppSupportDir() + "/prediction");
      if (PredictiveQuantizeProfile::HasLearnedData())
         PredictiveQuantizeProfile::Save(AppPaths::AppSupportDir() + "/prediction");
      if (PredictiveVelocityProfile::HasLearnedData())
         PredictiveVelocityProfile::Save(AppPaths::AppSupportDir() + "/prediction");
      if (PredictiveNotesStyle::HasLearnedData())
         PredictiveNotesStyle::Save(AppPaths::AppSupportDir() + "/prediction");
      if (PredictiveRhythmStyle::HasLearnedData())
         PredictiveRhythmStyle::Save(AppPaths::AppSupportDir() + "/prediction");
   }
   SetQuitStep("terminal");
   TerminalShutdown();
   SetQuitStep("close output windows");
   CloseAllProjectorWindows();
   Platform::StopDisplayRefreshClock();
   SetQuitStep("stop audio engine");
   AudioEngine::Instance().Stop();
   if (getenv("INFINITE_QUITSTALLTEST") != nullptr)
      printf("QUITSTALLTEST FAIL (Stop returned: the stall did not happen)\n");
   SetQuitStep("extensions and updater");
   Extensions::Shutdown();
   SelfUpdate::ApplyOnQuit();   // an update that is ready goes in now, so the next start is the new version
   SelfUpdate::Shutdown();
   UpdateCheck::Shutdown(); // joins the worker thread so the process doesn't exit mid-request
   SetQuitStep("movement log");
   LearningLog::Stop();
   MovementLog::Stop();
   SetQuitStep("delete nodes");
   gNodes.clear();
   if (getenv("INFINITE_RECTEARDOWNTEST") != nullptr && std::string(getenv("INFINITE_RECTEARDOWNTEST")) == "quit")
      printf("quit-mid-record: survived  OK\n");
   SetQuitStep("ui and window");
   ed::DestroyEditor(gEditor);
   if (gHeadlessJob.mode != Headless::Mode::Describe && !app::GraphicsDormant())
      ImGui_ImplOpenGL3_Shutdown();
   ImGui_ImplGlfw_Shutdown();
   ImGui::DestroyContext();
   glfwDestroyWindow(window);
   glfwTerminate();

   // Not `return 0`: that runs the full C++/ObjC static-destructor chain
   // (__cxa_finalize_ranges) before the process dies, which includes global
   // destructors belonging to any third-party plugin framework still mapped
   // into our address space. Seen live: Kilohearts' HeartCore crashes in its
   // own global teardown on ordinary quit (SIGSEGV in a stale objc_msgSend
   // "clear" call, called from exit() via __cxa_finalize_ranges) - nothing
   // we did wrong, just an unload-order bug in code we don't control that
   // has no business running in a process that's about to disappear anyway.
   // Everything we actually need torn down already happened above; _Exit
   // skips straight to process termination without running anyone else's
   // destructors.
   //
   // _Exit also skips the normal atexit-driven stdio flush, unlike exit()/
   // return from main. The INFINITE_EXITAFTER harness path already knew this
   // and fflush(stdout)'d itself before requesting the close - but any
   // self-test that calls glfwSetWindowShouldClose() directly on its own
   // verdict (most of them do, e.g. INFINITE_MINIVIEWPORTTEST) reaches here
   // without ever going through that branch, so its buffered printf verdict
   // silently vanished whenever stdout was redirected to a file (i.e. every
   // driver.sh run). One flush here covers every self-test's exit path
   // instead of requiring each one to remember its own.
   fflush(stdout);
   FlushCoverageProfile();
   std::_Exit(gHeadlessExitCode);
}
