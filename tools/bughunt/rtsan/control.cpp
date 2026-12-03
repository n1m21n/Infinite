// Positive control for the RTSan CI job: one malloc inside INFINITE_RT_SCOPE() must be reported.
// If this program's report is missing, a clean result from the app means nothing.
#include "RtScope.h"
#include <cstdio>
#include <cstdlib>

static void AudioBlock()
{
   INFINITE_RT_SCOPE();
   void* volatile p = std::malloc(64);
   std::free(p);
}

int main()
{
#if !defined(INFINITE_HAS_RTSAN)
   std::puts("RTSAN CONTROL: built without realtime_sanitizer");
   return 1;
#else
   AudioBlock();
   std::puts("RTSAN CONTROL: ran");
   return 0;
#endif
}
