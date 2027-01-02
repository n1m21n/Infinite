#include "app/graph/Live.h"

#include "app/AppShared.h"
#include "app/graph/ApiRegistry.h"
#include "app/ui/design/UiFmt.h"
#include "audio/AudioEngine.h"
#include "audio/AudioFileWriter.h"
#include "audio/NoteTap.h"
#include "audio/PartTap.h"
#include "nodes/LooperNode.h"
#include "nodes/Scene2DNode.h"
#include "nodes/Scene3DNode.h"
#include "core/AudioSummary.h"
#include "core/Transport.h"

#include <set>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>

namespace app
{
   // The command handlers under the agent's wrapper (Rpc.cpp).
   bool HandleRpcCommandUnguarded(const std::string& method, const nlohmann::json& params, nlohmann::json& outResult, std::string& outError);
}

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
         int tries = 0;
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
      std::set<uint64_t> sHeld;
      std::set<uint64_t> sMuted, sSoloed;
      std::set<std::pair<uint64_t, std::string>> sKnobs;   // turned by the person, theirs until released
      std::map<uint64_t, Mix> sMix;
      struct Meter
      {
         float level = 0.0f;
         double at = 0.0, clipAt = -1e9;
      };
      std::map<uint64_t, Meter> sMeters;                   // 0: the whole mix
      std::map<uint64_t, uint64_t> sLoops;                 // mic -> its looper

      std::string Knob(const std::string& name) { return name.rfind("p.", 0) == 0 ? name.substr(2) : name; }

      float Fall(uint64_t uid, float now, bool& clipped)
      {
         Meter& m = sMeters[uid];
         const double t = ImGui::GetTime();
         const float kept = m.level * std::pow(tok::live_meter_fall, (float)std::min(1.0, t - m.at));
         m.level = std::max(now, kept < 0.001f ? 0.0f : kept);
         m.at = t;
         if (now >= 1.0f)
            m.clipAt = t;
         clipped = t - m.clipAt < tok::live_clip_seconds;
         return m.level;
      }
      bool sActing = false;                  // the person is making the change, so their holds do not apply
      Sensed sSensed;
      std::vector<LogEntry> sChanges;          // oldest first
      int sNextChange = 1;

      // The bar being gathered, and the ones rated.
      struct Raw
      {
         const void* queue;
         double beat;
         int pitch, voice;
         float velocity;
         bool on;
      };
      std::deque<Raw> sRaw;
      std::deque<Raw> sShown;                // the last few bars of notes, for the lanes
      std::deque<score::Bar> sBars;
      std::vector<score::Frame> sFrames;
      uint64_t sNotesRead = 0;
      double sBarStart = -1.0;               // beat the bar being gathered began; -1: none
      double sSampledAt = -1e9;
      double sRatingMs = 0.0;                // how long the last bar took to rate, on the main thread

      double Now() { return ImGui::GetTime(); }

      void MarkUndone(int edit)
      {
         for (LogEntry& c : sChanges)
            if (c.edit == edit)
               c.undone = true;
      }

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

      double BarBeats() { return std::max(1.0, Transport::Instance().BeatsPerBar()); }
      double BeatSeconds() { return 60.0 / std::max(1.0, (double)Transport::Instance().Tempo()); }

      void ReadNotes()
      {
         const uint64_t count = NoteTap::gCount.load(std::memory_order_acquire);
         if (count - sNotesRead > NoteTap::kSlots)
            sNotesRead = count - NoteTap::kSlots;
         for (; sNotesRead < count; sNotesRead++)
         {
            NoteTap::Slot& s = NoteTap::gSlots[sNotesRead % NoteTap::kSlots];
            if (s.seq.load(std::memory_order_acquire) != sNotesRead + 1)
               break;   // still being written: next frame
            sRaw.push_back({ s.queue.load(), s.beat.load(), s.note.load(), s.voice.load(), s.velocity.load(), s.on.load() });
            sShown.push_back(sRaw.back());
         }
         while (sRaw.size() > NoteTap::kSlots)
            sRaw.pop_front();
         while (!sShown.empty() && (sShown.size() > NoteTap::kSlots || sShown.front().beat < Transport::Instance().Beats() - BarBeats() * 6.0))
            sShown.pop_front();
      }

      // The output picture made small on the GPU and read back, cheap enough to do thirty times a second.
      bool ReadSmall(score::Frame& f)
      {
         GraphNode* gn = FindNodeByIndex(OutputNodeIndex());
         if (gn == nullptr)
            return false;
         const unsigned int tex = gn->node->GetOutputTexture();
         const int w = gn->node->GetOutputWidth(), h = gn->node->GetOutputHeight();
         if (tex == 0 || w <= 0 || h <= 0)
            return false;
         static GLuint fbos[2] = { 0, 0 }, small = 0;
         GLint read = 0, draw = 0, bound = 0;
         glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
         glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
         glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
         if (small == 0)
         {
            glGenFramebuffers(2, fbos);
            glGenTextures(1, &small);
            glBindTexture(GL_TEXTURE_2D, small);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (int)tok::live_small_w, (int)tok::live_small_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
         }
         const bool scissor = glIsEnabled(GL_SCISSOR_TEST);
         glDisable(GL_SCISSOR_TEST);
         glBindFramebuffer(GL_READ_FRAMEBUFFER, fbos[0]);
         glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
         glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbos[1]);
         glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, small, 0);
         glBlitFramebuffer(0, 0, w, h, 0, 0, (int)tok::live_small_w, (int)tok::live_small_h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
         glBindFramebuffer(GL_READ_FRAMEBUFFER, fbos[1]);
         f.rgba.resize((size_t)(int)tok::live_small_w * (int)tok::live_small_h * sizeof(uint32_t));
         glReadPixels(0, 0, (int)tok::live_small_w, (int)tok::live_small_h, GL_RGBA, GL_UNSIGNED_BYTE, f.rgba.data());
         glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read);
         glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)draw);
         glBindTexture(GL_TEXTURE_2D, (GLuint)bound);
         if (scissor)
            glEnable(GL_SCISSOR_TEST);
         return true;
      }

      // The id the author gave the node ("bass"), else its title, numbered when several share it ("field synth 2").
      std::string PartName(const GraphNode& gn)
      {
         if (!gn.patchId.empty())
            return gn.patchId;
         const std::string title = NodeTitle(gn);
         int before = 0;
         for (const GraphNode& other : gNodes)
            before += other.index < gn.index && NodeTitle(other) == title ? 1 : 0;
         return before > 0 ? title + " " + std::to_string(before + 1) : title;
      }

      // Which node plays into each note queue, by name.
      std::map<const void*, std::string> Voices()
      {
         std::map<const void*, std::string> out;
         for (const GraphNode& gn : gNodes)
         {
            AudioNode* a = nullptr;
            if (auto* s = dynamic_cast<INoteSource*>(gn.node.get()))
               a = s->GetAudioNode();
            else if (auto* s2 = dynamic_cast<IAudioSource*>(gn.node.get()))
               a = s2->GetAudioNode();
            if (a == nullptr)
               a = gn.node->AudioNodeForNotePorts();
            if (a == nullptr)
               continue;
            for (int slot = 0; slot < AudioNode::kMaxNoteOutSlots; slot++)
               if (const NoteEventQueue* q = a->NoteOutbox(slot))
                  out[q] = PartName(gn);
         }
         return out;
      }

      // Rates the bar that has just finished playing, and settles what waiting edits wanted of it.
      void RateBar(double start, double beatsPerBar)
      {
         score::Input in;
         in.beatsPerBar = beatsPerBar;
         in.width = (int)tok::live_small_w, in.height = (int)tok::live_small_h;
         in.previous = sBars.empty() ? nullptr : &sBars.back();
         in.sampleRate = AudioEngine::Instance().SampleRate();
         const double beat = BeatSeconds();
         if (in.sampleRate > 0.0)
         {
            std::vector<float> l, r;
            const double since = AudioEngine::Instance().Live().EndBeat() - start;
            AudioEngine::Instance().Live().Read((size_t)(std::max(0.0, since) * beat * in.sampleRate), l, r);
            const size_t n = std::min(l.size(), (size_t)(beatsPerBar * beat * in.sampleRate));
            in.left.assign(l.begin(), l.begin() + n);
            in.right.assign(r.begin(), r.begin() + n);
         }
         const std::map<const void*, std::string> voices = Voices();
         std::map<int, size_t> open;
         for (const Raw& e : sRaw)
         {
            const double at = e.beat - start;
            if (e.on && at >= -0.02 && at < beatsPerBar - 0.02)
            {
               const auto v = voices.find(e.queue);
               open[e.voice] = in.notes.size();
               in.notes.push_back({ v == voices.end() ? "notes" : v->second, std::max(0.0, at), 0.0, e.pitch, e.velocity });
            }
            else if (!e.on && open.count(e.voice))
               in.notes[open[e.voice]].length = at - in.notes[open[e.voice]].beat, open.erase(e.voice);
         }
         while (!sRaw.empty() && sRaw.front().beat < start + beatsPerBar - 0.02)
            sRaw.pop_front();
         for (score::Frame& f : sFrames)
            if (f.beat >= start && f.beat < start + beatsPerBar)
               f.beat -= start, in.frames.push_back(std::move(f));
         sFrames.clear();
         score::Bar bar = score::Rate(in);
         bar.number = (int)std::lround(start / beatsPerBar) + 1;
         bar.startBeat = start;
         sBars.push_back(std::move(bar));
         while (sBars.size() > (size_t)tok::live_edits_kept)
            sBars.pop_front();

         const score::Bar& after = sBars.back();
         for (Queued& q : sDone)
         {
            if (q.edit.wants.empty() || !q.edit.verdicts.empty() || q.edit.appliedBeat < 0.0 || q.edit.result.rfind("refused", 0) == 0 ||
                after.startBeat < q.edit.appliedBeat - 0.25 || q.edit.result.rfind("taken back", 0) == 0)
               continue;
            const score::Bar* before = nullptr;
            for (const score::Bar& b : sBars)
               if (b.startBeat + beatsPerBar <= q.edit.appliedBeat + 0.25)
                  before = &b;
            for (const std::string& want : q.edit.wants)
            {
               bool met = false;
               q.edit.verdicts.push_back(before == nullptr ? want + ": no bar was measured before it"
                                                           : score::Judge(want, *before, after, met));
               q.edit.wantsMet += met ? 1 : 0;
            }
         }
      }

      // Notes and pictures as they come, and a rating each time a bar ends.
      void Gather()
      {
         ReadNotes();
         const Transport& t = Transport::Instance();
         const bool active = sScreen || Now() - sUsedAt < kActiveFor;
         if (!active || !t.IsPlaying())
         {
            sBarStart = -1.0;
            sFrames.clear();
            sRaw.clear();
            return;
         }
         const double beats = t.Beats(), perBar = BarBeats(), start = std::floor(beats / perBar) * perBar;
         if (sBarStart < 0.0 || beats < sBarStart - perBar)
         {
            // A bar is only rated if it was gathered from its start: begin with the next one.
            sBarStart = start + perBar;
            sBars.clear();
            sFrames.clear();
         }
         else if (beats >= sBarStart + perBar + 0.15)
         {
            std::vector<score::Frame> next;
            for (score::Frame& f : sFrames)
               if (f.beat >= sBarStart + perBar)
                  next.push_back(f);
            const auto began = std::chrono::steady_clock::now();
            RateBar(sBarStart, perBar);
            sRatingMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
            sFrames = std::move(next);
            sBarStart += perBar;
            if (beats >= sBarStart + perBar)
               sBarStart = -1.0;   // the transport jumped
         }
         if (Now() - sSampledAt >= 1.0 / 30.0 && beats >= sBarStart)
         {
            sSampledAt = Now();
            score::Frame f;
            f.beat = beats;
            if (ReadSmall(f))
               sFrames.push_back(std::move(f));
         }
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


      // Applied this early, the change is heard on the beat: one block being made and the device's own delay.
      double LeadBeats()
      {
         const double rate = AudioEngine::Instance().SampleRate();
         if (rate <= 0.0)
            return 0.0;
         return (gAudioBufferFrames + AudioEngine::Instance().OutputLatencySamples()) / rate / BeatSeconds();
      }

      // The node, its code or value before, and whether every call only sets a value.
      // A saved number without its float tail ("0.400000006" reads as 0.4); other text as it is.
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
               q.edit.node = PartName(*gn) + (code ? "" : "." + name);
               // Saved text keeps its line breaks escaped; the screen shows lines.
               std::string old = it->second;
               for (size_t at = 0; (at = old.find("\\n", at)) != std::string::npos; at++)
                  old.replace(at, 2, "\n");
               const std::string now = value.is_string() ? value.get<std::string>() : value.dump();
               // A value reads as "old -> new"; code is shown as its lines.
               q.edit.before = code ? old : std::string();
               q.edit.after = code ? now : ShortValue(old) + " to " + ShortValue(now);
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
         const unsigned long long depth = HistoryCurrentDepth();
         const bool ran = Call("propose", { { "label", q.edit.label }, { "calls", q.calls } }, out, error);
         if (!ran || !out.value("ok", false))
         {
            std::string why = error;
            if (ran && out.contains("errors") && !out["errors"].empty())
               why = out["errors"][0].value("message", out["errors"][0].value("code", std::string()));
            // A node's controls appear once it has been drawn: try again next frame, a few times.
            if (why.find("retry on the next frame") != std::string::npos && ++q.tries < (int)tok::live_edits_kept)
            {
               q.edit.appliedBeat = -1.0;
               sQueue.push_front(std::move(q));
               return;
            }
            q.edit.result = "refused: " + why;
            Finish(std::move(q));
            return;
         }
         q.undoDepth = gUndoStack.size();
         LogEntry c;
         c.what = q.edit.label;
         c.edit = q.edit.id;
         c.undoable = true;
         c.depth = depth;
         c.structural = q.structural || q.inverse.empty();
         for (const Value& v : q.inverse)
            if (const GraphNode* gn = FindNodeByIndex(v.node))
            {
               c.was.push_back({ gn->uid, v.name, v.text });
               c.uid = gn->uid;
            }
         if (c.uid == 0)
            c.layer = q.edit.node;   // else the layer's own name, as everywhere in the list
         Note(std::move(c));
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
            else if (q.heardBefore && !q.allowSilence && sMuted.empty() && sSoloed.empty() && t.IsPlaying() && now.frames > 0 && now.peak <= kQuiet)
               why = "the sound went silent";
            std::string error;
            if (!why.empty())
            {
               const bool reverted = Revert(q, error);
               q.edit.result = reverted ? "taken back: " + why : why + ", and it could not be taken back: " + error;
               if (reverted)
                  MarkUndone(q.edit.id);
            }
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
         if (!q.edit.wants.empty())
            r["wants"] = q.edit.wants;
         if (!q.edit.verdicts.empty())
            r["verdicts"] = q.edit.verdicts, r["wants_met"] = q.edit.wantsMet;
         return r;
      }

      // ---- commands ----

      // The node that makes a part's sound.
      const GraphNode* OwnerOf(const AudioNode* audio)
      {
         for (const GraphNode& gn : gNodes)
         {
            AudioNode* a = nullptr;
            if (auto* s = dynamic_cast<IAudioSource*>(gn.node.get()))
               a = s->GetAudioNode();
            else if (auto* s2 = dynamic_cast<INoteSource*>(gn.node.get()))
               a = s2->GetAudioNode();
            if (a == nullptr)
               a = gn.node->AudioNodeForNotePorts();
            if (a == audio)
               return &gn;
         }
         return nullptr;
      }

      // A ring for every part that has none, so a layer can be heard on its own once an agent is about.
      void KeepLayers()
      {
         const double rate = AudioEngine::Instance().SampleRate();
         if (rate <= 0.0)
            return;
         for (PartTap::Part& part : PartTap::gParts)
            if (part.node.load() != nullptr && part.ring.load() == nullptr)
               part.ring.store(new LiveTap((size_t)(rate * tok::live_layer_kept_seconds),
                                           (size_t)(rate * (tok::live_layer_kept_seconds - tok::live_layer_clear_seconds))),
                               std::memory_order_release);
      }

      bool ReadLayer(const std::string& name, size_t frames, std::vector<float>& l, std::vector<float>& r, std::string& error)
      {
         KeepLayers();
         std::string known;
         for (PartTap::Part& part : PartTap::gParts)
         {
            const AudioNode* audio = part.node.load();
            const GraphNode* owner = audio == nullptr ? nullptr : OwnerOf(audio);
            if (owner == nullptr)
               continue;
            const std::string is = PartName(*owner);
            if (is != name)
            {
               known += (known.empty() ? "" : ", ") + is;
               continue;
            }
            if (const LiveTap* ring = part.ring.load())
            {
               const uint64_t first = ring->Read(frames, l, r), since = part.since.load();
               const size_t drop = since > first ? (size_t)std::min<uint64_t>(since - first, l.size()) : 0;
               l.erase(l.begin(), l.begin() + drop);
               r.erase(r.begin(), r.begin() + drop);
            }
            return true;
         }
         error = "no layer called " + name + (known.empty() ? "; nothing makes sound yet" : "; the layers are " + known);
         return false;
      }

      Heard Outline(const std::vector<float>& l, const std::vector<float>& r, int slices)
      {
         Heard h;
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
         const size_t want = (size_t)(p.value("seconds", 4.0) * rate);
         const std::string layer = p.value("layer", std::string());
         if (layer.empty())
            AudioEngine::Instance().Live().Read(want, l, r);
         else if (!ReadLayer(layer, want, l, r, error))
            return false;
         if (l.empty())
         {
            error = layer.empty() ? "nothing has played yet" : "started keeping " + layer + "'s sound just now; ask again in a few seconds";
            return false;
         }
         const Level v = Measure(l, r);
         sSensed.heard = Outline(l, r, 96);
         sSensed.heardAt = Now();
         out = { { "seconds", std::round(l.size() / rate * 100.0) / 100.0 }, { "sample_rate", rate }, { "peak_db", Db(v.peak) },
                 { "rms_db", Db(v.rms) }, { "silent", v.peak <= kQuiet }, { "clipped_samples", v.over }, { "broken_samples", v.broken },
                 { "ends_at_beat", AudioEngine::Instance().Live().EndBeat() }, { "bpm", Transport::Instance().Tempo() },
                 { "playing", Transport::Instance().IsPlaying() } };
         if (!layer.empty())
            out["layer"] = layer;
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
         if (p.contains("want"))
            for (const json& w : p["want"].is_array() ? p["want"] : json::array({ p["want"] }))
            {
               if (!w.is_string() || !score::Known(w.get<std::string>()))
               {
                  error = "want: one or more of " + score::Wants();
                  return false;
               }
               q.edit.wants.push_back(w.get<std::string>());
            }
         if (Refused("propose", { { "calls", q.calls } }, error))
            return false;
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

      bool Score(const json& p, json& out, std::string& error)
      {
         sUsedAt = Now();
         if (!Transport::Instance().IsPlaying())
         {
            error = "the transport is stopped, so there are no bars";
            return false;
         }
         json bars = json::array();
         std::string text;
         const int want = p.value("bars", 1);
         for (size_t i = sBars.size() > (size_t)want ? sBars.size() - want : 0; i < sBars.size(); i++)
         {
            const score::Bar& b = sBars[i];
            json parts = json::object(), measures = json::object();
            for (const score::Part& part : b.parts)
               parts[part.name] = { { "points", part.points }, { "word", part.word }, { "value", part.value }, { "unit", part.unit } };
            for (const auto& [name, value] : b.measures)
               measures[name] = value;
            bars.push_back({ { "bar", b.number }, { "score", b.points < 0 ? json() : json(b.points) }, { "parts", parts }, { "measures", measures } });
            text += (text.empty() ? "" : "\n") + score::Text(b);
         }
         out = { { "text", bars.empty() ? "no whole bar has played since listening began: ask again in a bar or two" : text }, { "bars", bars } };
         return true;
      }

      json Names(const std::set<uint64_t>& set)
      {
         json names = json::array();
         for (uint64_t uid : set)
            if (FindNodeByUid(uid) != nullptr)
               names.push_back(NodeName(uid));
         return names;
      }

      bool Status(const json& p, json& out, std::string&)
      {
         sUsedAt = Now();
         json waiting = json::array(), done = json::array();
         for (const Queued& q : sQueue)
            waiting.push_back(Row(q));
         for (size_t i = sDone.size() > 8 ? sDone.size() - 8 : 0; i < sDone.size(); i++)
            done.push_back(Row(sDone[i]));
         const Transport& t = Transport::Instance();
         json changes = json::array();
         const int since = p.value("since", 0);
         for (const LogEntry& c : sChanges)
            if (c.id > since)
            {
               json row = { { "id", c.id }, { "by", c.person ? "person" : "agent" }, { "beat", std::round(c.beat * 100.0) / 100.0 },
                            { "layer", c.layer }, { "what", c.what } };
               if (c.undone)
                  row["undone"] = true;
               changes.push_back(std::move(row));
            }
         json knobs = json::object(), mixes = json::object();
         for (const auto& [uid, name] : sKnobs)
            if (const std::string layer = NodeName(uid); !layer.empty())
               knobs[layer].push_back(name);
         for (const auto& [uid, mix] : sMix)
            if (const std::string layer = NodeName(uid); !layer.empty())
               mixes[layer] = { { "volume_db", std::round(VolumeDb(mix.volume) * 10.0f) / 10.0f }, { "pan", std::round(mix.pan * 100.0f) / 100.0f } };
         out = { { "playing", t.IsPlaying() }, { "bpm", t.Tempo() }, { "beat", t.Beats() }, { "beats_per_bar", BarBeats() },
                 { "seq", sNextChange - 1 }, { "changes", changes }, { "muted", Names(sMuted) }, { "soloed", Names(sSoloed) }, { "held_knobs", knobs }, { "mix", mixes },
                 { "paused", sPaused }, { "held", Names(sHeld) }, { "rating_ms", (int)std::lround(sRatingMs) }, { "taken_over", sTaken }, { "waiting", waiting }, { "done", done },
                 { "audio_dropouts", AudioEngine::Instance().XrunDeadlineCount() + AudioEngine::Instance().XrunOsCount() } };
         return true;
      }

      bool TakeBack(const json& p, json& out, std::string& error)
      {
         sUsedAt = Now();
         if (p.contains("to"))
         {
            std::string said;
            if (!GoBack(p.value("to", 0), false, said))
            {
               error = said;
               return false;
            }
            out = { { "took_back", said } };
            return true;
         }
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

   namespace
   {
      void ApplySilence();
      void ApplyMixes();
      bool Silenced(const GraphNode& gn);
   }

   void Tick()
   {
      ApplySilence();
      ApplyMixes();
      const Transport& t = Transport::Instance();
      if (!sPaused && !sTaken && !sQueue.empty() &&
          (!t.IsPlaying() || t.Beats() + LeadBeats() >= sQueue.front().edit.target))
      {
         Queued q = std::move(sQueue.front());
         sQueue.pop_front();
         Apply(std::move(q));
      }
      Watch();
      Gather();
      if (Now() - sUsedAt < kActiveFor)
         KeepLayers();
      TickRecording();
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
      if (on != sPaused)
         Noted(0, on ? "paused your changes" : "let your changes play on");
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
      if (on != sTaken)
         Noted(0, on ? "took over" : "handed back");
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
         MarkUndone(it->edit.id);
         said = it->edit.label;
         return true;
      }
      said = "there is no live edit to take back";
      return false;
   }

   std::string ShortValue(const std::string& text)
   {
      char* end = nullptr;
      const double v = std::strtod(text.c_str(), &end);
      if (text.empty() || end == nullptr || *end != '\0')
         return text;
      const double round = std::round(v * 10000.0) / 10000.0;
      return round == std::floor(round) ? std::to_string((long long)round) : json(round).dump();
   }

   LogEntry* LastChange() { return sChanges.empty() ? nullptr : &sChanges.back(); }
   const std::vector<LogEntry>& Changes() { return sChanges; }

   int Note(LogEntry change)
   {
      change.id = sNextChange++;
      change.beat = Transport::Instance().Beats();
      if (change.layer.empty() && change.uid != 0)
         change.layer = NodeName(change.uid);
      sChanges.push_back(std::move(change));
      if (sChanges.size() > (size_t)tok::live_changes_kept)
         sChanges.erase(sChanges.begin());
      return sChanges.back().id;
   }

   void Noted(uint64_t uid, const std::string& what)
   {
      LogEntry c;
      c.person = true;
      c.uid = uid;
      c.what = what;
      Note(std::move(c));
   }

   bool GoBack(int id, bool person, std::string& said)
   {
      std::vector<LogEntry*> newer;   // newest first
      for (auto it = sChanges.rbegin(); it != sChanges.rend() && it->id > id; ++it)
         if (it->undoable && !it->undone)
            newer.push_back(&*it);
      if (newer.empty())
      {
         said = "there is nothing newer to take back";
         return false;
      }
      if (!person)
      {
         if (sTaken)
         {
            said = "a person has taken over";
            return false;
         }
         for (const LogEntry* c : newer)
            if (c->person)
            {
               said = "the person changed " + c->layer + " after that, and it stays; go back no further than change " + std::to_string(c->id);
               return false;
            }
      }
      std::unique_ptr<Acting> acting = person ? std::make_unique<Acting>() : nullptr;
      const auto call = [&](const std::string& method, const json& params, std::string& error)
      {
         json out;
         error.clear();
         return person ? HandleRpcCommandUnguarded(method, params, out, error) : HandleRpcCommand(method, params, out, error);
      };
      // A change of the patch's shape is only undone by the undo list, which takes everything after it with it.
      const LogEntry* shape = nullptr;
      for (const LogEntry* c : newer)
         if (c->structural)
            shape = c;
      std::string error;
      if (shape != nullptr)
      {
         while (HistoryCurrentDepth() > shape->depth && !gUndoStack.empty())
            if (!call("undo", { { "any", person } }, error))
            {
               said = error;
               return false;
            }
         if (HistoryCurrentDepth() > shape->depth)
         {
            said = "that is further back than undo reaches";
            return false;
         }
      }
      // The values older than that one (or all of them), oldest winning, set in one go so nothing restarts.
      std::map<std::pair<uint64_t, std::string>, std::string> values;
      for (const LogEntry* c : newer)
         if (shape == nullptr || c->id < shape->id)
            for (const LogEntry::Was& w : c->was)
               values[{ w.uid, w.name }] = w.value;
      json calls = json::array();
      for (const auto& [at, value] : values)
         if (const GraphNode* gn = FindNodeByUid(at.first))
         {
            if (at.second == kInputChoice)
               PersonChooseInput(at.first, std::atoi(value.c_str()), false);
            else
               calls.push_back({ { "method", "set_param" }, { "params", { { "index", gn->index }, { "name", at.second }, { "value", value } } } });
         }
      if (!calls.empty() && !call("propose", { { "label", "go back" }, { "calls", calls } }, error))
      {
         said = error;
         return false;
      }
      int count = 0;
      for (LogEntry* c : newer)
      {
         c->undone = true;
         count++;
         for (Queued& q : sDone)
            if (q.edit.id == c->edit)
               q.edit.result = "taken back: asked";
      }
      said = "took back " + std::to_string(count) + (count == 1 ? " change" : " changes");
      LogEntry c;
      c.person = person;
      c.what = said;
      Note(std::move(c));
      return true;
   }

   bool Muted(uint64_t uid) { return sMuted.count(uid) > 0; }
   bool Soloed(uint64_t uid) { return sSoloed.count(uid) > 0; }
   void SetMuted(uint64_t uid, bool on)
   {
      if (on != Muted(uid))
         Noted(uid, on ? "muted" : "unmuted");
      if (on)
         sMuted.insert(uid);
      else
         sMuted.erase(uid);
   }
   void SetSoloed(uint64_t uid, bool on)
   {
      if (on != Soloed(uid))
         Noted(uid, on ? "soloed" : "unsoloed");
      if (on)
         sSoloed.insert(uid);
      else
         sSoloed.erase(uid);
   }

   bool ScreenShown() { return sScreen; }
   const Sensed& AgentSensed() { return sSensed; }

   namespace
   {
      // Whether sound or notes get from one node to another along the cables.
      bool Reaches(const INode* from, const INode* to, int depth = 0)
      {
         if (from == to)
            return true;
         if (to == nullptr || depth > (int)tok::live_edits_kept)
            return false;
         INode* node = const_cast<INode*>(to);
         for (int slot = 0; slot < kMaxAudioSlots; slot++)
            if (AudioCable* c = node->AudioInputSlot(slot); c != nullptr && c->IsConnected() && Reaches(from, c->GetSource(), depth + 1))
               return true;
         for (int slot = 0; slot < kMaxNoteSlots; slot++)
            if (NoteCable* c = node->NoteInputSlot(slot); c != nullptr && c->IsConnected() && Reaches(from, c->GetSource(), depth + 1))
               return true;
         return false;
      }

   }

   namespace
   {
      // The edit whose nodes get marked: the one waiting, else the one that just landed.
      const Queued* Marked()
      {
         if (!sQueue.empty())
            return &sQueue.front();
         if (!sDone.empty() && Transport::Instance().Beats() - sDone.back().edit.appliedBeat < BarBeats() * 2.0)
            return &sDone.back();
         return nullptr;
      }

      std::vector<const INode*> Touched(const Queued* edit)
      {
         std::vector<const INode*> out;
         if (edit == nullptr)
            return out;
         for (const json& call : edit->calls)
         {
            const json p = call.value("params", json::object());
            std::string error;
            const int index = api::ResolveNode(p.contains("index") ? p["index"] : p.value("node", json()), error);
            if (const GraphNode* gn = index < 0 ? nullptr : FindNodeByIndex(index))
               out.push_back(gn->node.get());
         }
         return out;
      }

      // The nodes whose picture or shape goes straight into this one.
      std::vector<GraphNode*> Feeders(GraphNode& gn)
      {
         std::vector<const void*> from;
         for (int slot = 0; slot < InputCountFor(gn); slot++)
         {
            if (ImageCable* c = CableFor(gn, slot); c != nullptr && c->IsConnected())
               from.push_back((const void*)c->GetSource());
            if (IGeometrySource** g = gn.node->GeometryInputSlot(slot); g != nullptr && *g != nullptr)
               from.push_back((const void*)dynamic_cast<INode*>(*g));
         }
         std::vector<GraphNode*> out;
         for (GraphNode& other : gNodes)
            if (std::find(from.begin(), from.end(), (const void*)other.node.get()) != from.end())
               out.push_back(&other);
         return out;
      }

      // Muted, or not part of any soloed layer's signal.
      bool Silenced(const GraphNode& gn)
      {
         if (sMuted.count(gn.uid) > 0)
            return true;
         if (sSoloed.empty())
            return false;
         for (uint64_t uid : sSoloed)
            if (const GraphNode* solo = FindNodeByUid(uid))
               if (Reaches(gn.node.get(), solo->node.get()) || Reaches(solo->node.get(), gn.node.get()))
                  return false;
         return true;
      }

      // Tells the audio thread which nodes to keep quiet. Only instruments are cut by a solo: what feeds and what
      // follows a soloed one keeps playing.
      // The faders, onto the nodes that make each layer's sound.
      void ApplyMixes()
      {
         if (!sScreen)
            sMix.clear();
         static bool sWasMixed = false;
         if (sMix.empty() && !sWasMixed)
            return;
         for (const GraphNode& gn : gNodes)
         {
            auto* source = dynamic_cast<IAudioSource*>(gn.node.get());
            AudioNode* audio = source != nullptr ? source->GetAudioNode() : nullptr;
            if (audio == nullptr)
               continue;
            const auto it = sMix.find(gn.uid);
            const Mix mix = it != sMix.end() ? it->second : Mix();
            const float gain = std::pow(mix.volume / Mix::kUnity, 3.0f);
            audio->mixLeft.store(gain * std::min(1.0f, 1.0f - mix.pan), std::memory_order_relaxed);
            audio->mixRight.store(gain * std::min(1.0f, 1.0f + mix.pan), std::memory_order_relaxed);
         }
         sWasMixed = !sMix.empty();
      }

      void ApplySilence()
      {
         if (!sScreen)
            sMuted.clear(), sSoloed.clear();
         static bool sWasQuiet = false;
         const AudioNode* quiet[AudioEngine::kSilenced] = {};
         int count = 0;
         if (!sMuted.empty() || !sSoloed.empty())
            for (const GraphNode& gn : gNodes)
            {
               auto* source = dynamic_cast<IAudioSource*>(gn.node.get());
               const bool lane = Pinned(gn.uid) || (source != nullptr && Feeders(const_cast<GraphNode&>(gn)).empty());
               if (source != nullptr && source->GetAudioNode() != nullptr && count < AudioEngine::kSilenced &&
                   (sMuted.count(gn.uid) > 0 || (lane && Silenced(gn))))
                  quiet[count++] = source->GetAudioNode();
            }
         if (count > 0 || sWasQuiet)
            AudioEngine::Instance().SetSilenced(quiet, count);
         sWasQuiet = count > 0;
      }
   }

   PictureLayers ReadPictureLayers()
   {
      PictureLayers out;
      GraphNode* output = nullptr;
      for (GraphNode& gn : gNodes)
         if (output == nullptr && dynamic_cast<OutputNode*>(gn.node.get()) != nullptr)
            output = &gn;
      if (output == nullptr)
         return out;
      std::vector<GraphNode*> up = { output };
      GraphNode* scene = nullptr;
      for (size_t i = 0; i < up.size(); i++)
      {
         if (scene == nullptr && (dynamic_cast<Scene2DNode*>(up[i]->node.get()) != nullptr || dynamic_cast<Scene3DNode*>(up[i]->node.get()) != nullptr))
            scene = up[i];
         for (GraphNode* from : Feeders(*up[i]))
            if (std::find(up.begin(), up.end(), from) == up.end())
               up.push_back(from);
      }

      const std::vector<const INode*> touched = Touched(Marked());
      std::vector<const INode*> shown;
      const auto add = [&](const std::string& name, const GraphNode* node)
      {
         PictureLayer layer{ name, node != nullptr ? node->uid : 0, node != nullptr && Held(node->uid), false };
         for (const INode* t : touched)
            if (node != nullptr && Reaches(t, node->node.get()))
               layer.changing = true, shown.push_back(t);
         out.layers.push_back(layer);
      };
      if (scene != nullptr)
      {
         if (auto* two = dynamic_cast<Scene2DNode*>(scene->node.get()))
         {
            const auto& layers = two->Layers();   // bottom to top
            for (auto it = layers.rbegin(); it != layers.rend(); ++it)
               if (it->visible && it->kind != Scene2DNode::Kind::Group)
               {
                  const GraphNode* node = it->uid != 0 ? FindNodeByUid(it->uid) : nullptr;
                  add(!it->name.empty() ? it->name : node != nullptr ? PartName(*node) : std::string(I18n::T("layer")), node);
               }
         }
         if (auto* three = dynamic_cast<Scene3DNode*>(scene->node.get()))
            for (const auto& item : three->Items())
            {
               const GraphNode* node = item.uid != 0 ? FindNodeByUid(item.uid) : nullptr;
               // Cameras and lights are in the scene but are not layers of the picture.
               if (item.visible && node != nullptr &&
                   (dynamic_cast<IGeometrySource*>(node->node.get()) != nullptr || node->node->GetOutputTexture() != 0))
                  add(!item.name.empty() ? item.name : PartName(*node), node);
            }
      }
      if (out.layers.empty())
         for (GraphNode* gn : up)
            if (gn != output && Feeders(*gn).empty() &&
                (dynamic_cast<IGeometrySource*>(gn->node.get()) != nullptr || gn->node->GetOutputTexture() != 0))
               add(PartName(*gn), gn);
      // A change further down the chain (an effect, the scene itself) is named on its own line.
      for (const INode* t : touched)
         if (std::find(shown.begin(), shown.end(), t) == shown.end())
            for (const GraphNode* gn : up)
               if (gn->node.get() == t && out.alsoChanging.empty())
                  out.alsoChanging = PartName(*gn);
      return out;
   }

   Lanes ReadLanes()
   {
      Lanes out;
      const Transport& t = Transport::Instance();
      out.beatsPerBar = BarBeats();
      out.now = t.Beats();
      out.from = out.now - out.beatsPerBar * (double)Prefs().barsBack;
      out.to = out.now + out.beatsPerBar;
      const double step = 1.0 / PartTap::kSlotsPerBeat;
      out.columns = (int)std::lround((out.to - out.from) / step);

      const Queued* edit = Marked();
      const std::vector<const INode*> touched = Touched(edit);
      if (edit != nullptr)
      {
         out.changeSays = edit->edit.label;
         if (!sQueue.empty() && !sPaused)
            out.change = edit->edit.target;
      }

      const int64_t first = (int64_t)std::floor(out.from / step);
      const int64_t nowSlot = (int64_t)std::floor(out.now / step);
      const int64_t bar = (int64_t)std::lround(out.beatsPerBar / step);
      const std::map<const void*, std::string> voices = Voices();
      std::vector<std::pair<int, Lane>> found;
      for (int i = 0; i < PartTap::kParts; i++)
      {
         const PartTap::Part& part = PartTap::gParts[i];
         const AudioNode* audio = part.node.load();
         if (audio == nullptr)
            continue;
         const GraphNode* owner = nullptr;
         for (const GraphNode& gn : gNodes)
         {
            AudioNode* a = nullptr;
            if (auto* s = dynamic_cast<IAudioSource*>(gn.node.get()))
               a = s->GetAudioNode();
            else if (auto* s2 = dynamic_cast<INoteSource*>(gn.node.get()))
               a = s2->GetAudioNode();
            if (a == nullptr)
               a = gn.node->AudioNodeForNotePorts();
            if (a == audio)
            {
               owner = &gn;
               break;
            }
         }
         if (owner == nullptr)
            continue;
         Lane lane;
         lane.uid = owner->uid;
         lane.held = Held(owner->uid);
         lane.input = dynamic_cast<AudioInputNode*>(owner->node.get()) != nullptr;
         lane.level = Fall(owner->uid, PartTap::gParts[i].level.exchange(0.0f), lane.clipped);
         lane.muted = Silenced(*owner);
         lane.name = PartName(*owner);
         for (const INode* node : touched)
            lane.changing = lane.changing || Reaches(node, owner->node.get()) || Reaches(owner->node.get(), node);
         bool sounds = false;
         for (int64_t s = first; s < first + out.columns; s++)
         {
            const float peak = std::min(1.0f, PartTap::Read(i, s <= nowSlot ? s : s - bar));
            (s <= nowSlot ? lane.peaks : lane.again).push_back(peak);
            sounds = sounds || peak > 0.001f;
         }
         for (const auto& q : part.queues)
            if (const auto v = voices.find(q.load()); v != voices.end())
               lane.from += (lane.from.empty() ? "" : ", ") + v->second;
         std::map<int, size_t> open;
         for (const Raw& e : sShown)
         {
            bool mine = false;
            for (const auto& q : part.queues)
               mine = mine || (e.queue != nullptr && q.load() == e.queue);
            if (!mine)
               continue;
            if (e.on && e.beat >= out.from)
            {
               open[e.voice] = lane.notes.size();
               lane.notes.push_back({ e.beat, 0.0, e.pitch });
            }
            else if (!e.on && open.count(e.voice))
               lane.notes[open[e.voice]].length = e.beat - lane.notes[open[e.voice]].beat, open.erase(e.voice);
         }
         if (sounds || !lane.notes.empty() || Pinned(owner->uid))
            found.push_back({ owner->index, std::move(lane) });
      }
      // In the order the nodes were made, so a layer keeps its place while the patch changes.
      std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
      int shade = 0;
      for (auto& [index, lane] : found)
      {
         lane.shade = shade++;   // counted before the hidden are left out, so hiding one recolours none
         if (!Hidden(lane.uid))
            out.lanes.push_back(std::move(lane));
      }
      return out;
   }
   void ShowScreen(bool on) { sScreen = on; }

   bool Held(uint64_t uid) { return sHeld.count(uid) > 0; }
   void SetHeld(uint64_t uid, bool on)
   {
      if (!on)
      {
         for (auto it = sKnobs.lower_bound({ uid, std::string() }); it != sKnobs.end() && it->first == uid;)
            it = sKnobs.erase(it);
         if (sHeld.erase(uid) > 0)
            Noted(uid, "gave it back to you");
         return;
      }
      GraphNode* gn = FindNodeByUid(uid);
      if (gn == nullptr || !sHeld.insert(uid).second)
         return;
      Noted(uid, "took it: leave it alone");
      // A change of the agent's still being watched on this node is left as it is: taking it back would
      // overwrite what the person is about to do.
      for (Queued& q : sDone)
         if (q.edit.result.empty())
         {
            const std::vector<const INode*> touched = Touched(&q);
            if (std::find(touched.begin(), touched.end(), gn->node.get()) != touched.end())
               q.edit.result = "landed";
         }
   }

   namespace
   {
      // The held node a request would change, or "".
      std::string HeldIn(const std::string& method, const json& params)
      {
         if (method == "batch" || method == "propose")
         {
            const auto calls = params.find("calls");
            if (calls != params.end() && calls->is_array())
               for (const json& call : *calls)
                  if (call.is_object())
                     if (std::string name = HeldIn(call.value("method", std::string()), call.value("params", json::object())); !name.empty())
                        return name;
            return {};
         }
         static const char* kEdits[] = { "set_param", "set", "set_bypass", "bypass", "delete_node", "remove", "connect", "disconnect",
                                         "set_expr", "expr", "bind_mod", "mod", "unbind_mod", "unmod" };
         const api::Command* command = api::Find(method);
         bool edits = command != nullptr && command->edits;
         for (const char* k : kEdits)
            edits = edits || method == k;
         // These rewrite the whole patch, held nodes included.
         for (const char* k : { "undo", "redo", "load_patch", "new_patch" })
            if (method == k)
               return NodeName(!sHeld.empty() ? *sHeld.begin() : sKnobs.begin()->first);
         if (!edits || !params.is_object())
            return {};
         for (const char* key : { "index", "node", "dst", "id" })
         {
            if (!params.contains(key) || (method == "add" && std::string(key) == "id"))
               continue;
            std::string error;
            const int index = api::ResolveNode(params[key], error);
            const GraphNode* gn = index < 0 ? nullptr : FindNodeByIndex(index);
            if (gn == nullptr)
               continue;
            if (Held(gn->uid))
               return PartName(*gn);
            // Only a turned knob is theirs: the rest of the node may change, but not that one, and not the node's
            // being there at all.
            const auto first = sKnobs.lower_bound({ gn->uid, std::string() });
            if (first == sKnobs.end() || first->first != gn->uid)
               continue;
            if (method == "delete_node" || method == "remove")
               return PartName(*gn) + "'s " + first->second;
            for (const char* named : { "name", "key", "param", "dstParam" })
               if (const auto it = params.find(named); it != params.end() && it->is_string())
               {
                  std::string asked = it->get<std::string>();
                  if (asked.find(' ') == 1)
                     asked = asked.substr(2);
                  if (sKnobs.count({ gn->uid, Knob(asked) }) > 0)
                     return PartName(*gn) + "'s " + Knob(asked);
               }
         }
         return {};
      }
   }

   bool Refused(const std::string& method, const json& params, std::string& error)
   {
      if (sActing || (sHeld.empty() && sKnobs.empty()))
         return false;
      for (auto it = sHeld.begin(); it != sHeld.end();)
         it = FindNodeByUid(*it) == nullptr ? sHeld.erase(it) : std::next(it);
      for (auto it = sKnobs.begin(); it != sKnobs.end();)
         it = FindNodeByUid(it->first) == nullptr ? sKnobs.erase(it) : std::next(it);
      if (sHeld.empty() && sKnobs.empty())
         return false;
      const std::string name = HeldIn(method, params);
      if (name.empty())
         return false;
      error = "the person is editing " + name + " by hand; leave it and change something else (live.status lists what they hold)";
      return true;
   }

   void HoldKnob(uint64_t uid, const std::string& name)
   {
      if (FindNodeByUid(uid) != nullptr && sKnobs.insert({ uid, Knob(name) }).second)
         Noted(uid, "took " + Knob(name) + ": leave it alone");
   }

   void ReleaseKnob(uint64_t uid, const std::string& name)
   {
      if (sKnobs.erase({ uid, Knob(name) }) > 0)
         Noted(uid, "gave " + Knob(name) + " back to you");
   }

   bool KnobHeld(uint64_t uid, const std::string& name) { return sKnobs.count({ uid, Knob(name) }) > 0; }

   Mix LayerMix(uint64_t uid)
   {
      const auto it = sMix.find(uid);
      return it != sMix.end() ? it->second : Mix();
   }

   float VolumeDb(float position) { return position <= 0.0f ? -120.0f : std::max(-120.0f, 60.0f * std::log10(position / Mix::kUnity)); }

   void SetLayerMix(uint64_t uid, Mix mix)
   {
      mix.volume = std::clamp(mix.volume, 0.0f, 1.0f);
      mix.pan = std::clamp(mix.pan, -1.0f, 1.0f);
      const Mix was = LayerMix(uid);
      if (was.volume == mix.volume && was.pan == mix.pan)
         return;
      sMix[uid] = mix;
      // One line in the list for as long as they are on this fader.
      const bool volume = was.volume != mix.volume;
      const std::string says = volume ? std::string("volume ") + UiFmt::DbOffset(VolumeDb(mix.volume)).c : std::string("pan ") + UiFmt::F2(mix.pan).c;
      LogEntry* last = LastChange();
      if (last != nullptr && last->person && !last->undoable && last->uid == uid && last->what.compare(0, 3, says, 0, 3) == 0)
         last->what = says;
      else
         Noted(uid, says);
   }

   float MasterLevel(bool& clipped)
   {
      std::vector<float> l, r;
      const double rate = AudioEngine::Instance().SampleRate();
      float top = 0.0f;
      if (rate > 0.0 && Transport::Instance().IsPlaying())
      {
         AudioEngine::Instance().Live().Read((size_t)(rate * tok::live_meter_seconds), l, r);
         for (size_t i = 0; i < l.size(); i++)
            top = std::max({ top, std::fabs(l[i]), std::fabs(r[i]) });
      }
      return Fall(0, top, clipped);
   }

   bool LoopTake(uint64_t mic, std::string& error)
   {
      Acting acting;
      GraphNode* loop = sLoops.count(mic) > 0 ? FindNodeByUid(sLoops[mic]) : nullptr;
      if (loop == nullptr)
      {
         const GraphNode* from = FindNodeByUid(mic);
         if (from == nullptr)
            return false;
         const int src = from->index;
         json out;
         const auto make = [&](const json& params) { return HandleRpcCommandUnguarded("create_node", params, out, error) ? out.value("index", -1) : -1; };
         const int looper = make({ { "typeName", "Looper" }, { "category", "Synths" } });
         const int master = looper < 0 ? -1 : make({ { "typeName", "Audio Out" }, { "category", "Utility" } });
         if (master < 0 ||
             !HandleRpcCommandUnguarded("connect", { { "srcIndex", src }, { "srcOutput", 0 }, { "dstIndex", looper }, { "dstSlot", 0 } }, out, error) ||
             !HandleRpcCommandUnguarded("connect", { { "srcIndex", looper }, { "srcOutput", 0 }, { "dstIndex", master }, { "dstSlot", 0 } }, out, error))
            return false;
         loop = FindNodeByIndex(looper);
         if (loop == nullptr)
            return false;
         if (auto* node = dynamic_cast<LooperNode*>(loop->node.get()))
            node->thru = false;   // the microphone is not played back at the singer
         sLoops[mic] = loop->uid;
         SetPinned(loop->uid, true);
         SetHeld(loop->uid, true);
         Noted(loop->uid, "is recording a loop of the microphone");
      }
      if (auto* node = dynamic_cast<LooperNode*>(loop->node.get()))
      {
         node->SetButtonLevel(LooperNode::kRec, true);
         node->SetButtonLevel(LooperNode::kRec, false);
      }
      return true;
   }

   std::string NodeName(uint64_t uid)
   {
      const GraphNode* gn = FindNodeByUid(uid);
      return gn != nullptr ? PartName(*gn) : std::string();
   }

   Acting::Acting() { sActing = true; }
   Acting::~Acting() { sActing = false; }

   bool PersonBack(std::string& said)
   {
      Acting acting;
      return Back(said);
   }

   Heard Listen(double seconds, int slices)
   {
      std::vector<float> l, r;
      const double rate = AudioEngine::Instance().SampleRate();
      if (rate <= 0.0 || slices <= 0)
         return {};
      AudioEngine::Instance().Live().Read((size_t)(seconds * rate), l, r);
      if (l.empty())
         return {};
      return Outline(l, r, slices);
   }
}

namespace app::api
{
   void DeclareLive()
   {
      const auto add = [](const char* name, const char* about, const char* args, const char* returns, const char* example, Cost cost, Run run)
      { Declare({ name, "live", about, args, returns, example, false, cost, std::move(run), {} }); };
      add("live.hear", "Listen to what is playing now: the real output of the last seconds, measured, with a spectrogram",
          "seconds:number[0.2,10]=4 picture:bool=true wav:bool=false {also write it to a WAV file} layer:text {one layer's own sound, by its name; what the person hears does not change}",
          "peak_db, rms_db, lufs, silent, clipped_samples, broken_samples, ends_at_beat, png, wav", R"j({"seconds":2})j", Cost::Cook, live::Hear);
      add("live.see", "Look at the picture playing now, and the last few half a second apart",
          "size:int[16,4096]=768 history:bool=true", "png, history_png, history_beats, beat", R"j({"size":512})j", Cost::Cook, live::See);
      add("live.edit", "Change the running patch on the beat; the edit is watched and taken back if the sound breaks or goes silent",
          "calls:list! {as propose takes them} at:now|beat|bar=bar label:text=live_edit allow_silence:bool=false want:any {words such as brighter, busier or more colourful; live.status says how each went}",
          "id, lands_at_beat, in_beats", R"j({"label":"darker","calls":[{"method":"set_param","params":{"node":"tone","name":"volume","value":0.5}}]})j",
          Cost::Instant, live::Change);
      add("live.status", "The beat now, edits waiting and what became of the last ones, what the person holds, mutes, solos, mixes and changed, dropouts",
          "since:int=0 {only changes newer than this id: pass back the seq from last time}",
          "playing, bpm, beat, waiting, done, paused, taken_over, held, held_knobs, muted, soloed, mix, changes, seq, audio_dropouts", "{}", Cost::Instant, live::Status);
      add("live.score", "The live score of the last bars: notes and chords as played, and parts rated 0-100 from the real sound and picture",
          "bars:int[1,8]=1", "text, bars", R"j({"bars":2})j", Cost::Instant, live::Score);
      add("live.back", "Take back the last live edit, or everything after a change in live.status's list",
          "to:int {a change id: the patch as it was just after it; 0: before the first}", "took_back", "{}", Cost::Instant, live::TakeBack);
      add("live.screen", "Show or hide the screen a person watches", "show:bool=true", "shown", R"j({"show":true})j", Cost::Instant, live::Screen);
   }
}
