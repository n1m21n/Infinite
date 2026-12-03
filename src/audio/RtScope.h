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
#include <sanitizer/rtsan_interface.h>
#define INFINITE_RT_SCOPE() __rtsan::ScopedSanitizeRealtime infiniteRtScope_
#else
#define INFINITE_RT_SCOPE() ((void)0)
#endif
