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

#include "app/FilePickerProcess.h"

#if defined(__linux__)

#include "core/gl3.h"
#include <GLFW/glfw3.h>
#include "imgui.h"
#include "imgui_internal.h" // GImGui->InputEventsQueue: draw until queued input is handled
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "imgui_stdlib.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>
#include <dlfcn.h>
#include <fnmatch.h>

extern "C" unsigned long glfwGetX11Window(GLFWwindow* window);
extern "C" void* glfwGetX11Display(void);

namespace app
{
   std::string BundledResourcePath(const char* relPath);

   namespace
   {
      namespace fs = std::filesystem;

      enum class PickKind
      {
         Open,
         Many,
         Save,
         Folder
      };

      struct Entry
      {
         std::string name;
         bool dir = false;
         bool matches = true; // passes the file type filter (folders always do)
         uintmax_t size = 0;
         std::time_t modified = 0;
      };

      struct Picker
      {
         PickKind kind = PickKind::Open;
         std::string title;
         std::string filterName;
         std::vector<std::string> patterns;
         std::string folder;
         std::string folderEdit;
         std::string fileName; // Save: the name field
         std::vector<Entry> entries;
         std::vector<bool> selected;
         int anchor = -1;      // shift-click range start
         bool showHidden = false;
         bool allFiles = false;
         std::string error;
         std::vector<std::string> result;
         bool done = false;
         bool cancelled = false;
         bool askOverwrite = false;
         int askFrame = 0; // the frame that asked, whose Enter press must not also answer
         bool focusName = true;
      };

      std::string Lower(std::string s)
      {
         for (char& c : s)
            c = (char)std::tolower((unsigned char)c);
         return s;
      }

      bool MatchesFilter(const Picker& p, const std::string& name)
      {
         if (p.allFiles || p.patterns.empty())
            return true;
         const std::string lower = Lower(name);
         for (const std::string& pat : p.patterns)
            if (pat == "*" || fnmatch(Lower(pat).c_str(), lower.c_str(), 0) == 0)
               return true;
         return false;
      }

      void Load(Picker& p, const std::string& folder)
      {
         std::error_code ec;
         fs::path dir = fs::path(folder).lexically_normal();
         std::string text = dir.string();
         while (text.size() > 1 && text.back() == '/')
            text.pop_back();
         if (!fs::is_directory(text, ec))
         {
            p.error = "Can't open " + text;
            return;
         }
         std::vector<Entry> list;
         for (fs::directory_iterator it(text, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
         {
            Entry e;
            e.name = it->path().filename().string();
            if (e.name.empty() || (!p.showHidden && e.name[0] == '.'))
               continue;
            std::error_code ec2;
            e.dir = it->is_directory(ec2);
            if (!e.dir)
            {
               e.size = it->file_size(ec2);
               e.matches = MatchesFilter(p, e.name);
               if (p.kind == PickKind::Folder)
                  e.matches = false;
            }
            const auto t = it->last_write_time(ec2);
            if (!ec2)
               e.modified = std::chrono::system_clock::to_time_t(
                  std::chrono::time_point_cast<std::chrono::system_clock::duration>(t - fs::file_time_type::clock::now() + std::chrono::system_clock::now()));
            if (!e.dir && !e.matches && p.kind != PickKind::Folder)
               continue; // files of another type stay out of the list, as in the desktop pickers
            list.push_back(std::move(e));
         }
         if (ec && list.empty())
         {
            p.error = "Can't read " + text + ": " + ec.message();
            return;
         }
         std::sort(list.begin(), list.end(), [](const Entry& a, const Entry& b) {
            if (a.dir != b.dir)
               return a.dir;
            return Lower(a.name) < Lower(b.name);
         });
         p.error.clear();
         p.folder = text;
         p.folderEdit = text;
         p.entries = std::move(list);
         p.selected.assign(p.entries.size(), false);
         p.anchor = -1;
      }

      std::string Join(const std::string& folder, const std::string& name)
      {
         return folder == "/" ? "/" + name : folder + "/" + name;
      }

      std::string SizeText(uintmax_t bytes)
      {
         char buf[32];
         if (bytes < 1024)
            std::snprintf(buf, sizeof buf, "%ju B", bytes);
         else if (bytes < 1024 * 1024)
            std::snprintf(buf, sizeof buf, "%.1f KB", bytes / 1024.0);
         else if (bytes < 1024ull * 1024 * 1024)
            std::snprintf(buf, sizeof buf, "%.1f MB", bytes / (1024.0 * 1024.0));
         else
            std::snprintf(buf, sizeof buf, "%.1f GB", bytes / (1024.0 * 1024.0 * 1024.0));
         return buf;
      }

      std::string DateText(std::time_t t)
      {
         if (t == 0)
            return "";
         std::tm tm {};
         localtime_r(&t, &tm);
         char buf[32];
         std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", &tm);
         return buf;
      }

      // Save: the typed name, with the filter's extension added when it has none of them.
      std::string SavePath(const Picker& p)
      {
         std::string name = p.fileName;
         while (!name.empty() && name.back() == ' ')
            name.pop_back();
         if (name.empty())
            return {};
         std::string path = name[0] == '/' ? name : Join(p.folder, name);
         if (!p.patterns.empty() && !MatchesFilter(p, fs::path(path).filename().string()))
         {
            const std::string& first = p.patterns[0];
            if (first.size() > 2 && first[0] == '*' && first[1] == '.')
               path += first.substr(1);
         }
         return path;
      }

      void Confirm(Picker& p)
      {
         std::error_code ec;
         switch (p.kind)
         {
            case PickKind::Save:
            {
               const std::string path = SavePath(p);
               if (path.empty())
                  return;
               if (fs::is_directory(path, ec))
               {
                  Load(p, path);
                  p.fileName.clear();
                  return;
               }
               if (!fs::is_directory(fs::path(path).parent_path(), ec))
               {
                  p.error = "That folder doesn't exist.";
                  return;
               }
               if (fs::exists(path, ec) && !p.askOverwrite)
               {
                  p.askOverwrite = true;
                  p.askFrame = ImGui::GetFrameCount();
                  return;
               }
               p.result = { path };
               p.done = true;
               return;
            }
            case PickKind::Folder:
            {
               // A selected subfolder, else the folder on screen.
               for (size_t i = 0; i < p.entries.size(); i++)
                  if (p.selected[i] && p.entries[i].dir)
                  {
                     p.result = { Join(p.folder, p.entries[i].name) };
                     p.done = true;
                     return;
                  }
               p.result = { p.folder };
               p.done = true;
               return;
            }
            default:
            {
               std::vector<std::string> picked;
               for (size_t i = 0; i < p.entries.size(); i++)
                  if (p.selected[i] && !p.entries[i].dir)
                     picked.push_back(Join(p.folder, p.entries[i].name));
               if (picked.empty())
               {
                  // One selected folder: open it, like a double-click.
                  for (size_t i = 0; i < p.entries.size(); i++)
                     if (p.selected[i] && p.entries[i].dir)
                     {
                        Load(p, Join(p.folder, p.entries[i].name));
                        return;
                     }
                  return;
               }
               if (p.kind == PickKind::Open)
                  picked.resize(1);
               p.result = std::move(picked);
               p.done = true;
               return;
            }
         }
      }

      bool CanConfirm(const Picker& p)
      {
         if (p.kind == PickKind::Save)
            return !SavePath(p).empty();
         if (p.kind == PickKind::Folder)
            return !p.folder.empty();
         for (size_t i = 0; i < p.entries.size(); i++)
            if (p.selected[i])
               return true;
         return false;
      }

      const char* ConfirmLabel(const Picker& p)
      {
         switch (p.kind)
         {
            case PickKind::Save: return "Save";
            case PickKind::Folder: return "Choose Folder";
            default: return "Open";
         }
      }

      void Place(Picker& p, const char* label, const std::string& path)
      {
         std::error_code ec;
         if (path.empty() || !fs::is_directory(path, ec))
            return;
         const bool here = p.folder == path;
         if (ImGui::Selectable(label, here))
            Load(p, path);
         if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", path.c_str());
      }

      void Frame(Picker& p)
      {
         const ImGuiViewport* vp = ImGui::GetMainViewport();
         ImGui::SetNextWindowPos(vp->WorkPos);
         ImGui::SetNextWindowSize(vp->WorkSize);
         ImGui::Begin("##picker", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                               ImGuiWindowFlags_NoBringToFrontOnFocus);
         const float rowH = ImGui::GetFrameHeight();
         const ImGuiStyle& style = ImGui::GetStyle();

         // Path bar: up, then the folder, editable.
         {
            ImGui::BeginDisabled(p.folder == "/");
            if (ImGui::Button("Up") || (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Backspace)))
               Load(p, fs::path(p.folder).parent_path().string());
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-1);
            if (ImGui::InputText("##folder", &p.folderEdit, ImGuiInputTextFlags_EnterReturnsTrue))
            {
               std::string typed = p.folderEdit;
               if (!typed.empty() && typed[0] == '~')
                  if (const char* home = std::getenv("HOME"))
                     typed = std::string(home) + typed.substr(1);
               Load(p, typed);
            }
         }

         const float footer = rowH * (p.kind == PickKind::Save ? 2.0f : 1.0f) + style.ItemSpacing.y * 3 + (p.error.empty() ? 0.0f : rowH);
         const float bodyH = ImGui::GetContentRegionAvail().y - footer;

         // Places.
         ImGui::BeginChild("##places", ImVec2(ImGui::GetFontSize() * 11.0f, bodyH), ImGuiChildFlags_Borders);
         {
            const char* home = std::getenv("HOME");
            const std::string h = home ? home : "";
            Place(p, "Home", h);
            Place(p, "Desktop", h.empty() ? "" : h + "/Desktop");
            Place(p, "Documents", h.empty() ? "" : h + "/Documents");
            Place(p, "Music", h.empty() ? "" : h + "/Music");
            Place(p, "Downloads", h.empty() ? "" : h + "/Downloads");
            Place(p, "Computer", "/");
            ImGui::Separator();
            if (ImGui::Checkbox("Hidden files", &p.showHidden))
               Load(p, p.folder);
            if (!p.patterns.empty() && p.kind != PickKind::Folder && ImGui::Checkbox("All file types", &p.allFiles))
               Load(p, p.folder);
         }
         ImGui::EndChild();
         ImGui::SameLine();

         // The list.
         ImGui::BeginChild("##list", ImVec2(0, bodyH), ImGuiChildFlags_Borders);
         if (ImGui::BeginTable("##files", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp))
         {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 4.0f);
            ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("Modified", ImGuiTableColumnFlags_WidthStretch, 1.6f);
            ImGui::TableHeadersRow();
            std::string enter; // a double-clicked folder, loaded after the loop
            for (size_t i = 0; i < p.entries.size(); i++)
            {
               const Entry& e = p.entries[i];
               ImGui::TableNextRow();
               ImGui::TableNextColumn();
               ImGui::PushID((int)i);
               const std::string label = e.dir ? e.name + "/" : e.name;
               ImGui::BeginDisabled(!e.dir && !e.matches);
               if (ImGui::Selectable(label.c_str(), p.selected[i], ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick))
               {
                  const ImGuiIO& io = ImGui::GetIO();
                  if (p.kind == PickKind::Many && io.KeyShift && p.anchor >= 0)
                  {
                     const size_t a = (size_t)std::min<int>(p.anchor, (int)i), b = (size_t)std::max<int>(p.anchor, (int)i);
                     for (size_t k = 0; k < p.selected.size(); k++)
                        p.selected[k] = k >= a && k <= b && !p.entries[k].dir;
                  }
                  else if (p.kind == PickKind::Many && io.KeyCtrl)
                  {
                     p.selected[i] = !p.selected[i];
                     p.anchor = (int)i;
                  }
                  else
                  {
                     p.selected.assign(p.selected.size(), false);
                     p.selected[i] = true;
                     p.anchor = (int)i;
                  }
                  if (p.kind == PickKind::Save && !e.dir)
                     p.fileName = e.name;
                  if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                  {
                     if (e.dir)
                        enter = Join(p.folder, e.name);
                     else if (p.kind != PickKind::Folder)
                     {
                        p.selected.assign(p.selected.size(), false);
                        p.selected[i] = true;
                        Confirm(p);
                     }
                  }
               }
               ImGui::EndDisabled();
               ImGui::TableNextColumn();
               if (!e.dir)
                  ImGui::TextDisabled("%s", SizeText(e.size).c_str());
               ImGui::TableNextColumn();
               ImGui::TextDisabled("%s", DateText(e.modified).c_str());
               ImGui::PopID();
            }
            ImGui::EndTable();
            if (!enter.empty())
               Load(p, enter);
         }
         if (p.entries.empty() && p.error.empty())
            ImGui::TextDisabled(p.kind == PickKind::Folder ? "No folders here" : "Nothing here of this type");
         ImGui::EndChild();

         if (!p.error.empty())
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", p.error.c_str());

         if (p.kind == PickKind::Save)
         {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Name");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-1);
            if (p.focusName)
            {
               ImGui::SetKeyboardFocusHere();
               p.focusName = false;
            }
            if (ImGui::InputText("##name", &p.fileName, ImGuiInputTextFlags_EnterReturnsTrue))
               Confirm(p);
         }

         // Buttons, right-aligned, with the filter on the left.
         if (!p.filterName.empty() && p.kind != PickKind::Folder)
         {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", p.allFiles ? "All files" : p.filterName.c_str());
            ImGui::SameLine();
         }
         const float bw = ImGui::GetFontSize() * 7.0f;
         ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - bw * 2 - style.ItemSpacing.x);
         if (ImGui::Button("Cancel", ImVec2(bw, 0)) || (ImGui::IsKeyPressed(ImGuiKey_Escape) && !p.askOverwrite))
         {
            p.cancelled = true;
            p.done = true;
         }
         ImGui::SameLine();
         ImGui::BeginDisabled(!CanConfirm(p));
         if (ImGui::Button(ConfirmLabel(p), ImVec2(bw, 0)) ||
             (p.kind != PickKind::Save && !p.askOverwrite && ImGui::IsKeyPressed(ImGuiKey_Enter) && !ImGui::GetIO().WantTextInput && CanConfirm(p)))
            Confirm(p);
         ImGui::EndDisabled();

         if (p.askOverwrite)
            ImGui::OpenPopup("Replace?");
         if (ImGui::BeginPopupModal("Replace?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
         {
            ImGui::Text("%s already exists. Replace it?", fs::path(SavePath(p)).filename().string().c_str());
            const bool fresh = ImGui::GetFrameCount() == p.askFrame;
            if (ImGui::Button("Replace", ImVec2(bw, 0)) || (!fresh && ImGui::IsKeyPressed(ImGuiKey_Enter)))
            {
               ImGui::CloseCurrentPopup();
               Confirm(p); // askOverwrite is set, so this one writes
               p.askOverwrite = false;
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(bw, 0)) || (!fresh && ImGui::IsKeyPressed(ImGuiKey_Escape)))
            {
               ImGui::CloseCurrentPopup();
               p.askOverwrite = false;
               p.focusName = true; // back to the name, to type another
            }
            ImGui::EndPopup();
         }
         ImGui::End();
      }

      // Keep the picker above Infinite's window (a transient window stays on top of its parent and
      // opens centred over it), through the Xlib that GLFW already loaded.
      void SetTransientFor(GLFWwindow* window, const std::string& parent)
      {
         if (parent.rfind("x11:", 0) != 0 || glfwGetPlatform() != GLFW_PLATFORM_X11)
            return;
         const unsigned long parentId = std::strtoul(parent.c_str() + 4, nullptr, 16);
         void* x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_NOLOAD);
         if (!x11 || parentId == 0)
            return;
         using SetHint = int (*)(void*, unsigned long, unsigned long);
         if (auto set = (SetHint)dlsym(x11, "XSetTransientForHint"))
            set(glfwGetX11Display(), glfwGetX11Window(window), parentId);
      }
   }

   int RunFilePickerProcess(int argc, char** argv)
   {
      // argv: <kind> <title> <start> <filter name> [pattern...] [--parent x11:<id>]
      if (argc < 4)
         return 2;
      Picker p;
      const std::string kind = argv[0];
      p.kind = kind == "many" ? PickKind::Many : kind == "save" ? PickKind::Save : kind == "folder" ? PickKind::Folder : PickKind::Open;
      p.title = argv[1];
      const std::string start = argv[2];
      p.filterName = argv[3];
      std::string parent;
      for (int i = 4; i < argc; i++)
      {
         if (std::strcmp(argv[i], "--parent") == 0 && i + 1 < argc)
            parent = argv[++i];
         else
            p.patterns.push_back(argv[i]);
      }

      std::error_code ec;
      std::string folder = start;
      if (p.kind == PickKind::Save)
      {
         const fs::path sp(start);
         folder = sp.parent_path().string();
         p.fileName = sp.filename().string();
      }
      if (folder.empty() || !fs::is_directory(folder, ec))
      {
         const char* home = std::getenv("HOME");
         folder = home && home[0] ? home : "/";
      }

      if (!glfwInit())
         return 2;
      glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
      glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
      glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
      glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
      glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
      glfwWindowHint(GLFW_FLOATING, GLFW_TRUE); // above Infinite's window, which stays blocked until this answers
      GLFWwindow* window = glfwCreateWindow(820, 520, p.title.empty() ? "Choose a file" : p.title.c_str(), nullptr, nullptr);
      if (!window)
      {
         glfwTerminate();
         return 2;
      }
      SetTransientFor(window, parent);
      glfwMakeContextCurrent(window);
      glfwSwapInterval(1);
      if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress))
      {
         glfwDestroyWindow(window);
         glfwTerminate();
         return 2;
      }

      IMGUI_CHECKVERSION();
      ImGui::CreateContext();
      ImGuiIO& io = ImGui::GetIO();
      io.IniFilename = nullptr;
      io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
      float scale = 1.0f;
      {
         float sx = 1.0f, sy = 1.0f;
         glfwGetWindowContentScale(window, &sx, &sy);
         scale = std::max(1.0f, sy);
      }
      ImGui::StyleColorsDark();
      ImGuiStyle& style = ImGui::GetStyle();
      style.WindowRounding = 0.0f;
      style.FrameRounding = 4.0f;
      style.ChildRounding = 4.0f;
      style.FramePadding = ImVec2(8, 5);
      style.ItemSpacing = ImVec2(8, 6);
      style.ScaleAllSizes(scale);
      style.FontSizeBase = 15.0f * scale;
      const std::string font = BundledResourcePath("fonts/Inter-Regular.ttf");
      if (!font.empty() && fs::exists(font, ec))
         io.Fonts->AddFontFromFileTTF(font.c_str(), 15.0f * scale);
      else
         io.Fonts->AddFontDefault();
      ImGui_ImplGlfw_InitForOpenGL(window, true);
      ImGui_ImplOpenGL3_Init("#version 150");

      Load(p, folder);
      if (!p.error.empty())
         Load(p, "/");
      glfwFocusWindow(window);

      // Sleep between events, but draw at the display's rate while input is being handled: ImGui
      // takes queued clicks one per frame, and a double-click only counts when its second click
      // lands within a third of a second of the first.
      int eagerFrames = 2;
      while (!p.done)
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
            p.cancelled = true;
            break;
         }
         ImGui_ImplOpenGL3_NewFrame();
         ImGui_ImplGlfw_NewFrame();
         ImGui::NewFrame();
         Frame(p);
         ImGui::Render();
         int w = 0, h = 0;
         glfwGetFramebufferSize(window, &w, &h);
         glViewport(0, 0, w, h);
         glClearColor(0.08f, 0.08f, 0.09f, 1.0f);
         glClear(GL_COLOR_BUFFER_BIT);
         ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
         glfwSwapBuffers(window);
      }

      ImGui_ImplOpenGL3_Shutdown();
      ImGui_ImplGlfw_Shutdown();
      ImGui::DestroyContext();
      glfwDestroyWindow(window);
      glfwTerminate();

      if (p.cancelled || p.result.empty())
         return 1;
      for (const std::string& path : p.result)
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
