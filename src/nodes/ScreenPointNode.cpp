#include "ScreenPointNode.h"

#include <algorithm>
#include <cmath>

#include "Scene3DNode.h"
#include "Transport.h"

ScreenPointNode::ScreenPointNode()
{
   mOuts[kX].value = mOuts[kY].value = 0.5f;
}

bool ScreenPointNode::Feeds(IModulator* m, int depth)
{
   if (m == nullptr || depth > 16)
      return false;
   if (dynamic_cast<Output*>(m) != nullptr || dynamic_cast<ScreenPointNode*>(m) != nullptr)
      return true;
   auto* node = dynamic_cast<INode*>(m);
   for (int slot = 0; node != nullptr && slot < 16; slot++)
      if (IModulator** in = node->ModulatorInputSlot(slot))
         if (Feeds(*in, depth + 1))
            return true;
   return false;
}

void ScreenPointNode::Solve(int frameId)
{
   INode* source = mRender.GetSource();
   auto* render = dynamic_cast<Render3DNode*>(source);
   if (auto* scene = dynamic_cast<Scene3DNode*>(source))
   {
      scene->Sync(frameId);
      render = &scene->Look();
   }
   mWarning = render == nullptr ? "patch a Render 3D or 3D View into render" : "";
   if (render == nullptr)
   {
      mVisible = false;
      mOuts[kVisible].value = 0.0f;
      return;
   }
   render->CookContainers(frameId);
   Render3DNode::ScreenAsk ask;
   ask.target = target;
   ask.part = part;
   ask.offset[0] = offsetX; ask.offset[1] = offsetY; ask.offset[2] = offsetZ;
   ask.hide = hideBehind;
   ask.selfHides = hideSelf;
   Render3DNode::ScreenAnswer at;
   if (render->PointOnScreen(ask, at))
   {
      mOuts[kX].value = std::clamp(at.x, 0.0f, 1.0f);
      mOuts[kY].value = std::clamp(at.y, 0.0f, 1.0f);
   }
   mOuts[kDepth].value = std::clamp(at.depth / std::max(1e-3f, depthRange), 0.0f, 1.0f);
   mVisible = at.visible;

   const double beats = Transport::Instance().Beats();
   const float want = mVisible ? 1.0f : 0.0f;
   float& now = mOuts[kVisible].value;
   // A first frame, a seek or a loop has nothing to fade from.
   const double step = beats - mLastBeats;
   if (fade <= 0.0f || mLastBeats < 0.0 || step < 0.0 || step > 1.0)
      now = want;
   else
      now += std::clamp(want - now, -(float)step / fade, (float)step / fade);
   mLastBeats = beats;
}
