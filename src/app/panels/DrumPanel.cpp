// Drum panel: the hardware face of the patch's Drum Sequencer nodes (internal/plans/drum-panel).
// The node on the canvas stays the source: every control here reads and writes the node's own fields,
// so save/load, undo, modulation and headless renders see no new state. Only open/dock/height are saved.
//
//  header : Drums | page chips (one per node) + page | Run | < groove > | 1-16 17-32 | FILL (hold) | Tools
//           ...                                                                       Lane Step Kit
//           every control is a ChipButton at tok::control_h height, the Mixer header's own component.
//  body   : lane labels (Mixer name row: category bar, dot, name, M S) | step grid | inspector
//           (Lane, Step or Kit). Lanes are generic: the name is the loaded sample, "Empty" otherwise.
// Drawn in the Mixer's language: FrameBg wells, one SliderGrab accent, ring/dot LEDs, no bevels.
#include "app/frame/CanvasLink.h"
#include "app/graph/NodeParams.h"
#include "app/ui/design/UiInteract.h"
#include "app/ui/design/components/Tip.h"
#include "app/AppShared.h"
#include "app/ui/design/UiDensity.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiType.h"
#include "app/ui/design/components/PanelKit.h"
#include "app/ui/design/components/ActionButton.h"
#include "app/ui/design/components/ChipButton.h"
#include "app/ui/design/components/DeskParts.h"
#include "app/ui/design/components/EmptyState.h"
#include "app/ui/design/components/MenuParts.h"
#include "app/ui/design/components/PagePicker.h"
#include "app/ui/design/components/PanelFrame.h"
#include "app/ui/design/components/SectionCard.h"
#include "app/ui/design/components/Surface.h"
#include "app/ui/design/components/StepCell.h"
#include "audio/MusicTime.h"
#include "core/CategoryColors.h"
#include "core/Transport.h"
#include "nodes/DrumPatterns.h"
#include "nodes/DrumSequencerNode.h"
#include "platform/Platform.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/UiScope.h"

namespace app
{
   bool  gDrumPanelOpen = false;
   float gDrumPanelHeight = tok::drum_panel_height;
   int   gDrumPanelDock = 0; // 0 bottom, 3 top
   bool  gDrumClaimedKeys = false;
   float gDrumPanelNaturalH = tok::drum_panel_natural_h; // the height that shows every lane at full row height and no more
   ImVec2 gDrumPanelRectMin(0.0f, 0.0f), gDrumPanelRectMax(0.0f, 0.0f);

   // The node body's groove helpers (SamplerBodies.cpp): the panel picks grooves the same way.
   void ApplyDrumGroove(DrumSequencerNode* n, int grooveIdx, int part);
   std::vector<std::string> ScanDrumGrooveFiles();
   std::string DrumGrooveStem(const std::string& path);
   void ApplyDrumGrooveFile(DrumSequencerNode* n, const std::string& path);
   void RevealDrumGrooveDir();

   namespace
   {
      constexpr int kLanes = DrumSequencerNode::kNumLanes;
      constexpr int kMaxSteps = DrumSequencerNode::kMaxSteps;
      constexpr int kPageSteps = DrumSequencerNode::kEditPageSteps;
      constexpr float kInspectorW = UiDensity::kInspectorW + tok::drum_inspector_w_ratio * tok::space_2;   // one compact strip
      constexpr float kRowH = tok::cell_h;  // a lane row: one grid cell tall (the Session grid's cells too)
      constexpr float kLabelW = tok::drum_label_w;  // lane name + M S, left of the grid
      constexpr float kRulerH = tok::row_h;
      constexpr float kGroupGap = tok::space_1; // extra space between four-step key groups
      constexpr float kRowGap = tok::row_gap;
      constexpr float kCellGap = tok::space_0_5;
      constexpr float kCellW = tok::drum_cell_w;   // a step key at its narrowest; wider panels share the free width among the steps
      constexpr float kCellWMax = tok::drum_cell_w_max;
      constexpr float kDefaultVel = 0.8f;

      uint64_t sPageUid = 0;
      uint64_t sLastSelectedUid = 0;
      int sLane = 0;          // the lane the inspector shows
      enum Tab { kTabLane, kTabStep, kTabKit };
      int sTab = kTabLane;    // inspector page
      int sStep = 0;          // the step the Step page shows (lane = sLane)
      bool sFillAll = false;  // Fill menu scope
      float sPadFlash[kLanes] = {};

      // One gesture on the grid. Pending: pressed on a lit step, not moved yet (release = off,
      // vertical drag = velocity, drag onto another step = paint off).
      enum class Drag { None, Pending, Velocity, PaintOn, PaintOff, Erase };
      struct GridDrag
      {
         Drag mode = Drag::None;
         int lane = -1, step = -1;
         float startVel = 0.0f, startY = 0.0f;
      } sDrag;

      DrumSequencerNode* DrumOf(GraphNode* gn) { return gn ? dynamic_cast<DrumSequencerNode*>(gn->node.get()) : nullptr; }

      // D3: a page is a Drum Sequencer node, in canvas order.
      std::vector<GraphNode*> CollectPages()
      {
         std::vector<GraphNode*> out;
         for (GraphNode& gn : gNodes)
            if (DrumOf(&gn) != nullptr)
               out.push_back(&gn);
         // The page strip's own order (Move Left/Right, drag); ties keep canvas order.
         std::stable_sort(out.begin(), out.end(), [](GraphNode* a, GraphNode* b) { return DrumOf(a)->pageOrder < DrumOf(b)->pageOrder; });
         return out;
      }

      int CurrentPage(const std::vector<GraphNode*>& pages)
      {
         for (int i = 0; i < (int)pages.size(); i++)
            if (pages[i]->uid == sPageUid)
               return i;
         if (pages.empty())
            return -1;
         sPageUid = pages[0]->uid;
         return 0;
      }

      uint64_t SelectedNodeUid()
      {
         if (gEditor == nullptr)
            return 0;
         ed::EditorContext* prev = ed::GetCurrentEditor();
         ed::SetCurrentEditor(gEditor);
         uint64_t uid = 0;
         if (ed::GetSelectedObjectCount() == 1)
            for (GraphNode& gn : gNodes)
               if (ed::IsNodeSelected(gn.NodeId()))
               {
                  uid = gn.uid;
                  break;
               }
         ed::SetCurrentEditor(prev);
         return uid;
      }

      void SelectOnCanvas(GraphNode* gn)
      {
         if (gn == nullptr || gEditor == nullptr)
            return;
         ed::EditorContext* prev = ed::GetCurrentEditor();
         ed::SetCurrentEditor(gEditor);
         ed::SelectNode(gn->NodeId(), false);
         ed::SetCurrentEditor(prev);
         sLastSelectedUid = gn->uid;
      }

      // Selecting a Drum Sequencer on the canvas brings its page up.
      void FollowCanvasSelection()
      {
         const uint64_t sel = SelectedNodeUid();
         if (sel == sLastSelectedUid)
            return;
         sLastSelectedUid = sel;
         if (DrumOf(sel ? FindNodeByUid(sel) : nullptr) != nullptr)
            sPageUid = sel;
      }

      // D5: one undo step per drag or toggle; the checkpoint holds the value from before the change.
      template <typename V> void UndoOnActivate(V* v, V before)
      {
         if (!ImGui::IsItemActivated())
            return;
         const V now = *v;
         *v = before;
         PushUndoCheckpoint("Drums");
         *v = now;
      }

      float TextW(const char* s) { return ImGui::CalcTextSize(s, nullptr, true).x + tok::drum_text_w_ratio * tok::space_2; }

      ImU32 NodeColor(const GraphNode* gn, float alpha = 1.0f)
      {
         const CategoryColors::Color& c = CategoryColors::ColorFor(gn->category);
         return ImGui::GetColorU32(ImVec4(c.r, c.g, c.b, alpha));
      }

      // One accent for lit keys, LEDs and strip bars: the Mixer's fader colour.
      ImU32 Accent(float alpha = 1.0f) { return ImGui::GetColorU32(ImGuiCol_SliderGrab, alpha); }

      // The step keys: one cream/grey key for every step, a red LED on each.
      // Off keys sit dim grey; a set step lights its key and LED, brightness = velocity.
      ImU32 TrKey(int /*step*/, float k)
      {
         return DeskParts::Tint(tok::U32(tok::desk_key_cream), k);
      }
      const ImU32 kTrLed = tok::U32(tok::desk_step_led);

      std::string LaneName(DrumSequencerNode* n, int lane)
      {
         const std::string& fn = n->FileName(lane);
         if (fn.empty())
            return T("No sample");
         const size_t dot = fn.find_last_of('.');
         return dot != std::string::npos && dot > 0 ? fn.substr(0, dot) : fn;
      }

      int StepsPerBeat(const DrumSequencerNode* n)
      {
         const double bps = std::max(1e-6, MusicTime::BeatsFor((MusicTime::RateDivision)n->rate));
         return std::max(1, (int)std::lround(1.0 / bps));
      }

      int PlayStep(DrumSequencerNode* n) { return n->run && Transport::Instance().IsPlaying() ? n->CurrentStep() : -1; }
      int PlayStep(DrumSequencerNode* n, int lane)
      {
         return n->run && Transport::Instance().IsPlaying() ? n->LaneCurrentStep(lane) : -1;
      }

      void Hit(DrumSequencerNode* n, int lane, float vel)
      {
         n->Audition(lane, vel);
         sPadFlash[lane] = 1.0f;
      }

      GraphNode* AddPage()
      {
         PushUndoCheckpoint("New Drum Page");
         // Just the sequencer: the owner wires it where it should sound (no Audio Out, no cable of our own).
         GraphNode* drum = CanvasLink::Add("Drum Sequencer", "Synths");
         if (drum)
            sPageUid = drum->uid;
         return drum;
      }

      // ---- Fill tools (plan §4): pure step edits, one undo step each -----------------------------------
      enum class Fill
      {
         Every1, Every2, Every4, Every8, Offbeats, Euclid3, Euclid5, Euclid7, RollUp, RollDown, RampVel, Humanize,
         ShiftLeft, ShiftRight, Reverse, Invert, Randomise, Clear
      };

      void FillLane(DrumSequencerNode* n, int lane, Fill f)
      {
         const int N = n->LaneStepCount(lane);
         float* v = n->stepVel[lane];
         const int spb = StepsPerBeat(n);
         auto set = [&](auto pred) {
            for (int i = 0; i < N; i++)
               v[i] = pred(i) ? kDefaultVel : 0.0f;
         };
         auto euclid = [&](int k) { set([&](int i) { return (i * k) % N < k; }); };
         switch (f)
         {
         case Fill::Every1: set([](int) { return true; }); break;
         case Fill::Every2: set([](int i) { return i % 2 == 0; }); break;
         case Fill::Every4: set([](int i) { return i % 4 == 0; }); break;
         case Fill::Every8: set([](int i) { return i % 8 == 0; }); break;
         case Fill::Offbeats:
            set([&](int i) { return spb >= 2 ? i % spb == spb / 2 : i % 2 == 1; });
            break;
         case Fill::Euclid3: euclid(3); break;
         case Fill::Euclid5: euclid(5); break;
         case Fill::Euclid7: euclid(7); break;
         case Fill::RollUp:
         case Fill::RollDown:
         {
            const int len = std::min(N, std::max(2, spb));
            for (int k = 0; k < len; k++)
            {
               const float t = len > 1 ? (float)k / (float)(len - 1) : 1.0f;
               v[N - len + k] = 0.3f + 0.7f * (f == Fill::RollUp ? t : 1.0f - t);
            }
            break;
         }
         case Fill::RampVel:
         {
            int hits = 0, k = 0;
            for (int i = 0; i < N; i++)
               hits += v[i] > 0.0f;
            for (int i = 0; i < N; i++)
               if (v[i] > 0.0f)
               {
                  v[i] = hits > 1 ? 0.3f + 0.7f * (float)k / (float)(hits - 1) : 1.0f;
                  k++;
               }
            break;
         }
         case Fill::Humanize:
         {
            static std::mt19937 rng(std::random_device {}());
            std::uniform_real_distribution<float> d(-0.15f, 0.15f);
            for (int i = 0; i < N; i++)
               if (v[i] > 0.0f)
                  v[i] = std::clamp(v[i] + d(rng), 0.05f, 1.0f);
            break;
         }
         case Fill::ShiftLeft: std::rotate(v, v + 1, v + N); break;
         case Fill::ShiftRight: std::rotate(v, v + N - 1, v + N); break;
         case Fill::Reverse: std::reverse(v, v + N); break;
         case Fill::Invert:
            for (int i = 0; i < N; i++)
               v[i] = v[i] > 0.0f ? 0.0f : kDefaultVel;
            break;
         case Fill::Randomise: n->RandomizeLane(lane); break;
         case Fill::Clear:
            std::fill(v, v + N, 0.0f);
            n->ResetTrigs(lane);
            break;
         }
      }

      void ApplyFill(DrumSequencerNode* n, Fill f, const char* label)
      {
         PushUndoCheckpoint((std::string("Drums ") + label).c_str());
         if (sFillAll)
            for (int l = 0; l < kLanes; l++)
               FillLane(n, l, f);
         else
            FillLane(n, sLane, f);
      }

      // Double: the pattern twice over (16 steps become 32), for a fill on the second half.
      void DoublePattern(DrumSequencerNode* n)
      {
         const int N = std::clamp(n->numSteps, 1, kMaxSteps);
         if (N * 2 > kMaxSteps)
            return;
         PushUndoCheckpoint("Drums double");
         for (int l = 0; l < kLanes; l++)
            for (int i = 0; i < N; i++)
            {
               n->stepVel[l][N + i] = n->stepVel[l][i];
               n->stepProb[l][N + i] = n->stepProb[l][i];
               n->stepCond[l][N + i] = n->stepCond[l][i];
               n->stepNudge[l][N + i] = n->stepNudge[l][i];
            }
         n->numSteps = N * 2;
         n->editPage = N * 2 > kPageSteps ? 1 : 0;   // ui-audit-ok: model (pattern doubling)
      }

      void DrawFillMenu(DrumSequencerNode* n)
      {
         if (ChipButton::Draw((std::string(T("Tools")) + "##fill").c_str(), ImGui::IsPopupOpen("##drumFill"), tok::control_h))
            ImGui::OpenPopup("##drumFill");
         if (ImGui::IsItemHovered())
            HelpTip("%s", T("Pattern tools for the selected lane"));
         if (!MenuParts::BeginPopup("##drumFill"))
            return;
         MenuParts::Check(L("All lanes"), &sFillAll);
         MenuParts::Separator();
         struct Item { const char* label; Fill f; };
         static const Item kPattern[] = {
            { I18N_KEY("Every step"), Fill::Every1 }, { I18N_KEY("Every 2nd"), Fill::Every2 },
            { I18N_KEY("Every 4th"), Fill::Every4 },  { I18N_KEY("Every 8th"), Fill::Every8 },
            { I18N_KEY("Offbeats"), Fill::Offbeats },
         };
         static const Item kEuclid[] = { { "Euclid 3", Fill::Euclid3 }, { "Euclid 5", Fill::Euclid5 }, { "Euclid 7", Fill::Euclid7 } };
         static const Item kShape[] = {
            { I18N_KEY("Roll up"), Fill::RollUp },        { I18N_KEY("Roll down"), Fill::RollDown },
            { I18N_KEY("Ramp velocity"), Fill::RampVel }, { I18N_KEY("Humanize velocity"), Fill::Humanize },
         };
         static const Item kMove[] = {
            { I18N_KEY("Shift left"), Fill::ShiftLeft }, { I18N_KEY("Shift right"), Fill::ShiftRight },
            { I18N_KEY("Reverse"), Fill::Reverse },      { I18N_KEY("Invert"), Fill::Invert },
         };
         auto group = [&](const Item* items, int count) {
            for (int i = 0; i < count; i++)
               if (MenuParts::Item(L(items[i].label)))
                  ApplyFill(n, items[i].f, items[i].label);
         };
         group(kPattern, 5);
         group(kEuclid, 3);
         MenuParts::Separator();
         group(kShape, 4);
         MenuParts::Separator();
         group(kMove, 4);
         MenuParts::Separator();
         if (MenuParts::Item(L("Double pattern"), nullptr, false, n->numSteps * 2 <= kMaxSteps))
            DoublePattern(n);
         if (MenuParts::Item(L("Randomise")))
            ApplyFill(n, Fill::Randomise, "Randomise");
         if (MenuParts::Item(L("Clear")))
            ApplyFill(n, Fill::Clear, "Clear");
         MenuParts::EndPopup();
      }

      // ---- header ------------------------------------------------------------------------------------
      void DrawDockMenu(ImVec2 mn, ImVec2 mx)
      {
         if (MenuParts::RightPressed() && ImGui::IsMouseHoveringRect(mn, mx) && !ImGui::IsAnyItemHovered() &&
             ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
            ImGui::OpenPopup("##drumDockMenu");
         if (MenuParts::TestOpen("##drumDockMenu"))
            ImGui::OpenPopup("##drumDockMenu");
         if (MenuParts::BeginPopup("##drumDockMenu"))
         {
            if (MenuParts::SubMenu(L("Dock Position")))
            {
               const bool top = gDrumPanelDock == 3;
               if (MenuParts::Item(L("Drums at Bottom"), nullptr, !top) && top)
                  gDrumPanelDock = 0;
               if (MenuParts::Item(L("Drums at Top"), nullptr, top) && !top)
                  gDrumPanelDock = 3;
               ImGui::EndMenu();
            }
            MenuParts::Separator();
            if (MenuParts::Item(L("Close Drums")))
               gDrumPanelOpen = false;
            MenuParts::EndPopup();
         }
      }

      int GrooveIndex(const DrumSequencerNode* n)
      {
         int count = 0;
         const DrumPatterns::Groove* all = DrumPatterns::All(count);
         for (int i = 0; i < count; i++)
            if (n->patternName == all[i].name)
               return i;
         return -1;
      }

      // FILL: held = fill-conditioned steps play (TR / Elektron). Shift-click latches it.
      void DrawFillChip(DrumSequencerNode* n)
      {
         static bool sLatched = false;
         const bool clicked = ChipButton::Draw(L("FILL##fillkey"), n->fill, tok::control_h);
         const bool held = ImGui::IsItemActive();
         if (clicked && ImGui::GetIO().KeyShift)
            sLatched = !sLatched;
         n->fill = sLatched || held;
         if (ImGui::IsItemHovered())
            HelpTip("%s", T("Hold: steps set to Fill play, !Fill rest. Shift-click latches."));
      }

      void DrawGrooveMenu(DrumSequencerNode* n);
      std::vector<std::string>& GrooveFiles();
      constexpr float kGrooveW = tok::drum_groove_w; // fixed: a long groove name never moves the bar

      // < groove > : the arrows step the library like the node body's; the face is a dropdown of the whole
      // library and reads out part, rate, steps and swing.
      void DrawGrooveChips(DrumSequencerNode* n)
      {
         int count = 0;
         DrumPatterns::All(count);
         const int cur = GrooveIndex(n);
         for (int side = 0; side < 2; side++)
         {
            if (side == 1)
            {
               std::string name = n->patternName.empty() ? std::string(T("no groove")) : n->patternName;
               if (!n->patternName.empty() && cur >= 0)
                  name += std::string(" ") + "ABC"[std::clamp(n->patternPart, 0, 2)];
               char tail[48];
               snprintf(tail, sizeof tail, "%s  %d  %s", MusicTime::RateDivisionName(n->rate), std::clamp(n->numSteps, 1, kMaxSteps),
                        UiFmt::Pct((int)std::lround(n->swing * 100.0f)).c);
               const bool clicked = ActionButton::Draw("##grooveFace", ImVec2(kGrooveW, tok::control_h));
               if (ImGui::IsItemHovered())
                  HelpTip("%s", T("Groove: pick from the library"));
               if (ImGui::IsItemActivated())
                  GrooveFiles() = ScanDrumGrooveFiles();
               const ImVec2 bmin = ImGui::GetItemRectMin(), bmax = ImGui::GetItemRectMax();
               ImDrawList* dl = ImGui::GetWindowDrawList();
               const float ty = (bmin.y + bmax.y - ImGui::GetFontSize()) * 0.5f;
               const float tailW = ImGui::CalcTextSize(tail).x;
               const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
               Surface::Text(dl, ImVec2(bmax.x - tok::space_3 - tailW, ty), ImGui::GetColorU32(ImVec4(t.x, t.y, t.z, t.w * tok::drum_groove_chips_y)), tail);
               dl->PushClipRect(bmin, ImVec2(bmax.x - tok::space_3 - tailW - tok::space_2, bmax.y), true);
               Surface::Text(dl, ImVec2(bmin.x + tok::space_3, ty), ImGui::GetColorU32(ImGuiCol_Text), name.c_str());
               dl->PopClipRect();
               if (clicked)
                  ImGui::OpenPopup("##drumGroove");
               ImGui::SetNextWindowPos(ImVec2(bmin.x, bmax.y + tok::space_1));
               DrawGrooveMenu(n);
               Ui::SameRow(Ui::Space::S1);
            }
            if (ChipButton::Draw(side == 0 ? "<##groovePrev" : ">##grooveNext", false, tok::control_h) && count > 0)
               ApplyDrumGroove(n, cur < 0 ? 0 : (cur + (side == 0 ? count - 1 : 1)) % count, n->patternPart);
            if (ImGui::IsItemHovered())
               HelpTip("%s", side == 0 ? T("Previous groove") : T("Next groove"));
            if (side == 0)
               Ui::SameRow(Ui::Space::S1);
         }
      }

      bool sPendingAdd = false;
      uint64_t sPendingDelete = 0;

      // Page adds and deletes from the header land at the top of the next frame, before pages are collected,
      // so no GraphNode* held this frame outlives a spawn or a removal.
      void ApplyPendingPageEdits()
      {
         if (sPendingAdd)
         {
            sPendingAdd = false;
            AddPage();
         }
         if (sPendingDelete != 0)
         {
            GraphNode* gn = FindNodeByUid(sPendingDelete);
            sPendingDelete = 0;
            if (gn != nullptr)
            {
               PushUndoCheckpoint("Delete Drum Page");
               sPageUid = 0;
               RemoveNodeByIndex(gn->index);
               RebuildAudioTopology();
            }
         }
      }

      std::vector<PagePicker::Entry> PageEntries(const std::vector<GraphNode*>& pages)
      {
         std::vector<PagePicker::Entry> out;
         for (GraphNode* gn : pages)
         {
            const DrumSequencerNode* d = DrumOf(gn);
            out.push_back({ d != nullptr && !d->pageName.empty() ? d->pageName : NodeTitle(*gn), d != nullptr ? d->pageColor : 0u });
         }
         return out;
      }

      void DrawPagePicker(const std::vector<GraphNode*>& pages, int current)
      {
         const std::vector<PagePicker::Entry> entries = PageEntries(pages);
         PagePicker::RenameKey("##drumPage", entries, current);
         PagePicker::Options opt;
         const PagePicker::Result r = PagePicker::Draw("##drumPage", entries, current, T("New drum page"), opt);
         GraphNode* gn = r.index >= 0 && r.index < (int)pages.size() ? pages[r.index] : nullptr;
         DrumSequencerNode* d = DrumOf(gn);
         switch (r.act)
         {
         case PagePicker::Act::Select:
            sPageUid = gn->uid;
            SelectOnCanvas(gn);
            break;
         case PagePicker::Act::Add: sPendingAdd = true; break;
         case PagePicker::Act::Rename:
            if (d != nullptr)
            {
               PushUndoCheckpoint("Rename Drum Page");
               d->pageName = r.name;
            }
            break;
         case PagePicker::Act::Recolor:
            if (d != nullptr)
            {
               PushUndoCheckpoint("Colour Drum Page");
               d->pageColor = r.color;
            }
            break;
         case PagePicker::Act::Delete:
            if (gn != nullptr)
               sPendingDelete = gn->uid; // next frame: the rest of this frame still draws the page
            break;
         case PagePicker::Act::Move:
         {
            std::vector<GraphNode*> order = pages;
            GraphNode* moving = order[r.index];
            order.erase(order.begin() + r.index);
            order.insert(order.begin() + r.to, moving);
            PushUndoCheckpoint("Reorder Drum Pages");
            for (size_t i = 0; i < order.size(); i++)
               if (DrumSequencerNode* d = DrumOf(order[i]))
                  d->pageOrder = (int)i;
            gPatchDirty = true;
            break;
         }
         case PagePicker::Act::Duplicate:
            if (gn != nullptr)
            {
               // The canvas duplicate (Shift+D) on this page's node; the copy is selected and its page comes up.
               ed::EditorContext* prev = ed::GetCurrentEditor();
               if (gEditor != nullptr)
               {
                  ed::SetCurrentEditor(gEditor);
                  ed::ClearSelection();
                  ed::SetCurrentEditor(prev);
               }
               SelectOnCanvas(gn);
               gRequestDuplicate = true;
            }
            break;
         default: break;
         }
      }

      void DrawHeader(const std::vector<GraphNode*>& pages, int current, ImVec2 origin, float width)
      {
         ImGui::SetCursorScreenPos(origin);
         // No title: the rail icon names the panel. The page dropdown leads, as in the Piano Roll.
         DrawPagePicker(pages, current);

         DrumSequencerNode* n = current >= 0 ? DrumOf(pages[current]) : nullptr;
         if (n != nullptr)
         {
            Ui::SameRow(Ui::Space::S3);
            if (ChipButton::Draw((std::string(T("Run")) + "##run").c_str(), n->run, tok::control_h))
            {
               n->run = !n->run;
               PanelKit::UndoOnToggle(&n->run, "Drums");
            }
            if (ImGui::IsItemHovered())
               HelpTip("%s", T("Run this sequencer's steps (the transport keeps going)"));

            Ui::SameRow(Ui::Space::S3);
            DrawGrooveChips(n);

            // D4: step pages, a dot on the one the playhead is on.
            const bool paged = n->numSteps > kPageSteps;
            const int play = PlayStep(n);
            Ui::SameRow(Ui::Space::S3);
            if (!paged)
               ImGui::BeginDisabled();
            static const char* kPages[2] = { "1-16##p0", "17-32##p1" };
            for (int p = 0; p < 2; p++)
            {
               if (p > 0)
                  Ui::SameRow(Ui::Space::S1);
               if (ChipButton::Draw(kPages[p], paged && n->editPage == p, tok::control_h))
                  n->editPage = p;
               if (paged && play >= 0 && play / kPageSteps == p)
               {
                  const ImVec2 mx = ImGui::GetItemRectMax(), mn = ImGui::GetItemRectMin();
                  Surface::Dot(ImGui::GetWindowDrawList(), ImVec2(mx.x - tok::space_1_25, mn.y + tok::space_1_25), tok::drum_header_r, ImGui::GetColorU32(ImGuiCol_CheckMark));
               }
            }
            if (!paged)
               ImGui::EndDisabled();
            Ui::SameRow(Ui::Space::S3);
            DrawFillChip(n);
            Ui::SameRow(Ui::Space::S1);
            DrawFillMenu(n);

            // Inspector pages pinned right.
            const char* kTabs[3] = { T("Lane"), T("Step"), T("Kit") };
            const float tabsW = TextW(kTabs[0]) + TextW(kTabs[1]) + TextW(kTabs[2]) + tok::drum_tabs_w_ratio * tok::space_1;
            Ui::SameRow();
            ImGui::SetCursorScreenPos(ImVec2(std::max(ImGui::GetCursorScreenPos().x, origin.x + width - tabsW), origin.y));
            for (int t = 0; t < 3; t++)
            {
               if (t > 0)
                  Ui::SameRow(Ui::Space::S1);
               if (ChipButton::Draw(kTabs[t], sTab == t, tok::control_h))
                  sTab = t;
            }
         }
         DrawDockMenu(origin, ImVec2(origin.x + width, origin.y + tok::control_h));
      }

      // ---- pad column --------------------------------------------------------------------------------
      // How lit a lane's trigger LED is: its loudest sounding voice, or a pad hit.
      float LaneLit(DrumSequencerNode* n, int lane)
      {
         float pos[DrumSequencerNode::kVoicesPerLane], amp[DrumSequencerNode::kVoicesPerLane];
         n->LaneCursors(lane, pos, amp);
         float lit = sPadFlash[lane];
         for (int v = 0; v < DrumSequencerNode::kVoicesPerLane; v++)
            if (pos[v] >= 0.0f)
               lit = std::max(lit, amp[v]);
         return std::clamp(lit, 0.0f, 1.0f);
      }

      void PickLane(DrumSequencerNode* n, int lane)
      {
         sLane = lane;
         if (sTab == kTabKit)
            sTab = kTabLane;
         Hit(n, lane, ImGui::GetIO().KeyAlt ? 1.0f : kDefaultVel);
      }

      // ---- lane labels (left of the grid) -------------------------------------------------------------
      void DrawLabels(GraphNode* gn, DrumSequencerNode* n, ImVec2 p, float rowH, float x1)
      {
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const float keyW = tok::drum_key_w, meterW = tok::drum_meter_w, pad = tok::space_0_75;
         const float keyH = std::min(rowH, tok::drum_key_h_max);
         const float scribbleX1 = p.x + kLabelW - (tok::drum_labels_ratio * keyW + meterW + tok::drum_scribble_x1_scale * pad);
         for (int lane = 0; lane < kLanes; lane++)
         {
            ImGui::PushID(lane);
            const float y = p.y + kRulerH + (float)lane * (rowH + kRowGap);
            const float cy = y + rowH * 0.5f;
            const bool loaded = !n->FileName(lane).empty();
            const bool sel = lane == sLane;
            // The lane is a horizontal channel strip: graphite housing, the colour cap down its left edge.
            DeskParts::FaceSide(dl, ImVec2(p.x, y - tok::space_0_5), ImVec2(x1, y + rowH + tok::space_0_5), NodeColor(gn, loaded ? 1.0f : tok::drum_node_color_alpha), sel);
            const ImVec2 mn(p.x + tok::drum_labels_gap, y), mx(scribbleX1, y + rowH);
            ImGui::SetCursorScreenPos(mn);
            UiInteract::Hit("##label", ImVec2(mx.x - mn.x, rowH));
            if (ImGui::IsItemActivated())
               PickLane(n, lane);
            const bool hov = ImGui::IsItemHovered();
            const std::string name = LaneName(n, lane);
            DeskParts::ScribbleRow(dl, mn, mx, name.c_str(), lane + 1, NodeColor(gn, loaded ? 1.0f : 0.35f), !loaded);
            if (hov)
            {
               Surface::Frame(dl, mn, mx, DeskParts::Ink(tok::drum_outline_shade_sm), tok::drum_labels_radius, 1.0f);
               HelpTip(T("%s %d: %s\n%s"), T("Lane"), lane + 1, name.c_str(), T("Click to play and select (Alt = accent). Keys 1-8 too."));
            }
            float x = scribbleX1 + pad;
            ImGui::SetCursorScreenPos(ImVec2(x, cy - keyH * 0.5f));
            if (DeskParts::Key("M##m", "M", n->laneMute[lane], tok::U32(tok::desk_led_red), ImVec2(keyW, keyH)))
            {
               n->laneMute[lane] = !n->laneMute[lane];
               PanelKit::UndoOnToggle(&n->laneMute[lane], "Drums");
            }
            x += keyW + pad;
            ImGui::SetCursorScreenPos(ImVec2(x, cy - keyH * 0.5f));
            if (DeskParts::Key("S##s", "S", n->laneSolo[lane], tok::U32(tok::desk_led_yellow), ImVec2(keyW, keyH)))
            {
               n->laneSolo[lane] = !n->laneSolo[lane];
               PanelKit::UndoOnToggle(&n->laneSolo[lane], "Drums");
            }
            x += keyW + pad;
            DeskParts::ConsoleMeter(x, y, meterW, rowH, LaneLit(n, lane));
            ImGui::PopID();
         }
      }

      // ---- step keys ---------------------------------------------------------------------------------
      struct GridGeom
      {
         float x0 = 0.0f, cellW = 0.0f;
         int cols = 0;
         float X(int c) const { return x0 + (float)c * (cellW + kCellGap) + (float)(c / 4) * kGroupGap; }
         int ColAt(float mx) const
         {
            for (int c = 0; c < cols; c++)
               if (mx < X(c) + cellW + kCellGap * 0.5f + ((c % 4) == 3 ? kGroupGap * 0.5f : 0.0f))
                  return c;
            return cols;
         }
      };

      void DrawGrid(GraphNode* gn, DrumSequencerNode* n, ImVec2 p, float w, float rowH)
      {
         (void)gn;
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const int N = std::clamp(n->numSteps, 1, kMaxSteps);
         int maxLen = N;
         for (int l = 0; l < kLanes; l++)
            maxLen = std::max(maxLen, n->LaneStepCount(l));
         const bool paged = maxLen > kPageSteps;
         n->editPage = paged ? std::clamp(n->editPage, 0, 1) : 0;
         const int base = n->editPage * kPageSteps;
         GridGeom g;
         g.cols = paged ? kPageSteps : maxLen;
         g.x0 = p.x;
         // Cells are sized for a full page of 16, so a shorter pattern keeps the same keys.
         g.cellW = std::clamp((w - kCellGap * (float)(kPageSteps - 1) - kGroupGap * (float)((kPageSteps - 1) / tok::drum_grid_ratio)) / (float)kPageSteps,
                              kCellW, kCellWMax);
         const int play = PlayStep(n);
         const float gridY = p.y + kRulerH;
         const float gridH = (float)kLanes * (rowH + kRowGap) - kRowGap;

         // Ruler: step numbers, beat starts brighter; the playing step gets an accent bar.
         for (int c = 0; c < g.cols; c++)
         {
            const int s = base + c;
            const float x0 = g.X(c);
            const bool inPat = s < maxLen, now = s == play, beat = s % 4 == 0;
            char num[16];
            snprintf(num, sizeof num, "%d", s + 1);
            const float rfs = tok::type_caption;
            const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(rfs, FLT_MAX, 0.0f, num);
            if (g.cellW >= ts.x + tok::space_0_5 || beat)
               // ui-content-begin: instrument picture: the step pattern
               dl->AddText(ImGui::GetFont(), rfs, ImVec2(x0 + (g.cellW - ts.x) * 0.5f, p.y + tok::space_0_5), DeskParts::Ink((beat || now ? tok::drum_grid_shade_md : tok::drum_grid_shade_sm) * (inPat ? tok::drum_grid_shade_lg : tok::drum_grid_shade_xs) / 255), num);
            // engraved tick under the number, longer on the beat (like the fader scale)
            dl->AddLine(ImVec2(x0 + g.cellW * 0.5f, p.y + tok::space_0_75 + rfs), ImVec2(x0 + g.cellW * 0.5f, p.y + tok::space_0_75 + rfs + (beat ? tok::drum_grid_lg : tok::drum_grid_sm)),
                        DeskParts::Ink(inPat ? (beat ? tok::drum_in_pat_shade_lg : tok::drum_in_pat_shade_sm) : tok::drum_line_shade), tok::drum_grid_stroke);
               // ui-content-end
            // Chase light: one LED per step, the playing one lit (TR step LEDs).
            if (inPat)
            {
               const ImU32 chase = tok::U32(tok::desk_led_red);
               const ImVec2 lc(x0 + g.cellW * 0.5f, p.y + kRulerH - tok::space_1);
               // ui-content-begin: instrument picture: the step pattern
               dl->AddCircleFilled(lc, tok::drum_grid_r, DeskParts::Tint(chase, tok::drum_dot_alpha), tok::drum_grid_segments);
               // ui-content-end
               if (now)
               {
                  // ui-content-begin: instrument picture: the step pattern
                  dl->AddCircleFilled(lc, tok::drum_dot_r, tok::U32(tok::desk_led_red, tok::drum_dot_alpha_u8), tok::drum_dot_segments);
                  dl->AddCircleFilled(lc, tok::drum_grid_r, chase, tok::drum_grid_segments);
                  // ui-content-end
               }
            }
         }

         // One hit target for the whole grid; the key under the mouse is worked out here.
         ImGui::SetCursorScreenPos(ImVec2(p.x, gridY));
         UiInteract::Hit("##drumgrid", ImVec2(std::max(1.0f, w), gridH), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
         const bool gridHovered = ImGui::IsItemHovered();
         const ImVec2 m = ImGui::GetIO().MousePos;
         auto cellAt = [&](int& lane, int& step) {
            const int c = g.ColAt(m.x);
            const int l = (int)std::floor((m.y - gridY) / (rowH + kRowGap));
            lane = std::clamp(l, 0, kLanes - 1);
            step = base + std::clamp(c, 0, g.cols - 1);
            return m.x >= p.x && c < g.cols && l >= 0 && l < kLanes && step < n->LaneStepCount(lane);
         };
         int hl = -1, hs = -1;
         const bool overCell = (gridHovered || sDrag.mode != Drag::None) && cellAt(hl, hs);
         const ImGuiIO& io = ImGui::GetIO();

         if (ImGui::IsItemActivated() && overCell && io.KeyShift && !MenuParts::RightPressed())
         {
            // Shift-click: open the key on the Step page (Elektron: hold TRIG), no edit.
            sLane = hl;
            sStep = hs;
            sTab = kTabStep;
         }
         else if (ImGui::IsItemActivated() && overCell)
         {
            PushUndoCheckpoint("Drums steps");
            float& v = n->stepVel[hl][hs];
            sDrag = { Drag::None, hl, hs, v, m.y };
            sLane = hl;
            sStep = hs;
            if (MenuParts::RightPressed())
            {
               sDrag.mode = Drag::Erase;
               v = 0.0f;
            }
            else if (io.KeyAlt) // accent toggle
               v = v >= 0.99f ? kDefaultVel : 1.0f;
            else if (v > 0.0f)
               sDrag.mode = Drag::Pending;
            else
            {
               sDrag.mode = Drag::PaintOn;
               v = kDefaultVel;
            }
         }
         if (ImGui::IsItemActive() && sDrag.mode != Drag::None)
         {
            const bool sameCell = overCell && hl == sDrag.lane && hs == sDrag.step;
            if (sDrag.mode == Drag::Pending)
            {
               if (sameCell && std::fabs(m.y - sDrag.startY) > tok::drum_grid_limit)
                  sDrag.mode = Drag::Velocity;
               else if (overCell && !sameCell)
               {
                  sDrag.mode = Drag::PaintOff;
                  n->stepVel[sDrag.lane][sDrag.step] = 0.0f;
               }
            }
            if (sDrag.mode == Drag::Velocity)
            {
               float& v = n->stepVel[sDrag.lane][sDrag.step];
               v = std::clamp(sDrag.startVel + (sDrag.startY - m.y) * tok::drum_s_v, 0.05f, 1.0f);
               Tip::Show("%s %s%s", T("velocity"), UiFmt::F2(v).c, v >= 0.99f ? T("  (accent)") : "");
            }
            else if (overCell && (sDrag.mode == Drag::PaintOn || sDrag.mode == Drag::PaintOff || sDrag.mode == Drag::Erase))
            {
               float& v = n->stepVel[hl][hs];
               if (sDrag.mode == Drag::PaintOn)
                  v = v > 0.0f ? v : kDefaultVel;
               else
                  v = 0.0f;
            }
         }
         if (sDrag.mode != Drag::None && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Right))
         {
            if (sDrag.mode == Drag::Pending)
               n->stepVel[sDrag.lane][sDrag.step] = 0.0f; // a plain click on a lit step
            sDrag = {};
         }
         if (gridHovered && sDrag.mode == Drag::None)
            HelpTip("%s", T("Click: key on/off. Drag: paint. Drag up/down on a lit key: velocity.\nAlt-click: accent. Right-drag: erase. Shift-click: open on the Step page."));

         // Keys: raised caps on a recessed tray. A lit key glows in the accent, brightness = velocity;
         // a top line = accent; the bar under the cap shows nudge.
         const ImU32 badgeText = ImGui::GetColorU32(tok::V4(tok::drum_badge_text_shade));
         for (int lane = 0; lane < kLanes; lane++)
         {
            const float y0 = gridY + (float)lane * (rowH + kRowGap);
            const int len = n->LaneStepCount(lane);
            const int lanePlay = PlayStep(n, lane);
            for (int c = 0; c < g.cols; c++)
            {
               const int s = base + c;
               const float x0 = g.X(c);
               const ImVec2 cMin(x0, y0), cMax(x0 + g.cellW, y0 + rowH);
               if (s >= len)
               {
                  // ui-content-begin: instrument picture: the step pattern
                  dl->AddRectFilled(cMin, cMax, DeskParts::Lo(tok::drum_lo_alpha), tok::drum_grid_radius);
                  // ui-content-end
                  continue;
               }
               const bool hov = overCell && hl == lane && hs == s;
               const bool now = s == lanePlay;
               const float vel = n->stepVel[lane][s];
               const bool pressed = hov && sDrag.mode != Drag::None;
               // Desk keys: a raised cap with an LED bar; the bar glows in the lane colour, brightness = velocity.
               if (vel > 0.0f)
               {
                  const bool accent = vel >= 0.99f;
                  const float prob = n->stepProb[lane][s];
                  const float lit = std::clamp((0.45f + 0.55f * vel) * (prob < 1.0f ? 0.5f + 0.5f * prob : 1.0f), 0.0f, 1.0f);
                  DeskParts::KeyCap(dl, cMin, cMax, hov, pressed, lit, kTrLed, nullptr, true, 0.0f, TrKey(s, 0.75f + 0.35f * lit));
                  if (now)
                  {
                     // ui-content-begin: instrument picture: the step pattern
                     dl->AddRectFilled(cMin, cMax, DeskParts::Ink(tok::drum_fill_shade), tok::drum_grid_radius);
                     dl->AddRect(cMin, cMax, DeskParts::Ink(), tok::drum_grid_radius, 0, tok::drum_outline_stroke);
                     // ui-content-end
                  }
                  const float nudge = n->stepNudge[lane][s];
                  if (std::fabs(nudge) > 0.001f)
                  {
                     const float cx = (x0 + cMax.x) * 0.5f + nudge * (g.cellW - tok::space_1_5);
                     // ui-content-begin: instrument picture: the step pattern
                     dl->AddRectFilled(ImVec2(cx - tok::space_0_5, cMax.y - tok::drum_grid_gap), ImVec2(cx + tok::space_0_5, cMax.y - tok::space_0_75), ImGui::GetColorU32(tok::V4(tok::drum_grid_shade)), 1.0f);
                     // ui-content-end
                  }
                  if (accent)
                     // ui-content-begin: instrument picture: the step pattern
                     dl->AddRectFilled(ImVec2(x0 + tok::space_0_75, cMax.y - tok::drum_fill_y), ImVec2(cMax.x - tok::space_0_75, cMax.y - tok::space_0_5), ImGui::GetColorU32(tok::V4(tok::drum_grid_shade)), 1.0f);
                     // ui-content-end
                  const int cond = n->stepCond[lane][s];
                  char badge[8] = "";
                  if (cond != 0)
                     snprintf(badge, sizeof badge, "%s", DrumSequencerNode::CondName(cond));
                  else if (prob < 1.0f)
                     snprintf(badge, sizeof badge, "%s", UiFmt::Pct((int)std::lround(prob * 100.0f)).c);
                  if (badge[0] != '\0')
                  {
                     UiType::Scope bs(UiType::Size::Caption, UiType::Weight::Semibold);
                     const ImVec2 bsz = ImGui::CalcTextSize(badge);
                     if (bsz.x + tok::space_1 <= g.cellW && bsz.y + tok::space_2 <= rowH)
                        // ui-content-begin: instrument picture: the step pattern
                        dl->AddText(ImVec2(x0 + tok::space_0_75, cMax.y - bsz.y - tok::space_0_75), badgeText, badge);
                     else
                        dl->AddTriangleFilled(ImVec2(cMax.x - tok::space_1_5, cMax.y - 1.0f), ImVec2(cMax.x - 1.0f, cMax.y - 1.0f),
                                              ImVec2(cMax.x - 1.0f, cMax.y - tok::space_1_5), badgeText);
                        // ui-content-end
                  }
               }
               else
               {
                  DeskParts::KeyCap(dl, cMin, cMax, hov, pressed, 0.0f, kTrLed, nullptr, true, 0.0f, TrKey(s, 0.38f));
                  if (now)
                  {
                     // ui-content-begin: instrument picture: the step pattern
                     dl->AddRectFilled(cMin, cMax, DeskParts::Ink(tok::drum_line_shade), tok::drum_grid_radius);
                     dl->AddRect(cMin, cMax, DeskParts::Ink(tok::drum_outline_shade_lg), tok::drum_grid_radius, 0, tok::drum_outline_stroke);
                     // ui-content-end
                  }
               }
               if (sTab == kTabStep && lane == sLane && s == sStep)
                  // ui-content-begin: instrument picture: the step pattern
                  dl->AddRect(ImVec2(cMin.x - tok::drum_outline_x, cMin.y - tok::drum_outline_x), ImVec2(cMax.x + tok::drum_outline_x, cMax.y + tok::drum_outline_x), ImGui::GetColorU32(ImGuiCol_Text), tok::drum_outline_radius, 0, tok::drum_outline_stroke);
                  // ui-content-end
            }
         }
      }

      // ---- inspector ---------------------------------------------------------------------------------
      // Knobs in a row of `count` equal cells across the inspector, captions underneath.
      struct KnobRow
      {
         float x0, y, cell;
         int i = 0;
         KnobRow(int count)
         {
            x0 = ImGui::GetCursorScreenPos().x;
            y = ImGui::GetCursorScreenPos().y;
            cell = Ui::AvailW() / (float)count;
         }
         // A desk pot with its CAPS caption and a green readout plate under it. No undo step here.
         bool Raw(const char* label, float* v, float lo, float hi, const char* fmt, ImU32 col, bool bipolar = false)
         {
            const float cx = x0 + cell * (float)i++;
            ImGui::SetCursorScreenPos(ImVec2(cx, y));
            char tag[32], id[48], buf[32];
            snprintf(id, sizeof id, "##pot%s", label);
            size_t k = 0;
            for (; label[k] != '\0' && k + 1 < sizeof tag; k++)
               tag[k] = (char)toupper((unsigned char)label[k]);
            tag[k] = '\0';
            const bool ch = DeskParts::Pot(id, v, lo, hi, bipolar, cell, col, tag);
            snprintf(buf, sizeof buf, fmt, *v);
            const float pw = std::min(cell - tok::space_1, 62.0f);
            DeskParts::Plate(ImGui::GetWindowDrawList(), ImVec2(cx + (cell - pw) * 0.5f, y + DeskParts::kPotRowH + tok::space_0_5), pw, buf);
            return ch;
         }
         void Knob(const char* label, float* v, float lo, float hi, const char* fmt, ImU32 col, bool bipolar = false)
         {
            const float before = *v;
            Raw(label, v, lo, hi, fmt, col, bipolar);
            UndoOnActivate(v, before);
         }
         void End()
         {
            ImGui::SetCursorScreenPos(ImVec2(x0, y + DeskParts::kPotRowH + DeskParts::kPlateH + tok::space_0_5 + tok::space_1));
            Ui::Settle();
         }
      };

      // Desk keys for the inspector: legend in CAPS, LED lit when `on`.
      bool DeskKey(const char* label, bool on, float minW, float h)
      {
         char legend[40];
         size_t k = 0;
         for (; label[k] != '\0' && !(label[k] == '#' && label[k + 1] == '#') && k + 1 < sizeof legend; k++)
            legend[k] = (char)toupper((unsigned char)label[k]);
         legend[k] = '\0';
         const float w = std::max(minW, ImGui::CalcTextSize(legend).x + tok::space_4);
         return DeskParts::Key(label, legend, on, Accent(1.0f), ImVec2(w, h > 0.0f ? h : tok::drum_desk_key_y));
      }

      void DrawLaneInspector(GraphNode* gn, DrumSequencerNode* n)
      {
         const int lane = std::clamp(sLane, 0, kLanes - 1);
         const ImU32 col = NodeColor(gn);
         ImGui::PushID(lane);
         char title[64];
         snprintf(title, sizeof title, "%s %d  %s", T("Lane"), lane + 1, LaneName(n, lane).c_str());
         SectionCard::Begin(title);
         const float w = Ui::AvailW();
         float pos[DrumSequencerNode::kVoicesPerLane], amp[DrumSequencerNode::kVoicesPerLane];
         n->LaneCursors(lane, pos, amp);
         WaveCursor cursors[DrumSequencerNode::kVoicesPerLane];
         for (int v = 0; v < DrumSequencerNode::kVoicesPerLane; v++)
            cursors[v] = { pos[v], amp[v] };
         const float s0 = n->laneStart[lane], e0 = n->laneEnd[lane];
         const TrimWaveInput in = DrawTrimWave("##lanewave", n->lanePeaks[lane], &n->laneStart[lane], &n->laneEnd[lane], w, 84.0f, cursors,
                                               DrumSequencerNode::kVoicesPerLane, -1.0f, T("No sample · drop or click"));
         if (n->lanePeaks[lane].Empty() && in.activated)
         {
            const std::string path = Platform::OpenAudioDialog();
            if (!path.empty())
            {
               PushUndoCheckpoint("Drums load sample");
               n->LoadFileToLane(lane, path);
            }
         }
         else if (in.activated)
            Hit(n, lane, kDefaultVel);
         // One undo step per handle drag: checkpoint the values from before its first move.
         static bool sTrimming = false;
         if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
            sTrimming = false;
         if ((n->laneStart[lane] != s0 || n->laneEnd[lane] != e0) && !sTrimming)
         {
            sTrimming = true;
            const float s1 = n->laneStart[lane], e1 = n->laneEnd[lane];
            n->laneStart[lane] = s0;
            n->laneEnd[lane] = e0;
            PushUndoCheckpoint("Drums trim");
            n->laneStart[lane] = s1;
            n->laneEnd[lane] = e1;
         }
         const float bw = (w - tok::drum_lane_inspector_ratio * tok::space_1) / tok::drum_bw_ratio;
         if (DeskKey(T("Play"), false, bw, 0.0f))
            Hit(n, lane, kDefaultVel);
         Ui::SameRow(Ui::Space::S1);
         if (DeskKey(T("Load"), false, bw, 0.0f))
         {
            const std::string path = Platform::OpenAudioDialog();
            if (!path.empty())
            {
               PushUndoCheckpoint("Drums load sample");
               n->LoadFileToLane(lane, path);
            }
         }
         Ui::SameRow(Ui::Space::S1);
         if (DeskKey(T("Clear"), false, bw, 0.0f))
         {
            PushUndoCheckpoint("Drums clear sample");
            n->ClearLane(lane);
         }
         const std::string& status = n->LaneStatus(lane);
         if (!status.empty())
            ImGui::TextDisabled("%s", status.c_str());

         SectionCard::Begin(T("Sound"));
         {
            KnobRow r(4);
            r.Knob("tune", &n->lanePitch[lane], params::DrumSequencer::lane_pitch_lo, params::DrumSequencer::lane_pitch_hi, "%+.1f st", col, true);
            r.Knob("fine", &n->laneFineTune[lane], params::DrumSequencer::lane_fine_tune_lo, params::DrumSequencer::lane_fine_tune_hi, "%+.0f c", col, true);
            r.Knob("decay", &n->laneDecay[lane], 0.0f, 1.0f, "%.2f", col);
            r.Knob("attack", &n->laneTransient[lane], -1.0f, 1.0f, "%+.2f", col, true);
            r.End();
         }
         {
            KnobRow r(4);
            r.Knob("level", &n->laneVolume[lane], 0.0f, 1.0f, "%.2f", col);
            r.Knob("pan", &n->lanePan[lane], -1.0f, 1.0f, "%+.2f", col, true);
            r.Knob("acc tune", &n->laneAccentPitch[lane], params::DrumSequencer::lane_accent_pitch_lo, params::DrumSequencer::lane_accent_pitch_hi, "%+.1f st", col, true);
            r.Knob("acc level", &n->laneAccentLevel[lane], params::DrumSequencer::lane_accent_level_lo, params::DrumSequencer::lane_accent_level_hi, "%+.1f dB", col);
            r.End();
         }

         SectionCard::Begin(T("Shape"));
         {
            KnobRow r(3);
            float len = (float)n->laneSteps[lane];
            const int before = n->laneSteps[lane];
            r.Raw("length", &len, 0.0f, (float)kMaxSteps, n->laneSteps[lane] == 0 ? "pattern" : "%.0f", col);
            n->laneSteps[lane] = std::clamp((int)std::lround(len), 0, kMaxSteps);
            UndoOnActivate(&n->laneSteps[lane], before);
            if (ImGui::IsItemHovered())
               HelpTip("%s", T("Lane length. 0 follows the pattern; other lengths loop on their own (polymeter)"));
            const bool filt = n->laneFilter[lane] != 0;
            if (!filt)
               ImGui::BeginDisabled();
            r.Knob("cutoff", &n->laneCutoff[lane], 0.0f, 1.0f, "%.2f", col);
            r.Knob("reso", &n->laneReso[lane], 0.0f, 1.0f, "%.2f", col);
            if (!filt)
               ImGui::EndDisabled();
            r.End();
         }
         SectionCard::RowLabel(T("Filter"));
         static const char* kFilt[3] = { "off##f0", "LP##f1", "HP##f2" };
         for (int f = 0; f < 3; f++)
         {
            if (f > 0)
               Ui::SameRow(Ui::Space::S0_25);
            if (DeskKey(kFilt[f], n->laneFilter[lane] == f, tok::drum_desk_key_min_w_md, tok::control_h) && n->laneFilter[lane] != f)
            {
               PushUndoCheckpoint("Drums filter");
               n->laneFilter[lane] = f;
            }
         }
         SectionCard::RowLabel(T("Play"));
         if (DeskKey(T("Reverse"), n->laneReverse[lane], tok::drum_desk_key_min_w_lg, tok::control_h))
         {
            PushUndoCheckpoint("Drums reverse");
            n->laneReverse[lane] = !n->laneReverse[lane];
         }

         SectionCard::Begin(T("Lane"));
         SectionCard::RowLabel(T("Choke"));
         static const char* kChoke[4] = { "off##c0", "1##c1", "2##c2", "3##c3" };
         for (int c = 0; c < 4; c++)
         {
            if (c > 0)
               Ui::SameRow(Ui::Space::S0_25);
            if (DeskKey(kChoke[c], n->laneChoke[lane] == c, tok::drum_desk_key_min_w_sm, tok::control_h) && n->laneChoke[lane] != c)
            {
               PushUndoCheckpoint("Drums choke");
               n->laneChoke[lane] = c;
            }
         }
         if (ImGui::IsItemHovered())
            HelpTip("%s", T("Lanes in one choke group cut each other off (closed hat stops the open hat)"));
         SectionCard::RowLabel(T("Mix"));
         if (DeskParts::Key("M##im", "M", n->laneMute[lane], tok::U32(tok::desk_led_red), ImVec2(tok::control_h, tok::control_h)) && (n->laneMute[lane] = !n->laneMute[lane], true))
            PanelKit::UndoOnToggle(&n->laneMute[lane], "Drums");
         Ui::SameRow(Ui::Space::S0_25);
         if (DeskParts::Key("S##is", "S", n->laneSolo[lane], tok::U32(tok::desk_led_yellow), ImVec2(tok::control_h, tok::control_h)) && (n->laneSolo[lane] = !n->laneSolo[lane], true))
            PanelKit::UndoOnToggle(&n->laneSolo[lane], "Drums");
         ImGui::PopID();
      }

      // The groove library by category, then My grooves (the .mid folder).
      std::vector<std::string>& GrooveFiles()
      {
         static std::vector<std::string> sFiles;
         return sFiles;
      }

      // The groove library menu, opened by the header face or the Kit page's picker.
      void DrawGrooveMenu(DrumSequencerNode* n)
      {
         if (!MenuParts::BeginPopup("##drumGroove"))
            return;
         const std::vector<std::string>& sFiles = GrooveFiles();
         int count = 0, nc = 0;
         const DrumPatterns::Groove* all = DrumPatterns::All(count);
         const char* const* cats = DrumPatterns::Categories(nc);
         for (int c = 0; c < nc; c++)
         {
            if (!MenuParts::SubMenu(cats[c]))
               continue;
            for (int i = 0; i < count; i++)
               if (std::string(all[i].category) == cats[c])
                  if (MenuParts::Item((std::string(all[i].name) + "##g" + std::to_string(i)).c_str(), nullptr, n->patternName == all[i].name))
                     ApplyDrumGroove(n, i, n->patternPart);
            ImGui::EndMenu();
         }
         MenuParts::Separator();
         if (MenuParts::SubMenu(L("My grooves")))
         {
            for (size_t f = 0; f < sFiles.size(); f++)
            {
               const std::string stem = DrumGrooveStem(sFiles[f]);
               if (MenuParts::Item((stem + "##f" + std::to_string(f)).c_str(), nullptr, n->patternName == stem))
                  ApplyDrumGrooveFile(n, sFiles[f]);
            }
            if (!sFiles.empty())
               MenuParts::Separator();
            if (MenuParts::Item(L("Open grooves folder")))
               RevealDrumGrooveDir();
            ImGui::EndMenu();
         }
         MenuParts::EndPopup();
      }

      void DrawGroovePicker(DrumSequencerNode* n, float w)
      {
         const char* face = n->patternName.empty() ? T("Pick a groove") : n->patternName.c_str();
         if (DeskKey((std::string(face) + "##groove").c_str(), false, w, tok::control_h))
            ImGui::OpenPopup("##drumGroove");
         if (ImGui::IsItemHovered())
            HelpTip("%s", T("Replaces the pattern, rate, swing and steps; fills empty lanes from the kit"));
         if (ImGui::IsItemActivated())
            GrooveFiles() = ScanDrumGrooveFiles();
         DrawGrooveMenu(n);
      }

      void DrawKitInspector(GraphNode* gn, DrumSequencerNode* n)
      {
         const ImU32 col = NodeColor(gn);
         SectionCard::Begin(T("Groove"));
         const float w = Ui::AvailW();
         DrawGroovePicker(n, w);
         int count = 0, current = -1;
         const DrumPatterns::Groove* all = DrumPatterns::All(count);
         for (int i = 0; i < count && current < 0; i++)
            if (n->patternName == all[i].name)
               current = i;
         SectionCard::RowLabel(T("Part"));
         if (current < 0)
            ImGui::BeginDisabled();
         static const char* kParts[3] = { "A##pa", "B##pb", "C##pc" };
         for (int p = 0; p < 3; p++)
         {
            if (p > 0)
               Ui::SameRow(Ui::Space::S0_25);
            if (DeskKey(kParts[p], current >= 0 && n->patternPart == p, tok::drum_desk_key_min_w_sm, tok::control_h) && current >= 0)
               ApplyDrumGroove(n, current, p);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
               HelpTip("%s", DrumPatterns::PartName(p));
         }
         if (current < 0)
            ImGui::EndDisabled();

         SectionCard::Begin(T("Pattern"));
         SectionCard::RowLabel(T("Rate"));
         if (DeskKey((std::string(MusicTime::RateDivisionName(n->rate)) + "##rate").c_str(), false, -1.0f, tok::control_h))
            ImGui::OpenPopup("##drumRate");
         if (MenuParts::BeginPopup("##drumRate"))
         {
            const std::vector<std::string>& rates = MusicTime::RateDivisionList();
            for (int i = 0; i < (int)rates.size(); i++)
               if (MenuParts::Item(rates[i].c_str(), nullptr, i == n->rate) && i != n->rate)
               {
                  PushUndoCheckpoint("Drums rate");
                  n->rate = i;
               }
            MenuParts::EndPopup();
         }
         {
            KnobRow r(3);
            float steps = (float)n->numSteps;
            const int before = n->numSteps;
            r.Raw("steps", &steps, 1.0f, (float)kMaxSteps, "%.0f", col);
            n->numSteps = std::clamp((int)std::lround(steps), 1, kMaxSteps);
            UndoOnActivate(&n->numSteps, before);
            if (ImGui::IsItemHovered())
               HelpTip("%s %d", T("steps"), n->numSteps);
            r.Knob("swing", &n->swing, 0.0f, 1.0f, "%.2f", col);
            r.Knob("output", &n->volume, 0.0f, 1.0f, "%.2f", col);
            r.End();
         }

         SectionCard::Begin(T("All lanes"));
         {
            KnobRow r(4);
            r.Knob("attack", &n->globalTransient, -1.0f, 1.0f, "%+.2f", col, true);
            r.Knob("decay", &n->globalDecay, -1.0f, 1.0f, "%+.2f", col, true);
            r.Knob("tune", &n->globalPitch, params::DrumSequencer::global_pitch_lo, params::DrumSequencer::global_pitch_hi, "%+.1f st", col, true);
            r.Knob("pan", &n->globalPan, -1.0f, 1.0f, "%+.2f", col, true);
            r.End();
         }
         const float bw = (w - tok::space_1) * 0.5f;
         if (DeskKey(T("Randomise"), false, bw, 0.0f))
         {
            PushUndoCheckpoint("Drums randomise");
            n->Randomize();
         }
         Ui::SameRow(Ui::Space::S1);
         if (DeskKey(T("Clear"), false, bw, 0.0f))
         {
            PushUndoCheckpoint("Drums clear");
            n->ClearPattern();
         }
      }

      // The selected key's trig: velocity, chance, micro timing, condition (Elektron trig page).
      void DrawStepInspector(GraphNode* gn, DrumSequencerNode* n)
      {
         const int lane = std::clamp(sLane, 0, kLanes - 1);
         const int s = std::clamp(sStep, 0, kMaxSteps - 1);
         const ImU32 col = NodeColor(gn);
         ImGui::PushID(lane * kMaxSteps + s);
         char title[64];
         snprintf(title, sizeof title, "%s %d  %s %d", T("Step"), s + 1, T("lane"), lane + 1);
         SectionCard::Begin(title);
         const float w = Ui::AvailW();
         float& vel = n->stepVel[lane][s];
         if (vel <= 0.0f)
         {
            if (DeskKey(T("Turn on"), false, w, tok::control_h))
            {
               PushUndoCheckpoint("Drums steps");
               vel = kDefaultVel;
            }
            ImGui::PopID();
            return;
         }
         {
            KnobRow r(3);
            r.Knob("velocity", &vel, params::drum::vel_lo, params::drum::vel_hi, "%.2f", col);
            float pct = n->stepProb[lane][s] * 100.0f;
            const float before = n->stepProb[lane][s];
            r.Raw("chance", &pct, 0.0f, 100.0f, "%.0f%%", col);
            n->stepProb[lane][s] = std::clamp(std::round(pct) / 100.0f, 0.0f, 1.0f);
            UndoOnActivate(&n->stepProb[lane][s], before);
            if (ImGui::IsItemHovered())
               HelpTip("%s", T("Chance the hit plays each time round"));
            r.Knob("nudge", &n->stepNudge[lane][s], params::DrumSequencer::step_nudge_lo, params::DrumSequencer::step_nudge_hi, "%+.2f", col, true);
            r.End();
         }
         SectionCard::Begin(T("Condition"));
         const float cw = (w - tok::drum_step_inspector_ratio * 1.0f) / tok::drum_cw_ratio;
         for (int c = 0; c < DrumSequencerNode::kNumConds; c++)
         {
            // Rows: none + Fill pair + 1st pair | 1:2 2:2 1:3 2:3 3:3 | 1:4 .. 4:4
            const bool rowStart = c == 0 || c == 5 || c == 10;
            if (!rowStart)
               Ui::SameRow(Ui::Space::S0_25);
            char id[24];
            snprintf(id, sizeof id, "%s##cd%d", DrumSequencerNode::CondName(c), c);
            if (DeskKey(id, n->stepCond[lane][s] == c, cw, tok::control_h) && n->stepCond[lane][s] != c)
            {
               PushUndoCheckpoint("Drums condition");
               n->stepCond[lane][s] = c;
            }
         }
         if (DeskKey(T("Reset trig"), false, w, 0.0f))
         {
            PushUndoCheckpoint("Drums reset trig");
            n->stepProb[lane][s] = 1.0f;
            n->stepCond[lane][s] = 0;
            n->stepNudge[lane][s] = 0.0f;
         }
         ImGui::PopID();
      }

      void DrawInspector(GraphNode* gn, DrumSequencerNode* n, ImVec2 at, ImVec2 size)
      {
         ImGui::SetCursorScreenPos(at);
         ImDrawList* pdl = ImGui::GetWindowDrawList();
         DeskParts::Chassis(pdl, ImVec2(at.x - tok::space_1, at.y - tok::space_1), ImVec2(at.x + size.x + tok::space_1, at.y + size.y));
         ImGui::BeginChild("##drumInspector", size, ImGuiChildFlags_AlwaysUseWindowPadding, 0);
         UiDensity::Compact compact;
         // Text and cards inside the desk use the desk tones (light desk in light mode).
         Ui::PushTextTone(DeskParts::Ink(tok::drum_text_shade));
         ImGui::PushStyleColor(ImGuiCol_TextDisabled, DeskParts::Ink(tok::drum_text_disabled_shade));
         SectionCard::S().desk = true;
         SectionCard::S().deskCap = NodeColor(gn);
         SectionCard::BeginWindow();
         if (sTab == kTabKit)
            DrawKitInspector(gn, n);
         else if (sTab == kTabStep)
            DrawStepInspector(gn, n);
         else
            DrawLaneInspector(gn, n);
         SectionCard::EndWindow();
         SectionCard::S().desk = false;
         ImGui::PopStyleColor(2);
         compact.End(); // before the child closes: the pushes were made inside it
         EndChildSafe();
      }

      void DrawEmpty(ImVec2 mn, ImVec2 mx)
      {
         EmptyState::DrawTo(ImGui::GetWindowDrawList(), mn, ImVec2(mx.x, mn.y + (mx.y - mn.y) * tok::drum_empty_ratio), T("No Drum Sequencer yet"));
         const char* label = T("New Drum Sequencer");
         const float w = ImGui::CalcTextSize(label).x + tok::drum_w_ratio * tok::space_3;
         ImGui::SetCursorScreenPos(ImVec2((mn.x + mx.x - w) * 0.5f, mn.y + (mx.y - mn.y) * tok::drum_empty_ratio));
         if (ActionButton::Draw(label, ImVec2(w, 0.0f), ActionButton::Kind::Primary))
            AddPage();
      }

      // Keys 1-8 play the pads while the pointer is over the panel.
      void DrawKeys(DrumSequencerNode* n)
      {
         if (n == nullptr || !gDrumClaimedKeys)
            return;
         const ImGuiIO& io = ImGui::GetIO();
         if (io.KeyCtrl || io.KeySuper)
            return;
         for (int l = 0; l < kLanes; l++)
            if (ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_1 + l), false))
            {
               sLane = l;
               Hit(n, l, io.KeyShift ? 1.0f : kDefaultVel);
            }
      }

      void DrawPanel()
      {
         ApplyPendingPageEdits();
         FollowCanvasSelection();
         const std::vector<GraphNode*> pages = CollectPages();
         const int current = CurrentPage(pages);
         const ImVec2 origin = ImGui::GetCursorScreenPos();
         const ImVec2 avail = Ui::Avail();
         DrawHeader(pages, current, origin, avail.x);

         const ImVec2 bodyMin(origin.x, origin.y + tok::control_h + tok::space_2);
         const ImVec2 bodyMax(origin.x + avail.x, origin.y + avail.y);
         GraphNode* gn = current >= 0 ? pages[current] : nullptr;
         DrumSequencerNode* n = DrumOf(gn);
         if (n == nullptr)
         {
            if (bodyMax.y > bodyMin.y)
               DrawEmpty(bodyMin, bodyMax);
         }
         else if (bodyMax.y - bodyMin.y > tok::drum_panel_limit)
         {
            const float bodyH = bodyMax.y - bodyMin.y;
            const float dt = ImGui::GetIO().DeltaTime;
            for (int l = 0; l < kLanes; l++)
               sPadFlash[l] = std::max(0.0f, sPadFlash[l] - dt * tok::motion_rate_pad_decay);
            // A fixed desk: labels, a grid of fixed keys (16 a page) and the inspector right beside it, the same size at
            // any panel width or height; a smaller panel shows less of it, a bigger one leaves room around it.
            const ImVec2 seqMin = bodyMin;
            const float seqH = bodyMax.y - seqMin.y;
            const float gridX0 = seqMin.x + kLabelW + tok::space_2;
            const int cols = kPageSteps;
            const bool inspector = true;
            const float inspW = kInspectorW;
            // The steps share the width left of the inspector; the lanes end where the steps end.
            const float gaps = kCellGap * (float)(cols - 1) + kGroupGap * (float)((cols - 1) / 4);
            const float freeW = bodyMax.x - gridX0 - tok::space_1 - tok::space_2 - tok::space_1 - inspW;
            const float cellW = std::clamp((freeW - gaps) / (float)cols, kCellW, kCellWMax);
            const float gridW = (float)cols * cellW + gaps;
            const float leftX1 = gridX0 + gridW + tok::space_1;
            const float rowH = kRowH;
            // What the panel needs around the grid, measured, so the layout can stop the panel at the grid's foot.
            gDrumPanelNaturalH = (gDrumPanelHeight - seqH) + kRulerH + (float)kLanes * kRowH + (float)(kLanes - 1) * kRowGap + tok::space_1_5;
            DeskParts::Chassis(ImGui::GetWindowDrawList(), ImVec2(seqMin.x - tok::space_1, seqMin.y - tok::space_1), ImVec2(leftX1 + tok::space_1, bodyMax.y));
            DeskParts::Screw(ImGui::GetWindowDrawList(), ImVec2(seqMin.x + 1.0f, seqMin.y + 1.0f));
            DeskParts::Screw(ImGui::GetWindowDrawList(), ImVec2(leftX1 - 1.0f, seqMin.y + 1.0f));
            DrawLabels(gn, n, seqMin, rowH, leftX1);
            DrawGrid(gn, n, ImVec2(gridX0, seqMin.y), gridW, rowH);
            if (inspector)
               DrawInspector(gn, n, ImVec2(leftX1 + tok::space_2 + tok::space_1, bodyMin.y), ImVec2(inspW, bodyH));
         }
         gDrumClaimedKeys = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && !ImGui::GetIO().WantTextInput;
         DrawKeys(n);
      }
   }

   // D10: the canvas node's "Open in Drum panel".
   void DrumPanelShowNode(int nodeIndex)
   {
      gDrumPanelOpen = true;
      GraphNode* gn = FindNodeByIndex(nodeIndex);
      sLastSelectedUid = SelectedNodeUid(); // the menu's own selection must not move the page again
      if (DrumOf(gn) != nullptr)
         sPageUid = gn->uid;
   }

   // The terminal's `node <node> drum ...`: the Drum panel's own Tools, Dock, Close and groove items, on this node.
   bool DrumPanelRun(int nodeIndex, const std::string& what, const std::string& arg, nlohmann::json& outResult, std::string& outError)
   {
      DrumSequencerNode* n = DrumOf(FindNodeByIndex(nodeIndex));
      if (n == nullptr)
      {
         outError = "drum wants a Drum Sequencer node";
         return false;
      }
      if (what == "open")
      {
         DrumPanelShowNode(nodeIndex);
         return true;
      }
      if (what == "close")
      {
         gDrumPanelOpen = false;
         return true;
      }
      if (what == "dock")
      {
         if (arg != "bottom" && arg != "top")
         {
            outError = "drum dock bottom|top";
            return false;
         }
         gDrumPanelDock = arg == "top" ? 3 : 0;
         return true;
      }
      if (what == "lanes")
      {
         if (arg != "all" && arg != "one")
         {
            outError = "drum lanes all|one";
            return false;
         }
         sFillAll = arg == "all";
         return true;
      }
      if (what == "fill")
      {
         // The Tools menu's items, applied to the panel's current lane (or every lane under lanes all).
         struct Named { const char* name; Fill f; };
         static const Named kNamed[] = {
            { "every1", Fill::Every1 },     { "every2", Fill::Every2 },   { "every4", Fill::Every4 },
            { "every8", Fill::Every8 },     { "offbeats", Fill::Offbeats }, { "euclid3", Fill::Euclid3 },
            { "euclid5", Fill::Euclid5 },   { "euclid7", Fill::Euclid7 }, { "rollup", Fill::RollUp },
            { "rolldown", Fill::RollDown }, { "rampvel", Fill::RampVel }, { "humanize", Fill::Humanize },
            { "shiftleft", Fill::ShiftLeft }, { "shiftright", Fill::ShiftRight }, { "reverse", Fill::Reverse },
            { "invert", Fill::Invert },     { "randomise", Fill::Randomise }, { "clear", Fill::Clear },
         };
         if (arg == "double")
         {
            if (n->numSteps * 2 > kMaxSteps)
            {
               outError = "drum fill double: the pattern is already full length";
               return false;
            }
            DoublePattern(n);
            return true;
         }
         for (const Named& e : kNamed)
            if (arg == e.name)
            {
               ApplyFill(n, e.f, e.name);
               return true;
            }
         outError = "drum fill every1|every2|every4|every8|offbeats|euclid3|euclid5|euclid7|rollup|rolldown|rampvel|humanize|shiftleft|shiftright|reverse|invert|randomise|clear|double";
         return false;
      }
      if (what == "grooves")
      {
         nlohmann::json names = nlohmann::json::array();
         for (const std::string& file : ScanDrumGrooveFiles())
            names.push_back(DrumGrooveStem(file));
         outResult = { { "grooves", names } };
         return true;
      }
      if (what == "groove")
      {
         for (const std::string& file : ScanDrumGrooveFiles())
            if (DrumGrooveStem(file) == arg)
            {
               ApplyDrumGrooveFile(n, file);
               return true;
            }
         outError = "no groove '" + arg + "' in the grooves folder (drum grooves lists them)";
         return false;
      }
      if (what == "folder")
      {
         RevealDrumGrooveDir();
         return true;
      }
      outError = "drum open|close|dock|lanes|fill|grooves|groove|folder";
      return false;
   }

   void DrawDrumPanelDocked(const char* id, const ImVec2& size)
   {
      const float kGrip = PanelFrame::kGap;
      const bool gripFirst = gDrumPanelDock != 3; // bottom: the grip sits on top
      ImGui::BeginChild(id, size, false);
      gDrumPanelRectMin = ImGui::GetWindowPos();
      gDrumPanelRectMax = ImVec2(gDrumPanelRectMin.x + ImGui::GetWindowSize().x, gDrumPanelRectMin.y + ImGui::GetWindowSize().y);
      gDrumClaimedKeys = false;
      const ImVec2 inner = Ui::Avail();
      auto grip = [&]()
      {
         UiInteract::Hit("##drumgrip", ImVec2(std::max(1.0f, inner.x), kGrip));
         DrawPanelSeam(false, gripFirst);
         if (ImGui::IsItemHovered() || ImGui::IsItemActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
         if (ImGui::IsItemActive())
            gDrumPanelHeight = std::max(tok::drum_docked_min, gDrumPanelHeight + (gripFirst ? -ImGui::GetIO().MouseDelta.y : ImGui::GetIO().MouseDelta.y));
         if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0))
            gDrumPanelHeight = gDrumPanelNaturalH; // double-click: fit the lanes
      };
      if (gripFirst)
         grip();
      const ImVec2 gap = ImGui::GetStyle().ItemSpacing;
      const ImVec2 cardSize(std::max(1.0f, inner.x), std::max(1.0f, inner.y - kGrip - gap.y));
      PanelFrame::Insets in;
      if (gripFirst)
         in.t = 0.0f;
      else
         in.b = 0.0f;
      PushDockedPanelStyle(/*isChild=*/true);
      PanelFrame::BeginCard("##drumpanelcontent", cardSize, in);
      PopDockedPanelStyle();
      DrawPanel();
      PanelFrame::EndCard();
      if (!gripFirst)
         grip();
      const ImVec2 savedSpacing = ImGui::GetStyle().ItemSpacing;
      ImGui::GetStyle().ItemSpacing = ImVec2(0.0f, 0.0f);
      EndChildSafe();
      ImGui::GetStyle().ItemSpacing = savedSpacing;
   }
}
