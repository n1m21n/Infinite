// Split out of main(): see docs/plans/main-split/README.md (Block C)
#include "app/graph/GroupCollapse.h"
#include "app/graph/GroupLibrary.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/ui/design/components/MenuParts.h"
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/UiInteract.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiScope.h"
#include "app/ui/design/Keymap.h"
#include "app/frame/FrameCtx.h"
#include "app/panels/FieldPatcherPanel.h"
#include "app/ui/design/components/Surface.h"
#include "core/CliSetup.h"
#include "nodes/AudioNodes.h"
#include "nodes/DrumSequencerNode.h"
#include "core/FactoryPresets.h"
#include "arrange/MidiImport.h"

namespace app
{
namespace
{
   // MIDI File -> Piano Roll (docs/plans/piano-roll/README.md §10): the file
   // becomes a MIDI page linked to a fresh Piano Roll node in the old node's
   // place, with the node's note cables moved over. The file node goes.
   void OpenInPianoRoll(GraphNode* gn, MidiFileNode* mf)
   {
      const MidiFile::Song* song = mf->GetSong();
      if (song == nullptr || song->events.empty())
         return;
      const int oldIndex = gn->index;
      INode* oldNode = gn->node.get();
      const ImVec2 pos = ed::GetNodePosition(gn->NodeId());
      struct Out { int dst, slot; };
      std::vector<Out> outs;
      for (const auto& other : gNodes)
         for (int slot = 0; slot < kMaxNoteSlots; slot++)
         {
            NoteCable* cable = other.node->NoteInputSlot(slot);
            if (cable && cable->IsConnected() && cable->GetSource() == oldNode)
               outs.push_back({ other.index, slot });
         }
      std::string name = mf->path.substr(mf->path.find_last_of("/\\") + 1);
      name = name.substr(0, name.find_last_of('.'));

      PushUndoCheckpoint("Open in Piano Roll");
      GraphNode* fresh = SpawnNode("Piano Roll", "Notes", pos.x, pos.y);
      auto* pr = fresh ? dynamic_cast<PianoRollNode*>(fresh->node.get()) : nullptr;
      if (pr == nullptr)
         return;
      pr->transpose = mf->transpose;
      pr->velocity = mf->velocity;
      pr->useGlobalScale = mf->useGlobalScale;
      const int freshIndex = fresh->index;
      const uint64_t freshUid = fresh->uid;
      const bool loop = mf->loop;
      // The patch checkpoint above covers the lane too: no second undo entry.
      const uint64_t lane = Arrange::AddLane(gArrange, Arrange::kLaneMidi);
      for (Arrange::Lane& l : gArrange.lanes)
         if (l.id == lane && !name.empty())
            l.name = name;
      Arrange::ImportSong(gArrange, lane, *song, 0, loop);
      Arrange::LinkLane(gArrange, lane, freshUid);
      ArrangeCommitEdit();
      for (const Out& o : outs)
      {
         std::string err;
         ConnectNodes(freshIndex, 0, o.dst, o.slot, err);
      }
      RemoveNodeByIndex(oldIndex);
      gPatchDirty = true;
      PianoRollOpenPage(lane);
   }
}

// Self-test: opens the node menu on this node with Add to 3D View clicked.
int gView3DTestMenuNode = -1;
bool gShotNodeMenu = false;

void DrawPopupsA(FrameCtx& fc)
{
   ImGuiIO& io = ImGui::GetIO();
   auto& window = fc.window;
   auto& searchBuf = fc.searchBuf;
   auto& searchJustOpened = fc.searchJustOpened;
   int pianoRollFrom = -1;
   // Run after the menu: the first add spawns the 3D View node, which can move
   // gNodes while gn is still in use.
   int view3DAddFrom = -1;
   int view2DAddFrom = -1;
   // "Add to >": every node variant shows the same four places, greyed where this node can't go (one menu per
   // thing: a row never comes and goes with the node type).
   auto addToMenu = [&](const GraphNode& gn)
   {
      if (gView3DTestMenuNode >= 0 && View3DCanAdd(gn)) // self-test: the 3D row without opening the submenu
         view3DAddFrom = gn.index;
      if (!MenuParts::SubMenu(L("Add to")))
         return;
      const bool vid = IsNodeVideoCompatible(gn), aud = IsNodeAudioCompatible(gn);
      if (vid && aud)
      {
         // Picture and sound from one node (Video Source): the user picks the lane; the audio clip reads its
         // audio output.
         if (MenuParts::SubMenu(L("Timeline")))
         {
            if (MenuParts::Item(L("Video")))
               AddNodeToArrangeTimeline(gn.index, Arrange::kLaneVideo);
            if (MenuParts::Item(L("Audio")))
               AddNodeToArrangeTimeline(gn.index, Arrange::kLaneAudio);
            MenuParts::EndMenu();
         }
         if (MenuParts::SubMenu(L("Session")))
         {
            if (MenuParts::Item(L("Video")))
               AddNodeToArrangeSession(gn.index, Arrange::kLaneVideo);
            if (MenuParts::Item(L("Audio")))
               AddNodeToArrangeSession(gn.index, Arrange::kLaneAudio);
            MenuParts::EndMenu();
         }
      }
      else
      {
         if (MenuParts::Item(L("Timeline"), nullptr, false, vid || aud))
            AddNodeToArrangeTimeline(gn.index);
         if (MenuParts::Item(L("Session"), nullptr, false, vid || aud))
            AddNodeToArrangeSession(gn.index);
      }
      MenuParts::Separator();
      if (MenuParts::Item(L("3D View"), nullptr, false, View3DCanAdd(gn)))
         view3DAddFrom = gn.index;
      if (MenuParts::Item(L("2D View"), nullptr, false, View2DCanAdd(gn)))
         view2DAddFrom = gn.index;
      MenuParts::EndMenu();
   };

      ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(tok::stage_popups_a_window_w_md, ImMax(tok::stage_popups_a_max_min, ImGui::GetMainViewport()->Size.y - tok::stage_popups_a_span))); // popups: capped width, scroll past the window
      if (gShotNodeMenu)  // review shots: a fixed spot, not wherever the mouse happens to be
         ImGui::SetNextWindowPos(ImVec2(ImGui::GetMainViewport()->Pos.x + tok::stage_popups_a_window_x, ImGui::GetMainViewport()->Pos.y + tok::stage_popups_a_window_x));
      if (MenuParts::BeginPopup("##nodecontext"))
      {
         GraphNode* gn = FindNodeByIndex(gContextMenuNodeIndex);
         if (gn == nullptr)
         {
            ImGui::CloseCurrentPopup();
         }
         else if (auto* g = dynamic_cast<GroupNode*>(gn->node.get()))
         {
            if (MenuParts::Item(L("Rename"), Keymap::Text(Keymap::Act::Rename)))
            {
               PushUndoCheckpoint();
               g->renaming = true;
               g->renameJustStarted = true;
            }
            if (MenuParts::Item(L("Cut"), Keymap::Text(Keymap::Act::Cut)))
            {
               if (!ed::IsNodeSelected(gn->NodeId()))
               {
                  ed::ClearSelection();
                  ed::SelectNode(gn->NodeId());
               }
               gRequestCut = true;
            }
            // Copy: the Edit menu's command on this node (or the selection it is part of).
            if (MenuParts::Item(L("Copy"), Keymap::Text(Keymap::Act::Copy)))
            {
               if (!ed::IsNodeSelected(gn->NodeId()))
               {
                  ed::ClearSelection();
                  ed::SelectNode(gn->NodeId());
               }
               gRequestCopy = true;
            }
            if (MenuParts::Item(L("Duplicate"), MODKEY "+D"))
            {
               if (!ed::IsNodeSelected(gn->NodeId()))
               {
                  ed::ClearSelection();
                  ed::SelectNode(gn->NodeId());
               }
               gRequestDuplicate = true;
            }
            if (MenuParts::Item(g->collapsed ? L("Expand Group") : L("Collapse Group"), Keymap::Text(Keymap::Act::FoldGroup), false,
                                g->collapsed || !gGroupMembers[g].empty()))
               SetGroupCollapsed(*gn, g, !g->collapsed);
            if (MenuParts::Item(L("Save Group..."), nullptr, false, !gGroupMembers[g].empty()))
               OpenSaveGroupDialog(gn->index);
            if (MenuParts::Item(L("Saved Groups...")))
               OpenSavedGroupsDialog();
            MenuParts::Separator();
            if (MenuParts::Item(g->on ? L("Turn Group Off") : L("Turn Group On")))
               g->on = !g->on;
            if (MenuParts::Item(L("Ungroup"), Keymap::Text(Keymap::Act::Ungroup)))
            {
               ed::ClearSelection();
               ed::SelectNode(gn->NodeId());
               gRequestUngroup = true;
            }
            addToMenu(*gn);
            MenuParts::Separator();
            if (MenuParts::DangerItem(L("Delete Group"), "Backspace"))
            {
               if (!ed::IsNodeSelected(gn->NodeId()))
               {
                  ed::ClearSelection();
                  ed::SelectNode(gn->NodeId());
               }
               gRequestDelete = true;
            }
         }
         else if (auto* c = dynamic_cast<CommentNode*>(gn->node.get()))
         {
            if (MenuParts::Item(L("Edit Note")))
            {
               PushUndoCheckpoint();
               gCommentEdit.target = c;
               gCommentEdit.justOpened = true;
            }
            if (MenuParts::Item(L("Cut"), Keymap::Text(Keymap::Act::Cut)))
            {
               if (!ed::IsNodeSelected(gn->NodeId()))
               {
                  ed::ClearSelection();
                  ed::SelectNode(gn->NodeId());
               }
               gRequestCut = true;
            }
            // Copy: the Edit menu's command on this node (or the selection it is part of).
            if (MenuParts::Item(L("Copy"), Keymap::Text(Keymap::Act::Copy)))
            {
               if (!ed::IsNodeSelected(gn->NodeId()))
               {
                  ed::ClearSelection();
                  ed::SelectNode(gn->NodeId());
               }
               gRequestCopy = true;
            }
            if (MenuParts::Item(L("Duplicate"), MODKEY "+D"))
            {
               if (!ed::IsNodeSelected(gn->NodeId()))
               {
                  ed::ClearSelection();
                  ed::SelectNode(gn->NodeId());
               }
               gRequestDuplicate = true;
            }
            if (MenuParts::SubMenu(L("Font Size")))
            {
               const char* sizeLabels[] = { "Small", "Normal", "Large", "Extra Large" };
               for (int sIdx = 0; sIdx < 4; sIdx++)
               {
                  const bool selected = (c->fontSize == sIdx);
                  if (MenuParts::Item(sizeLabels[sIdx], nullptr, selected))
                  {
                     PushUndoCheckpoint();
                     c->fontSize = sIdx;
                     gPatchDirty = true;
                  }
               }
               MenuParts::EndMenu();
            }
            if (MenuParts::Item(L("Change Colour...")))
            {
               gColor.target = c->color;
               gColor.owner = c;
               gColor.label = "colour";
               gColor.justOpened = true;
            }
            addToMenu(*gn);
            {
               GroupNode* owner = GroupOwning(gn->index); // greyed when no group owns the node
               if (MenuParts::Item(L("Group"), Keymap::Text(Keymap::Act::Group), false, owner == nullptr))
               {
                  if (!ed::IsNodeSelected(gn->NodeId()))
                  {
                     ed::ClearSelection();
                     ed::SelectNode(gn->NodeId());
                  }
                  gRequestGroup = true;
               }
               if (MenuParts::Item(L("Ungroup"), nullptr, false, owner != nullptr))
               {
                  PushUndoCheckpoint();
                  gGroupMembers[owner].erase(gn->index);
                  if (int ownerIndex = IndexOfGroupNode(owner); ownerIndex >= 0)
                  {
                     if (GraphNode* ownerGn = FindNodeByIndex(ownerIndex))
                     {
                        const ImVec2 gp = ed::GetNodePosition(ownerGn->NodeId());
                        const ImVec2 gs = ed::GetNodeSize(ownerGn->NodeId());
                        const ImVec2 mp = ed::GetNodePosition(gn->NodeId());
                        ed::SetNodePosition(gn->NodeId(), ImVec2(mp.x, gp.y + gs.y + tok::stage_popups_a_span));
                     }
                  }
               }
            }
            MenuParts::Separator();
            if (MenuParts::DangerItem(L("Delete Note"), "Backspace"))
            {
               if (!ed::IsNodeSelected(gn->NodeId()))
               {
                  ed::ClearSelection();
                  ed::SelectNode(gn->NodeId());
               }
               gRequestDelete = true;
            }
         }
         else
         {
            // Primary Actions
            if (MenuParts::Item(L("Cut"), Keymap::Text(Keymap::Act::Cut)))
            {
               if (!ed::IsNodeSelected(gn->NodeId()))
               {
                  ed::ClearSelection();
                  ed::SelectNode(gn->NodeId());
               }
               gRequestCut = true;
            }
            // Copy: the Edit menu's command on this node (or the selection it is part of).
            if (MenuParts::Item(L("Copy"), Keymap::Text(Keymap::Act::Copy)))
            {
               if (!ed::IsNodeSelected(gn->NodeId()))
               {
                  ed::ClearSelection();
                  ed::SelectNode(gn->NodeId());
               }
               gRequestCopy = true;
            }
            if (MenuParts::Item(L("Duplicate"), MODKEY "+D"))
            {
               if (!ed::IsNodeSelected(gn->NodeId()))
               {
                  ed::ClearSelection();
                  ed::SelectNode(gn->NodeId());
               }
               gRequestDuplicate = true;
            }
            const char* bypassLabel = gn->node->bypassed ? "Enable Node" : "Bypass Node";
            if (MenuParts::Item(bypassLabel, "B"))
            {
               PushUndoCheckpoint();
               gn->node->bypassed = !gn->node->bypassed;
               if (dynamic_cast<IAudioSource*>(gn->node.get()) != nullptr ||
                   dynamic_cast<INoteSource*>(gn->node.get()) != nullptr)
               {
                  RebuildAudioTopology();
               }
            }
            const std::vector<FactoryPresets::Preset>* presets = FactoryPresets::For(gn->typeName);
            if (MenuParts::SubMenu(L("Presets"), presets != nullptr)) // a disabled submenu never opens: presets is set
            {
               for (int pi = 0; pi < (int)presets->size(); pi++)
                  if (MenuParts::Item((*presets)[(size_t)pi].name.c_str()))
                  {
                     PushUndoCheckpoint("Preset");
                     FactoryPresets::Apply(gn->node.get(), gn->typeName, pi);
                     gPatchDirty = true;
                  }
               MenuParts::EndMenu();
            }
            addToMenu(*gn);

            // View >: what this node shows on the canvas and the panels it opens in, the same rows for every node,
            // greyed where the node has no such view.
            if (MenuParts::SubMenu(L("View")))
            {
               const bool body = IsAudioBodyNode(gn->node.get());
               if (MenuParts::Item(L("Show params"), nullptr, !body && gn->showParams, !body))
                  gn->showParams = !gn->showParams;
               const bool geo = dynamic_cast<IGeometrySource*>(gn->node.get()) != nullptr;
               if (MenuParts::Item(L("Show viewport"), nullptr, geo && gn->showMiniViewport, geo))
                  gn->showMiniViewport = !gn->showMiniViewport;
               MenuParts::Separator();
               auto* mf = dynamic_cast<MidiFileNode*>(gn->node.get());
               if (MenuParts::Item(L("Open in Piano Roll"), nullptr, false, mf != nullptr && mf->GetSong() != nullptr))
                  pianoRollFrom = gn->index; // swapped after the menu is drawn: gn dies with it
               const bool canPanel = CanShowInViewportPanel(*gn);
               if (MenuParts::Item(L("Open in viewport panel"), nullptr, false, canPanel))
               {
                  if (std::find(gViewportPanelNodes.begin(), gViewportPanelNodes.end(), gn->index) ==
                      gViewportPanelNodes.end())
                     gViewportPanelNodes.push_back(gn->index);
                  gViewportPanelOpen = true;
               }
               if (MenuParts::Item(L("Open in Drum panel"), "Shift+J", false,
                                   dynamic_cast<DrumSequencerNode*>(gn->node.get()) != nullptr))
                  DrumPanelShowNode(gn->index);
               if (MenuParts::Item(L("Open in Mixer panel"), Keymap::Text(Keymap::Act::MixerPanel), false,
                                   dynamic_cast<MixerNode*>(gn->node.get()) != nullptr))
                  MixerPanelShowMixer(gn->index);
               if (MenuParts::Item(L("Show modulation matrix"), nullptr, false,
                                   dynamic_cast<IModulator*>(gn->node.get()) != nullptr))
                  gModMatrixOpen = true;
               MenuParts::Separator();
               ProjectorWindow* projector = FindProjectorWindow(gn->index);
               if (projector != nullptr)
               {
                  if (MenuParts::SubMenu(L("Output window")))
                  {
                     if (MenuParts::Item(L("Fullscreen"), "F11", projector->fullscreen))
                        ToggleProjectorFullscreen(*projector);
                     if (MenuParts::SubMenu(L("Display")))
                     {
                        int monitorCount = 0;
                        GLFWmonitor** monitors = glfwGetMonitors(&monitorCount);
                        for (int i = 0; i < monitorCount; i++)
                        {
                           const char* name = glfwGetMonitorName(monitors[i]);
                           char label[64];
                           snprintf(label, sizeof(label), "%d: %s", i + 1, name != nullptr ? name : "Display");
                           if (MenuParts::Item(label, nullptr, projector->monitorIndex == i))
                              MoveProjectorToMonitor(*projector, i);
                        }
                        MenuParts::EndMenu();
                     }
                     // Reopens the window: a framebuffer's alpha is fixed when its window is created.
                     if (MenuParts::Item(L("Transparent window"), nullptr, projector->transparent, !projector->fullscreen))
                     {
                        const bool next = !projector->transparent;
                        CloseProjectorWindowFor(gn->index);
                        OpenProjectorWindow(window, *gn, next);
                        ImGui::CloseCurrentPopup();
                     }
                     MenuParts::Separator();
                     if (MenuParts::Item(L("Close window")))
                        CloseProjectorWindowFor(gn->index);
                     MenuParts::EndMenu();
                  }
               }
               else
               {
                  if (MenuParts::Item(L("Open in new window"), nullptr, false, canPanel))
                     OpenProjectorWindow(window, *gn);
               }
               MenuParts::EndMenu();
            }

            MenuParts::Separator();

            // Information & Hierarchy
            if (!Platform::PluginModeActive() && // hidden inside a DAW: no chat there
                MenuParts::Item(L("Reference in chat"), nullptr, false, CliSetup::Prefs().face == "chat"))
               ChatReferenceNode(gn->index);
            if (MenuParts::Item(L("Help")))
            {
               gHelpPopupNodeIndex = gn->index;
               ImGui::CloseCurrentPopup();
               gOpenNodeHelpPopup = true;
            }
            {
               GroupNode* owner = GroupOwning(gn->index); // greyed when no group owns the node
               if (MenuParts::Item(L("Group"), Keymap::Text(Keymap::Act::Group), false, owner == nullptr))
               {
                  if (!ed::IsNodeSelected(gn->NodeId()))
                  {
                     ed::ClearSelection();
                     ed::SelectNode(gn->NodeId());
                  }
                  gRequestGroup = true;
               }
               if (MenuParts::Item(L("Ungroup"), nullptr, false, owner != nullptr))
               {
                  PushUndoCheckpoint();
                  gGroupMembers[owner].erase(gn->index);
                  if (int ownerIndex = IndexOfGroupNode(owner); ownerIndex >= 0)
                  {
                     if (GraphNode* ownerGn = FindNodeByIndex(ownerIndex))
                     {
                        const ImVec2 gp = ed::GetNodePosition(ownerGn->NodeId());
                        const ImVec2 gs = ed::GetNodeSize(ownerGn->NodeId());
                        const ImVec2 mp = ed::GetNodePosition(gn->NodeId());
                        ed::SetNodePosition(gn->NodeId(), ImVec2(mp.x, gp.y + gs.y + tok::stage_popups_a_span));
                     }
                  }
               }
            }

            MenuParts::Separator();

            // Destructive Action: Delete Node with HIG danger hover styling
            if (MenuParts::DangerItem(L("Delete Node"), "Backspace"))
            {
               if (!ed::IsNodeSelected(gn->NodeId()))
               {
                  ed::ClearSelection();
                  ed::SelectNode(gn->NodeId());
               }
               gRequestDelete = true;
            }
         }
         MenuParts::EndPopup();
      }
      if (GraphNode* from = FindNodeByIndex(pianoRollFrom))
         if (auto* mf = dynamic_cast<MidiFileNode*>(from->node.get()))
            OpenInPianoRoll(from, mf);
      if (GraphNode* from = FindNodeByIndex(view3DAddFrom))
         View3DAddNode(*from);
      if (GraphNode* from = FindNodeByIndex(view2DAddFrom))
         View2DAddNode(*from);

      // Node "Help" popup, opened via the context menu above. A separate
      // OpenPopup call (rather than nesting it inside "##nodecontext") because
      // that popup already closed itself this frame - reopening a still-being-
      // closed popup by the same ID silently no-ops in Dear ImGui.
      if (gOpenNodeHelpPopup)
      {
         ImGui::OpenPopup("##nodehelp");
         gOpenNodeHelpPopup = false;
      }
      ImGui::SetNextWindowSizeConstraints(ImVec2(tok::stage_popups_a_window_w_sm, 0), ImVec2(tok::stage_popups_a_window_w_lg, FLT_MAX));
      if (MenuParts::BeginPopup("##nodehelp"))
      {
         gNodeHelpShown = true;
         GraphNode* gn = FindNodeByIndex(gHelpPopupNodeIndex);
         if (gCloseNodeHelp)
         {
            gCloseNodeHelp = false;
            ImGui::CloseCurrentPopup();
         }
         else if (gn == nullptr)
         {
            ImGui::CloseCurrentPopup();
         }
         else
         {
            ImGui::TextUnformatted(NodeTitle(*gn).c_str());
            MenuParts::Separator();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + tok::stage_popups_a_text_wrap_local_pos_x);
            ImGui::TextWrapped("%s", HelpT(NodeHelpText(*gn)));
            ImGui::PopTextWrapPos();
         }
         MenuParts::EndPopup();
      }

      // Modulation-binding popup (Absolute/Bipolar/depth/Unbind), requested by
      // DrawModulationBindingMenu from deep inside a param slider/knob - see
      // gModBindingMenuNode's comment for why it can only actually open here.
      if (gOpenModBindingMenu)
      {
         ImGui::OpenPopup("##modbind");
         gOpenModBindingMenu = false;
         gModRangeTypedField = -1;
         gModRangeTypedText.clear();
         gModRangeTypedPendingInit = false;
         gModRangeTypedNoAutoSelect = false;
      }
      ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(tok::stage_popups_a_window_w_md, ImMax(tok::stage_popups_a_max_min, ImGui::GetMainViewport()->Size.y - tok::stage_popups_a_span))); // popups: capped width, scroll past the window
      const bool modbindOpen = MenuParts::BeginPopup("##modbind");
      if (modbindOpen)
      {
         Modulation& mod = Modulation::Instance();
         GestureRecorder& rec = GestureRecorder::Instance();
         const int nodeIndex = gModBindingMenuNode;
         const int paramIndex = gModBindingMenuParam;
         const bool modulated = mod.IsModulated(nodeIndex, paramIndex);
         const bool hasExpr = !modulated && mod.HasExpression(nodeIndex, paramIndex);
         const GestureRecorder::Key gestureKey(nodeIndex, paramIndex);
         const bool hasPlayback = rec.Playbacks().count(gestureKey) > 0;
         const bool isRecordingState = !modulated && !hasExpr && (rec.IsArmed(nodeIndex, paramIndex) || hasPlayback);
         const bool canReset = CanResetParam(nodeIndex, paramIndex);

         // The destination's own declared min/max/step, looked up the same
         // way Bind() does - this frame's FrameParams, keyed by (nodeIndex,
         // paramIndex). Every branch below needs it (Enter Value's seed, the
         // modulated/expression/recording Range fields, ...), so it's looked
         // up once here instead of once per branch.
         const ParamRef* destRef = nullptr;
         for (const ParamRef& r : mod.FrameParams())
         {
            if (r.nodeIndex == nodeIndex && r.paramIndex == paramIndex)
            {
               destRef = &r;
               break;
            }
         }
         const bool isInt = destRef != nullptr && destRef->step > 0.0f;
         const char* valueFmt = isInt ? "%.0f" : "%.3f";
         const std::pair<int, int> editKey(nodeIndex, paramIndex);

         // Shared hover-and-type drag field, matching the convention every
         // other param field in this file uses (see gTypedParam/
         // BeginTypedEditFromCurrent) instead of depending on DragFloat's own
         // double-click/Ctrl+click text-entry, which nothing here hints
         // exists. field 0=lo, 1=hi - the modulated/expression/recording
         // Range editors below never appear at once for a given param, so
         // sharing gModRangeTypedField's single slot across them is safe.
         bool rangeChanged = false;
         auto drawRangeField = [&](int field, const char* dragId, const char* typedId,
                                   const char* dragFmt, float minV, float maxV, float& v,
                                   float step = -1.0f, float width = tok::stage_popups_a_width)
         {
            if (step < 0.0f)
               step = isInt ? 1.0f : (maxV - minV) * 0.01f;
            if (gModRangeTypedField == field)
            {
               ImGui::SetNextItemWidth(width);
               if (gModRangeTypedJustOpened)
               {
                  UiInteract::FocusHere();
                  gModRangeTypedJustOpened = false;
               }
               char buf[64];
               snprintf(buf, sizeof(buf), "%s", gModRangeTypedText.c_str());
               if (gModRangeTypedPendingInit)
               {
                  bool selectAll = !gModRangeTypedNoAutoSelect;
                  FieldWell::TypedOpenCarry(typedId, buf, sizeof(buf), selectAll);
                  gModRangeTypedNoAutoSelect = !selectAll;
               }
               const bool entered = FieldWell::InputText(typedId, buf, sizeof(buf),
                                                      ImGuiInputTextFlags_EnterReturnsTrue);
               gModRangeTypedText = buf;
               // Same race BeginTypedEditFromCurrent's comment describes:
               // InputText's own select-all only runs once it's confirmed
               // active, which can land a frame after SetKeyboardFocusHere -
               // relying on that timing instead of driving selection
               // explicitly is what made typing over the seeded digit
               // unreliable (append instead of replace, needing extra
               // digits to "overwrite" it).
               if (gModRangeTypedPendingInit && FieldWell::TypedOpenSettle(!gModRangeTypedNoAutoSelect))
                  gModRangeTypedPendingInit = false;
               if (entered || ImGui::IsItemDeactivated())
               {
                  char* end = nullptr;
                  const float parsed = strtof(gModRangeTypedText.c_str(), &end);
                  if (end != gModRangeTypedText.c_str())
                  {
                     v = parsed;
                     rangeChanged = true;
                  }
                  gModRangeTypedField = -1;
                  gModRangeTypedText.clear();
                  gModRangeTypedPendingInit = false;
                  gModRangeTypedNoAutoSelect = false;
               }
            }
            else
            {
               ImGui::SetNextItemWidth(width);
               rangeChanged |= FieldWell::Drag<float>(dragId, &v, step, minV, maxV, dragFmt);
               if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
               {
                  char seed[64];
                  snprintf(seed, sizeof(seed), step >= 1.0f ? UiFmt::Spec::F0 : UiFmt::Spec::F3, v);
                  gModRangeTypedField = field;
                  gModRangeTypedText = seed;
                  gModRangeTypedJustOpened = true;
                  gModRangeTypedPendingInit = true;
                  gModRangeTypedNoAutoSelect = false;
               }
               else if (ImGui::IsItemHovered() && !ImGui::IsItemActive() && !io.KeyCtrl && !io.KeySuper)
               {
                  // Seeded from the typed characters, not key presses: ImGui can hand a key's character over a
                  // frame after the key itself, and the field (once open) adds any characters it has not seen yet,
                  // so a key-press seed could come out doubled ("11" for one press).
                  std::string seed;
                  for (int i = 0; i < io.InputQueueCharacters.Size; ++i)
                  {
                     const ImWchar c = io.InputQueueCharacters[i];
                     if ((c >= '0' && c <= '9') || c == '-')
                     {
                        seed = std::string(1, (char)c) + FieldWell::TypedSeedTail(i);
                        break;
                     }
                  }
                  if (!seed.empty())
                  {
                     gModRangeTypedField = field;
                     gModRangeTypedText = seed;
                     gModRangeTypedJustOpened = true;
                     gModRangeTypedPendingInit = true;
                     gModRangeTypedNoAutoSelect = true;
                  }
               }
            }
         };

         if (modulated)
         {
            if (destRef == nullptr)
            {
               // The param didn't draw this frame (e.g. a collapsed node) -
               // nothing to edit against, so just offer Unbind.
               ImGui::TextDisabled("%s", T("(parameter not visible)"));
            }
            else
            {
               const Modulation::Source src = mod.ResolvedSourceFor(*destRef);
               float lo = src.lo, hi = src.hi;
               // A bool wants a toggle and an enum wants a selector; a knob
               // is only the right default for a continuous param.
               const int perfKind = destRef->isBool ? 3 : (destRef->isEnum ? 7 : 0);
               if (MenuParts::Item(L("Add to Performance Matrix")))
                  AddToPerformanceMatrix(nodeIndex, paramIndex, perfKind);
               DrawParamMidiLearnMenuItem(nodeIndex, paramIndex);
               DrawParamHostAutomationMenuItem(nodeIndex, paramIndex);
               if (MenuParts::Item(L("View in Modulation Matrix")))
               {
                  gModMatrixOpen = true;
                  gModMatrixHighlightNode = nodeIndex;
                  gModMatrixHighlightParam = paramIndex;
                  gModMatrixHighlightUntil = ImGui::GetTime() + tok::motion_s_highlight;
                  gModMatrixScrollPending = true;
               }
               MenuParts::Separator();

               // Double-clicking a field, or hovering it and typing a
               // digit/'-', swaps it for a focused text box seeded from
               // either the current value or the keystroke.
               drawRangeField(0, "##lo", "##lotyped", isInt ? "lo %.0f" : "lo %.3f",
                              destRef->minValue, destRef->maxValue, lo);
               Ui::SameRow();
               drawRangeField(1, "##hi", "##hityped", isInt ? "hi %.0f" : "hi %.3f",
                              destRef->minValue, destRef->maxValue, hi);

               if (rangeChanged)
               {
                  lo = std::clamp(lo, destRef->minValue, destRef->maxValue);
                  hi = std::clamp(hi, destRef->minValue, destRef->maxValue);
                  if (isInt)
                  {
                     lo = std::round(lo);
                     hi = std::round(hi);
                  }
                  mod.SetRange(nodeIndex, paramIndex, lo, hi);
                  rangeChanged = false;
               }
               // Per-destination smoothing (Modulation::Source::smoothMs):
               // field 2, a full-width drag in the lo/hi fields' look. Not
               // offered on a switch or a selector, which have no in-between.
               if (!destRef->isBool && !destRef->isEnum)
               {
                  float smoothMs = src.smoothMs;
                  drawRangeField(2, "##smooth", "##smoothtyped", smoothMs > 0.0f ? "smooth %.0f ms" : "smooth off",
                                 0.0f, 2000.0f, smoothMs, 1.0f, -FLT_MIN);
                  if (rangeChanged)
                  {
                     mod.SetSmooth(nodeIndex, paramIndex, std::clamp(smoothMs, 0.0f, 2000.0f));
                     rangeChanged = false;
                  }
               }
               MenuParts::Separator();
               if (MenuParts::Item(L("Full range")))
                  mod.SetRange(nodeIndex, paramIndex, destRef->minValue, destRef->maxValue);
               if (MenuParts::Item(L("Around current")))
               {
                  const float span = (destRef->maxValue - destRef->minValue) * 0.25f;
                  const float centre = destRef->value != nullptr ? *destRef->value : src.centre;
                  mod.SetRange(nodeIndex, paramIndex,
                              std::clamp(centre - span, destRef->minValue, destRef->maxValue),
                              std::clamp(centre + span, destRef->minValue, destRef->maxValue));
               }
               if (MenuParts::Item(L("Invert")))
                  mod.SetRange(nodeIndex, paramIndex, src.hi, src.lo);
            }
            MenuParts::Separator();
            if (MenuParts::Item(L("Reset"), "Alt+Click", false, canReset))
               ResetParamToDefault(nodeIndex, paramIndex, /*pushUndo=*/true);
            if (MenuParts::Item(L("Unbind")))
            {
               PushUndoCheckpoint();
               mod.Unbind(nodeIndex, paramIndex);
            }
         }
         else if (hasExpr)
         {
            if (destRef == nullptr)
            {
               ImGui::TextDisabled("%s", T("(parameter not visible)"));
            }
            else
            {
               if (MenuParts::Item(L("Edit Expression")))
                  BeginTypedEditFromCurrent(editKey, nodeIndex, paramIndex, destRef->value, valueFmt, /*hasExpr=*/true);
               const int perfKind = destRef->isBool ? 3 : (destRef->isEnum ? 7 : 0);
               if (MenuParts::Item(L("Add to Performance Matrix")))
                  AddToPerformanceMatrix(nodeIndex, paramIndex, perfKind);
               MenuParts::Separator();
               float lo, hi;
               if (!mod.ExpressionRangeFor(nodeIndex, paramIndex, lo, hi))
               {
                  lo = destRef->minValue;
                  hi = destRef->maxValue;
               }
               drawRangeField(0, "##elo", "##elotyped", isInt ? "lo %.0f" : "lo %.3f",
                              destRef->minValue, destRef->maxValue, lo);
               Ui::SameRow();
               drawRangeField(1, "##ehi", "##ehityped", isInt ? "hi %.0f" : "hi %.3f",
                              destRef->minValue, destRef->maxValue, hi);
               if (rangeChanged)
               {
                  lo = std::clamp(lo, destRef->minValue, destRef->maxValue);
                  hi = std::clamp(hi, destRef->minValue, destRef->maxValue);
                  mod.SetExpressionRange(nodeIndex, paramIndex, lo, hi);
               }
               MenuParts::Separator();
               if (MenuParts::Item(L("Full range")))
                  mod.ClearExpressionRange(nodeIndex, paramIndex);
               if (MenuParts::Item(L("Invert")))
                  mod.SetExpressionRange(nodeIndex, paramIndex, hi, lo);
            }
            MenuParts::Separator();
            if (MenuParts::Item(L("Reset"), "Alt+Click", false, false))
               ;
            if (MenuParts::Item(L("Unbind")))
            {
               PushUndoCheckpoint();
               mod.ClearExpression(nodeIndex, paramIndex);
            }
         }
         else if (isRecordingState)
         {
            if (!hasPlayback)
            {
               // Armed but nothing dragged yet - nothing to configure
               // speed/range against, only the option to back out.
               ImGui::TextDisabled("%s", T("Waiting for movement..."));
               MenuParts::Separator();
               if (MenuParts::Item(L("Cancel Recording")))
                  rec.CancelArm(nodeIndex, paramIndex);
            }
            else
            {
               // A full-width drag field with the label baked into its own
               // format string, matching the lo/hi fields' "lo -1.000" look,
               // and reusing the same hover-and-type-a-digit convenience
               // (field 3, since 0/1 are lo/hi and this popup never shows
               // both at once with the modulated/expression Range editors).
               float speed = rec.PlaybackSpeedFor(nodeIndex, paramIndex);
               drawRangeField(3, "##recspeed", "##recspeedtyped", "Speed %.2fx", 0.05f, 4.0f, speed, 0.01f, -FLT_MIN);
               if (rangeChanged)
               {
                  rec.SetPlaybackSpeed(nodeIndex, paramIndex, speed);
                  rangeChanged = false;
               }
               MenuParts::Separator();
               const int perfKind = destRef != nullptr ? (destRef->isBool ? 3 : (destRef->isEnum ? 7 : 0)) : 0;
               if (MenuParts::Item(L("Add to Performance Matrix")))
                  AddToPerformanceMatrix(nodeIndex, paramIndex, perfKind);
               MenuParts::Separator();
               const float defLo = destRef != nullptr ? destRef->minValue : 0.0f;
               const float defHi = destRef != nullptr ? destRef->maxValue : 1.0f;
               float lo, hi;
               if (!rec.PlaybackRangeFor(nodeIndex, paramIndex, lo, hi))
               {
                  lo = defLo;
                  hi = defHi;
               }
               drawRangeField(0, "##rlo", "##rlotyped", isInt ? "lo %.0f" : "lo %.3f", defLo, defHi, lo);
               Ui::SameRow();
               drawRangeField(1, "##rhi", "##rhityped", isInt ? "hi %.0f" : "hi %.3f", defLo, defHi, hi);
               if (rangeChanged)
                  rec.SetPlaybackRange(nodeIndex, paramIndex, lo, hi);
               MenuParts::Separator();
               if (MenuParts::Item(L("Full range")))
                  rec.ClearPlaybackRange(nodeIndex, paramIndex);
               if (MenuParts::Item(L("Invert")))
                  rec.SetPlaybackRange(nodeIndex, paramIndex, hi, lo);
               MenuParts::Separator();
               if (MenuParts::Item(L("Record Again")))
                  rec.ArmParam(nodeIndex, paramIndex);
            }
            MenuParts::Separator();
            if (MenuParts::Item(L("Reset"), "Alt+Click", false, canReset))
               ResetParamToDefault(nodeIndex, paramIndex, /*pushUndo=*/true);
            if (MenuParts::Item(L("Unbind")))
            {
               rec.CancelArm(nodeIndex, paramIndex);
               rec.StopPlayback(nodeIndex, paramIndex);
            }
         }
         else
         {
            if (destRef == nullptr)
            {
               ImGui::TextDisabled("%s", T("(parameter not visible)"));
            }
            else
            {
               // Enter Value/Expression and Start Recording only make sense
               // for a continuous param being typed or dragged - a checkbox
               // has nothing to type in or drag, so it only gets the
               // performance-matrix entry.
               const int perfKind = destRef->isBool ? 3 : (destRef->isEnum ? 7 : 0);
               if (!destRef->isBool)
               {
                  if (MenuParts::Item(L("Enter Value")))
                     BeginTypedEditFromCurrent(editKey, nodeIndex, paramIndex, destRef->value, valueFmt, /*hasExpr=*/false);
               }
               if (MenuParts::Item(L("Add to Performance Matrix")))
                  AddToPerformanceMatrix(nodeIndex, paramIndex, perfKind);
               DrawParamMidiLearnMenuItem(nodeIndex, paramIndex);
               DrawParamHostAutomationMenuItem(nodeIndex, paramIndex);
               if (!destRef->isBool)
               {
                  if (MenuParts::Item(L("Enter Expression")))
                     BeginTypedEditFromCurrent(editKey, nodeIndex, paramIndex, destRef->value, valueFmt, /*hasExpr=*/true);
                  if (MenuParts::Item(L("Start Recording")))
                  {
                     PushUndoCheckpoint();
                     rec.ArmParam(nodeIndex, paramIndex);
                  }
               }
               MenuParts::Separator();
               if (MenuParts::Item(L("Reset"), "Alt+Click", false, canReset))
                  ResetParamToDefault(nodeIndex, paramIndex, /*pushUndo=*/true);
            }
         }
         MenuParts::EndPopup();
      }

      // double-click empty canvas -> searchable spawner
      const ImVec2 dblClickMouse = ImGui::GetMousePos();
      const bool overGraph = dblClickMouse.x >= gGraphScreenTL.x &&
                             dblClickMouse.y >= gGraphScreenTL.y &&
                             dblClickMouse.x <= gGraphScreenTL.x + gGraphScreenSize.x &&
                             dblClickMouse.y <= gGraphScreenTL.y + gGraphScreenSize.y;
      // IsWindowHovered() is false while a floating window (Settings, panels) covers the cursor, so a
      // double-click on a control inside one does not also open the spawner behind it.
      if (overGraph && ImGui::IsWindowHovered() &&
          ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
          !ed::GetHoveredNode() && !ed::GetHoveredPin() && !ed::GetHoveredLink() &&
          gCommentEdit.target == nullptr)
      {
         gSpawnPos = ed::ScreenToCanvas(dblClickMouse);
         searchBuf[0] = '\0';
         searchJustOpened = true;
         ImGui::OpenPopup("search");
      }

      // Samples panel drag-and-drop landing here (see gSampleDragActive's
      // comment). A floating label follows the cursor as feedback since
      // there's no native ImGui drag source/payload backing this drag to
      // draw one automatically.
      if (gSampleDragActive)
      {
         const ImVec2 mp = ImGui::GetMousePos();
         const std::string dragDisplayName = (gSampleDragKind == LibraryDragKind::FieldPreset)
            ? gFieldDragPresetName : gSampleDragName;
         Surface::Text(ImGui::GetForegroundDrawList(), ImVec2(mp.x + tok::space_3_5, mp.y + tok::space_3_5),
                                                  tok::Role(tok::col::edge_hi), dragDisplayName.c_str());

         if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
         {
            // Deliberately NOT ed::GetHoveredNode()/GetHoveredPin()/
            // GetHoveredLink(): those ride on ImGui::IsWindowHovered(),
            // which ImGui suppresses for every window except the one
            // holding the active item - and the active item for this
            // entire drag is the Selectable back in the Samples panel (see
            // gSampleDragActive's comment; that's the whole mechanism the
            // drag-start detection relies on). So above, without
            // AllowWhenBlockedByActiveItem, hovered-node/pin/link would
            // read empty for the full gesture regardless of where the
            // mouse actually is. A plain canvas-space rect test against
            // each node's own bounds sidesteps that ImGui active-item gate
            // entirely.
            const ImVec2 canvasMouse = ed::ScreenToCanvas(mp);
            const bool overCanvas = !fc.viewFill &&
               (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) ||
                (mp.x >= gGraphScreenTL.x && mp.y >= gGraphScreenTL.y &&
                 mp.x <= gGraphScreenTL.x + gGraphScreenSize.x && mp.y <= gGraphScreenTL.y + gGraphScreenSize.y));

            // Released over the Arrange panel instead of the canvas: route
            // to the timeline-drop import path (stashed for
            // DrawArrangePanelContent to resolve into a lane+tick - see
            // gArrangePendingBrowserDrop's own comment) rather than any of
            // the canvas-node-target dispatch below. Only Sample/Media drags
            // carry a real file path Arrange import understands; Plugin and
            // FieldPreset drags have no Arrange meaning and fall through to
            // their usual canvas-only handling untouched.
            const bool overArrangePanelForDrop = gArrangePanelOpen &&
               mp.x >= gArrangePanelRectMin.x && mp.x < gArrangePanelRectMax.x &&
               mp.y >= gArrangePanelRectMin.y && mp.y < gArrangePanelRectMax.y;
            const bool overStudioForDrop = gSampleStudioOpen &&
               mp.x >= gSampleStudioRectMin.x && mp.x < gSampleStudioRectMax.x &&
               mp.y >= gSampleStudioRectMin.y && mp.y < gSampleStudioRectMax.y;
            const bool overPianoRollForDrop = gPianoRollOpen &&
               mp.x >= gPianoRollRectMin.x && mp.x < gPianoRollRectMax.x &&
               mp.y >= gPianoRollRectMin.y && mp.y < gPianoRollRectMax.y;
            const bool fileDrag = (gSampleDragKind == LibraryDragKind::Sample || gSampleDragKind == LibraryDragKind::Media) &&
                                  !gSampleDragPath.empty();
            const bool overTerminalForDrop = gTerminalOpen &&
               mp.x >= gTerminalRectMin.x && mp.x < gTerminalRectMax.x &&
               mp.y >= gTerminalRectMin.y && mp.y < gTerminalRectMax.y;
            if (fileDrag && overTerminalForDrop)
            {
               gTerminalDropPending = { gSampleDragPath };
            }
            else if (fileDrag && (overStudioForDrop || overPianoRollForDrop))
            {
               // These two panels load a file straight in; each takes only its own kind.
               (overStudioForDrop ? gSampleStudioPendingDrop : gPianoRollPendingDrop) = gSampleDragPath;
            }
            else if (fileDrag && gView2DOpen && mp.x >= gView2DRectMin.x && mp.x < gView2DRectMax.x &&
                     mp.y >= gView2DRectMin.y && mp.y < gView2DRectMax.y)
            {
               // The 2D View takes a Library file as it takes a dropped one: a source node and a layer at the drop point.
               gDroppedFiles = { gSampleDragPath };
               gDropPos = mp;
            }
            else if (overArrangePanelForDrop &&
                (gSampleDragKind == LibraryDragKind::Sample || gSampleDragKind == LibraryDragKind::Media) &&
                !gSampleDragPath.empty())
            {
               gArrangePendingBrowserDrop.pending = true;
               gArrangePendingBrowserDrop.screenPos = mp;
               gArrangePendingBrowserDrop.path = gSampleDragPath;
               // Drag-state reset (gSampleDragActive etc.) happens once,
               // unconditionally, right after this whole if/else-if chain -
               // no need to repeat it here.
            }
            else if (gSampleDragKind == LibraryDragKind::FieldPreset && gFieldPatcherOpen &&
                     mp.x >= gFieldPatcherRectMin.x && mp.x < gFieldPatcherRectMax.x &&
                     mp.y >= gFieldPatcherRectMin.y && mp.y < gFieldPatcherRectMax.y)
            {
               // Dropped on the Field Patcher: place the device and open it as a page.
               FieldSearchEntry entry;
               entry.name = gFieldDragPresetName;
               entry.nodeType = gFieldDragNodeType;
               entry.nodeCategory = gFieldDragNodeCategory;
               entry.presetIndex = gFieldDragIndex;
               const ImVec2 at = FindFreeSpawnPosition(gViewCenterCanvas);
               if (GraphNode* gn = SpawnFieldPresetNode(entry, at.x, at.y))
                  FieldPatcherOpenNode(gn->uid);
            }
            else if (gSampleDragKind == LibraryDragKind::FieldPreset)
            {
               FieldSearchEntry entry;
               entry.name = gFieldDragPresetName;
               entry.nodeType = gFieldDragNodeType;
               entry.nodeCategory = gFieldDragNodeCategory;
               entry.presetIndex = gFieldDragIndex;

               bool handled = false;
               if (entry.nodeType == "Field Synth")
               {
                  if (FieldSynthNode* target = FindNodeUnderCanvasPoint<FieldSynthNode>(canvasMouse))
                  {
                     PushUndoCheckpoint();
                     target->presetIndex = entry.presetIndex;
                     target->LoadPreset(entry.presetIndex);
                     gPatchDirty = true;
                     handled = true;
                  }
               }
               else if (entry.nodeType == "Field Notes")
               {
                  if (FieldNotesNode* target = FindNodeUnderCanvasPoint<FieldNotesNode>(canvasMouse))
                  {
                     PushUndoCheckpoint();
                     target->presetIndex = entry.presetIndex;
                     target->LoadPreset(entry.presetIndex);
                     gPatchDirty = true;
                     handled = true;
                  }
               }
               else if (entry.nodeType == "Field Effect")
               {
                  if (FieldSampleNode* target = FindNodeUnderCanvasPoint<FieldSampleNode>(canvasMouse))
                  {
                     PushUndoCheckpoint();
                     target->presetIndex = entry.presetIndex;
                     target->LoadPreset(entry.presetIndex);
                     gPatchDirty = true;
                     handled = true;
                  }
               }
               else if (entry.nodeType == "Field Modifier")
               {
                  if (FieldElementNode* target = FindNodeUnderCanvasPoint<FieldElementNode>(canvasMouse))
                  {
                     PushUndoCheckpoint();
                     target->presetIndex = entry.presetIndex;
                     target->LoadPreset(entry.presetIndex);
                     gPatchDirty = true;
                     handled = true;
                  }
               }
               else if (entry.nodeType == "Field Primitive")
               {
                  if (FieldPrimitiveNode* target = FindNodeUnderCanvasPoint<FieldPrimitiveNode>(canvasMouse))
                  {
                     PushUndoCheckpoint();
                     target->presetIndex = entry.presetIndex;
                     target->LoadPreset(entry.presetIndex);
                     gPatchDirty = true;
                     handled = true;
                  }
               }
               else if (entry.nodeType == "FieldPixel")
               {
                  if (FieldPixelNode* target = FindNodeUnderCanvasPoint<FieldPixelNode>(canvasMouse))
                  {
                     PushUndoCheckpoint();
                     target->presetIndex = entry.presetIndex;
                     target->LoadPreset(entry.presetIndex);
                     gPatchDirty = true;
                     handled = true;
                  }
               }

               if (!handled && overCanvas)
               {
                  SpawnFieldPresetNode(entry, canvasMouse.x, canvasMouse.y);
               }
            }
            else if (gSampleDragKind == LibraryDragKind::Plugin)
            {
               // Dropped onto an existing Plugin node: swap its plugin
               // outright. Nothing is preserved - a different plugin's
               // parameter addresses and saved state mean nothing to it.
               if (AudioPluginNode* targetPlugin = FindNodeUnderCanvasPoint<AudioPluginNode>(canvasMouse))
               {
                  PushUndoCheckpoint();
                  targetPlugin->LoadPlugin(gPluginDragDesc);
                  gPatchDirty = true;
               }
               else if (overCanvas)
               {
                  GraphNode* spawned = SpawnNode("Plugin", "AudioEffects", canvasMouse.x, canvasMouse.y);
                  if (spawned != nullptr)
                  {
                     if (auto* plugin = dynamic_cast<AudioPluginNode*>(spawned->node.get()))
                        plugin->LoadPlugin(gPluginDragDesc);
                     gPatchDirty = true;
                  }
               }
            }
            else if (gSampleDragKind == LibraryDragKind::SampleFolder)
            {
               // A library folder: its samples load as a kit, by name. On a Drum Sequencer they fill lanes from
               // the one under the cursor (one file per lane), on an MPC pads from the one under the cursor (or
               // the next empty ones); on empty canvas the node picker opens with up to 16 of them.
               std::vector<std::string> files = SampleFilesInFolder(gSampleScanner.Index(), gSampleDragPath);
               if (files.empty())
               {
               }
               else if (DrumSequencerNode* drum = FindNodeUnderCanvasPoint<DrumSequencerNode>(canvasMouse))
               {
                  PushUndoCheckpoint();
                  int lane = DrumSequencerLaneForCanvasPos(drum, canvasMouse.x, canvasMouse.y);
                  for (size_t i = 0; i < files.size() && i < (size_t)DrumSequencerNode::kNumLanes; i++)
                  {
                     drum->LoadFileToLane(lane, files[i]);
                     lane = (lane + 1) % DrumSequencerNode::kNumLanes;
                  }
                  gPatchDirty = true;
               }
               else if (MpcNode* mpc = FindNodeUnderCanvasPoint<MpcNode>(canvasMouse))
               {
                  PushUndoCheckpoint();
                  MpcDropFiles(mpc, canvasMouse.x, canvasMouse.y, files);
                  gPatchDirty = true;
               }
               else if (overCanvas)
               {
                  if (files.size() > (size_t)MpcNode::kPads)
                     files.resize((size_t)MpcNode::kPads);
                  gAudioDropPicker.justOpened = true;
                  gAudioDropPicker.canvasPos = canvasMouse;
                  gAudioDropPicker.screenPos = mp;
                  gAudioDropPicker.paths = std::move(files);
               }
            }
            else if (gSampleDragKind == LibraryDragKind::Sample)
            {
               // Checked before Sampler: a plain rect test on gNodes order,
               // like FindNodeUnderCanvasPoint's other callers, so dropping
               // onto a Drum Sequencer lands on its lane grid rather than
               // (impossibly, since the types don't overlap) falling through.
               DrumSequencerNode* targetDrum = FindNodeUnderCanvasPoint<DrumSequencerNode>(canvasMouse);
               if (targetDrum != nullptr)
               {
                  PushUndoCheckpoint();
                  const int lane = DrumSequencerLaneForCanvasPos(targetDrum, canvasMouse.x, canvasMouse.y);
                  targetDrum->LoadFileToLane(lane, gSampleDragPath);
                  gPatchDirty = true;
               }
               else if (MpcNode* targetMpc = FindNodeUnderCanvasPoint<MpcNode>(canvasMouse))
               {
                  // Dropped onto an MPC: onto the pad under the cursor, else the next empty one.
                  PushUndoCheckpoint();
                  MpcDropFiles(targetMpc, canvasMouse.x, canvasMouse.y, { gSampleDragPath });
                  gPatchDirty = true;
               }
               else if (SamplerNode* targetSampler = FindNodeUnderCanvasPoint<SamplerNode>(canvasMouse))
               {
                  // Dropped onto an existing Sampler: swap its file.
                  PushUndoCheckpoint();
                  targetSampler->LoadFile(gSampleDragPath);
                  gPatchDirty = true;
               }
               else if (SlicerNode* targetSlicer = FindNodeUnderCanvasPoint<SlicerNode>(canvasMouse))
               {
                  // Dropped onto an existing Slicer: swap its file and re-slice.
                  PushUndoCheckpoint();
                  targetSlicer->LoadFile(gSampleDragPath);
                  gPatchDirty = true;
               }
               else if (PaulStretchNode* targetPaul = FindNodeUnderCanvasPoint<PaulStretchNode>(canvasMouse))
               {
                  // Dropped onto an existing PaulStretch: swap its file.
                  PushUndoCheckpoint();
                  targetPaul->LoadFile(gSampleDragPath);
                  gPatchDirty = true;
               }
               else if (GranularNode* targetGran = FindNodeUnderCanvasPoint<GranularNode>(canvasMouse))
               {
                  // Dropped onto an existing Granular: swap its file.
                  PushUndoCheckpoint();
                  targetGran->LoadFile(gSampleDragPath);
                  gPatchDirty = true;
               }
               else if (MolderNode* targetMolder = FindNodeUnderCanvasPoint<MolderNode>(canvasMouse))
               {
                  // Dropped onto an existing Molder: swap its source and re-analyze.
                  PushUndoCheckpoint();
                  targetMolder->LoadFile(gSampleDragPath);
                  gPatchDirty = true;
               }
               else if (GrainMolderNode* targetGM = FindNodeUnderCanvasPoint<GrainMolderNode>(canvasMouse))
               {
                  // Dropped onto an existing Grain Molder: swap its source and mold.
                  PushUndoCheckpoint();
                  targetGM->LoadFile(gSampleDragPath);
                  gPatchDirty = true;
               }
               else if (PartialsNode* targetPartials = FindNodeUnderCanvasPoint<PartialsNode>(canvasMouse))
               {
                  // Dropped onto Partials: it is the node's sample (slot 0).
                  PushUndoCheckpoint();
                  targetPartials->LoadFile(0, gSampleDragPath);
                  gPatchDirty = true;
               }
               else if (AudioFileNode* targetAudioFile = FindNodeUnderCanvasPoint<AudioFileNode>(canvasMouse))
               {
                  // Dropped onto an existing Audio File: swap its file.
                  PushUndoCheckpoint();
                  targetAudioFile->Open(gSampleDragPath);
                  gPatchDirty = true;
               }
               else if (overCanvas)
               {
                  // Released on empty canvas: prompt the user with a choice of
                  // node to spawn and load the sample into.
                  gAudioDropPicker.justOpened = true;
                  gAudioDropPicker.canvasPos = canvasMouse;
                  gAudioDropPicker.screenPos = mp;
                  gAudioDropPicker.paths = { gSampleDragPath };
               }
            }
            else if (HasExtension(gSampleDragPath, kVideoExt))
            {
               VideoSourceNode* targetVideo = FindNodeUnderCanvasPoint<VideoSourceNode>(canvasMouse);
               if (targetVideo != nullptr)
               {
                  PushUndoCheckpoint();
                  targetVideo->Open(gSampleDragPath);
                  gPatchDirty = true;
               }
               else if (overCanvas)
               {
                  GraphNode* spawned = SpawnNode("Video", "Source", canvasMouse.x, canvasMouse.y);
                  if (spawned != nullptr)
                  {
                     if (auto* video = dynamic_cast<VideoSourceNode*>(spawned->node.get()))
                        video->Open(gSampleDragPath);
                     gPatchDirty = true;
                  }
               }
            }
            else
            {
               ImageSourceNode* targetImage = FindNodeUnderCanvasPoint<ImageSourceNode>(canvasMouse);
               if (targetImage != nullptr)
               {
                  PushUndoCheckpoint();
                  targetImage->Load(gSampleDragPath);
                  gPatchDirty = true;
               }
               else if (overCanvas)
               {
                  GraphNode* spawned = SpawnNode("Image Source", "Source", canvasMouse.x, canvasMouse.y);
                  if (spawned != nullptr)
                  {
                     if (auto* image = dynamic_cast<ImageSourceNode*>(spawned->node.get()))
                        image->Load(gSampleDragPath);
                     gPatchDirty = true;
                  }
               }
            }

            gSampleDragActive = false;
            gSampleDragKind = LibraryDragKind::Sample;
            gSampleDragPath.clear();
            gSampleDragName.clear();
            gFieldDragPresetName.clear();
            gFieldDragNodeType.clear();
            gFieldDragNodeCategory.clear();
            gFieldDragIndex = -1;
            gPluginDragDesc = Platform::PluginDesc();
         }
      }}
}
