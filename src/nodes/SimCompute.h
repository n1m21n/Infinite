#pragma once

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

// The shared compute core of the simulation nodes (PLAN_SIM_10X D0.2).
//
// A solver's kernels are written once, in the common part of C++ and the Metal
// shading language, inside SIM_SHARED (SimShared.h). On a Mac with Metal they
// run on the graphics chip; everywhere else the same functions run on the CPU
// cores through SimThreads. A solver only ever talks to Batch.
//
// Rules that keep a run the same every time:
//   - a kernel writes only its own slots, or adds whole numbers with atomics
//     (integer sums do not depend on their order; float sums do);
//   - Run() calls happen one after another: each sees what the last one wrote.
namespace simc
{
   // True when kernels run on the graphics chip. INFINITE_SIM_CPU=1 turns it off.
   bool OnGpu();

   // Memory both the CPU and the graphics chip see (one copy on Apple silicon).
   // Read or write Data() only when no batch that uses it is in flight.
   class Buffer
   {
   public:
      // Grows (or shrinks a lot) to `bytes`; contents are lost when it moves. Zeroed when new.
      bool Ensure(size_t bytes);
      void Release();
      void* Data() const { return mData; }
      template <typename T> T* As() const { return (T*)mData; }
      size_t Bytes() const { return mBytes; }
      template <typename T> bool Upload(const std::vector<T>& v)
      {
         if (!Ensure(std::max<size_t>(16, v.size() * sizeof(T))))
            return false;
         Copy(v.data(), v.size() * sizeof(T));
         return true;
      }
      void Copy(const void* from, size_t bytes);
      void* Native() const { return mNative.get(); }   // id<MTLBuffer>

   private:
      std::shared_ptr<void> mNative;
      void* mData = nullptr;
      size_t mBytes = 0;
   };

   // A kernel argument, in slot order: a buffer (with a byte offset), or a small constant struct.
   struct Arg
   {
      const Buffer* buffer = nullptr;
      size_t offset = 0;
      const void* bytes = nullptr;
      size_t size = 0;
      Arg(const Buffer& b, size_t off = 0) : buffer(&b), offset(off) {}
      template <typename T, typename = decltype(T::kSimConstants)>
      Arg(const T& c) : bytes(&c), size(sizeof(T)) {}
   };

   typedef void (*CpuFn)(void* const* args, size_t begin, size_t end);

   // Kernels sharing one source text; compiled once, the first time one runs.
   class Program
   {
   public:
      explicit Program(std::initializer_list<const char*> sources);
      const std::vector<const char*>& Sources() const { return mSources; }
      std::shared_ptr<void> native;   // id<MTLLibrary>
      bool tried = false;

   private:
      std::vector<const char*> mSources;
   };

   struct Kernel
   {
      Program* program;
      const char* name;
      CpuFn cpu;
      size_t minPerSlice;             // CPU: smallest slice worth a thread
      std::shared_ptr<void> native;   // id<MTLComputePipelineState>
      size_t width = 0;
   };

   // Kernel calls in order. Commit() hands them to the graphics chip and returns; Wait() returns when
   // they are done. On the CPU each Run() happens right away.
   class Batch
   {
   public:
      // `cpu`: run on the processor even with a graphics chip (small work, where handing over costs more).
      explicit Batch(bool cpu = false);
      ~Batch();
      Batch(const Batch&) = delete;
      Batch& operator=(const Batch&) = delete;
      void Run(Kernel& k, size_t count, std::initializer_list<Arg> args);
      void Commit();
      bool Wait();

   private:
      struct Impl;
      std::unique_ptr<Impl> mImpl;
   };

   // The first kernel that failed to build or run, empty while none has.
   const std::string& LastError();

   // Lets a kernel function `void k(device T* a, constant P& c, ..., uint id)` run from an argument list.
   template <typename T> struct CpuArg;
   template <typename T> struct CpuArg<T*> { static T* Get(void* p) { return (T*)p; } };
   template <typename T> struct CpuArg<T&> { static T& Get(void* p) { return *(T*)p; } };
   template <typename Tuple, typename F, size_t... I>
   inline void CpuLoop(F fn, void* const* a, size_t begin, size_t end, std::index_sequence<I...>)
   {
      for (size_t i = begin; i < end; i++)
         fn(CpuArg<typename std::tuple_element<I, Tuple>::type>::Get(a[I])..., (unsigned int)i);
   }
   template <typename... A>
   constexpr size_t ArgCount(void (*)(A...)) { return sizeof...(A); }
   template <typename... A>
   std::tuple<A...> ArgTuple(void (*)(A...));
}

// SIM_KERNEL(program, function): a Kernel for a function written in SIM_SHARED.
#define SIM_KERNEL(PROGRAM, FN) SIM_KERNEL_N(PROGRAM, FN, 1024)
#define SIM_KERNEL_N(PROGRAM, FN, SLICE)                                                                        \
   simc::Kernel { &PROGRAM, #FN, [](void* const* a, size_t b, size_t e) {                                       \
      using Tuple = decltype(simc::ArgTuple(&simshared::FN));                                                   \
      simc::CpuLoop<Tuple>(&simshared::FN, a, b, e, std::make_index_sequence<std::tuple_size<Tuple>::value - 1>()); \
   }, SLICE, nullptr, 0 }
