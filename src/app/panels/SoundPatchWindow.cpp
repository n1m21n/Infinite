// File > Sound to Patch: give a clean sound and the same sound through an effect, get the effect as
// Field code. The matching runs on a worker (src/core/soundmatch); this window only picks the files,
// shows progress, plays A/B and opens the result as a patch.
#include "app/AppShared.h"
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/UiScope.h"
#include "app/ui/design/components/ActionButton.h"
#include "app/ui/design/components/BusyLine.h"
#include "app/ui/design/components/DropdownField.h"
#include "app/ui/design/components/FloatingWindow.h"
#include "app/ui/design/components/MenuParts.h"
#include "app/ui/design/components/SectionCard.h"
#include "audio/AudioEngine.h"
#include "core/CliSetup.h"
#include "core/I18n.h"
#include "core/soundmatch/AgentRoute.h"
#include "platform/AppPaths.h"

#include <atomic>
#include <ctime>
#include <memory>
#include <mutex>
#include <thread>

namespace app
{
using I18n::L;
using I18n::T;

namespace
{
   struct Job
   {
      std::thread worker;
      std::atomic<bool> cancel{ false }, done{ false };
      std::mutex lock;
      std::string step;
      SoundMatch::Result result;
      std::string folder, saveError;

      ~Job()
      {
         cancel = true;
         if (worker.joinable())
            worker.join();
      }
   };

   struct Side
   {
      std::string path, error;
      SoundMatch::Clip clip;
   };

   struct State
   {
      Side dry, wet;
      std::string agent = "none";
      bool agentChosen = false;
      std::unique_ptr<Job> job;
      int playing = -1; // 0 clean, 1 effected, 2 match
      ImVec2 rectMin{ 0, 0 }, rectMax{ 0, 0 };
   };

   State& S()
   {
      static State s;
      return s;
   }

   bool Busy() { return S().job != nullptr && !S().job->done.load(); }

   void StopSound()
   {
      if (S().playing >= 0)
         AudioEngine::Instance().Preview().Stop();
      S().playing = -1;
   }

   void Play(const SoundMatch::Clip& c, int which)
   {
      auto* buf = new Platform::SampleBuffer();
      buf->channels = 2;
      buf->sampleRate = c.sampleRate;
      buf->numFrames = c.Frames();
      buf->channelData = c.l;
      buf->channelData.insert(buf->channelData.end(), c.r.begin(), c.r.end());
      AudioEngine::Instance().Preview().Play(buf);
      S().playing = which;
   }

   void Load(Side& side, const std::string& path)
   {
      StopSound();
      side = Side();
      side.path = path;
      if (!SoundMatch::LoadSound(path, side.clip, side.error))
         side.clip = SoundMatch::Clip();
      S().job.reset(); // the old result belongs to other files
   }

   std::string FileName(const std::string& path) { return AppPaths::FsPath(path).filename().u8string(); }

   void SideRow(Side& side, const char* title, const char* id, int which)
   {
      ImGui::PushID(id);
      SectionCard::Begin(title);
      if (ActionButton::Draw(L("Choose file...")) && !Busy())
      {
         const std::vector<std::string> picked =
            Platform::OpenFilesDialog(T("Choose a sound"), { "wav", "aif", "aiff", "mp3", "flac", "ogg", "m4a" });
         if (!picked.empty())
            Load(side, picked[0]);
      }
      Ui::SameRow();
      if (side.path.empty())
         ImGui::TextDisabled("%s", T("or drop it on this window"));
      else
         ImGui::TextUnformatted(FileName(side.path).c_str());
      if (!side.error.empty())
         ImGui::TextWrapped("%s", side.error.c_str());
      else if (side.clip.Frames() > 0)
      {
         const bool on = S().playing == which && AudioEngine::Instance().Preview().IsPlaying();
         if (ActionButton::Draw(on ? L("Stop") : L("Play")))
         {
            if (on)
               StopSound();
            else
               Play(side.clip, which);
         }
      }
      SectionCard::End();
      ImGui::PopID();
   }

   std::string AgentLabel(const std::string& id)
   {
      if (id == "none")
         return T("No agent: built-in effect shapes only");
      if (id == "custom")
         return T("Your own model server");
      const CliSetup::Agent* a = CliSetup::FindAgent(id);
      return a != nullptr ? std::string(a->name) : id;
   }

   void AgentRow()
   {
      State& s = S();
      if (!s.agentChosen)
      {
         // The agent chosen in Settings, when it is there.
         const SoundMatch::Route route = SoundMatch::PickAgent("");
         s.agent = route.problem.empty() ? route.agent : "none";
         s.agentChosen = true;
      }
      SectionCard::Begin(T("Who writes the effect"));
      const std::string shown = AgentLabel(s.agent) + "##agent";
      if (DropdownField::Draw(shown.c_str(), ImVec2(Ui::AvailW(), 0.0f)) && !Busy())
         ImGui::OpenPopup("soundpatch_agent");
      if (MenuParts::BeginPopup("soundpatch_agent"))
      {
         for (const CliSetup::Agent& a : CliSetup::Agents())
            if (std::string(a.id) != "field-coder" && SoundMatch::PickAgent(a.id).problem.empty())
               if (MenuParts::Choice(a.name, s.agent == a.id))
                  s.agent = a.id;
         if (MenuParts::Choice(AgentLabel("custom").c_str(), s.agent == "custom"))
            s.agent = "custom";
         if (MenuParts::Choice(AgentLabel("none").c_str(), s.agent == "none"))
            s.agent = "none";
         MenuParts::EndPopup();
      }
      ImGui::PushTextWrapPos(0.0f);
      ImGui::TextDisabled("%s", s.agent == "none"
                                   ? T("Only filters with drive, tremolo, chorus, compression and echo are tried.")
                                   : T("Measurements of your two sounds are sent to the agent, not the audio. It runs on your own account or key."));
      ImGui::PopTextWrapPos();
      SectionCard::End();
   }

   void Start()
   {
      State& s = S();
      StopSound();
      s.job = std::make_unique<Job>();
      Job* job = s.job.get();
      SoundMatch::Route route;
      const bool useAgent = s.agent != "none";
      if (useAgent)
         route = SoundMatch::PickAgent(s.agent);
      const SoundMatch::Clip dry = s.dry.clip, wet = s.wet.clip;
      const std::string dryPath = s.dry.path;
      const std::string folder = AppPaths::AppSupportDir() + "/sound-to-patch/" + std::to_string((long long)std::time(nullptr));
      job->step = T("Measuring");
      job->worker = std::thread([job, route, useAgent, dry, wet, dryPath, folder]
      {
         SoundMatch::Options o;
         o.cancel = &job->cancel;
         if (useAgent)
            o.agent = SoundMatch::RouteAgent(route, &job->cancel);
         o.progress = [job](const std::string& line)
         {
            std::lock_guard<std::mutex> g(job->lock);
            job->step = line;
         };
         SoundMatch::Result r = SoundMatch::Match(dry, wet, o);
         std::string saveError;
         if (r.ok)
            SoundMatch::SaveResult(folder, dryPath, r, saveError);
         job->result = std::move(r);
         job->folder = folder;
         job->saveError = saveError;
         job->done.store(true);
      });
   }

   void ResultCard(Job& job)
   {
      const SoundMatch::Result& r = job.result;
      SectionCard::Begin(T("Result"));
      ImGui::PushTextWrapPos(0.0f);
      if (!r.ok)
      {
         ImGui::TextWrapped("%s %s", T("No match."), r.error.c_str());
         ImGui::PopTextWrapPos();
         SectionCard::End();
         return;
      }
      ImGui::Text(T("Difference from the effected sound: %s before, %s now. 0 is identical."),
                  UiFmt::detail::Num(r.before.total, 2, "").c, UiFmt::detail::Num(r.after.total, 2, "").c);
      ImGui::TextDisabled("%s", T("Listen before you trust the number."));
      for (const std::string& w : r.probes.warnings)
         ImGui::TextDisabled("%s", w.c_str());
      const bool sounding = AudioEngine::Instance().Preview().IsPlaying();
      const struct
      {
         const char* label;
         const SoundMatch::Clip* clip;
         int which;
      } buttons[] = { { "A: effected##a", &r.target, 1 }, { "B: match##b", &r.audio, 2 }, { "Clean##c", &r.dry, 0 } };
      for (const auto& b : buttons)
      {
         const bool on = sounding && S().playing == b.which;
         if (ActionButton::Draw(L(b.label), ImVec2(0, 0), on ? ActionButton::Kind::Selected : ActionButton::Kind::Plain))
         {
            if (on)
               StopSound();
            else
               Play(*b.clip, b.which);
         }
         Ui::SameRow();
      }
      ImGui::NewLine();
      if (!job.saveError.empty())
         ImGui::TextWrapped("%s", job.saveError.c_str());
      else if (ActionButton::Draw(L("Open as patch"), ImVec2(0, 0), ActionButton::Kind::Primary))
      {
         StopSound();
         const std::string path = job.folder + "/match.inf";
         GuardUnsavedChanges([path]() { OpenTemplate(path); });
         gSoundPatchOpen = false;
      }
      if (ActionButton::Draw(L("Copy code")))
         ImGui::SetClipboardText(r.code.c_str());
      ImGui::PopTextWrapPos();
      SectionCard::End();
      SectionCard::Begin(T("Field code"));
      ImGui::TextUnformatted(r.code.c_str());
      SectionCard::End();
   }
}

bool SoundPatchTakeDrop(const std::vector<std::string>& paths, ImVec2 at)
{
   State& s = S();
   if (at.x < s.rectMin.x || at.x >= s.rectMax.x || at.y < s.rectMin.y || at.y >= s.rectMax.y || paths.empty())
      return false;
   if (Busy())
      return true;
   size_t next = 0;
   if (s.dry.path.empty())
      Load(s.dry, paths[next++]);
   if (next < paths.size())
      Load(s.wet, paths[next]);
   return true;
}

void DrawSoundPatchWindow(bool* open)
{
   State& s = S();
   FloatingWindow::Spec spec;
   spec.size = ImVec2(tok::sound_patch_window_x, tok::sound_patch_window_y);
   const bool visible = FloatingWindow::Begin(L("Sound to Patch"), open, spec);
   const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
   s.rectMin = at;
   s.rectMax = ImVec2(at.x + size.x, at.y + size.y);
   if (!visible)
   {
      FloatingWindow::End();
      return;
   }
   SectionCard::BeginWindow();
   ImGui::PushTextWrapPos(0.0f);
   ImGui::TextDisabled("%s", T("Give the same sound twice: clean, and through the effect. You get the effect as Field code "
                               "you can edit and play live. It needs both, and deep reverbs come out poorly. Up to 12 "
                               "seconds are used."));
   ImGui::PopTextWrapPos();
   SideRow(s.dry, T("Clean sound"), "dry", 0);
   SideRow(s.wet, T("Same sound through the effect"), "wet", 1);
   AgentRow();

   if (Busy())
   {
      std::string step;
      {
         std::lock_guard<std::mutex> g(s.job->lock);
         step = s.job->step;
      }
      if (BusyLine::Draw(step.c_str(), -1.0f, -1, true))
         s.job->cancel = true;
   }
   else
   {
      const bool ready = s.dry.clip.Frames() > 0 && s.wet.clip.Frames() > 0;
      Ui::BeginDisabled(!ready);
      if (ActionButton::Draw(L("Match"), ImVec2(-1.0f, 0.0f), ActionButton::Kind::Primary))
         Start();
      Ui::EndDisabled();
      if (s.job != nullptr)
         ResultCard(*s.job);
   }
   SectionCard::EndWindow();
   FloatingWindow::End();
   if (!*open)
      StopSound();
}
}
