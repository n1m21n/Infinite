// Collapsed groups: see GroupCollapse.h.
#include "app/graph/GroupCollapse.h"

#include <algorithm>
#include <sstream>
#include <vector>

#include "app/graph/GroupLibrary.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/components/AudioViz.h"
#include "audio/AudioEngine.h"
#include "audio/AudioNode.h"
#include "app/ui/design/components/ColourChip.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/ui/design/components/FormParts.h"
#include "app/ui/design/components/GlyphToggle.h"
#include "app/ui/design/components/Thumb.h"
#include "app/ui/design/Tokens.gen.h"
#include "app/ui/design/UiScope.h"
#include "app/ui/design/components/NodeCardParts.h"
#include "app/ui/design/UiInteract.h"

namespace app
{
namespace
{
   struct BoxPin
   {
      int pin = 0;
      std::string label;
      int order = 0;   // video, audio, then the rest
   };

   bool IsSink(INode* n)
   {
      return dynamic_cast<OutputNode*>(n) != nullptr || dynamic_cast<AudioOutputNode*>(n) != nullptr;
   }

   enum Stream { kVideo, kAudio, kOther };

   Stream StreamOf(INode* n, int output)
   {
      if (auto* audio = dynamic_cast<IAudioSource*>(n); audio != nullptr && audio->IsAudioOutputIndex(output))
         return kAudio;
      if (dynamic_cast<INoteSource*>(n) != nullptr || dynamic_cast<IModulator*>(n) != nullptr ||
          ModulatorForOutput(n, output) != nullptr)
         return kOther;
      if (auto* geo = dynamic_cast<IGeometrySource*>(n); geo != nullptr && geo->IsGeometryOutputIndex(output))
         return kOther;
      return n->GetOutputWidth() > 0 ? kVideo : kOther;
   }

   // A hand control node and how wide its widget is; nullptr/0 for anything else.
   struct Control
   {
      GraphNode* node = nullptr;
      float width = 0.0f;
   };

   float ControlWidth(INode* n)
   {
      if (dynamic_cast<MacroXYNode*>(n) != nullptr || dynamic_cast<MacroRadioSelectorNode*>(n) != nullptr ||
          dynamic_cast<MacroStepGateNode*>(n) != nullptr)
         return kMacroWideCell;
      if (dynamic_cast<MacroKnobNode*>(n) != nullptr || dynamic_cast<MacroSliderNode*>(n) != nullptr ||
          dynamic_cast<MacroBipolarKnobNode*>(n) != nullptr || dynamic_cast<MacroToggleNode*>(n) != nullptr ||
          dynamic_cast<MacroTriggerNode*>(n) != nullptr || dynamic_cast<MacroNumBoxNode*>(n) != nullptr)
         return kMacroCell;
      return 0.0f;
   }

   // The folded box's controls: the Macro nodes inside the group that drive something, in the order they sit on
   // the canvas (top to bottom, then left to right).
   std::vector<Control> CollectControls(const std::set<int>& members)
   {
      std::vector<Control> controls;
      for (int index : members)
      {
         GraphNode* m = FindNodeByIndex(index);
         const float width = m != nullptr ? ControlWidth(m->node.get()) : 0.0f;
         if (width <= 0.0f)
            continue;
         bool drives = false;
         for (const auto& link : Modulation::Instance().Links())
            drives = drives || link.second.nodeIndex == index;
         for (const LinkInfo& l : gLinks)
            drives = drives || GraphNode::NodeIndexFromPin(l.srcPin) == index;
         if (drives)
            controls.push_back({ m, width });
      }
      std::stable_sort(controls.begin(), controls.end(), [](const Control& a, const Control& b) {
         return a.node->liveY != b.node->liveY ? a.node->liveY < b.node->liveY : a.node->liveX < b.node->liveX;
      });
      return controls;
   }

   void DrawControl(GraphNode& m)
   {
      INode* n = m.node.get();
      // The member's own param ids, so what is mapped to the control (or drives it) stays attached.
      BeginNodeParams(m.index);
      ImGui::PushID(m.index);
      if (auto* knob = dynamic_cast<MacroKnobNode*>(n)) DrawMacroKnobBody(knob);
      else if (auto* slider = dynamic_cast<MacroSliderNode*>(n)) DrawMacroSliderBody(slider);
      else if (auto* bipolar = dynamic_cast<MacroBipolarKnobNode*>(n)) DrawMacroBipolarKnobBody(bipolar);
      else if (auto* xy = dynamic_cast<MacroXYNode*>(n)) DrawMacroXYBody(xy);
      else if (auto* toggle = dynamic_cast<MacroToggleNode*>(n)) DrawMacroToggleBody(toggle);
      else if (auto* trigger = dynamic_cast<MacroTriggerNode*>(n)) DrawMacroTriggerBody(trigger);
      else if (auto* num = dynamic_cast<MacroNumBoxNode*>(n)) DrawMacroNumBoxBody(num);
      else if (auto* radio = dynamic_cast<MacroRadioSelectorNode*>(n)) DrawMacroRadioSelectorBody(radio);
      else if (auto* gate = dynamic_cast<MacroStepGateNode*>(n)) DrawMacroStepGateBody(gate);
      ImGui::PopID();
   }

   // What the group sounds like, for a box that has no picture: the last second of the output pin's peaks.
   void DrawGroupWave(GroupNode* n, int pin, float width)
   {
      GraphNode* src = FindNodeByIndex(GraphNode::NodeIndexFromPin(pin));
      auto* audio = src != nullptr ? dynamic_cast<IAudioSource*>(src->node.get()) : nullptr;
      AudioNode* node = audio != nullptr ? audio->GetAudioNode() : nullptr;
      if (node == nullptr)
         return;
      MeterRing* ring = node->scopeRing.load(std::memory_order_acquire);
      if (ring == nullptr)
      {
         node->scopeOutput.store(audio->AudioOutputSlotForPin(GraphNode::OffsetFromPin(pin) - GraphNode::kOutputBase),
                                 std::memory_order_relaxed);
         ring = new MeterRing();
         node->scopeRing.store(ring, std::memory_order_release);
      }
      float fresh[64];
      for (int got = ring->Read(fresh, 64); got > 0; got = ring->Read(fresh, 64))
         for (int i = 0; i < got; i++)
         {
            n->wave[n->waveHead] = fresh[i];
            n->waveHead = (n->waveHead + 1) % GroupNode::kWaveColumns;
         }

      const bool running = AudioEngine::Instance().SampleRate() > 0.0;
      const float h = tok::preview_group_wave_h;
      // ui-content-begin: node visualizer: the signal picture (trace, spectrum, meter, grid)
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      const ImVec2 br(origin.x + width, origin.y + h);
      const AudioViz::Frame frame = AudioViz::Begin(origin, width, h);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const float mid = origin.y + h * 0.5f;
      AudioViz::MidLine(dl, origin.x, br.x, mid);
      const float column = width / GroupNode::kWaveColumns;
      if (running)
         for (int i = 0; i < GroupNode::kWaveColumns; i++)
         {
            // Square root, so a quiet pad still reads as sound.
            const float v = std::sqrt(std::min(1.0f, n->wave[(n->waveHead + i) % GroupNode::kWaveColumns]));
            const float x = origin.x + i * column + column * 0.5f;
            const float half = v * h * 0.5f;
            if (half > 0.0f)
               dl->AddLine(ImVec2(x, mid - half), ImVec2(x, mid + half), tok::Base(tok::col::accent), tok::preview_group_wave_stroke);
         }
      else
         AudioViz::IdleLabel(frame, T("audio off"));
      AudioViz::End(frame);
      // ui-content-end
      Ui::Claim(ImVec2(width, h));
   }

   // What the box shows: the pins where cables cross the group's edge, plus the finished picture and sound so
   // they can be cabled out of a collapsed group, plus the open inputs of the chain's first nodes.
   void CollectPins(const std::set<int>& members, const std::set<int>& onBox, std::vector<BoxPin>& inputs,
                    std::vector<BoxPin>& outputs)
   {
      std::set<int> inPins, outPins, fedMembers, feedsMember[2];
      auto inside = [&](int pin) { return members.count(GraphNode::NodeIndexFromPin(pin)) != 0; };
      for (const LinkInfo& l : gLinks)
      {
         const bool from = inside(l.srcPin), to = inside(l.dstPin);
         if (to && GraphNode::IsInputPin(l.dstPin))
         {
            fedMembers.insert(GraphNode::NodeIndexFromPin(l.dstPin));
            if (!from)
               inPins.insert(l.dstPin);
         }
         if (from && !to)
            outPins.insert(l.srcPin);
         if (from && to)
            if (GraphNode* src = FindNodeByIndex(GraphNode::NodeIndexFromPin(l.srcPin)))
               if (GraphNode* dst = FindNodeByIndex(GraphNode::NodeIndexFromPin(l.dstPin)); dst != nullptr && !IsSink(dst->node.get()))
               {
                  const Stream s = StreamOf(src->node.get(), GraphNode::OffsetFromPin(l.srcPin) - GraphNode::kOutputBase);
                  if (s != kOther)
                     feedsMember[s].insert(l.srcPin);
               }
      }

      // The finished stream: what an Output / Audio Out inside the group plays, else the last node of the chain.
      int finalPin[2] = { 0, 0 };
      for (const LinkInfo& l : gLinks)
         if (inside(l.srcPin) && inside(l.dstPin))
            if (GraphNode* dst = FindNodeByIndex(GraphNode::NodeIndexFromPin(l.dstPin)); dst != nullptr && IsSink(dst->node.get()))
               finalPin[dynamic_cast<OutputNode*>(dst->node.get()) != nullptr ? kVideo : kAudio] = l.srcPin;
      for (const GraphNode& gn : gNodes)
      {
         if (members.count(gn.index) == 0 || IsSink(gn.node.get()))
            continue;
         for (int o = 0; o < gn.node->OutputCount(); o++)
         {
            const Stream s = StreamOf(gn.node.get(), o);
            const int pin = gn.OutputPinId(o);
            if (s == kOther || feedsMember[s].count(pin) != 0)
               continue;
            bool sinkFed = false;
            for (const LinkInfo& l : gLinks)
               if (l.srcPin == pin && inside(l.dstPin))
                  sinkFed = true;
            if (!sinkFed && finalPin[s] == 0)
               finalPin[s] = pin;
         }
      }
      for (int s = 0; s < 2; s++)
      {
         bool crossing = false;
         for (int pin : outPins)
            if (GraphNode* src = FindNodeByIndex(GraphNode::NodeIndexFromPin(pin)))
               crossing = crossing || StreamOf(src->node.get(), GraphNode::OffsetFromPin(pin) - GraphNode::kOutputBase) == s;
         if (!crossing && finalPin[s] != 0)
            outPins.insert(finalPin[s]);
      }

      int count[3] = { 0, 0, 0 };
      for (int pin : outPins)
      {
         GraphNode* src = FindNodeByIndex(GraphNode::NodeIndexFromPin(pin));
         if (src == nullptr)
            continue;
         const int output = GraphNode::OffsetFromPin(pin) - GraphNode::kOutputBase;
         const Stream s = StreamOf(src->node.get(), output);
         BoxPin p;
         p.pin = pin;
         p.order = (int)s;
         if (s == kOther)
            p.label = NodeTitle(*src) + (src->node->OutputCount() > 1 ? std::string(" ") + src->node->OutputLabel(output) : std::string());
         else
         {
            p.label = s == kVideo ? T("video") : T("audio");
            if (count[s] > 0)
               p.label += " " + std::to_string(count[s] + 1);
         }
         count[s]++;
         outputs.push_back(p);
      }
      std::stable_sort(outputs.begin(), outputs.end(), [](const BoxPin& a, const BoxPin& b) { return a.order < b.order; });

      // Open inputs of the first node of a chain, so a spawned effect group can be fed without expanding it.
      for (const GraphNode& gn : gNodes)
         if (members.count(gn.index) != 0 && fedMembers.count(gn.index) == 0 && !IsSink(gn.node.get()) &&
             InputCountFor(gn) > 0)
            inPins.insert(gn.InputPinId(0));
      for (int pin : inPins)
      {
         GraphNode* dst = FindNodeByIndex(GraphNode::NodeIndexFromPin(pin));
         if (dst == nullptr)
            continue;
         const char* named = dst->node->InputLabel(GraphNode::InputSlotFromPin(pin));
         inputs.push_back({ pin, NodeTitle(*dst) + " " + (named != nullptr ? named : "in"), 0 });
      }
      // Modulation and colour cables coming in from outside land on the box too.
      for (const auto& link : Modulation::Instance().Links())
      {
         GraphNode* dst = FindNodeByIndex(link.first.first);
         if (dst == nullptr || members.count(link.first.first) == 0 || members.count(link.second.nodeIndex) != 0)
            continue;
         if (onBox.count(link.first.first) != 0)
            continue;   // a shown control carries its own pin
         const ParamRef* ref = Modulation::Instance().KnownParam(link.first.first, link.first.second);
         inputs.push_back({ dst->ParamPinId(link.first.second),
                            NodeTitle(*dst) + " " + (ref != nullptr && !ref->name.empty() ? ref->name : std::string("mod")), 1 });
      }
      for (const auto& link : PaletteBinding::Instance().Links())
      {
         GraphNode* dst = FindNodeByIndex(link.first.first);
         if (dst != nullptr && members.count(link.first.first) != 0 && members.count(link.second.nodeIndex) == 0)
            inputs.push_back({ dst->ColorPinId(link.first.second), NodeTitle(*dst) + " " + T("colour"), 1 });
      }
   }

   bool MemberBounds(const std::set<int>& members, ImVec2& lo, ImVec2& hi)
   {
      bool any = false;
      for (int index : members)
         if (GraphNode* m = FindNodeByIndex(index))
         {
            const ImVec2 p = ed::GetNodePosition(m->NodeId());
            const ImVec2 s = ed::GetNodeSize(m->NodeId());
            lo = any ? ImVec2(std::min(lo.x, p.x), std::min(lo.y, p.y)) : p;
            hi = any ? ImVec2(std::max(hi.x, p.x + s.x), std::max(hi.y, p.y + s.y)) : ImVec2(p.x + s.x, p.y + s.y);
            any = true;
         }
      return any;
   }
}

void GroupCollapseRefresh()
{
   for (GraphNode& gn : gNodes)
      gn.hiddenByGroup = false;
   for (auto& entry : gGroupMembers)
      if (entry.first->collapsed && IndexOfGroupNode(entry.first) >= 0)
         for (int index : entry.second)
            if (GraphNode* m = FindNodeByIndex(index))
               m->hiddenByGroup = true;
}

void SyncGroupMembersText()
{
   for (GraphNode& gn : gNodes)
      if (auto* g = dynamic_cast<GroupNode*>(gn.node.get()))
      {
         g->membersText.clear();
         if (!g->collapsed)
            continue;
         for (int index : gGroupMembers[g])
            g->membersText += (g->membersText.empty() ? "" : ",") + std::to_string(index);
      }
}

void RestoreGroupMembers(const std::map<int, int>& remap, const std::set<int>* only)
{
   for (GraphNode& gn : gNodes)
   {
      auto* g = dynamic_cast<GroupNode*>(gn.node.get());
      if (g == nullptr || g->membersText.empty() || (only != nullptr && only->count(gn.index) == 0))
         continue;
      std::set<int> members;
      std::istringstream in(g->membersText);
      std::string item;
      while (std::getline(in, item, ','))
      {
         const auto found = remap.find(std::atoi(item.c_str()));
         if (found != remap.end() && FindNodeByIndex(found->second) != nullptr)
            members.insert(found->second);
      }
      gGroupMembers[g] = members;
   }
   GroupCollapseRefresh();
}

void SetGroupCollapsed(GraphNode& gn, GroupNode* n, bool collapsed)
{
   const std::set<int> members = gGroupMembers[n];
   if (n->collapsed == collapsed || (collapsed && members.empty()))
      return;
   PushUndoCheckpoint(collapsed ? "Collapse group" : "Expand group");
   const ImVec2 at = ed::GetNodePosition(gn.NodeId());
   ImVec2 lo, hi;
   if (!MemberBounds(members, lo, hi))
      return;
   if (collapsed)
   {
      n->offsetX = at.x - lo.x;
      n->offsetY = at.y - lo.y;
   }
   else
   {
      // The box may have been moved while closed: the members follow it.
      const ImVec2 d(at.x - n->offsetX - lo.x, at.y - n->offsetY - lo.y);
      for (int index : members)
         if (GraphNode* m = FindNodeByIndex(index))
         {
            const ImVec2 p = ed::GetNodePosition(m->NodeId());
            ed::SetNodePosition(m->NodeId(), ImVec2(p.x + d.x, p.y + d.y));
            m->spawnX = m->liveX = p.x + d.x;
            m->spawnY = m->liveY = p.y + d.y;
         }
      // Nodes that happen to sit where the group opens are not pulled into it.
      for (GraphNode& other : gNodes)
         if (other.index != gn.index && members.count(other.index) == 0 && GroupOwning(other.index) == nullptr)
         {
            const ImVec2 p = ed::GetNodePosition(other.NodeId());
            other.noGroupAdoptUntilMoved = true;
            other.spawnX = p.x;
            other.spawnY = p.y;
         }
      ed::SetGroupSize(gn.NodeId(), ImVec2(n->width, n->height));
   }
   n->collapsed = collapsed;
   gPatchDirty = true;
   GroupCollapseRefresh();
}

namespace
{
   std::vector<int> SelectedGroupIndices()
   {
      std::vector<ed::NodeId> ids((size_t)std::max(1, ed::GetSelectedObjectCount()));
      const int got = ed::GetSelectedNodes(ids.data(), (int)ids.size());
      std::vector<int> out;
      for (int i = 0; i < got; i++)
         if (GraphNode* gn = FindNodeByIndex((int)ids[(size_t)i].Get() / GraphNode::kStride))
            if (dynamic_cast<GroupNode*>(gn->node.get()) != nullptr)
               out.push_back(gn->index);
      return out;
   }
}

SelectedFold SelectedGroupsFold()
{
   // Any open group with something in it: fold them all. Otherwise open the folded ones.
   SelectedFold what = SelectedFold::None;
   for (int index : SelectedGroupIndices())
      if (auto* g = dynamic_cast<GroupNode*>(FindNodeByIndex(index)->node.get()))
      {
         if (!g->collapsed && !gGroupMembers[g].empty())
            return SelectedFold::Collapse;
         if (g->collapsed)
            what = SelectedFold::Expand;
      }
   return what;
}

void FoldSelectedGroups()
{
   const SelectedFold what = SelectedGroupsFold();
   if (what == SelectedFold::None)
      return;
   const bool collapse = what == SelectedFold::Collapse;
   PushUndoCheckpoint(collapse ? "Collapse group" : "Expand group");
   const bool was = gSuppressUndoCheckpoints;
   gSuppressUndoCheckpoints = true;
   for (int index : SelectedGroupIndices())
      if (GraphNode* gn = FindNodeByIndex(index))
         if (auto* g = dynamic_cast<GroupNode*>(gn->node.get()))
            SetGroupCollapsed(*gn, g, collapse);
   gSuppressUndoCheckpoints = was;
}

void DrawCollapsedGroupNode(GraphNode& gn, GroupNode* n)
{
   const std::set<int>& members = gGroupMembers[n];
   const std::vector<Control> controls = CollectControls(members);
   std::set<int> onBox;
   float cell = 0.0f;
   for (const Control& c : controls)
   {
      onBox.insert(c.node->index);
      cell = std::max(cell, c.width);
   }
   const int columns = controls.size() > (size_t)tok::preview_group_controls_one_column ? 2 : 1;
   std::vector<BoxPin> inputs, outputs;
   CollectPins(members, onBox, inputs, outputs);

   const CategoryColors::UiTheme& t = CategoryColors::CurrentUiTheme();
   const float dim = n->on ? 1.0f : tok::node_dimmed_alpha;
   NodeCardParts::PushFoldedCard(ImColor(t.panelBg.r, t.panelBg.g, t.panelBg.b, CategoryColors::GetNodeOpacity()),
                                 ImColor(n->color[0], n->color[1], n->color[2], dim), tok::node_border_w_live_issue);
   ed::BeginNode(gn.NodeId());
   gInsideNodeCanvas = true;
   ImGui::PushID(gn.index);
   const float gap = tok::space_2;
   const float controlsW = columns * cell + (columns - 1) * gap;
   const float width = std::max({ kPreviewSize, tok::preview_group_node_min, controlsW });
   // An empty claim that puts the next item in the middle of the card.
   auto centre = [&](float w) {
      if (w < width)
      {
         Ui::Claim(ImVec2((width - w) * 0.5f, 0.0f));
         Ui::SameRow(Ui::Space::None);
      }
   };
   const float left = ImGui::GetCursorPosX();

   for (const BoxPin& p : inputs)
   {
      DrawPin(p.pin, ed::PinKind::Input, p.label.c_str(), false, true);
      if (GraphNode::IsParamPin(p.pin))
         gDrawnParamPins.insert(p.pin);
   }

   if (GlyphToggle::Draw("##grouppower", IconsInfinite::Power, IconsInfinite::PowerFill, n->on, tok::preview_grouppower_cap_y, true))
      n->on = !n->on;
   if (ImGui::IsItemHovered())
      HelpTip("%s", n->on ? T("Turn the group off: its nodes stop cooking and go silent") : T("Turn the group on"));
   FormParts::Inline();
   if (GlyphToggle::Draw("##groupexpand", IconsInfinite::Expand, IconsInfinite::Expand, false))
      SetGroupCollapsed(gn, n, false);
   if (ImGui::IsItemHovered())
      HelpTip("%s", T("Expand the group: show its nodes again"));
   FormParts::Inline();
   if (ColourChip::Draw("##groupcolor", n->color, ImVec2(tok::preview_group_node_color_button_w, tok::preview_group_node_color_button_h)))
   {
      gColor.target = n->color;
      gColor.owner = n;
      gColor.label = "colour";
      gColor.justOpened = true;
   }
   Ui::SameRow();
   DrawGroupName(n, width - (ImGui::GetCursorPosX() - left));
   ImGui::TextDisabled(members.size() == 1 ? T("%d node") : T("%d nodes"), (int)members.size());

   // The finished picture, live; a group that only makes sound shows its waveform instead.
   bool pictured = false;
   for (const BoxPin& p : outputs)
   {
      GraphNode* src = p.order == kVideo ? FindNodeByIndex(GraphNode::NodeIndexFromPin(p.pin)) : nullptr;
      if (src != nullptr)
      {
         centre(kPreviewSize);
         DrawPreview(src->node.get());
         pictured = true;
         break;
      }
   }
   if (!pictured)
      for (const BoxPin& p : outputs)
         if (p.order == kAudio)
         {
            DrawGroupWave(n, p.pin, width);
            break;
         }

   for (size_t i = 0; i < controls.size(); i++)
   {
      if (i % columns != 0)
         Ui::SameRow(Ui::Space::S2);
      else
      {
         Ui::Spacer(Ui::Space::S2);
         centre(controlsW);
      }
      ImGui::BeginGroup();
      Ui::Claim(ImVec2(cell, 0.0f));
      DrawControl(*controls[i].node);
      ImGui::EndGroup();
   }
   BeginNodeParams(gn.index);
   Ui::Claim(ImVec2(width, 0.0f));

   for (const BoxPin& p : outputs)
   {
      const float w = kPinHit + tok::space_1 + ImGui::CalcTextSize(p.label.c_str()).x;
      // Right-aligned on the card: an empty claim takes up the space to the left of the pin.
      Ui::Claim(ImVec2(std::max(0.0f, width - w), 0.0f));
      Ui::SameRow(Ui::Space::None);
      DrawPin(p.pin, ed::PinKind::Output, p.label.c_str(), true, true);
   }
   ImGui::PopID();
   ed::EndNode();
   gInsideNodeCanvas = false;
   NodeCardParts::PopFoldedCard();
   n->headerH = ImGui::GetStyle().ItemSpacing.y;
}
}
