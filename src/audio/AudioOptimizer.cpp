#include "audio/AudioOptimizer.h"

#include "audio/dsp/PortableFft.h"
#include "platform/Platform.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace AudioOptimizer
{
   namespace
   {
      constexpr double kEps = 1e-6;
      constexpr double kEnvFloor = 1e-4;
      constexpr double kInvalidPenalty = 1000.0;

      double SafeSample(float v)
      {
         return std::isfinite(v) ? (double)v : 0.0;
      }

      // Compute single-channel MR-STFT loss across {256, 1024, 2048} FFT sizes.
      double SingleChannelMrStft(const std::vector<float>& cand,
                                 const std::vector<float>& tgt,
                                 PortableFft::RealFft& fft)
      {
         const int nSamples = (int)std::min(cand.size(), tgt.size());
         if (nSamples <= 0)
            return kInvalidPenalty;

         static constexpr int kLog2Sizes[] = { 8, 10, 11 }; // 256, 1024, 2048
         double totalLoss = 0.0;
         int resCount = 0;

         std::vector<float> win;
         std::vector<float> cFrame, tFrame;
         std::vector<float> cRe, cIm, tRe, tIm;

         for (int log2N : kLog2Sizes)
         {
            const int N = 1 << log2N;
            if (nSamples < N)
               continue;
            const int hop = N / 2;
            const int half = N / 2;

            win.resize((size_t)N);
            PortableFft::HannWindowNorm(win.data(), N);
            cFrame.resize((size_t)N);
            tFrame.resize((size_t)N);
            cRe.resize((size_t)half);
            cIm.resize((size_t)half);
            tRe.resize((size_t)half);
            tIm.resize((size_t)half);

            double diffSqSum = 0.0;
            double tgtSqSum = 0.0;
            double logMagL1 = 0.0;
            long long binCount = 0;

            for (int start = 0; start + N <= nSamples; start += hop)
            {
               for (int i = 0; i < N; i++)
               {
                  const float w = win[(size_t)i];
                  cFrame[(size_t)i] = cand[(size_t)(start + i)] * w;
                  tFrame[(size_t)i] = tgt[(size_t)(start + i)] * w;
               }
               fft.Forward(cFrame.data(), log2N, cRe.data(), cIm.data());
               fft.Forward(tFrame.data(), log2N, tRe.data(), tIm.data());

               // Bin 0 = DC (packed in re[0]), Nyquist packed in im[0], bins 1..half-1 complex.
               for (int k = 0; k <= half; k++)
               {
                  double mc = 0.0, mt = 0.0;
                  if (k == 0)
                  {
                     mc = std::fabs((double)cRe[0]) * 0.5;
                     mt = std::fabs((double)tRe[0]) * 0.5;
                  }
                  else if (k == half)
                  {
                     mc = std::fabs((double)cIm[0]) * 0.5;
                     mt = std::fabs((double)tIm[0]) * 0.5;
                  }
                  else
                  {
                     const double cr = (double)cRe[(size_t)k] * 0.5;
                     const double ci = (double)cIm[(size_t)k] * 0.5;
                     const double tr = (double)tRe[(size_t)k] * 0.5;
                     const double ti = (double)tIm[(size_t)k] * 0.5;
                     mc = std::sqrt(cr * cr + ci * ci);
                     mt = std::sqrt(tr * tr + ti * ti);
                  }
                  const double d = mc - mt;
                  diffSqSum += d * d;
                  tgtSqSum += mt * mt;
                  logMagL1 += std::fabs(std::log(mc + kEps) - std::log(mt + kEps));
                  binCount++;
               }
            }

            if (binCount > 0)
            {
               const double sc = std::sqrt(diffSqSum) / (std::sqrt(tgtSqSum) + kEps);
               const double lm = logMagL1 / (double)binCount;
               totalLoss += sc + lm;
               resCount++;
            }
         }

         if (resCount == 0)
         {
            // Fallback for very short buffers (< 256 samples): time-domain L2
            double diffSq = 0.0, tgtSq = 0.0;
            for (int i = 0; i < nSamples; i++)
            {
               const double d = (double)cand[(size_t)i] - (double)tgt[(size_t)i];
               diffSq += d * d;
               tgtSq += (double)tgt[(size_t)i] * (double)tgt[(size_t)i];
            }
            return std::sqrt(diffSq) / (std::sqrt(tgtSq) + kEps);
         }

         return totalLoss / (double)resCount;
      }

      double EnvelopeLoss(const std::vector<float>& cand,
                          const std::vector<float>& tgt,
                          double sampleRate)
      {
         const int nSamples = (int)std::min(cand.size(), tgt.size());
         const int frameLen = std::max(16, (int)std::lround(sampleRate * 0.020)); // 20 ms
         if (nSamples < frameLen)
            return 0.0;
         double sum = 0.0;
         int frames = 0;
         for (int start = 0; start + frameLen <= nSamples; start += frameLen)
         {
            double cSq = 0.0, tSq = 0.0;
            for (int i = 0; i < frameLen; i++)
            {
               const double cv = (double)cand[(size_t)(start + i)];
               const double tv = (double)tgt[(size_t)(start + i)];
               cSq += cv * cv;
               tSq += tv * tv;
            }
            const double cRms = std::sqrt(cSq / (double)frameLen);
            const double tRms = std::sqrt(tSq / (double)frameLen);
            sum += std::fabs(std::log(cRms + kEnvFloor) - std::log(tRms + kEnvFloor));
            frames++;
         }
         return frames > 0 ? (sum / (double)frames) : 0.0;
      }
   }

   bool KnobSpec::EffectiveLogScale() const
   {
      if (logScaleExplicit)
         return logScale && lo > 0.0 && hi > lo;
      return lo > 0.0 && hi > lo && (hi / lo) >= 20.0;
   }

   double KnobSpec::ToNormalized(double value) const
   {
      if (!(hi > lo))
         return 0.5;
      const double clamped = std::clamp(value, lo, hi);
      if (EffectiveLogScale())
      {
         const double l0 = std::log(lo);
         const double l1 = std::log(hi);
         return std::clamp((std::log(clamped) - l0) / (l1 - l0), 0.0, 1.0);
      }
      return std::clamp((clamped - lo) / (hi - lo), 0.0, 1.0);
   }

   double KnobSpec::FromNormalized(double u) const
   {
      const double c = std::clamp(u, 0.0, 1.0);
      if (!(hi > lo))
         return lo;
      if (EffectiveLogScale())
      {
         const double l0 = std::log(lo);
         const double l1 = std::log(hi);
         return std::exp(l0 + c * (l1 - l0));
      }
      return lo + c * (hi - lo);
   }

   bool MetricTarget::HasAny() const
   {
      return std::isfinite(integratedLufs) ||
             std::isfinite(spectralCentroidHz) ||
             std::isfinite(spectralTiltDbPerOct) ||
             std::isfinite(spectralFlatness) ||
             std::isfinite(crestFactorDb) ||
             std::isfinite(stereoCorrelation) ||
             std::isfinite(lowEndCorrelation) ||
             std::isfinite(subDb) ||
             std::isfinite(lowDb) ||
             std::isfinite(lowMidDb) ||
             std::isfinite(midDb) ||
             std::isfinite(highMidDb) ||
             std::isfinite(airDb);
   }

   double MrStftLoss(const float* candL, const float* candR, int candFrames,
                     const float* tgtL, const float* tgtR, int tgtFrames,
                     double sampleRate)
   {
      if (!candL || !tgtL || candFrames <= 0 || tgtFrames <= 0)
         return kInvalidPenalty;
      if (sampleRate <= 0.0)
         sampleRate = 48000.0;

      const float* cR = candR ? candR : candL;
      const float* tR = tgtR ? tgtR : tgtL;
      const int n = std::min(candFrames, tgtFrames);

      long long nonFinite = 0;
      std::vector<float> cMid((size_t)n), tMid((size_t)n);
      std::vector<float> cSide((size_t)n), tSide((size_t)n);
      double sideEnergy = 0.0;

      for (int i = 0; i < n; i++)
      {
         if (!std::isfinite(candL[i]) || !std::isfinite(cR[i]))
            nonFinite++;
         const double cl = SafeSample(candL[i]);
         const double cr = SafeSample(cR[i]);
         const double tl = SafeSample(tgtL[i]);
         const double tr = SafeSample(tR[i]);
         cMid[(size_t)i] = (float)(0.5 * (cl + cr));
         tMid[(size_t)i] = (float)(0.5 * (tl + tr));
         const double cs = 0.5 * (cl - cr);
         const double ts = 0.5 * (tl - tr);
         cSide[(size_t)i] = (float)cs;
         tSide[(size_t)i] = (float)ts;
         sideEnergy += cs * cs + ts * ts;
      }

      PortableFft::RealFft fft;
      if (!fft.Prepare(11)) // max 2048
         return kInvalidPenalty;

      double loss = SingleChannelMrStft(cMid, tMid, fft);
      loss += 0.35 * EnvelopeLoss(cMid, tMid, sampleRate);

      const double sideRms = std::sqrt(sideEnergy / (double)(2 * n));
      if (sideRms > 1e-4)
         loss += 0.25 * SingleChannelMrStft(cSide, tSide, fft);

      if (nonFinite > 0)
         loss += kInvalidPenalty + (double)nonFinite;

      return std::isfinite(loss) ? std::max(0.0, loss) : kInvalidPenalty;
   }

   double MetricTargetLoss(const AudioSummary::Result& res, const MetricTarget& target)
   {
      double loss = 0.0;
      int terms = 0;

      auto addLinear = [&](double actual, double want, double scale) {
         if (!std::isfinite(want))
            return;
         terms++;
         if (!std::isfinite(actual))
         {
            loss += 25.0;
            return;
         }
         const double e = (actual - want) / scale;
         loss += e * e;
      };

      auto addLog2 = [&](double actual, double want, double octScale) {
         if (!std::isfinite(want) || want <= 0.0)
            return;
         terms++;
         if (!std::isfinite(actual) || actual <= 0.0)
         {
            loss += 25.0;
            return;
         }
         const double e = (std::log2(actual) - std::log2(want)) / octScale;
         loss += e * e;
      };

      addLinear(res.integratedLufs, target.integratedLufs, 6.0);
      addLog2(res.spectralCentroidHz, target.spectralCentroidHz, 1.0);
      addLinear(res.spectralTiltDbPerOct, target.spectralTiltDbPerOct, 3.0);
      addLinear(res.spectralFlatness, target.spectralFlatness, 0.2);
      addLinear(res.crestFactorDb, target.crestFactorDb, 3.0);
      addLinear(res.correlation, target.stereoCorrelation, 0.5);
      addLinear(res.lowEndCorrelation, target.lowEndCorrelation, 0.5);
      addLinear(res.mixBands.sub, target.subDb, 6.0);
      addLinear(res.mixBands.low, target.lowDb, 6.0);
      addLinear(res.mixBands.lowMid, target.lowMidDb, 6.0);
      addLinear(res.mixBands.mid, target.midDb, 6.0);
      addLinear(res.mixBands.highMid, target.highMidDb, 6.0);
      addLinear(res.mixBands.air, target.airDb, 6.0);

      if (terms > 0)
         loss /= (double)terms;

      // Hard perceptual safety penalties
      if (res.nonFiniteFrames > 0)
         loss += kInvalidPenalty;
      if (res.clippedPercent > 0.1)
         loss += 10.0 * res.clippedPercent;
      if (res.silenceRatio < 0.99 && std::isfinite(res.lowEndCorrelation) && res.lowEndCorrelation < 0.0)
         loss += 5.0 * (-res.lowEndCorrelation);
      if (res.silenceRatio > 0.99 && terms > 0)
         loss += 50.0;

      return std::isfinite(loss) ? std::max(0.0, loss) : kInvalidPenalty;
   }

   OptimizeResult OptimizeBlackBox(const std::vector<KnobSpec>& knobs,
                                   int maxEvaluations,
                                   const std::function<double(const std::vector<double>&)>& evalFn)
   {
      OptimizeResult out;
      const int D = (int)knobs.size();
      if (D == 0 || !evalFn)
         return out;

      maxEvaluations = std::clamp(maxEvaluations, 1, 200);

      auto clampVec = [&](std::vector<double> u) {
         for (int j = 0; j < D; j++)
            u[(size_t)j] = std::clamp(u[(size_t)j], 0.0, 1.0);
         return u;
      };

      auto decode = [&](const std::vector<double>& u) {
         std::vector<double> vals((size_t)D);
         for (int j = 0; j < D; j++)
            vals[(size_t)j] = knobs[(size_t)j].FromNormalized(u[(size_t)j]);
         return vals;
      };

      int evals = 0;
      double bestLoss = std::numeric_limits<double>::infinity();
      std::vector<double> bestU((size_t)D, 0.5);

      auto eval = [&](const std::vector<double>& rawU) -> double {
         const std::vector<double> u = clampVec(rawU);
         const double f = evalFn(decode(u));
         const double safeF = std::isfinite(f) ? f : kInvalidPenalty;
         evals++;
         if (safeF < bestLoss)
         {
            bestLoss = safeF;
            bestU = u;
         }
         return safeF;
      };

      std::vector<double> u0((size_t)D, 0.5);
      for (int j = 0; j < D; j++)
      {
         if (std::isfinite(knobs[(size_t)j].init))
            u0[(size_t)j] = knobs[(size_t)j].ToNormalized(knobs[(size_t)j].init);
      }

      const double initialLoss = eval(u0);
      out.initialLoss = initialLoss;

      // Special case: 1D golden-like bounded probing / Nelder-Mead works uniformly for D >= 1.
      if (evals < maxEvaluations)
      {
         const int S = D + 1;
         std::vector<std::vector<double>> simplex((size_t)S, u0);
         std::vector<double> fvals((size_t)S, initialLoss);

         const double initStep = 0.35;
         for (int j = 0; j < D && evals < maxEvaluations; j++)
         {
            // Step toward the side with more room inside [0, 1] so simplex never collapses at boundary.
            const double dir = (u0[(size_t)j] <= 0.5) ? 1.0 : -1.0;
            double v = u0[(size_t)j] + dir * initStep;
            if (v < 0.0 || v > 1.0)
               v = u0[(size_t)j] - dir * initStep;
            simplex[(size_t)(j + 1)][(size_t)j] = std::clamp(v, 0.0, 1.0);
            fvals[(size_t)(j + 1)] = eval(simplex[(size_t)(j + 1)]);
         }

         std::vector<int> order((size_t)S);
         std::iota(order.begin(), order.end(), 0);
         std::vector<double> centroid((size_t)D), xr((size_t)D), xe((size_t)D), xc((size_t)D);

         constexpr double kAlpha = 1.0;
         constexpr double kGamma = 2.0;
         constexpr double kRho = 0.5;
         constexpr double kSigma = 0.5;

         while (evals < maxEvaluations)
         {
            std::sort(order.begin(), order.end(), [&](int a, int b) {
               return fvals[(size_t)a] < fvals[(size_t)b];
            });

            const int iBest = order[0];
            const int iWorst = order[(size_t)(S - 1)];
            const int iSecondWorst = order[(size_t)(std::max(0, S - 2))];

            // Check simplex diameter; if collapsed with budget left, probe along axes around best.
            double maxSpan = 0.0;
            for (int j = 0; j < D; j++)
            {
               double mn = 1.0, mx = 0.0;
               for (int k = 0; k < S; k++)
               {
                  mn = std::min(mn, simplex[(size_t)k][(size_t)j]);
                  mx = std::max(mx, simplex[(size_t)k][(size_t)j]);
               }
               maxSpan = std::max(maxSpan, mx - mn);
            }
            if (maxSpan < 1e-3)
               break;

            // Centroid of all vertices except worst
            std::fill(centroid.begin(), centroid.end(), 0.0);
            for (int k = 0; k < S - 1; k++)
            {
               const auto& v = simplex[(size_t)order[(size_t)k]];
               for (int j = 0; j < D; j++)
                  centroid[(size_t)j] += v[(size_t)j];
            }
            const double invN = 1.0 / (double)(S - 1);
            for (int j = 0; j < D; j++)
               centroid[(size_t)j] *= invN;

            // Reflection
            for (int j = 0; j < D; j++)
               xr[(size_t)j] = centroid[(size_t)j] + kAlpha * (centroid[(size_t)j] - simplex[(size_t)iWorst][(size_t)j]);
            xr = clampVec(xr);
            const double fr = eval(xr);

            if (fr >= fvals[(size_t)iBest] && fr < fvals[(size_t)iSecondWorst])
            {
               simplex[(size_t)iWorst] = xr;
               fvals[(size_t)iWorst] = fr;
               continue;
            }

            if (fr < fvals[(size_t)iBest] && evals < maxEvaluations)
            {
               // Expansion
               for (int j = 0; j < D; j++)
                  xe[(size_t)j] = centroid[(size_t)j] + kGamma * (xr[(size_t)j] - centroid[(size_t)j]);
               xe = clampVec(xe);
               const double fe = eval(xe);
               if (fe < fr)
               {
                  simplex[(size_t)iWorst] = xe;
                  fvals[(size_t)iWorst] = fe;
               }
               else
               {
                  simplex[(size_t)iWorst] = xr;
                  fvals[(size_t)iWorst] = fr;
               }
               continue;
            }

            if (evals >= maxEvaluations)
               break;

            // Contraction (outside if fr < f_worst, else inside)
            if (fr < fvals[(size_t)iWorst])
            {
               for (int j = 0; j < D; j++)
                  xc[(size_t)j] = centroid[(size_t)j] + kRho * (xr[(size_t)j] - centroid[(size_t)j]);
               xc = clampVec(xc);
               const double fc = eval(xc);
               if (fc <= fr)
               {
                  simplex[(size_t)iWorst] = xc;
                  fvals[(size_t)iWorst] = fc;
                  continue;
               }
            }
            else
            {
               for (int j = 0; j < D; j++)
                  xc[(size_t)j] = centroid[(size_t)j] - kRho * (centroid[(size_t)j] - simplex[(size_t)iWorst][(size_t)j]);
               xc = clampVec(xc);
               const double fc = eval(xc);
               if (fc < fvals[(size_t)iWorst])
               {
                  simplex[(size_t)iWorst] = xc;
                  fvals[(size_t)iWorst] = fc;
                  continue;
               }
            }

            // Shrink toward best
            for (int k = 1; k < S && evals < maxEvaluations; k++)
            {
               const int idx = order[(size_t)k];
               for (int j = 0; j < D; j++)
                  simplex[(size_t)idx][(size_t)j] = std::clamp(
                     simplex[(size_t)iBest][(size_t)j] +
                        kSigma * (simplex[(size_t)idx][(size_t)j] - simplex[(size_t)iBest][(size_t)j]),
                     0.0, 1.0);
               fvals[(size_t)idx] = eval(simplex[(size_t)idx]);
            }
         }
      }

      // Deterministic coordinate pattern-search polish if budget remains.
      double step = 0.08;
      while (evals < maxEvaluations && step >= 0.005)
      {
         bool improved = false;
         for (int j = 0; j < D && evals < maxEvaluations; j++)
         {
            for (double sgn : { 1.0, -1.0 })
            {
               if (evals >= maxEvaluations)
                  break;
               std::vector<double> trial = bestU;
               const double nextV = std::clamp(trial[(size_t)j] + sgn * step, 0.0, 1.0);
               if (std::fabs(nextV - trial[(size_t)j]) < 1e-6)
                  continue;
               trial[(size_t)j] = nextV;
               const double prevBest = bestLoss;
               eval(trial);
               if (bestLoss < prevBest)
               {
                  improved = true;
                  break;
               }
            }
         }
         if (!improved)
            step *= 0.5;
      }

      out.bestLoss = bestLoss;
      out.bestValues = decode(bestU);
      out.evaluations = evals;
      out.improvementRatio = (initialLoss > 1e-12) ? (bestLoss / initialLoss) : (bestLoss <= 1e-12 ? 0.0 : 1.0);
      return out;
   }

   bool LoadTargetWav(const std::string& path, double targetSampleRate,
                      std::vector<float>& outL, std::vector<float>& outR,
                      std::string& outError)
   {
      outL.clear();
      outR.clear();
      Platform::SampleBuffer sb;
      if (!Platform::DecodeAudioFileToBuffer(path, sb, outError))
         return false;
      if (sb.numFrames <= 0 || sb.channels <= 0)
      {
         outError = "decoded audio file is empty: " + path;
         return false;
      }
      const float* srcL = sb.channelData.data();
      const float* srcR = sb.channels >= 2 ? (sb.channelData.data() + sb.numFrames) : srcL;

      if (targetSampleRate <= 0.0 || sb.sampleRate <= 0.0 ||
          std::fabs(sb.sampleRate - targetSampleRate) < 1.0)
      {
         outL.assign(srcL, srcL + sb.numFrames);
         outR.assign(srcR, srcR + sb.numFrames);
         return true;
      }

      const double ratio = sb.sampleRate / targetSampleRate;
      const int outFrames = std::max(1, (int)std::llround((double)sb.numFrames / ratio));
      outL.resize((size_t)outFrames);
      outR.resize((size_t)outFrames);
      for (int i = 0; i < outFrames; i++)
      {
         const double pos = (double)i * ratio;
         const int i0 = std::clamp((int)pos, 0, sb.numFrames - 1);
         const int i1 = std::min(i0 + 1, sb.numFrames - 1);
         const float frac = (float)(pos - (double)i0);
         outL[(size_t)i] = srcL[i0] + (srcL[i1] - srcL[i0]) * frac;
         outR[(size_t)i] = srcR[i0] + (srcR[i1] - srcR[i0]) * frac;
      }
      return true;
   }
}
