// Split out of main(): see docs/plans/main-split/README.md (Block C)
#include "app/ui/design/components/Wire.h"
#include "app/ui/design/TokenColors.h"
#include <unordered_map>
#include "app/ui/design/Keymap.h"
#include "app/ui/design/components/Tip.h"
#include "app/frame/FrameCtx.h"
#include "app/ui/design/Tokens.gen.h"

namespace app
{
namespace
{
   // Whether `src`'s output `out` could be dropped on `pin`, an input, param or colour pin of another node. The same
   // rules the live link check in DrawLinks applies, minus the cycle checks: a just-spawned node has no cables yet.
   bool OutputFitsPin(GraphNode* src, int out, int pin)
   {
      GraphNode* dst = FindNodeByIndex(GraphNode::NodeIndexFromPin(pin));
      if (src == nullptr || dst == nullptr || src == dst)
         return false;
      INode* n = src->node.get();
      const bool srcIsModulator = dynamic_cast<IModulator*>(n) != nullptr || ModulatorForOutput(n, out) != nullptr;
      auto* srcPalette = dynamic_cast<IPaletteSource*>(n);
      auto* srcGeometry = dynamic_cast<IGeometrySource*>(n);
      if (srcGeometry != nullptr && !srcGeometry->IsGeometryOutputIndex(out))
         srcGeometry = nullptr;
      auto* srcCamera = dynamic_cast<CameraNode*>(n);
      auto* srcLight = dynamic_cast<LightNode*>(n);
      const bool srcIsEnvironment = dynamic_cast<EnvironmentNode*>(n) != nullptr;
      auto* srcAudioSource = dynamic_cast<IAudioSource*>(n);
      const bool srcIsAudioNode = srcAudioSource != nullptr && srcAudioSource->IsAudioOutputIndex(out);
      const bool srcIsNoteSource = dynamic_cast<INoteSource*>(n) != nullptr;
      const bool srcIsPredictor = dynamic_cast<IPredictor*>(n) != nullptr;
      const bool srcIsShade = IsShadeSource(n);
      if (GraphNode::IsParamPin(pin))
      {
         const int param = GraphNode::ParamIndexFromPin(pin);
         return srcIsModulator && !IsKernelDrivenParam(dst->index, param) &&
                PredictorBindRefusal(n, dst->index, param) == nullptr;
      }
      if (GraphNode::IsColorPin(pin))
         return srcPalette != nullptr;
      if (GraphNode::IsInputPin(pin))
         return IsInputSlotCompatible(dst, GraphNode::InputSlotFromPin(pin), srcIsModulator, srcPalette, srcGeometry,
                                       srcCamera, srcLight, srcIsEnvironment, srcIsAudioNode, srcIsNoteSource,
                                       srcIsPredictor, srcIsShade);
      return false;
   }

   int FirstOutputFitting(GraphNode* src, int pin)
   {
      const int outputs = src->node->OutputCount();
      for (int o = 0; o < outputs; ++o)
         if (OutputFitsPin(src, o, pin))
            return o;
      return -1;
   }
}

std::vector<std::pair<std::string, std::string>> RecommendedNodeTypesForPin(int dragPin)
{
   std::vector<std::pair<std::string, std::string>> result;
   for (const std::string& category : NodeFactory::Instance().GetCategories())
      for (const std::string& name : NodeFactory::Instance().GetNodesInCategory(category))
      {
         if (!IsUserSpawnable(name))
            continue;
         GraphNode probe;
         probe.node.reset(NodeFactory::Instance().MakeNode(name));
         if (probe.node && FirstOutputFitting(&probe, dragPin) >= 0)
            result.emplace_back(name, category);
      }
   std::stable_sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
      const int ca = CategoryColors::SemanticRank(a.second);
      const int cb = CategoryColors::SemanticRank(b.second);
      if (ca != cb)
         return ca < cb;
      return DisplayName(a.first) < DisplayName(b.first);
   });
   return result;
}

bool LinkDropListsEveryType(int dragPin)
{
   if (dragPin < 0)
      return true;
   if (!GraphNode::IsOutputPin(dragPin))
      return false;  // input, control (param) and colour pins: only what fits
   GraphNode* src = FindNodeByIndex(GraphNode::NodeIndexFromPin(dragPin));
   if (src == nullptr)
      return false;
   INode* n = src->node.get();
   return dynamic_cast<IModulator*>(n) != nullptr || ModulatorForOutput(n, GraphNode::OutputIndexFromPin(dragPin)) != nullptr;
}

bool WireSpawnedNodeToPin(GraphNode& spawned, int dragPin)
{
   GraphNode* dst = FindNodeByIndex(GraphNode::NodeIndexFromPin(dragPin));
   const int out = FirstOutputFitting(&spawned, dragPin);
   if (dst == nullptr || out < 0)
      return false;
   // No PushUndoCheckpoint(): SpawnNode() already pushed one, so one Undo removes the node and its cable together.
   if (GraphNode::IsParamPin(dragPin))
      Modulation::Instance().Bind(dst->index, GraphNode::ParamIndexFromPin(dragPin), spawned.index, out);
   else if (GraphNode::IsColorPin(dragPin))
      PaletteBinding::Instance().Bind(dst->index, GraphNode::ColorIndexFromPin(dragPin), spawned.index, 0);
   else
   {
      const int slot = GraphNode::InputSlotFromPin(dragPin);
      WireInputSlot(spawned, *dst, slot, out);
      auto* audio = dynamic_cast<IAudioSource*>(spawned.node.get());
      if ((audio != nullptr && audio->IsAudioOutputIndex(out)) || dynamic_cast<INoteSource*>(spawned.node.get()) != nullptr ||
          dst->node->AudioInputSlot(slot) != nullptr || dst->node->NoteInputSlot(slot) != nullptr)
         RebuildAudioTopology();
   }
   return true;
}

void DrawLinks(FrameCtx& fc)
{
   ImGuiIO& io = ImGui::GetIO();
   auto& searchBuf = fc.searchBuf;
   auto& searchJustOpened = fc.searchJustOpened;
   auto& searchPopupCentered = fc.searchPopupCentered;
   auto& timerLinks = *fc.timerLinks;
   auto& timerLinksGpu = *fc.timerLinksGpu;
   auto& typing = fc.typing;
   auto& cmdOrCtrl = fc.cmdOrCtrl;

      // Source lookups, built once per frame the first time a link needs one
      // (they were a full gNodes scan, with dynamic_casts, per cable). Each map
      // keeps the first node in gNodes order, as the scans did.
      std::unordered_map<const void*, std::pair<GraphNode*, int>> geoSources;
      std::unordered_map<const void*, GraphNode*> paletteSources;
      std::unordered_map<const void*, std::pair<GraphNode*, int>> modSources;
      bool geoBuilt = false, paletteBuilt = false, modBuilt = false;

      for (GraphNode& gn : gNodes)
      {
         auto linkFromNode = [&](const void* wanted, int slot)
         {
            if (wanted == nullptr)
               return;
            if (!geoBuilt)
            {
               geoBuilt = true;
               for (GraphNode& src : gNodes)
               {
                  // Keyed by each interface separately: with multiple
                  // inheritance an IGeometrySource* and an INode* into the same
                  // object are different addresses, so one key is not enough.
                  int geoPin = 0;
                  if (const auto* asGeo = dynamic_cast<IGeometrySource*>(src.node.get()))
                  {
                     for (int o = 0; o < src.node->OutputCount(); o++)
                     {
                        if (asGeo->IsGeometryOutputIndex(o))
                        {
                           geoPin = o;
                           break;
                        }
                     }
                     geoSources.emplace((const void*)asGeo, std::make_pair(&src, geoPin));
                  }
                  geoSources.emplace((const void*)src.node.get(), std::make_pair(&src, geoPin));
               }
            }
            const auto it = geoSources.find(wanted);
            if (it != geoSources.end())
               gLinks.push_back({ kLinkIdBase + gn.InputPinId(slot),
                                  it->second.first->OutputPinId(it->second.second), gn.InputPinId(slot) });
         };

         // Render3DNode's geometry slots are found generically below via
         // GeometryInputSlot() too - only its camera/light pins, which aren't
         // geometry, need special-casing here.
         if (auto* render = dynamic_cast<Render3DNode*>(gn.node.get()))
         {
            linkFromNode(render->camera, Render3DNode::kSlots);
            for (int i = 0; i < Render3DNode::kLightSlots; i++)
               linkFromNode(render->lights[i], Render3DNode::kSlots + 1 + i);
         }
         for (int slot = 0; slot < kMaxGeometrySlots; slot++)
            if (IGeometrySource** field = gn.node->GeometryInputSlot(slot))
               linkFromNode(*field, slot);
         if (auto* setColor = dynamic_cast<SetColorNode*>(gn.node.get()))
         {
            if (setColor->paletteInput != nullptr)
            {
               if (!paletteBuilt)
               {
                  paletteBuilt = true;
                  for (GraphNode& src : gNodes)
                     if (const void* asPal = dynamic_cast<IPaletteSource*>(src.node.get()))
                        paletteSources.emplace(asPal, &src);
               }
               const auto it = paletteSources.find((const void*)setColor->paletteInput);
               if (it != paletteSources.end())
                  gLinks.push_back({ kLinkIdBase + gn.InputPinId(2),
                                     it->second->OutputPinId(), gn.InputPinId(2) });
            }
         }

         // Audio Analyze's own link used to be drawn by hand here from its
         // fileSource pointer; it is an AudioCable now, so the generic
         // AudioInputSlot pass above already draws it.
         int modCount = gn.node->ModulatorInputCount();
         if (modCount == 0)
            continue;
         for (int slot = 0; slot < modCount; slot++)
         {
            IModulator* wanted = *gn.node->ModulatorInputSlot(slot);
            if (wanted == nullptr)
               continue;
            if (!modBuilt)
            {
               modBuilt = true;
               for (GraphNode& src : gNodes)
                  for (int o = 0; o < std::max(1, src.node->OutputCount()); o++)
                     if (const void* mod = ModulatorForOutput(src.node.get(), o))
                        modSources.emplace(mod, std::make_pair(&src, o));
            }
            const auto it = modSources.find((const void*)wanted);
            if (it != modSources.end())
               gLinks.push_back({ kLinkIdBase + gn.InputPinId(slot),
                                  it->second.first->OutputPinId(it->second.second), gn.InputPinId(slot) });
         }
      }

      for (const auto& link : Modulation::Instance().Links())
      {
         GraphNode* target = FindNodeByIndex(link.first.first);
         GraphNode* source = FindNodeByIndex(link.second.nodeIndex);
         if (target == nullptr || source == nullptr)
            continue;
         const int paramPin = target->ParamPinId(link.first.second);
         if (gDrawnParamPins.count(paramPin) == 0)
         {
            // No pin declared this frame: emitting the link would kill it. If the
            // body told us where the hidden control lives, show the connection
            // as a dotted cable to that spot instead.
            const int srcPin = source->OutputPinId(link.second.outputIndex);
            auto from = gPinAnchors.find(srcPin);
            auto alias = gPinAlias.find(paramPin);
            auto to = gPinAnchors.find(alias != gPinAlias.end() ? alias->second : paramPin);
            if (from != gPinAnchors.end() && to != gPinAnchors.end() && (gCableVisibilityMask & 0x4))
            {
               CategoryColors::Color c = CategoryColors::CableColorFor(CategoryColors::CableType::Modulation);
               if (source->category == "Prediction" || dynamic_cast<IPredictor*>(source->node.get()) != nullptr)
                  c = CategoryColors::ColorFor("Prediction");
               const ImU32 col = ImColor(c.r, c.g, c.b, tok::stage_links_prediction_alpha);
               const ImVec2 a = from->second, b = to->second;
               const float dx = std::max(tok::stage_links_dx_min, std::fabs(b.x - a.x) * 0.5f);
               const ImVec2 c1(a.x + dx, a.y), c2(b.x - dx, b.y);
               ImDrawList* ddl = ImGui::GetWindowDrawList();
               // Dashes by arc length, so dash size does not stretch with the cable.
               constexpr int kSamples = 240;
               constexpr float kDash = tok::stage_links_dash, kGap = tok::space_1_25;
               ImVec2 prev = a;
               float acc = 0.0f;   // distance along the cable since the last phase flip
               bool on = true;
               for (int i = 1; i <= kSamples; i++)
               {
                  const float t = (float)i / kSamples, u = 1.0f - t;
                  const ImVec2 pt(u * u * u * a.x + tok::stage_links_ratio * u * u * t * c1.x + tok::stage_links_ratio * u * t * t * c2.x + t * t * t * b.x,
                                  u * u * u * a.y + tok::stage_links_ratio * u * u * t * c1.y + tok::stage_links_ratio * u * t * t * c2.y + t * t * t * b.y);
                  float seg = std::hypot(pt.x - prev.x, pt.y - prev.y);
                  ImVec2 from = prev;
                  while (seg > 0.0f)
                  {
                     const float room = (on ? kDash : kGap) - acc;
                     const float step = std::min(seg, room);
                     const float f = step / seg;
                     const ImVec2 to(from.x + (pt.x - from.x) * f, from.y + (pt.y - from.y) * f);
                     if (on)
                        // ui-content-begin: canvas: the patch wires
                        ddl->AddLine(from, to, col, tok::stage_links_stroke);
                        // ui-content-end
                     from = to;
                     seg -= step;
                     acc += step;
                     if (acc >= (on ? kDash : kGap) - tok::stage_links_gap)
                     {
                        acc = 0.0f;
                        on = !on;
                     }
                  }
                  prev = pt;
               }
            }
            continue;
         }
         gLinks.push_back({ kLinkIdBase + paramPin,
                            source->OutputPinId(link.second.outputIndex), paramPin });
      }

      for (const auto& link : PaletteBinding::Instance().Links())
      {
         GraphNode* target = FindNodeByIndex(link.first.first);
         GraphNode* source = FindNodeByIndex(link.second.nodeIndex);
         if (target == nullptr || source == nullptr)
            continue;
         const int colorPin = target->ColorPinId(link.first.second);
         if (gDrawnColorPins.count(colorPin) == 0)
            continue; // no pin declared this frame: emitting the link would kill it
         gLinks.push_back({ kLinkIdBase + colorPin,
                            source->OutputPinId(0), colorPin });
      }

      // ---- drop a node on a cable to splice it in ----
      // While a single node is being dragged, find an image cable passing under
      // it. The link is approximated as a straight line between the two nodes'
      // facing edges rather than the bezier actually drawn: close enough to feel
      // right, and it avoids reaching into the editor's internal curve geometry.
      // Node pictures (NodePreviews.cpp) are cut out of the canvas: no cable may cross one.
      const bool noCables = NodePreviewJobActive();
      for (const LinkInfo& link : gLinks)
      {
         if (noCables)
            break;
         const bool isMod = GraphNode::IsParamPin(link.dstPin);
         if (isMod)
         {
            if (gCableVisibilityMask & 0x4)
            {
               CategoryColors::Color c = CategoryColors::CableColorFor(CategoryColors::CableType::Modulation);
               const int srcNodeIdx = GraphNode::NodeIndexFromPin(link.srcPin);
               GraphNode* srcNode = FindNodeByIndex(srcNodeIdx);
               if (srcNode != nullptr && (srcNode->category == "Prediction" || dynamic_cast<IPredictor*>(srcNode->node.get()) != nullptr))
               {
                  c = CategoryColors::ColorFor("Prediction");
               }
               Wire::Draw(link.id, link.srcPin, link.dstPin, ImColor(c.r, c.g, c.b, 1.0f));
            }
            continue;
         }

         const bool isColor = GraphNode::IsColorPin(link.dstPin);
         if (isColor)
         {
            if (gCableVisibilityMask & 0x1)
            {
               const CategoryColors::Color& c = CategoryColors::CableColorFor(CategoryColors::CableType::Palette);
               Wire::Draw(link.id, link.srcPin, link.dstPin, ImColor(c.r, c.g, c.b, 1.0f));
            }
            continue;
         }

         // Audio = blue, Note = green (docs/plans/audio/README.md's colour
         // scheme). Only ordinary input pins can be audio/note - param/colour
         // pins are already handled above.
         bool tinted = false;
         if (GraphNode::IsInputPin(link.dstPin))
         {
            GraphNode* dst = FindNodeByIndex(GraphNode::NodeIndexFromPin(link.dstPin));
            if (dst != nullptr)
            {
               const int slot = GraphNode::InputSlotFromPin(link.dstPin);
               if (dst->node->AudioInputSlot(slot) != nullptr)
               {
                  if (gCableVisibilityMask & 0x2)
                  {
                     const CategoryColors::Color& c = CategoryColors::CableColorFor(CategoryColors::CableType::Audio);
                     Wire::Draw(link.id, link.srcPin, link.dstPin, ImColor(c.r, c.g, c.b, 1.0f));
                  }
                  tinted = true;
               }
               else if (dst->node->NoteInputSlot(slot) != nullptr)
               {
                  if (gCableVisibilityMask & 0x2)
                  {
                     const CategoryColors::Color& c = CategoryColors::CableColorFor(CategoryColors::CableType::Note);
                     Wire::Draw(link.id, link.srcPin, link.dstPin, ImColor(c.r, c.g, c.b, 1.0f));
                  }
                  tinted = true;
               }
            }
         }
         if (!tinted)
         {
            if (gCableVisibilityMask & 0x1)
            {
               const CategoryColors::Color& c = CategoryColors::CableColorFor(CategoryColors::CableType::Stream);
               Wire::Draw(link.id, link.srcPin, link.dstPin, ImColor(c.r, c.g, c.b, 1.0f));
            }
         }
      }

      timerLinks.Stop();
      timerLinksGpu.Stop();

      // ---- handle new connections ----
      const CategoryColors::Color& defStreamCol = CategoryColors::CableColorFor(CategoryColors::CableType::Stream);
      if (ed::BeginCreate(ImColor(defStreamCol.r, defStreamCol.g, defStreamCol.b, 1.0f), 2.0f))
      {
         ed::PinId startPin, endPin;
         if (ed::QueryNewLink(&startPin, &endPin))
         {
            if (startPin && endPin)
            {
               int a = (int)startPin.Get();
               int b = (int)endPin.Get();

               // normalize so `a` is the output side
               if (!GraphNode::IsOutputPin(a))
                  std::swap(a, b);

               GraphNode* srcNode = FindNodeByIndex(GraphNode::NodeIndexFromPin(a));
               GraphNode* dstNode = FindNodeByIndex(GraphNode::NodeIndexFromPin(b));
               const bool differentNodes = GraphNode::NodeIndexFromPin(a) != GraphNode::NodeIndexFromPin(b);
               const int srcOutputIndex = GraphNode::OutputIndexFromPin(a);
                const bool srcIsModulator = srcNode != nullptr &&
                                           (dynamic_cast<IModulator*>(srcNode->node.get()) != nullptr ||
                                            ModulatorForOutput(srcNode->node.get(), srcOutputIndex) != nullptr);
                auto* srcPalette = srcNode ? dynamic_cast<IPaletteSource*>(srcNode->node.get()) : nullptr;
                auto* srcGeometry = srcNode ? dynamic_cast<IGeometrySource*>(srcNode->node.get()) : nullptr;
                if (srcGeometry != nullptr && !srcGeometry->IsGeometryOutputIndex(srcOutputIndex))
                   srcGeometry = nullptr;
                auto* srcCamera = srcNode ? dynamic_cast<CameraNode*>(srcNode->node.get()) : nullptr;
                auto* srcLight = srcNode ? dynamic_cast<LightNode*>(srcNode->node.get()) : nullptr;
                const bool srcIsEnvironment = srcNode != nullptr &&
                                              dynamic_cast<EnvironmentNode*>(srcNode->node.get()) != nullptr;
                auto* srcAudioSource = srcNode ? dynamic_cast<IAudioSource*>(srcNode->node.get()) : nullptr;
                const bool srcIsAudioNode = srcAudioSource != nullptr &&
                                            srcAudioSource->IsAudioOutputIndex(srcOutputIndex);
                const bool srcIsNoteSource = srcNode != nullptr &&
                                             dynamic_cast<INoteSource*>(srcNode->node.get()) != nullptr;
                const bool srcIsPredictor = srcNode != nullptr &&
                                            dynamic_cast<IPredictor*>(srcNode->node.get()) != nullptr;
                const bool srcIsShade = srcNode != nullptr && IsShadeSource(srcNode->node.get());

               bool valid = false;
               const char* rejectReason = nullptr;
               if (GraphNode::IsOutputPin(a) && srcNode != nullptr && dstNode != nullptr && differentNodes)
               {
                  // modulators patch into parameters and into Math's inputs;
                  // image nodes patch into image inputs
                  if (GraphNode::IsParamPin(b))
                  {
                     valid = srcIsModulator;
                     if (valid && IsKernelDrivenParam(dstNode->index, GraphNode::ParamIndexFromPin(b)))
                     {
                        valid = false;
                        rejectReason = T("Cannot modulate a parameter driven by a Field Graph kernel");
                     }
                     if (valid)
                     {
                        if (const char* why = PredictorBindRefusal(srcNode->node.get(), dstNode->index, GraphNode::ParamIndexFromPin(b)))
                        {
                           valid = false;
                           rejectReason = why;
                        }
                     }
                  }
                  else if (GraphNode::IsColorPin(b))
                     valid = srcPalette != nullptr;
                  else if (GraphNode::IsInputPin(b))
                  {
                     // The Predictive LFO / Macro refusal lives inside
                     // IsInputSlotCompatible now (it used to sit out here, where
                     // only this one path saw it); the wording for it is picked
                     // up by the reason chain below.
                     valid = IsInputSlotCompatible(dstNode, GraphNode::InputSlotFromPin(b),
                                                    srcIsModulator, srcPalette, srcGeometry, srcCamera,
                                                    srcLight, srcIsEnvironment,
                                                    srcIsAudioNode, srcIsNoteSource, srcIsPredictor, srcIsShade);
                     if (valid && srcIsAudioNode &&
                         WouldCreateAudioCycle(srcNode->node.get(), dstNode->node.get()))
                     {
                        valid = false;
                        rejectReason = T("Cannot connect: this would create an audio feedback loop");
                     }
                     if (valid && srcIsNoteSource &&
                         WouldCreateNoteCycle(srcNode->node.get(), dstNode->node.get()))
                     {
                        valid = false;
                        rejectReason = T("Cannot connect: this would create a note feedback loop");
                     }
                     if (valid && srcGeometry != nullptr &&
                         dstNode->node->GeometryInputSlot(GraphNode::InputSlotFromPin(b)) != nullptr &&
                         WouldCreateGeometryCycle(srcNode->node.get(), dstNode->node.get(),
                                                  GraphNode::InputSlotFromPin(b)))
                     {
                        valid = false;
                        rejectReason = T("Cannot connect: this would loop geometry - close it through Feedback 3D's loop pin");
                     }
                     if (valid && dstNode->node->ModulatorInputSlot(GraphNode::InputSlotFromPin(b)) != nullptr &&
                         WouldCreateModulatorCycle(srcNode->node.get(), dstNode->node.get()))
                     {
                        valid = false;
                        rejectReason = T("Cannot connect: this would create a modulator loop");
                     }
                     extern bool WouldCreateScene2DCycle(INode* src, INode* dst);
                     if (valid && WouldCreateScene2DCycle(srcNode->node.get(), dstNode->node.get()))
                     {
                        valid = false;
                        rejectReason = T("Cannot connect: this would feed a 2D Document back into itself");
                     }
                  }
               }

               // Why a refused drag was refused, surfaced as a tooltip below
               // (audio-node-ui-system §6a, extended across all 3D/image/signal pins).
               if (!valid && rejectReason == nullptr && dstNode != nullptr)
               {
                  // These two used to fall through the whole chain below and
                  // leave the cable red with no tooltip at all, which reads as
                  // a bug rather than a rule. ConnectNodes() has always had
                  // wording for the self-connection case; the UI now says it too.
                  if (!differentNodes)
                  {
                     rejectReason = T("A node can't be connected to itself");
                  }
                  else if (!GraphNode::IsOutputPin(a) || GraphNode::IsOutputPin(b))
                  {
                     rejectReason = T("Drag from an output pin on the right of a node to an input pin on the left of another");
                  }
                  else if (GraphNode::IsColorPin(b))
                  {
                     rejectReason = T("This color slot only accepts a Palette node");
                  }
                  else if (GraphNode::IsParamPin(b))
                  {
                     if (srcIsAudioNode || srcIsNoteSource)
                        rejectReason = T("Audio/note signals can't drive a parameter pin - only a modulator can");
                     else if (srcGeometry != nullptr || srcCamera != nullptr || srcLight != nullptr)
                        rejectReason = T("3D objects cannot drive a parameter pin - only a modulator can");
                     else if (!srcIsModulator)
                        rejectReason = T("Only modulator nodes (LFO, Envelope, Formula, etc.) can drive a parameter pin");
                  }
                  else if (srcIsPredictor && GraphNode::IsInputPin(b))
                  {
                     // Source-driven refusal: it applies to every slot on every
                     // node, so it is read before any of the destination-shaped
                     // messages in the branch below.
                     rejectReason = T("Predictive LFO / Macro can only drive a parameter, knob or slider - not another node");
                  }
                  else if (GraphNode::IsInputPin(b))
                  {
                     const int slot = GraphNode::InputSlotFromPin(b);
                     const bool dstWantsAudio = dstNode->node->AudioInputSlot(slot) != nullptr;
                     const bool dstWantsNote = dstNode->node->NoteInputSlot(slot) != nullptr;
                     auto* dstRenderNode = dynamic_cast<Render3DNode*>(dstNode->node.get());
                     auto* dstMaterialNode = dynamic_cast<MaterialNode*>(dstNode->node.get());
                     auto* dstDispNode = dynamic_cast<DisplacementNode*>(dstNode->node.get());
                     auto* dstSetColorNode = dynamic_cast<SetColorNode*>(dstNode->node.get());
                     auto* dstMappingNode = dynamic_cast<MappingNode*>(dstNode->node.get());

                     if (dstWantsAudio && !srcIsAudioNode)
                        rejectReason = srcIsModulator
                           ? T("A modulator can't drive an audio signal pin - only another audio source can")
                           : T("This pin only accepts an audio source");
                     else if (dstWantsNote && !srcIsNoteSource)
                        rejectReason = T("This pin only accepts a note source");
                     else if ((srcIsAudioNode || srcIsNoteSource) && !dstWantsAudio && !dstWantsNote)
                        rejectReason = T("Audio/note signals only connect to a matching audio/note pin");
                     else if (dstRenderNode != nullptr)
                     {
                        if (slot < Render3DNode::kSlots)
                        {
                           if (srcCamera != nullptr)
                              rejectReason = T("Camera connects to the Camera slot (slot 5), not geometry slots");
                           else if (srcLight != nullptr)
                              rejectReason = T("Light connects to the Light slots (slots 6-8), not geometry slots");
                           else if (srcIsEnvironment)
                              rejectReason = T("HDRI connects to the Environment slot (slot 9), not geometry slots");
                           else
                              rejectReason = T("Render 3D geometry slots only accept 3D geometry sources");
                        }
                        else if (slot == Render3DNode::kSlots)
                           rejectReason = T("This slot only accepts a Camera 3D node");
                        else if (slot == Render3DNode::kEnvSlot)
                           rejectReason = T("Environment slot only accepts an HDRI Environment node");
                        else
                           rejectReason = T("This slot only accepts a Light 3D node");
                     }
                     else if (dstMaterialNode != nullptr && slot >= 1 && slot <= kMapCount)
                     {
                        if (srcGeometry != nullptr)
                           rejectReason = T("Material map slots accept 2D images or textures, not 3D geometry");
                        else if (srcIsModulator)
                           rejectReason = T("Material map slots accept 2D images or textures, not modulators");
                        else
                           rejectReason = T("Material map slots accept 2D images or textures");
                     }
                     else if (dstDispNode != nullptr && slot == 1)
                     {
                        if (srcGeometry != nullptr)
                           rejectReason = T("Displacement height slot accepts a 2D image or texture map, not 3D geometry");
                        else
                           rejectReason = T("Displacement height slot accepts a 2D image or texture map");
                     }
                     else if (dstSetColorNode != nullptr && slot == 2)
                     {
                        rejectReason = T("Set Vertex Color palette slot only accepts a Palette node");
                     }
                     else if (dstSetColorNode != nullptr && slot == 1)
                     {
                        if (srcGeometry != nullptr)
                           rejectReason = T("Set Vertex Color texture slot accepts a 2D image or texture map, not 3D geometry");
                        else
                           rejectReason = T("Set Vertex Color texture slot accepts a 2D image or texture map");
                     }
                     else if (dstMappingNode != nullptr)
                     {
                        rejectReason = T("Mapping transforms 3D surface coordinates. Wire 3D geometry into Mapping, then into Material or Render 3D.");
                     }
                     else if (dstNode->node->GeometryInputSlot(slot) != nullptr)
                     {
                        if (srcCamera != nullptr || srcLight != nullptr)
                           rejectReason = T("Camera and Light nodes connect to Render 3D, not geometry operators");
                        else
                           rejectReason = T("This pin requires a 3D geometry source, not a 2D image");
                     }
                     else if (srcGeometry != nullptr || srcCamera != nullptr || srcLight != nullptr)
                     {
                        rejectReason = T("3D geometry cannot be connected directly to a 2D image node. Connect geometry into a Render 3D node first.");
                     }
                     else if (dynamic_cast<AudioAnalyzeNode*>(dstNode->node.get()) != nullptr)
                     {
                        rejectReason = T("Audio Analyze accepts any audio source - Audio In, Audio File, an effect, a Mixer");
                     }
                     else if (dstNode->node->ModulatorInputSlot(slot) != nullptr && dynamic_cast<ImageAnalyzeNode*>(dstNode->node.get()) == nullptr &&
                              dynamic_cast<TrackNodeBase*>(dstNode->node.get()) == nullptr)
                     {
                        rejectReason = T("This pin only accepts a modulator source");
                     }
                     else if (srcIsModulator)
                     {
                        rejectReason = T("Image inputs accept 2D image sources, not modulators");
                     }
                     else
                     {
                        rejectReason = T("Incompatible connection");
                     }
                  }
               }

               if (valid && ed::AcceptNewItem())
               {
                  PushUndoCheckpoint();
                  if (GraphNode::IsParamPin(b))
                  {
                     Modulation::Instance().Bind(dstNode->index,
                                                 GraphNode::ParamIndexFromPin(b),
                                                 srcNode->index,
                                                 GraphNode::OutputIndexFromPin(a));
                  }
                  else if (GraphNode::IsColorPin(b))
                  {
                     // Hand out a different swatch each time rather than the
                     // same one: dragging a palette onto a ramp's five stops in
                     // turn should lay the palette across the gradient, which
                     // is the whole point, not paint it a flat colour five
                     // times over.
                     PaletteBinding& palette = PaletteBinding::Instance();
                     const int used = palette.BindingCountFrom(srcNode->index, dstNode->index);
                     const int count = std::max(1, srcPalette->SwatchCount());
                     palette.Bind(dstNode->index, GraphNode::ColorIndexFromPin(b),
                                  srcNode->index, used % count);
                  }
                  else
                  {
                     WireInputSlot(*srcNode, *dstNode, GraphNode::InputSlotFromPin(b),
                                   GraphNode::OutputIndexFromPin(a));
                     const int wiredSlot = GraphNode::InputSlotFromPin(b);
                     if (srcIsAudioNode || srcIsNoteSource ||
                         dstNode->node->AudioInputSlot(wiredSlot) != nullptr ||
                         dstNode->node->NoteInputSlot(wiredSlot) != nullptr)
                        RebuildAudioTopology();
                  }
               }
               else if (!valid)
               {
                  ed::RejectNewItem(ImColor(tok::U32(tok::stage_links_ed_shade)), tok::stage_links_reject_new_stroke);
                  if (rejectReason != nullptr)
                  {
                     // Suspended: a tooltip submitted between ed::Begin and
                     // ed::End inherits the canvas transform and lands offset
                     // from the cursor by an amount that grows with zoom and
                     // pan (v3 §1a - same bug the knob tooltip had).
                     ed::Suspend();
                     Tip::Show("%s", rejectReason);
                     ed::Resume();
                  }
               }
            }
         }

         ed::PinId newNodePin;
         if (ed::QueryNewNode(&newNodePin) && ed::AcceptNewItem())
         {
            gLinkDragSourcePin = (int)newNodePin.Get();
            gLinkDragSuggestions.clear();
            if (GraphNode::IsOutputPin(gLinkDragSourcePin))
            {
               GraphNode* dragSrc = FindNodeByIndex(GraphNode::NodeIndexFromPin(gLinkDragSourcePin));
               if (dragSrc != nullptr)
                  gLinkDragSuggestions = RecommendedNodeTypesForOutput(
                     dragSrc, GraphNode::OutputIndexFromPin(gLinkDragSourcePin));
            }
            else
               gLinkDragSuggestions = RecommendedNodeTypesForPin(gLinkDragSourcePin);
            gSpawnPos = ed::ScreenToCanvas(ImGui::GetMousePos());
            searchBuf[0] = '\0';
            searchJustOpened = true;
            // Opening at the raw mouse/drop position (ImGui's default for a
            // plain OpenPopup) has no on-screen clamping, so a drop near the
            // canvas edge pins the popup flush against it and clips whatever
            // doesn't fit - especially bad here since the Suggested list can
            // be tall (many recommended node types) before any filtering.
            // Shift+N already avoids this by centering; do the same here
            // rather than trusting the drop point to have room around it.
            searchPopupCentered = true;
            ImGui::OpenPopup("search");
         }
      }
      ed::EndCreate();

      // ---- keyboard: delete + copy/paste ----
      typing = io.WantTextInput || gNavOwnsKeys;
      cmdOrCtrl = io.KeyCtrl || io.KeySuper;

      // Shift+Cmd+Z is the Mac convention for redo; Ctrl+Y also works for
      // anyone used to the Windows/Linux binding.
      // Over the Sample Studio's waveform, Cmd+Z undoes the Studio's own edits (SampleStudioPanel.cpp).
      if (!typing && !(gSampleStudioOpen && gSampleStudioClaimedKeys) && cmdOrCtrl && !io.KeyShift && Keymap::KeyPressed(Keymap::Act::Undo))
         Undo();
      if (!typing && !(gSampleStudioOpen && gSampleStudioClaimedKeys) && ((cmdOrCtrl && io.KeyShift && Keymap::KeyPressed(Keymap::Act::Redo)) ||
                      (io.KeyCtrl && Keymap::KeyPressed(Keymap::Act::RedoAlt))))
         Redo();

      // Cmd+A / Shift+A selects every node on the canvas. !gArrangeFocused: the
      // timeline has its own Cmd+A / Shift+A (select all clips) while it owns the
      // keyboard, same as its sibling shortcuts below.
      const bool doSelectAll = gRequestSelectAll ||
         (!typing && !gPerfMatrixFocused && !gArrangeFocused && (cmdOrCtrl || io.KeyShift) && Keymap::KeyPressed(Keymap::Act::SelectAll));
      gRequestSelectAll = false;
      if (doSelectAll)
      {
         ed::ClearSelection();
         for (GraphNode& gn : gNodes)
            ed::SelectNode(gn.NodeId(), true);
      }

      // ---- keyboard model (R571) ----
      // Click a node to make it the active node, then:
      //   Tab / Shift+Tab   walk that node's params in a loop (never other nodes)
      //   Left/Right (param focused) nudge the value; Alt = x10; digits type a value
      //   Arrows            move the selected nodes one grid step
      //   Shift+Arrows      select the neighbouring node in that direction
      //   Shift+Enter / Enter  zoom into the node / back out
      //   H help, B bypass, Cmd/Ctrl+U ungroup, F frame everything, W A S D pan
      // All gated like the other plain-key canvas shortcuts: never while a text
      // field, popup, the timeline or a hovered audio keyboard owns the keys.
      {
         const bool kbFree = !typing && !cmdOrCtrl && !gArrangeFocused && !gPerfMatrixFocused &&
                             gCommentEdit.target == nullptr && gTypedParam.empty() &&
                             !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);

         // The active node: exactly one node selected and nothing else.
         GraphNode* active = nullptr;
         {
            const int selObj = ed::GetSelectedObjectCount();
            if (selObj == 1)
            {
               ed::NodeId one;
               if (ed::GetSelectedNodes(&one, 1) == 1)
                  for (GraphNode& gn : gNodes)
                     if (gn.NodeId() == (int)one.Get())
                        active = &gn;
            }
         }
         if (gKbFocusNode >= 0 && (active == nullptr || active->index != gKbFocusNode))
         {
            gKbFocusNode = -1;
            gKbFocusParam = -1;
         }

         auto dirKey = [&](float& dx, float& dy) {
            dx = dy = 0.0f;
            if (Keymap::Left(true)) dx = -1.0f;
            else if (Keymap::Right(true)) dx = 1.0f;
            else if (Keymap::Up(true)) dy = -1.0f;
            else if (Keymap::Down(true)) dy = 1.0f;
            return dx != 0.0f || dy != 0.0f;
         };
         // One undo entry per burst of presses, like one entry per mouse drag.
         auto burstUndo = [&]() {
            static double lastTime = -10.0;   // ui-audit-ok: sentinel
            const double now = ImGui::GetTime();
            if (now - lastTime > tok::motion_s_undo_burst)
               PushUndoCheckpoint();
            lastTime = now;
         };

         gKbOwnTab = kbFree && active != nullptr;
         if (kbFree && !io.KeyAlt)
         {
            // ---- Tab: params of the active node, looped ----
            if (active != nullptr && Keymap::NextField(ImGuiInputFlags_Repeat, kKbTabOwner))
            {
               std::vector<int> mine;
               for (const KbParamEntry& e : gKbParams)
                  if (e.node == active->index)
                     mine.push_back(e.param);
               if (!mine.empty())
               {
                  const int n = static_cast<int>(mine.size());
                  int pos = -1;
                  for (int i = 0; i < n; ++i)
                     if (gKbFocusNode == active->index && mine[i] == gKbFocusParam) pos = i;
                  const int next = (pos < 0) ? (io.KeyShift ? n - 1 : 0) : ((pos + (io.KeyShift ? n - 1 : 1)) % n);
                  gKbFocusNode = active->index;
                  gKbFocusParam = mine[next];
               }
            }
            else if (Keymap::Cancel(false) && gKbFocusNode >= 0)
            {
               gKbFocusNode = -1;
               gKbFocusParam = -1;
            }

            float dx = 0.0f, dy = 0.0f;
            if (active != nullptr && dirKey(dx, dy))
            {
               if (io.KeyShift)
               {
                  // ---- Shift+arrow: neighbour node in that direction ----
                  const ImVec2 ap = ed::GetNodePosition(active->NodeId());
                  const ImVec2 as = ed::GetNodeSize(active->NodeId());
                  const ImVec2 from(ap.x + as.x * 0.5f, ap.y + as.y * 0.5f);
                  GraphNode* best = nullptr;
                  float bestScore = 1e30f;
                  for (GraphNode& gn : gNodes)
                  {
                     if (&gn == active) continue;
                     const ImVec2 p = ed::GetNodePosition(gn.NodeId());
                     const ImVec2 sz = ed::GetNodeSize(gn.NodeId());
                     const float cx = p.x + sz.x * 0.5f - from.x, cy = p.y + sz.y * 0.5f - from.y;
                     const float along = cx * dx + cy * dy;
                     const float across = std::fabs(cx * dy - cy * dx);
                     if (along <= 0.0f || across > along * 2.0f) continue; // outside a ~63 degree cone
                     const float score = along + across * 2.0f;
                     if (score < bestScore) { bestScore = score; best = &gn; }
                  }
                  if (best != nullptr)
                  {
                     ed::ClearSelection();
                     ed::SelectNode(best->NodeId(), false);
                     const ImVec2 bp = ed::CanvasToScreen(ed::GetNodePosition(best->NodeId()));
                     const bool onScreen = bp.x >= gGraphScreenTL.x && bp.y >= gGraphScreenTL.y &&
                                           bp.x <= gGraphScreenTL.x + gGraphScreenSize.x &&
                                           bp.y <= gGraphScreenTL.y + gGraphScreenSize.y;
                     if (!onScreen)
                        ed::NavigateToSelection(false, 0.2f);
                  }
               }
               else if (gKbFocusNode >= 0)
               {
                  // ---- arrows on a focused param: nudge its value ----
                  burstUndo();
                  gKbNudge = ((dx > 0.0f || dy < 0.0f) ? 1 : -1) * (io.KeyShift ? 1 : 1);
               }
               else
               {
                  // ---- arrows: move the node one grid step ----
                  burstUndo();
                  const float kStep = gGridSnap > 0.0f ? gGridSnap : 40.0f;
                  const int selCount = ed::GetSelectedObjectCount();
                  std::vector<ed::NodeId> selNodes(selCount);
                  const int nSel = ed::GetSelectedNodes(selNodes.data(), selCount);
                  auto snapStep = [&](float v, float dir) {
                     return dir > 0.0f ? (std::floor(v / kStep + 0.001f) + 1.0f) * kStep
                                       : (std::ceil(v / kStep - 0.001f) - 1.0f) * kStep;
                  };
                  std::set<int> selIdx;
                  for (int i = 0; i < nSel; ++i)
                     selIdx.insert((int)selNodes[i].Get());
                  for (int i = 0; i < nSel; ++i)
                  {
                     const ImVec2 p = ed::GetNodePosition(selNodes[i]);
                     const ImVec2 np(dx != 0.0f ? snapStep(p.x, dx) : p.x, dy != 0.0f ? snapStep(p.y, dy) : p.y);
                     ed::SetNodePosition(selNodes[i], np);
                     // A group box refits to its members every frame, so moving
                     // the box alone would snap straight back: carry the members
                     // (unless they are selected themselves and move on their own).
                     for (GraphNode& gn : gNodes)
                     {
                        GroupNode* grp = dynamic_cast<GroupNode*>(gn.node.get());
                        if (grp == nullptr || gn.NodeId() != (int)selNodes[i].Get())
                           continue;
                        const auto it = gGroupMembers.find(grp);
                        if (it == gGroupMembers.end())
                           break;
                        for (int memberIdx : it->second)
                        {
                           GraphNode* member = FindNodeByIndex(memberIdx);
                           if (member == nullptr || selIdx.count((int)member->NodeId()) != 0)
                              continue;
                           const ImVec2 mp = ed::GetNodePosition(member->NodeId());
                           ed::SetNodePosition(member->NodeId(), ImVec2(mp.x + (np.x - p.x), mp.y + (np.y - p.y)));
                        }
                        break;
                     }
                  }
               }
            }
            // Arrow keys on a focused param with Alt held: coarse nudge.
         }
         else if (kbFree && io.KeyAlt && gKbFocusNode >= 0 && !io.KeyShift)
         {
            float dx = 0.0f, dy = 0.0f;
            if (dirKey(dx, dy))
            {
               burstUndo();
               gKbNudge = ((dx > 0.0f || dy < 0.0f) ? tok::stage_links_kb_nudge : -10);
            }
         }

         // ---- Shift+Enter zooms into the node, Enter zooms back out ----
         if (kbFree && !io.KeyAlt)
         {
            const bool enter = Keymap::Confirm(false);
            if (enter && gKbZoomed)
            {
               gKbViewRestore = true;
               gKbZoomed = false;
            }
            else if (enter && io.KeyShift && active != nullptr)
            {
               gKbSavedScroll = ed::GetViewScroll();
               gKbSavedZoom = ed::GetViewZoom();
               ed::NavigateToSelection(true, 0.0f);
               gKbZoomed = true;
            }
         }

         // ---- H again closes the help popup (kbFree is off while any popup is open) ----
         if (gNodeHelpShown && !typing && !cmdOrCtrl && !io.KeyShift && !io.KeyAlt && Keymap::KeyPressed(Keymap::Act::NodeHelp))
            gCloseNodeHelp = true;
         gNodeHelpShown = false;

         // ---- single-key node commands ----
         const bool plain = kbFree && !io.KeyAlt && !io.KeyShift && !gComputerKeyboardHot;
         if (plain && active != nullptr && Keymap::KeyPressed(Keymap::Act::NodeHelp))
         {
            gHelpPopupNodeIndex = active->index;
            gOpenNodeHelpPopup = true;
         }
         if (plain && Keymap::KeyPressed(Keymap::Act::FitViewF))
            gRequestFitView = true;
         // Cmd/Ctrl+U ungroups (kbFree excludes Cmd/Ctrl, so it is gated on its own).
         if (!typing && !gArrangeFocused && cmdOrCtrl && !io.KeyShift && !io.KeyAlt && !gComputerKeyboardHot &&
             gKbFocusNode < 0 && Keymap::KeyPressed(Keymap::Act::UngroupU))
            gRequestUngroup = true;

         // ---- W A S D pan the canvas while held ----
         if (plain)
         {
            float px = (ImGui::IsKeyDown(ImGuiKey_D) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(ImGuiKey_A) ? 1.0f : 0.0f);
            float py = (ImGui::IsKeyDown(ImGuiKey_S) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(ImGuiKey_W) ? 1.0f : 0.0f);
            if (px != 0.0f || py != 0.0f)
            {
               const float perFrame = tok::motion_rate_edge_pan * io.DeltaTime / std::max(0.05f, ed::GetCurrentZoom());  // ui-audit-ok: sentinel (zoom floor guard)
               gKbPan = ImVec2(gKbPan.x + px * perFrame, gKbPan.y + py * perFrame);
               gKbZoomed = false; // the saved view no longer matches what is on screen
            }
         }

         // ---- + / - zoom the canvas (= and the keypad keys too), about the pointer ----
         // Not with Cmd/Ctrl (that is UI Scale), and not while a hovered Keyboard node uses - and = for its octave.
         // Hovering a knob and pressing - or = starts typing a value instead (kbFree is off once that opens).
         if (kbFree && !io.KeyAlt && !gComputerKeyboardHot)
         {
            if (Keymap::Pressed(Keymap::Act::ZoomIn, true) || Keymap::Pressed(Keymap::Act::ZoomInPlus, true) ||
                Keymap::Pressed(Keymap::Act::ZoomInPad, true))
               ++gKbZoomSteps;
            if (Keymap::Pressed(Keymap::Act::ZoomOut, true) || Keymap::Pressed(Keymap::Act::ZoomOutPad, true))
               --gKbZoomSteps;
            if (gKbZoomSteps != 0)
               gKbZoomed = false; // the saved view no longer matches what is on screen
         }

         // A canvas click puts the mouse back in charge of param focus.
         if (gKbFocusNode >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemActive())
         {
            gKbFocusNode = -1;
            gKbFocusParam = -1;
         }
         gKbParams.clear();
         gComputerKeyboardHot = false;
      }}
}
