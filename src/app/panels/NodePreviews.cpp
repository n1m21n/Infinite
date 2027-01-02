// The node browser's pictures. Nothing ships with the download: a hidden copy of the app draws each node on an empty
// canvas and saves it under the app's own folder, once per version and theme. The browser loads them as they arrive.
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <thread>
#include <unordered_map>
#include <stb_image.h>
#include <stb_image_write.h>
#include "app/AppShared.h"
#include "core/NodePreviewLimits.h"
#include "app/panels/NodePreviewStage.h"
#include "audio/AudioEngine.h"
#include "core/Transport.h"
#include "app/ui/design/components/EmptyState.h"
#include "core/CategoryColors.h"
#include "core/NodeFactory.h"
#include "platform/AppPaths.h"
#include "platform/Platform.h"

namespace app
{
   namespace
   {
      namespace fs = std::filesystem;
      using namespace NodePreviewLimits;


      std::string FileName(const std::string& node)
      {
         std::string out = node;
         for (char& c : out)
            if (!isalnum((unsigned char)c))
               c = '_';
         return out + ".png";
      }

      std::string Root() { return AppPaths::AppSupportDir() + "/node_previews"; }

      std::string Dir()
      {
         return Root() + "/" + INFINITE_VERSION_STRING + (CategoryColors::IsThemeLight() ? "-light" : "-dark");
      }

      // Nodes that open a camera, microphone, device or network port, publish to other apps, or have nothing to show
      // until used: never made by the job, their card shows the category's icon.
      bool NoPicture(const std::string& name)
      {
         static const char* const kSkip[] = { "Video In", "Syphon In", "Syphon Out", "NDI In", "NDI Out", "Audio In", "MIDI Out",
                                              "Hand Track", "Face Track", "Pose Track", "OSC Receive", "OSC Send", "Plugin",
                                              "Draw" };   // an empty canvas until someone draws on it
         for (const char* s : kSkip)
            if (name == s)
               return true;
         return !IsUserSpawnable(name);
      }

      std::vector<std::pair<std::string, std::string>> Missing(const std::string& dir)
      {
         std::vector<std::pair<std::string, std::string>> out;
         std::error_code ec;
         for (const std::string& category : NodeFactory::Instance().GetCategories())
            for (const std::string& name : NodeFactory::Instance().GetNodesInCategory(category))
               if (!NoPicture(name) && !fs::exists(AppPaths::FsPath(dir + "/" + FileName(name)), ec) &&
                   !fs::exists(AppPaths::FsPath(dir + "/" + FileName(name) + ".skip"), ec))
                  out.push_back({ name, category });
         return out;
      }

      // ------------------------------------------------------------------ the hidden copy


      // Runs the graph's audio into a buffer nothing hears, so meters, scopes and note nodes have something to show.
      void PumpSilentAudio(long long& samples)
      {
         static float left[kBlock], right[kBlock];
         static float* channels[2] = { left, right };
         for (int i = 0; i < kBlocksPerFrame; i++)
         {
            Transport::Instance().SetOfflineVideoTime((double)samples / kRate);
            AudioBuffer buffer;
            buffer.channels = channels;
            buffer.numChannels = 2;
            buffer.numFrames = kBlock;
            AudioEngine::Instance().ProcessOffline(buffer);
            samples += kBlock;
         }
      }

      struct Job
      {
         std::string dir, name;
         std::vector<std::pair<std::string, std::string>> todo;
         std::vector<int> made;
         size_t next = 0;
         int standIn = -1;
         long long samples = 0;
         int frames = 0;
         bool started = false;
      };

      void WritePicture(const std::string& path, const unsigned char* fb, int fbW, int fbH, int x0, int y0, int w, int h)
      {
         // Box-filter down to the stored size; the framebuffer is bottom-up.
         const float k = std::min({ 1.0f, (float)kMaxW / (float)w, (float)kMaxH / (float)h });
         const int dw = std::max(1, (int)(w * k)), dh = std::max(1, (int)(h * k));
         std::vector<unsigned char> out((size_t)dw * dh * 3);
         for (int y = 0; y < dh; y++)
         {
            const int sy0 = y * h / dh, sy1 = std::max(sy0 + 1, (y + 1) * h / dh);
            for (int x = 0; x < dw; x++)
            {
               const int sx0 = x * w / dw, sx1 = std::max(sx0 + 1, (x + 1) * w / dw);
               int sum[3] = { 0, 0, 0 }, n = 0;
               for (int sy = sy0; sy < sy1; sy++)
                  for (int sx = sx0; sx < sx1; sx++, n++)
                  {
                     const unsigned char* p = fb + ((size_t)(fbH - 1 - (y0 + sy)) * fbW + (x0 + sx)) * 4;
                     for (int c = 0; c < 3; c++)
                        sum[c] += p[c];
                  }
               for (int c = 0; c < 3; c++)
                  out[((size_t)y * dw + x) * 3 + c] = (unsigned char)(sum[c] / n);
            }
         }
         // Written aside, then renamed, so the browser never reads half a picture.
         const std::string tmp = path + ".part";
         if (stbi_write_png(tmp.c_str(), dw, dh, 3, out.data(), dw * 3) != 0)
         {
            std::error_code ec;
            fs::rename(AppPaths::FsPath(tmp), AppPaths::FsPath(path), ec);
         }
      }

      // ------------------------------------------------------------------ the app showing them

      std::atomic<bool> sStopping{ false };
      std::string sStopFile;   // set while this app has a hidden copy drawing

      struct Texture
      {
         NodePreview preview;
         double used = 0.0, looked = -1.0;
      };
      std::unordered_map<std::string, Texture> sTextures;
   }

   const INode* gPreviewStandIn = nullptr;
   unsigned int gPreviewStandInTexture = 0;

   bool NodePreviewJobActive()
   {
      static const bool active = getenv("INFINITE_NODE_PREVIEWS") != nullptr;
      return active;
   }

   void NodePreviewJobStep(GLFWwindow* window, int fbW, int fbH)
   {
      static Job job;
      gMinimapEnabled = false;   // nothing over the node
      gNodeDockEnabled = false;
      EmptyState::gMuted = true;
      std::error_code ec;
      if (!job.started)
      {
         job.started = true;
         job.dir = getenv("INFINITE_NODE_PREVIEWS");
         AppPaths::EnsureDir(job.dir);
         // A node that took the last run down is left out from now on.
         std::ifstream last(AppPaths::FsPath(job.dir + "/current"));
         std::string crashed;
         if (std::getline(last, crashed) && !crashed.empty())
            std::ofstream(AppPaths::FsPath(job.dir + "/" + FileName(crashed) + ".skip")) << "crashed\n";
         job.todo = Missing(job.dir);
         PreviewStageAssets(job.dir);
         gHeadlessAudioRate = kRate;
         Transport::Instance().SetOfflineMode(true, kRate);
         Transport::Instance().SetPlaying(true);
         glfwSetWindowSize(window, kWindowW, kWindowH);
         return;
      }

      if (!job.name.empty())
      {
         // A node with no picture of its own shows another's (NodePreviewStage).
         gPreviewStandIn = nullptr;
         gPreviewStandInTexture = 0;
         if (GraphNode* from = job.standIn >= 0 ? FindNodeByIndex(job.standIn) : nullptr)
            if (GraphNode* gn = FindNodeByIndex(job.made.front()))
            {
               from->node->CookIfNeeded(ImGui::GetFrameCount());
               gPreviewStandIn = gn->node.get();
               gPreviewStandInTexture = from->node->GetOutputTexture();
            }
         PumpSilentAudio(job.samples);
         if (++job.frames < kSettleFrames)
            return;
         if (GraphNode* gn = FindNodeByIndex(job.made.front()))
         {
            ed::EditorContext* previous = ed::GetCurrentEditor();
            ed::SetCurrentEditor(gEditor);
            const ImVec2 at = ed::GetNodePosition(gn->NodeId()), size = ed::GetNodeSize(gn->NodeId());
            const ImVec2 a = ed::CanvasToScreen(at), b = ed::CanvasToScreen(ImVec2(at.x + size.x, at.y + size.y));
            ed::SetCurrentEditor(previous);
            const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
            const int x0 = std::max(0, (int)std::floor(a.x * scale.x)), y0 = std::max(0, (int)std::floor(a.y * scale.y));
            const int w = std::min(fbW, (int)std::ceil(b.x * scale.x)) - x0, h = std::min(fbH, (int)std::ceil(b.y * scale.y)) - y0;
            if (w > 1 && h > 1)
            {
               std::vector<unsigned char> fb((size_t)fbW * fbH * NodePreviewLimits::kChannels);
               glReadPixels(0, 0, fbW, fbH, GL_RGBA, GL_UNSIGNED_BYTE, fb.data());
               WritePicture(job.dir + "/" + FileName(job.name), fb.data(), fbW, fbH, x0, y0, w, h);
            }
         }
         if (!fs::exists(AppPaths::FsPath(job.dir + "/" + FileName(job.name)), ec))
            std::ofstream(AppPaths::FsPath(job.dir + "/" + FileName(job.name) + ".skip")) << "no picture\n";
         gPreviewStandIn = nullptr;
         for (int index : job.made)
            RemoveNodeByIndex(index);
         job.name.clear();
         return;
      }

      // The app that asked leaves a "stop" file when it quits.
      if (job.next >= job.todo.size() || fs::exists(AppPaths::FsPath(job.dir + "/stop"), ec))
      {
         fs::remove(AppPaths::FsPath(job.dir + "/current"), ec);
         glfwSetWindowShouldClose(window, GLFW_TRUE);
         return;
      }
      const auto [name, category] = job.todo[job.next++];
      std::ofstream(AppPaths::FsPath(job.dir + "/current")) << name << "\n";
      GraphNode* gn = SpawnNode(name, category, 0.0f, 0.0f);
      if (gn == nullptr)
      {
         std::ofstream(AppPaths::FsPath(job.dir + "/" + FileName(name) + ".skip")) << "not created\n";
         return;
      }
      const int index = gn->index;
      job.made = { index };
      PreviewStage(job.dir, FileName(name).substr(0, FileName(name).size() - 4), index, job.made, job.standIn);
      for (size_t i = 1; i < job.made.size(); i++)
         if (GraphNode* f = FindNodeByIndex(job.made[i]))
         {
            // Level with the node, far left: a cable leaves its pin sideways instead of crossing the picture.
            f->spawnY = 0.0f;
            f->needsPosition = true;
         }
      gRequestFitViewNodeIndex = index;
      gRequestFitViewNodeZoom = true;
      job.name = name;
      job.frames = 0;
   }

   void NodePreviewsEnsure()
   {
      static bool asked = false;
      if (asked || Transport::Instance().IsPlaying() || NodePreviewJobActive() || Platform::PluginModeActive() || IsHeadlessProcess())
         return;
      asked = true;
      const std::string dir = Dir();
      AppPaths::EnsureDir(Root());
      AppPaths::EnsureDir(dir);
      std::error_code ec;
      for (const auto& entry : fs::directory_iterator(AppPaths::FsPath(Root()), ec))   // older versions' pictures
         if (entry.path().filename().u8string().rfind(INFINITE_VERSION_STRING, 0) != 0)
            fs::remove_all(entry.path(), ec);
      fs::remove(AppPaths::FsPath(dir + "/stop"), ec);
      if (Missing(dir).empty())
         return;
      const std::string run = SelfCommand({});
#ifdef _WIN32
      const std::string command = "set \"INFINITE_NODE_PREVIEWS=" + dir + "\"&& set \"IMAGERESYNTH_SCREENSHOT=" + dir +
                                  "/unused\"&& set \"INFINITE_SCREENSHOT_FRAME=999999999\"&& " + run.substr(1, run.size() - 2);
#else
      const auto quoted = [](std::string s)
      {
         for (size_t i = 0; (i = s.find('\'', i)) != std::string::npos; i += 4)
            s.replace(i, 1, "'\\''");
         return "'" + s + "'";
      };
      const std::string command = "INFINITE_NODE_PREVIEWS=" + quoted(dir) + " IMAGERESYNTH_SCREENSHOT=" + quoted(dir + "/unused") +
                                  " INFINITE_SCREENSHOT_FRAME=999999999 nice -n 10 " + run;
#endif
      sStopFile = dir + "/stop";
      std::thread([command, dir]
      {
         std::error_code err;
         // Again after a crash (the crashing node is skipped next time), a few times at most.
         for (int run = 0; run < 4 && !sStopping.load(); run++)
         {
            Platform::RunHiddenCommand(command);
            if (!fs::exists(AppPaths::FsPath(dir + "/current"), err))
               break;
         }
      }).detach();
   }

   void NodePreviewsShutdown()
   {
      sStopping.store(true);
      if (!sStopFile.empty())
         std::ofstream(AppPaths::FsPath(sStopFile)) << "quit\n";
   }

   NodePreview NodePreviewFor(const std::string& nodeName)
   {
      static int sLoadFrame = -1, sLoads = 0;
      const double now = ImGui::GetTime();
      Texture& t = sTextures[nodeName];
      t.used = now;
      if (t.preview.texture != 0)
         return t.preview;
      if (sLoadFrame != ImGui::GetFrameCount())
      {
         sLoadFrame = ImGui::GetFrameCount();
         sLoads = 0;
      }
      // At most a few decodes a frame, and a missing file is looked for again only once a second.
      if (sLoads >= 3 || now - t.looked < 1.0)   // decodes a frame, seconds between looks
         return t.preview;
      t.looked = now;
      std::ifstream file(AppPaths::FsPath(Dir() + "/" + FileName(nodeName)), std::ios::binary);
      if (!file)
         return t.preview;
      const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
      int w = 0, h = 0, n = 0;
      unsigned char* px = bytes.empty() ? nullptr : stbi_load_from_memory(bytes.data(), (int)bytes.size(), &w, &h, &n, 4);
      if (px == nullptr)
         return t.preview;
      sLoads++;
      GLuint tex = 0;
      glGenTextures(1, &tex);
      glBindTexture(GL_TEXTURE_2D, tex);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);   // sharp when shown smaller
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
      glGenerateMipmap(GL_TEXTURE_2D);
      stbi_image_free(px);
      t.preview = { (ImTextureID)(intptr_t)tex, w, h };

      size_t loaded = 0;
      auto oldest = sTextures.end();
      for (auto it = sTextures.begin(); it != sTextures.end(); ++it)
         if (it->second.preview.texture != 0)
         {
            loaded++;
            if (it->second.used < now && (oldest == sTextures.end() || it->second.used < oldest->second.used))
               oldest = it;
         }
      const NodePreview result = t.preview;
      if (loaded > kMaxTextures && oldest != sTextures.end())
      {
         const GLuint gone = (GLuint)(intptr_t)oldest->second.preview.texture;
         glDeleteTextures(1, &gone);
         sTextures.erase(oldest);
      }
      return result;
   }
}
