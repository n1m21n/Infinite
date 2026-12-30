// What graphics a hosted Mac gives: a Metal device that runs a kernel, and which OpenGL renderers answer.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <OpenGL/OpenGL.h>
#include <OpenGL/CGLRenderers.h>
#include <OpenGL/gl3.h>
#include <cstdio>

static bool Gl(const char* what, const CGLPixelFormatAttribute* want)
{
   CGLPixelFormatObj format = nullptr;
   GLint count = 0;
   CGLContextObj context = nullptr;
   const CGLError e = CGLChoosePixelFormat(want, &format, &count);
   if (e != kCGLNoError || format == nullptr)
   {
      printf("PROBE gl %s: none (%s)\n", what, CGLErrorString(e));
      return false;
   }
   if (CGLCreateContext(format, nullptr, &context) != kCGLNoError || CGLSetCurrentContext(context) != kCGLNoError)
   {
      printf("PROBE gl %s: no context\n", what);
      return false;
   }
   printf("PROBE gl %s: %s / %s\n", what, glGetString(GL_RENDERER), glGetString(GL_VERSION));
   GLint units = 0;
   glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &units);
   printf("PROBE gl %s: %d texture units per fragment shader\n", what, units);
   CGLSetCurrentContext(nullptr);
   return true;
}

int main()
{
   @autoreleasepool
   {
      bool metal = false;
      id<MTLDevice> d = MTLCreateSystemDefaultDevice();
      if (d == nil)
         printf("PROBE metal: no device\n");
      else
      {
         NSError* err = nil;
         id<MTLLibrary> lib = [d newLibraryWithSource:@"kernel void k(device int* a [[buffer(0)]], uint i [[thread_position_in_grid]]) { a[i] = int(i) * 3; }" options:nil error:&err];
         id<MTLComputePipelineState> p = lib ? [d newComputePipelineStateWithFunction:[lib newFunctionWithName:@"k"] error:&err] : nil;
         if (p != nil)
         {
            id<MTLBuffer> b = [d newBufferWithLength:4096 options:MTLResourceStorageModeShared];
            id<MTLCommandBuffer> c = [[d newCommandQueue] commandBuffer];
            id<MTLComputeCommandEncoder> e = [c computeCommandEncoder];
            [e setComputePipelineState:p];
            [e setBuffer:b offset:0 atIndex:0];
            [e dispatchThreads:MTLSizeMake(1024, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
            [e endEncoding];
            [c commit];
            [c waitUntilCompleted];
            metal = ((int*)b.contents)[1023] == 3069;
         }
         printf("PROBE metal: %s, kernel %s\n", d.name.UTF8String, metal ? "ran" : "FAILED");
      }
      const CGLPixelFormatAttribute hard[] = { kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_GL4_Core, kCGLPFAAccelerated,
                                               kCGLPFAAllowOfflineRenderers, (CGLPixelFormatAttribute)0 };
      const CGLPixelFormatAttribute soft[] = { kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_GL4_Core, kCGLPFARendererID,
                                               (CGLPixelFormatAttribute)kCGLRendererGenericFloatID, (CGLPixelFormatAttribute)0 };
      const bool h = Gl("hardware", hard);
      const bool s = Gl("software", soft);
      if (FILE* f = fopen("probe.env", "w"))
      {
         fprintf(f, "HW_GL=%d\nSW_GL=%d\nMETAL=%d\n", h, s, metal);
         fclose(f);
      }
   }
}
