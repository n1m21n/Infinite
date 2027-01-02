#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>

#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#define METALLIC_SIMD_NEON 1
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define METALLIC_SIMD_SSE2 1
#endif

#include "audio/DspMath.h"
#include "audio/SynthModes.h"

// Physical Modelling Metallic Synthesizer DSP Kernel.
// Combines:
//  1. Mallet Strike Exciter with transient pulse shaping and noise burst
//  2. Bank of 12 Inharmonic Second-Order Modal Resonators per voice
//  3. Dispersive Delay-Line Waveguide (Extended Karplus-Strong with Allpass Dispersion)
//  4. Material Physics profiles (Steel, Bell, Gong, Iron, Titanium, Glass, Ceramic, Vibraphone)
//  5. Master SVF Filter (LP/HP/BP) + Soft Drive + Stereo Modal Spatialization
namespace MetallicDsp
{
   enum MaterialPreset
   {
      kSteel = 0,
      kBell,
      kGong,
      kIron,
      kTitanium,
      kGlass,
      kCeramic,
      kVibraphone,
      kMarimba,
      kCrystalBowl,
      kClayUdu,
      kNumMaterials
   };

   inline const char* const* MaterialNames()
   {
      static const char* const kNames[kNumMaterials] = {
         "Steel",
         "Bell Bronze",
         "Gong / Plate",
         "Cast Iron",
         "Titanium",
         "Glass / Crystal",
         "Ceramic",
         "Vibraphone Bar",
         "Rosewood Marimba",
         "Crystal Singing Bowl",
         "Clay Udu / Ghatam"
      };
      return kNames;
   }

   inline const char* MaterialName(int mat)
   {
      return (mat >= 0 && mat < kNumMaterials) ? MaterialNames()[mat] : MaterialNames()[kSteel];
   }

   inline const std::vector<std::string>& MaterialList()
   {
      static std::vector<std::string> list;
      if (list.empty())
      {
         for (int i = 0; i < kNumMaterials; i++)
            list.push_back(MaterialNames()[i]);
      }
      return list;
   }

   // The first five values (LP12, LP24, HP12, BP, Off) are what filterType
   // has always been serialized as (see MetallicNode.h::filterType) and
   // can't be reordered or reused without silently rewriting every saved
   // patch's filter mode. The other synths' filter menus (Wavetable,
   // Oscillator, EquationNode, ImageSpectralSynthNode, WaveTerrainNode) all
   // expose the full LP/HP-12/24/36, BP12/24, notch12/24 set from
   // SynthModes; Metallic only had 4 of those 10 shapes plus off. The
   // remaining six are appended after kFilterOff instead of interleaved, so
   // every existing saved int keeps its old meaning and only brand-new
   // selections can produce the new values.
   enum FilterMode
   {
      kFilterLP12 = 0,
      kFilterLP24,
      kFilterHP12,
      kFilterBP,
      kFilterOff,
      kFilterLP36,
      kFilterHP24,
      kFilterHP36,
      kFilterBP24,
      kFilterNotch12,
      kFilterNotch24,
      kFilterCombPos,
      kFilterCombNeg,
      kNumFilterModes
   };

   // FilterModeDisplayList() is the canonical off-first order and canonical
   // spelling shared with every other synth's filter dropdown
   // (SynthModes::FilterTypeList()); the two Translate functions below
   // convert to and from the untouched, historically-ordered storage enum
   // above so the UI can read the canonical order without migrating
   // anything on disk.
   inline const std::vector<std::string>& FilterModeDisplayList()
   {
      return SynthModes::FilterTypeList();
   }

   inline int FilterModeToDisplayIndex(int stored)
   {
      switch (stored)
      {
      case kFilterOff:     return SynthModes::kFilterOff;
      case kFilterLP12:    return SynthModes::kFilterLP12;
      case kFilterLP24:    return SynthModes::kFilterLP24;
      case kFilterLP36:    return SynthModes::kFilterLP36;
      case kFilterHP12:    return SynthModes::kFilterHP12;
      case kFilterHP24:    return SynthModes::kFilterHP24;
      case kFilterHP36:    return SynthModes::kFilterHP36;
      case kFilterBP:      return SynthModes::kFilterBP12;
      case kFilterBP24:    return SynthModes::kFilterBP24;
      case kFilterNotch12: return SynthModes::kFilterNotch12;
      case kFilterNotch24: return SynthModes::kFilterNotch24;
      case kFilterCombPos: return SynthModes::kFilterCombPos;
      case kFilterCombNeg: return SynthModes::kFilterCombNeg;
      default:             return SynthModes::kFilterOff;
      }
   }

   inline int DisplayIndexToFilterMode(int display)
   {
      switch (display)
      {
      case SynthModes::kFilterLP12:    return kFilterLP12;
      case SynthModes::kFilterLP24:    return kFilterLP24;
      case SynthModes::kFilterLP36:    return kFilterLP36;
      case SynthModes::kFilterHP12:    return kFilterHP12;
      case SynthModes::kFilterHP24:    return kFilterHP24;
      case SynthModes::kFilterHP36:    return kFilterHP36;
      case SynthModes::kFilterBP12:    return kFilterBP;
      case SynthModes::kFilterBP24:    return kFilterBP24;
      case SynthModes::kFilterNotch12: return kFilterNotch12;
      case SynthModes::kFilterNotch24: return kFilterNotch24;
      case SynthModes::kFilterCombPos: return kFilterCombPos;
      case SynthModes::kFilterCombNeg: return kFilterCombNeg;
      default:                         return kFilterOff;
      }
   }

   // Storage enum -> canonical SynthModes::FilterType, for DSP code that
   // wants to drive the shared FilterStages()/FilterShapeOf() cascade logic
   // instead of hand-rolling its own per-mode switch (see
   // AudioMetallicNode::ProcessBlock in MetallicNode.cpp).
   inline int FilterModeToSynthType(int stored) { return FilterModeToDisplayIndex(stored); }

   constexpr int kNumModes = 12;
   constexpr int kMaxDelaySamples = 4096;

   // Physical properties for each material preset
   struct MaterialProfile
   {
      float defaultStiffness;       // 0..1 inharmonicity base
      float defaultDecay;           // seconds
      float highFreqLoss;           // damping rate of high partials (0.1 = singing, 1.5 = dry)
      float dispersionCoeff;        // allpass dispersion strength
      float modeRatios[kNumModes];  // inharmonic mode frequency ratios
      float modeAmplitudes[kNumModes]; // mode excitation gains
      float strikeHardness;         // transient brightness multiplier
      float nonLinearBeating;       // frequency detune between mode pairs
      float waveguideMix;           // harmonic string-waveguide blend (0 for pure modal idiophones/vessels)
   };

   inline MaterialProfile GetMaterialProfile(int mat)
   {
      MaterialProfile p = {};
      switch (mat)
      {
      case kSteel:
         p.defaultStiffness = 0.25f;
         p.defaultDecay = 2.2f;
         p.highFreqLoss = 0.35f;
         p.dispersionCoeff = 0.30f;
         p.strikeHardness = 1.2f;
         p.nonLinearBeating = 0.002f;
         p.waveguideMix = 0.40f;
         p.modeRatios[0] = 1.000f; p.modeAmplitudes[0] = 1.00f;
         p.modeRatios[1] = 2.756f; p.modeAmplitudes[1] = 0.75f;
         p.modeRatios[2] = 5.404f; p.modeAmplitudes[2] = 0.55f;
         p.modeRatios[3] = 8.933f; p.modeAmplitudes[3] = 0.40f;
         p.modeRatios[4] = 13.344f; p.modeAmplitudes[4] = 0.28f;
         p.modeRatios[5] = 18.640f; p.modeAmplitudes[5] = 0.20f;
         p.modeRatios[6] = 24.815f; p.modeAmplitudes[6] = 0.14f;
         p.modeRatios[7] = 31.870f; p.modeAmplitudes[7] = 0.10f;
         p.modeRatios[8] = 39.800f; p.modeAmplitudes[8] = 0.07f;
         p.modeRatios[9] = 48.600f; p.modeAmplitudes[9] = 0.05f;
         p.modeRatios[10] = 58.200f; p.modeAmplitudes[10] = 0.03f;
         p.modeRatios[11] = 68.700f; p.modeAmplitudes[11] = 0.02f;
         break;

      case kBell:
         p.defaultStiffness = 0.75f;
         p.defaultDecay = 3.5f;
         p.highFreqLoss = 0.20f;
         p.dispersionCoeff = 0.55f;
         p.strikeHardness = 1.4f;
         p.nonLinearBeating = 0.005f;
         p.waveguideMix = 0.06f;
         p.modeRatios[0] = 0.500f; p.modeAmplitudes[0] = 0.65f;
         p.modeRatios[1] = 1.000f; p.modeAmplitudes[1] = 1.00f;
         p.modeRatios[2] = 1.189f; p.modeAmplitudes[2] = 0.85f;
         p.modeRatios[3] = 1.500f; p.modeAmplitudes[3] = 0.70f;
         p.modeRatios[4] = 2.000f; p.modeAmplitudes[4] = 0.60f;
         p.modeRatios[5] = 2.742f; p.modeAmplitudes[5] = 0.45f;
         p.modeRatios[6] = 3.820f; p.modeAmplitudes[6] = 0.35f;
         p.modeRatios[7] = 5.120f; p.modeAmplitudes[7] = 0.25f;
         p.modeRatios[8] = 6.700f; p.modeAmplitudes[8] = 0.18f;
         p.modeRatios[9] = 8.520f; p.modeAmplitudes[9] = 0.12f;
         p.modeRatios[10] = 10.60f; p.modeAmplitudes[10] = 0.08f;
         p.modeRatios[11] = 13.00f; p.modeAmplitudes[11] = 0.05f;
         break;

      case kGong:
         p.defaultStiffness = 0.90f;
         p.defaultDecay = 4.0f;
         p.highFreqLoss = 0.28f;
         p.dispersionCoeff = 0.70f;
         p.strikeHardness = 0.9f;
         p.nonLinearBeating = 0.012f;
         p.waveguideMix = 0.08f;
         p.modeRatios[0] = 1.000f; p.modeAmplitudes[0] = 0.90f;
         p.modeRatios[1] = 1.482f; p.modeAmplitudes[1] = 0.85f;
         p.modeRatios[2] = 2.045f; p.modeAmplitudes[2] = 0.75f;
         p.modeRatios[3] = 2.684f; p.modeAmplitudes[3] = 0.65f;
         p.modeRatios[4] = 3.420f; p.modeAmplitudes[4] = 0.55f;
         p.modeRatios[5] = 4.250f; p.modeAmplitudes[5] = 0.45f;
         p.modeRatios[6] = 5.180f; p.modeAmplitudes[6] = 0.38f;
         p.modeRatios[7] = 6.300f; p.modeAmplitudes[7] = 0.30f;
         p.modeRatios[8] = 7.820f; p.modeAmplitudes[8] = 0.22f;
         p.modeRatios[9] = 9.450f; p.modeAmplitudes[9] = 0.16f;
         p.modeRatios[10] = 11.20f; p.modeAmplitudes[10] = 0.10f;
         p.modeRatios[11] = 13.50f; p.modeAmplitudes[11] = 0.06f;
         break;

      case kIron:
         p.defaultStiffness = 0.40f;
         p.defaultDecay = 1.2f;
         p.highFreqLoss = 0.85f;
         p.dispersionCoeff = 0.45f;
         p.strikeHardness = 1.3f;
         p.nonLinearBeating = 0.003f;
         p.waveguideMix = 0.30f;
         p.modeRatios[0] = 1.000f; p.modeAmplitudes[0] = 1.00f;
         p.modeRatios[1] = 2.210f; p.modeAmplitudes[1] = 0.70f;
         p.modeRatios[2] = 3.840f; p.modeAmplitudes[2] = 0.45f;
         p.modeRatios[3] = 5.720f; p.modeAmplitudes[3] = 0.30f;
         p.modeRatios[4] = 8.100f; p.modeAmplitudes[4] = 0.18f;
         p.modeRatios[5] = 11.200f; p.modeAmplitudes[5] = 0.10f;
         p.modeRatios[6] = 14.800f; p.modeAmplitudes[6] = 0.06f;
         p.modeRatios[7] = 19.100f; p.modeAmplitudes[7] = 0.03f;
         p.modeRatios[8] = 24.200f; p.modeAmplitudes[8] = 0.02f;
         p.modeRatios[9] = 30.100f; p.modeAmplitudes[9] = 0.01f;
         p.modeRatios[10] = 36.800f; p.modeAmplitudes[10] = 0.005f;
         p.modeRatios[11] = 44.500f; p.modeAmplitudes[11] = 0.002f;
         break;

      case kTitanium:
         p.defaultStiffness = 0.60f;
         p.defaultDecay = 2.8f;
         p.highFreqLoss = 0.18f;
         p.dispersionCoeff = 0.65f;
         p.strikeHardness = 1.6f;
         p.nonLinearBeating = 0.004f;
         p.waveguideMix = 0.35f;
         p.modeRatios[0] = 1.000f; p.modeAmplitudes[0] = 0.95f;
         p.modeRatios[1] = 2.820f; p.modeAmplitudes[1] = 0.80f;
         p.modeRatios[2] = 5.560f; p.modeAmplitudes[2] = 0.65f;
         p.modeRatios[3] = 9.180f; p.modeAmplitudes[3] = 0.50f;
         p.modeRatios[4] = 13.700f; p.modeAmplitudes[4] = 0.38f;
         p.modeRatios[5] = 19.200f; p.modeAmplitudes[5] = 0.28f;
         p.modeRatios[6] = 25.600f; p.modeAmplitudes[6] = 0.20f;
         p.modeRatios[7] = 33.000f; p.modeAmplitudes[7] = 0.14f;
         p.modeRatios[8] = 41.500f; p.modeAmplitudes[8] = 0.09f;
         p.modeRatios[9] = 51.200f; p.modeAmplitudes[9] = 0.06f;
         p.modeRatios[10] = 62.000f; p.modeAmplitudes[10] = 0.04f;
         p.modeRatios[11] = 74.000f; p.modeAmplitudes[11] = 0.02f;
         break;

      case kGlass:
         p.defaultStiffness = 0.20f;
         p.defaultDecay = 3.2f;
         p.highFreqLoss = 0.12f;
         p.dispersionCoeff = 0.25f;
         p.strikeHardness = 1.8f;
         p.nonLinearBeating = 0.001f;
         p.waveguideMix = 0.0f;
         p.modeRatios[0] = 1.000f; p.modeAmplitudes[0] = 1.00f;
         p.modeRatios[1] = 2.320f; p.modeAmplitudes[1] = 0.85f;
         p.modeRatios[2] = 4.150f; p.modeAmplitudes[2] = 0.70f;
         p.modeRatios[3] = 6.450f; p.modeAmplitudes[3] = 0.55f;
         p.modeRatios[4] = 9.220f; p.modeAmplitudes[4] = 0.40f;
         p.modeRatios[5] = 12.400f; p.modeAmplitudes[5] = 0.28f;
         p.modeRatios[6] = 16.100f; p.modeAmplitudes[6] = 0.18f;
         p.modeRatios[7] = 20.200f; p.modeAmplitudes[7] = 0.10f;
         p.modeRatios[8] = 24.800f; p.modeAmplitudes[8] = 0.06f;
         p.modeRatios[9] = 30.000f; p.modeAmplitudes[9] = 0.03f;
         p.modeRatios[10] = 35.800f; p.modeAmplitudes[10] = 0.015f;
         p.modeRatios[11] = 42.200f; p.modeAmplitudes[11] = 0.008f;
         break;

      case kCeramic:
         p.defaultStiffness = 0.80f;
         p.defaultDecay = 0.6f;
         p.highFreqLoss = 1.20f;
         p.dispersionCoeff = 0.50f;
         p.strikeHardness = 1.5f;
         p.nonLinearBeating = 0.008f;
         p.waveguideMix = 0.0f;
         p.modeRatios[0] = 1.000f; p.modeAmplitudes[0] = 1.00f;
         p.modeRatios[1] = 1.850f; p.modeAmplitudes[1] = 0.60f;
         p.modeRatios[2] = 3.120f; p.modeAmplitudes[2] = 0.35f;
         p.modeRatios[3] = 4.750f; p.modeAmplitudes[3] = 0.20f;
         p.modeRatios[4] = 6.800f; p.modeAmplitudes[4] = 0.10f;
         p.modeRatios[5] = 9.300f; p.modeAmplitudes[5] = 0.05f;
         p.modeRatios[6] = 12.200f; p.modeAmplitudes[6] = 0.02f;
         p.modeRatios[7] = 15.600f; p.modeAmplitudes[7] = 0.01f;
         p.modeRatios[8] = 19.500f; p.modeAmplitudes[8] = 0.005f;
         p.modeRatios[9] = 24.000f; p.modeAmplitudes[9] = 0.002f;
         p.modeRatios[10] = 29.200f; p.modeAmplitudes[10] = 0.001f;
         p.modeRatios[11] = 35.000f; p.modeAmplitudes[11] = 0.0005f;
         break;

      case kMarimba:
         // Arch-cut rosewood marimba bar tuned near 1 : 4 : 10 (Rossing 1976; Beaton 2022)
         // with steep viscoelastic wood damping and warm soft-mallet attack.
         p.defaultStiffness = 0.12f;
         p.defaultDecay = 1.1f;
         p.highFreqLoss = 1.35f;
         p.dispersionCoeff = 0.0f;
         p.strikeHardness = 0.45f;
         p.nonLinearBeating = 0.0008f;
         p.waveguideMix = 0.0f;
         p.modeRatios[0] = 1.000f; p.modeAmplitudes[0] = 1.00f;
         p.modeRatios[1] = 3.990f; p.modeAmplitudes[1] = 0.50f;
         p.modeRatios[2] = 9.950f; p.modeAmplitudes[2] = 0.22f;
         p.modeRatios[3] = 17.60f; p.modeAmplitudes[3] = 0.08f;
         p.modeRatios[4] = 27.00f; p.modeAmplitudes[4] = 0.03f;
         p.modeRatios[5] = 38.20f; p.modeAmplitudes[5] = 0.012f;
         p.modeRatios[6] = 51.00f; p.modeAmplitudes[6] = 0.005f;
         p.modeRatios[7] = 65.50f; p.modeAmplitudes[7] = 0.002f;
         p.modeRatios[8] = 81.50f; p.modeAmplitudes[8] = 0.001f;
         p.modeRatios[9] = 99.00f; p.modeAmplitudes[9] = 0.0005f;
         p.modeRatios[10] = 118.0f; p.modeAmplitudes[10] = 0.0002f;
         p.modeRatios[11] = 138.0f; p.modeAmplitudes[11] = 0.0001f;
         break;

      case kCrystalBowl:
         // Rayleigh thin-shell circumferential modes m(m^2-1)/sqrt(m^2+1) normalized to m=2
         // (Terwagne & Bush 2011): ultra-low internal loss, singing quartz crystal shimmer.
         p.defaultStiffness = 0.30f;
         p.defaultDecay = 6.0f;
         p.highFreqLoss = 0.14f;
         p.dispersionCoeff = 0.0f;
         p.strikeHardness = 0.65f;
         p.nonLinearBeating = 0.0015f;
         p.waveguideMix = 0.0f;
         p.modeRatios[0] = 1.000f; p.modeAmplitudes[0] = 1.00f;
         p.modeRatios[1] = 2.828f; p.modeAmplitudes[1] = 0.58f;
         p.modeRatios[2] = 5.423f; p.modeAmplitudes[2] = 0.34f;
         p.modeRatios[3] = 8.771f; p.modeAmplitudes[3] = 0.20f;
         p.modeRatios[4] = 12.866f; p.modeAmplitudes[4] = 0.12f;
         p.modeRatios[5] = 17.709f; p.modeAmplitudes[5] = 0.07f;
         p.modeRatios[6] = 23.297f; p.modeAmplitudes[6] = 0.04f;
         p.modeRatios[7] = 29.632f; p.modeAmplitudes[7] = 0.02f;
         p.modeRatios[8] = 36.712f; p.modeAmplitudes[8] = 0.01f;
         p.modeRatios[9] = 44.538f; p.modeAmplitudes[9] = 0.005f;
         p.modeRatios[10] = 53.109f; p.modeAmplitudes[10] = 0.002f;
         p.modeRatios[11] = 62.425f; p.modeAmplitudes[11] = 0.001f;
         break;

      case kClayUdu:
         // Clay pot / udu / ghatam: coupled Helmholtz air-cavity fundamental plus
         // damped ceramic shell flexural modes (arXiv:2204.11610).
         p.defaultStiffness = 0.50f;
         p.defaultDecay = 0.55f;
         p.highFreqLoss = 1.50f;
         p.dispersionCoeff = 0.0f;
         p.strikeHardness = 0.55f;
         p.nonLinearBeating = 0.003f;
         p.waveguideMix = 0.0f;
         p.modeRatios[0] = 1.000f; p.modeAmplitudes[0] = 1.00f;
         p.modeRatios[1] = 2.180f; p.modeAmplitudes[1] = 0.48f;
         p.modeRatios[2] = 3.350f; p.modeAmplitudes[2] = 0.28f;
         p.modeRatios[3] = 4.780f; p.modeAmplitudes[3] = 0.16f;
         p.modeRatios[4] = 6.450f; p.modeAmplitudes[4] = 0.09f;
         p.modeRatios[5] = 8.320f; p.modeAmplitudes[5] = 0.05f;
         p.modeRatios[6] = 10.60f; p.modeAmplitudes[6] = 0.025f;
         p.modeRatios[7] = 13.20f; p.modeAmplitudes[7] = 0.012f;
         p.modeRatios[8] = 16.20f; p.modeAmplitudes[8] = 0.006f;
         p.modeRatios[9] = 19.60f; p.modeAmplitudes[9] = 0.003f;
         p.modeRatios[10] = 23.40f; p.modeAmplitudes[10] = 0.001f;
         p.modeRatios[11] = 27.60f; p.modeAmplitudes[11] = 0.0005f;
         break;

      case kVibraphone:
      default:
         p.defaultStiffness = 0.10f;
         p.defaultDecay = 3.0f;
         p.highFreqLoss = 0.25f;
         p.dispersionCoeff = 0.15f;
         p.strikeHardness = 1.0f;
         p.nonLinearBeating = 0.0015f;
         p.waveguideMix = 0.0f;
         p.modeRatios[0] = 1.000f; p.modeAmplitudes[0] = 1.00f;
         p.modeRatios[1] = 3.980f; p.modeAmplitudes[1] = 0.55f;
         p.modeRatios[2] = 9.850f; p.modeAmplitudes[2] = 0.30f;
         p.modeRatios[3] = 17.500f; p.modeAmplitudes[3] = 0.18f;
         p.modeRatios[4] = 27.200f; p.modeAmplitudes[4] = 0.10f;
         p.modeRatios[5] = 38.800f; p.modeAmplitudes[5] = 0.05f;
         p.modeRatios[6] = 52.400f; p.modeAmplitudes[6] = 0.025f;
         p.modeRatios[7] = 68.000f; p.modeAmplitudes[7] = 0.012f;
         p.modeRatios[8] = 85.500f; p.modeAmplitudes[8] = 0.006f;
         p.modeRatios[9] = 105.00f; p.modeAmplitudes[9] = 0.003f;
         p.modeRatios[10] = 126.50f; p.modeAmplitudes[10] = 0.001f;
         p.modeRatios[11] = 150.00f; p.modeAmplitudes[11] = 0.0005f;
         break;
      }
      return p;
   }

   // -------------------------------------------------------------------
   // 2nd-Order Resonant Bandpass Mode (Direct Form II / Biquad Resonator)
   // -------------------------------------------------------------------
   struct ResonantMode
   {
      // Double: a low mode's whole pitch sits in the last digits of a1 = 2 r cos(w), and in floats E1 played
      // 14 cents flat at 192 kHz.
      double s1 = 0.0;
      double s2 = 0.0;
      double a1 = 0.0;
      double a2 = 0.0;
      float gain = 0.0f;
      float panL = 0.707f;
      float panR = 0.707f;

      // Setup() writes the *target* coefficients; Process() slews the live ones
      // toward them. A pole this close to the unit circle can't have its centre
      // frequency stepped with state preserved - the discontinuity train that
      // produces is the buzz. SnapToTargets() is for note-on, where a jump is
      // correct because the state is being cleared anyway.
      double targetA1 = 0.0;
      double targetA2 = 0.0;
      float targetGain = 0.0f;
      float targetPanL = 0.707f;
      float targetPanR = 0.707f;

      void Reset()
      {
         s1 = 0.0;
         s2 = 0.0;
      }

      // The mode mute line, fixed in Hz across rates (F1): at 0.45 * SR a 96 kHz
      // voice kept modes up to 43 kHz that 44.1 kHz muted, and the bank
      // normalisation counted them too, so one patch was 2.9 dB apart by rate.
      // 0.45 * 44.1 kHz is the line every supported rate can hold.
      static float ModeBandLimitHz(double sampleRate)
      {
         return std::min((float)sampleRate * 0.45f, 19845.0f);
      }

      void Setup(float freqHz, float t60Sec, float amplitude, float pan, double sampleRate)
      {
         if (sampleRate <= 0.0) return;
         // Modes above 0.45 * SR are muted rather than clamped to Nyquist. Several
         // materials put most of their 12 ratios out of band at normal fundamentals
         // (kVibraphone ratio 150, kTitanium 74); clamping stacks them all at the
         // top of the spectrum with r ~= 1, which is a shriek by construction.
         const float maxHz = ModeBandLimitHz(sampleRate);
         const bool inBand = (freqHz <= maxHz);
         const float f = std::clamp(freqHz, 10.0f, maxHz);
         const float dt = 1.0f / (float)sampleRate;

         // The pole radius ceiling used to be a fixed 0.99995, which is a T60
         // cap that scales inversely with sample rate (~3.1s at 44.1kHz,
         // ~1.4s at 96kHz) - the mode bank physically could not ring past
         // that no matter what the decay knob asked for. Derive the ceiling
         // from a fixed max T60 instead so it holds across sample rates, with
         // a hard sub-1.0 guard so the Direct Form II biquad (a2 = -r*r)
         // never sees an undamped pole.
         const float rMax = std::min(0.999999f, expf(-6.907755f * dt / 40.0f));
         const double r = std::clamp(std::exp(-6.907755 / (std::max(0.005, (double)t60Sec) * sampleRate)), 0.0, (double)rMax);
         const double w = 2.0 * M_PI * (double)f / sampleRate;

         targetA1 = 2.0 * r * std::cos(w);
         targetA2 = -r * r;
         // This is an all-pole resonator (H(z) = gain / (1 - a1 z^-1 - a2
         // z^-2), no zero) struck once by the mallet's impulse-like burst,
         // not a peak/EQ filter fed a continuous tone - so it must be
         // normalized for its *impulse-response peak*, not for unity
         // steady-state gain. The closed-form impulse response is
         // h[n] = gain * r^n * sin((n+1)w) / sin(w), which peaks near
         // gain / sin(w) whenever the ring time is long next to one cycle
         // (true here down to the shortest decay/highest mode this bank
         // reaches). `gain = (1 - r) * amplitude` was the continuous-input
         // normalization instead: it collapses toward zero as r -> 1 (long
         // decay), so every mode got quieter the longer it was told to
         // ring, and low modes - whose small `w` shrinks sin(w) - lost the
         // most. That produced both reported symptoms at once: overall
         // level well under the other synth/note nodes, and a "6 s decay"
         // that reads as silence long before 6 s because the strike never
         // had enough amplitude to stay above the noise floor for it.
         // `gain = amplitude * sin(w)` cancels the peak's own 1/sin(w) and
         // is independent of r, matching a struck material where a longer
         // natural ring isn't a quieter strike.
         targetGain = inBand ? amplitude * (float)std::sin(w) : 0.0f;

         DspMath::EqualPowerPan(pan, targetPanL, targetPanR);
      }

      void SnapToTargets()
      {
         a1 = targetA1;
         a2 = targetA2;
         gain = targetGain;
         panL = targetPanL;
         panR = targetPanR;
      }

      inline void Process(float in, float slew, float& outL, float& outR)
      {
         if (a1 != targetA1 || a2 != targetA2 || gain != targetGain || panL != targetPanL || panR != targetPanR)
         {
            a1 += (targetA1 - a1) * slew;
            a2 += (targetA2 - a2) * slew;
            gain += (targetGain - gain) * slew;
            panL += (targetPanL - panL) * slew;
            panR += (targetPanR - panR) * slew;
         }

         const double y = (double)(gain * in) + a1 * s1 + a2 * s2;
         s2 = s1;
         s1 = y;
         outL += (float)y * panL;
         outR += (float)y * panR;
      }
   };

   // -------------------------------------------------------------------
   // First-order Allpass Filter for Dispersive Waveguide Inharmonicity
   // -------------------------------------------------------------------
   struct AllpassStage
   {
      float c = 0.0f;
      float s = 0.0f;

      void Reset() { s = 0.0f; }

      inline float Process(float in)
      {
         const float y = c * in + s;
         s = in - c * y;
         return y;
      }
   };

   // -------------------------------------------------------------------
   // Mallet Strike Exciter Generator
   // -------------------------------------------------------------------
   struct MalletExciter
   {
      DspMath::WhiteNoise noise;
      DspMath::TptSvf filter;
      float env = 0.0f;
      float envDecay = 0.0f;
      float pulsePhase = 0.0f;
      float pulseInc = 0.0f;
      float hardness = 1.0f;
      float noiseMix = 0.2f;
      // The mallet noise runs on a fixed 48 kHz clock, read at the host rate
      // by linear interpolation (F1). Drawn once per host sample, each device
      // rate struck the modes with a different burst in time and at a
      // different density, which moved single modes by up to 5 dB and the
      // calibrated strike's body by 2.9 dB between 44.1 and 96 kHz.
      float noisePhase = 0.0f;
      float noiseInc = 1.0f;
      float noisePrev = 0.0f;
      float noiseCur = 0.0f;
      bool active = false;

      void Reset()
      {
         env = 0.0f;
         pulsePhase = 0.0f;
         noisePhase = 0.0f;
         noisePrev = noiseCur = 0.0f;
         active = false;
         filter.Reset();
      }

      void Trigger(float velocity, float transientHardness, float fundamentalHz, double sampleRate)
      {
         if (sampleRate <= 0.0) return;
         hardness = std::clamp(transientHardness, 0.05f, 2.0f);
         const float durationMs = (14.0f - hardness * 6.0f) * (1.05f - 0.5f * velocity);
         const float decaySamples = durationMs * 0.001f * (float)sampleRate;
         envDecay = expf(-1.0f / std::max(2.0f, decaySamples));
         env = std::clamp(velocity, 0.05f, 1.0f);

         const float pulseFreq = std::clamp(fundamentalHz * (1.5f + hardness * 3.5f), 100.0f, 12000.0f);
         pulseInc = pulseFreq / (float)sampleRate;
         pulsePhase = 0.0f;

         const float velBright = 0.45f + 0.75f * std::clamp(velocity, 0.0f, 1.0f);
         const float cutoff = std::clamp(fundamentalHz * (2.0f + hardness * 8.0f) * velBright, 200.0f, (float)sampleRate * 0.48f);
         filter.SetSampleRate(sampleRate);
         filter.SetCutoff(cutoff, 0.707f);
         noiseMix = std::clamp(0.15f + 0.35f * hardness, 0.05f, 0.8f);
         noiseInc = (float)(48000.0 / sampleRate);

         active = true;
      }

      inline float Process()
      {
         if (!active || env < 0.0001f)
         {
            active = false;
            return 0.0f;
         }

         float pulse = 0.0f;
         if (pulsePhase < 1.0f)
         {
            pulse = sinf((float)M_PI * pulsePhase);
            pulsePhase += pulseInc;
         }

         noisePhase += noiseInc;
         while (noisePhase >= 1.0f)
         {
            noisePhase -= 1.0f;
            noisePrev = noiseCur;
            noiseCur = noise.Next();
         }
         const float n = noisePrev + (noiseCur - noisePrev) * noisePhase;
         auto filtOut = filter.Process(n);
         float exciter = pulse * (1.0f - noiseMix) + filtOut.low * noiseMix;

         float out = exciter * env;
         env *= envDecay;
         return out;
      }
   };

   // -------------------------------------------------------------------
   // Single Polyphonic Metallic Voice
   // -------------------------------------------------------------------
   struct MetallicVoice
   {
      // SoA 12-mode bank for 2-wide double SIMD (6 pairs per sample, exact double
      // precision on pole recurrence s1/s2/a1/a2 for pitch stability up to 192 kHz).
      alignas(16) double modeS1[kNumModes] = {};
      alignas(16) double modeS2[kNumModes] = {};
      alignas(16) double modeA1[kNumModes] = {};
      alignas(16) double modeA2[kNumModes] = {};
      alignas(16) double modeTargetA1[kNumModes] = {};
      alignas(16) double modeTargetA2[kNumModes] = {};
      alignas(16) double modeGain[kNumModes] = {};
      alignas(16) double modeTargetGain[kNumModes] = {};
      alignas(16) double modePanL[kNumModes] = {};
      alignas(16) double modePanR[kNumModes] = {};
      alignas(16) double modeTargetPanL[kNumModes] = {};
      alignas(16) double modeTargetPanR[kNumModes] = {};
      bool modesSlewing = false;

      MalletExciter exciter;

      float delayBuffer[kMaxDelaySamples] = {};
      int writePos = 0;
      float delayLength = 100.0f;
      float loopGain = 0.98f;
      DspMath::OnePole loopFilter;
      AllpassStage dispersionChain[4];

      int midiNote = -1;
      int voiceId = 0;
      float velocity = 0.0f;
      float currentFreq = 220.0f;
      float bend = 0.0f; // semitones, from the note or a pitch bend
      uint64_t age = 0;
      bool active = false;
      float ampDecay = 0.0f;
      float voiceLevel = 0.0f;
      // Set by Release(); once true, UpdateAcoustics() stops recomputing
      // ampDecay from the decay knob so a control-rate refresh can't slow the
      // envelope back down after note-off already sped it up.
      bool released = false;
      // Consecutive samples the post-envelope output has stayed below
      // audibility. Frees the voice on real silence rather than waiting on
      // the slow safety-net envelope - see ampDecay's comment in Trigger().
      int silentSamples = 0;
      int silenceWindowSamples = 2205;

      // Per-voice portamento. Shared glide state would drag every held note
      // toward one pitch; seeding it at Trigger() means a new note starts *at*
      // pitch instead of sweeping up from 0 Hz.
      DspMath::OnePole pitchSmoother;

      // ~5 ms coefficient slew, recomputed with the sample rate.
      float coefSlew = 0.02f;

      // Gain that makes this strike's modal onset peak equal its velocity.
      // Measured once per Trigger() by CalibrateBurstGain(); UpdateAcoustics()
      // folds it into every mode amplitude. 1 until a strike has calibrated it.
      float burstGain = 1.0f;

      // Last inputs UpdateAcoustics() was called with, so a settled patch is
      // completely static instead of rewriting 12 biquads every control block.
      int cachedMaterial = -1;
      float cachedFreq = -1.0f;
      float cachedDecay = -1.0f;
      float cachedStiffness = -1.0f;
      float cachedSpread = -2.0f;

      // Cached so Process() (which takes no sampleRate) can size the
      // silence-window used to free a voice - see silentSamples above.
      double voiceSampleRate = 44100.0;
      float waveguideMix = 0.0f;
      float lastL = 0.0f, lastR = 0.0f; // the last output sample, for the steal fade

      void Reset()
      {
         std::memset(modeS1, 0, sizeof(modeS1));
         std::memset(modeS2, 0, sizeof(modeS2));
         modesSlewing = false;
         exciter.Reset();
         std::memset(delayBuffer, 0, sizeof(delayBuffer));
         writePos = 0;
         for (int i = 0; i < 4; i++)
            dispersionChain[i].Reset();
         loopFilter.SetImmediate(0.0f);
         active = false;
         midiNote = -1;
         voiceLevel = 0.0f;
         released = false;
         silentSamples = 0;
         bend = 0.0f;
         lastL = lastR = 0.0f;
         cachedMaterial = -1;
         cachedFreq = -1.0f;
         cachedDecay = -1.0f;
         cachedStiffness = -1.0f;
         cachedSpread = -2.0f;
      }

      void Trigger(int note, float vel, int id, float freqHz, float transient, float decaySec,
                   float stiffness, int materialPreset, float stereoSpread, double sampleRate,
                   float startPitchHz = -1.0f)
      {
         // A stolen voice still holds 4096 samples of the previous note's
         // waveguide energy; re-reading that at a shorter delay length with
         // loopGain near 1 is a pitched-up feedback squeal. Always start clean.
         Reset();

         midiNote = note;
         velocity = vel;
         voiceId = id;
         const float initPitch = (startPitchHz > 0.0f) ? startPitchHz : freqHz;
         currentFreq = initPitch;
         active = true;
         voiceLevel = 1.0f;
         coefSlew = (sampleRate > 0.0) ? (1.0f - expf(-1.0f / (0.005f * (float)sampleRate))) : 0.02f;
         pitchSmoother.SetImmediate(initPitch);

         const MaterialProfile mat = GetMaterialProfile(materialPreset);
         const float effectiveHardness = std::clamp(transient * mat.strikeHardness, 0.1f, 2.5f);

         exciter.Trigger(vel, effectiveHardness, initPitch, sampleRate);
         burstGain = 1.0f;
         UpdateAcoustics(initPitch, decaySec, stiffness, materialPreset, stereoSpread, sampleRate, true);
         CalibrateBurstGain(initPitch, sampleRate);
         ampDecay = ComputeAmpDecay(decaySec, sampleRate);
      }

      // The `decay` knob is documented in seconds and is what UpdateAcoustics
      // hands to each mode's own T60 pole (ResonantMode::Setup), so the modal
      // decay alone already matches the knob. ampDecay used to add a second,
      // independent -80 dB/1.5x-decay envelope on top, and the two rates
      // summed - a 9.9s knob produced ~5.2s of audible ring even with the
      // pole ceiling in Setup() raised. Pre-compensating exactly would mean
      // ampDecay contributes zero loss, at which point it can't do its job
      // (killing a voice that never otherwise reaches the silence floor, e.g.
      // if a future mode/material combination decays slower than expected).
      // Instead make it a safety net far below the modal rate - only ~8 dB of
      // its 80 dB budget has elapsed by the time the modal T60 hits, so the
      // combined T60 stays within the fixture's tolerance - and free the
      // voice on measured silence (see silentSamples in Process()) rather
      // than waiting on this envelope's own -80 dB point.
      static float ComputeAmpDecay(float decaySec, double sampleRate)
      {
         const float effectiveDecay = std::clamp(decaySec, 0.02f, 20.0f);
         const float totalDecaySamples = effectiveDecay * 8.0f * (float)sampleRate;
         return expf(-9.2103f / std::max(64.0f, totalDecaySamples));
      }

      // Level-calibrates the strike the way a sampler/physical-model plugin
      // does: play it once offline and normalise to the measured peak. The
      // bank's per-mode normalisation and the bankNorm sum both assume an
      // impulse, but the mallet is a 4-14 ms burst, so each mode keeps
      // integrating for hundreds of samples and the true onset peak depends on
      // pitch, material and decay (+0.1..+10.6 dBFS across materials, +12.4
      // dBFS at 55 Hz down to +1.8 at 1760 Hz, before this). No closed form
      // covers the noise component, so measure it instead.
      //
      // The rehearsal runs a copy of the exciter (identical noise state, so it
      // sees exactly the strike the voice is about to play) through a copy of
      // the just-snapped modes, and rescales every mode by velocity / peak.
      // Because the measured peak already includes ring time, a longer decay
      // is still not a quieter strike - the property 6b3ae42 protects.
      // Branch-free 2-wide double SIMD modal step on (s1, s2) using current live coefficients.
      inline void ProcessModesSteady(double* __restrict s1, double* __restrict s2,
                                     double strike, float& outL, float& outR) const
      {
#if defined(METALLIC_SIMD_NEON)
         float64x2_t accL = vdupq_n_f64(0.0);
         float64x2_t accR = vdupq_n_f64(0.0);
         if (strike != 0.0)
         {
            const float64x2_t vStrike = vdupq_n_f64(strike);
            for (int m = 0; m < kNumModes; m += 2)
            {
               const float64x2_t vS1 = vld1q_f64(s1 + m);
               const float64x2_t vS2 = vld1q_f64(s2 + m);
               const float64x2_t vA1 = vld1q_f64(modeA1 + m);
               const float64x2_t vA2 = vld1q_f64(modeA2 + m);
               const float64x2_t vG = vld1q_f64(modeGain + m);
               float64x2_t y = vmulq_f64(vG, vStrike);
               y = vfmaq_f64(y, vA1, vS1);
               y = vfmaq_f64(y, vA2, vS2);
               vst1q_f64(s2 + m, vS1);
               vst1q_f64(s1 + m, y);
               accL = vfmaq_f64(accL, y, vld1q_f64(modePanL + m));
               accR = vfmaq_f64(accR, y, vld1q_f64(modePanR + m));
            }
         }
         else
         {
            for (int m = 0; m < kNumModes; m += 2)
            {
               const float64x2_t vS1 = vld1q_f64(s1 + m);
               const float64x2_t vS2 = vld1q_f64(s2 + m);
               const float64x2_t vA1 = vld1q_f64(modeA1 + m);
               const float64x2_t vA2 = vld1q_f64(modeA2 + m);
               float64x2_t y = vmulq_f64(vA1, vS1);
               y = vfmaq_f64(y, vA2, vS2);
               vst1q_f64(s2 + m, vS1);
               vst1q_f64(s1 + m, y);
               accL = vfmaq_f64(accL, y, vld1q_f64(modePanL + m));
               accR = vfmaq_f64(accR, y, vld1q_f64(modePanR + m));
            }
         }
         outL = (float)vaddvq_f64(accL);
         outR = (float)vaddvq_f64(accR);
#elif defined(METALLIC_SIMD_SSE2)
         __m128d accL = _mm_setzero_pd();
         __m128d accR = _mm_setzero_pd();
         if (strike != 0.0)
         {
            const __m128d vStrike = _mm_set1_pd(strike);
            for (int m = 0; m < kNumModes; m += 2)
            {
               const __m128d vS1 = _mm_load_pd(s1 + m);
               const __m128d vS2 = _mm_load_pd(s2 + m);
               const __m128d y = _mm_add_pd(_mm_mul_pd(_mm_load_pd(modeGain + m), vStrike),
                                            _mm_add_pd(_mm_mul_pd(_mm_load_pd(modeA1 + m), vS1),
                                                       _mm_mul_pd(_mm_load_pd(modeA2 + m), vS2)));
               _mm_store_pd(s2 + m, vS1);
               _mm_store_pd(s1 + m, y);
               accL = _mm_add_pd(accL, _mm_mul_pd(y, _mm_load_pd(modePanL + m)));
               accR = _mm_add_pd(accR, _mm_mul_pd(y, _mm_load_pd(modePanR + m)));
            }
         }
         else
         {
            for (int m = 0; m < kNumModes; m += 2)
            {
               const __m128d vS1 = _mm_load_pd(s1 + m);
               const __m128d vS2 = _mm_load_pd(s2 + m);
               const __m128d y = _mm_add_pd(_mm_mul_pd(_mm_load_pd(modeA1 + m), vS1),
                                            _mm_mul_pd(_mm_load_pd(modeA2 + m), vS2));
               _mm_store_pd(s2 + m, vS1);
               _mm_store_pd(s1 + m, y);
               accL = _mm_add_pd(accL, _mm_mul_pd(y, _mm_load_pd(modePanL + m)));
               accR = _mm_add_pd(accR, _mm_mul_pd(y, _mm_load_pd(modePanR + m)));
            }
         }
         alignas(16) double sumL[2], sumR[2];
         _mm_store_pd(sumL, accL);
         _mm_store_pd(sumR, accR);
         outL = (float)(sumL[0] + sumL[1]);
         outR = (float)(sumR[0] + sumR[1]);
#else
         double accL = 0.0, accR = 0.0;
         for (int m = 0; m < kNumModes; m++)
         {
            const double y = modeGain[m] * strike + modeA1[m] * s1[m] + modeA2[m] * s2[m];
            s2[m] = s1[m];
            s1[m] = y;
            accL += y * modePanL[m];
            accR += y * modePanR[m];
         }
         outL = (float)accL;
         outR = (float)accR;
#endif
      }

      void CalibrateBurstGain(float freqHz, double sampleRate)
      {
         if (sampleRate <= 0.0) return;
         const float target = (velocity > 0.0f ? velocity : 0.8f);

         alignas(16) double ps1[kNumModes] = {};
         alignas(16) double ps2[kNumModes] = {};
         MalletExciter ex = exciter;

         // Burst length is unbounded in principle, but the exciter deactivates
         // itself; past that the bank only rings down, so one more fundamental
         // period (plus margin) covers the last possible peak.
         const int tail = (int)(1.5 * sampleRate / std::max(20.0f, freqHz));
         const int limit = (int)(0.15 * sampleRate);
         float peak = 0.0f;
         int after = 0;
         for (int i = 0; i < limit && after < tail; i++)
         {
            const float strike = ex.Process();
            if (!ex.active) after++;
            float l = 0.0f, r = 0.0f;
            ProcessModesSteady(ps1, ps2, (double)strike, l, r);
            peak = std::max(peak, std::max(std::fabs(l), std::fabs(r)));
         }
         if (peak < 1e-6f) return;

         burstGain = target / peak;
         // burstGain only scales modeGain/modeTargetGain; no need to re-run
         // UpdateAcoustics() (12x exp/cos/sin/atan2/log2).
         const double bg = (double)burstGain;
         for (int m = 0; m < kNumModes; m++)
         {
            modeGain[m] *= bg;
            modeTargetGain[m] *= bg;
         }
      }

      // Advances the per-voice glide by one control block of `blockSamples` and
      // returns the pitch to retune to.
      float GlideTo(float targetHz, float glideSec, int blockSamples, double sampleRate)
      {
         if (glideSec <= 0.001f || sampleRate <= 0.0 || blockSamples <= 0)
         {
            pitchSmoother.SetImmediate(targetHz);
            return targetHz;
         }
         pitchSmoother.coeff = expf(-(float)blockSamples / (glideSec * (float)sampleRate));
         return pitchSmoother.Process(targetHz);
      }

      void UpdateAcoustics(float freqHz, float decaySec, float stiffness, int materialPreset,
                           float stereoSpread, double sampleRate, bool immediate = false)
      {
         if (!immediate &&
             materialPreset == cachedMaterial &&
             std::fabs(freqHz - cachedFreq) < 0.01f &&
             std::fabs(decaySec - cachedDecay) < 0.0005f &&
             std::fabs(stiffness - cachedStiffness) < 0.0005f &&
             std::fabs(stereoSpread - cachedSpread) < 0.0005f)
         {
            return;
         }
         cachedMaterial = materialPreset;
         cachedFreq = freqHz;
         cachedDecay = decaySec;
         cachedStiffness = stiffness;
         cachedSpread = stereoSpread;

         currentFreq = freqHz;
         voiceSampleRate = sampleRate;
         silenceWindowSamples = (int)(0.05 * std::max(1.0, sampleRate));
         const MaterialProfile mat = GetMaterialProfile(materialPreset);
         waveguideMix = mat.waveguideMix;
         const float effectiveStiffness = std::clamp(stiffness * mat.defaultStiffness * 2.0f, 0.0f, 2.5f);
         // The knob is documented in seconds ("%.2f s" in the UI) and
         // SetMaterialPreset() already seeds `decay` from the material's
         // default on preset change, so effectiveDecay is the knob value
         // itself - not further rescaled per material. It used to be
         // multiplied by (mat.defaultDecay / 2), so the same "9.00 s" reading
         // meant 2.7s on Ceramic and 18s on Gong.
         const float effectiveDecay = std::clamp(decaySec, 0.02f, 20.0f);

         // Keep canonical physical mode ratios (Euler-Bernoulli bar, church
         // bell hum/prime/tierce/quint/nominal, arch-cut vibraphone) accurate
         // at each material's defaultStiffness instead of distorting them with
         // sqrt(1 + stiffness * m^2) on top. Anchor modes <= 1.01 (fundamental
         // and bell hum) strictly in tune so stiffness never detunes pitch.
         float modeFreq[kNumModes];
         const float stiffDelta = stiffness - mat.defaultStiffness;
         for (int m = 0; m < kNumModes; m++)
         {
            const float ratio = mat.modeRatios[m];
            const bool isAnchor = (ratio <= 1.01f);
            float rStretched = ratio;
            if (!isAnchor)
            {
               const float stretch = 1.0f + stiffDelta * 0.45f * std::min(ratio - 1.0f, 8.0f) * 0.25f;
               rStretched = 1.0f + (ratio - 1.0f) * std::clamp(stretch, 0.35f, 2.0f);
            }
            // Bound shimmer detune (<= +-4.3 cents) so upper partials stay true to
            // physical ratios instead of drifting 30..85 cents flat/sharp on gongs/bells.
            const float beatRaw = (m % 2 == 1 ? mat.nonLinearBeating : -mat.nonLinearBeating) * (float)std::min(m, 2);
            const float beat = isAnchor ? 1.0f : (1.0f + std::clamp(beatRaw, -0.0025f, 0.0025f));
            modeFreq[m] = freqHz * rStretched * beat;
         }

         // Setup() normalises each mode so that mode's *own* impulse peak
         // equals its amplitude, independent of ring time - which is right per
         // mode and wrong for the bank, because a single mallet impulse starts
         // all twelve modes in phase at n = 0. Their peaks coincide at the
         // strike, so the voice's onset peak is the *sum* of the amplitudes,
         // not the largest of them: +11.1 dB on Steel, +14.6 dB on Gong, only
         // +7.0 dB on Vibraphone. That is both a blanket ~12 dB of headroom
         // eaten before the volume knob is touched, and a material-to-material
         // level jump of ~7.6 dB at identical settings.
         //
         // Dividing by that sum puts the bank's onset peak at `velocity` for
         // every material. It leaves the per-mode normalisation that Setup()
         // documents untouched - in particular it is still independent of the
         // pole radius, so the "longer decay must not mean a quieter strike"
         // property that motivated amplitude * sin(w) still holds.
         //
         // Only in-band modes are counted, matching Setup()'s own band-limit
         // mute: several materials put most of their ratios above Nyquist at
         // normal fundamentals (Vibraphone's ratio 150, Titanium's 74), and
         // dividing by amplitudes that were then silenced would make exactly
         // those patches far too quiet.
         const float bandLimitHz = ResonantMode::ModeBandLimitHz(sampleRate);
         float ampSum = 0.0f;
         for (int m = 0; m < kNumModes; m++)
            if (modeFreq[m] <= bandLimitHz)
               ampSum += mat.modeAmplitudes[m];
         const float bankNorm = (ampSum > 1e-4f) ? (1.0f / ampSum) : 0.0f;

         for (int m = 0; m < kNumModes; m++)
         {
            const float lossScale = 1.0f / (1.0f + 0.15f * effectiveDecay);
            // Frequency-ratio damping: upper partials darken with octaves above f0
            // (so a bell's low minor-third tierce at 1.189x rings nearly as long as prime,
            // while high marimba/clay partials die away quickly).
            const float octAbove = std::log2(std::max(1.0f, mat.modeRatios[m]));
            const float modeLoss = expf(-mat.highFreqLoss * octAbove * 0.55f * lossScale);
            const float modeDecay = effectiveDecay * modeLoss;
            const float amp = mat.modeAmplitudes[m] * bankNorm * burstGain * (velocity > 0.0f ? velocity : 0.8f);
            const float modePan = (m == 0) ? 0.0f : ((m % 2 == 1 ? 1.0f : -1.0f) * stereoSpread * (0.3f + 0.7f * ((float)m / (float)kNumModes)));

            ResonantMode tmpMode;
            tmpMode.Setup(modeFreq[m], modeDecay, amp, modePan, sampleRate);
            modeTargetA1[m] = tmpMode.targetA1;
            modeTargetA2[m] = tmpMode.targetA2;
            modeTargetGain[m] = (double)tmpMode.targetGain;
            modeTargetPanL[m] = (double)tmpMode.targetPanL;
            modeTargetPanR[m] = (double)tmpMode.targetPanR;
            if (immediate)
            {
               modeA1[m] = tmpMode.targetA1;
               modeA2[m] = tmpMode.targetA2;
               modeGain[m] = (double)tmpMode.targetGain;
               modePanL[m] = (double)tmpMode.targetPanL;
               modePanR[m] = (double)tmpMode.targetPanR;
            }
         }
         modesSlewing = !immediate;

         const double sr = std::max(1.0, sampleRate);
         const double fSafe = std::max(20.0, (double)freqHz);
         const double samplesPerPeriod = sr / fSafe;
         const double w = 2.0 * M_PI * fSafe / sr;

         loopFilter.SetTimeConstant(0.00005f * (1.0f + mat.highFreqLoss * 2.0f), sampleRate);
         const double lpPole = (double)loopFilter.coeff;
         const double lpDelay = std::atan2(lpPole * std::sin(w), 1.0 - lpPole * std::cos(w)) / w;

         // Negative coefficient c < 0 delays low frequencies more than highs,
         // stretching upper waveguide partials sharp like a stiff bar/wire.
         float allpassC = -std::clamp(mat.dispersionCoeff * effectiveStiffness * 0.5f, 0.0f, 0.55f);
         auto apDelay = [w](double c) {
            return (std::atan2(std::sin(w), c + std::cos(w)) - std::atan2(c * std::sin(w), 1.0 + c * std::cos(w))) / w;
         };
         double dispDelay = 4.0 * apDelay((double)allpassC);
         // Ensure waveguide loop still fits cleanly at high pitches.
         while (allpassC < -0.01f && (samplesPerPeriod - dispDelay - lpDelay) < 6.0)
         {
            allpassC *= 0.7f;
            dispDelay = 4.0 * apDelay((double)allpassC);
         }
         for (int i = 0; i < 4; i++)
            dispersionChain[i].c = allpassC;

         delayLength = (float)std::clamp(samplesPerPeriod - dispDelay - lpDelay, 4.0, (double)(kMaxDelaySamples - 4));

         const float loopLoss = expf(-6.907755f * (float)(samplesPerPeriod / sr) / effectiveDecay);
         loopGain = std::clamp(loopLoss, 0.0f, 0.999f);

         // Re-derive ampDecay from the (possibly just-changed) decay knob so
         // moving it while a voice rings updates the safety-net envelope too,
         // not just the modal decay set up above. Skipped once Release() has
         // fired: that already sped ampDecay up for note-off, and the next
         // control block recomputing it from the still-held knob would slow
         // it back down and undo the release.
         if (!released)
            ampDecay = ComputeAmpDecay(decaySec, sampleRate);
      }

      // A struck metal bar keeps ringing after the mallet lifts - its modal
      // decay (set up from the `decay` knob) doesn't change on note-off, so
      // release only needs to retarget the same safety-net envelope
      // ComputeAmpDecay() already uses, at `releaseSec` in place of the live
      // decay knob. Passing releaseSec == effectiveDecay (the caller's
      // default) reproduces the un-released envelope almost exactly, i.e.
      // "don't damp beyond the knob's own decay"; a smaller releaseSec damps
      // harder. `std::min` only ever speeds ampDecay up here, never slows it
      // back down, matching the "once released, stay released" contract
      // UpdateAcoustics() relies on via the `released` flag.
      void Release(double sampleRate, float releaseSec = 0.4f)
      {
         released = true;
         ampDecay = std::min(ampDecay, ComputeAmpDecay(releaseSec, sampleRate));
      }

      inline void Process(float& outL, float& outR)
      {
         if (!active) return;

         const float strike = exciter.Process();

         float modalL = 0.0f;
         float modalR = 0.0f;
         if (!modesSlewing)
         {
            ProcessModesSteady(modeS1, modeS2, (double)strike, modalL, modalR);
         }
         else
         {
            const double slew = (double)coefSlew;
            bool anyDiff = false;
            for (int m = 0; m < kNumModes; m++)
            {
               const double dA1 = modeTargetA1[m] - modeA1[m];
               const double dA2 = modeTargetA2[m] - modeA2[m];
               const double dG = modeTargetGain[m] - modeGain[m];
               const double dPL = modeTargetPanL[m] - modePanL[m];
               const double dPR = modeTargetPanR[m] - modePanR[m];
               modeA1[m] += dA1 * slew;
               modeA2[m] += dA2 * slew;
               modeGain[m] += dG * slew;
               modePanL[m] += dPL * slew;
               modePanR[m] += dPR * slew;
               if (std::fabs(dA1) + std::fabs(dA2) + std::fabs(dG) + std::fabs(dPL) + std::fabs(dPR) > 1e-12)
                  anyDiff = true;
            }
            if (!anyDiff)
            {
               std::memcpy(modeA1, modeTargetA1, sizeof(modeA1));
               std::memcpy(modeA2, modeTargetA2, sizeof(modeA2));
               std::memcpy(modeGain, modeTargetGain, sizeof(modeGain));
               std::memcpy(modePanL, modeTargetPanL, sizeof(modePanL));
               std::memcpy(modePanR, modeTargetPanR, sizeof(modePanR));
               modesSlewing = false;
            }
            ProcessModesSteady(modeS1, modeS2, (double)strike, modalL, modalR);
         }

         float wgSample = 0.0f;
         if (waveguideMix > 0.0f)
         {
            constexpr int kDelayMask = kMaxDelaySamples - 1;
            const float readPos = (float)writePos - delayLength;
            const float fl = std::floor(readPos);
            const int r1 = (int)fl;
            const float mu = readPos - fl;
            const float s0 = delayBuffer[(r1 - 1) & kDelayMask];
            const float s1 = delayBuffer[r1 & kDelayMask];
            const float s2 = delayBuffer[(r1 + 1) & kDelayMask];
            const float s3 = delayBuffer[(r1 + 2) & kDelayMask];
            const float c0 = -mu * (mu - 1.0f) * (mu - 2.0f) * (1.0f / 6.0f);
            const float c1 = (mu + 1.0f) * (mu - 1.0f) * (mu - 2.0f) * 0.5f;
            const float c2 = -(mu + 1.0f) * mu * (mu - 2.0f) * 0.5f;
            const float c3 = (mu + 1.0f) * mu * (mu - 1.0f) * (1.0f / 6.0f);
            float delayed = c0 * s0 + c1 * s1 + c2 * s2 + c3 * s3;

            for (int i = 0; i < 4; i++)
            {
               delayed = dispersionChain[i].Process(delayed);
            }

            delayed = loopFilter.Process(delayed);

            float loopSignal = strike * 0.8f + delayed * loopGain;
            if (std::fabs(loopSignal) < 1e-20f)
               loopSignal = 0.0f;
            delayBuffer[writePos] = loopSignal;
            writePos = (writePos + 1) & kDelayMask;

            wgSample = delayed * waveguideMix;
         }
         const float vL = (modalL * 0.7f + wgSample) * voiceLevel;
         const float vR = (modalR * 0.7f + wgSample) * voiceLevel;

         // Two nested feedback structures with runtime-modulated coefficients
         // will eventually produce a non-finite sample; kill the voice instead
         // of letting NaN propagate into the mix bus.
         if (!std::isfinite(vL) || !std::isfinite(vR))
         {
            Reset();
            return;
         }

         outL += vL;
         outR += vR;
         lastL = vL;
         lastR = vR;

         voiceLevel *= ampDecay;

         // ampDecay is a slow safety net (see its comment in Trigger()), so
         // waiting on voiceLevel alone to cross -80 dB would hold a voice
         // open for ~8x its knob-set decay. The modal poles and waveguide
         // loop gain actually govern the audible decay and settle to silence
         // near the knob value; free the voice as soon as its output has
         // been silent for a short window, and keep the voiceLevel check
         // only as the ultimate backstop.
         const float mag = std::max(std::fabs(vL), std::fabs(vR));
         if (mag < 5e-5f)
            silentSamples++;
         else
            silentSamples = 0;
         if ((voiceLevel < 0.0001f || silentSamples >= silenceWindowSamples) && !exciter.active)
         {
            active = false;
            midiNote = -1;
         }
      }
   };
}
