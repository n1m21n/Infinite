// ChatPanel: the Terminal panel's chat face (docs/plans/agent-collab/README.md C2-C7). A line the patch
// grammar reads fully runs at once through the same RPC handlers as `infinite`, as one undo step; anything
// else is a turn of each agent it mentions (`@claude`, `@codex`, `@antigravity`, else the default one),
// run side by side. A turn shows only its result: a folded Working row, the agent's last answer, and one
// Changed card diffed from the patch before and after. Files attach by the + button or a drop. Every chat
// is saved and comes back from the history menu with its agent sessions.
#include "app/ui/design/components/PanelKit.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/AppShared.h"
#include "app/graph/Live.h"
#include "app/ui/design/components/Thumb.h"
#include "app/ui/design/UiInteract.h"
#include "app/ui/design/Keymap.h"
#include "app/ui/design/components/Tip.h"
#include "app/ui/design/components/AgentFlow.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/Tokens.gen.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/UiAnim.h"
#include "app/ui/design/UiType.h"
#include "app/ui/design/components/BusyLine.h"
#include "app/ui/design/components/ChipButton.h"
#include "app/ui/design/components/CodeBlock.h"
#include "app/ui/design/components/EmptyState.h"
#include "app/ui/design/components/FormParts.h"
#include "app/ui/design/components/GlyphToggle.h"
#include "app/ui/design/components/MenuParts.h"
#include "app/ui/design/components/Switch.h"
#include "app/ui/design/components/Surface.h"
#include "core/CategoryColors.h"
#include "core/CliSetup.h"
#include "core/Extensions.h"
#include "core/GraphNode.h"
#include "core/NodeFactory.h"
#include "nodes/SamplerNode.h"
#include "audio/AudioEngine.h"
#include "core/chat/AgentAuth.h"
#include "core/chat/AgentRun.h"
#include "core/chat/OpenAIAgent.h"
#include "core/chat/Onboarding.h"
#include "core/chat/ChatDiff.h"
#include "core/chat/ChatFiles.h"
#include "core/chat/ChatGuide.h"
#include "core/chat/PatchCheck.h"
#include "core/Patch.h"
#include "core/chat/ChatThread.h"
#include "core/chat/PatchGrammar.h"
#include "core/chat/ReplyLinks.h"
#include "core/gl3.h"
#include "imgui_internal.h"
#include "platform/AppPaths.h"
#include "platform/Platform.h"
#include "stb_image.h"
#include "stb_image_write.h"
#include "lunasvg.h"
#include "app/ui/design/AgentLogos.gen.h"
#include "app/ui/design/UiScope.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <thread>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <random>
#include <sstream>
#include <unordered_map>

namespace app
{
   int gTerminalFace = 0;
   bool gChatSideTerminal = false;
   int gChatSelectionFrame = -100;

   namespace
   {
      using json = nlohmann::json;
      using chat::Entry;

      struct EntryUi
      {
         bool open = false;     // Steps: unfolded; Change: every line shown
         bool hovered = false;  // last frame, for the Copy action
      };

      struct Cand
      {
         std::string insert;  // replaces the word being typed
         std::string label, detail, tip;
         ImU32 dot = 0;
         bool info = false;  // a line to read, not to pick
      };

      struct Texture
      {
         GLuint id = 0;
         int w = 0, h = 0;
         std::vector<GLuint> frames;  // an animated gif: every frame, and when each one ends
         std::vector<int> endsMs;
         long long bytes = -1;        // the file's size when read: a failed read tries again once it changes
      };

      // A file's size, or -1 when it is not there: a file an agent is still writing grows.
      long long FileSize(const std::string& path)
      {
         std::error_code ec;
         const auto n = std::filesystem::file_size(AppPaths::FsPath(path), ec);
         return ec ? -1 : (long long)n;
      }

      // One agent's part of a turn.
      struct Run
      {
         std::string agent;
         chat::AgentKind kind = chat::AgentKind::Claude;
         std::shared_ptr<chat::AgentRun> run;
         std::shared_ptr<chat::OpenAIAgentRun> customRun;
         int steps = -1;  // its Working row in the thread
         std::string answer;
         bool error = false;
         std::string errorText;
         std::vector<std::string> denied;
         unsigned long long bytes = 0;  // output seen at the last check
         double activeAt = -1.0;        // when output last grew
         double checkedAt = -1.0;
         std::string cut;               // why the chat ended the turn itself ("" = it did not)
         double startAt = -1.0;         // when the turn began, for the Working row's clock
         chat::TurnUsage usage;         // what the CLI said the turn used
         std::string prompt;            // as the user's turn asked it, for a retry in a new conversation
         std::vector<std::string> dirs;
         bool retried = false;          // already the retry: a second loss is shown
      };
      // Turns whose conversation was lost, started again once PollRuns has finished walking sRuns.
      std::vector<Run> sRetry;

      // A turn with no output at all for this long is stuck (a long render still prints its tool call first).
      constexpr double kTurnSilentSeconds = 15.0 * 60.0;   // ui-audit-ok: timing (agent polling)

      // What the chat knows about each agent: can it take a turn, and a setup running in the background.
      struct AgentState
      {
         CliSetup::Readiness ready;
         std::shared_ptr<chat::AgentRun> setup;
         bool failed = false;
         bool signingIn = false;
         std::shared_ptr<chat::AgentRun> login;  // the browser sign-in, running without a terminal
         std::string loginUrl;                   // the page to open by hand when the CLI could not
         std::string loginError;                 // plain words after a failed sign-in
         std::string loginLog;                   // raw output, behind Details
         bool chain = false;                     // legacy: never set now; each stage waits for its own press
         bool asked = false;                     // the install check-in is showing: nothing runs until Install is pressed
         bool noAccount = false;                 // "I don't have one": the sign-in check-in offers the sign-up page
         bool authBroken = false;                // a turn said "sign in": overrides the file probe
         double loginAt = 0.0;
         bool needsCode = false;                 // the sign-in page shows a code to paste back (Gemini)
         std::string codeInput;
         unsigned long long codeBytes = 0;       // output length when a code was sent: only a new ask shows the field again
         bool loginStopped = false;              // Cancel or the timeout ended the sign-in, not the CLI
         bool loginTimedOut = false;
         chat::Auth auth = chat::Auth::Unknown;  // the agent's own status check; wins over the file probe
         bool probe = false;                     // the file probe's last answer, to notice a sign-in made elsewhere
         bool everIn = false;                    // was signed in: a later failure asks to sign in again
         bool signedOutHere = false;             // Sign out ran: a login file left behind is not a stale session
         std::shared_ptr<chat::AgentRun> verify; // that status check, running
         double verifyAt = -1.0;
         std::shared_ptr<chat::AgentRun> logout; // Sign out, running
         bool signInAfterLogout = false;         // Sign in again that clears the old login first (Gemini)
         std::string setupLog;                   // the last setup's output, behind Details
         bool signUp = false;                    // "I don't have one": the sign-up page is open, the sign-in waits longer
         bool signInOnFocus = false;             // start the sign-in when the person comes back from the browser
         bool codeSent = false;                  // a pasted code is being checked
         bool codeRejected = false;              // the sign-in asked for a code again after one was sent
      };

      // The one action each agent offers, the same in Settings, the agent picker, the onboarding card and an
      // error in the thread.
      enum class Act { None, SetUp, TryAgain, SignIn, SignInAgain, SignOut, Cancel };
      struct AgentView
      {
         std::string status;
         Act act = Act::None;
         bool ready = false, busy = false;
      };

      const char* ActLabel(Act a)
      {
         switch (a)
         {
            case Act::SetUp: return T("Set up");
            case Act::TryAgain: return T("Try again");
            case Act::SignIn: return T("Sign in");
            case Act::SignInAgain: return T("Sign in again");
            case Act::SignOut: return T("Sign out");
            case Act::Cancel: return T("Cancel");
            default: return "";
         }
      }

      bool OnMac() { return CliSetup::CurrentOs() == CliSetup::Os::kMac; }
      constexpr double kStatusCheckSeconds = 30.0;    // a status check that takes longer is stopped  // ui-audit-ok: timing (agent polling)
      constexpr double kStatusRecheckSeconds = 300.0;  // a signed-in agent is checked again this often  // ui-audit-ok: timing (agent polling)

      chat::Thread sThread;
      std::vector<EntryUi> sUi;
      bool sLoaded = false;
      std::string sInput;
      std::string sReplyTo;  // the words being replied to: a glass card above the composer, sent as a quote with the message
      std::vector<std::string> sAttach;
      chat::Catalog sCat;
      uint64_t sCatGen = 0;
      double sCatTime = -1.0;
      std::vector<Run> sRuns;

      // After an agent's turn the app checks its work (core/chat/PatchCheck.h): headless copies of the app,
      // one at a time, on a temp copy of the patch. One repair turn follows a problem, then a second look.
      struct Check
      {
         bool active = false;                  // the headless runs are going
         std::string agent;                    // who made the change and gets the repair turn
         bool repaired = false;                // that turn has been used
         bool wrote = false;                   // the patch copy is on disk
         chat::CheckInput in;
         chat::CheckPlan plan;
         std::vector<chat::CheckProblem> problems;
         std::vector<bool> steps;              // runs still to do: true = sound, false = picture
         std::shared_ptr<chat::AgentRun> child;
         std::filesystem::path dir;
         double startedAt = 0.0;
         bool incomplete = false;              // a run gave no result
      } sCheck;
      bool Busy() { return !sRuns.empty() || sCheck.active; }
      bool sRail = false;  // the chats list is open on the left
      chat::Snapshot sBefore;
      // Params the user turned from a change card while an agent ran: the next card is the agent's, not theirs.
      std::set<std::pair<int, std::string>> sUserTurned;
      std::map<std::string, AgentState> sAgents;
      std::map<std::string, double> sModelsFetchAt;  // when each agent's model list was last asked for
      std::map<std::string, std::vector<chat::Model>> sModels;  // each agent's model menu
      double sAgentsAt = -100.0;
      int sLastFrame = -100;
      bool sScrollToEnd = false;
      bool sRefocus = false;
      int sPendingRef = -1;  // a node the canvas menu asked to name in the composer
      // Messages sent while an agent works wait here and go, in order, when the turn ends. Stop puts
      // them back in the box instead, so nothing is sent that the person did not mean to send now.
      struct Queued
      {
         std::string text;
         std::vector<std::string> files;
      };
      std::vector<Queued> sQueue;
      bool sQueueHold = false;
      constexpr float kQueueRowH = tok::row_h;
      constexpr float kQueuePad = tok::space_0_75;  // air above and below the tray's rows
      bool sCursorToEnd = false;
      // Selecting an agent's words: every word and chip DrawFlow lays out this frame, with where it
      // sits, so a drag can be hit-tested, highlighted and copied as the text it reads.
      struct Piece
      {
         int entry = -1;
         ImVec2 min, max;
         std::string text;
         ImFont* font = nullptr;
         float size = 0.0f;
         bool spaceAfter = false;
         bool breakBefore = false;  // the first word of a block or after a line break
      };
      struct SelPos
      {
         int piece = 0;  // within the entry's pieces
         int ch = 0;     // byte offset in the piece's text
      };
      std::vector<Piece> sPieces;
      std::vector<std::pair<int, ImRect>> sEntryRects;  // agent rows drawn this frame
      int sFlowEntry = -1;       // the agent row DrawFlow records for, or -1
      bool sFlowBreak = false;
      int sSelEntry = -1;
      SelPos sSelA, sSelB;
      bool sSelDrag = false;
      std::vector<chat::ThreadInfo> sHistory;  // newest first; read from disk once, then kept by SaveNow
      bool sHistoryLoaded = false;
      char sHistoryFilter[96] = "";
      // Dropdown
      int sPick = 0;
      bool sPickByKey = false;
      bool sPickMoved = false;  // ↑↓ moved the pick in this list: Enter takes it instead of sending
      std::string sDropKey;    // the slot + partial it was last shown for; a change resets the pick
      std::string sDismissed;  // Esc closed it for this key
      bool sDropHovered = false;
      bool sCursorAtEnd = true;
      int sPrevCursor = 0;
      std::vector<Cand> sCands;
      chat::Parse sParse;
      std::map<std::string, Texture> sTextures;
      std::unordered_map<std::string, std::vector<chat::Block>> sBlocks;
      uint64_t sBlocksGen = 0;

      bool Light() { return CategoryColors::IsThemeLight(); }

      using tok::WithAlpha;
      using tok::TextTint;

      ImU32 Dim() { return ImGui::GetColorU32(ImGuiCol_TextDisabled); }
      ImU32 Red() { return tok::U32(tok::action_record, Light()); }

      ImU32 CategoryU32(const std::string& category)
      {
         const CategoryColors::Color& c = CategoryColors::ColorFor(category);
         return ImGui::GetColorU32(ImVec4(c.r, c.g, c.b, 1.0f));
      }

      std::string ChatsDir() { return AppPaths::AppSupportDir() + "/chats"; }

      std::string ReadAll(const std::string& path)
      {
         std::ifstream f(AppPaths::FsPath(path), std::ios::binary);
         std::stringstream ss;
         ss << f.rdbuf();
         return ss.str();
      }

      std::string NewId()
      {
         std::random_device rd;
         std::mt19937_64 g(((uint64_t)rd() << 32) ^ rd());
         char buf[40];
         const uint64_t a = g(), b = g();
         std::snprintf(buf, sizeof buf, "%s-%s-4%s-%s-%s", UiFmt::Hex8((unsigned)(a >> 32)).c, UiFmt::Hex4((unsigned)(a >> 16) & 0xFFFF).c, UiFmt::Hex3((unsigned)a & 0xFFF).c,  // ui-audit-ok: mask (bit packing of a UUID)
                       UiFmt::Hex4((unsigned)((b >> 48) & 0x3FFF) | 0x8000).c, UiFmt::Hex12((unsigned long long)(b & 0xFFFFFFFFFFFFull)).c);
         return buf;
      }

      // ---------------------------------------------------------------- catalog

      void RefreshCatalog(bool force)
      {
         const double now = ImGui::GetTime();
         if (!force && now - sCatTime < 0.5)
            return;
         sCatTime = now;
         chat::Catalog c;
         for (const GraphNode& gn : gNodes)
         {
            chat::CatalogNode n;
            n.index = gn.index;
            n.uid = gn.uid;
            n.type = gn.typeName;
            n.title = NodeTitle(gn);
            n.category = NodeFactory::Instance().CategoryOf(gn.typeName);
            n.modulator = n.category == "Modulators" || n.category == "Prediction";
            json r;
            std::string e;
            if (HandleRpcCommand("get_params", { { "index", gn.index }, { "full", true } }, r, e) && r.contains("params"))
               for (auto it = r["params"].begin(); it != r["params"].end(); ++it)
               {
                  const json& v = it.value();
                  chat::CatalogParam p;
                  p.key = it.key();
                  p.value = v.value("value", std::string());
                  p.label = v.value("label", std::string());
                  p.kind = v.value("kind", std::string());
                  p.min = v.value("min", 0.0f);
                  p.max = v.value("max", 1.0f);
                  if (v.contains("options") && v["options"].is_array())
                     for (const json& o : v["options"])
                        if (o.is_string())
                           p.options.push_back(o.get<std::string>());
                  p.modulatable = v.value("modulatable", false);
                  p.modulated = v.value("modulated", false);
                  p.expression = v.value("expression", false);
                  n.params.push_back(p);
               }
            c.nodes.push_back(n);
         }
         if (sCat.types.empty())
         {
            for (const std::string& cat : NodeFactory::Instance().GetCategories())
               for (const std::string& t : NodeFactory::Instance().GetNodesInCategory(cat))
                  if (IsUserSpawnable(t))
                     c.types.push_back({ t, cat });
         }
         else
            c.types = sCat.types;
         json sel;
         std::string e;
         if (HandleTerminalRpc("selection", json::object(), sel, e) && sel.contains("nodes"))
            for (const json& n : sel["nodes"])
               c.selected.push_back(n.value("index", -1));
         // Only a change of what the chat can name re-links the replies.
         bool same = c.nodes.size() == sCat.nodes.size();
         for (size_t i = 0; same && i < c.nodes.size(); i++)
            same = c.nodes[i].index == sCat.nodes[i].index && c.nodes[i].title == sCat.nodes[i].title && c.nodes[i].params.size() == sCat.nodes[i].params.size();
         sCat = std::move(c);
         if (!same)
            sCatGen++;
      }

      // The patch as the Changed card compares it: every node and param, and every cable.
      chat::Snapshot Snap()
      {
         RefreshCatalog(true);
         chat::Snapshot s;
         s.catalog = sCat;
         for (const LinkInfo& l : gLinks)
         {
            chat::CatalogLink c;
            c.src = GraphNode::NodeIndexFromPin(l.srcPin);
            c.srcOutput = GraphNode::IsOutputPin(l.srcPin) ? GraphNode::OutputIndexFromPin(l.srcPin) : 0;
            c.dst = GraphNode::NodeIndexFromPin(l.dstPin);
            const int off = GraphNode::OffsetFromPin(l.dstPin);
            if (GraphNode::IsParamPin(l.dstPin))
               c.dstPin = "p" + std::to_string(off - GraphNode::kParamBase);
            else if (GraphNode::IsColorPin(l.dstPin))
               c.dstPin = "c" + std::to_string(GraphNode::ColorIndexFromPin(l.dstPin));
            else
               c.dstSlot = off - 1;
            s.links.push_back(c);
         }
         return s;
      }

      const std::vector<chat::Block>& BlocksFor(const std::string& text)
      {
         if (sBlocksGen != sCatGen)
         {
            sBlocks.clear();
            sBlocksGen = sCatGen;
         }
         auto it = sBlocks.find(text);
         if (it == sBlocks.end())
            it = sBlocks.emplace(text, chat::ParseReply(text, sCat)).first;
         return it->second;
      }

      // ---------------------------------------------------------------- agents

      void SaveCliConfig()
      {
         CliSetup::SaveConfig(CliSetup::PathsFor(AppPaths::AppSupportDir(), CliSetup::CurrentOs()).config, CliSetup::Prefs());
      }

      bool KindOf(const std::string& id, chat::AgentKind& kind)
      {
         if (id == "claude")
            kind = chat::AgentKind::Claude;
         else if (id == "codex")
            kind = chat::AgentKind::Codex;
         else if (id == "antigravity")
            kind = chat::AgentKind::Antigravity;
         else
            return false;
         return true;
      }

      const char* AgentName(const std::string& id)
      {
         if (id == "custom")
            return "Custom";
         if (id == "field-coder")
            return "Field Coder";
         const CliSetup::Agent* a = CliSetup::FindAgent(id);
         return a != nullptr ? a->name : id.c_str();
      }

      // The chat reads at the app's base size (15): names, headers and the words share it, in a heavier
      // weight where they lead; only subtext (step rows, details) steps down to the body token.
      struct Weight
      {
         explicit Weight(UiType::Weight w) { ImGui::PushFont(UiType::Font(w), ImGui::GetFontSize()); }
         ~Weight() { ImGui::PopFont(); }
         Weight(const Weight&) = delete;
         Weight& operator=(const Weight&) = delete;
      };

      // Each agent's own colour (a node family's, so it follows the theme) and initial, so a reply
      // shows who wrote it at a glance when several agents answer in one chat.
      ImU32 AgentTint(const std::string& id)
      {
         static const std::map<std::string, const char*> kFamily = { { "claude", "AudioEffects" }, { "codex", "3D" }, { "antigravity", "Notes" } };
         const auto it = kFamily.find(id);
         return CategoryU32(it != kFamily.end() ? it->second : "Utility");
      }

      // An agent's official logo (art/brand/agents) rasterised once per pixel size and theme. The vendor
      // file is drawn unchanged, fitted by its own outline so each mark keeps the same clear space.
      ImTextureID AgentLogoTexture(const std::string& id, int px, bool light)
      {
         const unsigned char* data = nullptr;
         size_t size = 0;
         if (id == "claude")
            data = agentlogos::kClaude, size = sizeof(agentlogos::kClaude);
         else if (id == "codex")
            data = light ? agentlogos::kOpenAiBlack : agentlogos::kOpenAiWhite, size = sizeof(agentlogos::kOpenAiBlack);
         const bool png = id == "antigravity";  // Google's spark is a 512 px picture, not vectors
         if (png)
            data = agentlogos::kGeminiPng, size = sizeof(agentlogos::kGeminiPng);
         if (data == nullptr || px <= 0)
            return ImTextureID{};
         static std::map<std::string, GLuint> sTex;
         const std::string key = png ? id : id + (light ? "/l/" : "/d/") + std::to_string(px);
         const auto it = sTex.find(key);
         if (it != sTex.end())
            return (ImTextureID)(intptr_t)it->second;
         GLuint tex = 0;
         auto upload = [&](const unsigned char* rgba, int w, int h, int rowPx, bool mips)
         {
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, rowPx);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            if (mips)
               glGenerateMipmap(GL_TEXTURE_2D);  // a 512 px picture shrunk to ~20 px stays smooth
         };
         if (png)
         {
            // One texture for every size: the picture's own transparent margin is cropped so the spark
            // fills its box like the vector marks do.
            int w = 0, h = 0, n = 0;
            unsigned char* rgba = stbi_load_from_memory(data, (int)size, &w, &h, &n, 4);
            if (rgba != nullptr)
            {
               int x0 = w, y0 = h, x1 = -1, y1 = -1;
               for (int y = 0; y < h; y++)
                  for (int x = 0; x < w; x++)
                     if (rgba[(y * w + x) * 4 + 3] > 8)
                        x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
               const int side = x1 >= x0 ? std::max(x1 - x0, y1 - y0) + 1 : 0;
               if (side > 0)
                  upload(rgba + (y0 * w + x0) * tok::chat_agent_logo_texture_ratio, side, side, w, true);
               stbi_image_free(rgba);
            }
            sTex[key] = tex;
            return (ImTextureID)(intptr_t)tex;
         }
         const std::unique_ptr<lunasvg::Document> doc = lunasvg::Document::loadFromData((const char*)data, size);
         if (doc != nullptr)
         {
            const lunasvg::Box b = doc->boundingBox();
            const float fit = (float)px / std::max(1e-3f, std::max(b.w, b.h));
            lunasvg::Bitmap bmp(px, px);
            bmp.clear(0x00000000);
            doc->render(bmp, lunasvg::Matrix(fit, 0, 0, fit, (px - b.w * fit) * 0.5f - b.x * fit, (px - b.h * fit) * 0.5f - b.y * fit));
            bmp.convertToRGBA();
            upload(bmp.data(), px, px, bmp.stride() / 4, false);
         }
         sTex[key] = tex;
         return (ImTextureID)(intptr_t)tex;
      }

      // Each agent's official logo on a quiet disc. The mark fills at most 62% of the disc, so it keeps
      // clear space on every side as the vendors ask; an agent without a logo shows its tinted initial.
      // An agent's mark, bare like every other icon: no disc or ring around it. `r` is half the box it fills.
      void DrawAvatar(ImDrawList* dl, ImVec2 c, float r, const std::string& id)
      {
         if (id == "field-coder")
         {
            const ImVec2 a(std::round(c.x - r), std::round(c.y - r));
            const ImVec2 b(a.x + std::round(r * tok::chat_thumb_strum_frames), a.y + std::round(r * tok::chat_thumb_strum_frames));
            const float rad = tok::radius_control;
            Surface::Well(dl, a, b, Surface::Tone::Row, rad);
            const ImU32 acc = ImGui::GetColorU32(app::AccentEmphasisSelected());
            glyph::Draw(dl, c, r, acc, IconsInfinite::Flow);
            return;
         }
         const float half = std::round(r * tok::chat_avatar_ratio);
         const float scale = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x);
         const ImTextureID tex = AgentLogoTexture(id, (int)std::lround(half * 2.0f * scale), IsThemeLight());
         if (tex != ImTextureID{})
         {
            const ImVec2 mn(std::round(c.x - half), std::round(c.y - half));
            Thumb::Add(dl, tex, mn, ImVec2(mn.x + half * tok::chat_thumb_strum_frames, mn.y + half * tok::chat_thumb_strum_frames));
         }
         else
         {
            // No mark: its first letter on a neutral tile, the icon tile's shape.
            const ImVec2 a(std::round(c.x - r), std::round(c.y - r)), b(a.x + std::round(r * tok::chat_thumb_strum_frames), a.y + std::round(r * tok::chat_thumb_strum_frames));
            Surface::Well(dl, a, b, Surface::Tone::Row, std::min(tok::radius_control, r * 0.5f));
            const char name[2] = { (char)std::toupper((unsigned char)AgentName(id)[0]), 0 };
            UiType::Scope cap(UiType::Size::Caption, UiType::Weight::Semibold);
            const ImVec2 ts = ImGui::CalcTextSize(name);
            Surface::Text(dl, ImVec2(std::floor(c.x - ts.x * 0.5f), std::floor(c.y - ts.y * 0.5f)), AgentTint(id), name);
         }
      }

      bool CustomReady()
      {
         const auto& p = CliSetup::Prefs();
         return !p.customBaseUrl.empty() && !p.customModel.empty();
      }

      bool FieldCoderReady()
      {
         return !Extensions::PackDir("field-coder").empty();
      }

      bool Ready(const std::string& id)
      {
         if (id == "custom")
            return CustomReady();
         if (id == "field-coder")
            return FieldCoderReady();
         auto it = sAgents.find(id);
         return it != sAgents.end() && it->second.ready.Ready() && !it->second.authBroken;
      }

      bool AnyReady()
      {
         if (CustomReady() || FieldCoderReady())
            return true;
         for (const auto& [id, s] : sAgents)
            if (s.ready.Ready() && !s.authBroken)
               return true;
         return false;
      }

      // The agent a message with no mention goes to: the Settings choice when it can take a turn, else the
      // first one that can.
      std::string DefaultAgent()
      {
         const std::string pref = CliSetup::Prefs().agent;
         if (Ready(pref))
            return pref;
         for (const CliSetup::Agent& a : CliSetup::Agents())
            if (Ready(a.id))
               return a.id;
         if (Ready("field-coder"))
            return "field-coder";
         return std::string();
      }

      void StartVerify(const std::string& id, chat::AgentKind kind)
      {
         AgentState& s = sAgents[id];
         if (s.verify != nullptr || s.login != nullptr || s.logout != nullptr || s.setup != nullptr)
            return;  // asked again once that ends
         s.verifyAt = ImGui::GetTime();
         chat::AgentRun::Options o;
         o.kind = kind;
         o.raw = true;
         o.argv = chat::StatusArgs(kind, OnMac());
         TerminalCommandEnv(o.env, o.cwd);
         s.verify = chat::AgentRun::Start(o);
      }

      // File probes, then the agents' own checks; on open, when a setup ends, and every 2 s while the setup card shows.
      void CheckAgents(bool force)
      {
         const double now = ImGui::GetTime();
         bool waiting = !AnyReady();
         for (const auto& [id, s] : sAgents)
            waiting = waiting || s.signingIn;
         if (!force && (!waiting || now - sAgentsAt < 2.0))
            return;
         sAgentsAt = now;
         for (const CliSetup::Agent& a : CliSetup::Agents())
         {
            chat::AgentKind k;
            if (!KindOf(a.id, k))
               continue;
            AgentState& s = sAgents[a.id];
            s.ready = CliSetup::AgentReadiness(a);
            const bool probeChanged = s.ready.signedIn != s.probe;
            s.probe = s.ready.signedIn;
            if (s.auth != chat::Auth::Unknown)
               s.ready.signedIn = s.auth == chat::Auth::In;
            if (s.ready.signedIn && s.login == nullptr)
               s.signingIn = false;
            // The agent's own check settles it: first look, a login file that came or went, now and then
            // while signed in. Never while signed out, so it cannot start a sign-in by itself.
            if (s.ready.installed && (s.verifyAt < 0.0 || probeChanged || (s.auth == chat::Auth::In && now - s.verifyAt > kStatusRecheckSeconds)))
               StartVerify(a.id, k);
         }
      }

      // Install if missing and connect, with no Terminal tab: the setup line runs as a child of the login
      // shell, and its status.json says how far it got.
      void SetUpInBackground(const CliSetup::Agent& agent)
      {
         using namespace CliSetup;
         AgentState& s = sAgents[agent.id];
         if (s.setup != nullptr)
            return;
         s.failed = false;
         const Os os = CurrentOs();
         const Paths paths = PathsFor(AppPaths::AppSupportDir(), os);
         std::string err;
         const bool ran = Perform(Action::kSetupAgent, os, agent, RealExecutable(), paths,
                                  [&](const std::string&, const std::string& line)
                                  {
                                     chat::AgentRun::Options o;
                                     o.argv = os == Os::kWindows ? std::vector<std::string>{ "powershell", "-NoProfile", "-Command", line }
                                                                 : std::vector<std::string>{ "sh", "-c", line };
                                     TerminalCommandEnv(o.env, o.cwd);
                                     o.env.push_back({ "INFINITE_SETUP_QUIET", "1" });  // no one can answer a password prompt here
                                     s.setup = chat::AgentRun::Start(o);
                                  },
                                  &err);
         if (!ran || s.setup == nullptr)
            s.failed = true;
      }

      // Browser sign-in with no terminal: the CLI opens the browser itself and waits for the callback.
      void StartSignIn(const CliSetup::Agent& agent)
      {
         AgentState& s = sAgents[agent.id];
         chat::AgentKind kind;
         if (s.login != nullptr || s.logout != nullptr || !KindOf(agent.id, kind))
            return;
         if (s.verify != nullptr)
         {
            s.verify->Stop();
            s.verify = nullptr;
         }
         chat::AgentRun::Options o;
         o.kind = kind;
         o.raw = true;
         o.argv = chat::SignInArgs(kind);
         TerminalCommandEnv(o.env, o.cwd);
         s.loginError.clear();
         s.loginUrl.clear();
         s.loginLog.clear();
         s.needsCode = false;
         s.codeSent = false;
         s.codeRejected = false;
         s.signInOnFocus = false;
         s.codeInput.clear();
         s.codeBytes = 0;
         s.loginStopped = false;
         s.loginTimedOut = false;
         s.signingIn = true;
         s.loginAt = ImGui::GetTime();
         s.login = chat::AgentRun::Start(o);
      }

      // The paste field for a sign-in that ends with a code shown in the browser: field + Submit on one line.
      void DrawCodeEntry(AgentState& s, float width)
      {
         if (s.login == nullptr || !s.needsCode)
            return;
         const float btnW = ImGui::CalcTextSize(T("Submit")).x + tok::chat_btn_w_ratio * tok::space_2;
         ImGui::SetNextItemWidth(std::max(tok::chat_signincode_min, width - btnW - tok::space_1));
         const bool enter = FieldWell::InputTextWithHint("##signincode", T("Paste the code"), &s.codeInput, ImGuiInputTextFlags_EnterReturnsTrue);
         FormParts::Inline(0.0f, tok::space_1);
         const bool press = ChipButton::Draw(T("Submit"), true, tok::control_h);
         if (!(enter || press))
            return;
         std::string code = s.codeInput;
         while (!code.empty() && std::isspace((unsigned char)code.back()))
            code.pop_back();
         size_t b = 0;
         while (b < code.size() && std::isspace((unsigned char)code[b]))
            b++;
         code = code.substr(b);
         if (code.empty())
            return;
         s.codeBytes = s.login->Bytes();  // the ask already shown does not bring the field back
         s.login->Write(code + "\r");
         s.codeInput.clear();
         s.needsCode = false;
         s.codeSent = true;
         s.codeRejected = false;
      }

      void PollLogins()
      {
         for (auto& [id, s] : sAgents)
         {
            if (s.login == nullptr)
               continue;
            std::vector<chat::AgentEvent> ev;
            s.login->Poll(ev);
            const std::string raw = s.login->Log();
            const std::string log = chat::StripAnsi(raw);
            if (s.loginUrl.empty())
               s.loginUrl = chat::FindUrl(log);
            // Only output after the last code sent counts: the old ask stays in the log.
            const unsigned long long fresh = s.login->Bytes() - s.codeBytes;
            const std::string recent = s.codeBytes == 0 ? raw : raw.substr(raw.size() - (size_t)std::min<unsigned long long>(raw.size(), fresh));
            s.needsCode = chat::AsksForCode(recent);
            if (s.needsCode && s.codeSent)
               s.codeSent = false, s.codeRejected = true;  // asked again: the code did not work
            if (!s.login->Done())
            {
               if (!s.loginStopped && ImGui::GetTime() - s.loginAt > (s.signUp ? chat::kSignUpSeconds : chat::kSignInSeconds))
               {
                  s.loginStopped = s.loginTimedOut = true;
                  s.login->Stop();
               }
               continue;
            }
            bool error = false;
            for (const chat::AgentEvent& e : ev)
               if (e.kind == chat::AgentEvent::Kind::End)
                  error = e.error;
            error = error || s.loginStopped;  // a stopped run ends quietly, but it did not sign in
            s.loginLog = log;
            s.login = nullptr;
            s.signingIn = false;
            s.needsCode = false;
            s.codeSent = false;
            if (!error)
            {
               s.authBroken = false;
               s.signUp = false;
               s.codeRejected = false;
               s.auth = chat::Auth::In;  // the CLI said it signed in; its status check confirms next
               s.everIn = true;
               s.signedOutHere = false;
               s.verifyAt = -1.0;
               sModelsFetchAt.erase(id);  // signed in: its model list can be asked for now
            }
            else if (s.loginTimedOut)
               s.loginError = T("Sign-in timed out. Try again.");
            else if (!s.loginStopped)
            {
               const chat::Friendly f = chat::Explain(AgentName(id), log);
               s.loginError = f.kind == chat::Friendly::Kind::Other ? std::string(T("Sign-in did not finish. Try again.")) : f.text;
            }
            CheckAgents(true);
         }
      }

      void OpenInTerminal(const CliSetup::Agent& agent)
      {
         using namespace CliSetup;
         const Os os = CurrentOs();
         std::string err;
         Perform(Action::kConnectAll, os, agent, RealExecutable(), PathsFor(AppPaths::AppSupportDir(), os),
                 [](const std::string&, const std::string& line) { TerminalRunInNewTab(line); }, &err);
      }

      void PollVerifies()
      {
         for (auto& [id, s] : sAgents)
         {
            if (s.verify == nullptr)
               continue;
            chat::AgentKind kind;
            if (!KindOf(id, kind))
               continue;
            std::vector<chat::AgentEvent> ev;
            s.verify->Poll(ev);
            const bool late = ImGui::GetTime() - s.verifyAt > kStatusCheckSeconds;
            if (!s.verify->Done())
            {
               if (late || chat::WaitsForSignIn(s.verify->Log()))
                  s.verify->Stop();  // never leave a check waiting for a browser
               continue;
            }
            bool exitOk = true;
            for (const chat::AgentEvent& e : ev)
               if (e.kind == chat::AgentEvent::Kind::End)
                  exitOk = !e.error;
            const std::string log = s.verify->Log();
            s.verify = nullptr;
            if (late)
               continue;  // too slow to tell: keep what was known
            const chat::Auth a = chat::SignedInFrom(kind, exitOk, log);
            if (a == chat::Auth::Unknown)
               continue;
            s.auth = a;
            s.ready.signedIn = a == chat::Auth::In;
            if (a == chat::Auth::In)
            {
               s.everIn = true;
               s.signedOutHere = false;
               if (kind == chat::AgentKind::Antigravity)
               {
                  std::vector<chat::Model> list = chat::ParseAgyModels(log);
                  if (!list.empty())
                     sModels[id] = std::move(list);
               }
            }
         }
      }

      void StartSignOut(const std::string& id)
      {
         AgentState& s = sAgents[id];
         chat::AgentKind kind;
         if (s.logout != nullptr || s.login != nullptr || !KindOf(id, kind))
            return;
         const std::vector<std::string> argv = chat::SignOutArgs(kind, OnMac());
         if (argv.empty())
            return;
         if (s.verify != nullptr)
         {
            s.verify->Stop();
            s.verify = nullptr;
         }
         chat::AgentRun::Options o;
         o.kind = kind;
         o.raw = true;
         o.argv = argv;
         TerminalCommandEnv(o.env, o.cwd);
         s.loginError.clear();
         s.logout = chat::AgentRun::Start(o);
      }

      void PollLogouts()
      {
         for (auto& [id, s] : sAgents)
         {
            if (s.logout == nullptr)
               continue;
            std::vector<chat::AgentEvent> drop;
            s.logout->Poll(drop);
            if (!s.logout->Done())
               continue;
            s.logout = nullptr;
            s.auth = chat::Auth::Out;
            s.ready.signedIn = false;
            s.everIn = false;
            s.authBroken = false;
            s.signedOutHere = true;
            sThread.sessions.erase(id);  // a conversation of the old login does not carry over
            sModels.erase(id);
            s.verifyAt = -1.0;           // its own check confirms
            CheckAgents(true);
            if (s.signInAfterLogout)
            {
               s.signInAfterLogout = false;
               if (const CliSetup::Agent* a = CliSetup::FindAgent(id))
                  StartSignIn(*a);
            }
         }
      }

      // Where an agent stands and the one thing to press.
      AgentView ViewOf(const std::string& id)
      {
         AgentView v;
         const auto it = sAgents.find(id);
         if (it == sAgents.end())
         {
            v.status = T("Checking…");
            v.busy = true;
            return v;
         }
         const AgentState& s = it->second;
         chat::AgentKind kind = chat::AgentKind::Claude;
         KindOf(id, kind);
         const bool canSignOut = !chat::SignOutArgs(kind, OnMac()).empty();
         const bool stale = s.authBroken || (s.auth == chat::Auth::Out && s.probe && !s.signedOutHere) || (s.everIn && !s.ready.signedIn);
         if (s.setup != nullptr)
            v.status = T("Setting up…"), v.busy = true;
         else if (s.logout != nullptr)
            v.status = T("Signing out…"), v.busy = true;
         else if (s.login != nullptr || s.signingIn)
            v.status = T("Waiting for sign-in…"), v.busy = true, v.act = Act::Cancel;
         else if (s.failed)
            v.status = T("Setup did not finish"), v.act = Act::TryAgain;
         else if (!s.ready.installed)
            v.status = T("Not installed"), v.act = Act::SetUp;
         else if (!s.ready.connected)
            v.status = T("Needs setup"), v.act = Act::SetUp;
         else if (s.ready.signedIn && !s.authBroken)
            v.status = T("Ready"), v.ready = true, v.act = canSignOut ? Act::SignOut : Act::None;
         else if (s.verify != nullptr && s.auth == chat::Auth::Unknown)
            v.status = T("Checking…"), v.busy = true;
         else if (stale)
            v.status = T("Signed out"), v.act = Act::SignInAgain;
         else
            v.status = T("Not signed in"), v.act = Act::SignIn;
         return v;
      }

      void Do(const std::string& id, Act act)
      {
         const CliSetup::Agent* a = CliSetup::FindAgent(id);
         if (a == nullptr)
            return;
         AgentState& s = sAgents[id];
         chat::AgentKind kind = chat::AgentKind::Claude;
         KindOf(id, kind);
         switch (act)
         {
            case Act::SetUp:
            case Act::TryAgain:
               s.failed = false;
               s.loginError.clear();
               // No chained sign-in: setup ends, then the sign-in check-in asks on its own.
               SetUpInBackground(*a);
               break;
            case Act::SignIn:
               s.loginError.clear();
               StartSignIn(*a);
               break;
            case Act::SignInAgain:
               s.loginError.clear();
               // agy has no login command: its sign-in turn only asks when no login is stored, so clear it first.
               if (kind == chat::AgentKind::Antigravity && !chat::SignOutArgs(kind, OnMac()).empty())
               {
                  s.signInAfterLogout = true;
                  StartSignOut(id);
               }
               else
                  StartSignIn(*a);
               break;
            case Act::SignOut:
               StartSignOut(id);
               break;
            case Act::Cancel:
               if (s.login != nullptr)
               {
                  s.loginStopped = true;
                  s.login->Stop();
               }
               break;
            default:
               break;
         }
      }

      // ── First run, step 0: what this computer has (docs/panels/CHAT.md, First run) ──
      struct Onboard
      {
         std::shared_ptr<chat::AgentRun> probe;  // the network check
         double probeAt = 0.0;
         bool checked = false;
         chat::MachineFacts facts;
         std::string pick = "claude";            // the highlighted row
         std::string chosen;                     // the agent being set up; "" = still choosing
         bool details = false;                   // the raw output is open
         bool wasAway = false;                   // the app had lost focus
         double signUpAt = 0.0;                  // "I don't have one" pressed
         bool leftSinceSignUp = false;           // the browser came to the front after it
      };
      Onboard sOnboard;

      bool AppAway() { return ImGui::GetIO().AppFocusLost; }

      std::string EnvOr(const char* name)
      {
         const char* v = std::getenv(name);
         return v != nullptr ? v : "";
      }

      void StartMachineCheck()
      {
         Onboard& o = sOnboard;
         if (o.probe != nullptr)
            return;
         using CliSetup::Os;
         const Os os = CliSetup::CurrentOs();
         o.checked = false;
         o.facts = chat::MachineFacts();
         o.facts.onLinux = os == Os::kLinux;
         o.facts.windows = os == Os::kWindows;
         const std::string home = EnvOr(o.facts.windows ? "USERPROFILE" : "HOME");
         std::error_code ec;
         if (!home.empty())
         {
            const std::filesystem::space_info sp = std::filesystem::space(AppPaths::FsPath(home), ec);
            if (!ec)
               o.facts.freeBytes = (long long)sp.available;
         }
         o.facts.browser = chat::HasBrowser(o.facts.onLinux, EnvOr("DISPLAY"), EnvOr("WAYLAND_DISPLAY"),
                                            o.facts.onLinux && !CliSetup::BinaryDir(os, "xdg-open", home, EnvOr("PATH")).empty());
         chat::AgentRun::Options opt;
         opt.raw = true;
         opt.argv = chat::NetProbeArgs(o.facts.windows);
         TerminalCommandEnv(opt.env, opt.cwd);
         o.probeAt = ImGui::GetTime();
         o.probe = chat::AgentRun::Start(opt);
         if (o.probe == nullptr)
            o.checked = true;  // could not ask: the setup itself says what is wrong
      }

      void PollMachineCheck()
      {
         Onboard& o = sOnboard;
         if (o.probe == nullptr)
            return;
         std::vector<chat::AgentEvent> drop;
         o.probe->Poll(drop);
         const bool late = ImGui::GetTime() - o.probeAt > 25.0;   // ui-audit-ok: timing (agent polling)
         if (!o.probe->Done() && !late)
            return;
         if (!o.probe->Done())
            o.probe->Stop();
         const chat::NetProbe p = chat::ReadNetProbe(o.probe->Log());
         o.facts.netChecked = true;
         o.facts.online = p.online;
         o.facts.fetchTool = p.fetchTool;
         o.facts.scriptsLocked = p.locked;
         o.probe = nullptr;
         o.checked = true;
      }

      bool MachineBlocked()
      {
         if (!sOnboard.checked)
            return false;
         for (const chat::Problem& p : chat::CheckMachine(sOnboard.facts))
            if (p.blocks)
               return true;
         return false;
      }

      // Back from the browser (or anywhere): look again. A sign-up waits for this moment to start the sign-in.
      void OnFocusBack()
      {
         if (MachineBlocked())
            StartMachineCheck();
         for (auto& [id, s] : sAgents)
         {
            if (s.signInOnFocus && s.setup == nullptr && s.login == nullptr)
            {
               s.signInOnFocus = false;
               if (const CliSetup::Agent* a = CliSetup::FindAgent(id))
                  StartSignIn(*a);
            }
            else if (s.ready.installed && !s.ready.signedIn && s.login == nullptr && s.verify == nullptr)
               s.verifyAt = -1.0;
         }
         CheckAgents(true);
      }

      void PollSetups()
      {
         {
            const bool away = AppAway();
            if (sOnboard.wasAway && !away)
               OnFocusBack();
            sOnboard.wasAway = away;
            sOnboard.leftSinceSignUp = sOnboard.leftSinceSignUp || away;
            // The sign-up page never took the front (another screen, a slow browser): do not wait for a return
            // that will not come.
            if (!sOnboard.leftSinceSignUp && ImGui::GetTime() - sOnboard.signUpAt > 5.0)   // ui-audit-ok: timing (agent polling)
               for (auto& [id, st] : sAgents)
                  if (st.signInOnFocus && st.setup == nullptr && st.login == nullptr)
                  {
                     st.signInOnFocus = false;
                     if (const CliSetup::Agent* ag = CliSetup::FindAgent(id))
                        StartSignIn(*ag);
                  }
         }
         // Onboarding finished: an agent is ready, so the shell opened beside the chat for the setup goes away.
         {
            static bool wasReady = false;
            const bool nowReady = AnyReady();
            if (!wasReady && nowReady && gChatSideTerminal && !sOnboard.chosen.empty())
               gChatSideTerminal = false;
            wasReady = nowReady;
         }
         PollMachineCheck();
         PollLogins();
         PollVerifies();
         PollLogouts();
         for (auto& [id, s] : sAgents)
         {
            if (s.setup == nullptr)
               continue;
            std::vector<chat::AgentEvent> drop;
            s.setup->Poll(drop);
            if (!s.setup->Done())
               continue;
            s.setupLog = chat::StripAnsi(s.setup->Log());
            s.setup = nullptr;
            CheckAgents(true);
            s.failed = !s.ready.connected;
            if (!s.failed && s.chain && (!s.ready.signedIn || s.authBroken))
            {
               s.chain = false;
               // Making a new account: start the sign-in when the person is back from the sign-up page, not over it.
               if (s.signUp && AppAway())
                  s.signInOnFocus = true;
               else if (const CliSetup::Agent* ag = CliSetup::FindAgent(id))
                  StartSignIn(*ag);
            }
            s.chain = false;
         }
      }

      // ---------------------------------------------------------------- thread

      void SaveNow()
      {
         if (sThread.entries.empty())
            return;
         sThread.updated = (long long)std::time(nullptr);
         chat::SaveThread(ChatsDir(), sThread);
         // Keep the history list current without reading every chat again.
         if (sHistoryLoaded)
         {
            sHistory.erase(std::remove_if(sHistory.begin(), sHistory.end(), [](const chat::ThreadInfo& t) { return t.id == sThread.id; }), sHistory.end());
            sHistory.insert(sHistory.begin(), chat::InfoOf(sThread, ChatsDir() + "/" + sThread.id + ".json"));
         }
      }

      void Push(Entry e)
      {
         sThread.entries.push_back(std::move(e));
         sUi.emplace_back();
         sScrollToEnd = true;
      }

      void InsertAt(int at, Entry e)
      {
         sThread.entries.insert(sThread.entries.begin() + at, std::move(e));
         sUi.insert(sUi.begin() + at, EntryUi());
         for (Run& r : sRuns)
            if (r.steps >= at)
               r.steps++;
         sScrollToEnd = true;
      }

      Entry Make(Entry::Kind kind, const std::string& text, const std::string& agent = std::string())
      {
         Entry e;
         e.kind = kind;
         e.text = text;
         e.agent = agent;
         return e;
      }

      // The code pane beside the chat (see DrawCodeChip).
      struct CodeView
      {
         bool open = false;
         std::string title;
         std::string code;
         std::vector<std::string> lines;
         double copiedAt = -10.0;   // ui-audit-ok: sentinel ("never" time sentinel)
      } sCodeView;

      void NewChat()
      {
         sThread = chat::Thread();
         sThread.id = NewId();
         sUi.clear();
         sAttach.clear();
         sReplyTo.clear();
         sCodeView.open = false;
      }

      void OpenThread(const std::string& path)
      {
         chat::Thread t;
         if (!chat::LoadThread(path, t))
            return;
         sThread = std::move(t);
         sUi.assign(sThread.entries.size(), EntryUi());
         sScrollToEnd = true;
         sCodeView.open = false;
      }

      // ---------------------------------------------------------------- sending

      // `@title` the user typed becomes `@title#index`, so the agent reads one node per name; agent
      // mentions only route the message and leave it.
      std::string PromptFor(const std::string& line, const chat::Parse& p)
      {
         std::vector<chat::Span> spans = p.spans;
         std::sort(spans.begin(), spans.end(), [](const chat::Span& a, const chat::Span& b) { return a.begin < b.begin; });
         std::string out;
         size_t at = 0;
         for (const chat::Span& s : spans)
         {
            if (s.begin < at || s.end > line.size())
               continue;
            if (s.kind == chat::SpanKind::Agent)
            {
               out += line.substr(at, s.begin - at);
               at = s.end;
               if (at < line.size() && line[at] == ' ')
                  at++;
               continue;
            }
            if (s.kind != chat::SpanKind::Node || s.node < 0)
               continue;
            const chat::CatalogNode* n = sCat.Node(s.node);
            const std::string written = line.substr(s.begin, s.end - s.begin);
            if (n == nullptr || written.find('#') != std::string::npos)
               continue;
            const size_t pin = written.find(':');
            out += line.substr(at, s.begin - at) + "@" + n->title + "#" + std::to_string(n->index) + (pin != std::string::npos ? written.substr(pin) : "");
            at = s.end;
         }
         out += line.substr(at);
         while (!out.empty() && std::isspace((unsigned char)out.back()))
            out.pop_back();
         return out;
      }

      void RunDirect(const chat::Parse& p)
      {
         const chat::Snapshot before = Snap();
         json res;
         std::string err;
         bool ok;
         if (p.calls.size() == 1)
            ok = HandleRpcCommand(p.calls[0]["method"], p.calls[0].value("params", json::object()), res, err);
         else
            ok = HandleRpcCommand("batch", { { "calls", p.calls } }, res, err);
         Entry e = Make(Entry::Kind::Change, err);
         e.ok = ok && err.empty();
         e.changes = chat::Diff(before, Snap());
         if (e.changes.empty())
            e.lines = p.cli;
         Push(std::move(e));
      }

      std::vector<chat::Model>& ModelsOf(const std::string& agent);

      void EnsureFieldCoderServer()
      {
         const std::string packDir = Extensions::PackDir("field-coder");
         if (packDir.empty())
            return;
         // Quick local TCP probe to skip spawning when already listening on 127.0.0.1:8099.
#ifdef _WIN32
         {
            WSADATA wsa{};
            if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0)
            {
               SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
               if (s != INVALID_SOCKET)
               {
                  sockaddr_in addr{};
                  addr.sin_family = AF_INET;
                  addr.sin_port = htons(8099);
                  inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
                  const bool alive = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
                  closesocket(s);
                  WSACleanup();
                  if (alive)
                     return;
               }
               else
               {
                  WSACleanup();
               }
            }
         }
#else
         {
            int fd = socket(AF_INET, SOCK_STREAM, 0);
            if (fd >= 0)
            {
               sockaddr_in addr{};
               addr.sin_family = AF_INET;
               addr.sin_port = htons(8099);
               inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
               const bool alive = connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
               close(fd);
               if (alive)
                  return;
            }
         }
#endif
         const std::string manifestPath = packDir + "/runtime.json";
         std::ifstream in(AppPaths::FsPath(manifestPath));
         if (!in)
            return;
         nlohmann::json rt = nlohmann::json::parse(in, nullptr, false);
         if (rt.is_discarded() || !rt.contains("python") || !rt.contains("entry"))
            return;
         const std::string pyPath = packDir + "/" + rt["python"].get<std::string>();
         const std::string entryPath = packDir + "/" + rt["entry"].get<std::string>();
#ifdef _WIN32
         const std::wstring packW = AppPaths::FsPath(packDir).wstring();
         std::wstring cmd = L"\"" + AppPaths::FsPath(pyPath).wstring() + L"\" \"" + AppPaths::FsPath(entryPath).wstring() + L"\" serve --port 8099";
         // Preserve parent process FIELD_CODER_HOME while passing wide Unicode path to child.
         const DWORD prevLen = GetEnvironmentVariableW(L"FIELD_CODER_HOME", nullptr, 0);
         std::wstring prevHome;
         if (prevLen > 0)
         {
            prevHome.resize(prevLen);
            GetEnvironmentVariableW(L"FIELD_CODER_HOME", prevHome.data(), prevLen);
         }
         SetEnvironmentVariableW(L"FIELD_CODER_HOME", packW.c_str());
         STARTUPINFOW si{};
         si.cb = sizeof(si);
         PROCESS_INFORMATION pi{};
         if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP | CREATE_NO_WINDOW, nullptr, packW.c_str(), &si, &pi))
         {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
         }
         SetEnvironmentVariableW(L"FIELD_CODER_HOME", prevLen > 0 ? prevHome.c_str() : nullptr);
#else
         const pid_t pid = fork();
         if (pid == 0)
         {
            setsid();
            const int nullFd = open("/dev/null", O_RDWR);
            if (nullFd >= 0)
            {
               dup2(nullFd, STDIN_FILENO);
               dup2(nullFd, STDOUT_FILENO);
               dup2(nullFd, STDERR_FILENO);
               if (nullFd > 2)
                  close(nullFd);
            }
            setenv("FIELD_CODER_HOME", packDir.c_str(), 1);
            char* const argv[] = {
               const_cast<char*>(pyPath.c_str()),
               const_cast<char*>(entryPath.c_str()),
               const_cast<char*>("serve"),
               const_cast<char*>("--port"),
               const_cast<char*>("8099"),
               nullptr
            };
            execv(pyPath.c_str(), argv);
            _exit(127);
         }
#endif
      }

      void StartRun(const std::string& agent, const std::string& prompt, const std::vector<std::string>& dirs, bool retried = false)
      {
         Run r;
         r.agent = agent;
         r.prompt = prompt;
         r.dirs = dirs;
         r.retried = retried;
         if (agent == "custom" || agent == "field-coder")
         {
            const auto& prefs = CliSetup::Prefs();
            chat::OpenAIAgentRun::Options o;
            if (agent == "field-coder")
            {
               EnsureFieldCoderServer();
               o.baseUrl = "http://127.0.0.1:8099/v1";
               o.model = "field-coder";
            }
            else
            {
               o.baseUrl = prefs.customBaseUrl;
               o.model = prefs.customModel;
               Platform::SecretLoad("custom_agent_api_key", o.apiKey);
            }
            o.systemPrompt = chat::Briefing();
            for (const Entry& e : sThread.entries)
            {
               if (e.kind == Entry::Kind::User && !e.text.empty())
                  o.history.emplace_back("user", e.text);
               else if (e.kind == Entry::Kind::Agent && !e.text.empty())
                  o.history.emplace_back("assistant", e.text);
            }
            if (!o.history.empty() && o.history.back().first == "user" && o.history.back().second == prompt)
               o.history.pop_back();
            o.userPrompt = prompt;
            o.maxSteps = 12;
            r.customRun = chat::OpenAIAgentRun::Start(o);
            r.steps = (int)sThread.entries.size();
            Push(Make(Entry::Kind::Steps, "", agent));
            r.startAt = ImGui::GetTime();
            sRuns.push_back(std::move(r));
            return;
         }
         KindOf(agent, r.kind);
         chat::Session& s = sThread.sessions[agent];
         if (s.id.empty() && r.kind == chat::AgentKind::Claude)
            s.id = NewId();
         chat::AgentRun::Options o;
         o.kind = r.kind;
         chat::TurnOptions to;
         {
            const auto& prefs = CliSetup::Prefs();
            const auto m = prefs.models.find(agent);
            if (m != prefs.models.end())
               to.model = chat::ResolveModel(r.kind, ModelsOf(agent), m->second);
            to.folderAccess = prefs.folderAccess;
            to.folders = prefs.folders;
            to.commands = prefs.commands;
         }
         o.argv = chat::AgentArgs(r.kind, s.live ? prompt : chat::Briefing() + prompt, s.id, s.live, dirs, to);
         TerminalCommandEnv(o.env, o.cwd);
         if (!CliSetup::Prefs().workspace.empty() && std::filesystem::is_directory(CliSetup::Prefs().workspace))
            o.cwd = CliSetup::Prefs().workspace;
         r.run = chat::AgentRun::Start(o);
         r.steps = (int)sThread.entries.size();
         Push(Make(Entry::Kind::Steps, "", agent));
         r.startAt = ImGui::GetTime();
         sRuns.push_back(std::move(r));
      }

      // `/command`: most answer here with no agent; /explain, /check and /docs go to one with where to look.
      // True when it was handled completely.
      bool HandleSlash(const std::string& line, const std::string& name, const std::string& arg, std::string& agentPrompt)
      {
         const auto say = [&](const std::string& text)
         {
            if (sThread.title.empty())
               sThread.title = chat::TitleFor(line);
            Push(Make(Entry::Kind::User, line));
            if (!text.empty())
               Push(Make(Entry::Kind::Note, text));
            sInput.clear();
            SaveNow();
         };
         bool known = false;
         for (const chat::SlashCommand& c : chat::SlashCommands())
            known = known || name == c.name;
         if (!known)
         {
            say("");
            Push(Make(Entry::Kind::Error, std::string(T("Not a command: /")) + name + ". " + T("Type /help to see them.")));
            return true;
         }
         if (name == "new")
         {
            sInput.clear();
            SaveNow();
            NewChat();
            return true;
         }
         if (name == "agent")
         {
            std::string id = chat::Lower(arg);
            for (const CliSetup::Agent& a : CliSetup::Agents())
               if (chat::Lower(a.name) == id)
                  id = a.id;
            if (!Ready(id))
            {
               say("");
               Push(Make(Entry::Kind::Error, arg.empty() ? std::string(T("Which agent? claude, chatgpt or gemini.")) : std::string(T("Not ready: ")) + arg));
               return true;
            }
            CliSetup::Prefs().agent = id;
            SaveCliConfig();
            say(std::string(T("Now talking to ")) + AgentName(id) + ".");
            return true;
         }
         if (name == "model")
         {
            const std::string cur = DefaultAgent();
            chat::AgentKind kind;
            if (cur.empty() || !KindOf(cur, kind))
            {
               say("");
               Push(Make(Entry::Kind::Error, T("Set up an agent first.")));
               return true;
            }
            const std::vector<chat::Model>& list = ModelsOf(cur);
            const std::string id = chat::ResolveModel(kind, list, arg);
            std::string shown = id;
            if (id.empty())
               CliSetup::Prefs().models.erase(cur);
            else
            {
               CliSetup::Prefs().models[cur] = id;
               for (const chat::Model& m : list)
                  if (m.id == id && !m.label.empty())
                     shown = m.label;
            }
            SaveCliConfig();
            say(std::string(AgentName(cur)) + T(" will use ") + (id.empty() ? std::string(T("its default model")) : shown) + ".");
            return true;
         }
         if (name == "undo")
            return false;  // runs as the direct command `undo`
         const std::string answer = chat::SlashAnswer(name, arg);
         if (!answer.empty())
         {
            say(answer);
            return true;
         }
         agentPrompt = chat::SlashPrompt(name, arg);
         if (agentPrompt.empty())
         {
            say("");
            Push(Make(Entry::Kind::Error, std::string(T("Add a question: /")) + name + " …"));
            return true;
         }
         return false;
      }

      // The reply card's words as "> " quote lines (the form agents and the log already read), then the card goes.
      std::string TakeReply()
      {
         std::string q;
         for (size_t i = 0; !sReplyTo.empty();)
         {
            const size_t e = sReplyTo.find('\n', i);
            q += "> " + sReplyTo.substr(i, e == std::string::npos ? std::string::npos : e - i) + "\n";
            if (e == std::string::npos)
               break;
            i = e + 1;
         }
         sReplyTo.clear();
         return q.empty() ? q : q + "\n";
      }

      void Send()
      {
         std::string line = sInput;
         while (!line.empty() && std::isspace((unsigned char)line.back()))
            line.pop_back();
         if (line.empty() && sAttach.empty())
            return;
         if (Busy())
         {
            line = TakeReply() + line;
            sQueue.push_back({ line, sAttach });
            sInput.clear();
            sAttach.clear();
            return;
         }
         if (CliSetup::Config& prefs = CliSetup::Prefs(); !prefs.tried)
         {
            prefs.tried = true;
            SaveCliConfig();
         }
         RefreshCatalog(true);
         std::string slashPrompt;
         {
            std::string sn, sa;
            if (sAttach.empty() && chat::ParseSlash(line, sn, sa))
            {
               if (HandleSlash(line, sn, sa, slashPrompt))
                  return;
               if (slashPrompt.empty() && sn == "undo")
                  line = "undo";
            }
         }
         line = TakeReply() + line;
         const chat::Parse p = chat::ParseLine(line, sCat);
         Entry user = Make(Entry::Kind::User, line);
         user.files = sAttach;
         if (sThread.title.empty())
            sThread.title = chat::TitleFor(!line.empty() ? line : std::filesystem::path(AppPaths::FsPath(sAttach[0])).filename().u8string());
         Push(std::move(user));
         const std::vector<std::string> files = sAttach;
         sInput.clear();
         sAttach.clear();
         sDismissed.clear();
         if (p.direct && files.empty())
         {
            RunDirect(p);
            SaveNow();
            return;
         }
         std::vector<std::string> agents;
         for (const chat::Span& s : p.spans)
            if (s.kind == chat::SpanKind::Agent)
            {
               const std::string id = s.key == "agent" ? DefaultAgent() : s.key;
               if (!id.empty() && std::find(agents.begin(), agents.end(), id) == agents.end())
                  agents.push_back(id);
            }
         if (agents.empty())
         {
            const std::string id = DefaultAgent();
            if (id.empty())
            {
               Push(Make(Entry::Kind::Error, T("Set up an agent first.")));
               SaveNow();
               return;
            }
            agents.push_back(id);
         }
         std::string prompt = slashPrompt.empty() ? PromptFor(line, p) : slashPrompt;
         if (prompt.empty())
            prompt = "Look at the attached files.";  // to the agent, not the user
         prompt = chat::WithFiles(prompt, files);
         const std::vector<std::string> dirs = chat::FileDirs(files);
         sBefore = Snap();
         sUserTurned.clear();
         sCheck = Check();
         sCheck.in.ask = line;
         Patch::WriteText(BuildPatchData(), sCheck.in.before);
         // The user's message is the last entry: each agent also gets what it missed of the chat before it.
         const int upto = (int)sThread.entries.size() - 1;
         for (const std::string& id : agents)
         {
            if (!Ready(id))
            {
               char note[160];
               std::snprintf(note, sizeof note, T("%s is not set up."), AgentName(id));
               Push(Make(Entry::Kind::Error, note, id));
               continue;
            }
            StartRun(id, chat::MissedHistory(sThread, id, upto, [](const std::string& a) { return std::string(AgentName(a)); }) + prompt, dirs);
         }
         SaveNow();
      }

      // One agent's turn ended: its answer replaces its Working row when it ran nothing, else goes under it.
      void FinishRun(Run& r)
      {
         // The agent lost the conversation (Claude keeps them per folder): start a new one with the briefing,
         // once, instead of showing an error the user cannot act on.
         if (r.error && !r.retried && r.answer.empty() && chat::LostSession(r.errorText))
         {
            sThread.sessions.erase(r.agent);
            sRetry.push_back(r);
            r.error = false;
            r.errorText.clear();
            r.denied.clear();
         }
         Entry& steps = sThread.entries[(size_t)r.steps];
         int at = r.steps + 1;
         if (steps.lines.empty())
         {
            sThread.entries.erase(sThread.entries.begin() + r.steps);
            sUi.erase(sUi.begin() + r.steps);
            for (Run& o : sRuns)
               if (o.steps > r.steps)
                  o.steps--;
            at = r.steps;
         }
         if (r.usage.Total() > 0)
         {
            CliSetup::Config::Usage& u = CliSetup::Prefs().usage[r.agent];
            u.turns++;
            u.input += r.usage.input;
            u.cached += r.usage.cached;
            u.output += r.usage.output;
            u.cost += r.usage.cost;
            CliSetup::SaveConfig(CliSetup::PathsFor(AppPaths::AppSupportDir(), CliSetup::CurrentOs()).config, CliSetup::Prefs());
         }
         if (!r.error && r.cut.empty() && sCheck.agent.empty())
            sCheck.agent = r.agent;
         if (!r.answer.empty())
         {
            Entry a = Make(Entry::Kind::Agent, r.answer, r.agent);
            a.tokens = r.usage.Total();
            a.cached = r.usage.cached;
            InsertAt(at++, std::move(a));
         }
         if (r.error)
         {
            // Plain words for what went wrong; a "sign in" error flips the agent back to Sign in.
            const chat::Friendly f = chat::Explain(AgentName(r.agent), r.errorText);
            if (f.kind == chat::Friendly::Kind::SignIn || f.kind == chat::Friendly::Kind::Terms)
               sAgents[r.agent].authBroken = true;
            char note[300];
            const std::string why = f.kind != chat::Friendly::Kind::Other ? f.text : r.errorText.empty() ? std::string(T("stopped with an error.")) : r.errorText;
            std::snprintf(note, sizeof note, "%s: %s", AgentName(r.agent), why.c_str());
            Entry err = Make(Entry::Kind::Error, note, r.agent);
            if (f.kind == chat::Friendly::Kind::Other || r.errorText.size() > why.size())
               err.detail = chat::StripAnsi(r.errorText);
            InsertAt(at++, std::move(err));
         }
         for (const std::string& d : r.denied)
            InsertAt(at++, Make(Entry::Kind::Note, std::string(T("Not allowed:")) + " " + d, r.agent));
      }

      void SendQueued();

      // Under a "Not allowed: …" note: one click to allow that command or folder from now on, and the Settings page
      // that lists what agents may run and open.
      void DrawDeniedFix(const Entry& e, int i)
      {
         const std::string denied = e.text.substr(std::strlen(T("Not allowed:")) + 1);
         const chat::DeniedFix fix = chat::FixFor(denied);
         auto& prefs = CliSetup::Prefs();
         auto& list = fix.kind == chat::DeniedFix::Kind::Folder ? prefs.folders : prefs.commands;
         const bool have = fix.kind != chat::DeniedFix::Kind::None && std::find(list.begin(), list.end(), fix.value) != list.end();
         ImGui::PushID(i);
         ImGui::PushID("deny");
         if (fix.kind != chat::DeniedFix::Kind::None)
         {
            std::string label = have ? std::string(T("Allowed")) : fix.kind == chat::DeniedFix::Kind::Folder ? std::string(T("Allow folder")) : std::string(T("Allow")) + " " + fix.value;
            Ui::BeginDisabled(have);
            if (ChipButton::Draw(label.c_str(), !have))
            {
               list.push_back(fix.value);
               SaveCliConfig();
            }
            Ui::EndDisabled();
            FormParts::Inline(0.0f, tok::space_2);
         }
         if (ChipButton::Draw(T("Settings"), false))
         {
            json r;
            std::string err;
            HandleRpcCommand("panel", { { "name", "settings/agents" }, { "open", true } }, r, err);
         }
         ImGui::PopID();
         ImGui::PopID();
      }

      void FinishTurn();
      void CheckDone();
      // ---------------------------------------------------------------- the check after a turn

      void CheckCleanUp()
      {
         if (sCheck.child != nullptr)
            sCheck.child->Stop(), sCheck.child = nullptr;
         std::error_code ec;
         if (!sCheck.dir.empty())
            std::filesystem::remove_all(sCheck.dir, ec);
         sCheck.dir.clear();
         sCheck.active = false;
      }

      // The next headless run. False when none are left or it could not start.
      bool CheckStep()
      {
         if (sCheck.steps.empty() || !sCheck.wrote)
            return false;
         const bool sound = sCheck.steps.front();
         const std::string patch = (sCheck.dir / "patch.inf").u8string();
         const std::string status = (sCheck.dir / (sound ? "sound.json" : "picture.json")).u8string();
         chat::AgentRun::Options o;
         o.raw = true;
         o.argv = { Platform::ExecutablePath(), sound ? "--audio-summary" : "--frame", patch };
         if (sound)
            o.argv.insert(o.argv.end(), { (sCheck.dir / "audio.json").u8string(), "--duration", "6" });
         else
            o.argv.insert(o.argv.end(), { "1", (sCheck.dir / "frame.png").u8string() });
         o.argv.insert(o.argv.end(), { "--json", status, "--timeout", "30" });
         sCheck.child = chat::AgentRun::Start(o);
         sCheck.startedAt = ImGui::GetTime();
         return true;
      }

      // Nothing runs when the turn changed nothing that sounds or shows, failed, or was stopped.
      bool StartCheck()
      {
         if (sCheck.agent.empty() || sQueueHold || sCheck.in.before.empty())
         {
            sCheck.incomplete = sCheck.repaired;  // stopped during the repair: nothing says it worked
            return false;
         }
         Patch::WriteText(BuildPatchData(), sCheck.in.after);
         sCheck.in.livePicture = sCheck.in.liveSound = FindHardwareDrivenNode() != nullptr;
         for (const GraphNode& g : gNodes)
            sCheck.in.liveSound = sCheck.in.liveSound || g.node->IsLiveInput();
         sCheck.plan = chat::PlanCheck(sCheck.in);
         sCheck.problems = sCheck.plan.problems;
         sCheck.incomplete = false;
         sCheck.steps.clear();
         if (sCheck.plan.sound)
            sCheck.steps.push_back(true);
         if (sCheck.plan.picture)
            sCheck.steps.push_back(false);
         if (sCheck.steps.empty() && sCheck.problems.empty())
            return false;
         std::error_code ec;
         sCheck.dir = std::filesystem::temp_directory_path(ec) / ("infinite-check-" + NewId());
         std::string error;
         sCheck.wrote = std::filesystem::create_directories(sCheck.dir, ec) &&
                        AppPaths::WriteFileAtomic((sCheck.dir / "patch.inf").u8string(), sCheck.in.after, error);
         sCheck.incomplete = !sCheck.wrote && !sCheck.steps.empty();
         sCheck.active = true;
         if (!CheckStep())
            CheckDone();
         return true;
      }

      // Every run is in: repair once, or finish the turn and say what is left.
      void CheckDone()
      {
         CheckCleanUp();
         if (!sCheck.problems.empty() && !sCheck.repaired && !sQueueHold && Ready(sCheck.agent))
         {
            sCheck.repaired = true;
            Push(Make(Entry::Kind::Note, std::string(T("Checked the result and asked for one fix:")) + "\n" + chat::CheckLines(sCheck.problems), sCheck.agent));
            const std::string prompt = chat::RepairPrompt(sCheck.problems);
            sCheck.problems.clear();
            StartRun(sCheck.agent, prompt, {});
            SaveNow();
            return;
         }
         FinishTurn();
      }

      void PollCheck()
      {
         if (sQueueHold)
         {
            // Stop: the change stands as it is, unchecked.
            CheckCleanUp();
            sCheck.problems.clear();
            sCheck.incomplete = true;
            FinishTurn();
            return;
         }
         std::vector<chat::AgentEvent> events;
         sCheck.child->Poll(events);
         const bool late = ImGui::GetTime() - sCheck.startedAt > chat::kCheckRunSeconds;
         if (!sCheck.child->Done() && !late)
            return;
         sCheck.child->Stop();
         sCheck.child = nullptr;
         const bool sound = sCheck.steps.front();
         sCheck.steps.erase(sCheck.steps.begin());
         std::ifstream file(AppPaths::FsPath((sCheck.dir / (sound ? "sound.json" : "picture.json")).u8string()));
         const nlohmann::json status = file ? nlohmann::json::parse(file, nullptr, false) : nlohmann::json();
         file.close();
         if (!status.is_object())
            sCheck.incomplete = true;
         for (const chat::CheckProblem& p : chat::ReadCheckStatus(status, sCheck.in, sound))
            sCheck.problems.push_back(p);
         if (!CheckStep())
            CheckDone();
      }


      void PollRuns()
      {
         if (sCheck.active)
         {
            PollCheck();
            return;
         }
         if (sRuns.empty())
            return;
         for (Run& r : sRuns)
         {
            if (r.run == nullptr && r.customRun == nullptr)
               continue;
            std::vector<chat::AgentEvent> events;
            if (r.customRun != nullptr)
            {
               r.customRun->Poll(events, [](const std::string& method, const nlohmann::json& params, nlohmann::json& res, std::string& err) {
                  return HandleRpcCommand(method, params, res, err);
               });
            }
            else
            {
               r.run->Poll(events);
               // Once a second: a turn that asks for a sign-in waits for input nobody can type, and one that has
               // printed nothing for a long time is stuck. Either is ended here and said plainly.
               const double now = ImGui::GetTime();
               if (r.activeAt < 0.0)
                  r.activeAt = now;
               if (r.cut.empty() && now - r.checkedAt >= 1.0)
               {
                  r.checkedAt = now;
                  const unsigned long long b = r.run->Bytes();
                  if (b != r.bytes)
                     r.bytes = b, r.activeAt = now;
                  if (chat::WaitsForSignIn(r.run->Log()))
                     r.cut = "not signed in";
                  else if (now - r.activeAt > kTurnSilentSeconds)
                     r.cut = T("It stopped responding, so the chat ended the turn. Try again.");
                  if (!r.cut.empty())
                     r.run->Stop();
               }
            }
            Entry& steps = sThread.entries[(size_t)r.steps];
            for (const chat::AgentEvent& e : events)
               switch (e.kind)
               {
                  case chat::AgentEvent::Kind::Session:
                     sThread.sessions[r.agent] = { e.text, true };
                     break;
                  case chat::AgentEvent::Kind::Text:
                     // Only the last text is the answer; what came before is part of the work.
                     if (!r.answer.empty())
                     {
                        steps.marks.resize(steps.lines.size(), chat::kStepRan);
                        steps.lines.push_back(r.answer.substr(0, r.answer.find('\n')));
                        steps.marks.push_back(chat::kStepNote);
                     }
                     r.answer = e.text;
                     break;
                  case chat::AgentEvent::Kind::Tool:
                     steps.marks.resize(steps.lines.size(), chat::kStepRan);
                     steps.lines.push_back(e.text);
                     steps.marks.push_back(chat::kStepRan);
                     break;
                  case chat::AgentEvent::Kind::ToolResult:
                     if (e.error)
                     {
                        steps.ok = false;
                        // The result belongs to the last command started.
                        steps.marks.resize(steps.lines.size(), chat::kStepRan);
                        for (size_t k = steps.marks.size(); k-- > 0;)
                           if (steps.marks[k] != chat::kStepNote)
                           {
                              steps.marks[k] = chat::kStepFailed;
                              break;
                           }
                     }
                     break;
                  case chat::AgentEvent::Kind::End:
                     r.error = e.error;
                     r.errorText = e.text;
                     r.denied = e.denied;
                     r.usage = e.usage;
                     break;
               }
            const bool isDone = r.customRun != nullptr ? r.customRun->Done() : r.run->Done();
            if (isDone)
            {
               r.run = nullptr;
               r.customRun = nullptr;
               if (!r.cut.empty())
                  r.error = true, r.errorText = r.cut;
               FinishRun(r);
            }
         }
         for (const Run& again : sRetry)
            StartRun(again.agent, again.prompt, again.dirs, true);
         sRetry.clear();
         bool all = true;
         for (const Run& r : sRuns)
            all = all && r.run == nullptr && r.customRun == nullptr;
         if (!all)
            return;
         sRuns.clear();
         if (StartCheck())
            return;
         FinishTurn();
      }

      // The turn is over: what changed, then whatever is still wrong with it.
      void FinishTurn()
      {
         Entry change = Make(Entry::Kind::Change, "");
         change.changes = chat::Diff(sBefore, Snap());
         // What the user turned on a change card while the agent ran is theirs, not the agent's.
         change.changes.erase(std::remove_if(change.changes.begin(), change.changes.end(),
                                             [](const chat::ChangeLine& l) { return !l.key.empty() && sUserTurned.count({ l.node, l.key }) > 0; }),
                              change.changes.end());
         sUserTurned.clear();
         if (!change.changes.empty())
            Push(std::move(change));
         if (!sCheck.problems.empty())
            Push(Make(Entry::Kind::Error, std::string(T("Still wrong:")) + "\n" + chat::CheckLines(sCheck.problems), sCheck.agent));
         else if (sCheck.incomplete)
            Push(Make(Entry::Kind::Note, T("The result could not be checked."), sCheck.agent));
         else if (sCheck.repaired)
            Push(Make(Entry::Kind::Note, T("Checked again: the problem is fixed."), sCheck.agent));
         sCheck = Check();
         SaveNow();
         SendQueued();
      }

      // The turn ended: the next queued message goes now; after Stop, all of them go back to the box.
      void SendQueued()
      {
         if (sQueue.empty())
         {
            sQueueHold = false;
            return;
         }
         if (sQueueHold)
         {
            std::string back;
            for (const Queued& q : sQueue)
            {
               back += (back.empty() ? "" : "\n") + q.text;
               for (const std::string& f : q.files)
                  if (std::find(sAttach.begin(), sAttach.end(), f) == sAttach.end())
                     sAttach.push_back(f);
            }
            sInput = sInput.empty() ? back : back + "\n" + sInput;
            sQueue.clear();
            sQueueHold = false;
            sRefocus = sCursorToEnd = true;
            return;
         }
         Queued next = std::move(sQueue.front());
         sQueue.erase(sQueue.begin());
         std::string keep = std::move(sInput);
         std::vector<std::string> keepFiles = std::move(sAttach);
         sInput = next.text;
         sAttach = next.files;
         Send();
         sInput = std::move(keep);
         sAttach = std::move(keepFiles);
      }

      // Queued messages: a tray tucked on top of the composer, one row each. The clock sits over the composer's +,
      // the × over Send, so the tray and the box share one set of columns. Click a row to edit it, × to drop it.
      float QueueHeight() { return sQueue.empty() ? 0.0f : (float)sQueue.size() * kQueueRowH + tok::chat_queue_height_ratio * kQueuePad; }

      void DrawQueue(float width)
      {
         if (sQueue.empty())
            return;
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const ImVec2 at = ImGui::GetCursorScreenPos();
         const float inset = tok::radius_control * tok::chat_inset_ratio;  // the composer's corner: the tray meets its straight edge
         const ImVec2 t0(at.x + inset, at.y), t1(at.x + width - inset, at.y + QueueHeight());
         Surface::Well(dl, t0, t1, Surface::Tone::Band, tok::radius_control * tok::chat_queue_ratio, ImDrawFlags_RoundCornersTop);
         {  // open outline (no bottom edge: the tray sits on the composer)
            const float r = tok::radius_control * tok::chat_r_ratio;
            const ImVec2 a(t0.x + tok::px_align, t0.y + tok::px_align), b(t1.x - tok::px_align, t1.y);
            dl->PathClear();
            dl->PathLineTo(ImVec2(a.x, b.y));
            dl->PathArcTo(ImVec2(a.x + r, a.y + r), r, IM_PI, IM_PI * tok::chat_arc_scale);
            dl->PathArcTo(ImVec2(b.x - r, a.y + r), r, IM_PI * tok::chat_arc_scale, IM_PI * tok::chat_queue_ratio);
            dl->PathLineTo(ImVec2(b.x, b.y));
            dl->PathStroke(TextTint(tok::chat_path_shade), ImDrawFlags_None, 1.0f);
         }
         const float leftC = std::floor(t0.x + tok::space_3 + tok::chat_queue_gap);
         const float rightC = std::floor(t1.x - tok::space_3 - tok::chat_queue_gap);
         int take = -1, drop = -1;
         for (size_t i = 0; i < sQueue.size(); i++)
         {
            const ImVec2 p(t0.x, at.y + kQueuePad + kQueueRowH * (float)i);
            const float rowW = t1.x - t0.x;
            const float xW = tok::chat_x_w_ratio * (t1.x - rightC);
            ImGui::SetCursorScreenPos(p);
            ImGui::PushID((int)i);
            const bool row = UiInteract::Hit("##queued", ImVec2(rowW - xW, kQueueRowH));
            const bool hot = ImGui::IsItemHovered();
            FormParts::Inline(0.0f, 0.0f);
            const bool x = UiInteract::Hit("##unqueue", ImVec2(xW, kQueueRowH));
            const bool xHot = ImGui::IsItemHovered();
            ImGui::PopID();
            if (row)
               take = (int)i;
            if (x)
               drop = (int)i;
            const float cy = std::floor(p.y + kQueueRowH * 0.5f);
            if (hot)
               Surface::Well(dl, ImVec2(p.x + tok::space_0_75, p.y), ImVec2(p.x + rowW - tok::space_0_75, p.y + kQueueRowH), Surface::Tone::Rest);
            glyph::Draw(dl, ImVec2(leftC, cy), tok::icon_control, Dim(), IconsInfinite::History);
            const float tx = leftC + tok::chat_tx_gap + tok::space_2, ty = cy - ImGui::GetFontSize() * 0.5f;
            std::string one = sQueue[i].text.substr(0, sQueue[i].text.find('\n'));
            if (!sQueue[i].files.empty())
               one += (one.empty() ? "" : "  ") + std::string("+") + std::to_string(sQueue[i].files.size());
            Ui::PushTextTone(ImGui::ColorConvertU32ToFloat4(hot ? ImGui::GetColorU32(ImGuiCol_Text) : TextTint(tok::chat_queue_shade)));
            const float textEnd = rightC - tok::chat_text_end_gap - tok::space_2;
            ImGui::RenderTextEllipsis(dl, ImVec2(tx, ty), ImVec2(textEnd, p.y + kQueueRowH), textEnd, one.c_str(), nullptr, nullptr);
            ImGui::PopStyleColor();
            glyph::Draw(dl, ImVec2(rightC, cy), tok::icon_control, xHot ? ImGui::GetColorU32(ImGuiCol_Text) : Dim(), IconsInfinite::Close);
            if (hot)
               Tip::Show("%s", T("Edit"));
            else if (xHot)
               Tip::Show("%s", T("Remove"));
         }
         ImGui::SetCursorScreenPos(ImVec2(at.x, t1.y));
         if (take >= 0)
         {
            Queued q = std::move(sQueue[(size_t)take]);
            sQueue.erase(sQueue.begin() + take);
            sInput = sInput.empty() ? q.text : q.text + "\n" + sInput;
            for (const std::string& f : q.files)
               if (std::find(sAttach.begin(), sAttach.end(), f) == sAttach.end())
                  sAttach.push_back(f);
            sRefocus = sCursorToEnd = true;
         }
         else if (drop >= 0)
            sQueue.erase(sQueue.begin() + drop);
      }

      // ---------------------------------------------------------------- dropdown

      // 0 best; -1 no match. `want` is lower case.
      int Score(const std::string& text, const std::string& want)
      {
         if (want.empty())
            return 1;
         const std::string t = chat::Lower(text);
         if (t.rfind(want, 0) == 0)
            return 0;
         const size_t at = t.find(want);
         if (at == std::string::npos)
            return -1;
         return at > 0 && !std::isalnum((unsigned char)t[at - 1]) ? 1 : 2;
      }

      std::string ValueText(const chat::CatalogParam& p) { return chat::ShownValue(p); }

      std::string Num(float v, bool integer)
      {
         char buf[32];
         if (integer)
            std::snprintf(buf, sizeof buf, "%d", (int)std::lround(v));
         else
            std::snprintf(buf, sizeof buf, "%s", UiFmt::G4(v).c);
         return buf;
      }

      std::string ParamTip(const chat::CatalogParam& p)
      {
         std::string tip = p.label.empty() ? p.key : p.label;
         if (p.kind == "float" || p.kind == "int")
            tip += "   " + Num(p.min, p.kind == "int") + " – " + Num(p.max, p.kind == "int");
         if (p.modulated)
            tip += std::string("   ") + T("modulated");
         if (p.expression)
            tip += std::string("   ") + T("formula");
         return tip;
      }

      // The shortest `@` text that names exactly this node.
      std::string RefText(const chat::CatalogNode& n)
      {
         int same = 0;
         for (const chat::CatalogNode& o : sCat.nodes)
            same += chat::Lower(o.title) == chat::Lower(n.title);
         for (const chat::CatalogNode& o : sCat.nodes)
            if (&o != &n && same == 1 && chat::Lower(o.type) == chat::Lower(n.title) && o.title != n.title)
               same++;  // a type of that name would win the lookup
         return "@" + n.title + (same == 1 ? "" : "#" + std::to_string(n.index));
      }

      void AddNodes(std::vector<Cand>& out, const std::string& want, bool modulatorsFirst, int skip)
      {
         std::vector<std::pair<int, Cand>> ranked;
         for (const chat::CatalogNode& n : sCat.nodes)
         {
            if (n.index == skip)
               continue;
            int s = Score(n.title, want);
            if (s < 0)
               s = Score(n.type, want) >= 0 ? 3 : Score(std::to_string(n.index), want) == 0 ? 3 : -1;
            if (s < 0)
               continue;
            const bool sel = std::find(sCat.selected.begin(), sCat.selected.end(), n.index) != sCat.selected.end();
            Cand c;
            c.insert = RefText(n) + " ";
            c.label = n.title;
            c.detail = (n.type != n.title ? n.type + "  " : std::string()) + "#" + std::to_string(n.index);
            c.dot = CategoryU32(n.category);
            ranked.push_back({ s * 4 + (modulatorsFirst && !n.modulator ? 2 : 0) + (sel ? 0 : 1), c });
         }
         std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
         for (auto& r : ranked)
            out.push_back(r.second);
      }

      void AddAgents(std::vector<Cand>& out, const std::string& want)
      {
         for (const CliSetup::Agent& a : CliSetup::Agents())
         {
            // Offered by the name people use: @gemini, @chatgpt; the tool's own id still matches.
            const std::string handle = chat::Lower(AgentName(a.id));
            if (Ready(a.id) && (Score(handle, want) >= 0 || Score(a.id, want) >= 0 || Score(a.name, want) >= 0))
               out.push_back({ "@" + handle + " ", handle, a.name, "", tok::U32(tok::pin_pred, Light()), false });
         }
         if (Ready("custom") && (Score("custom", want) >= 0))
            out.push_back({ "@custom ", "custom", "Custom", "", tok::U32(tok::pin_pred, Light()), false });
         if (Ready("field-coder") && (Score("field-coder", want) >= 0 || Score("fieldcoder", want) >= 0 || Score("local", want) >= 0))
            out.push_back({ "@field-coder ", "field-coder", "Field Coder", "Offline local model", tok::U32(tok::pin_pred, Light()), false });
      }

      // Rows read key then value; the label is in the tooltip, so nothing wraps or crowds.
      void AddParams(std::vector<Cand>& out, const chat::CatalogNode& n, const std::string& want)
      {
         std::vector<std::pair<int, Cand>> ranked;
         for (const chat::CatalogParam& p : n.params)
         {
            if (chat::IsInternal(p))
               continue;
            const int a = Score(p.key, want), b = Score(p.label, want);
            const int s = a >= 0 && b >= 0 ? std::min(a, b) : std::max(a, b);
            if (s < 0)
               continue;
            Cand c;
            c.insert = p.key + " ";
            c.label = p.key;
            c.detail = ValueText(p);
            c.tip = ParamTip(p);
            if (p.modulated)
               c.dot = tok::U32(tok::pin_mod, Light());
            else if (p.expression)
               c.dot = tok::U32(tok::pin_expr, Light());
            ranked.push_back({ s * 2 + (p.kind.empty() ? 1 : 0), c });
         }
         std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
         for (auto& r : ranked)
            out.push_back(r.second);
      }

      // What each word does, said plainly beside it in the list.
      const char* WordHint(const std::string& w)
      {
         static const std::map<std::string, const char*> kHint = {
            { "add", "put a new node on the canvas" },     { "connect", "wire one node into another" },
            { "remove", "delete a node" },                 { "bypass", "skip a node, keep its place" },
            { "unbypass", "turn a skipped node back on" }, { "undo", "take back the last change" },
            { "redo", "bring it back" },                   { "to", "into this node" },
            { "modulate", "let a source move a control" }, { "set", "give a control a value" },
            { "on", "" },                                  { "off", "" } };
         const auto it = kHint.find(chat::Lower(w));
         return it != kHint.end() ? it->second : "";
      }

      void AddWords(std::vector<Cand>& out, const std::vector<std::string>& words, const std::string& want)
      {
         for (const std::string& w : words)
            if (Score(w, want) >= 0 && chat::Lower(w) != want)
               out.push_back({ w + " ", w, WordHint(w), "", 0, false });
      }

      // `/name` being typed as the whole first word: the completion replaces from the start.
      bool SlashTyping() { return !sInput.empty() && sInput[0] == '/' && sInput.find_first_of(" \t\n") == std::string::npos; }

      bool SlashModelTyping(std::string& arg)
      {
         if (sInput.empty() || sInput[0] != '/' || SlashTyping())
            return false;
         std::string sn;
         return chat::ParseSlash(sInput, sn, arg) && sn == "model";
      }

      size_t ReplaceFrom()
      {
         std::string sa;
         return SlashTyping() || SlashModelTyping(sa) ? 0 : sParse.partialBegin;
      }

      std::vector<Cand> Candidates(const chat::Parse& p)
      {
         std::vector<Cand> out;
         if (SlashTyping())
         {
            for (const chat::SlashCommand* c : chat::MatchSlash(sInput.substr(1)))
               out.push_back({ "/" + std::string(c->name) + " ", "/" + std::string(c->name), c->summary, "", 0, false });
            return out;
         }
         if (std::string sa; SlashModelTyping(sa))
         {
            const std::string cur = DefaultAgent();
            const std::string want = chat::Lower(sa);
            if (!cur.empty())
               for (const chat::Model& m : ModelsOf(cur))
                  if (!m.id.empty() && (Score(m.id, want) >= 0 || Score(m.label, want) >= 0 || (!m.full.empty() && Score(m.full, want) >= 0)))
                     out.push_back({ "/model " + m.id, m.label.empty() ? m.id : m.label, m.id, "", 0, false });
            return out;
         }
         std::string want = chat::Lower(p.partial);
         const bool at = !want.empty() && want[0] == '@';
         if (at)
            want = want.substr(1);
         const chat::CatalogNode* node = sCat.Node(p.slotNode);
         switch (p.slot)
         {
            case chat::Slot::Start:
               if (at)
               {
                  AddNodes(out, want, false, -1);
                  AddAgents(out, want);
               }
               else if (!want.empty())
                  AddWords(out, { "add", "connect", "remove", "bypass", "unbypass", "undo", "redo" }, want);
               break;
            case chat::Slot::Node:
               AddNodes(out, want, false, -1);
               AddAgents(out, want);
               break;
            case chat::Slot::Source:
               AddNodes(out, want, true, p.slotNode);
               break;
            case chat::Slot::AfterNode:
               if (node != nullptr)
                  AddParams(out, *node, want);
               AddWords(out, p.words.empty() ? std::vector<std::string>{ "modulate", "set", "to" } : p.words, want);
               break;
            case chat::Slot::Param:
               if (node != nullptr)
                  AddParams(out, *node, want);
               break;
            case chat::Slot::Value:
               if (node != nullptr)
                  if (const chat::CatalogParam* prm = node->Find(p.slotKey))
                  {
                     if (prm->kind == "enum")
                        for (const std::string& o : prm->options)
                        {
                           if (Score(o, want) >= 0)
                              out.push_back({ chat::Lower(o).find(' ') == std::string::npos ? chat::Lower(o) + " " : o + " ", o, "", "", 0, false });
                        }
                     else if (prm->kind == "bool")
                        AddWords(out, { "on", "off" }, want);
                     else if (!prm->kind.empty())
                        out.push_back({ "", Num(prm->min, prm->kind == "int") + " – " + Num(prm->max, prm->kind == "int"), std::string(T("now")) + " " + prm->value, "", 0, true });
                  }
               break;
            case chat::Slot::Joiner:
               AddWords(out, p.words, want);
               break;
            case chat::Slot::Type:
            {
               std::vector<std::pair<int, Cand>> ranked;
               for (const chat::CatalogType& t : sCat.types)
                  if (const int s = Score(t.name, want); s >= 0 && !want.empty())
                     ranked.push_back({ s, { t.name + " ", t.name, t.category, "", CategoryU32(t.category), false } });
               std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
               for (size_t i = 0; i < ranked.size() && i < 40; i++)
                  out.push_back(ranked[i].second);
               break;
            }
            default:
               // Mid-sentence `@`: any node or agent.
               if (at)
               {
                  AddNodes(out, want, false, -1);
                  AddAgents(out, want);
               }
               break;
         }
         if (out.size() > tok::chat_candidates_limit)
            out.resize(40);
         return out;
      }

      bool Pickable()
      {
         for (const Cand& c : sCands)
            if (!c.info)
               return true;
         return false;
      }

      bool DropdownOpen() { return !sCands.empty() && sCursorAtEnd && sDismissed != sDropKey; }

      const Cand* Picked()
      {
         if (!DropdownOpen() || !Pickable())
            return nullptr;
         const Cand& c = sCands[(size_t)std::clamp(sPick, 0, (int)sCands.size() - 1)];
         return c.info ? nullptr : &c;
      }

      void MovePick(int dir)
      {
         const int n = (int)sCands.size();
         for (int step = 0; step < n; step++)
         {
            sPick = (sPick + dir + n) % n;
            if (!sCands[(size_t)sPick].info)
               break;
         }
         sPickByKey = true;
         sPickMoved = true;
      }

      // Enter sends what was typed. It takes the highlighted suggestion only when ↑↓ moved to it, or for an
      // `@name` / `/command` still being typed, where sending the half word would mean nothing.
      bool EnterPicks()
      {
         const Cand* c = Picked();
         if (c == nullptr)
            return false;
         if (sPickMoved)
            return true;
         const std::string typed = chat::Lower(SlashTyping() ? sInput : sParse.partial);
         const bool menu = SlashTyping() || (!typed.empty() && typed[0] == '@');
         std::string insert = chat::Lower(c->insert);
         while (!insert.empty() && insert.back() == ' ')
            insert.pop_back();
         return menu && insert != typed;
      }

      // The field is not active (Enter or a click took it): change the string, then focus it again.
      void AcceptInactive()
      {
         if (const Cand* c = Picked())
         {
            sInput = sInput.substr(0, std::min(ReplaceFrom(), sInput.size())) + c->insert;
            sRefocus = true;
            sCursorToEnd = true;
         }
      }

      int InputCallback(ImGuiInputTextCallbackData* data)
      {
         if (data->EventFlag == ImGuiInputTextFlags_CallbackAlways)
         {
            if (sCursorToEnd)
            {
               data->CursorPos = data->SelectionStart = data->SelectionEnd = data->BufTextLen;
               sCursorToEnd = false;
            }
            // ↑↓ pick in the dropdown instead of moving the cursor.
            if (DropdownOpen() && Pickable() && (Keymap::Up(true) || Keymap::Down(true)))
            {
               MovePick(Keymap::Up(true) ? -1 : 1);
               data->CursorPos = data->SelectionStart = data->SelectionEnd = std::min(sPrevCursor, data->BufTextLen);
            }
            sCursorAtEnd = data->CursorPos == data->BufTextLen;
            sPrevCursor = data->CursorPos;
         }
         else if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion)
         {
            if (const Cand* c = Picked())
            {
               const int begin = (int)std::min(ReplaceFrom(), (size_t)data->BufTextLen);
               data->DeleteChars(begin, data->BufTextLen - begin);
               data->InsertChars(begin, c->insert.c_str());
               data->CursorPos = data->SelectionStart = data->SelectionEnd = data->BufTextLen;
            }
         }
         return 0;
      }

      // ---------------------------------------------------------------- drawing

      // Selects and frames the node; with a key it also flashes that control on the node.
      void Focus(int node, const std::string& key = {})
      {
         json r;
         std::string e;
         json args = { { "index", node } };
         if (!key.empty())
            args["key"] = key;
         HandleRpcCommand("focus", args, r, e);
      }

      // The buttons an agent offers (`[label](verb:arg)`): each runs one RPC, and add, set and
      // delete are one undo step like any edit.
      std::set<std::string> sActed;  // buttons already pressed, by message and place

      const char* ActionGlyph(const chat::Seg& s)
      {
         if (s.verb == "add")
            return IconsInfinite::Plus;
         if (s.verb == "set")
            return IconsInfinite::Edit;
         if (s.verb == "delete")
            return IconsInfinite::Erase;
         if (s.verb == "undo")
            return IconsInfinite::History;
         if (s.verb == "go")
            return IconsInfinite::Zoom;
         if (s.verb == "web")
            return IconsInfinite::Browser;
         if (s.verb == "say")
            return IconsInfinite::Edit;
         if (s.verb == "reveal")
            return IconsInfinite::Folder;
         static const std::map<std::string, const char*> kPanels = {
            { "viewport", IconsInfinite::Viewport }, { "modmatrix", IconsInfinite::ModMatrix }, { "perf", IconsInfinite::Perform },
            { "timeline", IconsInfinite::Arrange }, { "session", IconsInfinite::Session }, { "samplestudio", IconsInfinite::Waveform },
            { "pianoroll", IconsInfinite::Piano }, { "view3d", IconsInfinite::View3d }, { "terminal", IconsInfinite::Terminal },
            { "history", IconsInfinite::History }, { "settings", IconsInfinite::Settings }, { "templates", IconsInfinite::Library },
         };
         const auto it = kPanels.find(s.arg);
         return it != kPanels.end() ? it->second : IconsInfinite::Browser;
      }

      bool RunAction(const chat::Seg& seg)
      {
         // A Sampler is a node, not a panel: "open sampler" makes one.
         chat::Seg s = seg;
         if (s.verb == "open" && (s.arg == "sampler" || s.arg == "Sampler"))
            s.verb = "add", s.arg = "Sampler";
         json r;
         std::string err;
         bool ok = false;
         if (s.verb == "add")
         {
            std::string category;
            if (HandleRpcCommand("list_node_types", json::object(), r, err))
            {
               const json& table = r.contains("categories") ? r["categories"] : r;
               for (auto it = table.begin(); it != table.end(); ++it)
                  if (it->is_array() && std::find(it->begin(), it->end(), json(s.arg)) != it->end())
                     category = it.key();
            }
            json made;
            ok = !category.empty() && HandleRpcCommand("create_node", { { "typeName", s.arg }, { "category", category } }, made, err);
            if (ok && made.contains("index"))
               Focus(made["index"].get<int>());
         }
         else if (s.verb == "set")
            ok = HandleRpcCommand("set_param", { { "index", s.node }, { "name", s.key }, { "value", s.arg } }, r, err);
         else if (s.verb == "delete")
            ok = HandleRpcCommand("delete_node", { { "index", s.node } }, r, err);
         else if (s.verb == "undo") // typed by the owner: any step, not only the agent's
            ok = HandleRpcCommand("undo", { { "any", true } }, r, err);
         else if (s.verb == "go")
         {
            Focus(s.node, s.key);
            ok = true;
         }
         else if (s.verb == "web")
         {
            Platform::OpenExternalUrl(s.arg);
            ok = true;
         }
         else if (s.verb == "say")
         {
            sInput = s.arg;
            sRefocus = true;
            sCursorToEnd = true;
            ok = true;
         }
         else if (s.verb == "open")
            ok = HandleRpcCommand("panel", { { "name", s.arg }, { "open", true } }, r, err) && err.empty();
         else if (s.verb == "reveal")
            ok = HandleRpcCommand("reveal", { { "path", s.arg } }, r, err) && err.empty();
         RefreshCatalog(true);
         return ok;
      }

      // A button chip: glyph and label in an outlined pill; it dims with a tick once pressed, except
      // go and open, which stay pressable.
      float ActionWidth(const chat::Seg& s) { return ImGui::CalcTextSize(s.text.c_str()).x + tok::icon_control + tok::chat_action_width_ratio * tok::space_1 + tok::space_0_5; }

      void DrawAction(ImDrawList* dl, ImVec2 at, const chat::Seg& s, float lineH, const std::string& id)
      {
         const ImVec2 ts = ImGui::CalcTextSize(s.text.c_str());
         const ImVec2 sz(ActionWidth(s), lineH);
         const bool once = s.verb != "go" && s.verb != "open" && s.verb != "web" && s.verb != "say" && s.verb != "reveal";
         const bool done = once && sActed.count(id) != 0;
         const bool live = s.verb == "add" || s.verb == "undo" || s.verb == "open" || s.verb == "web" || s.verb == "say" || s.verb == "reveal" || sCat.Node(s.node) != nullptr;
         ImGui::SetCursorScreenPos(at);
         ImGui::PushID(id.c_str());
         const bool clicked = UiInteract::Hit("##act", sz) && !done && live;
         ImGui::PopID();
         const bool hovered = ImGui::IsItemHovered() && !done && live;
         const float hv = UiAnim::Hover(ImGui::GetItemID(), hovered, tok::motion_hover_in, tok::motion_hover_out);
         const ImU32 accent = ImGui::GetColorU32(AccentEmphasisSelected());
         const ImU32 ink = done || !live ? Dim() : ImGui::GetColorU32(ImGuiCol_Text);
         // ui-content-begin: chat transcript: the conversation's rich text
         dl->AddRectFilled(at, ImVec2(at.x + sz.x, at.y + sz.y), done || !live ? TextTint(tok::chat_action_fill_shade) : WithAlpha(accent, tok::chat_fill_alpha_xs + tok::chat_fill_alpha_sm * hv), sz.y * 0.5f);
         if (!done && live)
            dl->AddRect(at, ImVec2(at.x + sz.x, at.y + sz.y), WithAlpha(accent, tok::chat_outline_alpha_lg + tok::chat_outline_alpha_sm * hv), sz.y * 0.5f);
         glyph::Draw(dl, ImVec2(at.x + tok::space_1 + tok::icon_control * 0.5f + 1.0f, at.y + sz.y * 0.5f), tok::icon_control, done ? Dim() : accent,
                     done ? IconsInfinite::Snap : ActionGlyph(s));
         dl->AddText(ImVec2(at.x + tok::chat_action_ratio * tok::space_1 + tok::icon_control + 1.0f, at.y + (lineH - ts.y) * 0.5f), ink, s.text.c_str());
         // ui-content-end
         if (hovered)
         {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
         }
         if (clicked && RunAction(s) && once)
            sActed.insert(id);
      }

      // A link chip: a quiet well in the node's colour; click frames the node on the canvas.
      void DrawChip(ImDrawList* dl, ImVec2 at, const chat::Seg& s, float lineH, int id)
      {
         const ImVec2 ts = ImGui::CalcTextSize(s.text.c_str());
         const ImVec2 sz(ts.x + tok::chat_chip_ratio * tok::space_1 + tok::space_0_5, lineH);
         const chat::CatalogNode* n = sCat.Node(s.node);
         ImGui::SetCursorScreenPos(at);
         ImGui::PushID(id);
         const bool clicked = UiInteract::Hit("##chip", sz) && n != nullptr;
         ImGui::PopID();
         const float hv = UiAnim::Hover(ImGui::GetItemID(), ImGui::IsItemHovered(), tok::motion_hover_in, tok::motion_hover_out);
         if (s.kind == chat::Seg::Kind::Missing)
         {
            // ui-content-begin: chat transcript: the conversation's rich text
            dl->AddText(ImVec2(at.x + tok::space_1, at.y + (lineH - ts.y) * 0.5f), Dim(), s.text.c_str());
            dl->AddLine(ImVec2(at.x + tok::space_1, at.y + lineH * 0.5f), ImVec2(at.x + tok::space_1 + ts.x, at.y + lineH * 0.5f), Dim(), tok::chat_chip_stroke);
            // ui-content-end
            return;
         }
         const ImU32 cat = n != nullptr ? CategoryU32(n->category) : TextTint(1.0f);
         // ui-content-begin: chat transcript: the conversation's rich text
         dl->AddRectFilled(at, ImVec2(at.x + sz.x, at.y + sz.y), WithAlpha(cat, tok::chat_fill_alpha_md + tok::chat_fill_alpha_xs * hv), tok::radius_cell);
         const chat::CatalogParam* p = s.kind == chat::Seg::Kind::Param && n != nullptr ? n->Find(s.key) : nullptr;
         if (p != nullptr && (p->modulated || p->expression))
            dl->AddCircleFilled(ImVec2(at.x + sz.x - tok::chat_chip_gap, at.y + tok::chat_chip_gap), tok::chat_chip_r, tok::U32(p->modulated ? tok::pin_mod : tok::pin_expr, Light()));
         dl->AddText(ImVec2(at.x + tok::space_1 + 1.0f, at.y + (lineH - ts.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), s.text.c_str());
         // ui-content-end
         if (ImGui::IsItemHovered())
         {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
         }
         if (clicked)
            Focus(s.node, s.kind == chat::Seg::Kind::Param ? s.key : std::string());
      }

      // Words and chips laid out in `width`, wrapping between words. Returns the height used.
      float DrawFlow(const std::vector<chat::Seg>& segs, ImVec2 origin, float width, int idBase, ImU32 col)
      {
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const float lineH = std::floor(ImGui::GetTextLineHeight() + tok::space_1 + 1.0f);
         const float space = ImGui::CalcTextSize(" ").x;
         float x = 0.0f, y = 0.0f;
         int chip = 0;
         sFlowBreak = true;
         const auto record = [&](const std::string& text, ImVec2 mn, float w, ImFont* font)
         {
            if (sFlowEntry < 0)
               return;
            Piece pc;
            pc.entry = sFlowEntry;
            pc.min = mn;
            pc.max = ImVec2(mn.x + w, mn.y + lineH);
            pc.text = text;
            pc.font = font;
            pc.size = ImGui::GetFontSize();
            pc.breakBefore = sFlowBreak;
            sFlowBreak = false;
            sPieces.push_back(std::move(pc));
         };
         for (size_t si = 0; si < segs.size(); si++)
         {
            const chat::Seg& s = segs[si];
            // A "·" between two actions is their separator: it stays on the line only when the next action
            // fits after it, so a wrapped row never starts or ends with a lone dot.
            if (s.kind == chat::Seg::Kind::Text && si > 0 && si + 1 < segs.size() && segs[si - 1].kind == chat::Seg::Kind::Action &&
                segs[si + 1].kind == chat::Seg::Kind::Action && s.text.find_first_not_of(" \t") != std::string::npos &&
                s.text.find_first_not_of(" \t\xC2\xB7") == std::string::npos)
            {
               const float dotW = ImGui::CalcTextSize(" \xC2\xB7 ").x;
               if (x > 0.0f && x + dotW + ActionWidth(segs[si + 1]) <= width)
               {
                  const float fsz = ImGui::GetFontSize();
                  // ui-content-begin: chat transcript: the conversation's rich text
                  dl->AddText(ImVec2(origin.x + x, origin.y + y + (lineH - fsz) * 0.5f), col, "\xC2\xB7");
                  // ui-content-end
                  x += dotW;
               }
               else
                  x = 0.0f, y += lineH;
               continue;
            }
            if (s.kind == chat::Seg::Kind::Action)
            {
               const std::string aid = sThread.id + "/" + std::to_string(idBase) + "/" + std::to_string(chip++) + s.verb + s.arg;
               if (s.verb == "undo" && sActed.count(aid) != 0)
                  continue;  // an undo that happened leaves nothing to press
               const float w = ActionWidth(s);
               if (x > 0.0f && x + w > width)
                  x = 0.0f, y += lineH;
               DrawAction(dl, ImVec2(origin.x + x, origin.y + y + 1.0f), s, lineH - tok::space_0_5, aid);
               x += w + tok::space_1;
               continue;
            }
            const bool link = s.kind == chat::Seg::Kind::Node || s.kind == chat::Seg::Kind::Param || s.kind == chat::Seg::Kind::Missing;
            if (link)
            {
               const float w = ImGui::CalcTextSize(s.text.c_str()).x + tok::chat_w_ratio * tok::space_1 + tok::space_0_5;
               if (x > 0.0f && x + w > width)
                  x = 0.0f, y += lineH;
               DrawChip(dl, ImVec2(origin.x + x, origin.y + y + 1.0f), s, lineH - tok::space_0_5, idBase * 1000 + chip++);
               record(s.text, ImVec2(origin.x + x + tok::space_1 + 1.0f, origin.y + y), w - tok::chat_flow_ratio * tok::space_1 - tok::space_0_5, ImGui::GetFont());
               x += w + 1.0f;
               continue;
            }
            ImFont* font = s.kind == chat::Seg::Kind::Bold ? UiType::Font(UiType::Weight::Semibold) : ImGui::GetFont();
            size_t i = 0;
            while (i < s.text.size())
            {
               if (s.text[i] == '\n')
               {
                  x = 0.0f, y += lineH, i++;
                  sFlowBreak = true;
                  continue;
               }
               size_t e = i;
               while (e < s.text.size() && s.text[e] != ' ' && s.text[e] != '\n')
                  e++;
               std::string word = s.text.substr(i, e - i);
               const float fsz = ImGui::GetFontSize();
               auto widthOf = [&](const std::string& t) { return font->CalcTextSizeA(fsz, FLT_MAX, 0.0f, t.c_str()).x; };
               float w = widthOf(word);
               if (x > 0.0f && x + w > width)
                  x = 0.0f, y += lineH;
               // A word wider than the whole line (a path, a hash) breaks where it must, after a / or - when it can.
               while (w > width && word.size() > 1)
               {
                  size_t cut = 0;
                  for (size_t k = 1; k < word.size(); k++)
                  {
                     if ((word[k] & 0xC0) == 0x80)
                        continue;  // inside a UTF-8 character
                     if (widthOf(word.substr(0, k)) > width)
                        break;
                     cut = k;
                  }
                  if (cut == 0)
                     break;
                  const size_t soft = word.find_last_of("/-_.", cut - 1);
                  if (soft != std::string::npos && soft + 1 >= cut / 2 && soft + 1 < cut)
                     cut = soft + 1;
                  const std::string head = word.substr(0, cut);
                  const float hw = widthOf(head);
                  const ImVec2 hp(origin.x + x, origin.y + y + (lineH - fsz) * 0.5f);
                  if (s.kind == chat::Seg::Kind::Code)
                     // ui-content-begin: chat transcript: the conversation's rich text
                     dl->AddRectFilled(ImVec2(hp.x - tok::space_0_5, origin.y + y + 1.0f), ImVec2(hp.x + hw + tok::space_0_5, origin.y + y + lineH - 1.0f), TextTint(tok::chat_flow_fill_shade), tok::radius_cell);
                  dl->AddText(font, fsz, hp, s.dim ? Dim() : col, head.c_str());
                     // ui-content-end
                  record(head, ImVec2(origin.x + x, origin.y + y), hw, font);
                  word = word.substr(cut);
                  w = widthOf(word);
                  x = 0.0f, y += lineH;
               }
               const ImVec2 p(origin.x + x, origin.y + y + (lineH - fsz) * 0.5f);
               if (s.kind == chat::Seg::Kind::Code)
                  // ui-content-begin: chat transcript: the conversation's rich text
                  dl->AddRectFilled(ImVec2(p.x - tok::space_0_5, origin.y + y + 1.0f), ImVec2(p.x + w + tok::space_0_5, origin.y + y + lineH - 1.0f), TextTint(tok::chat_flow_fill_shade), tok::radius_cell);
               dl->AddText(font, fsz, p, s.dim ? Dim() : col, word.c_str());
                  // ui-content-end
               if (!word.empty())
                  record(word, ImVec2(origin.x + x, origin.y + y), w, font);
               x += w;
               if (e < s.text.size() && s.text[e] == ' ' && sFlowEntry >= 0 && !sPieces.empty() && sPieces.back().entry == sFlowEntry)
                  sPieces.back().spaceAfter = true;
               while (e < s.text.size() && s.text[e] == ' ')
                  x += space, e++;
               i = e;
            }
         }
         return y + lineH;
      }

      Texture* TextureFor(const std::string& rawPath)
      {
         std::string path = rawPath;
         if (!path.empty() && path[0] == '~')
            if (const char* home = std::getenv("HOME"))
               path = home + path.substr(1);
         auto it = sTextures.find(path);
         if (it != sTextures.end())
         {
            if (it->second.id != 0)
               return &it->second;
            // Not readable last time: look again once a second, in case it was still being written.
            static double sLastLook = 0.0;
            if (ImGui::GetTime() - sLastLook < tok::motion_s_rescan || FileSize(path) == it->second.bytes)
               return nullptr;
            sLastLook = ImGui::GetTime();
            sTextures.erase(it);
         }
         Texture t;
         t.bytes = FileSize(path);
         int ch = 0;
         // stb is built with STBI_NO_STDIO here (EnvironmentNode.cpp): decode from memory.
         std::ifstream f(AppPaths::FsPath(path), std::ios::binary);
         const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
         const auto upload = [](const unsigned char* px, int w, int h) {
            GLuint id = 0;
            glGenTextures(1, &id);
            glBindTexture(GL_TEXTURE_2D, id);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            return id;
         };
         // A gif plays: every frame on its own texture, at most 120 (a long gif keeps its first part).
         int* delays = nullptr;
         int count = 0;
         // A gif over 16 MB shows its first frame only: stb decodes every frame at once, and that would not fit.
         const bool gif = bytes.size() > tok::chat_gif_limit && bytes.size() < (16u << 20) && bytes[0] == 'G' && bytes[1] == 'I' && bytes[2] == 'F';
         if (unsigned char* px = gif ? stbi_load_gif_from_memory(bytes.data(), (int)bytes.size(), &delays, &t.w, &t.h, &count, &ch, 4) : nullptr)
         {
            int end = 0;
            for (int i = 0; i < std::min(count, 120); i++)
            {
               t.frames.push_back(upload(px + (size_t)t.w * t.h * 4 * i, t.w, t.h));  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
               end += delays != nullptr && delays[i] > 10 ? delays[i] : 100;  // browsers play a 0-10 ms delay at 100 ms
               t.endsMs.push_back(end);
            }
            t.id = t.frames.empty() ? 0 : t.frames[0];
            if (t.frames.size() < tok::chat_anim_min_frames)
               t.frames.clear(), t.endsMs.clear();
            stbi_image_free(px);
            std::free(delays);  // stb allocates with malloc
         }
         else if (unsigned char* px = bytes.empty() ? nullptr : stbi_load_from_memory(bytes.data(), (int)bytes.size(), &t.w, &t.h, &ch, 4))
         {
            t.id = upload(px, t.w, t.h);
            stbi_image_free(px);
         }
         sTextures[path] = t;
         return t.id != 0 ? &sTextures[path] : nullptr;
      }

      // A sound the agent made: one row, play / stop on the same preview player the Library uses.
      std::string ExpandHome(const std::string& raw)
      {
         if (!raw.empty() && raw[0] == '~')
            if (const char* home = std::getenv("HOME"))
               return std::string(home) + raw.substr(1);
         return raw;
      }

      // Peaks + length of an audio file, read once per path for the player card.
      struct AudioLook
      {
         std::vector<float> peaks;
         float seconds = 0.0f;
      };
      const AudioLook& LookFor(const std::string& path)
      {
         static std::unordered_map<std::string, AudioLook> sLooks;
         auto it = sLooks.find(path);
         if (it != sLooks.end())
            return it->second;
         AudioLook look;
         Platform::SampleBuffer buf;
         std::string error;
         if (Platform::DecodeAudioFileToBuffer(path, buf, error) && buf.numFrames > 0)
         {
            const int n = 96;
            look.peaks.assign(n, 0.0f);
            const int ch = std::max(1, buf.channels);
            for (int i = 0; i < n; i++)
            {
               const int f0 = (int)((int64_t)buf.numFrames * i / n), f1 = std::max(f0 + 1, (int)((int64_t)buf.numFrames * (i + 1) / n));
               float m = 0.0f;
               for (int c = 0; c < ch; c++)
                  for (int f = f0; f < f1 && f < buf.numFrames; f++)
                     m = std::max(m, std::fabs(buf.channelData[(size_t)c * buf.numFrames + f]));
               look.peaks[i] = m;
            }
            const float top = *std::max_element(look.peaks.begin(), look.peaks.end());
            if (top > 0.0f)
               for (float& v : look.peaks)
                  v /= top;
            look.seconds = buf.sampleRate > 0.0 ? (float)(buf.numFrames / buf.sampleRate) : 0.0f;
         }
         return sLooks.emplace(path, std::move(look)).first->second;
      }

      // An audio file an agent made: a small player (play, name, waveform, length, folder).
      void DrawAudio(const std::string& rawPath, float width)
      {
         const std::string path = ExpandHome(rawPath);
         const bool exists = std::filesystem::exists(path);
         SamplePreviewPlayer& preview = AudioEngine::Instance().Preview();
         const bool playing = gPreviewingSamplePath == path && preview.IsPlaying();
         const float cardH = tok::chat_card_h, pad = tok::space_2;
         const ImVec2 at = ImGui::GetCursorScreenPos();
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
         const ImU32 accent = ImGui::GetColorU32(AccentEmphasisSelected());
         const float btn = tok::chat_btn, folder = tok::chat_folder;
         const ImVec2 bc(at.x + pad + btn * 0.5f, at.y + cardH * 0.5f);
         const float folderX = at.x + width - pad - folder;
         const float samplerX = folderX - folder - tok::space_1;

         ImGui::PushID(rawPath.c_str());
         UiInteract::Hit("##aud", ImVec2(std::max(1.0f, samplerX - at.x - tok::space_1), cardH));
         const bool hot = ImGui::IsItemHovered() && exists;
         const bool clicked = ImGui::IsItemClicked() && exists;
         FormParts::Inline(0.0f, 0.0f);
         ImGui::SetCursorScreenPos(ImVec2(samplerX, at.y + (cardH - folder) * 0.5f));
         const bool toSampler = UiInteract::Hit("##sampler", ImVec2(folder, folder)) && exists;
         const bool samplerHot = ImGui::IsItemHovered() && exists;
         FormParts::Inline(0.0f, 0.0f);
         ImGui::SetCursorScreenPos(ImVec2(folderX, at.y + (cardH - folder) * 0.5f));
         const bool reveal = UiInteract::Hit("##reveal", ImVec2(folder, folder)) && exists;
         const bool folderHot = ImGui::IsItemHovered() && exists;
         ImGui::PopID();

         Surface::Well(dl, at, ImVec2(at.x + width, at.y + cardH), Surface::Lift(hot, Surface::Tone::Rest, Surface::Tone::Row), tok::radius_control * tok::chat_audio_ratio);
         Surface::Edge(dl, at, ImVec2(at.x + width, at.y + cardH), false, tok::radius_control * tok::chat_audio_ratio);
         Surface::Dot(dl, bc, btn * 0.5f, exists ? WithAlpha(accent, hot ? tok::chat_dot_alpha_lg : tok::chat_dot_alpha_md) : Surface::Ink(Surface::Tone::Row));
         const ImU32 onAccent = IM_COL32_WHITE;  // as on Send
         if (playing)
            glyph::DrawPlayerPause(dl, bc, btn * 0.36f, onAccent);
         else
            glyph::DrawPlayerPlay(dl, ImVec2(bc.x + 1.0f, bc.y), btn * 0.36f, exists ? onAccent : Dim(), true);

         static const AudioLook kNone;
         const AudioLook& look = exists ? LookFor(path) : kNone;
         const float x0 = bc.x + btn * 0.5f + tok::space_3;
         char dur[16] = "";
         if (look.seconds > 0.0f)
         {
            const int s = (int)std::lround(look.seconds);
            std::snprintf(dur, sizeof dur, "%d:%s", s / 60, UiFmt::Pad2(s % 60).c);
         }
         const float durW = dur[0] ? ImGui::CalcTextSize(dur).x : 0.0f;
         const float x1 = samplerX - tok::space_2 - (durW > 0.0f ? durW + tok::space_3 : 0.0f);
         const std::string name = std::filesystem::path(path).filename().string();
         const std::string shown = exists ? name : name + "  " + T("(missing)");
         const float fs = ImGui::GetFontSize();
         const float nameY = at.y + tok::space_2;
         ImGui::RenderTextEllipsis(dl, ImVec2(x0, nameY), ImVec2(x1, nameY + fs), x1, shown.c_str(), nullptr, nullptr);
         if (dur[0])
            Surface::Text(dl, ImVec2(samplerX - tok::space_2 - durW, at.y + (cardH - fs) * 0.5f), Dim(), dur);

         // Waveform under the name: played part in the accent, the rest dim.
         const float wy0 = nameY + fs + 5.0f, wy1 = at.y + cardH - tok::space_2;
         const float mid = (wy0 + wy1) * 0.5f, half = std::max(1.0f, (wy1 - wy0) * 0.5f);
         if (!look.peaks.empty() && x1 > x0 + tok::space_2)
         {
            const float step = 3.0f;
            const int bars = (int)((x1 - x0) / step);
            const float played = playing && look.seconds > 0.0f ? std::clamp(preview.PositionSeconds() / look.seconds, 0.0f, 1.0f) : -1.0f;
            for (int i = 0; i < bars; i++)
            {
               const float u = (i + 0.5f) / bars;
               const float v = look.peaks[std::min((int)(u * look.peaks.size()), (int)look.peaks.size() - 1)];
               const float h = std::max(1.0f, v * half);
               const float x = x0 + i * step;
               // ui-content-begin: chat media: the attached sound's waveform
               dl->AddRectFilled(ImVec2(x, mid - h), ImVec2(x + tok::space_0_5, mid + h), u <= played ? accent : TextTint(tok::chat_audio_fill_shade_lg), 1.0f);
               // ui-content-end
            }
         }
         else
            // ui-content-begin: chat media: the attached sound's waveform
            dl->AddLine(ImVec2(x0, mid), ImVec2(x1, mid), TextTint(tok::chat_line_shade_lg));
            // ui-content-end

         const ImVec2 fc(folderX + folder * 0.5f, at.y + cardH * 0.5f);
         if (folderHot)
            Surface::Well(dl, ImVec2(folderX, fc.y - folder * 0.5f), ImVec2(folderX + folder, fc.y + folder * 0.5f), Surface::Tone::Row);
         glyph::Draw(dl, fc, tok::icon_control, folderHot ? text : Dim(), IconsInfinite::Folder);
         if (folderHot)
            Tip::Show("%s", T("Show in folder"));
         const ImVec2 sc(samplerX + folder * 0.5f, at.y + cardH * 0.5f);
         if (samplerHot)
            Surface::Well(dl, ImVec2(samplerX, sc.y - folder * 0.5f), ImVec2(samplerX + folder, sc.y + folder * 0.5f), Surface::Tone::Row);
         glyph::Draw(dl, sc, tok::icon_control, samplerHot ? text : Dim(), IconsInfinite::Waveform);
         if (samplerHot)
            Tip::Show("%s", T("Open in a Sampler"));
         if (hot || folderHot || samplerHot)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
         ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + cardH));
         Ui::Settle();

         // The file becomes a Sampler on the canvas, loaded and in view.
         if (toSampler)
         {
            PushUndoCheckpoint();
            const ImVec2 spawn = FindFreeSpawnPosition(gViewCenterCanvas);
            if (GraphNode* gn = SpawnNode("Sampler", "Synths", spawn.x, spawn.y))
            {
               if (auto* sampler = dynamic_cast<SamplerNode*>(gn->node.get()))
                  sampler->LoadFile(path);
               gPatchDirty = true;
               Focus(gn->index);
               RefreshCatalog(true);
            }
         }

         if (reveal)
            Platform::RevealInFileManager(path);
         if (clicked)
         {
            preview.Stop();
            if (playing)
               gPreviewingSamplePath.clear();
            else
            {
               auto* decoded = new Platform::SampleBuffer();
               std::string error;
               if (Platform::DecodeAudioFileToBuffer(path, *decoded, error))
               {
                  preview.Play(decoded);
                  gPreviewingSamplePath = path;
               }
               else
                  delete decoded;
            }
         }
      }


      // A small "Show in folder" under a file the agent made, so it can be kept.
      void DrawReveal(const std::string& rawPath)
      {
         const std::string path = ExpandHome(rawPath);
         if (!std::filesystem::exists(path))
            return;
         Weight cap(UiType::Weight::Medium);
         const char* label = T("Show in folder");
         const ImVec2 at = ImGui::GetCursorScreenPos();
         const ImVec2 sz = ImGui::CalcTextSize(label);
         ImGui::PushID(rawPath.c_str());
         const bool clicked = UiInteract::Hit("##reveal", ImVec2(sz.x, sz.y + tok::space_0_5));
         ImGui::PopID();
         const bool hot = ImGui::IsItemHovered();
         Surface::Text(ImGui::GetWindowDrawList(), at, hot ? ImGui::GetColorU32(ImGuiCol_Text) : Dim(), label);
         if (hot)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
         if (clicked)
            Platform::RevealInFileManager(path);
      }

      // Any other file an agent made: its name, and where it is.
      void DrawFile(const std::string& rawPath, float width)
      {
         const std::string path = ExpandHome(rawPath);
         const bool exists = std::filesystem::exists(path);
         const float rowH = tok::chat_row_h;
         const ImVec2 at = ImGui::GetCursorScreenPos();
         ImGui::PushID(rawPath.c_str());
         const bool clicked = UiInteract::Hit("##file", ImVec2(width, rowH)) && exists;
         ImGui::PopID();
         ImDrawList* dl = ImGui::GetWindowDrawList();
         Surface::Well(dl, at, ImVec2(at.x + width, at.y + rowH), Surface::Lift(ImGui::IsItemHovered(), Surface::Tone::Rest, Surface::Tone::Row));
         glyph::Draw(dl, ImVec2(at.x + rowH * 0.5f, at.y + rowH * 0.5f), tok::icon_control, Dim(), IconsInfinite::Library);
         const std::string name = std::filesystem::path(path).filename().string();
         const std::string shown = exists ? name : name + "  " + T("(missing)");
         const float ty = at.y + (rowH - ImGui::GetFontSize()) * 0.5f;
         float right = at.x + width - tok::space_2;
         if (exists)
         {
            const char* hint = T("Show in folder");
            const float w = ImGui::CalcTextSize(hint).x;
            Surface::Text(dl, ImVec2(right - w, ty), Dim(), hint);
            right -= w + tok::space_3;
         }
         ImGui::RenderTextEllipsis(dl, ImVec2(at.x + rowH, ty), ImVec2(right, ty + ImGui::GetFontSize()), right, shown.c_str(), nullptr, nullptr);
         if (clicked)
            Platform::RevealInFileManager(path);
      }

      // The texture to show now: a gif's current frame, else the picture.
      GLuint FrameOf(const Texture& t)
      {
         if (t.frames.empty())
            return t.id;
         const int ms = (int)std::fmod(ImGui::GetTime() * 1000.0, (double)t.endsMs.back());
         const size_t i = std::upper_bound(t.endsMs.begin(), t.endsMs.end(), ms) - t.endsMs.begin();
         return t.frames[std::min(i, t.frames.size() - 1)];
      }

      std::string sViewing;  // the picture open full size, or empty

      void DrawImage(const std::string& path, float width)
      {
         Texture* t = TextureFor(path);
         if (t == nullptr)
         {
            ImGui::TextDisabled("%s", path.c_str());
            return;
         }
         const float w = std::min(width, (float)t->w);
         const float h = w * (float)t->h / (float)std::max(1, t->w);
         const float s = h > tok::chat_s_limit ? tok::chat_s_ratio / h : 1.0f;
         const ImVec2 at = ImGui::GetCursorScreenPos();
         Thumb::Image((ImTextureID)(intptr_t)FrameOf(*t), ImVec2(w * s, h * s));
         const bool hot = ImGui::IsItemHovered();
         Surface::Edge(ImGui::GetWindowDrawList(), at, ImVec2(at.x + w * s, at.y + h * s), hot);
         if (hot)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
         if (ImGui::IsItemClicked())
            sViewing = path;
      }

      // A picture opened full size over the app: fits the window, a click or Esc closes it.
      void DrawImageViewer()
      {
         if (sViewing.empty())
            return;
         Texture* t = TextureFor(sViewing);
         if (t == nullptr || Keymap::Cancel(false))
         {
            sViewing.clear();
            return;
         }
         const ImGuiViewport* vp = ImGui::GetMainViewport();
         ImGui::SetNextWindowPos(vp->Pos);
         ImGui::SetNextWindowSize(vp->Size);
         ImGui::SetNextWindowFocus();
         const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav;
         if (ImGui::Begin("##chatimageview", nullptr, flags))
         {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            // ui-content-begin: chat media: the attached picture
            dl->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y), WithAlpha(tok::U32(tok::terminal_bg, Light()), tok::chat_fill_alpha_lg));
            const float fit = std::min({ 1.0f, vp->Size.x * tok::chat_image_viewer_ratio / (float)t->w, vp->Size.y * tok::chat_image_viewer_scale / (float)t->h });
            const ImVec2 sz(std::floor(t->w * fit), std::floor(t->h * fit));
            const ImVec2 p0(std::floor(vp->Pos.x + (vp->Size.x - sz.x) * 0.5f), std::floor(vp->Pos.y + (vp->Size.y - sz.y) * 0.5f));
            const ImVec2 p1(p0.x + sz.x, p0.y + sz.y);
            Thumb::AddRounded(dl, (ImTextureID)(intptr_t)FrameOf(*t), p0, p1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, tok::radius_control);
            dl->AddRect(p0, p1, TextTint(tok::chat_outline_shade_sm), tok::radius_control);
            const std::string name = std::filesystem::path(sViewing).filename().string();
            char size[32];
            std::snprintf(size, sizeof size, "%d × %d", t->w, t->h);
            const float y = p1.y + tok::space_2;
            dl->AddText(ImVec2(p0.x, y), ImGui::GetColorU32(ImGuiCol_Text), name.c_str());
            dl->AddText(ImVec2(p1.x - ImGui::CalcTextSize(size).x, y), Dim(), size);
            // ui-content-end
            ImGui::SetCursorScreenPos(vp->Pos);
            if (UiInteract::Hit("##imageviewclose", vp->Size))
               sViewing.clear();
         }
         ImGui::End();
      }

      // A movie an agent made: its first picture, its length, and it plays in place (no sound) on a click.
      struct VideoLook
      {
         bool tried = false;
         long long bytes = -1;  // the file's size when tried: a movie still being written is tried again
         double lookedAt = 0.0;
         int drawnFrame = 0;    // the last frame it was on screen: one scrolled away or in another chat stops
         GLuint tex = 0;
         int w = 0, h = 0;
         double seconds = 0.0;
         Platform::VideoHandle* handle = nullptr;  // open while it plays
         double started = 0.0;
         std::vector<unsigned char> px;
      };
      std::unordered_map<std::string, VideoLook> sVideos;

      void UploadVideoFrame(VideoLook& v)
      {
         if (v.tex == 0)
         {
            glGenTextures(1, &v.tex);
            glBindTexture(GL_TEXTURE_2D, v.tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, v.w, v.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, v.px.data());
            return;
         }
         glBindTexture(GL_TEXTURE_2D, v.tex);
         glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, v.w, v.h, GL_RGBA, GL_UNSIGNED_BYTE, v.px.data());
      }

      VideoLook& VideoFor(const std::string& path)
      {
         VideoLook& v = sVideos[path];
         if (v.tried && (v.tex != 0 || ImGui::GetTime() - v.lookedAt < tok::motion_s_rescan || FileSize(path) == v.bytes))
            return v;
         v.tried = true;
         v.lookedAt = ImGui::GetTime();
         v.bytes = FileSize(path);
         std::string error;
         Platform::VideoHandle* h = Platform::VideoOpen(path, error);
         if (h == nullptr)
            return v;
         v.w = Platform::VideoWidth(h), v.h = Platform::VideoHeight(h);
         v.seconds = Platform::VideoDuration(h);
         // A frame a little in: the very first is often black.
         if (v.w > 0 && v.h > 0 && Platform::VideoFrameAtExact(h, std::min(1.0, v.seconds * 0.2), v.px) && v.px.size() >= (size_t)v.w * v.h * 4)  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
            UploadVideoFrame(v);
         Platform::VideoClose(h);
         return v;
      }

      void StopVideo(VideoLook& v)
      {
         if (v.handle != nullptr)
            Platform::VideoClose(v.handle);
         v.handle = nullptr;
      }

      void DrawVideo(const std::string& rawPath, float width)
      {
         const std::string path = ExpandHome(rawPath);
         const bool exists = std::filesystem::exists(path);
         VideoLook* v = exists ? &VideoFor(path) : nullptr;
         if (v == nullptr || v->tex == 0)
         {
            DrawFile(rawPath, width);
            return;
         }
         const float w = std::min(width, (float)v->w);
         const float h0 = w * (float)v->h / (float)std::max(1, v->w);
         const float s = h0 > 320.0f ? 320.0f / h0 : 1.0f;
         const ImVec2 sz(std::floor(w * s), std::floor(h0 * s));
         const ImVec2 at = ImGui::GetCursorScreenPos();
         const ImVec2 end(at.x + sz.x, at.y + sz.y);
         if (ImGui::IsRectVisible(at, end))
            v->drawnFrame = ImGui::GetFrameCount();
         if (v->handle != nullptr)
         {
            const double t = v->seconds > 0.0 ? std::fmod(ImGui::GetTime() - v->started, v->seconds) : 0.0;
            if (Platform::VideoFrameAt(v->handle, t, v->px) && v->px.size() >= (size_t)v->w * v->h * 4)  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
               UploadVideoFrame(*v);
         }
         ImGui::PushID(rawPath.c_str());
         const bool clicked = UiInteract::Hit("##video", sz);
         ImGui::PopID();
         const bool hot = ImGui::IsItemHovered();
         ImDrawList* dl = ImGui::GetWindowDrawList();
         // Frames come row-flipped for GL: draw them with v running bottom to top.
         Thumb::AddRounded(dl, (ImTextureID)(intptr_t)v->tex, at, end, ImVec2(0, 1), ImVec2(1, 0), IM_COL32_WHITE, tok::radius_control);
         Surface::Edge(dl, at, end, hot);
         const bool playing = v->handle != nullptr;
         const ImVec2 c(std::floor((at.x + end.x) * 0.5f), std::floor((at.y + end.y) * 0.5f));
         // ui-content-begin: chat video: play badge, length pill and progress over the frame
         const ImU32 shade = WithAlpha(IM_COL32_BLACK, tok::chat_shade_alpha);
         if (!playing || hot)
         {
            dl->AddCircleFilled(c, tok::chat_video_r, hot ? WithAlpha(IM_COL32_BLACK, tok::chat_dot_alpha_sm) : shade, tok::chat_video_segments);
            if (playing)
               glyph::DrawPlayerPause(dl, c, 8.0f, IM_COL32_WHITE);
            else
               glyph::DrawPlayerPlay(dl, ImVec2(c.x + tok::space_0_5, c.y), tok::chat_player_play_size, IM_COL32_WHITE, true);
         }
         // Length (or where it is, while it plays) in a pill at the bottom right.
         const int secs = (int)std::lround(playing ? std::fmod(ImGui::GetTime() - v->started, std::max(0.001, v->seconds)) : v->seconds);
         char dur[32];
         std::snprintf(dur, sizeof dur, "%d:%s", secs / 60, UiFmt::Pad2(secs % 60).c);
         const ImVec2 ds = ImGui::CalcTextSize(dur);
         const ImVec2 d1(end.x - tok::space_2, end.y - tok::space_2), d0(d1.x - ds.x - tok::chat_video_ratio * tok::space_1 - tok::space_0_5, d1.y - ds.y - tok::space_1);
         dl->AddRectFilled(d0, d1, shade, (d1.y - d0.y) * 0.5f);
         dl->AddText(ImVec2(d0.x + tok::space_1 + 1.0f, d0.y + tok::space_0_5), IM_COL32_WHITE, dur);
         if (playing && v->seconds > 0.0)
         {
            const float u = (float)(std::fmod(ImGui::GetTime() - v->started, v->seconds) / v->seconds);
            dl->AddRectFilled(ImVec2(at.x + 1.0f, end.y - tok::space_0_75), ImVec2(at.x + 1.0f + (sz.x - tok::space_0_5) * u, end.y - 1.0f), ImGui::GetColorU32(AccentEmphasisSelected()));
         }
         // ui-content-end
         if (hot)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
         if (clicked)
         {
            if (playing)
               StopVideo(*v);
            else
            {
               std::string error;
               v->handle = Platform::VideoOpen(path, error);
               v->started = ImGui::GetTime();
            }
         }
      }

      // Code a turn wrote (a code param, a long block in a reply) folds to a chip: the code glyph and its line
      // count. The chip opens the whole code in a pane beside the chat, monospace with line numbers.
      int LineCount(const std::string& code)
      {
         int n = code.empty() ? 0 : 1;
         for (size_t i = 0; i + 1 < code.size(); i++)
            n += code[i] == '\n' ? 1 : 0;
         return n;
      }

      void OpenCode(const std::string& title, const std::string& code)
      {
         if (sCodeView.open && sCodeView.code == code)
         {
            sCodeView.open = false;  // the chip toggles its own pane
            return;
         }
         sCodeView.open = true;
         sCodeView.title = title;
         sCodeView.code = code;
         sCodeView.lines.clear();
         size_t at = 0;
         while (at <= code.size())
         {
            const size_t nl = code.find('\n', at);
            const size_t end = nl == std::string::npos ? code.size() : nl;
            std::string line = code.substr(at, end - at);
            for (size_t t; (t = line.find('\t')) != std::string::npos;)
               line.replace(t, 1, "   ");
            sCodeView.lines.push_back(line);
            if (nl == std::string::npos)
               break;
            at = nl + 1;
         }
         while (sCodeView.lines.size() > 1 && sCodeView.lines.back().empty())
            sCodeView.lines.pop_back();
      }

      void DrawCodeChip(const std::string& title, const std::string& code, const char* id)
      {
         Weight s(UiType::Weight::Medium);
         const int n = LineCount(code);
         char label[48];
         std::snprintf(label, sizeof label, n == 1 ? T("%d line") : T("%d lines"), n);
         const float icon = tok::icon_control;
         const float pad = tok::space_2;
         const ImVec2 ts = ImGui::CalcTextSize(label);
         const ImVec2 sz(pad + icon + tok::space_1_5 + ts.x + pad, ChipButton::Height());
         const ImVec2 p = ImGui::GetCursorScreenPos();
         if (UiInteract::Hit(id, sz))
            OpenCode(title, code);
         const bool hot = ImGui::IsItemHovered();
         const bool on = sCodeView.open && sCodeView.code == code;
         if (hot)
            Tip::Show("%s", on ? T("Close code") : T("Open code"));
         ImDrawList* dl = ImGui::GetWindowDrawList();
         Surface::Well(dl, p, ImVec2(p.x + sz.x, p.y + sz.y), Surface::Lift(hot));
         if (on)
            Surface::AccentEdge(dl, p, ImVec2(p.x + sz.x, p.y + sz.y));
         const ImU32 fg = on ? ImGui::GetColorU32(AccentEmphasisSelected()) : (hot ? ImGui::GetColorU32(ImGuiCol_Text) : Dim());
         glyph::Draw(dl, ImVec2(p.x + pad + icon * 0.5f, p.y + sz.y * 0.5f), icon, fg, IconsInfinite::Code);
         Surface::Text(dl, ImVec2(p.x + pad + icon + tok::space_1_5, std::round(p.y + (sz.y - ImGui::GetFontSize()) * 0.5f)), fg, label);
      }

      // Long code in a reply folds to the chip; a short snippet stays inline, in the monospace face.
      constexpr int kInlineCodeLines = 12;

      void DrawBlocks(const std::vector<chat::Block>& blocks, float width, int id)
      {
         int k = 0;
         for (const chat::Block& b : blocks)
         {
            const int bid = id * 64 + k++;
            switch (b.kind)
            {
               case chat::Block::Kind::Code:
               {
                  char cid[32];
                  std::snprintf(cid, sizeof cid, "##code%d", bid);
                  if (LineCount(b.text) > kInlineCodeLines)
                  {
                     DrawCodeChip(T("Code"), b.text, cid);
                     Ui::Spacer(Ui::Space::S1);
                     break;
                  }
                  CodeBlock::Draw(b.text.c_str(), cid);
                  break;
               }
               case chat::Block::Kind::Audio:
                  DrawAudio(b.text, width);
                  Ui::Spacer(Ui::Space::S1);
                  break;
               case chat::Block::Kind::Image:
                  DrawImage(b.text, width);
                  DrawReveal(b.text);
                  Ui::Spacer(Ui::Space::S1);
                  break;
               case chat::Block::Kind::Video:
                  DrawVideo(b.text, width);
                  DrawReveal(b.text);
                  Ui::Spacer(Ui::Space::S1);
                  break;
               case chat::Block::Kind::File:
                  DrawFile(b.text, width);
                  Ui::Spacer(Ui::Space::S1);
                  break;
               default:
               {
                  const ImVec2 at = ImGui::GetCursorScreenPos();
                  float indent = 0.0f;
                  if (b.kind == chat::Block::Kind::Bullet)
                  {
                     indent = tok::space_4;
                     // ui-content-begin: chat transcript: the conversation's rich text
                     ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(at.x + tok::space_1_25, at.y + std::floor(ImGui::GetTextLineHeight() * 0.5f + tok::chat_blocks_u_res)), tok::chat_blocks_r, TextTint(tok::chat_dot_shade));
                     // ui-content-end
                  }
                  float h;
                  if (b.kind == chat::Block::Kind::Heading)
                  {
                     Weight scope(UiType::Weight::Semibold);
                     h = DrawFlow(b.segs, ImVec2(at.x + indent, at.y), width - indent, bid, ImGui::GetColorU32(ImGuiCol_Text));
                  }
                  else
                     h = DrawFlow(b.segs, ImVec2(at.x + indent, at.y), width - indent, bid, ImGui::GetColorU32(ImGuiCol_Text));
                  ImGui::SetCursorScreenPos(at);
                  Ui::Claim(ImVec2(width, h + (b.kind == chat::Block::Kind::Bullet ? 0.0f : tok::space_1)));
                  break;
               }
            }
         }
      }

      // A small grey line above an agent's rows: its avatar and name. Words are copied by selecting them.
      void DrawAgentLabel(const Entry& e)
      {
         const ImVec2 at = ImGui::GetCursorScreenPos();
         ImDrawList* dl = ImGui::GetWindowDrawList();
         float h = 0.0f;
         {
            Weight cap(UiType::Weight::Medium);
            h = std::max(ImGui::GetTextLineHeight(), tok::chat_agent_label_min);
         }
         DrawAvatar(dl, ImVec2(at.x + tok::space_2, at.y + h * 0.5f), tok::chat_avatar_r_sm, e.agent);
         Weight cap(UiType::Weight::Medium);
         const float ty = at.y + (h - ImGui::GetTextLineHeight()) * 0.5f;
         // ui-content-begin: chat transcript: the conversation's rich text
         dl->AddText(ImVec2(at.x + tok::chat_agent_label_gap, ty), AgentTint(e.agent), AgentName(e.agent));
         // ui-content-end
         // The turn's tokens, faint after the name; the cache share on hover.
         if (e.tokens > 0)
         {
            const std::string count = chat::TokenCount(e.tokens) + " " + T("tokens");
            const float x = at.x + tok::chat_x_gap + ImGui::CalcTextSize(AgentName(e.agent)).x + tok::space_2;
            // ui-content-begin: chat transcript: the conversation's rich text
            dl->AddText(ImVec2(x, ty), ImGui::GetColorU32(ImGuiCol_TextDisabled), count.c_str());
            // ui-content-end
         }
         ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + h + tok::space_1));
      }

      void DrawAgent(Entry& e, EntryUi& ui, float width, int id, bool label)
      {
         const ImVec2 top = ImGui::GetCursorScreenPos();
         if (label)
            DrawAgentLabel(e);
         const ImVec2 body = ImGui::GetCursorScreenPos();
         sFlowEntry = id;
         DrawBlocks(BlocksFor(e.text), width, id);
         sFlowEntry = -1;
         sEntryRects.push_back({ id, ImRect(body, ImVec2(body.x + width, ImGui::GetCursorScreenPos().y)) });
         ui.hovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(top, ImVec2(top.x + width, ImGui::GetCursorScreenPos().y));
      }

      // What changed in the patch: one line per change, links to each node and param, code as a block.
      // The code pane is named after the param the code lives in ("sketch 3d · Code").
      std::string CodeTitle(const chat::ChangeLine& l)
      {
         const std::vector<chat::Block>& blocks = BlocksFor(l.text);
         if (!blocks.empty())
            for (const chat::Seg& s : blocks[0].segs)
               if (s.kind == chat::Seg::Kind::Param || s.kind == chat::Seg::Kind::Node)
               {
                  // A param chip reads "node.label"; the label may hold dots itself (p.count).
                  const chat::CatalogNode* n = s.kind == chat::Seg::Kind::Param ? sCat.Node(s.node) : nullptr;
                  const chat::CatalogParam* p = n != nullptr ? n->Find(s.key) : nullptr;
                  const std::string label = p == nullptr ? std::string() : "." + (p->label.empty() ? p->key : p->label);
                  if (!label.empty() && s.text.size() > label.size() && s.text.compare(s.text.size() - label.size(), label.size(), label) == 0)
                     return s.text.substr(0, s.text.size() - label.size()) + " · " + label.substr(1);
                  return s.text;
               }
         return T("Code");
      }

      // Frames until the catalog re-reads after a knob write: the cook applies the write on a later frame,
      // and the card must show the new value, not the old one.
      int sRefreshIn = 0;

      struct KnobCell
      {
         size_t line = 0;
         int node = -1, param = -1;
         const chat::CatalogParam* cp = nullptr;
         const ParamRef* kp = nullptr;
      };

      // The value lines of a change card that can be a perform knob: a float or int the canvas has a control
      // for, not moved by modulation or a formula. One per param.
      std::vector<KnobCell> KnobCells(const Entry& e, size_t shown)
      {
         std::vector<KnobCell> cells;
         if (!e.ok || e.undone)
            return cells;
         for (size_t i = 0; i < shown; i++)
         {
            const chat::ChangeLine& l = e.changes[i];
            if (l.node < 0 || l.key.empty())
               continue;
            GraphNode* gn = FindNodeByIndex(l.node);
            const chat::CatalogNode* cn = sCat.Node(l.node);
            if (!gn || !cn)
               continue;
            int pi = ParamIndexOfKeyOnNode(*gn, l.key);
            if (pi < 0)
               pi = ParamIndexOfKeyOnNode(*gn, "p." + l.key);
            const ParamRef* kp = pi >= 0 ? Modulation::Instance().KnownParam(l.node, pi) : nullptr;
            if (!kp || kp->isEnum || kp->isBool || kp->maxValue <= kp->minValue || Modulation::Instance().IsModulated(l.node, pi))
               continue;
            const chat::CatalogParam* cp = nullptr;
            for (const chat::CatalogParam& q : cn->params)
               if (q.key == l.key || q.key == "p." + l.key || "p." + q.key == l.key)
                  cp = &q;
            if (!cp || (cp->kind != "float" && cp->kind != "int") || cp->expression || cp->modulated)
               continue;
            bool dup = false;
            for (const KnobCell& c : cells)
               dup = dup || (c.node == l.node && c.param == pi);
            if (dup)
               continue;
            cells.push_back({ i, l.node, pi, cp, kp });
         }
         return cells;
      }

      // The knobs, grouped under the node they belong to: the node's chip, then a left-aligned rack of perform
      // knobs, each with its name and its live value. Dragging writes the param as perform mode does.
      void DrawChangeKnobs(const Entry& e, const std::vector<KnobCell>& cells, float inner, int id)
      {
         if (sRefreshIn > 0 && --sRefreshIn == 0)
            RefreshCatalog(true);
         if (cells.empty())
            return;
         static std::map<std::pair<int, int>, float> sHeld;  // the un-snapped value while an int knob is held
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const float diameter = tok::chat_diameter;
         const float lineH = ImGui::GetTextLineHeight();
         const float perRowF = std::max(1.0f, std::floor(inner / tok::chat_attach_tile));
         const float cellW = std::min(tok::chat_attach_cell_max_w, inner / perRowF);
         const int perRow = (int)perRowF;
         const float cellH = diameter + tok::space_2 + tok::chat_cell_h_ratio * lineH;
         const ImU32 accent = ImGui::GetColorU32(AccentEmphasisSelected());

         std::vector<int> nodes;  // in the order the card names them
         for (const KnobCell& c : cells)
            if (std::find(nodes.begin(), nodes.end(), c.node) == nodes.end())
               nodes.push_back(c.node);
         for (int node : nodes)
         {
            const chat::CatalogNode* cn = sCat.Node(node);
            Ui::Spacer(Ui::Space::S2);
            {
               chat::Seg chip;
               chip.kind = chat::Seg::Kind::Node;
               chip.node = node;
               chip.text = cn ? cn->title : std::string();
               const ImVec2 p = ImGui::GetCursorScreenPos();
               const float h = DrawFlow({ chip }, p, inner, id * 100 + 90 + node, ImGui::GetColorU32(ImGuiCol_Text));
               ImGui::SetCursorScreenPos(p);
               Ui::Claim(ImVec2(inner, h + tok::space_2));
            }
            const ImVec2 o = ImGui::GetCursorScreenPos();
            int k = 0;
            for (const KnobCell& c : cells)
            {
               if (c.node != node)
                  continue;
               const float x0 = o.x + (float)(k % perRow) * cellW;
               const float y0 = o.y + (float)(k / perRow) * (cellH + tok::space_2);
               k++;
               const float minV = c.kp->minValue, maxV = c.kp->maxValue;
               const bool isInt = c.cp->kind == "int" || c.kp->step >= 1.0f;
               const float span = std::max(std::fabs(minV), std::fabs(maxV));
               const char* fmt = (isInt || span >= 100.0f) ? "%.0f" : (span >= 10.0f ? "%.1f" : "%.2f");

               float live = minV;
               const auto pw = gPerfPendingWrites.find({ c.node, c.param });
               if (pw != gPerfPendingWrites.end())
                  live = pw->second;
               else
                  for (const ParamRef& ref : Modulation::Instance().FrameParams())
                     if (ref.nodeIndex == c.node && ref.paramIndex == c.param && ref.value)
                     {
                        live = *ref.value;
                        break;
                     }
               const auto held = sHeld.find({ c.node, c.param });
               float v = held != sHeld.end() ? held->second : live;

               char kid[48];
               std::snprintf(kid, sizeof kid, "##chknob%d_%d", id, (int)c.line);
               ImGui::SetCursorScreenPos(ImVec2(x0, y0));
               const float before = v;
               const bool moved = KnobFloat(kid, &v, minV, maxV, fmt, diameter, accent, false, cellW, c.kp->posToValue, c.kp->valueToPos);
               PanelKit::UndoOnChange(&v, before);
               if (ImGui::IsItemActive())
                  sHeld[{ c.node, c.param }] = v;
               else
                  sHeld.erase({ c.node, c.param });
               if (moved)
               {
                  const float w = isInt ? std::round(v) : v;
                  gPerfPendingWrites[{ c.node, c.param }] = w;
                  live = w;
                  if (Busy())
                     sUserTurned.insert({ c.node, e.changes[c.line].key });
               }
               if (ImGui::IsItemDeactivatedAfterEdit())
                  sRefreshIn = 3;

               const std::string name = app::TruncateWithEllipsis(c.cp->label.empty() ? c.cp->key : c.cp->label, cellW - tok::space_2);
               char val[48];
               FormatAudioParam(val, sizeof val, fmt, live);
               const float ty = y0 + diameter + tok::space_2;
               const float nw = ImGui::CalcTextSize(name.c_str()).x;
               const float vw = ImGui::CalcTextSize(val).x;
               Surface::Text(dl, ImVec2(std::round(x0 + (cellW - nw) * 0.5f), ty), Dim(), name.c_str());
               Surface::Text(dl, ImVec2(std::round(x0 + (cellW - vw) * 0.5f), ty + lineH), ImGui::GetColorU32(ImGuiCol_Text), val);
            }
            const int rows = (k + perRow - 1) / perRow;
            ImGui::SetCursorScreenPos(o);
            Ui::Claim(ImVec2(inner, (float)rows * cellH + (float)(rows - tok::chat_change_knobs_inset) * tok::space_2));
         }
      }

      void DrawChange(Entry& e, EntryUi& ui, float width, int id, bool undoable)
      {
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const ImVec2 at = ImGui::GetCursorScreenPos();
         const float pad = tok::space_2;
         dl->ChannelsSplit(2);
         dl->ChannelsSetCurrent(1);
         ImGui::SetCursorScreenPos(ImVec2(at.x + pad, at.y + pad));
         ImGui::BeginGroup();
         const float inner = width - tok::chat_inner_ratio * pad;
         const float rowH = ImGui::GetTextLineHeight();
         {
            Weight cap(UiType::Weight::Medium);
            // The heading row is as tall as the Undo chip, so the mark, the word and the chip share one centre line.
            const ImVec2 h = ImGui::GetCursorScreenPos();
            const float headH = ChipButton::Height();
            const ImU32 accent = e.undone ? Dim() : (e.ok ? ImGui::GetColorU32(AccentEmphasisSelected()) : Red());
            glyph::Draw(dl, ImVec2(h.x + tok::space_1_5, h.y + headH * 0.5f), tok::icon_control, accent, IconsInfinite::Bolt);
            Surface::Text(dl, ImVec2(h.x + tok::space_4, std::round(h.y + (headH - ImGui::GetFontSize()) * 0.5f)), Dim(), e.undone ? T("Undone") : (e.ok ? T("Changed") : T("Did not run")));
            Ui::Claim(ImVec2(inner, headH + tok::space_1));
         }
         const ImU32 col = e.undone ? Dim() : ImGui::GetColorU32(ImGuiCol_Text);
         const size_t cap = 8;  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
         const size_t shown = ui.open ? e.changes.size() : std::min(e.changes.size(), cap);
         const std::vector<KnobCell> knobs = KnobCells(e, shown);
         for (size_t i = 0; i < shown; i++)
         {
            bool asKnob = false;
            for (const KnobCell& c : knobs)
               asKnob = asKnob || c.line == i;
            if (asKnob)
               continue;  // drawn as a knob below, its live value under it
            const chat::ChangeLine& l = e.changes[i];
            const std::vector<chat::Block>& blocks = BlocksFor(l.text);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            // Moved since the turn (an edit, randomize, a cable): say what the canvas shows now, dimmed.
            const std::string now = e.undone ? std::string() : chat::Drift(l, sCat);
            std::vector<chat::Seg> segs = blocks.empty() ? std::vector<chat::Seg>() : blocks[0].segs;
            if (!now.empty())
            {
               chat::Seg note;
               note.text = std::string(" · ") + T("now") + " " + now;
               note.dim = true;
               segs.push_back(note);
            }
            const float h = segs.empty() ? rowH : DrawFlow(segs, p, inner, id * tok::chat_change_ratio + (int)i, col);
            ImGui::SetCursorScreenPos(p);
            Ui::Claim(ImVec2(inner, h));
            if (!l.code.empty() && !e.undone)
            {
               char cid[40];
               std::snprintf(cid, sizeof cid, "##chcode%d_%d", id, (int)i);
               Ui::Spacer(Ui::Space::S0_5);
               DrawCodeChip(CodeTitle(l), l.code, cid);
               Ui::Spacer(Ui::Space::S0_5);
            }
         }
         DrawChangeKnobs(e, knobs, inner, id);
         if (e.changes.size() > shown)
         {
            char more[48];
            std::snprintf(more, sizeof more, T("%d more"), (int)(e.changes.size() - shown));
            ImGui::PushID(id);
            if (ChipButton::Draw(more, false))
               ui.open = true;
            ImGui::PopID();
         }
         for (const std::string& l : e.lines)
         {
            Ui::PushTextTone(ImGui::ColorConvertU32ToFloat4(e.undone ? Dim() : TextTint(tok::chat_change_shade)));
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + inner);
            ImGui::TextUnformatted(l.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
         }
         if (!e.ok && !e.text.empty())
         {
            Ui::PushTextTone(ImGui::ColorConvertU32ToFloat4(Red()));
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + inner);
            ImGui::TextUnformatted(e.text.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
         }
         ImGui::EndGroup();
         const float h = ImGui::GetItemRectMax().y - at.y + pad;
         if (undoable && e.ok && !e.undone)
         {
            const char* label = T("Undo");
            const float bw = ImGui::CalcTextSize(label).x + tok::chat_bw_ratio * tok::space_2;
            ImGui::SetCursorScreenPos(ImVec2(at.x + width - bw - pad, at.y + pad));
            ImGui::PushID(id);
            if (ChipButton::Draw(label, false))
            {
               json r;
               std::string err;
               if (HandleRpcCommand("undo", json::object(), r, err))
                  e.undone = true;
               RefreshCatalog(true);
               SaveNow();
            }
            ImGui::PopID();
         }
         dl->ChannelsSetCurrent(0);
         Surface::Well(dl, at, ImVec2(at.x + width, at.y + h), Surface::Tone::Rest);
         dl->ChannelsMerge();
         ImGui::SetCursorScreenPos(at);
         Ui::Claim(ImVec2(width, h));
      }

      // What the agent did, folded to one quiet row: "Made 3 changes · 1 failed", or "Working… 12s" with the
      // latest step under it while it runs. Unfolded, one row per step in plain words ("Added Noise"), the
      // command itself in the tooltip; a command with no plain words shows as itself, in monospace.
      void DrawSteps(Entry& e, EntryUi& ui, float width, int id, bool running, bool named, double since)
      {
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const ImVec2 at = ImGui::GetCursorScreenPos();
         const chat::StepView v = chat::ViewSteps(e.lines, e.marks);
         const bool any = !v.rows.empty();
         // One size ladder: the header reads at body size, like the agent's name and words; the steps under it are captions.
         Weight body(UiType::Weight::Medium);
         const float rowH = std::max(ImGui::GetTextLineHeight(), tok::chat_row_h_min) + tok::space_1;
         const float gutter = tok::chat_gutter;
         ImGui::PushID(id);
         if (UiInteract::Hit("##steps", ImVec2(width, rowH)) && any)
            ui.open = !ui.open;
         ImGui::PopID();
         const bool hot = ImGui::IsItemHovered() && any;
         const ImU32 dim = hot ? ImGui::GetColorU32(ImGuiCol_Text) : Dim();
         const float cy = at.y + rowH * 0.5f;
         if (running)
         {
            ImGui::SetCursorScreenPos(ImVec2(at.x + (gutter - BusyLine::kSpinner) * 0.5f, cy - BusyLine::kSpinner * 0.5f));
            BusyLine::Spinner();
         }
         else if (any)
            glyph::Draw(dl, ImVec2(at.x + gutter * 0.5f, cy), tok::icon_control, dim, ui.open ? IconsInfinite::ChevronDown : IconsInfinite::ChevronRight);
         std::string label;
         float tx = at.x + gutter;
         if (named)
         {
            DrawAvatar(dl, ImVec2(tx + tok::space_2, cy), tok::chat_avatar_r_sm, e.agent);
            tx += 22.0f;
            const char* name = AgentName(e.agent);
            Surface::Text(dl, ImVec2(tx, at.y + (rowH - ImGui::GetFontSize()) * 0.5f), AgentTint(e.agent), name);
            tx += ImGui::CalcTextSize(name).x;
            label = "  ·  ";
         }
         char count[96];
         if (running)
         {
            const int secs = since >= 0.0 ? (int)(ImGui::GetTime() - since) : 0;
            if (any && secs >= 3)
               std::snprintf(count, sizeof count, "%s  ·  %d %s  ·  %s", T("Working…"), (int)v.rows.size(), v.rows.size() == 1 ? T("step") : T("steps"), UiFmt::Clock(secs).c);
            else if (any)
               std::snprintf(count, sizeof count, "%s  ·  %d %s", T("Working…"), (int)v.rows.size(), v.rows.size() == 1 ? T("step") : T("steps"));
            else if (secs >= 3)
               std::snprintf(count, sizeof count, "%s  %s", T("Working…"), UiFmt::Clock(secs).c);
            else
               std::snprintf(count, sizeof count, "%s", T("Working…"));
         }
         else if (v.edits > 0)
            std::snprintf(count, sizeof count, v.edits == 1 ? T("Made %d change") : T("Made %d changes"), v.edits);
         else if (v.commands > 0)
            std::snprintf(count, sizeof count, "%s", T("Looked at the patch"));
         else
            std::snprintf(count, sizeof count, v.rows.size() == 1 ? T("%d step") : T("%d steps"), (int)v.rows.size());
         label += count;
         const float ty = at.y + (rowH - ImGui::GetFontSize()) * 0.5f;
         Surface::Text(dl, ImVec2(tx, ty), dim, label.c_str());
         if (!running && v.failed > 0)
         {
            char failed[48];
            std::snprintf(failed, sizeof failed, "  ·  %s", v.failed == 1 ? T("1 failed") : (std::to_string(v.failed) + " " + T("failed")).c_str());
            Surface::Text(dl, ImVec2(tx + ImGui::CalcTextSize(label.c_str()).x, ty), Red(), failed);
         }
         ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + rowH));
         UiType::Scope sub(UiType::Size::Body);
         // While running: show up to the last 3 steps (or every step if unfolded); when idle, show every step if unfolded.
         if (running && !any)
         {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float lineH = ImGui::GetFontSize() + tok::space_1;
            const char* hint = (e.agent == "field-coder") ? T("Starting local model / reading prompt…") : T("Thinking…");
            Ui::PushTextTone(ImGui::ColorConvertU32ToFloat4(Dim()));
            ImGui::RenderTextEllipsis(dl, ImVec2(p.x + gutter, p.y + (lineH - ImGui::GetFontSize()) * 0.5f), ImVec2(p.x + width, p.y + lineH), p.x + width, hint, nullptr, nullptr);
            ImGui::PopStyleColor();
            Ui::Claim(ImVec2(width, lineH));
         }
         else if ((ui.open && any) || (running && any))
         {
            ImFont* mono = TerminalMonoFont();
            constexpr size_t kLiveSteps = 3;
            const size_t from = (running && !ui.open && v.rows.size() > kLiveSteps) ? v.rows.size() - kLiveSteps : 0;
            const float lineH = ImGui::GetFontSize() + tok::space_1;
            for (size_t i = from; i < v.rows.size(); i++)
            {
               const chat::StepRow& r = v.rows[i];
               const ImVec2 p = ImGui::GetCursorScreenPos();
               const float x0 = p.x + gutter, x1 = p.x + width;
               const bool latestRunning = running && (i + 1 == v.rows.size());
               if (r.failed)
                  glyph::Draw(dl, ImVec2(p.x + gutter * 0.5f, p.y + lineH * 0.5f), tok::icon_control, Red(), IconsInfinite::Close);
               const ImU32 col = r.failed ? Red() : (latestRunning ? ImGui::GetColorU32(ImGuiCol_Text) : (r.note ? TextTint(tok::chat_steps_shade) : Dim()));
               const bool words = !r.phrase.empty();
               std::string one = words ? r.phrase : r.text.substr(0, r.text.find('\n'));
               if (words && r.times > 1)
                  one += "  \xC3\x97" + std::to_string(r.times);
               const bool monoRow = mono != nullptr && !r.note && !words;
               if (monoRow)
                  ImGui::PushFont(mono, ImGui::GetFontSize());
               Ui::PushTextTone(ImGui::ColorConvertU32ToFloat4(col));
               ImGui::RenderTextEllipsis(dl, ImVec2(x0, p.y + (lineH - ImGui::GetFontSize()) * 0.5f), ImVec2(x1, p.y + lineH), x1, one.c_str(), nullptr, nullptr);
               ImGui::PopStyleColor();
               if (monoRow)
                  ImGui::PopFont();
               Ui::Claim(ImVec2(width, lineH));
            }
         }
         Ui::Claim(ImVec2(width, tok::chat_spacer_h));
      }

      void DrawUser(const Entry& e, float width, int id)
      {
         // The line as typed, in a grey bubble on the right, its node names as chips; files under it.
         const chat::Parse p = chat::ParseLine(e.text, sCat);
         std::vector<chat::Seg> segs;
         size_t at = 0;
         std::vector<chat::Span> spans = p.spans;
         std::sort(spans.begin(), spans.end(), [](const chat::Span& a, const chat::Span& b) { return a.begin < b.begin; });
         for (const chat::Span& s : spans)
         {
            if (s.kind != chat::SpanKind::Node || s.node < 0 || s.begin < at)
               continue;
            if (s.begin > at)
               segs.push_back({ chat::Seg::Kind::Text, e.text.substr(at, s.begin - at), -1, "" });
            const chat::CatalogNode* n = sCat.Node(s.node);
            segs.push_back({ n != nullptr ? chat::Seg::Kind::Node : chat::Seg::Kind::Missing, n != nullptr ? n->title : e.text.substr(s.begin, s.end - s.begin), s.node, "" });
            at = s.end;
         }
         if (at < e.text.size())
            segs.push_back({ chat::Seg::Kind::Text, e.text.substr(at), -1, "" });
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const ImVec2 origin = ImGui::GetCursorScreenPos();
         float y = origin.y;
         if (!segs.empty())
         {
            const float maxW = std::max(tok::chat_bubble_min_w, width * tok::chat_bubble_max_frac);
            float textW = 0.0f;
            for (const chat::Seg& s : segs)
               textW += ImGui::CalcTextSize(s.text.c_str()).x + (s.kind == chat::Seg::Kind::Text ? 0.0f : tok::chat_user_ratio * tok::space_1 + tok::space_0_75);
            const float w = std::min(maxW, textW + tok::chat_user_ratio * tok::space_2 + tok::space_0_5);
            const ImVec2 box(origin.x + width - w, origin.y);
            dl->ChannelsSplit(2);
            dl->ChannelsSetCurrent(1);
            const float h = DrawFlow(segs, ImVec2(box.x + tok::space_2, box.y + tok::space_1 + 1.0f), w - tok::chat_user_ratio * tok::space_2, id, ImGui::GetColorU32(ImGuiCol_Text));
            dl->ChannelsSetCurrent(0);
            Surface::Well(dl, box, ImVec2(box.x + w, box.y + h + tok::chat_user_ratio * tok::space_1 + tok::space_0_5), Surface::Tone::Row);
            dl->ChannelsMerge();
            y += h + tok::chat_y_ratio * tok::space_1 + tok::space_0_5;
         }
         // Attached files: right-aligned chips, the path in the tooltip.
         float x = origin.x + width;
         for (size_t i = e.files.size(); i-- > 0;)
         {
            const std::string name = app::TruncateWithEllipsis(std::filesystem::path(AppPaths::FsPath(e.files[i])).filename().u8string(),
                                                               std::max(40.0f, width * tok::chat_name_min - tok::chat_user_ratio * tok::space_2));
            const float w = ImGui::CalcTextSize(name.c_str()).x + tok::chat_w_ratio * tok::space_2;
            if (x - w < origin.x + width * tok::chat_user_scale && x < origin.x + width)
               x = origin.x + width, y += tok::chat_y;
            x -= w;
            const ImVec2 p(x, y + tok::space_0_75);
            Surface::Edge(dl, p, ImVec2(p.x + w, p.y + tok::chat_user_gap), true);
            Surface::Text(dl, ImVec2(p.x + tok::space_2, p.y + (tok::chat_user_inset - ImGui::GetFontSize()) * 0.5f), TextTint(tok::chat_text_shade_sm), name.c_str());
            x -= tok::space_1;
         }
         if (!e.files.empty())
            y += tok::chat_y;
         ImGui::SetCursorScreenPos(origin);
         Ui::Claim(ImVec2(width, y - origin.y));
      }

      // A glass card: the same well and hairline the composer uses.
      void GlassCard(ImVec2 at, float width, float height)
      {
         ImDrawList* dl = ImGui::GetWindowDrawList();
         Surface::Well(dl, at, ImVec2(at.x + width, at.y + height), Surface::Tone::Band, tok::radius_control + tok::space_1);
         Surface::Edge(dl, at, ImVec2(at.x + width, at.y + height), false, tok::radius_control + tok::space_1);
      }

      // ── First run (docs/panels/CHAT.md, First run) ─────────────────────────────────
      // A card whose height follows what it holds: content goes on the top channel, the glass behind it once
      // the bottom is known.
      struct Card
      {
         ImVec2 at;
         float width = 0.0f, pad = 0.0f, x = 0.0f, inner = 0.0f;
         ImDrawListSplitter split;
      };

      void BeginCard(Card& c, float width)
      {
         c.at = ImGui::GetCursorScreenPos();
         c.width = width;
         c.pad = tok::space_3;
         c.x = c.at.x + c.pad;
         c.inner = std::max(tok::text_min_w, width - tok::chat_begin_card_ratio * c.pad);
         c.split.Split(ImGui::GetWindowDrawList(), 2);
         c.split.SetCurrentChannel(ImGui::GetWindowDrawList(), 1);
         ImGui::SetCursorScreenPos(ImVec2(c.x, c.at.y + c.pad));
      }

      void EndCard(Card& c)
      {
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const float bottom = ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y + c.pad;
         c.split.SetCurrentChannel(dl, 0);
         GlassCard(c.at, c.width, bottom - c.at.y);
         c.split.Merge(dl);
         ImGui::SetCursorScreenPos(c.at);
         Ui::Claim(ImVec2(c.width, bottom - c.at.y));
      }

      // Wrapped text at the card's left edge, one item tall.
      void CardText(const Card& c, const std::string& text, ImU32 col, float indent = 0.0f)
      {
         const ImVec2 p(c.x + indent, ImGui::GetCursorScreenPos().y);
         const float w = c.inner - indent;
         const ImVec2 sz = ImGui::CalcTextSize(text.c_str(), nullptr, false, w);
         Surface::Text(ImGui::GetWindowDrawList(), nullptr, 0.0f, p, col, text.c_str(), nullptr, w);
         ImGui::SetCursorScreenPos(p);
         Ui::Claim(ImVec2(w, sz.y));
      }

      void CardTitle(const Card& c, const std::string& text)
      {
         Weight s(UiType::Weight::Semibold);
         CardText(c, text, ImGui::GetColorU32(ImGuiCol_Text));
         Ui::Claim(ImVec2(tok::chat_spacer_w, tok::space_1));
      }

      // A row of buttons at the card's left edge; returns the index pressed, or -1.
      int CardButtons(const Card& c, std::initializer_list<std::pair<const char*, bool>> buttons)
      {
         // One row while they fit the card; a button that would run past its edge starts the next row.
         int pressed = -1, i = 0;
         const float h = tok::chat_h;
         float x = c.x, y = ImGui::GetCursorScreenPos().y + tok::space_1;
         for (const auto& [label, primary] : buttons)
         {
            const float w = ImGui::CalcTextSize(label, nullptr, true).x + tok::chat_w_ratio * tok::space_2;
            if (i > 0)
            {
               x += tok::space_1;
               if (x + w > c.x + c.inner)
                  x = c.x, y += h + tok::space_1;
            }
            ImGui::SetCursorScreenPos(ImVec2(x, y));
            x += w;
            if (ChipButton::Draw(label, primary, h))
               pressed = i;
            i++;
         }
         return pressed;
      }

      // A translated sentence with the agent's name in it.
      std::string Say(const std::string& key, const char* name)
      {
         std::string t = T(key.c_str());
         if (const size_t at = t.find("%s"); at != std::string::npos)
            t.replace(at, 2, name);
         return t;
      }

      // One step row: the Settings page's marks (check, error, amber dot, dash) and a label.
      void StepRow(const Card& c, CliSetup::StepState state, const std::string& label)
      {
         using S = CliSetup::StepState;
         const float rowH = tok::chat_step_row_h, size = tok::chat_size;
         const ImVec2 p(c.x, ImGui::GetCursorScreenPos().y);
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const ImVec2 m(p.x + size * 0.5f, p.y + rowH * 0.5f);
         const float r = size * tok::chat_step_row_scale;
         const bool light = Light();
         if (state == S::kOk || state == S::kSkipped)
            Surface::Tick(dl, m, r, tok::U32(tok::action_go, light), tok::chat_line_polyline_sm);
         else if (state == S::kFailed)
            glyph::Draw(dl, m, size, Red(), IconsInfinite::Error);
         else if (state == S::kRunning)
         {
            ImGui::SetCursorScreenPos(ImVec2(m.x - BusyLine::kSpinner * 0.5f, m.y - BusyLine::kSpinner * 0.5f));
            BusyLine::Spinner();
         }
         else
            Surface::Dash(dl, m, r * tok::chat_line_x, Dim(), tok::chat_step_row_stroke);
         const bool done = state == S::kOk || state == S::kSkipped;
         Surface::Text(dl, ImVec2(p.x + size + tok::space_2, p.y + (rowH - ImGui::GetFontSize()) * 0.5f),
                     state == S::kPending ? Dim() : (done ? TextTint(tok::chat_step_row_shade) : ImGui::GetColorU32(ImGuiCol_Text)), label.c_str());
         ImGui::SetCursorScreenPos(p);
         Ui::Claim(ImVec2(c.inner, rowH));
      }

      // Several setup steps shown as one row: failed wins, then all done, then running.
      CliSetup::StepState GroupState(const CliSetup::Status& st, std::initializer_list<const char*> ids, bool running)
      {
         using S = CliSetup::StepState;
         bool all = true, any = false;
         for (const CliSetup::StepStatus& s : st.steps)
            for (const char* id : ids)
               if (std::strcmp(s.id, id) == 0)
               {
                  if (s.state == S::kFailed)
                     return S::kFailed;
                  all = all && s.Green();
                  any = any || s.state == S::kRunning;
               }
         if (all && st.present)
            return S::kOk;
         return any || running ? S::kRunning : S::kPending;
      }

      // Step 0: this computer. True while it holds the first-run card (checking, or something blocks).
      bool DrawMachineCard(float width)
      {
         Onboard& o = sOnboard;
         if (!o.checked && o.probe == nullptr)
            StartMachineCheck();
         if (o.checked && !MachineBlocked())
            return false;
         Card c;
         BeginCard(c, width);
         if (!o.checked)
         {
            ImGui::SetCursorScreenPos(ImVec2(c.x, ImGui::GetCursorScreenPos().y + tok::space_1));
            BusyLine::Spinner();
            FormParts::Inline(0.0f, tok::space_2);
            ImGui::TextUnformatted(T("Checking this computer…"));
            EndCard(c);
            return true;
         }
         CardTitle(c, T("Before we start"));
         bool noCurl = false;
         for (const chat::Problem& p : chat::CheckMachine(o.facts))
            if (p.blocks)
            {
               CardText(c, T(p.text.c_str()), Red());
               noCurl = noCurl || p.kind == chat::Problem::Kind::NoFetch;
            }
         // Linux without curl: installing it needs the computer password, typed in a terminal.
         const int b = noCurl ? CardButtons(c, { { T("Check again"), true }, { T("Install curl"), false } }) : CardButtons(c, { { T("Check again"), true } });
         if (b == 0)
            StartMachineCheck();
         else if (b == 1)
            TerminalRunInNewTab("if command -v apt-get >/dev/null; then sudo apt-get install -y curl; "
                                "elif command -v dnf >/dev/null; then sudo dnf install -y curl; "
                                "elif command -v pacman >/dev/null; then sudo pacman -S --noconfirm curl; "
                                "elif command -v zypper >/dev/null; then sudo zypper install -y curl; fi");
         EndCard(c);
         return true;
      }

      // Steps 1-2: who to talk to, and whether there is an account.
      // Picking an agent only starts a check-in: nothing is installed, opened or signed in until the person
      // presses that stage's own button (the install card, then the sign-in card).
      void Choose(const std::string& id, bool hasAccount)
      {
         AgentState& s = sAgents[id];
         sOnboard.chosen = id;
         sOnboard.details = false;
         s.signUp = false;
         s.noAccount = !hasAccount;
         const AgentView v = ViewOf(id);
         s.asked = v.act == Act::SetUp || v.act == Act::TryAgain;
      }

      void DrawPickCard(float width)
      {
         Onboard& o = sOnboard;
         Card c;
         BeginCard(c, width);
         CardTitle(c, T("Who do you want to talk to?"));
         const float rowH = tok::chat_pick_card_row_h;
         ImDrawList* dl = ImGui::GetWindowDrawList();
         for (const CliSetup::Agent& a : CliSetup::Agents())
         {
            chat::AgentKind kind;
            if (!KindOf(a.id, kind))
               continue;
            const bool usable = o.facts.browser || chat::SignsInWithoutBrowser(kind);
            if (!usable && o.pick == a.id)
               o.pick = "claude";
            const bool on = o.pick == a.id;
            const ImVec2 p(c.at.x + tok::space_1, ImGui::GetCursorScreenPos().y);
            const float w = c.width - tok::chat_w_ratio * tok::space_1;
            ImGui::SetCursorScreenPos(p);
            ImGui::PushID(a.id);
            const bool click = UiInteract::Hit("##pick", ImVec2(w, rowH)) && usable;
            const bool hot = ImGui::IsItemHovered() && usable;
            ImGui::PopID();
            if (click)
               o.pick = a.id;
            if (on || hot)
               Surface::Well(dl, p, ImVec2(p.x + w, p.y + rowH), on ? Surface::Tone::Row : Surface::Tone::Rest);
            DrawAvatar(dl, ImVec2(c.x + tok::chat_pick_card_gap, p.y + rowH * 0.5f), tok::chat_avatar_r_lg, a.id);
            const float ty = p.y + (rowH - ImGui::GetFontSize()) * 0.5f;
            Surface::Text(dl, ImVec2(c.x + tok::chat_text_x_lg, ty), usable ? ImGui::GetColorU32(ImGuiCol_Text) : Dim(), a.name);
            {
               // What the account needs, or why this row cannot be used here.
               const std::string tag = usable ? chat::PlanTag(a.id) : std::string(T("Needs a browser"));
               Surface::Text(dl, ImVec2(c.x + c.inner - ImGui::CalcTextSize(tag.c_str()).x, ty), Dim(), tag.c_str());
            }
            ImGui::SetCursorScreenPos(ImVec2(c.x, p.y + rowH + tok::space_0_5));
            Ui::Claim(ImVec2(tok::chat_spacer_w, 0.0f));
         }
         for (const chat::Problem& p : chat::CheckMachine(o.facts))
            if (!p.blocks)
               CardText(c, T(p.text.c_str()), Dim());
         // One button: the provider's own sign-in page offers "Create account" to someone who has none.
         const CliSetup::Agent* pickAgent = CliSetup::FindAgent(o.pick);
         const std::string connect = Say("Connect %s", pickAgent != nullptr ? pickAgent->name : "");
         if (CardButtons(c, { { connect.c_str(), true } }) >= 0)
            Choose(o.pick, true);
         // Zero-friction local option: Field Coder works completely offline with no API key or browser sign-in.
         Extensions::Poll();
         const Extensions::State& ext = Extensions::GetState();
         static bool sWantInstallFieldCoder = false;
         if (sWantInstallFieldCoder && ext.catalogLoaded && ext.busyId.empty())
         {
            for (const Extensions::Pack& pk : ext.catalog)
               if (pk.id == "field-coder")
               {
                  Extensions::InstallAsync(pk);
                  sWantInstallFieldCoder = false;
                  break;
               }
         }
         CardText(c, T("Or run locally, free and offline (no account needed):"), Dim());
         if (FieldCoderReady())
         {
            if (CardButtons(c, { { T("Use Field Coder (Offline)"), false } }) == 0)
            {
               CliSetup::Prefs().agent = "field-coder";
               CliSetup::SaveConfig(CliSetup::PathsFor(AppPaths::AppSupportDir(), CliSetup::CurrentOs()).config, CliSetup::Prefs());
            }
         }
         else if (ext.busyId == "field-coder" || ext.busyId == "field-coder-model")
         {
            const int pct = ext.progress >= 0.0f ? (int)std::round(ext.progress * 100.0f) : -1;
            const std::string msg = pct >= 0 ? ext.busyLabel + " Field Coder (" + std::to_string(pct) + "%)..."
                                             : ext.busyLabel + " Field Coder...";
            CardText(c, msg, Dim());
         }
         else if (CardButtons(c, { { T("Install Field Coder (Offline)"), false } }) == 0)
         {
            bool started = false;
            if (ext.catalogLoaded)
               for (const Extensions::Pack& pk : ext.catalog)
                  if (pk.id == "field-coder")
                  {
                     Extensions::InstallAsync(pk);
                     started = true;
                     break;
                  }
            if (!started)
            {
               sWantInstallFieldCoder = true;
               Extensions::RefreshCatalog();
            }
         }
         if (!ext.catalogError.empty() && sWantInstallFieldCoder)
            CardText(c, ext.catalogError, Red());
         EndCard(c);
      }

      // Steps 3-4: one card from download to signed in.
      void DrawProgressCard(float width)
      {
         using namespace CliSetup;
         using S = StepState;
         Onboard& o = sOnboard;
         const Agent* a = FindAgent(o.chosen);
         if (a == nullptr)
         {
            o.chosen.clear();
            return;
         }
         AgentState& s = sAgents[a->id];
         const Status st = ParseStatus(ReadAll(PathsFor(AppPaths::AppSupportDir(), CurrentOs()).status), (long long)std::time(nullptr));
         const bool setting = s.setup != nullptr;
         const bool connected = s.ready.connected && !setting;
         const bool signingIn = s.login != nullptr || s.signingIn || s.signInOnFocus;
         Card c;
         BeginCard(c, width);
         if (s.asked && !setting && !s.failed)
         {
            CardTitle(c, Say(s.ready.installed ? "Connect %s to Infinite?" : "Install %s?", a->name));
            CardText(c, chat::SetUpNote(*a, CurrentOs() == Os::kWindows, s.ready.installed), Dim());
            const int b = CardButtons(c, { { s.ready.installed ? T("Connect") : T("Install"), true }, { T("Not now"), false } });
            EndCard(c);
            if (b == 0)
            {
               s.asked = false;
               Do(a->id, Act::SetUp);
            }
            else if (b == 1)
            {
               s.asked = false;
               s.noAccount = false;
               o.chosen.clear();
            }
            return;
         }
         CardTitle(c, Say("Setting up %s", a->name));
         // Rows: [account], ready, install, sign in. The setup script's five steps fold into two.
         if (s.signUp || s.signInOnFocus)
            StepRow(c, S::kRunning, T("Make your account"));
         S ready = connected ? S::kOk : GroupState(st, { "path", "headless", "node", "mcp" }, setting);
         S install = connected ? S::kOk : GroupState(st, { "agent" }, false);
         if (setting && ready == S::kOk && install == S::kPending)
            install = S::kRunning;
         if (!setting && s.failed && ready != S::kFailed && install != S::kFailed)
            (ready == S::kOk ? install : ready) = S::kFailed;
         if (!setting && !s.failed && !connected)
         {
            ready = ready == S::kRunning ? S::kPending : ready;
            install = install == S::kRunning ? S::kPending : install;
         }
         StepRow(c, ready, T("Get ready"));
         StepRow(c, install, Say("Install %s", a->name));
         const bool in = s.ready.signedIn && !s.authBroken;
         const S signIn = in ? S::kOk : (signingIn ? S::kRunning : (!s.loginError.empty() ? S::kFailed : S::kPending));
         StepRow(c, signIn, T("Sign in"));
         Ui::Claim(ImVec2(tok::chat_spacer_w, tok::space_1));

         bool back = false;
         if (!setting && s.failed)
         {
            // The failed step's own reason, else the step it stopped at.
            std::string reason, step;
            for (const StepStatus& x : st.steps)
               if (x.state == S::kFailed)
               {
                  reason = x.reason, step = x.id;
                  break;
               }
            const chat::Friendly f = chat::SetupProblem(reason, step, a->name);
            CardText(c, Say(f.text, a->name), Red());
            const bool password = f.kind == chat::Friendly::Kind::Password;
            const int b = password ? CardButtons(c, { { T("Type password"), true }, { T("Try again"), false }, { T("Details"), false }, { T("Pick again"), false } })
                                   : CardButtons(c, { { T("Try again"), true }, { T("Details"), false }, { T("Pick again"), false } });
            const int k = password ? b : (b < 0 ? -1 : b + 1);
            if (k == 0)
               OpenInTerminal(*a);
            else if (k == 1)
               Do(a->id, Act::TryAgain);
            else if (k == 2)
               o.details = !o.details;
            else if (k == 3)
               back = true;
            if (o.details && !s.setupLog.empty())
            {
               ImGui::SetCursorScreenPos(ImVec2(c.x, ImGui::GetCursorScreenPos().y + tok::space_1));
               FieldWell::InputTextMultiline("##setuplog", &s.setupLog, ImVec2(c.inner, tok::chat_progress_card_input_text_multiline_y), ImGuiInputTextFlags_ReadOnly);
            }
         }
         else if (s.signInOnFocus)
         {
            CardText(c, T("Make your account in the browser. Infinite goes on when you come back."), Dim());
            if (CardButtons(c, { { T("Open page again"), false } }) == 0)
               Platform::OpenExternalUrl(chat::SignUpUrl(a->id));
         }
         else if (s.login != nullptr)
         {
            if (s.codeSent)
               CardText(c, T("Checking the code…"), Dim());
            else if (s.needsCode)
            {
               if (s.codeRejected)
                  CardText(c, T("That code did not work. Copy it again from the browser."), Red());
               else
                  CardText(c, T("After you sign in, the page shows a code. Paste it here."), Dim());
               ImGui::SetCursorScreenPos(ImVec2(c.x, ImGui::GetCursorScreenPos().y + tok::space_1));
               DrawCodeEntry(s, c.inner);
            }
            else
               CardText(c, T("Finish in your browser…"), Dim());
            // No browser here: the address to open on another device.
            if (!o.facts.browser && !s.loginUrl.empty())
               CardText(c, s.loginUrl, TextTint(tok::chat_card_text_shade));
            const bool url = !s.loginUrl.empty();
            const char* again = o.facts.browser ? T("Open page again") : T("Copy address");
            const int b = url ? CardButtons(c, { { again, false }, { T("Cancel"), false } }) : CardButtons(c, { { T("Cancel"), false } });
            if (url && b == 0)
            {
               if (o.facts.browser)
                  Platform::OpenExternalUrl(s.loginUrl);
               else
                  ImGui::SetClipboardText(s.loginUrl.c_str());
            }
            else if (b == (url ? 1 : 0))
               Do(a->id, Act::Cancel);
         }
         else if (!s.loginError.empty() && !setting)
         {
            CardText(c, s.loginError, Red());
            const int b = CardButtons(c, { { T("Try again"), true }, { T("Details"), false }, { T("Pick again"), false } });
            if (b == 0)
               Do(a->id, Act::SignIn);
            else if (b == 1)
               o.details = !o.details;
            else if (b == 2)
               back = true;
            if (o.details && !s.loginLog.empty())
            {
               ImGui::SetCursorScreenPos(ImVec2(c.x, ImGui::GetCursorScreenPos().y + tok::space_1));
               std::string log = chat::StripAnsi(s.loginLog);
               FieldWell::InputTextMultiline("##loginlog", &log, ImVec2(c.inner, tok::chat_progress_card_input_text_multiline_y), ImGuiInputTextFlags_ReadOnly);
            }
         }
         else if (!setting && !signingIn && connected && !in)
         {
            // Set up, signed out, nothing running: say what the sign-in needs, then one press.
            CardText(c, chat::SignInNote(*a, CurrentOs() == Os::kWindows), Dim());
            const int b = s.noAccount ? CardButtons(c, { { T("Sign in"), true }, { T("Make an account"), false }, { T("Pick again"), false } })
                                      : CardButtons(c, { { T("Sign in"), true }, { T("Pick again"), false } });
            const int k = (!s.noAccount && b == 1) ? 2 : b;   // without the account button, "Pick again" is index 1
            if (k == 0)
               Do(a->id, Act::SignIn);
            else if (k == 1)
               Platform::OpenExternalUrl(chat::SignUpUrl(a->id));
            else if (k == 2)
               back = true;
         }
         EndCard(c);
         if (back)
         {
            s.signUp = s.signInOnFocus = s.noAccount = s.asked = false;
            s.loginError.clear();
            s.failed = false;
            o.chosen.clear();
         }
      }

      // First run, one card at a time: this computer, who to talk to, then setup and sign-in in one list.
      bool DrawSetup(float width)
      {
         if (AnyReady())
            return false;
         if (sOnboard.chosen.empty())
         {
            // Something already running (Settings started it): show that agent's progress.
            for (const auto& [id, s] : sAgents)
               if (s.setup != nullptr || s.login != nullptr)
                  sOnboard.chosen = id;
         }
         if (!sOnboard.chosen.empty())
            DrawProgressCard(width);
         else if (!DrawMachineCard(width))
            DrawPickCard(width);
         return true;
      }

      void DrawEmpty(float width)
      {
         const ImVec2 mn = ImGui::GetWindowPos();
         const float h = ImGui::GetWindowHeight();
         // The very first time: three things a beginner can press that make something to see or hear right away.
         const bool first = !CliSetup::Prefs().tried && AnyReady();
         const char* hello = first ? T("You're in") : T("What should we make?");
         {
            UiType::Scope s(UiType::Size::Body, UiType::Weight::Medium);
            const ImVec2 ts = ImGui::CalcTextSize(hello);
            Surface::Text(ImGui::GetWindowDrawList(), ImVec2(mn.x + (ImGui::GetWindowWidth() - ts.x) * 0.5f, mn.y + h * tok::chat_empty_ratio), TextTint(tok::chat_text_shade_lg), hello);
         }
         // Later: each fills the composer, nothing is sent until Enter. First time: each is sent at once.
         const char* ideas[3] = { T("Add a Noise and wire it to the output"), T("Make the colours drift slowly"), T("Explain this patch") };
         if (first)
            for (int i = 0; i < 3; i++)
               ideas[i] = T(chat::FirstIdeas()[(size_t)i].label);
         float y = mn.y + h * tok::chat_empty_scale + tok::chat_y_span;
         for (int i = 0; i < 3; i++)
         {
            const float w = std::min(width, ImGui::CalcTextSize(ideas[i]).x + tok::chat_empty_max * tok::space_3);
            ImGui::SetCursorScreenPos(ImVec2(mn.x + (ImGui::GetWindowWidth() - w) * 0.5f, y));
            ImGui::PushID(i);
            if (ChipButton::Draw(ideas[i], first && i == 0, tok::chat_empty_top, w, !first))
            {
               if (first)
               {
                  sInput = chat::FirstIdeas()[(size_t)i].prompt;
                  Send();
               }
               else
               {
                  sInput = ideas[i];
                  sRefocus = true;
                  sCursorToEnd = true;
               }
            }
            ImGui::PopID();
            y += tok::chat_empty_y;
         }
      }

      // ── Selecting an agent's words ──────────────────────────────────────────
      std::vector<int> PiecesOf(int entry)
      {
         std::vector<int> out;
         for (int i = 0; i < (int)sPieces.size(); i++)
            if (sPieces[(size_t)i].entry == entry)
               out.push_back(i);
         return out;
      }

      float XOf(const Piece& p, int ch)
      {
         ch = std::clamp(ch, 0, (int)p.text.size());
         return p.min.x + p.font->CalcTextSizeA(p.size, FLT_MAX, 0.0f, p.text.c_str(), p.text.c_str() + ch).x;
      }

      // The byte offset in `p` nearest the mouse's x, on a character boundary.
      int CharAt(const Piece& p, float mx)
      {
         if (mx <= p.min.x)
            return 0;
         if (mx >= p.max.x)
            return (int)p.text.size();
         const char* b = p.text.c_str();
         const char* end = b + p.text.size();
         const char* c = b;
         while (c < end)
         {
            unsigned int cp = 0;
            const int n = std::max(1, ImTextCharFromUtf8(&cp, c, end));
            const float l = XOf(p, (int)(c - b)), r = XOf(p, (int)(c - b) + n);
            if (mx < (l + r) * 0.5f)
               return (int)(c - b);
            c += n;
         }
         return (int)p.text.size();
      }

      // The nearest piece by line first, then along it.
      SelPos HitTest(const std::vector<int>& idx, ImVec2 m)
      {
         SelPos best;
         float bestKey = FLT_MAX;
         for (int k = 0; k < (int)idx.size(); k++)
         {
            const Piece& p = sPieces[(size_t)idx[(size_t)k]];
            const float dy = m.y < p.min.y ? p.min.y - m.y : (m.y > p.max.y ? m.y - p.max.y : 0.0f);
            const float dx = m.x < p.min.x ? p.min.x - m.x : (m.x > p.max.x ? m.x - p.max.x : 0.0f);
            const float key = dy * 10000.0f + dx;
            if (key < bestKey)
               bestKey = key, best.piece = k, best.ch = CharAt(p, m.x);
         }
         return best;
      }

      bool Before(SelPos a, SelPos b) { return a.piece != b.piece ? a.piece < b.piece : a.ch < b.ch; }

      std::string SelectedText(const std::vector<int>& idx, SelPos lo, SelPos hi)
      {
         std::string out;
         for (int k = lo.piece; k <= hi.piece && k < (int)idx.size(); k++)
         {
            const Piece& p = sPieces[(size_t)idx[(size_t)k]];
            if (k > lo.piece)
               out += p.breakBefore ? "\n" : (sPieces[(size_t)idx[(size_t)k - 1]].spaceAfter ? " " : "");
            const int a = k == lo.piece ? lo.ch : 0;
            const int b = k == hi.piece ? hi.ch : (int)p.text.size();
            if (b > a)
               out += p.text.substr((size_t)a, (size_t)(b - a));
         }
         return out;
      }

      // Reply: the words become a glass card above the composer; the cursor stays in the field.
      void QuoteInComposer(const std::string& text)
      {
         sReplyTo = text;
         sRefocus = sCursorToEnd = true;
      }

      bool sOverPill = false; // the mouse is on the Copy / Reply pill this frame
      int sPillPress = 0;     // 1 Copy, 2 Reply: pressed, waiting for the release

      void ClearSelection()
      {
         sSelEntry = -1;
         sSelDrag = false;
      }

      // After the rows: highlight, the Copy / Reply pill, and the mouse. Inside ##chatlog.
      void DrawSelection()
      {
         ImGuiWindow* win = ImGui::GetCurrentWindow();
         const ImGuiID selId = ImGui::GetID("##chatsel");
         const ImVec2 m = ImGui::GetMousePos();
         std::vector<int> idx = sSelEntry >= 0 ? PiecesOf(sSelEntry) : std::vector<int>();
         if (sSelEntry >= 0 && idx.empty())
            ClearSelection();
         // The drag follows the mouse, scrolling the log when it leaves the top or bottom.
         if (sSelDrag)
         {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
               sSelDrag = false;
               if (ImGui::GetActiveID() == selId)
                  ImGui::ClearActiveID();
               if (sSelA.piece == sSelB.piece && sSelA.ch == sSelB.ch)
                  ClearSelection();
            }
            else
            {
               ImGui::KeepAliveID(selId);
               sSelB = HitTest(idx, m);
               const float top = win->InnerRect.Min.y, bottom = win->InnerRect.Max.y;
               if (m.y < top)
                  ImGui::SetScrollY(ImGui::GetScrollY() - std::min(tok::chat_autoscroll_max, (top - m.y) * 0.5f + tok::space_0_5));
               else if (m.y > bottom)
                  ImGui::SetScrollY(ImGui::GetScrollY() + std::min(tok::chat_autoscroll_max, (m.y - bottom) * 0.5f + tok::space_0_5));
            }
         }
         const bool has = sSelEntry >= 0 && !idx.empty() && (sSelA.piece != sSelB.piece || sSelA.ch != sSelB.ch);
         SelPos lo = sSelA, hi = sSelB;
         if (Before(hi, lo))
            std::swap(lo, hi);
         lo.piece = std::min(lo.piece, (int)idx.size() - 1);
         hi.piece = std::min(hi.piece, (int)idx.size() - 1);
         if (has)
         {
            gChatSelectionFrame = ImGui::GetFrameCount();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImU32 col = ImGui::GetColorU32(ImGuiCol_TextSelectedBg);
            for (int k = lo.piece; k <= hi.piece; k++)
            {
               const Piece& p = sPieces[(size_t)idx[(size_t)k]];
               float x0 = XOf(p, k == lo.piece ? lo.ch : 0);
               float x1 = XOf(p, k == hi.piece ? hi.ch : (int)p.text.size());
               // The space after a word is part of the run, up to the next word on the same line.
               if (k < hi.piece && p.spaceAfter)
               {
                  const Piece& n = sPieces[(size_t)idx[(size_t)k + 1]];
                  if (!n.breakBefore && n.min.y == p.min.y)
                     x1 = n.min.x;
               }
               if (x1 > x0)
                  // ui-content-begin: chat transcript: the text selection highlight
                  dl->AddRectFilled(ImVec2(x0, p.min.y + 1.0f), ImVec2(x1, p.max.y - 1.0f), col);
                  // ui-content-end
            }
            if (!sSelDrag)
            {
               const Piece& hp = sPieces[(size_t)idx[(size_t)hi.piece]];
               const Piece& lp = sPieces[(size_t)idx[(size_t)lo.piece]];
               const float h = ChipButton::Height(), pad = tok::space_0_75;
               const float w = ImGui::CalcTextSize(T("Copy")).x + ImGui::CalcTextSize(T("Reply")).x + tok::chat_selection_scale_lg * tok::space_2 + tok::chat_selection_scale_sm * pad;
               ImVec2 at(XOf(hp, hi.ch) - w * 0.5f, hp.max.y + tok::space_1);
               if (at.y + h + tok::chat_selection_ratio * pad > win->InnerRect.Max.y)
                  at.y = lp.min.y - h - tok::chat_y_ratio * pad - tok::space_1;
               at.x = std::clamp(at.x, win->InnerRect.Min.x, win->InnerRect.Max.x - w);
               const ImVec2 bg1(at.x + w, at.y + h + tok::chat_selection_ratio * pad);
               Surface::Popup(dl, at, bg1, tok::radius_control + pad);
               // Hit-tested by hand, not ImGui items: while the composer holds focus ImGui hovers nothing else,
               // and the press would fall through to the words and start a new selection.
               const float cw = ImGui::CalcTextSize(T("Copy")).x + tok::chat_cw_ratio * tok::space_2;
               const ImRect copyR(ImVec2(at.x + pad, at.y + pad), ImVec2(at.x + pad + cw, at.y + pad + h));
               const ImRect replyR(ImVec2(copyR.Max.x + pad, at.y + pad), ImVec2(bg1.x - pad, at.y + pad + h));
               sOverPill = ImRect(at, bg1).Contains(m);
               int action = 0;
               for (int k = 0; k < 2; k++)
               {
                  const ImRect& r = k == 0 ? copyR : replyR;
                  const bool hov = r.Contains(m);
                  const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
                  Surface::Well(dl, r.Min, r.Max, Surface::Lift(hov));
                  const char* label = k == 0 ? T("Copy") : T("Reply");
                  const ImVec2 ts = ImGui::CalcTextSize(label);
                  Surface::Text(dl, ImVec2(std::round(r.Min.x + (r.GetWidth() - ts.x) * 0.5f), std::round(r.Min.y + (h - ts.y) * 0.5f)),
                              ImGui::GetColorU32(ImVec4(t.x, t.y, t.z, hov ? 1.0f : tok::chat_selection_y_lg)), label);
                  if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                     sPillPress = k + 1;
                  if (hov && sPillPress == k + 1 && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
                     action = k + 1;
               }
               if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
                  sPillPress = 0;
               if (action != 0)
               {
                  const std::string text = SelectedText(idx, lo, hi);
                  if (action == 1)
                     ImGui::SetClipboardText(text.c_str());
                  else
                     QuoteInComposer(text);
                  ClearSelection();
                  sOverPill = false;
                  return;
               }
            }
            const bool typing = ImGui::GetIO().WantTextInput;
            if (!typing && Keymap::Pressed(Keymap::Act::CopyText))
               ImGui::SetClipboardText(SelectedText(idx, lo, hi).c_str());
            if (!typing && Keymap::Cancel(false))
               ClearSelection();
         }
         // A press on an agent's words starts a selection; a double click takes the whole word.
         const bool pill = sOverPill && has && !sSelDrag;
         sOverPill = false;
         const bool here = ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && !pill && sPillPress == 0;
         if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !sSelDrag)
         {
            int entry = -1;
            for (const auto& [id, r] : sEntryRects)
               if (r.Contains(m))
                  entry = id;
            if (here && entry >= 0)
            {
               std::vector<int> ix = PiecesOf(entry);
               if (!ix.empty())
               {
                  sSelEntry = entry;
                  sSelA = sSelB = HitTest(ix, m);
                  if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                  {
                     sSelA.ch = 0;
                     sSelB.ch = (int)sPieces[(size_t)ix[(size_t)sSelB.piece]].text.size();
                  }
                  else
                  {
                     sSelDrag = true;
                     ImGui::SetActiveID(selId, win);   // the drag is ours: no window move, no canvas pan
                     ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
                  }
               }
            }
            else if (!pill && sPillPress == 0 && (here || !ImGui::IsWindowHovered()))
               ClearSelection();
         }
         if (here)
            for (const auto& [id, r] : sEntryRects)
               if (r.Contains(m))
                  ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
      }

      void DrawMessages(float height)
      {
         Ui::PushWindowPad(ImVec2(tok::space_3, tok::space_2));
         ImGui::BeginChild("##chatlog", ImVec2(0.0f, height), ImGuiChildFlags_AlwaysUseWindowPadding);
         ImGui::PopStyleVar();
         sPieces.clear();
         sEntryRects.clear();
         const float width = Ui::AvailW();
         const bool setup = DrawSetup(width);
         if (setup && !sThread.entries.empty())
            Ui::Spacer(Ui::Space::S3);
         if (!setup && sThread.entries.empty())
            DrawEmpty(width);
         if (sUi.size() != sThread.entries.size())
            sUi.resize(sThread.entries.size());
         int lastChange = -1;
         for (int i = 0; i < (int)sThread.entries.size(); i++)
            if (sThread.entries[(size_t)i].kind == Entry::Kind::Change)
               lastChange = i;
         const int agents = std::max(1, (int)sThread.sessions.size());
         (void)agents;
         for (int i = 0; i < (int)sThread.entries.size(); i++)
         {
            Entry& e = sThread.entries[(size_t)i];
            EntryUi& ui = sUi[(size_t)i];
            const Entry* prev = i > 0 ? &sThread.entries[(size_t)i - 1] : nullptr;
            if (prev != nullptr)
               Ui::Claim(ImVec2(0.0f, e.kind == Entry::Kind::User || prev->kind == Entry::Kind::User ? tok::space_4 : tok::space_1));
            // An agent's name sits over the first of its rows in a run of them.
            const bool label = prev == nullptr || prev->agent != e.agent || prev->kind == Entry::Kind::User;
            bool running = false;
            double since = -1.0;
            for (const Run& r : sRuns)
               if (r.steps == i)
                  running = true, since = r.startAt;
            ImGui::PushID(i);  // chips and buttons inside each row get ids of their own
            switch (e.kind)
            {
               case Entry::Kind::User:
                  DrawUser(e, width, i);
                  break;
               case Entry::Kind::Agent:
                  DrawAgent(e, ui, width, i, label);
                  break;
               case Entry::Kind::Change:
                  DrawChange(e, ui, width, i, i == lastChange && e.lines.size() + e.changes.size() > 0 && !Busy() &&
                                                 (prev != nullptr && prev->kind == Entry::Kind::User));
                  break;
               case Entry::Kind::Steps:
                  DrawSteps(e, ui, width, i, running, agents > 1, since);
                  break;
               case Entry::Kind::Note:
               case Entry::Kind::Error:
               {
                  if (e.kind == Entry::Kind::Note && e.text.find("](") != std::string::npos)
                  {
                     DrawBlocks(BlocksFor(e.text), width, i);  // guide answers carry buttons
                     break;
                  }
                  Ui::PushTextTone(e.kind == Entry::Kind::Error ? ImGui::ColorConvertU32ToFloat4(Red()) : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
                  ImGui::TextUnformatted(e.text.c_str());
                  ImGui::PopTextWrapPos();
                  ImGui::PopStyleColor();
                  if (e.kind == Entry::Kind::Note && e.text.rfind(T("Not allowed:"), 0) == 0)
                     DrawDeniedFix(e, i);
                  if (e.kind == Entry::Kind::Error)
                  {
                     ImGui::PushID(i);
                     const auto ag = sAgents.find(e.agent);
                     if (ag != sAgents.end() && ag->second.authBroken && ag->second.login == nullptr && ag->second.logout == nullptr)
                     {
                        const Act act = ViewOf(e.agent).act;
                        if (act == Act::SignIn || act == Act::SignInAgain || act == Act::SetUp || act == Act::TryAgain)
                           if (ChipButton::Draw(ActLabel(act), true))
                              Do(e.agent, act);
                     }
                     else if (ag != sAgents.end() && ag->second.login != nullptr)
                     {
                        ImGui::TextDisabled("%s", T("Finish in your browser…"));
                        DrawCodeEntry(ag->second, std::min(width, tok::chat_code_entry_w));
                     }
                     if (!e.detail.empty())
                     {
                        if (ChipButton::Draw(ui.open ? T("Hide details") : T("Details"), false, ChipButton::Height(), 0.0f, true))
                           ui.open = !ui.open;
                        if (ui.open)
                        {
                           UiType::Scope cap(UiType::Size::Caption);
                           ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
                           ImGui::TextDisabled("%s", e.detail.c_str());
                           ImGui::PopTextWrapPos();
                        }
                     }
                     ImGui::PopID();
                  }
                  break;
               }
            }
            ImGui::PopID();
         }
         DrawSelection();
         if (sCheck.active)
            ImGui::TextDisabled("%s", T("Checking the result…"));
         // Two or more agents at work: their avatars side by side, with a short count.
         if (sRuns.size() > 1)
         {
            Ui::Spacer(Ui::Space::S2);
            ImDrawList* wd = ImGui::GetWindowDrawList();
            const ImVec2 wat = ImGui::GetCursorScreenPos();
            const float r = tok::chat_r, step = r * tok::chat_step_ratio + tok::space_1;
            float x = wat.x + r + 1.0f;
            for (const Run& run : sRuns)
            {
               DrawAvatar(wd, ImVec2(x, wat.y + r + 1.0f), r, run.agent);
               x += step;
            }
            char buf[64];
            std::snprintf(buf, sizeof buf, T("%d working"), (int)sRuns.size());
            Surface::Text(wd, ImVec2(x + tok::space_1, wat.y + (r * tok::chat_messages_ratio + tok::chat_messages_inset - ImGui::GetFontSize()) * 0.5f), Dim(), buf);
            Ui::Claim(ImVec2(width, r * tok::chat_messages_ratio + tok::space_0_5));
         }
         Ui::Spacer(Ui::Space::S2);
         if (sScrollToEnd)
         {
            ImGui::SetScrollHereY(1.0f);
            sScrollToEnd = false;
         }
         EndChildSafe();
      }

      // The tint behind each exact name in the composer: a node in its colour, a param on a quiet well, an
      // agent in its own. Laid out the way the field wraps it; skipped once the field scrolls.
      void DrawTints(ImVec2 textAt, float wrapW)
      {
         if (sInput.empty())
            return;
         ImDrawList* dl = ImGui::GetWindowDrawList();
         ImFont* font = ImGui::GetFont();
         const float fs = ImGui::GetFontSize();
         const char* buf = sInput.c_str();
         const char* end = buf + sInput.size();
         std::vector<std::pair<size_t, size_t>> lines;
         for (const char* s = buf; s < end; s = (*s == '\n') ? s + 1 : s)
         {
            const char* e = ImFontCalcWordWrapPositionEx(font, fs, s, end, wrapW, ImDrawTextFlags_WrapKeepBlanks);
            lines.push_back({ (size_t)(s - buf), (size_t)(e - buf) });
            s = e;
         }
         for (const chat::Span& sp : sParse.spans)
         {
            ImU32 col = 0;
            if (sp.kind == chat::SpanKind::Node && sp.node >= 0)
            {
               const chat::CatalogNode* n = sCat.Node(sp.node);
               col = n != nullptr ? WithAlpha(CategoryU32(n->category), tok::chat_category_alpha) : 0;
            }
            else if (sp.kind == chat::SpanKind::Param && sp.node >= 0)
               col = TextTint(tok::chat_tints_shade);
            else if (sp.kind == chat::SpanKind::Agent && (sp.key == "agent" || Ready(sp.key)))
               col = WithAlpha(tok::U32(tok::pin_pred, Light()), tok::chat_category_alpha);
            if (col == 0 || sp.end > sInput.size())
               continue;
            for (size_t li = 0; li < lines.size(); li++)
            {
               const size_t a = std::max(sp.begin, lines[li].first), b = std::min(sp.end, lines[li].second);
               if (a >= b)
                  continue;
               const float x0 = textAt.x + font->CalcTextSizeA(fs, FLT_MAX, 0.0f, buf + lines[li].first, buf + a).x;
               const float x1 = textAt.x + font->CalcTextSizeA(fs, FLT_MAX, 0.0f, buf + lines[li].first, buf + b).x;
               const float y = textAt.y + fs * (float)li;
               // ui-content-begin: chat composer: tints under matched text
               dl->AddRectFilled(ImVec2(x0 - tok::space_0_5, y - 1.0f), ImVec2(x1 + tok::space_0_5, y + fs + 1.0f), col, tok::radius_cell);
               // ui-content-end
            }
         }
      }

      int VisualLines(float wrapW)
      {
         if (sInput.empty())
            return 1;
         const char* buf = sInput.c_str();
         const char* end = buf + sInput.size();
         int n = 0;
         for (const char* s = buf; s < end; s = (*s == '\n') ? s + 1 : s)
         {
            n++;
            s = ImFontCalcWordWrapPositionEx(ImGui::GetFont(), ImGui::GetFontSize(), s, end, wrapW, ImDrawTextFlags_WrapKeepBlanks);
         }
         return n + (sInput.back() == '\n' ? 1 : 0);
      }

      void DrawDropdown(ImVec2 anchor, float width)
      {
         if (!DropdownOpen())
         {
            sDropHovered = false;
            return;
         }
         const float rowH = tok::chat_dropdown_row_h;
         const int shown = std::min<int>((int)sCands.size(), 8);
         const float h = rowH * (float)shown + tok::chat_h_ratio * tok::space_1;
         ImGui::SetNextWindowPos(ImVec2(anchor.x, anchor.y - tok::space_1), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
         ImGui::SetNextWindowSize(ImVec2(width, h));
         Ui::PushWindowPad(ImVec2(tok::space_1, tok::space_1));
         Ui::PushWindowRounding(tok::radius_control);
         Ui::PushItemGap(ImVec2(0.0f, 0.0f));
         const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus;
         if (ImGui::Begin("##chatdropdown", nullptr, flags))
         {
            ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
            sDropHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            sPick = std::clamp(sPick, 0, (int)sCands.size() - 1);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float rowW = Ui::AvailW();
            const ImVec2 mouse = ImGui::GetIO().MouseDelta;
            for (int i = 0; i < (int)sCands.size(); i++)
            {
               const Cand& c = sCands[(size_t)i];
               const ImVec2 at = ImGui::GetCursorScreenPos();
               ImGui::PushID(i);
               // Pressed on mouse down: the field loses the keyboard on that same click.
               const bool clicked = UiInteract::Hit("##row", ImVec2(rowW, rowH), ImGuiButtonFlags_PressedOnClick) && !c.info;
               ImGui::PopID();
               const bool hovered = ImGui::IsItemHovered();
               if (hovered && !c.info && (mouse.x != 0.0f || mouse.y != 0.0f))
                  sPick = i, sPickByKey = false;
               if (i == sPick && !c.info)
               {
                  Surface::Well(dl, at, ImVec2(at.x + rowW, at.y + rowH), Surface::Lift(EnterPicks()));
                  if (sPickByKey && (at.y < ImGui::GetWindowPos().y || at.y + rowH > ImGui::GetWindowPos().y + ImGui::GetWindowHeight()))
                  {
                     ImGui::SetScrollHereY(at.y < ImGui::GetWindowPos().y ? 0.0f : 1.0f);
                     sPickByKey = false;
                  }
               }
               float x = at.x + tok::space_2;
               if (c.dot != 0)
               {
                  Surface::Dot(dl, ImVec2(x + tok::space_0_75, at.y + rowH * 0.5f), tok::chat_dropdown_r, c.dot);
                  x += tok::chat_x;
               }
               const float ty = at.y + (rowH - ImGui::GetFontSize()) * 0.5f;
               const float right = at.x + rowW - tok::space_2;
               // The value gets at most 45% of the row; the key keeps the rest, cut with an ellipsis.
               float dw = c.detail.empty() ? 0.0f : std::min(ImGui::CalcTextSize(c.detail.c_str()).x, rowW * tok::chat_dropdown_ratio);
               const float labelMax = right - (dw > 0.0f ? dw + tok::space_3 : 0.0f);
               Ui::PushTextTone(c.info ? ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled) : ImGui::GetStyleColorVec4(ImGuiCol_Text));
               ImGui::RenderTextEllipsis(dl, ImVec2(x, ty), ImVec2(labelMax, ty + ImGui::GetFontSize()), labelMax, c.label.c_str(), nullptr, nullptr);
               ImGui::PopStyleColor();
               if (dw > 0.0f)
               {
                  Ui::PushTextTone(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                  ImGui::RenderTextEllipsis(dl, ImVec2(right - dw, ty), ImVec2(right, ty + ImGui::GetFontSize()), right, c.detail.c_str(), nullptr, nullptr);
                  ImGui::PopStyleColor();
               }
               if (clicked)
               {
                  sPick = i;
                  AcceptInactive();
               }
            }
         }
         ImGui::End();
         ImGui::PopStyleVar(3);
      }

      // Cmd/Ctrl+V with copied files or a copied picture attaches them; text on the clipboard still pastes as text.
      bool PasteAttachments()
      {
         bool took = false;
         for (const std::string& f : Platform::ClipboardFiles())
            if (!chat::FileKind(f).empty() && std::find(sAttach.begin(), sAttach.end(), f) == sAttach.end())
               sAttach.push_back(f), took = true;
         if (took)
            return true;
         const char* text = ImGui::GetClipboardText();
         if (text != nullptr && text[0] != '\0')
            return false;
         std::vector<unsigned char> png, rgba;
         int w = 0, h = 0;
         if (!Platform::ClipboardImage(png, rgba, w, h))
            return false;
         if (png.empty())
            stbi_write_png_to_func([](void* ctx, void* data, int size) {
               auto* out = (std::vector<unsigned char>*)ctx;
               out->insert(out->end(), (unsigned char*)data, (unsigned char*)data + size);
            }, &png, w, h, 4, rgba.data(), w * 4);
         if (png.empty())
            return false;
         const std::string dir = ChatsDir() + "/pasted";
         std::error_code ec;
         std::filesystem::create_directories(AppPaths::FsPath(dir), ec);
         char stamp[32];
         const std::time_t now = std::time(nullptr);
         std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", std::localtime(&now));
         std::string path = dir + "/paste-" + stamp + ".png";
         for (int n = 2; std::filesystem::exists(AppPaths::FsPath(path)); n++)
            path = dir + "/paste-" + stamp + "-" + std::to_string(n) + ".png";
         std::ofstream out(AppPaths::FsPath(path), std::ios::binary);
         out.write((const char*)png.data(), (std::streamsize)png.size());
         if (!out)
            return false;
         sAttach.push_back(path);
         return true;
      }

      void TakeDrops()
      {
         // Files dropped on the panel (StageLayout hands them to the Terminal) attach when the chat shows.
         for (const std::string& f : gTerminalDropPending)
            if (!chat::FileKind(f).empty() && std::find(sAttach.begin(), sAttach.end(), f) == sAttach.end())
               sAttach.push_back(f);
         gTerminalDropPending.clear();
         // A node's "Reference in chat": its `@` name joins the line, and the cursor waits after it.
         if (sPendingRef >= 0)
         {
            RefreshCatalog(true);
            for (const chat::CatalogNode& n : sCat.nodes)
               if (n.index == sPendingRef)
               {
                  if (!sInput.empty() && sInput.back() != ' ' && sInput.back() != '\n')
                     sInput += ' ';
                  sInput += RefText(n) + " ";
                  sRefocus = sCursorToEnd = true;
               }
            sPendingRef = -1;
         }
      }

      // ---- menus: one look for every popup in the chat (glass well, 28 px rows, a check on the chosen one)

      void BeginMenuStyle()
      {
         Ui::PushWindowPad(ImVec2(tok::space_2, tok::space_2));
         Ui::PushWindowRounding(tok::radius_container);
         Ui::PushItemGap(ImVec2(0.0f, tok::space_0_5));
         Ui::PushPopupBorder(tok::chat_popup_border);
      }

      void EndMenuStyle() { ImGui::PopStyleVar(4); }

      void MenuLabel(const char* text, float w)
      {
         UiType::Scope cap(UiType::Size::Body, UiType::Weight::Semibold);  // same size as the rows and the pill
         const ImVec2 p = ImGui::GetCursorScreenPos();
         Ui::Claim(ImVec2(w, ImGui::GetTextLineHeight() + tok::space_2));
         Surface::Text(ImGui::GetWindowDrawList(), ImVec2(p.x + tok::space_2, p.y + tok::space_1), Dim(), text);
      }

      // One row: [avatar] label ........ sub  [check]. True when pressed (and enabled).
      bool MenuRow(const char* id, float w, const char* label, const char* sub, bool chosen, bool enabled, const std::string& avatar)
      {
         const float h = tok::chat_menu_row_h;
         const ImVec2 p = ImGui::GetCursorScreenPos();
         const bool pressed = UiInteract::Hit(id, ImVec2(w, h)) && enabled;
         const bool hot = ImGui::IsItemHovered() && enabled;
         ImDrawList* dl = ImGui::GetWindowDrawList();
         if (hot)
            Surface::Well(dl, p, ImVec2(p.x + w, p.y + h), Surface::Tone::Row);
         float x = p.x + tok::space_2;
         if (!avatar.empty())
         {
            DrawAvatar(dl, ImVec2(x + tok::chat_menu_row_gap, p.y + h * 0.5f), tok::chat_avatar_r_md, avatar);
            x += tok::chat_menu_row_inset + tok::space_2;
         }
         const float ty = p.y + (h - ImGui::GetFontSize()) * 0.5f;
         const float right = p.x + w - tok::space_2 - tok::space_3_5;
         float subW = 0.0f;
         if (sub != nullptr && sub[0] != '\0')
         {
            subW = ImGui::CalcTextSize(sub).x;
            Surface::Text(dl, ImVec2(right - subW, ty), Dim(), sub);
         }
         const float lmax = right - (subW > 0.0f ? subW + tok::space_2 : 0.0f);
         Ui::PushTextTone(enabled ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
         ImGui::RenderTextEllipsis(dl, ImVec2(x, ty), ImVec2(lmax, ty + ImGui::GetFontSize()), lmax, label, nullptr, nullptr);
         ImGui::PopStyleColor();
         if (chosen)
         {
            const ImVec2 c(p.x + w - tok::space_2 - tok::space_1_5, p.y + h * 0.5f);
            const ImU32 col = ImGui::GetColorU32(AccentEmphasisSelected());
            glyph::Draw(dl, c, tok::icon_sm, col, IconsInfinite::Check);
         }
         return pressed;
      }

      // The reply card above the composer, with the air under it: a caption line and one line of the quote,
      // sized from the fonts so a larger UI scale still fits. 0 when not replying.
      float ReplyHeight()
      {
         if (sReplyTo.empty())
            return 0.0f;
         float capFs;
         {
            UiType::Scope cap(UiType::Size::Caption);
            capFs = ImGui::GetFontSize();
         }
         return std::max(tok::chat_reply_height_min, tok::space_1_5 + capFs + tok::space_0_5 + ImGui::GetFontSize() + tok::chat_reply_height_gap) + tok::space_1_5;
      }

      std::vector<chat::Model>& ModelsOf(const std::string& agent)
      {
         static std::map<std::string, std::shared_ptr<chat::AgentRun>> sFetch;
         chat::AgentKind kind;
         std::vector<chat::Model>& list = sModels[agent];
         if (!KindOf(agent, kind))
            return list;
         if (list.empty())
            list = chat::FixedModels(kind);
         // One fetch at a time, only for an installed agent, and an empty answer (signed out, offline) waits a
         // minute before the next try: this runs every frame the picker or Settings shows.
         const auto st = sAgents.find(agent);
         // The status check of a signed-in agy fills this list itself.
         // Not checked yet (Settings opened before the chat) counts as worth one try: `agy models` needs no sign-in.
         const bool installed = st == sAgents.end() || (st->second.ready.installed && st->second.verify == nullptr);
         // A steady clock, not ImGui time: Settings and the self-test ask outside a frame.
         const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
         const auto at = sModelsFetchAt.find(agent);
         const bool due = at == sModelsFetchAt.end() || now - at->second >= 60.0;
         if (list.empty() && kind == chat::AgentKind::Antigravity && sFetch[agent] == nullptr && installed && due)
         {
            sModelsFetchAt[agent] = now;
            chat::AgentRun::Options o;
            o.kind = kind;
            o.raw = true;
            o.argv = { "agy", "models" };
            TerminalCommandEnv(o.env, o.cwd);
            sFetch[agent] = chat::AgentRun::Start(o);
         }
         // Codex's list is a file it keeps: read it whenever it is there, no process, no sign-in state needed.
         if (list.empty() && kind == chat::AgentKind::Codex && due)
         {
            sModelsFetchAt[agent] = now;
            const char* codexHome = std::getenv("CODEX_HOME");
            const char* home = std::getenv(CliSetup::CurrentOs() == CliSetup::Os::kWindows ? "USERPROFILE" : "HOME");
            const std::string dir = codexHome != nullptr && codexHome[0] != '\0' ? std::string(codexHome) : std::string(home != nullptr ? home : "") + "/.codex";
            list = chat::ParseCodexModels(ReadAll(dir + "/models_cache.json"));
         }
         if (sFetch[agent] != nullptr)
         {
            std::vector<chat::AgentEvent> drop;
            sFetch[agent]->Poll(drop);
            if (sFetch[agent]->Done())
            {
               list = chat::ParseAgyModels(sFetch[agent]->Log());
               sFetch[agent] = nullptr;
            }
         }
         return list;
      }

      // The model an agent's own settings choose, by its menu label when the menu has it; "" when none is set.
      // Read at most every few seconds: the picker asks every frame.
      std::string AgentDefaultModel(const std::string& agent, const std::vector<chat::Model>& list)
      {
         struct Seen
         {
            double at = -1e9;
            std::string value;
         };
         static std::map<std::string, Seen> sSeen;
         chat::AgentKind kind;
         if (!KindOf(agent, kind))
            return {};
         Seen& s = sSeen[agent];
         const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
         if (now - s.at >= 5.0)
         {
            s.at = now;
            const char* codexHome = std::getenv("CODEX_HOME");
            const char* home = std::getenv(CliSetup::CurrentOs() == CliSetup::Os::kWindows ? "USERPROFILE" : "HOME");
            s.value = chat::ConfiguredModel(kind, ReadAll(chat::ModelSettingsPath(kind, home != nullptr ? home : "", codexHome != nullptr ? codexHome : "")));
         }
         if (s.value.empty())
            return {};
         std::string low = s.value;
         std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return (char)std::tolower(c); });
         for (const chat::Model& m : list)
         {
            std::string id = m.id, label = m.label;
            std::transform(id.begin(), id.end(), id.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            std::transform(label.begin(), label.end(), label.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            std::string full = m.full;
            std::transform(full.begin(), full.end(), full.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            if ((id == low || label == low || (!full.empty() && full == low)) && !m.label.empty())
               return m.label;
         }
         return s.value;
      }

      // A tool-row pill: [avatar] text, a tint on hover. Drawn right to left from `right`; returns its left edge.
      // `maxW` caps it: a longer name ends in an ellipsis, the whole name in the tooltip.
      float Pill(const char* id, const std::string& avatar, const std::string& full, float right, float y, float h, bool& clicked, float maxW)
      {
         const float av = avatar.empty() ? 0.0f : tok::space_3_5 + tok::space_2;
         const std::string text = app::TruncateWithEllipsis(full, std::max(24.0f, maxW - av - tok::chat_pill_ratio * tok::space_2));
         const float w = av + ImGui::CalcTextSize(text.c_str()).x + tok::chat_w_ratio * tok::space_2;
         ImGui::SetCursorScreenPos(ImVec2(right - w, y));
         clicked = UiInteract::Hit(id, ImVec2(w, h));
         const bool hot = ImGui::IsItemHovered() || ImGui::IsPopupOpen(std::string(id).append("menu").c_str());
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
         if (hot)
            Surface::Well(dl, mn, mx, Surface::Tone::Rest);
         if (!avatar.empty())
            DrawAvatar(dl, ImVec2(mn.x + tok::space_2 + tok::chat_pill_gap, mn.y + h * 0.5f), tok::chat_avatar_r_xs, avatar);
         Surface::Text(dl, ImVec2(mn.x + tok::space_2 + av, mn.y + (h - ImGui::GetFontSize()) * 0.5f), hot ? ImGui::GetColorU32(ImGuiCol_Text) : Dim(), text.c_str());
         if (clicked)
            ImGui::OpenPopup(std::string(id).append("menu").c_str());
         return mn.x;
      }

      // The name a model shows under: the one picked for this agent, else the one its own settings choose,
      // else its first, else the agent's name.
      std::string ModelFace(const std::string& agent)
      {
         if (agent.empty())
            return {};
         const std::vector<chat::Model>& list = ModelsOf(agent);
         CliSetup::Config& prefs = CliSetup::Prefs();
         const std::string picked = prefs.models.count(agent) ? prefs.models[agent] : std::string();
         for (const chat::Model& m : list)
            if (!picked.empty() && m.id == picked && !m.label.empty())
               return m.label;
         const std::string theirs = AgentDefaultModel(agent, list);
         if (!theirs.empty())
            return theirs;
         for (const chat::Model& m : list)
            if (!m.label.empty())
               return m.label;
         return AgentName(agent);
      }

      // One pill in the tool row: the model that answers, from every connected agent's models in one menu,
      // each agent under its name. Picking a model picks its agent too. Settings keeps the same choice.
      // The composer, as in Claude: one row of [+] text [send] on a shared centre line inside the well (reply
      // and attachments above it), and the agent picker as a quiet row under the well.
      struct ComposerGeom
      {
         float padX = 0.0f, padV = 0.0f, tile = tok::chat_composer_tile, fieldW = 0.0f, wrapW = 0.0f, textH = 0.0f, chipsH = 0.0f, rowTop = 0.0f, rowH = 0.0f,
               wellH = 0.0f, pickerH = tok::chat_composer_picker_h, totalH = 0.0f;
         int lines = 1;
      };
      ComposerGeom Geom(float width)
      {
         ComposerGeom g;
         const float fs = ImGui::GetFontSize();
         g.padX = tok::space_2;
         g.padV = tok::space_2;
         g.fieldW = std::max(tok::chat_field_w_min, width - tok::chat_geom_ratio * (g.padX + g.tile + tok::space_2));
         g.wrapW = std::max(1.0f, g.fieldW - ImGui::GetStyle().ScrollbarSize);
         g.lines = VisualLines(g.wrapW);
         g.textH = fs * (float)std::clamp(g.lines, 1, tok::chat_text_h_hi) + tok::space_1;
         g.chipsH = ReplyHeight() + (sAttach.empty() ? 0.0f : tok::chat_geom_chips_h);
         g.rowTop = g.chipsH > 0.0f ? tok::space_3 + g.chipsH : g.padV;
         // The icons sit on the last text line's centre; the row is tall enough for both.
         g.rowH = std::max(g.tile, g.textH - tok::space_0_5 - fs * 0.5f + g.tile * 0.5f);
         g.wellH = g.rowTop + g.rowH + g.padV;
         g.totalH = g.wellH + tok::space_1 + g.pickerH;
         return g;
      }

      void DrawPicker(float right, float y, float h, float minLeft)
      {
         const float room = std::max(80.0f, right - minLeft - tok::space_1);
         const std::string cur = DefaultAgent();
         CliSetup::Config& prefs = CliSetup::Prefs();
         const float menuW = tok::chat_menu_w;
         bool clicked = false;
         Pill("##chatmodel", cur, cur.empty() ? std::string(T("Set up first")) : ModelFace(cur), right, y, h, clicked, room);
         ImGui::SetNextWindowPos(ImVec2(right, y - tok::space_1), ImGuiCond_Always, ImVec2(1.0f, 1.0f));
         ImGui::SetNextWindowSizeConstraints(ImVec2(menuW + tok::chat_picker_ratio * tok::space_2, 0.0f), ImVec2(menuW + tok::chat_picker_ratio * tok::space_2, tok::chat_window_h));
         BeginMenuStyle();
         if (MenuParts::BeginPopup("##chatmodelmenu"))
         {
            bool anyReady = false;
            for (const CliSetup::Agent& a : CliSetup::Agents())
            {
               if (sAgents.find(a.id) == sAgents.end() || !ViewOf(a.id).ready)
                  continue;
               anyReady = true;
               ImGui::PushID(a.id);
               MenuLabel(a.name, menuW);
               const std::vector<chat::Model>& list = ModelsOf(a.id);
               const std::string face = ModelFace(a.id);
               bool rows = false;
               for (const chat::Model& m : list)
               {
                  if (m.id.empty() || m.label.empty())
                     continue;
                  rows = true;
                  ImGui::PushID(m.id.c_str());
                  if (MenuRow("##m", menuW, m.label.c_str(), "", a.id == cur && m.label == face, true, std::string()))
                  {
                     prefs.agent = a.id;
                     prefs.models[a.id] = m.id;
                     SaveCliConfig();
                     ImGui::CloseCurrentPopup();
                  }
                  ImGui::PopID();
               }
               if (!rows && MenuRow("##only", menuW, face.c_str(), "", a.id == cur, true, std::string()))
               {
                  prefs.agent = a.id;
                  SaveCliConfig();
                  ImGui::CloseCurrentPopup();
               }
               ImGui::PopID();
            }
            if (FieldCoderReady())
            {
               anyReady = true;
               ImGui::PushID("field-coder");
               MenuLabel(T("Field Coder (Offline)"), menuW);
               if (MenuRow("##fc", menuW, "Field Coder", T("Local"), cur == "field-coder", true, "field-coder"))
               {
                  prefs.agent = "field-coder";
                  SaveCliConfig();
                  ImGui::CloseCurrentPopup();
               }
               ImGui::PopID();
            }
            if (!anyReady)
               for (const CliSetup::Agent& a : CliSetup::Agents())
               {
                  if (sAgents.find(a.id) == sAgents.end())
                     continue;
                  ImGui::PushID(a.id);
                  const AgentView v = ViewOf(a.id);
                  const bool acts = v.act == Act::SetUp || v.act == Act::TryAgain || v.act == Act::SignIn || v.act == Act::SignInAgain;
                  if (MenuRow("##a", menuW, a.name, acts ? ActLabel(v.act) : v.status.c_str(), false, acts, a.id))
                     Do(a.id, v.act);
                  ImGui::PopID();
               }
            MenuParts::EndPopup();
         }
         EndMenuStyle();
      }

      void DrawComposer(float width)
      {
         TakeDrops();
         sParse = chat::ParseLine(sInput, sCat);
         sCands = Candidates(sParse);
         const std::string key = std::to_string((int)sParse.slot) + "|" + std::to_string(sParse.partialBegin) + "|" + sParse.partial;
         if (key != sDropKey)
         {
            sDropKey = key;
            sPick = 0;
            sPickMoved = false;
            while (sPick < (int)sCands.size() && sCands[(size_t)sPick].info)
               sPick++;
         }
         if (sInput.empty())
            sDismissed.clear();

         const float pad = tok::space_3;  // reply and attachment chips sit this far in
         const float fs = ImGui::GetFontSize();
         const float padY = tok::space_0_5;
         const ComposerGeom g = Geom(width);
         const float fieldW = g.fieldW, wrapW = g.wrapW, textH = g.textH, wellH = g.wellH;
         const int lines = g.lines;
         const float replyH = ReplyHeight();
         const ImVec2 at = ImGui::GetCursorScreenPos();
         ImDrawList* dl = ImGui::GetWindowDrawList();
         Surface::Well(dl, at, ImVec2(at.x + width, at.y + wellH), Surface::Tone::Row, tok::radius_control * tok::chat_composer_ratio);
         Surface::Edge(dl, at, ImVec2(at.x + width, at.y + wellH), false, tok::radius_control * tok::chat_composer_ratio);

         // Reply: a glass card inside the well, an accent edge, who it quotes in one line, a close mark.
         if (replyH > 0.0f)
         {
            float capFs;
            {
               UiType::Scope cap(UiType::Size::Caption);
               capFs = ImGui::GetFontSize();
            }
            const ImVec2 a(at.x + pad, at.y + pad), b(at.x + width - pad, at.y + pad + replyH - tok::space_1_5);
            const float r = tok::radius_control + tok::space_0_5;
            Surface::Well(dl, a, b, Surface::Tone::Rest, r);
            Surface::Edge(dl, a, b, false, r);
            Surface::Bar(dl, ImVec2(a.x + tok::space_2, a.y + tok::space_2), ImVec2(a.x + tok::chat_composer_gap, b.y - tok::space_2), ImGui::GetColorU32(ImGuiCol_CheckMark), tok::radius_cell);
            std::string one = sReplyTo;
            for (char& c : one)
               if (c == '\n' || c == '\r' || c == '\t')
                  c = ' ';
            {
               UiType::Scope cap(UiType::Size::Caption);
               Surface::Text(dl, ImVec2(a.x + tok::chat_text_x_sm, a.y + tok::space_1_5), Dim(), T("Replying to"));
            }
            ImGui::RenderTextEllipsis(dl, ImVec2(a.x + tok::chat_text_x_sm, a.y + tok::space_2 + capFs), ImVec2(b.x - tok::chat_text_ellipsis_x, b.y), b.x - tok::chat_text_ellipsis_x, one.c_str(), nullptr, nullptr);
            const float midY = (a.y + b.y) * 0.5f;
            ImGui::SetCursorScreenPos(ImVec2(b.x - tok::chat_unreply_x, midY - tok::space_3));
            const bool close = UiInteract::Hit("##unreply", ImVec2(tok::chat_composer_hit_x, tok::chat_composer_hit_y));
            glyph::Draw(dl, ImVec2(b.x - tok::space_3_5, midY), tok::icon_control, ImGui::IsItemHovered() ? ImGui::GetColorU32(ImGuiCol_Text) : Dim(), IconsInfinite::Close);
            if (close)
               sReplyTo.clear();
         }

         // Attached files, each with a remove mark.
         float x = at.x + pad;
         int remove = -1;
         for (size_t i = 0; i < sAttach.size(); i++)
         {
            const std::string name = std::filesystem::path(AppPaths::FsPath(sAttach[i])).filename().u8string();
            const float w = std::min(ImGui::CalcTextSize(name.c_str()).x, tok::chat_composer_max) + tok::space_2 + tok::chat_w_gap;
            // No room for the next chip: the rest are counted, every path in the tooltip, so none goes unseen.
            const std::string more = "+" + std::to_string(sAttach.size() - i);
            const float moreW = ImGui::CalcTextSize(more.c_str()).x + tok::chat_more_w_ratio * tok::space_2;
            if (x + w + (i + 1 < sAttach.size() ? moreW + tok::space_1 : 0.0f) > at.x + width - pad)
            {
               const ImVec2 p(x, at.y + pad + replyH);
               Surface::Well(dl, p, ImVec2(p.x + moreW, p.y + tok::chat_fill_y), Surface::Tone::Row);
               Surface::Text(dl, ImVec2(p.x + tok::space_2, p.y + (tok::chat_fs_inset - fs) * 0.5f), Dim(), more.c_str());
               break;
            }
            const ImVec2 p(x, at.y + pad + replyH);
            Surface::Well(dl, p, ImVec2(p.x + w, p.y + tok::chat_fill_y), Surface::Tone::Row);
            Ui::PushTextTone(ImGui::GetStyleColorVec4(ImGuiCol_Text));
            ImGui::RenderTextEllipsis(dl, ImVec2(p.x + tok::space_2, p.y + (tok::chat_fs_inset - fs) * 0.5f), ImVec2(p.x + w - tok::chat_text_x_sm, p.y + tok::chat_fill_y), p.x + w - tok::chat_text_x_sm, name.c_str(), nullptr, nullptr);
            ImGui::PopStyleColor();
            ImGui::SetCursorScreenPos(ImVec2(p.x + w - tok::chat_text_x_sm, p.y + 1.0f));
            ImGui::PushID((int)i);
            if (UiInteract::Hit("##unattach", ImVec2(tok::chat_ui_interact_x, tok::chat_ui_interact_y)))
               remove = (int)i;
            const ImU32 mark = ImGui::IsItemHovered() ? ImGui::GetColorU32(ImGuiCol_Text) : Dim();
            ImGui::PopID();
            glyph::Draw(dl, ImVec2(p.x + w - tok::space_2_5, p.y + tok::chat_composer_gap), tok::icon_control, mark, IconsInfinite::Close);
            x += w + tok::space_1;
         }
         if (remove >= 0)
            sAttach.erase(sAttach.begin() + remove);

         // The text: wraps, grows to six lines, then scrolls. Enter sends, Shift+Enter breaks the line.
         // The text sits between the two icon tiles; one line is centred on the row, more lines grow upward
         // from the icons, which stay on the last line's centre.
         const float rowTop = at.y + g.rowTop;
         const float midY = std::floor(rowTop + g.rowH - g.tile * 0.5f);
         const ImVec2 fieldAt(at.x + g.padX + g.tile + tok::space_2, midY + fs * 0.5f + padY - textH - 1.0f);  // -1: the text's visual middle sits a pixel under its line middle
         if (lines <= 6)
            DrawTints(ImVec2(fieldAt.x, fieldAt.y + padY), wrapW);
         if (sInput.empty())
         {
            // A narrow window cuts the hint short rather than running it under Send.
            const float end = fieldAt.x + fieldW - tok::space_1;
            FormParts::TintedText(Dim(), [&] {
               ImGui::RenderTextEllipsis(dl, ImVec2(fieldAt.x, fieldAt.y + padY), ImVec2(end, fieldAt.y + padY + fs), end,
                                         !Busy() ? T("Ask, or type @ to name a node") : T("Add to the queue"), nullptr, nullptr);
            });
         }
         ImGui::SetCursorScreenPos(fieldAt);
         Ui::PushFramePad(ImVec2(0.0f, padY));
         Ui::PushFrameBorder(0.0f);
         Ui::PushFrameFill(ImVec4(0, 0, 0, 0));
         if (sRefocus)
         {
            UiInteract::FocusHere();
            sRefocus = false;
         }
         const bool enterPicks = EnterPicks();
         // A paste that attaches takes the key, so the field does not also paste a file's name.
         static bool sInputWasActive = false;
         const ImGuiIO& io = ImGui::GetIO();
         if (sInputWasActive && (io.KeyCtrl || io.KeySuper) && Keymap::KeyPressed(Keymap::Act::Paste) && PasteAttachments())
            ImGui::SetKeyOwner(ImGuiKey_V, ImGui::GetID("##chatpaste"), ImGuiInputFlags_LockThisFrame);
         const ImGuiInputTextFlags flags = ImGuiInputTextFlags_WordWrap | ImGuiInputTextFlags_CtrlEnterForNewLine | ImGuiInputTextFlags_EnterReturnsTrue |
                                           ImGuiInputTextFlags_CallbackAlways | ImGuiInputTextFlags_CallbackCompletion;
         const bool enter = FieldWell::InputTextMultiline("##chatinput", &sInput, ImVec2(fieldW, textH), flags, InputCallback);
         const bool active = ImGui::IsItemActive();
         sInputWasActive = active;
         // The well itself shows where typing goes: no keyboard-nav ring around it.
         if (active || ImGui::IsItemFocused())
            ImGui::GetCurrentContext()->NavCursorVisible = false;
         ImGui::PopStyleColor();
         ImGui::PopStyleVar(2);
         if (enter)
         {
            if (enterPicks)
               AcceptInactive();
            else
               Send();
            sRefocus = true;
         }
         if (active && Keymap::Cancel(true) && DropdownOpen())
         {
            sDismissed = sDropKey;
            sRefocus = true;
            sCursorToEnd = true;
         }

         // Attach on the left, Send/Stop on the right: the same 24 px icon tile, mirrored on the well's edge.
         const float sendW = g.tile;
         const ImVec2 ac(std::floor(at.x + g.padX + sendW * 0.5f), midY);
         ImGui::SetCursorScreenPos(ImVec2(ac.x - sendW * 0.5f, ac.y - sendW * 0.5f));
         if (UiInteract::Hit("##chatattach", ImVec2(sendW, sendW)))
         {
            for (const std::string& f : Platform::OpenFilesDialog(T("Attach files"), chat::AttachExtensions()))
               if (std::find(sAttach.begin(), sAttach.end(), f) == sAttach.end())
                  sAttach.push_back(f);
            sRefocus = true;
         }
         {
            const bool hot = ImGui::IsItemHovered();
            if (hot)
            {
               Surface::Well(dl, ImVec2(ac.x - sendW * 0.5f, ac.y - sendW * 0.5f), ImVec2(ac.x + sendW * 0.5f, ac.y + sendW * 0.5f), Surface::Tone::Hover);
               Tip::Show("%s", T("Attach files"));
            }
            glyph::Draw(dl, ac, tok::icon_control, hot ? ImGui::GetColorU32(ImGuiCol_Text) : TextTint(tok::chat_composer_shade_lg), IconsInfinite::Plus);
         }
         // Send and Stop: Send fills with the accent once there is something to send; Stop is a neutral tile
         // while an agent works.
         const ImVec2 sc(std::floor(at.x + width - g.padX - sendW * 0.5f), midY);
         const ImVec2 tileMn(sc.x - sendW * 0.5f, sc.y - sendW * 0.5f), tileMx(sc.x + sendW * 0.5f, sc.y + sendW * 0.5f);
         ImGui::SetCursorScreenPos(tileMn);
         if (Busy())
         {
            const bool stop = UiInteract::Hit("##chatstop", ImVec2(sendW, sendW));
            const bool hot = ImGui::IsItemHovered();
            Surface::Well(dl, tileMn, tileMx, Surface::Lift(hot, Surface::Tone::Hover, Surface::Tone::On));
            glyph::Draw(dl, sc, tok::icon_control, ImGui::GetColorU32(ImGuiCol_Text), IconsInfinite::StopFill);
            if (hot)
               Tip::Show("%s", T("Stop"));
            if (stop)
            {
               sQueueHold = true;
               for (Run& r : sRuns)
               {
                  if (r.run != nullptr)
                     r.run->Stop();
                  if (r.customRun != nullptr)
                     r.customRun->Stop();
               }
            }
         }
         else
         {
            const bool canSend = !sInput.empty() || !sAttach.empty();
            const bool clicked = UiInteract::Hit("##chatsend", ImVec2(sendW, sendW));
            const bool hot = ImGui::IsItemHovered();
            if (canSend)
               Surface::Accent(dl, tileMn, tileMx, !hot);
            glyph::Draw(dl, sc, tok::icon_control, canSend ? tok::Role(tok::col::ink_white) : TextTint(tok::chat_composer_shade_sm), IconsInfinite::Send);
            if (hot && canSend)
               Tip::Show("%s", T("Send"));
            if (clicked && canSend)
            {
               Send();
               sRefocus = true;
            }
         }
         // The agent and model, under the well at its right edge.
         DrawPicker(at.x + width - tok::space_1, at.y + wellH + tok::space_1, g.pickerH, at.x + tok::space_1);
         ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + g.totalH));
         Ui::Claim(ImVec2(width, 0.0f));
         if (active || sDropHovered)
            DrawDropdown(ImVec2(at.x, at.y), std::min(width, tok::chat_dropdown_max_w));
         else
            sDropHovered = false;
      }

      std::string Age(long long t)
      {
         const long long d = std::max(0LL, (long long)std::time(nullptr) - t);
         char buf[24];
         if (d < 60)
            return T("now");
         if (d < 3600)
            std::snprintf(buf, sizeof buf, "%lldm", d / 60);
         else if (d < 86400)
            std::snprintf(buf, sizeof buf, "%lldh", d / 3600);
         else
            std::snprintf(buf, sizeof buf, "%lldd", d / 86400);
         return buf;
      }

      // The saved chats, on the left like the sidebar in Claude: search, one row per chat, new chat on top.
      void DrawRail(float w, float h)
      {
         const ImVec2 at = ImGui::GetCursorScreenPos();
         ImDrawList* dl = ImGui::GetWindowDrawList();
         Surface::Well(dl, at, ImVec2(at.x + w, at.y + h), Surface::Tone::Band);
         Surface::Rule(dl, ImVec2(at.x + w - tok::px_align, at.y), ImVec2(at.x + w - tok::px_align, at.y + h));
         const float pad = tok::space_2;
         const float rowW = w - tok::chat_row_w_ratio * pad - 1.0f;
         ImGui::SetCursorScreenPos(ImVec2(at.x + pad, at.y + pad));
         if (MenuRow("##railnew", rowW, T("New chat"), "", false, !Busy(), std::string()))
            NewChat();
         ImGui::SetCursorScreenPos(ImVec2(at.x + pad, ImGui::GetCursorScreenPos().y + tok::space_1));
         FormParts::SearchInput("##chatfind", T("Search chats"), sHistoryFilter, sizeof sHistoryFilter, rowW);
         ImGui::SetCursorScreenPos(ImVec2(at.x + pad, ImGui::GetCursorScreenPos().y + tok::space_2));
         std::string needle = sHistoryFilter;
         std::transform(needle.begin(), needle.end(), needle.begin(), [](unsigned char c) { return (char)std::tolower(c); });
         ImGui::BeginChild("##railList", ImVec2(rowW, std::max(tok::chat_rail_min, at.y + h - ImGui::GetCursorScreenPos().y - pad)), false, ImGuiWindowFlags_NoBackground);
         std::string removeId;
         if (sHistory.empty())
            ImGui::TextDisabled("%s", T("No saved chats"));
         for (const chat::ThreadInfo& t : sHistory)
         {
            if (!needle.empty())
            {
               std::string title = t.title;
               std::transform(title.begin(), title.end(), title.begin(), [](unsigned char c) { return (char)std::tolower(c); });
               if (title.find(needle) == std::string::npos)
                  continue;
            }
            ImGui::PushID(t.id.c_str());
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float rw = Ui::AvailW();
            const float rh = tok::chat_rh;
            const bool open = UiInteract::Hit("##open", ImVec2(rw - tok::space_5, rh));
            const bool hot = ImGui::IsMouseHoveringRect(p, ImVec2(p.x + rw, p.y + rh));
            ImDrawList* cd = ImGui::GetWindowDrawList();
            const bool current = t.id == sThread.id;
            if (hot || current)
               Surface::Well(cd, p, ImVec2(p.x + rw, p.y + rh), current ? Surface::Tone::Hover : Surface::Tone::Rest);
            const float ty = p.y + (rh - ImGui::GetFontSize()) * 0.5f;
            const std::string age = Age(t.updated);
            const float aw = ImGui::CalcTextSize(age.c_str()).x;
            const float tmax = p.x + rw - (hot ? 24.0f : aw + tok::space_2) - tok::space_1;
            ImGui::RenderTextEllipsis(cd, ImVec2(p.x + tok::space_2, ty), ImVec2(tmax, p.y + rh), tmax, t.title.empty() ? "…" : t.title.c_str(), nullptr, nullptr);
            if (!hot)
               Surface::Text(cd, ImVec2(p.x + rw - aw - tok::space_2, ty), Dim(), age.c_str());
            FormParts::Inline(0.0f, 0.0f);
            if (UiInteract::Hit("##delete", ImVec2(tok::chat_rail_hit_x, rh)))
               removeId = t.id;
            if (hot)
               glyph::Draw(cd, ImVec2(p.x + rw - tok::space_3, p.y + rh * 0.5f), tok::icon_control, ImGui::IsItemHovered() ? ImGui::GetColorU32(ImGuiCol_Text) : Dim(), IconsInfinite::Close);
            if (ImGui::IsItemHovered())
               Tip::Show("%s", T("Delete"));
            if (open && !Busy())
               OpenThread(t.path);
            ImGui::PopID();
         }
         EndChildSafe();
         if (!removeId.empty())
         {
            chat::DeleteThread(ChatsDir(), removeId);
            sHistory.erase(std::remove_if(sHistory.begin(), sHistory.end(), [&](const chat::ThreadInfo& t) { return t.id == removeId; }), sHistory.end());
            if (removeId == sThread.id)
               NewChat();
         }
      }

      // The code pane: the chat header's row (title left, Copy and Close right), then the code, monospace,
      // numbered, scrolling both ways so a long line never wraps into the next one.
      void DrawCodePane(float width, float height)
      {
         const ImVec2 at = ImGui::GetCursorScreenPos();
         ImDrawList* dl = ImGui::GetWindowDrawList();
         Surface::Pane(dl, at, ImVec2(at.x + width, at.y + height), tok::radius_control);
         const float rowH = tok::chat_step_row_h;
         {
            Weight s(UiType::Weight::Medium);
            const float right = at.x + width - tok::space_1 - tok::chat_right_ratio * tok::chat_right_scale - tok::space_2;
            Ui::PushTextTone(ImGui::GetStyleColorVec4(ImGuiCol_Text));
            ImGui::RenderTextEllipsis(dl, ImVec2(at.x + tok::space_3, at.y + (rowH - ImGui::GetFontSize()) * 0.5f), ImVec2(right, at.y + rowH), right,
                                      sCodeView.title.c_str(), nullptr, nullptr);
            ImGui::PopStyleColor();
         }
         ImGui::SetCursorScreenPos(ImVec2(at.x + width - tok::space_1 - tok::chat_code_pane_ratio * tok::chat_code_pane_x - tok::space_0_5, at.y + (rowH - tok::chat_code_pane_gap) * 0.5f));
         const double now = ImGui::GetTime();
         if (GlyphToggle::Draw("##codecopy", IconsInfinite::Copy, IconsInfinite::Copy, false))
         {
            ImGui::SetClipboardText(sCodeView.code.c_str());
            sCodeView.copiedAt = now;
         }
         if (ImGui::IsItemHovered())
            Tip::Show("%s", now - sCodeView.copiedAt < tok::motion_s_copied ? T("Copied") : T("Copy"));
         FormParts::Inline(0.0f, tok::chat_code_pane_inline_layout);
         if (GlyphToggle::Draw("##codeclose", IconsInfinite::Close, IconsInfinite::Close, false))
            sCodeView.open = false;
         if (ImGui::IsItemHovered())
            Tip::Show("%s", T("Close"));
         Surface::Rule(dl, ImVec2(at.x, at.y + rowH - tok::px_align), ImVec2(at.x + width, at.y + rowH - tok::px_align));

         ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + rowH));
         Ui::PushWindowPad(ImVec2(tok::space_2, tok::space_2));
         ImGui::BeginChild("##codebody", ImVec2(width, std::max(1.0f, height - rowH)), ImGuiChildFlags_AlwaysUseWindowPadding,
                           ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_HorizontalScrollbar);
         ImGui::PopStyleVar();
         // The steps rows' face: Geist Mono at caption size.
         ImFont* mono = TerminalMonoFont();
         ImGui::PushFont(mono, UiType::Px(UiType::Size::Caption));
         const int count = (int)sCodeView.lines.size();
         char widest[16];
         std::snprintf(widest, sizeof widest, "%d", std::max(10, count));
         const float gutter = ImGui::CalcTextSize(widest).x + tok::space_3;
         const float lineH = ImGui::GetTextLineHeight() + tok::space_0_75;
         size_t longest = 0;
         for (const std::string& l : sCodeView.lines)
            longest = std::max(longest, l.size());
         const float textW = ImGui::CalcTextSize("M").x * (float)longest;
         const ImVec2 o = ImGui::GetCursorScreenPos();
         ImDrawList* cl = ImGui::GetWindowDrawList();
         ImGuiListClipper clip;
         clip.Begin(count, lineH);
         while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++)
            {
               const float y = o.y + lineH * (float)i;
               char num[16];
               std::snprintf(num, sizeof num, "%d", i + 1);
               const float nw = ImGui::CalcTextSize(num).x;
               // ui-content-begin: chat transcript: the code the agent wrote
               cl->AddText(ImVec2(o.x + gutter - tok::space_3 - nw, y), Dim(), num);
               const std::string& l = sCodeView.lines[(size_t)i];
               cl->AddText(ImVec2(o.x + gutter, y), ImGui::GetColorU32(ImGuiCol_Text), l.c_str(), l.c_str() + l.size());
               // ui-content-end
               ImGui::SetCursorScreenPos(ImVec2(o.x, y));
               Ui::Claim(ImVec2(gutter + textW, lineH));
            }
         clip.End();
         ImGui::PopFont();
         EndChildSafe();
      }

      // ---------------------------------------------------------------- Agent Flow (components/AgentFlow.h)
      // Who is working in this chat, from the live runs and the thread; the component draws it.
      bool sFlowOpen = false;
      bool sFlowWideActive = false;
      bool FlowWide(float width) { return sFlowOpen && AgentFlow::Wide(width); }

      // One line for a flow card: the first line, inline markdown marks (** and `) dropped.
      std::string FlowLine(const std::string& in)
      {
         std::string out;
         for (size_t i = 0; i < in.size() && in[i] != '\n'; ++i)
         {
            if (in[i] == '`' || (in[i] == '*' && i + 1 < in.size() && in[i + 1] == '*' && ++i))
               continue;
            out.push_back(in[i]);
         }
         return out;
      }

      std::vector<AgentFlow::Agent> CollectFlowAgents(AgentFlow::Summary& sum, std::vector<int>& runOf)
      {
         std::vector<AgentFlow::Agent> agents;
         runOf.clear();
         auto at = [&](const std::string& id) -> AgentFlow::Agent&
         {
            for (AgentFlow::Agent& a : agents)
               if (a.id == id)
                  return a;
            AgentFlow::Agent a;
            a.id = id;
            a.name = AgentName(id);
            agents.push_back(std::move(a));
            runOf.push_back(-1);
            return agents.back();
         };
         sum = AgentFlow::Summary{};
         sum.nodes = (int)gNodes.size();
         // The thread: who spoke, what each did, the latest ask.
         for (const Entry& e : sThread.entries)
         {
            if (e.kind == Entry::Kind::User && !e.text.empty())
               sum.intent = FlowLine(e.text);
            if (e.kind == Entry::Kind::Change)
            {
               const int n = (int)std::max(e.changes.size(), e.lines.size());
               sum.changes += n;
               if (!e.agent.empty())
                  at(e.agent).edits += n;
            }
            if (e.agent.empty())
               continue;
            AgentFlow::Agent& a = at(e.agent);
            if (e.kind == Entry::Kind::Steps)
            {
               a.steps += (int)e.lines.size();
               if (!e.lines.empty())
                  a.line = FlowLine(e.lines.back());
            }
            else if (e.kind == Entry::Kind::Agent && !e.text.empty())
               a.line = FlowLine(e.text);
            else if (e.kind == Entry::Kind::Error)
            {
               a.error = true;
               if (!e.text.empty())
                  a.line = FlowLine(e.text);
            }
         }
         // Field Coder: the local model the chat hands small edits to (`infinite code card`). It gets its own
         // card from the steps that called it, and is working while a live run's latest step is that call.
         auto isCard = [](const std::string& l) { return l.find("code card") != std::string::npos; };
         auto coder = [&]() -> AgentFlow::Agent&
         {
            AgentFlow::Agent& c = at("field-coder");
            c.name = "Field Coder";
            c.delegate = !FieldCoderReady();
            return c;
         };
         for (const Entry& e : sThread.entries)
            if (e.kind == Entry::Kind::Steps)
               for (const std::string& l : e.lines)
                  if (isCard(l))
                  {
                     AgentFlow::Agent& c = coder();
                     c.steps += 1;
                     c.line = FlowLine(l);
                  }
         // The live runs on top: working, for how long, its latest step.
         const double now = ImGui::GetTime();
         for (int i = 0; i < (int)sRuns.size(); ++i)
         {
            const Run& r = sRuns[(size_t)i];
            if (r.run == nullptr && r.customRun == nullptr)
               continue;
            AgentFlow::Agent& a = at(r.agent);
            a.working = true;
            a.error = false;
            a.canStop = true;
            a.elapsed = r.startAt > 0.0 ? std::max(0.0, now - r.startAt) : 0.0;
            runOf[(size_t)(&a - agents.data())] = i;
            if (r.steps >= 0 && r.steps < (int)sThread.entries.size() && !sThread.entries[(size_t)r.steps].lines.empty())
            {
               a.line = FlowLine(sThread.entries[(size_t)r.steps].lines.back());
               if (isCard(sThread.entries[(size_t)r.steps].lines.back()))
               {
                  const size_t ai = (size_t)(&a - agents.data());
                  AgentFlow::Agent& c = coder(); // may grow `agents`: index, not reference, from here
                  c.working = true;
                  c.error = false;
                  c.elapsed = agents[ai].elapsed;
               }
            }
            else if (!r.prompt.empty())
               a.line = FlowLine(r.prompt);
         }
         // A new chat: the default agent, ready.
         if (agents.empty())
            at(CliSetup::Prefs().agent.empty() ? std::string("claude") : CliSetup::Prefs().agent);
         return agents;
      }

      void StopRun(Run& r)
      {
         if (r.run != nullptr)
            r.run->Stop();
         if (r.customRun != nullptr)
            r.customRun->Stop();
      }

      void FlowMention(const std::string& id)
      {
         const std::string tag = "@" + id + " ";
         if (sInput.rfind(tag, 0) != 0)
            sInput = tag + sInput;
         sCursorToEnd = true;
         sRefocus = true;
      }

      void FlowAct(const AgentFlow::Action& act, const std::vector<AgentFlow::Agent>& agents, const std::vector<int>& runOf)
      {
         if (act.stopAll)
         {
            sQueueHold = true;
            for (Run& r : sRuns)
               StopRun(r);
         }
         if (act.stop >= 0 && runOf[(size_t)act.stop] >= 0 && runOf[(size_t)act.stop] < (int)sRuns.size())
            StopRun(sRuns[(size_t)runOf[(size_t)act.stop]]);
         if (act.mention >= 0)
            FlowMention(agents[(size_t)act.mention].id);
      }

      void FlowAvatar(ImDrawList* dl, ImVec2 c, float r, const std::string& id) { DrawAvatar(dl, c, r, id); }

      void DrawFlowStrip(float width)
      {
         AgentFlow::Summary sum;
         std::vector<int> runOf;
         const std::vector<AgentFlow::Agent> agents = CollectFlowAgents(sum, runOf);
         FlowAct(AgentFlow::Strip(width, agents.data(), (int)agents.size(), Light()), agents, runOf);
      }

      void DrawFlowCanvas(float width, float height)
      {
         AgentFlow::Summary sum;
         std::vector<int> runOf;
         const std::vector<AgentFlow::Agent> agents = CollectFlowAgents(sum, runOf);
         FlowAct(AgentFlow::Canvas(ImVec2(width, height), agents.data(), (int)agents.size(), sum, FlowAvatar, Light()), agents, runOf);
      }

      void DrawHeader(float width)
      {
         const ImVec2 at = ImGui::GetCursorScreenPos();
         const float rowH = tok::chat_step_row_h;
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const char* title = sThread.title.empty() ? T("New chat") : sThread.title.c_str();
         // Past chats on the left before the title; Flow, Fullscreen, Pop out, Terminal and New chat on the right.
         // Every control is the same glyph toggle, the same gap apart, the same inset from its edge.
         const float glyphW = tok::glyph_toggle_w, gap = tok::space_1, glyphY = at.y + (rowH - tok::compact_row) * 0.5f;
         static const char* const kToolIds[] = { "##chatflow", "##chatfill", "##chatpopout", "##chatterminal", "##chatnew" };
         // Beside the Live screen the panel's own window controls mean nothing; out of it, a patch that makes
         // sound can be taken there.
         const bool onLive = app::live::DrawingChat();
         const bool toLive = !onLive && !app::live::SoundSources().empty();
         const float kTools = onLive ? 2.0f : (float)IM_ARRAYSIZE(kToolIds) + (toLive ? 1.0f : 0.0f);
         ImGui::SetCursorScreenPos(ImVec2(at.x + tok::space_1, glyphY));
         if (GlyphToggle::Draw("##chathistory", IconsInfinite::History, IconsInfinite::History, sRail))
         {
            sRail = !sRail;
            if (sRail)
               sHistory = chat::ListThreads(ChatsDir()), sHistoryLoaded = true;
         }
         if (ImGui::IsItemHovered())
            Tip::Show("%s", T("Chats"));
         const float titleX = ImGui::GetItemRectMax().x + tok::space_2;
         const float toolsX = at.x + width - tok::space_1 - kTools * glyphW - (kTools - 1) * gap;

         ImGui::SetCursorScreenPos(ImVec2(toolsX, glyphY));
         // Flow: the live agent strip (docked) or canvas (wide)
         if (GlyphToggle::Draw(kToolIds[0], IconsInfinite::Flow, IconsInfinite::Flow, sFlowOpen))
            sFlowOpen = !sFlowOpen;
         if (ImGui::IsItemHovered())
            Tip::Show("%s", sFlowOpen ? T("Hide agent flow") : T("Show agent flow"));
         FormParts::Inline(0.0f, gap);
         if (toLive)
         {
            if (GlyphToggle::Draw("##chatlive", IconsInfinite::Layers, IconsInfinite::Layers, false))
               app::live::ShowScreen(true), app::live::ShowChat(true);
            if (ImGui::IsItemHovered())
               Tip::Show("%s", T("Mix it on the Live screen"));
            FormParts::Inline(0.0f, gap);
         }
         if (!onLive)
         {
         // Fullscreen: the chat takes the canvas's row; Esc gives it back
         if (GlyphToggle::Draw(kToolIds[1], IconsInfinite::Expand, IconsInfinite::Expand, gTerminalFill))
         {
            gTerminalFill = !gTerminalFill;
            if (gTerminalFill)
               gTerminalFloating = false;
         }
         if (ImGui::IsItemHovered())
            Tip::Show("%s", gTerminalFill ? T("Exit fullscreen (Esc)") : T("Fullscreen"));
         FormParts::Inline(0.0f, gap);
         // Pop out / dock back: a window with an arrow leaving it (or coming home)
         if (GlyphToggle::Draw(kToolIds[2], IconsInfinite::PopOut, IconsInfinite::Dock, gTerminalFloating))
         {
            gTerminalFloating = !gTerminalFloating;
            if (gTerminalFloating)
               gTerminalFill = false;
         }
         if (ImGui::IsItemHovered())
            Tip::Show("%s", gTerminalFloating ? T("Dock") : T("Open in window"));
         FormParts::Inline(0.0f, gap);
         if (GlyphToggle::Draw(kToolIds[3], IconsInfinite::Terminal, IconsInfinite::Terminal, gChatSideTerminal))
            gChatSideTerminal = !gChatSideTerminal;  // opens beside the chat, like the side terminal in Claude
         if (ImGui::IsItemHovered())
            Tip::Show("%s", T("Terminal"));
         FormParts::Inline(0.0f, gap);
         }
         // New chat waits while a run is going: it shows dimmed then, never as a button that does nothing.
         if (GlyphToggle::Draw(kToolIds[4], IconsInfinite::Plus, IconsInfinite::Plus, false, glyphW, false, !Busy()))
            NewChat();
         if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            Tip::Show("%s", !Busy() ? T("New chat") : T("New chat (after this reply)"));
         const float right = toolsX - tok::space_2;
         {
            Weight s(UiType::Weight::Medium);
            Ui::PushTextTone(ImGui::GetStyleColorVec4(ImGuiCol_Text));
            ImGui::RenderTextEllipsis(dl, ImVec2(titleX, at.y + (rowH - ImGui::GetFontSize()) * 0.5f), ImVec2(right, at.y + rowH), right,
                                      title, nullptr, nullptr);
            ImGui::PopStyleColor();
         }

         ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + rowH));
         Surface::Rule(dl, ImVec2(at.x, at.y + rowH - tok::px_align), ImVec2(at.x + width, at.y + rowH - tok::px_align));
      }
   }

   void DrawChatBody();
   void DrawChatWithCode();

   static bool sShotOpenCode = false;
   void ChatShotOpenCode() { sShotOpenCode = true; }
   void ChatReferenceNode(int index)
   {
      sPendingRef = index;
      gTerminalOpen = true;
      gTerminalFace = 0;
      gChatSideTerminal = false;
   }

   namespace
   {
      // Review shots (tools/chat-shots, INFINITE_CHATSHOT_ONBOARD): hold the first-run card in one state.
      // A `sleep` stands in for a running setup or sign-in so the card draws exactly what a user sees then.
      std::shared_ptr<chat::AgentRun> Idle()
      {
         chat::AgentRun::Options o;
         o.raw = true;
         o.argv = { "/bin/sleep", "600" };
         return chat::AgentRun::Start(o);
      }

      void HoldOnboardShot()
      {
         static const char* env = std::getenv("INFINITE_CHATSHOT_ONBOARD");
         if (env == nullptr)
            return;
         const std::string m = env;
         Onboard& o = sOnboard;
         if (m == "check")
         {
            if (o.probe == nullptr)
               o.probe = Idle(), o.probeAt = 1e9;
            o.checked = false;
         }
         else
         {
            if (o.probe != nullptr)
               o.probe->Stop(), o.probe = nullptr;
            o.checked = true;
            o.facts = chat::MachineFacts();
            o.facts.netChecked = true;
            o.facts.online = m != "blocked";
            o.facts.freeBytes = m == "blocked" ? 200LL * 1024 * 1024 : 50LL * 1024 * 1024 * 1024;
            o.facts.browser = m != "nobrowser";
         }
         const bool ready = m == "folder" || m == "ideas";
         CliSetup::Config& prefs = CliSetup::Prefs();
         prefs.introduced = m != "folder";
         prefs.tried = false;
         for (auto& [id, s] : sAgents)
         {
            if (s.verify != nullptr)
               s.verify->Stop(), s.verify = nullptr;
            s.verifyAt = 1e9;
            const bool chosen = id == "claude";
            s.ready.installed = s.ready.connected = ready || (chosen && (m == "code"));
            s.ready.signedIn = ready && chosen;
            s.auth = s.ready.signedIn ? chat::Auth::In : chat::Auth::Out;
            if (!chosen)
               continue;
            if (m == "progress" && s.setup == nullptr)
               s.setup = Idle();
            if (m == "code" && s.login == nullptr)
               s.login = Idle(), s.loginAt = 1e9;
            if (m == "code")
               s.needsCode = true, s.loginUrl = "https://claude.ai/oauth/authorize?code=true";
            s.failed = m == "failed";
            s.signUp = m == "progress";
         }
         o.chosen = m == "progress" || m == "code" || m == "failed" ? "claude" : "";
      }
   }

   void DrawChatPanel()
   {
      // Behind the Live screen only its own copy is drawn: one chat never draws twice in a frame.
      if (app::live::ScreenShown() && !app::live::DrawingChat())
         return;
      if (ImGui::GetCurrentWindow()->SkipItems)
         return;
      if (!sLoaded)
      {
         // The last chat comes back as it was left.
         sLoaded = true;
         const std::vector<chat::ThreadInfo> all = chat::ListThreads(ChatsDir());
         if (!all.empty())
            OpenThread(all[0].path);
         else
            NewChat();
         // Review shots (tools/chat-shots): queued messages ("a|b") and a half-typed line, as a user leaves them.
         if (const char* q = std::getenv("INFINITE_CHATSHOT_QUEUE"))
         {
            std::string rest = q;
            for (size_t at; !rest.empty(); rest = at == std::string::npos ? std::string() : rest.substr(at + 1))
               if ((at = rest.find('|')) != 0)
                  sQueue.push_back({ rest.substr(0, at), {} });
         }
         if (const char* in = std::getenv("INFINITE_CHATSHOT_INPUT"))
            sInput = in;
         if (const char* re = std::getenv("INFINITE_CHATSHOT_REPLY"))
            sReplyTo = re;
         if (const char* view = std::getenv("INFINITE_CHATSHOT_VIEW"))
            sViewing = view;
         if (const char* band = std::getenv("INFINITE_CHATSHOT_BAND"); band != nullptr && band[0] == '1')
            sFlowOpen = true;
      }
      // Opening the panel checks the agents again (a sign-in may have happened outside).
      const int frame = ImGui::GetFrameCount();
      CheckAgents(frame - sLastFrame > 1);
      sLastFrame = frame;
      PollSetups();
      HoldOnboardShot();
      PollRuns();
      RefreshCatalog(false);
      if (sShotOpenCode)
      {
         sShotOpenCode = false;
         for (const chat::Entry& e : sThread.entries)
            for (const chat::ChangeLine& l : e.changes)
               if (!l.code.empty() && !sCodeView.open)
                  OpenCode(CodeTitle(l), l.code);
      }
      if (sRail && Ui::AvailW() > tok::chat_panel_limit)
      {
         const ImVec2 all = Ui::Avail();
         const float railW = tok::chat_rail_w;
         const ImVec2 origin = ImGui::GetCursorScreenPos();
         Surface::Pane(ImGui::GetWindowDrawList(), origin, ImVec2(origin.x + all.x, origin.y + all.y), tok::radius_control);
         ImGui::BeginChild("##chatrail", ImVec2(railW, all.y), false, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
         DrawRail(railW, all.y);
         EndChildSafe();
         FormParts::Inline(0.0f, 0.0f);
         ImGui::BeginChild("##chatmain", ImVec2(0.0f, all.y), false, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
         DrawChatWithCode();
         EndChildSafe();
         return;
      }
      DrawChatWithCode();
   }

   // Two panes side by side, one call per split: the left pane is leftW wide, the right fills the rest.
   template <class L, class R>
   void TwoPanes(const char* leftId, const char* rightId, ImVec2 avail, float leftW, float gap, L&& left, R&& right)
   {
      const ImGuiWindowFlags flags = ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
      const char* ids[2] = {leftId, rightId};
      const float w[2] = {leftW, std::max(1.0f, avail.x - leftW - gap)};
      for (int i = 0; i < 2; ++i)
      {
         if (i == 1)
            FormParts::Inline(0.0f, gap);
         ImGui::BeginChild(ids[i], ImVec2(w[i], avail.y), false, flags);
         if (i == 0)
            left(w[i], avail.y);
         else
            right(w[i], avail.y);
         EndChildSafe();
      }
   }

   // The agent flow sits left of the chat when wide (Fullscreen / wide window); the code pane sits right.
   void DrawChatWithCode()
   {
      const ImVec2 avail = Ui::Avail();
      sFlowWideActive = FlowWide(avail.x) && !sCodeView.open;
      if (sFlowWideActive)
      {
         const float chatW = std::floor(std::clamp(avail.x * tok::agent_flow_pane_chat_frac, tok::agent_flow_pane_chat_min,
                                                   tok::agent_flow_pane_chat_max));
         TwoPanes("##bandflow", "##bandmain", avail, avail.x - chatW, 0.0f,
                  [](float w, float h) { DrawFlowCanvas(w, h); }, [](float, float) { DrawChatBody(); });
         return;
      }
      if (!sCodeView.open)
      {
         DrawChatBody();
         return;
      }
      if (avail.x < tok::chat_with_code_limit)
      {
         DrawCodePane(avail.x, avail.y);
         return;
      }
      const float gap = tok::space_1;
      const float codeW = std::floor(std::clamp(avail.x * tok::chat_code_frac, tok::chat_code_min_w, tok::chat_code_max_w));
      TwoPanes("##chatleft", "##coderight", avail, avail.x - codeW - gap, gap,
               [](float, float) { DrawChatBody(); }, [](float w, float h) { DrawCodePane(w, h); });
   }

   void DrawChatBody()
   {
      const ImVec2 mn = ImGui::GetCursorScreenPos();
      const ImVec2 avail = Ui::Avail();
      Surface::Pane(ImGui::GetWindowDrawList(), mn, ImVec2(mn.x + avail.x, mn.y + avail.y), tok::radius_control);
      const float width = avail.x;
      DrawHeader(width);
      // Docked (narrow): the live agent strip sits under the header. Wide or fullscreen: the canvas sits on the left.
      if (sFlowOpen && !sFlowWideActive)
         DrawFlowStrip(width);
      Ui::Spacer(Ui::Space::S2);  // air under the header, as in Claude
      const float composerW = std::min(width - tok::chat_body_ratio * tok::space_3, tok::chat_composer_w_max);
      // The composer's height is known before it draws: the log takes the rest.
      const float composerH = Geom(composerW).totalH;
      const float queueH = QueueHeight();
      DrawMessages(std::max(tok::chat_min, Ui::AvailH() - composerH - queueH - tok::space_4));
      const ImVec2 c = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(ImVec2(mn.x + (width - composerW) * 0.5f, c.y + tok::space_1));
      if (!sQueue.empty())
      {
         DrawQueue(composerW);
         ImGui::SetCursorScreenPos(ImVec2(mn.x + (width - composerW) * 0.5f, ImGui::GetCursorScreenPos().y));
      }
      DrawComposer(composerW);
      DrawImageViewer();
      // A movie that was not drawn this frame (scrolled away, another chat open) stops playing.
      for (auto& [path, v] : sVideos)
         if (v.handle != nullptr && v.drawnFrame < ImGui::GetFrameCount() - 1)
            StopVideo(v);
   }

   bool ChatBusy() { return Busy(); }

   int ChatSavedCount()
   {
      if (!sHistoryLoaded)
         sHistory = chat::ListThreads(ChatsDir()), sHistoryLoaded = true;
      return (int)sHistory.size();
   }

   // Settings shows and drives the same agents the chat does, so the two never disagree.
   bool ChatAnyAgentReady()
   {
      ChatAgentsTick();
      for (const CliSetup::Agent& a : CliSetup::Agents())
         if (ViewOf(a.id).ready)
            return true;
      return false;
   }

   void ChatAgentsTick()
   {
      const int frame = ImGui::GetFrameCount();
      CheckAgents(frame - sLastFrame > 1);
      sLastFrame = frame;
      PollSetups();
   }

   bool ChatAgentCodeEntry(const std::string& id, float width)
{
   const auto it = sAgents.find(id);
   if (it == sAgents.end() || it->second.login == nullptr || !it->second.needsCode)
      return false;
   DrawCodeEntry(it->second, width);
   return true;
}

ChatAgentInfo ChatAgentStatus(const std::string& id)
   {
      const AgentView v = ViewOf(id);
      ChatAgentInfo info;
      info.status = v.status;
      info.action = ActLabel(v.act);
      info.ready = v.ready;
      info.busy = v.busy;
      const auto it = sAgents.find(id);
      const CliSetup::Agent* a = CliSetup::FindAgent(id);
      if (a != nullptr && !v.ready && !v.busy)
      {
         if (v.act == Act::SetUp)
            info.hint = chat::SetUpNote(*a, CliSetup::CurrentOs() == CliSetup::Os::kWindows, it != sAgents.end() && it->second.ready.installed);
         else if (v.act == Act::SignIn || v.act == Act::SignInAgain)
            info.hint = chat::SignInNote(*a, CliSetup::CurrentOs() == CliSetup::Os::kWindows);
      }
      if (it != sAgents.end() && it->second.failed && it->second.setup == nullptr && a != nullptr)
      {
         using namespace CliSetup;
         const Status st = ParseStatus(ReadAll(PathsFor(AppPaths::AppSupportDir(), CurrentOs()).status), (long long)std::time(nullptr));
         std::string reason, step;
         for (const StepStatus& x : st.steps)
            if (x.state == StepState::kFailed)
            {
               reason = x.reason, step = x.id;
               break;
            }
         info.problem = Say(chat::SetupProblem(reason, step, a->name).text, a->name);
      }
      return info;
   }

   std::vector<std::pair<std::string, std::string>> ChatAgentModels(const std::string& id)
   {
      std::vector<std::pair<std::string, std::string>> out;
      for (const chat::Model& m : ModelsOf(id))
         if (!m.id.empty())
            out.push_back({ m.id, m.label });
      return out;
   }

   std::string ChatAgentModelFace(const std::string& id) { return ModelFace(id); }

   void ChatAgentAct(const std::string& id, bool repair)
   {
      const CliSetup::Agent* a = CliSetup::FindAgent(id);
      if (a == nullptr)
         return;
      if (repair)
         SetUpInBackground(*a);
      else
         Do(id, ViewOf(id).act);
   }

   void ChatClearHistory()
   {
      if (ChatBusy())
         return;
      for (const chat::ThreadInfo& t : chat::ListThreads(ChatsDir()))
         chat::DeleteThread(ChatsDir(), t.id);
      sHistory.clear();
      sHistoryLoaded = true;
      NewChat();
   }

   void ChatDrawAvatar(ImDrawList* dl, ImVec2 centre, float radius, const std::string& agent) { DrawAvatar(dl, centre, radius, agent); }

   void ChatShutdown()
   {
      for (Run& r : sRuns)
      {
         if (r.run != nullptr)
            r.run->Stop();
         if (r.customRun != nullptr)
            r.customRun->Stop();
      }
      sRuns.clear();
      CheckCleanUp();
      for (auto& [id, s] : sAgents)
         if (s.setup != nullptr)
            s.setup->Stop();
      for (auto& [path, v] : sVideos)
         StopVideo(v);
      SaveNow();
   }
}
