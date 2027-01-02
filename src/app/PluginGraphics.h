#pragma once
// A DAW plugin engine starts "dormant": GLFW's null platform, so no window, no OpenGL context and
// (on macOS) no AppKit. Graphics are brought up the first time the editor is opened, or before a
// patch that draws is loaded, and stay up after that. INFINITE_PLUGIN_EAGER_GL=1 starts with
// graphics, as before.
#include "core/Patch.h"

namespace app
{
   struct FrameCtx;

   bool GraphicsDormant();
   void SetGraphicsDormant(bool dormant);

   // True unless every node in the patch is known to make sound, notes or control values on the CPU.
   // A node type this does not know counts as drawing.
   bool PatchNeedsGraphics(const Patch::Data& data);

   // Creates the window and the OpenGL context (Startup.cpp). No-op when not dormant. False when the
   // machine has no usable graphics: the engine stays dormant and the shell is told.
   bool PluginGraphicsBringUp(FrameCtx& fc);
}
