// The window, its files and what leaves it: History rows and their options, the template library, Save with media and
// share bundles, sample preview, browser favourites, the viewport cards, projector windows, host automation, the
// clipboard and a picture of the window. Each calls what the menu row or button calls.
#include "app/graph/ApiRegistry.h"

#include <algorithm>
#include <cctype>

#include "imgui.h"

#include "app/AppShared.h"
#include <GLFW/glfw3.h> // after AppShared.h: it sets GLFW_INCLUDE_NONE, so glad stays the only GL header
#include "audio/AudioEngine.h"
#include "platform/Platform.h"

namespace app
{
   extern std::string gShotNowPath;
   extern int gShotNowRect[4];
   extern GLFWwindow* gMainWindow;
}

namespace app::api
{
   namespace
   {
      // ResolveNode takes any number; the node also has to be there.
      GraphNode* NodeAt(const json& ref, std::string& error)
      {
         const int index = ResolveNode(ref, error);
         if (index < 0)
            return nullptr;
         GraphNode* gn = FindNodeByIndex(index);
         if (gn == nullptr)
            error = "no node " + std::to_string(index) + " (list_nodes names them)";
         return gn;
      }

      json HistoryList()
      {
         json rows = json::array();
         for (size_t i = gRedoStack.size(); i > 0; i--)
            rows.push_back({ { "redos", (int)i }, { "what", RedoLabelAt(i - 1) } });
         for (size_t i = 0; i < gUndoStack.size(); i++)
            rows.push_back({ { "undos", (int)i }, { "what", UndoLabelAt(i) } });
         rows.push_back({ { "undos", (int)gUndoStack.size() }, { "what", gHistoryStartLabel } });
         const HistoryOptions& o = gHistoryOptions;
         return { { "rows", rows },
                  { "options", { { "firstSnapshot", o.firstSnapshot }, { "snapshotOnSave", o.snapshotOnSave }, { "nonLinear", o.nonLinear },
                                 { "newSnapshotDialog", o.newSnapshotDialog }, { "visibilityUndoable", o.visibilityUndoable } } } };
      }

      bool History(const json& p, json& out, std::string& error)
      {
         const std::string what = p.value("do", std::string("list"));
         const int undos = p.value("undos", 0), redos = p.value("redos", 0);
         if (what == "options")
         {
            HistoryOptions& o = gHistoryOptions;
            o.firstSnapshot = p.value("firstSnapshot", o.firstSnapshot);
            o.snapshotOnSave = p.value("snapshotOnSave", o.snapshotOnSave);
            o.nonLinear = p.value("nonLinear", o.nonLinear);
            o.newSnapshotDialog = p.value("newSnapshotDialog", o.newSnapshotDialog);
            o.visibilityUndoable = p.value("visibilityUndoable", o.visibilityUndoable);
            SaveWorkspaceSettings();
         }
         else if (what == "purge")
         {
            out = { { "freed", PurgeHistories() } };
            return true;
         }
         else if (what == "clear")
            ClearHistory();
         else if (what == "source" || what == "newDocument")
         {
            const bool ok = what == "source" ? SetHistorySourceFromState(undos, redos)
                                             : NewDocumentFromState(undos, redos, p.value("name", std::string("From history")));
            if (!ok)
            {
               error = "this needs an open 2D document and a History row that holds a patch (history {\"do\":\"list\"})";
               return false;
            }
         }
         else if (what == "delete")
         {
            if (!DeleteHistoryState(undos, redos))
            {
               error = "that History row cannot be deleted";
               return false;
            }
         }
         else if (what != "list")
         {
            error = "do is list, options, purge, clear, source, newDocument or delete";
            return false;
         }
         out = HistoryList();
         return true;
      }

      bool Template(const json& p, json& out, std::string& error)
      {
         const std::string name = p.value("name", std::string());
         json all = json::array();
         for (const TemplateInfo& t : TemplateList())
         {
            if (!name.empty() && (t.slug == name || t.title == name))
            {
               if (!OpenTemplate(BundledResourcePath(("templates/" + t.slug + ".inf").c_str())))
               {
                  error = "the template could not be opened";
                  return false;
               }
               out = { { "opened", t.slug }, { "nodes", gNodes.size() } };
               return true;
            }
            all.push_back({ { "name", t.slug }, { "group", t.group }, { "title", t.title }, { "about", t.blurb } });
         }
         if (!name.empty())
         {
            error = "no template called '" + name + "'; leave name out to list them";
            return false;
         }
         out = { { "templates", all } };
         return true;
      }

      bool SaveMedia(const json& p, json& out, std::string& error)
      {
         std::string report;
         if (!SavePatchWithMediaTo(p.value("path", std::string()), report))
         {
            error = report.empty() ? "the patch could not be saved" : report;
            return false;
         }
         out = { { "report", report } };
         return true;
      }

      bool ShareBundleTo(const json& p, json& out, std::string& error)
      {
         const std::string path = p.value("path", std::string());
         const std::string work = AppPaths::AppSupportDir() + "/ShareTmp";
         AppPaths::EnsureDir(work);
         const std::string source = work + "/source.inf";
         std::string message;
         if (!Patch::Write(source, BuildPatchData(), error))
            return false;
         if (!BuildShareBundleBlocking(source, path, p.value("name", std::string("Untitled")), work, message))
         {
            error = message;
            return false;
         }
         out = { { "path", path }, { "report", message } };
         return true;
      }

      bool PreviewSample(const json& p, json& out, std::string& error)
      {
         SamplePreviewPlayer& player = AudioEngine::Instance().Preview();
         player.Stop();
         gPreviewingSamplePath.clear();
         const std::string path = p.value("path", std::string());
         if (path.empty())
         {
            out = { { "playing", false } };
            return true;
         }
         auto* decoded = new Platform::SampleBuffer();
         if (!Platform::DecodeAudioFileToBuffer(path, *decoded, error))
         {
            delete decoded;
            return false;
         }
         const double seconds = decoded->sampleRate > 0.0 ? (double)decoded->numFrames / decoded->sampleRate : 0.0;
         player.Play(decoded);
         gPreviewingSamplePath = path;
         out = { { "playing", true }, { "path", path }, { "seconds", seconds },
                 { "heard", AudioEngine::Instance().SampleRate() > 0.0 } };
         return true;
      }

      bool Viewport(const json& p, json& out, std::string& error)
      {
         if (p.contains("open"))
            gViewportPanelOpen = p.value("open", true);
         if (p.contains("width"))
            gViewportPanelWidth = std::max(kViewportPanelMinWidth, p.value("width", 0.0f));
         if (p.contains("height"))
            gViewportPanelHeight = std::max(kViewportPanelMinHeight, p.value("height", 0.0f));
         if (p.contains("nodes"))
         {
            std::vector<int> cards;
            for (const json& ref : p["nodes"])
            {
               const GraphNode* gn = NodeAt(ref, error);
               if (gn == nullptr)
                  return false;
               cards.push_back(gn->index);
            }
            gViewportPanelNodes = cards;
         }
         gPatchDirty = true;
         out = { { "open", gViewportPanelOpen }, { "width", gViewportPanelWidth }, { "height", gViewportPanelHeight },
                 { "nodes", gViewportPanelNodes } };
         return true;
      }

      bool Projector(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeAt(p.value("node", json()), error);
         if (gn == nullptr)
            return false;
         const int index = gn->index;
         const auto find = [&]() -> ProjectorWindow* {
            for (ProjectorWindow& w : gProjectorWindows)
               if (w.nodeIndex == index && w.window != nullptr)
                  return &w;
            return nullptr;
         };
         const bool open = p.value("open", true);
         if (!open)
            CloseProjectorWindowFor(index);
         else if (find() == nullptr)
         {
            if (gMainWindow == nullptr)
            {
               error = "there is no app window to open it from";
               return false;
            }
            OpenProjectorWindow(gMainWindow, *gn, p.value("transparent", false));
         }
         ProjectorWindow* w = open ? find() : nullptr;
         if (open && w == nullptr)
         {
            error = "no window could be opened for " + NodeTitle(*gn) + " (it has to make a picture)";
            return false;
         }
         if (w != nullptr && p.contains("fullscreen") && p.value("fullscreen", false) != w->fullscreen)
            ToggleProjectorFullscreen(*w);
         out = { { "node", index }, { "open", w != nullptr }, { "fullscreen", w != nullptr && w->fullscreen } };
         return true;
      }

      bool HostAutomate(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeAt(p.value("node", json()), error);
         if (gn == nullptr)
            return false;
         const int index = gn->index;
         const std::string key = p.value("key", std::string());
         int param = ParamIndexOfKeyOnNode(*gn, key);
         if (param < 0)
            param = ParamIndexOfKeyOnNode(*gn, "p." + key);
         if (param < 0)
         {
            gParamProbeNode = index;
            error = "'" + key + "' is not a control of " + NodeTitle(*gn) +
                    " (get_params lists them; a node just made needs one frame, so try again)";
            return false;
         }
         int slot = -1;
         const bool on = p.value("on", true);
         if (!SetHostAutomation(index, param, on, slot, error))
            return false;
         gPatchDirty = true;
         out = { { "node", index }, { "key", key }, { "on", on }, { "slot", slot + 1 }, { "inPlugin", Platform::PluginModeActive() } };
         return true;
      }

      bool Clipboard(const json& p, json& out, std::string&)
      {
         if (p.contains("text"))
            ImGui::SetClipboardText(p.value("text", std::string()).c_str());
         const char* now = ImGui::GetClipboardText();
         out = { { "text", now != nullptr ? now : "" } };
         return true;
      }

      bool WindowPicture(const json& p, json& out, std::string& error)
      {
         const std::string path = p.value("path", std::string());
         if (path.empty())
         {
            error = "path= a .png file to write";
            return false;
         }
         gShotNowPath = path;
         gShotNowRect[0] = gShotNowRect[1] = 0;
         gShotNowRect[2] = gShotNowRect[3] = 1 << 20;   // clamped to the framebuffer
         out = { { "path", path }, { "written", "at the end of the next frame" } };
         return true;
      }
   }

   void DeclareWindow()
   {
      const auto add = [](const char* name, const char* area, const char* about, const char* args, const char* returns,
                          const char* example, bool edits, Run run)
      {
         Command c;
         c.name = name;
         c.area = area;
         c.about = about;
         c.args = args;
         c.returns = returns;
         c.example = example;
         c.edits = edits;
         c.run = std::move(run);
         Declare(c);
      };
      add("history", "window", "The History panel: list its rows, set its options, purge or clear, delete a row, or use a row as the "
          "History Brush source or as a new 2D document",
          "do:list|options|purge|clear|source|newDocument|delete=list undos:int redos:int name:text firstSnapshot:bool "
          "snapshotOnSave:bool nonLinear:bool newSnapshotDialog:bool visibilityUndoable:bool",
          "rows and options", R"({"do":"list"})", false, History);
      add("template", "files", "The template library: list the starter patches, or open one as an untitled copy",
          "name:text", "templates, or opened", R"({})", false, Template);
      add("patch.media", "files", "Save with media: copy every file the patch reads next to it and save the patch pointing there",
          "path:text!", "report", R"({"path":"/tmp/show.inf"})", false, SaveMedia);
      add("patch.share", "files", "Write a share bundle (.infshare): the patch without file paths, with a preview",
          "path:text! name:text", "path and report", R"({"path":"/tmp/show.infshare"})", false, ShareBundleTo);
      add("sample.preview", "files", "Play an audio file as the browser's preview button does; no path stops it",
          "path:text", "playing and seconds", R"({})", false, PreviewSample);
      add("viewport", "window", "The viewport panel: open or close it, size it, choose which nodes it shows",
          "open:bool width:number height:number nodes:list", "open, width, height, nodes", R"({"open":true})", false, Viewport);
      add("projector", "live", "Open a node's picture in its own window for a second screen or projector, make it fullscreen, or close it",
          "node:node! open:bool=true fullscreen:bool transparent:bool", "open and fullscreen", R"({"node":1})", false, Projector);
      add("host.automate", "live", "Give a control a DAW automation slot, or take it away (used when Infinite runs as a plugin)",
          "node:node! key:text! on:bool=true", "slot", R"({"node":1,"key":"freq"})", true, HostAutomate);
      add("clipboard", "window", "Read the clipboard's text, or put text on it", "text:text", "text", R"({})", false, Clipboard);
      add("window.picture", "window", "Write a picture of the whole app window to a PNG file", "path:text!", "path",
          R"({"path":"/tmp/window.png"})", false, WindowPicture);
   }
}
