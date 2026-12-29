#pragma once

#include <algorithm>
#include <vector>

#include "nodes/SimCompute.h"
#include "nodes/SimShared.h"
#include "nodes/SimThreads.h"

// A particle-to-grid kernel run on the processor without atomic adds. The particles are grouped into slabs of
// grid planes along z, at least four planes thick, and every other slab runs at once: two slabs running together
// never reach the same plane, so plain adds are safe. Every particle still runs exactly once. The sums are whole
// numbers, so the order they are added in does not show: the grid comes out as b.Run would leave it, to the bit.
//
// The kernel must touch only planes floor(z + shift) - 1 to floor(z + shift) + 2 for the particle it is given,
// and anything else it writes must belong to that particle alone.
namespace simc
{
   // `args` as the kernel declares them, without the trailing id. False when the grid is too shallow to share
   // out; nothing has run then.
   inline bool ScatterInSlabs(Kernel& k, void* const* args, const simshared::float4* pos, size_t count, float shift,
                              int planes)
   {
      constexpr int kThick = 4;
      const int threads = SimThreads::Threads();
      if (threads > 1 && planes < 4 * kThick)
         return false;
      std::vector<int> plane(count), start((size_t)planes + 1, 0);
      for (size_t i = 0; i < count; i++)
      {
         const float z = pos[i].z + shift;
         plane[i] = z > 0.0f ? (z < (float)(planes - 1) ? (int)z : planes - 1) : 0;
         start[(size_t)plane[i] + 1]++;
      }
      for (int z = 0; z < planes; z++)
         start[(size_t)z + 1] += start[(size_t)z];
      std::vector<int> list(count), at(start.begin(), start.end());
      for (size_t i = 0; i < count; i++)
         list[(size_t)at[(size_t)plane[i]]++] = (int)i;

      // Slabs of about as many particles each, more of them than threads so that uneven ones even out.
      const int wanted = threads > 1 ? threads * 4 : 1;
      std::vector<int> edge = { 0 };
      for (int z = kThick; z <= planes - kThick; z++)
         if (z - edge.back() >= kThick && (long long)start[(size_t)z] * wanted >= (long long)count * (long long)edge.size())
            edge.push_back(z);
      edge.push_back(planes);

      const int slabs = (int)edge.size() - 1;
      for (int colour = 0; colour < 2; colour++)
      {
         const int of = (slabs - colour + 1) / 2;
         if (of <= 0)
            continue;
         SimThreads::ParallelFor((size_t)of, 1, [&](size_t a, size_t b) {
            simshared::gOwnsGrid = true;
            for (size_t s = a * 2 + (size_t)colour; s < b * 2 + (size_t)colour; s += 2)
               for (int n = start[(size_t)edge[s]]; n < start[(size_t)edge[s + 1]]; n++)
                  k.cpu(args, (size_t)list[(size_t)n], (size_t)list[(size_t)n] + 1);
            simshared::gOwnsGrid = false;
         });
      }
      return true;
   }
}
