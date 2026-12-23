// Terminal panel (docs/plans/terminal/README.md, Block A): docked bottom or top like the Piano Roll. The shell runs
// on its own threads (core/term/TermSession.h); this file only draws the latest snapshot and queues input, so the
// frame never waits on a shell. Open state, dock and height are app preferences; patches never touch the terminal.
#include "app/ui/design/components/FloatingWindow.h"
#include "app/ui/design/UiInteract.h"
#include "app/ui/design/Keymap.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/components/Tip.h"
#include "app/AppShared.h"
#include "app/panels/TerminalDraw.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/components/DialogParts.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/ui/design/components/FormParts.h"
#include "app/ui/design/components/GlyphToggle.h"
#include "app/ui/design/components/MenuParts.h"
#include "app/ui/design/components/PanelFrame.h"
#include "app/ui/design/components/Surface.h"
#include "app/ui/design/UiScope.h"
#include "core/CliSetup.h"
#include "core/RemoteControl.h"
#include "core/term/TermSession.h"
#include "imgui_internal.h"
#include "platform/AppPaths.h"
#include "platform/Platform.h"
#include "platform/common/ProcessTree.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

extern "C" {
#include <vterm.h>
}

namespace app
{

namespace
{
   constexpr float kMinHeight = tok::terminal_min_height;
   constexpr float kMinWidth = tok::terminal_min_width;
   constexpr float kTabRowH = tok::row_h;
   constexpr float kLineHeight = tok::terminal_line_height;
   constexpr int kWheelLines = tok::terminal_wheel_lines;

   struct Tab
   {
      int id = 0;
      std::string name;  // fixed title for a tab opened by the app (TerminalRunInNewTab)
      std::shared_ptr<term::TermSession> session;
      int cols = 0, rows = 0;
      uint32_t seenBells = 0;
      bool attention = false;  // bell or notice while in the background
      // Selection, in absolute lines so it stays on its text while output scrolls.
      bool hasSelection = false;
      int64_t selLineA = 0, selLineB = 0;
      int selColA = 0, selColB = 0;
      int lastMouseRow = -1, lastMouseCol = -1;
      bool mouseHeld = false;
   };

   std::vector<std::unique_ptr<Tab>> sTabs;
   int sNextTabId = 1;
   int sActive = 0;
   bool sSelecting = false;
   bool sSearchOpen = false;
   bool sSearchFocus = false;
   bool sSearchActive = false;  // the find field has the keys, not the shell
   char sSearchText[256] = {};
   int sSearchIndex = -1;
   uint64_t sSearchSeen = 0;
   double sLastInputTime = 0.0;
   ImFont* sFont = nullptr;
   ImFont* sFontBold = nullptr;
   bool sShowQuitWarning = false;
   std::function<void()> sQuitAction;
   double sDrawSeconds = 0.0, sDrawFrames = 0.0, sDrawWorst = 0.0;  // self-test only

   ImU32 Ansi(int index)
   {
      static const tok::Pair8* const kColors[] = {
         &tok::terminal_ansi0, &tok::terminal_ansi1, &tok::terminal_ansi2, &tok::terminal_ansi3,
         &tok::terminal_ansi4, &tok::terminal_ansi5, &tok::terminal_ansi6, &tok::terminal_ansi7,
         &tok::terminal_ansi8, &tok::terminal_ansi9, &tok::terminal_ansi10, &tok::terminal_ansi11,
         &tok::terminal_ansi12, &tok::terminal_ansi13, &tok::terminal_ansi14, &tok::terminal_ansi15,
      };
      return tok::U32(*kColors[index], CategoryColors::IsThemeLight());
   }

   // Writes the `infinite` shim, once per app run, and returns its folder. One folder per binary,
   // so two builds running side by side each reach their own.
   std::string ShimDir()
   {
      static const std::string dir = []
      {
         const std::string exe = Platform::ExecutablePath();
         if (exe.empty())
            return std::string();
         char name[32];
         snprintf(name, sizeof(name), "%016llx", (unsigned long long)std::hash<std::string>{}(exe));   // ui-audit-ok: log (folder name, not on screen)
         const std::string out = AppPaths::AppSupportDir() + "/term-bin/" + name;
         std::error_code ec;
         std::filesystem::create_directories(AppPaths::FsPath(out), ec);
#if defined(_WIN32)
         std::string front = exe;
         const size_t dot = front.find_last_of('.');
         if (dot != std::string::npos)
            front = front.substr(0, dot) + ".com";
         std::ofstream(AppPaths::FsPath(out + "/infinite.cmd"), std::ios::binary) << "@\"" << front << "\" --cli %*\r\n";
#else
         const std::string shim = out + "/infinite";
         std::ofstream(AppPaths::FsPath(shim), std::ios::binary) << "#!/bin/sh\nexec \"" << exe << "\" --cli \"$@\"\n";
         std::filesystem::permissions(AppPaths::FsPath(shim), std::filesystem::perms::owner_all, ec);
#endif
         return out;
      }();
      return dir;
   }

   // What the `infinite` command needs: itself first on the PATH, and this app's server.
   void AddCommandEnv(term::PtySpawn& spawn)
   {
      if (const std::string dir = ShimDir(); !dir.empty())
      {
#if defined(_WIN32)
         const char separator = ';';
#else
         const char separator = ':';
#endif
         const char* path = getenv("PATH");
         spawn.env.push_back({ "PATH", path != nullptr && path[0] != '\0' ? dir + separator + path : dir });
      }
      if (RemoteControl::Port() > 0)
      {
         spawn.env.push_back({ "INFINITE_CONTROL_PORT", std::to_string(RemoteControl::Port()) });
         spawn.env.push_back({ "INFINITE_CONTROL_TOKEN", RemoteControl::Token() });
         spawn.env.push_back({ "INFINITE_SESSION", std::to_string(ProcessTree::Self()) });
      }
   }

   std::unique_ptr<Tab> NewTab(int cols, int rows)
   {
      term::TermSession::Options o;
      o.spawn.cols = std::max(2, cols);
      o.spawn.rows = std::max(2, rows);
      if (!gPatchPath.empty())
      {
         const size_t slash = gPatchPath.find_last_of("/\\");
         if (slash != std::string::npos)
            o.spawn.cwd = gPatchPath.substr(0, slash);
      }
      o.spawn.env = {
         { "TERM", "xterm-256color" },
         { "COLORTERM", "truecolor" },
         { "TERM_PROGRAM", "Infinite" },
         // Infinite is not on Claude Code's list of terminals with synchronized output.
         { "CLAUDE_CODE_FORCE_SYNC_OUTPUT", "1" },
      };
      if (const char* lang = getenv("LANG"); lang == nullptr || lang[0] == '\0')
         o.spawn.env.push_back({ "LANG", "en_US.UTF-8" });
      o.spawn.env.push_back({ "COLORFGBG", CategoryColors::IsThemeLight() ? "0;15" : "15;0" });
      AddCommandEnv(o.spawn);
      for (int i = 0; i < 16; ++i)
         o.palette[i] = Ansi(i);
      o.foreground = tok::U32(tok::terminal_fg, CategoryColors::IsThemeLight());
      o.background = tok::U32(tok::terminal_bg, CategoryColors::IsThemeLight());
      auto tab = std::make_unique<Tab>();
      tab->id = sNextTabId++;
      o.spawn.env.push_back({ "INFINITE_TERM_TAB", std::to_string(tab->id) });
      tab->cols = o.spawn.cols;
      tab->rows = o.spawn.rows;
      tab->session = term::TermSession::Start(o);
      return tab;
   }

   // "Start the agent when the Terminal opens" (Settings > Agents & Terminal, off by default):
   // types the start line into the panel's first tab, only when the agent is installed.
   void StartAgentOnOpen(Tab& tab)
   {
      const CliSetup::Config& prefs = CliSetup::Prefs();
      const CliSetup::Agent* agent = CliSetup::FindAgent(prefs.agent);
      if (!prefs.autoStart || agent == nullptr || !CliSetup::AgentInstalledHere(*agent))
         return;
      tab.session->SendBytes(CliSetup::StartAgentLine(CliSetup::CurrentOs(), CliSetup::RealExecutable(), *agent) + "\n");
   }

   void CloseTab(int index)
   {
      sTabs[(size_t)index]->session->Stop();
      sTabs.erase(sTabs.begin() + index);
      sActive = std::clamp(sActive, 0, std::max(0, (int)sTabs.size() - 1));
      if (sTabs.empty())
      {
         // Beside the chat, closing the last shell only closes the shell, not the chat's dock panel.
         if (gChatSideTerminal)
            gChatSideTerminal = false;
         else
         {
            gTerminalOpen = false;
            gTerminalFocus = false;
         }
      }
   }

   std::string TabTitle(const term::Snapshot* snap)
   {
      if (snap == nullptr)
         return "shell";
      if (!snap->title.empty())
         return snap->title;
      if (!snap->cwd.empty())
      {
         const std::string base = AppPaths::FsPath(snap->cwd).filename().u8string();
         return base.empty() ? snap->cwd : base;
      }
      return "shell";
   }

   std::string ShellQuote(const std::string& path)
   {
#if defined(_WIN32)
      return "\"" + path + "\"";
#else
      std::string out = "'";
      for (char c : path)
      {
         if (c == '\'')
            out += "'\\''";
         else
            out += c;
      }
      return out + "'";
#endif
   }

   bool IsWordChar(uint32_t c)
   {
      return c > 0x7F || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
             (c != 0 && std::strchr("_-./~:+@%", (int)c) != nullptr);
   }

   // The URL under a cell, if any, read from the visible row.
   std::string UrlAt(const term::Snapshot& snap, int row, int col)
   {
      const term::Cell* cells = snap.cells.data() + (size_t)row * (size_t)snap.cols;
      std::string line;
      for (int i = 0; i < snap.cols; ++i)
         line += cells[i].ch >= 0x21 && cells[i].ch < 0x7F ? (char)cells[i].ch : ' ';  // ui-audit-ok: bytes (byte range of printable ASCII in scrollback)
      for (const char* scheme : { "https://", "http://" })
      {
         size_t at = 0;
         while ((at = line.find(scheme, at)) != std::string::npos)
         {
            size_t end = line.find(' ', at);
            if (end == std::string::npos)
               end = line.size();
            if ((size_t)col >= at && (size_t)col < end)
            {
               std::string url = line.substr(at, end - at);
               while (!url.empty() && std::strchr(".,;:)]}>'\"", url.back()) != nullptr)
                  url.pop_back();
               return url;
            }
            at = end;
         }
      }
      return {};
   }

   ImU32 CellFg(const term::Cell& c)
   {
      return (c.flags & term::kCellDefaultFg) ? tok::U32(tok::terminal_fg, CategoryColors::IsThemeLight()) : (ImU32)c.fg;
   }
   ImU32 CellBg(const term::Cell& c)
   {
      return (c.flags & term::kCellDefaultBg) ? tok::U32(tok::terminal_bg, CategoryColors::IsThemeLight()) : (ImU32)c.bg;
   }

   // ui-content-begin: terminal: the character grid and caret are the text itself
   void DrawCells(ImDrawList* dl, const term::Snapshot& snap, ImVec2 origin, float cw, float ch, float px,
                  const Tab& tab)
   {
      const ImU32 defaultBg = tok::U32(tok::terminal_bg, CategoryColors::IsThemeLight());
      // Selection and search are drawn with the backgrounds, under the text.
      const auto selected = [&](int64_t line, int col)
      {
         if (!tab.hasSelection)
            return false;
         int64_t la = tab.selLineA, lb = tab.selLineB;
         int ca = tab.selColA, cb = tab.selColB;
         if (lb < la || (lb == la && cb < ca))
         {
            std::swap(la, lb);
            std::swap(ca, cb);
         }
         if (line < la || line > lb)
            return false;
         if (line == la && col < ca)
            return false;
         return !(line == lb && col >= cb);
      };
      std::vector<char> matched;
      if (sSearchOpen && !snap.searchHits.empty())
      {
         matched.assign(snap.cells.size(), 0);
         for (const term::SearchHit& hit : snap.searchHits)
         {
            const int64_t row = hit.line - snap.topLine;
            if (row < 0 || row >= snap.rows)
               continue;
            for (int k = 0; k < hit.length && hit.col + k < snap.cols; ++k)
               matched[(size_t)row * (size_t)snap.cols + (size_t)(hit.col + k)] = 1;
         }
      }

      for (int row = 0; row < snap.rows; ++row)
      {
         const term::Cell* cells = snap.cells.data() + (size_t)row * (size_t)snap.cols;
         const float y = origin.y + (float)row * ch;
         const int64_t line = snap.topLine + row;
         int runStart = 0;
         ImU32 runColor = defaultBg;
         for (int col = 0; col <= snap.cols; ++col)
         {
            ImU32 bg = defaultBg;
            if (col < snap.cols)
            {
               const term::Cell& c = cells[col];
               bg = (c.flags & term::kCellReverse) ? CellFg(c) : CellBg(c);
               if (selected(line, col))
                  bg = tok::U32(tok::terminal_selection, CategoryColors::IsThemeLight());
               else if (!matched.empty() && matched[(size_t)row * (size_t)snap.cols + (size_t)col])
                  bg = tok::U32(tok::terminal_match, CategoryColors::IsThemeLight());
            }
            if (col == snap.cols || bg != runColor)
            {
               if (runColor != defaultBg && col > runStart)
                  dl->AddRectFilled(ImVec2(origin.x + (float)runStart * cw, y), ImVec2(origin.x + (float)col * cw, y + ch), runColor);
               runStart = col;
               runColor = bg;
            }
         }
      }

      const float textOffset = std::floor((ch - px) * 0.5f);
      std::string run;
      for (int row = 0; row < snap.rows; ++row)
      {
         const term::Cell* cells = snap.cells.data() + (size_t)row * (size_t)snap.cols;
         const float y = origin.y + (float)row * ch;
         int col = 0;
         while (col < snap.cols)
         {
            const term::Cell& c = cells[col];
            if (c.ch <= 0x20)
            {
               ++col;
               continue;
            }
            const ImU32 fg = (c.flags & term::kCellReverse) ? CellBg(c) : CellFg(c);
            const float x = origin.x + (float)col * cw;
            if (TerminalDraw::IsShape(c.ch))
            {
               TerminalDraw::Shape(dl, c.ch, x, y, cw, ch, fg);
               ++col;
               continue;
            }
            ImFont* font = (c.flags & term::kCellBold) ? sFontBold : sFont;
            run.clear();
            int end = col;
            if (c.ch < 0x7F)
            {
               // ASCII of one style draws as one string: far fewer draw calls for a screen of text.
               for (; end < snap.cols; ++end)
               {
                  const term::Cell& n = cells[end];
                  if (n.ch <= 0x20 || n.ch >= 0x7F || n.flags != c.flags || n.fg != c.fg || n.bg != c.bg)
                     break;
                  run += (char)n.ch;
               }
            }
            else
            {
               ImWchar wide[2] = { (ImWchar)c.ch, 0 };
               char utf8[8];
               ImTextStrToUtf8(utf8, sizeof utf8, wide, wide + 1);
               run = utf8;
               end = col + std::max<int>(1, c.width);
            }
            dl->AddText(font, px, ImVec2(x, y + textOffset), fg, run.c_str(), run.c_str() + run.size());
            const float x1 = origin.x + (float)end * cw;
            if (c.flags & term::kCellUnderline)
               dl->AddRectFilled(ImVec2(x, y + ch - tok::space_0_5), ImVec2(x1, y + ch - 1.0f), fg);
            if (c.flags & term::kCellStrike)
               dl->AddRectFilled(ImVec2(x, y + std::floor(ch * 0.5f)), ImVec2(x1, y + std::floor(ch * 0.5f) + 1.0f), fg);
            col = end;
         }
      }
   }
   // ui-content-end

   // ui-content-begin: terminal: the character grid and caret are the text itself
   void DrawCursor(ImDrawList* dl, const term::Snapshot& snap, ImVec2 origin, float cw, float ch, bool focused)
   {
      if (!snap.cursorVisible || snap.cursorRow < 0 || snap.scrollOffset > 0)
         return;
      const double now = ImGui::GetTime();
      // Solid while typing; blink only once input stops.
      const bool blinkOff = focused && snap.cursorBlink && now - sLastInputTime > tok::motion_s_caret_idle && std::fmod(now, tok::motion_s_caret_period) > tok::motion_s_caret_on;
      if (blinkOff)
         return;
      const float x = origin.x + (float)snap.cursorCol * cw, y = origin.y + (float)snap.cursorRow * ch;
      const ImU32 color = tok::U32(tok::terminal_cursor, CategoryColors::IsThemeLight());
      if (!focused)
         dl->AddRect(ImVec2(x, y), ImVec2(x + cw, y + ch), color);
      else if (snap.cursorShape == term::CursorShape::Bar)
         dl->AddRectFilled(ImVec2(x, y), ImVec2(x + tok::space_0_5, y + ch), color);
      else if (snap.cursorShape == term::CursorShape::Underline)
         dl->AddRectFilled(ImVec2(x, y + ch - tok::space_0_5), ImVec2(x + cw, y + ch), color);
      else
      {
         dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cw, y + ch), color);
         const term::Cell& c = snap.cells[(size_t)snap.cursorRow * (size_t)snap.cols + (size_t)snap.cursorCol];
         if (c.ch > 0x20 && !TerminalDraw::IsShape(c.ch) && c.ch < 0x10000)
         {
            ImWchar wide[2] = { (ImWchar)c.ch, 0 };
            char utf8[8];
            ImTextStrToUtf8(utf8, sizeof utf8, wide, wide + 1);
            const float px = ImGui::GetFontSize();
            dl->AddText((c.flags & term::kCellBold) ? sFontBold : sFont, px, ImVec2(x, y + std::floor((ch - px) * 0.5f)),
                        tok::U32(tok::terminal_bg, CategoryColors::IsThemeLight()), utf8);
         }
      }
   }
   // ui-content-end

   int Modifiers(const ImGuiIO& io, bool physicalCtrl)
   {
      return (io.KeyShift ? VTERM_MOD_SHIFT : 0) | (io.KeyAlt ? VTERM_MOD_ALT : 0) | (physicalCtrl ? VTERM_MOD_CTRL : 0);
   }

   void HandleKeyboard(Tab& tab, const term::Snapshot* snap)
   {
      ImGuiIO& io = ImGui::GetIO();
#if defined(__APPLE__)
      const bool physicalCtrl = io.KeySuper;  // ImGui swaps Cmd and Ctrl on macOS
      const bool appMod = io.KeyCtrl && !io.KeyShift;
#else
      const bool physicalCtrl = io.KeyCtrl;
      const bool appMod = io.KeyCtrl && io.KeyShift;
#endif
      const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, false); };
      const auto repeated = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, true); };

      if (appMod)
      {
         if (pressed(ImGuiKey_C) && tab.hasSelection)
            tab.session->RequestCopy(tab.selLineA, tab.selColA, tab.selLineB, tab.selColB);
         if (pressed(ImGuiKey_V))
         {
            if (const char* text = ImGui::GetClipboardText(); text != nullptr && text[0] != '\0')
               tab.session->SendPaste(text);
         }
         if (pressed(ImGuiKey_F))
         {
            sSearchOpen = true;
            sSearchFocus = true;
         }
         if (pressed(ImGuiKey_T))
         {
            sTabs.push_back(NewTab(tab.cols, tab.rows));
            sActive = (int)sTabs.size() - 1;
         }
         if (pressed(ImGuiKey_W))
         {
            CloseTab(sActive);
            io.InputQueueCharacters.resize(0);
            return;
         }
         if (pressed(ImGuiKey_K))
            tab.session->SendBytes("\x0c");
         io.InputQueueCharacters.resize(0);
         return;
      }
      const int mod = Modifiers(io, physicalCtrl);
      const auto send = [&](int key, uint32_t cp = 0, int withMod = -1)
      {
         tab.session->SendKey(key, cp, withMod < 0 ? mod : withMod);
         sLastInputTime = ImGui::GetTime();
      };

      if (snap != nullptr && snap->exited)
      {
         if (pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter))
         {
            const int cols = tab.cols, rows = tab.rows;
            tab.session->Stop();
            *sTabs[(size_t)sActive] = *NewTab(cols, rows);
         }
         io.InputQueueCharacters.resize(0);
         return;
      }

      static const struct { ImGuiKey key; int vterm; } kKeys[] = {
         { ImGuiKey_Enter, VTERM_KEY_ENTER }, { ImGuiKey_KeypadEnter, VTERM_KEY_ENTER }, { ImGuiKey_Tab, VTERM_KEY_TAB },
         { ImGuiKey_Backspace, VTERM_KEY_BACKSPACE }, { ImGuiKey_Escape, VTERM_KEY_ESCAPE },
         { ImGuiKey_UpArrow, VTERM_KEY_UP }, { ImGuiKey_DownArrow, VTERM_KEY_DOWN },
         { ImGuiKey_LeftArrow, VTERM_KEY_LEFT }, { ImGuiKey_RightArrow, VTERM_KEY_RIGHT },
         { ImGuiKey_Insert, VTERM_KEY_INS }, { ImGuiKey_Delete, VTERM_KEY_DEL }, { ImGuiKey_Home, VTERM_KEY_HOME },
         { ImGuiKey_End, VTERM_KEY_END }, { ImGuiKey_PageUp, VTERM_KEY_PAGEUP }, { ImGuiKey_PageDown, VTERM_KEY_PAGEDOWN },
      };
      if (io.KeyShift && pressed(ImGuiKey_PageUp))
      {
         tab.session->ScrollBy(tab.rows - 1);
         return;
      }
      if (io.KeyShift && pressed(ImGuiKey_PageDown))
      {
         tab.session->ScrollBy(-(tab.rows - 1));
         return;
      }
      for (const auto& k : kKeys)
         if (repeated(k.key))
            send(k.vterm);
      for (int i = 0; i < 12; ++i)
         if (repeated((ImGuiKey)(ImGuiKey_F1 + i)))
            send(VTERM_KEY_FUNCTION(i + 1));

      if (physicalCtrl)
      {
         // Control characters never reach the text queue.
         for (int key = ImGuiKey_A; key <= ImGuiKey_Z; ++key)
            if (repeated((ImGuiKey)key))
               send(0, (uint32_t)('a' + (key - ImGuiKey_A)));
         static const struct { ImGuiKey key; char c; } kPunct[] = {
            { ImGuiKey_Space, ' ' }, { ImGuiKey_LeftBracket, '[' }, { ImGuiKey_RightBracket, ']' },
            { ImGuiKey_Backslash, '\\' }, { ImGuiKey_Slash, '/' }, { ImGuiKey_Minus, '-' },
         };
         for (const auto& k : kPunct)
            if (repeated(k.key))
               send(0, (uint32_t)k.c);
         io.InputQueueCharacters.resize(0);
         return;
      }
      // Text, with what the OS keyboard layout made of it.
      for (int i = 0; i < io.InputQueueCharacters.Size; ++i)
      {
         const ImWchar c = io.InputQueueCharacters[i];
         if (c >= 0x20 && c != 0x7F)
         {
#if defined(__APPLE__)
            send(0, (uint32_t)c, 0);  // Option composes characters here
#else
            send(0, (uint32_t)c, io.KeyAlt ? VTERM_MOD_ALT : 0);
#endif
         }
      }
      io.InputQueueCharacters.resize(0);
   }

   void HandleMouse(Tab& tab, const term::Snapshot& snap, ImVec2 origin, ImVec2 size, float cw, float ch)
   {
      ImGuiIO& io = ImGui::GetIO();
      const bool hovered = ImGui::IsItemHovered();
      const bool active = ImGui::IsItemActive();
      const ImVec2 mouse = io.MousePos;
      const int col = std::clamp((int)((mouse.x - origin.x) / cw), 0, snap.cols - 1);
      const int row = std::clamp((int)((mouse.y - origin.y) / ch), 0, snap.rows - 1);
      const int64_t line = snap.topLine + row;
      const int vmod = (io.KeyShift ? VTERM_MOD_SHIFT : 0) | (io.KeyAlt ? VTERM_MOD_ALT : 0);
      if (hovered)
         ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);

      // Shift always selects, even in a program that takes the mouse.
      const bool reported = snap.mouseMode != 0 && !io.KeyShift;

      if (hovered && io.MouseWheel != 0.0f)
      {
         const int ticks = (int)std::ceil(std::fabs(io.MouseWheel));
         const bool up = io.MouseWheel > 0.0f;
         if (reported)
         {
            tab.session->SendMouseMove(row, col, vmod);
            for (int i = 0; i < ticks; ++i)
            {
               tab.session->SendMouseButton(up ? 4 : 5, true, vmod);
               tab.session->SendMouseButton(up ? 4 : 5, false, vmod);
            }
         }
         else if (snap.altScreen)
         {
            for (int i = 0; i < ticks * kWheelLines; ++i)
               tab.session->SendKey(up ? VTERM_KEY_UP : VTERM_KEY_DOWN, 0, 0);
         }
         else
         {
            tab.session->ScrollBy((up ? 1 : -1) * ticks * kWheelLines);
         }
      }

      if (reported)
      {
         if (hovered && (row != tab.lastMouseRow || col != tab.lastMouseCol))
         {
            tab.session->SendMouseMove(row, col, vmod);
            tab.lastMouseRow = row;
            tab.lastMouseCol = col;
         }
         static const int kButtons[] = { 1, 3, 2 };  // ImGui left, right, middle
         for (int b = 0; b < 3; ++b)
         {
            if (hovered && ImGui::IsMouseClicked(b))
               tab.session->SendMouseButton(kButtons[b], true, vmod);
            if (ImGui::IsMouseReleased(b))
               tab.session->SendMouseButton(kButtons[b], false, vmod);
         }
         tab.hasSelection = false;
         return;
      }

      if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
      {
         if (io.KeyCtrl || io.KeySuper)  // Cmd or Ctrl + click opens a link
         {
            const std::string url = UrlAt(snap, row, col);
            if (!url.empty())
            {
               Platform::OpenExternalUrl(url);
               return;
            }
         }
         const int clicks = ImGui::GetMouseClickedCount(ImGuiMouseButton_Left);
         const term::Cell* cells = snap.cells.data() + (size_t)row * (size_t)snap.cols;
         tab.selLineA = tab.selLineB = line;
         tab.selColA = tab.selColB = col;
         tab.hasSelection = clicks > 1;
         if (clicks == 2)
         {
            int a = col, b = col + 1;
            while (a > 0 && IsWordChar(cells[a - 1].ch))
               --a;
            while (b < snap.cols && IsWordChar(cells[b].ch))
               ++b;
            tab.selColA = a;
            tab.selColB = b;
         }
         else if (clicks >= 3)
         {
            tab.selColA = 0;
            tab.selColB = snap.cols;
         }
         sSelecting = clicks == 1;
      }
      if (sSelecting && active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, tok::drag_threshold_fine))
      {
         tab.selLineB = line;
         tab.selColB = col;
         tab.hasSelection = tab.selLineA != tab.selLineB || tab.selColA != tab.selColB;
         if (mouse.y < origin.y)
            tab.session->ScrollBy(1);
         else if (mouse.y > origin.y + size.y)
            tab.session->ScrollBy(-1);
      }
      if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
         sSelecting = false;
      if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
      {
         if (const char* text = ImGui::GetClipboardText(); text != nullptr && text[0] != '\0')
            tab.session->SendPaste(text);
      }
   }

   // Right-click on the panel. A program that takes the mouse keeps the click over its cells; Shift gets the menu.
   // A tab under the mouse this frame: its right-click is the tab's, never the dock menu's.
   bool sTabHovered = false;

   // chat = the Chat face: the menu opens on free space only (not over a message, thread or field)
   // and its Close row names Chat.
   void DrawDockMenu(bool overCells, const term::Snapshot* snap, bool chat = false)
   {
      const bool reported = overCells && snap != nullptr && snap->mouseMode != 0 && !ImGui::GetIO().KeyShift;
      const bool overItem = chat ? ImGui::IsAnyItemHovered() : sTabHovered;
      if (MenuParts::RightPressed() && !reported && !overItem &&
          !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
          ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
         ImGui::OpenPopup("##terminalDockMenu");
      if (MenuParts::TestOpen("##terminalDockMenu"))
         ImGui::OpenPopup("##terminalDockMenu");
      if (!MenuParts::BeginPopup("##terminalDockMenu"))
         return;
      if (MenuParts::SubMenu(L("Dock Position")))
      {
         static const char* kDocks[] = { I18N_KEY("Terminal at Bottom"), I18N_KEY("Terminal at Right"), I18N_KEY("Terminal at Left"), I18N_KEY("Terminal at Top") };
         for (int i = 0; i < 4; ++i)
            if (MenuParts::Item(L(kDocks[i]), nullptr, !gTerminalFloating && !gTerminalFill && gTerminalDock == i))
               gTerminalDock = i, gTerminalFloating = false, gTerminalFill = false;
         if (MenuParts::Item(L("Fullscreen"), nullptr, gTerminalFill))
            gTerminalFill = true, gTerminalFloating = false;
         if (MenuParts::Item(L("Floating Window"), nullptr, gTerminalFloating))
            gTerminalFloating = true, gTerminalFill = false;
         MenuParts::EndMenu();
      }
      MenuParts::Separator();
      if (MenuParts::Item(chat ? L("Close Chat") : L("Close Terminal")))
         gTerminalOpen = false;
      MenuParts::EndPopup();
   }

   void DrawTabRow(const term::Snapshot* active)
   {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 start = ImGui::GetCursorScreenPos();
      const float rowW = Ui::AvailW();
      const ImU32 textColor = ImGui::GetColorU32(ImGuiCol_Text);
      const ImU32 dimColor = ImGui::GetColorU32(ImGuiCol_TextDisabled);
      float x = start.x;
      int closeIndex = -1;
      sTabHovered = false;
      for (int i = 0; i < (int)sTabs.size(); ++i)
      {
         Tab& tab = *sTabs[(size_t)i];
         const std::shared_ptr<const term::Snapshot> snap = tab.session->Latest();
         if (i != sActive && snap && snap->bells != tab.seenBells)
            tab.attention = true;
         if (snap)
            tab.seenBells = snap->bells;
         if (i == sActive)
            tab.attention = false;
         std::string title = tab.name.empty() ? TabTitle(snap.get()) : tab.name;
         if (title.size() > tok::terminal_tab_row_limit)
            title = title.substr(0, 27) + "...";
         const float width = ImGui::CalcTextSize(title.c_str()).x + tok::terminal_width_span;
         ImGui::PushID(i);
         ImGui::SetCursorScreenPos(ImVec2(x, start.y));
         UiInteract::Hit("##tab", ImVec2(width, kTabRowH));
         const bool hovered = ImGui::IsItemHovered();
         sTabHovered = sTabHovered || hovered;
         // The close mark is part of this button: a second button on top of it never gets the hover.
         const ImVec2 closeMin(x + width - tok::terminal_tab_row_gap, start.y + tok::space_0_75), closeMax(closeMin.x + tok::space_4, closeMin.y + tok::space_4);
         const bool overClose = hovered && ImGui::IsMouseHoveringRect(closeMin, closeMax);
         if (ImGui::IsItemClicked(ImGuiMouseButton_Middle) || (overClose && ImGui::IsItemClicked()))
            closeIndex = i;
         else if (ImGui::IsItemClicked())
         {
            sActive = i;
            gTerminalFocus = true;
         }
         if (i == sActive || hovered)
            Surface::Bar(dl, ImVec2(x, start.y), ImVec2(x + width, start.y + kTabRowH), ImGui::GetColorU32(ImGuiCol_FrameBg), tok::radius_control);
         // Status dot: running, attention, or a failed last command.
         const bool busy = snap && snap->busy;
         const bool failed = snap && snap->exited && snap->exitCode != 0;
         const ImU32 dot = failed ? Ansi(1) : tab.attention ? Ansi(3) : busy ? Ansi(2) : dimColor;
         Surface::Dot(dl, ImVec2(x + tok::space_2_5, start.y + (kTabRowH) * 0.5f), tok::terminal_tab_row_r, dot);
         Surface::Text(dl, ImVec2(x + tok::terminal_text_x, start.y + (kTabRowH - ImGui::GetFontSize()) * 0.5f),
                       i == sActive ? textColor : dimColor, title.c_str());
         if (hovered || i == sActive)
         {
            const ImVec2 c(x + width - tok::space_3, start.y + tok::terminal_c_inset);
            const ImU32 mark = overClose ? textColor : dimColor;
            glyph::Draw(dl, c, tok::icon_sm, mark, IconsInfinite::Close);
         }
         ImGui::PopID();
         x += width + tok::space_1;
      }
      ImGui::SetCursorScreenPos(ImVec2(x, start.y));
      UiInteract::Hit("##newtab", ImVec2(kTabRowH, kTabRowH));
      {
         const ImVec2 c(x + kTabRowH * 0.5f, start.y + kTabRowH * 0.5f);
         const ImU32 mark = ImGui::IsItemHovered() ? textColor : dimColor;
         glyph::Draw(dl, c, tok::icon_sm, mark, IconsInfinite::Plus);
         if (ImGui::IsItemClicked() && active != nullptr)
         {
            sTabs.push_back(NewTab(active->cols, active->rows));
            sActive = (int)sTabs.size() - 1;
            gTerminalFocus = true;
         }
      }
      // The chat face, at the row's right end; not while the chat already shows beside the shell.
      if (CliSetup::Prefs().face == "chat" && !gChatSideTerminal)
      {
         ImGui::SetCursorScreenPos(ImVec2(start.x + rowW - tok::terminal_chatface_x, start.y));
         if (GlyphToggle::Draw("##chatface", IconsInfinite::Chat, IconsInfinite::Chat, false))
            gTerminalFace = 0, gChatSideTerminal = false;
         if (ImGui::IsItemHovered())
            Tip::Show("%s", T("Chat"));
      }
      if (closeIndex >= 0)
         CloseTab(closeIndex);
      ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + kTabRowH + tok::row_gap));
   }

   void DrawSearchRow(Tab& tab, const term::Snapshot* snap)
   {
      const float width = Ui::AvailW();
      ImGui::SetNextItemWidth(std::min(tok::terminal_search_row_max, width - tok::terminal_search_row_span));
      if (sSearchFocus)
      {
         UiInteract::FocusHere();
         sSearchFocus = false;
      }
      const bool edited = FieldWell::InputTextWithHint("##termsearch", T("Find in terminal"), sSearchText, sizeof sSearchText);
      const bool focused = ImGui::IsItemActive();
      sSearchActive = focused;
      if (edited)
      {
         tab.session->Search(sSearchText);
         sSearchIndex = -1;
      }
      const int count = snap ? (int)snap->searchHits.size() : 0;
      // A fresh result set lands on the newest match.
      if (snap && snap->searchGeneration != sSearchSeen)
      {
         sSearchSeen = snap->searchGeneration;
         sSearchIndex = count - 1;
         if (count > 0)
            tab.session->ScrollToLine(snap->searchHits[(size_t)sSearchIndex].line);
      }
      FormParts::Inline();
      char label[32];
      if (sSearchText[0] != '\0')
      {
         std::snprintf(label, sizeof label, "%d / %d", count > 0 ? sSearchIndex + 1 : 0, count);
         ImGui::AlignTextToFramePadding();
         ImGui::TextDisabled("%s", label);
      }
      if (focused && count > 0 && Keymap::Enter(true))
      {
         sSearchIndex = (sSearchIndex + (ImGui::GetIO().KeyShift ? 1 : count - 1)) % count;
         tab.session->ScrollToLine(snap->searchHits[(size_t)sSearchIndex].line);
         sSearchFocus = true;
      }
      if (focused && Keymap::Cancel(false))
      {
         sSearchOpen = false;
         sSearchActive = false;
         gTerminalFocus = true;
         tab.session->ScrollToBottom();
      }
   }

   // INFINITE_TERMINALTEST: a real shell in the real panel. Echoes a marker with a resized grid, then exits 0 or 1.
   // INFINITE_TERMINALTEST=flood goes on to run `yes` for a minute and reports the panel's frame cost.
   // INFINITE_TERMINALTEST=keys goes on to press "/" with the shell focused: no canvas shortcut may fire.
   void RunSelfTest(Tab& tab, const term::Snapshot* snap)
   {
      static double sStart = ImGui::GetTime();
      static bool sSent = false;
      static double sFloodStart = 0.0;
      if (sFloodStart > 0.0)
      {
         if (ImGui::GetTime() - sFloodStart < 60.0)
            return;
         const double frames = std::max(1.0, sDrawFrames);
         std::printf("[TerminalTest] flood frames=%.0f panel avg=%.3f ms worst=%.3f ms\n", frames, sDrawSeconds * 1000.0 / frames, sDrawWorst * 1000.0);
         std::fflush(stdout);
         std::_Exit(sDrawSeconds * 1000.0 / frames <= 1.0 ? 0 : 1);
      }
      static int sKeyFrame = 0;
      if (sKeyFrame > 0)
      {
         gTerminalFocus = true;
         ImGuiIO& io = ImGui::GetIO();
         io.AddFocusEvent(true);
         if (++sKeyFrame == 5)
         {
            io.AddKeyEvent(ImGuiKey_Slash, true);
            io.AddInputCharacter('/');
         }
         if (sKeyFrame == 7)
            io.AddKeyEvent(ImGuiKey_Slash, false);
         if (sKeyFrame == 15)
         {
            const bool spawned = std::any_of(gNodes.begin(), gNodes.end(), [](const GraphNode& gn) { return gn.typeName == "Comment"; });
            std::printf("[TerminalTest] slash %s\n", spawned ? "FAIL spawned a comment" : "PASS");
            std::fflush(stdout);
            std::_Exit(spawned ? 1 : 0);
         }
         return;
      }
      if (snap == nullptr)
      {
         if (ImGui::GetTime() - sStart > 10.0)
         {
            std::printf("[TerminalTest] FAIL no shell output in 10 s\n");
            std::fflush(stdout);
            std::_Exit(1);
         }
         return;
      }
      if (!sSent)
      {
         tab.session->SendBytes("printf 'infinite-%s\\n' terminal-ok\n");
         sSent = true;
      }
      const std::string want = "infinite-terminal-ok";
      std::string screen;
      for (const term::Cell& c : snap->cells)
         screen += c.ch >= 0x20 && c.ch < 0x7F ? (char)c.ch : ' ';
      const bool pass = screen.find(want) != std::string::npos;
      if (pass || ImGui::GetTime() - sStart > 10.0)
      {
         std::printf("[TerminalTest] %s cols=%d rows=%d\n", pass ? "PASS" : "FAIL", snap->cols, snap->rows);
         std::fflush(stdout);
         if (pass && std::strcmp(std::getenv("INFINITE_TERMINALTEST"), "keys") == 0)
         {
            sKeyFrame = 1;
            return;
         }
         if (pass && std::strcmp(std::getenv("INFINITE_TERMINALTEST"), "flood") == 0)
         {
            tab.session->SendBytes("yes\n");
            sFloodStart = ImGui::GetTime();
            sDrawSeconds = sDrawFrames = sDrawWorst = 0.0;
            return;
         }
         std::_Exit(pass ? 0 : 1);
      }
   }

   // Default-coloured cells follow the theme at draw time; this is for what programs print from now on.
   void FollowTheme()
   {
      static bool sLight = CategoryColors::IsThemeLight();
      if (sLight == CategoryColors::IsThemeLight())
         return;
      sLight = !sLight;
      uint32_t palette[16];
      for (int i = 0; i < 16; ++i)
         palette[i] = Ansi(i);
      for (const auto& tab : sTabs)
         tab->session->SetColors(palette, tok::U32(tok::terminal_fg, sLight), tok::U32(tok::terminal_bg, sLight));
   }

   void DrawTerminalBody();

   void DrawPanel()
   {
      FollowTheme();
      if (gTerminalFace == 0 && CliSetup::Prefs().face == "chat")
      {
         if (!gChatSideTerminal)
         {
            DrawChatPanel();
            DrawDockMenu(false, nullptr, true);   // right-click: Dock Position and Close, as on every panel
            return;
         }
         // The terminal opens beside the chat, as the side terminal does in Claude: chat left, shell right.
         const ImVec2 avail = Ui::Avail();
         const float gap = tok::space_1;
         const float left = std::floor((avail.x - gap) * tok::terminal_panel_ratio);
         ImGui::BeginChild("##chatside", ImVec2(left, avail.y), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
         DrawChatPanel();
         DrawDockMenu(false, nullptr, true);
         if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
            gTerminalFocus = false;
         EndChildSafe();
         FormParts::Inline(0.0f, gap);
         ImGui::BeginChild("##shellside", ImVec2(0.0f, avail.y), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
         DrawTerminalBody();
         EndChildSafe();
         return;
      }
      DrawTerminalBody();
   }

   void DrawTerminalBody()
   {
      if (sTabs.empty())
      {
         sTabs.push_back(NewTab(80, 24));
         sActive = 0;
         if (!gChatSideTerminal)
            StartAgentOnOpen(*sTabs[0]);
      }
      if (sFont == nullptr)
      {
         ImGui::TextDisabled("%s", T("The terminal font is missing from this install."));
         return;
      }
      Tab* tab = sTabs[(size_t)sActive].get();
      std::shared_ptr<const term::Snapshot> snap = tab->session->Latest();
      for (const auto& t : sTabs)
         t->session->SetVisible(t.get() == tab);

      DrawTabRow(snap.get());
      if (sTabs.empty())
      {
         Ui::Settle(); // the tab row moved the cursor
         return;
      }
      tab = sTabs[(size_t)sActive].get();
      snap = tab->session->Latest();
      if (sSearchOpen)
         DrawSearchRow(*tab, snap.get());

      const float px = std::max(tok::terminal_px_min, gTerminalFontSize);
      const float cw = sFont->GetFontBaked(px)->GetCharAdvance('M');
      const float ch = std::floor(px * kLineHeight + tok::terminal_ch_u_res);
      const ImVec2 avail = Ui::Avail();
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      if (avail.x < cw * 2.0f || avail.y < ch * 2.0f)
      {
         // The tab row moved the cursor; submit an item so ImGui's boundary check stays quiet.
         Ui::Settle();
         return;
      }
      const int cols = std::max(2, (int)(avail.x / cw));
      const int rows = std::max(2, (int)(avail.y / ch));
      if (cols != tab->cols || rows != tab->rows)
      {
         tab->cols = cols;
         tab->rows = rows;
         tab->session->Resize(cols, rows);
      }

      ImDrawList* dl = ImGui::GetWindowDrawList();
      // ui-content-begin: terminal: the screen text
      dl->AddRectFilled(origin, ImVec2(origin.x + avail.x, origin.y + avail.y), tok::U32(tok::terminal_bg, CategoryColors::IsThemeLight()), tok::radius_control);
      // ui-content-end
      UiInteract::Hit("##terminalcells", avail, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
      if (ImGui::IsItemClicked(ImGuiMouseButton_Left) || MenuParts::ContextClicked())
         gTerminalFocus = true;
      DrawDockMenu(ImGui::IsItemHovered(), snap.get());

      if (gTerminalDropPending.size() > 0)
      {
         std::string joined;
         for (const std::string& path : gTerminalDropPending)
            joined += ShellQuote(path) + " ";
         tab->session->SendPaste(joined);
         gTerminalDropPending.clear();
         gTerminalFocus = true;
      }

      std::string copied;
      if (tab->session->TakeCopiedText(&copied) && !copied.empty())
         ImGui::SetClipboardText(copied.c_str());

      if (snap == nullptr)
         return;
      const ImVec2 grid = origin;
      dl->PushClipRect(origin, ImVec2(origin.x + avail.x, origin.y + avail.y), true);
      DrawCells(dl, *snap, grid, cw, ch, px, *tab);
      ImGui::PushFont(sFont, px);
      DrawCursor(dl, *snap, grid, cw, ch, gTerminalFocus);
      ImGui::PopFont();
      // Scroll position, only while looking back.
      if (snap->scrollOffset > 0 && snap->scrollbackSize > 0)
      {
         const float total = (float)(snap->scrollbackSize + snap->rows);
         const float h = std::max(tok::terminal_min, avail.y * (float)snap->rows / total);
         const float y = (avail.y - h) * (1.0f - (float)snap->scrollOffset / (float)snap->scrollbackSize);
         // ui-content-begin: terminal: the screen text
         dl->AddRectFilled(ImVec2(origin.x + avail.x - tok::space_1, origin.y + y), ImVec2(origin.x + avail.x - 1.0f, origin.y + y + h),
                           tok::U32(tok::terminal_ansi8, CategoryColors::IsThemeLight()), tok::terminal_body_radius);
         // ui-content-end
      }
      dl->PopClipRect();

      HandleMouse(*tab, *snap, grid, avail, cw, ch);
      static const bool sSelfTest = std::getenv("INFINITE_TERMINALTEST") != nullptr;
      if (sSelfTest)
         RunSelfTest(*tab, snap.get());
      if (gTerminalFocus && !sSearchActive)
         HandleKeyboard(*tab, snap.get());
   }
}

ImFont* TerminalMonoFont() { return sFont; }
void MergePlatformFallbackFonts(ImGuiIO& io, float bakedPx, bool ja);

void TerminalLoadFonts(float bakedPx)
{
   ImGuiIO& io = ImGui::GetIO();
   sFont = sFontBold = nullptr;
   const std::string regular = BundledResourcePath("fonts/GeistMono-Regular.ttf");
   const std::string bold = BundledResourcePath("fonts/GeistMono-Bold.ttf");
   if (regular.empty())
      return;
   // Dynamic atlas: only glyphs that are drawn get rasterized, so the whole faces and their fallback can be merged.
   const bool ja = I18n::CurrentLanguage() == "ja";
   const std::string noto = BundledResourcePath(ja ? "fonts/NotoSansJP-Subset.otf" : "fonts/NotoSansSC-Subset.otf");
   const std::string inter = BundledResourcePath("fonts/Inter-Regular.ttf");
   const auto load = [&](const std::string& path)
   {
      ImFont* font = io.Fonts->AddFontFromFileTTF(path.c_str(), bakedPx);
      if (font == nullptr)
         return font;
      ImFontConfig merge;
      merge.MergeMode = true;
      if (!inter.empty())
         io.Fonts->AddFontFromFileTTF(inter.c_str(), bakedPx, &merge);
      if (!noto.empty())
         io.Fonts->AddFontFromFileTTF(noto.c_str(), bakedPx, &merge);
      MergePlatformFallbackFonts(io, bakedPx, ja);
      return font;
   };
   sFont = load(regular);
   sFontBold = bold.empty() ? sFont : load(bold);
}

void DrawTerminalDocked(const char* id, const ImVec2& size)
{
   const bool fill = gTerminalFill && !gTerminalFloating;
   const float kGrip = fill ? 0.0f : PanelFrame::kGap;
   const int dock = gTerminalDock;
   const bool vertical = !fill && (dock == 1 || dock == 2);  // the grip is a column
   const bool gripFirst = !fill && (dock == 0 || dock == 1); // the canvas is above or to the left
   ImGui::BeginChild(id, size, false);
   gTerminalRectMin = ImGui::GetWindowPos();
   gTerminalRectMax = ImVec2(gTerminalRectMin.x + ImGui::GetWindowSize().x, gTerminalRectMin.y + ImGui::GetWindowSize().y);
   // A click anywhere else gives the keys back to the app.
   if (gTerminalFocus && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsMouseHoveringRect(gTerminalRectMin, gTerminalRectMax, false))
      gTerminalFocus = false;
   if (fill && !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
       Keymap::Cancel(false))
      gTerminalFill = false;
   const ImVec2 inner = Ui::Avail();
   auto grip = [&]()
   {
      if (fill)
         return;
      UiInteract::Hit("##terminalgrip", vertical ? ImVec2(kGrip, std::max(1.0f, inner.y)) : ImVec2(std::max(1.0f, inner.x), kGrip));
      DrawPanelSeam(vertical, gripFirst);
      if (ImGui::IsItemHovered() || ImGui::IsItemActive())
         ImGui::SetMouseCursor(vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
      if (ImGui::IsItemActive())
      {
         const ImVec2 d = ImGui::GetIO().MouseDelta;
         switch (dock)
         {
            case 0: gTerminalHeight -= d.y; break;
            case 1: gTerminalWidth -= d.x; break;
            case 2: gTerminalWidth += d.x; break;
            default: gTerminalHeight += d.y; break;
         }
         gTerminalHeight = std::max(kMinHeight, gTerminalHeight);
         gTerminalWidth = std::max(kMinWidth, gTerminalWidth);
      }
   };
   if (gripFirst)
   {
      grip();
      if (vertical)
         FormParts::Inline();
   }
   const ImVec2 gap = ImGui::GetStyle().ItemSpacing;
   const ImVec2 cardSize = fill ? ImVec2(std::max(1.0f, inner.x), std::max(1.0f, inner.y))
                                : (vertical ? ImVec2(std::max(1.0f, inner.x - kGrip - gap.x), std::max(1.0f, inner.y))
                                            : ImVec2(std::max(1.0f, inner.x), std::max(1.0f, inner.y - kGrip - gap.y)));
   PanelFrame::Insets in;
   if (!fill)
      switch (dock)  // the grip side needs no inset of its own
      {
         case 0: in.t = 0.0f; break;
         case 1: in.l = 0.0f; break;
         case 2: in.r = 0.0f; break;
         default: in.b = 0.0f; break;
      }
   PushDockedPanelStyle(/*isChild=*/true);
   PanelFrame::BeginCard("##terminalcontent", cardSize, in);
   PopDockedPanelStyle();
   const auto drawStart = std::chrono::steady_clock::now();
   DrawPanel();
   const double drawn = std::chrono::duration<double>(std::chrono::steady_clock::now() - drawStart).count();
   sDrawSeconds += drawn;
   sDrawFrames += 1.0;
   sDrawWorst = std::max(sDrawWorst, drawn);
   PanelFrame::EndCard();
   if (!gripFirst)
   {
      if (vertical)
         FormParts::Inline();
      grip();
   }
   const ImVec2 savedSpacing = ImGui::GetStyle().ItemSpacing;
   ImGui::GetStyle().ItemSpacing = ImVec2(0.0f, 0.0f);
   EndChildSafe();
   ImGui::GetStyle().ItemSpacing = savedSpacing;
}

// The panel in its own window over the stage, moved and sized like Settings or Shortcuts.
void DrawTerminalFloating()
{
   const ImGuiViewport* vp = ImGui::GetMainViewport();
   float winW = tok::terminal_window_w;
   const float winH = std::min(tok::terminal_floating_max, vp->WorkSize.y - tok::terminal_floating_span);
   // Review shots (tools/chat-shots --float-width): hold the window at one width.
   static const char* shotW = std::getenv("INFINITE_CHATSHOT_FLOATW");
   if (shotW != nullptr)
      winW = std::min(vp->WorkSize.x - tok::terminal_floating_side_span, std::max(kMinWidth, (float)std::atof(shotW)));
   ImGui::SetNextWindowSize(ImVec2(winW, winH), shotW != nullptr ? ImGuiCond_Always : ImGuiCond_FirstUseEver);
   // A workspace window: the terminal keeps Esc for the shell, and draws its own inset. A wide one (the Flow
   // canvas) opens centred; a narrow one sits at the right edge, clear of the inspector.
   FloatingWindow::Spec spec;
   spec.center = winW > tok::terminal_floating_center_w;
   spec.pos = ImVec2(std::max(vp->WorkPos.x + tok::terminal_floating_left_min, vp->WorkPos.x + vp->WorkSize.x - winW - tok::terminal_floating_right),
                     vp->WorkPos.y + tok::terminal_floating_y);
   spec.minSize = ImVec2(kMinWidth, kMinHeight);
   spec.flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
   spec.pad = false;
   spec.escCloses = false;
   const bool chat = gTerminalFace == 0 && CliSetup::Prefs().face == "chat";
   std::string title = std::string(chat ? T("Chat") : T("Terminal")) + "###terminalfloat";
   bool open = true;
   const bool visible = FloatingWindow::Begin(title.c_str(), &open, spec);
   if (visible)
   {
      gTerminalRectMin = ImGui::GetWindowPos();
      gTerminalRectMax = ImVec2(gTerminalRectMin.x + ImGui::GetWindowSize().x, gTerminalRectMin.y + ImGui::GetWindowSize().y);
      if (gTerminalFocus && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
         gTerminalFocus = false;
      const auto drawStart = std::chrono::steady_clock::now();
      DrawPanel();
      const double drawn = std::chrono::duration<double>(std::chrono::steady_clock::now() - drawStart).count();
      sDrawSeconds += drawn;
      sDrawFrames += 1.0;
      sDrawWorst = std::max(sDrawWorst, drawn);
   }
   FloatingWindow::End();
   if (!open)
      gTerminalOpen = false;
}

bool TerminalRunInNewTab(const std::string& name, const std::string& command)
{
   int cols = 80, rows = 24;
   if (sActive >= 0 && sActive < (int)sTabs.size())
   {
      cols = sTabs[(size_t)sActive]->cols;
      rows = sTabs[(size_t)sActive]->rows;
   }
   std::unique_ptr<Tab> tab = NewTab(cols, rows);
   if (!name.empty())
      tab->name = name;
   // the shell reads this once it has started; the tty holds it until then
   tab->session->SendBytes(command + "\n");
   sTabs.push_back(std::move(tab));
   sActive = (int)sTabs.size() - 1;
   gTerminalOpen = true;
   gTerminalFace = 1;
   gTerminalFocus = true;
   return true;
}

void TerminalCommandEnv(std::vector<std::pair<std::string, std::string>>& env, std::string& cwd)
{
   term::PtySpawn spawn;
   AddCommandEnv(spawn);
   env = spawn.env;
   const size_t slash = gPatchPath.find_last_of("/\\");
   cwd = slash != std::string::npos ? gPatchPath.substr(0, slash) : std::string();
}

void TerminalRunInNewTab(const std::string& line)
{
   TerminalRunInNewTab(std::string(), line);
}

void TerminalPanelHidden()
{
   gTerminalFocus = false;
   for (const auto& tab : sTabs)
      tab->session->SetVisible(false);
}

bool HandleTerminalSessionRpc(const std::string& method, const nlohmann::json& params, nlohmann::json& outResult, std::string& outError)
{
   using json = nlohmann::json;
   if (method != "term_open" && method != "term_list" && method != "term_read" && method != "term_send")
      return false;

   if (method == "term_open")
   {
      gTerminalOpen = true;
      gTerminalFocus = true;
      outResult = { { "open", true } };
      return true;
   }

   if (method == "term_list")
   {
      json tabs = json::array();
      for (size_t i = 0; i < sTabs.size(); i++)
      {
         const auto snap = sTabs[i]->session->Latest();
         tabs.push_back({ { "tab", sTabs[i]->id }, { "active", (int)i == sActive },
                          { "title", snap ? snap->title : std::string() }, { "cwd", snap ? snap->cwd : std::string() },
                          { "busy", sTabs[i]->session->Busy() } });
      }
      outResult = { { "tabs", tabs }, { "open", gTerminalOpen } };
      return true;
   }

   Tab* tab = nullptr;
   const int wanted = params.value("tab", 0);
   for (size_t i = 0; i < sTabs.size(); i++)
      if (wanted > 0 ? sTabs[i]->id == wanted : (int)i == sActive)
         tab = sTabs[i].get();
   if (tab == nullptr)
   {
      outError = wanted > 0 ? "no terminal tab " + std::to_string(wanted) : "no terminal is open";
      return true;
   }

   if (method == "term_send")
   {
      tab->session->SendBytes(params.value("text", std::string()));
      outResult = { { "tab", tab->id } };
      return true;
   }

   // A snapshot is built only for what is on screen, so a read of a background tab asks for one and
   // the caller polls; the panel's next frame turns it off again.
   tab->session->SetVisible(true);
   const auto snap = tab->session->Latest();
   std::string text;
   if (snap != nullptr)
      for (int row = 0; row < snap->rows; row++)
      {
         std::string line;
         for (int col = 0; col < snap->cols; col++)
         {
            const term::Cell& cell = snap->cells[(size_t)(row * snap->cols + col)];
            if (cell.width == 0)
               continue;
            const ImWchar wide[2] = { cell.ch != 0 ? (ImWchar)cell.ch : (ImWchar)' ', 0 };
            char utf8[8];
            ImTextStrToUtf8(utf8, sizeof utf8, wide, wide + 1);
            line += utf8;
         }
         line.erase(line.find_last_not_of(' ') + 1);
         text += line + "\n";
      }
   text.erase(text.find_last_not_of('\n') + 1);
   outResult = { { "tab", tab->id }, { "text", text }, { "exitCode", snap ? snap->lastExit : -1 },
                 { "running", snap && snap->commandRunning }, { "busy", tab->session->Busy() } };
   return true;
}

void TerminalToggleShortcut()
{
   if (Platform::PluginModeActive()) // no shell inside a DAW
      return;
   if (!gTerminalOpen)
   {
      gTerminalOpen = true;
      gTerminalFocus = true;
   }
   else if (!gTerminalFocus)
   {
      gTerminalFocus = true;
   }
   else
   {
      gTerminalOpen = false;
      gTerminalFocus = false;
   }
}

int TerminalBusyCount()
{
   int count = 0;
   for (const auto& tab : sTabs)
      if (tab->session->Busy())
         ++count;
   return count;
}

void TerminalGuardQuit(std::function<void()> action)
{
   if (TerminalBusyCount() == 0)
   {
      action();
      return;
   }
   sQuitAction = std::move(action);
   sShowQuitWarning = true;
}

void DrawTerminalQuitWarning()
{
   if (sShowQuitWarning)
   {
      ImGui::OpenPopup("##terminalquit");
      sShowQuitWarning = false;
   }
   if (!DialogParts::Begin("##terminalquit"))
      return;
   DialogParts::Title(T("Program still running"));
   DialogParts::Message(T("A program is still running in the terminal."));
   DialogParts::Message(T("Quitting ends it."));
   const int pick = DialogParts::Buttons({ L("Quit Anyway"), L("Keep Working") });
   if (pick == 0)
   {
      ImGui::CloseCurrentPopup();
      if (sQuitAction)
         sQuitAction();
      sQuitAction = nullptr;
   }
   else if (pick == 1 || Keymap::Cancel(false))
   {
      ImGui::CloseCurrentPopup();
      sQuitAction = nullptr;
   }
   DialogParts::End();
}

void TerminalShutdown()
{
   ChatShutdown();
   for (const auto& tab : sTabs)
      tab->session->Stop();
   sTabs.clear();
}

}
