#include "app/graph/Live.h"

#include "app/AppShared.h"
#include "app/graph/ApiRegistry.h"
#include "audio/AudioEngine.h"
#include "audio/AudioFileWriter.h"
#include "core/AudioSummary.h"
#include "core/Transport.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <filesystem>

namespace app::live
{
   namespace
   {
      using json = nlohmann::json;
      constexpr float kQuiet = 3.2e-4f;      // -70 dB: nothing to hear
      constexpr double kSeeEvery = 0.5;      // seconds between kept pictures
      constexpr double kActiveFor = 60.0;    // pictures are kept this long after the last live command
      constexpr int kKept = 4;

      struct Value
      {
         int node = -1;
         std::string name, text;
      };

      struct Queued
      {
         Edit edit;
         json calls;
         std::vector<Value> inverse;         // set when every call sets a value: going back restarts nothing
         bool structural = false;
         bool allowSilence = false;
         bool heardBefore = false, seenBefore = false;
         double watchUntil = -1.0;           // beat; -1: not being watched
         double watchSeconds = -1.0;         // or a time, when the transport stands
         size_t undoDepth = 0;
      };

      struct Picture
      {
         std::vector<unsigned char> px;
         int w = 0, h = 0;
         double beat = 0.0;
      };

      std::deque<Queued> sQueue;             // waiting
      std::deque<Queued> sDone;              // applied or refused, newest last
      std::deque<Picture> sPictures;
      int sNextId = 1;
      bool sPaused = false, sTaken = false, sScreen = false;
      double sUsedAt = -1e9, sSawAt = -1e9;
      Sensed sSensed;

      double Now() { return ImGui::GetTime(); }

      int OutputNodeIndex()
      {
         for (const GraphNode& gn : gNodes)
            if (dynamic_cast<OutputNode*>(gn.node.get()) != nullptr)
               return gn.index;
         return -1;
      }

      bool ReadPicture(Picture& p)
      {
         GraphNode* gn = FindNodeByIndex(OutputNodeIndex());
         if (gn == nullptr)
            return false;
         std::vector<unsigned char> px;
         int w = 0, h = 0;
         if (!ReadNodeImageRgba8(gn->node.get(), 0, true, w, h, px) || w <= 0 || h <= 0)
            return false;
         p.w = std::min(w, (int)tok::live_thumb_w);
         p.h = std::max(1, (int)((long long)h * p.w / w));
         p.px = p.w == w ? std::move(px) : api::ShrinkPicture(px, w, h, p.w, p.h);
         p.beat = Transport::Instance().Beats();
         return true;
      }

      void KeepSeen(const std::vector<unsigned char>& px, int w, int h)
      {
         const int tw = std::min(w, (int)tok::live_thumb_w), th = std::max(1, (int)((long long)h * tw / w));
         const std::vector<unsigned char> small = tw == w ? px : api::ShrinkPicture(px, w, h, tw, th);
         if (sSensed.picture == 0)
            glGenTextures(1, &sSensed.picture);
         GLint before = 0;
         glGetIntegerv(GL_TEXTURE_BINDING_2D, &before);
         glBindTexture(GL_TEXTURE_2D, sSensed.picture);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
         glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, small.data());
         glBindTexture(GL_TEXTURE_2D, (GLuint)before);
         sSensed.width = tw;
         sSensed.height = th;
         sSensed.sawAt = Now();
      }

      bool Black(const Picture& p)
      {
         for (size_t i = 0; i + 2 < p.px.size(); i += 4)
            if (p.px[i] > 3 || p.px[i + 1] > 3 || p.px[i + 2] > 3)
               return false;
         return true;
      }

      struct Level
      {
         float peak = 0.0f;
         double rms = 0.0;
         size_t broken = 0, over = 0, frames = 0;
      };

      Level Measure(const std::vector<float>& l, const std::vector<float>& r)
      {
         Level v;
         double sum = 0.0;
         for (size_t i = 0; i < l.size(); i++)
         {
            const float a = std::fabs(l[i]), b = std::fabs(r[i]);
            if (!std::isfinite(a) || !std::isfinite(b))
            {
               v.broken++;
               continue;
            }
            v.peak = std::max({ v.peak, a, b });
            v.over += a > 1.0f || b > 1.0f ? 1 : 0;
            sum += 0.5 * ((double)a * a + (double)b * b);
         }
         v.frames = l.size();
         v.rms = l.empty() ? 0.0 : std::sqrt(sum / (double)l.size());
         return v;
      }

      Level Last(double seconds)
      {
         std::vector<float> l, r;
         const double rate = AudioEngine::Instance().SampleRate();
         if (rate > 0.0)
            AudioEngine::Instance().Live().Read((size_t)(seconds * rate), l, r);
         return Measure(l, r);
      }

      double Db(double v) { return std::round(200.0 * std::log10(std::max(v, 1e-9))) / 10.0; }

      double BarBeats() { return std::max(1.0, Transport::Instance().BeatsPerBar()); }
      double BeatSeconds() { return 60.0 / std::max(1.0, (double)Transport::Instance().Tempo()); }

      // Applied this early, the change is heard on the beat: one block being made and the device's own delay.
      double LeadBeats()
      {
         const double rate = AudioEngine::Instance().SampleRate();
         if (rate <= 0.0)
            return 0.0;
         return (gAudioBufferFrames + AudioEngine::Instance().OutputLatencySamples()) / rate / BeatSeconds();
      }

      // The node, its code or value before, and whether every call only sets a value.
      void Describe(Queued& q)
      {
         q.inverse.clear();
         q.structural = false;
         for (const json& call : q.calls)
         {
            const std::string m = call.value("method", std::string());
            const json p = call.value("params", json::object());
            if (m != "set_param" && m != "set")
            {
               q.structural = true;
               continue;
            }
            std::string error;
            const int index = api::ResolveNode(p.contains("index") ? p["index"] : p.value("node", json()), error);
            GraphNode* gn = index < 0 ? nullptr : FindNodeByIndex(index);
            const std::string name = p.value("name", p.value("key", std::string()));
            if (gn == nullptr || gn->node == nullptr || !p.contains("value"))
            {
               q.structural = true;
               continue;
            }
            std::vector<std::pair<std::string, std::string>> raw;
            Patch::SaveParams(gn->node.get(), raw);
            const auto it = std::find_if(raw.begin(), raw.end(), [&](const auto& kv)
                                         { return kv.first.substr(kv.first.find(' ') + 1) == name; });
            if (it == raw.end())
            {
               q.structural = true;
               continue;
            }
            q.inverse.push_back({ index, name, it->second });
            const json& value = p["value"];
            const bool code = it->first[0] == 's';
            if (code || q.edit.node.empty())
            {
               q.edit.node = NodeTitle(*gn) + (code ? "" : "." + name);
               // Saved text keeps its line breaks escaped; the screen shows lines.
               std::string old = it->second;
               for (size_t at = 0; (at = old.find("\\n", at)) != std::string::npos; at++)
                  old.replace(at, 2, "\n");
               const std::string now = value.is_string() ? value.get<std::string>() : value.dump();
               // A value reads as "old -> new"; code is shown as its lines.
               q.edit.before = code ? old : std::string();
               q.edit.after = code ? now : old + "  ->  " + now;
            }
         }
      }

      bool Call(const std::string& method, const json& params, json& out, std::string& error)
      {
         error.clear();
         return HandleRpcCommand(method, params, out, error);
      }

      void Finish(Queued q)
      {
         sDone.push_back(std::move(q));
         while (sDone.size() > (size_t)tok::live_edits_kept)
            sDone.pop_front();
      }

      void Apply(Queued q)
      {
         Describe(q);   // as the patch stands now, not as it stood when the edit was queued
         const Transport& t = Transport::Instance();
         q.edit.appliedBeat = t.Beats();
         q.edit.lateMs = t.IsPlaying() ? (q.edit.appliedBeat + LeadBeats() - q.edit.target) * BeatSeconds() * 1000.0 : 0.0;
         q.heardBefore = Last(1.0).peak > kQuiet;
         Picture p;
         q.seenBefore = ReadPicture(p) && !Black(p);
         json out;
         std::string error;
         const bool ran = Call("propose", { { "label", q.edit.label }, { "calls", q.calls } }, out, error);
         if (!ran || !out.value("ok", false))
         {
            std::string why = error;
            if (ran && out.contains("errors") && !out["errors"].empty())
               why = out["errors"][0].value("message", out["errors"][0].value("code", std::string()));
            q.edit.result = "refused: " + why;
            Finish(std::move(q));
            return;
         }
         q.undoDepth = gUndoStack.size();
         if (t.IsPlaying())
            q.watchUntil = t.Beats() + BarBeats();
         else
            q.watchSeconds = Now() + 2.0;
         Finish(std::move(q));
      }

      bool Revert(Queued& q, std::string& error)
      {
         json out;
         if (!q.structural && !q.inverse.empty())
         {
            json calls = json::array();
            for (const Value& v : q.inverse)
               calls.push_back({ { "method", "set_param" }, { "params", { { "index", v.node }, { "name", v.name }, { "value", v.text } } } });
            const bool ran = Call("propose", { { "label", "take back " + q.edit.label }, { "calls", calls } }, out, error);
            return ran && out.value("ok", false);
         }
         if (gUndoStack.size() != q.undoDepth)
         {
            error = "the patch was changed after it; use undo";
            return false;
         }
         return Call("undo", { { "any", false } }, out, error);
      }

      void Watch()
      {
         const Transport& t = Transport::Instance();
         for (Queued& q : sDone)
         {
            if (!q.edit.result.empty())
               continue;
            const bool due = q.watchUntil >= 0.0 ? t.Beats() >= q.watchUntil || !t.IsPlaying() : Now() >= q.watchSeconds;
            // Broken values are not waited out. The window starts half a beat after the change, so what played
            // before it (and its fade) does not hide a silence.
            const Level now = Last(t.IsPlaying() ? std::min(BeatSeconds() * (BarBeats() - 0.5), 4.0) : 1.0);
            if (!due && now.broken == 0)
               continue;
            std::string why;
            if (now.broken > 0)
               why = "the sound broke (NaN or infinity)";
            else if (q.heardBefore && !q.allowSilence && t.IsPlaying() && now.frames > 0 && now.peak <= kQuiet)
               why = "the sound went silent";
            std::string error;
            if (!why.empty())
               q.edit.result = Revert(q, error) ? "taken back: " + why : why + ", and it could not be taken back: " + error;
            else
            {
               q.edit.result = "landed";
               Picture p;
               if (now.over > 0)
                  q.edit.result += "; it clips";
               if (q.seenBefore && ReadPicture(p) && Black(p))
                  q.edit.result += "; the picture is now black";
            }
         }
      }

      json Row(const Queued& q)
      {
         json r = { { "id", q.edit.id }, { "label", q.edit.label }, { "lands_at_beat", q.edit.target } };
         if (q.edit.appliedBeat >= 0.0)
            r["applied_at_beat"] = q.edit.appliedBeat, r["late_ms"] = (int)std::lround(q.edit.lateMs);
         else
            r["beats_left"] = BeatsLeft(q.edit);
         r["result"] = !q.edit.result.empty() ? q.edit.result : q.edit.appliedBeat >= 0.0 ? "landed, being watched" : "waiting";
         return r;
      }

      // ---- commands ----

      bool Hear(const json& p, json& out, std::string& error)
      {
         sUsedAt = Now();
         const double rate = AudioEngine::Instance().SampleRate();
         if (rate <= 0.0)
         {
            error = "audio is off, so nothing is playing";
            return false;
         }
         std::vector<float> l, r;
         AudioEngine::Instance().Live().Read((size_t)(p.value("seconds", 4.0) * rate), l, r);
         if (l.empty())
         {
            error = "nothing has played yet";
            return false;
         }
         const Level v = Measure(l, r);
         sSensed.heard = Listen(l.size() / rate, 96);
         sSensed.heardAt = Now();
         out = { { "seconds", std::round(l.size() / rate * 100.0) / 100.0 }, { "sample_rate", rate }, { "peak_db", Db(v.peak) },
                 { "rms_db", Db(v.rms) }, { "silent", v.peak <= kQuiet }, { "clipped_samples", v.over }, { "broken_samples", v.broken },
                 { "ends_at_beat", AudioEngine::Instance().Live().EndBeat() }, { "bpm", Transport::Instance().Tempo() },
                 { "playing", Transport::Instance().IsPlaying() } };
         AudioSummary::Analyzer analyzer(rate, true);
         analyzer.Push(l.data(), r.data(), (int)l.size());
         const AudioSummary::Result result = analyzer.Finish();
         out["lufs"] = std::isfinite(result.integratedLufs) ? json(std::round(result.integratedLufs * 10.0) / 10.0) : json();
         int w = 0, h = 0;
         std::vector<uint8_t> rgba;
         if (p.value("picture", true) && analyzer.RenderDiagnosticRgba(result, w, h, rgba))
         {
            json packed;
            if (api::PackPicture(std::move(rgba), w, h, w, packed, error))
               out["png"] = packed["png"];
         }
         if (p.value("wav", false))
         {
            std::error_code ec;
            const auto path = std::filesystem::temp_directory_path(ec) / "infinite-live-heard.wav";
            AudioFileWriter writer;
            if (writer.Open(path.u8string(), rate, 2, AudioFileWriter::Format::Wav))
            {
               std::vector<float> both(l.size() + r.size());
               for (size_t i = 0; i < l.size(); i++)
                  both[i * 2] = l[i], both[i * 2 + 1] = r[i];
               writer.Append(both.data(), (int)l.size());
               writer.Close();
               out["wav"] = path.u8string();
            }
         }
         return true;
      }

      bool See(const json& p, json& out, std::string& error)
      {
         sUsedAt = Now();
         GraphNode* gn = FindNodeByIndex(OutputNodeIndex());
         std::vector<unsigned char> px;
         int w = 0, h = 0;
         api::CookNow();
         if (gn == nullptr || !ReadNodeImageRgba8(gn->node.get(), 0, true, w, h, px) || w <= 0 || h <= 0)
         {
            error = "the patch has no Output with a picture";
            return false;
         }
         out = { { "beat", Transport::Instance().Beats() } };
         KeepSeen(px, w, h);
         if (!api::PackPicture(std::move(px), w, h, p.value("size", 768), out, error))
            return false;
         // The pictures of the last moments, oldest first, side by side, so movement shows.
         if (!sPictures.empty() && p.value("history", true))
         {
            const int tw = sPictures.back().w, th = sPictures.back().h;
            std::vector<const Picture*> same;
            for (const Picture& k : sPictures)
               if (k.w == tw && k.h == th)
                  same.push_back(&k);
            constexpr size_t px4 = sizeof(uint32_t);   // RGBA
            std::vector<unsigned char> strip((size_t)tw * th * px4 * same.size());
            json beats = json::array();
            for (size_t n = 0; n < same.size(); n++)
            {
               for (int y = 0; y < th; y++)
                  std::copy_n(&same[n]->px[(size_t)y * tw * px4], (size_t)tw * px4, &strip[((size_t)y * same.size() + n) * tw * px4]);
               beats.push_back(std::round(same[n]->beat * 100.0) / 100.0);
            }
            json packed;
            if (api::PackPicture(std::move(strip), tw * (int)same.size(), th, tw * (int)same.size(), packed, error))
               out["history_png"] = packed["png"], out["history_beats"] = beats;
         }
         return true;
      }

      bool Change(const json& p, json& out, std::string& error)
      {
         sUsedAt = Now();
         if (sTaken)
         {
            error = "a person has taken over; wait until they hand back (live.status says when)";
            return false;
         }
         if (!p.contains("calls") || !p["calls"].is_array() || p["calls"].empty())
         {
            error = "calls: a list of {method, params}, as propose takes";
            return false;
         }
         Queued q;
         q.calls = p["calls"];
         q.edit.id = sNextId++;
         q.edit.label = p.value("label", std::string("live edit"));
         q.allowSilence = p.value("allow_silence", false);
         Describe(q);
         const Transport& t = Transport::Instance();
         const std::string at = p.value("at", std::string("bar"));
         const double beats = t.Beats(), step = at == "beat" ? 1.0 : BarBeats();
         // The first boundary that can still be made in time.
         q.edit.target = at == "now" || !t.IsPlaying() ? beats : std::ceil((beats + LeadBeats() + 0.05) / step) * step;
         out = { { "id", q.edit.id }, { "lands_at_beat", q.edit.target }, { "in_beats", std::max(0.0, q.edit.target - beats) } };
         sQueue.push_back(std::move(q));
         return true;
      }

      bool Status(const json&, json& out, std::string&)
      {
         sUsedAt = Now();
         json waiting = json::array(), done = json::array();
         for (const Queued& q : sQueue)
            waiting.push_back(Row(q));
         for (size_t i = sDone.size() > 8 ? sDone.size() - 8 : 0; i < sDone.size(); i++)
            done.push_back(Row(sDone[i]));
         const Transport& t = Transport::Instance();
         out = { { "playing", t.IsPlaying() }, { "bpm", t.Tempo() }, { "beat", t.Beats() }, { "beats_per_bar", BarBeats() },
                 { "paused", sPaused }, { "taken_over", sTaken }, { "waiting", waiting }, { "done", done },
                 { "audio_dropouts", AudioEngine::Instance().XrunDeadlineCount() + AudioEngine::Instance().XrunOsCount() } };
         return true;
      }

      bool TakeBack(const json&, json& out, std::string& error)
      {
         sUsedAt = Now();
         if (sTaken)
         {
            error = "a person has taken over";
            return false;
         }
         std::string said;
         if (!Back(said))
         {
            error = said;
            return false;
         }
         out = { { "took_back", said } };
         return true;
      }

      bool Screen(const json& p, json& out, std::string&)
      {
         ShowScreen(p.value("show", true));
         out = { { "shown", sScreen } };
         return true;
      }
   }

   void Tick()
   {
      const Transport& t = Transport::Instance();
      if (!sPaused && !sTaken && !sQueue.empty() &&
          (!t.IsPlaying() || t.Beats() + LeadBeats() >= sQueue.front().edit.target))
      {
         Queued q = std::move(sQueue.front());
         sQueue.pop_front();
         Apply(std::move(q));
      }
      Watch();
      if ((sScreen || Now() - sUsedAt < kActiveFor) && Now() - sSawAt >= kSeeEvery)
      {
         sSawAt = Now();
         Picture p;
         if (ReadPicture(p))
         {
            sPictures.push_back(std::move(p));
            while (sPictures.size() > kKept)
               sPictures.pop_front();
         }
      }
   }

   const Edit* Waiting() { return sQueue.empty() ? nullptr : &sQueue.front().edit; }
   const Edit* Latest()
   {
      for (auto it = sDone.rbegin(); it != sDone.rend(); ++it)
         if (it->edit.appliedBeat >= 0.0)
            return &it->edit;
      return nullptr;
   }
   double BeatsLeft(const Edit& e) { return std::max(0.0, e.target - Transport::Instance().Beats()); }

   bool Paused() { return sPaused; }
   void SetPaused(bool on)
   {
      sPaused = on;
      // Held edits move to the next bar rather than landing the moment play resumes, off the beat.
      if (!on)
         for (Queued& q : sQueue)
            if (q.edit.target < Transport::Instance().Beats())
               q.edit.target = std::ceil((Transport::Instance().Beats() + LeadBeats() + 0.05) / BarBeats()) * BarBeats();
   }
   bool TakenOver() { return sTaken; }
   void SetTakenOver(bool on)
   {
      sTaken = on;
      if (on)
         sQueue.clear();   // the agent asks again if it still wants them
   }

   bool Back(std::string& said)
   {
      for (auto it = sDone.rbegin(); it != sDone.rend(); ++it)
      {
         const bool stands = it->edit.result.empty() || it->edit.result.rfind("landed", 0) == 0;
         if (!stands)
            continue;
         std::string error;
         if (!Revert(*it, error))
         {
            said = error;
            return false;
         }
         it->edit.result = "taken back: asked";
         said = it->edit.label;
         return true;
      }
      said = "there is no live edit to take back";
      return false;
   }

   bool ScreenShown() { return sScreen; }
   const Sensed& AgentSensed() { return sSensed; }
   void ShowScreen(bool on) { sScreen = on; }

   Heard Listen(double seconds, int slices)
   {
      Heard h;
      std::vector<float> l, r;
      const double rate = AudioEngine::Instance().SampleRate();
      if (rate <= 0.0 || slices <= 0)
         return h;
      AudioEngine::Instance().Live().Read((size_t)(seconds * rate), l, r);
      if (l.empty())
         return h;
      const Level v = Measure(l, r);
      h.any = true;
      h.peakDb = (float)Db(v.peak);
      h.rmsDb = (float)Db(v.rms);
      h.envelope.assign((size_t)slices, 0.0f);
      for (size_t i = 0; i < l.size(); i++)
      {
         float& slot = h.envelope[i * (size_t)slices / l.size()];
         slot = std::max(slot, std::min(1.0f, std::fabs(l[i])));
      }
      return h;
   }
}

namespace app::api
{
   void DeclareLive()
   {
      const auto add = [](const char* name, const char* about, const char* args, const char* returns, const char* example, Cost cost, Run run)
      { Declare({ name, "live", about, args, returns, example, false, cost, std::move(run), {} }); };
      add("live.hear", "Listen to what is playing now: the real output of the last seconds, measured, with a spectrogram",
          "seconds:number[0.2,10]=4 picture:bool=true wav:bool=false {also write it to a WAV file}",
          "peak_db, rms_db, lufs, silent, clipped_samples, broken_samples, ends_at_beat, png, wav", R"j({"seconds":2})j", Cost::Cook, live::Hear);
      add("live.see", "Look at the picture playing now, and the last few half a second apart",
          "size:int[16,4096]=768 history:bool=true", "png, history_png, history_beats, beat", R"j({"size":512})j", Cost::Cook, live::See);
      add("live.edit", "Change the running patch on the beat; the edit is watched and taken back if the sound breaks or goes silent",
          "calls:list! {as propose takes them} at:now|beat|bar=bar label:text=live_edit allow_silence:bool=false",
          "id, lands_at_beat, in_beats", R"j({"label":"darker","calls":[{"method":"set_param","params":{"node":"tone","name":"volume","value":0.5}}]})j",
          Cost::Instant, live::Change);
      add("live.status", "The beat now, edits waiting and what became of the last ones, dropouts", "",
          "playing, bpm, beat, waiting, done, paused, taken_over, audio_dropouts", "{}", Cost::Instant, live::Status);
      add("live.back", "Take back the last live edit", "", "took_back", "{}", Cost::Instant, live::TakeBack);
      add("live.screen", "Show or hide the screen a person watches", "show:bool=true", "shown", R"j({"show":true})j", Cost::Instant, live::Screen);
   }
}
