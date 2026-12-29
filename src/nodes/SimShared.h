#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

// The part of the Metal shading language the simulation kernels use, in C++,
// so one kernel text runs on both (SimCompute.h). Write kernels with:
//   - float2/3/4, int3, uint, and the functions below, no swizzles (use xyz());
//   - float3 only as a local: buffers and constant structs hold float4 or scalars;
//   - no preprocessor lines, and no `//` comment holding an unmatched quote
//     (the text passes through a macro argument).
namespace simshared
{
   typedef unsigned int uint;
   using std::atomic_int;
   using std::atomic_uint;
   using std::memory_order_relaxed;
   // True while this thread is the only one writing the cells it adds to (SimScatter.h), so the add can be
   // a plain one.
   inline thread_local bool gOwnsGrid = false;
   inline int atomic_fetch_add_explicit(atomic_int* a, int v, std::memory_order order)
   {
      if (!gOwnsGrid)
         return a->fetch_add(v, order);
      const int old = a->load(std::memory_order_relaxed);
      a->store(old + v, std::memory_order_relaxed);
      return old;
   }
   using std::atomic_load_explicit;
   using std::atomic_store_explicit;
   inline void atomic_fetch_min_explicit(atomic_uint* a, uint v, std::memory_order)
   {
      uint old = a->load(std::memory_order_relaxed);
      while (v < old && !a->compare_exchange_weak(old, v, std::memory_order_relaxed)) {}
   }

   struct float2 { float x, y; float2() : x(0), y(0) {} float2(float a, float b) : x(a), y(b) {} };
   struct int3
   {
      int x, y, z;
      int3() : x(0), y(0), z(0) {}
      explicit int3(int a) : x(a), y(a), z(a) {}
      int3(int a, int b, int c) : x(a), y(b), z(c) {}
      inline explicit int3(const struct float3& v);
   };
   struct alignas(16) float3
   {
      float x, y, z;
      float3() : x(0), y(0), z(0) {}
      explicit float3(float a) : x(a), y(a), z(a) {}
      float3(float a, float b, float c) : x(a), y(b), z(c) {}
      explicit float3(const int3& v) : x((float)v.x), y((float)v.y), z((float)v.z) {}
      float& operator[](int i) { return (&x)[i]; }
      float operator[](int i) const { return (&x)[i]; }
   };
   inline int3::int3(const float3& v) : x((int)v.x), y((int)v.y), z((int)v.z) {}
   struct alignas(16) float4
   {
      float x, y, z, w;
      float4() : x(0), y(0), z(0), w(0) {}
      explicit float4(float a) : x(a), y(a), z(a), w(a) {}
      float4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
      float4(const float3& v, float d) : x(v.x), y(v.y), z(v.z), w(d) {}
      float& operator[](int i) { return (&x)[i]; }
      float operator[](int i) const { return (&x)[i]; }
   };
   struct alignas(16) int4
   {
      int x, y, z, w;
      int4() : x(0), y(0), z(0), w(0) {}
      int4(int a, int b, int c, int d) : x(a), y(b), z(c), w(d) {}
   };
#define SIM_OP3(op)                                                                                         \
   inline float3 operator op(const float3& a, const float3& b) { return { a.x op b.x, a.y op b.y, a.z op b.z }; } \
   inline float3 operator op(const float3& a, float b) { return { a.x op b, a.y op b, a.z op b }; }         \
   inline float3 operator op(float a, const float3& b) { return { a op b.x, a op b.y, a op b.z }; }         \
   inline float3& operator op##=(float3& a, const float3& b) { a = a op b; return a; }                      \
   inline float3& operator op##=(float3& a, float b) { a = a op b; return a; }                              \
   inline float4 operator op(const float4& a, const float4& b) { return { a.x op b.x, a.y op b.y, a.z op b.z, a.w op b.w }; } \
   inline float4 operator op(const float4& a, float b) { return { a.x op b, a.y op b, a.z op b, a.w op b }; } \
   inline float4 operator op(float a, const float4& b) { return { a op b.x, a op b.y, a op b.z, a op b.w }; } \
   inline float4& operator op##=(float4& a, const float4& b) { a = a op b; return a; }                      \
   inline float4& operator op##=(float4& a, float b) { a = a op b; return a; }
   SIM_OP3(+) SIM_OP3(-) SIM_OP3(*) SIM_OP3(/)
#undef SIM_OP3
   inline float3 operator-(const float3& a) { return { -a.x, -a.y, -a.z }; }
   inline int3 operator+(const int3& a, const int3& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
   inline float3 xyz(const float4& v) { return { v.x, v.y, v.z }; }
   inline float min(float a, float b) { return b < a ? b : a; }
   inline float max(float a, float b) { return a < b ? b : a; }
   inline int min(int a, int b) { return b < a ? b : a; }
   inline int max(int a, int b) { return a < b ? b : a; }
   inline uint min(uint a, uint b) { return b < a ? b : a; }
   inline uint max(uint a, uint b) { return a < b ? b : a; }
   inline float clamp(float v, float a, float b) { return min(max(v, a), b); }
   inline int clamp(int v, int a, int b) { return min(max(v, a), b); }
   inline float mix(float a, float b, float t) { return a + (b - a) * t; }
   inline float3 mix(const float3& a, const float3& b, float t) { return a + (b - a) * t; }
   inline float4 mix(const float4& a, const float4& b, float t) { return a + (b - a) * t; }
   inline float dot(const float3& a, const float3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
   inline float3 cross(const float3& a, const float3& b)
   {
      return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
   }
   inline float length(const float3& a) { return std::sqrt(dot(a, a)); }
   inline float3 floor(const float3& a) { return { std::floor(a.x), std::floor(a.y), std::floor(a.z) }; }
   inline float3 clamp(const float3& v, const float3& a, const float3& b)
   {
      return { clamp(v.x, a.x, b.x), clamp(v.y, a.y, b.y), clamp(v.z, a.z, b.z) };
   }
   inline float fract(float x) { return x - std::floor(x); }
   using std::sqrt; using std::sin; using std::cos; using std::exp; using std::log; using std::pow;
   using std::fabs; using std::floor; using std::abs;
}

// What Metal sees before the shared text: the names C++ gets from above.
static const char* const kSimPrelude =
   "#include <metal_stdlib>\nusing namespace metal;\n"
   "inline float3 xyz(float4 v) { return v.xyz; }\n";

// SIM_SHARED(NAME, code): the code compiled here as C++ in namespace simshared, and NAME, its text, for
// Metal. Keep each block under 16 000 characters (MSVC's longest string). A constants struct holds
// `enum { kSimConstants = 1 };` so it can be passed as an argument.
#define SIM_SHARED(NAME, ...)                 \
   namespace simshared { __VA_ARGS__ }        \
   static const char* const NAME = #__VA_ARGS__;
