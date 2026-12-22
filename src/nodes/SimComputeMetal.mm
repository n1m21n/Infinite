// The simulation compute core on Metal, with the CPU path for a machine (or a
// run, INFINITE_SIM_CPU=1) without it.
#import <Metal/Metal.h>

#include "SimCompute.h"
#include "SimShared.h"
#include "SimThreads.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace simc
{
   namespace
   {
      std::string gError;
      struct Gpu
      {
         id<MTLDevice> dev = nil;
         id<MTLCommandQueue> queue = nil;
         Gpu()
         {
            const char* off = getenv("INFINITE_SIM_CPU");
            if (off != nullptr && *off && *off != '0')
               return;
            dev = MTLCreateSystemDefaultDevice();
            // One copy of memory for both sides is what the solvers count on.
            if (dev != nil && !dev.hasUnifiedMemory)
               dev = nil;
            queue = dev != nil ? [dev newCommandQueue] : nil;
            if (queue == nil)
               dev = nil;
         }
      };
      Gpu& G() { static Gpu g; return g; }

      void Fail(const char* what, NSError* err)
      {
         if (!gError.empty())
            return;
         gError = std::string(what) + ": " + (err ? err.localizedDescription.UTF8String : "failed");
         fprintf(stderr, "sim compute: %s\n", gError.c_str());
      }

      id<MTLComputePipelineState> Pipeline(Kernel& k)
      {
         if (k.native)
            return (__bridge id<MTLComputePipelineState>)k.native.get();
         Program& p = *k.program;
         if (!p.tried)
         {
            p.tried = true;
            std::string src = kSimPrelude;
            for (const char* s : p.Sources())
               (src += s) += "\n";
            NSError* err = nil;
            id<MTLLibrary> lib = [G().dev newLibraryWithSource:[NSString stringWithUTF8String:src.c_str()] options:nil error:&err];
            if (lib == nil)
               Fail(k.name, err);
            else
               p.native = std::shared_ptr<void>((void*)CFBridgingRetain(lib), CFRelease);
         }
         if (!p.native)
            return nil;
         id<MTLFunction> fn = [(__bridge id<MTLLibrary>)p.native.get() newFunctionWithName:[NSString stringWithUTF8String:k.name]];
         NSError* err = nil;
         id<MTLComputePipelineState> pso = fn ? [G().dev newComputePipelineStateWithFunction:fn error:&err] : nil;
         if (pso == nil)
         {
            Fail(k.name, err);
            return nil;
         }
         k.width = std::min<size_t>(pso.maxTotalThreadsPerThreadgroup, 256);
         k.native = std::shared_ptr<void>((void*)CFBridgingRetain(pso), CFRelease);
         return pso;
      }
   }

   bool OnGpu() { return G().dev != nil; }
   const std::string& LastError() { return gError; }

   bool Buffer::Ensure(size_t bytes)
   {
      if (mData != nullptr && mBytes >= bytes && mBytes <= bytes * 4 + 65536)
         return true;
      Release();
      if (OnGpu())
      {
         id<MTLBuffer> b = [G().dev newBufferWithLength:std::max<size_t>(bytes, 16) options:MTLResourceStorageModeShared];
         if (b == nil)
            return false;
         memset(b.contents, 0, b.length);
         mData = b.contents;
         mNative = std::shared_ptr<void>((void*)CFBridgingRetain(b), CFRelease);
      }
      else
      {
         void* raw = calloc(1, bytes + 16);   // 16-byte aligned on macOS
         if (raw == nullptr)
            return false;
         mData = raw;
         mNative = std::shared_ptr<void>(raw, free);
      }
      mBytes = bytes;
      return true;
   }
   void Buffer::Release() { mNative.reset(); mData = nullptr; mBytes = 0; }
   void Buffer::Copy(const void* from, size_t bytes) { if (bytes) memcpy(mData, from, std::min(bytes, mBytes)); }

   Program::Program(std::initializer_list<const char*> sources) : mSources(sources) {}

   struct Batch::Impl
   {
      id<MTLCommandBuffer> cb = nil;
      id<MTLComputeCommandEncoder> enc = nil;
      id<MTLComputePipelineState> bound = nil;
      bool failed = false;
      bool cpu = false;
   };
   Batch::Batch(bool cpu) : mImpl(new Impl) { mImpl->cpu = cpu || !OnGpu(); }
   Batch::~Batch() { Commit(); Wait(); }

   void Batch::Run(Kernel& k, size_t count, std::initializer_list<Arg> args)
   {
      if (count == 0)
         return;
      if (mImpl->cpu)
      {
         void* p[31];
         int n = 0;
         for (const Arg& a : args)
            p[n++] = a.buffer ? (void*)((char*)a.buffer->Data() + a.offset) : (void*)a.bytes;
         SimThreads::ParallelFor(count, k.minPerSlice, [&](size_t b, size_t e) { k.cpu(p, b, e); });
         return;
      }
      id<MTLComputePipelineState> pso = Pipeline(k);
      if (pso == nil)
      {
         mImpl->failed = true;
         return;
      }
      if (mImpl->enc == nil)
      {
         mImpl->cb = [G().queue commandBuffer];
         mImpl->enc = [mImpl->cb computeCommandEncoder];   // serial: each call sees the last one's writes
         mImpl->bound = nil;
      }
      if (mImpl->bound != pso)
         [mImpl->enc setComputePipelineState:pso];
      mImpl->bound = pso;
      NSUInteger i = 0;
      for (const Arg& a : args)
      {
         if (a.buffer)
            [mImpl->enc setBuffer:(__bridge id<MTLBuffer>)a.buffer->Native() offset:a.offset atIndex:i];
         else
            [mImpl->enc setBytes:a.bytes length:a.size atIndex:i];
         i++;
      }
      [mImpl->enc dispatchThreads:MTLSizeMake(count, 1, 1) threadsPerThreadgroup:MTLSizeMake(std::min(count, k.width), 1, 1)];
   }

   void Batch::Commit()
   {
      if (mImpl->enc == nil)
         return;
      [mImpl->enc endEncoding];
      mImpl->enc = nil;
      [mImpl->cb commit];
   }

   bool Batch::Wait()
   {
      Commit();
      if (mImpl->cb != nil)
      {
         [mImpl->cb waitUntilCompleted];
         if (mImpl->cb.status == MTLCommandBufferStatusError)
         {
            Fail("command", mImpl->cb.error);
            mImpl->failed = true;
         }
         mImpl->cb = nil;
      }
      const bool ok = !mImpl->failed;
      mImpl->failed = false;
      return ok;
   }
}
