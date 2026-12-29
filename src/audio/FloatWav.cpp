// 32-bit float WAV writing for recordings a node keeps (Sampler, Slicer,
// Granular, PaulStretch, Molder, Looper). 16-bit files clipped anything over
// full scale and added rounding noise, so a take came back a little worse
// after every undo or reopen; float keeps it exactly as it was recorded.
#include "AudioFileWriter.h"
#include "platform/AppPaths.h"

#include <cmath>
#include <filesystem>
#include <fstream>

namespace AudioRecordings
{
   // IEEE float WAV (format 3, with the `fact` chunk non-PCM WAVs carry).
   // Written to a temp name and renamed over the target, so a reader never
   // sees a partial file.
   bool WriteFloatWav(const std::string& path, const float* interleaved, int frames, double sampleRate, int numChannels)
   {
      if (interleaved == nullptr || frames <= 0 || numChannels <= 0 || sampleRate <= 0.0)
         return false;
      namespace fs = std::filesystem;
      const fs::path target = AppPaths::FsPath(path);
      const fs::path tmp = AppPaths::FsPath(path + ".tmp");
      std::error_code ec;
      {
         std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
         if (!f)
            return false;
         auto u32 = [&f](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
         auto u16 = [&f](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
         const uint32_t rate = (uint32_t)std::lround(sampleRate);
         const uint32_t align = (uint32_t)numChannels * 4u;
         const uint32_t dataBytes = (uint32_t)frames * align;
         f.write("RIFF", 4);
         u32(4 + (8 + 18) + (8 + 4) + (8 + dataBytes));
         f.write("WAVE", 4);
         f.write("fmt ", 4);
         u32(18);
         u16(3); // WAVE_FORMAT_IEEE_FLOAT
         u16((uint16_t)numChannels);
         u32(rate);
         u32(rate * align);
         u16((uint16_t)align);
         u16(32); // bits per sample
         u16(0);  // cbSize
         f.write("fact", 4);
         u32(4);
         u32((uint32_t)frames);
         f.write("data", 4);
         u32(dataBytes);
         f.write(reinterpret_cast<const char*>(interleaved), (std::streamsize)dataBytes);
         f.close(); // flushes: a full disk shows up here
         if (f.fail())
         {
            fs::remove(tmp, ec);
            return false;
         }
      }
      fs::rename(tmp, target, ec);
      if (ec)
      {
         fs::remove(tmp, ec);
         return false;
      }
      return true;
   }
}
