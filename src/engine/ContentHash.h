#pragma once
// A 64-bit hash of what a mesh or picture holds, so one film run (rhi::gKeepEngines) can tell that the next shot uses
// the same model or map and keep the copy the GPU already has. Not for anything an attacker could choose.

#include "engine/Scene.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace engine
{
   inline constexpr uint64_t kHashSeed = 1469598103934665603ull;

   inline uint64_t HashBytes(uint64_t h, const void* data, size_t bytes)
   {
      const auto* p = static_cast<const unsigned char*>(data);
      auto add = [&h](uint64_t w) { h = (h ^ w) * 1099511628211ull; h ^= h >> 29; };
      add((uint64_t)bytes);
      for (; bytes >= 8; p += 8, bytes -= 8)
      {
         uint64_t w;
         std::memcpy(&w, p, 8);
         add(w);
      }
      if (bytes > 0)
      {
         uint64_t w = 0;
         std::memcpy(&w, p, bytes);
         add(w);
      }
      return h;
   }

   template <class T>
   uint64_t HashVec(uint64_t h, const std::vector<T>& v) { return HashBytes(h, v.data(), v.size() * sizeof(T)); }

   // Never 0, so 0 can mean "not known".
   inline uint64_t HashMesh(const MeshData& m)
   {
      uint64_t h = kHashSeed;
      h = HashVec(h, m.posNormal);
      h = HashVec(h, m.indices);
      h = HashVec(h, m.uv);
      h = HashVec(h, m.tracePosNormal);
      h = HashVec(h, m.traceIndices);
      h = HashVec(h, m.traceUv);
      h = HashVec(h, m.wear);
      h = HashVec(h, m.traceWear);
      h = HashVec(h, m.tint);
      h = HashVec(h, m.traceTint);
      return h != 0 ? h : 1;
   }

   // A picture's key: its pixels and size, never 0, with the top two bits clear (LiveSun marks its copy with one).
   inline uint64_t HashPicture(const void* px, size_t bytes, int w, int h)
   {
      const int size[2] = { w, h };
      const uint64_t k = HashBytes(HashBytes(kHashSeed, size, sizeof(size)), px, bytes) & ~(3ull << 62);
      return k != 0 ? k : 1;
   }
}
