#pragma once

// Graphics for a server nobody is logged in to: no screen, no window server.
namespace Platform
{
   // False when windows cannot be made here: a background login on macOS, no
   // X11 or Wayland on Linux. INFINITE_NO_SCREEN=1 says so by hand.
   bool HasScreenSession();
   // OpenGL 3.3 core on this thread without a window. False with the reason.
   bool MakeOffscreenGl(const char*& why);
   // Looks up an OpenGL function; for the loader on Linux.
   void* OffscreenGlProc(const char* name);
}
