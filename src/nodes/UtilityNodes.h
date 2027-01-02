#pragma once

#include <memory>
#include <string>
#include <vector>

#include "Geometry3DNodes.h"
#include "GeometryOpNodes.h"
#include "Mesh.h"

struct ShadeOutput;

// --- Comment --------------------------------------------------------------
// A free-floating annotation. Not part of the signal graph at all - no
// inputs, no outputs, CookIfNeeded does nothing - so it can be dropped
// anywhere on the canvas to label a section of a patch without affecting
// anything downstream.
class CommentNode : public INode
{
public:
   static INode* Create() { return new CommentNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int) override {}

   // Empty on purpose: a fresh comment shows the prompt to write one rather
   // than the word "Comment", which the node's own title already says.
   std::string text;
   float width = 260.0f;
   float height = 140.0f;
   float color[3] = { 0.95f, 0.85f, 0.45f };
   int fontSize = 1; // 0: Small, 1: Normal, 2: Large, 3: Extra Large

   void VisitParams(ParamVisitor& v) override
   {
      v.Text("text", text);
      v.Float("width", width); v.Float("height", height);
      v.Color("color", color);
      v.Int("fontSize", fontSize);
   }
};

// --- Group ------------------------------------------------------------------
// A resizable backdrop that maps onto the node-editor library's own notion of
// a "group" (see ax::NodeEditor::Group()): any node whose bounds currently sit
// inside its rectangle is dragged along when the group's header is dragged,
// and it renders with its own highlight color so a cluster of nodes reads as
// one unit. The drag-together behavior is purely geometric and lives entirely
// in the library; what main.cpp adds on top is an explicit member list the box
// auto-fits itself to, so dragging a node towards the edge stretches the box
// and dragging it back shrinks it again, and a node can never quietly fall out
// of a group by being moved. That bookkeeping (which node indices belong, the
// last measured header height) lives in main.cpp next to the drawing code, not
// here, since it is keyed by GraphNode::index, which this header knows nothing
// about.
class GroupNode : public INode
{
public:
   static INode* Create() { return new GroupNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int) override {}

   std::string label = "Group";
   float width = 320.0f;
   float height = 220.0f;
   float color[3] = { 0.45f, 0.65f, 0.95f };

   // Rename-in-place state and the last measured header height. Neither is
   // saveable data - VisitParams deliberately leaves them out - they are UI
   // state that starts fresh every time a patch loads.
   bool renaming = false;
   bool renameJustStarted = false;
   float headerH = 28.0f;

   void VisitParams(ParamVisitor& v) override
   {
      v.Text("label", label);
      v.Float("width", width); v.Float("height", height);
      v.Color("color", color);
      v.Bool("on", on);
      v.Bool("collapsed", collapsed);
      v.Float("offsetX", offsetX); v.Float("offsetY", offsetY);
      v.Text("members", membersText);
   }

   // Collapsed to one box (GroupCollapse.h). The offset is the box's place relative to its members' top-left when it
   // closed, so the members follow a moved box; membersText keeps the membership a closed box cannot see.
   bool collapsed = false;
   float offsetX = 0.0f, offsetY = 0.0f;
   std::string membersText;

   // The folded box's waveform history (peaks, oldest at waveHead). UI state, not saved.
   static constexpr int kWaveColumns = 96;
   float wave[kWaveColumns] = {};
   int waveHead = 0;

   // The power button in the frame. Off stops the members cooking (pictures
   // hold black, sound fades out); on, they cook again.
   bool on = true;
};

// --- Null (2D) ----------------------------------------------------------
// Reroute point for tidying cable runs. It owns no framebuffer and does no
// work: it simply reports its input's texture as its own, so inserting one
// costs nothing at all rather than costing a full-screen copy.
class NullNode : public INode
{
public:
   static INode* Create() { return new NullNode(); }
   virtual ~NullNode() {}

   unsigned int GetOutputTexture() override
   {
      INode* src = mInput.Resolved();
      return src ? src->GetOutputTexture() : 0;
   }
   int GetOutputWidth() const override { return mInput.Width(); }
   int GetOutputHeight() const override { return mInput.Height(); }

   void CookIfNeeded(int frameId) override
   {
      if (mLastCookFrame == frameId)
         return;
      mLastCookFrame = frameId;
      mInput.Pull(frameId);
   }

   ImageCable& Input() { return mInput; }
   INode* BypassSource() override { return mInput.GetSource(); }
   const char* InputLabel(int) const override { return "in"; }

private:
   ImageCable mInput;
   int mLastCookFrame = -1;
};

// --- Viewport -----------------------------------------------------------
// A Null that draws big. Same zero-cost pass-through, but the editor gives it a
// large canvas so a stage of a patch can actually be inspected mid-graph
// instead of being judged from a thumbnail.
class ViewportNode : public NullNode
{
public:
   static INode* Create() { return new ViewportNode(); }
};

// --- Null 3D ------------------------------------------------------------
// The same idea for geometry cables. Everything is forwarded, including the
// mesh revision stamp: inventing a stamp of its own would make the renderer
// re-upload the mesh every frame and quietly undo the upload cache.
class Null3DNode : public INode, public IGeometrySource
{
public:
   static INode* Create() { return new Null3DNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override { return input ? input->MeshRevision() : 0; }
   Mat4 GetModelMatrix() const override
   {
      return input ? input->GetModelMatrix() : Mat4::Identity();
   }
   Material GetMaterial() const override
   {
      return input ? input->GetMaterial() : Material();
   }
   unsigned long long MaterialRevision() const override
   {
      return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
   }
   MappingTransform GetMappingTransform() const override
   {
      return input ? input->GetMappingTransform() : MappingTransform();
   }
   unsigned long long MappingRevision() const override
   {
      return ComputeContentRevision(GetMappingTransform(), mMappingRevision, mLastMappingHash);
   }
   unsigned int GetSurfaceTexture() override
   {
      return input ? input->GetSurfaceTexture() : 0;
   }
   unsigned int GetMaterialTexture(int map) override
   {
      return input ? input->GetMaterialTexture(map) : 0;
   }
   unsigned long long SurfaceTextureRevision() const override
   {
      return input ? input->SurfaceTextureRevision() : 0;
   }
   // A null is a no-op on the cable: forwarding these two keeps an upstream
   // InstanceOnPoints (and a Transform wrapping it) visible to the consumers
   // that walk the passthrough chain, instead of collapsing the scatter to a
   // single stamp mesh.
   IGeometrySource* PassthroughSource() const override { return input; }
   // Component passthrough (geometry-domains audit, Phase 4, Blender's rule):
   // a no-op node has no opinion on the cloud/curve riding alongside the mesh,
   // so both forward untouched - otherwise a Null3D silently launders them
   // away for whatever mesh-only node comes after it.
   const std::vector<Particle>* GetPointCloud() override
   {
      return input ? input->GetPointCloud() : nullptr;
   }
   unsigned long long PointCloudRevision() override
   {
      return input ? input->PointCloudRevision() : 0;
   }
   const Polyline* GetCurve() override { return input ? input->GetCurve() : nullptr; }
   unsigned long long CurveStamp() override { return input ? input->CurveStamp() : 0; }
   float PointBaseSize() const override { return input ? input->PointBaseSize() : 1.0f; }
   Mat4 GetInstanceGroupMatrix() const override
   {
      return input ? input->GetInstanceGroupMatrix() : Mat4::Identity();
   }
   const std::vector<unsigned char>* InstanceSelection() const override
   {
      return input ? input->InstanceSelection() : nullptr;
   }
   unsigned long long InstanceSelectionRevision() const override
   {
      return input ? input->InstanceSelectionRevision() : 0;
   }
   const std::vector<Mat4>* InstanceTransformOverride() const override
   {
      return input ? input->InstanceTransformOverride() : nullptr;
   }

   INode* BypassSource() override { return dynamic_cast<INode*>(input); }
   IGeometrySource* input = nullptr;
   IGeometrySource** GeometryInputSlot(int slot) override { return slot == 0 ? &input : nullptr; }
   const char* InputLabel(int) const override { return "geo"; }
   size_t TriangleCount() const;

private:
   Mesh mEmpty;
   int mLastCookFrame = -1;
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;
   mutable unsigned long long mMappingRevision = 0;
   mutable size_t mLastMappingHash = 0;
};

// --- Material -----------------------------------------------------------
// Overrides the material of whatever geometry passes through it, so a surface
// can be authored once and shared by several shapes.
//
// Modelled as a pass-through in the geometry chain rather than as a material
// cable patched into each shape. That needs no new cable type and no new input
// slot on every geometry node, and it composes: a Material placed after a
// Geometry Op restyles everything upstream of it in one move.
class MaterialNode : public INode, public IGeometrySource
{
public:
   static INode* Create() { return new MaterialNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override { return input ? input->MeshRevision() : 0; }
   Mat4 GetModelMatrix() const override
   {
      return input ? input->GetModelMatrix() : Mat4::Identity();
   }
   Material GetMaterial() const override;
   unsigned long long MaterialRevision() const override;
   unsigned int GetSurfaceTexture() override;

   unsigned int GetMaterialTexture(int map) override;
   unsigned long long SurfaceTextureRevision() const override;
   MappingTransform GetMappingTransform() const override
   {
      return input ? input->GetMappingTransform() : MappingTransform();
   }
   unsigned long long MappingRevision() const override
   {
      return ComputeContentRevision(GetMappingTransform(), mMappingRevision, mLastMappingHash);
   }

   IGeometrySource* PassthroughSource() const override { return input; }
   // Forwarded alongside PassthroughSource: a node that claims to pass an
   // instancer through has to pass the wrapping Transform's group matrix
   // through with it, or the scatter draws at the origin.
   Mat4 GetInstanceGroupMatrix() const override
   {
      return input ? input->GetInstanceGroupMatrix() : Mat4::Identity();
   }
   const std::vector<unsigned char>* InstanceSelection() const override
   {
      return input ? input->InstanceSelection() : nullptr;
   }
   unsigned long long InstanceSelectionRevision() const override
   {
      return input ? input->InstanceSelectionRevision() : 0;
   }
   const std::vector<Mat4>* InstanceTransformOverride() const override
   {
      return input ? input->InstanceTransformOverride() : nullptr;
   }
   // Component passthrough (geometry-domains audit, Phase 4, Blender's rule):
   // restyling a surface has no opinion on a cloud/curve riding alongside it.
   const std::vector<Particle>* GetPointCloud() override
   {
      return input ? input->GetPointCloud() : nullptr;
   }
   unsigned long long PointCloudRevision() override
   {
      return input ? input->PointCloudRevision() : 0;
   }
   const Polyline* GetCurve() override { return input ? input->GetCurve() : nullptr; }
   unsigned long long CurveStamp() override { return input ? input->CurveStamp() : 0; }
   float PointBaseSize() const override { return input ? input->PointBaseSize() : 1.0f; }
   IGeometrySource* input = nullptr;
   IGeometrySource** GeometryInputSlot(int slot) override
   {
      return slot == 0 ? &input : slot == kLayerSlot ? &layer : nullptr;
   }
   ImageCable& TextureInput() { return mMaps[kMapAlbedo]; }
   // Slot 0 is geometry; slots 1..5 are the material channels, in MaterialMap
   // order, so the existing 2D generators can author a whole surface.
   ImageCable& MapInput(int map) { return mMaps[map]; }
   const char* InputLabel(int slot) const override
   {
      static const char* kNames[] = { "geo", "albedo", "roughness", "metallic",
                                      "normal", "ao", "emission", "clearcoat", "sheen",
                                      "opacity", "transmission", "specular", "field", "layer", "mask" };
      return (slot >= 0 && slot < (4 + kMapCount)) ? kNames[slot] : nullptr;
   }
   // OPUS_PLAN row 1.3: the last pin takes a Field Pixel in Material domain; its program runs in the Render 3D
   // shaders after the maps are read.
   ImageCable& FieldInput() { return mField; }
   // Row 2.6: the Shade nodes wired into the field pin (base) and the albedo, roughness, metallic, normal, emission
   // and opacity pins, as the outputs one composed program writes. False when there is none.
   bool ShadeOutputs(std::vector<ShadeOutput>& outs) const;
   static constexpr int kFieldSlot = 1 + kMapCount;
   // Row 4.1: `layer` takes a second Material, laid over this one where `mask` is 1 (a picture's red, a Shade chain's
   // x, 1 when unwired) times layerMix. Base, roughness, metallic, normal, emission, opacity and height blend before
   // lighting, in one composed program; a layer may carry its own layer, 4 materials deep.
   static constexpr int kLayerSlot = kFieldSlot + 1, kMaskSlot = kFieldSlot + 2;
   IGeometrySource* layer = nullptr;
   ImageCable& LayerMaskInput() { return mLayerMask; }
   float layerMix = 1.0f;
   size_t TriangleCount() const;

   float normalStrength = 1.0f;

   float color[3] = { 0.85f, 0.86f, 0.9f };
   float metallic = 0.1f;
   float roughness = 0.45f;
   float opacity = 1.0f;
   int shading = 0;
   float emissionColor[3] = { 1.0f, 0.85f, 0.6f };
   float emission = 0.0f;
   // Fresnel/dielectric response, independent of metallic/roughness - 1.5
   // matches glass and Blender's Principled BSDF default.
   float ior = 1.5f;
   // See-through / refractive path. Distinct from `opacity`, which stays a
   // cutout/dither alpha - transmission is the actual glass-like blend.
   // Screen-space approximated (see Render3D's transmission pass), not
   // raytraced: it will not look correct through thick or overlapping
   // transmissive geometry.
   float transmission = 0.0f;
   float transmissionRoughness = 0.0f;
   // Dielectric specular reflectance at normal incidence, independent of
   // metallic - Blender's "Specular" / "Specular IOR Level" slider.
   float specular = 0.5f;
   // Second, untinted Fresnel-weighted specular lobe layered on top - car
   // paint / lacquer.
   float clearcoat = 0.0f;
   float clearcoatRoughness = 0.03f;
   float coatIor = 1.5f;
   float coatTint[3] = { 1.0f, 1.0f, 1.0f };
   float specularTint[3] = { 1.0f, 1.0f, 1.0f };
   float diffuseRoughness = 0.0f;
   bool holdout = false;
   bool shadowCatcher = false;
   // Fake subsurface scattering via wrap lighting (N.L extended past the
   // terminator, tinted by subsurfaceColor) - not true multi-scatter.
   float subsurface = 0.0f;
   float subsurfaceColor[3] = { 1.0f, 0.2f, 0.1f };
   float subsurfaceRadius = 0.5f;
   float translucency = 0.0f;
   float sheen = 0.0f;
   float sheenColor[3] = { 1.0f, 1.0f, 1.0f };
   float sheenRoughness = 0.5f;
   float sheenDirection = 0.0f; // row 5.1: nap lean along the uv tangent, -1..1
   float iridescence = 0.0f;
   float iridescenceIor = 1.33f;
   float iridescenceThickness = 400.0f;
   float anisotropy = 0.0f;
   float anisotropyRotation = 0.0f;
   float dispersion = 0.0f;
   float alphaCutoff = 0.0f;
   float detailScale = 0.0f;
   float detailStrength = 1.0f;
   // Model: 0 Principled, 1 Hair (Chiang fibre BSDF; hairColour 0 Melanin, 1 the base colour).
   int model = 0;
   int hairColour = 0;
   float melanin = 0.8f, melaninRedness = 1.0f;
   float hairTint[3] = { 1.0f, 1.0f, 1.0f };
   float radialRoughness = 0.3f;
   float hairShift = 2.0f;
   // Solid micro-surface (Render3DMicro.h) and rounded edges; sizes in millimetres.
   int microSurface = 0;
   float microSize = 0.5f, microStrength = 0.5f;
   float edgeRadius = 0.0f;
   // A model that keeps its parts (Model 3D) stays in parts here, and this names the ones the material goes on
   // ("cap", "screw*"); empty is all of them. Anything without parts ignores it.
   std::string part;
   bool HasNamedParts() const override { return input != nullptr && input->HasNamedParts(); }
   int GroupChildCount() const override { return HasNamedParts() ? input->GroupChildCount() : 0; }
   IGeometrySource* GroupChild(int index) const override;
   static const std::vector<std::string>& MicroSurfaceNames()
   {
      static const std::vector<std::string> kNames = { "None", "Moulded plastic", "Brushed metal", "Foam", "Rubber", "Skin" };
      return kNames;
   }
   bool textureAlpha = false;
   // Normal slot holds a height map (grayscale), not a tangent-space normal.
   bool normalBump = false;
   // How the albedo/roughness/metallic/normal/ao/emission/clearcoat/sheen
   // maps sample outside 0..1 UV - 0=Clamp (smear edge pixel), 1=Repeat, 2=Mirror.
   // Repeat by default, as Blender's image textures: a Mapping scale > 1 tiles the map instead of
   // smearing its edge pixel over the rest of the surface.
   int wrapMode = 1;
   int MaterialWrap() const override { return wrapMode; }
   static const std::vector<std::string>& WrapModeNames()
   {
      static const std::vector<std::string> kNames = { "clamp", "repeat", "mirror" };
      return kNames;
   }

   void VisitParams(ParamVisitor& v) override
   {
      v.Color("color", color); v.Float("metallic", metallic);
      v.Float("roughness", roughness); v.Float("opacity", opacity);
      v.Int("shading", shading); v.Int("wrapMode", wrapMode);
      v.Color("emissionColor", emissionColor); v.Float("emission", emission);
      v.Float("ior", ior); v.Float("transmission", transmission);
      v.Float("transmissionRoughness", transmissionRoughness);
      v.Float("specular", specular);
      v.Float("clearcoat", clearcoat); v.Float("clearcoatRoughness", clearcoatRoughness);
      v.Float("coatIor", coatIor); v.Color("coatTint", coatTint);
      v.Color("specularTint", specularTint); v.Float("diffuseRoughness", diffuseRoughness);
      v.Bool("holdout", holdout); v.Bool("shadowCatcher", shadowCatcher);
      v.Float("subsurface", subsurface); v.Color("subsurfaceColor", subsurfaceColor);
      v.Float("subsurfaceRadius", subsurfaceRadius);
      v.Float("translucency", translucency);
      v.Float("sheen", sheen); v.Color("sheenColor", sheenColor);
      v.Float("sheenRoughness", sheenRoughness); v.Float("sheenDirection", sheenDirection);
      v.Float("iridescence", iridescence); v.Float("iridescenceIor", iridescenceIor);
      v.Float("iridescenceThickness", iridescenceThickness);
      v.Float("anisotropy", anisotropy); v.Float("anisotropyRotation", anisotropyRotation);
      v.Float("dispersion", dispersion); v.Float("alphaCutoff", alphaCutoff);
      v.Bool("textureAlpha", textureAlpha);
      v.Bool("normalBump", normalBump);
      v.Float("normalStrength", normalStrength);
      v.Float("detailScale", detailScale); v.Float("detailStrength", detailStrength);
      v.Float("layerMix", layerMix);
      v.Int("model", model); v.Int("hairColour", hairColour);
      v.Float("melanin", melanin); v.Float("melaninRedness", melaninRedness);
      v.Color("hairTint", hairTint); v.Float("radialRoughness", radialRoughness); v.Float("hairShift", hairShift);
      v.Int("microSurface", microSurface); v.Float("microSize", microSize); v.Float("microStrength", microStrength);
      v.Float("edgeRadius", edgeRadius);
      v.Text("part", part);
   }
private:
   ImageCable mMaps[kMapCount];
   ImageCable mField;
   ImageCable mLayerMask;
   Mesh mEmpty;
   mutable std::vector<std::unique_ptr<IGeometrySource>> mDressedParts;
   struct LayerBuild;
   struct LayerSurf;
   LayerSurf EmitLayer(const MaterialNode& L, const std::string& p, int depth, LayerBuild& lb) const;
   std::string EmitLayerMask(const MaterialNode& L, const std::string& p, LayerBuild& lb) const;
   bool ComposeLayered(Material& m) const;
   int mLastCookFrame = -1;
   // Row 2.3: the program composed from a Shade chain on `field`, re-registered only when its text changes.
   mutable std::string mShadeSource;
   mutable int mShadeProgram = 0;
   mutable std::vector<float> mShadeValues;
   mutable unsigned long long mShadeBoundsRev = ~0ull;
   mutable float mShadeLo[3] = { 0.0f, 0.0f, 0.0f };
   mutable float mShadeHi[3] = { 1.0f, 1.0f, 1.0f };
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;
   mutable unsigned long long mMappingRevision = 0;
   mutable size_t mLastMappingHash = 0;
};

// --- Mapping --------------------------------------------------------------
// Chooses which coordinates a material's maps sample - the mesh's own UV, or
// a 3D coordinate generated from the surface itself - and offsets, rotates
// and scales them before lookup. The Blender equivalent is a Texture
// Coordinate node feeding a Mapping node feeding an Image Texture; here that
// is one node, since every material map already samples through the same
// IGeometrySource chain rather than through a separate texture-node graph.
//
// A pass-through in the geometry chain, like Null 3D and Material: it forwards
// the mesh and material untouched and only changes how MaterialNode's maps -
// or the plain GetSurfaceTexture() path - are looked up on the surface. Placed
// anywhere upstream of a Material or Render 3D, so an image or a Noise/Ramp/
// Formula texture can be tiled, offset or object-space-projected without
// re-authoring the geometry's own UVs.
class MappingNode : public INode, public IGeometrySource
{
public:
   static INode* Create() { return new MappingNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override { return input ? input->MeshRevision() : 0; }
   Mat4 GetModelMatrix() const override
   {
      return input ? input->GetModelMatrix() : Mat4::Identity();
   }
   Material GetMaterial() const override
   {
      return input ? input->GetMaterial() : Material();
   }
   unsigned long long MaterialRevision() const override
   {
      return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
   }
   unsigned int GetSurfaceTexture() override
   {
      return input ? input->GetSurfaceTexture() : 0;
   }
   unsigned int GetMaterialTexture(int map) override
   {
      return input ? input->GetMaterialTexture(map) : 0;
   }
   unsigned long long SurfaceTextureRevision() const override
   {
      return input ? input->SurfaceTextureRevision() : 0;
   }
   MappingTransform GetMappingTransform() const override;
   unsigned long long MappingRevision() const override;

   IGeometrySource* PassthroughSource() const override { return input; }
   Mat4 GetInstanceGroupMatrix() const override
   {
      return input ? input->GetInstanceGroupMatrix() : Mat4::Identity();
   }
   const std::vector<unsigned char>* InstanceSelection() const override
   {
      return input ? input->InstanceSelection() : nullptr;
   }
   unsigned long long InstanceSelectionRevision() const override
   {
      return input ? input->InstanceSelectionRevision() : 0;
   }
   const std::vector<Mat4>* InstanceTransformOverride() const override
   {
      return input ? input->InstanceTransformOverride() : nullptr;
   }
   // Component passthrough (geometry-domains audit, Phase 4, Blender's rule):
   // a Mapping node has no opinion on a cloud/curve riding alongside the mesh
   // whose UVs it's remapping.
   const std::vector<Particle>* GetPointCloud() override
   {
      return input ? input->GetPointCloud() : nullptr;
   }
   unsigned long long PointCloudRevision() override
   {
      return input ? input->PointCloudRevision() : 0;
   }
   const Polyline* GetCurve() override { return input ? input->GetCurve() : nullptr; }
   unsigned long long CurveStamp() override { return input ? input->CurveStamp() : 0; }
   float PointBaseSize() const override { return input ? input->PointBaseSize() : 1.0f; }

   INode* BypassSource() override { return dynamic_cast<INode*>(input); }
   IGeometrySource* input = nullptr;
   IGeometrySource** GeometryInputSlot(int slot) override { return slot == 0 ? &input : nullptr; }
   const char* InputLabel(int) const override { return "geo"; }
   size_t TriangleCount() const;

   int space = kMapSpaceUv;
   float translateX = 0.0f, translateY = 0.0f, translateZ = 0.0f;
   float rotateX = 0.0f, rotateY = 0.0f, rotateZ = 0.0f;
   float scaleX = 1.0f, scaleY = 1.0f, scaleZ = 1.0f;
   float triplanarBlend = 0.0f;
   float breakup = 0.0f;

   static const std::vector<std::string>& SpaceNames();

   void VisitParams(ParamVisitor& v) override
   {
      v.Int("space", space);
      v.Float("translateX", translateX); v.Float("translateY", translateY); v.Float("translateZ", translateZ);
      v.Float("rotateX", rotateX); v.Float("rotateY", rotateY); v.Float("rotateZ", rotateZ);
      v.Float("scaleX", scaleX); v.Float("scaleY", scaleY); v.Float("scaleZ", scaleZ);
      v.Float("triplanarBlend", triplanarBlend);
      v.Float("breakup", breakup);
   }

private:
   Mesh mEmpty;
   int mLastCookFrame = -1;
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;
   mutable unsigned long long mMappingRevision = 0;
   mutable size_t mLastMappingHash = 0;
};

// --- Join Geometry ------------------------------------------------------
// Merges several meshes into one, so an assembly can be smoothed, scattered or
// materialled as a single thing rather than one piece at a time.
//
// Each input's model matrix is baked into the merged vertices. Without that the
// parts would all collapse onto the origin, since the combined mesh can only
// carry one transform of its own.
class JoinGeometryNode : public INode, public IGeometrySource
{
public:
   static const int kSlots = 4;

   // Merge is a plain concatenation; the rest are real CSG. Registered as
   // separate nodes too, since "union" and "difference" are what someone
   // searches for, not "join with the mode dropdown set to difference".
   enum Mode { kMerge = 0, kUnion, kIntersect, kDifference, kModeCount };
   static const std::vector<std::string>& ModeNames();

   static INode* Create() { return new JoinGeometryNode(); }
   static INode* CreateFor(int mode)
   {
      auto* node = new JoinGeometryNode();
      node->mode = mode;
      return node;
   }

   int mode = kMerge;
   const std::string& CookWarning() const override { return mCookWarning; }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override;
   Mat4 GetModelMatrix() const override;
   Material GetMaterial() const override;
   unsigned long long MaterialRevision() const override;
   unsigned int GetSurfaceTexture() override;
   unsigned long long SurfaceTextureRevision() const override;
   MappingTransform GetMappingTransform() const override;
   unsigned long long MappingRevision() const override;


   IGeometrySource* inputs[kSlots] = { nullptr, nullptr, nullptr, nullptr };
   IGeometrySource** GeometryInputSlot(int slot) override
   {
      return (slot >= 0 && slot < kSlots) ? &inputs[slot] : nullptr;
   }
   const char* InputLabel(int slot) const override
   {
      static const char* kNames[] = { "geo A", "geo B", "geo C", "geo D" };
      return (slot >= 0 && slot < kSlots) ? kNames[slot] : nullptr;
   }
   size_t TriangleCount() const { return mCache.indices.size() / 3; }
   int ConnectedCount() const;

   // Which input's material the merged mesh wears. A merged mesh is one draw
   // call, so it can only have one material; this picks which.
   int materialFrom = 0;
   bool inheritMaterial = true;

   float posX = 0.0f, posY = 0.0f, posZ = 0.0f;
   float uniformScale = 1.0f;

   float color[3] = { 0.85f, 0.86f, 0.9f };
   float metallic = 0.1f;
   float roughness = 0.45f;
   float opacity = 1.0f;
   int shading = 0;
   float emissionColor[3] = { 1.0f, 0.85f, 0.6f };
   float emission = 0.0f;
   // Fresnel/dielectric response, independent of metallic/roughness - 1.5
   // matches glass and Blender's Principled BSDF default.
   float ior = 1.5f;
   // See-through / refractive path. Distinct from `opacity`, which stays a
   // cutout/dither alpha - transmission is the actual glass-like blend.
   // Screen-space approximated (see Render3D's transmission pass), not
   // raytraced: it will not look correct through thick or overlapping
   // transmissive geometry.
   float transmission = 0.0f;
   float transmissionRoughness = 0.0f;
   // Dielectric specular reflectance at normal incidence, independent of
   // metallic - Blender's "Specular" / "Specular IOR Level" slider.
   float specular = 0.5f;
   // Second, untinted Fresnel-weighted specular lobe layered on top - car
   // paint / lacquer.
   float clearcoat = 0.0f;
   float clearcoatRoughness = 0.03f;
   float coatIor = 1.5f;
   float coatTint[3] = { 1.0f, 1.0f, 1.0f };
   float specularTint[3] = { 1.0f, 1.0f, 1.0f };
   float diffuseRoughness = 0.0f;
   bool holdout = false;
   bool shadowCatcher = false;
   // Fake subsurface scattering via wrap lighting (N.L extended past the
   // terminator, tinted by subsurfaceColor) - not true multi-scatter.
   float subsurface = 0.0f;
   float subsurfaceColor[3] = { 1.0f, 0.2f, 0.1f };
   float subsurfaceRadius = 0.5f;

   void VisitParams(ParamVisitor& v) override
   {
      v.Int("mode", mode);
      v.Int("materialFrom", materialFrom); v.Bool("inherit", inheritMaterial);
      v.Float("posX", posX); v.Float("posY", posY); v.Float("posZ", posZ);
      v.Float("scale", uniformScale);
      v.Color("color", color); v.Float("metallic", metallic);
      v.Float("roughness", roughness); v.Float("opacity", opacity);
      v.Int("shading", shading);
      v.Color("emissionColor", emissionColor); v.Float("emission", emission);
      v.Float("ior", ior); v.Float("transmission", transmission);
      v.Float("transmissionRoughness", transmissionRoughness);
      v.Float("specular", specular);
      v.Float("clearcoat", clearcoat); v.Float("clearcoatRoughness", clearcoatRoughness);
      v.Float("coatIor", coatIor); v.Color("coatTint", coatTint);
      v.Color("specularTint", specularTint); v.Float("diffuseRoughness", diffuseRoughness);
      v.Bool("holdout", holdout); v.Bool("shadowCatcher", shadowCatcher);
      v.Float("subsurface", subsurface); v.Color("subsurfaceColor", subsurfaceColor);
      v.Float("subsurfaceRadius", subsurfaceRadius);
   }

private:
   std::string mCookWarning;
   void RebuildIfNeeded();

   Mesh mCache;
   unsigned long long mMeshRevision = 0;
   const void* mBuiltInputs[kSlots] = { nullptr, nullptr, nullptr, nullptr };
   unsigned long long mBuiltRevisions[kSlots] = { 0, 0, 0, 0 };
   unsigned long long mBuiltMaterialRev[kSlots] = { 0, 0, 0, 0 };
   const void* mBuiltInstancers[kSlots] = { nullptr, nullptr, nullptr, nullptr };
   unsigned long long mBuiltInstRevisions[kSlots] = { 0, 0, 0, 0 };
   Mat4 mBuiltGroupMatrices[kSlots];
   size_t mBuiltInstanceCounts[kSlots] = { 0, 0, 0, 0 };
   int mBuiltMode = -1;
   // The transforms are baked into the merged vertices, so a change to one has
   // to trigger a rebuild exactly like a change to a mesh would. Keying only on
   // the mesh stamp meant moving or scaling an input did nothing at all.
   Mat4 mBuiltMatrices[kSlots];
   // Same reasoning for albedo: merge bakes each input's colour into the
   // merged vertices, and no upstream node bumps MeshRevision() when only its
   // material changed (MaterialNode forwards its input's stamp verbatim), so
   // without this a colour picker upstream of a merge moved nothing at all.
   float mBuiltAlbedos[kSlots][3] = {};
   // Set by RebuildIfNeeded: true when the merged vertices carry each input's
   // absolute colour, which means GetMaterial() must report a neutral albedo
   // so the shader's uBaseColor * vVertexColor product reproduces each part
   // exactly rather than tinting every part by whichever input materialFrom
   // happens to point at.
   bool mBakedPerInputColour = false;
   // The previous rebuild ran past its budget. When the inputs change every frame (audio-driven geometry) that
   // would stall each frame for seconds, so the next rebuild gets a small budget until a cook fits again.
   bool mBooleanSlow = false;
   bool mBooleanOver = false;   // the last rebuild's Boolean ran past its work budget
   int mLastCookFrame = -1;
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;
   mutable unsigned long long mMappingRevision = 0;
   mutable size_t mLastMappingHash = 0;
};

// --- Metaballs ----------------------------------------------------------
// Blobs that merge into one another rather than intersecting, surfaced with
// marching cubes over a summed field. Optionally takes a point cloud, so a
// particle system can be surfaced as liquid.
class MetaBallNode : public INode, public IGeometrySource
{
public:
   static constexpr int kMaxBalls = 8;

   static INode* Create() { return new MetaBallNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override;
   Mat4 GetModelMatrix() const override;
   Material GetMaterial() const override;
   unsigned long long MaterialRevision() const override;

   // A cloud drives the balls when patched, so particles can be surfaced.
   // Read via GetPointCloud() - a plain mesh source with no point cloud of its
   // own returns nullptr, same as an unconnected pin.
   IGeometrySource* cloudSource = nullptr;
   IGeometrySource** GeometryInputSlot(int slot) override { return slot == 0 ? &cloudSource : nullptr; }
   const char* InputLabel(int) const override { return "cloud"; }
   const std::string& CookWarning() const override { return mCookWarning; }
   size_t TriangleCount() const { return mCache.indices.size() / 3; }
   size_t BallCount() const { return mBallCount; }

   int ballCount = 3;
   int resolution = 40;
   float threshold = 8.0f;
   float bounds = 1.5f;
   float radius = 0.35f;
   float spread = 0.5f;
   float spin = 0.15f;      // orbit per beat, so they move without modulation
   int maxFromCloud = 16;

   float posX = 0.0f, posY = 0.0f, posZ = 0.0f;
   float uniformScale = 1.0f;

   float color[3] = { 0.55f, 0.75f, 0.95f };
   float metallic = 0.1f;
   float roughness = 0.2f;
   float opacity = 1.0f;
   int shading = 0;
   float emissionColor[3] = { 1.0f, 0.85f, 0.6f };
   float emission = 0.0f;
   // Fresnel/dielectric response, independent of metallic/roughness - 1.5
   // matches glass and Blender's Principled BSDF default.
   float ior = 1.5f;
   // See-through / refractive path. Distinct from `opacity`, which stays a
   // cutout/dither alpha - transmission is the actual glass-like blend.
   // Screen-space approximated (see Render3D's transmission pass), not
   // raytraced: it will not look correct through thick or overlapping
   // transmissive geometry.
   float transmission = 0.0f;
   float transmissionRoughness = 0.0f;
   // Dielectric specular reflectance at normal incidence, independent of
   // metallic - Blender's "Specular" / "Specular IOR Level" slider.
   float specular = 0.5f;
   // Second, untinted Fresnel-weighted specular lobe layered on top - car
   // paint / lacquer.
   float clearcoat = 0.0f;
   float clearcoatRoughness = 0.03f;
   float coatIor = 1.5f;
   float coatTint[3] = { 1.0f, 1.0f, 1.0f };
   float specularTint[3] = { 1.0f, 1.0f, 1.0f };
   float diffuseRoughness = 0.0f;
   bool holdout = false;
   bool shadowCatcher = false;
   // Fake subsurface scattering via wrap lighting (N.L extended past the
   // terminator, tinted by subsurfaceColor) - not true multi-scatter.
   float subsurface = 0.0f;
   float subsurfaceColor[3] = { 1.0f, 0.2f, 0.1f };
   float subsurfaceRadius = 0.5f;

   void VisitParams(ParamVisitor& v) override
   {
      v.Int("ballCount", ballCount); v.Int("resolution", resolution);
      v.Float("threshold", threshold); v.Float("bounds", bounds);
      v.Float("radius", radius); v.Float("spread", spread); v.Float("spin", spin);
      v.Int("maxFromCloud", maxFromCloud);
      v.Float("posX", posX); v.Float("posY", posY); v.Float("posZ", posZ);
      v.Float("scale", uniformScale);
      v.Color("color", color); v.Float("metallic", metallic);
      v.Float("roughness", roughness); v.Float("opacity", opacity);
      v.Int("shading", shading);
      v.Color("emissionColor", emissionColor); v.Float("emission", emission);
      v.Float("ior", ior); v.Float("transmission", transmission);
      v.Float("transmissionRoughness", transmissionRoughness);
      v.Float("specular", specular);
      v.Float("clearcoat", clearcoat); v.Float("clearcoatRoughness", clearcoatRoughness);
      v.Float("coatIor", coatIor); v.Color("coatTint", coatTint);
      v.Color("specularTint", specularTint); v.Float("diffuseRoughness", diffuseRoughness);
      v.Bool("holdout", holdout); v.Bool("shadowCatcher", shadowCatcher);
      v.Float("subsurface", subsurface); v.Color("subsurfaceColor", subsurfaceColor);
      v.Float("subsurfaceRadius", subsurfaceRadius);
   }

private:
   void RebuildIfNeeded();

   Mesh mCache;
   size_t mBallCount = 0;
   unsigned long long mMeshRevision = 0;
   int mBuiltCount = -1, mBuiltRes = -1, mBuiltMax = -1;
   float mBuiltThreshold = -1, mBuiltBounds = -1, mBuiltRadius = -1, mBuiltSpread = -1;
   double mBuiltBeat = -1.0;
   const void* mBuiltCloud = nullptr;
   unsigned long long mBuiltCloudRevision = 0;
   int mLastCookFrame = -1;
   std::string mCookWarning;
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;
};

// --- Mesh to Points -----------------------------------------------------
// Samples a mesh at its vertices, edge midpoints or face centres and emits a
// small quad at each. The sampling itself already existed inside Instance on
// Points; this exposes it as geometry in its own right, so a point set can be
// looked at, operated on, or fed onwards.
class MeshToPointsNode : public INode, public IGeometrySource
{
public:
   static INode* Create() { return new MeshToPointsNode(); }
   ~MeshToPointsNode() override;
   const std::string& CookWarning() const override { return mCookWarning; }
   // Registered three times under Points/Edges/Faces names sharing one class,
   // the same way the geometry operators are.
   static INode* CreateFor(int sampleMode)
   {
      auto* node = new MeshToPointsNode();
      node->mode = sampleMode;
      return node;
   }
   static const std::vector<std::string>& ModeNames();

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int frameId) override;

   const Mesh& GetMesh() override;
   unsigned long long MeshRevision() override;

   // The same samples GetMesh() bakes into billboard quads, as particles a
   // renderer can draw as camera-facing sprites instead. Built together in
   // RebuildIfNeeded so the two never disagree.
   const std::vector<Particle>& GetPoints();
   unsigned long long PointRevision();
   const std::vector<Particle>* GetPointCloud() override { return &GetPoints(); }
   unsigned long long PointCloudRevision() override { return PointRevision(); }
   // The same samples, uploaded once per rebuild (GpuPointsGL::Upload), so
   // Render 3D and Instance on Points draw them without a per-frame copy.
   const GpuPoints* GetGpuPoints() override;

   // Forwarded for the same reason the geometry operators forward it: sampling
   // a mesh does not relocate it.
   Mat4 GetModelMatrix() const override
   {
      if (input == nullptr) return Mat4::Identity();
      if (FindInstancer(input) != nullptr) return Mat4::Identity();
      return input->GetModelMatrix();
   }
   Material GetMaterial() const override;
   unsigned long long MaterialRevision() const override;
   unsigned int GetSurfaceTexture() override;
   unsigned int GetMaterialTexture(int map) override
   {
      return input ? input->GetMaterialTexture(map) : 0;
   }
   unsigned long long SurfaceTextureRevision() const override
   {
      return input ? input->SurfaceTextureRevision() : 0;
   }
   MappingTransform GetMappingTransform() const override
   {
      return input ? input->GetMappingTransform() : MappingTransform();
   }
   unsigned long long MappingRevision() const override
   {
      return ComputeContentRevision(GetMappingTransform(), mMappingRevision, mLastMappingHash);
   }

   INode* BypassSource() override { return dynamic_cast<INode*>(input); }
   IGeometrySource* input = nullptr;
   IGeometrySource** GeometryInputSlot(int slot) override { return slot == 0 ? &input : nullptr; }
   const char* InputLabel(int) const override { return "geo"; }
   // Honestly 0: this node has no mesh output, only points - see the
   // comment on GetMesh()'s definition (UtilityNodes.cpp).
   size_t TriangleCount() const { return 0; }
   size_t PointCount() const { return mPointCount; }

   int mode = 0;          // vertices / edges / faces
   int maxPoints = 4000;
   float pointSize = 0.03f;
   bool weld = true;
   // Edge mode only - see MeshOps::ToPoints. 0 disables the dissolve filter.
   float dissolveAngleDegrees = 1.0f;

   bool inheritMaterial = true;
   float color[3] = { 0.95f, 0.8f, 0.45f };
   float metallic = 0.1f;
   float roughness = 0.5f;
   float opacity = 1.0f;
   int shading = 0;
   float emissionColor[3] = { 1.0f, 0.85f, 0.6f };
   float emission = 0.0f;
   // Fresnel/dielectric response, independent of metallic/roughness - 1.5
   // matches glass and Blender's Principled BSDF default.
   float ior = 1.5f;
   // See-through / refractive path. Distinct from `opacity`, which stays a
   // cutout/dither alpha - transmission is the actual glass-like blend.
   // Screen-space approximated (see Render3D's transmission pass), not
   // raytraced: it will not look correct through thick or overlapping
   // transmissive geometry.
   float transmission = 0.0f;
   float transmissionRoughness = 0.0f;
   // Dielectric specular reflectance at normal incidence, independent of
   // metallic - Blender's "Specular" / "Specular IOR Level" slider.
   float specular = 0.5f;
   // Second, untinted Fresnel-weighted specular lobe layered on top - car
   // paint / lacquer.
   float clearcoat = 0.0f;
   float clearcoatRoughness = 0.03f;
   float coatIor = 1.5f;
   float coatTint[3] = { 1.0f, 1.0f, 1.0f };
   float specularTint[3] = { 1.0f, 1.0f, 1.0f };
   float diffuseRoughness = 0.0f;
   bool holdout = false;
   bool shadowCatcher = false;
   // Fake subsurface scattering via wrap lighting (N.L extended past the
   // terminator, tinted by subsurfaceColor) - not true multi-scatter.
   float subsurface = 0.0f;
   float subsurfaceColor[3] = { 1.0f, 0.2f, 0.1f };
   float subsurfaceRadius = 0.5f;


   void VisitParams(ParamVisitor& v) override
   {
      v.Int("mode", mode); v.Int("maxPoints", maxPoints);
      v.Float("pointSize", pointSize); v.Bool("weld", weld);
      v.Float("dissolveAngleDegrees", dissolveAngleDegrees);
      v.Bool("inherit", inheritMaterial);
      v.Color("color", color); v.Float("metallic", metallic);
      v.Float("roughness", roughness); v.Float("opacity", opacity);
      v.Int("shading", shading);
      v.Color("emissionColor", emissionColor); v.Float("emission", emission);
      v.Float("ior", ior); v.Float("transmission", transmission);
      v.Float("transmissionRoughness", transmissionRoughness);
      v.Float("specular", specular);
      v.Float("clearcoat", clearcoat); v.Float("clearcoatRoughness", clearcoatRoughness);
      v.Float("coatIor", coatIor); v.Color("coatTint", coatTint);
      v.Color("specularTint", specularTint); v.Float("diffuseRoughness", diffuseRoughness);
      v.Bool("holdout", holdout); v.Bool("shadowCatcher", shadowCatcher);
      v.Float("subsurface", subsurface); v.Color("subsurfaceColor", subsurfaceColor);
      v.Float("subsurfaceRadius", subsurfaceRadius);
   }
private:
   std::string mCookWarning;
   void RebuildIfNeeded();

   std::vector<Particle> mPoints;
   size_t mPointCount = 0;
   unsigned long long mMeshRevision = 0;

   GpuPointsGL::Target mGpuTarget;
   GpuPoints mGpuPoints;
   unsigned long long mGpuUploadedRevision = 0;
   bool mGpuValid = false;

   const void* mBuiltInput = nullptr;
   unsigned long long mBuiltUpstream = 0;
   const void* mBuiltInstancer = nullptr;
   unsigned long long mBuiltInstRevision = 0;
   Mat4 mBuiltGroupMatrix;
   size_t mBuiltInstanceCount = 0;
   int mBuiltMode = -1, mBuiltMax = -1;
   float mBuiltSize = -1.0f;
   bool mBuiltWeld = true;
   float mBuiltDissolve = -1.0f;
   bool mBuiltInherit = true;
   float mBuiltColor[3] = { -1.0f, -1.0f, -1.0f };
   unsigned long long mBuiltMaterialRev = 0;
   mutable unsigned long long mMaterialRevision = 0;
   mutable size_t mLastMaterialHash = 0;
   mutable unsigned long long mMappingRevision = 0;
   mutable size_t mLastMappingHash = 0;
   int mLastCookFrame = -1;
};
