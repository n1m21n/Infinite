// Split out of main(): see docs/plans/main-split/README.md (Block C)
#include "app/graph/Live.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/components/Thumb.h"
#include "app/ui/design/Keymap.h"
#include "app/ui/design/components/Tip.h"
#include "app/ui/design/components/ColourChip.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/frame/FrameCtx.h"
#include "app/ui/design/components/DialogParts.h"
#include "app/ui/design/components/FormParts.h"
#include "app/ui/design/components/LibraryParts.h"
#include "app/ui/design/UiScope.h"
#include "core/MediaCollect.h"
#include "core/SelfUpdate.h"
#include "core/Notices.h"
#include "core/ml/ModelRegistry.h"
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/components/Surface.h"

namespace app
{
int DrawFloating(FrameCtx& fc)
{
   auto& window = fc.window;
   auto& frameId = fc.frameId;
   auto& isBenchB3 = fc.isBenchB3;
   auto& benchStagesSample = fc.benchStagesSample;
   auto& benchStagesCpuSample = fc.benchStagesCpuSample;
   auto& benchGpuPerNode = fc.benchGpuPerNode;


      // Expression globals now live only in Settings > Expression Globals
      // (see DrawSettingsWindow) - the standalone window used to duplicate
      // that exact editor, plus a Presets button now merged into the tab.

      if (gHelpOpen)
         DrawHelpWindow(&gHelpOpen);

      if (gShortcutsOpen)
         DrawShortcutsWindow(&gShortcutsOpen);

      if (gTerminalOpen && gTerminalFloating)
         DrawTerminalFloating();
      if (gViewportPanelOpen && gViewportPanelDock == kDockFloating)
         DrawViewportPanelFloating();
      if (gModMatrixOpen && gModMatrixDock == kDockFloating)
         DrawModMatrixFloating();
      if (gPerfPanelOpen && gPerfPanelDock == kDockFloating)
         DrawPerfPanelFloating();
      if (gMixerPanelOpen && gMixerPanelDock == kDockFloating)
         DrawMixerPanelFloating();
      live::DrawScreen();

#ifndef NDEBUG
      // Stock ImGui windows, deliberately left un-themed (PushElevatedPanelStyle
      // etc. skipped on purpose) - they're a diagnostic overlay for picking
      // apart the ACTIVE style, not app chrome, so they should look like
      // ImGui's own default rather than inherit the thing they're inspecting.
      // Dev-only: excluded from Release builds (see the menu item above).
      if (gUiDebuggerOpen)
         ImGui::ShowMetricsWindow(&gUiDebuggerOpen);
      if (gUiStyleEditorOpen)
      {
         // ImGui::ShowStyleEditor lives in imgui_demo.cpp, which this build
         // doesn't compile in - so this is the Colors-tab portion of it,
         // reimplemented directly against the live ImGuiStyle: every
         // ImGuiCol_* by name, its current RGBA, and a live ColorEdit4 to
         // try a value before asking for the change in code.
         if (ImGui::Begin("UI Style Editor", &gUiStyleEditorOpen))
         {
            ImGuiStyle& style = ImGui::GetStyle();
            ImGui::TextDisabled("%s", T("Live-editing this ImGuiStyle for inspection only - not saved."));
            static char colorFilter[64] = "";
            FieldWell::InputTextWithHint("##colorfilter", T("filter colors..."), colorFilter, sizeof(colorFilter));
            if (ImGui::BeginChild("##colorlist"))
            {
               for (int i = 0; i < ImGuiCol_COUNT; i++)
               {
                  const char* name = ImGui::GetStyleColorName((ImGuiCol)i);
                  if (colorFilter[0] != '\0' && !strcasestr(name, colorFilter))
                     continue;
                  ImGui::PushID(i);
                  ColourChip::EditRgba("##col", (float*)&style.Colors[i]);
                  Ui::SameRow();
                  ImGui::TextUnformatted(name);
                  ImGui::PopID();
               }
            }
            EndChildSafe();
         }
         ImGui::End();
      }
#endif

      if (gSettingsOpen)
         DrawSettingsWindow(&gSettingsOpen);
      if (gTemplatesOpen)
         DrawTemplatesWindow(&gTemplatesOpen);

      PollPatchFileWatch();
      if (gPatchChangedOnDisk)
      {
         const ImGuiViewport* vp = ImGui::GetMainViewport();
         ImGui::SetNextWindowPos(ImVec2(vp->GetCenter().x, vp->Pos.y + tok::stage_floating_span), ImGuiCond_Always, ImVec2(tok::stage_floating_window_x, 0.0f));
         ImGui::SetNextWindowBgAlpha(tok::stage_floating_bg_alpha);
         if (ImGui::Begin("##patchchangedondisk", nullptr,
                          ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav))
         {
            ImGui::TextUnformatted(T("File changed on disk."));
            Ui::SameRow();
            if (ActionButton::Draw(L("Reload")))
            {
               if (LoadPatchFromImpl(gPatchWatchPath, true))
                  gPatchChangedOnDisk = false;
            }
            Ui::SameRow();
            if (ActionButton::Draw(L("Keep mine")))
               gPatchChangedOnDisk = false;
         }
         ImGui::End();
      }

      {
         static const char* sDlg = getenv("INFINITE_OPENDIALOG");
         if (sDlg && ImGui::GetFrameCount() > 20)
         {
            if (!strcmp(sDlg, "unsaved")) gShowUnsavedChangesModal = true;
            else if (!strcmp(sDlg, "about")) gShowAboutModal = true;
            else if (!strcmp(sDlg, "recover")) { gShowAutosaveRecoveryModal = true; gAutosaveRecoveryTimestamp = "14:32"; }
            else if (!strcmp(sDlg, "opener")) CheckPatchOpener();   // the live answer; silent when this copy opens patches
            sDlg = nullptr;
         }
      }
      DrawTerminalQuitWarning();
      if (gShowUnsavedChangesModal)
      {
         ImGui::OpenPopup(L("Unsaved Changes"));
         gShowUnsavedChangesModal = false;
      }
      if (DialogParts::Begin(L("Unsaved Changes")))
      {
         DialogParts::Title(T("Unsaved changes"));
         DialogParts::Message(T("This patch has unsaved changes."));
         DialogParts::Message(T("Save before closing?"));
         // Save picked while the Save dialog runs on its worker (Linux): carry on once it answers.
         static bool sSaveThenProceed = false;
         if (sSaveThenProceed && !SaveDialogPending())
         {
            sSaveThenProceed = false;
            if (!gPatchDirty)
            {
               if (gPendingUnsavedAction)
                  gPendingUnsavedAction();
               gPendingUnsavedAction = nullptr;
               ImGui::CloseCurrentPopup();
            }
         }
         const int pick = DialogParts::Buttons({ L("Cancel"), L("Don't Save"), L("Save") });
         if (pick == 0 || pick == 1)
            sSaveThenProceed = false;
         if (pick == 0)
         {
            gPendingUnsavedAction = nullptr;
            ImGui::CloseCurrentPopup();
         }
         else if (pick == 1)
         {
            if (gPendingUnsavedAction)
               gPendingUnsavedAction();
            gPendingUnsavedAction = nullptr;
            ImGui::CloseCurrentPopup();
         }
         else if (pick == 2)
         {
            SavePatchInteractive(false);
            // Only proceed if the save went through; a cancelled Save As or a write failure keeps the dialog up.
            if (SaveDialogPending())
               sSaveThenProceed = true;
            else if (!gPatchDirty)
            {
               if (gPendingUnsavedAction)
                  gPendingUnsavedAction();
               gPendingUnsavedAction = nullptr;
               ImGui::CloseCurrentPopup();
            }
         }
         DialogParts::End();
      }

      // ---- about modal: brand mark between the title and the credits ----
#ifndef NDEBUG
      {
         static bool sAboutShot = getenv("INFINITE_OPENABOUT") != nullptr;
         if (sAboutShot && ImGui::GetFrameCount() > 20) { gShowAboutModal = true; sAboutShot = false; }
      }
#endif
      if (gShowAboutModal)
      {
         ImGui::OpenPopup(L("About Infinite"));
         gShowAboutModal = false;
      }
      if (DialogParts::Begin(L("About Infinite")))
      {
         const float w = tok::stage_floating_w;
         Ui::Claim(ImVec2(w, 0.0f));
         const auto Centered = [&](const char* text, bool dim)
         {
            const float tw = ImGui::CalcTextSize(text).x;
            Ui::CentreNext(tw, w);
            if (dim) DialogParts::Message(text); else ImGui::TextUnformatted(text);
         };
         if (const ImTextureID tex = BrandLogoTexture())
         {
            const float s = 96.0f;
            Ui::CentreNext(s, w);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            Ui::Claim(ImVec2(s, s));
            Thumb::AddRounded(ImGui::GetWindowDrawList(), tex, p, ImVec2(p.x + s, p.y + s), ImVec2(0, 0), ImVec2(1, 1),
                                                        IM_COL32_WHITE, 20.0f);
         }
         Ui::Spacer(Ui::Space::S2);
         {
            UiType::Scope s(UiType::Size::Body, UiType::Weight::Medium);
            Centered("Infinite", false);
         }
         char ver[64];
         snprintf(ver, sizeof(ver), T("version %s"), INFINITE_VERSION_STRING);
         Centered(ver, true);
         {
            // Which build this is: the day it was compiled and whether it is a shipped (Release) or a Debug one.
#ifdef NDEBUG
            const char* kind = "release";
#else
            const char* kind = "debug";
#endif
            char build[96];
            snprintf(build, sizeof(build), T("build %s, %s"), __DATE__, kind);
            Centered(build, true);
         }
         Ui::Spacer(Ui::Space::S3);
         const auto Credit = [&](const char* role, const char* names)
         {
            DialogParts::Message(role);
            ImGui::TextUnformatted(names);
            Ui::Spacer(Ui::Space::S2);
         };
         Credit(T("Author"), "Naman Soni");
         Credit(T("Contributors"), "Ricardo Palmieri");
         Credit(T("Agent"), "Claude (Anthropic)");
         DialogParts::Message(T("MIT licensed"));
         {
            struct L { const char* label; const char* url; };
            const L links[] = { { T("Source code"), "https://github.com/n1m21n/Infinite" },
                                { T("Licence"), "https://github.com/n1m21n/Infinite/blob/main/LICENSE" },
                                { T("Third-party notices"), "https://github.com/n1m21n/Infinite/blob/main/THIRD_PARTY_NOTICES" },
                                { T("Releases"), "https://github.com/n1m21n/Infinite/releases" } };
            // Laid out by hand so they wrap with the dialog instead of overflowing it.
            const float x0 = ImGui::GetCursorPosX(), maxX = x0 + Ui::AvailW();
            const float lineH = ImGui::GetTextLineHeight() + tok::space_1;
            float x = x0, y = ImGui::GetCursorPosY();
            for (const L& l : links)
            {
               const float w = ImGui::CalcTextSize(l.label).x;
               if (x > x0 && x + w > maxX)
               {
                  x = x0;
                  y += lineH;
               }
               ImGui::SetCursorPos(ImVec2(x, y));
               if (ImGui::TextLink(l.label))
                  Platform::OpenExternalUrl(l.url);
               x += w + tok::space_4;
            }
            ImGui::SetCursorPos(ImVec2(x0, y + lineH));
            Ui::Spacer(Ui::Space::S1);
         }
         {
            const auto mlModels = Ml::ModelRegistry::Installed();
            if (!mlModels.empty())
            {
               DialogParts::Message(T("Installed ML models"));
               for (const auto& im : mlModels)
               {
                  char row[256];
                  snprintf(row, sizeof(row), "%s (%s, %s)",
                           im.spec.name.c_str(), im.spec.licenceId.c_str(),
                           UiFmt::Bytes(static_cast<double>(im.diskBytes)).c);
                  ImGui::TextUnformatted(row);
                  if (!im.spec.noticeText.empty())
                     HelpTip("%s", im.spec.noticeText.c_str());
               }
               Ui::Spacer(Ui::Space::S1);
            }
         }
         const int pick = DialogParts::Buttons({ L("Check for updates"), L("Website"), L("Close") });
         if (pick == 0)
         {
            UpdateCheck::Start();
            gShowUpdateCheckModal = true;
            ImGui::CloseCurrentPopup();
         }
         if (pick == 1)
            Platform::OpenExternalUrl("https://infinitedevices.org/");
         if (pick == 2 || Keymap::Cancel(true))
            ImGui::CloseCurrentPopup();
         DialogParts::End();
      }

      // ---- collect diagnostics modal ----
      if (gShowDiagnosticsModal)
      {
         ImGui::OpenPopup(L("Collect diagnostics"));
         gShowDiagnosticsModal = false;
      }
      if (DialogParts::Begin(L("Collect diagnostics")))
      {
         static bool sIncludePatch = false;
         Ui::Claim(ImVec2(tok::stage_floating_spacer_w_sm, 0.0f));
         DialogParts::Title(T("Collect diagnostics"));
         DialogParts::Message(T("System info, logs, settings (home folder hidden) and recent crash reports go into one zip on your Desktop. Nothing is sent anywhere."));
         Ui::Spacer(Ui::Space::S2);
         if (gPatchPath.empty())
            Ui::BeginDisabled();
         FormParts::Switch(L("Include the open patch"), &sIncludePatch);
         if (gPatchPath.empty())
            Ui::EndDisabled();
         Ui::Spacer(Ui::Space::S2);
         const int pick = DialogParts::Buttons({ L("Collect"), L("Cancel") });
         if (pick == 0)
         {
            CollectDiagnostics(sIncludePatch && !gPatchPath.empty());
            ImGui::CloseCurrentPopup();
         }
         if (pick == 1 || Keymap::Cancel(true))
            ImGui::CloseCurrentPopup();
         DialogParts::End();
      }

      // ---- save with media modal ----
      // Shows exactly what will be copied before anything is touched; Save asks where.
      static std::vector<MediaCollect::Item> sMediaPlan;
      if (gShowSaveMediaModal)
      {
         Patch::Data preview = BuildPatchData();
         sMediaPlan = MediaCollect::Plan(preview, MediaCollect::MediaDirFor(gPatchPath));
         ImGui::OpenPopup(L("Save with media"));
         gShowSaveMediaModal = false;
      }
      if (DialogParts::Begin(L("Save with media")))
      {
         Ui::Claim(ImVec2(tok::stage_floating_spacer_w_lg, 0.0f));
         DialogParts::Title(T("Save with media"));
         DialogParts::Message(T("Copies every file this patch reads into a \"<name> media\" folder next to it, and saves the patch pointing there, so the two move together. The originals stay where they are."));
         Ui::Spacer(Ui::Space::S2);
         int copies = 0, twice = 0, missing = 0;
         for (const MediaCollect::Item& item : sMediaPlan)
         {
            copies += item.state == MediaCollect::State::Copy ? 1 : 0;
            twice += item.state == MediaCollect::State::Duplicate ? 1 : 0;
            missing += item.state == MediaCollect::State::Missing ? 1 : 0;
         }
         if (sMediaPlan.empty())
            DialogParts::Message(T("This patch reads no files. It will be saved on its own."));
         else
         {
            const float rowH = ImGui::GetTextLineHeightWithSpacing();
            LibraryParts::BeginWell("##media_list", std::min(tok::stage_floating_max, (float)sMediaPlan.size()) * rowH + tok::space_2 * tok::stage_floating_ratio);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImU32 textCol = ImGui::GetColorU32(ImGuiCol_Text);
            const ImU32 dimCol = ImGui::GetColorU32(ImGuiCol_TextDisabled);
            for (const MediaCollect::Item& item : sMediaPlan)
            {
               const ImVec2 p = ImGui::GetCursorScreenPos();
               const float w = Ui::AvailW();
               const size_t slash = item.source.find_last_of("/\\");
               const std::string name = slash == std::string::npos ? item.source : item.source.substr(slash + 1);
               const char* state = item.state == MediaCollect::State::Missing   ? T("missing")
                                   : item.state == MediaCollect::State::Duplicate ? T("used twice")
                                   : item.isFolder                                ? T("folder")
                                                                                  : T("copy");
               const ImU32 stateCol = item.state == MediaCollect::State::Missing ? tok::U32(tok::record) : dimCol;
               const float stateW = ImGui::CalcTextSize(state).x;
               dl->PushClipRect(p, ImVec2(p.x + w - stateW - tok::space_3, p.y + rowH), true);
               Surface::Text(dl, p, item.state == MediaCollect::State::Duplicate ? dimCol : textCol, name.c_str());
               dl->PopClipRect();
               Surface::Text(dl, ImVec2(p.x + w - stateW, p.y), stateCol, state);
               Ui::Claim(ImVec2(w, rowH));
               if (ImGui::IsItemHovered())
                  Tip::Show("%s", item.source.c_str());
            }
            LibraryParts::EndWell();
            Ui::Spacer(Ui::Space::S1);
            std::string summary = std::to_string(copies) + T(" to copy");
            if (twice > 0)
               summary += ", " + std::to_string(twice) + T(" used twice (copied once)");
            if (missing > 0)
               summary += ", " + std::to_string(missing) + T(" missing (kept as they are)");
            ImGui::TextDisabled("%s", summary.c_str());
         }
         Ui::Spacer(Ui::Space::S2);
         const int pick = DialogParts::Buttons({ L("Save..."), L("Cancel") });
         if (pick == 0)
         {
            ImGui::CloseCurrentPopup();
            SavePatchWithMediaInteractive();
         }
         if (pick == 1 || Keymap::Cancel(true))
            ImGui::CloseCurrentPopup();
         DialogParts::End();
      }

      // ---- check for updates modal ----
      if (gShowUpdateCheckModal)
      {
         ImGui::OpenPopup(L("Check for updates"));
         gShowUpdateCheckModal = false;
      }
      if (DialogParts::Begin(L("Check for updates")))
      {
         DialogParts::Title(T("Check for updates"));
         const UpdateCheck::Status status = UpdateCheck::GetStatus();
         char msg[256];
         switch (status)
         {
            case UpdateCheck::Status::Idle:
            case UpdateCheck::Status::Checking:
               // A few dots cycling off the clock so the dialog never looks frozen while the request is in flight.
               snprintf(msg, sizeof(msg), T("Checking for updates%.*s"), (int)(ImGui::GetTime() * tok::motion_rate_dots) % 4, "...");
               DialogParts::Message(msg);
               break;
            case UpdateCheck::Status::UpToDate:
               snprintf(msg, sizeof(msg), T("You're running the latest version (%s)."), INFINITE_VERSION_STRING);
               DialogParts::Message(msg);
               break;
            case UpdateCheck::Status::UpdateAvailable:
               snprintf(msg, sizeof(msg), T("Version %s is available (you have %s)."),
                        UpdateCheck::ResultVersion().c_str(), INFINITE_VERSION_STRING);
               DialogParts::Message(msg);
               break;
            case UpdateCheck::Status::Failed:
               ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + tok::stage_floating_text_wrap_local_pos_x);
               DialogParts::Message(UpdateCheck::LastError().c_str());
               ImGui::PopTextWrapPos();
               break;
         }

         if (status == UpdateCheck::Status::UpdateAvailable)
         {
            // Update in place when this copy can be replaced (one copy, so the OS never opens patches in an old one);
            // otherwise, or after a failed attempt, the download page as before.
            std::string whyNot;
            const SelfUpdate::Stage stage = SelfUpdate::GetStage();
            const bool inPlace = SelfUpdate::Available(whyNot);
            if (SelfUpdate::Working(stage))
            {
               // Each step by its own name: a finished download that is still being unpacked must not read "Downloading".
               if (stage == SelfUpdate::Stage::Downloading)
                  DialogParts::Progress(T("Downloading"), SelfUpdate::Progress());
               else
                  DialogParts::Progress(stage == SelfUpdate::Stage::Checking ? T("Checking") : T("Installing"), -1.0f);
               if (DialogParts::Buttons({ L("Hide") }) == 0)
                  ImGui::CloseCurrentPopup();
            }
            else if (stage == SelfUpdate::Stage::Ready)
            {
               DialogParts::Message(T("Ready. Infinite restarts on the new version."));
               const int pick = DialogParts::Buttons({ L("Later"), L("Restart to update") });
               if (pick == 1)
                  RestartToUpdate(fc.window);
               if (pick >= 0)
                  ImGui::CloseCurrentPopup();
            }
            else
            {
               ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + tok::stage_floating_text_wrap_local_pos_x);
               if (stage == SelfUpdate::Stage::Failed)
                  DialogParts::Message(SelfUpdate::LastError().c_str());
               else if (!inPlace)
                  DialogParts::Message(whyNot.c_str());
               ImGui::PopTextWrapPos();
               int pick = -1;
               bool byHand = false;
               if (stage == SelfUpdate::Stage::Failed && inPlace)
               {
                  const int chosen = DialogParts::Buttons({ L("Later"), L("Download by hand"), L("Try again") });
                  byHand = chosen == 1;
                  pick = chosen == 2 ? 1 : chosen == 0 ? 0 : -1;
               }
               else
               {
                  pick = DialogParts::Buttons({ L("Later"), inPlace ? L("Update now") : L("Download") });
                  byHand = pick == 1 && !inPlace;
               }
               if (byHand)
                  Platform::OpenExternalUrl(UpdateCheck::DownloadUrl());
               else if (pick == 1)
                  SelfUpdate::Start();
               if (pick == 0 || byHand)
                  ImGui::CloseCurrentPopup();
            }
         }
         else if (status == UpdateCheck::Status::Failed)
         {
            const int pick = DialogParts::Buttons({ L("Close"), L("Retry") });
            if (pick == 1)
               UpdateCheck::Start();
            else if (pick == 0)
               ImGui::CloseCurrentPopup();
         }
         else if (status == UpdateCheck::Status::UpToDate)
         {
            if (DialogParts::Buttons({ L("Close") }) == 0)
               ImGui::CloseCurrentPopup();
         }
         // Idle/Checking: no buttons yet, just wait for Poll() to land a result.
         DialogParts::End();
      }

      if (gShowAutosaveRecoveryModal)
      {
         ImGui::OpenPopup(L("Recover Autosave"));
         gShowAutosaveRecoveryModal = false;
      }
      if (DialogParts::Begin(L("Recover Autosave")))
      {
         DialogParts::Title(T("Infinite didn't close properly last time."));
         if (!gAutosaveRecoveryTimestamp.empty())
         {
            char msg[256];
            snprintf(msg, sizeof(msg), T("Your work from %s was saved automatically. Recover it to carry on, or discard it; your saved patch files are untouched."),
                     gAutosaveRecoveryTimestamp.c_str());
            DialogParts::Message(msg);
         }
         else
            DialogParts::Message(T("Your work was saved automatically. Recover it to carry on, or discard it; your saved patch files are untouched."));
         const int pick = DialogParts::Buttons({ L("Discard"), L("Recover") });
         if (pick == 0)
         {
            DiscardAutosave();
            const std::string marker = AutosaveMarkerPath();
            if (!marker.empty())
            {
               std::error_code ec;
               std::filesystem::remove(marker, ec);
            }
            ImGui::CloseCurrentPopup();
         }
         else if (pick == 1)
         {
            ApplyPatchData(gPendingRecoveryData);
            gArrangePatchGeneration++; // a new document, same as File > Open
            gUndoStack.clear();
            gRedoStack.clear();
            gPatchPath.clear();          // it is not the user's file - force Save As
            gPatchDirty = true;          // it is unsaved work, and should say so
            gPatchStatus = T("Recovered autosave. Save the project to keep it.");
            DiscardAutosave(); // a recovery that leaves the file behind offers itself again next launch
            ImGui::CloseCurrentPopup();
         }
         DialogParts::End();
      }

      // Keep the title bar in sync with the open document. GLFW has no
      // native "dirty dot" hook, so the bullet is just part of the string -
      // the same convention every other non-native-document-model app uses.
      {
         static std::string sLastTitle;
         std::string base = gPatchPath.empty()
            ? std::string("Untitled")
            : gPatchPath.substr(gPatchPath.find_last_of("/\\") + 1);
         // The version is in the title so anyone can see which copy is running: with an old copy still on disk,
         // double-clicking a patch can open that one, and its bugs look like the new version's.
         std::string title = (gPatchDirty ? std::string("\xE2\x80\xA2 ") : std::string()) +
            base + " \xE2\x80\x94 Infinite " INFINITE_VERSION_STRING;
         if (title != sLastTitle)
         {
            glfwSetWindowTitle(window, title.c_str());
            sLastTitle = title;
         }
      }

      // A node (e.g. SamplerNode::StartRecording/StopRecording) asked for a
      // topology rebuild outside the usual connect/disconnect/spawn/delete
      // actions - see AudioTopologyRequest.h for why it can't just call
      // RebuildAudioTopology() itself.
      if (AudioTopologyRequest::PendingRebuild())
      {
         AudioTopologyRequest::PendingRebuild() = false;
         RebuildAudioTopology();
      }

      // ---- apply modulation and expressions, then cook ----
      // Deliberately after the UI: the parameter registry is rebuilt every frame
      // while nodes draw, so every pointer here belongs to a node that still
      // exists. Cooking before the UI would mean writing through last frame's
      // pointers, which dangle the moment a node is deleted.
      // A node that cannot be bypassed never stays bypassed: covers a patch,
      // paste or undo snapshot saved before the rule existed, and a node
      // whose pin count grew past one (Mixer channels, Field pixel inputs).
      // Only nodes already flagged pay for the pin count.
      {
         bool clearedAudio = false;
         for (GraphNode& gn : gNodes)
         {
            if (!gn.node->bypassed || CanBypass(gn))
               continue;
            gn.node->bypassed = false;
            if (dynamic_cast<IAudioSource*>(gn.node.get()) != nullptr ||
                dynamic_cast<INoteSource*>(gn.node.get()) != nullptr)
               clearedAudio = true;
         }
         if (clearedAudio)
            RebuildAudioTopology();
      }

      {
         ConditionalStageTimer timerModulation(benchStagesCpuSample ? &sStageModulation : nullptr, Bench::FrameTail::kModulation);
         Bench::ConditionalGpuStageTimer timerModulationGpu(benchStagesSample ? &sGpuTimerRing : nullptr, "modulation", frameId);
         if (!sBenchB3ProbePaused)
         {
            UpdateParamMidiLearn();
            DrawParamMidiLearnBanner();
            ApplyModulationAndPalette(frameId, true);
         }
      }

      {
         ConditionalStageTimer timerCook(benchStagesCpuSample ? &sStageCook : nullptr, Bench::FrameTail::kCook);
         Bench::ConditionalGpuStageTimer timerCookGpu(benchStagesSample && !benchGpuPerNode ? &sGpuTimerRing : nullptr, "cook", frameId);
         Bench::NodeGpuRing() = benchStagesSample && benchGpuPerNode ? &sGpuTimerRing : nullptr;
         for (GraphNode& gn : gNodes)
         {
            if (gn.node->bypassed)
            {
               if (auto* syphonOut = dynamic_cast<SyphonOutNode*>(gn.node.get()))
                  syphonOut->Withdraw();
               else if (auto* ndiOut = dynamic_cast<NdiOutNode*>(gn.node.get()))
                  ndiOut->Withdraw();
               continue;
            }
            if (dynamic_cast<OutputNode*>(gn.node.get()) != nullptr ||
                dynamic_cast<SyphonOutNode*>(gn.node.get()) != nullptr ||
                dynamic_cast<NdiOutNode*>(gn.node.get()) != nullptr ||
                dynamic_cast<OscSendNode*>(gn.node.get()) != nullptr)
            {
               CookProbe::Scope probe(gn.node.get());
               gn.node->CookIfNeeded(frameId);
            }
         }
         Bench::NodeGpuRing() = nullptr;
      }

      if (isBenchB3 && sBenchB3PendingInputInjectFrame >= 0)
      {
         if (auto* outGn = FindNodeByIndex(sBenchB3OutputIdx))
         {
            if (auto* outNode = dynamic_cast<OutputNode*>(outGn->node.get()))
            {
               if (outNode->Input().Revision() != sBenchB3RevBeforeInject)
               {
                  const int latencyFrames = frameId - sBenchB3PendingInputInjectFrame + 1;
                  sBenchB3InputToPhotonFrames.Push((double)latencyFrames);
                  sBenchB3PendingInputInjectFrame = -1;
                  sBenchB3ProbePaused = false;
               }
               else if (frameId - sBenchB3PendingInputInjectFrame >= 5)
               {
                  sBenchB3PendingInputInjectFrame = -1;
                  sBenchB3ProbePaused = false;
               }
            }
         }
      }
      if (getenv("INFINITE_SHOWCASE") != nullptr && frameId == 1)
      {
         for (const ParamRef& ref : Modulation::Instance().FrameParams())
         {
            if (ref.nodeIndex == gNodes[1].index && ref.name == "Amount")
               Modulation::Instance().Bind(ref.nodeIndex, ref.paramIndex, gNodes[5].index);
         }
      }

      // Modulation-heavy binding half of INFINITE_MIXEDSTRESSTEST - see the
      // setup half above (before the main loop starts). Deferred to
      // frameId==1, after this frame's own UI draw has registered every
      // spawned node's params with Modulation's FrameParams(); binding here
      // takes effect starting next frame, same as INFINITE_SHOWCASE above.
      // LFO count scales with `scale`; "channels" is skipped so modulating
      // it can't shrink Mixer's slot count out from under the audio rack
      // wired above, and each LFO's own params are skipped so a later LFO
      // never gets bound to modulate an earlier LFO.
      FrameTest_MIXEDSTRESSTEST_2(frameId, window);

      if (getenv("INFINITE_MACROTEST") != nullptr)
      {
         auto& mod = Modulation::Instance();
         if (gNodes.size() < 3)
         {
            printf("MACROTEST fixture missing (%zu nodes)\n", gNodes.size());
            glfwSetWindowShouldClose(window, GLFW_TRUE);
            return 1;
         }
         auto* xy = static_cast<MacroXYNode*>(gNodes[2].node.get());
         auto* sh = static_cast<ShapeNode*>(gNodes[0].node.get());
         if (frameId == 2)
         {
            int sizeParam = -1, rotParam = -1;
            for (const ParamRef& ref : mod.FrameParams())
            {
               if (ref.nodeIndex != gNodes[0].index) continue;
               if (ref.name == "size x") sizeParam = ref.paramIndex;
               if (ref.name == "rotation") rotParam = ref.paramIndex;
            }
            // X drives size, Y drives rotation - one pad, two destinations
            printf("sizeParam=%d rotParam=%d node0=%d node2=%d frameParams=%zu\n",
                   sizeParam, rotParam, gNodes[0].index, gNodes[2].index, mod.FrameParams().size());
            mod.Bind(gNodes[0].index, sizeParam, gNodes[2].index, 0);
            mod.Bind(gNodes[0].index, rotParam, gNodes[2].index, 1);
            printf("isModulated(size)=%d isModulated(rot)=%d\n",
                   (int)mod.IsModulated(gNodes[0].index, sizeParam),
                   (int)mod.IsModulated(gNodes[0].index, rotParam));
            xy->padX = 0.25f;
            xy->padY = 0.75f;
            printf("bound X->size Y->rotation\n");
         }
         if (frameId == 5)
         {
            // "size x" is a ModSlider over 0.01f..1.0f (see DrawShapeBody);
            // the expectation must be derived from that same span, not from a
            // hardcoded max that silently goes stale when the slider widens.
            printf("padX=%.2f -> size=%.4f (expect %.4f)\n", xy->padX, sh->sizeX, 0.01f + 0.99f * 0.25f);
            printf("padY=%.2f -> rotation=%.4f (expect %.4f)\n", xy->padY, sh->rotation, -180.0f + 360.0f * 0.75f);
            xy->padX = 0.9f; xy->padY = 0.1f;
         }
         if (frameId == 8)
         {
            printf("after move: size=%.4f rotation=%.4f  %s\n", sh->sizeX, sh->rotation,
                   (std::fabs(sh->sizeX - (0.01f + 0.99f * 0.9f)) < 0.01f &&
                    std::fabs(sh->rotation - (-180.0f + 360.0f * 0.1f)) < 3.0f)
                      ? "INDEPENDENT OUTPUTS OK" : "MISMATCH");
            glfwSetWindowShouldClose(window, GLFW_TRUE);
         }
      }

      FrameTest_HIDETEST_2(frameId, window);

      FrameTest_MODTEST(frameId, window);

      FrameTest_MODBOUNDSTEST(frameId, window);

      // MPC modulation stability (spec 11): a binding on one pad's param must
      // keep driving THAT pad and only that pad when another pad is selected,
      // and must survive save/load. Every pad's every param has a fixed
      // address (MpcNode::ParamId / the per-pad mode label), independent of
      // the selected pad.
      FrameTest_MPCMODTEST(frameId, window);
      FrameTest_VOICEMODFRAMETEST(frameId, window);

      FrameTest_LOOPERTRIGTEST(frameId, window);

      FrameTest_MIDILEARNTEST(frameId, window);

      if (getenv("INFINITE_MODMATRIXGEOM") != nullptr)
      {
         // The matrix pads itself out with empty rows so its horizontal
         // grid lines reach the bottom of the panel. That padding must be
         // computed in scroll-invariant coordinates: a screen-space target
         // grew the table by one row per scroll step, so the scroll range
         // extended every time the user reached the bottom and the table
         // scrolled without end. The probe above pins scroll to the bottom
         // every frame, so an offset-dependent count shows up here as a
         // row count (and scroll range) that keeps climbing.
         //
         // Needs one bound link: DrawModMatrixTable shows "No active
         // modulations" and skips BeginTable entirely with none, which
         // would make the checks below trivially pass without ever
         // exercising the fill loop.
         static int sidesParam = -1;
         Modulation& mod = Modulation::Instance();
         if (frameId == 1)
         {
            for (const ParamRef& ref : mod.FrameParams())
               if (ref.nodeIndex == gNodes[0].index && ref.name == "sides")
                  sidesParam = ref.paramIndex;
            mod.Bind(gNodes[0].index, sidesParam, gNodes[2].index);
         }
         static int firstRows = -1;
         static bool drifted = false;
         if (gModMatrixFillRows >= 0)
         {
            if (firstRows < 0 && frameId > 3)
               firstRows = gModMatrixFillRows;
            else if (firstRows >= 0 && gModMatrixFillRows != firstRows)
               drifted = true;
         }
         if (frameId == 24)
         {
            // The guard is against UNBOUNDED growth: a row count that climbs with each scroll step
            // (the infinite-scroll bug). The filler is bounded and offset-independent, but it can
            // overshoot the panel by up to 1 px (the last ruled row is sized from the measured
            // rows, not the final one), so the scroll range may be 1.0 px and no more.
            const bool ok = !drifted && firstRows > 0 && gModMatrixScrollMax <= 1.0f;
            printf("modmatrix geom (fill stable under scroll) rows=%d firstRows=%d "
                   "drifted=%d scrollMax=%.1f  %s\n",
                   gModMatrixFillRows, firstRows, (int)drifted, gModMatrixScrollMax,
                   ok ? "OK" : "- BUG");
            printf("%s\n", ok ? "MOD MATRIX GEOM OK" : "SUSPECT");
         }
      }

      // A Shift-drag recording is session state, not patch content - so undo
      // has to carry it by hand (see UndoEntry/RemapGestures). Three things
      // can silently break at once and none of them is visible without a
      // fixture: the recording surviving an undo that predates it, the undo
      // *not* restoring it on redo, and - because ApplyPatchData respawns
      // every node with a fresh index - the restored recording landing on the
      // wrong index. This drives the real GestureRecorder API in the real
      // frame order and checks all three.
      FrameTest_GESTUREUNDOTEST(frameId, window);

      // Every time-based animation source must advance on offline Transport
      // time during a render, exactly once per rendered frame, whatever the
      // wall clock does. One Shape carries an LFO binding (size x), a time
      // expression (size y) and a gesture loop (rotation). The same range is
      // swept offline twice at 30 fps and once at 60 fps, the way the Render
      // Now pump does it (variable-size batches of frames per UI frame, the
      // live gesture clock advancing by a random wall dt between batches),
      // then once from a 2.5 s start. Before the gesture clock followed
      // Transport offline, rotation stair-stepped on the wall dt and the
      // two 30 fps runs disagreed.
         return -1;
}
}
