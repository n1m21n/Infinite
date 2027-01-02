#pragma once

#include <atomic>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <ctime>
#include <functional>
#include <mutex>
#include <unordered_set>
#include <string>
#include <cctype>
#include <thread>
#include <vector>

namespace Bench
{
   struct MediaDecodeStats; // core/BenchMediaIo.h
}

// Opaque forward declaration - avoids pulling GLFW's headers into every TU
// that includes this facade just for the Windows-only output-window entry
// points below.
struct GLFWwindow;

// Thin macOS shims kept out of the C++ translation units.
namespace Platform
{
   // Holds an NSProcessInfo activity token that opts the process out of App
   // Nap for as long as the app runs. Without this, macOS treats a window
   // that isn't receiving input as idle/background and throttles its timer
   // sources - GLFW's event-polling and vsync among them - so a clock-driven
   // redraw (e.g. Switcher 3D's auto-switch) stalls until a mouse event
   // wakes the process back up, then bursts through the backlog at once.
   // Call once at startup and keep the app running for the token to matter.
   void PreventAppNap();

   // The user's OS language preferences, most preferred first, as BCP-47-style tags ("de-DE",
   // "zh-Hans-CN", "en"). Used only to pick the interface language on first launch; an explicit
   // choice in Settings always wins. Empty when the OS reports nothing. macOS: NSLocale
   // preferredLanguages; Windows: GetUserPreferredUILanguages; Linux: LANGUAGE / LC_ALL /
   // LC_MESSAGES / LANG.
   std::vector<std::string> PreferredLanguages();

   // Refresh clock of one display, used to pace projector (Output) windows to
   // the display they are on instead of to the canvas window's swap. (x, y)
   // is any point on that display in GLFW virtual-desktop coordinates
   // (glfwGetMonitorPos works); refreshHz is its current mode's rate.
   // Blocks until the display has begun `intervals` (>= 1) new refreshes
   // since this call last returned. If the caller is already past that
   // refresh it waits for the next one rather than returning mid-scanout, so
   // presents land on a whole number of refresh periods. It never relies on
   // a swap blocking, so it holds when every window is occluded or hidden.
   // Returns false without waiting when the display has no usable clock
   // (point on no display, rate <= 0, clock stalled); the caller then
   // presents unpaced for that frame. Main thread only.
   //   macOS: CVDisplayLink on that display.  Windows: DXGI WaitForVBlank on
   //   that display's output.  Linux: a steady timer at refreshHz (no
   //   portable vblank source; right rate, not locked to scanout phase).
   bool WaitForDisplayRefresh(int x, int y, double refreshHz, int intervals);
   // Releases the clock WaitForDisplayRefresh started. Call when the last
   // projector window closes; the next Wait starts a fresh one.
   void StopDisplayRefreshClock();

   // Current process resident set size in MB. Used by the INFINITE_BENCH
   // suite (docs/plans/perf/benchmark-suite.md) for the mem.rss_mb field -
   // not called anywhere on the hot path, so a syscall per call is fine.
   // Returns -1.0 if the platform has no cheap way to read it yet.
   double ProcessRssMb();

   // Memory the OS charges to this process, in MB, including pages it has
   // compressed or swapped out. RSS falls when macOS compresses memory under
   // pressure, so on an 8 GB machine it reads as the app freeing memory it
   // still holds. This is the number that tracks real usage and leaks:
   // phys_footprint on macOS (what Activity Monitor's "Memory" column shows),
   // PrivateUsage (commit charge) on Windows, VmRSS + VmSwap on Linux.
   // Returns -1.0 if it cannot be read.
   double ProcessFootprintMb();

   // Best-effort hardware model string ("MacBookPro18,3", a Windows
   // WMI/registry product name, or a Linux DMI string) for BENCH_JSON's
   // "machine" field. Returns "unknown" rather than failing - this is
   // diagnostic labelling only, never branched on.
   std::string HwModelString();

   // Trackpad pinch (macOS "magnify" gesture), drained as an incremental
   // delta since the last call - e.g. +0.02 for a small pinch-open, negative
   // for pinch-close. GLFW's Cocoa backend only forwards scrollWheel: (see
   // cocoa_window.m), never magnifyWithEvent:, so without this a trackpad
   // pinch produces no GLFW/ImGui event at all - not merely a wrong one.
   // Lazily attaches an NSMagnificationGestureRecognizer to the app's key
   // window the first time this is called from within a frame where one
   // exists yet. Always returns 0.0 on Windows (no equivalent gesture).
   double PollTrackpadMagnificationDelta();

   // Trackpad two-finger turn (macOS rotate gesture), drained like the pinch:
   // degrees since the last call, counter-clockwise positive. 0.0 on Windows
   // and Linux (GLFW forwards no rotate gesture there).
   double PollTrackpadRotationDelta();

   // Native open panel filtered to image types. Returns "" if cancelled.
   std::string OpenImageDialog();

   // Writes a top-row-first image through the OS image encoders: kind 0
   // TIFF, 1 JPEG 2000, 2 HEIC. `channels` is 1 (grey), 3 or 4; `bits` is 8
   // or 16; quality 0..1 for JPEG 2000 and HEIC; tiffCompression is the TIFF
   // tag value (1 none, 5 LZW, 8 Deflate, 32773 PackBits). macOS only: the
   // other platforms return false with outError set.
   bool WriteImageWithOs(const std::string& path, int kind, int w, int h, int channels, int bits,
                         const void* pixels, float quality, int tiffCompression, std::string& outError);
   // Decodes any image format the OS understands (png/jpeg/tiff/heic/webp/raw/...)
   // into tightly packed RGBA8, already row-flipped for OpenGL's bottom-up
   // texture convention. Returns false and fills outError on failure.
   bool LoadImageRGBA(const std::string& path, std::vector<unsigned char>& outPixels,
                      int& outWidth, int& outHeight, std::string& outError);

   // Same decode/output contract as LoadImageRGBA (tightly packed RGBA8,
   // row-flipped for OpenGL's bottom-up convention), but for image bytes
   // already in memory rather than a file on disk - glTF/GLB textures are
   // either base64 data-URIs or raw bytes inside the .glb binary chunk,
   // neither of which is a path. Returns false and fills outError on failure.
   bool LoadImageRGBAFromMemory(const std::vector<unsigned char>& bytes,
                                std::vector<unsigned char>& outPixels,
                                int& outWidth, int& outHeight, std::string& outError);

   // Native open panel filtered to HDR equirectangular formats. ImageIO/NSImage
   // do not recognise .hdr, so this needs its own panel rather than reusing
   // OpenImageDialog - the same reason OpenModelDialog is separate from it.
   std::string OpenHdrDialog();
   // Native open panel for an IES photometric profile (.ies), for the Light node.
   std::string OpenIesDialog();

   // Decodes anything ImageIO can open (notably .exr, which macOS has read
   // natively since Ventura) into linear float RGB, via a CGBitmapContext in
   // the extended-linear-sRGB colour space so values above 1.0 survive rather
   // than clamping the way LoadImageRGBA's 8-bit path does. Not used for
   // .hdr: ImageIO does not read Radiance HDR, which is why that format goes
   // through stb_image instead.
   bool LoadImageFloatRGB(const std::string& path, std::vector<float>& outPixels,
                          int& outWidth, int& outHeight, std::string& outError);

   // ---- startup / crash diagnostics ---------------------------------------
   // Windows links the app with WIN32_EXECUTABLE (CMakeLists.txt) - a GUI
   // subsystem process with no console, so fprintf(stderr, ...) goes nowhere
   // and an unhandled exception unwinds silently: the window just vanishes.
   // macOS gets a `.ips` crash report and a visible terminal for free from
   // the OS, so both of these are real work on Windows and a no-op on macOS.

   // Installs a process-wide unhandled-exception handler that writes a
   // minidump plus a short text log to AppPaths::AppSupportDir() + "/crash/"
   // before the process dies, so a Windows crash leaves something to attach
   // to a report. Call once, early in main(), after argv-only setup. No-op
   // on macOS.
   void InstallCrashHandler();
   // Called first from the fatal-signal handler when set (headless jobs set it to print what they were doing).
   inline void (*gCrashHook)(int sig) = nullptr;

   // Appends one line (a trailing newline is added) to a rolling
   // AppPaths::AppSupportDir() + "/log.txt", so a user who hits a startup
   // failure they can't see (see above) has something to attach to a report.
   // Best-effort: never throws, silently does nothing if the file can't be
   // opened. macOS and Linux also echo to stderr; Windows redirects stderr into
   // the same file.
   void AppendLogLine(const std::string& line);

   // Help > Reveal logs: shows AppPaths::AppSupportDir() + "/log.txt" selected in the OS file manager (the file is
   // created empty first so there is always something to select). Same file AppendLogLine writes on every platform.
   void RevealLogs();

   // Which graphics processor Infinite runs on, for machines with more than one (a laptop with an integrated and
   // a discrete GPU). 0 = let the system decide, 1 = power saving (integrated), 2 = high performance (discrete).
   // Only Windows can honour it (Graphics Settings, per executable) and only at the next launch; elsewhere
   // GpuPreferenceSupported() is false and the setter does nothing.
   bool GpuPreferenceSupported();
   int GpuPreference();
   void SetGpuPreference(int preference);

   // The pen's full sample (pressure, tilt, rotation, timestamp) on the last press or drag
   // in `window`; pressure is -1 and active is false when the last pointer was a mouse or Linux stub.
   struct PenSample
   {
      float pressure = -1.0f;   // 0..1, or -1 when mouse
      float tiltX = 0.0f;       // -1..1
      float tiltY = 0.0f;       // -1..1
      float rotation = 0.0f;    // degrees 0..360
      double timestamp = 0.0;   // seconds
      bool active = false;
   };
   PenSample PenNowSample(GLFWwindow* window);
   float PenPressure(GLFWwindow* window);

   // Reports a fatal startup failure through every channel a user might
   // actually see: stderr (unconditionally, matches prior behavior) and,
   // on Windows only, a MessageBoxW plus AppendLogLine. macOS relies on the
   // stderr print alone, since it reaches a visible terminal/Console.app.
   // Intended for failures before the main window exists (glfwInit,
   // glfwCreateWindow, GL context/loader setup) - call this instead of a
   // bare fprintf(stderr, ...) at any of those sites.
   void ShowFatalError(const std::string& title, const std::string& message);

   // Thread-safe local time conversion from std::time_t to std::tm.
   // Wraps localtime_r on POSIX (macOS, Linux) and localtime_s on Windows.
   // Returns true on success, false if outTm is null or conversion failed.
   bool LocalTime(std::time_t time, std::tm* outTm);

   // ---- 3D model loading --------------------------------------------------
   // Goes through ModelIO for the same reason image decoding goes through
   // ImageIO: the OS already reads OBJ, PLY, STL, USD and USDZ, and a bundled
   // importer would be a far heavier dependency than the code it replaces.
   // Not covered: glTF and FBX, which ModelIO does not read.
   //
   // Returns interleaved position/normal/uv vertices and triangle indices,
   // matching the layout of the Vertex struct in core/Mesh.h. Normals are
   // generated when the file has none.
   struct ModelVertex
   {
      float px = 0, py = 0, pz = 0;
      float nx = 0, ny = 0, nz = 1;
      float u = 0, v = 0;
   };

   std::string OpenModelDialog();

   // Patch files. Save returns the chosen path, or "" if cancelled.
   std::string OpenPatchDialog();
   std::string SavePatchDialog(const std::string& suggestedName);
   // Main thread, around a dialog run on a worker thread (Linux: the helper process must
   // see the host environment, and the worker must not change it). No-op elsewhere.
#if defined(__linux__)
   void HoldHostEnvironment(bool hold);
   // The window SavePatchDialog's picker belongs to, as an xdg-desktop-portal parent handle
   // ("x11:<hex window id>"), or "" for none. Set on the main thread before the dialog runs; the
   // desktop then opens the picker attached to Infinite instead of behind it.
   void SetDialogParentWindow(const std::string& handle);
   // True when the last SavePatchDialog returned "" because no dialog could be shown at all
   // (no portal and no zenity/kdialog/...), not because the user cancelled.
   bool SavePatchDialogUnavailable();
   // The same for the last file dialog of any kind run on the calling thread.
   bool LastDialogUnavailable();
#else
   inline void HoldHostEnvironment(bool) {}
   inline void SetDialogParentWindow(const std::string&) {}
   inline bool SavePatchDialogUnavailable() { return false; }
   inline bool LastDialogUnavailable() { return false; }
#endif

   // .field device files (and legacy .infdev). Same contract as the patch
   // dialogs above - Save returns the chosen path, or "" if cancelled.
   std::string OpenDeviceDialog();
   std::string SaveDeviceDialog(const std::string& suggestedName = "Untitled.field");

   // Extension pack files (.infpack, a zip). Returns the chosen path, or "" if cancelled.
   std::string OpenExtensionPackDialog();

   // Show set files (.infshow, one patch path per line). Same contract as the patch dialogs.
   std::string OpenShowSetDialog();
   std::string SaveShowSetDialog(const std::string& suggestedName = "Untitled.infshow");

   // Export a .wav. Returns the chosen path (with .wav), or "" if cancelled.
   std::string SaveWavDialog(const std::string& suggestedName = "sample.wav");

   // Where a render goes: .mp4/.mov for video, else .png/.jpg. Returns the chosen path, or "" if cancelled.
   std::string SaveRenderDialog(const std::string& suggestedName, bool video);

   // A layered picture (.psd or .ora, `ext` without the dot). Returns the chosen path with the extension, or "" if cancelled.
   std::string SaveLayeredDialog(const std::string& suggestedName, const std::string& ext);

   // ---- screen colour pick (the colour picker's eyedropper) ---------------
   // The system's own sampler: it picks a colour anywhere on screen, Infinite's window included, shows its own
   // loupe and takes the click and Escape. macOS: NSColorSampler. Windows: a click-catching cover over every
   // monitor with a magnifier beside the pointer. Linux: xdg-desktop-portal Screenshot.PickColor.
   // Main thread. ScreenPickBegin returns false when this system has no sampler; Poll can also say Unavailable
   // later (Linux: no portal), and the caller then picks inside its own window instead. Poll reports Picked
   // (rgb set, 0..1 sRGB) or Cancelled once, then Idle. ScreenPickCancel ends a pick the caller no longer wants.
   enum class ScreenPick { Idle, Picking, Picked, Cancelled, Unavailable };
   bool ScreenPickBegin();
   ScreenPick ScreenPickPoll(float rgb[3]);
   void ScreenPickCancel();

   // ---- text outlines -----------------------------------------------------
   // Glyph outlines for a laid-out string, flattened to polygons in font units
   // normalised so cap height is roughly 1. Curves are subdivided here because
   // CoreGraphics has no public path-flattening call.
   //
   // Winding is whatever the font format uses and is deliberately not
   // normalised here - TrueType winds outer contours clockwise and CFF the
   // other way. The triangulator decides outline-versus-hole by nesting depth
   // instead, which works for both.
   struct TextContour
   {
      std::vector<float> points; // x,y pairs
      // The same outline as Bezier anchors when the OS gives the curves (macOS, Linux): per anchor
      // x y inX inY outX outY, closed, same units as points. Empty: only the flattened points.
      std::vector<float> curve;
   };

   // Builds TextContour::curve from path elements (already in output units).
   struct TextCurveBuilder
   {
      std::vector<float>* out = nullptr;
      void Move(float x, float y) { out->clear(); Line(x, y); }
      void Line(float x, float y) { out->insert(out->end(), { x, y, x, y, x, y }); }
      void Cubic(float ax, float ay, float bx, float by, float x, float y)
      {
         if (out->size() < 6)
            return Line(x, y);
         (*out)[out->size() - 2] = ax;
         (*out)[out->size() - 1] = ay;
         out->insert(out->end(), { x, y, bx, by, x, y });
      }
      void Quad(float cx, float cy, float x, float y)
      {
         if (out->size() < 6)
            return Line(x, y);
         const float lx = (*out)[out->size() - 6], ly = (*out)[out->size() - 5];
         Cubic(lx + (cx - lx) * (2.0f / 3.0f), ly + (cy - ly) * (2.0f / 3.0f), x + (cx - x) * (2.0f / 3.0f), y + (cy - y) * (2.0f / 3.0f), x, y);
      }
      // The last anchor back on the first merges into it (its in handle moves over).
      void Close()
      {
         const size_t n = out->size();
         if (n >= 12 && std::fabs((*out)[n - 6] - (*out)[0]) < 1e-5f && std::fabs((*out)[n - 5] - (*out)[1]) < 1e-5f)
         {
            (*out)[2] = (*out)[n - 4];
            (*out)[3] = (*out)[n - 3];
            out->resize(n - 6);
         }
      }
   };

   // Installed font families, sorted, for the Text nodes' font pickers.
   const std::vector<std::string>& AvailableFontFamilies();
   // The font file an installed family resolves to ("" when unknown).
   std::string FontFileForFamily(const std::string& family);
   // True when an installed face carries exactly this PostScript name ("Helvetica-Bold", "BMDoHyeon", "Daum_SemiBold"),
   // whatever its family is called: a run that names a face is not missing just because the name is not a family.
   bool FontFaceInstalled(const std::string& postscriptName);
   // A font file (.ttf/.otf/.ttc) for this run only, not installed system-wide: joins AvailableFontFamilies and every
   // text render by its family name, which comes back in `family`. False when the file is not a font.
   bool AddFontFile(const std::string& path, std::string& family);

   // outBaselineY: where the baseline sits in the returned units (the outlines may be centred on their ink).
   bool GetTextOutlines(const std::string& text, const std::string& fontName,
                        float letterSpacing, std::vector<TextContour>& outContours,
                        std::string& outError, float* outBaselineY = nullptr);

   struct TextRasterRequest
   {
      std::string text;
      std::string fontName;
      float fontSize = 24.0f;
      float color[3] = { 1, 1, 1 };
      float tracking = 0.0f;
      float posX = 0.5f;
      float posY = 0.5f;
      int align = 1; // 0 left, 1 center, 2 right, 3 justified
      bool wordWrap = false;
      bool fitToBox = false;
      float wrapWidth = 0.9f;  // fraction of canvas width
      float wrapHeight = 0.9f; // fraction of canvas height
      float lineSpacing = 1.0f;
      // Leading as a pitch: lines exactly fontSize * lineSpacing px apart (Photoshop's leading). Windows and Linux
      // always space lines that way; macOS otherwise scales the font's own line height.
      bool exactLeading = false;
      float outlineWidth = 0.0f;
      float outlineColor[3] = { 0, 0, 0 };
      bool outlineOnly = false;
      float scaleX = 1.0f;
      float scaleY = 1.0f;
      bool bold = false;       // the family's bold face, else a drawn bold
      bool italic = false;     // the family's italic face, else a slant
      bool underline = false;
      bool strike = false;     // a line through the middle of the letters
      bool kerning = true;     // the font's own pair kerning
      float baseShift = 0.0f;  // px, letters moved up (highlight and lines stay)
      bool highlight = false;  // a band of highlightColor behind each line
      float highlightColor[4] = { 1, 1, 0, 1 };
      bool underlineOwn = false, strikeOwn = false;   // own line colours, else the text colour
      float underlineColor[4] = { 0, 0, 0, 1 }, strikeColor[4] = { 0, 0, 0, 1 };
      std::string language;    // OpenType language tag (BCP 47, e.g. "tr"); empty = none
      // Paragraphs ('\n' starts one; word-wrapped text only): indents and spacing in px.
      float indentL = 0.0f, indentR = 0.0f, indentFirst = 0.0f;
      float spaceBefore = 0.0f, spaceAfter = 0.0f;
      // Styled runs (byte ranges of `text`, UTF-8): each sets its own font, size, tracking, colour (alpha as a share
      // of the whole text's), bold, italic and underline over the request's. Empty = one style. macOS draws them;
      // Windows and Linux draw the request's own style (a known limitation).
      struct Span
      {
         size_t start = 0, len = 0;
         std::string font;
         float size = 24.0f, tracking = 0.0f;
         float color[4] = { 1, 1, 1, 1 };
         bool bold = false, italic = false, underline = false;
         // OpenType features: space-separated tags turned on ("tnum ss01"); "-liga" turns standard ligatures off.
         std::string features;
         // Kerning: 0 the font's pairs, 1 optical (drawn as the font's pairs), 2 off with a fixed kern (1/1000 em).
         int kernMode = 0;
         float kern = 0.0f;
      };
      std::vector<Span> spans;
   };

   void RasterizeText(const TextRasterRequest& req, int width, int height,
                      unsigned char* outPixelsRGBA, float& outFittedSize);

   // The font's own pair kerning between two characters (UTF-8), px at `size` (negative pulls them together).
   // 0 where the OS gives no measure.
   float PairKerning(const std::string& font, float size, const std::string& a, const std::string& b);
   // Spelling (macOS: the system checker; elsewhere every word passes and there are no suggestions).
   // language "" = the user's. CheckWord: true = spelled right.
   bool CheckWord(const std::string& word, const std::string& language = "");
   std::vector<std::string> SpellSuggestions(const std::string& word, int max, const std::string& language = "");

   bool LoadModel(const std::string& path, std::vector<ModelVertex>& outVertices,
                  std::vector<unsigned int>& outIndices, std::string& outError);

   // ---- video decoding ----------------------------------------------------
   // Opaque handle around a platform decoder (AVAssetReader, Media Foundation,
   // FFmpeg) that decodes ahead on its own thread. Frames are delivered as
   // RGBA8, tightly packed, already row-flipped for OpenGL.
   struct VideoHandle;

   std::string OpenVideoDialog();

   VideoHandle* VideoOpen(const std::string& path, std::string& outError);
   void VideoClose(VideoHandle* handle);
   int VideoWidth(VideoHandle* handle);
   int VideoHeight(VideoHandle* handle);
   double VideoDuration(VideoHandle* handle);

   // Hands back the newest decoded frame covering `seconds`. Returns true only
   // when that is a new frame (so the caller can skip re-uploading); false
   // leaves outPixels as they were. A jump (backward, or well ahead) asks the
   // decode thread to seek, which is how looping works; until it has the new
   // position the caller keeps its previous frame.
   bool VideoFrameAt(VideoHandle* handle, double seconds, std::vector<unsigned char>& outPixels);

   // True while the decoder has not yet read as far as the position last asked
   // for through VideoFrameAt - i.e. a false return from VideoFrameAt means
   // "not yet", not "never". Once it goes false the answer is settled and
   // waiting longer cannot change it, so it is safe to loop on.
   //
   // Decoding runs on its own thread on every platform, so a caller stepping
   // faster than real time (an offline render, a self-test) has to wait for
   // the decoder instead of racing past it - see VideoFrameAtExact. Realtime playback must NOT wait
   // on this - holding the previous frame is the whole point.
   bool VideoDecodeIsCatchingUp(VideoHandle* handle);

   // VideoFrameAt for offline renders, which must show the exact frame covering
   // `seconds` rather than whatever the decoder has reached: keeps asking until
   // the decoder has caught up (bounded, so a dead decoder cannot hang a render),
   // then asks once more so a frame that landed during the last wait is picked
   // up. Returns true if any call produced a new frame.
   inline bool VideoFrameAtExact(VideoHandle* handle, double seconds, std::vector<unsigned char>& outPixels)
   {
      bool produced = VideoFrameAt(handle, seconds, outPixels);
      if (!VideoDecodeIsCatchingUp(handle))
         return produced;
      const auto giveUp = std::chrono::steady_clock::now() + std::chrono::seconds(2);
      while (VideoDecodeIsCatchingUp(handle) && std::chrono::steady_clock::now() < giveUp)
      {
         if (VideoFrameAt(handle, seconds, outPixels))
            produced = true;
         else
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      return VideoFrameAt(handle, seconds, outPixels) || produced;
   }

   // B8 bench only: the decode stats this handle has been recording since
   // VideoOpen, or nullptr when Bench::MediaIoEnabled() was off at open (every
   // handle outside INFINITE_BENCH_B8). See core/BenchMediaIo.h for who writes
   // which field on which thread.
   Bench::MediaDecodeStats* VideoBenchStats(VideoHandle* handle);

   // Decodes a video container's audio track into the same planar-float
   // SampleBuffer (defined below) the audio-file path already produces.
   // Returns false with a reason in outError when the file has no audio
   // track - which is a normal case for a lot of VJ footage, not a failure -
   // vs. an actual decode failure; callers distinguish the two by checking
   // whether outError is exactly "no audio track in this file".
   //
   // Decodes the whole track up front, into memory (a three-minute stereo
   // 48kHz track is ~70MB - acceptable, and it's what SampleSlotT and the
   // sampler playback path already assume). Streaming decode from the audio
   // thread would be a much larger change and is deliberately not what this
   // does - don't "improve" it into one without deciding that separately.
   //
   // Main-thread only - not real-time safe. Cannot reuse DecodeAudioFileToBuffer:
   // that goes through AVAudioFile, an audio-file API that does not reliably
   // open movie containers, unlike AVAssetReader here (same class the video
   // decoder above already uses).
   struct SampleBuffer;
   bool DecodeVideoAudioTrackToBuffer(const std::string& path, SampleBuffer& outBuffer,
                                      std::string& outError);

   // ---- background removal ----
   // macOS uses Vision's on-device segmentation: no model download, no
   // network, no API key. Subject lifting (any salient foreground) needs
   // macOS 14; person segmentation works from macOS 12. Returns false with a
   // reason otherwise.
   //
   // Windows has no Vision equivalent, so it bundles a small on-device model
   // (u2netp, see assets/models/NOTICE.txt) run through ONNX Runtime with the
   // DirectML execution provider instead - still no network access or API
   // key at runtime, just a model file shipped with the build rather than
   // fetched from the OS. See src/platform/win/PlatformWin.cpp.
   enum class MattingMode
   {
      Subject, // any salient foreground object (macOS 14+)
      Person   // people only (macOS 12+)
   };

   bool SubjectMask(const std::vector<unsigned char>& rgbaPixels, int width, int height,
                    MattingMode mode, std::vector<unsigned char>& outMask,
                    std::string& outError);

   // Human-readable name of the compute path the background remover uses, for
   // the node UI - "Apple Vision (on-device)" on macOS, and on Windows either
   // "DirectML GPU (DX12)" or "CPU (DirectML unavailable)" depending on whether
   // the DirectML execution provider registered. Cheap to call every frame: it
   // does NOT construct the ONNX session, it only reports what the last (or
   // pending) SubjectMask call resolved to.
   std::string MattingBackend();
   const std::vector<std::string>& MattingModeNames();

   // ---- audio input ----
   // Taps the default input device and keeps a running spectrum. Everything is
   // computed on the audio thread and read lock-free-ish by the render thread;
   // the graph only ever reads smoothed magnitudes, so a torn read is harmless.
   const int kAudioBands = 16;

   struct AudioLevels
   {
      float rms = 0.0f;
      float peak = 0.0f;
      float low = 0.0f;   // ~20-250 Hz
      float mid = 0.0f;   // ~250-2k
      float high = 0.0f;  // ~2k-16k
      float bands[kAudioBands] = { 0 };
      bool onset = false; // transient detected since the last read
   };

   // ---- audio file playback ----
   // File playback moved into the DSP graph (AudioFileNode/AudioFilePlayerAudioNode
   // in src/nodes/AnalyzeNodes.cpp) - it decodes via DecodeAudioFileToBuffer below
   // and runs its own AudioNode like SamplerNode, rather than owning a private
   // AVAudioEngine here. OpenAudioDialog is still shared with the file picker.
   std::string OpenAudioDialog();
   // Standard MIDI files (.mid / .midi), for the MIDI File node.
   std::string OpenMidiDialog();
   // Any of `exts` (no dot), several at once where the OS picker allows it (macOS, Linux). For the chat's
   // attachments. Empty when cancelled.
   std::vector<std::string> OpenFilesDialog(const char* title, const std::vector<std::string>& exts);

   bool AudioStart(std::string& outError);
   void AudioStop();
   bool AudioIsRunning();
   std::string AudioDeviceName();
   // Returns false if audio is not running; `out` is then left at zero.
   bool AudioRead(AudioLevels& out);
   void AudioSetSmoothing(float attack, float release);
   void AudioSetGain(float gain);

   // ---- audio synthesis spike (P0 feasibility test, throwaway) ----
   // Raw AVAudioSourceNode generating a 440 Hz sine directly in its render
   // block, to measure whether a live synthesis callback coexists with the
   // render loop without glitches or a measurable FPS hit. Not a real node
   // type - see docs/plans/audio/P0-feasibility-prompt.md.
   struct AudioSpikeStats
   {
      double sampleRate = 0.0;
      int blockSize = 0;
      double maxJitterMs = 0.0;
      uint64_t callbackCount = 0;
   };

   bool AudioSpikeStart(std::string& outError);
   void AudioSpikeStop();
   AudioSpikeStats AudioSpikeGetStats();

   // ---- audio engine render callback bridge ----
   // Render callback bridge: called on the real-time audio thread. Must obey
   // every audio-thread prohibition in docs/plans/audio/P1a-engine-prompt.md -
   // no allocation, no locks, no std::function/map/string, no GL/ImGui/file I/O.
   // buffers is planar: buffers[ch][0..numFrames) for channel ch.
   typedef void (*AudioRenderCallback)(float** buffers, int numChannels, int numFrames, void* userData);

   // requestedDeviceId == 0 means "system default output device" (existing
   // behavior). requestedSampleRate == 0.0 / requestedBufferFrames == 0 mean
   // "use whatever the device is already running at" (also existing
   // behavior). A requested value the device rejects or clamps is not an
   // error - outSampleRate (and Platform::AudioDeviceBufferFrames below)
   // reflect what was actually negotiated, the same way the sample rate
   // readback already worked before this was added.
   bool AudioDeviceOpen(AudioRenderCallback callback, void* userData, double& outSampleRate, std::string& outError,
                        uint32_t requestedDeviceId = 0, double requestedSampleRate = 0.0,
                        int requestedBufferFrames = 0);
   void AudioDeviceClose();

   // ---- plugin mode (docs/plans/vst-au/README.md 8.1) ----
   // True when this process is the engine behind a VST3/AU plugin instance: the host's audio
   // replaces the audio device, the host's MIDI replaces hardware MIDI, and Audio In reads the
   // host's buses. Set once at startup, before any node or audio code runs.
   inline std::atomic<bool>& PluginModeFlag()
   {
      static std::atomic<bool> on { false };
      return on;
   }
   inline bool PluginModeActive() { return PluginModeFlag().load(std::memory_order_relaxed); }
   // Plugin mode's stand-in for AudioDeviceOpen/Close. AudioEngine calls these instead of the
   // real device when they are set (src/plugin/engine/HostAudio.cpp sets them).
   struct AudioDeviceOverride
   {
      bool (*open)(AudioRenderCallback callback, void* userData, double& outSampleRate, std::string& outError);
      void (*close)();
      int (*bufferFrames)();
   };
   inline const AudioDeviceOverride*& AudioDeviceOverrideRef()
   {
      static const AudioDeviceOverride* o = nullptr;
      return o;
   }

   // Audio graph worker threads (AudioWorkerPool). Called ON the worker:
   // puts it in the same realtime class as the device's own IO thread -
   // macOS joins the open output device's os_workgroup (with a
   // time-constraint policy), Windows registers MMCSS "Pro Audio", Linux asks
   // for SCHED_FIFO (best effort; refused without rtprio). Returns a token
   // for AudioWorkerLeave, nullptr when nothing was joined (no device: an
   // offline render needs no realtime class). AudioWorkerEpoch() changes on
   // every device open and close, so a worker re-joins the new device.
   void* AudioWorkerJoin();
   void AudioWorkerLeave(void* token);
   uint32_t AudioWorkerEpoch();

   // Called ON a thread that runs edit-time or background work (bakes,
   // analysis, imports, helper pools): drops it to the background class so
   // it never crowds the audio thread. macOS utility QoS (efficiency cores on
   // Apple Silicon), Windows below-normal, Linux nice +10.
   void BackgroundJobThread();

   // Actual buffer frame size CoreAudio reports for the given device right
   // now (0 = system default output device). Buffer size is a device-wide
   // property, not something AVAudioEngine hands back per-open, so this
   // queries the hardware directly - lets the UI show what was really
   // negotiated after a requestedBufferFrames the device may have clamped.
   uint32_t AudioDeviceBufferFrames(uint32_t deviceId = 0);

   // Best available estimate of the audio round-trip latency (input to
   // output: what a Looper/overdub has to compensate for) in FRAMES at the
   // output device's current rate: output-side (device latency + safety
   // offset + stream latency + buffer) plus input-side of the input device
   // Infinite captures from (AudioInputCaptureGetDevice(), 0 = system default).
   // 0 means unknown. `outputDeviceId` follows AudioDeviceBufferFrames (0 =
   // system default output). Main-thread only; cheap enough for a per-frame
   // UI readout (a handful of property reads on macOS, cached atomics on
   // Windows, a cached value on Linux) - never call from the audio thread.
   uint32_t AudioRoundTripLatencyFrames(uint32_t outputDeviceId = 0);

   // Output-stream mode preference for the render device, applied on the next
   // AudioDeviceOpen. 0 = standard (default, the platform's normal path),
   // 1 = low-latency shared, 2 = exclusive, 3 = ASIO (Windows build with the SDK).
   // Only Windows acts on this
   // (IAudioClient3 minimum-period shared stream / WASAPI exclusive); every
   // request degrades toward 0 rather than failing the open. macOS and Linux
   // ignore it and always run mode 0.
   void AudioSetOutputMode(int mode);
   // The mode the currently open render device is actually running (after any
   // fallback); 0 when no device is open or the platform has no such modes.
   int AudioOutputModeActive();

   // ASIO (Windows). AudioAsioAvailable is true only in a build with the ASIO
   // SDK; the others are harmless no-ops elsewhere. Output mode 3 selects ASIO;
   // when it cannot open, the app runs on WASAPI and AudioDriverNote says why.
   bool AudioAsioAvailable();
   std::vector<std::string> AudioAsioDrivers();
   void AudioSetAsioDriver(const std::string& name);
   std::string AudioAsioActiveName();
   std::string AudioDriverNote();

   // Headless round-trip check for the WASAPI PCM<->float conversion helpers
   // (docs/plans/windows-render/FIX_BRIEF.md addendum A1: WASAPI shared mode
   // can hand back a non-float mix format, and the render/capture paths must
   // convert rather than refuse). Prints "AUDIOPCMTEST OK"/"AUDIOPCMTEST
   // FAIL" and returns the same verdict as a bool - this is the one piece of
   // A1 that's actually CI-reachable (no device needed), so it's wired into
   // main.cpp's env-var test dispatch next to the other INFINITE_*TEST
   // fixtures. Trivially true on macOS, which never negotiates PCM here.
   bool AudioPcmConversionSelfTest();

   // Headless check of the live-input ring (INFINITE_AUDIOINRINGTEST): simulates the capture clock
   // against the render clock and measures how long each sample waits before Audio In plays it -
   // the old 1024-frame tap against per-cycle capture - plus flat latency under clock drift and
   // gap-free reads for a recorder. Prints "AUDIOINRINGTEST OK"/"FAIL". macOS only (the ring lives
   // in Platform.mm); Windows and Linux return true.
   bool AudioInputRingSelfTest();

   // ---- audio device recovery (config-change / sleep-wake) ----
   // docs/plans/optimization/prompts/02-device-change-and-wake-recovery.md.
   //
   // AVAudioEngineConfigurationChangeNotification can be posted on an
   // arbitrary thread, and NSWorkspace's sleep/wake notifications are not
   // guaranteed main-thread either by anything this file controls - nothing
   // downstream of them may touch the audio graph directly
   // (src/audio/AudioNode.h's RT-safety list covers the render thread, but
   // main-thread-only graph state like gNodes/AudioCable is just as
   // unsafe from a random notification thread). So these three functions
   // are the entire cross-thread surface: the notification handlers
   // installed by AudioDeviceOpen do nothing but latch an atomic flag, and
   // each accessor here consumes (clears) its flag on read. main.cpp's
   // per-frame loop polls all three once a frame and does the actual
   // Stop/Start work itself, through the same choke point Apply-audio-
   // settings already uses - see main.cpp's PollAudioRecovery.
   //
   // Consuming means a burst of N notifications between two polls collapses
   // to a single true - the poller does its own additional rate-limiting on
   // top of that (see PollAudioRecovery's comment), this alone does not
   // bound retry frequency.
   bool AudioDeviceConfigDidChange();
   bool AudioWillSleep();
   bool AudioDidWake();

   // Test-only: pokes the same flag AudioDeviceConfigDidChange() consumes,
   // without a real CoreAudio notification - INFINITE_AUDIORECOVERYTEST's
   // way of exercising PollAudioRecovery's restart/rate-limit logic
   // deterministically, since real device unplug/sleep-wake can't be
   // scripted headlessly.
   void AudioDeviceDebugSimulateConfigChange();

   // ---- audio device enumeration (CoreAudio HAL) ----
   struct AudioDeviceInfo
   {
      std::string name;
      uint32_t deviceId = 0;
      bool isInput = false;
      bool isOutput = false;
      int inputChannels = 0;
      int outputChannels = 0;
   };

   std::vector<AudioDeviceInfo> AudioListDevices();

   // ---- sample library ----
   // Native open panel restricted to picking a single directory (no files).
   // Returns "" if cancelled. `title` sets the panel's title (defaults to
   // the Samples search panel's "Add sample folder" wording); `initialDir`
   // seeds the panel's starting folder when non-empty.
   std::string OpenFolderDialog(const char* title = "Add sample folder",
                                const std::string& initialDir = std::string());

   // A whole audio file decoded to planar float PCM, ready for an audio-
   // thread node to read directly (no further per-block decoding). Decoding
   // itself only ever happens on the main thread, at load time.
   struct SampleBuffer
   {
      std::vector<float> channelData; // interleaved-free: channel 0 then channel 1, each numFrames long
      int channels = 0;
      int numFrames = 0;
      double sampleRate = 0.0;
      // Hit starts in file frames, ascending, for ClipTimeStretch's transient
      // pass. Filled where the file is decoded (DetectTransients).
      std::vector<double> transients;
      // Peak |x| (channel mean) per envelopeHop file frames, same pass: the
      // ceiling ClipTimeStretch holds its output to, which removes pre-echo.
      std::vector<float> envelope;
      int envelopeHop = 0;
   };

   // Decodes whatever AVFoundation reads natively (wav/aiff/caf/m4a/mp3/alac).
   // Returns false and fills outError on failure (missing file, unsupported
   // codec, etc). Main-thread only - not real-time safe.
   bool DecodeAudioFileToBuffer(const std::string& path, SampleBuffer& outBuffer, std::string& outError);

   // A damaged or hostile float file can hold NaN or inf samples. Played,
   // they poison every recursive node after the player (filters, delays,
   // reverbs) and the master meters, and a looping player brings them back on
   // every pass; so each DecodeAudioFileToBuffer zeroes them, and returns how
   // many it zeroed. INFINITE_DECODE_KEEP_NONFINITE=1 keeps them: the signal
   // fuzzer (tools/bughunt/param_fuzz.py --kind signal) plays them on purpose.
   inline long long ZeroNonFiniteSamples(SampleBuffer& buf)
   {
      static const bool keep = std::getenv("INFINITE_DECODE_KEEP_NONFINITE") != nullptr;
      if (keep)
         return 0;
      long long n = 0;
      for (float& x : buf.channelData)
         if (!std::isfinite(x))
         {
            x = 0.0f;
            n++;
         }
      return n;
   }

   // ---- audio input capture (for the node graph's Audio In node) ----
   // Taps the render device's own AVAudioEngine input node (the same engine
   // AudioDeviceOpen already runs) and buffers raw samples into a lock-free
   // ring, so AudioInputNode's audio-thread ProcessBlock can drain them each
   // block without touching Objective-C, taking a lock, or allocating.
   // Independent of AudioStart/AudioRead above, which is a separate node
   // (Audio Analyze) on its own separate engine instance.
   //
   // AddRef/RemoveRef just count how many AudioInputNode instances are alive
   // (call from the node's constructor/destructor - cheap, no Objective-C).
   // Pump (call every CookIfNeeded, main thread only) installs the tap once
   // the want-count is > 0 and the output device is open, and tears it down
   // once it drops to 0. Pumping every frame rather than once is what makes
   // this self-healing across the user stopping/restarting the output device
   // from the menu's audio toggle: AudioDeviceClose tears the tap down with
   // the rest of that engine, and the next Pump reinstalls it on the new one
   // without any node needing to notice the device came back.
   void AudioInputCaptureAddRef();
   void AudioInputCaptureRemoveRef();
   void AudioInputCaptureSetDevice(uint32_t deviceId);
   uint32_t AudioInputCaptureGetDevice();
   void AudioInputCapturePump(std::string& outError);
   bool AudioInputCaptureIsRunning();

   // Reads up to numFrames of the most recently captured audio into planar
   // per-channel buffers (outChannels[ch][0..numFrames)). Underrun frames are
   // zero-filled. Returns the channel count actually captured (0 if capture
   // isn't running yet, e.g. still waiting on the device to open or on mic
   // permission).
   // `readerCursor` is per-reader state maintained across calls so multiple
   // Audio In nodes can read concurrently without starving each other.
   // `channelOffset`: 0-indexed channel to read (0 = input 1, 1 = input 2, etc.)
   // `isMono`: when true, copies channelOffset to both outChannels[0] and outChannels[1] (center mono).
   //           when false, reads stereo pair (channelOffset and channelOffset + 1).
   // `outFrames`: when set, receives how many real frames were read (the rest
   // were zero-filled). A recorder must use this, not the return value.
   // `keepLive`: a live monitor (Audio In) sets this so the reader stays one capture cycle behind
   // the input and jumps forward if it drifts further back, keeping latency flat. A recorder leaves
   // it off so it never skips audio. Applied on macOS; Windows and Linux accept it and keep their
   // existing behaviour for now.
   // Audio-thread safe: lock-free, no allocation.
   int AudioInputCaptureRead(float* const* outChannels, int numFrames, int maxChannels,
                             uint64_t& readerCursor, int channelOffset = 0, bool isMono = false,
                             int* outFrames = nullptr, bool keepLive = false);
   int AudioInputCaptureRead(float* const* outChannels, int numFrames, int maxChannels);

   // ---- audio plugin hosting -----------------------------------------------
   // Every Objective-C object involved in hosting a third-party plugin lives
   // behind this facade, for the same reason the rest of this header exists:
   // src/nodes/ and src/audio/ are pure C++ and the audio thread must never
   // send an Objective-C message or touch ARC. AudioPluginNode holds an opaque
   // PluginHandle* and calls PluginRender from ProcessBlock; that one function
   // is the only real-time-safe entry point here, and it does nothing but call
   // a render block cached on the main thread at prepare time.
   // Audio Unit and (optionally, build-time) VST3 plugin hosting backend.
   // VST3 support is gated behind INFINITE_ENABLE_VST3, off by default: the
   // Steinberg VST3 SDK is GPLv3-or-proprietary and this codebase is MIT, so
   // building with VST3 enabled changes the license of the distributed binary
   // - see LICENSE and docs/plans/audio/plugin-hosting.md. Every struct that
   // crosses this boundary carries a `format` string ("au" or "vst3") so both
   // backends share one surface.
   struct PluginDesc
   {
      std::string format = "au";
      std::string name;
      std::string manufacturer;
      // Stable identity, and what a patch file stores - NOT a filesystem path,
      // which moves when a plugin is reinstalled elsewhere. For AU this is
      // "au:<type>:<subtype>:<manufacturer>" built from the component's four-
      // char codes, e.g. "au:aufx:dely:appl". For VST3 this is the factory
      // class's FUID string, e.g. "vst3:<uid-hex>".
      std::string identifier;
      std::string path; // Bundle directory path (e.g. for VST3 bundles)

      // True for 'aumu' (instrument) and 'aumf' (music effect) components -
      // the two component types that can meaningfully consume MIDI. This is
      // what AudioPluginNode keys its note input pin's visibility off, and
      // what PluginConfigure below uses to decide whether to expect an input
      // bus at all.
      bool acceptsNotes = false;

      // Ask for the plugin to run outside Infinite's process, so its crash
      // cannot be the app's. Only macOS Audio Units can (the system's AU
      // hosting service); every other format ignores it. Set by
      // AudioPluginNode for a plugin PluginCrashGuard remembers, never saved.
      bool outOfProcess = false;
   };

   // Every installed effect/music-effect/instrument Audio Unit, via
   // AVAudioUnitComponentManager (a registry query).
   void EnumerateAudioUnits(std::vector<PluginDesc>& out);

   // Resolves a dropped .component *bundle directory* back to the plugin(s) it
   // contains, by reading its Info.plist AudioComponents array. Returns false
   // if the path isn't a readable audio component bundle. One bundle can
   // declare several components, hence the vector.
   bool DescribeAudioUnitBundle(const std::string& bundlePath, std::vector<PluginDesc>& out);

   // Enumerates VST3 plugins (.vst3 bundles) found within the specified folders.
   // Gated by INFINITE_ENABLE_VST3 at build time (no-op when disabled). Each
   // bundle is probed out-of-process (see main.cpp's "--vst3-scan-bundle"
   // child mode) so a plugin that crashes or hangs while its factory is being
   // read only costs a dead/killed child, and the walk moves on to the next
   // bundle instead of taking the whole app down mid-scan.
   void EnumerateVST3Plugins(const std::vector<std::string>& folders, std::vector<PluginDesc>& out);

   // Absolute path to this process's own executable (argv[0] resolved via
   // _NSGetExecutablePath), used to re-exec ourselves for the VST3 scan's
   // "--vst3-scan-bundle" child mode.
   std::string ExecutablePath();
   std::string ScannerExecutablePath();

   // Claims the shared NSApplication singleton with the Prohibited activation
   // policy before anything else can - the Dock icon comes from activation
   // policy, not window visibility, so a hidden GLFW window (GLFW_VISIBLE =
   // false) still shows up in the Dock unless this runs first. Two callers:
   //
   //  - First thing in the "--vst3-scan-bundle" child process, before any
   //    plugin code runs. The child is a re-exec of this same app binary, so
   //    it shares our bundle identity - if a scanned plugin's Cocoa UI classes
   //    touch [NSApplication sharedApplication] during their static
   //    init/factory instantiation (common for VST3 bundles with a Cocoa
   //    editor), AppKit lazily creates a default-policy shared application for
   //    *this* process and it shows up as its own Dock icon/window, i.e. a
   //    spurious extra "Infinite" instance.
   //  - Before glfwInit() on a headless test/screenshot run (INFINITE_EXITAFTER
   //    / IMAGERESYNTH_SCREENSHOT), so the hygiene suite's fixtures don't flash
   //    an icon into the Dock even though their window is never shown.
   //
   // Creating the shared application ourselves first and setting it to
   // Prohibited claims that singleton before anything else can, so nothing
   // afterward - plugin or GLFW - can make the process visible.
   void SuppressAppUIForHeadlessProcess();

   // Plugin engine (README 8.2, step 2.4), before it shows a window (pop-out, projector): lets this
   // headless process own visible, focusable windows. macOS moves from Prohibited to Accessory (no
   // Dock icon, windows can take keys) and activates; a hidden GLFW window needs nothing on Windows
   // and Linux, so their sides are empty.
   void AllowPluginEngineWindows();

   // Headless CLI runs (--render, --frame, ...) print one JSON status line. On
   // Windows Infinite.exe is a GUI-subsystem binary, so its stdout is not the
   // terminal that launched it; this attaches to the parent's console (only
   // when stdout is not already redirected to a file or pipe) so the line is
   // visible. No-op on macOS and Linux.
   void AttachConsoleForHeadless();

   // Resolves a dropped .vst3 bundle back to the plugin description(s) it contains.
   bool DescribeVST3Bundle(const std::string& bundlePath, std::vector<PluginDesc>& out);

   // Caches bundle path for a plugin identifier.
   void CacheVST3BundlePath(const std::string& identifier, const std::string& bundlePath);

   // User-added VST3 folders (PluginScanner::Folders()), kept in sync so that
   // PluginVST3Create's on-demand bundle resolution can search them too, not
   // just the two OS-standard VST3 directories. No-op when VST3 is disabled.
   void SetVST3SearchFolders(const std::vector<std::string>& folders);

   // Crash-safety for the VST3 scan. Each bundle is probed in a disposable
   // child process (see EnumerateVST3Plugins); if that child is killed by a
   // signal, exits nonzero, or simply hangs, its bundle path is appended to a
   // persisted blocklist immediately - same scan, no relaunch needed - and
   // skipped by every future scan. A sentinel file backs this up for the rare
   // case where the child dies before even that: it is written immediately
   // before the in-process probe inside the child (CFBundleLoadExecutable /
   // bundleEntry / bundleExit) and cleared right after a clean return, so a
   // sentinel still non-empty at the next launch blocklists that bundle too.
   // Surface both lists in the Plugins panel, with a way to clear the
   // blocklist and retry.
   std::vector<std::string> VST3Blocklist();
   void ClearVST3Blocklist();

   // Windows VST3 scanning runs in a separate process by default so a plugin that crashes while loading
   // cannot take Infinite with it. "Within Infinite" scans in this process instead, for machines where the
   // separate scanner cannot do its job; a plugin that crashes then is blocklisted on the next launch.
   // VST3ScanInProcess persists across launches; VST3ScanFellBack is true when the last scan switched to
   // in-process on its own because the scanner could not run.
   bool VST3ScanInProcess();
   void SetVST3ScanInProcess(bool inProcess);
   bool VST3ScanFellBack();

   // Bundles the most recent EnumerateVST3Plugins() call could not describe
   // (corrupt bundle, wrong CPU architecture, no usable audio-effect class) by
   // path. Reset at the start of every call; read immediately after it
   // returns. Distinct from the blocklist: a scan failure here is a clean,
   // reported miss, not evidence the bundle is dangerous to retry.
   std::vector<std::string> VST3ScanFailures();

   // Top-level scanned entries recognized as a plugin format Infinite does not
   // host - VST2, in practice: a ".vst" bundle (macOS) or a bare ".dll" sitting
   // directly in a scanned VST3 folder (almost certainly a Windows VST2 binary
   // dropped in by mistake). Filename/extension checking only - these files are
   // never opened, loaded, or executed. Populated by the same EnumerateVST3Plugins
   // walk that fills VST3ScanFailures, and only for entries at the top level of
   // the walk; a ".dll"/".so"/".vst" living inside a valid ".vst3" bundle is never
   // visited by that walk in the first place (see EnumerateVST3Plugins), so it is
   // never flagged here. Reset at the start of every call; read immediately after
   // it returns, same contract as VST3ScanFailures. Infinite hosts AU and VST3
   // only - VST2 hosting is out of scope (Steinberg stopped issuing VST2 SDK
   // licenses in Oct 2018), this exists purely to explain a shorter list.
   std::vector<std::string> UnsupportedPluginsSeen();

   struct PluginHandle;

   enum class PluginLoadState
   {
      Pending, // instantiation still in flight - keep polling, keep the UI live
      Ready,   // render block cached, safe to publish to the audio thread
      Failed   // see the outError from PluginPoll
   };

   // Starts instantiation and returns immediately. AUAudioUnit instantiation
   // is asynchronous (out-of-process AUv3s in particular can take seconds), so
   // this never blocks: the handle exists straight away in the Pending state
   // and the node polls it from CookIfNeeded. `sampleRate` may be 0 if the
   // device isn't open yet; PluginPrepare below re-does the format/render-
   // resource setup once a real rate is known.
   PluginHandle* PluginCreate(const PluginDesc& desc, double sampleRate, int maxBlockFrames);

   // Main thread only, call once per frame while Pending. The transition to
   // Ready happens inside this call: the completion handler runs on an
   // arbitrary queue and does nothing but stash the instantiated unit, and all
   // of the actual setup (bus formats, maximumFramesToRender,
   // allocateRenderResources, caching the render block) is done here, on the
   // main thread, where AUAudioUnit expects it.
   PluginLoadState PluginPoll(PluginHandle* handle, std::string& outError);

   // Re-negotiates bus formats and re-allocates render resources at a new
   // sample rate / block size. Main thread only, and NOT safe while the handle
   // is reachable from a published topology - AudioPluginNode calls it before
   // publishing. A no-op if nothing changed. Returns false and fills outError
   // if the plugin rejects the format.
   bool PluginPrepare(PluginHandle* handle, double sampleRate, int maxBlockFrames, std::string& outError);

   // Main thread only, and never while the handle is still reachable from a
   // published audio topology - see AudioPluginNode's retire discipline. Closes
   // the editor window first, removes the learn observer, and briefly spins
   // (main thread, bounded) if a render is in flight before tearing the unit
   // down.
   void PluginDestroy(PluginHandle* handle);

   PluginDesc PluginDescriptionOf(PluginHandle* handle);

   // Samples of processing latency the loaded plugin itself reports
   // (lookahead, oversampling, internal FFT windows, ...) at its currently
   // prepared sample rate. 0 for a plugin that reports none, hasn't finished
   // loading, or is null - never a special sentinel. Main thread only; the
   // value is refreshed each time render resources are (re)allocated (see
   // PluginConfigure/PluginVST3Configure) and read here, not recomputed, so
   // this is cheap enough to call every RebuildAudioTopology.
   int PluginLatencySamples(PluginHandle* handle);

   // THE real-time-safe entry point. Calls the cached AUAudioUnitRenderBlock
   // with a stack-allocated pull-input block that copies from `in`. No
   // Objective-C message send, no ARC retain/release, no allocation, no lock.
   // `in` may be null (treated as silence). Output is planar, one pointer per
   // channel, numFrames long.
   //
   // `transport` is the host's musical clock at the START of this block, what
   // a plugin's tempo sync, arpeggiator or step sequencer follows (VST3
   // ProcessContext, AU musicalContextBlock/transportStateBlock). Plain values,
   // filled by the caller from Transport once per block, so the platform layer
   // stays free of core/. nullptr means "no host clock": stopped, 120 BPM, 4/4,
   // position 0 - never "playing", which once made sequencer plugins run
   // forever with no notes in.
   struct PluginTransport
   {
      double tempo = 120.0;         // BPM
      double beats = 0.0;           // position in quarter notes at block start
      double barStartBeats = 0.0;   // quarter-note position of the bar containing `beats`
      int timeSigNumerator = 4;
      int timeSigDenominator = 4;
      bool playing = false;
      bool loopActive = false;      // reported as the plugin's cycle
      double loopStartBeats = 0.0;
      double loopEndBeats = 0.0;
   };
   // `sidechain` feeds the plugin's second audio input bus when
   // PluginSetSidechainEnabled turned it on; ignored otherwise, and null
   // means silence.
   void PluginRender(PluginHandle* handle, const float* const* in, int inChannels,
                     float* const* out, int outChannels, int numFrames,
                     const PluginTransport* transport = nullptr,
                     const float* const* sidechain = nullptr, int sidechainChannels = 0);

   // Channel count of the plugin's sidechain input (its second audio input
   // bus), 0 when it has none. Main thread, once the handle is Ready.
   int PluginSidechainChannels(PluginHandle* handle);

   // Turns the sidechain bus on or off. Main thread only, on an unpublished
   // handle; takes effect at the next PluginPrepare (which reconfigures even
   // at an unchanged rate). Off by default, and the host keeps it off while
   // nothing is patched in: a plugin whose sidechain bus is active may key off
   // it instead of its main input.
   void PluginSetSidechainEnabled(PluginHandle* handle, bool enabled);

   // What `handle`'s plugin was last told about the host clock, read back
   // through the same channel the plugin reads: the AU's installed
   // musicalContextBlock/transportStateBlock, or the VST3 ProcessContext.
   // Read-only; the regression check that Transport reaches plugins
   // (INFINITE_PLUGINSCANTEST). Main thread, between renders. False when no
   // host clock is installed (plugin not prepared).
   bool PluginHostClockSeen(PluginHandle* handle, PluginTransport& out);

   // ALSO real-time-safe, same discipline as PluginRender: schedules a MIDI
   // event through a block cached on the main thread at prepare time (into
   // AUAudioUnit.scheduleMIDIEventBlock), no Objective-C message send, no ARC,
   // no allocation. `bytes` is a standard 1-3 byte MIDI message (note on/off,
   // channel 0). A no-op if the plugin never published a schedule block (an
   // effect with no MIDI input, or one that doesn't support it) - the node
   // degrades to rendering with no note input rather than crashing.
   void PluginScheduleMIDIEvent(PluginHandle* handle, int frameOffset, const unsigned char* bytes,
                                int byteCount);

   struct PluginParamInfo
   {
      unsigned long long address = 0;
      std::string displayName;
      float minValue = 0.0f;
      float maxValue = 1.0f;
      float defaultValue = 0.0f;
      std::string unit;
   };

   // The plugin's AUParameterTree, flattened (allParameters). Main thread only.
   int PluginParameterCount(PluginHandle* handle);
   bool PluginParameterInfo(PluginHandle* handle, int index, PluginParamInfo& out);
   bool PluginParameterInfoByAddress(PluginHandle* handle, unsigned long long address, PluginParamInfo& out);

   // Main thread only - AUParameter's setter is non-blocking and is the
   // supported way to drive a parameter from a host's own UI, so mapped params
   // go straight down this path from CookIfNeeded rather than through the
   // node's ParamMailbox (the plugin does its own smoothing). This is the one
   // deliberate exception to "every param reaches the audio thread through the
   // mailbox", and is why AudioPluginNode carries a documented
   // AUDIOPARAMSWEEPTEST baseline.
   void PluginSetParameter(PluginHandle* handle, unsigned long long address, float value);
   bool PluginGetParameter(PluginHandle* handle, unsigned long long address, float& outValue);

   // "Configure" / learn mode, the Ableton-style mapping gesture: while learn
   // is on, touching a control in the plugin's OWN editor window reports that
   // parameter's address here, and the node fills its next free mapping slot.
   //
   // Implemented with AUParameterTree's parameter observer, whose block is
   // called on an arbitrary thread - so it does nothing but store the address
   // into an atomic that PluginPollLearned drains from the main thread.
   // Parameter writes this host makes itself are tagged with the observer's own
   // token and therefore never echo back as a learned touch.
   void PluginBeginLearn(PluginHandle* handle);
   void PluginEndLearn(PluginHandle* handle);
   bool PluginPollLearned(PluginHandle* handle, unsigned long long& outAddress);

   // The plugin's own editor, in a separate native window (the app itself is
   // GLFW/ImGui/OpenGL and has no other NSWindow). Verified: a plain NSWindow
   // is created, displayed and dispatched to correctly with glfwPollEvents as
   // the only run-loop pump. The view comes from
   // -requestViewControllerWithCompletionHandler:, which is asynchronous, so
   // PluginOpenEditor returns true meaning "the request went out" and the
   // window appears a beat later.
   //
   // Closing the window (red button or PluginDestroy) routes back through
   // PluginCloseEditor so PluginEditorIsOpen never lies to the node.
   bool PluginOpenEditor(PluginHandle* handle, std::string& outError);
   void PluginCloseEditor(PluginHandle* handle);
   bool PluginEditorIsOpen(PluginHandle* handle);

   // True if any hosted plugin currently has an editor window on screen.
   bool AnyPluginEditorOpen();

   // Drains and dispatches pending main-run-loop work (AppKit events, plugin
   // editor redraws, XPC replies from an out-of-process AUv3) without blocking.
   // Main thread only. No-op if no editor window is open. Returns true if it
   // actually dispatched something.
   bool PumpPluginEditorEvents();

   // Saves the calling thread's current GL context and puts it back when the
   // scope ends. Wrap anything that can run a hosted plugin's UI code on the
   // UI thread. On Windows an editor that draws with its own OpenGL context
   // (Auto-Tune Pro, some iZotope / NI UIs) calls wglMakeCurrent while it
   // paints and does not restore ours, so every later GL call of the main
   // window lands in the plugin's context and Infinite looks frozen (R282).
   // That includes glfwPollEvents(), which dispatches the editor's WM_PAINT
   // and WM_TIMER. Does nothing on macOS and Linux (no plugin editor shares
   // our GL thread there). Main thread only; cheap.
   class PluginGlGuard
   {
   public:
      PluginGlGuard();
      ~PluginGlGuard();
      PluginGlGuard(const PluginGlGuard&) = delete;
      PluginGlGuard& operator=(const PluginGlGuard&) = delete;

   private:
      void* dc_ = nullptr;
      void* rc_ = nullptr;
   };

   // AUAudioUnit.fullState, keyed-archived and base64'd so it round-trips
   // through Patch.cpp's Text param (one backslash-escaped line, no length
   // cap). Returns false if the plugin publishes no state.
   bool PluginSaveState(PluginHandle* handle, std::string& outBase64);
   bool PluginRestoreState(PluginHandle* handle, const std::string& base64);

   // ---- MIDI input ----
   // Listens to every connected class-compliant MIDI source (Akai/Nektar/Pioneer
   // controllers all enumerate this way on macOS, no vendor driver needed) and
   // keeps a running table of the last value received for every (device,
   // channel, controller) triple seen, plus which one arrived most recently —
   // that's what MIDI Learn polls. Computed on Core MIDI's callback thread,
   // read the same lock-free-ish way as AudioLevels above.
   //
   // `device` identifies the physical source endpoint (its MIDIEndpointRef,
   // opaque otherwise) - two controllers both defaulting to channel 1 would
   // otherwise be indistinguishable, which is exactly the bug this fixes:
   // every binding is now scoped to the device it was learned on, not just
   // its channel/controller number. 0 = no device / wildcard-unbound.
   using MidiDeviceId = unsigned int;
   // Inside a plugin (PluginModeActive) the host is the only MIDI source: MidiStart lists it as this
   // device and the engine injects host events under it, so MIDI learn and bindings work in a DAW.
   // A binding learned on hardware in the app reattaches to it on first touch (MidiRebindStaleDevice).
   constexpr MidiDeviceId kMidiHostDevice = 1;
   constexpr const char* kMidiHostDeviceName = "Host";

   struct MidiCCValue
   {
      MidiDeviceId device = 0;
      int channel = -1;    // 0-15, -1 = none seen yet
      int controller = -1; // CC number 0-127, or note number for Note-On/Off
      bool isNote = false; // true if this came from a Note-On rather than a CC
      float value01 = 0.0f;
   };

   // Pitch bend and channel aftertouch have no CC number of their own, so they
   // live in the same (device, channel, controller) table under numbers just
   // above the CC range (0-127). MIDI learn, bindings and MidiRead need no
   // special case. Pitch bend is 14-bit scaled to 0..1 with centre 0.5;
   // aftertouch is 0..1. Poly aftertouch is not modelled.
   constexpr int kMidiControllerPitchBend = 128;
   constexpr int kMidiControllerAftertouch = 129;
   // MPE (R597). Per-note pressure and slide arrive as channel aftertouch and
   // CC74 on a member channel (zero-based 1..14), so the whole-channel tables
   // above already hold them per channel. These two virtual controllers, only
   // written while an MPE-enabled node is listening (MidiMpeEnabled), follow
   // the most recently moved member channel on (device, channel 0) so one
   // ordinary binding can read "the note being played" without knowing which
   // member channel it landed on.
   constexpr int kMidiControllerNotePressure = 130;
   constexpr int kMidiControllerNoteSlide = 131;
   constexpr int kMidiSlideCC = 74;
   inline std::string MidiBindingName(bool isNote, int controller)
   {
      if (!isNote && controller == kMidiControllerPitchBend) return "Pitch Bend";
      if (!isNote && controller == kMidiControllerAftertouch) return "Aftertouch";
      if (!isNote && controller == kMidiControllerNotePressure) return "Note Pressure";
      if (!isNote && controller == kMidiControllerNoteSlide) return "Note Slide";
      return std::string(isNote ? "Note " : "CC ") + std::to_string(controller);
   }

   // MPE state shared by all three MIDI backends: one switch, and the latest
   // pitch bend per channel (-1..+1, centre 0). Header-only so the platform
   // files need no new symbol. The MIDI thread writes, the audio thread reads;
   // relaxed atomics are enough because each value stands alone.
   inline std::atomic<int>& MidiMpeEnabledCount()
   {
      static std::atomic<int> sCount { 0 };
      return sCount;
   }
   inline bool MidiMpeEnabled() { return MidiMpeEnabledCount().load(std::memory_order_relaxed) > 0; }
   inline std::atomic<float>& MidiChannelBendSlot(int channel)
   {
      static std::atomic<float> sBend[16] = {};
      return sBend[channel & 15];
   }
   inline void MidiStoreChannelBend(int channel, float bendMinus1To1)
   {
      MidiChannelBendSlot(channel).store(bendMinus1To1, std::memory_order_relaxed);
   }
   inline float MidiChannelBend(int channel) { return MidiChannelBendSlot(channel).load(std::memory_order_relaxed); }
   // The latest pressure and slide (CC74) per channel, 0..1, for MIDI Notes
   // to stamp on the note playing there (2.15). Every channel is stored;
   // only MPE mode reads them.
   inline std::atomic<float>& MidiChannelPressureSlot(int channel)
   {
      static std::atomic<float> sPressure[16] = {};
      return sPressure[channel & 15];
   }
   inline std::atomic<float>& MidiChannelSlideSlot(int channel)
   {
      static std::atomic<float> sSlide[16] = {};
      return sSlide[channel & 15];
   }
   // The channel whose pressure or slide moved last: what a binding with no
   // voices reads as "the note being played".
   inline std::atomic<int>& MidiLastExpressionChannel()
   {
      static std::atomic<int> sChannel { 0 };
      return sChannel;
   }
   inline void MidiStoreChannelPressure(int channel, float v01)
   {
      MidiChannelPressureSlot(channel).store(v01, std::memory_order_relaxed);
      MidiLastExpressionChannel().store(channel & 15, std::memory_order_relaxed);
   }
   inline void MidiStoreChannelSlide(int channel, float v01)
   {
      MidiChannelSlideSlot(channel).store(v01, std::memory_order_relaxed);
      MidiLastExpressionChannel().store(channel & 15, std::memory_order_relaxed);
   }
   inline float MidiChannelPressure(int channel) { return MidiChannelPressureSlot(channel).load(std::memory_order_relaxed); }
   inline float MidiChannelSlide(int channel) { return MidiChannelSlideSlot(channel).load(std::memory_order_relaxed); }
   // Lower-zone member channels, zero-based. 0 is the master, 15 the upper-zone master.
   inline bool MidiIsMpeMemberChannel(int channel) { return channel >= 1 && channel <= 14; }
   inline float MidiBend14ToSigned(int lsb, int msb) { return (float)(((msb << 7) | lsb) - 8192) / 8192.0f; }

   // The last Program Change from any input (v0.6 2.35: a show set picks
   // its entry by program). One word: bits 11.. count messages, 7..10 the
   // channel, 0..6 the program. Stored by every platform's MIDI reader.
   inline std::atomic<uint32_t>& MidiProgramChangeSlot()
   {
      static std::atomic<uint32_t> sSlot { 0 };
      return sSlot;
   }
   inline void MidiStoreProgramChange(int channel, int program)
   {
      std::atomic<uint32_t>& slot = MidiProgramChangeSlot();
      uint32_t prev = slot.load(std::memory_order_relaxed);
      uint32_t next;
      do
         next = (((prev >> 11) + 1u) << 11) | ((uint32_t)(channel & 15) << 7) | (uint32_t)(program & 127);
      while (!slot.compare_exchange_weak(prev, next, std::memory_order_release, std::memory_order_relaxed));
   }
   // True once per new Program Change since `seen` (start it at 0).
   inline bool MidiPollProgramChange(uint32_t& seen, int& channel, int& program)
   {
      const uint32_t now = MidiProgramChangeSlot().load(std::memory_order_acquire);
      if ((now >> 11) == (seen >> 11))
         return false;
      seen = now;
      channel = (int)((now >> 7) & 15);
      program = (int)(now & 127);
      return true;
   }

   bool MidiStart(std::string& outError);
   void MidiStop();
   bool MidiIsRunning();
   std::string MidiDeviceSummary(); // comma-joined names of connected sources, for status text
   std::string MidiDeviceName(MidiDeviceId device); // "" if not currently connected
   // Per-source switch (Settings > Audio > MIDI Inputs). A source that is off drops its note and controller messages
   // before they reach any node; clock and transport still pass. On by default for every source.
   namespace MidiGate
   {
      inline std::mutex& Mutex() { static std::mutex m; return m; }
      inline std::unordered_set<MidiDeviceId>& Off() { static std::unordered_set<MidiDeviceId> s; return s; }
      inline std::atomic<int>& OffCount() { static std::atomic<int> n{ 0 }; return n; }
   }
   inline void MidiSetSourceEnabled(MidiDeviceId device, bool enabled)
   {
      std::lock_guard<std::mutex> lock(MidiGate::Mutex());
      if (enabled)
         MidiGate::Off().erase(device);
      else
         MidiGate::Off().insert(device);
      MidiGate::OffCount().store((int)MidiGate::Off().size());
   }
   inline bool MidiSourceEnabled(MidiDeviceId device)
   {
      if (MidiGate::OffCount().load() == 0)
         return true;
      std::lock_guard<std::mutex> lock(MidiGate::Mutex());
      return MidiGate::Off().count(device) == 0;
   }
   // Connected note sources, in a stable order, each with the id MidiNoteMessage.device carries. Empty when MIDI is not
   // started or nothing is plugged in (MidiDeviceSummary's text is not a test for that: it reads "no inputs connected").
   struct MidiSource
   {
      MidiDeviceId id = 0;
      std::string name;
   };
   std::vector<MidiSource> MidiListSources();

   // Injects raw MIDI bytes (Note On, Note Off, CC, Clock) into the MIDI subsystem
   // for benchmarks and tests, identically to hardware MIDI arrival.
   void MidiInjectBytes(const unsigned char* data, size_t len, MidiDeviceId device = 0);

   // Current value for a specific (device, channel, controller) binding.
   // Returns false (value left at 0) if that binding has never been seen.
   bool MidiRead(MidiDeviceId device, int channel, int controller, bool isNote, float& outValue01);

   // Re-points a saved binding whose device is not connected at a connected
   // device that has sent the same (channel, controller/note, isNote) this
   // session. Lets bindings saved with a device id that no longer exists
   // (pre-0.4.4 macOS saved a per-launch handle) reattach on first touch
   // instead of needing a re-learn. controller < 0 matches any note on the
   // channel (keyboard-mode bindings). Returns true if `device` changed.
   bool MidiRebindStaleDevice(MidiDeviceId& device, int channel, int controller, bool isNote);

   // The most recent CC/note touched on ANY connected source since the last
   // call — this is what a node in "Learn" mode polls each frame. Returns false
   // if nothing has moved since the last poll (consumed on read, like a queue
   // of depth 1, so two Learn-mode nodes don't both grab the same event and one
   // doesn't silently miss it while learning).
   bool MidiPollLastTouched(MidiCCValue& outLast);

   // Monotonically increasing count of Note-On events seen for a specific
   // (device, channel, note), for nodes that need to know *when* a new hit
   // happened rather than just the currently-held velocity (MidiRead only
   // reports the latter). Returns 0 if that note has never been hit.
   unsigned int MidiNoteHitCount(MidiDeviceId device, int channel, int note);

   // The most recent Note-On seen on a whole (device, channel), regardless of
   // which note - for "keyboard" nodes that report whichever key is currently
   // being played rather than one fixed pad note. hitSeq increments on every
   // Note-On so callers can tell a repeat of the same note from a held one.
   // Returns false (out left default) if that device/channel has never seen a note.
   struct MidiLastNote
   {
      int note = -1;
      float velocity01 = 0.0f;
      unsigned int hitSeq = 0;
   };

   bool MidiChannelLastNote(MidiDeviceId device, int channel, MidiLastNote& out);

   // ---- live note stream ---------------------------------------------------
   // Every Note-On and Note-Off, in order, for the MIDI Notes node to turn
   // into NoteEvents. This is a different shape of data from everything above
   // it: MidiRead/MidiChannelLastNote sample a *current value* under a mutex,
   // which is right for a modulator polled once a frame and wrong for a synth,
   // where a missed note-off is a stuck voice. So the note stream is its own
   // lock-free ring, written by the CoreMIDI read thread and readable from the
   // audio thread with no lock at all.
   //
   // Multiple consumers are supported by giving each one its own cursor rather
   // than a shared read index: the ring's write counter is monotonic, and a
   // consumer that has fallen more than the ring's capacity behind is skipped
   // forward to the oldest still-valid entry (dropping what it missed) instead
   // of reading torn data. Note-Off (0x80) and Note-On-with-velocity-0 both
   // arrive here as isNoteOn == false.
   struct MidiNoteMessage
   {
      MidiDeviceId device = 0;
      int channel = 0; // 0-15
      int note = 0;    // 0-127
      float velocity01 = 0.0f;
      bool isNoteOn = false;
   };

   // Pass the same `cursor` back on every call; initialise it to 0 and it will
   // be fast-forwarded to the live window on the first read. Returns how many
   // messages were written to `out`. Audio-thread safe: no locks, no
   // allocation.
   int MidiReadNotesSince(unsigned long long& cursor, MidiNoteMessage* out, int maxCount);

   // Current write position of the note ring - the value a consumer that only
   // wants *future* notes should seed its cursor with.
   unsigned long long MidiNoteStreamPosition();

   // ---- MIDI clock ---------------------------------------------------------
   // MIDI Clock (status byte 0xF8) is a realtime system message sent 24 times
   // per quarter note by a clock source (DJ mixer, drum machine, DAW) whenever
   // it's running - distinct from the CC/Note messages above. BPM isn't sent
   // directly; it's derived from the wall-clock spacing between pulses, smoothed
   // over a rolling window. 0xFA/0xFC (Start/Stop) reset that window so a
   // stopped-then-restarted clock doesn't average across the gap.
   bool MidiClockIsPresent(); // pulses seen within the last couple of seconds
   float MidiClockBpm();      // smoothed estimate; 0 if not enough pulses yet

   // ---- MIDI output (docs/plans/midi-out) ----------------------------------
   // Sends to a hardware or virtual MIDI destination. None of this is audio-thread
   // safe: the OS calls allocate and lock. The audio thread never calls it; it pushes
   // into a MidiOutSink (platform/common/MidiOutSink.h) whose own thread calls
   // MidiOutSend.
   struct MidiOutHandle;

   // Seconds on std::chrono::steady_clock's timeline. The one clock MidiOutSend's
   // deliverAtSeconds is expressed in, so callers need no OS time API.
   double MidiOutNowSeconds();

   // Name of the entry that publishes Infinite's own virtual source (macOS, Linux). It is
   // listed first by MidiOutListDevices where MidiOutVirtualAvailable() is true, and opening it
   // creates a source called "Infinite" that DAWs and other apps can subscribe to.
   constexpr const char* kMidiOutVirtualDevice = "Infinite (virtual)";

   // Names of the connected destinations, in a stable order, led by kMidiOutVirtualDevice
   // where available.
   std::vector<std::string> MidiOutListDevices();

   // Main thread. Opens the destination whose name matches exactly (saved names are
   // rebound by name on load; handles change every launch). Returns null and fills
   // outError if it is gone or cannot be opened.
   MidiOutHandle* MidiOutOpen(const std::string& name, std::string& outError);
   void MidiOutClose(MidiOutHandle* handle);

   // The MIDI-out thread only. `bytes` is one complete channel or system-realtime
   // message (1-3 bytes; SysEx is out of scope for v1). Delivered at deliverAtSeconds
   // (MidiOutNowSeconds timeline); a time in the past sends at once. macOS timestamps
   // the packet, Linux schedules it on an ALSA queue, Windows waits (at most ~20 ms)
   // before midiOutShortMsg, so Windows jitter is about 1 ms. Returns false if the
   // device vanished.
   bool MidiOutSend(MidiOutHandle* handle, const unsigned char* bytes, size_t len,
                    double deliverAtSeconds);

   // True where Infinite can publish its own "Infinite" virtual source that DAWs see
   // (macOS, Linux). False on Windows: WinMM cannot create one; loopMIDI is the answer.
   bool MidiOutVirtualAvailable();

   // ---- video recording ---------------------------------------------------
   struct RecorderHandle;

   // Encode choices for one take (the Output node's Encoding card). Defaults
   // reproduce the recorder's built-in behaviour: H.264 at ~0.30 bits per
   // pixel, AAC up to 160 kbps at the source rate. macOS honours every field;
   // Windows and Linux keep their fixed H.264/AAC path and ignore them.
   struct RecorderOptions
   {
      enum Codec { H264 = 0, HEVC = 1, ProRes = 2, MotionJpeg = 3 };
      enum RateMode { RateAuto = 0, RateBitrate = 1, RateQuality = 2 };
      enum Speed { SpeedGood = 0, SpeedRealtime = 1 };
      enum AudioCodec { Aac = 0, Alac = 1, Pcm = 2, Flac = 3, Opus = 4 };
      int codec = H264;
      int proresProfile = 4;    // 0 Proxy, 1 LT, 2 422, 3 HQ, 4 4444, 5 4444 XQ
      int rateMode = RateAuto;
      int videoBitrateKbps = 0; // RateBitrate: average bit rate
      int maxBitrateKbps = 0;   // 0 = no ceiling
      float quality = 0.75f;    // RateQuality and Motion JPEG: 0..1
      int keyInterval = 0;      // frames between keyframes, 0 = encoder's choice
      bool bFrames = true;      // frame reordering (B-frames) on or off
      int speed = SpeedGood;
      int audioCodec = Aac;
      int audioBitrateKbps = 0; // AAC/Opus, 0 = the best the encoder takes up to 160
      int audioChannels = 0;    // 0 = source, 1 mono, 2 stereo
      int audioRate = 0;        // 0 = source rate
      float audioVolume = 1.0f; // gain on every sample written
   };

   // audioPath is optional. When given, its samples are read independently of
   // any playback the Audio File node is doing and muxed in alongside the
   // video - recording does not depend on the file actually being audible.
   // When liveAudioSampleRate > 0, an audio track is configured to receive
   // streaming audio via RecorderAppendAudio.
   RecorderHandle* RecorderStart(const std::string& path, int width, int height,
                                 int fps, std::string& outError,
                                 const std::string& audioPath = std::string(),
                                 bool loopAudio = true,
                                 double liveAudioSampleRate = 0.0,
                                 int liveAudioChannels = 2,
                                 bool proRes4444 = false,
                                 const RecorderOptions* options = nullptr);
   // proRes4444 writes Apple ProRes 4444 with the frame's alpha kept (a .mov
   // only). macOS only: the other platforms refuse it through outError.
   // `pixels` is BGRA8 bottom-up by default - the GPU's native glReadPixels
   // format (GL_BGRA/GL_UNSIGNED_INT_8_8_8_8_REV) on essentially all desktop
   // GPUs, which turns the readback into a straight blit instead of a
   // driver-side conversion. See RecorderSetInputIsBgra below for the RGBA
   // fallback path.
   bool RecorderAppend(RecorderHandle* handle, const std::vector<unsigned char>& pixels);

   // Tells the recorder whether pixels handed to RecorderAppend for the rest
   // of this take are BGRA8 (the default assumed at RecorderStart) or RGBA8 -
   // the fallback a caller uses when its GPU driver rejects a native BGRA
   // glReadPixels. Call before the first RecorderAppend of the take; the
   // format is fixed for the take's whole duration once appends begin.
   void RecorderSetInputIsBgra(RecorderHandle* handle, bool isBgra);

   // Hands the caller a buffer from the recorder's own pool, already sized
   // width*height*4. Recycling these is what lets the render thread hand off
   // ownership instead of copying into the encoder's memory on the spot.
   std::vector<unsigned char> RecorderAcquireFrameBuffer(RecorderHandle* handle);

   // Takes ownership. `repeatCount` writes the same frame that many times, for
   // the constant-frame-rate padding case; 1 is the normal path.
   bool RecorderAppend(RecorderHandle* handle, std::vector<unsigned char>&& pixels,
                       int repeatCount = 1);

   // Frames handed to the encoder that it has not written yet.
   int RecorderPendingFrameCount(RecorderHandle* handle);
   // Frames the encoder could not accept and discarded, for the whole take.
   int RecorderDroppedFrameCount(RecorderHandle* handle);

   // Test-only: overrides the queue's byte-budget admission ceiling (normally
   // a fixed 256MB) for this handle. Real hardware encoders drain fast enough
   // that reproducing a genuine over-budget rejection in a self-test needs an
   // artificially small ceiling rather than an artificially slow consumer -
   // see RunRecExportTest's `starved` variant in main.cpp.
   void RecorderSetTestQueueByteBudget(RecorderHandle* handle, size_t bytes);

   // Appends interleaved float audio frames to the movie's audio track.
   bool RecorderAppendAudio(RecorderHandle* handle, const float* interleavedSamples, int numFrames);

   // Drains the encoder queue and joins its worker before returning, so the
   // movie is complete rather than truncated. outFrameCount/outDroppedCount,
   // if given, are filled with the final totals after that drain - reading
   // RecorderFrameCount() beforehand can race the worker's last few writes.
   bool RecorderStop(RecorderHandle* handle, std::string& outError,
                     int* outFrameCount = nullptr, int* outDroppedCount = nullptr);

   // Aborts a take instead of finishing it: discards every frame still queued
   // for the encoder, skips the flush/finalize entirely, and deletes the
   // partial output file. Returns as fast as the encoder can be unblocked -
   // at worst one in-flight frame - where RecorderStop's cost scales with
   // however deep the queue happens to be. That difference is the whole
   // point: an offline render can queue frames far faster than the encoder
   // drains them, so routing Cancel through RecorderStop made cancelling a
   // long take take about as long as finishing it. The handle is destroyed
   // either way; nothing usable is left behind on disk.
   void RecorderCancel(RecorderHandle* handle);

   // Whether an append of `bytes` would be admitted right now, or dropped by
   // the encoder queue's byte-budget ceiling. The live path has no use for
   // this - it cannot stall a real-time take, so it accepts the drop - but an
   // offline render must never drop a frame it has already advanced the
   // transport and the audio clock for, so it asks first and waits instead.
   bool RecorderQueueHasRoom(RecorderHandle* handle, size_t bytes);

   // Pushes whatever live audio is parked in the recorder's own backlog into
   // the writer, if the writer will take it now. RecorderAppendAudio already
   // tries this on every append, so a take that keeps appending never needs
   // to call it - but a caller that has STOPPED appending (an offline render
   // waiting for the video queue to drain) does: on macOS the writer holds
   // the video input not-ready until the audio track catches up, and the only
   // thing that ever flushed parked audio was the next append. Waiting for
   // the encoder while the encoder waits for audio nobody will hand it is a
   // deadlock, and this is what breaks it. No-op where the platform's writer
   // takes audio synchronously (Windows).
   void RecorderFlushPendingAudio(RecorderHandle* handle);

   // One-line snapshot of the recorder's internal state - writer status, both
   // inputs' readiness, queue depth, audio backlog. Diagnostic only: the
   // difference between "the encoder is slow" and "the encoder is wedged" is
   // invisible from outside, and a stalled offline render is exactly when it
   // matters.
   // Asks the encoder to drain whatever is queued, right now, without waiting
   // for the writer to hand out a readiness callback.
   //
   // The macOS encoder runs off AVAssetWriterInput's pull API
   // (requestMediaDataWhenReadyOnQueue:), whose contract is that the block is
   // re-invoked when an input that went not-ready becomes ready again. In an
   // offline render that re-invocation has been observed never to arrive: the
   // video input reports not-ready with the writer still in
   // AVAssetWriterStatusWriting, its audio track fully written and ahead of
   // the picture, one frame queued, and every encoder thread idle. Nothing
   // else in the process is waiting on anything - the take simply stops.
   //
   // A live take rides through it (its next append re-arms the queue, and it
   // drops frames rather than waiting); an offline take cannot, because it
   // stops appending precisely while it waits for room. So the waiting side
   // kicks the encoder itself rather than trusting the callback to come.
   // Cheap and idempotent: a kick with nothing to drain returns immediately.
   void RecorderKickEncoder(RecorderHandle* handle);

   // Marks the take's audio track complete without finishing the video track
   // or the file. Only meaningful for an offline render, whose audio is
   // generated on a fixed budget and therefore finishes before the picture
   // does: the writer will not take more video while it is still expecting
   // audio for that stretch of the timeline, so the last frames of a take
   // whose audio has run out cannot be written until the audio input is
   // told there is no more coming. Idempotent, and appending audio after it
   // is a no-op rather than an error.
   void RecorderFinishAudioInput(RecorderHandle* handle);

   std::string RecorderDebugState(RecorderHandle* handle);
   int RecorderFrameCount(RecorderHandle* handle);

   // Inspects a finished recording. Used by the audio-mux self-test, and handy
   // for the UI later if recording ever needs to report back what it actually
   // wrote rather than what was asked for.
   struct MovieInfo
   {
      bool hasVideo = false;
      bool hasAudio = false;
      double duration = 0.0;
      int frameCount = 0;
      // Per-track durations, not just the asset's overall one (which is the
      // longer of the two). An export that wrote all its video but lost part
      // of its audio - or the reverse - has a perfectly plausible overall
      // duration and two tracks that disagree; this is the only way to see
      // that from outside the process.
      double videoDuration = 0.0;
      double audioDuration = 0.0;
   };
   MovieInfo InspectMovie(const std::string& path);

   // ---- Syphon inter-app video sharing ------------------------------------
   struct SyphonServerHandle;
   struct SyphonClientHandle;

   struct SyphonServerInfo
   {
      std::string appName;
      std::string serverName;
      std::string uuid;
   };

   // Syphon Server (Broadcast)
   SyphonServerHandle* SyphonServerCreate(const std::string& serverName);
   void SyphonServerUpdateName(SyphonServerHandle* handle, const std::string& serverName);
   void SyphonServerPublish(SyphonServerHandle* handle, unsigned int textureId, int width, int height, bool flipped = false);
   // True only when some receiver is known to be reading this server. Never
   // a guess: where the backend cannot see receivers it returns false, and
   // SyphonServerCanReportClients() says so.
   bool SyphonServerHasClients(SyphonServerHandle* handle);
   // Whether SyphonServerHasClients can see receivers at all. macOS (Syphon)
   // yes. Windows (Spout: receivers just read shared memory, no handshake)
   // and Linux (no sharing backend) no, so a UI must say "not reported"
   // rather than "waiting".
   bool SyphonServerCanReportClients();
   void SyphonServerDestroy(SyphonServerHandle* handle);

   // Syphon Directory & Client (Receiver)
   std::vector<SyphonServerInfo> SyphonGetAvailableServers();
   SyphonClientHandle* SyphonClientCreate();
   bool SyphonClientConnect(SyphonClientHandle* handle, const std::string& appName, const std::string& serverName, const std::string& uuid = "");
   bool SyphonClientIsConnected(SyphonClientHandle* handle);
   bool SyphonClientHasNewFrame(SyphonClientHandle* handle);
   // Returns the GL_TEXTURE_RECTANGLE texture name and dimensions from the latest Syphon frame, or 0 if none.
   unsigned int SyphonClientGetFrameTexture(SyphonClientHandle* handle, int& outWidth, int& outHeight);
   void SyphonClientDestroy(SyphonClientHandle* handle);

   // macOS Native Document Opening (Finder / AppleEvents)
   // Must be called before glfwInit() so the delegate methods exist on
   // GLFWApplicationDelegate by the time GLFW installs it as NSApp's delegate.
   void InitDocumentHandlingPreGlfw();
   // Must be called after glfwInit() to reinstall the Apple Event handler that
   // AppKit's -[NSApplication finishLaunching] (run inside glfwInit) clobbers.
   void InitDocumentHandlingPostGlfw();
   bool PollPendingOpenFile(std::string& outPath);

   // Single-instance launch. Call once at startup, before creating the window.
   // Returns true when this process should carry on as the app; false when a
   // running Infinite has been handed `patchPath` and this one should exit.
   // macOS always returns true: Launch Services already routes a second open to
   // the running app (see PollPendingOpenFile).
   bool ForwardOpenToRunningInstance(const std::string& patchPath);

   // ---- live camera input (for Video In node) -----------------------------
   struct CameraDeviceInfo
   {
      std::string uniqueId;
      std::string localizedName;
      bool isDefault = false;
   };

   enum class CameraResolution
   {
      Auto = 0,
      Res1080p,
      Res720p,
      Res480p,
      Count
   };

   struct CameraHandle;

   // Camera permission as the OS reports it right now. Read-only: never
   // raises a permission prompt (CameraOpen is what asks, on macOS). Windows
   // and Linux have no per-app prompt on this path, so they always answer
   // Authorized and a missing/blocked device surfaces from CameraOpen instead.
   enum class CameraAuthorization
   {
      Authorized,
      Denied,
      Restricted,
      NotDetermined,
   };
   CameraAuthorization CameraAuthorizationStatus();

   std::vector<CameraDeviceInfo> CameraListDevices();
   CameraHandle* CameraOpen(const std::string& deviceId, CameraResolution res, bool mirrorX, std::string& outError);
   void CameraClose(CameraHandle* handle);
   bool CameraIsRunning(CameraHandle* handle);
   void CameraSetMirror(CameraHandle* handle, bool mirrorX);
   void CameraSetResolution(CameraHandle* handle, CameraResolution res);

   // Drains the latest frame into outPixels (RGBA8, GL bottom-up).
   // Returns true only when a new frame was received and written.
   bool CameraReadFrame(CameraHandle* handle, std::vector<unsigned char>& outPixels,
                        int& outWidth, int& outHeight, unsigned long long& outFrameSeq);

   // ---- networking (update checker) ----------------------------------------

   // Hands a URL to the OS's default browser. Fire-and-forget: there is no
   // success callback, and a malformed or non-http(s) URL is dropped rather
   // than passed through, so this can never be used to launch a local
   // executable by way of a file:// or shell URL.
   void OpenExternalUrl(const std::string& url);

   // Shows `path` selected in the OS file manager (Finder / Explorer). Used by
   // the render queue's "Reveal" - the one thing a finished export wants that
   // the app itself can't show. Fire-and-forget and deliberately narrow: it
   // only ever selects an existing file in its own folder, it never opens or
   // executes it, and a path that does not exist is dropped.
   void RevealInFileManager(const std::string& path);

   // Opens a finished render in the app the OS plays it with (QuickTime, Photos,
   // Films & TV, the desktop's video player) - Blender's Render > View Animation.
   // Narrower than an open verb: only video and image extensions pass, so a path
   // can never launch a program, and a missing file is dropped.
   inline bool IsPlayableMediaPath(const std::string& path)
   {
      const size_t dot = path.find_last_of('.');
      if (path.empty() || dot == std::string::npos)
         return false;
      std::string ext = path.substr(dot + 1);
      for (char& c : ext)
         c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      static const char* const kPlayable[] = { "mp4", "mov", "m4v", "png", "jpg", "jpeg", "exr", "tif", "tiff", "webm", "gif" };
      for (const char* k : kPlayable)
         if (ext == k)
            return true;
      return false;
   }
   void OpenMediaInDefaultApp(const std::string& path);
   void RevealInFileManager(const std::string& path);

   // What the system clipboard holds that a chat can attach. Files copied in the file manager come back as
   // paths (empty when there are none). A copied picture comes back as PNG bytes when the clipboard has them,
   // else as RGBA8 rows top-down with its size; false when the clipboard holds no picture.
   std::vector<std::string> ClipboardFiles();
   bool ClipboardImage(std::vector<unsigned char>& outPng, std::vector<unsigned char>& outRgba, int& outW, int& outH);
   // Puts a picture on the system clipboard (PNG bytes; Windows also gets a CF_DIB from the RGBA8 top-down rows), so
   // other apps paste it. False when the clipboard refused it.
   bool SetClipboardImage(const std::vector<unsigned char>& png, const std::vector<unsigned char>& rgba, int w, int h);
   // A number that changes whenever any app changes the system clipboard (macOS NSPasteboard changeCount, Windows
   // clipboard sequence number), so a paste can tell whether something newer than its own copy is there. 0 when the
   // system has no such number (Linux: wl-paste and xclip expose none); callers then compare the clipboard's bytes.
   uint64_t ClipboardChangeCount();

   // Which app double-clicking a patch launches, against this running copy. Several copies of Infinite on one
   // machine (an old download, a build folder) share one identity, and the OS picks among them by version number
   // or at random, so a patch can open in an old copy where fixed bugs look unfixed. Asked once at launch.
   struct PatchOpener
   {
      std::string self;            // this copy: the .app bundle (macOS), Infinite.exe (Windows), the AppImage (Linux)
      std::string opener;          // what double-click launches; empty when nothing is registered
      std::string version;         // the opener's version when it can be read
      bool isSelf = false;         // opener is this copy
      bool otherApp = false;       // opener is not Infinite at all - the user chose it, never offered
      bool selfTemporary = false;  // this copy runs from a disk image / translocation / AppImage mount - never offered
   };
   // False when the OS could not be asked; `out` is then not meaningful.
   bool QueryPatchOpener(PatchOpener& out);
   // Makes this copy the patch opener, only ever on the user's click. macOS: unregisters `current.opener` from
   // Launch Services and registers this bundle (the default is kept per bundle id, so a path cannot be chosen).
   // Windows: per-user HKCU ProgId for .infinite (never .inf - Windows' own driver-setup type). Linux: a ~/.local
   // desktop entry + MIME type for this AppImage, set as the xdg-mime default. Re-queries afterwards and fails with a readable reason if the OS kept
   // the other copy (Windows keeps a user's own "Open with" choice).
   bool MakeThisCopyPatchOpener(const PatchOpener& current, std::string& outError);

   // In-place update, the way Sparkle and Squirrel do it: the new version replaces this copy where it is, so old
   // copies never pile up (each manual download used to leave one behind, and the OS opened patches with whichever).
   // False + a readable reason when this copy cannot be replaced: a disk image, a translocated or temp location, a
   // folder this account cannot write. The caller then falls back to opening the download page.
   bool CanSelfUpdate(std::string& whyNot);
   // Checks the verified download and stages it beside this copy without touching this copy. `payload` is the DMG
   // (macOS), the folder unpacked from the zip that holds Infinite.exe (Windows), or the AppImage (Linux).
   // `version` is the release's ("0.5.1", no "v"); a payload carrying any other version is refused.
   bool PrepareSelfUpdate(const std::string& payload, const std::string& version, std::string& outError);
   // Starts a helper that waits for this process to exit, swaps the staged copy in (restoring this one if the swap
   // fails) and, when `relaunch`, starts the new copy. The caller then quits normally.
   bool LaunchSelfUpdateHelper(bool relaunch, std::string& outError);
   // Any thread. True makes a PrepareSelfUpdate in progress stop its tool and fail; false clears that.
   void CancelSelfUpdate(bool cancel);
   // Takes (and keeps until the process exits) the per-user "I am updating" lock; false when another Infinite holds it.
   bool LockSelfUpdate();
   // Whether a ready update may be swapped in on an ordinary quit: not where the swap can be caught half done by a
   // quick reopen (Windows copies file by file), nor while another copy of this bundle is still running (macOS).
   bool CanApplyUpdateOnQuit();

   // Blocking HTTPS GET. Call from a worker thread, never the render or audio
   // thread. Returns false on any transport, TLS, or non-2xx failure and fills
   // outError; outBody is only valid when it returns true. Bounded by
   // timeoutSeconds and a hard response-size cap so a hung or hostile endpoint
   // can't stall or balloon the caller.
   bool HttpGet(const std::string& url, const std::string& userAgent,
                std::string& outBody, std::string& outError,
                int timeoutSeconds = 10);

   // Streams an HTTPS GET to `destPath` (no size cap, nothing held in memory).
   // Call from a worker thread. `progress(done, total)` runs on the calling
   // thread as bytes arrive (total is 0 when the server does not say); return
   // false from it to cancel. Returns false on any failure, cancel or non-2xx and
   // fills outError; a partial destPath is deleted. timeoutSeconds bounds the
   // whole transfer.
   using HttpProgress = std::function<bool(uint64_t done, uint64_t total)>;
   bool HttpDownload(const std::string& url, const std::string& userAgent,
                     const std::string& destPath, const HttpProgress& progress,
                     std::string& outError, int timeoutSeconds = 600);

   // Blocking/streaming HTTP(S) POST with JSON body and optional Bearer token.
   // Call from a worker thread. `onChunk(bytes)` runs as response bytes arrive;
   // returning false cancels the request. Fills `outStatus` on any HTTP response
   // (even 4xx/5xx) and `outBodyOnError` on non-2xx if small, so callers can
   // inspect server error payloads without logging secrets.
   using HttpStreamChunk = std::function<bool(const std::string& chunk)>;
   bool HttpPostStream(const std::string& url, const std::string& jsonBody,
                       const std::string& bearerToken, const HttpStreamChunk& onChunk,
                       int& outStatus, std::string& outErrorBody,
                       std::string& outError, int timeoutSeconds = 60);

   // OS keychain / credential manager storage for API keys (never stored in config/logs).
   bool SecretStore(const std::string& account, const std::string& secret);
   bool SecretLoad(const std::string& account, std::string& outSecret);
   bool SecretClear(const std::string& account);

   // ---- output/projector window (Windows only) ----------------------------
   // Windows has no OS-level "make this app window fullscreen" affordance -
   // maximise keeps the title bar and taskbar, and an ordinary window stays
   // activatable/non-topmost in the normal Z-order, so it drops behind the
   // editor the moment focus moves back to it. macOS instead gets a real
   // fullscreen Space via NSWindow (handled entirely with GLFW_DECORATED/
   // GLFW_FLOATING window attribs in main.cpp, no Platform.mm entry point
   // needed), so these are declared for _WIN32 only - Platform.mm provides
   // no definition and none should be added.
   //
   // Windows projector policy: a normal decorated window while the user is
   // positioning it, then borderless + HWND_TOPMOST on fullscreen instead of
   // exclusive fullscreen. SWP_NOACTIVATE means the editor keeps keyboard
   // focus while the output stays visible on the other display.
#if defined(_WIN32)
   // Applies the borderless/topmost/cursor policy above. When w/h are both
   // > 0 the window is also moved and resized to exactly that virtual-screen
   // rect in the SAME SetWindowPos that applies the style change; otherwise
   // position and size are left alone.
   //
   // That combined call is not a convenience - it is the fix for a real
   // Windows-only defect. glfwSetWindowSize sets the CLIENT area, so sizing a
   // still-decorated window to the monitor's full video mode and only then
   // stripping the frame leaves a borderless window bigger than the monitor,
   // overhanging bottom-right. macOS has no equivalent problem: its
   // GLFW_DECORATED path keeps the content rect fixed when the frame goes
   // away, so main.cpp's non-Windows branch deliberately still sizes first.
   void ConfigureOutputWindow(GLFWwindow* window, bool borderless, bool topmost, bool hideCursor,
                              int x = 0, int y = 0, int w = 0, int h = 0);
   void ReassertOutputWindowTopmost(GLFWwindow* window);
   void SetWindowIconFromResource(GLFWwindow* window);

   // The process's command line as UTF-8 (CommandLineToArgvW). main()'s argv
   // is in the ANSI code page, so a patch double-clicked in a folder with an
   // accented or CJK name would arrive as a path no loader can open.
   std::vector<std::string> CommandLineUtf8();
#endif
}


