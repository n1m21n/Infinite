// Recording what is playing, from the live screen's button, to the Desktop. It takes the master sound (LiveTap) and
// the Output's own picture, so nothing of the screen is in the file, and writes with what the app already has: the
// movie recorder behind the Output node's Record, and the audio file writer. Main thread only.
#include "app/graph/Live.h"

#include "app/AppShared.h"
#include "audio/AudioEngine.h"
#include "audio/AudioFileWriter.h"
#include "platform/AppPaths.h"
#include "platform/Platform.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <memory>
#include <thread>

namespace app::live
{
   namespace
   {
      constexpr size_t kChannels = 2;

      struct State
      {
         bool on = false;
         Take what = Take::Both;
         bool solo = false;              // one layer's sound, not the master
         uint64_t layer = 0;
         Platform::RecorderHandle* movie = nullptr;
         std::unique_ptr<AudioFileWriter> wave;
         std::string path, note;
         double noteAt = 0.0, startedAt = 0.0, rate = 0.0;
         uint64_t cursor = 0;            // the next audio frame to take
         uint64_t soundFrames = 0;
         int pictures = 0, width = 0, height = 0, fps = 30;
         unsigned int fbo[2] = { 0, 0 }, copy = 0;
         std::thread closing;            // finishing a movie can take seconds
         std::atomic<bool> closed { false };
         std::string closeError;
      };
      State sTake;

      void Say(const std::string& text) { sTake.note = text, sTake.noteAt = ImGui::GetTime(); }

      GraphNode* OutputWithPicture()
      {
         for (GraphNode& gn : gNodes)
            if (dynamic_cast<OutputNode*>(gn.node.get()) != nullptr)
               return gn.node->GetOutputTexture() != 0 && gn.node->GetOutputWidth() > 1 ? &gn : nullptr;
         return nullptr;
      }

      // A new file on the Desktop (home when there is none), never over an existing one.
      std::string NewPath(const std::string& layer, const char* extension)
      {
         std::string dir = AppPaths::DesktopDir();
         if (!AppPaths::DirExists(dir))
            dir = AppPaths::HomeDir();
         char when[64] = {};
         const std::time_t now = std::time(nullptr);
         std::strftime(when, sizeof when, "%Y-%m-%d at %H.%M.%S", std::localtime(&now));
         std::string of;
         for (char c : layer)
            of += std::isalnum((unsigned char)c) || c == ' ' || c == '-' || c == '_' ? c : '_';
         const std::string stem = dir + "/Infinite live " + (of.empty() ? "" : of + " ") + when;
         std::string path = stem + extension;
         std::error_code ec;
         for (int i = 2; std::filesystem::exists(std::filesystem::u8path(path), ec); i++)
            path = stem + " " + std::to_string(i) + extension;
         return path;
      }

      // The Output's picture, at the size locked for this take, rows bottom first as the recorder wants them.
      bool ReadPicture(std::vector<unsigned char>& pixels)
      {
         GraphNode* gn = OutputWithPicture();
         if (gn == nullptr)
            return false;
         GLint read = 0, draw = 0, bound = 0;
         glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
         glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
         glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
         if (sTake.copy == 0)
         {
            glGenFramebuffers(2, sTake.fbo);
            glGenTextures(1, &sTake.copy);
            glBindTexture(GL_TEXTURE_2D, sTake.copy);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, sTake.width, sTake.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
         }
         const bool scissor = glIsEnabled(GL_SCISSOR_TEST);
         glDisable(GL_SCISSOR_TEST);
         glBindFramebuffer(GL_READ_FRAMEBUFFER, sTake.fbo[0]);
         glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gn->node->GetOutputTexture(), 0);
         glBindFramebuffer(GL_DRAW_FRAMEBUFFER, sTake.fbo[1]);
         glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sTake.copy, 0);
         glBlitFramebuffer(0, 0, gn->node->GetOutputWidth(), gn->node->GetOutputHeight(), 0, 0, sTake.width, sTake.height,
                           GL_COLOR_BUFFER_BIT, GL_LINEAR);
         glBindFramebuffer(GL_READ_FRAMEBUFFER, sTake.fbo[1]);
         pixels.resize((size_t)sTake.width * sTake.height * sizeof(uint32_t));
         glPixelStorei(GL_PACK_ALIGNMENT, 1);
         glReadPixels(0, 0, sTake.width, sTake.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
         glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read);
         glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)draw);
         glBindTexture(GL_TEXTURE_2D, (GLuint)bound);
         if (scissor)
            glEnable(GL_SCISSOR_TEST);
         return true;
      }

      void TakeSound()
      {
         if (sTake.what == Take::Picture)
            return;
         std::vector<float> l, r;
         const uint64_t got = (sTake.solo ? AudioEngine::Instance().Tapped() : AudioEngine::Instance().Live()).ReadFrom(sTake.cursor, l, r);
         // Anything lost is written as silence, so the sound stays in step with the picture.
         const size_t lost = (size_t)(got - std::min(got, sTake.cursor));
         std::vector<float> both((lost + l.size()) * kChannels, 0.0f);
         for (size_t i = 0; i < l.size(); i++)
         {
            const size_t at = (lost + i) * kChannels;
            both[at] = l[i], both[at + 1] = r[i];
         }
         sTake.cursor = got + l.size();
         const int frames = (int)(both.size() / kChannels);
         if (frames == 0)
            return;
         if (sTake.movie != nullptr)
            Platform::RecorderAppendAudio(sTake.movie, both.data(), frames);
         else if (sTake.wave != nullptr)
            sTake.wave->Append(both.data(), frames);
         sTake.soundFrames += (uint64_t)frames;
      }
   }

   uint64_t RecordingLayer() { return Recording() ? sTake.layer : 0; }

   bool StartTake(Take what, uint64_t layer)
   {
      if (sTake.on || sTake.closing.joinable())
         return false;
      sTake.rate = AudioEngine::Instance().SampleRate();
      GraphNode* out = OutputWithPicture();
      if (what != Take::Sound && out == nullptr)
      {
         Say(I18n::T("There is no picture to record"));
         return false;
      }
      if (what != Take::Picture && sTake.rate <= 0.0)
      {
         Say(I18n::T("Audio is off, so there is no sound to record"));
         return false;
      }
      AudioNode* node = nullptr;
      if (GraphNode* gn = layer != 0 ? FindNodeByUid(layer) : nullptr)
         if (auto* source = dynamic_cast<IAudioSource*>(gn->node.get()))
            node = source->GetAudioNode();
      if (layer != 0 && node == nullptr)
         return false;
      sTake.what = what;
      sTake.solo = node != nullptr;
      sTake.layer = node != nullptr ? layer : 0;
      AudioEngine::Instance().SetTapped(node);
      sTake.soundFrames = 0;
      sTake.pictures = 0;
      sTake.cursor = (sTake.solo ? AudioEngine::Instance().Tapped() : AudioEngine::Instance().Live()).Written();
      sTake.startedAt = ImGui::GetTime();
      if (what == Take::Sound)
      {
         sTake.path = NewPath(NodeName(layer), ".wav");
         sTake.wave = std::make_unique<AudioFileWriter>();
         if (!sTake.wave->Open(sTake.path, sTake.rate, 2))
         {
            sTake.wave.reset();
            Say(std::string(I18n::T("Could not write to ")) + sTake.path);
            return false;
         }
      }
      else
      {
         // H.264 needs even sides; the size is locked for the take.
         sTake.width = out->node->GetOutputWidth() & ~1;
         sTake.height = out->node->GetOutputHeight() & ~1;
         sTake.path = NewPath(std::string(), ".mp4");
         std::string error;
         sTake.fps = Prefs().fps;
         sTake.movie = Platform::RecorderStart(sTake.path, sTake.width, sTake.height, sTake.fps, error, std::string(), false,
                                               what == Take::Both ? sTake.rate : 0.0, 2);
         if (sTake.movie == nullptr)
         {
            Say(error.empty() ? std::string(I18n::T("Could not start recording")) : error);
            return false;
         }
         Platform::RecorderSetInputIsBgra(sTake.movie, false);
      }
      sTake.note.clear();
      sTake.on = true;
      return true;
   }

   void StopTake()
   {
      if (!sTake.on)
         return;
      TakeSound();
      sTake.on = false;
      AudioEngine::Instance().SetTapped(nullptr);
      if (sTake.copy != 0)
      {
         glDeleteTextures(1, &sTake.copy);
         glDeleteFramebuffers(2, sTake.fbo);
         sTake.copy = 0;
      }
      if (sTake.wave != nullptr)
      {
         sTake.wave->Close();
         sTake.wave.reset();
         Say(std::string(I18n::T("Saved: ")) + sTake.path);
         return;
      }
      Platform::RecorderHandle* movie = sTake.movie;
      sTake.movie = nullptr;
      sTake.closed = false;
      Say(I18n::T("Saving..."));
      sTake.closing = std::thread([movie]()
      {
         std::string error;
         sTake.closeError = Platform::RecorderStop(movie, error) ? std::string() : error;
         sTake.closed = true;
      });
   }

   void TickRecording()
   {
      if (sTake.closing.joinable() && sTake.closed)
      {
         sTake.closing.join();
         Say(sTake.closeError.empty() ? std::string(I18n::T("Saved: ")) + sTake.path : sTake.closeError);
      }
      if (!sTake.on)
         return;
      // A take never runs on where nothing shows it (the View menu or the agent closed the screen).
      if (!ScreenShown())
      {
         StopTake();
         return;
      }
      TakeSound();
      if (sTake.movie == nullptr)
         return;
      // With sound, the sound is the clock; without, the wall is. A slow frame is repeated, never skipped.
      const double seconds = sTake.what == Take::Both ? (double)sTake.soundFrames / sTake.rate : ImGui::GetTime() - sTake.startedAt;
      const int due = (int)std::floor(seconds * sTake.fps) - sTake.pictures;
      std::vector<unsigned char> pixels;
      if (due <= 0 || !ReadPicture(pixels))
         return;
      for (int i = 0; i < std::min(due, sTake.fps + sTake.fps); i++)
         if (Platform::RecorderAppend(sTake.movie, pixels))
            sTake.pictures++;
   }

   void FinishTakes()
   {
      StopTake();
      if (sTake.closing.joinable())
         sTake.closing.join();
   }

   bool Recording() { return sTake.on; }
   double RecordedSeconds() { return sTake.on ? ImGui::GetTime() - sTake.startedAt : 0; }
   const std::string& TakeNote() { return sTake.note; }
   double TakeNoteAt() { return sTake.noteAt; }
}
