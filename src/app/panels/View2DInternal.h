#pragma once
// The 2D View's shared state and helpers: what was View2DPanel.cpp's anonymous namespace.
// Types, variables and templates live here; function bodies live in the View2D*.cpp area files.

#include "ColorSpace.h"
#include <ctime>
#include <filesystem>
#include "app/AppCommon.h"
#include "app/ui/design/ColourMath.h"
#include "app/graph/NodeParams.h"
#include "app/ui/design/components/ColourChip.h"
#include "app/ui/design/components/Thumb.h"
#include "app/ui/design/components/ListRow.h"
#include <limits>
#include "app/ui/design/UiInteract.h"
#include "app/ui/design/Keymap.h"
#include "app/ui/design/components/Tip.h"
#include "app/AppShared.h"
#include "core/Notices.h"
#include "core/ml/AiSelect.h"
#include "app/frame/CanvasLink.h"
#include "ImageCable.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/UiDensity.h"
#include "app/ui/design/components/ActionButton.h"
#include "app/ui/design/components/PanelKit.h"
#include "app/ui/design/UiType.h"
#include "app/ui/design/components/CheckBox.h"
#include "app/ui/design/components/EmptyState.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/ui/design/components/FormParts.h"
#include "app/ui/design/components/CurveGraph.h"
#include "app/ui/design/components/MenuParts.h"
#include "app/ui/design/components/Divider.h"
#include "app/ui/design/components/PanelFrame.h"
#include "app/ui/design/components/ReorderDrag.h"
#include "app/ui/design/components/SectionCard.h"
#include "app/ui/design/components/SettingsWindow.h"
#include "core/BlendModes.h"
#include "core/Base64.h"
#include "core/BrushEngine.h"
#include "nodes/AudioColorRampNode.h"
#include "nodes/DrawNode.h"
#include "nodes/FeedbackNodes.h"
#include "nodes/FluidNode.h"
#include "nodes/OpticalFlowNode.h"
#include "nodes/TimeMachineNode.h"
#include "nodes/Geometry3DNodes.h"
#include "nodes/Scene3DNode.h"
#include "nodes/SceneNodes.h"
#include "nodes/ImageSourceNode.h"
#include "nodes/OutputNode.h"
#include "nodes/PredictiveColoringNode.h"
#include "nodes/Scene2DNode.h"
#include "nodes/ArtHistory.h"
#include "nodes/SketchNode.h"
#include "nodes/TextNode.h"
#include "nodes/FilterNode.h"
#include "nodes/ModelSourceNode.h"
#include "nodes/VideoSourceNode.h"
#include "audio/MediaExtensions.h"
#include "platform/Platform.h"
#include "stb_image.h"
#include "stb_image_write.h"
#include <algorithm>
#include <chrono>
#include <optional>
#include <thread>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <fstream>
#include <string>
#include <vector>
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/UiScope.h"

namespace app
{
bool Is3DNode(INode* n);
bool ImportSvgInto(Scene2DNode* doc, const std::string& path);
bool AddUserFont(const std::string& path, std::string& family);



using I18n::L;
using I18n::T;
extern bool gView2DOpen;
extern float gView2DHeight;
extern int gView2DDock;
extern float gView2DWidth;
extern int gView2DDockBack;
extern bool gView2DClaimedKeys;
extern int gView2DMenuEdit;
extern std::string gView2DTools;
extern std::string gView2DSwatches;
extern ImVec2 gView2DRectMin, gView2DRectMax;

namespace v2d
{
using Layer = Scene2DNode::Layer;
using Kind = Scene2DNode::Kind;
bool OpenLayeredFile(const std::string& path, ImVec2 at);   // PSD or ORA as a new document
void ExportLayered(Scene2DNode* doc, const char* ext);
void ExportLayerMenu(Scene2DNode* doc, int id);
bool ContentRect(Scene2DNode* doc, const Layer& l, float r[4]);
void ContentCorners(Scene2DNode* doc, const Layer& l, float c[8]);
void PhotoMenus(Scene2DNode* doc);   // Edit / Image / Layer / Filter / View in the canvas menu
void LayerMenu(Scene2DNode* doc, Layer* l);   // one menu for a layer: canvas and Layers row
void AskDialog(Scene2DNode* doc);
void OpenTransformSelection();
void ExportSubMenu(Scene2DNode* doc);
std::string DocLabel(const GraphNode* gn);
void PlaceEmbedded(Scene2DNode* doc);
void QuickExportPng();
void RecordTransform(int kind, float deg, bool vertical);
void ToggleQuickMask(Scene2DNode* doc);
constexpr float kSideW = UiDensity::kInspectorW + tok::control_h + tok::space_3;   // tab rail + one compact strip
constexpr float kIconW = tok::control_h;   // icon chips are square, one panel chip
inline float SideChip() { return PanelKit::Chip(); }   // the side panel's chips: one control tall at its density
constexpr float kRowH = tok::row_h;   // one layer row
inline float sChip = PanelKit::Chip();        // chip size for the panel being drawn
inline float sRowH = PanelKit::Chip();        // height of text chips and bar rows in the part being drawn
float CompactRowH();
struct CompactBar
   {
      CompactBar()
      {
         sRowH = sChip = CompactRowH();
         Ui::PushFramePad(ImVec2(tok::space_2, PanelKit::FramePadY()));
      }
      ~CompactBar()
      {
         ImGui::PopStyleVar();
         sRowH = sChip = PanelKit::Chip();
      }
   };
constexpr float kRuler = tok::view2d_ruler;
constexpr float kHandle = 7.0f;
constexpr float kSnapPx = tok::hit_snap;
constexpr float kPi = 3.14159265f;
constexpr const char* kUndo = "Edit in 2D View";
// Overlay colours are an image editor's, not the app's: they are read against the picture.
constexpr unsigned kPasteboard = 0x282828, kOutline = 0x2D8CFF, kSmart = 0xFF2DB4, kGuide = 0x00D2E6, kGrid = 0x808080, kRemoveInk = 0xFF283C;
enum Tool { kMove = 0, kCrop, kHand, kZoom, kBrush, kEraser, kFill, kPick, kMarquee, kLasso, kWand, kPen, kNode, kShape, kText,
               kGradient, kClone, kHeal, kBlur, kSharpen, kDodge, kBurn, kSponge, kMedian, kUndoBrush, kColourReplace, kMixer,
               kBgErase, kFloodErase, kSelBrush, kObjectSel, kRedEye, kBlemish, kPatch, kInpaint, kMeshWarp, kPerspective, kStylePick,
               kMeasure, kCAMove, kPatternStamp, kToolCount };
inline int sTool = kMove;
bool RetouchTool(int t);
bool BrushTool(int t);
[[maybe_unused]] bool PaintTool(int t);
bool PixelTool(int t);
// Paint tools. The brush and the eraser keep their own settings.
inline BrushEngine::Brush sBrush, sEraser;
// The brush's numbers are params of the open document, after Drive A..D and before the layer slots.
constexpr int kBrushSizeParam = 4, kBrushOpacityParam = 5, kBrushFlowParam = 6, kBrushHueParam = 7;
const char* AdjFmt(int t);
inline float sBrushHue = 0.0f;   // degrees, turns the colour each stroke starts with (sound as a paint input)
void HueTurn(float c[3], float degrees);
inline int sBrushPreset = -1, sEraserPreset = -1;
inline bool sBrushInit = false;
inline float sFg[3] = { 0.0f, 0.0f, 0.0f }, sBg[3] = { 1.0f, 1.0f, 1.0f };
void NoteColourUsed(const float* c);   // the recent-colours row, below
inline int sFillKind = 1;              // gradient: 1 linear, 2 radial, 3 angle, 4 reflected, 5 diamond
inline float sGradOpacity = 1.0f;
inline int sPickSize = 1;              // eyedropper: N of the N by N average (1 = point), one of kPickSizes
const int kPickSizes[7] = { 1, 3, 5, 11, 31, 51, 101 };
inline bool sPickLayer = false;        // eyedropper reads the active paint layer alone
inline bool sCloneAligned = true;      // clone / heal: the offset holds across strokes
inline bool sCloneAll = false;         // clone / heal: copy from the whole picture
inline bool sGradReverse = false;      // gradient runs background to foreground
inline double sCloneAsk = -10.0;       // clone stamp pressed without a source: a canvas note says how to set one
inline std::string sExportNote;         // after a PSD export: what Photoshop gets as pixels or not at all
inline double sExportNoteT = -10.0;
inline double sGroupPickAsk = -10.0;   // eraser/retouch on an empty/locked group: a canvas note says "Pick a layer"
struct GroupStrokePt { float x = 0.0f, y = 0.0f, p = 1.0f; };
inline std::vector<int> sGroupStrokeIds;
inline std::vector<GroupStrokePt> sGroupStrokePts;
inline BrushEngine::Brush sGroupStrokeBrush;
inline bool sMeshNearest = false;      // mesh warp: nearest-neighbour resampling (off: bilinear)
inline bool sObjSoft = false;          // object selection: feathered edge
inline bool sObjSoftPending = false;   // the waiting AI selection is feathered when it lands
inline bool sRadiusAbs = true;         // shape radius in px (off: % of the short side)
inline bool sPatchSrc = false, sPatchClear = false;   // patch: selection is source; transparent
inline bool sPatchCa = false;          // patch: content-aware (the content-aware move's blend, not the heal)
// Content-aware move: extend keeps the original; structure 1..7, colour 0..10; Transform On Drop holds the drop
// for a scale and turn with a live preview (coarse first, then exact), Enter applies and Esc cancels.
inline bool sCamExtend = false, sCamAll = false, sCamTransform = false;
inline float sCamStructure = 4.0f, sCamColor = 0.0f;
inline struct CamPending
   {
      Scene2DNode* doc = nullptr;
      Scene2DNode::CamParams p;
      Scene2DNode::CamParams shown;   // the params the preview shows
      bool haveShown = false;
      bool exact = false;       // the preview is the full-size solve
      double changedAt = 0.0;
      unsigned tex = 0;
      int tw = 0, th = 0;
      float r[4] = { 0, 0, 0, 0 };
   } sCam;
inline int sStyleParts = Scene2DNode::kStAll;   // style picker: which parts travel
inline int sGradExtend = 0;            // past the ends: 0 pad, 1 repeat, 2 reflect
inline bool sGradDither = true;        // breaks up 8-bit banding
inline int sGradMethod = 0;            // 0 straight ramp, 1 Smooth (Photoshop's measured curves)
inline bool sCropDarken = true, sCropReveal = true;   // crop: dim outside the box; show it at all
inline bool sSelBrushSub = false;      // selection brush: takes away (Alt flips it)
inline bool sSelBrushSoft = true;      // selection brush: soft edges (off: hard)
inline bool sSelBrushEdges = true;     // selection brush: Quick Select, each dab grows to the picture's edges
inline bool sSelBrushEnhance = false;  // Quick Select's Enhance Edge: each stroke's edge refined to the picture
inline ImVec2 sQuickLast(0.0f, 0.0f);  // where the last Quick Select dab landed (document px)
// Remove tool (the J brush): strokes wait here until they are applied, each with its own brush size.
inline std::vector<Scene2DNode::RemoveStroke> sRemoveQueue;
inline bool sRemoveEach = true;        // apply after each stroke (off: strokes wait for Apply or Enter)
inline bool sRemoveNewLayer = false;   // write the fill to a new layer above the active one
inline bool sRemoveAi = true;          // MI-GAN fill when the opt-in Inpaint pack is installed (the pack is the opt-in)
inline int sTolerance = 32;  // ui-audit-ok: unit (colour tolerance default (0-255))
inline bool sContiguous = true, sAllLayers = false;
inline bool sFillPattern = false;   // the bucket fills with the chosen pattern (Photoshop's Fill: Pattern)
inline int sImageFormat = 0, sVideoFormat = 0;   // the Render tab's default file types
inline bool sSurfacePaint = true;      // brush / eraser / eyedropper work on a 3D object's surface
inline bool sSurfaceStroke = false;    // the stroke now running paints a surface
inline int sSkinSide = 2;              // 0..3: 512 .. 4096 px, for the next new skin
inline bool sEditMask = false;         // the brush paints the active layer's pixel mask
inline bool sEditFxMask = false;       // the brush paints the active layer's filter mask (its effect stack's mask)
inline float sFxMaskBlur = 8.0f;       // px: Blur on the filter mask (Gaussian sigma)
inline int sMaskView = 0;              // Mask view (backslash): the layer whose pixel mask shows as a red overlay, 0 = off
// Backslash: the active layer's pixel mask as a red overlay, and back. Without a mask it does nothing.
void ToggleMaskView(Scene2DNode* doc);
// The view ends when its layer stops being the active one or loses its mask. Returns the layer still viewed.
int MaskViewLayer(Scene2DNode* doc);
inline int sMarqueeShape = 0;          // 0 rectangle, 1 ellipse
inline int sMarqueeRatio = 0;          // 0 free, 1 1:1, 2 4:3, 3 16:9, 4 fixed size
inline float sMarqueeFixed[2] = { 256.0f, 256.0f };
inline int sCropRatio = 0;             // 0 free, 1 original, 2 1:1, 3 4:3, 4 3:2, 5 16:9, 6 9:16
inline bool sCropThirds = true;
inline int sLassoKind = 0;             // 0 freehand, 1 polygon
inline float sFeather = 0.0f;
inline float sSelModPx = tok::view2d_sel_mod_px;         // Expand / Contract / Smooth / Border, document px
// Select and Mask / Color Range (ai-tools.md 1.5-1.6): one live dialog at a time, previewing on the canvas.
inline int sLiveDlg = 0;                                  // 0 none, 1 Select and Mask, 2 Color Range, 3 Depth
inline int sLiveFrame = 0;                                // the last frame its bar drew (a tool change cancels it)
inline SelectMaths::RefineParams sRefine;
inline bool sRefineDecon = false;
inline float sRefineDeconAmt = 1.0f;
inline int sRefineOut = 0;                                // 0 selection, 1 layer mask, 2 new layer with mask
inline bool sRefineBrush = false;                         // canvas drags paint the Refine Edge Brush
inline float sRefineBrushSize = params::view2d::refine_brush_def;
inline int sRefineMask = 0;                               // the layer whose mask Select and Mask refines (no selection)
inline ImVec2 sRefineLast;
inline SelectMaths::RangeParams sRange;
inline bool sRangeInvert = false;
inline std::vector<SelectMaths::Sample> sRangeSamples;
inline float sReplaceHue = 0.0f, sReplaceSat = 0.0f, sReplaceLight = 0.0f;   // Replace Color, off the Color Range window
inline float sDepthNear = 1.0f, sDepthFar = 0.5f, sDepthSoft = 0.1f;   // Depth Select, 0 far .. 1 near
inline bool sDepthInvert = false;
inline float sFocusRange = 0.5f, sFocusNoise = 0.1f;   // Focus Area, 0..1
inline bool sFocusInvert = false;
inline int sDepthState = 0;                               // LiveDepthPoll: 1 ready, 0 analysing, -1 no model
inline int sSelOp = 0;                 // Scene2DNode::SelOp
inline std::vector<float> sPoly;       // polygon lasso points so far, document px
inline int sPolyOp = 0;
inline bool sHaveLast = false;         // where the last stroke ended (Shift-click draws a line from it)
inline ImVec2 sLastPaint(0.0f, 0.0f);
inline uint64_t sDocUid = 0;
inline std::vector<int> sSel;          // layer ids, in click order
inline int sTab = 0;                   // 0 Layers, 1 Layer, 2 Transform, 3 Document, 4 Output
inline bool sSideOpen = true;
// While the UI audit holds a state, moving decorations (marching ants, caret blink) read a fixed clock so the
// golden shots are the same every run.
inline bool sAuditFrozen = false;
double AnimNow();
inline bool sAutoSelect = true;
inline bool sDirty = false;            // a widget changed the model this frame
inline float sZoom = 1.0f;
// Deep zoom to single pixels (Affinity goes past 18000%): 256x, sampled nearest from 2x, a pixel grid from 8x.
constexpr float kZoomMax = 256.0f;
inline ImVec2 sPan(0.0f, 0.0f);        // the document centre's offset from the view centre, screen px
inline float sViewAngle = 0.0f;        // the view turned about the document centre, radians, clockwise on screen
inline bool sNeedFit = true;
inline uint64_t sFitFor = 0;
inline int sFitW = 0, sFitH = 0;
inline ImVec2 sViewMn, sViewMx;        // the picture area (inside the rulers)
inline ImVec2 sMouseDoc(0.0f, 0.0f);
inline bool sMouseIn = false;
inline int sRename = 0;
inline char sRenameBuf[128] = {};
// Snap lines found by the last move, drawn while the drag lasts.
inline std::vector<float> sSnapX, sSnapY;
inline struct Op
   {
      int kind = 0;               // 1 move, 2 scale, 3 rotate, 4 pan, 5 crop box, 6 guide, 7 paint, 8 gradient, 9 marquee, 10 lasso, 11 pick, 31 outline
      bool snapOk = false;        // 7: Shape Snap may take this stroke (its points go in `path`)
      int snapStage = 0;          // 7: 0 drawing, 1 snapped, 2 snapped exact, -1 nothing it looks like
      float still = 0.0f;         // 7: seconds the pen has held still
      ImVec2 docStart;
      int selOp = 0;
      std::vector<float> path;    // freehand lasso, document px
      ImVec2 start;
      std::vector<Layer> before;
      Layer l0;
      float hx = 0, hy = 0;       // the dragged handle, as a box fraction
      int warpHandle = -1;        // kind 18: the handle (0..7) pulled; corners distort or perspective, edges skew
      bool perspective = false;
      int warpStyle = 0;          // 18: 0 as the handle says, 1 a corner slides along one edge (skew), 2 an edge moves freely (distort)
      bool fromCentre = false;
      int guideAxis = 0;          // 0 vertical (x), 1 horizontal (y)
      int guideIndex = -1;
      float crop0[4] = { 0, 0, 0, 0 };
      int cropHandle = -1;        // 0..7 handle, 8 inside
      ImVec2 pan0;
      bool made = false;          // the shape tool has added its item
      int gizmoAxis = -1;         // 16: the 3D gizmo part held (0..2 axes, 3 centre)
      float g0[4] = { 0, 0, 0, 0 };   // 20/21: the group box at the start, x0 y0 x1 y1
      size_t undo0 = (size_t)-1;      // the undo depth before this drag's step, so Esc can drop it
      float cropWas[4] = { 0, 0, 0, 0 };   // 5: the crop box before the drag
      ImVec2 quadWas[4];              // 5: the Perspective Crop quad before the drag
      float zoom0 = 1.0f;             // 19: the zoom as the drag began
      bool zoomByMiddle = false;      // 19: began as Ctrl + middle drag (held by the middle button, up or right zooms in)
      float angle0 = 0.0f;            // 22: the view angle as the turn began
   } sOp;
// The 3D gizmo on a 3D layer: 0 move, 1 rotate, 2 scale (W / E / R, like the 3D View).
inline int sGizmoMode = 0;
inline int sGizmoHot = -1;
inline bool sCropOn = false;
inline int sImageW = 0, sImageH = 0;   // Document tab's Image size fields (namespace scope: the audit sets them)
inline float sImageDpi = 0.0f;         // its resolution field
inline bool sImagePrint = false;       // Keep print size: a new resolution resamples
inline int sImageResample = 0;         // 0 smooth, 1 nearest neighbour, 2 preserve details
inline uint64_t sSizeFor = 0;           // the document and size those fields were last synced to
inline int sSizeSeenW = 0, sSizeSeenH = 0;
inline float sCrop[4] = { 0, 0, 0, 0 };   // x0 y0 x1 y1, document px, before the box's turn
inline float sCropAngle = 0.0f;           // the box's turn about its centre, degrees clockwise on screen (Straighten)
inline bool sCropStraighten = false;      // the next crop drag draws a line to level, not a box
const int kCropStraightenDrag = -2;   // sOp.cropHandle while that line is drawn
inline Scene2DNode::ArtOptions sArt;      // History Brush: Art History (posed dabs from the History source)
inline bool sEraseHistory = false;        // eraser: paints back to the History source instead of erasing (Photoshop)
inline bool sShapeSnap = true;            // brush and eraser: hold at the end of a stroke to make it a clean shape
inline float sVecFillGap = Scene2DNode::kVectorFillGap;   // vector bucket: gaps between lines up to this many px count as closed
inline float sCropTarget[3] = { 0.0f, 0.0f, 0.0f };   // Crop target W x H x resolution (0 = as cropped / keep)
inline bool sCropFill = false;           // Fill: Content-Aware rebuilds what the crop uncovers (a new layer above the active one)
inline bool sCropDelete = false;         // Delete Cropped Pixels: paint layers lose what lies outside (type and node layers stay whole)
inline bool sCropPersp = false;           // Perspective Crop: four free corners, the quad becomes the document
inline ImVec2 sCropQuad[4];               // TL TR BR BL, document px; with Perspective on, sOp.cropHandle 0..3 is a corner
const float* CropQuadF();
inline std::vector<Scene2DNode::Layer> sClip;   // Copy / Cut: the layers waiting to be pasted
bool OsClipboardOff();
bool CanPaste();
inline uint64_t sClipDoc = 0;                    // the document they came from, and its type styles then
inline Scene2DNode::TextStyles sClipStyles;
void ClipLayers(Scene2DNode* doc, const std::vector<int>& ids);
std::vector<Scene2DNode::Layer> ClipFor(Scene2DNode* doc);
void WhyOff(bool can, const char* why);
bool ItemIf(const char* label, bool can, const char* why, const char* shortcut = nullptr);
bool LayerBlank(Scene2DNode* doc, int id);
inline int sPasteCount = 0;                     // each paste of the same copy steps further from the original
inline float sZoomVel = 0.0f;                   // smoothed wheel zoom: log-zoom still to apply
inline ImVec2 sZoomAt(0, 0);
inline int sLastXf = 0;                 // Edit > Transform > Again: 0 none, 1 turn by sLastXfDeg, 2 flip
inline float sLastXfDeg = 0.0f;
inline bool sLastXfVert = false;
inline int sLastFilter = -1;            // Filter > Last Filter: the kNodeEffects entry last added
inline int sGuideSel = -1, sGuideSelAxis = 0;   // the guide last dragged (View > Guides > Clear / Edit Selected Guides)
inline bool sExtras = true;             // View > Extras: guides, grid and selection edges drawn
inline bool sShowTargetPath = true;     // View > Show > Target Path: the Work Path's outline drawn
inline bool sProof = false;             // View > Proof Colours: the canvas shown as sProofTarget would print it (display only)
inline bool sGamut = false;             // View > Gamut Warning: grey over pixels sProofTarget can't reproduce (display only)
inline int sProofTarget = 1;            // View > Proof Setup: 0 Monitor RGB (sRGB), 1 Working CMYK (print), 2 Working Gray (GetProofDef's uTarget)
// The document's picture as it is, for the proof pass: cooking it never re-cooks the document.
class ProofInput : public INode
   {
   public:
      INode* doc = nullptr;
      unsigned int GetOutputTexture() override { return doc ? doc->GetOutputTexture() : 0; }
      int GetOutputWidth() const override { return doc ? doc->GetOutputWidth() : 0; }
      int GetOutputHeight() const override { return doc ? doc->GetOutputHeight() : 0; }
      void CookIfNeeded(int) override {}
      unsigned long long TextureRevision() const override { return doc ? doc->TextureRevision() : 0; }
   };
unsigned ProofTexture(INode* doc, bool proof, bool warn, int target);
inline char sLayerFind[64] = {};        // Select > Find Layers: the Layers list shows names holding this
inline bool sLayerFindOn = false;
inline std::vector<int> sIsolated;      // Select > Isolate Layers: the Layers list shows only these (and their groups)
inline struct Pending
   {
      enum What { None, NewDoc, DuplicateDoc, DeleteDoc, OpenFile, ExportPsd, ExportOra, Convert, RenderImage, RenderAnim, Group, Ungroup, Duplicate, Copy, Cut, Paste, Delete, AddFill, AddPaint, AddMask, MaskFromSel, MaskFromAlpha, HideSel, MaskObjects, RemoveMask, ApplyMask, InvertMask, AddFxMask, RemoveFxMask, BlurFxMask, ToDraw, AddVector, AddVMask, RemoveVMask, ToSketch, ToText, ToShapes, AddAdjust, AddNode, ReplaceNode, LayerOutput, LayerBelow, MergeDown, MergeVisible, Flatten, FlattenGroup, CopyMerged, StampVisible, StampDown, LinkLayers, SelectLinked, NewFromClip, DupToDoc, RefineDoc };
      What what = None;
      int arg = 0;         // AddAdjust: the type
      uint64_t uid = 0;    // AddNode / ReplaceNode: the canvas node; DupToDoc: the destination document (0 = new)
   } sPending;
CanvasLink::Spec PickSpec(bool replace);
int PickModeNow();
ImU32 Hex(unsigned rgb, float a = 1.0f);
GraphNode* DocGraphNode();
Scene2DNode* FindDoc();
void FollowCanvasSelection();
ImVec2 NodePos(const GraphNode& gn);
Scene2DNode* MakeDoc(float x, float y, const std::string& text);
Scene2DNode* EnsureDoc(const GraphNode& near);
bool Selected(int id);
Layer* Active(Scene2DNode* doc);
std::string LayerName(const Layer& l);
std::string DocTextWithoutSelection(const std::string& text);
unsigned ToggledLock(unsigned lock, unsigned bit);
int LockOf(Scene2DNode* doc, const Layer& l);
bool Movable(Scene2DNode* doc, const Layer& l);
ImVec2 DocCentre();
ImVec2 DocOrigin(Scene2DNode* doc);
void MagFilterCb(const ImDrawList*, const ImDrawCmd* cmd);
bool ViewTurned();
ImVec2 ToScreen(Scene2DNode* doc, float x, float y);
ImVec2 DocDelta(float sx, float sy);
ImVec2 ToDoc(Scene2DNode* doc, ImVec2 s);
void DocRect(Scene2DNode* doc, float x0, float y0, float x1, float y1, ImVec2 q[4]);
void AddDocRect(ImDrawList* dl, Scene2DNode* doc, float x0, float y0, float x1, float y1, ImU32 col, float thick = 1.0f);
void TurnViewAbout(Scene2DNode* doc, float rad, ImVec2 at);
float SnapViewAngle(float a);
void FitView(Scene2DNode* doc);
void ZoomAt(Scene2DNode* doc, float ratio, ImVec2 at);
void Apply(const float m[6], float x, float y, float& ox, float& oy);
void InverseOf(const float m[6], float out[6]);
bool InQuad(const float c[8], ImVec2 p);
int HitLayer(Scene2DNode* doc, ImVec2 p);
bool PickBox(Scene2DNode* doc, const Layer& l, float lo[2], float hi[2]);
void MarqueeLayers(Scene2DNode* doc, ImVec2 a, ImVec2 b, bool add);
bool SelBounds(Scene2DNode* doc, float lo[2], float hi[2]);
bool LinkedSelection(Scene2DNode* doc);
void LinkItems(Scene2DNode* doc);
bool SelectLinked(Scene2DNode* doc);
bool LinkSelected(Scene2DNode* doc, int want = -1);
std::vector<int> MovingIds(Scene2DNode* doc);
void Touch();
void PruneSelection(Scene2DNode* doc);
void SelectOnly(int id);
inline int sTextEdit = 0;              // the text layer being typed into
bool InkKind(const Layer& l);
const std::vector<uint8_t>* LayerInk(Scene2DNode* doc, int id);
bool InkIn(Scene2DNode* doc, const Layer& l, float lo[2], float hi[2]);
int ToolTarget(Scene2DNode* doc, float lo[2], float hi[2]);
int ToolTargetAt(Scene2DNode* doc, ImVec2 p);
void TargetSelection(Scene2DNode* doc);
void ToggleSel(int id);
bool CanLift(Scene2DNode* doc);
bool LiftSelection(Scene2DNode* doc);
void Nudge(Scene2DNode* doc, float dx, float dy);
bool CanRestack(Scene2DNode* doc, int how);
void Restack(Scene2DNode* doc, int how);
// Align To (Photoshop's Move-tool menu): 0 auto (a pixel selection's box; else the canvas for one layer, the
// layers' joint box for more), 1 the canvas, 2 the key object (the active layer stays, the others line up on it).
inline int sAlignTo = 0;
enum DistKind { kDistLeft, kDistHCentre, kDistRight, kDistTop, kDistVCentre, kDistBottom, kDistHSpace, kDistVSpace };
const int kBarDistribute[2] = { kDistHCentre, kDistVCentre };
inline float sDistSpacing = 0.0f;   // Distribute Spacing with a key object: this gap in px; otherwise the gaps even out
bool ContentBounds(Scene2DNode* doc, int id, float lo[2], float hi[2]);
bool AlignTarget(Scene2DNode* doc, float lo[2], float hi[2], int& key);
void MoveLayerBy(Scene2DNode* doc, int id, float dx, float dy);
void Align(Scene2DNode* doc, int how);
void Distribute(Scene2DNode* doc, int kind);
void DeleteSelected(Scene2DNode* doc);
int NewAbove(Scene2DNode* doc);
Layer& PlaceNew(Scene2DNode* doc, int id);
Layer& NewLayerAt(Scene2DNode* doc, Kind kind, uint64_t uid);
void AddPaint(Scene2DNode* doc);
void AddFill(Scene2DNode* doc);
void AddAdjust(Scene2DNode* doc, int type);
bool WouldCreateDocCycle(const Scene2DNode* doc, INode* candidate);
int AddNodeLayer(Scene2DNode* doc, uint64_t uid, const ImVec2* at);
bool ReplaceSource(Scene2DNode* doc, int id, uint64_t uid);
void NodeChoiceMenu(const char* label, Scene2DNode* doc, Pending::What what, uint64_t current);
bool IconChip(const char* id, const char* glyphStr, bool on, const char* tip, float w = 0.0f);
float HeaderMark();
float InkFit(ImVec2 c, const char* g, float ink);
bool HeaderIcon(const char* id, const char* g, bool lit, const char* tip, float rowY);
bool ZoomChip(const char* id, bool plus, const char* tip);
void CentredText(float rowTop, const char* text, bool dim = true, float rowH = 0.0f);
bool TextChip(const char* label, bool on, const char* tip, float w = 0.0f);
// Field widths by content class (plan §3): S numbers, M short words, L labelled sliders and names.
constexpr float kWellS = tok::view2d_well_s, kWellM = tok::view2d_well_m, kWellL = tok::view2d_well_l;
inline float sFieldW = tok::view2d_field_w;
constexpr float kLabelW = tok::label_w;
inline float sLabelW = kLabelW;   // the More.. forms widen it for their longer names
inline float sSideX = -1.0f;       // the side panel's left edge while it draws (WinAt opens windows left of it), else -1
void FieldLabel(const char* text, float rowH = 0.0f);
// A row's control slot: in a grid, one cell (label goes in the well, fmt rewritten); else label column + well.
inline std::string sCellFmt;
const char* RowSlot(const char* label, const char* fmt);
// Short settings side by side (PanelKit form grid): the next rows share a row, `cols` across, each label inside
// its well. Spans the label column and the field column, so a grid row ends where a plain row does.
// Inside a settings window's form (MoreRows in a SettingsWindow): short rows are cells of an adaptive grid.
inline bool sInForm = false;
struct Pairs
   {
      std::optional<PanelKit::GridScope> g;
      // In a settings window: an adaptive grid (columns from the window's width and the cell count). Elsewhere fields
      // end at window x sLabelW + sFieldW and the grid spans from the cursor to there; compact surfaces (the docked
      // strip) are one vertical column.
      explicit Pairs(int cols = 2)
      {
         if (sInForm)
            g.emplace(PanelKit::GridScope::Adaptive{});
         else
            g.emplace(UiDensity::IsCompact() ? 0 : cols, sLabelW + sFieldW - ImGui::GetCursorPosX());
      }
   };
const char* Sc(const char* s);
void UndoOnActivate(const char* what = kUndo);
// Motion-first layers: ModNext names the layer number the next row edits. Right-click on that row binds it
// (modulator, expression, recording, MIDI learn, matrix); while something drives it, the row shows the driven
// value and does not take edits.
struct ModTarget { int layer = -1, field = -1; bool driven = false; int slot = -1; };
inline ModTarget sModNext;
void ModNext(const Layer& l, int field);
void ModNextParam(int slot);
int DocNodeIndex();
bool LayerFieldDriven(Scene2DNode* doc, int layer, int field, int fixed = -1);
void ModBegin();
void ModEnd();
bool DragRow(const char* label, float* v, float speed, const char* fmt, float lo = -1e6f, float hi = 1e6f);
int DragMulti(const char* label, float* const* v, const char* const* fmts, int n, float speed, float lo = -1e6f, float hi = 1e6f,   // ui-audit-ok: sentinel (declaration default, an unbounded drag)
                 const Layer* modLayer = nullptr, const int* modFields = nullptr, bool bar = false);
bool BlendIfRamp(const char* id, float* b, float width);
bool SliderRow(const char* label, float* v, float lo, float hi, const char* fmt);
// Curves: the graph is the control. Click adds a point, drag moves it (ends move up and down only),
// drag an inner point off the graph (or double-click / right-click / Delete) to remove it.
struct HistEntry
   {
      std::vector<float> bins;
      double at = -1.0;
      uint64_t rev = 0;
   };
inline std::map<int, HistEntry> sHistCache;
inline uint64_t sHistDoc = 0;
void KeySource(int key, int& id, int& effect);
const std::vector<float>& DocHistogram(Scene2DNode* doc, int key = 0);
void HistogramUnder(ImDrawList* dl, ImVec2 p0, ImVec2 p1, const std::vector<float>& bins);
ImU32 CurveChannelColor(int channel, float alpha = 1.0f);
void CurveEditor(std::vector<float>& c, int key, const std::vector<float>* hist = nullptr, int channel = 0,
                    const std::vector<float>* const* otherCh = nullptr);
const char* AdjAmountLabel(int t);
bool IntRow(const char* label, int* v);
bool ComboRow(const char* label, int* v, const std::vector<std::string>& names, int offset = 0);
bool BoolRow(const char* label, bool* v);
bool ColorRow(const char* label, float* rgb);
// A gradient's stops on one bar (Affinity's and Photoshop's gradient editor): click the bar to add a stop, drag a
// marker to move it, drag it down off the bar or right-click it to remove it (two always stay). The picked stop's
// colour, alpha and location sit below. Empty stops start from the two colours a and b.
inline std::map<ImGuiID, int> sStopPick;
inline int sStopDrag = -1;
inline ImGuiID sStopDragId = 0;
bool GradientRows(const char* id, std::vector<Scene2DNode::GradStop>& owner, const float a[4], const float b[4]);
// The rows an adjustment has besides its amount: Levels and Curves per channel (with the picture's histogram and
// Auto), and the settings of the newer adjustments. T is a Layer or an Effect: both hold the same fields.
inline std::map<int, int> sAdjChMap;   // per-adjustment channel selector: 0 master RGB, 1..3 red, green, blue
int& AdjChannel(int key);
// Curves / Hue picked on the picture (Photoshop's hand): armed for one adjustment key; a drag on the canvas then moves
// the curve point at the clicked tone up and down, or turns the hue left and right.
inline struct AdjPick { int key = 0; uint64_t doc = 0; int point = 0; } sAdjPick;   // point: 0 tone/hue/neutral, 1 black, 2 grey, 3 white
// Runs f on the adjustment fields an adjustment key names (a Layer or an Effect); false when it is gone.
template <class F> bool WithAdjKey(Scene2DNode* doc, int key, F f)
{
   int id = 0, eff = -1;
   KeySource(key, id, eff);
   Layer* l = doc != nullptr ? doc->FindLayer(id) : nullptr;
   if (l == nullptr)
      return false;
   if (eff < 0)
      f(*l);
   else if (eff < (int)l->effects.size())
      f(l->effects[(size_t)eff]);
   else
      return false;
   return true;
}
bool PickUnderAdj(Scene2DNode* doc, int key, float x, float y, float rgb[3], int size);
float CurveAt(const std::vector<float>& c, float x);
int CurvePointAt(std::vector<float>& c, float x);
inline int sAdjTone = 1;        // Colour Balance: shadows, midtones, highlights
inline int sAdjRange = 0;       // Selective Colour: which colours
inline int sAdjOut = 0;         // Channel Mixer: which output
template <class A> void AdjExtras(A& x, int key, Scene2DNode* doc)
{
   using S = Scene2DNode;
   const int t = x.adjType;
   const int np = S::AdjParamCount(t);
   if ((int)x.adjP.size() < np)
   {
      const std::vector<float> def = S::AdjParamDefault(t);
      for (int i = (int)x.adjP.size(); i < np; i++)
         x.adjP.push_back(def[(size_t)i]);
   }
   float* p = x.adjP.data();
   int& adjCh = AdjChannel(key);
   if (t == S::kAdjLevels || t == S::kAdjCurves)
   {
      ComboRow(T("Channel"), &adjCh, { T("RGB"), T("Red"), T("Green"), T("Blue") });
      adjCh = std::clamp(adjCh, 0, 3);
   }
   if (t == S::kAdjLevels)
   {
      float* lv = adjCh == 0 ? x.levels : x.levelsCh[adjCh - 1];
      const std::vector<float>& h = DocHistogram(doc, key);
      {
         const float w = Ui::AvailW();
         const float histH = tok::view2d_hist_h, mkH = tok::view2d_mk_h;
         const ImVec2 p0 = ImGui::GetCursorScreenPos();
         UiInteract::Hit((std::string("##v2dlvh") + std::to_string(key)).c_str(), ImVec2(w, histH + mkH + tok::space_0_5));
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const ImVec2 hp1(p0.x + w, p0.y + histH);
         // ui-content-begin: editable graph: the levels histogram and handles
         dl->AddRectFilled(p0, hp1, ImGui::GetColorU32(ImGuiCol_FrameBg), tok::radius_control);
         if (!h.empty())
            HistogramUnder(dl, p0, hp1, h);
         dl->AddRect(p0, hp1, ImGui::GetColorU32(ImGuiCol_Border), tok::radius_control);
         // ui-content-end
         // Interactive Black / Gamma / White triangle handles beneath the histogram.
         const float span = std::max(0.01f, lv[1] - lv[0]);
         const float gPos = adjCh == 0 ? std::clamp(lv[0] + span * std::pow(tok::view2d_pos_extras, std::clamp(x.adjAmt, tok::view2d_pos_lo, tok::view2d_pos_hi)), lv[0] + tok::view2d_adj_extras_gap, lv[1] - tok::view2d_adj_extras_gap)
                                       : (lv[0] + lv[1]) * 0.5f;
         const float hx[3] = { p0.x + lv[0] * w, p0.x + gPos * w, p0.x + lv[1] * w };
         const int nHandles = adjCh == 0 ? 3 : 2;
         const int idxMap[3] = { 0, adjCh == 0 ? 1 : 2, 2 };
         static int sLvDragKey = 0, sLvDragIdx = -1;
         const ImVec2 mp = ImGui::GetIO().MousePos;
         const float mt = std::clamp((mp.x - p0.x) / std::max(1.0f, w), 0.0f, 1.0f);
         if (ImGui::IsItemActivated())
         {
            int best = -1;
            float bestD = 12.0f;
            for (int k = 0; k < nHandles; k++)
            {
               const int hi = idxMap[k];
               const float d = std::fabs(hx[hi] - mp.x);
               if (d < bestD) { bestD = d; best = hi; }
            }
            if (best >= 0)
            {
               PushUndoCheckpoint("Levels");
               sLvDragKey = key;
               sLvDragIdx = best;
            }
         }
         if (ImGui::IsItemActive() && sLvDragKey == key && sLvDragIdx >= 0)
         {
            if (sLvDragIdx == 0)
               lv[0] = std::clamp(mt, 0.0f, std::max(0.0f, lv[1] - 0.02f));
            else if (sLvDragIdx == 2)
               lv[1] = std::clamp(mt, std::min(1.0f, lv[0] + 0.02f), 1.0f);
            else if (sLvDragIdx == 1 && adjCh == 0)
            {
               const float u = std::clamp((mt - lv[0]) / std::max(0.02f, lv[1] - lv[0]), 0.02f, 0.98f);
               x.adjAmt = std::clamp(std::log(u) / std::log(0.5f), 0.1f, 4.0f);
            }
            Touch();
         }
         else if (ImGui::IsItemDeactivated() && sLvDragKey == key)
            sLvDragIdx = -1;
         for (int k = 0; k < nHandles; k++)
         {
            const int hi = idxMap[k];
            const float cx = hx[hi], cy = hp1.y + 1.0f;
            const ImU32 fill = hi == 0 ? ImGui::GetColorU32(ImGuiCol_FrameBg)
                             : hi == 2 ? ImGui::GetColorU32(ImGuiCol_Text)
                                       : ImGui::GetColorU32(ImGuiCol_TextDisabled);
            // ui-content-begin: editable graph: the levels histogram and handles
            dl->AddTriangleFilled(ImVec2(cx, cy), ImVec2(cx - tok::space_1_25, cy + mkH), ImVec2(cx + tok::space_1_25, cy + mkH), fill);
            dl->AddTriangle(ImVec2(cx, cy), ImVec2(cx - tok::space_1_25, cy + mkH), ImVec2(cx + tok::space_1_25, cy + mkH),
                            ImGui::GetColorU32(sLvDragKey == key && sLvDragIdx == hi ? ImGuiCol_Text : ImGuiCol_Border), tok::view2d_adj_extras_stroke);
            // ui-content-end
         }
      }
      SliderRow(T("In Black"), &lv[0], 0.0f, 1.0f, "%.2f");
      SliderRow(T("In White"), &lv[1], 0.0f, 1.0f, "%.2f");
      if (adjCh > 0)
         SliderRow(T("Gamma"), &p[adjCh - 1], params::view2d::text_sx_lo, params::view2d::text_sx_hi, "%.2f");
      SliderRow(T("Out Black"), &lv[2], 0.0f, 1.0f, "%.2f");
      SliderRow(T("Out White"), &lv[3], 0.0f, 1.0f, "%.2f");
      float autoLv[3][4];
      if (ActionButton::Draw((std::string(T("Auto")) + "##v2dauto" + std::to_string(key)).c_str(), ImVec2(-1.0f, 0.0f), ActionButton::Kind::Plain) &&
          doc != nullptr && [&]() { int id = 0, eff = -1; KeySource(key, id, eff); return doc->AutoLevels(id, autoLv, eff); }())
      {
         PushUndoCheckpoint("Auto levels");
         for (int ch = 0; ch < 3; ch++)
            std::copy(autoLv[ch], autoLv[ch] + 4, x.levelsCh[ch]);
         Touch();
      }
   }
   if (t == S::kAdjCurves)
   {
      FieldLabel(T("Preset"));
      ImGui::SetNextItemWidth(sFieldW);
      if (MenuParts::BeginCombo((std::string("##v2dcrvpre") + std::to_string(key)).c_str(), T("Choose...")))
      {
         struct CurvePreset { const char* name; std::vector<float> pts; };
         static const CurvePreset kCurvePresets[] = {
            { "Linear",          { 0.0f, 0.0f, 1.0f, 1.0f } },
            { "S-Curve",         { 0.0f, 0.0f, 0.25f, 0.18f, 0.75f, 0.82f, 1.0f, 1.0f } },
            { "Strong Contrast", { 0.0f, 0.0f, 0.22f, 0.10f, 0.78f, 0.90f, 1.0f, 1.0f } },
            { "Fade Blacks",     { 0.0f, 0.12f, 0.30f, 0.30f, 1.0f, 1.0f } },
            { "Lift Shadows",    { 0.0f, 0.0f, 0.25f, 0.36f, 0.75f, 0.78f, 1.0f, 1.0f } },
            { "Invert",          { 0.0f, 1.0f, 1.0f, 0.0f } },
         };
         for (const CurvePreset& cp : kCurvePresets)
            if (MenuParts::Choice(T(cp.name), false))
            {
               PushUndoCheckpoint("Curve preset");
               (adjCh == 0 ? x.curve : x.curveCh[adjCh - 1]) = cp.pts;
               Touch();
            }
         MenuParts::EndCombo();
      }
      const std::vector<float>* ghosts[3] = { &x.curveCh[0], &x.curveCh[1], &x.curveCh[2] };
      CurveEditor(adjCh == 0 ? x.curve : x.curveCh[adjCh - 1], key * 4 + adjCh, &DocHistogram(doc, key), adjCh, ghosts);
   }
   if (t == S::kAdjCurves)
   {
      bool lumaOnly = p[0] != 0.0f;
      if (BoolRow(T("Luma only"), &lumaOnly))
         p[0] = lumaOnly ? 1.0f : 0.0f;
   }
   if (t == S::kAdjLevels || t == S::kAdjCurves)
   {
      // Black / grey / white point from the picture.
      const bool lumaOnly = t == S::kAdjCurves && p[0] != 0.0f;
      const int nBtn = lumaOnly ? 2 : 3;
      Ui::Row row(Ui::Space::S1);
      const float bw = (Ui::AvailW() - Ui::Px(Ui::Space::S1) * (float)(nBtn - 1)) / (float)nBtn;
      const char* names[3] = { T("Black"), T("Grey"), T("White") };
      int drawn = 0;
      for (int pt = 1; pt <= 3; pt++)
      {
         if (lumaOnly && pt == 2)
            continue;
         if (drawn++ > 0)
            row.Next();
         const bool armed = sAdjPick.key == key && sAdjPick.doc == sDocUid && sAdjPick.point == pt;
         if (ActionButton::Draw((std::string(names[pt - 1]) + "##v2dadjpt" + std::to_string(pt) + "_" + std::to_string(key)).c_str(),
                                ImVec2(bw, 0.0f), armed ? ActionButton::Kind::Selected : ActionButton::Kind::Plain))
            sAdjPick = armed ? AdjPick() : AdjPick{ key, sDocUid, pt };
      }
   }
   if (t == S::kAdjCurves || t == S::kAdjHue || t == S::kAdjWhiteBalance)
   {
      const bool armed = sAdjPick.key == key && sAdjPick.doc == sDocUid && sAdjPick.point == 0;
      const char* pickLbl = t == S::kAdjWhiteBalance ? (armed ? T("Click neutral grey") : T("Pick neutral grey"))
                                                     : (armed ? T("Click the picture") : T("Pick on picture"));
      if (ActionButton::Draw((std::string(pickLbl) + "##v2dadjpick" + std::to_string(key)).c_str(),
                             ImVec2(-1.0f, 0.0f), armed ? ActionButton::Kind::Selected : ActionButton::Kind::Plain))
         sAdjPick = armed ? AdjPick() : AdjPick{ key, sDocUid };
   }
   if (t == S::kAdjColorBalance)
   {
      ComboRow(T("Tone"), &sAdjTone, { T("Shadows"), T("Midtones"), T("Highlights") });
      sAdjTone = std::clamp(sAdjTone, 0, 2);
      float* q = p + sAdjTone * 3;
      SliderRow(T("Red"), &q[0], -1.0f, 1.0f, "%.2f");
      SliderRow(T("Green"), &q[1], -1.0f, 1.0f, "%.2f");
      SliderRow(T("Blue"), &q[2], -1.0f, 1.0f, "%.2f");
      bool keepL = p[9] != 0.0f;
      if (BoolRow(T("Preserve luminosity"), &keepL))
         p[9] = keepL ? 1.0f : 0.0f;
   }
   if (t == S::kAdjDither)
   {
      int dm = std::clamp((int)std::lround(p[0]), 0, 3);
      if (ComboRow(T("Pattern"), &dm, { T("Bayer 4x4"), T("Bayer 8x8"), T("Blue / IGN"), T("Random") }))
         p[0] = (float)dm;
   }
   if (t == S::kAdjThreshold)
      SliderRow(T("Softness"), &p[0], 0.0f, 1.0f, "%.2f");
   if (t == S::kAdjPosterize)
   {
      int pm = std::clamp((int)std::lround(p[0]), 0, 2);
      if (ComboRow(T("Mode"), &pm, { T("RGB"), T("Luma only"), T("Dithered") }))
         p[0] = (float)pm;
   }
   if (t == S::kAdjHue)
   {
      // Photoshop's Hue/Saturation: the master edits plus six colour ranges at once, each with its own hue,
      // saturation, lightness and four range sliders. A document from before keeps its one-range layer.
      const std::vector<std::string> names = { T("Master"), T("Reds"), T("Yellows"), T("Greens"), T("Cyans"), T("Blues"), T("Magentas") };
      int legacy = std::clamp((int)std::lround(p[2]), 0, 6);
      if (legacy != 0)
      {
         if (ComboRow(T("Range"), &legacy, names))
            p[2] = (float)legacy;
         SliderRow(T("Saturation"), &p[0], -1.0f, 1.0f, "%.2f");
         SliderRow(T("Lightness"), &p[1], -1.0f, 1.0f, "%.2f");
      }
      else
      {
         static std::map<int, int> sHueEdit;
         int& ed = sHueEdit[key];
         ComboRow(T("Edit"), &ed, names);
         ed = std::clamp(ed, 0, 6);
         if (ed == 0)
         {
            SliderRow(T("Saturation"), &p[0], -1.0f, 1.0f, "%.2f");
            SliderRow(T("Lightness"), &p[1], -1.0f, 1.0f, "%.2f");
         }
         else
         {
            float* r = p + S::kHueRangeBase + (ed - 1) * S::kHueRangeStride;
            SliderRow(T("Hue"), &r[0], params::view2d::kHueShiftLo, params::view2d::kHueShiftHi, "%.0f");
            SliderRow(T("Saturation"), &r[1], -1.0f, 1.0f, "%.2f");
            SliderRow(T("Lightness"), &r[2], -1.0f, 1.0f, "%.2f");
            static const char* kBound[S::kHueBoundCount] = { "Fade from", "Full from", "Full to", "Fade to" };
            float* bounds = r + S::kHueBoundAt;
            bool moved = false;
            for (int k = 0; k < S::kHueBoundCount; k++)
               moved |= SliderRow(T(kBound[k]), &bounds[k], params::view2d::kHueBoundLo, params::view2d::kHueBoundHi, "%.0f");
            if (moved)
               S::CanonicalHueBounds(bounds);
         }
      }
   }
   if (t == S::kAdjHalftone)
   {
      SliderRow(T("Angle"), &p[0], params::view2d::angle_lo, params::view2d::angle_hi, "%.0f");
      int shape = std::clamp((int)std::lround(p[1]), 0, 2);
      if (ComboRow(T("Shape"), &shape, { T("Dot"), T("Line"), T("Diamond") }))
         p[1] = (float)shape;
      bool col = p[2] != 0.0f;
      if (BoolRow(T("Colour screen"), &col))
         p[2] = col ? 1.0f : 0.0f;
   }
   if (t == S::kAdjBrightness)
   {
      bool leg = p[0] > 0.5f;
      if (BoolRow(T("Legacy linear"), &leg))
         p[0] = leg ? 1.0f : 0.0f;
   }
   if (t == S::kAdjExposure)
   {
      SliderRow(T("Offset"), &p[0], -1.0f, 1.0f, "%.3f");
      SliderRow(T("Gamma"), &p[1], params::view2d::text_sx_lo, params::view2d::text_sx_hi, "%.2f");
   }
   if (t == S::kAdjSelective)
   {
      ComboRow(T("Colours"), &sAdjRange, { T("Reds"), T("Yellows"), T("Greens"), T("Cyans"), T("Blues"), T("Magentas"),
                                          T("Whites"), T("Neutrals"), T("Blacks") });
      sAdjRange = std::clamp(sAdjRange, 0, 8);
      float* q = p + sAdjRange * 4;
      SliderRow(T("Cyan"), &q[0], -1.0f, 1.0f, "%.2f");
      SliderRow(T("Magenta"), &q[1], -1.0f, 1.0f, "%.2f");
      SliderRow(T("Yellow"), &q[2], -1.0f, 1.0f, "%.2f");
      SliderRow(T("Black"), &q[3], -1.0f, 1.0f, "%.2f");
      bool rel = p[36] > 0.5f;
      if (BoolRow(T("Relative"), &rel))
         p[36] = rel ? 1.0f : 0.0f;
   }
   if (t == S::kAdjMixer)
   {
      bool mono = p[9] > 0.5f;
      if (BoolRow(T("Monochrome"), &mono))
         p[9] = mono ? 1.0f : 0.0f;
      if (!mono)
      {
         ComboRow(T("Output"), &sAdjOut, { T("Red"), T("Green"), T("Blue") });
         sAdjOut = std::clamp(sAdjOut, 0, 2);
      }
      float* q = p + (mono ? 0 : sAdjOut) * 3;
      SliderRow(T("Red"), &q[0], params::view2d::q_0_lo, params::view2d::q_0_hi, "%.2f");
      SliderRow(T("Green"), &q[1], params::view2d::q_1_lo, params::view2d::q_1_hi, "%.2f");
      SliderRow(T("Blue"), &q[2], params::view2d::q_2_lo, params::view2d::q_2_hi, "%.2f");
      SliderRow(T("Constant"), &p[10 + (mono ? 0 : sAdjOut)], -1.0f, 1.0f, "%.2f");
   }
   if (t == S::kAdjBlackWhite)
   {
      static const char* const kHues[6] = { "Reds", "Yellows", "Greens", "Cyans", "Blues", "Magentas" };
      for (int i = 0; i < 6; i++)
         SliderRow(T(kHues[i]), &p[i], 0.0f, 1.0f, "%.2f");
      bool tint = p[6] != 0.0f;
      if (BoolRow(T("Tint"), &tint))
         p[6] = tint ? 1.0f : 0.0f;
      if (tint)
         ColorRow(T("Tint colour"), x.colorA);
   }
   if (t == S::kAdjPhotoFilter)
   {
      struct FilterPre { const char* name; float c[3]; };
      static const FilterPre kPre[7] = {
         { "Warming (85)", { 0.925f, 0.541f, 0.0f } },
         { "Warming (81)", { 0.922f, 0.694f, 0.075f } },
         { "Cooling (80)", { 0.0f, 0.427f, 1.0f } },
         { "Cooling (82)", { 0.0f, 0.710f, 1.0f } },
         { "Sepia", { 0.675f, 0.478f, 0.200f } },
         { "Deep Emerald", { 0.0f, 0.553f, 0.0f } },
         { "Underwater", { 0.0f, 0.761f, 0.694f } },
      };
      int pick = 7;
      for (int i = 0; i < 7; i++)
         if (std::fabs(x.colorA[0] - kPre[i].c[0]) + std::fabs(x.colorA[1] - kPre[i].c[1]) + std::fabs(x.colorA[2] - kPre[i].c[2]) < 0.02f)
            pick = i;
      if (ComboRow(T("Preset"), &pick,
                   { T("Warming (85)"), T("Warming (81)"), T("Cooling (80)"), T("Cooling (82)"),
                     T("Sepia"), T("Deep Emerald"), T("Underwater"), T("Custom") }) && pick < 7)
      {
         std::copy(kPre[pick].c, kPre[pick].c + 3, x.colorA);
         x.colorA[3] = 1.0f;
         Touch();
      }
      ColorRow(T("Filter"), x.colorA);
      bool keep = p[0] > 0.5f;
      if (BoolRow(T("Keep lightness"), &keep))
         p[0] = keep ? 1.0f : 0.0f;
   }
   if (t == S::kAdjShadowsHighlights)
   {
      SliderRow(T("Shadows"), &p[0], 0.0f, 1.0f, "%.2f");
      SliderRow(T("Highlights"), &p[1], 0.0f, 1.0f, "%.2f");
      SliderRow(T("Midtone contrast"), &p[2], -1.0f, 1.0f, "%.2f");
   }
   if (t == S::kAdjWhiteBalance)
   {
      SliderRow(T("Temp"), &p[0], -1.0f, 1.0f, "%.2f");
      SliderRow(T("Tint"), &p[1], -1.0f, 1.0f, "%.2f");
   }
   if (t == S::kAdjSplitToning)
   {
      SliderRow(T("Hi Hue"), &p[0], params::view2d::p_0_lo, params::view2d::p_0_hi, "%.0f°");
      SliderRow(T("Hi Sat"), &p[1], 0.0f, 1.0f, "%.2f");
      SliderRow(T("Shad Hue"), &p[2], params::view2d::p_2_lo, params::view2d::p_2_hi, "%.0f°");
      SliderRow(T("Shad Sat"), &p[3], 0.0f, 1.0f, "%.2f");
      SliderRow(T("Balance"), &p[4], 0.0f, 1.0f, "%.2f");
   }
   if (t == S::kAdjRecolour)
   {
      SliderRow(T("Hue"), &p[0], params::view2d::p_0_lo, params::view2d::p_0_hi, "%.0f°");
      SliderRow(T("Saturation"), &p[1], 0.0f, 1.0f, "%.2f");
      SliderRow(T("Lightness"), &p[2], -1.0f, 1.0f, "%.2f");
   }
   if (t == S::kAdjNormals)
   {
      SliderRow(T("Rotation"), &p[0], params::view2d::p_0_2_lo, params::view2d::p_0_2_hi, "%.0f°");
      SliderRow(T("Scale"), &p[1], params::view2d::p_1_lo, params::view2d::p_1_hi, "%.2f");
      bool fx = p[2] > 0.5f, fy = p[3] > 0.5f;
      if (BoolRow(T("Flip X"), &fx))
         p[2] = fx ? 1.0f : 0.0f;
      if (BoolRow(T("Flip Y"), &fy))
         p[3] = fy ? 1.0f : 0.0f;
   }
   if (t == S::kAdjToneCompression)
   {
      SliderRow(T("Exposure"), &p[0], params::view2d::p_0_3_lo, params::view2d::p_0_3_hi, "%.2f");
      SliderRow(T("Gamma"), &p[1], params::view2d::p_1_lo, params::view2d::p_1_hi, "%.2f");
      SliderRow(T("Colour"), &p[2], 0.0f, 1.0f, "%.2f");
   }
   if (t == S::kAdjToneStretch)
   {
      SliderRow(T("Stretch"), &p[0], 0.0f, 1.0f, "%.3f");
      SliderRow(T("Gamma"), &p[1], params::view2d::p_1_lo, params::view2d::p_1_hi, "%.2f");
      SliderRow(T("Compression"), &p[2], 0.0f, 1.0f, "%.2f");
   }
   if (t == S::kAdjNoise)
   {
      int mode = std::clamp((int)std::lround(p[0]), 0, 4);
      if (ComboRow(T("Type"), &mode, { T("Gaussian"), T("Uniform"), T("Film Grain"), T("Salt & Pepper"), T("Fine Blue") }))
         p[0] = (float)mode;
      int bmode = std::clamp((int)std::lround(p[3]), 0, 2);
      if (ComboRow(T("Blend"), &bmode, { T("Soft"), T("Add"), T("Multiply") }))
         p[3] = (float)bmode;
      SliderRow(T("Size"), &p[1], params::view2d::noise_size_lo, params::view2d::noise_size_hi, "%.1f");
      SliderRow(T("Clumping"), &p[5], params::view2d::fill_pct_lo, params::view2d::inner_hi, "%.2f");
      bool mono = p[2] > 0.5f;
      if (BoolRow(T("Monochrome"), &mono))
         p[2] = mono ? 1.0f : 0.0f;
      SliderRow(T("Seed"), &p[4], params::view2d::fill_pct_lo, params::view2d::noise_seed_hi, "%.0f");
   }
   if (t == S::kAdjTexture)
   {
      int pat = std::clamp((int)std::lround(p[0]), 0, 8);
      if (ComboRow(T("Pattern"), &pat,
                   { T("Perlin"), T("Simplex"), T("fBm Clouds"), T("Ridged Marble"), T("Turbulence"),
                     T("Voronoi Cells"), T("Worley Cracks"), T("Paper Weave"), T("Scanlines") }))
         p[0] = (float)pat;
      int bmode = std::clamp((int)std::lround(p[6]), 0, 4);
      if (ComboRow(T("Blend"), &bmode, { T("Replace"), T("Overlay"), T("Multiply"), T("Screen"), T("Soft Light") }))
         p[6] = (float)bmode;
      SliderRow(T("Scale"), &p[1], params::view2d::tex_scale_lo, params::view2d::tex_scale_hi, "%.1f");
      if (SliderRow(T("Octaves"), &p[2], params::view2d::tex_oct_lo, params::view2d::tex_oct_hi, "%.0f"))
         p[2] = std::round(p[2]);
      SliderRow(T("Detail"), &p[3], params::view2d::tex_detail_lo, params::view2d::tex_detail_hi, "%.2f");
      SliderRow(T("Warp"), &p[4], params::view2d::fill_pct_lo, params::view2d::tex_warp_hi, "%.2f");
      SliderRow(T("Seed"), &p[5], params::view2d::fill_pct_lo, params::view2d::noise_seed_hi, "%.0f");
      bool inv = p[7] > 0.5f;
      if (BoolRow(T("Invert"), &inv))
         p[7] = inv ? 1.0f : 0.0f;
   }
   if (t == S::kAdjLensBlur)
   {
      SliderRow(T("Focus"), &p[0], params::view2d::lens_focus_lo, params::view2d::lens_focus_hi, "%.2f");
      SliderRow(T("Focal range"), &p[1], params::view2d::lens_focus_lo, params::view2d::lens_focus_hi, "%.2f");
      int iris = std::clamp((int)std::lround(p[2]), 0, 1);
      if (ComboRow(T("Iris"), &iris, { T("Disc"), T("Hexagon") }))
         p[2] = (float)iris;
      if (const Scene2DNode::Layer* me = doc != nullptr ? doc->FindLayer(key) : nullptr; me != nullptr && me->kind == Scene2DNode::Kind::Adjust)
      {
         const int st = doc->LensDepthState(key);
         FieldLabel(T("Depth"));
         if (st < 0)
            ImGui::TextDisabled("%s", T("Even blur: no depth model"));
         else if (ActionButton::Draw((std::string(T(st == 0 ? "Analysing..." : "Re-analyse")) + "##v2dlensdepth").c_str(),
                                     ImVec2(sFieldW, 0.0f), ActionButton::Kind::Plain) && st == 1)
         {
            doc->LensDepthReset(key);
            Touch();
         }
      }
   }
   if (t == S::kAdjLookup)
   {
      FieldLabel(T("Lookup"));
      const std::string shown = x.adjFile.empty() ? std::string(T("None")) : x.adjFile.substr(x.adjFile.find_last_of("/\\") + 1);
      if (ActionButton::Draw((shown + "##v2dcube" + std::to_string(key)).c_str(), ImVec2(sFieldW, 0.0f), ActionButton::Kind::Plain))
      {
         const std::vector<std::string> got = Platform::OpenFilesDialog(T("Colour lookup"), { "cube", "3dl" });
         if (!got.empty())
         {
            PushUndoCheckpoint("Colour lookup");
            x.adjFile = got[0];
            Touch();
         }
      }
      // The other lookups in the same folder, one click away (the folder is read when the row draws).
      if (!x.adjFile.empty())
      {
         const size_t cut = x.adjFile.find_last_of("/\\");
         const std::string dir = cut == std::string::npos ? std::string() : x.adjFile.substr(0, cut);
         static std::string sLutDir;
         static std::vector<std::pair<std::string, std::string>> sLuts;
         static double sLutAt = -1.0;
         if (dir != sLutDir || ImGui::GetTime() - sLutAt > params::view2d::kFolderLutRescanSec)
         {
            sLutDir = dir;
            sLuts = Scene2DNode::FolderLuts(dir);
            sLutAt = ImGui::GetTime();
         }
         if (sLuts.size() > 1)
         {
            std::vector<std::string> names;
            int at = -1;
            for (size_t k = 0; k < sLuts.size(); k++)
            {
               names.push_back(sLuts[k].first);
               at = sLuts[k].second == x.adjFile ? (int)k : at;
            }
            int pick = std::max(at, 0);
            if (ComboRow(T("Folder"), &pick, names) && pick != at)
            {
               PushUndoCheckpoint("Colour lookup");
               x.adjFile = sLuts[(size_t)pick].second;
               Touch();
            }
         }
      }
   }
}
// A node picker over every node that can be a layer; 0 = none (when allowed).
// A node row as a Canvas Link field (choose from the list, pick on the canvas, show). A pick lands later, from
// the canvas, so it is parked under the row's key and applied the next time the row draws.
inline struct RowPick { std::string key; uint64_t uid = 0; bool has = false; } sRowPick;
bool NodeRow(const char* label, uint64_t* uid, bool allowNone, const std::string& key);
bool AnchorRow(const char* label, int* anchor);
OutputNode* FindOutput();
OutputNode* EnsureOutputImpl();
inline std::string sLastRender, sStillPath;
bool EndsWith(const std::string& text, const char* tail);
[[maybe_unused]] inline int sAuditDialogs = 0;   // UI audit: native dialogs it asked for (and did not open)
bool AuditNoDialog();
// An agent's call in progress (View2DActions.cpp): file dialogs take its path.
inline struct AgentFileAsk
{
   bool on = false, asked = false;
   std::string path;
} sAgentFile;
std::string AskSaveFile(const std::string& name, const std::string& ext);
std::string AskSaveRender(const std::string& name, bool video);
std::string AskOpenImage();
std::vector<std::string> AskOpenFiles(const char* title, const std::vector<std::string>& exts);
void PixelSelectionMenu(Scene2DNode* doc);
void HandleDocKeys(Scene2DNode* doc, bool cmd, bool shift, bool alt);
void RenderImage();
void RenderAnimation(Scene2DNode* doc);
void PumpStill();
// ---- keys ------------------------------------------------------------
void HandlePixelKeys(Scene2DNode* doc, bool cmd, bool shift);
void StepPreset(int dir);
bool HandleVectorKeys(Scene2DNode* doc);
bool PaintRefused(Scene2DNode* doc);
void CamEnd(bool ok);
bool EnsurePixels(Scene2DNode* doc);
bool SelectionActsOnPixels(Scene2DNode* doc);
bool TrimByCornerColour(Scene2DNode* doc, bool bottomRight);
int PaintTarget(Scene2DNode* doc, int& target, bool make);
void RunRemove(Scene2DNode* doc);
void SelStep(const char* label);
inline bool sFillAsk = false;          // Shift+F5: open the Fill dialog
inline bool sTraceAsk = false;         // Layer > Trace to Vector: open its settings
bool ApplyCrop(Scene2DNode* doc);
inline Scene2DNode::TraceOpts sTrace;
void DrawTraceDialog(Scene2DNode* doc);
inline int sFillWith = 0;              // 0 foreground, 1 background, 2 black, 3 white, 4 50% grey
inline float sFillOpacity = 1.0f;
bool ClearOrFill(Scene2DNode* doc, int how, float opacity = 1.0f);
void PickPixelLayerForSelection(Scene2DNode* doc);
bool SelectionActsOnPixels(Scene2DNode* doc);
int SelectionToLayer(Scene2DNode* doc, bool cut);
// Photoshop: with a marquee on one paint layer, Move, Free Transform, Flip and Rotate take the selected pixels
// only. They are lifted into a floating layer (the cut leaves a hole), transformed, and put back down into the
// layer when the action ends; the marquee follows them. Put down unmoved, the layer gets its own pixels back.
inline struct Float
   {
      int id = 0, src = 0;
      Layer at;                          // the floating layer as it was lifted
      std::vector<std::string> tiles;    // the source's pixels before the cut
      std::vector<uint8_t> sel;          // the marquee before the move
      uint64_t docUid = 0;               // the document it floats in
   } sFloat;
bool CanLift(Scene2DNode* doc);
bool LiftSelection(Scene2DNode* doc);
void DropFloat(Scene2DNode* doc);
// Esc during a drag puts everything back and drops the drag's undo step.
// Free transform (Cmd/Ctrl+T): every move, scale and rotate drag until Enter is one undo step, and Esc puts
// the layers back as they were when it began.
inline struct FreeTransform
   {
      Scene2DNode* doc = nullptr;
      std::vector<Layer> before;
      size_t undo0 = (size_t)-1;
      int prevTool = 0;            // the tool to go back to when it ends (Cmd+T works from any tool)
   } sFreeT;
// What a handle drag does inside a free transform (its right-click menu, Photoshop's Edit > Transform).
enum FreeMode { kFreeAny = 0, kFreeScale, kFreeRotate, kFreeSkew, kFreeDistort, kFreePerspective, kFreeModes };
inline int sFreeMode = kFreeAny;
void FreeTransformMenu(Scene2DNode* doc);
bool FreeTransformOn(Scene2DNode* doc);
void BeginFreeTransform(Scene2DNode* doc);
void EndFreeTransform(Scene2DNode* doc, bool keep);
bool CancelOp(Scene2DNode* doc);
bool CropBoxOk();
// The frame the pointer was last over a row that duplicates itself (an effect card, a text style): Shift+D
// goes to that row, not to the layer.
inline int sRowDupFrame = -10;
bool RowDupHovered();
bool RowDupPressed();
void HandleLayerKeys(Scene2DNode* doc, bool cmd, bool shift, bool alt, bool onCanvas);
inline bool sPanelHovered = false;   // pointer anywhere over the 2D View (side panel included)
inline bool gView2DTestCmd = false;
// Spring-loaded tools (Photoshop): a tool key held past a tap and let go puts back the tool there was.
inline ImGuiKey sSpringKey = ImGuiKey_None;
inline int sSpringPrev = 0;
inline double sSpringT = 0.0;
void HandleKeys(Scene2DNode* doc, bool hovered);
float SnapAxis(Scene2DNode* doc, int axis, const float edges[3], const std::vector<int>& moving);
bool PencilOnForeground(const float k[3], const float fg[3]);
bool MixerState3(const float* a, const float* b);
std::string BrushFile();
template <class F> void BrushFields(BrushEngine::Brush& b, F f)
{
   auto i = [&](const char* n, int& v) { float x = (float)v; f(n, &x, 1); v = (int)std::lround(x); };
   auto bo = [&](const char* n, bool& v) { float x = v ? 1.0f : 0.0f; f(n, &x, 1); v = x > tok::view2d_v_limit; };
   i("tip", b.tip); f("size", &b.size, 1); f("hardness", &b.hardness, 1); f("opacity", &b.opacity, 1);
   f("flow", &b.flow, 1); f("spacing", &b.spacing, 1); f("jitter", &b.jitter, 1); f("angle", &b.angle, 1);
   f("roundness", &b.roundness, 1); f("smoothing", &b.smoothing, 1); i("stabiliser", b.stabiliser);
   bo("pencil", b.pencil); bo("autoErase", b.autoErase); bo("pressureSize", b.pressureSize); bo("pressureOpacity", b.pressureOpacity);
   f("sizeCurveMid", &b.sizeCurveMid, 1); f("opacityCurveMid", &b.opacityCurveMid, 1); i("fadeSize", b.fadeSize); i("fadeOpacity", b.fadeOpacity);
   i("mode", b.mode); bo("lockAlpha", b.lockAlpha); bo("follow", b.follow); f("taperIn", &b.taperIn, 1);
   f("taperOut", &b.taperOut, 1); f("sizeJitter", &b.sizeJitter, 1); f("opacityJitter", &b.opacityJitter, 1);
   f("hueJitter", &b.hueJitter, 1); f("satJitter", &b.satJitter, 1); f("valJitter", &b.valJitter, 1);
   i("range", b.range); bo("sampleAll", b.sampleAll); i("relief", b.relief); i("tines", b.tines);
   i("material", b.material); i("profile", b.profile); f("depth", &b.depth, 1); f("lightAz", &b.lightAz, 1);
   f("lightEl", &b.lightEl, 1); i("grain", b.grain); f("grainScale", &b.grainScale, 1); f("grainDepth", &b.grainDepth, 1);
   i("grainMode", b.grainMode); i("dualTip", b.dualTip); f("dualScale", &b.dualScale, 1); f("dualScatter", &b.dualScatter, 1);
   i("colorAlong", b.colorAlong); f("colorB", b.colorB, 3); f("colorPeriod", &b.colorPeriod, 1); f("wet", &b.wet, 1);
   f("refill", &b.refill, 1);
   // Retouch and dab settings (the wiring audit found them unsaved: a preset lost them on reload).
   f("sourceRotate", &b.sourceRotate, 1); f("sourceScale", &b.sourceScale, 1); bo("sourceFlipX", b.sourceFlipX);
   bo("sourceFlipY", b.sourceFlipY); i("sourceBlend", b.sourceBlend); bo("protectHue", b.protectHue);
   i("sharpMode", b.sharpMode); i("smudgeMode", b.smudgeMode); i("spongeMode", b.spongeMode); f("keyTolerance", &b.keyTolerance, 1); bo("protectFg", b.protectFg); bo("bgContiguous", b.bgContiguous);
   bo("wetEdges", b.wetEdges); bo("autoClean", b.autoClean); bo("autoLoad", b.autoLoad); f("accumulation", &b.accumulation, 1);
   f("accumJitter", &b.accumJitter, 1); f("hardJitter", &b.hardJitter, 1); f("angleJitter", &b.angleJitter, 1);
   f("roundJitter", &b.roundJitter, 1); f("scatterY", &b.scatterY, 1);
   bo("oneEuro", b.oneEuro); bo("catchUp", b.catchUp); f("pressureCurve", &b.pressureCurve, 1);
   bo("tiltSize", b.tiltSize); bo("tiltAngle", b.tiltAngle); bo("tiltRound", b.tiltRound);
   bo("projection", b.projection); bo("pose", b.pose); bo("posePressureOn", b.posePressureOn); bo("poseTiltXOn", b.poseTiltXOn);
   bo("poseTiltYOn", b.poseTiltYOn); bo("poseRotOn", b.poseRotOn); f("posePressure", &b.posePressure, 1); f("poseTiltX", &b.poseTiltX, 1);
   f("poseTiltY", &b.poseTiltY, 1); f("poseRot", &b.poseRot, 1);
   f("airbrushRate", &b.airbrushRate, 1); f("patternScale", &b.patternScale, 1); bo("patternAligned", b.patternAligned);
   bo("impressionist", b.impressionist); bo("protectTexture", b.protectTexture);
   bo("wrap", b.wrap); f("wetJitter", &b.wetJitter, 1); f("refillJitter", &b.refillJitter, 1); bo("spacingOff", b.spacingOff);
}
std::string BrushText();
void LoadBrushes();
void SaveBrushesIfChanged();
// Saved brush presets (Photoshop's New Brush Preset): the user's own, kept between runs in the support folder as
// "preset <b|e> <name>" lines, each followed by its "<field> <values>" lines (the same fields as the tool settings).
// What a saved preset brings back when picked (Photoshop's New Brush Preset boxes): Capture Brush Size, Include
// Tool Settings (mode, opacity, flow, pressure buttons) and Include Color. Without the first two the tool keeps its own.
struct UserPreset { std::string name; BrushEngine::Brush brush; bool erase = false; bool capSize = true, capTool = true, capColour = false; };
inline std::vector<UserPreset> sUserPresets;
inline bool sSaveCapSize = true, sSaveCapTool = true, sSaveCapColour = false;   // the boxes for the next Save
inline int sUserPick = -1, sUserPickErase = -1;   // the saved preset the brush / eraser came from
inline bool sUserLoaded = false;
std::string UserPresetFile();
std::string UserPresetText();
void ParseUserPresets(const std::string& text);
void LoadUserPresets();
void SaveUserPresets();
int SaveUserPreset(const BrushEngine::Brush& b, bool erase);
bool RenameUserPreset(int i, std::string name);
// Rename Preset: a built-in preset renamed becomes a saved one under the new name (PhotoCraft: it is the user's then).
struct PresetRenameAsk { bool open = false; int user = -1; BrushEngine::Brush brush; bool erase = false; std::string name; };
inline PresetRenameAsk sPresetRename;
int RenamePreset(int user, const BrushEngine::Brush& b, bool erase, const std::string& name);
void PresetRenameDialog();
void PickUserPreset(int i, BrushEngine::Brush& b);
void StepPreset(int dir);
// Patterns (Photoshop's Pattern presets): the built-in tiles, then those made with Define Pattern this session.
struct PatternTile { std::string name; int w = 0, h = 0; std::vector<uint8_t> rgba; uint64_t key = 0; };
inline std::vector<PatternTile> sPatterns;
inline int sPatternPick = 0;
inline uint64_t sPatternKeys = 0;
std::vector<PatternTile>& Patterns();
bool DefinePattern(Scene2DNode* doc);
bool DefineBrushPreset(Scene2DNode* doc);
void UsePattern(Scene2DNode* doc);
void InitBrushes();
// Retouch tools share one brush; the tool picks what it does to the pixels.
inline BrushEngine::Brush sRetouch = []()
{
   BrushEngine::Brush b;
   b.size = tok::view2d_size;
   b.hardness = 0.4f;
   b.opacity = tok::view2d_opacity;
   b.spacing = tok::view2d_spacing;
   return b;
}();
inline ImVec2 sCloneSrc(0, 0), sCloneOffset(0, 0), sCloneAnchor(0, 0);
inline bool sHaveCloneSrc = false, sCloneOffsetSet = false;
// The document and layer the source was Alt-clicked on: painting in another document clones from them.
inline uint64_t sCloneDocUid = 0;
inline int sCloneLayer = 0;
const char* ShapeDrawName(int shapeKind, bool tool);   // defined with the history names below
unsigned char* LoadPngFile(const std::string& path, int* w, int* h, int* c);
bool CloneExternal(Scene2DNode* doc, bool sampleAll);
// Paint mixer: the brush with wet paint; selection brush: paints the selection.
inline BrushEngine::Brush sMixer = []()
{
   BrushEngine::Brush b;
   b.size = tok::view2d_size;
   b.wet = 0.6f;
   b.refill = 0.1f;
   return b;
}();
inline BrushEngine::Brush sSelBrush = []()
{
   BrushEngine::Brush b;
   b.size = tok::view2d_size;
   b.hardness = 0.8f;
   return b;
}();
inline float sBlemishSize = tok::view2d_blemish_size;      // blemish removal: the spot's width, document px
inline int sStyleFrom = 0;              // style picker: the layer whose style is held
inline ImVec2 sMeasureA(0, 0), sMeasureB(0, 0);
inline bool sMeasureOn = false;
inline bool sMarqueeCentre = false, sMarqueeAA = true;
// Mesh warp: the layer, its pixels when the warp began, and the grid as moved.
inline int sMeshId = 0, sMeshPoint = -1;
inline std::vector<std::string> sMeshFrom, sMeshStored;
inline std::vector<std::string> sMeshMaskFrom, sMeshMaskStored;   // its pixel mask's tiles, kept the same way
inline Scene2DNode::WarpGrid sMeshG, sMeshG0;   // the grid as pulled, and where its points sat when the warp began
inline int sMeshSplit = -1;            // a Split / Remove Split armed for the next click (Scene2DNode::WarpSplit), -1 none
inline ImVec2 sMeshGrab;               // the held point minus the mouse at the press: the point moves by the drag, not to it
BrushEngine::Brush& ToolBrush();
float PenNow(Scene2DNode* doc = nullptr);
int SelOpFor(const ImGuiIO& io);
void RunRemove(Scene2DNode* doc);
bool MaskEditing();
bool MaskTargeted(const Layer* a);
int PaintTarget(Scene2DNode* doc, int& target, bool make);
bool PaintRefused(Scene2DNode* doc);
inline int sRasterAsk = 0;             // the text or vector layer a pixel tool was tried on
inline ImVec2 sRasterAskMn, sRasterAskMx; // last frame's chip rect: the canvas under it gives the click to the chip
inline double sRasterAskAt = 0.0;
int LayerUnder(Scene2DNode* doc, int id);
bool ApplyAdjustmentBelow(Scene2DNode* doc, int adjId);
bool MatchColorFrom(Scene2DNode* doc, int layerId, Scene2DNode* src, float fade = 0.0f, bool neutralize = false);
void RasterizeLayer(Scene2DNode* doc, int id);
bool EnsurePixels(Scene2DNode* doc);
unsigned BrushThumb(int i);
void DrawRasterAsk(Scene2DNode* doc);
bool FillFromHistory(Scene2DNode* doc, float opacity);
void DrawFillDialog(Scene2DNode* doc);
bool FillFromHistory(Scene2DNode* doc, float opacity);
uint64_t UidOf(const Scene2DNode* doc);
// History Options > Make Layer Visibility Changes Undoable off: a layer's eye changes the document but is no
// step, and stepping through History keeps it. Each such eye is kept here (document uid -> layer -> shown) and laid
// back over whatever state Undo or Redo brings back; a snapshot gone to takes its own eyes.
inline std::map<uint64_t, std::map<int, bool>> sUnrecordedVis;
void SetLayerVisible(Scene2DNode* doc, Layer* l, bool on, const char* label);
std::string DocName();
void EnsureFirstSnapshot(Scene2DNode* doc);
bool GoToSnapshot(Scene2DNode* doc, int i);
// New Snapshot: asks for a name first when History Options say so (or Alt is held, as in Photoshop).
inline std::string sSnapName;
inline bool sSnapNameOpen = false, sSnapReplace = false;
bool BeginNewSnapshot(Scene2DNode* doc, bool alt);
void SnapshotsMenu(Scene2DNode* doc);
// The New Snapshot dialog: a name, and Replace for a snapshot already of that name.
// Layer > New > Group from Layers: Photoshop's dialog (name, colour, mode, opacity), one step; the group starts closed.
inline bool sGroupAsk = false;
inline Scene2DNode::GroupOptions sGroupOpts;
bool TransferFx(Scene2DNode* doc, int from, int to, int effect, bool copy);
int GroupFromLayers(Scene2DNode* doc, const Scene2DNode::GroupOptions& o);
void GroupOptionsDialog(Scene2DNode* doc);
void SnapshotNameDialog(Scene2DNode* doc);
void SelectionMenu(Scene2DNode* doc);
std::string FreePathName(Scene2DNode* doc);
void PathsMenu(Scene2DNode* doc);
int RasterCopy(Scene2DNode* doc, int id);
void LivePixelCopy(Scene2DNode* doc);
BrushEngine::Brush EraseLocked(Scene2DNode* doc, int id, int target, BrushEngine::Brush b);
bool PatchApply(Scene2DNode* doc, int id, float dx, float dy);
Scene2DNode::CamParams CamParamsNow(float dx, float dy);
bool CamApply(Scene2DNode* doc, Scene2DNode::CamParams p);
void CamDropPreview();
void CamEnd(bool ok);
void CamPreviewTick(Scene2DNode* doc);
void BeginStroke(Scene2DNode* doc, ImVec2 at, bool line);
bool SnapNow(Scene2DNode* doc, bool exact);
void ShapeSnapTrack(Scene2DNode* doc);
void EndStroke(Scene2DNode* doc);
bool BucketNow(Scene2DNode* doc, int id, ImVec2 at, bool sampleAll);
void FillAt(Scene2DNode* doc, ImVec2 at);
void GradientTo(Scene2DNode* doc, ImVec2 a, ImVec2 b);
void ClosePoly(Scene2DNode* doc);
// Recent colours: the last ten painted or filled with, newest first (this session). Swatches: the ones kept,
// saved with the panel settings as "rrggbb,rrggbb,...".
struct Rgb
{
   float c[3];
};
inline std::vector<Rgb> sRecentCols;
bool SameColour(const float* a, const float* b);
void NoteColourUsed(const float* c);
std::vector<Rgb> Swatches();
void SetSwatches(const std::vector<Rgb>& list);
int SwatchStrip(const char* id, const std::vector<Rgb>& list, bool addChip, int* removed);
void SwapColours();
void DefaultColours();
// The brush outline at its real size, and the hardness inside it.
const char* ToolGlyph(int tool);
void DrawToolCursor(ImDrawList* dl, ImVec2 mouse);
// Predicted points: the last two pen samples carried 8 ms ahead and drawn in the paint colour, so the line
// reaches the pen instead of trailing it by a frame. Only a picture: the next real sample replaces it.
inline float sPen[2][3] = {};   // doc x, y, ms; [1] is the newest
inline int sPenN = 0;
void NotePenSample(ImVec2 at);
void DrawPredicted(Scene2DNode* doc, ImDrawList* dl);
void DrawBrushCursor(ImDrawList* dl, ImVec2 mouse);
void ToggleQuickMask(Scene2DNode* doc);
void ToggleMaskView(Scene2DNode* doc);
int MaskViewLayer(Scene2DNode* doc);
void HandlePixelKeys(Scene2DNode* doc, bool cmd, bool shift);
// ---- canvas ----------------------------------------------------------
// The 8 handles of one layer's box, as box fractions.
const float kHandleAt[8][2] = { { 0, 0 }, { 0.5f, 0 }, { 1, 0 }, { 1, 0.5f }, { 1, 1 }, { 0.5f, 1 }, { 0, 1 }, { 0, 0.5f } };
// What the transform box frames, in the layer's own box px: x0, y0, x1, y1. A paint layer's box is its painted
// pixels (transparent ones don't count, as in Photoshop), so a small cut-out on a big layer gets a small box. Any
// other layer, or an empty / warped / 3D / cropped one, is its whole box. Kept per layer and tiles (reads back).
// Marching ants drawn on the screen, 1 px at any zoom (Photoshop, Affinity): the selection's edge in the visible part
// of the document, joined into runs, drawn white with black dashes that march. False when the texture overlay
// should draw instead (zoomed out, a live selection-brush stroke, or an edge too busy to draw as lines).
// Menu actions defined further down, used by the canvas menu.
void TransformSubMenu(Scene2DNode* doc);
void CropToSelection(Scene2DNode* doc);
void TrimDocument(Scene2DNode* doc);
bool TrimByCornerColour(Scene2DNode* doc, bool bottomRight);
void SelectLayerPixels(Scene2DNode* doc, int id, int op);
bool DrawScreenAnts(ImDrawList* dl, Scene2DNode* doc);
bool ContentRect(Scene2DNode* doc, const Layer& l, float r[4]);
void ContentCorners(Scene2DNode* doc, const Layer& l, float c[8]);
void HandlePoint(Scene2DNode* doc, const Layer& l, float fx, float fy, ImVec2& out);
int HoverHandle(Scene2DNode* doc, const Layer& l, ImVec2 mouse);
void BeginOp(Scene2DNode* doc, int kind, ImVec2 mouse, const char* undo);
bool GroupTarget(Scene2DNode* doc);
int OuterGroup(Scene2DNode* doc, int id);
ImVec2 GroupHandlePoint(Scene2DNode* doc, const float lo[2], const float hi[2], int i);
int HoverGroupHandle(Scene2DNode* doc, ImVec2 mouse);
void PlaceInGroup(Scene2DNode* doc, Layer& l, const Layer& b, float kx, float ky, float turnDeg, ImVec2 fix);
void ScaleGroup(Scene2DNode* doc, ImVec2 mouse);
void RotateGroup(Scene2DNode* doc, ImVec2 mouse);
bool Flippable(const Layer& l);
bool PivotBounds(Scene2DNode* doc, float lo[2], float hi[2]);
void FlipSelection(Scene2DNode* doc, bool vertical);
void TurnSelection(Scene2DNode* doc, float deg);
bool CanWarp(Scene2DNode* doc);
void WarpActive(Scene2DNode* doc, ImVec2 mouse);
bool MeshRestFit(Scene2DNode* doc, const Layer& l, Scene2DNode::WarpGrid& out);
bool NearMeshHandle(Scene2DNode* doc, ImVec2 mouse);
void MeshPress(Scene2DNode* doc, ImVec2 mouse);
void MeshDrag(Scene2DNode* doc);
void MeshRelease(Scene2DNode* doc);
void DrawToolOverlays(Scene2DNode* doc, ImDrawList* dl, ImU32 ink, ImU32 shade);
void ScaleActive(Scene2DNode* doc, ImVec2 mouse);
void RotateActive(Scene2DNode* doc, ImVec2 mouse);
// ---- the 3D gizmo (3D layers) -----------------------------------------
constexpr unsigned kGizmoHex[3] = { 0xFF3352, 0x8BDC00, 0x2890FF };   // the 3D View's axis colours
constexpr float kGizmoPx = tok::view2d_gizmo_px;
bool GizmoScreen(Scene2DNode* doc, const float p[3], ImVec2& out);
void GizmoAxes(Scene2DNode* doc, const Layer& l, int mode, float ax[3][3]);
float GizmoLen(Scene2DNode* doc, const Layer& l);
bool GizmoPoint(Scene2DNode* doc, const float at[3], const float dir[3], ImVec2 c, float sizePx, ImVec2& out);
float SegDist2D(ImVec2 p, ImVec2 a, ImVec2 b);
int DrawGizmo3D(ImDrawList* dl, Scene2DNode* doc, const Layer& l, ImVec2 mouse, int held);
void DragGizmo3D(Scene2DNode* doc, ImVec2 mouse);
void DragOutline(Scene2DNode* doc, ImVec2 mouse);
void MoveSelection(Scene2DNode* doc, ImVec2 mouse);
void DrawCheckerTurned(ImDrawList* dl, Scene2DNode* doc);
void DrawChecker(ImDrawList* dl, ImVec2 a, ImVec2 b);
float RulerStep();
void DrawRulers(ImDrawList* dl, Scene2DNode* doc, ImVec2 mn, ImVec2 mx);
int HoverGuide(Scene2DNode* doc, ImVec2 mouse, int& axis);
// The marquee's far corner under its Ratio: free, a fixed shape (width leads), or a fixed size in px.
ImVec2 MarqueeEnd(ImVec2 a, ImVec2 b);
ImVec2 MarqueeStart(ImVec2 a, ImVec2 e);
ImVec2 MarqueeEnd(ImVec2 a, ImVec2 b);
float CropRatio(Scene2DNode* doc);
void FitCropRatio(Scene2DNode* doc);
ImVec2 CropTurn(float x, float y, float deg);
ImVec2 CropScreen(Scene2DNode* doc, float x, float y);
inline std::string sCropNote;   // why the last Perspective Crop could not apply
bool ApplyCrop(Scene2DNode* doc);
void StartCropQuad();
ImVec2 QuadAt(float s, float t);
bool InsideQuad(ImVec2 p);
float StraightenAngle(float ax, float ay, float bx, float by);
void DrawCropOverlay(ImDrawList* dl, Scene2DNode* doc);
int HoverCropHandle(Scene2DNode* doc, ImVec2 mouse);
void DragCrop(Scene2DNode* doc, ImVec2 mouse);
// ---- vector and text tools ----------------------------------------------
using Shape = Scene2DNode::Shape;
inline Shape sStyle;                   // what the next drawn item gets
inline bool sShapePathMode = false;    // Photoshop's Path tool mode: a drawn shape goes into the Work Path, no layer
inline bool sLockScale = true;         // Transform tab: W and H % move together
inline int sShapeKind = 0;             // 0 rectangle, 1 rounded, 2 ellipse, 3 polygon, 4 star, 5 line, 6 triangle
const char* const kKinds[] = { "Rectangle", "Rounded", "Ellipse", "Polygon", "Star", "Line", "Triangle" };
constexpr int kShapeKinds = (int)std::size(kKinds);
// Edit > Define Custom Shape (Photoshop's custom shapes): a picked path kept, fitted to its box (pts 0..1), between
// runs in the support folder; the Shape tool lists them after the built-in kinds (sShapeKind = kShapeKinds + i).
struct CustomShape { std::string name; std::vector<float> pts; bool closed = true; };
inline std::vector<CustomShape> sCustomShapes;
inline bool sCustomLoaded = false;
std::string CustomShapeFile();
std::vector<CustomShape>& CustomShapes();
void SaveCustomShapes();
int DefineCustomShape(const Scene2DNode::Shape& s);
void FitCustomShape(const CustomShape& c, Scene2DNode::Shape& s);
int CustomKind();
inline int sVecTarget = 0;             // 0 the layer's items, 1 its vector mask
inline int sItem = -1, sItemLayer = 0; // the picked item and the layer it is in
inline int sPenItem = -1;              // the open path the pen adds to
inline int sAnchor = -1, sPart = 0;    // node tool: 0 anchor, 1 in handle, 2 out handle, 3 box corner, 4 the whole item, 5 curve segment
inline float sSegT = 0.5f;             // t along segment for segment bend / split insertion
inline Shape sItem0;                   // the item as the drag began
inline std::string sFont;
inline float sTextSize = 0.0f, sLeading = 1.2f, sTracking = 0.0f;
inline int sTextAlign = 0;
inline bool sBold = false, sItalic = false, sUnder = false, sCaps = false;
inline float sTextC[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
inline bool sTextFocus = false;
inline std::string sTextBuf;           // grows with the text
inline size_t sTextSelLo = std::string::npos;   // the editor's caret / selection start last frame (bytes), for styled runs
inline size_t sTextSelA = 0, sTextSelB = 0;     // the editor's selection (bytes); empty = none
inline bool sTextStep = false;         // editing an existing text: the undo step waits for the first keystroke
inline bool sTextNew = false;          // the text layer was made by this edit
inline size_t sTextUndo0 = 0;          // the undo depth before "New text", dropped again when nothing is typed
inline bool sTypeMask = false;         // Type Mask: the typed text becomes the selection when the edit ends
inline bool sTypeVertical = false;     // Vertical Type: new type layers stack their letters in columns
inline int sTypeMaskOp = 0;            // how it combines (Scene2DNode::SelOp, from the click's modifiers)
inline ImVec2 sEditMn(0, 0), sEditMx(0, 0);
bool VectorTool(int t);
std::vector<Shape>* Items(Layer* l);
Shape* PickedItem(Scene2DNode* doc);
bool ShapeItemToWorkPath(Scene2DNode* doc);
Layer* DrawTarget(Scene2DNode* doc);
ImVec2 BoxPt(Scene2DNode* doc, const Layer& l, ImVec2 p);
ImVec2 BoxScreen(Scene2DNode* doc, const Layer& l, float bx, float by);
bool VectorBounds(const Layer& l, float lo[2], float hi[2]);
void TakeForeground();
void CopyStyle(const Shape& from, Shape& to);
void DragShape(Scene2DNode* doc, ImVec2 mouse);
void FinishPen(Scene2DNode* doc);
void PenClick(Scene2DNode* doc, ImVec2 mouse);
void PenDrag(Scene2DNode* doc, ImVec2 mouse);
int HitItem(Scene2DNode* doc, const Layer& l, const std::vector<Shape>& items, ImVec2 mouse, int& anchor, int& part);
void NodeClick(Scene2DNode* doc, ImVec2 mouse);
void NodeDrag(Scene2DNode* doc);
void DrawVectorOverlay(ImDrawList* dl, Scene2DNode* doc, ImVec2 mouse, bool hovered);
void EndTextEdit(Scene2DNode* doc);
void BeginTextEdit(Scene2DNode* doc, int id);
void TextClick(Scene2DNode* doc, ImVec2 mouse);
void TextRelease(Scene2DNode* doc, ImVec2 mouse);
// Where the caret and the selection sit, in the layer's box (document px). Lines are the typed ones; text is
// measured by drawing it in the layer's own style, so the caret follows the real glyphs.
inline struct TextMarks
{
   std::string key;
   float caret[3] = { 0, 0, 0 };            // x, y0, y1
   std::vector<std::array<float, 4>> sel;   // x0 y0 x1 y1 per line
} sTextMarks;
float TextRunWidth(Scene2DNode* doc, const Layer& l, const std::string& run);
const char* ShapeDrawName(int shapeKind, bool tool);
const char* RadiusEditName(const Shape* picked);
void UpdateTextMarks(Scene2DNode* doc, const Layer& l, float bw, float bh, int cursor, int selA, int selB);
void TypeStyleList(Scene2DNode* doc, Layer* l, bool para);
// Typing happens in a field under the text; the picture above updates as you type.
// Type menu (Photoshop's): OpenType, Numerals, Stylistic Sets, size keys, glyphs, Lorem Ipsum, fonts, spelling.
// The range is the editor's selection while typing, else the whole text.
inline std::set<std::string> sSpellIgnore;
void TypeRange(const Layer* l, size_t& a, size_t& b);
// The Type menu's submenus and their parents (Photoshop Type > OpenType > Numerals / Stylistic Sets): the menu is
// drawn from these names, and the self-test reads the paths back.
const char* const kTypeSubs[][2] = { { "Type", "" }, { "OpenType", "Type" }, { "Numerals", "OpenType" }, { "Stylistic Sets", "OpenType" }, { "Anti-Alias", "Type" } };
std::string TypeMenuPath(const char* leaf);
void TypeMenu(Scene2DNode* doc);
void DrawTextEditor(Scene2DNode* doc);
bool HandleVectorKeys(Scene2DNode* doc);
// ui-content-begin: 2D canvas: the document and its on-canvas guides, handles and cursors
void LiveSelDialogs(Scene2DNode* doc);
void LiveClose(Scene2DNode* doc, bool keep);
bool RangeClick(Scene2DNode* doc, ImVec2 at, bool add, bool sub);
void LivePreview(Scene2DNode* doc);
void LiveOpen(Scene2DNode* doc, int which);
bool V2DepthTick(Scene2DNode* doc);
void DrawCanvas(Scene2DNode* doc, ImVec2 size);
// ui-content-end
// Between two groups of a bar: space_2, a 1 px hairline as tall as the chips' inner area, space_2 (Photopea's divider).
// The context bar's group ends (each BarDivider), from the bar's left edge, gathered while sBarCutting: a bar too
// wide for its room is cut on one of last frame's, so it never shows half a chip.
inline std::vector<float> sBarCuts, sBarCutsPrev;
inline bool sBarCutting = false;
inline float sBarCutX0 = 0.0f;
void BarDivider();
void BarSlider(const char* id, float* v, float lo, float hi, const char* fmt, float w = 0.0f);
void SelOpChips(const char* idBase);
void SelModChips(Scene2DNode* doc);
// A tool's less-used settings: one icon at the bar's end opens them as a vertical form (label, well), the way
// Photoshop's brush settings sit behind one button. Bars keep only the everyday controls, so none overflows.
// A More.. form: panel rows (PanelKit::Row() tall, kRowGap apart), a 150 px well column, capped height with a scroll.
// A More.. form is folded into sections: a header click folds its rows, remembered per header. The More*
// rows below draw nothing while their section is folded (sMoreOpen), so the popover stays short.
inline bool sMoreOpen = true;
// A settings form: compact density and a label column. In a settings window (SettingsWindow::Draw) its rows are
// laid out by the window's adaptive form: a row with its own label spans the window, its field filling the rest;
// Pairs blocks (and, with `grid`, every short row) are cells whose columns follow the window's width and their
// count. Nothing here is a fixed width or column count. Outside a window (a popover) it is the compact strip.
struct MoreRows
{
   float keepW, keepL;
   bool keepForm;
   UiDensity::Compact compact;   // declared after keep*: ends (pops) before they are restored, in this popup
   std::optional<PanelKit::GridScope> outer;
   explicit MoreRows(bool grid = false) : keepW(sFieldW), keepL(sLabelW), keepForm(sInForm)
   {
      sLabelW = UiDensity::M().label + tok::space_4;   // "Accumulation" at compact text fits
      sInForm = PanelKit::Fit().on;
      if (sInForm)
      {
         sFieldW = std::max(tok::floating_field_min_w, ImGui::GetCursorPosX() + Ui::AvailW() - sLabelW);
         if (grid)
            outer.emplace(PanelKit::GridScope::Adaptive{});
      }
      else
         sFieldW = SettingsWindow::Width() - sLabelW - tok::view2d_field_w_ratio * ImGui::GetStyle().WindowPadding.x; // padding both sides
   }
   ~MoreRows()
   {
      outer.reset();
      compact.End();
      sFieldW = keepW;
      sLabelW = keepL;
      sInForm = keepForm;
   }
};
struct MorePopupScope
{
   MorePopupScope() { ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, std::max(tok::view2d_sel_mod_chips_min, ImGui::GetMainViewport()->Size.y * tok::view2d_more_popup_scope_ratio))); }
};
// The chip opens a settings window, not a popover: it stays open while you paint and closes like any floating
// window (its close button, Esc, or the chip again). The window sits under the chip, right edges aligned.
template <class F> void BarMore(const char* id, F&& body)
{
   const std::string key = std::string("v2dmore/") + id;
   const bool open = SettingsWindow::IsOpen(key);
   const std::string chip = std::string(L("More..")) + id;
   if (TextChip(chip.c_str(), open, T("More settings")))
      SettingsWindow::Toggle(key);
   const ImVec2 chipMn = ImGui::GetItemRectMin();
   const ImVec2 chipMx = ImGui::GetItemRectMax();
#ifdef IMGUI_ENABLE_TEST_ENGINE
   View2DMoreProbe& probe = View2DMoreProbes()[id];
   probe.frame = ImGui::GetFrameCount();
   probe.chipMn = ImGui::GetItemRectMin();
   probe.chipMx = chipMx;
   probe.open = false;
#endif
   SettingsWindow::Draw(key, T("Settings"), ImVec2(chipMx.x, chipMx.y + tok::space_1), [&]()
   {
      {
         MoreRows rows(true); // pops its style vars here, while the window is still current
         sMoreOpen = true;
         body();
         sMoreOpen = true;
      }
#ifdef IMGUI_ENABLE_TEST_ENGINE
      probe.open = true;
      probe.winW = ImGui::GetCurrentWindow()->Size.x;
      probe.contentW = ImGui::GetCurrentWindow()->ContentSize.x;
      probe.winPos = ImGui::GetCurrentWindow()->Pos;
      probe.winH = ImGui::GetCurrentWindow()->Size.y;
      probe.fitW = SettingsWindow::Fits()[key].fitW;
      probe.barBottom = chipMx.y;
#endif
   }, chipMn.y);
}
void MoreHeader(const char* text, bool first = false, bool startOpen = true);
void MorePct(const char* label, float* v, float lo, float hi);
void MoreSlider(const char* label, float* v, float lo, float hi, const char* fmt);
void MoreCheck(const char* label, bool* v);
bool BarCombo(const char* id, int* v, const char* const* names, int n, float w);
bool MoreCombo(const char* label, int* v, const char* const* names, int n);
void DrawTraceDialog(Scene2DNode* doc);
// ---- Select and Mask, Color Range ----------------------------------------------------------------------------
// Each is a settings window off a chip on every selection tool's bar. Opening one keeps the selection as it was
// and reads the picture once; every change redraws the selection on the canvas; OK makes it one undo step,
// Cancel (or the window's close button) puts the old selection back.
const char* const kLiveKeys[5] = { "", "v2drefine", "v2drange", "v2ddepth", "v2dfocus" };
void LivePreview(Scene2DNode* doc);
void LiveClose(Scene2DNode* doc, bool keep);
void LiveOpen(Scene2DNode* doc, int which);
bool RangeClick(Scene2DNode* doc, ImVec2 at, bool add, bool sub);
void OkCancel(Scene2DNode* doc);
void RefineRows(Scene2DNode* doc);
void RangeRows(Scene2DNode* doc);
void DepthRows(Scene2DNode* doc);
void FocusRows(Scene2DNode* doc);
void LiveSelDialogs(Scene2DNode* doc);
void MaterialRows(BrushEngine::Brush& b);
void BrushSourceRows(Scene2DNode* doc);
void PatternCombo(Scene2DNode* doc);
void MatchChips();
void SymmetryChip(Scene2DNode* doc);
void DrawPixelBar(Scene2DNode* doc);
void DrawVectorBar(Scene2DNode* doc);
// ---- font picker -----------------------------------------------------
// Each family's name drawn in its own face: rendered once by the OS text engine, cached as a small white
// texture tinted at draw time. A few new ones a frame, so opening the list never stalls.
struct FontFace { GLuint tex = 0; float w = 0.0f, h = 0.0f, base = 0.0f; bool tried = false; };
inline std::map<std::string, FontFace> sFaces;
inline std::vector<std::string> sRecentFonts;   // last 5 picked, newest first
bool InkBox(const std::vector<unsigned char>& px, int w, int h, int& x0, int& y0, int& x1, int& y1);
const FontFace* FaceFor(const std::string& fam, int& budget);
bool FontRow(const std::string& fam, const char* shownName, bool cur, int& budget);
void NoteRecentFont(const std::string& fam);
void DimHeader(const char* text);
// Font dropdown: search, Recent, All fonts (12 rows, scrolls), Add font... Hovering a row previews it on the
// layer; Esc or a click outside puts the old font back.
template <class Undo>
   bool FontPicker(const char* id, std::string& font, float width, Undo&& undo)
   {
      const auto& fonts = Platform::AvailableFontFamilies();
      static std::string sFontOrig;
      static std::string sOpenId;
      static char sFontFind[64] = "";
      const bool openHere = sOpenId == id;
      auto nameOf = [](const std::string& f) { return f.empty() ? std::string(T("Default")) : f; };
      bool changed = false;
      ImGui::SetNextItemWidth(width);
      ImGui::SetNextWindowSizeConstraints(ImVec2(tok::view2d_window_w_lg, 0.0f), ImVec2(tok::view2d_window_w_lg, MenuParts::ListMaxH(MenuParts::kMaxListRows + tok::view2d_font_picker_gap)));
      if (MenuParts::BeginCombo(id, nameOf(openHere ? sFontOrig : font).c_str(), ImGuiComboFlags_HeightLargest))
      {
         // The bar's tile padding stops here: the search field and rows are the side panel's size.
         Ui::PushFramePad(ImVec2(tok::space_2, std::max(tok::view2d_font_picker_min, (SideChip() - ImGui::GetFontSize()) * 0.5f)));
         if (!openHere)
         {
            sOpenId = id;
            sFontOrig = font;
            sFontFind[0] = 0;
            UiInteract::FocusHere();
         }
         ImGui::SetNextItemWidth(-1.0f);
         FieldWell::InputText("##fontfind", sFontFind, sizeof(sFontFind));
         if (sFontFind[0] == 0)
         {
            const ImVec2 fa = ImGui::GetItemRectMin();
            const ImVec4 t = ImGui::GetStyleColorVec4(ImGuiCol_Text);
            // ui-content-begin: 2D canvas: the font's own sample
            ImGui::GetWindowDrawList()->AddText(ImVec2(fa.x + ImGui::GetStyle().FramePadding.x, fa.y + ImGui::GetStyle().FramePadding.y),
                                                ImGui::GetColorU32(ImVec4(t.x, t.y, t.z, tok::view2d_font_picker_y)), T("Search"));
            // ui-content-end
         }
         Ui::Spacer(Ui::Space::S0_5);
         std::string want = sFontFind;
         std::transform(want.begin(), want.end(), want.begin(), [](unsigned char c) { return (char)std::tolower(c); });
         const std::string* hovered = nullptr;
         const std::string* picked = nullptr;
         int budget = 6;
         auto isCur = [&](const std::string& f) { return f == sFontOrig; };
         if (want.empty())
         {
            static const std::string kDefault;
            if (FontRow(kDefault, T("Default"), isCur(kDefault), budget))
               picked = &kDefault;
            if (ImGui::IsItemHovered())
               hovered = &kDefault;
         }
         if (want.empty() && !sRecentFonts.empty())
         {
            DimHeader(T("Recent"));
            for (const std::string& f : sRecentFonts)
            {
               if (FontRow(f, f.c_str(), isCur(f), budget))
                  picked = &f;
               if (ImGui::IsItemHovered())
                  hovered = &f;
            }
            DimHeader(T("All fonts"));
         }
         std::vector<int> rows;
         rows.reserve(fonts.size());
         int curRow = -1;
         for (int i = 0; i < (int)fonts.size(); i++)
         {
            if (!want.empty())
            {
               std::string lf = fonts[i];
               std::transform(lf.begin(), lf.end(), lf.begin(), [](unsigned char c) { return (char)std::tolower(c); });
               if (lf.find(want) == std::string::npos)
                  continue;
            }
            if (isCur(fonts[i]))
               curRow = (int)rows.size();
            rows.push_back(i);
         }
         const float rowH = MenuParts::kRow;
         // Default and Recent rows come out of the list's 12, so the whole popup stays one dropdown tall.
         const int extra = want.empty() ? 1 + (sRecentFonts.empty() ? 0 : (int)sRecentFonts.size() + tok::view2d_extra_inset) : 0;
         const int listRows = std::clamp(MenuParts::kMaxListRows - extra, 6, MenuParts::kMaxListRows);
         const float listH = std::min((float)rows.size(), (float)listRows) * rowH;
         // The list spans the popup edge to edge with the popup's own side padding, so its rows, washes and text
         // line up with Add font... below (a bare child put the text against its left edge).
         {
            ImGuiWindow* pw = ImGui::GetCurrentWindow();
            ImGui::SetCursorScreenPos(ImVec2(pw->Pos.x, ImGui::GetCursorScreenPos().y));
            Ui::PushWindowPad(ImVec2(MenuParts::kInset + MenuParts::kTextInset, 0.0f));
         }
         ImGui::BeginChild("##fontlist", ImVec2(ImGui::GetCurrentWindow()->Size.x, std::max(rowH, listH)), ImGuiChildFlags_AlwaysUseWindowPadding,
                           ImGuiWindowFlags_NoBackground);
         ImGui::PopStyleVar();
         if (ImGui::IsWindowAppearing() && curRow >= 0)
            ImGui::SetScrollY(std::max(0.0f, curRow * rowH - listH * tok::view2d_font_picker_ratio));
         ImGuiListClipper clip;
         clip.Begin((int)rows.size(), rowH);
         while (clip.Step())
            for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++)
            {
               const std::string& f = fonts[rows[r]];
               if (FontRow(f, f.c_str(), isCur(f), budget))
                  picked = &f;
               if (ImGui::IsItemHovered())
                  hovered = &f;
            }
         EndChildSafe();
         MenuParts::Separator();
         std::string added;
         bool add = false;
         if (MenuParts::Choice(L("Add font...##fontadd"), false))
         {
            for (const std::string& path : Platform::OpenFilesDialog(T("Add font"), { "ttf", "otf", "ttc" }))
               AddUserFont(path, added);
            add = true;
         }
         if (picked != nullptr || add)
         {
            const std::string to = picked != nullptr ? *picked : added;
            font = sFontOrig;
            if ((picked != nullptr || !to.empty()) && to != sFontOrig)
            {
               undo();
               font = to;
            }
            NoteRecentFont(to);
            changed = true;
            sOpenId.clear();
            ImGui::CloseCurrentPopup();
         }
         else
         {
            // Preview: the hovered family on the layer, the original back when the pointer leaves the list.
            const std::string& p = hovered != nullptr ? *hovered : sFontOrig;
            if (font != p)
            {
               font = p;
               changed = true;
            }
         }
         ImGui::PopStyleVar();
         MenuParts::EndCombo();
      }
      else if (openHere)
      {
         // Closed with no pick (Esc, a click outside): back to what it was.
         sOpenId.clear();
         if (font != sFontOrig)
         {
            font = sFontOrig;
            changed = true;
         }
      }
      return changed;
   }
bool JustifyChip(const char* id, bool on, float w = 0.0f);
// Bold, Italic, Underline, All caps: text chips, as every editor's character row.
template <class Undo, class Next>
   bool TextStyleChips(bool* bold, bool* italic, bool* under, bool* caps, Undo&& undo, Next&& next, float chipW = 0.0f)
   {
      bool* const v[4] = { bold, italic, under, caps };
      static const char* const kLabels[4] = { "B##tsb", "I##tsi", "U##tsu", "TT##tsc" };
      static const char* const kTips[4] = { "Bold", "Italic", "Underline", "All caps" };
      bool changed = false;
      for (int i = 0; i < 4; i++)
      {
         if (i > 0)
            next();
         // Cells fill the field column exactly, rounding spread so no chip is more than 1 px off another.
         const float w = chipW > 0.0f ? PanelKit::StripW(sFieldW, tok::view2d_strip_w_n, i) : 0.0f;
         if (TextChip(kLabels[i], *v[i], T(kTips[i]), w))
         {
            undo();
            *v[i] = !*v[i];
            changed = true;
         }
      }
      return changed;
   }
void DrawTextBar(Scene2DNode* doc);
// ---- header and status ----------------------------------------------
// The tools, down the left of the picture as in every image editor, in Photoshop's order and sections
// (Photopea and PhotoCraft keep the same). Under them the foreground / background chips and quick mask.
struct ToolDef { int tool; const char* id; const char* glyph; const char* tip; int section; };
const ToolDef kTools[kToolCount] = {
      { kMove, "##v2dmove", IconsInfinite::ToolMove, "Move (V)", 0 },
      { kPerspective, "##v2dpersp", IconsInfinite::Perspective, "Perspective. Drag a corner", 0 },
      { kMeshWarp, "##v2dmesh", IconsInfinite::MeshWarp, "Mesh warp. Drag a grid point", 0 },
      { kMarquee, "##v2dmarquee", IconsInfinite::Marquee, "Marquee (M)", 1 },
      { kLasso, "##v2dlasso", IconsInfinite::Lasso, "Lasso (L)", 1 },
      { kWand, "##v2dwand", IconsInfinite::Wand, "Magic wand (W)", 1 },
      { kSelBrush, "##v2dselbrush", IconsInfinite::SelBrush, "Selection brush (W). Alt takes away", 1 },
      { kObjectSel, "##v2dobjsel", IconsInfinite::ObjectSel, "Object selection (W). Click an object or drag a box round it", 1 },
      { kCrop, "##v2dcrop", IconsInfinite::Crop, "Crop (C). Enter applies, Esc cancels", 1 },
      { kPick, "##v2dpick", IconsInfinite::Eyedropper, "Eyedropper (I). Alt sets the background", 1 },
      { kStylePick, "##v2dstylepick", IconsInfinite::StylePick, "Style picker (I). Click to take, click to give", 1 },
      { kMeasure, "##v2dmeasure", IconsInfinite::Measure, "Measure (I). Drag a line", 1 },
      { kHeal, "##v2dheal", IconsInfinite::Heal, "Healing brush (J). Alt-click sets the source", 2 },
      { kBlemish, "##v2dblemish", IconsInfinite::Blemish, "Blemish removal (J). Click a spot", 2 },
      { kPatch, "##v2dpatch", IconsInfinite::Patch, "Patch (J). Drag the selection to clean pixels", 2 },
      { kCAMove, "##v2dcamove", IconsInfinite::ContentMove, "Content-aware move (J). Drag the selection; its old place is filled", 2 },
      { kInpaint, "##v2dinpaint", IconsInfinite::Inpaint, "Remove (J). Paint over to remove; a ring takes what it encloses", 2 },
      { kRedEye, "##v2dredeye", IconsInfinite::RedEye, "Red eye (J)", 2 },
      { kBrush, "##v2dbrush", IconsInfinite::Brush, "Brush (B). Alt picks a colour, Shift-click draws a line", 2 },
      { kMixer, "##v2dmixer", IconsInfinite::PaintMixer, "Paint mixer (B). Wet paint", 2 },
      { kColourReplace, "##v2dcolrep", IconsInfinite::ColourReplace, "Colour replacement (B)", 2 },
      { kClone, "##v2dclone", IconsInfinite::CloneStamp, "Clone stamp (S). Alt-click sets the source", 2 },
      { kPatternStamp, "##v2dpatstamp", IconsInfinite::PatternStamp, "Pattern stamp (S). Paints the chosen pattern", 2 },
      { kUndoBrush, "##v2dundobrush", IconsInfinite::UndoBrush, "Undo brush (S). Alt-click sets the state", 2 },
      { kEraser, "##v2derase", IconsInfinite::Erase, "Eraser (E)", 2 },
      { kBgErase, "##v2dbgerase", IconsInfinite::BgErase, "Background eraser (E)", 2 },
      { kFloodErase, "##v2dflooderase", IconsInfinite::FloodErase, "Flood eraser (E)", 2 },
      { kGradient, "##v2dgradient", IconsInfinite::Gradient, "Gradient (G). Drag to draw", 2 },
      { kFill, "##v2dfilltool", IconsInfinite::Fill, "Paint bucket (G)", 2 },
      { kBlur, "##v2dblur", IconsInfinite::Blur, "Blur (R)", 2 },
      { kSharpen, "##v2dsharpen", IconsInfinite::Sharpen, "Sharpen (R)", 2 },
      { kMedian, "##v2dmedian", IconsInfinite::Median, "Median (R)", 2 },
      { kDodge, "##v2ddodge", IconsInfinite::Dodge, "Dodge (O). Lightens", 2 },
      { kBurn, "##v2dburn", IconsInfinite::Burn, "Burn (O). Darkens", 2 },
      { kSponge, "##v2dsponge", IconsInfinite::Sponge, "Sponge (O)", 2 },
      { kPen, "##v2dpen", IconsInfinite::PenTool, "Pen (P). Drag for curves, Enter ends", 3 },
      { kText, "##v2dtext", IconsInfinite::Type, "Text (T). Click for a line, drag for a box", 3 },
      { kNode, "##v2dnode", IconsInfinite::Pointer, "Direct select (A). Alt-click an anchor makes a corner", 3 },
      { kShape, "##v2dshape", IconsInfinite::Shape, "Shape (U). Shift keeps it square, Alt from the centre", 3 },
      { kHand, "##v2dhand", IconsInfinite::Hand, "Hand (H, or hold Space)", 4 },
      { kZoom, "##v2dzoom", IconsInfinite::Zoom, "Zoom (Z). Alt-click zooms out", 4 },
   };
const char* ToolTitle(const char* tip);
const ToolDef* ToolFor(int tool);
const char* ToolGlyph(int tool);
bool Essential(int tool);
// The picker's groups, in the order they are listed.
struct ToolGroup { const char* name; std::vector<int> tools; };
const std::vector<std::vector<ToolGroup>>& PickerColumns();
// The strip's order and hidden tools, kept in the workspace settings as "move,marquee,-lasso,...": drag a tool
// to move it, right-click the strip to show or hide tools.
inline std::vector<int> sStripOrder;     // indices into kTools
inline std::vector<bool> sStripHidden;
inline std::string sStripParsed = "\x01";
void ParseStrip();
void SaveStrip();
int VisibleTools();
int StripColumns(float h);
float StripWidth(int cols);
void FgBgTile();
void DrawToolPicker();
void DrawToolStrip(float h, Scene2DNode* doc);
[[maybe_unused]] void RowLabel(const char* text);
// The context bar: what the current tool can do (plan §5). Laid out on one tile row from the cursor.
void DrawContextBarItems(Scene2DNode* doc);
const char* const kFreeModeNames[kFreeModes] = { "Free", "Scale", "Rotate", "Skew", "Distort", "Perspective" };
bool FreeTransformOne(Scene2DNode* doc);
void TransformSubMenu(Scene2DNode* doc);
static const char* const kCombineNames[4] = { "Unite Shapes", "Subtract Front Shape", "Intersect Shape Areas", "Exclude Overlapping Shapes" };
int SelectedVectorLayers(Scene2DNode* doc);
void CombineShapes(Scene2DNode* doc, int op);
void CombineShapesSubMenu(Scene2DNode* doc);
void AlignSubMenus(Scene2DNode* doc);
void CropToSelection(Scene2DNode* doc);
void TrimDocument(Scene2DNode* doc);
bool TrimByCornerColour(Scene2DNode* doc, bool bottomRight);
void SelectLayerPixels(Scene2DNode* doc, int id, int op);
void FreeTransformMenu(Scene2DNode* doc);
void DrawTickCross(bool tick);
void DrawFreeTransformBar(Scene2DNode* doc);
void DrawContextBar(Scene2DNode* doc);
void DrawContextBarItems(Scene2DNode* doc);
void DrawHeader(Scene2DNode* doc);
void DrawStatus(Scene2DNode* doc);
void DrawThumb(ImDrawList* dl, Scene2DNode* doc, const Layer& l, ImVec2 p, ImVec2 sz);
const ImU32 kLabelCol[8] = { 0, tok::U32(tok::label_red), tok::U32(tok::label_orange), tok::U32(tok::label_yellow),
                                tok::U32(tok::label_green), tok::U32(tok::label_blue), tok::U32(tok::label_violet),
                                tok::U32(tok::label_grey) };
[[maybe_unused]] int CountRows(Scene2DNode* doc, int parent);
inline int sEyeDrag = -1;   // a drag down the eye column: 1 shows, 0 hides what it crosses, -1 none
bool HasCopiedEffects();
void CopyLayerEffects(const Layer& l);
void PasteLayerEffects(Scene2DNode* doc, int id);
bool RowShown(Scene2DNode* doc, const Layer& l);
void LayerMenu(Scene2DNode* doc, Layer* l);
void DrawLayerRows(Scene2DNode* doc, int parent, int depth, float w);
std::vector<std::string> BlendNames(int current, bool group, std::vector<int>* modes = nullptr);
void DrawLayersCard(Scene2DNode* doc, float w, float listH);
// ---- tabs ------------------------------------------------------------
ImVec2 CardTitle(const std::string& id, const std::string& title, bool on, int chips, const std::string& winKey, const char* tip);
ImVec2 WinAt(float headerY);
ImVec2 GearHeader(const std::string& base, const char* title, bool* on, const std::string& winKey);
// The card: header, then the one or two everyday controls in place (`inl`), and every other setting in its window
// (`win`). The window follows the active layer, so one window per card slot.
// `more` false: the window's rows would change nothing now (Warp with no style), so the gear is hidden and an open
// window closes, never a window of dead rows.
template <class I, class W> void GearCard(const char* slot, const char* title, bool* on, I&& inl, W&& win, bool more = true)
{
   const std::string base = std::string("##v2dgc") + slot;
   const std::string winKey = "v2dlay/" + std::to_string(sDocUid) + "/" + slot;
   if (!more)
   {
      if (SettingsWindow::IsOpen(winKey))
         SettingsWindow::Close(winKey);
      GearHeader(base, title, on, std::string());
      inl();
      return;
   }
   const ImVec2 np = GearHeader(base, title, on, winKey);
   inl();
   SettingsWindow::Draw(winKey, title, WinAt(np.y), [&]() {
      MoreRows mr;
      win();
   });
}
void DrawLayerTab(Scene2DNode* doc, int part);
// Layer effects (Photoshop's Layer Style): each one on or off, with its own settings, for the active layer.
// ---- effect stack (Photoshop's smart filters) --------------------------------------------------------------
// Node entries: a node the stack owns, kept off the canvas, run on the layer's picture.
struct NodeEffectEntry
   {
      const char* label;
      const char* group;
      const char* type;       // factory name
      const char* category;
      bool animated;          // moves by itself: redraws every frame
      bool toMask;            // its alpha cuts the layer
      const char* helper = nullptr;      // a recipe: a second node wired into the effect's second input, left on the
      const char* helperCat = nullptr;   // canvas beside the document so it can be fed (audio) or set (palette file)
   };
const NodeEffectEntry kNodeEffects[] = {
      { "Gaussian Blur", "Blur", "gaussianblur", "Effects", false, false },
      { "Box Blur", "Blur", "boxblur", "Effects", false, false },
      { "Motion Blur", "Blur", "motionblur", "Effects", false, false },
      { "Radial Blur", "Blur", "radialblur", "Effects", false, false },
      { "Unsharp Mask", "Blur", "unsharpmask", "Effects", false, false },
      { "Displace", "Distort", "displace", "Effects", false, false },
      { "Spectrum Displace", "Distort", "displace", "Effects", true, false, "Audio Texture", "Source" },
      { "Liquify", "Distort", "liquify", "Effects", false, false },
      { "Lens Distortion", "Distort", "lensdistortion", "Effects", false, false },
      { "Twirl", "Distort", "twirl", "Effects", false, false },
      { "Pinch / Punch", "Distort", "pinchpunch", "Effects", false, false },
      { "Ripple", "Distort", "ripple", "Effects", false, false },
      { "Kaleidoscope", "Distort", "kaleidoscope", "Effects", false, false },
      { "Symmetry", "Distort", "symmetry", "Effects", false, false },
      { "Mirror Tile", "Distort", "mirror tile", "Effects", false, false },
      { "Bloom", "Stylize", "bloom", "Effects", false, false },
      { "Diffuse Glow", "Stylize", "diffuseglow", "Effects", false, false },
      { "Vignette", "Stylize", "vignette", "Effects", false, false },
      { "Glitch", "Stylize", "glitch", "Effects", false, false },
      { "Emboss", "Stylize", "emboss", "Effects", false, false },
      { "Edge Outline", "Stylize", "edge outline", "Effects", false, false },
      { "Edge Sobel", "Stylize", "edge sobel", "Effects", false, false },
      { "Audio Color Ramp", "Colour", "Audio Color Ramp", "Compositing", true, false },
      { "Predictive Coloring", "Colour", "Predictive Coloring", "Prediction", false, false },
      { "Map to Palette", "Colour", "lookup", "Compositing", false, false, "Palette", "Modulators" },
      { "Feedback", "Time", "Feedback", "Compositing", true, false },
      { "Trails", "Time", "Trails", "Compositing", true, false },
      { "Time Machine", "Time", "Time Machine", "Compositing", true, false },
      { "Optical Flow", "Time", "Optical Flow", "Compositing", true, false },
      { "Fluid", "Sim", "Fluid", "Compositing", true, false },
      { "Reaction Diffusion", "Sim", "Reaction Diffusion", "Compositing", true, false },
      { "Field Pixel", "Code", "FieldPixel", "Source", true, false },
      { "Remove Background", "Mask", "Remove Background", "Compositing", false, true },
      { "Chroma Key", "Mask", "chroma key", "Compositing", false, false },
      { "Luma Key", "Mask", "luma key", "Compositing", false, false },
      // PhotoCraft Filter menu (owner yes 2026-11-27)
      { "Crystallize", "Pixelate", "crystallize", "Effects", false, false },
      { "Facet", "Pixelate", "facet", "Effects", false, false },
      { "Fragment", "Pixelate", "fragment", "Effects", false, false },
      { "Mezzotint", "Pixelate", "mezzotint", "Effects", false, false },
      { "Pointillize", "Pixelate", "pointillize", "Effects", false, false },
      { "Diffuse", "Stylize", "diffuse", "Effects", false, false },
      { "Extrude", "Stylize", "extrude", "Effects", false, false },
      { "Oil Paint", "Stylize", "oil paint", "Effects", false, false },
      { "Tiles", "Stylize", "tiles", "Effects", false, false },
      { "Trace Contour", "Stylize", "trace contour", "Effects", false, false },
      { "Wind", "Stylize", "wind streaks", "Effects", false, false },
      { "Tilt-Shift", "Blur", "tilt shift", "Effects", false, false },
      { "Iris Blur", "Blur", "iris blur", "Effects", false, false },
      { "Spin Blur", "Blur", "spin blur", "Effects", false, false },
      { "Field Blur", "Blur", "field blur", "Effects", false, false },
      { "Path Blur", "Blur", "path blur", "Effects", false, false },
      { "Smart Blur", "Blur", "smart blur", "Effects", false, false },
      { "Shape Blur", "Blur", "shape blur", "Effects", false, false },
      { "ZigZag", "Distort", "zigzag", "Effects", false, false },
      { "Reduce Noise", "Noise", "reduce noise", "Effects", false, false },
      { "HSB/HSL", "Colour", "hsb hsl", "Effects", false, false },
      { "Fibers", "Render", "fibers", "Effects", false, false },
      { "Lens Flare", "Render", "lens flare", "Effects", false, false },
      { "Lighting Effects", "Render", "lighting effects", "Effects", false, false },
      { "Relight", "Render", "relight", "Effects", false, false },
   };
const char* const kEffGroups[] = { "Adjust", "Blur", "Distort", "Pixelate", "Stylize", "Noise", "Colour", "Render", "Time", "Sim", "Code", "Mask" };
inline struct EffAdd { int layer = 0; int native = -1; int node = -1; uint64_t doc = 0; } sEffAdd;
// 1 up, 2 down, 3 delete, 4 move to `to`, 5 duplicate (native), 6 reset (native)
inline struct EffOp { int layer = 0; int index = -1; int op = 0; uint64_t doc = 0; int to = -1; } sEffOp;
std::vector<int> VisibleTop(Scene2DNode* doc);
int MergedLayer(Scene2DNode* doc, const std::vector<int>& set, bool cutToSelection, int above);
// Paste takes whichever was copied last: the layers this view copied (sClip), or a picture another app put on the
// system clipboard after that. Every Copy, Cut and Copy Merged goes through ClipToOs, which writes the copy as a PNG
// for other apps and notes what the system clipboard holds right after it.
inline size_t sOsClipHash = 0;     // the picture on the system clipboard after the last copy (ours, or an older one)
inline size_t sOsOwnHash = 0;      // the picture that copy wrote (0: it wrote none, e.g. nothing showing)
inline uint64_t sOsClipCount = 0;  // the system clipboard's change count after that copy (0: not known)
// The system clipboard as the 2D View reads and writes it. Self-tests never touch the person's own clipboard
// (OsClipboardOff); they switch this stand-in on to test the copy and paste order.
inline struct FakeOsClip
{
   bool on = false;
   std::vector<unsigned char> png;
   uint64_t count = 1;
   bool refuse = false;   // a write fails (no clipboard tool on Linux), so the older picture stays
   bool noCount = false;  // the system keeps no change count (Linux): Paste compares the picture's bytes
} sFakeOsClip;
bool OsClipImage(std::vector<unsigned char>& png, std::vector<unsigned char>& rgba, int& w, int& h);
uint64_t OsClipCount();
size_t OsClipHash(const std::vector<unsigned char>& png, const std::vector<unsigned char>& rgba);
bool OsPictureIsNewer(const std::vector<unsigned char>& png, const std::vector<unsigned char>& rgba);
void ClipToOs(Scene2DNode* doc, const std::vector<int>& set);
bool PasteFromOs(Scene2DNode* doc);
uint64_t SpawnEffectNode(const NodeEffectEntry& ne, float x, float y);
std::string ParamLabel(const char* name);
// How a node effect's param reads in the 2D panel: a short label, its real range and choices, and whether it waits
// behind More (tier 1) or is never shown (tier 2: internal, or drawn as its own control). Names and ranges follow
// the node's own canvas body, so the panel and the node card agree. A param with no entry keeps the generic row.
using EffNames = const std::vector<std::string>& (*)();
const std::vector<std::string>& EffResNames();
const std::vector<std::string>& EffTrailBlends();
const std::vector<std::string>& EffFlowViews();
const std::vector<std::string>& EffPixelDomains();
struct EffHint
   {
      const char* type;
      const char* param;
      const char* label;
      float lo, hi;
      const char* fmt;
      EffNames opts;
      int tier;
   };
const EffHint kEffHints[] = {
      { "Trails", "blendMode", "Blend", 0, 0, nullptr, EffTrailBlends, 0 },
      { "Trails", "decay", "Decay", 0.5f, 0.999f, "%.3f", nullptr, 0 },
      { "Trails", "zoom", "Zoom", 0.9f, 1.1f, "%.3f", nullptr, 0 },
      { "Trails", "rotate", "Rotate", -5.7296f, 5.7296f, "%.1f\xC2\xB0", nullptr, 0 },
      { "Trails", "hueShift", "Hue shift", -0.05f, 0.05f, "%.3f", nullptr, 0 },
      { "Trails", "driftX", "Drift X", -0.02f, 0.02f, "%.3f", nullptr, 1 },
      { "Trails", "driftY", "Drift Y", -0.02f, 0.02f, "%.3f", nullptr, 1 },
      { "Feedback", "delayFrames", "", 0, 0, nullptr, nullptr, 2 },
      { "Time Machine", "length", "Length", 2.0f, (float)TimeMachineNode::kMaxLength, "%.0f fr", nullptr, 0 },
      { "Time Machine", "invert", "Invert", 0, 0, nullptr, nullptr, 0 },
      { "Time Machine", "resolution", "Quality", 0, 0, nullptr, EffResNames, 1 },
      { "Optical Flow", "view", "View", 0, 0, nullptr, EffFlowViews, 0 },
      { "Optical Flow", "gain", "Gain", 0.0f, 8.0f, "%.2f", nullptr, 0 },
      { "Optical Flow", "resolution", "Quality", 0, 0, nullptr, EffResNames, 1 },
      { "Optical Flow", "levels", "Levels", 1.0f, (float)OpticalFlowNode::kMaxLevels, "%.0f", nullptr, 1 },
      { "Optical Flow", "window", "Window", 1.0f, 6.0f, "%.0f", nullptr, 1 },
      { "Optical Flow", "iterations", "Passes", 1.0f, 6.0f, "%.0f", nullptr, 1 },
      { "Fluid", "view", "View", 0, 0, nullptr, &FluidNode::ViewNames, 0 },
      { "Fluid", "stirrer", "Stirrer", 0, 0, nullptr, &FluidNode::StirrerNames, 0 },
      { "Fluid", "stirrerStrength", "Stir", 0.0f, 4.0f, "%.2f", nullptr, 0 },
      { "Fluid", "stirrerSize", "Stir size", 0.01f, 0.3f, "%.3f", nullptr, 0 },
      { "Fluid", "forceGain", "Force", 0.0f, 8.0f, "%.2f", nullptr, 0 },
      { "Fluid", "vorticity", "Swirl", 0.0f, 2.0f, "%.2f", nullptr, 0 },
      { "Fluid", "dyeFade", "Fade", 0.0f, 0.1f, "%.3f", nullptr, 0 },
      { "Fluid", "refresh", "Refresh", 0.0f, 1.0f, "%.3f", nullptr, 0 },
      { "Fluid", "viscosity", "Viscosity", 0.0f, 0.2f, "%.3f", nullptr, 1 },
      { "Fluid", "velocityDamping", "Damping", 0.0f, 0.1f, "%.3f", nullptr, 1 },
      { "Fluid", "resolution", "Quality", 0, 0, nullptr, EffResNames, 1 },
      { "Fluid", "pressureIterations", "Solver", 1.0f, (float)FluidNode::kMaxPressureIterations, "%.0f", nullptr, 1 },
      { "Reaction Diffusion", "preset", "Preset", 0, 0, nullptr, &ReactionDiffusionNode::PresetNames, 0 },
      { "Reaction Diffusion", "feed", "Feed", 0.01f, 0.09f, "%.4f", nullptr, 0 },
      { "Reaction Diffusion", "kill", "Kill", 0.03f, 0.08f, "%.4f", nullptr, 0 },
      { "Reaction Diffusion", "stepsPerFrame", "Speed", 1.0f, 32.0f, "%.0f", nullptr, 0 },
      { "Reaction Diffusion", "sourceInfluence", "Source", 0.0f, 1.0f, "%.2f", nullptr, 0 },
      { "Reaction Diffusion", "lowColor", "Low", 0, 0, nullptr, nullptr, 0 },
      { "Reaction Diffusion", "highColor", "High", 0, 0, nullptr, nullptr, 0 },
      { "Reaction Diffusion", "diffuseA", "Diffuse A", 0.2f, 1.5f, "%.2f", nullptr, 1 },
      { "Reaction Diffusion", "diffuseB", "Diffuse B", 0.1f, 1.0f, "%.2f", nullptr, 1 },
      { "Reaction Diffusion", "width", "Width", 64.0f, 2048.0f, "%.0f px", nullptr, 1 },
      { "Reaction Diffusion", "height", "Height", 64.0f, 2048.0f, "%.0f px", nullptr, 1 },
      { "Remove Background", "mode", "Detect", 0, 0, nullptr, &RemoveBgNode::ModeNames, 0 },
      { "Remove Background", "outputMode", "Output", 0, 0, nullptr, &RemoveBgNode::OutputModeNames, 0 },
      { "Remove Background", "feather", "Feather", 0.0f, 4.0f, "%.2f", nullptr, 0 },
      { "Remove Background", "threshold", "Threshold", 0.0f, 1.0f, "%.2f", nullptr, 0 },
      { "Remove Background", "contrast", "Edge", 0.5f, 8.0f, "%.2f", nullptr, 0 },
      { "Remove Background", "bgColor", "Backdrop", 0, 0, nullptr, nullptr, 1 },
      { "Remove Background", "bgOpacity", "Back opacity", 0.0f, 1.0f, "%.2f", nullptr, 1 },
      { "Remove Background", "autoRefresh", "Live", 0, 0, nullptr, nullptr, 1 },
      { "Remove Background", "refreshFrames", "Every", 1.0f, 120.0f, "%.0f fr", nullptr, 1 },
      { "Remove Background", "maskActive", "", 0, 0, nullptr, nullptr, 2 },
      { "Predictive Coloring", "mix", "Mix", 0.0f, 1.0f, "%.2f", nullptr, 0 },
      { "Predictive Coloring", "wander", "Wander", 0.0f, 1.0f, "%.2f", nullptr, 0 },
      { "Predictive Coloring", "selfNormalize", "Normalize", 0, 0, nullptr, nullptr, 1 },
      { "Predictive Coloring", "seed", "Seed", 0, 0, nullptr, nullptr, 1 },
      { "Predictive Coloring", "learning", "", 0, 0, nullptr, nullptr, 2 },
      { "Audio Color Ramp", "mode", "Mode", 0, 0, nullptr, &AudioColorRampNode::ModeNames, 0 },
      { "Audio Color Ramp", "interpMode", "Blend", 0, 0, nullptr, &AudioColorRampNode::InterpNames, 0 },
      { "Audio Color Ramp", "bandCount", "Bands", 2.0f, (float)AudioColorRampNode::kMaxBands, "%.0f", nullptr, 0 },
      { "Audio Color Ramp", "gain", "Gain", 0.1f, 10.0f, "%.2f", nullptr, 0 },
      { "Audio Color Ramp", "minBrightness", "Min glow", 0.0f, 1.0f, "%.2f", nullptr, 0 },
      { "FieldPixel", "animate", "Animate", 0, 0, nullptr, nullptr, 0 },
      { "FieldPixel", "width", "Width", 16.0f, 4096.0f, "%.0f px", nullptr, 1 },
      { "FieldPixel", "height", "Height", 16.0f, 4096.0f, "%.0f px", nullptr, 1 },
      { "FieldPixel", "domain", "Domain", 0, 0, nullptr, EffPixelDomains, 1 },
      { "FieldPixel", "exposeAuxTexture", "", 0, 0, nullptr, nullptr, 2 },
   };
const EffHint* FindEffHint(const std::string& type, const char* param);
// The owned node's own params (its full body, with modulation, is one "Show on canvas" away). Drawn in two passes:
// tier 0 first, then the tier 1 rows under one More fold. `hasMore` reports whether a second pass has anything.
// Rows drawn from data (node params) each get their own ID scope, so two rows with the same label in one window
// never share an ImGui ID (a node's "Blend" next to the Mix "Blend").
struct ParamIdScope
   {
      explicit ParamIdScope(const void* key) { ImGui::PushID(key); }
      explicit ParamIdScope(const char* key) { ImGui::PushID(key); }
      explicit ParamIdScope(int key) { ImGui::PushID(key); }
      ~ParamIdScope() { ImGui::PopID(); }
   };
class EffParamRows : public ParamVisitor
   {
   public:
      EffParamRows(GraphNode& gn, int tier) : mGn(gn), mType(gn.typeName), mTier(tier) {}
      bool hasMore = false;

      void Float(const char* name, float& v) override
      {
         const ParamIdScope ids(name);   // one ID scope per param: a node param can share a label with a Mix row
         int band = -1;
         const EffHint* h = Hint(name, band);
         if (!Shown(h, name, band))
            return;
         if (band >= 0)   // Audio Color Ramp's per-band gain, behind More
         {
            SliderRow((std::string(T("Gain")) + " " + std::to_string(band + 1)).c_str(), &v, params::view2d::gain_lo, params::view2d::gain_hi, "%.2f");
            return;
         }
         if (h != nullptr && h->hi > h->lo)
         {
            SliderRow(T(h->label), &v, h->lo, h->hi, h->fmt != nullptr ? h->fmt : "%.2f");
            return;
         }
         const std::string label = h != nullptr ? std::string(T(h->label)) : ParamLabel(name);
         FieldLabel(label.c_str());
         ImGui::SetNextItemWidth(sFieldW);
         FieldWell::PushStyle();
         const float speed = std::max(0.001f, std::fabs(v) * 0.01f);
         // Plain digits sized to the value: 2120, 48.5, 0.25 (never 2.12e+03).
         const float av = std::fabs(v);
         const char* fmt = av >= 1000.0f ? "%.0f" : av >= 100.0f ? "%.1f" : av >= 1.0f || av == 0.0f ? "%.2f" : "%.3f";
         if (FieldWell::Drag<float>(FormParts::Id(label.c_str()).c_str(), &v, speed, 0.0f, 0.0f, fmt))
            Touch();
         FieldWell::PopStyle();
         UndoOnActivate("Effect");
      }
      void Int(const char* name, int& v) override
      {
         const ParamIdScope ids(name);   // one ID scope per param: a node param can share a label with a Mix row
         int band = -1;
         const EffHint* h = Hint(name, band);
         if (!Shown(h, name, band))
            return;
         if (h != nullptr && h->opts != nullptr && !h->opts().empty())
         {
            std::vector<std::string> opts;
            for (const std::string& o : h->opts())
               opts.push_back(T(o.c_str()));
            int nv = v;
            if (ComboRow(T(h->label), &nv, opts))
            {
               if (auto* rd = dynamic_cast<ReactionDiffusionNode*>(mGn.node.get()); rd != nullptr && &v == &rd->preset)
                  rd->ApplyPreset(nv);
               else
                  v = nv;
               if (auto* acr = dynamic_cast<AudioColorRampNode*>(mGn.node.get()))
                  acr->MarkDirty();
            }
            return;
         }
         if (h != nullptr && h->hi > h->lo)
         {
            float f = (float)v;
            if (SliderRow(T(h->label), &f, h->lo, h->hi, h->fmt != nullptr ? h->fmt : "%.0f"))
            {
               const int nv = (int)std::lround(f);
               if (auto* acr = dynamic_cast<AudioColorRampNode*>(mGn.node.get()); acr != nullptr && &v == &acr->bandCount)
                  acr->SetBandCount(nv);
               else
                  v = nv;
            }
            return;
         }
         if (IntRow(h != nullptr ? T(h->label) : ParamLabel(name).c_str(), &v))
            Touch();
         UndoOnActivate("Effect");
      }
      void Bool(const char* name, bool& v) override
      {
         const ParamIdScope ids(name);   // one ID scope per param: a node param can share a label with a Mix row
         int band = -1;
         const EffHint* h = Hint(name, band);
         if (!Shown(h, name, band))
            return;
         BoolRow(h != nullptr ? T(h->label) : ParamLabel(name).c_str(), &v);
      }
      void Text(const char*, std::string&) override {}
      void Color(const char* name, float rgb[3]) override
      {
         const ParamIdScope ids(name);   // one ID scope per param: a node param can share a label with a Mix row
         int band = -1;
         const EffHint* h = Hint(name, band);
         if (band >= 0)
         {
            // Audio Color Ramp's band colours read as one row of dots, low band on the left.
            if (mTier != 0 || band >= Bands())
               return;
            if (band == 0)
               FieldLabel(T("Colours"));
            else
               FormParts::Inline(0.0f, tok::space_1);
            float c[4] = { rgb[0], rgb[1], rgb[2], 1.0f };
            const float fh = ImGui::GetFrameHeight();
            if (FormParts::ColorDot(("##v2dacr" + std::to_string(band)).c_str(), c, 15.0f, fh))
            {
               std::copy(c, c + 3, rgb);
               if (auto* acr = dynamic_cast<AudioColorRampNode*>(mGn.node.get()))
                  acr->MarkDirty();
               Touch();
            }
            return;
         }
         if (!Shown(h, name, band))
            return;
         float c[4] = { rgb[0], rgb[1], rgb[2], 1.0f };
         if (ColorRow(h != nullptr ? T(h->label) : ParamLabel(name).c_str(), c))
            std::copy(c, c + 3, rgb);
      }

   private:
      GraphNode& mGn;
      const std::string& mType;
      int mTier;

      int Bands() const
      {
         if (auto* acr = dynamic_cast<AudioColorRampNode*>(mGn.node.get()))
            return std::clamp(acr->bandCount, 2, AudioColorRampNode::kMaxBands);
         return 0;
      }
      // Audio Color Ramp numbers its band params (cross0, color0, gain0): those map to a band, not to a table row.
      const EffHint* Hint(const char* name, int& band) const
      {
         band = -1;
         if (mType == "Audio Color Ramp")
            for (const char* pre : { "cross", "color", "gain" })
            {
               const size_t n = std::strlen(pre);
               if (std::strncmp(name, pre, n) == 0 && std::isdigit((unsigned char)name[n]))
               {
                  band = std::atoi(name + n);
                  if (pre[0] == 'c' && pre[1] == 'r')
                     band = -2;   // crossovers: dragged on the node's own band editor
                  return nullptr;
               }
            }
         return FindEffHint(mType, name);
      }
      // Whether this pass draws the row; a tier 1 row seen on the first pass asks for the More fold.
      bool Shown(const EffHint* h, const char*, int band)
      {
         if (band == -2)
            return false;
         int tier = h != nullptr ? h->tier : 0;
         if (band >= 0)
         {
            if (band >= Bands())
               return false;
            tier = 1;
         }
         if (tier == 2)
            return false;
         if (tier == 1 && mTier == 0)
            hasMore = true;
         return tier == mTier;
      }
   };
void MixRow(float& opacity, int* blend);
void WinSection(const char* text);
ImVec2 WinAt(float headerY);
inline ImVec2 sCardSpan[2];   // the last CardTitle's whole card (ReorderDrag bar extent)
ImVec2 CardTitle(const std::string& id, const std::string& title, bool on, int chips, const std::string& winKey, const char* tip);
// Right-click on an effect card's header: its own menu (not the layer's).
Scene2DNode::Effect NewNativeEffect(int type);
bool EffectAtDefault(const Scene2DNode::Effect& e);
void EffectMenu(Layer& l, int i, const std::string& winKey);
void EffectRows(Scene2DNode* doc, Layer& l, int i);
bool FilterMatch(const char* haystack, const char* needle);
void AddEffectMenu(Layer& l, float btnW = -1.0f);
std::string EffPresetDir();
std::string StylePresetDir();
// A node effect's params in a preset: one "name value" line each (texts with newlines escaped), set back by name.
class ParamLines : public ParamVisitor
   {
   public:
      std::ostringstream o;
      void Float(const char* n, float& v) override { o << n << " " << v << "\n"; }
      void Int(const char* n, int& v) override { o << n << " " << v << "\n"; }
      void Bool(const char* n, bool& v) override { o << n << " " << +v << "\n"; }
      void Color(const char* n, float c[3]) override { o << n << " " << c[0] << " " << c[1] << " " << c[2] << "\n"; }
      void Text(const char* n, std::string& v) override
      {
         std::string t;
         for (char c : v)
            t += c == '\n' ? std::string("\\n") : c == '\\' ? std::string("\\\\") : std::string(1, c);
         o << n << " " << t << "\n";
      }
   };
class ParamSet : public ParamVisitor
   {
   public:
      std::map<std::string, std::string> v;
      bool Has(const char* n, std::istringstream& s)
      {
         const auto it = v.find(n);
         if (it == v.end())
            return false;
         s.str(it->second);
         return true;
      }
      void Float(const char* n, float& x) override { std::istringstream s; if (Has(n, s)) s >> x; }
      void Int(const char* n, int& x) override { std::istringstream s; if (Has(n, s)) s >> x; }
      void Bool(const char* n, bool& x) override { std::istringstream s; int b = x; if (Has(n, s) && (s >> b)) x = b != 0; }
      void Color(const char* n, float c[3]) override { std::istringstream s; if (Has(n, s)) s >> c[0] >> c[1] >> c[2]; }
      void Text(const char* n, std::string& x) override
      {
         const auto it = v.find(n);
         if (it == v.end())
            return;
         std::string t;
         for (size_t i = 0; i < it->second.size(); i++)
            if (it->second[i] == '\\' && i + 1 < it->second.size())
               t += it->second[++i] == 'n' ? '\n' : it->second[i];
            else
               t += it->second[i];
         x = t;
      }
   };
std::string EffectParamsText(const Layer& l);
std::map<int, ParamSet> ParseEffectParams(const std::string& text);
inline std::string sEffClipText, sEffClipParams;
bool HasCopiedEffects();
void CopyLayerEffects(const Layer& l);
void PasteLayerEffects(Scene2DNode* doc, int id);
void EffectPresets(Layer& l, float btnW = -1.0f);
void AddNodeEffect(Scene2DNode* doc, int layerId, int nodeIdx);
Scene2DNode::Effect NewNativeEffect(int type);
void ApplyEffectEdits(Scene2DNode* doc);
void EffectStack(Scene2DNode* doc, Layer& l);
void FxContourRow(Scene2DNode::Fx& f, int key);
void FxRows(Layer& l, int t, Scene2DNode::Fx& f, bool primary);
void DrawEffectsTab(Scene2DNode* doc);
void DrawAdjustWindows(Scene2DNode* doc);
void DrawColourTab(Scene2DNode* doc);
struct Preset
   {
      const char* name;
      int w, h;
   };
const Preset kPresets[] = {
      { "HD 1920 x 1080", 1920, 1080 },  { "4K UHD 3840 x 2160", 3840, 2160 }, { "720p 1280 x 720", 1280, 720 },
      { "Square 1080", 1080, 1080 },     { "Portrait 1080 x 1920", 1080, 1920 }, { "Social 4:5 1080 x 1350", 1080, 1350 },
      { "A4 300 dpi", 2480, 3508 },      { "Letter 300 dpi", 2550, 3300 },
   };
void DrawDocumentTab(Scene2DNode* doc);
void DrawOutputTab(Scene2DNode* doc, float availW);
std::string DocLabel(const GraphNode* gn);
void ClipLayers(Scene2DNode* doc, const std::vector<int>& ids);
std::vector<Scene2DNode::Layer> ClipFor(Scene2DNode* doc);
void DrawDocPicker(Scene2DNode* doc, float w);
void DocumentRows(Scene2DNode* doc);
void AdjustmentRows(Scene2DNode* doc, Layer& layer, const std::string& winKey, int& deleteId);
void BrushPresetRows();
void DeformRows(Shape& shape);
void TraceRow(Scene2DNode* doc);
void DrawSide(Scene2DNode* doc, float panelW);
void DeleteDoc(Scene2DNode* doc);
void ConvertToDraw(Scene2DNode* doc, int id);
void ConvertToSketch(Scene2DNode* doc, int id);
void ConvertToTextNode(Scene2DNode* doc, int id);
void RunPending(Scene2DNode* doc);
void DrawDockMenu(float top, float bottom);
bool OpenLayeredFile(const std::string& path, ImVec2 at);
// Export Layer (PhotoCraft layer.exportAs): the one layer as a PNG at a chosen size and resample method.
inline int sExportLayerMethod = 1;   // 0 nearest, 1 bilinear, 2 bicubic
void ExportLayerMenu(Scene2DNode* doc, int id);
void ExportLayered(Scene2DNode* doc, const char* ext);
int DropFiles(Scene2DNode* doc, const std::vector<std::string>& files, ImVec2 docPt);
// ---- Photoshop's menu names for commands the 2D View has (ux-map, 2026-11-27) -------------------------------
// The canvas menu's Edit / Image / Layer / Filter / View submenus: each item calls what the panel or the node
// already does, under the name a Photoshop user looks for. Number prompts share one small dialog (AskDialog).
enum AskWhat { kAskNone, kAskArbitrary, kAskGuide, kAskLayout, kAskEditGuide, kAskDefringe, kAskDecon, kAskScaleFx, kAskLight, kAskFind, kAskCaScale, kAskFade, kAskClut, kAskSelXf };
inline struct Ask
   {
      int what = kAskNone;
      bool open = false, b = false;
      float v[3] = { 0.0f, 0.0f, 0.0f };
      char a[128] = {}, c[128] = {};
   } sAsk;
void OpenAsk(int what, float v0 = 0.0f, float v1 = 0.0f, float v2 = 0.0f, bool b = false);
void OpenTransformSelection();
bool GuideSelValid(Scene2DNode* doc);
bool CanFade(Scene2DNode* doc);
bool FadeLastStep(Scene2DNode* doc, float opacity);
void RunAsk(Scene2DNode* doc);
void AskDialog(Scene2DNode* doc);
void ContentAwareFill(Scene2DNode* doc);
void PasteMasked(Scene2DNode* doc, bool outside);
void SetLayersLocked(Scene2DNode* doc, bool on);
void ClearFx(Scene2DNode* doc, bool hideOnly);
std::string SafeFileName(std::string s);
void LayersToFiles(Scene2DNode* doc);
void PathsToIllustrator(Scene2DNode* doc);
void QuickExportPng();
void PlaceEmbedded(Scene2DNode* doc);
void ExportSubMenu(Scene2DNode* doc);
void RecordTransform(int kind, float deg, bool vertical);
void PhotoMenus(Scene2DNode* doc);
void TakeDroppedFiles(Scene2DNode* doc);
inline uint64_t sSeenDoc = 0;
void OnDocSwitch(Scene2DNode* doc);
void DrawPanel();
void V2PathStyle(const nlohmann::json& c, std::vector<Scene2DNode::Shape>& shapes);
}
using namespace v2d;
// The self-test runs thousands of undo steps inside one frame, so the frame pump never gets to free the nodes
// each step retires (about 130 MB of surfaces per 2D document). Free them between checks. Self-test only.
inline void SelfTestFreeRetiredNodes()
{
   for (RetiredNode& retired : gRetiredNodes)
      ForgetNodeWidth(retired.node.get());
   gRetiredNodes.clear();
}
} // namespace app
