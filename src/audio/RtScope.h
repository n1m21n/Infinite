#pragma once

// Marks a block of audio work as real-time for RealtimeSanitizer.
//
// In a build with -DINFINITE_SANITIZE=realtime (clang 20+, Linux CI), every
// malloc/free, mutex lock, sleep, file or socket call made while an
// INFINITE_RT_SCOPE() is alive is reported with its stack. In every other
// build the macro expands to nothing, so shipped binaries are unchanged.
//
// Put it at the top of a function that runs one audio block: the device
// callback, an offline block, and a worker thread's share of a block.

#if defined(__has_feature)
#if __has_feature(realtime_sanitizer)
#define INFINITE_HAS_RTSAN 1
#endif
#endif

#if defined(INFINITE_HAS_RTSAN)
// The runtime's own entry points: what clang emits around a [[clang::nonblocking]] function. The
// public header has no scoped guard in clang 20, and the attribute would also turn on compile-time
// effect checks for every callee, so the scope calls them directly.
// malloc does not start the RTSan runtime (clang 20: it is served by a bootstrap allocator and never
// checked until something else initialises the runtime), so the scope starts it first. After start-up
// this is one relaxed load.
extern "C" void __rtsan_ensure_initialized();
extern "C" void __rtsan_realtime_enter();
extern "C" void __rtsan_realtime_exit();
struct InfiniteRtScope
{
   InfiniteRtScope() { __rtsan_ensure_initialized(); __rtsan_realtime_enter(); }
   ~InfiniteRtScope() { __rtsan_realtime_exit(); }
   InfiniteRtScope(const InfiniteRtScope&) = delete;
   InfiniteRtScope& operator=(const InfiniteRtScope&) = delete;
};
#define INFINITE_RT_SCOPE() InfiniteRtScope infiniteRtScope_
#else
#define INFINITE_RT_SCOPE() ((void)0)
#endif
