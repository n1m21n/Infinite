// The 3D View: a final-stage composer over node outputs. Everything here edits
// the Scene3DNode's placements; the nodes themselves are only ever read, so a
// source keeps animating under whatever arrangement is made on top of it.
#include "core/FactoryPresets.h"
#include "core/GlContext.h"
#include "app/graph/NodeParams.h"
#include "app/ui/design/components/Thumb.h"
#include "app/ui/design/components/ListRow.h"
#include "app/ui/design/UiInteract.h"
#include "app/ui/design/Keymap.h"
#include "app/ui/design/components/ReorderDrag.h"
#include "app/AppCommon.h"
#include "app/AppShared.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiDensity.h"
#include "app/ui/design/components/PanelKit.h"
#include <set>
#include <functional>
#include <cfloat>
#include <climits>
#include <sstream>
#include <tuple>
#include "app/ui/design/components/ActionButton.h"
#include "app/ui/design/components/CheckBox.h"
#include "app/ui/design/components/DialogParts.h"
#include "app/ui/design/components/EmptyState.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/ui/design/components/FormParts.h"
#include "app/ui/design/components/MenuParts.h"
#include "app/ui/design/components/PanelFrame.h"
#include "app/ui/design/components/SectionCard.h"
#include "app/ui/design/components/Surface.h"
#include "app/ui/design/components/SettingsWindow.h"
#include "core/EditMesh.h"
#include "core/Expression.h"
#include "nodes/ArmatureNode.h"
#include "nodes/EditMeshNode.h"
#include "nodes/EnvironmentNode.h"
#include "nodes/GeometryOpNodes.h"
#include "nodes/ImageSourceNode.h"
#include "nodes/OutputNode.h"
#include "nodes/Scene3DNode.h"
#include "nodes/SceneNodes.h"
#include "nodes/UtilityNodes.h"
#include "platform/Platform.h"
#include "Transport.h"
#include "core/Skinning.h"

#include <algorithm>
#include <filesystem>
#include <array>
#include <map>
#include <cctype>
#include <cmath>
#include <cstring>
#include "app/frame/CanvasLink.h"
#include <string>
#include <vector>
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/UiScope.h"

namespace app
{
using I18n::L;
using I18n::T;

bool gView3DOpen = false;
float gView3DHeight = tok::view3d_view3_d_height;
int gView3DDock = 0;
float gView3DWidth = tok::view3d_view3_d_width;
int gView3DDockBack = 0;
bool gView3DClaimedKeys = false;
ImVec2 gView3DRectMin, gView3DRectMax;

namespace
{
   constexpr float kSideW = UiDensity::kInspectorW + tok::control_h + tok::space_3;   // tab rail + one compact strip
   constexpr float kPi = 3.14159265f;
   constexpr float kFov = tok::view3d_fov;
   constexpr float kIconW = tok::control_h;
   constexpr float kGizmoPx = tok::view3d_gizmo_px;

   // Overlay colours are Blender's factory theme, not the app's: a 3D viewport is
   // read against the picture, and every one of these has one job there.
   constexpr unsigned kBackdrop = 0x303030, kWire = 0xC8C8C8, kSelected = 0xED5700, kActive = 0xFFA028, kHotHandle = 0xFFFFFF;
   constexpr unsigned kAxisHex[3] = { 0xFF3352, 0x8BDC00, 0x2890FF };

   using Item = Scene3DNode::Item;
   using Kind = Scene3DNode::Kind;
   using Shading = Scene3DNode::Shading;

   Shading sShading = Shading::Solid;
   bool sCameraView = false;
   bool sGrid = true;
   bool sOrtho = false;
   bool sAutoOrtho = false;        // an axis view went orthographic; orbiting gives it back
   bool sSideOpen = true;
   bool sBare = false;             // Ctrl+Alt+Space: Fill with the header, rail, tool pad and side panel hidden
   int sViewName = -1;             // 0..5 while looking straight down an axis
   int sGridAxis = 1;
   constexpr int kSceneTab = 6;
   constexpr int kMaterialTab = 7;
   int sTab = kSceneTab;            // the settings tab
   int sLensUnit = 0;               // 0 millimeters, 1 field of view
   bool sLockCam = false;           // navigating in camera view moves the camera
   bool sLockDirty = false;
   bool sLockUndo = false;
   bool sToolKey = false;           // Shift+Space was pressed; the next key picks the tool
   int sPadDrag = 0;                // 1 zoom, 2 pan, by dragging the toolpad
   int sSelMode = 0;               // with the select tool: 0 box, 1 lasso, 2 place the 3D cursor, 3 measure, 4 circle
   bool sMeasuring = false, sMeasured = false;
   float sMeasureA[3] = {}, sMeasureB[3] = {};
   struct Ruler { float a[3], b[3]; };
   std::vector<Ruler> sRulers;     // finished measurements, kept until removed
   float sCircleR = 40.0f;         // circle select brush radius, pixels
   int sTool = 1;                  // 0 select, 1 move, 2 rotate, 3 scale
   int sHot = -1;                  // last frame's handle: 0-2 axes, 3 centre, 4-6 planes
   std::vector<int> sSel;
   std::string sCopiedScene;
   std::vector<Item> sCopiedItems;   // the list's Copy, for Paste
   std::vector<int> sLocal;        // local view: only these, empty when off
   bool sOverlays = true;
   bool sZoomArmed = false, sBoxZoom = false;   // Shift+B, then a box to zoom into
   bool sClipArmed = false, sBoxClip = false;   // Alt+B, then a box the view is clipped to
   bool sClipOn = false;
   float sClipPlanes[4][4] = {};                // world planes through the box edges, kept side positive
   int sReduceTo = 0;              // a click inside a selection narrows it on release, not a drag
   float sCamZoom = 1.0f;          // how close the camera frame is drawn
   ImVec2 sCamPan(0, 0);
   int sRename = 0;
   bool sRenameFocus = false;
   char sRenameBuf[96] = "";
   char sSearch[64] = "";
   uint64_t sSceneUid = 0;         // the 3D View node last selected on the canvas

   // What the scene remembers. Points at the shown scene's own settings while the panel draws.
   uint64_t sLastScene = 0;   // the scene sSel and sLocal belong to
   Scene3DNode::Settings sNoScene;
   Scene3DNode::Settings* sSet = &sNoScene;

   float sTarget[3] = { 0, 0, 0 };
   bool sLockActive = false;       // the orbit pivot follows the active item
   // One orbit speed for drag and trackpad: 0.4 degrees per pixel, the Blender default.
   constexpr float kOrbitPerPixel = tok::view3d_orbit_per_pixel_ratio * 3.14159265f / 180.0f;
   float RotStep();
   void TogglePose(Scene3DNode* scene);
   void PoseIk(Scene3DNode* scene, bool clear);
   // Pose mode's state; the mode itself is drawn by DrawPose.
   struct PoseState
   {
      bool on = false;
      int item = 0;
      int joint = -1;
      bool turning = false;
      bool madeSlot = false;
      int slot = -1;
      float startAngle = 0.0f;
      float axis[3] = { 0, 0, 1 };  // the turn's axis in the joint's own frame
      float q0[4] = { 0, 0, 0, 1 };
      float before[3] = { 0, 0, 0 };
      // Weight paint (W, on an Armature): the picked bone's weights, a
      // circle of this many pixels, one undo step per stroke.
      bool paint = false;
      bool stroking = false;
      float radius = tok::view3d_pose_brush_radius;
      ImVec2 lastDab;
   } sPose;
   void ToggleSculpt(Scene3DNode* scene);
   IRigged* PoseModel(const Item& it, Mat4& world);
   ArmatureNode* PoseArmature(Scene3DNode* scene);
   // Sculpt mode's state; the mode itself is drawn by DrawSculpt.
   struct SculptState
   {
      bool on = false;
      int item = 0;
      int brush = Sculpt::kDraw;
      float radius = tok::view3d_sculpt_brush_radius;          // screen pixels, Blender's default
      float strength = 0.5f;   // ui-audit-ok: model (brush strength default (model value))
      int symmetry = 1;              // X on, as in Blender
      bool stroking = false;
      ImVec2 last;
      int adjust = 0;                // 'r' radius, 's' strength (F / Shift+F)
      ImVec2 adjustAt;
      float adjustBefore = 0.0f;
      Sculpt::GrabHold grab;
      float grabWorld[3] = { 0, 0, 0 };
   } sSculpt;
   void ToggleEdit(Scene3DNode* scene);
   // Edit Mode's state; the mode itself is drawn by DrawEdit.
   struct EditState
   {
      bool on = false;
      int item = 0;
      int mode = 3;                // 1 points, 2 edges, 3 faces (Blender's 1 2 3)
      char op = 0;                 // 'g' 'r' 's' 'e' 'i', deforms 'f' 'o' 'p' 'h' 'b' 'v' while one runs
      char queued = 0;             // a deform picked from the Object menu, begun at the pointer next frame
      int axis = -1;               // engine index; the Z key is 1, the vertical
      bool plane = false;          // Shift + axis: the plane without that axis
      std::string readout;         // the running op in the axes the user sees
      std::string typed;           // a number typed while the op runs (Blender's numeric input); wins over the mouse
      ImVec2 start;
      float pivot[3] = { 0, 0, 0 };    // world
      float normal[3] = { 0, 1, 0 };   // world, the selected faces' (extrude)
      std::string before;              // the ops when the op began
      bool pressed = false;
      ImVec2 pressAt;
      // The shown mesh's edges that are not inside a flat patch, with the
      // faces on each side, rebuilt when the mesh changes.
      unsigned long long rev = ~0ull;
      std::vector<unsigned int> edges;   // two vertices per edge
      std::vector<int> edgeFaces;        // two faces per edge (-1: none)
      std::vector<int> point;            // point id per vertex
      std::vector<float> pos;            // world, per vertex, this frame
      std::vector<unsigned char> front;  // per face: faces the camera
   } sEdit;
   float sDist = 6.0f, sAz = 0.7f, sEl = 0.4f;

   bool sLasso = false;
   std::vector<ImVec2> sLassoPts;
   std::vector<int> sSelMenu;   // Alt+click: everything under the pointer, for the Select menu
   bool sOpenSelMenu = false;
   bool sBoxOn = false, sTweak = false, sRightOk = false, sNavDrag = false, sOpenAdd = false, sOpenMenu = false, sOpenPivot = false, sOpenOrient = false, sOpenPattern = false;
   bool sMenuOnItem = false;   // the right-click landed on an item (else empty space)
   ImVec2 sPressAt;

   // Spawning moves gNodes, so anything that makes a node waits until the frame's
   // drawing has let go of it.
   const char* const kArrowLetters[3] = { "X", "Z", "-Y" };
   const char* const kEmptyShapes[7] = { "Plain Axes", "Arrows", "Single Arrow", "Circle", "Cube", "Sphere", "Cone" };

   enum BakeWhat { BakeLocation, BakeRotation, BakeScale, BakeAll, BakeRotScale, GeometryToOrigin, OriginToGeometry, OriginToCursor };
   struct Pending
   {
      enum What { None, Camera, Light, Primitive, Empty, Picture, Hdri, PickHdri, Node, Scene, DuplicateScene, PasteScene, DeleteScene, ConvertScene, Sculpt, EditMesh, Shade, Bake, Duplicate } what = None;
      int shade = 0;   // Shade: 0 flat, 1 smooth, 2 smooth by angle; Bake: a BakeWhat
      bool dupGrab = false, dupLinked = false;   // Duplicate: follow the mouse; share the node
      int lightType = 1;
      int primShape = 0;
      int item = 0;
      uint64_t uid = 0;
   } sPending;

   struct Cam
   {
      Mat4 view, proj, viewProj;
      float eye[3] = { 0, 0, 0 };
      float right[3], up[3], fwd[3];
      ImVec2 mn, mx;
      ImVec2 frameMn, frameMx;     // the render's shape, through a camera
      bool ortho = false;
   } sCam;

   struct Op
   {
      char mode = 0;               // 'g', 'r', 's'
      int axis = -1;
      int plane = -1;              // moves in the plane facing this axis
      int orient = 0;              // 0 global, 1 local, 2 view
      bool gizmo = false;
      bool track = false;          // rotate: free trackball turn (R again)
      ImVec2 start;
      float pivot[3] = { 0, 0, 0 };
      std::vector<Item> before;
      std::vector<float> centers;  // three per item, for individual origins
      std::vector<Item> near;      // proportional editing: the unselected items it may pull
      std::vector<float> nearCenters;
      std::string typed;
      bool fixed = false;          // Repeat Last: the numbers below stand in for the mouse
      float fMove[3] = { 0, 0, 0 }, fAxis[3] = { 0, 0, 1 }, fAngle = 0.0f, fFactor = 1.0f;
      int surfaceTarget = 0;       // Snap > Same target: the item a nearest-face snap first landed on
   } sOp;

   struct LastOp
   {
      bool have = false;
      char mode = 0;
      int axis = -1, plane = -1, orient = 0;
      float move[3], ax[3], angle, factor;
      // Adjust Last Operation: the items as they were and the selection it ran on, while it is the newest undo.
      std::vector<Item> before;
      std::vector<int> sel;
      const void* undoTop = nullptr;
   } sLast;
   std::vector<LastOp> sHistory;   // Repeat History: the newest last, a few deep


   ImU32 Hex(unsigned rgb, float a = 1.0f)
   {
      return ImGui::ColorConvertFloat4ToU32(ImVec4(((rgb >> 16) & tok::view3d_hex) / 255.0f, ((rgb >> 8) & tok::view3d_hex) / 255.0f, (rgb & tok::view3d_hex) / 255.0f, a));
   }

   // The engine is Y up; the panel speaks Blender: X right, Y away from the viewer, Z up. Axis index 0 1 2 are the
   // engine's, kDisp gives the one the user sees (the swap is its own inverse). Display Y points down the engine's -Z.
   constexpr int kDisp[3] = { 0, 2, 1 };
   ImU32 AxisColor(int a, float alpha = 1.0f) { return Hex(kAxisHex[kDisp[a]], alpha); }

   float Dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

   void Normalize(float v[3])
   {
      const float len = std::max(1e-6f, std::sqrt(Dot(v, v)));
      for (int k = 0; k < 3; k++)
         v[k] /= len;
   }

   void Cross(const float a[3], const float b[3], float out[3])
   {
      out[0] = a[1] * b[2] - a[2] * b[1];
      out[1] = a[2] * b[0] - a[0] * b[2];
      out[2] = a[0] * b[1] - a[1] * b[0];
   }

   GraphNode* SceneGraphNode()
   {
      if (GraphNode* chosen = sSceneUid != 0 ? FindNodeByUid(sSceneUid) : nullptr)
         if (dynamic_cast<Scene3DNode*>(chosen->node.get()) != nullptr)
            return chosen;
      for (GraphNode& gn : gNodes)
         if (dynamic_cast<Scene3DNode*>(gn.node.get()) != nullptr)
            return &gn;
      return nullptr;
   }

   Scene3DNode* FindScene()
   {
      GraphNode* gn = SceneGraphNode();
      return gn != nullptr ? dynamic_cast<Scene3DNode*>(gn->node.get()) : nullptr;
   }

   std::vector<GraphNode*> SourceChoices(Scene3DNode* scene, const Item& it);
   // A picked / chosen source (CanvasLink), applied on the panel's next draw.
   int sPickItem = -1;
   uint64_t sPickedUid = 0;

   // The object's source as a Canvas Link: choose from the list or pick on the canvas; applied on the panel's next draw.
   CanvasLink::Spec SourceSpec(int itemId)
   {
      CanvasLink::Spec spec;
      spec.owner = "v3d.source";
      spec.kind = T("source node");
      spec.accepts = [itemId](const GraphNode& gn) {
         Scene3DNode* sc = FindScene();
         const Item* it = sc != nullptr ? sc->FindItem(itemId) : nullptr;
         if (it == nullptr)
            return false;
         for (GraphNode* c : SourceChoices(sc, *it))
            if (c == &gn)
               return true;
         return false;
      };
      spec.onPicked = [itemId](uint64_t uid) { sPickItem = itemId, sPickedUid = uid; };
      return spec;
   }

   // With two 3D View nodes, the panel shows the one last selected on the canvas.

   void FollowCanvasSelection()
   {
      if (gEditor == nullptr)
         return;
      ed::EditorContext* prev = ed::GetCurrentEditor();
      ed::SetCurrentEditor(gEditor);
      // Only a new selection moves it, so the panel's own scene picker holds while a node stays selected.
      static uint64_t sFollowed = 0;
      uint64_t selected = 0, anyNode = 0;
      for (GraphNode& gn : gNodes)
         if (ed::IsNodeSelected(gn.NodeId()))
         {
            anyNode = gn.uid;
            break;
         }
      (void)anyNode;
      for (GraphNode& gn : gNodes)
         if (dynamic_cast<Scene3DNode*>(gn.node.get()) != nullptr && ed::IsNodeSelected(gn.NodeId()))
         {
            selected = gn.uid;
            break;
         }
      if (selected != 0 && selected != sFollowed)
         sSceneUid = selected;
      sFollowed = selected;
      ed::SetCurrentEditor(prev);
   }

   // Panels draw outside the canvas, where no node editor is current.
   ImVec2 NodePos(const GraphNode& gn)
   {
      ed::EditorContext* prev = ed::GetCurrentEditor();
      ed::SetCurrentEditor(gEditor);
      // A node off the canvas has never been placed, only given a spot.
      ImVec2 at = gn.hiddenFromCanvas ? ImVec2(gn.spawnX, gn.spawnY) : ed::GetNodePosition(gn.NodeId());
      ed::SetCurrentEditor(prev);
      // A node spawned this frame is unknown to the editor until it is drawn, and the editor answers
      // (FLT_MAX, FLT_MAX) for it: a node placed "next to" it would land at infinity (UBSan: float->int in
      // FloorRect). Until the editor knows it, it is where it was spawned.
      if (!std::isfinite(at.x) || !std::isfinite(at.y) || at.x >= FLT_MAX || at.y >= FLT_MAX)
         at = ImVec2(gn.spawnX, gn.spawnY);
      return at;
   }

   bool Selected(int id) { return std::find(sSel.begin(), sSel.end(), id) != sSel.end(); }

   bool InLocal(int id) { return sLocal.empty() || std::find(sLocal.begin(), sLocal.end(), id) != sLocal.end(); }

   bool Shown(const Item& it) { return it.visible && InLocal(it.id); }

   // Blender's object types beyond mesh, camera and light, as Infinite has them: an Empty is an
   // unwired Null 3D, a Metaball is a Metaballs node, a Point Cloud is any source that makes points.
   enum class SubKind { Other, Empty, Meta, Points };
   SubKind SubKindOf(const Item& it)
   {
      GraphNode* gn = FindNodeByUid(it.uid);
      INode* n = gn != nullptr ? gn->node.get() : nullptr;
      if (auto* nul = dynamic_cast<Null3DNode*>(n))
         return nul->PassthroughSource() == nullptr ? SubKind::Empty : SubKind::Other;
      if (dynamic_cast<MetaBallNode*>(n) != nullptr)
         return SubKind::Meta;
      // The GPU points first: asking a GPU particle system for its cloud reads every particle back.
      if (auto* src = dynamic_cast<IGeometrySource*>(n);
          src != nullptr && (src->GetGpuPoints() != nullptr || src->GetPointCloud() != nullptr))
         return SubKind::Points;
      return SubKind::Other;
   }

   // The Viewport Visibility filters for those types: shown, and allowed to be picked.
   bool SubKindShown(const Item& it, bool pick)
   {
      switch (SubKindOf(it))
      {
      case SubKind::Empty: return sSet->showEmpties && (!pick || sSet->pickEmpties);
      case SubKind::Meta: return sSet->showMetas && (!pick || sSet->pickMetas);
      case SubKind::Points: return sSet->showPoints && (!pick || sSet->pickPoints);
      default: return true;
      }
   }

   // Shown and allowed to be picked: honours Hide Selection and the Selectability type filters.
   bool Pickable(Scene3DNode* scene, const Item& it)
   {
      if (!Shown(it) || it.hideSelect)
         return false;
      const Kind k = scene->ItemKind(it);
      if (k == Kind::Camera && (!sSet->pickCameras || !sSet->showCameras))
         return false;
      if (k == Kind::Light && (!sSet->pickLights || !sSet->showLights))
         return false;
      return SubKindShown(it, true);
   }

   std::string ItemName(const Item& it)
   {
      if (!it.name.empty())
         return it.name;
      GraphNode* gn = FindNodeByUid(it.uid);
      return gn != nullptr ? gn->typeName + " " + std::to_string(gn->index) : std::string(T("source missing"));
   }

   void EyeFromOrbit(float eye[3])
   {
      const float ce = std::cos(sEl);
      eye[0] = sTarget[0] + sDist * ce * std::cos(sAz);
      eye[1] = sTarget[1] + sDist * std::sin(sEl);
      eye[2] = sTarget[2] + sDist * ce * std::sin(sAz);
   }

   float sRoll = 0.0f;   // radians about the line of sight; any numpad view or orbit puts it back to 0

   Mat4 OrbitView()
   {
      float eye[3];
      EyeFromOrbit(eye);
      // Up follows the elevation, so the view can swing over a pole without a flip or a stall.
      float up[3] = { -std::sin(sEl) * std::cos(sAz), std::cos(sEl), -std::sin(sEl) * std::sin(sAz) };
      if (sRoll != 0.0f)
      {
         // Roll turns the view about the line of sight: up swings toward the right-hand side.
         float f[3] = { sTarget[0] - eye[0], sTarget[1] - eye[1], sTarget[2] - eye[2] };
         const float fl = std::max(1e-6f, std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]));
         for (float& v : f) v /= fl;
         const float r[3] = { f[1] * up[2] - f[2] * up[1], f[2] * up[0] - f[0] * up[2], f[0] * up[1] - f[1] * up[0] };
         for (int k = 0; k < 3; k++)
            up[k] = up[k] * std::cos(sRoll) + r[k] * std::sin(sRoll);
      }
      return Mat4::LookAt(eye, sTarget, up);
   }

   // The view's field of view (vertical), from its lens: 50 mm is the 45 degrees the view always had.
   float ViewFov() { return 2.0f * std::atan(std::tan(kFov * 0.5f * kPi / 180.0f) * 50.0f / std::max(1.0f, sSet->viewLens)) * 180.0f / kPi; }
   float OrthoHalfHeight() { return sDist * std::tan(ViewFov() * 0.5f * kPi / 180.0f); }

   void BuildCam(Scene3DNode* scene, ImVec2 mn, ImVec2 mx)
   {
      sCam.mn = mn;
      sCam.mx = mx;
      sCam.frameMn = mn;
      sCam.frameMx = mx;
      const float w = mx.x - mn.x, h = std::max(1.0f, mx.y - mn.y);
      const float aspect = w / h;
      CameraNode* lens = nullptr;
      sCam.ortho = false;
      if (sCameraView && scene->CameraView(sCam.view, sCam.eye, &lens))
      {
         // The lens sees the render's shape; the rest of the panel looks past its edge.
         const float renderAspect = (float)std::max(1, scene->GetOutputWidth()) / (float)std::max(1, scene->GetOutputHeight());
         float fw = w * tok::view3d_fw_ratio, fh = fw / renderAspect;
         if (fh > h * tok::view3d_cam_ratio)
         {
            fh = h * tok::view3d_fh_ratio;
            fw = fh * renderAspect;
         }
         fw *= sCamZoom;
         fh *= sCamZoom;
         sCam.frameMn = ImVec2(mn.x + (w - fw) * 0.5f + sCamPan.x, mn.y + (h - fh) * 0.5f + sCamPan.y);
         sCam.frameMx = ImVec2(sCam.frameMn.x + fw, sCam.frameMn.y + fh);
         sCam.proj = lens->ProjectionMatrix(renderAspect);
         sCam.proj.m[0] *= fw / w;
         sCam.proj.m[5] *= fh / h;
         sCam.proj.m[8] *= fw / w;
         sCam.proj.m[9] *= fh / h;
         sCam.proj.m[12] *= fw / w;
         sCam.proj.m[13] *= fh / h;
         for (int i = 0; i < 4; i++)
         {
            sCam.proj.m[i * 4 + 0] += tok::view3d_m_ratio * sCamPan.x / w * sCam.proj.m[i * 4 + 3];
            sCam.proj.m[i * 4 + 1] -= tok::view3d_m_ratio * sCamPan.y / h * sCam.proj.m[i * 4 + 3];
         }
         sCam.ortho = lens->projection != 0;
      }
      else
      {
         sCameraView = false;
         if (sLockActive && !sSel.empty())
            if (const Item* a = scene->FindItem(sSel.back()))
               scene->ItemCenter(*a, sTarget);
         if (sSet->lockCursor)
            std::copy(sSet->cursor, sSet->cursor + 3, sTarget);
         EyeFromOrbit(sCam.eye);
         sCam.view = OrbitView();
         sCam.ortho = sOrtho;
         sCam.proj = sOrtho ? Mat4::Orthographic(OrthoHalfHeight(), aspect, -2000.0f, 2000.0f)
                            : Mat4::Perspective(ViewFov() * kPi / 180.0f, aspect, std::max(0.001f, sSet->clipStart), std::max(sSet->clipStart + 0.01f, sSet->clipEnd));
      }
      sCam.viewProj = Mat4::Multiply(sCam.proj, sCam.view);
      for (int k = 0; k < 3; k++)
      {
         sCam.right[k] = sCam.view.m[k * 4];
         sCam.up[k] = sCam.view.m[k * 4 + 1];
         sCam.fwd[k] = -sCam.view.m[k * 4 + 2];
      }
      Normalize(sCam.right);
      Normalize(sCam.up);
      Normalize(sCam.fwd);
   }

   void LeaveCamera(bool force = false);

   // Smooth view. A jump of the view (numpad views, Frame, orbit steps) runs as a short ease instead of a cut. The
   // change is made at once, read back as the destination, and the view is put back to play towards it. A second
   // jump during a glide starts from where the view is now and aims at the new destination.
   struct Glide
   {
      bool on = false, orthoAtEnd = false;
      double t0 = 0.0;
      float dur = tok::motion_s_glide;
      float src[6] = {}, dst[6] = {};   // az, el, dist, target xyz
   } sGlide;

   void ReadView(float s[6])
   {
      s[0] = sAz; s[1] = sEl; s[2] = sDist;
      for (int k = 0; k < 3; k++)
         s[3 + k] = sTarget[k];
   }

   void WriteView(const float s[6])
   {
      sAz = s[0]; sEl = s[1]; sDist = s[2];
      for (int k = 0; k < 3; k++)
         sTarget[k] = s[3 + k];
   }

   // Jumps to the end of a running glide, as when a hand takes over.
   void FinishGlide()
   {
      if (!sGlide.on)
         return;
      sGlide.on = false;
      WriteView(sGlide.dst);
      if (sGlide.orthoAtEnd)
         sOrtho = true;
      sGlide.orthoAtEnd = false;
   }

   void StepGlide()
   {
      if (!sGlide.on)
         return;
      const float t = (float)((ImGui::GetTime() - sGlide.t0) / std::max(1e-3f, sGlide.dur));
      if (t >= 1.0f)
      {
         FinishGlide();
         return;
      }
      const float e = t * t * (3.0f - 2.0f * t);
      float now[6];
      for (int i = 0; i < 6; i++)
         now[i] = sGlide.src[i] + (sGlide.dst[i] - sGlide.src[i]) * e;
      WriteView(now);
   }

   template <class Change>
   void GlideTo(Change change)
   {
      if (sCameraView && !sLockCam)
         LeaveCamera();
      float here[6], from[6];
      ReadView(here);
      const bool pendingOrtho = sGlide.orthoAtEnd;
      if (sGlide.on)
         WriteView(sGlide.dst);
      ReadView(from);
      sGlide.on = false;
      const bool wasOrtho = sOrtho;
      change();
      float to[6];
      ReadView(to);
      auto wrap = [](float a) { return a - 2.0f * kPi * std::floor((a + kPi) / (2.0f * kPi)); };
      to[0] = here[0] + wrap(to[0] - here[0]);   // the short way round
      to[1] = here[1] + wrap(to[1] - here[1]);
      float move = 0.0f;
      for (int i = 2; i < 6; i++)
         move = std::max(move, std::abs(to[i] - here[i]));
      const float turn = std::max(std::abs(to[0] - here[0]), std::abs(to[1] - here[1]));
      float dur = gView3DPrefs.smoothTime;
      if (move < 1e-5f)
         dur *= turn / kPi;   // a small turn is quick, a half turn takes the full time
      if (dur < 0.012f || (turn < 1e-5f && move < 1e-5f))
         return;
      std::copy(here, here + 6, sGlide.src);
      std::copy(to, to + 6, sGlide.dst);
      sGlide.dur = dur;
      sGlide.t0 = ImGui::GetTime();
      sGlide.on = true;
      // Into an orthographic axis view only once it has arrived, so the lens does not snap mid-turn.
      sGlide.orthoAtEnd = pendingOrtho || (!wasOrtho && sOrtho);
      if (sGlide.orthoAtEnd)
         sOrtho = false;
      WriteView(here);
      (void)from;
   }

   float RotStep() { return std::clamp(gView3DPrefs.rotStep, 1.0f, 90.0f) * 3.14159265f / 180.0f; }

   // The view from before the camera, so toggling the camera off goes back to it (orbiting out starts at the camera).
   struct { bool set = false; float view[6]; float roll; bool ortho; } sPreCam;

   void EnterCamera()
   {
      if (!sCameraView)
      {
         ReadView(sPreCam.view);
         sPreCam.roll = sRoll;
         sPreCam.ortho = sOrtho;
         sPreCam.set = true;
         sCamZoom = 1.0f;   // a fresh camera view starts centred, not where the last one was panned
         sCamPan = ImVec2(0, 0);
      }
      sCameraView = true;
   }

   // Leaving a camera keeps the view where it is rather than jumping back.
   void LeaveCamera(bool force)
   {
      if (!sCameraView)
         return;
      const bool locked = sLockCam && !force;
      sLockDirty = locked;
      sCameraView = locked;
      if (!locked)
      {
         sCamZoom = 1.0f;
         sCamPan = ImVec2(0, 0);
      }
      sOrtho = false;
      sEl = std::asin(std::clamp(-sCam.fwd[1], -1.0f, 1.0f));
      sAz = std::atan2(-sCam.fwd[2], -sCam.fwd[0]);
      // Like Blender: leaving a camera keeps what you see. The pivot stays where it was and the eye backs off or closes
      // in until the pivot is drawn at the size the camera frame showed it (the free view fills the panel at the
      // viewport lens, the frame was 92% of it at the camera's lens), and the camera's roll carries over.
      float dist = sDist;
      if (!locked && !sCam.ortho)
      {
         const float camScale = sCam.proj.m[5];
         const float viewScale = 1.0f / std::tan(ViewFov() * 0.5f * kPi / 180.0f);
         if (camScale > 1e-4f)
            dist = std::clamp(sDist * viewScale / camScale, 0.1f, 500.0f);
      }
      for (int k = 0; k < 3; k++)
         sTarget[k] = sCam.eye[k] + sCam.fwd[k] * sDist;
      sDist = dist;
      if (!locked)
      {
         const float up0[3] = { -std::sin(sEl) * std::cos(sAz), std::cos(sEl), -std::sin(sEl) * std::sin(sAz) };
         const float* f = sCam.fwd;
         const float r[3] = { f[1] * up0[2] - f[2] * up0[1], f[2] * up0[0] - f[0] * up0[2], f[0] * up0[1] - f[1] * up0[0] };
         sRoll = std::atan2(sCam.up[0] * r[0] + sCam.up[1] * r[1] + sCam.up[2] * r[2],
                            sCam.up[0] * up0[0] + sCam.up[1] * up0[1] + sCam.up[2] * up0[2]);
      }
   }

   // Any free rotation ends an axis view.
   void Orbited()
   {
      FinishGlide();
      LeaveCamera();
      sViewName = -1;
      sGridAxis = 1;
      if (sAutoOrtho)
         sOrtho = false;
      sAutoOrtho = false;
   }

   // 0 +X, 1 -X, 2 +Y, 3 -Y, 4 +Z, 5 -Z: which side the eye stands on.
   void ViewAxisNow(int which)
   {
      LeaveCamera();
      const float top = tok::view3d_top;
      const float az[6] = { 0.0f, kPi, kPi * 0.5f, kPi * 0.5f, kPi * 0.5f, -kPi * 0.5f };
      const float el[6] = { 0.0f, 0.0f, top, -top, 0.0f, 0.0f };
      sRoll = 0.0f;
      sAz = az[which];
      sEl = el[which];
      sViewName = which;
      sGridAxis = which / 2;
      if (gView3DPrefs.autoPerspective)
      {
         sAutoOrtho = sAutoOrtho || !sOrtho;
         sOrtho = true;
      }
   }

   void ViewAxis(int which)
   {
      GlideTo([&] { ViewAxisNow(which); });
   }

   bool Project(const float p[3], ImVec2& out)
   {
      const float* m = sCam.viewProj.m;
      const float x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
      const float y = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
      const float w = m[3] * p[0] + m[7] * p[1] + m[11] * p[2] + m[15];
      if (w < tok::view3d_project_limit)
         return false;
      out.x = sCam.mn.x + (x / w * tok::view3d_project_ratio + tok::view3d_project_inset) * (sCam.mx.x - sCam.mn.x);
      out.y = sCam.mn.y + (tok::view3d_project_inset - y / w * 0.5f) * (sCam.mx.y - sCam.mn.y);
      return true;
   }

   // World units per screen pixel at a point.
   float UnitAt(const float p[3])
   {
      const float h = std::max(1.0f, sCam.mx.y - sCam.mn.y);
      if (sCam.ortho)
         return 2.0f / std::max(1e-5f, sCam.proj.m[5]) / h;
      const float depth = std::max(0.05f, (p[0] - sCam.eye[0]) * sCam.fwd[0] + (p[1] - sCam.eye[1]) * sCam.fwd[1] +
                                             (p[2] - sCam.eye[2]) * sCam.fwd[2]);
      return 2.0f * depth / std::max(1e-3f, sCam.proj.m[5]) / h;
   }

   // The mouse as a world ray.
   void MouseRay(ImVec2 mouse, float o[3], float d[3])
   {
      const float nx = (mouse.x - sCam.mn.x) / std::max(1.0f, sCam.mx.x - sCam.mn.x) * tok::view3d_nx_ratio - 1.0f;
      const float ny = 1.0f - (mouse.y - sCam.mn.y) / std::max(1.0f, sCam.mx.y - sCam.mn.y) * tok::view3d_ny_ratio;
      const Mat4 inv = Mat4::Inverse(sCam.viewProj);
      const float* m = inv.m;
      const float w = m[3] * nx + m[7] * ny - m[11] + m[15];
      for (int k = 0; k < 3; k++)
         o[k] = (m[k] * nx + m[4 + k] * ny - m[8 + k] + m[12 + k]) / w;
      for (int k = 0; k < 3; k++)
         d[k] = sCam.ortho ? sCam.fwd[k] : o[k] - sCam.eye[k];
      Normalize(d);
   }

   // The clipping region: one plane through each edge of the screen box, along the view rays, facing the box.
   // The planes are in the world, so the region stays put while the view turns (as in Blender).
   bool ClipToBox(ImVec2 lo, ImVec2 hi)
   {
      const ImVec2 corner[4] = { lo, ImVec2(hi.x, lo.y), hi, ImVec2(lo.x, hi.y) };
      float o[4][3], d[4][3], mo[3], md[3];
      for (int i = 0; i < 4; i++)
         MouseRay(corner[i], o[i], d[i]);
      MouseRay(ImVec2((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f), mo, md);
      const float inside[3] = { mo[0] + md[0], mo[1] + md[1], mo[2] + md[2] };
      for (int i = 0; i < 4; i++)
      {
         const int j = (i + 1) % 4;
         float p1[3], e1[3], e2[3], n[3];
         for (int k = 0; k < 3; k++)
         {
            p1[k] = o[i][k] + d[i][k];
            e1[k] = o[j][k] + d[j][k] - p1[k];
            e2[k] = d[i][k];
         }
         Cross(e1, e2, n);
         if (Dot(n, n) < 1e-12f)
            return false;
         Normalize(n);
         const float w = -Dot(n, p1);
         const float sign = Dot(n, inside) + w < 0.0f ? -1.0f : 1.0f;
         for (int k = 0; k < 3; k++)
            sClipPlanes[i][k] = n[k] * sign;
         sClipPlanes[i][3] = w * sign;
      }
      return true;
   }

   // Where on the line through p along a the ray passes closest.
   float LineParam(const float p[3], const float a[3], const float o[3], const float d[3])
   {
      const float w[3] = { p[0] - o[0], p[1] - o[1], p[2] - o[2] };
      const float b = Dot(a, d), denom = 1.0f - b * b;
      if (denom < 1e-4f)
         return 0.0f;
      return std::clamp((b * Dot(d, w) - Dot(a, w)) / denom, -sDist * 100.0f, sDist * 100.0f);
   }

   bool PlaneHit(const float p[3], const float n[3], const float o[3], const float d[3], float out[3])
   {
      const float denom = Dot(d, n);
      if (std::abs(denom) < 1e-3f)
         return false;
      const float w[3] = { p[0] - o[0], p[1] - o[1], p[2] - o[2] };
      const float t = Dot(w, n) / denom;
      for (int k = 0; k < 3; k++)
         out[k] = o[k] + d[k] * t;
      return true;
   }

   // Through a camera these move the frame; a locked camera moves with the view instead.
   void Pan(float dx, float dy)
   {
      FinishGlide();
      if (sCameraView && !sLockCam)
      {
         sCamPan.x += dx;
         sCamPan.y += dy;
         return;
      }
      LeaveCamera();
      const float u = UnitAt(sTarget);
      for (int k = 0; k < 3; k++)
         sTarget[k] += -sCam.right[k] * dx * u + sCam.up[k] * dy * u;
   }

   void Zoom(float ratio, const ImVec2* mouse = nullptr)
   {
      FinishGlide();
      if (sCameraView && !sLockCam)
      {
         sCamZoom = std::clamp(sCamZoom / ratio, 0.1f, 12.0f);
         return;
      }
      LeaveCamera();
      const float was = sDist;
      const float want = was * ratio;
      sDist = std::clamp(want, 0.1f, 500.0f);
      // Zooming in past the closest distance carries the pivot forward instead of stalling.
      if (want < sDist)
         for (int k = 0; k < 3; k++)
            sTarget[k] += sCam.fwd[k] * (sDist - want);
      float o[3], d[3], h[3];
      if (mouse == nullptr || !gView3DPrefs.zoomToMouse)
         return;
      MouseRay(*mouse, o, d);
      if (PlaneHit(sTarget, sCam.fwd, o, d, h))
         for (int k = 0; k < 3; k++)
            sTarget[k] = h[k] + (sTarget[k] - h[k]) * (sDist / was);
   }

   // The middle of the selection.
   bool SelectionCenter(Scene3DNode* scene, float out[3])
   {
      out[0] = out[1] = out[2] = 0.0f;
      int count = 0;
      for (int id : sSel)
         if (const Item* it = scene->FindItem(id))
         {
            float c[3];
            scene->ItemCenter(*it, c);
            for (int k = 0; k < 3; k++)
               out[k] += c[k];
            count++;
         }
      for (int k = 0; k < 3 && count > 0; k++)
         out[k] /= (float)count;
      return count > 0;
   }

   // Where the gizmo stands and what rotates and scales around.
   void PivotPoint(Scene3DNode* scene, float out[3])
   {
      SelectionCenter(scene, out);
      if (sSet->pivot == 3)
         std::copy(sSet->cursor, sSet->cursor + 3, out);
      else if (sSet->pivot == 2 && !sSel.empty())
         if (const Item* it = scene->FindItem(sSel.back()))
            scene->ItemCenter(*it, out);
   }

   // Input > Depth navigate: the point on the item under the mouse a drag turns about.
   bool sDepthPivotOn = false;
   float sDepthPivot[3] = { 0, 0, 0 };

   // A turn of the view. With a selection the view swings round it, so it stays where it was on screen.
   void OrbitBy(Scene3DNode* scene, float dAz, float dEl)
   {
      if (sSet->lockRotation)
         return;   // View > Lock rotation
      const bool fromCamera = sCameraView;
      Orbited();
      if (!fromCamera)
         sRoll = 0.0f;   // the turn that leaves a camera keeps its roll, so nothing snaps; the next one levels it
      float p[3];
      bool around = false;
      if (sDepthPivotOn)
      {
         std::copy(sDepthPivot, sDepthPivot + 3, p);
         around = true;
      }
      else
         around = gView3DPrefs.orbitSelection && SelectionCenter(scene, p);
      float eye[3], local[3] = { 0, 0, 0 };
      Mat4 v = OrbitView();
      if (around)
      {
         EyeFromOrbit(eye);
         for (int i = 0; i < 3; i++)
            for (int k = 0; k < 3; k++)
               local[i] += (p[k] - eye[k]) * v.m[k * 4 + i];
      }
      sAz += dAz;
      sEl += dEl;
      if (sEl > kPi)
         sEl -= 2.0f * kPi;
      else if (sEl < -kPi)
         sEl += 2.0f * kPi;
      if (!around)
         return;
      v = OrbitView();
      float next[3], at[3];
      EyeFromOrbit(next);
      for (int k = 0; k < 3; k++)
         at[k] = p[k] - (local[0] * v.m[k * 4] + local[1] * v.m[k * 4 + 1] + local[2] * v.m[k * 4 + 2]);
      for (int k = 0; k < 3; k++)
         sTarget[k] += at[k] - next[k];
   }

   // Rodrigues: v turned by `angle` about the unit axis a.
   void TurnAbout(const float a[3], float angle, float v[3])
   {
      const float c = std::cos(angle), s = std::sin(angle);
      const float d = a[0] * v[0] + a[1] * v[1] + a[2] * v[2];
      const float x[3] = { a[1] * v[2] - a[2] * v[1], a[2] * v[0] - a[0] * v[2], a[0] * v[1] - a[1] * v[0] };
      for (int k = 0; k < 3; k++)
         v[k] = v[k] * c + x[k] * s + a[k] * d * (1.0f - c);
   }

   // Input > Orbit method Trackball: the drag turns the view about its own up and right axes, so it can roll and
   // go over the top, then the turn is read back into azimuth, elevation and roll.
   void TrackballBy(Scene3DNode* scene, float dAz, float dEl)
   {
      if (sSet->lockRotation)
         return;
      Orbited();
      float p[3];
      bool around = false;
      if (sDepthPivotOn)
      {
         std::copy(sDepthPivot, sDepthPivot + 3, p);
         around = true;
      }
      else
         around = gView3DPrefs.orbitSelection && SelectionCenter(scene, p);
      float eyeWas[3];
      EyeFromOrbit(eyeWas);
      const float ce = std::cos(sEl);
      float e[3] = { ce * std::cos(sAz), std::sin(sEl), ce * std::sin(sAz) };
      const float f0[3] = { -e[0], -e[1], -e[2] };
      const float up0[3] = { -std::sin(sEl) * std::cos(sAz), std::cos(sEl), -std::sin(sEl) * std::sin(sAz) };
      const float r0[3] = { f0[1] * up0[2] - f0[2] * up0[1], f0[2] * up0[0] - f0[0] * up0[2], f0[0] * up0[1] - f0[1] * up0[0] };
      float up[3];
      for (int k = 0; k < 3; k++)
         up[k] = up0[k] * std::cos(sRoll) + r0[k] * std::sin(sRoll);
      const float f[3] = { -e[0], -e[1], -e[2] };
      float r[3] = { f[1] * up[2] - f[2] * up[1], f[2] * up[0] - f[0] * up[2], f[0] * up[1] - f[1] * up[0] };
      const float upAxis[3] = { up[0], up[1], up[2] };
      TurnAbout(upAxis, -dAz, e);
      TurnAbout(upAxis, -dAz, r);
      const float rAxis[3] = { r[0], r[1], r[2] };
      TurnAbout(rAxis, -dEl, e);
      TurnAbout(rAxis, -dEl, up);
      sEl = std::asin(std::clamp(e[1], -1.0f, 1.0f));
      sAz = std::atan2(e[2], e[0]);
      const float nf[3] = { -e[0], -e[1], -e[2] };
      const float nu0[3] = { -std::sin(sEl) * std::cos(sAz), std::cos(sEl), -std::sin(sEl) * std::sin(sAz) };
      const float nr[3] = { nf[1] * nu0[2] - nf[2] * nu0[1], nf[2] * nu0[0] - nf[0] * nu0[2], nf[0] * nu0[1] - nf[1] * nu0[0] };
      sRoll = std::atan2(up[0] * nr[0] + up[1] * nr[1] + up[2] * nr[2], up[0] * nu0[0] + up[1] * nu0[1] + up[2] * nu0[2]);
      if (!around)
         return;
      // Swing the target so the pivot keeps its place: the eye turns about p by the same turn.
      float rel[3];
      for (int k = 0; k < 3; k++)
         rel[k] = eyeWas[k] - p[k];
      TurnAbout(upAxis, -dAz, rel);
      TurnAbout(rAxis, -dEl, rel);
      float eyeNow[3];
      EyeFromOrbit(eyeNow);
      for (int k = 0; k < 3; k++)
         sTarget[k] += (p[k] + rel[k]) - eyeNow[k];
   }

   // The rotation part of an item, as rows.
   void RotationOf(const float rotDeg[3], float r[3][3])
   {
      Item t;
      t.rot[0] = rotDeg[0]; t.rot[1] = rotDeg[1]; t.rot[2] = rotDeg[2];
      const Mat4 m = Scene3DNode::Placement(t);
      for (int row = 0; row < 3; row++)
         for (int col = 0; col < 3; col++)
            r[row][col] = m.m[col * 4 + row];
   }

   void EulerFrom(const float r[3][3], float rotDeg[3])
   {
      const float d = 180.0f / kPi;
      rotDeg[1] = std::asin(std::clamp(-r[2][0], -1.0f, 1.0f)) * d;
      rotDeg[0] = std::atan2(r[2][1], r[2][2]) * d;
      rotDeg[2] = std::atan2(r[1][0], r[0][0]) * d;
   }

   // Rotations shown in Blender's frame: the matrix seen through the axis swap (x, y, z) -> (x, -z, y).
   static void Swap3(const float in[3][3], float out[3][3], bool toDisplay)
   {
      const float c[3][3] = { { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } };
      float t[3][3] = {};
      for (int i = 0; i < 3; i++)
         for (int j = 0; j < 3; j++)
            for (int k = 0; k < 3; k++)
               t[i][j] += toDisplay ? c[i][k] * in[k][j] : c[k][i] * in[k][j];
      for (int i = 0; i < 3; i++)
         for (int j = 0; j < 3; j++)
         {
            out[i][j] = 0.0f;
            for (int k = 0; k < 3; k++)
               out[i][j] += toDisplay ? t[i][k] * c[j][k] : t[i][k] * c[k][j];
         }
   }

   void ToDisplayRotation(const float engineDeg[3], float displayDeg[3])
   {
      float r[3][3], d[3][3];
      RotationOf(engineDeg, r);
      Swap3(r, d, true);
      EulerFrom(d, displayDeg);
   }

   void FromDisplayRotation(const float displayDeg[3], float engineDeg[3])
   {
      float d[3][3], r[3][3];
      RotationOf(displayDeg, d);
      Swap3(d, r, false);
      EulerFrom(r, engineDeg);
   }

   // The 3D cursor's turn in the three ways Blender shows it, all read in the displayed frame.
   void QuaternionOf(const float engineDeg[3], float q[4])
   {
      float r[3][3], d[3][3];
      RotationOf(engineDeg, r);
      Swap3(r, d, true);
      const float tr = d[0][0] + d[1][1] + d[2][2];
      if (tr > 0.0f)
      {
         const float k = std::sqrt(tr + 1.0f) * 2.0f;
         q[0] = 0.25f * k; q[1] = (d[2][1] - d[1][2]) / k; q[2] = (d[0][2] - d[2][0]) / k; q[3] = (d[1][0] - d[0][1]) / k;
      }
      else if (d[0][0] > d[1][1] && d[0][0] > d[2][2])
      {
         const float k = std::sqrt(1.0f + d[0][0] - d[1][1] - d[2][2]) * 2.0f;
         q[0] = (d[2][1] - d[1][2]) / k; q[1] = 0.25f * k; q[2] = (d[0][1] + d[1][0]) / k; q[3] = (d[0][2] + d[2][0]) / k;
      }
      else if (d[1][1] > d[2][2])
      {
         const float k = std::sqrt(1.0f + d[1][1] - d[0][0] - d[2][2]) * 2.0f;
         q[0] = (d[0][2] - d[2][0]) / k; q[1] = (d[0][1] + d[1][0]) / k; q[2] = 0.25f * k; q[3] = (d[1][2] + d[2][1]) / k;
      }
      else
      {
         const float k = std::sqrt(1.0f + d[2][2] - d[0][0] - d[1][1]) * 2.0f;
         q[0] = (d[1][0] - d[0][1]) / k; q[1] = (d[0][2] + d[2][0]) / k; q[2] = (d[1][2] + d[2][1]) / k; q[3] = 0.25f * k;
      }
   }

   void SetQuaternion(const float qin[4], float engineDeg[3])
   {
      const float len = std::max(1e-6f, std::sqrt(qin[0] * qin[0] + qin[1] * qin[1] + qin[2] * qin[2] + qin[3] * qin[3]));
      const float w = qin[0] / len, x = qin[1] / len, y = qin[2] / len, z = qin[3] / len;
      const float d[3][3] = { { 1 - tok::view3d_set_quaternion_ratio * (y * y + z * z), tok::view3d_set_quaternion_ratio * (x * y - z * w), tok::view3d_set_quaternion_ratio * (x * z + y * w) },
                              { tok::view3d_set_quaternion_ratio * (x * y + z * w), 1 - tok::view3d_set_quaternion_ratio * (x * x + z * z), tok::view3d_set_quaternion_ratio * (y * z - x * w) },
                              { tok::view3d_set_quaternion_ratio * (x * z - y * w), tok::view3d_set_quaternion_ratio * (y * z + x * w), 1 - tok::view3d_set_quaternion_ratio * (x * x + y * y) } };
      float r[3][3];
      Swap3(d, r, false);
      EulerFrom(r, engineDeg);
   }

   void CursorQuaternion(float q[4]) { QuaternionOf(sSet->cursorRot, q); }
   void SetCursorQuaternion(const float q[4]) { SetQuaternion(q, sSet->cursorRot); }

   // Axis-angle (degrees, then the axis) from a quaternion and back, for the Quaternion/Axis Angle rotation modes.
   void AxisAngleOf(const float q[4], float aa[4])
   {
      const float half = std::acos(std::clamp(q[0], -1.0f, 1.0f)), sn = std::max(1e-6f, std::sin(half));
      aa[0] = half * 2.0f * 180.0f / kPi; aa[1] = q[1] / sn; aa[2] = q[2] / sn; aa[3] = q[3] / sn;
      if (half < 1e-4f)
         aa[1] = aa[2] = 0.0f, aa[3] = 1.0f;
   }

   void QuaternionFromAxisAngle(const float aa[4], float q[4])
   {
      const float an = std::max(1e-6f, std::sqrt(aa[1] * aa[1] + aa[2] * aa[2] + aa[3] * aa[3]));
      const float h = aa[0] * kPi / tok::view3d_h_ratio, sh = std::sin(h) / an;
      q[0] = std::cos(h); q[1] = aa[1] * sh; q[2] = aa[2] * sh; q[3] = aa[3] * sh;
   }

   int sItemRotMode = 0;   // 0 XYZ Euler, 1 Quaternion, 2 Axis Angle: how the Item tab shows the rotation

   // The Quaternion (1) or Axis Angle (2) drag for a turn kept as engine Euler degrees; true when it changed.
   bool QuatDrag(const char* id, float engineDeg[3], int mode)
   {
      float q[4];
      QuaternionOf(engineDeg, q);
      if (mode == 1)
      {
         if (!FieldWell::DragN(id, q, 4, 0.01f, -1.0f, 1.0f, "%.3f"))
            return false;
      }
      else
      {
         float aa[4];
         AxisAngleOf(q, aa);
         if (!FieldWell::DragN(id, aa, 4, 0.5f, 0.0f, 0.0f, "%.2f"))
            return false;
         QuaternionFromAxisAngle(aa, q);
      }
      SetQuaternion(q, engineDeg);
      return true;
   }

   // Item::lock bits past the nine channels: W of a four-part turn, and locking the turn by its four parts.
   constexpr unsigned kLockRotW = 1u << 9, kLockRot4D = 1u << 10;

   void AxisAngle(const float a[3], float angle, float r[3][3])
   {
      const float c = std::cos(angle), s = std::sin(angle), t = 1.0f - c;
      r[0][0] = t * a[0] * a[0] + c;      r[0][1] = t * a[0] * a[1] - s * a[2]; r[0][2] = t * a[0] * a[2] + s * a[1];
      r[1][0] = t * a[0] * a[1] + s * a[2]; r[1][1] = t * a[1] * a[1] + c;      r[1][2] = t * a[1] * a[2] - s * a[0];
      r[2][0] = t * a[0] * a[2] - s * a[1]; r[2][1] = t * a[1] * a[2] + s * a[0]; r[2][2] = t * a[2] * a[2] + c;
   }

   void Mul(const float a[3][3], const float b[3][3], float out[3][3])
   {
      for (int i = 0; i < 3; i++)
         for (int j = 0; j < 3; j++)
            out[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
   }

   // Axis a of an orientation: the world, the item's own, or the view's.
   void OrientAxis(const Item& item, int orient, int a, float out[3])
   {
      out[0] = out[1] = out[2] = 0.0f;
      if (orient == 1 || orient >= 3)
      {
         float r[3][3];
         // 1 the item's own turn, 3 the 3D cursor's, above that a saved one.
         RotationOf(orient == 1 ? item.rot : orient == 3 ? sSet->cursorRot : sSet->customRot[std::clamp(orient - 4, 0, 3)], r);
         for (int k = 0; k < 3; k++)
            out[k] = r[k][a];
      }
      else if (orient == 2)
         for (int k = 0; k < 3; k++)
            out[k] = a == 0 ? sCam.right[k] : a == 1 ? sCam.up[k] : -sCam.fwd[k];
      else
         out[a] = 1.0f;
      if (orient != 2 && a == 2)
         for (int k = 0; k < 3; k++)
            out[k] = -out[k];
   }

   void OpAxis(const Item& first, float out[3])
   {
      out[0] = out[1] = out[2] = 0.0f;
      if (sOp.axis >= 0)
         OrientAxis(first, sOp.orient, sOp.axis, out);
   }

   // First press global, second the scene's orientation, third lets go.
   void LockAxis(int a)
   {
      const bool same = sOp.axis == a && sOp.plane < 0;
      sOp.plane = -1;
      if (sOp.mode == 's')
      {
         sOp.axis = same ? -1 : a;
         return;
      }
      if (!same)
      {
         sOp.axis = a;
         sOp.orient = 0;
      }
      else if (sOp.orient == 0)
         sOp.orient = sSet->orientation != 0 ? sSet->orientation : 1;
      else
         sOp.axis = -1;
   }

   float SnapTo(float v, float step) { return step > 0.0f ? std::round(v / step) * step : v; }

   // The pen's pressure through Input > Pen: full at pressureMax, bent by softness; 1 for a mouse.
   float PenPressureNow()
   {
      const Platform::PenSample s = Platform::PenNowSample(CurrentGlWindow());
      if (s.pressure < 0.0f)
         return 1.0f;
      const float p = std::clamp(s.pressure / std::max(0.01f, gView3DPrefs.pressureMax), 0.0f, 1.0f);
      return std::pow(p, std::exp2(-gView3DPrefs.pressureSoft));
   }

   // Input > Drag threshold, or the pen's own one while a pen is down.
   float DragThresholdNow()
   {
      return Platform::PenNowSample(CurrentGlWindow()).pressure >= 0.0f ? gView3DPrefs.dragTablet : ImGui::GetIO().MouseDragThreshold;
   }

   void BeginOp(char mode, Scene3DNode* scene, ImVec2 mouse, int axis = -1, bool gizmo = false, int plane = -1)
   {
      sOp = Op();
      sOp.mode = mode;
      sOp.axis = axis;
      sOp.plane = plane;
      sOp.gizmo = gizmo;
      sOp.start = mouse;
      sOp.orient = mode == 's' ? 1 : gizmo ? sSet->orientation : 0;
      for (int id : sSel)
         if (Item* it = scene->FindItem(id))
         {
            sOp.before.push_back(*it);
            float c[3];
            scene->ItemCenter(*it, c);
            sOp.centers.insert(sOp.centers.end(), c, c + 3);
         }
      if (sOp.before.empty())
      {
         sOp.mode = 0;
         return;
      }
      PivotPoint(scene, sOp.pivot);
      if (sSet->proportional)
         for (const Item& it : scene->Items())
            if (Shown(it) && !Selected(it.id))
            {
               sOp.near.push_back(it);
               float c[3];
               scene->ItemCenter(it, c);
               sOp.nearCenters.insert(sOp.nearCenters.end(), c, c + 3);
            }
   }

   // How strongly an item at `dist` from the selection follows: 1 at it, 0 at the size.
   float Falloff(float dist)
   {
      const float size = std::max(tok::view3d_falloff_min, sSet->propSize);
      if (dist >= size && sSet->propFalloff != 5)
         return 0.0f;
      const float u = std::clamp(1.0f - dist / size, 0.0f, 1.0f);
      switch (sSet->propFalloff)
      {
      case 0: return u * u * (3.0f - 2.0f * u);
      case 1: return std::sqrt(std::max(0.0f, 2.0f * u - u * u));
      case 2: return std::sqrt(u);
      case 3: return u;
      case 4: return u * u;
      default: return dist < size ? 1.0f : 0.0f;
      }
   }

   // A locked channel keeps the value it had when the gesture began.
   static void KeepLocked(Item& it, const Item& was)
   {
      if (it.lock == 0)
         return;
      for (int k = 0; k < 3; k++)
      {
         if (it.lock & (1u << k)) it.pos[k] = was.pos[k];
         if (!(it.lock & kLockRot4D) && (it.lock & (8u << k))) it.rot[k] = was.rot[k];
         if (it.lock & (64u << k)) it.scale[k] = was.scale[k];
      }
      // Lock as 4D: the locked parts of the quaternion (W, and X/Y/Z as shown) keep theirs, not the Euler angles.
      if ((it.lock & kLockRot4D) && (it.lock & (kLockRotW | (7u << 3))))
      {
         float qw[4], qn[4];
         QuaternionOf(was.rot, qw);
         QuaternionOf(it.rot, qn);
         if (qw[0] * qn[0] + qw[1] * qn[1] + qw[2] * qn[2] + qw[3] * qn[3] < 0.0f)
            for (float& c : qn)
               c = -c;   // the same turn, on the side of the start
         if (it.lock & kLockRotW) qn[0] = qw[0];
         for (int a = 0; a < 3; a++)
            if (it.lock & (8u << kDisp[a])) qn[1 + a] = qw[1 + a];
         SetQuaternion(qn, it.rot);
      }
   }

   void ApplyOp(Scene3DNode* scene, ImVec2 mouse)
   {
      const ImGuiIO& io = ImGui::GetIO();
      const bool snapOn = sSet->snap != (io.KeyCtrl || io.KeySuper);   // Cmd or Ctrl on macOS, Ctrl elsewhere
      // One switch per tool (Snap card), so a grid can hold the move and leave the turn free.
      const bool snap = snapOn && (sOp.mode == 'g' ? sSet->snapTranslate : sOp.mode == 'r' ? sSet->snapRotate : sSet->snapScaleOn);
      // Turning with the snap on, Shift swaps the slow drag for the finer increment.
      const bool fineSnap = snap && sOp.mode == 'r' && io.KeyShift;
      const float fine = io.KeyShift && sOp.plane < 0 && !fineSnap ? 0.1f : 1.0f;
      const Item* alignTo = nullptr;   // snapped onto this item's origin: its turn follows when asked
      bool surfaceSnap = false;        // snapped onto a surface: Align rotation stands the item on its normal
      float surfaceNormal[3] = { 0, 1, 0 };
      bool hasTyped = !sOp.typed.empty() && sOp.typed != "-";
      float typed = hasTyped ? std::strtof(sOp.typed.c_str(), nullptr) : 0.0f;
      if (hasTyped && gView3DPrefs.numericAdvanced)
      {
         std::string err;
         hasTyped = Expression::Evaluate(sOp.typed, 0.0, nullptr, nullptr, typed, err);
      }
      const ImVec2 d((mouse.x - sOp.start.x) * fine, (mouse.y - sOp.start.y) * fine);
      float axis[3];
      const Item& first = sOp.before.back();
      OpAxis(first, axis);
      ImVec2 c(0, 0);
      Project(sOp.pivot, c);

      float move[3] = { 0, 0, 0 };
      bool moved[3] = { true, true, true };   // the components the gesture owns, for snapping
      bool snapStep = snap && !hasTyped;
      float angle = 0.0f;
      float factor = 1.0f;
      if (sOp.mode == 'g')
      {
         float o0[3], d0[3], o1[3], d1[3];
         MouseRay(sOp.start, o0, d0);
         MouseRay(mouse, o1, d1);
         if (sOp.axis >= 0)
         {
            float amount = hasTyped ? typed : (LineParam(sOp.pivot, axis, o1, d1) - LineParam(sOp.pivot, axis, o0, d0)) * fine;
            if (sOp.orient != 0 && snapStep)
            {
               amount = SnapTo(amount, sSet->snapMove);
               snapStep = false;
            }
            for (int k = 0; k < 3; k++)
            {
               move[k] = axis[k] * amount;
               moved[k] = axis[k] != 0.0f;
            }
         }
         else
         {
            float n[3] = { sCam.fwd[0], sCam.fwd[1], sCam.fwd[2] };
            if (sOp.plane >= 0)
            {
               OrientAxis(first, sOp.orient, sOp.plane, n);
               if (sOp.orient == 0)
                  moved[sOp.plane] = false;
               else
                  snapStep = false;
            }
            float h0[3], h1[3];
            if (hasTyped)
            {
               // A number needs a direction: X, or the plane's first axis.
               float along[3];
               OrientAxis(first, sOp.orient, sOp.plane >= 0 ? (sOp.plane + 1) % 3 : 0, along);
               for (int k = 0; k < 3; k++)
                  move[k] = along[k] * typed;
            }
            else if (PlaneHit(sOp.pivot, n, o0, d0, h0) && PlaneHit(sOp.pivot, n, o1, d1, h1))
               for (int k = 0; k < 3; k++)
                  move[k] = (h1[k] - h0[k]) * fine;
         }
         if (snap && sSet->snapObjects && !hasTyped && sOp.axis < 0 && sOp.plane < 0)
         {
            // Snap to objects: the nearest other origin within 24 px of where the pivot would land.
            const float land[3] = { sOp.pivot[0] + move[0], sOp.pivot[1] + move[1], sOp.pivot[2] + move[2] };
            ImVec2 ls;
            if (Project(land, ls))
            {
               float best = 24.0f;
               for (const Item& other : scene->Items())
               {
                  if (!Shown(other) || Selected(other.id) || (sSet->snapSelectable && other.hideSelect))
                     continue;
                  float oc[3];
                  ImVec2 os;
                  scene->ItemCenter(other, oc);
                  if (!Project(oc, os))
                     continue;
                  const float dist = std::hypot(os.x - ls.x, os.y - ls.y);
                  if (dist < best)
                  {
                     best = dist;
                     for (int k = 0; k < 3; k++)
                        move[k] = oc[k] - sOp.pivot[k];
                     snapStep = false;
                     alignTo = &other;
                  }
               }
            }
         }
         if (snap && sSet->snapSurface != 0 && alignTo == nullptr && !hasTyped && sOp.axis < 0 && sOp.plane < 0)
         {
            // Snap to surfaces: the pivot lands on the face under the pointer, the face nearest where it would
            // land, or halfway through the item under the pointer. Never on what is being moved.
            auto skip = [&](const Item& other) { return !Shown(other) || Selected(other.id) || (sSet->snapSelectable && other.hideSelect); };
            Scene3DNode::SurfaceHit h;
            bool got = false;
            if (sSet->snapSurface == 2)
            {
               const float land[3] = { sOp.pivot[0] + move[0], sOp.pivot[1] + move[1], sOp.pivot[2] + move[2] };
               got = scene->NearestSurface(land, UnitAt(land) * tok::view3d_surface_snap_px, skip, sSet->snapSameTarget ? sOp.surfaceTarget : 0, h);
               if (got && sSet->snapSameTarget && sOp.surfaceTarget == 0)
                  sOp.surfaceTarget = h.id;
            }
            else
            {
               float ro[3], rd[3];
               MouseRay(mouse, ro, rd);
               got = scene->RaycastSurface(ro, rd, skip, sSet->snapBackface, h);
               if (got && sSet->snapSurface == 3)
                  for (int k = 0; k < 3; k++)
                     h.point[k] = ro[k] + rd[k] * (h.t + h.exitT) * 0.5f;
            }
            if (got)
            {
               for (int k = 0; k < 3; k++)
                  move[k] = h.point[k] - sOp.pivot[k];
               snapStep = false;
               surfaceSnap = true;
               std::copy(h.normal, h.normal + 3, surfaceNormal);
            }
         }
      }
      else if (sOp.mode == 'r')
      {
         const float a0 = std::atan2(sOp.start.y - c.y, sOp.start.x - c.x);
         const float a1 = std::atan2(mouse.y - c.y, mouse.x - c.x);
         float deg = (a1 - a0) * fine * 180.0f / kPi;
         if (sOp.track)
         {
            // Trackball: the drag turns the item about the screen axis square to it.
            float t[3];
            for (int k = 0; k < 3; k++)
               t[k] = sCam.up[k] * d.x + sCam.right[k] * d.y;
            const float len = std::sqrt(Dot(t, t));
            if (len > 1e-4f)
               for (int k = 0; k < 3; k++)
                  axis[k] = t[k] / len;
            deg = len * 0.5f;
         }
         else if (sOp.axis < 0)
         {
            for (int k = 0; k < 3; k++)
               axis[k] = -sCam.fwd[k];
            deg = -deg;
         }
         else if (Dot(axis, sCam.fwd) < 0.0f)
            deg = -deg;
         if (hasTyped)
            deg = typed;
         else if (snap)
            deg = SnapTo(deg, io.KeyShift ? sSet->snapRotFine : sSet->snapRot);
         angle = deg * kPi / 180.0f;
      }
      else
      {
         if (sOp.gizmo && sOp.axis >= 0)
         {
            const float len = UnitAt(sOp.pivot) * kGizmoPx;
            const float tip[3] = { sOp.pivot[0] + axis[0] * len, sOp.pivot[1] + axis[1] * len, sOp.pivot[2] + axis[2] * len };
            ImVec2 t = c;
            Project(tip, t);
            const float sx = t.x - c.x, sy = t.y - c.y;
            factor = 1.0f + (d.x * sx + d.y * sy) / std::max(1.0f, sx * sx + sy * sy);
         }
         else if (sOp.gizmo)
            factor = 1.0f + (d.x - d.y) / tok::view3d_factor_ratio;
         else
         {
            const float d0 = std::max(4.0f, std::hypot(sOp.start.x - c.x, sOp.start.y - c.y));
            const float d1 = std::hypot(mouse.x - c.x, mouse.y - c.y);
            factor = 1.0f + (d1 / d0 - 1.0f) * fine;
         }
         if (hasTyped)
            factor = typed;
         else if (snap)
            factor = SnapTo(factor, sSet->snapScale);
         if (factor == 0.0f)
            factor = 0.001f;
      }

      if (sOp.mode == 'g' && snapStep && !sOp.fixed)
      {
         // Relative: the move itself lands on the increments. Absolute: what the Snap Target names lands on the
         // grid (closest = each item on its own, the default).
         float ref[3] = { 0, 0, 0 };
         bool whole = false;
         if (!sSet->snapAbsolute)
         {
            for (int k = 0; k < 3; k++)
               if (moved[k])
                  move[k] = SnapTo(move[k], sSet->snapMove);
            snapStep = false;
         }
         else if (sSet->snapTarget != 0 && !sOp.centers.empty())
         {
            const size_t n = sOp.centers.size() / 3;  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
            for (int k = 0; k < 3; k++)
            {
               float lo = 1e30f, hi = -1e30f, sum = 0.0f;
               for (size_t j = 0; j < n; j++)
               {
                  lo = std::min(lo, sOp.centers[j * 3 + k]); hi = std::max(hi, sOp.centers[j * 3 + k]);
                  sum += sOp.centers[j * 3 + k];
               }
               ref[k] = sSet->snapTarget == 1 ? (lo + hi) * 0.5f : sSet->snapTarget == 2 ? sum / (float)n : sOp.centers[(n - 1) * 3 + k];
            }
            whole = true;
         }
         if (whole)
         {
            for (int k = 0; k < 3; k++)
               if (moved[k])
                  move[k] = SnapTo(ref[k] + move[k], sSet->snapMove) - ref[k];
            snapStep = false;
         }
      }
      if (sOp.fixed)
      {
         std::copy(sOp.fMove, sOp.fMove + 3, move);
         std::copy(sOp.fAxis, sOp.fAxis + 3, axis);
         angle = sOp.fAngle;
         factor = sOp.fFactor;
         snapStep = false;
      }
      else
      {
         std::copy(move, move + 3, sOp.fMove);
         std::copy(axis, axis + 3, sOp.fAxis);
         sOp.fAngle = angle;
         sOp.fFactor = factor;
      }
      for (size_t i = 0; i < sOp.before.size(); i++)
      {
         const Item& was = sOp.before[i];
         Item* it = scene->FindItem(was.id);
         if (it == nullptr)
            continue;
         const float* pivot = sSet->pivot == 1 ? &sOp.centers[i * 3] : sOp.pivot;
         float off[3] = { was.pos[0] - pivot[0], was.pos[1] - pivot[1], was.pos[2] - pivot[2] };
         if (sOp.mode == 'g')
         {
            for (int k = 0; k < 3; k++)
            {
               it->pos[k] = was.pos[k] + move[k];
               if (snapStep && moved[k])
                  it->pos[k] = SnapTo(it->pos[k], sSet->snapMove);
            }
            if (alignTo != nullptr && sSet->snapAlign)
               std::copy(alignTo->rot, alignTo->rot + 3, it->rot);
            else if (surfaceSnap && sSet->snapAlign)
            {
               // The item's own up axis turned onto the face's normal, the shortest way.
               float r0[3][3], r1[3][3], dr[3][3], axisN[3];
               RotationOf(was.rot, r0);
               const float up[3] = { r0[0][1], r0[1][1], r0[2][1] };
               Cross(up, surfaceNormal, axisN);
               const float sn = std::sqrt(Dot(axisN, axisN)), cs = std::clamp(Dot(up, surfaceNormal), -1.0f, 1.0f);
               if (sn > 1e-5f || cs < 0.0f)
               {
                  if (sn <= 1e-5f)
                     std::copy(sCam.right, sCam.right + 3, axisN);   // upside down: any axis square to up turns it over
                  Normalize(axisN);
                  AxisAngle(axisN, std::atan2(sn, cs), dr);
                  Mul(dr, r0, r1);
                  EulerFrom(r1, it->rot);
               }
            }
         }
         else if (sOp.mode == 'r')
         {
            float dr[3][3], r0[3][3], r1[3][3];
            AxisAngle(axis, angle, dr);
            RotationOf(was.rot, r0);
            Mul(dr, r0, r1);
            if (!sSet->onlyLocations)
               EulerFrom(r1, it->rot);
            for (int k = 0; k < 3; k++)
               it->pos[k] = pivot[k] + dr[k][0] * off[0] + dr[k][1] * off[1] + dr[k][2] * off[2];
         }
         else
         {
            // Always along the item's own axes: a scale can't shear what a rotation put there.
            float r[3][3], local[3];
            RotationOf(was.rot, r);
            for (int k = 0; k < 3; k++)
            {
               const float f = (sOp.axis < 0 && sOp.plane < 0) || sOp.axis == k || (sOp.plane >= 0 && sOp.plane != k) ? factor : 1.0f;
               local[k] = (r[0][k] * off[0] + r[1][k] * off[1] + r[2][k] * off[2]) * f;
               if (!sSet->onlyLocations)
                  it->scale[k] = was.scale[k] * f;
            }
            for (int k = 0; k < 3; k++)
               it->pos[k] = pivot[k] + r[k][0] * local[0] + r[k][1] * local[1] + r[k][2] * local[2];
         }
         KeepLocked(*it, was);
      }
      for (size_t i = 0; i < sOp.near.size(); i++)
      {
         const Item& was = sOp.near[i];
         Item* it = scene->FindItem(was.id);
         if (it == nullptr)
            continue;
         const float* nc = &sOp.nearCenters[i * 3];
         float dist = 1e30f;
         for (size_t j = 0; j < sOp.centers.size(); j += 3)
         {
            float dv[3] = { nc[0] - sOp.centers[j], nc[1] - sOp.centers[j + 1], nc[2] - sOp.centers[j + 2] };
            if (sSet->projectedProp)   // measured across the view: depth doesn't count
            {
               const float depth = Dot(dv, sCam.fwd);
               for (int k = 0; k < 3; k++)
                  dv[k] -= sCam.fwd[k] * depth;
            }
            dist = std::min(dist, std::hypot(dv[0], std::hypot(dv[1], dv[2])));
         }
         const float w = Falloff(dist);
         *it = was;
         if (w <= 0.0f)
            continue;
         const float off[3] = { was.pos[0] - sOp.pivot[0], was.pos[1] - sOp.pivot[1], was.pos[2] - sOp.pivot[2] };
         if (sOp.mode == 'g')
         {
            for (int k = 0; k < 3; k++)
               it->pos[k] = was.pos[k] + move[k] * w;
         }
         else if (sOp.mode == 'r')
         {
            float dr[3][3], r0[3][3], r1[3][3];
            AxisAngle(axis, angle * w, dr);
            RotationOf(was.rot, r0);
            Mul(dr, r0, r1);
            if (!sSet->onlyLocations)
               EulerFrom(r1, it->rot);
            for (int k = 0; k < 3; k++)
               it->pos[k] = sOp.pivot[k] + dr[k][0] * off[0] + dr[k][1] * off[1] + dr[k][2] * off[2];
         }
         else
         {
            float r[3][3], local[3];
            RotationOf(was.rot, r);
            for (int k = 0; k < 3; k++)
            {
               const float full = (sOp.axis < 0 && sOp.plane < 0) || sOp.axis == k || (sOp.plane >= 0 && sOp.plane != k) ? factor : 1.0f;
               const float f = 1.0f + (full - 1.0f) * w;
               local[k] = (r[0][k] * off[0] + r[1][k] * off[1] + r[2][k] * off[2]) * f;
               if (!sSet->onlyLocations)
                  it->scale[k] = was.scale[k] * f;
            }
            for (int k = 0; k < 3; k++)
               it->pos[k] = sOp.pivot[k] + r[k][0] * local[0] + r[k][1] * local[1] + r[k][2] * local[2];
         }
         KeepLocked(*it, was);
      }
      scene->Commit();
   }

   void CancelOp(Scene3DNode* scene)
   {
      for (const Item& was : sOp.before)
         if (Item* it = scene->FindItem(was.id))
            *it = was;
      for (const Item& was : sOp.near)
         if (Item* it = scene->FindItem(was.id))
            *it = was;
      scene->Commit();
      sOp = Op();
   }

   // One gesture, one undo: the edit is taken back, checkpointed, and laid on again.
   void ConfirmOp(Scene3DNode* scene)
   {
      sLast.have = true;
      sLast.mode = sOp.mode;
      sLast.axis = sOp.axis;
      sLast.plane = sOp.plane;
      sLast.orient = sOp.orient;
      std::copy(sOp.fMove, sOp.fMove + 3, sLast.move);
      std::copy(sOp.fAxis, sOp.fAxis + 3, sLast.ax);
      sLast.angle = sOp.fAngle;
      sLast.factor = sOp.fFactor;
      sLast.before = sOp.before;
      sLast.before.insert(sLast.before.end(), sOp.near.begin(), sOp.near.end());
      sLast.sel = sSel;
      std::vector<Item> after;
      for (const std::vector<Item>* set : { &sOp.before, &sOp.near })
         for (const Item& was : *set)
            if (Item* it = scene->FindItem(was.id))
            {
               after.push_back(*it);
               *it = was;
            }
      scene->Commit();
      PushUndoCheckpoint(sOp.mode == 'g' ? "Move in 3D View" : sOp.mode == 'r' ? "Rotate in 3D View" : "Scale in 3D View");
      sLast.undoTop = gUndoStack.empty() ? nullptr : (const void*)&gUndoStack.back();
      for (const Item& now : after)
         if (Item* it = scene->FindItem(now.id))
            *it = now;
      scene->Commit();
      sOp = Op();
      LastOp h = sLast;
      h.before.clear();
      h.sel.clear();
      sHistory.push_back(h);
      if (sHistory.size() > params::Render3D::repeat_history)
         sHistory.erase(sHistory.begin());
   }

   // Adjust Last Operation: the last move, turn or scale taken back and run again with these numbers, same undo step.
   bool AdjustLastOpen(Scene3DNode* scene)
   {
      // Object Mode only: Edit, Sculpt and Pose Mode own the bottom-left strip (their bar and readout) and their own
      // ops; an object move left over from before the mode would sit on that bar (2026-12-12) and is not their last op.
      if (sEdit.on || sSculpt.on || sPose.on)
         return false;
      if (!sLast.have || sLast.before.empty() || sLast.sel != sSel || sOp.mode != 0)
         return false;
      if (gUndoStack.empty() || (const void*)&gUndoStack.back() != sLast.undoTop)
         return false;
      for (const Item& was : sLast.before)
         if (scene->FindItem(was.id) == nullptr)
            return false;
      return true;
   }

   void AdjustLast(Scene3DNode* scene)
   {
      for (const Item& was : sLast.before)
         if (Item* it = scene->FindItem(was.id))
            *it = was;
      BeginOp(sLast.mode, scene, ImVec2(0, 0), sLast.axis, false, sLast.plane);
      if (sOp.mode != 0)
      {
         sOp.orient = sLast.orient;
         sOp.fixed = true;
         std::copy(sLast.move, sLast.move + 3, sOp.fMove);
         std::copy(sLast.ax, sLast.ax + 3, sOp.fAxis);
         sOp.fAngle = sLast.angle;
         sOp.fFactor = sLast.factor;
         ApplyOp(scene, ImVec2(0, 0));
      }
      sOp = Op();
      scene->Commit();
   }

   void RepeatLast(Scene3DNode* scene);

   // Repeat History: one of the recent moves, turns or scales again on the selection.
   void RepeatFromHistory(Scene3DNode* scene, size_t i)
   {
      if (i >= sHistory.size())
         return;
      const LastOp keep = sLast;
      sLast = sHistory[i];
      sLast.have = true;
      RepeatLast(scene);
      if (!sLast.have)
         sLast = keep;
   }

   // Shift+R: the last move, turn or scale again, with the same numbers, on whatever is selected now.
   void RepeatLast(Scene3DNode* scene)
   {
      if (!sLast.have || sSel.empty())
         return;
      BeginOp(sLast.mode, scene, ImVec2(0, 0), sLast.axis, false, sLast.plane);
      if (sOp.mode == 0)
         return;
      sOp.orient = sLast.orient;
      sOp.fixed = true;
      std::copy(sLast.move, sLast.move + 3, sOp.fMove);
      std::copy(sLast.ax, sLast.ax + 3, sOp.fAxis);
      sOp.fAngle = sLast.angle;
      sOp.fFactor = sLast.factor;
      ApplyOp(scene, ImVec2(0, 0));
      ConfirmOp(scene);
   }

   void FrameItemsNow(Scene3DNode* scene, bool all)
   {
      float lo[3], hi[3];
      bool any = false;
      for (const Item& it : scene->Items())
      {
         if (!all && !Selected(it.id))
            continue;
         float a[3], b[3];
         if (!scene->ItemBounds(it.id, a, b))
         {
            if (!scene->ItemPoint(it, a))
               continue;
            std::copy(a, a + 3, b);
         }
         for (int k = 0; k < 3; k++)
         {
            lo[k] = any ? std::min(lo[k], a[k]) : a[k];
            hi[k] = any ? std::max(hi[k], b[k]) : b[k];
         }
         any = true;
      }
      if (!any)
         return;
      LeaveCamera();
      float size = 0.0f;
      for (int k = 0; k < 3; k++)
      {
         sTarget[k] = (lo[k] + hi[k]) * 0.5f;
         size = std::max(size, hi[k] - lo[k]);
      }
      sDist = std::max(0.5f, size * tok::view3d_frame_items_now_ratio);
   }

   void FrameItems(Scene3DNode* scene, bool all)
   {
      GlideTo([&] { FrameItemsNow(scene, all); });
   }

   void DeleteSelected(Scene3DNode* scene)
   {
      if (sSel.empty())
         return;
      PushUndoCheckpoint("Remove from 3D View");
      for (int id : sSel)
         scene->RemoveItem(id);
      sSel.clear();
   }

   int NextGroup(Scene3DNode* scene)
   {
      int next = 1;
      for (const Item& it : scene->Items())
         next = std::max(next, it.group + 1);
      return next;
   }

   void GroupSelected(Scene3DNode* scene, bool group)
   {
      if (sSel.size() < (group ? 2u : 1u))
         return;
      PushUndoCheckpoint(group ? "Group in 3D View" : "Ungroup in 3D View");
      const int number = group ? NextGroup(scene) : 0;
      for (int id : sSel)
         if (Item* it = scene->FindItem(id))
            it->group = number;
      scene->Commit();
   }

   // Picking one member picks them all, so move, duplicate and remove need no group code of their own.
   void KeepGroupsTogether(Scene3DNode* scene)
   {
      std::vector<int> groups;
      for (int id : sSel)
         if (const Item* it = scene->FindItem(id))
            if (it->group != 0)
               groups.push_back(it->group);
      for (const Item& it : scene->Items())
         if (it.group != 0 && !Selected(it.id) && std::find(groups.begin(), groups.end(), it.group) != groups.end())
            sSel.insert(sSel.begin(), it.id);
   }

   // Adds copies of the items and selects them.
   void AddCopies(Scene3DNode* scene, const std::vector<Item>& from)
   {
      std::vector<int> made;
      std::map<int, int> groups;
      for (Item copy : from)
      {
         if (copy.group != 0)
         {
            // A copied group is a new group, not more of the old one.
            auto found = groups.find(copy.group);
            if (found == groups.end())
               found = groups.emplace(copy.group, NextGroup(scene) + (int)groups.size()).first;
            copy.group = found->second;
         }
         Item& fresh = scene->AddItem(copy.uid);
         const int freshId = fresh.id;
         fresh = copy;
         fresh.id = freshId;
         made.push_back(freshId);
      }
      scene->Commit();
      sSel = made;
   }

   std::vector<Item> SelectedItems(Scene3DNode* scene)
   {
      std::vector<Item> out;
      for (int id : sSel)
         if (const Item* it = scene->FindItem(id))
            out.push_back(*it);
      return out;
   }

   // From the viewport the copies follow the mouse; from the list they stay put.
   // Edit > Duplicate Data: a copy of the item's node (same settings, same inputs) for the kinds turned on.
   uint64_t CopyItemNode(Scene3DNode* scene, const Item& it)
   {
      GraphNode* src = FindNodeByUid(it.uid);
      if (src == nullptr)
         return 0;
      const Kind kind = scene->ItemKind(it);
      const bool points = SubKindOf(it) == SubKind::Points;
      const bool want = kind == Kind::Camera ? gView3DPrefs.dupCamera : kind == Kind::Light ? gView3DPrefs.dupLight
                        : points ? gView3DPrefs.dupPoints : kind == Kind::Geometry ? gView3DPrefs.dupSurface : false;
      if (!want)
         return 0;
      const int srcIndex = src->index;
      const std::string type = src->typeName, category = src->category;
      const ImVec2 at = NodePos(*src);
      GraphNode* made = SpawnNode(type, category, at.x, at.y + 160.0f);   // can move gNodes
      src = FindNodeByUid(it.uid);
      if (made == nullptr || src == nullptr)
         return 0;
      CopyParams(made->node.get(), src->node.get());
      ReloadDerivedState(made->node.get());
      const int madeIndex = made->index;
      const uint64_t madeUid = made->uid;
      std::vector<std::pair<int, int>> ins;   // (source pin, input slot)
      for (const LinkInfo& l : gLinks)
         if (GraphNode::IsInputPin(l.dstPin) && GraphNode::NodeIndexFromPin(l.dstPin) == srcIndex)
            ins.push_back({ l.srcPin, GraphNode::InputSlotFromPin(l.dstPin) });
      for (const auto& [pin, slot] : ins)
      {
         std::string error;
         ConnectNodes(GraphNode::NodeIndexFromPin(pin), GraphNode::OutputIndexFromPin(pin), madeIndex, slot, error);
      }
      return madeUid;
   }

   void DuplicateSelected(Scene3DNode* scene, ImVec2 mouse, bool grab = true, bool linked = false)
   {
      if (sSel.empty())
         return;
      PushUndoCheckpoint(linked ? "Duplicate Linked in 3D View" : "Duplicate in 3D View");
      std::vector<Item> items = SelectedItems(scene);
      if (!linked)
         for (Item& it : items)
            if (const uint64_t uid = CopyItemNode(scene, it))
               it.uid = uid;
      AddCopies(scene, items);
      if (grab)
         BeginOp('g', scene, mouse);
   }

   // Spawning moves gNodes, so the copy waits for the end of the frame.
   void QueueDuplicate(bool grab, bool linked)
   {
      sPending.what = Pending::Duplicate;
      sPending.dupGrab = grab;
      sPending.dupLinked = linked;
   }

   void PasteItems(Scene3DNode* scene)
   {
      if (sCopiedItems.empty())
         return;
      PushUndoCheckpoint("Paste in 3D View");
      AddCopies(scene, sCopiedItems);
   }

   void StartRender(Scene3DNode* scene);
   void RenderStill(Scene3DNode* scene);

   void CursorToSelected(Scene3DNode* scene)
   {
      float c[3];
      if (!SelectionCenter(scene, c))
         return;
      PushUndoCheckpoint("Move 3D cursor");
      std::copy(c, c + 3, sSet->cursor);
   }

   // Select menu. Each works on what is shown, like the A key.
   std::vector<int> ShownIds(Scene3DNode* scene)
   {
      std::vector<int> ids;
      for (const Item& it : scene->Items())
         if (Shown(it))
            ids.push_back(it.id);
      return ids;
   }

   void SelectInvert(Scene3DNode* scene)
   {
      std::vector<int> now;
      for (int id : ShownIds(scene))
         if (!Selected(id))
            now.push_back(id);
      sSel = now;
   }

   // Keeps each item with the given chance; the same press picks a new set.
   void SelectRandom(Scene3DNode* scene, float ratio)
   {
      static unsigned seed = 12345u;
      std::vector<int> now;
      for (int id : ShownIds(scene))
      {
         seed = seed * 1664525u + 1013904223u;
         if ((float)(seed >> 8) / 16777216.0f < ratio)
            now.push_back(id);
      }
      sSel = now;
   }

   // Drops every other selected item, in list order.
   // A group counts as one: its members select together.
   int UnitKey(const Item& it) { return it.group != 0 ? -it.group : it.id; }
   int SelectedUnits(Scene3DNode* scene)
   {
      std::vector<int> seen;
      for (int id : sSel)
         if (const Item* it = scene->FindItem(id))
            if (std::find(seen.begin(), seen.end(), UnitKey(*it)) == seen.end())
               seen.push_back(UnitKey(*it));
      return (int)seen.size();
   }

   // Keeps every other selected item, a group counting as one.
   void SelectChecker(Scene3DNode* scene)
   {
      std::vector<int> keep, now;
      for (const Item& it : scene->Items())
         if (Selected(it.id))
         {
            const int k = UnitKey(it);
            auto at = std::find(keep.begin(), keep.end(), k);
            if (at == keep.end())
            {
               keep.push_back(k);
               at = keep.end() - 1;
            }
            if (((at - keep.begin()) % 2) == 0)
               now.push_back(it.id);
         }
      sSel = now;
   }

   // Adds what shows the same node as the selection (duplicates), and what shares a group with it.
   void SelectLinked(Scene3DNode* scene)
   {
      std::vector<int> groups;
      std::vector<uint64_t> uids;
      for (int id : sSel)
         if (const Item* it = scene->FindItem(id))
         {
            if (it->group != 0)
               groups.push_back(it->group);
            if (it->uid != 0)
               uids.push_back(it->uid);
         }
      for (const Item& it : scene->Items())
         if (Pickable(scene, it) && !Selected(it.id) &&
             ((it.group != 0 && std::find(groups.begin(), groups.end(), it.group) != groups.end()) ||
              (it.uid != 0 && std::find(uids.begin(), uids.end(), it.uid) != uids.end())))
            sSel.insert(sSel.begin(), it.id);
   }

   // Follow links count as Blender's parenting for growing and shrinking a selection.
   bool FollowLinked(const Item& a, const Item& b) { return a.follow == b.id || b.follow == a.id; }

   // Select More: adds every item that follows, or is followed by, a selected one.
   void SelectMore(Scene3DNode* scene)
   {
      std::vector<int> add;
      for (const Item& it : scene->Items())
         if (Pickable(scene, it) && !Selected(it.id))
            for (int id : sSel)
               if (const Item* s = scene->FindItem(id); s != nullptr && FollowLinked(*s, it))
               {
                  add.push_back(it.id);
                  break;
               }
      sSel.insert(sSel.begin(), add.begin(), add.end());
   }

   // Select Less: drops every selected item linked to one that is not selected.
   void SelectLess(Scene3DNode* scene)
   {
      std::vector<int> keep;
      for (int id : sSel)
      {
         const Item* s = scene->FindItem(id);
         bool edge = false;
         for (const Item& it : scene->Items())
            if (s != nullptr && !Selected(it.id) && FollowLinked(*s, it))
               edge = true;
         if (!edge)
            keep.push_back(id);
      }
      sSel = keep;
   }

   // Select Hierarchy: the Follow targets (parent) or the followers (child) of the selection.
   void SelectHierarchy(Scene3DNode* scene, bool parent, bool extend)
   {
      std::vector<int> found;
      for (int id : sSel)
         if (const Item* s = scene->FindItem(id))
         {
            if (parent && s->follow != 0)
               found.push_back(s->follow);
            if (!parent)
               for (const Item& it : scene->Items())
                  if (it.follow == s->id)
                     found.push_back(it.id);
         }
      std::vector<int> picked;
      for (int id : found)
         if (const Item* it = scene->FindItem(id); it != nullptr && Pickable(scene, *it) &&
                                                   std::find(picked.begin(), picked.end(), id) == picked.end())
            picked.push_back(id);
      if (picked.empty())
         return;
      if (!extend)
         sSel.clear();
      for (int id : picked)
         if (!Selected(id))
            sSel.push_back(id);
   }

   // Adds every shown item of the same kind as the active one.
   void SelectSameType(Scene3DNode* scene)
   {
      const Item* active = sSel.empty() ? nullptr : scene->FindItem(sSel.back());
      if (active == nullptr)
         return;
      const Kind kind = scene->ItemKind(*active);
      for (const Item& it : scene->Items())
         if (Pickable(scene, it) && !Selected(it.id) && scene->ItemKind(it) == kind)
            sSel.insert(sSel.begin(), it.id);
   }

   void SelectionToCursor(Scene3DNode* scene)
   {
      if (sSel.empty())
         return;
      PushUndoCheckpoint("Move to 3D cursor");
      for (int id : sSel)
         if (Item* it = scene->FindItem(id))
         {
            float c[3];
            scene->ItemCenter(*it, c);
            for (int k = 0; k < 3; k++)
               it->pos[k] += sSet->cursor[k] - c[k];
         }
      scene->Commit();
   }

   void ToggleLocal(Scene3DNode* scene);
   void CameraToView(Scene3DNode* scene);
   void HideSelected(Scene3DNode* scene);

   // Snap menu. Everything moves by the item's centre, like Selection to Cursor.
   void MoveSelectionBy(Scene3DNode* scene, const char* undo, const std::function<void(const float c[3], float d[3])>& delta)
   {
      if (sSel.empty())
         return;
      PushUndoCheckpoint(undo);
      for (int id : sSel)
         if (Item* it = scene->FindItem(id))
         {
            float c[3], d[3] = { 0, 0, 0 };
            scene->ItemCenter(*it, c);
            delta(c, d);
            for (int k = 0; k < 3; k++)
               it->pos[k] += d[k];
         }
      scene->Commit();
   }

   // A selected item off the grid (Selection to Grid has something to move) / following another (Clear Follow has
   // something to clear): the rows grey otherwise.
   bool SelectionOffGrid(Scene3DNode* scene)
   {
      const float step = sSet->snapMove > 0.0f ? sSet->snapMove : 1.0f;
      for (int id : sSel)
         if (const Item* it = scene->FindItem(id))
         {
            float c[3];
            scene->ItemCenter(*it, c);
            for (int k = 0; k < 3; k++)
               if (std::fabs(SnapTo(c[k], step) - c[k]) > 1.0e-5f)
                  return true;
         }
      return false;
   }

   bool SelectionFollows(Scene3DNode* scene)
   {
      for (int id : sSel)
         if (const Item* it = scene->FindItem(id))
            if (it->follow != 0)
               return true;
      return false;
   }

   void SelectionToGrid(Scene3DNode* scene)
   {
      const float step = sSet->snapMove > 0.0f ? sSet->snapMove : 1.0f;
      MoveSelectionBy(scene, "Snap to grid", [&](const float c[3], float d[3]) {
         for (int k = 0; k < 3; k++)
            d[k] = SnapTo(c[k], step) - c[k];
      });
   }

   void SelectionToActive(Scene3DNode* scene)
   {
      const Item* a = sSel.empty() ? nullptr : scene->FindItem(sSel.back());
      if (a == nullptr)
         return;
      float t[3];
      scene->ItemCenter(*a, t);
      MoveSelectionBy(scene, "Move to active", [&](const float c[3], float d[3]) {
         for (int k = 0; k < 3; k++)
            d[k] = t[k] - c[k];
      });
   }

   // Moves the whole selection by the offset that takes its middle to the cursor.
   void SelectionToCursorKeepOffset(Scene3DNode* scene)
   {
      float m[3];
      if (!SelectionCenter(scene, m))
         return;
      MoveSelectionBy(scene, "Move to 3D cursor", [&](const float[3], float d[3]) {
         for (int k = 0; k < 3; k++)
            d[k] = sSet->cursor[k] - m[k];
      });
   }

   // Saves the active item's turn as a named orientation, and picks it.
   void CreateOrientation(Scene3DNode* scene)
   {
      const Item* a = sSel.empty() ? nullptr : scene->FindItem(sSel.back());
      if (a == nullptr || sSet->customCount >= 4)
         return;
      PushUndoCheckpoint("Create orientation");
      const Mat4 m = Scene3DNode::Placement(*a);
      float whole[3][3];
      // The turn without the scale: each column of the placement, normalised.
      for (int col = 0; col < 3; col++)
      {
         const float len = std::max(1e-6f, std::sqrt(m.m[col * 4] * m.m[col * 4] + m.m[col * 4 + 1] * m.m[col * 4 + 1] + m.m[col * 4 + 2] * m.m[col * 4 + 2]));
         for (int row = 0; row < 3; row++)
            whole[row][col] = m.m[col * 4 + row] / len;
      }
      EulerFrom(whole, sSet->customRot[sSet->customCount]);
      sSet->orientation = 4 + sSet->customCount;
      sSet->customCount++;
   }

   // Drops the orientation in use, when it is a saved one.
   void DeleteOrientation()
   {
      const int at = sSet->orientation - 4;
      if (at < 0 || at >= sSet->customCount)
         return;
      PushUndoCheckpoint("Delete orientation");
      for (int i = at; i + 1 < sSet->customCount; i++)
         std::copy(sSet->customRot[i + 1], sSet->customRot[i + 1] + 3, sSet->customRot[i]);
      sSet->customCount--;
      sSet->orientation = 0;
   }

   // The plane a click sets the 3D cursor on (Cursor tool, Shift+right-click): across the view by default, or a
   // world plane through the cursor, its axis chosen or taken from the view.
   void PlacementPlane(float anchor[3], float n[3])
   {
      if (sSet->planeDepth != 1)
         std::copy(sSet->cursor, sSet->cursor + 3, anchor);
      if (sSet->planeDepth == 1 || sSet->planeOrient == 1)
      {
         std::copy(sCam.fwd, sCam.fwd + 3, n);
         return;
      }
      int axis = sSet->planeAxis;   // display X, Y, Z = engine 0, 2, 1
      if (sSet->planeAuto)
      {
         int best = 0;
         for (int k = 1; k < 3; k++)
            if (std::abs(sCam.fwd[k]) > std::abs(sCam.fwd[best]))
               best = k;
         axis = best == 0 ? 0 : best == 2 ? 1 : 2;
      }
      n[0] = n[1] = n[2] = 0.0f;
      n[axis == 0 ? 0 : axis == 1 ? 2 : 1] = 1.0f;
      std::copy(sSet->cursor, sSet->cursor + 3, anchor);
   }

   // A new item stands at the 3D cursor, turned as the Align New Items setting says.
   void PlaceNew(Item& it)
   {
      std::copy(sSet->cursor, sSet->cursor + 3, it.pos);
      if (sSet->alignNew == 2)
         std::copy(sSet->cursorRot, sSet->cursorRot + 3, it.rot);
      else if (sSet->alignNew == 1)
      {
         const float r[3][3] = { { sCam.right[0], sCam.up[0], -sCam.fwd[0] }, { sCam.right[1], sCam.up[1], -sCam.fwd[1] },
                                 { sCam.right[2], sCam.up[2], -sCam.fwd[2] } };
         EulerFrom(r, it.rot);
      }
   }

   void CursorToOrigin()
   {
      PushUndoCheckpoint("Move 3D cursor");
      std::fill(sSet->cursor, sSet->cursor + 3, 0.0f);
   }

   void CursorToActive(Scene3DNode* scene)
   {
      const Item* a = sSel.empty() ? nullptr : scene->FindItem(sSel.back());
      if (a == nullptr)
         return;
      PushUndoCheckpoint("Move 3D cursor");
      scene->ItemCenter(*a, sSet->cursor);
   }

   // display axis 0 X, 1 Y, 2 Z: flips the item's scale about its own origin.
   void MirrorSelected(Scene3DNode* scene, int displayAxis)
   {
      if (sSel.empty())
         return;
      PushUndoCheckpoint("Mirror in 3D View");
      for (int id : sSel)
         if (Item* it = scene->FindItem(id))
            it->scale[kDisp[displayAxis]] *= -1.0f;
      scene->Commit();
   }

   // Ctrl+L: the active item's placement onto the rest of the selection.
   // Ctrl+P / Alt+P: Blender's parent and clear parent, as Follow. Every other
   // selected item follows the active one (last clicked), keeping where it is.
   void FollowActive(Scene3DNode* scene, bool clear)
   {
      const int active = sSel.empty() ? 0 : sSel.back();
      if (active == 0 || (!clear && sSel.size() < tok::view3d_follow_active_limit))
         return;
      PushUndoCheckpoint(clear ? "Clear follow in 3D View" : "Follow in 3D View");
      for (int id : sSel)
         if (Item* it = scene->FindItem(id))
         {
            const int target = clear ? 0 : active;
            if (id == active && !clear)
               continue;
            if (target != 0 && scene->FollowLoops(id, target))
               continue;
            it->follow = target;
            it->followed[0] = NAN;
         }
      scene->Commit();
   }

   void CopyTransformsFromActive(Scene3DNode* scene)
   {
      const Item* a = sSel.size() < tok::view3d_a_limit ? nullptr : scene->FindItem(sSel.back());
      if (a == nullptr)
         return;
      PushUndoCheckpoint("Copy transforms");
      for (int id : sSel)
         if (Item* it = scene->FindItem(id))
            if (it != a)
            {
               std::copy(a->pos, a->pos + 3, it->pos);
               std::copy(a->rot, a->rot + 3, it->rot);
               std::copy(a->scale, a->scale + 3, it->scale);
            }
      scene->Commit();
   }

   void HideUnselected(Scene3DNode* scene)
   {
      if (sSel.empty())
         return;
      PushUndoCheckpoint("Hide in 3D View");
      for (Item& it : scene->Items())
         if (!Selected(it.id))
            it.visible = false;
      scene->Commit();
   }

   // ---- Object / Select / View operators ----
   enum class ClearWhat { Location, Rotation, Scale };

   void ClearTransform(Scene3DNode* scene, ClearWhat what)
   {
      if (sSel.empty())
         return;
      PushUndoCheckpoint("Clear transform in 3D View");
      for (int id : sSel)
         if (Item* it = scene->FindItem(id))
         {
            float* v = what == ClearWhat::Location ? it->pos : what == ClearWhat::Rotation ? it->rot : it->scale;
            const float rest = what == ClearWhat::Scale ? 1.0f : 0.0f;
            for (int k = 0; k < 3; k++)
               if (!(it->lock & (1u << ((int)what * 3 + k))))
                  v[k] = rest;
         }
      scene->Commit();
   }

   // Align every selected item to the active one along a display axis: 0 min, 1 centre, 2 max of the active's box.
   void AlignSelected(Scene3DNode* scene, int displayAxis)
   {
      const Item* a = sSel.size() < tok::view3d_a_limit ? nullptr : scene->FindItem(sSel.back());
      if (a == nullptr)
         return;
      float ac[3];
      scene->ItemCenter(*a, ac);
      const int axis = kDisp[displayAxis];
      PushUndoCheckpoint("Align in 3D View");
      for (int id : sSel)
         if (Item* it = scene->FindItem(id))
            if (it != a)
            {
               float c[3];
               scene->ItemCenter(*it, c);
               it->pos[axis] += ac[axis] - c[axis];
            }
      scene->Commit();
   }

   void CopyGlobalTransform(Scene3DNode* scene)
   {
      const Item* a = sSel.empty() ? nullptr : scene->FindItem(sSel.back());
      if (a == nullptr)
         return;
      char buf[256];
      snprintf(buf, sizeof(buf), "infinite-transform %s %s %s %s %s %s %s %s %s", UiFmt::G(a->pos[0]).c, UiFmt::G(a->pos[1]).c, UiFmt::G(a->pos[2]).c, UiFmt::G(a->rot[0]).c,
               UiFmt::G(a->rot[1]).c, UiFmt::G(a->rot[2]).c, UiFmt::G(a->scale[0]).c, UiFmt::G(a->scale[1]).c, UiFmt::G(a->scale[2]).c);
      ImGui::SetClipboardText(buf);
   }

   void PasteGlobalTransform(Scene3DNode* scene)
   {
      const char* text = ImGui::GetClipboardText();
      float v[9];
      if (text == nullptr || sSel.empty() ||
          sscanf(text, "infinite-transform %f %f %f %f %f %f %f %f %f", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7, v + 8) != 9)
         return;
      PushUndoCheckpoint("Paste transform");
      for (int id : sSel)
         if (Item* it = scene->FindItem(id))
         {
            std::copy(v, v + 3, it->pos);
            std::copy(v + 3, v + 6, it->rot);
            std::copy(v + 6, v + 9, it->scale);
         }
      scene->Commit();
   }

   void ShowAllInRenders(Scene3DNode* scene)
   {
      PushUndoCheckpoint("Show in renders");
      for (Item& it : scene->Items())
         it.render = true;
      scene->Commit();
   }

   // Only the active item's kind stays in the render.
   void IsolateTypeRender(Scene3DNode* scene)
   {
      const Item* a = sSel.empty() ? nullptr : scene->FindItem(sSel.back());
      if (a == nullptr)
         return;
      const Kind kind = scene->ItemKind(*a);
      PushUndoCheckpoint("Render only one type");
      for (Item& it : scene->Items())
         it.render = scene->ItemKind(it) == kind;
      scene->Commit();
   }

   void RandomizeTransform(Scene3DNode* scene)
   {
      if (sSel.empty())
         return;
      PushUndoCheckpoint("Randomize transform");
      static unsigned seed = 12345;
      auto rnd = [&] { seed = seed * 1664525u + 1013904223u; return ((seed >> 8) & 0xFFFF) / 32768.0f - 1.0f; };
      for (int id : sSel)
         if (Item* it = scene->FindItem(id))
            for (int k = 0; k < 3; k++)
               it->pos[k] += rnd() * 0.5f;
      scene->Commit();
   }

   void SelectActiveCamera(Scene3DNode* scene)
   {
      if (scene->FindItem(scene->activeCamera) != nullptr)
         sSel = { scene->activeCamera };
   }

   char sPattern[64] = "*";
   bool WildMatch(const char* pat, const char* str)
   {
      if (*pat == 0)
         return *str == 0;
      if (*pat == '*')
         return WildMatch(pat + 1, str) || (*str != 0 && WildMatch(pat, str + 1));
      return *str != 0 && std::tolower((unsigned char)*pat) == std::tolower((unsigned char)*str) && WildMatch(pat + 1, str + 1);
   }

   void SelectPattern(Scene3DNode* scene)
   {
      sSel.clear();
      for (const Item& it : scene->Items())
         if (Pickable(scene, it) && WildMatch(sPattern, ItemName(it).c_str()))
            sSel.push_back(it.id);
   }

   // Move to the ground point under the last place the pointer was over the view.
   ImVec2 sViewMouse(-1, -1);
   ImVec2 sViewMn(0, 0), sViewMx(0, 0);   // the view's screen rect, last frame
   int sGoToNode = 0;                     // Go to node requests (self-test fingerprint)
   void MoveToMouse(Scene3DNode* scene)
   {
      if (sSel.empty() || sViewMouse.x < 0)
         return;
      float o[3], d[3];
      MouseRay(sViewMouse, o, d);
      if (std::fabs(d[1]) < 1e-5f)
         return;
      const float t = -o[1] / d[1];
      if (t <= 0.0f)
         return;
      const float hit[3] = { o[0] + d[0] * t, 0.0f, o[2] + d[2] * t };
      MoveSelectionBy(scene, "Move to mouse", [&](const float c[3], float out[3]) {
         for (int k = 0; k < 3; k++)
            out[k] = hit[k] - c[k];
      });
   }

   void SnapCursorToGrid()
   {
      const float step = sSet->snapMove > 0.0f ? sSet->snapMove : 1.0f;
      PushUndoCheckpoint("Move 3D cursor");
      for (int k = 0; k < 3; k++)
         sSet->cursor[k] = SnapTo(sSet->cursor[k], step);
   }

   void RemoveFromLocal()
   {
      if (sLocal.empty())
         return;
      for (int id : sSel)
         sLocal.erase(std::remove(sLocal.begin(), sLocal.end(), id), sLocal.end());
   }

   // The items last copied, to paste into this or another scene.
   std::vector<Item> sBuffer;
   void CopyBuffer(Scene3DNode* scene)
   {
      sBuffer.clear();
      for (int id : sSel)
         if (const Item* it = scene->FindItem(id))
            sBuffer.push_back(*it);
   }

   void PasteBuffer(Scene3DNode* scene)
   {
      if (sBuffer.empty())
         return;
      PushUndoCheckpoint("Paste in 3D View");
      std::vector<int> made;
      for (const Item& copy : sBuffer)
      {
         Item& fresh = scene->AddItem(copy.uid);
         const int freshId = fresh.id;
         fresh = copy;
         fresh.id = freshId;
         fresh.group = 0;
         made.push_back(freshId);
      }
      scene->Commit();
      sSel = made;
   }

   void DrawSelectItems(Scene3DNode* scene)
   {
      const bool any = !sSel.empty();
      if (MenuParts::Item(T("All"), "A")) sSel = ShownIds(scene);
      if (MenuParts::Item(T("None"), "Alt+A", false, any)) sSel.clear();
      if (MenuParts::Item(T("Invert"), MODKEY "+I")) SelectInvert(scene);
      MenuParts::Separator();
      if (MenuParts::Item(T("Select Random"))) SelectRandom(scene, 0.5f);
      if (MenuParts::Item(T("Checker Deselect"), nullptr, false, SelectedUnits(scene) > 1)) SelectChecker(scene);
      MenuParts::Separator();
      // These four only edit the selection, and in a flat scene (nothing linked, no Follow) they change nothing:
      // a row that does nothing is greyed (MENUALIVETEST). Dry-run each on the selection and put it back.
      auto changes = [&](auto&& op) {
         if (!any)
            return false;
         const std::vector<int> kept = sSel;
         op();
         const bool changed = sSel != kept;
         sSel = kept;
         return changed;
      };
      if (MenuParts::Item(T("Select More"), MODKEY "+=", false, changes([&] { SelectMore(scene); }))) SelectMore(scene);
      if (MenuParts::Item(T("Select Less"), MODKEY "+-", false, changes([&] { SelectLess(scene); }))) SelectLess(scene);
      if (MenuParts::Item(T("Select Parent"), "[", false, changes([&] { SelectHierarchy(scene, true, false); })))
         SelectHierarchy(scene, true, false);
      if (MenuParts::Item(T("Select Child"), "]", false, changes([&] { SelectHierarchy(scene, false, false); })))
         SelectHierarchy(scene, false, false);
      if (MenuParts::Item(T("Select Linked"), nullptr, false, any)) SelectLinked(scene);
      if (MenuParts::Item(T("Select Same Type"), nullptr, false, any)) SelectSameType(scene);
      if (MenuParts::Item(T("Active Camera"), nullptr, false, scene->activeCamera != 0)) SelectActiveCamera(scene);
      // Blender's Select Pattern asks in a small dialog; a menu holds the verb, not the field.
      if (MenuParts::Item(T("Select Pattern")))
         sOpenPattern = true;
   }

   void DrawSnapItems(Scene3DNode* scene)
   {
      const bool any = !sSel.empty();
      if (MenuParts::Item(T("Selection to Grid"), nullptr, false, any && SelectionOffGrid(scene))) SelectionToGrid(scene);
      if (MenuParts::Item(T("Selection to Cursor"), nullptr, false, any)) SelectionToCursor(scene);
      if (MenuParts::Item(T("Selection to Cursor (Keep Offset)"), nullptr, false, any)) SelectionToCursorKeepOffset(scene);
      if (MenuParts::Item(T("Selection to Active"), nullptr, false, sSel.size() > 1)) SelectionToActive(scene);
      MenuParts::Separator();
      if (MenuParts::Item(T("Cursor to Selected"), nullptr, false, any)) CursorToSelected(scene);
      if (MenuParts::Item(T("Cursor to Active"), nullptr, false, any)) CursorToActive(scene);
      if (MenuParts::Item(T("Cursor to World Origin"))) CursorToOrigin();
      if (MenuParts::Item(T("Cursor to Grid"))) SnapCursorToGrid();
   }

   void DrawViewItems(Scene3DNode* scene)
   {
      const bool any = !sSel.empty();
      if (MenuParts::SubMenu(T("Viewpoint"), true))
      {
         if (MenuParts::Item(T("Top"), "7")) ViewAxis(2);
         if (MenuParts::Item(T("Bottom"), MODKEY "+7")) ViewAxis(3);
         if (MenuParts::Item(T("Front"), "1")) ViewAxis(4);
         if (MenuParts::Item(T("Back"), MODKEY "+1")) ViewAxis(5);
         if (MenuParts::Item(T("Right"), "3")) ViewAxis(0);
         if (MenuParts::Item(T("Left"), MODKEY "+3")) ViewAxis(1);
         MenuParts::EndMenu();
      }
      if (MenuParts::Item(T("Persp / Ortho"), "5"))
      {
         sOrtho = !sOrtho;
         sAutoOrtho = false;
      }
      // Only what applies right now: no greyed-out rows.
      if (any && MenuParts::Item(T("Frame selected"), "F")) FrameItems(scene, false);
      if ((any || !sLocal.empty()) && MenuParts::Item(T("Local view"), "/", !sLocal.empty())) ToggleLocal(scene);
      if (!sLocal.empty() && any && MenuParts::Item(T("Remove from local view"))) RemoveFromLocal();
      if ((any || sLockActive) && MenuParts::Item(T("Lock to active"), nullptr, sLockActive)) sLockActive = !sLockActive;
      if (MenuParts::Item(T("Adjust Last Operation"), nullptr, sSet->adjustLast)) sSet->adjustLast = !sSet->adjustLast;
      if (MenuParts::Item(T("Clipping region"), "Alt+B", sClipOn))
      {
         sClipArmed = !sClipOn;
         sClipOn = false;
      }
      MenuParts::Separator();
      if (MenuParts::SubMenu(T("Camera"), true))
      {
         const bool cam = scene->activeCamera != 0;
         if (MenuParts::Item(T("Align to view"), MODKEY "+Alt+0")) CameraToView(scene);
         if (cam && any && MenuParts::Item(T("Align to selected")))
         {
            float m[3];
            if (Item* c = scene->FindItem(scene->activeCamera))
               if (SelectionCenter(scene, m))
               {
                  PushUndoCheckpoint("Aim camera");
                  scene->AimAt(*c, m);
                  scene->Commit();
               }
         }
         if (sCameraView && MenuParts::Item(T("Zoom 1:1")))
         {
            sCamZoom = 1.0f;
            sCamPan = ImVec2(0, 0);
         }
         if (sCameraView && MenuParts::Item(T("Center"))) sCamPan = ImVec2(0, 0);
         MenuParts::EndMenu();
      }
      if (MenuParts::Item(T("Cursor + frame all"), "Shift+C"))
      {
         CursorToOrigin();
         FrameItems(scene, true);
      }
   }

   // Object > Aim at Surface (Blender's Interactive Light Track to Cursor): the selected lights and cameras turn to
   // look at the surface under the pointer while it moves; a click keeps it, Esc or right-click puts them back.
   struct AimState { bool on = false; std::vector<Item> before; } sAim;

   bool AimTargets(Scene3DNode* scene)
   {
      for (int id : sSel)
         if (const Item* it = scene->FindItem(id))
         {
            const Kind k = scene->ItemKind(*it);
            if (k == Kind::Camera || k == Kind::Light)
               return true;
         }
      return false;
   }

   void BeginAim(Scene3DNode* scene)
   {
      sAim = AimState();
      for (int id : sSel)
         if (const Item* it = scene->FindItem(id))
         {
            const Kind k = scene->ItemKind(*it);
            if (k == Kind::Camera || k == Kind::Light)
               sAim.before.push_back(*it);
         }
      sAim.on = !sAim.before.empty();
   }

   void DrawAimRing(ImDrawList* dl, const float p[3]);

   bool AimStep(ImDrawList* dl, Scene3DNode* scene, ImVec2 mouse, bool hovered)
   {
      auto restore = [&]() {
         for (const Item& was : sAim.before)
            if (Item* it = scene->FindItem(was.id))
               *it = was;
         scene->Commit();
         sAim.on = false;
      };
      if (Keymap::Cancel(false) || MenuParts::RightPressed())
      {
         restore();
         return true;
      }
      float o[3], d[3];
      MouseRay(mouse, o, d);
      Scene3DNode::SurfaceHit h;
      auto skip = [&](const Item& other) {
         if (!Shown(other))
            return true;
         for (const Item& was : sAim.before)
            if (was.id == other.id)
               return true;
         return false;
      };
      const bool got = hovered && scene->RaycastSurface(o, d, skip, false, h);
      if (got)
      {
         for (const Item& was : sAim.before)
            if (Item* it = scene->FindItem(was.id))
            {
               *it = was;
               scene->AimAt(*it, h.point);
            }
         scene->Commit();
         DrawAimRing(dl, h.point);
      }
      if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
      {
         if (!got)
         {
            restore();
            return true;
         }
         // The undo step holds the turn from before the aim.
         std::vector<Item> after;
         for (const Item& was : sAim.before)
            if (Item* it = scene->FindItem(was.id))
            {
               after.push_back(*it);
               *it = was;
            }
         scene->Commit();
         PushUndoCheckpoint("Aim at surface in 3D View");
         for (const Item& now : after)
            if (Item* it = scene->FindItem(now.id))
               *it = now;
         scene->Commit();
         sAim.on = false;
      }
      return true;
   }

   void DrawObjectItems(Scene3DNode* scene)
   {
      const bool any = !sSel.empty();
      if (MenuParts::Item(T("Repeat Last"), "Shift+R", false, any && sLast.have)) RepeatLast(scene);
      if (MenuParts::SubMenu(T("Repeat History"), any && !sHistory.empty()))
      {
         for (size_t i = sHistory.size(); i-- > 0;)
         {
            const LastOp& h = sHistory[i];
            ImGui::PushID((int)i);
            if (MenuParts::Item(h.mode == 'g' ? T("Move") : h.mode == 'r' ? T("Rotate") : T("Scale")))
               RepeatFromHistory(scene, i);
            ImGui::PopID();
         }
         MenuParts::EndMenu();
      }
      if (MenuParts::SubMenu(T("Snap"), true))
      {
         DrawSnapItems(scene);
         MenuParts::EndMenu();
      }
      if (MenuParts::SubMenu(T("Mirror"), any))
      {
         if (MenuParts::Item(T("X Global"))) MirrorSelected(scene, 0);
         if (MenuParts::Item(T("Y Global"))) MirrorSelected(scene, 1);
         if (MenuParts::Item(T("Z Global"))) MirrorSelected(scene, 2);
         MenuParts::EndMenu();
      }
      if (MenuParts::Item(T("Copy Transforms from Active"), MODKEY "+L", false, sSel.size() > 1)) CopyTransformsFromActive(scene);
      if (MenuParts::Item(T("Aim at Surface"), nullptr, false, AimTargets(scene))) BeginAim(scene);
      if (MenuParts::SubMenu(T("Clear"), any))
      {
         if (MenuParts::Item(T("Location"))) ClearTransform(scene, ClearWhat::Location);
         if (MenuParts::Item(T("Rotation"))) ClearTransform(scene, ClearWhat::Rotation);
         if (MenuParts::Item(T("Scale"))) ClearTransform(scene, ClearWhat::Scale);
         // Blender's Clear Origin: a follower sits on its target's origin (its offset in the target's space goes).
         if (MenuParts::Item(T("Origin"), nullptr, false, SelectionFollows(scene)))
         {
            PushUndoCheckpoint("Clear origin in 3D View");
            for (int id : sSel)
               if (Item* it = scene->FindItem(id))
                  if (it->follow != 0)
                     std::fill(it->fpos, it->fpos + 3, 0.0f);
            scene->Commit();
         }
         MenuParts::EndMenu();
      }
      if (MenuParts::SubMenu(T("Align"), sSel.size() > 1))
      {
         if (MenuParts::Item(T("X"))) AlignSelected(scene, 0);
         if (MenuParts::Item(T("Y"))) AlignSelected(scene, 1);
         if (MenuParts::Item(T("Z"))) AlignSelected(scene, 2);
         MenuParts::EndMenu();
      }
      if (MenuParts::Item(T("Follow Active"), MODKEY "+P", false, sSel.size() > 1)) FollowActive(scene, false);
      if (MenuParts::Item(T("Clear Follow"), "Alt+P", false, any && SelectionFollows(scene))) FollowActive(scene, true);
      // Cmd/Ctrl+Tab poses a rig and sculpts anything else, so the key shows on the row it runs.
      bool rigSelected = false;
      {
         Mat4 world;
         const Item* it = sSel.empty() ? nullptr : scene->FindItem(sSel.back());
         rigSelected = it != nullptr && PoseModel(*it, world) != nullptr;
      }
      if (MenuParts::Item(T("Pose Mode"), rigSelected ? "Ctrl+Tab" : nullptr, sPose.on, rigSelected || sPose.on)) TogglePose(scene);
      if (MenuParts::Item(T("Sculpt Mode"), rigSelected ? nullptr : "Ctrl+Tab", sSculpt.on, any || sSculpt.on)) ToggleSculpt(scene);
      if (MenuParts::Item(T("Edit Mode"), "Tab", sEdit.on, any || sEdit.on)) ToggleEdit(scene);
      if (MenuParts::SubMenu(T("Deform"), sEdit.on))
      {
         const struct { const char* name; const char* key; char op; } deforms[] = {
            { T("Shrink/Fatten"), "Alt+S", 'f' }, { T("To Sphere"), "Shift+Alt+S", 'o' }, { T("Push/Pull"), nullptr, 'p' },
            { T("Shear"), "Shift+Ctrl+Alt+S", 'h' }, { T("Bend"), "Shift+W", 'b' }, { T("Vertex Slide"), "Shift+V", 'v' } };
         for (const auto& d : deforms)
            if (MenuParts::Item(d.name, d.key))
               sEdit.queued = d.op;
         MenuParts::EndMenu();
      }
      if (MenuParts::SubMenu(T("Apply"), any))
      {
         const char* const names[5] = { T("Location"), T("Rotation"), T("Scale"), T("All Transforms"), T("Rotation & Scale") };
         for (int m = 0; m < 5; m++)
            if (MenuParts::Item(names[m]))
            {
               sPending.what = Pending::Bake;
               sPending.shade = m;
            }
         MenuParts::EndMenu();
      }
      if (MenuParts::SubMenu(T("Set Origin"), any))
      {
         const char* const names[3] = { T("Geometry to Origin"), T("Origin to Geometry"), T("Origin to 3D Cursor") };
         for (int m = 0; m < 3; m++)
            if (MenuParts::Item(names[m]))
            {
               sPending.what = Pending::Bake;
               sPending.shade = GeometryToOrigin + m;
            }
         MenuParts::EndMenu();
      }
      if (MenuParts::SubMenu(T("Shade"), any))
      {
         const char* const names[3] = { T("Shade Flat"), T("Shade Smooth"), T("Shade Smooth by Angle") };
         for (int m = 0; m < 3; m++)
            if (MenuParts::Item(names[m]))
            {
               sPending.what = Pending::Shade;
               sPending.shade = m;
            }
         MenuParts::EndMenu();
      }
      if (MenuParts::Item(T("Add IK to Bone"), "Shift+I", false, sPose.on && sPose.joint >= 0)) PoseIk(scene, false);
      if (MenuParts::Item(T("Clear IK"), "Alt+I", false, sPose.on)) PoseIk(scene, true);
      if (MenuParts::Item(T("Weight Paint"), "W", sPose.paint, PoseArmature(scene) != nullptr)) sPose.paint = !sPose.paint;
      if (MenuParts::Item(T("Clear Weight Paint"), nullptr, false, PoseArmature(scene) != nullptr && PoseArmature(scene)->HasPaint()))
      {
         PushUndoCheckpoint("Clear weight paint");
         PoseArmature(scene)->ClearPaint();
      }
      if (MenuParts::Item(T("Copy Transform"), nullptr, false, any)) CopyGlobalTransform(scene);
      const char* clip = ImGui::GetClipboardText();
      const bool hasTransform = clip != nullptr && strncmp(clip, "infinite-transform ", 19) == 0;
      if (MenuParts::Item(T("Paste Transform"), nullptr, false, any && hasTransform)) PasteGlobalTransform(scene);
      if (MenuParts::Item(T("Randomize Transform"), nullptr, false, any)) RandomizeTransform(scene);
      if (MenuParts::Item(T("Move to Mouse"), nullptr, false, any)) MoveToMouse(scene);
      MenuParts::Separator();
      if (MenuParts::Item(T("Copy Items"), nullptr, false, any)) CopyBuffer(scene);
      if (MenuParts::Item(T("Paste Items"), nullptr, false, !sBuffer.empty())) PasteBuffer(scene);
      MenuParts::Separator();
      if (MenuParts::Item(T("Show All in Renders"))) ShowAllInRenders(scene);
      if (MenuParts::Item(T("Render Only This Type"), nullptr, false, any)) IsolateTypeRender(scene);
      MenuParts::Separator();
      if (MenuParts::Item(T("Hide Selected"), "H", false, any)) HideSelected(scene);
      if (MenuParts::Item(T("Hide Unselected"), "Shift+H", false, any)) HideUnselected(scene);
   }

   void ToggleLocal(Scene3DNode* scene)
   {
      if (!sLocal.empty())
         sLocal.clear();
      else if (!sSel.empty())
      {
         sLocal = sSel;
         FrameItems(scene, false);
      }
   }

   void StartRename(const Item& it)
   {
      sSideOpen = true;
      sRename = it.id;
      sRenameFocus = true;
      snprintf(sRenameBuf, sizeof(sRenameBuf), "%s", ItemName(it).c_str());
   }

   void ToggleCamera(Scene3DNode* scene)
   {
      if (scene->activeCamera == 0)
         sPending.what = Pending::Camera;
      else if (sCameraView)
      {
         LeaveCamera(true);
         if (sPreCam.set)
         {
            sRoll = sPreCam.roll;
            GlideTo([] { WriteView(sPreCam.view); sOrtho = sPreCam.ortho; });
         }
      }
      else
         EnterCamera();
   }

   void CameraToView(Scene3DNode* scene)
   {
      Item* cam = scene->FindItem(scene->activeCamera);
      if (cam == nullptr)
      {
         sPending.what = Pending::Camera;
         return;
      }
      PushUndoCheckpoint("Move camera to view");
      scene->AlignToView(*cam, OrbitView());
      scene->Commit();
      EnterCamera();
   }

   void HideSelected(Scene3DNode* scene)
   {
      PushUndoCheckpoint("Hide in 3D View");
      for (int id : sSel)
         if (Item* it = scene->FindItem(id))
            it->visible = false;
      scene->Commit();
   }

   void HandleKeys(Scene3DNode* scene, ImVec2 mouse, bool hovered)
   {
      const ImGuiIO& io = ImGui::GetIO();
      // Tab is locked to the node keyboard owner whenever nothing else uses it; the 3D View asks as that owner.
      auto pressed = [](ImGuiKey k) { return k == ImGuiKey_Tab ? ImGui::IsKeyPressed(k, ImGuiInputFlags_None, kKbTabOwner) : ImGui::IsKeyPressed(k, false); };
      auto digit = [&](int i) { return pressed((ImGuiKey)(ImGuiKey_0 + i)) || pressed((ImGuiKey)(ImGuiKey_Keypad0 + i)); };
      if (sOp.mode != 0)
      {
         if (sOp.mode == 'r' && !sOp.gizmo && pressed(ImGuiKey_R))
         {
            sOp.track = !sOp.track;
            sOp.start = mouse;
            sOp.axis = -1;
         }
         for (int a = 0; a < 3; a++)
            if (pressed(a == 0 ? ImGuiKey_X : a == 1 ? ImGuiKey_Z : ImGuiKey_Y))
            {
               if (io.KeyShift && sOp.mode != 'r')
               {
                  sOp.plane = a;
                  sOp.axis = -1;
               }
               else
                  LockAxis(a);
            }
         if (gView3DPrefs.numericAdvanced)
         {
            // Input > Typed values are expressions: digits, operators, brackets and pi, read as typed.
            for (ImWchar c : io.InputQueueCharacters)
               if ((c >= '0' && c <= '9') || c == '.' || c == '+' || c == '-' || c == '*' || c == '/' || c == '(' || c == ')' ||
                   c == '^' || c == 'p' || c == 'i')
                  sOp.typed += (char)c;
         }
         else
         {
            for (int i = 0; i < 10; i++)
               if (digit(i))
                  sOp.typed += (char)('0' + i);
            if (pressed(ImGuiKey_Period) || pressed(ImGuiKey_KeypadDecimal))
               sOp.typed += '.';
            if ((pressed(ImGuiKey_Minus) || pressed(ImGuiKey_KeypadSubtract)) && sOp.typed.empty())
               sOp.typed = "-";
         }
         if (pressed(ImGuiKey_Backspace) && !sOp.typed.empty())
            sOp.typed.pop_back();
         if (sSet->proportional && (pressed(ImGuiKey_PageUp) || pressed(ImGuiKey_PageDown)))
            sSet->propSize = std::clamp(sSet->propSize * (pressed(ImGuiKey_PageUp) ? tok::view3d_keys_prop_size : 1.0f / tok::view3d_keys_ratio), tok::view3d_prop_size_lo, tok::view3d_prop_size_hi);
         ApplyOp(scene, mouse);
         if (pressed(ImGuiKey_Escape) || (!sOp.gizmo && MenuParts::RightPressed()))
            CancelOp(scene);
         else if (pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter) ||
                  (!sOp.gizmo && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) ||
                  (sOp.gizmo && !ImGui::IsMouseDown(ImGuiMouseButton_Left)))
            ConfirmOp(scene);
         return;
      }
      if (!hovered || io.WantTextInput)
         return;
      if (ImGui::IsMouseDown(ImGuiMouseButton_Right))
         return; // WASD belongs to the fly camera while the button is held
      const bool command = io.KeyCtrl || io.KeySuper;
      if (io.KeyShift && pressed(ImGuiKey_Space))
      {
         sToolKey = true;
         return;
      }
      if (sToolKey)
      {
         if (pressed(ImGuiKey_W)) sTool = 0;
         else if (pressed(ImGuiKey_G)) sTool = 1;
         else if (pressed(ImGuiKey_R)) sTool = 2;
         else if (pressed(ImGuiKey_S)) sTool = 3;
         if (pressed(ImGuiKey_W) || pressed(ImGuiKey_G) || pressed(ImGuiKey_R) || pressed(ImGuiKey_S) || pressed(ImGuiKey_Escape))
            sToolKey = false;
         if (!sToolKey)
            return;
      }
      if ((sZoomArmed || sClipArmed) && pressed(ImGuiKey_Escape))
         sZoomArmed = sClipArmed = false;
      if (pressed(ImGuiKey_F12))
      {
         if (command)
            StartRender(scene);
         else
            RenderStill(scene);
      }
      if (!sSel.empty() && io.KeyAlt && !command && (pressed(ImGuiKey_G) || pressed(ImGuiKey_R) || pressed(ImGuiKey_S)))
      {
         PushUndoCheckpoint("Clear transform");
         for (int id : sSel)
            if (Item* it = scene->FindItem(id))
            {
               if (pressed(ImGuiKey_G)) std::fill(it->pos, it->pos + 3, 0.0f);
               if (pressed(ImGuiKey_R)) std::fill(it->rot, it->rot + 3, 0.0f);
               if (pressed(ImGuiKey_S)) std::fill(it->scale, it->scale + 3, 1.0f);
            }
         scene->Commit();
      }
      if (io.KeyShift && !io.KeyAlt && !command && pressed(ImGuiKey_Z))
         sShading = sShading == Shading::Wire ? Shading::Solid : Shading::Wire;
      if (io.KeyAlt && !command && !io.KeyShift && pressed(ImGuiKey_Z))
         sSet->xray = !sSet->xray;
      if (io.KeyAlt && io.KeyShift && !command && pressed(ImGuiKey_Z))
         sOverlays = !sOverlays;
      if (io.KeyShift && !command && pressed(ImGuiKey_C))
      {
         if (sSet->cursor[0] != 0.0f || sSet->cursor[1] != 0.0f || sSet->cursor[2] != 0.0f)
         {
            PushUndoCheckpoint("Move 3D cursor");
            std::fill(sSet->cursor, sSet->cursor + 3, 0.0f);
         }
         FrameItems(scene, true);
      }
      if (io.KeyShift && !command && pressed(ImGuiKey_B))
         sZoomArmed = true;
      if (Keymap::Pressed(Keymap::Act::V3ClipRegion))
      {
         // Blender's Clipping Region: Alt+B and a box; Alt+B again shows everything.
         sClipArmed = !sClipOn;
         sClipOn = false;
      }
      if (io.KeyCtrl && !io.KeySuper && !io.KeyShift && pressed(ImGuiKey_Tab))   // Ctrl on every OS: Cmd+Tab is the macOS app switcher
      {
         // A rig poses; anything else sculpts.
         Mat4 world;
         const Item* it = sSel.empty() ? nullptr : scene->FindItem(sSel.back());
         if (it != nullptr && PoseModel(*it, world) != nullptr)
            TogglePose(scene);
         else
            ToggleSculpt(scene);
      }
      if (!io.KeyShift && !command && !io.KeyAlt && pressed(ImGuiKey_Tab))
         ToggleEdit(scene);
      if (io.KeyShift && !command && pressed(ImGuiKey_Tab))
      {
         PushUndoCheckpoint("Snap in 3D View");
         sSet->snap = !sSet->snap;
      }
      if (io.KeyShift && !command && pressed(ImGuiKey_H))
      {
         PushUndoCheckpoint("Hide in 3D View");
         for (Item& it : scene->Items())
            if (!Selected(it.id))
               it.visible = false;
         scene->Commit();
      }
      if (command && io.KeyShift && pressed(ImGuiKey_F))
      {
         ViewDockToggleFill(3);
         return;
      }
      if (Keymap::Pressed(Keymap::Act::V3FullArea))
      {
         // Blender's Toggle Fullscreen Area: Fill, and only the view itself.
         sBare = !sBare;
         if (sBare != (gView3DDock == 4))
            ViewDockToggleFill(3);
         return;
      }
      if (!command && !io.KeyShift && !io.KeyAlt && gView3DDock == 4 && pressed(ImGuiKey_Escape))
      {
         ViewDockToggleFill(3);   // Esc with no tool busy leaves Fill
         sBare = false;
      }
      if (command && pressed(ImGuiKey_GraveAccent))
         sOverlays = !sOverlays;
      if (command && pressed(ImGuiKey_G))
         GroupSelected(scene, !(io.KeyShift || io.KeyAlt));
      if (command && !io.KeyAlt && !io.KeyShift && pressed(ImGuiKey_C))
         sCopiedScene = scene->SceneText();
      if (command && !io.KeyAlt && !io.KeyShift && pressed(ImGuiKey_V) && !sCopiedScene.empty())
         sPending.what = Pending::PasteScene;
      if (command && !io.KeyAlt && !io.KeyShift && pressed(ImGuiKey_D))
         sPending.what = Pending::DuplicateScene;
      if (command && !io.KeyAlt && digit(0))
         if (sSel.size() == 1)
            if (Item* it = scene->FindItem(sSel[0]))
               if (scene->ItemKind(*it) == Kind::Camera)
               {
                  PushUndoCheckpoint("Set 3D View camera");
                  scene->activeCamera = it->id;
                  scene->Commit();
                  EnterCamera();
               }
      if (command && io.KeyAlt && digit(0))
         CameraToView(scene);
      else if (command && !io.KeyAlt)
      {
         if (digit(1)) ViewAxis(5);
         else if (digit(3)) ViewAxis(1);   // ui-audit-ok: key (numpad view key)
         else if (digit(7)) ViewAxis(3);   // ui-audit-ok: key (numpad view key)
      }
      const bool plain = !command && !io.KeyAlt;
      if (plain && !io.KeyShift)
      {
         if (pressed(ImGuiKey_G)) BeginOp('g', scene, mouse);
         else if (pressed(ImGuiKey_R)) BeginOp('r', scene, mouse);
         else if (pressed(ImGuiKey_S)) BeginOp('s', scene, mouse);
         else if (pressed(ImGuiKey_N)) sSideOpen = !sSideOpen;
         else if (pressed(ImGuiKey_F) || pressed(ImGuiKey_KeypadDecimal)) FrameItems(scene, sSel.empty());
         else if (pressed(ImGuiKey_Period)) sOpenPivot = true;
         else if (pressed(ImGuiKey_Comma)) sOpenOrient = true;
         else if (pressed(ImGuiKey_Slash) || pressed(ImGuiKey_KeypadDivide)) ToggleLocal(scene);
         else if (pressed(ImGuiKey_F2))
         {
            if (const Item* it = sSel.empty() ? nullptr : scene->FindItem(sSel.back()))
               StartRename(*it);
         }
         else if (pressed(ImGuiKey_Home))
         {
            if (sCameraView && !sLockCam)
            {
               sCamZoom = 1.0f;
               sCamPan = ImVec2(0, 0);
            }
            else
               FrameItems(scene, true);
         }
         else if (pressed(ImGuiKey_Z)) sShading = (Shading)(((int)sShading + 1) % 3);
         else if (digit(0)) ToggleCamera(scene);
         else if (digit(1)) ViewAxis(4);
         else if (digit(3)) ViewAxis(0);   // ui-audit-ok: key (numpad view key)
         else if (digit(7)) ViewAxis(2);   // ui-audit-ok: key (numpad view key)
         else if (digit(5))   // ui-audit-ok: key (numpad view key)
         {
            sOrtho = !sOrtho;
            sAutoOrtho = false;
         }
         else if (digit(9))   // ui-audit-ok: key (numpad view key)
            GlideTo([&] { OrbitBy(scene, kPi, 0.0f); });
         else if (digit(2) || digit(8))   // ui-audit-ok: key (numpad view key)
            GlideTo([&] { OrbitBy(scene, 0.0f, digit(8) ? RotStep() : -RotStep()); });   // ui-audit-ok: key (numpad view key)
         else if (digit(4) || digit(6))   // ui-audit-ok: key (numpad view key)
            GlideTo([&] { OrbitBy(scene, digit(6) ? RotStep() : -RotStep(), 0.0f); });   // ui-audit-ok: key (numpad view key)
         else if (pressed(ImGuiKey_A))
         {
            sSel.clear();
            for (const Item& it : scene->Items())
               if (Pickable(scene, it))
                  sSel.push_back(it.id);
         }
         else if (pressed(ImGuiKey_O) && !io.KeyShift)
         {
            PushUndoCheckpoint("Proportional editing in 3D View");
            sSet->proportional = !sSet->proportional;
         }
         else if (pressed(ImGuiKey_H))
            HideSelected(scene);
         else if (pressed(ImGuiKey_X) || pressed(ImGuiKey_Delete) || pressed(ImGuiKey_Backspace))
            DeleteSelected(scene);
         else if (pressed(ImGuiKey_KeypadAdd) || pressed(ImGuiKey_Equal))
            Zoom(0.85f);
         else if (pressed(ImGuiKey_KeypadSubtract) || pressed(ImGuiKey_Minus))
            Zoom(1.0f / 0.85f);
      }
      if (plain && io.KeyShift && (pressed(ImGuiKey_Keypad4) || pressed(ImGuiKey_Keypad6)))
      {
         LeaveCamera();
         sRoll += pressed(ImGuiKey_Keypad6) ? RotStep() : -RotStep();
         sViewName = -1;
      }
      if (io.KeyAlt && pressed(ImGuiKey_A))
         sSel.clear();
      if (command && !io.KeyShift && !io.KeyAlt && pressed(ImGuiKey_I))
         SelectInvert(scene);
      if (Keymap::Pressed(Keymap::Act::V3SelectMore) || Keymap::Pressed(Keymap::Act::V3SelectMorePad))
         SelectMore(scene);
      if (Keymap::Pressed(Keymap::Act::V3SelectLess) || Keymap::Pressed(Keymap::Act::V3SelectLessPad))
         SelectLess(scene);
      if (Keymap::Pressed(Keymap::Act::V3SelectParent) || Keymap::Pressed(Keymap::Act::V3SelectChild))
         SelectHierarchy(scene, Keymap::KeyPressed(Keymap::Act::V3SelectParent), io.KeyShift);
      {
         // Frame stepping (Blender's Left / Right and its time jump on Down / Up), at the render frame rate.
         const double fps = sSet->fps > 0.0f ? (double)sSet->fps : 30.0;
         double step = 0.0;
         if (Keymap::Pressed(Keymap::Act::V3FramePrev, true) || Keymap::Pressed(Keymap::Act::V3FrameNext, true))
            step = (Keymap::KeyPressed(Keymap::Act::V3FrameNext, true) ? 1.0 : -1.0) / fps;
         if (Keymap::Pressed(Keymap::Act::V3JumpBack, true) || Keymap::Pressed(Keymap::Act::V3JumpForward, true))
            step = (Keymap::KeyPressed(Keymap::Act::V3JumpForward, true) ? 1.0 : -1.0) * (double)sSet->jumpDelta / (sSet->jumpUnit == 0 ? fps : 1.0);
         if (step != 0.0)
         {
            const double at = std::round(Transport::Instance().Seconds() * fps) / fps;
            Transport::Instance().Seek(std::max(0.0, at + step));
         }
      }
      if (io.KeyAlt && pressed(ImGuiKey_H))
      {
         PushUndoCheckpoint("Show in 3D View");
         for (Item& it : scene->Items())
            it.visible = true;
         scene->Commit();
      }
      if (io.KeyShift && !command && pressed(ImGuiKey_R))
         RepeatLast(scene);
      if (command && !io.KeyShift && !io.KeyAlt && pressed(ImGuiKey_L))
         CopyTransformsFromActive(scene);
      if (command && !io.KeyShift && !io.KeyAlt && pressed(ImGuiKey_P))
         FollowActive(scene, false);
      if (io.KeyAlt && !command && !io.KeyShift && pressed(ImGuiKey_P))
         FollowActive(scene, true);
      if (io.KeyShift && !command && !io.KeyAlt && pressed(ImGuiKey_D))
         QueueDuplicate(true, false);
      if (Keymap::Pressed(Keymap::Act::V3DuplicateLinked))
         QueueDuplicate(true, true);
      if (io.KeyShift && !command && pressed(ImGuiKey_A))
         sOpenAdd = true;
   }

   enum class WheelUse { Orbit, Pan, Zoom };
   struct WheelNav { WheelUse use; float dx, dy; };

   // What one frame of wheel / two-finger scroll asks of the camera. Scroll orbits, Ctrl or Cmd zooms (everywhere but
   // macOS the wheel zooms, as a mouse wheel does). Shift does nothing here: Shift + two-finger pan was removed as
   // annoying (Shift + middle drag still pans). macOS turns Shift + vertical scroll into a horizontal one before GLFW sees
   // it (imgui.h, MouseWheelRequestAxisSwap), so a Shift scroll with no vertical part is that swap, and is turned back.
   WheelNav ClassifyWheel(float wheelH, float wheel, bool shift, bool ctrl, bool super_)
   {
#ifdef __APPLE__
      const bool zoom = ctrl || super_;
      if (shift && wheel == 0.0f)
         std::swap(wheelH, wheel);
#else
      const bool zoom = true;
      (void)ctrl; (void)super_; (void)shift;
#endif
      if (zoom)
         return { WheelUse::Zoom, wheelH, wheel };
      return { WheelUse::Orbit, wheelH, wheel };
   }

   // For the self-test: what the last drawn viewport saw.
   struct NavProbe { bool hovered = false; ImGuiID active = 0; float scrollY = 0.0f; ImVec2 mid = ImVec2(0, 0); int frame = -1; } sNavProbe;
   // Self-test read-out of where the Properties panel and the Adjust Last card were drawn, last frame.
   float sAdjustH = 0.0f;   // the Adjust Last card's height at the viewport's foot, last frame (0: not shown)
   struct LayoutProbe { ImVec2 sideMn = ImVec2(0, 0), sideMx = ImVec2(0, 0); int sideFrame = -1, adjustFrame = -1; } sLayoutProbe;

   int Pick(Scene3DNode* scene, ImVec2 mouse, bool cycle = false);
   ImVec2 sZoomDragStart(0, 0);
   float sZoomDragDist = 1.0f, sFallSpeed = 0.0f;
   constexpr float kZoomPerPixel = params::view3d::zoom_per_pixel, kZoomContinueRate = params::view3d::zoom_continue_rate,
                   kDollyPerPixel = 1.0f, kGravity = params::view3d::gravity;

   // Input > Depth navigate: where the mouse ray first meets the item under it (its point, or its box).
   bool DepthUnderMouse(Scene3DNode* scene, ImVec2 mouse, float out[3])
   {
      const int id = Pick(scene, mouse, false);
      const Item* it = id != 0 ? scene->FindItem(id) : nullptr;
      if (it == nullptr || !it->surfacePick)
         return false;
      if (scene->ItemPoint(*it, out))
         return true;
      float lo[3], hi[3], o[3], d[3];
      if (!scene->ItemBounds(it->id, lo, hi))
         return false;
      MouseRay(mouse, o, d);
      float near = -1e30f, far = 1e30f;
      for (int k = 0; k < 3; k++)
      {
         if (std::abs(d[k]) < 1e-6f)
         {
            if (o[k] < lo[k] || o[k] > hi[k])
               return false;
            continue;
         }
         float t0 = (lo[k] - o[k]) / d[k], t1 = (hi[k] - o[k]) / d[k];
         if (t0 > t1)
            std::swap(t0, t1);
         near = std::max(near, t0);
         far = std::min(far, t1);
      }
      if (near > far || far < 0.0f)
         return false;
      const float t = std::max(0.0f, near);
      for (int k = 0; k < 3; k++)
         out[k] = o[k] + d[k] * t;
      return true;
   }

   void HandleNavigation(Scene3DNode* scene, bool hovered)
   {
      const ImGuiIO& io = ImGui::GetIO();
      const bool orbitDrag = ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f) ||
                             (io.KeyAlt && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) || sNavDrag;
      const bool navStart = hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) || (io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)));
      if (navStart)
      {
         sDepthPivotOn = gView3DPrefs.depthNavigate && DepthUnderMouse(scene, io.MousePos, sDepthPivot);
         sZoomDragStart = io.MousePos;
         sZoomDragDist = sDist;
      }
      if (!orbitDrag && !ImGui::IsMouseDown(ImGuiMouseButton_Middle))
         sDepthPivotOn = false;
      const bool middle = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
      if ((hovered || sNavDrag) && orbitDrag && middle && io.KeyCtrl)
      {
         // Ctrl + middle drag zooms (Blender's Zoom method and axis); Shift + Ctrl dollies the pivot along the view.
         const float along = gView3DPrefs.zoomAxis == 0 ? io.MouseDelta.y : io.MouseDelta.x;
         const float sign = gView3DPrefs.invertZoom ? -1.0f : 1.0f;
         if (io.KeyShift)
         {
            if (along != 0.0f)
            {
               Orbited();
               const float u = UnitAt(sTarget);
               for (int k = 0; k < 3; k++)
                  sTarget[k] += sCam.fwd[k] * -along * sign * u * kDollyPerPixel;
            }
         }
         else if (gView3DPrefs.zoomMethod == 1)
         {
            if (along != 0.0f)
               Zoom(std::exp(along * sign * kZoomPerPixel));
         }
         else if (gView3DPrefs.zoomMethod == 0)
         {
            // Continue: the farther from where the drag began, the faster it keeps zooming.
            const float rate = io.DeltaTime * kZoomContinueRate;
            const float off = gView3DPrefs.zoomAxis == 0 ? io.MousePos.y - sZoomDragStart.y : io.MousePos.x - sZoomDragStart.x;
            if (off != 0.0f)
               Zoom(std::exp(off * sign * kZoomPerPixel * rate));
         }
         else
         {
            // Scale: the distance from the view's centre, against where the drag began, scales the view.
            const ImVec2 mid((sCam.mn.x + sCam.mx.x) * 0.5f, (sCam.mn.y + sCam.mx.y) * 0.5f);
            const float d0 = std::max(1.0f, std::hypot(sZoomDragStart.x - mid.x, sZoomDragStart.y - mid.y));
            const float d1 = std::max(1.0f, std::hypot(io.MousePos.x - mid.x, io.MousePos.y - mid.y));
            const float want = sZoomDragDist * (gView3DPrefs.invertZoom ? d1 / d0 : d0 / d1);
            if (std::abs(want - sDist) > 1e-5f)
               Zoom(want / std::max(1e-5f, sDist));
         }
      }
      else if ((hovered || sNavDrag) && orbitDrag && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f))
      {
         const float ax = io.MouseDelta.x * kOrbitPerPixel * gView3DPrefs.orbitSens, ay = io.MouseDelta.y * kOrbitPerPixel * gView3DPrefs.orbitSens;
         if (io.KeyShift || sSet->lockRotation)
            Pan(io.MouseDelta.x, io.MouseDelta.y);   // a locked view pans where it would turn
         else if (gView3DPrefs.rotateMethod == 1)
            TrackballBy(scene, ax, ay);
         else
            OrbitBy(scene, ax, ay);
      }
      if (gView3DPrefs.continuousGrab && (hovered || sNavDrag) && orbitDrag)
      {
         // The pointer wraps at the view's edge so a drag can go on turning.
         const float mx0 = sCam.mn.x, mx1 = sCam.mx.x, my0 = sCam.mn.y, my1 = sCam.mx.y;
         ImVec2 p = io.MousePos;
         const float w = mx1 - mx0, h = my1 - my0;
         if (w > tok::view3d_navigation_limit && h > tok::view3d_navigation_limit)
         {
            if (p.x < mx0 + 2.0f) p.x += w - tok::space_1; else if (p.x > mx1 - 2.0f) p.x -= w - tok::space_1;
            if (p.y < my0 + 2.0f) p.y += h - tok::space_1; else if (p.y > my1 - 2.0f) p.y -= h - tok::space_1;
            if (p.x != io.MousePos.x || p.y != io.MousePos.y)
            {
               ImGuiIO& wio = ImGui::GetIO();
               wio.WantSetMousePos = true;
               wio.MousePos = p;
               wio.MousePosPrev = p;
            }
         }
      }
      if (hovered && sOp.mode != 0 && sSet->proportional && io.MouseWheel != 0.0f)
         sSet->propSize = std::clamp(sSet->propSize * std::pow(tok::view3d_navigation_prop_size, -io.MouseWheel), tok::view3d_prop_size_lo, tok::view3d_prop_size_hi);
      else if (hovered && (io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f))
      {
         const WheelNav nav = ClassifyWheel(io.MouseWheelH, io.MouseWheel, io.KeyShift, io.KeyCtrl, io.KeySuper);
         if (nav.use == WheelUse::Zoom)
            Zoom(std::pow(1.0f / 1.2f, gView3DPrefs.invertZoom ? -nav.dy : nav.dy), &io.MousePos);   // a wheel notch is 1.2x
         else
         {
            // Input > Natural trackpad scrolling off turns the fingers' direction round.
            const float dir = gView3DPrefs.naturalScroll ? 1.0f : -1.0f;
            if (nav.use == WheelUse::Pan || sSet->lockRotation)
               Pan(dir * nav.dx * tok::view3d_navigation_ratio, dir * nav.dy * tok::view3d_navigation_ratio);   // GLFW hands a trackpad over as pixels / 10: the scene follows the fingers 1:1
            else if (gView3DPrefs.rotateMethod == 1)
               TrackballBy(scene, dir * nav.dx * tok::view3d_navigation_ratio * kOrbitPerPixel, dir * nav.dy * tok::view3d_navigation_ratio * kOrbitPerPixel);
            else
               OrbitBy(scene, dir * nav.dx * tok::view3d_navigation_ratio * kOrbitPerPixel, dir * nav.dy * tok::view3d_navigation_ratio * kOrbitPerPixel);
         }
      }
      // GLFW never forwards a trackpad pinch, so it comes from the platform, not the wheel.
      const double pinch = hovered ? TrackpadPinchThisFrame() : 0.0;
      if (std::abs(pinch) > 0.0005)
         Zoom((float)(1.0 / (1.0 + pinch)), &io.MousePos);
      if (hovered && ImGui::IsMouseDown(ImGuiMouseButton_Right) && sOp.mode == 0)
      {
         // Fly: the eye stays put under the look, WASD/QE walk it.
         float eye[3];
         EyeFromOrbit(eye);
         if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)
         {
            Orbited();
            EyeFromOrbit(eye);
            sAz += io.MouseDelta.x * tok::view3d_az_ratio;
            sEl = std::clamp(sEl + io.MouseDelta.y * tok::view3d_el_v, -1.5697f, 1.5697f);
            float next[3];
            EyeFromOrbit(next);
            for (int k = 0; k < 3; k++)
               sTarget[k] += eye[k] - next[k];
         }
         const float speed = sDist * io.DeltaTime * gView3DPrefs.walkSpeed * (io.KeyShift ? 2.5f : 1.0f);  // ui-audit-ok: key (shift speeds navigation)
         const float f = (ImGui::IsKeyDown(ImGuiKey_W) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(ImGuiKey_S) ? 1.0f : 0.0f);
         const float r = (ImGui::IsKeyDown(ImGuiKey_D) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(ImGuiKey_A) ? 1.0f : 0.0f);
         const float u = (ImGui::IsKeyDown(ImGuiKey_E) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(ImGuiKey_Q) ? 1.0f : 0.0f);
         if (f != 0.0f || r != 0.0f || u != 0.0f)
         {
            Orbited();
            float fwd[3] = { sCam.fwd[0], sCam.fwd[1], sCam.fwd[2] }, rgt[3] = { sCam.right[0], sCam.right[1], sCam.right[2] };
            if (gView3DPrefs.walkGravity)
            {
               // Walking: forward and sideways stay level; Q / E do nothing while gravity holds the eye down.
               fwd[1] = rgt[1] = 0.0f;
               Normalize(fwd);
               Normalize(rgt);
            }
            for (int k = 0; k < 3; k++)
               sTarget[k] += (fwd[k] * f + rgt[k] * r + (gView3DPrefs.walkGravity ? 0.0f : sCam.up[k] * u)) * speed;
         }
         if (gView3DPrefs.walkGravity)
         {
            // Gravity (Blender's Walk navigation): the eye falls at 9.8 m/s^2 to the floor plus the eye height.
            EyeFromOrbit(eye);
            sFallSpeed += kGravity * io.DeltaTime;
            float y = eye[1] - sFallSpeed * io.DeltaTime;
            if (y <= gView3DPrefs.walkHeight)
            {
               y = gView3DPrefs.walkHeight;
               sFallSpeed = 0.0f;
            }
            if (y != eye[1])
            {
               Orbited();
               sTarget[1] += y - eye[1];
            }
         }
      }
      else
         sFallSpeed = 0.0f;
   }

   float SegDist(ImVec2 p, ImVec2 a, ImVec2 b)
   {
      const float vx = b.x - a.x, vy = b.y - a.y;
      const float t = std::clamp(((p.x - a.x) * vx + (p.y - a.y) * vy) / std::max(1.0f, vx * vx + vy * vy), 0.0f, 1.0f);
      return std::hypot(p.x - a.x - vx * t, p.y - a.y - vy * t);
   }

   // A world line, cut at the near plane so a point behind the eye can't fling it.
   void Line3D(ImDrawList* dl, const float a[3], const float b[3], ImU32 col, float thick = 1.0f)
   {
      const float* m = sCam.viewProj.m;
      const float wa = m[3] * a[0] + m[7] * a[1] + m[11] * a[2] + m[15];
      const float wb = m[3] * b[0] + m[7] * b[1] + m[11] * b[2] + m[15];
      const float eps = tok::view3d_eps;
      if (wa < eps && wb < eps)
         return;
      float p[3], q[3];
      std::copy(a, a + 3, p);
      std::copy(b, b + 3, q);
      const float t = (eps - wa) / (wb - wa);
      for (int k = 0; k < 3; k++)
      {
         if (wa < eps)
            p[k] = a[k] + (b[k] - a[k]) * t;
         else if (wb < eps)
            q[k] = a[k] + (b[k] - a[k]) * t;
      }
      ImVec2 s0, s1;
      if (Project(p, s0) && Project(q, s1))
         // ui-content-begin: 3D viewport: the measure overlay
         dl->AddLine(s0, s1, col, thick);
         // ui-content-end
   }

   // Motion paths (Blender's Object > Motion Paths): where each selected item stood on every frame the transport
   // passed through. An item's motion comes from modulation, automation and its source node, which only the live
   // graph can evaluate, so the path is recorded as the frames go by rather than computed ahead.
   struct MotionTrail { std::map<int, std::array<float, 3>> at; };
   std::map<int, MotionTrail> sTrails;

   // ui-content-begin: 3D viewport: motion paths and the aim target ring drawn in the scene
   void DrawAimRing(ImDrawList* dl, const float p[3])
   {
      ImVec2 at;
      if (Project(p, at))
         dl->AddCircle(at, tok::view3d_handles_sm, Hex(kWire), 0, tok::view3d_aim_ring_w);
   }

   void DrawMotionPath(ImDrawList* dl, Scene3DNode* scene, const Item& it, bool active)
   {
      const float fps = std::max(1.0f, sSet->fps);
      const int now = (int)std::lround(Transport::Instance().Seconds() * fps);
      MotionTrail& trail = sTrails[it.id];
      float c[3];
      scene->ItemCenter(it, c);
      if (trail.at.size() < (size_t)params::view3d::motion_trail_cap || trail.at.count(now) != 0)
         trail.at[now] = { c[0], c[1], c[2] };
      const ImU32 line = Hex(active ? kActive : kSelected, tok::view3d_wire_alpha_lg);
      const std::array<float, 3>* prev = nullptr;
      int prevFrame = 0;
      for (const auto& [frame, p] : trail.at)
      {
         // A gap (a seek) breaks the line; a frame or two skipped while drawing does not.
         if (prev != nullptr && frame - prevFrame <= 2)
            Line3D(dl, prev->data(), p.data(), line);
         ImVec2 s;
         if (Project(p.data(), s))
            dl->AddCircleFilled(s, frame == now ? tok::view3d_path_dot_now_r : tok::view3d_path_dot_r, line);
         prev = &p;
         prevFrame = frame;
      }
   }
   // ui-content-end

   // Cut at the near plane like any line, so a box the eye stands in still draws.
   void DrawBox(ImDrawList* dl, const float lo[3], const float hi[3], ImU32 col)
   {
      for (int i = 0; i < 8; i++)
         for (int bit : { 1, 2, 4 })
            if ((i & bit) == 0)
            {
               const int j = i | bit;
               const float p[3] = { (i & 1) ? hi[0] : lo[0], (i & 2) ? hi[1] : lo[1], (i & 4) ? hi[2] : lo[2] };
               const float q[3] = { (j & 1) ? hi[0] : lo[0], (j & 2) ? hi[1] : lo[1], (j & 4) ? hi[2] : lo[2] };
               Line3D(dl, p, q, col, 1.5f);
            }
   }

   // Axis-aligned ellipse in the plane spanned by axes a and b, around centre c with half extents h.
   void DrawEllipse3D(ImDrawList* dl, const float c[3], const float h[3], int a, int b, ImU32 col, float fixed = 0.0f, int n = 32)
   {
      float prev[3] = {};
      for (int i = 0; i <= n; i++)
      {
         const float t = (float)i / n * 2.0f * kPi;
         float q[3] = { c[0], c[1], c[2] };
         const int o = tok::view3d_o_gap - a - b;
         q[o] += fixed;
         q[a] += std::cos(t) * h[a];
         q[b] += std::sin(t) * h[b];
         if (i > 0)
            Line3D(dl, prev, q, col, 1.0f);
         std::copy(q, q + 3, prev);
      }
   }

   // Per-object viewport display: bounds shape, name and axes (Object > Viewport Display).
   // Units: what a scene unit reads as in the Location row. None shows the bare number.
   float LengthFactor()
   {
      const Scene3DNode::Settings& u = *sSet;
      if (u.unitSystem == 0)
         return 1.0f;
      static const float kMetric[4] = { 1.0f, 100.0f, 1000.0f, 0.001f };
      static const float kImperial[3] = { 3.28084f, 39.3701f, 1.09361f };
      const float f = u.unitSystem == 1 ? kMetric[std::clamp(u.lengthUnit, 0, 3)] : kImperial[std::clamp(u.lengthUnit, 0, 2)];
      return f * u.unitScale;
   }

   const char* LengthFormat()
   {
      const Scene3DNode::Settings& u = *sSet;
      static const char* kMetric[4] = { "%.2f m", "%.2f cm", "%.2f mm", "%.4f km" };
      static const char* kImperial[3] = { "%.2f ft", "%.2f in", "%.2f yd" };
      if (u.unitSystem == 0)
         return "%.2f";
      return u.unitSystem == 1 ? kMetric[std::clamp(u.lengthUnit, 0, 3)] : kImperial[std::clamp(u.lengthUnit, 0, 2)];
   }

   // Units > Separate units: a scene length split over two units, "1 m 20.0 cm" or "5 ft 3.0 in" (Blender's
   // use_separate). It is display text only: a typed value still reads in the Length unit.
   std::string SeparateUnits(float sceneLen)
   {
      const Scene3DNode::Settings& u = *sSet;
      const float metres = sceneLen * u.unitScale;
      const std::string sign = metres < 0.0f ? "-" : "";
      const double a = std::abs((double)metres);
      using UiFmt::detail::Num;
      if (u.unitSystem == 2)
      {
         const double inches = a * params::view3d::inches_per_metre;
         const double feet = std::floor(inches / params::view3d::inches_per_foot);
         if (feet < 1.0)
            return sign + Num(inches, 1, " in").c;
         return sign + Num(feet, 0, " ft ").c + Num(inches - feet * params::view3d::inches_per_foot, 1, " in").c;
      }
      static const double kSize[4] = { 1000.0, 1.0, 0.01, 0.001 };
      static const char* kName[4] = { " km ", " m ", " cm ", " mm" };
      int big = 3;
      for (int i = 0; i < 3; i++)
         if (a >= kSize[i])
         {
            big = i;
            break;
         }
      if (big == 3)
         return sign + Num(a / kSize[3], 2, kName[3]).c;
      const double whole = std::floor(a / kSize[big]);
      std::string tail = Num((a - whole * kSize[big]) / kSize[big + 1], 1, kName[big + 1]).c;
      while (!tail.empty() && tail.back() == ' ')
         tail.pop_back();
      return sign + Num(whole, 0, kName[big]).c + tail;
   }

   void DashedLine(ImDrawList* dl, ImVec2 p, ImVec2 q, ImU32 col)
   {
      const float len = std::hypot(q.x - p.x, q.y - p.y), step = 4.0f;
      for (float t = 0.0f; t < len; t += step * 2.0f)
      {
         const float e = std::min(len, t + step);
         // ui-content-begin: 3D viewport: the guides drawn over the scene
         dl->AddLine(ImVec2(p.x + (q.x - p.x) * t / len, p.y + (q.y - p.y) * t / len),
                     ImVec2(p.x + (q.x - p.x) * e / len, p.y + (q.y - p.y) * e / len), col);
         // ui-content-end
      }
   }

   void TransformBy(const Mat4& t, const float p[3], float out[3]);

   // Text placed in the view: item names, an Arrows empty's letters.
   void ViewLabel(ImDrawList* dl, ImVec2 at, ImU32 col, const char* text) { Surface::Text(dl, at, col, text); }

   // An Empty's shape at its placement (its scale included), Blender's Display As and Size.
   void DrawEmpty(ImDrawList* dl, const Item& it, ImU32 col)
   {
      const Mat4 place = Scene3DNode::Placement(it);
      const float s = it.emptySize;
      auto seg = [&](float ax, float ay, float az, float bx, float by, float bz)
      {
         const float a[3] = { ax * s, ay * s, az * s }, b[3] = { bx * s, by * s, bz * s };
         float wa[3], wb[3];
         TransformBy(place, a, wa);
         TransformBy(place, b, wb);
         Line3D(dl, wa, wb, col, 1.0f);
      };
      auto ring = [&](int a, int b, float lift, float r)
      {
         const int n = 32;
         for (int i = 0; i < n; i++)
         {
            float p[3] = { 0, 0, 0 }, q[3] = { 0, 0, 0 };
            const float t0 = 6.2831853f * (float)i / n, t1 = 6.2831853f * (float)(i + 1) / n;
            p[a] = std::cos(t0) * r; p[b] = std::sin(t0) * r;
            q[a] = std::cos(t1) * r; q[b] = std::sin(t1) * r;
            int up = 0;
            while (up == a || up == b)
               up++;
            p[up] = q[up] = lift;
            seg(p[0], p[1], p[2], q[0], q[1], q[2]);
         }
      };
      switch (it.emptyShape)
      {
      case 1:   // arrows, with their letters
         for (int a = 0; a < 3; a++)
         {
            float e[3] = { 0, 0, 0 };
            e[a] = 1.0f;
            seg(0, 0, 0, e[0], e[1], e[2]);
            const float tip[3] = { e[0] * s * 1.1f, e[1] * s * 1.1f, e[2] * s * 1.1f };
            float w[3];
            ImVec2 sp;
            TransformBy(place, tip, w);
            if (Project(w, sp))
               ViewLabel(dl, sp, col, kArrowLetters[a]);   // Blender's letters: the view is Z up
         }
         break;
      case 2:   // single arrow, up
         seg(0, 0, 0, 0, 1, 0);
         seg(0, 1, 0, 0.08f, 0.85f, 0);
         seg(0, 1, 0, -0.08f, 0.85f, 0);
         seg(0, 1, 0, 0, 0.85f, 0.08f);
         seg(0, 1, 0, 0, 0.85f, -0.08f);
         break;
      case 3:   // circle, flat on the ground plane
         ring(0, 2, 0.0f, 1.0f);
         break;
      case 4:   // cube
         for (int k = 0; k < 4; k++)
         {
            const float x = (k & 1) ? 1.0f : -1.0f, z = (k & 2) ? 1.0f : -1.0f;
            seg(x, -1, z, x, 1, z);
            seg(-1, (k & 1) ? 1.0f : -1.0f, z, 1, (k & 1) ? 1.0f : -1.0f, z);
            seg(x, (k & 2) ? 1.0f : -1.0f, -1, x, (k & 2) ? 1.0f : -1.0f, 1);
         }
         break;
      case 5:   // sphere
         ring(0, 1, 0.0f, 1.0f);
         ring(1, 2, 0.0f, 1.0f);
         ring(0, 2, 0.0f, 1.0f);
         break;
      case 6:   // cone, base on the origin, tip up
         ring(0, 2, 0.0f, 1.0f);
         seg(1, 0, 0, 0, 2, 0);
         seg(-1, 0, 0, 0, 2, 0);
         seg(0, 0, 1, 0, 2, 0);
         seg(0, 0, -1, 0, 2, 0);
         break;
      default:  // plain axes
         seg(-1, 0, 0, 1, 0, 0);
         seg(0, -1, 0, 0, 1, 0);
         seg(0, 0, -1, 0, 0, 1);
         break;
      }
   }

   void DrawItemExtras(ImDrawList* dl, Scene3DNode* scene, const Item& it, ImU32 col)
   {
      float c[3];
      scene->ItemCenter(it, c);
      if (const Item* target = it.follow != 0 && sSet->showExtras ? scene->FindItem(it.follow) : nullptr)
      {
         float tc[3];
         ImVec2 a, b;
         scene->ItemCenter(*target, tc);
         if (Project(c, a) && Project(tc, b))
            DashedLine(dl, a, b, Hex(tok::view3d_dashed_line_shade, tok::view3d_dashed_line_alpha));   // relationship line, follower to target
      }
      if (it.showBounds || it.displayAs == 3)
      {
         float lo[3], hi[3];
         if (scene->ItemBounds(it.id, lo, hi))
         {
            const float m[3] = { (lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f };
            const float h[3] = { (hi[0] - lo[0]) * 0.5f, (hi[1] - lo[1]) * 0.5f, (hi[2] - lo[2]) * 0.5f };
            const ImU32 bc = Hex(tok::view3d_bc_shade, tok::view3d_bc_alpha);
            switch (it.boundsType)
            {
            case 1:
               for (int a = 0; a < 3; a++)
                  DrawEllipse3D(dl, m, h, a, (a + 1) % tok::view3d_ellipse3_d_period, bc);
               break;
            case 2:
            case 4:
               DrawEllipse3D(dl, m, h, 0, 2, bc, h[1]);
               DrawEllipse3D(dl, m, h, 0, 2, bc, -h[1]);
               for (int k = 0; k < 4; k++)
               {
                  float p[3] = { m[0] + ((k & 1) ? h[0] : -h[0]) * ((k & 2) ? 0.0f : 1.0f), m[1] - h[1], m[2] + ((k & 2) ? ((k & 1) ? h[2] : -h[2]) : 0.0f) };
                  float q[3] = { p[0], m[1] + h[1], p[2] };
                  Line3D(dl, p, q, bc, 1.0f);
               }
               if (it.boundsType == 4)
               {
                  DrawEllipse3D(dl, m, h, 0, 1, bc);
                  DrawEllipse3D(dl, m, h, 2, 1, bc);
               }
               break;
            case 3:
               DrawEllipse3D(dl, m, h, 0, 2, bc, -h[1]);
               for (int k = 0; k < 4; k++)
               {
                  float p[3] = { m[0] + ((k & 2) ? 0.0f : ((k & 1) ? h[0] : -h[0])), m[1] - h[1], m[2] + ((k & 2) ? ((k & 1) ? h[2] : -h[2]) : 0.0f) };
                  float apex[3] = { m[0], m[1] + h[1], m[2] };
                  Line3D(dl, p, apex, bc, 1.0f);
               }
               break;
            default:
               DrawBox(dl, lo, hi, bc);
               break;
            }
         }
      }
      if (sSet->showExtras && SubKindOf(it) == SubKind::Empty && SubKindShown(it, false))
         DrawEmpty(dl, it, col);
      if (it.showAxes)
      {
         const float len = UnitAt(c) * 40.0f;
         for (int a = 0; a < 3; a++)
         {
            float w[3];
            OrientAxis(it, 1, a, w);
            const float e[3] = { c[0] + w[0] * len, c[1] + w[1] * len, c[2] + w[2] * len };
            Line3D(dl, c, e, AxisColor(a, 0.95f), 1.5f);
         }
      }
      if (it.showName)
      {
         ImVec2 sp;
         if (Project(c, sp))
         {
            const std::string nm = ItemName(it);
            // ui-content-begin: 3D viewport: the guides drawn over the scene
            dl->AddText(ImVec2(sp.x + tok::space_2, sp.y - tok::space_4), col, nm.c_str());
            // ui-content-end
         }
      }
   }

   void TransformBy(const Mat4& t, const float p[3], float out[3]);

   struct ItemHandle
   {
      int id = 0, kind = 0;   // 1 light size, 2 light look-at, 3 camera lens, 4 camera focus distance
   };
   ItemHandle sHandle;

   // Handles on the active camera or light (Gizmos > Light, Camera): small dots to drag. True while the mouse is on
   // one or dragging one, so the click does not also select.
   bool DrawItemHandles(ImDrawList* dl, Scene3DNode* scene, ImVec2 mouse, bool canGrab)
   {
      const bool down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
      if (sHandle.kind != 0 && !down)
         sHandle = {};
      if (sSel.empty() || !sOverlays)
         return false;
      Item* it = scene->FindItem(sSel.back());
      GraphNode* gn = it != nullptr ? FindNodeByUid(it->uid) : nullptr;
      if (gn == nullptr || !it->visible)
         return false;
      auto* cam = dynamic_cast<CameraNode*>(gn->node.get());
      auto* light = dynamic_cast<LightNode*>(gn->node.get());
      const Mat4 world = Scene3DNode::Placement(*it);
      auto at = [&](float x, float y, float z, float out[3]) { const float q[3] = { x, y, z }; TransformBy(world, q, out); };
      float o[3], d[3];
      MouseRay(mouse, o, d);
      bool onHandle = sHandle.kind != 0;
      auto handle = [&](int kind, const float w[3], ImU32 col)
      {
         ImVec2 sp;
         if (!Project(w, sp))
            return false;
         const float dist = std::hypot(mouse.x - sp.x, mouse.y - sp.y);
         const bool hot = canGrab && dist < 8.0f;
         // ui-content-begin: 3D viewport: the handles on the selection
         dl->AddCircleFilled(sp, hot || (sHandle.kind == kind && sHandle.id == it->id) ? tok::view3d_item_handles_r : tok::view3d_dot_r_lg, col, tok::view3d_item_handles_segments);
         dl->AddCircle(sp, tok::view3d_handles_ring_r, Hex(0x000000, tok::view3d_ring_alpha_sm), tok::view3d_item_handles_segments, 1.0f);
         // ui-content-end
         if (hot && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && sHandle.kind == 0)
         {
            PushUndoCheckpoint("Drag handle");
            sHandle = { it->id, kind };
         }
         onHandle = onHandle || hot;
         return sHandle.kind == kind && sHandle.id == it->id;
      };
      float c[3], right[3], axis[3];
      at(0, 0, 0, c);
      at(1, 0, 0, right);
      at(0, 0, -1, axis);
      for (int k = 0; k < 3; k++)
      {
         right[k] -= c[k];
         axis[k] -= c[k];
      }
      Normalize(right);
      Normalize(axis);
      const ImU32 hcol = Hex(tok::view3d_hcol_shade);
      if (cam != nullptr && sSet->gizmoCamLens)
      {
         const float dpt = tok::view3d_dpt_ratio * cam->displaySize;
         float w[3];
         at(dpt * std::tan(cam->fov * 0.5f * kPi / 180.0f), 0, -dpt, w);
         if (handle(3, w, hcol))
         {
            float base[3];
            at(0, 0, -dpt, base);
            const float x = std::abs(LineParam(base, right, o, d));
            cam->fov = std::clamp(2.0f * std::atan(x / dpt) * 180.0f / kPi, 1.0f, 170.0f);
            scene->Commit();
         }
      }
      if (cam != nullptr && sSet->gizmoCamFocus && it->id == scene->activeCamera)
      {
         float w[3];
         at(0, 0, -scene->Look().focusDistance, w);
         if (handle(tok::view3d_handles_lg, w, Hex(tok::view3d_handles_shade_sm)))
         {
            scene->Look().focusDistance = std::clamp(LineParam(c, axis, o, d), 0.05f, 100.0f);
            scene->Commit();
         }
      }
      float aim[3];
      if (light != nullptr && scene->ItemLightAim(*it, aim))
      {
         float u[3];
         const float ref[3] = { std::abs(aim[1]) > 0.9f ? 1.0f : 0.0f, std::abs(aim[1]) > 0.9f ? 0.0f : 1.0f, 0.0f };
         Cross(aim, ref, u);
         Normalize(u);
         if (sSet->gizmoLightSize && (light->type == 4 || light->type == 5))
         {
            float w[3];
            for (int k = 0; k < 3; k++)
               w[k] = c[k] + (light->type == 4 ? aim[k] + u[k] * std::tan(light->spotAngle * kPi / tok::view3d_item_handles_ratio) : u[k] * light->areaWidth * 0.5f);
            if (handle(1, w, hcol))
            {
               const float tip[3] = { c[0] + aim[0], c[1] + aim[1], c[2] + aim[2] };
               const float x = std::abs(LineParam(light->type == 4 ? tip : c, u, o, d));
               if (light->type == 4)
                  light->spotAngle = std::clamp(std::atan(x) * tok::view3d_item_handles_ratio / kPi, 1.0f, 89.0f);
               else
                  light->areaWidth = std::clamp(x * tok::view3d_area_width_v, tok::view3d_area_width_lo, tok::view3d_area_width_hi);
               scene->Commit();
            }
         }
         if (sSet->gizmoLightLook && light->type != 1 && light->type != 3)
         {
            float w[3];
            const float reach = std::max(1.5f, light->distance * 0.5f);  // ui-audit-ok: world-space reach
            for (int k = 0; k < 3; k++)
               w[k] = c[k] + aim[k] * reach;
            if (handle(tok::view3d_handles_sm, w, Hex(tok::view3d_handles_shade_lg)))
            {
               float hit[3];
               if (PlaneHit(w, sCam.fwd, o, d, hit) && scene->AimAt(*it, hit))
                  scene->Commit();
            }
         }
      }
      return onHandle;
   }

   // Blender's 3D cursor: a red and white ring with four ticks.
   // ui-content-begin: 3D viewport: scene guides, gizmos and handles drawn in the scene
   void DrawCursor(ImDrawList* dl)
   {
      ImVec2 s;
      if (!Project(sSet->cursor, s))
         return;
      for (int i = 0; i < 8; i++)
      {
         const float a0 = (float)i / 8.0f * 2.0f * kPi, a1 = (float)(i + 1) / 8.0f * 2.0f * kPi;
         dl->PathArcTo(s, tok::view3d_cursor_r, a0, a1, tok::view3d_cursor_segments);
         dl->PathStroke(i % tok::view3d_path_period == 0 ? Hex(tok::view3d_path_shade_sm) : Hex(tok::view3d_path_shade_lg), 0, tok::view3d_cursor_stroke);
      }
      for (int i = 0; i < 4; i++)
      {
         const ImVec2 d(i == 0 ? 1.0f : i == 1 ? -1.0f : 0.0f, i == tok::view3d_cursor_y ? 1.0f : i == tok::view3d_d_limit ? -1.0f : 0.0f);
         dl->AddLine(ImVec2(s.x + d.x * tok::view3d_cursor_ratio, s.y + d.y * tok::view3d_cursor_ratio), ImVec2(s.x + d.x * tok::view3d_line_x_sm, s.y + d.y * tok::view3d_line_x_sm), Hex(0x000000, tok::view3d_cursor_line_alpha), tok::view3d_line_stroke_sm);
      }
   }
   // ui-content-end

   void TransformBy(const Mat4& t, const float p[3], float out[3])
   {
      for (int k = 0; k < 3; k++)
         out[k] = t.m[k] * p[0] + t.m[4 + k] * p[1] + t.m[8 + k] * p[2] + t.m[12 + k];
   }

   // Pose mode (Ctrl+Tab on a skinned Model 3D item, Blender's key): the
   // joints drawn as bones over the model, a click picks one, R turns it about
   // the view axis, Alt+R clears it. A turn is stored on the Model 3D node as
   // a pose slot (three params), so it saves, undoes and can be modulated.

   // The rigged node under an item (Armature, or a skinned Model 3D, through
   // any pass-through nodes; the one nearest the view wins) and the matrix
   // from its mesh space to the view's world.
   IRigged* PoseModel(const Item& it, Mat4& world)
   {
      GraphNode* gn = FindNodeByUid(it.uid);
      auto* top = gn != nullptr ? dynamic_cast<IGeometrySource*>(gn->node.get()) : nullptr;
      IRigged* model = nullptr;
      for (IGeometrySource* s = top; s != nullptr && model == nullptr; s = s->PassthroughSource())
         model = dynamic_cast<IRigged*>(s);
      if (model == nullptr || !model->Poseable())
         return nullptr;
      world = Mat4::Multiply(Scene3DNode::Placement(it), top->GetModelMatrix());
      return model;
   }

   IRigged* PoseTarget(Scene3DNode* scene, Mat4& world)
   {
      if (!sPose.on)
         return nullptr;
      const Item* it = scene->FindItem(sPose.item);
      IRigged* model = it != nullptr && it->visible ? PoseModel(*it, world) : nullptr;
      if (model == nullptr)
         sPose = {};
      return model;
   }

   ArmatureNode* PoseArmature(Scene3DNode* scene)
   {
      Mat4 world;
      return dynamic_cast<ArmatureNode*>(PoseTarget(scene, world));
   }

   // Only one Armature is tinted by its weights at a time, and none outside
   // weight paint. Found by uid, so a removed node is never touched.
   uint64_t sTintUid = 0;
   void SetWeightTint(ArmatureNode* arm, int bone)
   {
      uint64_t uid = 0;
      if (arm != nullptr)
         for (GraphNode& gn : gNodes)
            if (gn.node.get() == arm)
               uid = gn.uid;
      if (sTintUid != 0 && sTintUid != uid)
         if (GraphNode* old = FindNodeByUid(sTintUid))
            if (auto* a = dynamic_cast<ArmatureNode*>(old->node.get()))
               a->paintBone = -1;
      sTintUid = uid;
      if (arm != nullptr)
         arm->paintBone = bone;
   }

   // One dab: the front-facing points inside the circle move toward the
   // target, most at the middle.
   void PaintWeights(ArmatureNode* arm, const Mat4& world, ImVec2 mouse, int bone, float target)
   {
      const std::vector<float>& pts = arm->PosedPoints();
      const std::vector<float>& nrm = arm->PosedNormals();
      const float r = sPose.radius;
      std::vector<std::pair<unsigned int, float>> hits;
      for (size_t i = 0; i * 3 + 2 < pts.size() && i * 3 + 2 < nrm.size(); i++)
      {
         float w[3];
         ImVec2 at;
         TransformBy(world, &pts[i * 3], w);
         if (!Project(w, at))
            continue;
         const float d = std::hypot(at.x - mouse.x, at.y - mouse.y);
         if (d >= r)
            continue;
         const float* n = &nrm[i * 3];
         if (n[0] != 0.0f || n[1] != 0.0f || n[2] != 0.0f)
         {
            float wn[3];
            for (int k = 0; k < 3; k++)
               wn[k] = world.m[k] * n[0] + world.m[4 + k] * n[1] + world.m[8 + k] * n[2];
            float toEye[3];
            for (int k = 0; k < 3; k++)
               toEye[k] = sCam.ortho ? -sCam.fwd[k] : sCam.eye[k] - w[k];
            if (wn[0] * toEye[0] + wn[1] * toEye[1] + wn[2] * toEye[2] <= 0.0f)
               continue;
         }
         const float x = 1.0f - d / r;
         hits.push_back({ (unsigned int)i, 0.15f * x * x * (3.0f - tok::view3d_paint_weights_ratio * x) });
      }
      arm->Paint(hits, bone, target);
      sPose.lastDab = mouse;
   }

   void TogglePose(Scene3DNode* scene)
   {
      if (sPose.on)
      {
         sPose = {};
         return;
      }
      Mat4 world;
      const Item* it = sSel.empty() ? nullptr : scene->FindItem(sSel.back());
      if (it != nullptr && PoseModel(*it, world) != nullptr)
      {
         sPose = {};
         sPose.on = true;
         sPose.item = it->id;
      }
   }

   bool JointHead(IRigged* model, const Mat4& world, int j, float out[3])
   {
      float m[16];
      if (!model->JointMatrix(j, m))
         return false;
      const float p[3] = { m[12], m[13], m[14] };
      TransformBy(world, p, out);
      return true;
   }

   void EndPoseTurn(IRigged* model, bool keep)
   {
      if (!keep && sPose.slot >= 0)
      {
         std::copy(sPose.before, sPose.before + 3, model->Pose().poseRot[sPose.slot]);
         if (sPose.madeSlot)
            model->Pose().poseJoint[sPose.slot] = -1;
      }
      sPose.turning = false;
      sPose.slot = -1;
   }

   // Shift+I (Blender's Add IK > To Active Bone): the picked bone reaches
   // for the last other selected item; one more selected item becomes the
   // pole. With nothing else selected the target starts on the bone's head,
   // to be typed or modulated in the node. Alt+I clears it.
   void PoseIk(Scene3DNode* scene, bool clear)
   {
      Mat4 world;
      IRigged* model = PoseTarget(scene, world);
      Item* it = model != nullptr ? scene->FindItem(sPose.item) : nullptr;
      if (it == nullptr || (!clear && (sPose.joint < 0 || sPose.joint >= model->JointCount())))
         return;
      PushUndoCheckpoint(clear ? "Clear IK" : "Add IK");
      if (clear)
      {
         model->Pose().ikOn = false;
         it->ikTarget = it->ikPole = 0;
         scene->Commit();
         return;
      }
      std::vector<int> others;
      for (int id : sSel)
         if (id != it->id)
            others.push_back(id);
      it->ikTarget = others.empty() ? 0 : others.back();
      it->ikPole = others.size() > 1 ? others[others.size() - 2] : 0;
      float m[16];
      if (it->ikTarget == 0 && model->JointMatrix(sPose.joint, m))
         std::copy(m + 12, m + 15, model->Pose().ikTarget);
      model->Pose().ikJoint = sPose.joint;
      model->Pose().ikPoleOn = it->ikPole != 0;
      model->Pose().ikOn = true;
      scene->Commit();
   }

   // Draws the bones and runs the mode's clicks and keys. Returns true while
   // the mode owns the mouse and keys (navigation still runs).
   // ui-content-begin: 3D viewport: scene guides, gizmos and handles drawn in the scene
   bool DrawPose(ImDrawList* dl, Scene3DNode* scene, ImVec2 mouse, bool hovered)
   {
      Mat4 world;
      IRigged* model = PoseTarget(scene, world);
      ArmatureNode* arm = dynamic_cast<ArmatureNode*>(model);
      if (arm == nullptr || !arm->Paintable())
         sPose.paint = sPose.stroking = false;
      const int count = model != nullptr ? model->JointCount() : 0;
      // The last joint is the chain's tip, which carries no weight.
      const int paintBone = sPose.paint && sPose.joint >= 0 && sPose.joint < count - 1 ? sPose.joint : -1;
      SetWeightTint(sPose.paint ? arm : nullptr, paintBone);
      if (model == nullptr)
         return false;
      const ImGuiIO& io = ImGui::GetIO();
      // Tab is locked to the node keyboard owner whenever nothing else uses it; the 3D View asks as that owner.
      auto pressed = [](ImGuiKey k) { return k == ImGuiKey_Tab ? ImGui::IsKeyPressed(k, ImGuiInputFlags_None, kKbTabOwner) : ImGui::IsKeyPressed(k, false); };

      // Bones: parent head to child head belongs to the parent (turning the
      // parent swings it); a joint with no children gets a short tail along
      // its own Y, Blender's bone axis.
      std::vector<ImVec2> heads(count);
      std::vector<bool> shown(count, false), hasChild(count, false);
      for (int j = 0; j < count; j++)
      {
         float h[3];
         shown[j] = JointHead(model, world, j, h) && Project(h, heads[j]);
         if (model->JointParent(j) >= 0)
            hasChild[model->JointParent(j)] = true;
      }
      int hotJoint = -1;
      float hotDist = 9.0f;
      auto bone = [&](int owner, ImVec2 a, ImVec2 b)
      {
         const bool sel = owner == sPose.joint;
         dl->AddLine(a, b, Hex(0x000000, tok::view3d_pose_line_alpha_xs), tok::view3d_pose_stroke);
         dl->AddLine(a, b, sel ? Hex(kActive) : Hex(kWire, tok::view3d_pose_line_alpha_lg), tok::view3d_line_stroke_lg);
         const float d = SegDist(mouse, a, b);
         if (d < hotDist)
         {
            hotDist = d;
            hotJoint = owner;
         }
      };
      for (int j = 0; j < count; j++)
      {
         if (!shown[j])
            continue;
         const int parent = model->JointParent(j);
         if (parent >= 0 && shown[parent])
            bone(parent, heads[parent], heads[j]);
         if (!hasChild[j])
         {
            float m[16], tip[3], h[3];
            model->JointMatrix(j, m);
            const float len = tok::view3d_len;
            const float local[3] = { m[12] + m[4] * len, m[13] + m[5] * len, m[14] + m[6] * len };
            TransformBy(world, local, tip);
            ImVec2 t;
            if (JointHead(model, world, j, h) && Project(tip, t))
               bone(j, heads[j], t);
         }
      }
      for (int j = 0; j < count; j++)
      {
         if (!shown[j])
            continue;
         const float d = std::hypot(mouse.x - heads[j].x, mouse.y - heads[j].y);
         if (d < 7.0f)
         {
            hotDist = 0.0f;
            hotJoint = j;
         }
         dl->AddCircleFilled(heads[j], j == sPose.joint ? tok::view3d_pose_r : tok::view3d_dot_r_md, j == sPose.joint ? Hex(kActive) : Hex(kWire), tok::view3d_pose_segments);
         dl->AddCircle(heads[j], tok::view3d_pose_ring_r_sm, Hex(0x000000, tok::view3d_pose_line_alpha_xs), tok::view3d_pose_segments, 1.0f);
      }
      if (sPose.joint >= 0 && sPose.joint < count && shown[sPose.joint])
      {
         const std::string& name = model->JointName(sPose.joint);
         dl->AddText(ImVec2(heads[sPose.joint].x + tok::space_2, heads[sPose.joint].y - tok::view3d_pose_gap), Hex(kHotHandle), name.c_str());
      }
      // The IK goal: a line from the reaching joint to its target.
      if (model->Pose().ikOn && model->Pose().ikJoint >= 0 && model->Pose().ikJoint < count && shown[model->Pose().ikJoint])
      {
         float t[3];
         ImVec2 tp;
         TransformBy(world, model->Pose().ikTarget, t);
         if (Project(t, tp))
         {
            dl->AddLine(heads[model->Pose().ikJoint], tp, Hex(kHotHandle, tok::view3d_pose_line_alpha_md), tok::view3d_ring_stroke);
            dl->AddCircle(tp, tok::view3d_pose_ring_r_lg, Hex(kHotHandle), tok::view3d_ring_segments_sm, tok::view3d_ring_stroke);
         }
      }
      dl->AddText(ImVec2(sCam.mn.x + tok::space_3, sCam.mx.y - tok::view3d_text_y), Hex(kActive), sPose.paint ? T("Weight Paint") : T("Pose Mode"));
      if (sPose.paint && hovered)
         dl->AddCircle(mouse, sPose.radius, Hex(kWire, tok::view3d_ring_alpha_lg), tok::view3d_ring_segments_lg, tok::view3d_ring_stroke);

      if (sPose.stroking)
      {
         if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || paintBone < 0)
            sPose.stroking = false;
         else if (std::hypot(mouse.x - sPose.lastDab.x, mouse.y - sPose.lastDab.y) >= tok::view3d_pose_limit)
            PaintWeights(arm, world, mouse, paintBone, (io.KeyCtrl || io.KeySuper) ? 0.0f : 1.0f);
         return true;
      }

      if (sPose.turning)
      {
         float h[3];
         ImVec2 c;
         if (sPose.slot < 0 || !JointHead(model, world, sPose.joint, h) || !Project(h, c))
         {
            EndPoseTurn(model, false);
            return true;
         }
         dl->AddLine(c, mouse, Hex(kWire, tok::view3d_pose_line_alpha_sm));
         const float angle = std::atan2(mouse.y - c.y, mouse.x - c.x) - sPose.startAngle;
         const float half = angle * 0.5f;
         const float turn[4] = { sPose.axis[0] * std::sin(half), sPose.axis[1] * std::sin(half), sPose.axis[2] * std::sin(half), std::cos(half) };
         float q[4];
         Skinning::QuatMul(sPose.q0, turn, q);
         Skinning::EulerFromQuat(q, model->Pose().poseRot[sPose.slot]);
         if (pressed(ImGuiKey_Escape) || MenuParts::RightPressed())
            EndPoseTurn(model, false);
         else if (pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter) || ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            EndPoseTurn(model, true);
         return true;
      }

      if (!hovered || io.WantTextInput)
         return true;
      const bool command = io.KeyCtrl || io.KeySuper;
      if ((io.KeyCtrl && pressed(ImGuiKey_Tab)) || pressed(ImGuiKey_Escape))
      {
         sPose = {};
         return true;
      }
      if (arm != nullptr && !command && !io.KeyShift && !io.KeyAlt && pressed(ImGuiKey_W) && arm->Paintable())
         sPose.paint = !sPose.paint;
      if (sPose.paint)
      {
         // [ and ] size the brush; a click on a bone picks it, anywhere else paints
         // (Ctrl takes weight away).
         if (pressed(ImGuiKey_LeftBracket))
            sPose.radius = std::max(tok::view3d_pose_min, sPose.radius / tok::view3d_pose_ratio);
         if (pressed(ImGuiKey_RightBracket))
            sPose.radius = std::min(tok::view3d_pose_max, sPose.radius * tok::view3d_pose_ratio);
         if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt)
         {
            if (hotJoint >= 0)
               sPose.joint = hotJoint;
            else if (paintBone >= 0)
            {
               PushUndoCheckpoint("Weight paint");
               sPose.stroking = true;
               PaintWeights(arm, world, mouse, paintBone, command ? 0.0f : 1.0f);
            }
         }
         return true;
      }
      if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt)
         sPose.joint = hotJoint;
      if (sPose.joint < 0 || sPose.joint >= count)
         return true;
      if (!command && pressed(ImGuiKey_I) && (io.KeyShift || io.KeyAlt))
      {
         PoseIk(scene, io.KeyAlt);
         return true;
      }
      if (io.KeyAlt && !command && pressed(ImGuiKey_R))
      {
         const int slot = model->Pose().Slot(sPose.joint, false);
         if (slot >= 0)
         {
            PushUndoCheckpoint("Clear pose");
            model->Pose().poseJoint[slot] = -1;
            std::fill(model->Pose().poseRot[slot], model->Pose().poseRot[slot] + 3, 0.0f);
         }
      }
      else if (!io.KeyAlt && !command && pressed(ImGuiKey_R))
      {
         float h[3], m[16];
         ImVec2 c;
         if (!JointHead(model, world, sPose.joint, h) || !Project(h, c) || !model->JointMatrix(sPose.joint, m))
            return true;
         PushUndoCheckpoint("Pose joint");
         sPose.madeSlot = model->Pose().Slot(sPose.joint, false) < 0;
         sPose.slot = model->Pose().Slot(sPose.joint, true);
         if (sPose.slot < 0)
            return true;
         std::copy(model->Pose().poseRot[sPose.slot], model->Pose().poseRot[sPose.slot] + 3, sPose.before);
         Skinning::QuatFromEuler(sPose.before, sPose.q0);
         // The view axis, into mesh space, then into the joint's frame.
         const Mat4 inv = Mat4::Inverse(world);
         float a[3];
         for (int k = 0; k < 3; k++)
            a[k] = inv.m[k] * sCam.fwd[0] + inv.m[4 + k] * sCam.fwd[1] + inv.m[8 + k] * sCam.fwd[2];
         for (int c3 = 0; c3 < 3; c3++)
         {
            float col[3] = { m[c3 * 4], m[c3 * 4 + 1], m[c3 * 4 + 2] };
            Normalize(col);
            sPose.axis[c3] = col[0] * a[0] + col[1] * a[1] + col[2] * a[2];
         }
         Normalize(sPose.axis);
         sPose.startAngle = std::atan2(mouse.y - c.y, mouse.x - c.x);
         sPose.turning = true;
      }
      return true;
   }
   // ui-content-end

   // Sculpt mode (Ctrl+Tab on an item with no rig, or the brush chip):
   // brushes paint the offsets held by the item's Sculpt node (one is
   // added after the item's node if it has none). Each stroke is one undo
   // step. Blender's keys: X Draw, S Smooth, G Grab, I Inflate, P Pinch,
   // Shift+T Flatten, Shift+C Crease; F radius, Shift+F strength; Ctrl
   // inverts, Shift smooths.

   // The Sculpt node under an item (the one nearest the view) and the
   // matrix from its mesh space to the view's world.
   SculptNode* SculptOf(const Item& it, Mat4& world)
   {
      GraphNode* gn = FindNodeByUid(it.uid);
      auto* top = gn != nullptr ? dynamic_cast<IGeometrySource*>(gn->node.get()) : nullptr;
      SculptNode* node = nullptr;
      for (IGeometrySource* s = top; s != nullptr && node == nullptr; s = s->PassthroughSource())
         node = dynamic_cast<SculptNode*>(s);
      if (node == nullptr)
         return nullptr;
      world = Mat4::Multiply(Scene3DNode::Placement(it), top->GetModelMatrix());
      return node;
   }

   SculptNode* SculptTarget(Scene3DNode* scene, Mat4& world)
   {
      if (!sSculpt.on)
         return nullptr;
      const Item* it = scene->FindItem(sSculpt.item);
      SculptNode* node = it != nullptr && it->visible ? SculptOf(*it, world) : nullptr;
      if (node == nullptr)
      {
         const SculptState keep = sSculpt;
         sSculpt = SculptState();
         sSculpt.brush = keep.brush;
         sSculpt.radius = keep.radius;
         sSculpt.strength = keep.strength;
         sSculpt.symmetry = keep.symmetry;
      }
      return node;
   }

   void ToggleSculpt(Scene3DNode* scene)
   {
      if (sSculpt.on)
      {
         Mat4 world;
         if (SculptNode* node = sSculpt.stroking ? SculptTarget(scene, world) : nullptr)
            node->EndStroke();
         sSculpt.on = sSculpt.stroking = false;
         sSculpt.adjust = 0;
         return;
      }
      Mat4 world;
      const Item* it = sSel.empty() ? nullptr : scene->FindItem(sSel.back());
      GraphNode* gn = it != nullptr ? FindNodeByUid(it->uid) : nullptr;
      if (gn == nullptr || dynamic_cast<IGeometrySource*>(gn->node.get()) == nullptr)
         return;
      sPose = {};
      sEdit.on = false;
      sEdit.op = 0;
      if (SculptOf(*it, world) != nullptr)
      {
         sSculpt.on = true;
         sSculpt.item = it->id;
         return;
      }
      sPending.what = Pending::Sculpt;
      sPending.item = it->id;
   }

   // A new Sculpt between the item's node and the view, then Sculpt mode on it.
   void AddSculpt(Scene3DNode* scene, int itemId)
   {
      Item* item = scene->FindItem(itemId);
      GraphNode* src = item != nullptr ? FindNodeByUid(item->uid) : nullptr;
      if (src == nullptr || dynamic_cast<IGeometrySource*>(src->node.get()) == nullptr)
         return;
      PushUndoCheckpoint("Add Sculpt");
      const int srcIndex = src->index;
      const ImVec2 at = NodePos(*src);
      GraphNode* made = SpawnNode("Sculpt", "3D", at.x + 320.0f, at.y);   // can move gNodes: src is stale after this
      std::string error;
      if (made == nullptr || dynamic_cast<SculptNode*>(made->node.get()) == nullptr ||
          !ConnectNodes(srcIndex, 0, made->index, 0, error))
         return;
      item->uid = made->uid;
      scene->Commit();
      sSculpt.on = true;
      sSculpt.item = itemId;
   }

   // A Square spot's outline: the circle's point at angle a pushed out to the square around it.
   float SpotSide(const LightNode* light, float a)
   {
      return light->spotSquare ? 1.0f / std::max(std::fabs(std::cos(a)), std::fabs(std::sin(a))) : 1.0f;
   }

   void LinearBy(const Mat4& t, const float v[3], float out[3])
   {
      for (int k = 0; k < 3; k++)
         out[k] = t.m[k] * v[0] + t.m[4 + k] * v[1] + t.m[8 + k] * v[2];
   }

   // The mouse on the sculpted surface: mesh-space and world points.
   bool SculptHit(SculptNode* node, const Mat4& world, ImVec2 mouse, float mesh[3], float worldHit[3])
   {
      float o[3], d[3], mo[3], md[3], t;
      MouseRay(mouse, o, d);
      const Mat4 inv = Mat4::Inverse(world);
      TransformBy(inv, o, mo);
      LinearBy(inv, d, md);
      if (!node->Raycast(mo, md, t))
         return false;
      for (int k = 0; k < 3; k++)
      {
         mesh[k] = mo[k] + md[k] * t;
         worldHit[k] = o[k] + d[k] * t;
      }
      return true;
   }

   float WorldScale(const Mat4& w)
   {
      float s = 0.0f;
      for (int c = 0; c < 3; c++)
         s += std::sqrt(w.m[c * 4] * w.m[c * 4] + w.m[c * 4 + 1] * w.m[c * 4 + 1] + w.m[c * 4 + 2] * w.m[c * 4 + 2]);
      return std::max(1e-6f, s / 3.0f);
   }

   // The node's brush image, laid on the view: the view's axes in mesh space.
   void SculptAlpha(SculptNode* node, const Mat4& world, Sculpt::Dab& d)
   {
      d.alpha = node->BrushAlpha();
      if (d.alpha == nullptr)
         return;
      const Mat4 inv = Mat4::Inverse(world);
      LinearBy(inv, sCam.right, d.right);
      LinearBy(inv, sCam.up, d.up);
      Normalize(d.right);
      Normalize(d.up);
   }

   void SculptDab(SculptNode* node, const Mat4& world, ImVec2 at)
   {
      float c[3], w[3];
      if (!SculptHit(node, world, at, c, w))
         return;
      Sculpt::Dab d;
      d.brush = ImGui::GetIO().KeyShift ? (int)Sculpt::kSmooth : sSculpt.brush;
      std::copy(c, c + 3, d.center);
      d.radius = sSculpt.radius * UnitAt(w) / WorldScale(world);
      d.strength = sSculpt.strength * PenPressureNow();
      d.invert = ImGui::GetIO().KeyCtrl;
      d.symmetry = sSculpt.symmetry;
      SculptAlpha(node, world, d);
      d.areaNormals = node->StrokeNormals();
      node->StrokeStep(c, d.dir);
      static std::vector<unsigned int> touched;
      touched.clear();
      const Sculpt::Grid* grid = node->PointGrid(d.radius);
      Sculpt::Stroke(d, node->PointPos(), node->PointNrm(), node->Topology(), std::clamp(node->amount, 0.0f, 2.0f),
                     node->Offsets(), &touched, grid);
      node->OffsetsChanged(&touched);
   }

   // Draws the brush and its bar, runs strokes and keys. Returns true while
   // the mode owns the mouse and keys (navigation still runs).
   // ui-content-begin: 3D viewport: scene guides, gizmos and handles drawn in the scene
   bool DrawSculpt(ImDrawList* dl, Scene3DNode* scene, ImVec2 mouse, bool hovered)
   {
      Mat4 world;
      SculptNode* node = SculptTarget(scene, world);
      if (node == nullptr)
         return false;
      const ImGuiIO& io = ImGui::GetIO();
      // Tab is locked to the node keyboard owner whenever nothing else uses it; the 3D View asks as that owner.
      auto pressed = [](ImGuiKey k) { return k == ImGuiKey_Tab ? ImGui::IsKeyPressed(k, ImGuiInputFlags_None, kKbTabOwner) : ImGui::IsKeyPressed(k, false); };
      const bool ok = node->Sculptable();

      // The bar: brushes, then X Y Z symmetry, bottom left.
      bool onBar = false;
      {
         float x = sCam.mn.x + tok::space_3;
         const float y = sCam.mx.y - tok::view3d_y_span, h = ImGui::GetFontSize() + tok::space_2;
         auto pill = [&](const char* label, bool on) {
            const ImVec2 ts = ImGui::CalcTextSize(label);
            const ImVec2 a(x, y), b(x + ts.x + tok::space_3_5, y + h);
            const bool hot = hovered && mouse.x >= a.x && mouse.x < b.x && mouse.y >= a.y && mouse.y < b.y;
            dl->AddRectFilled(a, b, Hex(on ? kSelected : 0x000000, hot || on ? tok::view3d_fill_alpha_lg : tok::view3d_fill_alpha_md), h * 0.5f);
            dl->AddText(ImVec2(a.x + tok::view3d_sculpt_gap, a.y + tok::space_1), Hex(tok::view3d_text_shade), label);
            x = b.x + tok::space_1;
            onBar = onBar || hot;
            return hot && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
         };
         for (int b = 0; b < Sculpt::kBrushCount; b++)
            if (pill(Sculpt::BrushName(b), sSculpt.brush == b))
               sSculpt.brush = b;
         x += tok::view3d_x;
         const char* axes[3] = { "X", "Y", "Z" };
         for (int k = 0; k < 3; k++)
            if (pill(axes[kDisp[k]], (sSculpt.symmetry >> k & 1) != 0))
               sSculpt.symmetry ^= 1 << k;
      }
      char label[96];
      if (ok) snprintf(label, sizeof(label), "Sculpt Mode   %s   %s", UiFmt::Px(sSculpt.radius).c, UiFmt::F2(sSculpt.strength).c);
      else snprintf(label, sizeof(label), "Sculpt Mode   Topology changed");
      dl->AddText(ImVec2(sCam.mn.x + tok::space_3, sCam.mx.y - tok::view3d_text_y), Hex(kActive), label);

      // F / Shift+F: drag the radius or strength, click to keep, Esc to undo.
      if (sSculpt.adjust != 0)
      {
         const float dist = std::hypot(mouse.x - sSculpt.adjustAt.x, mouse.y - sSculpt.adjustAt.y);
         if (sSculpt.adjust == 'r')
            sSculpt.radius = std::clamp(dist, tok::view3d_sculpt_lo, tok::view3d_sculpt_hi);
         else
            sSculpt.strength = std::clamp(dist / 200.0f, 0.0f, 1.0f);
         dl->AddCircle(sSculpt.adjustAt, sSculpt.adjust == 'r' ? sSculpt.radius : sSculpt.strength * tok::view3d_sculpt_ratio, Hex(kHotHandle), tok::view3d_sculpt_segments, tok::view3d_sculpt_stroke);
         if (pressed(ImGuiKey_Escape) || MenuParts::RightPressed())
         {
            (sSculpt.adjust == 'r' ? sSculpt.radius : sSculpt.strength) = sSculpt.adjustBefore;
            sSculpt.adjust = 0;
         }
         else if (pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter) || ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            sSculpt.adjust = 0;
         return true;
      }

      if (sSculpt.stroking)
      {
         if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || !ok)
         {
            sSculpt.stroking = false;
            node->EndStroke();
            return true;
         }
         const float amount = std::clamp(node->amount, 0.0f, 2.0f);
         if (sSculpt.brush == Sculpt::kGrab && !io.KeyShift)
         {
            float o[3], d[3];
            MouseRay(mouse, o, d);
            const float den = d[0] * sCam.fwd[0] + d[1] * sCam.fwd[1] + d[2] * sCam.fwd[2];
            if (std::fabs(den) > 1e-6f)
            {
               const float* h = sSculpt.grabWorld;
               const float t = ((h[0] - o[0]) * sCam.fwd[0] + (h[1] - o[1]) * sCam.fwd[1] + (h[2] - o[2]) * sCam.fwd[2]) / den;
               const float mw[3] = { o[0] + d[0] * t - h[0], o[1] + d[1] * t - h[1], o[2] + d[2] * t - h[2] };
               float mv[3];
               LinearBy(Mat4::Inverse(world), mw, mv);
               Sculpt::GrabMove(sSculpt.grab, mv, amount, node->Offsets());
               node->OffsetsChanged(&sSculpt.grab.idx);
            }
         }
         else
         {
            // Dabs along the drag.
            const bool smoothing = sSculpt.brush == Sculpt::kSmooth || ImGui::GetIO().KeyShift;
            const float step = std::max(2.0f, sSculpt.radius * (smoothing ? 0.15f : 0.2f));   // Blender's 10% of the diameter; Smooth is tuned denser
            const float dist = std::hypot(mouse.x - sSculpt.last.x, mouse.y - sSculpt.last.y);
            const int n = (int)(dist / step);
            const ImVec2 from = sSculpt.last;
            for (int i = 1; i <= n; i++)
            {
               const float f = (float)i * step / dist;
               sSculpt.last = ImVec2(from.x + (mouse.x - from.x) * f, from.y + (mouse.y - from.y) * f);
               SculptDab(node, world, sSculpt.last);
            }
         }
      }

      if (hovered && !onBar)
         dl->AddCircle(mouse, sSculpt.radius, io.KeyCtrl ? Hex(tok::view3d_ring_shade) : Hex(kHotHandle, tok::view3d_ring_alpha_lg), tok::view3d_sculpt_segments, tok::view3d_sculpt_stroke);
      if (sSculpt.stroking || !hovered || io.WantTextInput)
         return true;
      const bool command = io.KeyCtrl || io.KeySuper;
      if ((io.KeyCtrl && pressed(ImGuiKey_Tab)) || pressed(ImGuiKey_Escape))
      {
         sSculpt.on = false;
         return true;
      }
      if (!command && !io.KeyAlt)
      {
         struct Key { ImGuiKey key; bool shift; int brush; };
         const Key keys[] = { { ImGuiKey_X, false, Sculpt::kDraw }, { ImGuiKey_S, false, Sculpt::kSmooth },
                              { ImGuiKey_G, false, Sculpt::kGrab }, { ImGuiKey_I, false, Sculpt::kInflate },
                              { ImGuiKey_P, false, Sculpt::kPinch }, { ImGuiKey_T, true, Sculpt::kFlatten },
                              { ImGuiKey_C, true, Sculpt::kCrease } };
         for (const Key& k : keys)
            if (io.KeyShift == k.shift && pressed(k.key))
               sSculpt.brush = k.brush;
         if (pressed(ImGuiKey_F))
         {
            sSculpt.adjust = io.KeyShift ? 's' : 'r';
            sSculpt.adjustBefore = io.KeyShift ? sSculpt.strength : sSculpt.radius;
            const float r = io.KeyShift ? sSculpt.strength * tok::view3d_r_ratio : sSculpt.radius;
            sSculpt.adjustAt = ImVec2(mouse.x - r, mouse.y);
            return true;
         }
      }
      if (onBar || !ok || io.KeyAlt || !ImGui::IsMouseClicked(ImGuiMouseButton_Left))
         return true;
      float c[3], w[3];
      if (!SculptHit(node, world, mouse, c, w))
         return true;
      static std::string undoLabel;
      undoLabel = std::string("Sculpt ") + Sculpt::BrushName(io.KeyShift ? (int)Sculpt::kSmooth : sSculpt.brush);
      PushUndoCheckpoint(undoLabel.c_str());
      sSculpt.stroking = true;
      sSculpt.last = mouse;
      node->BeginStroke();
      if (sSculpt.brush == Sculpt::kGrab && !io.KeyShift)
      {
         Sculpt::Dab d;
         std::copy(c, c + 3, d.center);
         d.radius = sSculpt.radius * UnitAt(w) / WorldScale(world);
         d.strength = sSculpt.strength;
         d.symmetry = sSculpt.symmetry;
         SculptAlpha(node, world, d);
         Sculpt::GrabBegin(d, node->PointPos(), node->Topology(), node->Offsets(), sSculpt.grab);
         std::copy(w, w + 3, sSculpt.grabWorld);
      }
      else
         SculptDab(node, world, mouse);
      return true;
   }
   // ui-content-end

   // Edit Mode (Tab on an item, or the chip): the item's Edit Mesh node (one
   // is added after the item's node if it has none) holds the edits as ops.
   // Blender's keys: 1 2 3 points, edges, faces; click, Shift+click, drag a
   // box (Ctrl drags one off); A all, Alt+A none. G R S move, rotate, scale;
   // E extrude, I inset, X delete; X Y Z lock an axis while one runs. Click or
   // Enter keeps it, Esc or right-click cancels. Each op is one undo step.

   // The Edit Mesh node under an item (the one nearest the view) and the
   // matrix from its mesh space to the view's world.
   EditMeshNode* EditOf(const Item& it, Mat4& world)
   {
      GraphNode* gn = FindNodeByUid(it.uid);
      auto* top = gn != nullptr ? dynamic_cast<IGeometrySource*>(gn->node.get()) : nullptr;
      EditMeshNode* node = nullptr;
      for (IGeometrySource* s = top; s != nullptr && node == nullptr; s = s->PassthroughSource())
         node = dynamic_cast<EditMeshNode*>(s);
      if (node == nullptr)
         return nullptr;
      world = Mat4::Multiply(Scene3DNode::Placement(it), top->GetModelMatrix());
      return node;
   }

   EditMeshNode* EditTarget(Scene3DNode* scene, Mat4& world)
   {
      if (!sEdit.on)
         return nullptr;
      const Item* it = scene->FindItem(sEdit.item);
      EditMeshNode* node = it != nullptr && it->visible ? EditOf(*it, world) : nullptr;
      if (node == nullptr)
      {
         sEdit.on = false;
         sEdit.op = 0;
         sEdit.pressed = false;
      }
      return node;
   }

   void ToggleEdit(Scene3DNode* scene)
   {
      if (sEdit.on)
      {
         Mat4 world;
         if (EditMeshNode* node = sEdit.op != 0 ? EditTarget(scene, world) : nullptr)
            node->ops = sEdit.before;
         sEdit.on = false;
         sEdit.op = 0;
         sEdit.pressed = false;
         return;
      }
      Mat4 world;
      const Item* it = sSel.empty() ? nullptr : scene->FindItem(sSel.back());
      GraphNode* gn = it != nullptr ? FindNodeByUid(it->uid) : nullptr;
      if (gn == nullptr || dynamic_cast<IGeometrySource*>(gn->node.get()) == nullptr)
         return;
      if (sSculpt.on)
         ToggleSculpt(scene);
      sPose = {};
      sEdit.rev = ~0ull;
      if (EditOf(*it, world) != nullptr)
      {
         sEdit.on = true;
         sEdit.item = it->id;
         return;
      }
      sPending.what = Pending::EditMesh;
      sPending.item = it->id;
   }

   // A new Edit Mesh between the item's node and the view, then Edit Mode on it.
   // Object > Shade: the item's chain ends in a Normals op (one is added after
   // the item's node if its last node is not one already).
   void ShadeSelected(Scene3DNode* scene, int mode)
   {
      PushUndoCheckpoint(mode == 0 ? "Shade Flat" : mode == 1 ? "Shade Smooth" : "Shade Smooth by Angle");
      bool changed = false;
      for (int id : std::vector<int>(sSel))
      {
         Item* item = scene->FindItem(id);
         GraphNode* src = item != nullptr ? FindNodeByUid(item->uid) : nullptr;
         if (src == nullptr || dynamic_cast<IGeometrySource*>(src->node.get()) == nullptr)
            continue;
         auto* op = dynamic_cast<GeometryOpNode*>(src->node.get());
         if (op == nullptr || op->op != GeometryOpNode::kNormals)
         {
            const int srcIndex = src->index;
            const ImVec2 at = NodePos(*src);
            GraphNode* made = SpawnNode("Normals", "3D", at.x + 320.0f, at.y);   // can move gNodes
            std::string error;
            op = made != nullptr ? dynamic_cast<GeometryOpNode*>(made->node.get()) : nullptr;
            if (op == nullptr || !ConnectNodes(srcIndex, 0, made->index, 0, error))
               continue;
            item->uid = made->uid;
         }
         op->flatShade = mode == 0;
         op->shadeAngle = mode == 2 ? params::view3d::shade_angle : 0.0f;
         changed = true;
      }
      if (changed)
         scene->Commit();
   }

   // Object > Apply and Set Origin. The item's transform changes and a Transform
   // node after the item's node moves the mesh back, so the picture stays put
   // (Blender writes the change into the mesh data; here the mesh is a chain).

   bool BakeIntoMesh(Scene3DNode* scene, int itemId, const Item& after)
   {
      Item* item = scene->FindItem(itemId);
      GraphNode* src = item != nullptr ? FindNodeByUid(item->uid) : nullptr;
      auto* geo = src != nullptr ? dynamic_cast<IGeometrySource*>(src->node.get()) : nullptr;
      if (geo == nullptr)
         return false;
      // world = Placement * model * mesh, so the mesh takes model^-1 * after^-1 * before * model.
      const Mat4 model = geo->GetModelMatrix();
      const Mat4 a = Mat4::Multiply(Mat4::Inverse(model), Mat4::Multiply(Mat4::Inverse(Scene3DNode::Placement(after)),
                                    Mat4::Multiply(Scene3DNode::Placement(*item), model)));
      const int srcIndex = src->index;
      const ImVec2 at = NodePos(*src);
      GraphNode* made = SpawnNode("Transform", "3D", at.x + 320.0f, at.y);   // can move gNodes
      auto* op = made != nullptr ? dynamic_cast<GeometryOpNode*>(made->node.get()) : nullptr;
      std::string error;
      if (op == nullptr || !ConnectNodes(srcIndex, 0, made->index, 0, error))
         return false;
      float r[3][3], sc[3];
      for (int col = 0; col < 3; col++)
      {
         const float* c = &a.m[col * 4];
         sc[col] = std::max(1e-6f, std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]));
         for (int row = 0; row < 3; row++)
            r[row][col] = c[row] / sc[col];
      }
      const float det = r[0][0] * (r[1][1] * r[2][2] - r[1][2] * r[2][1]) - r[0][1] * (r[1][0] * r[2][2] - r[1][2] * r[2][0]) +
                        r[0][2] * (r[1][0] * r[2][1] - r[1][1] * r[2][0]);
      if (det < 0.0f)   // a mirror: one negative scale keeps the turn a rotation
      {
         sc[0] = -sc[0];
         for (int row = 0; row < 3; row++)
            r[row][0] = -r[row][0];
      }
      // The node turns X then Y then Z as R = Rx * Ry * Rz.
      const float d = 180.0f / 3.14159265f;
      op->rotY = std::asin(std::clamp(r[0][2], -1.0f, 1.0f)) * d;
      op->rotX = std::atan2(-r[1][2], r[2][2]) * d;
      op->rotZ = std::atan2(-r[0][1], r[0][0]) * d;
      op->scaleX = sc[0]; op->scaleY = sc[1]; op->scaleZ = sc[2];
      op->offsetX = a.m[12]; op->offsetY = a.m[13]; op->offsetZ = a.m[14];
      item = scene->FindItem(itemId);
      if (item == nullptr)
         return false;
      std::copy(after.pos, after.pos + 3, item->pos);
      std::copy(after.rot, after.rot + 3, item->rot);
      std::copy(after.scale, after.scale + 3, item->scale);
      std::copy(after.dpos, after.dpos + 3, item->dpos);
      std::copy(after.drot, after.drot + 3, item->drot);
      std::copy(after.dscale, after.dscale + 3, item->dscale);
      item->uid = made->uid;
      return true;
   }

   void BakeSelected(Scene3DNode* scene, int what)
   {
      static const char* const kNames[] = { "Apply Location", "Apply Rotation", "Apply Scale", "Apply All Transforms",
                                            "Apply Rotation & Scale", "Geometry to Origin", "Origin to Geometry", "Origin to 3D Cursor" };
      PushUndoCheckpoint(kNames[what]);
      bool changed = false;
      for (int id : std::vector<int>(sSel))
      {
         const Item* it = scene->FindItem(id);
         if (it == nullptr)
            continue;
         Item after = *it;
         const bool loc = what == BakeLocation || what == BakeAll;
         const bool rot = what == BakeRotation || what == BakeAll || what == BakeRotScale;
         const bool scl = what == BakeScale || what == BakeAll || what == BakeRotScale;
         for (int k = 0; k < 3; k++)
         {
            if (loc) { after.pos[k] = 0.0f; after.dpos[k] = 0.0f; }
            if (rot) { after.rot[k] = 0.0f; after.drot[k] = 0.0f; }
            if (scl) { after.scale[k] = 1.0f; after.dscale[k] = 1.0f; }
         }
         if (what >= GeometryToOrigin)
         {
            // The new origin, in the world: the geometry's centre or the cursor.
            float target[3];
            if (what == OriginToCursor)
               std::copy(sSet->cursor, sSet->cursor + 3, target);
            else
               scene->ItemCenter(*it, target);
            const Mat4 place = Scene3DNode::Placement(*it);
            if (what == GeometryToOrigin)
            {
               // The item stays and the geometry slides by origin - target: baked as
               // "the item moved to target", then the item goes back where it was.
               const std::array<float, 3> was = { it->pos[0], it->pos[1], it->pos[2] };
               for (int k = 0; k < 3; k++)
                  after.pos[k] += target[k] - place.m[12 + k];
               if (BakeIntoMesh(scene, id, after))
               {
                  std::copy(was.begin(), was.end(), scene->FindItem(id)->pos);
                  changed = true;
               }
               continue;
            }
            for (int k = 0; k < 3; k++)
               after.pos[k] += target[k] - place.m[12 + k];
         }
         changed |= BakeIntoMesh(scene, id, after);
      }
      if (changed)
         scene->Commit();
   }

   void AddEditMesh(Scene3DNode* scene, int itemId)
   {
      Item* item = scene->FindItem(itemId);
      GraphNode* src = item != nullptr ? FindNodeByUid(item->uid) : nullptr;
      if (src == nullptr || dynamic_cast<IGeometrySource*>(src->node.get()) == nullptr)
         return;
      PushUndoCheckpoint("Add Edit Mesh");
      const int srcIndex = src->index;
      const ImVec2 at = NodePos(*src);
      GraphNode* made = SpawnNode("Edit Mesh", "3D", at.x + 320.0f, at.y);   // can move gNodes: src is stale after this
      std::string error;
      if (made == nullptr || dynamic_cast<EditMeshNode*>(made->node.get()) == nullptr ||
          !ConnectNodes(srcIndex, 0, made->index, 0, error))
         return;
      item->uid = made->uid;
      scene->Commit();
      sEdit.on = true;
      sEdit.item = itemId;
      sEdit.rev = ~0ull;
   }

   // The ops with their trailing sel line (if any) replaced by `sel`.
   std::string WithSelection(const std::string& ops, const std::string& sel)
   {
      std::string out = ops;
      while (!out.empty() && out.back() == '\n')
         out.pop_back();
      const size_t last = out.rfind('\n');
      const size_t from = last == std::string::npos ? 0 : last + 1;
      if (out.compare(from, 4, "sel ") == 0)
         out.erase(from);
      else if (!out.empty())
         out += '\n';
      return out + sel;
   }

   std::string WithOp(const std::string& ops, const std::string& op)
   {
      std::string out = ops;
      while (!out.empty() && out.back() == '\n')
         out.pop_back();
      return out.empty() ? op : out + '\n' + op;
   }

   // The selection as a sel line: faces in face mode, else their points.
   std::string SelectionLine(const Mesh& m, const std::vector<unsigned char>& face, const std::vector<unsigned char>& point)
   {
      std::string line = sEdit.mode == 3 ? "sel f" : "sel v";
      if (sEdit.mode == 3)
      {
         return line + EditMesh::FaceSelectors(m, face);
      }
      std::vector<unsigned char> seen(sEdit.point.empty() ? 0 : *std::max_element(sEdit.point.begin(), sEdit.point.end()) + 1, 0);
      std::vector<unsigned int> picked;
      for (size_t v = 0; v < point.size() && v < sEdit.point.size(); v++)
         if (point[v] && !seen[sEdit.point[v]])
         {
            seen[sEdit.point[v]] = 1;
            picked.push_back((unsigned int)v);
         }
      return line + EditMesh::PointSelectors(m, picked);
   }

   void EditRebuild(const Mesh& m)
   {
      sEdit.point = EditMesh::PointIds(m);
      sEdit.edges.clear();
      sEdit.edgeFaces.clear();
      const size_t faces = m.FaceCount();
      std::vector<float> fn(faces * 3);
      for (size_t f = 0; f < faces; f++)
      {
         const Vertex &a = m.vertices[m.indices[f * 3]], &b = m.vertices[m.indices[f * 3 + 1]], &c = m.vertices[m.indices[f * 3 + 2]];
         const float u[3] = { b.px - a.px, b.py - a.py, b.pz - a.pz }, w[3] = { c.px - a.px, c.py - a.py, c.pz - a.pz };
         float n[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
         Normalize(n);
         std::copy(n, n + 3, &fn[f * 3]);
      }
      std::map<std::pair<int, int>, size_t> at;
      for (size_t f = 0; f < faces; f++)
         for (int k = 0; k < 3; k++)
         {
            const unsigned int va = m.indices[f * 3 + k], vb = m.indices[f * 3 + (k + 1) % 3];
            const int pa = sEdit.point[va], pb = sEdit.point[vb];
            const std::pair<int, int> key(std::min(pa, pb), std::max(pa, pb));
            auto it = at.find(key);
            if (it == at.end())
            {
               at.emplace(key, sEdit.edgeFaces.size() / 2);
               sEdit.edges.push_back(va);
               sEdit.edges.push_back(vb);
               sEdit.edgeFaces.push_back((int)f);
               sEdit.edgeFaces.push_back(-1);
            }
            else if (sEdit.edgeFaces[it->second * 2 + 1] < 0)
               sEdit.edgeFaces[it->second * 2 + 1] = (int)f;
         }
      // A diagonal inside a flat patch is not an edge Blender would show.
      size_t keep = 0;
      for (size_t e = 0; e * 2 < sEdit.edgeFaces.size(); e++)
      {
         const int f0 = sEdit.edgeFaces[e * 2], f1 = sEdit.edgeFaces[e * 2 + 1];
         if (f1 >= 0 && Dot(&fn[f0 * 3], &fn[f1 * 3]) > 0.9995f)
            continue;
         sEdit.edges[keep * 2] = sEdit.edges[e * 2];
         sEdit.edges[keep * 2 + 1] = sEdit.edges[e * 2 + 1];
         sEdit.edgeFaces[keep * 2] = f0;
         sEdit.edgeFaces[keep * 2 + 1] = f1;
         keep++;
      }
      sEdit.edges.resize(keep * 2);
      sEdit.edgeFaces.resize(keep * 2);
   }

   // World positions and which faces face the camera, for this frame.
   void EditFrame(const Mesh& m, const Mat4& world)
   {
      sEdit.pos.resize(m.vertices.size() * 3);
      for (size_t v = 0; v < m.vertices.size(); v++)
      {
         const float p[3] = { m.vertices[v].px, m.vertices[v].py, m.vertices[v].pz };
         TransformBy(world, p, &sEdit.pos[v * 3]);
      }
      const size_t faces = m.FaceCount();
      sEdit.front.assign(faces, 0);
      for (size_t f = 0; f < faces; f++)
      {
         const float* a = &sEdit.pos[m.indices[f * 3] * 3];
         const float* b = &sEdit.pos[m.indices[f * 3 + 1] * 3];
         const float* c = &sEdit.pos[m.indices[f * 3 + 2] * 3];
         const float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, w[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
         const float n[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
         const float view[3] = { a[0] - sCam.eye[0], a[1] - sCam.eye[1], a[2] - sCam.eye[2] };
         sEdit.front[f] = (sCam.ortho ? Dot(n, sCam.fwd) : Dot(n, view)) < 0.0f;
      }
   }

   // The face under the mouse (nearest along the ray), or -1.
   int EditPickFace(const Mesh& m, ImVec2 mouse)
   {
      float o[3], d[3];
      MouseRay(mouse, o, d);
      int best = -1;
      float bestT = 1e30f;
      for (size_t f = 0; f < m.FaceCount(); f++)
      {
         const float* a = &sEdit.pos[m.indices[f * 3] * 3];
         const float* b = &sEdit.pos[m.indices[f * 3 + 1] * 3];
         const float* c = &sEdit.pos[m.indices[f * 3 + 2] * 3];
         const float e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
         const float pv[3] = { d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0] };
         const float det = Dot(e1, pv);
         if (std::fabs(det) < 1e-12f)
            continue;
         const float tv[3] = { o[0] - a[0], o[1] - a[1], o[2] - a[2] };
         const float u = Dot(tv, pv) / det;
         if (u < 0.0f || u > 1.0f)
            continue;
         const float qv[3] = { tv[1] * e1[2] - tv[2] * e1[1], tv[2] * e1[0] - tv[0] * e1[2], tv[0] * e1[1] - tv[1] * e1[0] };
         const float v = Dot(d, qv) / det;
         if (v < 0.0f || u + v > 1.0f)
            continue;
         const float t = Dot(e2, qv) / det;
         if (t > 1e-5f && t < bestT)
         {
            bestT = t;
            best = (int)f;
         }
      }
      return best;
   }

   float SegmentDistance(ImVec2 p, ImVec2 a, ImVec2 b)
   {
      const float dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy;
      const float t = len > 0.0f ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / len, 0.0f, 1.0f) : 0.0f;
      return std::hypot(p.x - a.x - dx * t, p.y - a.y - dy * t);
   }

   // A vertex can be picked when a face that faces the camera uses it.
   std::vector<unsigned char> EditVisiblePoints(const Mesh& m)
   {
      std::vector<unsigned char> vis(m.vertices.size(), 0);
      for (size_t f = 0; f < sEdit.front.size(); f++)
         if (sEdit.front[f])
            for (int k = 0; k < 3; k++)
               vis[m.indices[f * 3 + k]] = 1;
      return vis;
   }

   bool EditEdgeVisible(size_t e)
   {
      const int f0 = sEdit.edgeFaces[e * 2], f1 = sEdit.edgeFaces[e * 2 + 1];
      return (f0 >= 0 && sEdit.front[f0]) || (f1 >= 0 && sEdit.front[f1]);
   }

   // Selects what is under a click (or in a box), adding with Shift, taking
   // away with Ctrl (a box) or a Shift+click on something already selected.
   void EditSelect(EditMeshNode* node, const Mesh& m, ImVec2 a, ImVec2 b, bool box)
   {
      const ImGuiIO& io = ImGui::GetIO();
      const EditMesh::Selection& cur = node->Selected();
      std::vector<unsigned char> face(m.FaceCount(), 0), point(m.vertices.size(), 0);
      const bool keep = io.KeyShift || (box && io.KeyCtrl);
      if (keep)
      {
         if (cur.face.size() == face.size())
            face = cur.face;
         if (cur.point.size() == point.size())
            point = cur.point;
      }
      const ImVec2 lo(std::min(a.x, b.x), std::min(a.y, b.y)), hi(std::max(a.x, b.x), std::max(a.y, b.y));
      auto inBox = [&](const float* w) {
         ImVec2 s;
         return Project(w, s) && s.x >= lo.x && s.x <= hi.x && s.y >= lo.y && s.y <= hi.y;
      };
      // What the click or box hits: faces in face mode, else points.
      std::vector<unsigned char> hitFace(face.size(), 0), hitPoint(point.size(), 0);
      const std::vector<unsigned char> vis = EditVisiblePoints(m);
      if (sEdit.mode == 3)
      {
         if (box)
         {
            for (size_t f = 0; f < face.size(); f++)
            {
               if (!sEdit.front[f])
                  continue;
               float c[3];
               for (int k = 0; k < 3; k++)
                  c[k] = (sEdit.pos[m.indices[f * 3] * 3 + k] + sEdit.pos[m.indices[f * 3 + 1] * 3 + k] + sEdit.pos[m.indices[f * 3 + 2] * 3 + k]) / 3.0f;
               hitFace[f] = inBox(c);
            }
         }
         else if (const int f = EditPickFace(m, a); f >= 0)
            for (size_t g : EditMesh::FlatPatch(m, (size_t)f))
               hitFace[g] = 1;
      }
      else if (box)
      {
         for (size_t v = 0; v < point.size(); v++)
            hitPoint[v] = vis[v] && inBox(&sEdit.pos[v * 3]);
         if (sEdit.mode == 2)
         {
            // An edge is in the box when both its ends are.
            std::vector<unsigned char> ends(point.size(), 0);
            for (size_t e = 0; e * 2 < sEdit.edges.size(); e++)
               if (hitPoint[sEdit.edges[e * 2]] && hitPoint[sEdit.edges[e * 2 + 1]])
                  ends[sEdit.edges[e * 2]] = ends[sEdit.edges[e * 2 + 1]] = 1;
            hitPoint.swap(ends);
         }
      }
      else if (sEdit.mode == 1)
      {
         int best = -1;
         float bestD = 14.0f;
         for (size_t v = 0; v < point.size(); v++)
         {
            ImVec2 s;
            if (!vis[v] || !Project(&sEdit.pos[v * 3], s))
               continue;
            const float d = std::hypot(s.x - a.x, s.y - a.y);
            if (d < bestD)
            {
               bestD = d;
               best = (int)v;
            }
         }
         if (best >= 0)
            hitPoint[best] = 1;
      }
      else
      {
         int best = -1;
         float bestD = 10.0f;
         for (size_t e = 0; e * 2 < sEdit.edges.size(); e++)
         {
            ImVec2 sa, sb;
            if (!EditEdgeVisible(e) || !Project(&sEdit.pos[sEdit.edges[e * 2] * 3], sa) || !Project(&sEdit.pos[sEdit.edges[e * 2 + 1] * 3], sb))
               continue;
            const float d = SegmentDistance(a, sa, sb);
            if (d < bestD)
            {
               bestD = d;
               best = (int)e;
            }
         }
         if (best >= 0)
            hitPoint[sEdit.edges[best * 2]] = hitPoint[sEdit.edges[best * 2 + 1]] = 1;
      }
      // Every vertex of a hit point, so split corners go together.
      std::vector<unsigned char> hitIds(sEdit.point.empty() ? 0 : *std::max_element(sEdit.point.begin(), sEdit.point.end()) + 1, 0);
      for (size_t v = 0; v < point.size(); v++)
         if (hitPoint[v])
            hitIds[sEdit.point[v]] = 1;
      bool all = true, any = false;
      for (size_t f = 0; f < face.size(); f++)
         if (hitFace[f])
         {
            any = true;
            all = all && face[f];
         }
      for (size_t v = 0; v < point.size(); v++)
         if (hitIds[sEdit.point[v]])
         {
            any = true;
            all = all && point[v];
         }
      const bool off = (box && io.KeyCtrl) || (!box && io.KeyShift && any && all);
      for (size_t f = 0; f < face.size(); f++)
         if (hitFace[f])
            face[f] = !off;
      for (size_t v = 0; v < point.size(); v++)
         if (hitIds[sEdit.point[v]])
            point[v] = !off;
      PushUndoCheckpoint("Select in Edit Mode");
      node->ops = WithSelection(node->ops, SelectionLine(m, face, point));
   }

   // Starts G R S E I on the selection.
   void EditBegin(EditMeshNode* node, const Mesh& m, char op, ImVec2 mouse)
   {
      const EditMesh::Selection& sel = node->Selected();
      const bool needFaces = op == 'e' || op == 'i';
      bool any = false;
      float c[3] = { 0, 0, 0 }, n[3] = { 0, 0, 0 };
      std::vector<unsigned char> seen;
      int count = 0;
      for (size_t v = 0; v < sel.point.size() && v < sEdit.point.size(); v++)
         if (sel.point[v])
         {
            if (seen.size() <= (size_t)sEdit.point[v])
               seen.resize(sEdit.point[v] + 1, 0);
            if (seen[sEdit.point[v]])
               continue;
            seen[sEdit.point[v]] = 1;
            for (int k = 0; k < 3; k++)
               c[k] += sEdit.pos[v * 3 + k];
            count++;
         }
      for (size_t f = 0; f < sel.face.size(); f++)
         if (sel.face[f])
         {
            any = true;
            const float* a = &sEdit.pos[m.indices[f * 3] * 3];
            const float* b = &sEdit.pos[m.indices[f * 3 + 1] * 3];
            const float* d = &sEdit.pos[m.indices[f * 3 + 2] * 3];
            const float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, w[3] = { d[0] - a[0], d[1] - a[1], d[2] - a[2] };
            n[0] += u[1] * w[2] - u[2] * w[1];
            n[1] += u[2] * w[0] - u[0] * w[2];
            n[2] += u[0] * w[1] - u[1] * w[0];
         }
      if (count == 0 || (needFaces && !any))
         return;
      for (int k = 0; k < 3; k++)
         sEdit.pivot[k] = c[k] / (float)count;
      Normalize(n);
      std::copy(n, n + 3, sEdit.normal);
      static const char kOps[] = "grseifophbv";
      static const char* labels[] = { "Move in Edit Mode", "Rotate in Edit Mode", "Scale in Edit Mode", "Extrude in Edit Mode",
                                      "Inset in Edit Mode", "Shrink/Fatten in Edit Mode", "To Sphere in Edit Mode",
                                      "Push/Pull in Edit Mode", "Shear in Edit Mode", "Bend in Edit Mode", "Vertex Slide in Edit Mode" };
      const char* hit = std::strchr(kOps, op);
      PushUndoCheckpoint(labels[hit != nullptr ? hit - kOps : 0]);
      sEdit.op = op;
      sEdit.axis = -1;
      sEdit.plane = false;
      sEdit.readout.clear();
      sEdit.typed.clear();
      sEdit.start = mouse;
      sEdit.before = node->ops;
   }

   // Pixels per world unit along `dir` at the pivot, and that direction on screen.
   float ScreenAlong(const float dir[3], ImVec2& unit)
   {
      ImVec2 a, b;
      const float tip[3] = { sEdit.pivot[0] + dir[0], sEdit.pivot[1] + dir[1], sEdit.pivot[2] + dir[2] };
      if (!Project(sEdit.pivot, a) || !Project(tip, b))
         return 0.0f;
      const float len = std::hypot(b.x - a.x, b.y - a.y);
      if (len < 1e-3f)
         return 0.0f;
      unit = ImVec2((b.x - a.x) / len, (b.y - a.y) / len);
      return len;
   }

   // The running op's line for the mouse where it is.
   void EditUpdate(EditMeshNode* node, const Mat4& world, ImVec2 mouse)
   {
      const Mat4 inv = Mat4::Inverse(world);
      const float unit = UnitAt(sEdit.pivot);
      const ImVec2 md(mouse.x - sEdit.start.x, mouse.y - sEdit.start.y);
      ImVec2 pc;
      Project(sEdit.pivot, pc);
      const float axes[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
      const bool hasTyped = !sEdit.typed.empty() && sEdit.typed != "-";
      const float typed = hasTyped ? std::strtof(sEdit.typed.c_str(), nullptr) : 0.0f;
      char line[160] = "";
      if (sEdit.op == 'g')
      {
         float w[3];
         if (sEdit.axis >= 0 && sEdit.plane)
         {
            // The plane through the pivot without the axis: the point under the pointer now less the one under it at the start.
            float o0[3], d0[3], o1[3], d1[3], h0[3], h1[3];
            MouseRay(sEdit.start, o0, d0);
            MouseRay(mouse, o1, d1);
            const bool ok = PlaneHit(sEdit.pivot, axes[sEdit.axis], o0, d0, h0) && PlaneHit(sEdit.pivot, axes[sEdit.axis], o1, d1, h1);
            for (int k = 0; k < 3; k++)
               w[k] = ok ? h1[k] - h0[k] : 0.0f;
         }
         else if (sEdit.axis >= 0)
         {
            ImVec2 dir;
            const float px = ScreenAlong(axes[sEdit.axis], dir);
            const float t = px > 0.0f ? (md.x * dir.x + md.y * dir.y) / px : 0.0f;
            for (int k = 0; k < 3; k++)
               w[k] = axes[sEdit.axis][k] * t;
         }
         else
            for (int k = 0; k < 3; k++)
               w[k] = (sCam.right[k] * md.x - sCam.up[k] * md.y) * unit;
         float m[3];
         LinearBy(inv, w, m);
         if (hasTyped)
         {
            // A typed distance moves along the locked axis (X when none), in the mesh's own units.
            const int ax = sEdit.axis >= 0 && !sEdit.plane ? sEdit.axis : 0;
            for (int k = 0; k < 3; k++)
               m[k] = k == ax ? typed : 0.0f;
         }
         snprintf(line, sizeof(line), "move %s %s %s", UiFmt::G5(m[0]).c, UiFmt::G5(m[1]).c, UiFmt::G5(m[2]).c);
         // The op line stays in the engine's order (saved patches replay it); the readout is what the user sees.
         char shown[96];
         snprintf(shown, sizeof(shown), "Move   X %s   Y %s   Z %s", UiFmt::F3(m[0]).c, UiFmt::F3(-m[2]).c, UiFmt::F3(m[1]).c);
         sEdit.readout = shown;
      }
      else if (sEdit.op == 'r')
      {
         const float a0 = std::atan2(-(sEdit.start.y - pc.y), sEdit.start.x - pc.x);
         const float a1 = std::atan2(-(mouse.y - pc.y), mouse.x - pc.x);
         float deg = hasTyped ? typed : (a1 - a0) * 180.0f / kPi;
         // About the view axis toward the eye, or the locked axis turned to face it.
         float w[3] = { -sCam.fwd[0], -sCam.fwd[1], -sCam.fwd[2] };
         if (sEdit.axis >= 0)
         {
            std::copy(axes[sEdit.axis], axes[sEdit.axis] + 3, w);
            if (Dot(w, sCam.fwd) > 0.0f)
               deg = -deg;
         }
         float m[3];
         LinearBy(inv, w, m);
         Normalize(m);
         snprintf(line, sizeof(line), "rotate %s %s %s %s", UiFmt::G5(m[0]).c, UiFmt::G5(m[1]).c, UiFmt::G5(m[2]).c, UiFmt::G5(deg).c);
         char shown[96];
         snprintf(shown, sizeof(shown), "Rotate   %s about X %s  Y %s  Z %s", UiFmt::Deg(deg).c, UiFmt::F2(m[0]).c, UiFmt::F2(-m[2]).c, UiFmt::F2(m[1]).c);
         sEdit.readout = shown;
      }
      else if (sEdit.op == 's')
      {
         const float d0 = std::max(1.0f, std::hypot(sEdit.start.x - pc.x, sEdit.start.y - pc.y));
         const float f = hasTyped ? typed : std::hypot(mouse.x - pc.x, mouse.y - pc.y) / d0;
         float s[3] = { f, f, f };
         if (sEdit.axis >= 0)
            for (int k = 0; k < 3; k++)
               s[k] = (k == sEdit.axis) != sEdit.plane ? f : 1.0f;
         snprintf(line, sizeof(line), "scale %s %s %s", UiFmt::G5(s[0]).c, UiFmt::G5(s[1]).c, UiFmt::G5(s[2]).c);
         char shown[96];
         snprintf(shown, sizeof(shown), "Scale   X %s   Y %s   Z %s", UiFmt::F3(s[0]).c, UiFmt::F3(s[2]).c, UiFmt::F3(s[1]).c);
         sEdit.readout = shown;
      }
      else if (sEdit.op == 'e')
      {
         ImVec2 dir;
         const float px = ScreenAlong(sEdit.normal, dir);
         const float t = px > tok::view3d_t_limit ? (md.x * dir.x + md.y * dir.y) / px : -md.y * unit;
         const float d = hasTyped ? typed : t / WorldScale(world);
         snprintf(line, sizeof(line), "extrude %s", UiFmt::G5(d).c);
         sEdit.readout = std::string("Extrude   ") + std::to_string(d);
      }
      else if (sEdit.op == 'i')
      {
         const float d0 = std::hypot(sEdit.start.x - pc.x, sEdit.start.y - pc.y);
         const float d = std::hypot(mouse.x - pc.x, mouse.y - pc.y);
         const float in = hasTyped ? std::max(0.0f, typed) : std::max(0.0f, d0 - d) * unit / WorldScale(world);
         snprintf(line, sizeof(line), "inset %s", UiFmt::G5(in).c);
         sEdit.readout = std::string("Inset   ") + std::to_string(in);
      }
      else
      {
         // The deforms. Pointer distance from the pivot against where it started; the view's axes in the mesh's units.
         const float d0 = std::max(1.0f, std::hypot(sEdit.start.x - pc.x, sEdit.start.y - pc.y));
         const float d = std::hypot(mouse.x - pc.x, mouse.y - pc.y);
         float right[3], up[3], toEye[3];
         const float negFwd[3] = { -sCam.fwd[0], -sCam.fwd[1], -sCam.fwd[2] };
         LinearBy(inv, sCam.right, right);
         LinearBy(inv, sCam.up, up);
         LinearBy(inv, negFwd, toEye);
         Normalize(right);
         Normalize(up);
         Normalize(toEye);
         if (sEdit.op == 'f' || sEdit.op == 'p')
         {
            const float v = hasTyped ? typed : (sEdit.op == 'f' ? -md.y : d - d0) * unit / WorldScale(world);
            snprintf(line, sizeof(line), "%s %s", sEdit.op == 'f' ? "shrink" : "pushpull", UiFmt::G5(v).c);
            sEdit.readout = std::string(sEdit.op == 'f' ? "Shrink/Fatten   " : "Push/Pull   ") + UiFmt::F3(v).c;
         }
         else if (sEdit.op == 'o' || sEdit.op == 'v')
         {
            const float f = std::clamp(hasTyped ? typed : sEdit.op == 'o' ? 1.0f - d / d0 : std::hypot(md.x, md.y) / d0, 0.0f, 1.0f);
            if (sEdit.op == 'o')
               snprintf(line, sizeof(line), "tosphere %s", UiFmt::G5(f).c);
            else
            {
               const float w[3] = { sCam.right[0] * md.x - sCam.up[0] * md.y, sCam.right[1] * md.x - sCam.up[1] * md.y,
                                    sCam.right[2] * md.x - sCam.up[2] * md.y };
               float m[3];
               LinearBy(inv, w, m);
               snprintf(line, sizeof(line), "vslide %s %s %s %s", UiFmt::G5(m[0]).c, UiFmt::G5(m[1]).c, UiFmt::G5(m[2]).c, UiFmt::G5(f).c);
            }
            sEdit.readout = std::string(sEdit.op == 'o' ? "To Sphere   " : "Vertex Slide   ") + UiFmt::F3(f).c;
         }
         else if (sEdit.op == 'h')
         {
            const float f = hasTyped ? typed : md.x / d0;
            snprintf(line, sizeof(line), "shear %s %s %s %s %s %s %s", UiFmt::G5(right[0]).c, UiFmt::G5(right[1]).c, UiFmt::G5(right[2]).c,
                     UiFmt::G5(f).c, UiFmt::G5(up[0]).c, UiFmt::G5(up[1]).c, UiFmt::G5(up[2]).c);
            sEdit.readout = std::string("Shear   ") + UiFmt::F3(f).c;
         }
         else if (sEdit.op == 'b')
         {
            const float a0 = std::atan2(-(sEdit.start.y - pc.y), sEdit.start.x - pc.x);
            const float a1 = std::atan2(-(mouse.y - pc.y), mouse.x - pc.x);
            const float deg = hasTyped ? typed : (a1 - a0) * 180.0f / kPi;
            snprintf(line, sizeof(line), "bend %s %s %s %s %s %s %s", UiFmt::G5(toEye[0]).c, UiFmt::G5(toEye[1]).c, UiFmt::G5(toEye[2]).c,
                     UiFmt::G5(deg).c, UiFmt::G5(right[0]).c, UiFmt::G5(right[1]).c, UiFmt::G5(right[2]).c);
            sEdit.readout = std::string("Bend   ") + UiFmt::Deg(deg).c;
         }
      }
      node->ops = WithOp(sEdit.before, line);
   }

   // Draws the mesh's points, edges and selected faces, runs selection and
   // ops. Returns true while the mode owns the mouse and keys (navigation
   // still runs).
   // ui-content-begin: 3D viewport: scene guides, gizmos and handles drawn in the scene
   bool DrawEdit(ImDrawList* dl, Scene3DNode* scene, ImVec2 mouse, bool hovered)
   {
      Mat4 world;
      EditMeshNode* node = EditTarget(scene, world);
      if (node == nullptr)
         return false;
      const ImGuiIO& io = ImGui::GetIO();
      // Tab is locked to the node keyboard owner whenever nothing else uses it; the 3D View asks as that owner.
      auto pressed = [](ImGuiKey k) { return k == ImGuiKey_Tab ? ImGui::IsKeyPressed(k, ImGuiInputFlags_None, kKbTabOwner) : ImGui::IsKeyPressed(k, false); };
      const Mesh& m = node->GetMesh();
      if (node->MeshRevision() != sEdit.rev)
      {
         sEdit.rev = node->MeshRevision();
         EditRebuild(m);
      }
      EditFrame(m, world);
      const EditMesh::Selection& sel = node->Selected();
      const bool fits = sel.face.size() == m.FaceCount() && sel.point.size() == m.vertices.size();

      // Selected faces, then edges, then points (point mode).
      for (size_t f = 0; fits && f < sel.face.size(); f++)
      {
         ImVec2 a, b, c;
         if (sel.face[f] && sEdit.front[f] && Project(&sEdit.pos[m.indices[f * 3] * 3], a) &&
             Project(&sEdit.pos[m.indices[f * 3 + 1] * 3], b) && Project(&sEdit.pos[m.indices[f * 3 + 2] * 3], c))
            dl->AddTriangleFilled(a, b, c, Hex(kSelected, tok::view3d_arrow_alpha));
      }
      for (size_t e = 0; e * 2 < sEdit.edges.size(); e++)
      {
         if (!EditEdgeVisible(e))
            continue;
         const unsigned int va = sEdit.edges[e * 2], vb = sEdit.edges[e * 2 + 1];
         const bool on = fits && sel.point[va] && sel.point[vb];
         Line3D(dl, &sEdit.pos[va * 3], &sEdit.pos[vb * 3], on ? Hex(kSelected) : Hex(0x000000, tok::view3d_line3_d_alpha), on ? 2.0f : 1.0f);
      }
      if (sEdit.mode == 1)
      {
         const std::vector<unsigned char> vis = EditVisiblePoints(m);
         for (size_t v = 0; v < m.vertices.size(); v++)
         {
            ImVec2 s;
            if (vis[v] && Project(&sEdit.pos[v * 3], s))
               dl->AddCircleFilled(s, tok::view3d_edit_r, fits && sel.point[v] ? Hex(kSelected) : Hex(0x000000, tok::view3d_dot_alpha_lg));
         }
      }

      // The bar: Points Edges Faces, bottom left.
      bool onBar = false;
      {
         float x = sCam.mn.x + tok::space_3;
         const float y = sCam.mx.y - tok::view3d_y_span, h = ImGui::GetFontSize() + tok::space_2;
         const char* names[3] = { T("Points"), T("Edges"), T("Faces") };
         for (int i = 0; i < 3; i++)
         {
            const ImVec2 ts = ImGui::CalcTextSize(names[i]);
            const ImVec2 a(x, y), b(x + ts.x + tok::space_3_5, y + h);
            const bool hot = hovered && mouse.x >= a.x && mouse.x < b.x && mouse.y >= a.y && mouse.y < b.y;
            const bool on = sEdit.mode == i + 1;
            dl->AddRectFilled(a, b, Hex(on ? kSelected : 0x000000, hot || on ? tok::view3d_fill_alpha_lg : tok::view3d_fill_alpha_md), h * 0.5f);
            dl->AddText(ImVec2(a.x + tok::view3d_edit_gap, a.y + tok::space_1), Hex(tok::view3d_text_shade), names[i]);
            x = b.x + tok::space_1;
            onBar = onBar || hot;
            if (hot && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && sEdit.op == 0 && !on)
            {
               sEdit.mode = i + 1;
               if (fits)
                  node->ops = WithSelection(node->ops, SelectionLine(m, sel.face, sel.point));
            }
         }
      }
      int count = 0;
      for (unsigned char f : sel.face)
         count += f;
      char label[160];
      snprintf(label, sizeof(label), "Edit Mode   %d ops   %s faces", node->OpCount(), UiFmt::Count((long long)(count)).c);
      if (sEdit.op != 0 && !sEdit.readout.empty())
      {
         const char* axisName[3] = { "X", "Z", "Y" };   // by engine index
         const std::string lock = sEdit.axis < 0 ? "" : std::string("   ") + (sEdit.plane ? "not " : "only ") + axisName[sEdit.axis];
         snprintf(label, sizeof(label), "%s%s", sEdit.readout.c_str(), lock.c_str());
      }
      dl->AddText(ImVec2(sCam.mn.x + tok::space_3, sCam.mx.y - tok::view3d_text_y), Hex(kActive), node->CookWarning().empty() ? label : node->CookWarning().c_str());

      if (sEdit.op != 0)
      {
         if (pressed(ImGuiKey_Escape) || MenuParts::RightPressed())
         {
            node->ops = sEdit.before;
            sEdit.op = 0;
            return true;
         }
         // The scene is Y-up, drawn Z-up: the Z key is the vertical axis (index 1), as in object mode.
         const ImGuiKey axisKeys[3] = { ImGuiKey_X, ImGuiKey_Z, ImGuiKey_Y };
         for (int k = 0; k < 3 && (sEdit.op == 'g' || sEdit.op == 'r' || sEdit.op == 's'); k++)
            if (pressed(axisKeys[k]))
            {
               const bool asPlane = io.KeyShift && sEdit.op != 'r';
               const bool again = sEdit.axis == k && sEdit.plane == asPlane;
               sEdit.axis = again ? -1 : k;
               sEdit.plane = !again && asPlane;
            }
         // Typed amount, as in object mode: digits, one point, a leading minus, Backspace.
         for (int i = 0; i < 10; i++)
            if (pressed((ImGuiKey)(ImGuiKey_0 + i)) || pressed((ImGuiKey)(ImGuiKey_Keypad0 + i)))
               sEdit.typed += (char)('0' + i);
         if ((pressed(ImGuiKey_Period) || pressed(ImGuiKey_KeypadDecimal)) && sEdit.typed.find('.') == std::string::npos)
            sEdit.typed += '.';
         if ((pressed(ImGuiKey_Minus) || pressed(ImGuiKey_KeypadSubtract)) && sEdit.typed.empty())
            sEdit.typed = "-";
         if (pressed(ImGuiKey_Backspace) && !sEdit.typed.empty())
            sEdit.typed.pop_back();
         EditUpdate(node, world, mouse);
         ImVec2 pc;
         if (sEdit.op != 'g' && sEdit.op != 'v' && Project(sEdit.pivot, pc))
            dl->AddLine(pc, mouse, Hex(kWire, tok::view3d_edit_line_alpha));
         if (pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter) || ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            sEdit.op = 0;
         return true;
      }

      // A press becomes a click or, dragged past a few pixels, a box.
      if (sEdit.pressed)
      {
         const bool boxing = std::hypot(mouse.x - sEdit.pressAt.x, mouse.y - sEdit.pressAt.y) > tok::view3d_boxing_limit;
         if (boxing)
         {
            const ImVec2 lo(std::min(mouse.x, sEdit.pressAt.x), std::min(mouse.y, sEdit.pressAt.y));
            const ImVec2 hi(std::max(mouse.x, sEdit.pressAt.x), std::max(mouse.y, sEdit.pressAt.y));
            dl->AddRectFilled(lo, hi, Hex(tok::view3d_text_shade, tok::view3d_fill_alpha_sm));
            dl->AddRect(lo, hi, Hex(tok::view3d_text_shade, tok::view3d_outline_alpha));
         }
         if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
         {
            sEdit.pressed = false;
            EditSelect(node, m, sEdit.pressAt, mouse, boxing);
         }
         return true;
      }
      if (!hovered || io.WantTextInput)
         return true;
      const bool command = io.KeyCtrl || io.KeySuper;
      if ((!command && !io.KeyShift && pressed(ImGuiKey_Tab)) || pressed(ImGuiKey_Escape))
      {
         sEdit.on = false;
         return true;
      }
      // Deforms, Blender's keys: Alt+S Shrink/Fatten, Shift+Alt+S To Sphere, Shift+Ctrl+Alt+S Shear, Shift+W Bend,
      // Shift+V Vertex Slide; Push/Pull from the Object menu.
      {
         char deform = sEdit.queued;
         sEdit.queued = 0;
         if (io.KeyAlt && pressed(ImGuiKey_S))
            deform = !io.KeyShift ? 'f' : io.KeyCtrl ? 'h' : 'o';
         else if (io.KeyShift && !command && !io.KeyAlt && pressed(ImGuiKey_W))
            deform = 'b';
         else if (io.KeyShift && !command && !io.KeyAlt && pressed(ImGuiKey_V))
            deform = 'v';
         if (deform != 0)
         {
            EditBegin(node, m, deform, mouse);
            return true;
         }
      }
      if (!command && !io.KeyShift)
      {
         const ImGuiKey modes[3] = { ImGuiKey_1, ImGuiKey_2, ImGuiKey_3 };
         for (int i = 0; i < 3 && !io.KeyAlt; i++)
            if (pressed(modes[i]) && sEdit.mode != i + 1)
            {
               sEdit.mode = i + 1;
               if (fits)
                  node->ops = WithSelection(node->ops, SelectionLine(m, sel.face, sel.point));
            }
         if (pressed(ImGuiKey_A))
         {
            PushUndoCheckpoint("Select in Edit Mode");
            node->ops = WithSelection(node->ops, io.KeyAlt ? std::string(sEdit.mode == 3 ? "sel f" : "sel v") : std::string("sel all"));
         }
         if (!io.KeyAlt)
         {
            const struct { ImGuiKey key; char op; } ops[] = { { ImGuiKey_G, 'g' }, { ImGuiKey_R, 'r' }, { ImGuiKey_S, 's' },
                                                              { ImGuiKey_E, 'e' }, { ImGuiKey_I, 'i' } };
            for (const auto& o : ops)
               if (pressed(o.key))
               {
                  EditBegin(node, m, o.op, mouse);
                  return true;
               }
            if ((pressed(ImGuiKey_X) || pressed(ImGuiKey_Delete)) && fits &&
                std::find(sel.face.begin(), sel.face.end(), 1) != sel.face.end())
            {
               PushUndoCheckpoint("Delete in Edit Mode");
               node->ops = WithOp(node->ops, "delete");
            }
         }
      }
      if (!onBar && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
      {
         sEdit.pressed = true;
         sEdit.pressAt = mouse;
      }
      return true;
   }
   // ui-content-end

   // The camera as a frustum, the shape of what it will render.
   // ui-content-begin: 3D viewport: scene guides, gizmos and handles drawn in the scene
   void DrawCameraShape(ImDrawList* dl, Scene3DNode* scene, const Item& it, ImU32 col)
   {
      Mat4 view;
      float eye[3];
      CameraNode* lens = nullptr;
      if (!scene->ItemCamera(it, view, eye, &lens) || lens == nullptr)
         return;
      const Mat4 world = Mat4::Inverse(view);
      const float aspect = (float)std::max(1, scene->GetOutputWidth()) / (float)std::max(1, scene->GetOutputHeight());
      const float depth = std::max(0.01f, lens->displaySize);
      const bool ortho = lens->projection != 0;
      const float h = ortho ? lens->orthoHeight : depth * std::tan(lens->fov * 0.5f * kPi / tok::view3d_camera_shape_ratio), w = h * aspect;
      float c[4][3];
      const float xs[4] = { -w, w, w, -w }, ys[4] = { -h, -h, h, h };
      for (int i = 0; i < 4; i++)
      {
         const float big = std::max(w, h) * tok::view3d_big_ratio;
         const float p[3] = { xs[i] + lens->shiftX * big, ys[i] + lens->shiftY * big, -depth };
         TransformBy(world, p, c[i]);
         const float flat[3] = { p[0], p[1], 0.0f };
         float from[3];
         TransformBy(world, flat, from);
         Line3D(dl, ortho ? from : eye, c[i], col);
      }
      for (int i = 0; i < 4; i++)
         Line3D(dl, c[i], c[(i + 1) % 4], col, 1.5f);
      float tri[3][3];
      const float tx[3] = { -w * 0.5f, w * 0.5f, 0.0f }, ty[3] = { h * tok::view3d_camera_shape_scale_sm, h * tok::view3d_camera_shape_scale_sm, h * tok::view3d_camera_shape_scale_lg };
      for (int i = 0; i < 3; i++)
      {
         const float p[3] = { tx[i], ty[i], -depth };
         TransformBy(world, p, tri[i]);
      }
      ImVec2 s[3];
      if (Project(tri[0], s[0]) && Project(tri[1], s[1]) && Project(tri[2], s[2]))
      {
         if (it.id == scene->activeCamera)
            dl->AddTriangleFilled(s[0], s[1], s[2], col);
         else
            dl->AddTriangle(s[0], s[1], s[2], col);
      }
      if (lens->showMist)   // where the Mist pass starts and where it is full
      {
         auto along = [&](float d, float out[3]) { const float p[3] = { 0.0f, 0.0f, -d }; TransformBy(world, p, out); };
         const Render3DNode& look = scene->Look();
         float a[3], b[3];
         along(look.mistStart, a);
         along(look.mistStart + look.mistDepth, b);
         const ImU32 mist = Hex(tok::view3d_mist_shade, tok::view3d_mist_alpha);
         Line3D(dl, a, b, mist);
         ImVec2 sa, sb;
         if (Project(a, sa))
            dl->AddCircleFilled(sa, tok::view3d_camera_shape_r, mist);
         if (Project(b, sb))
            dl->AddCircle(sb, tok::view3d_camera_shape_ring_r, mist, tok::view3d_camera_shape_segments, tok::view3d_camera_shape_stroke);
      }
      if (lens->showLimits)   // the clip range along the view, and where it focuses
      {
         auto along = [&](float d, float out[3]) { const float p[3] = { 0.0f, 0.0f, -d }; TransformBy(world, p, out); };
         float n[3], f[3];
         along(lens->nearPlane, n);
         along(lens->farPlane, f);
         const ImU32 limit = Hex(tok::view3d_camera_shape_shade, tok::view3d_mist_alpha);
         Line3D(dl, n, f, limit);
         ImVec2 sn, sf;
         if (Project(n, sn))
            dl->AddCircleFilled(sn, tok::view3d_camera_shape_r, limit);
         if (Project(f, sf))
            dl->AddCircleFilled(sf, tok::view3d_camera_shape_r, limit);
         if (it.id == scene->activeCamera && scene->settings.fStop > 0.0f)
         {
            float fp[3];
            ImVec2 sp;
            along(scene->Look().focusDistance, fp);
            if (Project(fp, sp))
            {
               dl->AddLine(ImVec2(sp.x - tok::space_1_25, sp.y - tok::space_1_25), ImVec2(sp.x + tok::space_1_25, sp.y + tok::space_1_25), limit, tok::view3d_camera_shape_stroke);
               dl->AddLine(ImVec2(sp.x - tok::space_1_25, sp.y + tok::space_1_25), ImVec2(sp.x + tok::space_1_25, sp.y - tok::space_1_25), limit, tok::view3d_camera_shape_stroke);
            }
         }
      }
   }
   // ui-content-end

   // A light drawn as what it does: rays, a cone, a panel, each pointing where it shines.
   // ui-content-begin: 3D viewport: scene guides, gizmos and handles drawn in the scene
   void DrawLightShape(ImDrawList* dl, Scene3DNode* scene, const Item& it, const float p[3], ImU32 col)
   {
      GraphNode* gn = FindNodeByUid(it.uid);
      auto* light = gn != nullptr ? dynamic_cast<LightNode*>(gn->node.get()) : nullptr;
      ImVec2 s;
      if (light == nullptr || !Project(p, s))
         return;
      float aim[3];
      if (!scene->ItemLightAim(it, aim))
         return;
      const int type = light->type;
      dl->AddCircleFilled(s, tok::view3d_light_shape_r, ImGui::ColorConvertFloat4ToU32(ImVec4(light->color[0], light->color[1], light->color[2], 1.0f)), tok::view3d_light_shape_segments);
      dl->AddCircle(s, tok::view3d_light_shape_ring_r, col, tok::view3d_ring_segments_md, tok::view3d_light_shape_stroke);
      if (type != 4 && type != 5)
         for (int i = 0; i < 8; i++)
         {
            const float a = (float)i / 8.0f * 2.0f * kPi, cs = std::cos(a), sn = std::sin(a);
            dl->AddLine(ImVec2(s.x + cs * tok::view3d_light_shape_ratio, s.y + sn * tok::view3d_light_shape_ratio), ImVec2(s.x + cs * tok::view3d_line_x_lg, s.y + sn * tok::view3d_line_x_lg), col);
         }
      float u[3], v[3];
      const float ref[3] = { std::abs(aim[1]) > 0.9f ? 1.0f : 0.0f, std::abs(aim[1]) > 0.9f ? 0.0f : 1.0f, 0.0f };
      Cross(aim, ref, u);
      Normalize(u);
      Cross(u, aim, v);
      if (type == 0 || type == 2 || type == 5)
      {
         const float tip[3] = { p[0] + aim[0] * 1.5f, p[1] + aim[1] * 1.5f, p[2] + aim[2] * 1.5f };
         Line3D(dl, p, tip, col);
      }
      if (type == 4)
      {
         const float len = 1.0f, r = len * std::tan(light->spotAngle * kPi / tok::view3d_tan_scale);
         // Inner ring where the blend ends, as the shader's smoothstep places it.
         const float cosOuter = std::cos(light->spotAngle * kPi / 180.0f);
         const float cosInner = std::min(1.0f, cosOuter + (1.0f - cosOuter) * light->spotPenumbra);
         const float blend = len * std::tan(std::acos(cosInner));
         float prev[3], prevIn[3];
         for (int i = 0; i <= 32; i++)
         {
            const float a = (float)i / 32.0f * 2.0f * kPi, sq = SpotSide(light, a), cs = std::cos(a) * sq, sn = std::sin(a) * sq;
            float q[3], in[3];
            for (int k = 0; k < 3; k++)
            {
               const float base = p[k] + aim[k] * len;
               q[k] = base + (u[k] * cs + v[k] * sn) * r;
               in[k] = base + (u[k] * cs + v[k] * sn) * blend;
            }
            if (i > 0)
            {
               Line3D(dl, prev, q, col);
               Line3D(dl, prevIn, in, col & tok::view3d_light_shape_alpha_mask);
            }
            if (i % 8 == 0 && i < 32)
               Line3D(dl, p, q, col);
            std::copy(q, q + 3, prev);
            std::copy(in, in + 3, prevIn);
         }
      }
      if (type == 4 && light->showCone)   // the whole volume the spot lights, as a faint shell
      {
         const float len = light->useCutoff ? light->cutoffDistance : std::max(0.05f, light->distance);
         const float r = len * std::tan(light->spotAngle * kPi / tok::view3d_tan_scale);
         const ImU32 fill = (col & 0x00FFFFFF) | tok::view3d_fill_alpha;
         ImVec2 prev;
         bool prevOk = false;
         for (int i = 0; i <= 32; i++)
         {
            const float a = (float)i / 32.0f * 2.0f * kPi, sq = SpotSide(light, a), cs = std::cos(a) * sq, sn = std::sin(a) * sq;
            float q[3];
            for (int k = 0; k < 3; k++)
               q[k] = p[k] + aim[k] * len + (u[k] * cs + v[k] * sn) * r;
            ImVec2 qs;
            const bool ok = Project(q, qs);
            if (ok && prevOk)
            {
               dl->AddTriangleFilled(s, prev, qs, fill);
               dl->AddLine(prev, qs, col & tok::view3d_light_shape_alpha_mask);  // ui-audit-ok: mask (channel mask / bit packing, not a colour value)
            }
            prev = qs;
            prevOk = ok;
         }
      }
      if (type == 5)
      {
         const float hw = light->areaWidth * 0.5f, hh = light->areaHeight * 0.5f;
         // The outline: four corners, or 32 points round the ellipse a disc light fills.
         const int nPts = light->areaShape == 1 ? 32 : 4;
         float c[32][3];
         for (int i = 0; i < nPts; i++)
         {
            float x, y;
            if (nPts == 4) { x = (i == 1 || i == tok::view3d_light_shape_limit) ? hw : -hw; y = i < tok::view3d_y_limit ? -hh : hh; }
            else { const float a = tok::view3d_a_ratio * float(i) / float(nPts); x = std::cos(a) * hw; y = std::sin(a) * hh; }
            for (int k = 0; k < 3; k++)
               c[i][k] = p[k] + u[k] * x + v[k] * y;
         }
         for (int i = 0; i < nPts; i++)
            Line3D(dl, c[i], c[(i + 1) % nPts], col, 1.5f);
      }
      if (type == 1 || type == 4 || type == 5)
      {
         const float ground[3] = { p[0], 0.0f, p[2] };
         Line3D(dl, p, ground, col & tok::view3d_line3_d_mask);
      }
   }
   // ui-content-end

   // Axis directions the handles point along: the orientation, except scale, which is the item's own.
   void HandleAxis(Scene3DNode* scene, int a, float out[3])
   {
      static const Item kNone;
      const Item* it = sSel.empty() ? nullptr : scene->FindItem(sSel.back());
      OrientAxis(it != nullptr ? *it : kNone, sTool == 3 ? 1 : sSet->orientation, a, out);
   }

   // Draws the tool's handles at the selection and says which one the mouse is on.
   // ui-content-begin: 3D viewport: scene guides, gizmos and handles drawn in the scene
   int DrawGizmo(ImDrawList* dl, Scene3DNode* scene, const float at[3], ImVec2 mouse, bool active)
   {
      ImVec2 c;
      if (sTool == 0 || !Project(at, c))
         return -1;
      const float len = UnitAt(at) * kGizmoPx * gView3DPrefs.gizmoSize / tok::view3d_len_ratio;
      int hot = -1;
      float best = 9.0f;
      const ImU32 white = Hex(kHotHandle);
      auto tone = [&](int id, int a, float alpha = 1.0f) { return sHot == id ? white : AxisColor(a, alpha); };
      float axes[3][3];
      for (int a = 0; a < 3; a++)
         HandleAxis(scene, a, axes[a]);

      if (sTool == 2)
      {
         for (int a = 0; a < 3; a++)
         {
            float ua[3], va[3];
            Cross(axes[a], axes[(a + 1) % 3], ua);
            std::copy(axes[(a + 1) % 3], axes[(a + 1) % 3] + 3, va);
            ImVec2 prev;
            bool prevOk = false;
            for (int i = 0; i <= 64; i++)
            {
               const float t = (float)i / 64.0f * 2.0f * kPi;
               float p[3], off[3];
               for (int k = 0; k < 3; k++)
               {
                  off[k] = (ua[k] * std::cos(t) + va[k] * std::sin(t)) * len;
                  p[k] = at[k] + off[k];
               }
               ImVec2 s;
               const bool ok = Project(p, s);
               const bool front = Dot(off, sCam.fwd) <= 0.0f;
               if (ok && prevOk)
               {
                  dl->AddLine(prev, s, tone(a, a, front ? tok::view3d_tone_alpha_lg : tok::view3d_tone_alpha_sm), front ? tok::view3d_gizmo_stroke : tok::view3d_ring_stroke);
                  const float dist = SegDist(mouse, prev, s);
                  if (front && dist < best)
                  {
                     best = dist;
                     hot = a;
                  }
               }
               prev = s;
               prevOk = ok;
            }
         }
         const float r = kGizmoPx * tok::view3d_gizmo_scale;
         dl->AddCircle(c, r, sHot == tok::view3d_ring_limit ? white : Hex(kHotHandle, tok::view3d_ring_alpha_sm), tok::view3d_gizmo_segments, tok::view3d_ring_stroke);
         const float dist = std::abs(std::hypot(mouse.x - c.x, mouse.y - c.y) - r);
         if (dist < best)
            hot = 3;
         return active ? hot : -1;
      }

      // The plane squares, for the tool that moves; the two axes either side of each.
      if (sTool == 1)
         for (int n = 0; n < 3; n++)
         {
            if (std::abs(Dot(axes[n], sCam.fwd)) < 0.14f)
               continue;
            const float* u = axes[(n + 1) % 3];
            const float* v = axes[(n + 2) % 3];
            const float lo = len * 0.3f, hi = len * 0.46f;
            const float uv[4][2] = { { lo, lo }, { hi, lo }, { hi, hi }, { lo, hi } };
            ImVec2 q[4];
            bool ok = true;
            for (int i = 0; i < 4; i++)
            {
               const float p[3] = { at[0] + u[0] * uv[i][0] + v[0] * uv[i][1], at[1] + u[1] * uv[i][0] + v[1] * uv[i][1],
                                    at[2] + u[2] * uv[i][0] + v[2] * uv[i][1] };
               ok = ok && Project(p, q[i]);
            }
            if (!ok)
               continue;
            dl->AddConvexPolyFilled(q, tok::view3d_fill_num_points, sHot == tok::view3d_gizmo_gap + n ? white : AxisColor(n, tok::view3d_axis_color_alpha_md));
            if (ImTriangleContainsPoint(q[0], q[1], q[2], mouse) || ImTriangleContainsPoint(q[0], q[2], q[3], mouse))
            {
               hot = 4 + n;
               best = 0.0f;
            }
         }

      for (int a = 0; a < 3; a++)
      {
         const float fade = 1.0f - std::clamp((std::abs(Dot(axes[a], sCam.fwd)) - tok::view3d_gizmo_inset) / tok::view3d_gizmo_v, 0.0f, 1.0f);
         if (fade <= 0.0f)
            continue;
         const float tip[3] = { at[0] + axes[a][0] * len, at[1] + axes[a][1] * len, at[2] + axes[a][2] * len };
         ImVec2 s;
         if (!Project(tip, s))
            continue;
         const float dx = s.x - c.x, dy = s.y - c.y, l = std::max(1.0f, std::hypot(dx, dy));
         const ImVec2 dir(dx / l, dy / l), side(-dy / l, dx / l);
         const ImU32 col = tone(a, a, fade);
         dl->AddLine(ImVec2(c.x + dir.x * tok::view3d_gizmo_ratio, c.y + dir.y * tok::view3d_gizmo_ratio), s, col, tok::view3d_gizmo_stroke);
         if (sTool == 1)
            dl->AddTriangleFilled(ImVec2(s.x + dir.x * tok::view3d_arrow_x_lg, s.y + dir.y * tok::view3d_arrow_x_lg), ImVec2(s.x + side.x * tok::view3d_arrow_x_sm, s.y + side.y * tok::view3d_arrow_x_sm),
                                  ImVec2(s.x - side.x * tok::view3d_arrow_x_sm, s.y - side.y * tok::view3d_arrow_x_sm), col);
         else
            dl->AddRectFilled(ImVec2(s.x - tok::space_1_25, s.y - tok::space_1_25), ImVec2(s.x + tok::space_1_25, s.y + tok::space_1_25), col);
         const float dist = SegDist(mouse, c, ImVec2(s.x + dir.x * tok::view3d_arrow_x_lg, s.y + dir.y * tok::view3d_arrow_x_lg));
         if (dist < best && std::hypot(mouse.x - c.x, mouse.y - c.y) > tok::view3d_gizmo_limit)
         {
            best = dist;
            hot = a;
         }
      }
      dl->AddCircle(c, tok::view3d_gizmo_r, sHot == tok::view3d_ring_limit ? white : Hex(kHotHandle, tok::view3d_ring_alpha_md), tok::view3d_ring_segments_md, tok::view3d_ring_stroke);
      if (std::hypot(mouse.x - c.x, mouse.y - c.y) <= tok::view3d_gizmo_limit_sm)
         hot = 3;
      return active ? hot : -1;
   }
   // ui-content-end

   // Top right: the three axes as they stand now. Click a ball for that view, drag to orbit.
   // ui-content-begin: 3D viewport: scene guides, gizmos and handles drawn in the scene
   int DrawNavGizmo(ImDrawList* dl, ImVec2 mn, ImVec2 mx, ImVec2 mouse, bool hovered, bool& onDisc)
   {
      const float pad = tok::view3d_pad_ratio * gView3DPrefs.miniSize / tok::view3d_nav_gizmo_scale_lg;
      const ImVec2 c(mx.x - pad, mn.y + pad);
      const float r = tok::view3d_nav_gizmo_scale_sm * gView3DPrefs.miniSize / tok::view3d_nav_gizmo_scale_lg;
      const float ballK = gView3DPrefs.gizmoNavSize / tok::view3d_ball_k_ratio;
      hovered = hovered && gView3DPrefs.miniAxes == 2;
      const int firstVtx = dl->VtxBuffer.Size;
      onDisc = hovered && std::hypot(mouse.x - c.x, mouse.y - c.y) < r + tok::space_3;
      if (onDisc || sNavDrag)
         dl->AddCircleFilled(c, r + tok::space_3, Hex(kHotHandle, tok::view3d_dot_alpha_xs), tok::view3d_nav_gizmo_segments);
      struct Ball { float depth; ImVec2 at; int axis; bool neg; };
      std::vector<Ball> balls;
      for (int a = 0; a < 3; a++)
      {
         const float sign = a == 2 ? -1.0f : 1.0f;   // display +Y looks down engine -Z
         const float dir[3] = { a == 0 ? 1.0f : 0.0f, a == 1 ? 1.0f : 0.0f, a == 2 ? sign : 0.0f };
         const ImVec2 offs(Dot(dir, sCam.right) * r, -Dot(dir, sCam.up) * r);
         const float depth = Dot(dir, sCam.fwd);
         balls.push_back({ depth, ImVec2(c.x + offs.x, c.y + offs.y), a, false });
         balls.push_back({ -depth, ImVec2(c.x - offs.x, c.y - offs.y), a, true });
      }
      std::sort(balls.begin(), balls.end(), [](const Ball& x, const Ball& y) { return x.depth > y.depth; });
      int hit = -1;
      for (const Ball& b : balls)
      {
         const bool hot = onDisc && std::hypot(mouse.x - b.at.x, mouse.y - b.at.y) < tok::view3d_hot_limit;
         if (hot)
            hit = b.axis * 2 + ((b.neg != (b.axis == 2)) ? 1 : 0);   // ViewAxis counts engine sides  // ui-audit-ok: index (axis index)
         const float size = (b.neg ? tok::view3d_nav_gizmo_sm : tok::view3d_nav_gizmo_lg) * ballK;
         if (b.neg)
         {
            dl->AddCircleFilled(b.at, size, AxisColor(b.axis, hot ? tok::view3d_axis_color_alpha_lg : tok::view3d_axis_color_alpha_sm), tok::view3d_dot_segments);
            dl->AddCircle(b.at, size, AxisColor(b.axis), tok::view3d_dot_segments, tok::view3d_nav_gizmo_stroke);
            continue;
         }
         dl->AddLine(c, b.at, AxisColor(b.axis), tok::view3d_line_stroke_lg);
         dl->AddCircleFilled(b.at, size, hot ? Hex(kHotHandle) : AxisColor(b.axis), tok::view3d_dot_segments);
         const char label[2] = { (char)('X' + kDisp[b.axis]), 0 };
         const ImVec2 ts = ImGui::CalcTextSize(label);
         dl->AddText(ImVec2(b.at.x - ts.x * 0.5f, b.at.y - ts.y * 0.5f), Hex(0x000000), label);
      }
      for (int i = firstVtx; i < dl->VtxBuffer.Size; i++)
      {
         ImU32& col = dl->VtxBuffer[i].col;
         const ImU32 al = (ImU32)(((col >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(gView3DPrefs.miniBright, 0.0f, 1.0f));
         col = (col & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
      }
      return hit;
   }
   // ui-content-end

   // Nearest item under the ray. Cameras and lights go by their marker and win, being
   // small; geometry goes by its box, hit by the ray itself.
   // Everything under the pointer, nearest first: markers, then boxes.
   // Clicking again on the same spot steps to the next one back, as in Blender.
   ImVec2 sPickAt(-tok::view3d_pick_at_inset, -tok::view3d_y);
   int sPicked = 0;

   std::vector<int> PickHits(Scene3DNode* scene, ImVec2 mouse)
   {
      std::vector<std::pair<float, int>> markers, boxes;
      float o[3], d[3];
      MouseRay(mouse, o, d);
      for (const Item& it : scene->Items())
      {
         float p[3], lo[3], hi[3];
         ImVec2 s;
         if (!Pickable(scene, it) || (it.id == scene->activeCamera && sCameraView))
            continue;
         if (scene->ItemPoint(it, p))
         {
            const float depth = (p[0] - sCam.eye[0]) * sCam.fwd[0] + (p[1] - sCam.eye[1]) * sCam.fwd[1] + (p[2] - sCam.eye[2]) * sCam.fwd[2];
            if (Project(p, s) && std::hypot(mouse.x - s.x, mouse.y - s.y) < tok::view3d_pick_limit)
               markers.push_back({ depth, it.id });
         }
         else if (scene->ItemBounds(it.id, lo, hi))
         {
            float near = -1e30f, far = 1e30f;
            for (int k = 0; k < 3 && near <= far; k++)
            {
               if (std::abs(d[k]) < 1e-6f)
               {
                  if (o[k] < lo[k] || o[k] > hi[k])
                     far = -1e30f;
                  continue;
               }
               const float a0 = (lo[k] - o[k]) / d[k], b0 = (hi[k] - o[k]) / d[k];
               near = std::max(near, std::min(a0, b0));
               far = std::min(far, std::max(a0, b0));
            }
            if (near <= far && far >= 0.0f)
               boxes.push_back({ std::max(near, 0.0f), it.id });
         }
      }
      std::sort(markers.begin(), markers.end());
      std::sort(boxes.begin(), boxes.end());
      std::vector<int> hits;
      for (const auto& m : markers) hits.push_back(m.second);
      for (const auto& m : boxes) hits.push_back(m.second);
      return hits;
   }

   int Pick(Scene3DNode* scene, ImVec2 mouse, bool cycle)
   {
      const std::vector<int> hits = PickHits(scene, mouse);
      if (hits.empty())
         return 0;
      int pick = hits[0];
      if (cycle)
      {
         const bool same = std::hypot(mouse.x - sPickAt.x, mouse.y - sPickAt.y) < std::max(tok::view3d_same_limit, ImGui::GetIO().MouseDragThreshold);   // Input > Move threshold
         const auto at = std::find(hits.begin(), hits.end(), sPicked);
         if (same && at != hits.end() && Selected(sPicked))
            pick = *(at + 1 == hits.end() ? hits.begin() : at + 1);
         sPickAt = mouse;
         sPicked = pick;
      }
      return pick;
   }

   void DrawOverlayText(ImDrawList* dl, Scene3DNode* scene, ImVec2 mn)
   {
      const char* names[6] = { T("Right Orthographic"), T("Left Orthographic"), T("Top Orthographic"),
                               T("Bottom Orthographic"), T("Front Orthographic"), T("Back Orthographic") };
      const char* view = sCameraView ? (sCam.ortho ? T("Camera Orthographic") : T("Camera Perspective"))
                         : sViewName >= 0 && sOrtho ? names[sViewName]
                         : sOrtho ? T("User Orthographic") : T("User Perspective");
      float y = mn.y + tok::space_2;
      auto line = [&](const std::string& text, float alpha)
      {
         // ui-content-begin: 3D viewport: the stats over the scene
         dl->AddText(ImVec2(mn.x + tok::space_3, y), Hex(tok::view3d_text_shade, alpha), text.c_str());
         // ui-content-end
         y += ImGui::GetTextLineHeightWithSpacing();
      };
      if (sSet->stats)
      {
         int cams = 0, lights = 0, geo = 0;
         for (const Item& it : scene->Items())
         {
            if (!Shown(it))
               continue;
            const Kind k = scene->ItemKind(it);
            (k == Kind::Camera ? cams : k == Kind::Light ? lights : geo)++;
         }
         char text[96];
         snprintf(text, sizeof(text), T("Objects %d/%d   Cameras %d   Lights %d"), (int)sSel.size(), geo + cams + lights, cams, lights);
         // ui-content-begin: 3D viewport: the stats over the scene
         dl->AddText(ImVec2(mn.x + tok::space_3, mn.y + tok::space_2 + (sSet->textInfo ? ImGui::GetTextLineHeightWithSpacing() * tok::view3d_overlay_text_ratio : 0.0f)),
                     Hex(tok::view3d_text_shade, tok::view3d_text_alpha_md), text);
         // ui-content-end
      }
      if (sSet->showPerf || sSet->showFps)
      {
         char text[64];
         const float fps = ImGui::GetIO().Framerate;
         if (sSet->showPerf && sSet->showFps)
            snprintf(text, sizeof(text), "%s fps   %s", UiFmt::F0(fps).c, UiFmt::Ms(1000.0f / std::max(1.0f, fps)).c);
         else if (sSet->showPerf)
            snprintf(text, sizeof(text), "%s", UiFmt::Ms(1000.0f / std::max(1.0f, fps)).c);
         else
            snprintf(text, sizeof(text), "%s fps", UiFmt::F0(fps).c);
         // ui-content-begin: 3D viewport: the stats over the scene
         dl->AddText(ImVec2(sCam.mx.x - ImGui::CalcTextSize(text).x - tok::space_3, mn.y + tok::space_2), Hex(tok::view3d_text_shade, tok::view3d_text_alpha_md), text);
         // ui-content-end
      }
      if (!sSet->textInfo)
         return;
      line(sLocal.empty() ? std::string(view) : std::string(view) + " " + T("(Local)"), 0.9f);
      if (sSel.size() == 1)
      {
         if (const Item* it = scene->FindItem(sSel[0]))
            line(ItemName(*it), 0.6f);
      }
      else if (sSel.size() > 1)
      {
         char text[48];
         snprintf(text, sizeof(text), T("%d selected"), (int)sSel.size());
         line(text, 0.6f);
      }
      if (scene->ClippedDraws() > 0)
      {
         char text[64];
         snprintf(text, sizeof(text), T("%d objects over the limit"), (int)scene->ClippedDraws());
         line(text, 0.9f);
      }
   }

   void DashedRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col)
   {
      auto dash = [&](ImVec2 p, ImVec2 q)
      {
         const float len = std::hypot(q.x - p.x, q.y - p.y), step = 3.0f;
         for (float t = 0.0f; t < len; t += step * 2.0f)
         {
            const float e = std::min(len, t + step);
            // ui-content-begin: 3D viewport: the guides drawn over the scene
            dl->AddLine(ImVec2(p.x + (q.x - p.x) * t / len, p.y + (q.y - p.y) * t / len),
                        ImVec2(p.x + (q.x - p.x) * e / len, p.y + (q.y - p.y) * e / len), col);
            // ui-content-end
         }
      };
      dash(a, ImVec2(b.x, a.y));
      dash(ImVec2(b.x, a.y), b);
      dash(b, ImVec2(a.x, b.y));
      dash(ImVec2(a.x, b.y), a);
   }

   // The frame, as Blender draws it: dashes round the render, then any guides inside.
   // ui-content-begin: 3D viewport: scene guides, gizmos and handles drawn in the scene
   void DrawCameraGuides(ImDrawList* dl, Scene3DNode* scene)
   {
      const ImVec2 a = sCam.frameMn, b = sCam.frameMx;
      const float w = b.x - a.x, h = b.y - a.y;
      const float* gc = sSet->guideColor;
      const ImU32 edge = Hex(0x000000, tok::view3d_edge_alpha), guide = ImGui::ColorConvertFloat4ToU32(ImVec4(gc[0], gc[1], gc[2], tok::view3d_edge_y));
      DashedRect(dl, a, b, edge);
      auto cross = [&](float fx, float fy)
      {
         dl->AddLine(ImVec2(a.x + w * fx, a.y), ImVec2(a.x + w * fx, b.y), guide);
         dl->AddLine(ImVec2(a.x, a.y + h * fy), ImVec2(b.x, a.y + h * fy), guide);
      };
      if (sSet->thirds)
      {
         cross(1.0f / 3.0f, 1.0f / 3.0f);
         cross(2.0f / 3.0f, 2.0f / 3.0f);
      }
      if (sSet->golden)
      {
         cross(0.382f, 0.382f);
         cross(0.618f, 0.618f);
      }
      if (sSet->center)
         cross(0.5f, 0.5f);
      if (sSet->safe)
      {
         const float act = sSet->safeAction;
         dl->AddRect(ImVec2(a.x + w * act, a.y + h * act), ImVec2(b.x - w * act, b.y - h * act), guide);
         const float m = act + sSet->safeTitle;
         dl->AddRect(ImVec2(a.x + w * m, a.y + h * m), ImVec2(b.x - w * m, b.y - h * m), guide);
      }
      if (sSet->safe && sSet->safeCenter)   // Blender's centre-cut margins: title 17.5% / 5%, action 15% / 5%
      {
         dl->AddRect(ImVec2(a.x + w * tok::view3d_camera_guides_ratio, a.y + h * tok::view3d_outline_y), ImVec2(b.x - w * tok::view3d_camera_guides_ratio, b.y - h * tok::view3d_outline_y), guide);
         dl->AddRect(ImVec2(a.x + w * tok::view3d_outline_x, a.y + h * tok::view3d_outline_y), ImVec2(b.x - w * tok::view3d_outline_x, b.y - h * tok::view3d_outline_y), guide);
      }
      if (sSet->diagonal)
      {
         dl->AddLine(a, b, guide);
         dl->AddLine(ImVec2(a.x, b.y), ImVec2(b.x, a.y), guide);
      }
      // A triangle guide: one diagonal, then from the two other corners a line square to it. The golden kind
      // stops on the diagonal; the harmonious kind runs on to the frame's far edge.
      auto triangles = [&](ImVec2 p0, ImVec2 p1, ImVec2 c0, ImVec2 c1, bool harmonious)
      {
         dl->AddLine(p0, p1, guide);
         const ImVec2 d(p1.x - p0.x, p1.y - p0.y);
         const float dd = std::max(1e-6f, d.x * d.x + d.y * d.y);
         for (ImVec2 c : { c0, c1 })
         {
            const float k = ((c.x - p0.x) * d.x + (c.y - p0.y) * d.y) / dd;
            ImVec2 end(p0.x + d.x * k, p0.y + d.y * k);
            if (harmonious)
            {
               const ImVec2 r(end.x - c.x, end.y - c.y);
               float s = 1e9f;
               if (r.x > tok::view3d_camera_guides_limit) s = std::min(s, (b.x - c.x) / r.x);
               if (r.x < -tok::view3d_camera_guides_inset) s = std::min(s, (a.x - c.x) / r.x);
               if (r.y > tok::view3d_camera_guides_limit) s = std::min(s, (b.y - c.y) / r.y);
               if (r.y < -tok::view3d_camera_guides_inset) s = std::min(s, (a.y - c.y) / r.y);
               end = ImVec2(c.x + r.x * s, c.y + r.y * s);
            }
            dl->AddLine(c, end, guide);
         }
      };
      const ImVec2 bl(a.x, b.y), tr(b.x, a.y);
      if (sSet->goldenTriA)
         triangles(bl, tr, a, b, false);
      if (sSet->goldenTriB)
         triangles(a, b, bl, tr, false);
      if (sSet->harmonyTriA)
         triangles(bl, tr, a, b, true);
      if (sSet->harmonyTriB)
         triangles(a, b, bl, tr, true);

      const Item* active = scene->FindItem(scene->activeCamera);
      GraphNode* gn = active != nullptr ? FindNodeByUid(active->uid) : nullptr;
      auto* cam = gn != nullptr ? dynamic_cast<CameraNode*>(gn->node.get()) : nullptr;
      if (cam == nullptr)
         return;
      if (cam->showSensor)   // the sensor's own shape, fitted to the frame along the side it fits
      {
         const float ratio = std::max(0.01f, cam->sensorWidth) / std::max(0.01f, cam->sensorHeight);
         const bool tall = cam->sensorFit == 2 || (cam->sensorFit == 0 && w < h);
         const float gw = tall ? h * ratio : w, gh = tall ? h : w / ratio;
         const ImVec2 mid((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
         DashedRect(dl, ImVec2(mid.x - gw * 0.5f, mid.y - gh * 0.5f), ImVec2(mid.x + gw * 0.5f, mid.y + gh * 0.5f), guide);
      }
      if (cam->showName)
         dl->AddText(ImVec2(a.x + tok::space_1_5, b.y - ImGui::GetFontSize() - tok::space_1), Hex(kWire, tok::view3d_edge_alpha), ItemName(*active).c_str());
   }
   // ui-content-end

   // Centre of the toolpad's i-th button (0 leftmost), along the viewport's bottom edge.
   ImVec2 ToolpadCentre(ImVec2 mx, int i)
   {
      const float r = tok::view3d_r;
      return ImVec2(mx.x - r - tok::space_3 - (float)(tok::view3d_toolpad_inset_i - i) * (r * tok::view3d_toolpad_ratio + tok::view3d_toolpad_inset),
                    mx.y - r - tok::space_3);
   }

   // Along the bottom edge: drag to zoom, drag to pan, camera view, then the lock or the projection.
   void DrawToolpad(ImDrawList* dl, Scene3DNode* scene, ImVec2 mn, ImVec2 mx, ImVec2 mouse, bool hovered, bool& onPad)
   {
      const ImGuiIO& io = ImGui::GetIO();
      const float r = tok::view3d_r;
      const char* icons[4] = { IconsInfinite::Zoom, IconsInfinite::Hand, IconsInfinite::ViewCamera,
                               sCameraView ? IconsInfinite::Lock : sOrtho ? IconsInfinite::ViewOrtho : IconsInfinite::ViewPersp };
      const char* tips[4] = { T("Zoom: drag"), T("Pan: drag"), T("Camera view (0)"),
                              sCameraView ? T("Lock camera to view") : sOrtho ? T("Orthographic: click for perspective (5)") : T("Perspective: click for orthographic (5)") };
      for (int i = 0; i < 4; i++)
      {
         const ImVec2 c = ToolpadCentre(mx, i);
         const bool hot = hovered && std::hypot(mouse.x - c.x, mouse.y - c.y) <= r;
         const bool on = (i == 2 && sCameraView) || (i == 3 && sCameraView && sLockCam) || sPadDrag == i + 1;
         Surface::Dot(dl, c, r, Hex(on ? kSelected : 0x000000, hot || on ? tok::view3d_dot_alpha_md : tok::view3d_dot_alpha_sm));
         glyph::Draw(dl, c, tok::icon_control, Hex(tok::view3d_toolpad_shade), icons[i]);
         if (!hot)
            continue;
         onPad = true;
         HelpTip("%s", tips[i]);
         if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            continue;
         if (i < 2)
            sPadDrag = i + 1;
         else if (i == 2)
            ToggleCamera(scene);
         else if (sCameraView)
            sLockCam = !sLockCam;
         else
         {
            sOrtho = !sOrtho;
            sAutoOrtho = false;
         }
      }
      if (sPadDrag != 0)
      {
         if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
            sPadDrag = 0;
         else if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)
         {
            if (sPadDrag == 1)
               Zoom(std::pow(1.01f, io.MouseDelta.y));
            else
               Pan(io.MouseDelta.x, io.MouseDelta.y);
         }
      }
   }

   ImVec2 SpawnSpot(Scene3DNode* scene);

   // Files dropped on the 3D View: a model lands where it was dropped (on the surface under it, the ground, else at the
   // 3D cursor) as a Model 3D node, an .hdr or .exr becomes the world, and a picture dropped while
   // looking through a camera becomes that camera's background.
   void TakeDroppedFiles(Scene3DNode* scene)
   {
      if (gDroppedFiles.empty() || gDropPos.x < gView3DRectMin.x || gDropPos.x >= gView3DRectMax.x ||
          gDropPos.y < gView3DRectMin.y || gDropPos.y >= gView3DRectMax.y)
         return;
      static const std::vector<std::string> kModels = { "obj", "ply", "stl", "usd", "usda", "usdc", "usdz", "abc", "stp", "step", "gltf", "glb" };
      static const std::vector<std::string> kWorlds = { "hdr", "exr" };
      static const std::vector<std::string> kPictures = { "png", "jpg", "jpeg", "tif", "tiff", "bmp", "webp" };
      const std::vector<std::string> files = std::move(gDroppedFiles);
      gDroppedFiles.clear();
      float at[3] = { sSet->cursor[0], sSet->cursor[1], sSet->cursor[2] };
      const bool inView = gDropPos.x >= sCam.mn.x && gDropPos.x < sCam.mx.x && gDropPos.y >= sCam.mn.y && gDropPos.y < sCam.mx.y;
      if (inView)
      {
         float o[3], d[3];
         MouseRay(gDropPos, o, d);
         Scene3DNode::SurfaceHit h;
         if (scene->RaycastSurface(o, d, [&](const Item& other) { return !Shown(other); }, true, h))
            std::copy(h.point, h.point + 3, at);
         else if (d[1] < -1e-4f)
         {
            const float t = -o[1] / d[1];
            for (int k = 0; k < 3; k++)
               at[k] = o[k] + d[k] * t;
         }
      }
      PushUndoCheckpoint("Drop into 3D View");
      const bool wasSuppressed = gSuppressUndoCheckpoints;
      gSuppressUndoCheckpoints = true;
      std::vector<int> added;
      for (const std::string& path : files)
      {
         if (HasExtension(path, { "gltf", "glb" }))
         {
            // One item per material, grouped, each with its Material and maps.
            const ImVec2 spot = SpawnSpot(scene);
            const std::vector<int> parts = SpawnGltfParts(path, spot.x, spot.y);
            const int group = parts.size() > 1 ? NextGroup(scene) : 0;
            for (int index : parts)
               if (GraphNode* gn = FindNodeByIndex(index))
               {
                  Item& it = scene->AddItem(gn->uid);
                  std::copy(at, at + 3, it.pos);
                  it.group = group;
                  added.push_back(it.id);
               }
         }
         else if (HasExtension(path, kModels))
         {
            const ImVec2 spot = SpawnSpot(scene);
            GraphNode* gn = SpawnNode("Model 3D", "3D", spot.x, spot.y + 120.0f * (float)added.size());
            if (gn == nullptr)
               continue;
            static_cast<ModelSourceNode*>(gn->node.get())->Load(path);
            Item& it = scene->AddItem(gn->uid);
            std::copy(at, at + 3, it.pos);
            added.push_back(it.id);
         }
         else if (HasExtension(path, kWorlds))
         {
            const ImVec2 spot = SpawnSpot(scene);
            if (GraphNode* gn = SpawnNode("HDRI", "3D", spot.x, spot.y))
               if (auto* env = dynamic_cast<EnvironmentNode*>(gn->node.get()); env != nullptr && env->Load(path))
               {
                  scene->worldUid = gn->uid;
                  scene->worldColorOn = false;
               }
         }
         else if (HasExtension(path, kPictures) && sCameraView)
         {
            if (Item* cam = scene->FindItem(scene->activeCamera))
            {
               cam->backdrop.path = path;
               cam->backdrop.show = true;
            }
         }
      }
      scene->Commit();
      gSuppressUndoCheckpoints = wasSuppressed;
      if (!added.empty())
         sSel = added;
      gPatchDirty = true;
   }

   // ui-content-begin: 3D viewport: scene guides, gizmos and handles drawn in the scene
   float DrawAdjustLast(Scene3DNode* scene, ImVec2 mn, ImVec2 mx);

   void DrawViewport(Scene3DNode* scene, ImVec2 size)
   {
      const ImGuiIO& io = ImGui::GetIO();
      ImVec2 mn = ImGui::GetCursorScreenPos();
      UiInteract::Hit("##view3dcanvas", size,
                             ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle |
                                ImGuiButtonFlags_MouseButtonRight);
      const bool hovered = ImGui::IsItemHovered();
      const ImVec2 mx(mn.x + size.x, mn.y + size.y);
      sNavProbe = { hovered, ImGui::GetActiveID(), ImGui::GetScrollY(), ImVec2((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f), ImGui::GetFrameCount() };
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->PushClipRect(mn, mx, true);
      unsigned backdrop = kBackdrop;
      if (sShading == Scene3DNode::Shading::Solid && sSet->bgType == 2)
         backdrop = ((unsigned)(std::clamp(sSet->bgColor[0], 0.0f, 1.0f) * 255.0f) << 16) | ((unsigned)(std::clamp(sSet->bgColor[1], 0.0f, 1.0f) * 255.0f) << 8) |
                    (unsigned)(std::clamp(sSet->bgColor[2], 0.0f, 1.0f) * 255.0f);
      else if (sShading == Scene3DNode::Shading::Solid && sSet->bgType == 1 && scene->worldColorOn)
         backdrop = ((unsigned)(std::clamp(scene->worldColor[0] * scene->worldStrength, 0.0f, 1.0f) * 255.0f) << 16) |
                    ((unsigned)(std::clamp(scene->worldColor[1] * scene->worldStrength, 0.0f, 1.0f) * 255.0f) << 8) |
                    (unsigned)(std::clamp(scene->worldColor[2] * scene->worldStrength, 0.0f, 1.0f) * 255.0f);
      dl->AddRectFilled(mn, mx, Hex(backdrop));

      StepGlide();
      BuildCam(scene, mn, mx);
      TakeDroppedFiles(scene);
      Scene3DNode::View view;
      view.view = sCam.view;
      view.proj = sCam.proj;
      std::copy(sCam.eye, sCam.eye + 3, view.eye);
      view.shading = sShading;
      view.xray = sSet->xray;
      view.wireOver = sSet->wireOver && sOverlays;
      view.grid = sGrid && sOverlays && (!sCam.ortho || sSet->orthoGrid || sCameraView);
      view.only = sLocal;
      // Fade inactive: in Edit and Sculpt Mode the other items fade toward the background.
      view.clipOn = sClipOn;
      std::copy(&sClipPlanes[0][0], &sClipPlanes[0][0] + 16, &view.clip[0][0]);
      view.focusItem = !sSet->fadeInactive || !sOverlays ? 0 : sEdit.on ? sEdit.item : sSculpt.on ? sSculpt.item : 0;
      view.fade = sSet->fadeAlpha;
      view.gridAxis = sGridAxis;
      view.gridDist = sDist;
      if (sCameraView)
      {
         view.camera = scene->activeCamera;
         view.frame[0] = (sCam.frameMn.x - mn.x) / std::max(1.0f, size.x);
         view.frame[1] = 1.0f - (sCam.frameMx.y - mn.y) / std::max(1.0f, size.y);
         view.frame[2] = (sCam.frameMx.x - mn.x) / std::max(1.0f, size.x);
         view.frame[3] = 1.0f - (sCam.frameMn.y - mn.y) / std::max(1.0f, size.y);
      }
      const float dpi = io.DisplayFramebufferScale.y;
      const unsigned int tex = scene->RenderView((int)(size.x * dpi), (int)(size.y * dpi), view);
      if (tex != 0)
         Thumb::Add(dl, (ImTextureID)(intptr_t)tex, mn, mx, ImVec2(0, 1), ImVec2(1, 0));

      const ImVec2 mouse = io.MousePos;
      sViewMn = mn;
      sViewMx = mx;
      if (hovered)
         sViewMouse = mouse;
      int selCount = 0;
      bool cameraSelected = false;
      for (const Item& it : scene->Items())
      {
         const bool sel = Selected(it.id);
         const bool active = !sSel.empty() && sSel.back() == it.id;
         const ImU32 col = active ? Hex(kActive) : sel ? Hex(kSelected) : Hex(kWire, it.visible ? tok::view3d_wire_alpha_lg : tok::view3d_wire_alpha_sm);
         float p[3];
         const Kind kind = scene->ItemKind(it);
         const bool looking = sCameraView && it.id == scene->activeCamera;
         if (sel)
         {
            selCount++;
            cameraSelected = cameraSelected || looking;
         }
         if (!sOverlays || !InLocal(it.id))
            continue;
         if (sSet->motionPaths && sel && it.visible)
            DrawMotionPath(dl, scene, it, active);
         if (sSet->originsAll && it.visible && !sel)
         {
            float oc[3];
            ImVec2 os;
            scene->ItemCenter(it, oc);
            if (Project(oc, os))
               dl->AddCircleFilled(os, tok::view3d_viewport_r, Hex(tok::view3d_dot_shade_sm, tok::view3d_wire_alpha_lg));
         }
         if (it.visible)
            DrawItemExtras(dl, scene, it, col);
         const bool extras = sSet->showExtras;
         if (scene->ItemPoint(it, p))
         {
            if (kind == Kind::Camera && !looking && sSet->showCameras && extras)
               DrawCameraShape(dl, scene, it, col);
            else if (kind == Kind::Light && sSet->showLights && extras)
            {
               GraphNode* lg = sSet->lightColors ? FindNodeByUid(it.uid) : nullptr;
               auto* ln = lg != nullptr ? dynamic_cast<LightNode*>(lg->node.get()) : nullptr;
               DrawLightShape(dl, scene, it, p, ln != nullptr && !sel ? ImGui::ColorConvertFloat4ToU32(ImVec4(ln->color[0], ln->color[1], ln->color[2], tok::view3d_viewport_y)) : col);
            }
         }
         else if (sel && sSet->outlineSel)
         {
            float lo[3], hi[3];
            if (scene->ItemBounds(it.id, lo, hi))
               DrawBox(dl, lo, hi, col);
         }
      }
      if (sOverlays && sSet->showCursor)
         DrawCursor(dl);

      if (sCameraView)
      {
         const ImU32 shade = Hex(0x000000, sSet->passAlpha);
         dl->AddRectFilled(mn, ImVec2(mx.x, sCam.frameMn.y), shade);
         dl->AddRectFilled(ImVec2(mn.x, sCam.frameMx.y), mx, shade);
         dl->AddRectFilled(ImVec2(mn.x, sCam.frameMn.y), ImVec2(sCam.frameMn.x, sCam.frameMx.y), shade);
         dl->AddRectFilled(ImVec2(sCam.frameMx.x, sCam.frameMn.y), ImVec2(mx.x, sCam.frameMx.y), shade);
         DrawCameraGuides(dl, scene);
      }

      const bool canGrab = hovered && sOp.mode == 0 && !sBoxOn;
      bool onNav = false;
      int navBall = -1;
      if (sSet->gizmoNav && gView3DPrefs.miniAxes > 0)
         navBall = DrawNavGizmo(dl, mn, mx, mouse, hovered && sOp.mode == 0, onNav);
      bool onPad = false;
      if (sSet->gizmoMove && !sBare)
         DrawToolpad(dl, scene, mn, mx, mouse, hovered && sOp.mode == 0, onPad);
      onNav = onNav || onPad;
      int hot = -1;
      if (selCount > 0 && sOp.mode == 0 && !cameraSelected && sOverlays && sSet->gizmoMove && !sPose.on && !sSculpt.on && !sEdit.on)
      {
         float center[3];
         PivotPoint(scene, center);
         hot = DrawGizmo(dl, scene, center, mouse, canGrab && !onNav);
      }
      sHot = hot;
      bool onHandle = false;
      if (sOp.mode == 0 && (sSet->gizmoLightSize || sSet->gizmoLightLook || sSet->gizmoCamLens || sSet->gizmoCamFocus))
         onHandle = DrawItemHandles(dl, scene, mouse, canGrab && !onNav && hot < 0);
      if (sOp.mode != 0)
      {
         ImVec2 c;
         const bool onScreen = Project(sOp.pivot, c);
         if (sOp.axis >= 0)
         {
            float axis[3];
            OpAxis(sOp.before.back(), axis);
            const float reach = sDist * 40.0f;  // ui-audit-ok: world-space reach
            const float a[3] = { sOp.pivot[0] - axis[0] * reach, sOp.pivot[1] - axis[1] * reach, sOp.pivot[2] - axis[2] * reach };
            const float b[3] = { sOp.pivot[0] + axis[0] * reach, sOp.pivot[1] + axis[1] * reach, sOp.pivot[2] + axis[2] * reach };
            Line3D(dl, a, b, AxisColor(sOp.axis), 1.5f);
         }
         if (onScreen && sOp.mode != 'g')
            dl->AddLine(c, mouse, Hex(kWire, tok::view3d_viewport_line_alpha_lg));
      }

      // The nav ball and tool pad sit above Pose, Sculpt and Edit: a press on them is theirs, not a stroke or a box select.
      const bool overUi = navBall >= 0 || onNav;
      const bool toolHover = hovered && !overUi;
      const bool posing = (sAim.on && AimStep(dl, scene, mouse, hovered)) ||
                          (sOp.mode == 0 && ((sOverlays && DrawPose(dl, scene, mouse, toolHover)) || DrawSculpt(dl, scene, mouse, toolHover) ||
                                             DrawEdit(dl, scene, mouse, toolHover)));
      gView3DClaimedKeys = hovered || sOp.mode != 0 || sPose.turning || sPose.stroking || sSculpt.stroking || sSculpt.adjust != 0 || sEdit.op != 0 || sEdit.pressed;
      if (MenuParts::RightPressed())
         sRightOk = sOp.mode == 0 && !posing;
      if (!posing)
         HandleKeys(scene, mouse, hovered);
      if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
         sNavDrag = false;
      HandleNavigation(scene, hovered);
      if (sLockDirty)
      {
         sLockDirty = false;
         if (Item* cam = scene->FindItem(scene->activeCamera))
         {
            if (!sLockUndo)
               PushUndoCheckpoint("Move camera in view");
            sLockUndo = true;
            scene->AlignToView(*cam, OrbitView());
            scene->Commit();
         }
      }
      if (!ImGui::IsAnyMouseDown())
         sLockUndo = false;

      // Shift + double-click on empty space also works inside Pose, Sculpt and Edit (their own click handlers ran above).
      if (hovered && sOp.mode == 0 && posing && !overUi && io.KeyShift && !io.KeyAlt && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
          Pick(scene, mouse, true) == 0)
      {
         GlideTo([] { std::copy(sSet->cursor, sSet->cursor + 3, sTarget); });
         sBoxOn = false;
         sLasso = false;
      }
      // Alt+click without a drag (Alt+drag turns the view): a menu of everything under the pointer.
      static ImVec2 sAltPress;
      static bool sAltArmed = false;
      if (hovered && sOp.mode == 0 && !posing && !overUi && io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
      {
         sAltArmed = true;
         sAltPress = mouse;
      }
      if (sAltArmed && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
      {
         sAltArmed = false;
         if (io.KeyAlt && std::hypot(mouse.x - sAltPress.x, mouse.y - sAltPress.y) < io.MouseDragThreshold)
         {
            sSelMenu = PickHits(scene, mouse);
            sOpenSelMenu = !sSelMenu.empty();
         }
      }
      if (hovered && sOp.mode == 0 && (!posing || overUi) && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt)
      {
         if (sZoomArmed || sClipArmed)
         {
            sBoxZoom = sZoomArmed;
            sBoxClip = sClipArmed;
            sZoomArmed = sClipArmed = false;
            sBoxOn = true;
            sPressAt = mouse;
         }
         else if (onPad || onHandle)
         {
         }
         else if (navBall >= 0)
            ViewAxis(navBall);
         else if (onNav)
            sNavDrag = true;
         else if (hot >= 0)
         {
            const char mode = sTool == 1 ? 'g' : sTool == 2 ? 'r' : 's';
            if (hot >= 4)
               BeginOp(mode, scene, mouse, -1, true, hot - 4);
            else
               BeginOp(mode, scene, mouse, hot == 3 ? -1 : hot, true);
         }
         else
         {
            const int id = Pick(scene, mouse, true);
            sPressAt = mouse;
            if (id == 0 && io.KeyShift && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            {
               // Shift + double-click on empty space: the view's pivot snaps back onto the 3D cursor (distance and turn stay).
               GlideTo([] { std::copy(sSet->cursor, sSet->cursor + 3, sTarget); });
               sBoxOn = false;
               sLasso = false;
            }
            else if (id != 0)
            {
               if (!io.KeyShift)
               {
                  if (Selected(id))
                     sReduceTo = id;
                  else
                     sSel = { id };
               }
               else
               {
                  // Shift: add, make active, and only a click on the active one takes it off.
                  const bool wasActive = !sSel.empty() && sSel.back() == id;
                  if (Selected(id))
                     sSel.erase(std::find(sSel.begin(), sSel.end(), id));
                  if (!wasActive)
                     sSel.push_back(id);
               }
               sTweak = sTool == 1 && !io.KeyShift;
            }
            else if (io.KeyCtrl || io.KeySuper || (sTool == 0 && sSelMode == 1))
            {
               sLasso = true;
               sLassoPts.assign(1, mouse);
            }
            else if (sTool == 0 && sSelMode == 4)
            {
               // Circle select: the drag below picks what the brush passes over.
               if (!io.KeyShift && !io.KeyCtrl && !io.KeySuper)
                  sSel.clear();
            }
            else if (sTool == 0 && (sSelMode == 2 || sSelMode == 3))
            {
               // Both read a point on the plane through the view's centre that faces the viewer.
               float o[3], d[3], hit[3], pa[3] = { sTarget[0], sTarget[1], sTarget[2] }, pn[3];
               PlacementPlane(pa, pn);
               MouseRay(mouse, o, d);
               if (PlaneHit(pa, pn, o, d, hit))
               {
                  if (sSelMode == 2)
                  {
                     PushUndoCheckpoint("Move 3D cursor");
                     std::copy(hit, hit + 3, sSet->cursor);
                  }
                  else
                  {
                     std::copy(hit, hit + 3, sMeasureA);
                     std::copy(hit, hit + 3, sMeasureB);
                     sMeasuring = sMeasured = true;
                  }
               }
            }
            else
               sBoxOn = true;
         }
      }
      if (sMeasuring || sMeasured)
      {
         if (sMeasuring)
         {
            float o[3], d[3], hit[3];
            MouseRay(mouse, o, d);
            if (PlaneHit(sMeasureA, sCam.fwd, o, d, hit))
               std::copy(hit, hit + 3, sMeasureB);
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
               sMeasuring = false;
               const float dx0 = sMeasureB[0] - sMeasureA[0], dy0 = sMeasureB[1] - sMeasureA[1], dz0 = sMeasureB[2] - sMeasureA[2];
               if (dx0 * dx0 + dy0 * dy0 + dz0 * dz0 > 1e-8f)
               {
                  Ruler r;
                  std::copy(sMeasureA, sMeasureA + 3, r.a);
                  std::copy(sMeasureB, sMeasureB + 3, r.b);
                  sRulers.push_back(r);
               }
               sMeasured = false;
            }
         }
         ImVec2 a, b;
         if (Project(sMeasureA, a) && Project(sMeasureB, b))
         {
            dl->AddLine(a, b, Hex(tok::view3d_dot_shade_lg, tok::view3d_text_alpha_lg), tok::view3d_viewport_stroke);
            dl->AddCircleFilled(a, tok::view3d_dot_r_sm, Hex(tok::view3d_dot_shade_lg));
            dl->AddCircleFilled(b, tok::view3d_dot_r_sm, Hex(tok::view3d_dot_shade_lg));
            const float dx = sMeasureB[0] - sMeasureA[0], dy = -(sMeasureB[2] - sMeasureA[2]), dz = sMeasureB[1] - sMeasureA[1];
            char text[96];
            snprintf(text, sizeof(text), "%s  (X %s  Y %s  Z %s)", UiFmt::F3(std::sqrt(dx * dx + dy * dy + dz * dz)).c, UiFmt::F2(dx).c, UiFmt::F2(dy).c, UiFmt::F2(dz).c);
            dl->AddText(ImVec2((a.x + b.x) * 0.5f + tok::space_2, (a.y + b.y) * 0.5f - tok::view3d_viewport_gap), Hex(tok::view3d_text_shade, tok::view3d_text_alpha_lg), text);
         }
         if (Keymap::Cancel(false) || sTool != 0 || sSelMode != 3)
            sMeasured = sMeasuring = false;
      }
      for (const Ruler& r : sRulers)
      {
         ImVec2 a, b;
         if (Project(r.a, a) && Project(r.b, b))
         {
            dl->AddLine(a, b, Hex(tok::view3d_dot_shade_lg, tok::view3d_text_alpha_lg), tok::view3d_viewport_stroke);
            dl->AddCircleFilled(a, tok::view3d_dot_r_sm, Hex(tok::view3d_dot_shade_lg));
            dl->AddCircleFilled(b, tok::view3d_dot_r_sm, Hex(tok::view3d_dot_shade_lg));
            const float dx = r.b[0] - r.a[0], dy = -(r.b[2] - r.a[2]), dz = r.b[1] - r.a[1];
            char text[64];
            snprintf(text, sizeof(text), "%s", UiFmt::F3(std::sqrt(dx * dx + dy * dy + dz * dz)).c);
            dl->AddText(ImVec2((a.x + b.x) * 0.5f + tok::space_2, (a.y + b.y) * 0.5f - tok::view3d_viewport_gap), Hex(tok::view3d_text_shade, tok::view3d_text_alpha_lg), text);
         }
      }
      if (sTool == 0 && sSelMode == 3 && hovered && !sRulers.empty() && Keymap::KeyPressed(Keymap::Act::DeleteAlt))
         sRulers.pop_back();
      if (sTool == 0 && sSelMode == 4 && hovered)
      {
         // Circle select: the wheel sizes the brush, a drag selects, shift or ctrl keeps what was selected.
         if (io.MouseWheel != 0.0f)
            sCircleR = std::clamp(sCircleR * std::pow(1.1f, io.MouseWheel), 8.0f, 400.0f);
         dl->AddCircle(mouse, sCircleR, Hex(tok::view3d_text_shade, tok::view3d_wire_alpha_lg), tok::view3d_viewport_segments, tok::view3d_ring_stroke);
         if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && !sNavDrag)
            for (const Item& it : scene->Items())
            {
               float c[3];
               ImVec2 sp;
               if (!Pickable(scene, it) || !InLocal(it.id) || Selected(it.id))
                  continue;
               scene->ItemCenter(it, c);
               if (Project(c, sp) && std::hypot(mouse.x - sp.x, mouse.y - sp.y) < sCircleR)
                  sSel.push_back(it.id);
            }
      }
      if (sLasso)
      {
         if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
         {
            const ImVec2 last = sLassoPts.back();
            if ((mouse.x - last.x) * (mouse.x - last.x) + (mouse.y - last.y) * (mouse.y - last.y) > tok::view3d_viewport_limit)
               sLassoPts.push_back(mouse);
            const size_t n = sLassoPts.size();
            for (size_t i = 0; i < n; i++)
               dl->AddLine(sLassoPts[i], sLassoPts[(i + 1) % n], Hex(tok::view3d_text_shade, tok::view3d_viewport_line_alpha_lg));
         }
         else
         {
            sLasso = false;
            if (sLassoPts.size() > tok::view3d_viewport_limit_sm)
            {
               if (!io.KeyShift)
                  sSel.clear();
               const size_t n = sLassoPts.size();
               for (const Item& it : scene->Items())
               {
                  float c[3];
                  scene->ItemCenter(it, c);
                  ImVec2 q;
                  if (!Pickable(scene, it) || !Project(c, q) || Selected(it.id))
                     continue;
                  bool inside = false;
                  for (size_t i = 0, j = n - 1; i < n; j = i++)
                  {
                     const ImVec2 a = sLassoPts[i], b = sLassoPts[j];
                     if ((a.y > q.y) != (b.y > q.y) && q.x < (b.x - a.x) * (q.y - a.y) / (b.y - a.y) + a.x)
                        inside = !inside;
                  }
                  if (inside)
                     sSel.push_back(it.id);
               }
            }
            sLassoPts.clear();
         }
      }
      if (sReduceTo != 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
      {
         if (io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < tok::drag_threshold * tok::drag_threshold)
            sSel = { sReduceTo };
         sReduceTo = 0;
      }
      if (sTweak)
      {
         if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
            sTweak = false;
         else if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, DragThresholdNow()))
         {
            sTweak = false;
            BeginOp('g', scene, sPressAt, -1, gView3DPrefs.dragImmediately);
         }
      }
      if (sBoxOn)
      {
         const ImVec2 lo(std::min(sPressAt.x, mouse.x), std::min(sPressAt.y, mouse.y));
         const ImVec2 hi(std::max(sPressAt.x, mouse.x), std::max(sPressAt.y, mouse.y));
         const bool dragged = hi.x - lo.x > tok::view3d_dragged_limit || hi.y - lo.y > tok::view3d_dragged_limit;
         if (dragged)
         {
            dl->AddRectFilled(lo, hi, Hex(tok::view3d_text_shade, tok::view3d_fill_alpha_sm));
            dl->AddRect(lo, hi, Hex(tok::view3d_text_shade, tok::view3d_viewport_line_alpha_lg));
         }
         if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
         {
            sBoxOn = false;
            const bool zoomBox = sBoxZoom, clipBox = sBoxClip;
            sBoxZoom = sBoxClip = false;
            if (clipBox)
               sClipOn = dragged && ClipToBox(lo, hi);
            else if (zoomBox)
            {
               float o[3], d[3], hit[3];
               const ImVec2 mid((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f);
               MouseRay(mid, o, d);
               const float fill = std::max((hi.x - lo.x) / std::max(1.0f, mx.x - mn.x), (hi.y - lo.y) / std::max(1.0f, mx.y - mn.y));
               const bool aimed = dragged && PlaneHit(sTarget, sCam.fwd, o, d, hit);
               if (aimed)
               {
                  LeaveCamera();
                  std::copy(hit, hit + 3, sTarget);
                  sDist = std::clamp(sDist * fill, 0.1f, 500.0f);
               }
            }
            else if (!io.KeyShift)
               sSel.clear();
            if (dragged && !zoomBox)
               for (const Item& it : scene->Items())
               {
                  float c[3];
                  scene->ItemCenter(it, c);
                  ImVec2 s;
                  if (Pickable(scene, it) && Project(c, s) && s.x >= lo.x && s.x <= hi.x && s.y >= lo.y && s.y <= hi.y && !Selected(it.id))
                     sSel.push_back(it.id);
               }
         }
      }

      if (hovered && sRightOk && sOp.mode == 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
          io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < 16.0f)
      {
         float o[3], d[3], hit[3];
         MouseRay(mouse, o, d);
         if (io.KeyShift)
         {
            float pa[3] = { sSet->cursor[0], sSet->cursor[1], sSet->cursor[2] }, pn[3];
            PlacementPlane(pa, pn);
            if (PlaneHit(pa, pn, o, d, hit))
            {
               PushUndoCheckpoint("Move 3D cursor");
               std::copy(hit, hit + 3, sSet->cursor);
            }
         }
         else
         {
            const int id = Pick(scene, mouse);
            if (id != 0 && !Selected(id))
               sSel = { id };
            sMenuOnItem = id != 0;
            sOpenMenu = true;
         }
      }

      DrawOverlayText(dl, scene, mn);
      if (sOp.mode != 0 && sSet->proportional)
      {
         // The reach of the pull, as a circle facing the viewer about the pivot.
         ImVec2 prev;
         bool havePrev = false;
         for (int i = 0; i <= 48; i++)
         {
            const float a = (float)i / 48.0f * 2.0f * kPi;
            float p[3];
            for (int k = 0; k < 3; k++)
               p[k] = sOp.pivot[k] + (sCam.right[k] * std::cos(a) + sCam.up[k] * std::sin(a)) * sSet->propSize;
            ImVec2 q;
            const bool ok = Project(p, q);
            if (ok && havePrev)
               dl->AddLine(prev, q, Hex(tok::view3d_text_shade, tok::view3d_viewport_line_alpha_sm));
            prev = q;
            havePrev = ok;
         }
      }
      if (sOp.mode != 0)
      {
         char line[96];
         const char* orient = sOp.axis < 0 && sOp.plane < 0 ? "" : sOp.orient == 1 ? T("Local ") : sOp.orient == 2 ? T("View ") : T("Global ");
         snprintf(line, sizeof(line), "%s %s%s%s", sOp.mode == 'g' ? T("Move") : sOp.mode == 'r' ? T("Rotate") : T("Scale"), orient,
                  sOp.axis < 0 ? "" : sOp.axis == 0 ? "X " : sOp.axis == 1 ? "Z " : "Y ", sOp.typed.c_str());
         dl->AddText(ImVec2(mn.x + tok::space_3, mx.y - tok::space_5), Hex(tok::view3d_text_shade, tok::view3d_text_alpha_lg), line);
      }
      else if (sZoomArmed || sClipArmed)
         dl->AddText(ImVec2(mn.x + tok::space_3, mx.y - tok::space_5 - sAdjustH), Hex(tok::view3d_text_shade, tok::view3d_text_alpha_lg),
                     sZoomArmed ? T("Drag a box to zoom into") : T("Drag a box to clip the view to"));
      if (scene->Items().empty())
      {
         const char* head = T("Nothing in the 3D View yet");
         const char* hint = T("Shift+A adds a camera, a light or a node from the canvas");
         const ImVec2 hs = ImGui::CalcTextSize(head), ts = ImGui::CalcTextSize(hint);
         const float midY = (mn.y + mx.y) * 0.5f;
         dl->AddText(ImVec2((mn.x + mx.x - hs.x) * 0.5f, midY - hs.y - tok::space_1), Hex(tok::view3d_text_shade, tok::view3d_wire_alpha_lg), head);
         dl->AddText(ImVec2((mn.x + mx.x - ts.x) * 0.5f, midY + tok::space_1), Hex(tok::view3d_text_shade, tok::view3d_text_alpha_sm), hint);
      }
      dl->PopClipRect();
      sAdjustH = sSet->adjustLast && AdjustLastOpen(scene) ? DrawAdjustLast(scene, mn, mx) : 0.0f;
      if (sAdjustH > 0.0f)
         sLayoutProbe.adjustFrame = ImGui::GetFrameCount();
   }
   // ui-content-end


   void DrawHeader(Scene3DNode* scene)
   {
      const float availW = Ui::AvailW();
      const float startX = ImGui::GetCursorPosX();
      // Pinned right like the Sample Studio's Convert.
      const float rightX = startX + availW - tok::view3d_right_x_ratio * kIconW - tok::space_1;
      if (scene->panelOnly)
      {
         const char* convertL = L("Convert##v3dconvert");
         const float convertW = ImGui::CalcTextSize(convertL, ImGui::FindRenderedTextEnd(convertL)).x + tok::view3d_convert_w_ratio * tok::space_3;
         Ui::ColumnAt(rightX - tok::space_1 - convertW);
         if (ActionButton::Draw(convertL, ImVec2(convertW, PanelKit::Chip())))
            sPending.what = Pending::ConvertScene;
         if (ImGui::IsItemHovered())
            HelpTip("%s", T("Put this scene on the canvas"));
         ActionButton::RowNext();
      }
      Ui::ColumnAt(rightX);
      if (PanelKit::ToolChip("##v3dside", IconsInfinite::Edit, sSideOpen, T("Properties (N)"))) sSideOpen = !sSideOpen;
      FormParts::Inline(0.0f, tok::space_1);
      if (PanelKit::ToolChip("##v3dfill", IconsInfinite::PopOut, gView3DDock == 4, ViewDockFillTip())) ViewDockToggleFill(3);
   }

   void DrawLeftRail(Scene3DNode* scene, float height)
   {
      enum RailTool {
         kAdd = 0, kSelect, kMove, kRotate, kScale, kSculpt, kEdit,
         kWire, kSolid, kFinal, kXray, kCamera, kOrtho, kSnap, kGrid, kOverlays, kRailCount
      };
      static std::vector<int> sRailOrder;
      if ((int)sRailOrder.size() != kRailCount)
      {
         sRailOrder.resize(kRailCount);
         for (int i = 0; i < kRailCount; i++) sRailOrder[i] = i;
      }
      const Item* modeIt = sSel.empty() ? nullptr : scene->FindItem(sSel.back());
      const GraphNode* modeGn = modeIt != nullptr ? FindNodeByUid(modeIt->uid) : nullptr;
      const bool modeOk = modeGn != nullptr && dynamic_cast<IGeometrySource*>(modeGn->node.get()) != nullptr;

      PanelFrame::BeginRail("##v3drail", ImVec2(kIconW + tok::space_1, height));
      for (int slot : ReorderDrag::Order("V3DTOOL", (int)sRailOrder.size(), true))
      {
         ReorderDrag::Flow(slot);
         const int t = sRailOrder[slot];
         switch (t)
         {
         case kAdd:
            if (PanelKit::ToolChip("##v3dadd", IconsInfinite::Plus, false, T("Add a mesh, node, camera, light, HDRI or scene (Shift+A)")))
               sOpenAdd = true;
            break;
         case kSelect:
            if (PanelKit::ToolChip("##v3dselect", IconsInfinite::Pointer, sTool == 0, T("Select (Shift+Space, W). Right-click: box, lasso, 3D cursor, measure"))) sTool = 0;
            if (MenuParts::BeginContextItem("##v3dselmode"))
            {
               const char* modes[5] = { T("Select Box"), T("Select Lasso"), T("Cursor"), T("Measure"), T("Select Circle") };
               for (int i = 0; i < 5; i++)
                  if (MenuParts::Item(modes[i], nullptr, sSelMode == i)) { sSelMode = i; sTool = 0; }
               if (MenuParts::Item(T("Clear Rulers"), nullptr, false, !sRulers.empty())) sRulers.clear();
               MenuParts::EndPopup();
            }
            break;
         case kMove:
            if (PanelKit::ToolChip("##v3dmove", IconsInfinite::ToolMove, sTool == 1, T("Move tool (Shift+Space, G). G moves at once"))) sTool = 1;
            break;
         case kRotate:
            if (PanelKit::ToolChip("##v3drotate", IconsInfinite::ToolRotate, sTool == 2, T("Rotate tool (Shift+Space, R). R rotates at once"))) sTool = 2;
            break;
         case kScale:
            if (PanelKit::ToolChip("##v3dscale", IconsInfinite::ToolScale, sTool == 3, T("Scale tool (Shift+Space, S). S scales at once"))) sTool = 3;
            break;
         case kSculpt:
            Ui::BeginDisabled(!modeOk && !sSculpt.on);
            if (PanelKit::ToolChip("##v3dsculpt", IconsInfinite::Pencil, sSculpt.on, T("Sculpt (Ctrl+Tab)"))) ToggleSculpt(scene);
            Ui::EndDisabled();
            break;
         case kEdit:
            Ui::BeginDisabled(!modeOk && !sEdit.on);
            if (PanelKit::ToolChip("##v3dedit", IconsInfinite::EditMesh, sEdit.on, T("Edit Mode (Tab)"))) ToggleEdit(scene);
            Ui::EndDisabled();
            break;
         case kWire:
            if (PanelKit::ToolChip("##v3dwire", IconsInfinite::ShadeWire, sShading == Shading::Wire, T("Wireframe (Shift+Z)"))) sShading = Shading::Wire;
            break;
         case kSolid:
            if (PanelKit::ToolChip("##v3dsolid", IconsInfinite::ShadeSolid, sShading == Shading::Solid, T("Solid: a neutral light, to see the shapes"))) sShading = Shading::Solid;
            break;
         case kFinal:
            if (PanelKit::ToolChip("##v3dfinal", IconsInfinite::ShadeRender, sShading == Shading::Final, T("Rendered: your lights, world and render settings (Z cycles)"))) sShading = Shading::Final;
            break;
         case kXray:
            if (PanelKit::ToolChip("##v3dxray", IconsInfinite::Cube, sSet->xray && sShading == Shading::Solid, T("X-ray: see through surfaces in Solid (Alt+Z)")))
               sSet->xray = !sSet->xray;
            break;
         case kCamera:
            if (PanelKit::ToolChip("##v3dcamera", IconsInfinite::ViewCamera, sCameraView,
                         scene->activeCamera != 0 ? T("Camera view (Numpad 0 or 0)") : T("Add a camera from this view (0)")))
               ToggleCamera(scene);
            break;
         case kOrtho:
            if (PanelKit::ToolChip("##v3dortho", sOrtho ? IconsInfinite::ViewOrtho : IconsInfinite::ViewPersp, sOrtho, sOrtho ? T("Orthographic: click for perspective (5)") : T("Perspective: click for orthographic (5)")))
            {
               sOrtho = !sOrtho;
               sAutoOrtho = false;
            }
            break;
         case kSnap:
            if (PanelKit::ToolChip("##v3dsnap", IconsInfinite::Snap, sSet->snap, T("Snap (Shift+Tab, hold Ctrl to flip)")))
            {
               PushUndoCheckpoint("Snap in 3D View");
               sSet->snap = !sSet->snap;
            }
            break;
         case kGrid:
            if (PanelKit::ToolChip("##v3dgrid", IconsInfinite::GridDots, sGrid, T("Grid"))) sGrid = !sGrid;
            break;
         case kOverlays:
            if (PanelKit::ToolChip("##v3doverlays", IconsInfinite::Eye, sOverlays, T("Overlays (Ctrl+`)"))) sOverlays = !sOverlays;
            break;
         }
         ReorderDrag::Item(slot, nullptr);
      }
      if (const ReorderDrag::Move m = ReorderDrag::End())
      {
         const int moved = sRailOrder[m.from];
         sRailOrder.erase(sRailOrder.begin() + m.from);
         sRailOrder.insert(sRailOrder.begin() + m.to, moved);
      }
      PanelFrame::EndRail();
   }

   OutputNode* FindOutput()
   {
      GraphNode* self = SceneGraphNode();
      if (self == nullptr)
         return nullptr;
      for (GraphNode& gn : gNodes)
         if (auto* o = dynamic_cast<OutputNode*>(gn.node.get()))
            if (o->Input().GetSource() == self->node.get())
               return o;
      return nullptr;
   }

   OutputNode* EnsureOutputImpl()
   {
      if (OutputNode* found = FindOutput())
         return found;
      GraphNode* self = SceneGraphNode();
      if (self == nullptr)
         return nullptr;
      const int selfIndex = self->index;
      const ImVec2 at = NodePos(*self);
      GraphNode* spawned = SpawnNode("Output", "Utility", at.x + 320.0f, at.y);
      std::string error;
      if (spawned == nullptr)
         return nullptr;
      auto* out = dynamic_cast<OutputNode*>(spawned->node.get());
      return ConnectNodes(selfIndex, 0, spawned->index, 0, error) ? out : nullptr;
   }

   float sFieldW = tok::view3d_field_w;
   std::string sCard;   // the open card: rows share labels across cards ("Strength" in Shadows and AO)

   std::string RowId(const char* label) { return FormParts::Id((sCard + "/" + label).c_str()); }
   // Wider than the shared column: Resolution X and Field of view need it.
   inline float FieldLabelW() { return UiDensity::IsCompact() ? 74.0f : 100.0f; }

   void FieldLabel(const char* text)
   {
      ImGui::AlignTextToFramePadding();
      const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float h = ImGui::GetFrameHeight();
      // A label longer than its column ends in an ellipsis and shows whole in a tip, never cut mid-letter.
      const float room = FieldLabelW() - ImGui::GetCursorPosX() - tok::space_1;
      const std::string full = FormParts::Visible(text), shown = app::TruncateWithEllipsis(full, room);
      ImGui::PushClipRect(p, ImVec2(p.x + room, p.y + h), true);
      ImGui::TextColored(ImVec4(t.x, t.y, t.z, tok::alpha_label), "%s", shown.c_str());
      ImGui::PopClipRect();
      if (shown != full && ImGui::IsItemHovered())
         app::HelpTip("%s", full.c_str());
      FormParts::Inline(FieldLabelW());
   }

   void Hint(const char* text)
   {
      ImGui::PushTextWrapPos(0.0f);
      ImGui::TextDisabled("%s", text);
      ImGui::PopTextWrapPos();
   }

   void Undoable(const char* what)
   {
      if (ImGui::IsItemActivated())
         PushUndoCheckpoint(what);
   }

   // For a slider: its press has already moved the value, so the checkpoint must hold the one from before it.
   template <class V>
   void UndoableFrom(V* v, V was, const char* what)
   {
      if (!ImGui::IsItemActivated())
         return;
      const V now = *v;
      *v = was;
      PushUndoCheckpoint(what);
      *v = now;
   }

   bool FloatRow(const char* label, float* v, float lo, float hi, const char* fmt, const char* undo = "Edit in 3D View")
   {
      FieldLabel(label);
      ImGui::SetNextItemWidth(sFieldW);
      const float was = *v;
      const bool changed = FieldWell::Slider(RowId(label).c_str(), v, lo, hi, fmt);
      UndoableFrom(v, was, undo);
      return changed;
   }

   // Three values on one drag row (the Delta Transform card, the Adjust Last panel).
   bool Drag3(const char* id, float* v, float speed)
   {
      return FieldWell::DragN(id, v, 3, speed, 0.0f, 0.0f, "%.2f");
   }

   // Blender's Adjust Last Operation panel: the numbers of the move, turn or scale just made, live until the
   // next undo step; a change takes it back and runs it again with them, in the same undo step.
   // Returns the card's height (0 when it is not drawn), so the strip's other lines can sit above it.
   float DrawAdjustLast(Scene3DNode* scene, ImVec2 mn, ImVec2 mx)
   {
      static bool sFold = false;
      const int rows = sFold ? 0 : sLast.mode == 's' ? 1 : 2;
      const ImGuiStyle& st = ImGui::GetStyle();
      const float pad = st.WindowPadding.y + PanelFrame::kGap;   // card padding + inset, above and below
      // Clear of the toolpad on the right of the same strip; a viewport too narrow for half a card shows none.
      const float room = (sSet->gizmoMove && !sBare ? ToolpadCentre(mx, 0).x - tok::view3d_r - tok::space_2 : mx.x) - mn.x;
      if (room < kSideW * 0.5f)
         return 0.0f;
      const ImVec2 size(std::min(kSideW, room), ImGui::GetFrameHeightWithSpacing() * (float)(rows + 1) + pad + pad);
      bool changed = false;
      {
         // Floating: the card must not become the row's last item, or the Properties panel lines up beside it.
         Ui::Floating at(ImVec2(mn.x, mx.y - size.y));
         PanelFrame::BeginCard("##v3dadjust", size, {}, ImGuiWindowFlags_NoScrollbar);
         ImGui::AlignTextToFramePadding();
         ImGui::TextUnformatted(sLast.mode == 'g' ? T("Move") : sLast.mode == 'r' ? T("Rotate") : T("Scale"));
         if (ImGui::IsItemClicked())
            sFold = !sFold;
         if (!sFold)
         {
            FieldWell::PushStyle();
            if (sLast.mode == 'g' || sLast.mode == 'r')
            {
               float* src = sLast.mode == 'g' ? sLast.move : sLast.ax;
               float disp[3] = { src[0], -src[2], src[1] };   // shown Z up, as the Transform card
               FieldLabel(sLast.mode == 'g' ? T("Move") : T("Axis"));
               ImGui::SetNextItemWidth(-1.0f);
               if (Drag3("##v3dadjv", disp, sLast.mode == 'g' ? 0.01f : 0.01f))
               {
                  src[0] = disp[0]; src[2] = -disp[1]; src[1] = disp[2];
                  changed = true;
               }
            }
            if (sLast.mode == 'r')
            {
               float deg = sLast.angle * 180.0f / kPi;
               FieldLabel(T("Angle"));
               ImGui::SetNextItemWidth(-1.0f);
               if (FieldWell::Slider("##v3dadja", &deg, params::Render3D::adjust_angle_lo, params::Render3D::adjust_angle_hi, "%.1f"))
               {
                  sLast.angle = deg * kPi / 180.0f;
                  changed = true;
               }
            }
            if (sLast.mode == 's')
            {
               FieldLabel(T("Factor"));
               ImGui::SetNextItemWidth(-1.0f);
               changed |= FieldWell::Slider("##v3dadjf", &sLast.factor, params::Render3D::adjust_factor_lo, params::Render3D::adjust_factor_hi, "%.3f");
            }
            FieldWell::PopStyle();
         }
         PanelFrame::EndCard();
      }
      if (changed)
         AdjustLast(scene);
      return size.y;
   }

   bool IntInputRow(const char* label, int* v)
   {
      FieldLabel(label);
      ImGui::SetNextItemWidth(sFieldW);
      FieldWell::PushStyle();
      const bool changed = FieldWell::InputInt(RowId(label).c_str(), v);
      FieldWell::PopStyle();
      Undoable("Edit in 3D View");
      return changed;
   }

   // Block 4b pairs: two short values of one setting (X | Y, min | max) share a row, each well half the field.
   // One label, n equal fields on one row (X/Y pairs, X/Y/Z triples).
   bool FloatMultiRow(const char* label, float* const* v, const char* const* fmt, int n, float lo, float hi)
   {
      FieldLabel(label);
      const float w = (sFieldW - tok::space_1 * (n - 1)) / n;
      bool changed = false;
      for (int i = 0; i < n; i++)
      {
         if (i > 0)
            FormParts::Inline(0.0f, tok::space_1);
         ImGui::SetNextItemWidth(i < n - 1 ? w : sFieldW - (w + tok::space_1) * (n - 1));
         const float was = *v[i];
         changed |= FieldWell::Slider((RowId(label) + (char)('a' + i)).c_str(), v[i], lo, hi, fmt[i]);
         UndoableFrom(v[i], was, "Edit in 3D View");
      }
      return changed;
   }

   bool FloatPairRow(const char* label, float* a, float* b, float lo, float hi, const char* fmtA, const char* fmtB)
   {
      float* v[2] = { a, b };
      const char* fmt[2] = { fmtA, fmtB };
      return FloatMultiRow(label, v, fmt, 2, lo, hi);
   }

   bool ComboRow(const char* label, int* v, const std::vector<std::string>& names, const char* undo = "Edit in 3D View")
   {
      FieldLabel(label);
      ImGui::SetNextItemWidth(sFieldW);
      const int shown = std::clamp(*v, 0, (int)names.size() - 1);
      bool changed = false;
      if (MenuParts::BeginCombo(RowId(label).c_str(), names[shown].c_str()))
      {
         for (int i = 0; i < (int)names.size(); i++)
            if (MenuParts::Choice(names[i].c_str(), i == *v) && i != *v)
            {
               PushUndoCheckpoint(undo);
               *v = i;
               changed = true;
            }
         MenuParts::EndCombo();
      }
      return changed;
   }

   bool BoolRow(const char* label, bool* v, const char* undo = "Edit in 3D View")
   {
      bool on = *v;
      if (!FormParts::Check(label, &on, false, RowId(label).c_str()))
         return false;
      PushUndoCheckpoint(undo);
      *v = on;
      return true;
   }

   // A run of on/off settings as one grid (PanelKit::CheckGrid): columns as wide as the longest label allows.
   bool Checks(const char* id, std::initializer_list<std::pair<const char*, bool*>> items, int maxCols = 3,
               const char* undo = "Edit in 3D View")
   {
      std::vector<const char*> labels;
      std::vector<char> vals;
      for (const auto& [l, v] : items)
      {
         labels.push_back(l);
         vals.push_back(*v ? 1 : 0);
      }
      bool tmp[64] = {};
      const int n = std::min((int)labels.size(), 64);
      for (int i = 0; i < n; i++)
         tmp[i] = vals[i] != 0;
      const int hit = PanelKit::CheckGrid((sCard + "/" + id).c_str(), labels.data(), tmp, n, maxCols);
      if (hit < 0)
         return false;
      PushUndoCheckpoint(undo);
      bool* v = (items.begin() + hit)->second;
      *v = !*v;
      return true;
   }

   bool ColorRow(const char* label, float* rgb, const char* undo = "Edit in 3D View")
   {
      FieldLabel(label);
      const bool changed = FormParts::ColorDot(RowId(label).c_str(), rgb, 15.0f, ImGui::GetFrameHeight());
      static float sLast = -1.0f;
      if (changed && ImGui::GetTime() - sLast > tok::motion_s_undo_merge)   // one drag across the picker, one undo
         PushUndoCheckpoint(undo);
      if (changed)
         sLast = (float)ImGui::GetTime();
      return changed;
   }

   // The rule for every card, 3D and 2D: one or two controls are shown in place (a titled card, no fold, no gear: a
   // window for two rows would only add a click); three or more live in the card's settings window (WinCard: on box,
   // name, gear).
   bool InlineCard(const char* title)
   {
      SectionCard::Begin(title);
      sCard = title;
      return true;
   }
   template <class F> void InlineCard(const char* title, F&& body)
   {
      InlineCard(title);
      body();
   }

   // A look card (Shadows, Bloom, Depth of Field...), as the 2D View's effect cards: the card is its header alone -
   // on box, name, gear - and every setting lives in its settings window, opened from the gear or the name. The
   // window stays open while you work and closes like any floating window.
   template <class F> void WinCard(const char* title, bool* enable, F&& body)
   {
      SectionCard::Begin();
      SectionCard::MarkHeader();
      sCard = title;
      const std::string key = std::string("v3d/") + title;
      const bool open = SettingsWindow::IsOpen(key);
      ImGui::PushID(title);
      const float fh = ImGui::GetFrameHeight();
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float w = Ui::AvailW();
      const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      float x = p.x;
      if (enable != nullptr)
      {
         ImGui::SetCursorScreenPos(ImVec2(x, p.y + (fh - ImGui::GetTextLineHeight() - tok::space_0_5) * 0.5f));
         bool on = *enable;
         if (CheckBox::Box("##on", &on))
         {
            PushUndoCheckpoint("Edit in 3D View");
            *enable = on;
         }
         x += tok::view3d_win_card_x;
      }
      // The name opens the window; the gear sits at the right end, lit while the window is open.
      ImGui::SetCursorScreenPos(ImVec2(x, p.y));
      if (UiInteract::Hit("##name", ImVec2(std::max(1.0f, p.x + w - fh - x - tok::space_1), fh)))
         SettingsWindow::Toggle(key);
      if (ImGui::IsItemHovered())
         HelpTip("%s", T("Click for all settings"));
      Surface::Text(dl, ImVec2(x, p.y + (fh - ImGui::GetFontSize()) * 0.5f), enable != nullptr && !*enable ? ImGui::GetColorU32(ImGuiCol_TextDisabled) : text, title);
      ImGui::SetCursorScreenPos(ImVec2(p.x + w - fh, p.y));
      if (UiInteract::Hit("##gear", ImVec2(fh, fh)))
         SettingsWindow::Toggle(key);
      const bool hov = ImGui::IsItemHovered();
      if (hov)
         HelpTip("%s", T("All settings"));
      const ImVec2 gmn = ImGui::GetItemRectMin(), gmx = ImGui::GetItemRectMax();
      if (hov)
         Surface::Bar(dl, gmn, gmx, ImGui::GetColorU32(ImGuiCol_FrameBgHovered), tok::radius_control);
      {
         // The sliders ink a little under the on box (the 2D View's header icons use the same size).
         const ImVec2 gc((gmn.x + gmx.x) * 0.5f, (gmn.y + gmx.y) * 0.5f);
         ImVec2 ia, ib;
         glyph::InkBox(gc, 16.0f, IconsInfinite::Sliders, ia, ib);
         const float m = std::max(ib.x - ia.x, ib.y - ia.y);
         const float ink = std::round(CheckBox::Size() * tok::view3d_win_card_ratio);
         glyph::Draw(dl, gc, m > 1.0f ? std::round(tok::view3d_win_card_strum_frames * ink / m) : tok::view3d_win_card_top,
                     open ? ImGui::GetColorU32(app::AccentEmphasisSelected()) : text, IconsInfinite::Sliders);
      }
      ImGui::PopID();
      SettingsWindow::Draw(key, title, ImVec2(ImGui::GetWindowPos().x - tok::space_2, p.y), [&]() {
         // The window's form: label then well, the well filling the window (SettingsWindow fits the window to a
         // label and a field_min_w well, and a resize widens the wells).
         UiDensity::Compact compact;
         const float keep = sFieldW;
         PanelKit::NoteRow(FieldLabelW() + tok::floating_field_min_w);
         sFieldW = std::max(tok::floating_field_min_w, ImGui::GetCursorPosX() + Ui::AvailW() - FieldLabelW());
         body();
         sFieldW = keep;
         compact.End();
      });
   }

   const char* KindGlyph(Scene3DNode* scene, const Item& it)
   {
      const Kind kind = scene->ItemKind(it);
      if (kind == Kind::Camera)
         return IconsInfinite::ViewCamera;
      if (kind != Kind::Light)
         return IconsInfinite::Cube;
      GraphNode* gn = FindNodeByUid(it.uid);
      auto* light = gn != nullptr ? dynamic_cast<LightNode*>(gn->node.get()) : nullptr;
      const int type = light != nullptr ? light->type : 1;
      return type == 4 ? IconsInfinite::LightSpot : type == 5 ? IconsInfinite::LightArea
             : type == 1 ? IconsInfinite::LightPoint : IconsInfinite::LightSun;
   }

   // The list of what's in the scene. Eye hides, the camera mark says which one renders.
   int sListPage = 0;   // Page Up / Down over the Scene list: -1 or 1, applied inside its scroll region
   int sModeTo = 0;     // the Mode column's pick: Edit Mode moves onto this item after the list

   void DrawOutliner(Scene3DNode* scene, float availW, float roomH)
   {
      SectionCard::Begin(T("Scene"));
      std::vector<GraphNode*> scenes;
      for (GraphNode& gn : gNodes)
         if (dynamic_cast<Scene3DNode*>(gn.node.get()) != nullptr)
            scenes.push_back(&gn);
      if (scenes.size() > 1)
      {
         auto title = [](const GraphNode& gn) { return gn.typeName + " " + std::to_string(gn.index); };
         const GraphNode* current = SceneGraphNode();
         ImGui::SetNextItemWidth(availW);
         if (MenuParts::BeginCombo("##v3dscene", current != nullptr ? title(*current).c_str() : ""))
         {
            for (GraphNode* gn : scenes)
               if (MenuParts::Choice(title(*gn).c_str(), gn == current) && gn != current)
               {
                  sSceneUid = gn->uid;
                  sSel.clear();
               }
            MenuParts::EndCombo();
         }
      }
      if (scene->Items().empty())
         ImGui::TextDisabled("%s", T("Empty. Shift+A adds to it."));
      ImGui::SetNextItemWidth(availW);
      FieldWell::InputTextWithHint("##v3dsearch", T("Search"), sSearch, sizeof(sSearch));
      auto lower = [](std::string text)
      {
         std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return (char)std::tolower(c); });
         return text;
      };
      WinCard(T("Filter"), nullptr, [&]() {
         Scene3DNode::Settings& f = *sSet;
         Checks("##checks1", {
            { T("Match case"), &f.listCase },
            { T("Exact match"), &f.listComplete },
            { T("Sort A to Z"), &f.listSort },
            { T("Objects"), &f.listObjects },
            { T("Lights"), &f.listLights },
            { T("Cameras"), &f.listCameras },
            { T("Empties"), &f.listEmpties },
            { T("Others"), &f.listOthers },
         });
         ComboRow(T("State"), &f.listState, std::vector<std::string>{ T("All"), T("Visible"), T("Selected"), T("Active"), T("Selectable") });
         Checks("##checks2", {
            { T("Invert filter"), &f.listInvert },
            { T("Children"), &f.listChildren },
            { T("Selectable column"), &f.colSelect },
            { T("Render column"), &f.colRender },
            { T("Mode column"), &f.colMode },
         });
            });
      bool scrollToActive = false;
      if (ActionButton::Draw(L("Show Active"), ImVec2(-1.0f, 0)))
         scrollToActive = true;
      const Scene3DNode::Settings& lf = *sSet;
      const std::string search = lf.listCase ? std::string(sSearch) : lower(sSearch);
      auto passes = [&](const Item& it)
      {
         const Kind k = scene->ItemKind(it);
         if (k == Kind::Light ? !lf.listLights : k == Kind::Camera ? !lf.listCameras : !lf.listObjects)
            return false;
         const SubKind sk = SubKindOf(it);
         if ((sk == SubKind::Empty && !lf.listEmpties) || ((sk == SubKind::Meta || sk == SubKind::Points) && !lf.listOthers))
            return false;
         const bool state = lf.listState == 0 || (lf.listState == 1 && it.visible) || (lf.listState == 2 && Selected(it.id)) ||
                            (lf.listState == 3 && !sSel.empty() && sSel.back() == it.id) || (lf.listState == 4 && !it.hideSelect);
         if (!state)
            return false;
         if (search.empty())
            return true;
         const std::string name = lf.listCase ? ItemName(it) : lower(ItemName(it));
         const bool hit = lf.listComplete ? name == search : name.find(search) != std::string::npos;
         return hit != lf.listInvert;
      };
      const ImGuiIO& io = ImGui::GetIO();
      const float rowH = tok::row_h;
      // Fills the tab below the search box, then scrolls.
      const int count = (int)scene->Items().size();
      const float step = rowH + ImGui::GetStyle().ItemSpacing.y;
      const int shown = std::min(count, std::max(2, (int)((roomH - tok::view3d_outliner_span) / step)));
      const bool scrolls = count > shown;
      if (count > 0)
      {
         ImGui::BeginChild("##v3dlist", ImVec2(availW, step * (float)shown));
         // A row's box reaches half the row gap above it: start the first that far down, so the boxes tile the list
         // exactly and the top row is not cut (layout gate, 2026-12-12).
         Ui::HalfItemGap();
      }
      if (scrolls)
         availW -= ImGui::GetStyle().ScrollbarSize;
      std::vector<Item>& items = scene->Items();
      std::vector<int> order;
      for (int row = 0; row < count; row++)
         if (passes(items[row]))
            order.push_back(row);
      if (lf.listSort)
         std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return lower(ItemName(items[a])) < lower(ItemName(items[b])); });
      // Children: an item that follows another sits under it, one level in, and a parent row opens and closes
      // (Blender's Outliner tree, with Follow as the parent link).
      static std::set<int> sClosed;   // item ids whose followers are folded away
      std::vector<int> depth(order.size(), 0);
      std::map<int, std::vector<int>> kids;   // row -> its follower rows, in list order
      if (lf.listChildren)
      {
         std::map<int, int> rowOf;
         for (int row : order)
            rowOf[items[row].id] = row;
         std::vector<int> roots;
         for (int row : order)
         {
            const auto parent = rowOf.find(items[row].follow);
            if (items[row].follow != 0 && parent != rowOf.end() && parent->second != row)
               kids[parent->second].push_back(row);
            else
               roots.push_back(row);
         }
         std::vector<int> tree, treeDepth;
         std::set<int> seen;
         std::function<void(int, int, bool)> walk = [&](int row, int d, bool show)
         {
            if (!seen.insert(row).second)
               return;
            if (show)
            {
               tree.push_back(row);
               treeDepth.push_back(d);
            }
            const bool open = show && sClosed.count(items[row].id) == 0;
            for (int k : kids[row])
               walk(k, d + 1, open);
         };
         for (int row : roots)
            walk(row, 0, true);
         for (int row : order)   // follow loops have no root: list them flat
            walk(row, 0, true);
         order.swap(tree);
         depth.swap(treeDepth);
      }
      auto hasKids = [&](int row) { const auto k = kids.find(row); return k != kids.end() && !k->second.empty(); };
      std::function<void(int, bool)> foldAll = [&](int row, bool close)
      {
         if (!hasKids(row))
            return;
         if (close) sClosed.insert(items[row].id); else sClosed.erase(items[row].id);
         for (int k : kids[row])
            foldAll(k, close);
      };
      const bool listKeys = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && sRename == 0 && !io.WantTextInput;
      if (listKeys && lf.listChildren && Keymap::Pressed(Keymap::Act::V3ListOpenAll))
      {
         // Shift+A: everything open, or everything closed when it already is.
         bool anyOpen = false;
         for (const auto& k : kids)
            anyOpen |= !k.second.empty() && sClosed.count(items[k.first].id) == 0;
         if (!anyOpen)
            sClosed.clear();
         else
            for (const auto& k : kids)
               foldAll(k.first, true);
      }
      if (listKeys && lf.listChildren && Keymap::Pressed(Keymap::Act::V3ListHierarchy))
         sClosed.clear();
      if (listKeys && lf.listChildren && (Keymap::Pressed(Keymap::Act::V3ListOpenLevel, true) || Keymap::Pressed(Keymap::Act::V3ListCloseLevel, true)))
      {
         // One level: open the shallowest closed rows, or close the deepest open ones.
         const bool open = Keymap::Pressed(Keymap::Act::V3ListOpenLevel, true);
         int pick = open ? INT_MAX : -1;
         for (size_t i = 0; i < order.size(); i++)
            if (hasKids(order[i]) && (sClosed.count(items[order[i]].id) != 0) == open)
               pick = open ? std::min(pick, depth[i]) : std::max(pick, depth[i]);
         for (size_t i = 0; i < order.size(); i++)
            if (hasKids(order[i]) && depth[i] == pick)
            {
               if (open) sClosed.erase(items[order[i]].id); else sClosed.insert(items[order[i]].id);
            }
      }
      if (listKeys && count > 0 && (Keymap::Pressed(Keymap::Act::V3ListPageUp, true) || Keymap::Pressed(Keymap::Act::V3ListPageDown, true)))
         sListPage = Keymap::Pressed(Keymap::Act::V3ListPageUp, true) ? -1 : 1;
      if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && !sSel.empty() && sRename == 0 &&
          (Keymap::Up(true) || Keymap::Down(true)) && !order.empty())
      {
         // Arrow keys walk the shown list.
         auto at = std::find_if(order.begin(), order.end(), [&](int r) { return items[r].id == sSel.back(); });
         int next = at == order.end() ? 0 : (int)(at - order.begin()) + (Keymap::Down(true) ? 1 : -1);
         next = std::clamp(next, 0, (int)order.size() - 1);
         sSel = { items[order[next]].id };
         scrollToActive = true;
      }
      int dragFrom = -1, dragTo = -1;
      std::vector<std::pair<float, int>> rowTops;   // for Alt-drag box select
      bool parentDrop = false;
      for (size_t at = 0; at < order.size(); at++)
      {
         const int row = order[at];
         const float indent = depth[at] * tok::space_4 + (lf.listChildren && !kids.empty() ? tok::space_4 : 0.0f);
         Item& it = items[row];
         ImGui::PushID(it.id);
         const ImVec2 p = ImGui::GetCursorScreenPos();
         rowTops.push_back({ p.y, it.id });
         // A selectable's box grows by half the item gap on each side; start it that far in, that much narrower, so
         // the row's box is the list's width and nothing of it runs past the list (layout gate, 2026-12-12).
         const float padL = std::floor(ImGui::GetStyle().ItemSpacing.x * 0.5f);
         ImGui::SetCursorScreenPos(ImVec2(p.x + padL, p.y));
         ImGui::SetNextItemAllowOverlap();
         if (ListRow::Selectable("##row", Selected(it.id), ImGuiSelectableFlags_None,
                                 ImVec2(std::max(1.0f, availW - ImGui::GetStyle().ItemSpacing.x), rowH)))
         {
            const bool toggle = io.KeyCtrl || io.KeySuper;
            auto anchor = sSel.empty() ? items.end() : std::find_if(items.begin(), items.end(), [](const Item& x) { return x.id == sSel.back(); });
            if (io.KeyShift && anchor != items.end())
            {
               // The whole run from the active row, which stays where the click landed.
               const int from = (int)(anchor - items.begin());
               for (int i = std::min(from, row); i <= std::max(from, row); i++)
                  if (!Selected(items[i].id))
                     sSel.push_back(items[i].id);
               sSel.erase(std::find(sSel.begin(), sSel.end(), it.id));
               sSel.push_back(it.id);
            }
            else if (toggle && Selected(it.id))
               sSel.erase(std::find(sSel.begin(), sSel.end(), it.id));
            else if (toggle)
               sSel.push_back(it.id);
            else
               sSel = { it.id };
         }
         if (!io.KeyAlt)
            ReorderDrag::Source("v3ditem", &row, sizeof(int), ItemName(it).c_str());
         {
            const int* from = ReorderDrag::Peek<int>("v3ditem");
            if (const ImGuiPayload* pl = ReorderDrag::Target("v3ditem", ReorderDrag::SlotEdge(from != nullptr ? *from : row, row)))
            {
               dragFrom = *(const int*)pl->Data;
               dragTo = row;
               parentDrop = io.KeyShift;   // Shift+drop: the dragged row follows this one
            }
         }
         if (scrollToActive && !sSel.empty() && sSel.back() == it.id)
            ImGui::SetScrollHereY();
         if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            StartRename(it);
         if (MenuParts::ContextClicked())
         {
            if (!Selected(it.id))
               sSel = { it.id };
            sMenuOnItem = true;
            sOpenMenu = true;
         }
         const bool missing = scene->ItemKind(it) == Kind::Missing;
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const ImU32 text = ImGui::GetColorU32(missing || !it.visible ? ImGuiCol_TextDisabled : ImGuiCol_Text);
         const float midY = p.y + rowH * 0.5f;
         if (hasKids(row))
         {
            // The fold arrow; Shift+click folds or opens the whole branch.
            const bool closed = sClosed.count(it.id) != 0;
            ImGui::SetCursorScreenPos(ImVec2(p.x + indent - tok::space_4, p.y));
            if (UiInteract::Hit("##fold", ImVec2(tok::space_4, rowH)))
            {
               if (io.KeyShift)
                  foldAll(row, !closed);
               else if (closed)
                  sClosed.erase(it.id);
               else
                  sClosed.insert(it.id);
            }
            glyph::Draw(dl, ImVec2(p.x + indent - tok::space_2, midY), tok::icon_control, text, closed ? IconsInfinite::ChevronRight : IconsInfinite::ChevronDown);
         }
         glyph::Draw(dl, ImVec2(p.x + indent + tok::space_3, midY), tok::icon_control, text, KindGlyph(scene, it));
         const std::string name = ItemName(it);
         const std::string shown = it.group != 0 ? name + "  (" + T("Group") + " " + std::to_string(it.group) + ")" : name;
         if (sRename == it.id)
         {
            ImGui::SetCursorScreenPos(ImVec2(p.x + indent + tok::space_5, midY - ImGui::GetFrameHeight() * 0.5f));
            ImGui::SetNextItemWidth(availW - indent - tok::view3d_field_w_sm);
            if (sRenameFocus)
               UiInteract::FocusHere();
            const bool enter = FieldWell::InputText("##rename", sRenameBuf, sizeof(sRenameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
            if (!sRenameFocus && (enter || ImGui::IsItemDeactivated()))
            {
               if (name != sRenameBuf)
               {
                  PushUndoCheckpoint("Rename in 3D View");
                  it.name = sRenameBuf;
                  scene->Commit();
               }
               sRename = 0;
            }
            sRenameFocus = false;
         }
         else
         {
            dl->PushClipRect(p, ImVec2(p.x + availW - tok::view3d_clip_rect_x, p.y + rowH), true);
            Surface::Text(dl, ImVec2(p.x + indent + tok::view3d_text_x, midY - ImGui::GetTextLineHeight() * 0.5f), text, shown.c_str());
            dl->PopClipRect();
         }
         if (it.id == scene->activeCamera)
            glyph::Draw(dl, ImVec2(p.x + availW - tok::view3d_outliner_x, midY), tok::icon_control, ImGui::GetColorU32(AccentEmphasisSelected()), IconsInfinite::ViewCamera);
         float colX = availW - tok::control_h;
         if (lf.colRender)
         {
            colX -= tok::control_h;
            ImGui::SetCursorScreenPos(ImVec2(p.x + colX, p.y));
            if (UiInteract::Hit("##rnd", ImVec2(tok::control_h, rowH)))
            {
               PushUndoCheckpoint("Render toggle in 3D View");
               it.render = !it.render;
               scene->Commit();
            }
            glyph::Draw(dl, ImVec2(p.x + colX + tok::space_3, midY), tok::icon_control, text, it.render ? IconsInfinite::ViewCamera : IconsInfinite::EyeOff);
         }
         if (lf.colMode && sEdit.on && scene->ItemKind(it) == Kind::Geometry)
         {
            // Blender's mode column: the item in Edit Mode is lit; another's dot moves the mode onto it.
            colX -= tok::control_h;
            ImGui::SetCursorScreenPos(ImVec2(p.x + colX, p.y));
            const bool editing = sEdit.item == it.id;
            if (UiInteract::Hit("##mode", ImVec2(tok::control_h, rowH)) && !editing)
               sModeTo = it.id;
            glyph::Draw(dl, ImVec2(p.x + colX + tok::space_3, midY), tok::icon_control,
                        editing ? ImGui::GetColorU32(AccentEmphasisSelected()) : ImGui::GetColorU32(ImGuiCol_TextDisabled), IconsInfinite::EditMesh);
         }
         if (lf.colSelect)
         {
            colX -= tok::control_h;
            ImGui::SetCursorScreenPos(ImVec2(p.x + colX, p.y));
            if (UiInteract::Hit("##sel", ImVec2(tok::control_h, rowH)))
            {
               PushUndoCheckpoint("Selectable toggle in 3D View");
               it.hideSelect = !it.hideSelect;
               scene->Commit();
            }
            glyph::Draw(dl, ImVec2(p.x + colX + tok::space_3, midY), tok::icon_control, text, it.hideSelect ? IconsInfinite::EyeOff : IconsInfinite::Cube);
         }
         ImGui::SetCursorScreenPos(ImVec2(p.x + availW - tok::control_h, p.y));
         if (UiInteract::Hit("##eye", ImVec2(tok::control_h, rowH)))
         {
            PushUndoCheckpoint("Show or hide in 3D View");
            it.visible = !it.visible;
            scene->Commit();
         }
         if (ImGui::IsItemHovered())
            HelpTip("%s", it.visible ? T("Hide (H)") : T("Show (Alt+H shows everything)"));
         glyph::Draw(dl, ImVec2(p.x + availW - tok::space_3, midY), tok::icon_control, text, it.visible ? IconsInfinite::Eye : IconsInfinite::EyeOff);
         ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rowH));
         Ui::Settle();
         ImGui::PopID();
      }
      if (sModeTo != 0)
      {
         if (sEdit.on)
            ToggleEdit(scene);
         sSel = { sModeTo };
         sModeTo = 0;
         ToggleEdit(scene);
      }
      // Item keys act on the picked rows while the list is hovered or was the last thing clicked.
      static bool sListActive = false;
      const bool listHovered = count > 0 && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
      if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || MenuParts::RightPressed())
         sListActive = listHovered;
      if (sListPage != 0 && count > 0)
      {
         ImGui::SetScrollY(std::clamp(ImGui::GetScrollY() + sListPage * (ImGui::GetWindowHeight() - step), 0.0f, ImGui::GetScrollMaxY()));
         sListPage = 0;
      }
      if (count > 0)
         EndChildSafe();
      if ((listHovered || sListActive) && sRename == 0 && !io.WantTextInput && !sSel.empty())
      {
         const bool command = io.KeyCtrl || io.KeySuper;
         if (!command && (Keymap::KeyPressed(Keymap::Act::Delete, true) || Keymap::KeyPressed(Keymap::Act::DeleteAlt, true) || Keymap::KeyPressed(Keymap::Act::DeleteX, true)))
            DeleteSelected(scene);
         else if (command && Keymap::KeyPressed(Keymap::Act::Copy, true))
            sCopiedItems = SelectedItems(scene);
         else if ((command && Keymap::KeyPressed(Keymap::Act::Duplicate, true)) || (io.KeyShift && !command && Keymap::KeyPressed(Keymap::Act::Duplicate, true)))
            QueueDuplicate(false, false);
      }
      if ((listHovered || sListActive) && sRename == 0 && !io.WantTextInput && !sCopiedItems.empty() &&
          (io.KeyCtrl || io.KeySuper) && Keymap::KeyPressed(Keymap::Act::Paste, true))
         PasteItems(scene);
      static float sBoxY0 = 0.0f;
      static bool sBoxing = false;
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
         sBoxing = false;
      if (io.KeyAlt && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && !rowTops.empty())
      {
         // Alt-drag over the rows selects every row the drag passes.
         if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
         {
            sBoxY0 = ImGui::GetMousePos().y;
            sBoxing = true;
         }
         if (sBoxing && ImGui::IsMouseDown(ImGuiMouseButton_Left))
         {
            const float y0 = std::min(sBoxY0, ImGui::GetMousePos().y), y1 = std::max(sBoxY0, ImGui::GetMousePos().y);
            std::vector<int> hit;
            for (const auto& r : rowTops)
               if (r.first + rowH > y0 && r.first < y1)
                  hit.push_back(r.second);
            if (!hit.empty())
               sSel = hit;
         }
      }
      if (dragFrom >= 0 && dragTo >= 0 && dragFrom != dragTo && parentDrop)
      {
         // Blender's parent drop: the dragged row follows the row it landed on.
         Item& child = items[dragFrom];
         const int target = items[dragTo].id;
         if (!scene->FollowLoops(child.id, target))
         {
            PushUndoCheckpoint("Follow in 3D View");
            child.follow = target;
            child.followed[0] = NAN;
            sClosed.erase(target);
            scene->Commit();
         }
      }
      else if (dragFrom >= 0 && dragTo >= 0 && dragFrom != dragTo)
      {
         PushUndoCheckpoint("Reorder in 3D View");
         Item moved = items[dragFrom];
         items.erase(items.begin() + dragFrom);
         items.insert(items.begin() + dragTo, moved);
         scene->Commit();
      }
   }

   // What an item can point at: its own kind, or anything once its node is gone.
   std::vector<GraphNode*> SourceChoices(Scene3DNode* scene, const Item& it)
   {
      const Kind kind = scene->ItemKind(it);
      std::vector<GraphNode*> nodes;
      for (GraphNode& gn : gNodes)
      {
         const Kind k = Scene3DNode::KindOf(gn.node.get());
         if (k != Kind::Missing && (kind == Kind::Missing || k == kind) && gn.node.get() != scene)
            nodes.push_back(&gn);
      }
      return nodes;
   }

   void SetSource(Scene3DNode* scene, Item& it, uint64_t uid)
   {
      PushUndoCheckpoint("Source in 3D View");
      it.uid = uid;
      scene->Commit();
   }

   void PointAtCursor(Scene3DNode* scene, Item* item, float availW)
   {
      if (!ActionButton::Draw(L("Point at 3D Cursor"), ImVec2(-1.0f, 0)))
         return;
      PushUndoCheckpoint("Aim in 3D View");
      scene->AimAt(*item, sSet->cursor);
      scene->Commit();
   }

   // The light that casts: the one chosen, else the first that can.
   const Item* ShadowCaster(Scene3DNode* scene)
   {
      if (const Item* chosen = scene->FindItem(sSet->shadowItem))
         return chosen;
      for (const Item& it : scene->Items())
      {
         GraphNode* gn = FindNodeByUid(it.uid);
         auto* light = gn != nullptr ? dynamic_cast<LightNode*>(gn->node.get()) : nullptr;
         if (light != nullptr && light->type != 1 && light->type != 3)
            return &it;
      }
      return nullptr;
   }

   void DrawLightCard(Scene3DNode* scene, Item* item, LightNode* light, float availW)
   {
      WinCard(T("Light"), nullptr, [&]() {
      static const std::vector<std::string> kTypes = { "Directional", "Point", "Sun", "Ambient", "Spot", "Area" };
      std::vector<std::string> names;
      for (const std::string& n : kTypes)
         names.push_back(T(n.c_str()));
      ComboRow(T("Type"), &light->type, names, "Light type");
      ColorRow(T("Colour"), light->color, "Light colour");
      BoolRow(T("Temperature"), &light->useTemperature);
      if (light->useTemperature)
         FloatRow(T("Kelvin"), &light->temperature, params::Light::temperature_lo, params::Light::temperature_hi, "%.0f K");
      FloatRow(T("Strength"), &light->intensity, params::Light::intensity_2_lo, params::Light::intensity_2_hi, "%.2f");
      FloatRow(T("Exposure"), &light->exposure, params::Light::exposure_2_lo, params::Light::exposure_2_hi, "%.2f");
      if (light->type != 3)
      {
         FloatRow(T("Orbit"), &light->azimuth, params::Light::azimuth_lo, params::Light::azimuth_hi, "%.1f");
         FloatRow(T("Elevation"), &light->elevation, params::Light::elevation_2_lo, params::Light::elevation_2_hi, "%.1f");
      }
      if (light->type == 1 || light->type == 4 || light->type == 5)
         FloatRow(T("Distance"), &light->distance, params::Light::distance_2_lo, params::Light::distance_2_hi, "%.2f");
      if (light->type == 4)
      {
         FloatRow(T("Cone"), &light->spotAngle, params::Light::spot_angle_2_lo, params::Light::spot_angle_2_hi, "%.1f");
         FloatRow(T("Blend"), &light->spotPenumbra, 0.0f, 1.0f, "%.2f");
         BoolRow(T("Square"), &light->spotSquare);
         BoolRow(T("Show cone"), &light->showCone);
      }
      if (light->type == 5)
      {
         FloatRow(T("Width"), &light->areaWidth, params::Light::area_width_lo, params::Light::area_width_2_hi, "%.2f");
         FloatRow(T("Height"), &light->areaHeight, params::Light::area_height_lo, params::Light::area_height_2_hi, "%.2f");
         ComboRow(T("Shape"), &light->areaShape, std::vector<std::string>{ T("Rectangle"), T("Disc") }, "Light shape");
         FloatRow(T("Spread"), &light->areaSpread, params::Light::area_spread_lo, params::Light::area_spread_hi, "%.0f");
         BoolRow(T("Normalize"), &light->normalize);
      }
      if (light->type == 1 || light->type == 4 || light->type == 5)
      {
         FloatRow(T("Falloff"), &light->falloff, params::Light::falloff_lo, params::Light::falloff_hi, "%.2f");
         Checks("##checks3", {
            { T("Soft falloff"), &light->softFalloff },
            { T("Custom distance"), &light->useCutoff },
         });
         if (light->useCutoff)
            FloatRow(T("Cutoff"), &light->cutoffDistance, params::Light::cutoff_distance_lo, params::Light::cutoff_distance_hi, "%.2f");
      }
      FloatRow(T("Diffuse"), &light->diffuse, params::Light::diffuse_lo, params::Light::diffuse_hi, "%.2f");
      if (light->type != 3)
      {
         FloatRow(T("Specular"), &light->specular, params::Light::specular_lo, params::Light::specular_hi, "%.2f");
         FloatRow(T("Transmission"), &light->transmission, params::Light::transmission_lo, params::Light::transmission_hi, "%.2f");
      }
      if (light->type != 1 && light->type != 3)
      {
         // One light casts (0 = the first), so the caster's box cannot be cleared: checking another light moves it.
         bool casts = ShadowCaster(scene) == item;
         const bool wasCaster = casts;
         Ui::BeginDisabled(wasCaster);
         if (BoolRow(T("Casts shadow"), &casts, "Shadow light") && casts)
            sSet->shadowItem = item->id;
         Ui::EndDisabled();
         if (casts)
         {
            BoolRow(T("Shadow"), &light->castShadow);
            FloatRow(T("Radius"), &light->shadowRadius, params::Light::shadow_radius_lo, params::Light::shadow_radius_hi, "%.2f");
            FloatRow(T("Filter"), &light->shadowFilter, params::Light::shadow_filter_lo, params::Light::shadow_filter_hi, "%.2f");
            ComboRow(T("Resolution"), &light->shadowRes, { T("From the look"), "1024", "2048", "4096" });
            FloatRow(T("Clip start"), &light->shadowClip, params::Light::shadow_clip_lo, params::Light::shadow_clip_hi, "%.2f");
         }
         PointAtCursor(scene, item, availW);
      }
      });
   }

   void DrawLitBy(Scene3DNode* scene, Item* item)
   {
      bool anyLight = false;
      for (const Item& other : scene->Items())
         anyLight = anyLight || scene->ItemKind(other) == Kind::Light;
      if (!anyLight)
         return;
      WinCard(T("Lit by"), nullptr, [&]() {
      for (const Item& other : scene->Items())
      {
         if (scene->ItemKind(other) != Kind::Light)
            continue;
         ImGui::PushID(other.id);
         auto found = std::find(item->unlit.begin(), item->unlit.end(), other.uid);
         bool lit = found == item->unlit.end();
         if (CheckBox::Box("##lit", &lit))
         {
            PushUndoCheckpoint("Light linking");
            if (lit)
               item->unlit.erase(found);
            else
               item->unlit.push_back(other.uid);
            scene->Commit();
         }
         ActionButton::RowNext();
         ImGui::TextUnformatted(ItemName(other).c_str());
         ImGui::PopID();
      }
      });
   }

   // Shadow linking (row 4.2): the lights this item blocks; unchecked, that light passes through it.
   void DrawBlocks(Scene3DNode* scene, Item* item)
   {
      bool anyLight = false;
      for (const Item& other : scene->Items())
         anyLight = anyLight || scene->ItemKind(other) == Kind::Light;
      if (!anyLight)
         return;
      WinCard(T("Blocks"), nullptr, [&]() {
      for (const Item& other : scene->Items())
      {
         if (scene->ItemKind(other) != Kind::Light)
            continue;
         ImGui::PushID(other.id);
         auto found = std::find(item->unshadow.begin(), item->unshadow.end(), other.uid);
         bool blocks = found == item->unshadow.end();
         if (CheckBox::Box("##blocks", &blocks))
         {
            PushUndoCheckpoint("Shadow linking");
            if (blocks)
               item->unshadow.erase(found);
            else
               item->unshadow.push_back(other.uid);
            scene->Commit();
         }
         ActionButton::RowNext();
         ImGui::TextUnformatted(ItemName(other).c_str());
         ImGui::PopID();
      }
      });
   }

   float RenderAspect(Scene3DNode* scene)
   {
      return std::max(1.0f, scene->renderW) / std::max(1.0f, scene->renderH);
   }

   // Blender's focal length holds when the frame or sensor changes; only the view angle moves.
   template <typename Change>
   void KeepingLenses(Scene3DNode* scene, Change&& change)
   {
      std::vector<std::pair<CameraNode*, float>> lenses;
      for (const Item& it : scene->Items())
      {
         GraphNode* gn = FindNodeByUid(it.uid);
         if (auto* cam = gn != nullptr ? dynamic_cast<CameraNode*>(gn->node.get()) : nullptr)
            lenses.push_back({ cam, cam->FocalLength(RenderAspect(scene)) });
      }
      change();
      for (auto& lens : lenses)
         lens.first->SetFocalLength(lens.second, RenderAspect(scene));
   }

   void DrawCameraCards(Scene3DNode* scene, Item* item, CameraNode* cam, float availW)
   {
      WinCard(T("View"), nullptr, [&]() {
         FloatRow(T("Distance"), &cam->distance, params::Camera::distance_2_lo, params::Camera::distance_2_hi, "%.2f");
         FloatRow(T("Orbit"), &cam->azimuth, params::Camera::azimuth_lo, params::Camera::azimuth_hi, "%.1f");
         FloatRow(T("Elevation"), &cam->elevation, params::Camera::elevation_2_lo, params::Camera::elevation_2_hi, "%.1f");
         FloatRow(T("Roll"), &cam->roll, params::Camera::roll_lo, params::Camera::roll_hi, "%.1f");
         {
            float* v[3] = { &cam->targetX, &cam->targetY, &cam->targetZ };
            const char* fmt[3] = { "X %.2f", "Y %.2f", "Z %.2f" };
            FloatMultiRow(T("Target"), v, fmt, 3, -50.0f, 50.0f);
         }
            });
      WinCard(T("Lens"), nullptr, [&]() {
         static const std::vector<std::string> kTypes = { "Perspective", "Orthographic" };
         std::vector<std::string> names;
         for (const std::string& n : kTypes)
            names.push_back(T(n.c_str()));
         ComboRow(T("Type"), &cam->projection, names);
         if (cam->projection == 0)
         {
            if (sLensUnit == 0)
            {
               float mm = cam->FocalLength(RenderAspect(scene));
               if (FloatRow(T("Focal length"), &mm, params::view3d::mm_lo, params::view3d::mm_hi, "%.0f mm"))
                  cam->SetFocalLength(mm, RenderAspect(scene));
            }
            else
               FloatRow(T("Field of view"), &cam->fov, params::Camera::fov_2_lo, params::Camera::fov_2_hi, "%.1f");
            static const std::vector<std::string> kUnits = { "Millimeters", "Field of view" };
            std::vector<std::string> units;
            for (const std::string& n : kUnits)
               units.push_back(T(n.c_str()));
            ComboRow(T("Lens unit"), &sLensUnit, units);
         }
         else
            FloatRow(T("Scale"), &cam->orthoHeight, params::Camera::ortho_height_2_lo, params::Camera::ortho_height_2_hi, "%.2f");
         FloatPairRow(T("Shift"), &cam->shiftX, &cam->shiftY, -2.0f, 2.0f, "X %.3f", "Y %.3f");
         FloatRow(T("Clip start"), &cam->nearPlane, params::Camera::near_plane_2_lo, params::Camera::near_plane_2_hi, "%.3f");
         FloatRow(T("Clip end"), &cam->farPlane, params::Camera::far_plane_2_lo, params::Camera::far_plane_2_hi, "%.0f");
            });
      WinCard(T("Camera"), nullptr, [&]() {
         // Blender holds the focal length while the sensor changes; the view angle follows.
         const float mm = cam->FocalLength(RenderAspect(scene));
         int fit = cam->sensorFit;
         if (ComboRow(T("Sensor fit"), &fit, cam->SensorFitNames()))
         {
            cam->sensorFit = fit;
            cam->SetFocalLength(mm, RenderAspect(scene));
         }
         struct Preset { const char* name; float w, h; };
         static const Preset kPresets[] = { { "Full Frame", 36.0f, 24.0f }, { "APS-C", 23.6f, 15.6f }, { "APS-C (Canon)", 22.3f, 14.9f },
                                            { "Micro Four Thirds", 17.3f, 13.0f }, { "Super 35", 24.89f, 18.66f },
                                            { "16 mm film", 10.26f, 7.49f }, { "IMAX 70", 70.41f, 52.63f } };
         static int sPreset = 0;
         std::vector<std::string> presetNames{ T("Custom") };
         for (const Preset& pr : kPresets)
            presetNames.push_back(T(pr.name));
         if (ComboRow(T("Preset"), &sPreset, presetNames) && sPreset > 0)
         {
            cam->sensorWidth = kPresets[sPreset - 1].w;
            cam->sensorHeight = kPresets[sPreset - 1].h;
            cam->SetFocalLength(mm, RenderAspect(scene));
         }
         float* side = cam->sensorFit == 2 ? &cam->sensorHeight : &cam->sensorWidth;
         float sensor = *side;
         if (FloatRow(cam->sensorFit == 0 ? T("Sensor") : cam->sensorFit == 1 ? T("Width") : T("Height"), &sensor, params::view3d::sensor_lo, params::view3d::sensor_hi, "%.0f mm"))
         {
            *side = sensor;
            cam->SetFocalLength(mm, RenderAspect(scene));
         }
         if (scene->activeCamera != item->id)
         {
            if (ActionButton::Draw(L("Render through this camera"), ImVec2(-1.0f, 0)))
            {
               PushUndoCheckpoint("Set 3D View camera");
               scene->activeCamera = item->id;
               scene->Commit();
            }
         }
         else if (ActionButton::Draw(L("Move camera to view"), ImVec2(-1.0f, 0)))
            CameraToView(scene);
         PointAtCursor(scene, item, availW);
            });
      WinCard(T("Viewport Display"), nullptr, [&]() {
         FloatRow(T("Size"), &cam->displaySize, params::Camera::display_size_lo, params::Camera::display_size_hi, "%.2f");
         Checks("##checks4", {
            { T("Limits"), &cam->showLimits },
            { T("Mist"), &cam->showMist },
            { T("Name"), &cam->showName },
            { T("Sensor"), &cam->showSensor },
         });
            });
      Scene3DNode::Backdrop& back = item->backdrop;
      const bool backWas = back.show;
      bool backShow = backWas;
      WinCard(T("Background Image"), &backShow, [&]() {
         bool edit = false;
         const std::string file = back.path.empty() ? std::string(T("Open image")) : back.path.substr(back.path.find_last_of("/\\") + 1);
         if (ActionButton::Draw(file.c_str(), ImVec2(-1.0f, 0)))
         {
            const std::string path = Platform::OpenImageDialog();
            if (!path.empty())
            {
               PushUndoCheckpoint("Set camera background image");
               back.path = path;
               back.show = true;
               edit = true;
            }
         }
         if (!back.path.empty())
         {
            if (ActionButton::Draw(L("Remove image"), ImVec2(-1.0f, 0)))
            {
               PushUndoCheckpoint("Remove camera background image");
               back.path.clear();
               edit = true;
            }
            Ui::BeginDisabled(!back.show);
            edit |= FloatRow(T("Opacity"), &back.alpha, 0.0f, 1.0f, "%.2f");
            int depth = back.front ? 1 : 0;
            if (ComboRow(T("Depth"), &depth, { T("Back"), T("Front") }))
            {
               back.front = depth == 1;
               edit = true;
            }
            edit |= ComboRow(T("Frame method"), &back.fit, { T("Stretch"), T("Fit"), T("Crop") });
            edit |= FloatPairRow(T("Offset"), &back.offset[0], &back.offset[1], -2.0f, 2.0f, "X %.3f", "Y %.3f");
            edit |= FloatRow(T("Rotation"), &back.rotation, params::view3d::rotation_lo, params::view3d::rotation_hi, "%.1f");
            edit |= FloatRow(T("Scale"), &back.scale, params::view3d::scale_lo, params::view3d::scale_hi, "%.3f");
            edit |= BoolRow(T("Flip horizontally"), &back.flipX);
            edit |= BoolRow(T("Flip vertically"), &back.flipY);
            Ui::EndDisabled();
         }
         if (edit)
            scene->Commit();
      });
      if (backShow != backWas)
      {
         PushUndoCheckpoint("Edit in 3D View");
         back.show = backShow;
         scene->Commit();
      }
      Render3DNode& look = scene->Look();
      Scene3DNode::Settings& set = *sSet;
      bool dof = set.fStop > 0.0f || look.dofAperture > 0.0f;
      const bool was = dof;
      WinCard(T("Depth of Field"), &dof, [&]() {
         Ui::BeginDisabled(!dof);
         std::vector<std::string> names = { T("Distance") };
         std::vector<int> ids = { 0 };
         for (const Item& other : scene->Items())
            if (other.id != item->id)
            {
               names.push_back(ItemName(other));
               ids.push_back(other.id);
            }
         int pick = std::max(0, (int)(std::find(ids.begin(), ids.end(), scene->focusItem) - ids.begin()));
         if (pick >= (int)ids.size())
            pick = 0;
         if (ComboRow(T("Focus on"), &pick, names))
         {
            scene->focusItem = ids[pick];
            scene->Commit();
         }
         Ui::BeginDisabled(scene->focusItem != 0);
         FloatRow(T("Distance"), &look.focusDistance, params::Render3D::focus_distance_2_lo, params::Render3D::focus_distance_2_hi, "%.2f");
         Ui::EndDisabled();
         float stop = set.fStop > 0.0f ? set.fStop : 2.8f;
         if (FloatRow(T("F-Stop"), &stop, params::view3d::stop_lo, params::view3d::stop_hi, "%.1f"))
            set.fStop = stop;
         if (IntInputRow(T("Blades"), &look.dofBlades))
            look.dofBlades = look.dofBlades < 3 ? (look.dofBlades > 0 ? 3 : 0) : std::min(look.dofBlades, 16);
         FloatRow(T("Rotation"), &look.dofRotation, params::Render3D::dof_rotation_lo, params::Render3D::dof_rotation_hi, "%.0f");
         FloatRow(T("Ratio"), &look.dofRatio, params::Render3D::dof_ratio_lo, params::Render3D::dof_ratio_hi, "%.2f");
         Ui::EndDisabled();
      });
      if (dof != was)
      {
         set.fStop = dof ? 2.8f : 0.0f;
         look.dofAperture = 0.0f;
      }
   }

   void DrawObjectTab(Scene3DNode* scene, float availW)
   {
      Item* item = sSel.empty() ? nullptr : scene->FindItem(sSel.back());   // the active one
      if (item == nullptr)
      {
         Hint(T("Select one object."));
         return;
      }
      scene->motionShown = item->id;
      InlineCard(T("Source"), [&]() {
         FieldLabel(T("Node"));
         CanvasLink::Field("##v3dsource", item->uid, SourceSpec(item->id), false, sFieldW);
            });
      WinCard(T("Transform"), nullptr, [&]() {
         const float lenK = LengthFactor();
         // Three channels on one row. With Units > Separate units a length reads "1 m 20.0 cm" until it is
         // dragged or typed, when it goes back to the plain number.
         static int sSplitActive = -1;
         auto field = [&](const char* label, float* v, float speed, const char* fmt = "%.2f", bool split = false)
         {
            FieldLabel(label);
            bool changed = false, active = false;
            ImGui::PushID(RowId(label).c_str());
            ImGui::PushMultiItemsWidths(3, sFieldW);
            for (int k = 0; k < 3; k++)
            {
               if (k > 0)
                  FormParts::Inline(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
               ImGui::PushID(k);
               const std::string text = split && sSplitActive != k ? SeparateUnits(v[k] / std::max(1e-9f, lenK)) : std::string(fmt);
               changed |= FieldWell::Drag("##c", &v[k], speed, 0.0f, 0.0f, text.c_str());
               if (split && ImGui::IsItemActive())
               {
                  sSplitActive = k;
                  active = true;
               }
               Undoable("Edit in 3D View");
               ImGui::PopID();
               ImGui::PopItemWidth();
            }
            ImGui::PopID();
            if (split && !active)
               sSplitActive = -1;
            return changed;
         };
         FieldWell::PushStyle();
         bool changed = false;
         int changedChannel = -1;
         float loc[3] = { item->pos[0] * lenK, -item->pos[2] * lenK, item->pos[1] * lenK };
         if (field(T("Location"), loc, 0.01f * lenK, LengthFormat(), sSet->unitSeparate && sSet->unitSystem != 0))
         {
            item->pos[0] = loc[0] / lenK; item->pos[2] = -loc[1] / lenK; item->pos[1] = loc[2] / lenK;
            changed = true;
            changedChannel = 0;
         }
         float rot[3];
         ToDisplayRotation(item->rot, rot);
         const bool radians = sSet->rotUnits == 1;
         if (radians)
            for (float& r : rot)
               r *= tok::view3d_object_tab_r_sm;
         ComboRow(T("Rotation mode"), &sItemRotMode, { T("XYZ Euler"), T("Quaternion"), T("Axis Angle") }, "Rotation mode");
         bool rotEdited = false;
         if (sItemRotMode != 0)
         {
            FieldLabel(T("Rotation"));
            ImGui::SetNextItemWidth(sFieldW);
            rotEdited = QuatDrag(sItemRotMode == 1 ? "##v3dirotq" : "##v3dirotaa", item->rot, sItemRotMode);
            Undoable("Edit in 3D View");
         }
         else if (field(T("Rotation"), rot, radians ? 0.01f : 0.5f, radians ? "%.3f rad" : "%.2f"))
         {
            if (radians)
               for (float& r : rot)
                  r *= tok::view3d_object_tab_r_lg;
            FromDisplayRotation(rot, item->rot);
            rotEdited = true;
         }
         if (rotEdited)
         {
            changed = true;
            changedChannel = 1;
         }
         float scl[3] = { item->scale[0], item->scale[2], item->scale[1] };
         if (field(T("Scale"), scl, 0.01f))
         {
            item->scale[0] = scl[0]; item->scale[2] = scl[1]; item->scale[1] = scl[2];
            changed = true;
            changedChannel = 2;
         }
         float lo[3], hi[3];
         const bool turned = std::fabs(item->rot[0]) + std::fabs(item->rot[1]) + std::fabs(item->rot[2]) > 0.01f;
         const Kind boxKind = scene->ItemKind(*item);
         if ((boxKind == Kind::Geometry || boxKind == Kind::Picture) && scene->ItemBounds(item->id, lo, hi))
         {
            // The box the item fills; editing it rescales. Only exact while the item is not turned.
            float dim[3] = { hi[0] - lo[0], hi[2] - lo[2], hi[1] - lo[1] };
            Ui::BeginDisabled(turned);
            if (field(T("Dimensions"), dim, 0.01f))
            {
               const float was[3] = { hi[0] - lo[0], hi[2] - lo[2], hi[1] - lo[1] };
               for (int a = 0; a < 3; a++)
                  if (was[a] > 1e-5f && dim[a] > 1e-5f)
                     item->scale[kDisp[a]] *= dim[a] / was[a];
               changed = true;
            }
            Ui::EndDisabled();
         }
         if (changed && ImGui::GetIO().KeyAlt && sSel.size() > 1)
         {
            // Alt while editing: the same value goes to every selected item.
            for (int id : sSel)
               if (Item* o = scene->FindItem(id))
                  if (o != item)
                     for (int k = 0; k < 3; k++)
                     {
                        if (changedChannel == 0) o->pos[k] = item->pos[k];
                        if (changedChannel == 1) o->rot[k] = item->rot[k];
                        if (changedChannel == 2) o->scale[k] = item->scale[k];
                     }
         }
         if (changed)
            scene->Commit();
         FieldWell::PopStyle();
            });
      WinCard(T("Delta Transform"), nullptr, [&]() {
         // Same axes as Transform above: shown Z up.
         auto field = [&](const char* label, float* v, float speed)
         {
            FieldLabel(label);
            ImGui::SetNextItemWidth(sFieldW);
            const bool changed = Drag3(FormParts::Id((std::string("d") + label).c_str()).c_str(), v, speed);
            Undoable("Edit in 3D View");
            return changed;
         };
         FieldWell::PushStyle();
         bool changed = false;
         float loc[3] = { item->dpos[0], -item->dpos[2], item->dpos[1] };
         if (field(T("Location"), loc, 0.01f))
         {
            item->dpos[0] = loc[0]; item->dpos[2] = -loc[1]; item->dpos[1] = loc[2];
            changed = true;
         }
         float rot[3];
         ToDisplayRotation(item->drot, rot);
         if (sItemRotMode != 0)
         {
            FieldLabel(T("Rotation"));
            ImGui::SetNextItemWidth(sFieldW);
            changed |= QuatDrag(sItemRotMode == 1 ? "##v3ddrotq" : "##v3ddrotaa", item->drot, sItemRotMode);
            Undoable("Edit in 3D View");
         }
         else if (field(T("Rotation"), rot, 0.5f))
         {
            FromDisplayRotation(rot, item->drot);
            changed = true;
         }
         float scl[3] = { item->dscale[0], item->dscale[2], item->dscale[1] };
         if (field(T("Scale"), scl, 0.01f))
         {
            item->dscale[0] = scl[0]; item->dscale[2] = scl[1]; item->dscale[1] = scl[2];
            changed = true;
         }
         FieldWell::PopStyle();
         if (ActionButton::Draw(T("Transforms to Deltas"), ImVec2(-1.0f, 0.0f)))
         {
            PushUndoCheckpoint("Transforms to Deltas");
            Scene3DNode::TransformsToDeltas(*item);
            changed = true;
         }
         if (changed)
            scene->Commit();
            });
      WinCard(T("Lock"), nullptr, [&]() {
         const char* names[3] = { T("Location"), T("Rotation"), T("Scale") };
         for (int row = 0; row < 3; row++)
         {
            FieldLabel(names[row]);
            const char* axes[3] = { "X", "Y", "Z" };
            bool on[3];
            unsigned bits[3];
            for (int a = 0; a < 3; a++)
            {
               bits[a] = (1u << kDisp[a]) << (row * tok::view3d_object_tab_ratio);
               on[a] = (item->lock & bits[a]) != 0;
            }
            const int hit = PanelKit::CheckGrid((std::string("##v3dlock") + std::to_string(row)).c_str(), axes, on, 3);  // ui-audit-ok: model (axis count)
            if (hit >= 0)
            {
               PushUndoCheckpoint("Lock in 3D View");
               item->lock ^= bits[hit];
               scene->Commit();
            }
         }
         if (sItemRotMode != 0)   // Blender shows these with a four-part rotation mode
         {
            bool w = (item->lock & kLockRotW) != 0, four = (item->lock & kLockRot4D) != 0;
            if (Checks("##v3dlock4", { { T("Lock W"), &w }, { T("Lock as 4D"), &four } }, 2, "Lock in 3D View"))
            {
               item->lock = (item->lock & ~(kLockRotW | kLockRot4D)) | (w ? kLockRotW : 0u) | (four ? kLockRot4D : 0u);
               scene->Commit();
            }
         }
            });
      WinCard(T("Visibility"), nullptr, [&]() {
         if (Checks("##vis", { { T("Show in renders"), &item->render }, { T("Cast shadows"), &item->castShadow },
                               { T("Hide selection"), &item->hideSelect }, { T("Surface pick"), &item->surfacePick } }, 3, "Object visibility"))
            scene->Commit();
         // Ray visibility, read by the path tracer only.
         if (Checks("##visray", { { T("Camera"), &item->rayCamera }, { T("Diffuse"), &item->rayDiffuse }, { T("Glossy"), &item->rayGlossy },
                                  { T("Transmission"), &item->rayTrans } }, 3, "Ray visibility"))
            scene->Commit();
            });
      WinCard(T("Viewport Display"), nullptr, [&]() {
         bool changed = Checks("##disp", { { T("Name"), &item->showName }, { T("Axes"), &item->showAxes },
                                          { T("Bounds"), &item->showBounds } }, 3, "Viewport display");
         if (item->showBounds || item->displayAs == 3)
            changed |= ComboRow(T("Shape"), &item->boundsType, { T("Box"), T("Sphere"), T("Cylinder"), T("Cone"), T("Capsule") }, "Bounds shape");
         changed |= Checks("##disp2", { { T("Wireframe"), &item->showWire }, { T("In front"), &item->inFront } }, 2, "Viewport display");
         changed |= ComboRow(T("Display as"), &item->displayAs, { T("Textured"), T("Solid"), T("Wire"), T("Bounds") }, "Display as");
         if (changed)
            scene->Commit();
            });
      if (scene->ItemKind(*item) == Kind::Picture)
      {
         InlineCard(T("Picture"), [&]() {
         if (BoolRow(T("Lit"), &item->pictureLit, "Picture lit"))
            scene->Commit();
               });
         // Blender's image empty settings: where the image hangs on its origin, depth, side, when it shows, opacity.
         WinCard(T("Reference Image"), nullptr, [&]() {
         bool changed = FloatRow(T("Offset X"), &item->imgOffset[0], -1.0f, 0.0f, "%.2f", "Image offset");
         changed |= FloatRow(T("Offset Y"), &item->imgOffset[1], -1.0f, 0.0f, "%.2f", "Image offset");
         changed |= ComboRow(T("Depth"), &item->imgDepth, { T("Default"), T("Front"), T("Back") }, "Image depth");
         changed |= ComboRow(T("Side"), &item->imgSide, { T("Both"), T("Front"), T("Back") }, "Image side");
         changed |= Checks("##imgshow", { { T("Perspective"), &item->imgPersp }, { T("Orthographic"), &item->imgOrtho },
                                          { T("Only axis aligned"), &item->imgAxisOnly } }, 3, "Image display");
         changed |= BoolRow(T("Opacity"), &item->imgAlpha, "Image opacity");
         if (item->imgAlpha)
            changed |= FloatRow(T("Amount"), &item->imgOpacity, 0.0f, 1.0f, "%.2f", "Image opacity");
         if (changed)
            scene->Commit();
               });
      }
      if (SubKindOf(*item) == SubKind::Empty)
      {
         WinCard(T("Empty"), nullptr, [&]() {
         std::vector<std::string> shapes;
         for (const char* s : kEmptyShapes)
            shapes.push_back(T(s));
         bool changed = ComboRow(T("Display as"), &item->emptyShape, shapes, "Empty display");
         changed |= FloatRow(T("Size"), &item->emptySize, params::view3d::empty_size_lo, params::view3d::empty_size_hi, "%.2f", "Empty size");
         if (changed)
            scene->Commit();
               });
      }
      if (scene->ItemKind(*item) == Kind::Geometry)
      {
         InlineCard(T("Viewport Colour"), [&]() {
         if (ColorRow(T("Colour"), item->color, "Edit in 3D View"))
            scene->Commit();
               });
      }
      if (scene->ItemKind(*item) == Kind::Geometry)
      {
         InlineCard(T("Pass Index"), [&]() {
         if (IntInputRow(T("Index"), &item->passIndex))
         {
            item->passIndex = std::clamp(item->passIndex, 0, 255);
            scene->Commit();
         }
               });
      }
      WinCard(T("Follow"), nullptr, [&]() {
         std::vector<std::string> names = { T("None") };
         std::vector<int> ids = { 0 };
         for (const Item& other : scene->Items())
            if (other.id != item->id && !scene->FollowLoops(item->id, other.id))
            {
               names.push_back(ItemName(other));
               ids.push_back(other.id);
            }
         int pick = std::max(0, (int)(std::find(ids.begin(), ids.end(), item->follow) - ids.begin()));
         if (pick >= (int)ids.size())
            pick = 0;
         bool changed = ComboRow(T("Object"), &pick, names, "Follow in 3D View");
         if (changed)
            item->follow = ids[pick];
         if (item->follow != 0)
            changed |= ComboRow(T("Carry"), &item->followMode, { T("Location, rotation and scale"), T("Location only") },
                                "Follow carry");
         if (changed)
         {
            item->followed[0] = NAN;   // keep where it is now, relative to the new target
            PushUndoCheckpoint("Follow in 3D View");
            scene->Commit();
         }
            });
      WinCard(T("Motion"), nullptr, [&]() {
         auto field = [&](const char* label, float* v, float speed)
         {
            FieldLabel(label);
            ImGui::SetNextItemWidth(sFieldW);
            const bool changed = FieldWell::DragN(RowId(label).c_str(), v, 3, speed, 0.0f, 0.0f, "%.2f");
            Undoable("Edit motion in 3D View");
            return changed;
         };
         FieldWell::PushStyle();
         bool changed = field(T("Location"), item->motion, 0.01f);
         changed |= field(T("Rotation"), item->motion + 3, 0.5f);
         changed |= field(T("Scale"), item->motion + 6, 0.01f);
         FieldWell::PopStyle();
         if (ActionButton::Draw(L("Reset motion"), ImVec2(-1.0f, 0)))
         {
            const float rest[9] = { 0, 0, 0, 0, 0, 0, 1, 1, 1 };
            std::copy(rest, rest + 9, item->motion);
            PushUndoCheckpoint("Reset motion in 3D View");
            changed = true;
         }
         if (changed)
            scene->Commit();
            });
      GraphNode* gn = FindNodeByUid(item->uid);
      if (scene->ItemKind(*item) == Kind::Geometry || (scene->ItemKind(*item) == Kind::Picture && item->pictureLit))
         DrawLitBy(scene, item);
      if (scene->ItemKind(*item) == Kind::Geometry && item->castShadow)
         DrawBlocks(scene, item);
      if (gn != nullptr && ActionButton::Draw(L("Go to node"), ImVec2(-1.0f, 0)))
      {
         gRequestSelectNodeIndex = gn->index;
         gRequestFitViewNodeIndex = gn->index;
      }
   }

   void DrawDataTab(Scene3DNode* scene, float availW)
   {
      Item* item = sSel.size() == 1 ? scene->FindItem(sSel[0]) : nullptr;
      GraphNode* gn = item != nullptr ? FindNodeByUid(item->uid) : nullptr;
      INode* node = gn != nullptr ? gn->node.get() : nullptr;
      if (auto* light = dynamic_cast<LightNode*>(node))
         DrawLightCard(scene, item, light, availW);
      else if (auto* cam = dynamic_cast<CameraNode*>(node))
         DrawCameraCards(scene, item, cam, availW);
      else
      {
         Hint(T("Select a camera or a light."));
         return;
      }
      WinCard(T("Look at"), nullptr, [&]() {
         std::vector<std::string> names = { T("None") };
         std::vector<int> ids = { 0 };
         for (const Item& other : scene->Items())
            if (other.id != item->id)
            {
               names.push_back(ItemName(other));
               ids.push_back(other.id);
            }
         int pick = std::max(0, (int)(std::find(ids.begin(), ids.end(), item->lookAt) - ids.begin()));
         if (pick >= (int)ids.size())
            pick = 0;
         if (ComboRow(T("Object"), &pick, names, "Look at in 3D View"))
         {
            item->lookAt = ids[pick];
            scene->Commit();
         }
         if (item->lookAt != 0)
         {
            const std::vector<std::string> axes = { "+X", "+Y", "+Z", "-X", "-Y", "-Z" };
            bool changed = ComboRow(T("Track axis"), &item->trackAxis, axes, "Look at track axis");
            changed |= ComboRow(T("Up axis"), &item->upAxis, { "X", "Y", "Z" }, "Look at up axis");
            changed |= FloatRow(T("Influence"), &item->lookInfluence, 0.0f, 1.0f, "%.2f", "Look at influence");
            changed |= BoolRow(T("Target Z"), &item->lookTargetZ, "Look at target up");
            if (changed)
               scene->Commit();
         }
            });
   }

   // The Material node that colours an item: the item's own node, or the first one met walking up
   // through nodes that pass the surface through.
   GraphNode* MaterialOf(const Item& item)
   {
      GraphNode* gn = FindNodeByUid(item.uid);
      auto* geo = gn != nullptr ? dynamic_cast<IGeometrySource*>(gn->node.get()) : nullptr;
      for (int hops = 0; geo != nullptr && hops < 32; hops++)
      {
         if (auto* mat = dynamic_cast<MaterialNode*>(geo))
            for (GraphNode& other : gNodes)
               if (other.node.get() == mat)
                  return &other;
         geo = geo->PassthroughSource();
      }
      return nullptr;
   }

   // A new Material between the item's node and the view, starting from the look it already had.
   void AddMaterial(Scene3DNode* scene, Item& item)
   {
      GraphNode* src = FindNodeByUid(item.uid);
      auto* geo = src != nullptr ? dynamic_cast<IGeometrySource*>(src->node.get()) : nullptr;
      if (geo == nullptr)
         return;
      PushUndoCheckpoint("Add Material");
      const Material was = geo->GetMaterial();
      const int srcIndex = src->index;
      const ImVec2 at = NodePos(*src);
      GraphNode* made = SpawnNode("Material", "3D", at.x + 320.0f, at.y);   // can move gNodes: src is stale after this
      auto* mat = made != nullptr ? dynamic_cast<MaterialNode*>(made->node.get()) : nullptr;
      std::string error;
      if (mat == nullptr || !ConnectNodes(srcIndex, 0, made->index, 0, error))
         return;
      std::copy(was.color, was.color + 3, mat->color);
      mat->metallic = was.metallic;
      mat->roughness = was.roughness;
      mat->opacity = was.opacity;
      mat->shading = was.shading;
      std::copy(was.emissionColor, was.emissionColor + 3, mat->emissionColor);
      mat->emission = was.emission;
      mat->ior = was.ior;
      mat->specular = was.specular;
      mat->transmission = was.transmission;
      mat->transmissionRoughness = was.transmissionRoughness;
      mat->clearcoat = was.clearcoat;
      mat->clearcoatRoughness = was.clearcoatRoughness;
      mat->subsurface = was.subsurface;
      std::copy(was.subsurfaceColor, was.subsurfaceColor + 3, mat->subsurfaceColor);
      mat->subsurfaceRadius = was.subsurfaceRadius;
      mat->translucency = was.translucency;
      item.uid = made->uid;
      scene->Commit();
   }

   // Nodes whose picture can feed a map pin.
   std::vector<GraphNode*> ImageChoices(const GraphNode& self)
   {
      std::vector<GraphNode*> out;
      for (GraphNode& gn : gNodes)
      {
         INode* n = gn.node.get();
         // Only nodes that make pixels (the viewport panel's test: no audio
         // sinks like Audio Out, no meters), and none of the 3D ones.
         if (&gn == &self || gn.hiddenFromCanvas || dynamic_cast<IGeometrySource*>(n) || dynamic_cast<EnvironmentNode*>(n) ||
             dynamic_cast<IPredictor*>(n) || dynamic_cast<IPaletteSource*>(n) || dynamic_cast<OutputNode*>(n) ||
             dynamic_cast<Scene3DNode*>(n) || !CanShowInViewportPanel(gn))
            continue;
         out.push_back(&gn);
      }
      return out;
   }

   // The Material tab's ball: a sphere wearing the selected Material's surface.
   class PreviewBall : public INode, public IGeometrySource
   {
   public:
      PreviewBall() { sphere.shape = 2; sphere.detail = 32; }
      unsigned int GetOutputTexture() override { return 0; }
      int GetOutputWidth() const override { return 0; }
      int GetOutputHeight() const override { return 0; }
      void CookIfNeeded(int frameId) override { sphere.CookIfNeeded(frameId); }
      const Mesh& GetMesh() override { return sphere.GetMesh(); }
      unsigned long long MeshRevision() override { return sphere.MeshRevision(); }
      Mat4 GetModelMatrix() const override { return Mat4::Identity(); }
      Material GetMaterial() const override { return src->GetMaterial(); }
      unsigned long long MaterialRevision() const override { return src->MaterialRevision(); }
      unsigned int GetSurfaceTexture() override { return src->GetSurfaceTexture(); }
      unsigned int GetMaterialTexture(int map) override { return src->GetMaterialTexture(map); }
      unsigned long long SurfaceTextureRevision() const override { return src->SurfaceTextureRevision(); }

      IGeometrySource* src = nullptr;
      GeometryNode sphere;
   };

   // Renders only when the material or one of its maps changed.
   unsigned int PreviewBallTexture(MaterialNode* mat)
   {
      static PreviewBall* sBall = nullptr;   // kept for the app's life: GL objects outlive no context
      static Render3DNode* sRender = nullptr;
      static std::vector<unsigned long long> sKey;
      static int sFrame = 0;
      if (sRender == nullptr)
      {
         sBall = new PreviewBall();
         sRender = new Render3DNode();
         sRender->width = sRender->height = tok::view3d_height;
         sRender->camDistance = 2.6f;
         sRender->camAzimuth = 35.0f;
         sRender->camElevation = 20.0f;
         sRender->geometry[0] = sBall;
      }
      sBall->src = mat;
      std::vector<unsigned long long> key = { (unsigned long long)(uintptr_t)mat, mat->MaterialRevision(),
                                              mat->SurfaceTextureRevision() };
      for (int map = 0; map < kMapCount; map++)
         key.push_back(mat->GetMaterialTexture(map));
      if (key != sKey)
      {
         sKey = key;
         sRender->CookIfNeeded(++sFrame);
      }
      return sRender->GetOutputTexture();
   }

   void DrawPreviewBall(MaterialNode* mat, float availW)
   {
      const unsigned int tex = PreviewBallTexture(mat);
      const float side = std::min(availW, 160.0f);
      Ui::CentreNext(side, availW);   // side <= availW
      Thumb::Image((ImTextureID)(intptr_t)tex, ImVec2(side, side), ImVec2(0, 1), ImVec2(1, 0));
   }

   void DrawMaterialTab(Scene3DNode* scene, float availW)
   {
      Item* item = sSel.size() == 1 ? scene->FindItem(sSel[0]) : nullptr;
      if (item == nullptr || scene->ItemKind(*item) != Kind::Geometry)
      {
         Hint(T("Select one object."));
         return;
      }
      GraphNode* gn = MaterialOf(*item);
      auto* mat = gn != nullptr ? dynamic_cast<MaterialNode*>(gn->node.get()) : nullptr;
      if (mat == nullptr)
      {
         // The column starts a spacing high for a card; a bare button needs it back.
         Ui::ExtraItemGap();
         if (ActionButton::Draw(L("Add Material"), ImVec2(-1.0f, 0)))
            AddMaterial(scene, *item);
         return;
      }
      DrawPreviewBall(mat, availW);
      if (const std::vector<FactoryPresets::Preset>* presets = FactoryPresets::For(gn->typeName))
      {
         // Picking lays a preset over the defaults; the row then shows "-" again.
         std::vector<std::string> names = { "-" };
         for (const FactoryPresets::Preset& p : *presets)
            names.push_back(p.name);
         int pick = 0;
         if (ComboRow(T("Preset"), &pick, names, "Material preset") && pick > 0)
         {
            FactoryPresets::Apply(mat, gn->typeName, pick - 1);
            gPatchDirty = true;
         }
      }
      WinCard(T("Surface"), nullptr, [&]() {
         ComboRow(T("Shading"), &mat->shading, GeometryNode::ShadingNames(), "Material shading");
         ColorRow(T("Colour"), mat->color, "Material colour");
         FloatRow(T("Metallic"), &mat->metallic, 0.0f, 1.0f, "%.2f");
         FloatRow(T("Roughness"), &mat->roughness, params::Material::roughness_lo, params::Material::roughness_hi, "%.2f");
         FloatRow(T("Specular"), &mat->specular, 0.0f, 1.0f, "%.2f");
         FloatRow(T("IOR"), &mat->ior, params::Material::ior_lo, params::Material::ior_hi, "%.2f");
         FloatRow(T("Opacity"), &mat->opacity, 0.0f, 1.0f, "%.2f");
         FloatRow(T("Transmission"), &mat->transmission, 0.0f, 1.0f, "%.2f");
         FloatRow(T("Clearcoat"), &mat->clearcoat, 0.0f, 1.0f, "%.2f");
         FloatRow(T("Sheen"), &mat->sheen, 0.0f, 1.0f, "%.2f");
         FloatRow(T("Subsurface"), &mat->subsurface, 0.0f, 1.0f, "%.2f");
            });
      InlineCard(T("Emission"), [&]() {
         ColorRow(T("Colour"), mat->emissionColor, "Material emission colour");
         FloatRow(T("Strength"), &mat->emission, params::Material::emission_lo, params::Material::emission_hi, "%.2f");
            });
      WinCard(T("Maps"), nullptr, [&]() {
         static const char* const kMaps[kMapCount] = { "Base colour", "Roughness", "Metallic", "Normal",
                                                       "AO", "Emission", "Clearcoat", "Sheen",
                                                       "Opacity", "Transmission", "Specular" };
         const std::vector<GraphNode*> choices = ImageChoices(*gn);
         std::vector<std::string> names = { T("None") };
         for (GraphNode* c : choices)
            names.push_back(NodeTitle(*c));
         names.push_back(T("Load image..."));
         const int matIndex = gn->index;
         for (int map = 0; map < kMapCount; map++)
         {
            INode* src = mat->MapInput(map).GetSource();
            int pick = 0;
            for (size_t i = 0; i < choices.size(); i++)
               if (choices[i]->node.get() == src)
                  pick = (int)i + 1;
            if (ComboRow(T(kMaps[map]), &pick, names, "Material map"))
            {
               if (pick > (int)choices.size())
               {
                  const std::string path = Platform::OpenImageDialog();
                  if (!path.empty())
                     gPendingMapLoad = { mat, map, path };
               }
               else if (pick == 0)
                  DisconnectDstPin(gn->InputPinId(1 + map));
               else
               {
                  std::string error;
                  ConnectNodes(choices[pick - 1]->index, 0, matIndex, 1 + map, error);
               }
            }
         }
         if (mat->MapInput(kMapNormal).IsConnected())
            FloatRow(T("Normal strength"), &mat->normalStrength, params::Material::normal_strength_lo, params::Material::normal_strength_hi, "%.2f");
            });
      WinCard(T("Micro surface"), nullptr, [&]() {
         ComboRow(T("Grain"), &mat->microSurface, MaterialNode::MicroSurfaceNames());
         if (mat->microSurface != 0)
         {
            FloatRow(T("Grain size"), &mat->microSize, params::Material::micro_size_lo, params::Material::micro_size_hi, "%.2f mm");
            FloatRow(T("Grain strength"), &mat->microStrength, 0.0f, 1.0f, "%.2f");
         }
         FloatRow(T("Edge radius"), &mat->edgeRadius, params::Material::edge_radius_lo, params::Material::edge_radius_hi, "%.2f mm");
            });
   }

   void DrawWorldTab(Scene3DNode* scene, float availW)
   {
      GraphNode* world = scene->worldUid != 0 ? FindNodeByUid(scene->worldUid) : nullptr;
      auto* env = world != nullptr ? dynamic_cast<EnvironmentNode*>(world->node.get()) : nullptr;
      WinCard(T("Surface"), nullptr, [&]() {
         int mode = world != nullptr ? (env != nullptr ? 2 : 3) : scene->worldColorOn ? 1 : 0;
         const int was = mode;
         std::vector<std::string> names = { T("None, transparent"), T("Background colour"), T("Environment texture") };
         if (was == 3)
            names.push_back(T("Picture"));
         if (ComboRow(T("Surface"), &mode, names, "3D View world") && mode != was)
         {
            if (mode < 2)
            {
               scene->worldUid = 0;
               scene->worldColorOn = mode == 1;
               scene->Commit();
            }
            else
               sPending.what = Pending::Hdri;
         }
         if (mode == 1)
         {
            if (ColorRow(T("Colour"), scene->worldColor, "3D View world"))
               scene->Commit();
            if (FloatRow(T("Strength"), &scene->worldStrength, params::Scene3D::world_strength_lo, params::Scene3D::world_strength_hi, "%.3f", "3D View world"))
               scene->Commit();
         }
         if (env == nullptr && ActionButton::Draw(L("Load HDRI..."), ImVec2(-1.0f, 0)))
            sPending.what = Pending::PickHdri;
         if (world != nullptr && env == nullptr)
         {
            FieldLabel(T("Source"));
            ImGui::TextUnformatted(world->typeName.c_str());
         }
         if (env != nullptr)
         {
            if (ActionButton::Draw(L("Load HDRI..."), ImVec2(-1.0f, 0)))
               sPending.what = Pending::PickHdri;
            FloatRow(T("Rotation"), &env->rotation, params::view3d::rotation_lo, params::view3d::rotation_hi, "%.0f");
            FloatRow(T("Strength"), &env->intensity, params::view3d::intensity_lo, params::view3d::intensity_hi, "%.3f");
            Scene3DNode::Settings& set = scene->settings;
            if (BoolRow(T("Background colour"), &set.backdropOn))
               scene->Commit();
            if (set.backdropOn && ColorRow(T("Colour"), set.backdrop, "3D View world"))
               scene->Commit();
            FloatRow(T("Sun threshold"), &env->sunThreshold, params::view3d::sun_threshold_lo, params::view3d::sun_threshold_hi, "%.1f");
            if (env->sunThreshold > 0.0f)
            {
               FloatRow(T("Sun angle"), &env->sunAngle, params::view3d::sun_angle_lo, params::view3d::sun_angle_hi, "%.2f");
               BoolRow(T("Sun shadow"), &env->sunShadow);
               ComboRow(T("Sun resolution"), &env->sunShadowRes, { T("From the look"), "1024", "2048", "4096" });
               FloatRow(T("Sun filter"), &env->sunShadowFilter, params::view3d::sun_shadow_filter_lo, params::view3d::sun_shadow_filter_hi, "%.2f");
            }
         }
            });
      Render3DNode& look = scene->Look();
      InlineCard(T("Light"), [&]() {
         ColorRow(T("Ambient"), look.ambientColor);
         FloatRow(T("Reflections"), &look.envIntensity, params::Render3D::env_intensity_lo, params::Render3D::env_intensity_hi, "%.2f");
            });
   }

   std::string sLastRender;     // where the last render went, shown under the buttons
   std::string sStillPath;      // a picture waiting for the Output's first cook

   bool EndsWith(const std::string& text, const char* tail)
   {
      const size_t n = std::strlen(tail);
      return text.size() >= n && text.compare(text.size() - n, n, tail) == 0;
   }

   std::string sStillError; // why the last Render Image was not written

   // Blender's File Extensions: the format's extension when the name has none.
   std::string WithExtension(const std::string& path, const char* ext)
   {
      if (path.empty() || !sSet->fileExt)
         return path;
      const size_t slash = path.find_last_of("/\\");
      const size_t dot = path.find_last_of('.');
      return dot != std::string::npos && (slash == std::string::npos || dot > slash) ? path : path + ext;
   }

   // Render slots: the newest result and the one before it, to open side by side.
   std::string sSlot[2];
   void KeepRender(const std::string& path)
   {
      sLastRender = path;
      if (sSlot[0] != path)
      {
         sSlot[1] = sSlot[0];
         sSlot[0] = path;
      }
   }

   // Render Animation's encoding: Blender's Output > Encoding (FFmpeg) panel,
   // written by the platform recorder (AVFoundation on macOS).
   void DrawEncodingCard()
   {
      Scene3DNode::Settings& set = *sSet;
      WinCard(T("Encoding"), nullptr, [&]() {
         static const std::vector<std::string> kContainers = { T("MPEG-4"), T("QuickTime") };
         ComboRow(T("Container"), &set.encContainer, kContainers);
         static const std::vector<std::string> kCodecs = { T("H.264"), T("HEVC (H.265)"), T("ProRes"), T("Motion JPEG") };
         ComboRow(T("Video codec"), &set.encCodec, kCodecs);
         if (set.encCodec == Platform::RecorderOptions::ProRes)
         {
            static const std::vector<std::string> kProfiles = { T("Proxy"), T("LT"), T("422"), T("HQ"), T("4444"), T("4444 XQ") };
            ComboRow(T("Profile"), &set.encProres, kProfiles);
            if (set.encContainer == 0)
               Hint(T("ProRes needs QuickTime; MPEG-4 writes H.264."));
         }
         else if (set.encCodec == Platform::RecorderOptions::MotionJpeg)
            FloatRow(T("Quality"), &set.encQuality, 0.0f, 1.0f, "%.2f");
         else
         {
            static const std::vector<std::string> kRates = { T("Auto"), T("Bitrate"), T("Quality") };
            ComboRow(T("Rate control"), &set.encRate, kRates);
            if (set.encRate == Platform::RecorderOptions::RateBitrate)
            {
               IntInputRow(T("Bitrate kb/s"), &set.encBitrate);
               set.encBitrate = std::clamp(set.encBitrate, 1, params::view3d::bitrate_hi);
            }
            else if (set.encRate == Platform::RecorderOptions::RateQuality)
               FloatRow(T("Quality"), &set.encQuality, 0.0f, 1.0f, "%.2f");
            IntInputRow(T("Max rate kb/s"), &set.encMaxrate);
            set.encMaxrate = std::clamp(set.encMaxrate, 0, params::view3d::bitrate_hi);
            IntInputRow(T("Keyframe interval"), &set.encGop);
            set.encGop = std::clamp(set.encGop, 0, params::view3d::gop_hi);
            BoolRow(T("B-frames"), &set.encBFrames);
            static const std::vector<std::string> kSpeeds = { T("Good"), T("Realtime") };
            ComboRow(T("Encoding speed"), &set.encSpeed, kSpeeds);
         }
         static const std::vector<std::string> kAudio = { T("AAC"), T("ALAC"), T("PCM"), T("FLAC"), T("Opus") };
         ComboRow(T("Audio codec"), &set.audCodec, kAudio);
         static const std::vector<std::string> kChannels = { T("Source"), T("Mono"), T("Stereo") };
         ComboRow(T("Channels"), &set.audChannels, kChannels);
         static const std::vector<int> kMix = { 0, 44100, 48000, 96000 };
         static const std::vector<std::string> kMixNames = { T("Source"), T("44.1 kHz"), T("48 kHz"), T("96 kHz") };
         int mix = (int)(std::find(kMix.begin(), kMix.end(), set.audRate) - kMix.begin());
         if (ComboRow(T("Sample rate"), &mix, kMixNames))
            set.audRate = kMix[(size_t)std::clamp(mix, 0, (int)kMix.size() - 1)];
         if (set.audCodec == Platform::RecorderOptions::Aac || set.audCodec == Platform::RecorderOptions::Opus)
         {
            IntInputRow(T("Audio kb/s"), &set.audBitrate);
            set.audBitrate = std::clamp(set.audBitrate, 0, params::view3d::bitrate_hi);
         }
         FloatRow(TC("audio", "Volume"), &set.audVolume, 0.0f, params::view3d::audio_volume_hi, "%.2f");
      });
   }

   // Render Image's file: Blender's Output > Format (ImageFormatSettings).
   void DrawImageFileCard()
   {
      Scene3DNode::Settings& set = *sSet;
      WinCard(T("Image File"), nullptr, [&]() {
         static const std::vector<std::string> kFormats = { T("PNG"), T("JPEG"), T("BMP"), T("Targa"), T("Targa Raw"),
                                                            T("TIFF"), T("OpenEXR"), T("JPEG 2000"), T("HEIC") };
         ComboRow(T("File format"), &set.imgFormat, kFormats);
         static const std::vector<std::string> kColors = { T("BW"), T("RGB"), T("RGBA") };
         ComboRow(T("Color"), &set.imgColor, kColors);
         const int f = set.imgFormat;
         if (f == ImageWriteOptions::Png || f == ImageWriteOptions::Tiff)
         {
            static const std::vector<std::string> kDepth = { T("8"), T("16") };
            ComboRow(T("Color depth"), &set.imgDepth, kDepth);
         }
         if (f == ImageWriteOptions::OpenExr)
         {
            static const std::vector<std::string> kDepth = { T("Float (Half)"), T("Float (Full)") };
            ComboRow(T("Color depth"), &set.imgDepth, kDepth);
            static const std::vector<std::string> kCodecs = { T("None"), T("RLE"), T("ZIPS"), T("ZIP"), T("PIZ") };
            ComboRow(T("Codec"), &set.imgExr, kCodecs);
            static const std::vector<std::string> kManage = { T("Follow Scene"), T("Override") };
            int manage = set.imgOverride ? 1 : 0;
            if (ComboRow(T("Color management"), &manage, kManage))
               set.imgOverride = manage == 1;
            if (set.imgOverride)
            {
               static const std::vector<std::string> kSpaces = { T("Linear Rec.709"), T("sRGB") };
               ComboRow(T("Color space"), &set.imgSpace, kSpaces);
            }
         }
         if (f == ImageWriteOptions::Tiff)
         {
            static const std::vector<std::string> kTiff = { T("None"), T("Deflate"), T("LZW"), T("PackBits") };
            ComboRow(T("Compression"), &set.imgTiff, kTiff);
         }
         if (f == ImageWriteOptions::Png)
         {
            IntInputRow(T("Compression %"), &set.imgCompress);
            set.imgCompress = std::clamp(set.imgCompress, 0, 100);
         }
         if (f == ImageWriteOptions::Jpeg || f == ImageWriteOptions::Jpeg2000 || f == ImageWriteOptions::Heic)
         {
            IntInputRow(T("Quality %"), &set.imgQuality);
            set.imgQuality = std::clamp(set.imgQuality, 0, 100);
         }
         BoolRow(T("File extensions"), &set.fileExt);
      });
   }

   Platform::RecorderOptions EncodeOptions()
   {
      const Scene3DNode::Settings& set = *sSet;
      Platform::RecorderOptions o;
      o.codec = set.encCodec;
      o.proresProfile = set.encProres;
      o.rateMode = set.encRate;
      o.videoBitrateKbps = set.encBitrate;
      o.maxBitrateKbps = set.encMaxrate;
      o.quality = set.encQuality;
      o.keyInterval = set.encGop;
      o.bFrames = set.encBFrames;
      o.speed = set.encSpeed;
      o.audioCodec = set.audCodec;
      o.audioBitrateKbps = set.audBitrate;
      o.audioChannels = set.audChannels;
      o.audioRate = set.audRate;
      o.audioVolume = set.audVolume;
      return o;
   }

   void StartRender(Scene3DNode* scene)
   {
      if (gOfflineRender.active || scene->activeCamera == 0)
         return;
      const char* movieExt = sSet->encContainer == 1 ? ".mov" : ".mp4";
      const std::string path = WithExtension(Platform::SaveRenderDialog(
         std::string("infinite_render") + (sSet->fileExt ? movieExt : ""), true), movieExt);
      if (path.empty())
         return;
      if (OutputNode* out = View3DEnsureOutput())
      {
         // A hidden Output never draws the body that fills these in.
         out->recordVideoPath = path;
         out->videoFormat = EndsWith(path, ".mov") ? 1 : 0;
         out->useEncode = true;
         out->encode = EncodeOptions();
         // Blender renders from Frame Start, not from wherever the playhead is.
         Transport::Instance().Seek((double)sSet->frameStart / std::max(1.0f, sSet->fps));
         out->offlineDurationSeconds = (int)sSet->seconds;
         out->offlineFps = std::max(1, (int)(sSet->fps / std::max(1, sSet->frameStep)));
         KeepRender(path);
         StartOfflineRenderSession(out);
      }
   }

   // One picture through the active camera, once the Output has one to give.
   void RenderStill(Scene3DNode* scene)
   {
      if (gOfflineRender.active || scene->activeCamera == 0)
         return;
      const char* ext = ImageFormatExtension(sSet->imgFormat);
      const std::string path = WithExtension(Platform::SaveRenderDialog(
         std::string("infinite_render") + (sSet->fileExt ? ext : ""), false), ext);
      if (path.empty())
         return;
      if (OutputNode* out = View3DEnsureOutput())
      {
         out->exportImagePath = path;
         out->imageFormat = EndsWith(path, ".jpg") || EndsWith(path, ".jpeg") ? 1 : 0;
         sStillPath = path;
      }
   }

   void PumpStill()
   {
      OutputNode* out = sStillPath.empty() ? nullptr : FindOutput();
      if (out == nullptr || out->GetOutputWidth() <= 0)
         return;
      const Scene3DNode::Settings& set = *sSet;
      ImageWriteOptions o;
      o.format = set.imgFormat;
      o.color = set.imgColor;
      o.depth = set.imgDepth;
      o.quality = set.imgQuality;
      o.compression = set.imgCompress;
      o.exrCodec = set.imgExr;
      o.tiffCodec = set.imgTiff;
      o.overrideColor = set.imgOverride;
      o.space = set.imgSpace;
      sStillError.clear();
      if (ExportImageAs(out, sStillPath, o, sStillError))
         KeepRender(sStillPath);
      sStillPath.clear();
   }

   void DrawRenderResult(float availW)
   {
      if (!sStillPath.empty())
         Hint(T("Saving image..."));
      if (!sStillError.empty())
         Hint(sStillError.c_str());
      OutputNode* out = FindOutput();
      if (out != nullptr && !gOfflineRender.active && !out->RecordStatus().empty())
         Hint(out->RecordStatus().c_str());
      std::error_code ec;
      if (sLastRender.empty() || !std::filesystem::exists(sLastRender, ec))
         return;
      for (int i = 0; i < 2; i++)
      {
         if (sSlot[i].empty() || !std::filesystem::exists(sSlot[i], ec))
            continue;
         Hint(sSlot[i].c_str());
         const std::string label = std::string(i == 0 ? T("Reveal Latest") : T("Reveal Previous"));
         if (ActionButton::Draw(label.c_str(), ImVec2(-1.0f, 0)))
            Platform::RevealInFileManager(sSlot[i]);
      }
      // Render > View Animation: play the latest render in the OS player.
      if (Platform::IsPlayableMediaPath(sLastRender) && ActionButton::Draw(L("Play Rendered Animation"), ImVec2(-1.0f, 0)))
         Platform::OpenMediaInDefaultApp(sLastRender);
   }

   void DrawRenderTab(Scene3DNode* scene)
   {
      Render3DNode& look = scene->Look();
      if (InlineCard(T("Engine")))
         ComboRow(T("Engine"), &look.engine, Render3DNode::EngineNames());
      if (look.engine == 1)
         InlineCard(T("Path Tracing"), [&]() {
         struct { const char* label; const char* id; int* v; int hi; } rows[] = {
            { T("Samples"), "##v3dptsamples", &look.ptSamples, 4096 }, { T("Bounces"), "##v3dptbounces", &look.ptBounces, 16 } };
         for (const auto& r : rows)
         {
            FieldLabel(r.label);
            ImGui::SetNextItemWidth(sFieldW);
            const int was = *r.v;
            FieldWell::Slider(r.id, r.v, 1, r.hi, "%d");
            UndoableFrom(r.v, was, "Edit in 3D View");
         }
      });
      WinCard(T("Sampling"), nullptr, [&]() {
         ComboRow(T("Viewport"), &look.samples, Render3DNode::SampleNames());
         FieldLabel(T("Render"));
         ImGui::SetNextItemWidth(sFieldW);
         const int was = look.supersample;
         FieldWell::Slider("##v3dsuper", &look.supersample, params::Render3D::supersample_lo, params::Render3D::supersample_hi, "%d");
         UndoableFrom(&look.supersample, was, "Edit in 3D View");
         if (ImGui::IsItemHovered())
            HelpTip("%s", T("Samples per frame when rendering out."));
      });
      WinCard(T("Shadows"), &look.shadowsEnabled, [&]() {
         ComboRow(T("Quality"), &look.shadowQuality, Render3DNode::ShadowQualityNames());
         FloatRow(T("Strength"), &look.shadowStrength, 0.0f, 1.0f, "%.2f");
         FloatRow(T("Softness"), &look.shadowSoftness, params::Render3D::shadow_softness_lo, params::Render3D::shadow_softness_hi, "%.2f");
         FloatRow(T("Bias"), &look.shadowBias, params::Render3D::shadow_bias_lo, params::Render3D::shadow_bias_hi, "%.4f");
      });
      InlineCard(T("Ambient Occlusion"), [&]() {
         FloatRow(T("Strength"), &look.aoStrength, 0.0f, 1.0f, "%.2f");
         FloatRow(T("Distance"), &look.aoRadius, params::Render3D::ao_radius_lo, params::Render3D::ao_radius_hi, "%.2f");
      });
      WinCard(T("Shading"), nullptr, [&]() {
         ComboRow(T("Mode"), &look.viewShading, Render3DNode::ViewShadingNames());
         if (look.viewShading == 1)
         {
            ComboRow(T("Lighting"), &look.solidLighting, Render3DNode::SolidLightingNames());
            if (look.solidLighting == 1)
            {
               ComboRow(T("MatCap"), &look.matcap, Render3DNode::MatcapNames());
               BoolRow(T("Flip MatCap"), &look.matcapFlip);
            }
            if (look.solidLighting != 2)
               FloatRow(T("Intensity"), &look.studioIntensity, params::Render3D::studio_intensity_lo, params::Render3D::studio_intensity_hi, "%.2f");
            if (look.solidLighting == 0)
            {
               BoolRow(T("World space"), &look.studioWorld);
               if (look.studioWorld)
                  FloatRow(T("Rotation"), &look.studioRotation, params::Render3D::studio_rotation_lo, params::Render3D::studio_rotation_hi, "%.0f");
               BoolRow(T("Specular"), &look.solidSpecular);
            }
            ComboRow(T("Colour"), &look.solidColor, Render3DNode::SolidColorNames());
            if (look.solidColor == 2)
               ColorRow(T("Single color"), look.solidSingle);
            BoolRow(T("Shadow"), &look.solidShadows);
            if (look.solidShadows)
               FloatRow(T("Shadow intensity"), &look.solidShadowIntensity, 0.0f, 1.0f, "%.2f");
            BoolRow(T("Outline"), &sSet->outline);
            if (sSet->outline)
               ColorRow(T("Outline color"), sSet->outlineColor);
            ComboRow(T("Background"), &sSet->bgType, { T("Theme"), T("World"), T("Viewport") });
            if (sSet->bgType == 2)
               ColorRow(T("Background color"), sSet->bgColor);
         }
      });
      WinCard(T("Cavity"), &look.cavity, [&]() {
         ComboRow(T("Type"), &look.cavityType, Render3DNode::CavityTypeNames());
         if (look.cavityType != 1)
         {
            FloatRow(T("Ridge"), &look.cavityRidge, params::Render3D::cavity_ridge_lo, params::Render3D::cavity_ridge_hi, "%.2f");
            FloatRow(T("Valley"), &look.cavityValley, params::Render3D::cavity_valley_lo, params::Render3D::cavity_valley_hi, "%.2f");
            FloatRow(T("Distance"), &look.cavityDistance, params::Render3D::cavity_distance_lo, params::Render3D::cavity_distance_hi, "%.2f");
         }
         if (look.cavityType != 0)
         {
            FloatRow(T("Curvature ridge"), &look.curvatureRidge, params::Render3D::curvature_ridge_lo, params::Render3D::curvature_ridge_hi, "%.2f");
            FloatRow(T("Curvature valley"), &look.curvatureValley, params::Render3D::curvature_valley_lo, params::Render3D::curvature_valley_hi, "%.2f");
         }
      });
      WinCard(T("Bloom"), nullptr, [&]() {
         FloatRow(T("Strength"), &look.bloom, 0.0f, 1.0f, "%.2f");
         FloatRow(T("Threshold"), &look.bloomThreshold, params::Render3D::bloom_threshold_lo, params::Render3D::bloom_threshold_hi, "%.2f");
         FloatRow(T("Radius"), &look.bloomRadius, 0.0f, 1.0f, "%.2f");
      });
      WinCard(T("Finish"), nullptr, [&]() {
         FloatRow(T("Glare"), &look.glare, 0.0f, 1.0f, "%.2f");
         FloatRow(T("Contrast"), &look.contrast, params::Render3D::contrast_lo, params::Render3D::contrast_hi, "%.2f");
         FloatRow(T("Vignette"), &look.vignette, 0.0f, 1.0f, "%.2f");
         FloatRow(T("Grain"), &look.grain, 0.0f, 1.0f, "%.2f");
         FloatRow(T("Grain size"), &look.grainSize, params::Render3D::grain_size_lo, params::Render3D::grain_size_hi, "%.1f px");
      });
      WinCard(T("Motion Blur"), &look.motionBlur, [&]() {
         ComboRow(T("Position"), &look.motionPosition, Render3DNode::MotionPositionNames());
         FloatRow(T("Shutter"), &look.motionShutter, params::Render3D::motion_shutter_lo, params::Render3D::motion_shutter_hi, "%.2f");
         FloatRow(T("Max blur"), &look.motionMax, params::Render3D::motion_max_lo, params::Render3D::motion_max_hi, "%.0f px");
      });
      WinCard(T("Film"), nullptr, [&]() {
         BoolRow(T("Transparent"), &sSet->transparent);
         FloatRow(T("Filter size"), &sSet->filterSize, params::view3d::filter_size_lo, params::view3d::filter_size_hi, "%.2f px");
         FloatRow(T("Dither"), &sSet->dither, params::view3d::dither_lo, params::view3d::dither_hi, "%.2f");
         BoolRow(T("Simplify"), &sSet->simplify);
      });
      WinCard(T("Render Region"), nullptr, [&]() {
         BoolRow(T("Region"), &sSet->border);
         if (sSet->border)
         {
            FloatPairRow(T("Min"), &sSet->borderMin[0], &sSet->borderMin[1], 0.0f, 1.0f, "X %.3f", "Y %.3f");
            FloatPairRow(T("Max"), &sSet->borderMax[0], &sSet->borderMax[1], 0.0f, 1.0f, "X %.3f", "Y %.3f");
            BoolRow(T("Crop to region"), &sSet->crop);
         }
      });
      WinCard(T("Colour Management"), nullptr, [&]() {
         ComboRow(T("View"), &look.tonemap, Render3DNode::TonemapNames());
         FloatRow(T("Exposure"), &look.exposure, params::Render3D::exposure_lo, params::Render3D::exposure_hi, "%.2f");
         FloatRow(T("Gamma"), &sSet->gamma, params::view3d::gamma_lo, params::view3d::gamma_hi, "%.2f");
         ComboRow(T("Look"), &sSet->look, std::vector<std::string>{ T("None"), T("Low contrast"), T("Medium contrast"), T("High contrast"), T("Faded") });
         BoolRow(T("White Balance"), &sSet->wbOn);
         if (sSet->wbOn)
         {
            FloatRow(T("Temperature"), &sSet->wbTemp, params::view3d::wb_temp_lo, params::view3d::wb_temp_hi, "%.0f K");
            FloatRow(T("Tint"), &sSet->wbTint, params::view3d::wb_tint_lo, params::view3d::wb_tint_hi, "%.1f");
            // The white point is the colour the balance turns white; picking one sets temperature and tint.
            float wb[3], white[3];
            Scene3DNode::WhiteBalanceGains(sSet->wbTemp, sSet->wbTint, wb);
            for (int k = 0; k < 3; k++)
               white[k] = 1.0f / std::max(wb[k], 1e-4f);
            const float top = std::max({ white[0], white[1], white[2] });
            for (float& c : white)
               c /= top;
            if (ColorRow(T("White point"), white))
               Scene3DNode::WhiteBalanceFromPoint(white, sSet->wbTemp, sSet->wbTint);
         }
      });
   }

   void DrawOutputTab(Scene3DNode* scene, float availW)
   {
      PumpStill();
      Render3DNode& look = scene->Look();
      WinCard(T("Format"), nullptr, [&]() {
         int w = (int)scene->renderW, h = (int)scene->renderH;
         {
            // X | Y on one row (Block 4b pairs).
            FieldLabel(T("Resolution"));
            const float half = (sFieldW - tok::space_1) * 0.5f;
            FieldWell::PushStyle();
            ImGui::SetNextItemWidth(half);
            const bool cw = FieldWell::InputInt("##v3dresx", &w);
            Undoable("Edit in 3D View");
            FormParts::Inline(0.0f, tok::space_1);
            ImGui::SetNextItemWidth(sFieldW - half - tok::space_1);
            const bool ch = FieldWell::InputInt("##v3dresy", &h);
            Undoable("Edit in 3D View");
            FieldWell::PopStyle();
            if (cw)
               KeepingLenses(scene, [&] { scene->renderW = (float)std::clamp(w, tok::view3d_w_lo, tok::view3d_w_hi); });
            if (ch)
               KeepingLenses(scene, [&] { scene->renderH = (float)std::clamp(h, tok::view3d_w_lo, tok::view3d_w_hi); });
         }
         if (ActionButton::Draw(L("Swap Width and Height"), ImVec2(-1.0f, 0)))
         {
            PushUndoCheckpoint("Swap Width and Height");
            KeepingLenses(scene, [&] { std::swap(scene->renderW, scene->renderH); });
         }
         FloatRow(T("Resolution %"), &sSet->percent, params::view3d::percent_lo, params::view3d::percent_hi, "%.0f%%");
         FieldLabel(T("Final size"));
         char finalSize[32];
         snprintf(finalSize, sizeof(finalSize), "%d x %d", (int)(scene->renderW * sSet->percent / 100.0f), (int)(scene->renderH * sSet->percent / 100.0f));
         ImGui::TextUnformatted(finalSize);
         static const std::vector<int> kRates = { 24, 25, 30, 48, 50, 60, 120 };
         static const std::vector<std::string> kRateNames = { "24 fps", "25 fps", "30 fps", "48 fps", "50 fps", "60 fps", "120 fps" };
         int rate = (int)(std::find(kRates.begin(), kRates.end(), (int)sSet->fps) - kRates.begin());
         if (ComboRow(T("Frame rate"), &rate, kRateNames))
            sSet->fps = (float)kRates[rate];
         FloatRow(T("Base"), &sSet->fpsBase, params::view3d::fps_base_lo, params::view3d::fps_base_hi, "%.3f");
         FloatPairRow(T("Pixel aspect"), &sSet->pixelAspect[0], &sSet->pixelAspect[1], 0.1f, 10.0f, "X %.2f", "Y %.2f");
            });
      WinCard(T("Frame Range"), nullptr, [&]() {
         int seconds = (int)sSet->seconds;
         if (IntInputRow(T("Seconds"), &seconds))
            sSet->seconds = (float)std::clamp(seconds, 1, 3600);
         FieldLabel(T("Frames"));
         ImGui::Text("%d", (int)(sSet->seconds * sSet->fps) / std::max(1, sSet->frameStep));
         IntInputRow(T("Start"), &sSet->frameStart);
         sSet->frameStart = std::max(0, sSet->frameStart);
         IntInputRow(T("Step"), &sSet->frameStep);
         sSet->frameStep = std::clamp(sSet->frameStep, 1, 100);
         ComboRow(T("Jump by"), &sSet->jumpUnit, std::vector<std::string>{ T("Frames"), T("Seconds") });
         FloatRow(T("Jump"), &sSet->jumpDelta, params::view3d::jump_lo, params::view3d::jump_hi, "%.1f");
            });
      WinCard(T("Stamp"), &sSet->stamp, [&]() {
         Checks("##checks5", {
            { T("Date"), &sSet->stampDate },
            { T("Time"), &sSet->stampTime },
            { T("Frame"), &sSet->stampFrame },
            { T("Frame range"), &sSet->stampRange },
            { T("Camera"), &sSet->stampCamera },
            { T("Lens"), &sSet->stampLens },
            { T("Scene"), &sSet->stampScene },
            { T("Render time"), &sSet->stampRender },
            { T("Note"), &sSet->stampNote },
            { T("Marker"), &sSet->stampMarker },
            { T("Filename"), &sSet->stampFile },
            { T("Hostname"), &sSet->stampHost },
            { T("Memory"), &sSet->stampMemory },
         });
         if (sSet->stampNote)
         {
            char buf[128];
            std::snprintf(buf, sizeof(buf), "%s", scene->stampNote.c_str());
            FieldLabel(T("Note text"));
            ImGui::SetNextItemWidth(sFieldW);
            if (FieldWell::InputText("##v3dstampnote", buf, sizeof(buf)))
               scene->stampNote = buf;
            Undoable("Edit in 3D View");
         }
         BoolRow(T("Labels"), &sSet->stampLabels);
         FloatRow(T("Font size"), &sSet->stampSize, params::view3d::stamp_size_lo, params::view3d::stamp_size_hi, "%.0f");
         ColorRow(T("Text"), sSet->stampFg);
         ColorRow(T("Background"), sSet->stampBg);
      });
      WinCard(T("Output"), nullptr, [&]() {
         static const std::vector<std::string> kDepths = { "8", "16" };
         int depth = look.floatOutput ? 1 : 0;
         if (ComboRow(T("Colour Depth"), &depth, kDepths))
            look.floatOutput = depth == 1;
         ComboRow(T("Pass"), &look.renderPass, Render3DNode::RenderPassNames());
         if (look.renderPass >= 1 && look.renderPass <= 9)
            FloatRow(T("Alpha threshold"), &look.passThreshold, 0.0f, 1.0f, "%.2f");
         if (look.renderPass == 5)
         {
            FloatRow(T("Mist start"), &look.mistStart, params::Render3D::mist_start_lo, params::Render3D::mist_start_hi, "%.2f");
            FloatRow(T("Mist depth"), &look.mistDepth, params::Render3D::mist_depth_lo, params::Render3D::mist_depth_hi, "%.2f");
            ComboRow(T("Falloff"), &look.mistFalloff, Render3DNode::MistFalloffNames());
            FloatRow(T("Intensity"), &look.mistIntensity, 0.0f, 1.0f, "%.2f");
            FloatRow(T("Height"), &look.mistHeight, params::Render3D::mist_height_lo, params::Render3D::mist_height_hi, "%.2f");
         }
         ComboRow(T("Projection"), &look.projection, Render3DNode::ProjectionNames());
         if (look.projection == Render3DNode::kEquirect || look.projection == Render3DNode::kCylindrical)
         {
            FloatRow(T("Min latitude"), &look.latMin, params::Render3D::lat_min_lo, params::Render3D::lat_min_hi, "%.0f");
            FloatRow(T("Max latitude"), &look.latMax, params::Render3D::lat_max_lo, params::Render3D::lat_max_hi, "%.0f");
            FloatRow(T("Min longitude"), &look.lonMin, params::Render3D::lon_min_lo, params::Render3D::lon_min_hi, "%.0f");
            FloatRow(T("Max longitude"), &look.lonMax, params::Render3D::lon_max_lo, params::Render3D::lon_max_hi, "%.0f");
         }
         if (look.projection == Render3DNode::kFisheye)
         {
            ComboRow(T("Lens"), &look.fisheyeLens, Render3DNode::FisheyeLensNames());
            if (look.fisheyeLens == 2)
            {
               static const char* const kK[5] = { "K0", "K1", "K2", "K3", "K4" };
               for (int k = 0; k < 5; k++)
                  FloatRow(T(kK[k]), &look.fisheyeK[k], params::Render3D::fisheye_k_lo, params::Render3D::fisheye_k_hi, "%.4g");
            }
            FloatRow(T("Dome angle"), &look.domeAngle, params::Render3D::dome_angle_lo, params::Render3D::dome_angle_hi, "%.0f");
            FloatRow(T("Dome tilt"), &look.domeTilt, params::Render3D::dome_tilt_lo, params::Render3D::dome_tilt_hi, "%.0f");
         }
            });
      DrawImageFileCard();
      DrawEncodingCard();
      Ui::BeginDisabled(gOfflineRender.active || scene->activeCamera == 0);
      if (ActionButton::Draw(L("Render Image"), ImVec2(-1.0f, 0)))
         RenderStill(scene);
      if (!Platform::PluginModeActive() && // the DAW bounces
          ActionButton::Draw(L("Render Animation"), ImVec2(-1.0f, 0), ActionButton::Kind::Primary))
         StartRender(scene);
      Ui::EndDisabled();
      Ui::BeginDisabled(!gOfflineRender.active);
      if (ActionButton::Draw(L("Cancel Render"), ImVec2(-1.0f, 0)))
         ArrangeRenderCancelActive();
      Ui::EndDisabled();
      if (scene->activeCamera == 0)
         Hint(T("Add a camera to render."));
      DrawRenderResult(availW);
   }

   const std::vector<std::string>& OrientationNames()
   {
      static std::vector<std::string> names;
      names = { T("Global"), T("Local"), T("View"), T("Cursor") };
      for (int i = 0; i < sSet->customCount; i++)
         names.push_back(std::string(T("Custom")) + " " + std::to_string(i + 1));
      return names;
   }

   const std::vector<std::string>& PivotNames()
   {
      static const std::vector<std::string> kNames = { T("Median Point"), T("Individual Origins"), T("Active Element"), T("3D Cursor") };
      return kNames;
   }

   void DrawViewTab(Scene3DNode* scene, float availW)
   {
      Scene3DNode::Settings& set = *sSet;
      WinCard(T("Transform"), nullptr, [&]() {
         ComboRow(T("Orientation"), &set.orientation, OrientationNames());
         ComboRow(T("Pivot"), &set.pivot, PivotNames());
         BoolRow(T("Only locations"), &set.onlyLocations);
         Ui::BeginDisabled(sSel.empty() || set.customCount >= 4);
         if (ActionButton::Draw(L("Create Orientation"), ImVec2(-1.0f, 0)))
            CreateOrientation(scene);
         Ui::EndDisabled();
         Ui::BeginDisabled(set.orientation < 4);
         if (ActionButton::Draw(L("Delete Orientation"), ImVec2(-1.0f, 0)))
            DeleteOrientation();
         Ui::EndDisabled();
            });
      WinCard(T("Units"), nullptr, [&]() {
         ComboRow(T("System"), &set.unitSystem, std::vector<std::string>{ T("None"), T("Metric"), T("Imperial") });
         if (set.unitSystem == 1)
            ComboRow(T("Length"), &set.lengthUnit, std::vector<std::string>{ T("Meters"), T("Centimeters"), T("Millimeters"), T("Kilometers") });
         if (set.unitSystem == 2)
            ComboRow(T("Length"), &set.lengthUnit, std::vector<std::string>{ T("Feet"), T("Inches"), T("Yards") });
         if (set.unitSystem != 0)
            BoolRow(T("Separate units"), &set.unitSeparate);
         FloatRow(T("Unit scale"), &set.unitScale, params::view3d::unit_scale_lo, params::view3d::unit_scale_hi, "%.3f");
         ComboRow(T("Rotation"), &set.rotUnits, std::vector<std::string>{ T("Degrees"), T("Radians") });
            });
      WinCard(T("Snap"), nullptr, [&]() {
         BoolRow(T("On"), &set.snap);
         FloatRow(T("Move"), &set.snapMove, params::view3d::snap_move_lo, params::view3d::snap_move_hi, "%.2f");
         FloatRow(T("Rotate"), &set.snapRot, params::view3d::snap_rot_lo, params::view3d::snap_rot_hi, "%.0f");
         FloatRow(T("Scale"), &set.snapScale, params::view3d::snap_scale_lo, params::view3d::snap_scale_hi, "%.2f");
         Checks("##checks7", {
            { T("To other objects"), &set.snapObjects },
            { T("Use for move"), &set.snapTranslate },
            { T("Use for rotate"), &set.snapRotate },
            { T("Use for scale"), &set.snapScaleOn },
            { T("Absolute increment"), &set.snapAbsolute },
         });
         FloatRow(T("Rotate precision"), &set.snapRotFine, params::view3d::snap_rot_fine_lo, params::view3d::snap_rot_fine_hi, "%.1f");
         ComboRow(T("Snap target"), &set.snapTarget, std::vector<std::string>{ T("Closest"), T("Center"), T("Median"), T("Active") });
         Checks("##checks8", {
            { T("Selectable only"), &set.snapSelectable },
            { T("Align rotation to target"), &set.snapAlign },
         });
         ComboRow(T("Surface"), &set.snapSurface, std::vector<std::string>{ T("Off"), T("Face"), T("Nearest face"), T("Volume") });
         if (set.snapSurface != 0)
            Checks("##checks9", {
               { T("Backface culling"), &set.snapBackface },
               { T("Same target"), &set.snapSameTarget },
            });
            });
      WinCard(T("Proportional Editing"), nullptr, [&]() {
         BoolRow(T("On (O)"), &set.proportional);
         ComboRow(T("Falloff"), &set.propFalloff, std::vector<std::string>{ T("Smooth"), T("Sphere"), T("Root"), T("Linear"), T("Sharp"), T("Constant") });
         FloatRow(T("Size"), &set.propSize, params::view3d::prop_size_lo, params::view3d::prop_size_hi, "%.2f");
         BoolRow(T("Projected from view"), &set.projectedProp);
            });
      WinCard(T("Placement"), nullptr, [&]() {
         ComboRow(T("Depth"), &set.planeDepth, std::vector<std::string>{ T("Cursor Plane"), T("Cursor View") });
         ComboRow(T("Orientation"), &set.planeOrient, std::vector<std::string>{ T("Default"), T("Surface") });
         Ui::BeginDisabled(set.planeDepth == 1 || set.planeOrient == 1);
         BoolRow(T("Auto axis"), &set.planeAuto);
         Ui::BeginDisabled(set.planeAuto);
         ComboRow(T("Plane axis"), &set.planeAxis, std::vector<std::string>{ "X", "Y", "Z" });
         Ui::EndDisabled();
         Ui::EndDisabled();
            });
      WinCard(T("3D Cursor"), nullptr, [&]() {
         FieldLabel(T("Location"));
         ImGui::SetNextItemWidth(sFieldW);
         FieldWell::PushStyle();
         float cur[3] = { set.cursor[0], -set.cursor[2], set.cursor[1] };
         if (FieldWell::DragN("##v3dcursor", cur, 3, params::view3d::v3dcursor_speed, 0.0f, 0.0f, "%.2f"))
         {
            set.cursor[0] = cur[0]; set.cursor[2] = -cur[1]; set.cursor[1] = cur[2];
         }
         FieldWell::PopStyle();
         Undoable("Move 3D cursor");
         ComboRow(T("Rotation mode"), &set.cursorRotMode, { T("XYZ Euler"), T("Quaternion"), T("Axis Angle") }, "3D cursor rotation mode");
         FieldLabel(T("Rotation"));
         ImGui::SetNextItemWidth(sFieldW);
         FieldWell::PushStyle();
         if (set.cursorRotMode == 0)
         {
            float disp[3];
            ToDisplayRotation(set.cursorRot, disp);
            if (FieldWell::DragN("##v3dcursorrot", disp, 3, params::view3d::v3dcursorrot_speed, 0.0f, 0.0f, "%.1f"))
               FromDisplayRotation(disp, set.cursorRot);
         }
         else
         {
            float q[4];
            CursorQuaternion(q);
            if (set.cursorRotMode == 1)
            {
               if (FieldWell::DragN("##v3dcursorrot", q, 4, 0.01f, -1.0f, 1.0f, "%.3f"))
                  SetCursorQuaternion(q);
            }
            else
            {
               const float half = std::acos(std::clamp(q[0], -1.0f, 1.0f)), sn = std::max(1e-6f, std::sin(half));
               float aa[4] = { half * 2.0f * 180.0f / kPi, q[1] / sn, q[2] / sn, q[3] / sn };
               if (half < 1e-4f)
                  aa[1] = aa[2] = 0.0f, aa[3] = 1.0f;
               if (FieldWell::DragN("##v3dcursorrot", aa, 4, 0.5f, 0.0f, 0.0f, "%.2f"))
               {
                  const float an = std::max(1e-6f, std::sqrt(aa[1] * aa[1] + aa[2] * aa[2] + aa[3] * aa[3]));
                  const float h = aa[0] * kPi / tok::view3d_h_ratio, sh = std::sin(h) / an;
                  const float nq[4] = { std::cos(h), aa[1] * sh, aa[2] * sh, aa[3] * sh };
                  SetCursorQuaternion(nq);
               }
            }
         }
         FieldWell::PopStyle();
         Undoable("Turn 3D cursor");
         Ui::BeginDisabled(sSel.empty());
         if (ActionButton::Draw(L("Cursor to Selected"), ImVec2(-1.0f, 0)))
            CursorToSelected(scene);
         if (ActionButton::Draw(L("Selection to Cursor"), ImVec2(-1.0f, 0)))
            SelectionToCursor(scene);
         Ui::EndDisabled();
            });
      WinCard(T("View"), nullptr, [&]() {
         FloatRow(T("Focal length"), &set.viewLens, params::view3d::view_lens_lo, params::view3d::view_lens_hi, "%.0f mm");
         FloatRow(T("Clip start"), &set.clipStart, params::view3d::clip_start_lo, params::view3d::clip_start_hi, "%.3f");
         FloatRow(T("Clip end"), &set.clipEnd, params::view3d::clip_end_lo, params::view3d::clip_end_hi, "%.0f");
         BoolRow(T("Lock to 3D cursor"), &set.lockCursor);
         BoolRow(T("Lock rotation"), &set.lockRotation);
            });
      WinCard(T("Viewport Visibility"), nullptr, [&]() {
         Checks("##checks9", {
            { T("Cameras shown"), &set.showCameras },
            { T("Cameras selectable"), &set.pickCameras },
            { T("Lights shown"), &set.showLights },
            { T("Lights selectable"), &set.pickLights },
            { T("Empties shown"), &set.showEmpties },
            { T("Empties selectable"), &set.pickEmpties },
            { T("Metaballs shown"), &set.showMetas },
            { T("Metaballs selectable"), &set.pickMetas },
            { T("Point clouds shown"), &set.showPoints },
            { T("Point clouds selectable"), &set.pickPoints },
         });
            });
      WinCard(T("Overlays"), nullptr, [&]() {
         Checks("##checks11", {
            { T("Text info"), &set.textInfo },
            { T("Statistics"), &set.stats },
            { T("Origins (all)"), &set.originsAll },
            { T("3D cursor"), &set.showCursor },
            { T("Extras"), &set.showExtras },
            { T("Light colors"), &set.lightColors },
            { T("Outline selected"), &set.outlineSel },
            { T("Wireframe"), &set.wireOver },
            { T("Performance"), &set.showPerf },
         });
         FloatRow(T("Wire opacity"), &set.wireOpacity, 0.0f, 1.0f, "%.2f");
         BoolRow(T("Motion paths"), &set.motionPaths);
         if (set.motionPaths && !sTrails.empty() && ActionButton::Draw(L("Clear paths"), ImVec2(-1.0f, 0)))
            sTrails.clear();
         BoolRow(T("Fade inactive"), &set.fadeInactive);
         if (set.fadeInactive)
            FloatRow(T("Fade"), &set.fadeAlpha, 0.0f, 1.0f, "%.2f");
            });
      WinCard(T("Viewport Shading"), nullptr, [&]() {
         BoolRow(T("Backface culling"), &set.cullBack);
         FloatRow(T("X-ray alpha"), &set.xrayAlpha, 0.0f, 1.0f, "%.2f");
            });
      WinCard(T("Grid"), nullptr, [&]() {
         BoolRow(T("Orthographic grid"), &set.orthoGrid);
         FieldLabel(T("Axes"));
         Checks("##gridaxes", { { "X", &set.axisX }, { "Y", &set.axisY }, { "Z", &set.axisZ } });
         FloatRow(T("Scale"), &set.gridScale, params::view3d::grid_scale_lo, params::view3d::grid_scale_hi, "%.3f");
         if (IntInputRow(T("Lines"), &set.gridLines))
            set.gridLines = std::clamp(set.gridLines, 1, 200);
         if (IntInputRow(T("Subdivisions"), &set.gridSubdiv))
            set.gridSubdiv = std::clamp(set.gridSubdiv, 2, 100);
            });
      WinCard(T("Gizmos"), nullptr, [&]() {
         Checks("##checks12", {
            { T("Navigate"), &set.gizmoNav },
            { T("Move, rotate, scale"), &set.gizmoMove },
            { T("Light size"), &set.gizmoLightSize },
            { T("Light look-at"), &set.gizmoLightLook },
            { T("Camera lens"), &set.gizmoCamLens },
            { T("Camera focus distance"), &set.gizmoCamFocus },
         });
            });
      InlineCard(T("Passepartout"), [&]() {
         FloatRow(T("Opacity"), &set.passAlpha, 0.0f, 1.0f, "%.2f");
      });
      WinCard(T("Safe Areas"), &set.safe, [&]() {
         FloatRow(T("Title"), &set.safeTitle, params::view3d::safe_title_lo, params::view3d::safe_title_hi, "%.3f");
         FloatRow(T("Action"), &set.safeAction, params::view3d::safe_action_lo, params::view3d::safe_action_hi, "%.3f");
         BoolRow(T("Center-cut"), &set.safeCenter);
      });
      WinCard(T("Composition Guides"), nullptr, [&]() {
         ColorRow(T("Colour"), set.guideColor);
         Checks("##checks13", {
            { T("Thirds"), &set.thirds },
            { T("Center"), &set.center },
            { T("Diagonal"), &set.diagonal },
            { T("Golden"), &set.golden },
            { T("Golden triangle A"), &set.goldenTriA },
            { T("Golden triangle B"), &set.goldenTriB },
            { T("Harmonious triangle A"), &set.harmonyTriA },
            { T("Harmonious triangle B"), &set.harmonyTriB },
         });
      });
   }

   // A child whose first card touches its top and sides, so the card lines up with the rail.
   void BeginCardColumn(const char* id, ImGuiChildFlags flags)
   {
      Ui::PushWindowPad(ImVec2(SectionCard::Pad(), 0.0f));
      ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding | flags);
      ImGui::PopStyleVar();
      SectionCard::BeginWindow();
      Ui::JoinBelow();
   }

   void EndCardColumn()
   {
      SectionCard::EndWindow();
      EndChildSafe();
   }

   void DrawSide(Scene3DNode* scene, float panelW)
   {
      PushDockedPanelStyle(/*isChild=*/true);
      const ImVec2 savedPad = ImGui::GetStyle().WindowPadding;
      ImGui::GetStyle().WindowPadding = ImVec2(tok::space_3, tok::space_3);
      ImGui::BeginChild("##v3dside", ImVec2(panelW, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
      ImGui::GetStyle().WindowPadding = savedPad;
      PopDockedPanelStyle();
      sLayoutProbe.sideMn = ImGui::GetWindowPos();
      sLayoutProbe.sideMx = ImVec2(sLayoutProbe.sideMn.x + ImGui::GetWindowWidth(), sLayoutProbe.sideMn.y + ImGui::GetWindowHeight());
      sLayoutProbe.sideFrame = ImGui::GetFrameCount();
      UiDensity::Compact compact;   // the settings are a compact strip (Photoshop / Affinity Properties size)
      float availW = Ui::AvailW();
      // The title names the tab that is open (Render, Object, Material...), as Blender's Properties header does.
      {
         Item* const ti = sSel.size() == 1 ? scene->FindItem(sSel[0]) : nullptr;
         const bool light = ti != nullptr && scene->ItemKind(*ti) == Kind::Light;
         const char* name = sTab == kSceneTab ? T("Scene") : sTab == 0 ? T("Render") : sTab == 1 ? T("Output")
                            : sTab == 2 ? T("World") : sTab == 3 ? T("Object") : sTab == 4 ? (light ? T("Light") : T("Camera"))
                            : sTab == kMaterialTab ? T("Material") : sTab == 5 ? T("Viewport") : T("3D View");
         SectionCard::Title(name);
      }
      FormParts::Inline(availW - tok::space_4 + ImGui::GetStyle().WindowPadding.x);
      {
         const float sz = tok::view3d_sz;
         if (UiInteract::Hit("##closev3dside", ImVec2(sz, sz)))
            sSideOpen = false;
         const ImVec2 bmin = ImGui::GetItemRectMin(), bmax = ImGui::GetItemRectMax();
         glyph::DrawX(ImGui::GetWindowDrawList(), ImVec2((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f), sz * 0.65f,
                      ImGui::GetColorU32(ImGui::IsItemHovered() ? ImGuiCol_Text : ImGuiCol_TextDisabled));
      }

      // The tab strip, Blender's order after the scene list: what renders, where it goes, the world, then the selection.
      Item* item = sSel.size() == 1 ? scene->FindItem(sSel[0]) : nullptr;
      const char* dataGlyph = item != nullptr ? KindGlyph(scene, *item) : IconsInfinite::ViewCamera;
      const Kind kind = item != nullptr ? scene->ItemKind(*item) : Kind::Missing;
      const bool hasData = kind == Kind::Camera || kind == Kind::Light;
      // Picking a camera or a light opens its settings, the likeliest reason to pick it, unless the list is open.
      static int sPicked = 0;
      if ((item != nullptr ? item->id : 0) != sPicked)
      {
         sPicked = item != nullptr ? item->id : 0;
         if (hasData && sTab != kSceneTab)
            sTab = 4;
      }
      if (sTab == 4 && !hasData)
         sTab = item != nullptr ? 3 : 0;
      ImGui::BeginGroup();
      const bool isGeometry = kind == Kind::Geometry && sSel.size() == 1;
      if (sTab == kMaterialTab && !isGeometry)
         sTab = item != nullptr ? 3 : 0;
      const struct { int tab; const char* id; const char* icon; const char* tip; bool show; } kTabs[8] = {
         { kSceneTab, "##t6", IconsInfinite::Arrange, T("Scene"), true },
         { 0, "##t0", IconsInfinite::ShadeRender, T("Render"), true },
         { 1, "##t1", IconsInfinite::Folder, T("Output"), true },
         { 2, "##t2", IconsInfinite::World, T("World"), true },
         { 3, "##t3", IconsInfinite::Cube, T("Object"), item != nullptr },
         { 4, "##t4", dataGlyph, kind == Kind::Light ? T("Light") : T("Camera"), hasData },
         { kMaterialTab, "##t7", IconsInfinite::ShadeSolid, T("Material"), isGeometry },
         { 5, "##t5", IconsInfinite::Settings, T("Viewport"), true },
      };
      for (const auto& tab : kTabs)
         if (tab.show && PanelKit::ToolChip(tab.id, tab.icon, sTab == tab.tab, tab.tip))
            sTab = tab.tab;
      ImGui::EndGroup();
      ActionButton::RowNext();
      BeginCardColumn("##v3dprops", ImGuiChildFlags_None);
      availW = std::floor(Ui::AvailW());
      sFieldW = std::max(tok::view3d_field_w_min, availW - FieldLabelW());
      sCard.clear();
      if (sTab == kSceneTab) DrawOutliner(scene, availW, Ui::AvailH());
      else if (sTab == 0) DrawRenderTab(scene);
      else if (sTab == 1) DrawOutputTab(scene, availW);
      else if (sTab == 2) DrawWorldTab(scene, availW);
      else if (sTab == 3) DrawObjectTab(scene, availW);
      else if (sTab == 4) DrawDataTab(scene, availW);
      else if (sTab == kMaterialTab) DrawMaterialTab(scene, availW);
      else DrawViewTab(scene, availW);
      EndCardColumn();
      compact.End(); // before the child closes: the pushes were made inside it
      EndChildSafe();
   }

   void DrawAddItems(Scene3DNode* scene)
   {
      std::vector<const GraphNode*> nodes;
      for (const GraphNode& gn : gNodes)
      {
         bool inScene = false;
         for (const Item& it : scene->Items())
            inScene = inScene || it.uid == gn.uid;
         if (!inScene && View3DCanAdd(gn) && dynamic_cast<EnvironmentNode*>(gn.node.get()) == nullptr)
            nodes.push_back(&gn);
      }
      if (MenuParts::SubMenu(T("Mesh"), true))
      {
         const auto& shapes = GeometryNode::ShapeNames();
         for (int i = 0; i < (int)shapes.size(); i++)
            if (MenuParts::Item(T(shapes[(size_t)i].c_str())))
            {
               sPending.what = Pending::Primitive;
               sPending.primShape = i;
            }
         MenuParts::EndMenu();
      }
      if (MenuParts::SubMenu(T("From canvas"), !nodes.empty()))
      {
         for (const GraphNode* gn : nodes)
            if (MenuParts::Item((gn->typeName + " " + std::to_string(gn->index)).c_str()))
            {
               sPending.what = Pending::Node;
               sPending.uid = gn->uid;
            }
         MenuParts::EndMenu();
      }
      if (MenuParts::SubMenu(T("Empty"), true))
      {
         for (int i = 0; i < 7; i++)
            if (MenuParts::Item(T(kEmptyShapes[i])))
            {
               sPending.what = Pending::Empty;
               sPending.primShape = i;
            }
         if (MenuParts::Item(T("Image...")))
            sPending.what = Pending::Picture;
         MenuParts::EndMenu();
      }
      MenuParts::Separator();
      if (MenuParts::Item(T("Camera")))
         sPending.what = Pending::Camera;
      MenuParts::Separator();
      const struct { const char* name; int type; } kLights[4] = {
         { "Point Light", 1 }, { "Sun Light", 2 }, { "Spot Light", 4 }, { "Area Light", 5 }
      };
      for (const auto& l : kLights)
         if (MenuParts::Item(T(l.name)))
         {
            sPending.what = Pending::Light;
            sPending.lightType = l.type;
         }
      MenuParts::Separator();
      if (MenuParts::Item(T("HDRI...")))
         sPending.what = Pending::PickHdri;
      MenuParts::Separator();
      if (MenuParts::Item(T("New scene")))
         sPending.what = Pending::Scene;
      if (MenuParts::Item(T("Copy Scene"), Keymap::Text(Keymap::Act::Copy)))
         sCopiedScene = scene->SceneText();
      if (MenuParts::Item(T("Paste Scene"), Keymap::Text(Keymap::Act::Paste), false, !sCopiedScene.empty()))
         sPending.what = Pending::PasteScene;
      if (MenuParts::Item(T("Duplicate Scene"), MODKEY "+D"))
         sPending.what = Pending::DuplicateScene;
      MenuParts::Separator();
      if (MenuParts::Item(T("Delete Scene")))
         sPending.what = Pending::DeleteScene;
   }

   void DrawPopups(Scene3DNode* scene)
   {
      if (sOpenAdd)
         ImGui::OpenPopup("##v3daddmenu");
      if (sOpenMenu)
         ImGui::OpenPopup("##v3dcontext");
      sOpenAdd = sOpenMenu = false;
      if (sOpenPivot)
         ImGui::OpenPopup("##v3dpivot");
      if (sOpenOrient)
         ImGui::OpenPopup("##v3dorient");
      sOpenPivot = sOpenOrient = false;
      auto choose = [](const std::vector<std::string>& names, int* v, const char* undo)
      {
         for (int i = 0; i < (int)names.size(); i++)
            if (MenuParts::Item(names[i].c_str(), nullptr, i == *v) && i != *v)
            {
               PushUndoCheckpoint(undo);
               *v = i;
            }
      };
      if (sOpenPattern)
         ImGui::OpenPopup("##v3dpattern");
      sOpenPattern = false;
      if (DialogParts::Begin("##v3dpattern"))
      {
         DialogParts::Title(T("Select Pattern"));
         DialogParts::Message(T("Names to select. * matches any text."));
         bool go = DialogParts::TextField("##v3dpatterntext", T("Names"), sPattern, sizeof(sPattern), tok::view3d_field_w_md);
         const int b = DialogParts::Buttons({ L("Cancel"), L("Select") });
         go = go || b == 1;
         if (go)
            SelectPattern(scene);
         if (go || b == 0 || DialogParts::Cancelled())
            ImGui::CloseCurrentPopup();
         DialogParts::End();
      }
      if (sOpenSelMenu)
         ImGui::OpenPopup("##v3dselmenu");
      sOpenSelMenu = false;
      if (MenuParts::BeginPopup("##v3dselmenu"))
      {
         // Blender's Select menu: Shift adds to the selection rather than replacing it.
         for (int id : sSelMenu)
            if (const Item* it = scene->FindItem(id))
            {
               ImGui::PushID(id);
               if (MenuParts::Item(ItemName(*it).c_str(), nullptr, Selected(id)))
               {
                  if (ImGui::GetIO().KeyShift)
                  {
                     if (Selected(id))
                        sSel.erase(std::find(sSel.begin(), sSel.end(), id));
                     sSel.push_back(id);
                  }
                  else
                     sSel = { id };
               }
               ImGui::PopID();
            }
         MenuParts::EndPopup();
      }
      if (MenuParts::BeginPopup("##v3dpivot"))
      {
         choose(PivotNames(), &sSet->pivot, "Pivot in 3D View");
         MenuParts::EndPopup();
      }
      if (MenuParts::BeginPopup("##v3dorient"))
      {
         choose(OrientationNames(), &sSet->orientation, "Orientation in 3D View");
         MenuParts::EndPopup();
      }
      if (MenuParts::BeginPopup("##v3daddmenu"))
      {
         DrawAddItems(scene);
         MenuParts::EndPopup();
      }
      if (MenuParts::TestOpen("##v3dcontext"))
         ImGui::OpenPopup("##v3dcontext");
      if (MenuParts::BeginPopup("##v3dcontext"))
      {
         // On an object: what to do with it. On empty space: add, select, view.
         const bool any = !sSel.empty();
         Item* one = sSel.size() == 1 ? scene->FindItem(sSel[0]) : nullptr;
         if (sMenuOnItem && any)
         {
            // One menu for objects: rows that need one object (or a group) are greyed, never dropped.
            if (MenuParts::Item(T("Rename"), "F2", false, one != nullptr)) StartRename(*one);
            if (MenuParts::Item(T("Copy"), Keymap::Text(Keymap::Act::Copy))) sCopiedItems = SelectedItems(scene);
            if (MenuParts::Item(T("Paste"), Keymap::Text(Keymap::Act::Paste), false, !sCopiedItems.empty())) PasteItems(scene);
            if (MenuParts::Item(T("Duplicate"), "Shift+D")) QueueDuplicate(true, false);
            if (MenuParts::Item(T("Duplicate Linked"), Keymap::Text(Keymap::Act::V3DuplicateLinked))) QueueDuplicate(true, true);
            if (MenuParts::Item(T("Hide"), "H")) HideSelected(scene);
            MenuParts::Separator();
            if (MenuParts::Item(T("Frame"), "F")) FrameItems(scene, false);
            bool grouped = false;
            for (int id : sSel)
               if (const Item* it = scene->FindItem(id); it != nullptr && it->group != 0)
                  grouped = true;
            if (MenuParts::Item(T("Group"), Keymap::Text(Keymap::Act::Group), false, sSel.size() > 1)) GroupSelected(scene, true);
            if (MenuParts::Item(T("Ungroup"), Keymap::Text(Keymap::Act::Ungroup), false, grouped)) GroupSelected(scene, false);
            if (MenuParts::SubMenu(T("Source"), one != nullptr)) // a disabled submenu never opens: one is set
            {
               if (MenuParts::Item(T("Go to node")))
                  if (GraphNode* gn = FindNodeByUid(one->uid))
                  {
                     gRequestSelectNodeIndex = gn->index;
                     gRequestFitViewNodeIndex = gn->index;
                     sGoToNode++;
                  }
               MenuParts::Separator();
               for (GraphNode* gn : SourceChoices(scene, *one))
                  if (MenuParts::Item((gn->typeName + " " + std::to_string(gn->index)).c_str(), nullptr, gn->uid == one->uid) && gn->uid != one->uid)
                     SetSource(scene, *one, gn->uid);
               MenuParts::EndMenu();
            }
            if (MenuParts::SubMenu(T("Object"), true))
            {
               DrawObjectItems(scene);
               MenuParts::EndMenu();
            }
            MenuParts::Separator();
            if (MenuParts::Item(T("Remove"), "X")) DeleteSelected(scene);
         }
         else
         {
            if (MenuParts::SubMenu(T("Add"), true))
            {
               DrawAddItems(scene);
               MenuParts::EndMenu();
            }
            if (MenuParts::SubMenu(T("Select"), true))
            {
               DrawSelectItems(scene);
               MenuParts::EndMenu();
            }
            MenuParts::Separator();
            if (MenuParts::Item(T("Frame all"), "Home")) FrameItems(scene, true);
            if (MenuParts::SubMenu(T("View"), true))
            {
               DrawViewItems(scene);
               MenuParts::EndMenu();
            }
         }
         MenuParts::EndPopup();
      }
   }

   ImVec2 SpawnSpot(Scene3DNode* scene)
   {
      GraphNode* self = SceneGraphNode();
      ImVec2 at = self != nullptr ? NodePos(*self) : ImVec2(0, 0);
      at.x -= tok::view3d_spawn_spot_x;
      at.y += tok::view3d_y_ratio * (float)scene->Items().size();
      return at;
   }

   // Lights and worlds can't be judged in Solid, so asking for one shows it.
   void ShowLighting()
   {
      if (sShading != Shading::Final)
         sShading = Shading::Final;
   }

   void AddPrimitiveNow(Scene3DNode* scene, int shapeIndex)
   {
      const auto& names = GeometryNode::ShapeNames();
      if (shapeIndex < 0 || shapeIndex >= (int)names.size())
         return;
      PushUndoCheckpoint("Add primitive to 3D View");
      const ImVec2 at = SpawnSpot(scene);
      GraphNode* gn = SpawnNode(names[(size_t)shapeIndex], "3D", at.x, at.y);
      if (gn == nullptr)
         return;
      Item& it = scene->AddItem(gn->uid);
      scene->Commit();
      sSel = { it.id };
   }

   // Add > Empty: an unwired Null 3D (wire a source into it later and it becomes that object).
   void AddEmptyNow(Scene3DNode* scene, int shape)
   {
      PushUndoCheckpoint("Add empty to 3D View");
      const ImVec2 at = SpawnSpot(scene);
      GraphNode* gn = SpawnNode("Null 3D", "3D", at.x, at.y);
      if (gn == nullptr)
         return;
      Item& it = scene->AddItem(gn->uid);
      it.emptyShape = shape;
      it.name = std::string("Empty ") + std::to_string(it.id);
      const int id = it.id;
      scene->Commit();
      sSel = { id };
   }

   // Add > Empty > Image: a picture on a plane facing the view, as Blender's image empty (a reference).
   void AddReferenceNow(Scene3DNode* scene)
   {
      PushUndoCheckpoint("Add image to 3D View");
      const ImVec2 at = SpawnSpot(scene);
      GraphNode* gn = SpawnNode("Image Source", "Source", at.x, at.y);
      if (gn == nullptr)
         return;
      const int index = gn->index;
      auto* img = dynamic_cast<ImageSourceNode*>(gn->node.get());
      if (img == nullptr || !img->LoadViaDialog())
      {
         RemoveNodeByIndex(index);
         return;
      }
      Item& it = scene->AddItem(gn->uid);
      it.render = false;   // a reference: seen in the view, left out of the picture (tick Render to keep it)
      const int id = it.id;
      scene->Commit();
      sSel = { id };
   }

   void AddCameraNow(Scene3DNode* scene)
   {
      PushUndoCheckpoint("Add camera to 3D View");
      const ImVec2 at = SpawnSpot(scene);
      GraphNode* gn = SpawnNode("Camera", "3D", at.x, at.y);
      if (gn == nullptr)
         return;
      auto* cam = dynamic_cast<CameraNode*>(gn->node.get());
      cam->fov = kFov;
      cam->farPlane = 1000.0f;
      Item& it = scene->AddItem(gn->uid);
      const int id = it.id;
      scene->AlignToView(it, OrbitView());
      if (scene->activeCamera == 0)
         scene->activeCamera = id;
      scene->Commit();
      sSel = { id };
      if (scene->activeCamera == id)
         EnterCamera();
      else
         sCameraView = false;
   }

   void AddLightNow(Scene3DNode* scene, int type)
   {
      PushUndoCheckpoint("Add light to 3D View");
      const ImVec2 at = SpawnSpot(scene);
      GraphNode* gn = SpawnNode("Light", "3D", at.x, at.y);
      if (gn == nullptr)
         return;
      dynamic_cast<LightNode*>(gn->node.get())->type = type;
      Item& placed = scene->AddItem(gn->uid);
      PlaceNew(placed);
      sSel = { placed.id };
      scene->Commit();
      ShowLighting();
   }

   void ChooseHdri(Scene3DNode* scene, bool pick)
   {
      GraphNode* world = scene->worldUid != 0 ? FindNodeByUid(scene->worldUid) : nullptr;
      if (world == nullptr || dynamic_cast<EnvironmentNode*>(world->node.get()) == nullptr)
      {
         world = nullptr;
         for (GraphNode& gn : gNodes)
            if (!pick && dynamic_cast<EnvironmentNode*>(gn.node.get()) != nullptr)
               world = &gn;
      }
      PushUndoCheckpoint("3D View world");
      const bool made = world == nullptr;
      if (made)
      {
         const ImVec2 at = SpawnSpot(scene);
         world = SpawnNode("HDRI", "3D", at.x, at.y);
      }
      if (world == nullptr)
         return;
      auto* env = dynamic_cast<EnvironmentNode*>(world->node.get());
      const int index = world->index;
      const uint64_t uid = world->uid;
      const bool ask = pick || !env->HasImage();
      if (ask && !env->LoadViaDialog())
      {
         if (made)
            RemoveNodeByIndex(index);
         return;
      }
      scene->worldUid = uid;
      scene->worldColorOn = false;
      scene->Commit();
      ShowLighting();
   }

   // A scene is a 3D View node, so it saves, renders and has an Output like the first one.
   void AddSceneNow(const std::string& text, const char* undo)
   {
      GraphNode* self = SceneGraphNode();
      const ImVec2 at = self != nullptr ? NodePos(*self) : ImVec2(0, 0);
      PushUndoCheckpoint(undo);
      GraphNode* made = SpawnNode("3D View", "3D", at.x, at.y + 360.0f);
      auto* fresh = made != nullptr ? dynamic_cast<Scene3DNode*>(made->node.get()) : nullptr;
      if (fresh == nullptr)
         return;
      fresh->SetSceneText(text);
      fresh->Items();
      fresh->panelOnly = true;
      fresh->Commit();
      made->hiddenFromCanvas = true;
      sSceneUid = made->uid;
      sSel.clear();
   }

   void ConvertScene(Scene3DNode* scene)
   {
      GraphNode* self = SceneGraphNode();
      if (self == nullptr)
         return;
      PushUndoCheckpoint("Convert scene to node");
      scene->panelOnly = false;
      scene->Commit();
      self->hiddenFromCanvas = false;
      gRequestSelectNodeIndex = self->index;
      gRequestFitViewNodeIndex = self->index;
   }

   void DeleteScene(Scene3DNode* scene)
   {
      PushUndoCheckpoint("Delete scene");
      std::vector<int> nodes;
      for (GraphNode& gn : gNodes)
         if (auto* out = dynamic_cast<OutputNode*>(gn.node.get()))
            if (scene->panelOnly && out->Input().GetSource() == scene)
               nodes.push_back(gn.index);
      if (const GraphNode* self = SceneGraphNode())
         nodes.push_back(self->index);
      sSceneUid = 0;
      sSel.clear();
      for (int index : nodes)
         RemoveNodeByIndex(index);
   }

   void RunPending(Scene3DNode* scene)
   {
      const Pending todo = sPending;
      sPending = Pending();
      if (todo.what == Pending::Camera)
         AddCameraNow(scene);
      else if (todo.what == Pending::Light)
         AddLightNow(scene, todo.lightType);
      else if (todo.what == Pending::Primitive)
         AddPrimitiveNow(scene, todo.primShape);
      else if (todo.what == Pending::Empty)
         AddEmptyNow(scene, todo.primShape);
      else if (todo.what == Pending::Picture)
         AddReferenceNow(scene);
      else if (todo.what == Pending::Hdri || todo.what == Pending::PickHdri)
         ChooseHdri(scene, todo.what == Pending::PickHdri);
      else if (todo.what == Pending::Scene)
         AddSceneNow("", "New scene in 3D View");
      else if (todo.what == Pending::DuplicateScene)
         AddSceneNow(scene->SceneText(), "Duplicate scene");
      else if (todo.what == Pending::PasteScene)
         AddSceneNow(sCopiedScene, "Paste scene");
      else if (todo.what == Pending::ConvertScene)
         ConvertScene(scene);
      else if (todo.what == Pending::DeleteScene)
         DeleteScene(scene);
      else if (todo.what == Pending::Sculpt)
         AddSculpt(scene, todo.item);
      else if (todo.what == Pending::EditMesh)
         AddEditMesh(scene, todo.item);
      else if (todo.what == Pending::Shade)
         ShadeSelected(scene, todo.shade);
      else if (todo.what == Pending::Bake)
         BakeSelected(scene, todo.shade);
      else if (todo.what == Pending::Duplicate)
         DuplicateSelected(scene, ImGui::GetIO().MousePos, todo.dupGrab, todo.dupLinked);
      else if (todo.what == Pending::Node)
         if (GraphNode* gn = FindNodeByUid(todo.uid))
            View3DAddNode(*gn);
   }

   // A card's Open in 3D View: the item whose chain holds the node, then its mode.
   struct OpenRequest
   {
      uint64_t uid = 0;
      int mode = 0; // 1 edit, 2 sculpt, 3 pose
   } sOpenReq;

   void RunOpenRequest(Scene3DNode* scene)
   {
      const OpenRequest req = sOpenReq;
      sOpenReq = {};
      GraphNode* target = FindNodeByUid(req.uid);
      if (target == nullptr)
         return;
      auto find = [&]() -> int
      {
         for (const Item& it : scene->Items())
         {
            GraphNode* gn = FindNodeByUid(it.uid);
            auto* top = gn != nullptr ? dynamic_cast<IGeometrySource*>(gn->node.get()) : nullptr;
            for (IGeometrySource* s = top; s != nullptr; s = s->PassthroughSource())
               if (dynamic_cast<INode*>(s) == target->node.get())
                  return it.id;
         }
         return -1;
      };
      int id = find();
      if (id < 0)
      {
         View3DAddNode(*target);
         id = find();
      }
      if (id < 0)
         return;
      sSel = { id };
      if (sEdit.on)
         ToggleEdit(scene);
      if (sSculpt.on)
         ToggleSculpt(scene);
      if (sPose.on)
         TogglePose(scene);
      if (req.mode == 1)
         ToggleEdit(scene);
      else if (req.mode == 2)
         ToggleSculpt(scene);
      else if (req.mode == 3)
         TogglePose(scene);
   }

   // Right-click the header strip: dock position and close, like the other docked panels.
   void DrawDockMenu(float top, float bottom)
   {
      const ImVec2 mn(ImGui::GetWindowPos().x, top), mx(mn.x + ImGui::GetWindowSize().x, bottom);
      if (MenuParts::RightPressed() && ImGui::IsMouseHoveringRect(mn, mx) && !ImGui::IsAnyItemHovered() &&
          ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
         ImGui::OpenPopup("##v3ddockmenu");
      if (MenuParts::TestOpen("##v3ddockmenu"))
         ImGui::OpenPopup("##v3ddockmenu");
      if (MenuParts::BeginPopup("##v3ddockmenu"))
      {
         if (MenuParts::SubMenu(T("Dock Position")))
         {
            DrawViewDockMenuItems(3);
            MenuParts::EndMenu();
         }
         MenuParts::Separator();
         if (MenuParts::Item(T("Close 3D View")))
            gView3DOpen = false;
         MenuParts::EndPopup();
      }
   }

   void DrawPanel()
   {
      FollowCanvasSelection();
      Scene3DNode* scene = FindScene();
      if (scene == nullptr)
      {
         // The first scene is there from the start, so the toolbar and settings always show.
         if (GraphNode* made = SpawnNode("3D View", "3D", 0.0f, 0.0f))
            if ((scene = dynamic_cast<Scene3DNode*>(made->node.get())) != nullptr)
            {
               scene->panelOnly = true;
               scene->Commit();
               made->hiddenFromCanvas = true;
               sSceneUid = made->uid;
            }
      }
      sSet = scene != nullptr ? &scene->settings : &sNoScene;
      if (scene == nullptr)
      {
         gView3DClaimedKeys = false;
         EmptyState::DrawInWindow(T("Nothing in the 3D View yet"), T("Right-click any 3D node and choose Add to 3D View."));
         return;
      }
      std::vector<int> live;
      for (int id : sSel)
         if (scene->FindItem(id) != nullptr)
            live.push_back(id);
      sSel.swap(live);
      if (sOpenReq.uid != 0)
         RunOpenRequest(scene);
      if (scene->FindItem(sPickItem) == nullptr)
         sPickItem = -1;
      if (sPickedUid != 0 && sPickItem >= 0)
      {
         Item* item = scene->FindItem(sPickItem);
         for (GraphNode* gn : SourceChoices(scene, *item))
            if (gn->uid == sPickedUid)
            {
               SetSource(scene, *item, gn->uid);
               sPickItem = -1;
               break;
            }
      }
      sPickedUid = 0;
      // Another scene (a new or opened patch): its item ids are its own, so the old selection and local view go.
      const GraphNode* sceneGn = SceneGraphNode();
      const uint64_t sceneUid = sceneGn != nullptr ? sceneGn->uid : 0;
      if (sceneUid != sLastScene)
      {
         sLastScene = sceneUid;
         sSel.clear();
         sLocal.clear();
      }
      sLocal.erase(std::remove_if(sLocal.begin(), sLocal.end(), [&](int id) { return scene->FindItem(id) == nullptr; }), sLocal.end());
      static Scene3DNode::Settings sSeen;
      std::memcpy(&sSeen, sSet, sizeof(sSeen));

      if (sBare && gView3DDock != 4)
         sBare = false;   // Fill left some other way (the chip, Ctrl+Shift+F)
      const float headTop = ImGui::GetCursorScreenPos().y;
      if (!sBare)
      {
         DrawHeader(scene);
         DrawDockMenu(headTop, ImGui::GetCursorScreenPos().y);
      }
      const ImVec2 avail = Ui::Avail();
      const float gapX = ImGui::GetStyle().ItemSpacing.x;
      const bool side = sSideOpen && !sBare;
      const float railW = sBare ? 0.0f : kIconW + tok::space_1 + gapX;
      const float viewH = std::max(tok::view3d_min, avail.y);
      const float sideBase = std::min(kSideW, avail.x * 0.5f);
      const float sideW = side ? sideBase : 0.0f;
      const float viewW = std::max(tok::view3d_view_w_min, avail.x - railW - sideW - (side ? gapX : 0.0f));
      if (!sBare)
      {
         DrawLeftRail(scene, viewH);
         ActionButton::RowNext();
      }
      DrawViewport(scene, ImVec2(viewW, viewH));
      if (side)
      {
         ActionButton::RowNext();
         DrawSide(scene, sideW);
      }
      DrawPopups(scene);
      if (std::memcmp(&sSeen, sSet, sizeof(sSeen)) != 0)
         scene->Commit();
      KeepGroupsTogether(scene);
      RunPending(scene);
   }
}

OutputNode* View3DEnsureOutput() { return EnsureOutputImpl(); }

// Self-test hooks for Edit Mode: switch it, and read what the running op shows.
void View3DTestEdit(bool on)
{
   if (Scene3DNode* scene = FindScene())
      if (sEdit.on != on)
         ToggleEdit(scene);
}

bool View3DEditProbe(std::string* readout, int* axis, bool* plane)
{
   *readout = sEdit.readout;
   *axis = sEdit.axis;
   *plane = sEdit.plane;
   return sEdit.op != 0;
}

// Self-test read-out of the layout, last frame. out: viewport min xy, max xy, Properties panel min xy, max xy,
// Properties panel drawn (1/0), Adjust Last card drawn (1/0).
bool View3DLayoutProbe(float out[10])
{
   const int last = ImGui::GetFrameCount() - 1;
   const float v[10] = { sViewMn.x, sViewMn.y, sViewMx.x, sViewMx.y, sLayoutProbe.sideMn.x, sLayoutProbe.sideMn.y,
                         sLayoutProbe.sideMx.x, sLayoutProbe.sideMx.y, sLayoutProbe.sideFrame >= last ? 1.0f : 0.0f,
                         sLayoutProbe.adjustFrame >= last ? 1.0f : 0.0f };
   std::copy(v, v + 10, out);
   return sNavProbe.frame >= 0;
}

// Self-test read-out of the view and of what the viewport last saw. out: az, el, dist, target xyz, right xyz, up xyz,
// viewport middle xy, scroll of the window holding it, hovered, active id, selected count, frame drawn.
bool View3DNavProbe(float out[18])
{
   if (sNavProbe.frame < 0)
      return false;
   float v[18] = { sAz, sEl, sDist, sTarget[0], sTarget[1], sTarget[2], sCam.right[0], sCam.right[1], sCam.right[2],
                   sCam.up[0], sCam.up[1], sCam.up[2], sNavProbe.mid.x, sNavProbe.mid.y, sNavProbe.scrollY,
                   sNavProbe.hovered ? 1.0f : 0.0f, (float)sNavProbe.active, (float)sSel.size() };
   std::copy(v, v + 18, out);
   return ImGui::GetFrameCount() - sNavProbe.frame <= 2;
}

// Menu-alive test (MenuAliveTests.cpp): open the right-click menu on the selection or on empty space, and a print of
// everything a menu item can change (scene, settings, selection, view, tool, modes, copy buffers, rename, requests).
// Undo depth is left out: an item that only pushes a checkpoint has not done anything.
void View3DTestOpenMenu(bool onItem)
{
   Scene3DNode* scene = FindScene();
   if (onItem && sSel.empty() && scene != nullptr && !scene->Items().empty())
      sSel = { scene->Items().front().id };
   sMenuOnItem = onItem;
   sOpenMenu = true;
   // Where a person right-clicked: the middle of the view (Move to Mouse reads it).
   sViewMouse = ImVec2((sViewMn.x + sViewMx.x) * 0.5f, (sViewMn.y + sViewMx.y) * 0.5f);
}

void View3DTestPose()
{
   Scene3DNode* scene = FindScene();
   if (scene == nullptr || scene->Items().empty())
      return;
   Item& it = scene->Items().front();
   const float pos[3] = { 1.0f, 0.5f, -0.75f }, rot[3] = { 20.0f, 35.0f, 10.0f }, sc[3] = { 1.5f, 1.25f, 0.8f };
   std::copy(pos, pos + 3, it.pos);
   std::copy(rot, rot + 3, it.rot);
   std::copy(sc, sc + 3, it.scale);
   // Items 0 and 1 (when there) are grouped; item 2 shows item 0's node, so Select Linked has a duplicate to add.
   if (scene->Items().size() >= 3)
   {
      scene->Items()[0].group = scene->Items()[1].group = 7001;
      scene->Items()[2].uid = scene->Items()[0].uid;
      scene->Items()[1].pos[0] = -1.5f;
      scene->Items()[2].pos[0] = 2.5f;
   }
   // The cursor before the commit, so the patch holds it from the first frame (a later write reads as drift).
   const float cur[3] = { -0.6f, 0.3f, 0.45f };
   std::copy(cur, cur + 3, sSet->cursor);
   scene->Commit();
   // The same start for every click: first item selected, the view off to one side, no mode, no glide.
   sSel = { it.id };
   sLocal.clear();
   sGlide.on = false;
   sCameraView = false;
   sOrtho = false;
   sAz = 0.4f;
   sEl = 0.3f;
   sDist = 25.0f;
   sTarget[0] = 6.0f, sTarget[1] = 2.0f, sTarget[2] = -4.0f;
   sRoll = 0.0f;
   sPose = {};
   sEdit.on = false;
   sSculpt.on = false;
   ImGui::SetClipboardText("");   // a copy shows as a change even when an earlier click copied the same text
}

std::string View3DTestFingerprint()
{
   std::string f;
   char b[512];
   if (Scene3DNode* scene = FindScene())
   {
      f += scene->SceneText();   // kept current by every Commit
   }
   for (int id : sSel)
      f += " sel" + std::to_string(id);
   for (int id : sLocal)
      f += " loc" + std::to_string(id);
   snprintf(b, sizeof b, " sh%d cv%d gr%d or%d tab%d side%d tool%d selm%d ov%d az%.4f el%.4f d%.4f t%.4f,%.4f,%.4f roll%.3f view%d "
                         "pend%d ren%d copy%zu copyscene%zu buf%zu nodes%zu req%d,%d edit%d pose%d,%d sculpt%d rulers%zu lock%d,%d",
            (int)sShading, sCameraView, sGrid, sOrtho, sTab, sSideOpen, sTool, sSelMode, sOverlays, sAz, sEl, sDist,
            sTarget[0], sTarget[1], sTarget[2], sRoll, sViewName, (int)sPending.what, sRename, sCopiedItems.size(),
            sCopiedScene.size(), sBuffer.size(), gNodes.size(), gRequestSelectNodeIndex, gRequestFitViewNodeIndex,
            sEdit.on ? 1 : 0, sPose.on ? 1 : 0, sPose.paint ? 1 : 0, sSculpt.on ? 1 : 0, sRulers.size(), sLockCam ? 1 : 0,
            sLockActive ? 1 : 0);
   f += b;
   f += " go" + std::to_string(sGoToNode);
   snprintf(b, sizeof b, " cur%.4f,%.4f,%.4f", sSet->cursor[0], sSet->cursor[1], sSet->cursor[2]);
   f += b;
   if (const char* clip = ImGui::GetClipboardText())
      f += std::string(" clip:") + clip;
   return f;
}

void View3DAddCamera()
{
   if (Scene3DNode* scene = FindScene())
      AddCameraNow(scene);
}

// For the screenshot tool: which tab shows, and whether through the camera.
void View3DShotState(int state)
{
   // Ones: the side tab. Tens: 1 looks through the camera. Hundreds: 1 Solid with X-ray, 2 Solid with the wire overlay.
   // Thousands: the right-click menu, 1 on an item, 2 on empty space.
   sTab = state % 10;
   if (state / 1000 != 0)
   {
      sMenuOnItem = state / 1000 == 1;
      sOpenMenu = true;
   }
   sCameraView = (state / 10) % 10 == 1;
   const int look = state / 100;
   sShading = look == 0 ? Shading::Final : Shading::Solid;
   sSideOpen = true;
   if (Scene3DNode* scene = FindScene())
   {
      scene->settings.xray = look == 1;
      scene->settings.wireOver = look == 2;
      scene->settings.thirds = sCameraView;
      if (const Item* cam = scene->FindItem(scene->activeCamera))
         sSel = { cam->id };
   }
}

#ifdef IMGUI_ENABLE_TEST_ENGINE
// UI audit: one side tab, with the item it needs picked (an object for Object and Material, a light for Light).
bool View3DAuditState(int tab)
{
   Scene3DNode* scene = FindScene();
   if (scene == nullptr)
      return false;
   if (sEdit.on)
      ToggleEdit(scene);   // a layout-gate overlay state before this one left Edit Mode on
   const Kind want = tab == 3 || tab == kMaterialTab ? Kind::Geometry : tab == 4 ? Kind::Light : Kind::Missing;
   sSel.clear();
   if (want != Kind::Missing)
      for (Item& it : scene->Items())
         if (scene->ItemKind(it) == want)
         {
            sSel = { it.id };
            if (tab == kMaterialTab && MaterialOf(it) == nullptr)
               AddMaterial(scene, it);
            break;
         }
   sTab = tab;
   sSideOpen = true;
   sShading = Shading::Solid;
   return want == Kind::Missing || !sSel.empty();
}

// Layout gate (tools/ui-audit/layout_gate.py): the 3D View with an overlay up, on the Scene tab. 0: Object Mode just
// after a move of the first object (the Adjust Last card shows); 1: the same move, then Edit Mode on that object (its
// Points / Edges / Faces bar shows, and a card left over from the move would sit on it).
bool View3DAuditOverlay(int k)
{
   Scene3DNode* scene = FindScene();
   if (scene == nullptr)
      return false;
   if (sEdit.on)
      ToggleEdit(scene);
   sSel.clear();
   for (Item& it : scene->Items())
      if (scene->ItemKind(it) == Kind::Geometry)
      {
         sSel = { it.id };
         break;
      }
   sTab = kSceneTab;
   sSideOpen = true;
   sShading = Shading::Solid;
   if (sSel.empty())
      return false;
   BeginOp('g', scene, ImVec2(0, 0));
   if (sOp.mode == 0)
      return false;
   sOp.fixed = true;
   sOp.fMove[0] = 0.5f;
   ApplyOp(scene, ImVec2(0, 0));
   ConfirmOp(scene);
   if (k == 1)
      ToggleEdit(scene);
   return true;
}

// Journeys (internal/plans/ui-system/journey-tests.md): "3d cube" adds a one-segment Cube node to a fresh scene and selects it;
// queries read the selected item: "obj.x" / "obj.y" / "obj.z", "obj.count", "edit.on", "mesh.points".
bool View3DJourneySetup(const std::string& line, std::string* err)
{
   std::istringstream in(line);
   std::string tag, cmd;
   in >> tag >> cmd;
   if (cmd == "cube")
   {
      GraphNode* gn = SpawnNode("Cube", "3D", 40.0f, 40.0f);
      if (gn == nullptr)
         return *err = "no Cube node", false;
      // One segment per side, Blender's default cube (8 vertices), so the journey's counts match the reference.
      if (auto* geo = dynamic_cast<GeometryNode*>(gn->node.get()))
         geo->detail = 8;
      View3DAddNode(*gn);
      Scene3DNode* scene = FindScene();
      if (scene == nullptr || scene->Items().empty())
         return *err = "no scene", false;
      sSel = { scene->Items().back().id };
      sTool = 0;
      gView3DOpen = true;
      return true;
   }
   return *err = "unknown 3d setup " + cmd, false;
}

std::string View3DJourneyQuery(const std::string& q)
{
   Scene3DNode* scene = FindScene();
   if (scene == nullptr)
      return "no scene";
   if (q == "obj.count")
      return std::to_string(scene->Items().size());
   if (q == "edit.on")
      return sEdit.on ? "1" : "0";
   const Item* it = sSel.empty() ? nullptr : scene->FindItem(sSel.front());
   if (it == nullptr)
      return "none";
   if (q == "mesh.points")
   {
      // Distinct corner positions of the edited mesh, the count Blender reports as vertices.
      Mat4 world;
      EditMeshNode* node = EditOf(*it, world);
      if (node == nullptr)
         return "no edit mesh";
      std::set<std::tuple<long, long, long>> pts;
      for (const Vertex& v : node->GetMesh().vertices)
         pts.insert({ std::lround(v.px * tok::view3d_view3_d_journey_query_ratio), std::lround(v.py * tok::view3d_view3_d_journey_query_ratio), std::lround(v.pz * 1000.0f) });
      return std::to_string(pts.size());
   }
   char b[32];
   const int axis = q == "obj.x" ? 0 : q == "obj.y" ? 1 : q == "obj.z" ? 2 : -1;
   if (axis < 0)
      return "unknown query " + q;
   std::snprintf(b, sizeof b, "%s", UiFmt::F3(it->pos[axis]).c);
   return b;
}
#endif

void View3DAddLight(int type)
{
   if (Scene3DNode* scene = FindScene())
      AddLightNow(scene, type);
}

void View3DOpenNode(const GraphNode& gn, int mode)
{
   sOpenReq = { gn.uid, mode };
   gView3DOpen = true;
}

bool View3DCanAdd(const GraphNode& gn)
{
   if (dynamic_cast<Scene3DNode*>(gn.node.get()) != nullptr)
      return false;
   return Scene3DNode::KindOf(gn.node.get()) != Scene3DNode::Kind::Missing ||
          dynamic_cast<Render3DNode*>(gn.node.get()) != nullptr ||
          dynamic_cast<EnvironmentNode*>(gn.node.get()) != nullptr;
}

namespace
{
   uint64_t UidOf(const INode* node)
   {
      for (const GraphNode& gn : gNodes)
         if (gn.node.get() == node)
            return gn.uid;
      return 0;
   }

   Scene3DNode* EnsureScene(const GraphNode& near)
   {
      if (Scene3DNode* s = FindScene())
         return s;
      const ImVec2 at = NodePos(near);
      GraphNode* made = SpawnNode("3D View", "3D", at.x + 340.0f, at.y);
      auto* scene = made != nullptr ? dynamic_cast<Scene3DNode*>(made->node.get()) : nullptr;
      if (scene != nullptr)
      {
         scene->panelOnly = true;
         scene->Commit();
         made->hiddenFromCanvas = true;
      }
      return scene;
   }
}

void View3DSetWorld(GraphNode& gn)
{
   const uint64_t uid = gn.uid;
   PushUndoCheckpoint("3D View world");
   Scene3DNode* scene = EnsureScene(gn);
   if (scene == nullptr)
      return;
   scene->worldUid = uid;
   scene->Commit();
   gView3DOpen = true;
}

// The Material tab's two actions, for the self-test.
GraphNode* View3DMaterialOf(Scene3DNode* scene, int itemId)
{
   const Scene3DNode::Item* item = scene->FindItem(itemId);
   return item != nullptr ? MaterialOf(*item) : nullptr;
}

unsigned int View3DPreviewBall(MaterialNode* mat) { return PreviewBallTexture(mat); }
void View3DAddMaterial(Scene3DNode* scene, int itemId)
{
   if (Scene3DNode::Item* item = scene->FindItem(itemId))
      AddMaterial(scene, *item);
}

void View3DAddNode(GraphNode& gn)
{
   if (dynamic_cast<EnvironmentNode*>(gn.node.get()) != nullptr)
   {
      View3DSetWorld(gn);
      return;
   }
   // SpawnNode can move gNodes, so read what's needed from gn first.
   INode* node = gn.node.get();
   const uint64_t uid = gn.uid;
   PushUndoCheckpoint("Add to 3D View");
   Scene3DNode* scene = EnsureScene(gn);
   if (scene == nullptr)
      return;
   gView3DOpen = true;

   auto addCamera = [&](uint64_t cam)
   {
      Item& it = scene->AddItem(cam);
      if (scene->activeCamera == 0)
      {
         scene->activeCamera = it.id;
         scene->Commit();
      }
   };

   auto* render = dynamic_cast<Render3DNode*>(node);
   if (render == nullptr)
   {
      if (Scene3DNode::KindOf(node) == Scene3DNode::Kind::Camera)
         addCamera(uid);
      else
         sSel = { scene->AddItem(uid).id };
      return;
   }

   // A whole Render 3D comes in as a set: its lights light only what it brought,
   // so two look-developed nodes keep their own lighting side by side.
   std::vector<uint64_t> oldLights, newLights;
   for (const Item& it : scene->Items())
      if (scene->ItemKind(it) == Scene3DNode::Kind::Light)
         oldLights.push_back(it.uid);
   for (LightNode* light : render->lights)
      if (light != nullptr)
         if (const uint64_t lightUid = UidOf(light))
            newLights.push_back(lightUid);
   for (Item& it : scene->Items())
      if (scene->ItemKind(it) == Scene3DNode::Kind::Geometry)
         it.unlit.insert(it.unlit.end(), newLights.begin(), newLights.end());
   for (IGeometrySource* source : render->geometry)
   {
      const uint64_t sourceUid = UidOf(dynamic_cast<INode*>(source));
      if (sourceUid == 0)
         continue;
      Item& it = scene->AddItem(sourceUid);
      it.unlit = oldLights;
   }
   for (uint64_t lightUid : newLights)
      scene->AddItem(lightUid);
   if (render->camera != nullptr)
      if (const uint64_t camUid = UidOf(render->camera))
         addCamera(camUid);
   if (const uint64_t envUid = UidOf(render->envInput.Resolved()))
      scene->worldUid = envUid;
   scene->Commit();
}

void DrawView3DDocked(const char* id, const ImVec2& size)
{
   gView3DClaimedKeys = false;
   DrawViewDocked(id, size, gView3DDock, gView3DHeight, gView3DWidth, "##view3dgrip", "##view3dcontent", gView3DRectMin,
                  gView3DRectMax, [] { DrawPanel(); });
}

} // namespace app

#include "app/panels/View3DActions.inl"
