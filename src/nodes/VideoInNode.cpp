#include "VideoInNode.h"
#include "platform/NoDevices.h"
#include <chrono>

#include "gl3.h"
#include "BenchReport.h"
#include <algorithm>

const std::vector<std::string>& VideoInNode::ResolutionNames()
{
   static const std::vector<std::string> sNames = {
      "Auto",
      "1080p",
      "720p",
      "480p"
   };
   return sNames;
}

// No camera scan here: the node picker builds every node type to test its inputs, and a scan (AVFoundation, slow with a
// Continuity camera near) on each one hung a cable drop. The list loads when the camera opens or the dropdown shows.
VideoInNode::VideoInNode() = default;

VideoInNode::~VideoInNode()
{
   CloseCamera();
   if (mTex != 0)
      glDeleteTextures(1, &mTex);
}

void VideoInNode::RefreshDevices()
{
   // At most every 2 s: the parameter panel asks each frame it is open.
   const auto now = std::chrono::steady_clock::now();
   if (mDevicesScanned && now - mDevicesAt < std::chrono::seconds(2))
      return;
   mDevicesScanned = true;
   mDevicesAt = now;
   if (!Platform::gNoDevices)
      mCachedDevices = Platform::CameraListDevices();
}

void VideoInNode::CloseCamera()
{
   if (mCamera != nullptr)
   {
      Platform::CameraClose(mCamera);
      mCamera = nullptr;
   }
}

std::string VideoInNode::ResolveDeviceId()
{
   if (!deviceId.empty())
      return deviceId;

   // Empty deviceId means "auto-pick". Resolve it against the currently known
   // devices rather than passing it straight through to Platform::CameraOpen,
   // whose two platform implementations disagree on what empty means (macOS
   // falls back to AVFoundation's own default; Windows treats it as a hard
   // failure). Match whatever the UI dropdown is already showing as selected.
   if (mCachedDevices.empty())
      RefreshDevices();

   for (const auto& dev : mCachedDevices)
   {
      if (dev.isDefault)
         return dev.uniqueId;
   }

   if (!mCachedDevices.empty())
      return mCachedDevices[0].uniqueId;

   return "";
}

void VideoInNode::ReopenCamera()
{
   CloseCamera();
   if (!active)
      return;

   std::string err;
   Platform::CameraResolution res = (resolution >= 0 && resolution < (int)Platform::CameraResolution::Count)
      ? (Platform::CameraResolution)resolution
      : Platform::CameraResolution::Auto;

   mCamera = Platform::CameraOpen(ResolveDeviceId(), res, mirror, err);
   if (mCamera == nullptr)
   {
      mLastError = err;
   }
   else
   {
      mLastError.clear();
   }
}

bool VideoInNode::IsRunning() const
{
   return Platform::CameraIsRunning(mCamera);
}

void VideoInNode::EnsurePlaceholder()
{
   if (mTex != 0)
      return;

   const int kSize = 256;
   std::vector<unsigned char> pixels((size_t)kSize * kSize * 4);
   for (int y = 0; y < kSize; y++)
   {
      for (int x = 0; x < kSize; x++)
      {
         bool checker = ((x / 32) + (y / 32)) % 2 == 0;
         unsigned char v = checker ? 70 : 40;
         size_t i = ((size_t)y * kSize + x) * 4;
         pixels[i + 0] = v;
         pixels[i + 1] = (unsigned char)(v + 10);
         pixels[i + 2] = (unsigned char)(v + 30);
         pixels[i + 3] = 255;
      }
   }

   glGenTextures(1, &mTex);
   glBindTexture(GL_TEXTURE_2D, mTex);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
   glBindTexture(GL_TEXTURE_2D, 0);

   mWidth = kSize;
   mHeight = kSize;
   mTexWidth = kSize;
   mTexHeight = kSize;
   mHasPlaceholder = true;
}

unsigned int VideoInNode::GetOutputTexture()
{
   EnsurePlaceholder();
   return mTex;
}

void VideoInNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;

   EnsurePlaceholder();

   const bool configChanged = (active != mLastActive ||
                               deviceId != mLastDeviceId ||
                               resolution != mLastResolution ||
                               mirror != mLastMirror);

   if (configChanged)
   {
      if (!active)
      {
         CloseCamera();
      }
      else if (mCamera != nullptr && deviceId == mLastDeviceId)
      {
         if (mirror != mLastMirror)
            Platform::CameraSetMirror(mCamera, mirror);
         if (resolution != mLastResolution)
         {
            Platform::CameraResolution res = (resolution >= 0 && resolution < (int)Platform::CameraResolution::Count)
               ? (Platform::CameraResolution)resolution
               : Platform::CameraResolution::Auto;
            Platform::CameraSetResolution(mCamera, res);
         }
      }
      else
      {
         ReopenCamera();
      }

      mLastActive = active;
      mLastDeviceId = deviceId;
      mLastResolution = resolution;
      mLastMirror = mirror;
   }

   if (mCamera == nullptr && active && !mLastError.empty())
   {
      // Retry periodically if waiting for permission
      static int sRetryCounter = 0;
      if (++sRetryCounter % 60 == 0)
      {
         ReopenCamera();
      }
   }

   if (mCamera != nullptr)
   {
      if (!mBench && Bench::MediaIoEnabled().load(std::memory_order_relaxed))
         mBench = std::make_unique<Bench::MediaCameraCounters>();
      const double benchReadStartMs = mBench ? Bench::MediaNowMs() : 0.0;
      int w = 0;
      int h = 0;
      unsigned long long frameSeq = 0;
      if (Platform::CameraReadFrame(mCamera, mFrame, w, h, frameSeq) && !mFrame.empty())
      {
         if (w > 0 && h > 0)
         {
            // Non-null only inside the B8 fixture's cook stage, whose own GPU
            // query is off while it is set.
            Bench::ConditionalGpuStageTimer benchGpu(mBench ? Bench::NodeGpuRing() : nullptr, "camera_upload", frameId);
            glBindTexture(GL_TEXTURE_2D, mTex);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            // A camera's frame size is fixed once opened, so this is a full
            // reallocation only on the first real frame (replacing the
            // placeholder) or an actual device/resolution change - every
            // other frame reuses the allocation via glTexSubImage2D, same
            // pattern as VideoSourceNode's clip-decode upload.
            if (mTexWidth != w || mTexHeight != h || mHasPlaceholder)
            {
               glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, mFrame.data());
               mTexWidth = w;
               mTexHeight = h;
            }
            else
            {
               glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, mFrame.data());
            }
            glBindTexture(GL_TEXTURE_2D, 0);
            benchGpu.Stop();
            if (mBench && frameSeq != mBench->lastSeq)
            {
               const double nowMs = Bench::MediaNowMs();
               mBench->readUploadMs.push_back(nowMs - benchReadStartMs);
               if (mBench->lastFrameMs >= 0.0)
                  mBench->intervalMs.push_back(nowMs - mBench->lastFrameMs);
               else
                  mBench->firstFrameMs = nowMs;
               mBench->lastFrameMs = nowMs;
               mBench->lastSeq = frameSeq;
               mBench->frames++;
            }

            mWidth = w;
            mHeight = h;
            mHasPlaceholder = false;
            mRevision = NextTextureRevision();
            mLastError.clear();
         }
      }
   }
}

NodeIssue VideoInNode::Issue() const
{
   if (!active || mCamera != nullptr || mLastError.empty())
      return {};
   // The OS is asked at most once a second: this runs while the node is drawn.
   static auto lastAsk = std::chrono::steady_clock::time_point{};
   static Platform::CameraAuthorization cached = Platform::CameraAuthorization::Authorized;
   const auto now = std::chrono::steady_clock::now();
   if (now - lastAsk > std::chrono::seconds(1))
   {
      cached = Platform::CameraAuthorizationStatus();
      lastAsk = now;
   }
   if (cached == Platform::CameraAuthorization::Denied || cached == Platform::CameraAuthorization::Restricted)
      return NodeIssue::Err("Camera access is off for Infinite, so there is no picture. Allow it in your system's privacy settings "
                            "(Camera), then switch this node off and on. Your patch is unchanged.");
   return NodeIssue::Warn("The camera didn't start: " + NodeIssues::FirstLine(mLastError) +
                          ". Check it is connected and not in use by another app. Your patch is unchanged.");
}
