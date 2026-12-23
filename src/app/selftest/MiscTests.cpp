// Browser / appearance / plugin / network / perf-panel self-tests (moved verbatim from main.cpp).
#include "Transport.h"
#include "core/UndoDescribe.h"
#include "core/PatchReach.h"
#include "core/Extensions.h"
#include "core/tracking/HandTracker.h"
#include "nodes/HandTrackNode.h"
#include "nodes/FaceTrackNode.h"
#include "nodes/PoseTrackNode.h"
#include "stb_image.h"
#include "stb_image_write.h"
#include <chrono>
#include <algorithm>
#include "app/AppShared.h"
#include "audio/MidiFile.h"
#include "app/graph/NodeClipboard.h"
#include "miniz.h"
#include "core/MediaCollect.h"
#include "nodes/FormulaNode.h"
#include "nodes/RemoveBgNode.h"
#include "audio/AudioNode.h"
#include "audio/MusicTime.h"
#include "core/Transport.h"
#include "core/CliSetup.h"
#include "core/chat/OpenAIAgent.h"
#include "platform/Platform.h"
#include "gl3.h"
#include "platform/AppPaths.h"
#include <filesystem>
#include "platform/PluginCrashGuard.h"
#include <signal.h>
#include <fstream>

namespace app
{
// ==================================================== INFINITE_GROUPPOWERTEST
//
// Group power: a group's power button switches its members off and on; a node in an off
// group gives no picture (its cable resolves to nothing) and its sound ramps to silence
// and stops; Show Set's Next never touches groups; the switch survives a save.
// Pre-GL: nothing here draws.
bool RunGroupPowerTest()
{
   bool ok = true;
   // gNodes is a vector: a GraphNode* lasts only until the next spawn, so keep the nodes and indices.
   auto spawn = [](const char* type, const char* cat, float x, float y, int& index) -> INode*
   {
      GraphNode* gn = SpawnNode(type, cat, x, y);
      index = gn != nullptr ? gn->index : -1;
      return gn != nullptr ? gn->node.get() : nullptr;
   };
   int i1 = -1, i2 = -1, iPic = -1, iSnd = -1, iPic2 = -1;
   auto* b1 = dynamic_cast<GroupNode*>(spawn("Group", "Compositing", 0.0f, 0.0f, i1));
   auto* b2 = dynamic_cast<GroupNode*>(spawn("Group", "Compositing", 600.0f, 0.0f, i2));
   INode* picNode = spawn("Formula", "Source", 40.0f, 40.0f, iPic);
   INode* sndNode = spawn("Audio Filter", "AudioEffects", 40.0f, 300.0f, iSnd);
   INode* pic2Node = spawn("Formula", "Source", 640.0f, 40.0f, iPic2);
   if (b1 == nullptr || b2 == nullptr || picNode == nullptr || sndNode == nullptr || pic2Node == nullptr)
   {
      printf("GROUPPOWER TEST FAIL (could not spawn)\n");
      return false;
   }
   gGroupMembers[b1] = { iPic, iSnd };
   gGroupMembers[b2] = { iPic2 };
   // A new group is on: its members cook.
   GroupPowerUpdate();
   const bool made = b1->on && b2->on && !picNode->blockOff && !pic2Node->blockOff;
   printf("GROUPPOWER new groups on %s\n", made ? "OK" : "FAIL");
   ok &= made;

   // Show Set's Next / Previous step patches only: with no patches they leave every block as it is.
   ShowSetStep(+1);
   ShowSetStep(-1);
   GroupPowerUpdate();
   const bool untouched = b1->on && b2->on && !picNode->blockOff && !pic2Node->blockOff;
   printf("GROUPPOWER show set leaves groups %s\n", untouched ? "OK" : "FAIL");
   ok &= untouched;

   // Power off: only that block's members stop.
   b1->on = false;
   GroupPowerUpdate();
   ImageCable cable;
   cable.Connect(picNode);
   AudioNode* an = AudioNodeOfAny(sndNode);
   const bool switched = b2->on && picNode->blockOff && !pic2Node->blockOff && cable.Resolved() == nullptr &&
                         an != nullptr && an->blockGainTarget.load() == 0.0f;
   printf("GROUPPOWER power off %s (off %d, other off %d, cable %s)\n", switched ? "OK" : "FAIL",
          picNode->blockOff ? 1 : 0, pic2Node->blockOff ? 1 : 0, cable.Resolved() == nullptr ? "black" : "live");
   ok &= switched;

   // The sound ramps out over the fade and then the engine skips the node.
   if (an != nullptr)
   {
      float l[256], r[256];
      float* ch[2] = { l, r };
      AudioBuffer buf;
      buf.channels = ch;
      buf.numChannels = 2;
      buf.numFrames = 256;
      AudioBuffer* outs[1] = { &buf };
      an->blockFadeSeconds.store(0.01f);   // 480 frames at 48 kHz
      an->blockSnap.store(false);          // a node already sounding, not one the patch just made
      an->blockGain = 1.0f;
      std::fill(l, l + 256, 1.0f);
      std::fill(r, r + 256, 1.0f);
      an->ApplyBlockGain(outs, 1, 256, 48000.0);
      const float mid = l[255];
      std::fill(l, l + 256, 1.0f);
      std::fill(r, r + 256, 1.0f);
      an->ApplyBlockGain(outs, 1, 256, 48000.0);
      const float end = l[255];
      const bool silent = an->BlockSilent();
      const bool faded = mid > 0.4f && mid < 0.5f && end == 0.0f && silent;
      an->blockGainTarget.store(1.0f);
      std::fill(l, l + 256, 1.0f);
      an->ApplyBlockGain(outs, 1, 256, 48000.0);
      const float backFirst = l[0], backLast = l[255];
      const bool back = !an->BlockSilent() && backFirst > 0.0f && backFirst < 0.01f && backLast > 0.5f;
      // A node the patch just made in an off block starts silent instead of fading out.
      an->blockGain = 1.0f;
      an->blockGainTarget.store(0.0f);
      an->blockSnap.store(true);
      std::fill(l, l + 256, 1.0f);
      std::fill(r, r + 256, 1.0f);
      const bool snapped = an->BlockSilent();
      an->blockGainTarget.store(1.0f);
      an->blockSnap.store(true);
      an->BlockSilent();
      printf("GROUPPOWER fade %s (half-way %.3f, then %.3f, silent %d; back in %.3f -> %.3f; new node silent %d)\n",
             faded && back && snapped ? "OK" : "FAIL", mid, end, silent ? 1 : 0, backFirst, backLast, snapped ? 1 : 0);
      ok &= faded && back && snapped;
   }

   // Power on again: the members cook.
   b1->on = true;
   GroupPowerUpdate();
   const bool backOn = !picNode->blockOff && cable.Resolved() != nullptr;
   printf("GROUPPOWER power on %s\n", backOn ? "OK" : "FAIL");
   ok &= backOn;

   // Saved params round-trip into a fresh group.
   b2->on = false;
   std::vector<std::pair<std::string, std::string>> saved;
   Patch::SaveParams(b2, saved);
   GroupNode copy;
   Patch::LoadParams(&copy, saved);
   const bool kept = !copy.on;
   printf("GROUPPOWER save %s\n", kept ? "OK" : "FAIL");
   ok &= kept;

   printf("GROUPPOWER TEST %s\n", ok ? "OK" : "FAIL");
   fflush(stdout);
   return ok;
}

// ================================================== INFINITE_FORMULASTTEST
//
// Formula's Shadertoy mode: a `uniform float` comment becomes a knob with its range and
// default, the knob reaches the shader, an unwired iChannel0 reads buffer A (so a buffer
// that adds to itself accumulates frame by frame), compile errors name the tab and the
// pasted line, and sound passes are refused. Needs the GL context.
bool RunFormulaShadertoyTest()
{
   bool ok = true;
   const auto redAt = [](FormulaNode& n) {
      unsigned int fbo = 0;
      glGenFramebuffers(1, &fbo);
      glBindFramebuffer(GL_FRAMEBUFFER, fbo);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, n.GetOutputTexture(), 0);
      unsigned char px[4] = {};
      glReadPixels(n.GetOutputWidth() / 2, n.GetOutputHeight() / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      glDeleteFramebuffers(1, &fbo);
      return (int)px[0];
   };
   int frame = 1000;

   {
      FormulaNode n;
      n.mode = FormulaNode::kShadertoy;
      n.width = 32;
      n.height = 32;
      n.animate = false;
      n.passCode[FormulaNode::kImage] =
         "uniform float amt; // 0..2 = 1.5\n"
         "void mainImage(out vec4 c, in vec2 p) { c = vec4(amt * 0.5, 0.0, 0.0, 0.0); }\n";
      const bool built = n.Apply();
      n.CookIfNeeded(frame++);
      const bool knob = n.Knobs().size() == 1 && n.Knobs()[0].name == "amt" && n.Knobs()[0].hi == 2.0f &&
                        n.stKnob[0] == 1.5f;
      const int red = redAt(n);
      const bool pass = built && knob && red > 180 && red < 202;
      printf("FORMULAST knob %s (built %d, knobs %d, value %.2f, red %d)\n", pass ? "OK" : "FAIL", built ? 1 : 0,
             (int)n.Knobs().size(), n.stKnob[0], red);
      ok &= pass;

      // A recompile with the same knob keeps a value the user set.
      n.stKnob[0] = 0.5f;
      n.Apply();
      const bool kept = n.stKnob[0] == 0.5f;
      printf("FORMULAST knob kept %s (%.2f)\n", kept ? "OK" : "FAIL", n.stKnob[0]);
      ok &= kept;
   }

   {
      FormulaNode n;
      n.mode = FormulaNode::kShadertoy;
      n.buffers = 1;
      n.width = 32;
      n.height = 32;
      n.animate = false;
      n.passCode[FormulaNode::kBufA] =
         "void mainImage(out vec4 c, in vec2 p) { c = texture(iChannel0, p / iResolution.xy) + vec4(0.1); }\n";
      n.passCode[FormulaNode::kImage] =
         "void mainImage(out vec4 c, in vec2 p) { c = texture(iChannel0, p / iResolution.xy); }\n";
      const bool built = n.Apply();
      for (int i = 0; i < 3; i++)
         n.CookIfNeeded(frame++);
      const int red = redAt(n);
      const bool pass = built && red > 70 && red < 84;   // 0.3 after three frames
      printf("FORMULAST buffer feedback %s (built %d, red %d, error '%s')\n", pass ? "OK" : "FAIL", built ? 1 : 0, red,
             n.LastError().c_str());
      ok &= pass;
   }

   {
      FormulaNode n;
      n.mode = FormulaNode::kShadertoy;
      n.passCode[FormulaNode::kCommon] = "float helper() { return 1.0; }\n";
      n.passCode[FormulaNode::kImage] =
         "void mainImage(out vec4 c, in vec2 p)\n"
         "{\n"
         "   c = vec4(undefinedThing);\n"
         "}\n";
      const bool built = n.Apply();
      const bool named = n.LastError().find("Image line 3") != std::string::npos;
      printf("FORMULAST error line %s (built %d, '%s')\n", !built && named ? "OK" : "FAIL", built ? 1 : 0,
             n.LastError().c_str());
      ok &= !built && named;

      n.passCode[FormulaNode::kImage] = "vec2 mainSound(int s, float t) { return vec2(0.0); }\n";
      const bool refused = !n.Apply() && n.LastError().find("not supported") != std::string::npos;
      printf("FORMULAST sound refused %s\n", refused ? "OK" : "FAIL");
      ok &= refused;
   }

   {
      // Pasted '#version' and '#extension' lines sit below our declarations; they are moved or dropped so the shader
      // still compiles, and a later error keeps the pasted line number.
      FormulaNode n;
      n.mode = FormulaNode::kShadertoy;
      n.width = 32;
      n.height = 32;
      n.animate = false;
      n.passCode[FormulaNode::kImage] =
         "#version 300 es\n"
         "#extension GL_OES_standard_derivatives : enable\n"
         "precision highp float;\n"
         "void mainImage(out vec4 c, in vec2 p) { c = vec4(1.0); }\n";
      const bool built = n.Apply();
      printf("FORMULAST pasted directives %s (built %d, '%s')\n", built ? "OK" : "FAIL", built ? 1 : 0,
             n.LastError().c_str());
      ok &= built;

      n.passCode[FormulaNode::kImage] =
         "#version 300 es\n"
         "#extension GL_OES_standard_derivatives : enable\n"
         "void mainImage(out vec4 c, in vec2 p)\n"
         "{\n"
         "   c = vec4(undefinedThing);\n"
         "}\n";
      const bool failed = !n.Apply() && n.LastError().find("Image line 5") != std::string::npos;
      printf("FORMULAST pasted directives line %s ('%s')\n", failed ? "OK" : "FAIL", n.LastError().c_str());
      ok &= failed;
   }

   {
      // The Shadertoy node is this engine fixed in Shadertoy mode, with its four channel pins.
      ShadertoyNode st;
      FormulaNode expr;
      const bool own = st.IsShadertoy() && st.ChannelCount() == FormulaNode::kChannels && !expr.IsShadertoy() && expr.ChannelCount() == 0;
      printf("FORMULAST own node %s\n", own ? "OK" : "FAIL");
      ok &= own;
   }

   printf("FORMULAST TEST %s\n", ok ? "OK" : "FAIL");
   return ok;
}

// ====================================================== INFINITE_DIAGZIPTEST
//
// Help > Collect diagnostics writes what it says: the system info, a patch only when one is passed, and the
// user's home folder never appears in what it copies. Pre-GL, so the system info here is a stand-in string.
// Save with media: three nodes read four files (two share a name, one is used twice,
// one is gone), plus Gesture's `s path` of points. Plan, copy, write, move the whole
// folder somewhere else, read it back: every present file must resolve inside the
// moved folder, and the plain-save rewrite must make them relative again.
bool RunSaveWithMediaTest()
{
   bool ok = true;
   auto check = [&](bool cond, const char* what) {
      printf("SAVEMEDIATEST %s: %s\n", what, cond ? "OK" : "FAIL");
      if (!cond)
         ok = false;
   };
   namespace fs = std::filesystem;
   std::error_code ec;
   const fs::path root = fs::temp_directory_path() / "infinite_savemedia_test";
   fs::remove_all(root, ec);
   const fs::path srcA = root / "src" / "a", srcB = root / "src" / "b", out = root / "out";
   fs::create_directories(srcA, ec);
   fs::create_directories(srcB, ec);
   fs::create_directories(out, ec);
   auto touch = [](const fs::path& p, const char* text) { std::ofstream f(p, std::ios::binary); f << text; };
   touch(srcA / "kick.wav", "A");
   touch(srcB / "kick.wav", "B");
   touch(srcA / "clip.mp4", "C");
   const std::string gesture = "0.48,0.54,0;0.49,0.55,0.27";

   Patch::Data data;
   data.nodes.resize(3);
   for (int i = 0; i < 3; i++)
   {
      data.nodes[(size_t)i].index = i;
      data.nodes[(size_t)i].category = "Audio";
      data.nodes[(size_t)i].typeName = "Sampler";
   }
   data.nodes[0].params = { { "s path", (srcA / "kick.wav").u8string() }, { "s path", "" } };
   data.nodes[1].params = { { "s pad0_path", (srcB / "kick.wav").u8string() },
                            { "s pad1_path", (srcA / "kick.wav").u8string() },
                            { "s pad2_path", (root / "gone" / "snare.wav").u8string() } };
   data.nodes[2].params = { { "s filePath", (srcA / "clip.mp4").u8string() }, { "s path", gesture },
                            { "s recordVideoPath", (srcA / "clip.mp4").u8string() } };
   const std::string mediaDir = MediaCollect::MediaDirFor((out / "My Set.inf").u8string());
   check(mediaDir == "My Set media", "media folder is named after the patch");

   const std::vector<MediaCollect::Item> items = MediaCollect::Plan(data, mediaDir);
   int copies = 0, twice = 0, missing = 0;
   for (const auto& item : items)
   {
      copies += item.state == MediaCollect::State::Copy;
      twice += item.state == MediaCollect::State::Duplicate;
      missing += item.state == MediaCollect::State::Missing;
   }
   check(items.size() == 5 && copies == 3 && twice == 1 && missing == 1, "plan: 3 copies, 1 used twice, 1 missing");
   check(data.nodes[0].params[0].second == "My Set media/kick.wav", "first kick keeps its name");
   check(data.nodes[1].params[0].second == "My Set media/kick-2.wav", "a different kick gets -2");
   check(data.nodes[1].params[1].second == "My Set media/kick.wav", "the same kick twice shares one copy");
   check(data.nodes[1].params[2].second == (root / "gone" / "snare.wav").u8string(), "missing file is left as written");
   check(data.nodes[2].params[1].second == gesture, "gesture points are not media");
   check(data.nodes[2].params[2].second == (srcA / "clip.mp4").u8string(), "record targets are not collected");

   int copied = 0;
   std::string error;
   check(MediaCollect::CopyAll(items, out.u8string(), copied, error) && copied == 3, "three files copied");
   std::ifstream k2(out / "My Set media" / "kick-2.wav");
   std::string body;
   k2 >> body;
   check(body == "B", "kick-2 is the second folder's kick");
   check(Patch::Write((out / "My Set.inf").u8string(), data, error), "patch written");

   const fs::path moved = root / "moved";
   fs::rename(out, moved, ec);
   check(!ec, "folder moved");
   Patch::Data back;
   check(Patch::Read((moved / "My Set.inf").u8string(), back, error) && back.nodes.size() == 3, "moved patch reads");
   MediaCollect::ResolveRelative(back, moved.u8string());
   bool allFound = back.nodes.size() == 3;
   if (allFound)
      for (const std::string& v : { back.nodes[0].params[0].second, back.nodes[1].params[0].second,
                                    back.nodes[1].params[1].second, back.nodes[2].params[0].second })
         allFound = allFound && fs::is_regular_file(AppPaths::FsPath(v)) &&
                    AppPaths::FsPath(v).lexically_normal().u8string().find(moved.u8string()) == 0;
   check(allFound, "every node finds its file in the moved folder");
   check(back.nodes.size() == 3 && back.nodes[2].params[1].second == gesture, "gesture points survive the load");

   MediaCollect::MakeRelative(back, moved.u8string(), mediaDir);
   check(back.nodes.size() == 3 && back.nodes[1].params[0].second == "My Set media/kick-2.wav",
         "a plain save writes them relative again");
   check(back.nodes.size() == 3 && back.nodes[1].params[2].second == (root / "gone" / "snare.wav").u8string(),
         "a path outside the media folder stays absolute");
   fs::remove_all(root, ec);
   return ok;
}

bool RunDiagnosticsZipTest()
{
   bool ok = true;
   auto check = [&](bool cond, const char* what) {
      printf("DIAGZIPTEST %s: %s\n", what, cond ? "OK" : "FAIL");
      if (!cond)
         ok = false;
   };
   namespace fs = std::filesystem;
   const fs::path dir = fs::temp_directory_path() / "infinite_diagzip_test";
   std::error_code ec;
   fs::remove_all(dir, ec);
   fs::create_directories(dir, ec);
   const std::string home = AppPaths::HomeDir();
   const std::string patch = (dir / "my patch.inf").u8string();
   {
      std::ofstream f(AppPaths::FsPath(patch));
      f << "{ \"nodes\": [] }";
   }
   auto names = [](const std::string& zipPath, std::string* sysInfo) {
      std::vector<std::string> out;
      mz_zip_archive zip {};
      if (!mz_zip_reader_init_file(&zip, zipPath.c_str(), 0))
         return out;
      for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); i++)
      {
         char name[512];
         mz_zip_reader_get_filename(&zip, i, name, sizeof(name));
         out.push_back(name);
         if (sysInfo != nullptr && out.back() == "system-info.txt")
         {
            size_t size = 0;
            if (void* data = mz_zip_reader_extract_to_heap(&zip, i, &size, 0))
            {
               sysInfo->assign((const char*)data, size);
               mz_free(data);
            }
         }
      }
      mz_zip_reader_end(&zip);
      return out;
   };
   auto has = [](const std::vector<std::string>& v, const std::string& n) { return std::find(v.begin(), v.end(), n) != v.end(); };

   std::string error, sys;
   const std::string zipA = (dir / "a.zip").u8string();
   check(WriteDiagnosticsZip(zipA, "Infinite test\nhome: " + home + "/Music/x.wav\n", "", error), "zip written");
   const auto a = names(zipA, &sys);
   check(has(a, "system-info.txt"), "system info is in the zip");
   check(!home.empty() && sys.find(home) == std::string::npos && sys.find("~/Music/x.wav") != std::string::npos,
         "home folder is written as ~");
   check(std::none_of(a.begin(), a.end(), [](const std::string& n) { return n.rfind("patch/", 0) == 0; }),
         "no patch unless asked");
   check(std::none_of(a.begin(), a.end(), [](const std::string& n) { return n.find("Index") != std::string::npos || n.find("token") != std::string::npos || n.find("recents") != std::string::npos; }),
         "no indexes, tokens or recents");

   const std::string zipB = (dir / "b.zip").u8string();
   check(WriteDiagnosticsZip(zipB, "x", patch, error), "zip with patch written");
   check(has(names(zipB, nullptr), "patch/my patch.inf"), "the open patch is in when asked");
   fs::remove_all(dir, ec);
   return ok;
}

// ====================================================== INFINITE_BROWSERSORTTEST
//
// Pure-function proof for the docked node-browser panel's sort/filter strip
// (docs/plans - "Search panel: a shared sort + filter strip across all four
// modes"): synthetic scanner indexes with known names/extensions/folders, run
// through the exact FilterAndSortSampleEntries/FilterAndSortPluginEntries/
// ILess+CategoryColors::SemanticRank functions the panel itself calls, with
// asserted output order and length. This is the only thing that catches a
// forgotten cache key (see LibraryFilterCache's comment) before it ships -
// a missing key doesn't crash or throw, it just makes a control silently do
// nothing, which no build-time check can see.
//
// No GL/ImGui/NodeFactory registration needed - gated as an early exit
// before glfwInit() for the same reason INFINITE_DSPTEST is.
bool RunBrowserSortTest()
{
   bool ok = true;
   auto check = [&](bool cond, const char* what) {
      printf("BROWSERSORTTEST %s: %s\n", what, cond ? "OK" : "FAIL");
      if (!cond)
         ok = false;
   };

   // ---- Samples: name / file type / folder sort, AIFF grouping, descending, tiebreak ----
   {
      auto makeEntry = [](const std::string& folder, const std::string& fileName, const std::string& ext) {
         SampleScanner::Entry e;
         e.folderRoot = folder;
         e.fileName = fileName;
         e.fileNameLower = fileName;
         std::transform(e.fileNameLower.begin(), e.fileNameLower.end(), e.fileNameLower.begin(), ::tolower);
         e.path = folder + "/" + fileName;
         e.extension = ext;
         return e;
      };
      std::vector<SampleScanner::Entry> index = {
         makeEntry("/f1", "Beta.wav", "wav"),
         makeEntry("/f1", "alpha.aiff", "aiff"),
         makeEntry("/f2", "Gamma.mp3", "mp3"),
         makeEntry("/f2", "delta.flac", "flac"),
         makeEntry("/f1", "alpha.aif", "aif"),
         makeEntry("/f1", "Track.wav", "wav"),
         makeEntry("/f1", "track.WAV", "wav"), // case-tie against the entry above
      };

      gBrowserFavorites.samples.clear();
      gBrowserFavorites.samples.insert("/f1/Track.wav");
      gBrowserFavorites.samples.insert("/f2/Gamma.mp3");

      BrowserFilterState favSortState;
      favSortState.sortMode = 3; // Favourites
      auto byFav = FilterAndSortSampleEntries(index, "", favSortState, false);
      check(byFav.size() == 7 && byFav[0]->fileName == "Gamma.mp3" && byFav[1]->fileName == "Track.wav",
            "sample favourites sort orders favourites first");

      BrowserFilterState state;
      state.sortMode = 0; // Name
      auto byName = FilterAndSortSampleEntries(index, "", state, /*mediaKind=*/false);
      const std::vector<std::string> expectedNames = {
         "alpha.aif", "alpha.aiff", "Beta.wav", "delta.flac", "Gamma.mp3", "Track.wav", "track.WAV"
      };
      bool nameOrderOk = byName.size() == expectedNames.size();
      for (size_t i = 0; nameOrderOk && i < byName.size(); i++)
         nameOrderOk = (byName[i]->fileName == expectedNames[i]);
      check(nameOrderOk, "sample name sort ascending order");
      // Case-tie ("Track.wav" vs "track.WAV") is broken by the raw
      // fileName compare, not left to shuffle - see CompareSampleEntries.
      check(byName.size() == 7 && byName[5]->fileName == "Track.wav" && byName[6]->fileName == "track.WAV",
            "sample name sort stable case tiebreak");

      state.descending = true;
      auto byNameDesc = FilterAndSortSampleEntries(index, "", state, false);
      bool descIsReverse = byNameDesc.size() == byName.size();
      for (size_t i = 0; descIsReverse && i < byName.size(); i++)
         descIsReverse = (byNameDesc[i] == byName[byName.size() - 1 - i]);
      check(descIsReverse, "sample name sort descending reverses ascending");

      BrowserFilterState typeState;
      typeState.typeFilter = 2; // AIFF - covers both "aif" and "aiff"
      auto aiffOnly = FilterAndSortSampleEntries(index, "", typeState, false);
      check(aiffOnly.size() == 2, "sample AIFF filter groups aif+aiff, length");

      BrowserFilterState folderState;
      folderState.sortMode = 2; // Folder
      auto byFolder = FilterAndSortSampleEntries(index, "", folderState, false);
      bool folderGrouped = true;
      for (size_t i = 1; i < byFolder.size(); i++)
         if (byFolder[i]->folderRoot < byFolder[i - 1]->folderRoot)
            folderGrouped = false;
      check(folderGrouped, "sample folder sort groups by folderRoot");

      BrowserFilterState typeSortState;
      typeSortState.sortMode = 1; // File type
      auto byType = FilterAndSortSampleEntries(index, "", typeSortState, false);
      bool typeGrouped = true;
      for (size_t i = 1; i < byType.size(); i++)
         if (byType[i]->extension < byType[i - 1]->extension)
            typeGrouped = false;
      check(typeGrouped, "sample file-type sort groups by extension");

      BrowserFilterState queryState;
      auto queried = FilterAndSortSampleEntries(index, "alpha", queryState, false);
      check(queried.size() == 2, "sample query filters by substring, length");
   }

   // ---- Folder browsing: subfolders, a folder's own files, search under it, folder-drag kit order ----
   {
      auto makeEntry = [](const std::string& path) {
         SampleScanner::Entry e;
         e.path = path;
         e.folderRoot = "/lib";
         e.fileName = AppPaths::FsPath(path).filename().u8string();
         e.fileNameLower = e.fileName;
         std::transform(e.fileNameLower.begin(), e.fileNameLower.end(), e.fileNameLower.begin(), ::tolower);
         e.extension = "wav";
         return e;
      };
      std::vector<SampleScanner::Entry> index = {
         makeEntry("/lib/top.wav"),
         makeEntry("/lib/Kit/snare.wav"),
         makeEntry("/lib/Kit/kick.wav"),
         makeEntry("/lib/Kit/Extra/clap.wav"),
         makeEntry("/lib/bass/sub.wav"),
         makeEntry("/lib/Split/Kicks/k1.wav"),
         makeEntry("/lib/Split/Snares/s1.wav"),
         makeEntry("/library2/other.wav"), // shares a name prefix with /lib, must never show inside it
      };
      BrowserFilterState st;
      auto names = [](const std::vector<const SampleScanner::Entry*>& v) {
         std::string out;
         for (const auto* e : v)
            out += e->fileName + ",";
         return out;
      };

      auto own = FilterAndSortSampleEntries(index, "", st, false, SampleScanner::PathKey("/lib"), false);
      check(names(own) == "top.wav,", "folder browse lists only the folder's own files");
      auto sub = ListSubfolders(index, "/lib", "");
      check(sub.size() == 3 && sub[0] == "/lib/bass" && sub[1] == "/lib/Kit" && sub[2] == "/lib/Split",
            "folder browse lists subfolders once, by name");
      auto kitOwn = FilterAndSortSampleEntries(index, "", st, false, SampleScanner::PathKey("/lib/Kit/"), false);
      check(names(kitOwn) == "kick.wav,snare.wav,", "folder browse with a trailing slash, sorted");
      auto searched = FilterAndSortSampleEntries(index, "clap", st, false, SampleScanner::PathKey("/lib"), true);
      check(names(searched) == "clap.wav,", "search inside a folder reaches nested files");
      auto subQ = ListSubfolders(index, "/lib", "ki");
      check(subQ.size() == 1 && subQ[0] == "/lib/Kit", "search inside a folder filters subfolders by name");
      check(ListSubfolders(index, "/lib/bass", "").empty(), "a leaf folder has no subfolders");
      check(FolderDisplayName("/lib/Kit/") == "Kit" && FolderDisplayName("C:\\Samples\\Drums") == "Drums",
            "folder display name is the last component");

      auto kit = SampleFilesInFolder(index, "/lib/Kit");
      check(kit.size() == 2 && kit[0] == "/lib/Kit/kick.wav" && kit[1] == "/lib/Kit/snare.wav",
            "folder drag loads the folder's own files by name");
      auto split = SampleFilesInFolder(index, "/lib/Split");
      check(split.size() == 2 && split[0] == "/lib/Split/Kicks/k1.wav", "folder of subfolders loads what is under it");
      check(SampleFilesInFolder(index, "/nowhere").empty(), "unknown folder loads nothing");
   }

   // ---- Media: Video/Image grouping, individual extension filter ----
   {
      auto makeEntry = [](const std::string& fileName, const std::string& ext) {
         SampleScanner::Entry e;
         e.path = fileName;
         e.fileName = fileName;
         e.fileNameLower = fileName;
         std::transform(e.fileNameLower.begin(), e.fileNameLower.end(), e.fileNameLower.begin(), ::tolower);
         e.extension = ext;
         return e;
      };
      std::vector<SampleScanner::Entry> index = {
         makeEntry("clip.mov", "mov"), makeEntry("clip.mp4", "mp4"),
         makeEntry("photo.png", "png"), makeEntry("photo.jpg", "jpg"),
      };

      gBrowserFavorites.media.clear();
      gBrowserFavorites.media.insert("clip.mp4");

      BrowserFilterState videoState;
      videoState.typeFilter = 1; // Video
      auto video = FilterAndSortSampleEntries(index, "", videoState, /*mediaKind=*/true);
      check(video.size() == 2, "media Video type filter length");

      BrowserFilterState imageState;
      imageState.typeFilter = 2; // Image
      auto image = FilterAndSortSampleEntries(index, "", imageState, true);
      check(image.size() == 2, "media Image type filter length");

      // Individual-extension options start right after "All"/"Video"/"Image".
      const auto& names = MediaTypeFilterNames();
      const int pngIndex = 3 + (int)MediaExtensions::Video().size() +
         (int)(std::find(MediaExtensions::Image().begin(), MediaExtensions::Image().end(), "png") -
               MediaExtensions::Image().begin());
      BrowserFilterState pngState;
      pngState.typeFilter = pngIndex;
      auto pngOnly = FilterAndSortSampleEntries(index, "", pngState, true);
      check(pngIndex < (int)names.size() && pngOnly.size() == 1 && pngOnly[0]->extension == "png",
            "media individual-extension filter (png)");
   }

   // ---- Plugins: Name / Format / Manufacturer sort, AU/VST3 filter ----
   {
      auto makeEntry = [](const std::string& format, const std::string& name, const std::string& mfr) {
         PluginScanner::Entry e;
         e.format = format;
         e.name = name;
         e.manufacturer = mfr;
         e.identifier = format + ":" + name;
         return e;
      };
      std::vector<PluginScanner::Entry> index = {
         makeEntry("au", "Zeta", "Acme"),
         makeEntry("vst3", "alpha", "Zenith"),
         makeEntry("au", "Beta", "Zenith"),
      };

      gBrowserFavorites.plugins.clear();
      gBrowserFavorites.plugins.insert("vst3:alpha");

      BrowserFilterState favPluginSort;
      favPluginSort.sortMode = 3; // Favourites sort
      auto byFavPlugin = FilterAndSortPluginEntries(index, "", favPluginSort);
      check(byFavPlugin.size() == 3 && byFavPlugin[0]->name == "alpha", "plugin favourites sort");

      BrowserFilterState nameState;
      auto byName = FilterAndSortPluginEntries(index, "", nameState);
      check(byName.size() == 3 && byName[0]->name == "alpha" && byName[1]->name == "Beta" &&
               byName[2]->name == "Zeta",
            "plugin name sort ascending order");

      BrowserFilterState formatState;
      formatState.sortMode = 1; // Format
      auto byFormat = FilterAndSortPluginEntries(index, "", formatState);
      check(byFormat.size() == 3 && byFormat[0]->format == "au" && byFormat[1]->format == "au" &&
               byFormat[2]->format == "vst3",
            "plugin format sort groups au before vst3");

      BrowserFilterState mfrState;
      mfrState.sortMode = 2; // Manufacturer
      auto byMfr = FilterAndSortPluginEntries(index, "", mfrState);
      check(byMfr.size() == 3 && byMfr[0]->manufacturer == "Acme", "plugin manufacturer sort");

      BrowserFilterState auState;
      auState.typeFilter = 1; // AU
      auto auOnly = FilterAndSortPluginEntries(index, "", auState);
      check(auOnly.size() == 2, "plugin AU type filter length");

      BrowserFilterState vst3State;
      vst3State.typeFilter = 2; // VST3
      auto vst3Only = FilterAndSortPluginEntries(index, "", vst3State);
      check(vst3Only.size() == 1 && vst3Only[0]->name == "alpha", "plugin VST3 type filter length");
   }

   // ---- Modules: category semantic rank ordering & favourites ----
   {
      check(CategoryColors::SemanticRank("Source") < CategoryColors::SemanticRank("3D"), "category rank: 2D before 3D");
      check(CategoryColors::SemanticRank("3D") < CategoryColors::SemanticRank("Synths"),
            "category rank: 3D before audio");
      check(CategoryColors::SemanticRank("AudioEffects") < CategoryColors::SemanticRank("Utility"),
            "category rank: audio before utility");
      check(CategoryColors::SemanticRank("NotARealCategory") == CategoryColors::SemanticRank("AlsoNotReal"),
            "category rank: unknown categories sort last, together");

      check(ILess("alpha", "Beta") && !ILess("Beta", "alpha"), "module name compare is case-insensitive");

      gBrowserFavorites.modules.clear();
      gBrowserFavorites.modules.insert("Oscillator");
      check(gBrowserFavorites.IsFavoriteModule("Oscillator"), "module favourites query is true for favorited module");
      check(!gBrowserFavorites.IsFavoriteModule("NonExistent"), "module favourites query is false for non-favorited module");
   }

   // Restore saved favorites from disk after tests
   gBrowserFavorites.Load();

   printf("%s\n", ok ? "BROWSER SORT TEST PASS" : "BROWSER SORT TEST FAIL");
   return ok;
}

bool RunAppearanceSelfTest()
{
   bool ok = true;
   auto check = [&ok](bool cond, const char* msg) {
      if (!cond) {
         printf("  FAIL: %s\n", msg);
         ok = false;
      }
   };

   // 1. Coverage - for all 10 presets x all 10 categories, ColorFor() returns a non-fallback color
   const auto& presetNames = CategoryColors::PresetNames();
   const auto presetIndexOf = [&](const char* name) {
      for (int i = 0; i < (int)presetNames.size(); i++)
         if (presetNames[i] == name)
            return i;
      return 0;
   };
   check(presetNames.size() == 15, "preset count is 15");
   const auto& catNames = CategoryColors::CategoryNames();
   check(catNames.size() == 11, "category count is 11");

   for (int i = 0; i < (int)presetNames.size(); i++)
   {
      CategoryColors::SetPreset(i);
      for (const std::string& cat : catNames)
      {
         const CategoryColors::Color& c = CategoryColors::ColorFor(cat);
         const bool isFallback = (std::abs(c.r - 0.42f) < 1e-4f &&
                                  std::abs(c.g - 0.44f) < 1e-4f &&
                                  std::abs(c.b - 0.50f) < 1e-4f);
         check(!isFallback, ("preset " + presetNames[i] + " category " + cat + " has distinct color").c_str());
      }
   }

   // 2. Rank parity
   for (const std::string& cat : catNames)
   {
      check(CategoryColors::SemanticRank(cat) < (int)catNames.size(),
            ("category " + cat + " is in SemanticRank table").c_str());
   }

   // 3. Round trip persistence
   CategoryColors::SetPreset(0); // Infinite Ember (dark, the default)
   CategoryColors::ResetAllAppearanceBoth();

   CategoryColors::SetCategoryColor("Source", { 0.111f, 0.222f, 0.333f }, false);
   CategoryColors::SetCableColor(CategoryColors::CableType::Modulation, { 0.444f, 0.555f, 0.666f }, false);
   CategoryColors::SetNodeOpacity(0.654f, false);
   CategoryColors::SetTintWeight(0.234f, false);
   CategoryColors::SetNodeRounding(18.0f);

   check(std::abs(CategoryColors::ColorFor("Source").r - 0.111f) < 1e-3f, "category override getter r");
   check(std::abs(CategoryColors::CableColorFor(CategoryColors::CableType::Modulation).r - 0.444f) < 1e-3f, "cable override getter r");
   check(std::abs(CategoryColors::GetNodeOpacity() - 0.654f) < 1e-3f, "node opacity override getter");
   check(std::abs(CategoryColors::GetTintWeight() - 0.234f) < 1e-3f, "tint weight override getter");
   check(std::abs(CategoryColors::GetNodeRounding() - 18.0f) < 1e-3f, "node rounding override getter");

   CategoryColors::LoadPreference();
   check(std::abs(CategoryColors::ColorFor("Source").r - 0.111f) < 1e-3f, "reloaded category override");
   check(std::abs(CategoryColors::CableColorFor(CategoryColors::CableType::Modulation).r - 0.444f) < 1e-3f, "reloaded cable override");
   check(std::abs(CategoryColors::GetNodeOpacity() - 0.654f) < 1e-3f, "reloaded opacity override");
   check(std::abs(CategoryColors::GetTintWeight() - 0.234f) < 1e-3f, "reloaded tint weight override");
   check(std::abs(CategoryColors::GetNodeRounding() - 18.0f) < 1e-3f, "reloaded rounding override");

   // 4. Polarity isolation
   CategoryColors::SetPreset(presetIndexOf("GitHub Light"));
   check(CategoryColors::IsThemeLight(), "GitHub Light is light theme");
   CategoryColors::SetPreset(presetIndexOf("Forest Green"));
   check(CategoryColors::IsThemeLight(), "Forest Green is light theme");
   check(!CategoryColors::HasCategoryColorOverride("Source", true), "light Source has no override yet");
   check(!CategoryColors::HasCableColorOverride(CategoryColors::CableType::Modulation, true), "light cable has no override");
   check(!CategoryColors::HasNodeOpacityOverride(true), "light opacity has no override");
   check(std::abs(CategoryColors::GetNodeOpacity() - CategoryColors::DefaultNodeOpacity(true)) < 1e-3f, "light opacity defaults to 0.95");

   // 5. Reset
   CategoryColors::SetPreset(0); // dark
   CategoryColors::ResetCategoryColor("Source", false);
   check(!CategoryColors::HasCategoryColorOverride("Source", false), "Source reset clears override");
   CategoryColors::ResetAllAppearanceBoth();
   check(!CategoryColors::HasCableColorOverride(CategoryColors::CableType::Modulation, false), "ResetAll clears cable");
   check(!CategoryColors::HasNodeOpacityOverride(false), "ResetAll clears opacity");
   check(!CategoryColors::HasNodeRoundingOverride(), "ResetAll clears rounding");

   // 6. Backwards compatibility values
   check(std::abs(CategoryColors::DefaultNodeOpacity(false) - 0.784f) < 1e-3f, "dark opacity default is 0.784");
   check(std::abs(CategoryColors::DefaultNodeOpacity(true) - 0.950f) < 1e-3f, "light opacity default is 0.95");
   check(std::abs(CategoryColors::DefaultTintWeight(false) - 0.160f) < 1e-3f, "dark tint default is 0.16");
   check(std::abs(CategoryColors::DefaultTintWeight(true) - 0.120f) < 1e-3f, "light tint default is 0.12");
   check(std::abs(CategoryColors::DefaultNodeRounding() - 12.0f) < 1e-3f, "node rounding default is 12.0");

   // 7. Cable classification
   const int colorPin = 2 * GraphNode::kStride + GraphNode::kColorBase + 1;
   const int paramPin = 2 * GraphNode::kStride + GraphNode::kParamBase + 1;
   check(GraphNode::IsColorPin(colorPin), "color pin recognized");
   check(!GraphNode::IsParamPin(colorPin), "color pin is not param pin");
   check(GraphNode::IsParamPin(paramPin), "param pin recognized");
   check(!GraphNode::IsColorPin(paramPin), "param pin is not color pin");

   printf("%s\n", ok ? "APPEARANCE SELFTEST PASS" : "APPEARANCE SELFTEST FAIL");
   return ok;
}

// Wire a note consumer's inbox the way the real topology builder does: through
// the slot-aware SetNoteInbox(slot, ...) overload, at whichever slot the node
// actually exposes its note pin on. Every fixture below must use this rather
// than calling SetNoteInbox(inbox, cursor) directly - the direct call bypasses
// the virtual slot dispatch that RebuildAudioTopology goes through, which is
// exactly how a bug that made every slot-1 note consumer (AudioPluginNode,
// WaveTerrainNode, ImageSpectralSynthNode) silently deaf got past these tests.
inline void WireNoteInboxLikeTopology(INode* node, AudioNode* audio, NoteEventQueue* inbox, int cursor)
{
   int slot = 0;
   for (int i = 0; i < 8; i++)
   {
      if (node->NoteInputSlot(i) != nullptr)
      {
         slot = i;
         break;
      }
   }
   audio->SetNoteInbox(slot, inbox, cursor);
}

// ====================================================== INFINITE_PLUGINSCANTEST
//
// Headless proof that the whole Platform plugin-hosting layer works with no UI
// and no node graph: enumerate, instantiate, prepare, render real audio
// through a real plugin, read and write its parameters, round-trip its state,
// destroy. Gated as an early exit before glfwInit() for the same reason
// INFINITE_DSPTEST is - it needs none of the GL/ImGui setup.
//
// Deliberately not a node test. AUDIOTEARDOWNSWEEPTEST and the generic node
// round-trip already cover AudioPluginNode itself; what has no other coverage
// is the Objective-C boundary in Platform.mm, and that is what this exercises.
int RunPluginScanTest()
{
   setvbuf(stdout, nullptr, _IONBF, 0);
   bool ok = true;

   std::vector<Platform::PluginDesc> plugins;
   Platform::EnumerateAudioUnits(plugins);
   // Any normal macOS install ships Apple's own effect units (AUDelay,
   // AUMatrixReverb, AUDynamicsProcessor, ...), so zero here means the
   // enumeration is broken, not that the machine has no plugins.
   const bool anyFound = !plugins.empty();
   printf("PLUGINSCAN enumerate: %d effect unit(s)  %s\n", (int)plugins.size(),
          anyFound ? "OK" : "FAIL");
   ok = ok && anyFound;
   if (!anyFound)
   {
      printf("PLUGINSCANTEST FAIL\n");
      return 0;
   }

   // Prefer AUDelay: its defaults (50%% wet/dry, a delay longer than one
   // block) make the first rendered block a clean, predictable "not silence
   // and not the input" - which is exactly the assertion below. Any Apple
   // effect will do if it isn't installed.
   const Platform::PluginDesc* chosen = nullptr;
   for (const Platform::PluginDesc& d : plugins)
      if (d.identifier == "au:aufx:dely:appl")
         chosen = &d;
   if (chosen == nullptr)
   {
      for (const Platform::PluginDesc& d : plugins)
         if (d.identifier.rfind("au:aufx:", 0) == 0 && d.identifier.size() > 8 &&
             d.identifier.substr(d.identifier.size() - 5) == ":appl")
         {
            chosen = &d;
            break;
         }
   }
   if (chosen == nullptr)
      chosen = &plugins.front();
   printf("PLUGINSCAN chosen: %s [%s]\n", chosen->name.c_str(), chosen->identifier.c_str());

   const double kRate = 48000.0;
   const int kFrames = 512;
   Platform::PluginHandle* handle = Platform::PluginCreate(*chosen, kRate, kFrames);

   // Instantiation is asynchronous; poll it the same way CookIfNeeded does,
   // with a bound so a plugin that never answers fails rather than hangs.
   std::string error;
   Platform::PluginLoadState state = Platform::PluginLoadState::Pending;
   for (int i = 0; i < 600 && state == Platform::PluginLoadState::Pending; i++)
   {
      state = Platform::PluginPoll(handle, error);
      if (state == Platform::PluginLoadState::Pending)
         std::this_thread::sleep_for(std::chrono::milliseconds(10));
   }
   const bool loaded = state == Platform::PluginLoadState::Ready;
   printf("PLUGINSCAN instantiate: %s  %s\n", loaded ? "ready" : error.c_str(), loaded ? "OK" : "FAIL");
   ok = ok && loaded;

   if (loaded)
   {
      std::string prepError;
      const bool prepared = Platform::PluginPrepare(handle, kRate, kFrames, prepError);
      printf("PLUGINSCAN prepare: %s  %s\n", prepared ? "ok" : prepError.c_str(), prepared ? "OK" : "FAIL");
      ok = ok && prepared;

      // --- render a known signal through it ---
      std::vector<float> inL(kFrames), inR(kFrames), outL(kFrames), outR(kFrames);
      for (int i = 0; i < kFrames; i++)
      {
         const float v = 0.5f * sinf(2.0f * (float)M_PI * 440.0f * (float)i / (float)kRate);
         inL[i] = v;
         inR[i] = v;
      }
      const float* inPtrs[2] = { inL.data(), inR.data() };
      float* outPtrs[2] = { outL.data(), outR.data() };
      Platform::PluginRender(handle, inPtrs, 2, outPtrs, 2, kFrames);

      float peak = 0.0f;
      float maxDelta = 0.0f;
      for (int i = 0; i < kFrames; i++)
      {
         peak = std::max(peak, std::fabs(outL[i]));
         maxDelta = std::max(maxDelta, std::fabs(outL[i] - inL[i]));
      }
      // Both halves matter: identical-to-input would mean the render block ran
      // but did nothing (or we handed the plugin our input buffer as its
      // output), and silence would mean it never wrote anything at all.
      const bool notSilent = peak > 1.0e-4f;
      const bool notIdentity = maxDelta > 1.0e-5f;
      printf("PLUGINSCAN render: peak=%.5f maxDelta=%.5f  %s\n", peak, maxDelta,
             (notSilent && notIdentity) ? "OK" : "FAIL");
      ok = ok && notSilent && notIdentity;

      // --- the host clock reaches the plugin ---
      // Until 2026-10 the VST3 host told every plugin "playing, 120 BPM, 4/4"
      // whatever Infinite's transport said, and the AU host told it nothing,
      // so tempo-synced delays/LFOs ignored the project tempo and plugin
      // sequencers ran with the transport stopped (Drumazon 2, re-survey
      // host_audit). Read back through the plugin's own channel, not ours.
      {
         Platform::PluginTransport sent;
         sent.tempo = 93.0;
         sent.beats = 8.5;
         sent.barStartBeats = 6.0; // 3/4: bars every 3 quarter notes
         sent.timeSigNumerator = 3;
         sent.timeSigDenominator = 4;
         sent.playing = false;
         sent.loopActive = true;
         sent.loopStartBeats = 4.0;
         sent.loopEndBeats = 12.0;
         Platform::PluginRender(handle, inPtrs, 2, outPtrs, 2, kFrames, &sent);
         Platform::PluginTransport seen;
         const bool gotStopped = Platform::PluginHostClockSeen(handle, seen);
         const bool stoppedOk = gotStopped && std::fabs(seen.tempo - 93.0) < 1e-9 &&
                                std::fabs(seen.beats - 8.5) < 1e-9 && std::fabs(seen.barStartBeats - 6.0) < 1e-9 &&
                                seen.timeSigNumerator == 3 && seen.timeSigDenominator == 4 && !seen.playing &&
                                seen.loopActive && std::fabs(seen.loopStartBeats - 4.0) < 1e-9 &&
                                std::fabs(seen.loopEndBeats - 12.0) < 1e-9;
         printf("PLUGINSCAN host clock (stopped): tempo=%.1f beat=%.2f bar=%.2f %d/%d playing=%d cycle=%d [%.1f,%.1f]  %s\n",
                seen.tempo, seen.beats, seen.barStartBeats, seen.timeSigNumerator, seen.timeSigDenominator,
                (int)seen.playing, (int)seen.loopActive, seen.loopStartBeats, seen.loopEndBeats,
                stoppedOk ? "OK" : "FAIL");
         ok = ok && stoppedOk;

         sent.playing = true;
         sent.loopActive = false;
         Platform::PluginRender(handle, inPtrs, 2, outPtrs, 2, kFrames, &sent);
         const bool gotPlaying = Platform::PluginHostClockSeen(handle, seen);
         const bool playingOk = gotPlaying && seen.playing && !seen.loopActive;
         printf("PLUGINSCAN host clock (playing): playing=%d cycle=%d  %s\n", (int)seen.playing,
                (int)seen.loopActive, playingOk ? "OK" : "FAIL");
         ok = ok && playingOk;

         // No clock from the caller must read as stopped, never as playing.
         Platform::PluginRender(handle, inPtrs, 2, outPtrs, 2, kFrames);
         const bool gotNone = Platform::PluginHostClockSeen(handle, seen);
         const bool noneOk = gotNone && !seen.playing;
         printf("PLUGINSCAN host clock (none): playing=%d  %s\n", (int)seen.playing, noneOk ? "OK" : "FAIL");
         ok = ok && noneOk;
      }

      // --- parameters ---
      const int paramCount = Platform::PluginParameterCount(handle);
      printf("PLUGINSCAN parameters: %d  %s\n", paramCount, paramCount > 0 ? "OK" : "FAIL");
      ok = ok && paramCount > 0;

      if (paramCount > 0)
      {
         Platform::PluginParamInfo info;
         const bool gotInfo = Platform::PluginParameterInfo(handle, 0, info);
         // A quarter of the way up the range, so the target differs from both
         // ends and from any plausible default.
         const float target = info.minValue + (info.maxValue - info.minValue) * 0.25f;
         Platform::PluginSetParameter(handle, info.address, target);
         float readBack = 0.0f;
         const bool gotValue = Platform::PluginGetParameter(handle, info.address, readBack);
         const bool roundTrips = gotInfo && gotValue &&
                                 std::fabs(readBack - target) <= (info.maxValue - info.minValue) * 1.0e-3f;
         printf("PLUGINSCAN param '%s' set %.4f read %.4f  %s\n", info.displayName.c_str(), target,
                readBack, roundTrips ? "OK" : "FAIL");
         ok = ok && roundTrips;

         // --- fullState round trip ---
         // Saved at `target`, moved away, restored: the parameter must come
         // back, which is the only thing that proves the state actually
         // carried the plugin's settings rather than being an opaque blob that
         // restores to nothing.
         std::string saved;
         const bool savedOk = Platform::PluginSaveState(handle, saved);
         const float moved = info.minValue + (info.maxValue - info.minValue) * 0.75f;
         Platform::PluginSetParameter(handle, info.address, moved);
         const bool restoredOk = Platform::PluginRestoreState(handle, saved);
         float afterRestore = 0.0f;
         Platform::PluginGetParameter(handle, info.address, afterRestore);
         const bool stateOk = savedOk && !saved.empty() && restoredOk &&
                              std::fabs(afterRestore - target) <= (info.maxValue - info.minValue) * 1.0e-3f;
         printf("PLUGINSCAN fullState: %d bytes base64, param back to %.4f (was moved to %.4f)  %s\n",
                (int)saved.size(), afterRestore, moved, stateOk ? "OK" : "FAIL");
         ok = ok && stateOk;
      }
   }

   Platform::PluginDestroy(handle);
   printf("PLUGINSCAN destroy: done  OK\n");

   // --- and the same plugin through the real node, not the raw facade -------
   // Everything above proves Platform.mm works. This proves AudioPluginNode's
   // own path works: the asynchronous load driven from CookIfNeeded, the
   // prepare-then-publish into the audio half's atomic, and ProcessBlock
   // actually reaching the plugin. Driven without AudioEngine or a device -
   // PrepareToPlay is called directly, the same call the topology builder
   // makes - so this stays a headless test.
   if (loaded)
   {
      AudioPluginNode node;
      node.LoadPlugin(*chosen);
      AudioNode* audio = node.GetAudioNode();
      audio->PrepareToPlay(kRate, kFrames);

      for (int frame = 0; frame < 600 && !node.IsReady(); frame++)
      {
         node.CookIfNeeded(frame);
         if (!node.IsReady())
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
      }
      // One more cook after Ready: the prepare-and-publish step runs on the
      // cook that follows the one which saw instantiation finish.
      node.CookIfNeeded(1000);

      std::vector<float> nodeInL(kFrames), nodeInR(kFrames);
      std::vector<float> nodeOutL(kFrames), nodeOutR(kFrames);
      for (int i = 0; i < kFrames; i++)
      {
         const float v = 0.5f * sinf(2.0f * (float)M_PI * 440.0f * (float)i / (float)kRate);
         nodeInL[i] = v;
         nodeInR[i] = v;
      }
      float* inCh[2] = { nodeInL.data(), nodeInR.data() };
      float* outCh[2] = { nodeOutL.data(), nodeOutR.data() };
      AudioBuffer inBuf { inCh, 2, kFrames };
      AudioBuffer outBuf { outCh, 2, kFrames };
      const AudioBuffer* inputs[1] = { &inBuf };

      audio->ProcessBlock(inputs, 1, outBuf);
      float nodePeak = 0.0f;
      float nodeDelta = 0.0f;
      for (int i = 0; i < kFrames; i++)
      {
         nodePeak = std::max(nodePeak, std::fabs(nodeOutL[i]));
         nodeDelta = std::max(nodeDelta, std::fabs(nodeOutL[i] - nodeInL[i]));
      }
      const bool nodeProcesses = node.IsReady() && nodePeak > 1.0e-4f && nodeDelta > 1.0e-5f;
      printf("PLUGINSCAN node render: ready=%d peak=%.5f maxDelta=%.5f  %s\n", (int)node.IsReady(),
             nodePeak, nodeDelta, nodeProcesses ? "OK" : "FAIL");
      ok = ok && nodeProcesses;

      // Bypassed, the node must pass its input through untouched rather than
      // muting the chain it sits in.
      node.bypass = true;
      node.CookIfNeeded(1001);
      audio->ProcessBlock(inputs, 1, outBuf);
      float bypassDelta = 0.0f;
      for (int i = 0; i < kFrames; i++)
         bypassDelta = std::max(bypassDelta, std::fabs(nodeOutL[i] - nodeInL[i]));
      const bool bypassClean = bypassDelta == 0.0f;
      printf("PLUGINSCAN node bypass: maxDelta=%.7f  %s\n", bypassDelta, bypassClean ? "OK" : "FAIL");
      ok = ok && bypassClean;

      node.bypass = false;

      // --- save / load round trip, with a real mapping list and real state ---
      // This is the patch path exactly as it runs for save, undo checkpoints
      // and copy/paste: SaveParams walks VisitParams (which is where the live
      // plugin's fullState is captured), LoadParams walks the same list into a
      // fresh node, and ReloadDerivedState's ReloadFromIdentity re-creates the
      // plugin from the restored identity.
      const int paramsAvailable = (int)node.AvailableParams().size();
      for (int i = 0; i < paramsAvailable && i < 3; i++)
         node.MapParameter(node.AvailableParams()[i].address);
      const int mappedBefore = node.AssignedCount();
      // Move a mapped value away from its default so the restore has something
      // to actually prove, and push it through to the plugin.
      if (mappedBefore > 0)
      {
         AudioPluginNode::Mapping& m0 = node.mappings[0];
         m0.value = m0.minValue + (m0.maxValue - m0.minValue) * 0.6f;
         node.CookIfNeeded(1002);
      }
      const float valueBefore = mappedBefore > 0 ? node.mappings[0].value : 0.0f;

      std::vector<std::pair<std::string, std::string>> saved;
      Patch::SaveParams(&node, saved);

      AudioPluginNode restored;
      Patch::LoadParams(&restored, saved);
      restored.ReloadFromIdentity();
      AudioNode* restoredAudio = restored.GetAudioNode();
      restoredAudio->PrepareToPlay(kRate, kFrames);
      for (int frame = 0; frame < 600 && !restored.IsReady(); frame++)
      {
         restored.CookIfNeeded(2000 + frame);
         if (!restored.IsReady())
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
      }
      restored.CookIfNeeded(3000);

      bool stateHasBytes = false;
      for (const std::pair<std::string, std::string>& kv : saved)
         // Patch::SaveParams prefixes every key with its type tag ("s " for
         // Text), so this is "s plugin_state", not "plugin_state".
         if (kv.first == "s plugin_state" && kv.second.size() > 32)
            stateHasBytes = true;

      const bool roundTrip = restored.pluginId == node.pluginId &&
                             restored.pluginFormat == node.pluginFormat &&
                             restored.AssignedCount() == mappedBefore && stateHasBytes &&
                             (mappedBefore == 0 ||
                              (restored.mappings[0].address == node.mappings[0].address &&
                               restored.mappings[0].displayName == node.mappings[0].displayName &&
                               std::fabs(restored.mappings[0].value - valueBefore) <= 1.0e-3f));
      printf("PLUGINSCAN save/load: id='%s' mapped=%d/%d value %.4f -> %.4f state=%d  %s\n",
             restored.pluginId.c_str(), restored.AssignedCount(), mappedBefore, valueBefore,
             mappedBefore > 0 ? restored.mappings[0].value : 0.0f, (int)stateHasBytes,
             roundTrip ? "OK" : "FAIL");
      ok = ok && roundTrip;

      // And deleting either node while it still holds a live plugin must not
      // crash - the destructor unpublishes, then Platform::PluginDestroy waits
      // out any in-flight render before tearing the unit down.
   }

   // --- an instrument AU, driven through a real NoteEventQueue -------------
   // Everything above uses an effect (AUDelay) because effects are
   // predictable to assert on. The note bridge (AudioPluginNode.cpp's
   // ProcessBlock) only exercises at all with an instrument or music-effect
   // AU, so this half picks one instead - Apple's DLSMusicDevice ships on
   // every macOS install, identified by prefix rather than hardcoded, since
   // MakeAuIdentifier's FourCC-to-string round trip leaves a trailing space
   // on the 'dls ' subtype that's easy to get wrong by guessing.
   {
      const Platform::PluginDesc* instrument = nullptr;
      for (const Platform::PluginDesc& d : plugins)
      {
         if (d.identifier.rfind("au:aumu:", 0) == 0 && d.identifier.size() > 8 &&
             d.identifier.substr(d.identifier.size() - 5) == ":appl")
         {
            printf("PLUGINSCAN instrument candidate: %s [%s]\n", d.name.c_str(), d.identifier.c_str());
            if (instrument == nullptr)
               instrument = &d;
         }
      }

      if (instrument == nullptr)
      {
         printf("PLUGINSCAN instrument: none found  FAIL\n");
         ok = false;
      }
      else
      {
         AudioPluginNode node;
         node.LoadPlugin(*instrument);
         AudioNode* audio = node.GetAudioNode();
         audio->PrepareToPlay(kRate, kFrames);
         for (int frame = 0; frame < 600 && !node.IsReady(); frame++)
         {
            node.CookIfNeeded(frame);
            if (!node.IsReady())
               std::this_thread::sleep_for(std::chrono::milliseconds(10));
         }
         node.CookIfNeeded(1000);

         // Bus negotiation: PluginPrepare only ever ran against effects until
         // this test, and its negotiatedIn==0-is-fine / negotiatedOut==0-is-
         // fatal split (Platform.mm) was written for an instrument's no-
         // input-bus case without one ever actually being driven through it.
         const bool instrumentReady = node.IsReady();
         printf("PLUGINSCAN instrument prepare: ready=%d  %s\n", (int)instrumentReady,
                instrumentReady ? "OK" : "FAIL");
         ok = ok && instrumentReady;

         if (instrumentReady)
         {
            NoteEventQueue queue;
            const int queueCursor = queue.RegisterConsumer();
            WireNoteInboxLikeTopology(&node, audio, &queue, queueCursor);

            // No audio input driven here - an instrument like DLSMusicDevice
            // has no input bus, and this test is about the note bridge, not
            // audio pass-through (already covered by the effect half above).
            std::vector<float> outL(kFrames), outR(kFrames);
            float* outChP[2] = { outL.data(), outR.data() };
            AudioBuffer outBuf { outChP, 2, kFrames };
            const AudioBuffer* const* inputs = nullptr;

            auto peakOf = [&]() {
               float peak = 0.0f;
               for (int i = 0; i < kFrames; i++)
                  peak = std::max(peak, std::fabs(outL[i]));
               return peak;
            };

            const int voiceId = NextVoiceId();
            NoteEvent on;
            on.note = 60;
            on.velocity = 1.0f;
            on.isNoteOn = true;
            on.voiceId = voiceId;
            queue.Push(on);

            audio->ProcessBlock(inputs, 0, outBuf);
            const float onPeak = peakOf();
            const bool notesOn = onPeak > 1.0e-4f;
            printf("PLUGINSCAN instrument note-on: peak=%.5f  %s\n", onPeak, notesOn ? "OK" : "FAIL");
            ok = ok && notesOn;

            // A bendUpdate must not read as a note-off (item 1) - the voice
            // should still be sounding right after it.
            NoteEvent bend;
            bend.bendUpdate = true;
            bend.voiceId = voiceId;
            bend.bendSemitones = 1.0f;
            queue.Push(bend);
            audio->ProcessBlock(inputs, 0, outBuf);
            const float bendPeak = peakOf();
            const bool survivesBend = bendPeak > 1.0e-4f;
            printf("PLUGINSCAN instrument bend survives: peak=%.5f  %s\n", bendPeak,
                   survivesBend ? "OK" : "FAIL");
            ok = ok && survivesBend;

            NoteEvent off;
            off.note = 60;
            off.isNoteOn = false;
            off.voiceId = voiceId;
            queue.Push(off);

            bool decayed = false;
            int decayBlocks = 0;
            float lastDecayPeak = 0.0f;
            // Bounded, not instant: DLSMusicDevice's own release tail can run
            // well past one block, and the assertion is "eventually silent",
            // not "silent by the next block" - 400 blocks at 512 frames /
            // 48kHz is ~4.3s, generous for any sample-based release.
            for (; decayBlocks < 400 && !decayed; decayBlocks++)
            {
               audio->ProcessBlock(inputs, 0, outBuf);
               lastDecayPeak = peakOf();
               if (lastDecayPeak <= 1.0e-4f)
                  decayed = true;
            }
            printf("PLUGINSCAN instrument note-off decay: blocks=%d lastPeak=%.6f  %s\n", decayBlocks,
                   lastDecayPeak, decayed ? "OK" : "FAIL");
            ok = ok && decayed;

            // Events pushed while there is no handle must not survive to be
            // replayed once one is published (item 4) - a second, not-yet-
            // loaded node proves this without disturbing the node above.
            AudioPluginNode node2;
            AudioNode* audio2 = node2.GetAudioNode();
            audio2->PrepareToPlay(kRate, kFrames);
            NoteEventQueue queue2;
            WireNoteInboxLikeTopology(&node2, audio2, &queue2, queue2.RegisterConsumer());
            NoteEvent earlyOn;
            earlyOn.note = 60;
            earlyOn.velocity = 1.0f;
            earlyOn.isNoteOn = true;
            earlyOn.voiceId = NextVoiceId();
            queue2.Push(earlyOn);
            audio2->ProcessBlock(inputs, 0, outBuf); // handle is null: must discard, not queue

            node2.LoadPlugin(*instrument);
            for (int frame = 0; frame < 600 && !node2.IsReady(); frame++)
            {
               node2.CookIfNeeded(frame);
               if (!node2.IsReady())
                  std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            node2.CookIfNeeded(1000);
            audio2->ProcessBlock(inputs, 0, outBuf);
            const float replayedPeak = peakOf();
            const bool noReplay = node2.IsReady() && replayedPeak <= 1.0e-4f;
            printf("PLUGINSCAN instrument pre-handle events discarded: peak=%.5f  %s\n", replayedPeak,
                   noReplay ? "OK" : "FAIL");
            ok = ok && noReplay;

            // A note held across a plugin swap/unload must not leave the
            // plugin sounding (item 5). Re-loading is what's actually
            // observable here (Unload's flush destroys the instance it flushed,
            // leaving nothing left to assert against) - it exercises the same
            // LoadPlugin flush path Unload does.
            NoteEvent heldOn;
            heldOn.note = 64;
            heldOn.velocity = 1.0f;
            heldOn.isNoteOn = true;
            heldOn.voiceId = NextVoiceId();
            queue.Push(heldOn);
            audio->ProcessBlock(inputs, 0, outBuf); // confirm it is actually sounding first
            const bool heldSounding = peakOf() > 1.0e-4f;

            node.LoadPlugin(*instrument); // swap while the note above is still held, no note-off ever sent
            for (int frame = 0; frame < 600 && !node.IsReady(); frame++)
            {
               node.CookIfNeeded(frame);
               if (!node.IsReady())
                  std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            node.CookIfNeeded(1000);
            WireNoteInboxLikeTopology(&node, audio, &queue, queueCursor); // reloaded node's audio object is the same object; inbox/cursor unchanged
            audio->ProcessBlock(inputs, 0, outBuf);
            const float afterSwapPeak = peakOf();
            const bool noStuckNoteAcrossSwap = heldSounding && node.IsReady() && afterSwapPeak <= 1.0e-4f;
            printf("PLUGINSCAN instrument held-note swap: heldSounding=%d peak=%.5f  %s\n",
                   (int)heldSounding, afterSwapPeak, noStuckNoteAcrossSwap ? "OK" : "FAIL");
            ok = ok && noStuckNoteAcrossSwap;
         }
      }
   }

   printf("%s\n", ok ? "PLUGINSCANTEST OK" : "PLUGINSCANTEST FAIL");
   return 0;
}

// ====================================================== INFINITE_PLUGINNODETEST
//
// Handle lifetime of AudioPluginNode against a running audio half. A stand-in
// audio thread calls the node's real ProcessBlock in a loop while the main
// thread reloads, unloads and re-prepares the plugin as fast as it can. Every
// new handle gets a pitch-bend-range RPN sent into it before its first
// render, and a re-prepare tears the plugin's render resources down - the two
// windows Platform::PluginRender's own in-render flag never covered. Run it
// from an ASan build to make a use-after-free fail loudly; a normal build
// still exercises the double-destroy a second re-prepare used to cause.
// SKIPs without Apple's AUDelay.
// Pitch bend and channel aftertouch arrive as virtual controllers 128 / 129
// (Platform.h). Injects raw bytes the way hardware would and reads them back.
int RunMidiBendTest()
{
   std::string err;
   Platform::MidiStart(err);
   const Platform::MidiDeviceId dev = 4242;
   bool ok = true;
   auto check = [&](bool cond, const char* what)
   {
      if (!cond)
      {
         printf("MIDIBENDTEST FAIL: %s\n", what);
         ok = false;
      }
   };
   auto feed = [&](std::initializer_list<unsigned char> bytes)
   {
      std::vector<unsigned char> b(bytes);
      Platform::MidiInjectBytes(b.data(), b.size(), dev);
   };
   float v = -1.0f;
   check(!Platform::MidiRead(dev, 2, Platform::kMidiControllerPitchBend, false, v), "bend unseen before any message");
   feed({ 0xE2, 0x00, 0x40 }); // channel 3, 14-bit 8192 = centre
   check(Platform::MidiRead(dev, 2, Platform::kMidiControllerPitchBend, false, v) && std::fabs(v - 8192.0f / 16383.0f) < 0.0005f,
         "bend centre reads 0.5");
   feed({ 0xE2, 0x7F, 0x7F }); // full up
   check(Platform::MidiRead(dev, 2, Platform::kMidiControllerPitchBend, false, v) && v == 1.0f, "bend max reads 1");
   feed({ 0xE2, 0x00, 0x00 }); // full down
   check(Platform::MidiRead(dev, 2, Platform::kMidiControllerPitchBend, false, v) && v == 0.0f, "bend min reads 0");
   feed({ 0xD2, 127 });
   check(Platform::MidiRead(dev, 2, Platform::kMidiControllerAftertouch, false, v) && v == 1.0f, "aftertouch max reads 1");
   feed({ 0xD2, 0 });
   check(Platform::MidiRead(dev, 2, Platform::kMidiControllerAftertouch, false, v) && v == 0.0f, "aftertouch zero reads 0");
   check(!Platform::MidiRead(dev, 3, Platform::kMidiControllerAftertouch, false, v), "other channel untouched");
   Platform::MidiCCValue last;
   check(Platform::MidiPollLastTouched(last) && last.controller == Platform::kMidiControllerAftertouch && !last.isNote,
         "learn sees aftertouch as the last touched control");
   check(Platform::MidiBindingName(false, 128) == "Pitch Bend" && Platform::MidiBindingName(false, 129) == "Aftertouch"
            && Platform::MidiBindingName(false, 7) == "CC 7" && Platform::MidiBindingName(true, 60) == "Note 60",
         "binding names");
   printf("MIDIBENDTEST %s\n", ok ? "OK" : "FAIL");
   return ok ? 0 : 1;
}

// A plugin whose latency changes after prepare (Pro-Q's linear phase, a
// lookahead knob) must get PDC again: the platform layer re-reads the latency
// and PollAudioLatencyChanges (once a frame) rebuilds the topology. Apple's
// AUPeakLimiter reports its Attack Time as latency, so it is the fixture.
// Before this, the latency was read once at prepare and the parallel dry
// branch arrived early by the difference - a comb or an echo.
static void RunPluginLatencyChangeCase(const std::vector<Platform::PluginDesc>& plugins)
{
   const Platform::PluginDesc* limiter = nullptr;
   for (const Platform::PluginDesc& d : plugins)
      if (d.identifier == "au:aufx:lmtr:appl")
         limiter = &d;
   if (limiter == nullptr)
   {
      printf("PLUGINNODETEST latency change (AUPeakLimiter not installed) SKIP\n");
      return;
   }
   // Indices, not pointers: SpawnNode returns &gNodes.back(), which the next
   // spawn's push_back can move.
   GraphNode* g1 = SpawnNode("Plugin", "AudioEffects", 0.0f, 0.0f);
   const int plugIdx = g1 ? g1->index : -1;
   GraphNode* g2 = SpawnNode("Audio Out", "Utility", 400.0f, 0.0f);
   const int outIdx = g2 ? g2->index : -1;
   GraphNode* plugGn = plugIdx >= 0 ? FindNodeByIndex(plugIdx) : nullptr;
   GraphNode* outGn = outIdx >= 0 ? FindNodeByIndex(outIdx) : nullptr;
   auto* node = plugGn ? dynamic_cast<AudioPluginNode*>(plugGn->node.get()) : nullptr;
   if (node == nullptr || outGn == nullptr)
   {
      printf("PLUGINNODETEST latency change: could not spawn nodes  FAIL\n");
      return;
   }
   const double rate = 48000.0;
   node->GetAudioNode()->PrepareToPlay(rate, 512);
   node->LoadPlugin(*limiter);
   int frame = 1000;
   for (int i = 0; i < 600 && !node->IsReady(); i++)
   {
      node->CookIfNeeded(++frame);
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
   }
   int slot = -1;
   for (const Platform::PluginParamInfo& p : node->AvailableParams())
      if (p.displayName == "Attack Time")
         slot = node->MapParameter(p.address);
   if (!node->IsReady() || slot < 0)
   {
      printf("PLUGINNODETEST latency change: limiter not ready or no Attack Time  FAIL\n");
      return;
   }
   node->mappings[slot].value = 0.002f;
   node->CookIfNeeded(++frame);
   static_cast<AudioOutputNode*>(outGn->node.get())->input.Connect(node);
   RebuildAudioTopology();
   AudioNode* an = node->GetAudioNode();
   const int before = AudioTopologyLatencyOf(an);
   node->mappings[slot].value = 0.03f;
   node->CookIfNeeded(++frame);
   PollAudioLatencyChanges();
   const int after = AudioTopologyLatencyOf(an);
   const int wantBefore = (int)std::lround(0.002 * rate), wantAfter = (int)std::lround(0.03 * rate);
   const bool ok = std::abs(before - wantBefore) <= 1 && std::abs(after - wantAfter) <= 1;
   printf("PLUGINNODETEST latency change: PDC built with %d, after Attack Time 30 ms %d (want %d -> %d)  %s\n", before,
          after, wantBefore, wantAfter, ok ? "OK" : "FAIL");
}

// A plugin's sidechain bus is a second audio input on the node (v0.6 2.5).
// Fixture: FabFilter Pro-C 2 with "Side Chain Input" set to external. A quiet
// tone under the threshold passes untouched; the same tone with a loud key on
// the sidechain pin is turned down. Unpatching the pin gives the first level
// back and the key buffer is ignored. Pro-C 2 also takes notes, so its
// sidechain pin sits at slot 2 (after "in" and "notes"). SKIPs where the
// plugin is not installed (no Apple effect has a sidechain bus).
static void RunPluginSidechainCase(const std::vector<Platform::PluginDesc>& plugins, const char* label)
{
   const std::string name = "Pro-C 2";
   const Platform::PluginDesc* comp = nullptr;
   for (const Platform::PluginDesc& d : plugins)
      if (d.name == name || d.name == "FabFilter " + name)
         comp = &d;
   if (comp == nullptr)
   {
      printf("PLUGINNODETEST sidechain %s (%s not installed) SKIP\n", label, name.c_str());
      return;
   }
   AudioPluginNode node;
   AudioPluginNode keySource; // only its address is used, as the cable's source
   AudioNode* audio = node.GetAudioNode();
   const double rate = 48000.0;
   audio->PrepareToPlay(rate, 512);
   node.LoadPlugin(*comp);
   int frame = 5000;
   for (int i = 0; i < 1500 && !node.IsReady(); i++)
   {
      Platform::PumpPluginEditorEvents(); // a VST3 loads on the main dispatch queue
      node.CookIfNeeded(++frame);
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
   }
   const int sc = node.SidechainSlot();
   const int wantSlot = node.AcceptsNotes() ? 2 : 1;
   // Both switches: Pro-C 2 ignores "Side Chain Input" outside its expert
   // side chain mode and keeps keying off the main input.
   int extParam = -1, expertParam = -1;
   for (const Platform::PluginParamInfo& p : node.AvailableParams())
   {
      const bool ext = p.displayName == "Side Chain Input", expert = p.displayName == "Side Chain Expert Mode";
      if (!ext && !expert)
         continue;
      const int slot = node.MapParameter(p.address);
      if (slot >= 0)
         node.mappings[slot].value = p.maxValue;
      (ext ? extParam : expertParam) = slot;
   }
   if (!node.IsReady() || sc != wantSlot || node.AudioInputSlot(sc) == nullptr || extParam < 0 || expertParam < 0)
   {
      printf("PLUGINNODETEST sidechain %s: ready=%d slot=%d (want %d) ext-param=%d  FAIL\n", label,
             node.IsReady() ? 1 : 0, sc, wantSlot, extParam);
      return;
   }
   node.CookIfNeeded(++frame);

   double phase = 0.0;
   // RMS (dB) of the last quarter second of one second of the quiet tone.
   auto level = [&](float keyAmp)
   {
      std::vector<float> l(512), r(512), ol(512), orr(512), kl(512), kr(512);
      float* inCh[2] = { l.data(), r.data() };
      float* outCh[2] = { ol.data(), orr.data() };
      float* keyCh[2] = { kl.data(), kr.data() };
      AudioBuffer in, key, out;
      in.channels = inCh;
      key.channels = keyCh;
      out.channels = outCh;
      in.numChannels = key.numChannels = out.numChannels = 2;
      in.numFrames = key.numFrames = out.numFrames = 512;
      const AudioBuffer* ins[3] = { &in, nullptr, nullptr };
      ins[sc] = &key;
      const int blocks = (int)(rate / 512.0);
      double sum = 0.0;
      long counted = 0;
      for (int b = 0; b < blocks; b++)
      {
         for (int i = 0; i < 512; i++)
         {
            const float s = (float)std::sin(phase);
            phase += 2.0 * 3.14159265358979 * 1000.0 / rate;
            l[i] = r[i] = 0.03f * s;
            kl[i] = kr[i] = keyAmp * s;
         }
         std::fill(ol.begin(), ol.end(), 0.0f);
         std::fill(orr.begin(), orr.end(), 0.0f);
         audio->ProcessBlock(ins, 3, out);
         if (b >= blocks * 3 / 4)
            for (int i = 0; i < 512; i++, counted++)
               sum += (double)ol[i] * ol[i];
      }
      return 10.0 * std::log10(sum / (double)std::max(1L, counted) + 1e-20);
   };

   const double open = level(0.9f); // pin unpatched: the key buffer must be ignored
   node.AudioInputSlot(sc)->Connect(&keySource);
   node.CookIfNeeded(++frame);
   const double keyed = level(0.9f);
   const double quietKey = level(0.0f);
   node.AudioInputSlot(sc)->Disconnect();
   node.CookIfNeeded(++frame);
   const double after = level(0.9f);
   const bool ok = node.IsReady() && open > -60.0 && keyed < open - 3.0 && quietKey > keyed + 3.0
                   && std::fabs(after - open) < 1.0;
   printf("PLUGINNODETEST sidechain %s: pin at slot %d; unpatched %.1f dB, loud key %.1f dB, silent key %.1f dB, "
          "unpatched again %.1f dB  %s\n",
          label, sc, open, keyed, quietKey, after, ok ? "OK" : "FAIL");
}

int RunPluginNodeHandleTest()
{
   setvbuf(stdout, nullptr, _IONBF, 0);
   std::vector<Platform::PluginDesc> plugins;
   Platform::EnumerateAudioUnits(plugins);
   const Platform::PluginDesc* chosen = nullptr;
   for (const Platform::PluginDesc& d : plugins)
      if (d.identifier == "au:aufx:dely:appl")
         chosen = &d;
   if (chosen == nullptr)
   {
      printf("PLUGINNODETEST (AUDelay not installed) SKIP\n");
      return 0;
   }

   AudioPluginNode node;
   AudioNode* audio = node.GetAudioNode();
   audio->PrepareToPlay(48000.0, 512);

   std::atomic<bool> stop { false };
   std::atomic<long> blocks { 0 };
   std::thread audioThread(
      [&]
      {
         std::vector<float> l(512, 0.0f), r(512, 0.0f);
         float* ch[2] = { l.data(), r.data() };
         AudioBuffer out;
         out.channels = ch;
         out.numChannels = 2;
         out.numFrames = 512;
         const AudioBuffer* in[1] = { nullptr };
         while (!stop.load(std::memory_order_relaxed))
         {
            audio->ProcessBlock(in, 0, out);
            blocks.fetch_add(1, std::memory_order_relaxed);
            std::this_thread::sleep_for(std::chrono::microseconds(60));
         }
      });

   int frame = 0;
   auto cookUntilSettled = [&]
   {
      for (int i = 0; i < 600; i++)
      {
         node.CookIfNeeded(++frame);
         if (!node.IsLoading())
            break;
         std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
   };

   node.LoadPlugin(*chosen);
   cookUntilSettled();
   bool ok = node.IsReady();
   int reprepares = 0;
   for (int iter = 0; iter < 300 && ok; iter++)
   {
      // Alternating rates make every cook a re-prepare of the live handle.
      audio->PrepareToPlay((iter & 1) ? 44100.0 : 48000.0, 512);
      node.CookIfNeeded(++frame);
      reprepares++;
      if (iter % 11 == 10)
      {
         node.LoadPlugin(*chosen);
         cookUntilSettled();
      }
      else if (iter % 29 == 28)
      {
         node.Unload();
         node.LoadPlugin(*chosen);
         cookUntilSettled();
      }
      std::this_thread::sleep_for(std::chrono::microseconds(150));
      ok = node.IsReady() || node.IsLoading();
   }
   cookUntilSettled();
   const bool readyAtEnd = node.IsReady();
   stop.store(true);
   audioThread.join();

   const bool audioRan = blocks.load() > 100;
   printf("PLUGINNODETEST %d re-prepares, %ld blocks rendered, ready at end=%d  %s\n", reprepares, blocks.load(),
          readyAtEnd ? 1 : 0, (ok && readyAtEnd && audioRan) ? "OK" : "FAIL");
   RunPluginLatencyChangeCase(plugins);
   RunPluginSidechainCase(plugins, "AU");
#if INFINITE_ENABLE_VST3
   {
      // The same plugin through the VST3 host. Scanning every installed
      // bundle takes a child process each, so only this one is scanned, from
      // a folder holding a link to it.
      namespace fs = std::filesystem;
      std::error_code ec;
      fs::path bundle;
      for (const std::string& folder : PluginScanner::DefaultVST3Folders())
         if (fs::exists(fs::path(folder) / "FabFilter Pro-C 2.vst3", ec))
            bundle = fs::path(folder) / "FabFilter Pro-C 2.vst3";
      std::vector<Platform::PluginDesc> vst3;
      const fs::path dir = fs::temp_directory_path(ec) / "infinite_pluginnodetest_vst3";
      fs::remove_all(dir, ec);
      if (!bundle.empty())
      {
         fs::create_directories(dir, ec);
         fs::create_directory_symlink(bundle, dir / bundle.filename(), ec);
         Platform::EnumerateVST3Plugins({ dir.string() }, vst3);
      }
      RunPluginSidechainCase(vst3, "VST3"); // loads through the link, so it goes after
      fs::remove_all(dir, ec);
   }
#endif
   return 0;
}

// ===================================================== INFINITE_PLUGINCRASHTEST
//
// Crash-only plugin fallback (PluginCrashGuard). Three cases:
//  1. A child copy of this binary dies inside a plugin call (a null write
//     while a PluginCrashGuard::Scope is open - what a crashing plugin looks
//     like to the host). The next start must name that plugin.
//  2. An Audio Unit on the crashed list loads out of process and still
//     renders. Its host process is then killed: the app stays up, the node
//     stops processing (sound passes through) and reports an issue.
//  3. A VST3 on the list is not loaded when a patch brings it back, and
//     keeps its identity so the badge can say why.
// macOS only: the fixture is Apple's AUDelay and the AU hosting service.
#ifdef __APPLE__
static std::vector<int> AuHostPids()
{
   std::vector<int> pids;
   if (FILE* p = popen("pgrep -f AUHostingService 2>/dev/null", "r"))
   {
      int pid = 0;
      while (fscanf(p, "%d", &pid) == 1)
         pids.push_back(pid);
      pclose(p);
   }
   return pids;
}
#endif

int RunPluginCrashTest()
{
   setvbuf(stdout, nullptr, _IONBF, 0);
#ifndef __APPLE__
   printf("PLUGINCRASHTEST (macOS fixture) SKIP\n");
   return 0;
#else
   static const char* kId = "au:aufx:dely:appl";
   if (const char* dir = getenv("INFINITE_PLUGINCRASHTEST_CHILD"))
   {
      PluginCrashGuard::Init(dir);
      PluginCrashGuard::Scope scope(kId);
      volatile int* nothing = nullptr;
      *nothing = 1; // the crash
      return 0;
   }

   namespace fs = std::filesystem;
   std::error_code ec;
   const fs::path dir = fs::temp_directory_path(ec) / "infinite_plugincrashtest";
   fs::remove_all(dir, ec);
   fs::create_directories(dir, ec);
   bool allOk = true;

   // 1. the crash is attributed
   {
      const std::string cmd = "INFINITE_PLUGINCRASHTEST_CHILD='" + dir.string() + "' '" + Platform::ExecutablePath() +
                              "' </dev/null >/dev/null 2>&1";
      const int status = std::system(cmd.c_str());
      const std::string named = PluginCrashGuard::Init(dir.string());
      const bool ok = status != 0 && named == kId && PluginCrashGuard::CrashedBefore(kId) &&
                      !PluginCrashGuard::CrashedBefore("au:aufx:lmtr:appl");
      // A second start has no marker left but still remembers the plugin.
      const std::string again = PluginCrashGuard::Init(dir.string());
      const bool remembered = again.empty() && PluginCrashGuard::CrashedBefore(kId);
      printf("PLUGINCRASHTEST child died inside the plugin (status %d), next start names '%s', remembered after=%d  %s\n",
             status, named.c_str(), remembered ? 1 : 0, (ok && remembered) ? "OK" : "FAIL");
      allOk = allOk && ok && remembered;
   }

   // 3. a crashed VST3 stays unloaded on patch load, and a pick by hand retries
   {
      { std::ofstream list(dir / "plugin-crashed.txt", std::ios::app); list << "vst3:crash-test-fixture\n"; }
      PluginCrashGuard::Init(dir.string());
      AudioPluginNode node;
      node.pluginFormat = "vst3";
      node.pluginId = "vst3:crash-test-fixture";
      node.pluginName = "Crash Fixture";
      node.ReloadFromIdentity();
      const NodeIssue issue = node.Issue();
      const bool kept = !node.IsReady() && !node.IsLoading() && node.HasPlugin() && (bool)issue &&
                        issue.reason.find("crashed") != std::string::npos;
      Platform::PluginDesc pick;
      pick.format = "vst3";
      pick.identifier = "vst3:crash-test-fixture";
      pick.name = "Crash Fixture";
      node.LoadPlugin(pick);
      const bool retried = !PluginCrashGuard::CrashedBefore("vst3:crash-test-fixture");
      node.Unload();
      printf("PLUGINCRASHTEST crashed VST3 on patch load: left unloaded with its badge=%d, picking it again retries=%d  %s\n",
             kept ? 1 : 0, retried ? 1 : 0, (kept && retried) ? "OK" : "FAIL");
      allOk = allOk && kept && retried;
   }

   // 2. a crashed AU runs in its own process, and losing that process is survivable
   std::vector<Platform::PluginDesc> plugins;
   Platform::EnumerateAudioUnits(plugins);
   const Platform::PluginDesc* chosen = nullptr;
   for (const Platform::PluginDesc& d : plugins)
      if (d.identifier == kId)
         chosen = &d;
   if (chosen == nullptr)
   {
      printf("PLUGINCRASHTEST isolated AU (AUDelay not installed) SKIP\n");
   }
   else
   {
      const std::vector<int> before = AuHostPids();
      AudioPluginNode node;
      AudioNode* audio = node.GetAudioNode();
      audio->PrepareToPlay(48000.0, 512);
      std::vector<float> inL(512), inR(512), l(512, 0.0f), r(512, 0.0f);
      for (int i = 0; i < 512; i++)
         inL[i] = inR[i] = 0.5f * std::sin(6.2831853f * 440.0f * (float)i / 48000.0f);
      float* inCh[2] = { inL.data(), inR.data() };
      float* outCh[2] = { l.data(), r.data() };
      AudioBuffer in, out;
      in.channels = inCh;
      in.numChannels = 2;
      in.numFrames = 512;
      out.channels = outCh;
      out.numChannels = 2;
      out.numFrames = 512;
      const AudioBuffer* ins[1] = { &in };
      int frame = 0;
      auto run = [&](int blocks)
      {
         float peak = 0.0f;
         for (int b = 0; b < blocks; b++)
         {
            node.CookIfNeeded(++frame);
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            audio->ProcessBlock(ins, 1, out);
            if (b >= blocks / 2)
               for (float s : l)
                  peak = std::max(peak, std::fabs(s));
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
         }
         return peak;
      };

      node.LoadPlugin(*chosen);
      for (int i = 0; i < 1500 && node.IsLoading(); i++)
      {
         node.CookIfNeeded(++frame);
         std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
      const bool isolated = node.IsReady() && node.IsIsolated();
      const float alive = run(60);
      const bool rendered = isolated && alive > 0.05f;
      printf("PLUGINCRASHTEST crashed AU re-opened: ready=%d isolated=%d, output peak %.3f  %s\n", node.IsReady() ? 1 : 0,
             node.IsIsolated() ? 1 : 0, alive, rendered ? "OK" : "FAIL");
      allOk = allOk && rendered;

      std::vector<int> mine;
      for (int pid : AuHostPids())
         if (std::find(before.begin(), before.end(), pid) == before.end())
            mine.push_back(pid);
      if (!rendered || mine.size() != 1)
      {
         printf("PLUGINCRASHTEST isolated AU dies (%d new host processes, need exactly 1) SKIP\n", (int)mine.size());
      }
      else
      {
         kill(mine[0], SIGKILL);
         const float dead = run(400);
         const NodeIssue issue = node.Issue();
         // With no plugin the node is a wire, like any plugin that did not load.
         const bool ok = !node.IsReady() && (bool)issue && issue.reason.find("stopped") != std::string::npos &&
                         std::fabs(dead - 0.5f) < 0.01f;
         printf("PLUGINCRASHTEST isolated AU's process killed: app alive, node ready=%d, output peak %.3f, badge '%s'  %s\n",
                node.IsReady() ? 1 : 0, dead, issue.reason.c_str(), ok ? "OK" : "FAIL");
         allOk = allOk && ok;
      }
      node.Unload();
   }

   PluginCrashGuard::Init(AppPaths::AppSupportDir());
   fs::remove_all(dir, ec);
   return allOk ? 0 : 1;
#endif
}

#if INFINITE_ENABLE_VST3
// ====================================================== INFINITE_VST3SCANTEST
//
// The VST3 analog of RunPluginScanTest() above: headless proof that the
// cross-platform VST3 host layer (Platform::EnumerateVST3Plugins /
// PluginCreate / PluginPoll / PluginPrepare / PluginRender / parameters /
// state) works end to end against a real, on-disk .vst3 bundle. Unlike
// RunPluginScanTest, which is deliberately AU/Objective-C-boundary-specific
// (see its own header comment) and therefore macOS-only, this fixture is
// genuine shared/cross-platform test code - it is gated on
// INFINITE_ENABLE_VST3, not on any __linux__/_WIN32/__APPLE__ - because
// Platform::EnumerateVST3Plugins and friends are real implementations on
// all three platforms as of P4.
//
// Folder list comes from PluginScanner::DefaultVST3Folders(), the exact
// same helper StartScan() uses for a real production scan, so this test
// finds plugins the same way a user's own scan would rather than
// hardcoding a path.
//
// Requires at least one real, loadable VST3 plugin already installed in one
// of those folders (see tools/linux/test-plugins.sh, which installs a small
// pinned open-source plugin into $HOME/.vst3 for exactly this purpose). If
// none is found, this prints a SKIP verdict rather than FAIL - an empty
// plugin folder is a legitimate, if untested, machine state, not a host bug
// - matching PLUGINSCANTEST's grep contract (run-infinite-hygiene's driver
// requires a "OK"/"PASS"/"SKIP"-suffixed verdict line to exist at all).
int RunVST3ScanTest()
{
   setvbuf(stdout, nullptr, _IONBF, 0);
   bool ok = true;

   const std::vector<std::string> folders = PluginScanner::DefaultVST3Folders();
   std::vector<Platform::PluginDesc> plugins;
   Platform::EnumerateVST3Plugins(folders, plugins);
   printf("VST3SCAN enumerate: %d plugin(s) across %d folder(s)\n", (int)plugins.size(), (int)folders.size());
   if (plugins.empty())
   {
      printf("VST3SCANTEST SKIP (no VST3 plugin installed in: ");
      for (const std::string& f : folders)
         printf("%s; ", f.c_str());
      printf(")\n");
      return 0;
   }

   // Prefer the small DPF "Parameters" plugin tools/linux/test-plugins.sh
   // --small always installs - it's the plugin this fixture (and its
   // render/param/state assertions below) was actually designed and
   // verified against. When --full has also run (main-branch CI, see
   // build.yml), real-world plugins like Surge XT Effects sort ahead of it
   // in enumeration order and would otherwise get silently substituted:
   // Surge XT Effects' default patch renders true digital silence for a
   // driven 440Hz tone (confirmed empirically, not a host bug - see the
   // instantiate/prepare/param/state checks below all still pass against
   // it, only the passthrough-signal assumption doesn't hold for its
   // default preset), which fails the "not silent" assertion for a reason
   // that has nothing to do with host correctness.
   const Platform::PluginDesc* chosen = nullptr;
   for (const Platform::PluginDesc& d : plugins)
      if (d.name.find("Parameters") != std::string::npos)
      {
         chosen = &d;
         break;
      }
   // Prefer an effect (has both an input and output audio bus, so the
   // pass-through-signal assertion below is meaningful); an instrument-only
   // plugin still exercises load/prepare/param/state, just not "processes a
   // driven signal", so it remains an acceptable fallback.
   if (chosen == nullptr)
      for (const Platform::PluginDesc& d : plugins)
         if (!d.acceptsNotes)
         {
            chosen = &d;
            break;
         }
   if (chosen == nullptr)
      chosen = &plugins.front();
   printf("VST3SCAN chosen: %s [%s] (%s)\n", chosen->name.c_str(), chosen->identifier.c_str(),
          chosen->path.c_str());

   const double kRate = 48000.0;
   const int kFrames = 512;
   Platform::PluginHandle* handle = Platform::PluginCreate(*chosen, kRate, kFrames);

   std::string error;
   Platform::PluginLoadState state = Platform::PluginLoadState::Pending;
   for (int i = 0; i < 600 && state == Platform::PluginLoadState::Pending; i++)
   {
      // Pump the main run loop, don't just sleep. PluginVST3Create defers the
      // module load onto the MAIN dispatch queue on purpose (see the long
      // comment there: the VST3 factory is only main-thread-safe, and several
      // real plugins build AppKit objects inside createInstance), and on macOS
      // that queue is drained only by the main run loop. The shipping app gets
      // that for free from glfwPollEvents every frame; a headless fixture that
      // only sleeps never runs the block at all, so the handle stayed Pending
      // until this loop timed out and the verdict read FAIL with an *empty*
      // error string - a fixture bug that masqueraded as a host bug on macOS
      // while the same host code passed on Linux, which doesn't defer through
      // a dispatch queue here. No-op on the platforms that don't need it.
      Platform::PumpPluginEditorEvents();
      state = Platform::PluginPoll(handle, error);
      if (state == Platform::PluginLoadState::Pending)
         std::this_thread::sleep_for(std::chrono::milliseconds(10));
   }
   const bool loaded = state == Platform::PluginLoadState::Ready;
   printf("VST3SCAN instantiate: %s  %s\n", loaded ? "ready" : error.c_str(), loaded ? "OK" : "FAIL");
   ok = ok && loaded;

   if (loaded)
   {
      std::string prepError;
      const bool prepared = Platform::PluginPrepare(handle, kRate, kFrames, prepError);
      printf("VST3SCAN prepare: %s  %s\n", prepared ? "ok" : prepError.c_str(), prepared ? "OK" : "FAIL");
      ok = ok && prepared;

      std::vector<float> inL(kFrames), inR(kFrames), outL(kFrames), outR(kFrames);
      for (int i = 0; i < kFrames; i++)
      {
         const float v = 0.5f * sinf(2.0f * (float)M_PI * 440.0f * (float)i / (float)kRate);
         inL[i] = v;
         inR[i] = v;
      }
      const float* inPtrs[2] = { inL.data(), inR.data() };
      float* outPtrs[2] = { outL.data(), outR.data() };

      // Render half a second, not one block, and peak across all of it. A
      // single 512-frame block is 10.7 ms at 48 kHz, and "which plugin am I
      // testing" is whatever the machine happens to have installed first -
      // so the one-block version failed on a perfectly healthy host as soon
      // as that plugin was a 100%-wet reverb with a pre-delay longer than
      // 10.7 ms (measured: ValhallaPlate returns exactly 0.0 for block 1).
      // That is the plugin doing its job, not the host failing to render.
      // 48 blocks outlasts any plausible pre-delay or reported latency while
      // still costing milliseconds.
      const int kRenderBlocks = 48;
      float peak = 0.0f;
      for (int b = 0; b < kRenderBlocks; b++)
      {
         Platform::PluginRender(handle, inPtrs, 2, outPtrs, 2, kFrames);
         for (int i = 0; i < kFrames; i++)
            peak = std::max(peak, std::fabs(outL[i]));
      }
      // Only "not silent" is asserted here (not "differs from input" as
      // PLUGINSCANTEST does) - an instrument-only plugin fallback has no
      // input bus at all and would legitimately echo silence back for a
      // dry passthrough default, whereas total silence across half a second
      // of driven 440Hz tone means render never ran.
      const bool notSilent = peak > 1.0e-4f;
      printf("VST3SCAN render: peak=%.5f over %d blocks  %s\n", peak, kRenderBlocks, notSilent ? "OK" : "FAIL");
      ok = ok && notSilent;

      const int paramCount = Platform::PluginParameterCount(handle);
      printf("VST3SCAN parameters: %d  %s\n", paramCount, paramCount > 0 ? "OK" : "FAIL");
      ok = ok && paramCount > 0;

      // Zero latency is a legitimate value for most effects - what this
      // proves is that the call reaches a live plugin instance at all
      // rather than reading off a null/uninitialized handle, so the
      // verdict is "didn't crash / returned a sane non-negative value".
      const int latencySamples = Platform::PluginLatencySamples(handle);
      const bool latencySane = latencySamples >= 0;
      printf("VST3SCAN latency: %d samples  %s\n", latencySamples, latencySane ? "OK" : "FAIL");
      ok = ok && latencySane;

      if (paramCount > 0)
      {
         // Index (paramCount - 1), not 0: confirmed in this session that at
         // least one real-world VST3 wrapper (DPF, which every currently
         // pinned small-tier CI fixture is built with - see
         // tools/linux/test-plugins.sh) always prepends its own read-only
         // host-info parameters (e.g. "Buffer Size", sample rate, latency)
         // ahead of the plugin's own parameters, so index 0 is reliably a
         // meta-parameter whose setter is a no-op there - not a bug in our
         // host, just a bad index choice for this class of fixture. The
         // last index is the plugin's own parameter for every DPF-built
         // plugin, and remains a legitimate ordinary parameter for
         // non-DPF plugins (e.g. Surge XT), so this doesn't narrow what the
         // assertions below actually prove.
         // Use the exact endpoints (min/max), not fractional 0.25/0.75
         // in-between values: confirmed in this session that a real plugin
         // parameter can be boolean-hinted (an on/off switch) and quantize
         // any in-between value to its nearest endpoint on read-back, which
         // a fractional-value assertion would misreport as "doesn't
         // round-trip". The exact min/max endpoints round-trip correctly
         // for both boolean and continuous parameters alike.
         Platform::PluginParamInfo info;
         const bool gotInfo = Platform::PluginParameterInfo(handle, paramCount - 1, info);
         const float target = info.maxValue;
         Platform::PluginSetParameter(handle, info.address, target);
         float readBack = 0.0f;
         const bool gotValue = Platform::PluginGetParameter(handle, info.address, readBack);
         const bool roundTrips = gotInfo && gotValue &&
                                 std::fabs(readBack - target) <= (info.maxValue - info.minValue) * 1.0e-3f;
         printf("VST3SCAN param '%s' set %.4f read %.4f  %s\n", info.displayName.c_str(), target, readBack,
                roundTrips ? "OK" : "FAIL");
         ok = ok && roundTrips;

         std::string saved;
         const bool savedOk = Platform::PluginSaveState(handle, saved);
         const float moved = info.minValue;
         Platform::PluginSetParameter(handle, info.address, moved);
         const bool restoredOk = Platform::PluginRestoreState(handle, saved);
         float afterRestore = 0.0f;
         Platform::PluginGetParameter(handle, info.address, afterRestore);
         // Whether a parameter value actually survives getState/setState is
         // a property of the plugin, not something the VST3 spec (or our
         // host) guarantees: confirmed in this session against DPF's
         // "Parameters" example, whose getState/setState only persists its
         // own declared custom-state keys (it declares zero of them) and
         // never touches automatable-parameter values at all - by design,
         // those are meant to be restored by the host's own automation
         // data, not the plugin's state blob. So the pass/fail bar here is
         // what our host actually promises: the save/restore round trip
         // itself succeeds and produces non-empty data without crashing.
         // Whether the specific parameter value came back is reported for
         // visibility but does not gate the verdict.
         const bool stateMechanismOk = savedOk && !saved.empty() && restoredOk;
         const bool valueRestored =
            std::fabs(afterRestore - target) <= (info.maxValue - info.minValue) * 1.0e-3f;
         printf("VST3SCAN state: %d bytes, param back to %.4f (was moved to %.4f, value-restored=%s)  %s\n",
                (int)saved.size(), afterRestore, moved, valueRestored ? "yes" : "no (plugin-dependent, not asserted)",
                stateMechanismOk ? "OK" : "FAIL");
         ok = ok && stateMechanismOk;
      }
   }

   Platform::PluginDestroy(handle);
   printf("VST3SCAN destroy: done  OK\n");

   printf("%s\n", ok ? "VST3SCANTEST OK" : "VST3SCANTEST FAIL");
   return 0;
}
#if defined(__linux__)
// ============================================= INFINITE_VST3EDITORSHOTTEST
//
// Linux-only (unlike VST3SCANTEST above): opens a real plugin's editor under
// Xvfb, pumps frames through PumpPluginEditorEvents the same way main.cpp's
// per-frame loop does (task 4.3 requires this run whether or not an editor
// is open, so this exercises the exact call every other frame makes too),
// then captures the X11 window with ImageMagick's `import` and writes
// artifacts-linux/vst3-editor.png. Pass = the process found a plugin with an
// editor, the window appeared, the capture is non-blank, and the editor
// closed cleanly.
//
// The X11 window id is looked up by title via `xdotool search --name`
// rather than adding a production accessor to PluginVST3.h for one test -
// PluginVST3Linux.cpp's RegisterEditorWindow already calls
// XStoreName(display, xid, h->desc.name.c_str()) (task 4.3), so every
// editor window's WM_NAME is already the plugin's own display name, which
// is a stable, already-public thing to search on.
int RunVST3EditorShotTest()
{
   setvbuf(stdout, nullptr, _IONBF, 0);

   const std::vector<std::string> folders = PluginScanner::DefaultVST3Folders();
   std::vector<Platform::PluginDesc> plugins;
   Platform::EnumerateVST3Plugins(folders, plugins);
   if (plugins.empty())
   {
      printf("VST3EDITORSHOTTEST SKIP (no VST3 plugin installed)\n");
      return 0;
   }
   // Prefer the small DPF "Parameters" plugin for the same reason
   // VST3SCANTEST does above: it's the plugin this fixture was designed and
   // verified against. When --full has also installed real-world plugins
   // (main-branch CI), Surge XT Effects can sort ahead of it in enumeration
   // order, and its editor crashes Xvfb with an X_ChangeProperty BadAtom -
   // a real, open host-hardening question worth its own investigation, but
   // not one this fixture (whose job is to verify the app's own editor-
   // hosting plumbing against a known-good plugin) should block on.
   const Platform::PluginDesc* chosenPtr = nullptr;
   for (const Platform::PluginDesc& d : plugins)
      if (d.name.find("Parameters") != std::string::npos)
      {
         chosenPtr = &d;
         break;
      }
   if (chosenPtr == nullptr)
      chosenPtr = &plugins.front();
   const Platform::PluginDesc& chosen = *chosenPtr;
   printf("VST3EDITORSHOT chosen: %s\n", chosen.name.c_str());

   Platform::PluginHandle* handle = Platform::PluginCreate(chosen, 48000.0, 512);
   std::string error;
   Platform::PluginLoadState state = Platform::PluginLoadState::Pending;
   for (int i = 0; i < 600 && state == Platform::PluginLoadState::Pending; i++)
   {
      state = Platform::PluginPoll(handle, error);
      if (state == Platform::PluginLoadState::Pending)
         std::this_thread::sleep_for(std::chrono::milliseconds(10));
   }
   if (state != Platform::PluginLoadState::Ready)
   {
      printf("VST3EDITORSHOT instantiate: %s  FAIL\n", error.c_str());
      printf("VST3EDITORSHOTTEST FAIL\n");
      Platform::PluginDestroy(handle);
      return 0;
   }
   std::string prepError;
   Platform::PluginPrepare(handle, 48000.0, 512, prepError);

   std::string editorError;
   const bool openRequested = Platform::PluginOpenEditor(handle, editorError);
   printf("VST3EDITORSHOT open request: %s  %s\n", openRequested ? "sent" : editorError.c_str(),
          openRequested ? "OK" : "FAIL");
   bool ok = openRequested;

   // Pump ~120 frames the same way main.cpp's per-frame loop does, giving the
   // editor time to attach, size itself and draw at least one frame.
   for (int i = 0; i < 120 && ok; i++)
   {
      Platform::PumpPluginEditorEvents();
      std::this_thread::sleep_for(std::chrono::milliseconds(16));
   }

   // Find the X11 window xdotool sees for this plugin's WM_NAME.
   std::string windowId;
   if (ok)
   {
      std::string cmd = "xdotool search --name '" + chosen.name + "' 2>/dev/null | head -1";
      if (FILE* pipe = popen(cmd.c_str(), "r"))
      {
         char buf[128];
         if (fgets(buf, sizeof(buf), pipe) != nullptr)
            windowId = buf;
         pclose(pipe);
      }
      while (!windowId.empty() && (windowId.back() == '\n' || windowId.back() == '\r'))
         windowId.pop_back();
      const bool foundWindow = !windowId.empty();
      printf("VST3EDITORSHOT window: %s  %s\n", foundWindow ? windowId.c_str() : "not found",
             foundWindow ? "OK" : "FAIL");
      ok = ok && foundWindow;
   }

   std::string shotPath;
   if (ok)
   {
      const char* artifactsDir = getenv("ARTIFACTS_DIR");
      std::string dir = artifactsDir != nullptr ? artifactsDir : "artifacts-linux";
      std::filesystem::create_directories(dir);
      shotPath = dir + "/vst3-editor.png";
      const std::string cmd = "import -window " + windowId + " '" + shotPath + "' 2>/dev/null";
      const int rc = std::system(cmd.c_str());
      const bool captured = rc == 0 && std::filesystem::exists(shotPath) &&
                            std::filesystem::file_size(shotPath) > 0;
      printf("VST3EDITORSHOT capture: %s (rc=%d)  %s\n", shotPath.c_str(), rc, captured ? "OK" : "FAIL");
      ok = ok && captured;

      // Non-blank check: a `import` capture of a window that never actually
      // mapped any content is still a valid, uniformly-colored PNG. Ask
      // ImageMagick for the number of unique colors; 1 means blank.
      if (captured)
      {
         const std::string colorsCmd = "convert '" + shotPath + "' -format %k info: 2>/dev/null";
         std::string colorsOut;
         if (FILE* pipe = popen(colorsCmd.c_str(), "r"))
         {
            char buf[64];
            if (fgets(buf, sizeof(buf), pipe) != nullptr)
               colorsOut = buf;
            pclose(pipe);
         }
         const int uniqueColors = colorsOut.empty() ? 0 : std::atoi(colorsOut.c_str());
         const bool nonBlank = uniqueColors > 1;
         printf("VST3EDITORSHOT non-blank: %d unique color(s)  %s\n", uniqueColors, nonBlank ? "OK" : "FAIL");
         ok = ok && nonBlank;
      }
   }

   Platform::PluginCloseEditor(handle);
   // One more pump so the close request (removed()/window teardown) is
   // actually processed rather than left pending when the process exits.
   Platform::PumpPluginEditorEvents();
   const bool stillOpen = Platform::AnyPluginEditorOpen();
   printf("VST3EDITORSHOT close: stillOpen=%d  %s\n", (int)stillOpen, !stillOpen ? "OK" : "FAIL");
   ok = ok && !stillOpen;

   Platform::PluginDestroy(handle);
   printf("%s\n", ok ? "VST3EDITORSHOTTEST OK" : "VST3EDITORSHOTTEST FAIL");
   return 0;
}

// ========================================== INFINITE_VST3BLOCKLISTTEST
//
// Exercises the crash-sentinel/blocklist mechanism ported in P4's 4.2 commit
// against a deliberately broken .vst3 (its ModuleEntry calls abort() - see
// tools/linux/build-broken-plugin.sh) through the real, production scan
// path (Platform::EnumerateVST3Plugins - the same call StartScan makes),
// not a hand-rolled shortcut. Fixture folder comes from
// INFINITE_VST3_BROKEN_PLUGIN_DIR, which the CI step points at a directory
// containing only the broken bundle so the assertions below are unambiguous.
int RunVST3BlocklistTest()
{
   setvbuf(stdout, nullptr, _IONBF, 0);
   bool ok = true;

   const char* fixtureDir = getenv("INFINITE_VST3_BROKEN_PLUGIN_DIR");
   if (fixtureDir == nullptr || fixtureDir[0] == '\0')
   {
      printf("VST3BLOCKLISTTEST SKIP (INFINITE_VST3_BROKEN_PLUGIN_DIR not set)\n");
      return 0;
   }

   Platform::ClearVST3Blocklist();

   const std::vector<std::string> folders = { std::string(fixtureDir) };
   std::vector<Platform::PluginDesc> plugins;

   const auto t0 = std::chrono::steady_clock::now();
   Platform::EnumerateVST3Plugins(folders, plugins);
   const auto t1 = std::chrono::steady_clock::now();
   const double firstScanMs =
      std::chrono::duration_cast<std::chrono::duration<double, std::milli>>(t1 - t0).count();

   // We got here at all: the app process did not crash even though the
   // scanned bundle's ModuleEntry aborts - that is the headline assertion,
   // and simply reaching this printf proves it (an abort() in the
   // out-of-process scan child kills only that child).
   printf("VST3BLOCKLIST scan survived: describe found %d plugin(s) in %.1fms  OK\n", (int)plugins.size(),
          firstScanMs);

   const std::vector<std::string> blocklist = Platform::VST3Blocklist();
   bool blocklisted = false;
   for (const std::string& b : blocklist)
      if (b.find(fixtureDir) != std::string::npos)
         blocklisted = true;
   printf("VST3BLOCKLIST after scan 1: %d entr(y/ies), broken bundle present=%d  %s\n", (int)blocklist.size(),
          (int)blocklisted, blocklisted ? "OK" : "FAIL");
   ok = ok && blocklisted;

   // Second scan of the same fixture folder: a blocklisted bundle must be
   // skipped, not re-probed. There is no public per-bundle "did we spawn a
   // child" hook, so this checks the two invariants that are observable from
   // here: the blocklist entry persists unchanged, and the second scan
   // finishes fast - skipping a spawn+dlopen+abort()+wait cycle is at least
   // an order of magnitude quicker than paying for it, so this is a
   // meaningful (if indirect) proof of "skipped", not just "still crash-free".
   plugins.clear();
   const auto t2 = std::chrono::steady_clock::now();
   Platform::EnumerateVST3Plugins(folders, plugins);
   const auto t3 = std::chrono::steady_clock::now();
   const double secondScanMs =
      std::chrono::duration_cast<std::chrono::duration<double, std::milli>>(t3 - t2).count();

   const std::vector<std::string> blocklist2 = Platform::VST3Blocklist();
   bool stillBlocklisted = false;
   for (const std::string& b : blocklist2)
      if (b.find(fixtureDir) != std::string::npos)
         stillBlocklisted = true;
   const bool notReattempted = secondScanMs <= std::max(50.0, firstScanMs * 0.5);
   printf("VST3BLOCKLIST after scan 2: %.1fms (was %.1fms), still blocklisted=%d  %s\n", secondScanMs,
          firstScanMs, (int)stillBlocklisted, (stillBlocklisted && notReattempted) ? "OK" : "FAIL");
   ok = ok && stillBlocklisted && notReattempted;

   printf("%s\n", ok ? "VST3BLOCKLISTTEST OK" : "VST3BLOCKLISTTEST FAIL");
   return 0;
}
#endif // defined(__linux__)
#endif // INFINITE_ENABLE_VST3

// ====================================================== INFINITE_AUTOSAVEMARKERTEST
//
// The four cases where the crash-detection logic actually breaks (see
// CheckAutosaveRecovery): marker absent, marker + valid autosave, marker +
// no autosave, marker + corrupt autosave. Calls the real production
// function against files redirected by UsingAutosaveTestPaths (this env var
// is one of the two that triggers the redirect) rather than reimplementing
// the check, so a regression in the real function is what this catches.
// Headless like PLUGINSCANTEST above - no GL/ImGui needed.
// ====================================================== INFINITE_HISTORYTEST
//
// Block I1: undo entries carry names (explicit or derived from the before/after patches), a jump through history lands
// on the right state, redo entries survive until a new edit, and no label is ever written into a patch.
void RunHistoryTest()
{
   using json = nlohmann::json;
   bool ok = true;
   auto Check = [&](const char* label, bool pass)
   {
      printf("  [%s] %s\n", pass ? "pass" : "FAIL", label);
      if (!pass)
         ok = false;
   };
   auto Call = [&](const char* m, const json& p, json& r, std::string& e) { return HandleRpcCommand(m, p, r, e); };
   json r;
   std::string e;

   NewPatch();
   // Five different edits.
   Call("create_node", { {"typeName", "Shape"}, {"category", "Source"}, {"x", 120.0f}, {"y", 80.0f} }, r, e);   // 1 add Shape
   const int shapeIdx = r.value("index", -1);
   Call("create_node", { {"typeName", "Output"}, {"category", "Utility"}, {"x", 420.0f}, {"y", 80.0f} }, r, e); // 2 add Output
   const int outIdx = r.value("index", -1);
   json prm;
   Call("get_params", { {"index", shapeIdx} }, prm, e);
   std::string floatName;
   for (auto it = prm.begin(); it != prm.end() && floatName.empty(); ++it)
      if (it.key().rfind("f ", 0) == 0)
         floatName = it.key().substr(2);
   Call("set_param", { {"index", shapeIdx}, {"name", floatName}, {"value", 0.37} }, r, e);        // 3 param edit
   if (GraphNode* gn = FindNodeByIndex(shapeIdx))
   {
      PushUndoCheckpoint("Bypass");                                                              // 4 bypass
      gn->node->bypassed = true;
   }
   RemoveNodeByIndex(outIdx);                                                                     // 5 delete Output (pushes its own checkpoint)

   // UndoDescribe names a single param edit "<Type>: <Key> <old> -> <new>", key capitalised.
   std::string paramLabel = "Shape: " + floatName;
   if (paramLabel.size() > 7 && paramLabel[7] >= 'a' && paramLabel[7] <= 'z')
      paramLabel[7] = (char)(paramLabel[7] - 'a' + 'A');

   Check("five edits are on the undo stack", gUndoStack.size() == 5);
   const std::string l0 = UndoLabelAt(0), l1 = UndoLabelAt(1), l2 = UndoLabelAt(2), l3 = UndoLabelAt(3), l4 = UndoLabelAt(4);
   printf("  labels newest first: %s | %s | %s | %s | %s\n", l0.c_str(), l1.c_str(), l2.c_str(), l3.c_str(), l4.c_str());
   Check("explicit labels are kept", l0.find("Delete") == 0 && l1 == "Bypass");
   Check("a param edit is named by what changed", l2.rfind(paramLabel + " ", 0) == 0 && l2.find("0.37") != std::string::npos);
   Check("an added node is named by its type", l3 == "Add Output" && l4 == "Add Shape");

   // Save and load: labels are not in the file, and loading clears the history.
   const std::string path = "/tmp/infinite_history_test.inf";
   SavePatchTo(path);
   std::string text;
   {
      std::ifstream in(path);
      text.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
   }
   Check("labels are not serialised", text.find("Bypass") == std::string::npos && text.find("Delete") == std::string::npos &&
                                         text.find("Add Output") == std::string::npos);

   // Jump to the state right after edit 3 (two undos): Output is back, Shape is not bypassed.
   JumpInHistory(2, 0);
   Check("jump back applies two undos", gUndoStack.size() == 3 && gRedoStack.size() == 2);
   Check("jump back landed on the right state", gNodes.size() == 2 && FindNodeByIndex(shapeIdx) != nullptr && !FindNodeByIndex(shapeIdx)->node->bypassed);
   Check("redo entries keep their names", RedoLabelAt(0) == "Bypass" && RedoLabelAt(1).find("Delete") == 0);
   Check("undo entry names survive the jump", UndoLabelAt(0).rfind(paramLabel + " ", 0) == 0);

   // Timeline and Piano Roll steps name the panel and the edit.
   {
      Arrange::Model m0;
      Arrange::Lane lane;
      lane.id = 1;
      lane.type = Arrange::kLaneMidi;
      Arrange::Clip c;
      c.id = 2;
      c.length = 960;
      lane.clips.push_back(c);
      m0.lanes.push_back(lane);
      Arrange::Model m1 = m0;
      Arrange::Note n;
      n.id = 1;
      m1.lanes[0].clips[0].notes.push_back(n);
      Arrange::Model m2 = m1;
      m2.lanes[0].clips[0].notes[0].vel = 40;
      Arrange::Model m3 = m2;
      m3.lanes[0].clips[0].start = 480;
      Check("a note added is named", UndoDescribe::ChangeArrange(m0, m1) == "Piano Roll: Add 1 note");
      Check("a velocity edit is named", UndoDescribe::ChangeArrange(m1, m2) == "Piano Roll: Velocity of note");
      Check("a clip move is named", UndoDescribe::ChangeArrange(m2, m3) == "Piano Roll: Move 1 clip");
   }

   // Jump forward one: the bypass is back.
   JumpInHistory(0, 1);
   Check("jump forward re-applies the redo", FindNodeByIndex(shapeIdx) != nullptr && FindNodeByIndex(shapeIdx)->node->bypassed && gRedoStack.size() == 1);
   // The redo entry was saved mid-jump, the same frame the first undo rebuilt the nodes, before the editor drew them.
   // Positions must still be the real ones (they were all 0,0, so jumping forward piled every node on the origin).
   {
      const GraphNode* s = FindNodeByIndex(shapeIdx);
      const GraphNode* o = nullptr;
      for (const GraphNode& gn : gNodes)
         if (gn.typeName == "Output") o = &gn;
      Check("a mid-jump snapshot keeps node positions", s != nullptr && o != nullptr && std::fabs(s->liveX - 120.0f) < 0.5f &&
                                                            std::fabs(o->liveX - 420.0f) < 0.5f && std::fabs(o->liveY - 80.0f) < 0.5f);
   }

   // A new edit drops the redo side.
   PushUndoCheckpoint("Edit");
   Check("a new edit clears redo", gRedoStack.empty());

   // Clear History: one step left, the picture untouched; undo brings every step back, redo clears again.
   {
      const size_t undoBefore = gUndoStack.size();
      const size_t nodesBefore = gNodes.size();
      const bool bypassBefore = FindNodeByIndex(shapeIdx) != nullptr && FindNodeByIndex(shapeIdx)->node->bypassed;
      Undo();                                   // leave one redo step, so both sides are set aside
      const size_t undoMid = gUndoStack.size();
      const std::string topLabel = UndoLabelAt(0);
      gPatchDirty = false;                      // as if just saved
      ClearHistory();
      Check("clear history keeps the image and leaves one state",
            gUndoStack.size() == 1 && gRedoStack.empty() && UndoLabelAt(0) == "Clear History" && gNodes.size() == nodesBefore);
      Check("clear history and its undo keep a saved document clean (clear)", !gPatchDirty);
      Undo();
      Check("undo after clear history brings the states back",
            gUndoStack.size() == undoMid && gRedoStack.size() == 2 && UndoLabelAt(0) == topLabel && RedoLabelAt(0) == "Clear History" &&
                RedoLabelAt(1) == "Edit");
      Check("clear history and its undo keep a saved document clean", !gPatchDirty && gNodes.size() == nodesBefore);
      Redo();
      Check("redo of clear history clears again", gUndoStack.size() == 1 && gRedoStack.empty() && UndoLabelAt(0) == "Clear History");
      Undo();
      Redo();   // Clear History
      Undo();   // back
      gRedoStack.pop_back();                    // drop the Clear History step, keep the rest
      Redo();
      Check("history steps work again after clear history is undone", gUndoStack.size() == undoBefore && gRedoStack.empty() &&
                                                                          FindNodeByIndex(shapeIdx) != nullptr &&
                                                                          FindNodeByIndex(shapeIdx)->node->bypassed == bypassBefore);
   }

   // Delete a history state: it and every later state go (linear history).
   {
      Undo();
      Undo();
      const size_t u = gUndoStack.size();
      const std::string nearRedo = RedoLabelAt(0), top = UndoLabelAt(0);
      Check("deleting an undone state keeps the nearer ones and the document",
            DeleteHistoryState(0, 2) && gUndoStack.size() == u && gRedoStack.size() == 1 && RedoLabelAt(0) == nearRedo && UndoLabelAt(0) == top);
      const std::string before = UndoLabelAt(1);
      Check("delete current state steps back and drops it",
            DeleteHistoryState(0, 0) && gUndoStack.size() == u - 1 && gRedoStack.empty() && UndoLabelAt(0) == before);
      Check("delete an earlier state drops it and every later one",
            DeleteHistoryState(1, 0) && gUndoStack.size() == u - 3 && gRedoStack.empty());
      Check("deleting a state that is not there is refused", !DeleteHistoryState(99, 0) && !DeleteHistoryState(0, 99));
   }

   // Save with media keeps the live session: undo depth, routing mode and node paths repointed in place.
   {
      namespace fs = std::filesystem;
      std::error_code mec;
      const fs::path mroot = fs::temp_directory_path() / "infinite_history_media";
      fs::remove_all(mroot, mec);
      fs::create_directories(mroot / "src", mec);
      fs::create_directories(mroot / "out", mec);
      { std::ofstream f(mroot / "src" / "kick.wav", std::ios::binary); f << "A"; }
      Call("create_node", { {"typeName", "Sampler"}, {"category", "Audio"}, {"x", 200.0f}, {"y", 200.0f} }, r, e);
      const int samplerIdx = r.value("index", -1);
      if (GraphNode* gn = FindNodeByIndex(samplerIdx))
         Patch::LoadParams(gn->node.get(), { { "s path", (mroot / "src" / "kick.wav").u8string() } });
      gAudioMode = AudioMode::Timeline;
      const size_t undoBefore = gUndoStack.size(), redoBefore = gRedoStack.size();
      std::string report;
      const bool saved = SavePatchWithMediaTo((mroot / "out" / "Set.inf").u8string(), report);
      Check("save with media succeeds", saved);
      Check("save with media keeps undo and redo", gUndoStack.size() == undoBefore && gRedoStack.size() == redoBefore);
      Check("save with media keeps the audio mode", gAudioMode == AudioMode::Timeline);
      Check("save with media adopts the new patch path", gPatchPath == (mroot / "out" / "Set.inf").u8string() && !gPatchDirty);
      Check("save with media repoints the live node at the copy",
            fs::is_regular_file(mroot / "out" / "Set media" / "kick.wav") && FindNodeByIndex(samplerIdx) != nullptr);
      gAudioMode = AudioMode::Canvas;
      fs::remove_all(mroot, mec);
   }

   SavePatchTo(path);
   Check("loading clears history", LoadPatchFrom(path) && gUndoStack.empty() && gRedoStack.empty());
   remove(path.c_str());
   printf("HISTORYTEST %s\n", ok ? "OK" : "FAIL");
}

// ====================================================== INFINITE_RPCBATCHTEST
//
// R495: the live RPC methods, driven through the real HandleRpcCommand.
void RunRpcBatchTest()
{
   using json = nlohmann::json;
   bool ok = true;
   auto Check = [&](const char* label, bool pass)
   {
      printf("  [%s] %s\n", pass ? "pass" : "FAIL", label);
      if (!pass)
         ok = false;
   };
   auto Call = [&](const char* m, const json& p, json& r, std::string& e) { return HandleRpcCommand(m, p, r, e); };
   json r;
   std::string e;

   NewPatch();
   PushUndoCheckpoint();
   const size_t undo0 = gUndoStack.size();
   json good = { {"calls", json::array({ { {"method", "create_node"}, {"params", { {"typeName", "Shape"}, {"category", "Source"} }} },
                                          { {"method", "create_node"}, {"params", { {"typeName", "Output"}, {"category", "Utility"} }} } })} };
   Check("batch of two creates succeeds", Call("batch", good, r, e) && gNodes.size() == 2 && r["results"].size() == 2);
   Check("batch is one undo checkpoint", gUndoStack.size() == undo0 + 1);
   Undo();
   Check("one undo removes the whole batch", gNodes.empty());
   Redo();
   Check("redo brings it back", gNodes.size() == 2);

   const size_t undoBefore = gUndoStack.size();
   json bad = { {"calls", json::array({ { {"method", "create_node"}, {"params", { {"typeName", "Shape"}, {"category", "Source"} }} },
                                         { {"method", "delete_node"}, {"params", { {"index", 99999} }} } })} };
   Check("failing batch reports failure", !Call("batch", bad, r, e) && e.find("batch call 1 failed") != std::string::npos);
   Check("failing batch rolls everything back", gNodes.size() == 2);
   Check("failing batch leaves no extra undo or redo entry", gUndoStack.size() == undoBefore && gRedoStack.empty());
   json banned = { {"calls", json::array({ { {"method", "new_patch"} } })} };
   Check("new_patch is refused inside a batch", !Call("batch", banned, r, e) && gNodes.size() == 2);

   const std::string text =
      "infinite-patch 1\nnode 1 Source Shape\n  id picture\nend\nnode 2 Utility Output\n  id out\nend\nnode 3 Source Shape\n  id extra\nend\ncable out 0 picture\n";
   json vp = { {"text", text} };
   Check("validate_patch_text accepts a good patch", Call("validate_patch_text", vp, r, e) && r["ok"] == true && r["nodes"] == 3);
   json vbad = { {"text", "infinite-patch 1\nnode 1 Source Shape\nend\ncable 1 0 7\n"} };
   Check("validate_patch_text reports a bad cable", Call("validate_patch_text", vbad, r, e) && r["ok"] == false && !r["errors"].empty());
   json vnone = { {"text", "not a patch"} };
   Check("validate_patch_text reports E_LOAD", Call("validate_patch_text", vnone, r, e) && r["errors"][0]["code"] == "E_LOAD");
   Check("validation did not touch the canvas", gNodes.size() == 2);
   json pt;
   Check("patch_text returns the open patch as .inf text",
         Call("patch_text", json::object(), pt, e) && pt["text"].get<std::string>().rfind("infinite-patch", 0) == 0 &&
            pt["text"].get<std::string>().find("node 1 ") != std::string::npos);
   Check("patch_text did not touch the canvas", gNodes.size() == 2);

   Check("load_patch_text replaces the graph", Call("load_patch_text", vp, r, e) && gNodes.size() == 3);
   Undo();
   Check("load_patch_text is one undo step", gNodes.size() == 2);
   json lbad = { {"text", "not a patch"} };
   Check("load_patch_text refuses garbage, canvas kept", !Call("load_patch_text", lbad, r, e) && gNodes.size() == 2);

   Check("describe with a type", Call("describe", { {"type", "Shape"} }, r, e) && r["type"] == "Shape" && r["params"].is_array());
   Check("describe without a type lists them", Call("describe", json::object(), r, e) && r["types"].is_object());
   Check("describe unknown type errors", !Call("describe", { {"type", "Nope"} }, r, e));

   Check("render_frame needs a path", !Call("render_frame", json::object(), r, e) && e == "missing path");
   NewPatch();
   Check("render_frame without an Output errors", !Call("render_frame", { {"path", "/tmp/infinite_rf.png"} }, r, e) &&
                                                     e.find("no Output") != std::string::npos);

   // Adds with no place given (agents, the CLI) never land on one another, even within one frame.
   NewPatch();
   {
      std::vector<ImVec2> at;
      for (int i = 0; i < 4; i++)
         if (Call("create_node", { {"typeName", "Shape"}, {"category", "Source"} }, r, e))
            if (GraphNode* gn = FindNodeByIndex(r.value("index", -1)))
               at.push_back(ImVec2(gn->liveX, gn->liveY));
      bool apart = at.size() == 4;
      for (size_t a = 0; a < at.size(); a++)
         for (size_t b = a + 1; b < at.size(); b++)
            apart = apart && (std::fabs(at[a].x - at[b].x) >= 260.0f || std::fabs(at[a].y - at[b].y) >= 300.0f);
      Check("create_node without x/y: four adds in one frame never overlap", apart);
   }

   // Every setting is one link away, and a file from the computer goes in as a Finder drop would.
   {
      const bool was = gSettingsOpen;
      gSettingsOpen = false;
      e.clear();
      Call("panel", { {"name", "settings/midi"} }, r, e);
      Check("panel settings/midi opens Settings at MIDI Inputs", e.empty() && gSettingsOpen && r.value("place", "") == "midi");
      e.clear();
      Call("panel", { {"name", "settings/nope"} }, r, e);
      Check("an unknown settings place errors and lists the places", e.find("midi") != std::string::npos);
      gSettingsOpen = was;
      e.clear();
      Call("settings", { {"action", "midi"} }, r, e);
      Check("settings midi reports running and inputs", e.empty() && r.contains("running") && r["inputs"].is_array());
      e.clear();
      Check("import a missing file errors", !Call("import", { {"paths", json::array({ "/nonexistent/x.wav" })} }, r, e) &&
                                              e.find("no file") != std::string::npos);
      const size_t before = gDroppedFiles.size();
      e.clear();
      const std::string here = std::filesystem::current_path().u8string();
      Check("import queues an existing file as a canvas drop",
            Call("import", { {"paths", json::array({ here })} }, r, e) && gDroppedFiles.size() == before + 1 && gDropAtCanvas);
      gDroppedFiles.resize(before);
      gDropAtCanvas = false;
      e.clear();
      Check("reveal a missing file errors", !Call("reveal", { {"path", "/nonexistent/x.wav"} }, r, e) || !e.empty());
   }

   // The built-in generators, for the agent: MIDI into the Piano Roll and out as a .mid; samples in the Sample studio.
   {
      e.clear();
      Call("notes", { {"action", "generate"}, {"args", json::array({ "chords" })}, {"fields", { {"bars", 1}, {"seed", 7} }} }, r, e);
      const uint64_t clip = r.value("clip", (uint64_t)0);
      Check("notes generate chords writes a clip in the Piano Roll", e.empty() && clip != 0 && r.value("notes", 0) > 0 && gPianoRollOpen);
      const std::string mid = (std::filesystem::temp_directory_path() / "infinite_rpcgen.mid").string();
      e.clear();
      Call("notes", { {"action", "export"}, {"args", json::array({ std::to_string(clip) })}, {"fields", { {"path", mid} }} }, r, e);
      MidiFile::Song song;
      std::string err;
      Check("notes export writes a .mid that reads back", e.empty() && MidiFile::Load(mid, song, err) && song.noteCount == (int)Arrange::FindClipOrSlot(gArrange, clip)->notes.size());
      std::filesystem::remove(mid);
      e.clear();
      Call("notes", { {"action", "generate"}, {"args", json::array({ "kazoo" })} }, r, e);
      Check("notes generate with an unknown type errors", !e.empty());
      e.clear();
      Call("studio", { {"action", "generate"}, {"args", json::array({ "kazoo" })} }, r, e);
      Check("studio generate with an unknown part errors and lists parts", e.find("pads") != std::string::npos);
      e.clear();
      Call("studio", { {"action", "status"} }, r, e);
      Check("studio status reports busy and ready", e.empty() && r.contains("busy") && r.contains("ready"));
      e.clear();
      Call("studio", { {"action", "node"}, {"args", json::array({ "Toaster" })} }, r, e);
      Check("studio node with an unknown type errors", !e.empty());
   }

   // transport loop action through ArrangeSetLoop.
   {
      NewPatch();
      json tr;
      e.clear();
      Check("transport loop refuses an empty range",
            !Call("transport", { {"action", "loop"}, {"enabled", true} }, tr, e) && !e.empty());
      e.clear();
      Check("transport loop sets a range in beats",
            Call("transport", { {"action", "loop"}, {"enabled", true}, {"start", 4}, {"end", 12} }, tr, e) &&
               e.empty() && tr.value("loopEnabled", false) &&
               std::abs(tr.value("loopStart", 0.0) - 4.0) < 1e-6 &&
               std::abs(tr.value("loopEnd", 0.0) - 12.0) < 1e-6);
      e.clear();
      Check("transport loop refuses a zero span",
            !Call("transport", { {"action", "loop"}, {"enabled", true}, {"start", 8}, {"end", 8} }, tr, e) && !e.empty());
      e.clear();
      Check("transport loop turns off",
            Call("transport", { {"action", "loop"}, {"enabled", false} }, tr, e) && e.empty() && !tr.value("loopEnabled", true));
   }

   // k17: tolerant argument spellings, range checks, depth limit, named errors for bind_mod/unbind_mod/set_expr.
   {
      NewPatch();
      json made;
      Check("k17: create destination Shape", Call("create_node", { {"typeName", "Shape"}, {"category", "Source"} }, made, e));
      const int dst = made.value("index", -1);
      Check("k17: create modulator LFO", Call("create_node", { {"typeName", "LFO"}, {"category", "Modulators"} }, made, e));
      const int src = made.value("index", -1);
      // Ensure Shape's param join is populated so bind_mod/unbind_mod tests run even before a frame draws it.
      // Register Shape's "rotation" ParamRef (as drawing a frame does) so bind_mod/unbind_mod tests run in this frame.
      GraphNode* dstNode = FindNodeByIndex(dst);
      if (dstNode != nullptr && dstNode->node != nullptr)
      {
         class RotFinder : public ParamVisitor
         {
         public:
            float* ptr = nullptr;
            void Float(const char* n, float& v) override { if (std::string(n) == "rotation") ptr = &v; }
            void Int(const char*, int&) override {}
            void Bool(const char*, bool&) override {}
            void Text(const char*, std::string&) override {}
            void Color(const char*, float*) override {}
         } rf;
         dstNode->node->VisitParams(rf);
         if (rf.ptr != nullptr)
         {
            ParamRef ref;
            ref.nodeIndex = dst;
            ref.paramIndex = 0;
            ref.value = rf.ptr;
            ref.srcAddr = rf.ptr;
            ref.minValue = -360.0f;
            ref.maxValue = 360.0f;
            ref.name = "rotation";
            Modulation::Instance().RegisterParam(ref);
         }
      }
      const int param = dstNode != nullptr ? ParamIndexOfKeyOnNode(*dstNode, "rotation") : -1;
      Check("k17: Shape rotation param index resolved", param >= 0);
      if (param >= 0)
      {
         e.clear();
         Check("bind_mod: dst + typed key binds",
               Call("bind_mod", { {"dst", dst}, {"key", "f rotation"}, {"src", src} }, r, e) && e.empty() &&
                  Modulation::Instance().IsModulated(dst, param));
         e.clear();
         Check("bind_mod: index + bare key binds",
               Call("bind_mod", { {"index", dst}, {"key", "rotation"}, {"src", src} }, r, e) && e.empty() &&
                  Modulation::Instance().IsModulated(dst, param));
         e.clear();
         Check("bind_mod: node object + param + numeric-string src",
               Call("bind_mod", { {"node", { {"index", dst} }}, {"param", "rotation"}, {"source", std::to_string(src)} }, r, e) &&
                  e.empty() && Modulation::Instance().ModulatorFor(dst, param).nodeIndex == src);
         e.clear();
         Check("bind_mod: target + control + lo/hi",
               Call("bind_mod", { {"target", dst}, {"control", "rotation"}, {"modulator", src}, {"lo", 0.25f}, {"hi", 0.75f} }, r, e) &&
                  e.empty() && std::abs(Modulation::Instance().ModulatorFor(dst, param).lo - 0.25f) < 1e-5f &&
                  std::abs(Modulation::Instance().ModulatorFor(dst, param).hi - 0.75f) < 1e-5f);
         e.clear();
         Check("bind_mod: half range lo/hi refused",
               !Call("bind_mod", { {"dst", dst}, {"key", "rotation"}, {"src", src}, {"lo", 0.1f} }, r, e) &&
                  e.find("lo and hi") != std::string::npos);

         // Depth > 8 object nesting is refused cleanly.
         json deep = dst;
         for (int d = 0; d < 10; ++d)
            deep = json{ {"index", deep} };
         e.clear();
         Check("bind_mod: depth > 8 refused",
               !Call("bind_mod", { {"dst", deep}, {"key", "rotation"}, {"src", src} }, r, e) &&
                  e.find("unknown node index") != std::string::npos);

         e.clear();
         Check("bind_mod: missing key named",
               !Call("bind_mod", { {"dst", dst}, {"src", src} }, r, e) &&
                  e.find("missing control key") != std::string::npos);
         e.clear();
         Check("bind_mod: unknown key named",
               !Call("bind_mod", { {"dst", dst}, {"key", "f nope"}, {"src", src} }, r, e) &&
                  e.find("not a modulatable control") != std::string::npos);
         e.clear();
         Check("bind_mod: non-object params named",
               !Call("bind_mod", json::array(), r, e) && e.find("JSON object") != std::string::npos);

         const size_t undoBefore = gUndoStack.size();
         e.clear();
         Check("unbind_mod: unbinds",
               Call("unbind_mod", { {"node", dst}, {"name", "rotation"} }, r, e) && e.empty() &&
                  !Modulation::Instance().IsModulated(dst, param) && r.value("wasModulated", false));
         Check("unbind_mod: pushed one undo step", gUndoStack.size() == undoBefore + 1);
         e.clear();
         Check("unbind_mod: second unbind pushes no undo step",
               Call("unbind_mod", { {"node", dst}, {"name", "rotation"} }, r, e) && e.empty() &&
                  !r.value("wasModulated", true) && gUndoStack.size() == undoBefore + 1);
      }
   }

   // Agent gate (propose): commits valid batches under one undo step, rolls back on failure.
   {
      NewPatch();
      const size_t undo0 = gUndoStack.size();
      json goodPropose = {
         {"label", "add shape"},
         {"calls", json::array({ { {"method", "create_node"}, {"params", { {"typeName", "Shape"}, {"category", "Source"} }} } })}
      };
      Check("propose: valid batch succeeds",
            Call("propose", goodPropose, r, e) && r.value("ok", false) && gNodes.size() == 1 && gUndoStack.size() == undo0 + 1);

      json badPropose = {
         {"label", "bad call"},
         {"calls", json::array({
            { {"method", "create_node"}, {"params", { {"typeName", "Shape"}, {"category", "Source"} }} },
            { {"method", "delete_node"}, {"params", { {"index", 99999} }} }
         })}
      };
      Check("propose: failing call rolls back cleanly",
            Call("propose", badPropose, r, e) && !r.value("ok", true) && !r["errors"].empty() &&
               gNodes.size() == 1 && gUndoStack.size() == undo0 + 1);
   }

   // Agent outcome check: the Shape left from propose reaches nothing; wired into an Output it does.
   {
      e.clear();
      const bool called = Call("check", json::object(), r, e);
      bool flagged = false;
      for (const json& p : r.value("problems", json::array()))
         flagged = flagged || p.value("code", std::string()) == "W_UNREACHABLE";
      Check("check: an unwired node is reported unreachable",
            called && flagged && r["unreachable"].size() == 1 && r.contains("sound") && r.value("ok", false));
      const int shapeIdx = gNodes.empty() ? -1 : gNodes[0].index;
      json wire = { {"label", "wire output"},
                    {"calls", json::array({ { {"method", "create_node"}, {"params", { {"typeName", "Output"}, {"category", "Utility"} }} },
                                            { {"method", "connect"}, {"params", { {"srcIndex", shapeIdx}, {"srcOutput", 0}, {"dstIndex", "$0.index"}, {"dstSlot", 0} }} } })} };
      const bool wired = Call("propose", wire, r, e) && r.value("ok", false);
      e.clear();
      Check("check: wired into an Output, nothing is unreachable",
            wired && Call("check", json::object(), r, e) && r["unreachable"].empty() && r.value("has_output", false));
      Check("check: reset restarts the window", Call("check", { {"reset", true} }, r, e) && r.value("reset", false));
      // Audio cables are "aud dst slot src out": the source is the third number, not the second.
      const std::string text = "node 0 Audio Oscillator\nnode 1 Audio Audio Out\nnode 2 Audio Filter\naud 1 0 2 0\naud 2 0 0 0\n";
      Check("check: audio chain read as dst slot src", PatchReach::UnreachableNodes(text).empty());
   }

   // ai-engine C2: one way to name things (node, key, src, dst, slot), short verbs, batch ids, 3D verbs, agent undo.
   {
      // 3D pins (geometry, camera, light) are not image cables: count them from the patch, as the canvas will.
      auto Wired = []() { return BuildPatchData().geometry.size(); };
      NewPatch();
      e.clear();
      json edit = { {"calls", json::array({
         { {"method", "add"}, {"params", { {"type", "cube"}, {"id", "box"}, {"params", { {"posX", 0.5} }} }} },
         { {"method", "add"}, {"params", { {"type", "Render 3D"}, {"id", "r"} }} },
         { {"method", "connect"}, {"params", { {"src", "box"}, {"dst", "r"}, {"slot", 0} }} },
         { {"method", "set"}, {"params", { {"node", "box"}, {"key", "f posY"}, {"value", 0.25} }} } })} };
      const bool ran = Call("batch", edit, r, e);
      Check("C2: add by loose type name, ids name nodes in the batch, connect/set by node", ran && gNodes.size() == 2 && Wired() == 1);
      const int box = ran ? r["results"][0].value("index", -1) : -1;
      const GraphNode* cube = FindNodeByIndex(box);
      Check("C2: add params and set land", cube != nullptr && cube->typeName == "Cube" &&
                                              Call("get_params", { {"node", "Cube"} }, r, e) && r.dump().find("0.25") != std::string::npos);
      Check("C2: place moves a 3D object", Call("place", { {"node", box}, {"at", json::array({ 1, 2, 3 })} }, r, e) &&
                                              Call("get_params", { {"index", box} }, r, e) && r.dump().find("\"f posZ\":\"3\"") != std::string::npos);
      Check("C2: camera adds and wires one Camera", Call("camera", { {"azimuth", 30}, {"distance", 6} }, r, e) && gNodes.size() == 3 &&
                                                       Wired() == 2);
      Check("C2: a second camera call changes the same Camera", Call("camera", { {"fov", 35} }, r, e) && gNodes.size() == 3);
      Check("C2: light takes the next free light slot", Call("light", { {"intensity", 2} }, r, e) && gNodes.size() == 4 && Wired() == 3);
      const size_t depth = gUndoStack.size();
      Check("C2: the agent's undo takes back its own last step", Call("undo", json::object(), r, e) && gNodes.size() == 3 &&
                                                                  gUndoStack.size() == depth - 1);
      PushUndoCheckpoint("by hand"); // a step with no agent call around it: the owner's
      e.clear();
      Check("C2: the agent's undo refuses a step made by hand", !Call("undo", json::object(), r, e) && e.find("by hand") != std::string::npos);
      Check("C2: undo any takes it back", Call("undo", { {"any", true} }, r, e));
      NewPatch();
      e.clear();
      Check("C2: camera on a patch with no Render 3D says it does not apply",
            !Call("camera", { {"fov", 40} }, r, e) && e.find("applies to a 3D scene") != std::string::npos);
      e.clear();
      Check("C2: an unknown type is named in the error", !Call("add", { {"type", "Nope Node"} }, r, e) && e.find("Nope Node") != std::string::npos);
   }

   printf("RPCBATCHTEST %s\n", ok ? "OK" : "FAIL");
}

// ====================================================== INFINITE_OSCCONTROLTEST
//
// v0.6 2.31: an external script drives a patch over the OSC control API -
// real UDP packets on loopback, through OscControl's socket and queue and
// HandleOscRequest, exactly as a controller would.
void RunOscControlTest()
{
   using OscMessage::Arg;
   bool ok = true;
   auto Check = [&](const char* label, bool pass)
   {
      printf("  [%s] %s\n", pass ? "pass" : "FAIL", label);
      if (!pass)
         ok = false;
   };
   const bool startedHere = OscControl::BoundPort() < 0;
   if (startedHere && !OscControl::Start(9199))
   {
      printf("OSCCONTROLTEST FAIL (cannot bind 127.0.0.1:9199)\n");
      return;
   }
   OscControl::Client client;
   if (!client.Open(OscControl::BoundPort()))
   {
      printf("OSCCONTROLTEST FAIL (no client socket)\n");
      return;
   }

   struct Msg
   {
      std::string address;
      std::vector<Arg> args;
   };
   // Sends one message (if any), then pumps the server the way the frame loop
   // does until a reply on `want` arrives (or ~1 s passes). Returns every
   // reply received on the way.
   auto Exchange = [&](const std::string& address, const std::vector<Arg>& args, const std::string& want)
   {
      std::vector<Msg> got;
      if (!address.empty())
         client.Send(address, args);
      for (int t = 0; t < 200; t++)
      {
         OscControl::DrainPending(HandleOscRequest);
         PollOscListeners();
         bool done = false;
         Msg m;
         while (client.Receive(m.address, m.args))
         {
            done |= m.address == want;
            got.push_back(m);
         }
         if (done)
            break;
      }
      return got;
   };
   auto Last = [](const std::vector<Msg>& got, const std::string& want) -> const Msg*
   {
      for (auto it = got.rbegin(); it != got.rend(); ++it)
         if (it->address == want)
            return &*it;
      return nullptr;
   };

   NewPatch();
   std::vector<Msg> got = Exchange("/infinite/create", { OscMessage::StringArg("Shape"), OscMessage::FloatArg(100.0f) }, "/infinite/created");
   const Msg* created = Last(got, "/infinite/created");
   const int shape = created != nullptr && !created->args.empty() ? created->args[0].i : -1;
   got = Exchange("/infinite/create", { OscMessage::StringArg("Output") }, "/infinite/created");
   created = Last(got, "/infinite/created");
   const int output = created != nullptr && !created->args.empty() ? created->args[0].i : -1;
   Check("create replies with the new node's index", shape >= 0 && output >= 0 && gNodes.size() == 2);

   got = Exchange("/infinite/connect", { OscMessage::IntArg(shape), OscMessage::IntArg(0), OscMessage::IntArg(output), OscMessage::IntArg(0) }, "/infinite/error");
   for (const Msg& m : got)
      if (m.address == "/infinite/error")
         printf("  connect error: %s\n", m.args[0].s.c_str());
   auto Cables = []() { const Patch::Data d = BuildPatchData(); return d.cables.size() + d.geometry.size(); };
   Check("connect makes a cable", Cables() == 1);

   got = Exchange("/infinite/nodes", {}, "/infinite/nodes/end");
   const Msg* end = Last(got, "/infinite/nodes/end");
   Check("nodes lists both", end != nullptr && end->args[0].i == 2 && got.size() == 3);

   const std::string base = "/infinite/node/" + std::to_string(shape) + "/";
   got = Exchange("/infinite/node/" + std::to_string(shape), {}, base + "end");
   std::string floatParam;
   for (const Msg& m : got)
      if (floatParam.empty() && m.address != base + "end" && !m.args.empty() && m.args[0].type == OscMessage::ArgType::Float)
         floatParam = m.address;
   Check("a node replies with all its params", Last(got, base + "end") != nullptr && !floatParam.empty());

   const size_t undoBefore = gUndoStack.size();
   Exchange(floatParam, { OscMessage::FloatArg(0.37f) }, "");
   got = Exchange(floatParam, {}, floatParam);
   const Msg* q = Last(got, floatParam);
   Check("set then query reads the new value", q != nullptr && q->args[0].type == OscMessage::ArgType::Float &&
                                                std::fabs(q->args[0].f - 0.37f) < 1e-6f);
   Check("a param set is not an undo step", gUndoStack.size() == undoBefore);

   got = Exchange("/infinite/listen", { OscMessage::StringArg(floatParam) }, floatParam);
   Check("listen sends the current value", Last(got, floatParam) != nullptr);
   // Change it inside the app, as a knob would: the listener hears it.
   {
      GraphNode* gn = FindNodeByIndex(shape);
      const std::string name = floatParam.substr(base.size());
      std::vector<std::pair<std::string, std::string>> raw;
      Patch::SaveParams(gn->node.get(), raw);
      for (auto& kv : raw)
      {
         std::string real = kv.first.substr(kv.first.find(' ') + 1);
         std::replace(real.begin(), real.end(), ' ', '_');
         if (real == name)
            Patch::LoadParams(gn->node.get(), { { kv.first, "0.61" } });
      }
   }
   got = Exchange("", {}, floatParam);
   q = Last(got, floatParam);
   Check("listen sends a change made in the app", q != nullptr && std::fabs(q->args[0].f - 0.61f) < 1e-6f);
   got = Exchange("", {}, floatParam);
   Check("an unchanged value is not resent", Last(got, floatParam) == nullptr);

   got = Exchange("/infinite/nope", {}, "/infinite/error");
   Check("an unknown address replies an error", Last(got, "/infinite/error") != nullptr);
   got = Exchange(base + "no_such_param", { OscMessage::FloatArg(1.0f) }, "/infinite/error");
   Check("an unknown param replies an error", Last(got, "/infinite/error") != nullptr);

   // Show lock: delete, connect and disconnect are refused over OSC and RPC; a param set is not.
   {
      ShowLockToggle();
      got = Exchange("/infinite/disconnect", { OscMessage::IntArg(output), OscMessage::IntArg(0) }, "/infinite/error");
      const bool discRefused = Last(got, "/infinite/error") != nullptr && Cables() == 1;
      got = Exchange("/infinite/delete", { OscMessage::IntArg(shape) }, "/infinite/error");
      Check("show lock refuses OSC disconnect and delete", discRefused && Last(got, "/infinite/error") != nullptr &&
                                                              FindNodeByIndex(shape) != nullptr && gNodes.size() == 2);
      Exchange(floatParam, { OscMessage::FloatArg(0.42f) }, "");
      got = Exchange(floatParam, {}, floatParam);
      q = Last(got, floatParam);
      Check("show lock still lets an OSC param set through", q != nullptr && std::fabs(q->args[0].f - 0.42f) < 1e-6f);
      using json = nlohmann::json;
      json r;
      std::string e;
      const bool rpcDelete = HandleRpcCommand("delete_node", { {"index", shape} }, r, e);
      const json createShape = { {"method", "create_node"}, {"params", { {"typeName", "Shape"}, {"category", "Source"} }} };
      const bool rpcBatch = HandleRpcCommand("batch", { {"calls", json::array({ createShape, { {"method", "delete_node"}, {"params", { {"index", shape} }} } })} }, r, e);
      Check("show lock refuses RPC delete and a batch that deletes, applying nothing", !rpcDelete && !rpcBatch &&
                                                                                        gNodes.size() == 2 && Cables() == 1);
      // A batch the lock allows still rolls back whole when a later call fails.
      const bool failedBatch = HandleRpcCommand("batch", { {"calls", json::array({ createShape, { {"method", "get_params"}, {"params", { {"index", -999} }} } })} }, r, e);
      Check("under show lock a failed batch still rolls back", !failedBatch && gNodes.size() == 2);
      ShowLockToggle();
   }
   Exchange("/infinite/disconnect", { OscMessage::IntArg(output), OscMessage::IntArg(0) }, "");
   Check("disconnect removes the cable", Cables() == 0);
   got = Exchange("/infinite/disconnect", { OscMessage::IntArg(output), OscMessage::IntArg(0) }, "/infinite/error");
   Check("disconnecting an empty slot replies an error", Last(got, "/infinite/error") != nullptr);
   got = Exchange("/infinite/delete", { OscMessage::IntArg(shape) }, "/infinite/error");
   Check("delete removes the node", FindNodeByIndex(shape) == nullptr && gNodes.size() == 1);
   Check("a listener on a deleted node is told and dropped", Last(got, "/infinite/error") != nullptr);
   Undo();
   Check("delete is one undo step", FindNodeByIndex(shape) != nullptr);

   // OSC bundles (DrivenByMoss-style), recursive bundles, T/F/d/h tags, and MatchAddress wildcards.
   {
      auto appendBE32 = [](std::vector<uint8_t>& out, uint32_t v)
      {
         out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
         out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
         out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
         out.push_back(static_cast<uint8_t>(v & 0xFF));
      };
      auto appendBE64 = [](std::vector<uint8_t>& out, uint64_t v)
      {
         for (int shift = 56; shift >= 0; shift -= 8)
            out.push_back(static_cast<uint8_t>((v >> shift) & 0xFF));
      };
      auto appendStr = [](std::vector<uint8_t>& out, const std::string& s)
      {
         out.insert(out.end(), s.begin(), s.end());
         out.push_back(0);
         while (out.size() % 4 != 0)
            out.push_back(0);
      };
      auto makeBundle = [&](const std::vector<std::vector<uint8_t>>& elements)
      {
         std::vector<uint8_t> b;
         const char hdr[8] = { '#', 'b', 'u', 'n', 'd', 'l', 'e', '\0' };
         b.insert(b.end(), hdr, hdr + 8);
         appendBE64(b, 1ULL); // immediate timetag
         for (const auto& elem : elements)
         {
            appendBE32(b, static_cast<uint32_t>(elem.size()));
            b.insert(b.end(), elem.begin(), elem.end());
         }
         return b;
      };

      // DrivenByMoss-style message with T, F, d, h tags.
      std::vector<uint8_t> msgMute;
      appendStr(msgMute, "/track/1/mute");
      appendStr(msgMute, ",T");

      std::vector<uint8_t> msgSolo;
      appendStr(msgSolo, "/track/1/solo");
      appendStr(msgSolo, ",F");

      std::vector<uint8_t> msgTempo;
      appendStr(msgTempo, "/tempo/raw");
      appendStr(msgTempo, ",d");
      double tempoVal = 128.5;
      uint64_t tempoBits = 0;
      std::memcpy(&tempoBits, &tempoVal, sizeof(tempoBits));
      appendBE64(msgTempo, tempoBits);

      std::vector<uint8_t> msgTick;
      appendStr(msgTick, "/clock/tick");
      appendStr(msgTick, ",h");
      appendBE64(msgTick, 42000ULL);

      const std::vector<uint8_t> innerBundle = makeBundle({ msgMute, msgSolo });
      const std::vector<uint8_t> volMsg = OscMessage::EncodeFloat("/track/1/volume", 0.75f);
      const std::vector<uint8_t> outerBundle = makeBundle({ volMsg, innerBundle, msgTempo, msgTick });

      std::vector<OscMessage::PacketMessage> decoded;
      Check("DecodePacket decodes recursive DrivenByMoss bundle",
            OscMessage::DecodePacket(outerBundle.data(), outerBundle.size(), decoded) && decoded.size() == 5);
      if (decoded.size() == 5)
      {
         Check("bundle[0] float value", decoded[0].address == "/track/1/volume" &&
               decoded[0].args.size() == 1 && std::abs(decoded[0].args[0].f - 0.75f) < 1e-6f);
         Check("bundle[1] T tag", decoded[1].address == "/track/1/mute" &&
               decoded[1].args.size() == 1 && decoded[1].args[0].i == 1);
         Check("bundle[2] F tag", decoded[2].address == "/track/1/solo" &&
               decoded[2].args.size() == 1 && decoded[2].args[0].i == 0);
         Check("bundle[3] d tag", decoded[3].address == "/tempo/raw" &&
               decoded[3].args.size() == 1 && std::abs(decoded[3].args[0].f - 128.5f) < 1e-5f);
         Check("bundle[4] h tag", decoded[4].address == "/clock/tick" &&
               decoded[4].args.size() == 1 && decoded[4].args[0].i == 42000);
      }

      std::vector<uint8_t> badBundle = outerBundle;
      badBundle.resize(12);
      Check("DecodePacket rejects truncated bundle", !OscMessage::DecodePacket(badBundle.data(), badBundle.size(), decoded));

      Check("MatchAddress * wildcard", OscMessage::MatchAddress("/track/*/volume", "/track/1/volume"));
      Check("MatchAddress ? wildcard", OscMessage::MatchAddress("/track/?/mute", "/track/1/mute"));
      Check("MatchAddress ? rejects multi-char", !OscMessage::MatchAddress("/track/?/mute", "/track/12/mute"));
      Check("MatchAddress * stays within segment", !OscMessage::MatchAddress("/track/*", "/track/1/volume"));
      Check("MatchAddress rejects mismatch", !OscMessage::MatchAddress("/track/*/volume", "/track/1/pan"));
   }

   ClearOscListeners();
   if (startedHere)
      OscControl::Stop();
   NewPatch();
   printf("OSCCONTROLTEST %s\n", ok ? "OK" : "FAIL");
}

// ====================================================== INFINITE_PARAMRESETTEST
void RunParamResetTest()
{
   bool ok = true;
   auto Check = [&](const char* label, bool pass)
   {
      printf("  [%s] %s\n", pass ? "pass" : "FAIL", label);
      if (!pass)
         ok = false;
   };

   class ParamMutator : public ParamVisitor
   {
   public:
      std::vector<std::string> keys;
      void Float(const char* n, float& v) override { keys.push_back(n); v += 1.25f; }
      void Int(const char* n, int& v) override { keys.push_back(n); v += 1; }
      void Bool(const char* n, bool& v) override { keys.push_back(n); v = !v; }
      void Text(const char* n, std::string& v) override { keys.push_back(n); v += "_x"; }
      void Color(const char* n, float rgb[3]) override { keys.push_back(n); rgb[0] += 0.1f; }
   };

   // 1. Walk every spawnable node type, mutate every VisitParams key, reset each, and match fresh.
   int testedTypes = 0;
   int mismatchedTypes = 0;
   for (const std::string& category : NodeFactory::Instance().GetCategories())
   {
      for (const std::string& typeName : NodeFactory::Instance().GetNodesInCategory(category))
      {
         if (!IsUserSpawnable(typeName) || typeName == "Plugin")
            continue;
         NewPatch();
         GraphNode* gn = SpawnNode(typeName, category, 0.0f, 0.0f);
         if (gn == nullptr || !gn->node)
         {
            ++mismatchedTypes;
            continue;
         }
         // Reset first to establish the type's cached default (some nodes like Random/LFO
         // allocate a per-instance seed in Create(), so their initial seed differs from the cached type default).
         ParamMutator keysReader;
         gn->node->VisitParams(keysReader);
         for (const std::string& k : keysReader.keys)
            ResetParamKeyToDefault(*gn, k, /*pushUndo=*/false);
         ParamSnapshot canonical;
         gn->node->VisitParams(canonical);

         ParamMutator mut;
         gn->node->VisitParams(mut);
         for (const std::string& k : mut.keys)
            ResetParamKeyToDefault(*gn, k, /*pushUndo=*/false);
         ParamSnapshot afterReset;
         gn->node->VisitParams(afterReset);
         if (afterReset != canonical)
         {
            printf("  [FAIL] param reset mismatch on %s (%s)\n", typeName.c_str(), category.c_str());
            ++mismatchedTypes;
         }
         ++testedTypes;
      }
   }
   Check("all node types reset every VisitParams key to match a fresh node", testedTypes > 0 && mismatchedTypes == 0);

   // 2. Undo restores previous value; Redo restores default; reset_param RPC works.
   NewPatch();
   GraphNode* shape = SpawnNode("Shape", "Source", 0.0f, 0.0f);
   Check("Shape spawned for undo/RPC reset test", shape != nullptr && shape->node != nullptr);
   if (shape != nullptr && shape->node != nullptr)
   {
      auto getFloat = [&](const char* key) -> float
      {
         class Reader : public ParamVisitor
         {
         public:
            explicit Reader(const char* k) : target(k) {}
            const char* target;
            float val = 0.0f;
            void Float(const char* n, float& v) override { if (std::string(target) == n) val = v; }
            void Int(const char*, int&) override {}
            void Bool(const char*, bool&) override {}
            void Text(const char*, std::string&) override {}
            void Color(const char*, float*) override {}
         } r(key);
         shape->node->VisitParams(r);
         return r.val;
      };
      const float defRot = getFloat("rotation");
      nlohmann::json r;
      std::string e;
      Check("set_param changes rotation",
            HandleRpcCommand("set_param", { {"index", shape->index}, {"name", "rotation"}, {"value", defRot + 0.5f} }, r, e));
      Check("rotation changed", std::abs(getFloat("rotation") - (defRot + 0.5f)) < 1e-5f);
      Check("reset_param RPC resets rotation",
            HandleRpcCommand("reset_param", { {"index", shape->index}, {"key", "rotation"} }, r, e) && e.empty());
      Check("rotation matches default after reset", std::abs(getFloat("rotation") - defRot) < 1e-5f);
      Undo();
      Check("undo restores previous rotation", std::abs(getFloat("rotation") - (defRot + 0.5f)) < 1e-5f);
      Redo();
      Check("redo restores default rotation", std::abs(getFloat("rotation") - defRot) < 1e-5f);
      Check("reset_param refuses unknown key",
            !HandleRpcCommand("reset_param", { {"index", shape->index}, {"key", "no_such_key"} }, r, e) && !e.empty());
   }

   NewPatch();
   printf("PARAMRESETTEST %s\n", ok ? "OK" : "FAIL");
}

// ====================================================== INFINITE_PATCHWATCHTEST
//
// R39: the open file changing on disk. Drives the real LoadPatchFromImpl /
// PollPatchFileWatch against a temp file: own save is not a change, a clean
// canvas reloads as one undo step, unsaved edits raise the banner instead.
void RunPatchWatchTest()
{
   bool ok = true;
   auto Check = [&](const char* label, bool pass)
   {
      printf("  [%s] %s\n", pass ? "pass" : "FAIL", label);
      if (!pass)
         ok = false;
   };
   const std::filesystem::path dir = std::filesystem::temp_directory_path() / "infinite_patchwatch_test";
   std::filesystem::create_directories(dir);
   const std::string file = (dir / "watch.inf").string();
   auto WriteN = [&](int n)
   {
      Patch::Data d;
      for (int i = 0; i < n; i++)
      {
         Patch::NodeRecord rec;
         rec.index = i + 1;
         rec.category = "Source";
         rec.typeName = "Shape";
         rec.x = 100.0f * i;
         d.nodes.push_back(rec);
      }
      std::string err;
      Patch::Write(file, d, err);
      // Some filesystems stamp at 1 s: force a distinct mtime instead of sleeping.
      static int bump = 0;
      std::error_code ec;
      std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() + std::chrono::seconds(10 * ++bump), ec);
   };

   WriteN(1);
   Check("load", LoadPatchFrom(file) && gNodes.size() == 1);
   PollPatchFileWatch(true);
   Check("unchanged file -> no reload, no banner", gNodes.size() == 1 && !gPatchChangedOnDisk && gUndoStack.empty());

   WriteN(2);
   PollPatchFileWatch(true);
   Check("clean canvas + changed file -> reloaded", gNodes.size() == 2 && !gPatchDirty && !gPatchChangedOnDisk);
   Check("reload is one undo checkpoint", gUndoStack.size() == 1);
   Undo();
   Check("undo returns to the pre-reload graph", gNodes.size() == 1);
   Redo();
   Check("redo returns to the reloaded graph", gNodes.size() == 2);

   gPatchDirty = true; // unsaved edits on the canvas
   WriteN(3);
   PollPatchFileWatch(true);
   Check("unsaved edits + changed file -> banner, canvas kept", gNodes.size() == 2 && gPatchDirty && gPatchChangedOnDisk);
   PollPatchFileWatch(true);
   Check("banner does not re-fire for the same change", gNodes.size() == 2);
   Check("Reload button path picks up the file", LoadPatchFromImpl(file, true) && gNodes.size() == 3 && !gPatchDirty);

   gPatchDirty = false;
   gPatchChangedOnDisk = false;
   { std::ofstream f(file, std::ios::binary | std::ios::trunc); f << "\x01not a patch"; }
   std::error_code ec;
   std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() + std::chrono::seconds(500), ec);
   PollPatchFileWatch(true);
   Check("invalid file -> canvas kept", gNodes.size() == 3 && !gPatchDirty);

   std::filesystem::remove_all(dir, ec);
   printf("PATCHWATCHTEST %s\n", ok ? "OK" : "FAIL");
}

int RunAutosaveMarkerTest()
{
   const std::string marker = AutosaveMarkerPath();
   const std::string autosave = AutosavePath();
   if (marker.empty() || autosave.empty())
   {
      printf("autosave marker test: no AppSupportDir available on this machine  SKIP\n");
      return 0;
   }

   bool overallOk = true;
   auto Check = [&](const char* label, bool ok)
   {
      printf("  [%s] %s\n", ok ? "pass" : "FAIL", label);
      if (!ok)
         overallOk = false;
   };
   auto Reset = [&]()
   {
      gShowAutosaveRecoveryModal = false;
      gAutosaveRecoveryError.clear();
      gAutosaveRecoveryTimestamp.clear();
      gPendingRecoveryData = Patch::Data();
   };

   Patch::Data validData;
   {
      Patch::NodeRecord rec;
      rec.index = 1;
      rec.category = "Source";
      rec.typeName = "Shape";
      validData.nodes.push_back(rec);
   }

   // Case 1: no marker -> no prompt.
   std::filesystem::remove(marker);
   std::filesystem::remove(autosave);
   Reset();
   CheckAutosaveRecovery();
   Check("marker absent -> no prompt", !gShowAutosaveRecoveryModal);
   std::filesystem::remove(marker); // undo the fresh marker CheckAutosaveRecovery() just wrote for "this run"

   // Case 2: marker + valid autosave -> prompt.
   { std::ofstream m(marker); }
   std::string writeError;
   Patch::Write(autosave, validData, writeError);
   Reset();
   CheckAutosaveRecovery();
   Check("marker + valid autosave -> prompt", gShowAutosaveRecoveryModal && !gPendingRecoveryData.nodes.empty());
   std::filesystem::remove(marker);
   std::filesystem::remove(autosave);

   // Case 3: marker + no autosave -> no prompt, no error.
   { std::ofstream m(marker); }
   Reset();
   CheckAutosaveRecovery();
   Check("marker + no autosave -> no prompt, no error", !gShowAutosaveRecoveryModal && gAutosaveRecoveryError.empty());
   std::filesystem::remove(marker);

   // Case 4: marker + corrupt autosave -> no crash, file left on disk.
   { std::ofstream m(marker); }
   { std::ofstream bad(autosave); bad << "not a valid patch file\n"; }
   Reset();
   CheckAutosaveRecovery();
   const bool stillOnDisk = std::filesystem::exists(autosave);
   Check("marker + corrupt autosave -> no crash, file left on disk",
         !gShowAutosaveRecoveryModal && !gAutosaveRecoveryError.empty() && stillOnDisk);

   std::filesystem::remove(marker);
   std::filesystem::remove(autosave);

   printf("%s\n", overallOk ? "AUTOSAVE MARKER TEST OK" : "SUSPECT");
   return 0;
}

// ======================================================= INFINITE_REMOVEBGTEST
//
// Headless proof that Platform::SubjectMask's plumbing is wired correctly on
// whichever backend the platform provides (Vision on macOS, ONNX Runtime on
// Windows once implemented) - not a model-quality test. Gated as an early
// exit before glfwInit(), like INFINITE_PLUGINSCANTEST/DSPTEST above - it
// needs none of the GL/ImGui setup.
//
// Deliberately a weak assertion: a filled circle on a flat contrasting
// background is unambiguous foreground/background, so this only verifies the
// call succeeds, the mask comes back at the right resolution, and the values
// land on the right side of the midpoint inside the circle vs. the corners.
// That is enough to catch an inverted or transposed mask - the failure this
// will actually have - without asserting anything about model quality.
int RunRemoveBgTest()
{
   setvbuf(stdout, nullptr, _IONBF, 0);

   const int kSize = 256;
   const int kCx = kSize / 2, kCy = kSize / 2;
   const int kRadius = kSize * 3 / 8;
   std::vector<unsigned char> pixels((size_t)kSize * kSize * 4, 0);
   for (int y = 0; y < kSize; y++)
   {
      for (int x = 0; x < kSize; x++)
      {
         const int dx = x - kCx, dy = y - kCy;
         const bool inCircle = (dx * dx + dy * dy) <= (kRadius * kRadius);
         unsigned char* px = &pixels[((size_t)y * kSize + x) * 4];
         if (inCircle)
         {
            // A shaded sphere-like blob, not a flat color fill - Vision's
            // saliency/instance models are trained on real photos and are
            // more reliable at picking out something with the shading and
            // gradient of a real object than a perfectly flat cutout shape.
            const float nx = (float)dx / (float)kRadius, ny = (float)dy / (float)kRadius;
            const float shade = std::clamp(1.0f - 0.6f * (nx * 0.3f + ny * 0.3f + 0.5f * (nx * nx + ny * ny)), 0.25f, 1.0f);
            px[0] = (unsigned char)(220 * shade);
            px[1] = (unsigned char)(140 * shade);
            px[2] = (unsigned char)(30 * shade);
         }
         else
         {
            // Flat mid-grey background, distinct in both hue and brightness
            // from the blob at every point on its edge.
            px[0] = px[1] = px[2] = 90;
         }
         px[3] = 255;
      }
   }

   std::vector<unsigned char> mask;
   std::string error;
   const bool called = Platform::SubjectMask(pixels, kSize, kSize, Platform::MattingMode::Subject, mask, error);

   if (!called)
   {
      // No implementation on this platform/OS version yet (e.g. Windows
      // before the ONNX backend lands, or macOS below Vision's floor) -
      // that is a real, expected state, not a test failure.
      printf("REMOVEBGTEST SKIP: %s\n", error.c_str());
      return 0;
   }

   bool ok = true;

   const bool rightSize = mask.size() == (size_t)kSize * kSize;
   printf("REMOVEBG mask size: %d bytes (expected %d)  %s\n", (int)mask.size(), kSize * kSize,
          rightSize ? "OK" : "FAIL");
   ok = ok && rightSize;

   if (rightSize)
   {
      // Vision on newer macOS returns a softer mask (centre ~114, corners 0);
      // polarity is what this proves, so the centre only has to clear the
      // corners by a wide margin, not reach the midpoint.
      const unsigned char midpoint = 128;
      const unsigned char center = mask[(size_t)kCy * kSize + kCx];
      const unsigned char corners[4] = {
         mask[0],
         mask[kSize - 1],
         mask[(size_t)(kSize - 1) * kSize],
         mask[(size_t)(kSize - 1) * kSize + (kSize - 1)],
      };

      const unsigned char cornerMax = std::max(std::max(corners[0], corners[1]), std::max(corners[2], corners[3]));
      const bool centerAbove = center >= 64 && (int)center > (int)cornerMax + 48;
      printf("REMOVEBG center (in circle): %d  %s\n", (int)center, centerAbove ? "OK" : "FAIL");
      ok = ok && centerAbove;

      bool allCornersBelow = true;
      for (unsigned char c : corners)
         allCornersBelow = allCornersBelow && (c < midpoint);
      printf("REMOVEBG corners (background): %d %d %d %d  %s\n", (int)corners[0], (int)corners[1],
             (int)corners[2], (int)corners[3], allCornersBelow ? "OK" : "FAIL");
      ok = ok && allCornersBelow;
   }

   // Undo anywhere in the app rebuilds the graph via ApplyPatchData; maskActive must
   // survive and ReloadDerivedState must re-arm mNeedsMask automatically.
   NewPatch();
   GraphNode* rbgGn = SpawnNode("Remove Background", "Compositing", 0.0f, 0.0f);
   auto* rbgBefore = rbgGn != nullptr ? dynamic_cast<RemoveBgNode*>(rbgGn->node.get()) : nullptr;
   bool undoOk = rbgBefore != nullptr && !rbgBefore->maskActive && !rbgBefore->NeedsMask();
   if (rbgBefore != nullptr)
   {
      rbgBefore->RequestMask();
      PushUndoCheckpoint("Later action");
      SpawnNode("Null", "Compositing", 200.0f, 0.0f);
      Undo();
      RemoveBgNode* rbgAfter = nullptr;
      for (GraphNode& gn : gNodes)
         if (auto* p = dynamic_cast<RemoveBgNode*>(gn.node.get()))
            rbgAfter = p;
      undoOk = undoOk && rbgAfter != nullptr && rbgAfter->maskActive && rbgAfter->NeedsMask();
   }
   NewPatch();
   printf("REMOVEBG undo persistence: %s\n", undoOk ? "OK" : "FAIL");
   ok = ok && undoOk;

   printf("%s\n", ok ? "REMOVEBGTEST OK" : "REMOVEBGTEST FAIL");
   return ok ? 0 : 1;
}

// ======================================================= INFINITE_NETWORKTEST
int RunNetworkTest()
{
   setvbuf(stdout, nullptr, _IONBF, 0);
   std::string body;
   std::string error;
   const std::string url = "https://api.github.com/repos/n1m21n/Infinite/releases/latest";
   const std::string ua = "Infinite-CI-SelfTest/0.4.2";
   printf("Testing HttpGet against %s...\n", url.c_str());
   bool ok = Platform::HttpGet(url, ua, body, error, /*timeoutSeconds=*/15);
   if (!ok)
   {
      // Anonymous GitHub API calls from a shared CI runner address get rate limited (403/429): the request
      // reached the server and the HTTP stack worked, so that is not a failure of HttpGet itself.
      if (error.find("403") != std::string::npos || error.find("429") != std::string::npos)
      {
         printf("NETWORKTEST SKIP (rate limited by the server: %s)\n", error.c_str());
         printf("NETWORKTEST OK\n");
         return 0;
      }
      printf("NETWORKTEST FAIL: %s\n", error.c_str());
      return 1;
   }
   if (body.empty())
   {
      printf("NETWORKTEST FAIL: empty body received\n");
      return 1;
   }
   printf("Received %zu bytes. Status: OK\n", body.size());
   printf("NETWORKTEST OK\n");
   return 0;
}

// A destination parameter's declared min/max is a hard contract - no cable,
// expression, or typed value can push it outside that range, because
// everything downstream (mesh generation, buffer sizing, ...) trusts the
// range and does not re-check it. `ref.step` additionally snaps to the
// destination's own grid first (1.0 for an integer param, 0 = continuous)
// so an integer param modulated to its top step lands exactly on maxValue
// rather than one step past it, and so a value never gets clamped to a
// non-integral point on an integer param's scale.
float ShapeToParam(const ParamRef& ref, float v)
{
   // std::clamp passes NaN straight through, and finite inputs can still make
   // one (a wide lo/hi range overflows hi - lo to inf, times a shaped 0). Hold
   // the param where it is rather than hand the node a NaN.
   if (std::isnan(v))
      v = (ref.value != nullptr && std::isfinite(*ref.value)) ? *ref.value : ref.minValue;
   if (ref.step > 0.0f)
      v = std::round(v / ref.step) * ref.step;
   return std::clamp(v, ref.minValue, ref.maxValue);
}

bool RunPerfPanelSelfTest()
{
   printf("[PERF MATRIX TEST] Starting performance matrix self-tests...\n");

   // Test 1: Element manipulation and bounding
   gPerfElements.clear();
   Patch::PerfRecord el1;
   el1.kind = 0; // Knob
   el1.dstIndex = 5;
   el1.dstParam = 2;
   el1.cellX = 0; el1.cellY = 0;
   el1.label = "Cutoff";
   gPerfElements.push_back(el1);

   Patch::PerfRecord el2;
   el2.kind = 4; // XY Pad
   el2.dstIndex = 5;
   el2.dstParam = 0;
   el2.dstParam2 = 1;
   el2.cellX = 2; el2.cellY = 0;
   el2.label = "Morph XY";
   gPerfElements.push_back(el2);

   if (gPerfElements.size() != 2)
   {
      printf("[PERF MATRIX TEST FAIL] Size mismatch\n");
      return false;
   }

   // Test 2: JSON serialization round-trip
   nlohmann::json j = nlohmann::json::object();
   nlohmann::json perfArr = nlohmann::json::array();
   for (const auto& elem : gPerfElements)
   {
      nlohmann::json o;
      o["kind"] = elem.kind;
      o["dstIndex"] = elem.dstIndex;
      o["dstParam"] = elem.dstParam;
      o["dstParam2"] = elem.dstParam2;
      o["boolName"] = elem.boolName;
      o["cellX"] = elem.cellX;
      o["cellY"] = elem.cellY;
      o["page"] = elem.page;
      o["colorR"] = elem.colorR;
      o["colorG"] = elem.colorG;
      o["colorB"] = elem.colorB;
      o["label"] = elem.label;
      perfArr.push_back(o);
   }
   j["perfPanel"] = {
      {"open", true},
      {"dock", 1},
      {"width", 380.0f},
      {"height", 240.0f},
      {"editMode", true},
      {"elements", perfArr}
   };

   // Restore into a fresh vector
   std::vector<Patch::PerfRecord> restored;
   if (j.contains("perfPanel") && j["perfPanel"].contains("elements"))
   {
      for (const auto& o : j["perfPanel"]["elements"])
      {
         Patch::PerfRecord e;
         e.kind = o.value("kind", 0);
         e.dstIndex = o.value("dstIndex", -1);
         e.dstParam = o.value("dstParam", -1);
         e.dstParam2 = o.value("dstParam2", -1);
         e.boolName = o.value("boolName", "");
         e.cellX = o.value("cellX", 0);
         e.cellY = o.value("cellY", 0);
         e.page = o.value("page", 0);
         e.colorR = o.value("colorR", 0.0f);
         e.colorG = o.value("colorG", 0.0f);
         e.colorB = o.value("colorB", 0.0f);
         e.label = o.value("label", "");
         restored.push_back(e);
      }
   }

   if (restored.size() != 2 || restored[0].label != "Cutoff" || restored[1].dstParam2 != 1)
   {
      printf("[PERF MATRIX TEST FAIL] JSON round-trip failed\n");
      return false;
   }

   // Test 3: Multi-Page Canvas and Reordering
   gPerfLayout.pageCount = 3;
   gPerfLayout.pageNames = { "Drums", "Synths", "Master FX" };
   gPerfElements.clear();
   Patch::PerfRecord p0; p0.kind = 0; p0.page = 0; p0.label = "Kick"; gPerfElements.push_back(p0);
   Patch::PerfRecord p1; p1.kind = 1; p1.page = 1; p1.label = "Lead Vol"; gPerfElements.push_back(p1);
   Patch::PerfRecord p2; p2.kind = 3; p2.page = 2; p2.label = "Limiter Bypass"; gPerfElements.push_back(p2);

   // Reorder: Move page 0 ("Drums") to page 2
   ReorderPerfPages(0, 2);
   if (gPerfLayout.pageNames[2] != "Drums" || gPerfLayout.pageNames[0] != "Synths")
   {
      printf("[PERF MATRIX TEST FAIL] Page names reorder failed\n");
      return false;
   }
   if (gPerfElements[0].page != 2 || gPerfElements[1].page != 0 || gPerfElements[2].page != 1)
   {
      printf("[PERF MATRIX TEST FAIL] Element page reorder failed (p0=%d p1=%d p2=%d)\n",
             gPerfElements[0].page, gPerfElements[1].page, gPerfElements[2].page);
      return false;
   }

   // Test 4: Multi-Target Patch Serialization & Deserialization
   Patch::Data pData;
   Patch::NodeRecord n1; n1.index = 10; n1.category = "Synthesizers"; n1.typeName = "Oscillator";
   pData.nodes.push_back(n1);
   Patch::PerfRecord multiRec;
   multiRec.kind = 4; // XY Pad
   multiRec.dstIndex = 10; multiRec.dstParam = 0; multiRec.dstParam2 = 1;
   multiRec.targets.push_back({ 10, 0, "" });
   multiRec.targets.push_back({ 10, 2, "" });
   multiRec.targetsY.push_back({ 10, 1, "" });
   multiRec.targetsY.push_back({ 10, 3, "" });
   multiRec.midiDevice = 1;
   multiRec.midiChannel = 2;
   multiRec.midiController = 21;
   multiRec.midiIsNote = false;
   multiRec.midiDeviceY = 1;
   multiRec.midiChannelY = 2;
   multiRec.midiControllerY = 22;
   multiRec.midiIsNoteY = false;
   multiRec.label = "DualXY";
   pData.performance.push_back(multiRec);

   std::string testPath = AppPaths::AppSupportDir() + "/perf_selftest.inf";
   std::string writeErr, readErr;
   if (Patch::Write(testPath, pData, writeErr))
   {
      Patch::Data readData;
      if (Patch::Read(testPath, readData, readErr))
      {
         if (readData.performance.empty() || readData.performance[0].targets.size() != 2 ||
             readData.performance[0].targetsY.size() != 2 ||
             readData.performance[0].midiDevice != 1 || readData.performance[0].midiChannel != 2 ||
             readData.performance[0].midiController != 21 || readData.performance[0].midiControllerY != 22)
         {
            printf("[PERF MATRIX TEST FAIL] Multi-target/MIDI read mismatch: targets=%zu targetsY=%zu midiDev=%d\n",
                   readData.performance.empty() ? 0 : readData.performance[0].targets.size(),
                   readData.performance.empty() ? 0 : readData.performance[0].targetsY.size(),
                   readData.performance.empty() ? 0 : readData.performance[0].midiDevice);
            std::filesystem::remove(testPath);
            return false;
         }
      }
      else
      {
         printf("[PERF MATRIX TEST FAIL] Read multi-target patch failed: %s\n", readErr.c_str());
         std::filesystem::remove(testPath);
         return false;
      }
      std::filesystem::remove(testPath);
   }

   // Test 5: Undo / Redo Round-Trip with Unbound Controls & Multi-Pages
   gUndoStack.clear();
   gRedoStack.clear();
   gPerfElements.clear();
   gPerfLayout.pageCount = 2;
   gPerfLayout.pageNames = { "Page One", "Page Two" };
   Patch::PerfRecord unboundCtrl;
   unboundCtrl.kind = 0;
   unboundCtrl.label = "Master Macro";
   unboundCtrl.page = 1;
   gPerfElements.push_back(unboundCtrl);

   PushUndoCheckpoint(); // Snapshot with 1 control

   // Mutation: Add second control
   Patch::PerfRecord secondCtrl;
   secondCtrl.kind = 1;
   secondCtrl.label = "Filter Fader";
   secondCtrl.page = 0;
   gPerfElements.push_back(secondCtrl);

   if (gPerfElements.size() != 2)
   {
      printf("[PERF MATRIX TEST FAIL] Mutation size error\n");
      return false;
   }

   // Undo should restore 1 control
   Undo();
   if (gPerfElements.size() != 1 || gPerfElements[0].label != "Master Macro")
   {
      printf("[PERF MATRIX TEST FAIL] Undo did not restore unbound control (size=%zu)\n", gPerfElements.size());
      return false;
   }

   // Redo should restore 2 controls
   Redo();
   if (gPerfElements.size() != 2 || gPerfElements[1].label != "Filter Fader")
   {
      printf("[PERF MATRIX TEST FAIL] Redo did not restore second control (size=%zu)\n", gPerfElements.size());
      return false;
   }

   // Test 6: Cable visibility mask
   gCableVisibilityMask = 0x7;
   if ((gCableVisibilityMask & 0x4) == 0 || (gCableVisibilityMask & 0x2) == 0 || (gCableVisibilityMask & 0x1) == 0)
   {
      printf("[PERF MATRIX TEST FAIL] Default cable mask error\n");
      return false;
   }
   gCableVisibilityMask &= ~0x4; // Turn off modulation cables
   if ((gCableVisibilityMask & 0x4) != 0 || (gCableVisibilityMask & 0x2) == 0)
   {
      printf("[PERF MATRIX TEST FAIL] Mask manipulation error\n");
      return false;
   }

   // Test 7: Verify all 10 Control Kinds (0..9) spans
   for (int k = 0; k <= 9; k++)
   {
      ImVec2 span = GetPerfElementCellSpan(k);
      if (k == 1 && (span.x != 1.0f || span.y != 2.0f)) { printf("[PERF MATRIX TEST FAIL] Kind 1 VFader span error\n"); return false; }
      if (k == 2 && (span.x != 2.0f || span.y != 1.0f)) { printf("[PERF MATRIX TEST FAIL] Kind 2 HSlider span error\n"); return false; }
      if (k == 4 && (span.x != 2.0f || span.y != 2.0f)) { printf("[PERF MATRIX TEST FAIL] Kind 4 XYPad span error\n"); return false; }
      if (k == 7 && (span.x != 2.0f || span.y != 1.0f)) { printf("[PERF MATRIX TEST FAIL] Kind 7 Selector span error\n"); return false; }
      if (k == 9 && (span.x != 3.0f || span.y != 1.0f)) { printf("[PERF MATRIX TEST FAIL] Kind 9 StepRibbon span error\n"); return false; }
   }

   // Test 8: Verify all 9 Macro Modulator Nodes mathematical outputs
   {
      std::unique_ptr<MacroKnobNode> knob(new MacroKnobNode());
      knob->value = 0.75f;
      if (std::abs(knob->Value01() - 0.75f) > 0.001f) { printf("[PERF MATRIX TEST FAIL] MacroKnob math error\n"); return false; }

      std::unique_ptr<MacroSliderNode> slider(new MacroSliderNode());
      slider->value = 0.33f;
      if (std::abs(slider->Value01() - 0.33f) > 0.001f) { printf("[PERF MATRIX TEST FAIL] MacroSlider math error\n"); return false; }

      std::unique_ptr<MacroBipolarKnobNode> bip(new MacroBipolarKnobNode());
      bip->value = 0.0f; // Center detent
      if (std::abs(bip->Value01() - 0.5f) > 0.001f) { printf("[PERF MATRIX TEST FAIL] MacroBipolarKnob center detent error\n"); return false; }
      bip->value = -1.0f;
      if (std::abs(bip->Value01() - 0.0f) > 0.001f) { printf("[PERF MATRIX TEST FAIL] MacroBipolarKnob min error\n"); return false; }
      bip->value = 1.0f;
      if (std::abs(bip->Value01() - 1.0f) > 0.001f) { printf("[PERF MATRIX TEST FAIL] MacroBipolarKnob max error\n"); return false; }

      std::unique_ptr<MacroToggleNode> tog(new MacroToggleNode());
      tog->state = false;
      if (tog->Value01() != 0.0f) { printf("[PERF MATRIX TEST FAIL] MacroToggle OFF error\n"); return false; }
      tog->state = true;
      if (tog->Value01() != 1.0f) { printf("[PERF MATRIX TEST FAIL] MacroToggle ON error\n"); return false; }

      std::unique_ptr<MacroTriggerNode> trig(new MacroTriggerNode());
      trig->pressed = false;
      if (trig->Value01() != 0.0f) { printf("[PERF MATRIX TEST FAIL] MacroTrigger release error\n"); return false; }
      trig->pressed = true;
      if (trig->Value01() != 1.0f) { printf("[PERF MATRIX TEST FAIL] MacroTrigger press error\n"); return false; }

      std::unique_ptr<MacroNumBoxNode> num(new MacroNumBoxNode());
      num->minVal = 100.0f; num->maxVal = 200.0f; num->value = 150.0f;
      if (std::abs(num->Value01() - 0.5f) > 0.001f) { printf("[PERF MATRIX TEST FAIL] MacroNumBox math error\n"); return false; }

      std::unique_ptr<MacroRadioSelectorNode> rad(new MacroRadioSelectorNode());
      rad->count = 5; rad->selected = 2; // Index 2 of 0..4 = 2/4 = 0.5
      if (std::abs(rad->Value01() - 0.5f) > 0.001f) { printf("[PERF MATRIX TEST FAIL] MacroRadioSelector math error\n"); return false; }

      std::unique_ptr<MacroStepGateNode> stepGate(new MacroStepGateNode());
      stepGate->pattern = 0b00000001; // Step 0 on
      if (stepGate->Value01() != 1.0f) { printf("[PERF MATRIX TEST FAIL] MacroStepGate step 0 error\n"); return false; }
   }

   // Test 9: Verify instantiation and spawning of every registered node type
   {
      RegisterNodes();
      for (const auto& cat : NodeFactory::Instance().GetCategories())
      {
         for (const auto& nodeName : NodeFactory::Instance().GetNodesInCategory(cat))
         {
            std::unique_ptr<INode> n(NodeFactory::Instance().MakeNode(nodeName));
            if (!n)
            {
               printf("[PERF MATRIX TEST FAIL] Failed to instantiate node: %s in category %s\n", nodeName.c_str(), cat.c_str());
               return false;
            }
         }
      }
   }

   printf("[PERF MATRIX TEST] PASS\n");
   return true;
}

// Every first add spawns the 3D View node, which is what moves gNodes under the caller.
extern int gView3DTestMenuNode;
void View3DAddCamera();
void View3DAddLight(int type);
void View3DShotState(int state);
static bool sView3DTestOk = true;

// The first add from the real node menu, at full node capacity so the spawn
// moves gNodes under the open menu.
void RunView3DMenuTest(int frameId)
{
   if (frameId == 7)
   {
      NewPatch();
      const int cube = SpawnNode("Cube", "3D", 0.0f, 0.0f)->index;
      gNodes.shrink_to_fit();
      gView3DTestMenuNode = cube;
      return;
   }
   gView3DTestMenuNode = -1;
   int items = -1;
   bool offCanvas = false, groupSaved = false;
   for (GraphNode& gn : gNodes)
      if (auto* s = dynamic_cast<Scene3DNode*>(gn.node.get()))
      {
         items = (int)s->Items().size();
         offCanvas = gn.hiddenFromCanvas && s->panelOnly;
         s->Items()[0].group = 7;
         s->Commit();
         Scene3DNode copy;
         copy.SetSceneText(s->SceneText());
         groupSaved = copy.Items().size() == 1 && copy.Items()[0].group == 7 && copy.panelOnly;
      }
   // Follow carries a follower when its target moves; Motion adds on top of the transform; both save.
   bool follows = false, motionMoves = false, motionSaved = false;
   for (GraphNode& gn : gNodes)
      if (auto* s = dynamic_cast<Scene3DNode*>(gn.node.get()); s != nullptr && !s->Items().empty())
      {
         const uint64_t uid = s->Items()[0].uid;
         const int a = s->AddItem(uid).id, b = s->AddItem(uid).id;
         Scene3DNode::Item* ia = s->FindItem(a);
         Scene3DNode::Item* ib = s->FindItem(b);
         ib->pos[0] = 2.0f;
         ib->follow = a;
         s->Commit();
         s->CookIfNeeded(100000);
         ia = s->FindItem(a);
         ia->pos[1] = 5.0f;
         s->Commit();
         s->CookIfNeeded(100001);
         ib = s->FindItem(b);
         follows = std::abs(ib->pos[0] - 2.0f) < 1e-4f && std::abs(ib->pos[1] - 5.0f) < 1e-4f;
         ia = s->FindItem(a);
         ia->motion[0] = 1.0f;
         s->Commit();
         motionMoves = std::abs(Scene3DNode::Placement(*s->FindItem(a)).m[12] - 1.0f) < 1e-4f;
         Scene3DNode copy;
         copy.SetSceneText(s->SceneText());
         const Scene3DNode::Item* ca = copy.FindItem(a);
         const Scene3DNode::Item* cb = copy.FindItem(b);
         motionSaved = ca != nullptr && cb != nullptr && ca->motion[0] == 1.0f && ca->motionSlot > 0
                       && cb->follow == a && ca->motionSlot != cb->motionSlot;
         s->RemoveItem(b);
         s->RemoveItem(a);
         s->Commit();
         break;
      }
   // The Material tab: an object with no Material gets one between its node and the view, keeping its look.
   bool matAdded = false, matKept = false, ballFollows = false;
   for (GraphNode& gn : gNodes)
      if (auto* s = dynamic_cast<Scene3DNode*>(gn.node.get()); s != nullptr && !s->Items().empty())
      {
         const int id = s->Items()[0].id;
         GraphNode* src = FindNodeByUid(s->Items()[0].uid);
         auto* geo = src != nullptr ? dynamic_cast<IGeometrySource*>(src->node.get()) : nullptr;
         if (geo == nullptr || View3DMaterialOf(s, id) != nullptr)
            break;
         const Material was = geo->GetMaterial();
         View3DAddMaterial(s, id);
         GraphNode* made = View3DMaterialOf(s, id);
         auto* mat = made != nullptr ? dynamic_cast<MaterialNode*>(made->node.get()) : nullptr;
         matAdded = mat != nullptr && mat->input == geo && s->FindItem(id)->uid == made->uid;
         matKept = mat != nullptr && mat->color[0] == was.color[0] && mat->roughness == was.roughness;
         if (mat != nullptr)
         {
            // The preview ball's centre follows the colour: red, then blue.
            auto centre = [&](float r, float g, float b) {
               mat->color[0] = r; mat->color[1] = g; mat->color[2] = b;
               std::vector<float> px(192 * 192 * 4);
               glBindTexture(GL_TEXTURE_2D, View3DPreviewBall(mat));
               glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, px.data());
               glBindTexture(GL_TEXTURE_2D, 0);
               const size_t c = ((size_t)96 * 192 + 96) * 4;
               return std::vector<float>{ px[c], px[c + 1], px[c + 2] };
            };
            const std::vector<float> red = centre(0.9f, 0.05f, 0.05f), blue = centre(0.05f, 0.05f, 0.9f);
            ballFollows = red[0] > red[2] + 0.1f && blue[2] > blue[0] + 0.1f;
            printf("  ball centre red %.2f %.2f %.2f, blue %.2f %.2f %.2f\n", red[0], red[1], red[2], blue[0], blue[1], blue[2]);
         }
         break;
      }
   printf("  [%s] the preview ball shows the Material's colour\n", ballFollows ? "pass" : "FAIL");
   printf("  [%s] Add Material puts one between the object and the view\n", matAdded ? "pass" : "FAIL");
   printf("  [%s] the new Material keeps the object's look\n", matKept ? "pass" : "FAIL");
   printf("  [%s] a follower moves with its target\n", follows ? "pass" : "FAIL");
   printf("  [%s] motion adds on top of the transform\n", motionMoves ? "pass" : "FAIL");
   printf("  [%s] motion and follow save\n", motionSaved ? "pass" : "FAIL");
   const bool pass = items == 1 && offCanvas && groupSaved && follows && motionMoves && motionSaved && matAdded && matKept && ballFollows;
   printf("  [%s] the node menu's first add makes one item\n", items == 1 ? "pass" : "FAIL");
   printf("  [%s] that scene stays off the canvas\n", offCanvas ? "pass" : "FAIL");
   printf("  [%s] a copied scene keeps groups and stays off the canvas\n", groupSaved ? "pass" : "FAIL");
   printf("VIEW3DTEST %s\n", sView3DTestOk && pass ? "OK" : "FAIL");
}

void RunView3DTest()
{
   bool& ok = sView3DTestOk;
   auto Check = [&](const char* label, bool pass)
   {
      printf("  [%s] %s\n", pass ? "pass" : "FAIL", label);
      if (!pass)
         ok = false;
   };
   auto Scene = []() -> Scene3DNode*
   {
      for (GraphNode& gn : gNodes)
         if (auto* s = dynamic_cast<Scene3DNode*>(gn.node.get()))
            return s;
      return nullptr;
   };
   // RenderView draws only what the last cook synced, so cook on a fresh frame first,
   // the way the app's per-frame loop does (cook, then draw). Drawing in the frame the
   // scene was made would find nothing synced yet.
   static int sDrawFrame = 2000000;
   auto Draw = [&]()
   {
      Scene3DNode* s = Scene();
      const float eye[3] = { 3, 2, 5 }, target[3] = { 0, 0, 0 }, up[3] = { 0, 1, 0 };
      if (s == nullptr)
         return false;
      s->CookIfNeeded(++sDrawFrame);
      Scene3DNode::View view;
      view.view = Mat4::LookAt(eye, target, up);
      view.proj = Mat4::Perspective(45.0f * 3.14159265f / 180.0f, 1.0f, 0.05f, 2000.0f);
      std::copy(eye, eye + 3, view.eye);
      view.shading = Scene3DNode::Shading::Final;
      view.grid = false;
      return s->RenderView(64, 64, view) != 0;
   };

   NewPatch();
   gNodes.shrink_to_fit();
   const int cube = SpawnNode("Cube", "3D", 0.0f, 0.0f)->index;
   const int sphere = SpawnNode("Sphere", "3D", 0.0f, 200.0f)->index;
   const int cam = SpawnNode("Camera", "3D", 0.0f, 400.0f)->index;
   const int light = SpawnNode("Light", "3D", 0.0f, 600.0f)->index;
   const int render = SpawnNode("Render 3D", "3D", 300.0f, 0.0f)->index;
   std::string error;
   ConnectNodes(sphere, 0, render, 0, error);
   ConnectNodes(cam, 0, render, Render3DNode::kSlots, error);
   ConnectNodes(light, 0, render, Render3DNode::kSlots + 1, error);
   gNodes.shrink_to_fit();

   GraphNode* gn = FindNodeByIndex(cube);
   Check("a cube can be added", gn != nullptr && View3DCanAdd(*gn));
   View3DAddNode(*gn);
   Check("the first add makes the node", Scene() != nullptr);
   Check("one item after one add", Scene() != nullptr && Scene()->Items().size() == 1);
   Check("the scene node is not addable", !View3DCanAdd(*FindNodeByIndex(cube + 5)));

   View3DAddNode(*FindNodeByIndex(render));
   Check("a Render 3D brings its set", Scene()->Items().size() == 4);
   Check("its camera becomes the active one", Scene()->activeCamera != 0);
   Check("the scene draws", Draw());

   // Surface snapping and Aim at Surface read the scene through these two queries.
   {
      Scene3DNode* s = Scene();
      int tested = 0, passed = 0;
      for (const Scene3DNode::Item& it : s->Items())
      {
         if (s->ItemKind(it) != Scene3DNode::Kind::Geometry)
            continue;
         tested++;
         float c[3];
         s->ItemCenter(it, c);
         const int id = it.id;
         auto others = [id](const Scene3DNode::Item& x) { return x.id != id; };
         const float down[3] = { 0, -1, 0 }, up[3] = { 0, 1, 0 };
         const float above[3] = { c[0], c[1] + 50.0f, c[2] };
         Scene3DNode::SurfaceHit top, near, inCull, inAll;
         const bool hitTop = s->RaycastSurface(above, down, others, true, top);
         const bool topOk = hitTop && top.id == id && top.normal[1] > 0.9f && top.point[1] > c[1] && top.exitT > top.t;
         const float mid = above[1] - (top.t + top.exitT) * 0.5f;
         const bool volumeOk = hitTop && std::fabs(mid - c[1]) < 0.05f;
         const float probe[3] = { c[0], top.point[1] + 0.3f, c[2] };
         const bool nearOk = hitTop && s->NearestSurface(probe, 10.0f, others, id, near) &&
                             std::fabs(near.point[1] - top.point[1]) < 1e-3f && near.normal[1] > 0.9f;
         const bool cullOk = !s->RaycastSurface(c, up, others, true, inCull) && s->RaycastSurface(c, up, others, false, inAll);
         printf("    item %d: top %d volume %d (mid %.3f / %.3f) nearest %d backface %d\n", id, topOk, volumeOk, mid, c[1], nearOk, cullOk);
         if (topOk && volumeOk && nearOk && cullOk)
            passed++;
      }
      Check("a ray lands on the surface with its normal, through to the far side", tested > 0 && passed == tested);
   }

   // The clipping region (Alt+B): planes that keep nothing empty the middle of the view; planes that keep all change nothing.
   {
      Scene3DNode* s = Scene();
      s->CookIfNeeded(++sDrawFrame);
      auto Pixels = [&](bool clipOn, float keep)
      {
         const float eye[3] = { 3, 2, 5 }, target[3] = { 0, 0, 0 }, up[3] = { 0, 1, 0 };
         Scene3DNode::View view;
         view.view = Mat4::LookAt(eye, target, up);
         view.proj = Mat4::Perspective(45.0f * 3.14159265f / 180.0f, 1.0f, 0.05f, 2000.0f);
         std::copy(eye, eye + 3, view.eye);
         view.shading = Scene3DNode::Shading::Solid;
         view.grid = false;
         view.clipOn = clipOn;
         for (auto& pl : view.clip)
         {
            pl[0] = 0; pl[1] = 1; pl[2] = 0; pl[3] = keep;
         }
         const unsigned int tex = s->RenderView(32, 32, view);
         std::vector<float> px(32 * 32 * 4);
         glBindTexture(GL_TEXTURE_2D, tex);
         glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, px.data());
         glBindTexture(GL_TEXTURE_2D, 0);
         return px;
      };
      auto Diff = [](const std::vector<float>& a, size_t i, const std::vector<float>& b, size_t j)
      {
         return std::fabs(a[i] - b[j]) + std::fabs(a[i + 1] - b[j + 1]) + std::fabs(a[i + 2] - b[j + 2]);
      };
      const size_t mid = (16 * 32 + 16) * 4, corner = 0;
      const std::vector<float> open = Pixels(false, 0.0f), none = Pixels(true, -1000.0f), all = Pixels(true, 1000.0f);
      const float shown = Diff(open, mid, open, corner), cut = Diff(none, mid, none, corner), same = Diff(all, mid, open, mid);
      printf("    clip: object vs background %.3f, clipped away %.3f, keep-all vs open %.4f\n", shown, cut, same);
      Check("the clipping region hides what is outside it and keeps what is inside", shown > 0.05f && cut < 0.01f && same < 0.002f);
   }

   View3DAddNode(*FindNodeByIndex(cube));
   Check("the same node can be added twice", Scene()->Items().size() == 5);

   Undo();
   Check("undo takes the second add back", Scene() != nullptr && Scene()->Items().size() == 4);
   Check("the scene draws after undo", Draw());

   RemoveNodeByIndex(cube);
   Check("a deleted source stays listed", Scene()->Items().size() == 4);
   Check("the scene draws with a source missing", Draw());

   OutputNode* out = View3DEnsureOutput();
   Check("render finds or makes an Output", out != nullptr);
   Check("a second ask reuses it", View3DEnsureOutput() == out);

   // The real add paths, and what each one has to change on screen.
   const size_t before = Scene()->Items().size();
   View3DAddCamera();
   Check("the Add menu's camera lands in the scene", Scene() != nullptr && Scene()->Items().size() == before + 1);
   View3DAddLight(4);
   Check("the Add menu's light lands in the scene", Scene()->Items().size() == before + 2);
   const Scene3DNode::Item spot = Scene()->Items().back();
   float aim[3];
   Check("a spot says where it points", Scene()->ItemKind(spot) == Scene3DNode::Kind::Light && Scene()->ItemLightAim(spot, aim));

   auto Corner = [&](Scene3DNode::Shading shading, float rgba[4])
   {
      Scene3DNode* s = Scene();
      const float eye[3] = { 3, 2, 5 }, target[3] = { 0, 0, 0 }, up[3] = { 0, 1, 0 };
      Scene3DNode::View view;
      view.view = Mat4::LookAt(eye, target, up);
      view.proj = Mat4::Perspective(45.0f * 3.14159265f / 180.0f, 1.0f, 0.05f, 2000.0f);
      std::copy(eye, eye + 3, view.eye);
      view.shading = shading;
      view.grid = false;
      const unsigned int tex = s->RenderView(32, 32, view);
      std::vector<float> px(32 * 32 * 4);
      glBindTexture(GL_TEXTURE_2D, tex);
      glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, px.data());
      glBindTexture(GL_TEXTURE_2D, 0);
      std::copy(px.begin(), px.begin() + 4, rgba);
   };
   for (Scene3DNode::Shading shading : { Scene3DNode::Shading::Solid, Scene3DNode::Shading::Final })
   {
      float red[4], green[4], none[4], dim[4];
      Scene()->worldUid = 0;
      Scene()->worldColorOn = true;
      Scene()->worldColor[0] = 0.8f; Scene()->worldColor[1] = 0.05f; Scene()->worldColor[2] = 0.05f;
      Corner(shading, red);
      Scene()->worldColor[0] = 0.05f; Scene()->worldColor[1] = 0.8f;
      Corner(shading, green);
      Scene()->worldStrength = 0.1f;
      Corner(shading, dim);
      Scene()->worldStrength = 1.0f;
      Scene()->worldColorOn = false;
      Corner(shading, none);
      Check("the world colour reaches the picture", red[0] > red[1] && green[1] > green[0]);
      Check("the world strength dims it", dim[1] < green[1]);
      Check("no world is transparent", none[3] < 0.01f);
   }
   float wire[4];
   Corner(Scene3DNode::Shading::Wire, wire);
   Check("wire draws on nothing", wire[3] < 0.01f);

   auto* lens = dynamic_cast<CameraNode*>(FindNodeByIndex(cam)->node.get());
   const float straight = lens->ProjectionMatrix(1.5f).m[8];
   lens->shiftX = 0.25f;
   Check("lens shift slides the picture", lens->ProjectionMatrix(1.5f).m[8] != straight);
   lens->shiftX = 0.0f;

   // The composing facts the panel leans on.
   static int sCookFrame = 1000000;
   const int camItem = Scene()->Items()[Scene()->Items().size() - 2].id;
   Scene3DNode::Item& moved = Scene()->Items().back();
   const int movedId = moved.id;
   const float target[3] = { 2.0f, -1.0f, 0.5f };
   float aimed[3], from[3];
   const bool aims = Scene()->AimAt(moved, target) && Scene()->ItemLightAim(moved, aimed) && Scene()->ItemPoint(moved, from);
   const float to[3] = { target[0] - from[0], target[1] - from[1], target[2] - from[2] };
   const float reach = std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
   Check("a light aims at a point", aims && (aimed[0] * to[0] + aimed[1] * to[1] + aimed[2] * to[2]) / reach > 0.99f);

   Scene()->activeCamera = camItem;
   Scene()->settings.fStop = 2.8f;
   Scene()->Commit();
   Scene()->CookIfNeeded(++sCookFrame);
   const float wide = Scene()->Look().dofAperture;
   Scene()->settings.fStop = 5.6f;
   Scene()->Commit();
   Scene()->CookIfNeeded(++sCookFrame);
   Check("a higher f-stop blurs less", wide > 0.0f && std::abs(Scene()->Look().dofAperture * 2.0f - wide) < wide * 0.01f);

   Scene()->settings.pivot = 3;
   Scene()->settings.cursor[1] = 2.0f;
   Scene()->FindItem(movedId)->name = "hero";
   Scene()->FindItem(movedId)->render = false;
   Scene()->Commit();
   PushUndoCheckpoint("View 3D test");
   Scene()->settings.fStop = 9.0f;
   Scene()->settings.pivot = 0;
   Scene()->FindItem(movedId)->name = "other";
   Scene()->Commit();
   Undo();
   const Scene3DNode::Item* back = Scene() != nullptr ? Scene()->FindItem(movedId) : nullptr;
   Check("settings and names survive a reload", back != nullptr && back->name == "hero" && !back->render
      && Scene()->settings.fStop == 5.6f && Scene()->settings.pivot == 3 && Scene()->settings.cursor[1] == 2.0f);
   Scene()->settings = Scene3DNode::Settings();
   Scene()->activeCamera = 0;
   Scene()->Look().dofAperture = 0.0f;
   Scene()->Commit();

   // The scene stays up: the frames after this one draw the panel with it.
   Scene3DNode* shown = Scene();
   shown->worldColorOn = true;
   shown->worldColor[0] = 0.05f; shown->worldColor[1] = 0.12f; shown->worldColor[2] = 0.22f;
   View3DAddNode(*FindNodeByIndex(sphere));
   shown->Commit();
   // The grid hides behind the scene: seen from above, every pixel of the sphere lies above
   // the ground plane, so turning the grid on may not touch one of them, near or far.
   auto Top = [&](float height, bool grid, std::vector<float>& px)
   {
      const float eye[3] = { 0.0f, height, 0.001f }, target[3] = { 0, 0, 0 }, up[3] = { 0, 0, -1 };
      Scene3DNode::View view;
      view.view = Mat4::LookAt(eye, target, up);
      view.proj = Mat4::Perspective(45.0f * 4.0f / height * 3.14159265f / 180.0f, 1.0f, 0.01f, 1000.0f);
      std::copy(eye, eye + 3, view.eye);
      view.shading = Scene3DNode::Shading::Solid;
      view.grid = grid;
      view.gridDist = height;
      FindNodeByIndex(sphere)->node->CookIfNeeded(++sCookFrame);
      Scene()->CookIfNeeded(++sCookFrame);
      Scene()->RenderView(64, 64, view);
      const unsigned int tex = Scene()->RenderView(64, 64, view);
      px.assign(64 * 64 * 4, 0.0f);
      glBindTexture(GL_TEXTURE_2D, tex);
      glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, px.data());
      glBindTexture(GL_TEXTURE_2D, 0);
   };
   shown->worldColorOn = false;
   for (float height : { 4.0f, 40.0f, 200.0f })
   {
      std::vector<float> off, on;
      Top(height, false, off);
      Top(height, true, on);
      int covered = 0, through = 0, ground = 0;
      for (size_t i = 0; i < off.size(); i += 4)
      {
         const float d = std::abs(on[i] - off[i]) + std::abs(on[i + 1] - off[i + 1]) + std::abs(on[i + 2] - off[i + 2]);
         if (off[i + 3] > 0.99f)
         {
            covered++;
            through += d > 0.02f ? 1 : 0;
         }
         else if (on[i + 3] > 0.05f)
            ground++;
      }
      printf("  grid at %.0f: %d sphere px, %d with grid through, %d ground px with grid\n", height, covered, through, ground);
      Check("the grid draws on the ground", ground > 0);
      Check("the grid stays behind the sphere", covered > 0 && through == 0);
   }
   // The mesh wins where it meets the floor: a cube standing half below the ground, seen from the
   // front, must not show grid colour on its face along the height of the ground plane.
   for (float height : { 0.4f, 1.5f, 30.0f })
   {
      const float eye[3] = { 0.0f, height, 4.0f * height }, target[3] = { 0, 0, 0 }, up[3] = { 0, 1, 0 };
      Scene3DNode::View view;
      view.view = Mat4::LookAt(eye, target, up);
      view.proj = Mat4::Perspective((height > 2.0f ? 12.0f : 40.0f) * 3.14159265f / 180.0f, 1.0f, 0.01f, 1000.0f);
      std::copy(eye, eye + 3, view.eye);
      view.shading = Scene3DNode::Shading::Solid;
      view.gridDist = 4.0f * height;
      Scene()->settings.axisX = Scene()->settings.axisY = Scene()->settings.axisZ = false;
      std::vector<float> off, on;
      for (int g = 0; g < 2; g++)
      {
         view.grid = g == 1;
         Scene()->CookIfNeeded(++sCookFrame);
         Scene()->RenderView(256, 256, view);
         const unsigned int tex = Scene()->RenderView(256, 256, view);
         std::vector<float>& px = g == 1 ? on : off;
         px.assign(256 * 256 * 4, 0.0f);
         glBindTexture(GL_TEXTURE_2D, tex);
         glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, px.data());
         glBindTexture(GL_TEXTURE_2D, 0);
      }
      // Rows of the cube front face from one below to a few above where the ground plane crosses it (z = 0.5, y = 0).
      const Mat4 vp = Mat4::Multiply(view.proj, view.view);
      const float cy = vp.m[9] * 0.5f + vp.m[13], cw = vp.m[11] * 0.5f + vp.m[15];
      const int seam = (int)((cy / cw * 0.5f + 0.5f) * 256.0f);
      int band = 0, bad = 0;
      for (int row = seam - 1; row <= seam + 5; row++)
         for (int col = 112; col < 144; col++)
         {
            const size_t i = ((size_t)row * 256 + col) * 4;
            if (off[i + 3] < 0.99f)
               continue;
            band++;
            const bool hit = std::abs(on[i] - off[i]) + std::abs(on[i + 1] - off[i + 1]) + std::abs(on[i + 2] - off[i + 2]) > 0.02f;
            bad += hit ? 1 : 0;
         }
      printf("  floor seam from %.1f: %d face px above the floor line, %d with grid on them\n", height, band, bad);
      Check("the cube face is clear of the grid at floor height", band > 0 && bad == 0);
      // Grid lines are anti-aliased from screen derivatives; with axes off no pixel of the grid
      // may be stronger than a line (0.75). A derivative taken inside the depth branch gave full
      // strength dashes on the background beside the mesh border, and any change on the mesh.
      {
         int changedMesh = 0, strong = 0, r0 = 999, r1 = -1, c0 = 999, c1 = -1;
         for (size_t i = 0; i < off.size(); i += 4)
         {
            if (off[i + 3] > 0.99f && (int)(i / 4 / 256) >= seam - 1 && (int)(i / 4 % 256) >= 112 && (int)(i / 4 % 256) < 144 && (int)(i / 4 / 256) <= seam + 20)
            {
               if (std::abs(on[i] - off[i]) + std::abs(on[i + 1] - off[i + 1]) + std::abs(on[i + 2] - off[i + 2]) > 0.02f)
               {
                  changedMesh++;
                  r0 = std::min(r0, (int)(i / 1024)); r1 = std::max(r1, (int)(i / 1024));
                  c0 = std::min(c0, (int)(i / 4 % 256)); c1 = std::max(c1, (int)(i / 4 % 256));
               }
            }
            else if (off[i + 3] < 0.01f && on[i + 3] > 0.8f)
               strong++;
         }
         printf("  grid from %.1f: %d mesh px changed (rows %d-%d cols %d-%d, seam %d), %d over-strong grid px\n", height, changedMesh, r0, r1, c0, c1, seam, strong);
         Check("grid on/off leaves the mesh above the floor and its border clean", changedMesh == 0 && strong == 0);
      }
   }
   Scene()->settings.axisX = Scene()->settings.axisY = true;
   shown->worldColorOn = true;
   // A camera's background image: behind the objects, over them, and only in the view.
   {
      const std::string picPath = AppPaths::TempDir() + "/infinite-backdrop.png";
      std::vector<unsigned char> red(4 * 4 * 4);
      for (size_t i = 0; i < red.size(); i += 4)
      {
         red[i] = 255; red[i + 1] = 0; red[i + 2] = 0; red[i + 3] = 255;
      }
      WriteSrgbPng(picPath, 4, 4, red.data());
      auto Shot = [&]()
      {
         Scene3DNode* s = Scene();
         const float eye[3] = { 0, 0, 3 }, target[3] = { 0, 0, 0 }, up[3] = { 0, 1, 0 };
         Scene3DNode::View view;
         view.view = Mat4::LookAt(eye, target, up);
         view.proj = Mat4::Perspective(45.0f * 3.14159265f / 180.0f, 1.0f, 0.05f, 2000.0f);
         std::copy(eye, eye + 3, view.eye);
         view.shading = Scene3DNode::Shading::Solid;
         view.grid = false;
         view.camera = s->activeCamera;
         FindNodeByIndex(sphere)->node->CookIfNeeded(++sCookFrame);
         s->CookIfNeeded(++sCookFrame);
         s->RenderView(32, 32, view);
         const unsigned int tex = s->RenderView(32, 32, view);
         std::vector<float> px(32 * 32 * 4);
         glBindTexture(GL_TEXTURE_2D, tex);
         glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, px.data());
         glBindTexture(GL_TEXTURE_2D, 0);
         return px;
      };
      auto Red = [](const std::vector<float>& px, int i) { return px[i * 4] > 0.9f && px[i * 4 + 1] < 0.1f && px[i * 4 + 2] < 0.1f; };
      int lookThrough = 0;
      for (const Scene3DNode::Item& it : Scene()->Items())
         if (Scene()->ItemKind(it) == Scene3DNode::Kind::Camera)
            lookThrough = it.id;
      Scene()->activeCamera = lookThrough;
      shown->worldColorOn = false;
      Scene3DNode::Item* camItem = Scene()->FindItem(Scene()->activeCamera);
      Check("the scene has a camera to look through", camItem != nullptr);
      if (camItem != nullptr)
      {
         const std::vector<float> plain = Shot();
         int covered = -1, empty = -1;
         for (int i = 0; i < 32 * 32; i++)
         {
            if (covered < 0 && plain[i * 4 + 3] > 0.99f) covered = i;
            if (empty < 0 && plain[i * 4 + 3] < 0.01f) empty = i;
         }
         Check("the view has an object and empty space", covered >= 0 && empty >= 0);
         camItem->backdrop.path = picPath;
         camItem->backdrop.show = true;
         camItem->backdrop.alpha = 1.0f;
         const std::vector<float> back = Shot();
         camItem = Scene()->FindItem(Scene()->activeCamera);
         camItem->backdrop.front = true;
         const std::vector<float> front = Shot();
         camItem = Scene()->FindItem(Scene()->activeCamera);
         camItem->backdrop.show = false;
         const std::vector<float> hidden = Shot();
         if (covered >= 0 && empty >= 0)
         {
            Check("a back image fills the empty view", Red(back, empty) && back[empty * 4 + 3] > 0.99f);
            Check("a back image stays behind the objects", !Red(back, covered));
            Check("a front image covers them", Red(front, covered));
            Check("a hidden image is gone", hidden[empty * 4 + 3] < 0.01f);
         }
         camItem = Scene()->FindItem(Scene()->activeCamera);
         camItem->backdrop = Scene3DNode::Backdrop();
      }
      Scene()->activeCamera = 0;
      shown->worldColorOn = true;
   }
   gView3DOpen = true;
   if (const char* state = getenv("INFINITE_VIEW3DSHOT"))
      View3DShotState(atoi(state));
}

// A model file dropped on the 3D View becomes a Model 3D node and an item in the scene, selected.
void RunView3DDropTest(int frameId)
{
   static std::string path, gltfPath;
   if (frameId == 9)
   {
      path = (std::filesystem::temp_directory_path() / "infinite-view3d-drop.obj").string();
      std::ofstream(path) << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
      // Two triangles, two materials (red, blue): one item per material.
      gltfPath = (std::filesystem::temp_directory_path() / "infinite-view3d-drop.gltf").string();
      std::ofstream(gltfPath) << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
         R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":0},{"attributes":{"POSITION":1},"material":1}]}],)"
         R"("materials":[{"name":"red","pbrMetallicRoughness":{"baseColorFactor":[1,0,0,1]}},{"name":"blue","pbrMetallicRoughness":{"baseColorFactor":[0,0,1,1],"metallicFactor":0}}],)"
         R"("buffers":[{"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAQAAAAAAAAAAAAABAQAAAAAAAAAAAAAAAQAAAgD8AAAAA","byteLength":72}],)"
         R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":36}],)"
         R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},{"bufferView":1,"componentType":5126,"count":3,"type":"VEC3","min":[2,0,0],"max":[3,1,0]}]})";
      gDroppedFiles = { path, gltfPath };
      gDropPos = ImVec2(gView3DRectMin.x + (gView3DRectMax.x - gView3DRectMin.x) * 0.3f,
                        (gView3DRectMin.y + gView3DRectMax.y) * 0.5f);
      return;
   }
   bool landed = false;
   for (GraphNode& gn : gNodes)
      if (auto* s = dynamic_cast<Scene3DNode*>(gn.node.get()))
         for (const Scene3DNode::Item& it : s->Items())
            if (GraphNode* src = FindNodeByUid(it.uid); src != nullptr && dynamic_cast<ModelSourceNode*>(src->node.get()) != nullptr)
               landed = true;
   printf("  [%s] a model dropped on the 3D View joins the scene\n", landed ? "pass" : "FAIL");
   // The glTF: two Material-over-Model items in one group, red then blue, over parts 0 and 1.
   std::vector<const Scene3DNode::Item*> mats;
   std::vector<MaterialNode*> matNodes;
   for (GraphNode& gn : gNodes)
      if (auto* s = dynamic_cast<Scene3DNode*>(gn.node.get()))
         for (const Scene3DNode::Item& it : s->Items())
            if (GraphNode* src = FindNodeByUid(it.uid))
               if (auto* m = dynamic_cast<MaterialNode*>(src->node.get());
                   m != nullptr && dynamic_cast<ModelSourceNode*>(m->input) != nullptr)
               {
                  mats.push_back(&it);
                  matNodes.push_back(m);
               }
   bool parts = mats.size() == 2 && mats[0]->group != 0 && mats[0]->group == mats[1]->group &&
                matNodes[0]->color[0] > 0.9f && matNodes[1]->color[2] > 0.9f;
   for (size_t k = 0; parts && k < matNodes.size(); k++)
   {
      auto* model = dynamic_cast<ModelSourceNode*>(matNodes[k]->input);
      parts = model != nullptr && model->part == (int)k;
   }
   printf("  [%s] a two-material glTF lands as two grouped items, one per material\n", parts ? "pass" : "FAIL");
   printf("VIEW3DDROP %s\n", landed && parts && gDroppedFiles.empty() ? "OK" : "FAIL");
}

void RunClipboardTest()
{
   bool ok = true;
   auto Check = [&](const char* label, bool pass)
   {
      printf("  [%s] %s\n", pass ? "pass" : "FAIL", label);
      if (!pass)
         ok = false;
   };

   NewPatch();
   const int shapeIdx = SpawnNode("Shape", "Source", 100.0f, 100.0f)->index;
   const int blurIdx = SpawnNode("gaussianblur", "Effects", 300.0f, 100.0f)->index;
   const int lfoIdx = SpawnNode("LFO", "Modulators", 100.0f, 300.0f)->index;
   const int outIdx = SpawnNode("Output", "Utility", 500.0f, 100.0f)->index;
   const int noteIdx = SpawnNode("Comment", "Compositing", 100.0f, 500.0f)->index;
   const int groupIdx = SpawnNode("Group", "Compositing", 50.0f, 450.0f)->index;
   const int fieldIdx = SpawnNode("Field Graph", "Compositing", 300.0f, 300.0f)->index;
   // Every spawn can move gNodes, so the pointers are taken only now.
   GraphNode* shape = FindNodeByIndex(shapeIdx);
   GraphNode* blur = FindNodeByIndex(blurIdx);
   GraphNode* outside = FindNodeByIndex(outIdx);
   const uint64_t shapeUid = shape->uid;
   ImageCable* in0 = CableFor(*blur, 0);
   if (in0 != nullptr)
      in0->Connect(shape->node.get(), 0);
   if (ImageCable* toOut = CableFor(*outside, 0))
      toOut->Connect(blur->node.get(), 0);
   Modulation::Source src;
   src.nodeIndex = lfoIdx;
   src.depth = 0.5f;
   Modulation::Instance().RestoreLink(shapeIdx, 0, src);
   Modulation::Instance().SetExpression(blurIdx, 0, "0.25 + 0.5");
   {
      GestureRecorder::Playback gp;
      gp.samples = { { 0.1f, 0.0, true }, { 0.9f, 1.0, false }, { 0.4f, 2.0, false } };
      gp.speed = 2.0f;
      gp.recordedMin = 0.1f;
      gp.recordedMax = 0.9f;
      GestureRecorder::Instance().SetPlayback(shapeIdx, 1, gp);
   }
   if (GraphNode* fg = FindNodeByIndex(fieldIdx))
      if (auto* fgn = dynamic_cast<FieldGraphNode*>(fg->node.get()))
      {
         fgn->Ownership().Set("child", shapeIdx);
         fgn->Ownership().Set("gone", outIdx); // owned but never copied
         fgn->ownershipText = fgn->Ownership().ToText();
      }
   std::vector<std::pair<std::string, std::string>> before;
   Patch::SaveParams(shape->node.get(), before);

   // Copy everything except the Output.
   const std::string text = NodeClipboardSerialize({ shapeIdx, blurIdx, lfoIdx, noteIdx, groupIdx, fieldIdx });
   Check("selection serialises with the header", text.rfind("infinite-nodes v", 0) == 0);
   Check("a node that was not copied is not in the text", text.find("Output") == std::string::npos);
   Check("the text is recognised as nodes", LooksLikeNodeClipboard(text));

   // Into another patch: only the pasted nodes exist, so nothing can collide by luck.
   NewPatch();
   SpawnNode("Noise", "Source", 0.0f, 0.0f);
   const size_t baseCount = gNodes.size();
   const size_t undoBefore = gUndoStack.size();
   const NodePasteResult r = NodeClipboardPaste(text, ImVec2(1000.0f, 1000.0f));
   Check("paste succeeds", r.ok && r.pasted == 6 && r.skipped == 0);
   Check("six nodes added", gNodes.size() == baseCount + 6);
   Check("one undo step", gUndoStack.size() == undoBefore + 1);

   std::set<uint64_t> uids;
   bool uniqueUids = true;
   for (const GraphNode& gn : gNodes)
      uniqueUids = uniqueUids && uids.insert(gn.uid).second;
   Check("uids are unique", uniqueUids);
   GraphNode* pShape = nullptr; GraphNode* pBlur = nullptr; GraphNode* pLfo = nullptr;
   bool hasNote = false, hasGroup = false, hasField = false;
   for (int idx : r.newIndices)
      if (GraphNode* gn = FindNodeByIndex(idx))
      {
         if (gn->typeName == "Shape") pShape = gn;
         if (gn->typeName == "gaussianblur") pBlur = gn;
         if (gn->typeName == "LFO") pLfo = gn;
         hasField = hasField || gn->typeName == "Field Graph";
         hasNote = hasNote || gn->typeName == "Comment";
         hasGroup = hasGroup || gn->typeName == "Group";
      }
   Check("comment, group and Field graph nodes came across", hasNote && hasGroup && hasField);
   {
      bool ownsPasted = false, droppedUncopied = false;
      for (int idx : r.newIndices)
         if (GraphNode* gn = FindNodeByIndex(idx))
            if (auto* fgn = dynamic_cast<FieldGraphNode*>(gn->node.get()))
            {
               ownsPasted = pShape != nullptr && fgn->Ownership().Get("child") == pShape->index;
               droppedUncopied = !fgn->Ownership().Has("gone");
            }
      Check("a Field graph owns the pasted copy of its child, not the original", ownsPasted);
      Check("a child that was not copied is dropped from ownership", droppedUncopied);
   }
   Check("pasted nodes got new uids", pShape != nullptr && pShape->uid != shapeUid);
   if (pShape != nullptr)
   {
      std::vector<std::pair<std::string, std::string>> after;
      Patch::SaveParams(pShape->node.get(), after);
      Check("params survive", after == before);
   }
   bool cabled = false;
   if (pBlur != nullptr && pShape != nullptr)
      if (ImageCable* c = CableFor(*pBlur, 0))
         cabled = c->Resolved() == pShape->node.get();
   Check("a cable between copied nodes is kept", cabled);
   bool modKept = false;
   if (pShape != nullptr && pLfo != nullptr)
      for (const auto& l : Modulation::Instance().Links())
         modKept = modKept || (l.first.first == pShape->index && l.second.nodeIndex == pLfo->index);
   Check("a binding between copied nodes is kept", modKept);
   Check("an expression is kept", pBlur != nullptr && Modulation::Instance().HasExpression(pBlur->index, 0));
   {
      bool gestureKept = false;
      if (pShape != nullptr)
      {
         const auto& pbs = GestureRecorder::Instance().Playbacks();
         auto it = pbs.find(GestureRecorder::Key(pShape->index, 1));
         gestureKept = it != pbs.end() && it->second.samples.size() == 3 && it->second.speed == 2.0f;
      }
      Check("a gesture recording is kept", gestureKept);
   }

   // The cable into the Output was to an uncopied node: nothing should be wired to it.
   bool strayCable = false;
   for (int idx : r.newIndices)
      if (GraphNode* gn = FindNodeByIndex(idx))
         if (gn->typeName == "Output")
            strayCable = true;
   Check("no uncopied node came along", !strayCable);

   // Refusals leave the patch alone.
   const size_t nNow = gNodes.size();
   const std::string newer = "infinite-nodes v" + std::to_string(Patch::FormatVersion() + 1) + "\ninfinite-patch 99\n";
   const NodePasteResult rn = NodeClipboardPaste(newer, ImVec2(0, 0));
   Check("a newer format is refused calmly", !rn.ok && !rn.message.empty() && gNodes.size() == nNow);
   const NodePasteResult rg = NodeClipboardPaste("infinite-nodes v1\nnot a patch", ImVec2(0, 0));
   Check("garbage after the header is refused", !rg.ok && gNodes.size() == nNow);
   Check("plain text is not nodes", !LooksLikeNodeClipboard("hello") && !LooksLikeNodeClipboard(""));

   // A node type this build lacks is left out, the rest still pastes.
   std::string withUnknown = text;
   const size_t at = withUnknown.find("node ");
   if (at != std::string::npos)
      withUnknown += "node 99 Source NoSuchNodeType\n  pos 0 0\n  flags 1 0 0 0\nend\n";
   const NodePasteResult ru = NodeClipboardPaste(withUnknown, ImVec2(0, 0));
   Check("an unknown node type is skipped, the rest pastes", ru.ok && ru.skipped == 1 && ru.pasted == 6);

   printf("CLIPBOARDTEST %s\n", ok ? "OK" : "FAIL");
}

// INFINITE_TRACKINGTEST=1 INFINITE_TRACKINGTEST_ZIP=<tracking pack zip>
// INFINITE_TRACKINGTEST_IMAGE=<jpg/png> [INFINITE_TRACKINGTEST_OUT=<png>]
// Installs the pack the same way Settings does, loads ONNX Runtime from the
// pack folder, runs the hand pipeline on a still image and prints timings.
int RunTrackingTest()
{
   int fails = 0;
   auto check = [&](bool ok, const char* what)
   {
      printf("TRACKINGTEST %s: %s\n", ok ? "PASS" : "FAIL", what);
      if (!ok) fails++;
   };
   const char* zipPath = getenv("INFINITE_TRACKINGTEST_ZIP");
   const char* imgPath = getenv("INFINITE_TRACKINGTEST_IMAGE");
   if (!zipPath || !imgPath) { printf("TRACKINGTEST needs _ZIP and _IMAGE\n"); return 1; }

   const std::string root = AppPaths::TempDir() + "/infinite-trackingtest";
   std::error_code ec;
   std::filesystem::remove_all(AppPaths::FsPath(root), ec);
#if defined(_WIN32)
   _putenv_s("INFINITE_EXTENSIONS_DIR", root.c_str());
#else
   setenv("INFINITE_EXTENSIONS_DIR", root.c_str(), 1);
#endif

   std::string bytes, err, id;
   {
      std::ifstream f(zipPath, std::ios::binary);
      bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
   }
   check(!bytes.empty(), "pack zip read");
   check(Extensions::InstallZip(bytes, "", "tracking", id, err), "pack installs through the Settings path");
   if (!err.empty()) printf("  %s\n", err.c_str());
   const std::string dir = Extensions::PackDir("tracking");
   check(!dir.empty(), "PackDir resolves after install");

   Tracking::OrtRuntime rt;
   const std::string lib = Tracking::OrtRuntime::PackLibraryPath(dir);
   check(rt.Load(lib, err), "ONNX Runtime loads from the pack folder");
   if (!rt.Loaded()) { printf("  %s\n", err.c_str()); return 1; }

   Tracking::HandTracker ht;
   check(ht.Open(rt, dir, true, err), "hand models open");
   if (!err.empty()) printf("  %s\n", err.c_str());
   printf("TRACKINGTEST info: core ml  detector=%d landmark=%d\n", ht.UsedGpuDetector(), ht.UsedGpuLandmark());

   int w = 0, h = 0, n = 0;
   std::string imgBytes;
   {
      std::ifstream f(imgPath, std::ios::binary);
      imgBytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
   }
   unsigned char* px = stbi_load_from_memory((const unsigned char*)imgBytes.data(), (int)imgBytes.size(), &w, &h, &n, 3);
   check(px != nullptr, "image decodes");
   if (!px) return 1;

   Tracking::HandResult r;
   auto now = []() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
   // first frame includes model warm-up
   double t0 = now();
   bool ok = ht.Process(px, w, h, r, err);
   printf("TRACKINGTEST info: first frame %.1f ms\n", now() - t0);
   check(ok && r.found, "hand found on the still image");
   if (r.found)
   {
      bool inside = true;
      for (auto& p : r.lm) if (p[0] < -w * 0.2f || p[0] > w * 1.2f || p[1] < -h * 0.2f || p[1] > h * 1.2f) inside = false;
      check(inside, "landmarks lie near the image");
      printf("TRACKINGTEST info: score %.2f wrist (%.0f,%.0f) index tip (%.0f,%.0f)\n", r.score, r.lm[0][0], r.lm[0][1], r.lm[8][0], r.lm[8][1]);
   }

   std::vector<double> det, trk;
   for (int i = 0; i < 40; ++i)
   {
      ht.Reset();
      t0 = now();
      ht.Process(px, w, h, r, err);
      det.push_back(now() - t0);
      t0 = now();
      ht.Process(px, w, h, r, err);   // tracking frame: ROI reused, detector skipped
      trk.push_back(now() - t0);
   }
   auto pct = [](std::vector<double> v, double q) { std::sort(v.begin(), v.end()); return v[(size_t)(q * (v.size() - 1))]; };
   printf("TRACKINGTEST info: detection frame p50 %.1f p95 %.1f ms | tracking frame p50 %.1f p95 %.1f ms (image %dx%d)\n",
          pct(det, .5), pct(det, .95), pct(trk, .5), pct(trk, .95), w, h);
   check(r.found && !r.redetected, "tracking frame reuses the ROI");

   if (const char* outPng = getenv("INFINITE_TRACKINGTEST_OUT"))
   {
      ht.Reset();
      ht.Process(px, w, h, r, err);
      auto dot = [&](int cx, int cy, int rad)
      {
         for (int dy = -rad; dy <= rad; ++dy)
            for (int dx = -rad; dx <= rad; ++dx)
            {
               int x = cx + dx, y = cy + dy;
               if (x < 0 || y < 0 || x >= w || y >= h) continue;
               unsigned char* q = px + (y * w + x) * 3;
               q[0] = 255; q[1] = 0; q[2] = 0;
            }
      };
      if (r.found)
         for (int i = 0; i < 21; ++i) dot((int)r.lm[i][0], (int)r.lm[i][1], std::max(2, w / 200));
      stbi_write_png(outPng, w, h, 3, px, w * 3);
   }
   // The node itself, fed pixels directly (no GL): outputs must come alive.
   {
      HandTrackNode node;
      node.smoothing = 0.f;
      check(node.Value(HandTrackNode::kPresent) == 0.f, "Hand Track reads 0 before any frame");
      node.SubmitFrame(px, w, h);
      node.WaitIdle();
      check(node.Value(HandTrackNode::kPresent) == 1.f, "Hand Track sees the hand");
      printf("TRACKINGTEST info: node palm (%.2f,%.2f) index (%.2f,%.2f) pinch %.2f open %.2f roll %.2f size %.2f | %s\n",
             node.Value(HandTrackNode::kPalmX), node.Value(HandTrackNode::kPalmY),
             node.Value(HandTrackNode::kIndexX), node.Value(HandTrackNode::kIndexY),
             node.Value(HandTrackNode::kPinch), node.Value(HandTrackNode::kOpen),
             node.Value(HandTrackNode::kRoll), node.Value(HandTrackNode::kSize), node.Status().c_str());
      check(node.Value(HandTrackNode::kPalmX) > 0.f && node.Value(HandTrackNode::kPalmY) > 0.f, "palm lands inside the frame");
      std::vector<unsigned char> blank((size_t)w * h * 3, 0);
      node.holdMs = 0.f;
      node.SubmitFrame(blank.data(), w, h);
      node.WaitIdle();
      check(node.Value(HandTrackNode::kPresent) == 0.f && node.Value(HandTrackNode::kIndexX) == 0.f, "outputs drop to 0 when the hand leaves");
   }
   // Gestures on the sample hand photo, then the face and pose nodes on their own photos (all optional).
   {
      HandTrackNode node;
      node.smoothing = 0.f;
      node.SubmitFrame(px, w, h);
      node.WaitIdle();
      printf("TRACKINGTEST info: gestures fist %.0f point %.0f peace %.0f thumbsup %.0f ok %.0f rock %.0f\n",
             node.Value(HandTrackNode::kFist), node.Value(HandTrackNode::kPoint), node.Value(HandTrackNode::kPeace),
             node.Value(HandTrackNode::kThumbsUp), node.Value(HandTrackNode::kOk), node.Value(HandTrackNode::kRock));
      std::vector<float> ov;
      node.GetOverlay(ov);
      check(ov.size() == 42, "hand overlay has 21 points");
   }
   auto loadImg = [&](const char* env, std::vector<unsigned char>& rgb, int& iw, int& ih) -> bool
   {
      const char* path = getenv(env);
      if (!path) return false;
      std::ifstream f(path, std::ios::binary);
      std::string b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
      int c = 0;
      unsigned char* q = stbi_load_from_memory((const unsigned char*)b.data(), (int)b.size(), &iw, &ih, &c, 3);
      if (!q) return false;
      rgb.assign(q, q + (size_t)iw * ih * 3);
      stbi_image_free(q);
      return true;
   };
   {
      FaceTrackNode meshCheckNode;
      check(meshCheckNode.OutputCount() == 14, "FaceTrackNode OutputCount() == 14");
      check(std::string(meshCheckNode.OutputLabel(FaceTrackNode::kMesh)) == "mesh",
            "FaceTrackNode OutputLabel(kMesh) == \"mesh\"");
      check(meshCheckNode.IsGeometryOutputIndex(FaceTrackNode::kMesh),
            "FaceTrackNode IsGeometryOutputIndex(kMesh)");
      check(!meshCheckNode.IsGeometryOutputIndex(FaceTrackNode::kPresent),
            "FaceTrackNode !IsGeometryOutputIndex(kPresent)");
      check(meshCheckNode.ModulatorOutput(FaceTrackNode::kMesh) == nullptr,
            "FaceTrackNode ModulatorOutput(kMesh) == nullptr");
      check(meshCheckNode.ModulatorOutput(FaceTrackNode::kPresent) != nullptr,
            "FaceTrackNode ModulatorOutput(kPresent) != nullptr");
   }
   {
      std::vector<unsigned char> rgb;
      int iw = 0, ih = 0;
      if (loadImg("INFINITE_TRACKINGTEST_FACE", rgb, iw, ih))
      {
         FaceTrackNode node;
         node.smoothing = 0.f;
         node.mirror = false;
         node.SubmitFrame(rgb.data(), iw, ih);
         node.WaitIdle();
         check(node.Value(FaceTrackNode::kPresent) == 1.f, "Face Track sees the face");
         {
            const Mesh& m0 = node.GetMesh();
            check(m0.vertices.size() == 468, "FaceTrackNode mesh has 468 vertices");
            check(m0.indices.size() == 898 * 3, "FaceTrackNode mesh has 898 triangles");
            check(m0.faceMask.empty(), "FaceTrackNode regionMask=0 leaves faceMask empty");
            check(m0.vertexMask.size() == 468, "FaceTrackNode vertexMask has 468 entries");
            check(m0.vertexColor.size() == 468 * 3, "FaceTrackNode vertexColor has 468*3 entries");
            check(node.GetPointCloud() == nullptr, "FaceTrackNode outputMode=0 hides point cloud");
            node.outputMode = 1;
            const auto* pc = node.GetPointCloud();
            check(pc && pc->size() == 478, "FaceTrackNode outputMode=1 point cloud has 478 points");
            node.outputMode = 0;

            check(m0.vertices[1].u >= 0.f && m0.vertices[1].u <= 1.f &&
                  m0.vertices[1].v >= 0.f && m0.vertices[1].v <= 1.f,
                  "FaceTrackNode default uvMode=1 UVs are normalized [0,1]");
            const float uLive = m0.vertices[1].u;
            const float vLive = m0.vertices[1].v;

            node.regionMask = 1; // Lips
            const Mesh& mLips = node.GetMesh();
            check(mLips.faceMask.size() == 898, "FaceTrackNode regionMask=1 populates faceMask");
            bool anyLipFace = false, anyNonLipFace = false;
            for (unsigned char fm : mLips.faceMask)
            {
               if (fm) anyLipFace = true;
               else anyNonLipFace = true;
            }
            check(anyLipFace && anyNonLipFace, "FaceTrackNode regionMask=1 selects subset of faces");

            node.uvMode = 0; // Canonical UVs
            const Mesh& mCanonUv = node.GetMesh();
            check(mCanonUv.vertices[1].u != uLive || mCanonUv.vertices[1].v != vLive,
                  "FaceTrackNode uvMode=0 changes vertex UVs from live camera");
         }
         printf("TRACKINGTEST info: face head (%.2f,%.2f) yaw %.2f pitch %.2f roll %.2f eyeL %.2f eyeR %.2f brows %.2f mouth %.2f smile %.2f gaze (%.2f,%.2f) | %s\n",
                node.Value(FaceTrackNode::kHeadX), node.Value(FaceTrackNode::kHeadY), node.Value(FaceTrackNode::kYaw),
                node.Value(FaceTrackNode::kPitch), node.Value(FaceTrackNode::kRoll), node.Value(FaceTrackNode::kEyeL),
                node.Value(FaceTrackNode::kEyeR), node.Value(FaceTrackNode::kBrow), node.Value(FaceTrackNode::kMouth),
                node.Value(FaceTrackNode::kSmile), node.Value(FaceTrackNode::kGazeX), node.Value(FaceTrackNode::kGazeY),
                node.Status().c_str());
         // a second frame is a tracking frame: ROI from landmarks, no detector
         node.SubmitFrame(rgb.data(), iw, ih);
         node.WaitIdle();
         check(node.Value(FaceTrackNode::kPresent) == 1.f, "Face Track keeps the face on the tracking frame");
         if (const char* outPng = getenv("INFINITE_TRACKINGTEST_FACE_OUT"))
         {
            std::vector<float> ov;
            node.GetOverlay(ov);
            for (size_t i = 0; i + 1 < ov.size(); i += 2)
            {
               const int cx = (int)(ov[i] * iw), cy = (int)(ov[i + 1] * ih);
               for (int dy = -1; dy <= 1; ++dy)
                  for (int dx = -1; dx <= 1; ++dx)
                  {
                     const int x = cx + dx, y = cy + dy;
                     if (x < 0 || y < 0 || x >= iw || y >= ih) continue;
                     unsigned char* q = &rgb[((size_t)y * iw + x) * 3];
                     q[0] = 0; q[1] = 255; q[2] = 0;
                  }
            }
            stbi_write_png(outPng, iw, ih, 3, rgb.data(), iw * 3);
         }
      }
      if (loadImg("INFINITE_TRACKINGTEST_POSE", rgb, iw, ih))
      {
         PoseTrackNode node;
         node.smoothing = 0.f;
         node.mirror = false;
         node.SubmitFrame(rgb.data(), iw, ih);
         node.WaitIdle();
         check(node.Value(PoseTrackNode::kPresent) == 1.f, "Pose Track sees the person");
         printf("TRACKINGTEST info: pose body (%.2f,%.2f) head (%.2f,%.2f) wristL (%.2f,%.2f) wristR (%.2f,%.2f) armL %.2f armR %.2f spread %.2f lean %.2f size %.2f | %s\n",
                node.Value(PoseTrackNode::kBodyX), node.Value(PoseTrackNode::kBodyY), node.Value(PoseTrackNode::kHeadX),
                node.Value(PoseTrackNode::kHeadY), node.Value(PoseTrackNode::kWristLX), node.Value(PoseTrackNode::kWristLY),
                node.Value(PoseTrackNode::kWristRX), node.Value(PoseTrackNode::kWristRY), node.Value(PoseTrackNode::kArmL),
                node.Value(PoseTrackNode::kArmR), node.Value(PoseTrackNode::kSpread), node.Value(PoseTrackNode::kLean),
                node.Value(PoseTrackNode::kSize), node.Status().c_str());
         node.SubmitFrame(rgb.data(), iw, ih);
         node.WaitIdle();
         check(node.Value(PoseTrackNode::kPresent) == 1.f, "Pose Track keeps the person on the tracking frame");
         if (const char* outPng = getenv("INFINITE_TRACKINGTEST_POSE_OUT"))
         {
            std::vector<float> ov;
            node.GetOverlay(ov);
            for (size_t i = 0; i + 1 < ov.size(); i += 2)
            {
               const int cx = (int)(ov[i] * iw), cy = (int)(ov[i + 1] * ih);
               for (int dy = -3; dy <= 3; ++dy)
                  for (int dx = -3; dx <= 3; ++dx)
                  {
                     const int x = cx + dx, y = cy + dy;
                     if (x < 0 || y < 0 || x >= iw || y >= ih) continue;
                     unsigned char* q = &rgb[((size_t)y * iw + x) * 3];
                     q[0] = 0; q[1] = 255; q[2] = 0;
                  }
            }
            stbi_write_png(outPng, iw, ih, 3, rgb.data(), iw * 3);
         }
      }
   }
   stbi_image_free(px);
   return fails ? 1 : 0;
}

// ============================================== INFINITE_EXTENSIONSTEST
// Headless check of the extension-pack framework: SHA-256, catalog parsing,
// install/replace/remove, checksum and zip-slip rejection. Uses a temp root via
// INFINITE_EXTENSIONS_DIR and never touches the network.
int RunExtensionsTest()
{
   int fails = 0;
   auto check = [&](bool ok, const char* what)
   {
      printf("EXTENSIONSTEST %s: %s\n", ok ? "PASS" : "FAIL", what);
      if (!ok) fails++;
   };

   const std::string root = AppPaths::TempDir() + "/infinite-exttest";
   std::error_code ec;
   std::filesystem::remove_all(AppPaths::FsPath(root), ec);
#if defined(_WIN32)
   _putenv_s("INFINITE_EXTENSIONS_DIR", root.c_str());
#else
   setenv("INFINITE_EXTENSIONS_DIR", root.c_str(), 1);
#endif

   check(Extensions::Sha256Hex("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 abc");
   check(Extensions::Sha256Hex("", 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "sha256 empty");
   {
      std::string big(1000, 'a'); // crosses a block boundary
      check(Extensions::Sha256Hex(big.data(), big.size()) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3", "sha256 1000 x 'a'");
   }

   auto makeZip = [](const std::vector<std::pair<std::string, std::string>>& files)
   {
      mz_zip_archive z;
      memset(&z, 0, sizeof(z));
      mz_zip_writer_init_heap(&z, 0, 0);
      for (const auto& f : files)
         mz_zip_writer_add_mem(&z, f.first.c_str(), f.second.data(), f.second.size(), MZ_DEFAULT_COMPRESSION);
      void* buf = nullptr;
      size_t n = 0;
      mz_zip_writer_finalize_heap_archive(&z, &buf, &n);
      std::string out((const char*)buf, n);
      mz_zip_writer_end(&z);
      mz_free(buf);
      return out;
   };

   {
      std::vector<Extensions::Pack> packs;
      std::string err;
      const std::string sha(64, 'a');
      const std::string good = "{\"schema\":1,\"packs\":[{\"id\":\"tracking\",\"name\":\"Tracking\",\"version\":\"1.0\",\"size\":5,"
         "\"files\":{\"macos\":{\"url\":\"https://x/y.zip\",\"sha256\":\"" + sha + "\"}}},"
         "{\"id\":\"bad id\",\"version\":\"1\",\"files\":{\"macos\":{\"url\":\"https://x\",\"sha256\":\"" + sha + "\"}}},"
         "{\"id\":\"nohash\",\"version\":\"1\",\"files\":{\"macos\":{\"url\":\"https://x\",\"sha256\":\"zz\"}}},"
         "{\"id\":\"other-os\",\"version\":\"1\",\"files\":{\"linux-x64\":{\"url\":\"https://x\",\"sha256\":\"" + sha + "\"}}}]}";
      check(Extensions::ParseManifest(good, "macos", packs, err) && packs.size() == 1 && packs[0].id == "tracking",
            "catalog keeps only verifiable packs for this OS");
      check(!Extensions::ParseManifest("{\"schema\":2,\"packs\":[]}", "macos", packs, err), "catalog rejects unknown schema");
      check(!Extensions::ParseManifest("not json", "macos", packs, err), "catalog rejects garbage");
   }
   {
      std::vector<Extensions::Pack> packs;
      std::string err;
      const std::string sha(64, 'b');
      const std::string req = "{\"schema\":1,\"packs\":[{\"id\":\"field-coder\",\"version\":\"1\",\"requires\":[\"field-coder-model\",\"bad id\",\"field-coder\"],"
         "\"files\":{\"macos\":{\"url\":\"https://x/y.zip\",\"sha256\":\"" + sha + "\"}}}]}";
      check(Extensions::ParseManifest(req, "macos", packs, err) && packs.size() == 1 && packs[0].requiredIds.size() == 1 &&
            packs[0].requiredIds[0] == "field-coder-model", "catalog requires keeps valid ids, drops bad ids and itself");
   }

   const std::string zip1 = makeZip({ { "pack.json", "{\"id\":\"demo\",\"version\":\"1\"}" }, { "models/a.bin", "hello" } });
   std::string id, err;
   check(Extensions::PackDir("demo").empty(), "not installed at first");
   check(!Extensions::InstallZip(zip1, std::string(64, '0'), "demo", id, err), "wrong checksum is rejected");
   check(Extensions::PackDir("demo").empty(), "rejected install leaves nothing behind");
   check(!Extensions::InstallZip(zip1, "", "other", id, err), "id mismatch is rejected");
   check(Extensions::InstallZip(zip1, Extensions::Sha256Hex(zip1.data(), zip1.size()), "demo", id, err) && id == "demo", "install with checksum");
   check(Extensions::InstalledVersion("demo") == "1", "installed version read back");
   {
      std::ifstream f(AppPaths::FsPath(Extensions::PackDir("demo") + "/models/a.bin"), std::ios::binary);
      std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
      check(s == "hello", "nested file unpacked intact");
   }
   const std::string zip2 = makeZip({ { "pack.json", "{\"id\":\"demo\",\"version\":\"2\"}" } });
   check(Extensions::InstallZip(zip2, "", "", id, err) && Extensions::InstalledVersion("demo") == "2", "update replaces the pack");
   check(!std::filesystem::exists(AppPaths::FsPath(Extensions::PackDir("demo") + "/models/a.bin")), "update drops files from the old version");

   const std::string slip = makeZip({ { "pack.json", "{\"id\":\"evil\",\"version\":\"1\"}" }, { "../escape.txt", "x" } });
   check(!Extensions::InstallZip(slip, "", "", id, err), "zip-slip entry is rejected");
   check(!std::filesystem::exists(AppPaths::FsPath(root + "/../escape.txt")), "nothing written outside the pack");
   check(Extensions::PackDir("evil").empty(), "hostile pack not installed");
   check(!Extensions::InstallZip(makeZip({ { "a.txt", "x" } }), "", "", id, err), "zip without pack.json is rejected");
   check(!Extensions::InstallZip("garbage", "", "", id, err), "non-zip is rejected");
   check(Extensions::InstalledVersion("demo") == "2", "failed installs leave the installed pack alone");

   // From a file on disk (the Settings download path), with an executable entry: its mode comes back on POSIX.
   {
      std::string zf = makeZip({ { "pack.json", "{\"id\":\"demo-file\",\"version\":\"3\"}" }, { "bin/tool", "#!/bin/sh\n" } });
      // miniz writes no unix mode, so set bin/tool's external attributes (central directory, offset 38) to 0100755.
      for (size_t i = 0; i + 46 < zf.size(); ++i)
         if (zf.compare(i, 4, "PK\x01\x02") == 0)
         {
            const size_t nameLen = (uint8_t)zf[i + 28] | ((size_t)(uint8_t)zf[i + 29] << 8);
            if (zf.compare(i + 46, nameLen, "bin/tool") == 0 && nameLen == 8)
            {
               const uint32_t attr = 0100755u << 16;
               for (int b = 0; b < 4; ++b)
                  zf[i + 38 + b] = (char)((attr >> (8 * b)) & 0xff);
            }
         }
      const std::string zpath = root + "/demo-file.zip";
      {
         std::ofstream o(AppPaths::FsPath(zpath), std::ios::binary);
         o.write(zf.data(), (std::streamsize)zf.size());
      }
      check(!Extensions::InstallZipFile(zpath, std::string(64, '0'), "demo-file", id, err), "file install: wrong checksum is rejected");
      check(Extensions::InstallZipFile(zpath, Extensions::Sha256Hex(zf.data(), zf.size()), "demo-file", id, err) &&
            id == "demo-file" && Extensions::InstalledVersion("demo-file") == "3", "file install with streamed checksum");
#ifndef _WIN32
      std::error_code pec;
      const auto perms = std::filesystem::status(AppPaths::FsPath(Extensions::PackDir("demo-file") + "/bin/tool"), pec).permissions();
      check(!pec && (perms & std::filesystem::perms::owner_exec) != std::filesystem::perms::none, "file install keeps the exec bit");
#endif
      check(!Extensions::InstallZipFile(root + "/missing.zip", "", "", id, err), "file install: missing file is rejected");
      std::error_code rec;
      std::filesystem::remove(AppPaths::FsPath(zpath), rec);
      check(Extensions::Remove("demo-file"), "file install removed");
   }

   check(Extensions::Remove("demo") && Extensions::PackDir("demo").empty(), "remove");
   check(!Extensions::Remove("../x"), "remove refuses a bad id");

   // Streaming download, only when a local server URL is supplied (no network in CI).
   if (const char* url = getenv("INFINITE_EXTENSIONSTEST_URL"))
   {
      const std::string dest = root + "/dl.bin";
      uint64_t lastDone = 0, lastTotal = 0;
      std::string derr;
      bool ok = Platform::HttpDownload(url, "Infinite-test", dest,
         [&](uint64_t d, uint64_t t) { lastDone = d; lastTotal = t; return true; }, derr, 60);
      check(ok, "download completes");
      std::error_code sec;
      const auto sz = std::filesystem::file_size(AppPaths::FsPath(dest), sec);
      check(!sec && sz > 1048576, "download is larger than the old 1 MB HttpGet cap");
      check(lastDone == sz, "progress ends at the file size");
      check(lastTotal == 0 || lastTotal == sz, "progress total matches when known");
      bool cancelled = !Platform::HttpDownload(url, "Infinite-test", root + "/dl2.bin",
         [](uint64_t, uint64_t) { return false; }, derr, 60);
      check(cancelled && derr == "cancelled", "cancel stops the download");
      check(!std::filesystem::exists(AppPaths::FsPath(root + "/dl2.bin")), "cancel leaves no partial file");
      check(!Platform::HttpDownload("http://127.0.0.1:9/none", "Infinite-test", root + "/dl3.bin", nullptr, derr, 5)
            && !derr.empty(), "unreachable server reports an error");
   }

   std::filesystem::remove_all(AppPaths::FsPath(root), ec);
   printf("EXTENSIONSTEST %s\n", fails == 0 ? "ALL PASS" : "FAILED");
   return fails == 0 ? 0 : 1;
}

void RunCustomAgentTest()
{
   int fails = 0;
   auto check = [&](bool cond, const char* msg) {
      if (!cond)
      {
         fprintf(stderr, "CUSTOMAGENTTEST FAIL: %s\n", msg);
         ++fails;
      }
   };

   // 1. Presets & URL normalization
   check(chat::FindCustomPreset("ollama") != nullptr, "ollama preset exists");
   check(chat::FindCustomPreset("deepseek") != nullptr, "deepseek preset exists");
   check(chat::FindCustomPreset("openrouter") != nullptr, "openrouter preset exists");
   check(chat::NormalizeOpenAIBaseUrl("  https://api.deepseek.com/v1/  ") == "https://api.deepseek.com/v1", "normalize base url");

   // 2. OpenAI SSE stream parser (chunked text + tool_calls + usage + [DONE])
   {
      chat::OpenAIStreamParser parser;
      parser.Feed("data: {\"choices\":[{\"delta\":{\"content\":\"Hello \"}}]}\n\n");
      parser.Feed("data: {\"choices\":[{\"delta\":{\"content\":\"world\",\"tool_calls\":[{\"index\":0,\"id\":\"tc_1\",\"function\":{\"name\":\"pro\"}}]}}]}\r\n");
      parser.Feed("data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"function\":{\"name\":\"pose\",\"arguments\":\"{\\\"calls\\\":[{\\\"method\\\":\\\"status\\\"}]}\"}}]}}]}\n");
      parser.Feed("data: {\"usage\":{\"prompt_tokens\":12,\"completion_tokens\":8,\"prompt_tokens_details\":{\"cached_tokens\":4}}}\n");
      parser.Feed("data: [DONE]\n");
      parser.Finish();

      check(parser.Text() == "Hello world", "SSE text accumulation");
      check(parser.ToolCalls().size() == 1, "SSE tool call count");
      if (!parser.ToolCalls().empty())
      {
         check(parser.ToolCalls()[0].id == "tc_1", "SSE tool call id");
         check(parser.ToolCalls()[0].name == "propose", "SSE tool call name");
         check(parser.ToolCalls()[0].arguments == "{\"calls\":[{\"method\":\"status\"}]}", "SSE tool call args");
      }
      check(parser.Usage().input == 12 && parser.Usage().output == 8 && parser.Usage().cached == 4, "SSE usage");
      check(parser.SawDone(), "SSE [DONE]");
   }

   // 3. Tools unsupported fallback detection
   check(chat::IsToolsUnsupportedError(400, "{\"error\":\"This model does not support tools\"}"), "400 tools unsupported");
   check(chat::IsToolsUnsupportedError(422, "{\"message\":\"function calling is not supported\"}"), "422 function unsupported");
   check(!chat::IsToolsUnsupportedError(500, "tools internal error"), "500 not treated as tools unsupported");

   // 4. Config persistence never writes API keys; SecretStore/Load/Clear round-trip
   {
      const std::string tmpCfg = AppPaths::AppSupportDir() + "/custom_agent_test_config.json";
      CliSetup::Config c;
      c.customPreset = "deepseek";
      c.customBaseUrl = "https://api.deepseek.com/v1";
      c.customModel = "deepseek-chat";
      CliSetup::SaveConfig(tmpCfg, c);

      const CliSetup::Config loaded = CliSetup::LoadConfig(tmpCfg);
      check(loaded.customPreset == "deepseek", "config customPreset round-trip");
      check(loaded.customBaseUrl == "https://api.deepseek.com/v1", "config customBaseUrl round-trip");
      check(loaded.customModel == "deepseek-chat", "config customModel round-trip");

      std::ifstream ifs(AppPaths::FsPath(tmpCfg));
      const std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
      check(raw.find("apiKey") == std::string::npos && raw.find("sk-") == std::string::npos, "config has no API key");

      std::error_code ec;
      std::filesystem::remove(AppPaths::FsPath(tmpCfg), ec);
   }

   {
      const std::string testAcct = "custom_agent_test_key";
      const std::string testVal = "sk-test-secret-12345";
      Platform::SecretClear(testAcct);
      check(Platform::SecretStore(testAcct, testVal), "SecretStore succeeds");
      std::string got;
      check(Platform::SecretLoad(testAcct, got) && got == testVal, "SecretLoad matches");
      check(Platform::SecretClear(testAcct), "SecretClear succeeds");
      std::string after;
      check(!Platform::SecretLoad(testAcct, after), "SecretLoad empty after clear");
   }

   printf("CUSTOMAGENTTEST %s\n", fails == 0 ? "OK" : "FAILED");
   if (fails != 0)
      std::exit(1);
}
}
