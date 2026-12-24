#pragma once

#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "INode.h"
#include "Geometry3DNodes.h"
#include "GLUtil.h"

class CameraNode;
class LightNode;

// The 3D View's scene: node outputs placed in one space and rendered as one
// picture. An item only references a node (by uid) and adds a placement on top
// of whatever that node outputs, so the node keeps animating and is never
// written to. Without a world the picture is transparent.
class Scene3DNode : public INode
{
public:
   static INode* Create() { return new Scene3DNode(); }
   Scene3DNode();
   ~Scene3DNode() override;
   void BeforeLoadRev3() override { mRender.meshColours = false; mRender.enginePoints = false; }

   enum class Kind { Missing, Geometry, Camera, Light, Picture };   // Picture: any node with a 2D output, shown on a plane

   // Camera only: a picture seen through the camera in the view, never in the render.
   struct Backdrop
   {
      std::string path;             // empty: none
      bool show = false;
      float alpha = 0.5f;
      bool front = false;           // false: behind the objects, true: over them
      int fit = 0;                  // 0 stretch, 1 fit, 2 crop
      float offset[2] = { 0, 0 };   // in frame widths
      float rotation = 0.0f;        // degrees
      float scale = 1.0f;
      bool flipX = false, flipY = false;
   };

   struct Item
   {
      int id = 0;
      uint64_t uid = 0;
      float pos[3] = { 0, 0, 0 };
      float rot[3] = { 0, 0, 0 };   // degrees, X then Y then Z
      float scale[3] = { 1, 1, 1 };
      // Delta transform: a second offset on top of the one above. Location adds, rotation turns
      // after it, scale multiplies; the tools move only the main one.
      float dpos[3] = { 0, 0, 0 };
      float drot[3] = { 0, 0, 0 };
      float dscale[3] = { 1, 1, 1 };
      bool visible = true;
      bool render = true;           // false: seen in the view, left out of the picture
   bool castShadow = true;       // false: drawn, but leaves no shadow
      bool pictureLit = false;      // Picture only: false shows the picture as it is, true lets the scene light it
      int lookAt = 0;               // camera or light only: item id it keeps facing, 0 = none
      unsigned lock = 0;            // bits 0-2 location, 3-5 rotation, 6-8 scale (engine axes): the transform tools leave them alone
      int group = 0;                // items with the same number select and move together; 0 = none
      int passIndex = 0;            // written by Render 3D's Object Index pass
      float color[3] = { 1.0f, 1.0f, 1.0f };   // the Solid view's Object colour mode
      Backdrop backdrop;
      std::string name;             // empty: the node's own name
      std::vector<uint64_t> unlit;  // light nodes this item ignores
      std::vector<uint64_t> unshadow; // light nodes this item casts no shadow for (shadow linking, row 4.2)
      // Look at, in Blender's terms: which of the item's own axes points at the target (0 X, 1 Y, 2 Z, 3 -X, 4 -Y,
      // 5 -Z, so -Z is a camera's or light's natural aim), which axis stays up (0 X, 1 Y, 2 Z), how far the aim goes
      // (0 = the unturned pose, 1 = all the way) and whether the target's own up decides the roll.
      int trackAxis = 5, upAxis = 1;
      float lookInfluence = 1.0f;
      bool lookTargetZ = false;
      // Shown in the 3D View only.
      bool hideSelect = false;      // clicks and box selects pass over it
      bool surfacePick = true;      // false: depth navigate looks through it (Blender's Disable in Surface Picking)
      // Path tracer ray visibility (Blender's Object > Visibility > Ray Visibility): off, the item is
      // invisible to that kind of bounce (diffuse, glossy, transmission); the raster render ignores them.
      bool rayDiffuse = true, rayGlossy = true, rayTrans = true;
      bool rayCamera = true;        // false: the camera looks through it, but it still lights, shades and reflects
      bool showBounds = false;
      int boundsType = 0;           // 0 box, 1 sphere, 2 cylinder, 3 cone, 4 capsule
      bool showName = false, showAxes = false;
      // Viewport display (3D View only, never the render): 0 textured, 1 solid, 2 wire, 3 bounds;
      // its edges over the surface; drawn over everything else.
      int displayAs = 0;
      bool showWire = false, inFront = false;
      // Motion: a third offset on top of the main and delta ones, in the 3D View's own axes (Z up):
      // location X Y Z, rotation X Y Z in degrees, scale X Y Z. It is what modulation, MIDI and
      // expressions drive (each item's nine channels are params of the 3D View node, numbered by its
      // motion slot), so a modulator never fights a hand edit and unbinding it puts the item back.
      int motionSlot = 0;           // 1..kMotionSlots, saved; 0 = none free
      float motion[9] = { 0, 0, 0, 0, 0, 0, 1, 1, 1 };
      // Follow (Blender's Child Of and Copy Location): the item rides along with another. The tools
      // keep working in world space; the offset in the target's space is kept here and re-taken on Commit.
      int follow = 0;               // item id, 0 = none
      int followMode = 0;           // 0 location, rotation and scale; 1 location only
      float fpos[3] = { 0, 0, 0 }, frot[3] = { 0, 0, 0 }, fscale[3] = { 1, 1, 1 };
      float followed[9] = { NAN };   // not saved: where Follow last put it, so a tool's move reads as new
      // IK (rigged Model 3D only): items whose centres become the model's IK target and pole, written
      // into the node in its own mesh space every frame. 0 = none.
      int ikTarget = 0, ikPole = 0;
      // Empty (an unwired Null 3D): the shape the 3D View draws for it and its size.
      // 0 plain axes, 1 arrows, 2 single arrow, 3 circle, 4 cube, 5 sphere, 6 cone.
      int emptyShape = 0;
      float emptySize = 1.0f;
      // Picture as a reference image (Blender's image empty): where the image sits on its
      // origin (-0.5 -0.5 centres it), drawn with the rest / in front / behind, which faces show,
      // in which projections and only when square to the view, and its opacity.
      float imgOffset[2] = { -0.5f, -0.5f };
      int imgDepth = 0, imgSide = 0;   // depth: 0 default, 1 front, 2 back; side: 0 both, 1 front, 2 back
      bool imgPersp = true, imgOrtho = true, imgAxisOnly = false, imgAlpha = false;
      float imgOpacity = 1.0f;
   };

   static constexpr int kMotionSlots = 80;
   static constexpr int kMotionParamBase = 50;   // param index = base + (slot - 1) * 9 + channel
   static const char* MotionChannelName(int channel);
   // Whether `id` following `target` would close a loop.
   bool FollowLoops(int id, int target);
   int motionShown = 0;              // item whose Motion sliders the node body shows (follows the 3D View selection)

   // What the scene remembers beyond its items, saved with it.
   struct Settings
   {
      float fps = 60.0f;
      float seconds = 15.0f;
      float percent = 100.0f;       // resolution scale
      bool transparent = false;     // film: the world lights but is not seen
      bool snap = false;
      float snapMove = 0.25f, snapRot = 15.0f, snapScale = 0.1f;
      float passAlpha = 0.5f;
      bool safe = false, thirds = false, center = false, golden = false;
      float safeTitle = 0.035f, safeAction = 0.05f;
      int orientation = 0;          // 0 global, 1 local, 2 view
      int pivot = 0;                // 0 median, 1 individual, 2 active, 3 3D cursor
      float cursor[3] = { 0, 0, 0 };
      bool zoomToMouse = false;   // Blender's default: zooming never moves the orbit pivot
      bool orbitSelection = false;   // Blender's default: the view turns about its own centre
      int shadowItem = 0;           // the light that casts; 0 = the first one
      float fStop = 0.0f;           // 0 leaves the look's own aperture
      bool proportional = false;    // moving, turning or scaling also pulls the items near the selection
      float propSize = 2.0f;        // how far the pull reaches, in scene units
      bool snapObjects = false;     // a free move that comes near another item's origin jumps onto it
      bool invertZoom = false;      // the wheel zooms the other way
      bool textInfo = true, stats = false, originsAll = false;   // overlay texts and every item's origin
      bool gizmoMove = true, gizmoNav = true;   // the transform handles with the tool pad, and the view gizmo
      int propFalloff = 0;          // 0 smooth, 1 sphere, 2 root, 3 linear, 4 sharp, 5 constant
      // Render region, as fractions of the frame from the bottom left. Outside it the picture is
      // clear; crop makes the picture just the region.
      bool border = false, crop = false;
      float borderMin[2] = { 0, 0 }, borderMax[2] = { 1, 1 };
      bool safeCenter = false;      // the centre-cut title and action areas, for a 4:3 crop of a wide frame
      float guideColor[3] = { 0.784f, 0.784f, 0.784f };
      bool diagonal = false;        // corner to corner, both ways
      bool goldenTriA = false, goldenTriB = false, harmonyTriA = false, harmonyTriB = false;
      // Block D. Transform: proportional falloff measured across the view, rotate and scale moving only locations,
      // snap onto the target's rotation, increments off the world grid (absolute) or off the move (relative),
      // the finer rotation step held with Shift, what lands on the snap (0 closest, 1 centre, 2 median, 3 active),
      // snapping onto selectable items only, and one switch per tool.
      bool projectedProp = false, onlyLocations = false, snapAlign = false, snapAbsolute = true;
      float snapRotFine = 1.0f;
      int snapTarget = 0;
      bool snapSelectable = false, snapTranslate = true, snapRotate = true, snapScaleOn = true;
      // Where a new item goes: on a plane through the 3D cursor (axis 0 X, 1 Y, 2 Z; auto = the axis facing the view)
      // or across the view; depth 0 on the plane, 1 across the view (orientation 1 also faces the view).
      int planeAxis = 2;
      bool planeAuto = false;
      int planeDepth = 1, planeOrient = 0;
      // Saved orientations (the Orientation menu's Custom entries): the turn of the item they were made from.
      int customCount = 0;
      float customRot[4][3] = {};
      // The 3D cursor's turn (Euler, degrees; the other rotation modes show the same turn) and how the card shows it.
      float cursorRot[3] = { 0, 0, 0 };
      int cursorRotMode = 0;
      // View tab.
      bool lockCursor = false;      // the view keeps the 3D cursor in the middle
      float viewLens = 50.0f, clipStart = 0.01f, clipEnd = 1000.0f;
      bool gizmoLightSize = false, gizmoLightLook = false, gizmoCamLens = false, gizmoCamFocus = false;
      bool showCameras = true, showLights = true, pickCameras = true, pickLights = true;
      bool outline = false;         // Solid: a line round every object, where the depth jumps
      float outlineColor[3] = { 0.05f, 0.05f, 0.05f };
      int bgType = 0;               // Solid view background: 0 theme, 1 world, 2 custom
      float bgColor[3] = { 0.05f, 0.05f, 0.05f };
      bool orthoGrid = true, axisX = true, axisY = true, axisZ = false;
      float gridScale = 1.0f;
      int gridLines = 10, gridSubdiv = 10;
      bool showCursor = true, showPerf = false, showExtras = true, lightColors = false, showFps = false;
      // Preferences that belong to the view.
      int miniAxes = 2;             // 0 off, 1 simple axes, 2 interactive navigation
      float miniSize = 80.0f, miniBright = 1.0f, smoothTime = 0.2f, rotStep = 15.0f;
      float gizmoSize = 75.0f, gizmoNavSize = 80.0f;
      int alignNew = 0;             // new items: 0 world, 1 view, 2 3D cursor
      bool autoPerspective = true, continuousGrab = true;
      float orbitSens = 1.0f;
      // Render and scene.
      float pixelAspect[2] = { 1, 1 };
      float fpsBase = 1.0f;
      bool simplify = false;
      bool stamp = false, stampTime = false, stampDate = false, stampFrame = false, stampRange = false, stampCamera = false,
           stampLens = false, stampScene = false, stampNote = false, stampRender = false, stampLabels = true,
           stampFile = false, stampHost = false, stampMemory = false, stampMarker = false;
      int jumpUnit = 1;          // what Down / Up move the playhead by: 0 frames, 1 seconds
      float jumpDelta = 1.0f;
      bool adjustLast = true;       // View > Adjust Last Operation: the panel of the last move, turn or scale
      bool lockRotation = false;    // View > Lock rotation: drags and the trackpad pan, the view never turns
      bool listChildren = true;     // the Scene list nests followers under what they follow
      bool unitSeparate = false;    // Units > Separate: 1 m 20 cm rather than 1.20 m
      // Snap to surfaces: 0 off, 1 face (the face under the pointer), 2 nearest face (to where the pivot would land),
      // 3 volume (halfway through the item under the pointer). Backface: faces seen from behind are not targets.
      // Same target: nearest-face snapping keeps to the item it first landed on for the whole drag.
      int snapSurface = 0;
      bool snapBackface = false, snapSameTarget = false;
      // Edit Mode: every item but the edited one faded toward the background by fadeAlpha.
      bool fadeInactive = false;
      float fadeAlpha = 0.5f;
      // Motion paths: the selected items' trails over the frames the transport has passed through.
      bool motionPaths = false;
      float stampSize = 12.0f, stampFg[3] = { 1, 1, 1 }, stampBg[3] = { 0, 0, 0 };
      int frameStart = 0, frameStep = 1;
      int unitSystem = 1, rotUnits = 0, lengthUnit = 0;   // system: 0 none, 1 metric, 2 imperial; rotation: 0 degrees, 1 radians
      float unitScale = 1.0f;
      // Outliner (the Scene tab's list).
      bool listCase = false, listComplete = false, listSort = false, colSelect = false, colRender = false;
      bool colMode = false;         // the Mode column: in Edit Mode, a dot per item that moves the mode onto it
      bool listObjects = true, listInvert = false, listLights = true, listCameras = true;
      int listState = 0;            // 0 all, 1 visible, 2 selected, 3 active, 4 selectable
      bool outlineSel = true;       // the selection's own outline (box) in the view
      float dither = 0.0f, filterSize = 0.0f, gamma = 1.0f;   // the picture's finish
      int look = 0;                 // 0 none, 1 soft contrast, 2 medium, 3 strong, 4 faded
      // White balance (Blender's Colour Management): the light's colour temperature and green-magenta tint are neutralised.
      bool wbOn = false;
      float wbTemp = 6500.0f, wbTint = 10.0f;   // 6500 K, tint 10: daylight, no change
      bool xray = false;            // Solid: surfaces half see-through, hidden edges show (Alt+Z)
      bool wireOver = false;        // the edges drawn over shaded surfaces
      // An environment world still lights the scene, but this colour is what is seen behind it.
      bool backdropOn = false;
      float backdrop[3] = { 1.0f, 1.0f, 1.0f };
      // Viewport shading: back faces hidden, how see-through X-ray makes surfaces, how strong the edges draw.
      bool cullBack = true;
      bool showEmpties = true, pickEmpties = true, showMetas = true, pickMetas = true, showPoints = true, pickPoints = true;
      bool listEmpties = true, listOthers = true;
      // Render Animation's encoding (Platform::RecorderOptions, in its order).
      int encContainer = 0;         // 0 MPEG-4 (.mp4), 1 QuickTime (.mov)
      int encCodec = 0, encProres = 4, encRate = 0, encBitrate = 8000, encMaxrate = 0;
      float encQuality = 0.75f;
      int encGop = 0;
      bool encBFrames = true;
      int encSpeed = 0;
      int audCodec = 0, audBitrate = 0, audChannels = 0, audRate = 0;
      float audVolume = 1.0f;
      // Render Image's file (app::ImageWriteOptions, in its order).
      int imgFormat = 0, imgColor = 2, imgDepth = 0, imgQuality = 90, imgCompress = 15, imgExr = 3, imgTiff = 1;
      bool imgOverride = false;
      int imgSpace = 0;
      bool fileExt = true;          // add the format's extension when the name has none
      float xrayAlpha = 0.5f, wireOpacity = 1.0f;
   };

   // Set once by the app: the live node for a uid, nullptr when it is gone.
   static std::function<INode*(uint64_t)> ResolveUid;
   // Set once by the app: stamp text it alone knows (0 the patch file name, 1 the marker at the playhead,
   // 2 the computer's name); empty when there is none.
   static std::function<std::string(int)> StampInfo;

   static Mat4 Placement(const Item& item);
   // White balance gains for a light of `kelvin` with a green-magenta `tint` (Blender's range, -150..150).
   static void WhiteBalanceGains(float kelvin, float tint, float out[3]);
   // The temperature and tint whose balance turns `white` white (Blender's white point).
   static void WhiteBalanceFromPoint(const float white[3], float& kelvin, float& tint);
   // Sets the item's rotation so its whole turn, delta included, is `r` (rows of a rotation).
   static void SetTurn(Item& item, const float r[3][3]);
   // Moves the main transform into the delta and resets the main one (Blender's "Transforms to
   // Deltas"); the item stays where it is.
   static void TransformsToDeltas(Item& item);
   static Kind KindOf(const INode* node);

   // The model. Edits go through these so the saved text follows.
   std::vector<Item>& Items()
   {
      if (mText != mParsedText)
         Parse();
      return mItems;
   }
   Item* FindItem(int id);
   Item& AddItem(uint64_t uid);
   void RemoveItem(int id);
   void Commit();                    // call after changing an Item
   Kind ItemKind(const Item& item) const;

   // The whole scene as saved, for duplicating and copying it.
   const std::string& SceneText() const { return mText; }
   void SetSceneText(const std::string& text) { mText = text; }

   bool panelOnly = false;           // lives in the 3D View panel until Convert to node
   int activeCamera = 0;             // item id; 0 = the default view
   uint64_t worldUid = 0;            // an Environment node, or any node with a picture
   bool worldColorOn = false;
   float worldColor[3] = { 0.04f, 0.04f, 0.06f };
   float worldStrength = 1.0f;       // the colour lights the scene as well as filling it
   int focusItem = 0;                // item id the camera stays focused on; 0 = the focus distance
   Settings settings;
   std::string stampNote;   // the stamp note; saved on its own line
   float renderW = 1920.0f, renderH = 1080.0f;   // before the resolution scale

   // INode
   unsigned int GetOutputTexture() override;
   int GetOutputWidth() const override { return mOutW > 0 ? mOutW : mRender.GetOutputWidth(); }
   int GetOutputHeight() const override { return mOutH > 0 ? mOutH : mRender.GetOutputHeight(); }
   void CookIfNeeded(int frameId) override;
   void CookUnseen(int frameId) override;
   unsigned long long TextureRevision() const override { return mRevision; }
   void VisitParams(ParamVisitor& v) override;

   // The editor's own render of the same scene from a free view. Separate from
   // the output so looking around never touches the picture, and only exists
   // once the panel asks.
   enum class Shading { Wire, Solid, Final };
   struct View
   {
      Mat4 view, proj;
      float eye[3] = { 0, 0, 0 };
      Shading shading = Shading::Solid;
      bool grid = true;
      int gridAxis = 1;       // the axis the grid plane faces
      float gridDist = 6.0f;  // how far the view stands back, which picks the grid's scale
      std::vector<int> only;  // local view: just these items
      int camera = 0;            // looking through this camera item: its backdrop shows
      float frame[4] = { 0, 0, 1, 1 };  // the camera's frame in the picture, 0-1 from bottom left
      bool xray = false;         // surfaces half see-through, every edge shows (Solid only)
      bool wireOver = false;     // the edges drawn over the shaded surfaces
      int focusItem = 0;         // Edit Mode's item: with fade above 0 every other surface fades toward the background
      float fade = 0.0f;
      bool clipOn = false;       // the clipping region (Alt+B): only what is on the kept side of all four planes draws
      float clip[4][4] = {};
   };
   unsigned int RenderView(int w, int h, const View& v);
   // The active camera's view as the output sees it.
   bool CameraView(Mat4& view, float eye[3], CameraNode** lens) const;
   // Any camera item's view.
   bool ItemCamera(const Item& item, Mat4& view, float eye[3], CameraNode** lens) const;
   // The placement that makes a camera item see `view`.
   void AlignToView(Item& item, const Mat4& view) const;
   // Turns a camera or light about its own point until it looks at `target`.
   bool AimAt(Item& item, const float target[3], const float* targetUp = nullptr) const;
   // Render 3D's look settings, shared by the output and the Final view.
   Render3DNode& Look() { return mRender; }
   // Makes Look() match the items, cameras and lights of this frame. Once a frame; cooking calls it too.
   void Sync(int frameId);

   // World box of an item as last drawn in the editor.
   bool ItemBounds(int id, float lo[3], float hi[3]);
   // Position of a camera or light item, for its marker.
   bool ItemPoint(const Item& item, float out[3]) const;
   // Where an item stands: a marker's point, a box's middle, else its position.
   void ItemCenter(const Item& item, float out[3]);
   // Where a light item shines, as a unit vector.
   bool ItemLightAim(const Item& item, float aim[3]) const;
   // Surfaces of the placed meshes, for snapping and aiming. Lights, cameras and point clouds are not surfaces.
   // point = where it lands, normal = the face's world normal, exitT = where the ray leaves that item again
   // (volume snapping), t when it never does.
   struct SurfaceHit { int id = 0; float t = 0.0f, exitT = 0.0f; float point[3] = {}, normal[3] = {}; };
   // The first face the ray o + d * t meets; skip leaves items out, cullBack ignores faces seen from behind.
   bool RaycastSurface(const float o[3], const float d[3], const std::function<bool(const Item&)>& skip, bool cullBack, SurfaceHit& hit);
   // The surface point nearest p within maxDist, on any item skip lets through (or only on item onlyId when not 0).
   bool NearestSurface(const float p[3], float maxDist, const std::function<bool(const Item&)>& skip, int onlyId, SurfaceHit& hit);
   size_t ClippedDraws() const { return mClipped; }

private:
   class Placed;
   class PictureSource;
   std::map<int, std::unique_ptr<PictureSource>> mPictureSources;
   void Parse();
   const Item* FindConst(int id) const;
   void Serialize();
   void AssignMotionSlots();
   void ApplyFollow();
   void ApplyIk();
   void TakeFollowOffset(Item& it, const Item& target);
   void ApplyWorld(Render3DNode& render, bool show, bool background);
   unsigned int Composite(unsigned int sceneTex, int w, int h, unsigned int backdrop, GLUtil::Fbo& out);
   unsigned int GridPass(unsigned int sceneTex, int w, int h, const View& v);
   struct Picture
   {
      unsigned int tex = 0;
      int w = 0, h = 0;
   };
   const Picture& LoadPicture(const std::string& path);
   std::map<std::string, Picture> mPictures;

   std::vector<Item> mItems;
   int mNextId = 1;
   std::string mText;
   std::string mParsedText;

   // The one source Render 3D sees; its children are the placed items.
   class Root;
   std::unique_ptr<Root> mRoot, mOutRoot, mLocalRoot;
   std::unique_ptr<Root> mViewRoot, mWireOnlyRoot, mFrontRoot, mBackRoot;   // per-item viewport display splits
   std::unique_ptr<Render3DNode> mEditorBack;                     // reference images set to Back, drawn under the rest
   Render3DNode::Rig mEditorBackRig;
   GLUtil::Fbo mBackFbo;
   bool ShowsInView(const Item& it, const View& v) const;
   std::unique_ptr<Render3DNode> mEditorFront;                    // in-front items, drawn over the rest
   Render3DNode::Rig mEditorFrontRig;
   GLUtil::Fbo mFrontFbo;
   // Fade inactive: the focus item alone, for its depth, and the pass that fades everything it does not cover.
   std::unique_ptr<Render3DNode> mEditorFocus;
   Render3DNode::Rig mEditorFocusRig;
   std::unique_ptr<Root> mFocusRoot;
   GLUtil::Fbo mFadeFbo;
   unsigned int mFadeProgram = 0;
   unsigned int FadePass(unsigned int sceneTex, int w, int h, float fade);
   int mViewWireMode = 0;            // the grid pass's edge mode this view: 0 none, 1 over, 2 X-ray, 3 per-item wire
   std::map<int, std::unique_ptr<Placed>> mPlaced;

   Render3DNode mRender;
   std::unique_ptr<Render3DNode> mEditor, mEditorWire;   // the wire pass only exists once X-ray or wire overlay asks
   Render3DNode::Rig mRig, mOutRig, mEditorRig, mEditorWireRig;
   std::vector<float> mRigStamp, mEditorStamp;
   INode* mWorldNode = nullptr;
   GLUtil::Fbo mOutFbo, mEditorFbo, mGridFbo;
   unsigned int mCompositeProgram = 0;
   GLUtil::Fbo mBorderFbo;
   unsigned int mBorderProgram = 0;
   int mOutW = 0, mOutH = 0;         // the picture's size after a crop; 0 = the render's
   unsigned int Border(unsigned int sceneTex, int w, int h);
   unsigned int Finish(unsigned int sceneTex, int w, int h, int frameId);
   GLUtil::Fbo mFinishFbo;
   float mCookMs = 0.0f;
   unsigned int mFinishProgram = 0, mStampTex = 0;
   std::string mStampKey;
   unsigned int mGridProgram = 0;
   unsigned int mOutTex = 0;
   unsigned long long mRevision = 0;
   unsigned long long mBuiltRevision = 0;
   unsigned long long mEditorRevision = 1;
   int mSyncedFrame = -1;
   int mLastCookFrame = -1;
   int mEditorFrame = 0;
   size_t mClipped = 0;
};
