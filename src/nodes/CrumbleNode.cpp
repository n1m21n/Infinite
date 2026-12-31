#include "CrumbleNode.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace
{
   float Held(float v, float lo, float hi) { return std::isfinite(v) ? std::clamp(v, lo, hi) : lo; }
}

const Mesh& CrumbleNode::GetMesh()
{
   return input ? input->GetMesh() : mEmpty;
}

size_t CrumbleNode::TriangleCount() const
{
   if (input == nullptr)
      return 0;
   return const_cast<IGeometrySource*>(input)->GetMesh().indices.size() / 3;
}

void CrumbleNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   if (auto* upstream = dynamic_cast<INode*>(input))
      upstream->CookIfNeeded(frameId);
   mCookWarning.clear();
   if (input != nullptr && TriangleCount() == 0)
      mCookWarning = "Crumble needs a mesh with faces";
}

const std::vector<std::string>& CrumbleNode::FromNames()
{
   static const std::vector<std::string> kNames = { "Top", "Bottom", "Right", "Left", "Front", "Back", "Outside", "Core" };
   return kNames;
}

Grain::Knobs CrumbleNode::Knobs() const
{
   Grain::Knobs k;
   k.grain = Held(grain, 0.004f, 0.08f);
   k.crumble = Held(crumble, 0.0f, 1.0f);
   k.from = std::clamp(from, 0, (int)Grain::kFromCount - 1);
   k.edge = Held(edge, 0.02f, 1.5f);
   k.scatter = Held(scatter, 0.0f, 0.3f);
   k.thin = Held(thin, 0.0f, 2.0f);
   k.fall = Held(fall, 0.0f, 0.6f);
   k.rough = Held(rough, 0.0f, 0.06f);
   k.fine = Held(fine, 0.0f, 1.0f);
   k.patchy = Held(patchy, 0.0f, 1.0f);
   k.seed = std::clamp(seed, 0, 100);
   return k;
}

unsigned long long CrumbleNode::GrainStamp() const
{
   const Grain::Knobs k = Knobs();
   const float values[] = { k.grain, k.crumble, (float)k.from, k.edge, k.scatter, k.thin, k.fall, k.rough, k.fine,
                            k.patchy, (float)k.seed, grainColor[0], grainColor[1], grainColor[2], tint, speckle, grainRough };
   uint64_t h = 1469598103934665603ull;
   for (float v : values)
   {
      uint32_t bits;
      std::memcpy(&bits, &v, sizeof(bits));
      h = (h ^ bits) * 1099511628211ull;
   }
   return h | 1ull; // 0 means "no Crumble here"
}

CrumbleNode* CrumbleNode::Find(IGeometrySource* source)
{
   for (int depth = 0; source != nullptr && depth < 64; depth++, source = source->PassthroughSource())
      if (auto* c = dynamic_cast<CrumbleNode*>(source))
         return c;
   return nullptr;
}
