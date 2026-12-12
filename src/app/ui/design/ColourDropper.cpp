#include "app/ui/design/ColourDropper.h"
#include "app/AppShared.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiFmt.h"
#include "imgui_internal.h"
#include "platform/Platform.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ColourDropper
{
   namespace
   {
      enum class Mode { Idle, System, Window };
      constexpr int kGrid = tok::colour_dropper_grid;
      constexpr int kHalf = kGrid / 2;
      constexpr int kButtons = ImGuiMouseButton_COUNT;

      struct Cell { unsigned char r = 0, g = 0, b = 0, on = 0; };

      Mode sMode = Mode::Idle;
      ImGuiID sOwner = 0;
      int sOwnerSeen = 0;            // ImGui frame the owning picker last asked about the pick
      bool sSystemOn = true;
      ImVec4 sButtonRect(0.0f, 0.0f, 0.0f, 0.0f);

      // Window mode: the real pointer (the app sees none), the pixels around it, and a click waiting for a render.
      ImVec2 sReal(-FLT_MAX, -FLT_MAX);
      bool sRealValid = false;
      bool sRestorePos = false;      // give the app its pointer back on the next frame
      bool sClickPending = false;
      int sClickAge = 0;
      Cell sCells[kGrid * kGrid];

      // The click and Esc that ended a pick: their releases go nowhere either.
      bool sEatUp[kButtons] = {};
      bool sEatEscUp = false;

      bool sHasResult = false;
      ImGuiID sResultOwner = 0;
      int sResultAge = 0;
      float sResult[3] = { 0.0f, 0.0f, 0.0f };

      void SetResult(const float* rgb)
      {
         for (int i = 0; i < 3; i++)
            sResult[i] = std::clamp(rgb[i], 0.0f, 1.0f);
         sResultOwner = sOwner;
         sResultAge = 0;
         sHasResult = true;
      }

      void EndWindow()
      {
         sMode = Mode::Idle;
         sClickPending = false;
         sRestorePos = sRealValid;
      }

      void StartWindow()
      {
         const ImGuiIO& io = ImGui::GetIO();
         sMode = Mode::Window;
         sReal = io.MousePos;
         sRealValid = ImGui::IsMousePosValid(&io.MousePos);
         sClickPending = false;
         sClickAge = 0;
         for (Cell& c : sCells)
            c.on = 0;
      }

      // Runs inside ImGui's render, first on the foreground list: everything below the loupe is already drawn, the
      // loupe is not. Reads the pixels around the pointer and, after a click, the one under it.
      void ReadCallback(const ImDrawList*, const ImDrawCmd*)
      {
         if (sMode != Mode::Window)
            return;
         for (Cell& c : sCells)
            c.on = 0;
         const ImGuiIO& io = ImGui::GetIO();
         GLint vp[4] = { 0, 0, 0, 0 };
         glGetIntegerv(GL_VIEWPORT, vp);
         const int fbW = vp[2], fbH = vp[3];
         if (sRealValid && fbW > 0 && fbH > 0 && io.DisplaySize.x > 0.0f && io.DisplaySize.y > 0.0f)
         {
            const int cx = (int)std::floor(sReal.x * (float)fbW / io.DisplaySize.x);
            const int cy = (int)std::floor(sReal.y * (float)fbH / io.DisplaySize.y);   // from the top
            const int x0 = std::max(0, cx - kHalf), x1 = std::min(fbW - 1, cx + kHalf);
            const int y0 = std::max(0, cy - kHalf), y1 = std::min(fbH - 1, cy + kHalf);
            if (x0 <= x1 && y0 <= y1)
            {
               GLint drawFb = 0, readFb = 0, readBuf = 0, pack = 0;
               glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFb);
               glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFb);
               glGetIntegerv(GL_PACK_ALIGNMENT, &pack);
               glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)drawFb);
               glGetIntegerv(GL_READ_BUFFER, &readBuf);
               glReadBuffer(drawFb == 0 ? GL_BACK : GL_COLOR_ATTACHMENT0);
               glPixelStorei(GL_PACK_ALIGNMENT, 1);
               unsigned char px[kGrid * kGrid * 4] = {};
               const int w = x1 - x0 + 1, h = y1 - y0 + 1;
               glReadPixels(x0, fbH - 1 - y1, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
               glPixelStorei(GL_PACK_ALIGNMENT, pack);
               glReadBuffer((GLenum)readBuf);
               glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)readFb);
               for (int j = 0; j < h; j++)       // GL rows run bottom-up
                  for (int i = 0; i < w; i++)
                  {
                     const int gx = x0 + i - (cx - kHalf), gy = (y1 - j) - (cy - kHalf);
                     const unsigned char* p = px + (j * w + i) * 4;
                     sCells[gy * kGrid + gx] = Cell{ p[0], p[1], p[2], 1 };
                  }
            }
         }
         if (sClickPending)
         {
            const Cell& c = sCells[kHalf * kGrid + kHalf];
            if (c.on != 0)
            {
               const float rgb[3] = { c.r / 255.0f, c.g / 255.0f, c.b / 255.0f };
               SetResult(rgb);
            }
            EndWindow();
         }
      }

      void DrawLoupe()
      {
         if (!sRealValid)
            return;
         const ImGuiIO& io = ImGui::GetIO();
         ImDrawList* dl = ImGui::GetForegroundDrawList();
         const ImVec2 m = sReal;
         const float cell = tok::colour_dropper_cell;
         const float side = cell * (float)kGrid;
         const float gap = tok::colour_dropper_readout_gap;
         const float sw = tok::colour_dropper_swatch;
         const float readH = sw + gap + gap;
         const float off = tok::icon_lg + gap;

         // Beside the pointer, below and to the right; flipped to stay inside the window.
         ImVec2 tl(m.x + off, m.y + off);
         if (tl.x + side > io.DisplaySize.x)
            tl.x = m.x - off - side;
         if (tl.y + side + gap + readH > io.DisplaySize.y)
            tl.y = m.y - off - side - gap - readH;
         const ImVec2 br(tl.x + side, tl.y + side);
         const ImU32 bg = ImGui::GetColorU32(ImGuiCol_PopupBg);
         const ImU32 rim = ImGui::GetColorU32(ImGuiCol_Text);
         dl->AddRectFilled(tl, br, bg);
         for (int y = 0; y < kGrid; y++)
            for (int x = 0; x < kGrid; x++)
            {
               const Cell& c = sCells[y * kGrid + x];
               if (c.on == 0)
                  continue;
               const ImVec2 a(tl.x + x * cell, tl.y + y * cell);
               dl->AddRectFilled(a, ImVec2(a.x + cell, a.y + cell), IM_COL32(c.r, c.g, c.b, tok::alpha_opaque));
            }
         // The centre pixel, framed dark then light so it reads on any colour.
         const float st = tok::colour_dropper_centre_stroke;
         const ImVec2 c0(tl.x + kHalf * cell, tl.y + kHalf * cell), c1(c0.x + cell, c0.y + cell);
         dl->AddRect(ImVec2(c0.x - st, c0.y - st), ImVec2(c1.x + st, c1.y + st), tok::U32(tok::colour_dropper_centre_outer), 0.0f, 0, st);
         dl->AddRect(c0, c1, tok::U32(tok::colour_dropper_centre_inner), 0.0f, 0, st);
         dl->AddRect(tl, br, rim, 0.0f, 0, tok::colour_dropper_rim_stroke);

         // Readout: the colour under the pointer and its hex.
         const Cell& mid = sCells[kHalf * kGrid + kHalf];
         char hex[16] = "-";
         if (mid.on != 0)
            std::snprintf(hex, sizeof(hex), "#%s", UiFmt::HexU6(((unsigned)mid.r << 16) | ((unsigned)mid.g << 8) | mid.b).c);
         const ImVec2 r0(tl.x, br.y + gap), r1(br.x, br.y + gap + readH);
         dl->AddRectFilled(r0, r1, bg, tok::radius_pill);
         dl->AddRect(r0, r1, rim, tok::radius_pill, 0, tok::colour_dropper_rim_stroke);
         const ImVec2 s0(r0.x + gap, r0.y + gap), s1(s0.x + sw, s0.y + sw);
         if (mid.on != 0)
            dl->AddRectFilled(s0, s1, IM_COL32(mid.r, mid.g, mid.b, tok::alpha_opaque), tok::radius_cell);
         dl->AddRect(s0, s1, rim, tok::radius_cell, 0, tok::colour_dropper_centre_stroke);
         const float th = ImGui::GetFontSize();
         dl->AddText(ImVec2(s1.x + gap, r0.y + (readH - th) * 0.5f), rim, hex);

         // The pointer: a frame on the exact pixel, the eyedropper glyph above and to its right.
         const float half = cell * 0.5f;
         dl->AddRect(ImVec2(m.x - half - st, m.y - half - st), ImVec2(m.x + half + st, m.y + half + st), tok::U32(tok::colour_dropper_centre_outer), 0.0f, 0, st);
         dl->AddRect(ImVec2(m.x - half, m.y - half), ImVec2(m.x + half, m.y + half), tok::U32(tok::colour_dropper_centre_inner), 0.0f, 0, st);
         const ImVec2 g(m.x + tok::icon_lg * 0.5f + half, m.y - tok::icon_lg * 0.5f - half);
         glyph::Draw(dl, ImVec2(g.x + st, g.y + st), tok::icon_lg, tok::U32(tok::colour_dropper_centre_outer, tok::alpha8_cursor_shadow), IconsInfinite::Eyedropper);
         glyph::Draw(dl, g, tok::icon_lg, tok::U32(tok::tool_cursor_badge_col), IconsInfinite::Eyedropper);
      }
   }

   void Begin(ImGuiID owner)
   {
      if (sMode != Mode::Idle)
         Cancel();
      sOwner = owner;
      sOwnerSeen = ImGui::GetFrameCount();
      sHasResult = false;
      // Self-test runs stay in the window: a system sampler would wait for a person.
      if (sSystemOn && std::getenv("INFINITE_EXITAFTER") == nullptr)
      {
         app::NoteDialogParentWindow();
         if (Platform::ScreenPickBegin())
         {
            sMode = Mode::System;
            return;
         }
      }
      StartWindow();
   }

   void Cancel()
   {
      if (sMode == Mode::System)
         Platform::ScreenPickCancel();
      if (sMode == Mode::Window)
         EndWindow();
      sMode = Mode::Idle;
      sClickPending = false;
   }

   bool Active() { return sMode != Mode::Idle; }

   bool ActiveFor(ImGuiID owner)
   {
      if (sMode == Mode::Idle || owner != sOwner)
         return false;
      sOwnerSeen = ImGui::GetFrameCount();
      return true;
   }

   bool Take(ImGuiID owner, float* rgb)
   {
      if (owner == sOwner)
         sOwnerSeen = ImGui::GetFrameCount();
      if (!sHasResult || owner != sResultOwner)
         return false;
      for (int i = 0; i < 3; i++)
         rgb[i] = sResult[i];
      sHasResult = false;
      return true;
   }

   void BeforeNewFrame()
   {
      ImGuiContext& g = *GImGui;
      ImGuiIO& io = g.IO;

      // A pick whose picker has gone (popup closed, panel hidden) ends; so does an answer nobody collects.
      if (sMode != Mode::Idle && g.FrameCount - sOwnerSeen > tok::colour_dropper_result_frames)
         Cancel();
      if (sHasResult && ++sResultAge > tok::colour_dropper_result_frames)
         sHasResult = false;
      if (sClickPending && ++sClickAge > tok::colour_dropper_commit_frames)
         EndWindow();   // no render came to read the pixel (the window is hidden)

      if (sMode == Mode::System)
      {
         float rgb[3] = { 0.0f, 0.0f, 0.0f };
         switch (Platform::ScreenPickPoll(rgb))
         {
            case Platform::ScreenPick::Picking:
               break;
            case Platform::ScreenPick::Picked:
               SetResult(rgb);
               sMode = Mode::Idle;
               break;
            case Platform::ScreenPick::Unavailable:
               StartWindow();   // no sampler on this desktop: pick inside the window instead
               break;
            case Platform::ScreenPick::Cancelled:
            case Platform::ScreenPick::Idle:
               sMode = Mode::Idle;
               break;
         }
      }

      ImVector<ImGuiInputEvent> keep;
      keep.reserve(g.InputEventsQueue.Size);
      bool posKept = false;   // a newer pointer position than the one a pick ended at
      for (const ImGuiInputEvent& ev : g.InputEventsQueue)
      {
         switch (ev.Type)
         {
            case ImGuiInputEventType_MousePos:
               if (sMode == Mode::Window)
               {
                  sRealValid = ev.MousePos.PosX > -FLT_MAX * 0.5f && ev.MousePos.PosY > -FLT_MAX * 0.5f;
                  if (sRealValid)
                     sReal = ImVec2(ev.MousePos.PosX, ev.MousePos.PosY);
                  continue;
               }
               posKept = true;
               break;
            case ImGuiInputEventType_MouseButton:
            {
               const int b = ev.MouseButton.Button;
               const bool down = ev.MouseButton.Down;
               const bool tracked = b >= 0 && b < kButtons;
               if (sMode != Mode::Idle)
               {
                  if (sMode == Mode::Window && down && !sClickPending)
                  {
                     if (b == ImGuiMouseButton_Left)
                     {
                        sClickPending = true;   // read at this frame's render
                        sClickAge = 0;
                     }
                     else
                        EndWindow();            // right or middle click cancels
                  }
                  if (tracked)
                     sEatUp[b] = down;
                  continue;
               }
               if (tracked && sEatUp[b])
               {
                  sEatUp[b] = false;
                  if (!down)
                     continue;
               }
               break;
            }
            case ImGuiInputEventType_MouseWheel:
               if (sMode == Mode::Window)
                  continue;
               break;
            case ImGuiInputEventType_Key:
               if (ev.Key.Key == ImGuiKey_Escape)
               {
                  if (sMode != Mode::Idle)
                  {
                     if (ev.Key.Down)
                     {
                        Cancel();
                        sEatEscUp = true;
                     }
                     continue;
                  }
                  if (sEatEscUp && !ev.Key.Down)
                  {
                     sEatEscUp = false;
                     continue;
                  }
               }
               break;
            case ImGuiInputEventType_Focus:
               if (sMode == Mode::Window && !ev.AppFocused.Focused)
                  EndWindow();
               break;
            default:
               break;
         }
         keep.push_back(ev);
      }
      g.InputEventsQueue.swap(keep);

      if (sMode == Mode::Window)
         io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);   // nothing under the loupe hovers or reacts
      else if (sRestorePos && !posKept)
         io.AddMousePosEvent(sReal.x, sReal.y);
      if (sMode != Mode::Window)
         sRestorePos = false;
   }

   void AfterNewFrame()
   {
      if (sMode != Mode::Window)
         return;
      ImGui::SetMouseCursor(ImGuiMouseCursor_None);
      ImGui::GetForegroundDrawList()->AddCallback(&ReadCallback, nullptr);
   }

   void BeforeRender()
   {
      if (sMode != Mode::Window)
         return;
      ImGui::SetMouseCursor(ImGuiMouseCursor_None);
      DrawLoupe();
   }

   void SetSystemSampler(bool on) { sSystemOn = on; }

   void NoteButtonRect(ImVec2 min, ImVec2 max) { sButtonRect = ImVec4(min.x, min.y, max.x - min.x, max.y - min.y); }

   ImVec4 ButtonRect() { return sButtonRect; }
}
