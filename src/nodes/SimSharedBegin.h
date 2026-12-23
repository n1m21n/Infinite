// The Metal address-space words, meaning nothing in C++, only between this
// file and SimSharedEnd.h. No include guard: include it after everything else.
#define kernel inline
#define device
#define thread
#define constant const
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-attributes"
#pragma clang diagnostic ignored "-Wignored-attributes"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 5030 4244 4305 4100)
#endif
