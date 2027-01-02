#include <sys/file.h>
#include <signal.h>
#include "platform/PluginCrashGuard.h"
#include "Platform.h"
#include "BenchMediaIo.h"
#include "PluginVST3.h"
#include "common/MidiCC14.h"
#include "AppPaths.h"
#include <sys/stat.h>
#include <ctime>
#include <algorithm>
#include <atomic>
#include <memory>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <sstream>

#import <objc/runtime.h>
#import <Cocoa/Cocoa.h>
#import <Security/Security.h>
#import <dispatch/dispatch.h>
#import <CoreGraphics/CoreGraphics.h>

// The crawler (INFINITE_NO_DIALOGS) clicks every Open/Save button: a file dialog then answers Cancel at once.
static NSModalResponse PanelRunModal(NSSavePanel* panel)
{
   if (getenv("INFINITE_NO_DIALOGS") != nullptr)
      return NSModalResponseCancel;
   return [panel runModal];
}
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <AVFoundation/AVFoundation.h>
#import <ModelIO/ModelIO.h>
#import <Vision/Vision.h>
#import <Accelerate/Accelerate.h>
#import <CoreMedia/CoreMedia.h>
#include "core/Provenance.h"
#import <CoreVideo/CoreVideo.h>
#import <CoreMIDI/CoreMIDI.h>
#import <CoreAudio/CoreAudio.h>
#import <AudioToolbox/AudioToolbox.h>
// Plugin hosting only: AUAudioUnit's view-controller category and the
// AUGenericViewController fallback both live here, not in AudioToolbox.
#import <CoreAudioKit/CoreAudioKit.h>
#import <OpenGL/OpenGL.h>
#import <OpenGL/gl3.h>
#import <Syphon/SyphonOpenGLServer.h>
#import <Syphon/SyphonOpenGLClient.h>
#import <Syphon/SyphonServerDirectory.h>
#import <Syphon/SyphonOpenGLImage.h>

#include <cstdlib>
#include <cstring>
#include <mach-o/dyld.h> // _NSGetExecutablePath, for ExecutablePath()
#include <mach/mach.h> // task_info, for Platform::ProcessRssMb()
#include <mach/mach_time.h> // mach_timebase_info, for AudioWorkerJoin's time constraint
#include <mach/thread_policy.h>
#include <os/workgroup.h> // AudioWorkerJoin
#include <sys/sysctl.h> // sysctlbyname, for Platform::HwModelString()
#include <cmath>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <unordered_map>

// Backs Platform::PollTrackpadMagnificationDelta(). NSMagnificationGesture-
// Recognizer's `magnification` property is a running total from the start
// of the current gesture, not a per-callback delta, so this tracks the last
// value seen and reports the difference - resetting the baseline to 0 at
// NSGestureRecognizerStateBegan, same as reading `event.magnification`
// would give for a raw scrollWheel-style event.
static std::atomic<double> gPendingTrackpadMagnification{0.0};

@interface InfiniteMagnifyGestureHandler : NSObject
@property(nonatomic, assign) CGFloat lastMagnification;
- (void)handleMagnify:(NSMagnificationGestureRecognizer*)recognizer;
@end

@implementation InfiniteMagnifyGestureHandler
- (void)handleMagnify:(NSMagnificationGestureRecognizer*)recognizer
{
   if (recognizer.state == NSGestureRecognizerStateBegan)
      self.lastMagnification = 0.0;
   const CGFloat delta = recognizer.magnification - self.lastMagnification;
   self.lastMagnification = recognizer.magnification;
   // std::atomic<double> has no fetch_add pre-C++20 - accumulate via CAS loop.
   double expected = gPendingTrackpadMagnification.load(std::memory_order_relaxed);
   while (!gPendingTrackpadMagnification.compare_exchange_weak(
      expected, expected + (double)delta, std::memory_order_relaxed))
   {
   }
}
@end

// Backs Platform::PollTrackpadRotationDelta(): the same running-total-to-delta
// bookkeeping for NSRotationGestureRecognizer (degrees). Both recognizers are
// allowed to run at once, so a pinch that also turns still zooms.
static std::atomic<double> gPendingTrackpadRotation{0.0};

@interface InfiniteRotateGestureHandler : NSObject <NSGestureRecognizerDelegate>
@property(nonatomic, assign) CGFloat lastRotation;
- (void)handleRotate:(NSRotationGestureRecognizer*)recognizer;
@end

@implementation InfiniteRotateGestureHandler
- (void)handleRotate:(NSRotationGestureRecognizer*)recognizer
{
   if (recognizer.state == NSGestureRecognizerStateBegan)
      self.lastRotation = 0.0;
   const CGFloat delta = recognizer.rotationInDegrees - self.lastRotation;
   self.lastRotation = recognizer.rotationInDegrees;
   double expected = gPendingTrackpadRotation.load(std::memory_order_relaxed);
   while (!gPendingTrackpadRotation.compare_exchange_weak(
      expected, expected + (double)delta, std::memory_order_relaxed))
   {
   }
}
- (BOOL)gestureRecognizer:(NSGestureRecognizer*)a shouldRecognizeSimultaneouslyWithGestureRecognizer:(NSGestureRecognizer*)b
{
   return YES;
}
@end

namespace
{
   // One display's refresh clock for projector pacing (see
   // Platform::WaitForDisplayRefresh). The CVDisplayLink callback runs on its
   // own high-priority thread once per refresh of `display` and only bumps
   // `ticks`; the main thread sleeps on `cv` until the tick it wants.
   // CVDisplayLink is deprecated from macOS 15 in favour of
   // NSScreen.displayLink, which needs macOS 14 - the deployment target is 11.
   struct DisplayRefreshClock
   {
      CVDisplayLinkRef link = nullptr;
      CGDirectDisplayID display = kCGNullDirectDisplay;
      std::mutex mutex;
      std::condition_variable cv;
      uint64_t ticks = 0;      // guarded by mutex
      uint64_t lastReturn = 0; // main thread only
      bool haveLast = false;   // main thread only
   };
   DisplayRefreshClock gRefreshClock;

   CVReturn DisplayRefreshTick(CVDisplayLinkRef, const CVTimeStamp*, const CVTimeStamp*,
                               CVOptionFlags, CVOptionFlags*, void* context)
   {
      auto* clock = static_cast<DisplayRefreshClock*>(context);
      {
         std::lock_guard<std::mutex> lock(clock->mutex);
         clock->ticks++;
      }
      clock->cv.notify_all();
      return kCVReturnSuccess;
   }
}

namespace Platform
{
   std::vector<std::string> PreferredLanguages()
   {
      std::vector<std::string> out;
      @autoreleasepool
      {
         for (NSString* lang in [NSLocale preferredLanguages])
            out.emplace_back([lang UTF8String]);
      }
      return out;
   }

   void PreventAppNap()
   {
      // The returned token must be retained for the activity to stay in
      // effect - letting it deallocate ends the opt-out immediately, so it
      // is stashed in a static rather than a local.
      static id sActivityToken = nil;
      if (sActivityToken != nil)
         return;
      sActivityToken = [[NSProcessInfo processInfo]
         beginActivityWithOptions:(NSActivityUserInitiated | NSActivityLatencyCritical)
                            reason:@"continuous node-graph rendering"];
   }

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
   bool WaitForDisplayRefresh(int x, int y, double refreshHz, int intervals)
   {
      if (refreshHz <= 0.0 || intervals < 1)
         return false;
      // GLFW's Cocoa monitor positions are CGDisplayBounds, the same global
      // top-left-origin space CGGetDisplaysWithPoint takes.
      CGDirectDisplayID display = kCGNullDirectDisplay;
      uint32_t found = 0;
      if (CGGetDisplaysWithPoint(CGPointMake(x + 1, y + 1), 1, &display, &found) != kCGErrorSuccess || found == 0)
         return false;

      DisplayRefreshClock& clock = gRefreshClock;
      if (clock.link == nullptr)
      {
         if (CVDisplayLinkCreateWithCGDisplay(display, &clock.link) != kCVReturnSuccess || clock.link == nullptr)
         {
            clock.link = nullptr;
            return false;
         }
         CVDisplayLinkSetOutputCallback(clock.link, DisplayRefreshTick, &clock);
         clock.display = display;
         clock.haveLast = false;
      }
      else if (clock.display != display)
      {
         // The primary Output moved displays: follow its refresh, new phase.
         CVDisplayLinkSetCurrentCGDisplay(clock.link, display);
         clock.display = display;
         clock.haveLast = false;
      }
      if (!CVDisplayLinkIsRunning(clock.link))
      {
         CVDisplayLinkStart(clock.link);
         clock.haveLast = false;
      }

      std::unique_lock<std::mutex> lock(clock.mutex);
      uint64_t target = clock.haveLast ? clock.lastReturn + (uint64_t)intervals : clock.ticks + 1;
      if (clock.ticks >= target)
         target = clock.ticks + 1; // late for that refresh: take the next, never mid-scanout
      // A stalled link (display asleep or unplugged) must not hang the app:
      // give up after a few periods and let this frame go unpaced.
      const auto timeout = std::chrono::duration<double>(((double)intervals + 3.0) / refreshHz + 0.05);
      const bool ok = clock.cv.wait_for(lock, timeout, [&] { return clock.ticks >= target; });
      clock.lastReturn = clock.ticks;
      clock.haveLast = ok;
      return ok;
   }

   void StopDisplayRefreshClock()
   {
      DisplayRefreshClock& clock = gRefreshClock;
      if (clock.link == nullptr)
         return;
      // Not under the mutex: CVDisplayLinkStop waits for an in-flight
      // callback, which takes that mutex.
      CVDisplayLinkStop(clock.link);
      CVDisplayLinkRelease(clock.link);
      clock.link = nullptr;
      clock.display = kCGNullDirectDisplay;
      clock.haveLast = false;
   }
#pragma clang diagnostic pop

   double ProcessRssMb()
   {
      mach_task_basic_info_data_t info;
      mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
      const kern_return_t kr = task_info(mach_task_self(), MACH_TASK_BASIC_INFO,
                                          (task_info_t)&info, &count);
      if (kr != KERN_SUCCESS)
         return -1.0;
      return (double)info.resident_size / (1024.0 * 1024.0);
   }

   double ProcessFootprintMb()
   {
      task_vm_info_data_t info;
      mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
      const kern_return_t kr = task_info(mach_task_self(), TASK_VM_INFO,
                                          (task_info_t)&info, &count);
      if (kr != KERN_SUCCESS)
         return -1.0;
      return (double)info.phys_footprint / (1024.0 * 1024.0);
   }

   std::string HwModelString()
   {
      char model[256] = {0};
      size_t size = sizeof(model);
      if (sysctlbyname("hw.model", model, &size, nullptr, 0) != 0)
         return "unknown";
      return std::string(model);
   }

   double PollTrackpadMagnificationDelta()
   {
      static InfiniteMagnifyGestureHandler* sHandler = nil;
      if (sHandler == nil)
      {
         // GLFW creates its window lazily during glfwCreateWindow(), so the
         // first several calls (before the main loop starts) find no key
         // window yet - retried every call (cheap) until one exists rather
         // than requiring a separate init hook.
         NSWindow* window = [NSApp keyWindow] ?: [NSApp mainWindow];
         if (window == nil || window.contentView == nil)
            return 0.0;
         sHandler = [[InfiniteMagnifyGestureHandler alloc] init];
         NSMagnificationGestureRecognizer* recognizer = [[NSMagnificationGestureRecognizer alloc]
            initWithTarget:sHandler action:@selector(handleMagnify:)];
         [window.contentView addGestureRecognizer:recognizer];
      }
      return gPendingTrackpadMagnification.exchange(0.0, std::memory_order_relaxed);
   }

   double PollTrackpadRotationDelta()
   {
      static InfiniteRotateGestureHandler* sHandler = nil;
      if (sHandler == nil)
      {
         // Same lazy attach as the pinch: the GLFW window appears after the first calls.
         NSWindow* window = [NSApp keyWindow] ?: [NSApp mainWindow];
         if (window == nil || window.contentView == nil)
            return 0.0;
         sHandler = [[InfiniteRotateGestureHandler alloc] init];
         NSRotationGestureRecognizer* recognizer = [[NSRotationGestureRecognizer alloc]
            initWithTarget:sHandler action:@selector(handleRotate:)];
         recognizer.delegate = sHandler;
         [window.contentView addGestureRecognizer:recognizer];
      }
      return gPendingTrackpadRotation.exchange(0.0, std::memory_order_relaxed);
   }

   // The crashreporter daemon writes the `.ips` report without app-side
   // setup. The one thing installed here names the plugin the crashing thread
   // was inside (PluginCrashGuard), then steps aside: SA_RESETHAND puts the
   // default action back, the faulting instruction runs again on return, and
   // the process dies exactly as it would have, report included. Nothing is
   // caught or resumed.
   static void PluginCrashSignal(int sig)
   {
      PluginCrashGuard::NoteCrash();
      if (gCrashHook != nullptr)
         gCrashHook(sig);
   }

   void InstallCrashHandler()
   {
      struct sigaction sa = {};
      sa.sa_handler = PluginCrashSignal;
      sa.sa_flags = SA_RESETHAND;
      sigemptyset(&sa.sa_mask);
      for (int sig : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP })
         sigaction(sig, &sa, nullptr);
   }

   // stderr still reaches a terminal or Console.app; the same line also goes to the app-support log so
   // "Reveal logs" and "Copy system info" have the same file to show on every platform. Rolls at 4 MB.
   void AppendLogLine(const std::string& line)
   {
      fprintf(stderr, "%s\n", line.c_str());
      const std::string dir = AppPaths::AppSupportDir();
      if (dir.empty())
         return;
      const std::string file = dir + "/log.txt";
      struct stat st;
      const char* mode = (stat(file.c_str(), &st) == 0 && st.st_size > 4 * 1024 * 1024) ? "w" : "a";
      FILE* f = fopen(file.c_str(), mode);
      if (f == nullptr)
         return;
      char stamp[32] = "";
      const time_t now = time(nullptr);
      struct tm tmv;
      localtime_r(&now, &tmv);
      strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tmv);
      fprintf(f, "[%s] %s\n", stamp, line.c_str());
      fclose(f);
   }

   void RevealLogs()
   {
      const std::string dir = AppPaths::AppSupportDir();
      if (dir.empty())
         return;
      const std::string file = dir + "/log.txt";
      if (FILE* f = fopen(file.c_str(), "a"))
         fclose(f);
      RevealInFileManager(file);
   }

   bool GpuPreferenceSupported() { return false; }
   int GpuPreference() { return 0; }
   void SetGpuPreference(int) {}

   PenSample PenNowSample(GLFWwindow*)
   {
      static PenSample sSample;
      static id sMonitor = nil;
      if (sMonitor == nil)
      {
         NSEventMask mask = NSEventMaskLeftMouseDown | NSEventMaskLeftMouseDragged | NSEventMaskTabletPoint;
         sMonitor = [NSEvent addLocalMonitorForEventsMatchingMask:mask handler:^NSEvent*(NSEvent* e) {
            bool tablet = e.type == NSEventTypeTabletPoint || e.subtype == NSEventSubtypeTabletPoint;
            sSample.active = tablet;
            sSample.pressure = tablet ? (float)e.pressure : -1.0f;
            if (tablet)
            {
               NSPoint tilt = e.tilt;
               sSample.tiltX = (float)tilt.x;
               sSample.tiltY = (float)tilt.y;
               sSample.rotation = (float)e.rotation;
            }
            else
               sSample.tiltX = sSample.tiltY = sSample.rotation = 0.0f;
            sSample.timestamp = (double)e.timestamp;
            return e;
         }];
      }
      return sSample;
   }

   float PenPressure(GLFWwindow* window) { return PenNowSample(window).pressure; }

   void ShowFatalError(const std::string& title, const std::string& message)
   {
      fprintf(stderr, "%s: %s\n", title.c_str(), message.c_str());
   }

   bool LocalTime(std::time_t time, std::tm* outTm)
   {
      if (outTm == nullptr)
         return false;
      return localtime_r(&time, outTm) != nullptr;
   }

   std::string OpenImageDialog()
   {
      @autoreleasepool
      {
         NSOpenPanel* panel = [NSOpenPanel openPanel];
         [panel setCanChooseFiles:YES];
         [panel setCanChooseDirectories:NO];
         [panel setAllowsMultipleSelection:NO];
         [panel setResolvesAliases:YES];
         [panel setTitle:@"Open image"];

         // Everything ImageIO can decode - png, jpeg, tiff, heic, webp, raw, ...
         NSArray<NSString*>* types = [NSImage imageTypes];
         if (@available(macOS 11.0, *))
         {
            NSMutableArray* contentTypes = [NSMutableArray array];
            for (NSString* identifier in types)
            {
               UTType* type = [UTType typeWithIdentifier:identifier];
               if (type != nil)
                  [contentTypes addObject:type];
            }
            if ([contentTypes count] > 0)
               [panel setAllowedContentTypes:contentTypes];
         }

         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();

         NSURL* url = [[panel URLs] firstObject];
         if (url == nil)
            return std::string();
         return std::string([[url path] UTF8String]);
      }
   }

   std::string OpenHdrDialog()
   {
      @autoreleasepool
      {
         NSOpenPanel* panel = [NSOpenPanel openPanel];
         [panel setCanChooseFiles:YES];
         [panel setCanChooseDirectories:NO];
         [panel setAllowsMultipleSelection:NO];
         [panel setTitle:@"Open HDRI"];

         if (@available(macOS 11.0, *))
         {
            NSMutableArray<UTType*>* types = [NSMutableArray array];
            for (NSString* ext in @[ @"hdr", @"exr" ])
            {
               UTType* t = [UTType typeWithFilenameExtension:ext];
               if (t != nil)
                  [types addObject:t];
            }
            if ([types count] > 0)
               [panel setAllowedContentTypes:types];
         }

         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [[panel URLs] firstObject];
         if (url == nil)
            return std::string();
         return std::string([[url path] UTF8String]);
      }
   }

   std::string OpenIesDialog()
   {
      @autoreleasepool
      {
         NSOpenPanel* panel = [NSOpenPanel openPanel];
         [panel setCanChooseFiles:YES];
         [panel setCanChooseDirectories:NO];
         [panel setAllowsMultipleSelection:NO];
         [panel setTitle:@"Open IES profile"];
         if (@available(macOS 11.0, *))
         {
            UTType* t = [UTType typeWithFilenameExtension:@"ies"];
            if (t != nil)
               [panel setAllowedContentTypes:@[ t ]];
         }
         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [[panel URLs] firstObject];
         if (url == nil)
            return std::string();
         return std::string([[url path] UTF8String]);
      }
   }

   bool LoadImageFloatRGB(const std::string& path, std::vector<float>& outPixels,
                          int& outWidth, int& outHeight, std::string& outError)
   {
      @autoreleasepool
      {
         NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
         if (nsPath == nil)
         {
            outError = "bad path";
            return false;
         }
         NSURL* url = [NSURL fileURLWithPath:nsPath];

         CGImageSourceRef source = CGImageSourceCreateWithURL((__bridge CFURLRef)url, NULL);
         if (source == NULL)
         {
            outError = "not an image this Mac can read";
            return false;
         }
         CGImageRef cgImage = CGImageSourceCreateImageAtIndex(source, 0, NULL);
         CFRelease(source);
         if (cgImage == NULL)
         {
            outError = "could not decode image";
            return false;
         }

         const int w = (int)CGImageGetWidth(cgImage);
         const int h = (int)CGImageGetHeight(cgImage);
         if (w <= 0 || h <= 0)
         {
            CGImageRelease(cgImage);
            outError = "empty image";
            return false;
         }

         CGColorSpaceRef linearSpace = CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearSRGB);
         if (linearSpace == NULL)
         {
            CGImageRelease(cgImage);
            outError = "no extended-range linear colour space available";
            return false;
         }

         std::vector<float> topDown((size_t)w * h * 4, 0.0f);
         CGContextRef ctx = CGBitmapContextCreate(topDown.data(), w, h, 32, (size_t)w * 4 * sizeof(float),
                                                  linearSpace,
                                                  kCGImageAlphaPremultipliedLast | kCGBitmapFloatComponents |
                                                     kCGBitmapByteOrder32Host);
         CGColorSpaceRelease(linearSpace);
         if (ctx == NULL)
         {
            CGImageRelease(cgImage);
            outError = "could not allocate float bitmap";
            return false;
         }

         CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), cgImage);
         CGContextRelease(ctx);
         CGImageRelease(cgImage);

         // Same bottom-up flip as LoadImageRGBA, and drop the alpha channel -
         // it was only there because CGBitmapContext requires one.
         outPixels.assign((size_t)w * h * 3, 0.0f);
         const size_t srcStride = (size_t)w * 4;
         for (int y = 0; y < h; y++)
         {
            const float* srcRow = &topDown[(size_t)(h - 1 - y) * srcStride];
            float* dstRow = &outPixels[(size_t)y * w * 3];
            for (int x = 0; x < w; x++)
            {
               dstRow[x * 3 + 0] = srcRow[x * 4 + 0];
               dstRow[x * 3 + 1] = srcRow[x * 4 + 1];
               dstRow[x * 3 + 2] = srcRow[x * 4 + 2];
            }
         }

         outWidth = w;
         outHeight = h;
         outError.clear();
         return true;
      }
   }

   bool WriteImageWithOs(const std::string& path, int kind, int w, int h, int channels, int bits,
                         const void* pixels, float quality, int tiffCompression, std::string& outError)
   {
      @autoreleasepool
      {
         if (w <= 0 || h <= 0 || pixels == nullptr || (channels != 1 && channels != 3 && channels != 4) ||
             (bits != 8 && bits != 16))
         {
            outError = "bad image";
            return false;
         }
         const size_t bytesPerPixel = (size_t)channels * bits / 8;
         NSData* data = [NSData dataWithBytes:pixels length:(size_t)w * h * bytesPerPixel];
         CGColorSpaceRef cs = CGColorSpaceCreateWithName(channels == 1 ? kCGColorSpaceGenericGrayGamma2_2 : kCGColorSpaceSRGB);
         CGBitmapInfo info = (CGBitmapInfo)(channels == 4 ? kCGImageAlphaLast : kCGImageAlphaNone);
         if (bits == 16)
            info |= kCGBitmapByteOrder16Little;
         CGDataProviderRef provider = CGDataProviderCreateWithCFData((__bridge CFDataRef)data);
         CGImageRef image = CGImageCreate(w, h, bits, bits * channels, (size_t)w * bytesPerPixel, cs, info, provider,
                                          nullptr, false, kCGRenderingIntentDefault);
         CGDataProviderRelease(provider);
         CGColorSpaceRelease(cs);
         if (image == nullptr)
         {
            outError = "could not build the image";
            return false;
         }
         CFStringRef types[] = { CFSTR("public.tiff"), CFSTR("public.jpeg-2000"), CFSTR("public.heic") };
         CFStringRef type = types[std::max(0, std::min(2, kind))];
         NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
         CGImageDestinationRef dst = CGImageDestinationCreateWithURL((__bridge CFURLRef)url, type, 1, nullptr);
         if (dst == nullptr)
         {
            CGImageRelease(image);
            outError = "could not open the file to write";
            return false;
         }
         NSDictionary* props = kind == 0
            ? @{ (id)kCGImagePropertyTIFFDictionary : @{ (id)kCGImagePropertyTIFFCompression : @(tiffCompression),
                                                           (id)kCGImagePropertyTIFFSoftware : @"Infinite" } }
            : @{ (id)kCGImageDestinationLossyCompressionQuality : @(std::max(0.0f, std::min(1.0f, quality))) };
         CGImageDestinationAddImage(dst, image, (__bridge CFDictionaryRef)props);
         const bool ok = CGImageDestinationFinalize(dst);
         CFRelease(dst);
         CGImageRelease(image);
         if (!ok)
            outError = "the encoder refused the image";
         return ok;
      }
   }

   bool LoadImageRGBA(const std::string& path, std::vector<unsigned char>& outPixels,
                      int& outWidth, int& outHeight, std::string& outError)
   {
      @autoreleasepool
      {
         NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
         if (nsPath == nil)
         {
            outError = "bad path";
            return false;
         }

         NSImage* image = [[NSImage alloc] initWithContentsOfFile:nsPath];
         if (image == nil)
         {
            outError = "not an image this Mac can read";
            return false;
         }

         CGImageRef cgImage = [image CGImageForProposedRect:NULL context:nil hints:nil];
         if (cgImage == NULL)
         {
            outError = "could not decode image";
            return false;
         }

         const int w = (int)CGImageGetWidth(cgImage);
         const int h = (int)CGImageGetHeight(cgImage);
         if (w <= 0 || h <= 0)
         {
            outError = "empty image";
            return false;
         }

         std::vector<unsigned char> topDown((size_t)w * h * 4, 0);
         CGColorSpaceRef colorSpace = CGColorSpaceCreateDeviceRGB();
         CGContextRef ctx = CGBitmapContextCreate(topDown.data(), w, h, 8, (size_t)w * 4,
                                                  colorSpace, kCGImageAlphaPremultipliedLast);
         CGColorSpaceRelease(colorSpace);
         if (ctx == NULL)
         {
            outError = "could not allocate bitmap";
            return false;
         }

         CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), cgImage);
         CGContextRelease(ctx);

         // CG fills the buffer top row first; GL wants row 0 at the bottom.
         outPixels.assign((size_t)w * h * 4, 0);
         const size_t stride = (size_t)w * 4;
         for (int y = 0; y < h; y++)
            memcpy(&outPixels[y * stride], &topDown[(h - 1 - y) * stride], stride);

         outWidth = w;
         outHeight = h;
         outError.clear();
         return true;
      }
   }

   bool LoadImageRGBAFromMemory(const std::vector<unsigned char>& bytes,
                                std::vector<unsigned char>& outPixels,
                                int& outWidth, int& outHeight, std::string& outError)
   {
      @autoreleasepool
      {
         if (bytes.empty())
         {
            outError = "empty image data";
            return false;
         }

         NSData* nsData = [NSData dataWithBytes:bytes.data() length:bytes.size()];
         NSImage* image = [[NSImage alloc] initWithData:nsData];
         if (image == nil)
         {
            outError = "not an image this Mac can read";
            return false;
         }

         CGImageRef cgImage = [image CGImageForProposedRect:NULL context:nil hints:nil];
         if (cgImage == NULL)
         {
            outError = "could not decode image";
            return false;
         }

         const int w = (int)CGImageGetWidth(cgImage);
         const int h = (int)CGImageGetHeight(cgImage);
         if (w <= 0 || h <= 0)
         {
            outError = "empty image";
            return false;
         }

         std::vector<unsigned char> topDown((size_t)w * h * 4, 0);
         CGColorSpaceRef colorSpace = CGColorSpaceCreateDeviceRGB();
         CGContextRef ctx = CGBitmapContextCreate(topDown.data(), w, h, 8, (size_t)w * 4,
                                                  colorSpace, kCGImageAlphaPremultipliedLast);
         CGColorSpaceRelease(colorSpace);
         if (ctx == NULL)
         {
            outError = "could not allocate bitmap";
            return false;
         }

         CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), cgImage);
         CGContextRelease(ctx);

         // Same bottom-up flip as LoadImageRGBA - GL wants row 0 at the bottom.
         outPixels.assign((size_t)w * h * 4, 0);
         const size_t stride = (size_t)w * 4;
         for (int y = 0; y < h; y++)
            memcpy(&outPixels[y * stride], &topDown[(h - 1 - y) * stride], stride);

         outWidth = w;
         outHeight = h;
         outError.clear();
         return true;
      }
   }
}

// ============================================================ video decoding

namespace Platform
{
   // How far behind the requested time a backward-seek reader rebuild starts
   // decoding from. Every frame between (seconds - this) and seconds lands in
   // the frame cache (see the decode thread), so this is directly how many
   // seconds of continued reverse playback one rebuild buys before the next.
   //
   // Deliberately short: a long lookback is a long wait for the first frame
   // every time a scrub changes direction. It used to be 2.0s. The cache
   // surviving across seeks is what makes 0.5s enough - the frames one
   // rebuild decodes are exactly the ones the next few reverse steps ask for,
   // and they are still there when asked.
   constexpr double kReverseLookbackSeconds = 0.5;

   // Converted frames the decode thread keeps ready ahead of the playhead.
   // One, not the four MediaWin/MediaLinux use: a 4K RGBA frame is 33 MB, so
   // every frame of readahead is 130 MB across four 4K clips, and at two the
   // B8 4x2160 run paged on an 8 GB machine. With the frame being converted
   // behind it that is still a whole source frame of slack (a 4K decode is
   // ~2-4 ms of a 33 ms frame).
   constexpr size_t kVideoReadaheadFrames = 1;

   struct CachedVideoFrame
   {
      double pts = 0.0;
      std::vector<unsigned char> pixels;
      uint64_t lastAccess = 0;
   };

   struct ReadyVideoFrame
   {
      double pts = 0.0;
      std::vector<unsigned char> pixels;
   };

   // One AVAssetReader and where it started.
   struct VideoStream
   {
      AVAssetReader* reader = nil;
      AVAssetReaderTrackOutput* output = nil;
      double from = 0.0;
      bool finished = false;
   };

   // Decoding runs on one thread per handle (like MediaWin/MediaLinux): it
   // keeps kVideoReadaheadFrames converted frames ahead of the requested
   // time, and VideoFrameAt on the caller's thread only picks one and swaps
   // it out. Seeks are requests the thread carries out; the caller keeps
   // showing its last frame until the new position's frame is ready.
   struct VideoHandle
   {
      AVAsset* asset = nil;
      AVAssetTrack* track = nil;
      int width = 0;
      int height = 0;
      double duration = 0.0;
      double nominalFps = 30.0;

      // ---- decode thread only
      VideoStream stream;
      // A second reader parked at the loop point once `stream` has reached
      // the end of the file (and been closed, so a clip never holds two
      // decoder sessions and their frame pools), with its first frame
      // already converted, so the
      // wrap back to it shows a frame in the same call instead of waiting
      // for a reader rebuild (B8 loop-boundary stall).
      VideoStream standby;
      std::deque<ReadyVideoFrame> standbyFrames;
      // Decoded but not yet converted: whether it gets converted depends on
      // the frame after it (see DecodeThreadMain).
      CMSampleBufferRef pending = nullptr;
      double pendingPts = -1.0;
      // Backward seek: frames up to here go to the frame cache for the
      // reverse steps that follow. < 0 when not filling.
      double fillUntil = -1.0;

      // ---- shared, guarded by `mutex`
      std::mutex mutex;
      std::condition_variable cv;
      std::thread thread;
      bool stop = false;
      std::atomic<double> target{ 0.0 };  // latest requested time
      uint64_t seekGen = 0;               // bumped by every seek request
      double seekFrom = 0.0;              // where the current stream starts
      double seekTarget = 0.0;
      bool seekFill = false;
      double prewarmAt = 0.0;             // where `standby` should sit: the last wrap target
      double standbyAt = -1.0;            // where it does sit, with a frame ready; < 0 = none
      std::deque<ReadyVideoFrame> ready;  // ascending pts
      std::vector<std::vector<unsigned char>> recycle;
      double decodeHead = -1.0;           // pts of the newest frame the stream has decoded
      bool eof = false;                   // `stream` has no more frames

      // ---- caller thread only
      // pts of the last frame VideoFrameAt returned true for. A request that
      // lands on the same frame again returns false and leaves the caller's
      // pixels alone, so the caller skips the upload (Platform.h contract).
      double deliveredPts = -1.0;
      double streamPts = -1.0;   // last frame taken from `ready` since the last seek
      bool servedFromCache = false;
      double seekRequestMs = -1.0; // B8: when the last seek was asked for

      // Multi-region LRU frame cache across seek/scrub points. The byte
      // budget is global (see gVideoCacheBytes), not per handle; cacheBytes
      // is this handle's share of it, tracked so VideoClose can give it back.
      std::vector<CachedVideoFrame> frameCache;
      size_t cacheBytes = 0;

      // B8 bench only (nullptr otherwise) - see Platform::VideoBenchStats.
      std::unique_ptr<Bench::MediaDecodeStats> bench;
   };

   // ---- decode cache budget, shared by every open video ---------------------
   //
   // One budget for the whole app rather than one per handle: a cache that is
   // never cleared (which is the point - that is what makes rapid scrubbing
   // back and forth cheap) would otherwise grow to its ceiling once per open
   // clip, so a four-clip project would sit on 2 GB of decoded frames.
   // Handles register here so eviction can take the globally least-recently
   // used frame instead of only the least-recently used one of whichever
   // handle happened to ask.
   constexpr size_t kMaxVideoCacheBytes = 512 * 1024 * 1024;
   // Per-handle entry ceiling, on top of the byte budget. Frames are found and
   // evicted by linear scan, which is nothing at 1080p (~60 frames fills the
   // whole budget) but would become real work for a small clip, where tens of
   // thousands of frames fit inside the same bytes.
   constexpr size_t kMaxVideoCacheFramesPerHandle = 512;

   size_t gVideoCacheBytes = 0;
   // Monotonic access stamp, global so LRU is comparable across handles.
   uint64_t gVideoCacheClock = 0;
   std::vector<VideoHandle*> gVideoHandles;
   // Pixel buffers of evicted cache frames, reused by the next cache push so
   // reverse playback does not allocate a fresh frame per cached frame.
   std::vector<std::vector<unsigned char>> gVideoFramePool;
   constexpr size_t kMaxVideoFramePool = 8;

   // Guards every touch of the three above AND of any handle's frameCache.
   // Needed because the budget is shared: eviction reaches into a handle the
   // calling thread does not own, and every handle decodes on its own thread
   // (which fills the cache after a backward seek) while the caller's thread
   // reads it. Never taken while holding a handle's own `mutex`, nor the
   // other way round.
   std::mutex gVideoCacheMutex;

   namespace
   {
      void CloseStream(VideoStream& s)
      {
         if (s.reader != nil)
            [s.reader cancelReading];
         s.reader = nil;
         s.output = nil;
         s.finished = false;
      }

      bool StartStream(VideoHandle* h, VideoStream& s, double fromSeconds, std::string& outError)
      {
         CloseStream(s);
         NSError* err = nil;
         s.reader = [[AVAssetReader alloc] initWithAsset:h->asset error:&err];
         if (s.reader == nil)
         {
            outError = err ? std::string([[err localizedDescription] UTF8String]) : "reader failed";
            return false;
         }

         NSDictionary* settings = @{
            (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA)
         };
         s.output = [[AVAssetReaderTrackOutput alloc] initWithTrack:h->track outputSettings:settings];
         s.output.alwaysCopiesSampleData = NO;
         // Lets a finished stream be rewound to the loop point in place (see
         // PrewarmStandby) instead of setting up a second decoder session.
         s.output.supportsRandomAccess = YES;
         if (![s.reader canAddOutput:s.output])
         {
            outError = "cannot add video output";
            CloseStream(s);
            return false;
         }
         [s.reader addOutput:s.output];

         if (fromSeconds > 0.0)
         {
            CMTime start = CMTimeMakeWithSeconds(fromSeconds, 600);
            s.reader.timeRange = CMTimeRangeMake(start, kCMTimePositiveInfinity);
         }

         if (![s.reader startReading])
         {
            outError = "startReading failed";
            CloseStream(s);
            return false;
         }
         s.from = fromSeconds;
         return true;
      }

      // Pulls one frame, still undecorated decoder output (retained) - see
      // ConvertSample. nullptr at the end of the stream.
      CMSampleBufferRef DecodeNext(VideoStream& s, double& outPts)
      {
         while (s.reader != nil && !s.finished)
         {
            CMSampleBufferRef sample = [s.output copyNextSampleBuffer];
            if (sample == NULL)
            {
               s.finished = true;
               return nullptr;
            }
            if (CMSampleBufferGetImageBuffer(sample) == NULL)
            {
               CFRelease(sample);
               continue;
            }
            outPts = CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(sample));
            return sample;
         }
         return nullptr;
      }

      // Decoder BGRA -> the Platform.h contract (RGBA8, bottom-up, tightly
      // packed) into `dst`, reusing its storage.
      bool ConvertSample(CMSampleBufferRef sample, std::vector<unsigned char>& dst)
      {
         CVImageBufferRef pixelBuffer = CMSampleBufferGetImageBuffer(sample);
         if (pixelBuffer == NULL)
            return false;

         CVPixelBufferLockBaseAddress(pixelBuffer, kCVPixelBufferLock_ReadOnly);
         const int w = (int)CVPixelBufferGetWidth(pixelBuffer);
         const int h_ = (int)CVPixelBufferGetHeight(pixelBuffer);
         const size_t srcStride = CVPixelBufferGetBytesPerRow(pixelBuffer);
         const unsigned char* src = (const unsigned char*)CVPixelBufferGetBaseAddress(pixelBuffer);

         dst.resize((size_t)w * h_ * 4); // same size every frame: no realloc, no clear

         // BGRA -> RGBA, and flip rows for GL's bottom-up textures (the
         // Platform.h contract). AVAssetReader cannot hand out RGBA itself
         // (32RGBA/32ABGR fail with "Cannot Decode"), so the conversion stays,
         // but as a vectorised vImage permute per row, written straight into
         // its flipped position: one pass, no scalar byte shuffle.
         static const uint8_t kBgraToRgba[4] = { 2, 1, 0, 3 };
         for (int y = 0; y < h_; y++)
         {
            vImage_Buffer srcRow = { (void*)(src + (size_t)y * srcStride), 1, (vImagePixelCount)w, srcStride };
            vImage_Buffer dstRow = { dst.data() + (size_t)(h_ - 1 - y) * w * 4, 1, (vImagePixelCount)w, (size_t)w * 4 };
            vImagePermuteChannels_ARGB8888(&srcRow, &dstRow, kBgraToRgba, kvImageDoNotTile);
         }

         CVPixelBufferUnlockBaseAddress(pixelBuffer, kCVPixelBufferLock_ReadOnly);
         return true;
      }

      // Drops one frame from a handle's cache, keeping both the handle's share
      // and the global total in step.
      void DropCacheFrameAt(VideoHandle* h, size_t idx)
      {
         const size_t bytes = h->frameCache[idx].pixels.size();
         h->cacheBytes -= bytes;
         gVideoCacheBytes -= bytes;
         if (gVideoFramePool.size() < kMaxVideoFramePool)
            gVideoFramePool.push_back(std::move(h->frameCache[idx].pixels));
         h->frameCache.erase(h->frameCache.begin() + (long)idx);
      }

      // Evicts this handle's own least-recently used frame.
      void DropHandleLru(VideoHandle* h)
      {
         if (h->frameCache.empty())
            return;
         size_t lruIdx = 0;
         uint64_t oldest = h->frameCache[0].lastAccess;
         for (size_t i = 1; i < h->frameCache.size(); i++)
         {
            if (h->frameCache[i].lastAccess < oldest)
            {
               oldest = h->frameCache[i].lastAccess;
               lruIdx = i;
            }
         }
         DropCacheFrameAt(h, lruIdx);
      }

      // Evicts globally-least-recently-used frames, across all open videos,
      // until the shared budget is met again.
      void EvictVideoCacheToBudget()
      {
         while (gVideoCacheBytes > kMaxVideoCacheBytes)
         {
            VideoHandle* victim = nullptr;
            size_t victimIdx = 0;
            uint64_t oldest = UINT64_MAX;
            for (VideoHandle* vh : gVideoHandles)
            {
               for (size_t i = 0; i < vh->frameCache.size(); i++)
               {
                  if (vh->frameCache[i].lastAccess < oldest)
                  {
                     oldest = vh->frameCache[i].lastAccess;
                     victim = vh;
                     victimIdx = i;
                  }
               }
            }
            if (victim == nullptr)
               break; // nothing left to give back; the budget is not reachable
            DropCacheFrameAt(victim, victimIdx);
         }
      }

      // Converts a decoded frame into the LRU cache, evicting the least-recently
      // used frames - anywhere in the app - to stay inside the shared budget.
      // The conversion runs outside the lock, into a pooled buffer.
      void PushCacheFrame(VideoHandle* h, double pts, CMSampleBufferRef sample)
      {
         std::vector<unsigned char> pixels;
         {
            std::lock_guard<std::mutex> lock(gVideoCacheMutex);
            for (auto& f : h->frameCache)
            {
               if (std::abs(f.pts - pts) < 0.001)
               {
                  f.lastAccess = ++gVideoCacheClock;
                  return;
               }
            }
            if (!gVideoFramePool.empty())
            {
               pixels.swap(gVideoFramePool.back());
               gVideoFramePool.pop_back();
            }
         }
         if (!ConvertSample(sample, pixels))
            return;
         const size_t frameBytes = pixels.size();
         if (frameBytes == 0 || frameBytes > kMaxVideoCacheBytes)
            return;

         std::lock_guard<std::mutex> lock(gVideoCacheMutex);
         while (h->frameCache.size() >= kMaxVideoCacheFramesPerHandle)
            DropHandleLru(h);

         CachedVideoFrame entry;
         entry.pts = pts;
         entry.lastAccess = ++gVideoCacheClock;
         entry.pixels = std::move(pixels);
         h->frameCache.push_back(std::move(entry));
         h->cacheBytes += frameBytes;
         gVideoCacheBytes += frameBytes;

         EvictVideoCacheToBudget();
      }

      bool SameFrame(double a, double b) { return a >= 0.0 && b >= 0.0 && std::abs(a - b) < 1e-4; }

      enum class CacheResult { Miss, Same, New };

      // Serves a request directly from the LRU cache when possible. Same means
      // the hit is the frame the caller already holds: nothing is copied.
      CacheResult TryUseCache(VideoHandle* h, double seconds, std::vector<unsigned char>& outPixels, double& outPts)
      {
         std::lock_guard<std::mutex> lock(gVideoCacheMutex);
         if (h->frameCache.empty())
            return CacheResult::Miss;

         // The frame that covers `seconds`: the latest one at or before it,
         // and only if `seconds` is still inside that frame's duration. A
         // looser window served frame N for a request inside frame N+1
         // whenever N+1 itself was not cached.
         const double frameDur = (h->nominalFps > 0.0) ? (1.0 / h->nominalFps) : 0.0333;
         const CachedVideoFrame* best = nullptr;
         double minDiff = 1e9;
         size_t bestIdx = 0;
         for (size_t i = 0; i < h->frameCache.size(); i++)
         {
            const auto& f = h->frameCache[i];
            const double diff = seconds - f.pts;
            if (diff >= -0.002 && diff < frameDur - 0.001 && diff < minDiff)
            {
               minDiff = diff;
               best = &f;
               bestIdx = i;
            }
         }

         if (best == nullptr)
            return CacheResult::Miss;

         h->frameCache[bestIdx].lastAccess = ++gVideoCacheClock;
         outPts = best->pts;
         if (!outPixels.empty() && SameFrame(best->pts, h->deliveredPts))
            return CacheResult::Same;
         outPixels = best->pixels;
         return CacheResult::New;
      }

      // Pixel buffers circulate between the caller, `ready` and here instead
      // of being allocated per frame. Both take h->mutex held.
      void TakeRecycled(VideoHandle* h, std::vector<unsigned char>& out)
      {
         if (!h->recycle.empty())
         {
            out.swap(h->recycle.back());
            h->recycle.pop_back();
         }
      }
      void GiveRecycled(VideoHandle* h, std::vector<unsigned char>&& buf)
      {
         if (!buf.empty() && h->recycle.empty()) // one spare: 33 MB each at 4K
            h->recycle.push_back(std::move(buf));
      }

      // Decode thread only.
      void ReleasePending(VideoHandle* h)
      {
         if (h->pending != nullptr)
            CFRelease(h->pending);
         h->pending = nullptr;
         h->pendingPts = -1.0;
      }

      void ClearStandby(VideoHandle* h)
      {
         CloseStream(h->standby);
         h->standbyFrames.clear();
      }

      // Where the parked frame starts: the wrap it serves may land a hair
      // before the time it was parked at and still be that frame.
      double StandbyStart(const VideoHandle* h)
      {
         if (h->standby.reader == nil || h->standbyFrames.empty())
            return -1.0;
         return std::min(h->standby.from, h->standbyFrames.front().pts);
      }

      // Parks h->standby at `at` with its first frame already converted.
      // h->stream has just run out: it is rewound in place when it can be
      // (one decoder session per clip, and no reader set-up on the way to
      // the wrap), otherwise closed and a new reader opened.
      void PrewarmStandby(VideoHandle* h, double at)
      {
         ClearStandby(h);
         bool rewound = false;
         if (h->stream.reader != nil && h->stream.finished &&
             h->stream.reader.status == AVAssetReaderStatusReading)
         {
            @try
            {
               const CMTime start = CMTimeMakeWithSeconds(at, 600);
               const CMTime end = CMTimeMakeWithSeconds(h->duration + 1.0, 600);
               [h->stream.output resetForReadingTimeRanges:@[ [NSValue valueWithCMTimeRange:CMTimeRangeFromTimeToTime(start, end)] ]];
               h->standby = h->stream;
               h->standby.finished = false;
               h->standby.from = at;
               h->stream = VideoStream{};
               rewound = true;
            }
            @catch (NSException*)
            {
            }
         }
         CloseStream(h->stream);
         h->stream.finished = true;
         std::string err;
         if (!rewound && !StartStream(h, h->standby, at, err))
            return;
         double pts = 0.0;
         CMSampleBufferRef sample = DecodeNext(h->standby, pts);
         if (sample == nullptr)
         {
            CloseStream(h->standby);
            return;
         }
         if (h->bench)
            h->bench->decoded.fetch_add(1, std::memory_order_relaxed);
         ReadyVideoFrame f;
         f.pts = pts;
         const bool ok = ConvertSample(sample, f.pixels);
         CFRelease(sample);
         if (ok)
            h->standbyFrames.push_back(std::move(f));
         else
            CloseStream(h->standby);
      }

      // Repositions h->stream for a seek request: the parked standby reader
      // when the request is the wrap it was parked for, a fresh reader
      // otherwise. Returns the frames that are ready at once (standby only).
      // A request the parked reader serves: at its frame or a few frames
      // past it (a wrap overshoots by up to a cook). Further on, its frame
      // would be a visibly stale stand-in while it catches up; a fresh
      // reader is better there.
      bool StandbyCovers(double standbyAt, double tgt)
      {
         return standbyAt >= 0.0 && standbyAt <= tgt + 0.001 && tgt <= standbyAt + 0.25;
      }

      std::deque<ReadyVideoFrame> CarryOutSeek(VideoHandle* h, double from, double tgt, bool fill)
      {
         ReleasePending(h);
         std::deque<ReadyVideoFrame> frames;
         if (StandbyCovers(StandbyStart(h), tgt))
         {
            CloseStream(h->stream);
            h->stream = h->standby;
            h->standby = VideoStream{};
            frames.swap(h->standbyFrames);
            h->fillUntil = -1.0;
            return frames;
         }
         ClearStandby(h);
         std::string err;
         if (!StartStream(h, h->stream, from, err))
            h->stream.finished = true;
         h->fillUntil = fill ? tgt : -1.0;
         return frames;
      }

      void DecodeThreadMain(VideoHandle* h)
      {
         pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
         Bench::MediaDecodeStats* bench = h->bench.get();
         uint64_t gen = 0;
         double pendingPullMs = 0.0;
         double prewarmTriedAt = -1.0;
         double lastPushMs = 0.0;
         const double frameMs = 1000.0 / (h->nominalFps > 0.0 ? h->nominalFps : 30.0);
         std::unique_lock<std::mutex> lock(h->mutex);
         while (!h->stop)
         {
            // 1. A seek request replaces the stream.
            if (h->seekGen != gen)
            {
               gen = h->seekGen;
               const double from = h->seekFrom;
               const double tgt = h->seekTarget;
               const bool fill = h->seekFill;
               lock.unlock();
               std::deque<ReadyVideoFrame> frames;
               @autoreleasepool { frames = CarryOutSeek(h, from, tgt, fill); }
               lock.lock();
               h->standbyAt = StandbyStart(h);
               prewarmTriedAt = -1.0; // used or dropped: park one again near the next end
               if (h->seekGen != gen)
                  continue; // superseded while it ran; the next pass seeks again
               h->seekFrom = h->stream.from; // the standby may start earlier than asked
               for (auto& f : frames)
                  h->ready.push_back(std::move(f));
               if (!frames.empty())
                  h->decodeHead = h->ready.back().pts;
               h->eof = h->stream.reader == nil;
               h->cv.notify_all();
               continue;
            }

            // 2. Nothing to decode right now - end of file, or enough ready
            //    ahead of the playhead (behind it, decoding goes on and a
            //    newer frame replaces a stale ready one). At the end of the
            //    file, swap the spent reader for one parked at the loop
            //    point; then wait until a frame is taken or a seek arrives.
            const bool behind = h->decodeHead <= h->target.load() + 0.001;
            if (h->stream.finished || (h->ready.size() >= kVideoReadaheadFrames && !behind))
            {
               const double at = h->prewarmAt;
               if (h->stream.finished && at != prewarmTriedAt && at < h->duration)
               {
                  prewarmTriedAt = at;
                  h->standbyAt = -1.0;
                  lock.unlock();
                  @autoreleasepool { PrewarmStandby(h, at); }
                  lock.lock();
                  if (h->seekGen == gen)
                     h->standbyAt = StandbyStart(h);
                  continue;
               }
               h->cv.wait_for(lock, std::chrono::milliseconds(50));
               continue;
            }
            lock.unlock();

            // 4. Pull one frame. The one before it (pending) is converted
            //    only if this one does not already supersede it: frames the
            //    playhead has passed (catching up after a stall) cost their
            //    decode and nothing else - but one still goes out every source
            //    frame interval, so a clip that cannot decode in real time
            //    plays slowly instead of freezing. A backward seek's lookback
            //    span goes to the frame cache instead, for the reverse steps
            //    after it.
            ReadyVideoFrame out;
            bool push = false;
            double pts = 0.0;
            CMSampleBufferRef sample = nullptr;
            @autoreleasepool
            {
               const double pullStartMs = bench ? Bench::MediaNowMs() : 0.0;
               sample = DecodeNext(h->stream, pts);
               const double pullMs = bench ? Bench::MediaNowMs() - pullStartMs : 0.0;
               if (bench && sample != nullptr)
               {
                  bench->decoded.fetch_add(1, std::memory_order_relaxed);
                  bench->pullMs.Push(pullMs);
               }

               if (h->pending != nullptr)
               {
                  const double horizon = std::max(h->target.load(), h->fillUntil);
                  const bool filling = h->fillUntil >= 0.0 && h->pendingPts <= h->fillUntil + 0.001;
                  const bool overdue = !filling && Bench::MediaNowMs() - lastPushMs >= frameMs;
                  if (sample != nullptr && pts <= horizon + 0.001 && !overdue)
                  {
                     if (filling)
                        PushCacheFrame(h, h->pendingPts, h->pending);
                     else if (bench)
                        bench->dropped.fetch_add(1, std::memory_order_relaxed);
                     if (bench)
                        bench->decodeMs.Push(pendingPullMs);
                  }
                  else
                  {
                     {
                        std::lock_guard<std::mutex> g(h->mutex);
                        TakeRecycled(h, out.pixels);
                     }
                     const double convertStartMs = bench ? Bench::MediaNowMs() : 0.0;
                     push = ConvertSample(h->pending, out.pixels);
                     out.pts = h->pendingPts;
                     if (bench)
                     {
                        const double convertMs = Bench::MediaNowMs() - convertStartMs;
                        bench->convertMs.Push(convertMs);
                        bench->decodeMs.Push(pendingPullMs + convertMs);
                     }
                  }
                  ReleasePending(h);
               }
               if (h->fillUntil >= 0.0 && (sample == nullptr || pts > h->fillUntil + 0.001))
                  h->fillUntil = -1.0;
               h->pending = sample;
               h->pendingPts = sample != nullptr ? pts : -1.0;
               pendingPullMs = pullMs;
            }

            lock.lock();
            if (h->seekGen != gen)
            {
               GiveRecycled(h, std::move(out.pixels));
               continue; // stale stream; the seek branch drops `pending`
            }
            if (push)
            {
               if (h->ready.size() >= kVideoReadaheadFrames)
               {
                  GiveRecycled(h, std::move(h->ready.front().pixels));
                  h->ready.pop_front();
                  if (bench)
                     bench->dropped.fetch_add(1, std::memory_order_relaxed);
               }
               h->ready.push_back(std::move(out));
               lastPushMs = Bench::MediaNowMs();
            }
            else
               GiveRecycled(h, std::move(out.pixels));
            if (sample != nullptr)
               h->decodeHead = pts;
            else
               h->eof = true;
            h->cv.notify_all();
         }
      }
   }

   std::string OpenPatchDialog()
   {
      @autoreleasepool
      {
         NSOpenPanel* panel = [NSOpenPanel openPanel];
         [panel setCanChooseFiles:YES];
         [panel setCanChooseDirectories:NO];
         [panel setAllowsMultipleSelection:NO];
         [panel setTitle:@"Open patch"];
         if (@available(macOS 11.0, *))
         {
            // ".infinite" is accepted too so patches saved by older builds
            // still open - the app now only writes ".inf", but never stops
            // reading its own prior format.
            NSMutableArray<UTType*>* types = [NSMutableArray array];
            UTType* infType = [UTType typeWithIdentifier:@"com.namansoni.infinite.patch"];
            if (infType != nil)
               [types addObject:infType];
            UTType* legacyType = [UTType typeWithFilenameExtension:@"infinite"];
            if (legacyType != nil)
               [types addObject:legacyType];
            if (types.count > 0)
               [panel setAllowedContentTypes:types];
         }
         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [[panel URLs] firstObject];
         return url ? std::string([[url path] UTF8String]) : std::string();
      }
   }

   std::string SavePatchDialog(const std::string& suggestedName)
   {
      @autoreleasepool
      {
         NSSavePanel* panel = [NSSavePanel savePanel];
         [panel setTitle:@"Save patch"];
         [panel setNameFieldStringValue:
            [NSString stringWithUTF8String:suggestedName.empty() ? "Untitled.inf"
                                                                 : suggestedName.c_str()]];
         if (@available(macOS 11.0, *))
         {
            UTType* type = [UTType typeWithIdentifier:@"com.namansoni.infinite.patch"];
            if (type != nil)
               [panel setAllowedContentTypes:@[ type ]];
         }
         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [panel URL];
         return url ? std::string([[url path] UTF8String]) : std::string();
      }
   }

   std::string OpenExtensionPackDialog()
   {
      @autoreleasepool
      {
         NSOpenPanel* panel = [NSOpenPanel openPanel];
         [panel setCanChooseFiles:YES];
         [panel setCanChooseDirectories:NO];
         [panel setAllowsMultipleSelection:NO];
         [panel setTitle:@"Install extension pack"];
         if (@available(macOS 11.0, *))
         {
            NSMutableArray<UTType*>* types = [NSMutableArray array];
            UTType* tPack = [UTType typeWithFilenameExtension:@"infpack"];
            if (tPack != nil) [types addObject:tPack];
            UTType* tZip = [UTType typeWithFilenameExtension:@"zip"];
            if (tZip != nil) [types addObject:tZip];
            if ([types count] > 0)
               [panel setAllowedContentTypes:types];
         }
         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [[panel URLs] firstObject];
         return url ? std::string([[url path] UTF8String]) : std::string();
      }
   }

   std::string OpenDeviceDialog()
   {
      @autoreleasepool
      {
         NSOpenPanel* panel = [NSOpenPanel openPanel];
         [panel setCanChooseFiles:YES];
         [panel setCanChooseDirectories:NO];
         [panel setAllowsMultipleSelection:NO];
         [panel setTitle:@"Open device"];
         if (@available(macOS 11.0, *))
         {
            NSMutableArray<UTType*>* types = [NSMutableArray array];
            UTType* tField = [UTType typeWithFilenameExtension:@"field"];
            if (tField != nil) [types addObject:tField];
            UTType* tInfdev = [UTType typeWithFilenameExtension:@"infdev"];
            if (tInfdev != nil) [types addObject:tInfdev];
            if ([types count] > 0)
               [panel setAllowedContentTypes:types];
         }
         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [[panel URLs] firstObject];
         return url ? std::string([[url path] UTF8String]) : std::string();
      }
   }

   std::string SaveDeviceDialog(const std::string& suggestedName)
   {
      @autoreleasepool
      {
         NSSavePanel* panel = [NSSavePanel savePanel];
         [panel setTitle:@"Save device"];
         [panel setNameFieldStringValue:
            [NSString stringWithUTF8String:suggestedName.empty() ? "Untitled.field"
                                                                 : suggestedName.c_str()]];
         if (@available(macOS 11.0, *))
         {
            NSMutableArray<UTType*>* types = [NSMutableArray array];
            UTType* tField = [UTType typeWithFilenameExtension:@"field"];
            if (tField != nil) [types addObject:tField];
            UTType* tInfdev = [UTType typeWithFilenameExtension:@"infdev"];
            if (tInfdev != nil) [types addObject:tInfdev];
            if ([types count] > 0)
               [panel setAllowedContentTypes:types];
         }
         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [panel URL];
         return url ? std::string([[url path] UTF8String]) : std::string();
      }
   }

   std::string OpenShowSetDialog()
   {
      @autoreleasepool
      {
         NSOpenPanel* panel = [NSOpenPanel openPanel];
         [panel setCanChooseFiles:YES];
         [panel setCanChooseDirectories:NO];
         [panel setAllowsMultipleSelection:NO];
         [panel setTitle:@"Open show set"];
         if (@available(macOS 11.0, *))
         {
            UTType* t = [UTType typeWithFilenameExtension:@"infshow"];
            if (t != nil) [panel setAllowedContentTypes:@[ t ]];
         }
         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [[panel URLs] firstObject];
         return url ? std::string([[url path] UTF8String]) : std::string();
      }
   }

   std::string SaveShowSetDialog(const std::string& suggestedName)
   {
      @autoreleasepool
      {
         NSSavePanel* panel = [NSSavePanel savePanel];
         [panel setTitle:@"Save show set"];
         [panel setNameFieldStringValue:
            [NSString stringWithUTF8String:suggestedName.empty() ? "Untitled.infshow"
                                                                 : suggestedName.c_str()]];
         if (@available(macOS 11.0, *))
         {
            UTType* t = [UTType typeWithFilenameExtension:@"infshow"];
            if (t != nil) [panel setAllowedContentTypes:@[ t ]];
         }
         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [panel URL];
         return url ? std::string([[url path] UTF8String]) : std::string();
      }
   }

   std::string SaveWavDialog(const std::string& suggestedName)
   {
      @autoreleasepool
      {
         NSSavePanel* panel = [NSSavePanel savePanel];
         [panel setTitle:@"Export wav"];
         [panel setNameFieldStringValue:
            [NSString stringWithUTF8String:suggestedName.empty() ? "sample.wav" : suggestedName.c_str()]];
         if (@available(macOS 11.0, *))
            [panel setAllowedContentTypes:@[ UTTypeWAV ]];
         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [panel URL];
         return url ? std::string([[url path] UTF8String]) : std::string();
      }
   }

   std::string SaveRenderDialog(const std::string& suggestedName, bool video)
   {
      @autoreleasepool
      {
         NSSavePanel* panel = [NSSavePanel savePanel];
         [panel setTitle:video ? @"Render Animation" : @"Render Image"];
         [panel setNameFieldStringValue:[NSString stringWithUTF8String:suggestedName.c_str()]];
         // The suggested name's extension picks the one type the save makes
         // (the 3D View's file format); a name without one is left free.
         const size_t dot = suggestedName.find_last_of('.');
         if (@available(macOS 11.0, *))
         {
            NSArray<UTType*>* common = video ? @[ UTTypeMPEG4Movie, UTTypeQuickTimeMovie ] : @[ UTTypePNG, UTTypeJPEG ];
            UTType* t = dot == std::string::npos ? nil
               : [UTType typeWithFilenameExtension:[NSString stringWithUTF8String:suggestedName.substr(dot + 1).c_str()]];
            if (t != nil && ![common containsObject:t])
               [panel setAllowedContentTypes:@[ t ]];
            else if (dot != std::string::npos)
               [panel setAllowedContentTypes:common];
         }
         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [panel URL];
         return url ? std::string([[url path] UTF8String]) : std::string();
      }
   }

   std::string SaveLayeredDialog(const std::string& suggestedName, const std::string& ext)
   {
      @autoreleasepool
      {
         NSSavePanel* panel = [NSSavePanel savePanel];
         [panel setTitle:ext == "ora" ? @"Export ORA" : @"Export PSD"];
         [panel setNameFieldStringValue:[NSString stringWithUTF8String:suggestedName.c_str()]];
         if (@available(macOS 11.0, *))
            if (UTType* t = [UTType typeWithFilenameExtension:[NSString stringWithUTF8String:ext.c_str()]])
               [panel setAllowedContentTypes:@[ t ]];
         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [panel URL];
         return url ? std::string([[url path] UTF8String]) : std::string();
      }
   }

   // The colour picker's eyedropper: NSColorSampler is the system loupe the Colors panel uses. It picks anywhere on
   // any screen, Infinite's own window included, and needs no screen-recording permission. Its handler runs on the
   // main thread with the colour, or nil when the person pressed Escape.
   namespace
   {
      ScreenPick sScreenPickState = ScreenPick::Idle;
      float sScreenPickRgb[3] = { 0.0f, 0.0f, 0.0f };
      NSColorSampler* sScreenSampler = nil;   // held until its handler has run (ARC)
      unsigned sScreenSamplerGen = 0;
   }

   bool ScreenPickBegin()
   {
      if (sScreenPickState == ScreenPick::Picking)
         return true;
      @autoreleasepool
      {
         NSColorSampler* sampler = [[NSColorSampler alloc] init];
         sScreenSampler = sampler;
         sScreenSamplerGen++;
         if (sampler == nil)
         {
            sScreenPickState = ScreenPick::Unavailable;
            return false;
         }
         sScreenPickState = ScreenPick::Picking;
         [sampler showSamplerWithSelectionHandler:^(NSColor* picked) {
            // After ScreenPickCancel the late answer is not wanted.
            if (sScreenPickState == ScreenPick::Picking)
            {
               NSColor* srgb = picked != nil ? [picked colorUsingColorSpace:[NSColorSpace sRGBColorSpace]] : nil;
               if (srgb != nil)
               {
                  CGFloat r = 0, g = 0, b = 0, a = 0;
                  [srgb getRed:&r green:&g blue:&b alpha:&a];
                  sScreenPickRgb[0] = std::clamp((float)r, 0.0f, 1.0f);
                  sScreenPickRgb[1] = std::clamp((float)g, 0.0f, 1.0f);
                  sScreenPickRgb[2] = std::clamp((float)b, 0.0f, 1.0f);
                  sScreenPickState = ScreenPick::Picked;
               }
               else
                  sScreenPickState = ScreenPick::Cancelled;
            }
            // Let go of it after the handler returns, never from inside the sampler's own callback. The block names
            // no sampler (capturing the receiver in its own handler is a retain cycle); a newer pick has a newer number.
            const unsigned gen = sScreenSamplerGen;
            dispatch_async(dispatch_get_main_queue(), ^{
               if (sScreenSamplerGen == gen)
                  sScreenSampler = nil;
            });
         }];
      }
      return true;
   }

   ScreenPick ScreenPickPoll(float rgb[3])
   {
      const ScreenPick s = sScreenPickState;
      if (s == ScreenPick::Picked)
         std::copy(sScreenPickRgb, sScreenPickRgb + 3, rgb);
      if (s == ScreenPick::Picked || s == ScreenPick::Cancelled || s == ScreenPick::Unavailable)
         sScreenPickState = ScreenPick::Idle;
      return s;
   }

   // NSColorSampler has no call to close it; the person ends it with a click or Escape, and that answer is dropped.
   void ScreenPickCancel()
   {
      if (sScreenPickState == ScreenPick::Picking)
         sScreenPickState = ScreenPick::Idle;
   }

   std::string OpenModelDialog()
   {
      @autoreleasepool
      {
         NSOpenPanel* panel = [NSOpenPanel openPanel];
         [panel setCanChooseFiles:YES];
         [panel setCanChooseDirectories:NO];
         [panel setAllowsMultipleSelection:NO];
         [panel setTitle:@"Open 3D model"];

         if (@available(macOS 11.0, *))
         {
            NSMutableArray<UTType*>* types = [NSMutableArray array];
            // USD has first-class UTTypes; the rest are matched by extension
            // because macOS declares no universal type for them.
            if (UTTypeUSD != nil) [types addObject:UTTypeUSD];
            if (UTTypeUSDZ != nil) [types addObject:UTTypeUSDZ];
            for (NSString* ext in @[ @"obj", @"ply", @"stl", @"abc", @"stp", @"step" ])
            {
               UTType* t = [UTType typeWithFilenameExtension:ext];
               if (t != nil)
                  [types addObject:t];
            }
            if ([types count] > 0)
               [panel setAllowedContentTypes:types];
         }

         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [[panel URLs] firstObject];
         if (url == nil)
            return std::string();
         return std::string([[url path] UTF8String]);
      }
   }

   namespace
   {
      struct OutlineBuilder
      {
         std::vector<Platform::TextContour>* contours = nullptr;
         Platform::TextContour current;
         float lastX = 0.0f, lastY = 0.0f;
         float startX = 0.0f, startY = 0.0f;
         float offsetX = 0.0f, offsetY = 0.0f;
         float scale = 1.0f;
         Platform::TextCurveBuilder curve { &current.curve };
         float X(float x) const { return (x + offsetX) * scale; }
         float Y(float y) const { return (y + offsetY) * scale; }

         void Push(float x, float y)
         {
            current.points.push_back((x + offsetX) * scale);
            current.points.push_back((y + offsetY) * scale);
            lastX = x;
            lastY = y;
         }

         void Close()
         {
            // Under four points is a degenerate contour - two points and a
            // close, say - and would only produce zero-area triangles.
            curve.Close();
            if (current.points.size() >= 6)
               contours->push_back(current);
            current.points.clear();
            current.curve.clear();
         }
      };

      // Fixed subdivision rather than adaptive: glyph curves are short and the
      // step is chosen so the error stays under a pixel at any sane text size.
      const int kCurveSteps = 12;

      void OutlineApply(void* info, const CGPathElement* element)
      {
         OutlineBuilder* b = (OutlineBuilder*)info;
         const CGPoint* p = element->points;
         switch (element->type)
         {
            case kCGPathElementMoveToPoint:
               b->Close();
               b->startX = (float)p[0].x;
               b->startY = (float)p[0].y;
               b->curve.Move(b->X((float)p[0].x), b->Y((float)p[0].y));
               b->Push((float)p[0].x, (float)p[0].y);
               break;
            case kCGPathElementAddLineToPoint:
               b->curve.Line(b->X((float)p[0].x), b->Y((float)p[0].y));
               b->Push((float)p[0].x, (float)p[0].y);
               break;
            case kCGPathElementAddQuadCurveToPoint:
            {
               b->curve.Quad(b->X((float)p[0].x), b->Y((float)p[0].y), b->X((float)p[1].x), b->Y((float)p[1].y));
               const float x0 = b->lastX, y0 = b->lastY;
               for (int i = 1; i <= kCurveSteps; i++)
               {
                  const float t = (float)i / (float)kCurveSteps;
                  const float u = 1.0f - t;
                  const float x = u*u*x0 + 2*u*t*(float)p[0].x + t*t*(float)p[1].x;
                  const float y = u*u*y0 + 2*u*t*(float)p[0].y + t*t*(float)p[1].y;
                  b->Push(x, y);
               }
               break;
            }
            case kCGPathElementAddCurveToPoint:
            {
               b->curve.Cubic(b->X((float)p[0].x), b->Y((float)p[0].y), b->X((float)p[1].x), b->Y((float)p[1].y), b->X((float)p[2].x),
                              b->Y((float)p[2].y));
               const float x0 = b->lastX, y0 = b->lastY;
               for (int i = 1; i <= kCurveSteps; i++)
               {
                  const float t = (float)i / (float)kCurveSteps;
                  const float u = 1.0f - t;
                  const float x = u*u*u*x0 + 3*u*u*t*(float)p[0].x +
                                  3*u*t*t*(float)p[1].x + t*t*t*(float)p[2].x;
                  const float y = u*u*u*y0 + 3*u*u*t*(float)p[0].y +
                                  3*u*t*t*(float)p[1].y + t*t*t*(float)p[2].y;
                  b->Push(x, y);
               }
               break;
            }
            case kCGPathElementCloseSubpath:
               b->Close();
               break;
         }
      }
   }

   float PairKerning(const std::string& font, float size, const std::string& a, const std::string& b)
   {
      @autoreleasepool
      {
         CFStringRef nameRef = CFStringCreateWithCString(kCFAllocatorDefault, font.c_str(), kCFStringEncodingUTF8);
         CTFontRef f = CTFontCreateWithName(nameRef, std::max(1.0f, size), nullptr);
         if (nameRef != nullptr)
            CFRelease(nameRef);
         if (f == nullptr)
            return 0.0f;
         auto width = [&](const std::string& t) -> double
         {
            CFStringRef str = CFStringCreateWithCString(kCFAllocatorDefault, t.c_str(), kCFStringEncodingUTF8);
            if (str == nullptr)
               return 0.0;
            const void* k[1] = { kCTFontAttributeName };
            const void* v[1] = { f };
            CFDictionaryRef at = CFDictionaryCreate(kCFAllocatorDefault, k, v, 1, &kCFTypeDictionaryKeyCallBacks,
                                                    &kCFTypeDictionaryValueCallBacks);
            CFAttributedStringRef as = CFAttributedStringCreate(kCFAllocatorDefault, str, at);
            CTLineRef line = CTLineCreateWithAttributedString(as);
            const double w = CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);
            CFRelease(line);
            CFRelease(as);
            CFRelease(at);
            CFRelease(str);
            return w;
         };
         const double k = width(a + b) - width(a) - width(b);
         CFRelease(f);
         return (float)k;
      }
   }

   bool CheckWord(const std::string& word, const std::string& language)
   {
      @autoreleasepool
      {
         NSString* w = [NSString stringWithUTF8String:word.c_str()];
         if (w == nil || w.length == 0)
            return true;
         NSSpellChecker* sc = [NSSpellChecker sharedSpellChecker];
         NSString* lang = language.empty() ? [sc language] : [NSString stringWithUTF8String:language.c_str()];
         const NSRange r = [sc checkSpellingOfString:w startingAt:0 language:lang wrap:NO inSpellDocumentWithTag:0 wordCount:nullptr];
         return r.location == NSNotFound;
      }
   }

   std::vector<std::string> SpellSuggestions(const std::string& word, int max, const std::string& language)
   {
      std::vector<std::string> out;
      @autoreleasepool
      {
         NSString* w = [NSString stringWithUTF8String:word.c_str()];
         if (w == nil || w.length == 0 || max <= 0)
            return out;
         NSSpellChecker* sc = [NSSpellChecker sharedSpellChecker];
         NSString* lang = language.empty() ? [sc language] : [NSString stringWithUTF8String:language.c_str()];
         NSArray<NSString*>* g = [sc guessesForWordRange:NSMakeRange(0, w.length) inString:w language:lang inSpellDocumentWithTag:0];
         for (NSString* s in g)
         {
            if ((int)out.size() >= max)
               break;
            out.push_back([s UTF8String]);
         }
      }
      return out;
   }

   std::string FontFileForFamily(const std::string& family)
   {
      std::string out;
      @autoreleasepool
      {
         NSString* name = [NSString stringWithUTF8String:family.c_str()];
         if (name == nil)
            return out;
         NSDictionary* attrs = @{ (__bridge NSString*)kCTFontFamilyNameAttribute : name };
         CTFontDescriptorRef desc = CTFontDescriptorCreateWithAttributes((__bridge CFDictionaryRef)attrs);
         if (desc == nullptr)
            return out;
         CTFontDescriptorRef match = CTFontDescriptorCreateMatchingFontDescriptor(desc, nullptr);
         CFRelease(desc);
         if (match == nullptr)
            return out;
         CFURLRef url = (CFURLRef)CTFontDescriptorCopyAttribute(match, kCTFontURLAttribute);
         CFRelease(match);
         if (url != nullptr)
         {
            NSString* path = [(__bridge NSURL*)url path];
            if (path != nil)
               out = [path UTF8String];
            CFRelease(url);
         }
      }
      return out;
   }

   bool FontFaceInstalled(const std::string& postscriptName)
   {
      bool found = false;
      @autoreleasepool
      {
         NSString* name = postscriptName.empty() ? nil : [NSString stringWithUTF8String:postscriptName.c_str()];
         if (name == nil)
            return false;
         NSDictionary* attrs = @{ (__bridge NSString*)kCTFontNameAttribute : name };
         CTFontDescriptorRef desc = CTFontDescriptorCreateWithAttributes((__bridge CFDictionaryRef)attrs);
         if (desc == nullptr)
            return false;
         const void* keys[1] = { kCTFontNameAttribute };
         CFSetRef mandatory = CFSetCreate(nullptr, keys, 1, &kCFTypeSetCallBacks);
         CTFontDescriptorRef match = CTFontDescriptorCreateMatchingFontDescriptor(desc, mandatory);
         CFRelease(mandatory);
         CFRelease(desc);
         if (match == nullptr)
            return false;
         // CoreText can still hand back a near face; only the exact name counts.
         CFStringRef got = (CFStringRef)CTFontDescriptorCopyAttribute(match, kCTFontNameAttribute);
         CFRelease(match);
         if (got != nullptr)
         {
            found = [(__bridge NSString*)got isEqualToString:name];
            CFRelease(got);
         }
      }
      return found;
   }

   const std::vector<std::string>& AvailableFontFamilies()
   {
      // Enumerated once and cached: the query walks every installed font and is
      // far too slow to run while drawing a params panel each frame.
      static std::vector<std::string> sFamilies;
      static bool sLoaded = false;
      if (sLoaded)
         return sFamilies;
      sLoaded = true;

      @autoreleasepool
      {
         CFArrayRef names = CTFontManagerCopyAvailableFontFamilyNames();
         if (names != nullptr)
         {
            const CFIndex count = CFArrayGetCount(names);
            for (CFIndex i = 0; i < count; i++)
            {
               NSString* name = (__bridge NSString*)CFArrayGetValueAtIndex(names, i);
               // Families beginning with a dot are Apple's internal system
               // faces; they are not meant to be selected by name.
               if (name == nil || [name hasPrefix:@"."])
                  continue;
               sFamilies.push_back(std::string([name UTF8String]));
            }
            CFRelease(names);
         }
      }

      std::sort(sFamilies.begin(), sFamilies.end());
      if (sFamilies.empty())
         sFamilies.push_back("Helvetica");
      return sFamilies;
   }

   bool AddFontFile(const std::string& path, std::string& family)
   {
      family.clear();
      @autoreleasepool
      {
         NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
         if (url == nil)
            return false;
         CFArrayRef descs = CTFontManagerCreateFontDescriptorsFromURL((__bridge CFURLRef)url);
         if (descs == nullptr)
            return false;
         if (CFArrayGetCount(descs) > 0)
         {
            CTFontDescriptorRef d = (CTFontDescriptorRef)CFArrayGetValueAtIndex(descs, 0);
            CFStringRef name = (CFStringRef)CTFontDescriptorCopyAttribute(d, kCTFontFamilyNameAttribute);
            if (name != nullptr)
            {
               family = [(__bridge NSString*)name UTF8String];
               CFRelease(name);
            }
         }
         CFRelease(descs);
         if (family.empty())
            return false;
         CFErrorRef err = nullptr;
         // Already registered (a second add of the same file) still counts: the family is there.
         CTFontManagerRegisterFontsForURL((__bridge CFURLRef)url, kCTFontManagerScopeProcess, &err);
         if (err != nullptr)
            CFRelease(err);
      }
      auto& fam = const_cast<std::vector<std::string>&>(AvailableFontFamilies());
      if (std::find(fam.begin(), fam.end(), family) == fam.end())
      {
         fam.push_back(family);
         std::sort(fam.begin(), fam.end());
      }
      return true;
   }

   bool GetTextOutlines(const std::string& text, const std::string& fontName,
                        float letterSpacing, std::vector<TextContour>& outContours,
                        std::string& outError, float* outBaselineY)
   {
      if (outBaselineY != nullptr)
         *outBaselineY = 0.0f;
      @autoreleasepool
      {
         outContours.clear();
         if (text.empty())
         {
            outError = "no text";
            return false;
         }

         // A fixed large point size keeps the outlines well away from the font's
         // integer hinting grid; the result is normalised by units-per-em below.
         const CGFloat kPointSize = 256.0;
         NSString* nsFont = fontName.empty()
            ? @"Helvetica"
            : [NSString stringWithUTF8String:fontName.c_str()];

         CTFontRef font = CTFontCreateWithName((__bridge CFStringRef)nsFont, kPointSize, nullptr);
         if (font == nullptr)
            font = CTFontCreateWithName(CFSTR("Helvetica"), kPointSize, nullptr);
         if (font == nullptr)
         {
            outError = "could not create font";
            return false;
         }

         NSString* nsText = [NSString stringWithUTF8String:text.c_str()];
         if (nsText == nil)
         {
            CFRelease(font);
            outError = "text is not valid UTF-8";
            return false;
         }

         // CTLine rather than per-character positioning, so kerning, ligatures
         // and non-Latin shaping come out right instead of being approximated
         // by stacking advances.
         NSDictionary* attributes = @{ (__bridge NSString*)kCTFontAttributeName: (__bridge id)font };
         NSAttributedString* attributed =
            [[NSAttributedString alloc] initWithString:nsText attributes:attributes];
         CTLineRef line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)attributed);
         if (line == nullptr)
         {
            CFRelease(font);
            outError = "could not lay out text";
            return false;
         }

         // Normalise so the design is about one unit tall, matching the scale
         // the primitives use.
         const float scale = 1.0f / (float)CTFontGetCapHeight(font);

         OutlineBuilder builder;
         builder.contours = &outContours;
         builder.scale = scale;

         CFArrayRef runs = CTLineGetGlyphRuns(line);
         const CFIndex runCount = CFArrayGetCount(runs);
         float extraAdvance = 0.0f;

         for (CFIndex r = 0; r < runCount; r++)
         {
            CTRunRef run = (CTRunRef)CFArrayGetValueAtIndex(runs, r);
            const CFIndex glyphCount = CTRunGetGlyphCount(run);
            if (glyphCount == 0)
               continue;

            std::vector<CGGlyph> glyphs((size_t)glyphCount);
            std::vector<CGPoint> positions((size_t)glyphCount);
            CTRunGetGlyphs(run, CFRangeMake(0, glyphCount), glyphs.data());
            CTRunGetPositions(run, CFRangeMake(0, glyphCount), positions.data());

            CFDictionaryRef runAttributes = CTRunGetAttributes(run);
            CTFontRef runFont = (CTFontRef)CFDictionaryGetValue(runAttributes, kCTFontAttributeName);
            if (runFont == nullptr)
               runFont = font;

            for (CFIndex g = 0; g < glyphCount; g++)
            {
               CGPathRef path = CTFontCreatePathForGlyph(runFont, glyphs[(size_t)g], nullptr);
               if (path == nullptr)
                  continue; // spaces have no outline

               builder.offsetX = (float)positions[(size_t)g].x + extraAdvance * (float)g;
               builder.offsetY = (float)positions[(size_t)g].y;
               CGPathApply(path, &builder, OutlineApply);
               builder.Close();
               CGPathRelease(path);
            }
            extraAdvance += letterSpacing * (float)CTFontGetSize(runFont);
         }

         CFRelease(line);
         CFRelease(font);

         if (outContours.empty())
         {
            outError = "text produced no outlines";
            return false;
         }

         // Centre horizontally and vertically on the origin so rotation and
         // scaling behave predictably.
         float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f };
         for (const TextContour& c : outContours)
         {
            for (size_t i = 0; i + 1 < c.points.size(); i += 2)
            {
               lo[0] = std::min(lo[0], c.points[i]);
               hi[0] = std::max(hi[0], c.points[i]);
               lo[1] = std::min(lo[1], c.points[i + 1]);
               hi[1] = std::max(hi[1], c.points[i + 1]);
            }
         }
         const float cx = (lo[0] + hi[0]) * 0.5f, cy = (lo[1] + hi[1]) * 0.5f;
         if (outBaselineY != nullptr)
            *outBaselineY = -cy;
         for (TextContour& c : outContours)
         {
            for (size_t i = 0; i + 1 < c.points.size(); i += 2)
            {
               c.points[i] -= cx;
               c.points[i + 1] -= cy;
            }
            for (size_t i = 0; i + 1 < c.curve.size(); i += 2)
            {
               c.curve[i] -= cx;
               c.curve[i + 1] -= cy;
            }
         }
         return true;
      }
   }

   static CGColorRef SrgbColor(CGColorSpaceRef space, CGFloat r, CGFloat g, CGFloat b, CGFloat a)
   {
      const CGFloat c[4] = { r, g, b, a };
      return CGColorCreate(space, c);
   }

   void RasterizeText(const TextRasterRequest& req, int width, int height,
                      unsigned char* outPixelsRGBA, float& outFittedSize)
   {
      @autoreleasepool
      {
         // sRGB for the bitmap and every colour: Generic RGB colours drawn into it were colour-matched, so a pure red
         // came out (1, 0.15, 0).
         CGColorSpaceRef colorSpace = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
         CGContextRef ctx = CGBitmapContextCreate(
            outPixelsRGBA, width, height, 8, width * 4, colorSpace, kCGImageAlphaPremultipliedLast);

         if (ctx != nullptr)
         {
            CGColorRef fillColor =
               SrgbColor(colorSpace, req.color[0], req.color[1], req.color[2], 1.0);
            CGColorRef strokeColor = SrgbColor(colorSpace, 
               req.outlineColor[0], req.outlineColor[1], req.outlineColor[2], 1.0);

            float strokeSetting = 0.0f;
            if (req.outlineWidth > 0.0f)
               strokeSetting = req.outlineOnly ? req.outlineWidth : -req.outlineWidth;

            CTTextAlignment ctAlign = kCTTextAlignmentCenter;
            if (req.align == 0) ctAlign = kCTTextAlignmentLeft;
            else if (req.align == 2) ctAlign = kCTTextAlignmentRight;
            else if (req.align == 3) ctAlign = kCTTextAlignmentJustified;

            CGFloat lineSpacingMultiple = req.exactLeading ? 1.0 : std::max(0.1f, req.lineSpacing);
            // Exact leading: every line box is the pitch tall, so baselines sit that far apart.
            CGFloat linePitch = req.exactLeading ? std::max(1.0f, req.fontSize * std::max(0.1f, req.lineSpacing)) : 0.0;
            CGFloat linePitchMax = req.exactLeading ? linePitch : 0.0;
            // Paragraph indents and spacing, px. A tail indent below 0 counts from the trailing edge.
            CGFloat headIndent = req.indentL, firstIndent = req.indentL + req.indentFirst, tailIndent = -req.indentR;
            CGFloat spaceBefore = std::max(0.0f, req.spaceBefore), spaceAfter = std::max(0.0f, req.spaceAfter);
            CTParagraphStyleSetting paragraphSettings[] = {
               { kCTParagraphStyleSpecifierAlignment, sizeof(ctAlign), &ctAlign },
               { kCTParagraphStyleSpecifierLineHeightMultiple,
                 sizeof(lineSpacingMultiple), &lineSpacingMultiple },
               { kCTParagraphStyleSpecifierHeadIndent, sizeof(headIndent), &headIndent },
               { kCTParagraphStyleSpecifierFirstLineHeadIndent, sizeof(firstIndent), &firstIndent },
               { kCTParagraphStyleSpecifierTailIndent, sizeof(tailIndent), &tailIndent },
               { kCTParagraphStyleSpecifierParagraphSpacingBefore, sizeof(spaceBefore), &spaceBefore },
               { kCTParagraphStyleSpecifierParagraphSpacing, sizeof(spaceAfter), &spaceAfter },
               { kCTParagraphStyleSpecifierMinimumLineHeight, sizeof(linePitch), &linePitch },
               { kCTParagraphStyleSpecifierMaximumLineHeight, sizeof(linePitchMax), &linePitchMax },
            };
            CTParagraphStyleRef paragraphStyle =
               CTParagraphStyleCreate(paragraphSettings, 9);

            CFStringRef cfText = CFStringCreateWithCString(kCFAllocatorDefault, req.text.c_str(), kCFStringEncodingUTF8);
            CFNumberRef kern =
               CFNumberCreate(kCFAllocatorDefault, kCFNumberFloatType, &req.tracking);
            CFNumberRef strokeNum =
               CFNumberCreate(kCFAllocatorDefault, kCFNumberFloatType, &strokeSetting);

            // A font at a size; bold / italic: the family's own face when it has one, else a drawn bold (fakeBold:
            // fill + stroke) or a slant.
            auto styledFont = [&](const std::string& name, float pointSize, bool bold, bool italic, bool& fakeBold) -> CTFontRef
            {
               CFStringRef nameRef = CFStringCreateWithCString(kCFAllocatorDefault, name.c_str(), kCFStringEncodingUTF8);
               CTFontRef f = CTFontCreateWithName(nameRef, pointSize, nullptr);
               if (nameRef != nullptr)
                  CFRelease(nameRef);
               fakeBold = false;
               if (bold || italic)
               {
                  const CTFontSymbolicTraits want = (bold ? kCTFontBoldTrait : 0) | (italic ? kCTFontItalicTrait : 0);
                  CTFontRef styled = CTFontCreateCopyWithSymbolicTraits(f, pointSize, nullptr, want, want);
                  if (styled == nullptr && bold && italic)
                     styled = CTFontCreateCopyWithSymbolicTraits(f, pointSize, nullptr, kCTFontBoldTrait, kCTFontBoldTrait);
                  if (styled != nullptr)
                  {
                     CFRelease(f);
                     f = styled;
                  }
                  const CTFontSymbolicTraits got = CTFontGetSymbolicTraits(f);
                  fakeBold = bold && (got & kCTFontBoldTrait) == 0;
                  if (italic && (got & kCTFontItalicTrait) == 0)
                  {
                     const CGAffineTransform slant = CGAffineTransformMake(1.0, 0.0, 0.21, 1.0, 0.0, 0.0);
                     if (CTFontRef sl = CTFontCreateCopyWithAttributes(f, pointSize, &slant, nullptr))
                     {
                        CFRelease(f);
                        f = sl;
                     }
                  }
               }
               return f;
            };
            // Byte offset in the UTF-8 text -> UTF-16 index, for the spans.
            std::vector<CFIndex> u16;
            if (!req.spans.empty())
            {
               u16.assign(req.text.size() + 1, 0);
               CFIndex k = 0;
               for (size_t i = 0; i < req.text.size(); i++)
               {
                  u16[i] = k;
                  const unsigned char c = (unsigned char)req.text[i];
                  if ((c & 0xC0) != 0x80)
                     k += (c >= 0xF0) ? 2 : 1;
               }
               u16[req.text.size()] = k;
            }

            auto buildAttrString = [&](float pointSize) -> CFAttributedStringRef
            {
               bool fakeBold = false;
               CTFontRef trialFont = styledFont(req.fontName, pointSize, req.bold, req.italic, fakeBold);
               float fakeStroke = -3.0f;   // percent of the size; negative = fill and stroke
               CFNumberRef fakeStrokeNum = CFNumberCreate(kCFAllocatorDefault, kCFNumberFloatType, &fakeStroke);
               const bool useFake = fakeBold && req.outlineWidth <= 0.0f;
               int ul = req.underline ? kCTUnderlineStyleSingle : kCTUnderlineStyleNone;
               CFNumberRef ulNum = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &ul);

               // Kerning on: tracking adds to the font's pair kerning. Off: a fixed kern replaces it (0 = none).
               CFStringRef keys[9] = {
                  kCTFontAttributeName, kCTForegroundColorAttributeName,
                  req.kerning ? kCTTrackingAttributeName : kCTKernAttributeName,
                  kCTStrokeWidthAttributeName, kCTStrokeColorAttributeName,
                  kCTParagraphStyleAttributeName, kCTUnderlineStyleAttributeName
               };
               CFTypeRef values[9] = { trialFont, fillColor, kern, useFake ? fakeStrokeNum : strokeNum,
                                       useFake ? fillColor : strokeColor, paragraphStyle, ulNum };
               CFIndex nAttr = 7;
               // Own underline colour; OpenType language (locale forms, e.g. Turkish i).
               CGColorRef ulColor = nullptr;
               if (req.underline && req.underlineOwn)
               {
                  ulColor = SrgbColor(colorSpace, req.underlineColor[0], req.underlineColor[1], req.underlineColor[2],
                                                    std::clamp(req.underlineColor[3], 0.0f, 1.0f));
                  keys[nAttr] = kCTUnderlineColorAttributeName;
                  values[nAttr++] = ulColor;
               }
               CFStringRef langRef = nullptr;
               if (!req.language.empty())
               {
                  langRef = CFStringCreateWithCString(kCFAllocatorDefault, req.language.c_str(), kCFStringEncodingUTF8);
                  keys[nAttr] = kCTLanguageAttributeName;
                  values[nAttr++] = langRef;
               }
               CFDictionaryRef attrs = CFDictionaryCreate(
                  kCFAllocatorDefault, (const void**)keys, (const void**)values, nAttr,
                  &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
               if (ulColor != nullptr) CGColorRelease(ulColor);
               if (langRef != nullptr) CFRelease(langRef);
               CFRelease(fakeStrokeNum);
               CFRelease(ulNum);
               CFAttributedStringRef result =
                  CFAttributedStringCreate(kCFAllocatorDefault, cfText, attrs);
               CFRelease(attrs);
               CFRelease(trialFont);
               if (!req.spans.empty() && result != nullptr)
               {
                  // Styled runs: each range gets its own font, colour, tracking, underline and drawn bold.
                  CFMutableAttributedStringRef m = CFAttributedStringCreateMutableCopy(kCFAllocatorDefault, 0, result);
                  CFRelease(result);
                  const CFIndex total = CFAttributedStringGetLength(m);
                  const float scale = req.fontSize > 0.0f ? pointSize / req.fontSize : 1.0f;
                  for (const TextRasterRequest::Span& sp : req.spans)
                  {
                     if (sp.start >= req.text.size() || sp.len == 0)
                        continue;
                     const CFIndex a = u16[sp.start], b = u16[std::min(req.text.size(), sp.start + sp.len)];
                     if (b <= a || b > total)
                        continue;
                     const CFRange r = CFRangeMake(a, b - a);
                     bool fb = false;
                     CTFontRef f = styledFont(sp.font, std::max(1.0f, sp.size * scale), sp.bold, sp.italic, fb);
                     CGColorRef col = SrgbColor(colorSpace, sp.color[0], sp.color[1], sp.color[2], std::clamp(sp.color[3], 0.0f, 1.0f));
                     float tr = sp.tracking;
                     CFNumberRef trNum = CFNumberCreate(kCFAllocatorDefault, kCFNumberFloatType, &tr);
                     int sul = sp.underline ? kCTUnderlineStyleSingle : kCTUnderlineStyleNone;
                     CFNumberRef sulNum = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &sul);
                     const bool fake = fb && req.outlineWidth <= 0.0f;
                     float sw = fake ? -3.0f : strokeSetting;
                     CFNumberRef swNum = CFNumberCreate(kCFAllocatorDefault, kCFNumberFloatType, &sw);
                     // OpenType features of the run: tags on, "-liga" standard ligatures off.
                     bool ligaOff = false, kernOff = false;
                     if (!sp.features.empty())
                     {
                        CFMutableArrayRef feats = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
                        std::istringstream fin(sp.features);
                        std::string tag;
                        while (fin >> tag)
                        {
                           const bool off = tag[0] == '-';
                           const std::string t = off ? tag.substr(1) : tag;
                           if (t.size() != 4)
                              continue;
                           if (t == "liga" && off)
                              ligaOff = true;
                           if (t == "kern" && off)
                              kernOff = true;   // CoreText's pair kerning goes with a fixed kern, below
                           int v = off ? 0 : 1;
                           CFStringRef tRef = CFStringCreateWithCString(kCFAllocatorDefault, t.c_str(), kCFStringEncodingUTF8);
                           CFNumberRef vRef = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &v);
                           const void* fk[2] = { kCTFontOpenTypeFeatureTag, kCTFontOpenTypeFeatureValue };
                           const void* fv[2] = { tRef, vRef };
                           CFDictionaryRef d = CFDictionaryCreate(kCFAllocatorDefault, fk, fv, 2, &kCFTypeDictionaryKeyCallBacks,
                                                                  &kCFTypeDictionaryValueCallBacks);
                           CFArrayAppendValue(feats, d);
                           CFRelease(d);
                           CFRelease(tRef);
                           CFRelease(vRef);
                        }
                        if (CFArrayGetCount(feats) > 0)
                        {
                           const void* dk[1] = { kCTFontFeatureSettingsAttribute };
                           const void* dv[1] = { feats };
                           CFDictionaryRef da = CFDictionaryCreate(kCFAllocatorDefault, dk, dv, 1, &kCFTypeDictionaryKeyCallBacks,
                                                                   &kCFTypeDictionaryValueCallBacks);
                           CTFontDescriptorRef desc = CTFontDescriptorCreateWithAttributes(da);
                           if (CTFontRef ff = CTFontCreateCopyWithAttributes(f, 0.0, nullptr, desc))
                           {
                              CFRelease(f);
                              f = ff;
                           }
                           CFRelease(desc);
                           CFRelease(da);
                        }
                        CFRelease(feats);
                     }
                     CFAttributedStringSetAttribute(m, r, kCTFontAttributeName, f);
                     CFAttributedStringSetAttribute(m, r, kCTForegroundColorAttributeName, col);
                     if (ligaOff)
                     {
                        int lg = 0;
                        CFNumberRef lgNum = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &lg);
                        CFAttributedStringSetAttribute(m, r, kCTLigatureAttributeName, lgNum);
                        CFRelease(lgNum);
                     }
                     // Kerning off with a fixed kern (1/1000 em) replaces the font's pairs; else tracking adds to them.
                     if (sp.kernMode == 2 || !req.kerning || kernOff)
                     {
                        float kv = tr + (kernOff && sp.kernMode != 2 ? 0.0f : sp.kern) * 0.001f * std::max(1.0f, sp.size * scale);
                        CFNumberRef kvNum = CFNumberCreate(kCFAllocatorDefault, kCFNumberFloatType, &kv);
                        CFAttributedStringSetAttribute(m, r, kCTKernAttributeName, kvNum);
                        CFRelease(kvNum);
                     }
                     else
                        CFAttributedStringSetAttribute(m, r, kCTTrackingAttributeName, trNum);
                     CFAttributedStringSetAttribute(m, r, kCTUnderlineStyleAttributeName, sulNum);
                     CFAttributedStringSetAttribute(m, r, kCTStrokeWidthAttributeName, swNum);
                     CFAttributedStringSetAttribute(m, r, kCTStrokeColorAttributeName, fake ? col : strokeColor);
                     CFRelease(f);
                     CGColorRelease(col);
                     CFRelease(trNum);
                     CFRelease(sulNum);
                     CFRelease(swNum);
                  }
                  result = m;
               }
               return result;
            };

            const double sx = std::max(0.01f, req.scaleX);
            const double sy = std::max(0.01f, req.scaleY);
            CGContextSaveGState(ctx);
            const double anchorX = width * req.posX;
            const double anchorY = height * (1.0 - req.posY);
            CGContextTranslateCTM(ctx, anchorX, anchorY);
            CGContextScaleCTM(ctx, sx, sy);
            CGContextTranslateCTM(ctx, -anchorX, -anchorY);

            // Highlight bands sit on each line; strike lines move with the letters (baseShift).
            auto lineBand = [&](CTLineRef line, CGPoint o)
            {
               CGFloat a = 0, d = 0, lead = 0;
               const double w = CTLineGetTypographicBounds(line, &a, &d, &lead) - CTLineGetTrailingWhitespaceWidth(line);
               if (w <= 0.0)
                  return;
               if (req.highlight)
               {
                  CGContextSetRGBFillColor(ctx, req.highlightColor[0], req.highlightColor[1], req.highlightColor[2],
                                           std::clamp(req.highlightColor[3], 0.0f, 1.0f));
                  CGContextFillRect(ctx, CGRectMake(o.x, o.y - d, w, a + d));
               }
            };
            auto lineStrike = [&](CTLineRef line, CGPoint o)
            {
               if (!req.strike)
                  return;
               CGFloat a = 0, d = 0, lead = 0;
               const double w = CTLineGetTypographicBounds(line, &a, &d, &lead) - CTLineGetTrailingWhitespaceWidth(line);
               const CGFloat t = std::max<CGFloat>(1.0, a / 14.0);
               if (req.strikeOwn)
                  CGContextSetRGBFillColor(ctx, req.strikeColor[0], req.strikeColor[1], req.strikeColor[2],
                                           std::clamp(req.strikeColor[3], 0.0f, 1.0f));
               else
                  CGContextSetFillColorWithColor(ctx, fillColor);
               CGContextFillRect(ctx, CGRectMake(o.x, o.y + req.baseShift + a * 0.3 - t * 0.5, w, t));
            };

            if (req.wordWrap)
            {
               const CGFloat boxW = std::max(8.0, (double)width * std::max(0.05f, req.wrapWidth) / sx);
               const CGFloat boxH = std::max(8.0, (double)height * std::max(0.05f, req.wrapHeight) / sy);

               float usedSize = req.fontSize;
               if (req.fitToBox)
               {
                  float lo = 4.0f;
                  float hi = std::max(5.0f, req.fontSize);
                  for (int i = 0; i < 9; i++)
                  {
                     const float mid = (lo + hi) * 0.5f;
                     CFAttributedStringRef trial = buildAttrString(mid);
                     CTFramesetterRef trialSetter =
                        CTFramesetterCreateWithAttributedString(trial);
                     CGSize fit = CTFramesetterSuggestFrameSizeWithConstraints(
                        trialSetter, CFRangeMake(0, 0), nullptr, CGSizeMake(boxW, CGFLOAT_MAX),
                        nullptr);
                     CFRelease(trialSetter);
                     CFRelease(trial);

                     if (fit.height <= boxH && fit.width <= boxW)
                        lo = mid;
                     else
                        hi = mid;
                  }
                  usedSize = lo;
               }

               CFAttributedStringRef finalString = buildAttrString(usedSize);
               CTFramesetterRef setter = CTFramesetterCreateWithAttributedString(finalString);
               CGSize finalFit = CTFramesetterSuggestFrameSizeWithConstraints(
                  setter, CFRangeMake(0, 0), nullptr, CGSizeMake(boxW, CGFLOAT_MAX), nullptr);

               const CGFloat frameH = std::max(finalFit.height, (CGFloat)1.0);
               CGRect box = CGRectMake(anchorX - boxW * 0.5, anchorY - frameH * 0.5, boxW, frameH);
               CGPathRef path = CGPathCreateWithRect(box, nullptr);
               CTFrameRef frame = CTFramesetterCreateFrame(setter, CFRangeMake(0, 0), path, nullptr);
               CFArrayRef frameLines = CTFrameGetLines(frame);
               const CFIndex nLines = CFArrayGetCount(frameLines);
               std::vector<CGPoint> origins((size_t)std::max<CFIndex>(1, nLines));
               if (nLines > 0)
                  CTFrameGetLineOrigins(frame, CFRangeMake(0, 0), origins.data());
               auto at = [&](CFIndex i) { return CGPointMake(box.origin.x + origins[i].x, box.origin.y + origins[i].y); };
               if (req.highlight)
                  for (CFIndex i = 0; i < nLines; i++)
                     lineBand((CTLineRef)CFArrayGetValueAtIndex(frameLines, i), at(i));
               CGContextSaveGState(ctx);
               CGContextTranslateCTM(ctx, 0, req.baseShift);
               CTFrameDraw(frame, ctx);
               CGContextRestoreGState(ctx);
               if (req.strike)
                  for (CFIndex i = 0; i < nLines; i++)
                     lineStrike((CTLineRef)CFArrayGetValueAtIndex(frameLines, i), at(i));
               CFRelease(frame);
               CGPathRelease(path);
               CFRelease(setter);
               CFRelease(finalString);
               outFittedSize = usedSize;
            }
            else
            {
               CFAttributedStringRef single = buildAttrString(req.fontSize);
               CTLineRef line = CTLineCreateWithAttributedString(single);
               CGRect bounds = CTLineGetImageBounds(line, ctx);
               double originX = anchorX;
               double originY = anchorY - bounds.size.height * 0.5;
               if (req.align == 1 || req.align == 3)
                  originX -= bounds.size.width * 0.5;
               else if (req.align == 2)
                  originX -= bounds.size.width;

               lineBand(line, CGPointMake(originX, originY));
               CGContextSetTextPosition(ctx, originX, originY + req.baseShift);
               CTLineDraw(line, ctx);
               lineStrike(line, CGPointMake(originX, originY));
               CFRelease(line);
               CFRelease(single);
               outFittedSize = req.fontSize;
            }

            CGContextRestoreGState(ctx);

            CFRelease(strokeNum);
            CFRelease(kern);
            CFRelease(cfText);
            CFRelease(paragraphStyle);
            CGColorRelease(strokeColor);
            CGColorRelease(fillColor);
            CGContextRelease(ctx);
         }

         CGColorSpaceRelease(colorSpace);
      }
   }

   bool LoadModel(const std::string& path, std::vector<ModelVertex>& outVertices,
                  std::vector<unsigned int>& outIndices, std::string& outError)
   {
      @autoreleasepool
      {
         outVertices.clear();
         outIndices.clear();

         NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
         NSURL* url = [NSURL fileURLWithPath:nsPath];
         if (![[NSFileManager defaultManager] fileExistsAtPath:nsPath])
         {
            outError = "file not found";
            return false;
         }

         // Ask ModelIO for exactly the layout core/Mesh.h uses, so the vertex
         // data can be memcpy'd out rather than converted attribute by attribute.
         MDLVertexDescriptor* descriptor = [[MDLVertexDescriptor alloc] init];
         descriptor.attributes[0] = [[MDLVertexAttribute alloc]
            initWithName:MDLVertexAttributePosition format:MDLVertexFormatFloat3 offset:0 bufferIndex:0];
         descriptor.attributes[1] = [[MDLVertexAttribute alloc]
            initWithName:MDLVertexAttributeNormal format:MDLVertexFormatFloat3 offset:12 bufferIndex:0];
         descriptor.attributes[2] = [[MDLVertexAttribute alloc]
            initWithName:MDLVertexAttributeTextureCoordinate format:MDLVertexFormatFloat2 offset:24 bufferIndex:0];
         descriptor.layouts[0] = [[MDLVertexBufferLayout alloc] initWithStride:32];

         NSError* error = nil;
         MDLAsset* asset = [[MDLAsset alloc] initWithURL:url
                                       vertexDescriptor:descriptor
                                        bufferAllocator:nil
                                       preserveTopology:NO
                                                  error:&error];
         if (asset == nil)
         {
            outError = error != nil ? std::string([[error localizedDescription] UTF8String])
                                    : std::string("could not read model");
            return false;
         }

         // Flatten the scene graph: a file can hold many meshes under nested
         // transforms, and the graph here has no concept of an object hierarchy.
         NSArray<MDLObject*>* meshes = [asset childObjectsOfClass:[MDLMesh class]];
         if ([meshes count] == 0)
         {
            outError = "file contains no mesh";
            return false;
         }

         for (MDLObject* object in meshes)
         {
            MDLMesh* mesh = (MDLMesh*)object;

            // Files often ship without normals - most STLs, plenty of OBJs -
            // and without these the surface renders unlit and flat black.
            if ([mesh vertexAttributeDataForAttributeNamed:MDLVertexAttributeNormal] == nil)
               [mesh addNormalsWithAttributeNamed:MDLVertexAttributeNormal creaseThreshold:0.5f];
            if ([mesh vertexAttributeDataForAttributeNamed:MDLVertexAttributeTextureCoordinate] == nil)
            {
               // Wrapped in a try: the generator throws on degenerate geometry,
               // and a model without UVs is still worth showing.
               @try
               {
                  [mesh addUnwrappedTextureCoordinatesForAttributeNamed:MDLVertexAttributeTextureCoordinate];
               }
               @catch (NSException*) {}
            }

            MDLVertexAttributeData* positions =
               [mesh vertexAttributeDataForAttributeNamed:MDLVertexAttributePosition];
            MDLVertexAttributeData* normals =
               [mesh vertexAttributeDataForAttributeNamed:MDLVertexAttributeNormal];
            MDLVertexAttributeData* uvs =
               [mesh vertexAttributeDataForAttributeNamed:MDLVertexAttributeTextureCoordinate];
            if (positions == nil)
               continue;

            const unsigned int base = (unsigned int)outVertices.size();
            const NSUInteger vertexCount = mesh.vertexCount;
            for (NSUInteger i = 0; i < vertexCount; i++)
            {
               ModelVertex v;
               const char* p = (const char*)positions.dataStart + i * positions.stride;
               std::memcpy(&v.px, p, sizeof(float) * 3);
               if (normals != nil)
               {
                  const char* n = (const char*)normals.dataStart + i * normals.stride;
                  std::memcpy(&v.nx, n, sizeof(float) * 3);
               }
               if (uvs != nil)
               {
                  const char* t = (const char*)uvs.dataStart + i * uvs.stride;
                  std::memcpy(&v.u, t, sizeof(float) * 2);
               }
               outVertices.push_back(v);
            }

            for (MDLSubmesh* submesh in mesh.submeshes)
            {
               // preserveTopology:NO above asks ModelIO to triangulate, but a
               // submesh can still arrive as something else; anything that is
               // not triangles is skipped rather than read as garbage indices.
               if (submesh.geometryType != MDLGeometryTypeTriangles)
                  continue;

               const NSUInteger count = submesh.indexCount;
               const void* raw = submesh.indexBuffer.map.bytes;
               if (raw == nullptr)
                  continue;

               switch (submesh.indexType)
               {
                  case MDLIndexBitDepthUInt32:
                  case MDLIndexBitDepthInvalid:
                     for (NSUInteger i = 0; i < count; i++)
                        outIndices.push_back(base + ((const uint32_t*)raw)[i]);
                     break;
                  case MDLIndexBitDepthUInt16:
                     for (NSUInteger i = 0; i < count; i++)
                        outIndices.push_back(base + ((const uint16_t*)raw)[i]);
                     break;
                  case MDLIndexBitDepthUInt8:
                     for (NSUInteger i = 0; i < count; i++)
                        outIndices.push_back(base + ((const uint8_t*)raw)[i]);
                     break;
               }
            }
         }

         if (outVertices.empty() || outIndices.empty())
         {
            outError = "model produced no triangles";
            return false;
         }
         return true;
      }
   }

   std::string OpenVideoDialog()
   {
      @autoreleasepool
      {
         NSOpenPanel* panel = [NSOpenPanel openPanel];
         [panel setCanChooseFiles:YES];
         [panel setCanChooseDirectories:NO];
         [panel setAllowsMultipleSelection:NO];
         [panel setTitle:@"Open video"];

         if (@available(macOS 11.0, *))
            [panel setAllowedContentTypes:@[ UTTypeMovie, UTTypeVideo, UTTypeQuickTimeMovie, UTTypeMPEG4Movie ]];

         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [[panel URLs] firstObject];
         if (url == nil)
            return std::string();
         return std::string([[url path] UTF8String]);
      }
   }

   VideoHandle* VideoOpen(const std::string& path, std::string& outError)
   {
      @autoreleasepool
      {
         NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
         NSURL* url = [NSURL fileURLWithPath:nsPath];
         AVAsset* asset = [AVAsset assetWithURL:url];
         if (asset == nil)
         {
            outError = "could not open file";
            return nullptr;
         }

         NSArray<AVAssetTrack*>* tracks = [asset tracksWithMediaType:AVMediaTypeVideo];
         if ([tracks count] == 0)
         {
            outError = "no video track in this file";
            return nullptr;
         }

         VideoHandle* h = new VideoHandle();
         h->asset = asset;
         h->track = [tracks firstObject];
         CGSize size = [h->track naturalSize];
         h->width = (int)std::abs(size.width);
         h->height = (int)std::abs(size.height);
         // A container with no declared duration reports kCMTimeIndefinite,
         // which CMTimeGetSeconds turns into NaN - and NaN sails through
         // every `duration > 0` guard downstream as "unknown" only by luck.
         // Fall back to the video track's own time range, and store a clean
         // 0.0 (= unknown, no loop) when neither says.
         double declaredDuration = CMTimeGetSeconds([asset duration]);
         if (!std::isfinite(declaredDuration) || declaredDuration <= 0.0)
            declaredDuration = CMTimeGetSeconds([h->track timeRange].duration);
         h->duration = (std::isfinite(declaredDuration) && declaredDuration > 0.0) ? declaredDuration : 0.0;
         h->nominalFps = [h->track nominalFrameRate];
         if (h->nominalFps <= 0.0)
            h->nominalFps = 30.0;
         if (Bench::MediaIoEnabled().load(std::memory_order_relaxed))
         {
            h->bench = std::make_unique<Bench::MediaDecodeStats>();
            h->bench->nominalFps = h->nominalFps;
         }

         if (!StartStream(h, h->stream, 0.0, outError))
         {
            delete h;
            return nullptr;
         }
         // The first frame is pulled here, before the decode thread exists:
         // its buffer gives the decoded size (which is what the RGBA frames
         // will be), and the thread starts with it pending.
         h->pending = DecodeNext(h->stream, h->pendingPts);
         if (h->pending != nullptr)
         {
            CVImageBufferRef pb = CMSampleBufferGetImageBuffer(h->pending);
            h->width = (int)CVPixelBufferGetWidth(pb);
            h->height = (int)CVPixelBufferGetHeight(pb);
            if (h->bench)
               h->bench->decoded.fetch_add(1, std::memory_order_relaxed);
         }
         {
            std::lock_guard<std::mutex> lock(gVideoCacheMutex);
            gVideoHandles.push_back(h);
         }
         h->thread = std::thread(DecodeThreadMain, h);
         return h;
      }
   }

   void VideoClose(VideoHandle* handle)
   {
      if (handle == nullptr)
         return;
      {
         std::lock_guard<std::mutex> lock(handle->mutex);
         handle->stop = true;
      }
      handle->cv.notify_all();
      if (handle->thread.joinable())
         handle->thread.join();
      @autoreleasepool
      {
         ReleasePending(handle);
         CloseStream(handle->stream);
         ClearStandby(handle);
         handle->track = nil;
         handle->asset = nil;
      }
      // Give this handle's frames back to the shared budget, and take it out
      // of the registry, before it is freed - eviction on another thread must
      // never reach a handle that is on its way out.
      {
         std::lock_guard<std::mutex> lock(gVideoCacheMutex);
         gVideoCacheBytes -= std::min(gVideoCacheBytes, handle->cacheBytes);
         gVideoHandles.erase(std::remove(gVideoHandles.begin(), gVideoHandles.end(), handle),
                             gVideoHandles.end());
      }
      delete handle;
   }

   int VideoWidth(VideoHandle* handle) { return handle ? handle->width : 0; }
   int VideoHeight(VideoHandle* handle) { return handle ? handle->height : 0; }
   double VideoDuration(VideoHandle* handle) { return handle ? handle->duration : 0.0; }

   // True while the decode thread has not yet reached the frame covering the
   // last requested time (and the stream has not ended), so a caller that
   // needs that exact frame calls again (VideoFrameAtExact).
   bool VideoDecodeIsCatchingUp(VideoHandle* handle)
   {
      if (handle == nullptr || handle->servedFromCache)
         return false;
      std::lock_guard<std::mutex> lock(handle->mutex);
      if (handle->eof)
         return false;
      return handle->decodeHead <= handle->target.load() + 0.001;
   }

   Bench::MediaDecodeStats* VideoBenchStats(VideoHandle* handle) { return handle ? handle->bench.get() : nullptr; }

   bool VideoFrameAt(VideoHandle* handle, double seconds, std::vector<unsigned char>& outPixels)
   {
      if (handle == nullptr || seconds < 0.0)
         return false;
      const bool callerHasFrame = !outPixels.empty();
      Bench::MediaDecodeStats* bench = handle->bench.get();
      const double callStartMs = Bench::MediaNowMs();
      handle->target.store(seconds);
      handle->servedFromCache = false;

      // 1. A frame a backward seek left in the cache (reverse playback,
      //    scrubbing back over the same span).
      double cachedPts = 0.0;
      const CacheResult cached = TryUseCache(handle, seconds, outPixels, cachedPts);
      if (cached != CacheResult::Miss)
      {
         handle->servedFromCache = true;
         if (bench)
         {
            bench->cacheHitMs.Push(Bench::MediaNowMs() - callStartMs);
            bench->cacheHits.fetch_add(1, std::memory_order_relaxed);
         }
         if (cached == CacheResult::Same)
            return false;
         handle->deliveredPts = cachedPts;
         if (bench)
            bench->deliveredPts = cachedPts;
         return true;
      }

      std::unique_lock<std::mutex> lock(handle->mutex);

      // 2. Behind what the stream can still serve, or well past where it
      //    is: ask the decode thread for a new stream. Until its first frame
      //    is ready the caller keeps showing what it has.
      const double base = handle->streamPts >= 0.0 ? handle->streamPts : handle->seekFrom;
      const bool backward = seconds < base - 0.001;
      const bool forwardJump = !handle->eof && seconds > std::max(base, handle->decodeHead) + 1.0;
      if (backward || forwardJump)
      {
         handle->seekGen++;
         handle->seekTarget = seconds;
         handle->seekFill = backward;
         handle->seekFrom = backward ? std::max(0.0, seconds - kReverseLookbackSeconds) : seconds;
         // A loop wrap (or any long jump back): park the next one's reader here.
         if (backward && (handle->eof || base - seconds > 1.0))
            // The same loop point comes back a little differently each time
            // (a wrap overshoots by up to a cook): keep the earliest, which
            // the parked frame covers for all of them.
            handle->prewarmAt = std::abs(seconds - handle->prewarmAt) < 0.5 ? std::min(seconds, handle->prewarmAt) : seconds;
         const bool standbyFits = StandbyCovers(handle->standbyAt, seconds);
         for (auto& f : handle->ready)
            GiveRecycled(handle, std::move(f.pixels));
         handle->ready.clear();
         handle->decodeHead = -1.0;
         handle->eof = false;
         handle->streamPts = -1.0;
         if (bench)
         {
            bench->readerRestarts.fetch_add(1, std::memory_order_relaxed);
            handle->seekRequestMs = callStartMs;
         }
         handle->cv.notify_all();
         // Swapping the parked reader in is only a pointer swap on the
         // decode thread: worth waiting for, so the wrap shows its frame now.
         if (standbyFits)
            handle->cv.wait_for(lock, std::chrono::milliseconds(4), [&] { return !handle->ready.empty(); });
      }

      // 3. Take the newest ready frame at or before `seconds` - or, right
      //    after a seek, the stream's first frame, which covers where it
      //    starts even when its pts is a hair past it.
      auto pickable = [&] {
         return !handle->ready.empty() &&
                (handle->ready.front().pts <= seconds + 0.001 || handle->streamPts < 0.0);
      };
      // The first frame a handle ever shows is waited for (a clip that was
      // just opened should not come up black for a cook).
      if (handle->deliveredPts < 0.0 && !pickable())
         handle->cv.wait_for(lock, std::chrono::milliseconds(500), pickable);

      bool picked = false;
      uint32_t superseded = 0;
      ReadyVideoFrame frame;
      while (!handle->ready.empty() &&
             (handle->ready.front().pts <= seconds + 0.001 || (handle->streamPts < 0.0 && !picked)))
      {
         if (picked)
         {
            GiveRecycled(handle, std::move(frame.pixels));
            superseded++;
         }
         frame = std::move(handle->ready.front());
         handle->ready.pop_front();
         picked = true;
      }
      if (!picked)
         return false;
      handle->cv.notify_all(); // room in `ready` again
      if (bench && superseded > 0)
         bench->dropped.fetch_add(superseded, std::memory_order_relaxed);
      handle->streamPts = frame.pts;
      if (callerHasFrame && SameFrame(frame.pts, handle->deliveredPts))
      {
         GiveRecycled(handle, std::move(frame.pixels));
         return false;
      }
      outPixels.swap(frame.pixels);
      GiveRecycled(handle, std::move(frame.pixels)); // the caller's previous frame
      handle->deliveredPts = frame.pts;
      if (bench)
      {
         bench->deliveredPts = frame.pts;
         // The loop boundary as the viewer sees it: from the seek request to
         // the first frame of the new position being handed back.
         if (handle->seekRequestMs >= 0.0)
         {
            bench->loopDecodeMs.Push(Bench::MediaNowMs() - handle->seekRequestMs);
            handle->seekRequestMs = -1.0;
         }
      }
      return true;
   }

   // =========================================================== recording

   struct RecorderHandle
   {
      AVAssetWriter* writer = nil;
      AVAssetWriterInput* input = nil;
      AVAssetWriterInputPixelBufferAdaptor* adaptor = nil;
      int width = 0;
      int height = 0;
      int fps = 30;
      std::atomic<long long> frameIndex { 0 }; // written only on encodeQueue; read from any thread

      // Whether frames handed to RecorderAppend are BGRA8 (the default,
      // matching a native glReadPixels) or RGBA8 (the caller's fallback when
      // its driver refused native BGRA readback). Set once, before the first
      // RecorderAppend of the take, by RecorderSetInputIsBgra - never
      // touched after that, so plain reads on encodeQueue are safe.
      bool inputIsBgra = true;
      // ProRes 4444 take: the RGBA fallback must carry alpha through instead
      // of forcing it opaque.
      bool keepAlpha = false;

      // Audio, all optional - nil/zero when the recording is video-only.
      AVAssetWriterInput* audioInput = nil;
      AVAudioFile* audioFile = nil;
      AVAudioFormat* audioFormat = nil;
      AVAudioPCMBuffer* audioScratch = nil; // reused read buffer
      double audioSampleRate = 44100.0;
      float audioGain = 1.0f; // RecorderOptions::audioVolume
      int64_t audioFramesWritten = 0;
      // Live audio the encoder was not ready to accept yet, interleaved,
      // waiting for the next attempt. RecorderAppendAudio runs on the render
      // thread, so it cannot spin waiting for readiness the way the encoder
      // worker does for video - it parks the samples here instead and retries.
      std::vector<float> audioBacklog;
      static constexpr size_t kMaxAudioBacklogFrames = 48000 * 30; // ~30s
      bool audioLoop = true;
      bool audioExhausted = false; // file ended and looping is off
      // Set once the audio track has been marked complete - either by
      // RecorderFinishAudioInput mid-take (an offline render whose audio
      // budget ran out before its last frames were written) or by the
      // worker's own finish. markAsFinished twice raises, so every site that
      // marks the audio input checks this first.
      bool audioFinished = false;

      // ---- encoder worker -------------------------------------------------
      // The render thread (OutputNode) only ever touches queueMutex/poolMutex
      // and the atomics below; everything past that point - appendPixelBuffer,
      // the CVPixelBuffer copy, the audio catch-up - runs on encodeQueue.
      //
      // A frame-count cap is resolution-blind: 4 frames of slack was 33MB at
      // 1080p but only ~2MB at 320x240, so the same constant left almost no
      // elasticity at recording resolutions users actually export at. A byte
      // budget scales with resolution instead. 256MB is a starting value, not
      // a measured one - it buys ~32 frames of elasticity at 1080p RGBA,
      // enough to absorb a transient encoder stall instead of dropping into
      // it immediately.
      static constexpr size_t kMaxQueueBytes = 256ull * 1024 * 1024;
      // Overridable per-instance for RecorderSetTestQueueByteBudget - real
      // hardware encoders drain far faster than any self-test can outrun, so
      // exercising the rejection path deterministically needs a shrinkable
      // ceiling rather than a slower consumer.
      size_t queueByteBudget = kMaxQueueBytes;

      struct QueuedFrame
      {
         std::vector<unsigned char> pixels;
         int repeatCount = 1;
      };

      std::mutex queueMutex;
      std::condition_variable queueCv;
      std::deque<QueuedFrame> frameQueue;
      size_t queuedBytes = 0; // guarded by queueMutex; sum of frameQueue[*].pixels.size()
      bool stopRequested = false;

      std::mutex poolMutex;
      std::vector<std::vector<unsigned char>> bufferPool;
      size_t poolBytes = 0; // guarded by poolMutex; sum of bufferPool[*].size()

      std::atomic<int> pendingCount { 0 };
      std::atomic<int> droppedCount { 0 };

      // The frame the pump is part-way through. requestMediaDataWhenReady's
      // block has to be able to return between repeats of one padded frame
      // and pick up where it left off, so this can't live on its stack.
      QueuedFrame current;
      int currentRemaining = 0;
      bool workerFinished = false;

      // The current frame's pixels, flipped top-down (and channel-swizzled if
      // not native BGRA) into this scratch buffer once, the moment it's
      // popped off the queue - not once per repeat. Each repeat still stamps
      // a fresh CVPixelBuffer from the adaptor's pool (re-appending one
      // CVPixelBuffer object across repeats wedges AVAssetWriterInputPixelBufferAdaptor -
      // confirmed by RECEXPORTTEST hanging when tried), but stamping is a
      // flat memcpy now instead of a per-pixel swizzle, which is what
      // actually breaks the feedback loop under padding.
      std::vector<unsigned char> currentFlipped;

      // The most recently *processed* frame's flipped bytes (not necessarily
      // the most recently written one - see RecorderPump). A repeatCount > 1
      // pads slots 0..N-2 with this instead of the new frame, so padding
      // never stamps content at a PTS earlier than when it was rendered.
      // Empty/unset (hasPrevFlipped == false) only for the first frame of a
      // take, which has nothing earlier to pad with.
      std::vector<unsigned char> prevFlipped;
      bool hasPrevFlipped = false;

      std::mutex writerMutex;
      dispatch_queue_t encodeQueue = nil;
      dispatch_semaphore_t workerDone = nil;
   };

   namespace
   {
      // Flips `pixels` (BGRA8 or RGBA8 bottom-up, per h->inputIsBgra) into
      // `out`, top-down and tightly packed (width*4 stride), swizzling
      // channels too if not native BGRA. Pure CPU byte-shuffling, no pool
      // involvement - this is the expensive half of a frame's conversion,
      // and doing it once per queued frame rather than once per repeat is
      // what breaks the padding-burst feedback loop.
      void FlipPixelsTopDown(RecorderHandle* h, const std::vector<unsigned char>& pixels,
                             std::vector<unsigned char>& out);

      // Stamps `flipped` into a fresh CVPixelBuffer from the adaptor's pool
      // and appends it at the current frameIndex, then catches audio up to
      // the new frame boundary. A fresh buffer every call, even across
      // repeats of the same padded frame - re-appending one CVPixelBuffer
      // object at successive PTS values wedges
      // AVAssetWriterInputPixelBufferAdaptor in practice, though Apple's own
      // docs describe it as a supported pattern. Only ever called from the
      // encoder queue.
      bool AppendFlippedToWriter(RecorderHandle* h, const std::vector<unsigned char>& flipped);

      // Marks the inputs finished and releases RecorderStop. Idempotent: the
      // pump below can reach it from more than one exit.
      void FinishWorker(RecorderHandle* h)
      {
         if (h->workerFinished)
            return;
         h->workerFinished = true;
         if (h->writer.status == AVAssetWriterStatusWriting)
         {
            [h->input markAsFinished];
            if (h->audioInput != nil && !h->audioFinished)
            {
               [h->audioInput markAsFinished];
               h->audioFinished = true;
            }
         }
         dispatch_semaphore_signal(h->workerDone);
      }

      // Runs on `encodeQueue`, driven by requestMediaDataWhenReadyOnQueue:.
      //
      // This used to be a plain dispatch_async loop that spin-waited whenever
      // the input reported not-ready, on the reasoning that
      // requestMediaDataWhenReady: only re-invokes its block on a
      // not-ready -> ready transition, so a frame arriving while the input was
      // still ready would never be picked up. That reasoning was right about
      // the API and wrong about the fix: with expectsMediaDataInRealTime = NO
      // nothing else re-arms the input, so under CPU pressure it stayed
      // not-ready for tens of seconds at a stretch and the spin-wait gave up
      // and abandoned frames - which is permanent A/V desync in the finished
      // movie, and exactly what INFINITE_RECEXPORTTEST caught on a loaded CI
      // runner. Appending anyway is not an option; AVFoundation raises.
      //
      // So: use the pull API, and keep the blocking-queue behaviour inside the
      // block. While the input is ready this waits on queueCv for work exactly
      // as before, which is what closes the hole the old comment described.
      // When the input goes not-ready it returns, and AVFoundation re-invokes
      // it on the transition back - no spinning, no deadline, no lost frames.
      // blockOnEmpty: AVFoundation's own invocation parks on queueCv waiting
      // for the next frame (that is what keeps a frame handed over while the
      // input was already ready from sitting until the next readiness
      // transition). A kick from RecorderKickEncoder must NOT park - it exists
      // to drain what is already queued and get out of the way - so it passes
      // false and returns the moment the queue is empty.
      void RecorderPump(RecorderHandle* h, bool blockOnEmpty = true)
      {
         while (h->input.isReadyForMoreMediaData)
         {
            if (h->writer.status != AVAssetWriterStatusWriting)
            {
               h->pendingCount.fetch_sub(h->currentRemaining, std::memory_order_relaxed);
               h->currentRemaining = 0;
               FinishWorker(h);
               return;
            }

            if (h->currentRemaining <= 0)
            {
               std::unique_lock<std::mutex> lock(h->queueMutex);
               if (blockOnEmpty)
                  h->queueCv.wait(lock, [h] { return !h->frameQueue.empty() || h->stopRequested; });
               if (h->frameQueue.empty() && !blockOnEmpty)
                  return; // a kick with nothing left to drain
               if (h->frameQueue.empty())
               {
                  lock.unlock();
                  FinishWorker(h); // stopRequested and fully drained
                  return;
               }
               h->current = std::move(h->frameQueue.front());
               h->frameQueue.pop_front();
               h->queuedBytes -= h->current.pixels.size();
               h->currentRemaining = h->current.repeatCount;

               // Flip once per queued frame, not once per repeat - this is
               // the fix for the feedback loop where a padding burst re-paid
               // the full conversion cost for byte-identical pixels on every
               // one of its repeats. Each repeat below still stamps a fresh
               // pool buffer, but from these already-flipped bytes, so it's a
               // flat memcpy rather than a per-pixel swizzle.
               FlipPixelsTopDown(h, h->current.pixels, h->currentFlipped);
            }

            // Padding fills the earlier slots (0..N-2 of this frame's N
            // repeats) with the *previous* frame's content and only the
            // final slot with this frame's own - so a padded repeat never
            // stamps new pixels at a PTS earlier than when they were
            // actually rendered. The very first frame of a take has no
            // previous frame to pad with, so every one of its slots uses its
            // own content; there is no better answer for slot zero.
            const bool isFinalRepeat = (h->currentRemaining == 1);
            const bool useNewFrame = isFinalRepeat || !h->hasPrevFlipped;
            const std::vector<unsigned char>& toAppend = useNewFrame ? h->currentFlipped : h->prevFlipped;

            if (!AppendFlippedToWriter(h, toAppend))
            {
               // Only a real writer failure reaches here now, and it is
               // counted rather than silently shortening the movie.
               h->pendingCount.fetch_sub(h->currentRemaining, std::memory_order_relaxed);
               h->droppedCount.fetch_add(h->currentRemaining, std::memory_order_relaxed);
               h->currentRemaining = 0;
            }
            else
            {
               h->pendingCount.fetch_sub(1, std::memory_order_relaxed);
               h->currentRemaining--;
            }

            if (h->currentRemaining <= 0)
            {
               // This frame becomes "the previous frame" for whatever comes
               // next, whether or not every one of its repeats actually made
               // it to the writer.
               h->prevFlipped.swap(h->currentFlipped);
               h->hasPrevFlipped = true;

               std::lock_guard<std::mutex> poolLock(h->poolMutex);
               const size_t bytes = h->current.pixels.size();
               if (h->poolBytes + bytes <= h->queueByteBudget)
               {
                  h->poolBytes += bytes;
                  h->bufferPool.push_back(std::move(h->current.pixels));
               }
            }
         }

         {
            std::lock_guard<std::mutex> lock(h->queueMutex);
            if (h->stopRequested && h->frameQueue.empty() && h->currentRemaining <= 0)
            {
               FinishWorker(h);
            }
         }
      }
   }

   namespace
   {
      // AVAssetWriterInput can accept linear-PCM CMSampleBuffers even when its
      // outputSettings ask for compressed AAC - it transcodes internally, the
      // same mechanism a microphone-to-.m4a recorder relies on. This is what
      // makes muxing an arbitrary source file painless: no encoder to drive by
      // hand, just PCM in.
      // AAC output settings the encoder will actually take for a source at
      // inputRate. It encodes only some rates (none above 48 kHz: an 88.2/96/192 kHz
      // file or device used to throw out of AVAssetWriterInput and kill the app) and
      // caps the bit rate by rate and channel count (160 kbps made anything under
      // 32 kHz, and 32 kHz mono, fail with "Cannot Encode Media"). The writer input
      // resamples a source rate it cannot encode. Windows does the same at
      // MediaWin.cpp's AddRecorderAudioStream.
      NSDictionary* AacOutputSettings(double inputRate, int channels, double wantedBitRate = 160000.0)
      {
         constexpr double kMaxRate = 48000.0;
         const double kWantedBitRate = wantedBitRate > 0.0 ? wantedBitRate : 160000.0;
         const UInt32 formatId = kAudioFormatMPEG4AAC;
         double rate = std::min(inputRate, kMaxRate);
         UInt32 size = 0;
         if (AudioFormatGetPropertyInfo(kAudioFormatProperty_AvailableEncodeSampleRates, sizeof(formatId),
                                        &formatId, &size) == noErr && size >= sizeof(AudioValueRange))
         {
            std::vector<AudioValueRange> rates(size / sizeof(AudioValueRange));
            if (AudioFormatGetProperty(kAudioFormatProperty_AvailableEncodeSampleRates, sizeof(formatId),
                                       &formatId, &size, rates.data()) == noErr)
            {
               // The nearest supported rate at or above the source's, else the highest.
               double best = 0.0, highest = 0.0;
               for (const AudioValueRange& r : rates)
               {
                  const double v = r.mMaximum;
                  if (v > kMaxRate)
                     continue;
                  highest = std::max(highest, v);
                  if (v >= rate && (best == 0.0 || v < best))
                     best = v;
               }
               if (best > 0.0 || highest > 0.0)
                  rate = best > 0.0 ? best : highest;
            }
         }

         NSMutableDictionary* settings = [@{
            AVFormatIDKey         : @(kAudioFormatMPEG4AAC),
            AVSampleRateKey       : @(rate),
            AVNumberOfChannelsKey : @(channels),
         } mutableCopy];

         // The bit rates an encoder for exactly this rate and channel count takes
         // (kAudioFormatProperty_AvailableEncodeBitRates ignores both and lists all).
         AudioStreamBasicDescription in = {};
         in.mSampleRate = rate;
         in.mFormatID = kAudioFormatLinearPCM;
         in.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
         in.mChannelsPerFrame = (UInt32)channels;
         in.mBitsPerChannel = 32;
         in.mFramesPerPacket = 1;
         in.mBytesPerFrame = in.mBytesPerPacket = 4 * (UInt32)channels;
         AudioStreamBasicDescription out = {};
         out.mSampleRate = rate;
         out.mFormatID = kAudioFormatMPEG4AAC;
         out.mChannelsPerFrame = (UInt32)channels;
         AudioConverterRef converter = nullptr;
         if (AudioConverterNew(&in, &out, &converter) == noErr)
         {
            if (AudioConverterGetPropertyInfo(converter, kAudioConverterApplicableEncodeBitRates, &size,
                                              nullptr) == noErr && size >= sizeof(AudioValueRange))
            {
               std::vector<AudioValueRange> bitRates(size / sizeof(AudioValueRange));
               if (AudioConverterGetProperty(converter, kAudioConverterApplicableEncodeBitRates, &size,
                                             bitRates.data()) == noErr)
               {
                  // The highest bit rate it takes up to 160 kbps; failing that its
                  // lowest; with no list the encoder picks its own.
                  double best = 0.0, lowest = 0.0;
                  for (const AudioValueRange& r : bitRates)
                  {
                     if (r.mMaximum <= 0.0)
                        continue;
                     lowest = lowest == 0.0 ? r.mMaximum : std::min(lowest, r.mMaximum);
                     if (r.mMaximum <= kWantedBitRate)
                        best = std::max(best, r.mMaximum);
                  }
                  if (best > 0.0 || lowest > 0.0)
                     settings[AVEncoderBitRateKey] = @((NSInteger)(best > 0.0 ? best : lowest));
               }
            }
            AudioConverterDispose(converter);
         }
         return settings;
      }

      // The audio track's output settings for a take's options: the codec,
      // rate and channel count asked for (0 = the source's). AVAssetWriter
      // converts rate and channel count from the buffers it is handed, so the
      // read side keeps the source format. Every codec here was checked to
      // encode into both .mov and .mp4 (MP3 cannot be encoded by Core Audio).
      NSDictionary* AudioOutputSettings(double sourceRate, int sourceChannels, const RecorderOptions& o)
      {
         const double rate = o.audioRate > 0 ? (double)o.audioRate : sourceRate;
         const int ch = o.audioChannels == 1 || o.audioChannels == 2 ? o.audioChannels : sourceChannels;
         switch (o.audioCodec)
         {
            case RecorderOptions::Alac:
               return @{ AVFormatIDKey : @(kAudioFormatAppleLossless), AVSampleRateKey : @(std::min(rate, 192000.0)),
                         AVNumberOfChannelsKey : @(ch), AVEncoderBitDepthHintKey : @16 };
            case RecorderOptions::Pcm:
               return @{ AVFormatIDKey : @(kAudioFormatLinearPCM), AVSampleRateKey : @(std::min(rate, 192000.0)),
                         AVNumberOfChannelsKey : @(ch), AVLinearPCMBitDepthKey : @16,
                         AVLinearPCMIsFloatKey : @NO, AVLinearPCMIsBigEndianKey : @NO,
                         AVLinearPCMIsNonInterleaved : @NO };
            case RecorderOptions::Flac:
               return @{ AVFormatIDKey : @(kAudioFormatFLAC), AVSampleRateKey : @(std::min(rate, 192000.0)),
                         AVNumberOfChannelsKey : @(ch) };
            case RecorderOptions::Opus:
            {
               // Opus encodes at 48 kHz only.
               NSMutableDictionary* d = [@{ AVFormatIDKey : @(kAudioFormatOpus), AVSampleRateKey : @48000,
                                            AVNumberOfChannelsKey : @(ch) } mutableCopy];
               if (o.audioBitrateKbps > 0)
                  d[AVEncoderBitRateKey] = @(std::max(6, std::min(510, o.audioBitrateKbps)) * 1000);
               return d;
            }
            default:
               return AacOutputSettings(rate, ch, o.audioBitrateKbps > 0 ? o.audioBitrateKbps * 1000.0 : 160000.0);
         }
      }

      // The video track's output settings for a take's options. Every key here
      // was checked against AVAssetWriter on macOS 27 (an unknown key raises).
      // The VideoToolbox keys are spelled as their string values so the app
      // does not link VideoToolbox for three constants.
      NSDictionary* VideoOutputSettings(int width, int height, int fps, const RecorderOptions& o, bool mp4)
      {
         NSDictionary* colour = @{
            AVVideoColorPrimariesKey : AVVideoColorPrimaries_ITU_R_709_2,
            AVVideoTransferFunctionKey : AVVideoTransferFunction_ITU_R_709_2,
            AVVideoYCbCrMatrixKey : AVVideoYCbCrMatrix_ITU_R_709_2
         };
         int codec = o.codec;
         if (codec == RecorderOptions::ProRes && mp4)
            codec = RecorderOptions::H264; // ProRes lives in .mov only
         if (codec == RecorderOptions::ProRes)
         {
            AVVideoCodecType types[] = { AVVideoCodecTypeAppleProRes422Proxy, AVVideoCodecTypeAppleProRes422LT,
                                         AVVideoCodecTypeAppleProRes422, AVVideoCodecTypeAppleProRes422HQ,
                                         AVVideoCodecTypeAppleProRes4444, AVVideoCodecTypeAppleProRes4444 };
            if (@available(macOS 15.0, *))
               types[5] = AVVideoCodecTypeAppleProRes4444XQ; // before 15, XQ falls back to 4444
            const int i = std::max(0, std::min(5, o.proresProfile));
            return @{ AVVideoCodecKey : types[i], AVVideoWidthKey : @(width), AVVideoHeightKey : @(height),
                      AVVideoColorPropertiesKey : colour };
         }
         NSMutableDictionary* cp = [NSMutableDictionary dictionary];
         if (codec == RecorderOptions::MotionJpeg)
         {
            cp[AVVideoQualityKey] = @(std::max(0.0f, std::min(1.0f, o.quality)));
            return @{ AVVideoCodecKey : AVVideoCodecTypeJPEG, AVVideoWidthKey : @(width), AVVideoHeightKey : @(height),
                      AVVideoColorPropertiesKey : colour, AVVideoCompressionPropertiesKey : cp };
         }
         const bool hevc = codec == RecorderOptions::HEVC;
         const double bpp = hevc ? 0.20 : 0.30; // HEVC holds the same picture in about two thirds the bits
         const double fpsOr30 = fps > 0 ? fps : 30;
         const NSInteger autoRate = (NSInteger)std::min(80000000.0, std::max(2000000.0, (double)width * height * fpsOr30 * bpp));
         if (o.rateMode == RecorderOptions::RateQuality)
            cp[AVVideoQualityKey] = @(std::max(0.0f, std::min(1.0f, o.quality)));
         else
            cp[AVVideoAverageBitRateKey] = @(o.rateMode == RecorderOptions::RateBitrate && o.videoBitrateKbps > 0
                                                ? (NSInteger)o.videoBitrateKbps * 1000 : autoRate);
         if (o.maxBitrateKbps > 0)
            cp[@"DataRateLimits"] = @[ @((NSInteger)o.maxBitrateKbps * 1000 / 8), @1 ];
         if (o.keyInterval > 0)
            cp[AVVideoMaxKeyFrameIntervalKey] = @(o.keyInterval);
         cp[AVVideoAllowFrameReorderingKey] = @(o.bFrames);
         if (o.speed == RecorderOptions::SpeedRealtime)
            cp[@"PrioritizeEncodingSpeedOverQuality"] = @YES;
         cp[AVVideoProfileLevelKey] = hevc ? (id)@"HEVC_Main_AutoLevel" : AVVideoProfileLevelH264HighAutoLevel;
         return @{ AVVideoCodecKey : hevc ? AVVideoCodecTypeHEVC : AVVideoCodecTypeH264,
                   AVVideoWidthKey : @(width), AVVideoHeightKey : @(height),
                   AVVideoColorPropertiesKey : colour, AVVideoCompressionPropertiesKey : cp };
      }

      CMSampleBufferRef PCMBufferToSampleBuffer(AVAudioPCMBuffer* buffer, CMTime presentationTime)
      {
         if (buffer == nil || buffer.frameLength == 0)
            return NULL;

         CMFormatDescriptionRef formatDesc = NULL;
         OSStatus status = CMAudioFormatDescriptionCreate(
            kCFAllocatorDefault, buffer.format.streamDescription, 0, NULL, 0, NULL, NULL, &formatDesc);
         if (status != noErr || formatDesc == NULL)
            return NULL;

         CMSampleTimingInfo timing = {
            .duration = CMTimeMake(1, (int32_t)buffer.format.sampleRate),
            .presentationTimeStamp = presentationTime,
            .decodeTimeStamp = kCMTimeInvalid
         };

         CMSampleBufferRef sampleBuffer = NULL;
         status = CMSampleBufferCreate(kCFAllocatorDefault, NULL, false, NULL, NULL, formatDesc,
                                       (CMItemCount)buffer.frameLength, 1, &timing, 0, NULL, &sampleBuffer);
         CFRelease(formatDesc);
         if (status != noErr || sampleBuffer == NULL)
            return NULL;

         status = CMSampleBufferSetDataBufferFromAudioBufferList(
            sampleBuffer, kCFAllocatorDefault, kCFAllocatorDefault, 0, buffer.audioBufferList);
         if (status != noErr)
         {
            CFRelease(sampleBuffer);
            return NULL;
         }
         return sampleBuffer;
      }

      // How far a file's audio is appended for a given video frame count: one
      // second ahead of the picture. AVAssetWriter interleaves, and holds the
      // video input not-ready until the audio track has run ahead of it; with
      // audio appended only up to the picture, each waited for the other and a
      // long take stalled for good (a 600 s file stuck at frame ~1350 of 3600).
      // The overshoot at the end is trimmed by endSessionAtSourceTime on stop.
      int64_t FileAudioTargetFrames(RecorderHandle* h, long long videoFrames)
      {
         const int fps = std::max(1, h->fps);
         return (int64_t)((double)(videoFrames + fps) / (double)fps * h->audioSampleRate);
      }

      // Reads and appends whatever audio is needed to catch up to
      // targetSampleFrames, looping or stopping at the source's end per
      // audioLoop. Called with h->writerMutex held.
      void AppendAudioUpToLocked(RecorderHandle* h, int64_t targetSampleFrames)
      {
         if (h == nullptr || h->audioInput == nil || h->audioExhausted || h->audioFile == nil)
            return;
         if (h->writer.status != AVAssetWriterStatusWriting || h->audioFinished)
            return;

         while (h->audioFramesWritten < targetSampleFrames)
         {
            if (!h->audioInput.isReadyForMoreMediaData)
               return; // try again on the next video frame or audio flush

            AVAudioFramePosition remaining = h->audioFile.length - h->audioFile.framePosition;
            if (remaining <= 0)
            {
               if (!h->audioLoop)
               {
                  // No more audio will ever come: close the track now. Left open,
                  // the writer keeps holding the video input for audio past the
                  // file's end, and a take whose file ends near or before the
                  // picture's last frame could stall for good.
                  h->audioExhausted = true;
                  [h->audioInput markAsFinished];
                  h->audioFinished = true;
                  return;
               }
               h->audioFile.framePosition = 0;
               remaining = h->audioFile.length;
            }
            if (remaining <= 0)
               return; // a zero-length file: nothing to loop either

            const AVAudioFrameCount wanted = (AVAudioFrameCount)std::min<int64_t>(
               4096, targetSampleFrames - h->audioFramesWritten);
            const AVAudioFrameCount toRead =
               (AVAudioFrameCount)std::min<AVAudioFramePosition>(wanted, remaining);

            if (h->audioScratch == nil)
               h->audioScratch = [[AVAudioPCMBuffer alloc] initWithPCMFormat:h->audioFormat
                                                              frameCapacity:4096];
            h->audioScratch.frameLength = 0;

            NSError* err = nil;
            if (![h->audioFile readIntoBuffer:h->audioScratch frameCount:toRead error:&err] ||
                h->audioScratch.frameLength == 0)
               return;
            if (h->audioGain != 1.0f && h->audioScratch.floatChannelData != nullptr)
               for (AVAudioChannelCount c = 0; c < h->audioScratch.format.channelCount; c++)
                  for (AVAudioFrameCount i = 0; i < h->audioScratch.frameLength; i++)
                     h->audioScratch.floatChannelData[c][i] *= h->audioGain;

            CMTime pts = CMTimeMake(h->audioFramesWritten, (int32_t)h->audioSampleRate);
            CMSampleBufferRef sb = PCMBufferToSampleBuffer(h->audioScratch, pts);
            if (sb != NULL)
            {
               @try
               {
                  if (h->audioInput.isReadyForMoreMediaData)
                  {
                     [h->audioInput appendSampleBuffer:sb];
                     h->audioFramesWritten += h->audioScratch.frameLength;
                  }
               }
               @catch (NSException* e)
               {
                  CFRelease(sb);
                  return;
               }
               CFRelease(sb);
            }
         }
      }

      // Writes whatever live audio is waiting in h->audioBacklog, if the
      // encoder will currently take it. Caller holds writerMutex.
      //
      // -[AVAssetWriterInput appendSampleBuffer:] raises an ObjC exception
      // when readyForMoreMediaData is NO - it does not return NO - so calling
      // it unchecked terminates the app. The video path spin-waits on the
      // encoder queue and the file-audio path above returns to retry on the
      // next frame; live audio had neither, which made a stalled AAC encoder
      // a hard crash that loses the whole take.
      void FlushPendingAudioLocked(RecorderHandle* h)
      {
         if (h->audioInput == nil || h->audioBacklog.empty() || h->audioFinished)
            return;
         if (h->writer.status != AVAssetWriterStatusWriting)
            return;
         if (!h->audioInput.isReadyForMoreMediaData)
            return; // try again on the next drain

         @autoreleasepool
         {
            const int numFrames = (int)(h->audioBacklog.size() / 2);
            if (numFrames <= 0)
            {
               h->audioBacklog.clear();
               return;
            }

            if (h->audioScratch == nil || h->audioScratch.frameCapacity < (AVAudioFrameCount)numFrames)
            {
               h->audioScratch = [[AVAudioPCMBuffer alloc] initWithPCMFormat:h->audioFormat
                                                              frameCapacity:(AVAudioFrameCount)std::max(4096, numFrames)];
            }

            h->audioScratch.frameLength = (AVAudioFrameCount)numFrames;
            float* left = h->audioScratch.floatChannelData[0];
            float* right = h->audioFormat.channelCount > 1 ? h->audioScratch.floatChannelData[1] : nullptr;
            for (int i = 0; i < numFrames; i++)
            {
               const float l = h->audioBacklog[(size_t)i * 2 + 0] * h->audioGain;
               const float r = h->audioBacklog[(size_t)i * 2 + 1] * h->audioGain;
               left[i] = right != nullptr ? l : 0.5f * (l + r); // a mono track takes the mix, not the left side
               if (right != nullptr)
                  right[i] = r;
            }

            CMTime pts = CMTimeMake(h->audioFramesWritten, (int32_t)h->audioSampleRate);
            CMSampleBufferRef sb = PCMBufferToSampleBuffer(h->audioScratch, pts);
            if (sb != NULL)
            {
               [h->audioInput appendSampleBuffer:sb];
               CFRelease(sb);
               h->audioFramesWritten += numFrames;
               h->audioBacklog.clear();
            }
         }
      }

      // Flips `pixels` top-down into `out`, tightly packed (width*4 stride),
      // swizzling channels too if not native BGRA. Pure CPU work, no pool
      // involvement, so this always succeeds. Only ever called from
      // encodeQueue.
      void FlipPixelsTopDown(RecorderHandle* h, const std::vector<unsigned char>& pixels,
                            std::vector<unsigned char>& out)
      {
         const int w = h->width;
         const int height = h->height;
         const size_t rowBytes = (size_t)w * 4;
         out.resize(rowBytes * (size_t)height);

         if (h->inputIsBgra)
         {
            // Native path: incoming is BGRA8 bottom-up straight out of
            // glReadPixels(GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV), which on
            // essentially every desktop GPU is byte-for-byte the CVPixelBuffer's
            // 32BGRA layout already - no channel swizzle needed, just the
            // vertical flip glReadPixels always requires.
            for (int y = 0; y < height; y++)
            {
               const unsigned char* srcRow = pixels.data() + (size_t)(height - 1 - y) * rowBytes;
               memcpy(out.data() + (size_t)y * rowBytes, srcRow, rowBytes);
            }
         }
         else
         {
            // Fallback: the caller's driver refused native BGRA readback, so
            // this is RGBA8 bottom-up and still needs a per-pixel swizzle.
            for (int y = 0; y < height; y++)
            {
               const unsigned char* srcRow = pixels.data() + (size_t)(height - 1 - y) * rowBytes;
               unsigned char* dstRow = out.data() + (size_t)y * rowBytes;
               for (int x = 0; x < w; x++)
               {
                  dstRow[x * 4 + 0] = srcRow[x * 4 + 2];
                  dstRow[x * 4 + 1] = srcRow[x * 4 + 1];
                  dstRow[x * 4 + 2] = srcRow[x * 4 + 0];
                  dstRow[x * 4 + 3] = h->keepAlpha ? srcRow[x * 4 + 3] : 255;
               }
            }
         }
      }

      // Stamps `flipped` into a fresh CVPixelBuffer from the adaptor's pool,
      // appends it, catches audio up to the new frame boundary. Only ever
      // called from encodeQueue - see RecorderPump's comment for why a fresh
      // buffer every call, even across repeats of one padded frame.
      bool AppendFlippedToWriter(RecorderHandle* h, const std::vector<unsigned char>& flipped)
      {
         @autoreleasepool
         {
            // The adaptor's pixel buffer pool is finite and only recycles as
            // the encoder drains it, so a burst of frames - which is exactly
            // what constant-frame-rate padding produces - can exhaust it
            // transiently. Wait for a buffer instead of reporting a failure:
            // the caller's only response to false is to abandon the frame,
            // which silently shortens the movie and skews everything after it.
            CVPixelBufferRef buffer = NULL;
            CVReturn status = kCVReturnError;
            for (int attempt = 0; attempt < 5000; attempt++)
            {
               status = CVPixelBufferPoolCreatePixelBuffer(NULL, h->adaptor.pixelBufferPool, &buffer);
               if (status == kCVReturnSuccess && buffer != NULL)
                  break;
               if (h->writer.status != AVAssetWriterStatusWriting)
                  return false;
               [NSThread sleepForTimeInterval:0.001];
            }
            if (status != kCVReturnSuccess || buffer == NULL)
               return false;

            CVPixelBufferLockBaseAddress(buffer, 0);
            unsigned char* dst = (unsigned char*)CVPixelBufferGetBaseAddress(buffer);
            const size_t dstStride = CVPixelBufferGetBytesPerRow(buffer);
            const size_t rowBytes = (size_t)h->width * 4;
            const int height = h->height;
            if (dstStride == rowBytes)
            {
               memcpy(dst, flipped.data(), rowBytes * (size_t)height);
            }
            else
            {
               for (int y = 0; y < height; y++)
                  memcpy(dst + (size_t)y * dstStride, flipped.data() + (size_t)y * rowBytes, rowBytes);
            }
            CVPixelBufferUnlockBaseAddress(buffer, 0);

            CVBufferSetAttachment(buffer, kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
            CVBufferSetAttachment(buffer, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
            CVBufferSetAttachment(buffer, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);

            const long long frame = h->frameIndex.load(std::memory_order_relaxed);
            CMTime when = CMTimeMake(frame, h->fps);
            BOOL ok = NO;
            {
               std::lock_guard<std::mutex> lock(h->writerMutex);
               if (h->writer.status == AVAssetWriterStatusWriting)
               {
                  // AVFoundation raises rather than returning NO if the input
                  // is not ready. The pump only calls in while it is, but the
                  // writer can change state underneath us, and an uncaught
                  // ObjC exception here would take the whole app down mid-take.
                  @try
                  {
                     ok = [h->adaptor appendPixelBuffer:buffer withPresentationTime:when];
                  }
                  @catch (NSException* e)
                  {
                     ok = NO;
                  }
               }
               if (ok && h->audioInput != nil)
               {
                  if (h->audioFile != nil)
                  {
                     AppendAudioUpToLocked(h, FileAudioTargetFrames(h, frame + 1));
                  }
                  else
                  {
                     FlushPendingAudioLocked(h);
                  }
               }
            }
            if (ok)
               h->frameIndex.fetch_add(1, std::memory_order_relaxed);
            // CVPixelBufferPoolCreatePixelBuffer follows the create rule - this
            // call owns a +1 ref regardless of append's outcome. appendPixelBuffer:
            // takes its own reference for the async encode, so releasing ours
            // here (rather than holding it across repeats, which is what wedged
            // the encoder before) is what lets the pool see the buffer as free
            // again once AVFoundation is done with it.
            CVPixelBufferRelease(buffer);
            return ok == YES;
         }
      }
   }

   RecorderHandle* RecorderStart(const std::string& path, int width, int height,
                                 int fps, std::string& outError,
                                 const std::string& audioPath, bool loopAudio,
                                 double liveAudioSampleRate, int liveAudioChannels,
                                 bool proRes4444, const RecorderOptions* options)
   {
      @autoreleasepool
      {
         // H.264 requires even dimensions
         width &= ~1;
         height &= ~1;
         if (width <= 0 || height <= 0)
         {
            outError = "invalid recording size";
            return nullptr;
         }

         NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
         NSURL* url = [NSURL fileURLWithPath:nsPath];
         [[NSFileManager defaultManager] removeItemAtURL:url error:nil];

         AVFileType fileType = AVFileTypeQuickTimeMovie;
         std::string lowerPath = path;
         for (char& c : lowerPath) c = (char)tolower((unsigned char)c);
         if (lowerPath.length() >= 4 && (lowerPath.rfind(".mp4") == lowerPath.length() - 4 || lowerPath.rfind(".m4v") == lowerPath.length() - 4))
         {
            fileType = AVFileTypeMPEG4;
         }

         NSError* err = nil;
         AVAssetWriter* writer = [[AVAssetWriter alloc] initWithURL:url
                                                           fileType:fileType
                                                              error:&err];
         if (writer == nil)
         {
            outError = err ? std::string([[err localizedDescription] UTF8String]) : "writer failed";
            return nullptr;
         }

         // Credit: software + description, written before startWriting. The
         // common identifiers let AVFoundation pick the right key for MP4 or MOV.
         {
            const auto tags = Provenance::VideoTags();
            if (!tags.empty())
            {
               NSMutableArray<AVMetadataItem*>* items = [NSMutableArray array];
               auto add = ^(AVMetadataIdentifier ident, const std::string& text) {
                  AVMutableMetadataItem* item = [AVMutableMetadataItem metadataItem];
                  item.identifier = ident;
                  item.dataType = (NSString*)kCMMetadataBaseDataType_UTF8;
                  item.value = [NSString stringWithUTF8String:text.c_str()];
                  [items addObject:item];
               };
               add(AVMetadataCommonIdentifierSoftware, Provenance::Software());
               add(AVMetadataCommonIdentifierDescription, Provenance::Comment());
               writer.metadata = items;
            }
         }

         // Same quality ladder as the Windows path (MediaWin.cpp): ~0.30 bits
         // per pixel per frame. AVFoundation's default for a bare H.264
         // videoSettings dictionary is far lower, which mushes exactly the
         // material this app produces - hard-edged pixel art, flat colour
         // fields, dithering, fine generative detail.
         const double bpp = 0.30;
         const NSInteger avgBitRate = (NSInteger)std::min(
            80000000.0, std::max(2000000.0, (double)width * height * (fps > 0 ? fps : 30) * bpp));
         RecorderOptions opts = options ? *options : RecorderOptions();
         if (proRes4444)
         {
            opts.codec = RecorderOptions::ProRes;
            opts.proresProfile = 4;
         }
         const bool keepAlpha = opts.codec == RecorderOptions::ProRes && opts.proresProfile >= 4 &&
                                fileType != AVFileTypeMPEG4;
         NSDictionary* videoSettings = (options != nullptr || proRes4444)
            ? VideoOutputSettings(width, height, fps, opts, fileType == AVFileTypeMPEG4)
            : proRes4444 ? @{
            // 4444 keeps the alpha channel; it has no bitrate knob and takes
            // the same 709 colour tags as the H.264 path.
            AVVideoCodecKey  : AVVideoCodecTypeAppleProRes4444,
            AVVideoWidthKey  : @(width),
            AVVideoHeightKey : @(height),
            AVVideoColorPropertiesKey : @{
               AVVideoColorPrimariesKey : AVVideoColorPrimaries_ITU_R_709_2,
               AVVideoTransferFunctionKey : AVVideoTransferFunction_ITU_R_709_2,
               AVVideoYCbCrMatrixKey : AVVideoYCbCrMatrix_ITU_R_709_2
            }
         } : @{
            AVVideoCodecKey  : AVVideoCodecTypeH264,
            AVVideoWidthKey  : @(width),
            AVVideoHeightKey : @(height),
            AVVideoColorPropertiesKey : @{
               AVVideoColorPrimariesKey : AVVideoColorPrimaries_ITU_R_709_2,
               AVVideoTransferFunctionKey : AVVideoTransferFunction_ITU_R_709_2,
               AVVideoYCbCrMatrixKey : AVVideoYCbCrMatrix_ITU_R_709_2
            },
            AVVideoCompressionPropertiesKey : @{
               AVVideoAverageBitRateKey : @(avgBitRate),
               AVVideoProfileLevelKey   : AVVideoProfileLevelH264HighAutoLevel,
               AVVideoAllowFrameReorderingKey : @YES
            }
         };
         AVAssetWriterInput* input = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo
                                                                       outputSettings:videoSettings];
         input.expectsMediaDataInRealTime = NO;

         NSDictionary* attrs = @{
            (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
            (id)kCVPixelBufferWidthKey           : @(width),
            (id)kCVPixelBufferHeightKey          : @(height),
            (id)kCVPixelBufferCGImageCompatibilityKey : @YES,
            (id)kCVPixelBufferCGBitmapContextCompatibilityKey : @YES
         };
         AVAssetWriterInputPixelBufferAdaptor* adaptor =
            [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:input
                                                                           sourcePixelBufferAttributes:attrs];

         if (![writer canAddInput:input])
         {
            outError = "cannot add writer input";
            return nullptr;
         }
         [writer addInput:input];

         // Audio has to be resolved and added *before* startWriting: an
         // AVAssetWriter refuses addInput: once writing has begun, so building
         // this after the video's startWriting call (as an earlier version of
         // this function did) silently produced a video-only file every time.
         AVAssetWriterInput* audioInput = nil;
         AVAudioFile* audioFile = nil;
         AVAudioFormat* audioFormat = nil;
         double audioSampleRate = 44100.0;

         if (!audioPath.empty())
         {
            NSString* audioNsPath = [NSString stringWithUTF8String:audioPath.c_str()];
            NSURL* audioUrl = [NSURL fileURLWithPath:audioNsPath];
            NSError* audioErr = nil;
            audioFile = [[AVAudioFile alloc] initForReading:audioUrl error:&audioErr];
            if (audioFile == nil)
            {
               // Video-only rather than failing the whole recording: a bad
               // audio source should not cost the user the video they came for.
               fprintf(stderr, "recorder: could not open audio '%s': %s\n", audioPath.c_str(),
                      audioErr ? [[audioErr localizedDescription] UTF8String] : "unknown error");
            }
            else
            {
               NSDictionary* audioSettings = AudioOutputSettings(
                  audioFile.processingFormat.sampleRate,
                  (int)std::min((unsigned int)2, audioFile.processingFormat.channelCount), opts);
               audioInput = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeAudio
                                                               outputSettings:audioSettings];
               audioInput.expectsMediaDataInRealTime = NO;

               if ([writer canAddInput:audioInput])
               {
                  [writer addInput:audioInput];
                  audioSampleRate = audioFile.processingFormat.sampleRate;
                  audioFormat = audioFile.processingFormat;
               }
               else
               {
                  fprintf(stderr, "recorder: could not add audio track, continuing video-only\n");
                  audioInput = nil;
                  audioFile = nil;
               }
            }
         }
         else if (liveAudioSampleRate > 0.0)
         {
            const int ch = std::max(1, std::min(2, liveAudioChannels));
            NSDictionary* audioSettings = AudioOutputSettings(liveAudioSampleRate, ch, opts);
            audioInput = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeAudio
                                                            outputSettings:audioSettings];
            audioInput.expectsMediaDataInRealTime = NO;

            if ([writer canAddInput:audioInput])
            {
               [writer addInput:audioInput];
               audioSampleRate = liveAudioSampleRate;
               audioFormat = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:liveAudioSampleRate
                                                                            channels:(AVAudioChannelCount)ch];
            }
            else
            {
               fprintf(stderr, "recorder: could not add live audio track, continuing video-only\n");
               audioInput = nil;
            }
         }

         if (![writer startWriting])
         {
            outError = "startWriting failed";
            return nullptr;
         }
         [writer startSessionAtSourceTime:kCMTimeZero];

         RecorderHandle* h = new RecorderHandle();
         h->writer = writer;
         h->input = input;
         h->adaptor = adaptor;
         h->width = width;
         h->height = height;
         h->fps = fps > 0 ? fps : 30;
         h->keepAlpha = keepAlpha;
         h->audioGain = std::max(0.0f, std::min(4.0f, opts.audioVolume));
         h->audioLoop = loopAudio;
         h->audioInput = audioInput;
         h->audioFile = audioFile;
         h->audioFormat = audioFormat;
         h->audioSampleRate = audioSampleRate;

         h->encodeQueue = dispatch_queue_create("com.infinite.recorder.encode", DISPATCH_QUEUE_SERIAL);
         h->workerDone = dispatch_semaphore_create(0);
         [h->input requestMediaDataWhenReadyOnQueue:h->encodeQueue usingBlock:^{ RecorderPump(h); }];

         return h;
      }
   }

   bool RecorderAppendAudio(RecorderHandle* h, const float* interleavedSamples, int numFrames)
   {
      if (h == nullptr || h->audioInput == nil || interleavedSamples == nullptr || numFrames <= 0)
         return false;

      std::lock_guard<std::mutex> lock(h->writerMutex);
      if (h->writer.status != AVAssetWriterStatusWriting || h->audioFinished)
         return false;

      h->audioBacklog.insert(h->audioBacklog.end(), interleavedSamples,
                             interleavedSamples + (size_t)numFrames * 2);

      // A backlog this deep means the encoder has been stalled for half a
      // minute; the take is already lost at that point, but dropping the
      // oldest audio is still better than growing without bound.
      const size_t cap = RecorderHandle::kMaxAudioBacklogFrames * 2;
      if (h->audioBacklog.size() > cap)
      {
         const size_t excess = h->audioBacklog.size() - cap;
         h->audioBacklog.erase(h->audioBacklog.begin(),
                               h->audioBacklog.begin() + (ptrdiff_t)excess);
         fprintf(stderr, "recorder: audio encoder backlog overflowed, dropped %zu frames\n", excess / 2);
      }

      FlushPendingAudioLocked(h);
      return true;
   }

   std::vector<unsigned char> RecorderAcquireFrameBuffer(RecorderHandle* handle)
   {
      if (handle == nullptr)
         return {};
      const size_t bytes = (size_t)handle->width * handle->height * 4;
      std::lock_guard<std::mutex> lock(handle->poolMutex);
      if (!handle->bufferPool.empty())
      {
         std::vector<unsigned char> buf = std::move(handle->bufferPool.back());
         handle->bufferPool.pop_back();
         handle->poolBytes -= buf.size();
         buf.resize(bytes);
         return buf;
      }
      return std::vector<unsigned char>(bytes);
   }

   bool RecorderAppend(RecorderHandle* handle, std::vector<unsigned char>&& pixels, int repeatCount)
   {
      if (handle == nullptr)
         return false;
      if (repeatCount < 1)
         repeatCount = 1;

      std::lock_guard<std::mutex> lock(handle->queueMutex);
      // Byte-budgeted rather than frame-count-capped so the encoder's
      // elasticity scales with resolution instead of being 33MB at 1080p and
      // 2MB at 320x240 for the same constant. The frameQueue.empty() escape
      // hatch guarantees a single frame larger than the whole budget is
      // still admitted rather than permanently rejected.
      if (handle->queuedBytes + pixels.size() > handle->queueByteBudget &&
          !handle->frameQueue.empty())
      {
         handle->droppedCount.fetch_add(1, std::memory_order_relaxed);
         std::lock_guard<std::mutex> poolLock(handle->poolMutex);
         if (handle->poolBytes + pixels.size() <= handle->queueByteBudget)
         {
            handle->poolBytes += pixels.size();
            handle->bufferPool.push_back(std::move(pixels));
         }
         return false;
      }

      handle->pendingCount.fetch_add(repeatCount, std::memory_order_relaxed);
      handle->queuedBytes += pixels.size();
      handle->frameQueue.push_back({ std::move(pixels), repeatCount });
      handle->queueCv.notify_one();
      return true;
   }

   bool RecorderAppend(RecorderHandle* handle, const std::vector<unsigned char>& pixels)
   {
      std::vector<unsigned char> copy = pixels;
      return RecorderAppend(handle, std::move(copy), 1);
   }

   void RecorderSetInputIsBgra(RecorderHandle* handle, bool isBgra)
   {
      if (handle != nullptr)
         handle->inputIsBgra = isBgra;
   }

   int RecorderPendingFrameCount(RecorderHandle* handle)
   {
      return handle ? handle->pendingCount.load(std::memory_order_relaxed) : 0;
   }

   void RecorderSetTestQueueByteBudget(RecorderHandle* handle, size_t bytes)
   {
      if (handle == nullptr)
         return;
      std::lock_guard<std::mutex> lock(handle->queueMutex);
      handle->queueByteBudget = bytes;
   }

   int RecorderDroppedFrameCount(RecorderHandle* handle)
   {
      return handle ? handle->droppedCount.load(std::memory_order_relaxed) : 0;
   }

   bool RecorderStop(RecorderHandle* handle, std::string& outError,
                     int* outFrameCount, int* outDroppedCount)
   {
      if (handle == nullptr)
         return false;

      // Let the worker drain whatever is still queued and call markAsFinished
      // itself once it does - see RecorderWorkerLoop. A stop is allowed to
      // take a few milliseconds; the alternative is a truncated movie.
      // Live audio still parked in the backlog has to reach the writer before
      // the worker calls markAsFinished on the audio input, or the movie ends
      // up short of audio at the tail. Bounded: a stop may take a moment, but
      // it must not hang on an encoder that never becomes ready again.
      for (int i = 0; i < 200; i++)
      {
         {
            std::lock_guard<std::mutex> lock(handle->writerMutex);
            if (handle->audioBacklog.empty())
               break;
            FlushPendingAudioLocked(handle);
            if (handle->audioBacklog.empty())
               break;
         }
         [NSThread sleepForTimeInterval:0.005];
      }

      if (handle->audioFile != nil)
      {
         std::lock_guard<std::mutex> lock(handle->writerMutex);
         const long long frame = handle->frameIndex.load(std::memory_order_relaxed);
         const int64_t targetFrames = (int64_t)((double)frame /
                                                 (double)std::max(1, handle->fps) * handle->audioSampleRate);
         AppendAudioUpToLocked(handle, targetFrames);
      }

      {
         std::lock_guard<std::mutex> lock(handle->queueMutex);
         handle->stopRequested = true;
      }
      handle->queueCv.notify_one();
      RecorderKickEncoder(handle);

      // Bounded, unlike the old dispatch_async worker's wait. The pump only
      // runs when AVFoundation says the input is ready, so if the writer has
      // wedged, nothing will ever re-invoke it to notice stopRequested and
      // signal. Waiting forever there would hang the app on stop; finishing
      // the inputs here instead costs at worst the tail of a broken take.
      if (dispatch_semaphore_wait(handle->workerDone,
                                  dispatch_time(DISPATCH_TIME_NOW, (int64_t)60 * NSEC_PER_SEC)) != 0)
      {
         std::lock_guard<std::mutex> lock(handle->writerMutex);
         if (handle->writer.status == AVAssetWriterStatusWriting)
         {
            [handle->input markAsFinished];
            if (handle->audioInput != nil && !handle->audioFinished)
            {
               [handle->audioInput markAsFinished];
               handle->audioFinished = true;
            }
         }
         // markAsFinished stops AVFoundation re-invoking the pump, but a block
         // already in flight has to finish before the handle can be deleted.
         // It cannot be parked in queueCv.wait: stopRequested is set above, so
         // the predicate is satisfied and this barrier cannot deadlock.
         dispatch_sync(handle->encodeQueue, ^{});
      }

      // Read after the drain above, not before - the worker's last few
      // writes land between the caller's pre-stop snapshot and here.
      if (outFrameCount != nullptr)
         *outFrameCount = (int)handle->frameIndex.load(std::memory_order_relaxed);
      if (outDroppedCount != nullptr)
         *outDroppedCount = (int)handle->droppedCount.load(std::memory_order_relaxed);

      @autoreleasepool
      {
         // finishWriting is async and writes the moov index last. This used to
         // spin NSRunLoop runUntilDate, which returns at once on a thread whose
         // run loop has no sources - every caller but the self-tests is on the
         // background finalize thread - so the wait was ~0 ms and a process
         // that exited next (headless --render, quit after export) left a file
         // with no index. The completion handler runs on an AVFoundation
         // queue, never this thread, so a semaphore cannot deadlock.
         // File audio runs a second ahead of the picture (FileAudioTargetFrames);
         // end the session at the last frame so the take is as long as its video.
         if (handle->audioFile != nil && handle->writer.status == AVAssetWriterStatusWriting)
            [handle->writer endSessionAtSourceTime:CMTimeMake(handle->frameIndex.load(std::memory_order_relaxed),
                                                              std::max(1, handle->fps))];
         dispatch_semaphore_t finished = dispatch_semaphore_create(0);
         [handle->writer finishWritingWithCompletionHandler:^{ dispatch_semaphore_signal(finished); }];
         const bool timedOut = dispatch_semaphore_wait(finished,
                                                       dispatch_time(DISPATCH_TIME_NOW, (int64_t)60 * NSEC_PER_SEC)) != 0;

         if (timedOut || handle->writer.status != AVAssetWriterStatusCompleted)
         {
            NSError* err = handle->writer.error;
            outError = err ? std::string([[err localizedDescription] UTF8String])
                           : (timedOut ? "timed out finishing the file" : "write failed");
            if (timedOut)
               [handle->writer cancelWriting];
            delete handle;
            return false;
         }
      }
      delete handle;
      outError.clear();
      return true;
   }

   bool RecorderQueueHasRoom(RecorderHandle* handle, size_t bytes)
   {
      if (handle == nullptr)
         return false;
      std::lock_guard<std::mutex> lock(handle->queueMutex);
      // Mirrors RecorderAppend's own admission test, including its
      // empty-queue escape hatch - a single frame larger than the whole
      // budget is admitted rather than deadlocking a caller that waits.
      return handle->frameQueue.empty() ||
             handle->queuedBytes + bytes <= handle->queueByteBudget;
   }

   void RecorderFlushPendingAudio(RecorderHandle* handle)
   {
      if (handle == nullptr || handle->audioInput == nil)
         return;
      std::lock_guard<std::mutex> lock(handle->writerMutex);
      FlushPendingAudioLocked(handle);
      if (handle->audioFile != nil)
         AppendAudioUpToLocked(handle, FileAudioTargetFrames(handle, handle->frameIndex.load(std::memory_order_relaxed) + 1));
   }

   void RecorderFinishAudioInput(RecorderHandle* handle)
   {
      if (handle == nullptr || handle->audioInput == nil)
         return;
      std::lock_guard<std::mutex> lock(handle->writerMutex);
      if (handle->audioFinished || handle->writer.status != AVAssetWriterStatusWriting)
         return;
      FlushPendingAudioLocked(handle);
      if (!handle->audioBacklog.empty())
         return; // still owed a flush; try again on the next call
      if (handle->audioFile != nil)
      {
         const long long frame = handle->frameIndex.load(std::memory_order_relaxed);
         const int64_t targetFrames = (int64_t)((double)frame /
                                                 (double)std::max(1, handle->fps) * handle->audioSampleRate);
         AppendAudioUpToLocked(handle, targetFrames);
      }
      [handle->audioInput markAsFinished];
      handle->audioFinished = true;
   }

   void RecorderKickEncoder(RecorderHandle* handle)
   {
      if (handle == nullptr || handle->encodeQueue == nil)
         return;
      RecorderHandle* h = handle;
      dispatch_async(h->encodeQueue, ^{ RecorderPump(h, /*blockOnEmpty=*/false); });
   }

   std::string RecorderDebugState(RecorderHandle* handle)
   {
      if (handle == nullptr)
         return "no recorder";
      size_t queued = 0, queuedBytes = 0, backlog = 0;
      {
         std::lock_guard<std::mutex> lock(handle->queueMutex);
         queued = handle->frameQueue.size();
         queuedBytes = handle->queuedBytes;
      }
      bool videoReady = false, audioReady = false;
      long long audioWritten = 0;
      int status = 0;
      {
         std::lock_guard<std::mutex> lock(handle->writerMutex);
         status = (int)handle->writer.status;
         videoReady = handle->input.isReadyForMoreMediaData ? true : false;
         audioReady = handle->audioInput != nil && handle->audioInput.isReadyForMoreMediaData;
         backlog = handle->audioBacklog.size() / 2;
         audioWritten = handle->audioFramesWritten;
      }
      char buf[256];
      snprintf(buf, sizeof(buf),
               "writer=%d videoReady=%d audioReady=%d queued=%zu (%zuKB) frameIdx=%lld "
               "audioBacklog=%zu audioWritten=%lld",
               status, (int)videoReady, (int)audioReady, queued, queuedBytes / 1024,
               (long long)handle->frameIndex.load(std::memory_order_relaxed), backlog, audioWritten);
      return std::string(buf);
   }

   void RecorderCancel(RecorderHandle* handle)
   {
      if (handle == nullptr)
         return;

      // Drop everything still queued before touching the writer. A cancelled
      // take has no use for frames that were never encoded, and draining
      // them is exactly what made Cancel cost as much as the render itself.
      {
         std::lock_guard<std::mutex> lock(handle->queueMutex);
         int discarded = 0;
         for (const auto& f : handle->frameQueue)
            discarded += f.repeatCount;
         handle->frameQueue.clear();
         handle->queuedBytes = 0;
         handle->pendingCount.fetch_sub(discarded, std::memory_order_relaxed);
         handle->stopRequested = true;
      }
      handle->queueCv.notify_one();

      {
         std::lock_guard<std::mutex> lock(handle->writerMutex);
         handle->audioBacklog.clear();
      }

      // The pump is either parked on queueCv - woken by the notify above,
      // finds the queue empty, and exits through FinishWorker - or not
      // running at all because the input went not-ready, in which case this
      // barrier returns immediately. Either way it costs at most the one
      // frame already in flight, and it guarantees no block is inside the
      // writer when cancelWriting lands.
      dispatch_sync(handle->encodeQueue, ^{});

      @autoreleasepool
      {
         std::lock_guard<std::mutex> lock(handle->writerMutex);
         if (handle->writer.status == AVAssetWriterStatusWriting)
            [handle->writer cancelWriting]; // synchronous, and deletes the output file
      }

      delete handle;
   }

   int RecorderFrameCount(RecorderHandle* handle)
   {
      return handle ? (int)handle->frameIndex.load(std::memory_order_relaxed) : 0;
   }

   MovieInfo InspectMovie(const std::string& path)
   {
      MovieInfo info;
      @autoreleasepool
      {
         NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
         AVURLAsset* asset = [AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:nsPath] options:nil];
         NSArray<AVAssetTrack*>* videoTracks = [asset tracksWithMediaType:AVMediaTypeVideo];
         NSArray<AVAssetTrack*>* audioTracks = [asset tracksWithMediaType:AVMediaTypeAudio];
         info.hasVideo = videoTracks.count > 0;
         info.hasAudio = audioTracks.count > 0;
         info.duration = CMTimeGetSeconds(asset.duration);
         if (info.hasVideo)
            info.videoDuration = CMTimeGetSeconds(videoTracks.firstObject.timeRange.duration);
         if (info.hasAudio)
            info.audioDuration = CMTimeGetSeconds(audioTracks.firstObject.timeRange.duration);

         if (info.hasVideo)
         {
            // Walks the actual encoded sample stream rather than deriving a
            // count from duration*fps - that would report the requested rate
            // even for a take that silently dropped frames and padded to length.
            NSError* err = nil;
            AVAssetReader* reader = [[AVAssetReader alloc] initWithAsset:asset error:&err];
            if (reader != nil)
            {
               // Passthrough (outputSettings:nil) hands back compressed NALU
               // buffers, which for H.264 do not map 1:1 onto displayed
               // frames - forcing decompression here is what actually makes
               // one CMSampleBuffer mean one frame.
               NSDictionary* decodeSettings = @{ (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA) };
               AVAssetReaderTrackOutput* output =
                  [[AVAssetReaderTrackOutput alloc] initWithTrack:videoTracks.firstObject
                                                    outputSettings:decodeSettings];
               if ([reader canAddOutput:output])
               {
                  [reader addOutput:output];
                  if ([reader startReading])
                  {
                     int count = 0;
                     CMSampleBufferRef sb = NULL;
                     while ((sb = [output copyNextSampleBuffer]) != NULL)
                     {
                        count++;
                        CFRelease(sb);
                     }
                     info.frameCount = count;
                  }
               }
            }
         }
      }
      return info;
   }
}

// ==================================================== background removal

namespace Platform
{
   std::string MattingBackend() { return "Apple Vision (on-device)"; }
   const std::vector<std::string>& MattingModeNames()
   {
      static const std::vector<std::string> kNames = { "Subject (macOS 14+)", "Person (macOS 12+)" };
      return kNames;
   }

   bool SubjectMask(const std::vector<unsigned char>& rgbaPixels, int width, int height,
                    MattingMode mode, std::vector<unsigned char>& outMask,
                    std::string& outError)
   {
      if (width <= 0 || height <= 0 || rgbaPixels.size() < (size_t)width * height * 4)
      {
         outError = "bad image";
         return false;
      }

      @autoreleasepool
      {
         // Incoming pixels are bottom-up straight RGBA (GL order); Vision wants top-down opaque/premultiplied sRGB.
         // Composite transparent pixels over neutral mid-grey so Vision never sees garbage RGB hidden under alpha 0.
         const size_t stride = (size_t)width * 4;
         std::vector<unsigned char> topDown(rgbaPixels.size());
         for (int y = 0; y < height; y++)
         {
            const unsigned char* sRow = &rgbaPixels[(size_t)(height - 1 - y) * stride];
            unsigned char* dRow = &topDown[(size_t)y * stride];
            for (int x = 0; x < width; x++)
            {
               const unsigned int a = sRow[x * 4 + 3];
               if (a == 255)
               {
                  dRow[x * 4 + 0] = sRow[x * 4 + 0];
                  dRow[x * 4 + 1] = sRow[x * 4 + 1];
                  dRow[x * 4 + 2] = sRow[x * 4 + 2];
                  dRow[x * 4 + 3] = 255;
               }
               else
               {
                  const unsigned int bg = 128 * (255 - a);
                  dRow[x * 4 + 0] = (unsigned char)((sRow[x * 4 + 0] * a + bg) / 255);
                  dRow[x * 4 + 1] = (unsigned char)((sRow[x * 4 + 1] * a + bg) / 255);
                  dRow[x * 4 + 2] = (unsigned char)((sRow[x * 4 + 2] * a + bg) / 255);
                  dRow[x * 4 + 3] = 255;
               }
            }
         }

         CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
         CGContextRef ctx = CGBitmapContextCreate(topDown.data(), width, height, 8, stride, cs,
                                                  kCGImageAlphaNoneSkipLast);
         CGColorSpaceRelease(cs);
         if (ctx == NULL)
         {
            outError = "could not wrap image";
            return false;
         }
         CGImageRef cgImage = CGBitmapContextCreateImage(ctx);
         CGContextRelease(ctx);
         if (cgImage == NULL)
         {
            outError = "could not build CGImage";
            return false;
         }

         VNImageRequestHandler* handler =
            [[VNImageRequestHandler alloc] initWithCGImage:cgImage options:@{}];

         CVPixelBufferRef maskBuffer = NULL;
         NSError* err = nil;

         if (mode == MattingMode::Subject)
         {
            if (@available(macOS 14.0, *))
            {
               VNGenerateForegroundInstanceMaskRequest* request =
                  [[VNGenerateForegroundInstanceMaskRequest alloc] init];
               if (![handler performRequests:@[ request ] error:&err])
               {
                  outError = err ? std::string([[err localizedDescription] UTF8String]) : "vision failed";
                  CGImageRelease(cgImage);
                  return false;
               }
               VNInstanceMaskObservation* obs = [[request results] firstObject];
               if (obs == nil)
               {
                  outError = "no subject found in this image";
                  CGImageRelease(cgImage);
                  return false;
               }
               maskBuffer = [obs generateScaledMaskForImageForInstances:obs.allInstances
                                                     fromRequestHandler:handler
                                                                  error:&err];
            }
            else
            {
               outError = "subject masking needs macOS 14 - try Person mode";
               CGImageRelease(cgImage);
               return false;
            }
         }
         else
         {
            if (@available(macOS 12.0, *))
            {
               VNGeneratePersonSegmentationRequest* request =
                  [[VNGeneratePersonSegmentationRequest alloc] init];
               request.qualityLevel = VNGeneratePersonSegmentationRequestQualityLevelAccurate;
               request.outputPixelFormat = kCVPixelFormatType_OneComponent8;
               if (![handler performRequests:@[ request ] error:&err])
               {
                  outError = err ? std::string([[err localizedDescription] UTF8String]) : "vision failed";
                  CGImageRelease(cgImage);
                  return false;
               }
               VNPixelBufferObservation* obs = [[request results] firstObject];
               if (obs == nil)
               {
                  outError = "no person found in this image";
                  CGImageRelease(cgImage);
                  return false;
               }
               maskBuffer = obs.pixelBuffer;
               CVPixelBufferRetain(maskBuffer);
            }
            else
            {
               outError = "person segmentation needs macOS 12";
               CGImageRelease(cgImage);
               return false;
            }
         }

         CGImageRelease(cgImage);

         if (maskBuffer == NULL)
         {
            if (outError.empty())
               outError = err ? std::string([[err localizedDescription] UTF8String]) : "no mask produced";
            return false;
         }

         CVPixelBufferLockBaseAddress(maskBuffer, kCVPixelBufferLock_ReadOnly);
         const int mw = (int)CVPixelBufferGetWidth(maskBuffer);
         const int mh = (int)CVPixelBufferGetHeight(maskBuffer);
         const size_t mStride = CVPixelBufferGetBytesPerRow(maskBuffer);
         const OSType pixFmt = CVPixelBufferGetPixelFormatType(maskBuffer);
         const unsigned char* mBase = (const unsigned char*)CVPixelBufferGetBaseAddress(maskBuffer);

         auto sampleAt = [&](int sx, int sy) -> float
         {
            sx = std::clamp(sx, 0, mw - 1);
            sy = std::clamp(sy, 0, mh - 1);
            const unsigned char* row = mBase + (size_t)sy * mStride;
            if (pixFmt == kCVPixelFormatType_OneComponent32Float)
            {
               const float* frow = reinterpret_cast<const float*>(row);
               return std::clamp(frow[sx], 0.0f, 1.0f);
            }
            if (pixFmt == kCVPixelFormatType_OneComponent16Half)
            {
               const uint16_t h = reinterpret_cast<const uint16_t*>(row)[sx];
               const uint32_t sign = (h & 0x8000u) << 16;
               const uint32_t exp = (h >> 10) & 0x1Fu;
               const uint32_t mant = h & 0x3FFu;
               float fv = 0.0f;
               if (exp > 0 && exp < 31)
               {
                  const uint32_t bits = sign | ((exp + 112u) << 23) | (mant << 13);
                  std::memcpy(&fv, &bits, sizeof(float));
               }
               return std::clamp(fv, 0.0f, 1.0f);
            }
            return (float)row[sx] / 255.0f;
         };

         // Rescale bilinearly to the requested size and flip back to GL order.
         outMask.assign((size_t)width * height, 0);
         for (int y = 0; y < height; y++)
         {
            const float fy = ((float)y + 0.5f) * (float)mh / (float)height - 0.5f;
            const int y0 = std::clamp((int)std::floor(fy), 0, mh - 1);
            const int y1 = std::min(mh - 1, y0 + 1);
            const float ty = std::clamp(fy - (float)y0, 0.0f, 1.0f);
            unsigned char* dstRow = &outMask[(size_t)(height - 1 - y) * width];
            for (int x = 0; x < width; x++)
            {
               const float fx = ((float)x + 0.5f) * (float)mw / (float)width - 0.5f;
               const int x0 = std::clamp((int)std::floor(fx), 0, mw - 1);
               const int x1 = std::min(mw - 1, x0 + 1);
               const float tx = std::clamp(fx - (float)x0, 0.0f, 1.0f);
               const float v00 = sampleAt(x0, y0), v10 = sampleAt(x1, y0);
               const float v01 = sampleAt(x0, y1), v11 = sampleAt(x1, y1);
               const float v = (v00 * (1.0f - tx) + v10 * tx) * (1.0f - ty) + (v01 * (1.0f - tx) + v11 * tx) * ty;
               dstRow[x] = (unsigned char)std::clamp((int)std::lround(v * 255.0f), 0, 255);
            }
         }

         CVPixelBufferUnlockBaseAddress(maskBuffer, kCVPixelBufferLock_ReadOnly);
         CVPixelBufferRelease(maskBuffer);
         outError.clear();
         return true;
      }
   }
}

// =============================================================== audio input

namespace Platform
{
   namespace
   {
      const int kFftLog2 = 10;              // 1024-point FFT
      const int kFftSize = 1 << kFftLog2;
      const int kSpectrumSize = kFftSize / 2;

      FFTSetup gFftSetup = nullptr;
      std::vector<float> gWindow;

      void EnsureFftSetup()
      {
         if (gFftSetup != nullptr)
            return;
         gFftSetup = vDSP_create_fftsetup(kFftLog2, FFT_RADIX2);
         gWindow.resize(kFftSize);
         vDSP_hann_window(gWindow.data(), kFftSize, vDSP_HANN_NORM);
      }

      // One analyser per audio source. The live input owns one; every file
      // player owns its own, so several sources can be analysed at once.
      struct Analyser
      {
         std::mutex mutex;
         AudioLevels levels;
         float attack = 0.5f;
         float release = 0.12f;
         float gain = 1.0f;
         float prevFlux = 0.0f;
         std::vector<float> prevMagnitude;
         std::vector<float> ring;

         float Smooth(float previous, float target) const
         {
            const float rate = (target > previous) ? attack : release;
            return previous + (target - previous) * rate;
         }
      };

      void ProcessInto(Analyser& a, const float* samples, int frameCount, double sampleRate)
      {
         if (frameCount <= 0 || samples == nullptr)
            return;
         EnsureFftSetup();

         float gain;
         {
            std::lock_guard<std::mutex> lock(a.mutex);
            gain = a.gain;
         }

         // Keep a rolling window so the FFT always sees a full frame even when
         // CoreAudio hands us short buffers.
         a.ring.insert(a.ring.end(), samples, samples + frameCount);
         if ((int)a.ring.size() < kFftSize)
            return;
         if ((int)a.ring.size() > kFftSize * 4)
            a.ring.erase(a.ring.begin(), a.ring.end() - kFftSize);

         const float* frame = a.ring.data() + (a.ring.size() - kFftSize);

         float rms = 0.0f, peak = 0.0f;
         for (int i = 0; i < kFftSize; i++)
         {
            const float v = frame[i] * gain;
            rms += v * v;
            peak = std::max(peak, std::fabs(v));
         }
         rms = std::sqrt(rms / (float)kFftSize);

         std::vector<float> windowed(kFftSize);
         vDSP_vmul(frame, 1, gWindow.data(), 1, windowed.data(), 1, kFftSize);

         std::vector<float> real(kSpectrumSize, 0.0f);
         std::vector<float> imag(kSpectrumSize, 0.0f);
         DSPSplitComplex split = { real.data(), imag.data() };
         vDSP_ctoz((const DSPComplex*)windowed.data(), 2, &split, 1, kSpectrumSize);
         vDSP_fft_zrip(gFftSetup, &split, 1, kFftLog2, FFT_FORWARD);

         std::vector<float> magnitude(kSpectrumSize, 0.0f);
         vDSP_zvabs(&split, 1, magnitude.data(), 1, kSpectrumSize);
         const float norm = 2.0f / (float)kFftSize;
         for (int i = 0; i < kSpectrumSize; i++)
            magnitude[i] *= norm * gain;

         if (a.prevMagnitude.size() != magnitude.size())
            a.prevMagnitude.assign(magnitude.size(), 0.0f);

         // Spectral flux: sum of positive frame-to-frame change, the standard
         // cheap onset detector.
         float flux = 0.0f;
         for (int i = 0; i < kSpectrumSize; i++)
            flux += std::max(0.0f, magnitude[i] - a.prevMagnitude[i]);
         const bool onset = flux > a.prevFlux * 1.6f && flux > 0.02f;
         a.prevFlux = a.prevFlux * 0.7f + flux * 0.3f;
         a.prevMagnitude = magnitude;

         const double nyquist = sampleRate * 0.5;
         auto rangeEnergy = [&](double fromHz, double toHz) {
            const int lo = std::max(1, (int)(fromHz / nyquist * kSpectrumSize));
            const int hi = std::min(kSpectrumSize - 1, (int)(toHz / nyquist * kSpectrumSize));
            float sum = 0.0f; int count = 0;
            for (int i = lo; i <= hi; i++) { sum += magnitude[i]; count++; }
            return count > 0 ? sum / count : 0.0f;
         };

         // Log-spaced bands: linear bins would put almost everything in band 0.
         float bands[kAudioBands] = { 0 };
         for (int b = 0; b < kAudioBands; b++)
         {
            const double loHz = 20.0 * std::pow(nyquist / 20.0, (double)b / kAudioBands);
            const double hiHz = 20.0 * std::pow(nyquist / 20.0, (double)(b + 1) / kAudioBands);
            bands[b] = rangeEnergy(loHz, hiHz);
         }

         // Magnitudes are tiny; a compressive curve maps them into a usable 0..1.
         auto shape = [](float v) { return std::min(1.0f, std::sqrt(v * 12.0f)); };

         std::lock_guard<std::mutex> lock(a.mutex);
         a.levels.rms = a.Smooth(a.levels.rms, std::min(1.0f, rms * 3.0f));
         a.levels.peak = a.Smooth(a.levels.peak, std::min(1.0f, peak));
         a.levels.low = a.Smooth(a.levels.low, shape(rangeEnergy(20.0, 250.0)));
         a.levels.mid = a.Smooth(a.levels.mid, shape(rangeEnergy(250.0, 2000.0)));
         a.levels.high = a.Smooth(a.levels.high, shape(rangeEnergy(2000.0, 16000.0)));
         for (int b = 0; b < kAudioBands; b++)
            a.levels.bands[b] = a.Smooth(a.levels.bands[b], shape(bands[b]));
         if (onset)
            a.levels.onset = true;
      }

      bool ReadFrom(Analyser& a, AudioLevels& out)
      {
         std::lock_guard<std::mutex> lock(a.mutex);
         out = a.levels;
         a.levels.onset = false; // consume the flag so each onset fires once
         return true;
      }

      AVAudioEngine* gEngine = nil;
      bool gRunning = false;
      std::string gDeviceName;
      Analyser gLiveAnalyser;
   }

   bool AudioStart(std::string& outError)
   {
      if (gRunning)
         return true;

      @autoreleasepool
      {
         EnsureFftSetup();
         gEngine = [[AVAudioEngine alloc] init];
         AVAudioInputNode* input = [gEngine inputNode];
         AVAudioFormat* format = [input inputFormatForBus:0];
         if (format == nil || format.sampleRate <= 0 || format.channelCount == 0)
         {
            outError = "no audio input available (check System Settings > Privacy > Microphone)";
            gEngine = nil;
            return false;
         }

         gDeviceName = "default input";
         const double sampleRate = format.sampleRate;

         [input installTapOnBus:0 bufferSize:1024 format:format
                          block:^(AVAudioPCMBuffer* buffer, AVAudioTime*) {
            const float* const* channels = buffer.floatChannelData;
            if (channels != nullptr)
               ProcessInto(gLiveAnalyser, channels[0], (int)buffer.frameLength, sampleRate);
         }];

         NSError* err = nil;
         [gEngine prepare];
         if (![gEngine startAndReturnError:&err])
         {
            outError = err ? std::string([[err localizedDescription] UTF8String]) : "engine failed to start";
            [input removeTapOnBus:0];
            gEngine = nil;
            return false;
         }

         gRunning = true;
         outError.clear();
         return true;
      }
   }

   void AudioStop()
   {
      if (!gRunning)
         return;
      @autoreleasepool
      {
         [[gEngine inputNode] removeTapOnBus:0];
         [gEngine stop];
         gEngine = nil;
      }
      gRunning = false;
      std::lock_guard<std::mutex> lock(gLiveAnalyser.mutex);
      gLiveAnalyser.levels = AudioLevels();
   }

   bool AudioIsRunning() { return gRunning; }
   std::string AudioDeviceName() { return gDeviceName; }

   void AudioSetSmoothing(float attack, float release)
   {
      std::lock_guard<std::mutex> lock(gLiveAnalyser.mutex);
      gLiveAnalyser.attack = std::min(1.0f, std::max(0.01f, attack));
      gLiveAnalyser.release = std::min(1.0f, std::max(0.005f, release));
   }

   void AudioSetGain(float gain)
   {
      std::lock_guard<std::mutex> lock(gLiveAnalyser.mutex);
      gLiveAnalyser.gain = std::max(0.0f, gain);
   }

   bool AudioRead(AudioLevels& out)
   {
      if (!gRunning)
      {
         out = AudioLevels();
         return false;
      }
      return ReadFrom(gLiveAnalyser, out);
   }

   // ------------------------------------------------- synthesis spike (P0)

   struct AudioSpikeHandle
   {
      AVAudioEngine* engine = nil;
      AVAudioSourceNode* source = nil;
      double phase = 0.0;
      double sampleRate = 44100.0;

      std::atomic<double> sampleRateOut { 0.0 };
      std::atomic<int> blockSize { 0 };
      std::atomic<double> maxJitterMs { 0.0 };
      std::atomic<uint64_t> callbackCount { 0 };
      std::atomic<double> lastEntryMs { -1.0 };
   };

   namespace
   {
      AudioSpikeHandle* gSpikeHandle = nullptr;

      double NowMs()
      {
         using namespace std::chrono;
         return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
      }
   }

   bool AudioSpikeStart(std::string& outError)
   {
      if (gSpikeHandle != nullptr)
         return true;

      @autoreleasepool
      {
         AudioSpikeHandle* h = new AudioSpikeHandle();
         h->engine = [[AVAudioEngine alloc] init];
         AVAudioMixerNode* mixer = [h->engine mainMixerNode];
         AVAudioFormat* format = [mixer outputFormatForBus:0];
         if (format == nil || format.sampleRate <= 0)
            format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:44100.0 channels:2];

         h->sampleRate = format.sampleRate;
         const double sampleRate = h->sampleRate;
         AudioSpikeHandle* raw = h;

         h->source = [[AVAudioSourceNode alloc]
             initWithFormat:format
             renderBlock:^OSStatus(BOOL* isSilence, const AudioTimeStamp* timestamp,
                                    AVAudioFrameCount frameCount, AudioBufferList* outputData) {
            const double nowMs = NowMs();
            const double lastMs = raw->lastEntryMs.load(std::memory_order_relaxed);
            if (lastMs >= 0.0)
            {
               const double expectedGapMs = 1000.0 * (double)frameCount / sampleRate;
               const double actualGapMs = nowMs - lastMs;
               const double jitterMs = std::fabs(actualGapMs - expectedGapMs);
               double prevMax = raw->maxJitterMs.load(std::memory_order_relaxed);
               if (jitterMs > prevMax)
                  raw->maxJitterMs.store(jitterMs, std::memory_order_relaxed);
            }
            raw->lastEntryMs.store(nowMs, std::memory_order_relaxed);
            raw->blockSize.store((int)frameCount, std::memory_order_relaxed);
            raw->callbackCount.fetch_add(1, std::memory_order_relaxed);

            *isSilence = NO;
            const double phaseStep = 2.0 * M_PI * 440.0 / sampleRate;
            double phase = raw->phase;
            for (UInt32 ch = 0; ch < outputData->mNumberBuffers; ++ch)
            {
               float* buf = (float*)outputData->mBuffers[ch].mData;
               double p = phase;
               for (AVAudioFrameCount i = 0; i < frameCount; ++i)
               {
                  buf[i] = (float)(0.2 * sin(p));
                  p += phaseStep;
               }
            }
            phase += phaseStep * frameCount;
            phase = fmod(phase, 2.0 * M_PI);
            raw->phase = phase;

            return noErr;
         }];

         [h->engine attachNode:h->source];
         [h->engine connect:h->source to:mixer format:format];

         NSError* err = nil;
         [h->engine prepare];
         if (![h->engine startAndReturnError:&err])
         {
            outError = err ? std::string([[err localizedDescription] UTF8String]) : "audio spike engine failed to start";
            [h->engine detachNode:h->source];
            delete h;
            return false;
         }

         h->sampleRateOut.store(sampleRate, std::memory_order_relaxed);
         gSpikeHandle = h;
         outError.clear();
         return true;
      }
   }

   void AudioSpikeStop()
   {
      if (gSpikeHandle == nullptr)
         return;
      AudioSpikeHandle* h = gSpikeHandle;
      gSpikeHandle = nullptr;
      @autoreleasepool
      {
         // Same teardown hazard as AudioFileClose above: AVAudioEngine throws
         // an NSException on bad teardown state instead of returning an
         // error, and an uncaught one aborts the process.
         @try
         {
            [h->engine stop];
            [h->engine detachNode:h->source];
         }
         @catch (NSException* exception)
         {
            fprintf(stderr, "audio spike teardown: %s\n",
                    [[exception reason] UTF8String] ? [[exception reason] UTF8String] : "unknown");
         }
         h->source = nil;
         h->engine = nil;
      }
      delete h;
   }

   AudioSpikeStats AudioSpikeGetStats()
   {
      AudioSpikeStats stats;
      if (gSpikeHandle == nullptr)
         return stats;
      stats.sampleRate = gSpikeHandle->sampleRateOut.load(std::memory_order_relaxed);
      stats.blockSize = gSpikeHandle->blockSize.load(std::memory_order_relaxed);
      stats.maxJitterMs = gSpikeHandle->maxJitterMs.load(std::memory_order_relaxed);
      stats.callbackCount = gSpikeHandle->callbackCount.load(std::memory_order_relaxed);
      return stats;
   }

   // ------------------------------------------------- engine render bridge

   // Trampoline into AudioEngine::NotifyProcessorOverload, defined in
   // AudioEngine.cpp. Deliberately not "#include audio/AudioEngine.h" here:
   // that header pulls in AudioBuffer.h, whose `struct AudioBuffer` collides
   // (same unscoped name) with CoreAudioTypes.h's own AudioBuffer, which this
   // file already has transitively via AVFoundation.h - a single extern "C"
   // declaration sidesteps that without touching either struct's name.
   // Guarded by INFINITE_VST3_SCANNER (see CMakeLists.txt): Platform.mm is
   // also compiled into infinite-vst3-scanner, which never links
   // AudioEngine.cpp, so the symbol would be undefined there.
#if !defined(INFINITE_VST3_SCANNER)
   extern "C" void AudioEngine_NotifyProcessorOverload(void* engineInstance);
#endif

   struct AudioDeviceHandle
   {
      AVAudioEngine* engine = nil;
      AVAudioSourceNode* source = nil;
      // Bound to this specific `engine` object, so it must be removed before
      // the engine is released (AudioDeviceClose) - a token left registered
      // against a freed AVAudioEngine is exactly the dangling-observer crash
      // this recovery work is supposed to prevent, not introduce. See
      // docs/plans/optimization/prompts/02-device-change-and-wake-recovery.md
      // rule 3.
      id configChangeObserver = nil;

      // The real output device, retained here so the processor-overload
      // listener below can be removed against the exact object it was
      // registered on. 0 if AudioDeviceOpen never resolved a valid device
      // (mirrors the AudioUnitSetProperty silent-fallback case just above).
      AudioObjectID outputDeviceId = 0;
      // kAudioDeviceProcessorOverload listener - a real CoreAudio overload
      // notification (see AudioEngine::NotifyProcessorOverload), counted as
      // the "os" xrun. Same lifecycle rule
      // as configChangeObserver just above: bound to outputDeviceId, so it
      // must be removed (AudioDeviceClose) before that device reference is
      // dropped, and removal requires passing back this exact block object,
      // not just an equivalent one.
      AudioObjectPropertyListenerBlock overloadListenerBlock = nil;
   };

   namespace
   {
      AudioDeviceHandle* gDeviceHandle = nullptr;
      AudioRenderCallback gDeviceCallback = nullptr;
      void* gDeviceUserData = nullptr;

      // The open output device's realtime workgroup, for AudioWorkerJoin.
      // Guarded by gWorkgroupMutex: a worker can join while the main thread
      // is closing the device. gWorkerEpoch moves on every change.
      std::mutex gWorkgroupMutex;
      os_workgroup_t gWorkgroup = nil;
      AudioObjectID gWorkgroupDevice = 0;
      std::atomic<uint32_t> gWorkerEpoch { 1 };

      void SetDeviceWorkgroup(AudioObjectID device)
      {
         os_workgroup_t wg = nil;
         if (device != 0)
         {
            AudioObjectPropertyAddress addr { kAudioDevicePropertyIOThreadOSWorkgroup, kAudioObjectPropertyScopeGlobal,
                                              kAudioObjectPropertyElementMain };
            void* raw = nullptr;
            UInt32 size = sizeof(raw);
            if (AudioObjectGetPropertyData(device, &addr, 0, nullptr, &size, &raw) == noErr && raw != nullptr)
               wg = (__bridge_transfer os_workgroup_t)raw; // the HAL hands back a retained object
         }
         {
            std::lock_guard<std::mutex> lock(gWorkgroupMutex);
            gWorkgroup = wg;
            gWorkgroupDevice = wg != nil ? device : 0;
         }
         gWorkerEpoch.fetch_add(1, std::memory_order_release);
      }

      struct WorkerJoin
      {
         os_workgroup_t wg = nil;
         os_workgroup_join_token_s token {};
      };

      // AVAudioSourceNode hands us AudioBufferList, not a float**; cap the
      // channel count so unpacking it into the C-callback shape needs no
      // heap allocation on the audio thread.
      constexpr int kMaxDeviceChannels = 8;

      // ---- device-change / sleep-wake recovery flags ----
      // Set from whatever thread the corresponding notification lands on;
      // consumed (cleared) by main.cpp's per-frame PollAudioRecovery via the
      // accessors below. See Platform.h's doc comment on
      // AudioDeviceConfigDidChange for why this is a flag and not a
      // callback into graph code.
      std::atomic<bool> gAudioConfigChanged { false };
      std::atomic<bool> gAudioWillSleep { false };
      std::atomic<bool> gAudioDidWake { false };

      // NSWorkspace's sleep/wake notifications aren't tied to any particular
      // AVAudioEngine instance (unlike the per-engine config-change
      // observer above) - they matter for the whole process, so they're
      // installed once, lazily, the first time an audio device is opened,
      // and never removed. That's a deliberate asymmetry with
      // AudioDeviceHandle::configChangeObserver, not an oversight: there is
      // no "this object is about to be freed" moment for the process itself
      // to hang the removal off of, and NSWorkspace's own notification
      // center outlives everything else in this program regardless.
      bool gWorkspaceObserversInstalled = false;

      void InstallWorkspaceObserversOnce()
      {
         if (gWorkspaceObserversInstalled)
            return;
         gWorkspaceObserversInstalled = true;

         NSNotificationCenter* center = [[NSWorkspace sharedWorkspace] notificationCenter];
         [center addObserverForName:NSWorkspaceWillSleepNotification
                              object:nil
                               queue:nil
                          usingBlock:^(NSNotification*) {
            gAudioWillSleep.store(true, std::memory_order_relaxed);
         }];
         [center addObserverForName:NSWorkspaceDidWakeNotification
                              object:nil
                               queue:nil
                          usingBlock:^(NSNotification*) {
            gAudioDidWake.store(true, std::memory_order_relaxed);
         }];
      }
   }

   bool AudioDeviceConfigDidChange() { return gAudioConfigChanged.exchange(false, std::memory_order_relaxed); }
   bool AudioWillSleep() { return gAudioWillSleep.exchange(false, std::memory_order_relaxed); }
   bool AudioDidWake() { return gAudioDidWake.exchange(false, std::memory_order_relaxed); }

   void AudioDeviceDebugSimulateConfigChange()
   {
      gAudioConfigChanged.store(true, std::memory_order_relaxed);
   }

   namespace
   {
   // Returns true (and > 0 channels on the given scope) if the device
   // participates in that scope at all - a device with 0 input streams is
   // output-only and vice versa. Used both by AudioListDevices to classify
   // each device and to size AudioObjectGetPropertyDataSize's buffer.
   bool DeviceHasScope(AudioObjectID deviceId, AudioObjectPropertyScope scope, uint32_t& outChannels)
   {
      outChannels = 0;
      AudioObjectPropertyAddress addr {
         kAudioDevicePropertyStreamConfiguration, scope, kAudioObjectPropertyElementMain
      };
      UInt32 dataSize = 0;
      if (AudioObjectGetPropertyDataSize(deviceId, &addr, 0, nullptr, &dataSize) != noErr || dataSize == 0)
         return false;

      std::vector<uint8_t> buf(dataSize);
      AudioBufferList* list = reinterpret_cast<AudioBufferList*>(buf.data());
      if (AudioObjectGetPropertyData(deviceId, &addr, 0, nullptr, &dataSize, list) != noErr)
         return false;

      uint32_t channels = 0;
      for (UInt32 i = 0; i < list->mNumberBuffers; i++)
         channels += list->mBuffers[i].mNumberChannels;
      outChannels = channels;
      return channels > 0;
   }

   std::string DeviceName(AudioObjectID deviceId)
   {
      AudioObjectPropertyAddress addr {
         kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain
      };
      CFStringRef name = nullptr;
      UInt32 size = sizeof(name);
      if (AudioObjectGetPropertyData(deviceId, &addr, 0, nullptr, &size, &name) != noErr || name == nullptr)
         return "Unknown device";

      char buf[256] = {};
      CFStringGetCString(name, buf, sizeof(buf), kCFStringEncodingUTF8);
      CFRelease(name);
      return std::string(buf);
   }
   }

   std::vector<AudioDeviceInfo> AudioListDevices()
   {
      std::vector<AudioDeviceInfo> result;

      AudioObjectPropertyAddress addr {
         kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain
      };
      UInt32 dataSize = 0;
      if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &addr, 0, nullptr, &dataSize) != noErr)
         return result;

      const size_t count = dataSize / sizeof(AudioObjectID);
      std::vector<AudioObjectID> deviceIds(count);
      if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &addr, 0, nullptr, &dataSize, deviceIds.data()) != noErr)
         return result;

      for (AudioObjectID deviceId : deviceIds)
      {
         uint32_t inChannels = 0, outChannels = 0;
         const bool isInput = DeviceHasScope(deviceId, kAudioObjectPropertyScopeInput, inChannels);
         const bool isOutput = DeviceHasScope(deviceId, kAudioObjectPropertyScopeOutput, outChannels);
         if (!isInput && !isOutput)
            continue;

         AudioDeviceInfo info;
         info.name = DeviceName(deviceId);
         info.deviceId = (uint32_t)deviceId;
         info.isInput = isInput;
         info.isOutput = isOutput;
         info.inputChannels = (int)inChannels;
         info.outputChannels = (int)outChannels;
         result.push_back(std::move(info));
      }

      return result;
   }

   uint32_t AudioDeviceBufferFrames(uint32_t deviceId)
   {
      AudioObjectID target = (AudioObjectID)deviceId;
      if (target == 0)
      {
         AudioObjectPropertyAddress defaultAddr {
            kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal,
            kAudioObjectPropertyElementMain
         };
         UInt32 idSize = sizeof(target);
         if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &defaultAddr, 0, nullptr, &idSize, &target) != noErr)
            return 0;
      }

      AudioObjectPropertyAddress bufferAddr {
         kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain
      };
      UInt32 frames = 0;
      UInt32 size = sizeof(frames);
      if (AudioObjectGetPropertyData(target, &bufferAddr, 0, nullptr, &size, &frames) != noErr)
         return 0;
      return (uint32_t)frames;
   }

   namespace
   {
      // One direction's latency contribution for a CoreAudio device, in
      // frames at that device's own nominal rate: the device's fixed latency
      // + the HAL safety offset + the first stream's latency + one IO buffer.
      // Every property is optional - a missing one contributes 0 rather than
      // failing the readout.
      uint32_t CoreAudioDirectionFrames(AudioObjectID dev, AudioObjectPropertyScope scope)
      {
         auto readU32 = [&](AudioObjectID obj, AudioObjectPropertySelector sel,
                            AudioObjectPropertyScope sc) -> uint32_t {
            AudioObjectPropertyAddress a { sel, sc, kAudioObjectPropertyElementMain };
            UInt32 v = 0;
            UInt32 sz = sizeof(v);
            if (AudioObjectGetPropertyData(obj, &a, 0, nullptr, &sz, &v) != noErr)
               return 0;
            return (uint32_t)v;
         };
         uint32_t total = readU32(dev, kAudioDevicePropertyLatency, scope);
         total += readU32(dev, kAudioDevicePropertySafetyOffset, scope);
         total += readU32(dev, kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal);

         AudioObjectPropertyAddress streamsAddr { kAudioDevicePropertyStreams, scope,
                                                  kAudioObjectPropertyElementMain };
         UInt32 streamsSize = 0;
         if (AudioObjectGetPropertyDataSize(dev, &streamsAddr, 0, nullptr, &streamsSize) == noErr &&
             streamsSize >= sizeof(AudioObjectID))
         {
            std::vector<AudioObjectID> streams(streamsSize / sizeof(AudioObjectID));
            if (AudioObjectGetPropertyData(dev, &streamsAddr, 0, nullptr, &streamsSize, streams.data()) == noErr &&
                !streams.empty())
               total += readU32(streams[0], kAudioStreamPropertyLatency, kAudioObjectPropertyScopeGlobal);
         }
         return total;
      }

      double CoreAudioNominalRate(AudioObjectID dev)
      {
         AudioObjectPropertyAddress a { kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal,
                                        kAudioObjectPropertyElementMain };
         Float64 rate = 0.0;
         UInt32 sz = sizeof(rate);
         if (AudioObjectGetPropertyData(dev, &a, 0, nullptr, &sz, &rate) != noErr)
            return 0.0;
         return (double)rate;
      }

      AudioObjectID CoreAudioResolveDevice(uint32_t id, AudioObjectPropertySelector defaultSel)
      {
         if (id != 0)
            return (AudioObjectID)id;
         AudioObjectPropertyAddress a { defaultSel, kAudioObjectPropertyScopeGlobal,
                                        kAudioObjectPropertyElementMain };
         AudioObjectID dev = kAudioObjectUnknown;
         UInt32 sz = sizeof(dev);
         if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &sz, &dev) != noErr)
            return kAudioObjectUnknown;
         return dev;
      }
   }

   uint32_t AudioRoundTripLatencyFrames(uint32_t outputDeviceId)
   {
      const AudioObjectID outDev = CoreAudioResolveDevice(outputDeviceId, kAudioHardwarePropertyDefaultOutputDevice);
      if (outDev == kAudioObjectUnknown)
         return 0;
      const double outRate = CoreAudioNominalRate(outDev);
      const uint32_t outFrames = CoreAudioDirectionFrames(outDev, kAudioObjectPropertyScopeOutput);

      double inFrames = 0.0;
      const AudioObjectID inDev = CoreAudioResolveDevice(AudioInputCaptureGetDevice(),
                                                         kAudioHardwarePropertyDefaultInputDevice);
      if (inDev != kAudioObjectUnknown)
      {
         const double inRate = CoreAudioNominalRate(inDev);
         const uint32_t f = CoreAudioDirectionFrames(inDev, kAudioObjectPropertyScopeInput);
         // Express the input side at the output device's rate so the two add.
         inFrames = (inRate > 0.0 && outRate > 0.0) ? (double)f * outRate / inRate : (double)f;
      }
      return (uint32_t)std::llround((double)outFrames + inFrames);
   }

   // Output modes are a Windows concept (WASAPI); CoreAudio already runs at
   // the HAL's own buffer size, so there is nothing to select here.
   void AudioSetOutputMode(int) {}
   int AudioOutputModeActive() { return 0; }
   bool AudioAsioAvailable() { return false; }
   std::vector<std::string> AudioAsioDrivers() { return {}; }
   void AudioSetAsioDriver(const std::string&) {}
   std::string AudioAsioActiveName() { return {}; }
   std::string AudioDriverNote() { return {}; }

   bool AudioPcmConversionSelfTest()
   {
      // Nothing to test here: CoreAudio's AVAudioEngine render path only ever
      // hands the engine planar float, so the WASAPI-only PCM<->float
      // conversion this checks (src/platform/win/AudioDeviceWin.cpp) has no
      // macOS counterpart. Trivially true so main.cpp's env-var dispatch
      // stays a single cross-platform call site.
      printf("AUDIOPCMTEST OK\n");
      return true;
   }

   // ------------------------------------------- input capture (Audio In node)
   namespace
   {
      // Lock-free single-producer (the tap block, called on whatever thread
      // AVAudioEngine services its input node from)/single-consumer (the
      // device's real-time render thread, inside AudioCaptureNode::ProcessBlock)
      // ring - same head/tail-mod-capacity shape as MeterRing, just sized for
      // raw waveform rather than decimated meter data. One per channel; a mono
      // input device writes the same sample into both so a consumer can always
      // ask for stereo.
      constexpr size_t kInputRingCapacity = 1 << 15; // ~0.74s at 44.1kHz - generous cushion, cheap to hold
      struct InputRing
      {
         float entries[kInputRingCapacity] {};
         std::atomic<uint64_t> writeCount { 0 };
         // Frames in the producer's most recent write: one capture IO cycle. A live reader keeps this
         // much in hand so the next cycle lands before it runs dry.
         std::atomic<uint32_t> lastChunk { 0 };

         void Write(const float* samples, int count)
         {
            uint64_t w = writeCount.load(std::memory_order_relaxed);
            for (int i = 0; i < count; i++)
               entries[(w + i) % kInputRingCapacity] = samples[i];
            lastChunk.store((uint32_t)count, std::memory_order_relaxed);
            writeCount.store(w + count, std::memory_order_release);
         }

         // Where a reader asking for numFrames should start. A first read, a reader past the write
         // head, or one that fell further behind than the ring holds lands on the live edge. A live
         // reader (keepLive) starts one capture cycle behind the edge and, if it ever falls more than
         // twice that far behind (input clock faster than the render clock, a late cycle, a device
         // hiccup), jumps back to it: monitoring latency stays one block + one cycle instead of
         // growing until the ring wraps. A recorder (keepLive off) never skips audio it can still read.
         uint64_t Resolve(uint64_t cursor, uint64_t w, int numFrames, bool keepLive) const
         {
            const uint64_t chunk = std::max<uint64_t>(lastChunk.load(std::memory_order_relaxed), 1);
            const uint64_t cushion = (uint64_t)numFrames + (keepLive ? chunk : 0);
            const bool lost = cursor == 0 || cursor > w || (w - cursor) > kInputRingCapacity;
            const bool drifted = keepLive && !lost && (w - cursor) > 2 * cushion;
            if (lost || drifted)
               cursor = (w >= cushion) ? (w - cushion) : 0;
            return cursor;
         }

         int ReadAt(uint64_t cursor, uint64_t w, float* out, int numFrames) const
         {
            const int available = (int)std::min((uint64_t)numFrames, w > cursor ? w - cursor : 0);
            for (int i = 0; i < available; i++)
               out[i] = entries[(cursor + i) % kInputRingCapacity];
            return available;
         }

         void Clear()
         {
            writeCount.store(0, std::memory_order_relaxed);
            lastChunk.store(0, std::memory_order_relaxed);
         }
      };

      constexpr int kMaxInputChannels = 16;
      InputRing gInputRing[kMaxInputChannels];
      int gInputChannelCount = 0;
      int gInputCaptureWantCount = 0; // how many AudioInputNode instances are alive
      bool gInputTapInstalled = false; // whether the capture unit is actually running
      std::atomic<uint32_t> gRequestedInputDeviceId { 0 };
      uint32_t gActiveInputDeviceId = 0;

      // The capture's OWN AUHAL input unit, deliberately not the render
      // engine AudioDeviceOpen runs. The render engine's AUHAL is pinned to the
      // chosen *output* device, and an output-only device (the built-in
      // speakers, any USB DAC) reports zero input channels, so Audio In sat at
      // "idle" while blaming the microphone privacy setting. A separate unit
      // with its own device follows the system default *input* device (or the
      // one picked in the node) - the same thing AudioStart (Audio Analyze's
      // separate live tap) has always done. It is a raw HAL input unit, not an
      // AVAudioEngine tap, so audio arrives in device-buffer-sized pieces
      // (the render buffer size, see gRenderBufferFrames) instead of 1024-frame
      // batches that put ~21 ms between the microphone and the sound.
      AudioUnit gInputUnit = nullptr;

      // Set by AudioDeviceOpen/Close: the render buffer size the capture device
      // is asked to match (0 = leave the device's own).
      std::atomic<int> gRenderBufferFrames { 0 };

      // Set by AudioDeviceOpen/Close. The capture engine runs at the input
      // device's native rate while AudioInputCaptureRead is drained from the
      // render callback at the *output* device's rate; without matching them
      // a 48k mic feeding a 44.1k render clock overruns the ring by ~9% and
      // a 44.1k mic feeding 48k starves it, either way as a steady stream of
      // dropouts. 0 while no render device is open - the tap then writes
      // through unresampled, since there is no consumer clock to match yet.
      std::atomic<double> gRenderSampleRate { 0.0 };

      // Producer-side resampler state and scratch. Only ever touched by the
      // tap block (a single producer), so plain globals rather than atomics;
      // static rather than stack because the upsampling worst case
      // (44.1k -> 192k over a 1024-frame tap buffer) is far too big to put
      // on a CoreAudio thread's stack.
      constexpr int kInputTapMaxOut = 8192;
      double gInputResamplePos = 0.0;
      float gInputResampleScratch[kMaxInputChannels][kInputTapMaxOut] = {};

      // Writes one buffer of captured audio into the ring, resampled to the
      // render clock when the two rates differ. `channels` is non-interleaved.
      void InputProduce(const float* const* channels, int numFrames, int chCount, double inRate)
      {
         if (numFrames <= 0 || chCount <= 0)
            return;
         const double outRate = gRenderSampleRate.load(std::memory_order_relaxed);
         if (outRate <= 0.0 || std::fabs(outRate - inRate) < 1.0)
         {
            for (int ch = 0; ch < chCount; ch++)
               gInputRing[ch].Write(channels[ch], numFrames);
            gInputResamplePos = 0.0;
            return;
         }

         // Linear resample to the render clock. Good enough for a mic
         // input stage and, unlike an AVAudioConverter, allocation-free.
         const double step = inRate / outRate;
         double pos = gInputResamplePos;
         int n = 0;
         while (pos < (double)numFrames && n < kInputTapMaxOut)
         {
            const int i0 = std::max(0, (int)pos);
            const int i1 = std::min(i0 + 1, numFrames - 1);
            const float frac = (float)(pos - (double)i0);
            for (int ch = 0; ch < chCount; ch++)
               gInputResampleScratch[ch][n] = channels[ch][i0] + (channels[ch][i1] - channels[ch][i0]) * frac;
            n++;
            pos += step;
         }
         gInputResamplePos = pos - (double)numFrames; // carry the sub-sample phase into the next buffer
         for (int ch = 0; ch < chCount; ch++)
            gInputRing[ch].Write(gInputResampleScratch[ch], n);
      }

      // The input unit's render-thread callback: pulls the captured frames out
      // of the unit into static scratch (no allocation on this thread) and
      // hands them to the ring in pieces small enough for the resampler.
      constexpr int kInputRenderMaxFrames = 4096;
      constexpr int kInputProduceChunk = 1024;
      float gInputRenderScratch[kMaxInputChannels][kInputRenderMaxFrames] = {};
      struct InputBufferList
      {
         UInt32 mNumberBuffers;
         AudioBuffer mBuffers[kMaxInputChannels];
      };
      InputBufferList gInputBufferList = {};
      int gInputUnitChannels = 0;
      double gInputUnitRate = 0.0;

      OSStatus InputRenderCallback(void*, AudioUnitRenderActionFlags* flags, const AudioTimeStamp* stamp,
                                   UInt32 bus, UInt32 frames, AudioBufferList*)
      {
         AudioUnit unit = gInputUnit;
         const int chCount = gInputUnitChannels;
         if (unit == nullptr || chCount <= 0 || frames == 0 || frames > (UInt32)kInputRenderMaxFrames)
            return noErr;
         gInputBufferList.mNumberBuffers = (UInt32)chCount;
         for (int ch = 0; ch < chCount; ch++)
         {
            gInputBufferList.mBuffers[ch].mNumberChannels = 1;
            gInputBufferList.mBuffers[ch].mDataByteSize = frames * (UInt32)sizeof(float);
            gInputBufferList.mBuffers[ch].mData = gInputRenderScratch[ch];
         }
         const OSStatus status = AudioUnitRender(unit, flags, stamp, bus, frames, (AudioBufferList*)&gInputBufferList);
         if (status != noErr)
            return status;
         for (int off = 0; off < (int)frames; off += kInputProduceChunk)
         {
            const int n = std::min(kInputProduceChunk, (int)frames - off);
            const float* piece[kMaxInputChannels];
            for (int ch = 0; ch < chCount; ch++)
               piece[ch] = gInputRenderScratch[ch] + off;
            InputProduce(piece, n, chCount, gInputUnitRate);
         }
         return noErr;
      }
   }

   void AudioInputCaptureAddRef() { gInputCaptureWantCount++; }

   void AudioInputCaptureRemoveRef()
   {
      if (gInputCaptureWantCount > 0)
         gInputCaptureWantCount--;
   }

   void AudioInputCaptureSetDevice(uint32_t deviceId)
   {
      gRequestedInputDeviceId.store(deviceId, std::memory_order_relaxed);
   }

   uint32_t AudioInputCaptureGetDevice()
   {
      return gRequestedInputDeviceId.load(std::memory_order_relaxed);
   }

   void AudioInputCaptureTeardown()
   {
      if (gInputUnit != nullptr)
      {
         // Stop first: AudioOutputUnitStop returns only once the render
         // callback is finished, so nothing touches the unit after this.
         AudioUnit unit = gInputUnit;
         AudioOutputUnitStop(unit);
         gInputUnit = nullptr;
         AudioUnitUninitialize(unit);
         AudioComponentInstanceDispose(unit);
      }
      gInputTapInstalled = false;
      gActiveInputDeviceId = 0;
      gInputChannelCount = 0;
      gInputUnitChannels = 0;
      for (int ch = 0; ch < kMaxInputChannels; ch++)
         gInputRing[ch].Clear();
   }

   void AudioInputCapturePump(std::string& outError)
   {
      if (gInputCaptureWantCount <= 0)
      {
         AudioInputCaptureTeardown();
         return;
      }

      const uint32_t reqDevice = gRequestedInputDeviceId.load(std::memory_order_relaxed);
      if (gInputTapInstalled && gActiveInputDeviceId == reqDevice)
         return; // already live on requested device - nothing to do

      if (gInputTapInstalled && gActiveInputDeviceId != reqDevice)
         AudioInputCaptureTeardown();

      @autoreleasepool
      {
         // Merely touching inputNode is what triggers macOS's microphone TCC
         // prompt, so check the authorization status first: "denied" and
         // "not yet answered" both produce a tap that delivers pure silence,
         // and reporting that as a live mic is exactly the failure the node's
         // status line exists to prevent.
         const AVAuthorizationStatus mic = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio];
         if (mic == AVAuthorizationStatusDenied || mic == AVAuthorizationStatusRestricted)
         {
            outError = "microphone access denied (System Settings > Privacy & Security > Microphone)";
            return;
         }
         if (mic == AVAuthorizationStatusNotDetermined)
         {
            // Ask once and bail for now; the next Pump (this runs every frame
            // from AudioInputNode::CookIfNeeded) picks it up once the user
            // answers, so there is nothing to retry by hand.
            static bool sRequested = false;
            if (!sRequested)
            {
               sRequested = true;
               [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio completionHandler:^(BOOL){}];
            }
            outError = "waiting for microphone permission";
            return;
         }

         // A HAL input unit: input enabled on bus 1, output disabled on bus 0.
         AudioComponentDescription desc = {};
         desc.componentType = kAudioUnitType_Output;
         desc.componentSubType = kAudioUnitSubType_HALOutput;
         desc.componentManufacturer = kAudioUnitManufacturer_Apple;
         AudioComponent comp = AudioComponentFindNext(nullptr, &desc);
         AudioUnit unit = nullptr;
         if (comp == nullptr || AudioComponentInstanceNew(comp, &unit) != noErr || unit == nullptr)
         {
            outError = "audio input unit unavailable";
            return;
         }
         const auto fail = [&](const char* what, OSStatus st)
         {
            outError = std::string(what) + " (" + std::to_string((int)st) + ")";
            AudioComponentInstanceDispose(unit);
         };

         UInt32 on = 1, off = 0;
         OSStatus st = AudioUnitSetProperty(unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, &on, sizeof(on));
         if (st == noErr)
            st = AudioUnitSetProperty(unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, &off, sizeof(off));
         if (st != noErr)
            return fail("audio input unit could not enable input", st);

         // The picked device when it still names a live input device (a replug
         // can reassign an AudioObjectID to an output-only one), else the
         // system default input.
         AudioObjectID targetDevice = (AudioObjectID)reqDevice;
         uint32_t inChannels = 0;
         if (targetDevice == 0 || !DeviceHasScope(targetDevice, kAudioObjectPropertyScopeInput, inChannels))
            targetDevice = CoreAudioResolveDevice(0, kAudioHardwarePropertyDefaultInputDevice);
         if (targetDevice == kAudioObjectUnknown)
         {
            outError = "no audio input device available";
            AudioComponentInstanceDispose(unit);
            return;
         }
         st = AudioUnitSetProperty(unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0,
                                   &targetDevice, sizeof(targetDevice));
         if (st != noErr)
            return fail("audio input device could not be selected", st);

         // Ask the device for the render buffer size, so a captured block is the
         // size the output pulls. A device that refuses keeps its own.
         const int wantFrames = gRenderBufferFrames.load(std::memory_order_relaxed);
         if (wantFrames > 0)
         {
            AudioObjectPropertyAddress bufferAddr { kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal,
                                                    kAudioObjectPropertyElementMain };
            UInt32 frames = (UInt32)wantFrames;
            AudioObjectSetPropertyData(targetDevice, &bufferAddr, 0, nullptr, sizeof(frames), &frames);
         }

         // The device's own format (rate, channels) on the hardware side of bus 1.
         AudioStreamBasicDescription hw = {};
         UInt32 hwSize = sizeof(hw);
         st = AudioUnitGetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 1, &hw, &hwSize);
         if (st != noErr || hw.mSampleRate <= 0 || hw.mChannelsPerFrame == 0)
         {
            outError = "no audio input device available";
            AudioComponentInstanceDispose(unit);
            return;
         }
         const int tapChannels = std::min((int)hw.mChannelsPerFrame, kMaxInputChannels);

         // What the unit hands us: the same rate, non-interleaved float32.
         AudioStreamBasicDescription fmt = {};
         fmt.mSampleRate = hw.mSampleRate;
         fmt.mFormatID = kAudioFormatLinearPCM;
         fmt.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked | kAudioFormatFlagIsNonInterleaved;
         fmt.mFramesPerPacket = 1;
         fmt.mBytesPerFrame = sizeof(float);
         fmt.mBytesPerPacket = sizeof(float);
         fmt.mChannelsPerFrame = (UInt32)tapChannels;
         fmt.mBitsPerChannel = 32;
         st = AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 1, &fmt, sizeof(fmt));
         if (st != noErr)
            return fail("audio input format rejected", st);

         AURenderCallbackStruct cb = {};
         cb.inputProc = InputRenderCallback;
         st = AudioUnitSetProperty(unit, kAudioOutputUnitProperty_SetInputCallback, kAudioUnitScope_Global, 0, &cb, sizeof(cb));
         if (st != noErr)
            return fail("audio input callback could not be set", st);

         gInputChannelCount = tapChannels;
         gInputUnitChannels = tapChannels;
         gInputUnitRate = hw.mSampleRate;
         gActiveInputDeviceId = reqDevice;
         for (int ch = 0; ch < kMaxInputChannels; ch++)
            gInputRing[ch].Clear();
         gInputResamplePos = 0.0;
         gInputUnit = unit;

         st = AudioUnitInitialize(unit);
         if (st == noErr)
            st = AudioOutputUnitStart(unit);
         if (st != noErr)
         {
            gInputUnit = nullptr;
            gInputUnitChannels = 0;
            gInputChannelCount = 0;
            gActiveInputDeviceId = 0;
            AudioUnitUninitialize(unit);
            return fail("audio input failed to start", st);
         }

         gInputTapInstalled = true;
         outError.clear();
      }
   }

   bool AudioInputCaptureIsRunning() { return gInputTapInstalled; }

   bool AudioInputRingSelfTest()
   {
      // Time is in samples. Every `period` samples the capture side delivers the `chunk` samples
      // captured since its last delivery; the render side reads `block` samples per callback at a
      // fixed phase. A sample captured at time c and read at time t waited t - c.
      struct Result { double meanWait = 0, maxWait = 0; int starved = 0; uint64_t maxBacklog = 0; bool gapless = true; };
      static InputRing ring; // 128 KB: off the stack
      auto run = [&](int chunk, int block, double inPerOut, bool keepLive, int cycles, int readEvery) -> Result {
         ring.Clear();
         Result r;
         std::vector<float> src(chunk + 8), out(block);
         uint64_t cursor = 0, captured = 0, expectNext = 0, waitCount = 0;
         double waitSum = 0.0, capPos = 0.0;
         const int horizon = cycles * block;
         int nextRead = block / 2; // render callback phase: half a block after the first capture
         for (int t = 1; t <= horizon; t++)
         {
            capPos += inPerOut; // capture clock relative to render clock
            if (capPos - (double)captured >= (double)chunk)
            {
               for (int i = 0; i < chunk; i++)
                  src[i] = (float)(captured + i); // each sample carries its capture index
               ring.Write(src.data(), chunk);
               captured += chunk;
            }
            if (t == nextRead)
            {
               nextRead += block * readEvery;
               const uint64_t w = ring.writeCount.load();
               if (w == 0)
                  continue;
               const uint64_t c = ring.Resolve(cursor, w, block, keepLive);
               if (cursor != 0 && c != cursor)
                  r.gapless = r.gapless && keepLive; // only a live reader may jump
               r.maxBacklog = std::max(r.maxBacklog, w - c);
               const int got = ring.ReadAt(c, w, out.data(), block);
               if (got < block && t > 8 * (chunk + block))
                  r.starved++;
               for (int i = 0; i < got; i++)
               {
                  const uint64_t idx = (uint64_t)out[i];
                  if (!keepLive && expectNext != 0 && i == 0 && idx != expectNext)
                     r.gapless = false;
                  // Sample idx was captured at render time idx / inPerOut; it is played i samples
                  // into this callback.
                  const double wait = (double)t + (double)i - (double)idx / inPerOut;
                  if (t > 8 * (chunk + block))
                  {
                     waitSum += wait;
                     waitCount++;
                     r.maxWait = std::max(r.maxWait, wait);
                  }
               }
               if (got > 0)
                  expectNext = (uint64_t)out[got - 1] + 1;
               cursor = c + (uint64_t)got;
            }
         }
         r.meanWait = waitCount ? waitSum / (double)waitCount : 0.0;
         return r;
      };

      const double sr = 48000.0;
      const auto ms = [&](double frames) { return frames * 1000.0 / sr; };
      bool ok = true;
      for (int block : { 64, 128, 256 })
      {
         // Old: 1024-frame tap, reader snapping to the edge (keepLive off reproduces it exactly).
         const Result oldR = run(1024, block, 1.0, false, 4000, 1);
         // New: capture cycle the same size as the render buffer.
         const Result newR = run(block, block, 1.0, true, 4000, 1);
         const double gain = ms(oldR.meanWait - newR.meanWait);
         const bool pass = newR.starved == 0 && newR.meanWait <= 2.0 * block + 1.0 && gain > 0.0;
         ok = ok && pass;
         printf("AUDIOINRINGTEST block=%d old_wait_ms=%.2f new_wait_ms=%.2f (max %.2f) saved_ms=%.2f starved=%d %s\n",
                block, ms(oldR.meanWait), ms(newR.meanWait), ms(newR.maxWait), gain, newR.starved, pass ? "ok" : "FAIL");
      }
      // A capture clock 0.5% fast for a long run: the live reader's backlog must stay bounded.
      {
         const Result fast = run(256, 256, 1.005, true, 40000, 1);
         const bool pass = fast.maxBacklog <= 4 * (256 + 256) + 256 && fast.maxWait <= 4.0 * 512;
         ok = ok && pass;
         printf("AUDIOINRINGTEST drift+0.5%% max_backlog=%llu max_wait_ms=%.2f %s\n",
                (unsigned long long)fast.maxBacklog, ms(fast.maxWait), pass ? "ok" : "FAIL");
         const Result slow = run(256, 256, 0.995, true, 40000, 1);
         const bool passSlow = slow.maxBacklog <= 4 * (256 + 256) + 256;
         ok = ok && passSlow;
         printf("AUDIOINRINGTEST drift-0.5%% max_backlog=%llu %s\n", (unsigned long long)slow.maxBacklog, passSlow ? "ok" : "FAIL");
      }
      // A recorder (Sample Studio: 4096-frame reads, called every few blocks) never skips audio.
      {
         const Result rec = run(256, 4096, 1.0, false, 400, 1);
         ok = ok && rec.gapless;
         printf("AUDIOINRINGTEST recorder gapless=%d %s\n", rec.gapless ? 1 : 0, rec.gapless ? "ok" : "FAIL");
      }
      printf("AUDIOINRINGTEST %s\n", ok ? "OK" : "FAIL");
      ring.Clear();
      return ok;
   }

   int AudioInputCaptureRead(float* const* outChannels, int numFrames, int maxChannels,
                             uint64_t& readerCursor, int channelOffset, bool isMono, int* outFrames,
                             bool keepLive)
   {
      if (outFrames != nullptr)
         *outFrames = 0;
      if (!gInputTapInstalled || outChannels == nullptr || numFrames <= 0)
         return 0;

      const int availableChannels = gInputChannelCount;
      if (availableChannels <= 0)
         return 0;

      const int ch0 = std::clamp(channelOffset, 0, availableChannels - 1);
      const int ch1 = isMono ? ch0 : ((channelOffset + 1 < availableChannels) ? (channelOffset + 1) : ch0);
      // One cursor for both channels, resolved once against the head both rings have reached (the
      // producer writes channel by channel), so a pair never ends up a cycle apart.
      const uint64_t w = std::min(gInputRing[ch0].writeCount.load(std::memory_order_acquire),
                                  gInputRing[ch1].writeCount.load(std::memory_order_acquire));
      if (w == 0)
      {
         for (int c = 0; c < std::min(maxChannels, 2); c++)
            std::fill(outChannels[c], outChannels[c] + numFrames, 0.0f);
         return 0;
      }
      const uint64_t cursor = gInputRing[ch0].Resolve(readerCursor, w, numFrames, keepLive);

      const int got = gInputRing[ch0].ReadAt(cursor, w, outChannels[0], numFrames);
      for (int i = got; i < numFrames; i++)
         outChannels[0][i] = 0.0f;
      if (maxChannels > 1)
      {
         if (ch1 == ch0)
            std::copy(outChannels[0], outChannels[0] + numFrames, outChannels[1]);
         else
         {
            gInputRing[ch1].ReadAt(cursor, w, outChannels[1], got);
            for (int i = got; i < numFrames; i++)
               outChannels[1][i] = 0.0f;
         }
      }
      readerCursor = cursor + (uint64_t)got;
      if (outFrames != nullptr)
         *outFrames = got;
      if (got <= 0)
         return 0;
      return (!isMono && ch0 != ch1) ? 2 : 1;
   }

   int AudioInputCaptureRead(float* const* outChannels, int numFrames, int maxChannels)
   {
      static uint64_t sLegacyCursor = 0;
      return AudioInputCaptureRead(outChannels, numFrames, maxChannels, sLegacyCursor, 0, false);
   }

   bool AudioDeviceOpen(AudioRenderCallback callback, void* userData, double& outSampleRate, std::string& outError,
                        uint32_t requestedDeviceId, double requestedSampleRate, int requestedBufferFrames)
   {
      if (gDeviceHandle != nullptr)
         return true;

      @autoreleasepool
      {
         AudioDeviceHandle* h = new AudioDeviceHandle();
         h->engine = [[AVAudioEngine alloc] init];
         AVAudioMixerNode* mixer = [h->engine mainMixerNode];

         // Device/rate/buffer selection all act on the underlying
         // AudioObjectID, so they must happen before the engine (and its
         // output AudioUnit) starts pulling format info from it.
         // Policy for a user-selected requestedDeviceId that no longer
         // resolves to a live output device (unplugged, or - as happens on
         // every replug - reassigned by the HAL to a different device,
         // possibly an input-only one): fall back to the system default
         // output rather than handing AudioUnitSetProperty an ID that
         // either fails outright or silently succeeds against the wrong
         // device and leaves [engine startAndReturnError:] failing with
         // kAudioUnitErr_FailedInitialization (-10875), i.e. no audio at
         // all. This is a silent fallback, not a silent *ignore* of the
         // user's choice: the request itself (gAudioOutputDeviceId in
         // main.cpp) is untouched, so the device picker still shows what
         // the user picked, and the next PollAudioRecovery-driven restart
         // tries that same requestedDeviceId again rather than having
         // quietly forgotten it. Deliberately not surfacing a dedicated
         // "your device vanished, using default" message here - see
         // docs/plans/optimization/prompts/02-device-change-and-wake-recovery.md
         // rule 4.
         AudioObjectID targetDevice = (AudioObjectID)requestedDeviceId;
         if (targetDevice != 0)
         {
            uint32_t outChannels = 0;
            const bool stillValidOutput = DeviceHasScope(targetDevice, kAudioObjectPropertyScopeOutput, outChannels);
            if (stillValidOutput)
            {
               AudioUnit outputUnit = h->engine.outputNode.audioUnit;
               const OSStatus setStatus = AudioUnitSetProperty(outputUnit, kAudioOutputUnitProperty_CurrentDevice,
                                                                kAudioUnitScope_Global, 0, &targetDevice,
                                                                sizeof(targetDevice));
               if (setStatus != noErr)
                  targetDevice = 0;
            }
            else
            {
               targetDevice = 0;
            }
         }
         if (targetDevice == 0)
         {
            AudioObjectPropertyAddress defaultAddr {
               kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal,
               kAudioObjectPropertyElementMain
            };
            UInt32 idSize = sizeof(targetDevice);
            AudioObjectGetPropertyData(kAudioObjectSystemObject, &defaultAddr, 0, nullptr, &idSize, &targetDevice);
         }

         if (targetDevice != 0 && requestedSampleRate > 0.0)
         {
            AudioObjectPropertyAddress rateAddr {
               kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal,
               kAudioObjectPropertyElementMain
            };
            Float64 rate = requestedSampleRate;
            AudioObjectSetPropertyData(targetDevice, &rateAddr, 0, nullptr, sizeof(rate), &rate);
         }

         if (targetDevice != 0 && requestedBufferFrames > 0)
         {
            AudioObjectPropertyAddress bufferAddr {
               kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal,
               kAudioObjectPropertyElementMain
            };
            UInt32 frames = (UInt32)requestedBufferFrames;
            AudioObjectSetPropertyData(targetDevice, &bufferAddr, 0, nullptr, sizeof(frames), &frames);
         }
         gRenderBufferFrames.store(requestedBufferFrames > 0 ? requestedBufferFrames : 0, std::memory_order_relaxed);

         h->outputDeviceId = targetDevice;
#if !defined(INFINITE_VST3_SCANNER)
         if (targetDevice != 0)
         {
            // Real overload signal from CoreAudio, feeding AudioEngine's
            // "os" xrun counter (deadline misses are counted separately in
            // AudioEngine::Process - see AudioEngine.h's XrunCounts). `engineInstance`
            // is the AudioEngine passed in as `userData`; the block may run
            // on any CoreAudio-managed thread, so it must do nothing but
            // that one atomic increment.
            AudioObjectPropertyAddress overloadAddr {
               kAudioDeviceProcessorOverload, kAudioObjectPropertyScopeGlobal,
               kAudioObjectPropertyElementMain
            };
            void* engineInstance = userData;
            h->overloadListenerBlock = ^(UInt32 inNumberAddresses, const AudioObjectPropertyAddress* inAddresses) {
               AudioEngine_NotifyProcessorOverload(engineInstance);
            };
            AudioObjectAddPropertyListenerBlock(targetDevice, &overloadAddr, nullptr, h->overloadListenerBlock);
         }
#endif

         AVAudioFormat* format = [mixer outputFormatForBus:0];
         if (format == nil || format.sampleRate <= 0)
            format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:44100.0 channels:2];

         const double sampleRate = format.sampleRate;
         gDeviceCallback = callback;
         gDeviceUserData = userData;

         h->source = [[AVAudioSourceNode alloc]
             initWithFormat:format
             renderBlock:^OSStatus(BOOL* isSilence, const AudioTimeStamp* timestamp,
                                    AVAudioFrameCount frameCount, AudioBufferList* outputData) {
            *isSilence = NO;

            float* chans[kMaxDeviceChannels];
            int numChannels = (int)outputData->mNumberBuffers;
            if (numChannels > kMaxDeviceChannels)
               numChannels = kMaxDeviceChannels;
            for (int ch = 0; ch < numChannels; ++ch)
               chans[ch] = (float*)outputData->mBuffers[ch].mData;

            if (gDeviceCallback != nullptr)
               gDeviceCallback(chans, numChannels, (int)frameCount, gDeviceUserData);

            return noErr;
         }];

         [h->engine attachNode:h->source];
         [h->engine connect:h->source to:mixer format:format];

         NSError* err = nil;
         [h->engine prepare];
         if (![h->engine startAndReturnError:&err])
         {
            outError = err ? std::string([[err localizedDescription] UTF8String]) : "audio engine failed to start";
            [h->engine detachNode:h->source];
            gDeviceCallback = nullptr;
            gDeviceUserData = nullptr;
            delete h;
            return false;
         }

         // Bound to h->engine specifically (not `nil`/global) so a
         // configuration change on some other, unrelated AVAudioEngine
         // instance elsewhere in the process (there is at least one more -
         // AudioSpikeStart's) can't spuriously flag this one's recovery.
         h->configChangeObserver =
            [[NSNotificationCenter defaultCenter] addObserverForName:AVAudioEngineConfigurationChangeNotification
                                                                object:h->engine
                                                                 queue:nil
                                                            usingBlock:^(NSNotification*) {
            gAudioConfigChanged.store(true, std::memory_order_relaxed);
         }];
         InstallWorkspaceObserversOnce();

         gDeviceHandle = h;
         outSampleRate = sampleRate;
         SetDeviceWorkgroup(targetDevice);
         // The rate AudioInputCaptureRead will be drained at - see
         // gRenderSampleRate's comment for why the capture tap needs it.
         gRenderSampleRate.store(sampleRate, std::memory_order_relaxed);
         outError.clear();
         return true;
      }
   }

   void AudioDeviceClose()
   {
      if (gDeviceHandle == nullptr)
         return;
      AudioDeviceHandle* h = gDeviceHandle;
      gDeviceHandle = nullptr;
      SetDeviceWorkgroup(0);
      @autoreleasepool
      {
         // Remove before the engine goes away - see AudioDeviceHandle's
         // comment on this field. Removing a nil observer is a documented
         // no-op, so this is safe even if AudioDeviceOpen never got as far
         // as installing one.
         if (h->configChangeObserver != nil)
         {
            [[NSNotificationCenter defaultCenter] removeObserver:h->configChangeObserver];
            h->configChangeObserver = nil;
         }

#if !defined(INFINITE_VST3_SCANNER)
         // Same "remove before the thing it's bound to goes away" rule as
         // configChangeObserver above - outputDeviceId itself doesn't get
         // freed by us, but a dangling listener block left registered
         // against it would keep firing into a freed AudioEngine* capture
         // for as long as the process device stays open.
         if (h->outputDeviceId != 0 && h->overloadListenerBlock != nil)
         {
            AudioObjectPropertyAddress overloadAddr {
               kAudioDeviceProcessorOverload, kAudioObjectPropertyScopeGlobal,
               kAudioObjectPropertyElementMain
            };
            AudioObjectRemovePropertyListenerBlock(h->outputDeviceId, &overloadAddr, nullptr, h->overloadListenerBlock);
            h->overloadListenerBlock = nil;
         }
#endif

         // Same teardown hazard as AudioSpikeStop/AudioFileClose: AVAudioEngine
         // throws an NSException on bad teardown state instead of returning an
         // error, and an uncaught one aborts the process.
         @try
         {
            // The input-capture tap used to live on this same engine and had
            // to be dropped here; it now runs on its own gInputUnit (see
            // AudioInputCapturePump) whose lifetime is independent of the
            // render device, so there is nothing to detach - only the render
            // clock the tap resamples to goes away.
            gRenderSampleRate.store(0.0, std::memory_order_relaxed);
            gRenderBufferFrames.store(0, std::memory_order_relaxed);
            [h->engine stop];
            [h->engine detachNode:h->source];
         }
         @catch (NSException* exception)
         {
            fprintf(stderr, "audio device teardown: %s\n",
                    [[exception reason] UTF8String] ? [[exception reason] UTF8String] : "unknown");
         }
         h->source = nil;
         h->engine = nil;
      }
      gDeviceCallback = nullptr;
      gDeviceUserData = nullptr;
      delete h;
   }

   void BackgroundJobThread()
   {
      pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
   }

   void* AudioWorkerJoin()
   {
      WorkerJoin* j = new WorkerJoin();
      AudioObjectID device = 0;
      {
         std::lock_guard<std::mutex> lock(gWorkgroupMutex);
         j->wg = gWorkgroup;
         device = gWorkgroupDevice;
      }
      if (j->wg == nil || os_workgroup_join(j->wg, &j->token) != 0)
      {
         // No device (an offline render): no realtime class to join, but the
         // highest QoS keeps the scheduler from parking the worker on an
         // efficiency core while the render waits on it.
         delete j;
         pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
         return nullptr;
      }
      // A workgroup member should also be a realtime thread: the same
      // time-constraint class CoreAudio gives its IO thread, sized to one
      // device period (Apple's "Adding parallel real-time threads to audio
      // workgroups").
      const double rate = gRenderSampleRate.load(std::memory_order_relaxed);
      const uint32_t frames = AudioDeviceBufferFrames(device);
      if (rate > 0.0 && frames > 0)
      {
         mach_timebase_info_data_t tb;
         mach_timebase_info(&tb);
         const double periodNs = 1e9 * (double)frames / rate;
         const double ticksPerNs = (double)tb.denom / (double)tb.numer;
         thread_time_constraint_policy_data_t policy;
         policy.period = (uint32_t)(periodNs * ticksPerNs);
         policy.computation = (uint32_t)(periodNs * 0.5 * ticksPerNs);
         policy.constraint = policy.period;
         policy.preemptible = 1;
         thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY,
                           (thread_policy_t)&policy, THREAD_TIME_CONSTRAINT_POLICY_COUNT);
      }
      return j;
   }

   void AudioWorkerLeave(void* token)
   {
      WorkerJoin* j = static_cast<WorkerJoin*>(token);
      if (j == nullptr)
         return;
      os_workgroup_leave(j->wg, &j->token);
      delete j;
   }

   uint32_t AudioWorkerEpoch()
   {
      return gWorkerEpoch.load(std::memory_order_acquire);
   }

   // ---------------------------------------------------------- file players
   //
   // File playback used to own a private AVAudioEngine/AVAudioPlayerNode here
   // (played straight to the hardware mixer, independent of AudioEngine and
   // of AudioDeviceOpen below) - that made Audio File audible with the DSP
   // engine off and invisible to every other audio node, since nothing but
   // its own Analyser tap ever saw its samples. AudioFileNode now decodes via
   // DecodeAudioFileToBuffer just below and runs its own AudioNode
   // (AudioFilePlayerAudioNode in src/nodes/AnalyzeNodes.cpp, modelled on
   // SamplerNode/AudioSamplerNode) inside the real graph instead - see
   // docs/plans/audio-file-into-dsp-graph.md.

   std::string OpenAudioDialog()
   {
      @autoreleasepool
      {
         NSOpenPanel* panel = [NSOpenPanel openPanel];
         [panel setCanChooseFiles:YES];
         [panel setCanChooseDirectories:NO];
         [panel setAllowsMultipleSelection:NO];
         [panel setTitle:@"Open audio"];
         if (@available(macOS 11.0, *))
            [panel setAllowedContentTypes:@[ UTTypeAudio, UTTypeMP3, UTTypeWAV, UTTypeAIFF, UTTypeMPEG4Audio ]];
         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [[panel URLs] firstObject];
         return url ? std::string([[url path] UTF8String]) : std::string();
      }
   }

   std::vector<std::string> OpenFilesDialog(const char* title, const std::vector<std::string>& exts)
   {
      @autoreleasepool
      {
         NSOpenPanel* panel = [NSOpenPanel openPanel];
         [panel setCanChooseFiles:YES];
         [panel setCanChooseDirectories:NO];
         [panel setAllowsMultipleSelection:YES];
         [panel setTitle:[NSString stringWithUTF8String:title != nullptr ? title : "Attach files"]];
         if (@available(macOS 11.0, *))
         {
            NSMutableArray* types = [NSMutableArray array];
            for (const std::string& e : exts)
               if (UTType* t = [UTType typeWithFilenameExtension:[NSString stringWithUTF8String:e.c_str()]])
                  [types addObject:t];
            if ([types count] > 0)
               [panel setAllowedContentTypes:types];
         }
         std::vector<std::string> out;
         if (PanelRunModal(panel) != NSModalResponseOK)
            return out;
         for (NSURL* url in [panel URLs])
            if (url != nil && [url path] != nil)
               out.push_back([[url path] UTF8String]);
         return out;
      }
   }

   std::string OpenMidiDialog()
   {
      @autoreleasepool
      {
         NSOpenPanel* panel = [NSOpenPanel openPanel];
         [panel setCanChooseFiles:YES];
         [panel setCanChooseDirectories:NO];
         [panel setAllowsMultipleSelection:NO];
         [panel setTitle:@"Open MIDI file"];
         if (@available(macOS 11.0, *))
         {
            NSMutableArray* types = [NSMutableArray array];
            for (NSString* ext in @[ @"mid", @"midi" ])
            {
               UTType* t = [UTType typeWithFilenameExtension:ext];
               if (t)
                  [types addObject:t];
            }
            if ([types count] > 0)
               [panel setAllowedContentTypes:types];
         }
         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [[panel URLs] firstObject];
         return url ? std::string([[url path] UTF8String]) : std::string();
      }
   }

   std::string OpenFolderDialog(const char* title, const std::string& initialDir)
   {
      @autoreleasepool
      {
         NSOpenPanel* panel = [NSOpenPanel openPanel];
         [panel setCanChooseFiles:NO];
         [panel setCanChooseDirectories:YES];
         [panel setAllowsMultipleSelection:NO];
         [panel setTitle:[NSString stringWithUTF8String:title]];
         if (!initialDir.empty())
         {
            NSURL* dirURL = [NSURL fileURLWithPath:[NSString stringWithUTF8String:initialDir.c_str()]
                                        isDirectory:YES];
            [panel setDirectoryURL:dirURL];
         }
         if (PanelRunModal(panel) != NSModalResponseOK)
            return std::string();
         NSURL* url = [[panel URLs] firstObject];
         return url ? std::string([[url path] UTF8String]) : std::string();
      }
   }

   static bool DecodeAudioFileRaw(const std::string& path, SampleBuffer& outBuffer, std::string& outError)
   {
      @autoreleasepool
      {
         NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
         NSURL* url = [NSURL fileURLWithPath:nsPath];
         NSError* err = nil;
         AVAudioFile* file = [[AVAudioFile alloc] initForReading:url error:&err];
         if (file == nil)
         {
            outError = err ? std::string([[err localizedDescription] UTF8String]) : "could not open audio file";
            return false;
         }

         AVAudioFormat* format = file.processingFormat;
         const AVAudioFrameCount numFrames = (AVAudioFrameCount)file.length;
         if (numFrames == 0)
         {
            outError = "empty audio file";
            return false;
         }

         AVAudioPCMBuffer* buffer = [[AVAudioPCMBuffer alloc] initWithPCMFormat:format frameCapacity:numFrames];
         if (buffer == nil)
         {
            outError = "could not allocate decode buffer";
            return false;
         }

         if (![file readIntoBuffer:buffer error:&err])
         {
            outError = err ? std::string([[err localizedDescription] UTF8String]) : "failed to decode audio file";
            return false;
         }

         const int channels = (int)format.channelCount;
         const int frames = (int)buffer.frameLength;
         const float* const* channelData = buffer.floatChannelData;
         if (channelData == nullptr || channels <= 0 || frames <= 0)
         {
            outError = "decoded buffer had no float channel data";
            return false;
         }

         outBuffer.channels = channels;
         outBuffer.numFrames = frames;
         outBuffer.sampleRate = format.sampleRate;
         outBuffer.channelData.resize((size_t)channels * (size_t)frames);
         for (int ch = 0; ch < channels; ++ch)
            std::copy(channelData[ch], channelData[ch] + frames,
                      outBuffer.channelData.begin() + (size_t)ch * (size_t)frames);

         outError.clear();
         return true;
      }
   }

   bool DecodeAudioFileToBuffer(const std::string& path, SampleBuffer& outBuffer, std::string& outError)
   {
      if (!DecodeAudioFileRaw(path, outBuffer, outError))
         return false;
      ZeroNonFiniteSamples(outBuffer);
      return true;
   }

   // Reads a video container's audio track via AVAssetReader (not
   // AVAudioFile - see the declaration comment in Platform.h for why),
   // requesting non-interleaved 32-bit float output so each AudioBuffer in
   // the returned list is already one planar channel, matching SampleBuffer's
   // own layout with no interleave/deinterleave step needed.
   bool DecodeVideoAudioTrackToBuffer(const std::string& path, SampleBuffer& outBuffer, std::string& outError)
   {
      @autoreleasepool
      {
         NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
         NSURL* url = [NSURL fileURLWithPath:nsPath];
         AVAsset* asset = [AVAsset assetWithURL:url];
         if (asset == nil)
         {
            outError = "could not open file";
            return false;
         }

         NSArray<AVAssetTrack*>* tracks = [asset tracksWithMediaType:AVMediaTypeAudio];
         if ([tracks count] == 0)
         {
            // Not an error - a silent clip is a normal case for VJ footage.
            // Callers check for exactly this string to tell the two apart.
            outError = "no audio track in this file";
            return false;
         }
         AVAssetTrack* track = [tracks firstObject];

         NSError* err = nil;
         AVAssetReader* reader = [[AVAssetReader alloc] initWithAsset:asset error:&err];
         if (reader == nil)
         {
            outError = err ? std::string([[err localizedDescription] UTF8String]) : "reader failed";
            return false;
         }

         NSDictionary* settings = @{
            AVFormatIDKey : @(kAudioFormatLinearPCM),
            AVLinearPCMIsFloatKey : @YES,
            AVLinearPCMBitDepthKey : @32,
            AVLinearPCMIsNonInterleaved : @YES,
            AVLinearPCMIsBigEndianKey : @NO
         };
         AVAssetReaderTrackOutput* output = [[AVAssetReaderTrackOutput alloc] initWithTrack:track
                                                                              outputSettings:settings];
         output.alwaysCopiesSampleData = NO;
         if (![reader canAddOutput:output])
         {
            outError = "cannot add audio output";
            return false;
         }
         [reader addOutput:output];

         if (![reader startReading])
         {
            outError = reader.error ? std::string([[reader.error localizedDescription] UTF8String])
                                     : "startReading failed";
            return false;
         }

         // A movie's audio track is mono/stereo in the overwhelming majority
         // of cases; 8 covers 7.1 with room to spare. A track wider than this
         // fails loudly below rather than silently truncating channels.
         constexpr int kMaxChannels = 8;
         int channels = 0;
         double sampleRate = 0.0;
         std::vector<std::vector<float>> perChannel;

         while (true)
         {
            CMSampleBufferRef sample = [output copyNextSampleBuffer];
            if (sample == NULL)
               break;

            if (channels == 0)
            {
               CMFormatDescriptionRef desc = CMSampleBufferGetFormatDescription(sample);
               const AudioStreamBasicDescription* asbd =
                  desc ? CMAudioFormatDescriptionGetStreamBasicDescription(desc) : nullptr;
               if (asbd != nullptr && asbd->mChannelsPerFrame > 0 &&
                   (int)asbd->mChannelsPerFrame <= kMaxChannels)
               {
                  channels = (int)asbd->mChannelsPerFrame;
                  sampleRate = asbd->mSampleRate;
                  perChannel.resize(channels);
               }
            }

            if (channels > 0)
            {
               // Two-call pattern (query size, then fill) is required, not
               // just sufficient: passing a fixed buffer sized generously
               // larger than what's needed still fails with
               // kCMSampleBufferError_ArrayTooSmall (-12737) - this API
               // insists on the exact size the first call reports, at least
               // combined with Assure16ByteAlignment. Confirmed against a
               // real recorded file where a `kMaxChannels`-sized stack
               // buffer (136 bytes) failed and the 24-byte exact size
               // succeeded.
               size_t neededSize = 0;
               CMBlockBufferRef blockBuffer = nullptr;
               CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(
                  sample, &neededSize, NULL, 0, kCFAllocatorDefault, kCFAllocatorDefault,
                  kCMSampleBufferFlag_AudioBufferList_Assure16ByteAlignment, &blockBuffer);

               std::vector<unsigned char> storage(neededSize);
               AudioBufferList* list = reinterpret_cast<AudioBufferList*>(storage.data());
               OSStatus status = CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(
                  sample, NULL, list, neededSize, kCFAllocatorDefault, kCFAllocatorDefault,
                  kCMSampleBufferFlag_AudioBufferList_Assure16ByteAlignment, &blockBuffer);
               if (status == noErr)
               {
                  if (list->mNumberBuffers >= (UInt32)channels)
                  {
                     // Non-interleaved: one buffer per channel
                     for (int ch = 0; ch < channels; ch++)
                     {
                        const float* data = (const float*)list->mBuffers[ch].mData;
                        const int n = (int)(list->mBuffers[ch].mDataByteSize / sizeof(float));
                        if (data != nullptr && n > 0)
                           perChannel[ch].insert(perChannel[ch].end(), data, data + n);
                     }
                  }
                  else if (list->mNumberBuffers == 1 && channels > 1)
                  {
                     // Interleaved: single buffer containing [L0, R0, L1, R1, ...]
                     const float* data = (const float*)list->mBuffers[0].mData;
                     const int totalFloats = (int)(list->mBuffers[0].mDataByteSize / sizeof(float));
                     const int framesInBuf = totalFloats / channels;
                     if (data != nullptr && framesInBuf > 0)
                     {
                        for (int ch = 0; ch < channels; ch++)
                           perChannel[ch].reserve(perChannel[ch].size() + framesInBuf);
                        for (int f = 0; f < framesInBuf; f++)
                        {
                           for (int ch = 0; ch < channels; ch++)
                              perChannel[ch].push_back(data[(size_t)f * channels + ch]);
                        }
                     }
                  }
                  else if (channels == 1 && list->mNumberBuffers >= 1)
                  {
                     const float* data = (const float*)list->mBuffers[0].mData;
                     const int n = (int)(list->mBuffers[0].mDataByteSize / sizeof(float));
                     if (data != nullptr && n > 0)
                        perChannel[0].insert(perChannel[0].end(), data, data + n);
                  }
               }
               if (blockBuffer != nullptr)
                  CFRelease(blockBuffer);
            }

            CFRelease(sample);
         }

         if (channels <= 0 || perChannel[0].empty())
         {
            outError = "failed to decode audio track";
            return false;
         }

         const int frames = (int)perChannel[0].size();
         outBuffer.channels = channels;
         outBuffer.numFrames = frames;
         outBuffer.sampleRate = sampleRate;
         outBuffer.channelData.resize((size_t)channels * (size_t)frames);
         for (int ch = 0; ch < channels; ch++)
         {
            const int n = std::min(frames, (int)perChannel[ch].size());
            std::copy(perChannel[ch].begin(), perChannel[ch].begin() + n,
                      outBuffer.channelData.begin() + (size_t)ch * (size_t)frames);
         }

         outError.clear();
         return true;
      }
   }

}

// ================================================================ midi input

namespace Platform
{
   namespace
   {
      struct MidiKey
      {
         MidiDeviceId device = 0;
         int channel = 0;
         int controller = 0;
         bool isNote = false;

         bool operator==(const MidiKey& o) const
         {
            return device == o.device && channel == o.channel && controller == o.controller && isNote == o.isNote;
         }
      };

      struct MidiKeyHash
      {
         size_t operator()(const MidiKey& k) const
         {
            size_t h = std::hash<MidiDeviceId>()(k.device);
            h ^= (size_t)((k.channel << 16) | (k.isNote ? 0x100 : 0) | k.controller) + 0x9e3779b9 + (h << 6) + (h >> 2);
            return h;
         }
      };

      struct MidiDeviceChannelKey
      {
         MidiDeviceId device = 0;
         int channel = 0;

         bool operator==(const MidiDeviceChannelKey& o) const
         {
            return device == o.device && channel == o.channel;
         }
      };

      struct MidiDeviceChannelKeyHash
      {
         size_t operator()(const MidiDeviceChannelKey& k) const
         {
            return std::hash<MidiDeviceId>()(k.device) ^ ((size_t)k.channel << 1);
         }
      };

      struct MidiState
      {
         std::mutex mutex;
         std::unordered_map<MidiKey, float, MidiKeyHash> values;
         std::unordered_map<MidiKey, unsigned int, MidiKeyHash> noteHitCounts;
         std::unordered_map<MidiDeviceChannelKey, MidiLastNote, MidiDeviceChannelKeyHash> lastNotePerChannel;
         std::unordered_map<MidiDeviceId, std::string> deviceNames;
         MidiCC14::Tracker cc14;
         MidiCCValue lastTouched;
         bool lastTouchedPending = false;
      };

      MidiState gMidiState;

      // Live note ring - see Platform.h's "live note stream" section for why
      // this sits outside gMidiState's mutex entirely. Producer: the CoreMIDI
      // read thread (single). Consumers: any number, each holding its own
      // cursor. 512 entries is ~40 seconds of the fastest realistic playing.
      constexpr size_t kMidiNoteRingCapacity = 512;
      struct MidiNoteRing
      {
         MidiNoteMessage entries[kMidiNoteRingCapacity];
         std::atomic<unsigned long long> write { 0 };
      };
      MidiNoteRing gMidiNoteRing;

      void PushMidiNote(MidiDeviceId device, int channel, int note, float velocity01, bool isNoteOn)
      {
         const unsigned long long w = gMidiNoteRing.write.load(std::memory_order_relaxed);
         MidiNoteMessage& slot = gMidiNoteRing.entries[w % kMidiNoteRingCapacity];
         slot.device = device;
         slot.channel = channel;
         slot.note = note;
         slot.velocity01 = velocity01;
         slot.isNoteOn = isNoteOn;
         // Release: everything written to the slot above is visible to any
         // consumer that acquires this counter and then reads the slot.
         gMidiNoteRing.write.store(w + 1, std::memory_order_release);
      }

      MIDIClientRef gMidiClient = 0;
      MIDIPortRef gMidiInPort = 0;
      bool gMidiRunning = false;
      std::string gMidiDeviceSummary;

      // MIDI Clock (0xF8) pulse timestamps, for deriving BPM from pulse spacing.
      // A window of 24 pulses is one quarter note - enough to smooth out jitter
      // between individual pulses without lagging a real tempo change for long.
      constexpr size_t kMidiClockWindow = 24;
      constexpr double kMidiClockTimeoutSeconds = 2.0;

      struct MidiClockState
      {
         std::mutex mutex;
         std::deque<std::chrono::steady_clock::time_point> pulseTimes;
         std::chrono::steady_clock::time_point lastPulseTime{};
      };
      MidiClockState gMidiClockState;

      void HandleMidiRealtimeByte(unsigned char status)
      {
         if (status == 0xF8) // Clock pulse
         {
            const auto now = std::chrono::steady_clock::now();
            std::lock_guard<std::mutex> lock(gMidiClockState.mutex);
            gMidiClockState.pulseTimes.push_back(now);
            if (gMidiClockState.pulseTimes.size() > kMidiClockWindow)
               gMidiClockState.pulseTimes.pop_front();
            gMidiClockState.lastPulseTime = now;
         }
         else if (status == 0xFA || status == 0xFC) // Start / Stop
         {
            // A stopped-then-restarted clock shouldn't average its BPM across
            // the gap; Continue (0xFB) deliberately leaves the window alone.
            std::lock_guard<std::mutex> lock(gMidiClockState.mutex);
            gMidiClockState.pulseTimes.clear();
         }
      }

      void HandleMidiBytes(const unsigned char* data, size_t len, MidiDeviceId device)
      {
         if (len < 2)
            return;
         if (data[0] < 0xF0 && !MidiSourceEnabled(device))
            return;
         const unsigned char status = data[0];
         const unsigned char hiNibble = status & 0xF0;
         const int channel = status & 0x0F;

         if (hiNibble == 0xC0)
         {
            MidiStoreProgramChange(channel, (int)data[1]);
            return;
         }
         if (hiNibble == 0xB0 && len >= 3)
         {
            // Control Change
            std::lock_guard<std::mutex> lock(gMidiState.mutex);
            const MidiCC14::Event ev = gMidiState.cc14.OnCC(device, channel, (int)data[1], (int)data[2], MidiCC14::NowMs());
            MidiKey key{ device, channel, ev.controller, false };
            const float v = ev.value01;
            if ((int)data[1] == kMidiSlideCC)
               MidiStoreChannelSlide(channel, v);
            gMidiState.values[key] = v;
            gMidiState.lastTouched = MidiCCValue{ device, channel, ev.controller, false, v };
            gMidiState.lastTouchedPending = true;
            if (MidiMpeEnabled() && MidiIsMpeMemberChannel(channel) && (int)data[1] == kMidiSlideCC)
            {
               gMidiState.values[MidiKey{ device, 0, kMidiControllerNoteSlide, false }] = v;
               gMidiState.lastTouched = MidiCCValue{ device, 0, kMidiControllerNoteSlide, false, v };
            }
         }
         else if ((hiNibble == 0xE0 && len >= 3) || hiNibble == 0xD0)
         {
            // Pitch bend (14-bit, centre 0.5) and channel aftertouch (7-bit):
            // stored as the virtual controllers 128 / 129, see Platform.h.
            const bool bend = hiNibble == 0xE0;
            const int controller = bend ? kMidiControllerPitchBend : kMidiControllerAftertouch;
            const float v = bend ? (float)((int)data[1] | ((int)data[2] << 7)) / 16383.0f
                                 : (float)data[1] / 127.0f;
            if (bend)
               MidiStoreChannelBend(channel, MidiBend14ToSigned((int)data[1], (int)data[2]));
            else
               MidiStoreChannelPressure(channel, v);
            std::lock_guard<std::mutex> lock(gMidiState.mutex);
            gMidiState.values[MidiKey{ device, channel, controller, false }] = v;
            gMidiState.lastTouched = MidiCCValue{ device, channel, controller, false, v };
            gMidiState.lastTouchedPending = true;
            if (!bend && MidiMpeEnabled() && MidiIsMpeMemberChannel(channel))
            {
               gMidiState.values[MidiKey{ device, 0, kMidiControllerNotePressure, false }] = v;
               gMidiState.lastTouched = MidiCCValue{ device, 0, kMidiControllerNotePressure, false, v };
            }
         }
         else if (hiNibble == 0x80 && len >= 3)
         {
            // Note Off. Deliberately absent from the polled maps above (a
            // modulator's "held value" should stay where the key left it), but
            // the note stream must carry it or every voice it opened sticks on.
            PushMidiNote(device, channel, (int)data[1], (float)data[2] / 127.0f, false);
         }
         else if (hiNibble == 0x90 && len >= 3)
         {
            // Note On; velocity 0 is the standard running-status spelling of a
            // Note Off, so it reaches the note stream as one and is ignored for
            // the polled maps - the held value stays where it was, same as
            // every DAW's MIDI learn.
            if (data[2] == 0)
            {
               PushMidiNote(device, channel, (int)data[1], 0.0f, false);
               return;
            }
            PushMidiNote(device, channel, (int)data[1], (float)data[2] / 127.0f, true);
            MidiKey key{ device, channel, (int)data[1], true };
            const float v = (float)data[2] / 127.0f;
            std::lock_guard<std::mutex> lock(gMidiState.mutex);
            gMidiState.values[key] = v;
            gMidiState.noteHitCounts[key]++;
            MidiLastNote& last = gMidiState.lastNotePerChannel[MidiDeviceChannelKey{ device, channel }];
            last.note = (int)data[1];
            last.velocity01 = v;
            last.hitSeq++;
            gMidiState.lastTouched = MidiCCValue{ device, channel, (int)data[1], true, v };
            gMidiState.lastTouchedPending = true;
         }
      }

      void HandleMidiPacketList(const MIDIPacketList* pktList, MidiDeviceId device)
      {
         const MIDIPacket* packet = &pktList->packet[0];
         for (UInt32 i = 0; i < pktList->numPackets; i++)
         {
            // A single packet can contain more than one MIDI message back to
            // back; walk it a status byte at a time.
            size_t offset = 0;
            while (offset < packet->length)
            {
               const unsigned char status = packet->data[offset];
               if ((status & 0x80) == 0)
                  break; // not a status byte - malformed / running status we don't handle
               if (status >= 0xF8)
               {
                  // System realtime (Clock/Start/Continue/Stop/...): always a
                  // single byte, and can be interleaved anywhere in the stream,
                  // even inside another message - handle it and keep walking.
                  HandleMidiRealtimeByte(status);
                  offset += 1;
                  continue;
               }
               size_t msgLen = 3;
               if ((status & 0xF0) == 0xC0 || (status & 0xF0) == 0xD0)
                  msgLen = 2;
               if (offset + msgLen > packet->length)
                  break;
               HandleMidiBytes(packet->data + offset, msgLen, device);
               offset += msgLen;
            }
            packet = MIDIPacketNext(packet);
         }
      }

      std::string SourceDisplayName(MIDIEndpointRef source)
      {
         CFStringRef name = nullptr;
         if (MIDIObjectGetStringProperty(source, kMIDIPropertyDisplayName, &name) != noErr || name == nullptr)
         {
            if (MIDIObjectGetStringProperty(source, kMIDIPropertyName, &name) != noErr || name == nullptr)
               return "unknown device";
         }
         std::string result = [(__bridge NSString*)name UTF8String];
         CFRelease(name);
         return result;
      }

      MidiDeviceId SourceDeviceId(MIDIEndpointRef source)
      {
         SInt32 uid = 0;
         if (MIDIObjectGetIntegerProperty(source, kMIDIPropertyUniqueID, &uid) == noErr && uid != 0)
            return (MidiDeviceId)uid;
         return (MidiDeviceId)source; // 0 is reserved for "unbound"; refs are never 0 here
      }

      void ConnectAllSources()
      {
         std::vector<std::string> names;
         std::unordered_map<MidiDeviceId, std::string> deviceNames;
         const ItemCount count = MIDIGetNumberOfSources();
         for (ItemCount i = 0; i < count; i++)
         {
            MIDIEndpointRef source = MIDIGetSource(i);
            if (source == 0)
               continue;
            // The source's id, passed back as connRefCon on every packet, is
            // what lets HandleMidiBytes tell two connected controllers apart
            // even when both broadcast on the same channel. It is saved into
            // patches by every MIDI binding, so it must survive a relaunch:
            // kMIDIPropertyUniqueID does, the MIDIEndpointRef (used here
            // before) is a per-process handle and silently orphaned every
            // saved binding - including crash-recovered ones.
            const MidiDeviceId id = SourceDeviceId(source);
            MIDIPortConnectSource(gMidiInPort, source, (void*)(uintptr_t)id);
            std::string name = SourceDisplayName(source);
            deviceNames[id] = name;
            names.push_back(name);
         }
         std::string summary;
         for (size_t i = 0; i < names.size(); i++)
         {
            if (i > 0)
               summary += ", ";
            summary += names[i];
         }
         gMidiDeviceSummary = summary;
         std::lock_guard<std::mutex> lock(gMidiState.mutex);
         gMidiState.deviceNames = std::move(deviceNames);
      }
   }

   bool MidiStart(std::string& outError)
   {
      if (gMidiRunning)
         return true;
      if (PluginModeActive())
      {
         // Inside a plugin the host is the only MIDI source (PluginEngine injects its events);
         // opening hardware ports would double every note the host also routes.
         {
            std::lock_guard<std::mutex> lock(gMidiState.mutex);
            gMidiState.deviceNames[kMidiHostDevice] = kMidiHostDeviceName;
         }
         gMidiDeviceSummary = kMidiHostDeviceName;
         gMidiRunning = true;
         return true;
      }

      OSStatus st = MIDIClientCreateWithBlock(CFSTR("Infinite"), &gMidiClient,
         ^(const MIDINotification* message) {
            if (message->messageID == kMIDIMsgObjectAdded || message->messageID == kMIDIMsgObjectRemoved)
               ConnectAllSources();
         });
      if (st != noErr)
      {
         outError = "failed to create Core MIDI client";
         gMidiClient = 0;
         return false;
      }

      st = MIDIInputPortCreateWithBlock(gMidiClient, CFSTR("Infinite Input"), &gMidiInPort,
         ^(const MIDIPacketList* pktList, void* srcConnRefCon) {
            HandleMidiPacketList(pktList, (MidiDeviceId)(uintptr_t)srcConnRefCon);
         });
      if (st != noErr)
      {
         outError = "failed to create Core MIDI input port";
         MIDIClientDispose(gMidiClient);
         gMidiClient = 0;
         return false;
      }

      ConnectAllSources();
      gMidiRunning = true;
      outError.clear();
      return true;
   }

   void MidiStop()
   {
      if (!gMidiRunning)
         return;
      if (gMidiInPort != 0)
      {
         MIDIPortDispose(gMidiInPort);
         gMidiInPort = 0;
      }
      if (gMidiClient != 0)
      {
         MIDIClientDispose(gMidiClient);
         gMidiClient = 0;
      }
      gMidiRunning = false;
      gMidiDeviceSummary.clear();
      {
         std::lock_guard<std::mutex> lock(gMidiState.mutex);
         gMidiState.values.clear();
         gMidiState.cc14.Clear();
         gMidiState.noteHitCounts.clear();
         gMidiState.lastNotePerChannel.clear();
         gMidiState.deviceNames.clear();
         gMidiState.lastTouchedPending = false;
      }
      {
         std::lock_guard<std::mutex> lock(gMidiClockState.mutex);
         gMidiClockState.pulseTimes.clear();
      }
   }

   bool MidiIsRunning() { return gMidiRunning; }

   std::string MidiDeviceSummary() { return gMidiDeviceSummary; }

   std::vector<MidiSource> MidiListSources()
   {
      std::vector<MidiSource> out;
      std::lock_guard<std::mutex> lock(gMidiState.mutex);
      for (const auto& kv : gMidiState.deviceNames)
         out.push_back({ kv.first, kv.second });
      std::sort(out.begin(), out.end(), [](const MidiSource& x, const MidiSource& y) { return x.name < y.name; });
      return out;
   }

   std::string MidiDeviceName(MidiDeviceId device)
   {
      std::lock_guard<std::mutex> lock(gMidiState.mutex);
      auto it = gMidiState.deviceNames.find(device);
      return it == gMidiState.deviceNames.end() ? "" : it->second;
   }

   bool MidiRead(MidiDeviceId device, int channel, int controller, bool isNote, float& outValue01)
   {
      if (!gMidiRunning)
      {
         outValue01 = 0.0f;
         return false;
      }
      std::lock_guard<std::mutex> lock(gMidiState.mutex);
      if (!isNote)
         controller = gMidiState.cc14.Resolve(device, channel, controller);
      MidiKey key{ device, channel, controller, isNote };
      auto it = gMidiState.values.find(key);
      if (it == gMidiState.values.end())
      {
         outValue01 = 0.0f;
         return false;
      }
      outValue01 = it->second;
      return true;
   }

   bool MidiRebindStaleDevice(MidiDeviceId& device, int channel, int controller, bool isNote)
   {
      if (device == 0 || !gMidiRunning)
         return false;
      std::lock_guard<std::mutex> lock(gMidiState.mutex);
      if (gMidiState.deviceNames.count(device) != 0)
         return false;
      for (const auto& kv : gMidiState.values)
      {
         const MidiKey& k = kv.first;
         if (k.channel != channel || k.isNote != isNote || (controller >= 0 && k.controller != controller))
            continue;
         if (gMidiState.deviceNames.count(k.device) == 0)
            continue;
         device = k.device;
         return true;
      }
      return false;
   }

   bool MidiPollLastTouched(MidiCCValue& outLast)
   {
      std::lock_guard<std::mutex> lock(gMidiState.mutex);
      if (!gMidiState.lastTouchedPending)
         return false;
      outLast = gMidiState.lastTouched;
      gMidiState.lastTouchedPending = false;
      return true;
   }

   unsigned int MidiNoteHitCount(MidiDeviceId device, int channel, int note)
   {
      MidiKey key{ device, channel, note, true };
      std::lock_guard<std::mutex> lock(gMidiState.mutex);
      auto it = gMidiState.noteHitCounts.find(key);
      return it == gMidiState.noteHitCounts.end() ? 0 : it->second;
   }

   bool MidiChannelLastNote(MidiDeviceId device, int channel, MidiLastNote& out)
   {
      std::lock_guard<std::mutex> lock(gMidiState.mutex);
      auto it = gMidiState.lastNotePerChannel.find(MidiDeviceChannelKey{ device, channel });
      if (it == gMidiState.lastNotePerChannel.end())
         return false;
      out = it->second;
      return true;
   }

   unsigned long long MidiNoteStreamPosition()
   {
      return gMidiNoteRing.write.load(std::memory_order_acquire);
   }

   int MidiReadNotesSince(unsigned long long& cursor, MidiNoteMessage* out, int maxCount)
   {
      const unsigned long long w = gMidiNoteRing.write.load(std::memory_order_acquire);
      // Fallen further behind than the ring is long (or a fresh cursor of 0
      // against a long-running stream): skip to the oldest entry still intact
      // rather than reading slots the producer has already recycled.
      if (cursor + kMidiNoteRingCapacity < w)
         cursor = w - kMidiNoteRingCapacity;
      if (cursor > w)
         cursor = w; // ring was reset under us (MidiStop/MidiStart)

      int n = 0;
      while (cursor < w && n < maxCount)
      {
         out[n++] = gMidiNoteRing.entries[cursor % kMidiNoteRingCapacity];
         cursor++;
      }
      return n;
   }

   bool MidiClockIsPresent()
   {
      std::lock_guard<std::mutex> lock(gMidiClockState.mutex);
      if (gMidiClockState.pulseTimes.empty())
         return false;
      const auto now = std::chrono::steady_clock::now();
      const double secondsSinceLastPulse =
         std::chrono::duration<double>(now - gMidiClockState.lastPulseTime).count();
      return secondsSinceLastPulse < kMidiClockTimeoutSeconds;
   }

   float MidiClockBpm()
   {
      std::lock_guard<std::mutex> lock(gMidiClockState.mutex);
      if (gMidiClockState.pulseTimes.size() < 2)
         return 0.0f;
      const double totalSeconds =
         std::chrono::duration<double>(gMidiClockState.pulseTimes.back() - gMidiClockState.pulseTimes.front()).count();
      if (totalSeconds <= 0.0)
         return 0.0f;
      const size_t intervals = gMidiClockState.pulseTimes.size() - 1;
      const double secondsPerPulse = totalSeconds / (double)intervals;
      return (float)(60.0 / (24.0 * secondsPerPulse));
   }

   void MidiInjectBytes(const unsigned char* data, size_t len, MidiDeviceId device)
   {
      if (!data || len == 0)
         return;
      if (data[0] >= 0xF8)
         HandleMidiRealtimeByte(data[0]);
      else
         HandleMidiBytes(data, len, device);
   }

   // ---- audio plugin hosting (Audio Units) ---------------------------------
   // See Platform.h's plugin section for the contract. Every Objective-C
   // object involved is confined below this line; the only function here that
   // the audio thread ever calls is PluginRender, and it does nothing but
   // invoke a block cached on the main thread.

   namespace
   {
      std::string FourCCToString(OSType code)
      {
         const char chars[5] = { (char)((code >> 24) & 0xFF), (char)((code >> 16) & 0xFF),
                                 (char)((code >> 8) & 0xFF), (char)(code & 0xFF), '\0' };
         return std::string(chars);
      }

      OSType StringToFourCC(const std::string& s)
      {
         if (s.size() != 4)
            return 0;
         return ((OSType)(unsigned char)s[0] << 24) | ((OSType)(unsigned char)s[1] << 16) |
                ((OSType)(unsigned char)s[2] << 8) | (OSType)(unsigned char)s[3];
      }

      std::string MakeAuIdentifier(const AudioComponentDescription& d)
      {
         return "au:" + FourCCToString(d.componentType) + ":" + FourCCToString(d.componentSubType) +
                ":" + FourCCToString(d.componentManufacturer);
      }

      // "au:aufx:dely:appl" -> the component description it names. Returns
      // false for anything that isn't exactly four colon-separated fields with
      // four-character codes, which is what a patch written by a future
      // (vst3) build would look like to this build.
      bool ParseAuIdentifier(const std::string& id, AudioComponentDescription& out)
      {
         std::vector<std::string> parts;
         size_t start = 0;
         while (true)
         {
            const size_t sep = id.find(':', start);
            parts.push_back(id.substr(start, sep == std::string::npos ? std::string::npos : sep - start));
            if (sep == std::string::npos)
               break;
            start = sep + 1;
         }
         if (parts.size() != 4 || parts[0] != "au")
            return false;
         out = AudioComponentDescription {};
         out.componentType = StringToFourCC(parts[1]);
         out.componentSubType = StringToFourCC(parts[2]);
         out.componentManufacturer = StringToFourCC(parts[3]);
         if (out.componentType == 0 || out.componentSubType == 0 || out.componentManufacturer == 0)
            return false;
         return true;
      }

      // Effects, music effects, and instruments - the three component types
      // AudioPluginNode can host now that it has a note input pin. See
      // EnumerateAudioUnits' doc comment in Platform.h.
      bool IsHostablePluginType(OSType type)
      {
         return type == kAudioUnitType_Effect || type == kAudioUnitType_MusicEffect ||
                type == kAudioUnitType_MusicDevice;
      }

      bool ComponentTypeAcceptsNotes(OSType type)
      {
         return type == kAudioUnitType_MusicEffect || type == kAudioUnitType_MusicDevice;
      }

      // AVAudioUnitComponent.name is usually "Manufacturer: Plugin"; the
      // manufacturer is already its own column in the panel, so strip it
      // rather than printing it twice on every row.
      std::string StripManufacturerPrefix(const std::string& name, const std::string& manufacturer)
      {
         const std::string prefix = manufacturer + ": ";
         if (!manufacturer.empty() && name.rfind(prefix, 0) == 0)
            return name.substr(prefix.size());
         return name;
      }

      constexpr int kPluginMaxChannels = 8;
   }

   struct PluginHandle;

   // Process-wide count of open plugin editor windows, kept in lockstep with
   // every PluginHandle's editorOpen flag (see SetPluginEditorOpen below) so
   // AnyPluginEditorOpen() is a cheap atomic read rather than a walk over
   // every handle.
   std::atomic<int> gOpenPluginEditorCount { 0 };

   // The single place editorOpen is ever written. Keeps gOpenPluginEditorCount
   // accurate no matter which of the several call sites (open, soft-close,
   // user closing the window) flips the flag.
   void SetPluginEditorOpen(PluginHandle* h, bool open);
}

#include "PluginHandleInternal.h"

namespace Platform
{

   void SetPluginEditorOpen(PluginHandle* h, bool open)
   {
      bool was = h->editorOpen.exchange(open, std::memory_order_acq_rel);
      if (was == open)
         return;
      if (open)
         gOpenPluginEditorCount.fetch_add(1, std::memory_order_relaxed);
      else
         gOpenPluginEditorCount.fetch_sub(1, std::memory_order_relaxed);
   }
}

@implementation InfinitePluginEditorDelegate
// User clicked the window's own close button. Treated the same as the node's
// "close" toggle (PluginCloseEditor): the window/controller are cached, not
// torn down, so reopening shows the plugin's real editor again rather than
// re-requesting a view controller a second time. Real teardown only happens
// in PluginDestroy.
- (void)windowWillClose:(NSNotification*)notification
{
   (void)notification;
   Platform::PluginHandle* h = (Platform::PluginHandle*)self.handle;
   if (h == nullptr)
      return;
   Platform::SetPluginEditorOpen(h, false);
}

// Distinguishes the user dragging the window's own resize handle from the
// programmatic resize PresentEditorWindow's size observer performs once the
// remote view's real size arrives.
- (void)windowDidResize:(NSNotification*)notification
{
   (void)notification;
   Platform::PluginHandle* h = (Platform::PluginHandle*)self.handle;
   if (h == nullptr || h->programmaticResize)
      return;
   h->editorUserResized = true;
}
@end

namespace Platform
{
   void EnumerateAudioUnits(std::vector<PluginDesc>& out)
   {
      out.clear();
      @autoreleasepool
      {
         // A zeroed description is the documented wildcard: every installed
         // component, v2 and v3 alike, in one registry query. There is no
         // directory walk here at all, which is why PluginScanner has no
         // folder list.
         AudioComponentDescription wildcard = {};
         AVAudioUnitComponentManager* manager = [AVAudioUnitComponentManager sharedAudioUnitComponentManager];
         NSArray<AVAudioUnitComponent*>* components = [manager componentsMatchingDescription:wildcard];

         for (AVAudioUnitComponent* component in components)
         {
            const AudioComponentDescription d = component.audioComponentDescription;
            if (!IsHostablePluginType(d.componentType))
               continue;

            PluginDesc desc;
            desc.format = "au";
            desc.manufacturer = component.manufacturerName != nil
                                   ? std::string([component.manufacturerName UTF8String])
                                   : std::string();
            const std::string rawName = component.name != nil ? std::string([component.name UTF8String])
                                                              : std::string();
            desc.name = StripManufacturerPrefix(rawName, desc.manufacturer);
            desc.identifier = MakeAuIdentifier(d);
            desc.acceptsNotes = ComponentTypeAcceptsNotes(d.componentType);
            if (desc.name.empty() || desc.identifier.empty())
               continue;
            out.push_back(std::move(desc));
         }
      }
   }

   bool DescribeAudioUnitBundle(const std::string& bundlePath, std::vector<PluginDesc>& out)
   {
      out.clear();
      @autoreleasepool
      {
         NSString* path = [NSString stringWithUTF8String:bundlePath.c_str()];
         NSBundle* bundle = [NSBundle bundleWithPath:path];
         if (bundle == nil)
            return false;
         // An audio component bundle declares its components in Info.plist
         // under AudioComponents, one dictionary each with type/subtype/manu
         // as four-character strings. This is the only way to identify a
         // dropped .component that the registry hasn't picked up yet.
         id components = [bundle objectForInfoDictionaryKey:@"AudioComponents"];
         if (![components isKindOfClass:[NSArray class]])
            return false;

         for (id entry in (NSArray*)components)
         {
            if (![entry isKindOfClass:[NSDictionary class]])
               continue;
            NSDictionary* dict = (NSDictionary*)entry;
            NSString* type = dict[@"type"];
            NSString* subtype = dict[@"subtype"];
            NSString* manu = dict[@"manufacturer"];
            if (![type isKindOfClass:[NSString class]] || ![subtype isKindOfClass:[NSString class]] ||
                ![manu isKindOfClass:[NSString class]])
               continue;

            AudioComponentDescription d = {};
            d.componentType = StringToFourCC(std::string([type UTF8String]));
            d.componentSubType = StringToFourCC(std::string([subtype UTF8String]));
            d.componentManufacturer = StringToFourCC(std::string([manu UTF8String]));
            if (!IsHostablePluginType(d.componentType))
               continue;

            PluginDesc desc;
            desc.format = "au";
            desc.identifier = MakeAuIdentifier(d);
            desc.acceptsNotes = ComponentTypeAcceptsNotes(d.componentType);
            NSString* name = dict[@"name"];
            const std::string rawName = [name isKindOfClass:[NSString class]]
                                           ? std::string([name UTF8String])
                                           : std::string();
            // Info.plist's "name" is also "Manufacturer: Plugin" by
            // convention, but with no separate manufacturer key to strip with,
            // so split on the colon here instead.
            const size_t colon = rawName.find(": ");
            if (colon != std::string::npos)
            {
               desc.manufacturer = rawName.substr(0, colon);
               desc.name = rawName.substr(colon + 2);
            }
            else
            {
               desc.name = rawName;
            }
            if (desc.name.empty())
               desc.name = FourCCToString(d.componentSubType);
            out.push_back(std::move(desc));
         }
      }
      return !out.empty();
   }

#if !INFINITE_ENABLE_VST3
   void EnumerateVST3Plugins(const std::vector<std::string>& folders, std::vector<PluginDesc>& out)
   {
      (void)folders;
      (void)out;
   }

   bool DescribeVST3Bundle(const std::string& bundlePath, std::vector<PluginDesc>& out)
   {
      (void)bundlePath;
      (void)out;
      return false;
   }

   void CacheVST3BundlePath(const std::string& identifier, const std::string& bundlePath)
   {
      (void)identifier;
      (void)bundlePath;
   }

   void SetVST3SearchFolders(const std::vector<std::string>& folders)
   {
      (void)folders;
   }

   std::vector<std::string> VST3Blocklist()
   {
      return {};
   }

   void ClearVST3Blocklist()
   {
   }

   bool VST3ScanInProcess()
   {
      return false;
   }

   void SetVST3ScanInProcess(bool inProcess)
   {
      (void)inProcess;
   }

   bool VST3ScanFellBack()
   {
      return false;
   }

   std::vector<std::string> VST3ScanFailures()
   {
      return {};
   }

   std::vector<std::string> UnsupportedPluginsSeen()
   {
      return {};
   }
#endif

   std::string ExecutablePath()
   {
      uint32_t size = 0;
      _NSGetExecutablePath(nullptr, &size); // sets size to what's needed
      std::string buf(size, '\0');
      if (_NSGetExecutablePath(&buf[0], &size) != 0)
         return std::string();
      buf.resize(strlen(buf.c_str()));
      return buf;
   }

   std::string ScannerExecutablePath()
   {
      std::string exe = ExecutablePath();
      if (exe.empty())
         return std::string();
      std::filesystem::path p(exe);
      std::filesystem::path scanner = p.parent_path() / "infinite-vst3-scanner";
      if (std::filesystem::exists(scanner))
         return scanner.string();
      std::filesystem::path helper = p.parent_path().parent_path() / "Helpers" / "infinite-vst3-scanner";
      if (std::filesystem::exists(helper))
         return helper.string();
      return std::string();
   }

   void SuppressAppUIForHeadlessProcess()
   {
      @autoreleasepool
      {
         [NSApplication sharedApplication];
         [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
      }
   }

   void AllowPluginEngineWindows()
   {
      @autoreleasepool
      {
         [NSApplication sharedApplication];
         if (NSApp.activationPolicy != NSApplicationActivationPolicyAccessory)
            [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
         [NSApp activateIgnoringOtherApps:YES];
      }
   }

   void AttachConsoleForHeadless()
   {
   }

   PluginHandle* PluginCreate(const PluginDesc& desc, double sampleRate, int maxBlockFrames)
   {
      PluginCrashGuard::Scope crashScope(desc.identifier.c_str());
      if (desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         return PluginVST3Create(desc, sampleRate, maxBlockFrames);
#else
         PluginHandle* h = new PluginHandle();
         h->desc = desc;
         h->state = PluginLoadState::Failed;
         h->loadError = "VST3 plugins are disabled in this build";
         h->arrived.store(true, std::memory_order_release);
         return h;
#endif
      }

      PluginHandle* h = new PluginHandle();
      h->desc = desc;
      h->sampleRate = sampleRate;
      h->maxBlockFrames = maxBlockFrames > 0 ? maxBlockFrames : 512;

      AudioComponentDescription cd = {};
      if (desc.format != "au" || !ParseAuIdentifier(desc.identifier, cd))
      {
         h->state = PluginLoadState::Failed;
         h->loadError = "unsupported plugin format: " + desc.format;
         h->arrived.store(true, std::memory_order_release);
         return h;
      }

      AudioComponent comp = AudioComponentFindNext(nullptr, &cd);
      if (comp == nullptr)
      {
         h->state = PluginLoadState::Failed;
         h->loadError = "Audio Unit not found on system: " + desc.identifier;
         h->arrived.store(true, std::memory_order_release);
         return h;
      }

      // Synchronous AUv3 init, deliberately not the completion-handler async
      // variant (instantiateWithComponentDescription:options:completionHandler:).
      // That API is documented to run its handler "on an arbitrary queue" -
      // in practice that means some of the plugin's own factory/init code can
      // run off whatever thread called us, same class of bug as the VST3
      // background-dispatch fix above. Seen live: Native Instruments' Qt-based
      // plugins (Massive X, and presumably Pigments) hit a
      // dispatch_assert_queue trap because Qt's Cocoa integration requires
      // main-thread init and this async path didn't guarantee it. The
      // synchronous initializer runs entirely on the calling thread (this is
      // called from the main thread via AudioPluginNode::PluginCreate), which
      // is what a spec-compliant host needs here. This does mean the call
      // briefly blocks the caller instead of returning Pending immediately -
      // same real tradeoff as every other compliant AU/VST3 host makes.
      NSError* error = nil;
      // A plugin that crashed the app before runs in the system's AU hosting
      // service instead (desc.outOfProcess, see PluginCrashGuard): slower per
      // block, but its next crash is the service's, not ours.
      const AudioComponentInstantiationOptions options =
         desc.outOfProcess ? kAudioComponentInstantiation_LoadOutOfProcess : 0;
      AUAudioUnit* au = [[AUAudioUnit alloc] initWithComponentDescription:cd options:options error:&error];
      {
         std::lock_guard<std::mutex> lock(h->arrivalMutex);
         h->arrivedUnit = au;
         h->arrivedError = error;
         h->arrived.store(true, std::memory_order_release);
      }

      return h;
   }

   namespace
   {
      bool PluginConfigure(PluginHandle* h, std::string& outError)
      {
         if (h == nullptr || h->unit == nil)
         {
            outError = "no plugin instance";
            return false;
         }

         @autoreleasepool
         {
            AUAudioUnit* au = h->unit;
            if (h->resourcesAllocated)
            {
               [au deallocateRenderResources];
               h->resourcesAllocated = false;
            }

            const double rate = h->sampleRate > 0.0 ? h->sampleRate : 48000.0;
            const int frames = std::min(std::max(h->maxBlockFrames, 1), 4096);

            // Try stereo, fall back to mono: plenty of effects are mono-only,
            // and a rejected format is a normal outcome, not an error.
            int negotiatedIn = 0;
            int negotiatedOut = 0;
            for (int channels = 2; channels >= 1 && negotiatedOut == 0; channels--)
            {
               AVAudioFormat* format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:rate
                                                                                       channels:(AVAudioChannelCount)channels];
               if (format == nil)
                  continue;

               NSError* busError = nil;
               bool ok = true;
               if (au.inputBusses.count > 0)
               {
                  AUAudioUnitBus* inBus = [au.inputBusses objectAtIndexedSubscript:0];
                  ok = [inBus setFormat:format error:&busError];
                  if (ok)
                  {
                     inBus.enabled = YES;
                     negotiatedIn = channels;
                  }
               }
               if (ok && au.outputBusses.count > 0)
               {
                  AUAudioUnitBus* outBus = [au.outputBusses objectAtIndexedSubscript:0];
                  ok = [outBus setFormat:format error:&busError];
                  if (ok)
                  {
                     outBus.enabled = YES;
                     negotiatedOut = channels;
                  }
               }
               if (!ok)
                  negotiatedIn = 0;
            }

            if (negotiatedOut == 0)
            {
               outError = "plugin rejected both stereo and mono float formats";
               return false;
            }
            h->pluginInChannels = negotiatedIn;
            h->pluginOutChannels = negotiatedOut;

            // Sidechain bus. Left exactly as the AU has it unless the host
            // asked for it (or has to turn it back off): its format is only
            // set, and the bus only enabled, while a cable feeds it.
            h->sidechainChannels = 0;
            if (negotiatedIn > 0 && au.inputBusses.count > 1)
            {
               AUAudioUnitBus* scBus = [au.inputBusses objectAtIndexedSubscript:1];
               h->sidechainChannels = std::min(std::max((int)scBus.format.channelCount, 1), 2);
               bool on = false;
               if (h->sidechainWanted)
               {
                  for (int channels = 2; channels >= 1 && !on; channels--)
                  {
                     AVAudioFormat* format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:rate
                                                                                             channels:(AVAudioChannelCount)channels];
                     if (format != nil && [scBus setFormat:format error:nil])
                     {
                        h->sidechainChannels = channels;
                        on = true;
                     }
                  }
               }
               if (on || h->sidechainActive)
                  scBus.enabled = on ? YES : NO;
               h->sidechainActive = on;
            }
            else
               h->sidechainActive = false;

            au.maximumFramesToRender = (AUAudioFrameCount)frames;

            // The host clock, read from h->transport (PluginRender copies it
            // in before each render). Installed before allocateRenderResources,
            // where an AU looks for them. No Objective-C, no allocation inside:
            // the AU calls these on the render thread.
            PluginHandle* hp = h;
            au.musicalContextBlock = ^BOOL(double* currentTempo, double* timeSignatureNumerator,
                                           NSInteger* timeSignatureDenominator, double* currentBeatPosition,
                                           NSInteger* sampleOffsetToNextBeat, double* currentMeasureDownbeatPosition) {
               const PluginTransport& t = hp->transport;
               const double tempo = t.tempo > 0.0 ? t.tempo : 120.0;
               if (currentTempo != nullptr)
                  *currentTempo = tempo;
               if (timeSignatureNumerator != nullptr)
                  *timeSignatureNumerator = (double)t.timeSigNumerator;
               if (timeSignatureDenominator != nullptr)
                  *timeSignatureDenominator = (NSInteger)t.timeSigDenominator;
               if (currentBeatPosition != nullptr)
                  *currentBeatPosition = t.beats;
               if (sampleOffsetToNextBeat != nullptr)
               {
                  const double toNext = std::ceil(t.beats) - t.beats;
                  const double sr = hp->sampleRate > 0.0 ? hp->sampleRate : 48000.0;
                  *sampleOffsetToNextBeat = (NSInteger)std::lround(toNext * 60.0 / tempo * sr);
               }
               if (currentMeasureDownbeatPosition != nullptr)
                  *currentMeasureDownbeatPosition = t.barStartBeats;
               return YES;
            };
            au.transportStateBlock = ^BOOL(AUHostTransportStateFlags* transportStateFlags,
                                           double* currentSamplePosition, double* cycleStartBeatPosition,
                                           double* cycleEndBeatPosition) {
               const PluginTransport& t = hp->transport;
               const bool cycling = t.loopActive && t.loopEndBeats > t.loopStartBeats;
               if (transportStateFlags != nullptr)
               {
                  AUHostTransportStateFlags f = 0;
                  if (hp->transportStateChanged)
                     f |= AUHostTransportStateChanged;
                  if (t.playing)
                     f |= AUHostTransportStateMoving;
                  if (cycling)
                     f |= AUHostTransportStateCycling;
                  *transportStateFlags = f;
               }
               if (currentSamplePosition != nullptr)
               {
                  const double tempo = t.tempo > 0.0 ? t.tempo : 120.0;
                  const double sr = hp->sampleRate > 0.0 ? hp->sampleRate : 48000.0;
                  *currentSamplePosition = t.beats * 60.0 / tempo * sr;
               }
               if (cycleStartBeatPosition != nullptr)
                  *cycleStartBeatPosition = cycling ? t.loopStartBeats : 0.0;
               if (cycleEndBeatPosition != nullptr)
                  *cycleEndBeatPosition = cycling ? t.loopEndBeats : 0.0;
               return YES;
            };

            NSError* allocError = nil;
            if (![au allocateRenderResourcesAndReturnError:&allocError])
            {
               outError = allocError != nil ? std::string([[allocError localizedDescription] UTF8String])
                                            : std::string("allocateRenderResources failed");
               return false;
            }
            h->resourcesAllocated = true;

            // au.latency is a NSTimeInterval in seconds; the topology builder's
            // PDC pass wants samples at this plugin's negotiated rate. Read
            // here, not lazily from an accessor, since `rate` (the fallback-
            // adjusted rate actually negotiated above) is only in scope in
            // this function - Platform::PluginLatencySamples() just returns
            // the cached value.
            h->latencySamples = (int)std::lround(au.latency * rate);

            // Cached once, here, on the main thread. ProcessBlock calls the
            // block; it never messages the AUAudioUnit.
            h->renderBlockStrong = au.renderBlock;
            h->renderBlockRaw = (__bridge void*)h->renderBlockStrong;

            // Same, for MIDI scheduling - nil for a plugin that publishes none
            // (see PluginScheduleMIDIEvent).
            h->scheduleMIDIEventBlockStrong = au.scheduleMIDIEventBlock;
            h->scheduleMIDIEventBlockRaw = (__bridge void*)h->scheduleMIDIEventBlockStrong;

            // Fixed-capacity render scratch, allocated here so the render path
            // never does. mBuffers is a trailing array, hence the manual size.
            if (h->outAbl == nullptr)
            {
               const size_t bytes = sizeof(AudioBufferList) + sizeof(::AudioBuffer) * (kPluginMaxChannels - 1);
               h->outAbl = (AudioBufferList*)std::calloc(1, bytes);
            }
            h->inScratch.assign((size_t)kPluginMaxChannels * (size_t)frames, 0.0f);
            h->outScratch.assign((size_t)kPluginMaxChannels * (size_t)frames, 0.0f);
            h->sidechainScratch.assign(h->sidechainActive ? (size_t)kPluginMaxChannels * (size_t)frames : 0, 0.0f);
            h->renderSampleTime = 0.0;

            if (h->learnToken == nullptr && au.parameterTree != nil)
            {
               PluginHandle* raw = h;
               h->learnToken = [au.parameterTree
                  tokenByAddingParameterObserver:^(AUParameterAddress address, AUValue value) {
                     (void)value;
                     if (!raw->learning.load(std::memory_order_relaxed))
                        return;
                     raw->learnedAddress.store((unsigned long long)address, std::memory_order_relaxed);
                     raw->learnedValid.store(true, std::memory_order_release);
                  }];
            }
         }

         return true;
      }
   }

   static const int kPluginDeadAfterFailedRenders = 24;

   PluginLoadState PluginPoll(PluginHandle* h, std::string& outError)
   {
      PluginCrashGuard::Scope crashScope(h != nullptr ? h->desc.identifier.c_str() : nullptr);
      if (h == nullptr)
      {
         outError = "null plugin handle";
         return PluginLoadState::Failed;
      }

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         return PluginVST3Poll(h, outError);
#else
         outError = "VST3 plugins disabled";
         return PluginLoadState::Failed;
#endif
      }

      // An out-of-process AU whose host process died: every render since has
      // failed (about a quarter second of blocks is not a glitch).
      if (h->state == PluginLoadState::Ready && h->desc.outOfProcess &&
          h->renderFailures.load(std::memory_order_relaxed) > kPluginDeadAfterFailedRenders)
      {
         h->state = PluginLoadState::Failed;
         h->loadError = "it crashed again, this time in its own process, so Infinite kept running";
      }
      if (h->state != PluginLoadState::Pending)
      {
         outError = h->loadError;
         return h->state;
      }
      if (!h->arrived.load(std::memory_order_acquire))
         return PluginLoadState::Pending;

      AUAudioUnit* au = nil;
      NSError* error = nil;
      {
         std::lock_guard<std::mutex> lock(h->arrivalMutex);
         au = h->arrivedUnit;
         error = h->arrivedError;
         h->arrivedUnit = nil;
         h->arrivedError = nil;
      }

      if (au == nil)
      {
         h->state = PluginLoadState::Failed;
         if (h->loadError.empty())
         {
            h->loadError = error != nil ? std::string([[error localizedDescription] UTF8String])
                                        : std::string("plugin failed to instantiate");
         }
         outError = h->loadError;
         return h->state;
      }

      h->unit = au;
      std::string configError;
      if (!PluginConfigure(h, configError))
      {
         h->state = PluginLoadState::Failed;
         h->loadError = configError;
         outError = configError;
         return h->state;
      }

      h->state = PluginLoadState::Ready;
      outError.clear();
      return h->state;
   }

   bool PluginPrepare(PluginHandle* h, double sampleRate, int maxBlockFrames, std::string& outError)
   {
      PluginCrashGuard::Scope crashScope(h != nullptr ? h->desc.identifier.c_str() : nullptr);
      if (h == nullptr)
      {
         outError = "null plugin handle";
         return false;
      }

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         return PluginVST3Prepare(h, sampleRate, maxBlockFrames, outError);
#else
         outError = "VST3 plugins disabled";
         return false;
#endif
      }

      if (h->state != PluginLoadState::Ready)
      {
         outError = "plugin not ready";
         return false;
      }
      const int frames = maxBlockFrames > 0 ? maxBlockFrames : h->maxBlockFrames;
      if (sampleRate <= 0.0)
         return true; // no device yet - keep whatever we configured with
      if (std::abs(sampleRate - h->sampleRate) < 1e-6 && frames == h->maxBlockFrames && h->resourcesAllocated &&
          h->sidechainWanted == h->sidechainActive)
         return true;

      h->sampleRate = sampleRate;
      h->maxBlockFrames = frames;
      if (!PluginConfigure(h, outError))
      {
         h->state = PluginLoadState::Failed;
         h->loadError = outError;
         return false;
      }
      return true;
   }

   PluginDesc PluginDescriptionOf(PluginHandle* h)
   {
      return h != nullptr ? h->desc : PluginDesc();
   }

   int PluginLatencySamples(PluginHandle* h)
   {
      if (h == nullptr)
         return 0;
#if INFINITE_ENABLE_VST3
      if (h->desc.format == "vst3")
         return PluginVST3LatencySamples(h);
#endif
      // Main thread, once a frame via PollAudioLatencyChanges. An AU that
      // changes mode after prepare (Pro-Q's linear phase) only updates
      // au.latency, so re-read it rather than trusting the prepare-time value.
      if (h->resourcesAllocated && h->unit != nil && h->sampleRate > 0.0)
         h->latencySamples = (int)std::lround(h->unit.latency * h->sampleRate);
      return h->latencySamples;
   }

   int PluginSidechainChannels(PluginHandle* h)
   {
      if (h == nullptr)
         return 0;
#if INFINITE_ENABLE_VST3
      if (h->desc.format == "vst3")
         return PluginVST3SidechainChannels(h);
#endif
      return h->sidechainChannels;
   }

   void PluginSetSidechainEnabled(PluginHandle* h, bool enabled)
   {
      if (h == nullptr)
         return;
#if INFINITE_ENABLE_VST3
      if (h->desc.format == "vst3")
      {
         PluginVST3SetSidechainEnabled(h, enabled);
         return;
      }
#endif
      h->sidechainWanted = enabled && h->sidechainChannels > 0;
   }

   void PluginDestroy(PluginHandle* h)
   {
      if (h == nullptr)
         return;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         PluginVST3Destroy(h);
#else
         delete h;
#endif
         return;
      }

      // Real teardown of the editor window/controller/observer. PluginCloseEditor
      // only hides the window (it is cached across open/close - see its
      // comment), so this handle's last use has to release it for real.
      if (h->editorSizeObserver != nil)
      {
         [[NSNotificationCenter defaultCenter] removeObserver:h->editorSizeObserver];
         h->editorSizeObserver = nil;
      }
      if (h->editorWindow != nil)
      {
         NSWindow* window = h->editorWindow;
         // Clearing the delegate first: -close fires windowWillClose, which
         // would otherwise re-enter this handle's fields while we are tearing
         // them down.
         window.delegate = nil;
         h->editorDelegate = nil;
         h->editorWindow = nil;
         h->editorController = nil;
         SetPluginEditorOpen(h, false);
         [window close];
      }

      // Main thread, so a bounded spin is legal (and this is the only place
      // the audio thread's use of the handle is actually fenced off - the
      // node has already unpublished the pointer by the time this runs, so
      // the wait is for a render that started before that store).
      for (int spins = 0; spins < 100000 && h->inRender.load(std::memory_order_acquire); spins++)
      {
      }

      @autoreleasepool
      {
         if (h->unit != nil)
         {
            if (h->learnToken != nullptr && h->unit.parameterTree != nil)
               [h->unit.parameterTree removeParameterObserver:h->learnToken];
            if (h->resourcesAllocated)
               [h->unit deallocateRenderResources];
            // They capture this handle, which is deleted below.
            h->unit.musicalContextBlock = nil;
            h->unit.transportStateBlock = nil;
         }
      }
      h->learnToken = nullptr;
      h->renderBlockRaw = nullptr;
      h->renderBlockStrong = nil;
      h->scheduleMIDIEventBlockStrong = nil;
      h->scheduleMIDIEventBlockRaw = nullptr;
      h->unit = nil;
      h->arrivedUnit = nil;
      h->arrivedError = nil;
      if (h->outAbl != nullptr)
      {
         std::free(h->outAbl);
         h->outAbl = nullptr;
      }
      delete h;
   }

   void PluginRender(PluginHandle* h, const float* const* in, int inChannels,
                     float* const* out, int outChannels, int numFrames,
                     const PluginTransport* transport,
                     const float* const* sidechain, int sidechainChannels)
   {
      PluginCrashGuard::Scope crashScope(h != nullptr ? h->desc.identifier.c_str() : nullptr);
      if (h == nullptr)
         return;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         PluginVST3Render(h, in, inChannels, out, outChannels, numFrames, transport, sidechain, sidechainChannels);
#else
         (void)transport;
         (void)sidechain;
         (void)sidechainChannels;
#endif
         return;
      }

      // The AU's musicalContextBlock/transportStateBlock read this back
      // during the render call below. "Changed" is play/stop, the edge
      // AUHostTransportStateChanged exists for.
      h->transport = transport != nullptr ? *transport : PluginTransport();
      h->transportStateChanged = (h->transport.playing != h->transportWasPlaying);
      h->transportWasPlaying = h->transport.playing;

      // Everything below is on the real-time thread: no Objective-C message
      // send, no ARC traffic, no allocation, no lock. The two blocks involved
      // are a cached one (bridged back as __unsafe_unretained, which ARC does
      // not retain) and a stack literal (which is not copied, because
      // AURenderBlock's pullInputBlock parameter is not a __strong parameter).
      if (h->renderBlockRaw == nullptr || out == nullptr || numFrames <= 0)
         return;

      h->inRender.store(true, std::memory_order_release);

      const int pluginOut = h->pluginOutChannels;
      const int pluginIn = h->pluginInChannels;
      const int frames = numFrames > h->maxBlockFrames ? h->maxBlockFrames : numFrames;
      AudioBufferList* abl = h->outAbl;
      if (abl == nullptr || pluginOut <= 0)
      {
         h->inRender.store(false, std::memory_order_release);
         return;
      }

      // Point the plugin's output buffers straight at the caller's channels
      // when the counts agree; otherwise render into scratch and fan out
      // afterwards (a mono effect feeding a stereo chain).
      const bool direct = (pluginOut == outChannels);
      float* outScratchBase = h->outScratch.empty() ? nullptr : h->outScratch.data();
      if (!direct && outScratchBase == nullptr)
      {
         h->inRender.store(false, std::memory_order_release);
         return;
      }

      abl->mNumberBuffers = (UInt32)pluginOut;
      for (int ch = 0; ch < pluginOut; ch++)
      {
         abl->mBuffers[ch].mNumberChannels = 1;
         abl->mBuffers[ch].mDataByteSize = (UInt32)(frames * (int)sizeof(float));
         abl->mBuffers[ch].mData = direct ? (void*)out[ch]
                                          : (void*)(outScratchBase + (size_t)ch * (size_t)h->maxBlockFrames);
      }

      float* inScratchBase = h->inScratch.empty() ? nullptr : h->inScratch.data();
      float* sidechainScratchBase = h->sidechainScratch.empty() ? nullptr : h->sidechainScratch.data();
      const int maxFrames = h->maxBlockFrames;

      // Stack block, and __unsafe_unretained on purpose: assigning a block
      // literal to a __strong variable makes ARC emit Block_copy, which is a
      // malloc - on the render thread. An unretained local keeps it on the
      // stack, which is exactly why AURenderBlock's pullInputBlock parameter
      // is designed to be handed a stack block.
      __unsafe_unretained AURenderPullInputBlock pull = ^AUAudioUnitStatus(AudioUnitRenderActionFlags* flags,
                                                        const AudioTimeStamp* timestamp,
                                                        AUAudioFrameCount frameCount, NSInteger bus,
                                                        AudioBufferList* inputData) {
         (void)flags;
         (void)timestamp;
         if (inputData == nullptr)
            return noErr;
         const int n = (int)frameCount;
         // Bus 1 is the sidechain; every other bus reads the main input.
         const bool isSidechain = (bus == 1);
         const float* const* busIn = isSidechain ? sidechain : in;
         const int busInChannels = isSidechain ? sidechainChannels : inChannels;
         float* scratchBase = isSidechain ? sidechainScratchBase : inScratchBase;
         for (UInt32 i = 0; i < inputData->mNumberBuffers; i++)
         {
            float* dst = (float*)inputData->mBuffers[i].mData;
            if (dst == nullptr)
            {
               // The AU handed us an empty buffer to fill in - point it at our
               // own pre-allocated scratch, as the pull-block contract allows.
               if (scratchBase == nullptr || (int)i >= kPluginMaxChannels)
                  return kAudioUnitErr_InvalidParameter;
               dst = scratchBase + (size_t)i * (size_t)maxFrames;
               inputData->mBuffers[i].mData = dst;
               inputData->mBuffers[i].mDataByteSize = (UInt32)(n * (int)sizeof(float));
            }
            // Fewer upstream channels than the plugin wants: repeat the last
            // one (mono source into a stereo effect), rather than leaving a
            // silent right channel.
            const float* src = (busIn != nullptr && busInChannels > 0)
                                  ? busIn[(int)i < busInChannels ? (int)i : busInChannels - 1]
                                  : nullptr;
            if (src != nullptr)
               std::memcpy(dst, src, (size_t)n * sizeof(float));
            else
               std::memset(dst, 0, (size_t)n * sizeof(float));
         }
         return noErr;
      };

      AudioUnitRenderActionFlags flags = 0;
      AudioTimeStamp timestamp = {};
      timestamp.mFlags = kAudioTimeStampSampleTimeValid;
      timestamp.mSampleTime = h->renderSampleTime;
      h->renderSampleTime += (double)frames;

      // An effect with no input bus (nothing negotiated) is pulled with no
      // input block at all, which is what the AU contract asks for.
      __unsafe_unretained AURenderPullInputBlock pullArg = nil;
      if (pluginIn > 0)
         pullArg = pull;

      __unsafe_unretained AURenderBlock render = (__bridge AURenderBlock)h->renderBlockRaw;
      const AUAudioUnitStatus status =
         render(&flags, &timestamp, (AUAudioFrameCount)frames, 0, abl, pullArg);

      if (status != noErr)
      {
         for (int ch = 0; ch < outChannels; ch++)
            if (out[ch] != nullptr)
               std::memset(out[ch], 0, (size_t)frames * sizeof(float));
         if (h->renderFailures.load(std::memory_order_relaxed) < 1000000)
            h->renderFailures.fetch_add(1, std::memory_order_relaxed);
         h->inRender.store(false, std::memory_order_release);
         return;
      }
      h->renderFailures.store(0, std::memory_order_relaxed);

      if (!direct)
      {
         for (int ch = 0; ch < outChannels; ch++)
         {
            if (out[ch] == nullptr)
               continue;
            const int srcCh = ch < pluginOut ? ch : pluginOut - 1;
            std::memcpy(out[ch], outScratchBase + (size_t)srcCh * (size_t)maxFrames,
                        (size_t)frames * sizeof(float));
         }
      }
      else
      {
         // An AU is allowed to ignore the buffers we handed it and swap in its
         // own pointers; when it does, the result is in mData, not in out[].
         for (int ch = 0; ch < pluginOut; ch++)
         {
            float* produced = (float*)abl->mBuffers[ch].mData;
            if (produced != nullptr && produced != out[ch] && out[ch] != nullptr)
               std::memcpy(out[ch], produced, (size_t)frames * sizeof(float));
         }
      }

      // Any tail channels the plugin doesn't drive stay silent rather than
      // holding the previous block's contents.
      for (int ch = pluginOut; ch < outChannels; ch++)
         if (out[ch] != nullptr && !direct)
            std::memset(out[ch], 0, (size_t)frames * sizeof(float));

      h->inRender.store(false, std::memory_order_release);
   }

   bool PluginHostClockSeen(PluginHandle* h, PluginTransport& out)
   {
      if (h == nullptr)
         return false;
      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         return PluginVST3HostClockSeen(h, out);
#else
         return false;
#endif
      }
      @autoreleasepool
      {
         AUAudioUnit* au = h->unit;
         if (au == nil || au.musicalContextBlock == nil || au.transportStateBlock == nil)
            return false;
         double tempo = 0.0, num = 0.0, beat = 0.0, downbeat = 0.0;
         NSInteger den = 0, toNextBeat = 0;
         if (!au.musicalContextBlock(&tempo, &num, &den, &beat, &toNextBeat, &downbeat))
            return false;
         AUHostTransportStateFlags flags = 0;
         double samplePos = 0.0, cycleStart = 0.0, cycleEnd = 0.0;
         if (!au.transportStateBlock(&flags, &samplePos, &cycleStart, &cycleEnd))
            return false;
         out = PluginTransport();
         out.tempo = tempo;
         out.timeSigNumerator = (int)std::lround(num);
         out.timeSigDenominator = (int)den;
         out.beats = beat;
         out.barStartBeats = downbeat;
         out.playing = (flags & AUHostTransportStateMoving) != 0;
         out.loopActive = (flags & AUHostTransportStateCycling) != 0;
         out.loopStartBeats = cycleStart;
         out.loopEndBeats = cycleEnd;
         return true;
      }
   }

   void PluginScheduleMIDIEvent(PluginHandle* h, int frameOffset, const unsigned char* bytes, int byteCount)
   {
      if (h == nullptr)
         return;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         PluginVST3ScheduleMIDIEvent(h, frameOffset, bytes, byteCount);
#endif
         return;
      }

      if (h->scheduleMIDIEventBlockRaw == nullptr || bytes == nullptr || byteCount <= 0)
         return;
      __unsafe_unretained AUScheduleMIDIEventBlock schedule =
         (__bridge AUScheduleMIDIEventBlock)h->scheduleMIDIEventBlockRaw;
      const AUEventSampleTime sampleTime =
         AUEventSampleTimeImmediate + (AUEventSampleTime)std::max(0, frameOffset);
      schedule(sampleTime, 0, byteCount, bytes);
   }

   int PluginParameterCount(PluginHandle* h)
   {
      if (h == nullptr)
         return 0;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         return PluginVST3ParameterCount(h);
#else
         return 0;
#endif
      }

      if (h->unit == nil || h->unit.parameterTree == nil)
         return 0;
      return (int)h->unit.parameterTree.allParameters.count;
   }

   namespace
   {
      void FillParamInfo(AUParameter* p, PluginParamInfo& out)
      {
         out.address = (unsigned long long)p.address;
         out.displayName = p.displayName != nil ? std::string([p.displayName UTF8String]) : std::string();
         if (out.displayName.empty() && p.identifier != nil)
            out.displayName = std::string([p.identifier UTF8String]);
         out.minValue = (float)p.minValue;
         out.maxValue = (float)p.maxValue;
         out.defaultValue = (float)p.value;
         out.unit = p.unitName != nil ? std::string([p.unitName UTF8String]) : std::string();
         // A parameter whose range is degenerate would make a slider that
         // can't move and a divide-by-zero in the fill calc; widen it.
         if (!(out.maxValue > out.minValue))
            out.maxValue = out.minValue + 1.0f;
      }
   }

   bool PluginParameterInfo(PluginHandle* h, int index, PluginParamInfo& out)
   {
      if (h == nullptr)
         return false;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         return PluginVST3ParameterInfo(h, index, out);
#else
         return false;
#endif
      }

      if (h->unit == nil || h->unit.parameterTree == nil)
         return false;
      NSArray<AUParameter*>* all = h->unit.parameterTree.allParameters;
      if (index < 0 || index >= (int)all.count)
         return false;
      FillParamInfo(all[(NSUInteger)index], out);
      return true;
   }

   bool PluginParameterInfoByAddress(PluginHandle* h, unsigned long long address, PluginParamInfo& out)
   {
      if (h == nullptr)
         return false;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         return PluginVST3ParameterInfoByAddress(h, address, out);
#else
         return false;
#endif
      }

      if (h->unit == nil || h->unit.parameterTree == nil)
         return false;
      AUParameter* p = [h->unit.parameterTree parameterWithAddress:(AUParameterAddress)address];
      if (p == nil)
         return false;
      FillParamInfo(p, out);
      return true;
   }

   void PluginSetParameter(PluginHandle* h, unsigned long long address, float value)
   {
      if (h == nullptr)
         return;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         PluginVST3SetParameter(h, address, value);
#endif
         return;
      }

      if (h->unit == nil || h->unit.parameterTree == nil)
         return;
      AUParameter* p = [h->unit.parameterTree parameterWithAddress:(AUParameterAddress)address];
      if (p == nil)
         return;
      // Tagged with our own observer token so this write never comes back
      // through the learn observer as "the user touched a control".
      if (h->learnToken != nullptr)
         [p setValue:(AUValue)value originator:h->learnToken];
      else
         p.value = (AUValue)value;
   }

   bool PluginGetParameter(PluginHandle* h, unsigned long long address, float& outValue)
   {
      if (h == nullptr)
         return false;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         return PluginVST3GetParameter(h, address, outValue);
#else
         return false;
#endif
      }

      if (h->unit == nil || h->unit.parameterTree == nil)
         return false;
      AUParameter* p = [h->unit.parameterTree parameterWithAddress:(AUParameterAddress)address];
      if (p == nil)
         return false;
      outValue = (float)p.value;
      return true;
   }

   void PluginBeginLearn(PluginHandle* h)
   {
      if (h == nullptr)
         return;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         PluginVST3BeginLearn(h);
#endif
         return;
      }

      h->learnedValid.store(false, std::memory_order_relaxed);
      h->learning.store(true, std::memory_order_release);
   }

   void PluginEndLearn(PluginHandle* h)
   {
      if (h == nullptr)
         return;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         PluginVST3EndLearn(h);
#endif
         return;
      }

      h->learning.store(false, std::memory_order_release);
      h->learnedValid.store(false, std::memory_order_relaxed);
   }

   bool PluginPollLearned(PluginHandle* h, unsigned long long& outAddress)
   {
      if (h == nullptr)
         return false;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         return PluginVST3PollLearned(h, outAddress);
#else
         return false;
#endif
      }

      if (!h->learnedValid.load(std::memory_order_acquire))
         return false;
      outAddress = h->learnedAddress.load(std::memory_order_relaxed);
      h->learnedValid.store(false, std::memory_order_relaxed);
      return true;
   }

   namespace
   {
      // Shared tail of the editor-open path: wraps whatever view controller we
      // ended up with in an NSWindow. Main thread only.
      // True if `size` is usable as a window content size - the shared
      // rejection test for every candidate in the preference order below.
      bool IsUsableEditorSize(NSSize size)
      {
         return size.width >= 120.0 && size.height >= 80.0;
      }

      void PresentEditorWindow(PluginHandle* h, NSViewController* controller)
      {
         if (h == nullptr || controller == nil)
            return;
         if (h->editorWindow != nil)
         {
            [h->editorWindow makeKeyAndOrderFront:nil];
            SetPluginEditorOpen(h, true);
            return;
         }

         NSView* view = controller.view;

         // Preference order: preferredContentSize (what a well-behaved AUv3
         // sets) -> the view's own frame -> fittingSize -> a hard floor. For
         // an out-of-process AUv3 the view handed back at this instant is
         // often an NSRemoteView placeholder whose fittingSize is not yet the
         // plugin's real editor size, which is why fittingSize alone (the old
         // behaviour) produced a cropped window.
         NSSize size = controller.preferredContentSize;
         if (!IsUsableEditorSize(size))
            size = view.frame.size;
         if (!IsUsableEditorSize(size))
            size = view.fittingSize;
         if (!IsUsableEditorSize(size))
            size = NSMakeSize(std::max(size.width, 480.0), std::max(size.height, 320.0));
         [view setFrameSize:size];

         NSWindow* window = [[NSWindow alloc]
             initWithContentRect:NSMakeRect(0, 0, size.width, size.height)
                       styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                  NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable)
                         backing:NSBackingStoreBuffered
                           defer:NO];
         window.releasedWhenClosed = NO;
         window.title = [NSString stringWithUTF8String:h->desc.name.c_str()];
         window.contentViewController = controller;

         InfinitePluginEditorDelegate* delegate = [[InfinitePluginEditorDelegate alloc] init];
         delegate.handle = (void*)h;
         window.delegate = delegate;

         [window center];
         [window makeKeyAndOrderFront:nil];

         h->editorWindow = window;
         h->editorController = controller;
         h->editorDelegate = delegate;
         SetPluginEditorOpen(h, true);

         // The remote view's real size for an out-of-process AUv3 typically
         // arrives after the view controller does. Watch for it and resize +
         // re-center the window once, unless the user has since resized the
         // window themselves (editorUserResized).
         view.postsFrameChangedNotifications = YES;
         PluginHandle* raw = h;
         h->editorSizeObserver = [[NSNotificationCenter defaultCenter]
             addObserverForName:NSViewFrameDidChangeNotification
                         object:view
                          queue:nil
                     usingBlock:^(NSNotification* note) {
                        (void)note;
                        if (raw->editorWindow == nil || raw->editorUserResized)
                           return;
                        NSSize newSize = controller.preferredContentSize;
                        if (!IsUsableEditorSize(newSize))
                           newSize = view.frame.size;
                        if (!IsUsableEditorSize(newSize))
                           return;
                        raw->programmaticResize = true;
                        [raw->editorWindow setContentSize:newSize];
                        [raw->editorWindow center];
                        raw->programmaticResize = false;
                     }];
      }
   }

   bool PluginOpenEditor(PluginHandle* h, std::string& outError)
   {
      PluginCrashGuard::Scope crashScope(h != nullptr ? h->desc.identifier.c_str() : nullptr);
      if (h == nullptr)
      {
         outError = "null plugin handle";
         return false;
      }

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         return PluginVST3OpenEditor(h, outError);
#else
         outError = "VST3 plugins disabled";
         return false;
#endif
      }

      if (h->unit == nil || h->state != PluginLoadState::Ready)
      {
         outError = "plugin not loaded";
         return false;
      }
      // Cached from a previous open (still open, or soft-closed by
      // PluginCloseEditor): reuse it rather than requesting a view controller
      // a second time. For an out-of-process AUv3, a second
      // requestViewControllerWithCompletionHandler: after the first one was
      // released commonly delivers nil, which used to fall back to the
      // generic AUGenericViewController slider list instead of the plugin's
      // real GUI.
      if (h->editorWindow != nil)
      {
         [h->editorWindow makeKeyAndOrderFront:nil];
         SetPluginEditorOpen(h, true);
         return true;
      }
      if (h->editorRequestInFlight)
         return true;

      h->editorRequestInFlight = true;
      PluginHandle* raw = h;
      // Asynchronous, and the completion handler is documented as running on
      // an internal queue - so it hops to the main queue before touching any
      // AppKit object. glfwPollEvents drains the main queue, verified by the
      // NSWindow smoke test that gated this whole feature.
      [h->unit requestViewControllerWithCompletionHandler:^(AUViewControllerBase* controller) {
         dispatch_async(dispatch_get_main_queue(), ^{
            raw->editorRequestInFlight = false;
            NSViewController* vc = controller;
            if (vc == nil)
            {
               // No editor of the plugin's own. AUGenericViewController builds
               // one from the parameter tree against this same instance (not a
               // second one), which is exactly what a generic view should be.
               if (@available(macOS 13.0, *))
               {
                  AUGenericViewController* generic = [[AUGenericViewController alloc] init];
                  generic.auAudioUnit = raw->unit;
                  vc = generic;
               }
            }
            if (vc == nil)
               return;
            PresentEditorWindow(raw, vc);
         });
      }];
      return true;
   }

   void PluginCloseEditor(PluginHandle* h)
   {
      if (h == nullptr)
         return;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         PluginVST3CloseEditor(h);
#endif
         return;
      }

      if (h->editorWindow == nil)
         return;
      // Soft close: hide the window but keep it (and its view controller)
      // alive so the next PluginOpenEditor shows the plugin's real GUI again
      // instead of re-requesting a view controller. Real teardown - closing
      // the window for good - only happens in PluginDestroy.
      [h->editorWindow orderOut:nil];
      SetPluginEditorOpen(h, false);
   }

   bool PluginEditorIsOpen(PluginHandle* h)
   {
      if (h == nullptr)
         return false;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         return PluginVST3EditorIsOpen(h);
#else
         return false;
#endif
      }

      return h->editorOpen.load(std::memory_order_acquire);
   }

   bool AnyPluginEditorOpen()
   {
      return gOpenPluginEditorCount.load(std::memory_order_relaxed) > 0;
   }

   bool PumpPluginEditorEvents()
   {
      @autoreleasepool
      {
         return CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.0, true) == kCFRunLoopRunHandledSource;
      }
   }

   PluginGlGuard::PluginGlGuard() = default;
   PluginGlGuard::~PluginGlGuard() = default;

   bool PluginSaveState(PluginHandle* h, std::string& outBase64)
   {
      PluginCrashGuard::Scope crashScope(h != nullptr ? h->desc.identifier.c_str() : nullptr);
      outBase64.clear();
      if (h == nullptr)
         return false;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         return PluginVST3SaveState(h, outBase64);
#else
         return false;
#endif
      }

      if (h->unit == nil)
         return false;
      @autoreleasepool
      {
         NSDictionary* state = h->unit.fullState;
         if (state == nil)
            return false;
         NSError* error = nil;
         NSData* data = [NSKeyedArchiver archivedDataWithRootObject:state
                                             requiringSecureCoding:NO
                                                             error:&error];
         if (data == nil)
            return false;
         NSString* encoded = [data base64EncodedStringWithOptions:0];
         if (encoded == nil)
            return false;
         outBase64 = std::string([encoded UTF8String]);
      }
      return true;
   }

   bool PluginRestoreState(PluginHandle* h, const std::string& base64)
   {
      PluginCrashGuard::Scope crashScope(h != nullptr ? h->desc.identifier.c_str() : nullptr);
      if (h == nullptr || base64.empty())
         return false;

      if (h->desc.format == "vst3")
      {
#if INFINITE_ENABLE_VST3
         return PluginVST3RestoreState(h, base64);
#else
         return false;
#endif
      }

      if (h->unit == nil)
         return false;
      @autoreleasepool
      {
         NSString* encoded = [NSString stringWithUTF8String:base64.c_str()];
         if (encoded == nil)
            return false;
         NSData* data = [[NSData alloc] initWithBase64EncodedString:encoded options:0];
         if (data == nil)
            return false;
         NSError* error = nil;
         NSKeyedUnarchiver* unarchiver = [[NSKeyedUnarchiver alloc] initForReadingFromData:data error:&error];
         if (unarchiver == nil)
            return false;
         unarchiver.requiresSecureCoding = NO;
         id state = [unarchiver decodeObjectForKey:NSKeyedArchiveRootObjectKey];
         [unarchiver finishDecoding];
         if (![state isKindOfClass:[NSDictionary class]])
            return false;
         h->unit.fullState = (NSDictionary*)state;
      }
      return true;
   }

   // ---- Syphon inter-app video sharing ------------------------------------
   struct SyphonServerHandle
   {
      SyphonOpenGLServer* server = nil;
      std::string currentName;
   };

   struct SyphonClientHandle
   {
      SyphonOpenGLClient* client = nil;
      SyphonOpenGLImage* currentImage = nil;
      std::string currentAppName;
      std::string currentServerName;
      std::string currentUuid;
   };

   SyphonServerHandle* SyphonServerCreate(const std::string& serverName)
   {
      @autoreleasepool
      {
         CGLContextObj cglContext = CGLGetCurrentContext();
         if (!cglContext) return nullptr;

         NSString* nsName = serverName.empty() ? @"Infinite Output" : [NSString stringWithUTF8String:serverName.c_str()];
         SyphonOpenGLServer* s = [[SyphonOpenGLServer alloc] initWithName:nsName context:cglContext options:nil];
         if (s == nil) return nullptr;

         auto* h = new SyphonServerHandle();
         h->server = s;
         h->currentName = serverName;
         return h;
      }
   }

   void SyphonServerUpdateName(SyphonServerHandle* handle, const std::string& serverName)
   {
      if (!handle || !handle->server) return;
      if (handle->currentName == serverName) return;
      @autoreleasepool
      {
         NSString* nsName = serverName.empty() ? @"Infinite Output" : [NSString stringWithUTF8String:serverName.c_str()];
         handle->server.name = nsName;
         handle->currentName = serverName;
      }
   }

   void SyphonServerPublish(SyphonServerHandle* handle, unsigned int textureId, int width, int height, bool flipped)
   {
      if (!handle || !handle->server || textureId == 0 || width <= 0 || height <= 0) return;
      @autoreleasepool
      {
         [handle->server publishFrameTexture:textureId
                               textureTarget:GL_TEXTURE_2D
                                 imageRegion:NSMakeRect(0, 0, width, height)
                           textureDimensions:NSMakeSize(width, height)
                                     flipped:flipped ? YES : NO];
      }
   }

   bool SyphonServerHasClients(SyphonServerHandle* handle)
   {
      if (!handle || !handle->server) return false;
      return handle->server.hasClients;
   }

   bool SyphonServerCanReportClients()
   {
      return true;
   }

   void SyphonServerDestroy(SyphonServerHandle* handle)
   {
      if (!handle) return;
      @autoreleasepool
      {
         if (handle->server)
         {
            [handle->server stop];
            handle->server = nil;
         }
      }
      delete handle;
   }

   std::vector<SyphonServerInfo> SyphonGetAvailableServers()
   {
      std::vector<SyphonServerInfo> results;
      @autoreleasepool
      {
         NSArray* servers = [[SyphonServerDirectory sharedDirectory] servers];
         for (NSDictionary* desc in servers)
         {
            if (![desc isKindOfClass:[NSDictionary class]]) continue;
            NSString* app = [desc objectForKey:SyphonServerDescriptionAppNameKey];
            NSString* name = [desc objectForKey:SyphonServerDescriptionNameKey];
            NSString* uuid = [desc objectForKey:SyphonServerDescriptionUUIDKey];
            SyphonServerInfo info;
            info.appName = app ? [app UTF8String] : "";
            info.serverName = name ? [name UTF8String] : "";
            info.uuid = uuid ? [uuid UTF8String] : "";
            results.push_back(info);
         }
      }
      return results;
   }

   SyphonClientHandle* SyphonClientCreate()
   {
      auto* h = new SyphonClientHandle();
      return h;
   }

   bool SyphonClientConnect(SyphonClientHandle* handle, const std::string& appName, const std::string& serverName, const std::string& uuid)
   {
      if (!handle) return false;
      @autoreleasepool
      {
         if (handle->currentImage)
         {
            handle->currentImage = nil;
         }
         if (handle->client)
         {
            [handle->client stop];
            handle->client = nil;
         }

         CGLContextObj cglContext = CGLGetCurrentContext();
         if (!cglContext) return false;

         NSArray* servers = [[SyphonServerDirectory sharedDirectory] servers];
         NSDictionary* matchedDesc = nil;
         for (NSDictionary* desc in servers)
         {
            NSString* u = [desc objectForKey:SyphonServerDescriptionUUIDKey];
            if (!uuid.empty() && u && [u isEqualToString:[NSString stringWithUTF8String:uuid.c_str()]])
            {
               matchedDesc = desc;
               break;
            }
            NSString* a = [desc objectForKey:SyphonServerDescriptionAppNameKey];
            NSString* n = [desc objectForKey:SyphonServerDescriptionNameKey];
            if ((!appName.empty() && a && [a isEqualToString:[NSString stringWithUTF8String:appName.c_str()]]) &&
                (!serverName.empty() && n && [n isEqualToString:[NSString stringWithUTF8String:serverName.c_str()]]))
            {
               matchedDesc = desc;
               break;
            }
         }

         if (!matchedDesc && servers.count > 0 && appName.empty() && serverName.empty() && uuid.empty())
         {
            matchedDesc = [servers firstObject];
         }
         if (!matchedDesc) return false;

         handle->client = [[SyphonOpenGLClient alloc] initWithServerDescription:matchedDesc context:cglContext options:nil newFrameHandler:nil];
         if (!handle->client || !handle->client.isValid)
         {
            if (handle->client) [handle->client stop];
            handle->client = nil;
            return false;
         }

         handle->currentAppName = appName;
         handle->currentServerName = serverName;
         handle->currentUuid = uuid;
         return true;
      }
   }

   bool SyphonClientIsConnected(SyphonClientHandle* handle)
   {
      if (!handle || !handle->client) return false;
      return handle->client.isValid;
   }

   bool SyphonClientHasNewFrame(SyphonClientHandle* handle)
   {
      if (!handle || !handle->client) return false;
      return handle->client.hasNewFrame;
   }

   unsigned int SyphonClientGetFrameTexture(SyphonClientHandle* handle, int& outWidth, int& outHeight)
   {
      outWidth = 0;
      outHeight = 0;
      if (!handle || !handle->client || !handle->client.isValid) return 0;

      @autoreleasepool
      {
         SyphonOpenGLImage* img = [handle->client newFrameImage];
         if (img != nil)
         {
            handle->currentImage = img;
         }

         if (handle->currentImage != nil)
         {
            NSSize sz = handle->currentImage.textureSize;
            outWidth = (int)sz.width;
            outHeight = (int)sz.height;
            return handle->currentImage.textureName;
         }
         return 0;
      }
   }

   void SyphonClientDestroy(SyphonClientHandle* handle)
   {
      if (!handle) return;
      @autoreleasepool
      {
         handle->currentImage = nil;
         if (handle->client)
         {
            [handle->client stop];
            handle->client = nil;
         }
      }
      delete handle;
   }

   // =============================================== macOS document opening
   static std::mutex sOpenFileMutex;
   static std::vector<std::string> sPendingOpenFiles;

   // Both the Apple Event handler and the NSApplicationDelegate methods can be
   // live at once (by design - see InitDocumentHandlingPostGlfw). If both fire
   // for the same launch, dedupe here rather than loading the same patch twice.
   // Caller must hold sOpenFileMutex.
   static void PushPendingOpenFileLocked(const std::string& path)
   {
      for (const std::string& existing : sPendingOpenFiles)
      {
         if (existing == path)
            return;
      }
      sPendingOpenFiles.push_back(path);
   }

   static BOOL OpenFileImp(id self, SEL _cmd, NSApplication* sender, NSString* filename)
   {
      if (filename != nil)
      {
         std::lock_guard<std::mutex> lock(sOpenFileMutex);
         PushPendingOpenFileLocked([filename UTF8String]);
      }
      return YES;
   }

   static void OpenFilesImp(id self, SEL _cmd, NSApplication* sender, NSArray<NSString*>* filenames)
   {
      if (filenames != nil)
      {
         std::lock_guard<std::mutex> lock(sOpenFileMutex);
         for (NSString* filename in filenames)
         {
            if (filename != nil)
               PushPendingOpenFileLocked([filename UTF8String]);
         }
      }
      [sender replyToOpenOrPrint:NSApplicationDelegateReplySuccess];
   }

   static void OpenURLsImp(id self, SEL _cmd, NSApplication* application, NSArray<NSURL*>* urls)
   {
      if (urls != nil)
      {
         std::lock_guard<std::mutex> lock(sOpenFileMutex);
         for (NSURL* url in urls)
         {
            if (url != nil && [url isFileURL])
            {
               NSString* path = [url path];
               if (path != nil)
                  PushPendingOpenFileLocked([path UTF8String]);
            }
         }
      }
      [application replyToOpenOrPrint:NSApplicationDelegateReplySuccess];
   }
}

@interface InfiniteOpenDocHandler : NSObject
- (void)handleOpenDocEvent:(NSAppleEventDescriptor *)event withReplyEvent:(NSAppleEventDescriptor *)replyEvent;
@end

// The handler object is allocated once; re-calling this re-registers it with
// NSAppleEventManager, which is necessary because AppKit's
// -[NSApplication finishLaunching] (invoked from inside glfwInit()) installs
// its own kAEOpenDocuments handler and silently replaces ours.
static void InstallOpenDocAppleEventHandler()
{
   static InfiniteOpenDocHandler* sHandler = nil;
   if (sHandler == nil)
      sHandler = [[InfiniteOpenDocHandler alloc] init];
   [[NSAppleEventManager sharedAppleEventManager]
      setEventHandler:sHandler
          andSelector:@selector(handleOpenDocEvent:withReplyEvent:)
        forEventClass:kCoreEventClass
           andEventID:kAEOpenDocuments];
}

@implementation InfiniteOpenDocHandler
+ (void)load
{
   InstallOpenDocAppleEventHandler();
}

- (void)handleOpenDocEvent:(NSAppleEventDescriptor *)event withReplyEvent:(NSAppleEventDescriptor *)replyEvent
{
   @autoreleasepool
   {
      NSAppleEventDescriptor* docList = [event paramDescriptorForKeyword:keyDirectObject];
      if (docList != nil)
      {
         NSInteger count = [docList numberOfItems];
         if (count > 0)
         {
            for (NSInteger i = 1; i <= count; ++i)
            {
               NSAppleEventDescriptor* item = [docList descriptorAtIndex:i];
               NSString* path = nil;
               NSAppleEventDescriptor* furl = [item coerceToDescriptorType:typeFileURL];
               if (furl != nil && [furl data] != nil)
               {
                  NSString* urlStr = [[NSString alloc] initWithData:[furl data] encoding:NSUTF8StringEncoding];
                  if (urlStr != nil)
                  {
                     NSURL* u = [NSURL URLWithString:urlStr];
                     if (u != nil && [u isFileURL])
                        path = [u path];
                  }
               }
               if (path == nil)
                  path = [item stringValue];

               if (path != nil && [path length] > 0)
               {
                  std::lock_guard<std::mutex> lock(Platform::sOpenFileMutex);
                  Platform::PushPendingOpenFileLocked([path UTF8String]);
               }
            }
         }
         else
         {
            NSString* path = nil;
            NSAppleEventDescriptor* furl = [docList coerceToDescriptorType:typeFileURL];
            if (furl != nil && [furl data] != nil)
            {
               NSString* urlStr = [[NSString alloc] initWithData:[furl data] encoding:NSUTF8StringEncoding];
               if (urlStr != nil)
               {
                  NSURL* u = [NSURL URLWithString:urlStr];
                  if (u != nil && [u isFileURL])
                     path = [u path];
               }
            }
            if (path == nil)
               path = [docList stringValue];

            if (path != nil && [path length] > 0)
            {
               std::lock_guard<std::mutex> lock(Platform::sOpenFileMutex);
               Platform::PushPendingOpenFileLocked([path UTF8String]);
            }
         }
      }
   }
}
@end

namespace Platform
{
   void InitDocumentHandlingPreGlfw()
   {
      @autoreleasepool
      {
         // GLFWApplicationDelegate is compiled into the binary, so this resolves
         // at dyld load time - NSApp does not need to exist yet. Adding the
         // methods before glfwInit() calls [NSApp setDelegate:...] means
         // AppKit's cached _delegateFlags are built correctly the first time.
         Class glfwDelegateClass = objc_getClass("GLFWApplicationDelegate");
         if (glfwDelegateClass != nil)
         {
            class_addMethod(glfwDelegateClass, @selector(application:openFile:), (IMP)OpenFileImp, "B@:@@");
            class_addMethod(glfwDelegateClass, @selector(application:openFiles:), (IMP)OpenFilesImp, "v@:@@");
            class_addMethod(glfwDelegateClass, @selector(application:openURLs:), (IMP)OpenURLsImp, "v@:@@");
         }
      }
   }

   void InitDocumentHandlingPostGlfw()
   {
      @autoreleasepool
      {
         // -[NSApplication finishLaunching], run inside glfwInit(), replaces
         // whatever kAEOpenDocuments handler was installed by +load. Reinstall
         // it now so a Finder open while the app is already running still works.
         InstallOpenDocAppleEventHandler();
      }
   }

   bool ForwardOpenToRunningInstance(const std::string&)
   {
      return true; // Launch Services already delivers a second open to the running app
   }

   bool PollPendingOpenFile(std::string& outPath)
   {
      std::lock_guard<std::mutex> lock(sOpenFileMutex);
      if (sPendingOpenFiles.empty())
         return false;
      outPath = sPendingOpenFiles.front();
      sPendingOpenFiles.erase(sPendingOpenFiles.begin());
      return true;
   }
}

// ==================================================== live camera input (Video In node)

@class InfiniteCameraCaptureDelegate;

namespace Platform
{
   struct CameraFrameBuffer
   {
      std::vector<unsigned char> pixels;
      int width = 0;
      int height = 0;
      uint64_t frameSeq = 0;
   };

   struct CameraHandle
   {
      AVCaptureSession* session = nil;
      AVCaptureDeviceInput* input = nil;
      AVCaptureVideoDataOutput* output = nil;
      InfiniteCameraCaptureDelegate* delegate = nil;
      dispatch_queue_t queue = nil;

      std::string deviceId;
      CameraResolution resolution = CameraResolution::Auto;
      std::atomic<bool> mirrorX { true };

      CameraFrameBuffer buffers[3];
      std::atomic<int> readyIndex { -1 };
      std::atomic<int> readIndex { 0 };
      std::atomic<uint64_t> currentSeq { 0 };
      uint64_t lastReadSeq = 0;
   };
}

@interface InfiniteCameraCaptureDelegate : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate>
{
   Platform::CameraHandle* _handle;
}
- (instancetype)initWithHandle:(Platform::CameraHandle*)handle;
@end

@implementation InfiniteCameraCaptureDelegate
- (instancetype)initWithHandle:(Platform::CameraHandle*)handle
{
   if ((self = [super init]))
   {
      _handle = handle;
   }
   return self;
}

- (void)captureOutput:(AVCaptureOutput*)output
didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer
       fromConnection:(AVCaptureConnection*)connection
{
   if (!_handle)
      return;

   CVPixelBufferRef pixelBuffer = CMSampleBufferGetImageBuffer(sampleBuffer);
   if (!pixelBuffer)
      return;

   CVPixelBufferLockBaseAddress(pixelBuffer, kCVPixelBufferLock_ReadOnly);
   const int w = (int)CVPixelBufferGetWidth(pixelBuffer);
   const int h = (int)CVPixelBufferGetHeight(pixelBuffer);
   const size_t srcStride = CVPixelBufferGetBytesPerRow(pixelBuffer);
   const unsigned char* src = (const unsigned char*)CVPixelBufferGetBaseAddress(pixelBuffer);

   if (w > 0 && h > 0 && src)
   {
      int ready = _handle->readyIndex.load(std::memory_order_relaxed);
      int read = _handle->readIndex.load(std::memory_order_relaxed);
      int writeIdx = 0;
      for (int i = 0; i < 3; i++)
      {
         if (i != ready && i != read)
         {
            writeIdx = i;
            break;
         }
      }

      Platform::CameraFrameBuffer& fb = _handle->buffers[writeIdx];
      const size_t neededSize = (size_t)w * h * 4;
      if (fb.pixels.size() != neededSize)
         fb.pixels.resize(neededSize);

      fb.width = w;
      fb.height = h;

      const bool mirror = _handle->mirrorX.load(std::memory_order_relaxed);

      // BGRA -> RGBA, flip rows for OpenGL's bottom-up textures, and apply horizontal mirror
      for (int y = 0; y < h; y++)
      {
         const unsigned char* srcRow = src + (size_t)y * srcStride;
         unsigned char* dstRow = fb.pixels.data() + (size_t)(h - 1 - y) * w * 4;
         if (mirror)
         {
            for (int x = 0; x < w; x++)
            {
               const int dstX = w - 1 - x;
               dstRow[dstX * 4 + 0] = srcRow[x * 4 + 2];
               dstRow[dstX * 4 + 1] = srcRow[x * 4 + 1];
               dstRow[dstX * 4 + 2] = srcRow[x * 4 + 0];
               dstRow[dstX * 4 + 3] = srcRow[x * 4 + 3];
            }
         }
         else
         {
            for (int x = 0; x < w; x++)
            {
               dstRow[x * 4 + 0] = srcRow[x * 4 + 2];
               dstRow[x * 4 + 1] = srcRow[x * 4 + 1];
               dstRow[x * 4 + 2] = srcRow[x * 4 + 0];
               dstRow[x * 4 + 3] = srcRow[x * 4 + 3];
            }
         }
      }

      fb.frameSeq = ++_handle->currentSeq;
      _handle->readyIndex.store(writeIdx, std::memory_order_release);
   }

   CVPixelBufferUnlockBaseAddress(pixelBuffer, kCVPixelBufferLock_ReadOnly);
}
@end

namespace Platform
{
   static AVCaptureSessionPreset PresetForResolution(AVCaptureDevice* dev, CameraResolution res)
   {
      switch (res)
      {
         case CameraResolution::Res1080p:
            if ([dev supportsAVCaptureSessionPreset:AVCaptureSessionPreset1920x1080])
               return AVCaptureSessionPreset1920x1080;
            break;
         case CameraResolution::Res720p:
            if ([dev supportsAVCaptureSessionPreset:AVCaptureSessionPreset1280x720])
               return AVCaptureSessionPreset1280x720;
            break;
         case CameraResolution::Res480p:
            if ([dev supportsAVCaptureSessionPreset:AVCaptureSessionPreset640x480])
               return AVCaptureSessionPreset640x480;
            break;
         default:
            break;
      }
      if ([dev supportsAVCaptureSessionPreset:AVCaptureSessionPresetHigh])
         return AVCaptureSessionPresetHigh;
      return AVCaptureSessionPresetPhoto;
   }

   std::vector<CameraDeviceInfo> CameraListDevices()
   {
      std::vector<CameraDeviceInfo> result;
      @autoreleasepool
      {
         NSMutableArray<AVCaptureDeviceType>* deviceTypes = [NSMutableArray arrayWithArray:@[
            AVCaptureDeviceTypeBuiltInWideAngleCamera
         ]];
         if (@available(macOS 14.0, *))
         {
            [deviceTypes addObject:AVCaptureDeviceTypeContinuityCamera];
            [deviceTypes addObject:AVCaptureDeviceTypeExternal];
         }
         else
         {
            [deviceTypes addObject:AVCaptureDeviceTypeExternalUnknown];
         }

         AVCaptureDeviceDiscoverySession* session = [AVCaptureDeviceDiscoverySession
            discoverySessionWithDeviceTypes:deviceTypes
                                  mediaType:AVMediaTypeVideo
                                   position:AVCaptureDevicePositionUnspecified];

         AVCaptureDevice* defaultDev = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo];
         std::string defaultId = defaultDev ? [[defaultDev uniqueID] UTF8String] : "";

         for (AVCaptureDevice* dev in session.devices)
         {
            CameraDeviceInfo info;
            info.uniqueId = [[dev uniqueID] UTF8String];
            info.localizedName = [[dev localizedName] UTF8String];
            info.isDefault = (!defaultId.empty() && info.uniqueId == defaultId);
            result.push_back(info);
         }
      }
      return result;
   }

   CameraAuthorization CameraAuthorizationStatus()
   {
      // authorizationStatusForMediaType only reads the TCC state; it is
      // requestAccessForMediaType (CameraOpen, NotDetermined) that prompts.
      switch ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo])
      {
         case AVAuthorizationStatusAuthorized: return CameraAuthorization::Authorized;
         case AVAuthorizationStatusDenied: return CameraAuthorization::Denied;
         case AVAuthorizationStatusRestricted: return CameraAuthorization::Restricted;
         case AVAuthorizationStatusNotDetermined:
         default: return CameraAuthorization::NotDetermined;
      }
   }

   CameraHandle* CameraOpen(const std::string& deviceId, CameraResolution res, bool mirrorX, std::string& outError)
   {
      @autoreleasepool
      {
         AVAuthorizationStatus status = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo];
         if (status == AVAuthorizationStatusDenied || status == AVAuthorizationStatusRestricted)
         {
            outError = "Camera access denied. Enable Camera permission in System Settings -> Privacy & Security.";
            return nullptr;
         }
         else if (status == AVAuthorizationStatusNotDetermined)
         {
            [AVCaptureDevice requestAccessForMediaType:AVMediaTypeVideo completionHandler:^(BOOL granted) {
            }];
            outError = "Waiting for Camera permission...";
            return nullptr;
         }

         AVCaptureDevice* device = nil;
         if (!deviceId.empty())
         {
            device = [AVCaptureDevice deviceWithUniqueID:[NSString stringWithUTF8String:deviceId.c_str()]];
         }
         if (device == nil)
         {
            device = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo];
         }
         if (device == nil)
         {
            outError = "No camera device found";
            return nullptr;
         }

         NSError* err = nil;
         AVCaptureDeviceInput* input = [AVCaptureDeviceInput deviceInputWithDevice:device error:&err];
         if (input == nil || err != nil)
         {
            outError = err ? [[err localizedDescription] UTF8String] : "Could not open camera device input";
            return nullptr;
         }

         AVCaptureSession* session = [[AVCaptureSession alloc] init];
         [session beginConfiguration];

         AVCaptureSessionPreset preset = PresetForResolution(device, res);
         if ([session canSetSessionPreset:preset])
            [session setSessionPreset:preset];

         if (![session canAddInput:input])
         {
            outError = "Cannot add camera input to session";
            return nullptr;
         }
         [session addInput:input];

         AVCaptureVideoDataOutput* output = [[AVCaptureVideoDataOutput alloc] init];
         output.alwaysDiscardsLateVideoFrames = YES;
         output.videoSettings = @{
            (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA)
         };

         if (![session canAddOutput:output])
         {
            outError = "Cannot add video data output to session";
            return nullptr;
         }
         [session addOutput:output];

         auto* handle = new CameraHandle();
         handle->deviceId = [[device uniqueID] UTF8String];
         handle->resolution = res;
         handle->mirrorX.store(mirrorX, std::memory_order_relaxed);
         handle->session = session;
         handle->input = input;
         handle->output = output;

         handle->delegate = [[InfiniteCameraCaptureDelegate alloc] initWithHandle:handle];
         handle->queue = dispatch_queue_create("com.namansoni.infinite.camera", DISPATCH_QUEUE_SERIAL);
         [output setSampleBufferDelegate:handle->delegate queue:handle->queue];

         [session commitConfiguration];
         [session startRunning];

         return handle;
      }
   }

   void CameraClose(CameraHandle* handle)
   {
      if (handle == nullptr)
         return;

      @autoreleasepool
      {
         if (handle->session)
         {
            if ([handle->session isRunning])
               [handle->session stopRunning];
         }
         if (handle->output)
         {
            [handle->output setSampleBufferDelegate:nil queue:NULL];
         }
         if (handle->queue)
         {
            dispatch_sync(handle->queue, ^{});
         }
         handle->delegate = nil;
         handle->input = nil;
         handle->output = nil;
         handle->session = nil;
         handle->queue = nil;
         delete handle;
      }
   }

   bool CameraIsRunning(CameraHandle* handle)
   {
      return handle != nullptr && handle->session != nil && [handle->session isRunning];
   }

   void CameraSetMirror(CameraHandle* handle, bool mirrorX)
   {
      if (handle)
         handle->mirrorX.store(mirrorX, std::memory_order_relaxed);
   }

   void CameraSetResolution(CameraHandle* handle, CameraResolution res)
   {
      if (handle && handle->session && handle->input)
      {
         @autoreleasepool
         {
            [handle->session beginConfiguration];
            AVCaptureSessionPreset preset = PresetForResolution(handle->input.device, res);
            if ([handle->session canSetSessionPreset:preset])
               [handle->session setSessionPreset:preset];
            [handle->session commitConfiguration];
            handle->resolution = res;
         }
      }
   }

   bool CameraReadFrame(CameraHandle* handle, std::vector<unsigned char>& outPixels,
                        int& outWidth, int& outHeight, unsigned long long& outFrameSeq)
   {
      if (handle == nullptr)
         return false;

      int ready = handle->readyIndex.load(std::memory_order_acquire);
      if (ready < 0 || ready > 2)
         return false;

      const CameraFrameBuffer& fb = handle->buffers[ready];
      if (fb.frameSeq == 0 || fb.frameSeq == handle->lastReadSeq)
         return false;

      handle->readIndex.store(ready, std::memory_order_relaxed);

      outPixels = fb.pixels;
      outWidth = fb.width;
      outHeight = fb.height;
      outFrameSeq = fb.frameSeq;
      handle->lastReadSeq = fb.frameSeq;
      return true;
   }

   void OpenExternalUrl(const std::string& url)
   {
      if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0)
         return;
      if (getenv("INFINITE_NO_DIALOGS") != nullptr)
         return;

      @autoreleasepool
      {
         NSString* nsUrl = [NSString stringWithUTF8String:url.c_str()];
         NSURL* parsed = [NSURL URLWithString:nsUrl];
         if (parsed != nil)
            [[NSWorkspace sharedWorkspace] openURL:parsed];
      }
   }

   std::vector<std::string> ClipboardFiles()
   {
      std::vector<std::string> out;
      @autoreleasepool
      {
         NSArray* urls = [[NSPasteboard generalPasteboard] readObjectsForClasses:@[ [NSURL class] ]
                                                                         options:@{ NSPasteboardURLReadingFileURLsOnlyKey : @YES }];
         for (NSURL* url in urls)
            if (const char* p = url.fileSystemRepresentation)
               out.emplace_back(p);
      }
      return out;
   }

   bool ClipboardImage(std::vector<unsigned char>& outPng, std::vector<unsigned char>& outRgba, int& outW, int& outH)
   {
      outPng.clear(), outRgba.clear(), outW = outH = 0;
      @autoreleasepool
      {
         NSPasteboard* pb = [NSPasteboard generalPasteboard];
         if (NSData* png = [pb dataForType:NSPasteboardTypePNG])
         {
            outPng.assign((const unsigned char*)png.bytes, (const unsigned char*)png.bytes + png.length);
            return !outPng.empty();
         }
         NSData* tiff = [pb dataForType:NSPasteboardTypeTIFF];
         if (tiff == nil)
            return false;
         NSBitmapImageRep* rep = [NSBitmapImageRep imageRepWithData:tiff];
         NSData* png = rep != nil ? [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] : nil;
         if (png == nil)
            return false;
         outPng.assign((const unsigned char*)png.bytes, (const unsigned char*)png.bytes + png.length);
         return !outPng.empty();
      }
   }

   bool SetClipboardImage(const std::vector<unsigned char>& png, const std::vector<unsigned char>& rgba, int w, int h)
   {
      (void)rgba, (void)w, (void)h;
      if (png.empty())
         return false;
      @autoreleasepool
      {
         NSPasteboard* pb = [NSPasteboard generalPasteboard];
         [pb clearContents];
         NSData* data = [NSData dataWithBytes:png.data() length:png.size()];
         return [pb setData:data forType:NSPasteboardTypePNG] == YES;
      }
   }

   uint64_t ClipboardChangeCount()
   {
      @autoreleasepool
      {
         // changeCount starts at 0 in a new login session; +1 keeps 0 meaning "not known".
         return (uint64_t)[[NSPasteboard generalPasteboard] changeCount] + 1;
      }
   }

   void RevealInFileManager(const std::string& path)
   {
      if (path.empty() || getenv("INFINITE_NO_DIALOGS") != nullptr)
         return;
      @autoreleasepool
      {
         NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
         if (nsPath == nil || ![[NSFileManager defaultManager] fileExistsAtPath:nsPath])
            return;
         NSURL* fileUrl = [NSURL fileURLWithPath:nsPath];
         if (fileUrl == nil)
            return;
         // activateFileViewerSelectingURLs, not openURL: the file is selected
         // in its folder rather than handed to whatever app claims the
         // extension - revealing an export must never play or import it.
         [[NSWorkspace sharedWorkspace] activateFileViewerSelectingURLs:@[ fileUrl ]];
      }
   }

   void OpenMediaInDefaultApp(const std::string& path)
   {
      if (!IsPlayableMediaPath(path) || getenv("INFINITE_NO_DIALOGS") != nullptr)
         return;
      @autoreleasepool
      {
         NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
         if (nsPath == nil || ![[NSFileManager defaultManager] fileExistsAtPath:nsPath])
            return;
         NSURL* fileUrl = [NSURL fileURLWithPath:nsPath];
         if (fileUrl != nil)
            [[NSWorkspace sharedWorkspace] openURL:fileUrl];
      }
   }

   static NSURL* PatchOpenerUrl()
   {
      if (@available(macOS 12.0, *))
      {
         UTType* type = [UTType typeWithIdentifier:@"com.namansoni.infinite.patch"];
         return type != nil ? [[NSWorkspace sharedWorkspace] URLForApplicationToOpenContentType:type] : nil;
      }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
      CFURLRef url = LSCopyDefaultApplicationURLForContentType(CFSTR("com.namansoni.infinite.patch"), kLSRolesAll, nullptr);
#pragma clang diagnostic pop
      return url != nullptr ? (NSURL*)CFBridgingRelease(url) : nil;
   }

   bool QueryPatchOpener(PatchOpener& out)
   {
      out = PatchOpener();
      @autoreleasepool
      {
         NSBundle* me = [NSBundle mainBundle];
         if (![[me bundlePath] hasSuffix:@".app"])
            return false;   // a bare binary has no Launch Services identity to compare
         NSString* selfPath = [[[me bundleURL] URLByResolvingSymlinksInPath] path];
         out.self = [selfPath UTF8String];
         out.selfTemporary = [selfPath hasPrefix:@"/Volumes/"] || [selfPath containsString:@"/AppTranslocation/"];
         NSURL* url = PatchOpenerUrl();
         if (url == nil)
            return true;
         NSString* openerPath = [[url URLByResolvingSymlinksInPath] path];
         out.opener = [openerPath UTF8String];
         out.isSelf = [openerPath isEqualToString:selfPath];
         NSBundle* opener = [NSBundle bundleWithURL:url];
         out.otherApp = opener == nil || ![[opener bundleIdentifier] isEqualToString:[me bundleIdentifier]];
         NSString* version = [opener objectForInfoDictionaryKey:@"CFBundleShortVersionString"];
         if ([version isKindOfClass:[NSString class]])
            out.version = [version UTF8String];
      }
      return true;
   }

   static bool RunLsregister(NSArray<NSString*>* args)
   {
      NSURL* tool = [NSURL fileURLWithPath:@"/System/Library/Frameworks/CoreServices.framework/Frameworks/"
                                           @"LaunchServices.framework/Support/lsregister"];
      NSError* err = nil;
      NSTask* task = [NSTask launchedTaskWithExecutableURL:tool arguments:args error:&err terminationHandler:nil];
      if (task == nil)
         return false;
      [task waitUntilExit];
      return [task terminationStatus] == 0;
   }

   bool MakeThisCopyPatchOpener(const PatchOpener& current, std::string& outError)
   {
      outError.clear();
      if (current.self.empty() || current.selfTemporary)
      {
         outError = "This copy is running from a disk image. Move it to Applications first.";
         return false;
      }
      @autoreleasepool
      {
         // Unregister, not delete: the other copy stays on disk and still runs when opened directly. Its
         // registration comes back if it is launched again - then this notice comes back too.
         if (!current.opener.empty() && !current.isSelf && !current.otherApp)
            RunLsregister(@[ @"-u", [NSString stringWithUTF8String:current.opener.c_str()] ]);
         if (!RunLsregister(@[ @"-f", [NSString stringWithUTF8String:current.self.c_str()] ]))
         {
            outError = "Launch Services refused to register this copy.";
            return false;
         }
      }
      PatchOpener after;
      if (!QueryPatchOpener(after) || !after.isSelf)
      {
         outError = "macOS still opens patches with " + (after.opener.empty() ? std::string("nothing") : after.opener) +
                    ". Right-click a patch > Get Info > Open with > this copy > Change All.";
         return false;
      }
      return true;
   }

   // ---- in-place update -----------------------------------------------------

   static std::string sStagedUpdate;   // <parent>/.Infinite-update.app, set by PrepareSelfUpdate

   static std::atomic<bool> sCancelUpdate { false };

   void CancelSelfUpdate(bool cancel) { sCancelUpdate.store(cancel); }

   bool LockSelfUpdate()
   {
      static int fd = -1;
      if (fd >= 0)
         return true;
      const std::string dir = AppPaths::AppSupportDir();
      AppPaths::EnsureDir(dir);
      const int f = open((dir + "/update.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0644);
      if (f < 0 || flock(f, LOCK_EX | LOCK_NB) != 0)
      {
         if (f >= 0)
            close(f);
         return false;
      }
      fd = f;
      return true;
   }

   bool CanApplyUpdateOnQuit()
   {
      @autoreleasepool
      {
         NSString* bundle = [[NSBundle mainBundle] bundleIdentifier];
         return bundle == nil || [[NSRunningApplication runningApplicationsWithBundleIdentifier:bundle] count] <= 1;
      }
   }

   // A stuck tool is stopped after `limitSeconds`, and at once when the app is quitting (`cancellable`).
   static bool RunTool(NSString* path, NSArray<NSString*>* args, int limitSeconds, bool cancellable = true)
   {
      NSTask* task = [[NSTask alloc] init];
      task.executableURL = [NSURL fileURLWithPath:path];
      task.arguments = args;
      task.qualityOfService = NSQualityOfServiceUtility;
      NSError* err = nil;
      if (![task launchAndReturnError:&err])
         return false;
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(limitSeconds);
      while ([task isRunning])
      {
         if ((cancellable && sCancelUpdate.load()) || std::chrono::steady_clock::now() > deadline)
         {
            [task terminate];
            for (int i = 0; i < 40 && [task isRunning]; i++)
               usleep(50 * 1000);
            if ([task isRunning])
               kill([task processIdentifier], SIGKILL);
            [task waitUntilExit];
            return false;
         }
         usleep(50 * 1000);
      }
      return [task terminationStatus] == 0;
   }

   bool CanSelfUpdate(std::string& whyNot)
   {
      whyNot.clear();
      @autoreleasepool
      {
         NSString* self = [[[[NSBundle mainBundle] bundleURL] URLByResolvingSymlinksInPath] path];
         if (![self hasSuffix:@".app"])
            whyNot = "This build is not an app bundle.";
         else if ([self hasPrefix:@"/Volumes/"] || [self containsString:@"/AppTranslocation/"])
            whyNot = "Infinite is running from the disk image. Drag it to Applications first.";
         else if (access([[self stringByDeletingLastPathComponent] fileSystemRepresentation], W_OK) != 0 ||
                  access([self fileSystemRepresentation], W_OK) != 0)
            whyNot = "This account can't write to the folder Infinite is in.";
      }
      return whyNot.empty();
   }

   bool PrepareSelfUpdate(const std::string& payload, const std::string& version, std::string& outError)
   {
      outError.clear();
      sStagedUpdate.clear();
      if (!CanSelfUpdate(outError))
         return false;
      @autoreleasepool
      {
         NSString* self = [[[[NSBundle mainBundle] bundleURL] URLByResolvingSymlinksInPath] path];
         NSString* staged = [[self stringByDeletingLastPathComponent] stringByAppendingPathComponent:@".Infinite-update.app"];
         NSString* mount = [[[NSString stringWithUTF8String:payload.c_str()] stringByDeletingLastPathComponent]
                              stringByAppendingPathComponent:@"mnt"];
         NSFileManager* fm = [NSFileManager defaultManager];
         [fm removeItemAtPath:staged error:nil];
         [fm createDirectoryAtPath:mount withIntermediateDirectories:YES attributes:nil error:nil];
         if (!RunTool(@"/usr/bin/hdiutil", @[ @"attach", @"-nobrowse", @"-readonly", @"-noautoopen", @"-mountpoint", mount,
                                               [NSString stringWithUTF8String:payload.c_str()] ], 300))
         {
            outError = "The downloaded disk image would not open.";
            return false;
         }
         NSString* inside = [mount stringByAppendingPathComponent:@"Infinite.app"];
         NSString* got = [[NSBundle bundleWithPath:inside] objectForInfoDictionaryKey:@"CFBundleShortVersionString"];
         const bool versionOk = [got isKindOfClass:[NSString class]] && version == [got UTF8String];
         // ditto keeps the bundle's symlinks, permissions and signature intact; the copy lands on this copy's own
         // volume so the final swap is a rename.
         const bool copied = versionOk && RunTool(@"/usr/bin/ditto", @[ inside, staged ], 600);
         RunTool(@"/usr/bin/hdiutil", @[ @"detach", mount, @"-force" ], 60, false);
         if (!versionOk)
         {
            outError = "The download is not Infinite " + version + ".";
            return false;
         }
         if (!copied || !RunTool(@"/usr/bin/codesign", @[ @"--verify", @"--deep", @"--strict", staged ], 600))
         {
            [fm removeItemAtPath:staged error:nil];
            outError = copied ? "The new copy's signature does not verify." : "Could not copy the new version next to this one.";
            return false;
         }
         sStagedUpdate = [staged UTF8String];
      }
      return true;
   }

   bool LaunchSelfUpdateHelper(bool relaunch, std::string& outError)
   {
      outError.clear();
      if (sStagedUpdate.empty())
      {
         outError = "No update is ready.";
         return false;
      }
      @autoreleasepool
      {
         NSString* self = [[[[NSBundle mainBundle] bundleURL] URLByResolvingSymlinksInPath] path];
         NSString* old = [[self stringByDeletingLastPathComponent] stringByAppendingPathComponent:@".Infinite-old.app"];
         // Waits for this process, swaps by rename (same folder, so atomic per step), puts this copy back if the
         // second rename fails, re-registers so double-click opens the new copy, then relaunches it.
         NSString* script =
            @"pid=$1; self=$2; staged=$3; old=$4; relaunch=$5\n"
            @"while kill -0 \"$pid\" 2>/dev/null; do sleep 0.2; done\n"
            @"rm -rf \"$old\"\n"
            @"mv \"$self\" \"$old\" || exit 1\n"
            @"if mv \"$staged\" \"$self\"; then rm -rf \"$old\"; else mv \"$old\" \"$self\"; exit 1; fi\n"
            @"/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f \"$self\"\n"
            @"[ \"$relaunch\" = 1 ] && /usr/bin/open \"$self\"\n"
            @"exit 0\n";
         NSError* err = nil;
         NSArray* args = @[ @"-c", script, @"infinite-update", [NSString stringWithFormat:@"%d", (int)getpid()], self,
                            [NSString stringWithUTF8String:sStagedUpdate.c_str()], old, relaunch ? @"1" : @"0" ];
         // Not waited on: it outlives this process (reparented to launchd) and does its work after we exit.
         NSTask* task = [NSTask launchedTaskWithExecutableURL:[NSURL fileURLWithPath:@"/bin/sh"] arguments:args error:&err
                                           terminationHandler:nil];
         if (task == nil)
         {
            outError = "Could not start the update helper.";
            return false;
         }
      }
      return true;
   }

   bool HttpGet(const std::string& url, const std::string& userAgent,
                std::string& outBody, std::string& outError,
                int timeoutSeconds)
   {
      outBody.clear();
      outError.clear();

      if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0)
      {
         outError = "url must be http(s)";
         return false;
      }

      @autoreleasepool
      {
         NSURL* nsUrl = [NSURL URLWithString:[NSString stringWithUTF8String:url.c_str()]];
         if (nsUrl == nil)
         {
            outError = "malformed url";
            return false;
         }

         NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:nsUrl];
         [request setValue:[NSString stringWithUTF8String:userAgent.c_str()] forHTTPHeaderField:@"User-Agent"];
         [request setTimeoutInterval:(NSTimeInterval)timeoutSeconds];

         NSURLSessionConfiguration* config = [NSURLSessionConfiguration ephemeralSessionConfiguration];
         config.timeoutIntervalForRequest = (NSTimeInterval)timeoutSeconds;
         NSURLSession* session = [NSURLSession sessionWithConfiguration:config];

         // The contract is blocking (called from a worker thread), so drive
         // the async dataTaskWithRequest: to completion with a semaphore
         // rather than exposing a callback up through Platform's C++ API.
         dispatch_semaphore_t sema = dispatch_semaphore_create(0);
         __block bool success = false;
         __block std::string body;
         __block std::string error;

         static constexpr size_t kMaxBodyBytes = 1 * 1024 * 1024;

         NSURLSessionDataTask* task = [session dataTaskWithRequest:request
            completionHandler:^(NSData* data, NSURLResponse* response, NSError* nsError)
            {
               if (nsError != nil)
               {
                  error = std::string([[nsError localizedDescription] UTF8String]);
               }
               else
               {
                  NSInteger statusCode = [(NSHTTPURLResponse*)response statusCode];
                  if (statusCode < 200 || statusCode >= 300)
                  {
                     error = "http status " + std::to_string((long)statusCode);
                  }
                  else if (data != nil)
                  {
                     size_t n = std::min((size_t)[data length], kMaxBodyBytes);
                     body.assign((const char*)[data bytes], n);
                     success = ((size_t)[data length]) <= kMaxBodyBytes;
                     if (!success)
                        error = "response exceeded size cap";
                  }
                  else
                  {
                     success = true;
                  }
               }
               dispatch_semaphore_signal(sema);
            }];
         [task resume];

         dispatch_time_t deadline = dispatch_time(DISPATCH_TIME_NOW, (int64_t)(timeoutSeconds + 2) * NSEC_PER_SEC);
         if (dispatch_semaphore_wait(sema, deadline) != 0)
         {
            [task cancel];
            outError = "timed out";
            return false;
         }

         if (!success)
         {
            outError = error.empty() ? "request failed" : error;
            return false;
         }

         outBody = std::move(body);
         return true;
      }
   }

   bool HttpDownload(const std::string& url, const std::string& userAgent,
                     const std::string& destPath, const HttpProgress& progress,
                     std::string& outError, int timeoutSeconds)
   {
      outError.clear();
      if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0)
      {
         outError = "url must be http(s)";
         return false;
      }

      @autoreleasepool
      {
         NSURL* nsUrl = [NSURL URLWithString:[NSString stringWithUTF8String:url.c_str()]];
         if (nsUrl == nil)
         {
            outError = "malformed url";
            return false;
         }
         NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:nsUrl];
         [request setValue:[NSString stringWithUTF8String:userAgent.c_str()] forHTTPHeaderField:@"User-Agent"];

         NSURLSessionConfiguration* config = [NSURLSessionConfiguration ephemeralSessionConfiguration];
         config.timeoutIntervalForRequest = 30.0; // stall timeout; the whole-transfer cap is the loop below
         NSURLSession* session = [NSURLSession sessionWithConfiguration:config];

         dispatch_semaphore_t sema = dispatch_semaphore_create(0);
         __block bool success = false;
         __block std::string error;
         NSString* nsDest = [NSString stringWithUTF8String:destPath.c_str()];

         // The completion handler must move the temp file before it returns.
         NSURLSessionDownloadTask* task = [session downloadTaskWithRequest:request
            completionHandler:^(NSURL* location, NSURLResponse* response, NSError* nsError)
            {
               if (nsError != nil)
                  error = std::string([[nsError localizedDescription] UTF8String]);
               else
               {
                  NSInteger code = [(NSHTTPURLResponse*)response statusCode];
                  if (code < 200 || code >= 300)
                     error = "http status " + std::to_string((long)code);
                  else
                  {
                     NSFileManager* fm = [NSFileManager defaultManager];
                     [fm removeItemAtPath:nsDest error:nil];
                     NSError* mv = nil;
                     if ([fm moveItemAtURL:location toURL:[NSURL fileURLWithPath:nsDest] error:&mv])
                        success = true;
                     else
                        error = "cannot write the download";
                  }
               }
               dispatch_semaphore_signal(sema);
            }];
         [task resume];

         const auto started = std::chrono::steady_clock::now();
         bool cancelled = false;
         while (dispatch_semaphore_wait(sema, dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC)) != 0)
         {
            const uint64_t done = (uint64_t)[task countOfBytesReceived];
            const int64_t expected = [task countOfBytesExpectedToReceive];
            if (progress && !progress(done, expected > 0 ? (uint64_t)expected : 0))
               cancelled = true;
            else if (std::chrono::steady_clock::now() - started > std::chrono::seconds(timeoutSeconds))
            {
               outError = "timed out";
               cancelled = true;
            }
            if (cancelled)
            {
               [task cancel];
               dispatch_semaphore_wait(sema, DISPATCH_TIME_FOREVER);
               if (outError.empty())
                  outError = "cancelled";
               [[NSFileManager defaultManager] removeItemAtPath:nsDest error:nil];
               return false;
            }
         }
         if (!success)
         {
            outError = error.empty() ? "request failed" : error;
            return false;
         }
         // A fast transfer can finish between polls: always report the final
         // size once, and honour a cancel raised by that last call.
         NSDictionary* attrs = [[NSFileManager defaultManager] attributesOfItemAtPath:nsDest error:nil];
         const uint64_t finalSize = attrs ? (uint64_t)[attrs fileSize] : 0;
         if (progress && !progress(finalSize, finalSize))
         {
            [[NSFileManager defaultManager] removeItemAtPath:nsDest error:nil];
            outError = "cancelled";
            return false;
         }
         return true;
      }
   }
}

@interface InfinitePostStreamDelegate : NSObject <NSURLSessionDataDelegate>
@property (nonatomic, assign) const Platform::HttpStreamChunk* onChunk;
@property (nonatomic, assign) int* outStatus;
@property (nonatomic, assign) std::string* errorBody;
@property (nonatomic, assign) std::string* errorMsg;
@property (nonatomic, assign) bool* ok;
@property (nonatomic, assign) bool* aborted;
@property (nonatomic, strong) dispatch_semaphore_t doneSema;
@end

@implementation InfinitePostStreamDelegate
- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)dataTask
didReceiveResponse:(NSURLResponse*)response
 completionHandler:(void (^)(NSURLSessionResponseDisposition))completionHandler
{
   (void)session;
   (void)dataTask;
   if ([response isKindOfClass:[NSHTTPURLResponse class]])
      *self.outStatus = (int)[(NSHTTPURLResponse*)response statusCode];
   completionHandler(NSURLSessionResponseAllow);
}

- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)dataTask didReceiveData:(NSData*)data
{
   (void)session;
   if (*self.aborted || data == nil || [data length] == 0)
      return;
   if (*self.outStatus >= 200 && *self.outStatus < 300)
   {
      if (self.onChunk && *self.onChunk)
      {
         std::string chunk((const char*)[data bytes], (size_t)[data length]);
         if (!(*self.onChunk)(chunk))
         {
            *self.aborted = true;
            [dataTask cancel];
         }
      }
   }
   else if (self.errorBody->size() < 65536)
   {
      const size_t take = std::min((size_t)[data length], 65536 - self.errorBody->size());
      self.errorBody->append((const char*)[data bytes], take);
   }
}

- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task didCompleteWithError:(NSError*)error
{
   (void)session;
   (void)task;
   if (error != nil && !*self.aborted)
   {
      *self.ok = false;
      *self.errorMsg = std::string([[error localizedDescription] UTF8String] ?: "request failed");
   }
   else if (*self.aborted)
   {
      *self.ok = false;
      *self.errorMsg = "cancelled";
   }
   else
   {
      *self.ok = (*self.outStatus >= 200 && *self.outStatus < 300);
      if (!*self.ok && self.errorMsg->empty())
         *self.errorMsg = "http status " + std::to_string(*self.outStatus);
   }
   dispatch_semaphore_signal(self.doneSema);
}
@end

namespace Platform
{
   bool HttpPostStream(const std::string& url, const std::string& jsonBody,
                       const std::string& bearerToken, const HttpStreamChunk& onChunk,
                       int& outStatus, std::string& outErrorBody,
                       std::string& outError, int timeoutSeconds)
   {
      outStatus = 0;
      outErrorBody.clear();
      outError.clear();
      if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0)
      {
         outError = "url must be http(s)";
         return false;
      }

      @autoreleasepool
      {
         NSURL* nsUrl = [NSURL URLWithString:[NSString stringWithUTF8String:url.c_str()]];
         if (nsUrl == nil)
         {
            outError = "invalid url";
            return false;
         }
         NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:nsUrl];
         [request setHTTPMethod:@"POST"];
         [request setTimeoutInterval:(NSTimeInterval)timeoutSeconds];
         [request setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
         [request setValue:@"text/event-stream" forHTTPHeaderField:@"Accept"];
         if (!bearerToken.empty())
         {
            NSString* auth = [NSString stringWithFormat:@"Bearer %s", bearerToken.c_str()];
            [request setValue:auth forHTTPHeaderField:@"Authorization"];
         }
         [request setHTTPBody:[NSData dataWithBytes:jsonBody.data() length:jsonBody.size()]];

         bool ok = false;
         bool aborted = false;
         std::string errBody;
         std::string errMsg;
         dispatch_semaphore_t sema = dispatch_semaphore_create(0);

         InfinitePostStreamDelegate* del = [[InfinitePostStreamDelegate alloc] init];
         del.onChunk = &onChunk;
         del.outStatus = &outStatus;
         del.errorBody = &errBody;
         del.errorMsg = &errMsg;
         del.ok = &ok;
         del.aborted = &aborted;
         del.doneSema = sema;

         NSURLSessionConfiguration* config = [NSURLSessionConfiguration ephemeralSessionConfiguration];
         config.timeoutIntervalForRequest = (NSTimeInterval)timeoutSeconds;
         config.timeoutIntervalForResource = (NSTimeInterval)timeoutSeconds;
         NSURLSession* session = [NSURLSession sessionWithConfiguration:config delegate:del delegateQueue:nil];
         NSURLSessionDataTask* task = [session dataTaskWithRequest:request];
         [task resume];

         dispatch_time_t deadline = dispatch_time(DISPATCH_TIME_NOW, (int64_t)(timeoutSeconds + 2) * NSEC_PER_SEC);
         if (dispatch_semaphore_wait(sema, deadline) != 0)
         {
            [task cancel];
            [session invalidateAndCancel];
            outError = "timed out";
            return false;
         }
         [session finishTasksAndInvalidate];

         outErrorBody = std::move(errBody);
         if (!ok)
         {
            outError = errMsg.empty() ? "request failed" : errMsg;
            return false;
         }
         return true;
      }
   }

   bool SecretStore(const std::string& account, const std::string& secret)
   {
      if (account.empty())
         return false;
      @autoreleasepool
      {
         NSString* service = @"org.infinitedevices.Infinite";
         NSString* acct = [NSString stringWithUTF8String:account.c_str()];
         NSData* data = [NSData dataWithBytes:secret.data() length:secret.size()];

         NSDictionary* query = @{
            (__bridge id)kSecClass: (__bridge id)kSecClassGenericPassword,
            (__bridge id)kSecAttrService: service,
            (__bridge id)kSecAttrAccount: acct
         };
         OSStatus status = SecItemCopyMatching((__bridge CFDictionaryRef)query, nullptr);
         if (status == errSecSuccess)
         {
            NSDictionary* update = @{ (__bridge id)kSecValueData: data };
            return SecItemUpdate((__bridge CFDictionaryRef)query, (__bridge CFDictionaryRef)update) == errSecSuccess;
         }
         NSDictionary* attrs = @{
            (__bridge id)kSecClass: (__bridge id)kSecClassGenericPassword,
            (__bridge id)kSecAttrService: service,
            (__bridge id)kSecAttrAccount: acct,
            (__bridge id)kSecValueData: data
         };
         return SecItemAdd((__bridge CFDictionaryRef)attrs, nullptr) == errSecSuccess;
      }
   }

   bool SecretLoad(const std::string& account, std::string& outSecret)
   {
      outSecret.clear();
      if (account.empty())
         return false;
      @autoreleasepool
      {
         NSString* service = @"org.infinitedevices.Infinite";
         NSString* acct = [NSString stringWithUTF8String:account.c_str()];
         NSDictionary* query = @{
            (__bridge id)kSecClass: (__bridge id)kSecClassGenericPassword,
            (__bridge id)kSecAttrService: service,
            (__bridge id)kSecAttrAccount: acct,
            (__bridge id)kSecReturnData: @YES,
            (__bridge id)kSecMatchLimit: (__bridge id)kSecMatchLimitOne
         };
         CFTypeRef result = nullptr;
         OSStatus status = SecItemCopyMatching((__bridge CFDictionaryRef)query, &result);
         if (status != errSecSuccess || result == nullptr)
            return false;
         NSData* data = (__bridge_transfer NSData*)result;
         outSecret.assign((const char*)[data bytes], (size_t)[data length]);
         return true;
      }
   }

   bool SecretClear(const std::string& account)
   {
      if (account.empty())
         return false;
      @autoreleasepool
      {
         NSString* service = @"org.infinitedevices.Infinite";
         NSString* acct = [NSString stringWithUTF8String:account.c_str()];
         NSDictionary* query = @{
            (__bridge id)kSecClass: (__bridge id)kSecClassGenericPassword,
            (__bridge id)kSecAttrService: service,
            (__bridge id)kSecAttrAccount: acct
         };
         OSStatus status = SecItemDelete((__bridge CFDictionaryRef)query);
         return status == errSecSuccess || status == errSecItemNotFound;
      }
   }
}
