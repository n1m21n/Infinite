// Windows implementation of the Platform facade's video surface, replacing
// AVFoundation:
//
//   - Video decode: IMFSourceReader on a dedicated decode thread, output
//     forced to 32bpp RGB and swizzled to RGBA8 row-flipped for GL, exactly
//     what the AVAssetReader path delivered. The thread keeps a few frames
//     decoded ahead of the position the render thread publishes; seeking
//     backwards repositions the reader and forward-decodes from the nearest
//     keyframe - which is how Video nodes loop, and why it must not happen
//     on the render thread.
//   - Camera: MFEnumDeviceSources for enumeration; each open runs a dedicated
//     capture thread that continuously pulls frames into a latest-frame slot
//     guarded by a mutex (the UI drains at its own pace via CameraReadFrame).
//     Resolution changes are applied by the thread between frames so the
//     reader is never touched concurrently.
//   - Recorder: IMFSinkWriter into MP4 with H.264 video. The app hands us
//     glReadPixels-ordered RGBA8 (bottom-up); we flip and swizzle to the
//     top-down BGRA the encoder's converter wants. Audio muxing covers both
//     modes OutputNode uses: a decoded file track written at Stop (looped or
//     truncated to the video duration), and live PCM streamed in through
//     RecorderAppendAudio during the take.
//   - InspectMovie: a throwaway source reader over the finished file.
//
// Every entry point wraps its work in an MfScope: Media Foundation itself
// reference-counts MFStartup/MFShutdown pairs, so nesting scopes across the
// video/camera/recorder surfaces is safe.

#include "../Platform.h"
#include "BenchMediaIo.h"

#include "WinCommon.h"
#include "core/Provenance.h"

#include <codecapi.h> // eAVEncH264VProfile_High
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <chrono>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")

namespace
{
   // Nested MFStartup calls are refcounted inside MF; this just keeps every
   // entry/exit pair matched on all paths.
   struct MfScope
   {
      bool ok = false;
      MfScope()
      {
         ok = SUCCEEDED(MFStartup(MF_VERSION));
      }
      ~MfScope()
      {
         if (ok)
            MFShutdown();
      }
   };

   // COM init for the calling thread; matches AudioDeviceWin's pattern,
   // including tolerating a thread the JUCE plugin backend already put in STA
   // (RPC_E_CHANGED_MODE): Media Foundation works in either apartment, so use
   // the existing one and only CoUninitialize an init that was ours.
   struct ComScope
   {
      bool ok = false;
      bool owned = false;
      ComScope()
      {
         const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
         if (SUCCEEDED(hr)) { ok = true; owned = true; }
         else if (hr == RPC_E_CHANGED_MODE) { ok = true; owned = false; }
      }
      ~ComScope()
      {
         if (owned)
            CoUninitialize();
      }
   };

   template <typename T>
   void SafeRelease(T** p)
   {
      if (*p != nullptr)
      {
         (*p)->Release();
         *p = nullptr;
      }
   }

   // Reads an MF_MT_FRAME_SIZE UINT64 attribute.
   void UnpackFrameSize(UINT64 packed, UINT32& outWidth, UINT32& outHeight)
   {
      outWidth = (UINT32)(packed >> 32);
      outHeight = (UINT32)(packed & 0xFFFFFFFF);
   }

   bool MajorTypeIs(IMFMediaType* type, const GUID& category)
   {
      GUID major {};
      return type != nullptr && SUCCEEDED(type->GetGUID(MF_MT_MAJOR_TYPE, &major)) &&
             major == category;
   }

   // Copies one decoded RGB32 buffer (top-down rows, byte order B,G,R,X) into
   // an RGBA8 GL texture buffer (bottom-up). `mirrorX` flips columns too.
   void Rgb32ToRgbaFlipped(const unsigned char* src, LONG pitch, int width, int height,
                           bool mirrorX, std::vector<unsigned char>& out)
   {
      out.resize((size_t)width * height * 4);
      const size_t rowBytes = (size_t)width * 4;
      for (int y = 0; y < height; y++)
      {
         const unsigned char* srcRow = src + (size_t)y * pitch;
         unsigned char* dstRow = out.data() + (size_t)(height - 1 - y) * rowBytes;
         for (int x = 0; x < width; x++)
         {
            const unsigned char* s = srcRow + (size_t)x * 4;
            unsigned char* d = dstRow + (size_t)x * 4;
            if (mirrorX)
               d = dstRow + (size_t)(width - 1 - x) * 4;
            d[0] = s[2]; // R
            d[1] = s[1]; // G
            d[2] = s[0]; // B
            d[3] = 255;
         }
      }
   }

   // Copies caller-supplied bottom-up pixels into a top-down BGRA8 staging
   // row layout for the sink writer's input type. `isBgra` selects between
   // the native path (the caller's glReadPixels already came back BGRA8, so
   // this is a pure row-reverse copy) and the fallback where it's RGBA8 and
   // still needs a per-pixel channel swizzle alongside the flip.
   void BgraBottomUpToTopDown(const unsigned char* src, int width, int height,
                              bool isBgra, std::vector<unsigned char>& out)
   {
      out.resize((size_t)width * height * 4);
      const size_t rowBytes = (size_t)width * 4;
      if (isBgra)
      {
         for (int y = 0; y < height; y++)
         {
            const unsigned char* srcRow = src + (size_t)(height - 1 - y) * rowBytes;
            memcpy(out.data() + (size_t)y * rowBytes, srcRow, rowBytes);
         }
         return;
      }
      for (int y = 0; y < height; y++)
      {
         const unsigned char* srcRow = src + (size_t)(height - 1 - y) * rowBytes;
         unsigned char* dstRow = out.data() + (size_t)y * rowBytes;
         for (int x = 0; x < width; x++)
         {
            dstRow[x * 4 + 0] = srcRow[x * 4 + 2];
            dstRow[x * 4 + 1] = srcRow[x * 4 + 1];
            dstRow[x * 4 + 2] = srcRow[x * 4 + 0];
            dstRow[x * 4 + 3] = 255;
         }
      }
   }

   // Wraps a contiguous system-memory block as an IMFSample for WriteSample.
   IMFMediaBuffer* BufferFromMemory(BYTE* data, DWORD size)
   {
      IMFMediaBuffer* buffer = nullptr;
      if (FAILED(MFCreateMemoryBuffer(size, &buffer)))
         return nullptr;
      BYTE* dst = nullptr;
      if (FAILED(buffer->Lock(&dst, nullptr, nullptr)))
      {
         buffer->Release();
         return nullptr;
      }
      memcpy(dst, data, size);
      buffer->Unlock();
      if (FAILED(buffer->SetCurrentLength(size)))
      {
         buffer->Release();
         return nullptr;
      }
      return buffer;
   }

   LONGLONG FrameNumberToHns(long long frame, double fps)
   {
      return (LONGLONG)((double)frame * 10000000.0 / fps);
   }

   // Attributes for source reader creation that turn on the Video Processor
   // MFT (MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING). Without this,
   // a reader can only hand out whatever subtype the raw decoder produces
   // (e.g. NV12 for H.264); a later SetCurrentMediaType asking for RGB32
   // fails with MF_E_INVALIDMEDIATYPE since there's no MFT to do the
   // conversion. Returns nullptr on failure - callers fall back to no
   // attributes rather than failing the open outright.
   IMFAttributes* CreateAdvancedVideoProcessingAttributes()
   {
      IMFAttributes* attrs = nullptr;
      if (FAILED(MFCreateAttributes(&attrs, 1)))
         return nullptr;
      if (FAILED(attrs->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE)))
      {
         SafeRelease(&attrs);
         return nullptr;
      }
      return attrs;
   }

   // ---- video decode ---------------------------------------------------------
   //
   // Decoding runs on a dedicated thread, exactly like the camera path below:
   // the render thread only ever publishes a target position and picks up
   // whatever is already decoded. That is deliberate - VideoFrameAt used to
   // call ReadSample synchronously from the node's CookIfNeeded, so every
   // millisecond of decode cost (and every keyframe seek on a loop wrap) came
   // straight off the frame budget. Now a slow file makes the picture lag, not
   // the whole app.
   //
   // The decode thread also owns the MFStartup/CoInitializeEx pair for the
   // handle's lifetime. VideoFrameAt used to open an MfScope *and* a ComScope
   // per rendered frame; the refcounts never reached zero, so that was pure
   // per-frame overhead on the render thread.

   // How many decoded frames the thread keeps queued ahead of the render
   // thread. Four 1080p frames is ~32MB, and it is enough to ride out a
   // keyframe seek without stalling the picture.
   constexpr size_t kVideoReadaheadFrames = 4;

   // One-millisecond slop so float round-trip through the node's param doesn't
   // force a spurious seek when the same timestamp comes back.
   constexpr LONGLONG kVideoEpsilonHns = 10000;

   // How far ahead of the decoder the requested position has to land before
   // seeking beats decoding straight through - a scrub, or a loop wrap on a
   // clip long enough that the wrap is a forward jump. One second.
   constexpr LONGLONG kVideoForwardSeekHns = 10000000;

   // Used only as a deliberately-out-of-range seek target when probing for a
   // duration MF wouldn't report directly (see VideoThreadMain). Media
   // Foundation clamps an out-of-range SetCurrentPosition to the end of the
   // stream rather than failing, which is exactly the behaviour the probe
   // relies on. ~1,000,000 hours - far beyond any real media file.
   constexpr LONGLONG kVideoDurationProbeHns = 1000000LL * 3600LL * 10000000LL;

   struct DecodedVideoFrame
   {
      LONGLONG timeHns = -1;
      std::vector<unsigned char> pixels;
   };

   // Attributes for the video source reader.
   //
   // MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS lets the reader instantiate the
   // GPU's H.264/HEVC decoder MFT instead of decoding on the CPU. Without it
   // every frame of a 1080p clip is a software decode on this thread - which
   // is the single biggest gap against the macOS path, where VideoToolbox
   // decodes in hardware.
   //
   // MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING turns on the Video
   // Processor MFT. Without it a reader can only hand out whatever subtype the
   // decoder produces (NV12 for H.264); the SetCurrentMediaType asking for
   // RGB32 in ConfigureVideoOutputType then fails with MF_E_INVALIDMEDIATYPE.
   // It is a *software* colour converter, so it is not free - but taking it
   // out means accepting NV12 and converting on the GPU, which changes what
   // the node hands downstream. See the comment on VideoFrameAt.
   //
   // Hardware transforms are set best-effort: if the attribute is refused we
   // still want the advanced-processing one, and if attribute creation fails
   // altogether the caller opens with no attributes rather than failing.
   IMFAttributes* CreateVideoReaderAttributes()
   {
      IMFAttributes* attrs = nullptr;
      if (FAILED(MFCreateAttributes(&attrs, 2)))
         return nullptr;
      if (FAILED(attrs->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE)))
      {
         SafeRelease(&attrs);
         return nullptr;
      }
      attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
      return attrs;
   }

   struct VideoHandleMf
   {
      // Touched only on the decode thread, from thread start to thread exit.
      IMFSourceReader* reader = nullptr;
      std::wstring widePath;

      // Written by the decode thread before it publishes `running`, read by
      // everyone afterwards - the release/acquire pair on `running` makes the
      // plain members safe.
      int width = 0;
      int height = 0;
      LONG stride = 0; // negotiated RGB32 row pitch; negative means bottom-up
      double durationSeconds = 0.0;

      // Render thread -> decode thread.
      std::atomic<long long> targetHns{ 0 };

      // Newest timestamp pulled from the reader since the last seek, or -1.
      // Decode thread only, except that VideoDecodeIsCatchingUp reads it to
      // answer "has the decoder got as far as the caller is asking for".
      std::atomic<long long> decodeHeadHns{ -1 };

      // Decode thread -> render thread.
      std::mutex mutex;
      std::condition_variable cv;
      std::deque<DecodedVideoFrame> ready;    // ascending timeHns
      std::vector<DecodedVideoFrame> recycle; // spent buffers, reused so decode never reallocates
      // Timestamp of the newest frame actually handed to the render thread
      // since the last seek, or -1. This - not the queue, which normally runs
      // ahead of it - is what says whether the caller has gone backwards.
      LONGLONG deliveredHns = -1;

      std::thread thread;
      std::atomic<bool> stop{ false };
      std::atomic<bool> running{ false };
      std::atomic<bool> threadDone{ false };
      // Set when the reader has no more frames for the current position, and
      // cleared by a seek. Read by VideoDecodeIsCatchingUp so an offline
      // stepper can tell "not decoded yet" from "there is nothing more".
      std::atomic<bool> endOfStream{ false };
      // Written by the decode thread before threadDone's release store.
      std::string error;

      // B8 bench only (nullptr otherwise). Created before the decode thread
      // starts, which is the only writer of its decode-side fields.
      std::unique_ptr<Bench::MediaDecodeStats> bench;

      ~VideoHandleMf()
      {
         stop.store(true, std::memory_order_release);
         cv.notify_all();
         // joinable() is the only correct predicate - a thread that failed to
         // open still has to be joined, or ~thread() calls std::terminate().
         if (thread.joinable())
            thread.join();
      }
   };

   bool ConfigureVideoOutputType(VideoHandleMf* video, std::string& outError)
   {
      IMFMediaType* type = nullptr;
      HRESULT hr = MFCreateMediaType(&type);
      if (SUCCEEDED(hr))
         hr = type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
      if (SUCCEEDED(hr))
         hr = type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
      if (SUCCEEDED(hr))
         hr = type->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
      if (SUCCEEDED(hr))
         hr = type->SetUINT32(MF_MT_INTERLACE_MODE, (UINT32)MFVideoInterlace_Progressive);
      if (SUCCEEDED(hr))
         hr = video->reader->SetCurrentMediaType(
            MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type);
      SafeRelease(&type);

      if (FAILED(hr))
      {
         outError = WinCommon::HrToString("selecting decoded video format", hr);
         return false;
      }

      // Read back what the reader settled on for frame size.
      IMFMediaType* actual = nullptr;
      hr = video->reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &actual);
      if (FAILED(hr))
      {
         outError = WinCommon::HrToString("reading negotiated video format", hr);
         return false;
      }
      UINT64 size64 = 0;
      actual->GetUINT64(MF_MT_FRAME_SIZE, &size64);
      UnpackFrameSize(size64, (UINT32&)video->width, (UINT32&)video->height);

      // Some paths through the Video Processor MFT report a negative
      // (bottom-up) default stride rather than a tightly-packed positive
      // one - never assume width * 4.
      UINT32 strideU32 = 0;
      if (SUCCEEDED(actual->GetUINT32(MF_MT_DEFAULT_STRIDE, &strideU32)))
         video->stride = (LONG)strideU32;
      else
         video->stride = (LONG)video->width * 4;
      SafeRelease(&actual);
      return true;
   }

   // The decoder renegotiated its output mid-stream (a hardware decoder MFT
   // can do this after its first frames). Re-read the row pitch; the frame
   // size is published to other threads and sizes every buffer, so a change
   // there is reported as an error rather than followed.
   bool RefreshVideoOutputType(VideoHandleMf* video, std::string& outError)
   {
      IMFMediaType* actual = nullptr;
      HRESULT hr = video->reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &actual);
      if (FAILED(hr))
      {
         outError = WinCommon::HrToString("reading renegotiated video format", hr);
         return false;
      }
      UINT64 size64 = 0;
      actual->GetUINT64(MF_MT_FRAME_SIZE, &size64);
      UINT32 w = 0, h = 0;
      UnpackFrameSize(size64, w, h);
      UINT32 strideU32 = 0;
      const bool haveStride = SUCCEEDED(actual->GetUINT32(MF_MT_DEFAULT_STRIDE, &strideU32));
      SafeRelease(&actual);
      if ((int)w != video->width || (int)h != video->height)
      {
         outError = "video frame size changed mid-stream";
         return false;
      }
      video->stride = haveStride ? (LONG)strideU32 : (LONG)video->width * 4;
      return true;
   }

   // Pulls the next sample through the reader. Returns:
   //   1 -> frame delivered into outPixels/outTimeHns
   //   2 -> no picture this call but the stream goes on (a stream tick, or
   //        the output type changed) - just read again
   //   0 -> clean end of stream
   //  -1 -> error, outError filled
   //
   // ReadSample hands back a null sample for a gap or a format change as well
   // as at the end. Treating every null as the end used to park the decoder
   // part-way through a clip, which then stalled offline renders.
   //
   // outPixels is a recycled buffer owned by the handle, so Rgb32ToRgbaFlipped's
   // resize is a no-op after the first frame. A fresh vector here meant a
   // width*height*4 allocation and free per decoded frame (~8MB at 1080p).
   int ReadNextVideoFrame(VideoHandleMf* video, std::vector<unsigned char>& outPixels,
                          LONGLONG& outTimeHns, std::string& outError)
   {
      IMFSample* sample = nullptr;
      DWORD flags = 0;
      HRESULT hr = video->reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr,
                                             &flags, nullptr, &sample);
      if (FAILED(hr))
      {
         outError = WinCommon::HrToString("video decode", hr);
         return -1;
      }
      if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
      {
         SafeRelease(&sample);
         return 0;
      }
      if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
      {
         if (!RefreshVideoOutputType(video, outError))
         {
            SafeRelease(&sample);
            return -1;
         }
      }
      if (sample == nullptr)
         return 2;

      LONGLONG timeHns = 0;
      sample->GetSampleTime(&timeHns);

      IMFMediaBuffer* buffer = nullptr;
      hr = sample->ConvertToContiguousBuffer(&buffer);
      if (FAILED(hr))
      {
         outError = WinCommon::HrToString("locking video frame", hr);
         SafeRelease(&sample);
         return -1;
      }

      BYTE* data = nullptr;
      hr = buffer->Lock(&data, nullptr, nullptr);
      if (SUCCEEDED(hr))
      {
         LONG stride = video->stride;
         const unsigned char* rowData = data;
         if (stride < 0)
         {
            // Bottom-up: the pointer already refers to the image's top-left
            // corner in display order once we walk backwards from the last
            // row, so shift to that row and flip the stride sign to walk
            // forward from there.
            rowData = data + stride * (video->height - 1);
            stride = -stride;
         }
         Rgb32ToRgbaFlipped(rowData, stride, video->width, video->height, false, outPixels);
         buffer->Unlock();
      }
      SafeRelease(&buffer);
      SafeRelease(&sample);
      if (FAILED(hr))
      {
         outError = WinCommon::HrToString("locking video frame", hr);
         return -1;
      }

      outTimeHns = timeHns;
      return 1;
   }

   // Opens the reader and then keeps `kVideoReadaheadFrames` decoded frames
   // queued ahead of whatever position the render thread last asked for.
   void VideoThreadMain(VideoHandleMf* video)
   {
      // Every exit path publishes threadDone last; VideoOpen waits on it
      // before touching video->error.
      struct DoneFlag
      {
         VideoHandleMf* video;
         ~DoneFlag() { video->threadDone.store(true, std::memory_order_release); }
      } done{ video };

      // Held for the whole life of the reader, on the thread that calls
      // ReadSample - never per frame.
      ComScope com;
      MfScope mf;
      if (!com.ok || !mf.ok)
      {
         video->error = "could not initialize Media Foundation";
         return;
      }

      IMFAttributes* readerAttrs = CreateVideoReaderAttributes();
      HRESULT hr =
         MFCreateSourceReaderFromURL(video->widePath.c_str(), readerAttrs, &video->reader);
      SafeRelease(&readerAttrs);
      if (FAILED(hr))
      {
         video->error = WinCommon::HrToString("opening video", hr);
         return;
      }

      PROPVARIANT position {};
      position.vt = VT_I8;
      position.hVal.QuadPart = 0;
      video->reader->SetCurrentPosition(GUID_NULL, position);

      if (!ConfigureVideoOutputType(video, video->error))
      {
         SafeRelease(&video->reader);
         return;
      }

      PROPVARIANT duration {};
      duration.vt = VT_EMPTY;
      if (SUCCEEDED(video->reader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE,
                                                            MF_PD_DURATION, &duration)) &&
          duration.vt == VT_I8)
         video->durationSeconds = (double)duration.hVal.QuadPart / 10000000.0;
      PropVariantClear(&duration);

      // Some fragmented/streamed containers don't surface MF_PD_DURATION
      // through the source reader's attribute passthrough even though the
      // underlying media source has it - this is a genuinely different query
      // (the presentation descriptor directly), not a retry of the one that
      // just failed. Left at 0.0 here means "duration truly unknown", which
      // the probe below still gets a shot at.
      if (video->durationSeconds <= 0.0)
      {
         IMFMediaSource* mediaSource = nullptr;
         if (SUCCEEDED(video->reader->GetServiceForStream(
                MF_SOURCE_READER_MEDIASOURCE, GUID_NULL, IID_PPV_ARGS(&mediaSource))) &&
             mediaSource != nullptr)
         {
            IMFPresentationDescriptor* pd = nullptr;
            if (SUCCEEDED(mediaSource->CreatePresentationDescriptor(&pd)) && pd != nullptr)
            {
               UINT64 durationHns = 0;
               if (SUCCEEDED(pd->GetUINT64(MF_PD_DURATION, &durationHns)) && durationHns > 0)
                  video->durationSeconds = (double)durationHns / 10000000.0;
               SafeRelease(&pd);
            }
            SafeRelease(&mediaSource);
         }
      }

      // Last resort: neither attribute query above returned a duration, but
      // the file may still be a real finite, seekable asset - some headers
      // just don't carry duration anywhere MF looks for it. Probe by seeking
      // far past any real end-of-file (MF clamps an out-of-range
      // SetCurrentPosition to the stream's actual end rather than failing)
      // and reading forward to the last sample's timestamp, then seeking
      // back to the start before the decode loop below begins. A genuinely
      // unbounded source (live/streaming, no fixed length) won't produce a
      // usable timestamp here, so durationSeconds correctly stays 0.0
      // ("unknown") rather than being forced into a bogus loop length -
      // VideoSourceNode::CookIfNeeded already treats <= 0.0 as "don't loop".
      if (video->durationSeconds <= 0.0)
      {
         PROPVARIANT probe {};
         probe.vt = VT_I8;
         probe.hVal.QuadPart = kVideoDurationProbeHns;
         if (SUCCEEDED(video->reader->SetCurrentPosition(GUID_NULL, probe)))
         {
            LONGLONG lastTimeHns = -1;
            std::vector<unsigned char> scratch;
            std::string probeError;
            // However many reads it takes to reach end-of-stream from
            // wherever MF actually clamped the seek to. This runs once at
            // open, off the render thread, so the cost is a non-issue.
            for (int i = 0; i < 8; ++i)
            {
               LONGLONG t = 0;
               const int got = ReadNextVideoFrame(video, scratch, t, probeError);
               if (got == 2)
                  continue;
               if (got <= 0)
                  break;
               lastTimeHns = t;
            }
            if (lastTimeHns > 0)
               video->durationSeconds = (double)lastTimeHns / 10000000.0;

            // Restore the position the decode loop below expects to start
            // from - the probe must not leave the reader parked at the end.
            PROPVARIANT reset {};
            reset.vt = VT_I8;
            reset.hVal.QuadPart = 0;
            video->reader->SetCurrentPosition(GUID_NULL, reset);
         }
      }

      if (video->width <= 0 || video->height <= 0)
      {
         video->error = "video has no decodable picture";
         SafeRelease(&video->reader);
         return;
      }

      video->running.store(true, std::memory_order_release);

      // Where the reader was last told to go. A seek lands on the keyframe
      // before it, so the frames that follow are behind this position until
      // the decoder has worked forward to it.
      LONGLONG lastSeekHns = 0;

      while (!video->stop.load(std::memory_order_acquire))
      {
         const LONGLONG target =
            (LONGLONG)video->targetHns.load(std::memory_order_acquire);

         // A jump far enough forward that decoding every intervening frame
         // would take longer than seeking to the nearest keyframe. Small gaps
         // stay on the sequential path, which is both exact and cheaper.
         // Measured from the seek position as well as the decode head: right
         // after a seek the head sits back at the keyframe, and judging the
         // gap from there alone re-seeked to the same keyframe forever
         // whenever keyframes were over a second apart.
         LONGLONG decodeHead =
            (LONGLONG)video->decodeHeadHns.load(std::memory_order_acquire);
         const bool jumpedForward =
            decodeHead >= 0 && target > std::max(decodeHead, lastSeekHns) + kVideoForwardSeekHns;

         bool needSeek = false;
         size_t queued = 0;
         {
            std::lock_guard<std::mutex> lock(video->mutex);
            queued = video->ready.size();
            // Compare against what was last *delivered*, never against the
            // queue: the queue deliberately runs a few frames ahead of the
            // render thread, so its front is normally later than the target
            // even during ordinary forward playback.
            needSeek = jumpedForward || (video->deliveredHns >= 0 &&
                                         target < video->deliveredHns - kVideoEpsilonHns);
            if (needSeek)
            {
               // Everything queued belongs to the old position - recycle it
               // rather than freeing, so the buffers come straight back.
               while (!video->ready.empty())
               {
                  video->recycle.push_back(std::move(video->ready.front()));
                  video->ready.pop_front();
               }
               video->deliveredHns = -1;
               queued = 0;
            }
         }

         if (needSeek)
         {
            // Restart the reader at the requested position and forward-decode
            // from the nearest keyframe. Backwards is the loop path, and the
            // reason all of this belongs on this thread - a GOP decode used to
            // happen inside the render thread's frame.
            PROPVARIANT seek {};
            seek.vt = VT_I8;
            seek.hVal.QuadPart = target;
            if (FAILED(video->reader->SetCurrentPosition(GUID_NULL, seek)))
               break;
            lastSeekHns = target;
            // The local copy too: the old head would make the ordering guard
            // below throw away the first frame after a backwards seek.
            decodeHead = -1;
            video->decodeHeadHns.store(-1, std::memory_order_release);
            video->endOfStream.store(false, std::memory_order_release);
            if (video->bench)
            {
               video->bench->readerRestarts.fetch_add(1, std::memory_order_relaxed);
               video->bench->restartStartMs = Bench::MediaNowMs();
            }
         }

         if (video->endOfStream.load(std::memory_order_acquire) ||
             queued >= kVideoReadaheadFrames)
         {
            // Caught up (or out of file): sleep until the render thread moves
            // the target or drains a frame. The timeout keeps a missed
            // notification from parking the decoder forever.
            std::unique_lock<std::mutex> lock(video->mutex);
            video->cv.wait_for(lock, std::chrono::milliseconds(4));
            continue;
         }

         // Take a spent buffer if one is going; otherwise this is one of the
         // first few frames and the allocation is a one-off.
         DecodedVideoFrame frame;
         {
            std::lock_guard<std::mutex> lock(video->mutex);
            if (!video->recycle.empty())
            {
               frame = std::move(video->recycle.back());
               video->recycle.pop_back();
            }
         }

         LONGLONG timeHns = 0;
         std::string error;
         const double benchDecodeStartMs = video->bench ? Bench::MediaNowMs() : 0.0;
         const int got = ReadNextVideoFrame(video, frame.pixels, timeHns, error);
         if (video->bench && got > 0)
         {
            const double endMs = Bench::MediaNowMs();
            video->bench->decodeMs.Push(endMs - benchDecodeStartMs);
            video->bench->decoded.fetch_add(1, std::memory_order_relaxed);
            if (video->bench->restartStartMs >= 0.0)
            {
               video->bench->loopDecodeMs.Push(endMs - video->bench->restartStartMs);
               video->bench->restartStartMs = -1.0;
            }
         }
         if (got == 2)
         {
            std::lock_guard<std::mutex> lock(video->mutex);
            video->recycle.push_back(std::move(frame));
            continue;
         }
         if (got <= 0)
         {
            // Clean end of stream, or a decode error mid-stream: stop pulling
            // and keep serving whatever is queued, so the picture holds rather
            // than going black. A later backwards seek clears this.
            video->endOfStream.store(true, std::memory_order_release);
            std::lock_guard<std::mutex> lock(video->mutex);
            video->recycle.push_back(std::move(frame));
            continue;
         }

         // Guard against non-monotonic timestamps from sloppy containers: the
         // queue has to stay ascending for the render thread's pick to work.
         if (decodeHead >= 0 && timeHns < decodeHead)
         {
            std::lock_guard<std::mutex> lock(video->mutex);
            video->recycle.push_back(std::move(frame));
            continue;
         }
         video->decodeHeadHns.store((long long)timeHns, std::memory_order_release);
         frame.timeHns = timeHns;

         std::lock_guard<std::mutex> lock(video->mutex);
         video->ready.push_back(std::move(frame));
      }

      video->running.store(false, std::memory_order_release);
      if (video->reader != nullptr)
      {
         video->reader->Flush(0);
         SafeRelease(&video->reader);
      }
   }
}

namespace Platform
{
   VideoHandle* VideoOpen(const std::string& path, std::string& outError)
   {
      outError.clear();

      auto* video = new VideoHandleMf();
      video->widePath = WinCommon::Utf8ToWide(path);
      if (Bench::MediaIoEnabled().load(std::memory_order_relaxed))
         video->bench = std::make_unique<Bench::MediaDecodeStats>(); // nominalFps stays 0: MF is not asked

      try
      {
         video->thread = std::thread(VideoThreadMain, video);
      }
      catch (...)
      {
         delete video;
         outError = "could not start video decode thread";
         return nullptr;
      }

      // Wait for the decode thread's verdict so open errors surface through
      // this call's outError, the way the synchronous open used to. Same
      // handshake CameraOpen uses.
      for (int waitedMs = 0; waitedMs < 4000; waitedMs += 25)
      {
         if (video->running.load(std::memory_order_acquire))
            return reinterpret_cast<VideoHandle*>(video);
         if (video->threadDone.load(std::memory_order_acquire))
            break; // thread failed during setup; error is published
         Sleep(25);
      }

      if (video->running.load(std::memory_order_acquire))
         return reinterpret_cast<VideoHandle*>(video);
      outError = video->error.empty() ? std::string("could not open video") : video->error;
      delete video; // dtor signals stop and joins
      return nullptr;
   }

   void VideoClose(VideoHandle* handle)
   {
      delete reinterpret_cast<VideoHandleMf*>(handle);
   }

   int VideoWidth(VideoHandle* handle)
   {
      auto* video = reinterpret_cast<VideoHandleMf*>(handle);
      return video != nullptr ? video->width : 0;
   }

   int VideoHeight(VideoHandle* handle)
   {
      auto* video = reinterpret_cast<VideoHandleMf*>(handle);
      return video != nullptr ? video->height : 0;
   }

   double VideoDuration(VideoHandle* handle)
   {
      auto* video = reinterpret_cast<VideoHandleMf*>(handle);
      return video != nullptr ? video->durationSeconds : 0.0;
   }

   // Non-blocking: publishes `seconds` for the decode thread and hands back the
   // newest already-decoded frame at or before it, or returns false when the
   // decoder hasn't got there yet. False means "keep showing the previous
   // frame", which is what VideoSourceNode::CookIfNeeded already does with it -
   // and it is why a slow file no longer costs the whole app its frame rate.
   //
   // Pixels are still RGB32-converted on the CPU by the Video Processor MFT and
   // swizzled to RGBA by Rgb32ToRgbaFlipped. Moving to NV12 with the YUV->RGB
   // conversion in a shader would take both off the CPU, but it would need
   // VideoSourceNode to blit through its own RGBA FBO before handing a texture
   // downstream; that was deliberately not done here. Both costs now sit on the
   // decode thread rather than the render thread, and the hardware decoder MFT
   // (see CreateVideoReaderAttributes) removes the larger of the two.
   bool VideoFrameAt(VideoHandle* handle, double seconds, std::vector<unsigned char>& outPixels)
   {
      auto* video = reinterpret_cast<VideoHandleMf*>(handle);
      if (video == nullptr || seconds < 0.0)
         return false;

      const LONGLONG targetHns = (LONGLONG)(seconds * 10000000.0);
      video->targetHns.store((long long)targetHns, std::memory_order_release);

      bool produced = false;
      {
         std::lock_guard<std::mutex> lock(video->mutex);

         // Newest queued frame at or before the target. Frames are popped as
         // they're delivered, so anything handed out here is by definition new.
         size_t pick = video->ready.size();
         for (size_t i = 0; i < video->ready.size(); i++)
         {
            if (video->ready[i].timeHns > targetHns + kVideoEpsilonHns)
               break;
            pick = i;
         }

         if (pick < video->ready.size())
         {
            // Skipped frames (everything older than the pick) go back to the
            // buffer pool along with whatever the caller was holding.
            for (size_t i = 0; i < pick; i++)
               video->recycle.push_back(std::move(video->ready[i]));
            video->ready[pick].pixels.swap(outPixels);
            video->deliveredHns = video->ready[pick].timeHns;
            if (video->bench)
            {
               video->bench->dropped.fetch_add((uint32_t)pick, std::memory_order_relaxed);
               video->bench->deliveredPts = (double)video->deliveredHns / 10000000.0;
            }
            video->recycle.push_back(std::move(video->ready[pick]));
            video->ready.erase(video->ready.begin(),
                               video->ready.begin() + (std::ptrdiff_t)pick + 1);
            produced = true;
         }
      }

      // Either the target moved or the queue has room; in both cases the
      // decode thread has work to do.
      video->cv.notify_one();
      return produced;
   }

   Bench::MediaDecodeStats* VideoBenchStats(VideoHandle* handle)
   {
      auto* video = reinterpret_cast<VideoHandleMf*>(handle);
      return video != nullptr ? video->bench.get() : nullptr;
   }

   bool VideoDecodeIsCatchingUp(VideoHandle* handle)
   {
      auto* video = reinterpret_cast<VideoHandleMf*>(handle);
      if (video == nullptr || !video->running.load(std::memory_order_acquire))
         return false; // no decode thread to wait for
      // End of stream means no further frame is coming for this position, so a
      // caller that waited would wait forever. A backwards seek clears it.
      if (video->endOfStream.load(std::memory_order_acquire))
         return false;
      // Once the decoder has read past the requested position, the answer to
      // "is there a frame at or before it" is settled - a further wait would
      // never change it. This is the common case for a stepper running at a
      // finer grain than the clip's own frame rate.
      return video->decodeHeadHns.load(std::memory_order_acquire) <
             video->targetHns.load(std::memory_order_acquire);
   }

   // Decodes a video container's audio track in full, up front, into a
   // planar-float SampleBuffer - the same shape DecodeAudioFileToBuffer
   // (MediaDecodeWin.cpp) produces for a plain audio file, so downstream
   // (SampleSlotT, the sampler playback path) needs no second buffer type.
   // Mirrors VideoOpen's IMFSourceReader-over-URL pattern above, just
   // selecting the audio stream and MFAudioFormat_Float instead of the video
   // stream and RGB32. Main-thread only, matching the macOS AVAssetReader
   // path - not real-time safe.
   bool DecodeVideoAudioTrackToBuffer(const std::string& path, SampleBuffer& outBuffer, std::string& outError)
   {
      outError.clear();
      MfScope mf;
      ComScope com;
      if (!mf.ok || !com.ok)
      {
         outError = "could not initialize Media Foundation";
         return false;
      }

      IMFSourceReader* reader = nullptr;
      HRESULT hr = MFCreateSourceReaderFromURL(WinCommon::Utf8ToWide(path).c_str(), nullptr, &reader);
      if (FAILED(hr))
      {
         outError = WinCommon::HrToString("opening file", hr);
         return false;
      }

      // Selecting the audio stream fails when the container has none - that
      // is a normal case for a lot of VJ footage, not an error. Callers check
      // for exactly this string to tell the two apart.
      if (FAILED(reader->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE)))
      {
         SafeRelease(&reader);
         outError = "no audio track in this file";
         return false;
      }

      IMFMediaType* type = nullptr;
      hr = MFCreateMediaType(&type);
      if (SUCCEEDED(hr))
         hr = type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
      if (SUCCEEDED(hr))
         hr = type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
      if (SUCCEEDED(hr))
         hr = reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, type);
      SafeRelease(&type);
      if (FAILED(hr))
      {
         SafeRelease(&reader);
         outError = "no audio track in this file";
         return false;
      }

      IMFMediaType* actual = nullptr;
      hr = reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, &actual);
      if (FAILED(hr))
      {
         SafeRelease(&reader);
         outError = WinCommon::HrToString("reading negotiated audio format", hr);
         return false;
      }
      UINT32 channels = 0, sampleRate = 0;
      actual->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels);
      actual->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sampleRate);
      SafeRelease(&actual);
      if (channels == 0 || sampleRate == 0)
      {
         SafeRelease(&reader);
         outError = "unreadable audio format";
         return false;
      }

      // Read the whole track, interleaved (Media Foundation's float PCM
      // decoders always deliver interleaved), then deinterleave into
      // SampleBuffer's planar layout below.
      std::vector<float> interleaved;
      for (;;)
      {
         DWORD flags = 0;
         IMFSample* sample = nullptr;
         hr = reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &sample);
         if (FAILED(hr))
         {
            SafeRelease(&reader);
            outError = WinCommon::HrToString("audio decode", hr);
            return false;
         }
         if (flags & MF_SOURCE_READERF_ENDOFSTREAM || sample == nullptr)
         {
            SafeRelease(&sample);
            break;
         }

         IMFMediaBuffer* buffer = nullptr;
         hr = sample->ConvertToContiguousBuffer(&buffer);
         if (SUCCEEDED(hr))
         {
            BYTE* data = nullptr;
            DWORD dataLen = 0;
            if (SUCCEEDED(buffer->Lock(&data, nullptr, &dataLen)))
            {
               const float* samples = reinterpret_cast<const float*>(data);
               const size_t count = dataLen / sizeof(float);
               interleaved.insert(interleaved.end(), samples, samples + count);
               buffer->Unlock();
            }
            SafeRelease(&buffer);
         }
         SafeRelease(&sample);
      }
      SafeRelease(&reader);

      if (interleaved.empty())
      {
         outError = "failed to decode audio track";
         return false;
      }

      const int frames = (int)(interleaved.size() / channels);
      outBuffer.channels = (int)channels;
      outBuffer.numFrames = frames;
      outBuffer.sampleRate = (double)sampleRate;
      outBuffer.channelData.assign((size_t)channels * (size_t)frames, 0.0f);
      for (int i = 0; i < frames; i++)
         for (UINT32 ch = 0; ch < channels; ch++)
            outBuffer.channelData[(size_t)ch * (size_t)frames + i] = interleaved[(size_t)i * channels + ch];

      outError.clear();
      return true;
   }

   // ---- camera ---------------------------------------------------------------

   namespace
   {
      int TargetHeightForResolution(CameraResolution res)
      {
         switch (res)
         {
            case CameraResolution::Res1080p: return 1080;
            case CameraResolution::Res720p: return 720;
            case CameraResolution::Res480p: return 480;
            default: return 0; // Auto: take the best the sensor offers
         }
      }

      double NativeFrameRate(IMFMediaType* type)
      {
         UINT64 rate64 = 0;
         if (FAILED(type->GetUINT64(MF_MT_FRAME_RATE, &rate64)))
            return 0.0;
         UINT32 num = 0, den = 0;
         UnpackFrameSize(rate64, num, den); // same hi/lo packing as the frame size
         return den != 0 ? (double)num / (double)den : 0.0;
      }

      // FourCC of a video subtype for the log (MFVideoFormat_* GUIDs carry it
      // in Data1); the RGB formats carry a small D3DFORMAT number instead.
      std::string SubtypeName(const GUID& subtype)
      {
         const unsigned long fcc = subtype.Data1;
         if (fcc <= 0xFF)
            return "RGB" + std::to_string(fcc);
         std::string name;
         for (int i = 0; i < 4; i++)
         {
            const char c = (char)((fcc >> (8 * i)) & 0xFF);
            name += std::isprint((unsigned char)c) ? c : '?';
         }
         return name;
      }

      // Scores one native media type against what was asked for. Lower wins.
      // A frame rate under ~30 costs the most (that is what dropped frames
      // look like on stage), then the size: Auto prefers the largest frame,
      // explicit picks the closest height. Ties at the same size and rate go
      // to formats that need no decode (NV12, RGB), then MJPG, then the rest.
      // YUY2 at 720p and up goes last: it is the mode USB 2.0 capture sticks
      // advertise but cannot carry at full rate. The frame rate used to be
      // ignored and any uncompressed mode beat MJPG, so those sticks picked
      // their unusable 1080p YUY2 mode.
      long ScoreNativeType(IMFMediaType* type, int targetHeight)
      {
         UINT64 size64 = 0;
         if (FAILED(type->GetUINT64(MF_MT_FRAME_SIZE, &size64)))
            return LONG_MAX;
         UINT32 w = 0, h = 0;
         UnpackFrameSize(size64, w, h);
         if (w == 0 || h == 0 || h > 2160)
            return LONG_MAX;

         GUID subtype {};
         type->GetGUID(MF_MT_SUBTYPE, &subtype);

         long score = 0;
         const double fps = NativeFrameRate(type);
         if (fps > 0.0 && fps < 29.0)
            score += (long)((30.0 - fps) * 10000.0);
         if (targetHeight <= 0)
            score += (long)(2160 - h) * 10; // Auto: bigger is better
         else
            score += (long)std::abs((int)h - targetHeight) * 10;

         int rank;
         if (subtype == MFVideoFormat_NV12 || subtype == MFVideoFormat_RGB32 ||
             subtype == MFVideoFormat_ARGB32 || subtype == MFVideoFormat_RGB24)
            rank = 0;
         else if (subtype == MFVideoFormat_MJPG)
            rank = 1;
         else if (subtype == MFVideoFormat_YUY2 && h < 720)
            rank = 2;
         else
            rank = 3;
         return score * 4 + rank;
      }

      // Picks the best native type and asks the reader for it converted to
      // RGB32. Returns false with outError if nothing usable exists.
      bool ConfigureCameraFormat(IMFSourceReader* reader, CameraResolution res,
                                 UINT32& outWidth, UINT32& outHeight, LONG& outStride,
                                 std::string& outError)
      {
         const int targetHeight = TargetHeightForResolution(res);
         long bestScore = LONG_MAX;
         DWORD bestIndex = 0;
         bool haveBest = false;

         for (DWORD i = 0;; i++)
         {
            IMFMediaType* native = nullptr;
            const HRESULT hr = reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                                                          i, &native);
            if (hr == MF_E_NO_MORE_TYPES)
               break;
            if (FAILED(hr))
               break;
            const long score = MajorTypeIs(native, MFMediaType_Video)
                                  ? ScoreNativeType(native, targetHeight)
                                  : LONG_MAX;
            if (score != LONG_MAX)
            {
               // The device's real mode list, so a "wrong mode" report can be
               // read from the log instead of guessed at.
               UINT64 size64 = 0;
               native->GetUINT64(MF_MT_FRAME_SIZE, &size64);
               UINT32 w = 0, h = 0;
               UnpackFrameSize(size64, w, h);
               GUID subtype {};
               native->GetGUID(MF_MT_SUBTYPE, &subtype);
               std::fprintf(stderr, "[camera] mode %lu: %ux%u %.2f fps %s\n", (unsigned long)i,
                            w, h, NativeFrameRate(native), SubtypeName(subtype).c_str());
            }
            if (score < bestScore)
            {
               bestScore = score;
               bestIndex = i;
               haveBest = true;
            }
            SafeRelease(&native);
         }
         if (!haveBest)
         {
            outError = "camera offers no usable video format";
            return false;
         }
         std::fprintf(stderr, "[camera] using mode %lu\n", (unsigned long)bestIndex);

         IMFMediaType* native = nullptr;
         HRESULT hr = reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                                                 bestIndex, &native);
         if (SUCCEEDED(hr))
         {
            // Same frame geometry the sensor produces; only ask for the pixel
            // format we can swizzle. The reader inserts a color converter -
            // but never a scaler - which is why the size comes from native
            // types rather than being requested outright.
            hr = native->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            if (SUCCEEDED(hr))
               hr = native->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
            if (SUCCEEDED(hr))
               hr = reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                                                nullptr, native);
         }
         SafeRelease(&native);
         if (FAILED(hr))
         {
            outError = WinCommon::HrToString("configuring camera format", hr);
            return false;
         }

         IMFMediaType* actual = nullptr;
         UINT64 size64 = 0;
         UINT32 strideU32 = 0;
         bool haveStride = false;
         if (SUCCEEDED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                                                   &actual)))
         {
            actual->GetUINT64(MF_MT_FRAME_SIZE, &size64);
            // Same rule as the file-decode path above: MF's video processor and
            // hardware decoders routinely pad each row out to an alignment
            // boundary, so the real stride is whatever MF_MT_DEFAULT_STRIDE
            // says, not width * 4. Assuming the packed value read every row
            // from a slightly wrong offset, with the error accumulating down
            // the image - the classic progressively-sheared frame. Widths that
            // happen to be well aligned (1920, 1280) looked fine, which is
            // exactly why this survived casual testing; 854x480 did not.
            haveStride = SUCCEEDED(actual->GetUINT32(MF_MT_DEFAULT_STRIDE, &strideU32));
            SafeRelease(&actual);
         }
         UnpackFrameSize(size64, outWidth, outHeight);
         outStride = haveStride ? (LONG)strideU32 : (LONG)outWidth * 4;
         return true;
      }

      struct CameraHandleMf
      {
         std::wstring symbolicLink;
         CameraResolution resolution = CameraResolution::Auto;

         std::thread thread;
         std::mutex frameMutex; // guards pixels/w/h/seq and lastReadSeq below
         std::vector<unsigned char> pixels;
         int width = 0;
         int height = 0;
         unsigned long long seq = 0;
         unsigned long long lastReadSeq = 0;

         std::atomic<bool> mirrorX{ false };
         std::atomic<int> pendingResolution{ -1 }; // CameraResolution value or -1
         std::atomic<bool> stop{ false };
         std::atomic<bool> running{ false };
         // Written by the capture thread, read by CameraOpen after threadDone's
         // release store - the release/acquire chain makes the plain string safe.
         std::string error;
         std::atomic<bool> threadDone{ false };

         // Who frees the handle (ReleaseCameraHandle). 0: capture thread still
         // running. 1: the thread has made its last access, the closer frees
         // it. 2: the closer gave up waiting and detached; the thread frees it.
         std::atomic<int> handoff{ 0 };

         ~CameraHandleMf()
         {
            stop.store(true, std::memory_order_release);
            if (thread.joinable())
               thread.join();
         }
      };

      void CameraThreadMain(CameraHandleMf* cam)
      {
         // Every exit path through this function publishes threadDone last;
         // CameraOpen waits on it before touching cam->error.
         struct DoneFlag
         {
            CameraHandleMf* cam;
            ~DoneFlag()
            {
               cam->threadDone.store(true, std::memory_order_release);
               // Last access to cam unless this thread owns it now.
               if (cam->handoff.exchange(1, std::memory_order_acq_rel) == 2)
                  delete cam;
            }
         } done{ cam };

         ComScope com;
         MfScope mf;
         IMFMediaSource* source = nullptr;
         IMFSourceReader* reader = nullptr;

         auto fail = [&](const char* what, HRESULT hr) {
            cam->error = WinCommon::HrToString(what, hr);
            cam->running.store(false, std::memory_order_release);
         };

         if (!com.ok || !mf.ok)
         {
            cam->error = "could not initialize Media Foundation";
            cam->running.store(false, std::memory_order_release);
            return;
         }

         IMFAttributes* attrs = nullptr;
         HRESULT hr = MFCreateAttributes(&attrs, 2);
         if (SUCCEEDED(hr))
            hr = attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                                MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
         if (SUCCEEDED(hr))
            hr = attrs->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK,
                                  cam->symbolicLink.c_str());
         if (SUCCEEDED(hr))
            hr = MFCreateDeviceSource(attrs, &source);
         SafeRelease(&attrs);
         if (FAILED(hr))
         {
            fail("opening camera", hr);
            return;
         }

         IMFAttributes* readerAttrs = CreateAdvancedVideoProcessingAttributes();
         hr = MFCreateSourceReaderFromMediaSource(source, readerAttrs, &reader);
         SafeRelease(&readerAttrs);
         if (FAILED(hr))
         {
            fail("wrapping camera in a source reader", hr);
            source->Shutdown();
            SafeRelease(&source);
            return;
         }

         UINT32 w = 0, h = 0;
         LONG stride = 0;
         CameraResolution applied = cam->resolution;
         if (!ConfigureCameraFormat(reader, cam->resolution, w, h, stride, cam->error))
         {
            cam->running.store(false, std::memory_order_release);
            SafeRelease(&reader);
            source->Shutdown();
            SafeRelease(&source);
            return;
         }

         cam->running.store(true, std::memory_order_release);

         while (!cam->stop.load(std::memory_order_acquire))
         {
            // Apply a queued resolution change between frames, where nobody
            // else can be touching the reader.
            const int wanted = cam->pendingResolution.load(std::memory_order_acquire);
            if (wanted >= 0 && wanted != (int)applied && wanted < (int)CameraResolution::Count)
            {
               UINT32 nw = 0, nh = 0;
               LONG nstride = 0;
               std::string err;
               if (ConfigureCameraFormat(reader, (CameraResolution)wanted, nw, nh, nstride, err))
               {
                  applied = (CameraResolution)wanted;
                  // w/h must move with the stride. They used to keep the old
                  // frame size, so the first sample after a switch (say
                  // 1600x1200 -> 1080p) was converted using the old height
                  // against a smaller buffer - an out-of-bounds read that
                  // killed the app the moment a fixed resolution was chosen.
                  w = nw;
                  h = nh;
                  stride = nstride;
                  std::lock_guard<std::mutex> lock(cam->frameMutex);
                  cam->width = (int)nw;
                  cam->height = (int)nh;
               }
               cam->pendingResolution.store(-1, std::memory_order_release);
            }

            IMFSample* sample = nullptr;
            DWORD flags = 0;
            hr = reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags,
                                    nullptr, &sample);
            if (FAILED(hr))
            {
               cam->error = WinCommon::HrToString("camera read", hr);
               break;
            }
            if (sample == nullptr)
               continue;

            IMFMediaBuffer* buffer = nullptr;
            if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer)))
            {
               BYTE* data = nullptr;
               DWORD curLen = 0;
               if (SUCCEEDED(buffer->Lock(&data, nullptr, &curLen)) &&
                   (size_t)curLen < (size_t)std::abs(stride != 0 ? stride : (LONG)(w * 4)) * (size_t)h)
               {
                  // Buffer is smaller than the size we think it is (a format
                  // change in flight): drop the frame rather than read past it.
                  buffer->Unlock();
               }
               else if (data != nullptr)
               {
                  // Negotiated stride, never an assumed width * 4. A negative
                  // value means bottom-up, which is RGB32's default and what
                  // the "Flipped" in this helper already handles.
                  std::vector<unsigned char> rgba;
                  Rgb32ToRgbaFlipped(data, stride != 0 ? stride : (LONG)(w * 4), (int)w, (int)h,
                                     cam->mirrorX.load(std::memory_order_relaxed), rgba);
                  buffer->Unlock();

                  std::lock_guard<std::mutex> lock(cam->frameMutex);
                  cam->pixels.swap(rgba);
                  cam->width = (int)w;
                  cam->height = (int)h;
                  cam->seq++;
               }
               SafeRelease(&buffer);
            }
            SafeRelease(&sample);

            // Re-read the negotiated size if a resolution change landed. The
            // stride has to be re-read with it: a new frame size renegotiates
            // the row padding too, and a stale stride shears every frame after
            // the switch.
            IMFMediaType* actual = nullptr;
            UINT64 size64 = 0;
            if (SUCCEEDED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                                                      &actual)))
            {
               actual->GetUINT64(MF_MT_FRAME_SIZE, &size64);
               UINT32 strideU32 = 0;
               const bool haveStride =
                  SUCCEEDED(actual->GetUINT32(MF_MT_DEFAULT_STRIDE, &strideU32));
               SafeRelease(&actual);
               UnpackFrameSize(size64, w, h);
               stride = haveStride ? (LONG)strideU32 : (LONG)w * 4;
            }
         }

         cam->running.store(false, std::memory_order_release);
         SafeRelease(&reader);
         source->Shutdown();
         SafeRelease(&source);
      }
   }

   namespace
   {
      // Stops the capture thread and frees the handle without ever blocking
      // on a device. A live camera returns from ReadSample within a frame; a
      // capture card that stopped sending can block it indefinitely, and the
      // handle's destructor used to join that thread - closing Video In, or
      // quitting with it open, froze the app. After 1.5 s the thread is
      // detached and frees the handle itself if the read ever returns.
      // Calling IMFMediaSource::Shutdown from here to unblock it is not an
      // option: with a ReadSample pending on the capture thread it can
      // deadlock too (Ricardo Palmieri's fork, 25867bab).
      void ReleaseCameraHandle(CameraHandleMf* cam)
      {
         cam->stop.store(true, std::memory_order_release);
         for (int waitedMs = 0; waitedMs < 1500; waitedMs += 5)
         {
            if (cam->handoff.load(std::memory_order_acquire) == 1)
            {
               delete cam; // joins a thread that has already finished
               return;
            }
            Sleep(5);
         }
         cam->thread.detach();
         if (cam->handoff.exchange(2, std::memory_order_acq_rel) == 1)
         {
            delete cam; // finished between the last check and the detach
            return;
         }
         std::fprintf(stderr, "[camera] closed with the capture thread still blocked (detached)\n");
      }
   }

   // Media Foundation capture has no per-app consent prompt to trigger; a
   // camera blocked in Windows privacy settings fails in CameraOpen instead.
   CameraAuthorization CameraAuthorizationStatus()
   {
      return CameraAuthorization::Authorized;
   }

   std::vector<CameraDeviceInfo> CameraListDevices()
   {
      std::vector<CameraDeviceInfo> devices;
      ComScope com;
      MfScope mf;
      if (!com.ok || !mf.ok)
         return devices;

      IMFAttributes* attrs = nullptr;
      if (FAILED(MFCreateAttributes(&attrs, 1)) ||
          FAILED(attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                                MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID)))
      {
         SafeRelease(&attrs);
         return devices;
      }

      IMFActivate** activates = nullptr;
      UINT32 count = 0;
      if (SUCCEEDED(MFEnumDeviceSources(attrs, &activates, &count)))
      {
         for (UINT32 i = 0; i < count; i++)
         {
            CameraDeviceInfo info;
            WCHAR* name = nullptr;
            WCHAR* link = nullptr;
            UINT32 nameLen = 0, linkLen = 0;
            if (SUCCEEDED(activates[i]->GetAllocatedString(
                   MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &nameLen)))
               info.localizedName = WinCommon::WideToUtf8(name);
            if (SUCCEEDED(activates[i]->GetAllocatedString(
                   MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &link, &linkLen)))
               info.uniqueId = WinCommon::WideToUtf8(link);
            CoTaskMemFree(name);
            CoTaskMemFree(link);
            info.isDefault = i == 0; // Windows has no system-default camera concept
            if (!info.uniqueId.empty())
               devices.push_back(info);
            activates[i]->Release();
         }
         CoTaskMemFree(activates);
      }
      SafeRelease(&attrs);
      return devices;
   }

   CameraHandle* CameraOpen(const std::string& deviceId, CameraResolution res, bool mirrorX,
                            std::string& outError)
   {
      outError.clear();
      if (deviceId.empty())
      {
         outError = "no camera selected";
         return nullptr;
      }

      auto* cam = new CameraHandleMf();
      cam->symbolicLink = WinCommon::Utf8ToWide(deviceId);
      cam->resolution = res;
      cam->mirrorX.store(mirrorX, std::memory_order_relaxed);

      try
      {
         cam->thread = std::thread(CameraThreadMain, cam);
      }
      catch (...)
      {
         delete cam;
         outError = "could not start camera thread";
         return nullptr;
      }

      // Wait briefly for the capture thread's verdict so open errors surface
      // through this call's outError like they did on macOS.
      for (int waitedMs = 0; waitedMs < 4000; waitedMs += 25)
      {
         if (cam->running.load(std::memory_order_acquire))
            return reinterpret_cast<CameraHandle*>(cam);
         if (cam->threadDone.load(std::memory_order_acquire))
            break; // thread failed during setup; error is published
         Sleep(25);
      }

      if (cam->running.load(std::memory_order_acquire))
         return reinterpret_cast<CameraHandle*>(cam);
      // cam->error is only safe to read once the thread has published
      // threadDone; a device still stuck opening is just "did not start".
      if (cam->threadDone.load(std::memory_order_acquire) && !cam->error.empty())
         outError = cam->error;
      else
         outError = "camera failed to start";
      ReleaseCameraHandle(cam);
      return nullptr;
   }

   void CameraClose(CameraHandle* handle)
   {
      if (handle != nullptr)
         ReleaseCameraHandle(reinterpret_cast<CameraHandleMf*>(handle));
   }

   bool CameraIsRunning(CameraHandle* handle)
   {
      auto* cam = reinterpret_cast<CameraHandleMf*>(handle);
      return cam != nullptr && cam->running.load(std::memory_order_acquire);
   }

   void CameraSetMirror(CameraHandle* handle, bool mirrorX)
   {
      auto* cam = reinterpret_cast<CameraHandleMf*>(handle);
      if (cam != nullptr)
         cam->mirrorX.store(mirrorX, std::memory_order_relaxed);
   }

   void CameraSetResolution(CameraHandle* handle, CameraResolution res)
   {
      auto* cam = reinterpret_cast<CameraHandleMf*>(handle);
      if (cam != nullptr && res >= CameraResolution::Auto && res < CameraResolution::Count)
         cam->pendingResolution.store((int)res, std::memory_order_release);
   }

   bool CameraReadFrame(CameraHandle* handle, std::vector<unsigned char>& outPixels,
                        int& outWidth, int& outHeight, unsigned long long& outFrameSeq)
   {
      auto* cam = reinterpret_cast<CameraHandleMf*>(handle);
      if (cam == nullptr)
         return false;

      std::lock_guard<std::mutex> lock(cam->frameMutex);
      if (cam->seq == cam->lastReadSeq || cam->pixels.empty())
         return false;
      cam->lastReadSeq = cam->seq;
      outPixels = cam->pixels;
      outWidth = cam->width;
      outHeight = cam->height;
      outFrameSeq = cam->seq;
      return true;
   }

   // ---- video recording ---------------------------------------------------

   namespace
   {
      // MF_SINK_WRITER_INVALID_STREAM_INDEX is an MIDL enum constant (0xffffffff).
      constexpr DWORD kInvalidStreamId = (DWORD)MF_SINK_WRITER_INVALID_STREAM_INDEX;
      constexpr int kFileAudioChunkFrames = 4096;

      struct RecorderHandleMf
      {
         IMFSinkWriter* writer = nullptr;
         DWORD videoStreamId = kInvalidStreamId;
         DWORD audioStreamId = kInvalidStreamId;

         int width = 0;
         int height = 0;
         double fps = 30.0;
         std::atomic<long long> frameCount { 0 }; // written only on the encoder thread

         // Whether frames handed to RecorderAppend are BGRA8 (the default,
         // matching a native glReadPixels) or RGBA8 (the caller's fallback).
         // Set once, before the first RecorderAppend of the take, by
         // RecorderSetInputIsBgra - never touched after that, so a plain read
         // on `worker` is safe.
         bool inputIsBgra = true;

         // Live-audio streaming mode (RecorderAppendAudio).
         double liveRate = 0.0;
         int liveChannels = 0;
         long long liveSamplesWritten = 0;

         // File-mux mode: decoded once at Start (the stream has to be added
         // to the writer before BeginWriting), then written at Stop when the
         // final video duration is known, looped or truncated to match.
         // WriteFileAudioTrack runs on the stopping thread, after the encoder
         // thread has been joined - not on the encoder thread.
         std::string audioPath;
         std::string outputPath; // kept so a cancelled take can delete its partial file
         bool loopAudio = true;
         SampleBuffer fileAudio;

         bool finalized = false;
         std::string stopError;

         // ---- encoder worker --------------------------------------------
         // The render thread (OutputNode) only ever touches queueMutex/
         // poolMutex and the atomics below; WriteSample and the RGBA->BGRA
         // swizzle run entirely on `worker`.
         // A frame-count cap is resolution-blind: 4 frames of slack was 33MB
         // at 1080p but only ~2MB at 320x240. A byte budget scales with
         // resolution instead. 256MB is a starting value, not a measured
         // one - it buys ~32 frames of elasticity at 1080p RGBA.
         static constexpr size_t kMaxQueueBytes = 256ull * 1024 * 1024;
         // Overridable per-instance for RecorderSetTestQueueByteBudget - see
         // the matching macOS comment in Platform.mm.
         size_t queueByteBudget = kMaxQueueBytes;

         struct QueuedFrame
         {
            std::vector<unsigned char> pixels;
            int repeatCount = 1;
         };

         std::mutex queueMutex;
         std::condition_variable queueCv;
         std::deque<QueuedFrame> frameQueue;
         size_t queuedBytes = 0; // guarded by queueMutex
         bool stopRequested = false;

         std::mutex poolMutex;
         std::vector<std::vector<unsigned char>> bufferPool;
         size_t poolBytes = 0; // guarded by poolMutex

         std::atomic<int> pendingCount { 0 };
         std::atomic<int> droppedCount { 0 };

         std::thread worker;

         // IMFSinkWriter::WriteSample calls must be serialized - previously
         // true by accident because every call came from the same (render)
         // thread; now video writes happen on `worker` while live audio
         // (RecorderAppendAudio) still writes from whichever thread the
         // caller is on, so both paths take this before touching `writer`.
         std::mutex writerMutex;

         ~RecorderHandleMf()
         {
            // Should already be stopped by RecorderStop by the time this
            // runs; this only covers the abnormal-teardown path (e.g. the
            // app exiting mid-recording without a clean Stop).
            {
               std::lock_guard<std::mutex> lock(queueMutex);
               stopRequested = true;
            }
            queueCv.notify_one();
            if (worker.joinable())
               worker.join();

            if (writer != nullptr)
            {
               if (!finalized)
                  writer->Finalize();
               SafeRelease(&writer);
            }
            MFShutdown(); // pairs the MFStartup in RecorderStart
         }
      };

      // Builds the H.264 output + RGB32 input pair for the video stream.
      bool ConfigureRecorderVideo(RecorderHandleMf* rec, std::string& outError)
      {
         IMFMediaType* outType = nullptr;
         IMFMediaType* inType = nullptr;
         HRESULT hr = MFCreateMediaType(&outType);
         if (SUCCEEDED(hr))
            hr = outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
         if (SUCCEEDED(hr))
            hr = outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
         if (SUCCEEDED(hr))
         {
            // Quality ladder: ~0.30 bits per pixel per frame, clamped to a
            // sane range. This is deliberately generous - Media Foundation's
            // H.264 encoder is noticeably weaker than VideoToolbox at the
            // same bitrate, and the material here (hard-edged pixel art, flat
            // colour fields, dithering, high-frequency generative detail) is
            // the worst case for a deblocking-heavy encoder. The old 0.08
            // gave 1080p30 barely 5 Mbps, which visibly mushed pixel art.
            // The encoder clamps further if it has to.
            const UINT32 bitrate = (UINT32)std::min(
               80000000.0, std::max(2000000.0,
                                    (double)rec->width * rec->height * rec->fps * 0.30));
            hr = outType->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
         }
         if (SUCCEEDED(hr))
         {
            // High profile enables 8x8 transform and CABAC. Baseline (the
            // default some MFTs pick) has neither, and costs real quality at
            // any bitrate. Not fatal if the encoder refuses it, so the result
            // is deliberately not folded into `hr`.
            outType->SetUINT32(MF_MT_MPEG2_PROFILE, (UINT32)eAVEncH264VProfile_High);
         }
         if (SUCCEEDED(hr))
            hr = outType->SetUINT64(MF_MT_FRAME_SIZE,
                                    ((UINT64)rec->width << 32) | (UINT32)rec->height);
         if (SUCCEEDED(hr))
            hr = outType->SetUINT64(MF_MT_FRAME_RATE,
                                    (UINT64)llround(rec->fps * 1000) << 32 | 1000);
         if (SUCCEEDED(hr))
            hr = outType->SetUINT32(MF_MT_INTERLACE_MODE,
                                    (UINT32)MFVideoInterlace_Progressive);
         if (SUCCEEDED(hr))
            hr = outType->SetUINT32(MF_MT_VIDEO_PRIMARIES, (UINT32)MFVideoPrimaries_BT709);
         if (SUCCEEDED(hr))
            hr = outType->SetUINT32(MF_MT_TRANSFER_FUNCTION, (UINT32)MFVideoTransFunc_709);
         if (SUCCEEDED(hr))
            hr = outType->SetUINT32(MF_MT_YUV_MATRIX, (UINT32)MFVideoTransferMatrix_BT709);
         if (SUCCEEDED(hr))
            hr = rec->writer->AddStream(outType, &rec->videoStreamId);

         if (SUCCEEDED(hr))
            hr = MFCreateMediaType(&inType);
         if (SUCCEEDED(hr))
            hr = inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
         if (SUCCEEDED(hr))
            hr = inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
         // Colorimetry of the RGB we hand in. MF_MT_YUV_MATRIX is deliberately
         // NOT set here: this type is MFVideoFormat_RGB32, which has no YUV
         // matrix, and SetInputMediaType can reject the unexpected attribute -
         // which would silently abort the whole recorder setup through the
         // SUCCEEDED(hr) chain below. The matrix belongs on outType only.
         // MFNominalRange_0_255 says our RGB is full range, so the converter
         // maps it to the encoder's studio-range luma rather than assuming it
         // was already 16-235 and crushing it a second time.
         if (SUCCEEDED(hr))
            hr = inType->SetUINT32(MF_MT_VIDEO_PRIMARIES, (UINT32)MFVideoPrimaries_BT709);
         if (SUCCEEDED(hr))
            hr = inType->SetUINT32(MF_MT_TRANSFER_FUNCTION, (UINT32)MFVideoTransFunc_709);
         if (SUCCEEDED(hr))
            hr = inType->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, (UINT32)MFNominalRange_0_255);
         if (SUCCEEDED(hr))
            hr = inType->SetUINT64(MF_MT_FRAME_SIZE,
                                   ((UINT64)rec->width << 32) | (UINT32)rec->height);
         if (SUCCEEDED(hr))
            hr = inType->SetUINT64(MF_MT_FRAME_RATE,
                                   (UINT64)llround(rec->fps * 1000) << 32 | 1000);
         if (SUCCEEDED(hr))
            hr = inType->SetUINT32(MF_MT_INTERLACE_MODE,
                                   (UINT32)MFVideoInterlace_Progressive);
         if (SUCCEEDED(hr))
            hr = inType->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
         if (SUCCEEDED(hr))
         {
            // MUST be set, and MUST be positive. RGB32's *default* orientation
            // in Media Foundation is bottom-up (negative stride, the GDI
            // BITMAPINFOHEADER convention), so with this attribute absent the
            // sink writer reads our top-down buffer upside down and the whole
            // movie comes out vertically mirrored. RgbaBottomUpToBgraTopDown
            // already flips GL's bottom-up readback into top-down rows, so the
            // stride we hand over is a positive, tightly-packed width * 4.
            hr = inType->SetUINT32(MF_MT_DEFAULT_STRIDE, (UINT32)(rec->width * 4));
         }
         if (SUCCEEDED(hr))
            hr = rec->writer->SetInputMediaType(rec->videoStreamId, inType, nullptr);

         SafeRelease(&outType);
         SafeRelease(&inType);
         if (FAILED(hr))
         {
            outError = WinCommon::HrToString("configuring video encoder", hr);
            return false;
         }
         return true;
      }

      // Creates the MP4 sink writer. Throttling is turned off deliberately:
      // by default WriteSample blocks the caller to rate-limit a stream that
      // has run ahead of its siblings, and WriteFileAudioTrack writes an
      // entire audio track in one burst at Stop, long after the last video
      // sample. That is exactly the pattern throttling exists to slow down,
      // and here it would only stall the stopping thread for no benefit - the
      // video stream is already complete by then.
      HRESULT CreateRecorderSinkWriter(const std::string& path, IMFSinkWriter** outWriter)
      {
         IMFAttributes* attrs = nullptr;
         HRESULT hr = MFCreateAttributes(&attrs, 2);
         if (SUCCEEDED(hr))
            hr = attrs->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
         if (SUCCEEDED(hr))
         {
            // The sink writer picks its muxer from the file extension, and
            // Media Foundation has no QuickTime muxer: a ".mov" URL fails with
            // MF_E_UNSUPPORTED_BYTESTREAM_TYPE, so every Render with the .mov
            // button on (timeline and Output node alike) died at start. Name
            // the container explicitly instead. The H.264/AAC MPEG-4 file it
            // writes is what QuickTime/Premiere/Resolve read as .mov too.
            std::string lower = path;
            for (char& c : lower)
               c = (char)std::tolower((unsigned char)c);
            const bool knownExt = lower.size() >= 4 &&
                                  (lower.compare(lower.size() - 4, 4, ".mp4") == 0 ||
                                   lower.compare(lower.size() - 4, 4, ".m4v") == 0);
            if (!knownExt)
               hr = attrs->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
         }
         if (SUCCEEDED(hr))
            hr = MFCreateSinkWriterFromURL(WinCommon::Utf8ToWide(path).c_str(), nullptr,
                                           attrs, outWriter);
         SafeRelease(&attrs);
         return hr;
      }

      // Credit in the MP4: the "Description" property of the file sink's
      // metadata. Best effort - a failure here must never stop a recording, so
      // every step falls through quietly. Call before BeginWriting.
      void StampRecorderMetadata(IMFSinkWriter* writer)
      {
         const auto tags = Provenance::VideoTags();
         if (writer == nullptr || tags.empty())
            return;
         IMFMetadataProvider* provider = nullptr;
         if (FAILED(writer->GetServiceForStream(MF_SINK_WRITER_MEDIASINK, MF_METADATA_PROVIDER_SERVICE,
                                                IID_PPV_ARGS(&provider))) || provider == nullptr)
            return;
         IMFMetadata* meta = nullptr;
         if (SUCCEEDED(provider->GetMFMetadata(nullptr, 0, 0, &meta)) && meta != nullptr)
         {
            const std::wstring text = WinCommon::Utf8ToWide(Provenance::Comment());
            PROPVARIANT v;
            PropVariantInit(&v);
            v.vt = VT_LPWSTR;
            v.pwszVal = const_cast<LPWSTR>(text.c_str());
            meta->SetProperty(L"Description", &v); // v points at `text`; not cleared on purpose
         }
         SafeRelease(&meta);
         SafeRelease(&provider);
      }

      // Adds the AAC audio stream. `inputRate` is whatever PCM we'll actually
      // feed; the output AAC rate matches when standard so no resampling is
      // needed, else 48k and the sink writer's inserted converter handles it.
      //
      // MUST be called before BeginWriting. IMFSinkWriter::AddStream is only
      // legal while the writer is still being configured; once BeginWriting
      // has run it returns MF_E_INVALIDREQUEST (0xC00D36B2) and the take comes
      // out video-only. AVAssetWriter on the macOS side refuses addInput: the
      // same way, for the same reason - see the note in Platform.mm.
      bool AddRecorderAudioStream(RecorderHandleMf* rec, double inputRate, int channels,
                                   std::string& outError)
      {
         if (channels <= 0)
            channels = 2;
         if (!(inputRate > 0.0))
         {
            // Guarded here rather than left to the encoder: a zero rate sails
            // through AddStream (the out-type falls back to 48k below) and
            // only fails at SetInputMediaType, by which point the writer is
            // already carrying a typeless stream.
            outError = "audio source reported no sample rate";
            return false;
         }
         // The Windows AAC encoder accepts *only* 44100 or 48000 as its output
         // rate. 32000 used to be passed through here as if it were standard;
         // it is not, and a 32k source failed to encode. Everything
         // non-standard goes to 48k and the inserted resampler converts.
         const bool standardRate = inputRate == 44100.0 || inputRate == 48000.0;
         const UINT32 outRate = (UINT32)(standardRate ? inputRate : 48000.0);
         const UINT32 outBytesPerSec = 24000; // 192 kbps

         IMFMediaType* outType = nullptr;
         IMFMediaType* inType = nullptr;
         HRESULT hr = MFCreateMediaType(&outType);
         if (SUCCEEDED(hr))
            hr = outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
         if (SUCCEEDED(hr))
            hr = outType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
         if (SUCCEEDED(hr))
            hr = outType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
         if (SUCCEEDED(hr))
            hr = outType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, outRate);
         if (SUCCEEDED(hr))
            hr = outType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, (UINT32)channels);
         if (SUCCEEDED(hr))
            hr = outType->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, outBytesPerSec);
         if (SUCCEEDED(hr))
            hr = rec->writer->AddStream(outType, &rec->audioStreamId);

         if (SUCCEEDED(hr))
            hr = MFCreateMediaType(&inType);
         if (SUCCEEDED(hr))
            hr = inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
         if (SUCCEEDED(hr))
            hr = inType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
         if (SUCCEEDED(hr))
            hr = inType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 32);
         if (SUCCEEDED(hr))
            hr = inType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32)inputRate);
         if (SUCCEEDED(hr))
            hr = inType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, (UINT32)channels);
         if (SUCCEEDED(hr))
            hr = inType->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT,
                                   (UINT32)(channels * sizeof(float)));
         if (SUCCEEDED(hr))
         {
            // The resampler the sink writer inserts between our float PCM and
            // the encoder's 16-bit PCM lists the channel mask among its
            // required attributes; without it SetInputMediaType can come back
            // MF_E_INVALIDMEDIATYPE. Literal speaker bits rather than the
            // SPEAKER_* names so this doesn't drag in ksmedia.h.
            const UINT32 kFrontCentre = 0x4;
            const UINT32 kFrontLeftRight = 0x1 | 0x2;
            hr = inType->SetUINT32(MF_MT_AUDIO_CHANNEL_MASK,
                                   channels == 1 ? kFrontCentre : kFrontLeftRight);
         }
         if (SUCCEEDED(hr))
            hr = inType->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,
                                   (UINT32)((double)inputRate * channels * sizeof(float)));
         if (SUCCEEDED(hr))
            hr = rec->writer->SetInputMediaType(rec->audioStreamId, inType, nullptr);

         SafeRelease(&outType);
         SafeRelease(&inType);
         if (FAILED(hr))
         {
            rec->audioStreamId = kInvalidStreamId; // video-only recording still works
            outError = WinCommon::HrToString("configuring audio encoder", hr);
            return false;
         }
         return true;
      }

      bool WriteInterleavedFloatAudio(RecorderHandleMf* rec, const float* interleaved,
                                      long long frames, double rate, int channels)
      {
         if (rec->audioStreamId == kInvalidStreamId || interleaved == nullptr ||
             frames <= 0 || channels <= 0)
            return true;

         const LONGLONG startHns = (LONGLONG)((double)rec->liveSamplesWritten * 10000000.0 / rate);
         IMFMediaBuffer* buffer =
            BufferFromMemory((BYTE*)interleaved, (DWORD)((size_t)frames * channels * sizeof(float)));
         if (buffer == nullptr)
            return false;
         IMFSample* sample = nullptr;
         HRESULT hr = MFCreateSample(&sample);
         if (SUCCEEDED(hr))
            hr = sample->AddBuffer(buffer);
         if (SUCCEEDED(hr))
            hr = sample->SetSampleTime(startHns);
         if (SUCCEEDED(hr))
            hr = sample->SetSampleDuration(
               (LONGLONG)((double)frames * 10000000.0 / rate));
         if (SUCCEEDED(hr))
         {
            std::lock_guard<std::mutex> lock(rec->writerMutex);
            hr = rec->writer->WriteSample(rec->audioStreamId, sample);
         }
         SafeRelease(&sample);
         SafeRelease(&buffer);
         if (FAILED(hr))
            return false;
         rec->liveSamplesWritten += frames;
         return true;
      }

      // Writes the decoded file track through Stop time, looped or truncated
      // to the movie's actual length.
      bool WriteFileAudioTrack(RecorderHandleMf* rec, std::string& outError)
      {
         if (rec->audioStreamId == kInvalidStreamId || rec->fileAudio.numFrames <= 0)
            return true;

         const double movieSeconds = (double)rec->frameCount / rec->fps;
         const double rate = rec->fileAudio.sampleRate > 0.0 ? rec->fileAudio.sampleRate : 44100.0;
         const int channels = rec->fileAudio.channels;
         const long long srcFrames = rec->fileAudio.numFrames;

         // Planar -> interleaved once.
         std::vector<float> interleaved((size_t)srcFrames * channels);
         for (int c = 0; c < channels; c++)
            for (long long f = 0; f < srcFrames; f++)
               interleaved[(size_t)f * channels + c] = rec->fileAudio.channelData[(size_t)c * srcFrames + f];

         const long long neededFrames = (long long)(movieSeconds * rate);
         long long written = 0;
         while (written < neededFrames)
         {
            const long long copyFrom = rec->loopAudio ? written % srcFrames : written;
            if (!rec->loopAudio && copyFrom >= srcFrames)
               break;
            const long long chunk =
               std::min<long long>(kFileAudioChunkFrames, srcFrames - copyFrom);
            const long long remaining = neededFrames - written;
            const long long framesThisCall = std::min(chunk, remaining);
            if (!WriteInterleavedFloatAudio(rec, interleaved.data() + copyFrom * channels,
                                            framesThisCall, rate, channels))
            {
               outError = "writing muxed audio track failed";
               return false;
            }
            written += framesThisCall;
         }
         return true;
      }

      // Runs for the lifetime of the recording on `rec->worker`. Blocks on
      // `queueCv` between frames - the queue is a push producer (OutputNode),
      // not something this loop can poll cheaply, so a condition variable is
      // the natural fit (same shape as CameraThreadMain's pull loop, just
      // waiting on data instead of a stop flag alone).
      void RecorderWorkerThreadMain(RecorderHandleMf* rec)
      {
         ComScope com;
         MfScope mf;
         if (!com.ok || !mf.ok)
            return;

         std::vector<unsigned char> bgraScratch((size_t)rec->width * rec->height * 4);

         // The most recently *processed* frame's converted bytes (not
         // necessarily the most recently written one - see the padding
         // comment below). Local to this thread: it is the only one that
         // ever touches the encoder's frame queue output.
         std::vector<unsigned char> prevBgra;
         bool hasPrevBgra = false;

         for (;;)
         {
            RecorderHandleMf::QueuedFrame frame;
            {
               std::unique_lock<std::mutex> lock(rec->queueMutex);
               rec->queueCv.wait(lock, [rec] { return !rec->frameQueue.empty() || rec->stopRequested; });
               if (rec->frameQueue.empty())
                  break; // stopRequested and fully drained
               frame = std::move(rec->frameQueue.front());
               rec->frameQueue.pop_front();
               rec->queuedBytes -= frame.pixels.size();
            }

            // Convert once per queued frame, not once per repeat - padding a
            // constant-frame-rate take used to re-pay this conversion for
            // byte-identical pixels on every one of its repeats.
            BgraBottomUpToTopDown(frame.pixels.data(), rec->width, rec->height,
                                 rec->inputIsBgra, bgraScratch);

            for (int i = 0; i < frame.repeatCount; i++)
            {
               // Padding fills the earlier repeats with the *previous*
               // frame's content and only the final repeat with this frame's
               // own - so a padded repeat never stamps new pixels at a PTS
               // earlier than when they were actually rendered. The first
               // frame of a take has no previous frame to pad with, so every
               // one of its repeats uses its own content.
               const bool isFinalRepeat = (i == frame.repeatCount - 1);
               const bool useNewFrame = isFinalRepeat || !hasPrevBgra;
               const std::vector<unsigned char>& toWrite = useNewFrame ? bgraScratch : prevBgra;

               IMFMediaBuffer* buffer = BufferFromMemory((BYTE*)toWrite.data(), (DWORD)toWrite.size());
               if (buffer != nullptr)
               {
                  IMFSample* sample = nullptr;
                  HRESULT hr = MFCreateSample(&sample);
                  if (SUCCEEDED(hr))
                     hr = sample->AddBuffer(buffer);
                  if (SUCCEEDED(hr))
                  {
                     const LONGLONG t = FrameNumberToHns(rec->frameCount, rec->fps);
                     hr = sample->SetSampleTime(t);
                     if (SUCCEEDED(hr))
                        hr = sample->SetSampleDuration(FrameNumberToHns(rec->frameCount + 1, rec->fps) - t);
                  }
                  if (SUCCEEDED(hr))
                  {
                     std::lock_guard<std::mutex> lock(rec->writerMutex);
                     hr = rec->writer->WriteSample(rec->videoStreamId, sample);
                  }
                  SafeRelease(&sample);
                  SafeRelease(&buffer);
                  if (SUCCEEDED(hr))
                     rec->frameCount++;
               }
               rec->pendingCount.fetch_sub(1, std::memory_order_relaxed);
            }

            // This frame becomes "the previous frame" for whatever comes
            // next, regardless of whether every repeat above actually made
            // it to the writer.
            prevBgra.swap(bgraScratch);
            hasPrevBgra = true;

            std::lock_guard<std::mutex> poolLock(rec->poolMutex);
            const size_t bytes = frame.pixels.size();
            if (rec->poolBytes + bytes <= rec->queueByteBudget)
            {
               rec->poolBytes += bytes;
               rec->bufferPool.push_back(std::move(frame.pixels));
            }
         }
      }
   }

   bool WriteImageWithOs(const std::string&, int, int, int, int, int, const void*, float, int, std::string& outError)
   {
      outError = "TIFF, JPEG 2000 and HEIC are written on macOS only";
      return false;
   }

   RecorderHandle* RecorderStart(const std::string& path, int width, int height,
                                 int fps, std::string& outError,
                                 const std::string& audioPath, bool loopAudio,
                                 double liveAudioSampleRate, int liveAudioChannels,
                                 bool proRes4444,
                                 const RecorderOptions* options)
   {
      (void)options; // fixed H.264/AAC here; see RecorderOptions
      outError.clear();
      if (proRes4444)
      {
         outError = "ProRes 4444 is not available on Windows";
         return nullptr;
      }
      ComScope com;
      if (!com.ok || FAILED(MFStartup(MF_VERSION)))
      {
         outError = "could not initialize Media Foundation";
         return nullptr;
      }

      auto* rec = new RecorderHandleMf(); // dtor pairs the MFStartup above
      rec->width = width & ~1;
      rec->height = height & ~1;
      rec->fps = fps > 0 ? (double)fps : 30.0;
      rec->audioPath = audioPath;
      rec->outputPath = path;
      rec->loopAudio = loopAudio;

      HRESULT hr = CreateRecorderSinkWriter(path, &rec->writer);
      if (FAILED(hr))
      {
         // The handle's destructor pairs the MFStartup above; don't shut MF
         // down here as well.
         outError = WinCommon::HrToString("creating MP4 writer", hr);
         delete rec;
         return nullptr;
      }

      if (!ConfigureRecorderVideo(rec, outError))
      {
         delete rec;
         return nullptr;
      }

      // Both audio modes add their stream here, before BeginWriting. File
      // mode used to defer this to Stop - by which point AddStream is illegal
      // (MF_E_INVALIDREQUEST) and every take with an Audio File node cabled
      // into Output came out silent.
      bool audioFailed = false;
      std::string audioErr;
      if (liveAudioSampleRate > 0.0)
      {
         rec->liveRate = liveAudioSampleRate;
         rec->liveChannels = liveAudioChannels > 0 ? liveAudioChannels : 2;
         audioFailed =
            !AddRecorderAudioStream(rec, liveAudioSampleRate, rec->liveChannels, audioErr);
      }
      else if (!audioPath.empty())
      {
         // Decoded up front for two reasons: the stream has to exist before
         // BeginWriting, and its rate and channel count aren't known until the
         // file has been read. The samples themselves are still written at
         // Stop, once the real video duration is known. Recording does not
         // depend on playback.
         if (!DecodeAudioFileToBuffer(audioPath, rec->fileAudio, audioErr))
            audioFailed = true;
         else if (rec->fileAudio.numFrames <= 0 || rec->fileAudio.channels <= 0 ||
                  rec->fileAudio.sampleRate <= 0.0)
         {
            audioErr = "decoded audio file is empty";
            audioFailed = true;
         }
         else
            audioFailed = !AddRecorderAudioStream(rec, rec->fileAudio.sampleRate,
                                                  rec->fileAudio.channels, audioErr);
      }
      if (audioFailed)
      {
         // A half-configured stream can't be un-added, and a stream with no
         // input type takes the whole movie down at BeginWriting. So the
         // writer is thrown away and rebuilt video-only: a take that loses its
         // audio track still has to produce a playable file, which is what the
         // macOS path does too.
         outError = "audio track unavailable: " + audioErr; // record video anyway
         rec->audioStreamId = kInvalidStreamId;
         rec->fileAudio = SampleBuffer();
         rec->audioPath.clear();
         SafeRelease(&rec->writer);
         hr = CreateRecorderSinkWriter(path, &rec->writer);
         std::string videoErr;
         if (FAILED(hr))
         {
            outError = WinCommon::HrToString("creating MP4 writer", hr);
            delete rec;
            return nullptr;
         }
         if (!ConfigureRecorderVideo(rec, videoErr))
         {
            outError = videoErr;
            delete rec;
            return nullptr;
         }
      }

      StampRecorderMetadata(rec->writer);
      hr = rec->writer->BeginWriting();
      if (FAILED(hr))
      {
         outError = WinCommon::HrToString("starting writer", hr);
         delete rec;
         return nullptr;
      }

      rec->worker = std::thread(RecorderWorkerThreadMain, rec);
      return reinterpret_cast<RecorderHandle*>(rec);
   }

   std::vector<unsigned char> RecorderAcquireFrameBuffer(RecorderHandle* handle)
   {
      auto* rec = reinterpret_cast<RecorderHandleMf*>(handle);
      if (rec == nullptr)
         return {};
      const size_t bytes = (size_t)rec->width * rec->height * 4;
      std::lock_guard<std::mutex> lock(rec->poolMutex);
      if (!rec->bufferPool.empty())
      {
         std::vector<unsigned char> buf = std::move(rec->bufferPool.back());
         rec->bufferPool.pop_back();
         rec->poolBytes -= buf.size();
         buf.resize(bytes);
         return buf;
      }
      return std::vector<unsigned char>(bytes);
   }

   bool RecorderAppend(RecorderHandle* handle, std::vector<unsigned char>&& pixels, int repeatCount)
   {
      auto* rec = reinterpret_cast<RecorderHandleMf*>(handle);
      if (rec == nullptr || rec->writer == nullptr || rec->videoStreamId == kInvalidStreamId)
         return false;
      if ((int)pixels.size() < rec->width * rec->height * 4)
         return false;
      if (repeatCount < 1)
         repeatCount = 1;

      std::lock_guard<std::mutex> lock(rec->queueMutex);
      // Byte-budgeted rather than frame-count-capped so elasticity scales
      // with resolution. The frameQueue.empty() escape hatch guarantees a
      // single frame larger than the whole budget is still admitted rather
      // than permanently rejected.
      if (rec->queuedBytes + pixels.size() > rec->queueByteBudget &&
          !rec->frameQueue.empty())
      {
         rec->droppedCount.fetch_add(1, std::memory_order_relaxed);
         std::lock_guard<std::mutex> poolLock(rec->poolMutex);
         if (rec->poolBytes + pixels.size() <= rec->queueByteBudget)
         {
            rec->poolBytes += pixels.size();
            rec->bufferPool.push_back(std::move(pixels));
         }
         return false;
      }

      rec->pendingCount.fetch_add(repeatCount, std::memory_order_relaxed);
      rec->queuedBytes += pixels.size();
      rec->frameQueue.push_back({ std::move(pixels), repeatCount });
      rec->queueCv.notify_one();
      return true;
   }

   bool RecorderAppend(RecorderHandle* handle, const std::vector<unsigned char>& pixels)
   {
      std::vector<unsigned char> copy = pixels;
      return RecorderAppend(handle, std::move(copy), 1);
   }

   void RecorderSetInputIsBgra(RecorderHandle* handle, bool isBgra)
   {
      auto* rec = reinterpret_cast<RecorderHandleMf*>(handle);
      if (rec != nullptr)
         rec->inputIsBgra = isBgra;
   }

   int RecorderPendingFrameCount(RecorderHandle* handle)
   {
      auto* rec = reinterpret_cast<RecorderHandleMf*>(handle);
      return rec ? rec->pendingCount.load(std::memory_order_relaxed) : 0;
   }

   void RecorderSetTestQueueByteBudget(RecorderHandle* handle, size_t bytes)
   {
      auto* rec = reinterpret_cast<RecorderHandleMf*>(handle);
      if (rec == nullptr)
         return;
      std::lock_guard<std::mutex> lock(rec->queueMutex);
      rec->queueByteBudget = bytes;
   }

   int RecorderDroppedFrameCount(RecorderHandle* handle)
   {
      auto* rec = reinterpret_cast<RecorderHandleMf*>(handle);
      return rec ? rec->droppedCount.load(std::memory_order_relaxed) : 0;
   }

   bool RecorderAppendAudio(RecorderHandle* handle, const float* interleavedSamples,
                            int numFrames)
   {
      auto* rec = reinterpret_cast<RecorderHandleMf*>(handle);
      if (rec == nullptr || interleavedSamples == nullptr || numFrames <= 0)
         return false;
      if (rec->audioStreamId == kInvalidStreamId)
         return false; // not configured for live audio
      ComScope com;
      if (!com.ok)
         return false;
      return WriteInterleavedFloatAudio(rec, interleavedSamples, numFrames, rec->liveRate,
                                        rec->liveChannels);
   }

   bool RecorderQueueHasRoom(RecorderHandle* handle, size_t bytes)
   {
      auto* rec = reinterpret_cast<RecorderHandleMf*>(handle);
      if (rec == nullptr)
         return false;
      std::lock_guard<std::mutex> lock(rec->queueMutex);
      // Mirrors RecorderAppend's own admission test, empty-queue escape
      // hatch included - see the macOS twin.
      return rec->frameQueue.empty() ||
             rec->queuedBytes + bytes <= rec->queueByteBudget;
   }

   void RecorderFlushPendingAudio(RecorderHandle* handle)
   {
      // Nothing to do here: WriteInterleavedFloatAudio hands samples straight
      // to the sink writer, which buffers them itself, so this platform has
      // no backlog of its own to park audio in and no readiness gate that a
      // caller could deadlock against. Declared for both platforms so the
      // offline pump stays one code path.
      (void)handle;
   }

   void RecorderFinishAudioInput(RecorderHandle* handle)
   {
      // The Media Foundation sink writer has no per-stream readiness gate to
      // release - it accepts video whether or not more audio is coming - so
      // there is nothing to mark here. Declared on both platforms so the
      // offline pump stays one code path.
      (void)handle;
   }

   void RecorderKickEncoder(RecorderHandle* handle)
   {
      // The Windows encoder is a plain worker thread on a condition variable,
      // not a callback the OS owes us, so there is no readiness handshake to
      // miss and nothing to kick. Declared on both platforms so the offline
      // pump stays one code path.
      (void)handle;
   }

   std::string RecorderDebugState(RecorderHandle* handle)
   {
      auto* rec = reinterpret_cast<RecorderHandleMf*>(handle);
      if (rec == nullptr)
         return "no recorder";
      std::lock_guard<std::mutex> lock(rec->queueMutex);
      char buf[128];
      snprintf(buf, sizeof(buf), "queued=%zu (%zuKB)", rec->frameQueue.size(),
               rec->queuedBytes / 1024);
      return std::string(buf);
   }

   void RecorderCancel(RecorderHandle* handle)
   {
      auto* rec = reinterpret_cast<RecorderHandleMf*>(handle);
      if (rec == nullptr)
         return;
      ComScope com;

      // Drop everything still queued before joining: a cancelled take has no
      // use for frames that were never encoded, and encoding them is exactly
      // what made Cancel cost as much as the render itself. The worker's loop
      // exits as soon as it finds the queue empty with stopRequested set.
      {
         std::lock_guard<std::mutex> lock(rec->queueMutex);
         int discarded = 0;
         for (const auto& f : rec->frameQueue)
            discarded += f.repeatCount;
         rec->frameQueue.clear();
         rec->queuedBytes = 0;
         rec->pendingCount.fetch_sub(discarded, std::memory_order_relaxed);
         rec->stopRequested = true;
      }
      rec->queueCv.notify_one();
      if (rec->worker.joinable())
         rec->worker.join();

      // No Flush, no Finalize: an MP4 the sink writer never finalized has no
      // moov atom and is not a playable file, which is what cancelling means.
      // Deleting it is the counterpart to AVAssetWriter's cancelWriting on
      // the macOS side, which removes its own output file.
      const std::wstring widePath = WinCommon::Utf8ToWide(rec->outputPath);
      delete rec; // releases the writer (and pairs RecorderStart's MFStartup)
      if (!widePath.empty())
         DeleteFileW(widePath.c_str());
   }

   bool RecorderStop(RecorderHandle* handle, std::string& outError,
                     int* outFrameCount, int* outDroppedCount)
   {
      outError.clear();
      auto* rec = reinterpret_cast<RecorderHandleMf*>(handle);
      if (rec == nullptr)
         return false;
      ComScope com;
      if (!com.ok)
      {
         outError = "COM unavailable";
         return false;
      }

      // Let the worker drain whatever is still queued before touching
      // frameCount or the writer - WriteFileAudioTrack below needs the final
      // video duration, and Finalize must not race the worker's WriteSample
      // calls. A stop is allowed to take a few milliseconds; the alternative
      // is a truncated movie.
      {
         std::lock_guard<std::mutex> lock(rec->queueMutex);
         rec->stopRequested = true;
      }
      rec->queueCv.notify_one();
      if (rec->worker.joinable())
         rec->worker.join();

      // Read after the join above, not before - the worker's last few
      // writes land between the caller's pre-stop snapshot and here.
      if (outFrameCount != nullptr)
         *outFrameCount = (int)rec->frameCount;
      if (outDroppedCount != nullptr)
         *outDroppedCount = rec->droppedCount.load(std::memory_order_relaxed);

      // File-audio mode writes its samples here, now that the movie's real
      // duration is known. The stream itself was added back in RecorderStart -
      // adding it at this point is illegal and was the reason muxed audio
      // never made it into the file.
      if (!rec->audioPath.empty() && !rec->finalized &&
          rec->audioStreamId != kInvalidStreamId)
      {
         std::string audioErr;
         if (!WriteFileAudioTrack(rec, audioErr))
            outError = audioErr;
      }

      // No Flush before Finalize: IMFSinkWriter::Flush *discards* whatever is
      // still queued for a stream rather than pushing it out, so flushing the
      // audio stream here would throw away the track WriteFileAudioTrack just
      // wrote. Finalize already drains every stream and writes the index.
      HRESULT hr = rec->writer->Finalize();
      rec->finalized = true;

      const bool ok = SUCCEEDED(hr);
      if (!ok && outError.empty())
         outError = WinCommon::HrToString("finalizing movie", hr);
      delete rec;
      return ok && outError.empty();
   }

   int RecorderFrameCount(RecorderHandle* handle)
   {
      auto* rec = reinterpret_cast<RecorderHandleMf*>(handle);
      return rec != nullptr ? (int)rec->frameCount : 0;
   }

   MovieInfo InspectMovie(const std::string& path)
   {
      MovieInfo info;
      ComScope com;
      MfScope mf;
      if (!com.ok || !mf.ok)
         return info;

      IMFSourceReader* reader = nullptr;
      if (FAILED(MFCreateSourceReaderFromURL(WinCommon::Utf8ToWide(path).c_str(), nullptr,
                                             &reader)))
         return info;

      PROPVARIANT duration {};
      duration.vt = VT_EMPTY;
      if (SUCCEEDED(reader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE,
                                                     MF_PD_DURATION, &duration)) &&
          duration.vt == VT_I8)
         info.duration = (double)duration.hVal.QuadPart / 10000000.0;
      PropVariantClear(&duration);

      // Streams are dense from 0; the first missing one ends the walk.
      for (DWORD stream = 0; stream < 63; stream++)
      {
         IMFMediaType* native = nullptr;
         const HRESULT hr = reader->GetNativeMediaType(stream, 0, &native);
         if (hr == MF_E_INVALIDSTREAMNUMBER || FAILED(hr))
            break;
         if (MajorTypeIs(native, MFMediaType_Video))
            info.hasVideo = true;
         else if (MajorTypeIs(native, MFMediaType_Audio))
            info.hasAudio = true;
         SafeRelease(&native);
      }
      SafeRelease(&reader);

      if (info.hasVideo)
      {
         // Walks the actual encoded sample stream rather than deriving a
         // count from duration*fps - that would report the requested rate
         // even for a take that silently dropped frames and padded to length.
         IMFSourceReader* countReader = nullptr;
         if (SUCCEEDED(MFCreateSourceReaderFromURL(WinCommon::Utf8ToWide(path).c_str(), nullptr,
                                                    &countReader)))
         {
            countReader->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
            countReader->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);

            int count = 0;
            for (;;)
            {
               DWORD streamIndex = 0, flags = 0;
               LONGLONG ts = 0;
               IMFSample* sample = nullptr;
               const HRESULT readHr = countReader->ReadSample(
                  (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &streamIndex, &flags, &ts, &sample);
               if (FAILED(readHr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM))
               {
                  SafeRelease(&sample);
                  break;
               }
               if (sample != nullptr)
               {
                  count++;
                  SafeRelease(&sample);
               }
            }
            info.frameCount = count;
            SafeRelease(&countReader);
         }
      }
      return info;
   }
}
