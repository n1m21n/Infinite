#pragma once

#include <functional>
#include <limits>
#include <string>
#include <vector>

#include "core/AudioSummary.h"

namespace AudioOptimizer
{
   struct KnobSpec
   {
      int node = -1;
      std::string nodeRef; // optional string id or numeric index string
      std::string param;
      double lo = 0.0;
      double hi = 1.0;
      double init = std::numeric_limits<double>::quiet_NaN();
      bool logScale = false;
      bool logScaleExplicit = false;

      // Auto-enable log scaling for wide positive ranges (e.g. frequency 20..20000 Hz)
      bool EffectiveLogScale() const;
      double ToNormalized(double value) const;
      double FromNormalized(double u) const;
   };

   struct MetricTarget
   {
      double integratedLufs = std::numeric_limits<double>::quiet_NaN();
      double spectralCentroidHz = std::numeric_limits<double>::quiet_NaN();
      double spectralTiltDbPerOct = std::numeric_limits<double>::quiet_NaN();
      double spectralFlatness = std::numeric_limits<double>::quiet_NaN();
      double crestFactorDb = std::numeric_limits<double>::quiet_NaN();
      double stereoCorrelation = std::numeric_limits<double>::quiet_NaN();
      double lowEndCorrelation = std::numeric_limits<double>::quiet_NaN();
      double subDb = std::numeric_limits<double>::quiet_NaN();
      double lowDb = std::numeric_limits<double>::quiet_NaN();
      double lowMidDb = std::numeric_limits<double>::quiet_NaN();
      double midDb = std::numeric_limits<double>::quiet_NaN();
      double highMidDb = std::numeric_limits<double>::quiet_NaN();
      double airDb = std::numeric_limits<double>::quiet_NaN();

      bool HasAny() const;
   };

   struct OptimizeResult
   {
      double initialLoss = 0.0;
      double bestLoss = 0.0;
      double improvementRatio = 1.0;
      std::vector<double> bestValues;
      int evaluations = 0;
   };

   // Multi-Resolution STFT (256, 1024, 2048, 50% hop, Hann window) spectral convergence +
   // log-magnitude L1 loss + 20 ms temporal RMS envelope loss.
   // Evaluates mid (L+R)*0.5 and side (L-R)*0.5 (weighted 0.25 if either signal has side energy).
   // Returns 0.0 for identical finite buffers; strictly positive for perceptually distinct buffers.
   double MrStftLoss(const float* candL, const float* candR, int candFrames,
                     const float* tgtL, const float* tgtR, int tgtFrames,
                     double sampleRate);

   // Normalized squared error against requested AudioSummary metrics plus heavy penalties
   // for NaN/Inf, clipping, low-end phase cancellation, or silence.
   double MetricTargetLoss(const AudioSummary::Result& res, const MetricTarget& target);

   // Deterministic black-box optimizer operating in normalized [0, 1]^D knob space.
   // Uses boundary-aware Nelder-Mead simplex with deterministic coordinate-probe fallback.
   // `maxEvaluations` is clamped to [1, 200].
   OptimizeResult OptimizeBlackBox(const std::vector<KnobSpec>& knobs,
                                   int maxEvaluations,
                                   const std::function<double(const std::vector<double>&)>& evalFn);

   // Decodes a reference WAV/audio file via Platform::DecodeAudioFileToBuffer and resamples
   // linearly to `targetSampleRate` if needed, returning planar stereo L/R vectors.
   bool LoadTargetWav(const std::string& path, double targetSampleRate,
                      std::vector<float>& outL, std::vector<float>& outR,
                      std::string& outError);
}
