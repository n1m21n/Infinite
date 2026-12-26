// Split out of main(): see docs/plans/main-split/README.md (Block C)
#include "app/frame/FrameCtx.h"
#include "app/ui/design/Keymap.h"
#include "plugin/engine/HostAudio.h"
#include "plugin/engine/PluginView.h"

namespace app
{
   namespace api { extern int gTakeFps; }   // ApiWhy.cpp

void DrawPresent(FrameCtx& fc)
{
   auto& window = fc.window;
   auto& frameId = fc.frameId;

      // The projectors timer above has closed, so this frame's record is complete.
      if (sTailProjIntervalMs > 0.0)
         Bench::Tail().EndFrame(sTailProjIntervalMs);
      sTailProjIntervalMs = -1.0;

      GLUtil::EndFrameScratchFbos();
      ++frameId;
      // The uid map is rebuilt at most once a frame on first use (WP5b), so a
      // gNodes mutation that did not report in is stale for one frame at most
      // - and FindNodeByUid's own storage/size check catches most of those.
      InvalidateNodeByUid();

      // Patch shortcuts. Handled outside the node editor so its own Cmd/Ctrl-key
      // bindings do not swallow them, and gated on no text field having focus
      // so typing an 'S' into a Text node does not save the patch. KeySuper
      // alone would miss Windows, where Cmd doesn't exist and Ctrl reports as
      // KeyCtrl, not KeySuper (that's the Windows key there).
      if (!ImGui::GetIO().WantTextInput && (ImGui::GetIO().KeySuper || ImGui::GetIO().KeyCtrl))
      {
         // Cmd+0 / Cmd+= / Cmd+- are the views' own Fit and Zoom (Photoshop, Blender): while the pointer is on a 2D
         // or 3D View it has the keys, and Settings and UI scale stay out of it.
         const bool viewHasKeys = (gView2DOpen && gView2DClaimedKeys) || (gView3DOpen && gView3DClaimedKeys);
         if (viewHasKeys && (Keymap::KeyPressed(Keymap::Act::Settings) || Keymap::KeyPressed(Keymap::Act::UiScaleUp, true) ||
                             Keymap::KeyPressed(Keymap::Act::UiScaleDown, true)))
            ;
         else if (Keymap::KeyPressed(Keymap::Act::Settings))
            gSettingsOpen = true;
         else if (Keymap::KeyPressed(Keymap::Act::UiScaleUp, true) || Keymap::KeyPressed(Keymap::Act::UiScaleDown, true))
         {
            // UI scale in 0.1 steps, like a browser's zoom. Applied through the same rescale path as the Settings slider.
            const bool up = Keymap::KeyPressed(Keymap::Act::UiScaleUp, true);
            const float next = std::clamp(std::round((CategoryColors::GetUiScale() + (up ? 0.1f : -0.1f)) * 10.0f) / 10.0f, 0.5f, 2.0f);
            if (next != CategoryColors::GetUiScale())
            {
               CategoryColors::SetUiScale(next);
               UiScale::RequestRescale();
            }
         }
         else if (Keymap::KeyPressed(Keymap::Act::Save))
            SavePatchInteractive(ImGui::GetIO().KeyShift);
         else if (Keymap::KeyPressed(Keymap::Act::Open))
            OpenPatchInteractive();
         else if (Keymap::KeyPressed(Keymap::Act::New))
         {
            if (ImGui::GetIO().KeyShift)
               SpawnPlayableSynth(); // adds to the patch, so nothing unsaved is at risk
            else
               GuardUnsavedChanges([]() { NewPatch(); });
         }
      }

      // Frame limiter. Sleeping most of the way there and spinning the last
      // sliver keeps the cap accurate without burning a core: sleep_for is only
      // accurate to a millisecond or two, which at 120fps is most of the budget.
      // Skipped entirely when Vsync is on: glfwSwapBuffers above already paced
      // this frame to the display's refresh, and topping that up against a
      // second, unrelated budget just fights the vsync quantization instead of
      // capping anything more precisely (the Target FPS control is disabled in
      // the UI whenever Vsync is on, for the same reason). Skipped too while a
      // projector window paces the loop to its display's refresh. Skipped for
      // a headless job (--validate, --audio-summary, --frame...): its phases
      // count ticks, not seconds, so pacing only made every bot call wait.
      // DAW plugin engine with its editor closed: the window is hidden, so a vsynced swap returns at
      // once and the loop would spin a core per instance. Sleep to the frame budget instead (60 fps,
      // or the Target FPS if lower): modulation still publishes every frame, the core stays free.
      // An offline bounce's slot lock paces itself on the audio thread's park requests: no sleep
      // while it runs, and a request arriving mid-sleep ends the sleep.
      const bool pluginHidden = Platform::PluginModeActive() && !PluginView::Open() && !PluginView::Popped();
      if (pluginHidden && PluginEngine::SlotFramePublishes() && !FrameClockActive() && !HeadlessJobActive())
      {
         const int fps = gTargetFps > 0 ? std::min(gTargetFps, 60) : 60;
         const double deadline = gFrameStart + 1.0 / (double)fps;
         while (glfwGetTime() < deadline && !PluginEngine::ParkPending())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));   // ui-audit-ok: timing (frame pacing)
      }
      else if (app::api::gTakeFps > 0)   // a take that asks how the piece sounds on a slower machine
      {
         while (glfwGetTime() < gFrameStart + 1.0 / app::api::gTakeFps)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));   // ui-audit-ok: timing (frame pacing)
      }
      else if ((gLightMode || (gTargetFps > 0 && !gVsync)) && !FrameClockActive() && !HeadlessJobActive())
      {
         // Light mode caps at 30 fps (or the Target FPS if lower) with Vsync on too: 30 divides a 60 Hz refresh evenly,
         // so the cap lands on every second vsync instead of fighting it.
         const int fps = !gLightMode ? gTargetFps : (gTargetFps > 0 && !gVsync ? std::min(gTargetFps, 30) : 30);
         const double budget = 1.0 / (double)fps;
         const double deadline = gFrameStart + budget;
         if (Platform::AnyPluginEditorOpen())
         {
            // Spend the idle slack servicing the editor's run loop instead of
            // sleeping through it - see local-prompts/02-plugin-editor-lag.md.
            while (glfwGetTime() < deadline)
               if (!Platform::PumpPluginEditorEvents())
                  std::this_thread::sleep_for(std::chrono::microseconds(200));   // ui-audit-ok: timing (frame pacing)
         }
         else
         {
            const double slack = deadline - glfwGetTime();
            if (slack > 0.002)
               std::this_thread::sleep_for(std::chrono::duration<double>(slack - 0.001));
            while (glfwGetTime() < deadline)
               std::this_thread::yield();
         }
      }

      {
         // Measured after the swap so the number includes GPU work the driver
         // blocks on there, which is where a heavy 3D render actually lands.
         static double sPrevTime = 0.0;
         const double now = glfwGetTime();
         if (sPrevTime > 0.0)
            gLastFrameMs = (now - sPrevTime) * 1000.0;
         sPrevTime = now;
      }

      // Dev harness: quit after N frames. The self-tests above printf their
      // verdict and then run forever, so a scripted run has to kill the app -
      // which throws away stdout still sitting in the block buffer when it is
      // redirected to a file. Exiting normally lets it flush.
      if (const char* exitAfter = getenv("INFINITE_EXITAFTER"))
      {
         if (frameId >= atoi(exitAfter))
         {
            // Drag-test fixtures print their verdict from inside their own
            // phase machine; if the run times out before ever finding a
            // usable row (sPhase stuck at 0), that machine never gets to
            // print anything and the driver silently reads "no FAIL" as a
            // pass. Say so explicitly instead.
            if (getenv("INFINITE_SAMPLERDRAGTEST") != nullptr && gSamplerDragTestPhase == 0)
               printf("SAMPLERDRAGTEST FAIL (timed out waiting for a usable row)\n");
            if (getenv("INFINITE_MEDIADRAGTEST") != nullptr && gMediaDragTestPhase == 0)
               printf("MEDIADRAGTEST FAIL (timed out waiting for a usable row)\n");
            if (getenv("INFINITE_PLUGINDRAGTEST") != nullptr && gPluginDragTestPhase == 0)
            {
               // An empty plugin index isn't a failure of the drag
               // mechanism - it just means this host has nothing installed
               // to drag.
               if (gPluginScanner.Index().empty())
                  printf("PLUGINDRAGTEST SKIP (no plugins installed on this host)\n");
               else
                  printf("PLUGINDRAGTEST FAIL (timed out waiting for a usable row)\n");
            }
            fflush(stdout);
            glfwSetWindowShouldClose(window, GLFW_TRUE);
         }
      }}
}
