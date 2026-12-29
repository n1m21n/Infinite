// INFINITE_KEEPTEST=types|docs|takes|panels|cost: what survives undo, redo, delete then undo, and save then open.
//   types   every node type: an undo of something else keeps the very node, settings come back both ways
//   docs    every patch in INFINITE_KEEPTEST_DIR: delete all of it node by node, undo it all, redo it all
//   takes   recordings, paintings and running pictures, through the same four
//   panels  timeline, piano roll, session, performance, mixer, 2D View, 3D View and Field pages
//   cost    time and memory of 200 undo steps over a big painting and a long take
#include "app/AppShared.h"
#include "app/panels/FieldPatcherPanel.h"
#include "audio/AudioEngine.h"
#include <regex>

namespace app
{
   namespace
   {
      int sFails = 0;
      int sChecks = 0;

      void Check(bool ok, const char* what, const std::string& where)
      {
         sChecks++;
         if (ok)
            return;
         sFails++;
         printf("KEEPTEST FAIL  %-44s %s\n", what, where.c_str());
      }

      std::string DocText()
      {
         std::string text;
         Patch::Data data = BuildPatchData();
         data.arrangeSettings.nextId = 1; // ids are never reused, so the counter does not step back with an undo
         Patch::WriteText(data, text);
         if (const char* dump = getenv("INFINITE_KEEPTEST_DUMP"))
         {
            static int sDump = 0;
            std::ofstream(AppPaths::FsPath(std::string(dump) + "/" + std::to_string(sDump++) + ".inf")) << text;
         }
         return text;
      }

      // The first line two texts differ in, for the report.
      std::string Diff(const std::string& a, const std::string& b)
      {
         std::istringstream sa(a), sb(b);
         std::string la, lb;
         while (true)
         {
            const bool ga = (bool)std::getline(sa, la), gb = (bool)std::getline(sb, lb);
            if (!ga && !gb)
               return "(same)";
            if (la != lb || ga != gb)
               return "'" + la.substr(0, 90) + "' vs '" + lb.substr(0, 90) + "'";
         }
      }

      std::vector<std::pair<std::string, std::string>> ParamsOf(INode* node)
      {
         std::vector<std::pair<std::string, std::string>> out;
         Patch::SaveParams(node, out);
         return out;
      }

      std::string ParamDiff(const std::vector<std::pair<std::string, std::string>>& a,
                            const std::vector<std::pair<std::string, std::string>>& b)
      {
         for (size_t i = 0; i < std::min(a.size(), b.size()); i++)
            if (a[i] != b[i])
               return a[i].first + "=" + a[i].second.substr(0, 40) + " vs " + b[i].first + "=" + b[i].second.substr(0, 40);
         return a.size() == b.size() ? "" : "count";
      }

      std::vector<std::pair<std::string, std::string>> AllTypes()
      {
         std::vector<std::pair<std::string, std::string>> out;
         for (const std::string& cat : NodeFactory::Instance().GetCategories())
            for (const std::string& name : NodeFactory::Instance().GetNodesInCategory(cat))
               out.push_back({ name, cat });
         return out;
      }

      // Something else happens and is undone.
      void UnrelatedUndo()
      {
         SpawnNode("Constant", "Modulators", 900.0f, 900.0f);
         Undo();
      }

      INode* At(int index)
      {
         GraphNode* gn = FindNodeByIndex(index);
         return gn != nullptr ? gn->node.get() : nullptr;
      }

      void SaveAndOpen()
      {
         const std::string text = DocText();
         Patch::Data data;
         std::string error;
         Patch::ReadText(text, data, error);
         LoadPatchDataImpl(data, std::string(), true);
      }

      void Types()
      {
         int kept = 0, total = 0;
         const char* only = getenv("INFINITE_KEEPTEST_ONLY");
         for (const auto& [type, cat] : AllTypes())
         {
            if (only != nullptr && type != only)
               continue;
            NewPatch();
            GraphNode* gn = SpawnNode(type, cat, 100.0f, 100.0f);
            if (gn == nullptr)
               continue;
            total++;
            const int index = gn->index;
            INode* node = gn->node.get();
            const auto before = ParamsOf(node);

            UnrelatedUndo();
            if (At(index) == node)
               kept++;
            Check(At(index) != nullptr && ParamsOf(At(index)) == before, "undo of something else", type + " " + ParamDiff(ParamsOf(At(index)), before));

            // Every number, choice, switch and colour moved, then undone and redone.
            node = At(index);
            auto moved = before;
            for (auto& [key, value] : moved)
            {
               if (key[0] == 'f')
                  value = std::to_string(std::atof(value.c_str()) * 0.5 + 0.125);
               else if (key == "i op" && type == "Select")
                  continue; // its last operations are old ones, rewritten when a node is made
               else if (key == "i mode" && type == "Formula")
                  continue; // Shadertoy is its own node now; a saved mode 1 opens as that node
               else if (key[0] == 'i')
                  value = std::to_string(std::atoi(value.c_str()) + 1);
               else if (key[0] == 'b')
                  value = value == "1" ? "0" : "1";
               else if (key[0] == 'c')
                  value = "0.25 0.5 0.75";
            }
            PushUndoCheckpoint("move all");
            Patch::LoadParams(node, moved);
            const auto after = ParamsOf(node); // as the node took them
            Undo();
            Check(ParamsOf(At(index)) == before, "undo of its settings", type + " " + ParamDiff(ParamsOf(At(index)), before));
            Redo();
            Check(ParamsOf(At(index)) == after, "redo of its settings", type + " " + ParamDiff(ParamsOf(At(index)), after));

            const std::string whole = DocText();
            RemoveNodeByIndex(index);
            Undo();
            Check(DocText() == whole, "delete, then undo", type + " " + Diff(DocText(), whole));
            SaveAndOpen();
            const std::string again = DocText();
            Check(ParamsOf(gNodes.empty() ? nullptr : gNodes[0].node.get()) == after, "save, then open",
                  type + " " + ParamDiff(ParamsOf(gNodes.empty() ? nullptr : gNodes[0].node.get()), after));
         }
         printf("KEEPTEST types  %d node types, %d kept running through an undo of something else\n", total, kept);
      }

      void Docs()
      {
         const char* dir = getenv("INFINITE_KEEPTEST_DIR");
         if (dir == nullptr)
         {
            Check(false, "INFINITE_KEEPTEST_DIR is not set", "");
            return;
         }
         std::vector<std::string> files;
         std::error_code ec;
         for (const auto& e : std::filesystem::recursive_directory_iterator(AppPaths::FsPath(dir), ec))
            if (e.path().extension() == ".inf" || e.path().extension() == ".infinite")
               files.push_back(e.path().u8string());
         std::sort(files.begin(), files.end());
         // INFINITE_KEEPTEST_PART=k/n: every n-th file from k, so several runs can share the work.
         int part = 0, parts = 1;
         if (const char* p = getenv("INFINITE_KEEPTEST_PART"))
            sscanf(p, "%d/%d", &part, &parts);
         int docs = 0, nodes = 0, kept = 0;
         double worstUndoMs = 0.0, undoMs = 0.0;
         int undos = 0;
         for (size_t f = 0; f < files.size(); f++)
         {
            if ((int)(f % (size_t)std::max(1, parts)) != part)
               continue;
            const std::string name = AppPaths::FsPath(files[f]).filename().u8string();
            LoadPatchFrom(files[f]);
            if (gNodes.empty())
               continue;
            docs++;
            nodes += (int)gNodes.size();
            std::map<int, INode*> were;
            for (GraphNode& gn : gNodes)
               were[gn.index] = gn.node.get();
            const std::string start = DocText();
            const std::string path = gPatchPath;
            UnrelatedUndo();
            for (auto& [index, node] : were)
               kept += At(index) == node ? 1 : 0;
            Check(DocText() == start, "undo of something else", name + " " + Diff(DocText(), start));
            Check(gPatchPath == path, "the document keeps its file", name);

            std::vector<std::string> states;
            size_t limit = 60; // of a big patch, the first sixty
            while (!gNodes.empty() && limit-- > 0)
            {
               states.push_back(DocText());
               RemoveNodeByIndex(gNodes[(size_t)(limit * 7919) % gNodes.size()].index);
            }
            const std::string end = DocText();
            const size_t steps = states.size();
            bool same = true;
            for (size_t i = steps; i-- > 0;)
            {
               const auto t0 = std::chrono::steady_clock::now();
               Undo();
               const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
               undoMs += ms;
               undos++;
               worstUndoMs = std::max(worstUndoMs, ms);
               if (same && DocText() != states[i])
               {
                  same = false;
                  Check(false, "delete all, undo all", name + " step " + std::to_string(i) + " " + Diff(DocText(), states[i]));
               }
            }
            Check(DocText() == start, "delete all, undo all: the end", name);
            for (size_t i = 0; i < steps; i++)
               Redo();
            Check(DocText() == end, "redo all", name + " " + Diff(DocText(), end));
            for (size_t i = 0; i < steps; i++)
               Undo();
            Check(DocText() == start, "undo all again", name + " " + Diff(DocText(), start));
         }
         printf("KEEPTEST docs   %d patches, %d nodes, %d kept running; %d undos, %.2f ms each, slowest %.1f ms\n", docs, nodes, kept,
                undos, undos > 0 ? undoMs / undos : 0.0, worstUndoMs);
      }

      // ---- takes ----------------------------------------------------------------------------------------------
      constexpr double kRate = 48000.0;
      constexpr int kBlock = 512;

      // Plays a two second phrase into a Note Capturer the way the audio engine does, or counts what it plays back.
      int DriveCapturer(NoteCapturerNode* n, bool withNotes, double seconds)
      {
         static int sFrame = 1000000;
         AudioNode* audio = n->GetAudioNode();
         NoteEventQueue in;
         audio->SetNoteInbox(0, &in, in.RegisterConsumer());
         NoteEventQueue* out = audio->NoteOutbox();
         const int cursor = out->RegisterConsumer();
         std::vector<float> l(kBlock), r(kBlock);
         float* ch[2] = { l.data(), r.data() };
         AudioBuffer buf;
         buf.channels = ch;
         buf.numChannels = 2;
         buf.numFrames = kBlock;
         int heard = 0;
         const int blocks = (int)(seconds * kRate / kBlock);
         for (int b = 0; b < blocks; b++)
         {
            Transport::Instance().AdvanceAudioClock(kBlock);
            n->CookIfNeeded(sFrame++);
            if (withNotes && b % 16 == 4)
            {
               NoteEvent e;
               e.note = 60 + (b / 16) % 12;
               e.velocity = 0.7f;
               e.isNoteOn = true;
               e.voiceId = 7000 + b / 16;
               in.Push(e);
            }
            if (withNotes && b % 16 == 12)
            {
               NoteEvent e;
               e.note = 60 + (b / 16) % 12;
               e.isNoteOn = false;
               e.voiceId = 7000 + b / 16;
               in.Push(e);
            }
            audio->ProcessBlock(nullptr, 0, buf);
            NoteEvent evts[64];
            int got;
            while ((got = out->Pop(cursor, evts, 64)) > 0)
               for (int i = 0; i < got; i++)
                  heard += evts[i].isNoteOn ? 1 : 0;
         }
         audio->SetNoteInbox(0, nullptr, 0);
         return heard;
      }

      int PlayedBack(INode* node)
      {
         auto* n = dynamic_cast<NoteCapturerNode*>(node);
         if (n == nullptr)
            return -1;
         n->GetAudioNode()->PrepareToPlay(kRate, kBlock);
         DriveCapturer(n, false, 0.1);
         n->StartPlayback();
         const int heard = DriveCapturer(n, false, 1.9);
         n->StopPlayback();
         DriveCapturer(n, false, 0.1);
         return heard;
      }

      void Report(const char* what, const char* when, bool ok, const std::string& detail)
      {
         printf("KEEPTEST take   %-16s %-26s %s  %s\n", what, when, ok ? "kept" : "LOST", detail.c_str());
         sChecks++;
         sFails += ok ? 0 : 1;
      }

      void Transport2s()
      {
         Transport& t = Transport::Instance();
         t.SetPlaying(false);
         t.SetTempo(120.0f);
         t.Seek(0.0);
         t.NotifyAudioEngineStarted(kRate);
         t.SetPlaying(true);
      }

      void NoteTake()
      {
         NewPatch();
         Transport2s();
         const int index = SpawnNode("Note Capturer", "Notes", 0, 0)->index;
         auto* n = static_cast<NoteCapturerNode*>(At(index));
         n->GetAudioNode()->PrepareToPlay(kRate, kBlock);
         DriveCapturer(n, false, 0.05);
         n->StartRecording();
         DriveCapturer(n, true, 2.0);
         n->StopRecording();
         DriveCapturer(n, false, 0.05);
         const int notes = PlayedBack(n);
         auto say = [&](const char* when)
         {
            const int now = PlayedBack(At(index));
            Report("Note Capturer", when, now == notes && notes > 0, std::to_string(now) + " of " + std::to_string(notes) + " notes play");
         };
         UnrelatedUndo();
         say("undo something else");
         RemoveNodeByIndex(index);
         Undo();
         say("delete, then undo");
         SaveAndOpen();
         say("save, then open");
         {
            // The node deleted while still recording: what was played so far.
            auto* rec = dynamic_cast<NoteCapturerNode*>(At(index));
            rec->StartRecording();
            DriveCapturer(rec, true, 1.0);
            UnrelatedUndo();
            auto* now = dynamic_cast<NoteCapturerNode*>(At(index));
            const bool still = now != nullptr && now->IsRecording();
            Report("Note Capturer", "undo during a recording", still, still ? "still recording" : "recording stopped");
         }
         Transport::Instance().SetPlaying(false);
      }

      double PixelSum(INode* node)
      {
         const unsigned int tex = node != nullptr ? node->GetOutputTexture() : 0;
         const int w = node != nullptr ? node->GetOutputWidth() : 0, h = node != nullptr ? node->GetOutputHeight() : 0;
         if (tex == 0 || w <= 0 || h <= 0)
            return 0.0;
         std::vector<float> px((size_t)w * h * 4);
         glBindTexture(GL_TEXTURE_2D, tex);
         glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, px.data());
         glBindTexture(GL_TEXTURE_2D, 0);
         double sum = 0.0;
         for (size_t i = 0; i < px.size(); i += 4)
            sum += (double)(px[i] + px[i + 1] + px[i + 2]) * px[i + 3];
         return sum;
      }

      void Picture(const char* type, const char* cat, const std::function<void(INode*)>& make, int settle, bool inFile, double tolerance)
      {
         static int sFrame = 2000000;
         NewPatch();
         const int index = SpawnNode(type, cat, 0, 0)->index;
         At(index)->CookIfNeeded(sFrame++);
         make(At(index));
         for (int i = 0; i < settle + 1; i++)
            At(index)->CookIfNeeded(sFrame++);
         const double was = PixelSum(At(index));
         auto say = [&](const char* when, bool expected)
         {
            for (int i = 0; i < settle; i++)
               At(index)->CookIfNeeded(sFrame++);
            const double now = PixelSum(At(index));
            const bool ok = was > 0.0 && std::fabs(now - was) <= was * tolerance;
            char detail[96];
            snprintf(detail, sizeof(detail), "light in the picture %.0f of %.0f", now, was);
            if (expected || ok)
               Report(type, when, ok, detail);
            else
               printf("KEEPTEST take   %-16s %-26s starts over, as always\n", type, when);
         };
         UnrelatedUndo();
         say("undo something else", true);
         RemoveNodeByIndex(index);
         Undo();
         say("delete, then undo", true);
         SaveAndOpen();
         say("save, then open", inFile);
      }

      // A recorder that keeps its take as an audio file: records a tone that goes over full scale, then reads the file.
      template <typename N>
      void AudioTake(const char* type, bool interrupted)
      {
         static int sFrame = 3000000;
         NewPatch();
         const std::string cat = NodeFactory::Instance().CategoryOf(type);
         const int index = SpawnNode(type, cat, 0, 0)->index;
         auto* n = dynamic_cast<N*>(At(index));
         n->CookIfNeeded(sFrame++);
         AudioNode* audio = n->GetAudioNode();
         audio->PrepareToPlay(kRate, kBlock);
         const int blocks = 40;
         std::vector<float> tone((size_t)blocks * kBlock);
         for (size_t i = 0; i < tone.size(); i++)
            tone[i] = 1.4f * (float)std::sin((double)i * 440.0 * 6.283185307179586 / kRate) * (i < 200 ? (float)i / 200.0f : 1.0f);
         std::vector<float> zero(kBlock, 0.0f), l(kBlock), r(kBlock);
         n->StartRecording();
         for (int b = 0; b < blocks; b++)
         {
            float* in[2] = { tone.data() + b * kBlock, tone.data() + b * kBlock };
            float* silent[2] = { zero.data(), zero.data() };
            float* o[2] = { l.data(), r.data() };
            AudioBuffer rec, none, out;
            rec.channels = in;
            none.channels = silent;
            out.channels = o;
            rec.numChannels = none.numChannels = out.numChannels = 2;
            rec.numFrames = none.numFrames = out.numFrames = kBlock;
            const bool single = n->AudioInputSlot(1) == nullptr; // records from its only input
            const AudioBuffer* inputs[2] = { single ? &rec : &none, &rec };
            audio->ProcessBlock(inputs, 2, out);
            if (interrupted && b == blocks / 2)
            {
               UnrelatedUndo();
               auto* now = dynamic_cast<N*>(At(index));
               Report(type, "undo during a recording", now == n && n->IsRecording(), now == n ? "still recording" : "recording lost");
               return;
            }
         }
         n->StopRecording();
         for (int i = 0; i < 200 && n->FilePath().empty(); i++)
         {
            n->CookIfNeeded(sFrame++);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
         }
         RemoveNodeByIndex(index);
         Undo();
         SaveAndOpen();
         auto* back = dynamic_cast<N*>(At(index));
         const std::string path = back != nullptr ? back->FilePath() : std::string();
         Platform::SampleBuffer file;
         std::string error;
         double worst = 9.0;
         if (!path.empty() && Platform::DecodeAudioFileToBuffer(path, file, error) && file.numFrames == (int)tone.size())
         {
            worst = 0.0;
            for (size_t i = 0; i < tone.size(); i++)
               worst = std::max(worst, (double)std::fabs(file.channelData[i] - tone[i]));
         }
         char detail[96];
         snprintf(detail, sizeof(detail), worst > 8.0 ? "no recording in the patch" : "largest error %.6f", worst);
         Report(type, "delete, undo, save, open", worst < 1e-6, detail);
         if (!path.empty())
         {
            std::error_code ec;
            std::filesystem::remove(AppPaths::FsPath(path), ec);
         }
      }

      // ---- panels ---------------------------------------------------------------------------------------------
      // Work made in a panel through the same calls the app's own menus and agent commands run, then taken through
      // undo of something else, undo and redo of its last edit, delete a node then undo, and save then open.
      nlohmann::json Do(const std::string& method, const nlohmann::json& params, const char* panel)
      {
         nlohmann::json result;
         std::string error;
         HandleRpcCommand(method, params, result, error);
         if (!error.empty())
            Check(false, "panel command", std::string(panel) + ": " + method + " " + params.dump().substr(0, 120) + " -> " + error);
         return result;
      }

      void Same(const char* panel, const char* when, const std::string& want)
      {
         const std::string now = DocText();
         const bool ok = now == want;
         printf("KEEPTEST panel  %-14s %-24s %s\n", panel, when, ok ? "kept" : "LOST");
         Check(ok, when, std::string(panel) + " " + Diff(now, want));
      }

      // `edit` changes the panel once (one undo step); `victim` is a node the panel's work points at, 0 = none.
      void Panel(const char* panel, const std::function<void()>& edit, int victim)
      {
         const std::string made = DocText();
         Check(made.size() > 200, "the panel has something to lose", panel);
         UnrelatedUndo();
         Same(panel, "undo something else", made);
         edit();
         const std::string edited = DocText();
         Check(edited != made, "the edit changed the patch", panel);
         Undo();
         Same(panel, "undo its last edit", made);
         Redo();
         Same(panel, "redo it", edited);
         if (victim != 0 && FindNodeByIndex(victim) != nullptr)
         {
            RemoveNodeByIndex(victim);
            Undo();
            Same(panel, "delete node, then undo", edited);
         }
         // Opening numbers the nodes 1..n again, so a gap an undone spawn left closes; uids and settings stay.
         auto unnumbered = [](const std::string& text) { return std::regex_replace(text, std::regex("(^|\n)node [0-9]+ "), "$1node "); };
         SaveAndOpen();
         const bool same = unnumbered(DocText()) == unnumbered(edited);
         printf("KEEPTEST panel  %-14s %-24s %s\n", panel, "save, then open", same ? "kept" : "LOST");
         Check(same, "save, then open", std::string(panel) + " " + Diff(unnumbered(DocText()), unnumbered(edited)));
      }

      int Make(const char* type, float x, float y)
      {
         GraphNode* gn = SpawnNode(type, NodeFactory::Instance().CategoryOf(type), x, y);
         Check(gn != nullptr, "node type exists", type);
         return gn != nullptr ? gn->index : 0;
      }

      // A MIDI and an audio track linked to a synth and an output, a clip with notes, a marker.
      struct Arranged
      {
         int synth = 0;
         std::string midi, audio, clip;
      };
      Arranged Arrangement()
      {
         NewPatch();
         Arranged a;
         a.synth = Make("Wavetable", 100, 100);
         const std::string midi = std::to_string(Do("timeline", { { "noun", "track" }, { "action", "add" }, { "args", { "midi", "lead" } } }, "timeline").value("id", 0ull));
         a.midi = midi;
         a.audio = std::to_string(Do("timeline", { { "noun", "track" }, { "action", "add" }, { "args", { "audio", "drums" } } }, "timeline").value("id", 0ull));
         Do("timeline", { { "noun", "track" }, { "action", "link" }, { "args", { a.midi, std::to_string(a.synth) } } }, "timeline");
         a.clip = std::to_string(Do("timeline", { { "noun", "clip" }, { "action", "add" }, { "args", { a.midi, "0" } }, { "fields", { { "length", 8.0 } } } }, "timeline").value("id", 0ull));
         Do("notes", { { "action", "add" }, { "args", { a.clip, "0:60:0.5:90", "1:63:0.25:110", "2.5:67:1", "4:72:2:40" } } }, "piano roll");
         Do("timeline", { { "noun", "marker" }, { "action", "add" }, { "args", { "4", "drop" } } }, "timeline");
         return a;
      }

      void Panels()
      {
         {
            const Arranged a = Arrangement();
            Panel("timeline", [&] { Do("timeline", { { "noun", "clip" }, { "action", "split" }, { "args", { a.clip, "4" } } }, "timeline"); }, a.synth);
         }
         {
            const Arranged a = Arrangement();
            Panel("piano roll", [&] { Do("notes", { { "action", "move" }, { "args", { a.clip } }, { "fields", { { "beats", 0.5 }, { "pitch", 2 } } } }, "piano roll"); }, a.synth);
         }
         {
            const Arranged a = Arrangement();
            Do("session", { { "noun", "add" }, { "args", { a.midi, "0" } } }, "session");
            Do("session", { { "noun", "add" }, { "args", { a.midi, "1" } } }, "session");
            Do("session", { { "noun", "sceneset" }, { "args", { "0" } }, { "fields", { { "name", "verse" }, { "tempo", 96.0 } } } }, "session");
            Panel("session", [&] { Do("session", { { "noun", "quantize" }, { "args", { "1" } } }, "session"); }, a.synth);
         }
         {
            NewPatch();
            const int knob = Make("Macro Knob", 100, 100);
            Do("perf", { { "action", "add" }, { "args", { "knob", "cutoff" } } }, "performance");
            Do("perf", { { "action", "add" }, { "args", { "fader", "level" } } }, "performance");
            Do("perf", { { "action", "page" }, { "args", { "add" } } }, "performance");
            Do("perf", { { "action", "add" }, { "args", { "toggle", "mute" } } }, "performance");
            Panel("performance", [&] { Do("perf", { { "action", "page" }, { "args", { "rename", "0", "outro" } } }, "performance"); }, knob);
            Check(gPerfElements.size() == 3 && gPerfLayout.pageCount == 2, "performance controls and pages", "count");
         }
         {
            NewPatch();
            const int tone = Make("Wavetable", 100, 100);
            const int mixer = Make("Mixer", 500, 100);
            std::string wired;
            Check(ConnectNodes(tone, 0, mixer, 0, wired), "the mixer is wired", wired);
            Do("mixer.strip", { { "node", mixer }, { "strip", 1 }, { "name", "kick" }, { "colour", 0xff8800 } }, "mixer");
            Panel("mixer", [&] { Do("mixer.strip", { { "node", mixer }, { "strip", 2 }, { "name", "snare" } }, "mixer"); }, tone);
         }
         {
            NewPatch();
            const int scene = Make("Scene 2D", 100, 100);
            Do("view2d.act", { { "action", "New Shape Layer" } }, "2D View");
            Panel("2D View", [&] { Do("view2d.act", { { "action", "New Type Layer" } }, "2D View"); }, scene);
         }
         {
            NewPatch();
            Do("scene.scenes", { { "do", "new" } }, "3D View");
            Do("scene.add", { { "what", "Cube" }, { "pos", { 1.0, 0.0, 0.0 } } }, "3D View");
            Do("scene.add", { { "what", "camera" } }, "3D View");
            Panel("3D View", [&] { Do("scene.add", { { "what", "point light" }, { "pos", { 0.0, 2.0, 0.0 } } }, "3D View"); }, gNodes.empty() ? 0 : gNodes.back().index);
         }
         {
            NewPatch();
            const int knob = Make("Macro Knob", 100, 100);
            Do("field.pages", { { "do", "add" }, { "name", "wobble" }, { "code", "P.y += 0.1" } }, "Field pages");
            const std::string pages = FieldPatcherSaveState();
            UnrelatedUndo();
            RemoveNodeByIndex(knob);
            Undo();
            Check(FieldPatcherSaveState() == pages, "Field pages through undo", "pages differ");
            SaveAndOpen();
            Check(FieldPatcherSaveState() == pages, "Field pages through save and open", "pages differ");
         }
      }

      // ---- recorded pad paths, control takes and the looper -----------------------------------------------------
      template <typename N>
      void PathTake(const char* type)
      {
         static int sFrame = 6000000;
         NewPatch();
         Transport2s();
         const int index = Make(type, 0, 0);
         auto* n = static_cast<N*>(At(index));
         if (std::string(type) == "Resynthesize") // it runs, and records its pad, only on a picture
         {
            std::string wired;
            Check(ConnectNodes(Make("Shape", -400, 0), 0, index, 0, wired), "a picture is wired", wired);
         }
         n->CookIfNeeded(sFrame++);
         n->StartRecording();
         for (int i = 0; i < 90; i++)
         {
            Transport::Instance().AdvanceAudioClock(kBlock);
            n->padX = 0.1f + 0.8f * (float)i / 90.0f;
            n->padY = 0.5f + 0.3f * (float)std::sin(i * 0.1);
            n->CookIfNeeded(sFrame++);
         }
         n->StopRecording();
         n->PlayPath();
         const size_t points = n->Path().size();
         auto say = [&](const char* when)
         {
            auto* now = dynamic_cast<N*>(At(index));
            const bool ok = now != nullptr && points >= 2 && now->Path().size() == points && now->IsPlayingPath();
            Report(type, when, ok, std::to_string(now != nullptr ? now->Path().size() : 0) + " of " + std::to_string(points) + " points" +
                                      (now != nullptr && now->IsPlayingPath() ? ", playing" : ", not playing"));
         };
         UnrelatedUndo();
         say("undo something else");
         RemoveNodeByIndex(index);
         Undo();
         say("delete, then undo");
         SaveAndOpen();
         say("save, then open");
         Transport::Instance().SetPlaying(false);
      }

      void ControlTake()
      {
         NewPatch();
         Transport2s();
         const int index = Make("CV Recorder", 0, 0);
         auto* n = static_cast<CVRecorderNode*>(At(index));
         n->StartRecording();
         for (int i = 0; i < 200; i++)
         {
            Transport::Instance().AdvanceAudioClock(kBlock);
            n->constantIn = 0.5f + 0.4f * (float)std::sin(i * 0.07);
            n->Value01();
         }
         n->StopRecording();
         n->StartPlayback();
         const std::vector<unsigned char> take = n->Samples();
         auto say = [&](const char* when)
         {
            auto* now = dynamic_cast<CVRecorderNode*>(At(index));
            const bool ok = now != nullptr && !take.empty() && now->Samples() == take && now->playing;
            Report("CV Recorder", when, ok, std::to_string(now != nullptr ? now->SampleCount() : 0) + " of " + std::to_string(take.size()) + " samples");
         };
         UnrelatedUndo();
         say("undo something else");
         RemoveNodeByIndex(index);
         Undo();
         say("delete, then undo");
         SaveAndOpen();
         say("save, then open");
         Transport::Instance().SetPlaying(false);
      }

      void LoopTake()
      {
         static int sFrame = 7000000;
         NewPatch();
         Transport2s();
         const int index = Make("Looper", 0, 0);
         std::vector<float> in(kBlock), l(kBlock), r(kBlock);
         int t = 0;
         auto run = [&](LooperNode* n, int blocks, bool tone)
         {
            double peak = 0.0;
            AudioNode* audio = n->GetAudioNode();
            for (int b = 0; b < blocks; b++)
            {
               for (int i = 0; i < kBlock; i++, t++)
                  in[(size_t)i] = tone ? 0.5f * (float)std::sin(t * 440.0 * 6.283185307179586 / kRate) : 0.0f;
               float* ic[2] = { in.data(), in.data() };
               float* oc[2] = { l.data(), r.data() };
               AudioBuffer ib, ob;
               ib.channels = ic;
               ob.channels = oc;
               ib.numChannels = ob.numChannels = 2;
               ib.numFrames = ob.numFrames = kBlock;
               const AudioBuffer* inputs[1] = { &ib };
               Transport::Instance().AdvanceAudioClock(kBlock);
               n->CookIfNeeded(sFrame++);
               audio->ProcessBlock(inputs, 1, ob);
               for (int i = 0; i < kBlock; i++)
                  peak = std::max(peak, (double)std::fabs(l[(size_t)i]));
            }
            return peak;
         };
         auto press = [&](LooperNode* n, int button)
         {
            n->SetButtonLevel(button, true);
            run(n, 1, true);
            n->SetButtonLevel(button, false);
            run(n, 1, true);
         };
         auto* n = static_cast<LooperNode*>(At(index));
         n->CookIfNeeded(sFrame++);
         n->GetAudioNode()->PrepareToPlay(kRate, kBlock);
         press(n, LooperNode::kRec);
         run(n, 180, true);
         press(n, LooperNode::kRec);
         for (int i = 0; i < 100; i++)
         {
            run(n, 1, false);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
         }
         const float length = n->LengthSeconds();
         auto say = [&](const char* when)
         {
            auto* now = dynamic_cast<LooperNode*>(At(index));
            double peak = 0.0;
            if (now != nullptr)
            {
               now->CookIfNeeded(sFrame++);
               now->GetAudioNode()->PrepareToPlay(kRate, kBlock);
               for (int i = 0; i < 40; i++)
               {
                  run(now, 1, false);
                  std::this_thread::sleep_for(std::chrono::milliseconds(5));
               }
               if (now->CurrentState() == LooperNode::kStopped)
                  press(now, LooperNode::kPlay);
               peak = run(now, 100, false);
            }
            char detail[96];
            snprintf(detail, sizeof(detail), "loop %.2f of %.2f s, peak %.2f", now != nullptr ? now->LengthSeconds() : 0.0f, length, peak);
            Report("Looper", when, now != nullptr && length > 0.5f && std::fabs(now->LengthSeconds() - length) < 0.05f && peak > 0.3, detail);
         };
         say("as recorded");
         UnrelatedUndo();
         say("undo something else");
         RemoveNodeByIndex(index);
         Undo();
         say("delete, then undo");
         SaveAndOpen();
         say("save, then open");
         Transport::Instance().SetPlaying(false);
      }

      void Takes()
      {
         NoteTake();
         Picture("Draw", "Source",
                 [](INode* node)
                 {
                    auto* d = static_cast<DrawNode*>(node);
                    d->canvasWidth = d->canvasHeight = 256.0f;
                    d->CookIfNeeded(1); // a new size starts empty
                    d->BeginStroke(0.2f, 0.2f);
                    d->ContinueStroke(0.8f, 0.7f);
                    d->EndStroke();
                 },
                 3, true, 0.01);
         auto run = [](INode* node)
         {
            static int sFrame = 4000000;
            for (int i = 0; i < 120; i++)
               node->CookIfNeeded(sFrame++);
         };
         Picture("Reaction Diffusion", "Compositing", run, 0, false, 0.0);
         AudioTake<SamplerNode>("Sampler", true);
         AudioTake<SamplerNode>("Sampler", false);
         AudioTake<SlicerNode>("Slicer", true);
         AudioTake<SlicerNode>("Slicer", false);
         AudioTake<GranularNode>("Granular", true);
         AudioTake<GranularNode>("Granular", false);
         AudioTake<PaulStretchNode>("PaulStretch", true);
         AudioTake<PaulStretchNode>("PaulStretch", false);
         AudioTake<MolderNode>("Molder", true);
         AudioTake<MolderNode>("Molder", false);
         AudioTake<GrainMolderNode>("Grain Molder", true);
         AudioTake<GrainMolderNode>("Grain Molder", false);
         PathTake<MacroXYNode>("Macro XY");
         PathTake<ResynthNode>("Resynthesize");
         ControlTake();
         LoopTake();
      }


      // ---- cost -----------------------------------------------------------------------------------------------
      void Cost()
      {
         static int sFrame = 5000000;
         using Clock = std::chrono::steady_clock;
         auto since = [](Clock::time_point t0) { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); };
         NewPatch();
         for (int i = 0; i < 150; i++)
            SpawnNode("Cube", "3D", (float)(i % 20) * 150.0f, (float)(i / 20) * 150.0f);
         const int drawIndex = SpawnNode("Draw", "Source", 0, 2000)->index;
         auto* draw = static_cast<DrawNode*>(At(drawIndex));
         draw->canvasWidth = draw->canvasHeight = 2048.0f;
         draw->brushSize = 0.08f;
         draw->StartRecording();
         for (int s = 0; s < 40; s++)
         {
            draw->BeginStroke(0.05f + 0.02f * s, 0.05f);
            for (int k = 1; k <= 40; k++)
               draw->ContinueStroke(0.05f + 0.02f * s + 0.05f * std::sin((float)k), 0.05f + 0.022f * k);
            draw->EndStroke();
            draw->CookIfNeeded(sFrame++);
         }
         draw->StopRecording();
         draw->CookIfNeeded(sFrame++);
         const auto tFirst = Clock::now();
         std::string text = DocText();
         const double firstMs = since(tFirst);
         const auto tSecond = Clock::now();
         text = DocText();
         const double secondMs = since(tSecond);
         gUndoStack.clear();
         const double rss0 = Platform::ProcessRssMb();
         double pushMs = 0.0, pushWorst = 0.0;
         for (int i = 0; i < 200; i++)
         {
            const auto t0 = Clock::now();
            PushUndoCheckpoint("step");
            const double ms = since(t0);
            pushMs += ms;
            pushWorst = std::max(pushWorst, ms);
            Patch::LoadParams(At(gNodes[(size_t)i % 150].index), { { "f size", std::to_string(1.0 + i * 0.01) } });
         }
         const double rss1 = Platform::ProcessRssMb();
         double undoMs = 0.0, undoWorst = 0.0;
         for (int i = 0; i < 40; i++)
         {
            const auto t0 = Clock::now();
            Undo();
            const double ms = since(t0);
            undoMs += ms;
            undoWorst = std::max(undoWorst, ms);
         }
         printf("KEEPTEST cost   %zu nodes, a 2048 px painting of %zu stamps; the patch as text is %.2f MB\n", gNodes.size(),
                draw != nullptr ? draw->RecordedStamps() : (size_t)0, (double)text.size() / 1048576.0);
         printf("KEEPTEST cost   write the state: first %.2f ms, again %.2f ms\n", firstMs, secondMs);
         printf("KEEPTEST cost   200 undo steps: %.2f ms each (slowest %.2f), memory +%.1f MB\n", pushMs / 200.0, pushWorst, rss1 - rss0);
         printf("KEEPTEST cost   undo: %.2f ms each (slowest %.2f)\n", undoMs / 40.0, undoWorst);
      }
   }

void FrameTest_KEEPTEST(int frameId, GLFWwindow* window)
{
   const char* which = getenv("INFINITE_KEEPTEST");
   if (which == nullptr || frameId != 4)
      return;
   const std::string what = which;
   if (what == "types" || what == "all")
      Types();
   if (what == "takes" || what == "all")
      Takes();
   if (what == "panels" || what == "all")
      Panels();
   if (what == "docs")
      Docs();
   if (what == "cost" || what == "all")
      Cost();
   printf("KEEPTEST %s: %d checks, %d failed  %s\n", which, sChecks, sFails, sFails == 0 ? "OK" : "FAIL");
   fflush(stdout);
   glfwSetWindowShouldClose(window, GLFW_TRUE);
}

// INFINITE_KEEPTEST_PLUGIN=<dir> (tools/plugin/keep_host.cpp, inside the plugin's engine): the file <dir>/record
// presses record on every Note Capturer and paints a stroke on every Draw, <dir>/stop presses stop then play, as a
// player would. Never set by a host.
void KeepTestPluginTick()
{
   static const char* const dir = getenv("INFINITE_KEEPTEST_PLUGIN");
   if (dir == nullptr)
      return;
   static int stage = 0;
   auto there = [](const char* name) { std::error_code ec; return std::filesystem::exists(AppPaths::FsPath(std::string(dir) + "/" + name), ec); };
   const bool press = stage == 0 && there("record"), stop = stage == 1 && there("stop");
   if (!press && !stop)
      return;
   stage++;
   for (GraphNode& gn : gNodes)
   {
      if (auto* take = dynamic_cast<NoteCapturerNode*>(gn.node.get()))
      {
         if (press)
            take->StartRecording();
         else
         {
            take->StopRecording();
            take->StartPlayback();
         }
      }
      if (auto* draw = dynamic_cast<DrawNode*>(gn.node.get()); draw != nullptr && press)
      {
         draw->BeginStroke(0.2f, 0.2f);
         draw->ContinueStroke(0.8f, 0.7f);
         draw->EndStroke();
      }
   }
   gPatchDirty = true;
}
}
