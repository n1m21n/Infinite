// Sizes and counts of the node browser's preview job (app/panels/NodePreviews.cpp). Not interface sizes.
#pragma once
#include <cstddef>

namespace NodePreviewLimits
{
   constexpr int kMaxW = 720, kMaxH = 1440;         // stored picture size, about twice what is shown
   constexpr int kWindowW = 2000, kWindowH = 1400;  // the hidden window the node is zoomed to fill
   constexpr int kSettleFrames = 30;                // frames for size, zoom and preview to settle
   constexpr size_t kMaxTextures = 160;
   constexpr double kRate = 44100.0;                // sample rate of the silent audio
   constexpr int kBlock = 512, kBlocksPerFrame = 3;
   constexpr int kChannels = 4;                     // RGBA
}
