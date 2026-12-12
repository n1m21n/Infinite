// Infinite's own file browser, for Linux desktops where no other picker can open.
//
// Platform::LinuxDialog::Run tries the desktop's file chooser portal, then a graphical helper
// (zenity, kdialog, ...). With neither (an XFCE or window-manager-only setup without
// xdg-desktop-portal-gtk or zenity), it starts this: the same executable, run as
//    Infinite --file-picker <open|many|save|folder> <title> <start> <filter name> [pattern...] [--parent x11:<id>]
// which opens one small window with a file list and prints the chosen paths, one per line, on stdout.
// Exit status: 0 chosen, 1 cancelled, 2 no window could open.
//
// A separate process keeps the callers simple: every dialog in Infinite is a blocking call that
// returns a path, often made from inside an ImGui frame, where a second picker frame can't run.
// A child process blocks the same way zenity does, from any thread.
//
// The rules (listing, selection, what Open and Save do) live in FilePickerModel; this file draws them with
// Infinite's own parts, in Infinite's theme, fonts and language.

#include "app/FilePickerProcess.h"

#if defined(__linux__)

#include "app/FilePickerModel.h"
#include "app/AppShared.h"
#include "app/frame/FrameCtx.h"
#include "app/ui/design/Keymap.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiScope.h"
#include "app/ui/design/Glyphs.gen.h"
#include "app/ui/design/components/ActionButton.h"
#include "app/ui/design/components/DialogParts.h"
#include "app/ui/design/components/Divider.h"
#include "app/ui/design/components/EmptyState.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/ui/design/components/FormParts.h"
#include "app/ui/design/components/ListRow.h"
#include "app/ui/design/components/PanelFrame.h"
#include "core/CategoryColors.h"
#include "core/I18n.h"

#include <GLFW/glfw3.h>
#include "imgui_internal.h" // GImGui->InputEventsQueue: draw until queued input is handled
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#include <dlfcn.h>

extern "C" unsigned long glfwGetX11Window(GLFWwindow* window);
extern "C" void* glfwGetX11Display(void);

namespace app
{
   namespace
   {
      namespace FP = FilePicker;

      struct View
      {
         FP::State s;
         std::string folderEdit; // the path field, as typed
         bool done = false;
         bool cancelled = false;
         bool askReplace = false;
         int askFrame = -1;      // the frame the replace question opened: the Enter that asked doesn't answer it
         bool focusName = false; // Save: put the keyboard back in the name field
      };

      const char* ConfirmLabel(const FP::State& s)
      {
         switch (s.kind)
         {
            case FP::Kind::Save: return L("Save");
            case FP::Kind::Folder: return L("Choose");
            default: return L("Open");
         }
      }

      const char* ProblemText(FP::Problem p)
      {
         switch (p)
         {
            case FP::Problem::CantOpen: return T("This folder can't be opened.");
            case FP::Problem::NoSuchFolder: return T("That folder doesn't exist.");
            default: return nullptr;
         }
      }

      void Go(View& v, const std::string& folder)
      {
         if (FP::Load(v.s, folder))
            v.folderEdit = v.s.folder;
      }

      void Answer(View& v, bool replace)
      {
         switch (FP::Confirm(v.s, replace))
         {
            case FP::Step::Done: v.done = true; break;
            case FP::Step::AskReplace:
               v.askReplace = true;
               v.askFrame = ImGui::GetFrameCount();
               break;
            case FP::Step::Stay: v.folderEdit = v.s.folder; break;
         }
      }

      // Up, then the folder on screen, editable (Enter opens what was typed).
      void PathBar(View& v)
      {
         {
            Ui::Disabled off(v.s.folder == "/");
            if (ActionButton::Draw(L("Up"), ImVec2(0.0f, 0.0f), ActionButton::Kind::Plain, IconsInfinite::ChevronUp))
               Go(v, FP::ParentOf(v.s.folder));
         }
         Ui::SameRow(Ui::Space::S2);
         Ui::FillNext();
         if (FieldWell::InputText("##folder", &v.folderEdit, ImGuiInputTextFlags_EnterReturnsTrue))
            Go(v, v.folderEdit);
      }

      void PlacesCard(View& v, float h)
      {
         PanelFrame::BeginCard("##places", ImVec2(tok::file_picker_places_w, h));
         const float rowH = ImGui::GetFrameHeight();
         for (const FP::Place& p : FP::Places())
            if (ListRow::Row(p.path.c_str(), T(p.label), p.path == v.s.folder, false, rowH))
               Go(v, p.path);
         Divider::Rule();
         if (FormParts::Check(L("Hidden files"), &v.s.showHidden))
            FP::Reload(v.s);
         if (!v.s.patterns.empty() && v.s.kind != FP::Kind::Folder && FormParts::Check(L("All file types"), &v.s.allFiles))
            FP::Reload(v.s);
         PanelFrame::EndCard();
      }

      void ListCard(View& v, float h)
      {
         PanelFrame::BeginCard("##files", ImVec2(Ui::AvailW(), h));
         const float rowH = ImGui::GetFrameHeight();
         const ImGuiIO& io = ImGui::GetIO();
         std::string enter; // a double-clicked folder, opened after the loop
         bool pick = false; // a double-clicked file
         for (size_t i = 0; i < v.s.entries.size(); i++)
         {
            const FP::Entry& e = v.s.entries[i];
            const std::string text = e.dir ? std::string(IconsInfinite::Folder) + " " + e.name : e.name;
            ImGui::PushID((int)i);
            if (ListRow::Row("##row", text.c_str(), v.s.selected[i], false, rowH))
               FP::Click(v.s, i, io.KeyCtrl, io.KeyShift);
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            {
               if (e.dir)
                  enter = FP::Join(v.s.folder, e.name);
               else if (v.s.kind != FP::Kind::Folder)
                  pick = true;
            }
            ImGui::PopID();
         }
         if (v.s.entries.empty() && v.s.problem == FP::Problem::None)
            EmptyState::DrawInWindow(v.s.kind == FP::Kind::Folder ? T("No folders here") : T("Nothing here of this type"));
         PanelFrame::EndCard();
         if (!enter.empty())
            Go(v, enter);
         else if (pick)
            Answer(v, false);
      }

      void NameRow(View& v)
      {
         static char buf[PATH_MAX];
         std::snprintf(buf, sizeof(buf), "%s", v.s.fileName.c_str());
         ImGui::AlignTextToFramePadding();
         ImGui::TextUnformatted(T("Name"));
         Ui::SameRow(Ui::Space::S2);
         if (v.focusName)
         {
            v.focusName = false;
            ImGui::SetWindowFocus();
         }
         const bool enter = DialogParts::TextField("##name", "", buf, sizeof(buf), Ui::AvailW());
         v.s.fileName = buf;
         if (enter)
            Answer(v, false);
      }

      void ReplaceQuestion(View& v)
      {
         if (v.askReplace)
            ImGui::OpenPopup("##replace");
         if (!DialogParts::Begin("##replace"))
            return;
         const bool fresh = ImGui::GetFrameCount() == v.askFrame;
         DialogParts::Title(T("Replace the existing file?"));
         const std::string name = std::filesystem::path(FP::SavePath(v.s)).filename().string();
         DialogParts::Message(name.c_str());
         const int b = DialogParts::Buttons({ L("Cancel"), L("Replace") });
         if (b == 1 || (!fresh && Keymap::Confirm(false)))
         {
            ImGui::CloseCurrentPopup();
            v.askReplace = false;
            Answer(v, true);
         }
         else if (b == 0 || (!fresh && Keymap::Cancel(false)))
         {
            ImGui::CloseCurrentPopup();
            v.askReplace = false;
            v.focusName = true; // back to the name, to type another
         }
         DialogParts::End();
      }

      void Frame(View& v)
      {
         const ImGuiViewport* vp = ImGui::GetMainViewport();
         ImGui::SetNextWindowPos(vp->WorkPos);
         ImGui::SetNextWindowSize(vp->WorkSize);
         ImGui::Begin("##picker", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                               ImGuiWindowFlags_NoBringToFrontOnFocus);
         PathBar(v);

         // The footer: an optional problem line, the name row when saving, and the button row.
         const float rowPitch = ImGui::GetFrameHeightWithSpacing();
         int footerRows = 1;
         if (v.s.problem != FP::Problem::None)
            footerRows++;
         if (v.s.kind == FP::Kind::Save)
            footerRows++;
         const float bodyH = Ui::AvailH() - rowPitch * footerRows - Ui::Px(Ui::Space::S2);

         PlacesCard(v, bodyH);
         Ui::SameRow(Ui::Space::S2);
         ListCard(v, bodyH);

         if (const char* problem = ProblemText(v.s.problem))
         {
            Ui::PushTextTone(tok::Role(tok::col::text_warn));
            ImGui::TextUnformatted(problem);
            ImGui::PopStyleColor();
         }
         if (v.s.kind == FP::Kind::Save)
            NameRow(v);

         // The filter on the left, Cancel and Open / Save / Choose on the right.
         if (!v.s.filterName.empty() && v.s.kind != FP::Kind::Folder)
         {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", v.s.allFiles ? T("All files") : v.s.filterName.c_str());
            Ui::SameRow();
         }
         int b = -1;
         {
            Ui::Disabled off(!FP::CanConfirm(v.s));
            b = DialogParts::Buttons({ L("Cancel"), ConfirmLabel(v.s) });
         }
         // Enter in the name field answers through NameRow; elsewhere it confirms the selection.
         const bool typing = ImGui::GetIO().WantTextInput;
         if (!v.askReplace)
         {
            if (b == 0 || Keymap::Cancel(false))
            {
               v.cancelled = true;
               v.done = true;
            }
            else if ((b == 1 || (!typing && Keymap::Confirm(false))) && FP::CanConfirm(v.s))
               Answer(v, false);
         }
         ReplaceQuestion(v);
         ImGui::End();
      }

      // Keep the picker above Infinite's window (a transient window stays on top of its parent and
      // opens centred over it), through the Xlib that GLFW already loaded.
      void SetTransientFor(GLFWwindow* window, const std::string& parent)
      {
         const char* prefix = "x11:";
         if (parent.rfind(prefix, 0) != 0 || glfwGetPlatform() != GLFW_PLATFORM_X11)
            return;
         const unsigned long parentId = std::strtoul(parent.c_str() + std::strlen(prefix), nullptr, 16);
         void* x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_NOLOAD);
         if (!x11 || parentId == 0)
            return;
         using SetHint = int (*)(void*, unsigned long, unsigned long);
         if (auto set = (SetHint)dlsym(x11, "XSetTransientForHint"))
            set(glfwGetX11Display(), glfwGetX11Window(window), parentId);
      }

      // Draw one frame: input, the picker, the swap.
      void DrawFrame(GLFWwindow* window, View& v)
      {
         ImGui_ImplOpenGL3_NewFrame();
         ImGui_ImplGlfw_NewFrame();
         ImGui::NewFrame();
         Frame(v);
         ImGui::Render();
         int w = 0, h = 0;
         glfwGetFramebufferSize(window, &w, &h);
         glViewport(0, 0, w, h);
         const ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
         glClearColor(bg.x, bg.y, bg.z, 1.0f);
         glClear(GL_COLOR_BUFFER_BIT);
         ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
         glfwSwapBuffers(window);
      }
   }

   int RunFilePickerProcess(int argc, char** argv)
   {
      View v;
      if (!FP::Start(v.s, argc, argv))
         return 2;
      v.folderEdit = v.s.folder;

      if (!glfwInit())
         return 2;
      glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
      glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
      glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
      glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
      glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
      glfwWindowHint(GLFW_FLOATING, GLFW_TRUE); // above Infinite's window, which stays blocked until this answers
      GLFWwindow* window = glfwCreateWindow(820, 520, v.s.title.empty() ? "Infinite" : v.s.title.c_str(), nullptr, nullptr);
      if (!window)
      {
         glfwTerminate();
         return 2;
      }
      SetTransientFor(window, v.s.parent);
      glfwMakeContextCurrent(window);
      glfwSwapInterval(1);
      if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress))
      {
         glfwDestroyWindow(window);
         glfwTerminate();
         return 2;
      }

      // The same look as Infinite's window: saved theme, language, UI scale and fonts.
      IMGUI_CHECKVERSION();
      ImGui::CreateContext();
      ImGuiIO& io = ImGui::GetIO();
      io.IniFilename = nullptr;
      io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
      CategoryColors::LoadPreference();
      RequestInterfaceLanguage();
      ApplyUiScale(window, false);
      ApplyBaseStyle();
      ImGui_ImplGlfw_InitForOpenGL(window, true);
      ImGui_ImplOpenGL3_Init("#version 150");
      ApplyTheme();
      glfwFocusWindow(window);

      // Sleep between events, but draw at the display's rate while input is being handled: ImGui
      // takes queued clicks one per frame, and a double-click only counts when its second click
      // lands within a third of a second of the first.
      int eagerFrames = 2;
      while (!v.done)
      {
         if (eagerFrames > 0 || GImGui->InputEventsQueue.Size > 0)
         {
            glfwPollEvents();
            eagerFrames--;
         }
         else
            glfwWaitEventsTimeout(0.5);
         if (GImGui->InputEventsQueue.Size > 0)
            eagerFrames = 3;
         if (glfwWindowShouldClose(window))
         {
            v.cancelled = true;
            break;
         }
         DrawFrame(window, v);
      }

      ImGui_ImplOpenGL3_Shutdown();
      ImGui_ImplGlfw_Shutdown();
      ImGui::DestroyContext();
      glfwDestroyWindow(window);
      glfwTerminate();

      if (v.cancelled || v.s.result.empty())
         return 1;
      for (const std::string& path : v.s.result)
         std::printf("%s\n", path.c_str());
      std::fflush(stdout);
      return 0;
   }
}

#else

namespace app
{
   int RunFilePickerProcess(int, char**) { return 2; }
}

#endif
