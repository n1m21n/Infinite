#include "AnalyzeNodes.h"

#if defined(__APPLE__)
#include <Accelerate/Accelerate.h>
#else
#include "dsp/PortableFft.h"
#endif
#include "gl3.h"
#include "platform/AppPaths.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

#include "GLUtil.h"
#include "Transport.h"
#include "core/AudioDecodeCache.h"
#include "core/Expression.h"
#include "core/AudioTopologyRequest.h"
#include "audio/SweepTone.h"
#include "audio/AudioBuffer.h"
#include "audio/AudioNode.h"
#include "audio/ParamMailbox.h"
#include "audio/SampleSlot.h"
#include "audio/dsp/ClipTimeStretch.h"

// =========================================================== Image Analyze

namespace
{
   const char* kDownsampleFrag =
      "#version 150\n"
      "in vec2 vUv;\n"
      "out vec4 fragColor;\n"
      "uniform sampler2D uSrc;\n"
      "void main() { fragColor = texture(uSrc, vUv); }\n";

   const char* kImageOutputNames[] = {
      "result", "bright", "contrast", "red", "green", "blue", "sat", "hue", "motion", "cx", "cy"
   };

   const std::vector<std::string> kSampleModeNames = {
      "Global Average", "Point Probe", "Region of Interest", "Center Weighted"
   };

   const std::vector<std::string> kMathOpNames = {
      "Custom Expression",
      "Red",
      "Green",
      "Blue",
      "Alpha",
      "Luminance",
      "Average",
      "Sum",
      "Product",
      "Max",
      "Min",
      "Range",
      "R - G",
      "R - B",
      "G - B",
      "|R - G|",
      "|R - B|",
      "|G - B|",
      "Saturation",
      "Hue",
      "Euclidean Norm",
      "Delta / Motion"
   };
}

const std::vector<std::string>& ImageAnalyzeNode::SampleModeNames()
{
   return kSampleModeNames;
}

const std::vector<std::string>& ImageAnalyzeNode::MathOpNames()
{
   return kMathOpNames;
}

ImageAnalyzeNode::ImageAnalyzeNode()
{
   for (int i = 0; i < kOutputCount; i++)
   {
      mTaps[i].owner = this;
      mTaps[i].index = i;
   }
}

ImageAnalyzeNode::~ImageAnalyzeNode()
{
   if (mSmallTex != 0)
      glDeleteTextures(1, &mSmallTex);
   if (mSmallFbo != 0)
      glDeleteFramebuffers(1, &mSmallFbo);
   if (mProgram != 0)
      glDeleteProgram(mProgram);
}

const char* ImageAnalyzeNode::OutputLabel(int index) const
{
   if (index < 0 || index >= kOutputCount)
      return "out";
   return kImageOutputNames[index];
}

IModulator* ImageAnalyzeNode::ModulatorOutput(int index)
{
   if (index < 0 || index >= kOutputCount)
      return nullptr;
   return &mTaps[index];
}

float ImageAnalyzeNode::Value(int index) const
{
   if (index < 0 || index >= kOutputCount)
      return 0.0f;
   return mValues[index];
}

float ImageAnalyzeNode::ComputeMathResult(float r, float g, float b, float a, float lum, float delta)
{
   float result = 0.0f;
   const float maxRGB = std::max(r, std::max(g, b));
   const float minRGB = std::min(r, std::min(g, b));
   const float sat = (maxRGB > 1e-5f) ? (maxRGB - minRGB) / maxRGB : 0.0f;

   float hue = 0.0f;
   if (maxRGB - minRGB > 1e-5f)
   {
      if (maxRGB == r)
      {
         hue = (g - b) / (maxRGB - minRGB);
         if (hue < 0.0f) hue += 6.0f;
      }
      else if (maxRGB == g)
      {
         hue = ((b - r) / (maxRGB - minRGB)) + 2.0f;
      }
      else
      {
         hue = ((r - g) / (maxRGB - minRGB)) + 4.0f;
      }
      hue /= 6.0f;
   }

   switch (mathOp)
   {
      case kCustomExpression:
      {
         std::string formula = customFormula;
         while (!formula.empty() && formula.front() == '=')
            formula.erase(formula.begin());

         std::map<std::string, float> vars;
         vars["r"] = r;
         vars["red"] = r;
         vars["g"] = g;
         vars["green"] = g;
         vars["b"] = b;
         vars["blue"] = b;
         vars["a"] = a;
         vars["alpha"] = a;
         vars["lum"] = lum;
         vars["l"] = lum;
         vars["bright"] = lum;
         vars["sat"] = sat;
         vars["s"] = sat;
         vars["hue"] = hue;
         vars["h"] = hue;
         vars["max"] = maxRGB;
         vars["min"] = minRGB;
         vars["delta"] = delta;
         vars["motion"] = delta;
         vars["u"] = probeU;
         vars["v"] = probeV;

         float evalVal = 0.0f;
         std::string evalErr;
         const double t = Transport::Instance().Seconds();
         if (Expression::Evaluate(formula, t, &vars, nullptr, evalVal, evalErr))
         {
            result = evalVal;
            mExprError.clear();
         }
         else
         {
            mExprError = evalErr;
            result = lum;
         }
         break;
      }
      case kRedOp: result = r; break;
      case kGreenOp: result = g; break;
      case kBlueOp: result = b; break;
      case kAlphaOp: result = a; break;
      case kLuminanceOp: result = lum; break;
      case kAverageOp: result = (r + g + b) / 3.0f; break;
      case kSumOp: result = (r + g + b) / 3.0f; break;
      case kProductOp: result = r * g * b; break;
      case kMaxOp: result = maxRGB; break;
      case kMinOp: result = minRGB; break;
      case kRangeOp: result = maxRGB - minRGB; break;
      case kRMinusG: result = (r - g + 1.0f) * 0.5f; break;
      case kRMinusB: result = (r - b + 1.0f) * 0.5f; break;
      case kGMinusB: result = (g - b + 1.0f) * 0.5f; break;
      case kAbsRMinusG: result = std::fabs(r - g); break;
      case kAbsRMinusB: result = std::fabs(r - b); break;
      case kAbsGMinusB: result = std::fabs(g - b); break;
      case kSaturationOp: result = sat; break;
      case kHueOp: result = hue; break;
      case kEuclideanNorm: result = std::sqrt(r * r + g * g + b * b) / 1.7320508f; break;
      case kDeltaMotion: result = delta; break;
      default: result = lum; break;
   }

   result = result * gain + offset;

   if (power > 0.001f && std::fabs(power - 1.0f) > 0.001f)
   {
      const float sign = result < 0.0f ? -1.0f : 1.0f;
      result = sign * std::pow(std::fabs(result), power);
   }

   if (invert)
      result = 1.0f - result;

   if (clamp01)
      result = std::clamp(result, 0.0f, 1.0f);

   return result;
}

void ImageAnalyzeNode::Analyze()
{
   const int size = std::clamp(sampleSize, 8, 256);

   if (mSmallSize != size)
   {
      if (mSmallTex != 0)
         glDeleteTextures(1, &mSmallTex);
      if (mSmallFbo != 0)
         glDeleteFramebuffers(1, &mSmallFbo);
      glGenTextures(1, &mSmallTex);
      glBindTexture(GL_TEXTURE_2D, mSmallTex);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glGenFramebuffers(1, &mSmallFbo);
      glBindFramebuffer(GL_FRAMEBUFFER, mSmallFbo);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mSmallTex, 0);
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      glBindTexture(GL_TEXTURE_2D, 0);
      mSmallSize = size;
      mPrevPixels.clear();
   }

   // Downscale on the GPU first: reading a 4K frame back every sample would
   // stall the pipeline hard.
   GLUtil::Fbo wrapper;
   wrapper.fbo = mSmallFbo;
   wrapper.tex = mSmallTex;
   wrapper.w = size;
   wrapper.h = size;

   const unsigned int srcTex = mInput.Texture();
   if (srcTex == 0)
      return;

   GLUtil::RunShaderPass(wrapper, mProgram, [this, srcTex]()
   {
      glActiveTexture(GL_TEXTURE0);
      glBindTexture(GL_TEXTURE_2D, srcTex);
      glUniform1i(glGetUniformLocation(mProgram, "uSrc"), 0);
   });

   mPixels.assign((size_t)size * size * 4, 0);
   GLint prevFbo = 0;
   glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
   glBindFramebuffer(GL_FRAMEBUFFER, mSmallFbo);
   glPixelStorei(GL_PACK_ALIGNMENT, 1);
   glReadPixels(0, 0, size, size, GL_RGBA, GL_UNSIGNED_BYTE, mPixels.data());
   glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);

   const bool haveHistory = mPrevPixels.size() == mPixels.size();

   double sumR = 0, sumG = 0, sumB = 0, sumA = 0, sumLum = 0, sumLum2 = 0, sumSat = 0;
   double weightedX = 0, weightedY = 0, weightTotal = 0, motion = 0;
   double sampleWeightTotal = 0.0;

   const float pu = std::clamp(probeU, 0.0f, 1.0f);
   const float pv = std::clamp(probeV, 0.0f, 1.0f);
   const float pr = std::clamp(probeRadius, 0.01f, 1.0f);

   if (sampleMode == kPointProbe)
   {
      const int cx = std::clamp((int)(pu * (size - 1)), 0, size - 1);
      const int cy = std::clamp((int)(pv * (size - 1)), 0, size - 1);

      for (int dy = -1; dy <= 1; dy++)
      {
         for (int dx = -1; dx <= 1; dx++)
         {
            const int px = std::clamp(cx + dx, 0, size - 1);
            const int py = std::clamp(cy + dy, 0, size - 1);
            const size_t i = ((size_t)py * size + px) * 4;

            const double w = (dx == 0 && dy == 0) ? 2.0 : 1.0;
            const double r = mPixels[i] / 255.0;
            const double g = mPixels[i + 1] / 255.0;
            const double b = mPixels[i + 2] / 255.0;
            const double a = mPixels[i + 3] / 255.0;
            const double lum = 0.299 * r + 0.587 * g + 0.114 * b;

            sumR += r * w; sumG += g * w; sumB += b * w; sumA += a * w;
            sumLum += lum * w;
            sumLum2 += lum * lum * w;

            const double mx = std::max(r, std::max(g, b));
            const double mn = std::min(r, std::min(g, b));
            sumSat += ((mx > 1e-5) ? (mx - mn) / mx : 0.0) * w;

            sampleWeightTotal += w;

            if (haveHistory)
            {
               const double prevR = mPrevPixels[i] / 255.0;
               const double prevG = mPrevPixels[i + 1] / 255.0;
               const double prevB = mPrevPixels[i + 2] / 255.0;
               motion += (std::fabs(r - prevR) + std::fabs(g - prevG) + std::fabs(b - prevB)) * (w / 3.0);
            }
         }
      }
   }
   else if (sampleMode == kBoxRegion)
   {
      const int minX = std::clamp((int)((pu - pr) * size), 0, size - 1);
      const int maxX = std::clamp((int)((pu + pr) * size), 0, size - 1);
      const int minY = std::clamp((int)((pv - pr) * size), 0, size - 1);
      const int maxY = std::clamp((int)((pv + pr) * size), 0, size - 1);

      for (int y = minY; y <= maxY; y++)
      {
         for (int x = minX; x <= maxX; x++)
         {
            const size_t i = ((size_t)y * size + x) * 4;
            const double r = mPixels[i] / 255.0;
            const double g = mPixels[i + 1] / 255.0;
            const double b = mPixels[i + 2] / 255.0;
            const double a = mPixels[i + 3] / 255.0;
            const double lum = 0.299 * r + 0.587 * g + 0.114 * b;

            sumR += r; sumG += g; sumB += b; sumA += a;
            sumLum += lum;
            sumLum2 += lum * lum;

            const double mx = std::max(r, std::max(g, b));
            const double mn = std::min(r, std::min(g, b));
            sumSat += (mx > 1e-5) ? (mx - mn) / mx : 0.0;

            sampleWeightTotal += 1.0;

            if (haveHistory)
            {
               const double prevR = mPrevPixels[i] / 255.0;
               const double prevG = mPrevPixels[i + 1] / 255.0;
               const double prevB = mPrevPixels[i + 2] / 255.0;
               motion += (std::fabs(r - prevR) + std::fabs(g - prevG) + std::fabs(b - prevB)) / 3.0;
            }
         }
      }
   }
   else if (sampleMode == kCenterWeighted)
   {
      const double centerU = (double)pu;
      const double centerV = (double)pv;

      for (int y = 0; y < size; y++)
      {
         const double v = (double)y / (size - 1);
         const double dv = v - centerV;
         for (int x = 0; x < size; x++)
         {
            const double u = (double)x / (size - 1);
            const double du = u - centerU;
            const double distSq = du * du + dv * dv;
            const double w = std::exp(-distSq * 8.0);

            const size_t i = ((size_t)y * size + x) * 4;
            const double r = mPixels[i] / 255.0;
            const double g = mPixels[i + 1] / 255.0;
            const double b = mPixels[i + 2] / 255.0;
            const double a = mPixels[i + 3] / 255.0;
            const double lum = 0.299 * r + 0.587 * g + 0.114 * b;

            sumR += r * w; sumG += g * w; sumB += b * w; sumA += a * w;
            sumLum += lum * w;
            sumLum2 += lum * lum * w;

            const double mx = std::max(r, std::max(g, b));
            const double mn = std::min(r, std::min(g, b));
            sumSat += ((mx > 1e-5) ? (mx - mn) / mx : 0.0) * w;

            sampleWeightTotal += w;

            if (haveHistory)
            {
               const double prevR = mPrevPixels[i] / 255.0;
               const double prevG = mPrevPixels[i + 1] / 255.0;
               const double prevB = mPrevPixels[i + 2] / 255.0;
               motion += (std::fabs(r - prevR) + std::fabs(g - prevG) + std::fabs(b - prevB)) * (w / 3.0);
            }
         }
      }
   }
   else // kGlobalAverage
   {
      for (int y = 0; y < size; y++)
      {
         for (int x = 0; x < size; x++)
         {
            const size_t i = ((size_t)y * size + x) * 4;
            const double r = mPixels[i] / 255.0;
            const double g = mPixels[i + 1] / 255.0;
            const double b = mPixels[i + 2] / 255.0;
            const double a = mPixels[i + 3] / 255.0;
            const double lum = 0.299 * r + 0.587 * g + 0.114 * b;

            sumR += r; sumG += g; sumB += b; sumA += a;
            sumLum += lum;
            sumLum2 += lum * lum;

            const double mx = std::max(r, std::max(g, b));
            const double mn = std::min(r, std::min(g, b));
            sumSat += (mx > 1e-5) ? (mx - mn) / mx : 0.0;

            weightedX += x * lum;
            weightedY += y * lum;
            weightTotal += lum;

            sampleWeightTotal += 1.0;

            if (haveHistory)
               motion += std::fabs(lum - (0.299 * mPrevPixels[i] + 0.587 * mPrevPixels[i + 1] + 0.114 * mPrevPixels[i + 2]) / 255.0);
         }
      }
   }

   mPrevPixels = mPixels;

   const double invWeight = (sampleWeightTotal > 1e-6) ? (1.0 / sampleWeightTotal) : 1.0;
   mRawR = (float)(sumR * invWeight);
   mRawG = (float)(sumG * invWeight);
   mRawB = (float)(sumB * invWeight);
   mRawA = (float)(sumA * invWeight);
   mRawLum = (float)(sumLum * invWeight);
   mRawDelta = haveHistory ? (float)std::clamp(motion * invWeight * (sampleMode == kGlobalAverage ? 8.0 : 6.0), 0.0, 1.0) : 0.0f;

   const double meanLum = mRawLum;
   const double variance = std::max(0.0, sumLum2 * invWeight - meanLum * meanLum);

   const float maxRGB = std::max(mRawR, std::max(mRawG, mRawB));
   const float minRGB = std::min(mRawR, std::min(mRawG, mRawB));
   float rawHue = 0.0f;
   if (maxRGB - minRGB > 1e-5f)
   {
      if (maxRGB == mRawR)
      {
         rawHue = (mRawG - mRawB) / (maxRGB - minRGB);
         if (rawHue < 0.0f) rawHue += 6.0f;
      }
      else if (maxRGB == mRawG)
      {
         rawHue = ((mRawB - mRawR) / (maxRGB - minRGB)) + 2.0f;
      }
      else
      {
         rawHue = ((mRawR - mRawG) / (maxRGB - minRGB)) + 4.0f;
      }
      rawHue /= 6.0f;
   }

   const float mathRes = ComputeMathResult(mRawR, mRawG, mRawB, mRawA, mRawLum, mRawDelta);

   float target[kOutputCount];
   target[kResult] = mathRes;
   target[kBrightness] = (float)meanLum;
   target[kContrast] = (float)std::min(1.0, std::sqrt(variance) * 3.0);
   target[kRed] = mRawR;
   target[kGreen] = mRawG;
   target[kBlue] = mRawB;
   target[kSaturation] = (float)(sumSat * invWeight);
   target[kHue] = rawHue;
   target[kMotion] = mRawDelta;
   target[kCentroidX] = weightTotal > 1e-5 ? (float)(weightedX / weightTotal / (size - 1)) : 0.5f;
   target[kCentroidY] = weightTotal > 1e-5 ? (float)(weightedY / weightTotal / (size - 1)) : 0.5f;

   const float k = std::clamp(1.0f - smoothing, 0.01f, 1.0f);
   for (int i = 0; i < kOutputCount; i++)
      mValues[i] += (target[i] - mValues[i]) * k;
}

void ImageAnalyzeNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;

   if (!mInput.IsConnected())
      return;
   mInput.Pull(frameId);

   if (!mShaderTried)
   {
      mShaderTried = true;
      mProgram = GLUtil::CompileProgram(kDownsampleFrag);
   }
   if (mProgram == 0)
      return;

   // Rate-limit the readback; every frame would serialise CPU and GPU.
   const double now = Transport::Instance().Seconds();
   const double interval = 1.0 / std::max(1.0f, sampleRate);
   if (mLastSampleSeconds >= 0.0 && now >= mLastSampleSeconds && now - mLastSampleSeconds < interval)
      return;
   mLastSampleSeconds = now;

   Analyze();
}

// =========================================================== Audio Analyze

namespace
{
   const char* kAudioOutputNames[] = {
      "level", "low", "mid", "high", "onset",
      "b1", "b2", "b3", "b4", "b5", "b6", "b7", "b8"
   };
}

AudioAnalyzeNode::AudioAnalyzeNode()
{
   for (int i = 0; i < kOutputCount; i++)
   {
      mTaps[i].owner = this;
      mTaps[i].index = i;
   }
}

// ~AudioAnalyzeNode, AudioNodeForNotePorts and CookIfNeeded all need
// AudioAnalyzerAudioNode complete, so they are defined below its class body
// rather than here.

const char* AudioAnalyzeNode::OutputLabel(int index) const
{
   if (index < 0 || index >= kOutputCount)
      return "out";
   return kAudioOutputNames[index];
}

IModulator* AudioAnalyzeNode::ModulatorOutput(int index)
{
   if (index < 0 || index >= kOutputCount)
      return nullptr;
   return &mTaps[index];
}

bool AudioAnalyzeNode::Start()
{
   std::string error;
   if (Platform::AudioStart(error))
   {
      mStatus = "listening to " + Platform::AudioDeviceName();
      return true;
   }
   mStatus = error;
   return false;
}

void AudioAnalyzeNode::Stop()
{
   Platform::AudioStop();
   mStatus = "stopped";
}

bool AudioAnalyzeNode::IsRunning() const
{
   if (input.IsConnected())
      return true; // a patched source is always "running" - it just may be silent
   return Platform::AudioIsRunning();
}

float AudioAnalyzeNode::Value(int index) const
{
   float v = 0.0f;
   switch (index)
   {
      case kLevel: v = mLevels.rms; break;
      case kLow: v = mLevels.low; break;
      case kMid: v = mLevels.mid; break;
      case kHigh: v = mLevels.high; break;
      case kOnset: v = mOnsetEnvelope; break;
      default:
      {
         const int band = index - kBand0;
         if (band >= 0 && band < 8)
         {
            // 16 analysis bands folded down to the 8 exposed outputs
            v = std::max(mLevels.bands[band * 2], mLevels.bands[band * 2 + 1]);
         }
         break;
      }
   }
   return std::min(1.0f, std::max(0.0f, v * gain));
}


// ============================================================== Audio File
//
// AudioFilePlayerAudioNode is AudioFileNode's audio-thread half - the same
// two-object split SamplerNode/AudioSamplerNode use (see SamplerNode.h's
// class comment). It owns a decoded Platform::SampleBuffer (handed over
// through the same lock-free SampleSlot mailbox SamplerNode uses) and plays
// it back at a fixed rate 1.0 (no pitch/speed controls on this node), while
// independently running the same FFT-based level/band/onset analysis
// Platform.mm's live-input Analyser used to do, so Levels() keeps working
// unchanged for AudioAnalyzeNode's fileSource path and DrawAudioFileParams.
// Everything here obeys the AudioNode real-time contract: every buffer is
// fixed-size and preallocated as a member, no allocation/lock/std::string
// touches the audio thread.
namespace
{
   constexpr int kFileVolumeParam = 0;
   constexpr int kFileGainParam = 1;
   constexpr int kFilePitchParam = 2; // semitones - see AudioFileNode::pitch

   constexpr int kAnalysisFftLog2 = 10; // 1024-point FFT, same size Platform.mm's live analyser used
   constexpr int kAnalysisFftSize = 1 << kAnalysisFftLog2;
   constexpr int kAnalysisSpectrumSize = kAnalysisFftSize / 2;
}

// The FFT level/band/onset analysis that used to live inline in
// AudioFilePlayerAudioNode, lifted out so AudioAnalyzerAudioNode (Audio
// Analyze's own audio-thread half) can run the identical analysis on whatever
// audio cable is patched into it. Both callers get the same numbers for the
// same signal, which is the point: an Audio File analysed through a cable must
// read exactly as it did through the old fileSource pointer.
//
// Owns its FFT setup, so construct and destroy it on the main thread only.
// Push()/RunIfWindowFull() are the audio-thread half and obey the AudioNode
// real-time contract - every buffer is a fixed-size member, nothing allocates.
// ReadLevels() is the main-thread reader; see the double-buffer publish at the
// bottom of RunIfWindowFull for why that is safe without a lock.
class SpectrumAnalyser
{
public:
   SpectrumAnalyser()
   {
#if defined(__APPLE__)
      mFftSetup = vDSP_create_fftsetup(kAnalysisFftLog2, FFT_RADIX2);
      vDSP_hann_window(mWindow, kAnalysisFftSize, vDSP_HANN_NORM);
#else
      mFft.Prepare(kAnalysisFftLog2);
      PortableFft::HannWindowNorm(mWindow, kAnalysisFftSize);
#endif
   }

   ~SpectrumAnalyser()
   {
#if defined(__APPLE__)
      if (mFftSetup != nullptr)
         vDSP_destroy_fftsetup(mFftSetup);
#endif
   }

   void SetSampleRate(double sampleRate) { mSampleRate = sampleRate; }

   void SetSmoothing(float attack, float release)
   {
      mAttack.store(std::clamp(attack, 0.01f, 1.0f), std::memory_order_relaxed);
      mRelease.store(std::clamp(release, 0.005f, 1.0f), std::memory_order_relaxed);
   }

   // Audio thread. Drops the accumulated window so a new source's spectrum
   // doesn't bleed into the previous one's readings.
   void Reset()
   {
      mRingWrite = 0;
      mRingCount = 0;
      mPrevFlux = 0.0f;
      std::memset(mPrevMagnitude, 0, sizeof(mPrevMagnitude));
      mSmoothed = Platform::AudioLevels();
   }

   void Push(float s)
   {
      mRing[mRingWrite] = s;
      mRingWrite = (mRingWrite + 1) % kAnalysisFftSize;
      if (mRingCount < kAnalysisFftSize)
         mRingCount++;
   }

   // Main thread. Latest published analysis snapshot.
   Platform::AudioLevels ReadLevels() const
   {
      Platform::AudioLevels out = mLevelsPublish[mLevelsReady.load(std::memory_order_acquire)];
      // Onset is a one-shot flag: read-and-clear here (rather than letting
      // the audio thread clear it after publishing) so a fast analysis
      // cadence relative to CookIfNeeded's once-a-frame reads can never
      // drop one - matches Platform.mm's old ReadFrom() contract exactly.
      out.onset = mOnsetPending.exchange(false, std::memory_order_acq_rel);
      return out;
   }

   // Runs the same FFT-based analysis Platform.mm's ProcessInto used to run
   // on the tap callback, over the most recent kAnalysisFftSize samples, once
   // enough have arrived. Every buffer here is a fixed-size member - no
   // allocation on this, the audio thread.
   void RunIfWindowFull()
   {
      if (mRingCount < kAnalysisFftSize)
         return;

      for (int i = 0; i < kAnalysisFftSize; i++)
         mLinear[i] = mRing[(mRingWrite + i) % kAnalysisFftSize];

      float rms = 0.0f, peak = 0.0f;
      for (int i = 0; i < kAnalysisFftSize; i++)
      {
         const float v = mLinear[i];
         rms += v * v;
         peak = std::max(peak, std::fabs(v));
      }
      rms = std::sqrt(rms / (float)kAnalysisFftSize);

#if defined(__APPLE__)
      vDSP_vmul(mLinear, 1, mWindow, 1, mWindowedScratch, 1, kAnalysisFftSize);

      DSPSplitComplex split = { mReal, mImag };
      vDSP_ctoz((const DSPComplex*)mWindowedScratch, 2, &split, 1, kAnalysisSpectrumSize);
      vDSP_fft_zrip(mFftSetup, &split, 1, kAnalysisFftLog2, FFT_FORWARD);

      vDSP_zvabs(&split, 1, mMagnitude, 1, kAnalysisSpectrumSize);
#else
      for (int i = 0; i < kAnalysisFftSize; i++)
         mWindowedScratch[i] = mLinear[i] * mWindow[i];
      mFft.Forward(mWindowedScratch, kAnalysisFftLog2, mReal, mImag);
      for (int i = 0; i < kAnalysisSpectrumSize; i++)
         mMagnitude[i] = std::sqrt(mReal[i] * mReal[i] + mImag[i] * mImag[i]);
#endif
      const float norm = 2.0f / (float)kAnalysisFftSize;
      for (int i = 0; i < kAnalysisSpectrumSize; i++)
         mMagnitude[i] *= norm;

      float flux = 0.0f;
      for (int i = 0; i < kAnalysisSpectrumSize; i++)
         flux += std::max(0.0f, mMagnitude[i] - mPrevMagnitude[i]);
      const bool onset = flux > mPrevFlux * 1.6f && flux > 0.02f;
      mPrevFlux = mPrevFlux * 0.7f + flux * 0.3f;
      std::memcpy(mPrevMagnitude, mMagnitude, sizeof(mMagnitude));
      if (onset)
         mOnsetPending.store(true, std::memory_order_relaxed);

      const double nyquist = mSampleRate * 0.5;
      auto rangeEnergy = [this, nyquist](double fromHz, double toHz) {
         const int lo = std::max(1, (int)(fromHz / nyquist * kAnalysisSpectrumSize));
         const int hi = std::min(kAnalysisSpectrumSize - 1, (int)(toHz / nyquist * kAnalysisSpectrumSize));
         float sum = 0.0f; int count = 0;
         for (int i = lo; i <= hi; i++) { sum += mMagnitude[i]; count++; }
         return count > 0 ? sum / count : 0.0f;
      };

      float bands[Platform::kAudioBands] = { 0 };
      for (int b = 0; b < Platform::kAudioBands; b++)
      {
         const double loHz = 20.0 * std::pow(nyquist / 20.0, (double)b / Platform::kAudioBands);
         const double hiHz = 20.0 * std::pow(nyquist / 20.0, (double)(b + 1) / Platform::kAudioBands);
         bands[b] = rangeEnergy(loHz, hiHz);
      }

      auto shape = [](float v) { return std::min(1.0f, std::sqrt(v * 12.0f)); };

      const float attack = mAttack.load(std::memory_order_relaxed);
      const float release = mRelease.load(std::memory_order_relaxed);
      auto smooth = [attack, release](float prev, float target) {
         const float rate = (target > prev) ? attack : release;
         return prev + (target - prev) * rate;
      };

      mSmoothed.rms = smooth(mSmoothed.rms, std::min(1.0f, rms * 3.0f));
      mSmoothed.peak = smooth(mSmoothed.peak, std::min(1.0f, peak));
      mSmoothed.low = smooth(mSmoothed.low, shape((float)rangeEnergy(20.0, 250.0)));
      mSmoothed.mid = smooth(mSmoothed.mid, shape((float)rangeEnergy(250.0, 2000.0)));
      mSmoothed.high = smooth(mSmoothed.high, shape((float)rangeEnergy(2000.0, 16000.0)));
      for (int b = 0; b < Platform::kAudioBands; b++)
         mSmoothed.bands[b] = smooth(mSmoothed.bands[b], shape(bands[b]));

      // Double-buffer publish: the audio thread always writes the buffer
      // NOT currently marked ready, then flips the ready index - the same
      // lock-free-ish handoff Platform.h documents for AudioLevels
      // elsewhere (a torn read is, at worst, one stale frame of meter data).
      const int next = 1 - mLevelsReady.load(std::memory_order_relaxed);
      mLevelsPublish[next] = mSmoothed;
      mLevelsReady.store(next, std::memory_order_release);
   }

private:
   double mSampleRate = 44100.0;
   std::atomic<float> mAttack { 0.5f };
   std::atomic<float> mRelease { 0.12f };

#if defined(__APPLE__)
   FFTSetup mFftSetup = nullptr;
#else
   PortableFft::RealFft mFft;
#endif
   float mWindow[kAnalysisFftSize] = {};
   float mRing[kAnalysisFftSize] = {};
   int mRingWrite = 0;
   int mRingCount = 0;
   float mLinear[kAnalysisFftSize] = {};
   float mWindowedScratch[kAnalysisFftSize] = {};
   float mReal[kAnalysisSpectrumSize] = {};
   float mImag[kAnalysisSpectrumSize] = {};
   float mMagnitude[kAnalysisSpectrumSize] = {};
   float mPrevMagnitude[kAnalysisSpectrumSize] = {};
   float mPrevFlux = 0.0f;

   Platform::AudioLevels mSmoothed;
   Platform::AudioLevels mLevelsPublish[2];
   std::atomic<int> mLevelsReady { 0 };
   mutable std::atomic<bool> mOnsetPending { false };
};

// ReadBufferInterp and ClipTimeStretch live in audio/dsp/ClipTimeStretch.h
// (shared with the Arrangement Timeline's self-contained Audio Sample
// voices, see AudioSampleVoice) - included above.

class AudioFilePlayerAudioNode : public AudioNode
{
public:
   // SpectrumAnalyser's constructor allocates its FFT setup - main thread
   // only, never on the audio thread (mirrors PaulStretchNode's mFftSetup
   // lifetime).
   AudioFilePlayerAudioNode() = default;

   void PrepareToPlay(double sampleRate, int maxBlockSize) override
   {
      mSampleRate = sampleRate;
      mStretcher.Prepare(sampleRate, std::max(maxBlockSize, 1));
      mClipActive = false;
      mAnalyser.SetSampleRate(sampleRate);
      mMailbox.PrepareToPlay(sampleRate);
      mMailbox.SetImmediate(kFileVolumeParam, mVolume.load(std::memory_order_relaxed));
      mMailbox.SetImmediate(kFileGainParam, mGain.load(std::memory_order_relaxed));
      mMailbox.SetImmediate(kFilePitchParam, mPitchSemitones.load(std::memory_order_relaxed));
   }

   // Main thread only. Hands over ownership of a freshly decoded buffer.
   void PushBuffer(Platform::SampleBuffer* buf) { mSampleSlot.Push(buf); }

   // Main thread only, once per frame from CookIfNeeded.
   void DrainRetired() { mSampleSlot.DrainRetired(); }

   void PushParams(float volume, float gain, float attack, float release, bool loop, bool monitor, float pitchSemitones = 0.0f)
   {
      mVolume.store(volume, std::memory_order_relaxed);
      mGain.store(gain, std::memory_order_relaxed);
      mPitchSemitones.store(pitchSemitones, std::memory_order_relaxed);
      mMailbox.Push(kFileVolumeParam, volume);
      mMailbox.Push(kFileGainParam, gain);
      mMailbox.Push(kFilePitchParam, pitchSemitones);
      mAnalyser.SetSmoothing(attack, release);
      mLoop.store(loop, std::memory_order_relaxed);
      mMonitor.store(monitor, std::memory_order_relaxed);
   }

   // Transport control - plain atomics, no mailbox needed since these are
   // one-shot requests/flags rather than smoothed audio params. Called from
   // the main thread (Play/Pause/Restart on AudioFileNode) or, via
   // RequestRetrigger() below, from the audio thread itself
   // (AudioEngine::RunTopology's Arrangement Timeline retrigger lookahead) -
   // safe either way since it is just an atomic store.
   void RequestPlay() { mPlaying.store(true, std::memory_order_relaxed); }
   void RequestPause() { mPlaying.store(false, std::memory_order_relaxed); }
   void RequestRestart() { mRestartRequested.store(true, std::memory_order_release); }
   bool IsPlaying() const { return mPlaying.load(std::memory_order_relaxed); }

   // Arrangement Timeline retrigger: seeking back to frame 0 is exactly what
   // Restart already does, so this clip-driven trigger reuses it rather than
   // adding a second flag.
   void RequestRetrigger() override { RequestRestart(); }

   // Arrangement Timeline per-clip pitch: pushed straight to the same
   // mailbox slot PushParams uses, deliberately NOT touching mPitchSemitones
   // (that atomic mirrors the node's own canvas pitch knob - folding a
   // transient clip override into it would make a later PrepareToPlay reseed
   // the mailbox with a stale per-clip value instead of the node's real
   // default). ParamMailbox::Push is documented main-thread-only, but this
   // callsite is audio-thread, same as RequestRetrigger() above and
   // RequestRestart()'s own dual-caller contract just above it - a plain
   // atomic store race with CookIfNeeded's own push is, at worst, one
   // block's pitch briefly reverting to the node's canvas value, inaudible
   // under the mailbox's per-block smoothing.
   void SetClipPitchOverride(float semitones) override { mMailbox.Push(kFilePitchParam, semitones); }

   // Arrangement Timeline Audio Sample position lock - see
   // AudioNode::SetClipSamplePosition. Audio thread only (RunTopology calls it
   // immediately before this node's own ProcessBlock in the same callback), so
   // plain members, consumed and cleared at the top of ProcessBlock.
   void SetClipSamplePosition(double sourceSeconds, double sourcePerSecond, float pitchSemitones, bool force) override
   {
      mClipPending = true;
      mClipSourceSeconds = sourceSeconds;
      mClipSourcePerSecond = sourcePerSecond;
      mClipPitch = pitchSemitones;
      mClipForce = mClipForce || force;
   }

   // Main thread. mFramePos and mActiveFileSampleRate are only ever written
   // by the audio thread and read here - 64-bit/double atomics are
   // lock-free on every platform this ships on, so this never blocks the
   // audio thread. mFramePos counts frames at the decoded file's own rate
   // (see ProcessBlock's mPos/mPlaybackRate), not the engine's mSampleRate,
   // so it must be divided by that same file rate to get real elapsed
   // seconds - using mSampleRate here would be wrong whenever the file's
   // rate differs from the engine's (e.g. a 44.1kHz file on a 48kHz engine).
   double PositionSeconds() const
   {
      const double rate = mActiveFileSampleRate.load(std::memory_order_relaxed);
      return rate > 0.0 ? (double)mFramePos.load(std::memory_order_relaxed) / rate : 0.0;
   }

   // Main thread. Latest published analysis snapshot - lock-free-safe to
   // read concurrently with the audio thread publishing a new one.
   Platform::AudioLevels ReadLevels() const { return mAnalyser.ReadLevels(); }

   void ProcessBlock(const AudioBuffer* const* /*inputs*/, int /*numInputs*/, AudioBuffer& buffer) override
   {
      // Adopt a newly loaded buffer, if any, at the top of the block - never
      // mid-block. A fresh load always restarts from the top (matches the
      // old AudioFileOpen/ScheduleFile, which always began at framePosition
      // 0) and resets the analysis window so a previous file's spectrum
      // doesn't bleed into the new one's first readings.
      if (mSampleSlot.SwapIn())
      {
         mActiveBuffer = mSampleSlot.Active();
         mPos = 0.0;
         mClipActive = false;
         mFramePos.store(0, std::memory_order_relaxed);
         mAnalyser.Reset();
         const double fileRate = (mActiveBuffer != nullptr && mActiveBuffer->sampleRate > 0.0)
            ? mActiveBuffer->sampleRate : mSampleRate;
         mPlaybackRate = (fileRate > 0.0 && mSampleRate > 0.0) ? fileRate / mSampleRate : 1.0;
         mActiveFileSampleRate.store(fileRate, std::memory_order_relaxed);
      }
      // Recomputed every block, not only on swap-in: a PrepareToPlay at a new
      // device rate after the buffer landed would otherwise leave it stale.
      if (mActiveBuffer != nullptr && mActiveBuffer->sampleRate > 0.0 && mSampleRate > 0.0)
         mPlaybackRate = mActiveBuffer->sampleRate / mSampleRate;

      for (int ch = 0; ch < buffer.numChannels; ch++)
         std::fill(buffer.channels[ch], buffer.channels[ch] + buffer.numFrames, 0.0f);

      if (mRestartRequested.exchange(false, std::memory_order_acq_rel))
      {
         mPos = 0.0;
         mFramePos.store(0, std::memory_order_relaxed);
      }

      const bool monitor = mMonitor.load(std::memory_order_relaxed);
      const bool hasBuffer = mActiveBuffer != nullptr && mActiveBuffer->numFrames > 0;
      const bool clipBlock = mClipPending;
      mClipPending = false;

      if (clipBlock)
      {
         ProcessClipBlock(buffer, hasBuffer, monitor);
      }
      else
      {
         mClipActive = false;
         const bool loop = mLoop.load(std::memory_order_relaxed);
         // Pause and resume ramp over 5 ms: cutting a waveform mid-cycle clicks.
         const float playStep = (float)(1.0 / (0.005 * (mSampleRate > 0.0 ? mSampleRate : 48000.0)));
         double fadePos = mPos; // the fade out reads on from here, without moving the playhead
         for (int i = 0; i < buffer.numFrames; i++)
         {
            const float volume = mMailbox.SmoothedValue(kFileVolumeParam);
            const float gain = mMailbox.SmoothedValue(kFileGainParam);
            // Canvas playback: varispeed, same "shift the read rate" pitch
            // model SamplerNode's NoteToRate uses, layered on the
            // file/engine sample-rate ratio.
            const float pitchRatio = powf(2.0f, mMailbox.SmoothedValue(kFilePitchParam) / 12.0f);

            float left = 0.0f, right = 0.0f;
            if (hasBuffer && mPlaying.load(std::memory_order_relaxed))
            {
               // From the top, keep the attack; from mid-file, ramp in.
               mPlayGain = mPos <= 0.0 ? 1.0f : std::min(1.0f, mPlayGain + playStep);
               left = ReadBufferInterp(*mActiveBuffer, 0, mPos) * mPlayGain;
               right = ReadBufferInterp(*mActiveBuffer, 1, mPos) * mPlayGain;
               mPos += mPlaybackRate * pitchRatio;
               fadePos = mPos;
               if (mPos >= (double)mActiveBuffer->numFrames)
               {
                  if (loop)
                     mPos = std::fmod(mPos, (double)mActiveBuffer->numFrames);
                  else
                  {
                     mPos = (double)mActiveBuffer->numFrames;
                     mPlaying.store(false, std::memory_order_relaxed);
                     mPlayGain = 0.0f; // the file ran out: nothing left to fade
                  }
               }
            }
            else if (hasBuffer && mPlayGain > 0.0f && fadePos < (double)mActiveBuffer->numFrames)
            {
               mPlayGain = std::max(0.0f, mPlayGain - playStep);
               left = ReadBufferInterp(*mActiveBuffer, 0, fadePos) * mPlayGain;
               right = ReadBufferInterp(*mActiveBuffer, 1, fadePos) * mPlayGain;
               fadePos += mPlaybackRate * pitchRatio;
            }
            WriteFrame(buffer, i, left * volume, right * volume, gain, monitor);
         }
         mFramePos.store((int64_t)mPos, std::memory_order_relaxed);
      }

      mAnalyser.RunIfWindowFull();
   }

private:
   void WriteFrame(AudioBuffer& buffer, int i, float left, float right, float gain, bool monitor)
   {
      // Still analysed while `monitor` is off - "silent but still analysed"
      // always meant this node's own output, scoped to the graph.
      mAnalyser.Push(0.5f * (left + right) * gain);
      if (!monitor)
         return;
      for (int ch = 0; ch < buffer.numChannels; ch++)
         buffer.channels[ch][i] = (ch % 2 == 0) ? left : right;
   }

   // Arrangement Timeline Audio Sample block. The audio is a pure function of
   // the timeline: RunTopology hands over which source second belongs at this
   // block's first frame and how many source seconds pass per real second
   // (1 unsynced, projectTempo/sampleBpm synced). The node follows that with
   // its own nominal cursor and only re-seeks when told to (a transport
   // discontinuity) or when the requested position has moved more than a few
   // milliseconds from where continuous playback would be (a window change, a
   // tempo change on an unsynced clip, a topology swap onto a fresh node).
   // Continuous playback never re-seeks, so a split clip's two halves and an
   // uninterrupted play stay seamless. Pitch is time-preserving here: the
   // stretcher runs at sourcePerSecond / pitchRatio and the ring is read
   // pitchRatio times faster, so pitch never moves the audio off its box.
   void ProcessClipBlock(AudioBuffer& buffer, bool hasBuffer, bool monitor)
   {
      if (!hasBuffer)
      {
         mClipActive = false;
         for (int i = 0; i < buffer.numFrames; i++)
            WriteFrame(buffer, i, 0.0f, 0.0f, 1.0f, false);
         return;
      }

      const double fileRate = mActiveBuffer->sampleRate > 0.0 ? mActiveBuffer->sampleRate : mSampleRate;
      // Signed: a reversed clip reads the file backwards.
      const bool reversed = mClipSourcePerSecond < 0.0;
      const double sourcePerOutput = mPlaybackRate * mClipSourcePerSecond;
      const double target = mClipSourceSeconds * fileRate;
      const double driftLimit = 0.005 * fileRate;

      bool reseek = !mClipActive || mClipForce;
      mClipForce = false;
      if (!reseek && std::fabs(target - mClipSource) > driftLimit)
      {
         reseek = true;
         gClipSampleDriftReseeks.fetch_add(1, std::memory_order_relaxed);
      }
      if (reseek)
         mClipSource = target;

      // rate = source seconds per output second. 1 with no pitch shift is a
      // plain resampled read (bit-exact interpolation, zero latency); anything
      // else goes through the spectral stretcher. The mode is only chosen on
      // a re-anchor or when the parameters leave "plain", so tempo automation
      // grazing exactly 1.0 doesn't flip modes mid-note.
      const double rate = std::clamp(std::fabs(mClipSourcePerSecond), 0.05, 20.0);
      // Reversed reads straight off the buffer (the stretcher only runs
      // forward), so a reversed clip's pitch follows its speed.
      const bool plain = reversed || (std::fabs(rate - 1.0) < 1e-4 && mClipPitch == 0.0f);
      const bool canStretch = mStretcher.Prepared() && !reversed;
      bool direct = mClipDirect;
      if (reseek || !mClipActive)
         direct = plain || !canStretch;
      else if (!plain && canStretch)
         direct = false;
      if (reversed)
         direct = true;

      // Input frames are the source at engine-rate spacing.
      const double fileFramesPerInput = mPlaybackRate;
      const double inputFrame = mClipSource / std::max(1e-9, fileFramesPerInput);
      if (!direct)
      {
         mStretcher.SetPitch(mClipPitch);
         if (reseek || mClipDirect)
            mStretcher.Start(*mActiveBuffer, fileFramesPerInput, inputFrame, rate);
         mStretcher.Render(*mActiveBuffer, fileFramesPerInput, inputFrame, rate, buffer.numFrames);
      }
      mClipDirect = direct;
      mClipActive = true;

      for (int i = 0; i < buffer.numFrames; i++)
      {
         const float volume = mMailbox.SmoothedValue(kFileVolumeParam);
         const float gain = mMailbox.SmoothedValue(kFileGainParam);
         float left = 0.0f, right = 0.0f;
         if (direct)
         {
            left = ReadBufferInterp(*mActiveBuffer, 0, mClipSource);
            right = ReadBufferInterp(*mActiveBuffer, 1, mClipSource);
         }
         else
         {
            left = mStretcher.Out(0, i);
            right = mStretcher.Out(1, i);
         }
         mClipSource += sourcePerOutput;
         WriteFrame(buffer, i, left * volume, right * volume, gain, monitor);
      }
      mFramePos.store((int64_t)std::max(0.0, mClipSource), std::memory_order_relaxed);
   }

   double mSampleRate = 44100.0;
   double mPlaybackRate = 1.0; // decoded file's sampleRate / engine's mSampleRate
   std::atomic<double> mActiveFileSampleRate { 44100.0 }; // for PositionSeconds() - see its comment
   ParamMailbox mMailbox;

   std::atomic<float> mVolume { 0.8f };
   std::atomic<float> mGain { 1.0f };
   std::atomic<float> mPitchSemitones { 0.0f };
   std::atomic<bool> mLoop { true };
   std::atomic<bool> mMonitor { true };

   std::atomic<bool> mPlaying { false };
   float mPlayGain = 0.0f; // audio thread only: the pause/resume ramp
   std::atomic<bool> mRestartRequested { false };
   std::atomic<int64_t> mFramePos { 0 };
   double mPos = 0.0; // audio-thread-only canvas playback cursor, source frames

   // Arrangement Timeline Sample state, audio thread only - see
   // SetClipSamplePosition/ProcessClipBlock.
   bool mClipPending = false;
   bool mClipForce = false;
   bool mClipActive = false;
   bool mClipDirect = true;
   double mClipSourceSeconds = 0.0;
   double mClipSourcePerSecond = 1.0;
   float mClipPitch = 0.0f;
   double mClipSource = 0.0;   // nominal source frame of the next output frame
   ClipTimeStretch mStretcher;

   Platform::SampleBuffer* mActiveBuffer = nullptr;
   SampleSlot mSampleSlot;

   SpectrumAnalyser mAnalyser;
};

// ------------------------------------------------- Audio Analyze (audio half)
//
// Audio Analyze's own AudioNode. It exists so the node can analyse ANY audio
// cable patched into it rather than only an Audio File: the file node could be
// read through a direct AudioFileNode* because it happened to own an analyser
// of its own, but a Filter, a Mixer, an Oscillator or Audio In has no such
// thing to borrow, and the only place their signal exists at all is a buffer on
// the audio thread. So Audio Analyze runs its own SpectrumAnalyser over its
// input buffer, exactly the analysis AudioFilePlayerAudioNode runs over its own
// output, and publishes the same Platform::AudioLevels for CookIfNeeded to read.
//
// Passes its input through to its output unchanged, so it can also sit inline
// in a chain rather than only hanging off it as a tap.
class AudioAnalyzerAudioNode : public AudioNode
{
public:
   void PrepareToPlay(double sampleRate, int /*maxBlockSize*/) override
   {
      mAnalyser.SetSampleRate(sampleRate);
   }

   void PushParams(float attack, float release) { mAnalyser.SetSmoothing(attack, release); }

   Platform::AudioLevels ReadLevels() const { return mAnalyser.ReadLevels(); }

   void Reset() override { mAnalyser.Reset(); }

   void ProcessBlock(const AudioBuffer* const* inputs, int numInputs, AudioBuffer& buffer) override
   {
      const AudioBuffer* in = (numInputs > 0) ? inputs[0] : nullptr;
      for (int i = 0; i < buffer.numFrames; i++)
      {
         // Analyse the mono sum of whatever arrived, matching what the file
         // player analyses (its single channel) and what Platform.mm's live
         // tap analyses (channel 0 of the mic).
         float mono = 0.0f;
         if (in != nullptr && in->numChannels > 0 && i < in->numFrames)
         {
            for (int ch = 0; ch < in->numChannels; ch++)
               mono += in->channels[ch][i];
            mono /= (float)in->numChannels;
         }
         mAnalyser.Push(mono);
         for (int ch = 0; ch < buffer.numChannels; ch++)
            buffer.channels[ch][i] = (in != nullptr && ch < in->numChannels && i < in->numFrames)
                                        ? in->channels[ch][i]
                                        : mono;
      }
      mAnalyser.RunIfWindowFull();
   }

private:
   SpectrumAnalyser mAnalyser;
};

// The three AudioAnalyzeNode members that need AudioAnalyzerAudioNode complete
// (see the placeholder comment up at the node's other definitions).

AudioAnalyzeNode::~AudioAnalyzeNode()
{
   // The live mic tap is process-wide; leave it running for any other audio
   // nodes. mAudioNode is this node's own and dies with it.
}

void AudioAnalyzeNode::EnsureAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioAnalyzerAudioNode>();
}

AudioNode* AudioAnalyzeNode::AudioNodeForNotePorts()
{
   EnsureAudioNode();
   return mAudioNode.get();
}

void AudioAnalyzeNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;

   Platform::AudioSetSmoothing(attack, release);
   Platform::AudioSetGain(1.0f);

   if (input.IsConnected())
   {
      // The cable's own upstream node is cooked by the normal graph walk;
      // all that is needed here is this frame's params and the latest
      // snapshot the audio thread published.
      EnsureAudioNode();
      mAudioNode->PushParams(attack, release);
   }
   RefreshAnalysis(frameId);
}

void AudioAnalyzeNode::RefreshAnalysis(int frameId)
{
   if (mLastAnalysisFrame == frameId)
      return;
   mLastAnalysisFrame = frameId;

   Platform::AudioLevels levels;
   bool running = false;
   if (input.IsConnected())
   {
      EnsureAudioNode();
      levels = mAudioNode->ReadLevels();
      running = true;
   }
   else
   {
      running = Platform::AudioRead(levels);
   }

   const double now = Transport::Instance().Seconds();
   const double dt = std::max(0.0, std::min(0.25, now - mLastSeconds));
   mLastSeconds = now;

   if (running)
   {
      mLevels = levels;
      // Onset is a one-shot flag; stretch it into a decaying envelope so it is
      // actually usable as a modulation source.
      if (levels.onset)
         mOnsetEnvelope = 1.0f;
      else if (onsetHold > 0.0f)
         mOnsetEnvelope = std::max(0.0f, mOnsetEnvelope - (float)(dt / onsetHold));
      else
         mOnsetEnvelope = 0.0f;
   }
   else
   {
      mOnsetEnvelope = 0.0f;
   }
}

AudioFileNode::AudioFileNode() = default;
AudioFileNode::~AudioFileNode() = default;

AudioNode* AudioFileNode::GetAudioNode()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioFilePlayerAudioNode>();
   return mAudioNode.get();
}

bool AudioFileNode::Open(const std::string& path)
{
   auto* decoded = new Platform::SampleBuffer();
   std::string error;
   if (!AudioDecodeCache::DecodeCached(path, *decoded, error))
   {
      delete decoded;
      mStatus = error.empty() ? "failed to load" : error;
      return false;
   }

   return OpenFromDecoded(path, decoded);
}

bool AudioFileNode::OpenFromDecoded(const std::string& path, Platform::SampleBuffer* decoded)
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioFilePlayerAudioNode>();

   mDuration = decoded->sampleRate > 0.0 ? (double)decoded->numFrames / decoded->sampleRate : 0.0;
   // Non-owning: ownership of `decoded` passes to the audio thread via
   // PushBuffer/SampleSlot below, which may eventually retire-and-delete it
   // on a later reload. Buffer() exists only for the Arrange panel's static
   // waveform computation, which reads it synchronously right here (via
   // ArrangePollMediaImports, immediately after this call returns) - never
   // stashed and dereferenced later.
   mBuffer = decoded;
   if (decoded->envelopeHop == 0)
      DetectTransients(*decoded); // a caller that decoded without detecting
   mAudioNode->PushBuffer(decoded);
   mAudioNode->PushParams(volume, gain, attack, release, loop, monitor, pitch);
   mAudioNode->RequestRestart();

   mFileName = AppPaths::FsPath(path).filename().u8string();
   mFilePath = path;
   mStatus = "loaded";
   mLoaded = true;

   // RequiresAudioProcessing() now answers true - see its comment in
   // AnalyzeNodes.h for why this node needs an AudioTopologyEntry even with
   // no path to an Audio Out.
   AudioTopologyRequest::Request();
   return true;
}

void AudioFileNode::SweepPrepare()
{
   OpenFromDecoded("sweep-tone.wav", MakeSweepToneBuffer());
   Play();
}

void AudioFileNode::SweepPostAlter(const std::string& paramName, int& frameId)
{
   if (paramName != "followTransport")
      return;
   // followTransport only acts on a transport play -> pause edge between cooks. Drive one, then restore.
   Transport& tr = Transport::Instance();
   const bool was = tr.IsPlaying();
   tr.SetPlaying(true);
   CookIfNeeded(frameId++);
   tr.SetPlaying(false);
   CookIfNeeded(frameId++);
   tr.SetPlaying(was);
}

bool AudioFileNode::OpenViaDialog()
{
   const std::string path = Platform::OpenAudioDialog();
   if (path.empty())
      return false; // cancelled
   return Open(path);
}

void AudioFileNode::Play()
{
   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioFilePlayerAudioNode>();
   mAudioNode->RequestPlay();
}

void AudioFileNode::Pause()
{
   if (mAudioNode)
      mAudioNode->RequestPause();
}

void AudioFileNode::Restart()
{
   if (mAudioNode)
      mAudioNode->RequestRestart();
}

bool AudioFileNode::IsPlaying() const
{
   return mAudioNode && mAudioNode->IsPlaying();
}

double AudioFileNode::Position() const
{
   return mAudioNode ? mAudioNode->PositionSeconds() : 0.0;
}

void AudioFileNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;

   if (!mAudioNode)
      mAudioNode = std::make_unique<AudioFilePlayerAudioNode>();

   mAudioNode->PushParams(volume, gain, attack, release, loop, monitor, pitch);
   mAudioNode->DrainRetired();

   // Following the transport keeps the track locked to the same play/pause the
   // rest of the patch obeys, so a recording lines up with the audio.
   if (followTransport)
   {
      const bool transportPlaying = Transport::Instance().IsPlaying();
      if (transportPlaying != mWasTransportPlaying)
      {
         if (transportPlaying)
            Play();
         else
            Pause();
         mWasTransportPlaying = transportPlaying;
      }
   }

   RefreshAnalysis(frameId);
}

void AudioFileNode::RefreshAnalysis(int frameId)
{
   if (mLastAnalysisFrame == frameId || !mAudioNode)
      return;
   mLastAnalysisFrame = frameId;
   mLevels = mAudioNode->ReadLevels();
}
