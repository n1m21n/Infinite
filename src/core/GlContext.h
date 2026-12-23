#pragma once

// Keep glfw3.h from pulling legacy <GL/gl.h> ahead of core/gl3.h (glad / OpenGL/gl3.h).
#ifndef GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_NONE
#endif
#include <GLFW/glfw3.h>

// The window whose graphics this thread draws with. Without a screen session
// there is a window in name only, and its graphics come from the system
// directly (platform/OffscreenGl.h), so GLFW does not know about them.
inline thread_local GLFWwindow* gOffscreenGlWindow = nullptr;

inline GLFWwindow* CurrentGlWindow()
{
   GLFWwindow* const window = glfwGetCurrentContext();
   return window != nullptr ? window : gOffscreenGlWindow;
}
