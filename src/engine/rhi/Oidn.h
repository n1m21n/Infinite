// Intel Open Image Denoise (Apache 2.0, https://www.openimagedenoise.org) loaded at run time, so nothing links to it
// and a machine without it keeps the engine's own cleaner. Only the C entry points used here are declared.
#pragma once
#include <cstdlib>
#include <string>
#include <type_traits>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace rhi
{
   struct Oidn
   {
      using H = void*;
      H (*NewDevice)(int) = nullptr;
      void (*CommitDevice)(H) = nullptr;
      H (*NewSharedMetalBuffer)(H, void*) = nullptr;
      H (*NewSharedBuffer)(H, void*, size_t) = nullptr; // plain memory, for the CPU device
      H (*NewFilter)(H, const char*) = nullptr;
      void (*SetFilterImage)(H, const char*, H, int, size_t, size_t, size_t, size_t, size_t) = nullptr;
      void (*SetFilterBool)(H, const char*, bool) = nullptr;
      void (*SetFilterInt)(H, const char*, int) = nullptr;
      void (*CommitFilter)(H) = nullptr;
      void (*ExecuteFilter)(H) = nullptr;
      void (*ReleaseBuffer)(H) = nullptr;
      void (*ReleaseFilter)(H) = nullptr;
      void (*ReleaseDevice)(H) = nullptr;
      int (*GetDeviceError)(H, const char**) = nullptr;
      std::string why; // why it is not available

      // INFINITE_OIDN_LIB first, then a copy inside the app, then the one Blender installs (macOS) or the system's. Null when there is none.
      static const Oidn* Get(const std::string& appLib)
      {
         static const Oidn s = [&] {
            Oidn o;
            const char* env = std::getenv("INFINITE_OIDN_LIB");
#if defined(__APPLE__)
            const char* other = "/Applications/Blender.app/Contents/Resources/lib/libOpenImageDenoise.dylib";
#elif defined(_WIN32)
            const char* other = "OpenImageDenoise.dll";
#else
            const char* other = "libOpenImageDenoise.so.2"; // the system's own package
#endif
            const std::string at[3] = { env ? env : "", appLib, other };
#if defined(_WIN32)
            HMODULE lib = nullptr;
            for (const std::string& p : at)
               if (!lib && !p.empty()) lib = LoadLibraryA(p.c_str());
            auto find = [&](const char* n) { return reinterpret_cast<void*>(GetProcAddress(lib, n)); };
#else
            void* lib = nullptr;
            for (const std::string& p : at)
               if (!lib && !p.empty()) lib = dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL);
            auto find = [&](const char* n) { return dlsym(lib, n); };
#endif
            if (!lib) { o.why = "Open Image Denoise is not installed"; return o; }
            bool ok = true;
            auto get = [&](auto& f, const char* n) { f = reinterpret_cast<std::decay_t<decltype(f)>>(find(n)); ok = ok && f; };
            get(o.NewDevice, "oidnNewDevice"); get(o.CommitDevice, "oidnCommitDevice");
            get(o.NewSharedMetalBuffer, "oidnNewSharedBufferFromMetal"); get(o.NewSharedBuffer, "oidnNewSharedBuffer");
            get(o.NewFilter, "oidnNewFilter");
            get(o.SetFilterImage, "oidnSetFilterImage"); get(o.SetFilterBool, "oidnSetFilterBool");
            get(o.SetFilterInt, "oidnSetFilterInt"); get(o.CommitFilter, "oidnCommitFilter");
            get(o.ExecuteFilter, "oidnExecuteFilter"); get(o.ReleaseBuffer, "oidnReleaseBuffer");
            get(o.ReleaseFilter, "oidnReleaseFilter"); get(o.ReleaseDevice, "oidnReleaseDevice");
            get(o.GetDeviceError, "oidnGetDeviceError");
            if (!ok) o.why = "this Open Image Denoise is too old (2.0 or newer is needed)";
            return o;
         }();
         return s.why.empty() ? &s : nullptr;
      }
   };
}
