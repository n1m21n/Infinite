// Curve Editor panel (docs/plans/curve-editor/README.md §8.2-§8.7). Docks bottom or top; one page per
// MSEG node, following the canvas selection. The node is the model: every edit goes through MSEGNode and
// core/CurveEdit.h, and is a patch undo step. The panel keeps only its view: pages, zoom, tool and selection.
#include "app/frame/CanvasLink.h"
#include "app/graph/NodeParams.h"
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/UiInteract.h"
#include "app/ui/design/Keymap.h"
#include "app/panels/CurveEditorPanel.h"

#include "app/AppShared.h"
#include "app/ui/design/UiDensity.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/components/PanelKit.h"
#include "app/ui/design/components/ActionButton.h"
#include "app/ui/design/components/CheckBox.h"
#include "app/ui/design/components/EmptyState.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/ui/design/components/IconTile.h"
#include "app/ui/design/components/ReorderDrag.h"
#include "app/ui/design/components/FormParts.h"
#include "app/ui/design/components/MenuParts.h"
#include "app/ui/design/components/PagePicker.h"
#include "app/ui/design/components/PanelFrame.h"
#include "app/ui/design/components/SectionCard.h"
#include "app/ui/design/components/TimeRuler.h"
#include "app/ui/design/components/ToolCursor.h"
#include "app/ui/design/UiScope.h"
#include "audio/MusicTime.h"
#include "core/CurveEdit.h"
#include "core/CurveLibrary.h"
#include "core/CurveRecorder.h"
#include "core/Transport.h"
#include "platform/Platform.h"
#include "platform/AppPaths.h"
#include <filesystem>
#include <fstream>
#include "core/Modulation.h"
#include "nodes/ModulatorNodes.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "app/ui/design/components/Surface.h"
#include "app/ui/design/components/LayerParts.h"

namespace app
{
bool gCurveEditorOpen = false;
int gCurveEditorDock = 0;
float gCurveEditorHeight = tok::curve_editor_height;
float gCurveEditorWidth = tok::curve_editor_width;
bool gCurveEditorClaimedKeys = false;
ImVec2 gCurveEditorRectMin(0.0f, 0.0f), gCurveEditorRectMax(0.0f, 0.0f);
uint64_t gCurveAssignUid = 0;
bool gCurveRecordPicking = false;

namespace
{
   constexpr float kMinHeight = tok::dock_curve_min_h, kMinWidth = tok::curve_editor_min_width;
   constexpr float kIconW = tok::control_h, kSideW = UiDensity::kInspectorW + tok::curve_editor_side_w_ratio * tok::space_3, kRulerH = tok::curve_editor_ruler_h;
   constexpr float kPad = tok::space_2;     // graph edge to the 0 and 1 value lines
   constexpr float kHit = tok::hit_point;     // px a point or handle grabs from
   constexpr float kEraseR = tok::curve_editor_erase_r;  // px the eraser rubs out
   constexpr float kMinSpan = 1.0f / 512.0f;

   enum class Tool
   {
      Select,
      Hand,
      Pen,
      Draw,
      Line,
      Bend,
      Eraser,
      Stamp,
      Transform,
      Smooth,
      Count
   };

   enum class Drag
   {
      None,
      Points,
      Marquee,
      Pan,
      Handle,
      Stroke,
      Line,
      Bend,
      Erase,
      Stamp,
      Transform,
      Smooth
   };

   // Grid steps for the time bases that have no MusicTime table: seconds and frames.
   constexpr double kSecondSteps[] = { 0.01, 0.05, 0.1, 0.25, 0.5, 1.0 };
   constexpr const char* kSecondNames[] = { "10 ms", "50 ms", "0.1 s", "0.25 s", "0.5 s", "1 s" };
   constexpr double kFrameSteps[] = { 1.0, 5.0, 10.0, 0.0 }; // 0 = one second of frames (fps)
   constexpr const char* kFrameNames[] = { "1 frame", "5 frames", "10 frames", "1 s" };

   struct State
   {
      uint64_t page = 0;            // the MSEG node on show
      uint64_t lastSelected = 0;    // the canvas selection last followed
      std::vector<uint64_t> closed; // pages hidden from the strip (the nodes stay)
      bool ghost = false;           // other pages drawn faint behind this one
      bool motion = false;          // Motion pages (time in seconds or frames, XYZ groups) instead of Mod pages
      bool sideOpen = true;         // the properties column (N), as the 3D View's
      float v0 = 0.0f, v1 = 1.0f;   // the shape span on show
      float y0 = 0.0f, y1 = 1.0f;   // the value span on show
      Tool tool = Tool::Select;
      bool snap = true;
      int gridBeats = MusicTime::kSixteenth;
      int gridSeconds = 2, gridFrames = 0;   // ui-audit-ok: model default
      float thinning = 0.01f;       // Draw: how far (shape units) the points may stray from the stroke   // ui-audit-ok: model (curve thinning tolerance (model value))
      std::vector<int> sel;         // selected point indices, ascending
      size_t selCount = 0;          // the node's point count the selection was made against
      Drag drag = Drag::None;
      std::vector<MSEGNode::Point> base; // the points as the drag found them
      int grab = -1;                // the point (or segment, for Bend) under the press
      int handleSide = 0;           // Handle drag: -1 left, +1 right; 0 = both, mirrored (the Pen's pull)
      ImVec2 from {};
      float panV0 = 0.0f;
      std::vector<CurveEdit::XY> stroke;
      CurveEdit::XY lineFrom {};
      float bendBase = 0.0f, bendSign = 1.0f;
      bool strokePending = false;   // a press on the empty panel made this page: its stroke starts next frame
      int preset = 0, seed = 1, pulses = 5, steps = 8;   // ui-audit-ok: model default
      CurveEdit::Points userPreset;
      std::string presetName;
   };

   State& S()
   {
      static State s;
      return s;
   }

   int TargetCount(const GraphNode& gn);

   std::string ChosenName()
   {
      const State& s = S();
      if (s.preset < 0)
         return s.presetName;
      if (s.preset >= CurveLibrary::count)
         return ModShapes::MsegEaseName(s.preset - CurveLibrary::count);
      return CurveLibrary::presets[s.preset].name;
   }

   CurveEdit::Points ChosenShape()
   {
      State& s = S();
      if (s.preset < 0 && !s.userPreset.empty()) return s.userPreset;
      if (s.preset >= CurveLibrary::count)
      {
         CurveEdit::Points pts { {0,0,0}, {1,1,0} };
         pts[0].interp = ModShapes::kInterpEasing;
         pts[0].easing = (uint8_t)(s.preset-CurveLibrary::count);
         return pts;
      }
      return CurveLibrary::Make(s.preset, (uint32_t)s.seed, s.pulses, s.steps);
   }

   MSEGNode* AsMseg(GraphNode* gn) { return gn != nullptr ? dynamic_cast<MSEGNode*>(gn->node.get()) : nullptr; }

   // ---- shape library (§8.6): built-in shelves, the easings, and the user's own saves ("Mine")

   std::filesystem::path MineDir() { return AppPaths::FsPath(AppPaths::AppSupportDir() + "/curves"); }

   std::vector<std::string> MineNames()
   {
      std::vector<std::string> out;
      std::error_code ec;
      for (const auto& e : std::filesystem::directory_iterator(MineDir(), ec))
         if (e.path().extension() == ".curve")
            out.push_back(e.path().stem().u8string());
      std::sort(out.begin(), out.end());
      return out;
   }

   // A saved shape is the MSEG points text; the page decodes it, then its own points go back.
   bool LoadMine(MSEGNode& n, const std::string& name, CurveEdit::Points& out)
   {
      std::string text;
      if (FILE* f = AppPaths::OpenFile(AppPaths::AppSupportDir() + "/curves/" + name + ".curve", "rb"))
      {
         char buf[4096];
         for (size_t got; (got = std::fread(buf, 1, sizeof buf, f)) > 0;)
            text.append(buf, got);
         std::fclose(f);
      }
      if (text.empty())
         return false;
      const CurveEdit::Points keep = n.points;
      n.Decode(text);
      out = n.points;
      n.points = keep;
      return out.size() >= tok::curve_editor_load_mine_limit;
   }

   std::string SaveMine(const MSEGNode& n, const std::string& title)
   {
      std::error_code ec;
      std::filesystem::create_directories(MineDir(), ec);
      std::string base = title.empty() ? std::string("Curve") : title;
      for (char& c : base)
         if (c == '/' || c == '\\' || c == ':')
            c = ' ';
      std::string name = base;
      for (int i = 2; std::filesystem::exists(MineDir() / AppPaths::FsPath(name + ".curve"), ec); i++)
         name = base + " " + std::to_string(i);
      if (FILE* f = AppPaths::OpenFile(AppPaths::AppSupportDir() + "/curves/" + name + ".curve", "wb"))
      {
         const std::string text = n.Encode();
         std::fwrite(text.data(), 1, text.size(), f);
         std::fclose(f);
      }
      return name;
   }

   bool IsClosed(uint64_t uid) { return std::find(S().closed.begin(), S().closed.end(), uid) != S().closed.end(); }

   void Reopen(uint64_t uid) { S().closed.erase(std::remove(S().closed.begin(), S().closed.end(), uid), S().closed.end()); }

   std::vector<GraphNode*> Pages(bool includeClosed = false)
   {
      std::vector<GraphNode*> out;
      for (GraphNode& gn : gNodes)
         if (dynamic_cast<MSEGNode*>(gn.node.get()) != nullptr && (includeClosed || !IsClosed(gn.uid)))
            out.push_back(&gn);
      std::stable_sort(out.begin(), out.end(), [](GraphNode* a, GraphNode* b) {
         return AsMseg(a)->editorOrder < AsMseg(b)->editorOrder;
      });
      return out;
   }

   GraphNode* PageNode() { return S().page != 0 ? FindNodeByUid(S().page) : nullptr; }

   // A Motion page runs on clock time (seconds or frames) or is one channel of an XYZ group; a Mod page on beats or Hz.
   bool IsMotion(const MSEGNode& n)
   {
      return n.motionGroup != 0 || n.rateMode == MSEGNode::kRateSeconds || n.rateMode == MSEGNode::kRateFrames;
   }

   // The pages of the kind on show (Mod or Motion).
   std::vector<GraphNode*> ModePages()
   {
      std::vector<GraphNode*> out = Pages();
      out.erase(std::remove_if(out.begin(), out.end(), [](GraphNode* g) { return IsMotion(*AsMseg(g)) != S().motion; }), out.end());
      return out;
   }

   void ClearSelection()
   {
      S().sel.clear();
      S().selCount = 0;
   }

   void ShowPage(uint64_t uid)
   {
      State& s = S();
      Reopen(uid);
      if (uid != s.page)
      {
         s.page = uid;
         ClearSelection();
      }
      if (const MSEGNode* n = AsMseg(FindNodeByUid(uid)))
         s.motion = IsMotion(*n); // the switch follows the page shown
   }

   void FollowCanvasSelection()
   {
      State& s = S();
      uint64_t uid = 0;
      ed::EditorContext* prevEditor = ed::GetCurrentEditor();
      ed::SetCurrentEditor(gEditor);
      for (GraphNode& gn : gNodes)
         if (dynamic_cast<MSEGNode*>(gn.node.get()) != nullptr && ed::IsNodeSelected(gn.NodeId()))
         {
            uid = gn.uid;
            break;
         }
      ed::SetCurrentEditor(prevEditor);
      if (uid == s.lastSelected)
         return;
      s.lastSelected = uid;
      if (uid != 0)
         ShowPage(uid); // selecting a closed page on the canvas reopens it
   }

   // Motion defaults (§8.10): frames at the export rate, two seconds long, played once and held, bezier keys.
   void MotionDefaults(MSEGNode& n, float y0, float y1)
   {
      n.rateMode = MSEGNode::kRateFrames;
      n.fps = (float)std::clamp(gArrange.settings.renderFps, 1, 240);
      n.lengthFrames = 2.0f * n.fps;
      n.play = ModShapes::kPlayOnce;
      MSEGNode::Point a, b;
      a.x = 0.0f;
      a.y = y0;
      b.x = 1.0f;
      b.y = y1;
      a.interp = b.interp = ModShapes::kInterpBezier;
      n.points = { a, b };
      n.Normalize();
   }

   GraphNode* SpawnPage()
   {
      return CanvasLink::Add("MSEG", "Modulators");
   }

   void FreshView()
   {
      S().v0 = 0.0f;
      S().v1 = 1.0f;
      S().y0 = 0.0f;
      S().y1 = 1.0f;
   }

   void AddPage()
   {
      PushUndoCheckpoint("Add Curve");
      GraphNode* gn = SpawnPage();
      if (gn == nullptr)
         return;
      if (MSEGNode* n = AsMseg(gn))
      {
         if (S().motion)
            MotionDefaults(*n, 0.0f, 1.0f);
         else
         {
            n->rateMode = LFONode::kRateSynced; // a page made here is a sweep: 4 bars, not the card's 1
            n->rateBeats = 16.0f;
         }
      }
      ShowPage(gn->uid);
      FreshView();
      S().tool = Tool::Draw; // a fresh page is for drawing
   }

   // The first node selected on the canvas that is not a curve: the one a motion group drives.
   int SelectedTarget()
   {
      int found = -1;
      ed::EditorContext* prevEditor = ed::GetCurrentEditor();
      ed::SetCurrentEditor(gEditor);
      for (GraphNode& gn : gNodes)
         if (dynamic_cast<MSEGNode*>(gn.node.get()) == nullptr && ed::IsNodeSelected(gn.NodeId()))
         {
            found = gn.index;
            break;
         }
      ed::SetCurrentEditor(prevEditor);
      return found;
   }

   // The target's control for one axis of a group: "move x" (or "offset x"), "rotate x", "scale x".
   const ParamRef* GroupParam(int nodeIndex, int kind, int axis)
   {
      static const char* kStems[3][4] = { { "move", "offset", "pos", "position" }, { "rotate", "rotation", "", "" }, { "scale", "size", "", "" } };
      for (const auto& [key, ref] : Modulation::Instance().AllKnownParams())
      {
         if (key.first != nodeIndex)
            continue;
         std::string name = ref.name;
         for (char& c : name)
            c = (char)std::tolower((unsigned char)c);
         for (const char* stem : kStems[kind])
            if (*stem != 0 && name == std::string(stem) + " " + "xyz"[axis])
               return &ref;
      }
      return nullptr;
   }

   // A group waiting for its target's controls: a collapsed card registers them only when probed, a frame later.
   struct PendingGroup
   {
      int target = -1, kind = 0, frames = 0;
      uint64_t uids[3] = { 0, 0, 0 };
   };

   PendingGroup& Pending()
   {
      static PendingGroup p;
      return p;
   }

   // Bind each page of the group to its axis control, each starting flat at the value the control holds now.
   // False while the target's controls are not known yet.
   bool BindGroup(const PendingGroup& g)
   {
      const ParamRef* refs[3] = {};
      bool any = false;
      for (int axis = 0; axis < 3; axis++)
         any = (refs[axis] = GroupParam(g.target, g.kind, axis)) != nullptr || any;
      if (!any)
         return false;
      for (int axis = 0; axis < 3; axis++)
      {
         GraphNode* gn = FindNodeByUid(g.uids[axis]);
         MSEGNode* n = AsMseg(gn);
         const ParamRef* ref = refs[axis];
         if (n == nullptr || ref == nullptr)
            continue;
         const float y = ref->maxValue > ref->minValue
                            ? std::clamp((ref->shownValue - ref->minValue) / (ref->maxValue - ref->minValue), 0.0f, 1.0f)
                            : tok::curve_editor_y;
         for (MSEGNode::Point& p : n->points)
            p.y = y;
         n->Normalize();
         Modulation::Instance().Bind(ref->nodeIndex, ref->paramIndex, gn->index, 0);
         Modulation::Instance().SetRange(ref->nodeIndex, ref->paramIndex, ref->minValue, ref->maxValue);
      }
      gPatchDirty = true;
      return true;
   }

   void TickGroup()
   {
      PendingGroup& g = Pending();
      if (g.target < 0)
         return;
      if (BindGroup(g) || ++g.frames > 10)
      {
         if (gParamProbeNode == g.target)
            gParamProbeNode = -1;
         g = PendingGroup();
      }
      else
         gParamProbeNode = g.target;
   }

   // + in Motion: Position, Rotation or Scale make three linked pages, X Y Z, bound to the selected node's
   // matching controls when it has them.
   void AddGroup(int kind)
   {
      PushUndoCheckpoint("Add Motion Group");
      PendingGroup g;
      g.target = SelectedTarget();
      g.kind = kind;
      for (int axis = 0; axis < 3; axis++)
      {
         GraphNode* gn = SpawnPage();
         MSEGNode* n = AsMseg(gn);
         if (n == nullptr)
            return;
         MotionDefaults(*n, 0.5f, 0.5f);
         n->motionGroup = g.uids[0] != 0 ? g.uids[0] : gn->uid;
         n->motionChannel = axis;
         g.uids[axis] = gn->uid;
      }
      gPatchDirty = true;
      ShowPage(g.uids[0]);
      FreshView();
      S().tool = Tool::Pen; // motion is keyed, not drawn
      if (g.target >= 0 && !BindGroup(g))
      {
         gParamProbeNode = g.target; // its card is closed: register its controls next frame, then bind
         Pending() = g;
      }
   }

   void DeletePage(uint64_t uid)
   {
      GraphNode* gn = FindNodeByUid(uid);
      if (gn == nullptr)
         return;
      PushUndoCheckpoint("Delete Curve");
      if (gCurveAssignUid == uid)
         gCurveAssignUid = 0;
      RemoveNodeByIndex(gn->index);
      if (S().page == uid)
      {
         S().page = 0;
         ClearSelection();
      }
   }

   ImU32 Tint(float a) { return ImGui::GetColorU32(ImGuiCol_Text, a); }
   ImU32 LineCol() { return IsThemeLight() ? tok::Base(tok::col::accent) : tok::Base(tok::col::edge_hi); }
   ImU32 SelCol() { return IsThemeLight() ? tok::Base(tok::col::state_warn) : tok::Base(tok::col::role_modulation); }
   ImU32 RingCol() { return IsThemeLight() ? tok::Base(tok::col::edge_hi) : tok::Base(tok::col::surface_deep); }

   // ---- small faces, the Piano Roll's grammar


   using PanelKit::PickerFace;
   using PanelKit::BeginPickerMenu;
   using PanelKit::Picker;

   // An inspector edit is one undo step: the checkpoint lands when the control is grabbed.
   void UndoOnGrab()
   {
      if (ImGui::IsItemActivated())
         PushUndoCheckpoint("Edit Curve");
   }

   // ---- time

   // The shape span (0..1) one grid step covers.
   double GridStep(const MSEGNode& n)
   {
      const State& s = S();
      if (n.rateMode == MSEGNode::kRateFrames)
      {
         const double frames = kFrameSteps[s.gridFrames] > 0.0 ? kFrameSteps[s.gridFrames] : std::max(1.0, (double)n.fps);
         return frames / std::max(1.0, (double)n.lengthFrames);
      }
      if (n.OnSeconds())
         return kSecondSteps[s.gridSeconds] * n.PassesPerSecond();
      return MusicTime::BeatsFor((MusicTime::RateDivision)s.gridBeats) / std::max(1e-6, n.BeatsPerPass());
   }

   // Alt holds snap off for one gesture.
   float SnapX(const MSEGNode& n, float x)
   {
      if (!S().snap || ImGui::GetIO().KeyAlt)
         return x;
      return CurveEdit::SnapX(x, (float)GridStep(n));
   }

   float SnapY(float y) { return ImGui::GetIO().KeyCtrl ? std::round(y * tok::curve_editor_snap_y_ratio) / tok::curve_editor_snap_y_ratio : y; }

   const std::vector<std::string>& GridNames(const MSEGNode& n)
   {
      static const std::vector<std::string> frames(std::begin(kFrameNames), std::end(kFrameNames));
      static const std::vector<std::string> seconds(std::begin(kSecondNames), std::end(kSecondNames));
      if (n.rateMode == MSEGNode::kRateFrames)
         return frames;
      if (n.OnSeconds())
         return seconds;
      return MusicTime::RateDivisionList();
   }

   int& GridIndex(const MSEGNode& n)
   {
      State& s = S();
      if (n.rateMode == MSEGNode::kRateFrames)
         return s.gridFrames;
      if (n.OnSeconds())
         return s.gridSeconds;
      return s.gridBeats;
   }

   // ---- the graph

   struct Areas
   {
      float x0, x1, rulerY, y0, y1;
      float X(float u) const { return x0 + (u - S().v0) / (S().v1 - S().v0) * (x1 - x0); }
      float U(float x) const { return S().v0 + (x - x0) / std::max(1.0f, x1 - x0) * (S().v1 - S().v0); }
      float Y(float v) const { return y1 - kPad - (v - S().y0) / (S().y1 - S().y0) * (y1 - y0 - tok::curve_editor_y_ratio * kPad); }
      float V(float y) const { return S().y0 + (y1 - kPad - y) / std::max(1.0f, y1 - y0 - tok::curve_editor_v_ratio * kPad) * (S().y1 - S().y0); }
      ImVec2 P(float u, float v) const { return ImVec2(X(u), Y(v)); }
   };

   CurveEdit::XY MouseXY(const Areas& a, bool snap, const MSEGNode& n)
   {
      const ImVec2 m = ImGui::GetIO().MousePos;
      float x = std::clamp(a.U(m.x), 0.0f, 1.0f), y = std::clamp(a.V(m.y), 0.0f, 1.0f);
      if (snap)
      {
         x = SnapX(n, x);
         y = SnapY(y);
      }
      return { x, y };
   }

   void DrawRuler(ImDrawList* dl, const Areas& a, const MSEGNode& n)
   {
      const State& s = S();
      const float w = std::max(1.0f, a.x1 - a.x0);
      if (n.rateMode == MSEGNode::kRateFrames)
      {
         const double perPass = std::max(1.0, (double)n.lengthFrames) / std::clamp((double)n.speed, 0.25, 4.0);
         const TimeRuler::Axis axis { a.x0, a.x1, s.v0 * perPass, w / ((s.v1 - s.v0) * perPass), 4.0 };
         TimeRuler::Background(dl, axis, a.rulerY);
         const long long fps = std::max(1LL, (long long)std::llround(n.fps));
         TimeRuler::DrawUnits(dl, axis, a.rulerY, 1.0, 1.0, [fps](double f, double) {
            const long long frame = std::llround(f);
            if (frame > 0 && frame % fps == 0) // whole seconds read as timecode
            {
               char tc[64];
               std::snprintf(tc, sizeof tc, "%lld:%s", frame / fps / 60, UiFmt::Pad2((frame / fps) % 60).c);
               return std::string(tc);
            }
            return std::to_string(frame);
         });
      }
      else if (n.OnSeconds())
      {
         const double perPass = 1.0 / std::max(1e-6, n.PassesPerSecond());
         const TimeRuler::Axis axis { a.x0, a.x1, s.v0 * perPass, w / ((s.v1 - s.v0) * perPass), 4.0 };
         TimeRuler::Background(dl, axis, a.rulerY);
         TimeRuler::DrawUnits(dl, axis, a.rulerY, 1.0, 0.001, [](double sec, double step) { return ArrangeFormatSeconds(sec, step < 1.0); });
      }
      else
      {
         const double perPass = n.BeatsPerPass();
         const TimeRuler::Axis axis { a.x0, a.x1, s.v0 * perPass, w / ((s.v1 - s.v0) * perPass), 4.0 };
         TimeRuler::Background(dl, axis, a.rulerY);
         TimeRuler::DrawBars(dl, axis, a.rulerY);
      }
   }

   // The curve between u0 and u1, one sample per two pixels.
   void DrawCurve(ImDrawList* dl, const Areas& a, const MSEGNode& n, ImU32 col, float thick, float u0 = 0.0f, float u1 = 1.0f)
   {
      const int count = (int)n.points.size();
      if (count < 2 && n.source == 0)
         return;
      int hint = -1;
      ImVec2 prev {};
      bool have = false;
      const float xa = std::max(a.x0, a.X(u0)), xb = std::min(a.x1, a.X(u1));
      for (float x = xa; x <= xb + 1.99f; x += 2.0f)
      {
         const float u = std::clamp(a.U(std::min(x, xb)), u0, u1);
         const float v = n.source == 1 ? n.Evaluate(u) : ModShapes::MsegEvaluate(n.points.data(), count, u, hint);
         const ImVec2 p(std::min(x, xb), a.Y(v));
         if (have)
            // ui-content-begin: curve graph: the ruler under the curves
            dl->AddLine(prev, p, col, thick);
            // ui-content-end
         prev = p;
         have = true;
      }
   }

   // Which sides of point i show a bezier handle.
   bool ShowsLeft(const MSEGNode& n, int i) { return i > 0 && n.points[i - 1].interp == ModShapes::kInterpBezier; }
   bool ShowsRight(const MSEGNode& n, int i) { return i + 1 < (int)n.points.size() && n.points[i].interp == ModShapes::kInterpBezier; }

   void DrawTake(ImDrawList* dl, const Areas& a, ImU32 col);

   ImU32 AxisCol(int axis)
   {
      // The 3D View's axis colours, as the user reads them: X red, Y green, Z blue.
      static constexpr unsigned kAxisHex[3] = { 0xFF3352, 0x8BDC00, 0x2890FF };
      if (axis < 0 || axis >= 3)
         return Tint(tok::curve_editor_axis_col_shade);
      const unsigned h = kAxisHex[axis];
      return IM_COL32((h >> 16) & 255, (h >> 8) & 255, h & 255, tok::curve_editor_axis_col_alpha);  // ui-audit-ok: mask (channel mask / bit packing, not a colour value)
   }

   // The value axis in the first target's own units: its high at the top line, its low at the bottom.
   void DrawUnitsLabels(ImDrawList* dl, const Areas& a)
   {
      const GraphNode* gn = PageNode();
      if (gn == nullptr)
         return;
      for (const auto& [key, src] : Modulation::Instance().Links())
      {
         if (src.nodeIndex != gn->index)
            continue;
         const ParamRef* ref = Modulation::Instance().KnownParam(key.first, key.second);
         if (ref == nullptr)
            return;
         char hi[48], lo[48];
         std::snprintf(hi, sizeof hi, "%s %s", ref->name.c_str(), UiFmt::G3(src.hi).c);
         std::snprintf(lo, sizeof lo, "%s", UiFmt::G3(src.lo).c);
         const float fh = ImGui::GetFontSize();
         // ui-content-begin: curve graph: the value scale
         dl->AddText(ImVec2(a.x0 + tok::space_2, a.Y(1.0f) + tok::space_0_5), Tint(tok::curve_editor_text_shade), hi);
         dl->AddText(ImVec2(a.x0 + tok::space_2, a.Y(0.0f) - fh - tok::space_0_5), Tint(tok::curve_editor_text_shade), lo);
         // ui-content-end
         return;
      }
   }

   // ui-content-begin: curve graph: the plotted curve and its grid
   void DrawGraph(ImDrawList* dl, const Areas& a, const MSEGNode& n, int hover)
   {
      const State& s = S();
      const ImVec2 mn(a.x0, a.y0), mx(a.x1, a.y1), m = ImGui::GetIO().MousePos;
      dl->AddRectFilled(mn, mx, Tint(tok::curve_editor_fill_shade_sm));
      dl->PushClipRect(mn, mx, true);
      // Outside the shape: shaded, the curve does not run there.
      if (s.v0 < 0.0f)
         dl->AddRectFilled(mn, ImVec2(a.X(0.0f), a.y1), Tint(tok::curve_editor_fill_shade_lg));
      if (s.v1 > 1.0f)
         dl->AddRectFilled(ImVec2(a.X(1.0f), a.y0), mx, Tint(tok::curve_editor_fill_shade_lg));
      // Grid: time steps (thinned until 6 px apart), value eighths.
      const double step = GridStep(n);
      if (step > 0.0)
      {
         double drawn = step;
         while ((a.X((float)drawn) - a.X(0.0f)) < tok::curve_editor_graph_limit)
            drawn *= 2.0;
         const double first = std::ceil(std::max(0.0f, s.v0) / drawn) * drawn;
         for (double u = first; u <= std::min(1.0f, s.v1) + 1e-9; u += drawn)
            dl->AddLine(ImVec2(a.X((float)u), a.y0), ImVec2(a.X((float)u), a.y1), Tint(tok::curve_editor_line_shade_sm));
      }
      for (int i = 0; i <= 8; i++)
         dl->AddLine(ImVec2(a.x0, a.Y(i / tok::curve_editor_graph_ratio)), ImVec2(a.x1, a.Y(i / tok::curve_editor_graph_ratio)), Tint(i % tok::curve_editor_line_period == 0 ? tok::curve_editor_line_shade_md : tok::curve_editor_line_shade_xs));
      if (n.loop)
      {
         const float lo = std::clamp(std::min(n.loopStart, n.loopEnd), 0.0f, 1.0f);
         const float hi = std::clamp(std::max(n.loopStart, n.loopEnd), 0.0f, 1.0f);
         TimeRuler::LoopBand(dl, a.X(lo), a.X(hi), a.y0, a.y1, a.x0, a.x1, false, 0);
      }
      if (s.ghost)
         for (GraphNode* g : ModePages())
            if (g->uid != s.page)
               if (const MSEGNode* other = AsMseg(g); other->motionGroup == 0 || other->motionGroup != n.motionGroup)
                  DrawCurve(dl, a, *other, Tint(tok::curve_editor_shade), tok::curve_editor_thick);
      // A motion group: the sibling channels behind this one, X red, Y green, Z blue.
      if (n.motionGroup != 0)
         for (GraphNode& g : gNodes)
            if (const MSEGNode* other = AsMseg(&g); other != nullptr && other != &n && other->motionGroup == n.motionGroup)
               DrawCurve(dl, a, *other, (AxisCol(other->motionChannel) & 0x00FFFFFF) | tok::curve_editor_graph_alpha, tok::curve_editor_group_curve_stroke);
      DrawUnitsLabels(dl, a);
      const int count = n.source == 1 ? 0 : (int)n.points.size(); // an expression page has no points to show
      const ImU32 selCol = SelCol(), ring = RingCol(), line = LineCol();
      // Bend: the segment under the pointer, thicker.
      if (s.tool == Tool::Bend && count >= 2 && (s.drag == Drag::Bend || (s.drag == Drag::None && ImGui::IsMouseHoveringRect(mn, mx))))
      {
         const int seg = s.drag == Drag::Bend ? s.grab : ModShapes::MsegFindSegment(n.points.data(), count, std::clamp(a.U(m.x), 0.0f, 1.0f), -1);
         if (seg >= 0 && seg + 1 < count)
            DrawCurve(dl, a, n, (selCol & 0x00FFFFFF) | tok::curve_editor_alpha, tok::curve_editor_bend_curve_stroke, n.points[seg].x, n.points[seg + 1].x);
      }
      DrawCurve(dl, a, n, line, 1.8f);
      // Bezier handles of the selected points.
      for (int i : s.sel)
      {
         if (i < 0 || i >= count)
            continue;
         const MSEGNode::Point& p = n.points[i];
         const ImVec2 c = a.P(p.x, p.y);
         if (ShowsLeft(n, i))
         {
            const ImVec2 h = a.P(p.x + p.lx, p.y + p.ly);
            dl->AddLine(c, h, Tint(tok::curve_editor_line_shade_lg), tok::curve_editor_graph_stroke);
            dl->AddCircleFilled(h, tok::curve_editor_graph_r, Tint(tok::curve_editor_dot_shade));
         }
         if (ShowsRight(n, i))
         {
            const ImVec2 h = a.P(p.x + p.rx, p.y + p.ry);
            dl->AddLine(c, h, Tint(tok::curve_editor_line_shade_lg), tok::curve_editor_graph_stroke);
            dl->AddCircleFilled(h, tok::curve_editor_graph_r, Tint(tok::curve_editor_dot_shade));
         }
      }
      // Points; selected ones in the live colour.
      for (int i = 0; i < count; i++)
      {
         const ImVec2 c = a.P(n.points[i].x, n.points[i].y);
         const bool on = std::binary_search(s.sel.begin(), s.sel.end(), i);
         const float r = i == hover ? tok::curve_editor_r : tok::curve_editor_graph_r_lg;
         dl->AddCircleFilled(c, r, on ? selCol : line);
         dl->AddCircle(c, r, ring, 0, tok::curve_editor_ring_stroke);
      }
      // Gestures in progress.
      if (s.drag == Drag::Stroke)
         for (size_t i = 1; i < s.stroke.size(); i++)
            dl->AddLine(a.P(s.stroke[i - 1].x, s.stroke[i - 1].y), a.P(s.stroke[i].x, s.stroke[i].y), selCol, tok::curve_editor_line_stroke);
      if (s.drag == Drag::Line)
      {
         const CurveEdit::XY to = MouseXY(a, true, n);
         dl->AddLine(a.P(s.lineFrom.x, s.lineFrom.y), a.P(to.x, to.y), selCol, tok::curve_editor_line_stroke);
      }
      if (s.tool == Tool::Eraser && ImGui::IsMouseHoveringRect(mn, mx))
         dl->AddCircle(m, kEraseR, selCol, 0, tok::curve_editor_ring_stroke);
      // Where the node is reading now, and a take in progress.
      TimeRuler::Playhead(dl, a.X(n.Position()), a.y0, a.y1, a.x0, a.x1);
      DrawTake(dl, a, selCol);
      if (s.drag == Drag::Marquee)
      {
         const ImVec2 r0(std::min(m.x, s.from.x), std::min(m.y, s.from.y)), r1(std::max(m.x, s.from.x), std::max(m.y, s.from.y));
         dl->AddRectFilled(r0, r1, (selCol & 0x00FFFFFF) | tok::curve_editor_fill_alpha);  // ui-audit-ok: mask (channel mask / bit packing, not a colour value)
         dl->AddRect(r0, r1, selCol);
      }
      dl->PopClipRect();
      dl->AddRect(mn, mx, Tint(tok::curve_editor_outline_shade));
   }
   // ui-content-end

   int PointAt(const Areas& a, const MSEGNode& n, ImVec2 m)
   {
      int best = -1;
      float bestD = kHit;
      for (int i = 0; i < (int)n.points.size(); i++)
      {
         const ImVec2 c = a.P(n.points[i].x, n.points[i].y);
         const float d = std::hypot(c.x - m.x, c.y - m.y);
         if (d < bestD)
         {
            bestD = d;
            best = i;
         }
      }
      return best;
   }

   // A shown handle of a selected point under m: its point, and the side in `side`.
   int HandleAt(const Areas& a, const MSEGNode& n, ImVec2 m, int& side)
   {
      for (int i : S().sel)
      {
         if (i < 0 || i >= (int)n.points.size())
            continue;
         const MSEGNode::Point& p = n.points[i];
         const ImVec2 l = a.P(p.x + p.lx, p.y + p.ly), r = a.P(p.x + p.rx, p.y + p.ry);
         if (ShowsRight(n, i) && std::hypot(r.x - m.x, r.y - m.y) < kHit)
         {
            side = 1;
            return i;
         }
         if (ShowsLeft(n, i) && std::hypot(l.x - m.x, l.y - m.y) < kHit)
         {
            side = -1;
            return i;
         }
      }
      return -1;
   }

   void Zoom(const Areas& a, float factor, float atX)
   {
      State& s = S();
      const float u = a.U(atX);
      const float span = std::clamp((s.v1 - s.v0) * factor, kMinSpan, 1.5f);
      const float t = (atX - a.x0) / std::max(1.0f, a.x1 - a.x0);
      s.v0 = u - t * span;
      s.v1 = s.v0 + span;
      if (span >= 1.0f)
      {
         s.v0 = 0.5f - span * 0.5f;
         s.v1 = 0.5f + span * 0.5f;
      }
   }

   // Zoom the time around the middle of the view: the keyboard's = and -, for a trackpad or pen with no scroll.
   void ZoomCentre(float factor)
   {
      State& s = S();
      const float mid = (s.v0 + s.v1) * 0.5f;
      const float span = std::clamp((s.v1 - s.v0) * factor, kMinSpan, 1.5f);
      s.v0 = span >= 1.0f ? 0.5f - span * 0.5f : mid - span * 0.5f;
      s.v1 = s.v0 + span;
   }

   // Moves the selection by the grabbed point's snapped offset, from the drag's base. Points keep their order:
   // each moves after the neighbour it is heading towards, so it can never pass it. Shift locks to one axis.
   void MoveSelection(MSEGNode& n, const Areas& a)
   {
      State& s = S();
      n.points = s.base;
      if (s.grab < 0 || s.grab >= (int)s.base.size())
         return;
      const ImVec2 m = ImGui::GetIO().MousePos;
      const MSEGNode::Point& g = s.base[s.grab];
      const CurveEdit::XY to = MouseXY(a, true, n);
      const bool shift = ImGui::GetIO().KeyShift;
      const bool vertical = shift && std::fabs(m.y - s.from.y) > std::fabs(m.x - s.from.x);
      const float dx = vertical ? 0.0f : to.x - g.x;
      const float dy = shift && !vertical ? 0.0f : to.y - g.y;
      std::vector<int> order = s.sel;
      if (dx > 0.0f)
         std::reverse(order.begin(), order.end());
      for (int i : order)
         if (i >= 0 && i < (int)n.points.size())
            n.MovePoint(i, s.base[i].x + dx, s.base[i].y + dy);
   }

   // Pulls a handle to the pointer. A dragged auto handle becomes Aligned (Blender's rule); Aligned keeps the
   // other side in line at its own length, Free leaves it. Side 0 pulls both, mirrored (the Pen's drag).
   void DragHandle(MSEGNode& n, const Areas& a)
   {
      State& s = S();
      if (s.grab < 0 || s.grab >= (int)n.points.size())
         return;
      MSEGNode::Point& p = n.points[s.grab];
      const ImVec2 m = ImGui::GetIO().MousePos;
      float ox = a.U(m.x) - p.x, oy = a.V(m.y) - p.y;
      if (p.handle != ModShapes::kHandleAligned && p.handle != ModShapes::kHandleFree)
         p.handle = ModShapes::kHandleAligned;
      const int side = s.handleSide;
      if (side == 0)
      {
         const float sx = ox >= 0.0f ? 1.0f : -1.0f;
         p.rx = ox * sx, p.ry = oy * sx;
         p.lx = -p.rx, p.ly = -p.ry;
      }
      else if (side > 0)
      {
         ox = std::max(0.0f, ox);
         p.rx = ox, p.ry = oy;
      }
      else
      {
         ox = std::min(0.0f, ox);
         p.lx = ox, p.ly = oy;
      }
      if (side != 0 && p.handle == ModShapes::kHandleAligned)
      {
         const float len = side > 0 ? std::hypot(p.lx, p.ly) : std::hypot(p.rx, p.ry);
         const float d = std::max(1.0e-6f, std::hypot(ox, oy));
         if (side > 0)
            p.lx = -ox / d * len, p.ly = -oy / d * len;
         else
            p.rx = -ox / d * len, p.ry = -oy / d * len;
      }
      n.Normalize();
   }

   void SelectInRect(const Areas& a, const MSEGNode& n, ImVec2 p0, ImVec2 p1, bool add)
   {
      State& s = S();
      const ImVec2 r0(std::min(p0.x, p1.x), std::min(p0.y, p1.y)), r1(std::max(p0.x, p1.x), std::max(p0.y, p1.y));
      if (!add)
         s.sel.clear();
      for (int i = 0; i < (int)n.points.size(); i++)
      {
         const ImVec2 c = a.P(n.points[i].x, n.points[i].y);
         if (c.x >= r0.x && c.x <= r1.x && c.y >= r0.y && c.y <= r1.y && !std::binary_search(s.sel.begin(), s.sel.end(), i))
            s.sel.insert(std::upper_bound(s.sel.begin(), s.sel.end(), i), i);
      }
      s.selCount = n.points.size();
   }

   void SelectOnly(int i, const MSEGNode& n)
   {
      S().sel.clear();
      if (i >= 0)
         S().sel.push_back(i);
      S().selCount = n.points.size();
   }

   void DeleteSelection(MSEGNode& n)
   {
      State& s = S();
      if (s.sel.empty())
         return;
      PushUndoCheckpoint("Delete Curve Points");
      for (auto it = s.sel.rbegin(); it != s.sel.rend(); ++it)
         n.RemovePoint(*it);
      ClearSelection();
   }

   // Copied points, x relative to the first one. Paste lands them just after the selection (none: after the start),
   // inside the curve's end points; points past the end or over kMaxPoints are dropped.
   std::vector<MSEGNode::Point>& PointClipboard()
   {
      static std::vector<MSEGNode::Point> clip;
      return clip;
   }

   void CopySelection(const MSEGNode& n)
   {
      auto& clip = PointClipboard();
      if (S().sel.empty())
         return;
      clip.clear();
      for (int i : S().sel)
         if (i >= 0 && i < (int)n.points.size())
            clip.push_back(n.points[(size_t)i]);
      const float x0 = clip.empty() ? 0.0f : clip.front().x;
      for (auto& q : clip)
         q.x -= x0;
   }

   void PasteClipboard(MSEGNode& n)
   {
      const auto& clip = PointClipboard();
      if (clip.empty())
         return;
      State& s = S();
      const float anchor = s.sel.empty() ? 0.0f : n.points[(size_t)std::min<int>(s.sel.back(), (int)n.points.size() - 1)].x;
      const float at = anchor + 1.0f / 64.0f;
      PushUndoCheckpoint("Paste Curve Points");
      std::vector<float> xs;
      for (MSEGNode::Point q : clip)
      {
         q.x += at;
         if (q.x <= 0.0f || q.x >= 1.0f || (int)n.points.size() >= MSEGNode::kMaxPoints)
            continue;
         n.points.push_back(q);
         xs.push_back(q.x);
      }
      n.Normalize();
      ClearSelection();
      for (int i = 0; i < (int)n.points.size(); i++)
         if (std::find(xs.begin(), xs.end(), n.points[(size_t)i].x) != xs.end())
            s.sel.push_back(i);
      s.selCount = n.points.size();
   }

   // The segments the selection's points start (none selected: every segment).
   std::pair<int, int> SelectionSpan(const MSEGNode& n)
   {
      const State& s = S();
      if (s.sel.empty())
         return { 0, (int)n.points.size() - 1 };
      return { s.sel.front(), s.sel.back() };
   }

   void SetInterp(MSEGNode& n, int interp)
   {
      PushUndoCheckpoint("Curve Interpolation");
      const auto [first, last] = SelectionSpan(n);
      n.SetInterp(first, last, interp);
   }

   void SetHandle(MSEGNode& n, int handle)
   {
      PushUndoCheckpoint("Curve Handles");
      const auto [first, last] = SelectionSpan(n);
      n.SetHandleType(first, last, handle);
   }

   // Moves the selected points (none selected: all) to the grid, one undo step.
   void Quantise(MSEGNode& n)
   {
      std::vector<int> idx = S().sel;
      if (idx.empty())
         for (int i = 0; i < (int)n.points.size(); i++)
            idx.push_back(i);
      PushUndoCheckpoint("Quantise Curve");
      CurveEdit::QuantiseX(n.points, idx, (float)GridStep(n));
      n.Normalize();
   }

   // Rubs out the inner points within kEraseR px of the pointer. The ends stay.
   bool EraseAt(const Areas& a, MSEGNode& n, ImVec2 m)
   {
      bool any = false;
      for (int i = (int)n.points.size() - 2; i >= 1; i--)
      {
         const ImVec2 c = a.P(n.points[i].x, n.points[i].y);
         if (std::hypot(c.x - m.x, c.y - m.y) <= kEraseR)
         {
            n.RemovePoint(i);
            any = true;
         }
      }
      return any;
   }

   void Press(const Areas& a, MSEGNode& n, int hover)
   {
      State& s = S();
      const ImGuiIO& io = ImGui::GetIO();
      const ImVec2 m = io.MousePos;
      s.from = m;
      const int count = (int)n.points.size();
      int side = 0;
      const int handle = (s.tool == Tool::Select || s.tool == Tool::Pen) ? HandleAt(a, n, m, side) : -1;
      if (handle >= 0)
      {
         PushUndoCheckpoint("Curve Handle");
         s.drag = Drag::Handle;
         s.grab = handle;
         s.handleSide = side;
         return;
      }
      switch (s.tool)
      {
      case Tool::Stamp:
         s.drag = Drag::Stamp;
         s.lineFrom = MouseXY(a, true, n);
         return;
      case Tool::Transform:
         if (s.sel.empty())
            for (int i=0;i<count;++i) s.sel.push_back(i);
         s.selCount = n.points.size();
         PushUndoCheckpoint("Transform Curve");
         s.base = n.points;
         s.drag = Drag::Transform;
         return;
      case Tool::Smooth:
         PushUndoCheckpoint("Smooth Curve");
         s.drag = Drag::Smooth;
         return;
      case Tool::Draw:
         s.drag = Drag::Stroke;
         s.stroke = { MouseXY(a, false, n) };
         return;
      case Tool::Line:
         s.drag = Drag::Line;
         s.lineFrom = MouseXY(a, true, n);
         return;
      case Tool::Bend:
      {
         if (count < 2)
            return;
         const int seg = ModShapes::MsegFindSegment(n.points.data(), count, std::clamp(a.U(m.x), 0.0f, 1.0f), -1);
         if (seg < 0 || seg + 1 >= count)
            return;
         PushUndoCheckpoint("Bend Curve");
         n.points[seg].interp = ModShapes::kInterpBend;
         s.drag = Drag::Bend;
         s.grab = seg;
         s.bendBase = n.points[seg].curve;
         // A positive bend moves fast first: above the straight line on a rise, below it on a fall.
         s.bendSign = n.points[seg + 1].y >= n.points[seg].y ? 1.0f : -1.0f;
         return;
      }
      case Tool::Eraser:
         PushUndoCheckpoint("Erase Curve Points");
         s.drag = Drag::Erase;
         if (EraseAt(a, n, m))
            ClearSelection();
         return;
      default: break;
      }
      // Select and Pen.
      if (hover >= 0)
      {
         const bool on = std::binary_search(s.sel.begin(), s.sel.end(), hover);
         if (io.KeyShift && on)
            s.sel.erase(std::lower_bound(s.sel.begin(), s.sel.end(), hover));
         else if (!on)
         {
            if (!io.KeyShift)
               s.sel.clear();
            s.sel.insert(std::upper_bound(s.sel.begin(), s.sel.end(), hover), hover);
         }
         s.selCount = n.points.size();
         if (std::binary_search(s.sel.begin(), s.sel.end(), hover))
         {
            PushUndoCheckpoint("Move Curve Points");
            s.drag = Drag::Points;
            s.grab = hover;
            s.base = n.points;
         }
         return;
      }
      const bool addPoint = s.tool == Tool::Pen || ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
      if (!addPoint)
      {
         s.drag = Drag::Marquee;
         return;
      }
      PushUndoCheckpoint("Add Curve Point");
      const CurveEdit::XY at = MouseXY(a, true, n);
      const int i = n.AddPoint(at.x, at.y);
      SelectOnly(i, n);
      if (i <= 0 || s.tool != Tool::Pen)
         return;
      // The Pen draws bezier: the segments into and out of the new point, and a drag pulls its handles.
      n.points[i].interp = ModShapes::kInterpBezier;
      n.points[i - 1].interp = ModShapes::kInterpBezier;
      n.Normalize();
      s.drag = Drag::Handle;
      s.grab = i;
      s.handleSide = 0;
   }

   void Release(const Areas& a, MSEGNode& n)
   {
      State& s = S();
      const ImVec2 m = ImGui::GetIO().MousePos;
      switch (s.drag)
      {
      case Drag::Stamp:
      {
         const CurveEdit::XY end = MouseXY(a, true, n);
         const float lo = std::min(end.x,s.lineFrom.x), hi = std::max(end.x,s.lineFrom.x);
         if (hi-lo > 1.0e-4f)
         {
            PushUndoCheckpoint("Stamp Curve");
            const auto shape = ChosenShape();
            CurveEdit::Points replaced;
            for (const auto& p : n.points) if (p.x < lo || p.x > hi) replaced.push_back(p);
            for (auto p : shape)
            {
               p.x = lo + p.x*(hi-lo); p.lx *= hi-lo; p.rx *= hi-lo;
               replaced.push_back(p);
            }
            std::stable_sort(replaced.begin(),replaced.end(),[](const auto& p,const auto& q){return p.x<q.x;});
            if ((int)replaced.size() <= MSEGNode::kMaxPoints) n.points = std::move(replaced);
            n.Normalize(); ClearSelection();
         }
         break;
      }
      case Drag::Marquee: SelectInRect(a, n, s.from, m, ImGui::GetIO().KeyShift); break;
      case Drag::Stroke:
      {
         const std::vector<CurveEdit::XY> run = CurveEdit::Simplify(CurveEdit::CleanStroke(s.stroke), s.thinning);
         if (run.size() >= tok::curve_editor_release_limit && run.back().x - run.front().x > tok::curve_editor_release_limit_sm)
         {
            PushUndoCheckpoint("Draw Curve");
            CurveEdit::ReplaceRange(n.points, run, ModShapes::kInterpLinear, MSEGNode::kMaxPoints);
            n.Normalize();
            ClearSelection();
         }
         s.stroke.clear();
         break;
      }
      case Drag::Line:
      {
         CurveEdit::XY p0 = s.lineFrom, p1 = MouseXY(a, true, n);
         if (p1.x < p0.x)
            std::swap(p0, p1);
         if (p1.x - p0.x > tok::curve_editor_release_limit_sm)
         {
            PushUndoCheckpoint("Line Curve");
            CurveEdit::ReplaceRange(n.points, { p0, p1 }, ModShapes::kInterpLinear, MSEGNode::kMaxPoints);
            n.Normalize();
            ClearSelection();
         }
         break;
      }
      default: break;
      }
      s.drag = Drag::None;
      s.grab = -1;
      s.base.clear();
   }

   void HandleGraphInput(const Areas& a, MSEGNode& n, bool hovered, int hover)
   {
      State& s = S();
      ImGuiIO& io = ImGui::GetIO();
      const ImVec2 m = io.MousePos;
      // Two fingers left/right move along the time like the Timeline; up/down zoom. The bigger axis wins, so a
      // sideways swipe that drifts a little up or down does not zoom.
      const bool sideways = std::fabs(io.MouseWheelH) > tok::curve_editor_sideways_limit && std::fabs(io.MouseWheelH) > std::fabs(io.MouseWheel) * 0.5f;
      if (hovered && sideways && !io.KeyAlt)
      {
         const float span = s.v1 - s.v0;
         s.v0 -= io.MouseWheelH * tok::curve_editor_v0_ratio / std::max(1.0f, a.x1 - a.x0) * span;
         s.v1 = s.v0 + span;
      }
      else if (hovered && io.MouseWheel != 0.0f)
      {
         if (io.KeyAlt)
         {
            const float anchor = a.V(m.y);
            const float oldSpan = s.y1 - s.y0;
            const float span = std::clamp(oldSpan * std::pow(0.85f, io.MouseWheel), kMinSpan, 1.0f);
            s.y0 = std::clamp(anchor - (anchor - s.y0) / oldSpan * span, 0.0f, 1.0f - span);
            s.y1 = s.y0 + span;
         }
         else if (io.KeyShift)
         {
            const float span = s.v1 - s.v0;
            s.v0 -= io.MouseWheel * span * 0.1f;
            s.v1 = s.v0 + span;
         }
         else
            Zoom(a, std::pow(0.85f, io.MouseWheel), m.x);
      }
      const bool panPress = hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) ||
                                        (s.tool == Tool::Hand && ImGui::IsMouseClicked(ImGuiMouseButton_Left)));
      if (panPress)
      {
         s.drag = Drag::Pan;
         s.from = m;
         s.panV0 = s.v0;
      }
      else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && s.drag == Drag::None)
         Press(a, n, hover);
      else if (s.strokePending && s.drag == Drag::None && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
               ImGui::IsMouseHoveringRect(ImVec2(a.x0, a.rulerY), ImVec2(a.x1, a.y1)))
         Press(a, n, hover); // the empty panel's button still holds the press this frame, so not "hovered"
      s.strokePending = false;
      if (hovered && MenuParts::RightPressed() && s.drag == Drag::None)
      {
         if (hover >= 0 && !std::binary_search(s.sel.begin(), s.sel.end(), hover))
            SelectOnly(hover, n);
         ImGui::OpenPopup("##curveMenu");
      }

      switch (s.drag)
      {
      case Drag::Smooth:
      {
         std::vector<int> touched;
         for (int i=1;i+1<(int)n.points.size();++i)
            if (std::hypot(a.X(n.points[i].x)-m.x,a.Y(n.points[i].y)-m.y)<kEraseR*2) touched.push_back(i);
         CurveEdit::Smooth(n.points,touched,std::min(1.f,ImGui::GetIO().DeltaTime*8));   // ui-audit-ok: timing (smoothing rate)
         n.Normalize(); break;
      }
      case Drag::Transform:
      {
         float cx=0,cy=0;
         for (int i:s.sel) { cx+=s.base[i].x; cy+=s.base[i].y; }
         cx/=s.sel.size(); cy/=s.sel.size();
         const float sx=std::exp((m.x-s.from.x)/tok::curve_editor_graph_input_ratio), sy=std::exp((s.from.y-m.y)/tok::curve_editor_graph_input_ratio);
         n.points=s.base;
         for(int i:s.sel)
         {
            auto& p=n.points[i];
            if(i>0 && i+1<(int)n.points.size())
               p.x=std::clamp(cx+(p.x-cx)*sx,n.points[i-1].x,i+1<(int)s.base.size()?s.base[i+1].x:1.f);
            p.y=std::clamp(cy+(p.y-cy)*sy,0.f,1.f);
            p.lx*=sx;p.rx*=sx;p.ly*=sy;p.ry*=sy;
         }
         n.Normalize(); break;
      }
      case Drag::Pan:
      {
         const float span = s.v1 - s.v0;
         s.v0 = s.panV0 - (m.x - s.from.x) / std::max(1.0f, a.x1 - a.x0) * span;
         s.v1 = s.v0 + span;
         break;
      }
      case Drag::Points: MoveSelection(n, a); break;
      case Drag::Handle:
         if (std::hypot(m.x - s.from.x, m.y - s.from.y) > tok::curve_editor_graph_input_limit)
            DragHandle(n, a);
         break;
      case Drag::Stroke:
      {
         const CurveEdit::XY p = MouseXY(a, false, n);
         if (std::fabs(a.X(p.x) - a.X(s.stroke.back().x)) >= 1.0f || std::fabs(a.Y(p.y) - a.Y(s.stroke.back().y)) >= tok::curve_editor_graph_input_limit)
            s.stroke.push_back(p);
         break;
      }
      case Drag::Bend:
         if (s.grab >= 0 && s.grab < (int)n.points.size())
            n.points[s.grab].curve =
               std::clamp(s.bendBase + s.bendSign * (s.from.y - m.y) / std::max(1.0f, (a.y1 - a.y0) * 0.5f), -1.0f, 1.0f);
         break;
      case Drag::Erase:
         if (EraseAt(a, n, m))
            ClearSelection();
         break;
      default: break;
      }
      if (s.drag != Drag::None && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle))
         Release(a, n);
   }

   constexpr const char* kCurveCommands[] = { "Reverse", "Invert", "Mirror", "Simplify", "Humanize", "Duplicate to Fill", "Normalise", "Smooth" };

   // The right-click menu's shape commands, shared with the agent's curve.edit.
   void RunCurveCommand(MSEGNode& n, int command)
   {
            PushUndoCheckpoint(kCurveCommands[command]);
            if(command==0) CurveEdit::Reverse(n.points);
            if(command==1) CurveEdit::Invert(n.points);
            if(command==6) CurveEdit::Normalise(n.points);
            if(command==7)
            {
               std::vector<int> selected=S().sel;
               if(selected.empty()) for(int i=1;i+1<(int)n.points.size();++i)selected.push_back(i);
               CurveEdit::Smooth(n.points,selected);
            }
            if(command==2 || command==5)
            {
               auto first=n.points, second=n.points;
               if(command==2) CurveEdit::Reverse(second);
               if(first.size()*tok::curve_editor_menu_ratio-1 <= MSEGNode::kMaxPoints)
               {
                  n.points.clear();
                  for(auto p:first) {p.x*=tok::curve_editor_x;p.lx*=.5f;p.rx*=.5f;n.points.push_back(p);}
                  for(size_t i=1;i<second.size();++i) {auto p=second[i];p.x=tok::px_align+p.x*.5f;p.lx*=.5f;p.rx*=.5f;n.points.push_back(p);}
               }
            }
            if(command==3)
            {
               std::vector<CurveEdit::XY> samples;
               for(int i=0;i<=1024;++i) {const float x=i/tok::curve_editor_x_ratio;samples.push_back({x,n.Evaluate(x)});}
               const auto run=CurveEdit::Simplify(samples,S().thinning);
               n.points.clear();
               for(const auto& q:run) {MSEGNode::Point p;p.x=q.x;p.y=q.y;p.interp=ModShapes::kInterpLinear;n.points.push_back(p);}
            }
            if(command==4)
               for(size_t i=1;i+1<n.points.size();++i)
                  if(S().sel.empty() || std::binary_search(S().sel.begin(),S().sel.end(),(int)i))
                     n.points[i].y=std::clamp(n.points[i].y+(CurveLibrary::Random(S().seed,(unsigned)i)-tok::curve_editor_menu_inset)*tok::curve_editor_menu_v,0.f,1.f);
            n.Normalize(); ClearSelection();
   }

   void DrawCurveMenu(MSEGNode& n)
   {
      if (MenuParts::TestOpen("##curveMenu"))
         ImGui::OpenPopup("##curveMenu");
      if (!MenuParts::BeginPopup("##curveMenu"))
         return;
      // The shape and handle every point in the span shares carries the check, as in a graph editor's
      // interpolation menu; a mixed span checks none.
      const auto [spanA, spanB] = SelectionSpan(n);
      int shared = -1, sharedHandle = -1;
      for (int i = std::max(0, spanA); i <= spanB && i < (int)n.points.size(); i++)
      {
         const int ip = n.points[(size_t)i].interp, hd = n.points[(size_t)i].handle;
         shared = i == std::max(0, spanA) ? ip : (shared == ip ? shared : -2);
         sharedHandle = i == std::max(0, spanA) ? hd : (sharedHandle == hd ? sharedHandle : -2);
      }
      static const char* kInterp[] = { "Constant", "Linear", "Bend", "Bezier", "Easing" };
      static const char* kKeys[] = { "1", "2", "3", "4", "5" };
      for (int i = 0; i < ModShapes::kInterpCount; i++)
         if (MenuParts::Item(T(kInterp[i]), kKeys[i], shared == i))
            SetInterp(n, i);
      MenuParts::Separator();
      if (MenuParts::SubMenu(T("Handles")))
      {
         static const char* kHandles[] = { "Auto Clamped", "Auto", "Vector", "Aligned", "Free" };
         static const char* kHKeys[] = { "Shift+1", "Shift+2", "Shift+3", "Shift+4", "Shift+5" };
         for (int i = 0; i < ModShapes::kHandleCount; i++)
            if (MenuParts::Item(T(kHandles[i]), kHKeys[i], sharedHandle == i))
               SetHandle(n, i);
         MenuParts::EndMenu();
      }
      if (MenuParts::Item(T("Quantise to Grid"), Keymap::Text(Keymap::Act::CeQuantise)))
         Quantise(n);
      // Normalise stretches the curve to the full 0..1 range; a curve already spanning it has nothing to stretch.
      float lo = 1.0f, hi = 0.0f;
      for (const MSEGNode::Point& p : n.points)
         lo = std::min(lo, p.y), hi = std::max(hi, p.y);
      const bool canNormalise = hi - lo >= 1.0e-6f && (lo > 1.0e-4f || hi < 1.0f - 1.0e-4f);
      for (int command = 0; command < 8; ++command)
         if (MenuParts::Item(T(kCurveCommands[command]), nullptr, false, command != 6 || canNormalise))
            RunCurveCommand(n, command);
      MenuParts::Separator();
      if (MenuParts::Item(T("Copy"), Keymap::Text(Keymap::Act::Copy), false, !S().sel.empty()))
         CopySelection(n);
      if (MenuParts::Item(T("Paste"), Keymap::Text(Keymap::Act::Paste), false, !PointClipboard().empty()))
         PasteClipboard(n);
      if (MenuParts::Item(T("Delete"), Keymap::Text(Keymap::Act::DeleteAlt), false, !S().sel.empty()))
         DeleteSelection(n);
      MenuParts::EndPopup();
   }

   void HandleKeys(MSEGNode& n)
   {
      const ImGuiIO& io = ImGui::GetIO();
      State& s = S();
      if (!gCurveEditorClaimedKeys || io.WantTextInput || s.drag != Drag::None)
         return;
      const bool plain = !io.KeyCtrl && !io.KeySuper && !io.KeyAlt;
      const bool cmd = io.KeySuper || io.KeyCtrl;
      if (plain && !io.KeyShift)
      {
         static const struct
         {
            ImGuiKey key;
            Tool tool;
         } kTools[] = { { ImGuiKey_A, Tool::Select }, { ImGuiKey_H, Tool::Hand }, { ImGuiKey_P, Tool::Pen }, { ImGuiKey_D, Tool::Draw },
                        { ImGuiKey_L, Tool::Line },   { ImGuiKey_B, Tool::Bend }, { ImGuiKey_E, Tool::Eraser },
                        { ImGuiKey_S, Tool::Stamp }, { ImGuiKey_T, Tool::Transform }, { ImGuiKey_M, Tool::Smooth } };
         for (const auto& t : kTools)
            if (ImGui::IsKeyPressed(t.key, false))
               s.tool = t.tool;
         if (Keymap::KeyPressed(Keymap::Act::CeSnap))
            s.snap = !s.snap;
         if (Keymap::KeyPressed(Keymap::Act::FitViewF))
            s.v0 = s.y0 = 0.0f, s.v1 = s.y1 = 1.0f;
         if (Keymap::KeyPressed(Keymap::Act::CeQuantise))
            Quantise(n);
         if (Keymap::KeyPressed(Keymap::Act::ZoomIn, true) || Keymap::KeyPressed(Keymap::Act::ZoomInPad, true))
            ZoomCentre(0.85f);
         if (Keymap::KeyPressed(Keymap::Act::ZoomOut, true) || Keymap::KeyPressed(Keymap::Act::ZoomOutPad, true))
            ZoomCentre(1.0f / 0.85f);
         if (Keymap::KeyPressed(Keymap::Act::CeNext))
         {
            if(s.tool==Tool::Stamp) s.preset=(s.preset+1)%(CurveLibrary::count+ModShapes::kEaseCount);
            else s.sideOpen = !s.sideOpen;
         }
         if (Keymap::Cancel(false))
         {
            if (gCurveAssignUid != 0)
               gCurveAssignUid = 0;
            else
               ClearSelection();
         }
      }
      if (plain && (Keymap::KeyPressed(Keymap::Act::Delete) || Keymap::KeyPressed(Keymap::Act::DeleteAlt)))
         DeleteSelection(n);
      if (plain)
      {
         int numPick = -1;
         if (Keymap::KeyPressed(Keymap::Act::CeInterp1)) numPick = 0;
         else if (Keymap::KeyPressed(Keymap::Act::CeInterp2)) numPick = 1;
         else if (Keymap::KeyPressed(Keymap::Act::CeInterp3)) numPick = 2;
         else if (Keymap::KeyPressed(Keymap::Act::CeInterp4)) numPick = 3;
         else if (Keymap::KeyPressed(Keymap::Act::CeInterp5)) numPick = 4;
         if (numPick >= 0)
         {
            if (io.KeyShift)
               SetHandle(n, numPick);
            else if (numPick < ModShapes::kInterpCount)
               SetInterp(n, numPick);
         }
      }
      if (cmd && !io.KeyAlt && !io.KeyShift && Keymap::KeyPressed(Keymap::Act::Copy))
         CopySelection(n);
      if (cmd && !io.KeyAlt && !io.KeyShift && Keymap::KeyPressed(Keymap::Act::Paste))
         PasteClipboard(n);
      if (cmd && !io.KeyAlt && !io.KeyShift && Keymap::KeyPressed(Keymap::Act::SelectAllCmd))
      {
         s.sel.clear();
         for (int i = 0; i < (int)n.points.size(); i++)
            s.sel.push_back(i);
         s.selCount = n.points.size();
      }
   }

   // ---- columns

   const char* ToolGlyph(Tool t)
   {
      switch (t)
      {
      case Tool::Hand: return IconsInfinite::Hand;
      case Tool::Pen: return IconsInfinite::PenTool;
      case Tool::Draw: return IconsInfinite::Pencil;
      case Tool::Line: return IconsInfinite::LineTool;
      case Tool::Bend: return IconsInfinite::Bend;
      case Tool::Eraser: return IconsInfinite::Erase;
      case Tool::Stamp: return IconsInfinite::Capture;
      case Tool::Transform: return IconsInfinite::Range;
      case Tool::Smooth: return IconsInfinite::Curve;
      default: return IconsInfinite::Pointer;
      }
   }

   const char* ToolTip(Tool t)
   {
      switch (t)
      {
      case Tool::Hand: return T("Hand (H)");
      case Tool::Pen: return T("Pen (P)");
      case Tool::Draw: return T("Draw (D)");
      case Tool::Line: return T("Line (L)");
      case Tool::Bend: return T("Bend (B)");
      case Tool::Eraser: return T("Eraser (E)");
      case Tool::Stamp: return T("Stamp (S); N cycles shapes");
      case Tool::Transform: return T("Transform (T): drag to scale selection around its centre");
      case Tool::Smooth: return T("Smooth (M)");
      default: return T("Select (A)");
      }
   }

   void DrawToolButtons(bool row)
   {
      State& s = S();
      static std::vector<int> sToolOrder;
      if ((int)sToolOrder.size() != (int)Tool::Count)
      {
         sToolOrder.resize((size_t)Tool::Count);
         for (int i = 0; i < (int)Tool::Count; i++) sToolOrder[(size_t)i] = i;
      }
      int drawn = 0;
      for (int slot : ReorderDrag::Order("CETOOL", (int)sToolOrder.size(), !row))
      {
         if (drawn++ > 0 && row)
            FormParts::Inline(0.0f, tok::space_1);
         ReorderDrag::Flow(slot);
         const int t = sToolOrder[(size_t)slot];
         const std::string id = "##ceTool" + std::to_string(t);
         if (PanelKit::ToolChip(id.c_str(), ToolGlyph((Tool)t), s.tool == (Tool)t, ToolTip((Tool)t)))
            s.tool = (Tool)t;
         ReorderDrag::Item(slot, nullptr);
      }
      if (const ReorderDrag::Move m = ReorderDrag::End())
      {
         const int moved = sToolOrder[(size_t)m.from];
         sToolOrder.erase(sToolOrder.begin() + m.from);
         sToolOrder.insert(sToolOrder.begin() + m.to, moved);
      }
   }

   // The page strip: one chip per open page, then +. Scrolls sideways when the pages outgrow it.
   bool WasRecorded(uint64_t uid);

   // The chip's kind (§8.2): a curve, a formula, a recorded take, or one channel of a motion group.
   const char* PageGlyph(GraphNode& gn)
   {
      const MSEGNode* n = AsMseg(&gn);
      if (n != nullptr && n->motionGroup != 0)
         return IconsInfinite::Family3d;
      if (n != nullptr && n->source == 1)
         return IconsInfinite::Code;
      return WasRecorded(gn.uid) ? IconsInfinite::RecordFill : IconsInfinite::Curve;
   }

   uint64_t sPendingDelete = 0;   // Delete Curve: done at the next strip draw, so this frame never holds a dead node

   void DrawPageStrip(float width)
   {
      if (sPendingDelete != 0)
      {
         DeletePage(sPendingDelete);
         sPendingDelete = 0;
      }
      State& s = S();
      const std::vector<GraphNode*> pages = ModePages();
      std::vector<PagePicker::Entry> entries;
      int current = -1;
      for (int i = 0; i < (int)pages.size(); i++)
      {
         GraphNode* gn = pages[i];
         const MSEGNode* pn = AsMseg(gn);
         std::string title = pn->pageName.empty() ? NodeTitleWithInstance(*gn) : pn->pageName;
         if (pn->pageName.empty() && pn->motionGroup != 0 && pn->motionChannel >= 0 && pn->motionChannel < 3)
            title += std::string(" ") + "XYZ"[pn->motionChannel];
         entries.push_back({ title, pn->pageColor, PageGlyph(*gn) });
         if (gn->uid == s.page)
            current = i;
      }
      PagePicker::Options opt;
      opt.maxW = std::max(1.0f, width - PanelKit::Chip() - tok::space_1);
      opt.canClose = true; // middle-click a chip: close the page, the node stays
      uint64_t closeUid = 0;
      PagePicker::RenameKey("##cePages", entries, current);
      const PagePicker::Result r = PagePicker::Draw("##cePages", entries, current, T("New curve"), opt);
      GraphNode* gn = r.index >= 0 && r.index < (int)pages.size() ? pages[r.index] : nullptr;
      switch (r.act)
      {
      case PagePicker::Act::Select: ShowPage(gn->uid); break;
      case PagePicker::Act::Add:
         if (s.motion)
            ImGui::OpenPopup("##ceAddMenu");
         else
            AddPage();
         break;
      case PagePicker::Act::Rename:
         PushUndoCheckpoint("Rename Curve");
         AsMseg(gn)->pageName = r.name;
         gPatchDirty = true;
         break;
      case PagePicker::Act::Recolor:
         PushUndoCheckpoint("Colour Curve");
         AsMseg(gn)->pageColor = r.color;
         gPatchDirty = true;
         break;
      case PagePicker::Act::Move:
      {
         auto ordered = Pages(true);
         GraphNode* target = pages[r.to];
         const auto source = std::find(ordered.begin(), ordered.end(), gn);
         if (source != ordered.end())
         {
            PushUndoCheckpoint("Reorder Curves");
            ordered.erase(source);
            auto at = std::find(ordered.begin(), ordered.end(), target);
            if (r.to > r.index && at != ordered.end())
               ++at; // moving right lands after the target
            ordered.insert(at, gn);
            for (size_t i = 0; i < ordered.size(); ++i)
               AsMseg(ordered[i])->editorOrder = (int)i;
            gPatchDirty = true;
         }
         break;
      }
      case PagePicker::Act::Duplicate:
         // The canvas duplicate (Shift+D) on this curve's node; the copy is selected and its page comes up.
         if (gEditor != nullptr)
         {
            ed::EditorContext* prev = ed::GetCurrentEditor();
            ed::SetCurrentEditor(gEditor);
            ed::ClearSelection();
            ed::SelectNode(gn->NodeId(), false);
            ed::SetCurrentEditor(prev);
            gRequestDuplicate = true;
         }
         break;
      case PagePicker::Act::Delete: sPendingDelete = gn->uid; break;
      case PagePicker::Act::Close: closeUid = gn->uid; break;
      default: break;
      }
      if (closeUid != 0)
      {
         s.closed.push_back(closeUid);
         if (s.page == closeUid)
         {
            s.page = 0;
            ClearSelection();
         }
      }
      if (MenuParts::BeginPopup("##ceAddMenu"))
      {
         if (MenuParts::Item(T("Curve")))
            AddPage();
         MenuParts::Separator();
         static const char* kGroups[] = { "Position", "Rotation", "Scale" };
         for (int k = 0; k < 3; k++)
            if (MenuParts::Item(T(kGroups[k])))
               AddGroup(k);
         MenuParts::EndPopup();
      }
   }

   // ---- side panel rows: the 3D View's (View3DPanel.cpp Card/FieldLabel/...Row), so both panels read the same.

   inline float FieldLabelW() { return UiDensity::IsCompact() ? 74.0f : 100.0f; }
   float sFieldW = tok::curve_editor_field_w;
   std::string sCard; // the open card: rows share labels across cards ("Start" in Loop and Point)

   std::string RowId(const char* label) { return FormParts::Id((sCard + "/" + label).c_str()); }

   bool Card(const char* title, bool startOpen = true)
   {
      static std::map<std::string, bool> sOpen;
      auto found = sOpen.find(title);
      bool open = found != sOpen.end() ? found->second : startOpen;
      SectionCard::Begin();
      SectionCard::MarkHeader();
      sCard = title;
      ImGui::PushID(title);
      const float h = ImGui::GetTextLineHeight() + tok::space_0_5;
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float w = Ui::AvailW();
      if (UiInteract::Hit("##head", ImVec2(w, h)))
         open = !open;
      sOpen[title] = open;
      const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 c(p.x + tok::space_1_25, p.y + h * 0.5f);
      LayerParts::Disclosure(dl, c, open);
      Surface::Text(dl, ImVec2(p.x + tok::space_4, p.y + 1.0f), text, title);
      ImGui::PopID();
      return open;
   }

   void FieldLabel(const char* text)
   {
      ImGui::AlignTextToFramePadding();
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float h = ImGui::GetFrameHeight();
      ImGui::PushClipRect(p, ImVec2(p.x + FieldLabelW() - ImGui::GetCursorPosX() - tok::space_1, p.y + h), true);
      ImGui::TextColored(ImVec4(t.x, t.y, t.z, tok::alpha_label), "%s", text);
      ImGui::PopClipRect();
      FormParts::Inline(FieldLabelW());
   }

   // The checkpoint holds the value from before the grab, though the first frame of a drag already moved it.
   void UndoableFrom(float* v, float was, const char* what)
   {
      if (!ImGui::IsItemActivated())
         return;
      const float now = *v;
      *v = was;
      PushUndoCheckpoint(what);
      *v = now;
   }

   bool FloatRow(const char* label, float* v, float lo, float hi, const char* fmt, ImGuiSliderFlags flags = 0,
                 const char* undo = "Edit Curve")
   {
      FieldLabel(label);
      ImGui::SetNextItemWidth(sFieldW);
      const float was = *v;
      const bool changed = FieldWell::Slider(RowId(label).c_str(), v, lo, hi, fmt, flags);
      UndoableFrom(v, was, undo);
      return changed;
   }

   bool ComboRow(const char* label, int* v, const std::vector<std::string>& names, const char* undo = "Edit Curve")
   {
      FieldLabel(label);
      ImGui::SetNextItemWidth(sFieldW);
      const int shown = std::clamp(*v, 0, (int)names.size() - 1);
      bool changed = false;
      if (MenuParts::BeginCombo(RowId(label).c_str(), T(names[shown].c_str())))
      {
         for (int i = 0; i < (int)names.size(); i++)
            if (MenuParts::Choice(T(names[i].c_str()), i == *v) && i != *v)
            {
               if (undo != nullptr) // nullptr: a panel option, not the patch
                  PushUndoCheckpoint(undo);
               *v = i;
               changed = true;
            }
         MenuParts::EndCombo();
      }
      return changed;
   }

   bool BoolRow(const char* label, bool* v, const char* undo = "Edit Curve")
   {
      bool on = *v;
      if (!FormParts::Check(label, &on, false, RowId(label).c_str()))
         return false;
      if (undo != nullptr)
         PushUndoCheckpoint(undo);
      *v = on;
      return true;
   }

   std::string TargetName(int nodeIndex, int paramIndex)
   {
      std::string name;
      if (GraphNode* gn = FindNodeByIndex(nodeIndex))
         name = NodeTitleWithInstance(*gn);
      const ParamRef* ref = Modulation::Instance().KnownParam(nodeIndex, paramIndex);
      name += ": ";
      name += ref != nullptr && !ref->name.empty() ? ref->name : std::string(T("param ")) + std::to_string(paramIndex);
      return name;
   }

   int TargetCount(const GraphNode& gn)
   {
      int count = 0;
      for (const auto& link : Modulation::Instance().Links())
         if (link.second.nodeIndex == gn.index)
            count++;
      return count;
   }

   void DrawTargets(const GraphNode& gn)
   {
      if (!Card(T("Targets")))
         return;
      Modulation& mod = Modulation::Instance();
      std::vector<std::pair<Modulation::Key, Modulation::Source>> rows;
      for (const auto& link : mod.Links())
         if (link.second.nodeIndex == gn.index)
            rows.push_back(link);
      if (rows.empty())
      {
         ImGui::TextDisabled("%s", T("Assign, then click a knob"));
         return;
      }
      for (const auto& [key, src] : rows)
      {
         ImGui::PushID(key.first * 4096 + key.second);
         const std::string name = TargetName(key.first, key.second);
         const float rowX = ImGui::GetCursorPosX(), rowW = Ui::AvailW();
         ImGui::AlignTextToFramePadding();
         ImGui::PushClipRect(ImGui::GetCursorScreenPos(), ImVec2(ImGui::GetCursorScreenPos().x + rowW - kIconW - tok::space_2, tok::curve_editor_targets_push_clip_rect_y), true);
         ImGui::TextUnformatted(name.c_str());
         ImGui::PopClipRect();
         FormParts::Inline(rowX + rowW - kIconW);
         if (PanelKit::ToolChip("##ceUnbind", IconsInfinite::Close, false, T("Remove target")))
         {
            PushUndoCheckpoint("Remove Curve Target");
            mod.Unbind(key.first, key.second);
            gPatchDirty = true;
            ImGui::PopID();
            break;
         }
         const ParamRef* ref = mod.KnownParam(key.first, key.second);
         float lo = src.lo, hi = src.hi;
         const float pmin = ref != nullptr ? ref->minValue : std::min(lo, hi);
         const float pmax = ref != nullptr ? ref->maxValue : std::max(lo, hi);
         bool changed = FloatRow(T("Low"), &lo, pmin, pmax, "%.3g");
         changed |= FloatRow(T("High"), &hi, pmin, pmax, "%.3g");
         if (changed)
         {
            mod.SetRange(key.first, key.second, lo, hi);
            gPatchDirty = true;
         }
         ImGui::PopID();
      }
   }

   // ---- Record page (§8.9): a take from a CC, a knob or the wired input becomes points (D9)

   enum class RecPhase
   {
      Idle,
      Learning, // waiting for the next CC moved
      Picking,  // waiting for a knob click on the canvas
      Waiting,  // armed, waiting for the start (next bar, play)
      Recording
   };

   struct Rec
   {
      int source = 0; // 0 Learn CC, 1 Any knob, 2 Wired input
      int mode = CurveRecorder::kOverwrite;
      int start = 0;  // 0 Now, 1 Next bar, 2 On play
      int length = 0; // 0 Fixed (the page's length), 1 Auto (the stop sets it, in bars)
      bool inLoop = false, quantise = false;
      RecPhase phase = RecPhase::Idle;
      uint64_t uid = 0;
      bool cc = false;
      int ccDevice = 0, ccChannel = 0, ccController = 0;
      bool ccNote = false;
      int knobNode = -1, knobParam = -1;
      double clock = 0.0, passSec = 1.0;
      long long bar = 0;
      float x = 0.0f;
      CurveRecorder::Take take;
      std::vector<uint64_t> recorded; // pages a take landed on: their chip shows the record glyph
      std::string error;
   };

   Rec& R()
   {
      static Rec r;
      return r;
   }

   bool WasRecorded(uint64_t uid) { return std::find(R().recorded.begin(), R().recorded.end(), uid) != R().recorded.end(); }

   std::string RecSourceName(const MSEGNode& n)
   {
      const Rec& r = R();
      char buf[96];
      switch (r.source)
      {
      case 0:
         if (!r.cc)
            return T("Next CC moved");
         std::snprintf(buf, sizeof buf, "%s · ch %d", Platform::MidiBindingName(r.ccNote, r.ccController).c_str(), r.ccChannel + 1);
         return buf;
      case 1: return r.knobNode >= 0 ? TargetName(r.knobNode, r.knobParam) : std::string(T("Next knob clicked"));
      default: return n.trigger != nullptr ? std::string(T("trig input")) : std::string(T("Nothing wired"));
      }
   }

   bool ReadRecSource(MSEGNode& n, float& v)
   {
      Rec& r = R();
      switch (r.source)
      {
      case 0:
      {
         Platform::MidiDeviceId dev = (Platform::MidiDeviceId)r.ccDevice;
         Platform::MidiRebindStaleDevice(dev, r.ccChannel, r.ccController, r.ccNote);
         r.ccDevice = (int)dev;
         return Platform::MidiRead(dev, r.ccChannel, r.ccController, r.ccNote, v);
      }
      case 1:
      {
         const ParamRef* ref = Modulation::Instance().KnownParam(r.knobNode, r.knobParam);
         if (ref == nullptr)
            return false;
         if (ref->valueToPos != nullptr)
            v = ref->valueToPos(ref->shownValue, ref->minValue, ref->maxValue);
         else
            v = ref->maxValue > ref->minValue ? (ref->shownValue - ref->minValue) / (ref->maxValue - ref->minValue) : 0.0f;
         v = std::clamp(v, 0.0f, 1.0f);
         return true;
      }
      default:
         if (n.trigger == nullptr)
            return false;
         v = std::clamp(n.trigger->Value01(), 0.0f, 1.0f);
         return true;
      }
   }

   double BarSeconds()
   {
      const Transport& tr = Transport::Instance();
      return tr.BeatsPerBar() * 60.0 / std::max(1.0, (double)tr.Tempo());
   }

   double PassSeconds(const MSEGNode& n)
   {
      if (n.OnSeconds())
         return 1.0 / std::max(1.0e-6, n.PassesPerSecond());
      return n.BeatsPerPass() * 60.0 / std::max(1.0, (double)Transport::Instance().Tempo());
   }

   void RecWait()
   {
      Rec& r = R();
      const Transport& tr = Transport::Instance();
      r.bar = (long long)std::floor(tr.Beats() / tr.BeatsPerBar());
      r.phase = RecPhase::Waiting;
   }

   void RecArm(const GraphNode& gn, MSEGNode& n)
   {
      Rec& r = R();
      r.uid = gn.uid;
      r.error.clear();
      if (r.source == 0 && !r.cc)
      {
         std::string err;
         if (!Platform::MidiStart(err))
         {
            r.error = err.empty() ? T("No MIDI input") : err;
            return;
         }
         Platform::MidiCCValue stale;
         Platform::MidiPollLastTouched(stale); // only a move after the arm counts
         r.phase = RecPhase::Learning;
         return;
      }
      if (r.source == 1 && r.knobNode < 0)
      {
         r.phase = RecPhase::Picking;
         gCurveRecordPicking = true;
         return;
      }
      if (r.source == 2 && n.trigger == nullptr)
      {
         r.error = T("Wire a modulator into trig");
         return;
      }
      RecWait();
   }

   void RecStop(bool commit)
   {
      Rec& r = R();
      GraphNode* gn = FindNodeByUid(r.uid);
      MSEGNode* n = AsMseg(gn);
      if (commit && r.phase == RecPhase::Recording && n != nullptr && r.take.Samples() >= 2)
      {
         PushUndoCheckpoint("Record Curve");
         float scale = 1.0f;
         if (r.length == 1)
         {
            const double barSec = BarSeconds();
            const double bars = std::max(1.0, std::round(r.clock / barSec));
            n->rateMode = LFONode::kRateBeats;
            n->rateBeats = (float)(bars * Transport::Instance().BeatsPerBar() * std::clamp((double)n->speed, 0.25, 4.0));
            scale = (float)(1.0 / (bars * barSec));
         }
         const bool inLoop = r.inLoop && n->loop;
         const float a = inLoop ? std::min(n->loopStart, n->loopEnd) : 0.0f;
         const float b = inLoop ? std::max(n->loopStart, n->loopEnd) : 1.0f;
         r.take.Commit(n->points, S().thinning, MSEGNode::kMaxPoints, scale, a, b, r.quantise ? (float)GridStep(*n) : 0.0f);
         n->source = 0;
         n->Normalize();
         if (S().page == r.uid)
            ClearSelection();
         if (!WasRecorded(r.uid))
            r.recorded.push_back(r.uid);
         gPatchDirty = true;
      }
      r.phase = RecPhase::Idle;
      gCurveRecordPicking = false;
   }

   // Once a frame, whichever page is on show: learn, wait for the start, then sample the source.
   void TickRecord()
   {
      Rec& r = R();
      if (r.phase == RecPhase::Idle)
         return;
      MSEGNode* n = AsMseg(FindNodeByUid(r.uid));
      if (n == nullptr || Keymap::Cancel(false))
      {
         RecStop(false);
         return;
      }
      const Transport& tr = Transport::Instance();
      switch (r.phase)
      {
      case RecPhase::Learning:
      {
         Platform::MidiCCValue last;
         if (Platform::MidiPollLastTouched(last) && last.channel >= 0 && last.controller >= 0)
         {
            r.cc = true;
            r.ccDevice = (int)last.device;
            r.ccChannel = last.channel;
            r.ccController = last.controller;
            r.ccNote = last.isNote;
            RecWait();
         }
         break;
      }
      case RecPhase::Picking:
         if (!gCurveRecordPicking) // Esc or right-click on the canvas
            r.phase = r.knobNode >= 0 ? RecPhase::Waiting : RecPhase::Idle;
         if (r.phase == RecPhase::Waiting)
            RecWait();
         break;
      case RecPhase::Waiting:
      {
         const long long bar = (long long)std::floor(tr.Beats() / tr.BeatsPerBar());
         const bool go = r.start == 0 || (tr.IsPlaying() && (r.start == 2 || bar != r.bar));
         if (!tr.IsPlaying())
            r.bar = bar;
         if (go)
         {
            r.phase = RecPhase::Recording;
            r.clock = 0.0;
            r.passSec = PassSeconds(*n);
            r.take.Begin(r.mode);
         }
         else
            break;
      }
         [[fallthrough]];
      case RecPhase::Recording:
      {
         float v = 0.0f;
         if (!ReadRecSource(*n, v))
            break;
         const bool once = r.length == 0 && r.mode == CurveRecorder::kOverwrite;
         if (r.length == 1)
            r.x = (float)r.clock;
         else
            r.x = once ? (float)std::min(1.0, r.clock / r.passSec) : (float)(std::fmod(r.clock, r.passSec) / r.passSec);
         r.take.Sample(r.clock, r.x, v);
         if (once && r.clock >= r.passSec)
         {
            RecStop(true); // Overwrite is one pass
            break;
         }
         r.clock += std::clamp((double)ImGui::GetIO().DeltaTime, 0.0, 0.1);   // ui-audit-ok: timing (record clock guard)
         break;
      }
      default: break;
      }
   }

   // The take so far, over the graph: Auto stretches it to the width while it grows.
   void DrawTake(ImDrawList* dl, const Areas& a, ImU32 col)
   {
      const Rec& r = R();
      if (r.phase != RecPhase::Recording || r.uid != S().page)
         return;
      const float scale = r.length == 1 ? (float)(1.0 / std::max(r.clock, 1.0e-3)) : 1.0f;
      for (const auto& run : r.take.runs)
         for (size_t i = 1; i < run.size(); i++)
            // ui-content-begin: curve graph: the recorded take
            dl->AddLine(a.P(run[i - 1].x * scale, run[i - 1].y), a.P(run[i].x * scale, run[i].y), col, tok::curve_editor_take_stroke);
            // ui-content-end
      TimeRuler::Playhead(dl, a.X(r.x * scale), a.y0, a.y1, a.x0, a.x1);
   }

   const char* RecTip()
   {
      switch (R().phase)
      {
      case RecPhase::Learning: return T("Move a CC to record it; Esc stops");
      case RecPhase::Picking: return T("Click the knob to record; Esc stops");
      case RecPhase::Waiting: return R().start == 1 ? T("Starts on the next bar") : T("Starts when the transport plays");
      case RecPhase::Recording: return T("Recording: click to stop");
      default: return T("Record a take into this curve");
      }
   }

   void DrawRecordCard(GraphNode& gn, MSEGNode& n)
   {
      Rec& r = R();
      if (!Card(T("Record"), false))
         return;
      static const std::vector<std::string> kSource = { "Learn CC", "Any knob", "Wired input" };
      static const std::vector<std::string> kMode = { "Overwrite", "Touch", "Latch" };
      static const std::vector<std::string> kStart = { "Now", "Next bar", "On play" };
      static const std::vector<std::string> kLength = { "Fixed", "Auto" };
      Ui::BeginDisabled(r.phase != RecPhase::Idle);
      int source = r.source;
      if (ComboRow(T("Source"), &source, kSource, nullptr))
         r.source = source;
      FieldLabel(T("From"));
      const std::string from = RecSourceName(n);
      if (ActionButton::Draw((from + "##ceRecFrom").c_str(), ImVec2(sFieldW, 0.0f)))
      {
         r.cc = false; // learn again
         r.knobNode = r.knobParam = -1;
      }
      if (ImGui::IsItemHovered())
         HelpTip("%s", T("Click to pick again on the next take"));
      ComboRow(T("Mode"), &r.mode, kMode, nullptr);
      ComboRow(T("Start"), &r.start, kStart, nullptr);
      ComboRow(T("Length"), &r.length, kLength, nullptr);
      Ui::BeginDisabled(!n.loop);
      BoolRow(T("Loop only"), &r.inLoop, nullptr);
      Ui::EndDisabled();
      BoolRow(T("Quantise"), &r.quantise, nullptr);
      Ui::EndDisabled();
      FieldLabel(T("Take"));
      const bool live = r.phase != RecPhase::Idle && r.uid == gn.uid;
      if (ActionButton::Draw(live ? T("Stop") : T("Record"), ImVec2(sFieldW, 0.0f), live ? ActionButton::Kind::Learn : ActionButton::Kind::Plain))
      {
         if (live)
            RecStop(true);
         else
         {
            RecStop(false);
            RecArm(gn, n);
         }
      }
      if (ImGui::IsItemHovered())
         HelpTip("%s", RecTip());
      if (!r.error.empty())
         ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(tok::U32(tok::danger_hover)), "%s", r.error.c_str());
   }

   void DrawInspector(GraphNode& gn, MSEGNode& n)
   {
      State& s = S();
      sCard.clear();
      if (Card(T("Source")))
      {
         static const std::vector<std::string> kSource = { "Points", "Expression" };
         int source = n.source;
         if (ComboRow(T("Source"), &source, kSource, "Curve Source"))
         {
            n.source = source;
            gPatchDirty = true;
         }
         if (n.source == 1)
         {
            FieldLabel("f(t)");
            ImGui::SetNextItemWidth(sFieldW);
            const std::string was = n.expression;
            if (FieldWell::InputText(RowId("f(t)").c_str(), &n.expression))
               gPatchDirty = true;
            if (ImGui::IsItemActivated())
            {
               const std::string now = n.expression;
               n.expression = was;
               PushUndoCheckpoint("Curve Expression");
               n.expression = now;
            }
            if (!n.RefreshExpression())
               ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(tok::U32(tok::danger_hover)), "%s", n.ExpressionError().c_str());
            FieldLabel(T("Points"));
            if (ActionButton::Draw(T("Bake"), ImVec2(sFieldW, 0.0f)))
            {
               PushUndoCheckpoint("Bake Curve");
               n.BakeExpression(s.thinning * 0.1f);
               ClearSelection();
               gPatchDirty = true;
            }
            if (ImGui::IsItemHovered())
               HelpTip("%s", T("Turn the formula into points you can edit"));
         }
      }
      if (Card(T("Time")))
      {
         int mode = n.rateMode;
         if (ComboRow(T("Time"), &mode, MSEGNode::RateModeNames(), "Curve Time Base"))
            n.rateMode = mode;
         switch (n.rateMode)
         {
         case LFONode::kRateBeats: FloatRow(T("Length"), &n.rateBeats, params::MSEG::rate_beats_lo, params::MSEG::rate_beats_hi, "%.3g beats", ImGuiSliderFlags_Logarithmic); break;
         case LFONode::kRateSynced:
         {
            int div = MusicTime::NearestRateDivision(n.rateBeats);
            if (ComboRow(T("Length"), &div, MusicTime::RateDivisionList(), "Curve Length"))
               n.rateBeats = (float)MusicTime::BeatsFor((MusicTime::RateDivision)div);
            break;
         }
         case LFONode::kRateHz: FloatRow(T("Rate"), &n.rateHz, params::MSEG::rate_hz_lo, params::MSEG::rate_hz_hi, "%.2f Hz", ImGuiSliderFlags_Logarithmic); break;
         case MSEGNode::kRateSeconds: FloatRow(T("Length"), &n.lengthSec, params::MSEG::length_sec_lo, params::MSEG::length_sec_hi, "%.2f s", ImGuiSliderFlags_Logarithmic); break;
         default:
            FloatRow(T("Length"), &n.lengthFrames, params::MSEG::length_frames_lo, params::MSEG::length_frames_hi, "%.0f frames", ImGuiSliderFlags_Logarithmic);
            n.lengthFrames = std::max(1.0f, std::round(n.lengthFrames));
            FloatRow(T("FPS"), &n.fps, params::MSEG::fps_lo, params::MSEG::fps_hi, "%.3g");
            break;
         }
         FloatRow(T("Speed"), &n.speed, params::MSEG::speed_lo, params::MSEG::speed_hi, "%.2fx", ImGuiSliderFlags_Logarithmic);
         static const std::vector<std::string> kPlay = { "Repeat", "Once", "Ping-pong" };
         int play = n.play;
         if (ComboRow(T("Play"), &play, kPlay, "Curve Play"))
            n.play = play;
         BoolRow(T("Free run"), &n.freeRun, "Curve Free Run");
      }

      if (Card(T("Loop")))
      {
         BoolRow(T("Loop"), &n.loop, "Curve Loop");
         Ui::BeginDisabled(!n.loop);
         FloatRow(T("Start"), &n.loopStart, 0.0f, 1.0f, "%.3f");
         FloatRow(T("End"), &n.loopEnd, 0.0f, 1.0f, "%.3f");
         FieldLabel(T("Keep"));
         if (ActionButton::Draw(T("Crop to Loop"), ImVec2(sFieldW, 0.0f)))
         {
            const float a = std::clamp(std::min(n.loopStart, n.loopEnd), 0.0f, 1.0f);
            const float b = std::clamp(std::max(n.loopStart, n.loopEnd), 0.0f, 1.0f);
            PushUndoCheckpoint("Crop Curve");
            if (CurveEdit::Crop(n.points, a, b))
            {
               const float kept = b - a;
               switch (n.rateMode)
               {
               case LFONode::kRateSynced: n.rateMode = LFONode::kRateBeats; [[fallthrough]];
               case LFONode::kRateBeats: n.rateBeats *= kept; break;
               case LFONode::kRateHz: n.rateHz /= kept; break;
               case MSEGNode::kRateSeconds: n.lengthSec *= kept; break;
               default: n.lengthFrames = std::max(1.0f, std::round(n.lengthFrames * kept)); break;
               }
               n.loop = false;
               n.loopStart = 0.0f;
               n.loopEnd = 1.0f;
               n.Normalize();
               ClearSelection();
            }
         }
         if (ImGui::IsItemHovered())
            HelpTip("%s", T("Keep only the looped part; the length shrinks to it"));
         Ui::EndDisabled();
      }

      if (!s.sel.empty() && Card(s.sel.size() == 1 ? T("Point") : T("Points")))
      {
         static const std::vector<std::string> kInterp = { "Constant", "Linear", "Bend", "Bezier", "Easing" };
         static const std::vector<std::string> kHandles = { "Auto Clamped", "Auto", "Vector", "Aligned", "Free" };
         const int first = s.sel.front();
         int interp = first < (int)n.points.size() ? n.points[first].interp : 0;
         FieldLabel(T("Curve"));
         ImGui::SetNextItemWidth(sFieldW);
         if (MenuParts::BeginCombo(RowId("Curve").c_str(), T(kInterp[std::clamp(interp, 0, (int)kInterp.size() - 1)].c_str())))
         {
            for (int i = 0; i < (int)kInterp.size(); i++)
               if (MenuParts::Choice(T(kInterp[i].c_str()), i == interp))
                  SetInterp(n, i);
            MenuParts::EndCombo();
         }
         if (interp == ModShapes::kInterpEasing && first < (int)n.points.size())
         {
            const int ease = n.points[first].easing;
            FieldLabel(T("Easing"));
            ImGui::SetNextItemWidth(sFieldW);
            if (MenuParts::BeginCombo(RowId("Easing").c_str(), T(ModShapes::MsegEaseName(ease))))
            {
               for (int e = 0; e < ModShapes::kEaseCount; e++)
                  if (MenuParts::Choice(T(ModShapes::MsegEaseName(e)), e == ease) && e != ease)
                  {
                     PushUndoCheckpoint("Curve Easing");
                     for (int i : s.sel)
                        if (i < (int)n.points.size())
                           n.points[i].easing = (uint8_t)e;
                  }
               MenuParts::EndCombo();
            }
         }
         int handle = first < (int)n.points.size() ? n.points[first].handle : 0;
         FieldLabel(T("Handles"));
         ImGui::SetNextItemWidth(sFieldW);
         if (MenuParts::BeginCombo(RowId("Handles").c_str(), T(kHandles[std::clamp(handle, 0, 4)].c_str())))
         {
            for (int i = 0; i < (int)kHandles.size(); i++)
               if (MenuParts::Choice(T(kHandles[i].c_str()), i == handle))
                  SetHandle(n, i);
            MenuParts::EndCombo();
         }
         if (s.sel.size() == 1 && first < (int)n.points.size())
         {
            const MSEGNode::Point p = n.points[first];
            float x = p.x, y = p.y;
            Ui::BeginDisabled(first == 0 || first == (int)n.points.size() - 1);
            FieldLabel(T("Time"));
            ImGui::SetNextItemWidth(sFieldW);
            if (FieldWell::Slider(RowId("Time").c_str(), &x, 0.0f, 1.0f, "%.4f"))
               n.MovePoint(first, x, p.y);
            UndoOnGrab();
            Ui::EndDisabled();
            FieldLabel(T("Value"));
            ImGui::SetNextItemWidth(sFieldW);
            if (FieldWell::Slider(RowId("Value").c_str(), &y, 0.0f, 1.0f, "%.4f"))
               n.MovePoint(first, n.points[first].x, y);
            UndoOnGrab();
            if (p.interp == ModShapes::kInterpBend && first + 1 < (int)n.points.size())
               FloatRow(T("Bend"), &n.points[first].curve, -1.0f, 1.0f, "%.2f");
         }
      }

      if (s.tool == Tool::Stamp && Card(T("Stamp")))
      {
         FieldLabel(T("Shape"));
         ImGui::AlignTextToFramePadding();
         ImGui::TextUnformatted(T(ChosenName().c_str()));
         FieldLabel(T("Seed"));
         ImGui::SetNextItemWidth(sFieldW);
         FieldWell::Slider(RowId("Seed").c_str(), &s.seed, params::curve_editor::seed_lo, params::curve_editor::seed_hi, "%d");
         FieldLabel(T("Steps"));
         ImGui::SetNextItemWidth(sFieldW);
         FieldWell::Slider(RowId("Steps").c_str(), &s.steps, params::curve_editor::steps_lo, params::curve_editor::steps_hi, "%d");
         FieldLabel(T("Pulses"));
         ImGui::SetNextItemWidth(sFieldW);
         FieldWell::Slider(RowId("Pulses").c_str(), &s.pulses, 0, s.steps, "%d");
      }

      if (s.tool == Tool::Draw && Card(T("Draw")))
      {
         float pct = s.thinning * 100.0f;
         if (FloatRow(T("Thinning"), &pct, params::curve_editor::pct_lo, params::curve_editor::pct_hi, "%.1f%%", ImGuiSliderFlags_Logarithmic))
            s.thinning = pct / 100.0f;
      }

      DrawRecordCard(gn, n);

      DrawTargets(gn);

      if (Card(T("Voices")))
         BoolRow(T("Per voice"), &n.voice, "Curve Per Voice");
   }

   // The properties column, built as the 3D View's: a bordered panel, its title and close, then the cards.
   void DrawSide(GraphNode& gn, MSEGNode& n, ImVec2 size)
   {
      PushDockedPanelStyle(/*isChild=*/true);
      const ImVec2 savedPad = ImGui::GetStyle().WindowPadding;
      ImGui::GetStyle().WindowPadding = ImVec2(tok::space_3, tok::space_3);
      ImGui::BeginChild("##ceSide", size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
      ImGui::GetStyle().WindowPadding = savedPad;
      PopDockedPanelStyle();
      UiDensity::Compact compact;
      const float availW = Ui::AvailW();
      SectionCard::Title(T("Curve"));
      FormParts::Inline(availW - tok::space_4 + ImGui::GetStyle().WindowPadding.x);
      {
         const float sz = tok::curve_editor_sz;
         if (UiInteract::Hit("##ceSideClose", ImVec2(sz, sz)))
            S().sideOpen = false;
         const ImVec2 bmin = ImGui::GetItemRectMin(), bmax = ImGui::GetItemRectMax();
         glyph::DrawX(ImGui::GetWindowDrawList(), ImVec2((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f), sz * 0.65f,
                      ImGui::GetColorU32(ImGui::IsItemHovered() ? ImGuiCol_Text : ImGuiCol_TextDisabled));
      }
      // A child whose first card touches its top and sides (the 3D View's BeginCardColumn); only it scrolls.
      FormParts::BeginChildPadX("##ceProps", SectionCard::Pad());
      SectionCard::BeginWindow();
      Ui::JoinBelow();
      sFieldW = std::max(tok::curve_editor_field_w_min, Ui::AvailW() - FieldLabelW());
      DrawInspector(gn, n);
      SectionCard::EndWindow();
      EndChildSafe();
      compact.End(); // before the child closes: the pushes were made inside it
      EndChildSafe();
   }

   // The editing controls the header carries after the pages: snap, grid, Draw's thinning, Assign.
   // Picking a shape replaces the page (one undo step) and becomes the Stamp shape. A page with no targets yet arms
   // Assign, so the next knob clicked takes it: preset to assigned is the pick and one knob (M2).
   void ApplyShape(GraphNode& gn, MSEGNode& n, const CurveEdit::Points& shape)
   {
      if (shape.size() < tok::curve_editor_apply_shape_limit)
         return;
      PushUndoCheckpoint("Apply Curve Shape");
      n.points = shape;
      n.source = 0;
      n.Normalize();
      ClearSelection();
      gPatchDirty = true;
      if (TargetCount(gn) == 0)
         gCurveAssignUid = gn.uid;
   }

   void DrawLibraryMenu(GraphNode& gn, MSEGNode& n)
   {
      State& s = S();
      if (!MenuParts::BeginPopup("##ceLibMenu"))
         return;
      const char* shelf = nullptr;
      bool open = false;
      for (int i = 0; i < CurveLibrary::count; i++)
      {
         const CurveLibrary::Preset& pr = CurveLibrary::presets[i];
         if (shelf == nullptr || std::strcmp(shelf, pr.shelf) != 0)
         {
            if (open)
               MenuParts::EndMenu();
            shelf = pr.shelf;
            open = MenuParts::SubMenu(T(pr.shelf));
         }
         if (open && MenuParts::Item(T(pr.name), nullptr, s.preset == i))
         {
            s.preset = i;
            ApplyShape(gn, n, ChosenShape());
         }
      }
      if (open)
         MenuParts::EndMenu();
      if (MenuParts::SubMenu(T("Motion easings")))
      {
         for (int e = 0; e < ModShapes::kEaseCount; e++)
            if (MenuParts::Item(T(ModShapes::MsegEaseName(e)), nullptr, s.preset == CurveLibrary::count + e))
            {
               s.preset = CurveLibrary::count + e;
               ApplyShape(gn, n, ChosenShape());
            }
         MenuParts::EndMenu();
      }
      if (MenuParts::SubMenu(T("Mine")))
      {
         const std::vector<std::string> mine = MineNames();
         for (const std::string& name : mine)
            if (MenuParts::Item(name.c_str(), nullptr, s.preset < 0 && s.presetName == name))
            {
               CurveEdit::Points shape;
               if (LoadMine(n, name, shape))
               {
                  s.preset = -1;
                  s.presetName = name;
                  s.userPreset = shape;
                  ApplyShape(gn, n, shape);
               }
            }
         if (!mine.empty())
            MenuParts::Separator();
         if (MenuParts::Item(T("Save This Shape"), nullptr, false, n.source == 0))
         {
            s.presetName = SaveMine(n, NodeTitleWithInstance(gn));
            s.preset = -1;
            s.userPreset = n.points;
         }
         MenuParts::EndMenu();
      }
      MenuParts::EndPopup();
   }

   const char* AssignLabel() { return T("Assign"); }
   float AssignW() { return ImGui::CalcTextSize(AssignLabel()).x + tok::curve_editor_library_menu_scale * tok::space_3; }
   float GridW(const MSEGNode& n)
   {
      float w = 0.0f;
      for (const std::string& name : GridNames(n))
         w = std::max(w, ImGui::CalcTextSize(T(name.c_str())).x);
      return w + tok::curve_editor_grid_w_ratio * tok::space_3;
   }

   // The editing controls the header carries after the pages: snap, grid, Assign. One tile high each, like the 3D View's.
   float ControlsW(const MSEGNode& n) { return tok::curve_editor_controls_w_ratio * (kIconW + tok::space_1) + GridW(n) + tok::space_3 + AssignW(); }

   // Every header item starts on the row's top (Ui::RowAlign::Top).
   struct HeaderRow : Ui::Row
   {
      HeaderRow() : Ui::Row(Ui::Space::None, Ui::RowAlign::Top) {}
   };

   void DrawControls(GraphNode& gn, MSEGNode& n, const HeaderRow& row)
   {
      State& s = S();
      if (PanelKit::ToolChip("##ceLib", IconsInfinite::Library, ImGui::IsPopupOpen("##ceLibMenu"), T("Shapes")))
      {
         const ImVec2 bmax = ImGui::GetItemRectMax();
         ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMin().x, bmax.y + tok::space_1));
         ImGui::OpenPopup("##ceLibMenu");
      }
      DrawLibraryMenu(gn, n);
      row.Next(Ui::Space::S1);
      if (PanelKit::ToolChip("##ceSnap", IconsInfinite::Snap, s.snap, T("Snap to grid (G)")))
         s.snap = !s.snap;
      row.Next(Ui::Space::S1);
      Picker("##ceGrid", GridNames(n), GridIndex(n), GridW(n), T("Grid: snap and quantise (Q)"));
      row.Next(Ui::Space::S3);
      {
         const bool live = R().phase != RecPhase::Idle && R().uid == gn.uid;
         if (PanelKit::ToolChip("##ceRec", R().phase == RecPhase::Recording && live ? IconsInfinite::RecordFill : IconsInfinite::Record, live, RecTip()))
         {
            if (live)
               RecStop(true);
            else
            {
               RecStop(false);
               RecArm(gn, n);
            }
         }
      }
      row.Next(Ui::Space::S1);
      const bool armed = gCurveAssignUid == gn.uid;
      if (ActionButton::Draw(AssignLabel(), ImVec2(AssignW(), PanelKit::Chip()), armed ? ActionButton::Kind::Learn : ActionButton::Kind::Plain))
         gCurveAssignUid = armed ? 0 : gn.uid;
      if (ImGui::IsItemHovered())
      {
         const int targets = TargetCount(gn);
         char count[48];
         std::snprintf(count, sizeof count, targets == 1 ? T("%d target") : T("%d targets"), targets);
         HelpTip("%s. %s", T("Click a knob to drive it; Shift picks more, Esc stops"), count);
      }
   }

   // Header: pages on the left; the controls, the ghost toggle and the properties toggle pinned right, as the 3D View
   // pins its own. The side docks are too narrow for one row, so there the controls drop to their own row.
   void DrawHeader(GraphNode* gn, MSEGNode* n, bool side)
   {
      State& s = S();
      const HeaderRow row;
      const float availW = Ui::AvailW();
      const float startX = ImGui::GetCursorPosX();
      const float togglesW = n != nullptr ? tok::curve_editor_toggles_w_ratio * kIconW + tok::space_1 : 0.0f;
      const float controlsW = n != nullptr && !side ? ControlsW(*n) + tok::space_3 : 0.0f;
      // Mod | Motion: which kind of page the strip shows.
      float switchW = 0.0f;
      {
         static const char* kKinds[] = { "Mod", "Motion" };
         for (int k = 0; k < 2; k++)
         {
            const char* label = T(kKinds[k]);
            const float w = ImGui::CalcTextSize(label).x + tok::curve_editor_w_ratio * tok::space_3;
            if (k > 0)
               row.Next(Ui::Space::S1);
            ActionButton::Scoped() = s.motion == (k == 1) ? ActionButton::Kind::Selected : ActionButton::Kind::Plain;
            const std::string id = std::string(label) + "##ceKind" + std::to_string(k);
            if (ActionButton::Draw(id.c_str(), ImVec2(w, PanelKit::Chip())) && s.motion != (k == 1))
            {
               s.motion = k == 1;
               const std::vector<GraphNode*> pages = ModePages();
               s.page = pages.empty() ? 0 : pages.front()->uid;
               ClearSelection();
            }
            ActionButton::Scoped() = ActionButton::Kind::Plain;
            switchW += w + (k > 0 ? tok::space_1 : 0.0f);
         }
         row.Next(Ui::Space::S3);
         switchW += tok::space_3;
      }
      DrawPageStrip(std::max(1.0f, availW - switchW - togglesW - controlsW - (n != nullptr ? tok::space_3 : 0.0f)));
      if (n == nullptr)
         return;
      const float rightX = startX + availW - togglesW;
      if (!side)
      {
         row.Next(Ui::Space::S3);
         Ui::ColumnAt(rightX - tok::space_3 - ControlsW(*n));
         DrawControls(*gn, *n, row);
      }
      row.Next(Ui::Space::S3);
      Ui::ColumnAt(rightX);
      if (PanelKit::ToolChip("##ceGhost", s.ghost ? IconsInfinite::Eye : IconsInfinite::EyeOff, s.ghost, T("Show other curves")))
         s.ghost = !s.ghost;
      row.Next(Ui::Space::S1);
      if (PanelKit::ToolChip("##ceSide", IconsInfinite::Edit, s.sideOpen, T("Properties (N)")))
         s.sideOpen = !s.sideOpen;
   }

   void DrawDockMenu()
   {
      const ImVec2 mn = ImGui::GetWindowPos(), mx(mn.x + ImGui::GetWindowSize().x, mn.y + PanelKit::Chip() + tok::space_3);
      if (MenuParts::RightPressed() && ImGui::IsMouseHoveringRect(mn, mx) && !ImGui::IsAnyItemHovered() &&
          ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
         ImGui::OpenPopup("##curveDockMenu");
      if (MenuParts::TestOpen("##curveDockMenu"))
         ImGui::OpenPopup("##curveDockMenu");
      if (MenuParts::BeginPopup("##curveDockMenu"))
      {
         if (MenuParts::SubMenu(T("Dock Position")))
         {
            static const char* kDocks[] = { "Bottom", "Top" };
            static const int kCodes[] = { 0, 3 };
            for (int i = 0; i < 2; i++)
               if (MenuParts::Item(T(kDocks[i]), nullptr, gCurveEditorDock == kCodes[i]))
                  gCurveEditorDock = kCodes[i];
            MenuParts::EndMenu();
         }
         std::vector<GraphNode*> closed;
         for (GraphNode* gn : Pages(true))
            if (IsClosed(gn->uid))
               closed.push_back(gn);
         if (MenuParts::SubMenu(T("Reopen Page"), !closed.empty()))
         {
            for (GraphNode* gn : closed)
               if (MenuParts::Item(NodeTitleWithInstance(*gn).c_str()))
                  ShowPage(gn->uid);
            MenuParts::EndMenu();
         }
         MenuParts::Separator();
         if (MenuParts::Item(T("Close Curve Editor")))
            gCurveEditorOpen = false;
         MenuParts::EndPopup();
      }
   }

   void DrawGraphArea(MSEGNode& n, ImVec2 size)
   {
      State& s = S();
      const ImVec2 at = ImGui::GetCursorScreenPos();
      UiInteract::Hit("##ceGraph", ImVec2(std::max(1.0f, size.x), std::max(1.0f, size.y)),
                             ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
      const bool hovered = ImGui::IsItemHovered();
      const Areas a { at.x, at.x + size.x, at.y, at.y + kRulerH, at.y + size.y };
      if (!s.sel.empty() && s.selCount != n.points.size() && s.drag == Drag::None)
         ClearSelection(); // the points changed elsewhere (card, undo, agent): indices no longer hold
      const bool formula = n.source == 1; // an expression page has no points: it only pans and zooms
      const int hover = hovered && !formula ? PointAt(a, n, ImGui::GetIO().MousePos) : -1;
      if (!formula || s.tool == Tool::Hand || ImGui::GetIO().MouseWheel != 0.0f)
         HandleGraphInput(a, n, hovered, hover);
      if (!s.sel.empty())
         s.selCount = n.points.size(); // edits made here keep the selection's count in step
      if (hovered || s.drag != Drag::None)
      {
         if (s.tool == Tool::Hand || s.drag == Drag::Pan)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
         else if (s.tool != Tool::Select && s.tool != Tool::Eraser)
            ToolCursor::Badge(ToolGlyph(s.tool));
      }
      DrawCurveMenu(n);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      DrawRuler(dl, a, n);
      DrawGraph(dl, a, n, hover);
   }

   void DrawPanel()
   {
      gCurveEditorClaimedKeys = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && !ImGui::GetIO().WantTextInput;
      FollowCanvasSelection();
      DrawDockMenu();
      State& s = S();
      if (AsMseg(PageNode()) == nullptr || IsClosed(s.page))
      {
         const std::vector<GraphNode*> pages = ModePages();
         s.page = pages.empty() ? 0 : pages.front()->uid;
         ClearSelection();
      }
      TickRecord();
      TickGroup();
      GraphNode* gn = PageNode();
      MSEGNode* n = AsMseg(gn);
      if (gCurveAssignUid != 0 && AsMseg(FindNodeByUid(gCurveAssignUid)) == nullptr)
         gCurveAssignUid = 0;

      const bool side = gCurveEditorDock == 1 || gCurveEditorDock == 2;
      DrawHeader(gn, n, side);
      Ui::Spacer(Ui::Space::S1);   // breathing room between the header chips and the ruler / side card
      if (n == nullptr)
      {
         const ImVec2 avail = Ui::Avail();
         const ImVec2 mn = ImGui::GetCursorScreenPos();
         // A press here makes the page and the same drag draws its curve: draw, Assign, click a knob.
         UiInteract::Hit("##ceEmpty", ImVec2(std::max(1.0f, avail.x), std::max(1.0f, avail.y)));
         if (ImGui::IsItemActivated())
         {
            AddPage();
            S().strokePending = true;
         }
         EmptyState::Draw(mn, ImVec2(mn.x + avail.x, mn.y + avail.y), T("No curve yet"), T("Draw here to make one"));
         return;
      }
      HandleKeys(*n);
      const float gap = tok::space_2;
      if (side)
      {
         // Rows: tools, controls, graph, then the properties under it. Every height is exact, so nothing scrolls.
         DrawToolButtons(true);
         {
            const HeaderRow row;
            DrawControls(*gn, *n, row);
         }
         const ImVec2 avail = Ui::Avail();
         const float spacing = ImGui::GetStyle().ItemSpacing.y;
         const float graphH = s.sideOpen ? std::max(tok::curve_editor_graph_h_min, avail.y * 0.5f) : std::max(1.0f, avail.y);
         DrawGraphArea(*n, ImVec2(avail.x, graphH));
         if (s.sideOpen)
            DrawSide(*gn, *n, ImVec2(avail.x, std::max(1.0f, avail.y - graphH - spacing)));
         return;
      }
      // Columns: tool rail, graph, properties on the outer edge. The widths add up to the row, so nothing scrolls.
      const ImVec2 avail = Ui::Avail();
      const float bodyH = std::max(1.0f, avail.y);
      ImGui::BeginChild("##ceRail", ImVec2(kIconW, bodyH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
      DrawToolButtons(false);
      EndChildSafe();
      FormParts::Inline(0.0f, gap);
      const float sideW = s.sideOpen ? std::min(kSideW, avail.x * tok::curve_editor_panel_ratio) : 0.0f;
      const float graphW = std::max(tok::curve_editor_graph_w_min, avail.x - kIconW - gap - (s.sideOpen ? sideW + gap : 0.0f));
      DrawGraphArea(*n, ImVec2(graphW, bodyH));
      if (s.sideOpen)
      {
         FormParts::Inline(0.0f, gap);
         DrawSide(*gn, *n, ImVec2(sideW, bodyH));
      }
   }
}

void CurveEditorAddMotionGroup(int kind)
{
   S().motion = true;
   AddGroup(kind);
}

void CurveEditorRecordPicked(int nodeIndex, int paramIndex)
{
   R().knobNode = nodeIndex;
   R().knobParam = paramIndex;
   gCurveRecordPicking = false;
}

void CurveEditorOpenNode(uint64_t uid)
{
   gCurveEditorOpen = true;
   ShowPage(uid);
}

// curve.edit: the panel's tools, menu and keys on one MSEG node. x and y are 0..1 across the curve.
bool CurveEditorRun(uint64_t uid, const std::string& what, const nlohmann::json& p, nlohmann::json& out, std::string& error)
{
   GraphNode* gn = FindNodeByUid(uid);
   MSEGNode* n = AsMseg(gn);
   if (n == nullptr)
   {
      error = "curve.edit wants an MSEG node";
      return false;
   }
   State& s = S();
   ShowPage(uid);
   const std::string value = p.value("value", std::string());
   const auto find = [&](const char* const* names, int count) {
      for (int i = 0; i < count; i++)
         if (value == names[i])
            return i;
      return -1;
   };
   const auto xy = [&](const char* key, CurveEdit::XY fallback) {
      const nlohmann::json v = p.value(key, nlohmann::json());
      if (v.is_array() && v.size() == 2)
         fallback = { std::clamp(v[0].get<float>(), 0.0f, 1.0f), std::clamp(v[1].get<float>(), 0.0f, 1.0f) };
      return fallback;
   };
   if (p.contains("points"))
   {
      // Which points the next command works on: their indices, or "all".
      s.sel.clear();
      if (p["points"].is_array())
         for (const nlohmann::json& i : p["points"])
            if (i.is_number_integer() && i.get<int>() >= 0 && i.get<int>() < (int)n->points.size())
               s.sel.push_back(i.get<int>());
      if (p["points"].is_string())
         for (int i = 0; i < (int)n->points.size(); i++)
            s.sel.push_back(i);
      std::sort(s.sel.begin(), s.sel.end());
      s.selCount = n->points.size();
   }
   if (what == "tool")
   {
      static const char* const kTools[] = { "select", "hand", "pen", "draw", "line", "bend", "eraser", "stamp", "transform", "smooth" };
      const int i = find(kTools, 10);
      if (i < 0)
      {
         error = "value is select, hand, pen, draw, line, bend, eraser, stamp, transform or smooth";
         return false;
      }
      s.tool = (Tool)i;
      gCurveEditorOpen = true;
   }
   else if (what == "view")
   {
      gCurveEditorOpen = true;
      if (value == "fit")
         FreshView();
      else if (value == "side")
         s.sideOpen = !s.sideOpen;
      else if (value == "snap")
         s.snap = p.value("on", !s.snap);
   }
   else if (what == "interp" || what == "handles")
   {
      static const char* const kInterp[] = { "constant", "linear", "bend", "bezier", "easing" };
      static const char* const kHandles[] = { "auto-clamped", "auto", "vector", "aligned", "free" };
      const int i = find(what == "interp" ? kInterp : kHandles, 5);
      if (i < 0)
      {
         error = what == "interp" ? "value is constant, linear, bend, bezier or easing" : "value is auto-clamped, auto, vector, aligned or free";
         return false;
      }
      if (what == "interp")
         SetInterp(*n, i);
      else
         SetHandle(*n, i);
      n->Normalize();
   }
   else if (what == "quantise")
      Quantise(*n);
   else if (what == "copy")
      CopySelection(*n);
   else if (what == "paste")
      PasteClipboard(*n);
   else if (what == "delete")
      DeleteSelection(*n);
   else if (what == "draw" || what == "line" || what == "erase")
   {
      PushUndoCheckpoint("Draw Curve");
      if (what == "erase")
         CurveEdit::EraseRange(n->points, xy("from", { 0.0f, 0.0f }).x, xy("to", { 1.0f, 1.0f }).x);
      else
      {
         std::vector<CurveEdit::XY> run;
         if (what == "line")
            run = { xy("from", { 0.0f, 0.0f }), xy("to", { 1.0f, 1.0f }) };
         else
            for (const nlohmann::json& q : p.value("stroke", nlohmann::json::array()))
               if (q.is_array() && q.size() == 2)
                  run.push_back({ std::clamp(q[0].get<float>(), 0.0f, 1.0f), std::clamp(q[1].get<float>(), 0.0f, 1.0f) });
         if (what == "draw")
            run = CurveEdit::Simplify(CurveEdit::CleanStroke(run), s.thinning);
         if (run.size() <= 1)
         {
            error = what == "draw" ? "draw wants stroke=[[x,y],...] going left to right" : "line wants from=[x,y] and to=[x,y]";
            return false;
         }
         if (run.back().x < run.front().x)
            std::swap(run.front(), run.back());
         CurveEdit::ReplaceRange(n->points, run, ModShapes::kInterpLinear, MSEGNode::kMaxPoints);
      }
      n->Normalize();
      ClearSelection();
   }
   else if (what == "bend")
   {
      const int seg = p.value("segment", 0);
      if (seg < 0 || seg + 1 >= (int)n->points.size())
      {
         error = "segment is the index of the point it starts at";
         return false;
      }
      PushUndoCheckpoint("Bend Curve");
      n->points[(size_t)seg].interp = ModShapes::kInterpBend;
      n->points[(size_t)seg].curve = std::clamp(p.value("amount", 0.5f), -1.0f, 1.0f);
      n->Normalize();
   }
   else if (what == "add")
   {
      // The Pen: one more point, at=[x,y], with bezier handles to shape.
      const CurveEdit::XY at = xy("at", { -1.0f, -1.0f });
      if (at.x <= 0.0f || at.x >= 1.0f || (int)n->points.size() >= MSEGNode::kMaxPoints)
      {
         error = "add wants at=[x,y] with x between 0 and 1";
         return false;
      }
      PushUndoCheckpoint("Add Curve Point");
      MSEGNode::Point q;
      q.x = at.x;
      q.y = at.y;
      q.interp = ModShapes::kInterpBezier;
      n->points.push_back(q);
      n->Normalize();
      ClearSelection();
   }
   else if (what == "move")
   {
      // The Select and Transform tools: move the chosen points, and scale them about their own centre.
      if (s.sel.empty())
      {
         error = "choose points first: points=[1,2] or points=\"all\"";
         return false;
      }
      PushUndoCheckpoint("Move Curve Points");
      const float dx = p.value("dx", 0.0f), dy = p.value("dy", 0.0f), sx = p.value("sx", 1.0f), sy = p.value("sy", 1.0f);
      float cx = 0.0f, cy = 0.0f;
      for (int i : s.sel)
         cx += n->points[(size_t)i].x, cy += n->points[(size_t)i].y;
      cx /= (float)s.sel.size(), cy /= (float)s.sel.size();
      for (int i : s.sel)
      {
         auto& q = n->points[(size_t)i];
         if (i > 0 && i + 1 < (int)n->points.size()) // the two ends stay at x 0 and 1
            q.x = std::clamp(cx + (q.x - cx) * sx + dx, 0.0f, 1.0f);
         q.y = std::clamp(cy + (q.y - cy) * sy + dy, 0.0f, 1.0f);
      }
      n->Normalize();
      ClearSelection();
   }
   else if (what == "stamp")
   {
      // A ready shape over from..to (default the whole curve): a built-in name, an easing, or one saved here.
      int preset = -2;
      for (int i = 0; i < CurveLibrary::count + ModShapes::kEaseCount; i++)
         if (value == (i < CurveLibrary::count ? CurveLibrary::presets[i].name : ModShapes::MsegEaseName(i - CurveLibrary::count)))
            preset = i;
      CurveEdit::Points shape;
      if (preset >= 0)
      {
         s.preset = preset;
         s.seed = p.value("seed", s.seed);
         s.pulses = p.value("pulses", s.pulses);
         s.steps = p.value("steps", s.steps);
         shape = ChosenShape();
      }
      else if (!value.empty() && LoadMine(*n, value, shape))
         preset = -1;
      if (preset == -2)
      {
         std::string names;
         for (int i = 0; i < CurveLibrary::count; i++)
            names += std::string(i ? ", " : "") + CurveLibrary::presets[i].name;
         for (const std::string& m : MineNames())
            names += ", " + m;
         error = "value is a shape: " + names + ", or an easing name";
         return false;
      }
      const float lo = p.value("from", 0.0f), hi = p.value("to", 1.0f);
      if (hi - lo <= 1.0e-4f)
      {
         error = "from must be below to";
         return false;
      }
      PushUndoCheckpoint("Stamp Curve");
      CurveEdit::Points replaced;
      for (const auto& q : n->points)
         if (q.x < lo || q.x > hi)
            replaced.push_back(q);
      for (auto q : shape)
      {
         q.x = lo + q.x * (hi - lo);
         q.lx *= hi - lo;
         q.rx *= hi - lo;
         replaced.push_back(q);
      }
      std::stable_sort(replaced.begin(), replaced.end(), [](const auto& a, const auto& b) { return a.x < b.x; });
      if ((int)replaced.size() <= MSEGNode::kMaxPoints)
         n->points = std::move(replaced);
      n->Normalize();
      ClearSelection();
   }
   else if (what == "save")
      out["saved"] = SaveMine(*n, value);
   else
   {
      int command = -1;
      static const char* const kVerbs[] = { "reverse", "invert", "mirror", "simplify", "humanize", "fill", "normalise", "smooth" };
      for (int i = 0; i < 8; i++)
         if (what == kVerbs[i])
            command = i;
      if (command >= 0)
         RunCurveCommand(*n, command);
      else if (what != "get")
      {
         error = "do is get, tool, view, add, interp, handles, quantise, reverse, invert, mirror, simplify, humanize, fill, normalise, smooth, "
                 "copy, paste, delete, move, draw, line, erase, bend, stamp or save";
         return false;
      }
   }
   gPatchDirty = true;
   nlohmann::json points = nlohmann::json::array();
   for (const auto& q : n->points)
      points.push_back({ q.x, q.y, q.interp });
   out["points"] = points;
   return true;
}

void DrawCurveEditorDocked(const char* id, const ImVec2& size)
{
   const float kGrip = PanelFrame::kGap;
   const int dock = gCurveEditorDock;
   const bool vertical = dock == 1 || dock == 2;  // the grip is a column
   const bool gripFirst = dock == 0 || dock == 1; // the canvas is above or to the left
   ImGui::BeginChild(id, size, false);
   gCurveEditorRectMin = ImGui::GetWindowPos();
   gCurveEditorRectMax = ImVec2(gCurveEditorRectMin.x + ImGui::GetWindowSize().x, gCurveEditorRectMin.y + ImGui::GetWindowSize().y);
   gCurveEditorClaimedKeys = false;
   const ImVec2 inner = Ui::Avail();
   auto grip = [&]()
   {
      UiInteract::Hit("##curvegrip", vertical ? ImVec2(kGrip, std::max(1.0f, inner.y)) : ImVec2(std::max(1.0f, inner.x), kGrip));
      DrawPanelSeam(vertical, gripFirst);
      if (ImGui::IsItemHovered() || ImGui::IsItemActive())
         ImGui::SetMouseCursor(vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
      if (ImGui::IsItemActive())
      {
         const ImVec2 d = ImGui::GetIO().MouseDelta;
         switch (dock)
         {
         case 0: gCurveEditorHeight -= d.y; break;
         case 1: gCurveEditorWidth -= d.x; break;
         case 2: gCurveEditorWidth += d.x; break;
         default: gCurveEditorHeight += d.y; break;
         }
         gCurveEditorHeight = std::max(kMinHeight, gCurveEditorHeight);
         gCurveEditorWidth = std::max(kMinWidth, gCurveEditorWidth);
      }
   };
   if (gripFirst)
   {
      grip();
      if (vertical)
         FormParts::Inline();
   }
   const ImVec2 gap = ImGui::GetStyle().ItemSpacing;
   const ImVec2 cardSize = vertical ? ImVec2(std::max(1.0f, inner.x - kGrip - gap.x), std::max(1.0f, inner.y))
                                    : ImVec2(std::max(1.0f, inner.x), std::max(1.0f, inner.y - kGrip - gap.y));
   PanelFrame::Insets in;
   switch (dock)
   {
   case 0: in.t = 0.0f; break;
   case 1: in.l = 0.0f; break;
   case 2: in.r = 0.0f; break;
   default: in.b = 0.0f; break;
   }
   PanelFrame::BeginCard("##curvecontent", cardSize, in, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
   DrawPanel();
   PanelFrame::EndCard();
   if (!gripFirst)
   {
      if (vertical)
         FormParts::Inline();
      grip();
   }
   const ImVec2 savedSpacing = ImGui::GetStyle().ItemSpacing;
   ImGui::GetStyle().ItemSpacing = ImVec2(0.0f, 0.0f);
   EndChildSafe();
   ImGui::GetStyle().ItemSpacing = savedSpacing;
}
}
