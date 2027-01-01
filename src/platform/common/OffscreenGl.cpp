#include "platform/OffscreenGl.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

#if defined(__APPLE__)
#include <CoreGraphics/CoreGraphics.h>
#include <OpenGL/OpenGL.h>
#include <OpenGL/CGLRenderers.h>
#elif defined(__linux__)
#include <dlfcn.h>
#endif

namespace
{
   bool SaidNoScreen()
   {
      const char* const said = std::getenv("INFINITE_NO_SCREEN");
      return said != nullptr && said[0] == '1';
   }
}

#if !defined(__APPLE__)

#if defined(_WIN32)
#define PRETEND_GL __stdcall
#else
#define PRETEND_GL
#endif

namespace
{
   // One of each shape of function: on 32-bit Windows the callee pops its arguments, but Infinite is 64-bit only,
   // where a function may be called with more arguments than it reads.
   unsigned gPretendName = 0;
   intptr_t PRETEND_GL PretendNothing() { return 0; }
   unsigned PRETEND_GL PretendCreate() { return ++gPretendName; }
   void PRETEND_GL PretendGen(int n, unsigned* out)
   {
      for (int i = 0; i < n; i++)
         out[i] = ++gPretendName;
   }
   void PRETEND_GL PretendGetInteger(unsigned what, int* out)
   {
      *out = what == 0x821B || what == 0x821C ? 3 : what == 0x0D33 /* max texture size */ ? 16384 : 0;
   }
   void PRETEND_GL PretendGetStatus(unsigned, unsigned what, int* out)
   {
      *out = what == 0x8B81 /* compiled */ || what == 0x8B82 /* linked */ ? 1 : 0;
   }
   unsigned PRETEND_GL PretendFramebuffer(unsigned) { return 0x8CD5; /* complete */ }
   const char* PRETEND_GL PretendString(unsigned what) { return what == 0x1F02 ? "3.3 none" : "none"; }
}

void* Platform::PretendGlProc(const char* name)
{
   const auto is = [name](const char* s) { return std::strcmp(name, s) == 0; };
   if (is("glGetString") || is("glGetStringi")) return (void*)PretendString;
   if (is("glGetIntegerv")) return (void*)PretendGetInteger;
   if (is("glGetShaderiv") || is("glGetProgramiv")) return (void*)PretendGetStatus;
   if (is("glCheckFramebufferStatus")) return (void*)PretendFramebuffer;
   if (is("glCreateShader") || is("glCreateProgram")) return (void*)PretendCreate;
   if (std::strncmp(name, "glGen", 5) == 0 && !is("glGenerateMipmap")) return (void*)PretendGen;
   return (void*)PretendNothing;
}

bool Platform::MakeListingGl(const char*&)
{
   return true;
}

#endif

#if defined(__APPLE__)

void* Platform::PretendGlProc(const char*)
{
   return nullptr;   // linked directly on macOS
}

bool Platform::MakeListingGl(const char*& why)
{
   const CGLPixelFormatAttribute want[] = { kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_3_2_Core, kCGLPFARendererID,
                                            (CGLPixelFormatAttribute)kCGLRendererGenericFloatID, (CGLPixelFormatAttribute)0 };
   CGLPixelFormatObj format = nullptr;
   GLint count = 0;
   CGLContextObj context = nullptr;
   if (CGLChoosePixelFormat(want, &format, &count) == kCGLNoError && format != nullptr)
   {
      const bool made = CGLCreateContext(format, nullptr, &context) == kCGLNoError && CGLSetCurrentContext(context) == kCGLNoError;
      CGLDestroyPixelFormat(format);
      if (made)
         return true;
   }
   return MakeOffscreenGl(why);
}

bool Platform::HasScreenSession()
{
   if (SaidNoScreen())
      return false;
   const CFDictionaryRef session = CGSessionCopyCurrentDictionary();
   if (session == nullptr)
      return false;
   CFRelease(session);
   return true;
}

bool Platform::MakeOffscreenGl(const char*& why)
{
   // The offline-renderer flag also accepts a graphics chip no screen hangs on.
   const CGLPixelFormatAttribute want[] = { kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_GL4_Core, kCGLPFAAccelerated,
                                            kCGLPFAAllowOfflineRenderers, kCGLPFAColorSize, (CGLPixelFormatAttribute)24, (CGLPixelFormatAttribute)0 };
   CGLPixelFormatObj format = nullptr;
   GLint count = 0;
   CGLContextObj context = nullptr;
   if (CGLChoosePixelFormat(want, &format, &count) != kCGLNoError || format == nullptr)
   {
      why = "no graphics chip answers";
      return false;
   }
   const bool made = CGLCreateContext(format, nullptr, &context) == kCGLNoError && CGLSetCurrentContext(context) == kCGLNoError;
   CGLDestroyPixelFormat(format);
   why = "the graphics chip gave no OpenGL context";
   return made;
}

void* Platform::OffscreenGlProc(const char*)
{
   return nullptr;   // linked directly on macOS
}

#elif defined(__linux__)

// EGL is opened by hand so that the app still starts where it is missing.
namespace
{
   constexpr unsigned kSurfaceless = 0x31DD;   // EGL_PLATFORM_SURFACELESS_MESA
   constexpr unsigned kDevice = 0x313F;        // EGL_PLATFORM_DEVICE_EXT
   constexpr unsigned kOpenGl = 0x30A2;        // EGL_OPENGL_API
   constexpr int kNone = 0x3038;

   using Proc = void* (*)(const char*);
   Proc gProc = nullptr;

   template <typename F>
   F Get(const char* name)
   {
      return reinterpret_cast<F>(gProc(name));
   }
}

bool Platform::HasScreenSession()
{
   return !SaidNoScreen() && (std::getenv("DISPLAY") != nullptr || std::getenv("WAYLAND_DISPLAY") != nullptr);
}

bool Platform::MakeOffscreenGl(const char*& why)
{
   void* const lib = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
   gProc = lib != nullptr ? reinterpret_cast<Proc>(dlsym(lib, "eglGetProcAddress")) : nullptr;
   if (gProc == nullptr)
   {
      why = "libEGL.so.1 is not installed";
      return false;
   }
   const auto platformDisplay = Get<void* (*)(unsigned, void*, const int*)>("eglGetPlatformDisplayEXT");
   const auto devices = Get<unsigned (*)(int, void**, int*)>("eglQueryDevicesEXT");
   const auto start = Get<unsigned (*)(void*, int*, int*)>("eglInitialize");
   const auto bind = Get<unsigned (*)(unsigned)>("eglBindAPI");
   const auto choose = Get<unsigned (*)(void*, const int*, void**, int, int*)>("eglChooseConfig");
   const auto create = Get<void* (*)(void*, void*, void*, const int*)>("eglCreateContext");
   const auto current = Get<unsigned (*)(void*, void*, void*, void*)>("eglMakeCurrent");
   why = "this EGL cannot work without a screen";
   if (!platformDisplay || !start || !bind || !choose || !create || !current)
      return false;
   // An NVIDIA GPU is taken by its device: where Mesa is installed too (a cloud notebook), "surfaceless" answers with
   // Mesa's CPU renderer and the GPU would sit idle.
   const auto deviceText = Get<const char* (*)(void*, int)>("eglQueryDeviceStringEXT");
   void* display = nullptr;
   if (devices != nullptr && deviceText != nullptr)
   {
      void* list[16] = {};
      int count = 0;
      if (devices(16, list, &count))
         for (int i = 0; i < count && display == nullptr; i++)
         {
            const char* ext = deviceText(list[i], 0x3055 /* EGL_EXTENSIONS */);
            if (ext == nullptr || std::strstr(ext, "EGL_NV_device") == nullptr)
               continue;
            void* const d = platformDisplay(kDevice, list[i], nullptr);
            if (d != nullptr && start(d, nullptr, nullptr))
               display = d;
         }
   }
   // Mesa answers to "surfaceless", other drivers to their first device.
   if (display == nullptr)
      display = platformDisplay(kSurfaceless, nullptr, nullptr);
   if (display == nullptr || !start(display, nullptr, nullptr))
   {
      void* device = nullptr;
      int found = 0;
      if (devices == nullptr || !devices(1, &device, &found) || found < 1)
         return false;
      display = platformDisplay(kDevice, device, nullptr);
      if (display == nullptr || !start(display, nullptr, nullptr))
         return false;
   }
   const int want[] = { 0x3040 /* renderable */, 0x0008 /* OpenGL */, 0x3033 /* surface */, 0, kNone };
   const int version[] = { 0x3098, 3, 0x30FB, 3, 0x30FD /* profile */, 1 /* core */, kNone };
   void* config = nullptr;
   int found = 0;
   why = "the graphics driver gave no OpenGL 3.3 context";
   if (!bind(kOpenGl) || !choose(display, want, &config, 1, &found) || found < 1)
      return false;
   void* const context = create(display, config, nullptr, version);
   return context != nullptr && current(display, nullptr, nullptr, context);
}

void* Platform::OffscreenGlProc(const char* name)
{
   return gProc != nullptr ? gProc(name) : nullptr;
}

#else

// A hidden window works in a Windows service too, so nothing else is needed.
bool Platform::HasScreenSession()
{
   return true;
}

bool Platform::MakeOffscreenGl(const char*& why)
{
   why = "not needed on Windows";
   return false;
}

void* Platform::OffscreenGlProc(const char*)
{
   return nullptr;
}

#endif
