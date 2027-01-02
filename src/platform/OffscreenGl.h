#pragma once

// Graphics for a server nobody is logged in to: no screen, no window server.
namespace Platform
{
   // False when windows cannot be made here: a background login on macOS, no
   // X11 or Wayland on Linux. INFINITE_NO_SCREEN=1 says so by hand.
   bool HasScreenSession();
   // OpenGL 3.3 core on this thread without a window. False with the reason.
   bool MakeOffscreenGl(const char*& why);
   // For a job that draws no picture (--describe): macOS's own software renderer, so no graphics chip is asked.
   bool MakeListingGl(const char*& why);
   // The same job on Linux and Windows needs no driver at all: every OpenGL function answers, and does nothing.
   void* PretendGlProc(const char* name);
   // glad loader for a dormant plugin engine (app/PluginGraphics.h): every call does nothing and no
   // object is ever handed out, so a texture or shader asked for early is asked for again once there
   // are graphics. Not used on macOS, where GL is linked directly and does nothing with no context.
   void* DormantGlProc(const char* name);
   // Looks up an OpenGL function; for the loader on Linux.
   void* OffscreenGlProc(const char* name);
}
