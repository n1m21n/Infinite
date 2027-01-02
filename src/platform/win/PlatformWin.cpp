// Windows implementation of the Platform facade's non-media pieces: native
// file dialogs, installed-font enumeration, glyph outlines for Text3DNode,
// executable paths, and graceful no-op/failure stand-ins for the macOS-only
// services (Syphon, Vision matting, AU plugins live in their own files).
//
// The macOS counterpart is src/platform/Platform.mm; every function here
// must keep the exact signature declared in ../Platform.h.

#include "../Platform.h"

#include "WinCommon.h"

// For ConfigureOutputWindow/ReassertOutputWindowTopmost's glfwGetWin32Window
// call - this file otherwise has no reason to see GLFW at all. Must come
// after WinCommon.h, which already defines WIN32_LEAN_AND_MEAN/NOMINMAX.
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#include <shellapi.h>
#include <shlobj.h>
#include <winhttp.h>
#include <wincred.h>
#include <psapi.h>
#pragma comment(lib, "psapi.lib")
#include <shlwapi.h>
#pragma comment(lib, "shlwapi.lib")
#include <winver.h>   // WIN32_LEAN_AND_MEAN leaves out the file-version API
#pragma comment(lib, "version.lib")
#include <wrl/client.h>
#include <dxgi.h>
// WaitForDisplayRefresh's CreateDXGIFactory1. Pulled in here, not only in
// CMake's Infinite link list, because infinite-vst3-scanner compiles this
// file too and would otherwise fail to link.
#pragma comment(lib, "dxgi.lib")

#include <onnxruntime_cxx_api.h>
#include <dml_provider_factory.h>

#include "../AppPaths.h"
#include "../common/SingleInstance.h"
#include "../common/SubjectMaskOnnx.h"

#include <algorithm>
#include <cstring>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <cstddef>
#include <map>
#include <memory>
#include <mutex>

using Microsoft::WRL::ComPtr;

namespace
{
   // ---- dialogs -----------------------------------------------------------

   struct FilterSpec
   {
      const wchar_t* label;
      const wchar_t* pattern;
   };

   // Runs an IFileDialog open panel. `folder` switches to folder mode.
   // Returns "" when cancelled or on failure (failure also fills outError).
   std::string RunOpenDialog(const wchar_t* title, const std::vector<FilterSpec>& filters,
                             bool folder, const std::string& initialDir, std::string& outError)
   {
      outError.clear();

      HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
      bool mustUninit = SUCCEEDED(hrInit);

      std::string result;
      ComPtr<IFileOpenDialog> dialog;
      HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&dialog));
      if (FAILED(hr))
      {
         outError = WinCommon::HrToString("CoCreateInstance(FileOpenDialog)", hr);
      }
      else
      {
         DWORD options;
         dialog->GetOptions(&options);
         options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
         if (folder)
            options |= FOS_PICKFOLDERS;
         else
            options |= FOS_FILEMUSTEXIST;
         dialog->SetOptions(options);
         dialog->SetTitle(title);

         if (!filters.empty())
         {
            std::vector<COMDLG_FILTERSPEC> specs;
            specs.reserve(filters.size() + 1);
            for (const FilterSpec& f : filters)
               specs.push_back({ f.label, f.pattern });
            specs.push_back({ L"All files", L"*.*" });
            dialog->SetFileTypes((UINT)specs.size(), specs.data());
            dialog->SetFileTypeIndex(1);
         }

         if (!initialDir.empty())
         {
            ComPtr<IShellItem> folderItem;
            const std::wstring wide = WinCommon::Utf8ToWide(initialDir);
            if (SUCCEEDED(SHCreateItemFromParsingName(wide.c_str(), nullptr,
                                                      IID_PPV_ARGS(&folderItem))))
               dialog->SetFolder(folderItem.Get());
         }

         hr = dialog->Show(nullptr);
         if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
         {
            // Cancelled - not an error, just no path.
         }
         else if (FAILED(hr))
         {
            outError = WinCommon::HrToString("IFileOpenDialog::Show", hr);
         }
         else
         {
            ComPtr<IShellItem> item;
            if (SUCCEEDED(dialog->GetResult(&item)) && item != nullptr)
            {
               PWSTR path = nullptr;
               if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path != nullptr)
               {
                  result = WinCommon::WideToUtf8(path);
                  CoTaskMemFree(path);
               }
            }
         }
      }

      if (mustUninit)
         CoUninitialize();
      return result;
   }

   std::string RunSaveDialog(const wchar_t* title, const std::vector<FilterSpec>& filters,
                             const std::string& suggestedName, std::string& outError)
   {
      outError.clear();

      HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
      bool mustUninit = SUCCEEDED(hrInit);

      std::string result;
      ComPtr<IFileSaveDialog> dialog;
      HRESULT hr = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&dialog));
      if (FAILED(hr))
      {
         outError = WinCommon::HrToString("CoCreateInstance(FileSaveDialog)", hr);
      }
      else
      {
         DWORD options;
         dialog->GetOptions(&options);
         options |= FOS_OVERWRITEPROMPT | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR;
         dialog->SetOptions(options);
         dialog->SetTitle(title);

         if (!filters.empty())
         {
            std::vector<COMDLG_FILTERSPEC> specs;
            specs.reserve(filters.size() + 1);
            for (const FilterSpec& f : filters)
               specs.push_back({ f.label, f.pattern });
            specs.push_back({ L"All files", L"*.*" });
            dialog->SetFileTypes((UINT)specs.size(), specs.data());
            dialog->SetFileTypeIndex(1);
         }

         if (!suggestedName.empty())
         {
            const std::wstring wide = WinCommon::Utf8ToWide(suggestedName);
            dialog->SetFileName(wide.c_str());
         }

         hr = dialog->Show(nullptr);
         if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
         {
            // cancelled
         }
         else if (FAILED(hr))
         {
            outError = WinCommon::HrToString("IFileSaveDialog::Show", hr);
         }
         else
         {
            ComPtr<IShellItem> item;
            if (SUCCEEDED(dialog->GetResult(&item)) && item != nullptr)
            {
               PWSTR path = nullptr;
               if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path != nullptr)
               {
                  result = WinCommon::WideToUtf8(path);
                  CoTaskMemFree(path);
               }
            }
         }
      }

      if (mustUninit)
         CoUninitialize();
      return result;
   }

   // ---- fonts -------------------------------------------------------------

   int CALLBACK FontEnumProc(const LOGFONTW* lf, const TEXTMETRICW*, DWORD, LPARAM lParam)
   {
      auto* names = reinterpret_cast<std::vector<std::string>*>(lParam);
      if ((lf->lfPitchAndFamily & 0x70) == VARIABLE_PITCH || true) // keep all families
      {
         if (lf->lfFaceName[0] != L'@') // skip vertical-metric duplicates
            names->push_back(WinCommon::WideToUtf8(lf->lfFaceName));
      }
      return 1;
   }

   // FIXED (16.16) -> float
   inline float FixedToFloat(FIXED f)
   {
      return (float)f.value + (float)f.fract / 65536.0f;
   }

   // Closes a WinHTTP handle on every exit path (including early returns on
   // error) without goto-cleanup. HttpGet() opens up to four of these
   // (session/connect/request, plus the implicit ones WinHttp owns) and each
   // one leaks a handle if a single error path forgets to close it.
   struct WinHttpHandleGuard
   {
      HINTERNET handle = nullptr;
      WinHttpHandleGuard() = default;
      explicit WinHttpHandleGuard(HINTERNET h) : handle(h) {}
      ~WinHttpHandleGuard() { if (handle) WinHttpCloseHandle(handle); }
      WinHttpHandleGuard(const WinHttpHandleGuard&) = delete;
      WinHttpHandleGuard& operator=(const WinHttpHandleGuard&) = delete;
      operator HINTERNET() const { return handle; }
   };
}

// The real Desktop folder. OneDrive "Backup Desktop" and group-policy folder
// redirection move it out from under %USERPROFILE%, so USERPROFILE + "\\Desktop"
// can name a folder that does not exist - every default export path built
// from it then fails to open.
namespace AppPaths
{
   std::string DesktopDirWin()
   {
      PWSTR wide = nullptr;
      std::string out;
      if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, KF_FLAG_DEFAULT, nullptr, &wide)) && wide != nullptr)
         out = WinCommon::WideToUtf8(wide);
      if (wide != nullptr)
         CoTaskMemFree(wide);
      return out;
   }
}

namespace Platform
{
   std::vector<std::string> PreferredLanguages()
   {
      // Multistring of locale names ("de-DE\0en-US\0\0"), already in preference order.
      std::vector<std::string> out;
      ULONG count = 0, chars = 0;
      if (!GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, nullptr, &chars) || chars == 0)
         return out;
      std::wstring buf(chars, L'\0');
      if (!GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, buf.data(), &chars))
         return out;
      for (size_t i = 0; i < buf.size() && buf[i] != L'\0';)
      {
         const size_t len = wcslen(buf.c_str() + i);
         std::string tag;
         for (size_t k = 0; k < len; k++)
            tag.push_back(buf[i + k] < 128 ? static_cast<char>(buf[i + k]) : '?');
         out.push_back(tag);
         i += len + 1;
      }
      return out;
   }

   void PreventAppNap()
   {
      // macOS-only concern (App Nap throttling timer sources). Windows has no
      // equivalent power-throttling behavior that affects GLFW timers.
   }

   namespace
   {
      // Projector pacing clock (see Platform.h). The DXGI output of the
      // display the primary Output window is on; WaitForVBlank blocks until
      // that output's next vertical blank, whatever window owns it.
      struct DisplayRefreshClock
      {
         Microsoft::WRL::ComPtr<IDXGIOutput> output;
         HMONITOR monitor = nullptr;
         LARGE_INTEGER lastReturn{};
         bool haveLast = false;
      };
      DisplayRefreshClock gRefreshClock;

      Microsoft::WRL::ComPtr<IDXGIOutput> FindDxgiOutput(HMONITOR monitor)
      {
         Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
         if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
            return nullptr;
         Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
         for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; a++)
         {
            Microsoft::WRL::ComPtr<IDXGIOutput> output;
            for (UINT o = 0; adapter->EnumOutputs(o, &output) != DXGI_ERROR_NOT_FOUND; o++)
            {
               DXGI_OUTPUT_DESC desc{};
               if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == monitor)
                  return output;
               output.Reset();
            }
            adapter.Reset();
         }
         return nullptr;
      }
   }

   bool WaitForDisplayRefresh(int x, int y, double refreshHz, int intervals)
   {
      if (refreshHz <= 0.0 || intervals < 1)
         return false;
      // GLFW's Win32 monitor positions are virtual-screen pixels, the space
      // MonitorFromPoint takes.
      const HMONITOR monitor = MonitorFromPoint(POINT{ x + 1, y + 1 }, MONITOR_DEFAULTTONULL);
      if (monitor == nullptr)
         return false;
      DisplayRefreshClock& clock = gRefreshClock;
      if (clock.monitor != monitor || !clock.output)
      {
         clock.output = FindDxgiOutput(monitor);
         clock.monitor = monitor;
         clock.haveLast = false;
      }
      if (!clock.output)
         return false;

      // Refreshes already begun since the last return decide how many
      // blanks are still owed; late (or first call) waits for the next one.
      LARGE_INTEGER freq, now;
      QueryPerformanceFrequency(&freq);
      QueryPerformanceCounter(&now);
      int owed = 1;
      if (clock.haveLast)
      {
         const double elapsedSec = (double)(now.QuadPart - clock.lastReturn.QuadPart) / (double)freq.QuadPart;
         owed = std::max(1, intervals - (int)std::floor(elapsedSec * refreshHz));
      }
      for (int i = 0; i < owed; i++)
         if (FAILED(clock.output->WaitForVBlank()))
         {
            clock.output.Reset();
            clock.haveLast = false;
            return false;
         }
      QueryPerformanceCounter(&clock.lastReturn);
      clock.haveLast = true;
      return true;
   }

   void StopDisplayRefreshClock()
   {
      gRefreshClock.output.Reset();
      gRefreshClock.monitor = nullptr;
      gRefreshClock.haveLast = false;
   }

   double PollTrackpadMagnificationDelta()
   {
      // macOS-only gesture (NSMagnificationGestureRecognizer). Windows
      // precision touchpads have no equivalent pinch API exposed to GLFW.
      return 0.0;
   }


   double PollTrackpadRotationDelta()
   {
      // Windows precision touchpads expose no rotate gesture to GLFW.
      return 0.0;
   }

   double ProcessRssMb()
   {
      PROCESS_MEMORY_COUNTERS counters = {};
      counters.cb = sizeof(counters);
      if (!GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
         return -1.0;
      return (double)counters.WorkingSetSize / (1024.0 * 1024.0);
   }

   double ProcessFootprintMb()
   {
      // PrivateUsage is the commit charge: private bytes whether resident or
      // paged out, so trimming the working set does not hide them.
      PROCESS_MEMORY_COUNTERS_EX counters = {};
      counters.cb = sizeof(counters);
      if (!GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&counters, sizeof(counters)))
         return -1.0;
      return (double)counters.PrivateUsage / (1024.0 * 1024.0);
   }

   std::string HwModelString()
   {
      // SystemProductName under this registry key is the standard place OEMs
      // publish the model string (what msinfo32/dxdiag show) - no WMI COM
      // round trip needed for a diagnostic-only label.
      HKEY key = nullptr;
      if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\BIOS", 0,
                        KEY_READ, &key) != ERROR_SUCCESS)
         return "unknown";
      wchar_t value[256] = {};
      DWORD size = sizeof(value);
      DWORD type = 0;
      std::string result = "unknown";
      if (RegQueryValueExW(key, L"SystemProductName", nullptr, &type, (LPBYTE)value, &size) == ERROR_SUCCESS &&
          type == REG_SZ)
         result = WinCommon::WideToUtf8(value);
      RegCloseKey(key);
      return result;
   }

   std::string OpenImageDialog()
   {
      std::string err;
      return RunOpenDialog(L"Choose Image",
                           {
                              { L"Image files", L"*.png;*.jpg;*.jpeg;*.gif;*.bmp;*.tif;*.tiff;*.tga;*.webp;*.hdr;*.pic;*.ppm;*.pgm" },
                              { L"All supported", L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp" },
                           },
                           false, std::string(), err);
   }

   std::string OpenHdrDialog()
   {
      std::string err;
      return RunOpenDialog(L"Choose HDR Environment",
                           {
                              { L"HDR images", L"*.hdr;*.exr" },
                              { L"Radiance HDR", L"*.hdr" },
                              { L"OpenEXR", L"*.exr" },
                           },
                           false, std::string(), err);
   }

   std::string OpenIesDialog()
   {
      std::string err;
      return RunOpenDialog(L"Choose IES profile", { { L"IES profiles", L"*.ies" } }, false, std::string(), err);
   }

   std::string OpenModelDialog()
   {
      std::string err;
      return RunOpenDialog(L"Choose Model",
                           {
                              { L"3D models", L"*.obj;*.ply;*.stl;*.stp;*.step" },
                              { L"Wavefront OBJ", L"*.obj" },
                              { L"Stanford PLY", L"*.ply" },
                              { L"Stereolithography STL", L"*.stl" },
                              { L"STEP CAD model", L"*.stp;*.step" },
                           },
                           false, std::string(), err);
   }

   std::string OpenPatchDialog()
   {
      std::string err;
      return RunOpenDialog(L"Open Patch",
                           {
                              { L"Infinite patches", L"*.inf;*.infinite" },
                           },
                           false, std::string(), err);
   }

   std::string SavePatchDialog(const std::string& suggestedName)
   {
      std::string err;
      return RunSaveDialog(L"Save Patch",
                           {
                              { L"Infinite patch", L"*.inf" },
                           },
                           suggestedName, err);
   }

   std::string OpenDeviceDialog()
   {
      std::string err;
      return RunOpenDialog(L"Open Device",
                           {
                              { L"Field device (*.field; *.infdev)", L"*.field;*.infdev" },
                              { L"All files", L"*.*" },
                           },
                           false, std::string(), err);
   }

   std::string OpenExtensionPackDialog()
   {
      std::string err;
      return RunOpenDialog(L"Install Extension Pack",
                           {
                              { L"Extension pack (*.infpack; *.zip)", L"*.infpack;*.zip" },
                              { L"All files", L"*.*" },
                           },
                           false, std::string(), err);
   }

   std::string OpenShowSetDialog()
   {
      std::string err;
      return RunOpenDialog(L"Open Show Set",
                           {
                              { L"Show set (*.infshow)", L"*.infshow" },
                              { L"All files", L"*.*" },
                           },
                           false, std::string(), err);
   }

   std::string SaveShowSetDialog(const std::string& suggestedName)
   {
      std::string err;
      return RunSaveDialog(L"Save Show Set",
                           {
                              { L"Show set (*.infshow)", L"*.infshow" },
                           },
                           suggestedName.empty() ? "Untitled.infshow" : suggestedName, err);
   }

   std::string SaveWavDialog(const std::string& suggestedName)
   {
      std::string err;
      return RunSaveDialog(L"Export wav",
                           {
                              { L"Wave file (*.wav)", L"*.wav" },
                           },
                           suggestedName.empty() ? "sample.wav" : suggestedName, err);
   }

   std::string SaveRenderDialog(const std::string& suggestedName, bool video)
   {
      std::string err;
      if (video)
         return RunSaveDialog(L"Render Animation",
                              {
                                 { L"MP4 video (*.mp4)", L"*.mp4" },
                                 { L"QuickTime movie (*.mov)", L"*.mov" },
                              },
                              suggestedName, err);
      return RunSaveDialog(L"Render Image",
                           {
                              { L"PNG image (*.png)", L"*.png" },
                              { L"JPEG image (*.jpg)", L"*.jpg" },
                           },
                           suggestedName, err);
   }

   std::string SaveLayeredDialog(const std::string& suggestedName, const std::string& ext)
   {
      std::string err;
      const bool ora = ext == "ora";
      std::string path = RunSaveDialog(ora ? L"Export ORA" : L"Export PSD",
                                       {
                                          ora ? FilterSpec{ L"OpenRaster (*.ora)", L"*.ora" } : FilterSpec{ L"Photoshop (*.psd)", L"*.psd" },
                                       },
                                       suggestedName, err);
      const std::string dotExt = "." + ext;
      if (!path.empty() && (path.size() < dotExt.size() || path.compare(path.size() - dotExt.size(), dotExt.size(), dotExt) != 0))
         path += dotExt;
      return path;
   }

   // ---- screen colour pick (the colour picker's eyedropper) ------------------
   // Windows has no system sampler, so this is one: a cover window over every monitor (alpha 1/255, so it is
   // invisible but takes the click that would otherwise land in another app), a crosshair pointer, and a small
   // loupe window beside the pointer showing the magnified pixels and the colour's hex. Pixels come from the
   // live screen (BitBlt without CAPTUREBLT, which leaves layered windows out; both windows are also excluded
   // from capture where Windows 10 2004+ allows), so animated content picks as it is now. Both windows belong to
   // the main thread and get their messages from glfwPollEvents; the app keeps running while the pick is up.
   namespace
   {
      constexpr int kPickGrid = 11;           // magnified pixels across the loupe (odd: one centre pixel)
      constexpr int kPickCell = 9;            // one magnified pixel, at 96 dpi
      constexpr int kPickOffset = 22;         // the loupe's corner from the pointer, at 96 dpi
      constexpr int kPickReadoutH = 22;       // the swatch and hex strip under the cells, at 96 dpi
      constexpr UINT kPickTickMs = 33;        // resample under a still pointer (animated content)
      constexpr UINT_PTR kPickTimer = 1;
#ifndef WDA_EXCLUDEFROMCAPTURE
      constexpr DWORD WDA_EXCLUDEFROMCAPTURE = 0x11;
#endif

      struct WinScreenPick
      {
         HWND cover = nullptr;
         HWND loupe = nullptr;
         HWND restore = nullptr;     // the window that had the keyboard before the pick (Infinite's)
         ScreenPick state = ScreenPick::Idle;
         bool pressed = false;       // left button went down: the colour is taken, the cover closes on release
         float rgb[3] = { 0.0f, 0.0f, 0.0f };
         COLORREF cells[kPickGrid * kPickGrid] = {};
         POINT at = { 0, 0 };
      };
      WinScreenPick gPick;

      UINT PickDpi(HWND hwnd)
      {
         using GetDpiForWindowProc = UINT(WINAPI*)(HWND);
         static const GetDpiForWindowProc fn = [] {
            const HMODULE user32 = GetModuleHandleW(L"user32.dll");
            return user32 != nullptr ? (GetDpiForWindowProc)GetProcAddress(user32, "GetDpiForWindow") : nullptr;
         }();
         const UINT dpi = (fn != nullptr && hwnd != nullptr) ? fn(hwnd) : 0;
         return dpi != 0 ? dpi : 96;
      }

      int PickPx(int px96, UINT dpi) { return MulDiv(px96, (int)dpi, 96); }

      // The kPickGrid x kPickGrid screen pixels around `at`, as COLORREFs. Off-screen pixels read black.
      void PickSample()
      {
         const int r = kPickGrid / 2;
         HDC screen = GetDC(nullptr);
         HDC mem = CreateCompatibleDC(screen);
         BITMAPINFO bi = {};
         bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
         bi.bmiHeader.biWidth = kPickGrid;
         bi.bmiHeader.biHeight = -kPickGrid; // top-down rows
         bi.bmiHeader.biPlanes = 1;
         bi.bmiHeader.biBitCount = 32;
         bi.bmiHeader.biCompression = BI_RGB;
         void* bits = nullptr;
         HBITMAP dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
         if (dib != nullptr && bits != nullptr)
         {
            HGDIOBJ old = SelectObject(mem, dib);
            BitBlt(mem, 0, 0, kPickGrid, kPickGrid, screen, gPick.at.x - r, gPick.at.y - r, SRCCOPY);
            GdiFlush();
            const unsigned char* p = static_cast<const unsigned char*>(bits);
            for (int i = 0; i < kPickGrid * kPickGrid; i++)
               gPick.cells[i] = RGB(p[i * 4 + 2], p[i * 4 + 1], p[i * 4 + 0]); // BGRA
            SelectObject(mem, old);
         }
         if (dib != nullptr)
            DeleteObject(dib);
         DeleteDC(mem);
         ReleaseDC(nullptr, screen);
      }

      // Beside the pointer, below and to the right, flipped to stay on the pointer's monitor.
      void PickPlaceLoupe()
      {
         if (gPick.loupe == nullptr)
            return;
         const UINT dpi = PickDpi(gPick.loupe);
         const int w = kPickGrid * PickPx(kPickCell, dpi);
         const int h = w + PickPx(kPickReadoutH, dpi);
         const int off = PickPx(kPickOffset, dpi);
         int x = gPick.at.x + off, y = gPick.at.y + off;
         MONITORINFO mi = {};
         mi.cbSize = sizeof(mi);
         if (GetMonitorInfoW(MonitorFromPoint(gPick.at, MONITOR_DEFAULTTONEAREST), &mi))
         {
            if (x + w > mi.rcMonitor.right)
               x = gPick.at.x - off - w;
            if (y + h > mi.rcMonitor.bottom)
               y = gPick.at.y - off - h;
         }
         SetWindowPos(gPick.loupe, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
         InvalidateRect(gPick.loupe, nullptr, FALSE);
      }

      void PickUpdate()
      {
         POINT p;
         if (!GetCursorPos(&p))
            return;
         gPick.at = p;
         PickSample();
         PickPlaceLoupe();
      }

      void PickEnd(ScreenPick how)
      {
         if (gPick.state != ScreenPick::Picking)
            return;
         gPick.state = how; // first, so the messages DestroyWindow and ReleaseCapture send find the pick over
         HWND cover = gPick.cover, loupe = gPick.loupe;
         gPick.cover = gPick.loupe = nullptr;
         if (cover != nullptr)
         {
            KillTimer(cover, kPickTimer);
            if (GetCapture() == cover)
               ReleaseCapture();
            DestroyWindow(cover);
         }
         if (loupe != nullptr)
            DestroyWindow(loupe);
         if (gPick.restore != nullptr && IsWindow(gPick.restore))
            SetForegroundWindow(gPick.restore);
         gPick.restore = nullptr;
      }

      LRESULT CALLBACK PickCoverProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
      {
         switch (msg)
         {
            case WM_SETCURSOR:
               SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32515) /* IDC_CROSS */));
               return TRUE;
            case WM_MOUSEMOVE:
            case WM_TIMER:
               if (gPick.state == ScreenPick::Picking && !gPick.pressed)
                  PickUpdate();
               return 0;
            case WM_LBUTTONDOWN:
               if (gPick.state == ScreenPick::Picking)
               {
                  PickUpdate();
                  const COLORREF c = gPick.cells[(kPickGrid / 2) * kPickGrid + kPickGrid / 2];
                  gPick.rgb[0] = GetRValue(c) / 255.0f;
                  gPick.rgb[1] = GetGValue(c) / 255.0f;
                  gPick.rgb[2] = GetBValue(c) / 255.0f;
                  gPick.pressed = true; // the cover stays until the release, so the release lands nowhere
               }
               return 0;
            case WM_LBUTTONUP:
               if (gPick.pressed)
                  PickEnd(ScreenPick::Picked);
               return 0;
            case WM_RBUTTONDOWN:
            case WM_MBUTTONDOWN:
               PickEnd(ScreenPick::Cancelled);
               return 0;
            case WM_KEYDOWN:
               if (wp == VK_ESCAPE)
                  PickEnd(ScreenPick::Cancelled);
               return 0;
            case WM_ACTIVATEAPP:
               if (wp == FALSE) // Alt+Tab or another app took over: the pick is off
                  PickEnd(ScreenPick::Cancelled);
               return 0;
            case WM_CAPTURECHANGED:
               if ((HWND)lp != hwnd)
                  PickEnd(gPick.pressed ? ScreenPick::Picked : ScreenPick::Cancelled);
               return 0;
            default:
               break;
         }
         return DefWindowProcW(hwnd, msg, wp, lp);
      }

      LRESULT CALLBACK PickLoupeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
      {
         switch (msg)
         {
            case WM_NCHITTEST:
               return HTTRANSPARENT;
            case WM_ERASEBKGND:
               return 1;
            case WM_PAINT:
            {
               PAINTSTRUCT ps;
               HDC dc = BeginPaint(hwnd, &ps);
               RECT rc;
               GetClientRect(hwnd, &rc);
               const UINT dpi = PickDpi(hwnd);
               const int cell = PickPx(kPickCell, dpi);
               const int side = kPickGrid * cell;
               for (int y = 0; y < kPickGrid; y++)
                  for (int x = 0; x < kPickGrid; x++)
                  {
                     HBRUSH b = CreateSolidBrush(gPick.cells[y * kPickGrid + x]);
                     const RECT c = { x * cell, y * cell, (x + 1) * cell, (y + 1) * cell };
                     FillRect(dc, &c, b);
                     DeleteObject(b);
                  }
               // The centre pixel, framed black then white so it reads on any colour.
               const int c0 = (kPickGrid / 2) * cell;
               RECT outer = { c0 - 1, c0 - 1, c0 + cell + 1, c0 + cell + 1 };
               RECT inner = { c0, c0, c0 + cell, c0 + cell };
               FrameRect(dc, &outer, (HBRUSH)GetStockObject(BLACK_BRUSH));
               FrameRect(dc, &inner, (HBRUSH)GetStockObject(WHITE_BRUSH));
               // Readout: the centre colour's swatch and its hex.
               const COLORREF centre = gPick.cells[(kPickGrid / 2) * kPickGrid + kPickGrid / 2];
               RECT strip = { 0, side, rc.right, rc.bottom };
               FillRect(dc, &strip, (HBRUSH)GetStockObject(BLACK_BRUSH));
               const int pad = PickPx(4, dpi);
               RECT sw = { pad, side + pad, pad + (rc.bottom - side - 2 * pad), rc.bottom - pad };
               HBRUSH sb = CreateSolidBrush(centre);
               FillRect(dc, &sw, sb);
               DeleteObject(sb);
               FrameRect(dc, &sw, (HBRUSH)GetStockObject(WHITE_BRUSH));
               wchar_t hex[16];
               swprintf(hex, 16, L"#%02X%02X%02X", GetRValue(centre), GetGValue(centre), GetBValue(centre));
               SetBkMode(dc, TRANSPARENT);
               SetTextColor(dc, RGB(255, 255, 255));
               HFONT font = CreateFontW(-PickPx(12, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
               HGDIOBJ oldFont = SelectObject(dc, font);
               RECT tr = { sw.right + pad, side, rc.right - pad, rc.bottom };
               DrawTextW(dc, hex, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
               SelectObject(dc, oldFont);
               DeleteObject(font);
               FrameRect(dc, &rc, (HBRUSH)GetStockObject(GRAY_BRUSH));
               EndPaint(hwnd, &ps);
               return 0;
            }
            default:
               break;
         }
         return DefWindowProcW(hwnd, msg, wp, lp);
      }

      bool PickRegisterClasses()
      {
         static bool sDone = false, sOk = false;
         if (sDone)
            return sOk;
         sDone = true;
         const HINSTANCE inst = GetModuleHandleW(nullptr);
         WNDCLASSEXW cover = {};
         cover.cbSize = sizeof(cover);
         cover.lpfnWndProc = PickCoverProc;
         cover.hInstance = inst;
         cover.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32515) /* IDC_CROSS */);
         cover.lpszClassName = L"InfiniteColourPickCover";
         WNDCLASSEXW loupe = {};
         loupe.cbSize = sizeof(loupe);
         loupe.lpfnWndProc = PickLoupeProc;
         loupe.hInstance = inst;
         loupe.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32515) /* IDC_CROSS */);
         loupe.lpszClassName = L"InfiniteColourPickLoupe";
         sOk = RegisterClassExW(&cover) != 0 && RegisterClassExW(&loupe) != 0;
         return sOk;
      }
   }

   bool ScreenPickBegin()
   {
      if (gPick.state == ScreenPick::Picking)
         return true;
      if (!PickRegisterClasses())
      {
         gPick.state = ScreenPick::Unavailable;
         return false;
      }
      const HINSTANCE inst = GetModuleHandleW(nullptr);
      const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
      const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
      gPick.restore = GetForegroundWindow();
      gPick.cover = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"InfiniteColourPickCover", L"",
                                    WS_POPUP, vx, vy, vw, vh, nullptr, nullptr, inst, nullptr);
      gPick.loupe = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
                                    L"InfiniteColourPickLoupe", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst, nullptr);
      if (gPick.cover == nullptr || gPick.loupe == nullptr)
      {
         if (gPick.cover != nullptr)
            DestroyWindow(gPick.cover);
         if (gPick.loupe != nullptr)
            DestroyWindow(gPick.loupe);
         gPick.cover = gPick.loupe = nullptr;
         gPick.restore = nullptr;
         gPick.state = ScreenPick::Unavailable;
         return false;
      }
      SetLayeredWindowAttributes(gPick.cover, 0, 1, LWA_ALPHA);
      SetLayeredWindowAttributes(gPick.loupe, 0, 255, LWA_ALPHA);
      SetWindowDisplayAffinity(gPick.cover, WDA_EXCLUDEFROMCAPTURE); // Windows 10 2004+; older keeps the 1/255 cover
      SetWindowDisplayAffinity(gPick.loupe, WDA_EXCLUDEFROMCAPTURE);
      gPick.pressed = false;
      gPick.state = ScreenPick::Picking;
      ShowWindow(gPick.cover, SW_SHOW);
      SetForegroundWindow(gPick.cover);
      SetFocus(gPick.cover);
      SetCapture(gPick.cover);
      SetTimer(gPick.cover, kPickTimer, kPickTickMs, nullptr);
      PickUpdate();
      return true;
   }

   ScreenPick ScreenPickPoll(float rgb[3])
   {
      const ScreenPick s = gPick.state;
      if (s == ScreenPick::Picked)
         for (int i = 0; i < 3; i++)
            rgb[i] = gPick.rgb[i];
      if (s == ScreenPick::Picked || s == ScreenPick::Cancelled || s == ScreenPick::Unavailable)
         gPick.state = ScreenPick::Idle;
      return s;
   }

   void ScreenPickCancel()
   {
      PickEnd(ScreenPick::Cancelled);
      if (gPick.state == ScreenPick::Cancelled)
         gPick.state = ScreenPick::Idle;
   }

   std::string SaveDeviceDialog(const std::string& suggestedName)
   {
      std::string err;
      return RunSaveDialog(L"Save Device",
                           {
                              { L"Field device (*.field)", L"*.field" },
                              { L"All files", L"*.*" },
                           },
                           suggestedName.empty() ? "Untitled.field" : suggestedName, err);
   }

   std::string OpenVideoDialog()
   {
      std::string err;
      return RunOpenDialog(L"Choose Video",
                           {
                              { L"Video files", L"*.mp4;*.mov;*.m4v;*.avi;*.mkv;*.webm;*.wmv" },
                           },
                           false, std::string(), err);
   }

   std::string OpenAudioDialog()
   {
      std::string err;
      return RunOpenDialog(L"Choose Audio File",
                           {
                              { L"Audio files", L"*.wav;*.aif;*.aiff;*.mp3;*.flac" },
                              { L"WAV", L"*.wav" },
                              { L"AIFF", L"*.aif;*.aiff" },
                              { L"MP3", L"*.mp3" },
                              { L"FLAC", L"*.flac" },
                           },
                           false, std::string(), err);
   }

   // The common dialog's multi-select hands back an item array this helper does not read; one file a pick.
   std::vector<std::string> OpenFilesDialog(const char* title, const std::vector<std::string>& exts)
   {
      std::wstring pattern;
      for (const std::string& e : exts)
         pattern += (pattern.empty() ? L"*." : L";*.") + WinCommon::Utf8ToWide(e);
      const std::wstring wtitle = WinCommon::Utf8ToWide(title != nullptr ? title : "Attach files");
      std::string err;
      const std::string path = RunOpenDialog(wtitle.c_str(), { { L"Files Infinite opens", pattern.c_str() } }, false, std::string(), err);
      return path.empty() ? std::vector<std::string>() : std::vector<std::string>{ path };
   }

   std::string OpenMidiDialog()
   {
      std::string err;
      return RunOpenDialog(L"Choose MIDI File",
                           {
                              { L"MIDI files", L"*.mid;*.midi" },
                           },
                           false, std::string(), err);
   }

   std::string OpenFolderDialog(const char* title, const std::string& initialDir)
   {
      std::string err;
      const std::wstring wtitle = WinCommon::Utf8ToWide(title ? title : "Add sample folder");
      return RunOpenDialog(wtitle.c_str(), {}, true, initialDir, err);
   }

   std::string FontFileForFamily(const std::string& family)
   {
      // Installed fonts live in the registry by display name ("Arial (TrueType)" -> arial.ttf).
      std::string out;
      HKEY key = nullptr;
      if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts", 0, KEY_READ, &key) != ERROR_SUCCESS)
         return out;
      const std::wstring want = WinCommon::Utf8ToWide(family);
      wchar_t name[512];
      wchar_t data[MAX_PATH];
      for (DWORD i = 0;; i++)
      {
         DWORD nameLen = 512, dataLen = sizeof(data), type = 0;
         if (RegEnumValueW(key, i, name, &nameLen, nullptr, &type, (LPBYTE)data, &dataLen) != ERROR_SUCCESS)
            break;
         const std::wstring n(name, nameLen);
         if (type != REG_SZ || n.compare(0, want.size(), want) != 0 || (n.size() > want.size() && n[want.size()] != L' '))
            continue;
         std::wstring file(data);
         if (file.find(L'\\') == std::wstring::npos)
         {
            wchar_t dir[MAX_PATH];
            GetWindowsDirectoryW(dir, MAX_PATH);
            file = std::wstring(dir) + L"\\Fonts\\" + file;
         }
         out = WinCommon::WideToUtf8(file);
         break;
      }
      RegCloseKey(key);
      return out;
   }

   // GDI enumerates families only; a PostScript face name is not looked up here, so it reads as a family as before.
   bool FontFaceInstalled(const std::string&)
   {
      return false;
   }

   const std::vector<std::string>& AvailableFontFamilies()
   {
      static std::vector<std::string> sFonts;
      static bool sLoaded = false;
      if (sLoaded)
         return sFonts;
      sLoaded = true;

      HDC hdc = GetDC(nullptr);
      if (hdc != nullptr)
      {
         LOGFONTW lf {};
         lf.lfCharSet = DEFAULT_CHARSET;
         EnumFontFamiliesExW(hdc, &lf, FontEnumProc, (LPARAM)&sFonts, 0);
         ReleaseDC(nullptr, hdc);
      }

      std::sort(sFonts.begin(), sFonts.end());
      sFonts.erase(std::unique(sFonts.begin(), sFonts.end()), sFonts.end());
      if (sFonts.empty())
         sFonts.push_back("Arial");
      return sFonts;
   }

   float PairKerning(const std::string&, float, const std::string&, const std::string&) { return 0.0f; }
   bool CheckWord(const std::string&, const std::string&) { return true; }
   std::vector<std::string> SpellSuggestions(const std::string&, int, const std::string&) { return {}; }
   bool AddFontFile(const std::string& path, std::string& family)
   {
      family.clear();
      auto& fam = const_cast<std::vector<std::string>&>(AvailableFontFamilies());
      const std::wstring w = WinCommon::Utf8ToWide(path);
      if (AddFontResourceExW(w.c_str(), FR_PRIVATE, nullptr) == 0)
         return false;
      // A private font is listed to this process only: the family is whatever the list gained.
      std::vector<std::string> now;
      HDC hdc = GetDC(nullptr);
      if (hdc != nullptr)
      {
         LOGFONTW lf {};
         lf.lfCharSet = DEFAULT_CHARSET;
         EnumFontFamiliesExW(hdc, &lf, FontEnumProc, (LPARAM)&now, 0);
         ReleaseDC(nullptr, hdc);
      }
      for (const std::string& n : now)
         if (std::find(fam.begin(), fam.end(), n) == fam.end())
         {
            fam.push_back(n);
            if (family.empty())
               family = n;
         }
      std::sort(fam.begin(), fam.end());
      return !family.empty();
   }

   bool GetTextOutlines(const std::string& text, const std::string& fontName,
                        float letterSpacing, std::vector<TextContour>& outContours,
                        std::string& outError, float* outBaselineY)
   {
      if (outBaselineY != nullptr)
         *outBaselineY = 0.0f;
      outContours.clear();
      outError.clear();

      if (text.empty())
      {
         outError = "empty text";
         return false;
      }

      // Negative height = em size (per-font-unit coordinate space, which is
      // what GGO_NATIVE reports regardless of the value chosen - but a larger
      // em keeps FIXED quantization noise negligible).
      const int kEm = 4096;
      const std::wstring face = WinCommon::Utf8ToWide(fontName.empty() ? "Arial" : fontName);

      HDC hdc = GetDC(nullptr);
      HFONT font = CreateFontW(-kEm, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face.c_str());
      if (font == nullptr)
      {
         ReleaseDC(nullptr, hdc);
         outError = "could not create font";
         return false;
      }

      HGDIOBJ old = SelectObject(hdc, font);

      // UTF-16 code units of the request text.
      const std::wstring wide = WinCommon::Utf8ToWide(text);

      bool ok = true;
      float penX = 0.0f;

      // First pass: measure cap height from 'H' so the output can be
      // normalised the way the CoreGraphics version was (cap height ~ 1).
      // Identity transform. FIXED is { WORD fract; SHORT value; }, so each
      // pair below is (fract=0, value=1-or-0) - 16.16 fixed point.
      const FIXED fxIdentity = { 0, 1 };
      const FIXED fxZero = { 0, 0 };
      const MAT2 mat2 = { fxIdentity, fxZero, fxZero, fxIdentity };
      float capHeight = 0.0f;
      {
         // GGO_GLYPH_INDEX makes GDI read uChar as a GLYPH INDEX rather than a
         // character, so `L'H'` (0x48) used to measure whichever glyph sat at
         // index 72 in the font - font-dependent, in practice usually a
         // lowercase letter, i.e. roughly the x-height. Since every emitted
         // point is scaled by 1/capHeight, a capHeight ~30% low made ALL text
         // in the app render substantially too large on Windows, by a factor
         // that varied per font. The second pass below already measures real
         // characters with plain GGO_NATIVE; these two calls now agree with it.
         GLYPHMETRICS metrics {};
         const DWORD size = GetGlyphOutlineW(hdc, L'H', GGO_NATIVE,
                                             &metrics, 0, nullptr, &mat2);
         if (size > 0 && size != GDI_ERROR)
         {
            std::vector<char> buf(size);
            if (GetGlyphOutlineW(hdc, L'H', GGO_NATIVE, &metrics,
                                 size, buf.data(), &mat2) != GDI_ERROR)
            {
               // Walk just for max-y.
               const char* ptr = buf.data();
               const char* end = buf.data() + size;
               while (ptr + sizeof(TTPOLYGONHEADER) <= end)
               {
                  const TTPOLYGONHEADER* h = reinterpret_cast<const TTPOLYGONHEADER*>(ptr);
                  capHeight = std::max(capHeight, FixedToFloat(h->pfxStart.y));
                  const char* p2 = ptr + sizeof(TTPOLYGONHEADER);
                  const char* e2 = ptr + h->cb;
                  while (p2 + sizeof(TTPOLYCURVE) <= e2)
                  {
                     const TTPOLYCURVE* c = reinterpret_cast<const TTPOLYCURVE*>(p2);
                     for (WORD i = 0; i < c->cpfx; i++)
                        capHeight = std::max(capHeight, FixedToFloat(c->apfx[i].y));
                     p2 += offsetof(TTPOLYCURVE, apfx) + (size_t)c->cpfx * sizeof(POINTFX);
                  }
                  ptr += h->cb;
               }
            }
         }
      }
      if (capHeight <= 0.0f)
         capHeight = (float)kEm * 0.7f; // sane fallback

      const float scale = 1.0f / capHeight;

      for (size_t i = 0; i < wide.size() && ok; i++)
      {
         const wchar_t wc = wide[i];
         if (wc == L'\r' || wc == L'\n')
            continue; // single-line outlines only, same as the CoreText path

         GLYPHMETRICS metrics {};
         DWORD size = GetGlyphOutlineW(hdc, wc, GGO_NATIVE, &metrics, 0, nullptr, &mat2);
         if (size == 0 || size == GDI_ERROR)
         {
            penX += (float)kEm * 0.3f; // advance placeholder for unmapped chars
            continue;
         }

         std::vector<char> buf(size);
         if (GetGlyphOutlineW(hdc, wc, GGO_NATIVE, &metrics, size, buf.data(), &mat2) == GDI_ERROR)
         {
            ok = false;
            outError = "GetGlyphOutline failed";
            break;
         }

         const char* ptr = buf.data();
         const char* end = buf.data() + size;
         while (ptr + sizeof(TTPOLYGONHEADER) <= end)
         {
            const TTPOLYGONHEADER* header = reinterpret_cast<const TTPOLYGONHEADER*>(ptr);
            outContours.push_back(TextContour());

            // Flatten with pen offset applied manually.
            const char* p2 = reinterpret_cast<const char*>(header) + sizeof(TTPOLYGONHEADER);
            const char* e2 = reinterpret_cast<const char*>(header) + header->cb;
            float curX = FixedToFloat(header->pfxStart.x) + penX;
            float curY = FixedToFloat(header->pfxStart.y);
            outContours.back().points.push_back(curX * scale);
            outContours.back().points.push_back(curY * scale);

            while (p2 < e2)
            {
               const TTPOLYCURVE* curve = reinterpret_cast<const TTPOLYCURVE*>(p2);
               const POINTFX* pts = curve->apfx;
               const WORD count = curve->cpfx;

               if (curve->wType == TT_PRIM_LINE)
               {
                  for (WORD k = 0; k < count; k++)
                  {
                     curX = FixedToFloat(pts[k].x) + penX;
                     curY = FixedToFloat(pts[k].y);
                     outContours.back().points.push_back(curX * scale);
                     outContours.back().points.push_back(curY * scale);
                  }
               }
               else if (curve->wType == TT_PRIM_QSPLINE)
               {
                  for (WORD k = 0; k + 1 < count; k++)
                  {
                     const float cx = FixedToFloat(pts[k].x) + penX;
                     const float cy = FixedToFloat(pts[k].y);
                     const bool lastSeg = (k + 2 == count);
                     const float ex = lastSeg ? FixedToFloat(pts[k + 1].x) + penX
                                              : 0.5f * (FixedToFloat(pts[k + 1].x) + FixedToFloat(pts[k + 2].x)) + penX;
                     const float ey = lastSeg ? FixedToFloat(pts[k + 1].y)
                                              : 0.5f * (FixedToFloat(pts[k + 1].y) + FixedToFloat(pts[k + 2].y));

                     const float polyLen =
                        std::sqrt((cx - curX) * (cx - curX) + (cy - curY) * (cy - curY)) +
                        std::sqrt((ex - cx) * (ex - cx) + (ey - cy) * (ey - cy));
                     const int steps = std::clamp((int)(polyLen * 0.25f * scale), 2, 24);
                     // t must reach exactly 1.0 at s == steps, otherwise every
                     // sub-segment stops short of its own on-curve endpoint and
                     // jumps to the next segment's first sample, leaving a small
                     // notch at every on-curve point of every quadratic outline.
                     for (int s = 1; s <= steps; s++)
                     {
                        const float t = (float)s / (float)steps;
                        const float mt = 1.0f - t;
                        outContours.back().points.push_back(
                           (mt * mt * curX + 2.0f * mt * t * cx + t * t * ex) * scale);
                        outContours.back().points.push_back(
                           (mt * mt * curY + 2.0f * mt * t * cy + t * t * ey) * scale);
                     }
                     curX = ex;
                     curY = ey;
                  }
                  curX = FixedToFloat(pts[count - 1].x) + penX;
                  curY = FixedToFloat(pts[count - 1].y);
                  outContours.back().points.push_back(curX * scale);
                  outContours.back().points.push_back(curY * scale);
               }

               p2 += offsetof(TTPOLYCURVE, apfx) + (size_t)curve->cpfx * sizeof(POINTFX);
            }

            ptr += header->cb;
         }

         // Advance is scaled by 1/capHeight downstream, so a spacing term added
         // in em units came out as letterSpacing * (kEm / capHeight) - roughly a
         // 1.4x overshoot versus the macOS path. Contribute it in cap-height
         // units so it survives that division as letterSpacing * 1.0.
         penX += (float)(metrics.gmCellIncX) + letterSpacing * capHeight;
      }

      SelectObject(hdc, old);
      DeleteObject(font);
      ReleaseDC(nullptr, hdc);

      return ok && !outContours.empty();
   }

   // ---- executable paths --------------------------------------------------

   std::string ExecutablePath()
   {
      wchar_t path[MAX_PATH];
      const DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
      if (len == 0 || len >= MAX_PATH)
         return {};
      return WinCommon::WideToUtf8(std::wstring(path, len));
   }

   std::string ScannerExecutablePath()
   {
      // Lives next to the app executable when built with INFINITE_ENABLE_VST3.
      const std::string exe = ExecutablePath();
      const size_t slash = exe.find_last_of("/\\");
      return slash == std::string::npos ? std::string() : exe.substr(0, slash + 1) + "infinite-vst3-scanner.exe";
   }

   void SuppressAppUIForHeadlessProcess()
   {
      // macOS-only Dock-icon dance; a hidden GLFW window already has no
      // taskbar presence on Windows, and the scan child is a console-less
      // process with no window station presence of its own.
   }

   void AllowPluginEngineWindows()
   {
      // Nothing to change: a hidden GLFW window shows and takes focus as soon as it is shown.
   }

   void AttachConsoleForHeadless()
   {
      // Infinite.exe is a GUI-subsystem binary, so a launch from cmd or
      // PowerShell has no stdout. Attach to the parent's console, but only
      // when stdout is not already a file or pipe the caller redirected (a
      // script capturing the JSON line must keep getting it there). Note the
      // shell does not wait for a GUI-subsystem exe, so the exit code is only
      // reliable under `start /wait` or from a script that waits on the process.
      const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
      if (out != nullptr && out != INVALID_HANDLE_VALUE)
         return;
      if (!AttachConsole(ATTACH_PARENT_PROCESS))
         return;
      FILE* f = nullptr;
      freopen_s(&f, "CONOUT$", "w", stdout);
      freopen_s(&f, "CONOUT$", "w", stderr);
   }

   // ---- background removal ------------------------------------------------
   //
   // Windows has no inbox equivalent to Vision, so this runs u2netp (a small
   // U^2-Net salient-object model, see assets/models/NOTICE.txt) through ONNX
   // Runtime with the DirectML execution provider - GPU-accelerated on any
   // DX12 GPU, with ORT's own CPU EP as the automatic fallback if DML
   // registration or execution fails. Person mode maps to the same model:
   // u2netp is a general salient-object detector, not a person-only model,
   // but a dedicated Windows person-segmentation model is more machinery than
   // this feature is worth - see RemoveBgNode's mode names for how this is
   // surfaced to the user.

   void DirectMLProviderHook(void* sessionOptionsPtr, bool& outUsedGpuEp)
   {
      auto* options = static_cast<Ort::SessionOptions*>(sessionOptionsPtr);
      options->SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
      options->DisableMemPattern();
      Ort::ThrowOnError(OrtSessionOptionsAppendExecutionProvider_DML(*options, 0));
      outUsedGpuEp = true;
   }

   std::string MattingModelPath()
   {
      const std::string exe = ExecutablePath();
      const size_t slash = exe.find_last_of("/\\");
      if (slash == std::string::npos)
         return {};
      return exe.substr(0, slash + 1) + "assets\\models\\u2netp.onnx";
   }

   bool SubjectMask(const std::vector<unsigned char>& rgbaPixels, int width, int height,
                    MattingMode mode, std::vector<unsigned char>& outMask,
                    std::string& outError)
   {
      static std::once_flag hookOnce;
      std::call_once(hookOnce, [] {
         OrtMatting::SetProviderHook(DirectMLProviderHook);
      });
      return OrtMatting::SubjectMask(MattingModelPath(), rgbaPixels, width, height, mode, outMask, outError);
   }

   std::string MattingBackend()
   {
      return OrtMatting::MattingBackend();
   }

   const std::vector<std::string>& MattingModeNames()
   {
      return OrtMatting::MattingModeNames();
   }

   // ---- audio synthesis spike (throwaway feasibility probe) ---------------

   bool AudioSpikeStart(std::string&)
   {
      return false; // P0 throwaway, never wired into the product UI
   }

   void AudioSpikeStop() {}

   AudioSpikeStats AudioSpikeGetStats()
   {
      return {};
   }

   // ---- device change recovery --------------------------------------------

   bool AudioWillSleep()
   {
      return false; // NSWorkspace sleep notifications are macOS-only
   }

   bool AudioDidWake()
   {
      return false;
   }

   // ---- Syphon inter-app video sharing ------------------------------------

   // The real implementation (backed by Spout2) lives in
   // PlatformWinSyphon.cpp, not here: it needs SpoutGL's headers, which pull
   // in DirectX11 and the legacy <GL/gl.h>, and this file is also compiled
   // into the infinite-vst3-scanner helper target, which has no GL/DX
   // context and must stay a lightweight console-only process. Splitting
   // the Syphon/Spout code into its own translation unit - added to
   // WIN32_SOURCES for the main Infinite target only - keeps the scanner
   // build untouched by it.

   // ---- Finder document opening ------------------------------------------

   void InitDocumentHandlingPreGlfw()
   {
      // Explicit AppUserModelID ensures Windows Taskbar groups windows under
      // the Infinite application and displays the correct pinned taskbar icon.
      SetCurrentProcessExplicitAppUserModelID(L"Infinite.Synthesizer");
   }
   void InitDocumentHandlingPostGlfw() {}

   bool ForwardOpenToRunningInstance(const std::string& patchPath)
   {
      const std::string dir = AppPaths::AppSupportDir();
      if (dir.empty())
         return true;
      if (SingleInstance::BecomePrimary(dir))
         return true;
      if (patchPath.empty())
         return true; // nothing to hand over: run as a second instance, as before
      return !SingleInstance::Forward(dir, patchPath);
   }

   bool PollPendingOpenFile(std::string& outPath)
   {
      // A second launch with a patch path (double-click on a .inf, "Open with")
      // leaves it in the spool for this primary instance; see SingleInstance.h.
      // Drag-and-drop onto the window goes through glfwSetDropCallback.
      static auto sLast = std::chrono::steady_clock::time_point();
      const auto now = std::chrono::steady_clock::now();
      if (now - sLast < std::chrono::milliseconds(250))
         return false;
      sLast = now;
      static const std::string sDir = AppPaths::AppSupportDir();
      return !sDir.empty() && SingleInstance::Poll(sDir, outPath);
   }

   // ---- networking (update checker) ----------------------------------------

   void OpenExternalUrl(const std::string& url)
   {
      if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0)
         return;

      const std::wstring wideUrl = WinCommon::Utf8ToWide(url);
      ShellExecuteW(nullptr, L"open", wideUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
   }

   std::vector<std::string> ClipboardFiles()
   {
      std::vector<std::string> out;
      if (!IsClipboardFormatAvailable(CF_HDROP) || !OpenClipboard(nullptr))
         return out;
      if (HANDLE h = GetClipboardData(CF_HDROP))
         if (HDROP drop = (HDROP)GlobalLock(h))
         {
            const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < n; i++)
            {
               std::wstring w(DragQueryFileW(drop, i, nullptr, 0) + 1, L'\0');
               w.resize(DragQueryFileW(drop, i, w.data(), (UINT)w.size()));
               out.push_back(WinCommon::WideToUtf8(w));
            }
            GlobalUnlock(h);
         }
      CloseClipboard();
      return out;
   }

   bool SetClipboardImage(const std::vector<unsigned char>& png, const std::vector<unsigned char>& rgba, int w, int h)
   {
      if (!OpenClipboard(nullptr))
         return false;
      EmptyClipboard();
      bool any = false;
      // "PNG" keeps alpha for apps that read it; CF_DIB (32-bit, top-down) for the rest.
      if (!png.empty())
         if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, png.size()))
         {
            std::memcpy(GlobalLock(g), png.data(), png.size());
            GlobalUnlock(g);
            if (SetClipboardData(RegisterClipboardFormatW(L"PNG"), g) != nullptr)
               any = true;
            else
               GlobalFree(g);
         }
      if (w > 0 && h > 0 && rgba.size() >= (size_t)w * h * 4)
      {
         const size_t bytes = sizeof(BITMAPINFOHEADER) + (size_t)w * h * 4;
         if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, bytes))
         {
            unsigned char* p = (unsigned char*)GlobalLock(g);
            BITMAPINFOHEADER bi = {};
            bi.biSize = sizeof(bi);
            bi.biWidth = w;
            bi.biHeight = -h;
            bi.biPlanes = 1;
            bi.biBitCount = 32;
            bi.biCompression = BI_RGB;
            std::memcpy(p, &bi, sizeof(bi));
            unsigned char* d = p + sizeof(bi);
            for (size_t i = 0; i < (size_t)w * h; i++)
               d[i * 4] = rgba[i * 4 + 2], d[i * 4 + 1] = rgba[i * 4 + 1], d[i * 4 + 2] = rgba[i * 4], d[i * 4 + 3] = rgba[i * 4 + 3];
            GlobalUnlock(g);
            if (SetClipboardData(CF_DIB, g) != nullptr)
               any = true;
            else
               GlobalFree(g);
         }
      }
      CloseClipboard();
      return any;
   }

   uint64_t ClipboardChangeCount()
   {
      // 0 means the call failed (no window station access); +1 would hide that, so 0 stays "not known".
      return (uint64_t)GetClipboardSequenceNumber();
   }

   bool ClipboardImage(std::vector<unsigned char>& outPng, std::vector<unsigned char>& outRgba, int& outW, int& outH)
   {
      outPng.clear(), outRgba.clear(), outW = outH = 0;
      if (!OpenClipboard(nullptr))
         return false;
      // Browsers and most editors put a "PNG" stream next to the bitmap: it keeps alpha, so it wins.
      const UINT pngFormat = RegisterClipboardFormatW(L"PNG");
      if (HANDLE h = IsClipboardFormatAvailable(pngFormat) ? GetClipboardData(pngFormat) : nullptr)
         if (const unsigned char* p = (const unsigned char*)GlobalLock(h))
         {
            outPng.assign(p, p + GlobalSize(h));
            GlobalUnlock(h);
         }
      if (outPng.empty())
         if (HANDLE h = IsClipboardFormatAvailable(CF_DIB) ? GetClipboardData(CF_DIB) : nullptr)
            if (const unsigned char* p = (const unsigned char*)GlobalLock(h))
            {
               const BITMAPINFOHEADER* bi = (const BITMAPINFOHEADER*)p;
               const int w = bi->biWidth, hgt = std::abs(bi->biHeight);
               const bool bottomUp = bi->biHeight > 0;
               const int bpp = bi->biBitCount;
               if (w > 0 && hgt > 0 && (bpp == 24 || bpp == 32) && (bi->biCompression == BI_RGB || bi->biCompression == BI_BITFIELDS))
               {
                  size_t offset = bi->biSize + (bi->biCompression == BI_BITFIELDS && bi->biSize == sizeof(BITMAPINFOHEADER) ? 12 : 0);
                  offset += (size_t)bi->biClrUsed * 4;
                  const unsigned char* px = p + offset;
                  const size_t stride = ((size_t)w * bpp / 8 + 3) & ~(size_t)3;
                  if (offset + stride * hgt <= GlobalSize(h))
                  {
                     outRgba.resize((size_t)w * hgt * 4);
                     bool anyAlpha = false;
                     for (int y = 0; y < hgt; y++)
                     {
                        const unsigned char* row = px + stride * (bottomUp ? hgt - 1 - y : y);
                        for (int x = 0; x < w; x++)
                        {
                           const unsigned char* s = row + (size_t)x * (bpp / 8);
                           unsigned char* d = &outRgba[((size_t)y * w + x) * 4];
                           d[0] = s[2], d[1] = s[1], d[2] = s[0], d[3] = bpp == 32 ? s[3] : 255;
                           anyAlpha = anyAlpha || d[3] != 0;
                        }
                     }
                     if (!anyAlpha)  // a 32-bit bitmap with an unused alpha byte
                        for (size_t i = 3; i < outRgba.size(); i += 4)
                           outRgba[i] = 255;
                     outW = w, outH = hgt;
                  }
               }
               GlobalUnlock(h);
            }
      CloseClipboard();
      return !outPng.empty() || !outRgba.empty();
   }

   void RevealInFileManager(const std::string& path)
   {
      if (path.empty())
         return;
      std::wstring widePath = WinCommon::Utf8ToWide(path);
      // Explorer's /select, verb only understands backslashes: handed
      // "C:/Users/x/out.mp4" it silently opens Documents instead of selecting
      // anything. The render queue builds its paths with '/' on both
      // platforms (one AppPaths join, one format string), so the separator
      // swap belongs here rather than at every call site.
      std::replace(widePath.begin(), widePath.end(), L'/', L'\\');
      // GetFileAttributes rather than a stat: the path is wide here, and a
      // missing file must be dropped rather than opening an empty Explorer
      // window on the user's home folder.
      const DWORD attrs = GetFileAttributesW(widePath.c_str());
      if (attrs == INVALID_FILE_ATTRIBUTES)
         return;
      // /select, is the Explorer verb that opens the containing folder with
      // the file highlighted - the twin of macOS's
      // activateFileViewerSelectingURLs. The path is quoted because it can
      // contain spaces and commas, and "explorer.exe" is launched rather than
      // the file itself so a reveal can never execute the export.
      const std::wstring args = L"/select,\"" + widePath + L"\"";
      ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
   }

   void OpenMediaInDefaultApp(const std::string& path)
   {
      if (!IsPlayableMediaPath(path))
         return;
      std::wstring widePath = WinCommon::Utf8ToWide(path);
      std::replace(widePath.begin(), widePath.end(), L'/', L'\\');
      if (GetFileAttributesW(widePath.c_str()) == INVALID_FILE_ATTRIBUTES)
         return;
      ShellExecuteW(nullptr, L"open", widePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
   }

   // ---- patch opener --------------------------------------------------------
   // Only .infinite: .inf is Windows' own driver-setup type, and claiming it would break right-click > Install.

   static std::wstring FileNameOf(const std::wstring& path)
   {
      const size_t slash = path.find_last_of(L"\\/");
      return slash == std::wstring::npos ? path : path.substr(slash + 1);
   }

   static std::string ExeVersion(const std::wstring& exe)
   {
      DWORD handle = 0;
      const DWORD size = GetFileVersionInfoSizeW(exe.c_str(), &handle);
      if (size == 0)
         return {};
      std::vector<unsigned char> block(size);
      if (!GetFileVersionInfoW(exe.c_str(), 0, size, block.data()))
         return {};
      VS_FIXEDFILEINFO* info = nullptr;
      UINT len = 0;
      if (!VerQueryValueW(block.data(), L"\\", (void**)&info, &len) || info == nullptr)
         return {};
      return std::to_string(HIWORD(info->dwFileVersionMS)) + "." + std::to_string(LOWORD(info->dwFileVersionMS)) + "." +
             std::to_string(HIWORD(info->dwFileVersionLS));
   }

   bool QueryPatchOpener(PatchOpener& out)
   {
      out = PatchOpener();
      const std::wstring self = WinCommon::Utf8ToWide(ExecutablePath());
      if (self.empty())
         return false;
      out.self = WinCommon::WideToUtf8(self);
      // Run straight out of a zip, Explorer extracts to %TEMP% and deletes it again - not a place to register.
      out.selfTemporary = StrStrIW(self.c_str(), L"\\AppData\\Local\\Temp\\") != nullptr;
      wchar_t exe[MAX_PATH * 2] = {};
      DWORD len = (DWORD)(sizeof(exe) / sizeof(exe[0]));
      if (FAILED(AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN, ASSOCSTR_EXECUTABLE, L".inf", L"open", exe, &len)))
         return true;   // nothing registered
      const std::wstring opener(exe);
      out.opener = WinCommon::WideToUtf8(opener);
      out.isSelf = _wcsicmp(opener.c_str(), self.c_str()) == 0;
      out.otherApp = _wcsicmp(FileNameOf(opener).c_str(), FileNameOf(self).c_str()) != 0;
      out.version = ExeVersion(opener);
      return true;
   }

   static bool SetUserKey(const std::wstring& subKey, const std::wstring& value)
   {
      HKEY key = nullptr;
      if (RegCreateKeyExW(HKEY_CURRENT_USER, (L"Software\\Classes\\" + subKey).c_str(), 0, nullptr, 0, KEY_SET_VALUE,
                          nullptr, &key, nullptr) != ERROR_SUCCESS)
         return false;
      const LONG r = RegSetValueExW(key, nullptr, 0, REG_SZ, (const BYTE*)value.c_str(),
                                    (DWORD)((value.size() + 1) * sizeof(wchar_t)));
      RegCloseKey(key);
      return r == ERROR_SUCCESS;
   }

   bool MakeThisCopyPatchOpener(const PatchOpener& current, std::string& outError)
   {
      outError.clear();
      if (current.self.empty() || current.selfTemporary)
      {
         outError = "This copy is running from inside a zip. Extract it to a folder first.";
         return false;
      }
      // Per user, no admin prompt: HKCU\Software\Classes overrides HKLM for this account only.
      const std::wstring exe = WinCommon::Utf8ToWide(current.self);
      const bool ok = SetUserKey(L".inf", L"Infinite.Patch") && SetUserKey(L".infinite", L"Infinite.Patch") &&
                      SetUserKey(L"Infinite.Patch", L"Infinite patch") &&
                      SetUserKey(L"Infinite.Patch\\DefaultIcon", L"\"" + exe + L"\",0") &&
                      SetUserKey(L"Infinite.Patch\\shell\\open\\command", L"\"" + exe + L"\" \"%1\"");
      SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
      if (!ok)
      {
         outError = "Windows refused to write the file type for this account.";
         return false;
      }
      PatchOpener after;
      if (!QueryPatchOpener(after) || !after.isSelf)
      {
         // UserChoice (an "Always use this app" pick) is hash-protected and outranks the ProgId on purpose.
         outError = "Windows keeps your own choice for .inf files. Right-click a patch > Open with > "
                    "Choose another app > this Infinite.exe > Always.";
         return false;
      }
      return true;
   }

   // ---- in-place update -----------------------------------------------------

   static std::wstring sStagedUpdate;   // unpacked folder holding the new Infinite.exe, set by PrepareSelfUpdate

   static std::wstring ExeDir()
   {
      const std::wstring self = WinCommon::Utf8ToWide(ExecutablePath());
      const size_t slash = self.find_last_of(L"\\/");
      return slash == std::wstring::npos ? std::wstring() : self.substr(0, slash);
   }

   void CancelSelfUpdate(bool) {}   // staging here reads one version resource, no tool to stop

   bool LockSelfUpdate()
   {
      static HANDLE lock = INVALID_HANDLE_VALUE;
      if (lock != INVALID_HANDLE_VALUE)
         return true;
      const std::string dir = AppPaths::AppSupportDir();
      AppPaths::EnsureDir(dir);
      // No sharing: a second Infinite cannot open it until this one exits.
      lock = CreateFileW(WinCommon::Utf8ToWide(dir + "/update.lock").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
      return lock != INVALID_HANDLE_VALUE;
   }

   bool CanApplyUpdateOnQuit() { return false; }   // the swap copies file by file: only with "Restart to update"

   bool CanSelfUpdate(std::string& whyNot)
   {
      whyNot.clear();
      const std::wstring dir = ExeDir();
      if (dir.empty())
         whyNot = "Could not find where Infinite is installed.";
      else if (StrStrIW(dir.c_str(), L"\\AppData\\Local\\Temp\\") != nullptr)
         whyNot = "This copy is running from inside a zip. Extract it to a folder first.";
      else
      {
         // Write access is the only reliable test (ACLs, Program Files, OneDrive): create and delete a probe file.
         const std::wstring probe = dir + L"\\.infinite-write-probe";
         HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
         if (h == INVALID_HANDLE_VALUE)
            whyNot = "This account can't write to the folder Infinite is in.";
         else
            CloseHandle(h);
      }
      return whyNot.empty();
   }

   bool PrepareSelfUpdate(const std::string& payload, const std::string& version, std::string& outError)
   {
      outError.clear();
      sStagedUpdate.clear();
      if (!CanSelfUpdate(outError))
         return false;
      const std::wstring dir = WinCommon::Utf8ToWide(payload);
      const std::string got = ExeVersion(dir + L"\\Infinite.exe");
      if (got.empty())
      {
         outError = "The download has no Infinite.exe.";
         return false;
      }
      if (got != version)
      {
         outError = "The download is not Infinite " + version + ".";
         return false;
      }
      sStagedUpdate = dir;
      return true;
   }

   static std::wstring Base64Utf16(const std::wstring& text)
   {
      static const char* abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
      const unsigned char* b = reinterpret_cast<const unsigned char*>(text.data());
      const size_t n = text.size() * sizeof(wchar_t);
      std::wstring out;
      for (size_t i = 0; i < n; i += 3)
      {
         const unsigned v = (unsigned)b[i] << 16 | (i + 1 < n ? (unsigned)b[i + 1] << 8 : 0u) | (i + 2 < n ? b[i + 2] : 0u);
         out += (wchar_t)abc[(v >> 18) & 63];
         out += (wchar_t)abc[(v >> 12) & 63];
         out += i + 1 < n ? (wchar_t)abc[(v >> 6) & 63] : L'=';
         out += i + 2 < n ? (wchar_t)abc[v & 63] : L'=';
      }
      return out;
   }

   static std::wstring PsQuote(const std::wstring& s)
   {
      std::wstring out = L"'";
      for (wchar_t c : s)
         out += (c == L'\'') ? std::wstring(L"''") : std::wstring(1, c);
      return out + L"'";
   }

   bool LaunchSelfUpdateHelper(bool relaunch, std::string& outError)
   {
      outError.clear();
      if (sStagedUpdate.empty())
      {
         outError = "No update is ready.";
         return false;
      }
      const std::wstring dst = ExeDir();
      // Waits for this process, keeps a copy of the current folder, mirrors the new files over it with robocopy
      // (retries while antivirus or Explorer still holds a DLL), puts the old files back if that fails, then
      // relaunches. -EncodedCommand sidesteps every quoting rule between CreateProcess and PowerShell.
      const std::wstring script =
         L"$p=" + std::to_wstring(GetCurrentProcessId()) + L"; $src=" + PsQuote(sStagedUpdate) + L"; $dst=" +
         PsQuote(dst) + L"; $old=" + PsQuote(dst + L".old") + L"; $exe=" + PsQuote(dst + L"\\Infinite.exe") + L"\n"
         L"Wait-Process -Id $p -ErrorAction SilentlyContinue\n"
         L"robocopy $dst $old /E /R:2 /W:1 /NFL /NDL /NJH /NJS /NP | Out-Null\n"
         L"$backed = $LASTEXITCODE -lt 8\n"
         L"robocopy $src $dst /E /R:20 /W:1 /NFL /NDL /NJH /NJS /NP | Out-Null\n"
         L"if ($LASTEXITCODE -ge 8) { if ($backed) { robocopy $old $dst /E /R:20 /W:1 /NFL /NDL /NJH /NJS /NP | Out-Null } }\n"
         L"else { Remove-Item -LiteralPath $src -Recurse -Force -ErrorAction SilentlyContinue }\n"
         L"Remove-Item -LiteralPath $old -Recurse -Force -ErrorAction SilentlyContinue\n" +
         std::wstring(relaunch ? L"Start-Process -FilePath $exe\n" : L"");
      std::wstring cmd = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden "
                         L"-EncodedCommand " + Base64Utf16(script);
      STARTUPINFOW si = {};
      si.cb = sizeof(si);
      PROCESS_INFORMATION pi = {};
      if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP,
                          nullptr, nullptr, &si, &pi))
      {
         outError = "Could not start the update helper.";
         return false;
      }
      CloseHandle(pi.hThread);
      CloseHandle(pi.hProcess);
      return true;
   }

   bool HttpGet(const std::string& url, const std::string& userAgent,
                std::string& outBody, std::string& outError,
                int timeoutSeconds)
   {
      outBody.clear();
      outError.clear();

      const bool isHttps = url.rfind("https://", 0) == 0;
      if (!isHttps && url.rfind("http://", 0) != 0)
      {
         outError = "url must be http(s)";
         return false;
      }

      URL_COMPONENTS parts;
      ZeroMemory(&parts, sizeof(parts));
      parts.dwStructSize = sizeof(parts);
      wchar_t hostBuf[256] = {};
      wchar_t pathBuf[2048] = {};
      parts.lpszHostName = hostBuf;
      parts.dwHostNameLength = (DWORD)(sizeof(hostBuf) / sizeof(hostBuf[0]));
      parts.lpszUrlPath = pathBuf;
      parts.dwUrlPathLength = (DWORD)(sizeof(pathBuf) / sizeof(pathBuf[0]));

      const std::wstring wideUrl = WinCommon::Utf8ToWide(url);
      if (!WinHttpCrackUrl(wideUrl.c_str(), 0, 0, &parts))
      {
         outError = "malformed url";
         return false;
      }

      WinHttpHandleGuard session(WinHttpOpen(WinCommon::Utf8ToWide(userAgent).c_str(),
         WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
      if (!session.handle)
      {
         outError = "WinHttpOpen failed";
         return false;
      }

      const int timeoutMs = timeoutSeconds * 1000;
      WinHttpSetTimeouts(session, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

      WinHttpHandleGuard connect(WinHttpConnect(session, parts.lpszHostName, parts.nPort, 0));
      if (!connect.handle)
      {
         outError = "WinHttpConnect failed";
         return false;
      }

      WinHttpHandleGuard request(WinHttpOpenRequest(connect, L"GET", parts.lpszUrlPath,
         nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
         isHttps ? WINHTTP_FLAG_SECURE : 0));
      if (!request.handle)
      {
         outError = "WinHttpOpenRequest failed";
         return false;
      }

      if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
             WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
          !WinHttpReceiveResponse(request, nullptr))
      {
         outError = "request failed (network or TLS error)";
         return false;
      }

      DWORD statusCode = 0;
      DWORD statusSize = sizeof(statusCode);
      WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
         WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
      if (statusCode < 200 || statusCode >= 300)
      {
         outError = "http status " + std::to_string((long)statusCode);
         return false;
      }

      static constexpr size_t kMaxBodyBytes = 1 * 1024 * 1024;
      std::string body;
      for (;;)
      {
         DWORD available = 0;
         if (!WinHttpQueryDataAvailable(request, &available))
         {
            outError = "WinHttpQueryDataAvailable failed";
            return false;
         }
         if (available == 0)
            break;

         if (body.size() + available > kMaxBodyBytes)
         {
            outError = "response exceeded size cap";
            return false;
         }

         size_t oldSize = body.size();
         body.resize(oldSize + available);
         DWORD read = 0;
         if (!WinHttpReadData(request, &body[oldSize], available, &read))
         {
            outError = "WinHttpReadData failed";
            return false;
         }
         body.resize(oldSize + read);
         if (read == 0)
            break;
      }

      outBody = std::move(body);
      return true;
   }

   bool HttpDownload(const std::string& url, const std::string& userAgent,
                     const std::string& destPath, const HttpProgress& progress,
                     std::string& outError, int timeoutSeconds)
   {
      outError.clear();
      const bool isHttps = url.rfind("https://", 0) == 0;
      if (!isHttps && url.rfind("http://", 0) != 0)
      {
         outError = "url must be http(s)";
         return false;
      }

      URL_COMPONENTS parts;
      ZeroMemory(&parts, sizeof(parts));
      parts.dwStructSize = sizeof(parts);
      wchar_t hostBuf[256] = {};
      wchar_t pathBuf[2048] = {};
      parts.lpszHostName = hostBuf;
      parts.dwHostNameLength = (DWORD)(sizeof(hostBuf) / sizeof(hostBuf[0]));
      parts.lpszUrlPath = pathBuf;
      parts.dwUrlPathLength = (DWORD)(sizeof(pathBuf) / sizeof(pathBuf[0]));
      const std::wstring wideUrl = WinCommon::Utf8ToWide(url);
      if (!WinHttpCrackUrl(wideUrl.c_str(), 0, 0, &parts))
      {
         outError = "malformed url";
         return false;
      }

      WinHttpHandleGuard session(WinHttpOpen(WinCommon::Utf8ToWide(userAgent).c_str(),
         WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
      if (!session.handle)
      {
         outError = "WinHttpOpen failed";
         return false;
      }
      const int perOpMs = 30 * 1000; // stall timeout per operation; timeoutSeconds bounds the whole transfer
      WinHttpSetTimeouts(session, perOpMs, perOpMs, perOpMs, perOpMs);

      WinHttpHandleGuard connect(WinHttpConnect(session, parts.lpszHostName, parts.nPort, 0));
      if (!connect.handle)
      {
         outError = "WinHttpConnect failed";
         return false;
      }
      WinHttpHandleGuard request(WinHttpOpenRequest(connect, L"GET", parts.lpszUrlPath,
         nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
         isHttps ? WINHTTP_FLAG_SECURE : 0));
      if (!request.handle)
      {
         outError = "WinHttpOpenRequest failed";
         return false;
      }
      if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
             WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
          !WinHttpReceiveResponse(request, nullptr))
      {
         outError = "request failed (network or TLS error)";
         return false;
      }
      DWORD statusCode = 0;
      DWORD statusSize = sizeof(statusCode);
      WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
         WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
      if (statusCode < 200 || statusCode >= 300)
      {
         outError = "http status " + std::to_string((long)statusCode);
         return false;
      }
      DWORD lenHeader = 0;
      DWORD lenSize = sizeof(lenHeader);
      uint64_t total = 0;
      if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
             WINHTTP_HEADER_NAME_BY_INDEX, &lenHeader, &lenSize, WINHTTP_NO_HEADER_INDEX))
         total = lenHeader;

      FILE* f = _wfopen(WinCommon::Utf8ToWide(destPath).c_str(), L"wb");
      if (!f)
      {
         outError = "cannot write the download";
         return false;
      }
      const auto started = std::chrono::steady_clock::now();
      uint64_t done = 0;
      std::vector<char> buf(64 * 1024);
      bool ok = true;
      for (;;)
      {
         DWORD read = 0;
         if (!WinHttpReadData(request, buf.data(), (DWORD)buf.size(), &read))
         {
            outError = "WinHttpReadData failed";
            ok = false;
            break;
         }
         if (read == 0)
            break;
         if (fwrite(buf.data(), 1, read, f) != read)
         {
            outError = "cannot write the download";
            ok = false;
            break;
         }
         done += read;
         if (progress && !progress(done, total))
         {
            outError = "cancelled";
            ok = false;
            break;
         }
         if (std::chrono::steady_clock::now() - started > std::chrono::seconds(timeoutSeconds))
         {
            outError = "timed out";
            ok = false;
            break;
         }
      }
      ok = (fclose(f) == 0) && ok;
      if (!ok)
      {
         if (outError.empty())
            outError = "cannot write the download";
         _wremove(WinCommon::Utf8ToWide(destPath).c_str());
      }
      return ok;
   }

   // ---- output/projector window --------------------------------------------
   // See Platform.h's comment on why this exists only on Windows: there is no
   // OS-level "make this window fullscreen" affordance here, so main.cpp
   // fakes one with a borderless, always-on-top window instead of exclusive
   // GLFW fullscreen (which would auto-iconify / drop behind the editor the
   // moment focus moves to the other display).
   void ConfigureOutputWindow(GLFWwindow* window, bool borderless, bool topmost, bool hideCursor,
                              int x, int y, int w, int h)
   {
      HWND hwnd = glfwGetWin32Window(window);
      if (hwnd == nullptr)
         return;

      LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
      if (borderless)
         style = (style & ~WS_OVERLAPPEDWINDOW) | WS_POPUP;
      else
         style = (style & ~WS_POPUP) | WS_OVERLAPPEDWINDOW;
      SetWindowLongPtrW(hwnd, GWL_STYLE, style);

      // With a target rect, the style change and the final geometry land in
      // one SetWindowPos - the window is never briefly a decorated window
      // holding a monitor-sized client area, which is what left a fullscreen
      // projector overhanging the bottom-right of the display. WS_POPUP has
      // no frame, so the requested rect IS the client rect; no
      // AdjustWindowRect is wanted or needed here.
      const bool haveRect = (w > 0 && h > 0);
      UINT flags = SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW;
      if (!haveRect)
         flags |= SWP_NOMOVE | SWP_NOSIZE;

      SetWindowPos(hwnd, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
         haveRect ? x : 0, haveRect ? y : 0, haveRect ? w : 0, haveRect ? h : 0, flags);

      glfwSetInputMode(window, GLFW_CURSOR, hideCursor ? GLFW_CURSOR_HIDDEN : GLFW_CURSOR_NORMAL);
   }

   // Windows will silently demote a HWND_TOPMOST window in real situations -
   // another app going topmost, a UAC prompt, display hot-plug, a resolution
   // change - so main.cpp's projector loop calls this on a throttle (not
   // every frame) while a projector window is fullscreen, to keep it pinned
   // above everything else.
   void ReassertOutputWindowTopmost(GLFWwindow* window)
   {
      HWND hwnd = glfwGetWin32Window(window);
      if (hwnd == nullptr)
         return;

      SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
   }

   void SetWindowIconFromResource(GLFWwindow* window)
   {
      HWND hwnd = glfwGetWin32Window(window);
      if (hwnd == nullptr)
         return;

      HINSTANCE hInstance = GetModuleHandleW(nullptr);
      HICON hIconBig = (HICON)LoadImageW(hInstance, L"GLFW_ICON", IMAGE_ICON,
                                         GetSystemMetrics(SM_CXICON),
                                         GetSystemMetrics(SM_CYICON),
                                         LR_SHARED);
      HICON hIconSmall = (HICON)LoadImageW(hInstance, L"GLFW_ICON", IMAGE_ICON,
                                           GetSystemMetrics(SM_CXSMICON),
                                           GetSystemMetrics(SM_CYSMICON),
                                           LR_SHARED);
      if (hIconBig != nullptr)
         SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)hIconBig);
      if (hIconSmall != nullptr)
         SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIconSmall);
   }

   std::vector<std::string> CommandLineUtf8()
   {
      std::vector<std::string> args;
      int count = 0;
      LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &count);
      if (wide == nullptr)
         return args;
      for (int i = 0; i < count; ++i)
         args.push_back(WinCommon::WideToUtf8(wide[i]));
      LocalFree(wide);
      return args;
   }

   // Windows keeps a per-executable GPU choice under UserGpuPreferences (the same entry Settings > Display >
   // Graphics writes), read when the process starts, so a change here applies at the next launch.
   namespace
   {
      const wchar_t* const kGpuPrefKey = L"Software\\Microsoft\\DirectX\\UserGpuPreferences";

      std::wstring GpuPrefExePath()
      {
         wchar_t path[MAX_PATH * 2] = {};
         const DWORD n = GetModuleFileNameW(nullptr, path, (DWORD)(sizeof(path) / sizeof(path[0])));
         return std::wstring(path, n);
      }
   }

   namespace
   {
      WNDPROC sPenPrevProc = nullptr;
      PenSample sPenSample;

      // Pen input reaches the window as WM_POINTER* before Windows turns it
      // into mouse messages, so read the pen sample here and pass everything on.
      LRESULT CALLBACK PenProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
      {
         if (msg == WM_POINTERDOWN || msg == WM_POINTERUPDATE)
         {
            const UINT32 id = GET_POINTERID_WPARAM(wp);
            POINTER_INPUT_TYPE type = PT_POINTER;
            if (GetPointerType(id, &type) && type == PT_PEN)
            {
               POINTER_PEN_INFO info = {};
               if (GetPointerPenInfo(id, &info))
               {
                  sPenSample.active = true;
                  sPenSample.pressure = (info.penMask & PEN_MASK_PRESSURE) ? (info.pressure / 1024.0f) : 1.0f;
                  sPenSample.tiltX = (info.penMask & PEN_MASK_TILT_X) ? std::clamp(info.tiltX / 90.0f, -1.0f, 1.0f) : 0.0f;
                  sPenSample.tiltY = (info.penMask & PEN_MASK_TILT_Y) ? std::clamp(info.tiltY / 90.0f, -1.0f, 1.0f) : 0.0f;
                  sPenSample.rotation = (info.penMask & PEN_MASK_ROTATION) ? (float)info.rotation : 0.0f;
                  sPenSample.timestamp = info.pointerInfo.dwTime != 0 ? (double)info.pointerInfo.dwTime * 0.001 : (double)GetTickCount64() * 0.001;
               }
            }
            else
               sPenSample = PenSample{};
         }
         return CallWindowProcW(sPenPrevProc, hwnd, msg, wp, lp);
      }
   }

   PenSample PenNowSample(GLFWwindow* window)
   {
      static HWND sHooked = nullptr;
      HWND hwnd = window ? glfwGetWin32Window(window) : nullptr;
      if (hwnd && hwnd != sHooked && sPenPrevProc == nullptr)
      {
         sPenPrevProc = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)PenProc);
         sHooked = hwnd;
      }
      return sPenSample;
   }

   float PenPressure(GLFWwindow* window) { return PenNowSample(window).pressure; }

   bool GpuPreferenceSupported() { return true; }

   int GpuPreference()
   {
      const std::wstring exe = GpuPrefExePath();
      HKEY key = nullptr;
      int result = 0;
      if (RegOpenKeyExW(HKEY_CURRENT_USER, kGpuPrefKey, 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS)
      {
         wchar_t value[64] = {};
         DWORD size = sizeof(value) - sizeof(wchar_t);
         DWORD type = 0;
         if (RegQueryValueExW(key, exe.c_str(), nullptr, &type, (LPBYTE)value, &size) == ERROR_SUCCESS && type == REG_SZ)
         {
            const wchar_t* tag = wcsstr(value, L"GpuPreference=");
            if (tag)
               result = _wtoi(tag + 14);
         }
         RegCloseKey(key);
      }
      return (result == 1 || result == 2) ? result : 0;
   }

   void SetGpuPreference(int preference)
   {
      const std::wstring exe = GpuPrefExePath();
      if (exe.empty())
         return;
      HKEY key = nullptr;
      if (RegCreateKeyExW(HKEY_CURRENT_USER, kGpuPrefKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
         return;
      if (preference == 1 || preference == 2)
      {
         const std::wstring value = std::wstring(L"GpuPreference=") + (preference == 1 ? L"1" : L"2") + L";";
         RegSetValueExW(key, exe.c_str(), 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t)));
      }
      else
         RegDeleteValueW(key, exe.c_str());
      RegCloseKey(key);
   }

   // Defined here, not in PluginHostWin.cpp: infinite-vst3-scanner compiles
   // PluginVST3Win.cpp and PlatformWin.cpp but not PluginHostWin.cpp. Platform.h
   // declares it for every build; the main loop uses it around glfwPollEvents().
   PluginGlGuard::PluginGlGuard()
      : dc_((void*)wglGetCurrentDC())
      , rc_((void*)wglGetCurrentContext())
   {
   }

   PluginGlGuard::~PluginGlGuard()
   {
      if (wglGetCurrentContext() != (HGLRC)rc_ || wglGetCurrentDC() != (HDC)dc_)
         wglMakeCurrent((HDC)dc_, (HGLRC)rc_);
   }

   bool HttpPostStream(const std::string& url, const std::string& jsonBody,
                       const std::string& bearerToken, const HttpStreamChunk& onChunk,
                       int& outStatus, std::string& outErrorBody,
                       std::string& outError, int timeoutSeconds)
   {
      outStatus = 0;
      outErrorBody.clear();
      outError.clear();
      const bool isHttps = url.rfind("https://", 0) == 0;
      if (!isHttps && url.rfind("http://", 0) != 0)
      {
         outError = "url must be http(s)";
         return false;
      }

      URL_COMPONENTS parts;
      ZeroMemory(&parts, sizeof(parts));
      parts.dwStructSize = sizeof(parts);
      wchar_t host[256] = {};
      wchar_t path[2048] = {};
      parts.lpszHostName = host;
      parts.dwHostNameLength = 256;
      parts.lpszUrlPath = path;
      parts.dwUrlPathLength = 2048;
      std::wstring wideUrl = WinCommon::Utf8ToWide(url);
      if (!WinHttpCrackUrl(wideUrl.c_str(), 0, 0, &parts))
      {
         outError = "invalid url";
         return false;
      }

      WinHttpHandleGuard session(WinHttpOpen(L"Infinite/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                             WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
      if (!session)
      {
         outError = "WinHttpOpen failed";
         return false;
      }
      const int timeoutMs = std::max(1, timeoutSeconds) * 1000;
      WinHttpSetTimeouts(session, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

      WinHttpHandleGuard connect(WinHttpConnect(session, parts.lpszHostName, parts.nPort, 0));
      if (!connect)
      {
         outError = "WinHttpConnect failed";
         return false;
      }

      const DWORD flags = isHttps ? WINHTTP_FLAG_SECURE : 0;
      WinHttpHandleGuard request(WinHttpOpenRequest(connect, L"POST", parts.lpszUrlPath,
                                                    nullptr, WINHTTP_NO_REFERER,
                                                    WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
      if (!request)
      {
         outError = "WinHttpOpenRequest failed";
         return false;
      }

      std::wstring headers = L"Content-Type: application/json\r\nAccept: text/event-stream\r\n";
      if (!bearerToken.empty())
         headers += L"Authorization: Bearer " + WinCommon::Utf8ToWide(bearerToken) + L"\r\n";

      if (!WinHttpSendRequest(request, headers.c_str(), (DWORD)headers.size(),
                              (LPVOID)jsonBody.data(), (DWORD)jsonBody.size(),
                              (DWORD)jsonBody.size(), 0) ||
          !WinHttpReceiveResponse(request, nullptr))
      {
         outError = "WinHttp request failed";
         return false;
      }

      DWORD statusCode = 0;
      DWORD statusSize = sizeof(statusCode);
      WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                          WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
      outStatus = (int)statusCode;

      for (;;)
      {
         DWORD available = 0;
         if (!WinHttpQueryDataAvailable(request, &available))
         {
            outError = "WinHttpQueryDataAvailable failed";
            return false;
         }
         if (available == 0)
            break;

         std::string chunk(available, '\0');
         DWORD read = 0;
         if (!WinHttpReadData(request, &chunk[0], available, &read))
         {
            outError = "WinHttpReadData failed";
            return false;
         }
         chunk.resize(read);
         if (read == 0)
            break;
         if (outStatus >= 200 && outStatus < 300)
         {
            if (onChunk && !onChunk(chunk))
            {
               outError = "cancelled";
               return false;
            }
         }
         else if (outErrorBody.size() < 65536)
         {
            const size_t take = std::min(chunk.size(), 65536 - outErrorBody.size());
            outErrorBody.append(chunk.data(), take);
         }
      }

      if (outStatus < 200 || outStatus >= 300)
      {
         outError = "http status " + std::to_string(outStatus);
         return false;
      }
      return true;
   }

   bool SecretStore(const std::string& account, const std::string& secret)
   {
      if (account.empty())
         return false;
      std::wstring target = L"Infinite/" + WinCommon::Utf8ToWide(account);
      CREDENTIALW cred = {};
      cred.Type = CRED_TYPE_GENERIC;
      cred.TargetName = &target[0];
      cred.CredentialBlobSize = (DWORD)secret.size();
      cred.CredentialBlob = (LPBYTE)secret.data();
      cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
      return CredWriteW(&cred, 0) != FALSE;
   }

   bool SecretLoad(const std::string& account, std::string& outSecret)
   {
      outSecret.clear();
      if (account.empty())
         return false;
      std::wstring target = L"Infinite/" + WinCommon::Utf8ToWide(account);
      PCREDENTIALW pcred = nullptr;
      if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &pcred) || pcred == nullptr)
         return false;
      outSecret.assign((const char*)pcred->CredentialBlob, (size_t)pcred->CredentialBlobSize);
      CredFree(pcred);
      return true;
   }

   bool SecretClear(const std::string& account)
   {
      if (account.empty())
         return false;
      std::wstring target = L"Infinite/" + WinCommon::Utf8ToWide(account);
      if (CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0))
         return true;
      return GetLastError() == ERROR_NOT_FOUND;
   }
}
