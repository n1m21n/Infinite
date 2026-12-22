#pragma once

#include "nodes/SimWind.h"
#include "core/INode.h"

#include <vector>

// How a simulation finds the wind on its "wind" pin (PLAN_SIM_10X D2). The pin
// is an ordinary 3D pin; the node on it hands over its fields, plus those of
// any Wind Field chained into it.
struct IWindSource
{
   virtual ~IWindSource() {}
   virtual void AppendWind(std::vector<simshared::WindField>& out, int depth) = 0;
};

namespace SimForces
{
   constexpr int kMaxFields = 8;

   // Cooks the node on the pin and collects its fields. False when there are none.
   template <class Source>
   bool Collect(Source* source, int frameId, std::vector<simshared::WindField>& out)
   {
      out.clear();
      if (source == nullptr)
         return false;
      if (auto* node = dynamic_cast<INode*>(source))
         node->CookIfNeeded(frameId);
      if (auto* wind = dynamic_cast<IWindSource*>(source))
         wind->AppendWind(out, 0);
      if (out.size() > (size_t)kMaxFields)
         out.resize((size_t)kMaxFields);
      return !out.empty();
   }

   // For a sim cache's key: 0 with no wind, so older caches hash as before.
   inline unsigned long long Hash(const std::vector<simshared::WindField>& fields)
   {
      if (fields.empty())
         return 0;
      unsigned long long h = 1469598103934665603ULL;
      const unsigned char* b = (const unsigned char*)fields.data();
      for (size_t i = 0; i < fields.size() * sizeof(simshared::WindField); i++)
      {
         h ^= b[i];
         h *= 1099511628211ULL;
      }
      return h;
   }

   inline simshared::WindUse Use(const std::vector<simshared::WindField>& fields, double time,
                                 float x = 0.0f, float y = 0.0f, float z = 0.0f, float scale = 1.0f)
   {
      simshared::WindUse use;
      use.place = simshared::float4(x, y, z, scale);
      use.count = (int)fields.size();
      use.time = (float)time;
      use.pad0 = use.pad1 = 0.0f;
      return use;
   }

   // The hardest push any field can give, for bounds that must not fall short.
   inline float Strongest(const std::vector<simshared::WindField>& fields)
   {
      float sum = 0.0f;
      for (const simshared::WindField& f : fields)
      {
         const float push = simshared::length(simshared::xyz(f.push));
         sum += push * (1.0f + std::fabs(f.push.w)) + 4.0f * std::fabs(f.noise.x) + std::fabs(f.axis.w) + std::fabs(f.more.x);
      }
      return sum;
   }
}
