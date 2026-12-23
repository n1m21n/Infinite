// The simulation compute core without a graphics chip: the same kernels on the
// CPU cores. On a Mac SimComputeMetal.mm supplies these instead.
#include "SimCompute.h"
#include "SimThreads.h"

#if !defined(__APPLE__)

#include <cstdlib>
#include <cstring>

namespace simc
{
   bool OnGpu() { return false; }

   bool Buffer::Ensure(size_t bytes)
   {
      if (mData != nullptr && mBytes >= bytes && mBytes <= bytes * 4 + 65536)
         return true;
      // 16-byte aligned: the kernels' float4 needs it.
      char* raw = (char*)calloc(1, bytes + 32);
      if (raw == nullptr)
         return false;
      mNative = std::shared_ptr<void>(raw, free);
      mData = (void*)(((uintptr_t)raw + 15) & ~(uintptr_t)15);
      mBytes = bytes;
      return true;
   }
   void Buffer::Release() { mNative.reset(); mData = nullptr; mBytes = 0; }
   void Buffer::Copy(const void* from, size_t bytes) { if (bytes) memcpy(mData, from, std::min(bytes, mBytes)); }

   Program::Program(std::initializer_list<const char*> sources) : mSources(sources) {}

   struct Batch::Impl {};
   Batch::Batch(bool) {}
   Batch::~Batch() {}
   void Batch::Run(Kernel& k, size_t count, std::initializer_list<Arg> args)
   {
      void* p[16];
      int n = 0;
      for (const Arg& a : args)
         p[n++] = a.buffer ? (void*)((char*)a.buffer->Data() + a.offset) : (void*)a.bytes;
      SimThreads::ParallelFor(count, k.minPerSlice, [&](size_t b, size_t e) { k.cpu(p, b, e); });
   }
   void Batch::Commit() {}
   bool Batch::Wait() { return true; }
   const std::string& LastError() { static std::string none; return none; }
}

#endif
